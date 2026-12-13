#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

#include <fast_io_core.h>

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

#if defined(__GNUC__) || defined(__clang__)
#define FAST_LD_ALWAYS_INLINE __attribute__((__always_inline__))
#elif defined(_MSC_VER)
#define FAST_LD_ALWAYS_INLINE __forceinline
#else
#define FAST_LD_ALWAYS_INLINE
#endif

namespace fast_ld::core
{

template <typename T>
[[nodiscard]] inline constexpr T bswap_int(T v) noexcept
{
	using U = ::std::make_unsigned_t<T>;
	U const u{static_cast<U>(v)};
	if constexpr (sizeof(T) == 1u)
	{
		return v;
	}
	else if constexpr (sizeof(T) == 2u)
	{
		return static_cast<T>(__builtin_bswap16(static_cast<::std::uint16_t>(u)));
	}
	else if constexpr (sizeof(T) == 4u)
	{
		return static_cast<T>(__builtin_bswap32(static_cast<::std::uint32_t>(u)));
	}
	else if constexpr (sizeof(T) == 8u)
	{
		return static_cast<T>(__builtin_bswap64(static_cast<::std::uint64_t>(u)));
	}
	else
	{
		static_assert(sizeof(T) <= 8u);
		return v;
	}
}

template <typename T, ::std::endian Endian>
[[nodiscard]] inline T read_endian(void const *p) noexcept
{
	T v;
	__builtin_memcpy(__builtin_addressof(v), p, sizeof(T));
	if constexpr (::std::endian::native != Endian)
	{
		v = bswap_int(v);
	}
	return v;
}

template <typename T, ::std::endian Endian>
inline void write_endian(void *p, T v) noexcept
{
	if constexpr (::std::endian::native != Endian)
	{
		v = bswap_int(v);
	}
	__builtin_memcpy(p, __builtin_addressof(v), sizeof(T));
}

template <typename T>
[[nodiscard]] inline T read_le(void const *p) noexcept
{
	return read_endian<T, ::std::endian::little>(p);
}

template <typename T>
[[nodiscard]] inline T read_be(void const *p) noexcept
{
	return read_endian<T, ::std::endian::big>(p);
}

template <typename T>
inline void write_le(void *p, T v) noexcept
{
	write_endian<T, ::std::endian::little>(p, v);
}

template <typename T>
inline void write_be(void *p, T v) noexcept
{
	write_endian<T, ::std::endian::big>(p, v);
}

template <typename T, bool IsBigEndian>
[[nodiscard]] inline T read_target(void const *p) noexcept
{
	return IsBigEndian ? read_be<T>(p) : read_le<T>(p);
}

template <typename T, bool IsBigEndian>
inline void write_target(void *p, T v) noexcept
{
	if constexpr (IsBigEndian)
	{
		write_be<T>(p, v);
	}
	else
	{
		write_le<T>(p, v);
	}
}

/// @brief Unaligned packed integer wrapper supporting transparent cross-endian binary format structs.
template <typename T, ::std::endian Endian>
struct unaligned_int
{
	::std::uint8_t raw[sizeof(T)]{};

	constexpr unaligned_int() noexcept = default;
	constexpr unaligned_int(T val) noexcept
	{
		using U = ::std::make_unsigned_t<T>;
		U u{static_cast<U>(val)};
		if constexpr (Endian == ::std::endian::little)
		{
			for (::std::size_t i{}; i != sizeof(T); ++i)
			{
				raw[i] = static_cast<::std::uint8_t>((u >> (i * 8u)) & 0xFFu);
			}
		}
		else
		{
			for (::std::size_t i{}; i != sizeof(T); ++i)
			{
				raw[sizeof(T) - 1u - i] = static_cast<::std::uint8_t>((u >> (i * 8u)) & 0xFFu);
			}
		}
	}

