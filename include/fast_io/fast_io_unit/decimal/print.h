#pragma once

#include "round.h"

namespace fast_io::details
{

struct decimal_notation
{
	::std::size_t fractional{};
	bool scientific{};
	bool cohort{};
};

inline constexpr ::std::size_t decimal_field_size(::std::size_t integer, ::std::size_t fractional) noexcept
{
	return fractional ? ::fast_io::details::intrinsics::add_or_overflow_die(integer + 1u, fractional) : integer;
}

inline constexpr unsigned decimal_exponent_digits(int exponent, bool cohort) noexcept
{
	auto magnitude{static_cast<unsigned>(exponent < 0 ? -exponent : exponent)};
	auto digits{::fast_io::details::iec559_decimal_digits(magnitude)};
	return !cohort && digits < 2u ? 2u : digits;
}

template <typename Decimal>
inline constexpr ::std::size_t decimal_spelling_size(Decimal const &value, decimal_notation notation) noexcept
{
	auto const exponent{value.exponent + static_cast<int>(value.size) - 1};
	if (notation.scientific)
	{
		auto size{decimal_field_size(1u, notation.fractional)};
		return ::fast_io::details::intrinsics::add_or_overflow_die(size, static_cast<::std::size_t>(2u + decimal_exponent_digits(exponent, notation.cohort)));
	}
	return decimal_field_size(exponent < 0 ? 1u : static_cast<::std::size_t>(exponent) + 1u, notation.fractional);
}

enum class decimal_print_mode : unsigned char
{
	shortest,
	precision,
	range
};

template <::fast_io::manipulators::scalar_flags flags, decimal_print_mode mode, typename Decimal>
inline constexpr decimal_notation decimal_notation_for(Decimal &value, ::std::size_t precision,
													   ::std::size_t maximum) noexcept
{
	using format = ::fast_io::manipulators::floating_format;
	using policy = ::fast_io::manipulators::floating_precision;
	if constexpr (flags.floating == format::hexfloat)
	{
		// ISO C23 decimal a/A is a cohort-preserving decimal conversion.
		// Explicit precision limits significant digits. The output exponent
		// is unbounded by the interchange format after a carry (WG14 CFP.11).
		if constexpr (mode == decimal_print_mode::precision)
		{
			if (precision && precision < value.size)
			{
				decimal_round(value, static_cast<int>(precision), false, flags.rounding);
			}
		}
		auto fixed{value.exponent <= 0 && -(static_cast<int>(value.size) + 5) <= value.exponent};
		return {fixed ? static_cast<::std::size_t>(-value.exponent) : value.size - 1u, !fixed, true};
	}

	if constexpr (mode == decimal_print_mode::precision &&
				  flags.precision == policy::fractional_preserve_trailing_zero)
	{
		// These fields lie on the requested grid already. The writer can
		// append its padding directly, including coefficient trailing zeroes.
		if constexpr (flags.floating == format::scientific)
		{
			if (value.size - 1u <= precision)
			{
				if (!value.digits[0])
				{
					value.exponent = 0;
				}
				return {precision, true, false};
			}
		}
		else if constexpr (flags.floating == format::fixed)
		{
			if (0 <= value.exponent || static_cast<::std::size_t>(-value.exponent) <= precision)
			{
				if (!value.digits[0])
				{
					value.exponent = 0;
				}
				return {precision ? precision : static_cast<::std::size_t>(flags.json_float), false, false};
			}
		}
	}
	exact_precision_trim(value);
	bool fractional{mode == decimal_print_mode::precision && floating_precision_is_fractional<flags.precision>};
	bool preserve{mode == decimal_print_mode::precision && floating_precision_preserves_trailing_zero<flags.precision>};
	bool with_precision{mode == decimal_print_mode::precision};
	if constexpr (mode == decimal_print_mode::range)
	{
		auto plan{make_floating_precision_range_plan(value.size, precision, maximum)};
		with_precision = !plan.shortest;
		preserve = plan.preserve;
		precision = plan.precision;
	}
	auto significant{precision ? precision : 1u};
	if (with_precision)
	{
		auto const adjusted{value.exponent + static_cast<int>(value.size) - 1};
		// A precision larger than every coefficient plus every possible
		// exponent requires only padding. Keep signed arithmetic bounded.
		auto count{precision < 32000u ? static_cast<int>(precision) : 32000};
		int keep{fractional ? (flags.floating == format::scientific ? count + 1 : adjusted + 1 + count)
							: (count ? count : 1)};
		decimal_round(value, keep, false, flags.rounding);
		exact_precision_trim(value);
	}

	auto const adjusted{value.exponent + static_cast<int>(value.size) - 1};
	auto sci_fraction{value.size - 1u};
	auto fixed_fraction{value.exponent < 0 ? static_cast<::std::size_t>(-value.exponent) : 0u};
	if (preserve)
	{
		if (fractional)
		{
			if constexpr (flags.floating == format::scientific)
			{
				sci_fraction = precision;
			}
			else
			{
				fixed_fraction = precision;
				// General fractional precision uses the fixed decimal grid even
				// when its rounded result is eventually printed in e notation.
				if (adjusted < 0)
				{
					auto shift{static_cast<::std::size_t>(-adjusted)};
					sci_fraction = shift < precision ? precision - shift : 0u;
				}
				else
				{
					sci_fraction = exact_precision_saturating_add(precision, static_cast<::std::size_t>(adjusted));
				}
			}
		}
		else
		{
			sci_fraction = significant - 1u;
			if (adjusted < 0)
			{
				fixed_fraction = exact_precision_saturating_add(sci_fraction, static_cast<::std::size_t>(-adjusted));
			}
			else
			{
				fixed_fraction = static_cast<::std::size_t>(adjusted) < sci_fraction ? sci_fraction - static_cast<::std::size_t>(adjusted) : 0u;
			}
		}
	}
	if constexpr (flags.json_float)
	{
		if (!fixed_fraction)
		{
			fixed_fraction = 1u;
		}
	}
	decimal_notation fixed{fixed_fraction, false, false};
	decimal_notation scientific{sci_fraction, true, false};
	if constexpr (flags.floating == format::fixed)
	{
		return fixed;
	}
	else if constexpr (flags.floating == format::scientific)
	{
		return scientific;
	}
	else if constexpr (flags.floating == format::general)
	{
		bool fixed_form{-4 <= adjusted && adjusted < 6};
		if constexpr (flags.precision == policy::charconv_significant)
		{
			fixed_form = -4 <= adjusted && (adjusted < 0 || static_cast<::std::size_t>(adjusted) < significant);
		}
		return fixed_form ? fixed : scientific;
	}
	else
	{
		if (with_precision && fractional)
		{
			return fixed;
		}
		return decimal_spelling_size(value, fixed) <= decimal_spelling_size(value, scientific) ? fixed : scientific;
	}
}

template <::fast_io::manipulators::scalar_flags flags, ::std::integral Char, typename Decimal>
inline constexpr Char *decimal_write(Char *out, Decimal const &value, decimal_notation layout) noexcept
{
	if (value.category == decimal_class::infinity)
	{
		return prsv_fp_inf_literal_impl<flags.uppercase>(print_rsv_fp_sign_impl<flags.showpos>(out, value.negative));
	}
	if (value.category != decimal_class::finite)
	{
		if constexpr (flags.nan_show_sign)
		{
			out = print_rsv_fp_sign_impl<flags.showpos>(out, value.negative);
		}
		out = prsv_fp_nan_literal_impl<flags.uppercase>(out);
		if constexpr (flags.nan_show_type)
		{
			if (value.category == decimal_class::signaling_nan)
			{
				out = prsv_fp_nan_snan_literal_impl<flags.uppercase>(out);
			}
		}
		return out;
	}
	out = print_rsv_fp_sign_impl<flags.showpos>(out, value.negative);
	if (!layout.scientific)
	{
		return exact_precision_fixed<flags.comma, false>(out, value, value.size, layout.fractional != 0u, layout.fractional);
	}
	*out++ = ::fast_io::char_literal_add<Char>(value.digits[0]);
	if (layout.fractional)
	{
		*out++ = ::fast_io::char_literal_v < flags.comma ? u8',' : u8'.', Char > ;
		out = exact_precision_copy(out, value, 1u, value.size);
		out = fill_zeros_impl(out, layout.fractional - (value.size - 1u));
	}
	auto const exponent{value.exponent + static_cast<int>(value.size) - 1};
	*out++ = ::fast_io::char_literal_v < flags.uppercase_e ? u8'E' : u8'e', Char > ;
	*out++ = exponent < 0 ? ::fast_io::char_literal_v<u8'-', Char> : ::fast_io::char_literal_v<u8'+', Char>;
	auto magnitude{static_cast<unsigned>(exponent < 0 ? -exponent : exponent)};
	if (layout.cohort)
	{
		return prt_rsv_exponent_impl<4u, false>(out, magnitude);
	}
	return prt_rsv_exponent_impl<4u, true>(out, magnitude);
}

template <typename M>
struct decimal_print_traits;

template <::fast_io::manipulators::scalar_flags options, decimal_interchange_value T>
struct decimal_print_traits<::fast_io::manipulators::scalar_manip_t<options, T>>
{
	inline static constexpr auto flags{options};
	inline static constexpr auto mode{decimal_print_mode::shortest};
};
template <::fast_io::manipulators::scalar_flags options, decimal_interchange_value T>
struct decimal_print_traits<::fast_io::manipulators::exact_decimal_manip_t<options, T>>
	: decimal_print_traits<::fast_io::manipulators::scalar_manip_t<options, T>>
{};
template <::fast_io::manipulators::scalar_flags options, decimal_interchange_value T>
struct decimal_print_traits<::fast_io::manipulators::scalar_manip_precision_t<options, T>>
{
	inline static constexpr auto flags{options};
	inline static constexpr auto mode{decimal_print_mode::precision};
};
template <::fast_io::manipulators::scalar_flags options, decimal_interchange_value T>
struct decimal_print_traits<::fast_io::manipulators::floating_scalar_precision_range_manip_t<options, T>>
{
	inline static constexpr auto flags{options};
	inline static constexpr auto mode{decimal_print_mode::range};
};

template <typename M>
concept decimal_printable = requires { decimal_print_traits<M>::mode; } && !::std::is_reference_v<decltype(::std::declval<M>().reference)>;

/** @brief Identifies layouts with a cheap, quantum-derived formatting bound. */
template <decimal_printable M>
inline constexpr bool decimal_fractional_bound_supported{
	decimal_print_traits<M>::mode == decimal_print_mode::precision &&
	decimal_print_traits<M>::flags.precision ==
		::fast_io::manipulators::floating_precision::fractional_preserve_trailing_zero &&
	(decimal_print_traits<M>::flags.floating == ::fast_io::manipulators::floating_format::fixed ||
	 decimal_print_traits<M>::flags.floating == ::fast_io::manipulators::floating_format::scientific)};

/**
 * Theorem Dec-Direct (Static Reserve Bound & Direct Integer-Carrier Emission for Decimal Floats):
 * 1. In `shortest` mode (`scalar_manip_t` and `exact_decimal_manip_t`) with `floating != fixed`,
 *    every finite or non-finite IEEE 754 decimal32/64/128 spelling is bounded by:
 *      - `scientific` / `decimal`: sign(1) + P digits + radix(1) + 'e+'(2) + 4-digit exp = P + 8;
 *      - `general`: fixed only when -4 <= X < 6, so at most sign(1) + "0.000"(5) + P + ".0"(2) = P + 8;
 *      - `hexfloat` (%Da): fixed only when -(P + 5) <= q <= 0, so at most sign(1) + "0."(2) + P + 5 = P + 8;
 *      - non-finite `sNaN` with sign and type suffix: 1 + 3 + 6 = 10 <= P + 10.
 *    Hence `P + 10` is a tight compile-time `reserve_printable` upper bound, eliminating the
 *    redundant first `decimal_plan` pass in `print`/`println`/`concat`.
 * 2. For finite `shortest` (`floating != hexfloat`), decoding the BID binary integer or DPD
 *    declets directly into `uint32_t` / `uint64_t` / `__uint128_t`, stripping trailing zeros in
 *    O(1) via `rtz_iec559` / 128-bit reciprocal division, and emitting directly via `jeaiii_main_len`
 *    writes zero bytes past the logical end (preserving `precise_reserve_printable` exact bounds)
 *    while bypassing intermediate digit-array materialization.
 */
template <decimal_printable M>
inline constexpr bool decimal_static_bound_supported{
	decimal_print_traits<M>::mode == decimal_print_mode::shortest &&
	decimal_print_traits<M>::flags.floating != ::fast_io::manipulators::floating_format::fixed};

#if defined(__SIZEOF_INT128__)
struct decimal_divmod128_result
{
	__uint128_t quot{};
	::std::uint_least32_t rem{};
};

[[nodiscard]] inline constexpr decimal_divmod128_result decimal_divmod1e8_u128(__uint128_t v) noexcept
{
	constexpr ::std::uint_least64_t inv5_8_hi{0xabcc77118461cefdULL};
	constexpr ::std::uint_least64_t inv5_8_lo{0x05a77b46380fb81cULL};
	__uint128_t const vs{v >> 8u};
	auto const vs_lo{static_cast<::std::uint_least64_t>(vs)};
	auto const vs_hi{static_cast<::std::uint_least64_t>(vs >> 64u)};
	__uint128_t const p00{static_cast<__uint128_t>(vs_lo) * inv5_8_lo};
	__uint128_t const p01{static_cast<__uint128_t>(vs_lo) * inv5_8_hi};
	__uint128_t const p10{static_cast<__uint128_t>(vs_hi) * inv5_8_lo};
	__uint128_t const p11{static_cast<__uint128_t>(vs_hi) * inv5_8_hi};
	__uint128_t const mid{(p00 >> 64u) + static_cast<::std::uint_least64_t>(p01) + static_cast<::std::uint_least64_t>(p10)};
	__uint128_t const hi{p11 + (p01 >> 64u) + (p10 >> 64u) + (mid >> 64u)};
	__uint128_t const q{hi >> 18u};
	auto const r{static_cast<::std::uint_least32_t>(
		static_cast<::std::uint_least64_t>(v) - static_cast<::std::uint_least64_t>(q) * UINT64_C(100000000))};
	return {q, r};
}

[[nodiscard]] inline constexpr decimal_divmod128_result decimal_divmod10_u128(__uint128_t v) noexcept
{
	constexpr ::std::uint_least64_t inv5_hi{0xccccccccccccccccULL};
	constexpr ::std::uint_least64_t inv5_lo{0xcccccccccccccccdULL};
	__uint128_t const vs{v >> 1u};
	auto const vs_lo{static_cast<::std::uint_least64_t>(vs)};
	auto const vs_hi{static_cast<::std::uint_least64_t>(vs >> 64u)};
	__uint128_t const p00{static_cast<__uint128_t>(vs_lo) * inv5_lo};
	__uint128_t const p01{static_cast<__uint128_t>(vs_lo) * inv5_hi};
	__uint128_t const p10{static_cast<__uint128_t>(vs_hi) * inv5_lo};
	__uint128_t const p11{static_cast<__uint128_t>(vs_hi) * inv5_hi};
	__uint128_t const mid{(p00 >> 64u) + static_cast<::std::uint_least64_t>(p01) + static_cast<::std::uint_least64_t>(p10)};
	__uint128_t const hi{p11 + (p01 >> 64u) + (p10 >> 64u) + (mid >> 64u)};
	__uint128_t const q{hi >> 2u};
	auto const r{static_cast<::std::uint_least32_t>(
		static_cast<::std::uint_least64_t>(v) - static_cast<::std::uint_least64_t>(q) * UINT64_C(10))};
	return {q, r};
}
#endif

template <::fast_io::manipulators::scalar_flags flags, ::std::integral Char, ::fast_io::details::my_unsigned_integral U>
[[nodiscard]]
inline constexpr Char *
decimal_write_shortest_carrier(Char *out, bool negative, U m10, int e10) noexcept
{
	out = print_rsv_fp_sign_impl<flags.showpos>(out, negative);
	if (m10 == 0u)
	{
		if constexpr (flags.floating == ::fast_io::manipulators::floating_format::scientific)
		{
			*out++ = ::fast_io::char_literal_v<u8'0', Char>;
			*out++ = ::fast_io::char_literal_v<(flags.uppercase_e ? u8'E' : u8'e'), Char>;
			*out++ = ::fast_io::char_literal_v<u8'+', Char>;
			*out++ = ::fast_io::char_literal_v<u8'0', Char>;
			*out++ = ::fast_io::char_literal_v<u8'0', Char>;
			return out;
		}
		*out++ = ::fast_io::char_literal_v<u8'0', Char>;
		if constexpr (flags.json_float)
		{
			return print_rsv_fp_append_json_float_zero<flags.comma>(out);
		}
		return out;
	}

	auto const len{static_cast<int>(::fast_io::details::chars_len<10u, false>(m10))};
	auto const adjusted{e10 + len - 1};

	auto emit_scientific = [&]() constexpr noexcept -> Char * {
		if (len == 1)
		{
			*out++ = ::fast_io::char_literal_add<Char>(static_cast<::std::uint_least32_t>(m10));
		}
		else
		{
			auto *const p1{out + 1};
			::fast_io::details::jeaiii::jeaiii_main_len<false>(
				p1, m10, static_cast<::std::uint_least32_t>(len));
			*out = *p1;
			*p1 = ::fast_io::char_literal_v<(flags.comma ? u8',' : u8'.'), Char>;
			out = p1 + len;
		}
		*out++ = ::fast_io::char_literal_v<(flags.uppercase_e ? u8'E' : u8'e'), Char>;
		*out++ = adjusted < 0 ? ::fast_io::char_literal_v<u8'-', Char> : ::fast_io::char_literal_v<u8'+', Char>;
		auto const mag{static_cast<unsigned>(adjusted < 0 ? -adjusted : adjusted)};
		return prt_rsv_exponent_impl<4u, true>(out, mag);
	};

	auto emit_fixed = [&]() constexpr noexcept -> Char * {
		if (len <= adjusted)
		{
			::fast_io::details::jeaiii::jeaiii_main_len<false>(
				out, m10, static_cast<::std::uint_least32_t>(len));
			out += len;
			out = fill_zeros_impl(out, static_cast<::std::size_t>(adjusted + 1 - len));
			if constexpr (flags.json_float)
			{
				return print_rsv_fp_append_json_float_zero<flags.comma>(out);
			}
			return out;
		}
		if (0 <= adjusted)
		{
			auto const epos{adjusted + 1};
			if (len == epos)
			{
				::fast_io::details::jeaiii::jeaiii_main_len<false>(
					out, m10, static_cast<::std::uint_least32_t>(len));
				out += len;
				if constexpr (flags.json_float)
				{
					return print_rsv_fp_append_json_float_zero<flags.comma>(out);
				}
				return out;
			}
			auto *const tmp{out};
			::fast_io::details::jeaiii::jeaiii_main_len<false>(
				out + 1, m10, static_cast<::std::uint_least32_t>(len));
			out += len + 1;
			::fast_io::details::my_copy_n(tmp + 1, static_cast<::std::uint_least32_t>(epos), tmp);
			tmp[epos] = ::fast_io::char_literal_v<(flags.comma ? u8',' : u8'.'), Char>;
			return out;
		}
		out = fill_zero_point_impl<flags.comma>(out);
		out = fill_zeros_impl(out, static_cast<::std::size_t>(-adjusted - 1));
		::fast_io::details::jeaiii::jeaiii_main_len<false>(
			out, m10, static_cast<::std::uint_least32_t>(len));
		return out + len;
	};

	if constexpr (flags.floating == ::fast_io::manipulators::floating_format::fixed)
	{
		return emit_fixed();
	}
	else if constexpr (flags.floating == ::fast_io::manipulators::floating_format::scientific)
	{
		return emit_scientific();
	}
	else if constexpr (flags.floating == ::fast_io::manipulators::floating_format::general)
	{
		return (-4 <= adjusted && adjusted < 6) ? emit_fixed() : emit_scientific();
	}
	else
	{
		auto const fixed_fraction{e10 < 0 ? static_cast<::std::size_t>(-e10)
										  : (flags.json_float ? ::std::size_t{1u} : ::std::size_t{0u})};
		auto const fixed_int{adjusted < 0 ? ::std::size_t{1u} : static_cast<::std::size_t>(adjusted) + 1u};
		auto const fixed_sz{fixed_fraction ? (fixed_int + 1u + fixed_fraction) : fixed_int};
		auto const sci_field{len > 1 ? static_cast<::std::size_t>(len + 1) : ::std::size_t{1u}};
		auto const sci_sz{sci_field + 2u + decimal_exponent_digits(adjusted, false)};
		return (fixed_sz <= sci_sz) ? emit_fixed() : emit_scientific();
	}
}

#if defined(FAST_IO_ENABLE_DA_BT_DECFLOAT) && defined(__SIZEOF_INT128__) && \
	(!defined(__BYTE_ORDER__) || (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)) && ('0' == 0x30)
/*
Theorem DA-BT-DecFloat64 (Register-Resident Radix-10000 128-Bit Shift Emitter):
For `m10 in [1, 10^16 - 1]` with `len in [1, 16]` decimal digits, four lookups in
the shared 39.06 KiB `shared_radix10000_ascii_storage` materialize all 16 padded
ASCII bytes in one `__uint128_t` register pair `raw16`. Right-shifting `raw16` by
`(16 - len) * 8` bits aligns `[d_0, d_1, ..., d_{len-1}]` to bit 0:
  - Scientific: `out[0] = char(digits)`, `out[1] = radix`, `memcpy(out + 2, &(digits >> 8), 16)`,
	eliminating both `jeaiii` cascades and the `*out = *p1` store-to-load stall.
  - Fixed (`0 <= adjusted < len - 1`, `epos = adjusted + 1`): two 16-byte stores
	`memcpy(out, &digits, 16)` and `memcpy(out + epos + 1, &(digits >> (epos * 8)), 16)`
	plus `out[epos] = radix` eliminate `my_copy_n` and radix-position branching.
*/
template <::fast_io::manipulators::scalar_flags flags>
[[nodiscard]] inline char *
decimal_write_shortest_u64_da_bt(char *out, bool negative, ::std::uint_least64_t m10, int e10) noexcept
{
	out = print_rsv_fp_sign_impl<flags.showpos>(out, negative);
	if (m10 == 0u) [[unlikely]]
	{
		if constexpr (flags.floating == ::fast_io::manipulators::floating_format::scientific)
		{
			out[0] = '0';
			out[1] = flags.uppercase_e ? 'E' : 'e';
			out[2] = '+';
			out[3] = '0';
			out[4] = '0';
			return out + 5;
		}
		*out++ = '0';
		if constexpr (flags.json_float)
		{
			return print_rsv_fp_append_json_float_zero<flags.comma>(out);
		}
		return out;
	}

	auto const hi8{static_cast<::std::uint_least32_t>(
		(static_cast<__uint128_t>(m10) * 0xabcc77118461cefdULL) >> 90u)};
	auto const lo8{static_cast<::std::uint_least32_t>(m10 - static_cast<::std::uint_least64_t>(hi8) * 100000000ULL)};
	auto const c0{static_cast<::std::uint_least32_t>((static_cast<::std::uint_least64_t>(hi8) * 109951163ULL) >> 40u)};
	auto const c1{hi8 - c0 * 10000u};
	auto const c2{static_cast<::std::uint_least32_t>((static_cast<::std::uint_least64_t>(lo8) * 109951163ULL) >> 40u)};
	auto const c3{lo8 - c2 * 10000u};

	auto const a_hi{
		static_cast<::std::uint_least64_t>(::fast_io::details::big_table::shared_radix10000_ascii_u32(c0)) |
		(static_cast<::std::uint_least64_t>(::fast_io::details::big_table::shared_radix10000_ascii_u32(c1)) << 32u)};
	auto const a_lo{
		static_cast<::std::uint_least64_t>(::fast_io::details::big_table::shared_radix10000_ascii_u32(c2)) |
		(static_cast<::std::uint_least64_t>(::fast_io::details::big_table::shared_radix10000_ascii_u32(c3)) << 32u)};

	auto const nz_hi{a_hi ^ 0x3030303030303030ULL};
	auto const nz_lo{(a_lo ^ 0x3030303030303030ULL) | (UINT64_C(1) << 56u)};
	auto const lead_zeros{nz_hi ? (static_cast<unsigned>(::std::countr_zero(nz_hi)) >> 3u)
								: (8u + (static_cast<unsigned>(::std::countr_zero(nz_lo)) >> 3u))};
	auto const len{static_cast<int>(16u - lead_zeros)};
	__uint128_t const raw16{(static_cast<__uint128_t>(a_lo) << 64u) | a_hi};
	__uint128_t const digits{raw16 >> (lead_zeros * 8u)};
	auto const adjusted{e10 + len - 1};

	auto emit_sci_bt = [&]() noexcept -> char * {
		out[0] = static_cast<char>(digits);
		if (len > 1)
		{
			out[1] = flags.comma ? ',' : '.';
			__uint128_t const tail{digits >> 8u};
			::fast_io::freestanding::my_memcpy(out + 2, __builtin_addressof(tail), 16u);
			out += len + 1;
		}
		else
		{
			++out;
		}
		if (::fast_io::details::da::ascii_exponent_cache::minimum <= adjusted &&
			adjusted <= ::fast_io::details::da::ascii_exponent_cache::maximum) [[likely]]
		{
			auto exp_data{::fast_io::details::da::ascii_exponents.data[static_cast<::std::size_t>(
				adjusted - ::fast_io::details::da::ascii_exponent_cache::minimum)]};
			if constexpr (flags.uppercase_e)
			{
				exp_data ^= static_cast<::std::uint_least64_t>(u8'e' ^ u8'E');
			}
			auto const exp_len{static_cast<unsigned>(exp_data >> 56u)};
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(exp_data), 8u);
			return out + exp_len;
		}
		*out++ = flags.uppercase_e ? 'E' : 'e';
		*out++ = adjusted < 0 ? '-' : '+';
		auto const mag{static_cast<unsigned>(adjusted < 0 ? -adjusted : adjusted)};
		return prt_rsv_exponent_impl<4u, true>(out, mag);
	};

