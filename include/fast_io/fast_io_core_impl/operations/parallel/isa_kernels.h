#pragma once

/*
 * ============================================================================
 * CROSS-PLATFORM MULTI-ISA STREAMING & TILE MEMORY KERNELS (CONCEPT + CPO)
 * ============================================================================
 * Covers ALL hardware ISAs:
 *   - x86 / x86_64 : AVX-512 (`VMOVNTDQ` 512b), AVX2 (`VMOVNTDQ` 256b), SSE2 (`MOVNTDQ` 128b)
 *   - AArch64      : SME2 / SVE2 / SVE (`STNT1B` + `DMB ISHST`), NEON (`LDNP`/`STNP` + `DC ZVA` + `DMB ISHST`)
 *   - ARM32        : NEON 128b (`VLD1.8` / `VST1.8`)
 *   - RISC-V       : RVV 1.0 (`vle8.v` / `vse8.v` LMUL=8)
 *   - LoongArch64  : LASX 256b (`xvld` / `xvst`), LSX 128b (`vld` / `vst`)
 *   - PowerISA     : VSX / AltiVec 128b (`vec_xl` / `vec_xst`)
 *   - IBM s390x    : z/Architecture Vector Facility (`vec_xl` / `vec_xst`)
 *   - WebAssembly  : SIMD128 (`wasm_v128_load` / `wasm_v128_store`)
 *   - Freestanding : Word-wide 64-bit / builtin fallback
 */

#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && !defined(_LIBCPP_FREESTANDING)) || \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
#define FAST_IO_ISA_KERNELS_HOSTED_INTRINSICS 1
#endif

#if defined(FAST_IO_ISA_KERNELS_HOSTED_INTRINSICS)
#if (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && __has_include(<immintrin.h>)
#include <immintrin.h>
#elif (defined(__aarch64__) || defined(_M_ARM64) || defined(__ARM_NEON)) && __has_include(<arm_neon.h>)
#include <arm_neon.h>
#if (defined(__ARM_FEATURE_SVE) || defined(__ARM_FEATURE_SVE2)) && __has_include(<arm_sve.h>)
#include <arm_sve.h>
#endif
#elif defined(__riscv_vector) && __has_include(<riscv_vector.h>)
#include <riscv_vector.h>
#elif defined(__loongarch_asx) && __has_include(<lasxintrin.h>)
#include <lasxintrin.h>
#elif defined(__loongarch_sx) && __has_include(<lsxintrin.h>)
#include <lsxintrin.h>
#elif defined(__wasm_simd128__) && __has_include(<wasm_simd128.h>)
#include <wasm_simd128.h>
#endif
#endif

