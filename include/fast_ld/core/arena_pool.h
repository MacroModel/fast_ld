#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string_view>
#include <utility>

#include <fast_io.h>

namespace fast_ld::core
{

/// @brief Lightweight non-owning slice backed by `concurrent_bump_arena` (`0` heap `malloc`/`free` calls, trivially destructible!).
template <typename T>
class arena_span
{
	T *ptr_{};
	::std::uint32_t len_{};

public:
	constexpr arena_span() noexcept = default;
	constexpr arena_span(T *p, ::std::size_t n) noexcept
		: ptr_{p}, len_{static_cast<::std::uint32_t>(n)}
	{
	}

	[[nodiscard]] constexpr T *data() noexcept
	{
		return ptr_;
	}
	[[nodiscard]] constexpr T const *data() const noexcept
	{
		return ptr_;
	}
	[[nodiscard]] constexpr ::std::size_t size() const noexcept
	{
		return len_;
	}
	[[nodiscard]] constexpr bool empty() const noexcept
	{
		return len_ == 0u;
	}
	[[nodiscard]] constexpr T *begin() noexcept
	{
		return ptr_;
	}
	[[nodiscard]] constexpr T *end() noexcept
	{
		return ptr_ + len_;
	}
	[[nodiscard]] constexpr T const *begin() const noexcept
	{
		return ptr_;
	}
	[[nodiscard]] constexpr T const *end() const noexcept
	{
		return ptr_ + len_;
	}
	[[nodiscard]] constexpr T &operator[](::std::size_t i) noexcept
	{
		return ptr_[i];
	}
	[[nodiscard]] constexpr T const &operator[](::std::size_t i) const noexcept
	{
		return ptr_[i];
	}
	constexpr void clear() noexcept
	{
		ptr_ = nullptr;
		len_ = 0u;
	}
};

/// @brief Thread-safe slab bump arena backed directly by `fast_io::native_global_allocator`.
///        Workers claim `256 KiB` thread-local TLAB slices from `4 MiB` master slabs, giving
///        zero-atomic, zero-lock `O(1)` (`3`-instruction) allocation for sections, symbols, and relocations!
class concurrent_bump_arena
{
	struct slab_node
	{
		slab_node *next{};
		::std::size_t capacity{};
		::std::size_t alloc_bytes{};
		::std::atomic<::std::size_t> offset{};
	};

	struct tlab_state
	{
		::std::uint64_t owner_id{};
		::std::byte *cur{};
		::std::byte *end{};
	};

	using byte_alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, ::std::byte>;

	static inline ::std::atomic<::std::uint64_t> next_arena_uid_{1u};
	static inline constexpr ::std::size_t cacheline_align{::fast_io::hardware_destructive_interference_align};
	static inline constexpr ::std::size_t slab_hdr_bytes{(sizeof(slab_node) + cacheline_align - 1u) & ~(cacheline_align - 1u)};
	static inline constexpr ::std::size_t initial_slab_bytes{64u * 1024u};
	static inline constexpr ::std::size_t max_slab_bytes{4u * 1024u * 1024u};
	static inline constexpr ::std::size_t tlab_max_chunk_bytes{256u * 1024u};
	static inline constexpr ::std::size_t tlab_max_alloc{64u * 1024u};

	::std::atomic<slab_node *> head_{nullptr};
	::std::atomic<::std::size_t> next_slab_hint_{initial_slab_bytes};
	::std::uint64_t arena_uid_{next_arena_uid_.fetch_add(1u, ::std::memory_order_relaxed)};
	::std::mutex slab_alloc_mtx_{};

	[[nodiscard]] static tlab_state &thread_tlab() noexcept
	{
		thread_local tlab_state tl{};
		return tl;
	}

	[[nodiscard]] slab_node *alloc_new_slab(::std::size_t min_payload) noexcept
	{
		constexpr ::std::size_t hdr_sz{slab_hdr_bytes};
		::std::size_t hint{next_slab_hint_.load(::std::memory_order_relaxed)};
		if (hint < max_slab_bytes)
		{
			::std::size_t const grown{(hint * 4u <= max_slab_bytes) ? (hint * 4u) : max_slab_bytes};
			(void)next_slab_hint_.compare_exchange_weak(hint, grown, ::std::memory_order_relaxed, ::std::memory_order_relaxed);
		}
		::std::size_t const target_payload{(hint > hdr_sz) ? (hint - hdr_sz) : initial_slab_bytes};
		::std::size_t const cap{min_payload > target_payload ? min_payload : target_payload};
		::std::size_t const total_alloc{hdr_sz + cap};
		::std::byte *raw{byte_alloc::allocate(total_alloc)};
		if (raw == nullptr) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		auto *node{::new (static_cast<void *>(raw)) slab_node{}};
		node->capacity = cap;
		node->alloc_bytes = total_alloc;
		node->offset.store(0u, ::std::memory_order_relaxed);

		slab_node *old_head{head_.load(::std::memory_order_relaxed)};
		node->next = old_head;
		while (!head_.compare_exchange_weak(old_head, node, ::std::memory_order_release, ::std::memory_order_relaxed))
		{
			node->next = old_head;
		}
		return node;
	}

