#pragma once

/*
 * ============================================================================
 * PLUGGABLE EXTERNAL PARALLEL SCHEDULER BACKENDS (`Concept + CPO + __has_include`)
 * ============================================================================
 *
 * Bridges `fast_io::io` (`print`, `println`, `scan`, `transmit`, `*_at`) and
 * `fast_io::parallel` algorithms seamlessly onto external threading runtimes
 * with ZERO link-time bloat when unused:
 *
 *   1. Native default (`fast_io` work-stealing pool):
 *      - `::fast_io::parallel::fast_io_parallel`
 *      - `::fast_io::parallel::serial_parallel`
 *
 *   2. OpenMP (`#if defined(_OPENMP) && __has_include(<omp.h>)`):
 *      - `::fast_io::parallel::omp_parallel`
 *
 *   3. Intel oneTBB (`#if __has_include(<oneapi/tbb/parallel_for.h>) || __has_include(<tbb/parallel_for.h>)`):
 *      - `::fast_io::parallel::tbb_parallel`
 *
 *   4. Future / User Thread Pools:
 *      Any type `S` modeling `::fast_io::parallel::scheduler` (`scheduler_concurrency_define`,
 *      `scheduler_worker_index_define`, `parallel_for_range_define`) plugs directly into:
 *      - Single-item binding:   `io::print(out, mnp::parallel_on(backend, item))`
 *      - Stream-order switch:   `io::print(out, mnp::parallel_enter(parallel::fast_io_parallel), a, b, mnp::parallel_enter(parallel::tbb_parallel), c, d)`
 *      - Global default switch: `parallel::set_default_backend(backend)` / `mnp::parallel_global_enter(backend)`
 */

#if defined(_OPENMP) && __has_include(<omp.h>)
#include <omp.h>
#define FAST_IO_HAS_OMP_PARALLEL_BACKEND 1
#endif

#if !defined(FAST_IO_DISABLE_TBB_AUTO_DETECT) && !defined(__SINGLE_THREAD__) && !defined(FAST_IO_SINGLE_THREAD)
#if __has_include(<oneapi/tbb/parallel_for.h>) && __has_include(<oneapi/tbb/blocked_range.h>) && \
	__has_include(<oneapi/tbb/task_arena.h>) && __has_include(<oneapi/tbb/partitioner.h>)
#include <oneapi/tbb/blocked_range.h>
#include <oneapi/tbb/parallel_for.h>
#include <oneapi/tbb/partitioner.h>
#include <oneapi/tbb/task_arena.h>
#define FAST_IO_HAS_TBB_PARALLEL_BACKEND 1
#elif __has_include(<tbb/parallel_for.h>) && __has_include(<tbb/blocked_range.h>) && \
	__has_include(<tbb/task_arena.h>) && __has_include(<tbb/partitioner.h>)
#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>
#include <tbb/partitioner.h>
#include <tbb/task_arena.h>
#define FAST_IO_HAS_TBB_PARALLEL_BACKEND 1
#endif
#endif

namespace fast_io
{

namespace parallel
{

/** @brief Stateless global token forwarding directly to `::fast_io::parallel::global_scheduler()`. */
struct fast_io_parallel_backend_t
{
#if defined(FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER) && !(defined(__wasi__) && defined(_REENTRANT))
	using async_range_handle = decltype(global_scheduler().start_async_range(
		::std::size_t{0u}, ::std::size_t{0u}, ::std::size_t{1u}, static_cast<range_leaf_fn>(nullptr), nullptr));

	[[nodiscard]] inline async_range_handle start_async_range(
		::std::size_t first, ::std::size_t last, ::std::size_t grain,
		range_leaf_fn fn, void *ctx) const noexcept
	{
		return global_scheduler().start_async_range(first, last, grain, fn, ctx);
	}

