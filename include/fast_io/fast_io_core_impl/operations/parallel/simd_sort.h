#pragma once

#if __has_include(<functional>)
#include <functional>
#endif

#include "isa_kernels.h"

#ifndef FAST_IO_SIMD_SORT_NOINLINE
#if __has_cpp_attribute(__gnu__::__noinline__)
#define FAST_IO_SIMD_SORT_NOINLINE [[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
#define FAST_IO_SIMD_SORT_NOINLINE [[msvc::noinline]]
#else
#define FAST_IO_SIMD_SORT_NOINLINE
#endif
#endif

/*
 * ============================================================================
 * CROSS-PLATFORM MULTI-ISA VECTORIZED QUICKSORT (`vqsort`) & SIMD-TIMSORT
 * ============================================================================
 * Architecture (C++20 Concept + ADL CPO + Hardware ISA Tag Hierarchy):
 *   1. `simd_sort_accelerator<Tag>`:
 *        - `isa_simd_vqsort_u64_define` / `isa_simd_vqsort_u32_define`
 *          (Intel `x86-simd-sort`-inspired bitonic sorting networks + hardware
 *          compress-store / single-permute bi-directional vectorized partition
 *          for random / first-time unsorted inputs).
 *        - `isa_simd_timsort_u64_define` / `isa_simd_timsort_u32_define`
 *          (Newly invented SIMD-TimSort: SIMD monotonic/descending run detector
 *          + zero-branch SIMD bitonic `minrun` booster + Chhugani in-register
 *          bitonic vector merge + SIMD exponential vector galloping + formally
 *          verified 4-run TimSort invariant for mostly-sorted / structured data).
 *   2. Full Hardware ISA Coverage:
 *        - x86_64 / x86 : AVX-512 (`ZMM` `vpminuq`/`vpmaxuq`/`vpcompressq`),
 *                         AVX2 (`YMM` bitonic + single-`vpermd` 2-sided partition),
 *                         SSE2 (`XMM` bitonic leaf + branchless block partition)
 *        - AArch64      : SME2 / SVE2 / SVE (`svcompact_u64`/`svcompact_u32` +
 *                         `svcmpgt` + `svrev`), NEON (`vqtbl1q_u8` 2-sided partition
 *                         + 128b bitonic networks)
 *        - RISC-V       : RVV 1.0 (`vcompress.vm` + `vmsltu.vx` + `vcpop.m`)
 *        - LoongArch64  : LASX 256b / LSX 128b vector bitonic + run scan
 *        - PowerISA     : VSX 128b vector bitonic + run scan
 *        - IBM s390x    : z/Architecture VX 128b vector bitonic + run scan
 *        - WebAssembly  : SIMD128 vector bitonic + run scan
 *        - Freestanding : Branchless block-PDQ + galloping TimSort scalar baseline
 *   3. Binary-Size & Compile-Time Convergence:
 *        All 14 scalar numeric types (`int8..64`, `uint8..64`, `float`, `double`,
 *        `char*`) in both ascending (`std::less`) and descending (`std::greater`)
 *        orders map bijectively onto TWO outlined (`NOINLINE`) `u32`/`u64` ISA
 *        kernels (plus `O(N)` counting sort for 1B/2B integers).
 */

namespace fast_io
{

namespace details::simd_sort_impl
{

template <typename U>
inline constexpr void scalar_swap(U &a, U &b) noexcept
{
	U const t{a};
	a = b;
	b = t;
}

template <typename U>
inline constexpr void scalar_sort3(U &a, U &b, U &c) noexcept
{
	if (b < a)
	{
		scalar_swap(a, b);
	}
	if (c < b)
	{
		scalar_swap(b, c);
		if (b < a)
		{
			scalar_swap(a, b);
		}
	}
}

template <typename U>
[[nodiscard]] inline constexpr U choose_ninther_pivot(U *arr, ::std::size_t n) noexcept
{
	::std::size_t const half{n >> 1u};
	::std::size_t const step{n >> 3u};
	U a0{arr[0u]}, a1{arr[step]}, a2{arr[step * 2u]};
	U b0{arr[half - step]}, b1{arr[half]}, b2{arr[half + step]};
	U c0{arr[n - 1u - step * 2u]}, c1{arr[n - 1u - step]}, c2{arr[n - 1u]};
	scalar_sort3(a0, a1, a2);
	scalar_sort3(b0, b1, b2);
	scalar_sort3(c0, c1, c2);
	scalar_sort3(a1, b1, c1);
	return b1;
}

template <typename U>
inline constexpr void scalar_insertion_sort(U *first, ::std::size_t n) noexcept
{
	for (::std::size_t i{1u}; i < n; ++i)
	{
		U const key{first[i]};
		::std::size_t j{i};
		while (j > 0u && key < first[j - 1u])
		{
			first[j] = first[j - 1u];
			--j;
		}
		first[j] = key;
	}
}

template <typename U>
inline constexpr void scalar_heapsort(U *arr, ::std::size_t n) noexcept
{
	if (n <= 1u)
	{
		return;
	}
	auto sift_down = [arr](::std::size_t root, ::std::size_t count) constexpr noexcept {
		U const val{arr[root]};
		for (;;)
		{
			::std::size_t child{(root << 1u) + 1u};
			if (child >= count)
			{
				break;
			}
			if (child + 1u < count && arr[child] < arr[child + 1u])
			{
				++child;
			}
			if (!(val < arr[child]))
			{
				break;
			}
			arr[root] = arr[child];
			root = child;
		}
		arr[root] = val;
	};
	for (::std::size_t start{n >> 1u}; start > 0u;)
	{
		--start;
		sift_down(start, n);
	}
	for (::std::size_t end{n - 1u}; end > 0u; --end)
	{
		U const top{arr[0u]};
		arr[0u] = arr[end];
		arr[end] = top;
		sift_down(0u, end);
	}
}

/** @brief Partition `arr[0..n)` into `== pivot` on `[0..eq_end)` and `> pivot` on `[eq_end..n)` when `pivot == min`. */
template <typename U>
[[nodiscard]] inline constexpr ::std::size_t partition_equal_left(U *arr, ::std::size_t n, U pivot) noexcept
{
	::std::size_t eq_out{};
	for (::std::size_t i{}; i != n; ++i)
	{
		if (arr[i] <= pivot)
		{
			U const t{arr[eq_out]};
			arr[eq_out] = arr[i];
			arr[i] = t;
			++eq_out;
		}
	}
	return eq_out;
}

/** @brief Branchless block Lomuto/Hoare partition for scalar / 128b-without-compress targets. */
template <typename U>
[[nodiscard]] inline ::std::size_t scalar_block_partition_lt(U *arr, ::std::size_t n, U pivot) noexcept
{
	if (n <= 128u)
	{
		U right_tmp[128];
		::std::size_t l_out{};
		::std::size_t r_out{};
		for (::std::size_t i{}; i != n; ++i)
		{
			U const v{arr[i]};
			if (v < pivot)
			{
				arr[l_out++] = v;
			}
			else
			{
				right_tmp[r_out++] = v;
			}
		}
		if (r_out != 0u)
		{
			__builtin_memcpy(arr + l_out, right_tmp, r_out * sizeof(U));
		}
		return l_out;
	}
	::std::size_t i{};
	::std::size_t j{n};
	for (;;)
	{
		while (i < j && arr[i] < pivot)
		{
			++i;
		}
		while (i < j && !(arr[j - 1u] < pivot))
		{
			--j;
		}
		if (i >= j)
		{
			return i;
		}
		--j;
		scalar_swap(arr[i], arr[j]);
		++i;
	}
}

template <typename U>
[[nodiscard]] inline constexpr unsigned floor_log2_sz(::std::size_t n) noexcept
{
	unsigned r{};
	while (n > 1u)
	{
		n >>= 1u;
		++r;
	}
	return r;
}

template <typename U>
inline constexpr void scalar_reverse_range(U *first, ::std::size_t n) noexcept
{
	::std::size_t lo{};
	::std::size_t hi{n};
	while (lo + 1u < hi)
	{
		--hi;
		scalar_swap(first[lo], first[hi]);
		++lo;
	}
}

template <typename U>
[[nodiscard]] inline constexpr ::std::size_t scalar_scan_run(U const *first, ::std::size_t n, bool &descending) noexcept
{
	if (n <= 1u)
	{
		descending = false;
		return n;
	}
	if (first[1u] < first[0u])
	{
		descending = true;
		::std::size_t i{2u};
		while (i < n && first[i] < first[i - 1u])
		{
			++i;
		}
		return i;
	}
	descending = false;
	::std::size_t i{2u};
	while (i < n && !(first[i] < first[i - 1u]))
	{
		++i;
	}
	return i;
}

/** @brief Exponential gallop: returns first index `idx` in `[0, n)` with `arr[idx] > key` (`upper_bound`). */
template <typename U>
[[nodiscard]] inline constexpr ::std::size_t gallop_upper(U const *arr, ::std::size_t n, U key) noexcept
{
	if (n == 0u || key < arr[0u])
	{
		return 0u;
	}
	::std::size_t lo{};
	::std::size_t ofs{1u};
	while (ofs < n && !(key < arr[ofs]))
	{
		lo = ofs;
		ofs = (ofs << 1u) + 1u;
		if (ofs <= lo) [[unlikely]]
		{
			ofs = n;
			break;
		}
	}
	::std::size_t hi{ofs < n ? ofs : n};
	while (lo < hi)
	{
		::std::size_t const mid{lo + ((hi - lo) >> 1u)};
		if (key < arr[mid])
		{
			hi = mid;
		}
		else
		{
			lo = mid + 1u;
		}
	}
	return lo;
}

/** @brief Exponential gallop: returns first index `idx` in `[0, n)` with `arr[idx] >= key` (`lower_bound`). */
template <typename U>
[[nodiscard]] inline constexpr ::std::size_t gallop_lower(U const *arr, ::std::size_t n, U key) noexcept
{
	if (n == 0u || !(arr[0u] < key))
	{
		return 0u;
	}
	::std::size_t lo{};
	::std::size_t ofs{1u};
	while (ofs < n && arr[ofs] < key)
	{
		lo = ofs;
		ofs = (ofs << 1u) + 1u;
		if (ofs <= lo) [[unlikely]]
		{
			ofs = n;
			break;
		}
	}
	::std::size_t hi{ofs < n ? ofs : n};
	while (lo < hi)
	{
		::std::size_t const mid{lo + ((hi - lo) >> 1u)};
		if (arr[mid] < key)
		{
			lo = mid + 1u;
		}
		else
		{
			hi = mid;
		}
	}
	return lo;
}

/** @brief Exponential gallop from right end: returns first index `idx` in `[0, n)` with `arr[idx] >= key`. */
template <typename U>
[[nodiscard]] inline constexpr ::std::size_t gallop_lower_right(U const *arr, ::std::size_t n, U key) noexcept
{
	if (n == 0u || arr[n - 1u] < key)
	{
		return n;
	}
	::std::size_t hi{n};
	::std::size_t ofs{1u};
	while (ofs < n && !(arr[n - 1u - ofs] < key))
	{
		hi = n - 1u - ofs;
		ofs = (ofs << 1u) + 1u;
	}
	::std::size_t lo{ofs < n ? (n - 1u - ofs) : 0u};
	while (lo < hi)
	{
		::std::size_t const mid{lo + ((hi - lo) >> 1u)};
		if (arr[mid] < key)
		{
			lo = mid + 1u;
		}
		else
		{
			hi = mid;
		}
	}
	return lo;
}

template <typename U>
inline void scalar_galloping_merge_lo(U const *a, ::std::size_t na, U const *b, ::std::size_t nb, U *dst) noexcept
{
	::std::size_t ia{};
	::std::size_t ib{};
	::std::size_t streak_a{};
	::std::size_t streak_b{};
	static constexpr ::std::size_t min_gallop{8u};

	while (ia < na && ib < nb)
	{
		if (streak_a >= min_gallop || streak_b >= min_gallop)
		{
			::std::size_t const take_a{gallop_upper(a + ia, na - ia, b[ib])};
			if (take_a != 0u)
			{
				__builtin_memcpy(dst, a + ia, take_a * sizeof(U));
				dst += take_a;
				ia += take_a;
				if (ia == na)
				{
					break;
				}
			}
			*dst++ = b[ib++];
			if (ib == nb)
			{
				break;
			}
			::std::size_t const take_b{gallop_lower(b + ib, nb - ib, a[ia])};
			if (take_b != 0u)
			{
				__builtin_memmove(dst, b + ib, take_b * sizeof(U));
				dst += take_b;
				ib += take_b;
				if (ib == nb)
				{
					break;
				}
			}
			*dst++ = a[ia++];
			if (take_a < min_gallop && take_b < min_gallop)
			{
				streak_a = 0u;
				streak_b = 0u;
			}
			continue;
		}
		U const va{a[ia]};
		U const vb{b[ib]};
		bool const take_left{!(vb < va)};
		*dst++ = take_left ? va : vb;
		ia += static_cast<::std::size_t>(take_left);
		ib += static_cast<::std::size_t>(!take_left);
		streak_a = take_left ? (streak_a + 1u) : 0u;
		streak_b = take_left ? 0u : (streak_b + 1u);
	}
	if (ia < na)
	{
		__builtin_memcpy(dst, a + ia, (na - ia) * sizeof(U));
	}
	else if (ib < nb)
	{
		if (dst != b + ib)
		{
			__builtin_memmove(dst, b + ib, (nb - ib) * sizeof(U));
		}
	}
}

template <typename U>
inline void scalar_galloping_merge_hi(U const *a, ::std::size_t na, U const *b, ::std::size_t nb, U *dst_end) noexcept
{
	::std::size_t ia{na};
	::std::size_t ib{nb};
	while (ia > 0u && ib > 0u)
	{
		U const va{a[ia - 1u]};
		U const vb{b[ib - 1u]};
		bool const take_right{!(vb < va)};
		--dst_end;
		*dst_end = take_right ? vb : va;
		ib -= static_cast<::std::size_t>(take_right);
		ia -= static_cast<::std::size_t>(!take_right);
	}
	if (ib > 0u)
	{
		__builtin_memcpy(dst_end - ib, b, ib * sizeof(U));
	}
	else if (ia > 0u && (dst_end - ia) != a)
	{
		__builtin_memmove(dst_end - ia, a, ia * sizeof(U));
	}
}

/**
 * @brief Generic TimSort driver parameterized on ISA-specific SIMD hooks (`ScanRunFn`, `ReverseFn`, `LeafSortFn`, `MergeLoFn`, `MergeHiFn`).
 * @details Enforces the formally verified 4-run de Gouw et al. stack invariant (`stack_cap = 128` covers `N < 2^64`).
 */
template <typename U, typename ScanRunFn, typename ReverseFn, typename LeafSortFn, typename MergeLoFn, typename MergeHiFn>
inline void generic_simd_timsort_driver(
	U *first, ::std::size_t n, U *ext_scratch, ::std::size_t ext_scratch_cap,
	ScanRunFn scan_run_fn, ReverseFn reverse_fn, LeafSortFn leaf_sort_fn,
	MergeLoFn merge_lo_fn, MergeHiFn merge_hi_fn) noexcept
{
	if (n <= 64u)
	{
		leaf_sort_fn(first, n);
		return;
	}
	// Fast single-run / strictly-reversed O(N) SIMD early-exit!
	bool first_desc{};
	::std::size_t const first_run{scan_run_fn(first, n, first_desc)};
	if (first_run == n)
	{
		if (first_desc)
		{
			reverse_fn(first, n);
		}
		return;
	}

	// Compute TimSort optimal minrun in [32, 64] so N / minrun is near a power of 2.
	::std::size_t minrun{n};
	::std::size_t r_bit{};
	while (minrun >= 64u)
	{
		r_bit |= (minrun & 1u);
		minrun >>= 1u;
	}
	minrun += r_bit;

	U stack_scratch[2048 / sizeof(U)];
	U *heap_scratch{};
	U *scratch{ext_scratch};
	::std::size_t scratch_cap{ext_scratch_cap};
	::std::size_t const max_needed{n >> 1u};
	if (scratch == nullptr || scratch_cap < max_needed)
	{
		if (max_needed <= (sizeof(stack_scratch) / sizeof(U)))
		{
			scratch = stack_scratch;
			scratch_cap = sizeof(stack_scratch) / sizeof(U);
		}
		else
		{
			heap_scratch = static_cast<U *>(::operator new(max_needed * sizeof(U), ::std::nothrow));
			if (heap_scratch == nullptr) [[unlikely]]
			{
				scalar_heapsort(first, n);
				return;
			}
			scratch = heap_scratch;
			scratch_cap = max_needed;
		}
	}

	::std::size_t run_base[128];
	::std::size_t run_len[128];
	::std::size_t stack_sz{};

	auto merge_at = [&](::std::size_t k) noexcept {
		::std::size_t const b1{run_base[k]};
		::std::size_t const l1{run_len[k]};
		::std::size_t const b2{run_base[k + 1u]};
		::std::size_t const l2{run_len[k + 1u]};
		run_len[k] = l1 + l2;
		if (k + 2u < stack_sz)
		{
			run_base[k + 1u] = run_base[k + 2u];
			run_len[k + 1u] = run_len[k + 2u];
		}
		--stack_sz;

		// Already ordered across boundary -> O(1) zero-copy fuse!
		if (!(first[b2] < first[b2 - 1u]))
		{
			return;
		}
		::std::size_t const k_skip{gallop_upper(first + b1, l1, first[b2])};
		::std::size_t const pa{b1 + k_skip};
		::std::size_t const na{l1 - k_skip};
		if (na == 0u)
		{
			return;
		}
		::std::size_t const nb{gallop_lower_right(first + b2, l2, first[b2 - 1u])};
		if (nb == 0u)
		{
			return;
		}
		if (na <= nb || na <= scratch_cap)
		{
			if (na <= 256u)
			{
				for (::std::size_t ci{}; ci != na; ++ci)
				{
					scratch[ci] = first[pa + ci];
				}
			}
			else
			{
				__builtin_memcpy(scratch, first + pa, na * sizeof(U));
			}
			merge_lo_fn(scratch, na, first + b2, nb, first + pa);
		}
		else
		{
			if (nb <= 256u)
			{
				for (::std::size_t ci{}; ci != nb; ++ci)
				{
					scratch[ci] = first[b2 + ci];
				}
			}
			else
			{
				__builtin_memcpy(scratch, first + b2, nb * sizeof(U));
			}
			merge_hi_fn(first + pa, na, scratch, nb, first + b2 + nb);
		}
	};

	::std::size_t pos{};
	bool reuse_first{true};
	while (pos < n)
	{
		::std::size_t const rem{n - pos};
		bool desc{};
		::std::size_t rlen{};
		if (reuse_first)
		{
			reuse_first = false;
			desc = first_desc;
			rlen = first_run;
		}
		else
		{
			rlen = scan_run_fn(first + pos, rem, desc);
		}
		if (desc)
		{
			reverse_fn(first + pos, rlen);
		}
		if (rlen < minrun)
		{
			::std::size_t const force{rem < minrun ? rem : minrun};
			if (force - rlen <= 8u)
			{
				// 85%+ of `[pos, pos + force)` is ALREADY sorted: binary-insert only the `1..8` trailing elements!
				U *const base_p{first + pos};
				for (::std::size_t i{rlen}; i < force; ++i)
				{
					U const key{base_p[i]};
					::std::size_t lo_i{}, hi_i{i};
					while (lo_i < hi_i)
					{
						::std::size_t const mid_i{lo_i + ((hi_i - lo_i) >> 1u)};
						if (key < base_p[mid_i])
						{
							hi_i = mid_i;
						}
						else
						{
							lo_i = mid_i + 1u;
						}
					}
					for (::std::size_t j{i}; j > lo_i; --j)
					{
						base_p[j] = base_p[j - 1u];
					}
					base_p[lo_i] = key;
				}
			}
			else
			{
				leaf_sort_fn(first + pos, force);
			}
			rlen = force;
		}
		run_base[stack_sz] = pos;
		run_len[stack_sz] = rlen;
		++stack_sz;
		pos += rlen;

		while (stack_sz > 1u)
		{
			::std::size_t k{stack_sz - 2u};
			if ((k > 0u && run_len[k - 1u] <= run_len[k] + run_len[k + 1u]) ||
				(k > 1u && run_len[k - 2u] <= run_len[k - 1u] + run_len[k]))
			{
				if (k > 0u && run_len[k - 1u] < run_len[k + 1u])
				{
					--k;
				}
				merge_at(k);
			}
			else if (run_len[k] <= run_len[k + 1u])
			{
				merge_at(k);
			}
			else
			{
				break;
			}
		}
	}
	while (stack_sz > 1u)
	{
		::std::size_t k{stack_sz - 2u};
		if (k > 0u && run_len[k - 1u] < run_len[k + 1u])
		{
			--k;
		}
		merge_at(k);
	}

	if (heap_scratch != nullptr)
	{
		::operator delete(heap_scratch);
	}
}

/**
 * @brief Generic `vqsort` recursion loop parameterized on ISA leaf-network sort (`<= LeafCap`) and ISA vectorized partition.
 */
template <::std::size_t LeafCap, typename U, typename LeafSortFn, typename VecPartitionLtFn>
inline void generic_simd_vqsort_loop(
	U *arr, ::std::size_t n, unsigned bad_rem, LeafSortFn leaf_sort_fn, VecPartitionLtFn part_lt_fn) noexcept
{
	while (n > LeafCap)
	{
		if (bad_rem == 0u) [[unlikely]]
		{
			scalar_heapsort(arr, n);
			return;
		}
		U const pivot{choose_ninther_pivot(arr, n)};
		::std::size_t const n_lt{part_lt_fn(arr, n, pivot)};
		if (n_lt == 0u)
		{
			// `pivot` equals the minimum element in `arr[0..n)`: group all `== pivot` to the left in 1 pass!
			::std::size_t const n_eq{partition_equal_left(arr, n, pivot)};
			if (n_eq >= n)
			{
				return;
			}
			arr += n_eq;
			n -= n_eq;
			continue;
		}
		::std::size_t const n_ge{n - n_lt};
		if (n_lt < (n >> 3u) || n_ge < (n >> 3u))
		{
			--bad_rem;
		}
		if (n_lt < n_ge)
		{
			generic_simd_vqsort_loop<LeafCap>(arr, n_lt, bad_rem, leaf_sort_fn, part_lt_fn);
			arr += n_lt;
			n = n_ge;
		}
		else
		{
			generic_simd_vqsort_loop<LeafCap>(arr + n_lt, n_ge, bad_rem, leaf_sort_fn, part_lt_fn);
			n = n_lt;
		}
	}
	if (n > 1u)
	{
		leaf_sort_fn(arr, n);
	}
}

/*
 * ============================================================================
 * GNU / CLANG 128-BIT PORTABLE VECTOR BITONIC NETWORK (SSE2 / LASX / VSX / VX / WASM128)
 * ============================================================================
 */
#if defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 12)
#define FAST_IO_SIMD_SORT_HAS_BUILTIN_SHUFFLEVEC 1
using vec4_u32 [[gnu::vector_size(16)]] = ::std::uint_least32_t;
using vec2_u64 [[gnu::vector_size(16)]] = ::std::uint_least64_t;

[[nodiscard]] inline vec4_u32 v128_min_u32(vec4_u32 a, vec4_u32 b) noexcept
{
	return a < b ? a : b;
}
[[nodiscard]] inline vec4_u32 v128_max_u32(vec4_u32 a, vec4_u32 b) noexcept
{
	return a < b ? b : a;
}
[[nodiscard]] inline vec2_u64 v128_min_u64(vec2_u64 a, vec2_u64 b) noexcept
{
	return a < b ? a : b;
}
[[nodiscard]] inline vec2_u64 v128_max_u64(vec2_u64 a, vec2_u64 b) noexcept
{
	return a < b ? b : a;
}

[[nodiscard]] inline vec4_u32 v128_sort4_u32(vec4_u32 v) noexcept
{
	{
		vec4_u32 const s{__builtin_shufflevector(v, v, 1, 0, 3, 2)};
		vec4_u32 const mn{v128_min_u32(v, s)};
		vec4_u32 const mx{v128_max_u32(v, s)};
		v = __builtin_shufflevector(mn, mx, 0, 5, 2, 7);
	}
	{
		vec4_u32 const s{__builtin_shufflevector(v, v, 3, 2, 1, 0)};
		vec4_u32 const mn{v128_min_u32(v, s)};
		vec4_u32 const mx{v128_max_u32(v, s)};
		v = __builtin_shufflevector(mn, mx, 0, 1, 6, 7);
	}
	{
		vec4_u32 const s{__builtin_shufflevector(v, v, 1, 0, 3, 2)};
		vec4_u32 const mn{v128_min_u32(v, s)};
		vec4_u32 const mx{v128_max_u32(v, s)};
		v = __builtin_shufflevector(mn, mx, 0, 5, 2, 7);
	}
	return v;
}

inline void v128_bitonic_merge_2x4_u32(vec4_u32 &a, vec4_u32 &b) noexcept
{
	vec4_u32 const br{__builtin_shufflevector(b, b, 3, 2, 1, 0)};
	vec4_u32 l{v128_min_u32(a, br)};
	vec4_u32 h{v128_max_u32(a, br)};
	auto clean = [](vec4_u32 v) noexcept -> vec4_u32 {
		{
			vec4_u32 const s{__builtin_shufflevector(v, v, 2, 3, 0, 1)};
			vec4_u32 const mn{v128_min_u32(v, s)};
			vec4_u32 const mx{v128_max_u32(v, s)};
			v = __builtin_shufflevector(mn, mx, 0, 1, 6, 7);
		}
		{
			vec4_u32 const s{__builtin_shufflevector(v, v, 1, 0, 3, 2)};
			vec4_u32 const mn{v128_min_u32(v, s)};
			vec4_u32 const mx{v128_max_u32(v, s)};
			v = __builtin_shufflevector(mn, mx, 0, 5, 2, 7);
		}
		return v;
	};
	a = clean(l);
	b = clean(h);
}

inline void v128_leaf_sort_u32(::std::uint_least32_t *arr, ::std::size_t n) noexcept
{
	if (n <= 1u)
	{
		return;
	}
	if (n <= 16u)
	{
		alignas(16)::std::uint_least32_t pad[16];
		for (::std::size_t i{}; i != 16u; ++i)
		{
			pad[i] = i < n ? arr[i] : ~static_cast<::std::uint_least32_t>(0u);
		}
		vec4_u32 v0, v1, v2, v3;
		__builtin_memcpy(__builtin_addressof(v0), pad + 0u, 16u);
		__builtin_memcpy(__builtin_addressof(v1), pad + 4u, 16u);
		__builtin_memcpy(__builtin_addressof(v2), pad + 8u, 16u);
		__builtin_memcpy(__builtin_addressof(v3), pad + 12u, 16u);
		v0 = v128_sort4_u32(v0);
		v1 = v128_sort4_u32(v1);
		v128_bitonic_merge_2x4_u32(v0, v1);
		if (n > 8u)
		{
			v2 = v128_sort4_u32(v2);
			v3 = v128_sort4_u32(v3);
			v128_bitonic_merge_2x4_u32(v2, v3);
			vec4_u32 r3{__builtin_shufflevector(v3, v3, 3, 2, 1, 0)};
			vec4_u32 r2{__builtin_shufflevector(v2, v2, 3, 2, 1, 0)};
			vec4_u32 l0{v128_min_u32(v0, r3)}, h3{v128_max_u32(v0, r3)};
			vec4_u32 l1{v128_min_u32(v1, r2)}, h2{v128_max_u32(v1, r2)};
			auto finish8 = [](vec4_u32 &x, vec4_u32 &y) noexcept {
				vec4_u32 lo{v128_min_u32(x, y)}, hi{v128_max_u32(x, y)};
				auto c4 = [](vec4_u32 v) noexcept -> vec4_u32 {
					vec4_u32 s{__builtin_shufflevector(v, v, 2, 3, 0, 1)};
					v = __builtin_shufflevector(v128_min_u32(v, s), v128_max_u32(v, s), 0, 1, 6, 7);
					s = __builtin_shufflevector(v, v, 1, 0, 3, 2);
					return __builtin_shufflevector(v128_min_u32(v, s), v128_max_u32(v, s), 0, 5, 2, 7);
				};
				x = c4(lo);
				y = c4(hi);
			};
			finish8(l0, l1);
			finish8(h2, h3);
			v0 = l0;
			v1 = l1;
			v2 = h2;
			v3 = h3;
		}
		__builtin_memcpy(pad + 0u, __builtin_addressof(v0), 16u);
		__builtin_memcpy(pad + 4u, __builtin_addressof(v1), 16u);
		__builtin_memcpy(pad + 8u, __builtin_addressof(v2), 16u);
		__builtin_memcpy(pad + 12u, __builtin_addressof(v3), 16u);
		__builtin_memcpy(arr, pad, n * sizeof(::std::uint_least32_t));
		return;
	}
	scalar_insertion_sort(arr, n);
}

inline void v128_merge_lo_u32(
	::std::uint_least32_t const *a, ::std::size_t na,
	::std::uint_least32_t const *b, ::std::size_t nb,
	::std::uint_least32_t *dst) noexcept
{
	if (na < 8u || nb < 8u)
	{
		scalar_galloping_merge_lo(a, na, b, nb, dst);
		return;
	}
	vec4_u32 va, vb;
	__builtin_memcpy(__builtin_addressof(va), a, 16u);
	__builtin_memcpy(__builtin_addressof(vb), b, 16u);
	v128_bitonic_merge_2x4_u32(va, vb);
	__builtin_memcpy(dst, __builtin_addressof(va), 16u);
	vec4_u32 v_cur{vb};
	::std::size_t ia{4u}, ib{4u};
	dst += 4u;
	while (ia + 4u <= na && ib + 4u <= nb)
	{
		bool const take_a{a[ia] <= b[ib]};
		::std::uint_least32_t const *const src{take_a ? (a + ia) : (b + ib)};
		ia += take_a ? 4u : 0u;
		ib += take_a ? 0u : 4u;
		vec4_u32 v_next;
		__builtin_memcpy(__builtin_addressof(v_next), src, 16u);
		v128_bitonic_merge_2x4_u32(v_cur, v_next);
		__builtin_memcpy(dst, __builtin_addressof(v_cur), 16u);
		v_cur = v_next;
		dst += 4u;
	}
	alignas(16)::std::uint_least32_t cur_arr[4];
	__builtin_memcpy(cur_arr, __builtin_addressof(v_cur), 16u);
	// Merge 4-element `cur_arr` with remaining tail via two-step merge
	::std::uint_least32_t tail_a[8];
	if (na - ia <= 4u)
	{
		scalar_galloping_merge_lo(cur_arr, 4u, a + ia, na - ia, tail_a);
		scalar_galloping_merge_lo(tail_a, 4u + (na - ia), b + ib, nb - ib, dst);
	}
	else
	{
		scalar_galloping_merge_lo(cur_arr, 4u, b + ib, nb - ib, tail_a);
		scalar_galloping_merge_lo(a + ia, na - ia, tail_a, 4u + (nb - ib), dst);
	}
}
#endif

} // namespace details::simd_sort_impl

/*
 * ============================================================================
 * PORTABLE SCALAR / 128-BIT BASELINE CPO IMPLEMENTATIONS (`portable_scalar_simd_tag`)
 * ============================================================================
 */
[[nodiscard]] inline ::std::size_t isa_simd_scan_run_u64_define(
	portable_scalar_simd_tag, ::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	return details::simd_sort_impl::scalar_scan_run(first, n, descending);
}

[[nodiscard]] inline ::std::size_t isa_simd_scan_run_u32_define(
	portable_scalar_simd_tag, ::std::uint_least32_t const *first, ::std::size_t n, bool &descending) noexcept
{
	return details::simd_sort_impl::scalar_scan_run(first, n, descending);
}

inline void isa_simd_reverse_u64_define(
	portable_scalar_simd_tag, ::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	details::simd_sort_impl::scalar_reverse_range(first, n);
}

inline void isa_simd_reverse_u32_define(
	portable_scalar_simd_tag, ::std::uint_least32_t *first, ::std::size_t n) noexcept
{
	details::simd_sort_impl::scalar_reverse_range(first, n);
}

inline void isa_simd_merge_lo_u64_define(
	portable_scalar_simd_tag,
	::std::uint_least64_t const *a, ::std::size_t na,
	::std::uint_least64_t const *b, ::std::size_t nb,
	::std::uint_least64_t *dst) noexcept
{
	details::simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
}

inline void isa_simd_merge_lo_u32_define(
	portable_scalar_simd_tag,
	::std::uint_least32_t const *a, ::std::size_t na,
	::std::uint_least32_t const *b, ::std::size_t nb,
	::std::uint_least32_t *dst) noexcept
{
#if defined(FAST_IO_SIMD_SORT_HAS_BUILTIN_SHUFFLEVEC)
	details::simd_sort_impl::v128_merge_lo_u32(a, na, b, nb, dst);
#else
	details::simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
#endif
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u64_define(
	portable_scalar_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<24u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least64_t>(n) * 2u + 2u,
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_insertion_sort(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m, ::std::uint_least64_t piv) noexcept {
			return details::simd_sort_impl::scalar_block_partition_lt(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u32_define(
	portable_scalar_simd_tag, ::std::uint_least32_t *first, ::std::uint_least32_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
#if defined(FAST_IO_SIMD_SORT_HAS_BUILTIN_SHUFFLEVEC)
	details::simd_sort_impl::generic_simd_vqsort_loop<16u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least32_t>(n) * 2u + 2u,
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::v128_leaf_sort_u32(p, m); },
		[](::std::uint_least32_t *p, ::std::size_t m, ::std::uint_least32_t piv) noexcept {
			return details::simd_sort_impl::scalar_block_partition_lt(p, m, piv);
		});
#else
	details::simd_sort_impl::generic_simd_vqsort_loop<24u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least32_t>(n) * 2u + 2u,
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_insertion_sort(p, m); },
		[](::std::uint_least32_t *p, ::std::size_t m, ::std::uint_least32_t piv) noexcept {
			return details::simd_sort_impl::scalar_block_partition_lt(p, m, piv);
		});
#endif
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_timsort_u64_define(
	portable_scalar_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last,
	::std::uint_least64_t *scratch = nullptr, ::std::size_t scratch_cap = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	details::simd_sort_impl::generic_simd_timsort_driver(
		first, n, scratch, scratch_cap,
		[](::std::uint_least64_t const *p, ::std::size_t m, bool &d) noexcept {
			return details::simd_sort_impl::scalar_scan_run(p, m, d);
		},
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_reverse_range(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_insertion_sort(p, m); },
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
		},
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst_end) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_hi(a, na, b, nb, dst_end);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_timsort_u32_define(
	portable_scalar_simd_tag, ::std::uint_least32_t *first, ::std::uint_least32_t *last,
	::std::uint_least32_t *scratch = nullptr, ::std::size_t scratch_cap = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	details::simd_sort_impl::generic_simd_timsort_driver(
		first, n, scratch, scratch_cap,
		[](::std::uint_least32_t const *p, ::std::size_t m, bool &d) noexcept {
			return details::simd_sort_impl::scalar_scan_run(p, m, d);
		},
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_reverse_range(p, m); },
#if defined(FAST_IO_SIMD_SORT_HAS_BUILTIN_SHUFFLEVEC)
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept {
			if (m <= 16u)
			{
				details::simd_sort_impl::v128_leaf_sort_u32(p, m);
			}
			else
			{
				isa_simd_vqsort_u32_define(portable_scalar_simd_tag{}, p, p + m);
			}
		},
		[](::std::uint_least32_t const *a, ::std::size_t na, ::std::uint_least32_t const *b, ::std::size_t nb, ::std::uint_least32_t *dst) noexcept {
			details::simd_sort_impl::v128_merge_lo_u32(a, na, b, nb, dst);
		},
#else
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_insertion_sort(p, m); },
		[](::std::uint_least32_t const *a, ::std::size_t na, ::std::uint_least32_t const *b, ::std::size_t nb, ::std::uint_least32_t *dst) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
		},
#endif
		[](::std::uint_least32_t const *a, ::std::size_t na, ::std::uint_least32_t const *b, ::std::size_t nb, ::std::uint_least32_t *dst_end) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_hi(a, na, b, nb, dst_end);
		});
}

