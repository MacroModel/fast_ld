#pragma once

#if __has_include(<atomic>)
#include <atomic>
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#include <exception>
#endif

/*
 * ============================================================================
 * MULTI-ISA CPU/CACHE/NUMA TOPOLOGY, SINGLE-THREAD FALLBACK, WORK-STEALING,
 * ELASTIC BLOCKING-I/O POOL, & COROUTINE TASK SCHEDULING CONCEPT HIERARCHY
 * ============================================================================
 *
 * Formal Foundations (Theorems 15 – 21):
 * --------------------------------------
 * 1. Theorem 15 (Dekker Spin-Futex Liveness & Zero-Syscall Hot Path):
 *    Under sequentially consistent Dekker handshaking between `wake_epoch`
 *    and `parked_workers`, zero `futex_wake` syscalls execute while workers
 *    spin, and no wakeup can ever be lost across sleep transitions.
 *
 * 2. Theorem 16 & 17 (Two-Pass Prefix-Sum & Ordered NUMA Slab Stream Commit):
 *    Variable-length parallel formatters/transcoders map shard `k` bijectively
 *    onto `[O_k, O_k + L_k)` where `O_k = sum_{j < k} L_j`, guaranteeing output
 *    byte-for-byte identical to single-threaded execution.
 *
 * 3. Theorem 18 (Single-Thread Fallback Zero-Overhead Exactness):
 *    Whenever `scheduler_is_single_threaded(S)` holds (`P <= 1`, `N <= G`,
 *    `if consteval`, `__SINGLE_THREAD__`, `wasm32`, or `inline_serial_scheduler`),
 *    parallel/coroutine pipelines bypass Pass-1 length scans, slab allocations,
 *    and coroutine suspensions, executing in 1 pass directly into the target.
 *
 * 4. Theorem 19 (3-Tier Hierarchical CCX/L3 -> NUMA -> Cross-Socket Stealing):
 *    Given interconnect costs `c_local < c_ccx < c_numa < c_remote`, probing
 *    victims strictly in tier order `(Local Deque -> Same L3 Cluster -> Same
 *    NUMA Node -> Remote NUMA Node)` strictly bounds expected coherence traffic
 *    below flat uniform/ring stealing on multi-CCD/multi-socket servers.
 *
 * 5. Theorem 20 (ISA Destructive-Interference & SMT Cache-Budget Non-Eviction):
 *    Aligning per-worker atomics to `L_ISA = max(cacheline, prefetch_pair)`
 *    (`256B` on IBM `s390x`, `128B` on Apple Silicon / POWER10 / x86 spatial
 *    prefetcher, `64B` on compact RV64/ARM) prevents false sharing on every ISA;
 *    bounding worker slab size to `clamp(L2 / (2 * W_SMT), 32 KiB, 512 KiB)`
 *    prevents sibling SMT-2/4/8 threads from self-evicting shared L2 cache.
 *
 * 6. Theorem 21 (Unified Async Thread-Pool & Elastic Blocking Compensation):
 *    Routing all opaque async operations (`workers`, `windows_wait`,
 *    `close_async_unmap`, coroutine transcoders) onto the shared work-stealing
 *    pool with elastic blocking-I/O compensation eliminates per-request OS
 *    thread creation (`O(N * c_clone)` -> `0` hot-path thread spawns) while
 *    guaranteeing deadlock freedom when `K` blocking readers wait on a writer.
 */

namespace fast_io
{

/**
 * @brief Target Instruction Set Architecture (ISA) classification covering ALL Linux kernel `arch/` ports
 *        plus WebAssembly and embedded/retro targets.
 */
enum class cpu_isa_kind : unsigned char
{
	unknown = 0,
	x86_64 = 1,
	x86_32 = 2,
	aarch64 = 3,
	arm32 = 4,
	riscv64 = 5,
	riscv32 = 6,
	ppc64 = 7,
	ppc32 = 8,
	s390x = 9,
	loongarch64 = 10,
	mips64 = 11,
	mips32 = 12,
	sparc64 = 13,
	sparc32 = 14,
	alpha = 15,
	parisc = 16,
	m68k = 17,
	sh = 18,
	arc = 19,
	csky = 20,
	hexagon = 21,
	microblaze = 22,
	nios2 = 23,
	openrisc = 24,
	xtensa = 25,
	wasm32 = 26,
	wasm64 = 27
};

/** @brief Hardware memory-consistency model governing atomic RMW, fence, and NT-store barriers across all ISAs. */
enum class isa_memory_model_kind : unsigned char
{
	/** @brief Strictly single-threaded sequential execution (`__SINGLE_THREAD__`, `wasm32` without atomics, 16-bit). */
	single_thread_seq = 0,
	/** @brief Total Store Ordering (`x86_64`, `x86_32`, `IBM s390x`, `SPARC` TSO): acquire/release free on normal loads/stores. */
	tso_strong = 1,
	/** @brief Weakly-ordered ARMv8/v9 (`AArch64` LDAPR/STLR + LSE `ldadd`, requires `dmb ishst` after `STNP` non-temporal stores!). */
	rcpc_lse_weak = 2,
	/** @brief Weakly-ordered RISC-V RVWMO / PowerISA / LoongArch / MIPS / ARMv7 / ARC / C-SKY / Hexagon / Xtensa. */
	rvwmo_weak = 3,
	/** @brief DEC Alpha split-cache weakest memory model (even data-dependent loads require explicit `mb`!). */
	alpha_weakest = 4
};

/** @brief Compile-time destructive interference alignment covering 64B, 128B (Apple M / POWER / x86 pair / LoongArch / SPARC64), and 256B (`s390x`). */
inline constexpr ::std::size_t hardware_destructive_interference_align{
#if defined(__s390x__) || defined(__s390__) || defined(__zarch__) || defined(__SYSC_ZARCH__)
	256u
#elif defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64) || \
	defined(__powerpc64__) || defined(__ppc64__) || defined(_ARCH_PPC64) ||                  \
	defined(__loongarch64) || defined(__sparcv9) || (defined(__sparc__) && defined(__arch64__))
	128u
#else
	64u
#endif
};

[[nodiscard]] inline constexpr cpu_isa_kind detect_compile_time_isa() noexcept
{
#if defined(__x86_64__) || defined(_M_X64)
	return cpu_isa_kind::x86_64;
#elif defined(__i386__) || defined(_M_IX86)
	return cpu_isa_kind::x86_32;
#elif defined(__aarch64__) || defined(_M_ARM64)
	return cpu_isa_kind::aarch64;
#elif defined(__arm__) || defined(_M_ARM)
	return cpu_isa_kind::arm32;
#elif defined(__riscv) && (__riscv_xlen == 64)
	return cpu_isa_kind::riscv64;
#elif defined(__riscv)
	return cpu_isa_kind::riscv32;
#elif defined(__powerpc64__) || defined(__ppc64__) || defined(_ARCH_PPC64)
	return cpu_isa_kind::ppc64;
#elif defined(__powerpc__) || defined(__ppc__) || defined(_ARCH_PPC)
	return cpu_isa_kind::ppc32;
#elif defined(__s390x__) || defined(__s390__) || defined(__zarch__)
	return cpu_isa_kind::s390x;
#elif defined(__loongarch64) || defined(__loongarch__)
	return cpu_isa_kind::loongarch64;
#elif defined(__mips64) || (defined(__mips__) && defined(_ABI64))
	return cpu_isa_kind::mips64;
#elif defined(__mips__) || defined(__mips)
	return cpu_isa_kind::mips32;
#elif defined(__sparcv9) || (defined(__sparc__) && defined(__arch64__))
	return cpu_isa_kind::sparc64;
#elif defined(__sparc__)
	return cpu_isa_kind::sparc32;
#elif defined(__alpha__) || defined(_M_ALPHA)
	return cpu_isa_kind::alpha;
#elif defined(__hppa__) || defined(__HPPA__)
	return cpu_isa_kind::parisc;
#elif defined(__m68k__) || defined(__MC68K__)
	return cpu_isa_kind::m68k;
#elif defined(__sh__)
	return cpu_isa_kind::sh;
#elif defined(__arc__)
	return cpu_isa_kind::arc;
#elif defined(__csky__)
	return cpu_isa_kind::csky;
#elif defined(__hexagon__)
	return cpu_isa_kind::hexagon;
#elif defined(__MICROBLAZE__) || defined(__microblaze__)
	return cpu_isa_kind::microblaze;
#elif defined(__NIOS2__) || defined(__nios2__)
	return cpu_isa_kind::nios2;
#elif defined(__OR1K__) || defined(__or1k__)
	return cpu_isa_kind::openrisc;
#elif defined(__XTENSA__) || defined(__xtensa__)
	return cpu_isa_kind::xtensa;
#elif defined(__wasm64__)
	return cpu_isa_kind::wasm64;
#elif defined(__wasm__)
	return cpu_isa_kind::wasm32;
#else
	return cpu_isa_kind::unknown;
#endif
}

[[nodiscard]] inline constexpr isa_memory_model_kind detect_compile_time_memory_model() noexcept
{
#if defined(__SINGLE_THREAD__) || defined(FAST_IO_SINGLE_THREAD) || defined(__pdp11__) || defined(__AVR__) || defined(__MSDOS__)
	return isa_memory_model_kind::single_thread_seq;
#elif defined(__alpha__) || defined(_M_ALPHA)
	return isa_memory_model_kind::alpha_weakest;
#elif defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86) || \
	defined(__s390x__) || defined(__s390__) || defined(__zarch__) || defined(__sparc__) || defined(__m68k__)
	return isa_memory_model_kind::tso_strong;
#elif defined(__aarch64__) || defined(_M_ARM64)
	return isa_memory_model_kind::rcpc_lse_weak;
#elif defined(__wasm__) && !defined(_REENTRANT) && !defined(__EMSCRIPTEN_PTHREADS__)
	return isa_memory_model_kind::single_thread_seq;
#else
	return isa_memory_model_kind::rvwmo_weak;
#endif
}

/** @brief Hardware ISA, cacheline/page/SMT hierarchy, L3 CCX cluster, and NUMA topology descriptor. */
struct cache_numa_topology_info
{
	cpu_isa_kind isa{detect_compile_time_isa()};
	isa_memory_model_kind memory_model{detect_compile_time_memory_model()};
	::std::size_t logical_cpus{1u};
	::std::size_t physical_cores{1u};
	::std::size_t smt_degree{1u};
	::std::size_t l3_clusters{1u};
	::std::size_t numa_nodes{1u};
	::std::size_t os_page_bytes{
#if defined(__APPLE__) && (defined(__aarch64__) || defined(_M_ARM64))
		16384u
#else
		4096u
#endif
	};
	::std::size_t cacheline_bytes{
#if defined(__s390x__) || defined(__zarch__)
		256u
#elif (defined(__APPLE__) && (defined(__aarch64__) || defined(_M_ARM64))) || \
	defined(__powerpc64__) || defined(__ppc64__) || defined(_ARCH_PPC64)
		128u
#else
		64u
#endif
	};
	::std::size_t destructive_interference_bytes{hardware_destructive_interference_align};
	::std::size_t aarch64_dczva_bytes{0u};
	::std::size_t l1d_bytes{49152u};
	::std::size_t l2_bytes{2u * 1024u * 1024u};
	::std::size_t l3_bytes{32u * 1024u * 1024u};
	::std::size_t hugepage_bytes{2u * 1024u * 1024u};
	::std::size_t non_temporal_threshold_bytes{16u * 1024u * 1024u};
	::std::size_t optimal_slab_bytes{262144u};
	::std::uint_least32_t adaptive_spin_iterations{4096u};
	::std::size_t p_core_threads{0u};
	::std::size_t e_core_threads{0u};
	::std::uint_least64_t p_core_mask[2]{};
	bool has_asymmetric_cores{false};
	bool has_avx2{
#if defined(__AVX2__)
		true
#else
		false
#endif
	};
	bool has_avx512{
#if defined(__AVX512F__)
		true
#else
		false
#endif
	};
	bool has_neon{
#if defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
		true
#else
		false
#endif
	};
	bool has_sve{
#if defined(__ARM_FEATURE_SVE)
		true
#else
		false
#endif
	};
	bool has_sve2{
#if defined(__ARM_FEATURE_SVE2)
		true
#else
		false
#endif
	};
	bool has_sme{
#if defined(__ARM_FEATURE_SME)
		true
#else
		false
#endif
	};
	bool has_sme2{
#if defined(__ARM_FEATURE_SME2)
		true
#else
		false
#endif
	};

