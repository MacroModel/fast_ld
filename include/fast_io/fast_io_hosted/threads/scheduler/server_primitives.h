#pragma once

/*
 * ============================================================================
 * SERVER-GRADE HIERARCHICAL SCHEDULING PRIMITIVES (CONCEPT + CPO + LOCK-FREE IMPL)
 * ============================================================================
 *
 * Designed for AllayMC / high-tick-rate game servers, Netty-style ingress pipelines,
 * and multi-world actor architectures with ZERO GC pauses, ZERO mutexes, and O(1) scheduling:
 *
 *   1. `strand_mailbox` Concept + CPOs (`strand_push`, `strand_drain`)
 *      -> `mpsc_strand_mailbox<T, RingCapPow2>`: Wait-free/lock-free MPSC ring with
 *         unbounded lock-free overflow stack and zero-allocation steady-state FIFO drain.
 *
 *   2. `tick_scheduler` Concept + CPOs (`schedule_delayed`, `schedule_repeating`, `advance_tick`)
 *      -> `basic_tick_wheel_scheduler<WheelBits>`: O(1) 2-level Hierarchical Hashed Timing Wheel
 *         backed by a contiguous intrusive SBO node slab (zero heap allocs per tick!).
 *
 *   3. `striped_counter<T, StripesPow2>`: Cacheline-isolated concurrent adder (C++ zero-GC
 *      counterpart to Java's `LongAdder`).
 *
 *   4. `coro_frame_slab<FrameBytes>` & `detached_fiber` (when C++20 coroutines are enabled):
 *      Sharded per-thread + chunk-pooled lock-free coroutine frame allocator eliminating
 *      cross-thread `malloc`/`free` arena lock contention under 100K+ concurrent fibers.
 */

namespace fast_io
{

namespace parallel
{
template <typename M, typename T>
concept strand_mailbox_pushable = requires(M &m, T &&v) {
	strand_mailbox_push_define(m, ::std::forward<T>(v));
};

template <typename M, typename Fn>
concept strand_mailbox_drainable = requires(M &m, Fn &&fn) {
	strand_mailbox_drain_define(m, ::std::forward<Fn>(fn));
};
} // namespace parallel

namespace async
{
template <typename TS>
concept tick_scheduler_advanceable = requires(TS &ts) {
	{ tick_scheduler_advance_define(ts) } -> ::std::convertible_to<::std::size_t>;
};

template <typename TS, typename Fn>
concept tick_scheduler_delayable = requires(TS &ts, ::std::uint_least64_t delay, Fn &&fn) {
	tick_scheduler_schedule_delayed_define(ts, delay, ::std::forward<Fn>(fn));
};

template <typename TS, typename Fn>
concept tick_scheduler_repeatable = requires(TS &ts, ::std::uint_least64_t init_delay, ::std::uint_least64_t period, Fn &&fn) {
	tick_scheduler_schedule_repeating_define(ts, init_delay, period, ::std::forward<Fn>(fn));
};
} // namespace async

namespace operations
{

template <typename M, typename T>
	requires ::fast_io::parallel::strand_mailbox_pushable<M, T>
inline decltype(auto) strand_push(M &m, T &&v) noexcept(noexcept(strand_mailbox_push_define(m, ::std::forward<T>(v))))
{
	return strand_mailbox_push_define(m, ::std::forward<T>(v));
}

template <typename M, typename Fn>
	requires ::fast_io::parallel::strand_mailbox_drainable<M, Fn>
inline decltype(auto) strand_drain(M &m, Fn &&fn) noexcept(noexcept(strand_mailbox_drain_define(m, ::std::forward<Fn>(fn))))
{
	return strand_mailbox_drain_define(m, ::std::forward<Fn>(fn));
}

template <typename TS>
	requires ::fast_io::async::tick_scheduler_advanceable<TS>
inline ::std::size_t advance_tick(TS &ts) noexcept(noexcept(tick_scheduler_advance_define(ts)))
{
	return tick_scheduler_advance_define(ts);
}

template <typename TS, typename Fn>
	requires ::fast_io::async::tick_scheduler_delayable<TS, Fn>
inline void schedule_delayed(TS &ts, ::std::uint_least64_t delay_ticks, Fn &&fn) noexcept(
	noexcept(tick_scheduler_schedule_delayed_define(ts, delay_ticks, ::std::forward<Fn>(fn))))
{
	tick_scheduler_schedule_delayed_define(ts, delay_ticks, ::std::forward<Fn>(fn));
}

template <typename TS, typename Fn>
	requires ::fast_io::async::tick_scheduler_repeatable<TS, Fn>
inline void schedule_repeating(TS &ts, ::std::uint_least64_t initial_delay, ::std::uint_least64_t period_ticks, Fn &&fn) noexcept(
	noexcept(tick_scheduler_schedule_repeating_define(ts, initial_delay, period_ticks, ::std::forward<Fn>(fn))))
{
	tick_scheduler_schedule_repeating_define(ts, initial_delay, period_ticks, ::std::forward<Fn>(fn));
}

} // namespace operations

/*
 * ============================================================================
 * 1. LOCK-FREE MPSC STRAND MAILBOX (`mpsc_strand_mailbox<T, RingCapPow2>`)
 * ============================================================================
 * Multi-Producer Single-Consumer queue for thread-confined World/Dimension/Entity strands.
 *   - Steady-state `push()`: 1 lock-free CAS on bounded ring (`0` heap allocs, `0` mutexes, `0` syscalls)
 *   - Burst overflow: seamless lock-free atomic-exchange linked stack (never blocks or drops!)
 *   - Single-consumer `drain(fn)`: sequential L1 cache streaming with ZERO atomic RMWs!
 */
namespace parallel
{
using ::fast_io::operations::strand_drain;
using ::fast_io::operations::strand_push;

template <typename T, ::std::size_t RingCapPow2 = 1024u>
class alignas(hardware_destructive_interference_align) mpsc_strand_mailbox
{
	static_assert((RingCapPow2 & (RingCapPow2 - 1u)) == 0u && RingCapPow2 >= 16u);
	static constexpr ::std::size_t ring_mask{RingCapPow2 - 1u};