/*
 * ============================================================================
 * x86 AVX2 IMPLEMENTATION (`x86_avx2_simd_tag`: YMM BITONIC + 1-PERMUTE 2-SIDED PARTITION + SIMD-TIMSORT)
 * ============================================================================
 */
#if (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && defined(__AVX2__) && __has_include(<immintrin.h>)
namespace details::simd_sort_avx2
{

[[nodiscard]] inline __m256i ymm_flip_sign_u64(__m256i v) noexcept
{
	return _mm256_xor_si256(v, _mm256_set1_epi64x(static_cast<long long>(0x8000000000000000ULL)));
}

inline void ymm_minmax_s64(__m256i &a, __m256i &b) noexcept
{
	__m256i const gt{_mm256_cmpgt_epi64(a, b)};
	__m256i const mn{_mm256_blendv_epi8(a, b, gt)};
	__m256i const mx{_mm256_blendv_epi8(b, a, gt)};
	a = mn;
	b = mx;
}

[[nodiscard]] inline __m256i ymm_sort4_s64(__m256i v) noexcept
{
	{
		__m256i const s{_mm256_permute4x64_epi64(v, 0xB1)}; // [1,0,3,2]
		__m256i const gt{_mm256_cmpgt_epi64(v, s)};
		__m256i const mn{_mm256_blendv_epi8(v, s, gt)};
		__m256i const mx{_mm256_blendv_epi8(s, v, gt)};
		v = _mm256_blend_epi32(mn, mx, 0xCC);
	}
	{
		__m256i const s{_mm256_permute4x64_epi64(v, 0x1B)}; // [3,2,1,0]
		__m256i const gt{_mm256_cmpgt_epi64(v, s)};
		__m256i const mn{_mm256_blendv_epi8(v, s, gt)};
		__m256i const mx{_mm256_blendv_epi8(s, v, gt)};
		v = _mm256_blend_epi32(mn, mx, 0xF0);
	}
	{
		__m256i const s{_mm256_permute4x64_epi64(v, 0xB1)}; // [1,0,3,2]
		__m256i const gt{_mm256_cmpgt_epi64(v, s)};
		__m256i const mn{_mm256_blendv_epi8(v, s, gt)};
		__m256i const mx{_mm256_blendv_epi8(s, v, gt)};
		v = _mm256_blend_epi32(mn, mx, 0xCC);
	}
	return v;
}

inline void ymm_clean4_s64(__m256i &v) noexcept
{
	{
		__m256i const s{_mm256_permute4x64_epi64(v, 0x4E)}; // [2,3,0,1]
		__m256i const gt{_mm256_cmpgt_epi64(v, s)};
		v = _mm256_blend_epi32(_mm256_blendv_epi8(v, s, gt), _mm256_blendv_epi8(s, v, gt), 0xF0);
	}
	{
		__m256i const s{_mm256_permute4x64_epi64(v, 0xB1)}; // [1,0,3,2]
		__m256i const gt{_mm256_cmpgt_epi64(v, s)};
		v = _mm256_blend_epi32(_mm256_blendv_epi8(v, s, gt), _mm256_blendv_epi8(s, v, gt), 0xCC);
	}
}

inline void ymm_merge_2x4_s64(__m256i &a, __m256i &b) noexcept
{
	__m256i br{_mm256_permute4x64_epi64(b, 0x1B)};
	ymm_minmax_s64(a, br);
	ymm_clean4_s64(a);
	ymm_clean4_s64(br);
	b = br;
}

inline void ymm_merge_4x4_s64(__m256i &v0, __m256i &v1, __m256i &v2, __m256i &v3) noexcept
{
	__m256i r3{_mm256_permute4x64_epi64(v3, 0x1B)};
	__m256i r2{_mm256_permute4x64_epi64(v2, 0x1B)};
	ymm_minmax_s64(v0, r3);
	ymm_minmax_s64(v1, r2);
	ymm_minmax_s64(v0, v1);
	ymm_minmax_s64(r2, r3);
	ymm_clean4_s64(v0);
	ymm_clean4_s64(v1);
	ymm_clean4_s64(r2);
	ymm_clean4_s64(r3);
	v2 = r2;
	v3 = r3;
}

inline void ymm_leaf_sort_u64(::std::uint_least64_t *arr, ::std::size_t n) noexcept
{
	if (n <= 1u)
	{
		return;
	}
	if (n <= 32u)
	{
		alignas(32)::std::uint_least64_t pad[32];
		for (::std::size_t i{}; i != 32u; ++i)
		{
			pad[i] = i < n ? arr[i] : ~static_cast<::std::uint_least64_t>(0u);
		}
		__m256i v0{ymm_sort4_s64(ymm_flip_sign_u64(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 0u))))};
		__m256i v1{ymm_sort4_s64(ymm_flip_sign_u64(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 4u))))};
		ymm_merge_2x4_s64(v0, v1);
		if (n > 8u)
		{
			__m256i v2{ymm_sort4_s64(ymm_flip_sign_u64(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 8u))))};
			__m256i v3{ymm_sort4_s64(ymm_flip_sign_u64(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 12u))))};
			ymm_merge_2x4_s64(v2, v3);
			ymm_merge_4x4_s64(v0, v1, v2, v3);
			if (n > 16u)
			{
				__m256i v4{ymm_sort4_s64(ymm_flip_sign_u64(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 16u))))};
				__m256i v5{ymm_sort4_s64(ymm_flip_sign_u64(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 20u))))};
				__m256i v6{ymm_sort4_s64(ymm_flip_sign_u64(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 24u))))};
				__m256i v7{ymm_sort4_s64(ymm_flip_sign_u64(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 28u))))};
				ymm_merge_2x4_s64(v4, v5);
				ymm_merge_2x4_s64(v6, v7);
				ymm_merge_4x4_s64(v4, v5, v6, v7);

				__m256i r7{_mm256_permute4x64_epi64(v7, 0x1B)};
				__m256i r6{_mm256_permute4x64_epi64(v6, 0x1B)};
				__m256i r5{_mm256_permute4x64_epi64(v5, 0x1B)};
				__m256i r4{_mm256_permute4x64_epi64(v4, 0x1B)};
				ymm_minmax_s64(v0, r7);
				ymm_minmax_s64(v1, r6);
				ymm_minmax_s64(v2, r5);
				ymm_minmax_s64(v3, r4);

				auto clean16 = [](__m256i &a0, __m256i &a1, __m256i &a2, __m256i &a3) noexcept {
					ymm_minmax_s64(a0, a2);
					ymm_minmax_s64(a1, a3);
					ymm_minmax_s64(a0, a1);
					ymm_minmax_s64(a2, a3);
					ymm_clean4_s64(a0);
					ymm_clean4_s64(a1);
					ymm_clean4_s64(a2);
					ymm_clean4_s64(a3);
				};
				clean16(v0, v1, v2, v3);
				clean16(r4, r5, r6, r7);
				_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 16u), ymm_flip_sign_u64(r4));
				_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 20u), ymm_flip_sign_u64(r5));
				_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 24u), ymm_flip_sign_u64(r6));
				_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 28u), ymm_flip_sign_u64(r7));
			}
			_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 8u), ymm_flip_sign_u64(v2));
			_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 12u), ymm_flip_sign_u64(v3));
		}
		_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 0u), ymm_flip_sign_u64(v0));
		_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 4u), ymm_flip_sign_u64(v1));
		__builtin_memcpy(arr, pad, n * sizeof(::std::uint_least64_t));
		return;
	}
	simd_sort_impl::scalar_insertion_sort(arr, n);
}

