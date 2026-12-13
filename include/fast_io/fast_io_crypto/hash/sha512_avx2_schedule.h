#pragma once

using sha512_word = ::std::uint_least64_t;
using sha512_pair_words [[gnu::vector_size(16)]] = sha512_word;
using sha512_two_pairs [[gnu::vector_size(32)]] = sha512_word;

/**
 * @brief Broadcasts round-constant pairs to both message schedules at compile time.
 * @details Both 128-bit halves use the same round indices. A packed vector
 * lets the addition load both copies directly from read-only memory.
 */
alignas(32) inline constexpr auto sha512_pair_constants = [] {
	::fast_io::freestanding::array<sha512_two_pairs, 40u> pairs{};
	for (unsigned i{}; i != 40u; ++i)
	{
		auto const a{K512[2u * i]}, b{K512[2u * i + 1u]};
		pairs[i] = sha512_two_pairs{a, b, a, b};
	}
	return pairs;
}();

/** @brief Loads two adjacent words from potentially unaligned storage. */
inline sha512_pair_words sha512_load_pair(void const *source) noexcept
{
	sha512_pair_words pair;
	::fast_io::details::my_memcpy(::std::addressof(pair), source, sizeof(pair));
	return pair;
}

/** @brief Applies the same byte permutation separately to every schedule word. */
template <bool ByteSwap, typename V, ::std::size_t... I>
inline V sha512_permute_bytes(V vector, ::std::index_sequence<I...>) noexcept
{
	using bytes [[gnu::vector_size(sizeof(V))]] = unsigned char;
	auto const raw{::std::bit_cast<bytes>(vector)};
	return ::std::bit_cast<V>(__builtin_shufflevector(raw, raw,
		(ByteSwap ? (I ^ 7u) : ((I & ~::std::size_t{7}) | ((I + 1u) & 7u)))...));
}

/** @brief Loads two words from each of two complete blocks in FIPS byte order. */
inline sha512_two_pairs sha512_schedule_load(::std::byte const *first) noexcept
{
	auto const left{sha512_load_pair(first)}, right{sha512_load_pair(first + 128u)};
	auto const joined{__builtin_shufflevector(left, right, 0, 1, 2, 3)};
	return sha512_permute_bytes<true>(joined, ::std::make_index_sequence<32>{});
}

/**
 * @brief Advances the message recurrence by two words in each independent block.
 * @details The schedule holds eight pairs. At time t the operands contain
 * W[t-16..t-15], W[t-14..t-13], W[t-8..t-7], W[t-6..t-5] and W[t-2..t-1].
 * Each half of the vector is an independent FIPS 180-4 recurrence.
 */
inline sha512_two_pairs sha512_schedule_pair(sha512_two_pairs old, sha512_two_pairs next,
	sha512_two_pairs middle, sha512_two_pairs following, sha512_two_pairs previous) noexcept
{
	auto const s{__builtin_shufflevector(old, next, 1, 4, 3, 6)};
	auto const cross{__builtin_shufflevector(middle, following, 1, 4, 3, 6)};
	auto const sigma_0{((s >> 1u) | (s << 63u)) ^
		sha512_permute_bytes<false>(s, ::std::make_index_sequence<32>{}) ^ (s >> 7u)};
	auto const sigma_1{((previous >> 19u) | (previous << 45u)) ^
		((previous >> 61u) | (previous << 3u)) ^ (previous >> 6u)};
	return (old + cross) + (sigma_0 + sigma_1);
}

/**
 * @brief Compresses one round and carries the contribution of Sigma0 forward.
 * @details On entry, adding deferred to the stored A gives the complete
 * state word. Every other state word is already complete. The two masked
 * terms in Ch have disjoint bits, so their unsigned sum equals their OR.
 * The next A is stored as T1 + Maj, with Sigma0 carried separately. The
 * caller materializes the last A before each feed-forward.
 */
template <unsigned Round>
[[gnu::always_inline]] inline void sha512_schedule_round(sha512_word (&s)[8], sha512_word &majority,
	sha512_word &deferred, sha512_word wk) noexcept
{
	constexpr unsigned start{8u - Round % 8u};
	auto &a{s[start % 8u]}, &d{s[(start + 3u) % 8u]}, &h{s[(start + 7u) % 8u]};
	auto const b{s[(start + 1u) % 8u]}, e{s[(start + 4u) % 8u]};
	auto const f{s[(start + 5u) % 8u]}, g{s[(start + 6u) % 8u]};
	a += deferred;
	auto const t1{wk + h + (e & f) + (~e & g) + Sigma1(e)};
	auto const apb{a ^ b};
	h = t1 + ((apb & majority) ^ b);
	d += t1;
	majority = apb;
	deferred = Sigma0(a);
}

/**
 * @brief Prepares a pair of words for both blocks and consumes the earlier first-block pair.
 * @details The warm-up emits the initial sixteen W+K words of each block.
 * Each expansion group emits the next sixteen words before their use.
 * Array positions used by compression precede the destination by eight
 * pairs, so no round depends on a just-completed vector store.
 */
