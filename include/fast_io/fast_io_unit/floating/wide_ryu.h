#pragma once

#include "punning.h"
#if defined(__SIZEOF_INT128__)

#include "wide_ryu_cache.h"

namespace fast_io::details
{

struct wide_ryu_result
{
	__uint128_t m10{};
	::std::int_least32_t e10{};
	bool success{};
};

struct wide_ryu_x87_scaled
{
	__uint128_t lower;
	__uint128_t center;
	__uint128_t upper;
};

/*
Theorem Wide-DA-Scale (Single-Product 384-bit Interval Scaling for binary80 & binary128):
Let C = sum_{j=0}^3 power[j] * 2^(64*j) < 2^250 be the 249-bit cached power-of-five
multiplier, and let target_numerator = 4 * m2 < 2^115. Across all ten explicit rounding
modes, the lower and upper endpoint numerators satisfy
	lower_numerator = 4 * m2 - delta_low,   delta_low in {0, 1, 2, 4},
	upper_numerator = 4 * m2 + delta_high,  delta_high in {0, 2, 4},
with 4 * m2 >= delta_low. Because 4 * C < 2^252 < 2^256, both delta_low * C and
delta_high * C fit without overflow in two 128-bit limbs. Computing the 384-bit
center product P = (4 * m2) * C once (4 64x64 multiplies for binary80, 8 64x64
multiplies for binary128) and subtracting/adding delta_low * C and delta_high * C
before extracting the shifted window produces bit-for-bit identical floor quotients
to three independent mulShift calls while reducing 64x64 multiplications by 3x--6x.

Theorem Wide-DA-Chunk8 (Odd-Factor 10^8 Chunk Reduction & Single-Division Delta Loop):
1. Factoring 10^8 = 2^8 * 5^8 (2^18 < 5^8 = 390625 < 2^19) with M_8 = floor(2^146 / 5^8) + 1 < 2^128
   gives M_8 * 5^8 = 2^146 + r with 1 <= r < 2^19; for every 0 <= x < 2^128,
   (x >> 8) * r < 2^120 * 2^19 = 2^139 < 2^146, proving floor(x / 10^8) ==
   umul128_high(x >> 8, M_8) >> 18 over all [0, 2^128 - 1].
2. Once the scaled endpoint span satisfies upper - base < 10^8, expressing all three
   endpoints as (base, base + d_1, base + d_2) with 64-bit offsets reduces three
   128-bit divisions per digit to a single 128-bit (or 64-bit when high == 0)
   division of `base` by 10 plus 32/64-bit offset updates.
*/
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr __uint128_t
wide_ryu_extract_384(__uint128_t low, __uint128_t middle, __uint128_t high, unsigned shift) noexcept
{
	if (128u < shift) [[likely]]
	{
		return (middle >> (shift - 128u)) | (high << (256u - shift));
	}
	if (shift == 128u)
	{
		return middle;
	}
	return (low >> shift) | (middle << (128u - shift));
}

[[nodiscard]] inline wide_ryu_x87_scaled wide_ryu_x87_scale_deltas(
	::std::uint_least64_t mantissa, ::std::uint_least64_t const *power,
	unsigned shift, unsigned lower_delta, unsigned upper_delta) noexcept
{
	auto const product0{static_cast<__uint128_t>(mantissa) * power[0]};
	auto const product1{static_cast<__uint128_t>(mantissa) * power[1] + (product0 >> 64u)};
	auto const product2{static_cast<__uint128_t>(mantissa) * power[2] + (product1 >> 64u)};
	auto const product3{static_cast<__uint128_t>(mantissa) * power[3] + (product2 >> 64u)};
	auto const product_low{(product1 << 64u) | static_cast<::std::uint_least64_t>(product0)};
	auto const product_middle{(product3 << 64u) | static_cast<::std::uint_least64_t>(product2)};
	auto const center_low{product_low << 2u};
	auto const center_middle{(product_middle << 2u) | (product_low >> 126u)};
	auto const center_high{product3 >> 62u};

	auto const step_low{(static_cast<__uint128_t>(power[1]) << 64u) | power[0]};
	auto const step_middle{(static_cast<__uint128_t>(power[3]) << 64u) | power[2]};

	__uint128_t lower_low{center_low};
	__uint128_t lower_middle{center_middle};
	__uint128_t lower_high{center_high};
	if (lower_delta != 0u)
	{
		unsigned const lsh{lower_delta == 1u ? 0u : (lower_delta == 2u ? 1u : 2u)};
		auto const lstep_low{lsh ? (step_low << lsh) : step_low};
		auto const lstep_middle{lsh ? ((step_middle << lsh) | (step_low >> (128u - lsh))) : step_middle};
		bool const borrow{center_low < lstep_low};
		lower_low = center_low - lstep_low;
		auto const lmid_nb{center_middle - lstep_middle};
		lower_middle = lmid_nb - static_cast<__uint128_t>(borrow);
		lower_high = center_high - (lmid_nb > center_middle) - (lower_middle > lmid_nb);
	}

	__uint128_t upper_low{center_low};
	__uint128_t upper_middle{center_middle};
	__uint128_t upper_high{center_high};
	if (upper_delta != 0u)
	{
		unsigned const ush{upper_delta == 2u ? 1u : 2u};
		auto const ustep_low{step_low << ush};
		auto const ustep_middle{(step_middle << ush) | (step_low >> (128u - ush))};
		upper_low = center_low + ustep_low;
		bool const carry{upper_low < center_low};
		auto const umid_nc{center_middle + ustep_middle};
		upper_middle = umid_nc + static_cast<__uint128_t>(carry);
		upper_high = center_high + (umid_nc < center_middle) + (upper_middle < umid_nc);
	}

	return {
		::fast_io::details::wide_ryu_extract_384(lower_low, lower_middle, lower_high, shift),
		::fast_io::details::wide_ryu_extract_384(center_low, center_middle, center_high, shift),
		::fast_io::details::wide_ryu_extract_384(upper_low, upper_middle, upper_high, shift)};
}

[[nodiscard]] inline wide_ryu_x87_scaled wide_ryu_x87_scale(
	::std::uint_least64_t mantissa, ::std::uint_least64_t const *power,
	unsigned shift, bool symmetric) noexcept
{
	return ::fast_io::details::wide_ryu_x87_scale_deltas(
		mantissa, power, shift, symmetric ? 2u : 1u, 2u);
}

[[nodiscard]] inline wide_ryu_x87_scaled wide_ryu_f128_scale_deltas(
	__uint128_t target_mv, ::std::uint_least64_t const *power,
	unsigned shift, unsigned lower_delta, unsigned upper_delta) noexcept
{
	auto const a0{static_cast<::std::uint_least64_t>(target_mv)};
	auto const a1{static_cast<::std::uint_least64_t>(target_mv >> 64u)};
	auto const b00{static_cast<__uint128_t>(a0) * power[0]};
	auto const b01{static_cast<__uint128_t>(a0) * power[1]};
	auto const b02{static_cast<__uint128_t>(a0) * power[2]};
	auto const b03{static_cast<__uint128_t>(a0) * power[3]};
	auto const b10{static_cast<__uint128_t>(a1) * power[0]};
	auto const b11{static_cast<__uint128_t>(a1) * power[1]};
	auto const b12{static_cast<__uint128_t>(a1) * power[2]};
	auto const b13{static_cast<__uint128_t>(a1) * power[3]};

	auto const s0{b00};
	auto const s1{b01 + b10};
	auto const c1{static_cast<__uint128_t>(s1 < b01)};
	auto const s2{b02 + b11};
	auto const c2{static_cast<__uint128_t>(s2 < b02)};
	auto const s3{b03 + b12};
	auto const c3{static_cast<__uint128_t>(s3 < b03)};

	auto const center_low{s0 + (s1 << 64u)};
	auto const d0{static_cast<__uint128_t>(center_low < b00)};
	auto const q1{s2 + (s1 >> 64u) + (s3 << 64u)};
	auto const d1{static_cast<__uint128_t>(q1 < s2)};
	auto const center_middle{q1 + (c1 << 64u) + d0};
	auto const d2{static_cast<__uint128_t>(center_middle < q1)};
	auto const center_high{b13 + (s3 >> 64u) + c2 + (c3 << 64u) + d1 + d2};

	auto const step_low{(static_cast<__uint128_t>(power[1]) << 64u) | power[0]};
	auto const step_middle{(static_cast<__uint128_t>(power[3]) << 64u) | power[2]};

	__uint128_t lower_low{center_low};
	__uint128_t lower_middle{center_middle};
	__uint128_t lower_high{center_high};
	if (lower_delta != 0u)
	{
		unsigned const lsh{lower_delta == 1u ? 0u : (lower_delta == 2u ? 1u : 2u)};
		auto const lstep_low{lsh ? (step_low << lsh) : step_low};
		auto const lstep_middle{lsh ? ((step_middle << lsh) | (step_low >> (128u - lsh))) : step_middle};
		bool const borrow{center_low < lstep_low};
		lower_low = center_low - lstep_low;
		auto const lmid_nb{center_middle - lstep_middle};
		lower_middle = lmid_nb - static_cast<__uint128_t>(borrow);
		lower_high = center_high - (lmid_nb > center_middle) - (lower_middle > lmid_nb);
	}

	__uint128_t upper_low{center_low};
	__uint128_t upper_middle{center_middle};
	__uint128_t upper_high{center_high};
	if (upper_delta != 0u)
	{
		unsigned const ush{upper_delta == 2u ? 1u : 2u};
		auto const ustep_low{step_low << ush};
		auto const ustep_middle{(step_middle << ush) | (step_low >> (128u - ush))};
		upper_low = center_low + ustep_low;
		bool const carry{upper_low < center_low};
		auto const umid_nc{center_middle + ustep_middle};
		upper_middle = umid_nc + static_cast<__uint128_t>(carry);
		upper_high = center_high + (umid_nc < center_middle) + (upper_middle < umid_nc);
	}

	return {
		::fast_io::details::wide_ryu_extract_384(lower_low, lower_middle, lower_high, shift),
		::fast_io::details::wide_ryu_extract_384(center_low, center_middle, center_high, shift),
		::fast_io::details::wide_ryu_extract_384(upper_low, upper_middle, upper_high, shift)};
}

struct wide_ryu_divmod128_u32
{
	__uint128_t quotient;
	::std::uint_least32_t remainder;
};

inline constexpr __uint128_t wide_ryu_div_1e8_odd_multiplier{[]() consteval noexcept {
	constexpr ::std::uint_least64_t odd_div{390625u};
	constexpr __uint128_t hi_num{static_cast<__uint128_t>(1u) << 82u};
	constexpr __uint128_t q_hi{hi_num / odd_div};
	constexpr __uint128_t r_hi{hi_num % odd_div};
	constexpr __uint128_t q_lo{(r_hi << 64u) / odd_div};
	return (q_hi << 64u) + q_lo + 1u;
}()};

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr wide_ryu_divmod128_u32
wide_ryu_divmod1e8_u128(__uint128_t x) noexcept
{
	constexpr ::std::uint_least32_t div8{100000000u};
	if ((x >> 64u) == 0u)
	{
		auto const lo{static_cast<::std::uint_least64_t>(x)};
		auto const q{static_cast<::std::uint_least64_t>(
			(static_cast<__uint128_t>(lo) * UINT64_C(0xabcc77118461cefd)) >> 90u)};
		return {q, static_cast<::std::uint_least32_t>(lo - q * div8)};
	}
	__uint128_t const a{x >> 8u};
	constexpr ::std::uint_least64_t b0{static_cast<::std::uint_least64_t>(wide_ryu_div_1e8_odd_multiplier)};
	constexpr ::std::uint_least64_t b1{static_cast<::std::uint_least64_t>(wide_ryu_div_1e8_odd_multiplier >> 64u)};
	auto const a0{static_cast<::std::uint_least64_t>(a)};
	auto const a1{static_cast<::std::uint_least64_t>(a >> 64u)};
	auto const p00{static_cast<__uint128_t>(a0) * b0};
	auto const p01{static_cast<__uint128_t>(a0) * b1};
	auto const p10{static_cast<__uint128_t>(a1) * b0};
	auto const p11{static_cast<__uint128_t>(a1) * b1};
	auto const mid{(p00 >> 64u) + static_cast<::std::uint_least64_t>(p01) +
				   static_cast<::std::uint_least64_t>(p10)};
	__uint128_t const q{(p11 + (p01 >> 64u) + (p10 >> 64u) + (mid >> 64u)) >> 18u};
	return {q, static_cast<::std::uint_least32_t>(x - q * div8)};
}

static_assert(wide_ryu_divmod1e8_u128(99999999u).quotient == 0u);
static_assert(wide_ryu_divmod1e8_u128(100000000u).quotient == 1u);
static_assert(wide_ryu_divmod1e8_u128(~static_cast<__uint128_t>(0u)).quotient ==
			  (~static_cast<__uint128_t>(0u)) / 100000000u);
static_assert(wide_ryu_divmod1e8_u128(~static_cast<__uint128_t>(0u)).remainder ==
			  static_cast<::std::uint_least32_t>((~static_cast<__uint128_t>(0u)) % 100000000u));

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr wide_ryu_divmod128_u32
wide_ryu_divmod10_u128(__uint128_t x) noexcept
{
	if ((x >> 64u) == 0u)
	{
		auto const lo{static_cast<::std::uint_least64_t>(x)};
		auto const q{lo / 10u};
		return {q, static_cast<::std::uint_least32_t>(lo - q * 10u)};
	}
	constexpr ::std::uint_least64_t inv5_hi{0xccccccccccccccccULL};
	constexpr ::std::uint_least64_t inv5_lo{0xcccccccccccccccdULL};
	__uint128_t const vs{x >> 1u};
	auto const vs_lo{static_cast<::std::uint_least64_t>(vs)};
	auto const vs_hi{static_cast<::std::uint_least64_t>(vs >> 64u)};
	__uint128_t const p00{static_cast<__uint128_t>(vs_lo) * inv5_lo};
	__uint128_t const p01{static_cast<__uint128_t>(vs_lo) * inv5_hi};
	__uint128_t const p10{static_cast<__uint128_t>(vs_hi) * inv5_lo};
	__uint128_t const p11{static_cast<__uint128_t>(vs_hi) * inv5_hi};
	__uint128_t const mid{(p00 >> 64u) + static_cast<::std::uint_least64_t>(p01) +
						  static_cast<::std::uint_least64_t>(p10)};
	__uint128_t const q{(p11 + (p01 >> 64u) + (p10 >> 64u) + (mid >> 64u)) >> 2u};
	return {q, static_cast<::std::uint_least32_t>(x - q * 10u)};
}

static_assert(wide_ryu_divmod10_u128(~static_cast<__uint128_t>(0u)).quotient ==
			  (~static_cast<__uint128_t>(0u)) / 10u);
static_assert(wide_ryu_divmod10_u128(~static_cast<__uint128_t>(0u)).remainder ==
			  static_cast<::std::uint_least32_t>((~static_cast<__uint128_t>(0u)) % 10u));

/*
Fixed-width nearest-even conversion for binary80 and binary128
==============================================================

This is the wide analogue of the Schubfach/DA interval construction.  Let the
positive finite source be

	x = m2 * 2^(e2+2),

where the subtraction of two in `e2` reserves two endpoint bits.  In the
regular case its nearest-even parsing interval, after multiplication by four,
has integer endpoints

	mm = 4*m2 - 1 - mm_shift,  mv = 4*m2,  mp = 4*m2 + 2.       (1)

`mm_shift` is one except at a normal power of two.  At such a power the
predecessor lies in the lower binade and is only half as far away, so (1)
subtracts one rather than two endpoint units.  This is exactly the asymmetric
interval proved for `wide_shortest_make_interval`.  An even m2 admits both
midpoints; an odd m2 rejects both.

The binary-to-decimal scaling has two exhaustive cases.

* e2>=0: divide the three integers in (1) by 5^q while compensating with a
  power of two.
* e2<0: multiply them by 5^i and compensate with a power of two.

The cache stores 249 significant bits of the required power.  Each split entry
is reconstructed from a 56-step base and a small exact 5^r; the generated
two-bit correction tables are the exhaustive error certificate for that
reconstruction.  `mulShift` forms the high quotient of the complete 128x256
product.  For binary80, `wide_ryu_x87_scale` obtains the same quotients by
sharing a single 64x256 product.  Both compute the exact integer floors for
the scaled interval.  The five tables occupy less than 10 KiB in total and
each individual object is below 3 KiB.

After scaling, deleting a decimal digit maps (vm,vr,vp) to their floor
quotients by ten.  The deletion is legal exactly while

	floor(vp/10) > floor(vm/10),                                (2)

because then at least one shorter decimal grid point remains strictly between
the interval endpoints.  Repeating (2) proves minimal digit count.  The
trailing-zero predicates retain the endpoint-closure information lost by a
floor: equality with an accepted even endpoint is legal, while equality with
an open endpoint is not.

At termination, `last_removed_digit` and `vrIsTrailingZeros` are an exact
guard/sticky pair.  A guard five with zero sticky is the sole decimal midpoint.
Changing it to four when the retained coefficient is even implements
round-to-nearest, ties-to-even; every other guard uses the ordinary >=5 test.
The final increment also repairs a retained lower endpoint that is open.
Thus the returned `(m10,e10)` is the shortest member of precisely the same
rounding interval as the complete exact backend, with the same nearest decimal
and tie rule.

The cache arithmetic below is used only at run time.  Constant evaluation keeps
the complete dyadic/decimal proof backend.  Their equality is not an empirical
cross-check: both minimize decimal precision over the same interval (1), then
choose the closest bracketing grid point with the same even tie predicate.
That specification has one canonical result, so the two implementations are
extensionally equal for every finite binary80/binary128 field.
*/
template <typename flt>
	requires(
		(iec559_traits<flt>::mbits == 63u ||
		 iec559_traits<flt>::mbits == 112u) &&
		iec559_traits<flt>::ebits == 15u)
[[nodiscard]] inline ::fast_io::details::wide_ryu_result
wide_ryu_nearest_even(
	typename ::fast_io::details::iec559_traits<flt>::mantissa_type mantissa,
	::std::uint_least32_t binary_exponent) noexcept
{
	using trait = ::fast_io::details::iec559_traits<flt>;
	using namespace ::fast_io::details::wide_ryu;
	constexpr auto exponent_mask{
		(static_cast<::std::uint_least32_t>(1u) << trait::ebits) -
		1u};
	if (binary_exponent == exponent_mask)
	{
		/*
		The caller classifies Inf/NaN before the fast core.  Keeping the guard
		here makes the field-level helper total and prevents a special exponent
		from indexing a cached power outside its proved range.
		*/
		return {};
	}
	if (!mantissa && !binary_exponent)
	{
		return {0u, 0, true};
	}

	constexpr auto bias{
		static_cast<::std::int_least32_t>(
			(static_cast<::std::uint_least32_t>(1u)
			 << (trait::ebits - 1u)) -
			1u)};
	auto m2{static_cast<__uint128_t>(mantissa)};
	::std::int_least32_t e2{};
	if (binary_exponent)
	{
		m2 |= static_cast<__uint128_t>(1u) << trait::mbits;
		e2 = static_cast<::std::int_least32_t>(
				 binary_exponent) -
			 bias - static_cast<::std::int_least32_t>(trait::mbits) -
			 2;
	}
	else
	{
		e2 = 1 - bias -
			 static_cast<::std::int_least32_t>(trait::mbits) - 2;
	}
	auto const accept_bounds{(m2 & 1u) == 0u};
	auto const mv{m2 << 2u};
	auto const mm_shift{
		static_cast<::std::uint_least32_t>(
			mantissa != 0u || binary_exponent == 0u)};

	__uint128_t vr{};
	__uint128_t vp{};
	__uint128_t vm{};
	auto const scale_interval{[&](::std::uint_least64_t const *power, ::std::int_least32_t shift) {
		if constexpr (trait::mbits == 63u)
		{
			auto const scaled{::fast_io::details::wide_ryu_x87_scale(
				static_cast<::std::uint_least64_t>(m2), power,
				static_cast<unsigned>(shift), mm_shift != 0u)};
			vm = scaled.lower;
			vr = scaled.center;
			vp = scaled.upper;
		}
		else
		{
			auto const scaled{::fast_io::details::wide_ryu_f128_scale_deltas(
				mv, power, static_cast<unsigned>(shift), 1u + mm_shift, 2u)};
			vm = scaled.lower;
			vr = scaled.center;
			vp = scaled.upper;
		}
	}};
	::std::int_least32_t e10{};
	bool vm_is_trailing_zeros{};
	bool vr_is_trailing_zeros{};

	if (0 <= e2)
	{
		/*
		q=floor(log10(2^e2))-1 for e2>3 and zero otherwise.  Hence
		10^q is the largest selected decimal scale strictly below the binary
		scale, and the ensuing shift i lies in (128,256), the proved domain of
		mulShift.  Subtracting `(e2>3)` avoids a max operation without changing
		the q=0 boundary.
		*/
		auto const q{
			log10Pow2(e2) -
			static_cast<::std::uint_least32_t>(3 < e2)};
		e10 = static_cast<::std::int_least32_t>(q);
		auto const k{
			float_128_pow5_inv_bitcount +
			static_cast<::std::int_least32_t>(pow5bits(q)) - 1};
		auto const shift{
			-e2 + static_cast<::std::int_least32_t>(q) + k};
		::std::uint_least64_t power[4];
		generic_computeInvPow5(q, power);
		scale_interval(power, shift);

		if (q <= 55u)
		{
			/*
			Only one of the consecutive endpoint numerators can contain
			5^q.  These mutually exclusive branches recover exact divisibility
			at a floor boundary.  q-1 is used for mv because its factor four
			already supplies the binary part of the decimal scale.
			*/
			if (multipleOfPowerOf5(mv, 1u))
			{
				vr_is_trailing_zeros =
					(q <= 1u) || multipleOfPowerOf5(mv, q - 1u);
			}
			else if (accept_bounds)
			{
				vm_is_trailing_zeros =
					multipleOfPowerOf5(
						mv - 1u - mm_shift, q);
			}
			else
			{
				vp -= static_cast<__uint128_t>(
					multipleOfPowerOf5(mv + 2u, q));
			}
		}
	}
	else
	{
		/*
		For a negative binary exponent, i=-e2-q is nonnegative and the
		cached 5^i multiplication replaces division by 2^-e2.  The definitions
		of k and shift align the same 249-bit fixed-point quotient as the
		inverse-power branch, so both sides produce identical interval units at
		e2=0.
		*/
		auto const q{
			log10Pow5(-e2) -
			static_cast<::std::uint_least32_t>(-e2 > 1)};
		e10 = static_cast<::std::int_least32_t>(q) + e2;
		auto const i{
			-e2 - static_cast<::std::int_least32_t>(q)};
		auto const k{
			static_cast<::std::int_least32_t>(
				pow5bits(static_cast<::std::uint_least32_t>(i))) -
			float_128_pow5_bitcount};
		auto const shift{
			static_cast<::std::int_least32_t>(q) - k};
		::std::uint_least64_t power[4];
		generic_computePow5(
			static_cast<::std::uint_least32_t>(i), power);
		scale_interval(power, shift);

		if (q <= 1u)
		{
			/*
			mv has two trailing binary zeroes.  Thus q<=1 makes its scaled
			decimal quotient exact.  The lower endpoint has one trailing zero
			exactly when mm_shift is one; an open upper endpoint is moved inward
			by one unit.
			*/
			vr_is_trailing_zeros = true;
			if (accept_bounds)
			{
				vm_is_trailing_zeros = mm_shift == 1u;
			}
			else
			{
				--vp;
			}
		}
		else if (q < 127u)
		{
			/*
			The negative e2 already supplies every required factor of five.
			Exact decimal divisibility is therefore equivalent to mv containing
			q-1 factors of two.  q<127 keeps the u128 mask shift defined.
			*/
			vr_is_trailing_zeros =
				multipleOfPowerOf2(mv, q - 1u);
		}
	}

	::std::uint_least32_t removed{};
	::std::uint_least8_t last_removed_digit{};
	while (vm <= vr && vr <= vp && (vp - vm) >= UINT64_C(100000000)) [[unlikely]]
	{
		auto const [qm, rm]{::fast_io::details::wide_ryu_divmod1e8_u128(vm)};
		auto const [qr, rr]{::fast_io::details::wide_ryu_divmod1e8_u128(vr)};
		auto const [qp, rp]{::fast_io::details::wide_ryu_divmod1e8_u128(vp)};
		(void)rp;
		vm_is_trailing_zeros &= (rm == 0u);
		vr_is_trailing_zeros &= (last_removed_digit == 0u) && ((rr % 10000000u) == 0u);
		last_removed_digit = static_cast<::std::uint_least8_t>(rr / 10000000u);
		vm = qm;
		vr = qr;
		vp = qp;
		removed += 8u;
	}
	if (vm <= vr && vr <= vp && (vp - vm) < UINT64_C(100000000)) [[likely]]
	{
		auto d_r{static_cast<::std::uint_least64_t>(vr - vm)};
		auto d_p{static_cast<::std::uint_least64_t>(vp - vm)};
		while (d_p != 0u)
		{
			auto const [qm, rm]{::fast_io::details::wide_ryu_divmod10_u128(vm)};
			auto const vp_sum{rm + d_p};
			if (vp_sum < 10u)
			{
				break;
			}
			vm_is_trailing_zeros &= (rm == 0u);
			vr_is_trailing_zeros &= (last_removed_digit == 0u);
			auto const vr_sum{rm + d_r};
			auto const q_dr{vr_sum / 10u};
			last_removed_digit = static_cast<::std::uint_least8_t>(vr_sum - q_dr * 10u);
			vm = qm;
			d_r = q_dr;
			d_p = vp_sum / 10u;
			++removed;
		}
		vr = vm + d_r;
		vp = vm + d_p;
	}
	else
	{
		while (vp / 10u > vm / 10u)
		{
			vm_is_trailing_zeros &=
				vm % 10u == 0u;
			vr_is_trailing_zeros &=
				last_removed_digit == 0u;
			last_removed_digit =
				static_cast<::std::uint_least8_t>(vr % 10u);
			vr /= 10u;
			vp /= 10u;
			vm /= 10u;
			++removed;
		}
	}
	if (vm_is_trailing_zeros) [[unlikely]]
	{
		/*
		If the accepted lower endpoint remains a multiple of ten, equality
		survives another digit deletion even though the strict quotient test has
		converged.  Repeating until its first nonzero digit is both necessary and
		sufficient; an open endpoint never enters this branch.
		*/
		for (;;)
		{
			if ((static_cast<::std::uint_least64_t>(vm) & 1u) != 0u)
			{
				break;
			}
			auto const [qm, rm]{::fast_io::details::wide_ryu_divmod10_u128(vm)};
			if (rm != 0u)
			{
				break;
			}
			auto const [qr, rr]{::fast_io::details::wide_ryu_divmod10_u128(vr)};
			vr_is_trailing_zeros &=
				last_removed_digit == 0u;
			last_removed_digit =
				static_cast<::std::uint_least8_t>(rr);
			vr = qr;
			vp /= 10u;
			vm = qm;
			++removed;
		}
	}
	if (vr_is_trailing_zeros &&
		last_removed_digit == 5u &&
		(vr & 1u) == 0u)
	{
		/*
		The discarded suffix is exactly 500...0 and the retained integer is
		even.  Replacing guard five by four is an algebraic encoding of "do not
		increment"; it cannot affect any non-tie branch.
		*/
		last_removed_digit = 4u;
	}
	auto const output{
		vr + static_cast<__uint128_t>(
				 (vr == vm &&
				  (!accept_bounds || !vm_is_trailing_zeros)) ||
				 5u <= last_removed_digit)};
	return {
		output,
		static_cast<::std::int_least32_t>(
			e10 + static_cast<::std::int_least32_t>(removed)),
		true};
}

/*
Policy-complete fixed-width interval conversion
===============================================

The nearest-even leaf above deliberately retains Ryu's specialized endpoint
bookkeeping: it is the overwhelmingly common path and has already been reduced
to the smallest measured instruction schedule.  The other nine explicit
policies use the same cached products through the interval-normalization
theorem below.  Keeping this as a separate template prevents the extra endpoint
state from increasing nearest-even register pressure or binary size.

Write the positive target as x=m*2^b and measure every endpoint in quarter-ulp
units 2^(b-2), so X=4m.  The six nearest policies have the exact interval

	[or ( X-(1+s), X+2 )or],                                  (3)

where s=1 except at a normal power of two.  At that boundary the predecessor
comes from the lower binade and is one half-ulp below x, hence its midpoint is
only one quarter-ulp below x and s=0.  The endpoint brackets in (3) are chosen
independently by the requested tie policy.

For a directed policy let `right_closed` mean that parsing rounds values below
x upward to x.  Its interval is

	(X-d, X]  if right_closed,     [X, X+4) otherwise,         (4)

where d=2 at a normal power of two and d=4 elsewhere.  Equations (3) and (4)
are exactly the dyadic intervals constructed by wide_shortest_make_interval;
only their common denominator has been made explicit.

After cached-power scaling, suppose an endpoint y has floor F and `exact`
states whether y=F.  The integer decimal coefficients admitted at that scale
are the inclusive interval

	L = F_lower + (!lower_exact || !lower_closed),
	U = F_upper - ( upper_exact && !upper_closed).             (5)

Equation (5) handles all four combinations of open/closed and
integral/nonintegral endpoints without an endpoint-specific removal loop.
Moving to the next coarser decimal grid replaces [L,U] by

	[ceil(L/10), floor(U/10)].                                 (6)

If (6) is nonempty, let y be an admitted point on that coarser grid.  On the
current grid y has a coefficient divisible by ten.  Monotonicity of the
rounding interval also admits the target-adjacent current-grid point z between
x and y.  If z!=y, the normalized coefficient of y has fewer significant
digits than z; if z=y, both grids normalize to the identical decimal.
Therefore coarsening either improves significant-digit count or preserves the
same canonical value while floor(x/h)>=10.

The sole transition needing a stop is floor(x/h)<10.  A nonzero result already
has one significant digit there, so the 10h grid cannot improve the primary
minimum-digit objective.  Its admitted point can instead be a farther
one-digit decimal across a power-of-ten boundary.  The loop consequently stops
before that transition, as proved at the guard below.  Repeating (6) subject to
this stop computes the minimum significant-digit count and, among equally
short candidates, preserves the closest decimal/tie ordering.

At that grid, floor(x) and floor(x)+1 are the only candidates adjacent to x.
For nearest policies the removed guard/sticky pair chooses the closer one and
the policy resolves exact half-way cases.  For directed policies the requested
direction chooses one of the same pair.  Membership in [L,U] is checked before
returning, so if the preferred point lies beyond an open endpoint the other
adjacent point is selected.  This is the fixed-width form of the bracketing
completeness proof used by wide_shortest_from_binary.
*/
template <::fast_io::manipulators::floating_rounding rounding>
inline constexpr bool wide_ryu_policy_is_nearest{
	rounding ==
		::fast_io::manipulators::floating_rounding::nearest_to_even ||
	rounding ==
		::fast_io::manipulators::floating_rounding::nearest_to_odd ||
	rounding == ::fast_io::manipulators::floating_rounding::
					nearest_toward_plus_infinity ||
	rounding == ::fast_io::manipulators::floating_rounding::
					nearest_toward_minus_infinity ||
	rounding == ::fast_io::manipulators::floating_rounding::
					nearest_toward_zero ||
	rounding == ::fast_io::manipulators::floating_rounding::
					nearest_away_from_zero};

template <::fast_io::manipulators::floating_rounding rounding>
[[nodiscard]] inline constexpr bool
wide_ryu_nearest_left_closed(bool negative, bool even) noexcept
{
	if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::nearest_to_even)
	{
		return even;
	}
	else if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::nearest_to_odd)
	{
		return !even;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_toward_plus_infinity)
	{
		/*
		At the lower midpoint, the positive neighbor selected by a +infinity
		tie is x; after sign reflection it is x exactly when the source is
		nonnegative.
		*/
		return !negative;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_toward_minus_infinity)
	{
		return negative;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_away_from_zero)
	{
		return true;
	}
	else
	{
		// A lower midpoint is closer to zero than x, so ties-to-zero rejects it.
		return false;
	}
}

