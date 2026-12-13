#pragma once

#include "../details/target.h"

#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR128
#define FAST_IO_BLAKE_VECTOR

namespace fast_io::details
{

using blake_u32x4 [[gnu::vector_size(16)]] = ::std::uint32_t;

#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR256
using blake_u64x4 [[gnu::vector_size(32)]] = ::std::uint64_t;
using blake_u32x8 [[gnu::vector_size(32)]] = ::std::uint32_t;
#endif

/** @brief Routes byte-aligned rotations to the target's single shuffle instruction. */
template <unsigned Width, unsigned Count, typename V, ::std::size_t... I>
inline V blake_vector_rotate_bytes(V value, ::std::index_sequence<I...>) noexcept
{
	using bytes [[gnu::vector_size(sizeof(V))]] = ::std::uint8_t;
	auto const input{::std::bit_cast<bytes>(value)};
	return ::std::bit_cast<V>(__builtin_shufflevector(input, input,
		(I / (Width / 8u) * (Width / 8u) + (I + Count / 8u) % (Width / 8u))...));
}

/** @brief Rotates each unsigned lane independently. */
template <unsigned Width, unsigned Count, typename V>
inline V blake_vector_rotate(V value) noexcept
{
#if defined(__aarch64__) && defined(__ARM_NEON)
	if constexpr (sizeof(V) == 16u && Width == 32u && Count == 16u)
	{
		V out;
		__asm__("rev32 %0.8h, %1.8h" : "=w"(out) : "w"(value));
		return out;
	}
#endif
#if defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__)
	if constexpr (sizeof(V) < 64u && Count % 8u == 0 && ::std::endian::native == ::std::endian::little)
	{
		return blake_vector_rotate_bytes<Width, Count>(value, ::std::make_index_sequence<sizeof(V)>{});
	}
#endif
	return (value >> Count) | (value << (Width - Count));
}

/** @brief Executes the BLAKE G function on equally positioned independent words. */
template <unsigned Width, unsigned R1, unsigned R2, unsigned R3, unsigned R4, typename V>
inline void blake_vector_mix(V &a, V &b, V &c, V &d, V x, V y) noexcept
{
	a = a + b + x;
	d = blake_vector_rotate<Width, R1>(d ^ a);
	c += d;
	b = blake_vector_rotate<Width, R2>(b ^ c);
	a = a + b + y;
	d = blake_vector_rotate<Width, R3>(d ^ a);
	c += d;
	b = blake_vector_rotate<Width, R4>(b ^ c);
}

/** @brief Executes one round across independent hashes arranged by message word. */
template <unsigned Width, unsigned R1, unsigned R2, unsigned R3, unsigned R4, typename V, typename Schedule>
inline void blake_independent_round(V (&v)[16], V const (&m)[16], Schedule const &s) noexcept
{
	blake_vector_mix<Width, R1, R2, R3, R4>(v[0], v[4], v[8], v[12], m[s[0]], m[s[1]]);
	blake_vector_mix<Width, R1, R2, R3, R4>(v[1], v[5], v[9], v[13], m[s[2]], m[s[3]]);
	blake_vector_mix<Width, R1, R2, R3, R4>(v[2], v[6], v[10], v[14], m[s[4]], m[s[5]]);
	blake_vector_mix<Width, R1, R2, R3, R4>(v[3], v[7], v[11], v[15], m[s[6]], m[s[7]]);
	blake_vector_mix<Width, R1, R2, R3, R4>(v[0], v[5], v[10], v[15], m[s[8]], m[s[9]]);
	blake_vector_mix<Width, R1, R2, R3, R4>(v[1], v[6], v[11], v[12], m[s[10]], m[s[11]]);
	blake_vector_mix<Width, R1, R2, R3, R4>(v[2], v[7], v[8], v[13], m[s[12]], m[s[13]]);
	blake_vector_mix<Width, R1, R2, R3, R4>(v[3], v[4], v[9], v[14], m[s[14]], m[s[15]]);
}

/** @brief Uses four SIMD lanes for the four G calls in each half-round. */
template <unsigned Width, unsigned R1, unsigned R2, unsigned R3, unsigned R4, typename V, typename Word, typename Schedule>
inline void blake_vector_row_round(V &a, V &b, V &c, V &d, Word const (&m)[16], Schedule const &s) noexcept
{
	blake_vector_mix<Width, R1, R2, R3, R4>(a, b, c, d,
		V{m[s[0]], m[s[2]], m[s[4]], m[s[6]]}, V{m[s[1]], m[s[3]], m[s[5]], m[s[7]]});
	b = __builtin_shufflevector(b, b, 1, 2, 3, 0);
	c = __builtin_shufflevector(c, c, 2, 3, 0, 1);
	d = __builtin_shufflevector(d, d, 3, 0, 1, 2);
	blake_vector_mix<Width, R1, R2, R3, R4>(a, b, c, d,
		V{m[s[8]], m[s[10]], m[s[12]], m[s[14]]}, V{m[s[9]], m[s[11]], m[s[13]], m[s[15]]});
	b = __builtin_shufflevector(b, b, 3, 0, 1, 2);
	c = __builtin_shufflevector(c, c, 2, 3, 0, 1);
	d = __builtin_shufflevector(d, d, 1, 2, 3, 0);
}

} // namespace fast_io::details
#endif
