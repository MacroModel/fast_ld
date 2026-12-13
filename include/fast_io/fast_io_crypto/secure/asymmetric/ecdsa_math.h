#pragma once

#include "ecdsa_parameters.h"
#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure::details
{

#if defined(__SIZEOF_INT128__) && SIZE_MAX > UINT32_MAX
/**
 * @brief Specialized constant-time Mersenne prime field arithmetic for NIST P-521 (p = 2^521 - 1).
 * @details Uses 9 limbs in little-endian radix 2^58 (limbs 0..7 have 58 bits, limb 8 has 57 bits;
 * 8 * 58 + 57 = 521). Since 9 * 58 = 522, 2^522 = 2 * 2^521 == 2 (mod 2^521 - 1). Field products
 * take 81 64x64->128 multiplications and squarings take 45 multiplications with zero Montgomery pass.
 */
struct mersenne521_field
{
	using value = fixed_nat<9>;
	static inline constexpr crypto_limb mask58{(crypto_limb{1} << 58u) - 1u};
	static inline constexpr crypto_limb mask57{(crypto_limb{1} << 57u) - 1u};
	static inline constexpr value one{{1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u}};

	/** @brief Folds wide accumulators into quasi-reduced radix-2^58 limbs (< 2^58 + 8192). */
	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr value carry_wide(
		crypto_wide_limb t0, crypto_wide_limb t1, crypto_wide_limb t2,
		crypto_wide_limb t3, crypto_wide_limb t4, crypto_wide_limb t5,
		crypto_wide_limb t6, crypto_wide_limb t7, crypto_wide_limb t8) noexcept
	{
		t1 += t0 >> 58u; crypto_limb r0{static_cast<crypto_limb>(t0) & mask58};
		t2 += t1 >> 58u; crypto_limb r1{static_cast<crypto_limb>(t1) & mask58};
		t3 += t2 >> 58u; crypto_limb const r2{static_cast<crypto_limb>(t2) & mask58};
		t4 += t3 >> 58u; crypto_limb const r3{static_cast<crypto_limb>(t3) & mask58};
		t5 += t4 >> 58u; crypto_limb const r4{static_cast<crypto_limb>(t4) & mask58};
		t6 += t5 >> 58u; crypto_limb const r5{static_cast<crypto_limb>(t5) & mask58};
		t7 += t6 >> 58u; crypto_limb const r6{static_cast<crypto_limb>(t6) & mask58};
		t8 += t7 >> 58u; crypto_limb const r7{static_cast<crypto_limb>(t7) & mask58};
		crypto_limb const r8{static_cast<crypto_limb>(t8) & mask57};
		crypto_wide_limb const wrap{static_cast<crypto_wide_limb>(r0) + (t8 >> 57u)};
		r0 = static_cast<crypto_limb>(wrap) & mask58;
		r1 += static_cast<crypto_limb>(wrap >> 58u);
		return {{r0, r1, r2, r3, r4, r5, r6, r7, r8}};
	}

	/** @brief Reduces any radix-2^58 value to its unique canonical representative in [0, 2^521 - 1). */
	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr value canonicalize(value a) noexcept
	{
		for (unsigned pass{}; pass != 2u; ++pass)
		{
			for (unsigned i{}; i != 8u; ++i)
			{
				a.limb[i + 1u] += a.limb[i] >> 58u;
				a.limb[i] &= mask58;
			}
			auto const fold{a.limb[8] >> 57u};
			a.limb[8] &= mask57;
			a.limb[0] += fold;
		}
		// Map 2^521 - 1 to 0 in constant time by testing whether a + 1 overflows bit 521.
		crypto_limb q{1u};
		for (unsigned i{}; i != 8u; ++i) { q = (a.limb[i] + q) >> 58u; }
		q = opaque_crypto_mask((a.limb[8] + q) >> 57u);
		a.limb[0] += q;
		for (unsigned i{}; i != 8u; ++i)
		{
			a.limb[i + 1u] += a.limb[i] >> 58u;
			a.limb[i] &= mask58;
		}
		a.limb[8] &= mask57;
		return a;
	}

	/** @brief Unpacks a 64-bit-limb normal residue into radix-2^58. */
	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr value encode(value const &normal) noexcept
	{
		return {{
			normal.limb[0] & mask58,
			((normal.limb[0] >> 58u) | (normal.limb[1] << 6u)) & mask58,
			((normal.limb[1] >> 52u) | (normal.limb[2] << 12u)) & mask58,
			((normal.limb[2] >> 46u) | (normal.limb[3] << 18u)) & mask58,
			((normal.limb[3] >> 40u) | (normal.limb[4] << 24u)) & mask58,
			((normal.limb[4] >> 34u) | (normal.limb[5] << 30u)) & mask58,
			((normal.limb[5] >> 28u) | (normal.limb[6] << 36u)) & mask58,
			((normal.limb[6] >> 22u) | (normal.limb[7] << 42u)) & mask58,
			((normal.limb[7] >> 16u) | (normal.limb[8] << 48u)) & mask57}};
	}

	/** @brief Canonicalizes and packs a radix-2^58 element back into 64-bit limbs. */
	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr value decode(value const &encoded) noexcept
	{
		auto const w{canonicalize(encoded)};
		return {{
			w.limb[0] | (w.limb[1] << 58u),
			(w.limb[1] >> 6u) | (w.limb[2] << 52u),
			(w.limb[2] >> 12u) | (w.limb[3] << 46u),
			(w.limb[3] >> 18u) | (w.limb[4] << 40u),
			(w.limb[4] >> 24u) | (w.limb[5] << 34u),
			(w.limb[5] >> 30u) | (w.limb[6] << 28u),
			(w.limb[6] >> 36u) | (w.limb[7] << 22u),
			(w.limb[7] >> 42u) | (w.limb[8] << 16u),
			w.limb[8] >> 48u}};
	}

	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr value add(value const &a, value const &b) noexcept
	{
		value out;
		for (unsigned i{}; i != 8u; ++i)
		{
			auto const s{a.limb[i] + b.limb[i] + (i == 0u ? 0u : out.limb[i])};
			out.limb[i] = s & mask58;
			out.limb[i + 1u] = s >> 58u;
		}
		auto const top{a.limb[8] + b.limb[8] + out.limb[8]};
		out.limb[8] = top & mask57;
		out.limb[0] += top >> 57u;
		out.limb[1] += out.limb[0] >> 58u;
		out.limb[0] &= mask58;
		return out;
	}

	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr value sub(value const &a, value const &b) noexcept
	{
		// Add 4 * p521 before subtracting so inputs up to < 2 * 2^58 stay non-negative.
		value out;
		crypto_limb carry{};
		for (unsigned i{}; i != 8u; ++i)
		{
			auto const s{(4u * mask58) + a.limb[i] - b.limb[i] + carry};
			out.limb[i] = s & mask58;
			carry = s >> 58u;
		}
		auto const top{(4u * mask57) + a.limb[8] - b.limb[8] + carry};
		out.limb[8] = top & mask57;
		out.limb[0] += top >> 57u;
		out.limb[1] += out.limb[0] >> 58u;
		out.limb[0] &= mask58;
		return out;
	}

	FAST_IO_GNU_HOT static inline constexpr value mul(value const &a, value const &b) noexcept
	{
		using wide = crypto_wide_limb;
		auto const a0{a.limb[0]}, a1{a.limb[1]}, a2{a.limb[2]}, a3{a.limb[3]}, a4{a.limb[4]};
		auto const a5{a.limb[5]}, a6{a.limb[6]}, a7{a.limb[7]}, a8{a.limb[8]};
		auto const b0{b.limb[0]}, b1{b.limb[1]}, b2{b.limb[2]}, b3{b.limb[3]}, b4{b.limb[4]};
		auto const b5{b.limb[5]}, b6{b.limb[6]}, b7{b.limb[7]}, b8{b.limb[8]};
		auto const B1{b1 * 2u}, B2{b2 * 2u}, B3{b3 * 2u}, B4{b4 * 2u};
		auto const B5{b5 * 2u}, B6{b6 * 2u}, B7{b7 * 2u}, B8{b8 * 2u};

		wide const t0{wide(a0)*b0 + wide(a1)*B8 + wide(a2)*B7 + wide(a3)*B6 + wide(a4)*B5 + wide(a5)*B4 + wide(a6)*B3 + wide(a7)*B2 + wide(a8)*B1};
		wide const t1{wide(a0)*b1 + wide(a1)*b0 + wide(a2)*B8 + wide(a3)*B7 + wide(a4)*B6 + wide(a5)*B5 + wide(a6)*B4 + wide(a7)*B3 + wide(a8)*B2};
		wide const t2{wide(a0)*b2 + wide(a1)*b1 + wide(a2)*b0 + wide(a3)*B8 + wide(a4)*B7 + wide(a5)*B6 + wide(a6)*B5 + wide(a7)*B4 + wide(a8)*B3};
		wide const t3{wide(a0)*b3 + wide(a1)*b2 + wide(a2)*b1 + wide(a3)*b0 + wide(a4)*B8 + wide(a5)*B7 + wide(a6)*B6 + wide(a7)*B5 + wide(a8)*B4};
		wide const t4{wide(a0)*b4 + wide(a1)*b3 + wide(a2)*b2 + wide(a3)*b1 + wide(a4)*b0 + wide(a5)*B8 + wide(a6)*B7 + wide(a7)*B6 + wide(a8)*B5};
		wide const t5{wide(a0)*b5 + wide(a1)*b4 + wide(a2)*b3 + wide(a3)*b2 + wide(a4)*b1 + wide(a5)*b0 + wide(a6)*B8 + wide(a7)*B7 + wide(a8)*B6};
		wide const t6{wide(a0)*b6 + wide(a1)*b5 + wide(a2)*b4 + wide(a3)*b3 + wide(a4)*b2 + wide(a5)*b1 + wide(a6)*b0 + wide(a7)*B8 + wide(a8)*B7};
		wide const t7{wide(a0)*b7 + wide(a1)*b6 + wide(a2)*b5 + wide(a3)*b4 + wide(a4)*b3 + wide(a5)*b2 + wide(a6)*b1 + wide(a7)*b0 + wide(a8)*B8};
		wide const t8{wide(a0)*b8 + wide(a1)*b7 + wide(a2)*b6 + wide(a3)*b5 + wide(a4)*b4 + wide(a5)*b3 + wide(a6)*b2 + wide(a7)*b1 + wide(a8)*b0};
		return carry_wide(t0, t1, t2, t3, t4, t5, t6, t7, t8);
	}

	FAST_IO_GNU_HOT static inline constexpr value sqr(value const &a) noexcept
	{
		using wide = crypto_wide_limb;
		auto const a0{a.limb[0]}, a1{a.limb[1]}, a2{a.limb[2]}, a3{a.limb[3]}, a4{a.limb[4]};
		auto const a5{a.limb[5]}, a6{a.limb[6]}, a7{a.limb[7]}, a8{a.limb[8]};
		auto const d0{a0 * 2u}, d1{a1 * 2u}, d2{a2 * 2u}, d3{a3 * 2u};
		auto const q1{a1 * 4u}, q2{a2 * 4u}, q3{a3 * 4u}, q4{a4 * 4u}, q5{a5 * 4u}, q6{a6 * 4u};

		wide const t0{wide(a0)*a0 + wide(q1)*a8 + wide(q2)*a7 + wide(q3)*a6 + wide(q4)*a5};
		wide const t1{wide(d0)*a1 + wide(q2)*a8 + wide(q3)*a7 + wide(q4)*a6 + wide(a5 * 2u)*a5};
		wide const t2{wide(d0)*a2 + wide(a1)*a1 + wide(q3)*a8 + wide(q4)*a7 + wide(q5)*a6};
		wide const t3{wide(d0)*a3 + wide(d1)*a2 + wide(q4)*a8 + wide(q5)*a7 + wide(a6 * 2u)*a6};
		wide const t4{wide(d0)*a4 + wide(d1)*a3 + wide(a2)*a2 + wide(q5)*a8 + wide(q6)*a7};
		wide const t5{wide(d0)*a5 + wide(d1)*a4 + wide(d2)*a3 + wide(q6)*a8 + wide(a7 * 2u)*a7};
		wide const t6{wide(d0)*a6 + wide(d1)*a5 + wide(d2)*a4 + wide(a3)*a3 + wide(a7 * 4u)*a8};
		wide const t7{wide(d0)*a7 + wide(d1)*a6 + wide(d2)*a5 + wide(d3)*a4 + wide(a8 * 2u)*a8};
		wide const t8{wide(d0)*a8 + wide(d1)*a7 + wide(d2)*a6 + wide(d3)*a5 + wide(a4)*a4};
		return carry_wide(t0, t1, t2, t3, t4, t5, t6, t7, t8);
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE static inline constexpr crypto_limb is_zero(value const &a) noexcept
	{
		return nat_zero(canonicalize(a));
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE static inline constexpr crypto_limb is_equal(value const &a, value const &b) noexcept
	{
		return nat_equal(canonicalize(a), canonicalize(b));
	}

	static inline constexpr montgomery_modulus<9> prime_mont{ecdsa_parameters<ecdsa_curve::p521>::prime};

	FAST_IO_GNU_HOT static inline constexpr value invert_public_prime(value const &a) noexcept
	{
		return encode(prime_mont.decode(prime_mont.invert_public_odd(decode(a))));
	}

	/** @brief Constant-time inversion via p521 - 2 = 2^521 - 3 addition chain (520S + 12M) or safegcd at runtime. */
	template <bool PublicModulus>
	FAST_IO_GNU_HOT static inline constexpr value invert_prime(value const &a) noexcept
	{
		if constexpr (PublicModulus)
		{
			if (!::std::is_constant_evaluated())
			{
				auto norm{decode(a)};
				auto inv_mont{prime_mont.invert_odd(norm)};
				auto inv_norm{prime_mont.decode(inv_mont)};
				auto const res{encode(inv_norm)};
				::fast_io::secure_clear(&norm, sizeof(norm));
				::fast_io::secure_clear(&inv_mont, sizeof(inv_mont));
				::fast_io::secure_clear(&inv_norm, sizeof(inv_norm));
				return res;
			}
		}
		auto sq_n = [](value v, unsigned count) constexpr noexcept {
			for (unsigned i{}; i != count; ++i) { v = sqr(v); }
			return v;
		};
		// 2^521 - 3 = (2^519 - 1) * 4 + 1; 519 = 256 + 256 + 4 + 2 + 1.
		auto const x2{mul(sqr(a), a)};
		auto const x4{mul(sq_n(x2, 2u), x2)};
		auto const x7{mul(sq_n(x4, 3u), mul(sqr(x2), a))};
		auto const x8{mul(sqr(x7), a)};
		auto const x16{mul(sq_n(x8, 8u), x8)};
		auto const x32{mul(sq_n(x16, 16u), x16)};
		auto const x64{mul(sq_n(x32, 32u), x32)};
		auto const x128{mul(sq_n(x64, 64u), x64)};
		auto const x256{mul(sq_n(x128, 128u), x128)};
		auto const x512{mul(sq_n(x256, 256u), x256)};
		auto const x519{mul(sq_n(x512, 7u), x7)};
		return mul(sq_n(x519, 2u), a);
	}
};
#define FAST_IO_ECDSA_MERSENNE521_ACTIVE
#endif

#if defined(__SIZEOF_INT128__) && SIZE_MAX > UINT32_MAX
/**
 * @brief Specialized constant-time Montgomery field for NIST P-256 (p = 2^256 - 2^224 + 2^192 + 2^96 - 1).
 * @details Since -p^-1 == 1 (mod 2^64) and p = (2^64 - 2^32 + 1)*2^192 + (2^32 - 1)*2^64 + (2^64 - 1),
 * (t0 + t0 * p) / 2^64 = (t0 << 32) + (t0 >> 32)*2^64 + t0*(2^64 - 2^32 + 1)*2^128 identically for all
 * 64-bit limbs t0. This eliminates all 20 64x64->128 multiplications from every Montgomery reduction,
 * leaving only 16 multiplications for `mul` and 10 multiplications for `sqr` while producing bit-identical
 * Montgomery residues to `montgomery_modulus<4>`.
 */
struct p256_montgomery_field : montgomery_modulus<4>
{
	using base = montgomery_modulus<4>;
	using value = fixed_nat<4>;

	constexpr explicit p256_montgomery_field(value const &prime) noexcept : base(prime) {}

	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr void redc_step(
		crypto_limb &t0, crypto_limb &t1, crypto_limb &t2, crypto_limb &t3, crypto_limb &t4,
		crypto_limb up) noexcept
	{
		crypto_limb const lo32{t0 << 32u}, hi32{t0 >> 32u};
		crypto_limb const d2{t0 - lo32};
		crypto_limb const d3{t0 - hi32 - static_cast<crypto_limb>(t0 < lo32)};
		crypto_wide_limb acc{static_cast<crypto_wide_limb>(t1) + lo32};
		t0 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(t2) + hi32;
		t1 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(t3) + d2;
		t2 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(t4) + d3 + up;
		t3 = static_cast<crypto_limb>(acc);
		t4 = static_cast<crypto_limb>(acc >> 64u);
	}

	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value finish_redc(
		crypto_limb r0, crypto_limb r1, crypto_limb r2, crypto_limb r3,
		crypto_limb r4, crypto_limb r5, crypto_limb r6, crypto_limb r7) const noexcept
	{
		crypto_limb t4{};
		redc_step(r0, r1, r2, r3, t4, r4);
		redc_step(r0, r1, r2, r3, t4, r5);
		redc_step(r0, r1, r2, r3, t4, r6);
		redc_step(r0, r1, r2, r3, t4, r7);
#if (defined(__x86_64__) && defined(__BMI2__) && defined(__ADX__) && (defined(__GNUC__) || defined(__clang__)))
		if (!::std::is_constant_evaluated())
		{
			return montgomery_reduce_x86_4(r0, r1, r2, r3, t4, this->modulus);
		}
#endif
		value candidate{{r0, r1, r2, r3}}, reduced;
		auto const borrow{nat_sub(candidate, this->modulus, reduced)};
		nat_select(candidate, reduced, ct_zero_mask(t4 ^ borrow));
		return candidate;
	}

	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value mul(value const &a, value const &b) const noexcept
	{
		auto const a0{a.limb[0]}, a1{a.limb[1]}, a2{a.limb[2]}, a3{a.limb[3]};
		auto const b0{b.limb[0]}, b1{b.limb[1]}, b2{b.limb[2]}, b3{b.limb[3]};

		crypto_wide_limb acc{static_cast<crypto_wide_limb>(a0) * b0};
		crypto_limb const r0{static_cast<crypto_limb>(acc)};
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(a1) * b0;
		crypto_limb r1{static_cast<crypto_limb>(acc)};
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(a2) * b0;
		crypto_limb r2{static_cast<crypto_limb>(acc)};
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(a3) * b0;
		crypto_limb r3{static_cast<crypto_limb>(acc)};
		crypto_limb r4{static_cast<crypto_limb>(acc >> 64u)};

		acc = static_cast<crypto_wide_limb>(r1) + static_cast<crypto_wide_limb>(a0) * b1;
		r1 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r2) + static_cast<crypto_wide_limb>(a1) * b1;
		r2 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r3) + static_cast<crypto_wide_limb>(a2) * b1;
		r3 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r4) + static_cast<crypto_wide_limb>(a3) * b1;
		r4 = static_cast<crypto_limb>(acc);
		crypto_limb r5{static_cast<crypto_limb>(acc >> 64u)};

		acc = static_cast<crypto_wide_limb>(r2) + static_cast<crypto_wide_limb>(a0) * b2;
		r2 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r3) + static_cast<crypto_wide_limb>(a1) * b2;
		r3 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r4) + static_cast<crypto_wide_limb>(a2) * b2;
		r4 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r5) + static_cast<crypto_wide_limb>(a3) * b2;
		r5 = static_cast<crypto_limb>(acc);
		crypto_limb r6{static_cast<crypto_limb>(acc >> 64u)};

		acc = static_cast<crypto_wide_limb>(r3) + static_cast<crypto_wide_limb>(a0) * b3;
		r3 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r4) + static_cast<crypto_wide_limb>(a1) * b3;
		r4 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r5) + static_cast<crypto_wide_limb>(a2) * b3;
		r5 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r6) + static_cast<crypto_wide_limb>(a3) * b3;
		r6 = static_cast<crypto_limb>(acc);
		crypto_limb const r7{static_cast<crypto_limb>(acc >> 64u)};

		return finish_redc(r0, r1, r2, r3, r4, r5, r6, r7);
	}

	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value sqr(value const &a) const noexcept
	{
		auto const a0{a.limb[0]}, a1{a.limb[1]}, a2{a.limb[2]}, a3{a.limb[3]};

		crypto_wide_limb acc{static_cast<crypto_wide_limb>(a0) * a1};
		crypto_limb r1{static_cast<crypto_limb>(acc)};
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(a0) * a2;
		crypto_limb r2{static_cast<crypto_limb>(acc)};
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(a0) * a3;
		crypto_limb r3{static_cast<crypto_limb>(acc)};
		crypto_limb r4{static_cast<crypto_limb>(acc >> 64u)};

		acc = static_cast<crypto_wide_limb>(r3) + static_cast<crypto_wide_limb>(a1) * a2;
		r3 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + static_cast<crypto_wide_limb>(r4) + static_cast<crypto_wide_limb>(a1) * a3;
		r4 = static_cast<crypto_limb>(acc);
		crypto_limb r5{static_cast<crypto_limb>(acc >> 64u)};

		acc = static_cast<crypto_wide_limb>(r5) + static_cast<crypto_wide_limb>(a2) * a3;
		r5 = static_cast<crypto_limb>(acc);
		crypto_limb r6{static_cast<crypto_limb>(acc >> 64u)};

		crypto_limb r7{r6 >> 63u};
		r6 = (r6 << 1u) | (r5 >> 63u);
		r5 = (r5 << 1u) | (r4 >> 63u);
		r4 = (r4 << 1u) | (r3 >> 63u);
		r3 = (r3 << 1u) | (r2 >> 63u);
		r2 = (r2 << 1u) | (r1 >> 63u);
		r1 <<= 1u;

		acc = static_cast<crypto_wide_limb>(a0) * a0;
		crypto_limb const r0{static_cast<crypto_limb>(acc)};
		acc = (acc >> 64u) + r1;
		r1 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + r2 + static_cast<crypto_wide_limb>(a1) * a1;
		r2 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + r3;
		r3 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + r4 + static_cast<crypto_wide_limb>(a2) * a2;
		r4 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + r5;
		r5 = static_cast<crypto_limb>(acc);
		acc = (acc >> 64u) + r6 + static_cast<crypto_wide_limb>(a3) * a3;
		r6 = static_cast<crypto_limb>(acc);
		r7 += static_cast<crypto_limb>(acc >> 64u);

		return finish_redc(r0, r1, r2, r3, r4, r5, r6, r7);
	}
};
#define FAST_IO_ECDSA_P256_SOLINAS_ACTIVE
#endif