	[[nodiscard]] inline T value() const noexcept
	{
		return read_endian<T, Endian>(raw);
	}
	inline operator T() const noexcept
	{
		return value();
	}
	inline unaligned_int &operator=(T v) noexcept
	{
		write_endian<T, Endian>(raw, v);
		return *this;
	}
};

using ul16 = unaligned_int<::std::uint16_t, ::std::endian::little>;
using ul32 = unaligned_int<::std::uint32_t, ::std::endian::little>;
using ul64 = unaligned_int<::std::uint64_t, ::std::endian::little>;
using il16 = unaligned_int<::std::int16_t, ::std::endian::little>;
using il32 = unaligned_int<::std::int32_t, ::std::endian::little>;
using il64 = unaligned_int<::std::int64_t, ::std::endian::little>;

using ub16 = unaligned_int<::std::uint16_t, ::std::endian::big>;
using ub32 = unaligned_int<::std::uint32_t, ::std::endian::big>;
using ub64 = unaligned_int<::std::uint64_t, ::std::endian::big>;
using ib16 = unaligned_int<::std::int16_t, ::std::endian::big>;
using ib32 = unaligned_int<::std::int32_t, ::std::endian::big>;
using ib64 = unaligned_int<::std::int64_t, ::std::endian::big>;

[[nodiscard]] inline constexpr ::std::uint64_t align_up(::std::uint64_t val, ::std::uint64_t align) noexcept
{
	if (align <= 1u)
	{
		return val;
	}
	return (val + align - 1u) & ~(align - 1u);
}

[[nodiscard]] inline constexpr ::std::uint64_t align_down(::std::uint64_t val, ::std::uint64_t align) noexcept
{
	if (align <= 1u)
	{
		return val;
	}
	return val & ~(align - 1u);
}

template <unsigned Bits>
[[nodiscard]] inline constexpr bool check_signed_range(::std::int64_t v) noexcept
{
	if constexpr (Bits >= 64u)
	{
		return true;
	}
	else
	{
		constexpr ::std::int64_t min_v{-(::std::int64_t{1} << (Bits - 1u))};
		constexpr ::std::int64_t max_v{(::std::int64_t{1} << (Bits - 1u)) - 1};
		return v >= min_v && v <= max_v;
	}
}

template <unsigned Bits>
[[nodiscard]] inline constexpr bool check_unsigned_range(::std::uint64_t v) noexcept
{
	if constexpr (Bits >= 64u)
	{
		return true;
	}
	else
	{
		return (v >> Bits) == 0u;
	}
}

// ============================================================================
// Multi-ISA Native-Builtin SIMD Kernels
// (GCC/Clang: 100% vector_size + __builtin_ia32_* / __builtin_neon_*; MSVC: _mm*)
// ============================================================================

namespace simd
{

#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
using v16u8 [[gnu::vector_size(16), gnu::may_alias]] = unsigned char;
using v16i8 [[gnu::vector_size(16), gnu::may_alias]] = char;
using v32u8 [[gnu::vector_size(32), gnu::may_alias]] = unsigned char;
using v32i8 [[gnu::vector_size(32), gnu::may_alias]] = char;
using v64u8 [[gnu::vector_size(64), gnu::may_alias]] = unsigned char;
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__)
using v16u8 [[gnu::vector_size(16), gnu::may_alias]] = unsigned char;
using v16i8 [[gnu::vector_size(16), gnu::may_alias]] = signed char;
using v8u16 [[gnu::vector_size(16), gnu::may_alias]] = unsigned short;
using v8u8 [[gnu::vector_size(8), gnu::may_alias]] = unsigned char;
using v2u64 [[gnu::vector_size(16), gnu::may_alias]] = ::std::uint64_t;
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__loongarch_sx)
using v16u8 [[gnu::vector_size(16), gnu::may_alias]] = unsigned char;
using v2u64 [[gnu::vector_size(16), gnu::may_alias]] = ::std::uint64_t;
#endif