	auto emit_fixed_bt = [&]() noexcept -> char * {
		if (len <= adjusted)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(digits), 16u);
			out += len;
			out = fill_zeros_impl(out, static_cast<::std::size_t>(adjusted + 1 - len));
			if constexpr (flags.json_float)
			{
				return print_rsv_fp_append_json_float_zero<flags.comma>(out);
			}
			return out;
		}
		if (0 <= adjusted)
		{
			auto const epos{adjusted + 1};
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(digits), 16u);
			if (len == epos)
			{
				out += len;
				if constexpr (flags.json_float)
				{
					return print_rsv_fp_append_json_float_zero<flags.comma>(out);
				}
				return out;
			}
			out[epos] = flags.comma ? ',' : '.';
			__uint128_t const frac_digits{digits >> (static_cast<unsigned>(epos) * 8u)};
			::fast_io::freestanding::my_memcpy(out + epos + 1, __builtin_addressof(frac_digits), 16u);
			return out + len + 1;
		}
		out[0] = '0';
		out[1] = flags.comma ? ',' : '.';
		out += 2;
		out = fill_zeros_impl(out, static_cast<::std::size_t>(-adjusted - 1));
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(digits), 16u);
		return out + len;
	};

	if constexpr (flags.floating == ::fast_io::manipulators::floating_format::scientific)
	{
		return emit_sci_bt();
	}
	else if constexpr (flags.floating == ::fast_io::manipulators::floating_format::general)
	{
		return (-4 <= adjusted && adjusted < 6) ? emit_fixed_bt() : emit_sci_bt();
	}
	else
	{
		auto const fixed_fraction{e10 < 0 ? static_cast<::std::size_t>(-e10)
										  : (flags.json_float ? ::std::size_t{1u} : ::std::size_t{0u})};
		auto const fixed_int{adjusted < 0 ? ::std::size_t{1u} : static_cast<::std::size_t>(adjusted) + 1u};
		auto const fixed_sz{fixed_fraction ? (fixed_int + 1u + fixed_fraction) : fixed_int};
		auto const sci_field{len > 1 ? static_cast<::std::size_t>(len + 1) : ::std::size_t{1u}};
		auto const sci_sz{sci_field + 2u + decimal_exponent_digits(adjusted, false)};
		return (fixed_sz <= sci_sz) ? emit_fixed_bt() : emit_sci_bt();
	}
}
#endif

