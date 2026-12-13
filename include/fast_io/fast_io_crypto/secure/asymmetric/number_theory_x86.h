#pragma once

#if defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(__x86_64__) && defined(__SIZEOF_INT128__) && \
	(defined(__clang__) || defined(__GNUC__))

#if defined(__BMI2__) && defined(__ADX__)
#define FAST_IO_MONTGOMERY_X86_ADX

/**
 * @brief Adds `multiplier * source[0..Count-1]` into `destination` using dual hardware carry chains (MULX + ADCX + ADOX).
 * @details Fully unrolled at assembly time via `.rept` with zero data-dependent or loop-control branches.
 */
template <::std::size_t Count, unsigned ShiftBytes = 0u>
	requires (Count >= 1u)
FAST_IO_GNU_ALWAYS_INLINE inline crypto_limb montgomery_addmul_count_x86(
	crypto_limb *destination, crypto_limb const *source, crypto_limb multiplier, crypto_limb initial_carry = 0u) noexcept
{
	constexpr ::std::size_t pairs{Count / 2u};
	constexpr ::std::size_t tail{Count % 2u};
	crypto_limb even{initial_carry};
	crypto_limb low, odd, zero;
	__asm__ __volatile__(
		"{xorl %k[zero], %k[zero]|xor %k[zero], %k[zero]}\n\t"
		".if %c[pairs]\n\t"
		".rept %c[pairs]\n\t"
		"{mulxq 0(%[src]), %[lo], %[odd]|mulx %[odd], %[lo], QWORD PTR [%[src] + 0]}\n\t"
		"{adcxq %c[shift]+0(%[dst]), %[lo]|adcx %[lo], QWORD PTR [%[dst] + %c[shift] + 0]}\n\t"
		"{adoxq %[even], %[lo]|adox %[lo], %[even]}\n\t"
		"{movq %[lo], 0(%[dst])|mov QWORD PTR [%[dst] + 0], %[lo]}\n\t"
		"{mulxq 8(%[src]), %[lo], %[even]|mulx %[even], %[lo], QWORD PTR [%[src] + 8]}\n\t"
		"{adcxq %c[shift]+8(%[dst]), %[lo]|adcx %[lo], QWORD PTR [%[dst] + %c[shift] + 8]}\n\t"
		"{adoxq %[odd], %[lo]|adox %[lo], %[odd]}\n\t"
		"{movq %[lo], 8(%[dst])|mov QWORD PTR [%[dst] + 8], %[lo]}\n\t"
		"{leaq 16(%[src]), %[src]|lea %[src], [%[src] + 16]}\n\t"
		"{leaq 16(%[dst]), %[dst]|lea %[dst], [%[dst] + 16]}\n\t"
		".endr\n\t"
		".endif\n\t"
		".if %c[tail]\n\t"
		"{mulxq 0(%[src]), %[lo], %[odd]|mulx %[odd], %[lo], QWORD PTR [%[src] + 0]}\n\t"
		"{adcxq %c[shift]+0(%[dst]), %[lo]|adcx %[lo], QWORD PTR [%[dst] + %c[shift] + 0]}\n\t"
		"{adoxq %[even], %[lo]|adox %[lo], %[even]}\n\t"
		"{movq %[lo], 0(%[dst])|mov QWORD PTR [%[dst] + 0], %[lo]}\n\t"
		"{movq %[odd], %[even]|mov %[even], %[odd]}\n\t"
		".endif\n\t"
		"{adcxq %[zero], %[even]|adcx %[even], %[zero]}\n\t"
		"{adoxq %[zero], %[even]|adox %[even], %[zero]}"
		: [src] "+&r"(source), [dst] "+&r"(destination),
		  [lo] "=&r"(low), [even] "+&r"(even), [odd] "=&r"(odd), [zero] "=&r"(zero)
		: "d"(multiplier), [pairs] "i"(pairs), [tail] "i"(tail), [shift] "i"(ShiftBytes)
		: "cc", "memory");
	return even;
}

template <::std::size_t N, bool Reduce = false>
	requires (N >= 4u)
FAST_IO_GNU_ALWAYS_INLINE inline crypto_limb montgomery_addmul_x86(
	crypto_limb *destination, crypto_limb const *source, crypto_limb multiplier) noexcept
{
	if constexpr (Reduce)
	{
		auto const initial{static_cast<crypto_limb>(
			(static_cast<crypto_wide_limb>(*source++) * multiplier + destination[0]) >> crypto_limb_bits)};
		return montgomery_addmul_count_x86<N - 1u, crypto_limb_bytes>(destination, source, multiplier, initial);
	}
	else
	{
		return montgomery_addmul_count_x86<N, 0u>(destination, source, multiplier, 0u);
	}
}

/**
 * @brief Fuses `prod = 2 * prod + sum_i a[i]^2 * 2^(128*i)` in a single pass using dual hardware carry chains (ADCX for 2*prod, ADOX for +a[i]^2).
 */
template <::std::size_t N>
	requires (N >= 4u)
FAST_IO_GNU_ALWAYS_INLINE inline void montgomery_sqr_diag_x86(crypto_limb *prod, crypto_limb const *a) noexcept
{
	crypto_limb t0, rax_s, rdx_s;
	__asm__ __volatile__(
		"{xorl %%eax, %%eax|xor eax, eax}\n\t"
		".rept %c[cnt]\n\t"
		"{movq 0(%[a]), %%rdx|mov rdx, QWORD PTR [%[a] + 0]}\n\t"
		"{mulxq %%rdx, %%rax, %%rdx|mulx rdx, rax, rdx}\n\t"
		"{movq 0(%[p]), %[t0]|mov %[t0], QWORD PTR [%[p] + 0]}\n\t"
		"{adcxq %[t0], %[t0]|adcx %[t0], %[t0]}\n\t"
		"{adoxq %%rax, %[t0]|adox %[t0], rax}\n\t"
		"{movq %[t0], 0(%[p])|mov QWORD PTR [%[p] + 0], %[t0]}\n\t"
		"{movq 8(%[p]), %[t0]|mov %[t0], QWORD PTR [%[p] + 8]}\n\t"
		"{adcxq %[t0], %[t0]|adcx %[t0], %[t0]}\n\t"
		"{adoxq %%rdx, %[t0]|adox %[t0], rdx}\n\t"
		"{movq %[t0], 8(%[p])|mov QWORD PTR [%[p] + 8], %[t0]}\n\t"
		"{leaq 8(%[a]), %[a]|lea %[a], [%[a] + 8]}\n\t"
		"{leaq 16(%[p]), %[p]|lea %[p], [%[p] + 16]}\n\t"
		".endr"
		: [p] "+&r"(prod), [a] "+&r"(a), [t0] "=&r"(t0), "=&a"(rax_s), "=&d"(rdx_s)
		: [cnt] "i"(N)
		: "cc", "memory");
}