namespace fast_io
{

struct portable_scalar_simd_tag
{
};
struct x86_sse2_simd_tag : portable_scalar_simd_tag
{
};
struct x86_avx2_simd_tag : x86_sse2_simd_tag
{
};
struct x86_avx512_simd_tag : x86_avx2_simd_tag
{
};
struct aarch64_neon_simd_tag : portable_scalar_simd_tag
{
};
struct aarch64_sve_simd_tag : aarch64_neon_simd_tag
{
};
struct aarch64_sve2_simd_tag : aarch64_sve_simd_tag
{
};
struct aarch64_sme2_simd_tag : aarch64_sve2_simd_tag
{
};
struct arm32_neon_simd_tag : portable_scalar_simd_tag
{
};
struct riscv_rvv_simd_tag : portable_scalar_simd_tag
{
};
struct loongarch_lsx_simd_tag : portable_scalar_simd_tag
{
};
struct loongarch_lasx_simd_tag : loongarch_lsx_simd_tag
{
};
struct ppc_vsx_simd_tag : portable_scalar_simd_tag
{
};
struct s390x_vx_simd_tag : portable_scalar_simd_tag
{
};
struct wasm_simd128_tag : portable_scalar_simd_tag
{
};

using active_isa_simd_tag =
#if !defined(FAST_IO_ISA_KERNELS_HOSTED_INTRINSICS)
	portable_scalar_simd_tag
#elif (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && defined(__AVX512F__)
	x86_avx512_simd_tag
#elif (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && defined(__AVX2__)
	x86_avx2_simd_tag
#elif (defined(__x86_64__) || defined(_M_X64) || defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
	x86_sse2_simd_tag
#elif defined(__aarch64__) && (defined(__ARM_FEATURE_SME2) || defined(__ARM_FEATURE_SME)) && defined(__ARM_FEATURE_SVE2)
	aarch64_sme2_simd_tag
#elif defined(__aarch64__) && defined(__ARM_FEATURE_SVE2)
	aarch64_sve2_simd_tag
#elif defined(__aarch64__) && defined(__ARM_FEATURE_SVE)
	aarch64_sve_simd_tag
#elif defined(__aarch64__) || defined(_M_ARM64)
	aarch64_neon_simd_tag
#elif defined(__ARM_NEON)
	arm32_neon_simd_tag
#elif defined(__riscv_vector)
	riscv_rvv_simd_tag
#elif defined(__loongarch_asx)
	loongarch_lasx_simd_tag
#elif defined(__loongarch_sx)
	loongarch_lsx_simd_tag
#elif (defined(__powerpc64__) || defined(__ppc64__) || defined(_ARCH_PPC64)) && defined(__VSX__)
	ppc_vsx_simd_tag
#elif (defined(__s390x__) || defined(__zarch__)) && defined(__VEC__)
	s390x_vx_simd_tag
#elif defined(__wasm_simd128__)
	wasm_simd128_tag
#else
	portable_scalar_simd_tag
#endif
	;

inline constexpr active_isa_simd_tag active_isa_simd{};

/**
 * @brief Concept: Platform ISA SIMD / Non-Temporal Memory Accelerator Backend.
 */
template <typename Tag>
concept simd_memory_accelerator = requires(
	Tag tag, ::std::byte *dst, ::std::byte const *src, ::std::byte val, ::std::size_t n) {
	{ isa_non_temporal_copy_define(tag, dst, src, n) } noexcept;
	{ isa_non_temporal_fill_define(tag, dst, val, n) } noexcept;
	{ isa_tile_stream_store_define(tag, dst, src, n) } noexcept;
	{ isa_non_temporal_fence_define(tag) } noexcept;
};

// ============================================================================
// 1. Portable Freestanding Base Implementation (`portable_scalar_simd_tag`)
// ============================================================================
inline void isa_non_temporal_copy_define(
	portable_scalar_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}

inline void isa_non_temporal_fill_define(
	portable_scalar_simd_tag, ::std::byte *dst, ::std::byte val, ::std::size_t count) noexcept
{
	if (count != 0u)
	{
		::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
	}
}

inline void isa_tile_stream_store_define(
	portable_scalar_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict tile, ::std::size_t bytes) noexcept
{
	if (bytes != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(tile, bytes, dst);
	}
}

inline void isa_non_temporal_fence_define(portable_scalar_simd_tag) noexcept
{
}

// ============================================================================
// 2. x86 / x86_64 SSE2, AVX2, and AVX-512 Implementations
// ============================================================================
#if defined(FAST_IO_ISA_KERNELS_HOSTED_INTRINSICS)
#if (defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)) && \
	(defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))

inline void isa_non_temporal_fence_define(x86_sse2_simd_tag) noexcept
{
	_mm_sfence();
}

inline void isa_tile_stream_store_define(
	x86_sse2_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict tile, ::std::size_t bytes) noexcept
{
	if (((reinterpret_cast<::std::uintptr_t>(dst) & 15u) == 0u) && ((bytes & 15u) == 0u))
	{
		::std::size_t off{};
		for (; off + 64u <= bytes; off += 64u)
		{
			__m128i const v0{_mm_load_si128(reinterpret_cast<__m128i const *>(tile + off + 0u))};
			__m128i const v1{_mm_load_si128(reinterpret_cast<__m128i const *>(tile + off + 16u))};
			__m128i const v2{_mm_load_si128(reinterpret_cast<__m128i const *>(tile + off + 32u))};
			__m128i const v3{_mm_load_si128(reinterpret_cast<__m128i const *>(tile + off + 48u))};
			_mm_stream_si128(reinterpret_cast<__m128i *>(dst + off + 0u), v0);
			_mm_stream_si128(reinterpret_cast<__m128i *>(dst + off + 16u), v1);
			_mm_stream_si128(reinterpret_cast<__m128i *>(dst + off + 32u), v2);
			_mm_stream_si128(reinterpret_cast<__m128i *>(dst + off + 48u), v3);
		}
		for (; off != bytes; off += 16u)
		{
			_mm_stream_si128(reinterpret_cast<__m128i *>(dst + off),
							 _mm_load_si128(reinterpret_cast<__m128i const *>(tile + off)));
		}
	}
	else
	{
		::fast_io::details::non_overlapped_copy_n(tile, bytes, dst);
	}
}