template <bool exact_bounds = false, ::std::integral Char, decimal_printable M>
	requires(decimal_print_traits<M>::mode == decimal_print_mode::shortest &&
			 decimal_print_traits<M>::flags.floating != manipulators::floating_format::hexfloat &&
			 (decimal_interchange_binding<decltype(::std::declval<M>().reference)>::bits <= 64u
#if defined(__SIZEOF_INT128__)
			  || decimal_interchange_binding<decltype(::std::declval<M>().reference)>::bits == 128u
#endif
			  ))
[[nodiscard]] inline constexpr Char *decimal_try_write_shortest_fast(Char *out, M object) noexcept
{
	using layout = decimal_interchange_binding<decltype(object.reference)>;
	constexpr auto flags{decimal_print_traits<M>::flags};
	auto const words{decimal_bits(object.reference)};
	auto const combination{decimal_field(words, layout::bits - 6u, 5u)};
	if (30u <= combination) [[unlikely]]
	{
		return nullptr;
	}
	auto const steered{24u <= combination};
	auto const negative{decimal_field(words, layout::bits - 1u, 1u) != 0u};
	unsigned biased{};
	if constexpr (layout::encoding == decimal_encoding::bid)
	{
		auto const stored{layout::bid_coefficient - (steered ? 2u : 0u)};
		biased = decimal_field(words, stored, layout::continuation + 2u);
	}
	else
	{
		auto const high{steered ? (combination >> 1u) & 3u : combination >> 3u};
		biased = (high << layout::continuation) | decimal_field(words, layout::declets * 10u, layout::continuation);
	}
	int quantum{static_cast<int>(biased) - layout::bias};

	auto decode_dpd_code = [](unsigned code) constexpr noexcept -> unsigned {
#if defined(FAST_IO_ENABLE_DA_BT_DECFLOAT) || defined(FAST_IO_ENABLE_ATOF_BT_DECFLOAT)
		return decimal_declets.from_dpd_binary[code];
#else
		auto const packed{decimal_declets.from_dpd[code]};
		return 100u * (packed >> 8u) + 10u * ((packed >> 4u) & 15u) + (packed & 15u);
#endif
	};

	if constexpr (layout::bits <= 64u)
	{
		using carrier_uint = ::std::conditional_t<layout::bits == 32u, ::std::uint_least32_t, ::std::uint_least64_t>;
		carrier_uint coefficient{};
		if constexpr (layout::encoding == decimal_encoding::bid)
		{
			auto const stored{layout::bid_coefficient - (steered ? 2u : 0u)};
			auto const raw{(words.low & ((UINT64_C(1) << stored) - 1u)) |
						   (static_cast<::std::uint_least64_t>(steered) << layout::bid_coefficient)};
			constexpr auto limit{layout::bits == 32u ? UINT64_C(10000000) : UINT64_C(10000000000000000)};
			coefficient = (raw < limit) ? static_cast<carrier_uint>(raw) : carrier_uint{0u};
		}
		else
		{
			auto const lead{steered ? 8u + (combination & 1u) : combination & 7u};
			if constexpr (layout::bits == 32u)
			{
				auto const middle{decode_dpd_code((words.low >> 10u) & 1023u)};
				auto const low{decode_dpd_code(words.low & 1023u)};
				coefficient = static_cast<carrier_uint>((lead * 1000u + middle) * 1000u + low);
			}
			else
			{
				::std::uint_least64_t acc{lead};
				for (auto i{layout::declets}; i; --i)
				{
					auto const packed{static_cast<unsigned>(words.low >> ((i - 1u) * 10u)) & 1023u};
					acc = acc * 1000u + decode_dpd_code(packed);
				}
				coefficient = acc;
			}
		}
		if (coefficient != 0u)
		{
			if ((coefficient & 1u) == 0u && coefficient % 10u == 0u) [[unlikely]]
			{
				auto const [trimmed, tz]{::fast_io::bitops::rtz_iec559(coefficient)};
				coefficient = trimmed;
				quantum += static_cast<int>(tz);
			}
		}
		else
		{
			quantum = 0;
		}
#if defined(FAST_IO_ENABLE_DA_BT_DECFLOAT) && defined(__SIZEOF_INT128__) && \
	(!defined(__BYTE_ORDER__) || (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)) && ('0' == 0x30)
		if constexpr (!exact_bounds && ::std::same_as<Char, char> && ::fast_io::details::is_ascii<Char> &&
					  flags.floating != ::fast_io::manipulators::floating_format::fixed)
		{
			if (!::std::is_constant_evaluated())
			{
				return decimal_write_shortest_u64_da_bt<flags>(
					out, negative, static_cast<::std::uint_least64_t>(coefficient), quantum);
			}
		}
#endif
		return decimal_write_shortest_carrier<flags>(out, negative, coefficient, quantum);
	}
#if defined(__SIZEOF_INT128__)
	else
	{
		__uint128_t coefficient{};
		if constexpr (layout::encoding == decimal_encoding::bid)
		{
			if (!steered) [[likely]]
			{
				auto const raw_words{decimal_low_bits(words, layout::bid_coefficient)};
				auto const raw{(static_cast<__uint128_t>(raw_words.high) << 64u) | raw_words.low};
				constexpr __uint128_t limit128{::fast_io::details::compile_pow10<__uint128_t, 34>};
				coefficient = (raw < limit128) ? raw : __uint128_t{0u};
			}
		}
		else
		{
			__uint128_t acc{steered ? 8u + (combination & 1u) : combination & 7u};
			for (auto i{layout::declets}; i; --i)
			{
				auto const packed{decimal_field(words, (i - 1u) * 10u, 10u)};
				acc = acc * 1000u + decode_dpd_code(packed);
			}
			coefficient = acc;
		}
		if (coefficient != 0u)
		{
			while ((static_cast<::std::uint_least64_t>(coefficient) & 1u) == 0u)
			{
				if ((static_cast<::std::uint_least64_t>(coefficient) & 0xffu) == 0u) [[unlikely]]
				{
					auto const [q8, r8]{decimal_divmod1e8_u128(coefficient)};
					if (r8 == 0u)
					{
						coefficient = q8;
						quantum += 8;
						continue;
					}
				}
				auto const [q1, r1]{decimal_divmod10_u128(coefficient)};
				if (r1 != 0u)
				{
					break;
				}
				coefficient = q1;
				++quantum;
			}
			if ((coefficient >> 64u) == 0u)
			{
				return decimal_write_shortest_carrier<flags>(
					out, negative, static_cast<::std::uint_least64_t>(coefficient), quantum);
			}
		}
		else
		{
			quantum = 0;
			return decimal_write_shortest_carrier<flags>(
				out, negative, ::std::uint_least64_t{0u}, 0);
		}
		return decimal_write_shortest_carrier<flags>(out, negative, coefficient, quantum);
	}
#endif
}

