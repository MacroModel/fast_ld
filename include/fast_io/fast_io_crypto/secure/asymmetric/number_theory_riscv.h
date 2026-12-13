#pragma once

#if defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(__riscv) && (__riscv_xlen == 64) && \
	defined(__riscv_mul) && defined(__SIZEOF_INT128__) && (defined(__clang__) || defined(__GNUC__))
#define FAST_IO_MONTGOMERY_RISCV64

/** @brief Single limb RV64M `(carry_out : lo_out) = s * mul + carry + d` using branchless SLTU carries. */
FAST_IO_GNU_ALWAYS_INLINE inline void rv64_madd_limb(
	crypto_limb &lo_out, crypto_limb &carry, crypto_limb s, crypto_limb mul, crypto_limb d) noexcept
{
	crypto_limb lo, hi, c1;
	__asm__(
		"mul %[lo], %[s], %[mul]\n\t"
		"mulhu %[hi], %[s], %[mul]\n\t"
		"add %[lo], %[lo], %[carry]\n\t"
		"sltu %[c1], %[lo], %[carry]\n\t"
		"add %[hi], %[hi], %[c1]\n\t"
		"add %[lo], %[lo], %[d]\n\t"
		"sltu %[c1], %[lo], %[d]\n\t"
		"add %[carry], %[hi], %[c1]"
		: [lo] "=&r"(lo), [hi] "=&r"(hi), [c1] "=&r"(c1), [carry] "+&r"(carry)
		: [s] "r"(s), [mul] "r"(mul), [d] "r"(d));
	lo_out = lo;
}

template <::std::size_t Count, unsigned ShiftLimbs = 0u>
	requires (Count >= 1u)