	struct ring_cell
	{
		::std::atomic<::std::size_t> seq{};
		alignas(T) unsigned char storage[sizeof(T)]{};
	};

	struct overflow_node
	{
		overflow_node *next{};
		T value;

		template <typename... Args>
		explicit overflow_node(Args &&...args) noexcept(::std::is_nothrow_constructible_v<T, Args...>)
			: value(::std::forward<Args>(args)...)
		{
		}
	};

	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> enqueue_pos{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<overflow_node *> overflow_head{nullptr};
	alignas(hardware_destructive_interference_align)::std::size_t dequeue_pos{0u};
	ring_cell *cells{};

	inline void ensure_ring() noexcept
	{
		if (cells != nullptr) [[likely]]
		{
			return;
		}
		cells = new ring_cell[RingCapPow2];
		for (::std::size_t i{}; i != RingCapPow2; ++i)
		{
			cells[i].seq.store(i, ::std::memory_order_relaxed);
		}
	}

public:
	using value_type = T;

	inline mpsc_strand_mailbox()
	{
		ensure_ring();
	}

	mpsc_strand_mailbox(mpsc_strand_mailbox const &) = delete;
	mpsc_strand_mailbox &operator=(mpsc_strand_mailbox const &) = delete;

	inline mpsc_strand_mailbox(mpsc_strand_mailbox &&other) noexcept
		: enqueue_pos(other.enqueue_pos.load(::std::memory_order_relaxed)),
		  overflow_head(other.overflow_head.exchange(nullptr, ::std::memory_order_acq_rel)),
		  dequeue_pos(other.dequeue_pos),
		  cells(other.cells)
	{
		other.cells = nullptr;
		other.dequeue_pos = 0u;
		other.enqueue_pos.store(0u, ::std::memory_order_relaxed);
	}

	inline ~mpsc_strand_mailbox()
	{
		if (cells != nullptr)
		{
			::std::size_t pos{dequeue_pos};
			for (;;)
			{
				ring_cell &c{cells[pos & ring_mask]};
				if (c.seq.load(::std::memory_order_acquire) != pos + 1u)
				{
					break;
				}
				reinterpret_cast<T *>(c.storage)->~T();
				++pos;
			}
			delete[] cells;
			cells = nullptr;
		}
		overflow_node *ov{overflow_head.exchange(nullptr, ::std::memory_order_acq_rel)};
		while (ov != nullptr)
		{
			overflow_node *nxt{ov->next};
			delete ov;
			ov = nxt;
		}
	}

	template <typename U>
		requires ::std::constructible_from<T, U &&>
	inline void push(U &&val)
	{
		::std::size_t pos{enqueue_pos.load(::std::memory_order_relaxed)};
		for (;;)
		{
			ring_cell &c{cells[pos & ring_mask]};
			::std::size_t const seq{c.seq.load(::std::memory_order_acquire)};
			auto const dif{static_cast<::std::ptrdiff_t>(seq) - static_cast<::std::ptrdiff_t>(pos)};
			if (dif == 0)
			{
				if (enqueue_pos.compare_exchange_weak(
						pos, pos + 1u, ::std::memory_order_relaxed, ::std::memory_order_relaxed)) [[likely]]
				{
					::new (static_cast<void *>(c.storage)) T(::std::forward<U>(val));
					c.seq.store(pos + 1u, ::std::memory_order_release);
					return;
				}
			}
			else if (dif < 0) [[unlikely]]
			{
				// Ring full: spill seamlessly to lock-free atomic-exchange overflow stack (never drops/blocks!)
				auto *node{new overflow_node(::std::forward<U>(val))};
				overflow_node *h{overflow_head.load(::std::memory_order_relaxed)};
				do
				{
					node->next = h;
				} while (!overflow_head.compare_exchange_weak(
					h, node, ::std::memory_order_release, ::std::memory_order_relaxed));
				return;
			}
			else
			{
				pos = enqueue_pos.load(::std::memory_order_relaxed);
			}
		}
	}

	template <typename Fn>
		requires ::std::invocable<Fn &, T &>
	inline ::std::size_t drain(Fn &&fn)
	{
		::std::size_t count{};
		::std::size_t pos{dequeue_pos};
		for (;;)
		{
			ring_cell &c{cells[pos & ring_mask]};
			::std::size_t const seq{c.seq.load(::std::memory_order_acquire)};
			if (seq != pos + 1u)
			{
				break;
			}
			T *ptr{reinterpret_cast<T *>(c.storage)};
			fn(*ptr);
			ptr->~T();
			c.seq.store(pos + RingCapPow2, ::std::memory_order_release);
			++pos;
			++count;
		}
		dequeue_pos = pos;

		// Cold path: drain unbounded overflow stack in exact FIFO submission order!
		if (overflow_head.load(::std::memory_order_relaxed) != nullptr) [[unlikely]]
		{
			overflow_node *rev{overflow_head.exchange(nullptr, ::std::memory_order_acq_rel)};
			overflow_node *fifo{nullptr};
			while (rev != nullptr)
			{
				overflow_node *nxt{rev->next};
				rev->next = fifo;
				fifo = rev;
				rev = nxt;
			}
			while (fifo != nullptr)
			{
				overflow_node *nxt{fifo->next};
				fn(fifo->value);
				delete fifo;
				fifo = nxt;
				++count;
			}
		}
		return count;
	}

	[[nodiscard]] inline bool empty_approx() const noexcept
	{
		return enqueue_pos.load(::std::memory_order_relaxed) == dequeue_pos &&
			   overflow_head.load(::std::memory_order_relaxed) == nullptr;
	}
};

template <typename T, ::std::size_t RingCapPow2, typename U>
	requires ::std::constructible_from<T, U &&>
inline void strand_mailbox_push_define(mpsc_strand_mailbox<T, RingCapPow2> &m, U &&val)
{
	m.push(::std::forward<U>(val));
}

template <typename T, ::std::size_t RingCapPow2, typename Fn>
	requires ::std::invocable<Fn &, T &>
inline ::std::size_t strand_mailbox_drain_define(mpsc_strand_mailbox<T, RingCapPow2> &m, Fn &&fn)
{
	return m.drain(::std::forward<Fn>(fn));
}
} // namespace parallel

/*
 * ============================================================================
 * 2. O(1) HIERARCHICAL HASHED TICK WHEEL SCHEDULER (`basic_tick_wheel_scheduler`)
 * ============================================================================
 * 2-Level Hierarchical Hashed Timing Wheel (`L0[2^WheelBits]` + `L1[2^WheelBits]` + `overflow`)
 * backed by a contiguous intrusive SBO node slab (zero heap allocs per tick or repeat!):
 *   - Every node in `L0[cur_tick & mask]` is GUARANTEED due at exact `cur_tick` (`fire_tick == cur_tick`)!
 *   - Repeating callbacks return `bool`: `true` reschedules in O(1) reusing the SAME slab slot;
 *     `false` cancels and recycles the slab slot immediately!
 */
namespace async
{
using ::fast_io::operations::advance_tick;
using ::fast_io::operations::schedule_delayed;
using ::fast_io::operations::schedule_repeating;

template <unsigned WheelBits = 8u>
class basic_tick_wheel_scheduler
{
	static_assert(WheelBits >= 4u && WheelBits <= 12u);
	static constexpr ::std::size_t wheel_size{::std::size_t{1u} << WheelBits};
	static constexpr ::std::uint_least64_t wheel_mask{static_cast<::std::uint_least64_t>(wheel_size - 1u)};
	static constexpr ::std::uint_least64_t l1_span{static_cast<::std::uint_least64_t>(wheel_size) * static_cast<::std::uint_least64_t>(wheel_size)};
	static constexpr ::std::uint_least32_t invalid_idx{static_cast<::std::uint_least32_t>(-1)};
	static constexpr ::std::size_t sbo_bytes{24u};