/// @brief 16-way SwissTable control-byte group probe returning a 16-bit bitmask where `ctrl[i] == needle`.
[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint32_t
swiss_match_group16(::std::uint8_t const *ctrl16, ::std::uint8_t needle) noexcept
{
#if (defined(__GNUC__) || defined(__clang__)) && defined(__SSE2__)
	v16i8 c;
	__builtin_memcpy(__builtin_addressof(c), ctrl16, 16u);
	auto const target{static_cast<char>(needle)};
	v16i8 const n{target, target, target, target, target, target, target, target,
				  target, target, target, target, target, target, target, target};
	v16i8 const eq = reinterpret_cast<v16i8>(c == n);
	return static_cast<::std::uint32_t>(static_cast<unsigned>(__builtin_ia32_pmovmskb128(eq)) & 0xFFFFu);
#elif defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
	__m128i const c{_mm_loadu_si128(reinterpret_cast<__m128i const *>(ctrl16))};
	__m128i const n{_mm_set1_epi8(static_cast<char>(needle))};
	return static_cast<::std::uint32_t>(_mm_movemask_epi8(_mm_cmpeq_epi8(c, n)) & 0xFFFF);
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__)
	v16u8 c;
	__builtin_memcpy(__builtin_addressof(c), ctrl16, 16u);
	v16u8 const n{needle, needle, needle, needle, needle, needle, needle, needle,
				  needle, needle, needle, needle, needle, needle, needle, needle};
	static constexpr v16u8 bit_weights{1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u,
									   1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u};
	v16u8 const masked{reinterpret_cast<v16u8>(c == n) & bit_weights};
	v8u8 const lo_vec{__builtin_shufflevector(masked, masked, 0, 1, 2, 3, 4, 5, 6, 7)};
	v8u8 const hi_vec{__builtin_shufflevector(masked, masked, 8, 9, 10, 11, 12, 13, 14, 15)};
	::std::uint32_t const lo{static_cast<::std::uint32_t>(__builtin_neon_vaddv_u8(lo_vec))};
	::std::uint32_t const hi{static_cast<::std::uint32_t>(__builtin_neon_vaddv_u8(hi_vec))};
	return lo | (hi << 8u);
#else
	// Branchless 64-bit SWAR 2x8-byte match (works on RV64, i686, PPC, s390x, m68k, Wasm!)
	::std::uint64_t const bcast{static_cast<::std::uint64_t>(needle) * 0x0101010101010101ULL};
	::std::uint64_t w0{read_le<::std::uint64_t>(ctrl16)};
	::std::uint64_t w1{read_le<::std::uint64_t>(ctrl16 + 8u)};
	::std::uint64_t const x0{w0 ^ bcast};
	::std::uint64_t const x1{w1 ^ bcast};
	::std::uint64_t const z0{(x0 - 0x0101010101010101ULL) & (~x0) & 0x8080808080808080ULL};
	::std::uint64_t const z1{(x1 - 0x0101010101010101ULL) & (~x1) & 0x8080808080808080ULL};
	::std::uint32_t const m0{static_cast<::std::uint32_t>(((z0 >> 7u) * 0x0102040810204080ULL) >> 56u) & 0xFFu};
	::std::uint32_t const m1{static_cast<::std::uint32_t>(((z1 >> 7u) * 0x0102040810204080ULL) >> 56u) & 0xFFu};
	return m0 | (m1 << 8u);
#endif
}

