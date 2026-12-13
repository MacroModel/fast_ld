#pragma once

#include "print.h"

namespace fast_io::details
{

enum class decimal_scan_phase : unsigned char
{
	start,
	number,
	exponent_sign,
	exponent,
	word,
	payload,
	closed_payload
};

template <typename Components>
struct decimal_token_state
{
	Components value{};
	::std::int_least64_t point_shift{};
	::std::int_least64_t exponent{};
	decimal_scan_phase phase{};
	unsigned word_size{};
	unsigned payload_length{};
	bool negative_exponent{};
	bool fraction{};
	bool any_digit{};
	bool nonzero{};
	bool sticky{};
	bool exponent_digit{};
	bool numeric_payload{true};
	bool snan_payload{true};
};

template <unsigned width>
using decimal_scan_state = decimal_token_state<decimal_components<width>>;

template <decimal_interchange_value T, ::fast_io::manipulators::scalar_flags flags, bool explicit_precision>
inline constexpr parse_code decimal_scan_finish(decimal_scan_state<decimal_interchange_binding<T>::bits> &state,
												T &out, ::std::size_t precision) noexcept
{
	using layout = decimal_interchange_binding<T>;
	if (state.phase == decimal_scan_phase::start)
	{
		return parse_code::end_of_file;
	}
	auto &value{state.value};
	if (value.category != decimal_class::finite)
	{
		if (state.phase == decimal_scan_phase::payload)
		{
			return parse_code::invalid;
		}
		auto const complete{value.category == decimal_class::infinity ? state.word_size == 3u || state.word_size == 8u : value.category == decimal_class::quiet_nan ? state.word_size == 3u
																																									: state.word_size == 4u || state.phase == decimal_scan_phase::closed_payload};
		if (!complete)
		{
			return parse_code::invalid;
		}
		if constexpr (!flags.nan_parse_sign)
		{
			if (value.category != decimal_class::infinity)
			{
				value.negative = false;
			}
		}
		out = decimal_encode<T>(value);
		return parse_code::ok;
	}
	if (!state.any_digit)
	{
		return parse_code::invalid;
	}
	if constexpr (flags.floating == ::fast_io::manipulators::floating_format::scientific)
	{
		if (!state.exponent_digit)
		{
			return parse_code::invalid;
		}
	}
	if ((state.phase == decimal_scan_phase::exponent_sign || state.phase == decimal_scan_phase::exponent) && !state.exponent_digit)
	{
		return parse_code::invalid;
	}
	auto quantum{scan_decfloat_saturating_add(state.point_shift, state.negative_exponent ? -state.exponent : state.exponent)};
	if constexpr (!explicit_precision)
	{
		// A fitting coefficient and quantum already specify the exact cohort.
		// No guard digit or discarded nonzero digit exists under this bound.
		if (value.size <= layout::precision &&
			layout::minimum_quantum <= quantum && quantum <= layout::maximum_quantum)
		{
			value.exponent = static_cast<int>(quantum);
			out = decimal_encode<T>(value);
			return parse_code::ok;
		}
	}
	if (!state.nonzero)
	{
		value.exponent = quantum < layout::minimum_quantum ? layout::minimum_quantum : layout::maximum_quantum < quantum ? layout::maximum_quantum
																														 : static_cast<int>(quantum);
		out = decimal_encode<T>(value);
		return parse_code::ok;
	}

	// All representable quantum exponents lie within +/-6176. Saturating after
	// combining the lexical decimal point with its exponent permits very long
	// mantissas to cancel a large exponent exactly.
	value.exponent = quantum < -32000 ? -32000 : 32000 < quantum ? 32000
																 : static_cast<int>(quantum);
	auto const size{static_cast<int>(value.size)};
	auto keep{static_cast<int>(layout::precision)};
	auto const subnormal_keep{size + value.exponent - layout::minimum_quantum};
	if (subnormal_keep < keep)
	{
		keep = subnormal_keep;
	}
	bool precision_zero{};
	bool keep_quantum_on_carry{keep == subnormal_keep && keep < static_cast<int>(layout::precision)};
	if constexpr (explicit_precision)
	{
		auto const limit{precision < 64000u ? static_cast<int>(precision) : 64000};
		auto const requested{floating_precision_is_fractional<flags.precision>
								 ? size + value.exponent + limit
								 : (limit ? limit : 1)};
		precision_zero = requested <= 0 && requested <= subnormal_keep;
		keep_quantum_on_carry &= keep < requested;
		if (requested < keep)
		{
			keep = requested;
		}
	}
	// Precision, subnormal and destination-width restrictions are all decimal
	// grids. Rounding directly at the coarsest grid avoids two midpoint decisions.
	// A carry within the subnormal grid can retain its minimum quantum if the
	// resulting coefficient still fits.
	decimal_round(value, keep, state.sticky, flags.rounding, keep_quantum_on_carry);
	if (!value.digits[0])
	{
		if (!precision_zero)
		{
			return parse_code::overflow;
		}
		out = decimal_encode<T>(value);
		return parse_code::ok;
	}
	if (layout::maximum_quantum < value.exponent)
	{
		auto const extra{static_cast<unsigned>(value.exponent - layout::maximum_quantum)};
		if (extra <= layout::precision - value.size)
		{
			value.exponent = layout::maximum_quantum;
			for (unsigned i{}; i != extra; ++i)
			{
				value.digits[value.size++] = 0u;
			}
		}
		else
		{
			auto const direction{decimal_effective_rounding(flags.rounding)};
			bool const to_finite{direction == decimal_rounding::toward_zero ||
								 (direction == decimal_rounding::toward_minus_infinity && !value.negative) ||
								 (direction == decimal_rounding::toward_plus_infinity && value.negative)};
			if (!to_finite)
			{
				return parse_code::overflow;
			}
			value.size = layout::precision;
			value.exponent = layout::maximum_quantum;
			for (unsigned i{}; i != layout::precision; ++i)
			{
				value.digits[i] = 9u;
			}
		}
	}
	out = decimal_encode<T>(value);
	return parse_code::ok;
}

template <typename Components>
inline constexpr void decimal_scan_digit(decimal_token_state<Components> &state, unsigned digit) noexcept
{
	// After p+1 significant digits only the guard, sticky bit and radix
	// displacement matter. The integral and fractional tails update the
	// displacement in opposite ways and need no input-sized allocation.
	state.any_digit = true;
	if (state.value.size == sizeof(state.value.digits) / sizeof(state.value.digits[0]))
	{
		if (!state.fraction)
		{
			state.point_shift = scan_decfloat_saturating_add(state.point_shift, 1);
		}
		state.sticky |= digit != 0u;
		return;
	}
	if (state.fraction)
	{
		state.point_shift = scan_decfloat_saturating_add(state.point_shift, -1);
	}
	if (state.nonzero)
	{
		// GCC on i686 folds an unsigned subscript into a one-element bound
		// in constant evaluation. The cursor keeps the full array provenance.
		auto *out{state.value.digits + state.value.size++};
		*out = static_cast<unsigned char>(digit);
	}
	else if (digit)
	{
		state.nonzero = true;
		state.value.digits[0] = static_cast<unsigned char>(digit);
	}
}

/**
 * @brief Appends a complete resident digit run to the decimal coefficient.
 * @details When the first nonzero digit is already stored and eight slots
 * remain, up to eight radix updates and appends commute with their word form.
 * Each ASCII byte subtracts '0' without borrowing. A fractional run moves
 * the quantum by exactly the number of appended code units, subject to the
 * same saturation as the scalar recurrence.
 */
template <::std::integral Char, typename Components>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
inline Char const *decimal_scan_digits(
	decimal_token_state<Components> &state, Char const *first, Char const *last, char8_t digit) noexcept
{
	constexpr auto capacity{sizeof(state.value.digits)};
	if (!state.nonzero)
	{
		do
		{
			decimal_scan_digit(state, digit);
			++first;
		} while (!state.nonzero && first != last && scan_decfloat_decimal_digit(*first, digit));
	}
	if (state.nonzero)
	{
		auto const *block_begin{first};
		for (; last - first >= 8 && state.value.size <= capacity - 8u;)
		{
			::std::uint_least64_t bytes;
			::fast_io::freestanding::my_memcpy(__builtin_addressof(bytes), first, 8u);
			unsigned count{8u};
			if constexpr (capacity < 32u)
			{
				// Decimal64 reaches the end of its coefficient within two words.
				auto const mask{scan_decfloat_ascii8_non_digit_mask(bytes)};
				count = static_cast<unsigned>(::std::countr_zero(mask)) / 8u;
				if (!count)
				{
					break;
				}
				bytes &= UINT64_C(0x0f0f0f0f0f0f0f0f) >> ((8u - count) * 8u);
			}
			else
			{
				// Decimal128 favors full-word classification before its scalar tail.
				if (!scan_decfloat_ascii8_is_digits(bytes))
				{
					break;
				}
				bytes -= UINT64_C(0x3030303030303030);
			}
			::fast_io::freestanding::my_memcpy(state.value.digits + state.value.size, __builtin_addressof(bytes), 8u);
			state.value.size += count;
			first += count;
			if (count != 8u)
			{
				break;
			}
		}
		if (state.fraction)
		{
			state.point_shift = scan_decfloat_saturating_add(state.point_shift, block_begin - first);
		}
	}
	while (first != last && scan_decfloat_decimal_digit(*first, digit))
	{
		decimal_scan_digit(state, digit);
		++first;
	}
	return first;
}

/// @brief Advances the decimal token grammar and calls the destination's rounding operation at a delimiter.
template <::fast_io::manipulators::scalar_flags flags, unsigned payload_digits, ::std::integral Char, typename Components, typename Finish>
inline constexpr parse_result<Char const *> decimal_scan_feed(decimal_token_state<Components> &state,
															  Char const *first, Char const *last, Finish finish) noexcept
{
	using phase = decimal_scan_phase;
	constexpr auto plus{::fast_io::char_literal_v<u8'+', Char>};
	constexpr auto minus{::fast_io::char_literal_v<u8'-', Char>};
	auto &value{state.value};
	while (first != last)
	{
		auto ch{*first};
		char8_t digit{};
		switch (state.phase)
		{
		case phase::start:
			first = scan_floating_context_skip_space<Char, flags.noskipws>(first, last);
			if (first == last)
			{
				return {last, parse_code::partial};
			}
			value.negative = *first == minus;
			if (value.negative || (flags.allow_leading_plus && *first == plus))
			{
				++first;
			}
			state.phase = phase::number;
			continue;
		case phase::number:
			if (scan_decfloat_decimal_digit(ch, digit))
			{
				if constexpr (sizeof(Char) == 1u && is_ascii<Char> && sizeof(value.digits) >= 16u &&
							  CHAR_BIT == 8 && sizeof(::std::uint_least64_t) == 8u &&
							  ::std::endian::native == ::std::endian::little)
				{
					if (!::std::is_constant_evaluated() && 9 <= last - first &&
						(state.fraction || first[1] != ::fast_io::char_literal_v < flags.comma ? u8',' : u8'.', Char >))
					{
						first = decimal_scan_digits(state, first, last, digit);
						continue;
					}
				}
				do
				{
					decimal_scan_digit(state, digit);
				} while (++first != last && scan_decfloat_decimal_digit(*first, digit));
				continue;
			}
			if (!state.fraction && ch == ::fast_io::char_literal_v < flags.comma ? u8',' : u8'.', Char >)
			{
				state.fraction = true;
				break;
			}
			if (!state.fraction && !state.any_digit)
			{
				if (scan_hexfloat_caseless_equal<u8'i', u8'I'>(ch))
				{
					value.category = decimal_class::infinity;
				}
				else if (scan_hexfloat_caseless_equal<u8'n', u8'N'>(ch))
				{
					value.category = decimal_class::quiet_nan;
				}
				else if (scan_hexfloat_caseless_equal<u8's', u8'S'>(ch))
				{
					value.category = decimal_class::signaling_nan;
				}
				else
				{
					return {first, parse_code::invalid};
				}
				state.phase = phase::word;
				continue;
			}
			if constexpr (flags.floating != ::fast_io::manipulators::floating_format::fixed)
			{
				if (state.any_digit && scan_hexfloat_caseless_equal<u8'e', u8'E'>(ch))
				{
					state.phase = phase::exponent_sign;
					break;
				}
			}
			return {first, finish()};
		case phase::exponent_sign:
			state.phase = phase::exponent;
			if (ch == plus || ch == minus)
			{
				state.negative_exponent = ch == minus;
				break;
			}
			continue;
		case phase::exponent:
			if (!scan_decfloat_decimal_digit(ch, digit))
			{
				return {first, finish()};
			}
			state.exponent_digit = true;
			{
				constexpr auto limit{(::std::numeric_limits<::std::int_least64_t>::max)()};
				state.exponent = state.exponent <= (limit - digit) / 10 ? state.exponent * 10 + digit : limit;
			}
			break;
		case phase::word:
		{
			auto const *word{value.category == decimal_class::infinity ? u8"infinity" : value.category == decimal_class::signaling_nan ? u8"snan"
																																	   : u8"nan"};
			if (word[state.word_size] && scan_hexfloat_caseless_equal_ascii(ch, word[state.word_size]))
			{
				++state.word_size;
				break;
			}
			if constexpr (flags.nan_payload_scan != ::fast_io::manipulators::floating_nan_payload_scan::none)
			{
				if (value.category != decimal_class::infinity && !word[state.word_size] && ch == ::fast_io::char_literal_v<u8'(', Char>)
				{
					state.phase = phase::payload;
					break;
				}
			}
			if (scan_hexfloat_nan_sequence_char(ch))
			{
				return {first, parse_code::invalid};
			}
			return {first, finish()};
		}
		case phase::payload:
			if (ch == ::fast_io::char_literal_v<u8')', Char>)
			{
				if constexpr (flags.nan_payload_scan == ::fast_io::manipulators::floating_nan_payload_scan::preserve)
				{
					if (!state.numeric_payload)
					{
						value.size = 1u;
						value.digits[0] = 0u;
					}
					if (state.snan_payload && state.payload_length == 4u)
					{
						value.category = decimal_class::signaling_nan;
					}
				}
				state.phase = phase::closed_payload;
				break;
			}
			if (!scan_hexfloat_nan_sequence_char(ch))
			{
				return {first, parse_code::invalid};
			}
			if constexpr (flags.nan_payload_scan == ::fast_io::manipulators::floating_nan_payload_scan::preserve)
			{
				state.snan_payload &= state.payload_length < 4u && scan_hexfloat_caseless_equal_ascii(ch, u8"snan"[state.payload_length]);
				if (state.payload_length < 5u)
				{
					++state.payload_length;
				}
				if (state.numeric_payload && scan_decfloat_decimal_digit(ch, digit))
				{
					if (!value.digits[0])
					{
						value.digits[0] = digit;
					}
					else if (value.size < payload_digits)
					{
						value.digits[value.size++] = digit;
					}
					else
					{
						state.numeric_payload = false;
					}
				}
				else
				{
					state.numeric_payload = false;
				}
			}
			break;
		case phase::closed_payload:
			if (scan_hexfloat_nan_sequence_char(ch))
			{
				return {first, parse_code::invalid};
			}
			return {first, finish()};
		}
		++first;
	}
	return {last, parse_code::partial};
}

template <::std::integral Char, decimal_interchange_value T, ::fast_io::manipulators::scalar_flags flags,
		  bool explicit_precision>
inline constexpr parse_result<Char const *> decimal_scan_chunk(decimal_scan_state<decimal_interchange_binding<T>::bits> &state,
															   Char const *first, Char const *last, T &out, ::std::size_t precision) noexcept
{
	return decimal_scan_feed<flags, decimal_interchange_binding<T>::precision - 1u>(state, first, last, [&]() noexcept {
		return decimal_scan_finish<T, flags, explicit_precision>(state, out, precision);
	});
}

/** @brief Selects interchange coefficients that fit in one decimal integer accumulator. */
template <decimal_interchange_value T>
inline constexpr bool decimal_scan_small_finite{
	decimal_interchange_binding<T>::bits <= 64u};

/**
 * Theorem DecScan-SIMD (SIMD/SWAR One-Word Finite Cohort Parser for Decimal32 & Decimal64):
 * An IEEE 754 decimal32 (`P = 7`) or decimal64 (`P = 16`) token with `<= P` digits and in-range
 * quantum `q = exponent - places` in `[minimum_quantum, maximum_quantum]` denotes an exact cohort
 * requiring zero rounding across all ten rounding modes. Extracting the digit block and radix
 * displacement via 16-byte SSE4.1 `pshufb`/`pmaddubsw` (including zero-STLF 8..15-byte overlapping
 * terminal loads) or 8-byte SWAR and encoding directly into BID/DPD serves both `scan_contiguous_define`
 * (`parse_by_scan`) and `scan_context_current_chunk_define` (`scan`) without constructing `decimal_scan_state`.
 */
template <bool allow_eof = true, typename T, ::fast_io::manipulators::scalar_flags flags, ::std::integral Char>
	requires(decimal_scan_small_finite<T>)
[[nodiscard]] inline constexpr Char const *decimal_scan_try_small_finite(
	Char const *first, Char const *last, T &out) noexcept
{
	using layout = decimal_interchange_binding<T>;
	using format = ::fast_io::manipulators::floating_format;
	first = scan_floating_context_skip_space<Char, flags.noskipws>(first, last);
	if (first == last)
	{
		return nullptr;
	}
	auto const negative{*first == ::fast_io::char_literal_v<u8'-', Char>};
	if (negative || (flags.allow_leading_plus && *first == ::fast_io::char_literal_v<u8'+', Char>))
	{
		++first;
	}
	using coefficient_type = ::std::conditional_t<layout::bits == 32u, ::std::uint_least32_t, ::std::uint_least64_t>;
	constexpr auto dot{::fast_io::char_literal_v < flags.comma ? u8',' : u8'.', Char > };

#if (defined(__GNUC__) || defined(__clang__)) && !defined(__INTEL_COMPILER) &&                        \
	defined(__x86_64__) && defined(__LP64__) && defined(__SSE4_1__) && !defined(__OPTIMIZE_SIZE__) && \
	!(defined(__arm64ec__) || defined(_M_ARM64EC))
	if constexpr (sizeof(Char) == 1u && is_ascii<Char>)
	{
		if (!::std::is_constant_evaluated())
		{
			auto const avail{static_cast<::std::size_t>(last - first)};
			if (avail >= 16u || (allow_eof && avail >= 8u)) [[likely]]
			{
				using namespace ::fast_io::intrinsics;
				using v2du [[gnu::vector_size(16)]] = unsigned long long;
				x86_64_v16qu chunk;
				if (avail >= 16u) [[likely]]
				{
					__builtin_memcpy(__builtin_addressof(chunk), first, 16u);
				}
				else
				{
					unsigned long long lo64, hi64;
					__builtin_memcpy(__builtin_addressof(lo64), first, 8u);
					__builtin_memcpy(__builtin_addressof(hi64), last - 8u, 8u);
					x86_64_v16qu const v_lo{(x86_64_v16qu)v2du{lo64, 0ULL}};
					x86_64_v16qu const v_hi{(x86_64_v16qu)v2du{hi64, 0ULL}};
					x86_64_v16qi tail_mask;
					__builtin_memcpy(__builtin_addressof(tail_mask),
									 scan_decfloat_tail8_shuf_table.rows[avail - 8u], 16u);
					chunk = v_lo | (x86_64_v16qu)__builtin_ia32_pshufb128((x86_64_v16qi)v_hi, tail_mask);
				}
				x86_64_v16qs const schunk{(x86_64_v16qs)chunk};
				x86_64_v16qs const is_digit{
					(schunk > x86_64_v16qs{0x2f, 0x2f, 0x2f, 0x2f, 0x2f, 0x2f, 0x2f, 0x2f,
										   0x2f, 0x2f, 0x2f, 0x2f, 0x2f, 0x2f, 0x2f, 0x2f}) &
					(x86_64_v16qs{0x3a, 0x3a, 0x3a, 0x3a, 0x3a, 0x3a, 0x3a, 0x3a,
								  0x3a, 0x3a, 0x3a, 0x3a, 0x3a, 0x3a, 0x3a, 0x3a} > schunk)};
				unsigned const non_digit_mask{
					static_cast<unsigned>(__builtin_ia32_pmovmskb128((x86_64_v16qi)is_digit)) ^ 0xffffu};
				x86_64_v16qu v1{
					chunk - x86_64_v16qu{0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30,
										 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30, 0x30}};
				if (non_digit_mask != 0u) [[likely]]
				{
					unsigned stop{static_cast<unsigned>(::std::countr_zero(non_digit_mask))};
					unsigned digits{stop};
					unsigned places{};
					bool need_frac_tail{};
					bool lex_ok{true};
					if (stop < avail && first[stop] == dot)
					{
						unsigned const mask2{non_digit_mask & (non_digit_mask - 1u)};
						unsigned next{16u};
						if (mask2 != 0u) [[likely]]
						{
							next = static_cast<unsigned>(::std::countr_zero(mask2));
						}
						else
						{
							need_frac_tail = (avail > 16u);
							if (!allow_eof && avail == 16u)
							{
								lex_ok = false;
							}
						}
						if (lex_ok) [[likely]]
						{
							x86_64_v16qi drop_mask;
							__builtin_memcpy(__builtin_addressof(drop_mask),
											 scan_decfloat_drop_dot_shuf_table.rows[stop], 16u);
							v1 = (x86_64_v16qu)__builtin_ia32_pshufb128((x86_64_v16qi)v1, drop_mask);
							places = next - stop - 1u;
							digits = next - 1u;
							stop = next;
						}
					}
					else if (stop == 0u) [[unlikely]]
					{
						lex_ok = false;
					}
					if (lex_ok && digits != 0u && digits <= layout::precision) [[likely]]
					{
						x86_64_v16qi align_mask;
						__builtin_memcpy(__builtin_addressof(align_mask),
										 scan_decfloat_align_right_shuf_table + digits, 16u);
						x86_64_v16qu const aligned{
							(x86_64_v16qu)__builtin_ia32_pshufb128((x86_64_v16qi)v1, align_mask)};
						auto const s1{__builtin_ia32_pmaddubsw128(
							(x86_64_v16qi)aligned,
							x86_64_v16qi{10, 1, 10, 1, 10, 1, 10, 1, 10, 1, 10, 1, 10, 1, 10, 1})};
						auto const s2{__builtin_ia32_pmaddwd128(
							(x86_64_v8hi)s1, x86_64_v8hi{100, 1, 100, 1, 100, 1, 100, 1})};
						auto const s3{__builtin_ia32_packusdw128((x86_64_v4si)s2, (x86_64_v4si)s2)};
						auto const s4{__builtin_ia32_pmaddwd128(
							(x86_64_v8hi)s3, x86_64_v8hi{10000, 1, 10000, 1, 0, 0, 0, 0})};
						::std::uint_least64_t pair;
						__builtin_memcpy(__builtin_addressof(pair), __builtin_addressof(s4), 8u);
						::std::uint_least64_t coeff64{
							static_cast<::std::uint_least64_t>(static_cast<::std::uint_least32_t>(pair)) *
								UINT64_C(100000000) +
							static_cast<::std::uint_least32_t>(pair >> 32u)};
						auto const *cursor{first + stop};
						if (need_frac_tail)
						{
							if (digits == layout::precision && cursor != last &&
								(static_cast<unsigned>(static_cast<unsigned char>(*cursor)) - u8'0' <= 9u))
							{
								return nullptr;
							}
							if (digits < layout::precision && cursor != last)
							{
								unsigned const d{static_cast<unsigned>(static_cast<unsigned char>(*cursor)) - u8'0'};
								if (d <= 9u)
								{
									coeff64 = coeff64 * 10u + d;
									++places;
									++digits;
									++cursor;
								}
							}
							if ((!allow_eof && cursor == last) ||
								(cursor != last &&
								 (static_cast<unsigned>(static_cast<unsigned char>(*cursor)) - u8'0' <= 9u)))
							{
								return nullptr;
							}
						}
						else if (!allow_eof && cursor == last)
						{
							return nullptr;
						}
						::std::int_least64_t exponent{};
						if constexpr (flags.floating != format::fixed)
						{
							if (cursor != last && scan_hexfloat_caseless_equal<u8'e', u8'E'>(*cursor))
							{
								auto const result{scan_decfloat_exponent(cursor + 1u, last, exponent)};
								if (result.code != parse_code::ok || (!allow_eof && result.iter == last))
								{
									return nullptr;
								}
								cursor = result.iter;
							}
							else if constexpr (flags.floating == format::scientific)
							{
								return nullptr;
							}
						}
						auto const fractional_places{static_cast<int>(places)};
						if (exponent < layout::minimum_quantum + fractional_places ||
							layout::maximum_quantum + fractional_places < exponent)
						{
							return nullptr;
						}
						auto const quantum{static_cast<int>(exponent) - fractional_places};
						auto const coefficient{static_cast<coefficient_type>(coeff64)};
						if constexpr (layout::encoding == decimal_encoding::bid)
						{
							out = decimal_encode_bid_finite<T>({coefficient, 0u}, quantum, negative);
						}
						else if constexpr (layout::bits == 32u)
						{
							out = decimal_encode_dpd32_finite<T>(coefficient, quantum, negative);
						}
						else
						{
							out = decimal_encode_dpd64_finite<T>(coefficient, quantum, negative);
						}
						return cursor;
					}
				}
			}
		}
	}
#endif

	coefficient_type coefficient{};
	unsigned count{};
	unsigned places{};
	char8_t digit{};
#if defined(FAST_IO_ENABLE_ATOF_BT_DECFLOAT)
	if constexpr (sizeof(Char) == 1u && is_ascii<Char> && ::std::numeric_limits<unsigned>::digits > 16)
	{
		if (!::std::is_constant_evaluated())
		{
			while (last - first >= 2 && count + 2u <= layout::precision)
			{
				unsigned const d0{static_cast<unsigned>(static_cast<unsigned char>(first[0])) - static_cast<unsigned>(u8'0')};
				if (d0 > 9u)
				{
					break;
				}
				unsigned const pair_val{::fast_io::details::big_table::shared_atoi_bt_tables.dec_pair[static_cast<::std::size_t>(d0) * 256u + static_cast<unsigned char>(first[1])]};
				if (pair_val > 99u)
				{
					coefficient = coefficient * 10u + d0;
					++count;
					++first;
					break;
				}
				coefficient = coefficient * 100u + pair_val;
				count += 2u;
				first += 2;
			}
		}
	}
#endif
	for (; first != last && scan_decfloat_decimal_digit(*first, digit); ++first)
	{
		if (count == layout::precision)
		{
			return nullptr;
		}
		coefficient = coefficient * 10u + digit;
		++count;
	}
	if (first != last && *first == dot)
	{
		++first;
#if defined(FAST_IO_ENABLE_ATOF_BT_DECFLOAT)
		if constexpr (sizeof(Char) == 1u && is_ascii<Char> && ::std::numeric_limits<unsigned>::digits > 16)
		{
			if (!::std::is_constant_evaluated())
			{
				while (last - first >= 2 && count + 2u <= layout::precision)
				{
					unsigned const d0{static_cast<unsigned>(static_cast<unsigned char>(first[0])) - static_cast<unsigned>(u8'0')};
					if (d0 > 9u)
					{
						break;
					}
					unsigned const pair_val{::fast_io::details::big_table::shared_atoi_bt_tables.dec_pair[static_cast<::std::size_t>(d0) * 256u + static_cast<unsigned char>(first[1])]};
					if (pair_val > 99u)
					{
						coefficient = coefficient * 10u + d0;
						++count;
						++places;
						++first;
						break;
					}
					coefficient = coefficient * 100u + pair_val;
					count += 2u;
					places += 2u;
					first += 2;
				}
			}
		}
#endif
		for (; first != last && scan_decfloat_decimal_digit(*first, digit); ++first)
		{
			if (count == layout::precision)
			{
				return nullptr;
			}
			coefficient = coefficient * 10u + digit;
			++count;
			++places;
		}
	}
	if (!count)
	{
		return nullptr;
	}
	::std::int_least64_t exponent{};
	if constexpr (flags.floating != format::fixed)
	{
		if (first != last && scan_hexfloat_caseless_equal<u8'e', u8'E'>(*first))
		{
			auto const result{scan_decfloat_exponent(first + 1u, last, exponent)};
			if (result.code != parse_code::ok)
			{
				return nullptr;
			}
			first = result.iter;
		}
		else if constexpr (flags.floating == format::scientific)
		{
			return nullptr;
		}
	}
	if (!allow_eof && first == last)
	{
		return nullptr;
	}
	auto const fractional_places{static_cast<int>(places)};
	if (exponent < layout::minimum_quantum + fractional_places ||
		layout::maximum_quantum + fractional_places < exponent)
	{
		return nullptr;
	}
	auto const quantum{static_cast<int>(exponent) - fractional_places};
	if constexpr (layout::encoding == decimal_encoding::bid)
	{
		out = decimal_encode_bid_finite<T>({coefficient, 0u}, quantum, negative);
	}
	else
	{
		if constexpr (layout::bits == 32u)
		{
			out = decimal_encode_dpd32_finite<T>(coefficient, quantum, negative);
		}
		else
		{
			out = decimal_encode_dpd64_finite<T>(coefficient, quantum, negative);
		}
	}
	return first;
}

#if defined(__SIZEOF_INT128__)
inline constexpr ::std::uint_least64_t decimal_pow10_u64_table[17]{
	1ULL,
	10ULL,
	100ULL,
	1000ULL,
	10000ULL,
	100000ULL,
	1000000ULL,
	10000000ULL,
	100000000ULL,
	1000000000ULL,
	10000000000ULL,
	100000000000ULL,
	1000000000000ULL,
	10000000000000ULL,
	100000000000000ULL,
	1000000000000000ULL,
	10000000000000000ULL};

/**
 * Theorem DecScan-128 (Two-Limb 64-Bit SWAR/BT Finite Cohort Parser for Decimal128):
 * Every IEEE 754 decimal128 (`P = 34`) token with `1 <= count <= 34` lexical digits and
 * in-range quantum `q = exponent - places` in `[-6176, 6111]` represents an exact cohort
 * without rounding. Accumulating the first `<= 18` digits in `hi64` and the remaining
 * `<= 16` digits in `lo64` via 8-byte SWAR (and 2-digit validated `dec_pair` under
 * `FAST_IO_ENABLE_ATOF_BT_DECFLOAT`) avoids 128-bit multiplies inside the digit loop and
 * encodes directly into 128-bit BID or DPD without materializing `decimal_scanner_state`.
 */
template <bool allow_eof = true, typename T, ::fast_io::manipulators::scalar_flags flags, ::std::integral Char>
	requires(decimal_interchange_binding<T>::bits == 128u)
[[nodiscard]] inline constexpr Char const *decimal_scan_try_128_finite(
	Char const *first, Char const *last, T &out) noexcept
{
	using layout = decimal_interchange_binding<T>;
	using format = ::fast_io::manipulators::floating_format;
	first = scan_floating_context_skip_space<Char, flags.noskipws>(first, last);
	if (first == last)
	{
		return nullptr;
	}
	auto const negative{*first == ::fast_io::char_literal_v<u8'-', Char>};
	if (negative || (flags.allow_leading_plus && *first == ::fast_io::char_literal_v<u8'+', Char>))
	{
		++first;
	}
	constexpr auto dot{::fast_io::char_literal_v < flags.comma ? u8',' : u8'.', Char > };
	::std::uint_least64_t hi_val{};
	::std::uint_least64_t lo_val{};
	unsigned count{};
	unsigned lo_count{};
	unsigned places{};
	char8_t digit{};

	auto consume_run = [&](bool is_frac) constexpr noexcept -> bool {
		if constexpr (sizeof(Char) == 1u && is_ascii<Char> && ::std::endian::native == ::std::endian::little)
		{
			if (!::std::is_constant_evaluated())
			{
				while (last - first >= 8 && count <= 10u)
				{
					::std::uint_least64_t chunk;
					::fast_io::freestanding::my_memcpy(__builtin_addressof(chunk), first, 8u);
					::std::uint_least64_t block{};
					if (!scan_swar_decimal_lanes(chunk - UINT64_C(0x3030303030303030), block))
					{
						break;
					}
					hi_val = hi_val * UINT64_C(100000000) + block;
					count += 8u;
					if (is_frac)
					{
						places += 8u;
					}
					first += 8;
				}
#if defined(FAST_IO_ENABLE_ATOF_BT_DECFLOAT)
				while (last - first >= 2 && count <= 16u)
				{
					unsigned const d0{static_cast<unsigned>(static_cast<unsigned char>(first[0])) - static_cast<unsigned>(u8'0')};
					if (d0 > 9u)
					{
						return true;
					}
					unsigned const pair_val{::fast_io::details::big_table::shared_atoi_bt_tables.dec_pair[static_cast<::std::size_t>(d0) * 256u + static_cast<unsigned char>(first[1])]};
					if (pair_val > 99u)
					{
						hi_val = hi_val * 10u + d0;
						++count;
						if (is_frac)
						{
							++places;
						}
						++first;
						return true;
					}
					hi_val = hi_val * 100u + pair_val;
					count += 2u;
					if (is_frac)
					{
						places += 2u;
					}
					first += 2;
				}
#endif
			}
		}
		while (count < 18u && first != last && scan_decfloat_decimal_digit(*first, digit))
		{
			hi_val = hi_val * 10u + digit;
			++count;
			if (is_frac)
			{
				++places;
			}
			++first;
		}
		if (count >= 18u)
		{
			if constexpr (sizeof(Char) == 1u && is_ascii<Char> && ::std::endian::native == ::std::endian::little)
			{
				if (!::std::is_constant_evaluated())
				{
					while (last - first >= 8 && count <= 26u)
					{
						::std::uint_least64_t chunk;
						::fast_io::freestanding::my_memcpy(__builtin_addressof(chunk), first, 8u);
						::std::uint_least64_t block{};
						if (!scan_swar_decimal_lanes(chunk - UINT64_C(0x3030303030303030), block))
						{
							break;
						}
						lo_val = lo_val * UINT64_C(100000000) + block;
						count += 8u;
						lo_count += 8u;
						if (is_frac)
						{
							places += 8u;
						}
						first += 8;
					}
#if defined(FAST_IO_ENABLE_ATOF_BT_DECFLOAT)
					while (last - first >= 2 && count <= 32u)
					{
						unsigned const d0{static_cast<unsigned>(static_cast<unsigned char>(first[0])) - static_cast<unsigned>(u8'0')};
						if (d0 > 9u)
						{
							return true;
						}
						unsigned const pair_val{::fast_io::details::big_table::shared_atoi_bt_tables.dec_pair[static_cast<::std::size_t>(d0) * 256u + static_cast<unsigned char>(first[1])]};
						if (pair_val > 99u)
						{
							lo_val = lo_val * 10u + d0;
							++count;
							++lo_count;
							if (is_frac)
							{
								++places;
							}
							++first;
							return true;
						}
						lo_val = lo_val * 100u + pair_val;
						count += 2u;
						lo_count += 2u;
						if (is_frac)
						{
							places += 2u;
						}
						first += 2;
					}
#endif
				}
			}
			for (; first != last && scan_decfloat_decimal_digit(*first, digit); ++first)
			{
				if (count == layout::precision)
				{
					return false;
				}
				lo_val = lo_val * 10u + digit;
				++count;
				++lo_count;
				if (is_frac)
				{
					++places;
				}
			}
		}
		return true;
	};

	if (!consume_run(false))
	{
		return nullptr;
	}
	if (first != last && *first == dot)
	{
		++first;
		if (!consume_run(true))
		{
			return nullptr;
		}
	}
	if (!count)
	{
		return nullptr;
	}
	::std::int_least64_t exponent{};
	if constexpr (flags.floating != format::fixed)
	{
		if (first != last && scan_hexfloat_caseless_equal<u8'e', u8'E'>(*first))
		{
			auto const result{scan_decfloat_exponent(first + 1u, last, exponent)};
			if (result.code != parse_code::ok)
			{
				return nullptr;
			}
			first = result.iter;
		}
		else if constexpr (flags.floating == format::scientific)
		{
			return nullptr;
		}
	}
	if (!allow_eof && first == last)
	{
		return nullptr;
	}
	auto const fractional_places{static_cast<int>(places)};
	if (exponent < layout::minimum_quantum + fractional_places ||
		layout::maximum_quantum + fractional_places < exponent)
	{
		return nullptr;
	}
	auto const quantum{static_cast<int>(exponent) - fractional_places};
	__uint128_t const coeff128{
		lo_count ? (static_cast<__uint128_t>(hi_val) * decimal_pow10_u64_table[lo_count] + lo_val)
				 : static_cast<__uint128_t>(hi_val)};
	auto const words{decimal_split_words(coeff128)};
	if constexpr (layout::encoding == decimal_encoding::bid)
	{
		out = decimal_encode_bid_finite<T>(words, quantum, negative);
	}
	else
	{
		out = decimal_encode_dpd128_finite<T>(words, quantum, negative);
	}
	return first;
}
#endif

template <decimal_interchange_value T>
inline constexpr bool decimal_scan_fast_finite{
	decimal_scan_small_finite<T>
#if defined(__SIZEOF_INT128__)
	|| (decimal_interchange_binding<T>::bits == 128u)
#endif
};

template <bool allow_eof = true, typename T, ::fast_io::manipulators::scalar_flags flags, ::std::integral Char>
	requires(decimal_scan_fast_finite<T>)
[[nodiscard]] inline constexpr Char const *decimal_scan_try_fast_finite(
	Char const *first, Char const *last, T &out) noexcept
{
	if constexpr (decimal_scan_small_finite<T>)
	{
		return decimal_scan_try_small_finite<allow_eof, T, flags>(first, last, out);
	}
#if defined(__SIZEOF_INT128__)
	else
	{
		return decimal_scan_try_128_finite<allow_eof, T, flags>(first, last, out);
	}
#endif
}

template <typename M>
struct decimal_scan_traits;

template <::fast_io::manipulators::scalar_flags options, decimal_interchange_value T>
struct decimal_scan_traits<::fast_io::manipulators::scalar_manip_t<options, T &>>
{
	using value_type = T;
	inline static constexpr auto flags{options};
	inline static constexpr bool precision{};
};
template <::fast_io::manipulators::scalar_flags options, decimal_interchange_value T>
struct decimal_scan_traits<::fast_io::manipulators::scalar_manip_precision_t<options, T &>>
{
	using value_type = T;
	inline static constexpr auto flags{options};
	inline static constexpr bool precision{true};
};

template <typename M>
concept decimal_scanner = requires { typename decimal_scan_traits<M>::value_type; };

template <decimal_scanner M>
using decimal_scanner_state = decimal_scan_state<decimal_interchange_binding<typename decimal_scan_traits<M>::value_type>::bits>;

template <decimal_scanner M>
inline constexpr ::std::size_t decimal_scan_precision(M value) noexcept
{
	if constexpr (decimal_scan_traits<M>::precision)
	{
		return value.precision;
	}
	else
	{
		return 0u;
	}
}

} // namespace fast_io::details