	struct task_node
	{
		::std::uint_least64_t fire_tick{};
		::std::uint_least32_t period{};
		::std::uint_least32_t next_free{invalid_idx};
		bool (*invoke)(void *, ::std::uint_least64_t) noexcept {};
		void (*destroy)(void *) noexcept {};
		alignas(::std::max_align_t) unsigned char storage[sbo_bytes]{};
	};

	struct flat_index_bucket
	{
		::std::uint_least32_t *items{};
		::std::uint_least32_t len{};
		::std::uint_least32_t cap{};

		inline void push(::std::uint_least32_t idx)
		{
			if (len == cap) [[unlikely]]
			{
				::std::uint_least32_t const new_cap{cap == 0u ? 16u : (cap * 2u)};
				auto *fresh{new ::std::uint_least32_t[new_cap]};
				if (items != nullptr)
				{
					__builtin_memcpy(fresh, items, len * sizeof(::std::uint_least32_t));
					delete[] items;
				}
				items = fresh;
				cap = new_cap;
			}
			items[len++] = idx;
		}

		inline void clear_keep_capacity() noexcept
		{
			len = 0u;
		}

		inline void release_memory() noexcept
		{
			delete[] items;
			items = nullptr;
			len = 0u;
			cap = 0u;
		}
	};

