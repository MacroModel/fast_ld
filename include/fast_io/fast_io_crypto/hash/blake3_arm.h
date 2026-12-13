#pragma once

#include "../details/arm_scalable.h"

#ifdef FAST_IO_CRYPTO_ARM_SVE

namespace fast_io::details
{

#ifdef __ARM_FEATURE_SVE2
inline constexpr ::std::size_t blake3_sve_minimum_lanes{4};
#else
inline constexpr ::std::size_t blake3_sve_minimum_lanes{8};
#endif

/** @brief Loads one BLAKE3 word in each independent complete chunk. */
[[gnu::always_inline]] inline arm_crypto_words blake3_sve_load(::std::byte const *word,
	arm_crypto_words offsets, arm_crypto_mask all) noexcept
{
	arm_crypto_words out;
	__asm__ volatile("ld1w {%0.s}, %1/z, [%2, %3.s, uxtw]"
		: "=w"(out) : "Upl"(all), "r"(word), "w"(offsets) : "memory");
	return out;
}

/** @brief Stores one chaining word per chunk in little-endian host word order. */
[[gnu::always_inline]] inline void blake3_sve_store(::std::uint32_t *word, arm_crypto_words values,
	arm_crypto_words offsets, arm_crypto_mask all) noexcept
{
	__asm__ volatile("st1w {%0.s}, %1, [%2, %3.s, uxtw]"
		: : "w"(values), "Upl"(all), "r"(word), "w"(offsets) : "memory");
}

/** @brief Generates the high halves of consecutive chunk counters with an unsigned carry. */
[[gnu::always_inline]] inline arm_crypto_words blake3_sve_counter_high(::std::uint64_t counter,
	arm_crypto_words lows, arm_crypto_mask all, ::std::size_t lanes) noexcept
{
	auto const low{static_cast<::std::uint32_t>(counter)};
	auto high{arm_crypto_broadcast(static_cast<::std::uint32_t>(counter >> 32u))};
	if (low > UINT32_MAX - (lanes - 1u))
	{
		arm_crypto_mask carry;
		auto const low_words{arm_crypto_broadcast(low)};
		__asm__("cmplo %0.s, %1/z, %2.s, %3.s"
			: "=Upl"(carry) : "Upl"(all), "w"(lows), "w"(low_words));
		auto const ones{arm_crypto_broadcast(1)};
		__asm__("add %0.s, %1/m, %0.s, %2.s" : "+w"(high) : "Upl"(carry), "w"(ones));
	}
	return high;
}

/** @brief Applies BLAKE3's G function to consecutive chunks in independent 32-bit lanes. */
template <bool Fused>
[[gnu::always_inline]] inline void blake3_sve_mix(arm_crypto_words &a, arm_crypto_words &b,
	arm_crypto_words &c, arm_crypto_words &d, arm_crypto_words x, arm_crypto_words y,
	arm_crypto_mask all) noexcept
{
	a = arm_crypto_add(arm_crypto_add(a, b), x);
	d = arm_crypto_xor_ror<16, Fused>(d, a, all);
	c = arm_crypto_add(c, d);
	b = arm_crypto_xor_ror<12, Fused>(b, c, all);
	a = arm_crypto_add(arm_crypto_add(a, b), y);
	d = arm_crypto_xor_ror<8, Fused>(d, a, all);
	c = arm_crypto_add(c, d);
	b = arm_crypto_xor_ror<7, Fused>(b, c, all);
}

/** @brief Selects a fixed message word without storing sizeless vectors in an array. */
template <unsigned Index, typename... Words>
[[gnu::always_inline]] inline arm_crypto_words const &blake3_sve_word(arm_crypto_words const &first,
	Words const &...rest) noexcept
{
	if constexpr (Index == 0) { return first; }
	else { return blake3_sve_word<Index - 1u>(rest...); }
}

/** @brief Applies one entry of the canonical BLAKE3 schedule to complete chunks. */
template <unsigned Round, bool Fused, typename... Words>
[[gnu::always_inline]] inline void blake3_sve_round(
	arm_crypto_words &v0, arm_crypto_words &v1, arm_crypto_words &v2, arm_crypto_words &v3,
	arm_crypto_words &v4, arm_crypto_words &v5, arm_crypto_words &v6, arm_crypto_words &v7,
	arm_crypto_words &v8, arm_crypto_words &v9, arm_crypto_words &v10, arm_crypto_words &v11,
	arm_crypto_words &v12, arm_crypto_words &v13, arm_crypto_words &v14, arm_crypto_words &v15,
	arm_crypto_mask all, Words const &...m) noexcept
{
	constexpr auto const &s{blake3_schedule[Round]};
	blake3_sve_mix<Fused>(v0, v4, v8, v12,
		blake3_sve_word<s[0]>(m...), blake3_sve_word<s[1]>(m...), all);
	blake3_sve_mix<Fused>(v1, v5, v9, v13,
		blake3_sve_word<s[2]>(m...), blake3_sve_word<s[3]>(m...), all);
	blake3_sve_mix<Fused>(v2, v6, v10, v14,
		blake3_sve_word<s[4]>(m...), blake3_sve_word<s[5]>(m...), all);
	blake3_sve_mix<Fused>(v3, v7, v11, v15,
		blake3_sve_word<s[6]>(m...), blake3_sve_word<s[7]>(m...), all);
	blake3_sve_mix<Fused>(v0, v5, v10, v15,
		blake3_sve_word<s[8]>(m...), blake3_sve_word<s[9]>(m...), all);
	blake3_sve_mix<Fused>(v1, v6, v11, v12,
		blake3_sve_word<s[10]>(m...), blake3_sve_word<s[11]>(m...), all);
	blake3_sve_mix<Fused>(v2, v7, v8, v13,
		blake3_sve_word<s[12]>(m...), blake3_sve_word<s[13]>(m...), all);
	blake3_sve_mix<Fused>(v3, v4, v9, v14,
		blake3_sve_word<s[14]>(m...), blake3_sve_word<s[15]>(m...), all);
}

/**
 * @brief Hashes one full non-streaming SVE group of consecutive unkeyed chunks.
 * @details The lane offset advances by exactly one complete chunk. Each block
 * iteration reads only the sixteen words inside every lane's current 64-byte
 * block. No gather is used in SME streaming mode. Counter carry is calculated
 * independently for each lane. The caller retains the final chunk or pushes the
 * chaining values in left-to-right order, as with the fixed-width kernel.
 */
[[gnu::noinline]] inline void blake3_hash_chunks_sve(::std::byte const *input, blake3_cv const &key,
	::std::uint64_t counter, ::std::uint32_t flags, blake3_cv *out, ::std::size_t lanes) noexcept
{
#ifdef __ARM_FEATURE_SVE2
	constexpr bool fused{true};
#else
	constexpr bool fused{};
#endif
	static_assert(sizeof(blake3_cv) == 32u);
	static_assert(blake3_chunk_bytes == 1024u);
	auto const all{arm_crypto_all()};
	auto const indices{arm_crypto_index<1>(0)};
	arm_crypto_words offsets;
	__asm__("lsl %0.s, %1.s, #10" : "=w"(offsets) : "w"(indices));
	auto const lows{arm_crypto_index<1>(static_cast<::std::uint32_t>(counter))};
	auto const highs{blake3_sve_counter_high(counter, lows, all, lanes)};
	auto cv0{arm_crypto_broadcast_load(key.lane + 0, all)};
	auto cv1{arm_crypto_broadcast_load(key.lane + 1, all)};
	auto cv2{arm_crypto_broadcast_load(key.lane + 2, all)};
	auto cv3{arm_crypto_broadcast_load(key.lane + 3, all)};
	auto cv4{arm_crypto_broadcast_load(key.lane + 4, all)};
	auto cv5{arm_crypto_broadcast_load(key.lane + 5, all)};
	auto cv6{arm_crypto_broadcast_load(key.lane + 6, all)};
	auto cv7{arm_crypto_broadcast_load(key.lane + 7, all)};
	for (unsigned block{}; block != 16u; ++block, input += blake3_block_bytes)
	{
		auto const m0{blake3_sve_load(input, offsets, all)};
		auto const m1{blake3_sve_load(input + 4u, offsets, all)};
		auto const m2{blake3_sve_load(input + 8u, offsets, all)};
		auto const m3{blake3_sve_load(input + 12u, offsets, all)};
		auto const m4{blake3_sve_load(input + 16u, offsets, all)};
		auto const m5{blake3_sve_load(input + 20u, offsets, all)};
		auto const m6{blake3_sve_load(input + 24u, offsets, all)};
		auto const m7{blake3_sve_load(input + 28u, offsets, all)};
		auto const m8{blake3_sve_load(input + 32u, offsets, all)};
		auto const m9{blake3_sve_load(input + 36u, offsets, all)};
		auto const m10{blake3_sve_load(input + 40u, offsets, all)};
		auto const m11{blake3_sve_load(input + 44u, offsets, all)};
		auto const m12{blake3_sve_load(input + 48u, offsets, all)};
		auto const m13{blake3_sve_load(input + 52u, offsets, all)};
		auto const m14{blake3_sve_load(input + 56u, offsets, all)};
		auto const m15{blake3_sve_load(input + 60u, offsets, all)};
		auto v0{cv0};
		auto v1{cv1};
		auto v2{cv2};
		auto v3{cv3};
		auto v4{cv4};
		auto v5{cv5};
		auto v6{cv6};
		auto v7{cv7};
		auto v8{arm_crypto_broadcast(blake_iv32[0])};
		auto v9{arm_crypto_broadcast(blake_iv32[1])};
		auto v10{arm_crypto_broadcast(blake_iv32[2])};
		auto v11{arm_crypto_broadcast(blake_iv32[3])};
		auto v12{lows};
		auto v13{highs};
		auto v14{arm_crypto_broadcast(64u)};
		auto v15{arm_crypto_broadcast(flags | (block == 0 ? blake3_chunk_start : 0u) |
			(block == 15u ? blake3_chunk_end : 0u))};

		blake3_sve_round<0, fused>(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15, all,
			m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15);
		blake3_sve_round<1, fused>(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15, all,
			m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15);
		blake3_sve_round<2, fused>(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15, all,
			m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15);
		blake3_sve_round<3, fused>(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15, all,
			m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15);
		blake3_sve_round<4, fused>(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15, all,
			m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15);
		blake3_sve_round<5, fused>(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15, all,
			m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15);
		blake3_sve_round<6, fused>(v0, v1, v2, v3, v4, v5, v6, v7, v8, v9, v10, v11, v12, v13, v14, v15, all,
			m0, m1, m2, m3, m4, m5, m6, m7, m8, m9, m10, m11, m12, m13, m14, m15);
		cv0 = arm_crypto_xor(v0, v8);
		cv1 = arm_crypto_xor(v1, v9);
		cv2 = arm_crypto_xor(v2, v10);
		cv3 = arm_crypto_xor(v3, v11);
		cv4 = arm_crypto_xor(v4, v12);
		cv5 = arm_crypto_xor(v5, v13);
		cv6 = arm_crypto_xor(v6, v14);
		cv7 = arm_crypto_xor(v7, v15);
	}
	__asm__("lsl %0.s, %1.s, #5" : "=w"(offsets) : "w"(indices));
	blake3_sve_store(out[0].lane + 0, cv0, offsets, all);
	blake3_sve_store(out[0].lane + 1, cv1, offsets, all);
	blake3_sve_store(out[0].lane + 2, cv2, offsets, all);
	blake3_sve_store(out[0].lane + 3, cv3, offsets, all);
	blake3_sve_store(out[0].lane + 4, cv4, offsets, all);
	blake3_sve_store(out[0].lane + 5, cv5, offsets, all);
	blake3_sve_store(out[0].lane + 6, cv6, offsets, all);
	blake3_sve_store(out[0].lane + 7, cv7, offsets, all);
}

} // namespace fast_io::details

#endif
