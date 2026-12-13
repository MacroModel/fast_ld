#pragma once

// =================================================================================================
// Multi-ISA SIMD Capability Detection & Native Builtin Primitive Layer (`fast_io` convention:
//   - GCC & Clang: 100% GNU/Clang vector types + `__builtin_ia32_*` / `__builtin_sve_*` /
//     `__builtin_aarch64_*` / `__builtin_lasx_*` / `__builtin_lsx_*` (zero `<immintrin.h>`,
//     `<x86intrin.h>`, `<arm_neon.h>`, `<lsxintrin.h>`, `<lasxintrin.h>` header dependencies!).
//   - MSVC: `<intrin.h>` / `<immintrin.h>` / `<arm64_neon.h>` with `_mm_*` / `_mm256_*` / `_mm512_*`.
// =================================================================================================

#if defined(_MSC_VER) && !defined(__clang__)
#if (defined(_M_X64) || defined(_M_IX86)) && !defined(_M_ARM64EC)
#include <intrin.h>
#include <immintrin.h>
#define FAST_IO_YYJSON_HAS_X86_SIMD 1
#if defined(__AVX512BW__)
#define FAST_IO_YYJSON_HAS_X86_AVX512BW 1
#endif
#if defined(__AVX2__)
#define FAST_IO_YYJSON_HAS_X86_AVX2 1
#endif
#if defined(__AVX__) || defined(__AVX2__) || defined(__SSSE3__)
#define FAST_IO_YYJSON_HAS_X86_SSSE3 1
#endif
#if defined(__AVX__) || defined(__AVX2__) || defined(__PCLMUL__)
#define FAST_IO_YYJSON_HAS_X86_PCLMUL 1
#endif
#if defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(__SSE2__)
#define FAST_IO_YYJSON_HAS_X86_SSE2 1
#endif
#elif defined(_M_ARM64) || defined(_M_ARM64EC)
#include <arm64_neon.h>
#define FAST_IO_YYJSON_HAS_NEON 1
#define FAST_IO_YYJSON_MSVC_NEON 1
#endif
#else
#if (defined(__x86_64__) || defined(__i386__)) && !(defined(__arm64ec__) || defined(_M_ARM64EC)) && \
	FAST_IO_HAS_ATTRIBUTE(__gnu__::__vector_size__) && FAST_IO_HAS_BUILTIN(__builtin_bit_cast)
#if defined(__SSE2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)
#define FAST_IO_YYJSON_HAS_X86_SIMD 1
#define FAST_IO_YYJSON_X86_BUILTIN 1
#define FAST_IO_YYJSON_HAS_X86_SSE2 1
#if defined(__SSSE3__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pshufb128)
#define FAST_IO_YYJSON_HAS_X86_SSSE3 1
#endif
#if defined(__PCLMUL__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pclmulqdq128)
#define FAST_IO_YYJSON_HAS_X86_PCLMUL 1
#endif
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256) && \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_pshufb256) && FAST_IO_HAS_BUILTIN(__builtin_ia32_ptestz256)
#define FAST_IO_YYJSON_HAS_X86_AVX2 1
#endif
#if defined(__AVX512BW__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_cmpb512_mask) && \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpb512_mask) &&                         \
	(FAST_IO_HAS_BUILTIN(__builtin_ia32_pshufb512) || FAST_IO_HAS_BUILTIN(__builtin_ia32_pshufb512_mask))
#define FAST_IO_YYJSON_HAS_X86_AVX512BW 1
#endif
#endif
#endif

#if (defined(__aarch64__) || defined(__arm64__)) && defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#if defined(__ARM_FEATURE_SVE)
#if defined(__clang__) && __has_attribute(__clang_arm_builtin_alias) &&                                   \
	FAST_IO_HAS_BUILTIN(__builtin_sve_svld1_u8) && FAST_IO_HAS_BUILTIN(__builtin_sve_svwhilelt_b8_u64) && \
	FAST_IO_HAS_BUILTIN(__builtin_sve_svbrkb_b_z) && FAST_IO_HAS_BUILTIN(__builtin_sve_svcntp_b8)
#define FAST_IO_YYJSON_HAS_SVE 1
#define FAST_IO_YYJSON_CLANG_SVE_ALIAS 1
#if defined(__ARM_FEATURE_SVE2) && FAST_IO_HAS_BUILTIN(__builtin_sve_svmatch_u8) && \
	FAST_IO_HAS_BUILTIN(__builtin_sve_svnmatch_u8)
#define FAST_IO_YYJSON_HAS_SVE2 1
#endif
#elif !defined(__clang__) && __has_include(<arm_sve.h>)
#include <arm_sve.h>
#define FAST_IO_YYJSON_HAS_SVE 1
#if defined(__ARM_FEATURE_SVE2)
#define FAST_IO_YYJSON_HAS_SVE2 1
#endif
#endif
#endif
#if defined(__ARM_FEATURE_SME) || defined(__ARM_FEATURE_SME2)
#define FAST_IO_YYJSON_HAS_SME 1
#endif
#if defined(__ARM_NEON) && FAST_IO_HAS_ATTRIBUTE(__gnu__::__vector_size__) && FAST_IO_HAS_BUILTIN(__builtin_bit_cast) && \
	(FAST_IO_HAS_BUILTIN(__builtin_convertvector) || FAST_IO_HAS_BUILTIN(__builtin_aarch64_shrn_nv8hi_uus) ||            \
	 FAST_IO_HAS_BUILTIN(__builtin_aarch64_shrn_nv8hi))
#define FAST_IO_YYJSON_HAS_NEON 1
#endif
#endif

#if defined(__loongarch_sx) && FAST_IO_HAS_ATTRIBUTE(__gnu__::__vector_size__) && \
	FAST_IO_HAS_BUILTIN(__builtin_bit_cast) && FAST_IO_HAS_BUILTIN(__builtin_lsx_vld)
#define FAST_IO_YYJSON_HAS_LSX 1
#if defined(__loongarch_asx) && FAST_IO_HAS_BUILTIN(__builtin_lasx_xvld)
#define FAST_IO_YYJSON_HAS_LASX 1
#endif
#endif
#endif

#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ || __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__) && \
	defined(__SIZEOF_INT__) && __SIZEOF_INT__ == 4 && __CHAR_BIT__ == 8 &&                                              \
	(defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__) || defined(__ALTIVEC__) ||                  \
	 defined(__loongarch_sx) || defined(__riscv_vector) || (defined(__s390x__) && defined(__VEC__))) &&                 \
	FAST_IO_HAS_BUILTIN(__builtin_shufflevector) && FAST_IO_HAS_BUILTIN(__builtin_convertvector) && FAST_IO_HAS_BUILTIN(__builtin_bit_cast)
#define FAST_IO_YYJSON_HAS_UNICODE_SIMD 1
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pshufb256) && \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256) && FAST_IO_HAS_BUILTIN(__builtin_ia32_palignr256)
#define FAST_IO_YYJSON_HAS_UTF_WIDE_LOOKUP 1
#endif
#endif