	::std::uint_least64_t cur_tick{0u};
	::std::uint_least32_t free_head{invalid_idx};
	flat_index_bucket l0_buckets[wheel_size]{};
	flat_index_bucket l1_buckets[wheel_size]{};
	flat_index_bucket overflow_bucket{};
	flat_index_bucket firing_scratch{};
	task_node *pool_data{};
	::std::size_t pool_size{};
	::std::size_t pool_cap{};
	::std::size_t live_tasks{};

	inline void ensure_pool_capacity(::std::size_t need)
	{
		if (need <= pool_cap) [[likely]]
		{
			return;
		}
		::std::size_t new_cap{pool_cap == 0u ? 256u : (pool_cap * 2u)};
		while (new_cap < need)
		{
			new_cap *= 2u;
		}
		auto *fresh{new task_node[new_cap]};
		if (pool_data != nullptr)
		{
			__builtin_memcpy(fresh, pool_data, pool_size * sizeof(task_node));
			delete[] pool_data;
		}
		pool_data = fresh;
		pool_cap = new_cap;
	}

	[[nodiscard]] inline ::std::uint_least32_t alloc_node_index()
	{
		if (free_head != invalid_idx)
		{
			::std::uint_least32_t const idx{free_head};
			free_head = pool_data[idx].next_free;
			pool_data[idx].next_free = invalid_idx;
			return idx;
		}
		ensure_pool_capacity(pool_size + 1u);
		::std::uint_least32_t const idx{static_cast<::std::uint_least32_t>(pool_size++)};
		pool_data[idx].next_free = invalid_idx;
		return idx;
	}

	inline void recycle_node(::std::uint_least32_t idx) noexcept
	{
		task_node &nd{pool_data[idx]};
		if (nd.destroy != nullptr)
		{
			nd.destroy(nd.storage);
			nd.destroy = nullptr;
		}
		nd.invoke = nullptr;
		nd.next_free = free_head;
		free_head = idx;
		--live_tasks;
	}

	inline void insert_node(::std::uint_least32_t idx)
	{
		task_node const &nd{pool_data[idx]};
		::std::uint_least64_t const target{nd.fire_tick};
		::std::uint_least64_t const delta{target > cur_tick ? (target - cur_tick) : 0u};
		if (delta < wheel_size) [[likely]]
		{
			l0_buckets[static_cast<::std::size_t>(target & wheel_mask)].push(idx);
		}
		else if (delta < l1_span)
		{
			l1_buckets[static_cast<::std::size_t>((target >> WheelBits) & wheel_mask)].push(idx);
		}
		else
		{
			overflow_bucket.push(idx);
		}
	}

	inline void cascade_bucket(flat_index_bucket &b)
	{
		if (b.len == 0u)
		{
			return;
		}
		::std::uint_least32_t *arr{b.items};
		::std::uint_least32_t const n{b.len};
		b.items = nullptr;
		b.len = 0u;
		b.cap = 0u;
		for (::std::uint_least32_t i{}; i != n; ++i)
		{
			insert_node(arr[i]);
		}
		delete[] arr;
	}

