#pragma once

#include "interchange_cast.h"

namespace fast_io
{
namespace details
{

template <fp8_format F>
struct interchange_floating_traits<basic_float8<F>>
{
	static constexpr int radix{2};
	static constexpr bool negative(basic_float8<F> v) noexcept
	{
		return (v.bits & 128u) != 0;
	}
	static constexpr bool finite(basic_float8<F> v) noexcept
	{
		return (v.bits & 127u) <= fp8_last_finite<F>;
	}
	/// @brief Determines the decimal order for format selection; zero and specials return zero.
	static constexpr int adjusted_exponent(basic_float8<F> v) noexcept
	{
		auto code{static_cast<unsigned>(v.bits) & 127u};
		if (!code || code > fp8_last_finite<F>)
		{
			return 0;
		}
		// Each positive threshold is the first encoding with value >= 10^k.
		// Order of finite magnitude codes is numerical order, including subnormals.
		constexpr auto thresholds = [] {
			::fast_io::freestanding::array<unsigned, 9> first{};
			::std::uint_least64_t scale{10000u};
			::std::uint_least64_t power{1u};
			unsigned i{1};
			for (auto &threshold : first)
			{
				while (i <= fp8_last_finite<F> &&
					   static_cast<::std::uint_least64_t>(fp8_magnitude<F>(i) * 131072.0f) * scale < power * 131072u)
				{
					++i;
				}
				threshold = i;
				if (scale != 1u)
				{
					scale /= 10u;
				}
				else
				{
					power *= 10u;
				}
			}
			return first;
		}();
		int exponent{-5};
		for (auto threshold : thresholds)
		{
			exponent += static_cast<int>(code >= threshold);
		}
		return exponent;
	}
};

/// @brief Computes the exact round-trip interval in units of 2^-17.
/// @details This unit also represents the smallest halfway point of E5M2. Scaling a
/// finite code or its virtual successor is exact even at the largest exponent.
template <fp8_format F>
inline constexpr ::std::uint_least64_t fp8_units(unsigned index) noexcept
{
	return static_cast<::std::uint_least64_t>(fp8_magnitude<F>(index) * 131072.0f);
}

struct fp8_short_decimal
{
	unsigned coefficient;
	int exponent;
};

/// @brief Finds the closest shortest decimal in the target rounding cell.
/// @details Try each decimal grid from coarse to fine. The nearest grid point on each
/// side suffices because each rounding cell is an interval. Ties between spellings
/// prefer an even decimal coefficient. Three significant digits suffice for OFP8.
/// All comparisons use integer units and a common power-of-ten denominator.
template <fp8_format F, manipulators::floating_rounding R>
inline constexpr fp8_short_decimal fp8_shortest(unsigned index, bool negative) noexcept
{
	auto x{fp8_units<F>(index)}, prev{fp8_units<F>(index - 1)}, next{fp8_units<F>(index + 1)};
	::std::uint_least64_t low{}, high{};
	bool include_low{}, include_high{};
	if constexpr (scan_decfloat_nearest_rounding<R>)
	{
		low = (prev + x) / 2;
		high = (x + next) / 2;
		include_low = scan_decfloat_nearest_tie_round_up<R>(negative, (index - 1u) * 2u);
		include_high = !scan_decfloat_nearest_tie_round_up<R>(negative, index * 2u);
	}
	else if (scan_decfloat_directed_round_up<R>(negative))
	{
		low = prev;
		high = x;
		include_high = true;
	}
	else
	{
		low = x;
		high = next;
		include_low = true;
	}
	// Units times 10^7 fit in 64 bits, including the 65536 overflow neighbor.
	::std::uint_least64_t grid{UINT64_C(13107200000)};
	for (int exponent{5};; --exponent)
	{
		auto floor{x / grid};
		auto rem{x % grid};
		bool up{rem > grid - rem || (rem == grid - rem && (floor & 1u))};
		for (unsigned attempt{}; attempt != 2; ++attempt)
		{
			auto coefficient{floor + static_cast<unsigned>(up)};
			auto candidate{coefficient * grid};
			if (coefficient && (candidate > low || (include_low && candidate == low)) &&
				(candidate < high || (include_high && candidate == high)))
			{
				return {static_cast<unsigned>(coefficient), exponent};
			}
			up = !up;
		}
		if (exponent > 0)
		{
			grid /= 10u;
		}
		else
		{
			x *= 10u;
			low *= 10u;
			high *= 10u;
		}
	}
}

/// @brief Caches the decimal coefficient and exponent for each finite nonzero magnitude.
/// @details Signed rounding directions select a separate table only when the sign changes the rounding cell.
template <fp8_format F, manipulators::floating_rounding R, bool Negative>
inline constexpr auto fp8_shortest_table = [] {
	::fast_io::freestanding::array<fp8_short_decimal, fp8_last_finite<F> + 1> table{};
	for (unsigned i{1}; i < table.size(); ++i)
	{
		table[i] = fp8_shortest<F, R>(i, Negative);
	}
	return table;
}();

/// @brief Selects the decimal rounding cell for a finite nonzero OFP8 encoding.
template <manipulators::floating_rounding R, fp8_format F>
inline constexpr fp8_short_decimal fp8_shortest_for(basic_float8<F> value) noexcept
{
	using mode = manipulators::floating_rounding;
	if constexpr (R == mode::current_environment)
	{
		switch (current_floating_rounding())
		{
		case mode::toward_plus_infinity:
			return fp8_shortest_for<mode::toward_plus_infinity>(value);
		case mode::toward_minus_infinity:
			return fp8_shortest_for<mode::toward_minus_infinity>(value);
		case mode::toward_zero:
			return fp8_shortest_for<mode::toward_zero>(value);
		default:
			return fp8_shortest_for<mode::nearest_to_even>(value);
		}
	}
	else
	{
		unsigned const magnitude{static_cast<unsigned>(value.bits) & 127u};
		if constexpr (R == mode::toward_plus_infinity || R == mode::toward_minus_infinity ||
					  R == mode::nearest_toward_plus_infinity || R == mode::nearest_toward_minus_infinity)
		{
			if (value.bits & 128u)
			{
				return fp8_shortest_table<F, R, true>[magnitude];
			}
		}
		return fp8_shortest_table<F, R, false>[magnitude];
	}
}

struct fp8_exact_decimal_entry
{
	unsigned char digits[13u];
	unsigned char size;
	::std::int_least8_t exponent;
};

/**
 * @brief Caches the terminating decimal value of each finite OFP8 magnitude.
 * @details Cancelling powers of two leaves a significand of at most fifteen
 *          and a power of five at most sixteen. The product fits thirteen
 *          digits. Integral magnitudes fit five digits. The sign and rounding
 *          choice are independent of this table.
 */
template <fp8_format F>
inline constexpr auto fp8_exact_decimal_table = []() consteval {
	::fast_io::freestanding::array<fp8_exact_decimal_entry, fp8_last_finite<F> + 1u> table{};
	table[0].size = 1u;
	for (unsigned code{1u}; code != table.size(); ++code)
	{
		auto coefficient{fp8_units<F>(code)};
		int exponent{-17};
		for (; exponent && (coefficient & 1u) == 0u; ++exponent)
		{
			coefficient >>= 1u;
		}
		coefficient *= exact_precision_small_power(5u, static_cast<unsigned>(-exponent));
		for (; coefficient % 10u == 0u; ++exponent)
		{
			coefficient /= 10u;
		}
		auto const count{chars_len<10u, true>(coefficient)};
		auto &entry{table[code]};
		entry.size = static_cast<unsigned char>(count);
		entry.exponent = static_cast<::std::int_least8_t>(exponent);
		for (auto i{count}; i != 0u; coefficient /= 10u)
		{
			entry.digits[--i] = static_cast<unsigned char>(coefficient % 10u);
		}
	}
	return table;
}();

/** @brief Loads a decimal carrier for the common exact precision writer. */
template <fp8_format F>
[[nodiscard]] inline constexpr exact_precision_decimal<float> fp8_exact_decimal(unsigned code) noexcept
{
	auto const &entry{fp8_exact_decimal_table<F>[code]};
	exact_precision_decimal<float> decimal{};
	::fast_io::details::non_overlapped_copy_n(entry.digits, sizeof(entry.digits), decimal.digits);
	decimal.size = entry.size;
	decimal.exponent = entry.exponent;
	return decimal;
}

/// @brief Formats an OFP8 infinity or NaN from its binary32 fields.
/// @details The caller has classified the magnitude as nonfinite. Keep the
///          expanded payload in integer storage because moving a signaling NaN
///          through a binary32 return register can quiet it and raise FE_INVALID.
template <manipulators::scalar_flags Flags, ::std::integral C, fp8_format F>
inline constexpr C *fp8_print_nonfinite(C *out, basic_float8<F> value) noexcept
{
	auto const fields{floating_scalar_proxy_fields<float>(fp8_expand_bits(value))};
	return prsv_fp_nan_impl<Flags.showpos, Flags.uppercase, Flags.nan_show_sign,
							Flags.nan_show_type, 23u>(out, fields.mantissa, fields.sign);
}

/// @brief Renders a shortest decimal or an exact hexadecimal OFP8 value.
template <manipulators::scalar_flags Flags, ::std::integral C, fp8_format F>
inline constexpr C *fp8_print_base(C *out, basic_float8<F> value) noexcept
{
	using bridge = manipulators::scalar_manip_t<Flags, float>;
	unsigned const code{static_cast<unsigned>(value.bits) & 127u};
	if (code > fp8_last_finite<F>)
	{
		return fp8_print_nonfinite<Flags>(out, value);
	}
	if constexpr (Flags.floating == manipulators::floating_format::hexfloat)
	{
		return print_reserve_define(io_reserve_type<C, bridge>, out, bridge{fp8_expand(value)});
	}
	else
	{
		if (!code)
		{
			return print_reserve_define(io_reserve_type<C, bridge>, out, bridge{fp8_expand(value)});
		}
		bool negative{(value.bits & 128u) != 0};
		if (negative)
		{
			*out++ = ::fast_io::char_literal_v<u8'-', C>;
		}
		else if constexpr (Flags.showpos)
		{
			*out++ = ::fast_io::char_literal_v<u8'+', C>;
		}
		auto dec{fp8_shortest_for<Flags.rounding>(value)};
		if constexpr (Flags.floating == manipulators::floating_format::fixed)
		{
			return print_rsv_fp_fixed_decision_impl<float, Flags.comma, Flags.json_float>(out, dec.coefficient, dec.exponent);
		}
		return print_rsv_fp_decision_impl<float, Flags.comma, Flags.uppercase_e, Flags.floating, Flags.json_float>(
			out, dec.coefficient, dec.exponent);
	}
}

#if defined(FAST_IO_ENABLE_DA_BT_NARROW_FLT)
/*
Theorem DA-BT-FP8-Direct256 (Branch-Free Complete 256-State OFP8 Table):
An 8-bit OFP8 (`float8_e4m3fn` or `float8_e5m2`) value has exactly 256 bit
patterns. Under every non-environment rounding and non-fixed presentation, the
complete signed spelling (including `-1.5e-05`, `-0x1.cp+15`, and `-nan(snan)`)
is at most 14 characters, whereas `print_reserve_size` reserves 19 bytes.
Precomputing all 256 16-byte entries (`4.00 KiB`) via `fp8_print_base` at
`consteval` time reduces runtime formatting to one 16-byte copy + length add
with zero branches, zero divisions, and 100% bit-exact output parity.
*/
template <fp8_format F, manipulators::scalar_flags Flags>
struct alignas(64) fp8_bt_direct_table_type
{
	struct alignas(16) entry
	{
		char text[15]{};
		unsigned char length{};
	};