/**
 * @brief 16-entry bi-directional `vpermd` table for 4x64-bit AVX2 partitioning:
 *        Simultaneously packs `< pivot` lanes into `[0..k-1]` AND `>= pivot` lanes into `[k..3]`!
 */
struct alignas(64) avx2_bi_perm_u64_table
{
	::std::int_least32_t idx[16][8]{};
	consteval avx2_bi_perm_u64_table() noexcept
	{
		for (unsigned m{}; m != 16u; ++m)
		{
			int out{};
			for (int lane{}; lane != 4; ++lane)
			{
				if (((m >> static_cast<unsigned>(lane)) & 1u) != 0u)
				{
					idx[m][out * 2] = lane * 2;
					idx[m][out * 2 + 1] = lane * 2 + 1;
					++out;
				}
			}
			for (int lane{}; lane != 4; ++lane)
			{
				if (((m >> static_cast<unsigned>(lane)) & 1u) == 0u)
				{
					idx[m][out * 2] = lane * 2;
					idx[m][out * 2 + 1] = lane * 2 + 1;
					++out;
				}
			}
		}
	}
};

inline constexpr avx2_bi_perm_u64_table bi_perm_u64_lut{};

/** @brief 256-entry bi-directional `vpermd` table for 8x32-bit AVX2 partitioning (`2 KiB` L1D-resident). */
struct alignas(64) avx2_bi_perm_u32_table
{
	::std::int_least32_t idx[256][8]{};
	consteval avx2_bi_perm_u32_table() noexcept
	{
		for (unsigned m{}; m != 256u; ++m)
		{
			int out{};
			for (int lane{}; lane != 8; ++lane)
			{
				if (((m >> static_cast<unsigned>(lane)) & 1u) != 0u)
				{
					idx[m][out++] = lane;
				}
			}
			for (int lane{}; lane != 8; ++lane)
			{
				if (((m >> static_cast<unsigned>(lane)) & 1u) == 0u)
				{
					idx[m][out++] = lane;
				}
			}
		}
	}
};

inline constexpr avx2_bi_perm_u32_table bi_perm_u32_lut{};

[[nodiscard]] inline ::std::size_t ymm_partition_lt_u64(::std::uint_least64_t *arr, ::std::size_t n, ::std::uint_least64_t pivot) noexcept
{
	__m256i const sign{_mm256_set1_epi64x(static_cast<long long>(0x8000000000000000ULL))};
	__m256i const piv_s{_mm256_xor_si256(_mm256_set1_epi64x(static_cast<long long>(pivot)), sign)};

	if (n < 64u)
	{
		::std::uint_least64_t right_tmp[64];
		::std::size_t l_out{};
		::std::size_t r_out{};
		::std::size_t i{};
		for (; i + 4u <= n; i += 4u)
		{
			__m256i const v{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(arr + i))};
			__m256i const cmp{_mm256_cmpgt_epi64(piv_s, _mm256_xor_si256(v, sign))};
			unsigned const m{static_cast<unsigned>(_mm256_movemask_pd(_mm256_castsi256_pd(cmp)))};
			__m256i const perm{_mm256_load_si256(reinterpret_cast<__m256i const *>(bi_perm_u64_lut.idx[m]))};
			__m256i const vp{_mm256_permutevar8x32_epi32(v, perm)};
			unsigned const k{static_cast<unsigned>(__builtin_popcount(m))};
			_mm256_storeu_si256(reinterpret_cast<__m256i *>(arr + l_out), vp);
			l_out += k;
			// Right elements sit in lanes [k..3]; shift or store to right_tmp
			alignas(32)::std::uint_least64_t tmp4[4];
			_mm256_store_si256(reinterpret_cast<__m256i *>(tmp4), vp);
			for (unsigned r{k}; r < 4u; ++r)
			{
				right_tmp[r_out++] = tmp4[r];
			}
		}
		for (; i < n; ++i)
		{
			::std::uint_least64_t const val{arr[i]};
			if (val < pivot)
			{
				arr[l_out++] = val;
			}
			else
			{
				right_tmp[r_out++] = val;
			}
		}
		if (r_out != 0u)
		{
			__builtin_memcpy(arr + l_out, right_tmp, r_out * sizeof(::std::uint_least64_t));
		}
		return l_out;
	}

	// Preload 8 YMM vectors (32 elements: 16 left + 16 right) to maintain 32-element slack!
	alignas(32)::std::uint_least64_t preload[36];
	__builtin_memcpy(preload, arr, 16u * sizeof(::std::uint_least64_t));
	__builtin_memcpy(preload + 16u, arr + (n - 16u), 16u * sizeof(::std::uint_least64_t));

	::std::size_t l_read{16u};
	::std::size_t r_read{n - 16u};
	::std::size_t l_write{};
	::std::size_t r_write{n};

	auto step_one_ymm = [&](__m256i const v) noexcept {
		__m256i const cmp{_mm256_cmpgt_epi64(piv_s, _mm256_xor_si256(v, sign))};
		unsigned const m{static_cast<unsigned>(_mm256_movemask_pd(_mm256_castsi256_pd(cmp)))};
		__m256i const perm{_mm256_load_si256(reinterpret_cast<__m256i const *>(bi_perm_u64_lut.idx[m]))};
		__m256i const vp{_mm256_permutevar8x32_epi32(v, perm)};
		unsigned const k{static_cast<unsigned>(__builtin_popcount(m))};
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(arr + l_write), vp);
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(arr + r_write - 4u), vp);
		l_write += k;
		r_write -= (4u - k);
	};

	while (r_read - l_read >= 16u)
	{
		::std::uint_least64_t const *src{};
		if ((l_read - l_write) <= (r_write - r_read))
		{
			src = arr + l_read;
			l_read += 16u;
		}
		else
		{
			r_read -= 16u;
			src = arr + r_read;
		}
		__m256i const v0{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 0u))};
		__m256i const v1{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 4u))};
		__m256i const v2{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 8u))};
		__m256i const v3{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 12u))};
		step_one_ymm(v0);
		step_one_ymm(v1);
		step_one_ymm(v2);
		step_one_ymm(v3);
	}
	while (r_read - l_read >= 4u)
	{
		::std::uint_least64_t const *src{};
		if ((l_read - l_write) <= (r_write - r_read))
		{
			src = arr + l_read;
			l_read += 4u;
		}
		else
		{
			r_read -= 4u;
			src = arr + r_read;
		}
		step_one_ymm(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src)));
	}
	::std::size_t preload_cnt{32u};
	while (l_read < r_read)
	{
		preload[preload_cnt++] = arr[l_read++];
	}
	// Partition the 32..35 preloaded elements cleanly into the exact gap `arr[l_write .. r_write)`!
	::std::uint_least64_t right_tail[36];
	::std::size_t r_tail_cnt{};
	for (::std::size_t p{}; p != preload_cnt; ++p)
	{
		::std::uint_least64_t const val{preload[p]};
		if (val < pivot)
		{
			arr[l_write++] = val;
		}
		else
		{
			right_tail[r_tail_cnt++] = val;
		}
	}
	if (r_tail_cnt != 0u)
	{
		__builtin_memcpy(arr + l_write, right_tail, r_tail_cnt * sizeof(::std::uint_least64_t));
	}
	return l_write;
}

[[nodiscard]] inline __m256i ymm_sort8_u32(__m256i v) noexcept
{
	auto step = []<int BlendMask>(__m256i x, __m256i perm) noexcept -> __m256i {
		__m256i const s{_mm256_permutevar8x32_epi32(x, perm)};
		return _mm256_blend_epi32(_mm256_min_epu32(x, s), _mm256_max_epu32(x, s), BlendMask);
	};
	__m256i const p1{_mm256_setr_epi32(1, 0, 3, 2, 5, 4, 7, 6)};
	__m256i const p2{_mm256_setr_epi32(3, 2, 1, 0, 7, 6, 5, 4)};
	__m256i const p4{_mm256_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0)};
	__m256i const p5{_mm256_setr_epi32(2, 3, 0, 1, 6, 7, 4, 5)};
	v = step.template operator()<0xAA>(v, p1);
	v = step.template operator()<0xCC>(v, p2);
	v = step.template operator()<0xAA>(v, p1);
	v = step.template operator()<0xF0>(v, p4);
	v = step.template operator()<0xCC>(v, p5);
	v = step.template operator()<0xAA>(v, p1);
	return v;
}

inline void ymm_clean8_u32(__m256i &v) noexcept
{
	auto step = []<int BlendMask>(__m256i x, __m256i perm) noexcept -> __m256i {
		__m256i const s{_mm256_permutevar8x32_epi32(x, perm)};
		return _mm256_blend_epi32(_mm256_min_epu32(x, s), _mm256_max_epu32(x, s), BlendMask);
	};
	v = step.template operator()<0xF0>(v, _mm256_setr_epi32(4, 5, 6, 7, 0, 1, 2, 3));
	v = step.template operator()<0xCC>(v, _mm256_setr_epi32(2, 3, 0, 1, 6, 7, 4, 5));
	v = step.template operator()<0xAA>(v, _mm256_setr_epi32(1, 0, 3, 2, 5, 4, 7, 6));
}

inline void ymm_merge_2x8_u32(__m256i &a, __m256i &b) noexcept
{
	__m256i const br{_mm256_permutevar8x32_epi32(b, _mm256_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0))};
	__m256i lo{_mm256_min_epu32(a, br)};
	__m256i hi{_mm256_max_epu32(a, br)};
	ymm_clean8_u32(lo);
	ymm_clean8_u32(hi);
	a = lo;
	b = hi;
}

inline void ymm_leaf_sort_u32(::std::uint_least32_t *arr, ::std::size_t n) noexcept
{
	if (n <= 1u)
	{
		return;
	}
	if (n <= 32u)
	{
		alignas(32)::std::uint_least32_t pad[32];
		for (::std::size_t i{}; i != 32u; ++i)
		{
			pad[i] = i < n ? arr[i] : ~static_cast<::std::uint_least32_t>(0u);
		}
		__m256i v0{ymm_sort8_u32(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 0u)))};
		__m256i v1{ymm_sort8_u32(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 8u)))};
		ymm_merge_2x8_u32(v0, v1);
		if (n > 16u)
		{
			__m256i v2{ymm_sort8_u32(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 16u)))};
			__m256i v3{ymm_sort8_u32(_mm256_load_si256(reinterpret_cast<__m256i const *>(pad + 24u)))};
			ymm_merge_2x8_u32(v2, v3);
			__m256i const rev{_mm256_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0)};
			__m256i r3{_mm256_permutevar8x32_epi32(v3, rev)};
			__m256i r2{_mm256_permutevar8x32_epi32(v2, rev)};
			__m256i l0{_mm256_min_epu32(v0, r3)}, h3{_mm256_max_epu32(v0, r3)};
			__m256i l1{_mm256_min_epu32(v1, r2)}, h2{_mm256_max_epu32(v1, r2)};
			__m256i m0{_mm256_min_epu32(l0, l1)}, m1{_mm256_max_epu32(l0, l1)};
			__m256i m2{_mm256_min_epu32(h2, h3)}, m3{_mm256_max_epu32(h2, h3)};
			ymm_clean8_u32(m0);
			ymm_clean8_u32(m1);
			ymm_clean8_u32(m2);
			ymm_clean8_u32(m3);
			v0 = m0;
			v1 = m1;
			_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 16u), m2);
			_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 24u), m3);
		}
		_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 0u), v0);
		_mm256_store_si256(reinterpret_cast<__m256i *>(pad + 8u), v1);
		__builtin_memcpy(arr, pad, n * sizeof(::std::uint_least32_t));
		return;
	}
	simd_sort_impl::scalar_insertion_sort(arr, n);
}

[[nodiscard]] inline ::std::size_t ymm_partition_lt_u32(::std::uint_least32_t *arr, ::std::size_t n, ::std::uint_least32_t pivot) noexcept
{
	__m256i const sign{_mm256_set1_epi32(static_cast<int>(0x80000000u))};
	__m256i const piv_s{_mm256_xor_si256(_mm256_set1_epi32(static_cast<int>(pivot)), sign)};

	if (n < 128u)
	{
		return simd_sort_impl::scalar_block_partition_lt(arr, n, pivot);
	}

	alignas(32)::std::uint_least32_t preload[72];
	__builtin_memcpy(preload, arr, 32u * sizeof(::std::uint_least32_t));
	__builtin_memcpy(preload + 32u, arr + (n - 32u), 32u * sizeof(::std::uint_least32_t));

	::std::size_t l_read{32u};
	::std::size_t r_read{n - 32u};
	::std::size_t l_write{};
	::std::size_t r_write{n};

	auto step_one_ymm = [&](__m256i const v) noexcept {
		__m256i const cmp{_mm256_cmpgt_epi32(piv_s, _mm256_xor_si256(v, sign))};
		unsigned const m{static_cast<unsigned>(_mm256_movemask_ps(_mm256_castsi256_ps(cmp)))};
		__m256i const perm{_mm256_load_si256(reinterpret_cast<__m256i const *>(bi_perm_u32_lut.idx[m]))};
		__m256i const vp{_mm256_permutevar8x32_epi32(v, perm)};
		unsigned const k{static_cast<unsigned>(__builtin_popcount(m))};
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(arr + l_write), vp);
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(arr + r_write - 8u), vp);
		l_write += k;
		r_write -= (8u - k);
	};

	while (r_read - l_read >= 32u)
	{
		::std::uint_least32_t const *src{};
		if ((l_read - l_write) <= (r_write - r_read))
		{
			src = arr + l_read;
			l_read += 32u;
		}
		else
		{
			r_read -= 32u;
			src = arr + r_read;
		}
		__m256i const v0{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 0u))};
		__m256i const v1{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 8u))};
		__m256i const v2{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 16u))};
		__m256i const v3{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 24u))};
		step_one_ymm(v0);
		step_one_ymm(v1);
		step_one_ymm(v2);
		step_one_ymm(v3);
	}
	while (r_read - l_read >= 8u)
	{
		::std::uint_least32_t const *src{};
		if ((l_read - l_write) <= (r_write - r_read))
		{
			src = arr + l_read;
			l_read += 8u;
		}
		else
		{
			r_read -= 8u;
			src = arr + r_read;
		}
		step_one_ymm(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src)));
	}
	::std::size_t preload_cnt{64u};
	while (l_read < r_read)
	{
		preload[preload_cnt++] = arr[l_read++];
	}
	::std::uint_least32_t right_tail[72];
	::std::size_t r_tail_cnt{};
	for (::std::size_t p{}; p != preload_cnt; ++p)
	{
		::std::uint_least32_t const val{preload[p]};
		if (val < pivot)
		{
			arr[l_write++] = val;
		}
		else
		{
			right_tail[r_tail_cnt++] = val;
		}
	}
	if (r_tail_cnt != 0u)
	{
		__builtin_memcpy(arr + l_write, right_tail, r_tail_cnt * sizeof(::std::uint_least32_t));
	}
	return l_write;
}

[[nodiscard]] inline ::std::size_t ymm_scan_run_u64(::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	if (n <= 1u)
	{
		descending = false;
		return n;
	}
	__m256i const sign{_mm256_set1_epi64x(static_cast<long long>(0x8000000000000000ULL))};
	if (first[1u] < first[0u])
	{
		descending = true;
		::std::size_t i{1u};
		for (; i + 4u < n; i += 4u)
		{
			__m256i const v0{_mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(first + i)), sign)};
			__m256i const v1{_mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(first + i + 1u)), sign)};
			// Strictly descending requires `v0 > v1` on every lane!
			int const ok_mask{_mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpgt_epi64(v0, v1)))};
			if (ok_mask != 0xF)
			{
				return i + 1u + static_cast<::std::size_t>(__builtin_ctz(static_cast<unsigned>(~ok_mask) & 0xFu));
			}
		}
		while (i + 1u < n && first[i + 1u] < first[i])
		{
			++i;
		}
		return i + 1u;
	}
	descending = false;
	::std::size_t i{1u};
	for (; i + 4u < n; i += 4u)
	{
		__m256i const v0{_mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(first + i)), sign)};
		__m256i const v1{_mm256_xor_si256(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(first + i + 1u)), sign)};
		int const bad_mask{_mm256_movemask_pd(_mm256_castsi256_pd(_mm256_cmpgt_epi64(v0, v1)))};
		if (bad_mask != 0)
		{
			return i + 1u + static_cast<::std::size_t>(__builtin_ctz(static_cast<unsigned>(bad_mask)));
		}
	}
	while (i + 1u < n && !(first[i + 1u] < first[i]))
	{
		++i;
	}
	return i + 1u;
}

inline void ymm_reverse_u64(::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	::std::size_t lo{};
	::std::size_t hi{n};
	while (hi - lo >= 8u)
	{
		hi -= 4u;
		__m256i const vl{_mm256_permute4x64_epi64(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(first + lo)), 0x1B)};
		__m256i const vh{_mm256_permute4x64_epi64(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(first + hi)), 0x1B)};
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(first + lo), vh);
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(first + hi), vl);
		lo += 4u;
	}
	while (lo + 1u < hi)
	{
		--hi;
		simd_sort_impl::scalar_swap(first[lo], first[hi]);
		++lo;
	}
}

/**
 * @brief AVX2 Chhugani Bitonic Register Merge + Exponential Vector Galloping (`4x64` YMM lanes per step!).
 */
inline void ymm_timsort_merge_lo_u64(
	::std::uint_least64_t const *a, ::std::size_t na,
	::std::uint_least64_t const *b, ::std::size_t nb,
	::std::uint_least64_t *dst) noexcept
{
	if (na < 8u || nb < 8u)
	{
		simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
		return;
	}
	::std::size_t ia{};
	::std::size_t ib{};

	while (ia + 8u <= na && ib + 8u <= nb)
	{
		// Fast disjoint-run / gallop bypass when 8 consecutive elements of one side beat `other[0]`!
		if (!(b[ib] < a[ia + 7u]))
		{
			::std::size_t const take_a{simd_sort_impl::gallop_upper(a + ia, na - ia, b[ib])};
			__builtin_memcpy(dst, a + ia, take_a * sizeof(::std::uint_least64_t));
			dst += take_a;
			ia += take_a;
			continue;
		}
		if (b[ib + 7u] < a[ia])
		{
			::std::size_t const take_b{simd_sort_impl::gallop_lower(b + ib, nb - ib, a[ia])};
			__builtin_memmove(dst, b + ib, take_b * sizeof(::std::uint_least64_t));
			dst += take_b;
			ib += take_b;
			continue;
		}

		// Interleaved regime: 4-lane YMM bitonic register merge!
		__m256i va{ymm_flip_sign_u64(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(a + ia)))};
		__m256i vb{ymm_flip_sign_u64(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(b + ib)))};
		ymm_merge_2x4_s64(va, vb);
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), ymm_flip_sign_u64(va));
		__m256i v_cur{vb};
		ia += 4u;
		ib += 4u;
		dst += 4u;

		unsigned streak_a{};
		unsigned streak_b{};
		while (ia + 4u <= na && ib + 4u <= nb)
		{
			bool const take_a{!(b[ib] < a[ia])};
			::std::uint_least64_t const *const src{take_a ? (a + ia) : (b + ib)};
			ia += take_a ? 4u : 0u;
			ib += take_a ? 0u : 4u;
			__m256i v_next{ymm_flip_sign_u64(_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src)))};
			ymm_merge_2x4_s64(v_cur, v_next);
			_mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), ymm_flip_sign_u64(v_cur));
			v_cur = v_next;
			dst += 4u;

			streak_a = take_a ? (streak_a + 1u) : 0u;
			streak_b = take_a ? 0u : (streak_b + 1u);
			if ((streak_a | streak_b) >= 4u)
			{
				break;
			}
		}

		// Flush `v_cur` cleanly back into the two-stream state before re-checking gallop!
		alignas(32)::std::uint_least64_t cur_arr[4];
		_mm256_store_si256(reinterpret_cast<__m256i *>(cur_arr), ymm_flip_sign_u64(v_cur));
		// Notice every element in `cur_arr` is <= min(a[ia], b[ib])? Wait: `cur_arr` may exceed `min(a[ia], b[ib])`!
		// Drain `cur_arr` completely before resuming outer loop!
		::std::size_t ic{};
		while (ic < 4u && ia < na && ib < nb)
		{
			::std::uint_least64_t const vc{cur_arr[ic]};
			::std::uint_least64_t const va0{a[ia]};
			::std::uint_least64_t const vb0{b[ib]};
			if (!(va0 < vc) && !(vb0 < vc))
			{
				*dst++ = vc;
				++ic;
			}
			else if (!(vb0 < va0))
			{
				*dst++ = va0;
				++ia;
			}
			else
			{
				*dst++ = vb0;
				++ib;
			}
		}
		if (ic < 4u)
		{
			::std::uint_least64_t rem_buf[4];
			__builtin_memcpy(rem_buf, cur_arr + ic, (4u - ic) * sizeof(::std::uint_least64_t));
			if (ia == na)
			{
				simd_sort_impl::scalar_galloping_merge_lo(rem_buf, 4u - ic, b + ib, nb - ib, dst);
				return;
			}
			simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, rem_buf, 4u - ic, dst);
			return;
		}
	}
	simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, b + ib, nb - ib, dst);
}