	/** @brief Recomputes cache-budget, non-temporal threshold, and ISA-calibrated spin counts from raw topology fields. */
	inline constexpr void recompute_derived_thresholds() noexcept
	{
		if (logical_cpus == 0u)
		{
			logical_cpus = 1u;
		}
		if (smt_degree == 0u)
		{
			smt_degree = 1u;
		}
		if (physical_cores <= 1u && logical_cpus > 1u)
		{
			if (has_asymmetric_cores && p_core_threads != 0u && e_core_threads != 0u)
			{
				::std::size_t const p_phys{(p_core_threads + smt_degree - 1u) / smt_degree};
				physical_cores = p_phys + e_core_threads;
			}
			else
			{
				physical_cores = (logical_cpus + smt_degree - 1u) / smt_degree;
			}
		}
		if (physical_cores == 0u)
		{
			physical_cores = 1u;
		}
		if (numa_nodes == 0u)
		{
			numa_nodes = 1u;
		}
		if (l3_clusters < numa_nodes)
		{
			l3_clusters = numa_nodes;
		}
		if (destructive_interference_bytes < cacheline_bytes)
		{
			destructive_interference_bytes = cacheline_bytes;
		}
		// Theorem 14: Non-temporal store bypass wins once write span exceeds half of last-level cache per socket.
		::std::size_t const effective_llc{l3_bytes != 0u ? l3_bytes : (l2_bytes * 4u)};
		non_temporal_threshold_bytes = effective_llc >= (4u * 1024u * 1024u)
										   ? (effective_llc / 2u)
										   : (2u * 1024u * 1024u);

		// Theorem 20: Bound per-worker slab to `L2 / (2 * smt_degree)` clamped to `[32 KiB, 512 KiB]`
		// so SMT-2/4/8 sibling threads never evict each other's L2 working set!
		::std::size_t const l2_budget{(l2_bytes != 0u ? l2_bytes : 524288u) / (2u * smt_degree)};
		::std::size_t slab_pow2{32768u};
		while (slab_pow2 < 524288u && (slab_pow2 * 2u) <= l2_budget)
		{
			slab_pow2 *= 2u;
		}
		optimal_slab_bytes = slab_pow2;

		// Single-core or single-thread environment MUST NEVER spin (prevents starving producer on 1 vCPU!).
		if (logical_cpus <= 1u || memory_model == isa_memory_model_kind::single_thread_seq)
		{
			adaptive_spin_iterations = 0u;
		}
		else
		{
			// Calibrate ~60-90 us spin window per ISA pause latency, scaled inversely by SMT contention degree:
			::std::uint_least32_t base_spins{4096u};
			switch (isa)
			{
			case cpu_isa_kind::x86_64:
			case cpu_isa_kind::x86_32:
				base_spins = 32768u; // Two-stage user-space spin (~150-220 us) eliminates inter-pass futex storms
				break;
			case cpu_isa_kind::aarch64:
			case cpu_isa_kind::arm32:
				base_spins = 12288u; // paired `isb + yield` pipeline throttle without bus chatter
				break;
			case cpu_isa_kind::ppc64:
			case cpu_isa_kind::ppc32:
			case cpu_isa_kind::s390x:
			case cpu_isa_kind::sparc64:
			case cpu_isa_kind::sparc32:
				base_spins = 8192u; // SMT-4/8 `or 27,27,27` / `rd %ccr` priority yield
				break;
			case cpu_isa_kind::riscv64:
			case cpu_isa_kind::riscv32:
			case cpu_isa_kind::loongarch64:
			case cpu_isa_kind::mips64:
			case cpu_isa_kind::mips32:
				base_spins = 12288u; // `Zihintpause` / `dbar` / `pause`
				break;
			default:
				base_spins = 8192u;
				break;
			}
			::std::uint_least32_t const scaled{
				static_cast<::std::uint_least32_t>(base_spins / static_cast<::std::uint_least32_t>(smt_degree))};
			adaptive_spin_iterations = scaled < 256u ? 256u : scaled;
		}
	}
};

/** @brief Canonical multi-ISA hardware profiles for cross-architecture simulation, testing, and tuning. */
namespace isa_topology_presets
{

[[nodiscard]] inline constexpr cache_numa_topology_info x86_64_hybrid_raptor_lake() noexcept
{
	cache_numa_topology_info t{};
	t.isa = cpu_isa_kind::x86_64;
	t.memory_model = isa_memory_model_kind::tso_strong;
	t.logical_cpus = 32u;
	t.physical_cores = 24u;
	t.smt_degree = 2u;
	t.l3_clusters = 1u;
	t.numa_nodes = 1u;
	t.os_page_bytes = 4096u;
	t.cacheline_bytes = 64u;
	t.destructive_interference_bytes = 128u;
	t.l1d_bytes = 49152u;
	t.l2_bytes = 2u * 1024u * 1024u;
	t.l3_bytes = 36u * 1024u * 1024u;
	t.has_asymmetric_cores = true;
	t.recompute_derived_thresholds();
	return t;
}

[[nodiscard]] inline constexpr cache_numa_topology_info x86_64_epyc_multi_ccd_numa() noexcept
{
	cache_numa_topology_info t{};
	t.isa = cpu_isa_kind::x86_64;
	t.memory_model = isa_memory_model_kind::tso_strong;
	t.logical_cpus = 128u;
	t.physical_cores = 64u;
	t.smt_degree = 2u;
	t.l3_clusters = 8u; // 8 CCDs x 32 MiB L3 across 4 NUMA nodes
	t.numa_nodes = 4u;
	t.os_page_bytes = 4096u;
	t.cacheline_bytes = 64u;
	t.destructive_interference_bytes = 128u;
	t.l1d_bytes = 32768u;
	t.l2_bytes = 1024u * 1024u;
	t.l3_bytes = 32u * 1024u * 1024u;
	t.recompute_derived_thresholds();
	return t;
}

[[nodiscard]] inline constexpr cache_numa_topology_info aarch64_apple_m4_128b_16k() noexcept
{
	cache_numa_topology_info t{};
	t.isa = cpu_isa_kind::aarch64;
	t.memory_model = isa_memory_model_kind::rcpc_lse_weak;
	t.logical_cpus = 16u;
	t.physical_cores = 16u; // 12P + 4E, no SMT
	t.smt_degree = 1u;
	t.l3_clusters = 2u; // P-cluster + E-cluster
	t.numa_nodes = 1u;
	t.os_page_bytes = 16384u; // 16 KiB pages
	t.cacheline_bytes = 128u; // 128B coherence line!
	t.destructive_interference_bytes = 128u;
	t.aarch64_dczva_bytes = 128u;
	t.l1d_bytes = 131072u;
	t.l2_bytes = 16u * 1024u * 1024u;
	t.l3_bytes = 32u * 1024u * 1024u; // SLC
	t.has_asymmetric_cores = true;
	t.recompute_derived_thresholds();
	return t;
}

[[nodiscard]] inline constexpr cache_numa_topology_info aarch64_neoverse_graviton_64k() noexcept
{
	cache_numa_topology_info t{};
	t.isa = cpu_isa_kind::aarch64;
	t.memory_model = isa_memory_model_kind::rcpc_lse_weak;
	t.logical_cpus = 96u;
	t.physical_cores = 96u;
	t.smt_degree = 1u;
	t.l3_clusters = 4u;
	t.numa_nodes = 2u;
	t.os_page_bytes = 65536u; // 64 KiB enterprise ARM64 pages
	t.cacheline_bytes = 64u;
	t.destructive_interference_bytes = 128u;
	t.aarch64_dczva_bytes = 64u;
	t.l1d_bytes = 65536u;
	t.l2_bytes = 2u * 1024u * 1024u;
	t.l3_bytes = 64u * 1024u * 1024u;
	t.hugepage_bytes = 2u * 1024u * 1024u;
	t.recompute_derived_thresholds();
	return t;
}

[[nodiscard]] inline constexpr cache_numa_topology_info riscv64_rvwmo_cluster() noexcept
{
	cache_numa_topology_info t{};
	t.isa = cpu_isa_kind::riscv64;
	t.memory_model = isa_memory_model_kind::rvwmo_weak;
	t.logical_cpus = 64u;
	t.physical_cores = 64u;
	t.smt_degree = 1u;
	t.l3_clusters = 8u; // 8 x 8-core clusters
	t.numa_nodes = 2u;
	t.os_page_bytes = 4096u;
	t.cacheline_bytes = 64u;
	t.destructive_interference_bytes = 64u;
	t.l1d_bytes = 32768u;
	t.l2_bytes = 524288u; // 512 KiB L2 per core/cluster -> clamps slab to 256 KiB!
	t.l3_bytes = 16u * 1024u * 1024u;
	t.recompute_derived_thresholds();
	return t;
}

[[nodiscard]] inline constexpr cache_numa_topology_info ppc64_power10_smt8() noexcept
{
	cache_numa_topology_info t{};
	t.isa = cpu_isa_kind::ppc64;
	t.memory_model = isa_memory_model_kind::rvwmo_weak;
	t.logical_cpus = 128u;
	t.physical_cores = 16u;
	t.smt_degree = 8u; // SMT-8 sharing 2 MiB L2 -> slab shrinks to 128 KiB to avoid L2 thrashing!
	t.l3_clusters = 4u;
	t.numa_nodes = 2u;
	t.os_page_bytes = 65536u;
	t.cacheline_bytes = 128u;
	t.destructive_interference_bytes = 128u;
	t.l1d_bytes = 49152u;
	t.l2_bytes = 2u * 1024u * 1024u;
	t.l3_bytes = 64u * 1024u * 1024u;
	t.recompute_derived_thresholds();
	return t;
}

[[nodiscard]] inline constexpr cache_numa_topology_info s390x_zarch_256b() noexcept
{
	cache_numa_topology_info t{};
	t.isa = cpu_isa_kind::s390x;
	t.memory_model = isa_memory_model_kind::tso_strong;
	t.logical_cpus = 64u;
	t.physical_cores = 32u;
	t.smt_degree = 2u;
	t.l3_clusters = 4u;
	t.numa_nodes = 2u;
	t.os_page_bytes = 4096u;
	t.cacheline_bytes = 256u; // 256-byte cacheline on IBM z/Architecture!
	t.destructive_interference_bytes = 256u;
	t.l1d_bytes = 131072u;
	t.l2_bytes = 4u * 1024u * 1024u;
	t.l3_bytes = 128u * 1024u * 1024u;
	t.recompute_derived_thresholds();
	return t;
}

[[nodiscard]] inline constexpr cache_numa_topology_info single_core_fallback() noexcept
{
	cache_numa_topology_info t{};
	t.logical_cpus = 1u;
	t.physical_cores = 1u;
	t.smt_degree = 1u;
	t.l3_clusters = 1u;
	t.numa_nodes = 1u;
	t.memory_model = isa_memory_model_kind::single_thread_seq;
	t.recompute_derived_thresholds();
	return t;
}

} // namespace isa_topology_presets

namespace parallel
{
/** @brief Scheduling strategy inspired by Intel oneTBB partitioners and OpenMP `schedule(...)` clauses. */
enum class schedule_kind : unsigned char
{
	/** @brief OpenMP `schedule(static, grain)`: deterministic contiguous/aligned partition, minimal steal traffic. */
	static_balanced = 0,
	/** @brief Hierarchical CCX/NUMA Chase-Lev work-stealing: dynamic load balancing for hybrid P/E-cores & irregular tasks. */
	work_stealing = 1,
	/** @brief OpenMP `schedule(guided, grain)`: exponentially decaying chunk sizes `max(grain, rem / (2 * P))`. */
	guided = 2,
	/** @brief NUMA home-node & L3-cluster affinity partition: binds shard `k` to worker & memory on local NUMA node. */
	numa_affinity = 3
};

/** @brief Splittable half-open index range `[first, last)` with minimum grain size (TBB `blocked_range` analogue). */
template <::std::unsigned_integral Index = ::std::size_t>
struct blocked_range
{
	using value_type = Index;
	Index first{};
	Index last{};
	Index grain_size{1u};