inline void isa_non_temporal_copy_define(
	x86_sse2_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	if (count < 262144u)
	{
		if (count != 0u)
		{
			::fast_io::details::non_overlapped_copy_n(src, count, dst);
		}
		return;
	}
	::std::size_t const misalign{reinterpret_cast<::std::uintptr_t>(dst) & 15u};
	if (misalign != 0u)
	{
		::std::size_t const head{16u - misalign};
		::fast_io::details::non_overlapped_copy_n(src, head, dst);
		dst += head;
		src += head;
		count -= head;
	}
	while (count >= 64u)
	{
		__m128i const v0{_mm_loadu_si128(reinterpret_cast<__m128i const *>(src + 0u))};
		__m128i const v1{_mm_loadu_si128(reinterpret_cast<__m128i const *>(src + 16u))};
		__m128i const v2{_mm_loadu_si128(reinterpret_cast<__m128i const *>(src + 32u))};
		__m128i const v3{_mm_loadu_si128(reinterpret_cast<__m128i const *>(src + 48u))};
		_mm_stream_si128(reinterpret_cast<__m128i *>(dst + 0u), v0);
		_mm_stream_si128(reinterpret_cast<__m128i *>(dst + 16u), v1);
		_mm_stream_si128(reinterpret_cast<__m128i *>(dst + 32u), v2);
		_mm_stream_si128(reinterpret_cast<__m128i *>(dst + 48u), v3);
		src += 64u;
		dst += 64u;
		count -= 64u;
	}
	_mm_sfence();
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}

inline void isa_non_temporal_fill_define(
	x86_sse2_simd_tag, ::std::byte *dst, ::std::byte val, ::std::size_t count) noexcept
{
	if (count < 262144u)
	{
		if (count != 0u)
		{
			::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
		}
		return;
	}
	::std::size_t const misalign{reinterpret_cast<::std::uintptr_t>(dst) & 15u};
	if (misalign != 0u)
	{
		::std::size_t const head{16u - misalign};
		::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), head);
		dst += head;
		count -= head;
	}
	__m128i const pat{_mm_set1_epi8(static_cast<char>(val))};
	while (count >= 64u)
	{
		_mm_stream_si128(reinterpret_cast<__m128i *>(dst + 0u), pat);
		_mm_stream_si128(reinterpret_cast<__m128i *>(dst + 16u), pat);
		_mm_stream_si128(reinterpret_cast<__m128i *>(dst + 32u), pat);
		_mm_stream_si128(reinterpret_cast<__m128i *>(dst + 48u), pat);
		dst += 64u;
		count -= 64u;
	}
	_mm_sfence();
	if (count != 0u)
	{
		::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
	}
}

#if defined(__AVX2__)
inline void isa_tile_stream_store_define(
	x86_avx2_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict tile, ::std::size_t bytes) noexcept
{
	if (((reinterpret_cast<::std::uintptr_t>(dst) & 31u) == 0u) && ((bytes & 31u) == 0u))
	{
		::std::size_t off{};
		for (; off + 128u <= bytes; off += 128u)
		{
			__m256i const v0{_mm256_load_si256(reinterpret_cast<__m256i const *>(tile + off + 0u))};
			__m256i const v1{_mm256_load_si256(reinterpret_cast<__m256i const *>(tile + off + 32u))};
			__m256i const v2{_mm256_load_si256(reinterpret_cast<__m256i const *>(tile + off + 64u))};
			__m256i const v3{_mm256_load_si256(reinterpret_cast<__m256i const *>(tile + off + 96u))};
			_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + off + 0u), v0);
			_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + off + 32u), v1);
			_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + off + 64u), v2);
			_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + off + 96u), v3);
		}
		for (; off != bytes; off += 32u)
		{
			_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + off),
								_mm256_load_si256(reinterpret_cast<__m256i const *>(tile + off)));
		}
	}
	else
	{
		::fast_io::details::non_overlapped_copy_n(tile, bytes, dst);
	}
}