	[[nodiscard]] ::std::byte *allocate_from_shared_slab(::std::size_t n, ::std::size_t align) noexcept
	{
		constexpr ::std::size_t hdr_sz{slab_hdr_bytes};
		auto try_claim = [&](slab_node *cur) noexcept -> ::std::byte * {
			if (cur == nullptr)
			{
				return nullptr;
			}
			::std::size_t off{cur->offset.load(::std::memory_order_relaxed)};
			for (;;)
			{
				::std::size_t const aligned{(off + align - 1u) & ~(align - 1u)};
				if (aligned + n > cur->capacity)
				{
					return nullptr;
				}
				if (cur->offset.compare_exchange_weak(
						off, aligned + n, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
				{
					return reinterpret_cast<::std::byte *>(cur) + hdr_sz + aligned;
				}
			}
		};
		for (;;)
		{
			if (::std::byte *p{try_claim(head_.load(::std::memory_order_acquire))}; p != nullptr) [[likely]]
			{
				return p;
			}
			// Serialize slab creation with double-checked locking so 28 threads never race to mmap 28 duplicate slabs!
			::std::lock_guard<::std::mutex> lk{slab_alloc_mtx_};
			if (::std::byte *p{try_claim(head_.load(::std::memory_order_acquire))}; p != nullptr)
			{
				return p;
			}
			(void)alloc_new_slab(n + align);
		}
	}

public:
	concurrent_bump_arena() noexcept = default;
	concurrent_bump_arena(concurrent_bump_arena const &) = delete;
	concurrent_bump_arena &operator=(concurrent_bump_arena const &) = delete;

	~concurrent_bump_arena() noexcept
	{
		reset();
	}

	void reset() noexcept
	{
		arena_uid_ = next_arena_uid_.fetch_add(1u, ::std::memory_order_relaxed);
		next_slab_hint_.store(initial_slab_bytes, ::std::memory_order_relaxed);
		slab_node *cur{head_.exchange(nullptr, ::std::memory_order_acquire)};
		while (cur != nullptr)
		{
			slab_node *nxt{cur->next};
			::std::size_t const total{cur->alloc_bytes};
			cur->~slab_node();
			byte_alloc::deallocate_n(reinterpret_cast<::std::byte *>(cur), total);
			cur = nxt;
		}
	}

	[[nodiscard]] ::std::byte *allocate_bytes(::std::size_t n, ::std::size_t align = 8u) noexcept
	{
		if (n == 0u)
		{
			n = 1u;
		}
		if (align < 1u)
		{
			align = 1u;
		}
		if (n <= tlab_max_alloc && align <= cacheline_align) [[likely]]
		{
			tlab_state &tl{thread_tlab()};
			if (tl.owner_id == arena_uid_) [[likely]]
			{
				auto const addr{reinterpret_cast<::std::uintptr_t>(tl.cur)};
				::std::uintptr_t const aligned{(addr + align - 1u) & ~(static_cast<::std::uintptr_t>(align) - 1u)};
				::std::byte *res{reinterpret_cast<::std::byte *>(aligned)};
				if (res + n <= tl.end) [[likely]]
				{
					tl.cur = res + n;
					return res;
				}
			}
			::std::size_t const hint{next_slab_hint_.load(::std::memory_order_relaxed)};
			::std::size_t tlab_sz{(hint <= initial_slab_bytes) ? 32768u : tlab_max_chunk_bytes};
			if (tlab_sz < n + cacheline_align)
			{
				tlab_sz = tlab_max_chunk_bytes;
			}
			::std::byte *chunk{allocate_from_shared_slab(tlab_sz, cacheline_align)};
			tl.owner_id = arena_uid_;
			tl.cur = chunk + n;
			tl.end = chunk + tlab_sz;
			return chunk;
		}
		return allocate_from_shared_slab(n, align);
	}

	template <typename T>
	[[nodiscard]] arena_span<T> allocate_span(::std::size_t count) noexcept
	{
		static_assert(::std::is_trivially_destructible_v<T>, "arena_span requires trivially destructible T");
		if (count == 0u)
		{
			return {};
		}
		auto *raw{allocate_bytes(count * sizeof(T), alignof(T))};
		auto *arr{reinterpret_cast<T *>(raw)};
		for (::std::size_t i{}; i != count; ++i)
		{
			::new (static_cast<void *>(arr + i)) T{};
		}
		return {arr, count};
	}

	template <typename T>
	[[nodiscard]] T *allocate_uninit_array(::std::size_t count) noexcept
	{
		static_assert(::std::is_trivially_destructible_v<T>, "allocate_uninit_array requires trivially destructible T");
		if (count == 0u)
		{
			return nullptr;
		}
		return reinterpret_cast<T *>(allocate_bytes(count * sizeof(T), alignof(T)));
	}

	[[nodiscard]] ::std::string_view intern_string(::std::string_view sv) noexcept
	{
		if (sv.empty())
		{
			return {"", 0u};
		}
		auto *dst{reinterpret_cast<char *>(allocate_bytes(sv.size() + 1u, 1u))};
		__builtin_memcpy(dst, sv.data(), sv.size());
		dst[sv.size()] = '\0';
		return {dst, sv.size()};
	}

	template <typename StrLike>
		requires(!::std::is_convertible_v<StrLike const &, ::std::string_view> &&
				 requires(StrLike const &s) {
					 { s.data() } -> ::std::convertible_to<char const *>;
					 { s.size() } -> ::std::convertible_to<::std::size_t>;
				 })
	[[nodiscard]] ::std::string_view intern_string(StrLike const &s) noexcept
	{
		return intern_string(::std::string_view{s.data(), s.size()});
	}
};

/// @brief Unified parallel scheduler wrapper reusing a persistent `fast_io::parallel::work_stealing_pool`
///        so file-open + link phases (and repeated in-process API calls) never pay OS `clone`/`pthread_join` storms!
class linker_thread_pool
{
	::fast_io::parallel::work_stealing_pool *pool_{};
	::std::size_t requested_threads_{};
	::std::size_t num_threads_{1u};

	[[nodiscard]] static ::std::size_t choose_default_threads(::std::size_t requested) noexcept
	{
		if (requested != 0u)
		{
			return requested;
		}
		::std::size_t const hw{::fast_io::details::scheduler_os::cached_hardware_topology().logical_cpus};
		return hw == 0u ? 1u : (hw > 16u ? 16u : hw);
	}

	[[nodiscard]] static ::fast_io::parallel::work_stealing_pool *acquire_cached_pool(::std::size_t target_threads)
	{
		struct pool_slot
		{
			::std::size_t threads{};
			::std::unique_ptr<::fast_io::parallel::work_stealing_pool> inst{};
		};
		struct pool_holder
		{
			::std::mutex mtx{};
			pool_slot slots[3]{};
			::std::size_t next_evict{};
		};
		static pool_holder holder{};
		::std::lock_guard<::std::mutex> lk{holder.mtx};
		for (auto &sl : holder.slots)
		{
			if (sl.inst && sl.threads == target_threads)
			{
				return sl.inst.get();
			}
		}
		for (auto &sl : holder.slots)
		{
			if (!sl.inst)
			{
				sl.inst = ::std::make_unique<::fast_io::parallel::work_stealing_pool>(target_threads);
				sl.threads = target_threads;
				return sl.inst.get();
			}
		}
		pool_slot &ev{holder.slots[holder.next_evict]};
		holder.next_evict = (holder.next_evict + 1u) % 3u;
		ev.inst.reset();
		ev.inst = ::std::make_unique<::fast_io::parallel::work_stealing_pool>(target_threads);
		ev.threads = target_threads;
		return ev.inst.get();
	}

	[[nodiscard]] ::fast_io::parallel::work_stealing_pool *ensure_pool()
	{
		if (pool_ == nullptr && num_threads_ > 1u)
		{
			pool_ = acquire_cached_pool(num_threads_);
		}
		return pool_;
	}

public:
	/// @brief Selects optimal worker count automatically when `--thread-count` was not explicitly forced:
	///        - Micro-links (`<= 8` objects & `<= 512 KiB` object bytes, no LTO): `1` thread (ZERO `clone3`/`pthread_create` overhead!).
	///        - Small links (`<= 24` objects & `<= 2 MiB` object bytes, no LTO): `4` threads.
	///        - Medium/Large/80-GiB links or LTO: full hardware worker count (`16`..`32` threads).
	[[nodiscard]] static ::std::size_t choose_adaptive_threads(
		::std::size_t requested_threads,
		::std::size_t num_object_items,
		::std::size_t total_object_bytes,
		bool has_lto = false) noexcept
	{
		if (requested_threads != 0u)
		{
			return requested_threads;
		}
		if (num_object_items >= 64u || total_object_bytes >= (8ULL * 1024ULL * 1024ULL))
		{
			::std::size_t const hw{::fast_io::details::scheduler_os::cached_hardware_topology().logical_cpus};
			return hw == 0u ? 16u : (hw > 32u ? 32u : hw);
		}
		::std::size_t const max_t{choose_default_threads(0u)};
		if (!has_lto)
		{
			if (num_object_items <= 8u && total_object_bytes <= (512u * 1024u))
			{
				return 1u;
			}
			if (num_object_items <= 24u && total_object_bytes <= (2u * 1024u * 1024u))
			{
				return max_t < 4u ? max_t : 4u;
			}
		}
		return max_t;
	}

	explicit linker_thread_pool(::std::size_t requested_threads = 0u) noexcept
		: requested_threads_{requested_threads},
		  num_threads_{choose_default_threads(requested_threads)}
	{
	}

	void set_work_estimate(::std::size_t num_object_items, ::std::size_t total_object_bytes, bool has_lto = false) noexcept
	{
		::std::size_t const target{choose_adaptive_threads(requested_threads_, num_object_items, total_object_bytes, has_lto)};
		if (target != num_threads_)
		{
			num_threads_ = target;
			pool_ = nullptr;
		}
	}

	[[nodiscard]] ::fast_io::parallel::work_stealing_pool &native_pool()
	{
		if (pool_ == nullptr)
		{
			pool_ = acquire_cached_pool(num_threads_ == 0u ? 1u : num_threads_);
		}
		return *pool_;
	}

	[[nodiscard]] ::std::size_t thread_count() const noexcept
	{
		return num_threads_;
	}

	template <typename Fn>
	void parallel_for_index(::std::size_t count, Fn &&fn, ::std::size_t min_grain = 1u)
	{
		if (count == 0u)
		{
			return;
		}
		if (num_threads_ <= 1u || count <= min_grain)
		{
			for (::std::size_t i{}; i != count; ++i)
			{
				fn(i, ::std::size_t{0u});
			}
			return;
		}
		auto *p{ensure_pool()};
		::fast_io::operations::parallel_for(
			*p,
			::fast_io::parallel::blocked_range<::std::size_t>{0u, count, min_grain},
			[&](::std::size_t b, ::std::size_t e, ::std::size_t worker_idx) {
				for (::std::size_t i{b}; i != e; ++i)
				{
					fn(i, worker_idx);
				}
			});
	}

	template <typename Fn>
	void parallel_for_chunks(::std::size_t count, Fn &&fn, ::std::size_t min_grain = 64u)
	{
		if (count == 0u)
		{
			return;
		}
		if (num_threads_ <= 1u || count <= min_grain)
		{
			fn(::std::size_t{0u}, count, ::std::size_t{0u});
			return;
		}
		auto *p{ensure_pool()};
		::fast_io::operations::parallel_for(
			*p,
			::fast_io::parallel::blocked_range<::std::size_t>{0u, count, min_grain},
			[&](::std::size_t b, ::std::size_t e, ::std::size_t worker_idx) {
				fn(b, e, worker_idx);
			});
	}
};

// Model `::fast_io::parallel::scheduler` directly on `linker_thread_pool` so all `::fast_io::operations::parallel_*`
// algorithms (`parallel_timsort`, `parallel_qsort`, `parallel_prefix_sum`, `region_scatter_gather`) work natively!
[[nodiscard]] inline ::std::size_t scheduler_concurrency_define(linker_thread_pool const &p) noexcept
{
	return p.thread_count();
}

[[nodiscard]] inline ::std::size_t scheduler_worker_index_define(linker_thread_pool const &p) noexcept
{
	if (p.thread_count() <= 1u)
	{
		return 0u;
	}
	return ::fast_io::parallel::scheduler_worker_index_define(const_cast<linker_thread_pool &>(p).native_pool());
}

inline void parallel_for_range_define(
	linker_thread_pool &p,
	::std::size_t first,
	::std::size_t last,
	::std::size_t grain,
	::fast_io::parallel::schedule_kind kind,
	::fast_io::parallel::range_leaf_fn fn,
	void *ctx) noexcept
{
	if (first >= last)
	{
		return;
	}
	if (p.thread_count() <= 1u || (last - first) <= grain)
	{
		fn(ctx, first, last, 0u);
		return;
	}
	::fast_io::parallel::parallel_for_range_define(p.native_pool(), first, last, grain, kind, fn, ctx);
}

static_assert(::fast_io::parallel::scheduler<linker_thread_pool>);

} // namespace fast_ld::core