/** @brief Executes one register-resident 256-bit CIOS Montgomery multiply-and-reduce round. */
FAST_IO_GNU_ALWAYS_INLINE inline void montgomery_round_x86_4(
	crypto_limb &t0, crypto_limb &t1, crypto_limb &t2, crypto_limb &t3, crypto_limb &t4,
	fixed_nat<4> const &a, fixed_nat<4> const &m, crypto_limb b_word, crypto_limb const &ninv) noexcept
{
	crypto_limb hi0, hi1, rax_scratch;
	__asm__(
		"{xorl %%eax, %%eax|xor eax, eax}\n\t"
		"{mulxq 0(%[a]), %%rax, %[hi0]|mulx %[hi0], rax, QWORD PTR [%[a] + 0]}\n\t"
		"{adcxq %%rax, %[t0]|adcx %[t0], rax}\n\t"
		"{mulxq 8(%[a]), %%rax, %[hi1]|mulx %[hi1], rax, QWORD PTR [%[a] + 8]}\n\t"
		"{adcxq %%rax, %[t1]|adcx %[t1], rax}\n\t"
		"{adoxq %[hi0], %[t1]|adox %[t1], %[hi0]}\n\t"
		"{mulxq 16(%[a]), %%rax, %[hi0]|mulx %[hi0], rax, QWORD PTR [%[a] + 16]}\n\t"
		"{adcxq %%rax, %[t2]|adcx %[t2], rax}\n\t"
		"{adoxq %[hi1], %[t2]|adox %[t2], %[hi1]}\n\t"
		"{mulxq 24(%[a]), %%rax, %[hi1]|mulx %[hi1], rax, QWORD PTR [%[a] + 24]}\n\t"
		"{adcxq %%rax, %[t3]|adcx %[t3], rax}\n\t"
		"{adoxq %[hi0], %[t3]|adox %[t3], %[hi0]}\n\t"
		"{movl $0, %%eax|mov eax, 0}\n\t"
		"{adcxq %%rax, %[hi1]|adcx %[hi1], rax}\n\t"
		"{adoxq %[t4], %[hi1]|adox %[hi1], %[t4]}\n\t"
		"{movl $0, %k[hi0]|mov %k[hi0], 0}\n\t"
		"{adcxq %%rax, %[hi0]|adcx %[hi0], rax}\n\t"
		"{adoxq %%rax, %[hi0]|adox %[hi0], rax}\n\t"

		"{movq %[t0], %%rdx|mov rdx, %[t0]}\n\t"
		"{mulxq %[ninv], %%rdx, %%rax|mulx rax, rdx, %[ninv]}\n\t"
		"{mulxq 0(%[m]), %%rax, %[t4]|mulx %[t4], rax, QWORD PTR [%[m] + 0]}\n\t"
		"{adcxq %[t0], %%rax|adcx rax, %[t0]}\n\t"
		"{mulxq 8(%[m]), %[t0], %%rax|mulx rax, %[t0], QWORD PTR [%[m] + 8]}\n\t"
		"{adcxq %[t1], %[t0]|adcx %[t0], %[t1]}\n\t"
		"{adoxq %[t4], %[t0]|adox %[t0], %[t4]}\n\t"
		"{mulxq 16(%[m]), %[t1], %[t4]|mulx %[t4], %[t1], QWORD PTR [%[m] + 16]}\n\t"
		"{adcxq %[t2], %[t1]|adcx %[t1], %[t2]}\n\t"
		"{adoxq %%rax, %[t1]|adox %[t1], rax}\n\t"
		"{mulxq 24(%[m]), %[t2], %%rax|mulx rax, %[t2], QWORD PTR [%[m] + 24]}\n\t"
		"{adcxq %[t3], %[t2]|adcx %[t2], %[t3]}\n\t"
		"{adoxq %[t4], %[t2]|adox %[t2], %[t4]}\n\t"
		"{movl $0, %k[t4]|mov %k[t4], 0}\n\t"
		"{movq %%rax, %[t3]|mov %[t3], rax}\n\t"
		"{adcxq %[hi1], %[t3]|adcx %[t3], %[hi1]}\n\t"
		"{adoxq %[t4], %[t3]|adox %[t3], %[t4]}\n\t"
		"{movl $0, %%eax|mov eax, 0}\n\t"
		"{movq %[hi0], %[t4]|mov %[t4], %[hi0]}\n\t"
		"{adcxq %%rax, %[t4]|adcx %[t4], rax}\n\t"
		"{adoxq %%rax, %[t4]|adox %[t4], rax}"
		: [t0] "+&r"(t0), [t1] "+&r"(t1), [t2] "+&r"(t2), [t3] "+&r"(t3), [t4] "+&r"(t4),
		  [hi0] "=&r"(hi0), [hi1] "=&r"(hi1), "=&a"(rax_scratch), "+&d"(b_word)
		: [a] "r"(a.limb), [m] "r"(m.limb), [ninv] "m"(ninv), "m"(a), "m"(m)
		: "cc");
}

/** @brief Final constant-time register-resident conditional subtraction of a 256-bit modulus. */
FAST_IO_GNU_ALWAYS_INLINE inline fixed_nat<4> montgomery_reduce_x86_4(
	crypto_limb t0, crypto_limb t1, crypto_limb t2, crypto_limb t3, crypto_limb t4,
	fixed_nat<4> const &m) noexcept
{
	crypto_limb s0, s1, s2, s3;
	__asm__(
		"{movq %[t0], %[s0]|mov %[s0], %[t0]}\n\t"
		"{subq 0(%[m]), %[s0]|sub %[s0], QWORD PTR [%[m] + 0]}\n\t"
		"{movq %[t1], %[s1]|mov %[s1], %[t1]}\n\t"
		"{sbbq 8(%[m]), %[s1]|sbb %[s1], QWORD PTR [%[m] + 8]}\n\t"
		"{movq %[t2], %[s2]|mov %[s2], %[t2]}\n\t"
		"{sbbq 16(%[m]), %[s2]|sbb %[s2], QWORD PTR [%[m] + 16]}\n\t"
		"{movq %[t3], %[s3]|mov %[s3], %[t3]}\n\t"
		"{sbbq 24(%[m]), %[s3]|sbb %[s3], QWORD PTR [%[m] + 24]}\n\t"
		"{sbbq $0, %[t4]|sbb %[t4], 0}\n\t"
		"{cmovaeq %[s0], %[t0]|cmovae %[t0], %[s0]}\n\t"
		"{cmovaeq %[s1], %[t1]|cmovae %[t1], %[s1]}\n\t"
		"{cmovaeq %[s2], %[t2]|cmovae %[t2], %[s2]}\n\t"
		"{cmovaeq %[s3], %[t3]|cmovae %[t3], %[s3]}"
		: [t0] "+&r"(t0), [t1] "+&r"(t1), [t2] "+&r"(t2), [t3] "+&r"(t3), [t4] "+&r"(t4),
		  [s0] "=&r"(s0), [s1] "=&r"(s1), [s2] "=&r"(s2), [s3] "=&r"(s3)
		: [m] "r"(m.limb), "m"(m)
		: "cc");
	return {{t0, t1, t2, t3}};
}