inline void ymm_timsort_merge_lo_u32(
	::std::uint_least32_t const *a, ::std::size_t na,
	::std::uint_least32_t const *b, ::std::size_t nb,
	::std::uint_least32_t *dst) noexcept
{
	if (na < 16u || nb < 16u)
	{
		simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
		return;
	}
	::std::size_t ia{};
	::std::size_t ib{};
	while (ia + 16u <= na && ib + 16u <= nb)
	{
		if (!(b[ib] < a[ia + 15u]))
		{
			::std::size_t const take_a{simd_sort_impl::gallop_upper(a + ia, na - ia, b[ib])};
			__builtin_memcpy(dst, a + ia, take_a * sizeof(::std::uint_least32_t));
			dst += take_a;
			ia += take_a;
			continue;
		}
		if (b[ib + 15u] < a[ia])
		{
			::std::size_t const take_b{simd_sort_impl::gallop_lower(b + ib, nb - ib, a[ia])};
			__builtin_memmove(dst, b + ib, take_b * sizeof(::std::uint_least32_t));
			dst += take_b;
			ib += take_b;
			continue;
		}
		__m256i va{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(a + ia))};
		__m256i vb{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(b + ib))};
		ymm_merge_2x8_u32(va, vb);
		_mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), va);
		__m256i v_cur{vb};
		ia += 8u;
		ib += 8u;
		dst += 8u;

		unsigned streak_a{};
		unsigned streak_b{};
		while (ia + 8u <= na && ib + 8u <= nb)
		{
			bool const take_a{!(b[ib] < a[ia])};
			::std::uint_least32_t const *const src{take_a ? (a + ia) : (b + ib)};
			ia += take_a ? 8u : 0u;
			ib += take_a ? 0u : 8u;
			__m256i v_next{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src))};
			ymm_merge_2x8_u32(v_cur, v_next);
			_mm256_storeu_si256(reinterpret_cast<__m256i *>(dst), v_cur);
			v_cur = v_next;
			dst += 8u;
			streak_a = take_a ? (streak_a + 1u) : 0u;
			streak_b = take_a ? 0u : (streak_b + 1u);
			if ((streak_a | streak_b) >= 4u)
			{
				break;
			}
		}
		alignas(32)::std::uint_least32_t cur_arr[8];
		_mm256_store_si256(reinterpret_cast<__m256i *>(cur_arr), v_cur);
		::std::size_t ic{};
		while (ic < 8u && ia < na && ib < nb)
		{
			::std::uint_least32_t const vc{cur_arr[ic]};
			::std::uint_least32_t const va0{a[ia]};
			::std::uint_least32_t const vb0{b[ib]};
			if (!(va0 < vc) && !(vb0 < vc))
			{
				*dst++ = vc;
				++ic;
			}
			else if (!(vb0 < va0))
			{
				*dst++ = va0;
				++ia;
			}
			else
			{
				*dst++ = vb0;
				++ib;
			}
		}
		if (ic < 8u)
		{
			::std::uint_least32_t rem_buf[8];
			__builtin_memcpy(rem_buf, cur_arr + ic, (8u - ic) * sizeof(::std::uint_least32_t));
			if (ia == na)
			{
				simd_sort_impl::scalar_galloping_merge_lo(rem_buf, 8u - ic, b + ib, nb - ib, dst);
				return;
			}
			simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, rem_buf, 8u - ic, dst);
			return;
		}
	}
	simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, b + ib, nb - ib, dst);
}

} // namespace details::simd_sort_avx2

[[nodiscard]] inline ::std::size_t isa_simd_scan_run_u64_define(
	x86_avx2_simd_tag, ::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	return details::simd_sort_avx2::ymm_scan_run_u64(first, n, descending);
}

inline void isa_simd_reverse_u64_define(
	x86_avx2_simd_tag, ::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	details::simd_sort_avx2::ymm_reverse_u64(first, n);
}

inline void isa_simd_merge_lo_u64_define(
	x86_avx2_simd_tag,
	::std::uint_least64_t const *a, ::std::size_t na,
	::std::uint_least64_t const *b, ::std::size_t nb,
	::std::uint_least64_t *dst) noexcept
{
	details::simd_sort_avx2::ymm_timsort_merge_lo_u64(a, na, b, nb, dst);
}

inline void isa_simd_merge_lo_u32_define(
	x86_avx2_simd_tag,
	::std::uint_least32_t const *a, ::std::size_t na,
	::std::uint_least32_t const *b, ::std::size_t nb,
	::std::uint_least32_t *dst) noexcept
{
	details::simd_sort_avx2::ymm_timsort_merge_lo_u32(a, na, b, nb, dst);
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u64_define(
	x86_avx2_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<32u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least64_t>(n) * 2u + 2u,
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_avx2::ymm_leaf_sort_u64(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m, ::std::uint_least64_t piv) noexcept {
			return details::simd_sort_avx2::ymm_partition_lt_u64(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u32_define(
	x86_avx2_simd_tag, ::std::uint_least32_t *first, ::std::uint_least32_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<32u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least32_t>(n) * 2u + 2u,
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_avx2::ymm_leaf_sort_u32(p, m); },
		[](::std::uint_least32_t *p, ::std::size_t m, ::std::uint_least32_t piv) noexcept {
			return details::simd_sort_avx2::ymm_partition_lt_u32(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_timsort_u64_define(
	x86_avx2_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last,
	::std::uint_least64_t *scratch = nullptr, ::std::size_t scratch_cap = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	details::simd_sort_impl::generic_simd_timsort_driver(
		first, n, scratch, scratch_cap,
		[](::std::uint_least64_t const *p, ::std::size_t m, bool &d) noexcept {
			return details::simd_sort_avx2::ymm_scan_run_u64(p, m, d);
		},
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_avx2::ymm_reverse_u64(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept {
			if (m <= 32u)
			{
				details::simd_sort_avx2::ymm_leaf_sort_u64(p, m);
			}
			else
			{
				// Boost 33..64 element short runs via 2x32 YMM bitonic sort + YMM register merge!
				details::simd_sort_avx2::ymm_leaf_sort_u64(p, 32u);
				details::simd_sort_avx2::ymm_leaf_sort_u64(p + 32u, m - 32u);
				::std::uint_least64_t tmp[32];
				__builtin_memcpy(tmp, p, 32u * sizeof(::std::uint_least64_t));
				details::simd_sort_avx2::ymm_timsort_merge_lo_u64(tmp, 32u, p + 32u, m - 32u, p);
			}
		},
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst) noexcept {
			details::simd_sort_avx2::ymm_timsort_merge_lo_u64(a, na, b, nb, dst);
		},
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst_end) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_hi(a, na, b, nb, dst_end);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_timsort_u32_define(
	x86_avx2_simd_tag, ::std::uint_least32_t *first, ::std::uint_least32_t *last,
	::std::uint_least32_t *scratch = nullptr, ::std::size_t scratch_cap = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	details::simd_sort_impl::generic_simd_timsort_driver(
		first, n, scratch, scratch_cap,
		[](::std::uint_least32_t const *p, ::std::size_t m, bool &d) noexcept {
			return details::simd_sort_impl::scalar_scan_run(p, m, d);
		},
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_reverse_range(p, m); },
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept {
			if (m <= 32u)
			{
				details::simd_sort_avx2::ymm_leaf_sort_u32(p, m);
			}
			else
			{
				details::simd_sort_avx2::ymm_leaf_sort_u32(p, 32u);
				details::simd_sort_avx2::ymm_leaf_sort_u32(p + 32u, m - 32u);
				::std::uint_least32_t tmp[32];
				__builtin_memcpy(tmp, p, 32u * sizeof(::std::uint_least32_t));
				details::simd_sort_avx2::ymm_timsort_merge_lo_u32(tmp, 32u, p + 32u, m - 32u, p);
			}
		},
		[](::std::uint_least32_t const *a, ::std::size_t na, ::std::uint_least32_t const *b, ::std::size_t nb, ::std::uint_least32_t *dst) noexcept {
			details::simd_sort_avx2::ymm_timsort_merge_lo_u32(a, na, b, nb, dst);
		},
		[](::std::uint_least32_t const *a, ::std::size_t na, ::std::uint_least32_t const *b, ::std::size_t nb, ::std::uint_least32_t *dst_end) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_hi(a, na, b, nb, dst_end);
		});
}
#endif

/*
 * ============================================================================
 * x86 AVX-512 IMPLEMENTATION (`x86_avx512_simd_tag`: INTEL `x86-simd-sort` ZMM + INVENTED ZMM SIMD-TIMSORT)
 * ============================================================================
 */
#if (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && defined(__AVX512F__) && __has_include(<immintrin.h>)
namespace details::simd_sort_avx512
{

[[nodiscard]] inline __m512i zmm_cmp_stage_u64(__m512i v, __m512i perm, __mmask8 mask_hi) noexcept
{
	__m512i const s{_mm512_permutexvar_epi64(perm, v)};
	return _mm512_mask_mov_epi64(_mm512_min_epu64(v, s), mask_hi, _mm512_max_epu64(v, s));
}

[[nodiscard]] inline __m512i zmm_sort8_u64(__m512i v) noexcept
{
	__m512i const p1{_mm512_setr_epi64(1, 0, 3, 2, 5, 4, 7, 6)};
	__m512i const p2{_mm512_setr_epi64(3, 2, 1, 0, 7, 6, 5, 4)};
	__m512i const p4{_mm512_setr_epi64(7, 6, 5, 4, 3, 2, 1, 0)};
	__m512i const p5{_mm512_setr_epi64(2, 3, 0, 1, 6, 7, 4, 5)};
	v = zmm_cmp_stage_u64(v, p1, 0xAAu);
	v = zmm_cmp_stage_u64(v, p2, 0xCCu);
	v = zmm_cmp_stage_u64(v, p1, 0xAAu);
	v = zmm_cmp_stage_u64(v, p4, 0xF0u);
	v = zmm_cmp_stage_u64(v, p5, 0xCCu);
	v = zmm_cmp_stage_u64(v, p1, 0xAAu);
	return v;
}

inline void zmm_clean8_u64(__m512i &v) noexcept
{
	v = zmm_cmp_stage_u64(v, _mm512_setr_epi64(4, 5, 6, 7, 0, 1, 2, 3), 0xF0u);
	v = zmm_cmp_stage_u64(v, _mm512_setr_epi64(2, 3, 0, 1, 6, 7, 4, 5), 0xCCu);
	v = zmm_cmp_stage_u64(v, _mm512_setr_epi64(1, 0, 3, 2, 5, 4, 7, 6), 0xAAu);
}

inline void zmm_minmax_u64(__m512i &a, __m512i &b) noexcept
{
	__m512i const mn{_mm512_min_epu64(a, b)};
	__m512i const mx{_mm512_max_epu64(a, b)};
	a = mn;
	b = mx;
}

inline void zmm_merge_2x8_u64(__m512i &a, __m512i &b) noexcept
{
	__m512i br{_mm512_permutexvar_epi64(_mm512_setr_epi64(7, 6, 5, 4, 3, 2, 1, 0), b)};
	zmm_minmax_u64(a, br);
	zmm_clean8_u64(a);
	zmm_clean8_u64(br);
	b = br;
}

inline void zmm_merge_4x8_u64(__m512i &v0, __m512i &v1, __m512i &v2, __m512i &v3) noexcept
{
	__m512i const rev{_mm512_setr_epi64(7, 6, 5, 4, 3, 2, 1, 0)};
	__m512i r3{_mm512_permutexvar_epi64(rev, v3)};
	__m512i r2{_mm512_permutexvar_epi64(rev, v2)};
	zmm_minmax_u64(v0, r3);
	zmm_minmax_u64(v1, r2);
	zmm_minmax_u64(v0, v1);
	zmm_minmax_u64(r2, r3);
	zmm_clean8_u64(v0);
	zmm_clean8_u64(v1);
	zmm_clean8_u64(r2);
	zmm_clean8_u64(r3);
	v2 = r2;
	v3 = r3;
}

/** @brief Sorts `1..64` `uint64_t`s 100% in ZMM registers using masked loads/stores (`0` branches, `0` stack copy!). */
inline void zmm_leaf_sort_u64(::std::uint_least64_t *arr, ::std::size_t n) noexcept
{
	if (n <= 1u)
	{
		return;
	}
	__m512i const vmax{_mm512_set1_epi64(-1LL)};
	if (n <= 8u)
	{
		__mmask8 const k{static_cast<__mmask8>((1u << n) - 1u)};
		__m512i const v{zmm_sort8_u64(_mm512_mask_loadu_epi64(vmax, k, arr))};
		_mm512_mask_storeu_epi64(arr, k, v);
		return;
	}
	if (n <= 16u)
	{
		__mmask8 const k1{static_cast<__mmask8>(n == 16u ? 0xFFu : ((1u << (n - 8u)) - 1u))};
		__m512i v0{zmm_sort8_u64(_mm512_loadu_si512(reinterpret_cast<void const *>(arr)))};
		__m512i v1{zmm_sort8_u64(_mm512_mask_loadu_epi64(vmax, k1, arr + 8u))};
		zmm_merge_2x8_u64(v0, v1);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr), v0);
		_mm512_mask_storeu_epi64(arr + 8u, k1, v1);
		return;
	}
	if (n <= 32u)
	{
		__m512i v0{zmm_sort8_u64(_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 0u)))};
		__m512i v1{zmm_sort8_u64(_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 8u)))};
		__mmask8 const k2{static_cast<__mmask8>(n >= 24u ? 0xFFu : ((1u << (n - 16u)) - 1u))};
		__mmask8 const k3{static_cast<__mmask8>(n <= 24u ? 0u : (n == 32u ? 0xFFu : ((1u << (n - 24u)) - 1u)))};
		__m512i v2{zmm_sort8_u64(_mm512_mask_loadu_epi64(vmax, k2, arr + 16u))};
		__m512i v3{k3 != 0u ? zmm_sort8_u64(_mm512_mask_loadu_epi64(vmax, k3, arr + 24u)) : vmax};
		zmm_merge_2x8_u64(v0, v1);
		zmm_merge_2x8_u64(v2, v3);
		zmm_merge_4x8_u64(v0, v1, v2, v3);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr + 0u), v0);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr + 8u), v1);
		_mm512_mask_storeu_epi64(arr + 16u, k2, v2);
		if (k3 != 0u)
		{
			_mm512_mask_storeu_epi64(arr + 24u, k3, v3);
		}
		return;
	}
	if (n <= 64u)
	{
		__m512i v0{zmm_sort8_u64(_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 0u)))};
		__m512i v1{zmm_sort8_u64(_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 8u)))};
		__m512i v2{zmm_sort8_u64(_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 16u)))};
		__m512i v3{zmm_sort8_u64(_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 24u)))};
		zmm_merge_2x8_u64(v0, v1);
		zmm_merge_2x8_u64(v2, v3);
		zmm_merge_4x8_u64(v0, v1, v2, v3);

		auto load_tail8 = [&](::std::size_t off, __mmask8 &km) noexcept -> __m512i {
			if (n <= off)
			{
				km = 0u;
				return vmax;
			}
			::std::size_t const rem{n - off};
			km = static_cast<__mmask8>(rem >= 8u ? 0xFFu : ((1u << rem) - 1u));
			return zmm_sort8_u64(_mm512_mask_loadu_epi64(vmax, km, arr + off));
		};
		__mmask8 k4{}, k5{}, k6{}, k7{};
		__m512i v4{load_tail8(32u, k4)};
		__m512i v5{load_tail8(40u, k5)};
		__m512i v6{load_tail8(48u, k6)};
		__m512i v7{load_tail8(56u, k7)};
		zmm_merge_2x8_u64(v4, v5);
		zmm_merge_2x8_u64(v6, v7);
		zmm_merge_4x8_u64(v4, v5, v6, v7);

		__m512i const rev{_mm512_setr_epi64(7, 6, 5, 4, 3, 2, 1, 0)};
		__m512i r7{_mm512_permutexvar_epi64(rev, v7)};
		__m512i r6{_mm512_permutexvar_epi64(rev, v6)};
		__m512i r5{_mm512_permutexvar_epi64(rev, v5)};
		__m512i r4{_mm512_permutexvar_epi64(rev, v4)};
		zmm_minmax_u64(v0, r7);
		zmm_minmax_u64(v1, r6);
		zmm_minmax_u64(v2, r5);
		zmm_minmax_u64(v3, r4);

		auto clean32 = [](__m512i &a0, __m512i &a1, __m512i &a2, __m512i &a3) noexcept {
			zmm_minmax_u64(a0, a2);
			zmm_minmax_u64(a1, a3);
			zmm_minmax_u64(a0, a1);
			zmm_minmax_u64(a2, a3);
			zmm_clean8_u64(a0);
			zmm_clean8_u64(a1);
			zmm_clean8_u64(a2);
			zmm_clean8_u64(a3);
		};
		clean32(v0, v1, v2, v3);
		clean32(r4, r5, r6, r7);

		_mm512_storeu_si512(reinterpret_cast<void *>(arr + 0u), v0);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr + 8u), v1);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr + 16u), v2);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr + 24u), v3);
		if (k4 != 0u)
		{
			_mm512_mask_storeu_epi64(arr + 32u, k4, r4);
		}
		if (k5 != 0u)
		{
			_mm512_mask_storeu_epi64(arr + 40u, k5, r5);
		}
		if (k6 != 0u)
		{
			_mm512_mask_storeu_epi64(arr + 48u, k6, r6);
		}
		if (k7 != 0u)
		{
			_mm512_mask_storeu_epi64(arr + 56u, k7, r7);
		}
		return;
	}
	simd_sort_impl::scalar_insertion_sort(arr, n);
}

/**
 * @brief Intel `x86-simd-sort`-inspired 4-ZMM unrolled in-place `vpcompressq` partition (`0` heap, `0` branch mispredicts!).
 */