/**
 * @brief Writes small exact decimal fields already on the requested fixed grid.
 * @details Such a field needs neither digit rounding nor trailing-zero
 *          adjustment. A canonical finite coefficient has at most sixteen
 *          decimal digits and fits the existing integer coefficient writer.
 *          The caller retains the general planner for other precisions.
 */
template <::std::integral Char, decimal_printable M>
	requires(decimal_fractional_bound_supported<M> &&
			 decimal_print_traits<M>::flags.floating == manipulators::floating_format::fixed &&
			 decimal_interchange_binding<decltype(::std::declval<M>().reference)>::bits <= 64u)
[[nodiscard]] inline constexpr Char *decimal_try_write_fixed_small(Char *out, M object) noexcept
{
	using layout = decimal_interchange_binding<decltype(object.reference)>;
	constexpr auto flags{decimal_print_traits<M>::flags};
	auto const words{decimal_bits(object.reference)};
	auto const combination{decimal_field(words, layout::bits - 6u, 5u)};
	if (30u <= combination)
	{
		return nullptr;
	}
	auto const steered{24u <= combination};
	unsigned biased{};
	if constexpr (layout::encoding == decimal_encoding::bid)
	{
		auto const stored{layout::bid_coefficient - (steered ? 2u : 0u)};
		biased = decimal_field(words, stored, layout::continuation + 2u);
	}
	else
	{
		auto const high{steered ? (combination >> 1u) & 3u : combination >> 3u};
		biased = (high << layout::continuation) | decimal_field(words, layout::declets * 10u, layout::continuation);
	}
	auto const quantum{static_cast<int>(biased) - layout::bias};
	if (object.precision != static_cast<::std::size_t>(quantum < 0 ? -quantum : 0))
	{
		return nullptr;
	}
	::std::uint_least64_t coefficient{};
	if constexpr (layout::encoding == decimal_encoding::bid)
	{
		auto const stored{layout::bid_coefficient - (steered ? 2u : 0u)};
		coefficient = (words.low & ((UINT64_C(1) << stored) - 1u)) |
					  (static_cast<::std::uint_least64_t>(steered) << layout::bid_coefficient);
		constexpr auto limit{layout::bits == 32u ? UINT64_C(10000000) : UINT64_C(10000000000000000)};
		if (limit <= coefficient)
		{
			return nullptr;
		}
	}
	else
	{
		auto const lead{steered ? 8u + (combination & 1u) : combination & 7u};
		auto decode = [](unsigned packed) constexpr {
			return 100u * (packed >> 8u) + 10u * ((packed >> 4u) & 15u) + (packed & 15u);
		};
		if constexpr (layout::bits == 32u)
		{
			auto const middle{decode(decimal_declets.from_dpd[(words.low >> 10u) & 1023u])};
			auto const low{decode(decimal_declets.from_dpd[words.low & 1023u])};
			coefficient = (lead * 1000u + middle) * 1000u + low;
		}
		else
		{
			coefficient = lead;
			for (auto i{layout::declets}; i; --i)
			{
				auto const packed{static_cast<unsigned>(words.low >> ((i - 1u) * 10u)) & 1023u};
				coefficient = coefficient * 1000u + decode(decimal_declets.from_dpd[packed]);
			}
		}
	}
	auto const negative{decimal_field(words, layout::bits - 1u, 1u) != 0u};
	out = print_rsv_fp_sign_impl<flags.showpos>(out, negative);
	using carrier = ::std::conditional_t<layout::bits == 32u, float, double>;
	using mantissa = dragonbox_decimal_mantissa_type<carrier>;
	return print_rsv_fp_fixed_decision_impl<carrier, flags.comma, flags.json_float>(
		out, static_cast<mantissa>(coefficient), coefficient ? quantum : (quantum < 0 ? quantum : 0));
}