/**
 * @brief Implements prime-field operations for the NIST cofactor-one groups.
 * @details Jacobian points represent x=X/Z^2 and y=Y/Z^3, with Z=0 for infinity.
 * Secret fixed-base scalar multiplication uses an 8-column affine twin-comb with
 * constant-time SIMD full-table scans and mixed Jacobian-Affine addition.
 */
template <ecdsa_curve Curve>
struct ecdsa_math
{
	using params = ecdsa_parameters<Curve>;
	using number = crypto_uint<params::bits>;
#if defined(FAST_IO_ECDSA_MERSENNE521_ACTIVE)
	static inline constexpr auto make_field() noexcept
	{
		if constexpr (Curve == ecdsa_curve::p521) { return mersenne521_field{}; }
#if defined(FAST_IO_ECDSA_P256_SOLINAS_ACTIVE)
		else if constexpr (Curve == ecdsa_curve::p256) { return p256_montgomery_field{params::prime}; }
#endif
		else { return montgomery_modulus{params::prime}; }
	}
	static inline constexpr auto field{make_field()};
#else
	static inline constexpr montgomery_modulus field{params::prime};
#endif
	static inline constexpr montgomery_modulus order{params::order};

	static_assert([]() noexcept {
		number doubled;
		auto const carry{nat_add(params::order, params::order, doubled)};
		return nat_less(params::order, params::prime) && (carry || nat_less(params::prime, doubled));
	}());

