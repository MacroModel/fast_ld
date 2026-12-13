#pragma once

#include "../details/arm_scalable.h"

namespace fast_io::details::aes
{

using arm_aes_block [[gnu::vector_size(16)]] = ::std::uint64_t;

/** @brief Loads a full block without imposing alignment on the schedule or caller storage. */
inline arm_aes_block load_arm_aes_block(void const *p) noexcept
{
	arm_aes_block value;
	__builtin_memcpy(&value, p, sizeof(value));
	return value;
}

/** @brief Applies InvMixColumns to a state or intermediate round key. */
inline arm_aes_block arm_aes_inverse_mix(arm_aes_block value) noexcept
{
	arm_aes_block out;
	__asm__("aesimc %0.16b, %1.16b" : "=w"(out) : "w"(value));
	return out;
}

/**
 * @brief Applies the keyed substitute and row shift, optionally followed by a column mix.
 * @details AESE and AESD XOR the key before nonlinear substitution. This differs
 * from AESENC and AESDEC, so the full block schedule calls these rounds in its
 * own order. Operands and results stay in vector registers.
 */
template <bool Inverse, bool Mix>
inline arm_aes_block arm_aes_round(arm_aes_block value, arm_aes_block key) noexcept
{
	if constexpr (Inverse)
	{
		__asm__("aesd %0.16b, %1.16b" : "+w"(value) : "w"(key));
		if constexpr (Mix) { value = arm_aes_inverse_mix(value); }
	}
	else
	{
		__asm__("aese %0.16b, %1.16b" : "+w"(value) : "w"(key));
		if constexpr (Mix) { __asm__("aesmc %0.16b, %0.16b" : "+w"(value)); }
	}
	return value;
}

/**
 * @brief Calculates SubWord with hardware substitution and no secret-indexed table.
 * @details Four identical columns are invariant under ShiftRows. AESE with a
 * zero round key substitutes the four bytes of the input independently.
 */
inline ::std::uint_least32_t arm_aes_sub_word(::std::uint_least32_t word) noexcept
{
	auto const both{static_cast<::std::uint64_t>(word) | (static_cast<::std::uint64_t>(word) << 32u)};
	return static_cast<::std::uint_least32_t>(
		arm_aes_round<false, false>(arm_aes_block{both, both}, arm_aes_block{})[0]);
}

/**
 * @brief Transforms independent AES states under the canonical FIPS 197 schedule.
 * @details Encryption mixes each state after its pre-substitution key XOR.
 * For decryption, InvMixColumns is linear, so each intermediate key can be
 * transformed independently and supplied to the following AESD. The outside
 * keys are used unchanged. Key indices depend on the public round number.
 */
template <::std::size_t Rounds, bool Inverse, ::std::size_t Lanes>
inline void arm_aes_permute(::std::uint_least8_t const *keys, arm_aes_block (&states)[Lanes]) noexcept
{
	if constexpr (Inverse)
	{
		auto const initial{load_arm_aes_block(keys + 16u * Rounds)};
		for (auto &state : states) { state = arm_aes_round<true, true>(state, initial); }
		for (::std::size_t r{Rounds - 1u}; r > 1u; --r)
		{
			auto const key{arm_aes_inverse_mix(load_arm_aes_block(keys + 16u * r))};
			for (auto &state : states) { state = arm_aes_round<true, true>(state, key); }
		}
		auto const penultimate{arm_aes_inverse_mix(load_arm_aes_block(keys + 16u))};
		auto const final{load_arm_aes_block(keys)};
		for (auto &state : states) { state = arm_aes_round<true, false>(state, penultimate) ^ final; }
	}
	else
	{
		for (::std::size_t r{}; r != Rounds - 1u; ++r)
		{
			auto const key{load_arm_aes_block(keys + 16u * r)};
			for (auto &state : states) { state = arm_aes_round<false, true>(state, key); }
		}
		auto const penultimate{load_arm_aes_block(keys + 16u * (Rounds - 1u))};
		auto const final{load_arm_aes_block(keys + 16u * Rounds)};
		for (auto &state : states) { state = arm_aes_round<false, false>(state, penultimate) ^ final; }
	}
}

/** @brief Transforms one complete group, including exact in-place source and destination. */
template <::std::size_t Rounds, bool Inverse, ::std::size_t Lanes>
inline void arm_aes_group(::std::uint_least8_t const *keys, ::std::byte const *from, ::std::byte *to) noexcept
{
	arm_aes_block states[Lanes];
	for (::std::size_t i{}; i != Lanes; ++i) { states[i] = load_arm_aes_block(from + 16u * i); }
	arm_aes_permute<Rounds, Inverse>(keys, states);
	for (::std::size_t i{}; i != Lanes; ++i) { __builtin_memcpy(to + 16u * i, &states[i], 16u); }
}

#if defined(FAST_IO_CRYPTO_ARM_SVE) && defined(__ARM_FEATURE_SVE2_AES)
/**
 * @brief Scalable Armv9 SVE2-AES 4-vector pipelined ECB block transform.
 * @details Uses `ld1rqb` to broadcast each 128-bit round key across all quadword lanes of a scalable Z register.
 */
template <::std::size_t Rounds, bool Inverse>
[[gnu::noinline]] inline ::std::size_t arm_sve2_aes_blocks(::std::uint_least8_t const *keys,
	::std::byte const *from, ::std::size_t blocks, ::std::byte *to, ::std::size_t vl_bytes) noexcept
{
	auto const vec_blocks{vl_bytes / 16u};
	auto const batch_blocks{4u * vec_blocks};
	if (blocks < batch_blocks) { return 0; }
	__SVBool_t p_all;
	__asm__("ptrue %0.b" : "=Upl"(p_all));
	::std::size_t done{};
	for (; blocks >= batch_blocks; blocks -= batch_blocks, done += batch_blocks, from += 4u * vl_bytes, to += 4u * vl_bytes)
	{
		__SVUint8_t s0, s1, s2, s3, rk;
		__asm__ volatile(
			"ld1b {%0.b}, %4/z, [%5, #0, mul vl]\n\t"
			"ld1b {%1.b}, %4/z, [%5, #1, mul vl]\n\t"
			"ld1b {%2.b}, %4/z, [%5, #2, mul vl]\n\t"
			"ld1b {%3.b}, %4/z, [%5, #3, mul vl]"
			: "=&w"(s0), "=&w"(s1), "=&w"(s2), "=&w"(s3)
			: "Upl"(p_all), "r"(from)
			: "memory");
		if constexpr (Inverse)
		{
			__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(rk) : "Upl"(p_all), "r"(keys + 16u * Rounds), "m"(*(keys + 16u * Rounds)));
			__asm__(
				"aesd %0.b, %0.b, %4.b\n\taesimc %0.b, %0.b\n\t"
				"aesd %1.b, %1.b, %4.b\n\taesimc %1.b, %1.b\n\t"
				"aesd %2.b, %2.b, %4.b\n\taesimc %2.b, %2.b\n\t"
				"aesd %3.b, %3.b, %4.b\n\taesimc %3.b, %3.b"
				: "+&w"(s0), "+&w"(s1), "+&w"(s2), "+&w"(s3) : "w"(rk));
			for (::std::size_t r{Rounds - 1u}; r > 1u; --r)
			{
				auto const mixed_k{arm_aes_inverse_mix(load_arm_aes_block(keys + 16u * r))};
				__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(rk) : "Upl"(p_all), "r"(&mixed_k), "m"(mixed_k));
				__asm__(
					"aesd %0.b, %0.b, %4.b\n\taesimc %0.b, %0.b\n\t"
					"aesd %1.b, %1.b, %4.b\n\taesimc %1.b, %1.b\n\t"
					"aesd %2.b, %2.b, %4.b\n\taesimc %2.b, %2.b\n\t"
					"aesd %3.b, %3.b, %4.b\n\taesimc %3.b, %3.b"
					: "+&w"(s0), "+&w"(s1), "+&w"(s2), "+&w"(s3) : "w"(rk));
			}
			auto const penult_k{arm_aes_inverse_mix(load_arm_aes_block(keys + 16u))};
			__SVUint8_t fk;
			__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(rk) : "Upl"(p_all), "r"(&penult_k), "m"(penult_k));
			__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(fk) : "Upl"(p_all), "r"(keys), "m"(*keys));
			__asm__(
				"aesd %0.b, %0.b, %4.b\n\teor %0.d, %0.d, %5.d\n\t"
				"aesd %1.b, %1.b, %4.b\n\teor %1.d, %1.d, %5.d\n\t"
				"aesd %2.b, %2.b, %4.b\n\teor %2.d, %2.d, %5.d\n\t"
				"aesd %3.b, %3.b, %4.b\n\teor %3.d, %3.d, %5.d"
				: "+&w"(s0), "+&w"(s1), "+&w"(s2), "+&w"(s3) : "w"(rk), "w"(fk));
		}
		else
		{
			for (::std::size_t r{}; r != Rounds - 1u; ++r)
			{
				__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(rk) : "Upl"(p_all), "r"(keys + 16u * r), "m"(*(keys + 16u * r)));
				__asm__(
					"aese %0.b, %0.b, %4.b\n\taesmc %0.b, %0.b\n\t"
					"aese %1.b, %1.b, %4.b\n\taesmc %1.b, %1.b\n\t"
					"aese %2.b, %2.b, %4.b\n\taesmc %2.b, %2.b\n\t"
					"aese %3.b, %3.b, %4.b\n\taesmc %3.b, %3.b"
					: "+&w"(s0), "+&w"(s1), "+&w"(s2), "+&w"(s3) : "w"(rk));
			}
			__SVUint8_t fk;
			__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(rk) : "Upl"(p_all), "r"(keys + 16u * (Rounds - 1u)), "m"(*(keys + 16u * (Rounds - 1u))));
			__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(fk) : "Upl"(p_all), "r"(keys + 16u * Rounds), "m"(*(keys + 16u * Rounds)));
			__asm__(
				"aese %0.b, %0.b, %4.b\n\teor %0.d, %0.d, %5.d\n\t"
				"aese %1.b, %1.b, %4.b\n\teor %1.d, %1.d, %5.d\n\t"
				"aese %2.b, %2.b, %4.b\n\teor %2.d, %2.d, %5.d\n\t"
				"aese %3.b, %3.b, %4.b\n\teor %3.d, %3.d, %5.d"
				: "+&w"(s0), "+&w"(s1), "+&w"(s2), "+&w"(s3) : "w"(rk), "w"(fk));
		}
		__asm__ volatile(
			"st1b {%0.b}, %4, [%5, #0, mul vl]\n\t"
			"st1b {%1.b}, %4, [%5, #1, mul vl]\n\t"
			"st1b {%2.b}, %4, [%5, #2, mul vl]\n\t"
			"st1b {%3.b}, %4, [%5, #3, mul vl]"
			:
			: "w"(s0), "w"(s1), "w"(s2), "w"(s3), "Upl"(p_all), "r"(to)
			: "memory");
	}
	return done;
}