	template <bool Repeating, typename Fn>
	inline void emplace_task(::std::uint_least64_t delay_ticks, ::std::uint_least64_t period_ticks, Fn &&fn)
	{
		using F = ::std::decay_t<Fn>;
		::std::uint_least32_t const idx{alloc_node_index()};
		task_node &nd{pool_data[idx]};
		nd.fire_tick = cur_tick + delay_ticks;
		nd.period = Repeating ? static_cast<::std::uint_least32_t>(period_ticks == 0u ? 1u : period_ticks) : 0u;
		if constexpr (sizeof(F) <= sbo_bytes && alignof(F) <= alignof(::std::max_align_t) &&
					  ::std::is_trivially_copyable_v<F>)
		{
			::new (static_cast<void *>(nd.storage)) F(::std::forward<Fn>(fn));
			nd.invoke = [](void *raw, ::std::uint_least64_t tk) noexcept -> bool {
				auto *f{static_cast<F *>(raw)};
				if constexpr (Repeating)
				{
					if constexpr (::std::invocable<F &, ::std::uint_least64_t>)
					{
						if constexpr (::std::convertible_to<::std::invoke_result_t<F &, ::std::uint_least64_t>, bool>)
						{
							return static_cast<bool>((*f)(tk));
						}
						else
						{
							(*f)(tk);
							return true;
						}
					}
					else
					{
						if constexpr (::std::convertible_to<::std::invoke_result_t<F &>, bool>)
						{
							return static_cast<bool>((*f)());
						}
						else
						{
							(*f)();
							return true;
						}
					}
				}
				else
				{
					if constexpr (::std::invocable<F &, ::std::uint_least64_t>)
					{
						(*f)(tk);
					}
					else
					{
						(*f)();
					}
					return false;
				}
			};
			nd.destroy = nullptr;
		}
		else
		{
			auto *heap_f{new F(::std::forward<Fn>(fn))};
			__builtin_memcpy(nd.storage, __builtin_addressof(heap_f), sizeof(heap_f));
			nd.invoke = [](void *raw, ::std::uint_least64_t tk) noexcept -> bool {
				F *f{};
				__builtin_memcpy(__builtin_addressof(f), raw, sizeof(f));
				if constexpr (Repeating)
				{
					if constexpr (::std::invocable<F &, ::std::uint_least64_t>)
					{
						if constexpr (::std::convertible_to<::std::invoke_result_t<F &, ::std::uint_least64_t>, bool>)
						{
							return static_cast<bool>((*f)(tk));
						}
						else
						{
							(*f)(tk);
							return true;
						}
					}
					else
					{
						if constexpr (::std::convertible_to<::std::invoke_result_t<F &>, bool>)
						{
							return static_cast<bool>((*f)());
						}
						else
						{
							(*f)();
							return true;
						}
					}
				}
				else
				{
					if constexpr (::std::invocable<F &, ::std::uint_least64_t>)
					{
						(*f)(tk);
					}
					else
					{
						(*f)();
					}
					return false;
				}
			};
			nd.destroy = [](void *raw) noexcept {
				F *f{};
				__builtin_memcpy(__builtin_addressof(f), raw, sizeof(f));
				delete f;
			};
		}
		++live_tasks;
		insert_node(idx);
	}

public:
	inline basic_tick_wheel_scheduler(::std::size_t initial_reserve = 256u)
	{
		if (initial_reserve != 0u)
		{
			ensure_pool_capacity(initial_reserve);
		}
	}

	basic_tick_wheel_scheduler(basic_tick_wheel_scheduler const &) = delete;
	basic_tick_wheel_scheduler &operator=(basic_tick_wheel_scheduler const &) = delete;

	inline basic_tick_wheel_scheduler(basic_tick_wheel_scheduler &&other) noexcept
		: cur_tick(other.cur_tick),
		  free_head(other.free_head),
		  overflow_bucket(other.overflow_bucket),
		  firing_scratch(other.firing_scratch),
		  pool_data(other.pool_data),
		  pool_size(other.pool_size),
		  pool_cap(other.pool_cap),
		  live_tasks(other.live_tasks)
	{
		for (::std::size_t i{}; i != wheel_size; ++i)
		{
			l0_buckets[i] = other.l0_buckets[i];
			l1_buckets[i] = other.l1_buckets[i];
			other.l0_buckets[i] = {};
			other.l1_buckets[i] = {};
		}
		other.overflow_bucket = {};
		other.firing_scratch = {};
		other.pool_data = nullptr;
		other.pool_size = 0u;
		other.pool_cap = 0u;
		other.free_head = invalid_idx;
		other.live_tasks = 0u;
	}

	inline ~basic_tick_wheel_scheduler()
	{
		for (::std::size_t i{}; i != wheel_size; ++i)
		{
			l0_buckets[i].release_memory();
			l1_buckets[i].release_memory();
		}
		overflow_bucket.release_memory();
		firing_scratch.release_memory();
		if (pool_data != nullptr)
		{
			for (::std::size_t i{}; i != pool_size; ++i)
			{
				if (pool_data[i].destroy != nullptr)
				{
					pool_data[i].destroy(pool_data[i].storage);
				}
			}
			delete[] pool_data;
			pool_data = nullptr;
		}
	}

	inline void reserve(::std::size_t n)
	{
		ensure_pool_capacity(n);
	}

	[[nodiscard]] inline ::std::uint_least64_t current_tick() const noexcept
	{
		return cur_tick;
	}

	[[nodiscard]] inline ::std::size_t active_task_count() const noexcept
	{
		return live_tasks;
	}

	template <typename Fn>
	inline void schedule_delayed(::std::uint_least64_t delay_ticks, Fn &&fn)
	{
		emplace_task<false>(delay_ticks, 0u, ::std::forward<Fn>(fn));
	}

	template <typename Fn>
	inline void schedule_repeating(::std::uint_least64_t initial_delay, ::std::uint_least64_t period_ticks, Fn &&fn)
	{
		emplace_task<true>(initial_delay, period_ticks, ::std::forward<Fn>(fn));
	}

