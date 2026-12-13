#pragma once

/** @brief Joins two state positions, each containing four independent chunk lanes. */
inline blake_u32x8 blake3_join_four(blake_u32x4 lo, blake_u32x4 hi) noexcept
{
	return __builtin_shufflevector(lo, hi, 0, 1, 2, 3, 4, 5, 6, 7);
}

/** @brief Rotates four state positions one place across the two vector halves. */
template <bool Right = false>
inline void blake3_shift_four(blake_u32x8 &a, blake_u32x8 &b) noexcept
{
	auto const left{__builtin_shufflevector(a, b, 4, 5, 6, 7, 8, 9, 10, 11)};
	auto const right{__builtin_shufflevector(a, b, 12, 13, 14, 15, 0, 1, 2, 3)};
	a = Right ? right : left;
	b = Right ? left : right;
}

/**
 * @brief Runs one round across four independent chunks.
 * @details Each AVX2 half contains one state position from all four chunks.
 * The first and second vector mix cover adjacent state positions. In the
 * diagonal step, A rotates right by one, C rotates left by one and D swaps
 * its two vectors. B stays in place and the message order starts
 * at the last diagonal pair. The inverse swaps restore the column order.
 */
template <unsigned Round>
[[gnu::always_inline]] inline void blake3_round_four(blake_u32x8 (&v)[8],
	blake_u32x4 const (&m)[16]) noexcept
{
	constexpr auto const &s{blake3_schedule[Round]};
	blake_vector_mix<32, 16, 12, 8, 7>(v[0], v[2], v[4], v[6],
		blake3_join_four(m[s[0]], m[s[2]]), blake3_join_four(m[s[1]], m[s[3]]));
	blake_vector_mix<32, 16, 12, 8, 7>(v[1], v[3], v[5], v[7],
		blake3_join_four(m[s[4]], m[s[6]]), blake3_join_four(m[s[5]], m[s[7]]));
	blake3_shift_four<true>(v[0], v[1]);
	blake3_shift_four(v[4], v[5]);
	blake_vector_mix<32, 16, 12, 8, 7>(v[0], v[2], v[4], v[7],
		blake3_join_four(m[s[14]], m[s[8]]), blake3_join_four(m[s[15]], m[s[9]]));
	blake_vector_mix<32, 16, 12, 8, 7>(v[1], v[3], v[5], v[6],
		blake3_join_four(m[s[10]], m[s[12]]), blake3_join_four(m[s[11]], m[s[13]]));
	blake3_shift_four(v[0], v[1]);
	blake3_shift_four<true>(v[4], v[5]);
}

/** @brief Selects the number of leaves and the form of the returned values. */
enum class blake3_four_batch : unsigned char
{
	three_chunks,
	four_chunks,
	two_parents
};

/**
 * @brief Compresses three or four complete consecutive BLAKE3 chunks.
 * @details This layout uses every lane when four chunks are present. A
 * three-chunk call repeats the first input in its unused lane and ignores
 * the corresponding output. The output array has four writable entries.
 * With the x86-64 eight-lane backend, the two_parents form accepts four
 * leaves and writes two parent chaining values directly from the packed
 * state. The caller retains these as input to the last parent.
 * Chunk counters advance independently, including their upper 32 bits.
 * All memory positions depend only on the public input extent and round
 * indices. This kernel serves the unkeyed paths with no secret scratch.
 */
[[gnu::noinline, gnu::flatten]] inline void blake3_hash_four_chunks(::std::byte const *first,
	blake3_cv const &key, ::std::uint64_t counter, ::std::uint32_t flags, blake3_cv *out, blake3_four_batch batch) noexcept
{
	::std::byte const *chunks[4]{first, first + blake3_chunk_bytes, first + 2u * blake3_chunk_bytes,
		batch == blake3_four_batch::three_chunks ? first : first + 3u * blake3_chunk_bytes};
	blake_u32x4 lows{}, highs{};
	for (unsigned i{}; i != 4u; ++i)
	{
		lows[i] = static_cast<::std::uint32_t>(counter + i);
		highs[i] = static_cast<::std::uint32_t>((counter + i) >> 32u);
	}
	blake_u32x8 v[8];
	for (unsigned i{}; i != 4u; ++i)
	{
		v[i] = blake3_join_four(blake_u32x4{} + key.lane[2u * i], blake_u32x4{} + key.lane[2u * i + 1u]);
	}
	for (unsigned block{}; block != 16u; ++block)
	{
		blake_u32x4 m[16];
		for (unsigned group{}; group != 16u; group += 4u)
		{
			for (unsigned i{}; i != 4u; ++i)
			{
				auto const *source{chunks[i] + blake3_block_bytes * block + 4u * group};
				::fast_io::details::my_memcpy(m + group + i, source, sizeof(blake_u32x4));
			}
			blake3_transpose(m + group);
		}
		auto const control{flags | (block == 0u ? blake3_chunk_start : (block == 15u ? blake3_chunk_end : 0u))};
		v[4] = blake3_join_four(blake_u32x4{} + blake_iv32[0], blake_u32x4{} + blake_iv32[1]);
		v[5] = blake3_join_four(blake_u32x4{} + blake_iv32[2], blake_u32x4{} + blake_iv32[3]);
		v[6] = blake3_join_four(lows, highs);
		v[7] = blake3_join_four(blake_u32x4{} + 64u, blake_u32x4{} + control);
		[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept
		{
			(blake3_round_four<I>(v, m), ...);
		}(::std::make_index_sequence<7>{});
		for (unsigned i{}; i != 4u; ++i) { v[i] ^= v[i + 4u]; }
	}
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
	if (batch == blake3_four_batch::two_parents)
	{
		// Route each transposed half to its position in the two parent blocks.
		blake_u32x8 packs[4];
		for (unsigned group{}; group != 4u; group += 2u)
		{
			blake_u32x4 words[4];
			::fast_io::details::my_memcpy(words, v + group, sizeof(words));
			blake3_transpose(words);
			packs[group / 2u] = blake3_join_four(words[0], words[2]);
			packs[2u + group / 2u] = blake3_join_four(words[1], words[3]);
		}
		blake3_compress_parent_packs(packs, key, flags, out);
		return;
	}
#endif
	for (unsigned group{}; group != 4u; group += 2u)
	{
		blake_u32x4 words[4];
		::fast_io::details::my_memcpy(words, v + group, sizeof(words));
		blake3_transpose(words);
		for (unsigned i{}; i != 4u; ++i)
		{
			::fast_io::details::my_memcpy(out[i].lane + 2u * group, words + i, sizeof(blake_u32x4));
		}
	}
}