/**
 * @brief Scalable Armv9 SVE2-AES 4-vector pipelined CTR transform across arbitrary SVE vector lengths (128..2048 bits).
 */
template <::std::size_t Rounds>
[[gnu::noinline]] inline ::std::size_t arm_sve2_aes_ctr_bulk(::std::uint_least8_t const *keys,
	::std::uint64_t high, ::std::uint64_t &low, ::std::byte const *&source, ::std::byte *&destination,
	::std::size_t blocks, ::std::size_t vl_bytes) noexcept
{
	auto const vec_blocks{vl_bytes / 16u};
	auto const batch_blocks{4u * vec_blocks};
	if (blocks < batch_blocks) { return 0; }
	__SVBool_t p_all, p_d;
	__asm__("ptrue %0.b\n\tptrue %1.d" : "=&Upl"(p_all), "=Upl"(p_d));
	__SVUint64_t z_high, z_qoff;
	__asm__(
		"mov %0.d, %2\n\t"
		"index %1.d, #0, #1\n\t"
		"lsr %1.d, %1.d, #1"
		: "=&w"(z_high), "=&w"(z_qoff)
		: "r"(high));

	auto make_ctr_vec = [&](::std::uint64_t base_low) noexcept -> __SVUint8_t {
		__SVUint8_t out;
		__SVUint64_t tmp;
		__asm__(
			"mov %1.d, %3\n\t"
			"add %1.d, %1.d, %4.d\n\t"
			"revb %1.d, %2/m, %1.d\n\t"
			"trn1 %0.d, %5.d, %1.d"
			: "=&w"(out), "=&w"(tmp)
			: "Upl"(p_d), "r"(base_low), "w"(z_qoff), "w"(z_high));
		return out;
	};

	::std::size_t done_bytes{};
	auto const batch_bytes{4u * vl_bytes};
	for (; blocks >= batch_blocks; blocks -= batch_blocks, low += batch_blocks,
		source += batch_bytes, destination += batch_bytes, done_bytes += batch_bytes)
	{
		__SVUint8_t s0{make_ctr_vec(low)};
		__SVUint8_t s1{make_ctr_vec(low + vec_blocks)};
		__SVUint8_t s2{make_ctr_vec(low + 2u * vec_blocks)};
		__SVUint8_t s3{make_ctr_vec(low + 3u * vec_blocks)};
		__SVUint8_t rk;
		for (::std::size_t r{}; r != Rounds - 1u; ++r)
		{
			__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(rk) : "Upl"(p_all), "r"(keys + 16u * r), "m"(*(keys + 16u * r)));
			__asm__(
				"aese %0.b, %0.b, %4.b\n\taesmc %0.b, %0.b\n\t"
				"aese %1.b, %1.b, %4.b\n\taesmc %1.b, %1.b\n\t"
				"aese %2.b, %2.b, %4.b\n\taesmc %2.b, %2.b\n\t"
				"aese %3.b, %3.b, %4.b\n\taesmc %3.b, %3.b"
				: "+&w"(s0), "+&w"(s1), "+&w"(s2), "+&w"(s3) : "w"(rk));
		}
		__SVUint8_t fk, m0, m1, m2, m3;
		__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(rk) : "Upl"(p_all), "r"(keys + 16u * (Rounds - 1u)), "m"(*(keys + 16u * (Rounds - 1u))));
		__asm__("ld1rqb {%0.b}, %1/z, [%2]" : "=w"(fk) : "Upl"(p_all), "r"(keys + 16u * Rounds), "m"(*(keys + 16u * Rounds)));
		__asm__ volatile(
			"ld1b {%4.b}, %8/z, [%9, #0, mul vl]\n\t"
			"ld1b {%5.b}, %8/z, [%9, #1, mul vl]\n\t"
			"ld1b {%6.b}, %8/z, [%9, #2, mul vl]\n\t"
			"ld1b {%7.b}, %8/z, [%9, #3, mul vl]\n\t"
			"aese %0.b, %0.b, %11.b\n\teor %0.d, %0.d, %12.d\n\teor %0.d, %0.d, %4.d\n\t"
			"aese %1.b, %1.b, %11.b\n\teor %1.d, %1.d, %12.d\n\teor %1.d, %1.d, %5.d\n\t"
			"aese %2.b, %2.b, %11.b\n\teor %2.d, %2.d, %12.d\n\teor %2.d, %2.d, %6.d\n\t"
			"aese %3.b, %3.b, %11.b\n\teor %3.d, %3.d, %12.d\n\teor %3.d, %3.d, %7.d\n\t"
			"st1b {%0.b}, %8, [%10, #0, mul vl]\n\t"
			"st1b {%1.b}, %8, [%10, #1, mul vl]\n\t"
			"st1b {%2.b}, %8, [%10, #2, mul vl]\n\t"
			"st1b {%3.b}, %8, [%10, #3, mul vl]"
			: "+&w"(s0), "+&w"(s1), "+&w"(s2), "+&w"(s3),
			  "=&w"(m0), "=&w"(m1), "=&w"(m2), "=&w"(m3)
			: "Upl"(p_all), "r"(source), "r"(destination), "w"(rk), "w"(fk)
			: "memory");
	}
	return done_bytes;
}
#endif