	struct point
	{
		number x, y, z;
	};

	struct affine_point
	{
		number x, y;
	};

	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr crypto_limb field_zero(number const &v) noexcept
	{
#if defined(FAST_IO_ECDSA_MERSENNE521_ACTIVE)
		if constexpr (Curve == ecdsa_curve::p521) { return field.is_zero(v); }
#endif
		return nat_zero(v);
	}

	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr crypto_limb field_equal(number const &a, number const &b) noexcept
	{
#if defined(FAST_IO_ECDSA_MERSENNE521_ACTIVE)
		if constexpr (Curve == ecdsa_curve::p521) { return field.is_equal(a, b); }
#endif
		return nat_equal(a, b);
	}

	static inline constexpr point generator{field.encode(params::gx), field.encode(params::gy), field.one};
	static inline constexpr number coefficient{field.encode(params::coefficient)};

	/** @brief Selects a Jacobian point componentwise, including the infinity encoding. */
	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr void select(point &out, point const &other, crypto_limb mask) noexcept
	{
		nat_select(out.x, other.x, mask);
		nat_select(out.y, other.y, mask);
		nat_select(out.z, other.z, mask);
	}

	/** @brief Selects an affine point componentwise using SIMD constant-time masking. */
	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr void select_affine(affine_point &out, affine_point const &other, crypto_limb mask) noexcept
	{
		nat_select(out.x, other.x, mask);
		nat_select(out.y, other.y, mask);
	}