namespace fast_io::yyjson::details::simd
{

#if defined(FAST_IO_YYJSON_HAS_X86_SIMD)
namespace x86_ops
{

#if defined(FAST_IO_YYJSON_X86_BUILTIN)

using vec16 [[__gnu__::__vector_size__(16)]] = char;
using vec16s [[__gnu__::__vector_size__(16)]] = signed char;
using vec16u [[__gnu__::__vector_size__(16)]] = unsigned char;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec16 bcast16(unsigned char c) noexcept
{
	char const v{static_cast<char>(c)};
	return vec16{v, v, v, v, v, v, v, v, v, v, v, v, v, v, v, v};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec16 ws_lut16() noexcept
{
	return vec16{
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F,
		0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 load16(void const *p) noexcept
{
	vec16 v;
	__builtin_memcpy(__builtin_addressof(v), p, 16u);
	return v;
}

FAST_IO_GNU_ALWAYS_INLINE inline void store16(void *p, vec16 v) noexcept
{
	__builtin_memcpy(p, __builtin_addressof(v), 16u);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vor16(vec16 a, vec16 b) noexcept
{
	return a | b;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmpeq16(vec16 a, vec16 b) noexcept
{
	return __builtin_bit_cast(vec16, a == b);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_s8_16(vec16 a, vec16 b) noexcept
{
	return __builtin_bit_cast(vec16, __builtin_bit_cast(vec16s, a) < __builtin_bit_cast(vec16s, b));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_u8_20_16(vec16 v) noexcept
{
#if FAST_IO_HAS_BUILTIN(__builtin_ia32_pmaxub128)
	constexpr vec16 c1f{
		0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F,
		0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F};
	return __builtin_bit_cast(vec16, __builtin_ia32_pmaxub128(v, c1f) == c1f);
#else
	constexpr vec16u c1fu{
		0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu,
		0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu};
	return __builtin_bit_cast(vec16, __builtin_bit_cast(vec16u, v) <= c1fu);
#endif
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned movemask16(vec16 v) noexcept
{
	return static_cast<unsigned>(static_cast<::std::uint_least16_t>(__builtin_ia32_pmovmskb128(v)));
}

#if defined(FAST_IO_YYJSON_HAS_X86_SSSE3)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 pshufb16(vec16 lut, vec16 idx) noexcept
{
	return __builtin_ia32_pshufb128(lut, idx);
}
#endif

#if defined(FAST_IO_YYJSON_HAS_X86_AVX2)
using vec32 [[__gnu__::__vector_size__(32)]] = char;
using vec32s [[__gnu__::__vector_size__(32)]] = signed char;
using vec32u [[__gnu__::__vector_size__(32)]] = unsigned char;
using vec4di [[__gnu__::__vector_size__(32)]] = long long;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec32 zero32() noexcept
{
	return vec32{};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec32 bcast32(unsigned char c) noexcept
{
	char const v{static_cast<char>(c)};
	return vec32{
		v, v, v, v, v, v, v, v, v, v, v, v, v, v, v, v,
		v, v, v, v, v, v, v, v, v, v, v, v, v, v, v, v};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec32 ws_lut32() noexcept
{
	return vec32{
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70,
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 load32(void const *p) noexcept
{
	vec32 v;
	__builtin_memcpy(__builtin_addressof(v), p, 32u);
	return v;
}

FAST_IO_GNU_ALWAYS_INLINE inline void store32(void *p, vec32 v) noexcept
{
	__builtin_memcpy(p, __builtin_addressof(v), 32u);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 vor32(vec32 a, vec32 b) noexcept
{
	return a | b;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmpeq32(vec32 a, vec32 b) noexcept
{
	return __builtin_bit_cast(vec32, a == b);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmplt_s8_32(vec32 a, vec32 b) noexcept
{
	return __builtin_bit_cast(vec32, __builtin_bit_cast(vec32s, a) < __builtin_bit_cast(vec32s, b));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmplt_u8_20_32(vec32 v) noexcept
{
#if FAST_IO_HAS_BUILTIN(__builtin_ia32_pmaxub256)
	constexpr vec32 c1f{
		0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F,
		0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F, 0x1F};
	return __builtin_bit_cast(vec32, __builtin_ia32_pmaxub256(v, c1f) == c1f);
#else
	constexpr vec32u c1fu{
		0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu,
		0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu, 0x1Fu};
	return __builtin_bit_cast(vec32, __builtin_bit_cast(vec32u, v) <= c1fu);
#endif
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned movemask32(vec32 v) noexcept
{
	return static_cast<unsigned>(__builtin_ia32_pmovmskb256(v));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 pshufb32(vec32 lut, vec32 idx) noexcept
{
	return __builtin_ia32_pshufb256(lut, idx);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool testz32(vec32 v) noexcept
{
	auto const d{__builtin_bit_cast(vec4di, v)};
	return __builtin_ia32_ptestz256(d, d) != 0;
}
#endif

#if defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
using vec64 [[__gnu__::__vector_size__(64)]] = char;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec64 bcast64(unsigned char c) noexcept
{
	char const v{static_cast<char>(c)};
	return vec64{
		v, v, v, v, v, v, v, v, v, v, v, v, v, v, v, v,
		v, v, v, v, v, v, v, v, v, v, v, v, v, v, v, v,
		v, v, v, v, v, v, v, v, v, v, v, v, v, v, v, v,
		v, v, v, v, v, v, v, v, v, v, v, v, v, v, v, v};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec64 ws_lut64() noexcept
{
	return vec64{
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70,
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70,
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70,
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec64 load64(void const *p) noexcept
{
	vec64 v;
	__builtin_memcpy(__builtin_addressof(v), p, 64u);
	return v;
}

FAST_IO_GNU_ALWAYS_INLINE inline void store64(void *p, vec64 v) noexcept
{
	__builtin_memcpy(p, __builtin_addressof(v), 64u);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec64 vor64(vec64 a, vec64 b) noexcept
{
	return a | b;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t cmpeq64_mask(vec64 a, vec64 b) noexcept
{
	return static_cast<::std::uint_least64_t>(
		__builtin_ia32_cmpb512_mask(a, b, 0, static_cast<unsigned long long>(~0ULL)));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t cmpneq64_mask(vec64 a, vec64 b) noexcept
{
	return static_cast<::std::uint_least64_t>(
		__builtin_ia32_cmpb512_mask(a, b, 4, static_cast<unsigned long long>(~0ULL)));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t cmplt_s8_64_mask(vec64 a, vec64 b) noexcept
{
	return static_cast<::std::uint_least64_t>(
		__builtin_ia32_cmpb512_mask(a, b, 1, static_cast<unsigned long long>(~0ULL)));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t cmplt_u8_64_mask(vec64 a, vec64 b) noexcept
{
	return static_cast<::std::uint_least64_t>(
		__builtin_ia32_ucmpb512_mask(a, b, 1, static_cast<unsigned long long>(~0ULL)));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec64 pshufb64(vec64 lut, vec64 idx) noexcept
{
#if FAST_IO_HAS_BUILTIN(__builtin_ia32_pshufb512)
	return __builtin_ia32_pshufb512(lut, idx);
#else
	return __builtin_ia32_pshufb512_mask(lut, idx, vec64{}, static_cast<unsigned long long>(~0ULL));
#endif
}
#endif

#else // MSVC (`_MSC_VER && !__clang__`)

using vec16 = __m128i;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 bcast16(unsigned char c) noexcept
{
	return _mm_set1_epi8(static_cast<char>(c));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 ws_lut16() noexcept
{
	return _mm_setr_epi8(
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F,
		0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 load16(void const *p) noexcept
{
	return _mm_loadu_si128(static_cast<__m128i const *>(p));
}

FAST_IO_GNU_ALWAYS_INLINE inline void store16(void *p, vec16 v) noexcept
{
	_mm_storeu_si128(static_cast<__m128i *>(p), v);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vor16(vec16 a, vec16 b) noexcept
{
	return _mm_or_si128(a, b);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmpeq16(vec16 a, vec16 b) noexcept
{
	return _mm_cmpeq_epi8(a, b);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_s8_16(vec16 a, vec16 b) noexcept
{
	return _mm_cmpgt_epi8(b, a);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_u8_20_16(vec16 v) noexcept
{
	__m128i const c1f{_mm_set1_epi8(0x1F)};
	return _mm_cmpeq_epi8(_mm_max_epu8(v, c1f), c1f);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned movemask16(vec16 v) noexcept
{
	return static_cast<unsigned>(_mm_movemask_epi8(v));
}

#if defined(FAST_IO_YYJSON_HAS_X86_SSSE3)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 pshufb16(vec16 lut, vec16 idx) noexcept
{
	return _mm_shuffle_epi8(lut, idx);
}
#endif

#if defined(FAST_IO_YYJSON_HAS_X86_AVX2)
using vec32 = __m256i;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 zero32() noexcept
{
	return _mm256_setzero_si256();
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 bcast32(unsigned char c) noexcept
{
	return _mm256_set1_epi8(static_cast<char>(c));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 ws_lut32() noexcept
{
	return _mm256_setr_epi8(
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70,
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 load32(void const *p) noexcept
{
	return _mm256_loadu_si256(static_cast<__m256i const *>(p));
}

FAST_IO_GNU_ALWAYS_INLINE inline void store32(void *p, vec32 v) noexcept
{
	_mm256_storeu_si256(static_cast<__m256i *>(p), v);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 vor32(vec32 a, vec32 b) noexcept
{
	return _mm256_or_si256(a, b);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmpeq32(vec32 a, vec32 b) noexcept
{
	return _mm256_cmpeq_epi8(a, b);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmplt_s8_32(vec32 a, vec32 b) noexcept
{
	return _mm256_cmpgt_epi8(b, a);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmplt_u8_20_32(vec32 v) noexcept
{
	__m256i const c1f{_mm256_set1_epi8(0x1F)};
	return _mm256_cmpeq_epi8(_mm256_max_epu8(v, c1f), c1f);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned movemask32(vec32 v) noexcept
{
	return static_cast<unsigned>(_mm256_movemask_epi8(v));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 pshufb32(vec32 lut, vec32 idx) noexcept
{
	return _mm256_shuffle_epi8(lut, idx);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool testz32(vec32 v) noexcept
{
	return _mm256_testz_si256(v, v) != 0;
}
#endif

#if defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
using vec64 = __m512i;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec64 bcast64(unsigned char c) noexcept
{
	return _mm512_set1_epi8(static_cast<char>(c));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec64 ws_lut64() noexcept
{
	return _mm512_setr_epi32(
		0x7F7F7F20, 0x7F7F7F7F, 0x7F0A097F, 0x707F0D7F,
		0x7F7F7F20, 0x7F7F7F7F, 0x7F0A097F, 0x707F0D7F,
		0x7F7F7F20, 0x7F7F7F7F, 0x7F0A097F, 0x707F0D7F,
		0x7F7F7F20, 0x7F7F7F7F, 0x7F0A097F, 0x707F0D7F);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec64 load64(void const *p) noexcept
{
	return _mm512_loadu_si512(p);
}

FAST_IO_GNU_ALWAYS_INLINE inline void store64(void *p, vec64 v) noexcept
{
	_mm512_storeu_si512(p, v);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec64 vor64(vec64 a, vec64 b) noexcept
{
	return _mm512_or_si512(a, b);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t cmpeq64_mask(vec64 a, vec64 b) noexcept
{
	return static_cast<::std::uint_least64_t>(_mm512_cmpeq_epi8_mask(a, b));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t cmpneq64_mask(vec64 a, vec64 b) noexcept
{
	return static_cast<::std::uint_least64_t>(_mm512_cmpneq_epi8_mask(a, b));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t cmplt_s8_64_mask(vec64 a, vec64 b) noexcept
{
	return static_cast<::std::uint_least64_t>(_mm512_cmplt_epi8_mask(a, b));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t cmplt_u8_64_mask(vec64 a, vec64 b) noexcept
{
	return static_cast<::std::uint_least64_t>(_mm512_cmplt_epu8_mask(a, b));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec64 pshufb64(vec64 lut, vec64 idx) noexcept
{
	return _mm512_shuffle_epi8(lut, idx);
}
#endif

#endif // FAST_IO_YYJSON_X86_BUILTIN

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned ctz32(unsigned m) noexcept
{
#if defined(_MSC_VER) && !defined(__clang__)
	unsigned long idx{};
	_BitScanForward(&idx, m);
	return static_cast<unsigned>(idx);
#else
	return static_cast<unsigned>(__builtin_ctz(m));
#endif
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned ctz64(::std::uint_least64_t m) noexcept
{
#if defined(_MSC_VER) && !defined(__clang__)
#if defined(_M_X64)
	unsigned long idx{};
	_BitScanForward64(&idx, static_cast<unsigned __int64>(m));
	return static_cast<unsigned>(idx);
#else
	unsigned long idx{};
	if (static_cast<unsigned>(m) != 0u)
	{
		_BitScanForward(&idx, static_cast<unsigned>(m));
		return static_cast<unsigned>(idx);
	}
	_BitScanForward(&idx, static_cast<unsigned>(m >> 32u));
	return 32u + static_cast<unsigned>(idx);
#endif
#else
	return static_cast<unsigned>(__builtin_ctzll(m));
#endif
}

} // namespace x86_ops
#endif // FAST_IO_YYJSON_HAS_X86_SIMD

#if defined(FAST_IO_YYJSON_HAS_SVE)
namespace sve_ops
{

#if defined(FAST_IO_YYJSON_CLANG_SVE_ALIAS)
using pred_t = __SVBool_t;
using u8v_t = __SVUint8_t;
using s8v_t = __SVInt8_t;

pred_t ptrue() noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svptrue_b8)));
pred_t whilelt(::std::uint64_t, ::std::uint64_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svwhilelt_b8_u64)));
::std::uint64_t cntb() noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svcntb)));
u8v_t ld1(pred_t, unsigned char const *) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svld1_u8)));
u8v_t ld1rq(pred_t, unsigned char const *) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svld1rq_u8)));
void st1(pred_t, unsigned char *, u8v_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svst1_u8)));
u8v_t orr_n_u8(pred_t, u8v_t, unsigned char) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svorr_n_u8_x)));
u8v_t and_n_u8(pred_t, u8v_t, unsigned char) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svand_n_u8_x)));
u8v_t tbl_u8(u8v_t, u8v_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svtbl_u8)));
pred_t cmpeq_u8(pred_t, u8v_t, u8v_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svcmpeq_u8)));
pred_t cmpeq_n(pred_t, u8v_t, unsigned char) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svcmpeq_n_u8)));
pred_t cmplt_u8_n(pred_t, u8v_t, unsigned char) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svcmplt_n_u8)));
s8v_t as_s8(u8v_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_reinterpret_s8_u8)));
pred_t cmplt_s8_n(pred_t, s8v_t, signed char) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svcmplt_n_s8)));
pred_t orr_z(pred_t, pred_t, pred_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svorr_b_z)));
pred_t not_z(pred_t, pred_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svnot_b_z)));
bool any(pred_t, pred_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svptest_any)));
pred_t brkb_z(pred_t, pred_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svbrkb_b_z)));
::std::uint64_t cntp(pred_t, pred_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svcntp_b8)));
#if defined(FAST_IO_YYJSON_HAS_SVE2)
pred_t match_u8(pred_t, u8v_t, u8v_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svmatch_u8)));
pred_t nmatch_u8(pred_t, u8v_t, u8v_t) noexcept __attribute__((__clang_arm_builtin_alias(__builtin_sve_svnmatch_u8)));
#endif
#else
using pred_t = svbool_t;
using u8v_t = svuint8_t;
using s8v_t = svint8_t;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t ptrue() noexcept
{
	return svptrue_b8();
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t whilelt(::std::uint64_t a, ::std::uint64_t b) noexcept
{
	return svwhilelt_b8_u64(a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint64_t cntb() noexcept
{
	return svcntb();
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline u8v_t ld1(pred_t pg, unsigned char const *p) noexcept
{
	return svld1_u8(pg, p);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline u8v_t ld1rq(pred_t pg, unsigned char const *p) noexcept
{
	return svld1rq_u8(pg, p);
}
FAST_IO_GNU_ALWAYS_INLINE inline void st1(pred_t pg, unsigned char *p, u8v_t v) noexcept
{
	svst1_u8(pg, p, v);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline u8v_t orr_n_u8(pred_t pg, u8v_t v, unsigned char c) noexcept
{
	return svorr_n_u8_x(pg, v, c);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline u8v_t and_n_u8(pred_t pg, u8v_t v, unsigned char c) noexcept
{
	return svand_n_u8_x(pg, v, c);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline u8v_t tbl_u8(u8v_t data, u8v_t idx) noexcept
{
	return svtbl_u8(data, idx);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t cmpeq_u8(pred_t pg, u8v_t a, u8v_t b) noexcept
{
	return svcmpeq_u8(pg, a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t cmpeq_n(pred_t pg, u8v_t a, unsigned char c) noexcept
{
	return svcmpeq_n_u8(pg, a, c);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t cmplt_u8_n(pred_t pg, u8v_t a, unsigned char c) noexcept
{
	return svcmplt_n_u8(pg, a, c);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline s8v_t as_s8(u8v_t a) noexcept
{
	return svreinterpret_s8_u8(a);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t cmplt_s8_n(pred_t pg, s8v_t a, signed char c) noexcept
{
	return svcmplt_n_s8(pg, a, c);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t orr_z(pred_t pg, pred_t a, pred_t b) noexcept
{
	return svorr_b_z(pg, a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t not_z(pred_t pg, pred_t a) noexcept
{
	return svnot_b_z(pg, a);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool any(pred_t pg, pred_t a) noexcept
{
	return svptest_any(pg, a);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t brkb_z(pred_t pg, pred_t a) noexcept
{
	return svbrkb_b_z(pg, a);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint64_t cntp(pred_t pg, pred_t a) noexcept
{
	return svcntp_b8(pg, a);
}
#if defined(FAST_IO_YYJSON_HAS_SVE2)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t match_u8(pred_t pg, u8v_t a, u8v_t b) noexcept
{
	return svmatch_u8(pg, a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline pred_t nmatch_u8(pred_t pg, u8v_t a, u8v_t b) noexcept
{
	return svnmatch_u8(pg, a, b);
}
#endif
#endif

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned first_true_index(pred_t pg, pred_t hit) noexcept
{
	return static_cast<unsigned>(cntp(pg, brkb_z(pg, hit)));
}

alignas(16) inline constexpr unsigned char ws_match_set16[16]{
	0x20u, 0x09u, 0x0Au, 0x0Du, 0x20u, 0x20u, 0x20u, 0x20u,
	0x20u, 0x20u, 0x20u, 0x20u, 0x20u, 0x20u, 0x20u, 0x20u};

alignas(16) inline constexpr unsigned char ws_nibble_lut16[16]{
	0x20u, 0x7Fu, 0x7Fu, 0x7Fu, 0x7Fu, 0x7Fu, 0x7Fu, 0x7Fu,
	0x7Fu, 0x09u, 0x0Au, 0x7Fu, 0x7Fu, 0x0Du, 0x7Fu, 0x70u};

alignas(16) inline constexpr unsigned char struct_rfc8259_set16[16]{
	0x22u, 0x7Bu, 0x7Du, 0x5Bu, 0x5Du, 0x22u, 0x22u, 0x22u,
	0x22u, 0x22u, 0x22u, 0x22u, 0x22u, 0x22u, 0x22u, 0x22u};

alignas(16) inline constexpr unsigned char struct_ext_set16[16]{
	0x22u, 0x7Bu, 0x7Du, 0x5Bu, 0x5Du, 0x27u, 0x2Fu, 0x22u,
	0x22u, 0x22u, 0x22u, 0x22u, 0x22u, 0x22u, 0x22u, 0x22u};

} // namespace sve_ops
#endif // FAST_IO_YYJSON_HAS_SVE

#if defined(FAST_IO_YYJSON_HAS_NEON)
namespace neon_ops
{

#if defined(FAST_IO_YYJSON_MSVC_NEON)
using vec16 = uint8x16_t;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 bcast16(unsigned char c) noexcept
{
	return vdupq_n_u8(c);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 load16(void const *p) noexcept
{
	return vld1q_u8(static_cast<::std::uint8_t const *>(p));
}
FAST_IO_GNU_ALWAYS_INLINE inline void store16(void *p, vec16 v) noexcept
{
	vst1q_u8(static_cast<::std::uint8_t *>(p), v);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vor16(vec16 a, vec16 b) noexcept
{
	return vorrq_u8(a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vand16(vec16 a, vec16 b) noexcept
{
	return vandq_u8(a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vmvn16(vec16 a) noexcept
{
	return vmvnq_u8(a);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmpeq16(vec16 a, vec16 b) noexcept
{
	return vceqq_u8(a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_u8_16(vec16 a, vec16 b) noexcept
{
	return vcltq_u8(a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_s8_20_16(vec16 v) noexcept
{
	return vcltq_s8(vreinterpretq_s8_u8(v), vdupq_n_s8(0x20));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_s8_0_16(vec16 v) noexcept
{
	return vcltq_s8(vreinterpretq_s8_u8(v), vdupq_n_s8(0));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vpadd16(vec16 a, vec16 b) noexcept
{
	return vpaddq_u8(a, b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned movemask32(vec16 m0, vec16 m1) noexcept
{
	alignas(16) static constexpr ::std::uint8_t bm_arr[16]{
		0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u,
		0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u};
	vec16 const bm{vld1q_u8(bm_arr)};
	vec16 const p0{vpaddq_u8(vandq_u8(m0, bm), vandq_u8(m1, bm))};
	vec16 const p1{vpaddq_u8(p0, p0)};
	vec16 const p2{vpaddq_u8(p1, p1)};
	return static_cast<unsigned>(vgetq_lane_u32(vreinterpretq_u32_u8(p2), 0));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t
movemask64(vec16 m0, vec16 m1, vec16 m2, vec16 m3) noexcept
{
	alignas(16) static constexpr ::std::uint8_t bm_arr[16]{
		0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u,
		0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u};
	vec16 const bm{vld1q_u8(bm_arr)};
	vec16 const p0{vpaddq_u8(vandq_u8(m0, bm), vandq_u8(m1, bm))};
	vec16 const p1{vpaddq_u8(vandq_u8(m2, bm), vandq_u8(m3, bm))};
	vec16 const q0{vpaddq_u8(p0, p1)};
	vec16 const r0{vpaddq_u8(q0, q0)};
	return static_cast<::std::uint_least64_t>(vgetq_lane_u64(vreinterpretq_u64_u8(r0), 0));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned long long nibble_mask64(vec16 m) noexcept
{
	return vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(m), 4)), 0);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned ctz_nibble(unsigned long long bits) noexcept
{
	unsigned long idx{};
	_BitScanForward64(&idx, bits);
	return static_cast<unsigned>(idx) >> 2u;
}
#else
using vec16 [[__gnu__::__vector_size__(16)]] = unsigned char;
using vec16s [[__gnu__::__vector_size__(16)]] = signed char;
using vec8hu [[__gnu__::__vector_size__(16)]] = unsigned short;
using vec8qu [[__gnu__::__vector_size__(8)]] = unsigned char;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec16 bcast16(unsigned char c) noexcept
{
	return vec16{c, c, c, c, c, c, c, c, c, c, c, c, c, c, c, c};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec16 ws_lut16() noexcept
{
	return vec16{
		0x20u, 0x7Fu, 0x7Fu, 0x7Fu, 0x7Fu, 0x7Fu, 0x7Fu, 0x7Fu,
		0x7Fu, 0x09u, 0x0Au, 0x7Fu, 0x7Fu, 0x0Du, 0x7Fu, 0x70u};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 load16(void const *p) noexcept
{
	vec16 v;
	__builtin_memcpy(__builtin_addressof(v), p, 16u);
	return v;
}

FAST_IO_GNU_ALWAYS_INLINE inline void store16(void *p, vec16 v) noexcept
{
	__builtin_memcpy(p, __builtin_addressof(v), 16u);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vor16(vec16 a, vec16 b) noexcept
{
	return a | b;
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vand16(vec16 a, vec16 b) noexcept
{
	return a & b;
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vmvn16(vec16 a) noexcept
{
	return ~a;
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmpeq16(vec16 a, vec16 b) noexcept
{
	return __builtin_bit_cast(vec16, a == b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_u8_16(vec16 a, vec16 b) noexcept
{
	return __builtin_bit_cast(vec16, a < b);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_s8_20_16(vec16 v) noexcept
{
	constexpr vec16s v20s{
		0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
		0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20};
	return __builtin_bit_cast(vec16, __builtin_bit_cast(vec16s, v) < v20s);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_s8_0_16(vec16 v) noexcept
{
	constexpr vec16s v0s{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
	return __builtin_bit_cast(vec16, __builtin_bit_cast(vec16s, v) < v0s);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vpadd16(vec16 a, vec16 b) noexcept
{
#if FAST_IO_HAS_BUILTIN(__builtin_aarch64_addpv16qi)
	return __builtin_bit_cast(
		vec16,
		__builtin_aarch64_addpv16qi(__builtin_bit_cast(vec16s, a), __builtin_bit_cast(vec16s, b)));
#elif FAST_IO_HAS_BUILTIN(__builtin_neon_vpaddq_v)
	return __builtin_bit_cast(
		vec16,
		__builtin_neon_vpaddq_v(__builtin_bit_cast(vec16s, a), __builtin_bit_cast(vec16s, b), 48));
#else
	vec16 const ev{__builtin_shufflevector(
		a, b, 0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30)};
	vec16 const od{__builtin_shufflevector(
		a, b, 1, 3, 5, 7, 9, 11, 13, 15, 17, 19, 21, 23, 25, 27, 29, 31)};
	return ev | od;
#endif
}
/// @brief Collapses two 16-byte `0x00`/`0xFF` masks (`32` bytes) into a 32-bit `1`-bit-per-byte mask via `addp.16b` (`1` `fmov` total!).
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned
movemask32(vec16 m0, vec16 m1) noexcept
{
	constexpr vec16 bm{
		0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u,
		0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u};
	vec16 const p0{vpadd16(m0 & bm, m1 & bm)};
	vec16 const p1{vpadd16(p0, p0)};
	vec16 const p2{vpadd16(p1, p1)};
	unsigned r{};
	__builtin_memcpy(__builtin_addressof(r), __builtin_addressof(p2), 4u);
	return r;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t
movemask64(vec16 m0, vec16 m1, vec16 m2, vec16 m3) noexcept
{
	constexpr vec16 bm{
		0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u,
		0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u, 0x40u, 0x80u};
	vec16 const p0{vpadd16(m0 & bm, m1 & bm)};
	vec16 const p1{vpadd16(m2 & bm, m3 & bm)};
	vec16 const q0{vpadd16(p0, p1)};
	vec16 const r0{vpadd16(q0, q0)};
	::std::uint_least64_t r{};
	__builtin_memcpy(__builtin_addressof(r), __builtin_addressof(r0), 8u);
	return r;
}

#if FAST_IO_HAS_BUILTIN(__builtin_aarch64_qtbl1v16qi_uuu) || FAST_IO_HAS_BUILTIN(__builtin_neon_vqtbl1q_v)
#define FAST_IO_YYJSON_NEON_HAS_QTBL1 1
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 qtbl1_16(vec16 lut, vec16 idx) noexcept
{
#if FAST_IO_HAS_BUILTIN(__builtin_aarch64_qtbl1v16qi_uuu)
	return __builtin_aarch64_qtbl1v16qi_uuu(lut, idx);
#else
	return __builtin_bit_cast(
		vec16,
		__builtin_neon_vqtbl1q_v(__builtin_bit_cast(vec16s, lut), __builtin_bit_cast(vec16s, idx), 48));
#endif
}
#endif

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned long long nibble_mask64(vec16 m) noexcept
{
#if FAST_IO_HAS_BUILTIN(__builtin_convertvector)
	vec8qu const n{__builtin_convertvector(__builtin_bit_cast(vec8hu, m) >> 4u, vec8qu)};
#elif FAST_IO_HAS_BUILTIN(__builtin_aarch64_shrn_nv8hi_uus)
	vec8qu const n{__builtin_aarch64_shrn_nv8hi_uus(__builtin_bit_cast(vec8hu, m), 4)};
#else
	using vec8hs [[__gnu__::__vector_size__(16)]] = short;
	auto const n{__builtin_aarch64_shrn_nv8hi(__builtin_bit_cast(vec8hs, m), 4)};
#endif
	unsigned long long r{};
	__builtin_memcpy(__builtin_addressof(r), __builtin_addressof(n), 8u);
	return r;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned ctz_nibble(unsigned long long bits) noexcept
{
	return static_cast<unsigned>(__builtin_ctzll(bits)) >> 2u;
}
#endif

} // namespace neon_ops
#endif // FAST_IO_YYJSON_HAS_NEON

#if defined(FAST_IO_YYJSON_HAS_LSX)
namespace la_ops
{

using vec16 [[__gnu__::__vector_size__(16)]] = signed char;
using vec16u [[__gnu__::__vector_size__(16)]] = unsigned char;
using vec4si [[__gnu__::__vector_size__(16)]] = int;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec16 ws_lut16() noexcept
{
	return vec16{
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F,
		0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 shuf_nibble16(vec16 lut, vec16 v) noexcept
{
	auto const idx{__builtin_bit_cast(vec16, __builtin_lsx_vandi_b(__builtin_bit_cast(vec16u, v), 15))};
	return __builtin_bit_cast(vec16, __builtin_lsx_vshuf_b(lut, lut, idx));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 bcast16(unsigned char c) noexcept
{
	return __builtin_bit_cast(vec16, __builtin_lsx_vreplgr2vr_b(static_cast<int>(c)));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 load16(void const *p) noexcept
{
	return __builtin_bit_cast(vec16, __builtin_lsx_vld(p, 0));
}

FAST_IO_GNU_ALWAYS_INLINE inline void store16(void *p, vec16 v) noexcept
{
	__builtin_lsx_vst(v, p, 0);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 vor16(vec16 a, vec16 b) noexcept
{
	return a | b;
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmpeq16(vec16 a, vec16 b) noexcept
{
	return __builtin_bit_cast(vec16, __builtin_lsx_vseq_b(a, b));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_s8_16(vec16 a, vec16 b) noexcept
{
	return __builtin_bit_cast(vec16, __builtin_lsx_vslt_b(a, b));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec16 cmplt_u8_16(vec16 a, vec16 b) noexcept
{
	return __builtin_bit_cast(vec16, __builtin_bit_cast(vec16u, a) < __builtin_bit_cast(vec16u, b));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned movemask16(vec16 m) noexcept
{
	auto const w{__builtin_bit_cast(vec4si, __builtin_lsx_vmskltz_b(m))};
	return static_cast<unsigned>(__builtin_lsx_vpickve2gr_wu(w, 0)) & 0xFFFFu;
}

#if defined(FAST_IO_YYJSON_HAS_LASX)
using vec32 [[__gnu__::__vector_size__(32)]] = signed char;
using vec32u [[__gnu__::__vector_size__(32)]] = unsigned char;
using vec8si [[__gnu__::__vector_size__(32)]] = int;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr vec32 ws_lut32() noexcept
{
	return vec32{
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70,
		0x20, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x09, 0x0A, 0x7F, 0x7F, 0x0D, 0x7F, 0x70};
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 shuf_nibble32(vec32 lut, vec32 v) noexcept
{
	auto const idx{__builtin_bit_cast(vec32, __builtin_lasx_xvandi_b(__builtin_bit_cast(vec32u, v), 15))};
	return __builtin_bit_cast(vec32, __builtin_lasx_xvshuf_b(lut, lut, idx));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 bcast32(unsigned char c) noexcept
{
	return __builtin_bit_cast(vec32, __builtin_lasx_xvreplgr2vr_b(static_cast<int>(c)));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 load32(void const *p) noexcept
{
	return __builtin_bit_cast(vec32, __builtin_lasx_xvld(p, 0));
}

FAST_IO_GNU_ALWAYS_INLINE inline void store32(void *p, vec32 v) noexcept
{
	__builtin_lasx_xvst(v, p, 0);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 vor32(vec32 a, vec32 b) noexcept
{
	return a | b;
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmpeq32(vec32 a, vec32 b) noexcept
{
	return __builtin_bit_cast(vec32, __builtin_lasx_xvseq_b(a, b));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmplt_s8_32(vec32 a, vec32 b) noexcept
{
	return __builtin_bit_cast(vec32, __builtin_lasx_xvslt_b(a, b));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline vec32 cmplt_u8_32(vec32 a, vec32 b) noexcept
{
	return __builtin_bit_cast(vec32, __builtin_bit_cast(vec32u, a) < __builtin_bit_cast(vec32u, b));
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned movemask32(vec32 m) noexcept
{
	auto const w{__builtin_bit_cast(vec8si, __builtin_lasx_xvmskltz_b(m))};
	unsigned const lo{static_cast<unsigned>(__builtin_lasx_xvpickve2gr_wu(w, 0)) & 0xFFFFu};
	unsigned const hi{static_cast<unsigned>(__builtin_lasx_xvpickve2gr_wu(w, 4)) & 0xFFFFu};
	return lo | (hi << 16u);
}
#endif

} // namespace la_ops
#endif // FAST_IO_YYJSON_HAS_LSX

namespace swar_ops
{
using word_t = ::std::conditional_t<(sizeof(::std::size_t) >= 8u), ::std::uint_least64_t, ::std::uint_least32_t>;
inline constexpr ::std::size_t word_bytes{sizeof(word_t)};
inline constexpr word_t lo_ones{
	sizeof(word_t) == 8u ? static_cast<word_t>(0x0101010101010101ULL) : static_cast<word_t>(0x01010101u)};
inline constexpr word_t hi_bits{
	sizeof(word_t) == 8u ? static_cast<word_t>(0x8080808080808080ULL) : static_cast<word_t>(0x80808080u)};

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr word_t bcast(unsigned char c) noexcept
{
	return static_cast<word_t>(static_cast<word_t>(c) * lo_ones);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline word_t load_le(void const *p) noexcept
{
	word_t w{};
	__builtin_memcpy(__builtin_addressof(w), p, sizeof(word_t));
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
	if constexpr (sizeof(word_t) == 8u)
	{
		w = __builtin_bswap64(w);
	}
	else
	{
		w = __builtin_bswap32(w);
	}
#endif
	return w;
}

FAST_IO_GNU_ALWAYS_INLINE inline void copy_word(void *dst, void const *src) noexcept
{
	word_t raw{};
	__builtin_memcpy(__builtin_addressof(raw), src, sizeof(word_t));
	__builtin_memcpy(dst, __builtin_addressof(raw), sizeof(word_t));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr word_t has_zero(word_t x) noexcept
{
	return static_cast<word_t>((x - lo_ones) & (~x) & hi_bits);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr word_t has_eq(word_t w, unsigned char c) noexcept
{
	return has_zero(static_cast<word_t>(w ^ bcast(c)));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr word_t has_lt20_only(word_t w) noexcept
{
	return static_cast<word_t>((w - bcast(0x20u)) & (~w) & hi_bits);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr word_t has_lt20_or_hi(word_t w) noexcept
{
	return static_cast<word_t>(((w - bcast(0x20u)) | w) & hi_bits);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr word_t string_stop_mask(
	word_t w, unsigned char quote_ch = 0x22u) noexcept
{
	word_t const xq{static_cast<word_t>(w ^ bcast(quote_ch))};
	word_t const xb{static_cast<word_t>(w ^ bcast(0x5Cu))};
	return static_cast<word_t>(
		(((xq - lo_ones) & (~xq)) | ((xb - lo_ones) & (~xb)) | (w - bcast(0x20u)) | w) & hi_bits);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned first_byte(word_t mask) noexcept
{
	if constexpr (sizeof(word_t) == 8u)
	{
#if defined(_MSC_VER) && !defined(__clang__) && defined(_M_X64)
		unsigned long idx{};
		_BitScanForward64(&idx, static_cast<unsigned __int64>(mask));
		return static_cast<unsigned>(idx) >> 3u;
#else
		return static_cast<unsigned>(__builtin_ctzll(mask)) >> 3u;
#endif
	}
	else
	{
#if defined(_MSC_VER) && !defined(__clang__)
		unsigned long idx{};
		_BitScanForward(&idx, static_cast<unsigned long>(mask));
		return static_cast<unsigned>(idx) >> 3u;
#else
		return static_cast<unsigned>(__builtin_ctz(static_cast<unsigned>(mask))) >> 3u;
#endif
	}
}
inline constexpr bool ascii_plain_str_lut[256]{
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,
	1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

} // namespace swar_ops

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t
prefix_xor64(::std::uint_least64_t q) noexcept
{
#if defined(FAST_IO_YYJSON_HAS_X86_PCLMUL)
#if defined(_MSC_VER) && !defined(__clang__)
	__m128i const vq{_mm_cvtsi64_si128(static_cast<long long>(q))};
	__m128i const ones{_mm_set1_epi8(-1)};
	return static_cast<::std::uint_least64_t>(_mm_cvtsi128_si64(_mm_clmulepi64_si128(vq, ones, 0)));
#else
	using v2di [[__gnu__::__vector_size__(16)]] = long long;
	v2di const vq{static_cast<long long>(q), 0LL};
	v2di const ones{-1LL, 0LL};
	v2di const prod{__builtin_ia32_pclmulqdq128(vq, ones, 0)};
	return static_cast<::std::uint_least64_t>(prod[0]);
#endif
#else
	q ^= (q << 1u);
	q ^= (q << 2u);
	q ^= (q << 4u);
	q ^= (q << 8u);
	q ^= (q << 16u);
	q ^= (q << 32u);
	return q;
#endif
}

[[nodiscard]] inline constexpr bool is_json_ws_byte(unsigned char c) noexcept
{
	return c == 0x20u || c == 0x09u || c == 0x0Au || c == 0x0Du;
}

template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
[[nodiscard]] inline char_type const *
skip_whitespace_simd_tail(char_type const *cur, char_type const *end) noexcept
{
#if defined(FAST_IO_YYJSON_HAS_X86_SIMD)
#if defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
	if (static_cast<::std::size_t>(end - cur) >= 64u)
	{
		auto const lut{x86_ops::ws_lut64()};
		while (static_cast<::std::size_t>(end - cur) >= 64u)
		{
			auto const v{x86_ops::load64(cur)};
			::std::uint_least64_t const non_ws{x86_ops::cmpneq64_mask(x86_ops::pshufb64(lut, v), v)};
			if (non_ws != 0ULL)
			{
				return cur + x86_ops::ctz64(non_ws);
			}
			cur += 64u;
		}
	}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_AVX2)
	if (static_cast<::std::size_t>(end - cur) >= 32u)
	{
		auto const lut{x86_ops::ws_lut32()};
		while (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const v{x86_ops::load32(cur)};
			unsigned const non_ws{~x86_ops::movemask32(x86_ops::cmpeq32(x86_ops::pshufb32(lut, v), v))};
			if (non_ws != 0u)
			{
				return cur + x86_ops::ctz32(non_ws);
			}
			cur += 32u;
		}
	}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_SSE2)
	if (static_cast<::std::size_t>(end - cur) >= 16u)
	{
#if defined(FAST_IO_YYJSON_HAS_X86_SSSE3)
		auto const lut{x86_ops::ws_lut16()};
		while (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v{x86_ops::load16(cur)};
			unsigned const non_ws{x86_ops::movemask16(x86_ops::cmpeq16(x86_ops::pshufb16(lut, v), v)) ^ 0xFFFFu};
			if (non_ws != 0u)
			{
				return cur + x86_ops::ctz32(non_ws);
			}
			cur += 16u;
		}
#else
		auto const v_sp{x86_ops::bcast16(0x20u)};
		auto const v_ht{x86_ops::bcast16(0x09u)};
		auto const v_lf{x86_ops::bcast16(0x0Au)};
		auto const v_cr{x86_ops::bcast16(0x0Du)};
		while (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v{x86_ops::load16(cur)};
			auto const ws{x86_ops::vor16(
				x86_ops::vor16(x86_ops::cmpeq16(v, v_sp), x86_ops::cmpeq16(v, v_ht)),
				x86_ops::vor16(x86_ops::cmpeq16(v, v_lf), x86_ops::cmpeq16(v, v_cr)))};
			unsigned const non_ws{x86_ops::movemask16(ws) ^ 0xFFFFu};
			if (non_ws != 0u)
			{
				return cur + x86_ops::ctz32(non_ws);
			}
			cur += 16u;
		}
#endif
	}
#endif
#elif defined(FAST_IO_YYJSON_HAS_SVE2)
	::std::size_t const vl{static_cast<::std::size_t>(sve_ops::cntb())};
	auto const pg_full{sve_ops::ptrue()};
	auto const pat{sve_ops::ld1rq(pg_full, sve_ops::ws_match_set16)};
	while (static_cast<::std::size_t>(end - cur) >= vl)
	{
		auto const v{sve_ops::ld1(pg_full, reinterpret_cast<unsigned char const *>(cur))};
		auto const non_ws{sve_ops::nmatch_u8(pg_full, v, pat)};
		if (sve_ops::any(pg_full, non_ws))
		{
			return cur + sve_ops::first_true_index(pg_full, non_ws);
		}
		cur += vl;
	}
	if (cur != end)
	{
		::std::size_t const rem{static_cast<::std::size_t>(end - cur)};
		auto const pg_tail{sve_ops::whilelt(0u, rem)};
		auto const v{sve_ops::ld1(pg_tail, reinterpret_cast<unsigned char const *>(cur))};
		auto const non_ws{sve_ops::nmatch_u8(pg_tail, v, pat)};
		return sve_ops::any(pg_tail, non_ws) ? (cur + sve_ops::first_true_index(pg_tail, non_ws)) : end;
	}
	return cur;
#elif defined(FAST_IO_YYJSON_HAS_SVE)
	::std::size_t const vl{static_cast<::std::size_t>(sve_ops::cntb())};
	auto const lut{sve_ops::ld1(sve_ops::whilelt(0u, 16u), sve_ops::ws_nibble_lut16)};
	auto const pg_full{sve_ops::ptrue()};
	while (static_cast<::std::size_t>(end - cur) >= vl)
	{
		auto const v{sve_ops::ld1(pg_full, reinterpret_cast<unsigned char const *>(cur))};
		auto const ws{sve_ops::cmpeq_u8(pg_full, sve_ops::tbl_u8(lut, sve_ops::and_n_u8(pg_full, v, 0x0Fu)), v)};
		auto const non_ws{sve_ops::not_z(pg_full, ws)};
		if (sve_ops::any(pg_full, non_ws))
		{
			return cur + sve_ops::first_true_index(pg_full, non_ws);
		}
		cur += vl;
	}
	if (cur != end)
	{
		::std::size_t const rem{static_cast<::std::size_t>(end - cur)};
		auto const pg_tail{sve_ops::whilelt(0u, rem)};
		auto const v{sve_ops::ld1(pg_tail, reinterpret_cast<unsigned char const *>(cur))};
		auto const ws{sve_ops::cmpeq_u8(pg_tail, sve_ops::tbl_u8(lut, sve_ops::and_n_u8(pg_tail, v, 0x0Fu)), v)};
		auto const non_ws{sve_ops::not_z(pg_tail, ws)};
		return sve_ops::any(pg_tail, non_ws) ? (cur + sve_ops::first_true_index(pg_tail, non_ws)) : end;
	}
	return cur;
#elif defined(FAST_IO_YYJSON_HAS_NEON)
	if (static_cast<::std::size_t>(end - cur) >= 16u)
	{
#if defined(FAST_IO_YYJSON_NEON_HAS_QTBL1)
		auto const lut{neon_ops::ws_lut16()};
		auto const m0f{neon_ops::bcast16(0x0Fu)};
		while (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const v0{neon_ops::load16(cur)};
			auto const v1{neon_ops::load16(cur + 16u)};
			auto const nws0{neon_ops::vmvn16(neon_ops::cmpeq16(neon_ops::qtbl1_16(lut, neon_ops::vand16(v0, m0f)), v0))};
			auto const nws1{neon_ops::vmvn16(neon_ops::cmpeq16(neon_ops::qtbl1_16(lut, neon_ops::vand16(v1, m0f)), v1))};
			if (neon_ops::nibble_mask64(neon_ops::vor16(nws0, nws1)) != 0ULL) [[likely]]
			{
				unsigned long long const b0{neon_ops::nibble_mask64(nws0)};
				if (b0 != 0ULL)
				{
					return cur + neon_ops::ctz_nibble(b0);
				}
				return cur + 16u + neon_ops::ctz_nibble(neon_ops::nibble_mask64(nws1));
			}
			cur += 32u;
		}
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v{neon_ops::load16(cur)};
			auto const ws{neon_ops::cmpeq16(neon_ops::qtbl1_16(lut, neon_ops::vand16(v, m0f)), v)};
			unsigned long long const bits{neon_ops::nibble_mask64(neon_ops::vmvn16(ws))};
			if (bits != 0ULL)
			{
				return cur + neon_ops::ctz_nibble(bits);
			}
			cur += 16u;
		}
#else
		auto const v_sp{neon_ops::bcast16(0x20u)};
		auto const v_ht{neon_ops::bcast16(0x09u)};
		auto const v_lf{neon_ops::bcast16(0x0Au)};
		auto const v_cr{neon_ops::bcast16(0x0Du)};
		while (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v{neon_ops::load16(cur)};
			auto const ws{neon_ops::vor16(
				neon_ops::vor16(neon_ops::cmpeq16(v, v_sp), neon_ops::cmpeq16(v, v_ht)),
				neon_ops::vor16(neon_ops::cmpeq16(v, v_lf), neon_ops::cmpeq16(v, v_cr)))};
			unsigned long long const bits{neon_ops::nibble_mask64(neon_ops::vmvn16(ws))};
			if (bits != 0ULL)
			{
				return cur + neon_ops::ctz_nibble(bits);
			}
			cur += 16u;
		}
#endif
	}
#elif defined(FAST_IO_YYJSON_HAS_LSX)
#if defined(FAST_IO_YYJSON_HAS_LASX)
	if (static_cast<::std::size_t>(end - cur) >= 32u)
	{
		auto const lut{la_ops::ws_lut32()};
		while (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const v{la_ops::load32(cur)};
			unsigned const non_ws{~la_ops::movemask32(la_ops::cmpeq32(la_ops::shuf_nibble32(lut, v), v))};
			if (non_ws != 0u)
			{
				return cur + static_cast<unsigned>(__builtin_ctz(non_ws));
			}
			cur += 32u;
		}
	}
#endif
	if (static_cast<::std::size_t>(end - cur) >= 16u)
	{
		auto const lut{la_ops::ws_lut16()};
		while (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v{la_ops::load16(cur)};
			unsigned const non_ws{la_ops::movemask16(la_ops::cmpeq16(la_ops::shuf_nibble16(lut, v), v)) ^ 0xFFFFu};
			if (non_ws != 0u)
			{
				return cur + static_cast<unsigned>(__builtin_ctz(non_ws));
			}
			cur += 16u;
		}
	}
#else
	constexpr auto sp_word{swar_ops::bcast(0x20u)};
	while (static_cast<::std::size_t>(end - cur) >= swar_ops::word_bytes)
	{
		if (swar_ops::load_le(cur) != sp_word)
		{
			break;
		}
		cur += swar_ops::word_bytes;
	}
#endif
	while (cur != end && is_json_ws_byte(static_cast<unsigned char>(*cur)))
	{
		++cur;
	}
	return cur;
}

/// @brief Skips RFC 8259 whitespace (`' '`, `'\t'`, `'\n'`, `'\r'`).
///        Fast-paths minified tokens and 1..16-space pretty-JSON indentation in pure GPRs (zero NEON `fmov` latency,
///        zero vector LUT stack spills in `read_doc_rfc8259_flat`) before delegating `> 16B` runs to SIMD!
template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type const *
skip_whitespace(char_type const *cur, char_type const *end) noexcept
{
	if (cur == end)
	{
		return cur;
	}
	auto const c0{static_cast<unsigned char>(*cur)};
	if (c0 > 0x20u || !is_json_ws_byte(c0))
	{
		return cur;
	}
	++cur;
	if (cur == end)
	{
		return cur;
	}
	auto const c1{static_cast<unsigned char>(*cur)};
	if (c1 > 0x20u)
	{
		return cur;
	}
	FAST_IO_IF_NOT_CONSTEVAL
	{
		if constexpr (sizeof(::std::size_t) >= 8u)
		{
			if (c1 == 0x0Au)
			{
				++cur;
			}
			// Zero-`fmov` 64-bit GPR space/newline loop (handles arbitrarily deep indentation & blank lines in pure GPRs!):
			constexpr ::std::uint_least64_t sp8{0x2020202020202020ULL};
			while (static_cast<::std::size_t>(end - cur) >= 8u)
			{
				::std::uint_least64_t const w{swar_ops::load_le(cur)};
				::std::uint_least64_t const diff{w ^ sp8};
				if (diff != 0ULL)
				{
					unsigned const idx{swar_ops::first_byte(diff)};
					auto const ch{static_cast<unsigned char>(cur[idx])};
					if (ch > 0x20u || !is_json_ws_byte(ch))
					{
						return cur + idx;
					}
					cur += idx + 1u;
					if (ch == 0x0Au)
					{
						continue;
					}
					break;
				}
				cur += 8u;
			}
			if (cur == end)
			{
				return cur;
			}
			auto const cn{static_cast<unsigned char>(*cur)};
			if (cn > 0x20u || !is_json_ws_byte(cn))
			{
				return cur;
			}
		}
		return skip_whitespace_simd_tail(cur, end);
	}
	while (cur != end && is_json_ws_byte(static_cast<unsigned char>(*cur)))
	{
		++cur;
	}
	return cur;
}

/// @brief Scans plain unescaped ASCII inside a JSON string `[cur, end)` up to the first byte equal to `QuoteCh`,
///        `'\\'`, `< 0x20` (control), or `>= 0x80` (UTF-8 non-ASCII).
///        Note: signed int8 `< 0x20` simultaneously matches `0x00..0x1F` AND `0x80..0xFF` (`-128..-1`) in 1 comparison!
template <unsigned char QuoteCh = 0x22u, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type const *
scan_string_plain_ascii(char_type const *cur, char_type const *end) noexcept
{
	FAST_IO_IF_NOT_CONSTEVAL
	{
#if defined(FAST_IO_YYJSON_HAS_X86_SIMD)
#if defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
		if (static_cast<::std::size_t>(end - cur) >= 64u)
		{
			auto const v_quo{x86_ops::bcast64(QuoteCh)};
			auto const v_bs{x86_ops::bcast64(0x5Cu)};
			auto const v_20{x86_ops::bcast64(0x20u)};
			while (static_cast<::std::size_t>(end - cur) >= 64u)
			{
				auto const v{x86_ops::load64(cur)};
				::std::uint_least64_t const stop{
					x86_ops::cmpeq64_mask(v, v_quo) |
					x86_ops::cmpeq64_mask(v, v_bs) |
					x86_ops::cmplt_s8_64_mask(v, v_20)};
				if (stop != 0ULL) [[likely]]
				{
					return cur + x86_ops::ctz64(stop);
				}
				cur += 64u;
			}
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_AVX2)
		if (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const v_quo{x86_ops::bcast32(QuoteCh)};
			auto const v_bs{x86_ops::bcast32(0x5Cu)};
			auto const v_20{x86_ops::bcast32(0x20u)};
			while (static_cast<::std::size_t>(end - cur) >= 32u)
			{
				auto const v{x86_ops::load32(cur)};
				auto const eq{x86_ops::vor32(x86_ops::cmpeq32(v, v_quo), x86_ops::cmpeq32(v, v_bs))};
				unsigned const mask{x86_ops::movemask32(x86_ops::vor32(eq, x86_ops::cmplt_s8_32(v, v_20)))};
				if (mask != 0u) [[likely]]
				{
					return cur + x86_ops::ctz32(mask);
				}
				cur += 32u;
			}
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_SSE2)
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v_quo{x86_ops::bcast16(QuoteCh)};
			auto const v_bs{x86_ops::bcast16(0x5Cu)};
			auto const v_20{x86_ops::bcast16(0x20u)};
			while (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{x86_ops::load16(cur)};
				auto const eq{x86_ops::vor16(x86_ops::cmpeq16(v, v_quo), x86_ops::cmpeq16(v, v_bs))};
				unsigned const mask{x86_ops::movemask16(x86_ops::vor16(eq, x86_ops::cmplt_s8_16(v, v_20)))};
				if (mask != 0u) [[likely]]
				{
					return cur + x86_ops::ctz32(mask);
				}
				cur += 16u;
			}
		}
#endif
#elif defined(FAST_IO_YYJSON_HAS_SVE)
		::std::size_t const vl{static_cast<::std::size_t>(sve_ops::cntb())};
		auto const pg_full{sve_ops::ptrue()};
		while (static_cast<::std::size_t>(end - cur) >= vl)
		{
			auto const v{sve_ops::ld1(pg_full, reinterpret_cast<unsigned char const *>(cur))};
			auto const stop{sve_ops::orr_z(
				pg_full,
				sve_ops::orr_z(pg_full, sve_ops::cmpeq_n(pg_full, v, QuoteCh), sve_ops::cmpeq_n(pg_full, v, 0x5Cu)),
				sve_ops::cmplt_s8_n(pg_full, sve_ops::as_s8(v), 0x20))};
			if (sve_ops::any(pg_full, stop)) [[likely]]
			{
				return cur + sve_ops::first_true_index(pg_full, stop);
			}
			cur += vl;
		}
		if (cur != end)
		{
			::std::size_t const rem{static_cast<::std::size_t>(end - cur)};
			auto const pg_tail{sve_ops::whilelt(0u, rem)};
			auto const v{sve_ops::ld1(pg_tail, reinterpret_cast<unsigned char const *>(cur))};
			auto const stop{sve_ops::orr_z(
				pg_tail,
				sve_ops::orr_z(pg_tail, sve_ops::cmpeq_n(pg_tail, v, QuoteCh), sve_ops::cmpeq_n(pg_tail, v, 0x5Cu)),
				sve_ops::cmplt_s8_n(pg_tail, sve_ops::as_s8(v), 0x20))};
			return sve_ops::any(pg_tail, stop) ? (cur + sve_ops::first_true_index(pg_tail, stop)) : end;
		}
		return cur;
#elif defined(FAST_IO_YYJSON_HAS_NEON)
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v_quo{neon_ops::bcast16(QuoteCh)};
			auto const v_bs{neon_ops::bcast16(0x5Cu)};
			while (static_cast<::std::size_t>(end - cur) >= 32u)
			{
				auto const v0{neon_ops::load16(cur)};
				auto const v1{neon_ops::load16(cur + 16u)};
				auto const s0{neon_ops::vor16(
					neon_ops::vor16(neon_ops::cmpeq16(v0, v_quo), neon_ops::cmpeq16(v0, v_bs)),
					neon_ops::cmplt_s8_20_16(v0))};
				auto const s1{neon_ops::vor16(
					neon_ops::vor16(neon_ops::cmpeq16(v1, v_quo), neon_ops::cmpeq16(v1, v_bs)),
					neon_ops::cmplt_s8_20_16(v1))};
				if (neon_ops::nibble_mask64(neon_ops::vor16(s0, s1)) != 0ULL) [[likely]]
				{
					unsigned long long const b0{neon_ops::nibble_mask64(s0)};
					if (b0 != 0ULL)
					{
						return cur + neon_ops::ctz_nibble(b0);
					}
					return cur + 16u + neon_ops::ctz_nibble(neon_ops::nibble_mask64(s1));
				}
				cur += 32u;
			}
			if (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{neon_ops::load16(cur)};
				auto const eq{neon_ops::vor16(neon_ops::cmpeq16(v, v_quo), neon_ops::cmpeq16(v, v_bs))};
				unsigned long long const bits{neon_ops::nibble_mask64(neon_ops::vor16(eq, neon_ops::cmplt_s8_20_16(v)))};
				if (bits != 0ULL) [[likely]]
				{
					return cur + neon_ops::ctz_nibble(bits);
				}
				cur += 16u;
			}
		}
#elif defined(FAST_IO_YYJSON_HAS_LSX)
#if defined(FAST_IO_YYJSON_HAS_LASX)
		if (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const c_q{la_ops::bcast32(QuoteCh)};
			auto const c_bs{la_ops::bcast32(0x5Cu)};
			auto const c_sp{la_ops::bcast32(0x20u)};
			while (static_cast<::std::size_t>(end - cur) >= 32u)
			{
				auto const v{la_ops::load32(cur)};
				auto const eq{la_ops::vor32(la_ops::cmpeq32(v, c_q), la_ops::cmpeq32(v, c_bs))};
				unsigned const mask{la_ops::movemask32(la_ops::vor32(eq, la_ops::cmplt_s8_32(v, c_sp)))};
				if (mask != 0u) [[likely]]
				{
					return cur + static_cast<unsigned>(__builtin_ctz(mask));
				}
				cur += 32u;
			}
		}
#endif
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const c_q{la_ops::bcast16(QuoteCh)};
			auto const c_bs{la_ops::bcast16(0x5Cu)};
			auto const c_sp{la_ops::bcast16(0x20u)};
			while (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{la_ops::load16(cur)};
				auto const eq{la_ops::vor16(la_ops::cmpeq16(v, c_q), la_ops::cmpeq16(v, c_bs))};
				unsigned const mask{la_ops::movemask16(la_ops::vor16(eq, la_ops::cmplt_s8_16(v, c_sp)))};
				if (mask != 0u) [[likely]]
				{
					return cur + static_cast<unsigned>(__builtin_ctz(mask));
				}
				cur += 16u;
			}
		}
#else
		while (static_cast<::std::size_t>(end - cur) >= swar_ops::word_bytes)
		{
			auto const w{swar_ops::load_le(cur)};
			auto const stop{swar_ops::string_stop_mask(w, QuoteCh)};
			if (stop != 0u) [[likely]]
			{
				return cur + swar_ops::first_byte(stop);
			}
			cur += swar_ops::word_bytes;
		}
#endif
	}
	while (cur != end)
	{
		auto const c{static_cast<unsigned char>(*cur)};
		if (c < 0x20u || c >= 0x80u || c == QuoteCh || c == 0x5Cu)
		{
			break;
		}
		++cur;
	}
	return cur;
}

/// @brief Optimistically copies valid unescaped UTF-8 bytes from `[src, src + len)` to `dst`, stopping at the first
///        byte requiring JSON escaping (`'"'`, `'\\'`, `< 0x20`, plus `'/'` if `EscapeSlashes`, plus `>= 0x80` if `EscapeUnicode`).
///        Returns the number of prefix bytes already copied into `dst`!
template <bool EscapeSlashes, bool EscapeUnicode, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] inline constexpr ::std::size_t
copy_string_until_escape(char_type const *src, ::std::size_t len, char_type *dst) noexcept
{
	::std::size_t i{};
	FAST_IO_IF_NOT_CONSTEVAL
	{
#if defined(FAST_IO_YYJSON_HAS_X86_SIMD)
#if defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
		if (len >= 64u)
		{
			auto const v_quo{x86_ops::bcast64(0x22u)};
			auto const v_bs{x86_ops::bcast64(0x5Cu)};
			auto const v_20{x86_ops::bcast64(0x20u)};
			while (len - i >= 64u)
			{
				auto const v{x86_ops::load64(src + i)};
				::std::uint_least64_t stop{x86_ops::cmpeq64_mask(v, v_quo) | x86_ops::cmpeq64_mask(v, v_bs)};
				if constexpr (EscapeUnicode)
				{
					stop |= x86_ops::cmplt_s8_64_mask(v, v_20);
				}
				else
				{
					stop |= x86_ops::cmplt_u8_64_mask(v, v_20);
				}
				if constexpr (EscapeSlashes)
				{
					stop |= x86_ops::cmpeq64_mask(v, x86_ops::bcast64(0x2Fu));
				}
				x86_ops::store64(dst + i, v);
				if (stop != 0ULL)
				{
					return i + x86_ops::ctz64(stop);
				}
				i += 64u;
			}
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_AVX2)
		if (len - i >= 32u)
		{
			auto const v_quo{x86_ops::bcast32(0x22u)};
			auto const v_bs{x86_ops::bcast32(0x5Cu)};
			[[maybe_unused]] auto const v_20{x86_ops::bcast32(0x20u)};
			while (len - i >= 32u)
			{
				auto const v{x86_ops::load32(src + i)};
				auto stop{x86_ops::vor32(x86_ops::cmpeq32(v, v_quo), x86_ops::cmpeq32(v, v_bs))};
				if constexpr (EscapeUnicode)
				{
					stop = x86_ops::vor32(stop, x86_ops::cmplt_s8_32(v, v_20));
				}
				else
				{
					stop = x86_ops::vor32(stop, x86_ops::cmplt_u8_20_32(v));
				}
				if constexpr (EscapeSlashes)
				{
					stop = x86_ops::vor32(stop, x86_ops::cmpeq32(v, x86_ops::bcast32(0x2Fu)));
				}
				x86_ops::store32(dst + i, v);
				unsigned const mask{x86_ops::movemask32(stop)};
				if (mask != 0u)
				{
					return i + x86_ops::ctz32(mask);
				}
				i += 32u;
			}
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_SSE2)
		if (len - i >= 16u)
		{
			auto const v_quo{x86_ops::bcast16(0x22u)};
			auto const v_bs{x86_ops::bcast16(0x5Cu)};
			[[maybe_unused]] auto const v_20{x86_ops::bcast16(0x20u)};
			while (len - i >= 16u)
			{
				auto const v{x86_ops::load16(src + i)};
				auto stop{x86_ops::vor16(x86_ops::cmpeq16(v, v_quo), x86_ops::cmpeq16(v, v_bs))};
				if constexpr (EscapeUnicode)
				{
					stop = x86_ops::vor16(stop, x86_ops::cmplt_s8_16(v, v_20));
				}
				else
				{
					stop = x86_ops::vor16(stop, x86_ops::cmplt_u8_20_16(v));
				}
				if constexpr (EscapeSlashes)
				{
					stop = x86_ops::vor16(stop, x86_ops::cmpeq16(v, x86_ops::bcast16(0x2Fu)));
				}
				x86_ops::store16(dst + i, v);
				unsigned const mask{x86_ops::movemask16(stop)};
				if (mask != 0u)
				{
					return i + x86_ops::ctz32(mask);
				}
				i += 16u;
			}
		}
#endif
#elif defined(FAST_IO_YYJSON_HAS_SVE)
		::std::size_t const vl{static_cast<::std::size_t>(sve_ops::cntb())};
		auto const pg_full{sve_ops::ptrue()};
		while (len - i >= vl)
		{
			auto const v{sve_ops::ld1(pg_full, reinterpret_cast<unsigned char const *>(src + i))};
			auto stop{sve_ops::orr_z(pg_full, sve_ops::cmpeq_n(pg_full, v, 0x22u), sve_ops::cmpeq_n(pg_full, v, 0x5Cu))};
			if constexpr (EscapeUnicode)
			{
				stop = sve_ops::orr_z(pg_full, stop, sve_ops::cmplt_s8_n(pg_full, sve_ops::as_s8(v), 0x20));
			}
			else
			{
				stop = sve_ops::orr_z(pg_full, stop, sve_ops::cmplt_u8_n(pg_full, v, 0x20u));
			}
			if constexpr (EscapeSlashes)
			{
				stop = sve_ops::orr_z(pg_full, stop, sve_ops::cmpeq_n(pg_full, v, 0x2Fu));
			}
			sve_ops::st1(pg_full, reinterpret_cast<unsigned char *>(dst + i), v);
			if (sve_ops::any(pg_full, stop))
			{
				return i + sve_ops::first_true_index(pg_full, stop);
			}
			i += vl;
		}
		if (i != len)
		{
			::std::size_t const rem{len - i};
			auto const pg_tail{sve_ops::whilelt(0u, rem)};
			auto const v{sve_ops::ld1(pg_tail, reinterpret_cast<unsigned char const *>(src + i))};
			auto stop{sve_ops::orr_z(pg_tail, sve_ops::cmpeq_n(pg_tail, v, 0x22u), sve_ops::cmpeq_n(pg_tail, v, 0x5Cu))};
			if constexpr (EscapeUnicode)
			{
				stop = sve_ops::orr_z(pg_tail, stop, sve_ops::cmplt_s8_n(pg_tail, sve_ops::as_s8(v), 0x20));
			}
			else
			{
				stop = sve_ops::orr_z(pg_tail, stop, sve_ops::cmplt_u8_n(pg_tail, v, 0x20u));
			}
			if constexpr (EscapeSlashes)
			{
				stop = sve_ops::orr_z(pg_tail, stop, sve_ops::cmpeq_n(pg_tail, v, 0x2Fu));
			}
			if (sve_ops::any(pg_tail, stop))
			{
				unsigned const hit{sve_ops::first_true_index(pg_tail, stop)};
				sve_ops::st1(sve_ops::whilelt(0u, hit), reinterpret_cast<unsigned char *>(dst + i), v);
				return i + hit;
			}
			sve_ops::st1(pg_tail, reinterpret_cast<unsigned char *>(dst + i), v);
			return len;
		}
		return len;
#elif defined(FAST_IO_YYJSON_HAS_NEON)
		if (len - i >= 16u)
		{
			auto const v_quo{neon_ops::bcast16(0x22u)};
			auto const v_bs{neon_ops::bcast16(0x5Cu)};
			[[maybe_unused]] auto const v_20u{neon_ops::bcast16(0x20u)};
			while (len - i >= 32u)
			{
				auto const v0{neon_ops::load16(src + i)};
				auto const v1{neon_ops::load16(src + i + 16u)};
				auto s0{neon_ops::vor16(neon_ops::cmpeq16(v0, v_quo), neon_ops::cmpeq16(v0, v_bs))};
				auto s1{neon_ops::vor16(neon_ops::cmpeq16(v1, v_quo), neon_ops::cmpeq16(v1, v_bs))};
				if constexpr (EscapeUnicode)
				{
					s0 = neon_ops::vor16(s0, neon_ops::cmplt_s8_20_16(v0));
					s1 = neon_ops::vor16(s1, neon_ops::cmplt_s8_20_16(v1));
				}
				else
				{
					s0 = neon_ops::vor16(s0, neon_ops::cmplt_u8_16(v0, v_20u));
					s1 = neon_ops::vor16(s1, neon_ops::cmplt_u8_16(v1, v_20u));
				}
				if constexpr (EscapeSlashes)
				{
					auto const v_sl{neon_ops::bcast16(0x2Fu)};
					s0 = neon_ops::vor16(s0, neon_ops::cmpeq16(v0, v_sl));
					s1 = neon_ops::vor16(s1, neon_ops::cmpeq16(v1, v_sl));
				}
				neon_ops::store16(dst + i, v0);
				neon_ops::store16(dst + i + 16u, v1);
				if (neon_ops::nibble_mask64(neon_ops::vor16(s0, s1)) != 0ULL)
				{
					unsigned long long const b0{neon_ops::nibble_mask64(s0)};
					if (b0 != 0ULL)
					{
						return i + neon_ops::ctz_nibble(b0);
					}
					return i + 16u + neon_ops::ctz_nibble(neon_ops::nibble_mask64(s1));
				}
				i += 32u;
			}
			if (len - i >= 16u)
			{
				auto const v{neon_ops::load16(src + i)};
				auto stop{neon_ops::vor16(neon_ops::cmpeq16(v, v_quo), neon_ops::cmpeq16(v, v_bs))};
				if constexpr (EscapeUnicode)
				{
					stop = neon_ops::vor16(stop, neon_ops::cmplt_s8_20_16(v));
				}
				else
				{
					stop = neon_ops::vor16(stop, neon_ops::cmplt_u8_16(v, v_20u));
				}
				if constexpr (EscapeSlashes)
				{
					stop = neon_ops::vor16(stop, neon_ops::cmpeq16(v, neon_ops::bcast16(0x2Fu)));
				}
				neon_ops::store16(dst + i, v);
				unsigned long long const bits{neon_ops::nibble_mask64(stop)};
				if (bits != 0ULL)
				{
					return i + neon_ops::ctz_nibble(bits);
				}
				i += 16u;
			}
		}
#elif defined(FAST_IO_YYJSON_HAS_LSX)
#if defined(FAST_IO_YYJSON_HAS_LASX)
		if (len - i >= 32u)
		{
			auto const v_quo{la_ops::bcast32(0x22u)};
			auto const v_bs{la_ops::bcast32(0x5Cu)};
			auto const v_20{la_ops::bcast32(0x20u)};
			while (len - i >= 32u)
			{
				auto const v{la_ops::load32(src + i)};
				auto stop{la_ops::vor32(la_ops::cmpeq32(v, v_quo), la_ops::cmpeq32(v, v_bs))};
				if constexpr (EscapeUnicode)
				{
					stop = la_ops::vor32(stop, la_ops::cmplt_s8_32(v, v_20));
				}
				else
				{
					stop = la_ops::vor32(stop, la_ops::cmplt_u8_32(v, v_20));
				}
				if constexpr (EscapeSlashes)
				{
					stop = la_ops::vor32(stop, la_ops::cmpeq32(v, la_ops::bcast32(0x2Fu)));
				}
				la_ops::store32(dst + i, v);
				unsigned const mask{la_ops::movemask32(stop)};
				if (mask != 0u)
				{
					return i + static_cast<unsigned>(__builtin_ctz(mask));
				}
				i += 32u;
			}
		}
#endif
		if (len - i >= 16u)
		{
			auto const v_quo{la_ops::bcast16(0x22u)};
			auto const v_bs{la_ops::bcast16(0x5Cu)};
			auto const v_20{la_ops::bcast16(0x20u)};
			while (len - i >= 16u)
			{
				auto const v{la_ops::load16(src + i)};
				auto stop{la_ops::vor16(la_ops::cmpeq16(v, v_quo), la_ops::cmpeq16(v, v_bs))};
				if constexpr (EscapeUnicode)
				{
					stop = la_ops::vor16(stop, la_ops::cmplt_s8_16(v, v_20));
				}
				else
				{
					stop = la_ops::vor16(stop, la_ops::cmplt_u8_16(v, v_20));
				}
				if constexpr (EscapeSlashes)
				{
					stop = la_ops::vor16(stop, la_ops::cmpeq16(v, la_ops::bcast16(0x2Fu)));
				}
				la_ops::store16(dst + i, v);
				unsigned const mask{la_ops::movemask16(stop)};
				if (mask != 0u)
				{
					return i + static_cast<unsigned>(__builtin_ctz(mask));
				}
				i += 16u;
			}
		}
#else
		while (len - i >= swar_ops::word_bytes)
		{
			auto const w{swar_ops::load_le(src + i)};
			auto stop{static_cast<swar_ops::word_t>(swar_ops::has_eq(w, 0x22u) | swar_ops::has_eq(w, 0x5Cu))};
			if constexpr (EscapeUnicode)
			{
				stop |= swar_ops::has_lt20_or_hi(w);
			}
			else
			{
				stop |= swar_ops::has_lt20_only(w);
			}
			if constexpr (EscapeSlashes)
			{
				stop |= swar_ops::has_eq(w, 0x2Fu);
			}
			swar_ops::copy_word(dst + i, src + i);
			if (stop != 0u)
			{
				return i + swar_ops::first_byte(stop);
			}
			i += swar_ops::word_bytes;
		}
#endif
	}
	for (; i != len; ++i)
	{
		auto const c{static_cast<unsigned char>(src[i])};
		if (c < 0x20u || c == 0x22u || c == 0x5Cu ||
			(EscapeSlashes && c == 0x2Fu) ||
			(EscapeUnicode && c >= 0x80u))
		{
			return i;
		}
		dst[i] = src[i];
	}
	return len;
}

/// @brief Same as `copy_string_until_escape`, while simultaneously tracking in zero extra passes whether any
///        copied byte in `[src, src + returned_len)` had bit 7 set (`>= 0x80`).
template <bool EscapeSlashes, bool EscapeUnicode, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] inline constexpr ::std::size_t
copy_string_until_escape_track_utf8(
	char_type const *src,
	::std::size_t len,
	char_type *dst,
	bool &has_non_ascii_inout) noexcept
{
	if constexpr (EscapeUnicode)
	{
		return copy_string_until_escape<EscapeSlashes, true>(src, len, dst);
	}
	::std::size_t i{};
	FAST_IO_IF_NOT_CONSTEVAL
	{
#if defined(FAST_IO_YYJSON_HAS_NEON)
		if (len >= 16u)
		{
			auto const v_quo{neon_ops::bcast16(0x22u)};
			auto const v_bs{neon_ops::bcast16(0x5Cu)};
			auto const v_20u{neon_ops::bcast16(0x20u)};
			auto v_hi_acc{neon_ops::bcast16(0x00u)};
			while (len - i >= 32u)
			{
				auto const v0{neon_ops::load16(src + i)};
				auto const v1{neon_ops::load16(src + i + 16u)};
				auto s0{neon_ops::vor16(
					neon_ops::vor16(neon_ops::cmpeq16(v0, v_quo), neon_ops::cmpeq16(v0, v_bs)),
					neon_ops::cmplt_u8_16(v0, v_20u))};
				auto s1{neon_ops::vor16(
					neon_ops::vor16(neon_ops::cmpeq16(v1, v_quo), neon_ops::cmpeq16(v1, v_bs)),
					neon_ops::cmplt_u8_16(v1, v_20u))};
				if constexpr (EscapeSlashes)
				{
					auto const v_sl{neon_ops::bcast16(0x2Fu)};
					s0 = neon_ops::vor16(s0, neon_ops::cmpeq16(v0, v_sl));
					s1 = neon_ops::vor16(s1, neon_ops::cmpeq16(v1, v_sl));
				}
				neon_ops::store16(dst + i, v0);
				neon_ops::store16(dst + i + 16u, v1);
				if (neon_ops::nibble_mask64(neon_ops::vor16(s0, s1)) != 0ULL)
				{
					unsigned long long const b0{neon_ops::nibble_mask64(s0)};
					unsigned hit;
					if (b0 != 0ULL)
					{
						hit = neon_ops::ctz_nibble(b0);
					}
					else
					{
						v_hi_acc = neon_ops::vor16(v_hi_acc, v0);
						hit = 16u + neon_ops::ctz_nibble(neon_ops::nibble_mask64(s1));
					}
					if (!has_non_ascii_inout)
					{
						if (neon_ops::nibble_mask64(neon_ops::cmplt_s8_0_16(v_hi_acc)) != 0ULL)
						{
							has_non_ascii_inout = true;
						}
						else
						{
							unsigned const sub_b{(b0 != 0ULL) ? 0u : 16u};
							for (unsigned k{sub_b}; k != hit; ++k)
							{
								if (static_cast<unsigned char>(src[i + k]) >= 0x80u)
								{
									has_non_ascii_inout = true;
									break;
								}
							}
						}
					}
					return i + hit;
				}
				v_hi_acc = neon_ops::vor16(v_hi_acc, neon_ops::vor16(v0, v1));
				i += 32u;
			}
			if (len - i >= 16u)
			{
				auto const v{neon_ops::load16(src + i)};
				auto stop{neon_ops::vor16(
					neon_ops::vor16(neon_ops::cmpeq16(v, v_quo), neon_ops::cmpeq16(v, v_bs)),
					neon_ops::cmplt_u8_16(v, v_20u))};
				if constexpr (EscapeSlashes)
				{
					stop = neon_ops::vor16(stop, neon_ops::cmpeq16(v, neon_ops::bcast16(0x2Fu)));
				}
				neon_ops::store16(dst + i, v);
				unsigned long long const bits{neon_ops::nibble_mask64(stop)};
				if (bits != 0ULL)
				{
					unsigned const hit{neon_ops::ctz_nibble(bits)};
					if (!has_non_ascii_inout)
					{
						if (neon_ops::nibble_mask64(neon_ops::cmplt_s8_0_16(v_hi_acc)) != 0ULL)
						{
							has_non_ascii_inout = true;
						}
						else
						{
							for (unsigned k{}; k != hit; ++k)
							{
								if (static_cast<unsigned char>(src[i + k]) >= 0x80u)
								{
									has_non_ascii_inout = true;
									break;
								}
							}
						}
					}
					return i + hit;
				}
				v_hi_acc = neon_ops::vor16(v_hi_acc, v);
				i += 16u;
			}
			if (!has_non_ascii_inout && neon_ops::nibble_mask64(neon_ops::cmplt_s8_0_16(v_hi_acc)) != 0ULL)
			{
				has_non_ascii_inout = true;
			}
		}
#else
		::std::size_t const n{copy_string_until_escape<EscapeSlashes, false>(src, len, dst)};
		if (!has_non_ascii_inout)
		{
			::std::size_t k{};
			while (n - k >= swar_ops::word_bytes)
			{
				if ((swar_ops::load_le(src + k) & swar_ops::hi_bits) != 0u)
				{
					has_non_ascii_inout = true;
					break;
				}
				k += swar_ops::word_bytes;
			}
			if (!has_non_ascii_inout)
			{
				for (; k != n; ++k)
				{
					if (static_cast<unsigned char>(src[k]) >= 0x80u)
					{
						has_non_ascii_inout = true;
						break;
					}
				}
			}
		}
		return n;
#endif
	}
	for (; i != len; ++i)
	{
		auto const c{static_cast<unsigned char>(src[i])};
		if (c < 0x20u || c == 0x22u || c == 0x5Cu || (EscapeSlashes && c == 0x2Fu))
		{
			return i;
		}
		if (c >= 0x80u)
		{
			has_non_ascii_inout = true;
		}
		dst[i] = src[i];
	}
	return len;
}

/// @brief Fast 4-byte GPR RFC-3629 multi-byte UTF-8 sequence consumer (`*p >= 0x80` on entry).
///        Validates and optionally copies consecutive 2/3/4-byte UTF-8 codepoints until `*p < 0x80` or `p == end`.
///        Returns `false` with `p` pointing at the first invalid/truncated byte on RFC 3629 violation.
template <bool CopyToDst, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool
consume_valid_utf8_fast(char_type const *&p, char_type const *const end, [[maybe_unused]] char_type *&d) noexcept
{
	FAST_IO_IF_NOT_CONSTEVAL
	{
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
		if (static_cast<::std::size_t>(end - p) >= 4u)
		{
			char_type const *const end4{end - 4};
			char_type const *const end8_in{(static_cast<::std::size_t>(end - p) >= 8u) ? (end - 8) : nullptr};
			while (p <= end4)
			{
				char_type const *const p_before{p};
				if constexpr (sizeof(::std::size_t) >= 8u)
				{
					if (end8_in != nullptr)
					{
						while (p <= end8_in)
						{
							::std::uint_least64_t u64{};
							__builtin_memcpy(__builtin_addressof(u64), p, 8u);
							::std::uint_least64_t t0{};
							::std::uint_least64_t t1{};
							if ((u64 & 0x0000C0C0F0C0C0F0ULL) == 0x00008080E08080E0ULL &&
								(t0 = (u64 & 0x0000200FULL)) != 0ULL && t0 != 0x0000200DULL &&
								(t1 = ((u64 >> 24u) & 0x0000200FULL)) != 0ULL && t1 != 0x0000200DULL)
							{
								if constexpr (CopyToDst)
								{
									__builtin_memcpy(d, __builtin_addressof(u64), 4u);
									__builtin_memcpy(d + 4, reinterpret_cast<char const *>(__builtin_addressof(u64)) + 4, 2u);
									d += 6;
								}
								p += 6;
								continue;
							}
							break;
						}
						if (p > end4)
						{
							break;
						}
					}
				}
				::std::uint_least32_t uni{};
				__builtin_memcpy(__builtin_addressof(uni), p, 4u);
				::std::uint_least32_t tmp{};
				bool hit_tail{false};
				while ((uni & 0x00C0C0F0u) == 0x008080E0u &&
					   (tmp = (uni & 0x0000200Fu)) != 0u &&
					   tmp != 0x0000200Du)
				{
					if constexpr (CopyToDst)
					{
						__builtin_memcpy(d, __builtin_addressof(uni), 2u);
						d[2] = static_cast<char_type>(static_cast<unsigned char>(uni >> 16u));
						d += 3;
					}
					p += 3;
					if (p > end4)
					{
						hit_tail = true;
						break;
					}
					__builtin_memcpy(__builtin_addressof(uni), p, 4u);
				}
				if (hit_tail)
				{
					break;
				}
				if ((uni & 0x00000080u) == 0u)
				{
					return true;
				}
				while ((uni & 0x0000C0E0u) == 0x000080C0u && (uni & 0x0000001Eu) != 0u)
				{
					if constexpr (CopyToDst)
					{
						__builtin_memcpy(d, __builtin_addressof(uni), 2u);
						d += 2;
					}
					p += 2;
					if (p > end4)
					{
						hit_tail = true;
						break;
					}
					__builtin_memcpy(__builtin_addressof(uni), p, 4u);
				}
				if (hit_tail)
				{
					break;
				}
				if ((uni & 0x00000080u) == 0u)
				{
					return true;
				}
				while ((uni & 0xC0C0C0F8u) == 0x808080F0u &&
					   (tmp = (uni & 0x00003007u)) != 0u &&
					   ((tmp & 0x00000004u) == 0u || (tmp & 0x00003003u) == 0u))
				{
					if constexpr (CopyToDst)
					{
						__builtin_memcpy(d, __builtin_addressof(uni), 4u);
						d += 4;
					}
					p += 4;
					if (p > end4)
					{
						hit_tail = true;
						break;
					}
					__builtin_memcpy(__builtin_addressof(uni), p, 4u);
				}
				if (hit_tail)
				{
					break;
				}
				if ((uni & 0x00000080u) == 0u)
				{
					return true;
				}
				if (p == p_before)
				{
					return false;
				}
			}
		}
#endif
	}
	while (p != end)
	{
		auto const b0{static_cast<unsigned char>(*p)};
		if (b0 < 0x80u)
		{
			return true;
		}
		if (b0 >= 0xC2u && b0 <= 0xDFu)
		{
			if (end - p < 2 || (static_cast<unsigned char>(p[1]) & 0xC0u) != 0x80u) [[unlikely]]
			{
				return false;
			}
			if constexpr (CopyToDst)
			{
				d[0] = p[0];
				d[1] = p[1];
				d += 2;
			}
			p += 2;
		}
		else if (b0 >= 0xE0u && b0 <= 0xEFu)
		{
			if (end - p < 3) [[unlikely]]
			{
				return false;
			}
			auto const b1{static_cast<unsigned char>(p[1])};
			auto const b2{static_cast<unsigned char>(p[2])};
			if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u ||
				(b0 == 0xE0u && b1 < 0xA0u) || (b0 == 0xEDu && b1 >= 0xA0u)) [[unlikely]]
			{
				return false;
			}
			if constexpr (CopyToDst)
			{
				d[0] = p[0];
				d[1] = p[1];
				d[2] = p[2];
				d += 3;
			}
			p += 3;
		}
		else if (b0 >= 0xF0u && b0 <= 0xF4u)
		{
			if (end - p < 4) [[unlikely]]
			{
				return false;
			}
			auto const b1{static_cast<unsigned char>(p[1])};
			auto const b2{static_cast<unsigned char>(p[2])};
			auto const b3{static_cast<unsigned char>(p[3])};
			if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u ||
				(b0 == 0xF0u && b1 < 0x90u) || (b0 == 0xF4u && b1 >= 0x90u)) [[unlikely]]
			{
				return false;
			}
			if constexpr (CopyToDst)
			{
				d[0] = p[0];
				d[1] = p[1];
				d[2] = p[2];
				d[3] = p[3];
				d += 4;
			}
			p += 4;
		}
		else
		{
			return false;
		}
	}
	return true;
}

/// @brief Validates a non-ASCII UTF-8 byte sequence `[first, last)` according to RFC 3629, fast-skipping 64B/16B
///        pure-ASCII prefixes before using `unicode_simd.h` 64-byte SIMD lookup tables or exact 4B sequence checks.
template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] inline constexpr bool validate_utf8_exact(char_type const *first, char_type const *last) noexcept
{
	auto const *p{first};
	FAST_IO_IF_NOT_CONSTEVAL
	{
#if defined(FAST_IO_YYJSON_HAS_NEON)
		while (static_cast<::std::size_t>(last - p) >= 64u)
		{
			auto const v0{neon_ops::load16(p)};
			auto const v1{neon_ops::load16(p + 16u)};
			auto const v2{neon_ops::load16(p + 32u)};
			auto const v3{neon_ops::load16(p + 48u)};
			auto const vall{neon_ops::vor16(neon_ops::vor16(v0, v1), neon_ops::vor16(v2, v3))};
			if (neon_ops::nibble_mask64(neon_ops::cmplt_s8_0_16(vall)) != 0ULL)
			{
				break;
			}
			p += 64u;
		}
		while (static_cast<::std::size_t>(last - p) >= 16u)
		{
			auto const v0{neon_ops::load16(p)};
			if (neon_ops::nibble_mask64(neon_ops::cmplt_s8_0_16(v0)) != 0ULL)
			{
				break;
			}
			p += 16u;
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_UNICODE_SIMD)
		if (static_cast<::std::size_t>(last - p) >= 36u)
		{
			auto const *up{reinterpret_cast<unsigned char const *>(p)};
			auto const *ulast{reinterpret_cast<unsigned char const *>(last)};
			::std::size_t dummy_units{};
			if (!::fast_io::details::codecvt::utf8_validate_and_count_simd_prefix<1u>(up, ulast, dummy_units)) [[unlikely]]
			{
				return false;
			}
			p = first + (up - reinterpret_cast<unsigned char const *>(first));
		}
#endif
	}
	while (p != last)
	{
		auto const b0{static_cast<unsigned char>(*p)};
		if (b0 < 0x80u)
		{
			++p;
			continue;
		}
		if (b0 >= 0xC2u && b0 <= 0xDFu)
		{
			if (last - p < 2) [[unlikely]]
			{
				return false;
			}
			auto const b1{static_cast<unsigned char>(p[1])};
			if ((b1 & 0xC0u) != 0x80u) [[unlikely]]
			{
				return false;
			}
			p += 2;
		}
		else if (b0 >= 0xE0u && b0 <= 0xEFu)
		{
			if (last - p < 3) [[unlikely]]
			{
				return false;
			}
			auto const b1{static_cast<unsigned char>(p[1])};
			auto const b2{static_cast<unsigned char>(p[2])};
			if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) [[unlikely]]
			{
				return false;
			}
			if ((b0 == 0xE0u && b1 < 0xA0u) || (b0 == 0xEDu && b1 >= 0xA0u)) [[unlikely]]
			{
				return false;
			}
			p += 3;
		}
		else if (b0 >= 0xF0u && b0 <= 0xF4u)
		{
			if (last - p < 4) [[unlikely]]
			{
				return false;
			}
			auto const b1{static_cast<unsigned char>(p[1])};
			auto const b2{static_cast<unsigned char>(p[2])};
			auto const b3{static_cast<unsigned char>(p[3])};
			if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) [[unlikely]]
			{
				return false;
			}
			if ((b0 == 0xF0u && b1 < 0x90u) || (b0 == 0xF4u && b1 >= 0x90u)) [[unlikely]]
			{
				return false;
			}
			p += 4;
		}
		else
		{
			return false;
		}
	}
	return true;
}

enum class rfc8259_str_status : unsigned char
{
	ok_noesc = 0,
	ok_raw_utf8 = 1,
	hit_escape = 2,
	err_eof = 3,
	err_invalid = 4
};

#if defined(FAST_IO_YYJSON_HAS_NEON)
template <::std::integral char_type>
struct neon_str_fin_res
{
	char_type const *next_or_resume{};
	::std::size_t len_or_fail{~::std::size_t{}};
};

template <bool CopyToDst, bool Insitu, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
[[nodiscard]] inline neon_str_fin_res<char_type>
try_finish_string_rfc8259_neon_utf8(
	char_type const *const str_begin,
	char_type const *p,
	char_type const *const end,
	[[maybe_unused]] char_type *const dst_base,
	bool const check_utf8) noexcept
{
	[[maybe_unused]] char_type *d{
		CopyToDst ? (dst_base + static_cast<::std::size_t>(p - str_begin)) : dst_base};

	auto const v_quo{neon_ops::bcast16(0x22u)};
	auto const v_bs{neon_ops::bcast16(0x5Cu)};
	for (;;)
	{
		if (p != end && static_cast<unsigned char>(*p) >= 0x80u)
		{
			if (!check_utf8 || !consume_valid_utf8_fast<CopyToDst>(p, end, d))
			{
				return {p, ~::std::size_t{}};
			}
			if (p != end && static_cast<unsigned char>(*p) == 0x22u)
			{
				::std::size_t const len{static_cast<::std::size_t>(p - str_begin)};
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					*d = char_type{};
				}
				return {p + 1u, len};
			}
		}
		// 2 × 8B branchless GPR SWAR before entering NEON (handles post-UTF-8 spaces/punctuation & medium strings
		// with `0` variable-length branch mispredictions and `0` NEON `fmov` stalls!):
		if constexpr (sizeof(::std::size_t) >= 8u)
		{
			constexpr ::std::uint_least64_t c_ones{0x0101010101010101ULL};
			constexpr ::std::uint_least64_t c_hi{0x8080808080808080ULL};
			constexpr ::std::uint_least64_t c_quo{0x2222222222222222ULL};
			constexpr ::std::uint_least64_t c_bs{0x5C5C5C5C5C5C5C5CULL};
			constexpr ::std::uint_least64_t c_20{0x2020202020202020ULL};
			for (unsigned step{}; step != 2u && static_cast<::std::size_t>(end - p) >= 8u; ++step)
			{
				::std::uint_least64_t raw{};
				__builtin_memcpy(__builtin_addressof(raw), p, 8u);
				if constexpr (CopyToDst)
				{
					__builtin_memcpy(d, __builtin_addressof(raw), 8u);
				}
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
				::std::uint_least64_t const w{__builtin_bswap64(raw)};
#else
				::std::uint_least64_t const w{raw};
#endif
				::std::uint_least64_t const xq{w ^ c_quo};
				::std::uint_least64_t const qm{(xq - c_ones) & (~xq) & c_hi};
				::std::uint_least64_t const xb{w ^ c_bs};
				::std::uint_least64_t const bm{(((xb - c_ones) & (~xb)) | (w - c_20) | w) & c_hi};
				if (qm != 0ULL && ((qm - 1ULL) & bm) == 0ULL)
				{
					unsigned const idx{static_cast<unsigned>(__builtin_ctzll(qm)) >> 3u};
					::std::size_t const len{static_cast<::std::size_t>(p - str_begin) + idx};
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					return {p + idx + 1u, len};
				}
				if (bm != 0ULL)
				{
					unsigned const idx{static_cast<unsigned>(__builtin_ctzll(bm)) >> 3u};
					p += idx;
					if constexpr (CopyToDst)
					{
						d += idx;
					}
					if (check_utf8 && static_cast<unsigned char>(*p) >= 0x80u)
					{
						goto continue_utf8_outer;
					}
					return {p, ~::std::size_t{}};
				}
				p += 8u;
				if constexpr (CopyToDst)
				{
					d += 8u;
				}
			}
		}
		while (static_cast<::std::size_t>(end - p) >= 32u)
		{
			auto const va{neon_ops::load16(p)};
			auto const vb{neon_ops::load16(p + 16u)};
			if constexpr (CopyToDst)
			{
				neon_ops::store16(d, va);
				neon_ops::store16(d + 16u, vb);
			}
			auto const sa{neon_ops::vor16(
				neon_ops::vor16(neon_ops::cmpeq16(va, v_quo), neon_ops::cmpeq16(va, v_bs)),
				neon_ops::cmplt_s8_20_16(va))};
			auto const sb{neon_ops::vor16(
				neon_ops::vor16(neon_ops::cmpeq16(vb, v_quo), neon_ops::cmpeq16(vb, v_bs)),
				neon_ops::cmplt_s8_20_16(vb))};
			if (neon_ops::nibble_mask64(neon_ops::vor16(sa, sb)) != 0ULL)
			{
				unsigned long long const ba{neon_ops::nibble_mask64(sa)};
				unsigned idx{};
				if (ba != 0ULL)
				{
					idx = neon_ops::ctz_nibble(ba);
				}
				else
				{
					idx = 16u + neon_ops::ctz_nibble(neon_ops::nibble_mask64(sb));
				}
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x22u)
				{
					::std::size_t const len{static_cast<::std::size_t>(p - str_begin) + idx};
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					return {p + idx + 1u, len};
				}
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				if (check_utf8 && ch >= 0x80u)
				{
					goto continue_utf8_outer;
				}
				return {p, ~::std::size_t{}};
			}
			p += 32u;
			if constexpr (CopyToDst)
			{
				d += 32u;
			}
		}
		if (static_cast<::std::size_t>(end - p) >= 16u)
		{
			auto const vn{neon_ops::load16(p)};
			if constexpr (CopyToDst)
			{
				neon_ops::store16(d, vn);
			}
			unsigned long long const bitsn{neon_ops::nibble_mask64(
				neon_ops::vor16(neon_ops::vor16(neon_ops::cmpeq16(vn, v_quo), neon_ops::cmpeq16(vn, v_bs)), neon_ops::cmplt_s8_20_16(vn)))};
			if (bitsn != 0ULL)
			{
				unsigned const idx{neon_ops::ctz_nibble(bitsn)};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x22u)
				{
					::std::size_t const len{static_cast<::std::size_t>(p - str_begin) + idx};
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					return {p + idx + 1u, len};
				}
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				if (check_utf8 && ch >= 0x80u)
				{
					goto continue_utf8_outer;
				}
				return {p, ~::std::size_t{}};
			}
			p += 16u;
			if constexpr (CopyToDst)
			{
				d += 16u;
			}
		}
		while (p != end)
		{
			auto const ch{static_cast<unsigned char>(*p)};
			if (ch == 0x22u)
			{
				::std::size_t const len{static_cast<::std::size_t>(p - str_begin)};
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					*d = char_type{};
				}
				return {p + 1u, len};
			}
			if (ch == 0x5Cu || ch < 0x20u)
			{
				return {p, ~::std::size_t{}};
			}
			if (ch >= 0x80u)
			{
				if (check_utf8)
				{
					goto continue_utf8_outer;
				}
				return {p, ~::std::size_t{}};
			}
			if constexpr (CopyToDst)
			{
				*d++ = *p;
			}
			++p;
		}
		return {p, ~::std::size_t{}};
	continue_utf8_outer:;
	}
}
#endif

/// @brief Tier-1 inline zero-bounds-branch `<= 64B` + inline `> 64B` pure-ASCII string fast path (`end - str_begin >= 64` guaranteed!).
///        Keeps bulky UTF-8 `Lookup4` vector tables and escape continuations 100% out of the hot parser loop while finishing
///        pure-ASCII strings of ANY length inline with 0 cold calls across AVX-512BW, AVX2, SSE2, SVE/SVE2/SME2, NEON, LASX, and LSX!
template <bool CopyToDst, bool Insitu, bool AllowInlineUtf8 = false, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool
try_scan_string_rfc8259_short64(
	char_type const *const str_begin,
	[[maybe_unused]] char_type const *const end,
	[[maybe_unused]] char_type *const dst_base,
	char_type const *&next_or_resume_out,
	[[maybe_unused]] ::std::size_t &len_out,
	[[maybe_unused]] bool const check_utf8 = false) noexcept
{
#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
	auto const v_quo{x86_ops::bcast64(0x22u)};
	auto const v_bs{x86_ops::bcast64(0x5Cu)};
	auto const v_20{x86_ops::bcast64(0x20u)};
	auto const v{x86_ops::load64(str_begin)};
	if constexpr (CopyToDst)
	{
		x86_ops::store64(dst_base, v);
	}
	::std::uint_least64_t const q_mask{x86_ops::cmpeq64_mask(v, v_quo)};
	::std::uint_least64_t const bad_mask{x86_ops::cmpeq64_mask(v, v_bs) | x86_ops::cmplt_s8_64_mask(v, v_20)};
	if (q_mask != 0ULL && ((q_mask - 1ULL) & bad_mask) == 0ULL) [[likely]]
	{
		unsigned const q_idx{x86_ops::ctz64(q_mask)};
		len_out = q_idx;
		if constexpr (Insitu)
		{
			*const_cast<char_type *>(str_begin + q_idx) = char_type{};
		}
		else if constexpr (CopyToDst)
		{
			dst_base[q_idx] = char_type{};
		}
		next_or_resume_out = str_begin + q_idx + 1u;
		return true;
	}
	if (bad_mask != 0ULL)
	{
		next_or_resume_out = str_begin;
		return false;
	}
	char_type const *p{str_begin + 64u};
	[[maybe_unused]] char_type *d{CopyToDst ? (dst_base + 64u) : dst_base};
	while (static_cast<::std::size_t>(end - p) >= 64u)
	{
		auto const vn{x86_ops::load64(p)};
		if constexpr (CopyToDst)
		{
			x86_ops::store64(d, vn);
		}
		::std::uint_least64_t const qn{x86_ops::cmpeq64_mask(vn, v_quo)};
		::std::uint_least64_t const bn{x86_ops::cmpeq64_mask(vn, v_bs) | x86_ops::cmplt_s8_64_mask(vn, v_20)};
		if (qn != 0ULL && ((qn - 1ULL) & bn) == 0ULL) [[likely]]
		{
			unsigned const q_idx{x86_ops::ctz64(qn)};
			len_out = static_cast<::std::size_t>(p - str_begin) + q_idx;
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(p + q_idx) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				d[q_idx] = char_type{};
			}
			next_or_resume_out = p + q_idx + 1u;
			return true;
		}
		if (bn != 0ULL)
		{
			next_or_resume_out = p;
			return false;
		}
		p += 64u;
		if constexpr (CopyToDst)
		{
			d += 64u;
		}
	}
	next_or_resume_out = p;
	return false;
#elif defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_AVX2)
	auto const v_quo{x86_ops::bcast32(0x22u)};
	auto const v_bs{x86_ops::bcast32(0x5Cu)};
	auto const v_20{x86_ops::bcast32(0x20u)};
	auto const v0{x86_ops::load32(str_begin)};
	if constexpr (CopyToDst)
	{
		x86_ops::store32(dst_base, v0);
	}
	unsigned const q0{x86_ops::movemask32(x86_ops::cmpeq32(v0, v_quo))};
	unsigned const bad0{x86_ops::movemask32(x86_ops::vor32(x86_ops::cmpeq32(v0, v_bs), x86_ops::cmplt_s8_32(v0, v_20)))};
	if (q0 != 0u && ((q0 - 1u) & bad0) == 0u) [[likely]]
	{
		unsigned const q_idx{x86_ops::ctz32(q0)};
		len_out = q_idx;
		if constexpr (Insitu)
		{
			*const_cast<char_type *>(str_begin + q_idx) = char_type{};
		}
		else if constexpr (CopyToDst)
		{
			dst_base[q_idx] = char_type{};
		}
		next_or_resume_out = str_begin + q_idx + 1u;
		return true;
	}
	if (bad0 != 0u)
	{
		next_or_resume_out = str_begin;
		return false;
	}
	auto const v1{x86_ops::load32(str_begin + 32u)};
	if constexpr (CopyToDst)
	{
		x86_ops::store32(dst_base + 32u, v1);
	}
	unsigned const m1{x86_ops::movemask32(
		x86_ops::vor32(x86_ops::cmpeq32(v1, v_quo), x86_ops::vor32(x86_ops::cmpeq32(v1, v_bs), x86_ops::cmplt_s8_32(v1, v_20))))};
	if (m1 != 0u) [[likely]]
	{
		unsigned const q_idx{32u + x86_ops::ctz32(m1)};
		if (static_cast<unsigned char>(str_begin[q_idx]) == 0x22u) [[likely]]
		{
			len_out = q_idx;
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(str_begin + q_idx) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				dst_base[q_idx] = char_type{};
			}
			next_or_resume_out = str_begin + q_idx + 1u;
			return true;
		}
		next_or_resume_out = str_begin + 32u;
		return false;
	}
	char_type const *p{str_begin + 64u};
	[[maybe_unused]] char_type *d{CopyToDst ? (dst_base + 64u) : dst_base};
	while (static_cast<::std::size_t>(end - p) >= 32u)
	{
		auto const vn{x86_ops::load32(p)};
		if constexpr (CopyToDst)
		{
			x86_ops::store32(d, vn);
		}
		unsigned const mn{x86_ops::movemask32(
			x86_ops::vor32(x86_ops::cmpeq32(vn, v_quo), x86_ops::vor32(x86_ops::cmpeq32(vn, v_bs), x86_ops::cmplt_s8_32(vn, v_20))))};
		if (mn != 0u) [[likely]]
		{
			unsigned const q_idx{x86_ops::ctz32(mn)};
			if (static_cast<unsigned char>(p[q_idx]) == 0x22u) [[likely]]
			{
				len_out = static_cast<::std::size_t>(p - str_begin) + q_idx;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p + q_idx) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					d[q_idx] = char_type{};
				}
				next_or_resume_out = p + q_idx + 1u;
				return true;
			}
			next_or_resume_out = p;
			return false;
		}
		p += 32u;
		if constexpr (CopyToDst)
		{
			d += 32u;
		}
	}
	next_or_resume_out = p;
	return false;
#elif defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_SSE2)
	auto const v_quo{x86_ops::bcast16(0x22u)};
	auto const v_bs{x86_ops::bcast16(0x5Cu)};
	auto const v_20{x86_ops::bcast16(0x20u)};
	auto const v0{x86_ops::load16(str_begin)};
	if constexpr (CopyToDst)
	{
		x86_ops::store16(dst_base, v0);
	}
	unsigned const m0{x86_ops::movemask16(
		x86_ops::vor16(x86_ops::cmpeq16(v0, v_quo), x86_ops::vor16(x86_ops::cmpeq16(v0, v_bs), x86_ops::cmplt_s8_16(v0, v_20))))};
	if (m0 != 0u) [[likely]]
	{
		unsigned const q_idx{x86_ops::ctz32(m0)};
		if (static_cast<unsigned char>(str_begin[q_idx]) == 0x22u) [[likely]]
		{
			len_out = q_idx;
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(str_begin + q_idx) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				dst_base[q_idx] = char_type{};
			}
			next_or_resume_out = str_begin + q_idx + 1u;
			return true;
		}
		next_or_resume_out = str_begin;
		return false;
	}
	auto const v1{x86_ops::load16(str_begin + 16u)};
	if constexpr (CopyToDst)
	{
		x86_ops::store16(dst_base + 16u, v1);
	}
	unsigned const m1{x86_ops::movemask16(
		x86_ops::vor16(x86_ops::cmpeq16(v1, v_quo), x86_ops::vor16(x86_ops::cmpeq16(v1, v_bs), x86_ops::cmplt_s8_16(v1, v_20))))};
	if (m1 != 0u) [[likely]]
	{
		unsigned const q_idx{16u + x86_ops::ctz32(m1)};
		if (static_cast<unsigned char>(str_begin[q_idx]) == 0x22u) [[likely]]
		{
			len_out = q_idx;
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(str_begin + q_idx) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				dst_base[q_idx] = char_type{};
			}
			next_or_resume_out = str_begin + q_idx + 1u;
			return true;
		}
		next_or_resume_out = str_begin + 16u;
		return false;
	}
	char_type const *p{str_begin + 32u};
	[[maybe_unused]] char_type *d{CopyToDst ? (dst_base + 32u) : dst_base};
	while (static_cast<::std::size_t>(end - p) >= 16u)
	{
		auto const vn{x86_ops::load16(p)};
		if constexpr (CopyToDst)
		{
			x86_ops::store16(d, vn);
		}
		unsigned const mn{x86_ops::movemask16(
			x86_ops::vor16(x86_ops::cmpeq16(vn, v_quo), x86_ops::vor16(x86_ops::cmpeq16(vn, v_bs), x86_ops::cmplt_s8_16(vn, v_20))))};
		if (mn != 0u) [[likely]]
		{
			unsigned const q_idx{x86_ops::ctz32(mn)};
			if (static_cast<unsigned char>(p[q_idx]) == 0x22u) [[likely]]
			{
				len_out = static_cast<::std::size_t>(p - str_begin) + q_idx;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p + q_idx) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					d[q_idx] = char_type{};
				}
				next_or_resume_out = p + q_idx + 1u;
				return true;
			}
			next_or_resume_out = p;
			return false;
		}
		p += 16u;
		if constexpr (CopyToDst)
		{
			d += 16u;
		}
	}
	next_or_resume_out = p;
	return false;
#elif defined(FAST_IO_YYJSON_HAS_SVE)
	::std::size_t const vl{static_cast<::std::size_t>(sve_ops::cntb())};
	auto const pg_full{sve_ops::ptrue()};
	char_type const *p{str_begin};
	[[maybe_unused]] char_type *d{dst_base};
	while (static_cast<::std::size_t>(end - p) >= vl)
	{
		auto const v{sve_ops::ld1(pg_full, reinterpret_cast<unsigned char const *>(p))};
		if constexpr (CopyToDst)
		{
			sve_ops::st1(pg_full, reinterpret_cast<unsigned char *>(d), v);
		}
		auto const stop{sve_ops::orr_z(
			pg_full,
			sve_ops::orr_z(pg_full, sve_ops::cmpeq_n(pg_full, v, 0x22u), sve_ops::cmpeq_n(pg_full, v, 0x5Cu)),
			sve_ops::cmplt_s8_n(pg_full, sve_ops::as_s8(v), 0x20))};
		if (sve_ops::any(pg_full, stop)) [[likely]]
		{
			unsigned const idx{sve_ops::first_true_index(pg_full, stop)};
			if (static_cast<unsigned char>(p[idx]) == 0x22u) [[likely]]
			{
				len_out = static_cast<::std::size_t>(p - str_begin) + idx;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p + idx) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					d[idx] = char_type{};
				}
				next_or_resume_out = p + idx + 1u;
				return true;
			}
			next_or_resume_out = p;
			return false;
		}
		p += vl;
		if constexpr (CopyToDst)
		{
			d += vl;
		}
	}
	if (p != end)
	{
		::std::size_t const rem{static_cast<::std::size_t>(end - p)};
		auto const pg_tail{sve_ops::whilelt(0u, rem)};
		auto const v{sve_ops::ld1(pg_tail, reinterpret_cast<unsigned char const *>(p))};
		if constexpr (CopyToDst)
		{
			sve_ops::st1(pg_tail, reinterpret_cast<unsigned char *>(d), v);
		}
		auto const stop{sve_ops::orr_z(
			pg_tail,
			sve_ops::orr_z(pg_tail, sve_ops::cmpeq_n(pg_tail, v, 0x22u), sve_ops::cmpeq_n(pg_tail, v, 0x5Cu)),
			sve_ops::cmplt_s8_n(pg_tail, sve_ops::as_s8(v), 0x20))};
		if (sve_ops::any(pg_tail, stop)) [[likely]]
		{
			unsigned const idx{sve_ops::first_true_index(pg_tail, stop)};
			if (static_cast<unsigned char>(p[idx]) == 0x22u) [[likely]]
			{
				len_out = static_cast<::std::size_t>(p - str_begin) + idx;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p + idx) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					d[idx] = char_type{};
				}
				next_or_resume_out = p + idx + 1u;
				return true;
			}
		}
	}
	next_or_resume_out = p;
	return false;
#elif defined(FAST_IO_YYJSON_HAS_NEON)
	if constexpr (CopyToDst)
	{
		neon_ops::store16(dst_base, neon_ops::load16(str_begin));
	}
	char_type const *p_hit{};
	unsigned char ch_hit{};
#define FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(idx)                                \
	{                                                                          \
		auto const ch{static_cast<unsigned char>(str_begin[(idx)])};           \
		if (!swar_ops::ascii_plain_str_lut[ch])                                \
		{                                                                      \
			if (ch == 0x22u)                                                   \
			{                                                                  \
				len_out = (idx);                                               \
				if constexpr (Insitu)                                          \
				{                                                              \
					*const_cast<char_type *>(str_begin + (idx)) = char_type{}; \
				}                                                              \
				else if constexpr (CopyToDst)                                  \
				{                                                              \
					dst_base[(idx)] = char_type{};                             \
				}                                                              \
				next_or_resume_out = str_begin + ((idx) + 1u);                 \
				return true;                                                   \
			}                                                                  \
			p_hit = str_begin + (idx);                                         \
			ch_hit = ch;                                                       \
			goto neon_short_non_quote;                                         \
		}                                                                      \
	}
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(0u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(1u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(2u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(3u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(4u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(5u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(6u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(7u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(8u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(9u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(10u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(11u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(12u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(13u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(14u)
	FAST_IO_YYJSON_NEON_SHORT_LUT_STEP(15u)
#undef FAST_IO_YYJSON_NEON_SHORT_LUT_STEP
	if constexpr (sizeof(::std::size_t) >= 8u)
	{
		// Tier-1b (`16..31B` timestamps, snowflake IDs & medium keys): 2 × 8B branchless GPR SWAR inline (`0` calls, `0` `fmov`s!):
		constexpr ::std::uint_least64_t c_ones{0x0101010101010101ULL};
		constexpr ::std::uint_least64_t c_hi{0x8080808080808080ULL};
		constexpr ::std::uint_least64_t c_quo{0x2222222222222222ULL};
		constexpr ::std::uint_least64_t c_bs{0x5C5C5C5C5C5C5C5CULL};
		constexpr ::std::uint_least64_t c_20{0x2020202020202020ULL};
#if defined(__clang__)
#pragma clang loop unroll(full)
#endif
		for (unsigned blk{}; blk != 2u; ++blk)
		{
			::std::size_t const off{16u + (static_cast<::std::size_t>(blk) << 3u)};
			::std::uint_least64_t raw{};
			__builtin_memcpy(__builtin_addressof(raw), str_begin + off, 8u);
			if constexpr (CopyToDst)
			{
				__builtin_memcpy(dst_base + off, __builtin_addressof(raw), 8u);
			}
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
			::std::uint_least64_t const w{__builtin_bswap64(raw)};
#else
			::std::uint_least64_t const w{raw};
#endif
			::std::uint_least64_t const xq{w ^ c_quo};
			::std::uint_least64_t const qm{(xq - c_ones) & (~xq) & c_hi};
			::std::uint_least64_t const xb{w ^ c_bs};
			::std::uint_least64_t const bm{(((xb - c_ones) & (~xb)) | (w - c_20) | w) & c_hi};
			if (qm != 0ULL && ((qm - 1ULL) & bm) == 0ULL)
			{
				::std::size_t const idx{off + (static_cast<unsigned>(__builtin_ctzll(qm)) >> 3u)};
				len_out = idx;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(str_begin + idx) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					dst_base[idx] = char_type{};
				}
				next_or_resume_out = str_begin + idx + 1u;
				return true;
			}
			if (bm != 0ULL)
			{
				p_hit = str_begin + off + (static_cast<unsigned>(__builtin_ctzll(bm)) >> 3u);
				ch_hit = static_cast<unsigned char>(*p_hit);
				goto neon_short_non_quote;
			}
		}
		auto const fin{try_finish_string_rfc8259_neon_utf8<CopyToDst, Insitu>(
			str_begin, str_begin + 32u, end, dst_base, check_utf8)};
		next_or_resume_out = fin.next_or_resume;
		if (fin.len_or_fail != ~::std::size_t{})
		{
			len_out = fin.len_or_fail;
			return true;
		}
		return false;
	}
	{
		auto const fin{try_finish_string_rfc8259_neon_utf8<CopyToDst, Insitu>(
			str_begin, str_begin + 16u, end, dst_base, check_utf8)};
		next_or_resume_out = fin.next_or_resume;
		if (fin.len_or_fail != ~::std::size_t{})
		{
			len_out = fin.len_or_fail;
			return true;
		}
		return false;
	}
neon_short_non_quote:
	if constexpr (AllowInlineUtf8)
	{
		if (check_utf8 && ch_hit >= 0x80u)
		{
			auto const fin{try_finish_string_rfc8259_neon_utf8<CopyToDst, Insitu>(
				str_begin, p_hit, end, dst_base, true)};
			next_or_resume_out = fin.next_or_resume;
			if (fin.len_or_fail != ~::std::size_t{})
			{
				len_out = fin.len_or_fail;
				return true;
			}
			return false;
		}
	}
	next_or_resume_out = p_hit;
	return false;
#elif defined(FAST_IO_YYJSON_HAS_LASX)
	auto const c_q{la_ops::bcast32(0x22u)};
	auto const c_bs{la_ops::bcast32(0x5Cu)};
	auto const c_sp{la_ops::bcast32(0x20u)};
	auto const v0{la_ops::load32(str_begin)};
	if constexpr (CopyToDst)
	{
		la_ops::store32(dst_base, v0);
	}
	unsigned const mask0{la_ops::movemask32(
		la_ops::vor32(la_ops::vor32(la_ops::cmpeq32(v0, c_q), la_ops::cmpeq32(v0, c_bs)), la_ops::cmplt_s8_32(v0, c_sp)))};
	if (mask0 != 0u) [[likely]]
	{
		unsigned const idx{static_cast<unsigned>(__builtin_ctz(mask0))};
		if (static_cast<unsigned char>(str_begin[idx]) == 0x22u) [[likely]]
		{
			len_out = idx;
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(str_begin + idx) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				dst_base[idx] = char_type{};
			}
			next_or_resume_out = str_begin + idx + 1u;
			return true;
		}
		next_or_resume_out = str_begin;
		return false;
	}
	auto const v1{la_ops::load32(str_begin + 32u)};
	if constexpr (CopyToDst)
	{
		la_ops::store32(dst_base + 32u, v1);
	}
	unsigned const mask1{la_ops::movemask32(
		la_ops::vor32(la_ops::vor32(la_ops::cmpeq32(v1, c_q), la_ops::cmpeq32(v1, c_bs)), la_ops::cmplt_s8_32(v1, c_sp)))};
	if (mask1 != 0u) [[likely]]
	{
		unsigned const idx{32u + static_cast<unsigned>(__builtin_ctz(mask1))};
		if (static_cast<unsigned char>(str_begin[idx]) == 0x22u) [[likely]]
		{
			len_out = idx;
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(str_begin + idx) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				dst_base[idx] = char_type{};
			}
			next_or_resume_out = str_begin + idx + 1u;
			return true;
		}
		next_or_resume_out = str_begin + 32u;
		return false;
	}
	char_type const *p{str_begin + 64u};
	[[maybe_unused]] char_type *d{CopyToDst ? (dst_base + 64u) : dst_base};
	while (static_cast<::std::size_t>(end - p) >= 32u)
	{
		auto const vn{la_ops::load32(p)};
		if constexpr (CopyToDst)
		{
			la_ops::store32(d, vn);
		}
		unsigned const maskn{la_ops::movemask32(
			la_ops::vor32(la_ops::vor32(la_ops::cmpeq32(vn, c_q), la_ops::cmpeq32(vn, c_bs)), la_ops::cmplt_s8_32(vn, c_sp)))};
		if (maskn != 0u) [[likely]]
		{
			unsigned const idx{static_cast<unsigned>(__builtin_ctz(maskn))};
			if (static_cast<unsigned char>(p[idx]) == 0x22u) [[likely]]
			{
				len_out = static_cast<::std::size_t>(p - str_begin) + idx;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p + idx) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					d[idx] = char_type{};
				}
				next_or_resume_out = p + idx + 1u;
				return true;
			}
			next_or_resume_out = p;
			return false;
		}
		p += 32u;
		if constexpr (CopyToDst)
		{
			d += 32u;
		}
	}
	next_or_resume_out = p;
	return false;
#elif defined(FAST_IO_YYJSON_HAS_LSX)
	auto const c_q{la_ops::bcast16(0x22u)};
	auto const c_bs{la_ops::bcast16(0x5Cu)};
	auto const c_sp{la_ops::bcast16(0x20u)};
	auto const v0{la_ops::load16(str_begin)};
	if constexpr (CopyToDst)
	{
		la_ops::store16(dst_base, v0);
	}
	unsigned const mask0{la_ops::movemask16(
		la_ops::vor16(la_ops::vor16(la_ops::cmpeq16(v0, c_q), la_ops::cmpeq16(v0, c_bs)), la_ops::cmplt_s8_16(v0, c_sp)))};
	if (mask0 != 0u) [[likely]]
	{
		unsigned const idx{static_cast<unsigned>(__builtin_ctz(mask0))};
		if (static_cast<unsigned char>(str_begin[idx]) == 0x22u) [[likely]]
		{
			len_out = idx;
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(str_begin + idx) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				dst_base[idx] = char_type{};
			}
			next_or_resume_out = str_begin + idx + 1u;
			return true;
		}
		next_or_resume_out = str_begin;
		return false;
	}
	auto const v1{la_ops::load16(str_begin + 16u)};
	if constexpr (CopyToDst)
	{
		la_ops::store16(dst_base + 16u, v1);
	}
	unsigned const mask1{la_ops::movemask16(
		la_ops::vor16(la_ops::vor16(la_ops::cmpeq16(v1, c_q), la_ops::cmpeq16(v1, c_bs)), la_ops::cmplt_s8_16(v1, c_sp)))};
	if (mask1 != 0u) [[likely]]
	{
		unsigned const idx{16u + static_cast<unsigned>(__builtin_ctz(mask1))};
		if (static_cast<unsigned char>(str_begin[idx]) == 0x22u) [[likely]]
		{
			len_out = idx;
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(str_begin + idx) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				dst_base[idx] = char_type{};
			}
			next_or_resume_out = str_begin + idx + 1u;
			return true;
		}
		next_or_resume_out = str_begin + 16u;
		return false;
	}
	char_type const *p{str_begin + 32u};
	[[maybe_unused]] char_type *d{CopyToDst ? (dst_base + 32u) : dst_base};
	while (static_cast<::std::size_t>(end - p) >= 16u)
	{
		auto const vn{la_ops::load16(p)};
		if constexpr (CopyToDst)
		{
			la_ops::store16(d, vn);
		}
		unsigned const maskn{la_ops::movemask16(
			la_ops::vor16(la_ops::vor16(la_ops::cmpeq16(vn, c_q), la_ops::cmpeq16(vn, c_bs)), la_ops::cmplt_s8_16(vn, c_sp)))};
		if (maskn != 0u) [[likely]]
		{
			unsigned const idx{static_cast<unsigned>(__builtin_ctz(maskn))};
			if (static_cast<unsigned char>(p[idx]) == 0x22u) [[likely]]
			{
				len_out = static_cast<::std::size_t>(p - str_begin) + idx;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p + idx) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					d[idx] = char_type{};
				}
				next_or_resume_out = p + idx + 1u;
				return true;
			}
			next_or_resume_out = p;
			return false;
		}
		p += 16u;
		if constexpr (CopyToDst)
		{
			d += 16u;
		}
	}
	next_or_resume_out = p;
	return false;
#else
	if constexpr (sizeof(::std::size_t) < 8u)
	{
		// 32-bit `i686-pure` 2-GPR 8x-unrolled L1-resident LUT scanner (`0` stack spills even on 6-GPR IA-32!):
		char_type const *p{str_begin};
		[[maybe_unused]] char_type *d{dst_base};
		while (static_cast<::std::size_t>(end - p) >= 8u)
		{
			if constexpr (CopyToDst)
			{
				swar_ops::copy_word(d, p);
				swar_ops::copy_word(d + 4u, p + 4u);
			}
			::std::size_t hit{};
			if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[0])])
			{
				hit = 0u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[1])])
			{
				hit = 1u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[2])])
			{
				hit = 2u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[3])])
			{
				hit = 3u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[4])])
			{
				hit = 4u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[5])])
			{
				hit = 5u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[6])])
			{
				hit = 6u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[7])])
			{
				hit = 7u;
			}
			else
			{
				p += 8u;
				if constexpr (CopyToDst)
				{
					d += 8u;
				}
				continue;
			}
			if (static_cast<unsigned char>(p[hit]) == 0x22u) [[likely]]
			{
				len_out = static_cast<::std::size_t>(p - str_begin) + hit;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p + hit) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					d[hit] = char_type{};
				}
				next_or_resume_out = p + hit + 1u;
				return true;
			}
			next_or_resume_out = p + hit;
			return false;
		}
		next_or_resume_out = p;
		return false;
	}
	else
	{
		// 64-bit word-at-a-time SWAR inline fast path (`8B`/`32B` unrolled on 64-bit `RV64GC` / non-SIMD)!
		constexpr ::std::size_t wb{swar_ops::word_bytes};
		for (::std::size_t off{}; off != 2u * wb; off += wb)
		{
			auto const w{swar_ops::load_le(str_begin + off)};
			if constexpr (CopyToDst)
			{
				swar_ops::copy_word(dst_base + off, str_begin + off);
			}
			auto const m{swar_ops::string_stop_mask(w)};
			if (m != 0u) [[likely]]
			{
				::std::size_t const idx{off + swar_ops::first_byte(m)};
				if (static_cast<unsigned char>(str_begin[idx]) == 0x22u) [[likely]]
				{
					len_out = idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(str_begin + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						dst_base[idx] = char_type{};
					}
					next_or_resume_out = str_begin + idx + 1u;
					return true;
				}
				next_or_resume_out = str_begin + off;
				return false;
			}
		}
		char_type const *p{str_begin + 2u * wb};
		[[maybe_unused]] char_type *d{CopyToDst ? (dst_base + 2u * wb) : dst_base};
		while (static_cast<::std::size_t>(end - p) >= 4u * wb)
		{
			auto const w0{swar_ops::load_le(p)};
			auto const w1{swar_ops::load_le(p + wb)};
			auto const w2{swar_ops::load_le(p + 2u * wb)};
			auto const w3{swar_ops::load_le(p + 3u * wb)};
			if constexpr (CopyToDst)
			{
				swar_ops::copy_word(d, p);
				swar_ops::copy_word(d + wb, p + wb);
				swar_ops::copy_word(d + 2u * wb, p + 2u * wb);
				swar_ops::copy_word(d + 3u * wb, p + 3u * wb);
			}
			auto const m0{swar_ops::string_stop_mask(w0)};
			auto const m1{swar_ops::string_stop_mask(w1)};
			auto const m2{swar_ops::string_stop_mask(w2)};
			auto const m3{swar_ops::string_stop_mask(w3)};
			if ((m0 | m1 | m2 | m3) != 0u) [[likely]]
			{
				::std::size_t sub_off{};
				swar_ops::word_t hit_m{m0};
				if (hit_m == 0u)
				{
					sub_off = wb;
					hit_m = m1;
					if (hit_m == 0u)
					{
						sub_off = 2u * wb;
						hit_m = m2;
						if (hit_m == 0u)
						{
							sub_off = 3u * wb;
							hit_m = m3;
						}
					}
				}
				::std::size_t const b_idx{sub_off + swar_ops::first_byte(hit_m)};
				if (static_cast<unsigned char>(p[b_idx]) == 0x22u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + b_idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + b_idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[b_idx] = char_type{};
					}
					next_or_resume_out = p + b_idx + 1u;
					return true;
				}
				next_or_resume_out = p + sub_off;
				return false;
			}
			p += 4u * wb;
			if constexpr (CopyToDst)
			{
				d += 4u * wb;
			}
		}
		while (static_cast<::std::size_t>(end - p) >= wb)
		{
			if constexpr (CopyToDst)
			{
				swar_ops::copy_word(d, p);
			}
			auto const mn{swar_ops::string_stop_mask(swar_ops::load_le(p))};
			if (mn != 0u) [[likely]]
			{
				unsigned const b_idx{swar_ops::first_byte(mn)};
				if (static_cast<unsigned char>(p[b_idx]) == 0x22u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + b_idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + b_idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[b_idx] = char_type{};
					}
					next_or_resume_out = p + b_idx + 1u;
					return true;
				}
				next_or_resume_out = p;
				return false;
			}
			p += wb;
			if constexpr (CopyToDst)
			{
				d += wb;
			}
		}
		next_or_resume_out = p;
		return false;
	}
#endif
}

/// @brief Fused multi-ISA RFC 8259 double-quoted string scanner, optional single-pass SIMD copier (`CopyToDst`),
///        and inline AVX2 `Lookup4` UTF-8 validator. Never reads past `end` (100% ASan-safe on unpadded `string_view`s);
///        when `CopyToDst` is true, caller guarantees `dst_base` has `>= (end - str_begin) + 64` writable bytes.
template <bool CopyToDst, bool Insitu, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline rfc8259_str_status
scan_string_rfc8259_fast(
	char_type const *const str_begin,
	char_type const *const end,
	[[maybe_unused]] char_type *const dst_base,
	bool const check_utf8,
	char_type const *&stop_or_next_out,
	::std::size_t &len_out,
	char_type const *const p_resume = nullptr) noexcept
{
	char_type const *p{p_resume == nullptr ? str_begin : p_resume};
	[[maybe_unused]] char_type *d{
		CopyToDst ? (dst_base + static_cast<::std::size_t>(p - str_begin)) : dst_base};
	bool seen_non_ascii{false};
	char_type const *utf_tail_check{nullptr};

#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
	if (static_cast<::std::size_t>(end - p) >= 64u)
	{
		auto const v_quo{x86_ops::bcast64(0x22u)};
		auto const v_bs{x86_ops::bcast64(0x5Cu)};
		auto const v_20{x86_ops::bcast64(0x20u)};
		while (static_cast<::std::size_t>(end - p) >= 64u)
		{
			auto const v{x86_ops::load64(p)};
			if constexpr (CopyToDst)
			{
				x86_ops::store64(d, v);
			}
			::std::uint_least64_t const q_mask{x86_ops::cmpeq64_mask(v, v_quo)};
			::std::uint_least64_t const bad_mask{
				x86_ops::cmpeq64_mask(v, v_bs) | x86_ops::cmplt_s8_64_mask(v, v_20)};
			if (q_mask != 0ULL) [[likely]]
			{
				unsigned const q_idx{x86_ops::ctz64(q_mask)};
				if (((q_mask - 1ULL) & bad_mask) == 0ULL) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + q_idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + q_idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[q_idx] = char_type{};
					}
					stop_or_next_out = p + q_idx + 1;
					return rfc8259_str_status::ok_noesc;
				}
			}
			if (bad_mask != 0ULL)
			{
				unsigned const idx{x86_ops::ctz64(bad_mask)};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
				// `ch >= 0x80u`: fall through to 32B AVX2 Lookup4 UTF-8 engine at `(p, d)`!
				break;
			}
			p += 64u;
			if constexpr (CopyToDst)
			{
				d += 64u;
			}
		}
	}
#endif

#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_AVX2)
	if (static_cast<::std::size_t>(end - p) >= 32u)
	{
		auto const v_quo{x86_ops::bcast32(0x22u)};
		auto const v_bs{x86_ops::bcast32(0x5Cu)};
		auto const v_20{x86_ops::bcast32(0x20u)};
		while (static_cast<::std::size_t>(end - p) >= 32u)
		{
			auto const v{x86_ops::load32(p)};
			if constexpr (CopyToDst)
			{
				x86_ops::store32(d, v);
			}
			auto const eq_quo{x86_ops::cmpeq32(v, v_quo)};
			unsigned const q_mask{x86_ops::movemask32(eq_quo)};
			auto const eq_bs{x86_ops::cmpeq32(v, v_bs)};
			auto const ctl_or_hi{x86_ops::cmplt_s8_32(v, v_20)};
			unsigned const bad_mask{x86_ops::movemask32(x86_ops::vor32(eq_bs, ctl_or_hi))};
			if (q_mask != 0u) [[likely]]
			{
				unsigned const q_idx{x86_ops::ctz32(q_mask)};
				if (((q_mask - 1u) & bad_mask) == 0u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + q_idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + q_idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[q_idx] = char_type{};
					}
					stop_or_next_out = p + q_idx + 1;
					return rfc8259_str_status::ok_noesc;
				}
			}
			if (bad_mask != 0u)
			{
				unsigned const idx{x86_ops::ctz32(bad_mask)};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
#if defined(FAST_IO_YYJSON_HAS_UTF_WIDE_LOOKUP)
				if (check_utf8) [[likely]]
				{
					using ::fast_io::details::codecvt::utf_b32;
					utf_b32 prev{};
					auto err_acc{x86_ops::zero32()};
					auto const v_zero{x86_ops::zero32()};
					auto cur_v{v};
					auto cur_eq{x86_ops::vor32(eq_quo, eq_bs)};
					for (;;)
					{
						auto const ctl_u{x86_ops::cmplt_u8_20_32(cur_v)};
						unsigned const stop_m{x86_ops::movemask32(x86_ops::vor32(cur_eq, ctl_u))};
						utf_b32 const cur_err{::fast_io::details::codecvt::utf_lookup_errors(
							prev, __builtin_bit_cast(utf_b32, cur_v))};
						if (stop_m != 0u) [[likely]]
						{
							unsigned const q_idx{x86_ops::ctz32(stop_m)};
							auto const sch{static_cast<unsigned char>(p[q_idx])};
							if (sch < 0x20u) [[unlikely]]
							{
								stop_or_next_out = p + q_idx;
								return rfc8259_str_status::err_invalid;
							}
							unsigned const cur_err_bits{
								x86_ops::movemask32(x86_ops::cmpeq32(__builtin_bit_cast(x86_ops::vec32, cur_err), v_zero)) ^
								0xFFFFFFFFu};
							unsigned const prefix_mask{q_idx == 31u ? 0xFFFFFFFFu : ((1u << (q_idx + 1u)) - 1u)};
							if (!x86_ops::testz32(err_acc) || (cur_err_bits & prefix_mask) != 0u) [[unlikely]]
							{
								stop_or_next_out = p;
								return rfc8259_str_status::err_invalid;
							}
							if (sch == 0x22u) [[likely]]
							{
								len_out = static_cast<::std::size_t>(p - str_begin) + q_idx;
								if constexpr (Insitu)
								{
									*const_cast<char_type *>(p + q_idx) = char_type{};
								}
								else if constexpr (CopyToDst)
								{
									d[q_idx] = char_type{};
								}
								stop_or_next_out = p + q_idx + 1;
								return rfc8259_str_status::ok_noesc;
							}
							stop_or_next_out = p + q_idx;
							return rfc8259_str_status::hit_escape;
						}
						err_acc = x86_ops::vor32(err_acc, __builtin_bit_cast(x86_ops::vec32, cur_err));
						prev = __builtin_bit_cast(utf_b32, cur_v);
						p += 32u;
						if constexpr (CopyToDst)
						{
							d += 32u;
						}
						if (static_cast<::std::size_t>(end - p) < 32u)
						{
							break;
						}
						cur_v = x86_ops::load32(p);
						if constexpr (CopyToDst)
						{
							x86_ops::store32(d, cur_v);
						}
						cur_eq = x86_ops::vor32(x86_ops::cmpeq32(cur_v, v_quo), x86_ops::cmpeq32(cur_v, v_bs));
					}
					if (!x86_ops::testz32(err_acc)) [[unlikely]]
					{
						stop_or_next_out = p - 32u;
						return rfc8259_str_status::err_invalid;
					}
					seen_non_ascii = true;
					utf_tail_check = p;
					unsigned back{};
					while (back < 3u && utf_tail_check != str_begin &&
						   (static_cast<unsigned char>(utf_tail_check[-1]) & 0xC0u) == 0x80u)
					{
						--utf_tail_check;
						++back;
					}
					if (utf_tail_check != str_begin && static_cast<unsigned char>(utf_tail_check[-1]) >= 0x80u)
					{
						--utf_tail_check;
					}
					goto tail_utf8_or_scalar;
				}
#endif
				seen_non_ascii = true;
				utf_tail_check = p + idx;
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				goto tail_utf8_or_scalar;
			}
			p += 32u;
			if constexpr (CopyToDst)
			{
				d += 32u;
			}
		}
	}
#endif

#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_SSE2)
	if (static_cast<::std::size_t>(end - p) >= 16u)
	{
		auto const v_quo{x86_ops::bcast16(0x22u)};
		auto const v_bs{x86_ops::bcast16(0x5Cu)};
		auto const v_20{x86_ops::bcast16(0x20u)};
		while (static_cast<::std::size_t>(end - p) >= 16u)
		{
			auto const v{x86_ops::load16(p)};
			if constexpr (CopyToDst)
			{
				x86_ops::store16(d, v);
			}
			unsigned const q_mask{x86_ops::movemask16(x86_ops::cmpeq16(v, v_quo))};
			unsigned const bad_mask{x86_ops::movemask16(
				x86_ops::vor16(x86_ops::cmpeq16(v, v_bs), x86_ops::cmplt_s8_16(v, v_20)))};
			if (q_mask != 0u) [[likely]]
			{
				unsigned const q_idx{x86_ops::ctz32(q_mask)};
				if (((q_mask - 1u) & bad_mask) == 0u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + q_idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + q_idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[q_idx] = char_type{};
					}
					stop_or_next_out = p + q_idx + 1;
					return rfc8259_str_status::ok_noesc;
				}
			}
			if (bad_mask != 0u)
			{
				unsigned const idx{x86_ops::ctz32(bad_mask)};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
				seen_non_ascii = true;
				utf_tail_check = p + idx;
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				goto tail_utf8_or_scalar;
			}
			p += 16u;
			if constexpr (CopyToDst)
			{
				d += 16u;
			}
		}
	}
#elif defined(FAST_IO_YYJSON_HAS_SVE)
	{
		::std::size_t const vl{static_cast<::std::size_t>(sve_ops::cntb())};
		auto const pg_full{sve_ops::ptrue()};
		while (static_cast<::std::size_t>(end - p) >= vl)
		{
			auto const v{sve_ops::ld1(pg_full, reinterpret_cast<unsigned char const *>(p))};
			if constexpr (CopyToDst)
			{
				sve_ops::st1(pg_full, reinterpret_cast<unsigned char *>(d), v);
			}
			auto const stop{sve_ops::orr_z(
				pg_full,
				sve_ops::orr_z(pg_full, sve_ops::cmpeq_n(pg_full, v, 0x22u), sve_ops::cmpeq_n(pg_full, v, 0x5Cu)),
				sve_ops::cmplt_s8_n(pg_full, sve_ops::as_s8(v), 0x20))};
			if (sve_ops::any(pg_full, stop)) [[likely]]
			{
				unsigned const idx{sve_ops::first_true_index(pg_full, stop)};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x22u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					stop_or_next_out = p + idx + 1;
					return rfc8259_str_status::ok_noesc;
				}
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
				seen_non_ascii = true;
				utf_tail_check = p + idx;
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				goto tail_utf8_or_scalar;
			}
			p += vl;
			if constexpr (CopyToDst)
			{
				d += vl;
			}
		}
	}
#elif defined(FAST_IO_YYJSON_HAS_NEON)
	bool seen_invalid_utf8{false};
	for (;;)
	{
		if (p != end) [[likely]]
		{
			auto const lead{static_cast<unsigned char>(*p)};
			if (lead == 0x5Cu)
			{
				stop_or_next_out = p;
				return rfc8259_str_status::hit_escape;
			}
			if (lead == 0x22u)
			{
				len_out = static_cast<::std::size_t>(p - str_begin);
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					*d = char_type{};
				}
				stop_or_next_out = p + 1;
				return seen_invalid_utf8 ? rfc8259_str_status::ok_raw_utf8 : rfc8259_str_status::ok_noesc;
			}
			if (lead < 0x20u) [[unlikely]]
			{
				stop_or_next_out = p;
				return rfc8259_str_status::err_invalid;
			}
			if (lead >= 0x80u)
			{
				if (!consume_valid_utf8_fast<CopyToDst>(p, end, d)) [[unlikely]]
				{
					if (check_utf8)
					{
						stop_or_next_out = p;
						return rfc8259_str_status::err_invalid;
					}
					seen_invalid_utf8 = true;
					if constexpr (CopyToDst)
					{
						*d++ = *p;
					}
					++p;
				}
				continue;
			}
		}
		if (static_cast<::std::size_t>(end - p) < 16u)
		{
			break;
		}
		auto const v_quo{neon_ops::bcast16(0x22u)};
		auto const v_bs{neon_ops::bcast16(0x5Cu)};
		while (static_cast<::std::size_t>(end - p) >= 32u)
		{
			auto const v0{neon_ops::load16(p)};
			auto const v1{neon_ops::load16(p + 16u)};
			if constexpr (CopyToDst)
			{
				neon_ops::store16(d, v0);
				neon_ops::store16(d + 16u, v1);
			}
			auto const s0{neon_ops::vor16(
				neon_ops::vor16(neon_ops::cmpeq16(v0, v_quo), neon_ops::cmpeq16(v0, v_bs)),
				neon_ops::cmplt_s8_20_16(v0))};
			auto const s1{neon_ops::vor16(
				neon_ops::vor16(neon_ops::cmpeq16(v1, v_quo), neon_ops::cmpeq16(v1, v_bs)),
				neon_ops::cmplt_s8_20_16(v1))};
			if (neon_ops::nibble_mask64(neon_ops::vor16(s0, s1)) != 0ULL) [[likely]]
			{
				unsigned long long const b0{neon_ops::nibble_mask64(s0)};
				unsigned const idx{(b0 != 0ULL) ? neon_ops::ctz_nibble(b0) : (16u + neon_ops::ctz_nibble(neon_ops::nibble_mask64(s1)))};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x22u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					stop_or_next_out = p + idx + 1;
					return seen_invalid_utf8 ? rfc8259_str_status::ok_raw_utf8 : rfc8259_str_status::ok_noesc;
				}
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				goto neon_continue_utf8;
			}
			p += 32u;
			if constexpr (CopyToDst)
			{
				d += 32u;
			}
		}
		while (static_cast<::std::size_t>(end - p) >= 16u)
		{
			auto const v{neon_ops::load16(p)};
			if constexpr (CopyToDst)
			{
				neon_ops::store16(d, v);
			}
			auto const eq{neon_ops::vor16(neon_ops::cmpeq16(v, v_quo), neon_ops::cmpeq16(v, v_bs))};
			unsigned long long const bits{neon_ops::nibble_mask64(neon_ops::vor16(eq, neon_ops::cmplt_s8_20_16(v)))};
			if (bits != 0ULL) [[likely]]
			{
				unsigned const idx{neon_ops::ctz_nibble(bits)};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x22u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					stop_or_next_out = p + idx + 1;
					return seen_invalid_utf8 ? rfc8259_str_status::ok_raw_utf8 : rfc8259_str_status::ok_noesc;
				}
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				goto neon_continue_utf8;
			}
			p += 16u;
			if constexpr (CopyToDst)
			{
				d += 16u;
			}
		}
		break;
	neon_continue_utf8:;
	}
	if (seen_invalid_utf8)
	{
		seen_non_ascii = true;
	}
#elif defined(FAST_IO_YYJSON_HAS_LSX)
#if defined(FAST_IO_YYJSON_HAS_LASX)
	if (static_cast<::std::size_t>(end - p) >= 32u)
	{
		auto const c_q{la_ops::bcast32(0x22u)};
		auto const c_bs{la_ops::bcast32(0x5Cu)};
		auto const c_sp{la_ops::bcast32(0x20u)};
		while (static_cast<::std::size_t>(end - p) >= 32u)
		{
			auto const v{la_ops::load32(p)};
			if constexpr (CopyToDst)
			{
				la_ops::store32(d, v);
			}
			auto const eq{la_ops::vor32(la_ops::cmpeq32(v, c_q), la_ops::cmpeq32(v, c_bs))};
			unsigned const mask{la_ops::movemask32(la_ops::vor32(eq, la_ops::cmplt_s8_32(v, c_sp)))};
			if (mask != 0u) [[likely]]
			{
				unsigned const idx{static_cast<unsigned>(__builtin_ctz(mask))};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x22u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					stop_or_next_out = p + idx + 1;
					return rfc8259_str_status::ok_noesc;
				}
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
				seen_non_ascii = true;
				utf_tail_check = p + idx;
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				goto tail_utf8_or_scalar;
			}
			p += 32u;
			if constexpr (CopyToDst)
			{
				d += 32u;
			}
		}
	}
#endif
	if (static_cast<::std::size_t>(end - p) >= 16u)
	{
		auto const c_q{la_ops::bcast16(0x22u)};
		auto const c_bs{la_ops::bcast16(0x5Cu)};
		auto const c_sp{la_ops::bcast16(0x20u)};
		while (static_cast<::std::size_t>(end - p) >= 16u)
		{
			auto const v{la_ops::load16(p)};
			if constexpr (CopyToDst)
			{
				la_ops::store16(d, v);
			}
			auto const eq{la_ops::vor16(la_ops::cmpeq16(v, c_q), la_ops::cmpeq16(v, c_bs))};
			unsigned const mask{la_ops::movemask16(la_ops::vor16(eq, la_ops::cmplt_s8_16(v, c_sp)))};
			if (mask != 0u) [[likely]]
			{
				unsigned const idx{static_cast<unsigned>(__builtin_ctz(mask))};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x22u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					stop_or_next_out = p + idx + 1;
					return rfc8259_str_status::ok_noesc;
				}
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
				seen_non_ascii = true;
				utf_tail_check = p + idx;
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				goto tail_utf8_or_scalar;
			}
			p += 16u;
			if constexpr (CopyToDst)
			{
				d += 16u;
			}
		}
	}
#else
	if constexpr (sizeof(::std::size_t) < 8u)
	{
		while (static_cast<::std::size_t>(end - p) >= 8u)
		{
			if constexpr (CopyToDst)
			{
				swar_ops::copy_word(d, p);
				swar_ops::copy_word(d + 4u, p + 4u);
			}
			::std::size_t hit{};
			if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[0])])
			{
				hit = 0u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[1])])
			{
				hit = 1u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[2])])
			{
				hit = 2u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[3])])
			{
				hit = 3u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[4])])
			{
				hit = 4u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[5])])
			{
				hit = 5u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[6])])
			{
				hit = 6u;
			}
			else if (!swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(p[7])])
			{
				hit = 7u;
			}
			else
			{
				p += 8u;
				if constexpr (CopyToDst)
				{
					d += 8u;
				}
				continue;
			}
			auto const ch{static_cast<unsigned char>(p[hit])};
			if (ch == 0x22u) [[likely]]
			{
				len_out = static_cast<::std::size_t>(p - str_begin) + hit;
				if constexpr (Insitu)
				{
					*const_cast<char_type *>(p + hit) = char_type{};
				}
				else if constexpr (CopyToDst)
				{
					d[hit] = char_type{};
				}
				stop_or_next_out = p + hit + 1;
				return rfc8259_str_status::ok_noesc;
			}
			if (ch == 0x5Cu)
			{
				stop_or_next_out = p + hit;
				return rfc8259_str_status::hit_escape;
			}
			if (ch < 0x20u) [[unlikely]]
			{
				stop_or_next_out = p + hit;
				return rfc8259_str_status::err_invalid;
			}
			seen_non_ascii = true;
			utf_tail_check = p + hit;
			p += hit;
			if constexpr (CopyToDst)
			{
				d += hit;
			}
			break;
		}
	}
	else
	{
		while (static_cast<::std::size_t>(end - p) >= 4u * swar_ops::word_bytes)
		{
			constexpr ::std::size_t wb{swar_ops::word_bytes};
			auto const w0{swar_ops::load_le(p)};
			auto const w1{swar_ops::load_le(p + wb)};
			auto const w2{swar_ops::load_le(p + 2u * wb)};
			auto const w3{swar_ops::load_le(p + 3u * wb)};
			if constexpr (CopyToDst)
			{
				swar_ops::copy_word(d, p);
				swar_ops::copy_word(d + wb, p + wb);
				swar_ops::copy_word(d + 2u * wb, p + 2u * wb);
				swar_ops::copy_word(d + 3u * wb, p + 3u * wb);
			}
			auto const m0{swar_ops::string_stop_mask(w0)};
			auto const m1{swar_ops::string_stop_mask(w1)};
			auto const m2{swar_ops::string_stop_mask(w2)};
			auto const m3{swar_ops::string_stop_mask(w3)};
			if ((m0 | m1 | m2 | m3) != 0u) [[likely]]
			{
				break;
			}
			p += 4u * wb;
			if constexpr (CopyToDst)
			{
				d += 4u * wb;
			}
		}
		while (static_cast<::std::size_t>(end - p) >= swar_ops::word_bytes)
		{
			if constexpr (CopyToDst)
			{
				swar_ops::copy_word(d, p);
			}
			auto const m{swar_ops::string_stop_mask(swar_ops::load_le(p))};
			if (m != 0u) [[likely]]
			{
				unsigned const idx{swar_ops::first_byte(m)};
				auto const ch{static_cast<unsigned char>(p[idx])};
				if (ch == 0x22u) [[likely]]
				{
					len_out = static_cast<::std::size_t>(p - str_begin) + idx;
					if constexpr (Insitu)
					{
						*const_cast<char_type *>(p + idx) = char_type{};
					}
					else if constexpr (CopyToDst)
					{
						d[idx] = char_type{};
					}
					stop_or_next_out = p + idx + 1;
					return rfc8259_str_status::ok_noesc;
				}
				if (ch == 0x5Cu)
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::hit_escape;
				}
				if (ch < 0x20u) [[unlikely]]
				{
					stop_or_next_out = p + idx;
					return rfc8259_str_status::err_invalid;
				}
				seen_non_ascii = true;
				utf_tail_check = p + idx;
				p += idx;
				if constexpr (CopyToDst)
				{
					d += idx;
				}
				break;
			}
			p += swar_ops::word_bytes;
			if constexpr (CopyToDst)
			{
				d += swar_ops::word_bytes;
			}
		}
	}
#endif

#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) || defined(FAST_IO_YYJSON_HAS_SVE) || defined(FAST_IO_YYJSON_HAS_LSX)
tail_utf8_or_scalar:
#endif
	while (p != end)
	{
		auto const c{static_cast<unsigned char>(*p)};
		if (c == 0x22u) [[likely]]
		{
			if (seen_non_ascii && check_utf8 && !validate_utf8_exact(utf_tail_check, p)) [[unlikely]]
			{
				stop_or_next_out = utf_tail_check;
				return rfc8259_str_status::err_invalid;
			}
			len_out = static_cast<::std::size_t>(p - str_begin);
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(p) = char_type{};
			}
			else if constexpr (CopyToDst)
			{
				*d = char_type{};
			}
			stop_or_next_out = p + 1;
			return (seen_non_ascii && !check_utf8) ? rfc8259_str_status::ok_raw_utf8 : rfc8259_str_status::ok_noesc;
		}
		if (c == 0x5Cu)
		{
			if (seen_non_ascii && check_utf8 && !validate_utf8_exact(utf_tail_check, p)) [[unlikely]]
			{
				stop_or_next_out = utf_tail_check;
				return rfc8259_str_status::err_invalid;
			}
			stop_or_next_out = p;
			return rfc8259_str_status::hit_escape;
		}
		if (c < 0x20u) [[unlikely]]
		{
			stop_or_next_out = p;
			return rfc8259_str_status::err_invalid;
		}
		if (c >= 0x80u && !seen_non_ascii)
		{
			seen_non_ascii = true;
			utf_tail_check = p;
		}
		if constexpr (CopyToDst)
		{
			*d++ = *p;
		}
		++p;
	}
	stop_or_next_out = end;
	return rfc8259_str_status::err_eof;
}

/// @brief Skips forward to the next structural delimiter (`{`, `}`, `[`, `]`, `"`, plus `'`, `/` if `AllowCommentsOrSingleQuote`).
///        Exploits bit-folding (`(v | 0x20) == 0x7B/0x7D` matches ONLY `'['/']'/'{'/'}'`, `(v | 0x08) == 0x2F` matches ONLY `'\''/'/'`)
///        and AArch64 SVE2 single-instruction `svmatch_u8` set matching!
template <bool AllowCommentsOrSingleQuote, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] inline constexpr char_type const *
scan_to_structural_or_quote(char_type const *cur, char_type const *end) noexcept
{
	FAST_IO_IF_NOT_CONSTEVAL
	{
#if defined(FAST_IO_YYJSON_HAS_X86_SIMD)
#if defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
		if (static_cast<::std::size_t>(end - cur) >= 64u)
		{
			auto const v_quo{x86_ops::bcast64(0x22u)};
			auto const v_20{x86_ops::bcast64(0x20u)};
			auto const v_7b{x86_ops::bcast64(0x7Bu)};
			auto const v_7d{x86_ops::bcast64(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 64u)
			{
				auto const v{x86_ops::load64(cur)};
				auto const vf{x86_ops::vor64(v, v_20)};
				::std::uint_least64_t mask{
					x86_ops::cmpeq64_mask(v, v_quo) |
					x86_ops::cmpeq64_mask(vf, v_7b) |
					x86_ops::cmpeq64_mask(vf, v_7d)};
				if constexpr (AllowCommentsOrSingleQuote)
				{
					mask |= x86_ops::cmpeq64_mask(x86_ops::vor64(v, x86_ops::bcast64(0x08u)), x86_ops::bcast64(0x2Fu));
				}
				if (mask != 0ULL)
				{
					return cur + x86_ops::ctz64(mask);
				}
				cur += 64u;
			}
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_AVX2)
		if (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const v_quo{x86_ops::bcast32(0x22u)};
			auto const v_20{x86_ops::bcast32(0x20u)};
			auto const v_7b{x86_ops::bcast32(0x7Bu)};
			auto const v_7d{x86_ops::bcast32(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 32u)
			{
				auto const v{x86_ops::load32(cur)};
				auto const vf{x86_ops::vor32(v, v_20)};
				auto hit{x86_ops::vor32(
					x86_ops::cmpeq32(v, v_quo),
					x86_ops::vor32(x86_ops::cmpeq32(vf, v_7b), x86_ops::cmpeq32(vf, v_7d)))};
				if constexpr (AllowCommentsOrSingleQuote)
				{
					hit = x86_ops::vor32(hit, x86_ops::cmpeq32(x86_ops::vor32(v, x86_ops::bcast32(0x08u)), x86_ops::bcast32(0x2Fu)));
				}
				unsigned const mask{x86_ops::movemask32(hit)};
				if (mask != 0u)
				{
					return cur + x86_ops::ctz32(mask);
				}
				cur += 32u;
			}
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_SSE2)
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v_quo{x86_ops::bcast16(0x22u)};
			auto const v_20{x86_ops::bcast16(0x20u)};
			auto const v_7b{x86_ops::bcast16(0x7Bu)};
			auto const v_7d{x86_ops::bcast16(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{x86_ops::load16(cur)};
				auto const vf{x86_ops::vor16(v, v_20)};
				auto hit{x86_ops::vor16(
					x86_ops::cmpeq16(v, v_quo),
					x86_ops::vor16(x86_ops::cmpeq16(vf, v_7b), x86_ops::cmpeq16(vf, v_7d)))};
				if constexpr (AllowCommentsOrSingleQuote)
				{
					hit = x86_ops::vor16(hit, x86_ops::cmpeq16(x86_ops::vor16(v, x86_ops::bcast16(0x08u)), x86_ops::bcast16(0x2Fu)));
				}
				unsigned const mask{x86_ops::movemask16(hit)};
				if (mask != 0u)
				{
					return cur + x86_ops::ctz32(mask);
				}
				cur += 16u;
			}
		}
#endif
#elif defined(FAST_IO_YYJSON_HAS_SVE2)
		::std::size_t const vl{static_cast<::std::size_t>(sve_ops::cntb())};
		auto const pg_full{sve_ops::ptrue()};
		auto const pat{sve_ops::ld1rq(
			pg_full,
			AllowCommentsOrSingleQuote ? sve_ops::struct_ext_set16 : sve_ops::struct_rfc8259_set16)};
		while (static_cast<::std::size_t>(end - cur) >= vl)
		{
			auto const v{sve_ops::ld1(pg_full, reinterpret_cast<unsigned char const *>(cur))};
			auto const hit{sve_ops::match_u8(pg_full, v, pat)};
			if (sve_ops::any(pg_full, hit))
			{
				return cur + sve_ops::first_true_index(pg_full, hit);
			}
			cur += vl;
		}
		if (cur != end)
		{
			::std::size_t const rem{static_cast<::std::size_t>(end - cur)};
			auto const pg_tail{sve_ops::whilelt(0u, rem)};
			auto const v{sve_ops::ld1(pg_tail, reinterpret_cast<unsigned char const *>(cur))};
			auto const hit{sve_ops::match_u8(pg_tail, v, pat)};
			return sve_ops::any(pg_tail, hit) ? (cur + sve_ops::first_true_index(pg_tail, hit)) : end;
		}
		return cur;
#elif defined(FAST_IO_YYJSON_HAS_SVE)
		::std::size_t const vl{static_cast<::std::size_t>(sve_ops::cntb())};
		auto const pg_full{sve_ops::ptrue()};
		while (static_cast<::std::size_t>(end - cur) >= vl)
		{
			auto const v{sve_ops::ld1(pg_full, reinterpret_cast<unsigned char const *>(cur))};
			auto const vf{sve_ops::orr_n_u8(pg_full, v, 0x20u)};
			auto hit{sve_ops::orr_z(
				pg_full,
				sve_ops::cmpeq_n(pg_full, v, 0x22u),
				sve_ops::orr_z(pg_full, sve_ops::cmpeq_n(pg_full, vf, 0x7Bu), sve_ops::cmpeq_n(pg_full, vf, 0x7Du)))};
			if constexpr (AllowCommentsOrSingleQuote)
			{
				hit = sve_ops::orr_z(pg_full, hit, sve_ops::cmpeq_n(pg_full, sve_ops::orr_n_u8(pg_full, v, 0x08u), 0x2Fu));
			}
			if (sve_ops::any(pg_full, hit))
			{
				return cur + sve_ops::first_true_index(pg_full, hit);
			}
			cur += vl;
		}
		if (cur != end)
		{
			::std::size_t const rem{static_cast<::std::size_t>(end - cur)};
			auto const pg_tail{sve_ops::whilelt(0u, rem)};
			auto const v{sve_ops::ld1(pg_tail, reinterpret_cast<unsigned char const *>(cur))};
			auto const vf{sve_ops::orr_n_u8(pg_tail, v, 0x20u)};
			auto hit{sve_ops::orr_z(
				pg_tail,
				sve_ops::cmpeq_n(pg_tail, v, 0x22u),
				sve_ops::orr_z(pg_tail, sve_ops::cmpeq_n(pg_tail, vf, 0x7Bu), sve_ops::cmpeq_n(pg_tail, vf, 0x7Du)))};
			if constexpr (AllowCommentsOrSingleQuote)
			{
				hit = sve_ops::orr_z(pg_tail, hit, sve_ops::cmpeq_n(pg_tail, sve_ops::orr_n_u8(pg_tail, v, 0x08u), 0x2Fu));
			}
			return sve_ops::any(pg_tail, hit) ? (cur + sve_ops::first_true_index(pg_tail, hit)) : end;
		}
		return cur;
#elif defined(FAST_IO_YYJSON_HAS_NEON)
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v_quo{neon_ops::bcast16(0x22u)};
			auto const v_20{neon_ops::bcast16(0x20u)};
			auto const v_7b{neon_ops::bcast16(0x7Bu)};
			auto const v_7d{neon_ops::bcast16(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 32u)
			{
				auto const v0{neon_ops::load16(cur)};
				auto const v1{neon_ops::load16(cur + 16u)};
				auto const vf0{neon_ops::vor16(v0, v_20)};
				auto const vf1{neon_ops::vor16(v1, v_20)};
				auto h0{neon_ops::vor16(
					neon_ops::cmpeq16(v0, v_quo),
					neon_ops::vor16(neon_ops::cmpeq16(vf0, v_7b), neon_ops::cmpeq16(vf0, v_7d)))};
				auto h1{neon_ops::vor16(
					neon_ops::cmpeq16(v1, v_quo),
					neon_ops::vor16(neon_ops::cmpeq16(vf1, v_7b), neon_ops::cmpeq16(vf1, v_7d)))};
				if constexpr (AllowCommentsOrSingleQuote)
				{
					auto const v_08{neon_ops::bcast16(0x08u)};
					auto const v_2f{neon_ops::bcast16(0x2Fu)};
					h0 = neon_ops::vor16(h0, neon_ops::cmpeq16(neon_ops::vor16(v0, v_08), v_2f));
					h1 = neon_ops::vor16(h1, neon_ops::cmpeq16(neon_ops::vor16(v1, v_08), v_2f));
				}
				if (neon_ops::nibble_mask64(neon_ops::vor16(h0, h1)) != 0ULL)
				{
					unsigned long long const b0{neon_ops::nibble_mask64(h0)};
					if (b0 != 0ULL)
					{
						return cur + neon_ops::ctz_nibble(b0);
					}
					return cur + 16u + neon_ops::ctz_nibble(neon_ops::nibble_mask64(h1));
				}
				cur += 32u;
			}
			if (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{neon_ops::load16(cur)};
				auto const vf{neon_ops::vor16(v, v_20)};
				auto hit{neon_ops::vor16(
					neon_ops::cmpeq16(v, v_quo),
					neon_ops::vor16(neon_ops::cmpeq16(vf, v_7b), neon_ops::cmpeq16(vf, v_7d)))};
				if constexpr (AllowCommentsOrSingleQuote)
				{
					hit = neon_ops::vor16(hit, neon_ops::cmpeq16(neon_ops::vor16(v, neon_ops::bcast16(0x08u)), neon_ops::bcast16(0x2Fu)));
				}
				unsigned long long const bits{neon_ops::nibble_mask64(hit)};
				if (bits != 0ULL)
				{
					return cur + neon_ops::ctz_nibble(bits);
				}
				cur += 16u;
			}
		}
#elif defined(FAST_IO_YYJSON_HAS_LSX)
#if defined(FAST_IO_YYJSON_HAS_LASX)
		if (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const v_quo{la_ops::bcast32(0x22u)};
			auto const v_20{la_ops::bcast32(0x20u)};
			auto const v_7b{la_ops::bcast32(0x7Bu)};
			auto const v_7d{la_ops::bcast32(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 32u)
			{
				auto const v{la_ops::load32(cur)};
				auto const vf{la_ops::vor32(v, v_20)};
				auto hit{la_ops::vor32(
					la_ops::cmpeq32(v, v_quo),
					la_ops::vor32(la_ops::cmpeq32(vf, v_7b), la_ops::cmpeq32(vf, v_7d)))};
				if constexpr (AllowCommentsOrSingleQuote)
				{
					hit = la_ops::vor32(hit, la_ops::cmpeq32(la_ops::vor32(v, la_ops::bcast32(0x08u)), la_ops::bcast32(0x2Fu)));
				}
				unsigned const mask{la_ops::movemask32(hit)};
				if (mask != 0u)
				{
					return cur + static_cast<unsigned>(__builtin_ctz(mask));
				}
				cur += 32u;
			}
		}
#endif
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v_quo{la_ops::bcast16(0x22u)};
			auto const v_20{la_ops::bcast16(0x20u)};
			auto const v_7b{la_ops::bcast16(0x7Bu)};
			auto const v_7d{la_ops::bcast16(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{la_ops::load16(cur)};
				auto const vf{la_ops::vor16(v, v_20)};
				auto hit{la_ops::vor16(
					la_ops::cmpeq16(v, v_quo),
					la_ops::vor16(la_ops::cmpeq16(vf, v_7b), la_ops::cmpeq16(vf, v_7d)))};
				if constexpr (AllowCommentsOrSingleQuote)
				{
					hit = la_ops::vor16(hit, la_ops::cmpeq16(la_ops::vor16(v, la_ops::bcast16(0x08u)), la_ops::bcast16(0x2Fu)));
				}
				unsigned const mask{la_ops::movemask16(hit)};
				if (mask != 0u)
				{
					return cur + static_cast<unsigned>(__builtin_ctz(mask));
				}
				cur += 16u;
			}
		}
#endif
	}
	while (cur != end)
	{
		auto const c{static_cast<unsigned char>(*cur)};
		if (c == '"' || c == '{' || c == '}' || c == '[' || c == ']')
		{
			return cur;
		}
		if constexpr (AllowCommentsOrSingleQuote)
		{
			if (c == '\'' || c == '/')
			{
				return cur;
			}
		}
		++cur;
	}
	return cur;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline unsigned ctz64_portable(::std::uint_least64_t m) noexcept
{
#if defined(_MSC_VER) && !defined(__clang__)
#if defined(_M_X64) || defined(_M_ARM64) || defined(_M_ARM64EC)
	unsigned long idx{};
	_BitScanForward64(&idx, static_cast<unsigned __int64>(m));
	return static_cast<unsigned>(idx);
#else
	unsigned long idx{};
	if (static_cast<unsigned>(m) != 0u)
	{
		_BitScanForward(&idx, static_cast<unsigned>(m));
		return static_cast<unsigned>(idx);
	}
	_BitScanForward(&idx, static_cast<unsigned>(m >> 32u));
	return 32u + static_cast<unsigned>(idx);
#endif
#else
	return static_cast<unsigned>(__builtin_ctzll(m));
#endif
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::int_least32_t popcnt64_portable(::std::uint_least64_t m) noexcept
{
	return static_cast<::std::int_least32_t>(::std::popcount(m));
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t
resolve_unescaped_quotes64(::std::uint_least64_t q_raw, ::std::uint_least64_t bs_mask, ::std::uint_least64_t &prev_escaped) noexcept
{
	if ((bs_mask | prev_escaped) == 0ULL)
	{
		return q_raw;
	}
	::std::uint_least64_t esc_mask{prev_escaped};
	::std::uint_least64_t rem_bs{bs_mask & (~esc_mask)};
	::std::uint_least64_t next_prev{};
	while (rem_bs != 0ULL)
	{
		unsigned const b{ctz64_portable(rem_bs)};
		if (b == 63u)
		{
			next_prev = 1ULL;
			break;
		}
		::std::uint_least64_t const eb{::std::uint_least64_t{1u} << (b + 1u)};
		esc_mask |= eb;
		rem_bs &= (rem_bs - 1ULL);
		rem_bs &= (~eb);
	}
	prev_escaped = next_prev;
	return q_raw & (~esc_mask);
}

/// @brief Multi-ISA SWAR Prefix-XOR structural container skipper for RFC 8259 JSON (`{...}` / `[...]`).
///        Skips 64B (AVX-512BW, AArch64 NEON) / 32B (AVX2, LoongArch64 LASX) / 16B (SSE2, LoongArch64 LSX) per iteration
///        using `(v | 0x20) == 0x7B / 0x7D` bracket folding across strings, UTF-8 emojis, keys, and numbers!
template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool
skip_balanced_container_rfc8259_simd(
	char_type const *&cur,
	char_type const *end,
	unsigned char *stack_expect,
	::std::size_t const stack_cap,
	::std::size_t &depth,
	::std::size_t const max_depth,
	bool &in_str,
	bool &done_out,
	errc &err_out) noexcept
{
	done_out = false;
	auto finish_escaped_string = [&]() constexpr noexcept -> bool {
		while (cur != end)
		{
			cur = scan_string_plain_ascii<0x22u>(cur, end);
			if (cur == end) [[unlikely]]
			{
				err_out = errc::unexpected_end;
				return false;
			}
			auto const sc{static_cast<unsigned char>(*cur)};
			if (sc == 0x22u)
			{
				++cur;
				in_str = false;
				return true;
			}
			if (sc == 0x5Cu)
			{
				cur += 2;
				if (cur > end) [[unlikely]]
				{
					err_out = errc::unexpected_end;
					cur = end;
					return false;
				}
				continue;
			}
			++cur;
		}
		err_out = errc::unexpected_end;
		return false;
	};

	[[maybe_unused]] auto step_one_structural = [&](unsigned char c) constexpr noexcept -> bool {
		if (c == 0x22u)
		{
			++cur;
			in_str = true;
			return true;
		}
		if (c == '{' || c == '[')
		{
			if (depth >= max_depth || depth >= stack_cap) [[unlikely]]
			{
				err_out = errc::depth_exceeded;
				return false;
			}
			stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
			++cur;
			return true;
		}
		if (c == '}' || c == ']')
		{
			if (stack_expect[depth - 1u] != c) [[unlikely]]
			{
				err_out = errc::json_structure;
				return false;
			}
			++cur;
			--depth;
			if (depth == 0u)
			{
				done_out = true;
			}
			return true;
		}
		++cur;
		return true;
	};

	FAST_IO_IF_NOT_CONSTEVAL
	{
#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
		if (static_cast<::std::size_t>(end - cur) >= 64u)
		{
			auto const v_quo{x86_ops::bcast64(0x22u)};
			auto const v_bs{x86_ops::bcast64(0x5Cu)};
			auto const v_20{x86_ops::bcast64(0x20u)};
			auto const v_7b{x86_ops::bcast64(0x7Bu)};
			auto const v_7d{x86_ops::bcast64(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 64u)
			{
				auto const v{x86_ops::load64(cur)};
				::std::uint_least64_t const bs_mask{x86_ops::cmpeq64_mask(v, v_bs)};
				::std::uint_least64_t const q_raw{x86_ops::cmpeq64_mask(v, v_quo)};
				auto const vf{x86_ops::vor64(v, v_20)};
				::std::uint_least64_t const brk_raw{
					x86_ops::cmpeq64_mask(vf, v_7b) | x86_ops::cmpeq64_mask(vf, v_7d)};
				if (bs_mask != 0ULL) [[unlikely]]
				{
					if (in_str)
					{
						if (!finish_escaped_string())
						{
							return false;
						}
						continue;
					}
					::std::uint_least64_t const sp{brk_raw | q_raw};
					if (sp == 0ULL)
					{
						cur += 64u;
						continue;
					}
					cur += x86_ops::ctz64(sp);
					if (!step_one_structural(static_cast<unsigned char>(*cur)))
					{
						return false;
					}
					if (done_out)
					{
						return true;
					}
					continue;
				}
				::std::uint_least64_t pq{q_raw};
				pq ^= (pq << 1u);
				pq ^= (pq << 2u);
				pq ^= (pq << 4u);
				pq ^= (pq << 8u);
				pq ^= (pq << 16u);
				pq ^= (pq << 32u);
				::std::uint_least64_t const str_mask{pq ^ (in_str ? 0xFFFFFFFFFFFFFFFFULL : 0ULL)};
				::std::uint_least64_t brk{brk_raw & ~str_mask};
				while (brk != 0ULL)
				{
					unsigned const bit{x86_ops::ctz64(brk)};
					brk &= (brk - 1ULL);
					auto const c{static_cast<unsigned char>(cur[bit])};
					if (c == '{' || c == '[')
					{
						if (depth >= max_depth || depth >= stack_cap) [[unlikely]]
						{
							cur += bit;
							err_out = errc::depth_exceeded;
							return false;
						}
						stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
					}
					else
					{
						if (stack_expect[depth - 1u] != c) [[unlikely]]
						{
							cur += bit;
							err_out = errc::json_structure;
							return false;
						}
						--depth;
						if (depth == 0u)
						{
							cur += bit + 1u;
							in_str = false;
							done_out = true;
							return true;
						}
					}
				}
				in_str = (str_mask >> 63u) != 0ULL;
				cur += 64u;
			}
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_AVX2)
		if (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const v_quo{x86_ops::bcast32(0x22u)};
			auto const v_bs{x86_ops::bcast32(0x5Cu)};
			auto const v_20{x86_ops::bcast32(0x20u)};
			auto const v_7b{x86_ops::bcast32(0x7Bu)};
			auto const v_7d{x86_ops::bcast32(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 32u)
			{
				auto const v{x86_ops::load32(cur)};
				auto const bs_mask{static_cast<::std::uint_least32_t>(x86_ops::movemask32(x86_ops::cmpeq32(v, v_bs)))};
				auto const q_raw{static_cast<::std::uint_least32_t>(x86_ops::movemask32(x86_ops::cmpeq32(v, v_quo)))};
				auto const vf{x86_ops::vor32(v, v_20)};
				auto const brk_raw{static_cast<::std::uint_least32_t>(
					x86_ops::movemask32(x86_ops::vor32(x86_ops::cmpeq32(vf, v_7b), x86_ops::cmpeq32(vf, v_7d))))};
				if (bs_mask != 0u) [[unlikely]]
				{
					if (in_str)
					{
						if (!finish_escaped_string())
						{
							return false;
						}
						continue;
					}
					::std::uint_least32_t const sp{brk_raw | q_raw};
					if (sp == 0u)
					{
						cur += 32u;
						continue;
					}
					cur += x86_ops::ctz32(sp);
					if (!step_one_structural(static_cast<unsigned char>(*cur)))
					{
						return false;
					}
					if (done_out)
					{
						return true;
					}
					continue;
				}
				::std::uint_least32_t pq{q_raw};
				pq ^= (pq << 1u);
				pq ^= (pq << 2u);
				pq ^= (pq << 4u);
				pq ^= (pq << 8u);
				pq ^= (pq << 16u);
				::std::uint_least32_t const str_mask{pq ^ (in_str ? 0xFFFFFFFFu : 0u)};
				::std::uint_least32_t brk{brk_raw & ~str_mask};
				while (brk != 0u)
				{
					unsigned const bit{x86_ops::ctz32(brk)};
					brk &= (brk - 1u);
					auto const c{static_cast<unsigned char>(cur[bit])};
					if (c == '{' || c == '[')
					{
						if (depth >= max_depth || depth >= stack_cap) [[unlikely]]
						{
							cur += bit;
							err_out = errc::depth_exceeded;
							return false;
						}
						stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
					}
					else
					{
						if (stack_expect[depth - 1u] != c) [[unlikely]]
						{
							cur += bit;
							err_out = errc::json_structure;
							return false;
						}
						--depth;
						if (depth == 0u)
						{
							cur += bit + 1u;
							in_str = false;
							done_out = true;
							return true;
						}
					}
				}
				in_str = (str_mask >> 31u) != 0u;
				cur += 32u;
			}
		}
#endif
#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_SSE2)
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v_quo{x86_ops::bcast16(0x22u)};
			auto const v_bs{x86_ops::bcast16(0x5Cu)};
			auto const v_20{x86_ops::bcast16(0x20u)};
			auto const v_7b{x86_ops::bcast16(0x7Bu)};
			auto const v_7d{x86_ops::bcast16(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{x86_ops::load16(cur)};
				unsigned const bs_mask{x86_ops::movemask16(x86_ops::cmpeq16(v, v_bs))};
				unsigned const q_raw{x86_ops::movemask16(x86_ops::cmpeq16(v, v_quo))};
				auto const vf{x86_ops::vor16(v, v_20)};
				unsigned const brk_raw{x86_ops::movemask16(
					x86_ops::vor16(x86_ops::cmpeq16(vf, v_7b), x86_ops::cmpeq16(vf, v_7d)))};
				if (bs_mask != 0u) [[unlikely]]
				{
					if (in_str)
					{
						if (!finish_escaped_string())
						{
							return false;
						}
						continue;
					}
					unsigned const sp{brk_raw | q_raw};
					if (sp == 0u)
					{
						cur += 16u;
						continue;
					}
					cur += x86_ops::ctz32(sp);
					if (!step_one_structural(static_cast<unsigned char>(*cur)))
					{
						return false;
					}
					if (done_out)
					{
						return true;
					}
					continue;
				}
				unsigned pq{q_raw};
				pq ^= (pq << 1u);
				pq ^= (pq << 2u);
				pq ^= (pq << 4u);
				pq ^= (pq << 8u);
				unsigned const str_mask{(pq & 0xFFFFu) ^ (in_str ? 0xFFFFu : 0u)};
				unsigned brk{brk_raw & ~str_mask};
				while (brk != 0u)
				{
					unsigned const bit{x86_ops::ctz32(brk)};
					brk &= (brk - 1u);
					auto const c{static_cast<unsigned char>(cur[bit])};
					if (c == '{' || c == '[')
					{
						if (depth >= max_depth || depth >= stack_cap) [[unlikely]]
						{
							cur += bit;
							err_out = errc::depth_exceeded;
							return false;
						}
						stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
					}
					else
					{
						if (stack_expect[depth - 1u] != c) [[unlikely]]
						{
							cur += bit;
							err_out = errc::json_structure;
							return false;
						}
						--depth;
						if (depth == 0u)
						{
							cur += bit + 1u;
							in_str = false;
							done_out = true;
							return true;
						}
					}
				}
				in_str = ((str_mask >> 15u) & 1u) != 0u;
				cur += 16u;
			}
		}
#elif defined(FAST_IO_YYJSON_HAS_NEON)
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v_quo{neon_ops::bcast16(0x22u)};
			auto const v_bs{neon_ops::bcast16(0x5Cu)};
			auto const v_20{neon_ops::bcast16(0x20u)};
			auto const v_7b{neon_ops::bcast16(0x7Bu)};
			auto const v_7d{neon_ops::bcast16(0x7Du)};
			::std::uint_least64_t prev_esc{};
			while (static_cast<::std::size_t>(end - cur) >= 64u)
			{
				auto const v0{neon_ops::load16(cur)};
				auto const v1{neon_ops::load16(cur + 16u)};
				auto const v2{neon_ops::load16(cur + 32u)};
				auto const v3{neon_ops::load16(cur + 48u)};
				auto const bs0{neon_ops::cmpeq16(v0, v_bs)};
				auto const bs1{neon_ops::cmpeq16(v1, v_bs)};
				auto const bs2{neon_ops::cmpeq16(v2, v_bs)};
				auto const bs3{neon_ops::cmpeq16(v3, v_bs)};
				auto const bs_or{neon_ops::vor16(neon_ops::vor16(bs0, bs1), neon_ops::vor16(bs2, bs3))};
				auto const vf0{neon_ops::vor16(v0, v_20)};
				auto const vf1{neon_ops::vor16(v1, v_20)};
				auto const vf2{neon_ops::vor16(v2, v_20)};
				auto const vf3{neon_ops::vor16(v3, v_20)};
				::std::uint_least64_t const q_raw{neon_ops::movemask64(
					neon_ops::cmpeq16(v0, v_quo), neon_ops::cmpeq16(v1, v_quo),
					neon_ops::cmpeq16(v2, v_quo), neon_ops::cmpeq16(v3, v_quo))};
				::std::uint_least64_t const brk_raw{neon_ops::movemask64(
					neon_ops::vor16(neon_ops::cmpeq16(vf0, v_7b), neon_ops::cmpeq16(vf0, v_7d)),
					neon_ops::vor16(neon_ops::cmpeq16(vf1, v_7b), neon_ops::cmpeq16(vf1, v_7d)),
					neon_ops::vor16(neon_ops::cmpeq16(vf2, v_7b), neon_ops::cmpeq16(vf2, v_7d)),
					neon_ops::vor16(neon_ops::cmpeq16(vf3, v_7b), neon_ops::cmpeq16(vf3, v_7d)))};
				unsigned long long const bs_any{neon_ops::nibble_mask64(bs_or)};
				::std::uint_least64_t const bs_mask{
					bs_any != 0ULL ? neon_ops::movemask64(bs0, bs1, bs2, bs3) : 0ULL};
				::std::uint_least64_t const q_unesc{resolve_unescaped_quotes64(q_raw, bs_mask, prev_esc)};
				::std::uint_least64_t const pq{prefix_xor64(q_unesc)};
				::std::uint_least64_t const str_mask{pq ^ (in_str ? 0xFFFFFFFFFFFFFFFFULL : 0ULL)};
				::std::uint_least64_t const bad_bs{bs_mask & (~str_mask)};
				::std::uint_least64_t brk{brk_raw & (~str_mask)};
				while (brk != 0ULL)
				{
					unsigned const bit{static_cast<unsigned>(__builtin_ctzll(brk))};
					brk &= (brk - 1ULL);
					auto const c{static_cast<unsigned char>(cur[bit])};
					if (c == '{' || c == '[')
					{
						if (depth >= max_depth || depth >= stack_cap)
						{
							cur += bit;
							err_out = errc::depth_exceeded;
							return false;
						}
						stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
					}
					else
					{
						if (stack_expect[depth - 1u] != c)
						{
							cur += bit;
							err_out = errc::json_structure;
							return false;
						}
						--depth;
						if (depth == 0u)
						{
							::std::uint_least64_t const pre_bad{bad_bs & ((::std::uint_least64_t{1u} << bit) - 1ULL)};
							if (pre_bad != 0ULL)
							{
								cur += static_cast<unsigned>(__builtin_ctzll(pre_bad));
								err_out = errc::unexpected_character;
								return false;
							}
							cur += bit + 1u;
							in_str = false;
							done_out = true;
							return true;
						}
					}
				}
				if (bad_bs != 0ULL)
				{
					cur += static_cast<unsigned>(__builtin_ctzll(bad_bs));
					err_out = errc::unexpected_character;
					return false;
				}
				in_str = ((str_mask >> 63u) & 1ULL) != 0ULL;
				cur += 64u;
			}
			if (prev_esc != 0ULL)
			{
				if (cur == end)
				{
					err_out = errc::unexpected_end;
					return false;
				}
				++cur;
			}
			while (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{neon_ops::load16(cur)};
				unsigned long long const bs64{neon_ops::nibble_mask64(neon_ops::cmpeq16(v, v_bs))};
				unsigned long long const q64_raw{neon_ops::nibble_mask64(neon_ops::cmpeq16(v, v_quo))};
				auto const vf{neon_ops::vor16(v, v_20)};
				unsigned long long const brk64_raw{
					neon_ops::nibble_mask64(neon_ops::vor16(neon_ops::cmpeq16(vf, v_7b), neon_ops::cmpeq16(vf, v_7d)))};
				if (bs64 != 0ULL) [[unlikely]]
				{
					if (in_str)
					{
						if (!finish_escaped_string())
						{
							return false;
						}
						continue;
					}
					unsigned long long const sp64{brk64_raw | q64_raw};
					if (sp64 == 0ULL)
					{
						cur += 16u;
						continue;
					}
					cur += neon_ops::ctz_nibble(sp64);
					if (!step_one_structural(static_cast<unsigned char>(*cur)))
					{
						return false;
					}
					if (done_out)
					{
						return true;
					}
					continue;
				}
				unsigned long long pq64{q64_raw};
				pq64 ^= (pq64 << 4u);
				pq64 ^= (pq64 << 8u);
				pq64 ^= (pq64 << 16u);
				pq64 ^= (pq64 << 32u);
				unsigned long long const str64{pq64 ^ (in_str ? 0xFFFFFFFFFFFFFFFFULL : 0ULL)};
				unsigned long long brk64{brk64_raw & ~str64};
				while (brk64 != 0ULL)
				{
					unsigned const bit{neon_ops::ctz_nibble(brk64)};
					brk64 &= ~(0xFULL << (bit << 2u));
					auto const c{static_cast<unsigned char>(cur[bit])};
					if (c == '{' || c == '[')
					{
						if (depth >= max_depth || depth >= stack_cap) [[unlikely]]
						{
							cur += bit;
							err_out = errc::depth_exceeded;
							return false;
						}
						stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
					}
					else
					{
						if (stack_expect[depth - 1u] != c) [[unlikely]]
						{
							cur += bit;
							err_out = errc::json_structure;
							return false;
						}
						--depth;
						if (depth == 0u)
						{
							cur += bit + 1u;
							in_str = false;
							done_out = true;
							return true;
						}
					}
				}
				in_str = (str64 >> 60u) != 0ULL;
				cur += 16u;
			}
		}
#elif defined(FAST_IO_YYJSON_HAS_LSX)
#if defined(FAST_IO_YYJSON_HAS_LASX)
		if (static_cast<::std::size_t>(end - cur) >= 32u)
		{
			auto const v_quo{la_ops::bcast32(0x22u)};
			auto const v_bs{la_ops::bcast32(0x5Cu)};
			auto const v_20{la_ops::bcast32(0x20u)};
			auto const v_7b{la_ops::bcast32(0x7Bu)};
			auto const v_7d{la_ops::bcast32(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 32u)
			{
				auto const v{la_ops::load32(cur)};
				unsigned const bs_mask{la_ops::movemask32(la_ops::cmpeq32(v, v_bs))};
				unsigned const q_raw{la_ops::movemask32(la_ops::cmpeq32(v, v_quo))};
				auto const vf{la_ops::vor32(v, v_20)};
				unsigned const brk_raw{la_ops::movemask32(
					la_ops::vor32(la_ops::cmpeq32(vf, v_7b), la_ops::cmpeq32(vf, v_7d)))};
				if (bs_mask != 0u) [[unlikely]]
				{
					if (in_str)
					{
						if (!finish_escaped_string())
						{
							return false;
						}
						continue;
					}
					unsigned const sp{brk_raw | q_raw};
					if (sp == 0u)
					{
						cur += 32u;
						continue;
					}
					cur += static_cast<unsigned>(__builtin_ctz(sp));
					if (!step_one_structural(static_cast<unsigned char>(*cur)))
					{
						return false;
					}
					if (done_out)
					{
						return true;
					}
					continue;
				}
				::std::uint_least32_t pq{q_raw};
				pq ^= (pq << 1u);
				pq ^= (pq << 2u);
				pq ^= (pq << 4u);
				pq ^= (pq << 8u);
				pq ^= (pq << 16u);
				::std::uint_least32_t const str_mask{pq ^ (in_str ? 0xFFFFFFFFu : 0u)};
				::std::uint_least32_t brk{brk_raw & ~str_mask};
				while (brk != 0u)
				{
					unsigned const bit{static_cast<unsigned>(__builtin_ctz(brk))};
					brk &= (brk - 1u);
					auto const c{static_cast<unsigned char>(cur[bit])};
					if (c == '{' || c == '[')
					{
						if (depth >= max_depth || depth >= stack_cap) [[unlikely]]
						{
							cur += bit;
							err_out = errc::depth_exceeded;
							return false;
						}
						stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
					}
					else
					{
						if (stack_expect[depth - 1u] != c) [[unlikely]]
						{
							cur += bit;
							err_out = errc::json_structure;
							return false;
						}
						--depth;
						if (depth == 0u)
						{
							cur += bit + 1u;
							in_str = false;
							done_out = true;
							return true;
						}
					}
				}
				in_str = (str_mask >> 31u) != 0u;
				cur += 32u;
			}
		}
#endif
		if (static_cast<::std::size_t>(end - cur) >= 16u)
		{
			auto const v_quo{la_ops::bcast16(0x22u)};
			auto const v_bs{la_ops::bcast16(0x5Cu)};
			auto const v_20{la_ops::bcast16(0x20u)};
			auto const v_7b{la_ops::bcast16(0x7Bu)};
			auto const v_7d{la_ops::bcast16(0x7Du)};
			while (static_cast<::std::size_t>(end - cur) >= 16u)
			{
				auto const v{la_ops::load16(cur)};
				unsigned const bs_mask{la_ops::movemask16(la_ops::cmpeq16(v, v_bs))};
				unsigned const q_raw{la_ops::movemask16(la_ops::cmpeq16(v, v_quo))};
				auto const vf{la_ops::vor16(v, v_20)};
				unsigned const brk_raw{la_ops::movemask16(
					la_ops::vor16(la_ops::cmpeq16(vf, v_7b), la_ops::cmpeq16(vf, v_7d)))};
				if (bs_mask != 0u) [[unlikely]]
				{
					if (in_str)
					{
						if (!finish_escaped_string())
						{
							return false;
						}
						continue;
					}
					unsigned const sp{brk_raw | q_raw};
					if (sp == 0u)
					{
						cur += 16u;
						continue;
					}
					cur += static_cast<unsigned>(__builtin_ctz(sp));
					if (!step_one_structural(static_cast<unsigned char>(*cur)))
					{
						return false;
					}
					if (done_out)
					{
						return true;
					}
					continue;
				}
				unsigned pq{q_raw};
				pq ^= (pq << 1u);
				pq ^= (pq << 2u);
				pq ^= (pq << 4u);
				pq ^= (pq << 8u);
				unsigned const str_mask{(pq & 0xFFFFu) ^ (in_str ? 0xFFFFu : 0u)};
				unsigned brk{brk_raw & ~str_mask};
				while (brk != 0u)
				{
					unsigned const bit{static_cast<unsigned>(__builtin_ctz(brk))};
					brk &= (brk - 1u);
					auto const c{static_cast<unsigned char>(cur[bit])};
					if (c == '{' || c == '[')
					{
						if (depth >= max_depth || depth >= stack_cap) [[unlikely]]
						{
							cur += bit;
							err_out = errc::depth_exceeded;
							return false;
						}
						stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
					}
					else
					{
						if (stack_expect[depth - 1u] != c) [[unlikely]]
						{
							cur += bit;
							err_out = errc::json_structure;
							return false;
						}
						--depth;
						if (depth == 0u)
						{
							cur += bit + 1u;
							in_str = false;
							done_out = true;
							return true;
						}
					}
				}
				in_str = ((str_mask >> 15u) & 1u) != 0u;
				cur += 16u;
			}
		}
#endif
	}
	if (in_str)
	{
		if (!finish_escaped_string())
		{
			return false;
		}
	}
	return true;
}

/// @brief Dual-state (`start_in_str == 0` and `start_in_str == 1`) speculative bracket & quote parity summary
///        for parallel structural JSON container partitioning (`parallel_parse_top_array` & `parallel_read`).
///        Caller guarantees `first == body_beg || first[-1] != '\\'` (via 1-byte boundary nudge), so `first[0]`
///        is never preceded by an unescaped backslash.
struct structural_window_summary
{
	::std::int_least32_t delta0{};
	::std::int_least32_t delta1{};
	::std::int_least32_t min_delta0{};
	::std::int_least32_t min_delta1{};
	unsigned char flip_in_str{};
};

#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) || defined(FAST_IO_YYJSON_HAS_LSX) || defined(FAST_IO_YYJSON_HAS_NEON)
template <bool WantComma, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
FAST_IO_GNU_ALWAYS_INLINE inline void extract_structural_masks64(
	char_type const *p,
	::std::uint_least64_t &bs_mask,
	::std::uint_least64_t &q_raw,
	::std::uint_least64_t &open_raw,
	::std::uint_least64_t &close_raw,
	[[maybe_unused]] ::std::uint_least64_t &comma_raw) noexcept
{
#if defined(FAST_IO_YYJSON_HAS_NEON)
	auto const v_quo{neon_ops::bcast16(0x22u)};
	auto const v_bs{neon_ops::bcast16(0x5Cu)};
	auto const v_20{neon_ops::bcast16(0x20u)};
	auto const v_7b{neon_ops::bcast16(0x7Bu)};
	auto const v_7d{neon_ops::bcast16(0x7Du)};
	auto const v0{neon_ops::load16(p)};
	auto const v1{neon_ops::load16(p + 16u)};
	auto const v2{neon_ops::load16(p + 32u)};
	auto const v3{neon_ops::load16(p + 48u)};
	auto const vf0{neon_ops::vor16(v0, v_20)};
	auto const vf1{neon_ops::vor16(v1, v_20)};
	auto const vf2{neon_ops::vor16(v2, v_20)};
	auto const vf3{neon_ops::vor16(v3, v_20)};
	bs_mask = neon_ops::movemask64(
		neon_ops::cmpeq16(v0, v_bs), neon_ops::cmpeq16(v1, v_bs),
		neon_ops::cmpeq16(v2, v_bs), neon_ops::cmpeq16(v3, v_bs));
	q_raw = neon_ops::movemask64(
		neon_ops::cmpeq16(v0, v_quo), neon_ops::cmpeq16(v1, v_quo),
		neon_ops::cmpeq16(v2, v_quo), neon_ops::cmpeq16(v3, v_quo));
	open_raw = neon_ops::movemask64(
		neon_ops::cmpeq16(vf0, v_7b), neon_ops::cmpeq16(vf1, v_7b),
		neon_ops::cmpeq16(vf2, v_7b), neon_ops::cmpeq16(vf3, v_7b));
	close_raw = neon_ops::movemask64(
		neon_ops::cmpeq16(vf0, v_7d), neon_ops::cmpeq16(vf1, v_7d),
		neon_ops::cmpeq16(vf2, v_7d), neon_ops::cmpeq16(vf3, v_7d));
	if constexpr (WantComma)
	{
		auto const v_cm{neon_ops::bcast16(0x2Cu)};
		comma_raw = neon_ops::movemask64(
			neon_ops::cmpeq16(v0, v_cm), neon_ops::cmpeq16(v1, v_cm),
			neon_ops::cmpeq16(v2, v_cm), neon_ops::cmpeq16(v3, v_cm));
	}
#elif defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_AVX512BW)
	auto const v{x86_ops::load64(p)};
	bs_mask = x86_ops::cmpeq64_mask(v, x86_ops::bcast64(0x5Cu));
	q_raw = x86_ops::cmpeq64_mask(v, x86_ops::bcast64(0x22u));
	auto const vf{x86_ops::vor64(v, x86_ops::bcast64(0x20u))};
	open_raw = x86_ops::cmpeq64_mask(vf, x86_ops::bcast64(0x7Bu));
	close_raw = x86_ops::cmpeq64_mask(vf, x86_ops::bcast64(0x7Du));
	if constexpr (WantComma)
	{
		comma_raw = x86_ops::cmpeq64_mask(v, x86_ops::bcast64(0x2Cu));
	}
#elif defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_AVX2)
	auto const v_quo{x86_ops::bcast32(0x22u)};
	auto const v_bs{x86_ops::bcast32(0x5Cu)};
	auto const v_20{x86_ops::bcast32(0x20u)};
	auto const v_7b{x86_ops::bcast32(0x7Bu)};
	auto const v_7d{x86_ops::bcast32(0x7Du)};
	auto const v0{x86_ops::load32(p)};
	auto const v1{x86_ops::load32(p + 32u)};
	auto const vf0{x86_ops::vor32(v0, v_20)};
	auto const vf1{x86_ops::vor32(v1, v_20)};
	bs_mask = static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(v0, v_bs))) |
			  (static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(v1, v_bs))) << 32u);
	q_raw = static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(v0, v_quo))) |
			(static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(v1, v_quo))) << 32u);
	open_raw = static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(vf0, v_7b))) |
			   (static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(vf1, v_7b))) << 32u);
	close_raw = static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(vf0, v_7d))) |
				(static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(vf1, v_7d))) << 32u);
	if constexpr (WantComma)
	{
		auto const v_cm{x86_ops::bcast32(0x2Cu)};
		comma_raw = static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(v0, v_cm))) |
					(static_cast<::std::uint_least64_t>(x86_ops::movemask32(x86_ops::cmpeq32(v1, v_cm))) << 32u);
	}
#elif defined(FAST_IO_YYJSON_HAS_X86_SIMD) && defined(FAST_IO_YYJSON_HAS_X86_SSE2)
	auto const v_quo{x86_ops::bcast16(0x22u)};
	auto const v_bs{x86_ops::bcast16(0x5Cu)};
	auto const v_20{x86_ops::bcast16(0x20u)};
	auto const v_7b{x86_ops::bcast16(0x7Bu)};
	auto const v_7d{x86_ops::bcast16(0x7Du)};
	bs_mask = 0ULL;
	q_raw = 0ULL;
	open_raw = 0ULL;
	close_raw = 0ULL;
	if constexpr (WantComma)
	{
		comma_raw = 0ULL;
	}
	for (unsigned k{}; k != 4u; ++k)
	{
		unsigned const sh{k << 4u};
		auto const vk{x86_ops::load16(p + sh)};
		auto const vfk{x86_ops::vor16(vk, v_20)};
		bs_mask |= static_cast<::std::uint_least64_t>(x86_ops::movemask16(x86_ops::cmpeq16(vk, v_bs))) << sh;
		q_raw |= static_cast<::std::uint_least64_t>(x86_ops::movemask16(x86_ops::cmpeq16(vk, v_quo))) << sh;
		open_raw |= static_cast<::std::uint_least64_t>(x86_ops::movemask16(x86_ops::cmpeq16(vfk, v_7b))) << sh;
		close_raw |= static_cast<::std::uint_least64_t>(x86_ops::movemask16(x86_ops::cmpeq16(vfk, v_7d))) << sh;
		if constexpr (WantComma)
		{
			comma_raw |= static_cast<::std::uint_least64_t>(x86_ops::movemask16(x86_ops::cmpeq16(vk, x86_ops::bcast16(0x2Cu)))) << sh;
		}
	}
#elif defined(FAST_IO_YYJSON_HAS_LASX)
	auto const v_quo{la_ops::bcast32(0x22u)};
	auto const v_bs{la_ops::bcast32(0x5Cu)};
	auto const v_20{la_ops::bcast32(0x20u)};
	auto const v_7b{la_ops::bcast32(0x7Bu)};
	auto const v_7d{la_ops::bcast32(0x7Du)};
	auto const v0{la_ops::load32(p)};
	auto const v1{la_ops::load32(p + 32u)};
	auto const vf0{la_ops::vor32(v0, v_20)};
	auto const vf1{la_ops::vor32(v1, v_20)};
	bs_mask = static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(v0, v_bs))) |
			  (static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(v1, v_bs))) << 32u);
	q_raw = static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(v0, v_quo))) |
			(static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(v1, v_quo))) << 32u);
	open_raw = static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(vf0, v_7b))) |
			   (static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(vf1, v_7b))) << 32u);
	close_raw = static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(vf0, v_7d))) |
				(static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(vf1, v_7d))) << 32u);
	if constexpr (WantComma)
	{
		auto const v_cm{la_ops::bcast32(0x2Cu)};
		comma_raw = static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(v0, v_cm))) |
					(static_cast<::std::uint_least64_t>(la_ops::movemask32(la_ops::cmpeq32(v1, v_cm))) << 32u);
	}
