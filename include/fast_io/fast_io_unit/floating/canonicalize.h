#pragma once

namespace fast_io
{

/*
IEEE 754-2019 §5.5.2 Canonicalization for Native Binary, x87/m68k Extended, and IBM Double-Double
=================================================================================================
- Native IEC 60559 binary formats (`_Float16`, `__bf16`, `float`, `double`, `_Float32`, `_Float64`,
  `__float128`, `_Float128`, IEEE `long double`):
  Finite and infinite values (including `-0.0`) are already canonical; any signaling or quiet NaN
  with payload/sign is mapped to the canonical positive quiet NaN (`exp = all-1s`, `frac = 2^(p-2)`).
  Narrow proxy formats (`__bf16`) operate strictly on integer bit representations so signaling NaNs
  never fault or quiet through hardware registers.
- x87 80-bit (`long double`, `__float80`) and Motorola 68881 96-bit (`long double`):
  Applies `Theorem X87-Canonicalize` (`decode_binary80_fields`) to map pseudo-zero, pseudo-denormal,
  unnormal, and pseudo-infinity/NaN to canonical IEEE/extended bit patterns and zeroes trailing
  storage padding bytes.
- PowerPC `ibm128` (`double-double` `long double`):
  Enforces the canonical non-overlapping pair invariant `|lo| <= 0.5 * ulp(hi)` via exact Dekker
  Fast2Sum (`s = hi + lo`, `e = (hi - s) + lo`) with canonical `+0.0` low limb when `e == 0` or
  `!isfinite(hi)`.
*/
template <details::my_floating_point T>
[[nodiscard]] inline constexpr ::std::remove_cv_t<T>
canonicalize_floating(T const &value) noexcept
{
	using clean_type = ::std::remove_cv_t<T>;
	if constexpr (details::fp_floating_point_is_ibm_double_double<clean_type>)
	{
		struct pair_type
		{
			double hi;
			double lo;
		};
		auto pair{::fast_io::bit_cast<pair_type>(value)};
		auto const hi_bits{::fast_io::bit_cast<::std::uint_least64_t>(pair.hi)};
		auto const lo_bits{::fast_io::bit_cast<::std::uint_least64_t>(pair.lo)};
		if (((hi_bits >> 52u) & 0x7ffu) == 0x7ffu)
		{
			if ((hi_bits & ((UINT64_C(1) << 52u) - 1u)) != 0u)
			{
				pair.hi = ::fast_io::bit_cast<double>(UINT64_C(0x7ff8000000000000));
			}
			pair.lo = 0.0;
			return ::fast_io::bit_cast<clean_type>(pair);
		}
		if (((lo_bits >> 52u) & 0x7ffu) == 0x7ffu)
		{
			pair.hi = ::fast_io::bit_cast<double>(UINT64_C(0x7ff8000000000000));
			pair.lo = 0.0;
			return ::fast_io::bit_cast<clean_type>(pair);
		}
		if ((hi_bits & UINT64_C(0x7fffffffffffffff)) == 0u &&
			(lo_bits & UINT64_C(0x7fffffffffffffff)) == 0u)
		{
			pair.lo = 0.0;
			return ::fast_io::bit_cast<clean_type>(pair);
		}
		double const s{pair.hi + pair.lo};
		auto const s_bits{::fast_io::bit_cast<::std::uint_least64_t>(s)};
		if (((s_bits >> 52u) & 0x7ffu) == 0x7ffu)
		{
			pair.hi = s;
			pair.lo = 0.0;
			return ::fast_io::bit_cast<clean_type>(pair);
		}
		double e{(pair.hi - s) + pair.lo};
		if ((::fast_io::bit_cast<::std::uint_least64_t>(e) & UINT64_C(0x7fffffffffffffff)) == 0u)
		{
			e = 0.0;
		}
		pair.hi = s;
		pair.lo = e;
		return ::fast_io::bit_cast<clean_type>(pair);
	}
	else
	{
		using trait = details::iec559_traits<clean_type>;
		using mantissa_type = typename trait::mantissa_type;
		constexpr auto exponent_mask{static_cast<::std::uint_least32_t>(
			(static_cast<mantissa_type>(1u) << trait::ebits) - 1u)};
		auto fields{[&]() constexpr noexcept {
			if constexpr (details::native_floating_requires_integer_capture<clean_type>)
			{
				return details::compiler_constant_floating_capture_fields<clean_type>(value);
			}
			else
			{
				return details::get_punned_result(value);
			}
		}()};
		if (fields.exponent == exponent_mask && fields.mantissa != 0u)
		{
			fields.mantissa = static_cast<mantissa_type>(1u) << (trait::mbits - 1u);
			fields.sign = false;
		}
#if defined(__SIZEOF_FLOAT80__) ||                              \
	(defined(__LDBL_MANT_DIG__) && defined(__LDBL_MAX_EXP__) && \
	 __LDBL_MANT_DIG__ == 64 && __LDBL_MAX_EXP__ == 16384)
		if constexpr (details::fp_floating_point_is_float80<clean_type> &&
					  ::std::endian::native == ::std::endian::little)
		{
			using storage_type = details::float80_storage<
				sizeof(clean_type) - sizeof(::std::uint_least64_t) -
				sizeof(::std::uint_least16_t)>;
			storage_type storage{};
			storage.mantissa = static_cast<::std::uint_least64_t>(fields.mantissa) |
							   (fields.exponent != 0u ? (UINT64_C(1) << 63u) : UINT64_C(0));
			storage.exponent = static_cast<::std::uint_least16_t>(
				fields.exponent | (static_cast<::std::uint_least32_t>(fields.sign) << 15u));
			if (::std::is_constant_evaluated())
			{
				return ::fast_io::bit_cast<clean_type>(storage);
			}
			else
			{
				clean_type out{};
				__builtin_memcpy(__builtin_addressof(out), __builtin_addressof(storage), sizeof(clean_type));
				return out;
			}
		}
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
		else if constexpr (details::fp_floating_point_is_float80<clean_type> &&
						   sizeof(clean_type) == 12u)
		{
			details::m68k_float80_storage storage{};
			storage.mantissa = static_cast<::std::uint_least64_t>(fields.mantissa) |
							   (fields.exponent != 0u ? (UINT64_C(1) << 63u) : UINT64_C(0));
			storage.exponent = static_cast<::std::uint_least16_t>(
				fields.exponent | (static_cast<::std::uint_least32_t>(fields.sign) << 15u));
			return ::fast_io::bit_cast<clean_type>(storage);
		}
#endif
		else
#endif
		{
			auto const bits{static_cast<mantissa_type>(
				fields.mantissa |
				(static_cast<mantissa_type>(fields.exponent) << trait::mbits) |
				(static_cast<mantissa_type>(static_cast<bool>(fields.sign))
				 << (trait::mbits + trait::ebits)))};
			return ::fast_io::bit_cast<clean_type>(bits);
		}
	}
}

} // namespace fast_io