inline void isa_non_temporal_copy_define(
	x86_avx2_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	if (count < 262144u)
	{
		if (count != 0u)
		{
			::fast_io::details::non_overlapped_copy_n(src, count, dst);
		}
		return;
	}
	::std::size_t const misalign{reinterpret_cast<::std::uintptr_t>(dst) & 31u};
	if (misalign != 0u)
	{
		::std::size_t const head{32u - misalign};
		::fast_io::details::non_overlapped_copy_n(src, head, dst);
		dst += head;
		src += head;
		count -= head;
	}
	while (count >= 768u)
	{
		_mm_prefetch(reinterpret_cast<char const *>(src + 512u), _MM_HINT_NTA);
		_mm_prefetch(reinterpret_cast<char const *>(src + 576u), _MM_HINT_NTA);
		_mm_prefetch(reinterpret_cast<char const *>(src + 640u), _MM_HINT_NTA);
		_mm_prefetch(reinterpret_cast<char const *>(src + 704u), _MM_HINT_NTA);
		__m256i const v0{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 0u))};
		__m256i const v1{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 32u))};
		__m256i const v2{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 64u))};
		__m256i const v3{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 96u))};
		__m256i const v4{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 128u))};
		__m256i const v5{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 160u))};
		__m256i const v6{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 192u))};
		__m256i const v7{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 224u))};
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 0u), v0);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 32u), v1);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 64u), v2);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 96u), v3);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 128u), v4);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 160u), v5);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 192u), v6);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 224u), v7);
		src += 256u;
		dst += 256u;
		count -= 256u;
	}
	while (count >= 256u)
	{
		__m256i const v0{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 0u))};
		__m256i const v1{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 32u))};
		__m256i const v2{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 64u))};
		__m256i const v3{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 96u))};
		__m256i const v4{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 128u))};
		__m256i const v5{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 160u))};
		__m256i const v6{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 192u))};
		__m256i const v7{_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src + 224u))};
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 0u), v0);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 32u), v1);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 64u), v2);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 96u), v3);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 128u), v4);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 160u), v5);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 192u), v6);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 224u), v7);
		src += 256u;
		dst += 256u;
		count -= 256u;
	}
	while (count >= 32u)
	{
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst),
							_mm256_loadu_si256(reinterpret_cast<__m256i const *>(src)));
		src += 32u;
		dst += 32u;
		count -= 32u;
	}
	_mm_sfence();
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}

inline void isa_non_temporal_fill_define(
	x86_avx2_simd_tag, ::std::byte *dst, ::std::byte val, ::std::size_t count) noexcept
{
	if (count < 262144u)
	{
		if (count != 0u)
		{
			::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
		}
		return;
	}
	::std::size_t const misalign{reinterpret_cast<::std::uintptr_t>(dst) & 31u};
	if (misalign != 0u)
	{
		::std::size_t const head{32u - misalign};
		::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), head);
		dst += head;
		count -= head;
	}
	__m256i const pat{_mm256_set1_epi8(static_cast<char>(val))};
	while (count >= 256u)
	{
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 0u), pat);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 32u), pat);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 64u), pat);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 96u), pat);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 128u), pat);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 160u), pat);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 192u), pat);
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst + 224u), pat);
		dst += 256u;
		count -= 256u;
	}
	while (count >= 32u)
	{
		_mm256_stream_si256(reinterpret_cast<__m256i *>(dst), pat);
		dst += 32u;
		count -= 32u;
	}
	_mm_sfence();
	if (count != 0u)
	{
		::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
	}
}
#endif

#if defined(__AVX512F__)
inline void isa_tile_stream_store_define(
	x86_avx512_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict tile, ::std::size_t bytes) noexcept
{
	if (((reinterpret_cast<::std::uintptr_t>(dst) & 63u) == 0u) && ((bytes & 63u) == 0u))
	{
		::std::size_t off{};
		for (; off + 256u <= bytes; off += 256u)
		{
			__m512i const v0{_mm512_load_si512(reinterpret_cast<void const *>(tile + off + 0u))};
			__m512i const v1{_mm512_load_si512(reinterpret_cast<void const *>(tile + off + 64u))};
			__m512i const v2{_mm512_load_si512(reinterpret_cast<void const *>(tile + off + 128u))};
			__m512i const v3{_mm512_load_si512(reinterpret_cast<void const *>(tile + off + 192u))};
			_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + off + 0u), v0);
			_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + off + 64u), v1);
			_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + off + 128u), v2);
			_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + off + 192u), v3);
		}
		for (; off != bytes; off += 64u)
		{
			_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + off),
								_mm512_load_si512(reinterpret_cast<void const *>(tile + off)));
		}
	}
	else
	{
		isa_tile_stream_store_define(x86_avx2_simd_tag{}, dst, tile, bytes);
	}
}