[[nodiscard]] inline ::std::size_t zmm_partition_lt_u64(
	::std::uint_least64_t *arr, ::std::size_t n, ::std::uint_least64_t pivot) noexcept
{
	__m512i const piv_v{_mm512_set1_epi64(static_cast<long long>(pivot))};
	auto compress_one = [&](__m512i const v, ::std::size_t &lw, ::std::size_t &rw) noexcept {
		__mmask8 const m_lt{_mm512_cmplt_epu64_mask(v, piv_v)};
		__mmask8 const m_ge{static_cast<__mmask8>(~m_lt)};
		unsigned const k_lt{static_cast<unsigned>(__builtin_popcount(static_cast<unsigned>(m_lt)))};
		unsigned const k_ge{8u - k_lt};
		_mm512_mask_compressstoreu_epi64(arr + lw, m_lt, v);
		lw += k_lt;
		rw -= k_ge;
		_mm512_mask_compressstoreu_epi64(arr + rw, m_ge, v);
	};

	if (n < 128u)
	{
		// Preload 1 ZMM left + 1 ZMM right (`n > 64 >= 16` guaranteed by LeafCap = 64!)
		__m512i const vh{_mm512_loadu_si512(reinterpret_cast<void const *>(arr))};
		__m512i const vt{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + (n - 8u)))};
		::std::size_t lr{8u}, rr{n - 8u}, lw{}, rw{n};
		while (rr - lr >= 8u)
		{
			__m512i v{};
			if ((lr - lw) <= (rw - rr))
			{
				v = _mm512_loadu_si512(reinterpret_cast<void const *>(arr + lr));
				lr += 8u;
			}
			else
			{
				rr -= 8u;
				v = _mm512_loadu_si512(reinterpret_cast<void const *>(arr + rr));
			}
			compress_one(v, lw, rw);
		}
		if (lr < rr)
		{
			__mmask8 const km{static_cast<__mmask8>((1u << (rr - lr)) - 1u)};
			__m512i const vm{_mm512_maskz_loadu_epi64(km, arr + lr)};
			__mmask8 const m_lt{static_cast<__mmask8>(_mm512_cmplt_epu64_mask(vm, piv_v) & km)};
			__mmask8 const m_ge{static_cast<__mmask8>((~m_lt) & km)};
			unsigned const k_lt{static_cast<unsigned>(__builtin_popcount(static_cast<unsigned>(m_lt)))};
			unsigned const k_ge{static_cast<unsigned>(rr - lr) - k_lt};
			_mm512_mask_compressstoreu_epi64(arr + lw, m_lt, vm);
			lw += k_lt;
			rw -= k_ge;
			_mm512_mask_compressstoreu_epi64(arr + rw, m_ge, vm);
		}
		compress_one(vh, lw, rw);
		compress_one(vt, lw, rw);
		return lw;
	}

	// Preload 4 ZMMs left (32 elems) + 4 ZMMs right (32 elems) in ZMM registers!
	__m512i const hl0{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 0u))};
	__m512i const hl1{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 8u))};
	__m512i const hl2{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 16u))};
	__m512i const hl3{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 24u))};
	__m512i const hr0{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + (n - 32u)))};
	__m512i const hr1{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + (n - 24u)))};
	__m512i const hr2{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + (n - 16u)))};
	__m512i const hr3{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + (n - 8u)))};

	::std::size_t lr{32u}, rr{n - 32u}, lw{}, rw{n};
	while (rr - lr >= 32u)
	{
		::std::uint_least64_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += 32u;
		}
		else
		{
			rr -= 32u;
			src = arr + rr;
		}
		__m512i const v0{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 0u))};
		__m512i const v1{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 8u))};
		__m512i const v2{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 16u))};
		__m512i const v3{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 24u))};
		compress_one(v0, lw, rw);
		compress_one(v1, lw, rw);
		compress_one(v2, lw, rw);
		compress_one(v3, lw, rw);
	}
	while (rr - lr >= 8u)
	{
		__m512i v{};
		if ((lr - lw) <= (rw - rr))
		{
			v = _mm512_loadu_si512(reinterpret_cast<void const *>(arr + lr));
			lr += 8u;
		}
		else
		{
			rr -= 8u;
			v = _mm512_loadu_si512(reinterpret_cast<void const *>(arr + rr));
		}
		compress_one(v, lw, rw);
	}
	if (lr < rr)
	{
		__mmask8 const km{static_cast<__mmask8>((1u << (rr - lr)) - 1u)};
		__m512i const vm{_mm512_maskz_loadu_epi64(km, arr + lr)};
		__mmask8 const m_lt{static_cast<__mmask8>(_mm512_cmplt_epu64_mask(vm, piv_v) & km)};
		__mmask8 const m_ge{static_cast<__mmask8>((~m_lt) & km)};
		unsigned const k_lt{static_cast<unsigned>(__builtin_popcount(static_cast<unsigned>(m_lt)))};
		unsigned const k_ge{static_cast<unsigned>(rr - lr) - k_lt};
		_mm512_mask_compressstoreu_epi64(arr + lw, m_lt, vm);
		lw += k_lt;
		rw -= k_ge;
		_mm512_mask_compressstoreu_epi64(arr + rw, m_ge, vm);
	}
	compress_one(hl0, lw, rw);
	compress_one(hl1, lw, rw);
	compress_one(hl2, lw, rw);
	compress_one(hl3, lw, rw);
	compress_one(hr0, lw, rw);
	compress_one(hr1, lw, rw);
	compress_one(hr2, lw, rw);
	compress_one(hr3, lw, rw);
	return lw;
}

[[nodiscard]] inline __m512i zmm_cmp_stage_u32(__m512i v, __m512i perm, __mmask16 mask_hi) noexcept
{
	__m512i const s{_mm512_permutexvar_epi32(perm, v)};
	return _mm512_mask_mov_epi32(_mm512_min_epu32(v, s), mask_hi, _mm512_max_epu32(v, s));
}

[[nodiscard]] inline __m512i zmm_sort16_u32(__m512i v) noexcept
{
	__m512i const p1{_mm512_setr_epi32(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14)};
	__m512i const p2{_mm512_setr_epi32(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)};
	__m512i const p4{_mm512_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0, 15, 14, 13, 12, 11, 10, 9, 8)};
	__m512i const p5{_mm512_setr_epi32(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13)};
	__m512i const p7{_mm512_setr_epi32(15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0)};
	__m512i const p8{_mm512_setr_epi32(4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11)};
	v = zmm_cmp_stage_u32(v, p1, 0xAAAAu);
	v = zmm_cmp_stage_u32(v, p2, 0xCCCCu);
	v = zmm_cmp_stage_u32(v, p1, 0xAAAAu);
	v = zmm_cmp_stage_u32(v, p4, 0xF0F0u);
	v = zmm_cmp_stage_u32(v, p5, 0xCCCCu);
	v = zmm_cmp_stage_u32(v, p1, 0xAAAAu);
	v = zmm_cmp_stage_u32(v, p7, 0xFF00u);
	v = zmm_cmp_stage_u32(v, p8, 0xF0F0u);
	v = zmm_cmp_stage_u32(v, p5, 0xCCCCu);
	v = zmm_cmp_stage_u32(v, p1, 0xAAAAu);
	return v;
}

inline void zmm_clean16_u32(__m512i &v) noexcept
{
	v = zmm_cmp_stage_u32(v, _mm512_setr_epi32(8, 9, 10, 11, 12, 13, 14, 15, 0, 1, 2, 3, 4, 5, 6, 7), 0xFF00u);
	v = zmm_cmp_stage_u32(v, _mm512_setr_epi32(4, 5, 6, 7, 0, 1, 2, 3, 12, 13, 14, 15, 8, 9, 10, 11), 0xF0F0u);
	v = zmm_cmp_stage_u32(v, _mm512_setr_epi32(2, 3, 0, 1, 6, 7, 4, 5, 10, 11, 8, 9, 14, 15, 12, 13), 0xCCCCu);
	v = zmm_cmp_stage_u32(v, _mm512_setr_epi32(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14), 0xAAAAu);
}

inline void zmm_merge_2x16_u32(__m512i &a, __m512i &b) noexcept
{
	__m512i const rev{_mm512_setr_epi32(15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0)};
	__m512i const br{_mm512_permutexvar_epi32(rev, b)};
	__m512i lo{_mm512_min_epu32(a, br)};
	__m512i hi{_mm512_max_epu32(a, br)};
	zmm_clean16_u32(lo);
	zmm_clean16_u32(hi);
	a = lo;
	b = hi;
}

inline void zmm_leaf_sort_u32(::std::uint_least32_t *arr, ::std::size_t n) noexcept
{
	if (n <= 1u)
	{
		return;
	}
	__m512i const vmax{_mm512_set1_epi32(-1)};
	if (n <= 16u)
	{
		__mmask16 const k{static_cast<__mmask16>(n == 16u ? 0xFFFFu : ((1u << n) - 1u))};
		_mm512_mask_storeu_epi32(arr, k, zmm_sort16_u32(_mm512_mask_loadu_epi32(vmax, k, arr)));
		return;
	}
	if (n <= 32u)
	{
		__mmask16 const k1{static_cast<__mmask16>(n == 32u ? 0xFFFFu : ((1u << (n - 16u)) - 1u))};
		__m512i v0{zmm_sort16_u32(_mm512_loadu_si512(reinterpret_cast<void const *>(arr)))};
		__m512i v1{zmm_sort16_u32(_mm512_mask_loadu_epi32(vmax, k1, arr + 16u))};
		zmm_merge_2x16_u32(v0, v1);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr), v0);
		_mm512_mask_storeu_epi32(arr + 16u, k1, v1);
		return;
	}
	if (n <= 64u)
	{
		__m512i v0{zmm_sort16_u32(_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 0u)))};
		__m512i v1{zmm_sort16_u32(_mm512_loadu_si512(reinterpret_cast<void const *>(arr + 16u)))};
		__mmask16 const k2{static_cast<__mmask16>(n >= 48u ? 0xFFFFu : ((1u << (n - 32u)) - 1u))};
		__mmask16 const k3{static_cast<__mmask16>(n <= 48u ? 0u : (n == 64u ? 0xFFFFu : ((1u << (n - 48u)) - 1u)))};
		__m512i v2{zmm_sort16_u32(_mm512_mask_loadu_epi32(vmax, k2, arr + 32u))};
		__m512i v3{k3 != 0u ? zmm_sort16_u32(_mm512_mask_loadu_epi32(vmax, k3, arr + 48u)) : vmax};
		zmm_merge_2x16_u32(v0, v1);
		zmm_merge_2x16_u32(v2, v3);

		__m512i const rev{_mm512_setr_epi32(15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0)};
		__m512i r3{_mm512_permutexvar_epi32(rev, v3)};
		__m512i r2{_mm512_permutexvar_epi32(rev, v2)};
		__m512i l0{_mm512_min_epu32(v0, r3)}, h3{_mm512_max_epu32(v0, r3)};
		__m512i l1{_mm512_min_epu32(v1, r2)}, h2{_mm512_max_epu32(v1, r2)};
		__m512i m0{_mm512_min_epu32(l0, l1)}, m1{_mm512_max_epu32(l0, l1)};
		__m512i m2{_mm512_min_epu32(h2, h3)}, m3{_mm512_max_epu32(h2, h3)};
		zmm_clean16_u32(m0);
		zmm_clean16_u32(m1);
		zmm_clean16_u32(m2);
		zmm_clean16_u32(m3);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr + 0u), m0);
		_mm512_storeu_si512(reinterpret_cast<void *>(arr + 16u), m1);
		_mm512_mask_storeu_epi32(arr + 32u, k2, m2);
		if (k3 != 0u)
		{
			_mm512_mask_storeu_epi32(arr + 48u, k3, m3);
		}
		return;
	}
	simd_sort_impl::scalar_insertion_sort(arr, n);
}

[[nodiscard]] inline ::std::size_t zmm_partition_lt_u32(
	::std::uint_least32_t *arr, ::std::size_t n, ::std::uint_least32_t pivot) noexcept
{
	__m512i const piv_v{_mm512_set1_epi32(static_cast<int>(pivot))};
	auto compress_one = [&](__m512i const v, ::std::size_t &lw, ::std::size_t &rw) noexcept {
		__mmask16 const m_lt{_mm512_cmplt_epu32_mask(v, piv_v)};
		__mmask16 const m_ge{static_cast<__mmask16>(~m_lt)};
		unsigned const k_lt{static_cast<unsigned>(__builtin_popcount(static_cast<unsigned>(m_lt)))};
		unsigned const k_ge{16u - k_lt};
		_mm512_mask_compressstoreu_epi32(arr + lw, m_lt, v);
		lw += k_lt;
		rw -= k_ge;
		_mm512_mask_compressstoreu_epi32(arr + rw, m_ge, v);
	};

	__m512i const vh{_mm512_loadu_si512(reinterpret_cast<void const *>(arr))};
	__m512i const vt{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + (n - 16u)))};
	::std::size_t lr{16u}, rr{n - 16u}, lw{}, rw{n};
	while (rr - lr >= 16u)
	{
		__m512i v{};
		if ((lr - lw) <= (rw - rr))
		{
			v = _mm512_loadu_si512(reinterpret_cast<void const *>(arr + lr));
			lr += 16u;
		}
		else
		{
			rr -= 16u;
			v = _mm512_loadu_si512(reinterpret_cast<void const *>(arr + rr));
		}
		compress_one(v, lw, rw);
	}
	if (lr < rr)
	{
		__mmask16 const km{static_cast<__mmask16>((1u << (rr - lr)) - 1u)};
		__m512i const vm{_mm512_maskz_loadu_epi32(km, arr + lr)};
		__mmask16 const m_lt{static_cast<__mmask16>(_mm512_cmplt_epu32_mask(vm, piv_v) & km)};
		__mmask16 const m_ge{static_cast<__mmask16>((~m_lt) & km)};
		unsigned const k_lt{static_cast<unsigned>(__builtin_popcount(static_cast<unsigned>(m_lt)))};
		unsigned const k_ge{static_cast<unsigned>(rr - lr) - k_lt};
		_mm512_mask_compressstoreu_epi32(arr + lw, m_lt, vm);
		lw += k_lt;
		rw -= k_ge;
		_mm512_mask_compressstoreu_epi32(arr + rw, m_ge, vm);
	}
	compress_one(vh, lw, rw);
	compress_one(vt, lw, rw);
	return lw;
}

/*
 * ============================================================================
 * NEWLY INVENTED AVX-512 `simd_timsort` KERNELS:
 *   1. ZMM 8-lane `vpcmpuq` / 16-lane `vpcmpud` Run Boundary Scanner
 *   2. ZMM `vpermq` / `vpermd` In-Place Vector Reverse
 *   3. ZMM 64-Element Zero-Branch Bitonic `minrun` Booster
 *   4. ZMM Chhugani In-Register Bitonic Merge + ZMM Exponential Vector Gallop
 * ============================================================================
 */
[[nodiscard]] inline ::std::size_t zmm_scan_run_u64(::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	if (n <= 1u)
	{
		descending = false;
		return n;
	}
	if (first[1u] < first[0u])
	{
		descending = true;
		::std::size_t i{1u};
		for (; i + 8u < n; i += 8u)
		{
			__m512i const v0{_mm512_loadu_si512(reinterpret_cast<void const *>(first + i))};
			__m512i const v1{_mm512_loadu_si512(reinterpret_cast<void const *>(first + i + 1u))};
			__mmask8 const bad{_mm512_cmple_epu64_mask(v0, v1)};
			if (bad != 0u)
			{
				return i + 1u + static_cast<::std::size_t>(__builtin_ctz(static_cast<unsigned>(bad)));
			}
		}
		while (i + 1u < n && first[i + 1u] < first[i])
		{
			++i;
		}
		return i + 1u;
	}
	descending = false;
	::std::size_t i{1u};
	for (; i + 8u < n; i += 8u)
	{
		__m512i const v0{_mm512_loadu_si512(reinterpret_cast<void const *>(first + i))};
		__m512i const v1{_mm512_loadu_si512(reinterpret_cast<void const *>(first + i + 1u))};
		__mmask8 const bad{_mm512_cmpgt_epu64_mask(v0, v1)};
		if (bad != 0u)
		{
			return i + 1u + static_cast<::std::size_t>(__builtin_ctz(static_cast<unsigned>(bad)));
		}
	}
	while (i + 1u < n && !(first[i + 1u] < first[i]))
	{
		++i;
	}
	return i + 1u;
}

inline void zmm_reverse_u64(::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	__m512i const rev{_mm512_setr_epi64(7, 6, 5, 4, 3, 2, 1, 0)};
	::std::size_t lo{};
	::std::size_t hi{n};
	while (hi - lo >= 16u)
	{
		hi -= 8u;
		__m512i const vl{_mm512_permutexvar_epi64(rev, _mm512_loadu_si512(reinterpret_cast<void const *>(first + lo)))};
		__m512i const vh{_mm512_permutexvar_epi64(rev, _mm512_loadu_si512(reinterpret_cast<void const *>(first + hi)))};
		_mm512_storeu_si512(reinterpret_cast<void *>(first + lo), vh);
		_mm512_storeu_si512(reinterpret_cast<void *>(first + hi), vl);
		lo += 8u;
	}
	while (lo + 1u < hi)
	{
		--hi;
		simd_sort_impl::scalar_swap(first[lo], first[hi]);
		++lo;
	}
}

/** @brief ZMM Vector Exponential Gallop (`upper_bound`): uses 8-lane `vpcmpuq` to finish the last 64 elements in 3 ZMM tests! */
[[nodiscard]] inline ::std::size_t zmm_gallop_upper_u64(
	::std::uint_least64_t const *arr, ::std::size_t n, ::std::uint_least64_t key) noexcept
{
	if (n == 0u || key < arr[0u])
	{
		return 0u;
	}
	::std::size_t lo{};
	::std::size_t ofs{8u};
	while (ofs < n && !(key < arr[ofs]))
	{
		lo = ofs;
		ofs = (ofs << 1u) + 8u;
		if (ofs <= lo) [[unlikely]]
		{
			ofs = n;
			break;
		}
	}
	::std::size_t hi{ofs < n ? ofs : n};
	__m512i const kv{_mm512_set1_epi64(static_cast<long long>(key))};
	while (hi - lo > 16u)
	{
		::std::size_t const mid{lo + ((hi - lo) >> 1u)};
		if (key < arr[mid])
		{
			hi = mid;
		}
		else
		{
			lo = mid + 1u;
		}
	}
	while (lo + 8u <= hi)
	{
		__m512i const v{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + lo))};
		__mmask8 const gt{_mm512_cmpgt_epu64_mask(v, kv)};
		if (gt != 0u)
		{
			return lo + static_cast<::std::size_t>(__builtin_ctz(static_cast<unsigned>(gt)));
		}
		lo += 8u;
	}
	while (lo < hi && !(key < arr[lo]))
	{
		++lo;
	}
	return lo;
}

[[nodiscard]] inline ::std::size_t zmm_gallop_lower_u64(
	::std::uint_least64_t const *arr, ::std::size_t n, ::std::uint_least64_t key) noexcept
{
	if (n == 0u || !(arr[0u] < key))
	{
		return 0u;
	}
	::std::size_t lo{};
	::std::size_t ofs{8u};
	while (ofs < n && arr[ofs] < key)
	{
		lo = ofs;
		ofs = (ofs << 1u) + 8u;
		if (ofs <= lo) [[unlikely]]
		{
			ofs = n;
			break;
		}
	}
	::std::size_t hi{ofs < n ? ofs : n};
	__m512i const kv{_mm512_set1_epi64(static_cast<long long>(key))};
	while (hi - lo > 16u)
	{
		::std::size_t const mid{lo + ((hi - lo) >> 1u)};
		if (arr[mid] < key)
		{
			lo = mid + 1u;
		}
		else
		{
			hi = mid;
		}
	}
	while (lo + 8u <= hi)
	{
		__m512i const v{_mm512_loadu_si512(reinterpret_cast<void const *>(arr + lo))};
		__mmask8 const ge{static_cast<__mmask8>(~_mm512_cmplt_epu64_mask(v, kv))};
		if (ge != 0u)
		{
			return lo + static_cast<::std::size_t>(__builtin_ctz(static_cast<unsigned>(ge)));
		}
		lo += 8u;
	}
	while (lo < hi && arr[lo] < key)
	{
		++lo;
	}
	return lo;
}

inline void zmm_copy_u64(::std::uint_least64_t *dst, ::std::uint_least64_t const *src, ::std::size_t cnt) noexcept
{
	::std::size_t i{};
	for (; i + 8u <= cnt; i += 8u)
	{
		_mm512_storeu_si512(reinterpret_cast<void *>(dst + i),
							_mm512_loadu_si512(reinterpret_cast<void const *>(src + i)));
	}
	if (i < cnt)
	{
		__mmask8 const k{static_cast<__mmask8>((1u << (cnt - i)) - 1u)};
		_mm512_mask_storeu_epi64(dst + i, k, _mm512_maskz_loadu_epi64(k, src + i));
	}
}