/** @brief 100% register-resident 256-bit Montgomery multiplication (BMI2+ADX). */
FAST_IO_GNU_ALWAYS_INLINE inline fixed_nat<4> montgomery_mul_x86_4(
	fixed_nat<4> const &a, fixed_nat<4> const &b, fixed_nat<4> const &m, crypto_limb const &ninv) noexcept
{
	crypto_limb t0{}, t1{}, t2{}, t3{}, t4{};
	montgomery_round_x86_4(t0, t1, t2, t3, t4, a, m, b.limb[0], ninv);
	montgomery_round_x86_4(t0, t1, t2, t3, t4, a, m, b.limb[1], ninv);
	montgomery_round_x86_4(t0, t1, t2, t3, t4, a, m, b.limb[2], ninv);
	montgomery_round_x86_4(t0, t1, t2, t3, t4, a, m, b.limb[3], ninv);
	return montgomery_reduce_x86_4(t0, t1, t2, t3, t4, m);
}

/** @brief 100% register-resident 256-bit Montgomery squaring (26 MULX vs 32 MULX). */
FAST_IO_GNU_ALWAYS_INLINE inline fixed_nat<4> montgomery_sqr_x86_4(
	fixed_nat<4> const &a, fixed_nat<4> const &m, crypto_limb const &ninv) noexcept
{
	crypto_limb r0, r1, r2, r3, r4, r5, r6, r7, hi0, hi1, rax_scratch, rdx_scratch;
	__asm__(
		"{movq 0(%[a]), %%rdx|mov rdx, QWORD PTR [%[a] + 0]}\n\t"
		"{mulxq 8(%[a]), %[r1], %[hi0]|mulx %[hi0], %[r1], QWORD PTR [%[a] + 8]}\n\t"
		"{mulxq 16(%[a]), %[r2], %%rax|mulx rax, %[r2], QWORD PTR [%[a] + 16]}\n\t"
		"{addq %[hi0], %[r2]|add %[r2], %[hi0]}\n\t"
		"{mulxq 24(%[a]), %[r3], %[r4]|mulx %[r4], %[r3], QWORD PTR [%[a] + 24]}\n\t"
		"{adcq %%rax, %[r3]|adc %[r3], rax}\n\t"
		"{adcq $0, %[r4]|adc %[r4], 0}\n\t"
		"{movq 8(%[a]), %%rdx|mov rdx, QWORD PTR [%[a] + 8]}\n\t"
		"{mulxq 16(%[a]), %%rax, %[hi0]|mulx %[hi0], rax, QWORD PTR [%[a] + 16]}\n\t"
		"{addq %%rax, %[r3]|add %[r3], rax}\n\t"
		"{adcq %[hi0], %[r4]|adc %[r4], %[hi0]}\n\t"
		"{movl $0, %k[r5]|mov %k[r5], 0}\n\t"
		"{adcq $0, %[r5]|adc %[r5], 0}\n\t"
		"{mulxq 24(%[a]), %%rax, %[r6]|mulx %[r6], rax, QWORD PTR [%[a] + 24]}\n\t"
		"{addq %%rax, %[r4]|add %[r4], rax}\n\t"
		"{adcq %[r6], %[r5]|adc %[r5], %[r6]}\n\t"
		"{movl $0, %k[r6]|mov %k[r6], 0}\n\t"
		"{adcq $0, %[r6]|adc %[r6], 0}\n\t"
		"{movq 16(%[a]), %%rdx|mov rdx, QWORD PTR [%[a] + 16]}\n\t"
		"{mulxq 24(%[a]), %%rax, %[hi0]|mulx %[hi0], rax, QWORD PTR [%[a] + 24]}\n\t"
		"{addq %%rax, %[r5]|add %[r5], rax}\n\t"
		"{adcq %[hi0], %[r6]|adc %[r6], %[hi0]}\n\t"
		"{xorl %k[r7], %k[r7]|xor %k[r7], %k[r7]}\n\t"
		"{addq %[r1], %[r1]|add %[r1], %[r1]}\n\t"
		"{adcq %[r2], %[r2]|adc %[r2], %[r2]}\n\t"
		"{adcq %[r3], %[r3]|adc %[r3], %[r3]}\n\t"
		"{adcq %[r4], %[r4]|adc %[r4], %[r4]}\n\t"
		"{adcq %[r5], %[r5]|adc %[r5], %[r5]}\n\t"
		"{adcq %[r6], %[r6]|adc %[r6], %[r6]}\n\t"
		"{adcq $0, %[r7]|adc %[r7], 0}"
		: [r1] "=&r"(r1), [r2] "=&r"(r2), [r3] "=&r"(r3),
		  [r4] "=&r"(r4), [r5] "=&r"(r5), [r6] "=&r"(r6), [r7] "=&r"(r7),
		  [hi0] "=&r"(hi0), "=&a"(rax_scratch), "=&d"(rdx_scratch)
		: [a] "r"(a.limb), "m"(a)
		: "cc");

	__asm__(
		"{movq 0(%[a]), %%rdx|mov rdx, QWORD PTR [%[a] + 0]}\n\t"
		"{mulxq %%rdx, %[r0], %%rax|mulx rax, %[r0], rdx}\n\t"
		"{addq %%rax, %[r1]|add %[r1], rax}\n\t"
		"{movq 8(%[a]), %%rdx|mov rdx, QWORD PTR [%[a] + 8]}\n\t"
		"{mulxq %%rdx, %%rax, %%rdx|mulx rdx, rax, rdx}\n\t"
		"{adcq %%rax, %[r2]|adc %[r2], rax}\n\t"
		"{adcq %%rdx, %[r3]|adc %[r3], rdx}\n\t"
		"{movq 16(%[a]), %%rdx|mov rdx, QWORD PTR [%[a] + 16]}\n\t"
		"{mulxq %%rdx, %%rax, %%rdx|mulx rdx, rax, rdx}\n\t"
		"{adcq %%rax, %[r4]|adc %[r4], rax}\n\t"
		"{adcq %%rdx, %[r5]|adc %[r5], rdx}\n\t"
		"{movq 24(%[a]), %%rdx|mov rdx, QWORD PTR [%[a] + 24]}\n\t"
		"{mulxq %%rdx, %%rax, %%rdx|mulx rdx, rax, rdx}\n\t"
		"{adcq %%rax, %[r6]|adc %[r6], rax}\n\t"
		"{adcq %%rdx, %[r7]|adc %[r7], rdx}"
		: [r0] "=&r"(r0), [r1] "+&r"(r1), [r2] "+&r"(r2), [r3] "+&r"(r3),
		  [r4] "+&r"(r4), [r5] "+&r"(r5), [r6] "+&r"(r6), [r7] "+&r"(r7),
		  "=&a"(rax_scratch), "=&d"(rdx_scratch)
		: [a] "r"(a.limb), "m"(a)
		: "cc");

	crypto_limb t4{};
	auto redc_step = [&](crypto_limb upper_limb) noexcept {
		__asm__(
			"{xorl %%eax, %%eax|xor eax, eax}\n\t"
			"{movq %[t0], %%rdx|mov rdx, %[t0]}\n\t"
			"{mulxq %[ninv], %%rdx, %%rax|mulx rax, rdx, %[ninv]}\n\t"
			"{mulxq 0(%[m]), %%rax, %[hi0]|mulx %[hi0], rax, QWORD PTR [%[m] + 0]}\n\t"
			"{adcxq %[t0], %%rax|adcx rax, %[t0]}\n\t"
			"{mulxq 8(%[m]), %[t0], %[hi1]|mulx %[hi1], %[t0], QWORD PTR [%[m] + 8]}\n\t"
			"{adcxq %[t1], %[t0]|adcx %[t0], %[t1]}\n\t"
			"{adoxq %[hi0], %[t0]|adox %[t0], %[hi0]}\n\t"
			"{mulxq 16(%[m]), %[t1], %[hi0]|mulx %[hi0], %[t1], QWORD PTR [%[m] + 16]}\n\t"
			"{adcxq %[t2], %[t1]|adcx %[t1], %[t2]}\n\t"
			"{adoxq %[hi1], %[t1]|adox %[t1], %[hi1]}\n\t"
			"{mulxq 24(%[m]), %[t2], %[hi1]|mulx %[hi1], %[t2], QWORD PTR [%[m] + 24]}\n\t"
			"{adcxq %[t3], %[t2]|adcx %[t2], %[t3]}\n\t"
			"{adoxq %[hi0], %[t2]|adox %[t2], %[hi0]}\n\t"
			"{movq %[hi1], %[t3]|mov %[t3], %[hi1]}\n\t"
			"{adcxq %[up], %[t3]|adcx %[t3], %[up]}\n\t"
			"{adoxq %[t4], %[t3]|adox %[t3], %[t4]}\n\t"
			"{movl $0, %k[t4]|mov %k[t4], 0}\n\t"
			"{movl $0, %%eax|mov eax, 0}\n\t"
			"{adcxq %%rax, %[t4]|adcx %[t4], rax}\n\t"
			"{adoxq %%rax, %[t4]|adox %[t4], rax}"
			: [t0] "+&r"(r0), [t1] "+&r"(r1), [t2] "+&r"(r2), [t3] "+&r"(r3), [t4] "+&r"(t4),
			  [hi0] "=&r"(hi0), [hi1] "=&r"(hi1), "=&a"(rax_scratch), "=&d"(rdx_scratch)
			: [up] "r"(upper_limb), [m] "r"(m.limb), [ninv] "m"(ninv), "m"(m)
			: "cc");
	};
	redc_step(r4);
	redc_step(r5);
	redc_step(r6);
	redc_step(r7);
	return montgomery_reduce_x86_4(r0, r1, r2, r3, t4, m);
}

