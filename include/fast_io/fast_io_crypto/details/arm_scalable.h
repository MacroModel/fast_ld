#pragma once

#include "target.h"

#if defined(FAST_IO_CRYPTO_ARM_SVE) || defined(FAST_IO_CRYPTO_ARM_SME)

#if defined(FAST_IO_CRYPTO_ARM_SME) && defined(FAST_IO_CRYPTO_ARM_SVE)
#define FAST_IO_CRYPTO_ARM_VECTOR_MODE __arm_streaming_compatible
#elif defined(FAST_IO_CRYPTO_ARM_SME)
#define FAST_IO_CRYPTO_ARM_VECTOR_MODE __arm_streaming
#else
#define FAST_IO_CRYPTO_ARM_VECTOR_MODE
#endif

namespace fast_io::details
{

using arm_crypto_words = __SVUint32_t;
using arm_crypto_mask = __SVBool_t;

inline constexpr ::std::size_t arm_crypto_max_lanes{2048u / 32u};

/** @brief Accepts a vector length only when a complete register fits the configured limit. */
inline constexpr bool arm_crypto_lanes_allowed(::std::size_t lanes) noexcept
{
	if constexpr (FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS == 2048)
	{
		// Architectural VL and SVL are both bounded by 2048 bits.
		return true;
	}
	return lanes <= FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS / 32u;
}

/** @brief Counts 32-bit lanes in the current vector mode without caching the thread's vector length. */
[[gnu::always_inline]] inline ::std::size_t arm_crypto_lanes() noexcept FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	::std::size_t lanes;
	__asm__ volatile("cntw %0" : "=r"(lanes));
	return lanes;
}

#ifdef FAST_IO_CRYPTO_ARM_SME
/** @brief Reads the streaming vector length before deciding whether to enter streaming mode. */
inline ::std::size_t arm_crypto_streaming_lanes() noexcept
{
	::std::size_t bytes;
	__asm__ volatile("rdsvl %0, #1" : "=r"(bytes));
	return bytes / sizeof(::std::uint32_t);
}
#endif

/** @brief Constructs the full-word predicate used for complete vector batches. */
[[gnu::always_inline]] inline arm_crypto_mask arm_crypto_all() noexcept FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	arm_crypto_mask p;
	__asm__("ptrue %0.s" : "=Upl"(p));
	return p;
}

/** @brief Broadcasts one word from a fixed, public offset. */
[[gnu::always_inline]] inline arm_crypto_words arm_crypto_broadcast(::std::uint32_t word) noexcept
	FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	arm_crypto_words out;
	__asm__("mov %0.s, %w1" : "=w"(out) : "r"(word));
	return out;
}

/** @brief Loads and broadcasts a naturally aligned scalar key or state word. */
[[gnu::always_inline]] inline arm_crypto_words arm_crypto_broadcast_load(::std::uint32_t const *word,
	arm_crypto_mask all) noexcept FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	arm_crypto_words out;
	__asm__("ld1rw {%0.s}, %1/z, [%2]" : "=w"(out) : "Upl"(all), "r"(word), "m"(*word));
	return out;
}

/** @brief Forms consecutive counters or a public byte offset per lane. */
template <unsigned Step>
[[gnu::always_inline]] inline arm_crypto_words arm_crypto_index(::std::uint32_t start) noexcept
	FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	arm_crypto_words out;
	__asm__("index %0.s, %w1, #%c2" : "=w"(out) : "r"(start), "i"(Step));
	return out;
}

/** @brief Adds modulo 2^32 independently in each active register lane. */
[[gnu::always_inline]] inline arm_crypto_words arm_crypto_add(arm_crypto_words a, arm_crypto_words b) noexcept
	FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	arm_crypto_words out;
	__asm__("add %0.s, %1.s, %2.s" : "=w"(out) : "w"(a), "w"(b));
	return out;
}

/** @brief XORs complete words using the bitwise SVE register operation. */
[[gnu::always_inline]] inline arm_crypto_words arm_crypto_xor(arm_crypto_words a, arm_crypto_words b) noexcept
	FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	arm_crypto_words out;
	__asm__("eor %0.d, %1.d, %2.d" : "=w"(out) : "w"(a), "w"(b));
	return out;
}

/** @brief Combines XOR and right rotation when XAR is available in the active mode. */
template <unsigned Right, bool Fused>
[[gnu::always_inline]] inline arm_crypto_words arm_crypto_xor_ror(arm_crypto_words a,
	arm_crypto_words b, arm_crypto_mask all) noexcept FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	static_assert(0 < Right && Right < 32u);
	if constexpr (Fused)
	{
		__asm__("xar %0.s, %0.s, %1.s, #%c2" : "+w"(a) : "w"(b), "i"(Right));
		return a;
	}
	auto const bits{arm_crypto_xor(a, b)};
	arm_crypto_words out;
	if constexpr (Right == 16u)
	{
		__asm__("revh %0.s, %1/m, %2.s" : "=w"(out) : "Upl"(all), "w"(bits));
	}
	else if constexpr (Right == 8u || Right == 24u)
	{
		// Each successive word advances all four indices by four. The highest
		// index is 255 at the architectural maximum of 256 bytes per register.
		constexpr ::std::uint32_t first{Right == 8u ? 0x00030201u : 0x02010003u};
		constexpr ::std::uint32_t stride{0x04040404u};
		arm_crypto_words indices;
		__asm__("index %0.s, %w1, %w2" : "=w"(indices) : "r"(first), "r"(stride));
		__asm__("tbl %0.b, {%1.b}, %2.b" : "=w"(out) : "w"(bits), "w"(indices));
	}
	else
	{
		arm_crypto_words high, low;
		__asm__("lsl %0.s, %1.s, #%c2" : "=w"(high) : "w"(bits), "i"(32u - Right));
		__asm__("lsr %0.s, %1.s, #%c2" : "=w"(low) : "w"(bits), "i"(Right));
		__asm__("orr %0.d, %1.d, %2.d" : "=w"(out) : "w"(high), "w"(low));
	}
	return out;
}

/** @brief Interleaves the lower or upper half of two registers by words or word pairs. */
template <bool High, bool Pair>
[[gnu::always_inline]] inline arm_crypto_words arm_crypto_zip(arm_crypto_words a, arm_crypto_words b) noexcept
	FAST_IO_CRYPTO_ARM_VECTOR_MODE
{
	arm_crypto_words out;
	if constexpr (Pair)
	{
		if constexpr (High) { __asm__("zip2 %0.d, %1.d, %2.d" : "=w"(out) : "w"(a), "w"(b)); }
		else { __asm__("zip1 %0.d, %1.d, %2.d" : "=w"(out) : "w"(a), "w"(b)); }
	}
	else
	{
		if constexpr (High) { __asm__("zip2 %0.s, %1.s, %2.s" : "=w"(out) : "w"(a), "w"(b)); }
		else { __asm__("zip1 %0.s, %1.s, %2.s" : "=w"(out) : "w"(a), "w"(b)); }
	}
	return out;
}

} // namespace fast_io::details
#endif