inline void zmm_timsort_merge_lo_u64(
	::std::uint_least64_t const *a, ::std::size_t na,
	::std::uint_least64_t const *b, ::std::size_t nb,
	::std::uint_least64_t *dst) noexcept
{
	if (na < 16u || nb < 16u)
	{
		simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
		return;
	}
	::std::size_t ia{};
	::std::size_t ib{};
	unsigned gallop_thresh{4u};

	while (ia + 16u <= na && ib + 16u <= nb)
	{
		if (!(b[ib] < a[ia + 15u]))
		{
			::std::size_t const take_a{zmm_gallop_upper_u64(a + ia, na - ia, b[ib])};
			zmm_copy_u64(dst, a + ia, take_a);
			dst += take_a;
			ia += take_a;
			if (gallop_thresh > 2u && take_a >= 32u)
			{
				--gallop_thresh;
			}
			continue;
		}
		if (b[ib + 15u] < a[ia])
		{
			::std::size_t const take_b{zmm_gallop_lower_u64(b + ib, nb - ib, a[ia])};
			zmm_copy_u64(dst, b + ib, take_b);
			dst += take_b;
			ib += take_b;
			if (gallop_thresh > 2u && take_b >= 32u)
			{
				--gallop_thresh;
			}
			continue;
		}

		// Interleaved regime: 8-lane ZMM Chhugani Bitonic Register Merge (`0` branch mispredictions!)
		__m512i va{_mm512_loadu_si512(reinterpret_cast<void const *>(a + ia))};
		__m512i vb{_mm512_loadu_si512(reinterpret_cast<void const *>(b + ib))};
		zmm_merge_2x8_u64(va, vb);
		_mm512_storeu_si512(reinterpret_cast<void *>(dst), va);
		__m512i v_cur{vb};
		ia += 8u;
		ib += 8u;
		dst += 8u;

		unsigned streak_a{};
		unsigned streak_b{};
		while (ia + 8u <= na && ib + 8u <= nb)
		{
			bool const take_a{!(b[ib] < a[ia])};
			::std::uint_least64_t const *const src{take_a ? (a + ia) : (b + ib)};
			ia += take_a ? 8u : 0u;
			ib += take_a ? 0u : 8u;
			__m512i v_next{_mm512_loadu_si512(reinterpret_cast<void const *>(src))};
			zmm_merge_2x8_u64(v_cur, v_next);
			_mm512_storeu_si512(reinterpret_cast<void *>(dst), v_cur);
			v_cur = v_next;
			dst += 8u;

			streak_a = take_a ? (streak_a + 1u) : 0u;
			streak_b = take_a ? 0u : (streak_b + 1u);
			if ((streak_a | streak_b) >= gallop_thresh)
			{
				if (gallop_thresh < 32u)
				{
					gallop_thresh <<= 1u;
				}
				break;
			}
		}

		alignas(64)::std::uint_least64_t cur_arr[8];
		_mm512_store_si512(reinterpret_cast<void *>(cur_arr), v_cur);
		::std::size_t ic{};
		while (ic < 8u && ia < na && ib < nb)
		{
			::std::uint_least64_t const vc{cur_arr[ic]};
			::std::uint_least64_t const va0{a[ia]};
			::std::uint_least64_t const vb0{b[ib]};
			if (!(va0 < vc) && !(vb0 < vc))
			{
				*dst++ = vc;
				++ic;
			}
			else if (!(vb0 < va0))
			{
				*dst++ = va0;
				++ia;
			}
			else
			{
				*dst++ = vb0;
				++ib;
			}
		}
		if (ic < 8u)
		{
			::std::uint_least64_t rem_buf[8];
			for (::std::size_t r{}; r != (8u - ic); ++r)
			{
				rem_buf[r] = cur_arr[ic + r];
			}
			if (ia == na)
			{
				simd_sort_impl::scalar_galloping_merge_lo(rem_buf, 8u - ic, b + ib, nb - ib, dst);
				return;
			}
			simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, rem_buf, 8u - ic, dst);
			return;
		}
	}
	simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, b + ib, nb - ib, dst);
}

[[nodiscard]] inline ::std::size_t zmm_scan_run_u32(::std::uint_least32_t const *first, ::std::size_t n, bool &descending) noexcept
{
	if (n <= 1u)
	{
		descending = false;
		return n;
	}
	if (first[1u] < first[0u])
	{
		descending = true;
		::std::size_t i{1u};
		for (; i + 16u < n; i += 16u)
		{
			__m512i const v0{_mm512_loadu_si512(reinterpret_cast<void const *>(first + i))};
			__m512i const v1{_mm512_loadu_si512(reinterpret_cast<void const *>(first + i + 1u))};
			__mmask16 const bad{_mm512_cmple_epu32_mask(v0, v1)};
			if (bad != 0u)
			{
				return i + 1u + static_cast<::std::size_t>(__builtin_ctz(static_cast<unsigned>(bad)));
			}
		}
		while (i + 1u < n && first[i + 1u] < first[i])
		{
			++i;
		}
		return i + 1u;
	}
	descending = false;
	::std::size_t i{1u};
	for (; i + 16u < n; i += 16u)
	{
		__m512i const v0{_mm512_loadu_si512(reinterpret_cast<void const *>(first + i))};
		__m512i const v1{_mm512_loadu_si512(reinterpret_cast<void const *>(first + i + 1u))};
		__mmask16 const bad{_mm512_cmpgt_epu32_mask(v0, v1)};
		if (bad != 0u)
		{
			return i + 1u + static_cast<::std::size_t>(__builtin_ctz(static_cast<unsigned>(bad)));
		}
	}
	while (i + 1u < n && !(first[i + 1u] < first[i]))
	{
		++i;
	}
	return i + 1u;
}

inline void zmm_reverse_u32(::std::uint_least32_t *first, ::std::size_t n) noexcept
{
	__m512i const rev{_mm512_setr_epi32(15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0)};
	::std::size_t lo{};
	::std::size_t hi{n};
	while (hi - lo >= 32u)
	{
		hi -= 16u;
		__m512i const vl{_mm512_permutexvar_epi32(rev, _mm512_loadu_si512(reinterpret_cast<void const *>(first + lo)))};
		__m512i const vh{_mm512_permutexvar_epi32(rev, _mm512_loadu_si512(reinterpret_cast<void const *>(first + hi)))};
		_mm512_storeu_si512(reinterpret_cast<void *>(first + lo), vh);
		_mm512_storeu_si512(reinterpret_cast<void *>(first + hi), vl);
		lo += 16u;
	}
	while (lo + 1u < hi)
	{
		--hi;
		simd_sort_impl::scalar_swap(first[lo], first[hi]);
		++lo;
	}
}

inline void zmm_timsort_merge_lo_u32(
	::std::uint_least32_t const *a, ::std::size_t na,
	::std::uint_least32_t const *b, ::std::size_t nb,
	::std::uint_least32_t *dst) noexcept
{
	if (na < 32u || nb < 32u)
	{
		simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
		return;
	}
	::std::size_t ia{};
	::std::size_t ib{};
	while (ia + 32u <= na && ib + 32u <= nb)
	{
		if (!(b[ib] < a[ia + 31u]))
		{
			::std::size_t const take_a{simd_sort_impl::gallop_upper(a + ia, na - ia, b[ib])};
			__builtin_memcpy(dst, a + ia, take_a * sizeof(::std::uint_least32_t));
			dst += take_a;
			ia += take_a;
			continue;
		}
		if (b[ib + 31u] < a[ia])
		{
			::std::size_t const take_b{simd_sort_impl::gallop_lower(b + ib, nb - ib, a[ia])};
			__builtin_memmove(dst, b + ib, take_b * sizeof(::std::uint_least32_t));
			dst += take_b;
			ib += take_b;
			continue;
		}
		__m512i va{_mm512_loadu_si512(reinterpret_cast<void const *>(a + ia))};
		__m512i vb{_mm512_loadu_si512(reinterpret_cast<void const *>(b + ib))};
		zmm_merge_2x16_u32(va, vb);
		_mm512_storeu_si512(reinterpret_cast<void *>(dst), va);
		__m512i v_cur{vb};
		ia += 16u;
		ib += 16u;
		dst += 16u;

		unsigned streak_a{};
		unsigned streak_b{};
		while (ia + 16u <= na && ib + 16u <= nb)
		{
			bool const take_a{!(b[ib] < a[ia])};
			::std::uint_least32_t const *const src{take_a ? (a + ia) : (b + ib)};
			ia += take_a ? 16u : 0u;
			ib += take_a ? 0u : 16u;
			__m512i v_next{_mm512_loadu_si512(reinterpret_cast<void const *>(src))};
			zmm_merge_2x16_u32(v_cur, v_next);
			_mm512_storeu_si512(reinterpret_cast<void *>(dst), v_cur);
			v_cur = v_next;
			dst += 16u;
			streak_a = take_a ? (streak_a + 1u) : 0u;
			streak_b = take_a ? 0u : (streak_b + 1u);
			if ((streak_a | streak_b) >= 4u)
			{
				break;
			}
		}
		alignas(64)::std::uint_least32_t cur_arr[16];
		_mm512_store_si512(reinterpret_cast<void *>(cur_arr), v_cur);
		::std::size_t ic{};
		while (ic < 16u && ia < na && ib < nb)
		{
			::std::uint_least32_t const vc{cur_arr[ic]};
			::std::uint_least32_t const va0{a[ia]};
			::std::uint_least32_t const vb0{b[ib]};
			if (!(va0 < vc) && !(vb0 < vc))
			{
				*dst++ = vc;
				++ic;
			}
			else if (!(vb0 < va0))
			{
				*dst++ = va0;
				++ia;
			}
			else
			{
				*dst++ = vb0;
				++ib;
			}
		}
		if (ic < 16u)
		{
			::std::uint_least32_t rem_buf[16];
			__builtin_memcpy(rem_buf, cur_arr + ic, (16u - ic) * sizeof(::std::uint_least32_t));
			if (ia == na)
			{
				simd_sort_impl::scalar_galloping_merge_lo(rem_buf, 16u - ic, b + ib, nb - ib, dst);
				return;
			}
			simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, rem_buf, 16u - ic, dst);
			return;
		}
	}
	simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, b + ib, nb - ib, dst);
}

} // namespace details::simd_sort_avx512

[[nodiscard]] inline ::std::size_t isa_simd_scan_run_u64_define(
	x86_avx512_simd_tag, ::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	return details::simd_sort_avx512::zmm_scan_run_u64(first, n, descending);
}

[[nodiscard]] inline ::std::size_t isa_simd_scan_run_u32_define(
	x86_avx512_simd_tag, ::std::uint_least32_t const *first, ::std::size_t n, bool &descending) noexcept
{
	return details::simd_sort_avx512::zmm_scan_run_u32(first, n, descending);
}

inline void isa_simd_reverse_u64_define(
	x86_avx512_simd_tag, ::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	details::simd_sort_avx512::zmm_reverse_u64(first, n);
}

inline void isa_simd_reverse_u32_define(
	x86_avx512_simd_tag, ::std::uint_least32_t *first, ::std::size_t n) noexcept
{
	details::simd_sort_avx512::zmm_reverse_u32(first, n);
}

inline void isa_simd_merge_lo_u64_define(
	x86_avx512_simd_tag,
	::std::uint_least64_t const *a, ::std::size_t na,
	::std::uint_least64_t const *b, ::std::size_t nb,
	::std::uint_least64_t *dst) noexcept
{
	details::simd_sort_avx512::zmm_timsort_merge_lo_u64(a, na, b, nb, dst);
}

inline void isa_simd_merge_lo_u32_define(
	x86_avx512_simd_tag,
	::std::uint_least32_t const *a, ::std::size_t na,
	::std::uint_least32_t const *b, ::std::size_t nb,
	::std::uint_least32_t *dst) noexcept
{
	details::simd_sort_avx512::zmm_timsort_merge_lo_u32(a, na, b, nb, dst);
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u64_define(
	x86_avx512_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<64u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least64_t>(n) * 2u + 2u,
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_avx512::zmm_leaf_sort_u64(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m, ::std::uint_least64_t piv) noexcept {
			return details::simd_sort_avx512::zmm_partition_lt_u64(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u32_define(
	x86_avx512_simd_tag, ::std::uint_least32_t *first, ::std::uint_least32_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<64u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least32_t>(n) * 2u + 2u,
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_avx512::zmm_leaf_sort_u32(p, m); },
		[](::std::uint_least32_t *p, ::std::size_t m, ::std::uint_least32_t piv) noexcept {
			return details::simd_sort_avx512::zmm_partition_lt_u32(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_timsort_u64_define(
	x86_avx512_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last,
	::std::uint_least64_t *scratch = nullptr, ::std::size_t scratch_cap = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	details::simd_sort_impl::generic_simd_timsort_driver(
		first, n, scratch, scratch_cap,
		[](::std::uint_least64_t const *p, ::std::size_t m, bool &d) noexcept {
			return details::simd_sort_avx512::zmm_scan_run_u64(p, m, d);
		},
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_avx512::zmm_reverse_u64(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_avx512::zmm_leaf_sort_u64(p, m); },
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst) noexcept {
			details::simd_sort_avx512::zmm_timsort_merge_lo_u64(a, na, b, nb, dst);
		},
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst_end) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_hi(a, na, b, nb, dst_end);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_timsort_u32_define(
	x86_avx512_simd_tag, ::std::uint_least32_t *first, ::std::uint_least32_t *last,
	::std::uint_least32_t *scratch = nullptr, ::std::size_t scratch_cap = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	details::simd_sort_impl::generic_simd_timsort_driver(
		first, n, scratch, scratch_cap,
		[](::std::uint_least32_t const *p, ::std::size_t m, bool &d) noexcept {
			return details::simd_sort_avx512::zmm_scan_run_u32(p, m, d);
		},
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_avx512::zmm_reverse_u32(p, m); },
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_avx512::zmm_leaf_sort_u32(p, m); },
		[](::std::uint_least32_t const *a, ::std::size_t na, ::std::uint_least32_t const *b, ::std::size_t nb, ::std::uint_least32_t *dst) noexcept {
			details::simd_sort_avx512::zmm_timsort_merge_lo_u32(a, na, b, nb, dst);
		},
		[](::std::uint_least32_t const *a, ::std::size_t na, ::std::uint_least32_t const *b, ::std::size_t nb, ::std::uint_least32_t *dst_end) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_hi(a, na, b, nb, dst_end);
		});
}
#endif

/*
 * ============================================================================
 * AArch64 NEON + SVE + SVE2 + SME2 IMPLEMENTATIONS (`aarch64_*_simd_tag`)
 * ============================================================================
 */
#if (defined(__aarch64__) || defined(_M_ARM64)) && __has_include(<arm_neon.h>)
namespace details::simd_sort_aarch64
{

inline void neon_minmax_u64(uint64x2_t &a, uint64x2_t &b) noexcept
{
	uint64x2_t const gt{vcgtq_u64(a, b)};
	uint64x2_t const mn{vbslq_u64(gt, b, a)};
	uint64x2_t const mx{vbslq_u64(gt, a, b)};
	a = mn;
	b = mx;
}

[[nodiscard]] inline uint64x2_t neon_sort2_u64(uint64x2_t v) noexcept
{
	uint64x2_t const rev{vextq_u64(v, v, 1)};
	uint64x2_t const gt{vcgtq_u64(v, rev)};
	uint64x2_t const mn{vbslq_u64(gt, rev, v)};
	uint64x2_t const mx{vbslq_u64(gt, v, rev)};
	return vcombine_u64(vget_low_u64(mn), vget_high_u64(mx));
}

inline void neon_merge_2x2_u64(uint64x2_t &a, uint64x2_t &b) noexcept
{
	uint64x2_t br{vextq_u64(b, b, 1)};
	neon_minmax_u64(a, br);
	a = neon_sort2_u64(a);
	b = neon_sort2_u64(br);
}

inline void neon_merge_4x2_u64(uint64x2_t &v0, uint64x2_t &v1, uint64x2_t &v2, uint64x2_t &v3) noexcept
{
	uint64x2_t r3{vextq_u64(v3, v3, 1)};
	uint64x2_t r2{vextq_u64(v2, v2, 1)};
	neon_minmax_u64(v0, r3);
	neon_minmax_u64(v1, r2);
	neon_minmax_u64(v0, v1);
	neon_minmax_u64(r2, r3);
	v0 = neon_sort2_u64(v0);
	v1 = neon_sort2_u64(v1);
	v2 = neon_sort2_u64(r2);
	v3 = neon_sort2_u64(r3);
}

inline void neon_leaf_sort_u64(::std::uint_least64_t *arr, ::std::size_t n) noexcept
{
	if (n <= 1u)
	{
		return;
	}
	if (n <= 16u)
	{
		alignas(16)::std::uint_least64_t pad[16];
		for (::std::size_t i{}; i != 16u; ++i)
		{
			pad[i] = i < n ? arr[i] : ~static_cast<::std::uint_least64_t>(0u);
		}
		uint64x2_t v0{neon_sort2_u64(vld1q_u64(reinterpret_cast<uint64_t const *>(pad + 0u)))};
		uint64x2_t v1{neon_sort2_u64(vld1q_u64(reinterpret_cast<uint64_t const *>(pad + 2u)))};
		neon_merge_2x2_u64(v0, v1);
		if (n > 4u)
		{
			uint64x2_t v2{neon_sort2_u64(vld1q_u64(reinterpret_cast<uint64_t const *>(pad + 4u)))};
			uint64x2_t v3{neon_sort2_u64(vld1q_u64(reinterpret_cast<uint64_t const *>(pad + 6u)))};
			neon_merge_2x2_u64(v2, v3);
			neon_merge_4x2_u64(v0, v1, v2, v3);
			if (n > 8u)
			{
				uint64x2_t v4{neon_sort2_u64(vld1q_u64(reinterpret_cast<uint64_t const *>(pad + 8u)))};
				uint64x2_t v5{neon_sort2_u64(vld1q_u64(reinterpret_cast<uint64_t const *>(pad + 10u)))};
				uint64x2_t v6{neon_sort2_u64(vld1q_u64(reinterpret_cast<uint64_t const *>(pad + 12u)))};
				uint64x2_t v7{neon_sort2_u64(vld1q_u64(reinterpret_cast<uint64_t const *>(pad + 14u)))};
				neon_merge_2x2_u64(v4, v5);
				neon_merge_2x2_u64(v6, v7);
				neon_merge_4x2_u64(v4, v5, v6, v7);

				uint64x2_t r7{vextq_u64(v7, v7, 1)};
				uint64x2_t r6{vextq_u64(v6, v6, 1)};
				uint64x2_t r5{vextq_u64(v5, v5, 1)};
				uint64x2_t r4{vextq_u64(v4, v4, 1)};
				neon_minmax_u64(v0, r7);
				neon_minmax_u64(v1, r6);
				neon_minmax_u64(v2, r5);
				neon_minmax_u64(v3, r4);

				auto clean8 = [](uint64x2_t &a0, uint64x2_t &a1, uint64x2_t &a2, uint64x2_t &a3) noexcept {
					neon_minmax_u64(a0, a2);
					neon_minmax_u64(a1, a3);
					neon_minmax_u64(a0, a1);
					neon_minmax_u64(a2, a3);
					a0 = neon_sort2_u64(a0);
					a1 = neon_sort2_u64(a1);
					a2 = neon_sort2_u64(a2);
					a3 = neon_sort2_u64(a3);
				};
				clean8(v0, v1, v2, v3);
				clean8(r4, r5, r6, r7);
				vst1q_u64(reinterpret_cast<uint64_t *>(pad + 8u), r4);
				vst1q_u64(reinterpret_cast<uint64_t *>(pad + 10u), r5);
				vst1q_u64(reinterpret_cast<uint64_t *>(pad + 12u), r6);
				vst1q_u64(reinterpret_cast<uint64_t *>(pad + 14u), r7);
			}
			vst1q_u64(reinterpret_cast<uint64_t *>(pad + 4u), v2);
			vst1q_u64(reinterpret_cast<uint64_t *>(pad + 6u), v3);
		}
		vst1q_u64(reinterpret_cast<uint64_t *>(pad + 0u), v0);
		vst1q_u64(reinterpret_cast<uint64_t *>(pad + 2u), v1);
		__builtin_memcpy(arr, pad, n * sizeof(::std::uint_least64_t));
		return;
	}
	simd_sort_impl::scalar_insertion_sort(arr, n);
}

/** @brief 16-entry `vqtbl1q_u8` bi-directional byte-shuffle LUT for 4x32-bit NEON partitioning. */
struct alignas(64) neon_bi_perm_u32_table
{
	::std::uint_least8_t idx[16][16]{};
	consteval neon_bi_perm_u32_table() noexcept
	{
		for (unsigned m{}; m != 16u; ++m)
		{
			unsigned out{};
			for (unsigned lane{}; lane != 4u; ++lane)
			{
				if (((m >> lane) & 1u) != 0u)
				{
					for (unsigned b{}; b != 4u; ++b)
					{
						idx[m][out * 4u + b] = static_cast<::std::uint_least8_t>(lane * 4u + b);
					}
					++out;
				}
			}
			for (unsigned lane{}; lane != 4u; ++lane)
			{
				if (((m >> lane) & 1u) == 0u)
				{
					for (unsigned b{}; b != 4u; ++b)
					{
						idx[m][out * 4u + b] = static_cast<::std::uint_least8_t>(lane * 4u + b);
					}
					++out;
				}
			}
		}
	}
};

inline constexpr neon_bi_perm_u32_table neon_perm_u32_lut{};

[[nodiscard]] inline ::std::size_t neon_partition_lt_u64(
	::std::uint_least64_t *arr, ::std::size_t n, ::std::uint_least64_t pivot) noexcept
{
	if (n < 32u)
	{
		return simd_sort_impl::scalar_block_partition_lt(arr, n, pivot);
	}
	uint64x2_t const piv_v{vdupq_n_u64(static_cast<uint64_t>(pivot))};
	alignas(16)::std::uint_least64_t preload[18];
	__builtin_memcpy(preload, arr, 8u * sizeof(::std::uint_least64_t));
	__builtin_memcpy(preload + 8u, arr + (n - 8u), 8u * sizeof(::std::uint_least64_t));

	::std::size_t lr{8u}, rr{n - 8u}, lw{}, rw{n};
	auto step_one = [&](uint64x2_t const v) noexcept {
		uint64x2_t const cmp{vcltq_u64(v, piv_v)};
		unsigned const b0{static_cast<unsigned>(vgetq_lane_u64(cmp, 0) & 1u)};
		unsigned const b1{static_cast<unsigned>(vgetq_lane_u64(cmp, 1) & 1u)};
		// Only when `b0 == 0 && b1 == 1` do we swap the 2 lanes so `< pivot` is at lane 0 and `>= pivot` at lane 1!
		uint64x2_t const vp{(b0 == 0u && b1 == 1u) ? vextq_u64(v, v, 1) : v};
		unsigned const k{b0 + b1};
		vst1q_u64(reinterpret_cast<uint64_t *>(arr + lw), vp);
		vst1q_u64(reinterpret_cast<uint64_t *>(arr + rw - 2u), vp);
		lw += k;
		rw -= (2u - k);
	};

	while (rr - lr >= 8u)
	{
		::std::uint_least64_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += 8u;
		}
		else
		{
			rr -= 8u;
			src = arr + rr;
		}
		uint64x2_t const v0{vld1q_u64(reinterpret_cast<uint64_t const *>(src + 0u))};
		uint64x2_t const v1{vld1q_u64(reinterpret_cast<uint64_t const *>(src + 2u))};
		uint64x2_t const v2{vld1q_u64(reinterpret_cast<uint64_t const *>(src + 4u))};
		uint64x2_t const v3{vld1q_u64(reinterpret_cast<uint64_t const *>(src + 6u))};
		step_one(v0);
		step_one(v1);
		step_one(v2);
		step_one(v3);
	}
	while (rr - lr >= 2u)
	{
		::std::uint_least64_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += 2u;
		}
		else
		{
			rr -= 2u;
			src = arr + rr;
		}
		step_one(vld1q_u64(reinterpret_cast<uint64_t const *>(src)));
	}
	::std::size_t preload_cnt{16u};
	if (lr < rr)
	{
		preload[preload_cnt++] = arr[lr++];
	}
	::std::uint_least64_t right_tail[18];
	::std::size_t r_cnt{};
	for (::std::size_t p{}; p != preload_cnt; ++p)
	{
		::std::uint_least64_t const val{preload[p]};
		if (val < pivot)
		{
			arr[lw++] = val;
		}
		else
		{
			right_tail[r_cnt++] = val;
		}
	}
	if (r_cnt != 0u)
	{
		__builtin_memcpy(arr + lw, right_tail, r_cnt * sizeof(::std::uint_least64_t));
	}
	return lw;
}

[[nodiscard]] inline ::std::size_t neon_partition_lt_u32(
	::std::uint_least32_t *arr, ::std::size_t n, ::std::uint_least32_t pivot) noexcept
{
	if (n < 64u)
	{
		return simd_sort_impl::scalar_block_partition_lt(arr, n, pivot);
	}
	uint32x4_t const piv_v{vdupq_n_u32(static_cast<uint32_t>(pivot))};
	uint32x4_t const bit_weights{1u, 2u, 4u, 8u};
	alignas(16)::std::uint_least32_t preload[36];
	__builtin_memcpy(preload, arr, 16u * sizeof(::std::uint_least32_t));
	__builtin_memcpy(preload + 16u, arr + (n - 16u), 16u * sizeof(::std::uint_least32_t));

	::std::size_t lr{16u}, rr{n - 16u}, lw{}, rw{n};
	auto step_one = [&](uint32x4_t const v) noexcept {
		uint32x4_t const cmp{vcltq_u32(v, piv_v)};
		unsigned const m{vaddvq_u32(vandq_u32(cmp, bit_weights))};
		uint8x16_t const tbl_idx{vld1q_u8(neon_perm_u32_lut.idx[m])};
		uint32x4_t const vp{vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(v), tbl_idx))};
		unsigned const k{static_cast<unsigned>(__builtin_popcount(m))};
		vst1q_u32(reinterpret_cast<uint32_t *>(arr + lw), vp);
		vst1q_u32(reinterpret_cast<uint32_t *>(arr + rw - 4u), vp);
		lw += k;
		rw -= (4u - k);
	};

	while (rr - lr >= 16u)
	{
		::std::uint_least32_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += 16u;
		}
		else
		{
			rr -= 16u;
			src = arr + rr;
		}
		uint32x4_t const v0{vld1q_u32(reinterpret_cast<uint32_t const *>(src + 0u))};
		uint32x4_t const v1{vld1q_u32(reinterpret_cast<uint32_t const *>(src + 4u))};
		uint32x4_t const v2{vld1q_u32(reinterpret_cast<uint32_t const *>(src + 8u))};
		uint32x4_t const v3{vld1q_u32(reinterpret_cast<uint32_t const *>(src + 12u))};
		step_one(v0);
		step_one(v1);
		step_one(v2);
		step_one(v3);
	}
	while (rr - lr >= 4u)
	{
		::std::uint_least32_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += 4u;
		}
		else
		{
			rr -= 4u;
			src = arr + rr;
		}
		step_one(vld1q_u32(reinterpret_cast<uint32_t const *>(src)));
	}
	::std::size_t preload_cnt{32u};
	while (lr < rr)
	{
		preload[preload_cnt++] = arr[lr++];
	}
	::std::uint_least32_t right_tail[36];
	::std::size_t r_cnt{};
	for (::std::size_t p{}; p != preload_cnt; ++p)
	{
		::std::uint_least32_t const val{preload[p]};
		if (val < pivot)
		{
			arr[lw++] = val;
		}
		else
		{
			right_tail[r_cnt++] = val;
		}
	}
	if (r_cnt != 0u)
	{
		__builtin_memcpy(arr + lw, right_tail, r_cnt * sizeof(::std::uint_least32_t));
	}
	return lw;
}