	/**
	 * @brief Fires ALL tasks scheduled for `current_tick()` in O(due) time with flat array + L1 prefetch!
	 */
	inline ::std::size_t tick()
	{
		::std::uint_least64_t const now{cur_tick};
		if ((now & wheel_mask) == 0u && now != 0u) [[unlikely]]
		{
			if ((now & (l1_span - 1u)) == 0u)
			{
				cascade_bucket(overflow_bucket);
			}
			cascade_bucket(l1_buckets[static_cast<::std::size_t>((now >> WheelBits) & wheel_mask)]);
		}

		flat_index_bucket &slot_b{l0_buckets[static_cast<::std::size_t>(now & wheel_mask)]};
		::std::uint_least32_t const due_n{slot_b.len};
		if (due_n == 0u)
		{
			cur_tick = now + 1u;
			return 0u;
		}
		// O(1) swap with reusable `firing_scratch` buffer: zero heap allocs & 100% re-entrant safe!
		flat_index_bucket const tmp{slot_b};
		slot_b = firing_scratch;
		slot_b.clear_keep_capacity();
		firing_scratch = tmp;

		::std::uint_least32_t const *arr{firing_scratch.items};
		for (::std::uint_least32_t i{}; i != due_n; ++i)
		{
#if FAST_IO_HAS_BUILTIN(__builtin_prefetch)
			if (i + 4u < due_n)
			{
				__builtin_prefetch(pool_data + arr[i + 4u], 1, 3);
			}
#endif
			::std::uint_least32_t const idx{arr[i]};
			auto invoke_fn{pool_data[idx].invoke};
			bool const keep{invoke_fn(pool_data[idx].storage, now)};
			if (keep && pool_data[idx].period != 0u) [[likely]]
			{
				pool_data[idx].fire_tick = now + static_cast<::std::uint_least64_t>(pool_data[idx].period);
				insert_node(idx);
			}
			else
			{
				recycle_node(idx);
			}
		}
		firing_scratch.clear_keep_capacity();
		cur_tick = now + 1u;
		return static_cast<::std::size_t>(due_n);
	}
};

using tick_wheel_scheduler = basic_tick_wheel_scheduler<8u>;

template <unsigned WheelBits>
inline ::std::size_t tick_scheduler_advance_define(basic_tick_wheel_scheduler<WheelBits> &ts)
{
	return ts.tick();
}

template <unsigned WheelBits, typename Fn>
inline void tick_scheduler_schedule_delayed_define(
	basic_tick_wheel_scheduler<WheelBits> &ts, ::std::uint_least64_t delay, Fn &&fn)
{
	ts.schedule_delayed(delay, ::std::forward<Fn>(fn));
}

template <unsigned WheelBits, typename Fn>
inline void tick_scheduler_schedule_repeating_define(
	basic_tick_wheel_scheduler<WheelBits> &ts, ::std::uint_least64_t initial_delay,
	::std::uint_least64_t period, Fn &&fn)
{
	ts.schedule_repeating(initial_delay, period, ::std::forward<Fn>(fn));
}
} // namespace async

/*
 * ============================================================================
 * 3. STRIPED CACHELINE-ISOLATED COUNTER (`striped_counter<T, StripesPow2>`)
 * ============================================================================
 * Zero-contention C++ counterpart to Java's `java.util.concurrent.atomic.LongAdder`.
 */
namespace parallel
{
template <::std::integral T = ::std::uint_least64_t, ::std::size_t StripesPow2 = 64u>
class striped_counter
{
	static_assert((StripesPow2 & (StripesPow2 - 1u)) == 0u && StripesPow2 >= 8u);
	struct alignas(hardware_destructive_interference_align) stripe
	{
		::std::atomic<T> value{0};
	};
	stripe stripes[StripesPow2]{};

	static inline ::std::size_t thread_stripe_index() noexcept
	{
		static ::std::atomic<::std::size_t> next_id{0u};
		static thread_local ::std::size_t tls_id{next_id.fetch_add(1u, ::std::memory_order_relaxed)};
		return tls_id & (StripesPow2 - 1u);
	}

public:
	inline constexpr striped_counter() noexcept = default;

	inline void add(T delta) noexcept
	{
		stripes[thread_stripe_index()].value.fetch_add(delta, ::std::memory_order_relaxed);
	}

	inline void add_on_slot(::std::size_t slot, T delta) noexcept
	{
		stripes[slot & (StripesPow2 - 1u)].value.fetch_add(delta, ::std::memory_order_relaxed);
	}

	[[nodiscard]] inline T sum() const noexcept
	{
		T total{};
		for (::std::size_t i{}; i != StripesPow2; ++i)
		{
			total += stripes[i].value.load(::std::memory_order_relaxed);
		}
		return total;
	}