/** @brief Executes one register-resident 384-bit CIOS Montgomery multiply-and-reduce round (<= 11 GPRs per block). */
FAST_IO_GNU_ALWAYS_INLINE inline void montgomery_round_x86_6(
	crypto_limb &t0, crypto_limb &t1, crypto_limb &t2, crypto_limb &t3, crypto_limb &t4, crypto_limb &t5, crypto_limb &t6,
	fixed_nat<6> const &a, fixed_nat<6> const &m, crypto_limb b_word, crypto_limb const &ninv) noexcept
{
	crypto_limb hi0, hi1, rax_scratch, rdx_scratch;
	__asm__(
		"{xorl %%eax, %%eax|xor eax, eax}\n\t"
		"{mulxq 0(%[a]), %%rax, %[hi0]|mulx %[hi0], rax, QWORD PTR [%[a] + 0]}\n\t"
		"{adcxq %%rax, %[t0]|adcx %[t0], rax}\n\t"
		"{mulxq 8(%[a]), %%rax, %[hi1]|mulx %[hi1], rax, QWORD PTR [%[a] + 8]}\n\t"
		"{adcxq %%rax, %[t1]|adcx %[t1], rax}\n\t"
		"{adoxq %[hi0], %[t1]|adox %[t1], %[hi0]}\n\t"
		"{mulxq 16(%[a]), %%rax, %[hi0]|mulx %[hi0], rax, QWORD PTR [%[a] + 16]}\n\t"
		"{adcxq %%rax, %[t2]|adcx %[t2], rax}\n\t"
		"{adoxq %[hi1], %[t2]|adox %[t2], %[hi1]}\n\t"
		"{mulxq 24(%[a]), %%rax, %[hi1]|mulx %[hi1], rax, QWORD PTR [%[a] + 24]}\n\t"
		"{adcxq %%rax, %[t3]|adcx %[t3], rax}\n\t"
		"{adoxq %[hi0], %[t3]|adox %[t3], %[hi0]}\n\t"
		"{mulxq 32(%[a]), %%rax, %[hi0]|mulx %[hi0], rax, QWORD PTR [%[a] + 32]}\n\t"
		"{adcxq %%rax, %[t4]|adcx %[t4], rax}\n\t"
		"{adoxq %[hi1], %[t4]|adox %[t4], %[hi1]}\n\t"
		"{mulxq 40(%[a]), %%rax, %[hi1]|mulx %[hi1], rax, QWORD PTR [%[a] + 40]}\n\t"
		"{adcxq %%rax, %[t5]|adcx %[t5], rax}\n\t"
		"{adoxq %[hi0], %[t5]|adox %[t5], %[hi0]}\n\t"
		"{movl $0, %%eax|mov eax, 0}\n\t"
		"{adcxq %%rax, %[hi1]|adcx %[hi1], rax}\n\t"
		"{adoxq %[t6], %[hi1]|adox %[hi1], %[t6]}\n\t"
		"{movl $0, %k[hi0]|mov %k[hi0], 0}\n\t"
		"{adcxq %%rax, %[hi0]|adcx %[hi0], rax}\n\t"
		"{adoxq %%rax, %[hi0]|adox %[hi0], rax}"
		: [t0] "+&r"(t0), [t1] "+&r"(t1), [t2] "+&r"(t2), [t3] "+&r"(t3), [t4] "+&r"(t4), [t5] "+&r"(t5),
		  [hi0] "=&r"(hi0), [hi1] "=&r"(hi1), "=&a"(rax_scratch), "+&d"(b_word)
		: [a] "r"(a.limb), [t6] "m"(t6), "m"(a)
		: "cc");

	__asm__(
		"{xorl %%eax, %%eax|xor eax, eax}\n\t"
		"{movq %[t0], %%rdx|mov rdx, %[t0]}\n\t"
		"{mulxq %[ninv], %%rdx, %%rax|mulx rax, rdx, %[ninv]}\n\t"
		"{mulxq 0(%[m]), %%rax, %[t6]|mulx %[t6], rax, QWORD PTR [%[m] + 0]}\n\t"
		"{adcxq %[t0], %%rax|adcx rax, %[t0]}\n\t"
		"{mulxq 8(%[m]), %[t0], %%rax|mulx rax, %[t0], QWORD PTR [%[m] + 8]}\n\t"
		"{adcxq %[t1], %[t0]|adcx %[t0], %[t1]}\n\t"
		"{adoxq %[t6], %[t0]|adox %[t0], %[t6]}\n\t"
		"{mulxq 16(%[m]), %[t1], %[t6]|mulx %[t6], %[t1], QWORD PTR [%[m] + 16]}\n\t"
		"{adcxq %[t2], %[t1]|adcx %[t1], %[t2]}\n\t"
		"{adoxq %%rax, %[t1]|adox %[t1], rax}\n\t"
		"{mulxq 24(%[m]), %[t2], %%rax|mulx rax, %[t2], QWORD PTR [%[m] + 24]}\n\t"
		"{adcxq %[t3], %[t2]|adcx %[t2], %[t3]}\n\t"
		"{adoxq %[t6], %[t2]|adox %[t2], %[t6]}\n\t"
		"{mulxq 32(%[m]), %[t3], %[t6]|mulx %[t6], %[t3], QWORD PTR [%[m] + 32]}\n\t"
		"{adcxq %[t4], %[t3]|adcx %[t3], %[t4]}\n\t"
		"{adoxq %%rax, %[t3]|adox %[t3], rax}\n\t"
		"{mulxq 40(%[m]), %[t4], %%rax|mulx rax, %[t4], QWORD PTR [%[m] + 40]}\n\t"
		"{adcxq %[t5], %[t4]|adcx %[t4], %[t5]}\n\t"
		"{adoxq %[t6], %[t4]|adox %[t4], %[t6]}\n\t"
		"{movl $0, %k[t6]|mov %k[t6], 0}\n\t"
		"{movq %%rax, %[t5]|mov %[t5], rax}\n\t"
		"{adcxq %[hi1], %[t5]|adcx %[t5], %[hi1]}\n\t"
		"{adoxq %[t6], %[t5]|adox %[t5], %[t6]}\n\t"
		"{movl $0, %%eax|mov eax, 0}\n\t"
		"{movq %[hi0], %[t6]|mov %[t6], %[hi0]}\n\t"
		"{adcxq %%rax, %[t6]|adcx %[t6], rax}\n\t"
		"{adoxq %%rax, %[t6]|adox %[t6], rax}"
		: [t0] "+&r"(t0), [t1] "+&r"(t1), [t2] "+&r"(t2), [t3] "+&r"(t3), [t4] "+&r"(t4), [t5] "+&r"(t5),
		  [t6] "=&r"(t6), "=&a"(rax_scratch), "=&d"(rdx_scratch)
		: [hi1] "r"(hi1), [hi0] "m"(hi0), [m] "r"(m.limb), [ninv] "m"(ninv), "m"(m)
		: "cc");
}