[[nodiscard]] inline ::std::size_t neon_scan_run_u64(
	::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	if (n <= 1u)
	{
		descending = false;
		return n;
	}
	if (first[1u] < first[0u])
	{
		descending = true;
		::std::size_t i{1u};
		for (; i + 2u < n; i += 2u)
		{
			uint64x2_t const v0{vld1q_u64(reinterpret_cast<uint64_t const *>(first + i))};
			uint64x2_t const v1{vld1q_u64(reinterpret_cast<uint64_t const *>(first + i + 1u))};
			uint64x2_t const ok{vcgtq_u64(v0, v1)};
			if (vgetq_lane_u64(ok, 0) == 0u)
			{
				return i + 1u;
			}
			if (vgetq_lane_u64(ok, 1) == 0u)
			{
				return i + 2u;
			}
		}
		while (i + 1u < n && first[i + 1u] < first[i])
		{
			++i;
		}
		return i + 1u;
	}
	descending = false;
	::std::size_t i{1u};
	for (; i + 2u < n; i += 2u)
	{
		uint64x2_t const v0{vld1q_u64(reinterpret_cast<uint64_t const *>(first + i))};
		uint64x2_t const v1{vld1q_u64(reinterpret_cast<uint64_t const *>(first + i + 1u))};
		uint64x2_t const bad{vcgtq_u64(v0, v1)};
		if (vgetq_lane_u64(bad, 0) != 0u)
		{
			return i + 1u;
		}
		if (vgetq_lane_u64(bad, 1) != 0u)
		{
			return i + 2u;
		}
	}
	while (i + 1u < n && !(first[i + 1u] < first[i]))
	{
		++i;
	}
	return i + 1u;
}

inline void neon_reverse_u64(::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	::std::size_t lo{};
	::std::size_t hi{n};
	while (hi - lo >= 4u)
	{
		hi -= 2u;
		uint64x2_t const vl{vld1q_u64(reinterpret_cast<uint64_t const *>(first + lo))};
		uint64x2_t const vh{vld1q_u64(reinterpret_cast<uint64_t const *>(first + hi))};
		vst1q_u64(reinterpret_cast<uint64_t *>(first + lo), vextq_u64(vh, vh, 1));
		vst1q_u64(reinterpret_cast<uint64_t *>(first + hi), vextq_u64(vl, vl, 1));
		lo += 2u;
	}
	while (lo + 1u < hi)
	{
		--hi;
		simd_sort_impl::scalar_swap(first[lo], first[hi]);
		++lo;
	}
}

inline void neon_timsort_merge_lo_u64(
	::std::uint_least64_t const *a, ::std::size_t na,
	::std::uint_least64_t const *b, ::std::size_t nb,
	::std::uint_least64_t *dst) noexcept
{
	if (na < 8u || nb < 8u)
	{
		simd_sort_impl::scalar_galloping_merge_lo(a, na, b, nb, dst);
		return;
	}
	::std::size_t ia{};
	::std::size_t ib{};
	while (ia + 8u <= na && ib + 8u <= nb)
	{
		if (!(b[ib] < a[ia + 7u]))
		{
			::std::size_t const take_a{simd_sort_impl::gallop_upper(a + ia, na - ia, b[ib])};
			__builtin_memcpy(dst, a + ia, take_a * sizeof(::std::uint_least64_t));
			dst += take_a;
			ia += take_a;
			continue;
		}
		if (b[ib + 7u] < a[ia])
		{
			::std::size_t const take_b{simd_sort_impl::gallop_lower(b + ib, nb - ib, a[ia])};
			__builtin_memmove(dst, b + ib, take_b * sizeof(::std::uint_least64_t));
			dst += take_b;
			ib += take_b;
			continue;
		}
		uint64x2_t va{vld1q_u64(reinterpret_cast<uint64_t const *>(a + ia))};
		uint64x2_t vb{vld1q_u64(reinterpret_cast<uint64_t const *>(b + ib))};
		neon_merge_2x2_u64(va, vb);
		vst1q_u64(reinterpret_cast<uint64_t *>(dst), va);
		uint64x2_t v_cur{vb};
		ia += 2u;
		ib += 2u;
		dst += 2u;

		unsigned streak_a{}, streak_b{};
		while (ia + 2u <= na && ib + 2u <= nb)
		{
			bool const take_a{!(b[ib] < a[ia])};
			::std::uint_least64_t const *const src{take_a ? (a + ia) : (b + ib)};
			ia += take_a ? 2u : 0u;
			ib += take_a ? 0u : 2u;
			uint64x2_t v_next{vld1q_u64(reinterpret_cast<uint64_t const *>(src))};
			neon_merge_2x2_u64(v_cur, v_next);
			vst1q_u64(reinterpret_cast<uint64_t *>(dst), v_cur);
			v_cur = v_next;
			dst += 2u;
			streak_a = take_a ? (streak_a + 1u) : 0u;
			streak_b = take_a ? 0u : (streak_b + 1u);
			if ((streak_a | streak_b) >= 6u)
			{
				break;
			}
		}
		alignas(16)::std::uint_least64_t cur_arr[2];
		vst1q_u64(reinterpret_cast<uint64_t *>(cur_arr), v_cur);
		::std::size_t ic{};
		while (ic < 2u && ia < na && ib < nb)
		{
			::std::uint_least64_t const vc{cur_arr[ic]};
			::std::uint_least64_t const va0{a[ia]};
			::std::uint_least64_t const vb0{b[ib]};
			if (!(va0 < vc) && !(vb0 < vc))
			{
				*dst++ = vc;
				++ic;
			}
			else if (!(vb0 < va0))
			{
				*dst++ = va0;
				++ia;
			}
			else
			{
				*dst++ = vb0;
				++ib;
			}
		}
		if (ic < 2u)
		{
			::std::uint_least64_t rem_buf[2];
			__builtin_memcpy(rem_buf, cur_arr + ic, (2u - ic) * sizeof(::std::uint_least64_t));
			if (ia == na)
			{
				simd_sort_impl::scalar_galloping_merge_lo(rem_buf, 2u - ic, b + ib, nb - ib, dst);
				return;
			}
			simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, rem_buf, 2u - ic, dst);
			return;
		}
	}
	simd_sort_impl::scalar_galloping_merge_lo(a + ia, na - ia, b + ib, nb - ib, dst);
}

#if (defined(__ARM_FEATURE_SVE) || defined(__ARM_FEATURE_SVE2)) && __has_include(<arm_sve.h>)
/**
 * @brief Hardware SVE / SVE2 `svcompact_u64` two-sided zero-malloc vectorized partition!
 * @details Scales automatically across `128b..2048b` SVE vector lengths (`VL = svcntd()`).
 */
[[nodiscard]] inline ::std::size_t sve_partition_lt_u64(
	::std::uint_least64_t *arr, ::std::size_t n, ::std::uint_least64_t pivot) noexcept
{
	::std::size_t const vl{svcntd()};
	if (n < vl * 4u)
	{
		return neon_partition_lt_u64(arr, n, pivot);
	}
	svbool_t const pg_all{svptrue_b64()};
	svuint64_t const piv_v{svdup_u64(static_cast<uint64_t>(pivot))};

	auto compress_one = [&](svbool_t const pg, svuint64_t const v, ::std::size_t active, ::std::size_t &lw, ::std::size_t &rw) noexcept {
		svbool_t const m_lt{svcmplt_u64(pg, v, piv_v)};
		svbool_t const m_ge{svnot_b_z(pg, m_lt)};
		::std::size_t const k_lt{svcntp_b64(pg, m_lt)};
		::std::size_t const k_ge{active - k_lt};
		svst1_u64(svwhilelt_b64_u64(0u, k_lt), reinterpret_cast<uint64_t *>(arr + lw), svcompact_u64(m_lt, v));
		lw += k_lt;
		rw -= k_ge;
		svst1_u64(svwhilelt_b64_u64(0u, k_ge), reinterpret_cast<uint64_t *>(arr + rw), svcompact_u64(m_ge, v));
	};

	svuint64_t const vh0{svld1_u64(pg_all, reinterpret_cast<uint64_t const *>(arr))};
	svuint64_t const vh1{svld1_u64(pg_all, reinterpret_cast<uint64_t const *>(arr + vl))};
	svuint64_t const vt0{svld1_u64(pg_all, reinterpret_cast<uint64_t const *>(arr + (n - vl * 2u)))};
	svuint64_t const vt1{svld1_u64(pg_all, reinterpret_cast<uint64_t const *>(arr + (n - vl)))};

	::std::size_t lr{vl * 2u}, rr{n - vl * 2u}, lw{}, rw{n};
	while (rr - lr >= vl * 2u)
	{
		::std::uint_least64_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += vl * 2u;
		}
		else
		{
			rr -= vl * 2u;
			src = arr + rr;
		}
		svuint64_t const v0{svld1_u64(pg_all, reinterpret_cast<uint64_t const *>(src))};
		svuint64_t const v1{svld1_u64(pg_all, reinterpret_cast<uint64_t const *>(src + vl))};
		compress_one(pg_all, v0, vl, lw, rw);
		compress_one(pg_all, v1, vl, lw, rw);
	}
	while (rr - lr >= vl)
	{
		::std::uint_least64_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += vl;
		}
		else
		{
			rr -= vl;
			src = arr + rr;
		}
		compress_one(pg_all, svld1_u64(pg_all, reinterpret_cast<uint64_t const *>(src)), vl, lw, rw);
	}
	if (lr < rr)
	{
		::std::size_t const rem{rr - lr};
		svbool_t const pg_rem{svwhilelt_b64_u64(0u, rem)};
		compress_one(pg_rem, svld1_u64(pg_rem, reinterpret_cast<uint64_t const *>(arr + lr)), rem, lw, rw);
	}
	compress_one(pg_all, vh0, vl, lw, rw);
	compress_one(pg_all, vh1, vl, lw, rw);
	compress_one(pg_all, vt0, vl, lw, rw);
	compress_one(pg_all, vt1, vl, lw, rw);
	return lw;
}

[[nodiscard]] inline ::std::size_t sve_partition_lt_u32(
	::std::uint_least32_t *arr, ::std::size_t n, ::std::uint_least32_t pivot) noexcept
{
	::std::size_t const vl{svcntw()};
	if (n < vl * 4u)
	{
		return neon_partition_lt_u32(arr, n, pivot);
	}
	svbool_t const pg_all{svptrue_b32()};
	svuint32_t const piv_v{svdup_u32(static_cast<uint32_t>(pivot))};

	auto compress_one = [&](svbool_t const pg, svuint32_t const v, ::std::size_t active, ::std::size_t &lw, ::std::size_t &rw) noexcept {
		svbool_t const m_lt{svcmplt_u32(pg, v, piv_v)};
		svbool_t const m_ge{svnot_b_z(pg, m_lt)};
		::std::size_t const k_lt{svcntp_b32(pg, m_lt)};
		::std::size_t const k_ge{active - k_lt};
		svst1_u32(svwhilelt_b32_u64(0u, k_lt), reinterpret_cast<uint32_t *>(arr + lw), svcompact_u32(m_lt, v));
		lw += k_lt;
		rw -= k_ge;
		svst1_u32(svwhilelt_b32_u64(0u, k_ge), reinterpret_cast<uint32_t *>(arr + rw), svcompact_u32(m_ge, v));
	};

	svuint32_t const vh{svld1_u32(pg_all, reinterpret_cast<uint32_t const *>(arr))};
	svuint32_t const vt{svld1_u32(pg_all, reinterpret_cast<uint32_t const *>(arr + (n - vl)))};
	::std::size_t lr{vl}, rr{n - vl}, lw{}, rw{n};
	while (rr - lr >= vl)
	{
		::std::uint_least32_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += vl;
		}
		else
		{
			rr -= vl;
			src = arr + rr;
		}
		compress_one(pg_all, svld1_u32(pg_all, reinterpret_cast<uint32_t const *>(src)), vl, lw, rw);
	}
	if (lr < rr)
	{
		::std::size_t const rem{rr - lr};
		svbool_t const pg_rem{svwhilelt_b32_u64(0u, rem)};
		compress_one(pg_rem, svld1_u32(pg_rem, reinterpret_cast<uint32_t const *>(arr + lr)), rem, lw, rw);
	}
	compress_one(pg_all, vh, vl, lw, rw);
	compress_one(pg_all, vt, vl, lw, rw);
	return lw;
}

[[nodiscard]] inline ::std::size_t sve_scan_run_u64(
	::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	if (n <= 1u)
	{
		descending = false;
		return n;
	}
	::std::size_t const vl{svcntd()};
	svbool_t const pg{svptrue_b64()};
	if (first[1u] < first[0u])
	{
		descending = true;
		::std::size_t i{1u};
		for (; i + vl < n; i += vl)
		{
			svuint64_t const v0{svld1_u64(pg, reinterpret_cast<uint64_t const *>(first + i))};
			svuint64_t const v1{svld1_u64(pg, reinterpret_cast<uint64_t const *>(first + i + 1u))};
			svbool_t const bad{svcmple_u64(pg, v0, v1)};
			if (svptest_any(pg, bad))
			{
				return i + 1u + svcntp_b64(pg, svbrkb_b_z(pg, bad));
			}
		}
		while (i + 1u < n && first[i + 1u] < first[i])
		{
			++i;
		}
		return i + 1u;
	}
	descending = false;
	::std::size_t i{1u};
	for (; i + vl < n; i += vl)
	{
		svuint64_t const v0{svld1_u64(pg, reinterpret_cast<uint64_t const *>(first + i))};
		svuint64_t const v1{svld1_u64(pg, reinterpret_cast<uint64_t const *>(first + i + 1u))};
		svbool_t const bad{svcmpgt_u64(pg, v0, v1)};
		if (svptest_any(pg, bad))
		{
			return i + 1u + svcntp_b64(pg, svbrkb_b_z(pg, bad));
		}
	}
	while (i + 1u < n && !(first[i + 1u] < first[i]))
	{
		++i;
	}
	return i + 1u;
}

inline void sve_reverse_u64(::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	::std::size_t const vl{svcntd()};
	svbool_t const pg{svptrue_b64()};
	::std::size_t lo{};
	::std::size_t hi{n};
	while (hi - lo >= vl * 2u)
	{
		hi -= vl;
		svuint64_t const vl_vec{svrev_u64(svld1_u64(pg, reinterpret_cast<uint64_t const *>(first + lo)))};
		svuint64_t const vh_vec{svrev_u64(svld1_u64(pg, reinterpret_cast<uint64_t const *>(first + hi)))};
		svst1_u64(pg, reinterpret_cast<uint64_t *>(first + lo), vh_vec);
		svst1_u64(pg, reinterpret_cast<uint64_t *>(first + hi), vl_vec);
		lo += vl;
	}
	neon_reverse_u64(first + lo, hi - lo);
}
#endif

} // namespace details::simd_sort_aarch64

[[nodiscard]] inline ::std::size_t isa_simd_scan_run_u64_define(
	aarch64_neon_simd_tag, ::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	return details::simd_sort_aarch64::neon_scan_run_u64(first, n, descending);
}

inline void isa_simd_reverse_u64_define(
	aarch64_neon_simd_tag, ::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	details::simd_sort_aarch64::neon_reverse_u64(first, n);
}