template <::fast_io::manipulators::floating_rounding rounding>
[[nodiscard]] inline constexpr bool
wide_ryu_nearest_right_closed(bool negative, bool even) noexcept
{
	if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::nearest_to_even)
	{
		return even;
	}
	else if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::nearest_to_odd)
	{
		return !even;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_toward_plus_infinity)
	{
		return negative;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_toward_minus_infinity)
	{
		return !negative;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_toward_zero)
	{
		return true;
	}
	else
	{
		// A right midpoint is farther from zero than x, so away rejects x.
		return false;
	}
}

template <::fast_io::manipulators::floating_rounding rounding>
[[nodiscard]] inline constexpr bool
wide_ryu_directed_round_up(bool negative) noexcept
{
	if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::
			toward_plus_infinity)
	{
		return !negative;
	}
	else if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::
			toward_minus_infinity)
	{
		return negative;
	}
	else if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::away_from_zero)
	{
		return true;
	}
	else
	{
		static_assert(
			rounding ==
			::fast_io::manipulators::floating_rounding::toward_zero);
		return false;
	}
}

template <::fast_io::manipulators::floating_rounding rounding>
[[nodiscard]] inline constexpr bool wide_ryu_tie_choose_upper(
	__uint128_t lower, bool negative) noexcept
{
	if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::nearest_to_even)
	{
		// Consecutive integers have opposite parity, so exactly one is even.
		return (lower & 1u) != 0u;
	}
	else if constexpr (
		rounding ==
		::fast_io::manipulators::floating_rounding::nearest_to_odd)
	{
		return (lower & 1u) == 0u;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_toward_plus_infinity)
	{
		return !negative;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_toward_minus_infinity)
	{
		return negative;
	}
	else if constexpr (
		rounding == ::fast_io::manipulators::floating_rounding::
						nearest_away_from_zero)
	{
		return true;
	}
	else
	{
		static_assert(
			rounding == ::fast_io::manipulators::floating_rounding::
							nearest_toward_zero);
		return false;
	}
}