	inline void finish_async_range(async_range_handle h) const noexcept
	{
		global_scheduler().finish_async_range(h);
	}
#endif
};

inline constexpr fast_io_parallel_backend_t fast_io_parallel{};

inline ::fast_io::cache_numa_topology_info cache_numa_topology_define(fast_io_parallel_backend_t const &) noexcept
{
	return cache_numa_topology_define(global_scheduler());
}

inline ::std::size_t scheduler_concurrency_define(fast_io_parallel_backend_t const &) noexcept
{
	return scheduler_concurrency_define(global_scheduler());
}

inline ::std::size_t scheduler_worker_index_define(fast_io_parallel_backend_t const &) noexcept
{
	return scheduler_worker_index_define(global_scheduler());
}

inline ::std::size_t scheduler_worker_l3_cluster_define(fast_io_parallel_backend_t const &, ::std::size_t slot) noexcept
{
	if constexpr (locality_affinity_scheduler<work_stealing_pool>)
	{
		return scheduler_worker_l3_cluster_define(global_scheduler(), slot);
	}
	else
	{
		return 0u;
	}
}

inline ::std::size_t scheduler_worker_numa_node_define(fast_io_parallel_backend_t const &, ::std::size_t slot) noexcept
{
	if constexpr (locality_affinity_scheduler<work_stealing_pool>)
	{
		return scheduler_worker_numa_node_define(global_scheduler(), slot);
	}
	else
	{
		return 0u;
	}
}

inline void parallel_for_range_define(
	fast_io_parallel_backend_t const &, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	schedule_kind kind, range_leaf_fn fn, void *ctx) noexcept
{
	parallel_for_range_define(global_scheduler(), first, last, grain, kind, fn, ctx);
}

inline void parallel_for_affinity_define(
	fast_io_parallel_backend_t const &, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	affinity_partitioner &aff, range_leaf_fn fn, void *ctx) noexcept
{
	parallel_for_affinity_define(global_scheduler(), first, last, grain, aff, fn, ctx);
}

inline bool parallel_submit_define(
	fast_io_parallel_backend_t const &, task_leaf_fn fn, void *ctx,
	task_kind kind) noexcept
{
	return parallel_submit_define(global_scheduler(), fn, ctx, kind);
}

inline void parallel_wait_define(fast_io_parallel_backend_t const &, wait_token &tok) noexcept
{
	parallel_wait_define(global_scheduler(), tok);
}

/** @brief Stateless global single-threaded deterministic backend (`0` atomics, `0` threads). */
inline constexpr inline_serial_scheduler serial_parallel{};

#if defined(FAST_IO_HAS_OMP_PARALLEL_BACKEND)
/**
 * @brief Pluggable OpenMP backend (`#if defined(_OPENMP) && __has_include(<omp.h>)`).
 * @details Uses constrained templates on CPOs so non-ODR-using TUs emit 0 OpenMP wrapper bytes.
 */
struct omp_parallel_backend_t
{
};

inline constexpr omp_parallel_backend_t omp_parallel{};

template <::std::same_as<omp_parallel_backend_t> B>
inline ::std::size_t scheduler_concurrency_define(B const &) noexcept
{
	int const n{::omp_get_max_threads()};
	return n > 1 ? static_cast<::std::size_t>(n) : 1u;
}

template <::std::same_as<omp_parallel_backend_t> B>
inline ::std::size_t scheduler_worker_index_define(B const &) noexcept
{
	int const tid{::omp_get_thread_num()};
	return tid > 0 ? static_cast<::std::size_t>(tid) : 0u;
}

template <::std::same_as<omp_parallel_backend_t> B>
inline ::fast_io::cache_numa_topology_info cache_numa_topology_define(B const &b) noexcept
{
	auto info{::fast_io::details::scheduler_os::cached_hardware_topology()};
	info.logical_cpus = scheduler_concurrency_define(b);
	info.recompute_derived_thresholds();
	return info;
}

template <::std::same_as<omp_parallel_backend_t> B>
inline void parallel_for_range_define(
	B const &, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	schedule_kind kind, range_leaf_fn fn, void *ctx) noexcept
{
	if (first >= last)
	{
		return;
	}
	::std::size_t const g{grain == 0u ? 1u : grain};
	::std::size_t const span{last - first};
	if (span <= g || ::omp_in_parallel() != 0 || ::omp_get_max_threads() <= 1)
	{
		int const tid{::omp_get_thread_num()};
		fn(ctx, first, last, tid > 0 ? static_cast<::std::size_t>(tid) : 0u);
		return;
	}
	::std::size_t const n_chunks{(span + g - 1u) / g};
	if (kind == schedule_kind::static_balanced ||
		kind == schedule_kind::numa_affinity)
	{
#pragma omp parallel
		{
			::std::size_t const wid{::omp_get_thread_num() > 0 ? static_cast<::std::size_t>(::omp_get_thread_num()) : 0u};
#pragma omp for schedule(static) nowait
			for (::std::size_t c = 0u; c < n_chunks; ++c)
			{
				::std::size_t const b{first + c * g};
				::std::size_t const e{(last - b < g) ? last : (b + g)};
				fn(ctx, b, e, wid);
			}
		}
	}
	else if (kind == schedule_kind::guided)
	{
#pragma omp parallel
		{
			::std::size_t const wid{::omp_get_thread_num() > 0 ? static_cast<::std::size_t>(::omp_get_thread_num()) : 0u};
#pragma omp for schedule(guided, 1) nowait
			for (::std::size_t c = 0u; c < n_chunks; ++c)
			{
				::std::size_t const b{first + c * g};
				::std::size_t const e{(last - b < g) ? last : (b + g)};
				fn(ctx, b, e, wid);
			}
		}
	}
	else
	{
#pragma omp parallel
		{
			::std::size_t const wid{::omp_get_thread_num() > 0 ? static_cast<::std::size_t>(::omp_get_thread_num()) : 0u};
#pragma omp for schedule(dynamic, 1) nowait
			for (::std::size_t c = 0u; c < n_chunks; ++c)
			{
				::std::size_t const b{first + c * g};
				::std::size_t const e{(last - b < g) ? last : (b + g)};
				fn(ctx, b, e, wid);
			}
		}
	}
}
#endif

#if defined(FAST_IO_HAS_TBB_PARALLEL_BACKEND)
/**
 * @brief Pluggable Intel oneTBB backend (`#__has_include(<oneapi/tbb/parallel_for.h>)`).
 * @details All CPOs are constrained function templates (`::std::same_as<tbb_parallel_backend_t>`) so
 *          translation units that do not ODR-use `tbb_parallel` emit ZERO TBB code and need ZERO `-ltbb`!
 */
struct tbb_parallel_backend_t
{
};

inline constexpr tbb_parallel_backend_t tbb_parallel{};

template <::std::same_as<tbb_parallel_backend_t> B>
inline ::std::size_t scheduler_concurrency_define(B const &) noexcept
{
	int const c{::tbb::this_task_arena::max_concurrency()};
	return c > 1 ? static_cast<::std::size_t>(c) : 1u;
}

template <::std::same_as<tbb_parallel_backend_t> B>
inline ::std::size_t scheduler_worker_index_define(B const &) noexcept
{
	int const idx{::tbb::this_task_arena::current_thread_index()};
	return idx > 0 ? static_cast<::std::size_t>(idx) : 0u;
}

template <::std::same_as<tbb_parallel_backend_t> B>
inline ::fast_io::cache_numa_topology_info cache_numa_topology_define(B const &b) noexcept
{
	auto info{::fast_io::details::scheduler_os::cached_hardware_topology()};
	info.logical_cpus = scheduler_concurrency_define(b);
	info.recompute_derived_thresholds();
	return info;
}

template <::std::same_as<tbb_parallel_backend_t> B>
inline void parallel_for_range_define(
	B const &, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	schedule_kind kind, range_leaf_fn fn, void *ctx) noexcept
{
	if (first >= last)
	{
		return;
	}
	::std::size_t const g{grain == 0u ? 1u : grain};
	if (last - first <= g)
	{
		int const idx{::tbb::this_task_arena::current_thread_index()};
		fn(ctx, first, last, idx > 0 ? static_cast<::std::size_t>(idx) : 0u);
		return;
	}
	::tbb::blocked_range<::std::size_t> const rng{first, last, g};
	auto const body = [fn, ctx](::tbb::blocked_range<::std::size_t> const &r) {
		int const idx{::tbb::this_task_arena::current_thread_index()};
		fn(ctx, r.begin(), r.end(), idx > 0 ? static_cast<::std::size_t>(idx) : 0u);
	};
	if (kind == schedule_kind::static_balanced)
	{
		::tbb::parallel_for(rng, body, ::tbb::static_partitioner{});
	}
	else
	{
		::tbb::parallel_for(rng, body, ::tbb::auto_partitioner{});
	}
}
#endif

/** @brief Switches the process-wide default parallel backend used by `mnp::parallel(x)`. */
template <backend B>
inline void set_default_backend(B &backend) noexcept
{
	if constexpr (::std::same_as<::std::remove_cvref_t<B>, fast_io_parallel_backend_t>)
	{
		::fast_io::details::clear_global_parallel_backend_ref();
	}
	else
	{
		::fast_io::details::set_global_parallel_backend_ref(make_executor_ref(backend));
	}
}

/** @brief Resets the process-wide default parallel backend back to `fast_io::parallel::fast_io_parallel`. */
inline void reset_default_backend() noexcept
{
	::fast_io::details::clear_global_parallel_backend_ref();
}

/** @brief Returns `true` when an external default backend is currently installed. */
[[nodiscard]] inline bool has_custom_default_backend() noexcept
{
	return ::fast_io::details::load_global_parallel_backend_ref().valid();
}

/** @brief Returns the cached cross-platform OS hardware topology (P/E cores, L1/L2/L3, NUMA, vector ISA). */
[[nodiscard]] inline ::fast_io::cache_numa_topology_info const &native_hardware_topology() noexcept
{
	return ::fast_io::details::scheduler_os::cached_hardware_topology();
}

/** @brief Returns the active global default `parallel::executor_ref` (`fast_io` pool when unset). */
[[nodiscard]] inline executor_ref default_backend_ref() noexcept
{
	auto const custom{::fast_io::details::load_global_parallel_backend_ref()};
	if (custom.valid()) [[unlikely]]
	{
		return custom;
	}
	return make_executor_ref(global_scheduler());
}

/** @brief RAII scope guard temporarily switching the global default parallel backend and restoring on exit. */
class scoped_default_backend
{
	executor_ref prev{};

public:
	template <backend B>
	inline explicit scoped_default_backend(B &backend) noexcept
		: prev(::fast_io::details::load_global_parallel_backend_ref())
	{
		set_default_backend(backend);
	}

	scoped_default_backend(scoped_default_backend const &) = delete;
	scoped_default_backend &operator=(scoped_default_backend const &) = delete;

	inline ~scoped_default_backend() noexcept
	{
		if (prev.valid())
		{
			::fast_io::details::set_global_parallel_backend_ref(prev);
		}
		else
		{
			::fast_io::details::clear_global_parallel_backend_ref();
		}
	}
};

} // namespace parallel

namespace details
{
template <>
inline constexpr bool is_native_default_parallel_backend_v<::fast_io::parallel::fast_io_parallel_backend_t> = true;
} // namespace details

} // namespace fast_io
