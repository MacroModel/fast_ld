#pragma once

#if defined(FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER)
#if defined(__linux__) && defined(__NR_futex)
#include <linux/futex.h>
#elif defined(__FreeBSD__) && __has_include(<sys/umtx.h>)
#include <sys/types.h>
#include <sys/umtx.h>
#define FAST_IO_HAS_FREEBSD_UMTX 1
#elif defined(__OpenBSD__) && __has_include(<sys/futex.h>)
#include <sys/types.h>
#include <sys/futex.h>
#define FAST_IO_HAS_OPENBSD_FUTEX 1
#endif
#if defined(__APPLE__)
extern "C" int __ulock_wait(::std::uint_least32_t, void *, ::std::uint_least64_t, ::std::uint_least32_t) noexcept;
extern "C" int __ulock_wake(::std::uint_least32_t, void *, ::std::uint_least64_t) noexcept;
#define FAST_IO_HAS_DARWIN_ULOCK 1
#endif
#if (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && __has_include(<immintrin.h>)
#include <immintrin.h>
#endif
#endif

namespace fast_io
{

#if defined(FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER)

namespace details::scheduler_impl
{

#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
extern "C" FAST_IO_DLLIMPORT void *FAST_IO_WINSTDCALL CreateEventA(
	::fast_io::win32::security_attributes *, int, int, char const *) noexcept;
extern "C" FAST_IO_DLLIMPORT void *FAST_IO_WINSTDCALL CreateEventW(
	::fast_io::win32::security_attributes *, int, int, char16_t const *) noexcept;
extern "C" FAST_IO_DLLIMPORT int FAST_IO_WINSTDCALL SetEvent(void *) noexcept;
#endif

/**
 * @brief Hardware pipeline & SMT contention yield/pause hint covering ALL Linux kernel `arch/` ISAs!
 */
inline void cpu_relax_pause() noexcept
{
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#if defined(_MSC_VER) || defined(__SSE2__)
	_mm_pause();
#else
	__asm__ __volatile__("rep; nop" ::: "memory");
#endif
#elif defined(__aarch64__) && !defined(_MSC_VER)
	__asm__ __volatile__("isb\n\tyield" ::: "memory");
#elif (defined(__arm__) || defined(_M_ARM) || defined(_M_ARM64)) && !defined(_MSC_VER)
#if (defined(__ARM_ARCH) && __ARM_ARCH >= 7) || defined(__ARM_ARCH_6K__) || defined(__ARM_ARCH_6ZK__)
	__asm__ __volatile__("yield" ::: "memory");
#else
	::std::atomic_signal_fence(::std::memory_order_seq_cst);
#endif
#elif defined(__riscv) && !defined(_MSC_VER)
	__asm__ __volatile__(".insn i 0x0F, 0, x0, x0, 0x010" ::: "memory");
#elif (defined(__powerpc64__) || defined(__ppc64__) || defined(_ARCH_PPC64) || defined(__powerpc__) || defined(__ppc__)) && !defined(_MSC_VER)
	__asm__ __volatile__("or 27,27,27" ::: "memory");
#elif (defined(__s390x__) || defined(__s390__)) && !defined(_MSC_VER)
	__asm__ __volatile__("nop 0" ::: "memory");
#elif defined(__loongarch__) && !defined(_MSC_VER)
	__asm__ __volatile__("dbar 0" ::: "memory");
#elif defined(__mips__) && !defined(_MSC_VER)
	__asm__ __volatile__("sll $0, $0, 3" ::: "memory");
#elif defined(__sparcv9) || (defined(__sparc__) && defined(__arch64__))
	__asm__ __volatile__("rd %%ccr, %%g0" ::: "memory");
#elif defined(__alpha__)
	__asm__ __volatile__("mb" ::: "memory");
#else
	::std::atomic_signal_fence(::std::memory_order_seq_cst);
#endif
}

[[nodiscard]] inline constexpr ::std::uint_least32_t xorshift32_step(::std::uint_least32_t &state) noexcept
{
	::std::uint_least32_t x{state == 0u ? 0x9E3779B9u : state};
	x ^= x << 13u;
	x ^= x >> 17u;
	x ^= x << 5u;
	state = x;
	return x;
}

struct task_slot
{
	::fast_io::parallel::task_leaf_fn fn{};
	void *ctx{};
	::fast_io::parallel::task_kind kind{::fast_io::parallel::task_kind::compute};
};

struct atomic_task_slot
{
	using kind_uint_type = ::std::underlying_type_t<::fast_io::parallel::task_kind>;
	::std::uintptr_t fn_raw;
	void *ctx;
	kind_uint_type kind_raw;

	inline void store_relaxed(task_slot const &item) noexcept
	{
		auto const fn_v{reinterpret_cast<::std::uintptr_t>(item.fn)};
		auto const kind_v{static_cast<kind_uint_type>(item.kind)};
#if defined(__GNUC__) || defined(__clang__)
		__atomic_store_n(__builtin_addressof(fn_raw), fn_v, __ATOMIC_RELAXED);
		__atomic_store_n(__builtin_addressof(ctx), item.ctx, __ATOMIC_RELAXED);
		__atomic_store_n(__builtin_addressof(kind_raw), kind_v, __ATOMIC_RELAXED);
#else
		::std::atomic_ref<::std::uintptr_t>{fn_raw}.store(fn_v, ::std::memory_order_relaxed);
		::std::atomic_ref<void *>{ctx}.store(item.ctx, ::std::memory_order_relaxed);
		::std::atomic_ref<kind_uint_type>{kind_raw}.store(kind_v, ::std::memory_order_relaxed);
#endif
	}

	[[nodiscard]] inline task_slot load_relaxed() const noexcept
	{
#if defined(__GNUC__) || defined(__clang__)
		return {
			reinterpret_cast<::fast_io::parallel::task_leaf_fn>(
				__atomic_load_n(__builtin_addressof(fn_raw), __ATOMIC_RELAXED)),
			__atomic_load_n(__builtin_addressof(ctx), __ATOMIC_RELAXED),
			static_cast<::fast_io::parallel::task_kind>(
				__atomic_load_n(__builtin_addressof(kind_raw), __ATOMIC_RELAXED))};
#else
		auto &self{*const_cast<atomic_task_slot *>(this)};
		return {
			reinterpret_cast<::fast_io::parallel::task_leaf_fn>(
				::std::atomic_ref<::std::uintptr_t>{self.fn_raw}.load(::std::memory_order_relaxed)),
			::std::atomic_ref<void *>{self.ctx}.load(::std::memory_order_relaxed),
			static_cast<::fast_io::parallel::task_kind>(
				::std::atomic_ref<kind_uint_type>{self.kind_raw}.load(::std::memory_order_relaxed))};
#endif
	}
};

/**
 * @brief Single-Owner LIFO / Multi-Thief FIFO C++20 Chase-Lev Deque (Lê et al., PPoPP 2013) with uninitialized ring storage.
 * @details Uses trivial `atomic_task_slot` words inside a trivial active-member union so:
 *          1. Pool startup touches ONLY `top` and `bottom` (2 cachelines, zero minor 4 KiB page faults).
 *          2. Speculative thief reads in `steal()` before `top.compare_exchange_strong` are C++20/TSan data-race-free
 *             against concurrent owner `push()` wraparound writes (`[intro.races]`), while `bottom.store(..., release)`
 *             synchronizes with `bottom.load(..., seq_cst)` with zero extra x86-64 fences on empty steals.
 */
template <::std::size_t CapacityPow2 = 1024u>
class alignas(hardware_destructive_interference_align) chase_lev_deque
{
	static_assert((CapacityPow2 & (CapacityPow2 - 1u)) == 0u);
	alignas(hardware_destructive_interference_align)::std::atomic<::std::ptrdiff_t> top{0};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::ptrdiff_t> bottom{0};
	union ring_storage_u
	{
		unsigned char uninit_tag{};
		atomic_task_slot slots[CapacityPow2];
		inline constexpr ring_storage_u() noexcept : uninit_tag{}
		{
		}
	} ring{};

public:
	inline constexpr chase_lev_deque() noexcept = default;

	[[nodiscard]] inline bool push(task_slot const &item) noexcept
	{
		::std::ptrdiff_t const b{bottom.load(::std::memory_order_relaxed)};
		::std::ptrdiff_t const t{top.load(::std::memory_order_acquire)};
		if (b - t >= static_cast<::std::ptrdiff_t>(CapacityPow2)) [[unlikely]]
		{
			return false;
		}
		ring.slots[static_cast<::std::size_t>(b) & (CapacityPow2 - 1u)].store_relaxed(item);
		bottom.store(b + 1, ::std::memory_order_release);
		return true;
	}

	[[nodiscard]] inline bool pop(task_slot &out) noexcept
	{
		::std::ptrdiff_t const b{bottom.load(::std::memory_order_relaxed) - 1};
		bottom.store(b, ::std::memory_order_seq_cst);
		::std::ptrdiff_t t{top.load(::std::memory_order_seq_cst)};
		if (t <= b)
		{
			task_slot const tmp{ring.slots[static_cast<::std::size_t>(b) & (CapacityPow2 - 1u)].load_relaxed()};
			if (t == b)
			{
				if (!top.compare_exchange_strong(t, t + 1, ::std::memory_order_seq_cst, ::std::memory_order_relaxed))
				{
					bottom.store(b + 1, ::std::memory_order_relaxed);
					return false;
				}
				bottom.store(b + 1, ::std::memory_order_relaxed);
			}
			out = tmp;
			return true;
		}
		bottom.store(b + 1, ::std::memory_order_relaxed);
		return false;
	}

	[[nodiscard]] inline bool steal(task_slot &out) noexcept
	{
		::std::ptrdiff_t t{top.load(::std::memory_order_seq_cst)};
		::std::ptrdiff_t const b{bottom.load(::std::memory_order_seq_cst)};
		if (t < b)
		{
			task_slot const tmp{ring.slots[static_cast<::std::size_t>(t) & (CapacityPow2 - 1u)].load_relaxed()};
			if (!top.compare_exchange_strong(t, t + 1, ::std::memory_order_seq_cst, ::std::memory_order_relaxed))
			{
				return false;
			}
			out = tmp;
			return true;
		}
		return false;
	}

	[[nodiscard]] inline bool empty_approx() const noexcept
	{
		return bottom.load(::std::memory_order_relaxed) <= top.load(::std::memory_order_relaxed);
	}