template <bool Expand, unsigned Slot>
[[gnu::always_inline]] inline void sha512_schedule_step(sha512_two_pairs (&schedule)[8], sha512_word (&s)[8], sha512_word &majority,
	sha512_word &deferred, sha512_two_pairs const *constants, sha512_two_pairs *prepared) noexcept
{
	auto &words{schedule[Slot]};
	if constexpr (Expand)
	{
		words = sha512_schedule_pair(words, schedule[(Slot + 1u) % 8u], schedule[(Slot + 4u) % 8u],
			schedule[(Slot + 5u) % 8u], schedule[(Slot + 7u) % 8u]);
	}
	auto const ready{words + constants[Slot]};
	prepared[Slot] = ready;
	if constexpr (Expand)
	{
		constexpr auto previous{static_cast<::std::ptrdiff_t>(Slot) - 8};
		constexpr auto round{2u * Slot};
		sha512_schedule_round<round>(s, majority, deferred, prepared[previous][0]);
		sha512_schedule_round<round + 1u>(s, majority, deferred, prepared[previous][1]);
	}
}

/** @brief Walks all sixteen words of the ring with compile-time slot positions. */
template <bool Expand, ::std::size_t... Slots>
[[gnu::always_inline]] inline void sha512_schedule_group(sha512_two_pairs (&schedule)[8], sha512_word (&s)[8], sha512_word &majority,
	sha512_word &deferred, sha512_two_pairs const *constants, sha512_two_pairs *prepared, ::std::index_sequence<Slots...>) noexcept
{
	(sha512_schedule_step<Expand, Slots>(schedule, s, majority, deferred, constants, prepared), ...);
}

/** @brief Runs eight rounds using either half of the prepared word pairs. */
template <bool Second, ::std::size_t... Slots>
[[gnu::always_inline]] inline void sha512_scheduled_rounds(sha512_word (&s)[8], sha512_word &majority,
	sha512_word &deferred, sha512_two_pairs const *words, ::std::index_sequence<Slots...>) noexcept
{
	(sha512_schedule_round<Slots>(s, majority, deferred, words[Slots / 2u][2u * Second + Slots % 2u]), ...);
}

/**
 * @brief Compresses consecutive pairs of SHA-512 blocks with an AVX2 message schedule.
 * @details Message expansion for the two blocks proceeds in parallel, with two
 * words per vector half. A fixed array retains the 40 prepared pairs. The
 * first block compresses rounds 0 through 63 while expanding the schedule
 * for both blocks, then consumes its last sixteen words. Its feed-forward
 * seeds all eighty rounds of the second block.
 */
[[gnu::noinline, gnu::flatten]] inline void sha512_schedule_blocks(sha512_word *__restrict state,
	::std::byte const *__restrict first, ::std::byte const *__restrict last) noexcept
{
	sha512_two_pairs prepared[40];
	for (; first != last; first += 256u)
	{
		sha512_two_pairs schedule[8];
		for (unsigned i{}; i != 8u; ++i) { schedule[i] = sha512_schedule_load(first + 16u * i); }
		sha512_word s[8];
		for (unsigned i{}; i != 8u; ++i) { s[i] = state[i]; }
		auto majority{s[1] ^ s[2]};
		sha512_word deferred{};
		using ring_slots = ::std::make_index_sequence<8>;
		sha512_schedule_group<false>(schedule, s, majority, deferred, sha512_pair_constants.data(), prepared, ring_slots{});
		for (unsigned t{16}; t != 80; t += 16u)
		{
			sha512_schedule_group<true>(schedule, s, majority, deferred, sha512_pair_constants.data() + t / 2u,
				prepared + t / 2u, ring_slots{});
		}
		// Consume the final sixteen words of the first block before feed-forward.
		sha512_scheduled_rounds<false>(s, majority, deferred, prepared + 32u, ring_slots{});
		sha512_scheduled_rounds<false>(s, majority, deferred, prepared + 36u, ring_slots{});
		s[0] += deferred;
		deferred = 0;
		for (unsigned i{}; i != 8u; ++i) { s[i] = (state[i] += s[i]); }
		majority = s[1] ^ s[2];
		for (unsigned t{}; t != 80u; t += 8u)
		{
			sha512_scheduled_rounds<true>(s, majority, deferred, prepared + t / 2u, ring_slots{});
		}
		s[0] += deferred;
		for (unsigned i{}; i != 8u; ++i) { state[i] += s[i]; }
	}
}

/** @brief Keeps short ranges on the single-block path and batches the complete pairs of a long range. */
inline void sha512_runtime_routine(sha512_word *__restrict state, ::std::byte const *__restrict first,
	::std::byte const *__restrict last) noexcept
{
	auto const size{static_cast<::std::size_t>(last - first)};
	if (size < 1024u)
	{
		if (first != last) { sha512_avx2_small(state, first, last); }
		return;
	}
	auto const paired{first + (size & ~::std::size_t{255u})};
	sha512_schedule_blocks(state, first, paired);
	if ((size & 128u) != 0) { sha512_avx2_small(state, last - 128u, last); }
}
