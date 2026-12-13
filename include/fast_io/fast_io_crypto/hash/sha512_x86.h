#pragma once

using x86_sha512_vec = ::fast_io::intrinsics::simd_vector<unsigned long long, 4>;
using x86_sha512_words = x86_sha512_vec::vec_type;

#if defined(__clang__)
using x86_sha512_native_word = unsigned long long;
#else
using x86_sha512_native_word = long long;
#endif

using x86_sha512_native_pair [[gnu::vector_size(16)]] = x86_sha512_native_word;
using x86_sha512_native_words [[gnu::vector_size(32)]] = x86_sha512_native_word;

/** @brief Applies four SHA-512 rounds, then optionally advances the four-word schedule slot. */
template <bool Expand>
[[gnu::always_inline]] inline void x86_sha512_group(x86_sha512_words &abef, x86_sha512_words &cdgh,
	x86_sha512_words &w, x86_sha512_words next, x86_sha512_words middle, x86_sha512_words last,
	::std::uint_least64_t const *constants) noexcept
{
	x86_sha512_vec k;
	k.load(constants);
	auto const words{w + k.value};
	auto const low{::std::bit_cast<x86_sha512_native_pair>(__builtin_shufflevector(words, words, 0, 1))};
	auto const high{::std::bit_cast<x86_sha512_native_pair>(__builtin_shufflevector(words, words, 2, 3))};
	auto const a{::std::bit_cast<x86_sha512_native_words>(abef)};
	auto const c{::std::bit_cast<x86_sha512_native_words>(cdgh)};
	auto const after_two{__builtin_ia32_vsha512rnds2(c, a, low)};
	abef = ::std::bit_cast<x86_sha512_words>(__builtin_ia32_vsha512rnds2(a, after_two, high));
	cdgh = ::std::bit_cast<x86_sha512_words>(after_two);

	if constexpr (Expand)
	{
		auto const w4_w5{::std::bit_cast<x86_sha512_native_pair>(__builtin_shufflevector(next, next, 0, 1))};
		auto const part{__builtin_ia32_vsha512msg1(::std::bit_cast<x86_sha512_native_words>(w), w4_w5)};
		auto const w9_w12{__builtin_shufflevector(middle, last, 1, 2, 3, 4)};
		auto const sum{::std::bit_cast<x86_sha512_words>(part) + w9_w12};
		w = ::std::bit_cast<x86_sha512_words>(__builtin_ia32_vsha512msg2(
			::std::bit_cast<x86_sha512_native_words>(sum), ::std::bit_cast<x86_sha512_native_words>(last)));
	}
}

/**
 * @brief Compresses SHA-512 family blocks on an x86 target with SHA512 and 256-bit vectors.
 * @details Four vector slots circulate through the sixteen-word schedule. The round
 * instruction consumes two words at a time and alternates the two state vectors.
 * All memory addresses and loop bounds depend only on the number of complete blocks.
 */
inline void sha512_runtime_routine(::std::uint_least64_t *__restrict state,
	::std::byte const *__restrict first, ::std::byte const *__restrict last) noexcept
{
	x86_sha512_words abef{state[5], state[4], state[1], state[0]};
	x86_sha512_words cdgh{state[7], state[6], state[3], state[2]};
	for (; first != last; first += 128u)
	{
		auto a{abef}, c{cdgh};
		x86_sha512_vec m[4];
		for (unsigned i{}; i != 4u; ++i)
		{
			m[i].load(first + 32u * i);
			m[i].swap_endian();
		}
		auto &w0{m[0].value}, &w1{m[1].value}, &w2{m[2].value}, &w3{m[3].value};
		for (unsigned round{}; round != 64u; round += 16u)
		{
			auto const *k{K512 + round};
			x86_sha512_group<true>(a, c, w0, w1, w2, w3, k);
			x86_sha512_group<true>(a, c, w1, w2, w3, w0, k + 4u);
			x86_sha512_group<true>(a, c, w2, w3, w0, w1, k + 8u);
			x86_sha512_group<true>(a, c, w3, w0, w1, w2, k + 12u);
		}
		// These groups consume the last scheduled words without generating a new group.
		x86_sha512_group<false>(a, c, w0, w0, w0, w0, K512 + 64u);
		x86_sha512_group<false>(a, c, w1, w1, w1, w1, K512 + 68u);
		x86_sha512_group<false>(a, c, w2, w2, w2, w2, K512 + 72u);
		x86_sha512_group<false>(a, c, w3, w3, w3, w3, K512 + 76u);
		abef += a;
		cdgh += c;
	}
	state[0] = abef[3];
	state[1] = abef[2];
	state[2] = cdgh[3];
	state[3] = cdgh[2];
	state[4] = abef[1];
	state[5] = abef[0];
	state[6] = cdgh[1];
	state[7] = cdgh[0];
}