template <typename flt,
		  ::fast_io::manipulators::floating_rounding rounding>
	requires(
		(iec559_traits<flt>::mbits == 63u ||
		 iec559_traits<flt>::mbits == 112u) &&
		iec559_traits<flt>::ebits == 15u &&
		rounding !=
			::fast_io::manipulators::floating_rounding::
				nearest_to_even &&
		rounding !=
			::fast_io::manipulators::floating_rounding::
				current_environment)
[[nodiscard]] inline ::fast_io::details::wide_ryu_result
wide_ryu_policy(
	typename ::fast_io::details::iec559_traits<flt>::mantissa_type mantissa,
	::std::uint_least32_t binary_exponent, bool negative) noexcept
{
	using trait = ::fast_io::details::iec559_traits<flt>;
	using namespace ::fast_io::details::wide_ryu;
	constexpr auto exponent_mask{
		(static_cast<::std::uint_least32_t>(1u) << trait::ebits) -
		1u};
	if (binary_exponent == exponent_mask)
	{
		// Special encodings have no finite rounding interval or cache index.
		return {};
	}
	if (!mantissa && !binary_exponent)
	{
		return {0u, 0, true};
	}

	constexpr auto bias{
		static_cast<::std::int_least32_t>(
			(static_cast<::std::uint_least32_t>(1u)
			 << (trait::ebits - 1u)) -
			1u)};
	auto m2{static_cast<__uint128_t>(mantissa)};
	::std::int_least32_t e2{};
	if (binary_exponent)
	{
		m2 |= static_cast<__uint128_t>(1u) << trait::mbits;
		e2 = static_cast<::std::int_least32_t>(
				 binary_exponent) -
			 bias - static_cast<::std::int_least32_t>(trait::mbits) -
			 2;
	}
	else
	{
		e2 = 1 - bias -
			 static_cast<::std::int_least32_t>(trait::mbits) - 2;
	}

	auto const target_numerator{m2 << 2u};
	__uint128_t lower_numerator{};
	__uint128_t upper_numerator{};
	bool lower_closed{};
	bool upper_closed{};
	if constexpr (
		::fast_io::details::wide_ryu_policy_is_nearest<rounding>)
	{
		auto const asymmetric{
			static_cast<__uint128_t>(
				mantissa != 0u || binary_exponent == 0u)};
		lower_numerator =
			target_numerator - 1u - asymmetric;
		upper_numerator = target_numerator + 2u;
		auto const even{(m2 & 1u) == 0u};
		lower_closed = ::fast_io::details::
			wide_ryu_nearest_left_closed<rounding>(
				negative, even);
		upper_closed = ::fast_io::details::
			wide_ryu_nearest_right_closed<rounding>(
				negative, even);
	}
	else
	{
		auto const right_closed{
			::fast_io::details::
				wide_ryu_directed_round_up<rounding>(negative)};
		if (right_closed)
		{
			/*
			At a normal power of two, the predecessor distance is half one
			current-binade ulp, hence two quarter units.  All other finite
			fields, including subnormals, use four quarter units.
			*/
			auto const predecessor_distance{
				(!mantissa && 1u < binary_exponent) ? 2u : 4u};
			lower_numerator =
				target_numerator - predecessor_distance;
			upper_numerator = target_numerator;
			lower_closed = false;
			upper_closed = true;
		}
		else
		{
			lower_numerator = target_numerator;
			upper_numerator = target_numerator + 4u;
			lower_closed = true;
			upper_closed = false;
		}
	}

	__uint128_t lower_floor{};
	__uint128_t target_floor{};
	__uint128_t upper_floor{};
	auto const lower_delta{static_cast<unsigned>(target_numerator - lower_numerator)};
	auto const upper_delta{static_cast<unsigned>(upper_numerator - target_numerator)};
	auto const scale_policy_interval{[&](::std::uint_least64_t const *power, ::std::int_least32_t shift) noexcept {
		if constexpr (trait::mbits == 63u)
		{
			auto const scaled{::fast_io::details::wide_ryu_x87_scale_deltas(
				static_cast<::std::uint_least64_t>(m2), power,
				static_cast<unsigned>(shift), lower_delta, upper_delta)};
			lower_floor = scaled.lower;
			target_floor = scaled.center;
			upper_floor = scaled.upper;
		}
		else
		{
			auto const scaled{::fast_io::details::wide_ryu_f128_scale_deltas(
				target_numerator, power,
				static_cast<unsigned>(shift), lower_delta, upper_delta)};
			lower_floor = scaled.lower;
			target_floor = scaled.center;
			upper_floor = scaled.upper;
		}
	}};
	::std::int_least32_t e10{};
	::std::uint_least32_t divisibility_power{};
	bool scale_uses_power5{};
	if (0 <= e2)
	{
		auto const q{
			log10Pow2(e2) -
			static_cast<::std::uint_least32_t>(3 < e2)};
		e10 = static_cast<::std::int_least32_t>(q);
		auto const k{
			float_128_pow5_inv_bitcount +
			static_cast<::std::int_least32_t>(pow5bits(q)) - 1};
		auto const shift{
			-e2 + static_cast<::std::int_least32_t>(q) + k};
		::std::uint_least64_t power[4];
		generic_computeInvPow5(q, power);
		scale_policy_interval(power, shift);
		divisibility_power = q;
		scale_uses_power5 = true;
	}
	else
	{
		auto const q{
			log10Pow5(-e2) -
			static_cast<::std::uint_least32_t>(-e2 > 1)};
		e10 = static_cast<::std::int_least32_t>(q) + e2;
		auto const i{
			-e2 - static_cast<::std::int_least32_t>(q)};
		auto const k{
			static_cast<::std::int_least32_t>(
				pow5bits(static_cast<::std::uint_least32_t>(i))) -
			float_128_pow5_bitcount};
		auto const shift{
			static_cast<::std::int_least32_t>(q) - k};
		::std::uint_least64_t power[4];
		generic_computePow5(
			static_cast<::std::uint_least32_t>(i), power);
		scale_policy_interval(power, shift);
		divisibility_power = q;
	}

	auto const scaled_integer =
		[=](__uint128_t numerator) noexcept {
			if (scale_uses_power5)
			{
				/*
				n*2^e2/10^q = n*2^(e2-q)/5^q and e2>=q.
				The remaining denominator is exactly 5^q.  A nonzero u128
				cannot contain 5^q for q>floor(log_5(2^128))=55.
				*/
				return divisibility_power <= 55u &&
					   multipleOfPowerOf5(
						   numerator, divisibility_power);
			}
			/*
			n*5^(-e2-q)/2^q has the odd factor entirely in the numerator,
			so integrality is exactly divisibility by 2^q.  No nonzero u128
			is divisible by 2^128.
			*/
			return divisibility_power < 128u &&
				   multipleOfPowerOf2(
					   numerator, divisibility_power);
		};
	auto const lower_exact{scaled_integer(lower_numerator)};
	auto const target_exact{scaled_integer(target_numerator)};
	auto const upper_exact{scaled_integer(upper_numerator)};

	/*
	Normalize the real endpoints to the inclusive integer interval (5).
	The additions/subtractions are at most one.  Cached scaling leaves at
	least one admitted coefficient around the finite target, so the lower
	adjustment cannot overtake u128 max and an open upper endpoint cannot
	underflow zero.
	*/
	auto lower{
		lower_floor +
		static_cast<__uint128_t>(
			!lower_exact || !lower_closed)};
	auto upper{
		upper_floor -
		static_cast<__uint128_t>(
			upper_exact && !upper_closed)};

	::std::uint_least32_t removed{};
	::std::uint_least8_t guard{};
	bool sticky{!target_exact};
	while (lower <= target_floor && target_floor <= upper &&
		   (upper - lower) >= UINT64_C(100000000) &&
		   target_floor >= UINT64_C(1000000000)) [[unlikely]]
	{
		auto const [q_low, r_low]{::fast_io::details::wide_ryu_divmod1e8_u128(lower)};
		auto const [q_tgt, r_tgt]{::fast_io::details::wide_ryu_divmod1e8_u128(target_floor)};
		auto const [q_up, r_up]{::fast_io::details::wide_ryu_divmod1e8_u128(upper)};
		(void)r_up;
		sticky |= (guard != 0u) || ((r_tgt % 10000000u) != 0u);
		guard = static_cast<::std::uint_least8_t>(r_tgt / 10000000u);
		lower = q_low + static_cast<__uint128_t>(r_low != 0u);
		target_floor = q_tgt;
		upper = q_up;
		removed += 8u;
	}
	auto base_anchor{lower < target_floor ? lower : target_floor};
	if (lower <= upper && (upper - base_anchor) < UINT64_C(100000000)) [[likely]]
	{
		auto d_low{static_cast<::std::uint_least64_t>(lower - base_anchor)};
		auto d_tgt{static_cast<::std::uint_least64_t>(target_floor - base_anchor)};
		auto d_up{static_cast<::std::uint_least64_t>(upper - base_anchor)};
		for (;;)
		{
			if ((base_anchor >> 64u) == 0u &&
				static_cast<::std::uint_least64_t>(base_anchor) + d_tgt < 10u)
			{
				break;
			}
			auto const [qb, rb]{::fast_io::details::wide_ryu_divmod10_u128(base_anchor)};
			auto const next_d_low{(rb + d_low + 9u) / 10u};
			auto const next_d_up{(rb + d_up) / 10u};
			if (next_d_up < next_d_low)
			{
				break;
			}
			sticky |= guard != 0u;
			auto const tgt_sum{rb + d_tgt};
			auto const next_d_tgt{tgt_sum / 10u};
			guard = static_cast<::std::uint_least8_t>(tgt_sum - next_d_tgt * 10u);
			base_anchor = qb;
			d_low = next_d_low;
			d_tgt = next_d_tgt;
			d_up = next_d_up;
			++removed;
		}
		lower = base_anchor + d_low;
		target_floor = base_anchor + d_tgt;
		upper = base_anchor + d_up;
	}
	else
	{
		for (;;)
		{
			if (target_floor < 10u)
			{
				break;
			}
			auto const next_lower{
				lower / 10u +
				static_cast<__uint128_t>(lower % 10u != 0u)};
			auto const next_upper{upper / 10u};
			if (next_upper < next_lower)
			{
				break;
			}
			sticky |= guard != 0u;
			guard = static_cast<::std::uint_least8_t>(
				target_floor % 10u);
			target_floor /= 10u;
			lower = next_lower;
			upper = next_upper;
			++removed;
		}
	}

	bool prefer_upper{};
	if constexpr (
		::fast_io::details::wide_ryu_policy_is_nearest<rounding>)
	{
		if (guard != 5u)
		{
			prefer_upper = 5u < guard;
		}
		else if (sticky)
		{
			prefer_upper = true;
		}
		else
		{
			prefer_upper =
				::fast_io::details::
					wide_ryu_tie_choose_upper<rounding>(
						target_floor, negative);
		}
	}
	else
	{
		prefer_upper =
			::fast_io::details::
				wide_ryu_directed_round_up<rounding>(negative);
	}

	auto const lower_candidate{target_floor};
	auto const upper_candidate{target_floor + 1u};
	auto const preferred{
		prefer_upper ? upper_candidate : lower_candidate};
	auto const alternate{
		prefer_upper ? lower_candidate : upper_candidate};
	auto const in_interval =
		[=](__uint128_t candidate) noexcept {
			return lower <= candidate && candidate <= upper;
		};
	__uint128_t output{};
	if (in_interval(preferred))
	{
		output = preferred;
	}
	else if (in_interval(alternate))
	{
		output = alternate;
	}
	else
	{
		/*
		This can occur only if a cache arithmetic invariant is violated: by
		the bracketing theorem, one target-adjacent grid point belongs to the
		first nonempty interval.  A checked result keeps this new policy core
		total while the caller retains the exact reference as a cold fallback.
		*/
		return {};
	}
	while (output && (static_cast<::std::uint_least64_t>(output) & 1u) == 0u)
	{
		if ((static_cast<::std::uint_least64_t>(output) & 0xffu) == 0u) [[unlikely]]
		{
			auto const [q8, r8]{::fast_io::details::wide_ryu_divmod1e8_u128(output)};
			if (r8 == 0u)
			{
				output = q8;
				e10 += 8;
				continue;
			}
		}
		auto const [q1, r1]{::fast_io::details::wide_ryu_divmod10_u128(output)};
		if (r1 != 0u)
		{
			break;
		}
		output = q1;
		++e10;
	}
	return {
		output,
		static_cast<::std::int_least32_t>(
			e10 + static_cast<::std::int_least32_t>(removed)),
		true};
}

} // namespace fast_io::details

#endif