	inline constexpr blocked_range() noexcept = default;
	inline constexpr blocked_range(Index f, Index l, Index g = 1u) noexcept
		: first(f), last(l), grain_size(g == 0u ? 1u : g)
	{
	}

	[[nodiscard]] inline constexpr Index begin() const noexcept
	{
		return first;
	}
	[[nodiscard]] inline constexpr Index end() const noexcept
	{
		return last;
	}
	[[nodiscard]] inline constexpr Index size() const noexcept
	{
		return last >= first ? (last - first) : Index{0u};
	}
	[[nodiscard]] inline constexpr Index grain() const noexcept
	{
		return grain_size;
	}
	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return first >= last;
	}
	[[nodiscard]] inline constexpr bool is_divisible() const noexcept
	{
		return size() > grain_size;
	}

	/** @brief Splits `[first, last)` at midpoint; `this` keeps `[first, mid)` and returns `[mid, last)`. */
	[[nodiscard]] inline constexpr blocked_range split() noexcept
	{
		Index const mid{static_cast<Index>(first + (last - first) / 2u)};
		Index const old_last{last};
		last = mid;
		return {mid, old_last, grain_size};
	}
};

/** @brief Pointer-converged range body callback signature (`(ctx, chunk_begin, chunk_end, worker_slot)`). */
using range_leaf_fn = void (*)(void *, ::std::size_t, ::std::size_t, ::std::size_t) noexcept;

/** @brief Pointer-converged task/coroutine callback signature (`(ctx, worker_slot)`). */
using task_leaf_fn = void (*)(void *, ::std::size_t) noexcept;

/** @brief Unified execution hint for task submission (replaces fragmented ad-hoc scheduler concepts). */
enum class task_kind : unsigned char
{
	compute = 0,
	detached = 1,
	blocking_io = 2
};

/** @brief Cacheline-isolated intrusive completion counter for zero-allocation structured fork-join & task groups. */
struct alignas(hardware_destructive_interference_align) wait_token
{
	::std::atomic<::std::size_t> pending{0u};
};

/**
 * @brief Cache-affinity partitioner (oneTBB `affinity_partitioner` analogue + L2/L3 hot-slice replay).
 * @details Records deterministic worker-to-subrange assignments on pass 1 and replays identical core
 *          ownership across subsequent passes (`scan_relocations` -> `copy_buf`), keeping per-object
 *          working sets hot in private L2 / shared CCX L3 cache while permitting tail work-stealing.
 */
struct affinity_partitioner
{
	static constexpr ::std::size_t max_slots{128u};
	::std::size_t recorded_span{};
	::std::uint_least16_t recorded_workers{};
	::std::size_t boundaries[max_slots + 1u]{};

	inline constexpr void reset() noexcept
	{
		recorded_span = 0u;
		recorded_workers = 0u;
	}
};
} // namespace parallel

namespace details
{
/** @brief Hosted hook submitting fire-and-forget cleanup tasks (e.g. `close_async_unmap`) onto `parallel::global_scheduler()`. */
inline bool submit_global_detached_task(::fast_io::parallel::task_leaf_fn fn, void *ctx) noexcept;
/** @brief Hosted hook executing a parallel range on `parallel::global_scheduler()` (falls back serially on single-thread targets). */
inline void submit_global_parallel_range(::std::size_t first, ::std::size_t last, ::std::size_t grain, ::fast_io::parallel::range_leaf_fn fn, void *ctx) noexcept;
} // namespace details

namespace parallel
{
/** @brief Concept: Splittable parallel range (`blocked_range` or custom binary-splittable domain). */
template <typename R>
concept splittable_range = requires(::std::remove_cvref_t<R> &r) {
	{ r.empty() } -> ::std::convertible_to<bool>;
	{ r.is_divisible() } -> ::std::convertible_to<bool>;
	{ r.split() } -> ::std::same_as<::std::remove_cvref_t<R>>;
};
} // namespace parallel

/** @brief Concept: Provider exposing hardware ISA, cacheline, SMT, L3 cluster, & NUMA topology. */
template <typename T>
concept cache_topology_provider = requires(T const &t) {
	{ cache_numa_topology_define(t) } noexcept -> ::std::same_as<cache_numa_topology_info>;
};

/** @brief Concept: NUMA-aware memory allocator and VMA node binder. */
template <typename A>
concept numa_allocator_device =
	cache_topology_provider<A> &&
	requires(A &a, ::std::size_t node, ::std::size_t bytes, ::std::size_t align, void *ptr) {
		{ numa_node_count_define(a) } noexcept -> ::std::same_as<::std::size_t>;
		{ numa_current_node_define(a) } noexcept -> ::std::same_as<::std::size_t>;
		{ numa_allocate_define(a, node, bytes, align) } noexcept -> ::std::same_as<void *>;
		{ numa_deallocate_define(a, ptr, bytes, align) } noexcept;
		{ numa_bind_memory_define(a, ptr, bytes, node) } noexcept -> ::std::same_as<bool>;
	};

namespace parallel
{
/*
 * ============================================================================
 * STRUCTURED FORMAL PROOF: PARALLEL SCHEDULER & TRANSCODER LATTICE (L_par, <=)
 * ============================================================================
 * 1. Positive-Atom Subsumption Hasse Diagrams (`C1 < C2` under ISO C++20):
 *    (a) Scheduler & Topology Lattice:
 *                    parallel::scheduler (== parallel::backend)    cache_topology_provider
 *                         /                       \                     /             \
 *    deterministic_serial_scheduler     work_stealing_scheduler        /     numa_allocator_device
 *                                                  \                  /
 *                                              locality_affinity_scheduler
 *
 *    (b) Parallel Transcoder & Sink Absorption Lattice:
 *        `exact_two_pass_transcoder<E>` < `boundary_synchronizable_transcoder<E>`
 *        `parallel::absorbable_sink<S, Out>` < `parallel::scheduler<S>`
 *        `parallel::transcode_absorbable_sink<S, E, Out>` < `parallel::scheduler<S>`
 *        `parallel::transcode_absorbable_sink<S, E, Out>` < `region_block_transcoder<E>`
 *
 * 2. Zero-Overhead Single-Thread Collapse Law (Theorem 18):
 *    `inline_serial_scheduler` simultaneously models `deterministic_serial_scheduler`
 *    and `locality_affinity_scheduler`, enabling compile-time 1-pass single-thread
 *    collapse with 0 atomics and 0 heap allocations while remaining substitutable for
 *    any Level 0–2 scheduler concept.
 */

/** @brief Level 0 Concept: Pointer-converging data-parallel scheduler. */
template <typename S>
concept scheduler = requires(
	S &s, S const &cs, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	schedule_kind kind, range_leaf_fn fn, void *ctx) {
	{ scheduler_concurrency_define(cs) } noexcept -> ::std::same_as<::std::size_t>;
	{ scheduler_worker_index_define(cs) } noexcept -> ::std::same_as<::std::size_t>;
	{ parallel_for_range_define(s, first, last, grain, kind, fn, ctx) } noexcept;
};

/** @brief Level 1a Concept: Statically single-threaded scheduler (`0` atomics, `0` threads, `0` slabs). */
template <typename S>
concept deterministic_serial_scheduler =
	scheduler<S> &&
	requires(S const &cs) {
		{ scheduler_serial_execution_define(cs) } noexcept -> ::std::same_as<::std::true_type>;
	};

/** @brief Level 1b Concept: Work-stealing scheduler with unified task submission and work-helping join barrier. */
template <typename S>
concept work_stealing_scheduler =
	scheduler<S> &&
	requires(S &s, task_leaf_fn fn, void *ctx, task_kind kind, wait_token &tok) {
		{ parallel_submit_define(s, fn, ctx, kind) } noexcept -> ::std::same_as<bool>;
		{ parallel_wait_define(s, tok) } noexcept;
	};

/** @brief Level 2 Concept: Hardware CCX/NUMA topology & cache-affinity replay scheduler. */
template <typename S>
concept locality_affinity_scheduler =
	work_stealing_scheduler<S> &&
	cache_topology_provider<S> &&
	requires(S &s, S const &cs, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
			 affinity_partitioner &aff, range_leaf_fn fn, void *ctx, ::std::size_t slot) {
		{ scheduler_worker_l3_cluster_define(cs, slot) } noexcept -> ::std::same_as<::std::size_t>;
		{ scheduler_worker_numa_node_define(cs, slot) } noexcept -> ::std::same_as<::std::size_t>;
		{ parallel_for_affinity_define(s, first, last, grain, aff, fn, ctx) } noexcept;
	};

/**
 * @brief Freestanding zero-overhead single-threaded fallback scheduler (`inline_serial_scheduler` / `single_thread_scheduler`).
 * @details Models `parallel::deterministic_serial_scheduler`, `parallel::work_stealing_scheduler`, and `parallel::locality_affinity_scheduler`
 *          inline with zero atomics and zero heap allocations.
 */
struct inline_serial_scheduler
{
	cache_numa_topology_info topo{isa_topology_presets::single_core_fallback()};

	inline constexpr inline_serial_scheduler() noexcept = default;

	inline constexpr explicit inline_serial_scheduler(
		[[maybe_unused]] ::std::size_t requested_threads,
		cache_numa_topology_info const &custom_topo = isa_topology_presets::single_core_fallback()) noexcept
		: topo(custom_topo)
	{
		topo.logical_cpus = 1u;
		topo.physical_cores = 1u;
		topo.smt_degree = 1u;
		topo.adaptive_spin_iterations = 0u;
	}

	[[nodiscard]] inline constexpr cache_numa_topology_info const &topology() const noexcept
	{
		return topo;
	}
	[[nodiscard]] inline constexpr ::std::size_t concurrency() const noexcept
	{
		return 1u;
	}
	[[nodiscard]] inline constexpr ::std::size_t current_worker_slot() const noexcept
	{
		return 0u;
	}
};

inline constexpr ::std::true_type scheduler_serial_execution_define(inline_serial_scheduler const &) noexcept
{
	return {};
}

inline constexpr cache_numa_topology_info cache_numa_topology_define(inline_serial_scheduler const &s) noexcept
{
	return s.topo;
}

inline constexpr ::std::size_t scheduler_concurrency_define(inline_serial_scheduler const &) noexcept
{
	return 1u;
}

inline constexpr ::std::size_t scheduler_worker_index_define(inline_serial_scheduler const &) noexcept
{
	return 0u;
}

inline constexpr ::std::size_t scheduler_worker_l3_cluster_define(inline_serial_scheduler const &, ::std::size_t) noexcept
{
	return 0u;
}

inline constexpr ::std::size_t scheduler_worker_numa_node_define(inline_serial_scheduler const &, ::std::size_t) noexcept
{
	return 0u;
}

inline void parallel_for_range_define(
	inline_serial_scheduler const &, ::std::size_t first, ::std::size_t last,
	[[maybe_unused]] ::std::size_t grain, [[maybe_unused]] schedule_kind kind,
	range_leaf_fn fn, void *ctx) noexcept
{
	if (first < last)
	{
		fn(ctx, first, last, 0u);
	}
}

inline void parallel_for_affinity_define(
	inline_serial_scheduler const &, ::std::size_t first, ::std::size_t last,
	[[maybe_unused]] ::std::size_t grain, [[maybe_unused]] affinity_partitioner &aff,
	range_leaf_fn fn, void *ctx) noexcept
{
	if (first < last)
	{
		fn(ctx, first, last, 0u);
	}
}

inline bool parallel_submit_define(
	inline_serial_scheduler const &, task_leaf_fn fn, void *ctx, task_kind kind) noexcept
{
	if (kind == task_kind::compute)
	{
		fn(ctx, 0u);
		return true;
	}
	return false;
}

inline void parallel_wait_define(inline_serial_scheduler const &, wait_token &) noexcept
{
}

} // namespace parallel