	[[nodiscard]] inline ::std::ptrdiff_t size_approx() const noexcept
	{
		return bottom.load(::std::memory_order_relaxed) - top.load(::std::memory_order_relaxed);
	}
};

[[nodiscard]] inline constexpr unsigned ctz64_rotated(::std::uint_least64_t mask, unsigned rot) noexcept
{
	rot &= 63u;
	::std::uint_least64_t const rmask{rot == 0u ? mask : ((mask >> rot) | (mask << (64u - rot)))};
#if FAST_IO_HAS_BUILTIN(__builtin_ctzll)
	unsigned const rel{static_cast<unsigned>(__builtin_ctzll(rmask))};
#else
	unsigned rel{};
	while (((rmask >> rel) & 1u) == 0u)
	{
		++rel;
	}
#endif
	return (rel + rot) & 63u;
}

[[nodiscard]] inline constexpr unsigned popcount64_fast(::std::uint_least64_t x) noexcept
{
#if FAST_IO_HAS_BUILTIN(__builtin_popcountll)
	return static_cast<unsigned>(__builtin_popcountll(x));
#else
	unsigned c{};
	while (x != 0u)
	{
		x &= (x - 1u);
		++c;
	}
	return c;
#endif
}

template <::std::size_t CapacityPow2 = 4096u>
class alignas(hardware_destructive_interference_align) strided_mpmc_ring
{
	static_assert((CapacityPow2 & (CapacityPow2 - 1u)) == 0u);
	static_assert(CapacityPow2 >= 64u);
	struct alignas(32) cell_type
	{
		::std::atomic<::std::size_t> seq{};
		task_slot data{};
	};
	static inline constexpr ::std::size_t slot_index(::std::size_t pos) noexcept
	{
		// Odd multiplier 9 is coprime to 2^k (bijection) and places consecutive positions 288B (4.5 cachelines) apart!
		return (pos * 9u) & (CapacityPow2 - 1u);
	}
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> enqueue_pos{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> dequeue_pos{0u};
	cell_type buffer[CapacityPow2];

public:
	inline strided_mpmc_ring() noexcept
	{
		for (::std::size_t i{}; i != CapacityPow2; ++i)
		{
			buffer[slot_index(i)].seq.store(i, ::std::memory_order_relaxed);
		}
	}

	[[nodiscard]] inline bool push(task_slot const &item) noexcept
	{
		cell_type *cell{};
		::std::size_t pos{enqueue_pos.load(::std::memory_order_relaxed)};
		for (;;)
		{
			cell = __builtin_addressof(buffer[slot_index(pos)]);
			::std::size_t const seq{cell->seq.load(::std::memory_order_acquire)};
			auto const dif{static_cast<::std::ptrdiff_t>(seq) - static_cast<::std::ptrdiff_t>(pos)};
			if (dif == 0)
			{
				if (enqueue_pos.compare_exchange_weak(
						pos, pos + 1u, ::std::memory_order_seq_cst, ::std::memory_order_relaxed))
				{
					break;
				}
			}
			else if (dif < 0)
			{
				return false;
			}
			else
			{
				pos = enqueue_pos.load(::std::memory_order_relaxed);
			}
		}
		cell->data = item;
		cell->seq.store(pos + 1u, ::std::memory_order_release);
		return true;
	}

	[[nodiscard]] inline ::std::size_t push_batch(
		::fast_io::parallel::task_leaf_fn fn, void *const *ctxs, ::std::size_t count, ::fast_io::parallel::task_kind kind) noexcept
	{
		if (count == 0u)
		{
			return 0u;
		}
		::std::size_t const limit{count < 64u ? count : 64u};
		::std::size_t pos{enqueue_pos.load(::std::memory_order_relaxed)};
		for (;;)
		{
			::std::size_t ready{};
			bool contended{false};
			while (ready < limit)
			{
				cell_type const &c{buffer[slot_index(pos + ready)]};
				::std::size_t const seq{c.seq.load(::std::memory_order_acquire)};
				auto const dif{static_cast<::std::ptrdiff_t>(seq) - static_cast<::std::ptrdiff_t>(pos + ready)};
				if (dif == 0)
				{
					++ready;
				}
				else if (dif < 0)
				{
					break;
				}
				else
				{
					contended = true;
					break;
				}
			}
			if (contended)
			{
				pos = enqueue_pos.load(::std::memory_order_relaxed);
				continue;
			}
			if (ready == 0u)
			{
				return 0u;
			}
			if (enqueue_pos.compare_exchange_weak(
					pos, pos + ready, ::std::memory_order_seq_cst, ::std::memory_order_relaxed))
			{
				for (::std::size_t i{}; i != ready; ++i)
				{
					cell_type &c{buffer[slot_index(pos + i)]};
					c.data = {fn, ctxs[i], kind};
					c.seq.store(pos + i + 1u, ::std::memory_order_release);
				}
				return ready;
			}
		}
	}

	[[nodiscard]] inline bool pop(task_slot &out) noexcept
	{
		cell_type *cell{};
		::std::size_t pos{dequeue_pos.load(::std::memory_order_relaxed)};
		for (;;)
		{
			cell = __builtin_addressof(buffer[slot_index(pos)]);
			::std::size_t const seq{cell->seq.load(::std::memory_order_acquire)};
			auto const dif{static_cast<::std::ptrdiff_t>(seq) - static_cast<::std::ptrdiff_t>(pos + 1u)};
			if (dif == 0)
			{
				if (dequeue_pos.compare_exchange_weak(
						pos, pos + 1u, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
				{
					break;
				}
			}
			else if (dif < 0)
			{
				return false;
			}
			else
			{
				pos = dequeue_pos.load(::std::memory_order_relaxed);
			}
		}
		out = cell->data;
		cell->seq.store(pos + CapacityPow2, ::std::memory_order_release);
		return true;
	}

	[[nodiscard]] inline ::std::size_t pop_batch(task_slot *out, ::std::size_t max_n) noexcept
	{
		if (max_n == 0u)
		{
			return 0u;
		}
		::std::size_t pos{dequeue_pos.load(::std::memory_order_relaxed)};
		for (;;)
		{
			::std::size_t const enq{enqueue_pos.load(::std::memory_order_relaxed)};
			auto const avail{static_cast<::std::ptrdiff_t>(enq) - static_cast<::std::ptrdiff_t>(pos)};
			if (avail <= 0)
			{
				return 0u;
			}
			::std::size_t target{1u};
			if (avail >= 4)
			{
				::std::size_t const half{static_cast<::std::size_t>(avail) >> 1u};
				target = half < max_n ? half : max_n;
			}
			::std::size_t ready{};
			bool contended{false};
			while (ready < target)
			{
				cell_type const &c{buffer[slot_index(pos + ready)]};
				::std::size_t const seq{c.seq.load(::std::memory_order_acquire)};
				auto const dif{static_cast<::std::ptrdiff_t>(seq) - static_cast<::std::ptrdiff_t>(pos + ready + 1u)};
				if (dif == 0)
				{
					++ready;
				}
				else if (dif < 0)
				{
					break;
				}
				else
				{
					contended = true;
					break;
				}
			}
			if (contended)
			{
				pos = dequeue_pos.load(::std::memory_order_relaxed);
				continue;
			}
			if (ready == 0u)
			{
				return 0u;
			}
			if (dequeue_pos.compare_exchange_weak(
					pos, pos + ready, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
			{
				for (::std::size_t i{}; i != ready; ++i)
				{
					cell_type &c{buffer[slot_index(pos + i)]};
					out[i] = c.data;
					c.seq.store(pos + i + CapacityPow2, ::std::memory_order_release);
				}
				return ready;
			}
		}
	}

	[[nodiscard]] inline bool empty_approx() const noexcept
	{
		return enqueue_pos.load(::std::memory_order_relaxed) == dequeue_pos.load(::std::memory_order_relaxed);
	}

	[[nodiscard]] inline bool empty_seq_cst() const noexcept
	{
		return enqueue_pos.load(::std::memory_order_seq_cst) == dequeue_pos.load(::std::memory_order_seq_cst);
	}
};

struct alignas(hardware_destructive_interference_align) worker_shard_cursor
{
	::std::atomic<::std::uint_least64_t> packed_bounds{};
	::std::atomic<::std::size_t> next_idx{};
	::std::size_t end_idx{};
};

[[nodiscard]] inline constexpr ::std::uint_least64_t pack_rel_bounds(
	::std::uint_least32_t lo, ::std::uint_least32_t hi) noexcept
{
	return (static_cast<::std::uint_least64_t>(hi) << 32u) | static_cast<::std::uint_least64_t>(lo);
}

struct range_batch_descriptor
{
	::fast_io::parallel::range_leaf_fn fn{};
	void *ctx{};
	::std::size_t first{};
	::std::size_t last{};
	::std::size_t grain{};
	::std::size_t num_participants{};
	::std::size_t l3_clusters{1u};
	::std::size_t numa_nodes{1u};
	::fast_io::parallel::schedule_kind kind{};
	bool use_packed_split{};
	::std::size_t const *aff_boundaries{};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::uint_least64_t> slice_claimed_mask[3]{};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> guided_cursor{};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> completed_span{};
	alignas(hardware_destructive_interference_align) mutable ::std::atomic<::std::size_t> in_flight{};
	alignas(hardware_destructive_interference_align)::std::atomic<bool> closed{true};
	worker_shard_cursor *shards{};
};

[[nodiscard]] inline bool claim_front_packed(
	worker_shard_cursor &own, ::std::uint_least32_t claim_step,
	::std::uint_least32_t &out_b, ::std::uint_least32_t &out_e) noexcept
{
	::std::uint_least64_t cur{own.packed_bounds.load(::std::memory_order_relaxed)};
	for (;;)
	{
		::std::uint_least32_t const lo{static_cast<::std::uint_least32_t>(cur)};
		::std::uint_least32_t const hi{static_cast<::std::uint_least32_t>(cur >> 32u)};
		if (lo >= hi)
		{
			return false;
		}
		::std::uint_least32_t const rem{hi - lo};
		::std::uint_least32_t const take{rem < claim_step ? rem : claim_step};
		::std::uint_least64_t const nxt{pack_rel_bounds(lo + take, hi)};
		if (own.packed_bounds.compare_exchange_weak(
				cur, nxt, ::std::memory_order_relaxed, ::std::memory_order_relaxed)) [[likely]]
		{
			out_b = lo;
			out_e = lo + take;
			return true;
		}
	}
}

[[nodiscard]] inline bool steal_half_back_packed(
	worker_shard_cursor &victim, ::std::uint_least32_t min_grain,
	::std::uint_least32_t &out_b, ::std::uint_least32_t &out_e) noexcept
{
	::std::uint_least64_t cur{victim.packed_bounds.load(::std::memory_order_acquire)};
	for (;;)
	{
		::std::uint_least32_t const lo{static_cast<::std::uint_least32_t>(cur)};
		::std::uint_least32_t const hi{static_cast<::std::uint_least32_t>(cur >> 32u)};
		if (lo >= hi)
		{
			return false;
		}
		::std::uint_least32_t const rem{hi - lo};
		::std::uint_least32_t steal_cnt{rem >> 1u};
		if (steal_cnt < min_grain)
		{
			steal_cnt = rem < min_grain ? rem : min_grain;
		}
		::std::uint_least32_t const new_hi{hi - steal_cnt};
		::std::uint_least64_t const nxt{pack_rel_bounds(lo, new_hi)};
		if (victim.packed_bounds.compare_exchange_weak(
				cur, nxt, ::std::memory_order_acq_rel, ::std::memory_order_acquire)) [[likely]]
		{
			out_b = new_hi;
			out_e = hi;
			return true;
		}
	}
}

inline void drain_own_packed_shard(
	range_batch_descriptor &job, worker_shard_cursor &own, ::std::uint_least32_t claim_step,
	::std::size_t slot, ::std::size_t &local_done) noexcept
{
	::std::uint_least32_t rb{}, re{};
	while (claim_front_packed(own, claim_step, rb, re))
	{
		job.fn(job.ctx, job.first + static_cast<::std::size_t>(rb), job.first + static_cast<::std::size_t>(re), slot);
		local_done += static_cast<::std::size_t>(re - rb);
	}
}

inline bool steal_and_tree_republish_packed(
	range_batch_descriptor &job, worker_shard_cursor &victim, ::std::uint_least32_t min_grain,
	::std::uint_least32_t claim_step, ::std::size_t slot, ::std::size_t P, ::std::size_t &local_done) noexcept
{
	::std::uint_least32_t sb{}, se{};
	if (!steal_half_back_packed(victim, min_grain, sb, se))
	{
		return false;
	}
	::std::uint_least32_t const stolen_len{se - sb};
	::std::uint_least32_t const take{stolen_len < claim_step ? stolen_len : claim_step};
	if (take >= stolen_len)
	{
		job.fn(job.ctx, job.first + static_cast<::std::size_t>(sb), job.first + static_cast<::std::size_t>(se), slot);
		local_done += static_cast<::std::size_t>(stolen_len);
		return true;
	}
	// Tree-splitting republish: expose `[sb + take, se)` in thief's own empty shard so other idle cores
	// fan out in O(log P) hops instead of contending on a single straggler victim!
	if (slot < P)
	{
		auto &own{job.shards[slot]};
		::std::uint_least64_t cur_own{own.packed_bounds.load(::std::memory_order_relaxed)};
		if (static_cast<::std::uint_least32_t>(cur_own) >= static_cast<::std::uint_least32_t>(cur_own >> 32u) &&
			own.packed_bounds.compare_exchange_strong(
				cur_own, pack_rel_bounds(sb + take, se), ::std::memory_order_release, ::std::memory_order_relaxed))
		{
			job.fn(job.ctx, job.first + static_cast<::std::size_t>(sb), job.first + static_cast<::std::size_t>(sb + take), slot);
			local_done += static_cast<::std::size_t>(take);
			drain_own_packed_shard(job, own, claim_step, slot, local_done);
			return true;
		}
	}
	// Fallback if own shard was occupied: execute `[sb, se)` directly in chunks.
	::std::uint_least32_t pos{sb};
	while (pos < se)
	{
		::std::uint_least32_t const rem{se - pos};
		::std::uint_least32_t const step{rem < claim_step ? rem : claim_step};
		job.fn(job.ctx, job.first + static_cast<::std::size_t>(pos), job.first + static_cast<::std::size_t>(pos + step), slot);
		local_done += static_cast<::std::size_t>(step);
		pos += step;
	}
	return true;
}

inline void steal_from_range_shard(
	range_batch_descriptor &job, worker_shard_cursor &victim, ::std::size_t steal_step,
	::std::size_t slot, ::std::size_t &local_done) noexcept
{
	for (;;)
	{
		::std::size_t const b{victim.next_idx.load(::std::memory_order_relaxed)};
		if (b >= victim.end_idx)
		{
			break;
		}
		::std::size_t const b2{victim.next_idx.fetch_add(steal_step, ::std::memory_order_relaxed)};
		if (b2 >= victim.end_idx)
		{
			break;
		}
		::std::size_t const e{(victim.end_idx - b2 < steal_step) ? victim.end_idx : (b2 + steal_step)};
		job.fn(job.ctx, b2, e, slot);
		local_done += (e - b2);
	}
}

inline void execute_range_participant(range_batch_descriptor &job, ::std::size_t slot) noexcept
{
	::std::size_t const P{job.num_participants};
	::std::size_t const g{job.grain};
	::std::size_t const total{job.last - job.first};
	::std::size_t local_done{};

	if (job.kind == ::fast_io::parallel::schedule_kind::numa_affinity || job.kind == ::fast_io::parallel::schedule_kind::static_balanced)
	{
		auto claim_and_run_slice = [&](::std::size_t s) noexcept {
			::std::size_t const w{s >> 6u};
			::std::uint_least64_t const bit{::std::uint_least64_t{1u} << (s & 63u)};
			if ((job.slice_claimed_mask[w].load(::std::memory_order_relaxed) & bit) != 0u)
			{
				return;
			}
			if ((job.slice_claimed_mask[w].fetch_or(bit, ::std::memory_order_relaxed) & bit) != 0u)
			{
				return;
			}
			::std::size_t const b{
				job.aff_boundaries != nullptr
					? (job.first + job.aff_boundaries[s])
					: (job.first + (s * total) / P)};
			::std::size_t const e{
				job.aff_boundaries != nullptr
					? (job.first + job.aff_boundaries[s + 1u])
					: (job.first + ((s + 1u) * total) / P)};
			if (b < e)
			{
				job.fn(job.ctx, b, e, slot);
				local_done += (e - b);
			}
		};

		if (slot < P)
		{
			claim_and_run_slice(slot);
		}
		// Only steal unclaimed slices on `numa_affinity` if stragglers remain; `static_balanced` stays 1-to-1 unless helping
		if (job.completed_span.load(::std::memory_order_relaxed) + local_done < total)
		{
			for (::std::size_t k{slot < P ? 1u : 0u}; k < P; ++k)
			{
				::std::size_t const s{(slot + k) % P};
				claim_and_run_slice(s);
				if (job.completed_span.load(::std::memory_order_relaxed) + local_done >= total)
				{
					break;
				}
			}
		}
		if (local_done != 0u)
		{
			job.completed_span.fetch_add(local_done, ::std::memory_order_release);
		}
		return;
	}

	if (job.kind == ::fast_io::parallel::schedule_kind::guided)
	{
		for (;;)
		{
			::std::size_t cur{job.guided_cursor.load(::std::memory_order_relaxed)};
			if (cur >= job.last)
			{
				break;
			}
			::std::size_t const rem{job.last - cur};
			::std::size_t span{rem / (2u * P)};
			if (span < g)
			{
				span = g;
			}
			if (span > rem)
			{
				span = rem;
			}
			if (job.guided_cursor.compare_exchange_weak(
					cur, cur + span, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
			{
				job.fn(job.ctx, cur, cur + span, slot);
				local_done += span;
			}
		}
		if (local_done != 0u)
		{
			job.completed_span.fetch_add(local_done, ::std::memory_order_release);
		}
		return;
	}

	if (job.use_packed_split)
	{
		::std::uint_least32_t const min_grain{static_cast<::std::uint_least32_t>(g)};
		// Respect caller's `grain`: never lock more than `min_grain` when `grain >= 8` (prevents skewed E-core stragglers!).
		::std::uint_least32_t claim_step{min_grain};
		if (min_grain < 8u)
		{
			::std::size_t const tiny_cap{total / (16u * P)};
			if (tiny_cap > min_grain)
			{
				claim_step = static_cast<::std::uint_least32_t>(tiny_cap > 64u ? 64u : tiny_cap);
			}
		}
		if (slot < P)
		{
			drain_own_packed_shard(job, job.shards[slot], claim_step, slot, local_done);
		}
		auto flush_local = [&]() noexcept {
			if (local_done != 0u)
			{
				job.completed_span.fetch_add(local_done, ::std::memory_order_release);
				local_done = 0u;
			}
		};
		flush_local();
		if (job.completed_span.load(::std::memory_order_relaxed) >= total)
		{
			return;
		}

		::std::size_t const clusters{job.l3_clusters > 1u ? job.l3_clusters : 1u};
		::std::size_t const nodes{job.numa_nodes > 1u ? job.numa_nodes : 1u};
		::std::uint_least32_t rng{static_cast<::std::uint_least32_t>((slot + 1u) * 0x9E3779B9u)};

		auto sweep_range = [&](::std::size_t lo_v, ::std::size_t hi_v) noexcept -> bool {
			::std::size_t const len{hi_v > lo_v ? (hi_v - lo_v) : 1u};
			::std::size_t const jit{xorshift32_step(rng) % len};
			bool stole_any{false};
			for (::std::size_t k{}; k != len; ++k)
			{
				if (job.completed_span.load(::std::memory_order_relaxed) + local_done >= total)
				{
					return false;
				}
				::std::size_t const v{lo_v + ((jit + k) % len)};
				if (v < P && v != slot &&
					steal_and_tree_republish_packed(job, job.shards[v], min_grain, claim_step, slot, P, local_done))
				{
					stole_any = true;
					flush_local();
				}
			}
			return stole_any;
		};

		if (clusters == 1u && nodes == 1u)
		{
			while (job.completed_span.load(::std::memory_order_relaxed) < total)
			{
				if (!sweep_range(0u, P))
				{
					break;
				}
			}
			flush_local();
			return;
		}

		::std::size_t const eff_slot{slot < P ? slot : (slot % P)};
		::std::size_t const my_ccx{(eff_slot * clusters) / P};
		::std::size_t const my_node{(eff_slot * nodes) / P};
		::std::size_t const ccx_lo{(my_ccx * P) / clusters};
		::std::size_t const ccx_hi{((my_ccx + 1u) * P + clusters - 1u) / clusters};
		::std::size_t const node_lo{(my_node * P) / nodes};
		::std::size_t const node_hi{((my_node + 1u) * P + nodes - 1u) / nodes};
		while (job.completed_span.load(::std::memory_order_relaxed) < total)
		{
			if (sweep_range(ccx_lo, ccx_hi < P ? ccx_hi : P))
			{
				continue;
			}
			if (nodes < clusters && sweep_range(node_lo, node_hi < P ? node_hi : P))
			{
				continue;
			}
			if (!sweep_range(0u, P))
			{
				break;
			}
		}
		flush_local();
		return;
	}

	::std::size_t steal_step{g};
	if (g < 256u)
	{
		::std::size_t const target{total / (8u * P)};
		::std::size_t const capped{target > 4096u ? 4096u : target};
		if (capped > g)
		{
			steal_step = (capped / g) * g;
		}
	}

	if (slot < P)
	{
		auto &own{job.shards[slot]};
		for (;;)
		{
			::std::size_t const b{own.next_idx.fetch_add(steal_step, ::std::memory_order_relaxed)};
			if (b >= own.end_idx)
			{
				break;
			}
			::std::size_t const e{(own.end_idx - b < steal_step) ? own.end_idx : (b + steal_step)};
			job.fn(job.ctx, b, e, slot);
			local_done += (e - b);
		}
		if (local_done != 0u)
		{
			job.completed_span.fetch_add(local_done, ::std::memory_order_release);
			local_done = 0u;
		}
	}

	if (job.completed_span.load(::std::memory_order_relaxed) >= total)
	{
		return;
	}

	::std::size_t const clusters{job.l3_clusters > 1u ? job.l3_clusters : 1u};
	::std::size_t const nodes{job.numa_nodes > 1u ? job.numa_nodes : 1u};
	::std::uint_least32_t rng{static_cast<::std::uint_least32_t>((slot + 1u) * 0x9E3779B9u)};
	if (clusters == 1u && nodes == 1u)
	{
		::std::size_t const jitter{xorshift32_step(rng) % P};
		for (::std::size_t step{}; step != P; ++step)
		{
			if (job.completed_span.load(::std::memory_order_relaxed) + local_done >= total)
			{
				break;
			}
			steal_from_range_shard(job, job.shards[(jitter + step) % P], steal_step, slot, local_done);
		}
		if (local_done != 0u)
		{
			job.completed_span.fetch_add(local_done, ::std::memory_order_release);
		}
		return;
	}

	::std::size_t const eff_slot{slot < P ? slot : (slot % P)};
	::std::size_t const my_ccx{(eff_slot * clusters) / P};
	::std::size_t const my_node{(eff_slot * nodes) / P};
	::std::size_t const ccx_lo{(my_ccx * P) / clusters};
	::std::size_t const ccx_hi{((my_ccx + 1u) * P + clusters - 1u) / clusters};
	::std::size_t const ccx_len{ccx_hi > ccx_lo ? (ccx_hi - ccx_lo) : 1u};
	::std::size_t const j1{xorshift32_step(rng) % ccx_len};
	for (::std::size_t i{}; i != ccx_len; ++i)
	{
		if (job.completed_span.load(::std::memory_order_relaxed) + local_done >= total)
		{
			break;
		}
		::std::size_t const v{ccx_lo + ((j1 + i) % ccx_len)};
		if (v < P)
		{
			steal_from_range_shard(job, job.shards[v], steal_step, slot, local_done);
		}
	}

	if (nodes < clusters && job.completed_span.load(::std::memory_order_relaxed) + local_done < total)
	{
		::std::size_t const node_lo{(my_node * P) / nodes};
		::std::size_t const node_hi{((my_node + 1u) * P + nodes - 1u) / nodes};
		::std::size_t const node_len{node_hi > node_lo ? (node_hi - node_lo) : 1u};
		::std::size_t const j2{xorshift32_step(rng) % node_len};
		for (::std::size_t i{}; i != node_len; ++i)
		{
			if (job.completed_span.load(::std::memory_order_relaxed) + local_done >= total)
			{
				break;
			}
			::std::size_t const v{node_lo + ((j2 + i) % node_len)};
			if (v < P && (v < ccx_lo || v >= ccx_hi))
			{
				steal_from_range_shard(job, job.shards[v], steal_step, slot, local_done);
			}
		}
	}

	if (job.completed_span.load(::std::memory_order_relaxed) + local_done < total)
	{
		::std::size_t const j3{xorshift32_step(rng) % P};
		for (::std::size_t i{}; i != P; ++i)
		{
			if (job.completed_span.load(::std::memory_order_relaxed) + local_done >= total)
			{
				break;
			}
			::std::size_t const v{(j3 + i) % P};
			steal_from_range_shard(job, job.shards[v], steal_step, slot, local_done);
		}
	}
	if (local_done != 0u)
	{
		job.completed_span.fetch_add(local_done, ::std::memory_order_release);
	}
}

/*
 * ============================================================================
 * PLATFORM-SPECIFIC THREAD & FUTEX/EVENT BACKEND POLICIES
 *   1. `nt_scheduler_backend<nt_family>`     : Pure Windows NT/Zw (`RtlCreateUserThread`, `RtlWaitOnAddress` / `NtCreateEvent`, `NtAllocateVirtualMemory`)
 *   2. `win32_scheduler_backend<win32_family>`: Win32 Subsystem (`CreateThread`, `WaitOnAddress` / `CreateEventA/W`, `VirtualAlloc`)
 *   3. `posix_scheduler_backend`             : Linux `__NR_futex`, FreeBSD `_umtx_op`, macOS/BSD/Solaris/HP-UX/AIX/zOS `pthread`
 * ============================================================================
 */
#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
#if !defined(_WIN32_WINDOWS)
template <::fast_io::nt_family family>
struct nt_scheduler_backend
{
	static constexpr bool is_zw{family == ::fast_io::nt_family::zw};
	using thread_handle_type = void *;

	using rtl_wait_on_addr_fn = ::std::uint_least32_t(FAST_IO_WINSTDCALL *)(void volatile *, void *, ::std::size_t, ::std::int_least64_t *) noexcept;
	using rtl_wake_addr_fn = void(FAST_IO_WINSTDCALL *)(void *) noexcept;

	struct sync_state
	{
		void *wake_event{};
		rtl_wait_on_addr_fn wait_on_addr{};
		rtl_wake_addr_fn wake_single{};
		rtl_wake_addr_fn wake_all{};
	};

	static void init_sync(sync_state &s) noexcept
	{
		void *ntdll{::fast_io::win32::GetModuleHandleW(u"ntdll.dll")};
		if (ntdll != nullptr)
		{
			s.wait_on_addr = reinterpret_cast<rtl_wait_on_addr_fn>(::fast_io::win32::GetProcAddress(ntdll, "RtlWaitOnAddress"));
			s.wake_single = reinterpret_cast<rtl_wake_addr_fn>(::fast_io::win32::GetProcAddress(ntdll, "RtlWakeAddressSingle"));
			s.wake_all = reinterpret_cast<rtl_wake_addr_fn>(::fast_io::win32::GetProcAddress(ntdll, "RtlWakeAddressAll"));
		}
		if (s.wait_on_addr == nullptr || s.wake_single == nullptr || s.wake_all == nullptr)
		{
			s.wait_on_addr = nullptr;
			(void)::fast_io::win32::nt::nt_create_event<is_zw>(
				__builtin_addressof(s.wake_event), 0x1F0003u, nullptr,
				::fast_io::win32::nt::event_type::SynchronizationEvent, 0u);
		}
	}

	static void destroy_sync(sync_state &s) noexcept
	{
		if (s.wake_event != nullptr)
		{
			(void)::fast_io::win32::nt::nt_close<is_zw>(s.wake_event);
			s.wake_event = nullptr;
		}
	}

	static void wake_workers(sync_state &s, ::std::atomic<::std::uint_least32_t> &epoch_atom, int count) noexcept
	{
		if (s.wait_on_addr != nullptr) [[likely]]
		{
			if (count > 1)
			{
				s.wake_all(__builtin_addressof(epoch_atom));
			}
			else
			{
				s.wake_single(__builtin_addressof(epoch_atom));
			}
			return;
		}
		if (s.wake_event != nullptr)
		{
			(void)::fast_io::win32::nt::nt_set_event<is_zw>(s.wake_event, nullptr);
		}
	}

	static void wait_epoch(sync_state &s, ::std::atomic<::std::uint_least32_t> &epoch_atom, ::std::uint_least32_t expected) noexcept
	{
		if (s.wait_on_addr != nullptr) [[likely]]
		{
			::std::uint_least32_t cmp{expected};
			(void)s.wait_on_addr(__builtin_addressof(epoch_atom), __builtin_addressof(cmp), sizeof(cmp), nullptr);
			return;
		}
		if (s.wake_event != nullptr)
		{
			::std::uint_least64_t rel_2ms{static_cast<::std::uint_least64_t>(-20000)};
			(void)::fast_io::win32::nt::nt_wait_for_single_object<is_zw>(s.wake_event, 0, __builtin_addressof(rel_2ms));
		}
	}

	template <typename EntryFn>
	static bool launch_thread(thread_handle_type &out_handle, EntryFn entry, void *arg) noexcept
	{
		::fast_io::win32::nt::client_id cid{};
		void *th{};
		if (::fast_io::win32::nt::RtlCreateUserThread(
				reinterpret_cast<void *>(static_cast<::std::intptr_t>(-1)),
				nullptr, false, 0u, 0u, 0u, entry, arg, __builtin_addressof(th), __builtin_addressof(cid)) != 0u ||
			th == nullptr)
		{
			return false;
		}
		out_handle = th;
		return true;
	}

	static void join_thread(thread_handle_type &th) noexcept
	{
		if (th != nullptr)
		{
			(void)::fast_io::win32::nt::nt_wait_for_single_object<is_zw>(th, 0, nullptr);
			(void)::fast_io::win32::nt::nt_close<is_zw>(th);
			th = nullptr;
		}
	}

	static void *alloc_arena(::std::size_t bytes, ::std::size_t align) noexcept
	{
		return details::scheduler_os::nt_aligned_numa_alloc<is_zw>(bytes, align);
	}

	static void free_arena(void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
	{
		details::scheduler_os::nt_aligned_numa_free<is_zw>(ptr, bytes, align);
	}
};
#endif

template <::fast_io::win32_family family>
struct win32_scheduler_backend
{
	using thread_handle_type = void *;
	using wait_on_addr_fn = int(FAST_IO_WINSTDCALL *)(void volatile *, void *, ::std::size_t, ::std::uint_least32_t) noexcept;
	using wake_addr_fn = void(FAST_IO_WINSTDCALL *)(void *) noexcept;

	struct sync_state
	{
		void *wake_event{};
		wait_on_addr_fn wait_on_addr{};
		wake_addr_fn wake_single{};
		wake_addr_fn wake_all{};
	};

	static void init_sync(sync_state &s) noexcept
	{
		if constexpr (family == ::fast_io::win32_family::wide_nt)
		{
			void *mod{::fast_io::win32::GetModuleHandleW(u"api-ms-win-core-synch-l1-2-0.dll")};
			if (mod == nullptr)
			{
				mod = ::fast_io::win32::GetModuleHandleW(u"kernelbase.dll");
			}
			if (mod != nullptr)
			{
				s.wait_on_addr = reinterpret_cast<wait_on_addr_fn>(::fast_io::win32::GetProcAddress(mod, "WaitOnAddress"));
				s.wake_single = reinterpret_cast<wake_addr_fn>(::fast_io::win32::GetProcAddress(mod, "WakeByAddressSingle"));
				s.wake_all = reinterpret_cast<wake_addr_fn>(::fast_io::win32::GetProcAddress(mod, "WakeByAddressAll"));
			}
			if (s.wait_on_addr == nullptr || s.wake_single == nullptr || s.wake_all == nullptr)
			{
				s.wait_on_addr = nullptr;
				s.wake_event = CreateEventW(nullptr, 0, 0, nullptr);
			}
		}
		else
		{
			s.wake_event = CreateEventA(nullptr, 0, 0, nullptr);
		}
	}

	static void destroy_sync(sync_state &s) noexcept
	{
		if (s.wake_event != nullptr)
		{
			::fast_io::win32::CloseHandle(s.wake_event);
			s.wake_event = nullptr;
		}
	}

	static void wake_workers(sync_state &s, ::std::atomic<::std::uint_least32_t> &epoch_atom, int count) noexcept
	{
		if (s.wait_on_addr != nullptr) [[likely]]
		{
			if (count > 1)
			{
				s.wake_all(__builtin_addressof(epoch_atom));
			}
			else
			{
				s.wake_single(__builtin_addressof(epoch_atom));
			}
			return;
		}
		if (s.wake_event != nullptr)
		{
			SetEvent(s.wake_event);
		}
	}

	static void wait_epoch(sync_state &s, ::std::atomic<::std::uint_least32_t> &epoch_atom, ::std::uint_least32_t expected) noexcept
	{
		if (s.wait_on_addr != nullptr) [[likely]]
		{
			::std::uint_least32_t cmp{expected};
			(void)s.wait_on_addr(__builtin_addressof(epoch_atom), __builtin_addressof(cmp), sizeof(cmp), 0xFFFFFFFFu);
			return;
		}
		if (s.wake_event != nullptr)
		{
			::fast_io::win32::WaitForSingleObject(s.wake_event, 2u);
		}
	}

	template <typename EntryFn>
	static bool launch_thread(thread_handle_type &out_handle, EntryFn entry, void *arg) noexcept
	{
		::std::uint_least32_t tid{};
		void *th{::fast_io::win32::CreateThread(nullptr, 0u, entry, arg, 0u, __builtin_addressof(tid))};
		if (th == nullptr)
		{
			return false;
		}
		out_handle = th;
		return true;
	}

	static void join_thread(thread_handle_type &th) noexcept
	{
		if (th != nullptr)
		{
			::fast_io::win32::WaitForSingleObject(th, 0xFFFFFFFFu);
			::fast_io::win32::CloseHandle(th);
			th = nullptr;
		}
	}

	static void *alloc_arena(::std::size_t bytes, ::std::size_t align) noexcept
	{
		return details::scheduler_os::win32_aligned_numa_alloc(bytes, align);
	}

	static void free_arena(void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
	{
		details::scheduler_os::win32_aligned_numa_free(ptr, bytes, align);
	}
};

#else

/**
 * @brief POSIX / Linux / macOS / FreeBSD / OpenBSD / BSD / Solaris / HP-UX / IBM AIX / zOS Scheduler Backend:
 *        - Linux  : direct `__NR_futex` (`FUTEX_WAIT_PRIVATE` / `FUTEX_WAKE_PRIVATE`)
 *        - macOS  : direct Darwin kernel `__ulock_wait` / `__ulock_wake` (`UL_COMPARE_AND_WAIT | ULF_NO_ERRNO`)
 *        - FreeBSD: direct `_umtx_op` (`UMTX_OP_WAIT_UINT_PRIVATE` / `UMTX_OP_WAKE_PRIVATE`)
 *        - OpenBSD: direct `futex` (`FUTEX_WAIT` / `FUTEX_WAKE`)
 *        - Others : `pthread_mutex_t` + `pthread_cond_t`
 */
struct posix_scheduler_backend
{
	using thread_handle_type = ::pthread_t;

	struct sync_state
	{
#if !(defined(__linux__) && defined(__NR_futex)) && !defined(FAST_IO_HAS_FREEBSD_UMTX) && \
	!defined(FAST_IO_HAS_DARWIN_ULOCK) && !defined(FAST_IO_HAS_OPENBSD_FUTEX)
		::pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;
		::pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
#else
		unsigned char unused{};
#endif
	};

	static void init_sync(sync_state &) noexcept
	{
	}

	static void destroy_sync([[maybe_unused]] sync_state &s) noexcept
	{
#if !(defined(__linux__) && defined(__NR_futex)) && !defined(FAST_IO_HAS_FREEBSD_UMTX) && \
	!defined(FAST_IO_HAS_DARWIN_ULOCK) && !defined(FAST_IO_HAS_OPENBSD_FUTEX)
		::pthread_cond_destroy(__builtin_addressof(s.cv));
		::pthread_mutex_destroy(__builtin_addressof(s.mtx));
#endif
	}

	static void wake_workers([[maybe_unused]] sync_state &s, ::std::atomic<::std::uint_least32_t> &epoch_atom, int count) noexcept
	{
#if defined(__linux__) && defined(__NR_futex)
		static_cast<void>(::fast_io::system_call<__NR_futex, long>(
			reinterpret_cast<int *>(__builtin_addressof(epoch_atom)),
			FUTEX_WAKE_PRIVATE, count, nullptr, nullptr, 0));
#elif defined(FAST_IO_HAS_DARWIN_ULOCK)
		// UL_COMPARE_AND_WAIT = 1u, ULF_WAKE_ALL = 0x00000100u, ULF_NO_ERRNO = 0x01000000u
		::std::uint_least32_t const op{1u | 0x01000000u | (count > 1 ? 0x00000100u : 0u)};
		static_cast<void>(::__ulock_wake(op, __builtin_addressof(epoch_atom), 0u));
#elif defined(FAST_IO_HAS_FREEBSD_UMTX)
		static_cast<void>(::_umtx_op(
			__builtin_addressof(epoch_atom), UMTX_OP_WAKE_PRIVATE,
			static_cast<unsigned long>(count), nullptr, nullptr));
#elif defined(FAST_IO_HAS_OPENBSD_FUTEX)
		static_cast<void>(::futex(
			reinterpret_cast<::std::uint_least32_t volatile *>(__builtin_addressof(epoch_atom)),
			FUTEX_WAKE, count, nullptr, nullptr));
#else
		(void)epoch_atom;
		::pthread_mutex_lock(__builtin_addressof(s.mtx));
		if (count > 1)
		{
			::pthread_cond_broadcast(__builtin_addressof(s.cv));
		}
		else
		{
			::pthread_cond_signal(__builtin_addressof(s.cv));
		}
		::pthread_mutex_unlock(__builtin_addressof(s.mtx));
#endif
	}

	static void wait_epoch([[maybe_unused]] sync_state &s, ::std::atomic<::std::uint_least32_t> &epoch_atom, ::std::uint_least32_t expected) noexcept
	{
#if defined(__linux__) && defined(__NR_futex)
		static_cast<void>(::fast_io::system_call<__NR_futex, long>(
			reinterpret_cast<int *>(__builtin_addressof(epoch_atom)),
			FUTEX_WAIT_PRIVATE, static_cast<int>(expected), nullptr, nullptr, 0));
#elif defined(FAST_IO_HAS_DARWIN_ULOCK)
		static_cast<void>(::__ulock_wait(
			1u | 0x01000000u, __builtin_addressof(epoch_atom), static_cast<::std::uint_least64_t>(expected), 0u));
#elif defined(FAST_IO_HAS_FREEBSD_UMTX)
		static_cast<void>(::_umtx_op(
			__builtin_addressof(epoch_atom), UMTX_OP_WAIT_UINT_PRIVATE,
			static_cast<unsigned long>(expected), nullptr, nullptr));
#elif defined(FAST_IO_HAS_OPENBSD_FUTEX)
		static_cast<void>(::futex(
			reinterpret_cast<::std::uint_least32_t volatile *>(__builtin_addressof(epoch_atom)),
			FUTEX_WAIT, static_cast<int>(expected), nullptr, nullptr));
#else
		::pthread_mutex_lock(__builtin_addressof(s.mtx));
		if (epoch_atom.load(::std::memory_order_acquire) == expected)
		{
			::pthread_cond_wait(__builtin_addressof(s.cv), __builtin_addressof(s.mtx));
		}
		::pthread_mutex_unlock(__builtin_addressof(s.mtx));
#endif
	}

	template <typename EntryFn>
	static bool launch_thread(thread_handle_type &out_id, EntryFn entry, void *arg) noexcept
	{
		::pthread_attr_t attr{};
		if (::pthread_attr_init(__builtin_addressof(attr)) == 0)
		{
			(void)::pthread_attr_setstacksize(__builtin_addressof(attr), 2u * 1024u * 1024u);
			int const rc{::pthread_create(__builtin_addressof(out_id), __builtin_addressof(attr), entry, arg)};
			(void)::pthread_attr_destroy(__builtin_addressof(attr));
			return rc == 0;
		}
		return ::pthread_create(__builtin_addressof(out_id), nullptr, entry, arg) == 0;
	}

	static void join_thread(thread_handle_type &id) noexcept
	{
		(void)::pthread_join(id, nullptr);
	}

	static void *alloc_arena(::std::size_t bytes, ::std::size_t align) noexcept
	{
		return details::scheduler_os::aligned_numa_alloc(0u, bytes, align);
	}

	static void free_arena(void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
	{
		details::scheduler_os::aligned_numa_free(ptr, bytes, align);
	}
};

#endif

} // namespace details::scheduler_impl

namespace parallel
{
/**
 * @brief High-Throughput Multi-ISA Work-Stealing, Concurrent Range-Ring & Cache-Affinity Pool.
 * @details Eliminates all global atomic counters on push/pop/steal, eliminates startup deque page-faults,
 *          launches OS workers via parallel binary tree, and multiplexes up to 8 concurrent range jobs lock-free.
 */
template <typename Backend>
class basic_work_stealing_pool
{
public:
	using backend_type = Backend;
	static constexpr ::std::size_t max_compute_workers{128u};
	static constexpr ::std::size_t max_elastic_io_workers{32u};
	static constexpr ::std::size_t max_total_slots{max_compute_workers + max_elastic_io_workers};
	static constexpr ::std::size_t concurrent_range_slots{32u};
	static constexpr ::std::size_t max_ext_shards{32u};
	static constexpr ::std::size_t local_deque_cap{4096u};
	static constexpr ::std::size_t ext_shard_cap{4096u};

private:
	using local_deque_type = details::scheduler_impl::chase_lev_deque<local_deque_cap>;
	using ext_shard_type = details::scheduler_impl::strided_mpmc_ring<ext_shard_cap>;

	struct worker_context
	{
		basic_work_stealing_pool *pool{};
		::std::size_t slot{};
		typename Backend::thread_handle_type handle{};
		::std::atomic<bool> valid{false};
	};

	struct alignas(hardware_destructive_interference_align) range_ring_slot
	{
		::std::atomic<bool> busy{false};
		::std::atomic<::std::uint_least32_t> epoch{0u};
		details::scheduler_impl::range_batch_descriptor job{};
		details::scheduler_impl::worker_shard_cursor *shards{};
	};

	static inline thread_local basic_work_stealing_pool const *tls_owner{};
	static inline thread_local ::std::size_t tls_worker_slot{};
	static inline thread_local ::std::uint_least32_t tls_steal_rng{0xA5A5F00Du};
	static inline thread_local ::std::size_t tls_ext_shard_id{0u};

	cache_numa_topology_info topo{};
	::std::size_t compute_slots{1u};
	::std::size_t allocated_cap{0u};
	::std::atomic<::std::size_t> active_slots{1u};
	::std::atomic<::std::size_t> initial_launch_target{1u};
	::std::atomic<::std::size_t> tree_spawners_in_flight{0u};
	::std::atomic<bool> started{false};
	::std::atomic<bool> stopping{false};
	::std::atomic<bool> start_lock{false};
	::std::atomic<bool> elastic_spawn_lock{false};

	alignas(hardware_destructive_interference_align)::std::atomic<::std::uint_least32_t> wake_epoch{0u};
	// Packed 64-bit state: low 32 bits = parked worker count, high 32 bits = wakeups in flight (0 <= waking <= parked)
	alignas(hardware_destructive_interference_align)::std::atomic<::std::uint_least64_t> park_state{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::uint_least32_t> global_range_signal{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::uint_least64_t> active_range_mask{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::uint_least64_t> deque_nonempty_mask[3]{};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::uint_least64_t> ext_nonempty_mask{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> next_ext_shard_id{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> batch_rr_shard{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<bool> slot0_claimed{false};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> range_slot_rr{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> detached_in_flight{0u};
	alignas(hardware_destructive_interference_align)::std::atomic<::std::size_t> blocking_in_flight{0u};

	range_ring_slot range_slots[concurrent_range_slots]{};
	typename Backend::sync_state sync{};
	local_deque_type *deques{};
	alignas(hardware_destructive_interference_align)::std::atomic<ext_shard_type *> ext_shards[max_ext_shards]{};
	worker_context *workers{};
	details::scheduler_impl::worker_shard_cursor *range_shards_arena{};

	static inline constexpr ::std::uint_least32_t park_state_parked(::std::uint_least64_t s) noexcept
	{
		return static_cast<::std::uint_least32_t>(s);
	}

	static inline constexpr ::std::uint_least32_t park_state_waking(::std::uint_least64_t s) noexcept
	{
		return static_cast<::std::uint_least32_t>(s >> 32u);
	}

	static inline constexpr ::std::uint_least64_t pack_park_state(
		::std::uint_least32_t p, ::std::uint_least32_t w) noexcept
	{
		return (static_cast<::std::uint_least64_t>(w) << 32u) | static_cast<::std::uint_least64_t>(p);
	}

	[[nodiscard]] inline bool has_parked_workers_relaxed() const noexcept
	{
		return park_state_parked(park_state.load(::std::memory_order_relaxed)) != 0u;
	}

	[[nodiscard]] inline ::std::size_t external_thread_shard_index() noexcept
	{
		::std::size_t id{tls_ext_shard_id};
		if (id == 0u) [[unlikely]]
		{
			id = next_ext_shard_id.fetch_add(1u, ::std::memory_order_relaxed) + 1u;
			tls_ext_shard_id = id;
		}
		return (id - 1u) & (max_ext_shards - 1u);
	}

	[[nodiscard]] inline ext_shard_type *get_or_create_ext_shard(::std::size_t s) noexcept
	{
		ext_shard_type *cur{ext_shards[s].load(::std::memory_order_acquire)};
		if (cur != nullptr) [[likely]]
		{
			return cur;
		}
		void *mem{Backend::alloc_arena(sizeof(ext_shard_type), hardware_destructive_interference_align)};
		if (mem == nullptr) [[unlikely]]
		{
			return nullptr;
		}
		ext_shard_type *fresh{::new (mem) ext_shard_type()};
		ext_shard_type *expected{nullptr};
		if (ext_shards[s].compare_exchange_strong(
				expected, fresh, ::std::memory_order_acq_rel, ::std::memory_order_acquire))
		{
			return fresh;
		}
		Backend::free_arena(fresh, sizeof(ext_shard_type), hardware_destructive_interference_align);
		return expected;
	}

	inline bool mark_ext_nonempty(::std::size_t s) noexcept
	{
		::std::uint_least64_t const bit{::std::uint_least64_t{1u} << s};
		if ((ext_nonempty_mask.load(::std::memory_order_relaxed) & bit) == 0u)
		{
			::std::uint_least64_t const prev{ext_nonempty_mask.fetch_or(bit, ::std::memory_order_release)};
			return (prev & bit) == 0u;
		}
		return false;
	}

	inline void clear_ext_bit_if_empty(::std::size_t s, ext_shard_type *sh) noexcept
	{
		if (sh->empty_seq_cst())
		{
			::std::uint_least64_t const bit{::std::uint_least64_t{1u} << s};
			ext_nonempty_mask.fetch_and(~bit, ::std::memory_order_seq_cst);
			if (!sh->empty_seq_cst()) [[unlikely]]
			{
				ext_nonempty_mask.fetch_or(bit, ::std::memory_order_release);
			}
		}
	}

	struct external_slot0_guard
	{
		basic_work_stealing_pool *owner{};
		inline explicit external_slot0_guard(basic_work_stealing_pool *p) noexcept
		{
			if (tls_owner == nullptr &&
				!p->slot0_claimed.load(::std::memory_order_relaxed) &&
				!p->slot0_claimed.exchange(true, ::std::memory_order_acquire))
			{
				owner = p;
				tls_owner = p;
				tls_worker_slot = 0u;
			}
		}
		external_slot0_guard(external_slot0_guard const &) = delete;
		external_slot0_guard &operator=(external_slot0_guard const &) = delete;
		inline ~external_slot0_guard()
		{
			if (owner != nullptr)
			{
				if (owner->deques != nullptr)
				{
					owner->refresh_deque_bit_if_empty(0u);
				}
				tls_owner = nullptr;
				tls_worker_slot = 0u;
				owner->slot0_claimed.store(false, ::std::memory_order_release);
			}
		}
	};

	[[nodiscard]] inline bool has_nonempty_deque_bits_relaxed() const noexcept
	{
		return (deque_nonempty_mask[0].load(::std::memory_order_relaxed) |
				deque_nonempty_mask[1].load(::std::memory_order_relaxed) |
				deque_nonempty_mask[2].load(::std::memory_order_relaxed)) != 0u;
	}

	[[nodiscard]] inline bool has_nonempty_deque_bits_seq_cst() const noexcept
	{
		return (deque_nonempty_mask[0].load(::std::memory_order_seq_cst) |
				deque_nonempty_mask[1].load(::std::memory_order_seq_cst) |
				deque_nonempty_mask[2].load(::std::memory_order_seq_cst)) != 0u;
	}

	inline void notify_workers_if_parked_no_fence(::std::uint_least32_t want) noexcept
	{
		if (want == 0u) [[unlikely]]
		{
			return;
		}
		::std::uint_least64_t s{park_state.load(::std::memory_order_relaxed)};
		for (;;)
		{
			::std::uint_least32_t const p{park_state_parked(s)};
			::std::uint_least32_t const w{park_state_waking(s)};
			if (p == 0u || w >= p || w >= want) [[likely]]
			{
				return;
			}
			::std::uint_least32_t const rem_p{p - w};
			::std::uint_least32_t const rem_w{want - w};
			::std::uint_least32_t const delta{rem_p < rem_w ? rem_p : rem_w};
			::std::uint_least64_t const next{pack_park_state(p, w + delta)};
			if (park_state.compare_exchange_weak(
					s, next, ::std::memory_order_acq_rel, ::std::memory_order_relaxed))
			{
				wake_epoch.fetch_add(1u, ::std::memory_order_seq_cst);
				Backend::wake_workers(sync, wake_epoch, static_cast<int>(delta));
				return;
			}
		}
	}

	inline void notify_workers_if_parked(::std::uint_least32_t want) noexcept
	{
		::std::atomic_thread_fence(::std::memory_order_seq_cst);
		notify_workers_if_parked_no_fence(want);
	}

	inline void park_exit_state() noexcept
	{
		::std::uint_least64_t s{park_state.load(::std::memory_order_relaxed)};
		for (;;)
		{
			::std::uint_least32_t const p{park_state_parked(s)};
			::std::uint_least32_t const w{park_state_waking(s)};
			::std::uint_least32_t const np{p > 0u ? (p - 1u) : 0u};
			::std::uint_least32_t nw{w > 0u ? (w - 1u) : 0u};
			if (nw > np)
			{
				nw = np;
			}
			if (park_state.compare_exchange_weak(
					s, pack_park_state(np, nw), ::std::memory_order_acq_rel, ::std::memory_order_relaxed))
			{
				return;
			}
		}
	}

	inline void force_notify_all_workers() noexcept
	{
		wake_epoch.fetch_add(1u, ::std::memory_order_seq_cst);
		if (park_state_parked(park_state.load(::std::memory_order_seq_cst)) != 0u)
		{
			Backend::wake_workers(sync, wake_epoch, 0x7fffffff);
		}
	}

	[[nodiscard]] inline bool has_real_deque_work_seq_cst() const noexcept
	{
		if (deques == nullptr)
		{
			return false;
		}
		::std::size_t const cur_active{active_slots.load(::std::memory_order_acquire)};
		::std::uint_least64_t const words[3]{
			deque_nonempty_mask[0].load(::std::memory_order_seq_cst),
			deque_nonempty_mask[1].load(::std::memory_order_seq_cst),
			deque_nonempty_mask[2].load(::std::memory_order_seq_cst)};
		if ((words[0] | words[1] | words[2]) == 0u)
		{
			return false;
		}
		for (::std::size_t wi{}; wi != 3u; ++wi)
		{
			::std::uint_least64_t w{words[wi]};
			while (w != 0u)
			{
#if FAST_IO_HAS_BUILTIN(__builtin_ctzll)
				unsigned const bit_pos{static_cast<unsigned>(__builtin_ctzll(w))};
#else
				unsigned bit_pos{};
				while (((w >> bit_pos) & 1u) == 0u)
				{
					++bit_pos;
				}
#endif
				w &= (w - 1u);
				::std::size_t const v{(wi << 6u) + bit_pos};
				if (v < cur_active && !deques[v].empty_approx())
				{
					return true;
				}
			}
		}
		return false;
	}

	[[nodiscard]] inline bool has_any_queued_work(::std::size_t slot, ::std::uint_least32_t last_range_sig) const noexcept
	{
		if (global_range_signal.load(::std::memory_order_seq_cst) != last_range_sig)
		{
			return true;
		}
		if (has_real_deque_work_seq_cst())
		{
			return true;
		}
		::std::uint_least64_t rmask{active_range_mask.load(::std::memory_order_seq_cst)};
		while (rmask != 0u)
		{
#if FAST_IO_HAS_BUILTIN(__builtin_ctzll)
			unsigned const r{static_cast<unsigned>(__builtin_ctzll(rmask))};
#else
			unsigned r{};
			while (((rmask >> r) & 1u) == 0u)
			{
				++r;
			}
#endif
			rmask &= (rmask - 1u);
			if (r < concurrent_range_slots && range_slot_has_unclaimed_work(range_slots[r], slot))
			{
				return true;
			}
		}
		if (ext_nonempty_mask.load(::std::memory_order_seq_cst) != 0u)
		{
			return true;
		}
		// Cold-path exact shard check closes any race window between `enqueue_pos` seq_cst CAS and `ext_nonempty_mask` bit set!
		for (::std::size_t s{}; s != max_ext_shards; ++s)
		{
			ext_shard_type const *sh{ext_shards[s].load(::std::memory_order_acquire)};
			if (sh != nullptr && !sh->empty_seq_cst())
			{
				return true;
			}
		}
		return false;
	}

	void park_worker(::std::size_t slot, ::std::uint_least32_t expected_epoch, ::std::uint_least32_t last_range_sig) noexcept
	{
		park_state.fetch_add(1u, ::std::memory_order_seq_cst);
		if (stopping.load(::std::memory_order_acquire) ||
			wake_epoch.load(::std::memory_order_seq_cst) != expected_epoch ||
			has_any_queued_work(slot, last_range_sig))
		{
			park_exit_state();
			return;
		}
		Backend::wait_epoch(sync, wake_epoch, expected_epoch);
		park_exit_state();
	}

	inline void run_popped_task_slot(details::scheduler_impl::task_slot const &item, ::std::size_t my_slot) noexcept
	{
		item.fn(item.ctx, my_slot);
		if (item.kind == task_kind::detached)
		{
			detached_in_flight.fetch_sub(1u, ::std::memory_order_release);
		}
		else if (item.kind == task_kind::blocking_io)
		{
			blocking_in_flight.fetch_sub(1u, ::std::memory_order_release);
		}
	}

	inline void mark_deque_nonempty(::std::size_t slot) noexcept
	{
		::std::size_t const word{slot >> 6u};
		::std::uint_least64_t const bit{::std::uint_least64_t{1u} << (slot & 63u)};
		if ((deque_nonempty_mask[word].load(::std::memory_order_relaxed) & bit) == 0u)
		{
			deque_nonempty_mask[word].fetch_or(bit, ::std::memory_order_release);
		}
	}

	inline void refresh_deque_bit_if_empty(::std::size_t slot) noexcept
	{
		::std::size_t const word{slot >> 6u};
		::std::uint_least64_t const bit{::std::uint_least64_t{1u} << (slot & 63u)};
		if ((deque_nonempty_mask[word].load(::std::memory_order_relaxed) & bit) != 0u && deques[slot].empty_approx())
		{
			deque_nonempty_mask[word].fetch_and(~bit, ::std::memory_order_relaxed);
			if (!deques[slot].empty_approx()) [[unlikely]]
			{
				deque_nonempty_mask[word].fetch_or(bit, ::std::memory_order_release);
			}
		}
	}

	[[nodiscard]] static inline bool range_slot_has_unclaimed_work(range_ring_slot const &rs, ::std::size_t slot) noexcept
	{
		if (rs.job.closed.load(::std::memory_order_acquire))
		{
			return false;
		}
		struct in_flight_pin_guard
		{
			::std::atomic<::std::size_t> *cnt{};
			inline explicit in_flight_pin_guard(::std::atomic<::std::size_t> *p) noexcept : cnt(p)
			{
				cnt->fetch_add(1u, ::std::memory_order_seq_cst);
			}
			inline ~in_flight_pin_guard() noexcept
			{
				cnt->fetch_sub(1u, ::std::memory_order_release);
			}
		} pin{__builtin_addressof(rs.job.in_flight)};
		if (rs.job.closed.load(::std::memory_order_seq_cst))
		{
			return false;
		}
		::std::size_t const span{rs.job.last - rs.job.first};
		if (rs.job.completed_span.load(::std::memory_order_relaxed) >= span)
		{
			return false;
		}
		::std::size_t const P{rs.job.num_participants};
		if (P == 0u)
		{
			return false;
		}
		if (rs.job.kind == schedule_kind::numa_affinity || rs.job.kind == schedule_kind::static_balanced)
		{
			for (::std::size_t w{}; w != 3u; ++w)
			{
				::std::size_t const base{w << 6u};
				if (base >= P)
				{
					break;
				}
				::std::size_t const cnt{(P - base) < 64u ? (P - base) : 64u};
				::std::uint_least64_t const full_mask{
					cnt == 64u ? ~::std::uint_least64_t{0u} : ((::std::uint_least64_t{1u} << cnt) - 1u)};
				if ((rs.job.slice_claimed_mask[w].load(::std::memory_order_relaxed) & full_mask) != full_mask)
				{
					return true;
				}
			}
			return false;
		}
		if (rs.job.kind == schedule_kind::guided)
		{
			return rs.job.guided_cursor.load(::std::memory_order_relaxed) < rs.job.last;
		}
		::std::size_t const start_i{slot < P ? slot : (slot % P)};
		if (rs.job.use_packed_split)
		{
			for (::std::size_t k{}; k != P; ++k)
			{
				::std::size_t const i{(start_i + k) < P ? (start_i + k) : (start_i + k - P)};
				::std::uint_least64_t const pb{rs.shards[i].packed_bounds.load(::std::memory_order_relaxed)};
				if (static_cast<::std::uint_least32_t>(pb) < static_cast<::std::uint_least32_t>(pb >> 32u))
				{
					return true;
				}
			}
			return false;
		}
		for (::std::size_t k{}; k != P; ++k)
		{
			::std::size_t const i{(start_i + k) < P ? (start_i + k) : (start_i + k - P)};
			if (rs.shards[i].next_idx.load(::std::memory_order_relaxed) < rs.shards[i].end_idx)
			{
				return true;
			}
		}
		return false;
	}

	bool try_run_one_task(::std::size_t my_slot) noexcept
	{
		if (deques == nullptr)
		{
			return false;
		}
		details::scheduler_impl::task_slot item{};
		::std::size_t const cur_active{active_slots.load(::std::memory_order_acquire)};
		bool const is_pool_worker{tls_owner == this && my_slot < cur_active};
		if (is_pool_worker && !deques[my_slot].empty_approx() && deques[my_slot].pop(item))
		{
			// Lazy deque-nonempty clearing happens ONLY on active->idle transition in `worker_loop` (0 shared-line ping-pong!)
			run_popped_task_slot(item, my_slot);
			return true;
		}

		// Sharded lock-free external queues: O(1) L1 bitmask check + rotated shard probe + batch drain into private L1 deque!
		::std::uint_least64_t emask{ext_nonempty_mask.load(::std::memory_order_acquire)};
		if (emask != 0u)
		{
			unsigned const rot{static_cast<unsigned>(
				(my_slot + details::scheduler_impl::xorshift32_step(tls_steal_rng)) & (max_ext_shards - 1u))};
			while (emask != 0u)
			{
				unsigned const s{details::scheduler_impl::ctz64_rotated(emask, rot)};
				emask &= ~(::std::uint_least64_t{1u} << s);
				if (s >= max_ext_shards) [[unlikely]]
				{
					continue;
				}
				ext_shard_type *sh{ext_shards[s].load(::std::memory_order_acquire)};
				if (sh == nullptr)
				{
					continue;
				}
				if (is_pool_worker)
				{
					details::scheduler_impl::task_slot batch[16];
					::std::size_t const got{sh->pop_batch(batch, 16u)};
					if (got != 0u)
					{
						if (got > 1u)
						{
							bool pushed_any{false};
							for (::std::size_t i{1u}; i != got; ++i)
							{
								if (deques[my_slot].push(batch[i])) [[likely]]
								{
									pushed_any = true;
								}
								else
								{
									run_popped_task_slot(batch[i], my_slot);
								}
							}
							if (pushed_any)
							{
								mark_deque_nonempty(my_slot);
							}
						}
						if (has_parked_workers_relaxed() && (got > 1u || emask != 0u || !sh->empty_approx())) [[unlikely]]
						{
							notify_workers_if_parked_no_fence(2u);
						}
						run_popped_task_slot(batch[0], my_slot);
						return true;
					}
				}
				else if (sh->pop(item))
				{
					if (has_parked_workers_relaxed() && (emask != 0u || !sh->empty_approx())) [[unlikely]]
					{
						notify_workers_if_parked_no_fence(2u);
					}
					run_popped_task_slot(item, my_slot);
					return true;
				}
				clear_ext_bit_if_empty(s, sh);
			}
		}

		// O(1) L1 Shared-state bitmask test: 0 remote cacheline reads when all deques are empty!
		::std::uint_least64_t const m0{deque_nonempty_mask[0].load(::std::memory_order_acquire)};
		::std::uint_least64_t const m1{deque_nonempty_mask[1].load(::std::memory_order_acquire)};
		::std::uint_least64_t const m2{deque_nonempty_mask[2].load(::std::memory_order_acquire)};
		if ((m0 | m1 | m2) == 0u) [[likely]]
		{
			return false;
		}

		::std::uint_least64_t const words[3]{m0, m1, m2};
		::std::uint_least32_t const rnd{details::scheduler_impl::xorshift32_step(tls_steal_rng)};
		::std::size_t const start_w{rnd % 3u};
		unsigned const bit_rot{static_cast<unsigned>((rnd >> 2u) & 63u)};
		for (::std::size_t wi{}; wi != 3u; ++wi)
		{
			::std::size_t const w_idx{(start_w + wi) % 3u};
			::std::uint_least64_t w{words[w_idx]};
			while (w != 0u)
			{
				unsigned const bit_pos{details::scheduler_impl::ctz64_rotated(w, bit_rot)};
				w &= ~(::std::uint_least64_t{1u} << bit_pos);
				::std::size_t const v{(w_idx << 6u) + bit_pos};
				if (v != my_slot && v < cur_active && !deques[v].empty_approx())
				{
					if (deques[v].steal(item))
					{
						run_popped_task_slot(item, my_slot);
						return true;
					}
				}
			}
		}
		return false;
	}

	bool try_participate_range_slots(::std::size_t slot, ::std::uint_least32_t *seen_epochs) noexcept
	{
		// O(1) bitmask fast-path with worker-rotated scan so concurrent multi-world ranges fan out evenly!
		::std::uint_least64_t rmask{active_range_mask.load(::std::memory_order_acquire)};
		if (rmask == 0u) [[likely]]
		{
			return false;
		}
		bool ran_any{false};
		unsigned const rot{static_cast<unsigned>(slot & 31u)};
		while (rmask != 0u)
		{
			unsigned const r{details::scheduler_impl::ctz64_rotated(rmask, rot)};
			rmask &= ~(::std::uint_least64_t{1u} << r);
			if (r >= concurrent_range_slots) [[unlikely]]
			{
				continue;
			}
			auto &rs{range_slots[r]};
			if (rs.job.closed.load(::std::memory_order_acquire))
			{
				continue;
			}
			::std::uint_least32_t const cur_ep{rs.epoch.load(::std::memory_order_acquire)};
			if (seen_epochs != nullptr && seen_epochs[r] == cur_ep)
			{
				continue;
			}
			rs.job.in_flight.fetch_add(1u, ::std::memory_order_seq_cst);
			if (!rs.job.closed.load(::std::memory_order_seq_cst) &&
				rs.epoch.load(::std::memory_order_acquire) == cur_ep)
			{
				::std::size_t const span{rs.job.last - rs.job.first};
				if (seen_epochs != nullptr)
				{
					seen_epochs[r] = cur_ep;
				}
				if (rs.job.completed_span.load(::std::memory_order_relaxed) < span)
				{
					::std::size_t const P{rs.job.num_participants != 0u ? rs.job.num_participants : 1u};
					if (seen_epochs == nullptr || slot < P || rs.job.in_flight.load(::std::memory_order_relaxed) <= P)
					{
						details::scheduler_impl::execute_range_participant(rs.job, slot);
						ran_any = true;
					}
				}
			}
			rs.job.in_flight.fetch_sub(1u, ::std::memory_order_release);
		}
		return ran_any;
	}

	inline bool try_help_any_work(::std::size_t my_slot) noexcept
	{
		if (try_run_one_task(my_slot))
		{
			return true;
		}
		return try_participate_range_slots(my_slot, nullptr);
	}

	void spawn_tree_child(::std::size_t child) noexcept
	{
		::std::size_t const tgt{initial_launch_target.load(::std::memory_order_relaxed)};
		if (child >= tgt)
		{
			return;
		}
		tree_spawners_in_flight.fetch_add(1u, ::std::memory_order_acq_rel);
		workers[child].valid.store(true, ::std::memory_order_relaxed);
		if (!launch_worker_slot(child)) [[unlikely]]
		{
			workers[child].valid.store(false, ::std::memory_order_relaxed);
			tree_spawners_in_flight.fetch_sub(1u, ::std::memory_order_release);
		}
	}

	void worker_loop(::std::size_t slot) noexcept
	{
		// Parallel binary-tree thread fan-out: O(log2 P) cold startup!
		spawn_tree_child(2u * slot + 1u);
		spawn_tree_child(2u * slot + 2u);
		tree_spawners_in_flight.fetch_sub(1u, ::std::memory_order_release);

		tls_owner = this;
		tls_worker_slot = slot;
		tls_steal_rng = static_cast<::std::uint_least32_t>((slot + 1u) * 0x85EBCA6Bu);
		::std::uint_least32_t const max_spins{topo.adaptive_spin_iterations};
		::std::uint_least32_t const warm_fast_spins{max_spins == 0u ? 0u : (max_spins < 128u ? max_spins : 128u)};
		::std::uint_least32_t const warm_coarse_rounds{max_spins > warm_fast_spins ? 16u : 0u};
		::std::uint_least32_t const cold_fast_spins{max_spins == 0u ? 0u : (max_spins < 64u ? max_spins : 64u)};
		::std::uint_least32_t const cold_coarse_rounds{max_spins > cold_fast_spins ? 12u : 0u};
		::std::uint_least32_t seen_epochs[concurrent_range_slots]{};
		::std::uint_least32_t last_sig{0u};
		bool recently_busy{false};
		unsigned stale_mask_wakes{0u};

		for (;;)
		{
			bool did_work{false};
			if (slot < compute_slots)
			{
				last_sig = global_range_signal.load(::std::memory_order_acquire);
				if (try_participate_range_slots(slot, seen_epochs))
				{
					did_work = true;
				}
			}
			// Tight inner task burst loop: drains up to 32 L1 tasks per range-epoch check!
			for (unsigned burst{}; burst != 32u; ++burst)
			{
				if (!try_run_one_task(slot))
				{
					break;
				}
				did_work = true;
				if (slot < compute_slots && global_range_signal.load(::std::memory_order_relaxed) != last_sig) [[unlikely]]
				{
					break;
				}
			}
			if (did_work)
			{
				recently_busy = true;
				stale_mask_wakes = 0u;
				continue;
			}
			// Clear own lazy deque-nonempty bit ONCE on active->idle transition before spinning/parking!
			if (deques != nullptr)
			{
				refresh_deque_bit_if_empty(slot);
			}
			if (stopping.load(::std::memory_order_acquire) &&
				detached_in_flight.load(::std::memory_order_acquire) == 0u &&
				blocking_in_flight.load(::std::memory_order_acquire) == 0u)
			{
				return;
			}

			::std::uint_least32_t const fast_spins{recently_busy ? warm_fast_spins : cold_fast_spins};
			::std::uint_least32_t const coarse_rounds{recently_busy ? warm_coarse_rounds : cold_coarse_rounds};
			bool const poll_task_masks{stale_mask_wakes < 2u};

			// Stage 1: Tight L1 poll (~1.5 us) catching back-to-back server ticks & shard bursts in < 10 ns!
			bool woke_spin{false};
			bool woke_mask_only{false};
			for (::std::uint_least32_t spin{}; spin != fast_spins; ++spin)
			{
				details::scheduler_impl::cpu_relax_pause();
				if (stopping.load(::std::memory_order_relaxed) ||
					global_range_signal.load(::std::memory_order_acquire) != last_sig)
				{
					woke_spin = true;
					break;
				}
				if (poll_task_masks &&
					(ext_nonempty_mask.load(::std::memory_order_relaxed) != 0u ||
					 has_nonempty_deque_bits_relaxed()))
				{
					woke_spin = true;
					woke_mask_only = true;
					break;
				}
			}
			if (woke_spin)
			{
				if (woke_mask_only)
				{
					++stale_mask_wakes;
				}
				continue;
			}

			// Stage 2: Short SMT-friendly backoff (~5 us) then park promptly so active P-cores & oversubscribed worlds run uncontended!
			for (::std::uint_least32_t r{}; r != coarse_rounds; ++r)
			{
				for (unsigned k{}; k != 8u; ++k)
				{
					details::scheduler_impl::cpu_relax_pause();
				}
				if (stopping.load(::std::memory_order_relaxed) ||
					global_range_signal.load(::std::memory_order_acquire) != last_sig)
				{
					woke_spin = true;
					break;
				}
				if (poll_task_masks &&
					(ext_nonempty_mask.load(::std::memory_order_relaxed) != 0u ||
					 has_nonempty_deque_bits_relaxed()))
				{
					woke_spin = true;
					woke_mask_only = true;
					break;
				}
			}
			if (woke_spin)
			{
				if (woke_mask_only)
				{
					++stale_mask_wakes;
				}
				continue;
			}

			recently_busy = false;
			stale_mask_wakes = 0u;
			::std::uint_least32_t const ep{wake_epoch.load(::std::memory_order_seq_cst)};
			if (stopping.load(::std::memory_order_acquire) &&
				detached_in_flight.load(::std::memory_order_acquire) == 0u &&
				blocking_in_flight.load(::std::memory_order_acquire) == 0u)
			{
				return;
			}
			park_worker(slot, ep, last_sig);
		}
	}

#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
	static ::std::uint_least32_t FAST_IO_WINSTDCALL worker_thread_entry(void *raw) noexcept
	{
		auto *w{static_cast<worker_context *>(raw)};
		w->pool->worker_loop(w->slot);
		return 0u;
	}
#else
	static void *worker_thread_entry(void *raw) noexcept
	{
		auto *w{static_cast<worker_context *>(raw)};
		w->pool->worker_loop(w->slot);
		return nullptr;
	}
#endif

	bool launch_worker_slot(::std::size_t slot) noexcept
	{
		return Backend::launch_thread(workers[slot].handle, worker_thread_entry, __builtin_addressof(workers[slot]));
	}

	void init_range_slots_closed() noexcept
	{
		for (::std::size_t r{}; r != concurrent_range_slots; ++r)
		{
			range_slots[r].job.closed.store(true, ::std::memory_order_relaxed);
		}
	}

	void ensure_started(bool force_for_background_io = false) noexcept
	{
		if (started.load(::std::memory_order_acquire)) [[likely]]
		{
			if (force_for_background_io && active_slots.load(::std::memory_order_acquire) <= 1u && deques != nullptr)
			{
				maybe_spawn_elastic_io_worker();
			}
			return;
		}
		while (start_lock.exchange(true, ::std::memory_order_acquire))
		{
			details::scheduler_impl::cpu_relax_pause();
		}
		if (started.load(::std::memory_order_relaxed))
		{
			start_lock.store(false, ::std::memory_order_release);
			return;
		}
		if (compute_slots <= 1u && !force_for_background_io)
		{
			active_slots.store(1u, ::std::memory_order_relaxed);
			started.store(true, ::std::memory_order_release);
			start_lock.store(false, ::std::memory_order_release);
			return;
		}
		Backend::init_sync(sync);
		::std::size_t const alloc_cap{compute_slots + max_elastic_io_workers};
		allocated_cap = alloc_cap;
		void *dq_mem{Backend::alloc_arena(
			sizeof(local_deque_type) * alloc_cap,
			hardware_destructive_interference_align)};
		void *wk_mem{Backend::alloc_arena(
			sizeof(worker_context) * alloc_cap,
			hardware_destructive_interference_align)};
		::std::size_t const shards_per_slot{compute_slots < max_compute_workers ? compute_slots : max_compute_workers};
		::std::size_t const total_shards{concurrent_range_slots * shards_per_slot};
		void *sh_mem{Backend::alloc_arena(
			sizeof(details::scheduler_impl::worker_shard_cursor) * total_shards,
			hardware_destructive_interference_align)};
		if (dq_mem == nullptr || wk_mem == nullptr || sh_mem == nullptr) [[unlikely]]
		{
			if (dq_mem != nullptr)
			{
				Backend::free_arena(dq_mem, sizeof(local_deque_type) * alloc_cap, hardware_destructive_interference_align);
			}
			if (wk_mem != nullptr)
			{
				Backend::free_arena(wk_mem, sizeof(worker_context) * alloc_cap, hardware_destructive_interference_align);
			}
			if (sh_mem != nullptr)
			{
				Backend::free_arena(sh_mem, sizeof(details::scheduler_impl::worker_shard_cursor) * total_shards, hardware_destructive_interference_align);
			}
			compute_slots = 1u;
			active_slots.store(1u, ::std::memory_order_relaxed);
			started.store(true, ::std::memory_order_release);
			start_lock.store(false, ::std::memory_order_release);
			return;
		}
		deques = static_cast<local_deque_type *>(dq_mem);
		workers = static_cast<worker_context *>(wk_mem);
		range_shards_arena = static_cast<details::scheduler_impl::worker_shard_cursor *>(sh_mem);
		for (::std::size_t k{}; k != total_shards; ++k)
		{
			::new (static_cast<void *>(range_shards_arena + k)) details::scheduler_impl::worker_shard_cursor{};
		}
		for (::std::size_t r{}; r != concurrent_range_slots; ++r)
		{
			range_slots[r].shards = range_shards_arena + (r * shards_per_slot);
		}
		for (::std::size_t i{}; i != alloc_cap; ++i)
		{
			::new (static_cast<void *>(deques + i)) local_deque_type();
			::new (static_cast<void *>(workers + i)) worker_context{this, i, {}, false};
		}
		::std::size_t const target_initial{compute_slots <= 1u && force_for_background_io ? 2u : compute_slots};
		initial_launch_target.store(target_initial, ::std::memory_order_relaxed);
		active_slots.store(target_initial, ::std::memory_order_release);
		started.store(true, ::std::memory_order_release);

		// Kick off binary-tree roots (slots 1 and 2); children spawn 2i+1 and 2i+2 concurrently!
		spawn_tree_child(1u);
		spawn_tree_child(2u);
		start_lock.store(false, ::std::memory_order_release);
	}

	void maybe_spawn_elastic_io_worker() noexcept
	{
		if (deques == nullptr || workers == nullptr)
		{
			return;
		}
		::std::size_t const cur_active{active_slots.load(::std::memory_order_acquire)};
		::std::size_t const cur_bg_threads{cur_active > 1u ? (cur_active - 1u) : 0u};
		::std::size_t const blocked{blocking_in_flight.load(::std::memory_order_acquire)};
		if (blocked < cur_bg_threads || cur_active >= allocated_cap)
		{
			return;
		}
		if (elastic_spawn_lock.exchange(true, ::std::memory_order_acquire))
		{
			return;
		}
		::std::size_t const slot{active_slots.load(::std::memory_order_relaxed)};
		if (slot < allocated_cap && blocking_in_flight.load(::std::memory_order_relaxed) >= (slot > 1u ? (slot - 1u) : 0u))
		{
			tree_spawners_in_flight.fetch_add(1u, ::std::memory_order_acq_rel);
			workers[slot].valid.store(true, ::std::memory_order_relaxed);
			if (launch_worker_slot(slot))
			{
				active_slots.store(slot + 1u, ::std::memory_order_release);
			}
			else
			{
				workers[slot].valid.store(false, ::std::memory_order_relaxed);
				tree_spawners_in_flight.fetch_sub(1u, ::std::memory_order_release);
			}
		}
		elastic_spawn_lock.store(false, ::std::memory_order_release);
	}

public:
	inline explicit basic_work_stealing_pool(::std::size_t requested_threads = 0u) noexcept
		: topo(details::scheduler_os::cached_hardware_topology())
	{
		init_range_slots_closed();
		::std::size_t const hw{topo.logical_cpus != 0u ? topo.logical_cpus : 1u};
		::std::size_t const n{requested_threads != 0u ? requested_threads : hw};
		compute_slots = n > max_compute_workers ? max_compute_workers : (n == 0u ? 1u : n);
		active_slots.store(compute_slots, ::std::memory_order_relaxed);
		if (compute_slots <= 1u)
		{
			topo.adaptive_spin_iterations = 0u;
		}
	}

	inline basic_work_stealing_pool(::std::size_t requested_threads, cache_numa_topology_info custom_topo) noexcept
		: topo(custom_topo)
	{
		init_range_slots_closed();
		topo.recompute_derived_thresholds();
		::std::size_t const hw{topo.logical_cpus != 0u ? topo.logical_cpus : 1u};
		::std::size_t const n{requested_threads != 0u ? requested_threads : hw};
		compute_slots = n > max_compute_workers ? max_compute_workers : (n == 0u ? 1u : n);
		active_slots.store(compute_slots, ::std::memory_order_relaxed);
		if (compute_slots <= 1u)
		{
			topo.adaptive_spin_iterations = 0u;
		}
	}

	inline basic_work_stealing_pool(basic_work_stealing_pool const &)
		FAST_IO_DELETED_REASON("basic_work_stealing_pool manages OS worker threads and Chase-Lev deques");
	inline basic_work_stealing_pool &operator=(basic_work_stealing_pool const &)
		FAST_IO_DELETED_REASON("basic_work_stealing_pool manages OS worker threads and Chase-Lev deques");

	inline ~basic_work_stealing_pool()
	{
		if (started.load(::std::memory_order_acquire) && workers != nullptr)
		{
			while (tree_spawners_in_flight.load(::std::memory_order_acquire) != 0u)
			{
				details::scheduler_impl::cpu_relax_pause();
			}
			while (detached_in_flight.load(::std::memory_order_acquire) != 0u ||
				   blocking_in_flight.load(::std::memory_order_acquire) != 0u)
			{
				if (!try_help_any_work(0u))
				{
					force_notify_all_workers();
					details::scheduler_impl::cpu_relax_pause();
				}
			}
			stopping.store(true, ::std::memory_order_release);
			force_notify_all_workers();
			::std::size_t const joined_limit{active_slots.load(::std::memory_order_acquire)};
			for (::std::size_t i{1u}; i < joined_limit; ++i)
			{
				if (workers[i].valid.load(::std::memory_order_acquire))
				{
					Backend::join_thread(workers[i].handle);
				}
			}
			Backend::free_arena(
				deques, sizeof(local_deque_type) * allocated_cap,
				hardware_destructive_interference_align);
			for (::std::size_t s{}; s != max_ext_shards; ++s)
			{
				ext_shard_type *sh{ext_shards[s].load(::std::memory_order_relaxed)};
				if (sh != nullptr)
				{
					Backend::free_arena(sh, sizeof(ext_shard_type), hardware_destructive_interference_align);
					ext_shards[s].store(nullptr, ::std::memory_order_relaxed);
				}
			}
			Backend::free_arena(
				workers, sizeof(worker_context) * allocated_cap,
				hardware_destructive_interference_align);
			if (range_shards_arena != nullptr)
			{
				::std::size_t const shards_per_slot{compute_slots < max_compute_workers ? compute_slots : max_compute_workers};
				Backend::free_arena(
					range_shards_arena,
					sizeof(details::scheduler_impl::worker_shard_cursor) * concurrent_range_slots * shards_per_slot,
					hardware_destructive_interference_align);
			}
		}
		Backend::destroy_sync(sync);
	}

	[[nodiscard]] inline cache_numa_topology_info const &topology() const noexcept
	{
		return topo;
	}

	[[nodiscard]] inline ::std::size_t concurrency() const noexcept
	{
		return compute_slots;
	}

	[[nodiscard]] inline ::std::size_t active_worker_slots() const noexcept
	{
		return active_slots.load(::std::memory_order_relaxed);
	}

	[[nodiscard]] inline ::std::size_t current_worker_slot() const noexcept
	{
		return tls_owner == this ? tls_worker_slot : 0u;
	}

	[[nodiscard]] inline ::std::size_t worker_l3_cluster(::std::size_t slot) const noexcept
	{
		::std::size_t const c{topo.l3_clusters > 1u ? topo.l3_clusters : 1u};
		return ((slot % compute_slots) * c) / compute_slots;
	}

	[[nodiscard]] inline ::std::size_t worker_numa_node(::std::size_t slot) const noexcept
	{
		::std::size_t const n{topo.numa_nodes > 1u ? topo.numa_nodes : 1u};
		return ((slot % compute_slots) * n) / compute_slots;
	}

	inline void nested_fork_join_range(
		::std::size_t first, ::std::size_t last, ::std::size_t split_threshold,
		unsigned depth_rem, range_leaf_fn fn, void *ctx) noexcept
	{
		if (last - first <= split_threshold || depth_rem == 0u)
		{
			fn(ctx, first, last, current_worker_slot());
			return;
		}
		// True per-deque demand check: only throttle deeper splits when THIS worker's own deque already has >= 2
		// un-stolen tasks waiting AND no workers are parked (never blocks splitting a giant section like linker `.debug_info`!).
		if (depth_rem <= 3u && tls_owner == this && deques != nullptr &&
			deques[tls_worker_slot].size_approx() >= 2 &&
			!has_parked_workers_relaxed())
		{
			fn(ctx, first, last, tls_worker_slot);
			return;
		}
		::std::size_t const mid{first + (last - first) / 2u};
		fork_join_two(
			[&]() noexcept { nested_fork_join_range(first, mid, split_threshold, depth_rem - 1u, fn, ctx); },
			[&]() noexcept { nested_fork_join_range(mid, last, split_threshold, depth_rem - 1u, fn, ctx); });
	}

	/** @brief Non-blocking range-slot handle enabling Double-Buffered Ping-Pong Pipeline overlap! */
	struct async_range_handle
	{
		range_ring_slot *rs{};
		::std::size_t span{};
		::std::size_t my_slot{};
		::std::size_t my_p{};
		::std::uint_least64_t slot_bit{};
	};

	[[nodiscard]] inline async_range_handle start_async_range(
		::std::size_t first, ::std::size_t last, ::std::size_t grain,
		range_leaf_fn fn, void *ctx) noexcept
	{
		if (first >= last)
		{
			return {};
		}
		if (grain == 0u)
		{
			grain = 1u;
		}
		::std::size_t const span{last - first};
		if (compute_slots <= 1u || span <= grain)
		{
			fn(ctx, first, last, current_worker_slot());
			return {};
		}
		ensure_started();
		if (compute_slots <= 1u || tls_owner == this)
		{
			execute_range(first, last, grain, schedule_kind::work_stealing, fn, ctx);
			return {};
		}
		::std::size_t const max_needed{(span + grain - 1u) / grain};
		::std::size_t const rr_start{range_slot_rr.fetch_add(1u, ::std::memory_order_relaxed)};
		for (::std::size_t k{}; k != concurrent_range_slots; ++k)
		{
			::std::size_t const r{(rr_start + k) % concurrent_range_slots};
			if (!range_slots[r].busy.load(::std::memory_order_relaxed) &&
				!range_slots[r].busy.exchange(true, ::std::memory_order_acquire))
			{
				auto &rs{range_slots[r]};
				::std::size_t const P{max_needed < compute_slots ? max_needed : compute_slots};
				bool const use_packed{span <= 0xFFFFFFFFu && grain <= 0xFFFFFFFFu};
				::std::size_t const grains_per{(max_needed + P - 1u) / P};
				::std::size_t const chunk_per{grains_per * grain};
				if (use_packed)
				{
					for (::std::size_t i{}; i != P; ++i)
					{
						::std::size_t const off{i * chunk_per};
						if (off < span)
						{
							::std::size_t const rem{span - off};
							::std::size_t const end_off{off + (rem < chunk_per ? rem : chunk_per)};
							rs.shards[i].packed_bounds.store(
								details::scheduler_impl::pack_rel_bounds(
									static_cast<::std::uint_least32_t>(off),
									static_cast<::std::uint_least32_t>(end_off)),
								::std::memory_order_relaxed);
						}
						else
						{
							rs.shards[i].packed_bounds.store(
								details::scheduler_impl::pack_rel_bounds(
									static_cast<::std::uint_least32_t>(span),
									static_cast<::std::uint_least32_t>(span)),
								::std::memory_order_relaxed);
						}
					}
				}
				else
				{
					for (::std::size_t i{}; i != P; ++i)
					{
						::std::size_t const off{i * chunk_per};
						if (off < span)
						{
							::std::size_t const b{first + off};
							::std::size_t const rem{span - off};
							rs.shards[i].next_idx.store(b, ::std::memory_order_relaxed);
							rs.shards[i].end_idx = b + (rem < chunk_per ? rem : chunk_per);
						}
						else
						{
							rs.shards[i].next_idx.store(last, ::std::memory_order_relaxed);
							rs.shards[i].end_idx = last;
						}
					}
				}
				::std::size_t const my_slot{tls_owner == this ? tls_worker_slot : (allocated_cap + r)};
				::std::size_t const my_p{my_slot < P ? my_slot : (my_slot % P)};
				::std::uint_least64_t const slot_bit{::std::uint_least64_t{1u} << r};
				rs.job.fn = fn;
				rs.job.ctx = ctx;
				rs.job.first = first;
				rs.job.last = last;
				rs.job.grain = grain;
				rs.job.num_participants = P;
				rs.job.l3_clusters = topo.l3_clusters;
				rs.job.numa_nodes = topo.numa_nodes;
				rs.job.kind = schedule_kind::work_stealing;
				rs.job.use_packed_split = use_packed;
				rs.job.aff_boundaries = nullptr;
				rs.job.guided_cursor.store(first, ::std::memory_order_relaxed);
				rs.job.completed_span.store(0u, ::std::memory_order_relaxed);
				rs.job.shards = rs.shards;
				rs.epoch.store(rs.epoch.load(::std::memory_order_relaxed) + 1u, ::std::memory_order_release);
				rs.job.closed.store(false, ::std::memory_order_seq_cst);
				active_range_mask.fetch_or(slot_bit, ::std::memory_order_release);
				global_range_signal.fetch_add(1u, ::std::memory_order_seq_cst);
				notify_workers_if_parked_no_fence(P > 1u ? static_cast<::std::uint_least32_t>(P - 1u) : 1u);
				return {__builtin_addressof(rs), span, my_slot, my_p, slot_bit};
			}
		}
		execute_range(first, last, grain, schedule_kind::work_stealing, fn, ctx);
		return {};
	}

	inline void finish_async_range(async_range_handle h) noexcept
	{
		if (h.rs == nullptr)
		{
			return;
		}
		auto &rs{*h.rs};
		if (rs.job.completed_span.load(::std::memory_order_relaxed) < h.span)
		{
			details::scheduler_impl::execute_range_participant(rs.job, h.my_slot);
		}
		while (rs.job.completed_span.load(::std::memory_order_acquire) < h.span)
		{
			if (!try_run_one_task(h.my_slot < allocated_cap ? h.my_slot : 0u))
			{
				details::scheduler_impl::cpu_relax_pause();
			}
		}
		active_range_mask.fetch_and(~h.slot_bit, ::std::memory_order_release);
		rs.job.closed.store(true, ::std::memory_order_seq_cst);
		while (rs.job.in_flight.load(::std::memory_order_seq_cst) != 0u)
		{
			details::scheduler_impl::cpu_relax_pause();
		}
		rs.busy.store(false, ::std::memory_order_release);
	}

	inline void dispatch_on_range_slot(
		range_ring_slot &rs, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
		::std::size_t P, schedule_kind kind, ::std::size_t const *aff_bounds,
		range_leaf_fn fn, void *ctx, bool use_packed_split = false) noexcept
	{
		::std::size_t const span{last - first};
		::std::size_t const slot_idx{static_cast<::std::size_t>(__builtin_addressof(rs) - range_slots)};
		::std::size_t const my_slot{tls_owner == this ? tls_worker_slot : (allocated_cap + slot_idx)};
		::std::size_t const my_p{my_slot < P ? my_slot : (my_slot % P)};
		::std::uint_least64_t const slot_bit{::std::uint_least64_t{1u} << slot_idx};
		rs.job.fn = fn;
		rs.job.ctx = ctx;
		rs.job.first = first;
		rs.job.last = last;
		rs.job.grain = grain;
		rs.job.num_participants = P;
		rs.job.l3_clusters = topo.l3_clusters;
		rs.job.numa_nodes = topo.numa_nodes;
		rs.job.kind = kind;
		rs.job.use_packed_split = use_packed_split;
		rs.job.aff_boundaries = aff_bounds;
		if (kind == schedule_kind::numa_affinity || kind == schedule_kind::static_balanced)
		{
			rs.job.slice_claimed_mask[0].store(0u, ::std::memory_order_relaxed);
			rs.job.slice_claimed_mask[1].store(0u, ::std::memory_order_relaxed);
			rs.job.slice_claimed_mask[2].store(0u, ::std::memory_order_relaxed);
			rs.job.slice_claimed_mask[my_p >> 6u].store(
				::std::uint_least64_t{1u} << (my_p & 63u), ::std::memory_order_relaxed);
		}
		rs.job.guided_cursor.store(first, ::std::memory_order_relaxed);
		rs.job.completed_span.store(0u, ::std::memory_order_relaxed);
		rs.job.shards = rs.shards;

		rs.epoch.store(rs.epoch.load(::std::memory_order_relaxed) + 1u, ::std::memory_order_release);
		rs.job.closed.store(false, ::std::memory_order_seq_cst);
		active_range_mask.fetch_or(slot_bit, ::std::memory_order_release);
		global_range_signal.fetch_add(1u, ::std::memory_order_seq_cst);
		notify_workers_if_parked_no_fence(P > 1u ? static_cast<::std::uint_least32_t>(P - 1u) : 1u);

		if (kind == schedule_kind::numa_affinity || kind == schedule_kind::static_balanced)
		{
			::std::size_t const b{
				aff_bounds != nullptr ? (first + aff_bounds[my_p]) : (first + (my_p * span) / P)};
			::std::size_t const e{
				aff_bounds != nullptr ? (first + aff_bounds[my_p + 1u]) : (first + ((my_p + 1u) * span) / P)};
			if (b < e)
			{
				fn(ctx, b, e, my_slot);
				rs.job.completed_span.fetch_add(e - b, ::std::memory_order_release);
			}
			if (rs.job.completed_span.load(::std::memory_order_relaxed) < span)
			{
				details::scheduler_impl::execute_range_participant(rs.job, my_slot);
			}
		}
		else
		{
			details::scheduler_impl::execute_range_participant(rs.job, my_slot);
		}

		while (rs.job.completed_span.load(::std::memory_order_acquire) < span)
		{
			if (!try_run_one_task(my_slot < allocated_cap ? my_slot : 0u))
			{
				details::scheduler_impl::cpu_relax_pause();
			}
		}
		active_range_mask.fetch_and(~slot_bit, ::std::memory_order_release);
		rs.job.closed.store(true, ::std::memory_order_seq_cst);
		while (rs.job.in_flight.load(::std::memory_order_seq_cst) != 0u)
		{
			details::scheduler_impl::cpu_relax_pause();
		}
		rs.busy.store(false, ::std::memory_order_release);
	}

	inline void execute_range(
		::std::size_t first, ::std::size_t last, ::std::size_t grain,
		schedule_kind kind, range_leaf_fn fn, void *ctx) noexcept
	{
		if (first >= last)
		{
			return;
		}
		if (grain == 0u)
		{
			grain = 1u;
		}
		::std::size_t const span{last - first};
		if (compute_slots <= 1u || span <= grain)
		{
			fn(ctx, first, last, current_worker_slot());
			return;
		}
		ensure_started();
		if (compute_slots <= 1u)
		{
			fn(ctx, first, last, 0u);
			return;
		}
		// Nested parallel_for (`tls_owner == this`), OR tiny <=8-grain range while another range is already active:
		// avoid global 32-core `global_range_signal` broadcast contention!
		::std::size_t const max_needed{(span + grain - 1u) / grain};
		if (tls_owner == this ||
			(max_needed <= 8u && active_range_mask.load(::std::memory_order_relaxed) != 0u))
		{
			::std::size_t const nested_thresh{
				tls_owner == this ? ((span / compute_slots) > grain ? (span / compute_slots) : grain) : grain};
			nested_fork_join_range(first, last, nested_thresh, 5u, fn, ctx);
			return;
		}
		external_slot0_guard g0{this};
		::std::size_t const rr_start{range_slot_rr.fetch_add(1u, ::std::memory_order_relaxed)};

		for (::std::size_t k{}; k != concurrent_range_slots; ++k)
		{
			::std::size_t const r{(rr_start + k) % concurrent_range_slots};
			if (!range_slots[r].busy.load(::std::memory_order_relaxed) &&
				!range_slots[r].busy.exchange(true, ::std::memory_order_acquire))
			{
				auto &rs{range_slots[r]};
				::std::size_t const P{max_needed < compute_slots ? max_needed : compute_slots};
				bool const use_packed{
					kind != schedule_kind::guided &&
					kind != schedule_kind::static_balanced &&
					kind != schedule_kind::numa_affinity &&
					span <= 0xFFFFFFFFu && grain <= 0xFFFFFFFFu};
				if (kind != schedule_kind::guided &&
					kind != schedule_kind::static_balanced &&
					kind != schedule_kind::numa_affinity)
				{
					::std::size_t const grains_per{(max_needed + P - 1u) / P};
					::std::size_t const chunk_per{grains_per * grain};
					if (use_packed)
					{
						for (::std::size_t i{}; i != P; ++i)
						{
							::std::size_t const off{i * chunk_per};
							if (off < span)
							{
								::std::size_t const rem{span - off};
								::std::size_t const end_off{off + (rem < chunk_per ? rem : chunk_per)};
								rs.shards[i].packed_bounds.store(
									details::scheduler_impl::pack_rel_bounds(
										static_cast<::std::uint_least32_t>(off),
										static_cast<::std::uint_least32_t>(end_off)),
									::std::memory_order_relaxed);
							}
							else
							{
								rs.shards[i].packed_bounds.store(
									details::scheduler_impl::pack_rel_bounds(
										static_cast<::std::uint_least32_t>(span),
										static_cast<::std::uint_least32_t>(span)),
									::std::memory_order_relaxed);
							}
						}
					}
					else
					{
						for (::std::size_t i{}; i != P; ++i)
						{
							::std::size_t const off{i * chunk_per};
							if (off < span)
							{
								::std::size_t const b{first + off};
								::std::size_t const rem{span - off};
								rs.shards[i].next_idx.store(b, ::std::memory_order_relaxed);
								rs.shards[i].end_idx = b + (rem < chunk_per ? rem : chunk_per);
							}
							else
							{
								rs.shards[i].next_idx.store(last, ::std::memory_order_relaxed);
								rs.shards[i].end_idx = last;
							}
						}
					}
				}
				dispatch_on_range_slot(rs, first, last, grain, P, kind, nullptr, fn, ctx, use_packed);
				return;
			}
		}

		::std::size_t const nested_thresh{(span / (compute_slots * 2u)) > grain ? (span / (compute_slots * 2u)) : grain};
		nested_fork_join_range(first, last, nested_thresh, 4u, fn, ctx);
	}

	inline void execute_affinity_range(
		::std::size_t first, ::std::size_t last, ::std::size_t grain,
		affinity_partitioner &aff, range_leaf_fn fn, void *ctx) noexcept
	{
		if (first >= last)
		{
			return;
		}
		if (grain == 0u)
		{
			grain = 1u;
		}
		::std::size_t const span{last - first};
		if (compute_slots <= 1u || span <= grain)
		{
			fn(ctx, first, last, current_worker_slot());
			return;
		}
		ensure_started();
		if (compute_slots <= 1u)
		{
			fn(ctx, first, last, 0u);
			return;
		}
		if (tls_owner == this)
		{
			::std::size_t const nested_thresh{(span / compute_slots) > grain ? (span / compute_slots) : grain};
			nested_fork_join_range(first, last, nested_thresh, 5u, fn, ctx);
			return;
		}
		external_slot0_guard g0{this};

		::std::size_t const max_needed{(span + grain - 1u) / grain};
		::std::size_t const P{max_needed < compute_slots ? max_needed : compute_slots};
		if (aff.recorded_span != span || aff.recorded_workers != static_cast<::std::uint_least16_t>(P))
		{
			aff.recorded_span = span;
			aff.recorded_workers = static_cast<::std::uint_least16_t>(P);
			for (::std::size_t i{}; i <= P; ++i)
			{
				aff.boundaries[i] = (i * span) / P;
			}
		}

		::std::size_t const rr_start{range_slot_rr.fetch_add(1u, ::std::memory_order_relaxed)};
		for (::std::size_t k{}; k != concurrent_range_slots; ++k)
		{
			::std::size_t const r{(rr_start + k) % concurrent_range_slots};
			if (!range_slots[r].busy.load(::std::memory_order_relaxed) &&
				!range_slots[r].busy.exchange(true, ::std::memory_order_acquire))
			{
				dispatch_on_range_slot(
					range_slots[r], first, last, grain, P,
					schedule_kind::numa_affinity, aff.boundaries, fn, ctx);
				return;
			}
		}
		execute_range(first, last, grain, schedule_kind::numa_affinity, fn, ctx);
	}

	[[nodiscard]] inline bool push_task_item_ex(
		details::scheduler_impl::task_slot const &item, bool &out_pushed_ext, bool &out_new_ext_shard) noexcept
	{
		::std::size_t const cur_active{active_slots.load(::std::memory_order_acquire)};
		if (tls_owner == this && tls_worker_slot < cur_active && deques[tls_worker_slot].push(item))
		{
			mark_deque_nonempty(tls_worker_slot);
			out_pushed_ext = false;
			out_new_ext_shard = false;
			return true;
		}
		::std::size_t const base{
			(tls_owner == this) ? (tls_worker_slot & (max_ext_shards - 1u)) : external_thread_shard_index()};
		for (::std::size_t probe{}; probe != 8u; ++probe)
		{
			::std::size_t const s{
				probe == 0u ? base
							: (probe == 1u ? ((base ^ 16u) & (max_ext_shards - 1u))
										   : ((base + probe * 7u) & (max_ext_shards - 1u)))};
			ext_shard_type *sh{get_or_create_ext_shard(s)};
			if (sh != nullptr && sh->push(item))
			{
				out_new_ext_shard = mark_ext_nonempty(s);
				out_pushed_ext = true;
				return true;
			}
		}
		out_pushed_ext = false;
		out_new_ext_shard = false;
		return false;
	}

	[[nodiscard]] inline bool push_task_item(details::scheduler_impl::task_slot const &item) noexcept
	{
		bool ext{};
		bool newly_active{};
		return push_task_item_ex(item, ext, newly_active);
	}

	inline void notify_after_push(bool pushed_ext, bool new_ext_shard, ::std::uint_least32_t default_want) noexcept
	{
		if (pushed_ext)
		{
			if (!has_parked_workers_relaxed()) [[likely]]
			{
				return;
			}
			::std::uint_least32_t want{default_want};
			if (new_ext_shard)
			{
				unsigned const active_sh{
					details::scheduler_impl::popcount64_fast(ext_nonempty_mask.load(::std::memory_order_relaxed))};
				::std::uint_least32_t const max_w{
					compute_slots > 1u ? static_cast<::std::uint_least32_t>(compute_slots - 1u) : 1u};
				::std::uint_least32_t const scaled{active_sh > want ? active_sh : want};
				want = scaled < max_w ? scaled : max_w;
			}
			notify_workers_if_parked_no_fence(want);
		}
		else
		{
			notify_workers_if_parked(default_want);
		}
	}

	[[nodiscard]] inline bool submit_task(task_leaf_fn fn, void *ctx, task_kind kind) noexcept
	{
		if (kind == task_kind::compute)
		{
			if (compute_slots <= 1u)
			{
				fn(ctx, 0u);
				return true;
			}
			ensure_started();
			if (active_slots.load(::std::memory_order_acquire) <= 1u || deques == nullptr)
			{
				fn(ctx, 0u);
				return true;
			}
			bool pushed_ext{};
			bool new_ext_shard{};
			if (push_task_item_ex({fn, ctx, task_kind::compute}, pushed_ext, new_ext_shard)) [[likely]]
			{
				notify_after_push(pushed_ext, new_ext_shard, 1u);
				return true;
			}
			fn(ctx, current_worker_slot());
			return true;
		}
		if (kind == task_kind::detached)
		{
			if (compute_slots <= 1u || stopping.load(::std::memory_order_acquire))
			{
				return false;
			}
			ensure_started();
			if (active_slots.load(::std::memory_order_acquire) <= 1u || deques == nullptr)
			{
				return false;
			}
			detached_in_flight.fetch_add(1u, ::std::memory_order_acq_rel);
			bool pushed_ext{};
			bool new_ext_shard{};
			if (push_task_item_ex({fn, ctx, task_kind::detached}, pushed_ext, new_ext_shard)) [[likely]]
			{
				notify_after_push(pushed_ext, new_ext_shard, 1u);
				return true;
			}
			detached_in_flight.fetch_sub(1u, ::std::memory_order_relaxed);
			return false;
		}
		// `parallel_task_kind::blocking_io`
		if (stopping.load(::std::memory_order_acquire))
		{
			return false;
		}
		ensure_started(true);
		if (active_slots.load(::std::memory_order_acquire) <= 1u || deques == nullptr)
		{
			return false;
		}
		blocking_in_flight.fetch_add(1u, ::std::memory_order_acq_rel);
		maybe_spawn_elastic_io_worker();
		bool pushed_ext{};
		bool new_ext_shard{};
		if (push_task_item_ex({fn, ctx, task_kind::blocking_io}, pushed_ext, new_ext_shard)) [[likely]]
		{
			notify_after_push(pushed_ext, new_ext_shard, 1u);
			return true;
		}
		blocking_in_flight.fetch_sub(1u, ::std::memory_order_relaxed);
		return false;
	}

	inline void submit_task_batch(
		task_leaf_fn fn, void *const *ctxs, ::std::size_t count, task_kind kind) noexcept
	{
		if (count == 0u)
		{
			return;
		}
		if (kind != task_kind::compute)
		{
			for (::std::size_t i{}; i != count; ++i)
			{
				(void)submit_task(fn, ctxs[i], kind);
			}
			return;
		}
		if (compute_slots <= 1u)
		{
			for (::std::size_t i{}; i != count; ++i)
			{
				fn(ctxs[i], 0u);
			}
			return;
		}
		ensure_started();
		if (active_slots.load(::std::memory_order_acquire) <= 1u || deques == nullptr)
		{
			for (::std::size_t i{}; i != count; ++i)
			{
				fn(ctxs[i], 0u);
			}
			return;
		}
		// Stripe bulk chunks across all external shards so every worker wakes into its own non-empty shard!
		::std::size_t const active_shards{compute_slots < max_ext_shards ? compute_slots : max_ext_shards};
		::std::size_t const chunk_sz{count >= active_shards * 8u ? 64u : ((count + active_shards - 1u) / active_shards)};
		::std::size_t rr{batch_rr_shard.fetch_add(1u, ::std::memory_order_relaxed)};
		::std::size_t idx{};
		::std::size_t pushed_total{};
		while (idx < count)
		{
			::std::size_t const want_n{(count - idx) < chunk_sz ? (count - idx) : chunk_sz};
			::std::size_t const s{rr & (max_ext_shards - 1u)};
			++rr;
			ext_shard_type *sh{get_or_create_ext_shard(s)};
			::std::size_t got{sh != nullptr ? sh->push_batch(fn, ctxs + idx, want_n, kind) : 0u};
			if (got != 0u) [[likely]]
			{
				(void)mark_ext_nonempty(s);
				idx += got;
				pushed_total += got;
				if (pushed_total == got && has_parked_workers_relaxed()) [[unlikely]]
				{
					::std::size_t const max_w{compute_slots > 1u ? (compute_slots - 1u) : 1u};
					::std::size_t const w{count < max_w ? count : max_w};
					notify_workers_if_parked_no_fence(static_cast<::std::uint_least32_t>(w));
				}
			}
			else
			{
				// All probed shards saturated: execute 1 inline as backpressure while workers drain!
				fn(ctxs[idx], current_worker_slot());
				++idx;
			}
		}
		if (pushed_total != 0u && has_parked_workers_relaxed()) [[unlikely]]
		{
			::std::size_t const max_w{compute_slots > 1u ? (compute_slots - 1u) : 1u};
			::std::size_t const w{pushed_total < max_w ? pushed_total : max_w};
			notify_workers_if_parked_no_fence(static_cast<::std::uint_least32_t>(w));
		}
	}

	[[nodiscard]] inline bool try_acquire_external_slot0() noexcept
	{
		if (tls_owner == nullptr &&
			!slot0_claimed.load(::std::memory_order_relaxed) &&
			!slot0_claimed.exchange(true, ::std::memory_order_acquire))
		{
			tls_owner = this;
			tls_worker_slot = 0u;
			return true;
		}
		return false;
	}

	inline void release_external_slot0() noexcept
	{
		if (deques != nullptr)
		{
			refresh_deque_bit_if_empty(0u);
		}
		tls_owner = nullptr;
		tls_worker_slot = 0u;
		slot0_claimed.store(false, ::std::memory_order_release);
	}

	inline void wait_for_token(wait_token &tok) noexcept
	{
		external_slot0_guard g0{this};
		if (has_parked_workers_relaxed()) [[unlikely]]
		{
			notify_workers_if_parked_no_fence(
				static_cast<::std::uint_least32_t>(compute_slots > 1u ? (compute_slots - 1u) : 1u));
		}
		::std::size_t const help_slot{
			tls_owner == this ? tls_worker_slot : external_thread_shard_index()};
		while (tok.pending.load(::std::memory_order_acquire) != 0u)
		{
			if (!try_help_any_work(help_slot))
			{
				details::scheduler_impl::cpu_relax_pause();
			}
		}
	}

	inline void help_one_pending_task() noexcept
	{
		::std::size_t const help_slot{
			tls_owner == this ? tls_worker_slot : external_thread_shard_index()};
		(void)try_help_any_work(help_slot);
	}

	template <typename LeftFn, typename RightFn>
	inline void fork_join_two(LeftFn &&left_fn, RightFn &&right_fn) noexcept
	{
		if (compute_slots <= 1u)
		{
			left_fn();
			right_fn();
			return;
		}
		ensure_started();
		if (compute_slots <= 1u || deques == nullptr)
		{
			left_fn();
			right_fn();
			return;
		}
		external_slot0_guard g0{this};
		struct right_task_state
		{
			::std::remove_reference_t<RightFn> *fn_ptr{};
			::std::atomic<bool> done{false};
		};
		right_task_state st{__builtin_addressof(right_fn), false};
		::std::size_t const my_slot{current_worker_slot()};
		task_leaf_fn const leaf{
			[](void *raw, ::std::size_t) noexcept {
				auto *s{static_cast<right_task_state *>(raw)};
				(*s->fn_ptr)();
				s->done.store(true, ::std::memory_order_release);
			}};
		bool pushed_ext{};
		bool new_ext_shard{};
		if (!push_task_item_ex({leaf, __builtin_addressof(st), task_kind::compute}, pushed_ext, new_ext_shard))
		{
			left_fn();
			right_fn();
			return;
		}
		notify_after_push(pushed_ext, new_ext_shard, 1u);

		left_fn();

		if (!st.done.load(::std::memory_order_acquire))
		{
			// Work-first LIFO direct self-pop fast path: if nobody stole `right_fn`, pop it straight off our L1 deque
			// and invoke directly with ZERO atomic `st.done` store and ZERO indirect call!
			if (tls_owner == this && my_slot < active_slots.load(::std::memory_order_relaxed) &&
				!deques[my_slot].empty_approx())
			{
				details::scheduler_impl::task_slot popped{};
				if (deques[my_slot].pop(popped))
				{
					if (popped.ctx == __builtin_addressof(st)) [[likely]]
					{
						right_fn();
						return;
					}
					run_popped_task_slot(popped, my_slot);
				}
			}
			while (!st.done.load(::std::memory_order_acquire))
			{
				if (!try_help_any_work(my_slot))
				{
					details::scheduler_impl::cpu_relax_pause();
				}
			}
		}
	}
};

template <typename Backend>
inline cache_numa_topology_info cache_numa_topology_define(basic_work_stealing_pool<Backend> const &p) noexcept
{
	return p.topology();
}

template <typename Backend>
inline ::std::size_t scheduler_concurrency_define(basic_work_stealing_pool<Backend> const &p) noexcept
{
	return p.concurrency();
}

template <typename Backend>
inline ::std::size_t scheduler_worker_index_define(basic_work_stealing_pool<Backend> const &p) noexcept
{
	return p.current_worker_slot();
}

template <typename Backend>
inline ::std::size_t scheduler_worker_l3_cluster_define(basic_work_stealing_pool<Backend> const &p, ::std::size_t slot) noexcept
{
	return p.worker_l3_cluster(slot);
}

template <typename Backend>
inline ::std::size_t scheduler_worker_numa_node_define(basic_work_stealing_pool<Backend> const &p, ::std::size_t slot) noexcept
{
	return p.worker_numa_node(slot);
}

template <typename Backend>
inline void parallel_for_range_define(
	basic_work_stealing_pool<Backend> &p, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	schedule_kind kind, range_leaf_fn fn, void *ctx) noexcept
{
	p.execute_range(first, last, grain, kind, fn, ctx);
}

template <typename Backend>
inline void parallel_for_affinity_define(
	basic_work_stealing_pool<Backend> &p, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	affinity_partitioner &aff, range_leaf_fn fn, void *ctx) noexcept
{
	p.execute_affinity_range(first, last, grain, aff, fn, ctx);
}

template <typename Backend>
inline bool parallel_submit_define(
	basic_work_stealing_pool<Backend> &p, task_leaf_fn fn, void *ctx, task_kind kind) noexcept
{
	return p.submit_task(fn, ctx, kind);
}

template <typename Backend>
inline void parallel_submit_batch_define(
	basic_work_stealing_pool<Backend> &p, task_leaf_fn fn, void *const *ctxs, ::std::size_t count,
	task_kind kind) noexcept
{
	p.submit_task_batch(fn, ctxs, count, kind);
}

template <typename Backend>
inline void parallel_wait_define(basic_work_stealing_pool<Backend> &p, wait_token &tok) noexcept
{
	p.wait_for_token(tok);
}

#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
using win32_work_stealing_pool_9xa = basic_work_stealing_pool<details::scheduler_impl::win32_scheduler_backend<::fast_io::win32_family::ansi_9x>>;
using win32_work_stealing_pool_ntw = basic_work_stealing_pool<details::scheduler_impl::win32_scheduler_backend<::fast_io::win32_family::wide_nt>>;
using win32_work_stealing_pool = basic_work_stealing_pool<details::scheduler_impl::win32_scheduler_backend<::fast_io::win32_family::native>>;
#if !defined(_WIN32_WINDOWS)
using nt_work_stealing_pool = basic_work_stealing_pool<details::scheduler_impl::nt_scheduler_backend<::fast_io::nt_family::nt>>;
using zw_work_stealing_pool = basic_work_stealing_pool<details::scheduler_impl::nt_scheduler_backend<::fast_io::nt_family::zw>>;
// NTAPI-First Priority on Windows NT (matching `native_thread = nt_thread` and `native_file = nt_file`)!
using work_stealing_pool = nt_work_stealing_pool;
#else
using work_stealing_pool = win32_work_stealing_pool;
#endif
#elif defined(__wasi__) && defined(_REENTRANT)
using work_stealing_pool = inline_serial_scheduler;
#else
using posix_work_stealing_pool = basic_work_stealing_pool<details::scheduler_impl::posix_scheduler_backend>;
using work_stealing_pool = posix_work_stealing_pool;
#endif

inline work_stealing_pool &global_scheduler() noexcept
{
	static work_stealing_pool instance{};
	return instance;
}
} // namespace parallel

namespace details
{
inline bool submit_global_detached_task(::fast_io::parallel::task_leaf_fn fn, void *ctx) noexcept
{
	return ::fast_io::operations::schedule_detached_task(::fast_io::parallel::global_scheduler(), fn, ctx);
}

inline void submit_global_parallel_range(
	::std::size_t first, ::std::size_t last, ::std::size_t grain,
	::fast_io::parallel::range_leaf_fn fn, void *ctx) noexcept
{
	auto const custom{load_global_parallel_backend_ref()};
	if (custom.valid()) [[unlikely]]
	{
		parallel_for_range_define(custom, first, last, grain, ::fast_io::parallel::schedule_kind::static_balanced, fn, ctx);
		return;
	}
	parallel_for_range_define(::fast_io::parallel::global_scheduler(), first, last, grain, ::fast_io::parallel::schedule_kind::static_balanced, fn, ctx);
}
} // namespace details

#else

namespace parallel
{
using work_stealing_pool = inline_serial_scheduler;

inline work_stealing_pool &global_scheduler() noexcept
{
	static work_stealing_pool instance{};
	return instance;
}
} // namespace parallel

namespace details
{
inline bool submit_global_detached_task(::fast_io::parallel::task_leaf_fn, void *) noexcept
{
	return false;
}

inline void submit_global_parallel_range(
	::std::size_t first, ::std::size_t last, [[maybe_unused]] ::std::size_t grain,
	::fast_io::parallel::range_leaf_fn fn, void *ctx) noexcept
{
	if (first < last)
	{
		fn(ctx, first, last, 0u);
	}
}
} // namespace details

#endif

} // namespace fast_io
