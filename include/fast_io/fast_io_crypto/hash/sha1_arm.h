#pragma once

/** @brief Executes four SHA-1 rounds and generates the corresponding future schedule words. */
template <unsigned Group>
[[gnu::always_inline]] inline void arm_sha1_rounds(arm_sha_u32 &abcd, arm_sha_u32 &e,
	arm_sha_u32 (&schedule)[4]) noexcept
{
	constexpr ::std::uint_least32_t constants[]{0x5a827999u, 0x6ed9eba1u, 0x8f1bbcdcu, 0xca62c1d6u};
	constexpr auto k{constants[Group / 5u]};
	constexpr unsigned slot{Group % 4u};
	auto const wk{schedule[slot] + arm_sha_u32{k, k, k, k}};
	arm_sha_u32 next_e;
	__asm__("sha1h %s0, %s1" : "=w"(next_e) : "w"(abcd));
	if constexpr (Group < 5u)
	{
		__asm__("sha1c %q0, %s1, %2.4s" : "+w"(abcd) : "w"(e), "w"(wk));
	}
	else if constexpr (10u <= Group && Group < 15u)
	{
		__asm__("sha1m %q0, %s1, %2.4s" : "+w"(abcd) : "w"(e), "w"(wk));
	}
	else
	{
		__asm__("sha1p %q0, %s1, %2.4s" : "+w"(abcd) : "w"(e), "w"(wk));
	}
	e = next_e;
	if constexpr (Group < 16u)
	{
		__asm__("sha1su0 %0.4s, %1.4s, %2.4s" : "+w"(schedule[slot])
			: "w"(schedule[(slot + 1u) % 4u]), "w"(schedule[(slot + 2u) % 4u]));
		__asm__("sha1su1 %0.4s, %1.4s" : "+w"(schedule[slot]) : "w"(schedule[(slot + 3u) % 4u]));
	}
}

/** @brief Expands the 20 groups in order so each round instruction is known at compile time. */
template <::std::size_t... I>
[[gnu::always_inline]] inline void arm_sha1_block(arm_sha_u32 &abcd, arm_sha_u32 &e,
	::std::byte const *first, ::std::index_sequence<I...>) noexcept
{
	arm_sha_u32 schedule[]{arm_sha_load_be32(first), arm_sha_load_be32(first + 16u),
		arm_sha_load_be32(first + 32u), arm_sha_load_be32(first + 48u)};
	(arm_sha1_rounds<I>(abcd, e, schedule), ...);
}

/**
 * @brief Compresses complete legacy SHA-1 blocks with the AArch64 SHA2 extension.
 * @details ABCD is held in round order. Lane zero carries E, with SHA1H producing
 * its value for the next four-round group. This preserves the legacy SHA-1 digest.
 */
inline void sha1_arm_function(::std::uint_least32_t *__restrict state,
	::std::byte const *__restrict first, ::std::size_t size) noexcept
{
	auto abcd{arm_sha_load<arm_sha_u32>(state)};
	arm_sha_u32 e{state[4], 0u, 0u, 0u};
	for (; size != 0; size -= 64u, first += 64u)
	{
		auto work{abcd}, tail{e};
		arm_sha1_block(work, tail, first, ::std::make_index_sequence<20>{});
		abcd += work;
		e += tail;
	}
	::fast_io::freestanding::my_memcpy(state, &abcd, sizeof(abcd));
	state[4] = e[0];
}
