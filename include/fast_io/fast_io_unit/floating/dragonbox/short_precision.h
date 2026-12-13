#pragma once

namespace fast_io::details
{

inline constexpr ::std::int_least32_t mul_ln2_div_ln10_floor(::std::int_least32_t) noexcept;
inline constexpr ::std::int_least32_t mul_ln10_div_ln2_floor(::std::int_least32_t) noexcept;

struct short_decimal_precision_result
{
	::std::uint_least32_t coefficient;
	::std::int_least32_t exponent;
};

// Nearest conversion to at most nine digits needs scales in [-307, 332].
// The DA cache supplies [-293, 324]. These are the high words of the few
// remaining powers, floor(10^scale * 2^(63 - floor(log2(10^scale)))).
inline constexpr ::std::uint_least64_t short_decimal_precision_low_powers[]{
	0x8fd0c16206306babULL, 0xb3c4f1ba87bc8696ULL, 0xe0b62e2929aba83cULL,
	0x8c71dcd9ba0b4925ULL, 0xaf8e5410288e1b6fULL, 0xdb71e91432b1a24aULL,
	0x892731ac9faf056eULL, 0xab70fe17c79ac6caULL, 0xd64d3d9db981787dULL,
	0x85f0468293f0eb4eULL, 0xa76c582338ed2621ULL, 0xd1476e2c07286faaULL,
	0x82cca4db847945caULL, 0xa37fce126597973cULL};

inline constexpr ::std::uint_least64_t short_decimal_precision_high_powers[]{
	0xc5a05277621be293ULL, 0xf70867153aa2db38ULL, 0x9a65406d44a5c903ULL,
	0xc0fe908895cf3b44ULL, 0xf13e34aabb430a15ULL, 0x96c6e0eab509e64dULL,
	0xbc789925624c5fe0ULL, 0xeb96bf6ebadf77d8ULL};

[[nodiscard]] inline constexpr ::std::uint_least64_t short_decimal_precision_power(
	::std::int_least32_t scale) noexcept
{
	if (scale < -293) [[unlikely]]
	{
		return short_decimal_precision_low_powers[static_cast<::std::size_t>(scale + 307)];
	}
	if (324 < scale) [[unlikely]]
	{
		return short_decimal_precision_high_powers[static_cast<::std::size_t>(scale - 325)];
	}
	return ::fast_io::details::da::cached_data.powers[scale].hi;
}

#if defined(FAST_IO_ENABLE_DA_BT_PRECISION)
/*
Theorem DA-BT-ShortPrecision (Branchless Contiguous Scale & Shift Cache):
For `digits in [1, 9]` and all finite IEEE binary32 / binary64 exponents,
`scale = digits - 1 - floor(b * log10(2))` lies in `[-307, 332]` (`640` entries).
Precomputing `power_minus_one = short_decimal_precision_power(scale) - 1u`
(`5.00 KiB`) and `shift_base = 61 - floor(scale * log2(10))` (`1.25 KiB`) removes
both out-of-range branches (`scale < -293`, `324 < scale`), the `- 1u` decrement,
and the runtime `mul_ln10_div_ln2_floor(scale)` multiply-shift from the hot path.
*/
struct alignas(64) da_bt_short_precision_cache_type
{
	inline static constexpr ::std::int_least32_t minimum_scale{-307};
	inline static constexpr ::std::int_least32_t maximum_scale{332};
	inline static constexpr ::std::size_t count{
		static_cast<::std::size_t>(maximum_scale - minimum_scale + 1)};

	::std::uint_least64_t power_minus_one[count]{};
	::std::int_least16_t shift_base[count]{};