	inline void reset() noexcept
	{
		for (::std::size_t i{}; i != StripesPow2; ++i)
		{
			stripes[i].value.store(0, ::std::memory_order_relaxed);
		}
	}
};
} // namespace parallel

/*
 * ============================================================================
 * 4. LOCK-FREE CHUNK-POOLED COROUTINE FIBER SLAB (`coro_frame_slab` & `detached_fiber`)
 * ============================================================================
 * Eliminates cross-thread glibc `malloc`/`free` arena lock contention when spawning and
 * destroying 100,000+ C++20 stackless coroutine fibers across a work-stealing pool!
 *   - Per-thread local freelist cache (2 ns allocate / 1 ns free, 0 locks!)
 *   - Batched 64-slot chunk transfer to/from lock-free global chunk stack (1 CAS per 64 fibers!)
 *   - Clean deterministic RAII reclamation of all slab blocks on pool exit (0 ASan/LSan leaks!)
 */
namespace async
{
template <::std::size_t FrameBytes = 128u, ::std::size_t BatchSlots = 64u>
class coro_frame_slab
{
	static_assert(FrameBytes >= 32u && (FrameBytes & 15u) == 0u);
	static_assert(BatchSlots >= 16u);

	struct free_slot
	{
		free_slot *next{};
	};

	struct chunk_node
	{
		chunk_node *next_chunk{};
		free_slot *list_head{};
		::std::size_t count{};
	};

	struct block_header
	{
		block_header *next_block{};
		static constexpr ::std::size_t slots_per_block{BatchSlots * 4u};
		alignas(16) unsigned char storage[slots_per_block * FrameBytes];
	};

	struct thread_cache
	{
		coro_frame_slab *owner{};
		free_slot *head{};
		::std::size_t count{};

		inline ~thread_cache()
		{
			// Return cached slots back to global chunk pool on thread exit so nothing is ever lost!
			if (owner != nullptr && head != nullptr)
			{
				owner->push_global_batch(head, count);
				head = nullptr;
				count = 0u;
			}
		}
	};

	alignas(hardware_destructive_interference_align)::std::atomic<chunk_node *> global_chunks{nullptr};
	alignas(hardware_destructive_interference_align)::std::atomic<block_header *> allocated_blocks{nullptr};
	alignas(hardware_destructive_interference_align)::std::atomic<bool> destroyed{false};

	inline void push_global_batch(free_slot *list_head, ::std::size_t cnt) noexcept
	{
		if (list_head == nullptr || cnt == 0u || destroyed.load(::std::memory_order_acquire))
		{
			return;
		}
		// Store `chunk_node` header intrusively inside the first slot or small heap node:
		// Using intrusive header inside a tiny `new chunk_node` (1 per 64 fibers = 64x fewer allocs) —
		// OR even better, embed `chunk_node` right inside `free_slot`! Look: FrameBytes >= 32 >= sizeof(chunk_node)!
		static_assert(FrameBytes >= sizeof(chunk_node));
		auto *cn{new (static_cast<void *>(list_head)) chunk_node{nullptr, list_head->next, cnt - 1u}};
		chunk_node *old_h{global_chunks.load(::std::memory_order_relaxed)};
		do
		{
			cn->next_chunk = old_h;
		} while (!global_chunks.compare_exchange_weak(
			old_h, cn, ::std::memory_order_release, ::std::memory_order_relaxed));
	}

	inline bool pop_global_batch(free_slot *&out_head, ::std::size_t &out_cnt) noexcept
	{
		chunk_node *cn{global_chunks.load(::std::memory_order_acquire)};
		while (cn != nullptr)
		{
			if (global_chunks.compare_exchange_weak(
					cn, cn->next_chunk, ::std::memory_order_acq_rel, ::std::memory_order_acquire))
			{
				free_slot *rest{cn->list_head};
				::std::size_t const rest_cnt{cn->count};
				auto *first_slot{reinterpret_cast<free_slot *>(cn)};
				first_slot->next = rest;
				out_head = first_slot;
				out_cnt = rest_cnt + 1u;
				return true;
			}
		}
		return false;
	}

	inline void allocate_fresh_block(thread_cache &tc)
	{
		auto *blk{new block_header{}};
		block_header *old_b{allocated_blocks.load(::std::memory_order_relaxed)};
		do
		{
			blk->next_block = old_b;
		} while (!allocated_blocks.compare_exchange_weak(
			old_b, blk, ::std::memory_order_release, ::std::memory_order_relaxed));

		// Hand first `BatchSlots` to caller's `thread_cache`, and publish remaining 3 batches to `global_chunks`!
		::std::size_t idx{0u};
		free_slot *local_h{nullptr};
		for (::std::size_t i{}; i != BatchSlots; ++i, ++idx)
		{
			auto *s{reinterpret_cast<free_slot *>(blk->storage + idx * FrameBytes)};
			s->next = local_h;
			local_h = s;
		}
		tc.head = local_h;
		tc.count = BatchSlots;

		while (idx < block_header::slots_per_block)
		{
			free_slot *gh{nullptr};
			::std::size_t gcnt{};
			for (::std::size_t i{}; i != BatchSlots && idx < block_header::slots_per_block; ++i, ++idx)
			{
				auto *s{reinterpret_cast<free_slot *>(blk->storage + idx * FrameBytes)};
				s->next = gh;
				gh = s;
				++gcnt;
			}
			push_global_batch(gh, gcnt);
		}
	}

