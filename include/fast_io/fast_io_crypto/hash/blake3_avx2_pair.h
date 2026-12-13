#pragma once

/** @brief Directly loads one complete row from each of two disjoint message blocks. */
inline blake_u32x8 blake3_pair_load(void const *left, void const *right) noexcept
{
	blake_u32x4 lo, hi;
	::fast_io::details::my_memcpy(::std::addressof(lo), left, 16u);
	::fast_io::details::my_memcpy(::std::addressof(hi), right, 16u);
	return __builtin_shufflevector(lo, hi, 0, 1, 2, 3, 4, 5, 6, 7);
}

/**
 * @brief Compresses two independent chains of complete blocks in one AVX2 register pair.
 * @details Leaf chains receive sixteen blocks with incremented counters and
 * CHUNK_START/CHUNK_END at their boundaries. Parent chains receive one block,
 * counter zero, and PARENT throughout. Caller storage must cover exactly the
 * selected whole blocks. The second input can repeat the first for a spare lane.
 */
[[gnu::noinline, gnu::flatten]] inline void blake3_hash_pair(::std::byte const *left, ::std::byte const *right,
	blake3_cv const &key, ::std::uint64_t counter, ::std::uint32_t flags, unsigned blocks, blake3_cv (&result)[2]) noexcept
{
	auto low{blake3_pair_load(key.lane, key.lane)};
	auto high{blake3_pair_load(key.lane + 4u, key.lane + 4u)};
	constexpr blake_u32x8 initial{blake_iv32[0], blake_iv32[1], blake_iv32[2], blake_iv32[3],
		blake_iv32[0], blake_iv32[1], blake_iv32[2], blake_iv32[3]};
	auto const second{(flags & blake3_parent) != 0u ? counter : counter + 1u};
	for (unsigned block{}; block != blocks; ++block, left += 64u, right += 64u)
	{
		auto a{low}, b{high}, c{initial};
		auto const control{flags | (blocks == 1u ? 0u :
			((block == 0u ? blake3_chunk_start : 0u) | (block + 1u == blocks ? blake3_chunk_end : 0u)))};
		blake_u32x8 d{static_cast<::std::uint32_t>(counter), static_cast<::std::uint32_t>(counter >> 32u), 64u, control,
			static_cast<::std::uint32_t>(second), static_cast<::std::uint32_t>(second >> 32u), 64u, control};
		blake_u32x8 packs[4];
		for (unsigned i{}; i != 4u; ++i) { packs[i] = blake3_pair_load(left + 16u * i, right + 16u * i); }
		[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept
		{
			(blake3_packed_round<I>(a, b, c, d, packs), ...);
		}(::std::make_index_sequence<7>{});
		low = a ^ c;
		high = b ^ d;
	}
	auto const xl{__builtin_shufflevector(low, high, 0, 1, 2, 3, 8, 9, 10, 11)};
	auto const xr{__builtin_shufflevector(low, high, 4, 5, 6, 7, 12, 13, 14, 15)};
	::fast_io::details::my_memcpy(result[0].lane, ::std::addressof(xl), 32u);
	::fast_io::details::my_memcpy(result[1].lane, ::std::addressof(xr), 32u);
}

#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
/**
 * @brief Compresses two independent parent blocks from lane-local message packs.
 * @details Each half holds one 64-byte block, containing its left and
 * right child in order. Both counters are zero and the PARENT flag
 * applies to the single block. The caller retains any root input.
 */
[[gnu::noinline, gnu::flatten]] inline void blake3_compress_parent_packs(blake_u32x8 const (&packs)[4],
	blake3_cv const &key, ::std::uint32_t flags, blake3_cv *result) noexcept
{
	auto a{blake3_pair_load(key.lane, key.lane)};
	auto b{blake3_pair_load(key.lane + 4u, key.lane + 4u)};
	blake_u32x8 c{blake_iv32[0], blake_iv32[1], blake_iv32[2], blake_iv32[3],
		blake_iv32[0], blake_iv32[1], blake_iv32[2], blake_iv32[3]};
	auto const parent_flags{flags | blake3_parent};
	blake_u32x8 d{0u, 0u, 64u, parent_flags, 0u, 0u, 64u, parent_flags};
	[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept
	{
		(blake3_packed_round<I>(a, b, c, d, packs), ...);
	}(::std::make_index_sequence<7>{});
	auto const low{a ^ c}, high{b ^ d};
	auto const left{__builtin_shufflevector(low, high, 0, 1, 2, 3, 8, 9, 10, 11)};
	auto const right{__builtin_shufflevector(low, high, 4, 5, 6, 7, 12, 13, 14, 15)};
	::fast_io::details::my_memcpy(result[0].lane, ::std::addressof(left), sizeof(left));
	::fast_io::details::my_memcpy(result[1].lane, ::std::addressof(right), sizeof(right));
}
#endif

/** @brief Loads a pair of complete parent blocks before compressing their chaining values. */
inline void blake3_hash_parent_blocks(::std::byte const *left, ::std::byte const *right,
	blake3_cv const &key, ::std::uint32_t flags, blake3_cv (&parents)[2]) noexcept
{
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
	blake_u32x8 packs[4];
	for (unsigned i{}; i != 4u; ++i) { packs[i] = blake3_pair_load(left + 16u * i, right + 16u * i); }
	blake3_compress_parent_packs(packs, key, flags, parents);
#else
	blake3_hash_pair(left, right, key, 0u, flags | blake3_parent, 1u, parents);
#endif
}

/** @brief Compresses the parents of leaves (0, 1) and (2, 3) in one pair. */
inline void blake3_hash_parent_pair(blake3_cv const *leaves, blake3_cv const &key,
	::std::uint32_t flags, blake3_cv (&parents)[2]) noexcept
{
	auto const left{::std::as_bytes(::std::span{leaves, 2u})};
	auto const right{::std::as_bytes(::std::span{leaves + 2u, 2u})};
	blake3_hash_parent_blocks(left.data(), right.data(), key, flags, parents);
}

/**
 * @brief Reduces eight adjacent leaves to the parent input of their balanced subtree.
 * @details Two pair calls compute the first level and a third computes both
 * children of the final parent. All calls use a single complete block, zero
 * counter and PARENT. Keeping the final parent uncompressed lets the caller
 * apply PARENT alone or PARENT with ROOT when it finalizes the message.
 */
[[gnu::noinline]] inline blake3_node blake3_reduce_eight(blake3_cv const *leaves,
	blake3_cv const &key, ::std::uint32_t flags) noexcept
{
	blake3_cv parents[2][2], children[2];
	blake3_hash_parent_pair(leaves, key, flags, parents[0]);
	blake3_hash_parent_pair(leaves + 4u, key, flags, parents[1]);
	blake3_hash_parent_blocks(::std::as_bytes(::std::span{parents[0]}).data(),
		::std::as_bytes(::std::span{parents[1]}).data(), key, flags, children);
	return blake3_parent_node(key, children[0], children[1], flags);
}
