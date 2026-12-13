#pragma once

/** @brief Executes four FIPS 180-4 SHA-256 rounds from four scheduled words. */
[[gnu::always_inline]] inline void arm_sha256_rounds(arm_sha_u32 &a, arm_sha_u32 &e, arm_sha_u32 w,
	::std::uint_least32_t const *constants) noexcept
{
	auto const message{w + arm_sha_load<arm_sha_u32>(constants)};
	auto const before{a};
	__asm__("sha256h %q0, %q1, %2.4s" : "+w"(a) : "w"(e), "w"(message));
	__asm__("sha256h2 %q0, %q1, %2.4s" : "+w"(e) : "w"(before), "w"(message));
}

/** @brief Compresses the current four words and replaces them with the next schedule group. */
[[gnu::always_inline]] inline void arm_sha256_step(arm_sha_u32 &a, arm_sha_u32 &e, arm_sha_u32 &w,
	arm_sha_u32 next, arm_sha_u32 following, arm_sha_u32 last, ::std::uint_least32_t const *constants) noexcept
{
	arm_sha256_rounds(a, e, w, constants);
	__asm__("sha256su0 %0.4s, %1.4s" : "+w"(w) : "w"(next));
	__asm__("sha256su1 %0.4s, %1.4s, %2.4s" : "+w"(w) : "w"(following), "w"(last));
}

/**
 * @brief Compresses complete SHA-224 or SHA-256 blocks with the AArch64 SHA2 extension.
 * @details Four rotating schedule vectors retain the 16 words required by the recurrence.
 * The last 16 rounds consume the residual schedule. All accesses and instructions are
 * independent of the message and chaining values.
 */
inline void sha256_runtime_routine(::std::uint_least32_t *__restrict state,
	::std::byte const *__restrict first, ::std::byte const *__restrict last) noexcept
{
	auto abcd{arm_sha_load<arm_sha_u32>(state)};
	auto efgh{arm_sha_load<arm_sha_u32>(state + 4u)};
	for (; first != last; first += 64u)
	{
		auto a{abcd}, e{efgh};
		auto w0{arm_sha_load_be32(first)}, w1{arm_sha_load_be32(first + 16u)};
		auto w2{arm_sha_load_be32(first + 32u)}, w3{arm_sha_load_be32(first + 48u)};
		for (unsigned round{}; round != 48u; round += 16u)
		{
			auto const *k{K256 + round};
			arm_sha256_step(a, e, w0, w1, w2, w3, k);
			arm_sha256_step(a, e, w1, w2, w3, w0, k + 4u);
			arm_sha256_step(a, e, w2, w3, w0, w1, k + 8u);
			arm_sha256_step(a, e, w3, w0, w1, w2, k + 12u);
		}
		arm_sha256_rounds(a, e, w0, K256 + 48u);
		arm_sha256_rounds(a, e, w1, K256 + 52u);
		arm_sha256_rounds(a, e, w2, K256 + 56u);
		arm_sha256_rounds(a, e, w3, K256 + 60u);
		abcd += a;
		efgh += e;
	}
	::fast_io::freestanding::my_memcpy(state, &abcd, sizeof(abcd));
	::fast_io::freestanding::my_memcpy(state + 4u, &efgh, sizeof(efgh));
}