	/** @brief Doubles a Jacobian point using the a=-3 short-Weierstrass formula (4M + 4S). */
	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr point twice(point const &p) noexcept
	{
		auto const delta{field.sqr(p.z)}, gamma{field.sqr(p.y)};
		auto const y2{field.add(p.y, p.y)};
		auto const z{field.mul(y2, p.z)};
		auto const beta{field.mul(p.x, gamma)};
		auto const a{field.mul(field.sub(p.x, delta), field.add(p.x, delta))};
		auto const alpha{field.add(a, field.add(a, a))};
		auto const beta2{field.add(beta, beta)}, beta4{field.add(beta2, beta2)};
		auto const x{field.sub(field.sqr(alpha), field.add(beta4, beta4))};
		auto const gamma2{field.sqr(gamma)}, gamma4{field.add(gamma2, gamma2)};
		auto const gamma8{field.add(gamma4, gamma4)};
		auto const y{field.sub(field.mul(alpha, field.sub(beta4, x)), field.add(gamma8, gamma8))};
		return {x, y, z};
	}

	/** @brief Adds Jacobian points using masked equal-point and infinity selection for secret operands (12M + 4S). */
	template <bool Secret, bool Disjoint = false>
	FAST_IO_GNU_HOT static inline constexpr point add(point const &p, point const &q) noexcept
	{
		if constexpr (!Secret)
		{
			if (field_zero(p.z)) { return q; }
			if (field_zero(q.z)) { return p; }
		}
		auto const z1{field.sqr(p.z)}, z2{field.sqr(q.z)};
		auto const u1{field.mul(p.x, z2)}, u2{field.mul(q.x, z1)};
		auto const s1{field.mul(p.y, field.mul(q.z, z2))}, s2{field.mul(q.y, field.mul(p.z, z1))};
		auto const h{field.sub(u2, u1)}, r{field.sub(s2, s1)};
		if constexpr (!Secret)
		{
			if (field_zero(h) & field_zero(r)) { return twice(p); }
		}
		auto const hh{field.sqr(h)}, hhh{field.mul(h, hh)}, v{field.mul(u1, hh)};
		auto const x{field.sub(field.sub(field.sqr(r), hhh), field.add(v, v))};
		point result{x, field.sub(field.mul(r, field.sub(v, x)), field.mul(s1, hhh)),
			field.mul(field.mul(p.z, q.z), h)};
		if constexpr (Secret)
		{
			if constexpr (!Disjoint) { select(result, twice(p), field_zero(h) & field_zero(r)); }
			select(result, q, field_zero(p.z));
			select(result, p, field_zero(q.z));
		}
		return result;
	}