/** @brief 100% register-resident 384-bit Montgomery multiplication (BMI2+ADX). */
FAST_IO_GNU_ALWAYS_INLINE inline fixed_nat<6> montgomery_mul_x86_6(
	fixed_nat<6> const &a, fixed_nat<6> const &b, fixed_nat<6> const &m, crypto_limb const &ninv) noexcept
{
	crypto_limb t0{}, t1{}, t2{}, t3{}, t4{}, t5{}, t6{};
	montgomery_round_x86_6(t0, t1, t2, t3, t4, t5, t6, a, m, b.limb[0], ninv);
	montgomery_round_x86_6(t0, t1, t2, t3, t4, t5, t6, a, m, b.limb[1], ninv);
	montgomery_round_x86_6(t0, t1, t2, t3, t4, t5, t6, a, m, b.limb[2], ninv);
	montgomery_round_x86_6(t0, t1, t2, t3, t4, t5, t6, a, m, b.limb[3], ninv);
	montgomery_round_x86_6(t0, t1, t2, t3, t4, t5, t6, a, m, b.limb[4], ninv);
	montgomery_round_x86_6(t0, t1, t2, t3, t4, t5, t6, a, m, b.limb[5], ninv);

	crypto_limb s0{t0}, s1{t1}, s2{t2}, s3{t3}, s4{t4}, s5{t5};
	__asm__(
		"{subq 0(%[m]), %[s0]|sub %[s0], QWORD PTR [%[m] + 0]}\n\t"
		"{sbbq 8(%[m]), %[s1]|sbb %[s1], QWORD PTR [%[m] + 8]}\n\t"
		"{sbbq 16(%[m]), %[s2]|sbb %[s2], QWORD PTR [%[m] + 16]}\n\t"
		"{sbbq 24(%[m]), %[s3]|sbb %[s3], QWORD PTR [%[m] + 24]}\n\t"
		"{sbbq 32(%[m]), %[s4]|sbb %[s4], QWORD PTR [%[m] + 32]}\n\t"
		"{sbbq 40(%[m]), %[s5]|sbb %[s5], QWORD PTR [%[m] + 40]}\n\t"
		"{sbbq $0, %[t6]|sbb %[t6], 0}"
		: [s0] "+&r"(s0), [s1] "+&r"(s1), [s2] "+&r"(s2), [s3] "+&r"(s3), [s4] "+&r"(s4), [s5] "+&r"(s5), [t6] "+&r"(t6)
		: [m] "r"(m.limb), "m"(m)
		: "cc");
	__asm__(
		"{testq %[t6], %[t6]|test %[t6], %[t6]}\n\t"
		"{cmovzq %[s0], %[t0]|cmovz %[t0], %[s0]}\n\t"
		"{cmovzq %[s1], %[t1]|cmovz %[t1], %[s1]}\n\t"
		"{cmovzq %[s2], %[t2]|cmovz %[t2], %[s2]}"
		: [t0] "+&r"(t0), [t1] "+&r"(t1), [t2] "+&r"(t2)
		: [s0] "r"(s0), [s1] "r"(s1), [s2] "r"(s2), [t6] "r"(t6)
		: "cc");
	__asm__(
		"{testq %[t6], %[t6]|test %[t6], %[t6]}\n\t"
		"{cmovzq %[s3], %[t3]|cmovz %[t3], %[s3]}\n\t"
		"{cmovzq %[s4], %[t4]|cmovz %[t4], %[s4]}\n\t"
		"{cmovzq %[s5], %[t5]|cmovz %[t5], %[s5]}"
		: [t3] "+&r"(t3), [t4] "+&r"(t4), [t5] "+&r"(t5)
		: [s3] "r"(s3), [s4] "r"(s4), [s5] "r"(s5), [t6] "r"(t6)
		: "cc");
	return {{t0, t1, t2, t3, t4, t5}};
}