namespace details::scheduler_impl
{
struct range_cookie
{
	void *rs{};
	::std::size_t span{};
	::std::size_t my_slot{};
	::std::size_t my_p{};
	::std::uint_least64_t slot_bit{};
};

struct executor_vtable
{
	::std::size_t (*concurrency)(void *) noexcept;
	::std::size_t (*worker_index)(void *) noexcept;
	void (*for_range)(void *, ::std::size_t, ::std::size_t, ::std::size_t, parallel::schedule_kind, parallel::range_leaf_fn, void *) noexcept;
	void (*for_affinity)(void *, ::std::size_t, ::std::size_t, ::std::size_t, parallel::affinity_partitioner &, parallel::range_leaf_fn, void *) noexcept;
	bool (*submit)(void *, parallel::task_leaf_fn, void *, parallel::task_kind) noexcept;
	void (*wait)(void *, parallel::wait_token &) noexcept;
	::std::size_t (*worker_l3_cluster)(void *, ::std::size_t) noexcept;
	::std::size_t (*worker_numa_node)(void *, ::std::size_t) noexcept;
	range_cookie (*start_async_range)(void *, ::std::size_t, ::std::size_t, ::std::size_t, parallel::range_leaf_fn, void *) noexcept;
	void (*finish_async_range)(void *, range_cookie) noexcept;
	cache_numa_topology_info (*topology)(void *) noexcept;
	bool is_serial{};
};

} // namespace details::scheduler_impl

namespace parallel
{
/**
 * @brief Compact 2-pointer type-erased scheduler reference (`parallel::executor_ref`).
 * @details Collapses `Kernels x Schedulers` template instantiations to `Kernels + Schedulers` (slashing compile time,
 *          compiler RAM, and `.text` binary size) and enables zero-overhead pluggable runtime backend switching
 *          (`fast_io_parallel`, `tbb_parallel`, `omp_parallel`, or user-defined `parallel::scheduler` types).
 */
struct executor_ref
{
	void *ctx{};
	::fast_io::details::scheduler_impl::executor_vtable const *vt{};

	[[nodiscard]] inline constexpr bool valid() const noexcept
	{
		return vt != nullptr;
	}

	[[nodiscard]] inline ::fast_io::details::scheduler_impl::range_cookie start_async_range(
		::std::size_t first, ::std::size_t last, ::std::size_t grain,
		range_leaf_fn fn, void *body_ctx) const noexcept
	{
		if (vt != nullptr && vt->start_async_range != nullptr)
		{
			return vt->start_async_range(ctx, first, last, grain, fn, body_ctx);
		}
		if (first < last)
		{
			if (vt != nullptr)
			{
				vt->for_range(ctx, first, last, grain, schedule_kind::work_stealing, fn, body_ctx);
			}
			else
			{
				fn(body_ctx, first, last, 0u);
			}
		}
		return {};
	}

	inline void finish_async_range(::fast_io::details::scheduler_impl::range_cookie h) const noexcept
	{
		if (h.rs != nullptr && vt != nullptr && vt->finish_async_range != nullptr)
		{
			vt->finish_async_range(ctx, h);
		}
	}
};

inline ::std::size_t scheduler_concurrency_define(executor_ref const &e) noexcept
{
	return e.vt != nullptr ? e.vt->concurrency(e.ctx) : 1u;
}

inline ::std::size_t scheduler_worker_index_define(executor_ref const &e) noexcept
{
	return e.vt != nullptr ? e.vt->worker_index(e.ctx) : 0u;
}

inline cache_numa_topology_info cache_numa_topology_define(executor_ref const &e) noexcept
{
	return e.vt != nullptr ? e.vt->topology(e.ctx) : isa_topology_presets::single_core_fallback();
}

inline ::std::size_t scheduler_worker_l3_cluster_define(executor_ref const &e, ::std::size_t slot) noexcept
{
	return (e.vt != nullptr && e.vt->worker_l3_cluster != nullptr) ? e.vt->worker_l3_cluster(e.ctx, slot) : 0u;
}

inline ::std::size_t scheduler_worker_numa_node_define(executor_ref const &e, ::std::size_t slot) noexcept
{
	return (e.vt != nullptr && e.vt->worker_numa_node != nullptr) ? e.vt->worker_numa_node(e.ctx, slot) : 0u;
}

inline void parallel_for_range_define(
	executor_ref const &e, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	schedule_kind kind, range_leaf_fn fn, void *body_ctx) noexcept
{
	if (first >= last)
	{
		return;
	}
	if (e.vt != nullptr) [[likely]]
	{
		e.vt->for_range(e.ctx, first, last, grain, kind, fn, body_ctx);
	}
	else
	{
		fn(body_ctx, first, last, 0u);
	}
}

inline void parallel_for_affinity_define(
	executor_ref const &e, ::std::size_t first, ::std::size_t last, ::std::size_t grain,
	affinity_partitioner &aff, range_leaf_fn fn, void *body_ctx) noexcept
{
	if (first >= last)
	{
		return;
	}
	if (e.vt != nullptr) [[likely]]
	{
		e.vt->for_affinity(e.ctx, first, last, grain, aff, fn, body_ctx);
	}
	else
	{
		fn(body_ctx, first, last, 0u);
	}
}

inline bool parallel_submit_define(
	executor_ref const &e, task_leaf_fn fn, void *body_ctx, task_kind kind) noexcept
{
	if (e.vt != nullptr && e.vt->submit != nullptr) [[likely]]
	{
		return e.vt->submit(e.ctx, fn, body_ctx, kind);
	}
	if (kind == task_kind::compute)
	{
		fn(body_ctx, 0u);
		return true;
	}
	return false;
}

inline void parallel_wait_define(executor_ref const &e, wait_token &tok) noexcept
{
	if (e.vt != nullptr && e.vt->wait != nullptr) [[likely]]
	{
		e.vt->wait(e.ctx, tok);
	}
}
} // namespace parallel

namespace details
{
template <::fast_io::parallel::scheduler S>
inline constexpr scheduler_impl::executor_vtable executor_vtable_for{
	[](void *p) noexcept -> ::std::size_t {
		return scheduler_concurrency_define(*static_cast<S *>(p));
	},
	[](void *p) noexcept -> ::std::size_t {
		return scheduler_worker_index_define(*static_cast<S *>(p));
	},
	[](void *p, ::std::size_t f, ::std::size_t l, ::std::size_t g, ::fast_io::parallel::schedule_kind k, ::fast_io::parallel::range_leaf_fn fn, void *bctx) noexcept {
		parallel_for_range_define(*static_cast<S *>(p), f, l, g, k, fn, bctx);
	},
	[](void *p, ::std::size_t f, ::std::size_t l, ::std::size_t g, ::fast_io::parallel::affinity_partitioner &aff, ::fast_io::parallel::range_leaf_fn fn, void *bctx) noexcept {
		if constexpr (::fast_io::parallel::locality_affinity_scheduler<S>)
		{
			parallel_for_affinity_define(*static_cast<S *>(p), f, l, g, aff, fn, bctx);
		}
		else
		{
			parallel_for_range_define(*static_cast<S *>(p), f, l, g, ::fast_io::parallel::schedule_kind::static_balanced, fn, bctx);
		}
	},
	[](void *p, ::fast_io::parallel::task_leaf_fn fn, void *bctx, ::fast_io::parallel::task_kind kind) noexcept -> bool {
		if constexpr (::fast_io::parallel::work_stealing_scheduler<S>)
		{
			return parallel_submit_define(*static_cast<S *>(p), fn, bctx, kind);
		}
		else
		{
			if (kind == ::fast_io::parallel::task_kind::compute)
			{
				fn(bctx, scheduler_worker_index_define(*static_cast<S *>(p)));
				return true;
			}
			return false;
		}
	},
	[](void *p, ::fast_io::parallel::wait_token &tok) noexcept {
		if constexpr (::fast_io::parallel::work_stealing_scheduler<S>)
		{
			parallel_wait_define(*static_cast<S *>(p), tok);
		}
		else
		{
#if !defined(__SINGLE_THREAD__) && __has_include(<atomic>)
			while (tok.pending.load(::std::memory_order_acquire) != 0u)
			{
			}
#else
			(void)p;
			(void)tok;
#endif
		}
	},
	[](void *p, ::std::size_t slot) noexcept -> ::std::size_t {
		if constexpr (::fast_io::parallel::locality_affinity_scheduler<S>)
		{
			return scheduler_worker_l3_cluster_define(*static_cast<S *>(p), slot);
		}
		else
		{
			(void)p;
			(void)slot;
			return 0u;
		}
	},
	[](void *p, ::std::size_t slot) noexcept -> ::std::size_t {
		if constexpr (::fast_io::parallel::locality_affinity_scheduler<S>)
		{
			return scheduler_worker_numa_node_define(*static_cast<S *>(p), slot);
		}
		else
		{
			(void)p;
			(void)slot;
			return 0u;
		}
	},
	[](void *p, ::std::size_t f, ::std::size_t l, ::std::size_t g, ::fast_io::parallel::range_leaf_fn fn, void *bctx) noexcept -> scheduler_impl::range_cookie {
		if constexpr (requires(S &sc) {
						  sc.finish_async_range(sc.start_async_range(f, l, g, fn, bctx));
					  })
		{
			auto h{static_cast<S *>(p)->start_async_range(f, l, g, fn, bctx)};
			return {static_cast<void *>(h.rs), h.span, h.my_slot, h.my_p, h.slot_bit};
		}
		else
		{
			parallel_for_range_define(*static_cast<S *>(p), f, l, g, ::fast_io::parallel::schedule_kind::work_stealing, fn, bctx);
			return {};
		}
	},
	[](void *p, scheduler_impl::range_cookie ck) noexcept {
		if constexpr (requires(S &sc, typename S::async_range_handle h) { sc.finish_async_range(h); })
		{
			using handle_t = typename S::async_range_handle;
			using rs_ptr_t = decltype(handle_t{}.rs);
			static_cast<S *>(p)->finish_async_range(
				handle_t{static_cast<rs_ptr_t>(ck.rs), ck.span, ck.my_slot, ck.my_p, ck.slot_bit});
		}
		else
		{
			(void)p;
			(void)ck;
		}
	},
	[](void *p) noexcept -> cache_numa_topology_info {
		if constexpr (cache_topology_provider<S>)
		{
			return cache_numa_topology_define(*static_cast<S *>(p));
		}
		else
		{
			cache_numa_topology_info info{};
			info.logical_cpus = scheduler_concurrency_define(*static_cast<S *>(p));
			info.physical_cores = info.logical_cpus;
			info.recompute_derived_thresholds();
			return info;
		}
	},
	::fast_io::parallel::deterministic_serial_scheduler<S>};

struct global_parallel_backend_slot
{
#if !defined(__SINGLE_THREAD__) && __has_include(<atomic>)
	::std::atomic<void *> ctx{nullptr};
	::std::atomic<scheduler_impl::executor_vtable const *> vt{nullptr};
#else
	void *ctx{};
	scheduler_impl::executor_vtable const *vt{};
#endif
};

[[nodiscard]] inline global_parallel_backend_slot &default_parallel_backend_slot() noexcept
{
	static global_parallel_backend_slot slot{};
	return slot;
}

inline void set_global_parallel_backend_ref(::fast_io::parallel::executor_ref ref) noexcept
{
	auto &slot{default_parallel_backend_slot()};
#if !defined(__SINGLE_THREAD__) && __has_include(<atomic>)
	slot.ctx.store(ref.ctx, ::std::memory_order_relaxed);
	slot.vt.store(ref.vt, ::std::memory_order_release);
#else
	slot.ctx = ref.ctx;
	slot.vt = ref.vt;
#endif
}

inline void clear_global_parallel_backend_ref() noexcept
{
	auto &slot{default_parallel_backend_slot()};
#if !defined(__SINGLE_THREAD__) && __has_include(<atomic>)
	slot.vt.store(nullptr, ::std::memory_order_release);
	slot.ctx.store(nullptr, ::std::memory_order_relaxed);
#else
	slot.vt = nullptr;
	slot.ctx = nullptr;
#endif
}

[[nodiscard]] inline ::fast_io::parallel::executor_ref load_global_parallel_backend_ref() noexcept
{
	auto &slot{default_parallel_backend_slot()};
#if !defined(__SINGLE_THREAD__) && __has_include(<atomic>)
	auto const *const v{slot.vt.load(::std::memory_order_acquire)};
	if (v != nullptr) [[unlikely]]
	{
		return {slot.ctx.load(::std::memory_order_relaxed), v};
	}
#else
	if (slot.vt != nullptr)
	{
		return {slot.ctx, slot.vt};
	}
#endif
	return {};
}
} // namespace details