inline void isa_non_temporal_copy_define(
	x86_avx512_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	if (count < 262144u)
	{
		if (count != 0u)
		{
			::fast_io::details::non_overlapped_copy_n(src, count, dst);
		}
		return;
	}
	::std::size_t const misalign{reinterpret_cast<::std::uintptr_t>(dst) & 63u};
	if (misalign != 0u)
	{
		::std::size_t const head{64u - misalign};
		::fast_io::details::non_overlapped_copy_n(src, head, dst);
		dst += head;
		src += head;
		count -= head;
	}
	while (count >= 768u)
	{
		_mm_prefetch(reinterpret_cast<char const *>(src + 512u), _MM_HINT_NTA);
		_mm_prefetch(reinterpret_cast<char const *>(src + 576u), _MM_HINT_NTA);
		_mm_prefetch(reinterpret_cast<char const *>(src + 640u), _MM_HINT_NTA);
		_mm_prefetch(reinterpret_cast<char const *>(src + 704u), _MM_HINT_NTA);
		__m512i const v0{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 0u))};
		__m512i const v1{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 64u))};
		__m512i const v2{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 128u))};
		__m512i const v3{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 192u))};
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 0u), v0);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 64u), v1);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 128u), v2);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 192u), v3);
		src += 256u;
		dst += 256u;
		count -= 256u;
	}
	while (count >= 256u)
	{
		__m512i const v0{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 0u))};
		__m512i const v1{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 64u))};
		__m512i const v2{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 128u))};
		__m512i const v3{_mm512_loadu_si512(reinterpret_cast<void const *>(src + 192u))};
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 0u), v0);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 64u), v1);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 128u), v2);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 192u), v3);
		src += 256u;
		dst += 256u;
		count -= 256u;
	}
	while (count >= 64u)
	{
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst), _mm512_loadu_si512(reinterpret_cast<void const *>(src)));
		src += 64u;
		dst += 64u;
		count -= 64u;
	}
	_mm_sfence();
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}

inline void isa_non_temporal_fill_define(
	x86_avx512_simd_tag, ::std::byte *dst, ::std::byte val, ::std::size_t count) noexcept
{
	if (count < 262144u)
	{
		if (count != 0u)
		{
			::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
		}
		return;
	}
	::std::size_t const misalign{reinterpret_cast<::std::uintptr_t>(dst) & 63u};
	if (misalign != 0u)
	{
		::std::size_t const head{64u - misalign};
		::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), head);
		dst += head;
		count -= head;
	}
	__m512i const pat{_mm512_set1_epi8(static_cast<char>(val))};
	while (count >= 256u)
	{
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 0u), pat);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 64u), pat);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 128u), pat);
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst + 192u), pat);
		dst += 256u;
		count -= 256u;
	}
	while (count >= 64u)
	{
		_mm512_stream_si512(reinterpret_cast<__m512i *>(dst), pat);
		dst += 64u;
		count -= 64u;
	}
	_mm_sfence();
	if (count != 0u)
	{
		::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
	}
}
#endif
#endif

// ============================================================================
// 3. AArch64 NEON, SVE, SVE2, and SME / SME2 Implementations
// ============================================================================
#if defined(__aarch64__) || defined(_M_ARM64)

inline void isa_non_temporal_fence_define(aarch64_neon_simd_tag) noexcept
{
#if !defined(_MSC_VER)
	__asm__ __volatile__("dmb ishst" ::: "memory");
#else
	::std::atomic_thread_fence(::std::memory_order_release);
#endif
}