#else // LSX
	auto const v_quo{la_ops::bcast16(0x22u)};
	auto const v_bs{la_ops::bcast16(0x5Cu)};
	auto const v_20{la_ops::bcast16(0x20u)};
	auto const v_7b{la_ops::bcast16(0x7Bu)};
	auto const v_7d{la_ops::bcast16(0x7Du)};
	bs_mask = 0ULL;
	q_raw = 0ULL;
	open_raw = 0ULL;
	close_raw = 0ULL;
	if constexpr (WantComma)
	{
		comma_raw = 0ULL;
	}
	for (unsigned k{}; k != 4u; ++k)
	{
		unsigned const sh{k << 4u};
		auto const vk{la_ops::load16(p + sh)};
		auto const vfk{la_ops::vor16(vk, v_20)};
		bs_mask |= static_cast<::std::uint_least64_t>(la_ops::movemask16(la_ops::cmpeq16(vk, v_bs))) << sh;
		q_raw |= static_cast<::std::uint_least64_t>(la_ops::movemask16(la_ops::cmpeq16(vk, v_quo))) << sh;
		open_raw |= static_cast<::std::uint_least64_t>(la_ops::movemask16(la_ops::cmpeq16(vfk, v_7b))) << sh;
		close_raw |= static_cast<::std::uint_least64_t>(la_ops::movemask16(la_ops::cmpeq16(vfk, v_7d))) << sh;
		if constexpr (WantComma)
		{
			comma_raw |= static_cast<::std::uint_least64_t>(la_ops::movemask16(la_ops::cmpeq16(vk, la_ops::bcast16(0x2Cu)))) << sh;
		}
	}