namespace parallel
{
template <scheduler S>
[[nodiscard]] inline constexpr executor_ref make_executor_ref(S &s) noexcept
{
	if constexpr (::std::same_as<::std::remove_cvref_t<S>, executor_ref>)
	{
		return s;
	}
	else
	{
		return {const_cast<void *>(static_cast<void const *>(__builtin_addressof(s))),
				__builtin_addressof(details::executor_vtable_for<S>)};
	}
}
} // namespace parallel

namespace operations
{

template <cache_topology_provider T>
[[nodiscard]] inline constexpr cache_numa_topology_info cache_numa_topology(T const &t) noexcept
{
	return cache_numa_topology_define(t);
}

/** @brief Adaptive per-worker slab byte budget respecting SMT L2 sharing (`Theorem 20`). */
template <typename S>
[[nodiscard]] inline constexpr ::std::size_t scheduler_optimal_slab_bytes(S const &s) noexcept
{
	if constexpr (cache_topology_provider<S>)
	{
		::std::size_t const b{cache_numa_topology_define(s).optimal_slab_bytes};
		return b != 0u ? b : 262144u;
	}
	else
	{
		return 262144u;
	}
}

/** @brief Returns `true` at compile-time or runtime when `s` executes strictly on 1 thread (`Theorem 18`). */
template <::fast_io::parallel::scheduler S>
[[nodiscard]] inline constexpr bool scheduler_is_single_threaded(S const &s) noexcept
{
	if constexpr (::fast_io::parallel::deterministic_serial_scheduler<S>)
	{
		return true;
	}
	else
	{
		return scheduler_concurrency_define(s) <= 1u;
	}
}

template <numa_allocator_device A>
[[nodiscard]] inline ::std::size_t numa_node_count(A &a) noexcept
{
	return numa_node_count_define(a);
}

template <numa_allocator_device A>
[[nodiscard]] inline ::std::size_t numa_current_node(A &a) noexcept
{
	return numa_current_node_define(a);
}

template <numa_allocator_device A>
[[nodiscard]] inline void *numa_allocate(
	A &a, ::std::size_t node, ::std::size_t bytes,
	::std::size_t align = hardware_destructive_interference_align) noexcept
{
	return numa_allocate_define(a, node, bytes, align);
}

template <numa_allocator_device A>
inline void numa_deallocate(
	A &a, void *ptr, ::std::size_t bytes,
	::std::size_t align = hardware_destructive_interference_align) noexcept
{
	numa_deallocate_define(a, ptr, bytes, align);
}

template <numa_allocator_device A>
inline bool numa_bind_memory(A &a, void *ptr, ::std::size_t bytes, ::std::size_t node) noexcept
{
	return numa_bind_memory_define(a, ptr, bytes, node);
}

template <::fast_io::parallel::scheduler S>
[[nodiscard]] inline constexpr ::std::size_t scheduler_concurrency(S const &s) noexcept
{
	return scheduler_concurrency_define(s);
}

template <::fast_io::parallel::scheduler S>
[[nodiscard]] inline constexpr ::std::size_t scheduler_worker_index(S const &s) noexcept
{
	return scheduler_worker_index_define(s);
}

template <::fast_io::parallel::work_stealing_scheduler S>
inline bool parallel_submit(
	S &sched, ::fast_io::parallel::task_leaf_fn fn, void *ctx,
	::fast_io::parallel::task_kind kind = ::fast_io::parallel::task_kind::compute) noexcept
{
	return parallel_submit_define(sched, fn, ctx, kind);
}

template <::fast_io::parallel::work_stealing_scheduler S>
inline void parallel_wait(S &sched, ::fast_io::parallel::wait_token &tok) noexcept
{
	parallel_wait_define(sched, tok);
}

template <::fast_io::parallel::work_stealing_scheduler S>
inline void schedule_task(S &sched, ::fast_io::parallel::task_leaf_fn fn, void *ctx) noexcept
{
	if (!parallel_submit_define(sched, fn, ctx, ::fast_io::parallel::task_kind::compute)) [[unlikely]]
	{
		fn(ctx, scheduler_worker_index_define(sched));
	}
}

template <::fast_io::parallel::work_stealing_scheduler S>
inline void schedule_task_on_node(
	S &sched, [[maybe_unused]] ::std::size_t numa_node, ::fast_io::parallel::task_leaf_fn fn, void *ctx) noexcept
{
	schedule_task(sched, fn, ctx);
}

template <::fast_io::parallel::work_stealing_scheduler S>
[[nodiscard]] inline bool schedule_detached_task(S &sched, ::fast_io::parallel::task_leaf_fn fn, void *ctx) noexcept
{
	return parallel_submit_define(sched, fn, ctx, ::fast_io::parallel::task_kind::detached);
}

template <::fast_io::parallel::work_stealing_scheduler S>
[[nodiscard]] inline bool schedule_blocking_io_task(S &sched, ::fast_io::parallel::task_leaf_fn fn, void *ctx) noexcept
{
	return parallel_submit_define(sched, fn, ctx, ::fast_io::parallel::task_kind::blocking_io);
}

template <::fast_io::parallel::work_stealing_scheduler S>
inline void schedule_task_batch(
	S &sched, ::fast_io::parallel::task_leaf_fn fn, void *const *ctxs, ::std::size_t count,
	::fast_io::parallel::task_kind kind = ::fast_io::parallel::task_kind::compute) noexcept
{
	if constexpr (requires(S &s) { parallel_submit_batch_define(s, fn, ctxs, count, kind); })
	{
		parallel_submit_batch_define(sched, fn, ctxs, count, kind);
	}
	else
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			(void)parallel_submit_define(sched, fn, ctxs[i], kind);
		}
	}
}

template <::fast_io::parallel::work_stealing_scheduler S>
inline void schedule_coroutine_batch(
	S &sched, ::fast_io::parallel::task_leaf_fn fn, void *const *coro_addrs, ::std::size_t count) noexcept
{
	schedule_task_batch(sched, fn, coro_addrs, count, ::fast_io::parallel::task_kind::compute);
}

} // namespace operations

namespace details
{
/**
 * @brief Lock-free Dual-Channel Parallel Error Latch (`parallel_error_latch`).
 * @details Captures the first deterministic Herbception (`::std::cxx_std_error`, 16B register pair, 0 heap allocs,
 *          0 global `dl_iterate_phdr` unwind locks!) OR standard C++ `::std::exception_ptr` across worker threads
 *          and rethrows deterministically on the joining caller thread!
 */
struct parallel_error_latch
{
	::std::atomic<bool> failed{false};
#if defined(__HERBCEPTIONS__)
	::std::cxx_std_error herb_err{};
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
	::std::exception_ptr cxx_ep{};
#endif

	inline constexpr parallel_error_latch() noexcept = default;
	parallel_error_latch(parallel_error_latch const &) = delete;
	parallel_error_latch &operator=(parallel_error_latch const &) = delete;

#if defined(__HERBCEPTIONS__)
	inline ~parallel_error_latch()
	{
		auto const *domain{static_cast<::std::error_domain_singleton const *>(herb_err.domain)};
		if (domain != nullptr && domain->do_cleanup != nullptr)
		{
			domain->do_cleanup(herb_err.code);
		}
	}

	inline void capture_herbception(::std::error &failure) noexcept
	{
		if (!failed.exchange(true, ::std::memory_order_acq_rel))
		{
			herb_err = failure.release();
		}
	}
#endif

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
	inline void capture_cxx_exception() noexcept
	{
		if (!failed.exchange(true, ::std::memory_order_acq_rel))
		{
			cxx_ep = ::std::current_exception();
		}
	}
#endif

	[[nodiscard]] inline bool has_failed() const noexcept
	{
		return failed.load(::std::memory_order_acquire);
	}

	[[nodiscard]] inline bool has_failed_relaxed() const noexcept
	{
		return failed.load(::std::memory_order_relaxed);
	}

	template <typename Fn>
	inline void invoke_guarded(Fn &&fn) noexcept
	{
		if (has_failed_relaxed()) [[unlikely]]
		{
			return;
		}
#if defined(__HERBCEPTIONS__) || defined(__cpp_exceptions) || defined(_CPPUNWIND)
		try
#endif
		{
			fn();
		}
#if defined(__HERBCEPTIONS__)
		catch throws(::std::error failure)
		{
			capture_herbception(failure);
		}
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
		catch (...)
		{
			capture_cxx_exception();
		}
#endif
	}

	inline void rethrow_if_failed() FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!failed.load(::std::memory_order_acquire)) [[likely]]
		{
			return;
		}
#if defined(__HERBCEPTIONS__)
		if (herb_err.domain != nullptr)
		{
			auto const e{herb_err};
			herb_err = {};
			throw throws e;
		}
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
		if (cxx_ep)
		{
			::std::rethrow_exception(cxx_ep);
		}
#endif
	}
};

template <typename Body>
consteval bool parallel_range_body_nothrow() noexcept
{
	if constexpr (::std::invocable<Body &, ::std::size_t, ::std::size_t, ::std::size_t>)
	{
		return FAST_IO_HERBCEPTIONS_NOEXCEPT(
			::std::declval<Body &>()(::std::size_t{}, ::std::size_t{}, ::std::size_t{}));
	}
	else if constexpr (::std::invocable<Body &, ::fast_io::parallel::blocked_range<::std::size_t>>)
	{
		return FAST_IO_HERBCEPTIONS_NOEXCEPT(
			::std::declval<Body &>()(::std::declval<::fast_io::parallel::blocked_range<::std::size_t>>()));
	}
	else
	{
		return FAST_IO_HERBCEPTIONS_NOEXCEPT(::std::declval<Body &>()(::std::size_t{}));
	}
}