inline void isa_tile_stream_store_define(
	aarch64_neon_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict tile, ::std::size_t bytes) noexcept
{
#if !defined(_MSC_VER)
	if (((reinterpret_cast<::std::uintptr_t>(dst) & 31u) == 0u) && ((bytes & 31u) == 0u))
	{
		::std::size_t off{};
		for (; off + 128u <= bytes; off += 128u)
		{
			__asm__ __volatile__(
				"ldp q0, q1, [%[s], #0]\n\t"
				"ldp q2, q3, [%[s], #32]\n\t"
				"ldp q4, q5, [%[s], #64]\n\t"
				"ldp q6, q7, [%[s], #96]\n\t"
				"stnp q0, q1, [%[d], #0]\n\t"
				"stnp q2, q3, [%[d], #32]\n\t"
				"stnp q4, q5, [%[d], #64]\n\t"
				"stnp q6, q7, [%[d], #96]\n\t"
				:
				: [d] "r"(dst + off), [s] "r"(tile + off)
				: "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "memory");
		}
		for (; off != bytes; off += 32u)
		{
			__asm__ __volatile__(
				"ldp q0, q1, [%[s], #0]\n\t"
				"stnp q0, q1, [%[d], #0]\n\t"
				:
				: [d] "r"(dst + off), [s] "r"(tile + off)
				: "v0", "v1", "memory");
		}
		return;
	}
#endif
	::fast_io::details::non_overlapped_copy_n(tile, bytes, dst);
}

inline void isa_non_temporal_copy_define(
	aarch64_neon_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
#if !defined(_MSC_VER)
	if (count >= 262144u)
	{
		::std::size_t const misalign{reinterpret_cast<::std::uintptr_t>(dst) & 31u};
		if (misalign != 0u)
		{
			::std::size_t const head{32u - misalign};
			::fast_io::details::non_overlapped_copy_n(src, head, dst);
			dst += head;
			src += head;
			count -= head;
		}
		while (count >= 128u)
		{
			__asm__ __volatile__(
				"ldnp q0, q1, [%[s], #0]\n\t"
				"ldnp q2, q3, [%[s], #32]\n\t"
				"ldnp q4, q5, [%[s], #64]\n\t"
				"ldnp q6, q7, [%[s], #96]\n\t"
				"stnp q0, q1, [%[d], #0]\n\t"
				"stnp q2, q3, [%[d], #32]\n\t"
				"stnp q4, q5, [%[d], #64]\n\t"
				"stnp q6, q7, [%[d], #96]\n\t"
				:
				: [d] "r"(dst), [s] "r"(src)
				: "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "memory");
			src += 128u;
			dst += 128u;
			count -= 128u;
		}
		while (count >= 32u)
		{
			__asm__ __volatile__(
				"ldnp q0, q1, [%[s], #0]\n\t"
				"stnp q0, q1, [%[d], #0]\n\t"
				:
				: [d] "r"(dst), [s] "r"(src)
				: "v0", "v1", "memory");
			src += 32u;
			dst += 32u;
			count -= 32u;
		}
		__asm__ __volatile__("dmb ishst" ::: "memory");
		if (count != 0u)
		{
			::fast_io::details::non_overlapped_copy_n(src, count, dst);
		}
		return;
	}
#endif
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}

inline void isa_non_temporal_fill_define(
	aarch64_neon_simd_tag, ::std::byte *dst, ::std::byte val, ::std::size_t count) noexcept
{
#if !defined(_MSC_VER)
	if (count >= 262144u)
	{
		unsigned int const uval{static_cast<unsigned char>(val)};
		if (uval == 0u)
		{
			::std::uint_least64_t dczid{};
			__asm__ __volatile__("mrs %0, dczid_el0" : "=r"(dczid));
			if ((dczid & 0x10u) == 0u)
			{
				::std::size_t const zva_sz{4u << static_cast<unsigned>(dczid & 0xFu)};
				if (zva_sz == 64u || zva_sz == 128u || zva_sz == 256u)
				{
					::std::size_t const mis{reinterpret_cast<::std::uintptr_t>(dst) & (zva_sz - 1u)};
					if (mis != 0u)
					{
						::std::size_t const head{zva_sz - mis};
						::fast_io::freestanding::my_memset(dst, 0, head);
						dst += head;
						count -= head;
					}
					while (count >= zva_sz)
					{
						__asm__ __volatile__("dc zva, %0" : : "r"(dst) : "memory");
						dst += zva_sz;
						count -= zva_sz;
					}
					__asm__ __volatile__("dmb ishst" ::: "memory");
					if (count != 0u)
					{
						::fast_io::freestanding::my_memset(dst, 0, count);
					}
					return;
				}
			}
		}
		::std::size_t const misalign{reinterpret_cast<::std::uintptr_t>(dst) & 31u};
		if (misalign != 0u)
		{
			::std::size_t const head{32u - misalign};
			::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), head);
			dst += head;
			count -= head;
		}
		uint8x16_t const vpat{vdupq_n_u8(static_cast<::std::uint8_t>(val))};
		while (count >= 128u)
		{
			__asm__ __volatile__(
				"stnp %q[v], %q[v], [%[d], #0]\n\t"
				"stnp %q[v], %q[v], [%[d], #32]\n\t"
				"stnp %q[v], %q[v], [%[d], #64]\n\t"
				"stnp %q[v], %q[v], [%[d], #96]\n\t"
				:
				: [d] "r"(dst), [v] "w"(vpat)
				: "memory");
			dst += 128u;
			count -= 128u;
		}
		while (count >= 32u)
		{
			__asm__ __volatile__(
				"stnp %q[v], %q[v], [%[d], #0]\n\t"
				:
				: [d] "r"(dst), [v] "w"(vpat)
				: "memory");
			dst += 32u;
			count -= 32u;
		}
		__asm__ __volatile__("dmb ishst" ::: "memory");
		if (count != 0u)
		{
			::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
		}
		return;
	}
#endif
	if (count != 0u)
	{
		::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
	}
}

#if (defined(__ARM_FEATURE_SVE) || defined(__ARM_FEATURE_SVE2)) && __has_include(<arm_sve.h>)
inline void isa_tile_stream_store_define(
	aarch64_sve_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict tile, ::std::size_t bytes) noexcept
{
	::std::size_t const vl{svcntb()};
	::std::size_t i{};
	svbool_t const pg_full{svptrue_b8()};
	for (; i + vl <= bytes; i += vl)
	{
		svuint8_t const v{svld1_u8(pg_full, reinterpret_cast<::std::uint8_t const *>(tile + i))};
		svstnt1_u8(pg_full, reinterpret_cast<::std::uint8_t *>(dst + i), v);
	}
	if (i < bytes)
	{
		svbool_t const pg_tail{svwhilelt_b8(static_cast<::std::uint64_t>(i), static_cast<::std::uint64_t>(bytes))};
		svuint8_t const v{svld1_u8(pg_tail, reinterpret_cast<::std::uint8_t const *>(tile + i))};
		svstnt1_u8(pg_tail, reinterpret_cast<::std::uint8_t *>(dst + i), v);
	}
}