	/** @brief Constant-time mixed Jacobian + Affine addition (8M + 3S) for disjoint non-equal comb operands. */
	FAST_IO_GNU_HOT static inline constexpr point add_mixed_disjoint(
		point const &p, affine_point const &q, crypto_limb q_is_zero) noexcept
	{
		auto const z1z1{field.sqr(p.z)};
		auto const u2{field.mul(q.x, z1z1)};
		auto const s2{field.mul(q.y, field.mul(p.z, z1z1))};
		auto const h{field.sub(u2, p.x)}, r{field.sub(s2, p.y)};
		auto const hh{field.sqr(h)}, hhh{field.mul(h, hh)}, v{field.mul(p.x, hh)};
		auto const x{field.sub(field.sub(field.sqr(r), hhh), field.add(v, v))};
		point result{
			x,
			field.sub(field.mul(r, field.sub(v, x)), field.mul(p.y, hhh)),
			field.mul(p.z, h)};
		point const q_jac{q.x, q.y, field.one};
		select(result, q_jac, field_zero(p.z));
		select(result, p, q_is_zero);
		return result;
	}

	/** @brief Variable-time mixed Jacobian + Affine addition for PUBLIC verification points. */
	FAST_IO_GNU_HOT static inline constexpr point add_mixed_public(point const &p, affine_point const &q) noexcept
	{
		if (field_zero(p.z)) { return {q.x, q.y, field.one}; }
		auto const z1z1{field.sqr(p.z)};
		auto const u2{field.mul(q.x, z1z1)};
		auto const s2{field.mul(q.y, field.mul(p.z, z1z1))};
		auto const h{field.sub(u2, p.x)}, r{field.sub(s2, p.y)};
		if (field_zero(h))
		{
			if (field_zero(r)) { return twice(p); }
			return {};
		}
		auto const hh{field.sqr(h)}, hhh{field.mul(h, hh)}, v{field.mul(p.x, hh)};
		auto const x{field.sub(field.sub(field.sqr(r), hhh), field.add(v, v))};
		return {x, field.sub(field.mul(r, field.sub(v, x)), field.mul(p.y, hhh)), field.mul(p.z, h)};
	}