#else
// Baseline x86_64 assembly (SSE2 / SSE3 / SSSE3 / SSE4.1 / SSE4.2 / AVX without BMI2+ADX): unrolled MULQ + ADDQ/ADCQ.
#define FAST_IO_MONTGOMERY_X86_BASE

template <::std::size_t Count, unsigned ShiftBytes = 0u>
	requires (Count >= 1u)
FAST_IO_GNU_ALWAYS_INLINE inline crypto_limb montgomery_addmul_count_x86(
	crypto_limb *destination, crypto_limb const *source, crypto_limb multiplier, crypto_limb initial_carry = 0u) noexcept
{
	crypto_limb carry{initial_carry};
	crypto_limb rax_scratch, rdx_scratch;
	__asm__ __volatile__(
		".rept %c[cnt]\n\t"
		"{movq (%[src]), %%rax|mov rax, QWORD PTR [%[src]]}\n\t"
		"{mulq %[mul]|mul %[mul]}\n\t"
		"{addq %[carry], %%rax|add rax, %[carry]}\n\t"
		"{adcq $0, %%rdx|adc rdx, 0}\n\t"
		"{addq %c[shift](%[dst]), %%rax|add rax, QWORD PTR [%[dst] + %c[shift]]}\n\t"
		"{adcq $0, %%rdx|adc rdx, 0}\n\t"
		"{movq %%rax, (%[dst])|mov QWORD PTR [%[dst]], rax}\n\t"
		"{movq %%rdx, %[carry]|mov %[carry], rdx}\n\t"
		"{leaq 8(%[src]), %[src]|lea %[src], [%[src] + 8]}\n\t"
		"{leaq 8(%[dst]), %[dst]|lea %[dst], [%[dst] + 8]}\n\t"
		".endr"
		: [src] "+&r"(source), [dst] "+&r"(destination), [carry] "+&r"(carry),
		  "=&a"(rax_scratch), "=&d"(rdx_scratch)
		: [mul] "r"(multiplier), [cnt] "i"(Count), [shift] "i"(ShiftBytes)
		: "cc", "memory");
	return carry;
}

template <::std::size_t N, bool Reduce = false>
	requires (N >= 4u)
FAST_IO_GNU_ALWAYS_INLINE inline crypto_limb montgomery_addmul_x86(
	crypto_limb *destination, crypto_limb const *source, crypto_limb multiplier) noexcept
{
	if constexpr (Reduce)
	{
		auto const initial{static_cast<crypto_limb>(
			(static_cast<crypto_wide_limb>(*source++) * multiplier + destination[0]) >> crypto_limb_bits)};
		return montgomery_addmul_count_x86<N - 1u, crypto_limb_bytes>(destination, source, multiplier, initial);
	}
	else
	{
		return montgomery_addmul_count_x86<N, 0u>(destination, source, multiplier, 0u);
	}
}

/**
 * @brief Baseline x86_64 (`MULQ`) fused `prod = 2 * prod + sum_i a[i]^2 * 2^(128*i)`.
 */
template <::std::size_t N>
	requires (N >= 4u)
FAST_IO_GNU_ALWAYS_INLINE inline void montgomery_sqr_diag_x86(crypto_limb *prod, crypto_limb const *a) noexcept
{
	crypto_limb d_carry{}, c_carry{}, t0, rax_s, rdx_s;
	__asm__ __volatile__(
		".rept %c[cnt]\n\t"
		"{movq 0(%[a]), %%rax|mov rax, QWORD PTR [%[a] + 0]}\n\t"
		"{mulq %%rax|mul rax}\n\t"
		"{movq 0(%[p]), %[t0]|mov %[t0], QWORD PTR [%[p] + 0]}\n\t"
		"{btq $0, %[dc]|bt %[dc], 0}\n\t"
		"{adcq %[t0], %[t0]|adc %[t0], %[t0]}\n\t"
		"{setc %b[dc]|setc %b[dc]}\n\t"
		"{btq $0, %[cc]|bt %[cc], 0}\n\t"
		"{adcq %[t0], %%rax|adc rax, %[t0]}\n\t"
		"{movq %%rax, 0(%[p])|mov QWORD PTR [%[p] + 0], rax}\n\t"
		"{setc %b[cc]|setc %b[cc]}\n\t"
		"{movq 8(%[p]), %[t0]|mov %[t0], QWORD PTR [%[p] + 8]}\n\t"
		"{btq $0, %[dc]|bt %[dc], 0}\n\t"
		"{adcq %[t0], %[t0]|adc %[t0], %[t0]}\n\t"
		"{setc %b[dc]|setc %b[dc]}\n\t"
		"{btq $0, %[cc]|bt %[cc], 0}\n\t"
		"{adcq %[t0], %%rdx|adc rdx, %[t0]}\n\t"
		"{movq %%rdx, 8(%[p])|mov QWORD PTR [%[p] + 8], rdx}\n\t"
		"{setc %b[cc]|setc %b[cc]}\n\t"
		"{leaq 8(%[a]), %[a]|lea %[a], [%[a] + 8]}\n\t"
		"{leaq 16(%[p]), %[p]|lea %[p], [%[p] + 16]}\n\t"
		".endr"
		: [p] "+&r"(prod), [a] "+&r"(a), [dc] "+&r"(d_carry), [cc] "+&r"(c_carry),
		  [t0] "=&r"(t0), "=&a"(rax_s), "=&d"(rdx_s)
		: [cnt] "i"(N)
		: "cc", "memory");
}
#endif