#if (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__) && (!defined(__BYTE_ORDER__) || (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__))
/// @brief Ultra-fast 4-instruction AArch64 NEON 4-bit-nibble SwissTable match (`cmeq` + `shrn #4` + `fmov` + `and #0x1111...`),
///        where lane `k` (`0..15`) sets bit `4*k` (`__builtin_ctzll(m) >> 2` = lane, `__builtin_popcountll(m)` = count).
[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint64_t
swiss_nibble_match_group16(::std::uint8_t const *ctrl16, ::std::uint8_t needle) noexcept
{
	v16u8 c;
	__builtin_memcpy(__builtin_addressof(c), ctrl16, 16u);
	v16u8 const n{needle, needle, needle, needle, needle, needle, needle, needle,
				  needle, needle, needle, needle, needle, needle, needle, needle};
	v8u16 const u16{reinterpret_cast<v8u16>(c == n) >> 4u};
	v8u8 const narrow{__builtin_convertvector(u16, v8u8)};
	::std::uint64_t m{};
	__builtin_memcpy(__builtin_addressof(m), __builtin_addressof(narrow), 8u);
	return m & 0x1111111111111111ULL;
}

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint64_t
swiss_nibble_highbit16(::std::uint8_t const *ctrl16) noexcept
{
	v16i8 c;
	__builtin_memcpy(__builtin_addressof(c), ctrl16, 16u);
	v8u16 const u16{reinterpret_cast<v8u16>(c < v16i8{}) >> 4u};
	v8u8 const narrow{__builtin_convertvector(u16, v8u8)};
	::std::uint64_t m{};
	__builtin_memcpy(__builtin_addressof(m), __builtin_addressof(narrow), 8u);
	return m & 0x1111111111111111ULL;
}
#endif

/// @brief Returns a 16-bit bitmask where `ctrl[i]` has its high bit set (`(ctrl[i] & 0x80) != 0`, i.e. published slot).
[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint32_t
swiss_match_highbit16(::std::uint8_t const *ctrl16) noexcept
{
#if (defined(__GNUC__) || defined(__clang__)) && defined(__SSE2__)
	v16i8 c;
	__builtin_memcpy(__builtin_addressof(c), ctrl16, 16u);
	return static_cast<::std::uint32_t>(static_cast<unsigned>(__builtin_ia32_pmovmskb128(c)) & 0xFFFFu);
#elif defined(_MSC_VER) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
	__m128i const c{_mm_loadu_si128(reinterpret_cast<__m128i const *>(ctrl16))};
	return static_cast<::std::uint32_t>(_mm_movemask_epi8(c) & 0xFFFF);
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__)
	v16i8 c;
	__builtin_memcpy(__builtin_addressof(c), ctrl16, 16u);
	static constexpr v16u8 bit_weights{1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u,
									   1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u};
	v16u8 const masked{reinterpret_cast<v16u8>(c < v16i8{}) & bit_weights};
	v8u8 const lo_vec{__builtin_shufflevector(masked, masked, 0, 1, 2, 3, 4, 5, 6, 7)};
	v8u8 const hi_vec{__builtin_shufflevector(masked, masked, 8, 9, 10, 11, 12, 13, 14, 15)};
	::std::uint32_t const lo{static_cast<::std::uint32_t>(__builtin_neon_vaddv_u8(lo_vec))};
	::std::uint32_t const hi{static_cast<::std::uint32_t>(__builtin_neon_vaddv_u8(hi_vec))};
	return lo | (hi << 8u);
#else
	::std::uint64_t const z0{read_le<::std::uint64_t>(ctrl16) & 0x8080808080808080ULL};
	::std::uint64_t const z1{read_le<::std::uint64_t>(ctrl16 + 8u) & 0x8080808080808080ULL};
	::std::uint32_t const m0{static_cast<::std::uint32_t>(((z0 >> 7u) * 0x0102040810204080ULL) >> 56u) & 0xFFu};
	::std::uint32_t const m1{static_cast<::std::uint32_t>(((z1 >> 7u) * 0x0102040810204080ULL) >> 56u) & 0xFFu};
	return m0 | (m1 << 8u);
#endif
}

/// @brief Bounded NUL-byte (`'\0'`) scanner powered directly by `fast_io::cstr_nlen` (page-safe inline AVX2/SSE2 in Release, ASan-safe in Debug).
[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::size_t
find_nul_fast(char const *p, ::std::size_t max_len) noexcept
{
	return ::fast_io::cstr_nlen(p, max_len);
}

/// @brief Fast byte-slice equality optimized for short & medium symbol suffixes (`len > 8`).
[[nodiscard]] FAST_LD_ALWAYS_INLINE inline bool
bytes_equal_fast(void const *a, void const *b, ::std::size_t n) noexcept
{
	auto const *pa{static_cast<unsigned char const *>(a)};
	auto const *pb{static_cast<unsigned char const *>(b)};
	if (n <= 8u)
	{
		if (n >= 4u)
		{
			return read_le<::std::uint32_t>(pa) == read_le<::std::uint32_t>(pb) &&
				   read_le<::std::uint32_t>(pa + n - 4u) == read_le<::std::uint32_t>(pb + n - 4u);
		}
		for (::std::size_t i{}; i != n; ++i)
		{
			if (pa[i] != pb[i])
			{
				return false;
			}
		}
		return true;
	}
	if (n <= 16u)
	{
		return read_le<::std::uint64_t>(pa) == read_le<::std::uint64_t>(pb) &&
			   read_le<::std::uint64_t>(pa + n - 8u) == read_le<::std::uint64_t>(pb + n - 8u);
	}
	return __builtin_memcmp(pa, pb, n) == 0;
}

} // namespace simd

} // namespace fast_ld::core