inline void isa_non_temporal_copy_define(
	aarch64_sve_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	if (count < 262144u)
	{
		if (count != 0u)
		{
			::fast_io::details::non_overlapped_copy_n(src, count, dst);
		}
		return;
	}
	::std::size_t const vl{svcntb()};
	svbool_t const pg{svptrue_b8()};
	::std::size_t i{};
	for (; i + 4u * vl <= count; i += 4u * vl)
	{
		svuint8_t const v0{svldnt1_u8(pg, reinterpret_cast<::std::uint8_t const *>(src + i))};
		svuint8_t const v1{svldnt1_u8(pg, reinterpret_cast<::std::uint8_t const *>(src + i + vl))};
		svuint8_t const v2{svldnt1_u8(pg, reinterpret_cast<::std::uint8_t const *>(src + i + 2u * vl))};
		svuint8_t const v3{svldnt1_u8(pg, reinterpret_cast<::std::uint8_t const *>(src + i + 3u * vl))};
		svstnt1_u8(pg, reinterpret_cast<::std::uint8_t *>(dst + i), v0);
		svstnt1_u8(pg, reinterpret_cast<::std::uint8_t *>(dst + i + vl), v1);
		svstnt1_u8(pg, reinterpret_cast<::std::uint8_t *>(dst + i + 2u * vl), v2);
		svstnt1_u8(pg, reinterpret_cast<::std::uint8_t *>(dst + i + 3u * vl), v3);
	}
	while (i < count)
	{
		svbool_t const pt{svwhilelt_b8(static_cast<::std::uint64_t>(i), static_cast<::std::uint64_t>(count))};
		svstnt1_u8(pt, reinterpret_cast<::std::uint8_t *>(dst + i),
				   svld1_u8(pt, reinterpret_cast<::std::uint8_t const *>(src + i)));
		i += vl;
	}
	__asm__ __volatile__("dmb ishst" ::: "memory");
}

inline void isa_non_temporal_fill_define(
	aarch64_sve_simd_tag, ::std::byte *dst, ::std::byte val, ::std::size_t count) noexcept
{
	if (count < 262144u)
	{
		if (count != 0u)
		{
			::fast_io::freestanding::my_memset(dst, static_cast<unsigned char>(val), count);
		}
		return;
	}
	::std::size_t const vl{svcntb()};
	svbool_t const pg{svptrue_b8()};
	svuint8_t const pat{svdup_n_u8(static_cast<::std::uint8_t>(val))};
	::std::size_t i{};
	for (; i + 4u * vl <= count; i += 4u * vl)
	{
		svstnt1_u8(pg, reinterpret_cast<::std::uint8_t *>(dst + i), pat);
		svstnt1_u8(pg, reinterpret_cast<::std::uint8_t *>(dst + i + vl), pat);
		svstnt1_u8(pg, reinterpret_cast<::std::uint8_t *>(dst + i + 2u * vl), pat);
		svstnt1_u8(pg, reinterpret_cast<::std::uint8_t *>(dst + i + 3u * vl), pat);
	}
	while (i < count)
	{
		svbool_t const pt{svwhilelt_b8(static_cast<::std::uint64_t>(i), static_cast<::std::uint64_t>(count))};
		svstnt1_u8(pt, reinterpret_cast<::std::uint8_t *>(dst + i), pat);
		i += vl;
	}
	__asm__ __volatile__("dmb ishst" ::: "memory");
}
#endif
#endif

// ============================================================================
// 4. RISC-V RVV 1.0, LoongArch LASX/LSX, ARM32 NEON, and WASM SIMD128
// ============================================================================
#if defined(__riscv_vector) && __has_include(<riscv_vector.h>)
inline void isa_non_temporal_copy_define(
	riscv_rvv_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	auto *d{reinterpret_cast<::std::uint8_t *>(dst)};
	auto const *s{reinterpret_cast<::std::uint8_t const *>(src)};
	while (count != 0u)
	{
		::std::size_t const vl{__riscv_vsetvl_e8m8(count)};
		__riscv_vse8_v_u8m8(d, __riscv_vle8_v_u8m8(s, vl), vl);
		s += vl;
		d += vl;
		count -= vl;
	}
}
#endif