#endif
}
#endif

template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] inline structural_window_summary
summarize_structural_window_simd(char_type const *cur, char_type const *const end) noexcept
{
	::std::int_least32_t d0{};
	::std::int_least32_t d1{};
	::std::int_least32_t min_d0{};
	::std::int_least32_t min_d1{};
	unsigned char flip{};
	::std::uint_least64_t prev_esc{};

#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) || defined(FAST_IO_YYJSON_HAS_LSX) || defined(FAST_IO_YYJSON_HAS_NEON)
	while (static_cast<::std::size_t>(end - cur) >= 64u)
	{
		::std::uint_least64_t bs_mask{};
		::std::uint_least64_t q_raw{};
		::std::uint_least64_t open_raw{};
		::std::uint_least64_t close_raw{};
		::std::uint_least64_t unused_cm{};
		extract_structural_masks64<false>(cur, bs_mask, q_raw, open_raw, close_raw, unused_cm);
		::std::uint_least64_t const q_unesc{resolve_unescaped_quotes64(q_raw, bs_mask, prev_esc)};
		::std::uint_least64_t const pq{prefix_xor64(q_unesc)};
		::std::uint_least64_t const str_m0{pq ^ (flip != 0u ? 0xFFFFFFFFFFFFFFFFULL : 0ULL)};
		flip = static_cast<unsigned char>((str_m0 >> 63u) & 1ULL);
		::std::int_least32_t const o0{popcnt64_portable(open_raw & (~str_m0))};
		::std::int_least32_t const c0{popcnt64_portable(close_raw & (~str_m0))};
		::std::int_least32_t const o1{popcnt64_portable(open_raw & str_m0)};
		::std::int_least32_t const c1{popcnt64_portable(close_raw & str_m0)};
		::std::int_least32_t const low0{d0 - c0};
		::std::int_least32_t const low1{d1 - c1};
		if (low0 < min_d0)
		{
			min_d0 = low0;
		}
		if (low1 < min_d1)
		{
			min_d1 = low1;
		}
		d0 += o0 - c0;
		d1 += o1 - c1;
		cur += 64u;
	}
#endif

	for (; cur != end; ++cur)
	{
		auto const c{static_cast<unsigned char>(*cur)};
		if (prev_esc != 0ULL) [[unlikely]]
		{
			prev_esc = 0ULL;
			continue;
		}
		if (c == 0x5Cu) [[unlikely]]
		{
			prev_esc = 1ULL;
			continue;
		}
		if (c == 0x22u)
		{
			flip ^= 1u;
			continue;
		}
		unsigned const fold{c | 0x20u};
		if (fold == 0x7Bu || fold == 0x7Du)
		{
			::std::int_least32_t const step{fold == 0x7Bu ? 1 : -1};
			if (flip == 0u)
			{
				d0 += step;
				if (d0 < min_d0)
				{
					min_d0 = d0;
				}
			}
			else
			{
				d1 += step;
				if (d1 < min_d1)
				{
					min_d1 = d1;
				}
			}
		}
	}
	return {d0, d1, min_d0, min_d1, flip};
}