/**
 * @brief Executes 60 constant-time Bernstein-Yang divsteps in x86_64 GPRs using branchless CMOV (zero secret-dependent branches).
 */
FAST_IO_GNU_ALWAYS_INLINE inline void divsteps_60_x86(
	crypto_limb &f0, crypto_limb &g0, ::std::int64_t &delta,
	::std::int64_t &u, ::std::int64_t &v, ::std::int64_t &q, ::std::int64_t &r) noexcept
{
	crypto_limb t0, t1;
	unsigned cnt{60u};
	__asm__(
		"1:\n\t"
		"{xorl %k[t0], %k[t0]|xor %k[t0], %k[t0]}\n\t"
		"{cmpq %[delta], %[t0]|cmp %[t0], %[delta]}\n\t"
		"{setl %b[t0]|setl %b[t0]}\n\t"
		"{andq %[g0], %[t0]|and %[t0], %[g0]}\n\t"
		"{negq %[t0]|neg %[t0]}\n\t"
		"{xorq %[t0], %[delta]|xor %[delta], %[t0]}\n\t"
		"{subq %[t0], %[delta]|sub %[delta], %[t0]}\n\t"
		"{movq %[f0], %[t1]|mov %[t1], %[f0]}\n\t"
		"{negq %[t1]|neg %[t1]}\n\t"
		"{testq %[t0], %[t0]|test %[t0], %[t0]}\n\t"
		"{cmovnzq %[g0], %[f0]|cmovnz %[f0], %[g0]}\n\t"
		"{cmovnzq %[t1], %[g0]|cmovnz %[g0], %[t1]}\n\t"
		"{movq %[u], %[t1]|mov %[t1], %[u]}\n\t"
		"{negq %[t1]|neg %[t1]}\n\t"
		"{testq %[t0], %[t0]|test %[t0], %[t0]}\n\t"
		"{cmovnzq %[q], %[u]|cmovnz %[u], %[q]}\n\t"
		"{cmovnzq %[t1], %[q]|cmovnz %[q], %[t1]}\n\t"
		"{movq %[v], %[t1]|mov %[t1], %[v]}\n\t"
		"{negq %[t1]|neg %[t1]}\n\t"
		"{testq %[t0], %[t0]|test %[t0], %[t0]}\n\t"
		"{cmovnzq %[r], %[v]|cmovnz %[v], %[r]}\n\t"
		"{cmovnzq %[t1], %[r]|cmovnz %[r], %[t1]}\n\t"
		"{incq %[delta]|inc %[delta]}\n\t"
		"{movq %[g0], %[t0]|mov %[t0], %[g0]}\n\t"
		"{andq $1, %[t0]|and %[t0], 1}\n\t"
		"{negq %[t0]|neg %[t0]}\n\t"
		"{movq %[f0], %[t1]|mov %[t1], %[f0]}\n\t"
		"{andq %[t0], %[t1]|and %[t1], %[t0]}\n\t"
		"{addq %[t1], %[g0]|add %[g0], %[t1]}\n\t"
		"{shrq $1, %[g0]|shr %[g0], 1}\n\t"
		"{movq %[u], %[t1]|mov %[t1], %[u]}\n\t"
		"{andq %[t0], %[t1]|and %[t1], %[t0]}\n\t"
		"{addq %[t1], %[q]|add %[q], %[t1]}\n\t"
		"{movq %[v], %[t1]|mov %[t1], %[v]}\n\t"
		"{andq %[t0], %[t1]|and %[t1], %[t0]}\n\t"
		"{addq %[t1], %[r]|add %[r], %[t1]}\n\t"
		"{addq %[u], %[u]|add %[u], %[u]}\n\t"
		"{addq %[v], %[v]|add %[v], %[v]}\n\t"
		"{decl %k[cnt]|dec %k[cnt]}\n\t"
		"jnz 1b"
		: [f0] "+&r"(f0), [g0] "+&r"(g0), [delta] "+&r"(delta),
		  [u] "+&r"(u), [v] "+&r"(v), [q] "+&r"(q), [r] "+&r"(r),
		  [t0] "=&r"(t0), [t1] "=&r"(t1), [cnt] "+&r"(cnt)
		:
		: "cc");
}

// AVX-512 IFMA / AVX10 / AVX-IFMA 52-bit integer FMA (vpmadd52luq / vpmadd52huq) constant-time Montgomery engine.
#if (defined(__AVX512IFMA__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR512)) || \
	(((defined(__AVX512IFMA__) && defined(__AVX512VL__)) || defined(__AVXIFMA__)) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256))
#define FAST_IO_MONTGOMERY_X86_IFMA

#if defined(__AVX512IFMA__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR512)
using ifma_vec_u64 [[__gnu__::__vector_size__(64)]] = unsigned long long;
inline constexpr ::std::size_t ifma_lanes{8u};
#else
using ifma_vec_u64 [[__gnu__::__vector_size__(32)]] = unsigned long long;
inline constexpr ::std::size_t ifma_lanes{4u};
#endif

FAST_IO_GNU_ALWAYS_INLINE inline ifma_vec_u64 ifma_madd52_lo(ifma_vec_u64 acc, ifma_vec_u64 a, ifma_vec_u64 b) noexcept
{
#if defined(__AVX512IFMA__)
	__asm__("vpmadd52luq {%2, %1, %0|%0, %1, %2}" : "+v"(acc) : "v"(a), "v"(b));
#else
	__asm__("vpmadd52luq {%2, %1, %0|%0, %1, %2}" : "+x"(acc) : "x"(a), "x"(b));
#endif
	return acc;
}

FAST_IO_GNU_ALWAYS_INLINE inline ifma_vec_u64 ifma_madd52_hi(ifma_vec_u64 acc, ifma_vec_u64 a, ifma_vec_u64 b) noexcept
{
#if defined(__AVX512IFMA__)
	__asm__("vpmadd52huq {%2, %1, %0|%0, %1, %2}" : "+v"(acc) : "v"(a), "v"(b));
#else
	__asm__("vpmadd52huq {%2, %1, %0|%0, %1, %2}" : "+x"(acc) : "x"(a), "x"(b));
#endif
	return acc;
}

FAST_IO_GNU_ALWAYS_INLINE inline ifma_vec_u64 ifma_shift_right_1lane(ifma_vec_u64 low_vec, ifma_vec_u64 high_vec) noexcept
{
#if defined(__AVX512IFMA__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR512)
	return __builtin_shufflevector(low_vec, high_vec, 1, 2, 3, 4, 5, 6, 7, 8);
#else
	return __builtin_shufflevector(low_vec, high_vec, 1, 2, 3, 4);
#endif
}