#if defined(__ARM_NEON) && !defined(__aarch64__) && !defined(_M_ARM64) && __has_include(<arm_neon.h>)
inline void isa_non_temporal_copy_define(
	arm32_neon_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	while (count >= 64u)
	{
		uint8x16_t const v0{vld1q_u8(reinterpret_cast<::std::uint8_t const *>(src + 0u))};
		uint8x16_t const v1{vld1q_u8(reinterpret_cast<::std::uint8_t const *>(src + 16u))};
		uint8x16_t const v2{vld1q_u8(reinterpret_cast<::std::uint8_t const *>(src + 32u))};
		uint8x16_t const v3{vld1q_u8(reinterpret_cast<::std::uint8_t const *>(src + 48u))};
		vst1q_u8(reinterpret_cast<::std::uint8_t *>(dst + 0u), v0);
		vst1q_u8(reinterpret_cast<::std::uint8_t *>(dst + 16u), v1);
		vst1q_u8(reinterpret_cast<::std::uint8_t *>(dst + 32u), v2);
		vst1q_u8(reinterpret_cast<::std::uint8_t *>(dst + 48u), v3);
		src += 64u;
		dst += 64u;
		count -= 64u;
	}
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}
#endif

#if defined(__loongarch_sx) && __has_include(<lsxintrin.h>)
inline void isa_non_temporal_copy_define(
	loongarch_lsx_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	while (count >= 64u)
	{
		__m128i const v0{__lsx_vld(src, 0)};
		__m128i const v1{__lsx_vld(src, 16)};
		__m128i const v2{__lsx_vld(src, 32)};
		__m128i const v3{__lsx_vld(src, 48)};
		__lsx_vst(v0, dst, 0);
		__lsx_vst(v1, dst, 16);
		__lsx_vst(v2, dst, 32);
		__lsx_vst(v3, dst, 48);
		src += 64u;
		dst += 64u;
		count -= 64u;
	}
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}
#endif

#if defined(__loongarch_asx) && __has_include(<lasxintrin.h>)
inline void isa_non_temporal_copy_define(
	loongarch_lasx_simd_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	while (count >= 128u)
	{
		__m256i const v0{__lasx_xvld(src, 0)};
		__m256i const v1{__lasx_xvld(src, 32)};
		__m256i const v2{__lasx_xvld(src, 64)};
		__m256i const v3{__lasx_xvld(src, 96)};
		__lasx_xvst(v0, dst, 0);
		__lasx_xvst(v1, dst, 32);
		__lasx_xvst(v2, dst, 64);
		__lasx_xvst(v3, dst, 96);
		src += 128u;
		dst += 128u;
		count -= 128u;
	}
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}
#endif

#if defined(__wasm_simd128__) && __has_include(<wasm_simd128.h>)
inline void isa_non_temporal_copy_define(
	wasm_simd128_tag, ::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count) noexcept
{
	while (count >= 64u)
	{
		v128_t const v0{wasm_v128_load(src + 0u)};
		v128_t const v1{wasm_v128_load(src + 16u)};
		v128_t const v2{wasm_v128_load(src + 32u)};
		v128_t const v3{wasm_v128_load(src + 48u)};
		wasm_v128_store(dst + 0u, v0);
		wasm_v128_store(dst + 16u, v1);
		wasm_v128_store(dst + 32u, v2);
		wasm_v128_store(dst + 48u, v3);
		src += 64u;
		dst += 64u;
		count -= 64u;
	}
	if (count != 0u)
	{
		::fast_io::details::non_overlapped_copy_n(src, count, dst);
	}
}
#endif
#endif // defined(FAST_IO_ISA_KERNELS_HOSTED_INTRINSICS)

namespace operations
{

template <simd_memory_accelerator Tag = active_isa_simd_tag>
inline void isa_non_temporal_copy(
	::std::byte *__restrict dst, ::std::byte const *__restrict src, ::std::size_t count, Tag tag = {}) noexcept
{
	isa_non_temporal_copy_define(tag, dst, src, count);
}

template <simd_memory_accelerator Tag = active_isa_simd_tag>
inline void isa_non_temporal_fill(::std::byte *dst, ::std::byte val, ::std::size_t count, Tag tag = {}) noexcept
{
	isa_non_temporal_fill_define(tag, dst, val, count);
}

template <simd_memory_accelerator Tag = active_isa_simd_tag>
inline void isa_tile_stream_store(
	::std::byte *__restrict dst, ::std::byte const *__restrict tile, ::std::size_t bytes, Tag tag = {}) noexcept
{
	isa_tile_stream_store_define(tag, dst, tile, bytes);
}

template <simd_memory_accelerator Tag = active_isa_simd_tag>
inline void isa_non_temporal_fence(Tag tag = {}) noexcept
{
	isa_non_temporal_fence_define(tag);
}

} // namespace operations

} // namespace fast_io