	/** @brief Montgomery batch conversion of N finite PUBLIC Jacobian points to field-encoded affine points. */
	template <::std::size_t Count>
	static inline constexpr ::std::array<affine_point, Count> batch_to_affine(::std::array<point, Count> const &pts) noexcept
	{
		::std::array<number, Count> prefix{};
		prefix[0] = pts[0].z;
		for (::std::size_t i{1}; i != Count; ++i)
		{
			prefix[i] = field.mul(prefix[i - 1u], pts[i].z);
		}
		auto inv_acc{field.invert_public_prime(prefix[Count - 1u])};
		::std::array<affine_point, Count> out{};
		for (::std::size_t i{Count}; i-- != 0;)
		{
			auto const z_inv{i == 0u ? inv_acc : field.mul(inv_acc, prefix[i - 1u])};
			if (i != 0u) { inv_acc = field.mul(inv_acc, pts[i].z); }
			auto const z_inv2{field.sqr(z_inv)};
			out[i] = {field.mul(pts[i].x, z_inv2), field.mul(pts[i].y, field.mul(z_inv2, z_inv))};
		}
		return out;
	}

	static inline constexpr ::std::size_t comb_rows{(params::bits + 7u) / 8u};

	struct twin_comb_tables
	{
		::std::array<affine_point, 15> lo;
		::std::array<affine_point, 15> hi;
	};