template <unsigned width>
struct decimal_print_plan
{
	decimal_components<width> value;
	decimal_notation layout;
};

template <decimal_printable M>
inline constexpr auto decimal_plan(M object) noexcept
{
	using policy = decimal_print_traits<M>;
	auto value{decimal_decode(object.reference)};
	::std::size_t precision{}, maximum{};
	if constexpr (policy::mode == decimal_print_mode::precision)
	{
		precision = object.precision;
	}
	else if constexpr (policy::mode == decimal_print_mode::range)
	{
		precision = object.minimum_precision;
		maximum = object.maximum_precision;
	}
	decimal_notation layout{};
	if (value.category == decimal_class::finite)
	{
		layout = decimal_notation_for<policy::flags, policy::mode>(value, precision, maximum);
	}
	return decimal_print_plan<decimal_interchange_binding<decltype(object.reference)>::bits>{value, layout};
}
} // namespace fast_io::details

namespace fast_io
{

/**
 * @brief Supplies a cheap upper bound for one-pass fractional decimal formatting.
 * @details Scientific notation uses one leading digit and a signed exponent of
 * at most four digits. Fixed notation uses at most p + q integer places for a
 * p-digit significand and encoded exponent q, with one extra place for a carry.
 * Rounding and trimming cannot increase the magnitude across another decade.
 * The sign, radix and requested fraction are bounded independently. Special
 * values need at most ten characters, including a sign and the signaling marker.
 */
template <::std::integral Char, details::decimal_printable M>
	requires(details::decimal_fractional_bound_supported<M>)
inline constexpr ::std::size_t single_pass_bounded_materialization_size(
	io_reserve_type_t<Char, M>, M object, ::std::size_t capacity) noexcept
{
	using binding = details::decimal_interchange_binding<decltype(object.reference)>;
	constexpr auto flags{details::decimal_print_traits<M>::flags};
	auto const words{details::decimal_bits(object.reference)};
	auto const combination{details::decimal_field(words, binding::bits - 6u, 5u)};
	if (30u <= combination)
	{
		return 10u <= capacity ? 10u : SIZE_MAX;
	}
	::std::size_t overhead{9u};
	auto fractional{object.precision};
	if constexpr (flags.floating == manipulators::floating_format::fixed)
	{
		auto const biased{[&]() constexpr noexcept {
			if constexpr (binding::encoding == decimal_encoding::bid)
			{
				auto const stored{binding::bid_coefficient - (24u <= combination ? 2u : 0u)};
				return details::decimal_field(words, stored, binding::continuation + 2u);
			}
			else
			{
				constexpr auto trailing{binding::declets * 10u};
				auto const high{24u <= combination ? (combination >> 1u) & 3u : combination >> 3u};
				return (high << binding::continuation) |
					   details::decimal_field(words, trailing, binding::continuation);
			}
		}()};
		if constexpr (flags.json_float)
		{
			if (!fractional)
			{
				fractional = 1u;
			}
		}
		auto const integer{static_cast<int>(biased) - binding::bias + static_cast<int>(binding::precision) + 1};
		overhead = (integer <= 1 ? 1u : static_cast<::std::size_t>(integer)) +
				   1u + static_cast<unsigned>(fractional != 0u);
	}
	if (overhead <= capacity && fractional <= capacity - overhead)
	{
		return overhead + fractional;
	}
	return SIZE_MAX;
}

/** @brief Enables bounded one-pass materialization for fractional decimal scalars. */
template <::std::integral Char, details::decimal_printable M>
	requires(details::decimal_fractional_bound_supported<M>)
inline constexpr ::std::true_type single_pass_bounded_materialization_preferred(
	io_reserve_type_t<Char, M>) noexcept
{
	return {};
}

/** @brief Allows bounded direct output because the decimal writer touches only its returned span. */
template <::std::integral Char, details::decimal_printable M>
	requires(details::decimal_fractional_bound_supported<M>)
inline constexpr ::std::true_type print_single_pass_bounded_direct_put_area_safe(
	io_reserve_type_t<Char, M>) noexcept
{
	return {};
}

template <::std::integral Char, details::decimal_printable M>
	requires(details::decimal_static_bound_supported<M>)
inline constexpr ::std::size_t print_reserve_size(io_reserve_type_t<Char, M>) noexcept
{
	using binding = details::decimal_interchange_binding<decltype(::std::declval<M>().reference)>;
	return binding::precision + (::fast_io::details::big_table::da_bt_decfloat ? 20u : 10u);
}

template <::std::integral Char, details::decimal_printable M>
inline constexpr ::std::size_t decimal_exact_reserve_size_impl(io_reserve_type_t<Char, M>, M object) noexcept
{
	constexpr auto flags{details::decimal_print_traits<M>::flags};
	auto const plan{details::decimal_plan(object)};
	auto sign{static_cast<::std::size_t>(flags.showpos || plan.value.negative)};
	if (plan.value.category == details::decimal_class::infinity)
	{
		return 3u + sign;
	}
	if (plan.value.category != details::decimal_class::finite)
	{
		return 3u + (flags.nan_show_sign ? sign : 0u) +
			   ((flags.nan_show_type && plan.value.category == details::decimal_class::signaling_nan) ? 6u : 0u);
	}
	return details::intrinsics::add_or_overflow_die(sign, details::decimal_spelling_size(plan.value, plan.layout));
}

template <::std::integral Char, details::decimal_printable M>
	requires(!details::decimal_static_bound_supported<M>)
inline constexpr ::std::size_t print_reserve_size(io_reserve_type_t<Char, M> tag, M object) noexcept
{
	return decimal_exact_reserve_size_impl(tag, object);
}

template <bool exact_bounds, ::std::integral Char, details::decimal_printable M>
inline constexpr Char *decimal_print_reserve_define_impl(Char *out, M object) noexcept
{
	if constexpr (requires { details::decimal_try_write_shortest_fast<exact_bounds>(out, object); })
	{
		if (auto const end{details::decimal_try_write_shortest_fast<exact_bounds>(out, object)}) [[likely]]
		{
			return end;
		}
	}
	if constexpr (requires { details::decimal_try_write_fixed_small(out, object); })
	{
		if (auto const end{details::decimal_try_write_fixed_small(out, object)})
		{
			return end;
		}
	}
	auto const plan{details::decimal_plan(object)};
	return details::decimal_write<details::decimal_print_traits<M>::flags>(out, plan.value, plan.layout);
}

template <::std::integral Char, details::decimal_printable M>
inline constexpr Char *print_reserve_define(io_reserve_type_t<Char, M>, Char *out, M object) noexcept
{
	return decimal_print_reserve_define_impl<false>(out, object);
}

template <::std::integral Char, details::decimal_printable M>
inline constexpr ::std::size_t print_reserve_precise_size(io_reserve_type_t<Char, M> tag, M object) noexcept
{
	return decimal_exact_reserve_size_impl(tag, object);
}

template <::std::integral Char, details::decimal_printable M>
inline constexpr Char *print_reserve_precise_define(io_reserve_type_t<Char, M>, Char *out, ::std::size_t, M object) noexcept
{
	return decimal_print_reserve_define_impl<true>(out, object);
}

} // namespace fast_io