/// @brief Scans forward from `cur` (given exact resolved `(in_str, depth)` at `cur` where `cur[-1] != '\\'`)
///        to the first depth-0 comma `,` outside strings in `[cur, end)`, returning `nullptr` if none exists
///        or if `depth` ever underflows below 0.
template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] inline char_type const *
snap_to_depth0_comma_simd(
	char_type const *cur,
	char_type const *const end,
	bool in_str,
	::std::int_least32_t depth) noexcept
{
	if (depth < 0) [[unlikely]]
	{
		return nullptr;
	}
	::std::uint_least64_t prev_esc{};

#if defined(FAST_IO_YYJSON_HAS_X86_SIMD) || defined(FAST_IO_YYJSON_HAS_LSX) || defined(FAST_IO_YYJSON_HAS_NEON)
	while (static_cast<::std::size_t>(end - cur) >= 64u)
	{
		::std::uint_least64_t bs_mask{};
		::std::uint_least64_t q_raw{};
		::std::uint_least64_t open_raw{};
		::std::uint_least64_t close_raw{};
		::std::uint_least64_t comma_raw{};
		extract_structural_masks64<true>(cur, bs_mask, q_raw, open_raw, close_raw, comma_raw);
		::std::uint_least64_t const q_unesc{resolve_unescaped_quotes64(q_raw, bs_mask, prev_esc)};
		::std::uint_least64_t const pq{prefix_xor64(q_unesc)};
		::std::uint_least64_t const str_m{pq ^ (in_str ? 0xFFFFFFFFFFFFFFFFULL : 0ULL)};
		bool const next_in_str{((str_m >> 63u) & 1ULL) != 0ULL};
		::std::uint_least64_t const open_m{open_raw & (~str_m)};
		::std::uint_least64_t const close_m{close_raw & (~str_m)};
		::std::int_least32_t const n_close{popcnt64_portable(close_m)};
		if (depth > n_close)
		{
			depth += popcnt64_portable(open_m) - n_close;
			in_str = next_in_str;
			cur += 64u;
			continue;
		}
		::std::uint_least64_t const comma_m{comma_raw & (~str_m)};
		if (depth == 0 && (open_m | close_m) == 0ULL)
		{
			if (comma_m != 0ULL)
			{
				return cur + ctz64_portable(comma_m);
			}
			in_str = next_in_str;
			cur += 64u;
			continue;
		}
		::std::uint_least64_t events{open_m | close_m | comma_m};
		while (events != 0ULL)
		{
			unsigned const bit{ctz64_portable(events)};
			events &= (events - 1ULL);
			auto const ch{static_cast<unsigned char>(cur[bit])};
			if (ch == 0x2Cu)
			{
				if (depth == 0)
				{
					return cur + bit;
				}
			}
			else if ((ch | 0x20u) == 0x7Bu)
			{
				++depth;
			}
			else
			{
				--depth;
				if (depth < 0) [[unlikely]]
				{
					return nullptr;
				}
			}
		}
		in_str = next_in_str;
		cur += 64u;
	}
#endif

	for (; cur != end; ++cur)
	{
		auto const c{static_cast<unsigned char>(*cur)};
		if (prev_esc != 0ULL) [[unlikely]]
		{
			prev_esc = 0ULL;
			continue;
		}
		if (in_str)
		{
			if (c == 0x5Cu) [[unlikely]]
			{
				prev_esc = 1ULL;
			}
			else if (c == 0x22u)
			{
				in_str = false;
			}
			continue;
		}
		if (c == 0x22u)
		{
			in_str = true;
			continue;
		}
		if (c == 0x2Cu)
		{
			if (depth == 0)
			{
				return cur;
			}
			continue;
		}
		unsigned const fold{c | 0x20u};
		if (fold == 0x7Bu)
		{
			++depth;
		}
		else if (fold == 0x7Du)
		{
			--depth;
			if (depth < 0) [[unlikely]]
			{
				return nullptr;
			}
		}
	}
	return nullptr;
}

} // namespace fast_io::yyjson::details::simd