	entry entries[256u]{};

	consteval fp8_bt_direct_table_type() noexcept
	{
		for (unsigned b{}; b != 256u; ++b)
		{
			char scratch[32]{};
			auto *const end{fp8_print_base<Flags>(
				scratch, basic_float8<F>::from_bits(static_cast<::std::uint_least8_t>(b)))};
			auto const len{static_cast<::std::size_t>(end - scratch)};
			if (len > 15u)
			{
				::fast_io::fast_terminate();
			}
			for (::std::size_t k{}; k != len; ++k)
			{
				entries[b].text[k] = scratch[k];
			}
			entries[b].length = static_cast<unsigned char>(len);
		}
	}
};

template <fp8_format F, manipulators::scalar_flags Flags>
inline constexpr fp8_bt_direct_table_type<F, Flags> fp8_bt_direct_table{};
#endif

template <manipulators::scalar_flags Flags, ::std::integral C, fp8_format F, bool exact_bounds = false>
inline constexpr C *fp8_print(C *out, basic_float8<F> value) noexcept
{
#if defined(FAST_IO_ENABLE_DA_BT_NARROW_FLT)
	if constexpr (!exact_bounds && ::std::same_as<C, char> && ::fast_io::details::is_ascii<C> &&
				  Flags.floating != manipulators::floating_format::fixed &&
				  Flags.rounding != manipulators::floating_rounding::current_environment)
	{
		if (!::std::is_constant_evaluated())
		{
			auto const &e{fp8_bt_direct_table<F, Flags>.entries[static_cast<unsigned char>(value.bits)]};
			::fast_io::freestanding::my_memcpy(out, e.text, 16u);
			return out + e.length;
		}
	}
#endif
	return fp8_print_base<Flags>(out, value);
}

} // namespace details

/// @brief Uses the ordinary scalar manipulator as the public output representation.
template <fp8_format F>
inline constexpr auto print_alias_define(io_alias_t, basic_float8<F> value) noexcept
{
	return manipulators::scalar_manip_t<manipulators::floating_point_default_scalar_flags, basic_float8<F>>{value};
}

/// @brief Captures the destination by reference for the streaming scanner.
template <fp8_format F>
inline constexpr auto scan_alias_define(io_alias_t, basic_float8<F> &value) noexcept
{
	return manipulators::scalar_manip_t<manipulators::floating_point_default_scalar_flags, basic_float8<F> &>{value};
}

/// @brief Reserves space for shortest OFP8 or a binary32 special-value spelling.
template <::std::integral C, manipulators::scalar_flags Flags, fp8_format F>
inline constexpr ::std::size_t print_reserve_size(io_reserve_type_t<C, manipulators::scalar_manip_t<Flags, basic_float8<F>>>) noexcept
{
	return print_reserve_size(io_reserve_type<C, manipulators::scalar_manip_t<Flags, float>>);
}

/// @brief Writes the signed OFP8 value under its presentation and rounding flags.
template <::std::integral C, manipulators::scalar_flags Flags, fp8_format F>
inline constexpr C *print_reserve_define(io_reserve_type_t<C, manipulators::scalar_manip_t<Flags, basic_float8<F>>>, C *out,
										 manipulators::scalar_manip_t<Flags, basic_float8<F>> value) noexcept
{
	return details::fp8_print<Flags>(out, value.reference);
}

/// @brief Computes the binary32 reserve bound from the requested precision.
/// @details The bound is independent of the floating value, including NaNs.
template <::std::integral C, manipulators::scalar_flags Flags, fp8_format F>
inline constexpr ::std::size_t print_reserve_size(io_reserve_type_t<C, manipulators::scalar_manip_precision_t<Flags, basic_float8<F>>>,
												  manipulators::scalar_manip_precision_t<Flags, basic_float8<F>> value) noexcept
{
	using bridge = manipulators::scalar_manip_precision_t<Flags, float>;
	return print_reserve_size(io_reserve_type<C, bridge>, bridge{0.0f, value.precision});
}

/// @brief Rounds the exact dyadic value on the requested significant, fractional or hex grid.
template <::std::integral C, manipulators::scalar_flags Flags, fp8_format F>
inline constexpr C *print_reserve_define(io_reserve_type_t<C, manipulators::scalar_manip_precision_t<Flags, basic_float8<F>>>, C *out,
										 manipulators::scalar_manip_precision_t<Flags, basic_float8<F>> value) noexcept
{
	using format = manipulators::floating_format;
	unsigned const code{static_cast<unsigned>(value.reference.bits) & 127u};
	if (code > details::fp8_last_finite<F>)
	{
		return details::fp8_print_nonfinite<Flags>(out, value.reference);
	}
	// The measured Linux Clang placement keeps the rounding switch out of
	// the concrete-policy emitters. Other frontends use the binary32 bridge.
#if defined(__clang__) && defined(__linux__) && defined(__x86_64__)
	constexpr bool widen_environment{};
#else
	constexpr bool widen_environment{
		Flags.rounding == manipulators::floating_rounding::current_environment};
#endif
	if constexpr (Flags.floating == format::hexfloat || widen_environment)
	{
		using bridge = manipulators::scalar_manip_precision_t<Flags, float>;
		return print_reserve_define(io_reserve_type<C, bridge>, out, bridge{details::fp8_expand(value.reference), value.precision});
	}
	else
	{
		auto const negative{(value.reference.bits & 128u) != 0u};
		auto decimal{details::fp8_exact_decimal<F>(code)};
		auto const significant{details::exact_precision_round_for_presentation<
			Flags.floating, Flags.precision, Flags.rounding>(decimal, value.precision, negative)};
		out = details::print_rsv_fp_sign_impl<Flags.showpos>(out, negative);
		return details::print_rsvflt_rounded_precision_define_impl<
			float, Flags.comma, Flags.uppercase_e, Flags.floating, Flags.precision, Flags.json_float>(
			out, decimal, value.precision, significant);
	}
}

/// @brief Bounds a precision interval using the exact binary32 expansion as the largest presentation.
template <::std::integral C, manipulators::scalar_flags Flags, fp8_format F>
inline constexpr ::std::size_t print_reserve_size(io_reserve_type_t<C, manipulators::floating_scalar_precision_range_manip_t<Flags, basic_float8<F>>>,
												  manipulators::floating_scalar_precision_range_manip_t<Flags, basic_float8<F>> value) noexcept
{
	return details::print_floating_precision_range_reserve_size<Flags, float>(value.minimum_precision, value.maximum_precision);
}

/// @brief Preserves an OFP8 shortest spelling inside the interval and rounds the exact value outside it.
/// @details The interval is compared with the length of the target-format round-trip coefficient.
/// A binary32 spelling of that same value can require more digits.
template <::std::integral C, manipulators::scalar_flags Flags, fp8_format F>
inline constexpr C *print_reserve_define(io_reserve_type_t<C, manipulators::floating_scalar_precision_range_manip_t<Flags, basic_float8<F>>>,
										 C *out, manipulators::floating_scalar_precision_range_manip_t<Flags, basic_float8<F>> value) noexcept
{
	using precision = manipulators::floating_precision;
	unsigned const code{static_cast<unsigned>(value.reference.bits) & 127u};
	auto digits{code && code <= details::fp8_last_finite<F>
					? details::chars_len<10u, true>(details::fp8_shortest_for<Flags.rounding>(value.reference).coefficient)
					: 1u};
	auto const plan{details::make_floating_precision_range_plan(digits, value.minimum_precision, value.maximum_precision)};
	if (plan.shortest || code > details::fp8_last_finite<F>)
	{
		return details::fp8_print<Flags>(out, value.reference);
	}
	if (plan.preserve)
	{
		using field = manipulators::scalar_manip_precision_t<
			details::floating_precision_mani_flags_cache<Flags, precision::significant_preserve_trailing_zero>,
			basic_float8<F>>;
		return print_reserve_define(io_reserve_type<C, field>, out, field{value.reference, plan.precision});
	}
	using field = manipulators::scalar_manip_precision_t<
		details::floating_precision_mani_flags_cache<Flags, precision::significant>, basic_float8<F>>;
	return print_reserve_define(io_reserve_type<C, field>, out, field{value.reference, plan.precision});
}

/// @brief Uses the binary32 bound for the smaller OFP8 exact decimal expansion.
template <::std::integral C, manipulators::scalar_flags Flags, fp8_format F>
inline constexpr ::std::size_t print_reserve_size(io_reserve_type_t<C, manipulators::exact_decimal_manip_t<Flags, basic_float8<F>>>) noexcept
{
	return print_reserve_size(io_reserve_type<C, manipulators::exact_decimal_manip_t<Flags, float>>);
}

/// @brief Emits the full decimal expansion or a nonfinite spelling.
template <::std::integral C, manipulators::scalar_flags Flags, fp8_format F>
inline constexpr C *print_reserve_define(io_reserve_type_t<C, manipulators::exact_decimal_manip_t<Flags, basic_float8<F>>>, C *out,
										 manipulators::exact_decimal_manip_t<Flags, basic_float8<F>> value) noexcept
{
	unsigned const code{static_cast<unsigned>(value.reference.bits) & 127u};
	if (code > details::fp8_last_finite<F>)
	{
		return details::fp8_print_nonfinite<Flags>(out, value.reference);
	}
	out = details::print_rsv_fp_sign_impl<Flags.showpos>(out, (value.reference.bits & 128u) != 0u);
	return details::print_floating_exact_decimal_body<Flags>(out, details::fp8_exact_decimal<F>(code));
}

namespace details
{

/// @brief Narrows an existing scanner result, resolving decimal or hexadecimal midpoint ambiguity from its lexical state.
/// @details FP8 values and the midpoints between adjacent magnitudes are exactly representable in binary32.
/// A directed rounding composes in the same direction on nested grids. For nearest rounding, a binary32
/// midpoint alone is ambiguous. Re-evaluate the saved digits toward and away from zero to distinguish the
/// lower open side, exact equality and upper open side. Pass the lexer result by reference so an x87
/// parameter copy cannot quiet a signaling NaN before its representation is narrowed.
template <manipulators::floating_rounding R, fp8_format F, typename Compare>
inline constexpr parse_code fp8_assign(basic_float8<F> &dest, float const &expanded, bool special, Compare compare) noexcept
{
	using mode = manipulators::floating_rounding;
	if constexpr (R == mode::current_environment)
	{
		switch (current_floating_rounding())
		{
		case mode::toward_plus_infinity:
			return fp8_assign<mode::toward_plus_infinity>(dest, expanded, special, compare);
		case mode::toward_minus_infinity:
			return fp8_assign<mode::toward_minus_infinity>(dest, expanded, special, compare);
		case mode::toward_zero:
			return fp8_assign<mode::toward_zero>(dest, expanded, special, compare);
		default:
			return fp8_assign<mode::nearest_to_even>(dest, expanded, special, compare);
		}
	}
	else
	{
		auto const bits{fp_translate_nan_encoding<23u, 8u>(::std::bit_cast<::std::uint_least32_t>(expanded))};
		unsigned const sign{(bits >> 24u) & 128u};
		auto absbits{bits & 0x7fffffffu};
		unsigned code{};
		if (special)
		{
			if (absbits == 0x7f800000u)
			{
				if constexpr (F == fp8_format::e4m3fn)
				{
					return parse_code::overflow;
				}
				code = 124u;
			}
			else if constexpr (F == fp8_format::e4m3fn)
			{
				code = 127u;
			}
			else
			{
				code = 124u | ((absbits >> 21u) & 3u);
			}
			if (absbits > 0x7f800000u && code == 124u)
			{
				code = 125u;
			}
		}
		else
		{
			constexpr unsigned m{fp8_fraction_bits<F>}, bias{(1u << (6u - m)) - 1u}, last{fp8_last_finite<F>};
			auto const x{::std::bit_cast<float>(absbits)};
			constexpr unsigned normal_start{(128u - bias) << 23u};
			if (absbits >= normal_start)
			{
				code = (absbits - ((127u - bias) << 23u)) >> (23u - m);
				if (code > last)
				{
					code = last;
				}
			}
			else
			{
				code = static_cast<unsigned>(x * static_cast<float>(1u << (bias + m - 1u)));
			}
			if (x != fp8_magnitude<F>(code))
			{
				if constexpr (scan_decfloat_nearest_rounding<R>)
				{
					auto const middle{(fp8_magnitude<F>(code) + fp8_magnitude<F>(code + 1u)) * 0.5f};
					if (x == middle)
					{
						int side{compare(middle)};
						if (side > 0 || (!side && scan_decfloat_nearest_tie_round_up<R>(sign != 0, code * 2u)))
						{
							++code;
						}
					}
					else if (x > middle)
					{
						++code;
					}
				}
				else if (scan_decfloat_directed_round_up<R>(sign != 0))
				{
					++code;
				}
				if (!code || code > last)
				{
					return parse_code::overflow;
				}
			}
		}
		dest.bits = static_cast<::std::uint_least8_t>(sign | code);
		return parse_code::ok;
	}
}

/// @brief Commits a complete field from a shared binary32 lexer with access to its original digits.
template <manipulators::scalar_flags Flags, bool WithPrecision = false, fp8_format F, typename State>
inline constexpr parse_code fp8_finish(State const &state, float const &value, parse_code result, basic_float8<F> &dest, ::std::size_t precision = 0u) noexcept
{
	if (result != parse_code::ok)
	{
		return result;
	}
	constexpr bool hex{Flags.floating == manipulators::floating_format::hexfloat};
	auto compare = [&](float middle) noexcept {
		constexpr auto down{set_floating_rounding_flag(Flags, manipulators::floating_rounding::toward_zero)};
		constexpr auto up{set_floating_rounding_flag(Flags, manipulators::floating_rounding::away_from_zero)};
		float lower{}, upper{};
		// Reaching this callback proves the original token is finite and within one
		// binary32 rounding step of a nonzero FP8 midpoint. Both assignments succeed.
		if constexpr (hex)
		{
			static_cast<void>(scan_hexfloat_context_assign<float, down>(state, lower));
			static_cast<void>(scan_hexfloat_context_assign<float, up>(state, upper));
		}
		else if constexpr (WithPrecision)
		{
			auto const exponent{state.exponent_has_digit ? scan_decfloat_context_exponent(state) : 0};
			static_cast<void>(scan_decfloat_assign_precision<float, Flags.precision, Flags.rounding, down.rounding>(
				lower, state.negative, state.significand_state, exponent, precision));
			static_cast<void>(scan_decfloat_assign_precision<float, Flags.precision, Flags.rounding, up.rounding>(
				upper, state.negative, state.significand_state, exponent, precision));
		}
		else
		{
			static_cast<void>(scan_decfloat_context_assign<float, down, false>(state, lower));
			static_cast<void>(scan_decfloat_context_assign<float, up, false>(state, upper));
		}
		auto magnitude = [](float f) { return ::std::bit_cast<::std::uint_least32_t>(f) & 0x7fffffffu; };
		return magnitude(lower) < magnitude(middle) ? -1 : static_cast<int>(magnitude(upper) > magnitude(middle));
	};
	return fp8_assign<Flags.rounding>(dest, value, state.phase == decltype(state.phase)::special, compare);
}

} // namespace details

namespace details
{

template <typename M>
struct fp8_scan_traits;

template <manipulators::scalar_flags Flags, fp8_format F>
struct fp8_scan_traits<manipulators::scalar_manip_t<Flags, basic_float8<F> &>>
{
	static constexpr auto flags{Flags};
	static constexpr bool precision{};
	using bridge = manipulators::scalar_manip_t<Flags, float &>;
};

template <manipulators::scalar_flags Flags, fp8_format F>
	requires(Flags.floating != manipulators::floating_format::hexfloat)
struct fp8_scan_traits<manipulators::scalar_manip_precision_t<Flags, basic_float8<F> &>>
{
	static constexpr auto flags{Flags};
	static constexpr bool precision{true};
	using bridge = manipulators::scalar_manip_precision_t<Flags, float &>;
};

template <typename M>
concept fp8_scanner = requires { typename fp8_scan_traits<M>::bridge; };

/// @brief Rebinds the lexical destination while retaining the original decimal precision request.
template <fp8_scanner M>
inline constexpr auto fp8_scan_bridge(M dest, float &value) noexcept
{
	using traits = fp8_scan_traits<M>;
	if constexpr (traits::precision)
	{
		return typename traits::bridge{value, dest.precision};
	}
	else
	{
		return typename traits::bridge{value};
	}
}

/// @brief Applies the declared FP8 rounding rule to the completed token.
template <fp8_scanner M, typename State>
inline constexpr parse_code fp8_commit(State const &state, M dest, float const &value, parse_code code) noexcept
{
	using traits = fp8_scan_traits<M>;
	if constexpr (traits::precision)
	{
		return fp8_finish<traits::flags, true>(state, value, code, dest.reference, dest.precision);
	}
	else
	{
		return fp8_finish<traits::flags>(state, value, code, dest.reference);
	}
}
} // namespace details

/// @brief Uses the binary32 numeric lexer, including its storage for fragmented special tokens.
template <::std::integral C, details::fp8_scanner M>
inline constexpr auto scan_context_type(io_reserve_type_t<C, M>) noexcept
{
	return scan_context_type(io_reserve_type<C, typename details::fp8_scan_traits<M>::bridge>);
}

/**
 * Theorem FP8-Nested-Round (Zero-Context Contiguous & Resident-Chunk Narrowing for OFP8 Input):
 * Every finite OFP8 (`e4m3fn`, `e5m2`) grid point and exact midpoint has <= 5 significant bits and
 * exponent in [-10, +15], hence is exact in IEEE binary32 (`p = 24`) with >= 19 trailing zero bits.
 * Parsing `[begin, end)` via the binary32 contiguous/chunk SIMD/SWAR scanner avoids constructing
 * `scan_decfloat_context`; only when `abs(expanded)` equals an exact OFP8 midpoint (`< 0.5%` of inputs)
 * is the already-delimited slice `[begin, result.iter)` re-evaluated under directed `toward_zero` /
 * `away_from_zero` on binary32 to determine the exact side of the midpoint.
 */
template <::std::integral C, details::fp8_scanner M>
inline constexpr parse_result<C const *> scan_contiguous_define(
	io_reserve_type_t<C, M>, C const *begin, C const *end, M dest) noexcept
{
	using traits = details::fp8_scan_traits<M>;
	float expanded{};
	auto bridge{details::fp8_scan_bridge(dest, expanded)};
	auto result{scan_contiguous_define(io_reserve_type<C, decltype(bridge)>, begin, end, bridge)};
	if (result.code != parse_code::ok)
	{
		return result;
	}
	bool const special{(::std::bit_cast<::std::uint_least32_t>(expanded) & 0x7f800000u) == 0x7f800000u};
	auto compare = [&](float middle) noexcept -> int {
		constexpr auto down{details::set_floating_rounding_flag(
			traits::flags, manipulators::floating_rounding::toward_zero)};
		constexpr auto up{details::set_floating_rounding_flag(
			traits::flags, manipulators::floating_rounding::away_from_zero)};
		float lower{}, upper{};
		if constexpr (traits::precision)
		{
			manipulators::scalar_manip_precision_t<down, float &> b_down{lower, dest.precision};
			manipulators::scalar_manip_precision_t<up, float &> b_up{upper, dest.precision};
			static_cast<void>(scan_contiguous_define(io_reserve_type<C, decltype(b_down)>, begin, result.iter, b_down));
			static_cast<void>(scan_contiguous_define(io_reserve_type<C, decltype(b_up)>, begin, result.iter, b_up));
		}
		else
		{
			manipulators::scalar_manip_t<down, float &> b_down{lower};
			manipulators::scalar_manip_t<up, float &> b_up{upper};
			static_cast<void>(scan_contiguous_define(io_reserve_type<C, decltype(b_down)>, begin, result.iter, b_down));
			static_cast<void>(scan_contiguous_define(io_reserve_type<C, decltype(b_up)>, begin, result.iter, b_up));
		}
		auto magnitude = [](float f) { return ::std::bit_cast<::std::uint_least32_t>(f) & 0x7fffffffu; };
		return magnitude(lower) < magnitude(middle) ? -1 : static_cast<int>(magnitude(upper) > magnitude(middle));
	};
	result.code = details::fp8_assign<traits::flags.rounding>(dest.reference, expanded, special, compare);
	return result;
}

template <::std::integral C, details::fp8_scanner M>
	requires(!details::fp8_scan_traits<M>::precision && sizeof(C) == 1u && details::is_ascii<C>)
inline constexpr ::std::size_t scan_context_current_chunk_minimum_size(io_reserve_type_t<C, M>) noexcept
{
	return 1u;
}

template <::std::integral C, details::fp8_scanner M>
	requires(!details::fp8_scan_traits<M>::precision && sizeof(C) == 1u && details::is_ascii<C>)
inline constexpr parse_result<C const *> scan_context_current_chunk_define(
	io_reserve_type_t<C, M>, C const *begin, C const *end, M dest) noexcept
{
	using traits = details::fp8_scan_traits<M>;
	float expanded{};
	auto bridge{details::fp8_scan_bridge(dest, expanded)};
	auto result{scan_context_current_chunk_define(io_reserve_type<C, decltype(bridge)>, begin, end, bridge)};
	if (result.code != parse_code::ok)
	{
		return {begin, parse_code::partial};
	}
	bool const special{(::std::bit_cast<::std::uint_least32_t>(expanded) & 0x7f800000u) == 0x7f800000u};
	auto compare = [&](float middle) noexcept -> int {
		constexpr auto down{details::set_floating_rounding_flag(
			traits::flags, manipulators::floating_rounding::toward_zero)};
		constexpr auto up{details::set_floating_rounding_flag(
			traits::flags, manipulators::floating_rounding::away_from_zero)};
		float lower{}, upper{};
		manipulators::scalar_manip_t<down, float &> b_down{lower};
		manipulators::scalar_manip_t<up, float &> b_up{upper};
		static_cast<void>(scan_contiguous_define(io_reserve_type<C, decltype(b_down)>, begin, result.iter, b_down));
		static_cast<void>(scan_contiguous_define(io_reserve_type<C, decltype(b_up)>, begin, result.iter, b_up));
		auto magnitude = [](float f) { return ::std::bit_cast<::std::uint_least32_t>(f) & 0x7fffffffu; };
		return magnitude(lower) < magnitude(middle) ? -1 : static_cast<int>(magnitude(upper) > magnitude(middle));
	};
	if (details::fp8_assign<traits::flags.rounding>(dest.reference, expanded, special, compare) != parse_code::ok)
	{
		return {begin, parse_code::partial};
	}
	return result;
}

template <::std::integral C, details::fp8_scanner M>
	requires(!details::fp8_scan_traits<M>::precision && sizeof(C) == 1u && details::is_ascii<C>)
inline constexpr ::std::true_type scan_context_current_chunk_result_in_range(io_reserve_type_t<C, M>) noexcept
{
	return {};
}

/// @brief Advances the shared lexical state and publishes the destination when the field completes.
template <::std::integral C, details::fp8_scanner M>
inline constexpr parse_result<C const *> scan_context_define(io_reserve_type_t<C, M>,
															 typename decltype(scan_context_type(io_reserve_type<C, M>))::type &state, C const *begin, C const *end, M dest) noexcept
{
	float value{};
	auto bridge{details::fp8_scan_bridge(dest, value)};
	auto result{scan_context_define(io_reserve_type<C, decltype(bridge)>, state, begin, end, bridge)};
	result.code = details::fp8_commit(state, dest, value, result.code);
	return result;
}

/// @brief Finalizes a token whose last code unit coincides with end of input.
template <::std::integral C, details::fp8_scanner M>
inline constexpr parse_code scan_context_eof_define(io_reserve_type_t<C, M>,
													typename decltype(scan_context_type(io_reserve_type<C, M>))::type &state, M dest) noexcept
{
	float value{};
	auto bridge{details::fp8_scan_bridge(dest, value)};
	auto code{scan_context_eof_define(io_reserve_type<C, decltype(bridge)>, state, bridge)};
	return details::fp8_commit(state, dest, value, code);
}

/// @brief Forwards the underlying lexer's rewind convention for tentative special-token suffixes.
template <::std::integral C, details::fp8_scanner M>
	requires requires(typename decltype(scan_context_type(io_reserve_type<C, M>))::type &state,
					  typename details::fp8_scan_traits<M>::bridge bridge) {
		scan_context_eof_rewind_size(io_reserve_type<C, decltype(bridge)>, state, bridge);
	}
inline constexpr ::std::size_t scan_context_eof_rewind_size(io_reserve_type_t<C, M>,
															typename decltype(scan_context_type(io_reserve_type<C, M>))::type &state, M dest) noexcept
{
	float value{};
	auto bridge{details::fp8_scan_bridge(dest, value)};
	return scan_context_eof_rewind_size(io_reserve_type<C, decltype(bridge)>, state, bridge);
}

template <fp8_format F>
[[nodiscard]] inline constexpr basic_float8<F>
canonicalize_floating(basic_float8<F> value) noexcept
{
	unsigned const abs_code{static_cast<unsigned>(value.bits) & 0x7fu};
	if constexpr (F == fp8_format::e4m3fn)
	{
		if (abs_code == 0x7fu)
		{
			return basic_float8<F>::from_bits(0x7fu);
		}
	}
	else
	{
		if (abs_code > 0x7cu)
		{
			return basic_float8<F>::from_bits(0x7eu);
		}
	}
	return value;
}

namespace details
{

template <::fast_io::details::character char_type, typename M>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars_fp8_emit(char_type *first, char_type *last, M const &value) noexcept
{
	using clean_M = ::std::remove_cvref_t<M>;
	constexpr auto tag{::fast_io::io_reserve_type<char_type, clean_M>};
	auto const capacity{static_cast<::std::size_t>(last - first)};
	auto const reserve_size{[&]() constexpr noexcept {
		if constexpr (requires { print_reserve_size(tag); })
		{
			return print_reserve_size(tag);
		}
		else
		{
			return print_reserve_size(tag, value);
		}
	}()};
	if (reserve_size <= capacity) [[likely]]
	{
		return {print_reserve_define(tag, first, value), {}};
	}
	if (reserve_size <= 128u)
	{
		char_type scratch[128u];
		auto *const end{print_reserve_define(tag, scratch, value)};
		auto const len{static_cast<::std::size_t>(end - scratch)};
		if (capacity < len)
		{
			return {last, ::fast_io::charconv_errc::value_too_large};
		}
		::fast_io::details::non_overlapped_copy_n(scratch, len, first);
		return {first + len, {}};
	}
	return {last, ::fast_io::charconv_errc::value_too_large};
}

template <::fast_io::chars_format format,
		  ::fast_io::manipulators::floating_rounding rounding,
		  fp8_format F,
		  ::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars_fp8_precision_fixed(
	char_type *first, char_type *last, basic_float8<F> value, ::std::size_t precision) noexcept;

template <::fast_io::chars_format format,
		  ::fast_io::manipulators::floating_rounding rounding,
		  bool shortest_general = false,
		  fp8_format F,
		  ::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars_fp8_fixed(char_type *first, char_type *last, basic_float8<F> value) noexcept
{
	if constexpr (shortest_general || format == ::fast_io::chars_format::fixed)
	{
		unsigned const code{static_cast<unsigned>(value.bits) & 127u};
		if (code != 0u && code <= fp8_last_finite<F> && fp8_exact_decimal<F>(code).exponent >= 0)
		{
			return to_chars_fp8_precision_fixed<::fast_io::chars_format::fixed, rounding>(
				first, last, value, 0u);
		}
	}
	constexpr auto flags{
		::fast_io::details::to_chars_floating_flags<format, shortest_general, rounding>()};
	::fast_io::manipulators::scalar_manip_t<flags, basic_float8<F>> source{value};
	return to_chars_fp8_emit(first, last, source);
}

template <::fast_io::chars_format format,
		  ::fast_io::manipulators::floating_rounding rounding,
		  fp8_format F,
		  ::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars_fp8_precision_fixed(
	char_type *first, char_type *last, basic_float8<F> value, ::std::size_t precision) noexcept
{
	constexpr auto flags{
		::fast_io::details::to_chars_floating_precision_flags<format, rounding>()};
	using manip_type = ::fast_io::manipulators::scalar_manip_precision_t<flags, basic_float8<F>>;
	manip_type source{value, precision};
	if (static_cast<::std::size_t>(last - first) >= print_reserve_size(::fast_io::io_reserve_type<char_type, manip_type>, source)) [[likely]]
	{
		return {print_reserve_define(::fast_io::io_reserve_type<char_type, manip_type>, first, source), {}};
	}
	if constexpr (format == ::fast_io::chars_format::hex)
	{
		return ::fast_io::details::to_chars_floating_precision_fixed<format, rounding>(
			first, last, fp8_expand(value), precision);
	}
	else
	{
		unsigned const code{static_cast<unsigned>(value.bits) & 127u};
		if (code > fp8_last_finite<F>)
		{
			return to_chars_fp8_emit(first, last, ::fast_io::manipulators::scalar_manip_t<flags, basic_float8<F>>{value});
		}
		auto decimal{fp8_exact_decimal<F>(code)};
		bool const negative{(value.bits & 128u) != 0u};
		auto const significant{exact_precision_round_for_presentation<
			flags.floating, flags.precision, flags.rounding>(decimal, precision, negative)};
		auto const exact_len{[&]() constexpr noexcept -> ::std::size_t {
			char_type probe[64u];
			if (precision <= 32u)
			{
				auto *p{print_rsv_fp_sign_impl<flags.showpos>(probe, negative)};
				p = print_rsvflt_rounded_precision_define_impl<
					float, flags.comma, flags.uppercase_e, flags.floating, flags.precision, flags.json_float>(
					p, decimal, precision, significant);
				return static_cast<::std::size_t>(p - probe);
			}
			return print_reserve_size(::fast_io::io_reserve_type<char_type, manip_type>, source);
		}()};
		if (static_cast<::std::size_t>(last - first) < exact_len)
		{
			return {last, ::fast_io::charconv_errc::value_too_large};
		}
		auto *out{print_rsv_fp_sign_impl<flags.showpos>(first, negative)};
		out = print_rsvflt_rounded_precision_define_impl<
			float, flags.comma, flags.uppercase_e, flags.floating, flags.precision, flags.json_float>(
			out, decimal, precision, significant);
		return {out, {}};
	}
}

template <::fast_io::chars_format format,
		  ::fast_io::manipulators::floating_rounding rounding,
		  fp8_format F,
		  ::fast_io::details::character char_type>
[[nodiscard]] inline constexpr ::fast_io::basic_from_chars_result<char_type>
from_chars_fp8_fixed(char_type const *first, char_type const *last, basic_float8<F> &value) noexcept
{
	constexpr auto flags{
		::fast_io::details::from_chars_floating_flags<format, rounding>()};
	basic_float8<F> temporary{};
	::fast_io::parse_result<char_type const *> parsed{};
	if constexpr (format == ::fast_io::chars_format::hex)
	{
		float expanded{};
		parsed = ::fast_io::details::from_chars_hexadecimal_optional_exponent<flags>(first, last, expanded);
		if (parsed.code == ::fast_io::parse_code::ok)
		{
			bool const special{(::std::bit_cast<::std::uint_least32_t>(expanded) & 0x7f800000u) == 0x7f800000u};
			auto compare = [&](float middle) noexcept -> int {
				constexpr auto down{set_floating_rounding_flag(flags, ::fast_io::manipulators::floating_rounding::toward_zero)};
				constexpr auto up{set_floating_rounding_flag(flags, ::fast_io::manipulators::floating_rounding::away_from_zero)};
				float lower{}, upper{};
				static_cast<void>(::fast_io::details::from_chars_hexadecimal_optional_exponent<down>(first, parsed.iter, lower));
				static_cast<void>(::fast_io::details::from_chars_hexadecimal_optional_exponent<up>(first, parsed.iter, upper));
				auto magnitude = [](float f) { return ::std::bit_cast<::std::uint_least32_t>(f) & 0x7fffffffu; };
				return magnitude(lower) < magnitude(middle) ? -1 : static_cast<int>(magnitude(upper) > magnitude(middle));
			};
			parsed.code = fp8_assign<rounding>(temporary, expanded, special, compare);
		}
	}
	else
	{
		::fast_io::manipulators::scalar_manip_t<flags, basic_float8<F> &> manip{temporary};
		parsed = scan_contiguous_define(::fast_io::io_reserve_type<char_type, decltype(manip)>, first, last, manip);
		if constexpr (format == ::fast_io::chars_format::general)
		{
			if ((parsed.code == ::fast_io::parse_code::partial || parsed.code == ::fast_io::parse_code::invalid) &&
				::fast_io::details::from_chars_decimal_has_incomplete_exponent_suffix(first, last))
			{
				constexpr auto fixed_flags{
					::fast_io::details::from_chars_floating_flags<::fast_io::chars_format::fixed, rounding>()};
				::fast_io::manipulators::scalar_manip_t<fixed_flags, basic_float8<F> &> fixed_manip{temporary};
				parsed = scan_contiguous_define(
					::fast_io::io_reserve_type<char_type, decltype(fixed_manip)>, first, last, fixed_manip);
			}
		}
	}
	auto const result{::fast_io::details::from_chars_floating_map_result(parsed, first)};
	if (result.ec == ::fast_io::charconv_errc{})
	{
		value = temporary;
	}
	return result;
}

} // namespace details

template <
	::fast_io::manipulators::floating_rounding rounding =
		::fast_io::manipulators::floating_rounding::nearest_to_even,
	fp8_format F,
	::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars(char_type *first, char_type *last, basic_float8<F> value) noexcept
{
	if constexpr (rounding == ::fast_io::manipulators::floating_rounding::current_environment)
	{
		switch (::fast_io::details::current_floating_rounding())
		{
		case ::fast_io::manipulators::floating_rounding::toward_plus_infinity:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_plus_infinity>(first, last, value);
		case ::fast_io::manipulators::floating_rounding::toward_minus_infinity:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_minus_infinity>(first, last, value);
		case ::fast_io::manipulators::floating_rounding::toward_zero:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_zero>(first, last, value);
		default:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::nearest_to_even>(first, last, value);
		}
	}
	else
	{
		return ::fast_io::details::to_chars_fp8_fixed<::fast_io::chars_format::general, rounding, true>(first, last, value);
	}
}

template <
	::fast_io::manipulators::floating_rounding rounding =
		::fast_io::manipulators::floating_rounding::nearest_to_even,
	fp8_format F,
	::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars(char_type *first, char_type *last, basic_float8<F> value, ::fast_io::chars_format format) noexcept
{
	if constexpr (rounding == ::fast_io::manipulators::floating_rounding::current_environment)
	{
		switch (::fast_io::details::current_floating_rounding())
		{
		case ::fast_io::manipulators::floating_rounding::toward_plus_infinity:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_plus_infinity>(first, last, value, format);
		case ::fast_io::manipulators::floating_rounding::toward_minus_infinity:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_minus_infinity>(first, last, value, format);
		case ::fast_io::manipulators::floating_rounding::toward_zero:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_zero>(first, last, value, format);
		default:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::nearest_to_even>(first, last, value, format);
		}
	}
	else
	{
		switch (format)
		{
		case ::fast_io::chars_format::general:
			return ::fast_io::details::to_chars_fp8_fixed<::fast_io::chars_format::general, rounding>(first, last, value);
		case ::fast_io::chars_format::scientific:
			return ::fast_io::details::to_chars_fp8_fixed<::fast_io::chars_format::scientific, rounding>(first, last, value);
		case ::fast_io::chars_format::fixed:
			return ::fast_io::details::to_chars_fp8_fixed<::fast_io::chars_format::fixed, rounding>(first, last, value);
		case ::fast_io::chars_format::hex:
			return ::fast_io::details::to_chars_fp8_fixed<::fast_io::chars_format::hex, rounding>(first, last, value);
		default:
			return {first, ::fast_io::charconv_errc::invalid_argument};
		}
	}
}

template <
	::fast_io::manipulators::floating_rounding rounding =
		::fast_io::manipulators::floating_rounding::nearest_to_even,
	fp8_format F,
	::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars(char_type *first, char_type *last, basic_float8<F> value, ::fast_io::chars_format format, int precision) noexcept
{
	if constexpr (rounding == ::fast_io::manipulators::floating_rounding::current_environment)
	{
		switch (::fast_io::details::current_floating_rounding())
		{
		case ::fast_io::manipulators::floating_rounding::toward_plus_infinity:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_plus_infinity>(first, last, value, format, precision);
		case ::fast_io::manipulators::floating_rounding::toward_minus_infinity:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_minus_infinity>(first, last, value, format, precision);
		case ::fast_io::manipulators::floating_rounding::toward_zero:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::toward_zero>(first, last, value, format, precision);
		default:
			return ::fast_io::to_chars<::fast_io::manipulators::floating_rounding::nearest_to_even>(first, last, value, format, precision);
		}
	}
	else
	{
		if (precision < 0)
		{
			if (format == ::fast_io::chars_format::hex)
			{
				return ::fast_io::to_chars<rounding>(first, last, value, format);
			}
			precision = 6;
		}
		auto const uprec{static_cast<::std::size_t>(precision)};
		switch (format)
		{
		case ::fast_io::chars_format::general:
			return ::fast_io::details::to_chars_fp8_precision_fixed<::fast_io::chars_format::general, rounding>(first, last, value, uprec);
		case ::fast_io::chars_format::scientific:
			return ::fast_io::details::to_chars_fp8_precision_fixed<::fast_io::chars_format::scientific, rounding>(first, last, value, uprec);
		case ::fast_io::chars_format::fixed:
			return ::fast_io::details::to_chars_fp8_precision_fixed<::fast_io::chars_format::fixed, rounding>(first, last, value, uprec);
		case ::fast_io::chars_format::hex:
			return ::fast_io::details::to_chars_fp8_precision_fixed<::fast_io::chars_format::hex, rounding>(first, last, value, uprec);
		default:
			return {first, ::fast_io::charconv_errc::invalid_argument};
		}
	}
}

template <
	::fast_io::manipulators::floating_rounding rounding =
		::fast_io::manipulators::floating_rounding::nearest_to_even,
	fp8_format F,
	::fast_io::details::character char_type>
[[nodiscard]] inline constexpr ::fast_io::basic_from_chars_result<char_type>
from_chars(char_type const *first, char_type const *last, basic_float8<F> &value,
		   ::fast_io::chars_format format = ::fast_io::chars_format::general) noexcept
{
	switch (format)
	{
	case ::fast_io::chars_format::general:
		return ::fast_io::details::from_chars_fp8_fixed<::fast_io::chars_format::general, rounding>(first, last, value);
	case ::fast_io::chars_format::scientific:
		return ::fast_io::details::from_chars_fp8_fixed<::fast_io::chars_format::scientific, rounding>(first, last, value);
	case ::fast_io::chars_format::fixed:
		return ::fast_io::details::from_chars_fp8_fixed<::fast_io::chars_format::fixed, rounding>(first, last, value);
	case ::fast_io::chars_format::hex:
		return ::fast_io::details::from_chars_fp8_fixed<::fast_io::chars_format::hex, rounding>(first, last, value);
	default:
		return {first, ::fast_io::charconv_errc::invalid_argument};
	}
}

} // namespace fast_io