#ifdef FAST_IO_CRYPTO_ARM_SME
/**
 * @brief Streaming SME / SME2 4-vector contiguous XOR kernel (`ld1b`/`st1b` multi-vector tuple on SME2).
 */
[[gnu::noinline]] inline void arm_sme_xor_chunk(::std::byte const *stream, ::std::byte const *in,
	::std::byte *out, ::std::size_t chunk_bytes) noexcept __arm_streaming
{
#ifdef __ARM_FEATURE_SME2
	__asm__ volatile(
		"ptrue pn8.b\n\t"
		"ld1b {z24.b-z27.b}, pn8/z, [%0]\n\t"
		"ld1b {z28.b-z31.b}, pn8/z, [%1]\n\t"
		"eor z24.d, z24.d, z28.d\n\t"
		"eor z25.d, z25.d, z29.d\n\t"
		"eor z26.d, z26.d, z30.d\n\t"
		"eor z27.d, z27.d, z31.d\n\t"
		"st1b {z24.b-z27.b}, pn8, [%2]"
		:
		: "r"(stream), "r"(in), "r"(out)
		: "p8", "z24", "z25", "z26", "z27", "z28", "z29", "z30", "z31", "memory");
	(void)chunk_bytes;
#else
	__SVBool_t p_all;
	__asm__("ptrue %0.b" : "=Upl"(p_all));
	__SVUint8_t k0, k1, k2, k3, m0, m1, m2, m3;
	__asm__ volatile(
		"ld1b {%0.b}, %8/z, [%9, #0, mul vl]\n\t"
		"ld1b {%1.b}, %8/z, [%9, #1, mul vl]\n\t"
		"ld1b {%2.b}, %8/z, [%9, #2, mul vl]\n\t"
		"ld1b {%3.b}, %8/z, [%9, #3, mul vl]\n\t"
		"ld1b {%4.b}, %8/z, [%10, #0, mul vl]\n\t"
		"ld1b {%5.b}, %8/z, [%10, #1, mul vl]\n\t"
		"ld1b {%6.b}, %8/z, [%10, #2, mul vl]\n\t"
		"ld1b {%7.b}, %8/z, [%10, #3, mul vl]\n\t"
		"eor %0.d, %0.d, %4.d\n\t"
		"eor %1.d, %1.d, %5.d\n\t"
		"eor %2.d, %2.d, %6.d\n\t"
		"eor %3.d, %3.d, %7.d\n\t"
		"st1b {%0.b}, %8, [%11, #0, mul vl]\n\t"
		"st1b {%1.b}, %8, [%11, #1, mul vl]\n\t"
		"st1b {%2.b}, %8, [%11, #2, mul vl]\n\t"
		"st1b {%3.b}, %8, [%11, #3, mul vl]"
		: "=&w"(k0), "=&w"(k1), "=&w"(k2), "=&w"(k3),
		  "=&w"(m0), "=&w"(m1), "=&w"(m2), "=&w"(m3)
		: "Upl"(p_all), "r"(stream), "r"(in), "r"(out)
		: "memory");
	(void)chunk_bytes;
#endif
}
#endif

