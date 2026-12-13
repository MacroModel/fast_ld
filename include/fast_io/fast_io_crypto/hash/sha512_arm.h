#pragma once

/** @brief Joins the last word of one pair and the first word of the next pair. */
[[gnu::always_inline]] inline arm_sha_u64 arm_sha512_join(arm_sha_u64 left, arm_sha_u64 right) noexcept
{
	return __builtin_shufflevector(left, right, 1, 2);
}

/**
 * @brief Applies two SHA-512 rounds and optionally expands two future message words.
 * @details The new AB occupies the former GH slot and the new EF occupies the former
 * CD slot. The caller rotates the logical pair indices through template arguments,
 * keeping all four state pairs in place after each eight-round group.
 */
template <bool Expand, ::std::size_t Group>
[[gnu::always_inline]] inline void arm_sha512_rounds(arm_sha_u64 (&state)[4],
	arm_sha_u64 (&schedule)[8], ::std::uint_least64_t const *constants) noexcept
{
	constexpr auto offset{4u - Group % 4u};
	auto const ab{state[offset % 4u]};
	auto &cd{state[(offset + 1u) % 4u]};
	auto const ef{state[(offset + 2u) % 4u]};
	auto &gh{state[(offset + 3u) % 4u]};
	auto &words{schedule[Group]};
	auto const wk{words + arm_sha_load<arm_sha_u64>(constants + 2u * Group)};

	auto t{gh + arm_sha512_join(wk, wk)};
	auto const fg{arm_sha512_join(ef, gh)};
	auto const de{arm_sha512_join(cd, ef)};
	__asm__("sha512h %q0, %q1, %2.2d" : "+w"(t) : "w"(fg), "w"(de));
	gh = t;
	__asm__("sha512h2 %q0, %q1, %2.2d" : "+w"(gh) : "w"(cd), "w"(ab));
	cd += t;

	if constexpr (Expand)
	{
		auto const w9_w10{arm_sha512_join(schedule[(Group + 4u) % 8u], schedule[(Group + 5u) % 8u])};
		__asm__("sha512su0 %0.2d, %1.2d" : "+w"(words) : "w"(schedule[(Group + 1u) % 8u]));
		__asm__("sha512su1 %0.2d, %1.2d, %2.2d" : "+w"(words)
			: "w"(schedule[(Group + 7u) % 8u]), "w"(w9_w10));
	}
}

/** @brief Applies sixteen rounds to all eight schedule pairs. */
template <bool Expand, ::std::size_t... I>
[[gnu::always_inline]] inline void arm_sha512_group(arm_sha_u64 (&state)[4], arm_sha_u64 (&schedule)[8],
	::std::uint_least64_t const *constants, ::std::index_sequence<I...>) noexcept
{
	(arm_sha512_rounds<Expand, I>(state, schedule, constants), ...);
}

/**
 * @brief Compresses complete SHA-512 family blocks with the AArch64 SHA512 extension.
 * @details Round and schedule instructions use two 64-bit lanes. A 16-word rolling
 * schedule covers the entire recurrence with fixed memory access and round counts.
 */
inline void sha512_runtime_routine(::std::uint_least64_t *__restrict state,
	::std::byte const *__restrict first, ::std::byte const *__restrict last) noexcept
{
	arm_sha_u64 saved[4];
	::fast_io::freestanding::my_memcpy(saved, state, sizeof(saved));
	for (; first != last; first += 128u)
	{
		arm_sha_u64 values[]{saved[0], saved[1], saved[2], saved[3]};
		arm_sha_u64 schedule[8];
		for (unsigned i{}; i != 8u; ++i) { schedule[i] = arm_sha_load_be64(first + 16u * i); }
		for (unsigned round{}; round != 64u; round += 16u)
		{
			arm_sha512_group<true>(values, schedule, K512 + round, ::std::make_index_sequence<8>{});
		}
		arm_sha512_group<false>(values, schedule, K512 + 64u, ::std::make_index_sequence<8>{});
		for (unsigned i{}; i != 4u; ++i) { saved[i] += values[i]; }
	}
	::fast_io::freestanding::my_memcpy(state, saved, sizeof(saved));
}