namespace fast_io
{

template <details::decimal_interchange_value T>
inline constexpr auto scan_alias_define(io_alias_t, T &out) noexcept
{
	return manipulators::scalar_manip_t<manipulators::floating_point_default_scalar_flags, T &>{out};
}

template <::std::integral Char, details::decimal_scanner M>
inline constexpr auto scan_context_type(io_reserve_type_t<Char, M>) noexcept
{
	return io_type_t<details::decimal_scanner_state<M>>{};
}

template <::std::integral Char, details::decimal_scanner M>
inline constexpr parse_result<Char const *> scan_context_define(io_reserve_type_t<Char, M>, details::decimal_scanner_state<M> &state,
																Char const *first, Char const *last, M value) noexcept
{
	using trait = details::decimal_scan_traits<M>;
	return details::decimal_scan_chunk<Char, typename trait::value_type, trait::flags, trait::precision>(state, first, last, value.reference, details::decimal_scan_precision(value));
}

template <::std::integral Char, details::decimal_scanner M>
inline constexpr parse_code scan_context_eof_define(io_reserve_type_t<Char, M>, details::decimal_scanner_state<M> &state, M value) noexcept
{
	using trait = details::decimal_scan_traits<M>;
	return details::decimal_scan_finish<typename trait::value_type, trait::flags, trait::precision>(state, value.reference, details::decimal_scan_precision(value));
}

/** @brief Commits a finite decimal field at a borrowed terminal boundary. */
template <::std::integral Char, details::decimal_scanner M>
	requires(!details::decimal_scan_traits<M>::precision &&
			 details::decimal_scan_fast_finite<typename details::decimal_scan_traits<M>::value_type>)
[[nodiscard]] inline constexpr Char const *scan_context_try_terminal_define(
	io_reserve_type_t<Char, M>, Char const *first, Char const *last, M value) noexcept
{
	return details::decimal_scan_try_fast_finite<true, typename details::decimal_scan_traits<M>::value_type,
												 details::decimal_scan_traits<M>::flags>(first, last, value.reference);
}

template <::std::integral Char, details::decimal_scanner M>
	requires(!details::decimal_scan_traits<M>::precision &&
			 details::decimal_scan_fast_finite<typename details::decimal_scan_traits<M>::value_type> &&
			 sizeof(Char) == 1u && details::is_ascii<Char>)
inline constexpr ::std::size_t scan_context_current_chunk_minimum_size(io_reserve_type_t<Char, M>) noexcept
{
	return 1u;
}

template <::std::integral Char, details::decimal_scanner M>
	requires(!details::decimal_scan_traits<M>::precision &&
			 details::decimal_scan_fast_finite<typename details::decimal_scan_traits<M>::value_type> &&
			 sizeof(Char) == 1u && details::is_ascii<Char>)
inline constexpr parse_result<Char const *> scan_context_current_chunk_define(
	io_reserve_type_t<Char, M>, Char const *first, Char const *last, M value) noexcept
{
	if (auto const next{details::decimal_scan_try_fast_finite<
			false, typename details::decimal_scan_traits<M>::value_type,
			details::decimal_scan_traits<M>::flags>(first, last, value.reference)}) [[likely]]
	{
		return {next, parse_code::ok};
	}
	return {first, parse_code::partial};
}

template <::std::integral Char, details::decimal_scanner M>
	requires(!details::decimal_scan_traits<M>::precision &&
			 details::decimal_scan_fast_finite<typename details::decimal_scan_traits<M>::value_type> &&
			 sizeof(Char) == 1u && details::is_ascii<Char>)
inline constexpr ::std::true_type scan_context_current_chunk_result_in_range(io_reserve_type_t<Char, M>) noexcept
{
	return {};
}

template <::std::integral Char, details::decimal_scanner M>
inline constexpr parse_result<Char const *> scan_contiguous_define(io_reserve_type_t<Char, M> tag, Char const *first,
																   Char const *last, M value) noexcept
{
	using traits = details::decimal_scan_traits<M>;
	if constexpr (!traits::precision && details::decimal_scan_fast_finite<typename traits::value_type>)
	{
		if (auto const next{details::decimal_scan_try_fast_finite<true, typename traits::value_type, traits::flags>(
				first, last, value.reference)}) [[likely]]
		{
			return {next, parse_code::ok};
		}
	}
	details::decimal_scanner_state<M> state{};
	auto result{scan_context_define(tag, state, first, last, value)};
	if (result.code == parse_code::partial)
	{
		result.code = scan_context_eof_define(tag, state, value);
	}
	return result;
}

namespace details
{

template <::fast_io::chars_format format,
		  ::fast_io::manipulators::floating_rounding rounding,
		  bool shortest_general = false,
		  decimal_interchange_value T,
		  ::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars_decimal_fixed(char_type *first, char_type *last, T value) noexcept
{
	constexpr auto flags{
		::fast_io::details::to_chars_floating_flags<format, shortest_general, rounding>()};
	::fast_io::manipulators::scalar_manip_t<flags, ::std::remove_cv_t<T>> const source{value};
	return ::fast_io::details::to_chars_floating_emit(first, last, source);
}

template <::fast_io::chars_format format,
		  ::fast_io::manipulators::floating_rounding rounding,
		  decimal_interchange_value T,
		  ::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars_decimal_precision_fixed(char_type *first, char_type *last, T value, ::std::size_t precision) noexcept
{
	constexpr auto flags{
		::fast_io::details::to_chars_floating_precision_flags<format, rounding>()};
	::fast_io::manipulators::scalar_manip_precision_t<flags, ::std::remove_cv_t<T>> const source{value, precision};
	return ::fast_io::details::to_chars_floating_emit(first, last, source);
}

template <::fast_io::chars_format format,
		  ::fast_io::manipulators::floating_rounding rounding,
		  decimal_interchange_value T,
		  ::fast_io::details::character char_type>
[[nodiscard]] inline constexpr ::fast_io::basic_from_chars_result<char_type>
from_chars_decimal_fixed(char_type const *first, char_type const *last, T &value) noexcept
{
	constexpr auto flags{
		::fast_io::details::from_chars_floating_flags<format, rounding>()};
	::std::remove_cv_t<T> temporary{};
	::fast_io::manipulators::scalar_manip_t<flags, ::std::remove_cv_t<T> &> manip{temporary};
	auto parsed{scan_contiguous_define(::fast_io::io_reserve_type<char_type, decltype(manip)>, first, last, manip)};
	if constexpr (format == ::fast_io::chars_format::general || format == ::fast_io::chars_format::hex)
	{
		if ((parsed.code == ::fast_io::parse_code::partial || parsed.code == ::fast_io::parse_code::invalid) &&
			::fast_io::details::from_chars_decimal_has_incomplete_exponent_suffix(first, last))
		{
			constexpr auto fixed_flags{
				::fast_io::details::from_chars_floating_flags<::fast_io::chars_format::fixed, rounding>()};
			::fast_io::manipulators::scalar_manip_t<fixed_flags, ::std::remove_cv_t<T> &> fixed_manip{temporary};
			parsed = scan_contiguous_define(
				::fast_io::io_reserve_type<char_type, decltype(fixed_manip)>, first, last, fixed_manip);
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

template <::fast_io::details::character char_type, details::decimal_printable M>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars(char_type *first, char_type *last, M value) noexcept
{
	return ::fast_io::details::to_chars_floating_emit(first, last, value);
}

template <
	::fast_io::manipulators::floating_rounding rounding =
		::fast_io::manipulators::floating_rounding::nearest_to_even,
	details::decimal_interchange_value T,
	::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars(char_type *first, char_type *last, T value) noexcept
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
		return ::fast_io::details::to_chars_decimal_fixed<::fast_io::chars_format::general, rounding, true>(
			first, last, value);
	}
}

template <
	::fast_io::manipulators::floating_rounding rounding =
		::fast_io::manipulators::floating_rounding::nearest_to_even,
	details::decimal_interchange_value T,
	::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars(char_type *first, char_type *last, T value, ::fast_io::chars_format format) noexcept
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
			return ::fast_io::details::to_chars_decimal_fixed<::fast_io::chars_format::general, rounding>(first, last, value);
		case ::fast_io::chars_format::scientific:
			return ::fast_io::details::to_chars_decimal_fixed<::fast_io::chars_format::scientific, rounding>(first, last, value);
		case ::fast_io::chars_format::fixed:
			return ::fast_io::details::to_chars_decimal_fixed<::fast_io::chars_format::fixed, rounding>(first, last, value);
		case ::fast_io::chars_format::hex:
			return ::fast_io::details::to_chars_decimal_fixed<::fast_io::chars_format::hex, rounding>(first, last, value);
		default:
			return {first, ::fast_io::charconv_errc::invalid_argument};
		}
	}
}

