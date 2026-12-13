#pragma once

/** @brief Selects two words from each source in every 128-bit lane. */
template <unsigned I, unsigned J, unsigned K, unsigned L, typename V>
[[gnu::always_inline]] inline V blake3_join_words(V left, V right) noexcept
{
	if constexpr (sizeof(V) == 32u)
	{
		return __builtin_shufflevector(left, right, I, J, 8u + K, 8u + L, I + 4u, J + 4u, 12u + K, 12u + L);
	}
	else
	{
		return __builtin_shufflevector(left, right, I, J, 4u + K, 4u + L);
	}
}

/**
 * @brief Forms a scheduled message row from the original word positions.
 * @details A pair of words from one pack can feed the final shuffle directly.
 * A pair from two packs is assembled first. Each row therefore needs at
 * most three lane-local shuffles. All selection indices are compile-time
 * constants from the public message schedule.
 */
template <unsigned I, unsigned J, unsigned K, unsigned L, typename V>
[[gnu::always_inline]] inline V blake3_gather_row(V const (&packs)[4]) noexcept
{
	if constexpr (I / 4u == J / 4u && K / 4u == L / 4u)
	{
		return blake3_join_words<I % 4u, J % 4u, K % 4u, L % 4u>(packs[I / 4u], packs[K / 4u]);
	}
	else if constexpr (I / 4u == J / 4u)
	{
		auto const right{blake3_join_words<K % 4u, K % 4u, L % 4u, L % 4u>(packs[K / 4u], packs[L / 4u])};
		return blake3_join_words<I % 4u, J % 4u, 0u, 2u>(packs[I / 4u], right);
	}
	else if constexpr (K / 4u == L / 4u)
	{
		auto const left{blake3_join_words<I % 4u, I % 4u, J % 4u, J % 4u>(packs[I / 4u], packs[J / 4u])};
		return blake3_join_words<0u, 2u, K % 4u, L % 4u>(left, packs[K / 4u]);
	}
	else
	{
		auto const left{blake3_join_words<I % 4u, I % 4u, J % 4u, J % 4u>(packs[I / 4u], packs[J / 4u])};
		auto const right{blake3_join_words<K % 4u, K % 4u, L % 4u, L % 4u>(packs[K / 4u], packs[L / 4u])};
		return blake3_join_words<0u, 2u, 0u, 2u>(left, right);
	}
}

/** @brief Rotates one state row by words, independently in each 128-bit lane. */
template <unsigned R, typename V>
[[gnu::always_inline]] inline V blake3_shift_row(V value) noexcept
{
	if constexpr (sizeof(V) == 32u)
	{
		return __builtin_shufflevector(value, value,
			R, (R + 1u) % 4u, (R + 2u) % 4u, (R + 3u) % 4u,
			R + 4u, (R + 1u) % 4u + 4u, (R + 2u) % 4u + 4u, (R + 3u) % 4u + 4u);
	}
	else
	{
		return __builtin_shufflevector(value, value, R, (R + 1u) % 4u, (R + 2u) % 4u, (R + 3u) % 4u);
	}
}

/**
 * @brief Executes a BLAKE3 round without a diagonal shuffle on the second state row.
 * @details The diagonal lane i represents the original first-row index i-1
 * modulo four. Rotate rows A, C and D accordingly and start the diagonal
 * message order at the final pair. The inverse rotations recover the
 * column layout for the next round. Each AVX2 half applies the same
 * permutation to its own independent block.
 */
template <unsigned Round, typename V>
[[gnu::always_inline]] inline void blake3_packed_round(V &a, V &b, V &c, V &d, V const (&packs)[4]) noexcept
{
	constexpr auto const &s{blake3_schedule[Round]};
	blake_vector_mix<32, 16, 12, 8, 7>(a, b, c, d,
		blake3_gather_row<s[0], s[2], s[4], s[6]>(packs),
		blake3_gather_row<s[1], s[3], s[5], s[7]>(packs));
	a = blake3_shift_row<3>(a);
	c = blake3_shift_row<1>(c);
	d = blake3_shift_row<2>(d);
	blake_vector_mix<32, 16, 12, 8, 7>(a, b, c, d,
		blake3_gather_row<s[14], s[8], s[10], s[12]>(packs),
		blake3_gather_row<s[15], s[9], s[11], s[13]>(packs));
	a = blake3_shift_row<1>(a);
	c = blake3_shift_row<3>(c);
	d = blake3_shift_row<2>(d);
}