	consteval da_bt_short_precision_cache_type() noexcept
	{
		for (::std::int_least32_t s{minimum_scale}; s <= maximum_scale; ++s)
		{
			auto const idx{static_cast<::std::size_t>(s - minimum_scale)};
			power_minus_one[idx] = short_decimal_precision_power(s) - 1u;
			auto const p_exp{static_cast<::std::int_least32_t>((s * 1741647) >> 19)};
			shift_base[idx] = static_cast<::std::int_least16_t>(61 - p_exp);
		}
	}
};

#if __has_cpp_attribute(__gnu__::__visibility__) && 'A' == 0x41
[[__gnu__::__visibility__("hidden")]]
#endif
inline constexpr da_bt_short_precision_cache_type da_bt_short_precision_cache{};
#endif

/*
Theorem DA-SP (10-Mode Single-Multiply Short Precision for 1..9 Digits):
Let x > 0 be a finite binary32 or binary64 magnitude normalized to
`normalized in [2^63, 2^64)` with binary exponent `b = floor(log2(x))`, and let
`scale = digits - 1 - floor(b * log10(2))`. Using the strict downward 64-bit
multiplier `power = floor(P*) - 1`, the exact unshifted product
`Z* = normalized * P* / 2^64` satisfies:

	1/2 <= Z* - product < 3,    2 * x * 10^scale = Z* / 2^shift,    shift >= 31.

Consequently:
  1. Whenever `(~product & mask) >= 2`, `Z*` lies strictly inside the open grid
	 interval `(doubled * 2^shift, (doubled + 1) * 2^shift)`, so
	 `2 * x * 10^scale` is strictly in `(doubled, doubled + 1)` and can equal
	 neither an integer nor a decimal half-integer!
  2. When `(~product & mask) < 2`, `2 * x * 10^scale` lies in
	 `(doubled, doubled + 1 + 2^(1 - shift))`:
	 * Under all six nearest policies, rounding can change or hit an exact tie
	   iff `doubled` precedes a half-point (`higher_decade ? doubled % 20 == 9
	   : (doubled & 1) == 0`); outside that rare case all six nearest policies
	   select `(doubled + 1) / 2` or `(doubled + 10) / 20`.
	 * Under all four directed policies, `floor`/`ceil` can change or hit an
	   exact integer iff `doubled` precedes an integer grid point
	   (`higher_decade ? doubled % 20 == 19 : (doubled & 1) == 1`, which also
	   covers `doubled == 2 * limit - 1` where `higher_decade` transitions!);
	   outside that rare case `x` lies strictly inside `(q, q + 1)`, so
	   `q + directed_round_up<rounding>(negative)` is exact in one `umulh`.
*/
template <typename flt,
		  ::fast_io::manipulators::floating_rounding rounding =
			  ::fast_io::manipulators::floating_rounding::nearest_to_even>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr short_decimal_precision_result round_short_decimal_precision(
	typename iec559_traits<flt>::mantissa_type mantissa,
	::std::uint_least32_t raw_exponent, ::std::uint_least32_t digits, bool negative = false) noexcept
{
	using trait = iec559_traits<flt>;
	constexpr auto bias{static_cast<::std::int_least32_t>(
		(1u << (trait::ebits - 1u)) - 1u)};
	constexpr auto normal_shift{static_cast<::std::uint_least32_t>(63u - trait::mbits)};
	auto normalized{static_cast<::std::uint_least64_t>(mantissa)};
	auto binary_exponent{static_cast<::std::int_least32_t>(raw_exponent) - bias};
	if (raw_exponent)
	{
		normalized = (normalized << normal_shift) | (::std::uint_least64_t{1} << 63u);
	}
	else
	{
		auto const shift{static_cast<::std::uint_least32_t>(::std::countl_zero(normalized))};
		normalized <<= shift;
		binary_exponent += 1 + static_cast<::std::int_least32_t>(normal_shift) -
						   static_cast<::std::int_least32_t>(shift);
	}

	auto const decimal_exponent{::fast_io::details::mul_ln2_div_ln10_floor(binary_exponent)};
	auto const scale{static_cast<::std::int_least32_t>(digits) - 1 - decimal_exponent};
#if defined(FAST_IO_ENABLE_DA_BT_PRECISION)
	auto const bt_idx{static_cast<::std::size_t>(scale - da_bt_short_precision_cache_type::minimum_scale)};
	auto const power{da_bt_short_precision_cache.power_minus_one[bt_idx]};
	auto const product{::fast_io::intrinsics::umulh(normalized, power)};
	auto const shift{static_cast<::std::uint_least32_t>(
		static_cast<::std::int_least32_t>(da_bt_short_precision_cache.shift_base[bt_idx]) - binary_exponent)};
#else
	auto const power{short_decimal_precision_power(scale) - 1u};
	auto const product{::fast_io::intrinsics::umulh(normalized, power)};
	auto const power_exponent{::fast_io::details::mul_ln10_div_ln2_floor(scale)};
	auto const shift{static_cast<::std::uint_least32_t>(61 - binary_exponent - power_exponent)};
#endif
	auto const mask{(::std::uint_least64_t{1} << shift) - 1u};
	auto const doubled{static_cast<::std::uint_least32_t>(product >> shift)};
	auto const limit{static_cast<::std::uint_least32_t>(
		::fast_io::details::da::uint64_power10_table[digits])};
	bool const higher_decade{2u * limit <= doubled};

	if constexpr (::fast_io::details::floating_rounding_is_nearest<rounding>)
	{
		(void)negative;
		if ((~product & mask) < 2u) [[unlikely]]
		{
			bool const midpoint{higher_decade ? doubled % 20u == 9u : (doubled & 1u) == 0u};
			if (midpoint)
			{
				return {};
			}
		}
		auto const rounded{(doubled + 1u) / 2u};
		auto const rebased{(doubled + 10u) / 20u};
		auto const coefficient{higher_decade ? rebased : rounded};
		bool const carry{coefficient == limit};
		return {carry ? limit / 10u : coefficient,
				decimal_exponent + static_cast<::std::int_least32_t>(higher_decade || carry)};
	}
	else
	{
		if ((~product & mask) < 2u) [[unlikely]]
		{
			bool const boundary{higher_decade ? doubled % 20u == 19u : (doubled & 1u) == 1u};
			if (boundary)
			{
				return {};
			}
		}
		auto const inc{static_cast<::std::uint_least32_t>(
			::fast_io::details::floating_rounding_directed_round_up<rounding>(negative))};
		auto const rounded{(doubled / 2u) + inc};
		auto const rebased{(doubled / 20u) + inc};
		auto const coefficient{higher_decade ? rebased : rounded};
		bool const carry{coefficient == limit};
		return {carry ? limit / 10u : coefficient,
				decimal_exponent + static_cast<::std::int_least32_t>(higher_decade || carry)};
	}
}

} // namespace fast_io::details