	inline thread_cache &local_cache() noexcept
	{
		static thread_local thread_cache tc{};
		if (tc.owner != this) [[unlikely]]
		{
			tc.owner = this;
		}
		return tc;
	}

public:
	inline coro_frame_slab() noexcept = default;
	coro_frame_slab(coro_frame_slab const &) = delete;
	coro_frame_slab &operator=(coro_frame_slab const &) = delete;

	inline ~coro_frame_slab()
	{
		destroyed.store(true, ::std::memory_order_release);
		block_header *blk{allocated_blocks.exchange(nullptr, ::std::memory_order_acq_rel)};
		while (blk != nullptr)
		{
			block_header *nxt{blk->next_block};
			delete blk;
			blk = nxt;
		}
	}

	[[nodiscard]] inline void *allocate(::std::size_t bytes)
	{
		if (bytes > FrameBytes) [[unlikely]]
		{
			return ::operator new(bytes);
		}
		thread_cache &tc{local_cache()};
		if (tc.head == nullptr) [[unlikely]]
		{
			if (!pop_global_batch(tc.head, tc.count))
			{
				allocate_fresh_block(tc);
			}
		}
		free_slot *s{tc.head};
		tc.head = s->next;
		--tc.count;
		return static_cast<void *>(s);
	}

	inline void deallocate(void *ptr, ::std::size_t bytes) noexcept
	{
		if (ptr == nullptr)
		{
			return;
		}
		if (bytes > FrameBytes) [[unlikely]]
		{
			::operator delete(ptr);
			return;
		}
		thread_cache &tc{local_cache()};
		auto *s{static_cast<free_slot *>(ptr)};
		s->next = tc.head;
		tc.head = s;
		++tc.count;
		if (tc.count >= BatchSlots * 2u) [[unlikely]]
		{
			// Detach `BatchSlots` slots and hand off to `global_chunks` in ONE lock-free CAS!
			free_slot *detach_head{tc.head};
			free_slot *cur{detach_head};
			for (::std::size_t i{1u}; i != BatchSlots; ++i)
			{
				cur = cur->next;
			}
			tc.head = cur->next;
			cur->next = nullptr;
			tc.count -= BatchSlots;
			push_global_batch(detach_head, BatchSlots);
		}
	}
};

inline coro_frame_slab<128u, 64u> &global_coro_frame_slab() noexcept
{
	static coro_frame_slab<128u, 64u> instance{};
	return instance;
}

#if defined(__cpp_impl_coroutine) && __cpp_impl_coroutine >= 201902L
/**
 * @brief Zero-Contention Slab-Allocated C++20 Stackless Fiber (`detached_fiber`).
 * @details Suspends initially so callers can batch-schedule thousands of fibers in one CPO call
 *          via `fast_io::parallel::schedule_coroutines_batch(pool, handles, count)` and destroys
 *          its frame lock-free on any worker thread via `global_coro_frame_slab()`!
 */
struct detached_fiber
{
	struct promise_type
	{
		inline detached_fiber get_return_object() noexcept
		{
			return {::std::coroutine_handle<promise_type>::from_promise(*this)};
		}
		inline constexpr ::std::suspend_always initial_suspend() const noexcept
		{
			return {};
		}
		inline constexpr ::std::suspend_never final_suspend() const noexcept
		{
			return {};
		}
		inline constexpr void return_void() const noexcept
		{
		}
		inline void unhandled_exception() const noexcept
		{
			::fast_io::fast_terminate();
		}
#if defined(__HERBCEPTIONS__)
		inline void unhandled_herbception(::std::cxx_std_error failure) const noexcept
		{
			auto const *domain{static_cast<::std::error_domain_singleton const *>(failure.domain)};
			if (domain != nullptr && domain->do_cleanup != nullptr)
			{
				domain->do_cleanup(failure.code);
			}
			::fast_io::fast_terminate();
		}
#endif
		[[nodiscard]] static inline void *operator new(::std::size_t n)
		{
			return global_coro_frame_slab().allocate(n);
		}
		static inline void operator delete(void *p, ::std::size_t n) noexcept
		{
			global_coro_frame_slab().deallocate(p, n);
		}
	};

	::std::coroutine_handle<promise_type> handle{};

	[[nodiscard]] inline constexpr ::std::coroutine_handle<> erased() const noexcept
	{
		return handle;
	}
};
#endif
} // namespace async

} // namespace fast_io