/** @brief Interleaves eight AES chains for full groups, with 4-block and 1-block tails (and SVE2-AES dispatch when wide). */
template <::std::size_t Rounds, bool Inverse>
inline void arm_aes_blocks(::std::uint_least8_t const *keys, ::std::byte const *from,
	::std::size_t blocks, ::std::byte *to) noexcept
{
#if defined(FAST_IO_CRYPTO_ARM_SVE) && defined(__ARM_FEATURE_SVE2_AES)
	if (blocks >= 16u)
	{
		auto const lanes{::fast_io::details::arm_crypto_lanes()};
		if (lanes > 4u && ::fast_io::details::arm_crypto_lanes_allowed(lanes))
		{
			auto const done{arm_sve2_aes_blocks<Rounds, Inverse>(keys, from, blocks, to, lanes * 4u)};
			blocks -= done;
			from += done * 16u;
			to += done * 16u;
		}
	}
#endif
	for (; blocks >= 8u; blocks -= 8u, from += 128u, to += 128u)
	{
		arm_aes_group<Rounds, Inverse, 8u>(keys, from, to);
	}
	for (; blocks >= 4u; blocks -= 4u, from += 64u, to += 64u)
	{
		arm_aes_group<Rounds, Inverse, 4u>(keys, from, to);
	}
	for (; blocks != 0; --blocks, from += 16u, to += 16u)
	{
		arm_aes_group<Rounds, Inverse, 1u>(keys, from, to);
	}
}