	/** @brief Builds two 4-column (15 nonzero affine entries each) fixed-base comb tables at compile time. */
	static inline constexpr twin_comb_tables generator_tables = []() consteval noexcept {
		::std::array<point, 8> basis{};
		basis[0] = generator;
		for (unsigned col{1}; col != 8u; ++col)
		{
			basis[col] = {field.encode(params::comb8_x[col - 1u]), field.encode(params::comb8_y[col - 1u]), field.one};
		}
		::std::array<point, 30> all_jac{};
		auto fill_half = [&](unsigned base_col, ::std::size_t out_offset) noexcept {
			::std::array<point, 16> tmp{};
			tmp[1] = basis[base_col];
			for (unsigned col{1}; col != 4u; ++col)
			{
				auto const bit{1u << col};
				tmp[bit] = basis[base_col + col];
				for (unsigned i{1}; i != bit; ++i)
				{
					tmp[bit + i] = add<false>(basis[base_col + col], tmp[i]);
				}
			}
			for (unsigned i{1}; i != 16u; ++i) { all_jac[out_offset + i - 1u] = tmp[i]; }
		};
		fill_half(0u, 0u);
		fill_half(4u, 15u);
		auto const all_aff{batch_to_affine(all_jac)};
		twin_comb_tables tables{};
		for (unsigned i{}; i != 15u; ++i)
		{
			tables.lo[i] = all_aff[i];
			tables.hi[i] = all_aff[15u + i];
		}
		return tables;
	}();

	/**
	 * @brief Multiplies a private scalar by G in (ceil(bits / 8) - 1) doublings using an 8-column affine twin-comb.
	 * @details Scans all 15 entries of both affine tables unconditionally per row with SIMD constant-time selection.
	 */
	FAST_IO_GNU_HOT static inline point secret_base_product(number const &scalar) noexcept
	{
		auto lookup_half = [&](::std::size_t row, unsigned col_base,
			::std::array<affine_point, 15> const &table, affine_point &chosen) noexcept -> crypto_limb
		{
			crypto_limb index{};
			for (unsigned col{}; col != 4u; ++col)
			{
				auto const bit_pos{row + (col_base + col) * comb_rows};
				if (bit_pos < number::capacity)
				{
					index |= nat_bit(scalar, bit_pos) << col;
				}
			}
			chosen = {};
			for (unsigned i{1}; i != 16u; ++i)
			{
				select_affine(chosen, table[i - 1u], ct_zero_mask(index ^ i));
			}
			return index;
		};

		point result{};
		affine_point chosen{};
		{
			constexpr ::std::size_t top_row{comb_rows - 1u};
			auto const idx_lo{lookup_half(top_row, 0u, generator_tables.lo, chosen)};
			result.x = chosen.x;
			result.y = chosen.y;
			nat_select(result.z, field.one, ~ct_zero_mask(idx_lo));

			auto const idx_hi{lookup_half(top_row, 4u, generator_tables.hi, chosen)};
			result = add_mixed_disjoint(result, chosen, ct_zero_mask(idx_hi));
		}
		for (::std::size_t row{comb_rows - 1u}; row-- != 0;)
		{
			result = twice(result);
			auto const idx_lo{lookup_half(row, 0u, generator_tables.lo, chosen)};
			result = add_mixed_disjoint(result, chosen, ct_zero_mask(idx_lo));
			auto const idx_hi{lookup_half(row, 4u, generator_tables.hi, chosen)};
			result = add_mixed_disjoint(result, chosen, ct_zero_mask(idx_hi));
		}
		::fast_io::secure_clear(&chosen, sizeof(chosen));
		return result;
	}

	/** @brief Builds signed-window odd multiples of a public point. */
	template <::std::size_t TableSize = 8u>
	static inline constexpr ::std::array<point, TableSize> public_odd_multiples(point const &q) noexcept
	{
		::std::array<point, TableSize> table{};
		table[0] = q;
		auto const step{twice(q)};
		table[1] = add_mixed_public(step, {q.x, q.y});
		for (unsigned i{2}; i != table.size(); ++i) { table[i] = add<false>(table[i - 1u], step); }
		return table;
	}

	static inline constexpr ::std::array<affine_point, 32> base_odd_multiples{
		batch_to_affine(public_odd_multiples<32>(generator))};

	/** @brief Encodes a public scalar as width-W signed radix-2 digits in [-(2^(W-1)-1), 2^(W-1)-1]. */
	template <unsigned W = 5u>
	static inline ::std::array<signed char, number::capacity + 1u> public_naf(number const &scalar) noexcept
	{
		constexpr unsigned half_span{1u << (W - 1u)};
		constexpr unsigned full_span{1u << W};
		::std::array<signed char, number::capacity + 1u> digits{};
		auto remaining{crypto_limb{}};
		for (::std::size_t i{}; i < params::bits + 1u; ++i)
		{
			auto const low{i < number::capacity ? nat_bit(scalar, i) : 0u};
			if (low == remaining) { continue; }
			unsigned window{static_cast<unsigned>(remaining)};
			for (unsigned offset{}; offset != W; ++offset)
			{
				if (i + offset < number::capacity)
				{
					window += static_cast<unsigned>(nat_bit(scalar, i + offset)) << offset;
				}
			}
			remaining = static_cast<crypto_limb>(window >= half_span);
			digits[i] = static_cast<signed char>(static_cast<int>(window) - static_cast<int>(remaining * full_span));
			i += W - 1u;
		}
		return digits;
	}