template <typename Body>
consteval bool parallel_range_body_herb_throws() noexcept
{
	if constexpr (::std::invocable<Body &, ::std::size_t, ::std::size_t, ::std::size_t>)
	{
		return !FAST_IO_HERBCEPTIONS_NOTHROWS(
			::std::declval<Body &>()(::std::size_t{}, ::std::size_t{}, ::std::size_t{}));
	}
	else if constexpr (::std::invocable<Body &, ::fast_io::parallel::blocked_range<::std::size_t>>)
	{
		return !FAST_IO_HERBCEPTIONS_NOTHROWS(
			::std::declval<Body &>()(::std::declval<::fast_io::parallel::blocked_range<::std::size_t>>()));
	}
	else
	{
		return !FAST_IO_HERBCEPTIONS_NOTHROWS(::std::declval<Body &>()(::std::size_t{}));
	}
}
} // namespace details

namespace operations
{
/**
 * @brief Pointer-converging `parallel_for`: erases lambda `Body` into `(parallel_range_leaf_fn, void*)` at boundary!
 * @details Zero-overhead `noexcept` fast-path when `Body` is non-throwing; automatically captures and rethrows
 *          deterministic Herbceptions (`throws`) or C++ exceptions across worker threads when `Body` may fail!
 */
template <::fast_io::parallel::scheduler S, typename Body>
	requires(::std::invocable<Body &, ::std::size_t, ::std::size_t, ::std::size_t> ||
			 ::std::invocable<Body &, ::fast_io::parallel::blocked_range<::std::size_t>> ||
			 ::std::invocable<Body &, ::std::size_t>)
inline constexpr void parallel_for(
	S &sched, ::fast_io::parallel::blocked_range<::std::size_t> range, Body &&body,
	::fast_io::parallel::schedule_kind kind = ::fast_io::parallel::schedule_kind::work_stealing)
	FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
		details::parallel_range_body_herb_throws<Body>(),
		details::parallel_range_body_nothrow<Body>())
{
	if (range.empty())
	{
		return;
	}
#if (__cplusplus >= 202302L) && defined(__cpp_if_consteval) && __cpp_if_consteval >= 202106L
	FAST_IO_IF_CONSTEVAL
#else
	if (::std::is_constant_evaluated())
#endif
	{
		if constexpr (::std::invocable<Body &, ::std::size_t, ::std::size_t, ::std::size_t>)
		{
			body(range.first, range.last, 0u);
		}
		else if constexpr (::std::invocable<Body &, ::fast_io::parallel::blocked_range<::std::size_t>>)
		{
			body(range);
		}
		else
		{
			for (::std::size_t i{range.first}; i != range.last; ++i)
			{
				body(i);
			}
		}
		return;
	}
	if (scheduler_is_single_threaded(sched) || range.size() <= range.grain())
	{
		if constexpr (::std::invocable<Body &, ::std::size_t, ::std::size_t, ::std::size_t>)
		{
			body(range.first, range.last, scheduler_worker_index_define(sched));
		}
		else if constexpr (::std::invocable<Body &, ::fast_io::parallel::blocked_range<::std::size_t>>)
		{
			body(range);
		}
		else
		{
			for (::std::size_t i{range.first}; i != range.last; ++i)
			{
				body(i);
			}
		}
		return;
	}
	auto *body_ptr{__builtin_addressof(body)};
	using body_ref_t = decltype(*body_ptr);
	if constexpr (details::parallel_range_body_nothrow<Body>())
	{
		::fast_io::parallel::range_leaf_fn const leaf{
			[](void *raw, ::std::size_t b, ::std::size_t e, ::std::size_t worker_idx) noexcept {
				auto &fn{*static_cast<::std::remove_reference_t<body_ref_t> *>(raw)};
				if constexpr (::std::invocable<body_ref_t, ::std::size_t, ::std::size_t, ::std::size_t>)
				{
					fn(b, e, worker_idx);
				}
				else if constexpr (::std::invocable<body_ref_t, ::fast_io::parallel::blocked_range<::std::size_t>>)
				{
					fn(::fast_io::parallel::blocked_range<::std::size_t>{b, e, e - b});
				}
				else
				{
					for (::std::size_t i{b}; i != e; ++i)
					{
						fn(i);
					}
				}
			}};
		parallel_for_range_define(
			sched, range.first, range.last, range.grain_size, kind, leaf,
			const_cast<void *>(static_cast<void const *>(body_ptr)));
	}
	else
	{
		struct guarded_ctx
		{
			::std::remove_reference_t<body_ref_t> *fn_ptr{};
			::fast_io::details::parallel_error_latch latch{};
		};
		guarded_ctx ctx{const_cast<::std::remove_reference_t<body_ref_t> *>(body_ptr), {}};
		::fast_io::parallel::range_leaf_fn const leaf{
			[](void *raw, ::std::size_t b, ::std::size_t e, ::std::size_t worker_idx) noexcept {
				auto &c{*static_cast<guarded_ctx *>(raw)};
				c.latch.invoke_guarded([&]() FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
										   details::parallel_range_body_herb_throws<Body>(),
										   details::parallel_range_body_nothrow<Body>()) {
					auto &fn{*c.fn_ptr};
					if constexpr (::std::invocable<body_ref_t, ::std::size_t, ::std::size_t, ::std::size_t>)
					{
						fn(b, e, worker_idx);
					}
					else if constexpr (::std::invocable<body_ref_t, ::fast_io::parallel::blocked_range<::std::size_t>>)
					{
						fn(::fast_io::parallel::blocked_range<::std::size_t>{b, e, e - b});
					}
					else
					{
						for (::std::size_t i{b}; i != e; ++i)
						{
							if (c.latch.has_failed_relaxed()) [[unlikely]]
							{
								break;
							}
							fn(i);
						}
					}
				});
			}};
		parallel_for_range_define(
			sched, range.first, range.last, range.grain_size, kind, leaf, __builtin_addressof(ctx));
		ctx.latch.rethrow_if_failed();
	}
}

/** @brief Cache-affinity `parallel_for` overload replaying worker-to-slice ownership across multi-pass pipelines. */
template <::fast_io::parallel::locality_affinity_scheduler S, typename Body>
	requires(::std::invocable<Body &, ::std::size_t, ::std::size_t, ::std::size_t> ||
			 ::std::invocable<Body &, ::fast_io::parallel::blocked_range<::std::size_t>> ||
			 ::std::invocable<Body &, ::std::size_t>)
inline void parallel_for(
	S &sched, ::fast_io::parallel::blocked_range<::std::size_t> range, Body &&body,
	::fast_io::parallel::affinity_partitioner &aff)
	FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
		details::parallel_range_body_herb_throws<Body>(),
		details::parallel_range_body_nothrow<Body>())
{
	if (range.empty())
	{
		return;
	}
	if (scheduler_is_single_threaded(sched) || range.size() <= range.grain())
	{
		parallel_for(sched, range, static_cast<Body &&>(body), ::fast_io::parallel::schedule_kind::static_balanced);
		return;
	}
	auto *body_ptr{__builtin_addressof(body)};
	using body_ref_t = decltype(*body_ptr);
	if constexpr (details::parallel_range_body_nothrow<Body>())
	{
		::fast_io::parallel::range_leaf_fn const leaf{
			[](void *raw, ::std::size_t b, ::std::size_t e, ::std::size_t worker_idx) noexcept {
				auto &fn{*static_cast<::std::remove_reference_t<body_ref_t> *>(raw)};
				if constexpr (::std::invocable<body_ref_t, ::std::size_t, ::std::size_t, ::std::size_t>)
				{
					fn(b, e, worker_idx);
				}
				else if constexpr (::std::invocable<body_ref_t, ::fast_io::parallel::blocked_range<::std::size_t>>)
				{
					fn(::fast_io::parallel::blocked_range<::std::size_t>{b, e, e - b});
				}
				else
				{
					for (::std::size_t i{b}; i != e; ++i)
					{
						fn(i);
					}
				}
			}};
		parallel_for_affinity_define(
			sched, range.first, range.last, range.grain_size, aff, leaf,
			const_cast<void *>(static_cast<void const *>(body_ptr)));
	}
	else
	{
		struct guarded_ctx
		{
			::std::remove_reference_t<body_ref_t> *fn_ptr{};
			::fast_io::details::parallel_error_latch latch{};
		};
		guarded_ctx ctx{const_cast<::std::remove_reference_t<body_ref_t> *>(body_ptr), {}};
		::fast_io::parallel::range_leaf_fn const leaf{
			[](void *raw, ::std::size_t b, ::std::size_t e, ::std::size_t worker_idx) noexcept {
				auto &c{*static_cast<guarded_ctx *>(raw)};
				c.latch.invoke_guarded([&]() FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
										   details::parallel_range_body_herb_throws<Body>(),
										   details::parallel_range_body_nothrow<Body>()) {
					auto &fn{*c.fn_ptr};
					if constexpr (::std::invocable<body_ref_t, ::std::size_t, ::std::size_t, ::std::size_t>)
					{
						fn(b, e, worker_idx);
					}
					else if constexpr (::std::invocable<body_ref_t, ::fast_io::parallel::blocked_range<::std::size_t>>)
					{
						fn(::fast_io::parallel::blocked_range<::std::size_t>{b, e, e - b});
					}
					else
					{
						for (::std::size_t i{b}; i != e; ++i)
						{
							if (c.latch.has_failed_relaxed()) [[unlikely]]
							{
								break;
							}
							fn(i);
						}
					}
				});
			}};
		parallel_for_affinity_define(
			sched, range.first, range.last, range.grain_size, aff, leaf, __builtin_addressof(ctx));
		ctx.latch.rethrow_if_failed();
	}
}

/** @brief Direct integral index `[first, last)` `parallel_for` with automatic L1/P-adaptive grain sizing. */
template <::fast_io::parallel::scheduler S, ::std::integral Index, typename Body>
	requires(::std::invocable<Body &, Index>)
inline constexpr void parallel_for(S &sched, Index first, Index last, Body &&body)
	FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
		!FAST_IO_HERBCEPTIONS_NOTHROWS(::std::declval<Body &>()(::std::declval<Index>())),
		FAST_IO_HERBCEPTIONS_NOEXCEPT(::std::declval<Body &>()(::std::declval<Index>())))
{
	if (last <= first)
	{
		return;
	}
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (scheduler_is_single_threaded(sched) || n <= 1u)
	{
		for (Index i{first}; i < last; ++i)
		{
			body(i);
		}
		return;
	}
	::std::size_t const P{scheduler_concurrency_define(sched)};
	::std::size_t const grain{(n / (P * 4u)) > 1u ? (n / (P * 4u)) : 1u};
	parallel_for(
		sched, ::fast_io::parallel::blocked_range<::std::size_t>{0u, n, grain},
		[&](::std::size_t b, ::std::size_t e, ::std::size_t)
			FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
				!FAST_IO_HERBCEPTIONS_NOTHROWS(::std::declval<Body &>()(::std::declval<Index>())),
				FAST_IO_HERBCEPTIONS_NOEXCEPT(::std::declval<Body &>()(::std::declval<Index>()))) {
				for (::std::size_t k{b}; k != e; ++k)
				{
					body(static_cast<Index>(first + static_cast<Index>(k)));
				}
			},
		::fast_io::parallel::schedule_kind::work_stealing);
}

/** @brief Direct integral index `[first, last)` `parallel_for` with `parallel_affinity_partitioner`. */
template <::fast_io::parallel::locality_affinity_scheduler S, ::std::integral Index, typename Body>
	requires(::std::invocable<Body &, Index>)