/**
 * @brief Applies full CTR groups directly to caller storage (SVE2-AES scalable, SME/SME2 streaming XOR, and 8-block NEON AESE/AESMC).
 * @details The counter is the public network-order 128-bit initial value.
 * A group that would carry into the upper word is left for the portable
 * increment path. For accepted groups only the low 64 bits advance.
 */
template <::std::size_t Rounds>
inline ::std::size_t arm_aes_ctr_bulk(::std::uint_least8_t const *keys, ::std::byte *counter,
	::std::byte const *source, ::std::byte *destination, ::std::size_t size) noexcept
{
	auto const bytes{size & ~::std::size_t{63}};
	if (bytes == 0) { return 0; }
	auto const start{load_arm_aes_block(counter)};
	auto const high{start[0]};
	auto low{::fast_io::big_endian(start[1])};
	auto blocks{bytes / 16u};
	if (blocks > (::std::numeric_limits<::std::uint64_t>::max)() - low) { return 0; }

#if defined(FAST_IO_CRYPTO_ARM_SVE) && defined(__ARM_FEATURE_SVE2_AES)
	if (blocks >= 8u)
	{
		auto const lanes{::fast_io::details::arm_crypto_lanes()};
		if (lanes >= 4u && ::fast_io::details::arm_crypto_lanes_allowed(lanes))
		{
			auto const sve_bytes{arm_sve2_aes_ctr_bulk<Rounds>(keys, high, low, source, destination, blocks, lanes * 4u)};
			blocks -= sve_bytes / 16u;
		}
	}
#endif

#if defined(FAST_IO_CRYPTO_ARM_SME) && !defined(__ARM_FEATURE_SVE2_AES)
	if (blocks >= 32u)
	{
		auto const svl_lanes{::fast_io::details::arm_crypto_streaming_lanes()};
		auto const chunk_bytes{svl_lanes * 16u}; // 4 * (svl_lanes * 4) bytes, max 1024 B
		if (svl_lanes >= 4u && ::fast_io::details::arm_crypto_lanes_allowed(svl_lanes) && chunk_bytes <= 1024u)
		{
			alignas(64) ::std::byte keystream[1024];
			auto const chunk_blocks{chunk_bytes / 16u};
			for (; blocks >= chunk_blocks; blocks -= chunk_blocks, source += chunk_bytes, destination += chunk_bytes)
			{
				for (::std::size_t b{}; b != chunk_blocks; b += 8u, low += 8u)
				{
					arm_aes_block states[8]{
						{high, ::fast_io::big_endian(low + 0u)}, {high, ::fast_io::big_endian(low + 1u)},
						{high, ::fast_io::big_endian(low + 2u)}, {high, ::fast_io::big_endian(low + 3u)},
						{high, ::fast_io::big_endian(low + 4u)}, {high, ::fast_io::big_endian(low + 5u)},
						{high, ::fast_io::big_endian(low + 6u)}, {high, ::fast_io::big_endian(low + 7u)}};
					arm_aes_permute<Rounds, false>(keys, states);
					for (unsigned i{}; i != 8u; ++i) { __builtin_memcpy(keystream + (b + i) * 16u, &states[i], 16u); }
				}
				arm_sme_xor_chunk(keystream, source, destination, chunk_bytes);
			}
			::fast_io::secure_clear_array(keystream);
		}
	}
#endif

	for (; blocks >= 8u; blocks -= 8u, low += 8u, source += 128u, destination += 128u)
	{
		arm_aes_block states[8]{
			{high, ::fast_io::big_endian(low + 0u)}, {high, ::fast_io::big_endian(low + 1u)},
			{high, ::fast_io::big_endian(low + 2u)}, {high, ::fast_io::big_endian(low + 3u)},
			{high, ::fast_io::big_endian(low + 4u)}, {high, ::fast_io::big_endian(low + 5u)},
			{high, ::fast_io::big_endian(low + 6u)}, {high, ::fast_io::big_endian(low + 7u)}};
		arm_aes_permute<Rounds, false>(keys, states);
		for (unsigned i{}; i != 8u; ++i)
		{
			auto const value{states[i] ^ load_arm_aes_block(source + 16u * i)};
			__builtin_memcpy(destination + 16u * i, &value, 16u);
		}
	}
	for (; blocks >= 4u; blocks -= 4u, low += 4u, source += 64u, destination += 64u)
	{
		arm_aes_block states[4]{
			{high, ::fast_io::big_endian(low)}, {high, ::fast_io::big_endian(low + 1u)},
			{high, ::fast_io::big_endian(low + 2u)}, {high, ::fast_io::big_endian(low + 3u)}};
		arm_aes_permute<Rounds, false>(keys, states);
		for (unsigned i{}; i != 4u; ++i)
		{
			auto const value{states[i] ^ load_arm_aes_block(source + 16u * i)};
			__builtin_memcpy(destination + 16u * i, &value, 16u);
		}
	}
	auto const wired{::fast_io::big_endian(low)};
	__builtin_memcpy(counter + 8u, &wired, 8u);
	return bytes;
}

} // namespace fast_io::details::aes