template <::std::size_t N>
	requires (N == 16u || N == 24u || N == 32u)
struct ifma_montgomery_context
{
	static inline constexpr ::std::size_t limbs52{(N * 64u + 51u) / 52u}; // 20, 30, 40
	static inline constexpr ::std::size_t vecs{(limbs52 + ifma_lanes - 1u) / ifma_lanes};
	static inline constexpr ::std::size_t padded_limbs{vecs * ifma_lanes};
	static inline constexpr unsigned extra_bits{static_cast<unsigned>(limbs52 * 52u - N * 64u)}; // 16, 24, 32
	static inline constexpr ::std::uint64_t mask52{(1ULL << 52u) - 1ULL};

	struct elem52
	{
		alignas(sizeof(ifma_vec_u64)) ::std::uint64_t limb[padded_limbs]{};
	};

	elem52 mod52{};
	::std::uint64_t ninv52{};

	FAST_IO_GNU_ALWAYS_INLINE static elem52 unpack_to_52(fixed_nat<N> const &in) noexcept
	{
		elem52 out{};
		for (::std::size_t i{}; i != limbs52; ++i)
		{
			auto const bit_pos{i * 52u};
			auto const w_idx{bit_pos / 64u};
			auto const b_off{static_cast<unsigned>(bit_pos % 64u)};
			::std::uint64_t val{(w_idx < N) ? (in.limb[w_idx] >> b_off) : 0ULL};
			if (b_off > 12u && w_idx + 1u < N)
			{
				val |= in.limb[w_idx + 1u] << (64u - b_off);
			}
			out.limb[i] = val & mask52;
		}
		return out;
	}

	FAST_IO_GNU_ALWAYS_INLINE static fixed_nat<N> pack_to_64(elem52 const &in) noexcept
	{
		fixed_nat<N> out{};
		for (::std::size_t i{}; i != limbs52; ++i)
		{
			auto const bit_pos{i * 52u};
			auto const w_idx{bit_pos / 64u};
			auto const b_off{static_cast<unsigned>(bit_pos % 64u)};
			if (w_idx < N)
			{
				out.limb[w_idx] |= in.limb[i] << b_off;
			}
			if (b_off > 12u && w_idx + 1u < N)
			{
				out.limb[w_idx + 1u] |= in.limb[i] >> (64u - b_off);
			}
		}
		return out;
	}

	FAST_IO_GNU_ALWAYS_INLINE explicit ifma_montgomery_context(fixed_nat<N> const &modulus, crypto_limb ninv64) noexcept
		: mod52(unpack_to_52(modulus)), ninv52(static_cast<::std::uint64_t>(ninv64) & mask52)
	{}

	FAST_IO_GNU_HOT FAST_IO_GNU_FLATTEN elem52 mul(elem52 const &a, elem52 const &b) const noexcept
	{
		ifma_vec_u64 av[vecs], mv[vecs], acc[vecs]{};
		__builtin_memcpy(av, a.limb, sizeof(av));
		__builtin_memcpy(mv, mod52.limb, sizeof(mv));
		ifma_vec_u64 const vzero{};
		ifma_vec_u64 const vmask{vzero + mask52};

		for (::std::size_t i{}; i != limbs52; ++i)
		{
			ifma_vec_u64 const vb{vzero + b.limb[i]};
			ifma_vec_u64 lo[vecs], hi[vecs];
			for (::std::size_t v{}; v != vecs; ++v)
			{
				lo[v] = ifma_madd52_lo(acc[v], av[v], vb);
				hi[v] = ifma_madd52_hi(vzero, av[v], vb);
			}
			::std::uint64_t const q{(static_cast<::std::uint64_t>(lo[0][0]) * ninv52) & mask52};
			ifma_vec_u64 const vq{vzero + q};
			for (::std::size_t v{}; v != vecs; ++v)
			{
				lo[v] = ifma_madd52_lo(lo[v], mv[v], vq);
				hi[v] = ifma_madd52_hi(hi[v], mv[v], vq);
			}
			for (::std::size_t v{}; v != vecs; ++v)
			{
				auto const shifted{(v + 1u < vecs) ? ifma_shift_right_1lane(lo[v], lo[v + 1u]) : ifma_shift_right_1lane(lo[v], vzero)};
				acc[v] = (shifted & vmask) + (lo[v] >> 52u) + hi[v];
			}
		}

		elem52 out{};
		__builtin_memcpy(out.limb, acc, sizeof(acc));
		::std::uint64_t carry{};
		for (::std::size_t i{}; i != limbs52; ++i)
		{
			carry += out.limb[i];
			out.limb[i] = carry & mask52;
			carry >>= 52u;
		}
		// Constant-time conditional subtraction of mod52.
		elem52 diff{};
		::std::uint64_t borrow{};
		for (::std::size_t i{}; i != limbs52; ++i)
		{
			::std::uint64_t const d{out.limb[i] - mod52.limb[i] - borrow};
			borrow = d >> 63u;
			diff.limb[i] = d & mask52;
		}
		auto const take{static_cast<::std::uint64_t>(opaque_crypto_mask(crypto_limb{} - static_cast<crypto_limb>(borrow ^ 1ULL)))};
		ifma_vec_u64 const vtake{vzero + take};
		ifma_vec_u64 ov[vecs], dv[vecs];
		__builtin_memcpy(ov, out.limb, sizeof(ov));
		__builtin_memcpy(dv, diff.limb, sizeof(dv));
		for (::std::size_t v{}; v != vecs; ++v)
		{
			ov[v] ^= (ov[v] ^ dv[v]) & vtake;
		}
		__builtin_memcpy(out.limb, ov, sizeof(ov));
		return out;
	}

	FAST_IO_GNU_ALWAYS_INLINE static void select(elem52 &dst, elem52 const &src, crypto_limb mask) noexcept
	{
		ifma_vec_u64 const vzero{};
		ifma_vec_u64 const vmask{vzero + static_cast<::std::uint64_t>(opaque_crypto_mask(mask))};
		ifma_vec_u64 dv[vecs], sv[vecs];
		__builtin_memcpy(dv, dst.limb, sizeof(dv));
		__builtin_memcpy(sv, src.limb, sizeof(sv));
		for (::std::size_t v{}; v != vecs; ++v)
		{
			dv[v] ^= (dv[v] ^ sv[v]) & vmask;
		}
		__builtin_memcpy(dst.limb, dv, sizeof(dv));
	}
};
#endif

#endif