#ifdef FAST_IO_YYJSON_X86_BUILTIN
#undef FAST_IO_YYJSON_X86_BUILTIN
#endif
#ifdef FAST_IO_YYJSON_HAS_X86_PCLMUL
#undef FAST_IO_YYJSON_HAS_X86_PCLMUL
#endif
#ifdef FAST_IO_YYJSON_HAS_X86_AVX512BW
#undef FAST_IO_YYJSON_HAS_X86_AVX512BW
#endif
#ifdef FAST_IO_YYJSON_HAS_X86_AVX2
#undef FAST_IO_YYJSON_HAS_X86_AVX2
#endif
#ifdef FAST_IO_YYJSON_HAS_X86_SSSE3
#undef FAST_IO_YYJSON_HAS_X86_SSSE3
#endif
#ifdef FAST_IO_YYJSON_HAS_X86_SSE2
#undef FAST_IO_YYJSON_HAS_X86_SSE2
#endif
#ifdef FAST_IO_YYJSON_CLANG_SVE_ALIAS
#undef FAST_IO_YYJSON_CLANG_SVE_ALIAS
#endif
#ifdef FAST_IO_YYJSON_HAS_SVE2
#undef FAST_IO_YYJSON_HAS_SVE2
#endif
#ifdef FAST_IO_YYJSON_HAS_SVE
#undef FAST_IO_YYJSON_HAS_SVE
#endif
#ifdef FAST_IO_YYJSON_HAS_SME
#undef FAST_IO_YYJSON_HAS_SME
#endif
#ifdef FAST_IO_YYJSON_MSVC_NEON
#undef FAST_IO_YYJSON_MSVC_NEON
#endif
#ifdef FAST_IO_YYJSON_NEON_HAS_QTBL1
#undef FAST_IO_YYJSON_NEON_HAS_QTBL1
#endif
#ifdef FAST_IO_YYJSON_HAS_LASX
#undef FAST_IO_YYJSON_HAS_LASX
#endif