FAST_IO_GNU_ALWAYS_INLINE inline crypto_limb montgomery_addmul_count_rv64(
	crypto_limb *destination, crypto_limb const *source, crypto_limb multiplier, crypto_limb initial_carry = 0u) noexcept
{
	crypto_limb carry{initial_carry};
	[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept {
		(rv64_madd_limb(destination[I], carry, source[I], multiplier, destination[I + ShiftLimbs]), ...);
	}(::std::make_index_sequence<Count>{});
	return carry;
}

template <::std::size_t N, bool Reduce = false>
	requires (N >= 4u)
FAST_IO_GNU_ALWAYS_INLINE inline crypto_limb montgomery_addmul_rv64(
	crypto_limb *destination, crypto_limb const *source, crypto_limb multiplier) noexcept
{
	if constexpr (Reduce)
	{
		crypto_limb dummy;
		crypto_limb carry{};
		rv64_madd_limb(dummy, carry, source[0], multiplier, destination[0]);
		return montgomery_addmul_count_rv64<N - 1u, 1u>(destination, source + 1u, multiplier, carry);
	}
	else
	{
		return montgomery_addmul_count_rv64<N, 0u>(destination, source, multiplier, 0u);
	}
}

/** @brief 100% register-resident 256-bit CIOS Montgomery multiplication on RV64M. */
FAST_IO_GNU_ALWAYS_INLINE inline fixed_nat<4> montgomery_mul_rv64_4(
	fixed_nat<4> const &a, fixed_nat<4> const &b, fixed_nat<4> const &m, crypto_limb ninv) noexcept
{
	crypto_limb const a0{a.limb[0]}, a1{a.limb[1]}, a2{a.limb[2]}, a3{a.limb[3]};
	crypto_limb const m0{m.limb[0]}, m1{m.limb[1]}, m2{m.limb[2]}, m3{m.limb[3]};
	crypto_limb t0{}, t1{}, t2{}, t3{}, t4{};

	for (unsigned i{}; i != 4u; ++i)
	{
		crypto_limb const bi{b.limb[i]};
		crypto_limb carry{};
		rv64_madd_limb(t0, carry, a0, bi, t0);
		rv64_madd_limb(t1, carry, a1, bi, t1);
		rv64_madd_limb(t2, carry, a2, bi, t2);
		rv64_madd_limb(t3, carry, a3, bi, t3);
		crypto_limb const top_lo{t4 + carry};
		crypto_limb const top_hi{static_cast<crypto_limb>(top_lo < carry)};

		crypto_limb const q{t0 * ninv};
		crypto_limb dummy;
		carry = 0;
		rv64_madd_limb(dummy, carry, m0, q, t0);
		rv64_madd_limb(t0, carry, m1, q, t1);
		rv64_madd_limb(t1, carry, m2, q, t2);
		rv64_madd_limb(t2, carry, m3, q, t3);
		t3 = top_lo + carry;
		t4 = top_hi + static_cast<crypto_limb>(t3 < carry);
	}

	fixed_nat<4> cand{{t0, t1, t2, t3}}, red;
	auto const borrow{nat_sub(cand, m, red)};
	nat_select(cand, red, crypto_limb{} - (t4 | (borrow ^ 1u)));
	return cand;
}

/** @brief 100% register-resident 384-bit CIOS Montgomery multiplication on RV64M (31 GPRs). */
FAST_IO_GNU_ALWAYS_INLINE inline fixed_nat<6> montgomery_mul_rv64_6(
	fixed_nat<6> const &a, fixed_nat<6> const &b, fixed_nat<6> const &m, crypto_limb ninv) noexcept
{
	crypto_limb const a0{a.limb[0]}, a1{a.limb[1]}, a2{a.limb[2]}, a3{a.limb[3]}, a4{a.limb[4]}, a5{a.limb[5]};
	crypto_limb const m0{m.limb[0]}, m1{m.limb[1]}, m2{m.limb[2]}, m3{m.limb[3]}, m4{m.limb[4]}, m5{m.limb[5]};
	crypto_limb t0{}, t1{}, t2{}, t3{}, t4{}, t5{}, t6{};

	for (unsigned i{}; i != 6u; ++i)
	{
		crypto_limb const bi{b.limb[i]};
		crypto_limb carry{};
		rv64_madd_limb(t0, carry, a0, bi, t0);
		rv64_madd_limb(t1, carry, a1, bi, t1);
		rv64_madd_limb(t2, carry, a2, bi, t2);
		rv64_madd_limb(t3, carry, a3, bi, t3);
		rv64_madd_limb(t4, carry, a4, bi, t4);
		rv64_madd_limb(t5, carry, a5, bi, t5);
		crypto_limb const top_lo{t6 + carry};
		crypto_limb const top_hi{static_cast<crypto_limb>(top_lo < carry)};

		crypto_limb const q{t0 * ninv};
		crypto_limb dummy;
		carry = 0;
		rv64_madd_limb(dummy, carry, m0, q, t0);
		rv64_madd_limb(t0, carry, m1, q, t1);
		rv64_madd_limb(t1, carry, m2, q, t2);
		rv64_madd_limb(t2, carry, m3, q, t3);
		rv64_madd_limb(t3, carry, m4, q, t4);
		rv64_madd_limb(t4, carry, m5, q, t5);
		t5 = top_lo + carry;
		t6 = top_hi + static_cast<crypto_limb>(t5 < carry);
	}

	fixed_nat<6> cand{{t0, t1, t2, t3, t4, t5}}, red;
	auto const borrow{nat_sub(cand, m, red)};
	nat_select(cand, red, crypto_limb{} - (t6 | (borrow ^ 1u)));
	return cand;
}

/** @brief Executes 60 constant-time Bernstein-Yang divsteps in RV64 GPRs with zero secret-dependent branches. */
FAST_IO_GNU_ALWAYS_INLINE inline void divsteps_60_rv64(
	crypto_limb &f0, crypto_limb &g0, ::std::int64_t &delta,
	::std::int64_t &u, ::std::int64_t &v, ::std::int64_t &q, ::std::int64_t &r) noexcept
{
	crypto_limb t0, t1, t2;
	unsigned cnt{60u};
	__asm__(
		"1:\n\t"
		"slt %[t0], zero, %[delta]\n\t"
		"and %[t0], %[t0], %[g0]\n\t"
		"neg %[t0], %[t0]\n\t"
		"xor %[delta], %[delta], %[t0]\n\t"
		"sub %[delta], %[delta], %[t0]\n\t"
		"neg %[t1], %[f0]\n\t"
		"xor %[t2], %[f0], %[g0]\n\t"
		"and %[t2], %[t2], %[t0]\n\t"
		"xor %[f0], %[f0], %[t2]\n\t"
		"xor %[t1], %[t1], %[g0]\n\t"
		"and %[t1], %[t1], %[t0]\n\t"
		"xor %[g0], %[g0], %[t1]\n\t"
		"neg %[t1], %[u]\n\t"
		"xor %[t2], %[u], %[q]\n\t"
		"and %[t2], %[t2], %[t0]\n\t"
		"xor %[u], %[u], %[t2]\n\t"
		"xor %[t1], %[t1], %[q]\n\t"
		"and %[t1], %[t1], %[t0]\n\t"
		"xor %[q], %[q], %[t1]\n\t"
		"neg %[t1], %[v]\n\t"
		"xor %[t2], %[v], %[r]\n\t"
		"and %[t2], %[t2], %[t0]\n\t"
		"xor %[v], %[v], %[t2]\n\t"
		"xor %[t1], %[t1], %[r]\n\t"
		"and %[t1], %[t1], %[t0]\n\t"
		"xor %[r], %[r], %[t1]\n\t"
		"addi %[delta], %[delta], 1\n\t"
		"andi %[t0], %[g0], 1\n\t"
		"neg %[t0], %[t0]\n\t"
		"and %[t1], %[f0], %[t0]\n\t"
		"add %[g0], %[g0], %[t1]\n\t"
		"srli %[g0], %[g0], 1\n\t"
		"and %[t1], %[u], %[t0]\n\t"
		"add %[q], %[q], %[t1]\n\t"
		"and %[t1], %[v], %[t0]\n\t"
		"add %[r], %[r], %[t1]\n\t"
		"slli %[u], %[u], 1\n\t"
		"slli %[v], %[v], 1\n\t"
		"addiw %[cnt], %[cnt], -1\n\t"
		"bnez %[cnt], 1b"
		: [f0] "+&r"(f0), [g0] "+&r"(g0), [delta] "+&r"(delta),
		  [u] "+&r"(u), [v] "+&r"(v), [q] "+&r"(q), [r] "+&r"(r),
		  [t0] "=&r"(t0), [t1] "=&r"(t1), [t2] "=&r"(t2), [cnt] "+&r"(cnt));
}

#endif
