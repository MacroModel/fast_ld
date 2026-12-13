#pragma once

#if defined(_MSC_VER) && !defined(__clang__)
#if defined(_M_X64) || defined(_M_IX86)
#include <intrin.h>
#elif defined(_M_ARM64)
#include <arm_neon.h>
#endif
#endif

namespace fast_io
{

namespace details
{

template <::std::integral char_type>
inline constexpr ::std::size_t dummy_cstr_len(char_type const *cstr) noexcept
{
	::std::size_t n{};
	for (; *cstr; ++cstr)
	{
		++n;
	}
	return n;
}

template <::std::integral char_type>
inline constexpr ::std::size_t dummy_cstr_nlen(char_type const *cstr, ::std::size_t maxn) noexcept
{
	::std::size_t n{};
	for (; n != maxn && cstr[n]; ++n)
		;
	return n;
}

#if !defined(__SANITIZE_ADDRESS__)
#if defined(__has_feature)
#if !__has_feature(address_sanitizer)
#define FAST_IO_CSTR_NLEN_ALLOW_PAGE_SIMD 1
#endif
#else
#define FAST_IO_CSTR_NLEN_ALLOW_PAGE_SIMD 1
#endif
#endif

#if defined(FAST_IO_CSTR_NLEN_ALLOW_PAGE_SIMD)
inline ::std::size_t cstr_nlen_page_simd_multi_isa(char const *p, ::std::size_t max_len) noexcept
{
	if (max_len == 0u) [[unlikely]]
	{
		return 0u;
	}
#if (defined(__GNUC__) || defined(__clang__)) && defined(__AVX512BW__) && !defined(__AVX10_1_256__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_cmpb512_mask)
	// Tier 1: 512-bit AVX-512BW / AVX10.1 / AVX10.2 (64 bytes per iteration, 4096 % 64 == 0 page-safe!)
	using v64i8 [[gnu::vector_size(64), gnu::may_alias]] = char;
	auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
	::std::size_t const mis{static_cast<::std::size_t>(addr & 63u)};
	auto const *aligned{reinterpret_cast<char const *>(addr & ~static_cast<::std::uintptr_t>(63u))};
	constexpr v64i8 zero{};
	v64i8 v;
	__builtin_memcpy(__builtin_addressof(v), aligned, 64u);
	::std::uint_least64_t m{
		static_cast<::std::uint_least64_t>(__builtin_ia32_cmpb512_mask(v, zero, 0, static_cast<unsigned long long>(-1))) >> mis};
	if (m != 0ULL) [[likely]]
	{
		::std::size_t const pos{static_cast<::std::size_t>(__builtin_ctzll(m))};
		return pos < max_len ? pos : max_len;
	}
	::std::size_t scanned{64u - mis};
	if (scanned >= max_len)
	{
		return max_len;
	}
	aligned += 64u;
	while (scanned < max_len)
	{
		__builtin_memcpy(__builtin_addressof(v), aligned, 64u);
		m = static_cast<::std::uint_least64_t>(__builtin_ia32_cmpb512_mask(v, zero, 0, static_cast<unsigned long long>(-1)));
		if (m != 0ULL)
		{
			::std::size_t const pos{scanned + static_cast<::std::size_t>(__builtin_ctzll(m))};
			return pos < max_len ? pos : max_len;
		}
		scanned += 64u;
		aligned += 64u;
	}
	return max_len;
#elif defined(_MSC_VER) && !defined(__clang__) && defined(__AVX512BW__)
	auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
	::std::size_t const mis{static_cast<::std::size_t>(addr & 63u)};
	auto const *aligned{reinterpret_cast<char const *>(addr & ~static_cast<::std::uintptr_t>(63u))};
	__m512i const zero{_mm512_setzero_si512()};
	unsigned long long m{static_cast<unsigned long long>(_mm512_cmpeq_epi8_mask(_mm512_load_si512(aligned), zero)) >> mis};
	unsigned long idx{};
	if (_BitScanForward64(__builtin_addressof(idx), m))
	{
		::std::size_t const pos{static_cast<::std::size_t>(idx)};
		return pos < max_len ? pos : max_len;
	}
	::std::size_t scanned{64u - mis};
	aligned += 64u;
	while (scanned < max_len)
	{
		m = static_cast<unsigned long long>(_mm512_cmpeq_epi8_mask(_mm512_load_si512(aligned), zero));
		if (_BitScanForward64(__builtin_addressof(idx), m))
		{
			::std::size_t const pos{scanned + static_cast<::std::size_t>(idx)};
			return pos < max_len ? pos : max_len;
		}
		scanned += 64u;
		aligned += 64u;
	}
	return max_len;
#elif (defined(__GNUC__) || defined(__clang__)) && ((defined(__AVX512VL__) && defined(__AVX512BW__)) || defined(__AVX2__))
	// Tier 2: 256-bit AVX10.1-256 / AVX-512VL+BW / AVX2 (32 bytes per iteration, 4096 % 32 == 0 page-safe!)
	using v32i8 [[gnu::vector_size(32), gnu::may_alias]] = char;
	auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
	::std::size_t const mis{static_cast<::std::size_t>(addr & 31u)};
	auto const *aligned{reinterpret_cast<char const *>(addr & ~static_cast<::std::uintptr_t>(31u))};
	constexpr v32i8 zero{};
	auto mask32 = [&](v32i8 const &vec) noexcept -> ::std::uint_least32_t {
#if defined(__AVX512VL__) && defined(__AVX512BW__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_cmpb256_mask)
		return static_cast<::std::uint_least32_t>(static_cast<unsigned int>(__builtin_ia32_cmpb256_mask(vec, zero, 0, static_cast<unsigned int>(-1))));
#else
		return static_cast<::std::uint_least32_t>(static_cast<unsigned int>(__builtin_ia32_pmovmskb256(vec == zero)));
#endif
	};
	v32i8 v;
	__builtin_memcpy(__builtin_addressof(v), aligned, 32u);
	::std::uint_least32_t m{mask32(v) >> mis};
	if (m != 0u) [[likely]]
	{
		::std::size_t const pos{static_cast<::std::size_t>(__builtin_ctz(m))};
		return pos < max_len ? pos : max_len;
	}
	::std::size_t scanned{32u - mis};
	if (scanned >= max_len)
	{
		return max_len;
	}
	aligned += 32u;
	while (scanned < max_len)
	{
		__builtin_memcpy(__builtin_addressof(v), aligned, 32u);
		m = mask32(v);
		if (m != 0u)
		{
			::std::size_t const pos{scanned + static_cast<::std::size_t>(__builtin_ctz(m))};
			return pos < max_len ? pos : max_len;
		}
		scanned += 32u;
		aligned += 32u;
	}
	return max_len;
#elif defined(_MSC_VER) && !defined(__clang__) && defined(__AVX2__)
	auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
	::std::size_t const mis{static_cast<::std::size_t>(addr & 31u)};
	auto const *aligned{reinterpret_cast<char const *>(addr & ~static_cast<::std::uintptr_t>(31u))};
	__m256i const zero{_mm256_setzero_si256()};
	unsigned int m{static_cast<unsigned int>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_load_si256(reinterpret_cast<__m256i const *>(aligned)), zero))) >> mis};
	unsigned long idx{};
	if (_BitScanForward(__builtin_addressof(idx), m))
	{
		::std::size_t const pos{static_cast<::std::size_t>(idx)};
		return pos < max_len ? pos : max_len;
	}
	::std::size_t scanned{32u - mis};
	aligned += 32u;
	while (scanned < max_len)
	{
		m = static_cast<unsigned int>(_mm256_movemask_epi8(_mm256_cmpeq_epi8(_mm256_load_si256(reinterpret_cast<__m256i const *>(aligned)), zero)));
		if (_BitScanForward(__builtin_addressof(idx), m))
		{
			::std::size_t const pos{scanned + static_cast<::std::size_t>(idx)};
			return pos < max_len ? pos : max_len;
		}
		scanned += 32u;
		aligned += 32u;
	}
	return max_len;
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__SSE2__)
	// Tier 3: 128-bit SSE4.2 / SSE4.1 / SSSE3 / SSE2 (16 bytes per iteration, 4096 % 16 == 0 page-safe!)
	using v16i8 [[gnu::vector_size(16), gnu::may_alias]] = char;
	auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
	::std::size_t const mis{static_cast<::std::size_t>(addr & 15u)};
	auto const *aligned{reinterpret_cast<char const *>(addr & ~static_cast<::std::uintptr_t>(15u))};
	constexpr v16i8 zero{};
	v16i8 v;
	__builtin_memcpy(__builtin_addressof(v), aligned, 16u);
	::std::uint_least32_t m{(static_cast<::std::uint_least32_t>(static_cast<unsigned int>(__builtin_ia32_pmovmskb128(v == zero))) & 0xFFFFu) >> mis};
	if (m != 0u) [[likely]]
	{
		::std::size_t const pos{static_cast<::std::size_t>(__builtin_ctz(m))};
		return pos < max_len ? pos : max_len;
	}
	::std::size_t scanned{16u - mis};
	if (scanned >= max_len)
	{
		return max_len;
	}
	aligned += 16u;
	while (scanned < max_len)
	{
		__builtin_memcpy(__builtin_addressof(v), aligned, 16u);
		m = static_cast<::std::uint_least32_t>(static_cast<unsigned int>(__builtin_ia32_pmovmskb128(v == zero))) & 0xFFFFu;
		if (m != 0u)
		{
			::std::size_t const pos{scanned + static_cast<::std::size_t>(__builtin_ctz(m))};
			return pos < max_len ? pos : max_len;
		}
		scanned += 16u;
		aligned += 16u;
	}
	return max_len;
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
	auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
	::std::size_t const mis{static_cast<::std::size_t>(addr & 15u)};
	auto const *aligned{reinterpret_cast<char const *>(addr & ~static_cast<::std::uintptr_t>(15u))};
	__m128i const zero{_mm_setzero_si128()};
	unsigned int m{(static_cast<unsigned int>(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_load_si128(reinterpret_cast<__m128i const *>(aligned)), zero))) & 0xFFFFu) >> mis};
	unsigned long idx{};
	if (_BitScanForward(__builtin_addressof(idx), m))
	{
		::std::size_t const pos{static_cast<::std::size_t>(idx)};
		return pos < max_len ? pos : max_len;
	}
	::std::size_t scanned{16u - mis};
	aligned += 16u;
	while (scanned < max_len)
	{
		m = static_cast<unsigned int>(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_load_si128(reinterpret_cast<__m128i const *>(aligned)), zero))) & 0xFFFFu;
		if (_BitScanForward(__builtin_addressof(idx), m))
		{
			::std::size_t const pos{scanned + static_cast<::std::size_t>(idx)};
			return pos < max_len ? pos : max_len;
		}
		scanned += 16u;
		aligned += 16u;
	}
	return max_len;
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) && \
	(defined(__aarch64__) || defined(__ARM_NEON) || defined(__loongarch_sx) || defined(__wasm_simd128__) || defined(__VSX__))
	// Tier 4: 128-bit AArch64 NEON / ARM32 NEON / LoongArch LSX / PowerLE VSX / Wasm SIMD128
	//         Lowers `(u16 >> 4) -> v8u8` directly to `cmeq` + `shrn v0.8b, v0.8h, #4` + `fmov x0, d0`!
	using v16u8 [[gnu::vector_size(16), gnu::may_alias]] = unsigned char;
	using v8u16 [[gnu::vector_size(16), gnu::may_alias]] = unsigned short;
	using v8u8 [[gnu::vector_size(8), gnu::may_alias]] = unsigned char;
	auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
	::std::size_t const mis{static_cast<::std::size_t>(addr & 15u)};
	auto const *aligned{reinterpret_cast<char const *>(addr & ~static_cast<::std::uintptr_t>(15u))};
	constexpr v16u8 zero{};
	auto nibble_mask16 = [&](char const *src) noexcept -> ::std::uint_least64_t {
		v16u8 v;
		__builtin_memcpy(__builtin_addressof(v), src, 16u);
		v8u16 const u16{reinterpret_cast<v8u16>(v == zero) >> 4u};
		v8u8 const narrow{__builtin_convertvector(u16, v8u8)};
		::std::uint_least64_t mask64{};
		__builtin_memcpy(__builtin_addressof(mask64), __builtin_addressof(narrow), 8u);
		return mask64;
	};
	::std::uint_least64_t m{nibble_mask16(aligned) >> (mis * 4u)};
	if (m != 0ULL) [[likely]]
	{
		::std::size_t const pos{static_cast<::std::size_t>(__builtin_ctzll(m) >> 2u)};
		return pos < max_len ? pos : max_len;
	}
	::std::size_t scanned{16u - mis};
	if (scanned >= max_len)
	{
		return max_len;
	}
	aligned += 16u;
	while (scanned < max_len)
	{
		m = nibble_mask16(aligned);
		if (m != 0ULL)
		{
			::std::size_t const pos{scanned + static_cast<::std::size_t>(__builtin_ctzll(m) >> 2u)};
			return pos < max_len ? pos : max_len;
		}
		scanned += 16u;
		aligned += 16u;
	}
	return max_len;