inline void parallel_for(
	S &sched, Index first, Index last, Body &&body, ::fast_io::parallel::affinity_partitioner &aff)
	FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
		!FAST_IO_HERBCEPTIONS_NOTHROWS(::std::declval<Body &>()(::std::declval<Index>())),
		FAST_IO_HERBCEPTIONS_NOEXCEPT(::std::declval<Body &>()(::std::declval<Index>())))
{
	if (last <= first)
	{
		return;
	}
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (scheduler_is_single_threaded(sched) || n <= 1u)
	{
		for (Index i{first}; i < last; ++i)
		{
			body(i);
		}
		return;
	}
	::std::size_t const P{scheduler_concurrency_define(sched)};
	::std::size_t const grain{(n / (P * 4u)) > 1u ? (n / (P * 4u)) : 1u};
	parallel_for(
		sched, ::fast_io::parallel::blocked_range<::std::size_t>{0u, n, grain},
		[&](::std::size_t b, ::std::size_t e, ::std::size_t)
			FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
				!FAST_IO_HERBCEPTIONS_NOTHROWS(::std::declval<Body &>()(::std::declval<Index>())),
				FAST_IO_HERBCEPTIONS_NOEXCEPT(::std::declval<Body &>()(::std::declval<Index>()))) {
				for (::std::size_t k{b}; k != e; ++k)
				{
					body(static_cast<Index>(first + static_cast<Index>(k)));
				}
			},
		aff);
}

/** @brief Deterministic parallel reduction with ISA-exact cacheline padding (`hardware_destructive_interference_align`). */
template <::fast_io::parallel::scheduler S, typename Value, typename MapRangeFn, typename CombineFn>
[[nodiscard]] inline constexpr Value parallel_reduce(
	S &sched, ::fast_io::parallel::blocked_range<::std::size_t> range, Value identity,
	MapRangeFn &&map_fn, CombineFn &&combine_fn,
	::fast_io::parallel::schedule_kind kind = ::fast_io::parallel::schedule_kind::work_stealing) noexcept
{
	if (range.empty())
	{
		return identity;
	}
#if (__cplusplus >= 202302L) && defined(__cpp_if_consteval) && __cpp_if_consteval >= 202106L
	FAST_IO_IF_CONSTEVAL
#else
	if (::std::is_constant_evaluated())
#endif
	{
		return map_fn(range.begin(), range.end(), identity);
	}
	if (scheduler_is_single_threaded(sched) || range.size() <= range.grain())
	{
		return map_fn(range.begin(), range.end(), identity);
	}
	::std::size_t const workers{scheduler_concurrency_define(sched)};
	constexpr ::std::size_t max_slots{256u};
	::std::size_t const nslots{(workers + 64u) < max_slots ? (workers + 64u) : max_slots};
	struct alignas(hardware_destructive_interference_align) padded_acc
	{
		Value val;
		bool touched;
	};
	padded_acc partials[max_slots];
	for (::std::size_t i{}; i != nslots; ++i)
	{
		partials[i].val = identity;
		partials[i].touched = false;
	}
	alignas(hardware_destructive_interference_align)::std::atomic<bool> overflow_lock{false};
	Value overflow_val{identity};
	bool overflow_touched{false};
	parallel_for(
		sched, range,
		[&](::std::size_t b, ::std::size_t e, ::std::size_t wid) noexcept {
			if (wid < nslots) [[likely]]
			{
				partials[wid].val = map_fn(b, e, partials[wid].val);
				partials[wid].touched = true;
			}
			else
			{
				Value chunk_val{map_fn(b, e, identity)};
				while (overflow_lock.exchange(true, ::std::memory_order_acquire))
				{
				}
				overflow_val = overflow_touched ? combine_fn(overflow_val, chunk_val) : chunk_val;
				overflow_touched = true;
				overflow_lock.store(false, ::std::memory_order_release);
			}
		},
		kind);
	Value acc{identity};
	for (::std::size_t i{}; i != nslots; ++i)
	{
		if (partials[i].touched)
		{
			acc = combine_fn(acc, partials[i].val);
		}
	}
	if (overflow_touched)
	{
		acc = combine_fn(acc, overflow_val);
	}
	return acc;
}

/** @brief C++23 `static operator()` zero-`this` CPO functor for `parallel_for`. */
struct parallel_for_fn
{
	template <typename... Args>
		requires requires(Args &&...args) { parallel_for(static_cast<Args &&>(args)...); }
	FAST_IO_STATIC_CALL_OPERATOR inline constexpr void operator()(Args &&...args) FAST_IO_STATIC_CALL_CONST
		FAST_IO_HERBCEPTIONS_THROWS_OR_NOEXCEPT(
			!FAST_IO_HERBCEPTIONS_NOTHROWS(parallel_for(static_cast<Args &&>(args)...)),
			FAST_IO_HERBCEPTIONS_NOEXCEPT(parallel_for(static_cast<Args &&>(args)...)))
	{
		parallel_for(static_cast<Args &&>(args)...);
	}
};
inline constexpr parallel_for_fn parallel_for_cpo{};

/** @brief C++23 `static operator()` zero-`this` CPO functor for `parallel_reduce`. */
struct parallel_reduce_fn
{
	template <typename... Args>
		requires requires(Args &&...args) { parallel_reduce(static_cast<Args &&>(args)...); }
	[[nodiscard]] FAST_IO_STATIC_CALL_OPERATOR inline constexpr decltype(auto) operator()(Args &&...args) FAST_IO_STATIC_CALL_CONST noexcept
	{
		return parallel_reduce(static_cast<Args &&>(args)...);
	}
};
inline constexpr parallel_reduce_fn parallel_reduce_cpo{};

} // namespace operations

/*
 * ============================================================================
 * TYPE-LEVEL PARALLEL HINT ANNOTATIONS & ORTHOGONAL I/O TRANSFORM CONCEPTS
 * ============================================================================
 *
 * Mirrors `fast_io::mnp::async(x)`:
 *   - `fast_io::mnp::parallel(x)` / `fast_io::mnp::parallel(sched, x)` lowers multi-threaded
 *     intent as zero-overhead type information into `fast_io::io` (`print`, `println`,
 *     `scan`, `transmit`, `pprint`, `pprintln`, `pscan`, `pread_*`, `pwrite_*`, `pfill`,
 *     `ptranscode`, `rprint`, `rprintln`, `rscan`, `rread_*`, `rwrite_*`, `rfill`, `rtranscode`,
 *     and all 9-way `*transmit*` operations).
 *   - When no explicit scheduler is bound, `fast_io::io` defaults to the global
 *     work-stealing scheduler (`fast_io::parallel::global_scheduler()`).
 *   - Completely orthogonal to `fast_io::mnp::async(...)`: sync vs async governs
 *     whether the caller suspends/blocks; serial vs parallel governs whether the
 *     underlying transform/copy/hash/format algorithm partitions across workers.
 */

namespace parallel
{
struct default_scheduler_tag
{
};

struct io_options
{
	::fast_io::parallel::schedule_kind schedule{::fast_io::parallel::schedule_kind::work_stealing};
	::fast_io::parallel::affinity_partitioner *affinity{};
	::std::size_t grain{};
	::std::size_t numa_node{static_cast<::std::size_t>(-1)};
	bool force_non_temporal{};
};
} // namespace parallel

namespace manipulators
{
template <typename SchedBind, typename T>
struct basic_parallel_hint
{
	using scheduler_binding_type = SchedBind;
	using operand_type = T;

	[[no_unique_address]] SchedBind sched_bind{};
	T value;
	::fast_io::parallel::io_options options{};

	[[nodiscard]] inline constexpr T &get() & noexcept
	{
		return value;
	}
	[[nodiscard]] inline constexpr T const &get() const & noexcept
	{
		return value;
	}
	[[nodiscard]] inline constexpr T &&get() && noexcept
	{
		return static_cast<T &&>(value);
	}

	/** @brief Mirrors `basic_async`: exposes an owned wrapped transcoder/endpoint for stage composition. */
	friend constexpr T &transcode_stage_owned_operand_define(basic_parallel_hint &hint) noexcept
		requires(!::std::is_lvalue_reference_v<T>)
	{
		return hint.value;
	}
};

} // namespace manipulators

namespace details
{
template <typename U>
inline constexpr bool is_parallel_hint_v = false;

template <typename SchedBind, typename T>
inline constexpr bool is_parallel_hint_v<::fast_io::manipulators::basic_parallel_hint<SchedBind, T>> = true;

template <typename U>
inline constexpr bool is_parallel_descriptor_v = false;

template <typename U>
struct annotation_inner_type
{
	using type = void;
};

template <typename SchedBind, typename T>
struct annotation_inner_type<::fast_io::manipulators::basic_parallel_hint<SchedBind, T>>
{
	using type = T;
};

template <::fast_io::tx::tx_spec Spec, typename Handle>
struct annotation_inner_type<::fast_io::details::basic_tx_endpoint<Spec, Handle>>
{
	using type = Handle;
};

/** @brief Extension point specialized by semantic composite nodes (`pack_t`, `scan_pack_t`, `width_*`, `condition`, `scan_condition`). */
template <typename U>
struct parallel_intent_container_probe
{
	static inline constexpr bool value = false;
};

template <typename U>
consteval bool contains_parallel_intent() noexcept
{
	using clean_t = ::std::remove_cvref_t<U>;
	if constexpr (is_parallel_hint_v<clean_t> || is_parallel_descriptor_v<clean_t>)
	{
		return true;
	}
	else if constexpr (parallel_intent_container_probe<clean_t>::value)
	{
		return true;
	}
	else if constexpr (requires { typename clean_t::decorated_stream_type; })
	{
		return contains_parallel_intent<typename clean_t::decorated_stream_type>();
	}
	else if constexpr (requires { typename clean_t::buffered_stream_type; })
	{
		return contains_parallel_intent<typename clean_t::buffered_stream_type>();
	}
	else
	{
		using inner_t = typename annotation_inner_type<clean_t>::type;
		if constexpr (!::std::is_void_v<inner_t>)
		{
			return contains_parallel_intent<inner_t>();
		}
		else
		{
			return false;
		}
	}
}
template <typename... Args>
concept has_parallel_intent = (contains_parallel_intent<Args>() || ...);
} // namespace details

namespace parallel
{
template <typename T>
concept annotated_operand = ::fast_io::details::is_parallel_hint_v<::std::remove_cvref_t<T>>;
} // namespace parallel

/** @brief Fixed input-to-output unit block ratio for random-access / counter-seekable transcoders (`B_in == 0` => pure generator). */
struct transcode_block_ratio
{
	::std::size_t from_units{};
	::std::size_t to_units{};
};

/**
 * @brief Concept: Counter-seekable / bijective block transcoder (`aes_ctr`, `base64_encode`, `base64_decode`, `UTF-32`, `EBCDIC`, `Latin1->UTF16/32`).
 * @details Enables zero-scratch, zero-prefix-sum parallel transcoding directly into disjoint destination offsets!
 */
template <typename Engine>
concept region_block_transcoder = requires(::std::remove_cvref_t<Engine> const &eng) {
	typename ::std::remove_cvref_t<Engine>::from_value_type;
	typename ::std::remove_cvref_t<Engine>::to_value_type;
	{ transcode_region_block_sizes_define(::fast_io::io_reserve_type<char, ::std::remove_cvref_t<Engine>>) } noexcept
		-> ::std::same_as<transcode_block_ratio>;
	requires(transcode_region_block_sizes_define(::fast_io::io_reserve_type<char, ::std::remove_cvref_t<Engine>>).to_units != 0u);
	{
		transcode_at_block_define(
			eng,
			::std::uint_least64_t{0u},
			static_cast<typename ::std::remove_cvref_t<Engine>::from_value_type const *>(nullptr),
			static_cast<typename ::std::remove_cvref_t<Engine>::from_value_type const *>(nullptr),
			static_cast<typename ::std::remove_cvref_t<Engine>::to_value_type *>(nullptr),
			static_cast<typename ::std::remove_cvref_t<Engine>::to_value_type *>(nullptr))
	} -> ::std::same_as<typename ::std::remove_cvref_t<Engine>::to_value_type *>;
};