	/** @brief Adds a signed public affine multiple using mixed Jacobian-Affine addition (8M + 3S). */
	FAST_IO_GNU_ALWAYS_INLINE static inline point add_public_affine_digit(point const &value, affine_point const *table, int digit) noexcept
	{
		if (digit < 0)
		{
			auto p{table[static_cast<unsigned>(-digit) / 2u]};
			p.y = field.sub({}, p.y);
			return add_mixed_public(value, p);
		}
		return digit ? add_mixed_public(value, table[static_cast<unsigned>(digit) / 2u]) : value;
	}

	/** @brief Uses a joint signed-digit walk (w=7 compile-time affine G + w=5 batch-affined Q) for verification. */
	FAST_IO_GNU_HOT static inline point public_product(number const &a, number const &b, point const &q) noexcept
	{
		auto const other{batch_to_affine(public_odd_multiples<8>(q))};
		auto const da{public_naf<7>(a)}, db{public_naf<5>(b)};
		point result{};
		bool started{};
		for (::std::size_t bit{params::bits + 1u}; bit-- != 0;)
		{
			if (started) { result = twice(result); }
			if (da[bit] != 0)
			{
				result = add_public_affine_digit(result, base_odd_multiples.data(), da[bit]);
				started = true;
			}
			if (db[bit] != 0)
			{
				result = add_public_affine_digit(result, other.data(), db[bit]);
				started = true;
			}
		}
		return result;
	}

	/** @brief Recovers normal affine coordinates after the caller established finiteness. */
	static inline void affine(point const &p, number &x, number &y) noexcept
	{
		auto inverse{field.template invert_prime<true>(p.z)};
		::fast_io::secure_clear_guard erase{&inverse, 1};
		auto square{field.sqr(inverse)};
		::fast_io::secure_clear_guard erase_sq{&square, 1};
		x = field.decode(field.mul(p.x, square));
		y = field.decode(field.mul(p.y, field.mul(square, inverse)));
	}

	/** @brief Recovers only the affine x coordinate needed by an ECDSA signature. */
	static inline number affine_x(point const &p) noexcept
	{
		auto inverse{field.template invert_prime<true>(p.z)};
		::fast_io::secure_clear_guard erase{&inverse, 1};
		auto square{field.sqr(inverse)};
		::fast_io::secure_clear_guard erase_sq{&square, 1};
		return field.decode(field.mul(p.x, square));
	}

	/** @brief Checks the x coordinate modulo n directly in Jacobian coordinates. */
	static inline bool has_x_mod_order(point const &p, number const &r) noexcept
	{
		if (field_zero(p.z)) { return false; }
		auto const square{field.sqr(p.z)};
		if (field_equal(p.x, field.mul(field.encode(r), square))) { return true; }
		number lifted;
		return nat_add(r, params::order, lifted) == 0 && nat_less(lifted, params::prime) &&
			field_equal(p.x, field.mul(field.encode(lifted), square));
	}

	/** @brief Checks the canonical coordinates and the curve equation for an uncompressed SEC 1 point. */
	static inline bool decode_public(::std::byte const *bytes, point &out) noexcept
	{
		if (bytes[0] != ::std::byte{4}) { return false; }
		constexpr auto limbs{number::capacity / crypto_limb_bits};
		auto const x{nat_from_be<limbs>(bytes + 1, params::bytes)};
		auto const y{nat_from_be<limbs>(bytes + 1 + params::bytes, params::bytes)};
		if (!nat_less(x, params::prime) || !nat_less(y, params::prime)) { return false; }
		auto const mx{field.encode(x)}, my{field.encode(y)};
		auto const cube{field.mul(field.sqr(mx), mx)};
		auto const triple{field.add(mx, field.add(mx, mx))};
		auto const expected{field.add(field.sub(cube, triple), coefficient)};
		if (!field_equal(field.sqr(my), expected)) { return false; }
		out = {mx, my, field.one};
		return true;
	}

	/** @brief Checks the scalar range 1 through n-1. */
	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE static inline constexpr bool valid_scalar(number const &v) noexcept
	{ return (nat_less(v, params::order) & ~nat_zero(v)) != 0; }

	/** @brief Converts the leftmost group-order bits of a digest or nonce string to an integer. */
	static inline constexpr number leftmost_bits(::std::byte const *input, ::std::size_t bytes) noexcept
	{
		constexpr auto limbs{number::capacity / crypto_limb_bits};
		auto const used{bytes < params::bytes ? bytes : params::bytes};
		auto out{nat_from_be<limbs>(input, used)};
		if constexpr (params::bits % 8u != 0)
		{
			if (used == params::bytes)
			{
				constexpr auto shift{8u - params::bits % 8u};
				for (::std::size_t j{}; j + 1 != limbs; ++j)
				{
					out.limb[j] = (out.limb[j] >> shift) | (out.limb[j + 1] << (crypto_limb_bits - shift));
				}
				out.limb[limbs - 1] >>= shift;
			}
		}
		return out;
	}
};

#undef FAST_IO_ECDSA_P256_SOLINAS_ACTIVE
#undef FAST_IO_ECDSA_MERSENNE521_ACTIVE

} // namespace fast_io::secure::details

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"