#elif defined(_MSC_VER) && !defined(__clang__) && defined(_M_ARM64)
	auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
	::std::size_t const mis{static_cast<::std::size_t>(addr & 15u)};
	auto const *aligned{reinterpret_cast<::std::uint8_t const *>(addr & ~static_cast<::std::uintptr_t>(15u))};
	auto nibble_mask16 = [](::std::uint8_t const *src) noexcept -> unsigned long long {
		uint8x16_t const eq{vceqq_u8(vld1q_u8(src), vdupq_n_u8(0u))};
		uint8x8_t const narrow{vshrn_n_u16(vreinterpretq_u16_u8(eq), 4)};
		return vget_lane_u64(vreinterpret_u64_u8(narrow), 0);
	};
	unsigned long long m{nibble_mask16(aligned) >> (mis * 4u)};
	unsigned long idx{};
	if (_BitScanForward64(__builtin_addressof(idx), m))
	{
		::std::size_t const pos{static_cast<::std::size_t>(idx >> 2u)};
		return pos < max_len ? pos : max_len;
	}
	::std::size_t scanned{16u - mis};
	aligned += 16u;
	while (scanned < max_len)
	{
		m = nibble_mask16(aligned);
		if (_BitScanForward64(__builtin_addressof(idx), m))
		{
			::std::size_t const pos{scanned + static_cast<::std::size_t>(idx >> 2u)};
			return pos < max_len ? pos : max_len;
		}
		scanned += 16u;
		aligned += 16u;
	}
	return max_len;