template <
	::fast_io::manipulators::floating_rounding rounding =
		::fast_io::manipulators::floating_rounding::nearest_to_even,
	details::decimal_interchange_value T,
	::fast_io::details::character char_type>
inline constexpr ::fast_io::basic_to_chars_result<char_type>
to_chars(char_type *first, char_type *last, T value, ::fast_io::chars_format format, int precision) noexcept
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
			return ::fast_io::details::to_chars_decimal_precision_fixed<::fast_io::chars_format::general, rounding>(first, last, value, uprec);
		case ::fast_io::chars_format::scientific:
			return ::fast_io::details::to_chars_decimal_precision_fixed<::fast_io::chars_format::scientific, rounding>(first, last, value, uprec);
		case ::fast_io::chars_format::fixed:
			return ::fast_io::details::to_chars_decimal_precision_fixed<::fast_io::chars_format::fixed, rounding>(first, last, value, uprec);
		case ::fast_io::chars_format::hex:
			return ::fast_io::details::to_chars_decimal_precision_fixed<::fast_io::chars_format::hex, rounding>(first, last, value, uprec);
		default:
			return {first, ::fast_io::charconv_errc::invalid_argument};
		}
	}
}

template <
	::fast_io::manipulators::floating_rounding rounding =
		::fast_io::manipulators::floating_rounding::nearest_to_even,
	details::decimal_interchange_value T,
	::fast_io::details::character char_type>
[[nodiscard]] inline constexpr ::fast_io::basic_from_chars_result<char_type>
from_chars(char_type const *first, char_type const *last, T &value,
		   ::fast_io::chars_format format = ::fast_io::chars_format::general) noexcept
{
	switch (format)
	{
	case ::fast_io::chars_format::general:
		return ::fast_io::details::from_chars_decimal_fixed<::fast_io::chars_format::general, rounding>(first, last, value);
	case ::fast_io::chars_format::scientific:
		return ::fast_io::details::from_chars_decimal_fixed<::fast_io::chars_format::scientific, rounding>(first, last, value);
	case ::fast_io::chars_format::fixed:
		return ::fast_io::details::from_chars_decimal_fixed<::fast_io::chars_format::fixed, rounding>(first, last, value);
	case ::fast_io::chars_format::hex:
		return ::fast_io::details::from_chars_decimal_fixed<::fast_io::chars_format::hex, rounding>(first, last, value);
	default:
		return {first, ::fast_io::charconv_errc::invalid_argument};
	}
}

} // namespace fast_io