/**
 * @brief Concept: Self-synchronizing variable-width stream transcoder (`utf_wire`, `utf8_gbk_engine`, `legacy_wire`, `basic_eol`).
 * @details Advances an approximate shard cut in O(1) units to an exact scalar/delimiter synchronization boundary!
 */
template <typename Engine>
concept boundary_synchronizable_transcoder = requires(::std::remove_cvref_t<Engine> const &eng) {
	typename ::std::remove_cvref_t<Engine>::from_value_type;
	typename ::std::remove_cvref_t<Engine>::to_value_type;
	{
		transcode_sync_boundary_define(
			eng,
			static_cast<typename ::std::remove_cvref_t<Engine>::from_value_type const *>(nullptr),
			static_cast<typename ::std::remove_cvref_t<Engine>::from_value_type const *>(nullptr),
			::std::size_t{0u})
	} noexcept -> ::std::same_as<::std::size_t>;
	{
		transcode_max_expansion_define(
			::fast_io::io_reserve_type<char, ::std::remove_cvref_t<Engine>>, ::std::size_t{1u})
	} noexcept -> ::std::same_as<::std::size_t>;
	{ transcode_fresh_engine_define(eng) } noexcept -> ::std::same_as<::std::remove_cvref_t<Engine>>;
};

/**
 * @brief Concept: Two-pass exact-length direct-write transcoder (`UTF-8 -> UTF-16`, `UTF-16 -> UTF-8`).
 * @details Pass 1 validates each shard in SIMD and counts exact output bytes; Pass 2 emits directly into
 *          disjoint destination slices with ZERO temporary slabs and ZERO `memcpy`!
 */
template <typename Engine>
concept exact_two_pass_transcoder =
	boundary_synchronizable_transcoder<Engine> &&
	requires(::std::remove_cvref_t<Engine> const &eng,
			 typename ::std::remove_cvref_t<Engine>::from_value_type const *f,
			 ::std::byte *dst, ::std::size_t &out_bytes) {
		{ transcode_count_output_bytes_define(eng, f, f, out_bytes) } noexcept -> ::std::same_as<bool>;
		{ transcode_validated_emit_bytes_define(eng, f, f, dst) } noexcept;
	};

namespace parallel
{
/**
 * @brief Concept: Output sink natively absorbing contiguous byte spans in parallel (`as_file(blake3_context)` Merkle tree).
 */
template <typename S, typename Out>
concept absorbable_sink =
	scheduler<S> &&
	requires(S &sched, Out &out, ::std::byte const *p) {
		parallel_write_all_bytes_define(sched, out, p, p);
	};

/**
 * @brief Concept: Output sink fusing a `region_block_transcoder` directly into L1D-resident parallel absorption
 *        (`itranscoder[aes_ctr] -> as_file(blake3_context)` with ZERO intermediate DRAM writes!).
 */
template <typename S, typename Engine, typename Out>
concept transcode_absorbable_sink =
	scheduler<S> &&
	region_block_transcoder<Engine> &&
	requires(S &sched, Engine &eng,
			 typename ::std::remove_cvref_t<Engine>::from_value_type const *f,
			 Out &out, io_options const &opts) {
		{ parallel_absorb_region_transcode_define(sched, eng, f, ::std::size_t{0u}, out, opts) }
		-> ::std::same_as<::std::size_t>;
	};

} // namespace parallel

namespace details
{
template <typename T>
inline constexpr bool is_simd_sortable_scalar_v =
	(!::std::is_const_v<T> && !::std::is_volatile_v<T>) &&
	((::std::integral<T> && !::std::same_as<T, bool> && (sizeof(T) == 1u || sizeof(T) == 2u || sizeof(T) == 4u || sizeof(T) == 8u)) ||
	 (::std::floating_point<T> && (sizeof(T) == 4u || sizeof(T) == 8u) && ::std::numeric_limits<T>::is_iec559));
} // namespace details

/**
 * @brief Concept: Scalar numeric value supporting order-preserving bijection for multi-ISA SIMD `vqsort` & `simd_timsort`.
 */
template <typename T>
concept simd_sortable_value = ::fast_io::details::is_simd_sortable_scalar_v<T>;

namespace parallel
{
/**
 * @brief Concept: Pluggable parallel execution backend token or scheduler (`fast_io_parallel`, `tbb_parallel`, `omp_parallel`, custom CPO).
 */
template <typename B>
concept backend = scheduler<B>;
} // namespace parallel

namespace details
{
template <typename B>
inline constexpr bool is_native_default_parallel_backend_v = false;
} // namespace details

namespace manipulators
{
/** @brief In-call / global backend switch marker `mnp::parallel_enter(backend)` / `mnp::parallel_global_enter(backend)`. */
template <typename BackendPtr, bool PersistGlobal = false>
struct basic_parallel_enter_marker
{
	using manip_tag = manip_tag_t;
	static inline constexpr bool persist_global{PersistGlobal};
	static inline constexpr bool resets_native_default{
		::fast_io::details::is_native_default_parallel_backend_v<::std::remove_cvref_t<::std::remove_pointer_t<BackendPtr>>>};
	BackendPtr backend_ptr{};
};
} // namespace manipulators

namespace details
{
template <typename U>
inline constexpr bool is_parallel_enter_marker_v = false;

template <typename BackendPtr, bool PersistGlobal>
inline constexpr bool is_parallel_enter_marker_v<::fast_io::manipulators::basic_parallel_enter_marker<BackendPtr, PersistGlobal>> = true;

template <typename BackendPtr, bool PersistGlobal>
inline constexpr bool is_parallel_descriptor_v<::fast_io::manipulators::basic_parallel_enter_marker<BackendPtr, PersistGlobal>> = true;
} // namespace details

template <::std::integral char_type, typename BackendPtr, bool PersistGlobal>
inline constexpr ::std::size_t print_reserve_size(
	io_reserve_type_t<char_type, ::fast_io::manipulators::basic_parallel_enter_marker<BackendPtr, PersistGlobal>>) noexcept
{
	return 0u;
}

template <::std::integral char_type, typename BackendPtr, bool PersistGlobal>
inline constexpr char_type *print_reserve_define(
	io_reserve_type_t<char_type, ::fast_io::manipulators::basic_parallel_enter_marker<BackendPtr, PersistGlobal>>,
	char_type *iter, ::fast_io::manipulators::basic_parallel_enter_marker<BackendPtr, PersistGlobal>) noexcept
{
	return iter;
}

/**
 * @brief Concept: Seekable region-sequence byte generator (`mnp::blake3_xof`, `mnp::aes_ctr_stream`).
 */
template <typename Gen>
concept region_sequence_source = requires(::std::remove_cvref_t<Gen> const &gen, ::std::uint_least64_t off, ::std::byte *p) {
	{ region_sequence_size_define(gen) } noexcept -> ::std::same_as<::std::size_t>;
	{ region_sequence_read_at_define(gen, off, p, p) } noexcept;
};

namespace parallel
{
using ::fast_io::operations::cache_numa_topology;
using ::fast_io::operations::parallel_for;
using ::fast_io::operations::parallel_for_cpo;
using ::fast_io::operations::parallel_reduce;
using ::fast_io::operations::parallel_reduce_cpo;
using ::fast_io::operations::parallel_submit;
using ::fast_io::operations::parallel_wait;
using ::fast_io::operations::scheduler_concurrency;
using ::fast_io::operations::scheduler_is_single_threaded;
using ::fast_io::operations::scheduler_worker_index;
} // namespace parallel

namespace manipulators
{
template <typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<::fast_io::parallel::default_scheduler_tag, T> parallel(T &&value) noexcept
{
	return {{}, static_cast<T &&>(value), {}};
}

template <::fast_io::parallel::scheduler S, typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<S *, T> parallel(S &sched, T &&value) noexcept
{
	return {__builtin_addressof(sched), static_cast<T &&>(value), {}};
}

/** @brief Argument-stream backend switcher `mnp::parallel_enter(backend)`: routes subsequent items in the call to `backend`. */
template <::fast_io::parallel::backend B>
[[nodiscard]] inline constexpr basic_parallel_enter_marker<B *, false> parallel_enter(B &backend) noexcept
{
	return {__builtin_addressof(backend)};
}

/** @brief Global persistent backend switcher `mnp::parallel_global_enter(backend)`: switches global default AND active call to `backend`. */
template <::fast_io::parallel::backend B>
[[nodiscard]] inline constexpr basic_parallel_enter_marker<B *, true> parallel_global_enter(B &backend) noexcept
{
	return {__builtin_addressof(backend)};
}

template <typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<::fast_io::parallel::default_scheduler_tag, T> parallel_static(
	T &&value, ::std::size_t grain = 0u) noexcept
{
	return {{}, static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::static_balanced, nullptr, grain, static_cast<::std::size_t>(-1), false}};
}

template <::fast_io::parallel::scheduler S, typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<S *, T> parallel_static(
	S &sched, T &&value, ::std::size_t grain = 0u) noexcept
{
	return {__builtin_addressof(sched), static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::static_balanced, nullptr, grain, static_cast<::std::size_t>(-1), false}};
}

template <typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<::fast_io::parallel::default_scheduler_tag, T> parallel_affinity(
	::fast_io::parallel::affinity_partitioner &part, T &&value, ::std::size_t grain = 0u) noexcept
{
	return {{}, static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::numa_affinity, __builtin_addressof(part), grain, static_cast<::std::size_t>(-1), false}};
}

template <::fast_io::parallel::scheduler S, typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<S *, T> parallel_affinity(
	S &sched, ::fast_io::parallel::affinity_partitioner &part, T &&value, ::std::size_t grain = 0u) noexcept
{
	return {__builtin_addressof(sched), static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::numa_affinity, __builtin_addressof(part), grain, static_cast<::std::size_t>(-1), false}};
}

template <typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<::fast_io::parallel::default_scheduler_tag, T> parallel_numa(
	::std::size_t numa_node, T &&value) noexcept
{
	return {{}, static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::numa_affinity, nullptr, 0u, numa_node, false}};
}

template <::fast_io::parallel::scheduler S, typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<S *, T> parallel_numa(
	S &sched, ::std::size_t numa_node, T &&value) noexcept
{
	return {__builtin_addressof(sched), static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::numa_affinity, nullptr, 0u, numa_node, false}};
}

template <typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<::fast_io::parallel::default_scheduler_tag, T> parallel_streaming(
	T &&value, ::std::size_t grain = 0u) noexcept
{
	return {{}, static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::work_stealing, nullptr, grain, static_cast<::std::size_t>(-1), true}};
}

template <::fast_io::parallel::scheduler S, typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<S *, T> parallel_streaming(
	S &sched, T &&value, ::std::size_t grain = 0u) noexcept
{
	return {__builtin_addressof(sched), static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::work_stealing, nullptr, grain, static_cast<::std::size_t>(-1), true}};
}

template <typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<::fast_io::parallel::default_scheduler_tag, T> parallel_grained(
	::std::size_t grain, T &&value) noexcept
{
	return {{}, static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::work_stealing, nullptr, grain, static_cast<::std::size_t>(-1), false}};
}

template <::fast_io::parallel::scheduler S, typename T>
	requires(!::fast_io::parallel::annotated_operand<T>)
[[nodiscard]] inline constexpr basic_parallel_hint<S *, T> parallel_grained(
	S &sched, ::std::size_t grain, T &&value) noexcept
{
	return {__builtin_addressof(sched), static_cast<T &&>(value), {::fast_io::parallel::schedule_kind::work_stealing, nullptr, grain, static_cast<::std::size_t>(-1), false}};
}

} // namespace manipulators

} // namespace fast_io