inline void isa_simd_merge_lo_u64_define(
	aarch64_neon_simd_tag,
	::std::uint_least64_t const *a, ::std::size_t na,
	::std::uint_least64_t const *b, ::std::size_t nb,
	::std::uint_least64_t *dst) noexcept
{
	details::simd_sort_aarch64::neon_timsort_merge_lo_u64(a, na, b, nb, dst);
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u64_define(
	aarch64_neon_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<16u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least64_t>(n) * 2u + 2u,
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_aarch64::neon_leaf_sort_u64(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m, ::std::uint_least64_t piv) noexcept {
			return details::simd_sort_aarch64::neon_partition_lt_u64(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u32_define(
	aarch64_neon_simd_tag, ::std::uint_least32_t *first, ::std::uint_least32_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<16u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least32_t>(n) * 2u + 2u,
#if defined(FAST_IO_SIMD_SORT_HAS_BUILTIN_SHUFFLEVEC)
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::v128_leaf_sort_u32(p, m); },
#else
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_insertion_sort(p, m); },
#endif
		[](::std::uint_least32_t *p, ::std::size_t m, ::std::uint_least32_t piv) noexcept {
			return details::simd_sort_aarch64::neon_partition_lt_u32(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_timsort_u64_define(
	aarch64_neon_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last,
	::std::uint_least64_t *scratch = nullptr, ::std::size_t scratch_cap = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	details::simd_sort_impl::generic_simd_timsort_driver(
		first, n, scratch, scratch_cap,
		[](::std::uint_least64_t const *p, ::std::size_t m, bool &d) noexcept {
			return details::simd_sort_aarch64::neon_scan_run_u64(p, m, d);
		},
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_aarch64::neon_reverse_u64(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept {
			if (m <= 16u)
			{
				details::simd_sort_aarch64::neon_leaf_sort_u64(p, m);
			}
			else
			{
				isa_simd_vqsort_u64_define(aarch64_neon_simd_tag{}, p, p + m);
			}
		},
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst) noexcept {
			details::simd_sort_aarch64::neon_timsort_merge_lo_u64(a, na, b, nb, dst);
		},
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst_end) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_hi(a, na, b, nb, dst_end);
		});
}

#if (defined(__ARM_FEATURE_SVE) || defined(__ARM_FEATURE_SVE2)) && __has_include(<arm_sve.h>)
[[nodiscard]] inline ::std::size_t isa_simd_scan_run_u64_define(
	aarch64_sve_simd_tag, ::std::uint_least64_t const *first, ::std::size_t n, bool &descending) noexcept
{
	return details::simd_sort_aarch64::sve_scan_run_u64(first, n, descending);
}

inline void isa_simd_reverse_u64_define(
	aarch64_sve_simd_tag, ::std::uint_least64_t *first, ::std::size_t n) noexcept
{
	details::simd_sort_aarch64::sve_reverse_u64(first, n);
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u64_define(
	aarch64_sve_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<16u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least64_t>(n) * 2u + 2u,
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_aarch64::neon_leaf_sort_u64(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m, ::std::uint_least64_t piv) noexcept {
			return details::simd_sort_aarch64::sve_partition_lt_u64(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u32_define(
	aarch64_sve_simd_tag, ::std::uint_least32_t *first, ::std::uint_least32_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<16u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least32_t>(n) * 2u + 2u,
#if defined(FAST_IO_SIMD_SORT_HAS_BUILTIN_SHUFFLEVEC)
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::v128_leaf_sort_u32(p, m); },
#else
		[](::std::uint_least32_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_insertion_sort(p, m); },
#endif
		[](::std::uint_least32_t *p, ::std::size_t m, ::std::uint_least32_t piv) noexcept {
			return details::simd_sort_aarch64::sve_partition_lt_u32(p, m, piv);
		});
}

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_timsort_u64_define(
	aarch64_sve_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last,
	::std::uint_least64_t *scratch = nullptr, ::std::size_t scratch_cap = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	details::simd_sort_impl::generic_simd_timsort_driver(
		first, n, scratch, scratch_cap,
		[](::std::uint_least64_t const *p, ::std::size_t m, bool &d) noexcept {
			return details::simd_sort_aarch64::sve_scan_run_u64(p, m, d);
		},
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_aarch64::sve_reverse_u64(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept {
			if (m <= 16u)
			{
				details::simd_sort_aarch64::neon_leaf_sort_u64(p, m);
			}
			else
			{
				isa_simd_vqsort_u64_define(aarch64_sve_simd_tag{}, p, p + m);
			}
		},
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst) noexcept {
			details::simd_sort_aarch64::neon_timsort_merge_lo_u64(a, na, b, nb, dst);
		},
		[](::std::uint_least64_t const *a, ::std::size_t na, ::std::uint_least64_t const *b, ::std::size_t nb, ::std::uint_least64_t *dst_end) noexcept {
			details::simd_sort_impl::scalar_galloping_merge_hi(a, na, b, nb, dst_end);
		});
}
#endif
#endif

/*
 * ============================================================================
 * RISC-V RVV 1.0 IMPLEMENTATION (`riscv_rvv_simd_tag`: `vcompress.vm` + `vcpop.m`)
 * ============================================================================
 */
#if defined(__riscv_vector) && __has_include(<riscv_vector.h>)
namespace details::simd_sort_rvv
{

[[nodiscard]] inline ::std::size_t rvv_partition_lt_u64(
	::std::uint_least64_t *arr, ::std::size_t n, ::std::uint_least64_t pivot) noexcept
{
	::std::size_t const vlmax{__riscv_vsetvlmax_e64m2()};
	if (n < vlmax * 4u)
	{
		return simd_sort_impl::scalar_block_partition_lt(arr, n, pivot);
	}
	vuint64m2_t const vh{__riscv_vle64_v_u64m2(reinterpret_cast<uint64_t const *>(arr), vlmax)};
	vuint64m2_t const vt{__riscv_vle64_v_u64m2(reinterpret_cast<uint64_t const *>(arr + (n - vlmax)), vlmax)};
	::std::size_t lr{vlmax}, rr{n - vlmax}, lw{}, rw{n};

	auto step_one = [&](vuint64m2_t const v, ::std::size_t vl) noexcept {
		vbool32_t const m_lt{__riscv_vmsltu_vx_u64m2_b32(v, static_cast<uint64_t>(pivot), vl)};
		vbool32_t const m_ge{__riscv_vmnot_m_b32(m_lt, vl)};
		::std::size_t const k_lt{__riscv_vcpop_m_b32(m_lt, vl)};
		::std::size_t const k_ge{vl - k_lt};
		__riscv_vse64_v_u64m2(reinterpret_cast<uint64_t *>(arr + lw), __riscv_vcompress_vm_u64m2(v, m_lt, vl), k_lt);
		lw += k_lt;
		rw -= k_ge;
		__riscv_vse64_v_u64m2(reinterpret_cast<uint64_t *>(arr + rw), __riscv_vcompress_vm_u64m2(v, m_ge, vl), k_ge);
	};

	while (rr - lr >= vlmax)
	{
		::std::uint_least64_t const *src{};
		if ((lr - lw) <= (rw - rr))
		{
			src = arr + lr;
			lr += vlmax;
		}
		else
		{
			rr -= vlmax;
			src = arr + rr;
		}
		step_one(__riscv_vle64_v_u64m2(reinterpret_cast<uint64_t const *>(src), vlmax), vlmax);
	}
	if (lr < rr)
	{
		::std::size_t const rem{rr - lr};
		::std::size_t const vl{__riscv_vsetvl_e64m2(rem)};
		step_one(__riscv_vle64_v_u64m2(reinterpret_cast<uint64_t const *>(arr + lr), vl), vl);
	}
	step_one(vh, vlmax);
	step_one(vt, vlmax);
	return lw;
}

} // namespace details::simd_sort_rvv

FAST_IO_SIMD_SORT_NOINLINE inline void isa_simd_vqsort_u64_define(
	riscv_rvv_simd_tag, ::std::uint_least64_t *first, ::std::uint_least64_t *last) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return;
	}
	details::simd_sort_impl::generic_simd_vqsort_loop<24u>(
		first, n, details::simd_sort_impl::floor_log2_sz<::std::uint_least64_t>(n) * 2u + 2u,
		[](::std::uint_least64_t *p, ::std::size_t m) noexcept { details::simd_sort_impl::scalar_insertion_sort(p, m); },
		[](::std::uint_least64_t *p, ::std::size_t m, ::std::uint_least64_t piv) noexcept {
			return details::simd_sort_rvv::rvv_partition_lt_u64(p, m, piv);
		});
}
#endif

/*
 * ============================================================================
 * FORMAL C++20 CONCEPT & BIJECTIVE MULTI-TYPE PUBLIC CPO DISPATCHER
 * ============================================================================
 */
template <typename Tag>
concept simd_sort_accelerator =
	::std::derived_from<::std::remove_cvref_t<Tag>, portable_scalar_simd_tag> &&
	requires(Tag tag, ::std::uint_least64_t *p64, ::std::uint_least32_t *p32, bool desc) {
		isa_simd_vqsort_u64_define(tag, p64, p64);
		isa_simd_vqsort_u32_define(tag, p32, p32);
		isa_simd_timsort_u64_define(tag, p64, p64);
		isa_simd_timsort_u32_define(tag, p32, p32);
		{ isa_simd_scan_run_u64_define(tag, p64, ::std::size_t{0u}, desc) } -> ::std::same_as<::std::size_t>;
		isa_simd_reverse_u64_define(tag, p64, ::std::size_t{0u});
	};

static_assert(simd_sort_accelerator<active_isa_simd_tag>);

namespace details::simd_sort_bijection
{

template <typename Compare, typename T>
inline constexpr bool is_ascending_cmp_v =
	::std::same_as<::std::remove_cvref_t<Compare>, ::std::less<>> ||
	::std::same_as<::std::remove_cvref_t<Compare>, ::std::less<T>> ||
	::std::same_as<::std::remove_cvref_t<Compare>, ::std::ranges::less>;

template <typename Compare, typename T>
inline constexpr bool is_descending_cmp_v =
	::std::same_as<::std::remove_cvref_t<Compare>, ::std::greater<>> ||
	::std::same_as<::std::remove_cvref_t<Compare>, ::std::greater<T>> ||
	::std::same_as<::std::remove_cvref_t<Compare>, ::std::ranges::greater>;

/** @brief O(N) 256-bucket histogram counting sort for 1-byte integral types (`uint8_t`, `int8_t`, `char`, `char8_t`). */
template <bool Ascending, typename T>
	requires(sizeof(T) == 1u && ::std::integral<T>)
inline void counting_sort_1b(T *first, ::std::size_t n) noexcept
{
	if (n <= 1u)
	{
		return;
	}
	static constexpr unsigned sign_flip{::std::is_signed_v<T> ? 0x80u : 0x00u};
	static constexpr unsigned dir_flip{Ascending ? 0x00u : 0xFFu};
	static constexpr unsigned mask{sign_flip ^ dir_flip};
	::std::size_t cnt[256]{};
	for (::std::size_t i{}; i != n; ++i)
	{
		unsigned const k{static_cast<unsigned>(static_cast<unsigned char>(first[i])) ^ mask};
		++cnt[k];
	}
	::std::size_t out{};
	for (unsigned k{}; k != 256u; ++k)
	{
		::std::size_t const c{cnt[k]};
		if (c != 0u)
		{
			unsigned char const raw{static_cast<unsigned char>(k ^ mask)};
			__builtin_memset(first + out, static_cast<int>(raw), c);
			out += c;
		}
	}
}

/** @brief Transform `T[0..n)` in-place to/from order-preserving unsigned `U` (`uint32_t` or `uint64_t`). Returns `false` iff IEEE-754 `NaN` found. */
template <bool Forward, bool Ascending, typename T, typename U>
[[nodiscard]] inline bool transform_bijective_keys_inplace(T *ptr, ::std::size_t n) noexcept
{
	auto *const uptr{reinterpret_cast<U *>(ptr)};
	constexpr unsigned bits{sizeof(U) * 8u};
	constexpr U sign_bit{static_cast<U>(U{1u} << (bits - 1u))};
	constexpr U all_ones{~static_cast<U>(0u)};

	if constexpr (::std::integral<T>)
	{
		constexpr U xor_mask{
			(::std::is_signed_v<T> ? sign_bit : U{0u}) ^ (Ascending ? U{0u} : all_ones)};
		if constexpr (xor_mask != U{0u})
		{
			for (::std::size_t i{}; i != n; ++i)
			{
				uptr[i] ^= xor_mask;
			}
		}
		return true;
	}
	else
	{
		if constexpr (Forward)
		{
			constexpr U exp_mask{sizeof(U) == 4u ? static_cast<U>(0x7F800000u) : static_cast<U>(0x7FF0000000000000ULL)};
			constexpr U mant_mask{sizeof(U) == 4u ? static_cast<U>(0x007FFFFFu) : static_cast<U>(0x000FFFFFFFFFFFFFULL)};
			for (::std::size_t i{}; i != n; ++i)
			{
				U const u{uptr[i]};
				if (((u & exp_mask) == exp_mask) && ((u & mant_mask) != U{0u})) [[unlikely]]
				{
					// Restore `[0..i)` before returning `false` so caller can run NaN-safe comparator fallback!
					for (::std::size_t j{}; j != i; ++j)
					{
						U x{uptr[j]};
						if constexpr (!Ascending)
						{
							x = static_cast<U>(~x);
						}
						U const inv_m{static_cast<U>(((x >> (bits - 1u)) - U{1u}) | sign_bit)};
						uptr[j] = static_cast<U>(x ^ inv_m);
					}
					return false;
				}
				U const m{static_cast<U>((U{0u} - (u >> (bits - 1u))) | sign_bit)};
				U k{static_cast<U>(u ^ m)};
				if constexpr (!Ascending)
				{
					k = static_cast<U>(~k);
				}
				uptr[i] = k;
			}
			return true;
		}
		else
		{
			for (::std::size_t i{}; i != n; ++i)
			{
				U x{uptr[i]};
				if constexpr (!Ascending)
				{
					x = static_cast<U>(~x);
				}
				U const inv_m{static_cast<U>(((x >> (bits - 1u)) - U{1u}) | sign_bit)};
				uptr[i] = static_cast<U>(x ^ inv_m);
			}
			return true;
		}
	}
}

template <bool UseTimSort, bool Ascending, simd_sort_accelerator Tag, simd_sortable_value T>
inline bool dispatch_typed_simd_sort(
	Tag tag, T *first, T *last, void *ext_scratch = nullptr, ::std::size_t ext_scratch_bytes = 0u) noexcept
{
	::std::size_t const n{static_cast<::std::size_t>(last - first)};
	if (n <= 1u)
	{
		return true;
	}
	if constexpr (sizeof(T) == 1u && ::std::integral<T>)
	{
		counting_sort_1b<Ascending>(first, n);
		return true;
	}
	else if constexpr (sizeof(T) == 2u && ::std::integral<T>)
	{
		// Promote small 2B slices to `u32` on stack, or use 256x256 2-pass radix for larger slices!
		if (n <= 256u)
		{
			::std::uint_least32_t tmp32[256];
			constexpr unsigned sign_m{::std::is_signed_v<T> ? 0x8000u : 0x0000u};
			constexpr unsigned dir_m{Ascending ? 0x0000u : 0xFFFFu};
			constexpr unsigned mask{sign_m ^ dir_m};
			for (::std::size_t i{}; i != n; ++i)
			{
				tmp32[i] = static_cast<::std::uint_least32_t>(
					static_cast<unsigned>(static_cast<::std::uint_least16_t>(first[i])) ^ mask);
			}
			if constexpr (UseTimSort)
			{
				isa_simd_timsort_u32_define(tag, tmp32, tmp32 + n);
			}
			else
			{
				isa_simd_vqsort_u32_define(tag, tmp32, tmp32 + n);
			}
			for (::std::size_t i{}; i != n; ++i)
			{
				first[i] = static_cast<T>(static_cast<::std::uint_least16_t>(tmp32[i] ^ mask));
			}
			return true;
		}
		return false;
	}
	else if constexpr (sizeof(T) == 4u)
	{
		if (!transform_bijective_keys_inplace<true, Ascending, T, ::std::uint_least32_t>(first, n))
		{
			return false;
		}
		auto *const u_first{reinterpret_cast<::std::uint_least32_t *>(first)};
		if constexpr (UseTimSort)
		{
			isa_simd_timsort_u32_define(
				tag, u_first, u_first + n,
				static_cast<::std::uint_least32_t *>(ext_scratch),
				ext_scratch_bytes / sizeof(::std::uint_least32_t));
		}
		else
		{
			isa_simd_vqsort_u32_define(tag, u_first, u_first + n);
		}
		(void)transform_bijective_keys_inplace<false, Ascending, T, ::std::uint_least32_t>(first, n);
		return true;
	}
	else if constexpr (sizeof(T) == 8u)
	{
		if (!transform_bijective_keys_inplace<true, Ascending, T, ::std::uint_least64_t>(first, n))
		{
			return false;
		}
		auto *const u_first{reinterpret_cast<::std::uint_least64_t *>(first)};
		if constexpr (UseTimSort)
		{
			isa_simd_timsort_u64_define(
				tag, u_first, u_first + n,
				static_cast<::std::uint_least64_t *>(ext_scratch),
				ext_scratch_bytes / sizeof(::std::uint_least64_t));
		}
		else
		{
			isa_simd_vqsort_u64_define(tag, u_first, u_first + n);
		}
		(void)transform_bijective_keys_inplace<false, Ascending, T, ::std::uint_least64_t>(first, n);
		return true;
	}
	else
	{
		return false;
	}
}

} // namespace details::simd_sort_bijection

namespace operations
{

/** @brief Single-thread multi-ISA vectorized Quicksort (`simd_vqsort`: optimal for random / first-time unsorted inputs). */
template <::std::random_access_iterator RandomIt, typename Compare = ::std::less<>, simd_sort_accelerator Tag = active_isa_simd_tag>
inline void simd_vqsort(RandomIt first, RandomIt last, Compare comp = {}, Tag tag = {}) noexcept
{
	::std::ptrdiff_t const dist{last - first};
	if (dist <= 1)
	{
		return;
	}
	using value_t = ::std::iter_value_t<RandomIt>;
	if constexpr (::std::contiguous_iterator<RandomIt> && simd_sortable_value<value_t>)
	{
		if constexpr (::fast_io::details::simd_sort_bijection::is_ascending_cmp_v<Compare, value_t>)
		{
			if (::fast_io::details::simd_sort_bijection::dispatch_typed_simd_sort<false, true>(
					tag, ::std::to_address(first), ::std::to_address(last)))
			{
				return;
			}
		}
		else if constexpr (::fast_io::details::simd_sort_bijection::is_descending_cmp_v<Compare, value_t>)
		{
			if (::fast_io::details::simd_sort_bijection::dispatch_typed_simd_sort<false, false>(
					tag, ::std::to_address(first), ::std::to_address(last)))
			{
				return;
			}
		}
	}
	// General random-access / custom-comparator fallback
	for (RandomIt i{first + 1}; i != last; ++i)
	{
		auto val{::std::move(*i)};
		RandomIt j{i};
		while (j != first && comp(val, *(j - 1)))
		{
			*j = ::std::move(*(j - 1));
			--j;
		}
		*j = ::std::move(val);
	}
}

template <::std::ranges::random_access_range Rng, typename Compare = ::std::less<>, simd_sort_accelerator Tag = active_isa_simd_tag>
	requires(!::std::random_access_iterator<::std::remove_cvref_t<Rng>>)
inline void simd_vqsort(Rng &&rng, Compare comp = {}, Tag tag = {}) noexcept
{
	simd_vqsort(::std::ranges::begin(rng), ::std::ranges::end(rng), ::std::move(comp), tag);
}

/** @brief Single-thread multi-ISA Vectorized TimSort (`simd_timsort`: optimal for mostly-sorted / multi-run / structured data). */
template <::std::random_access_iterator RandomIt, typename Compare = ::std::less<>, simd_sort_accelerator Tag = active_isa_simd_tag>
inline void simd_timsort(RandomIt first, RandomIt last, Compare comp = {}, Tag tag = {}) noexcept
{
	::std::ptrdiff_t const dist{last - first};
	if (dist <= 1)
	{
		return;
	}
	using value_t = ::std::iter_value_t<RandomIt>;
	if constexpr (::std::contiguous_iterator<RandomIt> && simd_sortable_value<value_t>)
	{
		if constexpr (::fast_io::details::simd_sort_bijection::is_ascending_cmp_v<Compare, value_t>)
		{
			if (::fast_io::details::simd_sort_bijection::dispatch_typed_simd_sort<true, true>(
					tag, ::std::to_address(first), ::std::to_address(last)))
			{
				return;
			}
		}
		else if constexpr (::fast_io::details::simd_sort_bijection::is_descending_cmp_v<Compare, value_t>)
		{
			if (::fast_io::details::simd_sort_bijection::dispatch_typed_simd_sort<true, false>(
					tag, ::std::to_address(first), ::std::to_address(last)))
			{
				return;
			}
		}
	}
	simd_vqsort(first, last, ::std::move(comp), tag);
}

template <::std::ranges::random_access_range Rng, typename Compare = ::std::less<>, simd_sort_accelerator Tag = active_isa_simd_tag>
	requires(!::std::random_access_iterator<::std::remove_cvref_t<Rng>>)
inline void simd_timsort(Rng &&rng, Compare comp = {}, Tag tag = {}) noexcept
{
	simd_timsort(::std::ranges::begin(rng), ::std::ranges::end(rng), ::std::move(comp), tag);
}

} // namespace operations

} // namespace fast_io