#elif FAST_IO_HAS_BUILTIN(__builtin_strnlen)
	return __builtin_strnlen(p, max_len);
#else
	return dummy_cstr_nlen(p, max_len);
#endif
}
#endif

} // namespace details

template <::std::integral char_type>
inline constexpr ::std::size_t cstr_len(char_type const *cstr) noexcept
{
	if (__builtin_is_constant_evaluated())
	{
		return details::dummy_cstr_len(cstr);
	}
	else
	{
		if constexpr (::std::same_as<char_type, char>)
		{
#if FAST_IO_HAS_BUILTIN(__builtin_strlen)
			return __builtin_strlen(cstr);
#else
			return ::std::strlen(cstr);
#endif
		}
		else
		{
			return details::dummy_cstr_len(cstr);
		}
	}
}

template <::std::integral char_type>
inline constexpr ::std::size_t cstr_nlen(char_type const *cstr, ::std::size_t n) noexcept
{
	if (__builtin_is_constant_evaluated())
	{
		return details::dummy_cstr_nlen(cstr, n);
	}
	else
	{
		if constexpr (::std::same_as<char_type, char>)
		{
#if defined(FAST_IO_CSTR_NLEN_ALLOW_PAGE_SIMD)
			return details::cstr_nlen_page_simd_multi_isa(cstr, n);
#elif FAST_IO_HAS_BUILTIN(__builtin_strnlen)
			return __builtin_strnlen(cstr, n);
#else
			return details::dummy_cstr_nlen(cstr, n);
#endif
		}
		else
		{
			return details::dummy_cstr_nlen(cstr, n);
		}
	}
}

} // namespace fast_io
