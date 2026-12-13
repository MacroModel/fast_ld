#pragma once

namespace fast_io
{

namespace manipulators
{

/// @brief Hidden carrier for signed or unsigned LEB128 serialization and deserialization.
/// @details A value payload denotes output; a pointer payload denotes an input destination. Signedness of the integral
///          type selects signed versus unsigned LEB128 semantics.
template <typename value_type>
struct basic_leb128_get_put
{
	using manip_tag = manip_tag_t;
#ifndef __INTELLISENSE__
#if __has_cpp_attribute(msvc::no_unique_address)
	[[msvc::no_unique_address]]
#elif __has_cpp_attribute(no_unique_address)
	[[no_unique_address]]
#endif
#endif
	value_type reference;
};

/// @brief Serializes an integer using signed or unsigned LEB128 according to its type.
/// @details Output is variable-length base-128 binary with continuation bits. Signed inputs use sign-preserving LEB128;
///          unsigned inputs use unsigned LEB128. This is binary output, not decimal text.
template <::fast_io::details::my_integral T>
inline constexpr auto leb128_put(T t) noexcept
{
	if constexpr (::fast_io::details::my_unsigned_integral<T>)
	{
		if constexpr (sizeof(T) <= sizeof(unsigned))
		{
			return ::fast_io::manipulators::basic_leb128_get_put<unsigned>{static_cast<unsigned>(t)};
		}
		else if constexpr (sizeof(T) <= sizeof(::std::size_t))
		{
			return ::fast_io::manipulators::basic_leb128_get_put<::std::size_t>{static_cast<::std::size_t>(t)};
		}
		else
		{
			return ::fast_io::manipulators::basic_leb128_get_put<::std::remove_cvref_t<T>>{t};
		}
	}
	else
	{
		if constexpr (sizeof(T) <= sizeof(int))
		{
			return ::fast_io::manipulators::basic_leb128_get_put<int>{static_cast<int>(t)};
		}
		else if constexpr (sizeof(T) <= sizeof(::std::ptrdiff_t))
		{
			return ::fast_io::manipulators::basic_leb128_get_put<::std::ptrdiff_t>{static_cast<::std::ptrdiff_t>(t)};
		}
		else
		{
			return ::fast_io::manipulators::basic_leb128_get_put<::std::remove_cvref_t<T>>{t};
		}
	}
}

/// @brief Deserializes one signed or unsigned LEB128 integer into `t`.
/// @details Construction only binds the destination. Its signedness selects the decoding variant. During a buffered
///          scan the context retains the bit offset and accumulates completed fragments in the borrowed integer. A
///          partial or failed scan can therefore modify the destination. Use the decoded value after successful scan.
template <::fast_io::details::my_integral T>
inline constexpr auto leb128_get(T &t) noexcept
{
	return basic_leb128_get_put<T *>{__builtin_addressof(t)};
}

} // namespace manipulators

namespace details
{

template <::fast_io::details::my_integral T>
inline constexpr ::std::size_t print_reserve_size_leb128_length() noexcept
{
	constexpr ::std::size_t digits{::std::numeric_limits<char unsigned>::digits * sizeof(T)};
	constexpr ::std::size_t seven{7};
	constexpr ::std::size_t digitsdiv7{digits / seven};
	constexpr bool notsevenmul{(digits % seven) != 0};
	constexpr ::std::size_t urret{notsevenmul + digitsdiv7};
	return urret;
}

template <::fast_io::details::my_integral T>
inline constexpr ::std::size_t leb128_length_val{print_reserve_size_leb128_length<T>()};

} // namespace details

/// @feature concept:runtime_precise_size
template <::std::integral char_type, ::fast_io::details::my_integral T>
inline constexpr ::std::size_t
print_reserve_size(io_reserve_type_t<char_type, ::fast_io::manipulators::basic_leb128_get_put<T>>) noexcept
{
	return ::fast_io::details::leb128_length_val<T>;
}

namespace details
{

template <::std::integral char_type, ::fast_io::details::my_integral T>
inline constexpr char_type *pr_rsv_leb128_impl(char_type *iter, T value) noexcept
{
	using unsigned_char_type = ::std::make_unsigned_t<char_type>;
	if constexpr (::fast_io::details::my_unsigned_integral<T> && sizeof(char_type) == 1u)
	{
		if (!__builtin_is_constant_evaluated())
		{
			if (value < static_cast<T>(0x80u)) [[likely]]
			{
				*iter = static_cast<char_type>(static_cast<unsigned_char_type>(value));
				return iter + 1;
			}
			if (value < static_cast<T>(0x4000u)) [[likely]]
			{
				iter[0] = static_cast<char_type>(static_cast<unsigned_char_type>((value & 0x7fu) | 0x80u));
				iter[1] = static_cast<char_type>(static_cast<unsigned_char_type>(value >> 7));
				return iter + 2;
			}
#if defined(__BMI2__) && !defined(__znver1) && !defined(__znver2) && \
	(((defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)) || (defined(_MSC_VER) && defined(_M_X64)))
			if constexpr (sizeof(T) <= sizeof(::std::uint_least64_t))
			{
				::std::uint_least64_t const u64{static_cast<::std::uint_least64_t>(value)};
				if (u64 < (1ULL << 56u)) [[likely]]
				{
#if defined(__GNUC__) || defined(__clang__)
					unsigned const bits{64u - static_cast<unsigned>(__builtin_clzll(u64))};
					unsigned const nbytes{(bits + 6u) / 7u};
					::std::uint_least64_t w{__builtin_ia32_pdep_di(u64, 0x7F7F7F7F7F7F7F7FULL)};
#else
					unsigned long idx{};
					_BitScanReverse64(__builtin_addressof(idx), u64);
					unsigned const nbytes{(static_cast<unsigned>(idx) + 7u) / 7u};
					::std::uint_least64_t w{_pdep_u64(u64, 0x7F7F7F7F7F7F7F7FULL)};
#endif
					w |= (0x0080808080808080ULL >> ((8u - nbytes) * 8u));
					for (unsigned k{}; k != nbytes; ++k)
					{
						iter[k] = static_cast<char_type>(static_cast<unsigned_char_type>((w >> (k * 8u)) & 0xFFu));
					}
					return iter + nbytes;
				}
			}
#else
			// Portable zero-loop fast paths for 3-byte & 4-byte ULEB128 (SSE2/SSE4/AArch64/RISC-V/Zen1-2/i686/Wasm):
			if constexpr (::std::numeric_limits<T>::digits >= 21)
			{
				if (value < static_cast<T>(0x200000u)) [[likely]]
				{
					iter[0] = static_cast<char_type>(static_cast<unsigned_char_type>((value & 0x7fu) | 0x80u));
					iter[1] = static_cast<char_type>(static_cast<unsigned_char_type>(((value >> 7) & 0x7fu) | 0x80u));
					iter[2] = static_cast<char_type>(static_cast<unsigned_char_type>(value >> 14));
					return iter + 3;
				}
			}
			if constexpr (::std::numeric_limits<T>::digits >= 28)
			{
				if (value < static_cast<T>(0x10000000u)) [[likely]]
				{
					iter[0] = static_cast<char_type>(static_cast<unsigned_char_type>((value & 0x7fu) | 0x80u));
					iter[1] = static_cast<char_type>(static_cast<unsigned_char_type>(((value >> 7) & 0x7fu) | 0x80u));
					iter[2] = static_cast<char_type>(static_cast<unsigned_char_type>(((value >> 14) & 0x7fu) | 0x80u));
					iter[3] = static_cast<char_type>(static_cast<unsigned_char_type>(value >> 21));
					return iter + 4;
				}
			}
#endif
		}
	}
	for (;; ++iter)
	{
		unsigned_char_type temp{static_cast<unsigned_char_type>(value & 0x7f)};
		value >>= 7;
		if constexpr (::fast_io::details::my_unsigned_integral<T>)
		{
			if (!value)
			{
				*iter = static_cast<char_type>(temp);
				return ++iter;
			}
		}
		else
		{
			bool iszero{!value};
			if (iszero | (value == -1))
			{
				bool const m{(temp & 0x40) != 0};
				if (iszero != m)
				{
					*iter = static_cast<char_type>(temp);
					return ++iter;
				}
			}
		}
		*iter = static_cast<char_type>(static_cast<unsigned_char_type>(temp | 0x80));
	}
}

} // namespace details

template <::std::integral char_type, ::fast_io::details::my_integral T>
inline constexpr char_type *
print_reserve_define(io_reserve_type_t<char_type, ::fast_io::manipulators::basic_leb128_get_put<T>>, char_type *iter,
					 ::fast_io::manipulators::basic_leb128_get_put<T> v) noexcept
{
	return ::fast_io::details::pr_rsv_leb128_impl(iter, v.reference);
}

struct leb128_scan_state_t
{
	::std::size_t group_count{};
};

template <::std::integral char_type, typename I>
inline constexpr io_type_t<leb128_scan_state_t>
scan_context_type(io_reserve_type_t<char_type, manipulators::basic_leb128_get_put<I>>) noexcept
{
	return {};
}

namespace details
{
template <::std::integral char_type, ::fast_io::details::my_integral I>
inline constexpr parse_result<char_type const *>
scn_ctx_define_leb128_impl(::std::size_t &group_count, char_type const *begin, char_type const *end, I &t) noexcept
{
	using unsigned_char_type = ::std::make_unsigned_t<char_type>;
	using U = ::fast_io::details::my_make_unsigned_t<I>;
	constexpr auto digits{::std::numeric_limits<U>::digits};
	constexpr auto remains{digits % 7};
	U tmp{};
	::std::size_t cnt{group_count};
	if (cnt == 0)
	{
		t = 0;
	}
	for (; begin != end; cnt += 7)
	{
		if constexpr (8 < ::std::numeric_limits<unsigned_char_type>::digits)
		{
			constexpr unsigned_char_type digits256{static_cast<unsigned_char_type>(256)};
			if (digits256 <= static_cast<unsigned_char_type>(*begin))
			{
				return {begin, parse_code::invalid};
			}
		}
		bool sign = static_cast<unsigned_char_type>(*begin) & 0x80;
		::std::uint_fast8_t byte{static_cast<::std::uint_fast8_t>(static_cast<unsigned_char_type>(*begin) & 0x7f)};
		++begin;
		if constexpr (::fast_io::details::my_signed_integral<I>)
		{
			constexpr auto lower_limit{remains ? 1u << (remains - 1) : 0};
			constexpr auto upper_limit{remains ? (0xffu << (remains - 1)) & 0x7f : 0x7f};
			if (cnt > digits - 7 && (cnt > digits || (byte >= lower_limit && byte < upper_limit))) [[unlikely]]
			{
				return {begin, parse_code::overflow};
			}
		}
		else
		{
			if (cnt > digits - 7 && (cnt > digits || byte >= (1u << remains))) [[unlikely]]
			{
				return {begin, parse_code::overflow};
			}
		}
		tmp |= static_cast<U>(byte) << cnt;
		if (!sign)
		{
			if constexpr (::fast_io::details::my_signed_integral<I>)
			{
				if (byte & 0x40 && cnt < digits - 7)
				{
					tmp |= static_cast<U>(-1) << (cnt + 7);
				}
			}
			t |= tmp;
			return {begin, parse_code::ok};
		}
	}
	t |= tmp;
	group_count = cnt;
	return {begin, parse_code::partial};
}

template <::std::integral char_type, ::fast_io::details::my_integral I>
inline constexpr parse_result<char_type const *> scn_cnt_define_leb128_impl(char_type const *begin,
																			char_type const *end, I &t) noexcept
{
	using unsigned_char_type = ::std::make_unsigned_t<char_type>;
	using U = ::fast_io::details::my_make_unsigned_t<I>;
	constexpr auto digits{::std::numeric_limits<U>::digits};
	constexpr auto remains{digits % 7};
	if constexpr (sizeof(char_type) == 1u && ::std::numeric_limits<unsigned_char_type>::digits == 8)
	{
		if (!__builtin_is_constant_evaluated())
		{
			if (begin == end) [[unlikely]]
			{
				return {begin, parse_code::invalid};
			}
			unsigned_char_type const b0{static_cast<unsigned_char_type>(*begin)};
			if ((b0 & 0x80u) == 0u) [[likely]]
			{
				if constexpr (::fast_io::details::my_signed_integral<I>)
				{
					U v{static_cast<U>(b0)};
					if ((b0 & 0x40u) != 0u && digits > 7)
					{
						v |= (static_cast<U>(-1) << 7u);
					}
					t = static_cast<I>(v);
				}
				else
				{
					t = static_cast<I>(b0);
				}
				return {begin + 1, parse_code::ok};
			}
			if constexpr (::fast_io::details::my_unsigned_integral<I> && digits >= 14)
			{
				::std::size_t const rem{static_cast<::std::size_t>(end - begin)};
				if (rem >= 2u) [[likely]]
				{
					unsigned_char_type const b1{static_cast<unsigned_char_type>(begin[1])};
					if ((b1 & 0x80u) == 0u) [[likely]]
					{
						t = static_cast<I>(static_cast<U>(b0 & 0x7Fu) | (static_cast<U>(b1) << 7u));
						return {begin + 2, parse_code::ok};
					}
#if defined(__BMI2__) && !defined(__znver1) && !defined(__znver2) && \
	(((defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)) || (defined(_MSC_VER) && defined(_M_X64)))
					if constexpr (digits == 32 || digits == 64)
					{
						constexpr unsigned max_safe_bmi2_bytes{digits == 64 ? 8u : 4u};
						if (rem >= 8u) [[likely]]
						{
							::std::uint_least64_t w{};
							__builtin_memcpy(__builtin_addressof(w), begin, 8u);
							::std::uint_least64_t const stops{~w & 0x8080808080808080ULL};
							if (stops != 0ULL) [[likely]]
							{
#if defined(__GNUC__) || defined(__clang__)
								unsigned const stop_bit{static_cast<unsigned>(__builtin_ctzll(stops))};
#else
								unsigned long stop_idx{};
								_BitScanForward64(__builtin_addressof(stop_idx), stops);
								unsigned const stop_bit{static_cast<unsigned>(stop_idx)};
#endif
								unsigned const nbytes{(stop_bit >> 3u) + 1u};
								if (nbytes <= max_safe_bmi2_bytes) [[likely]]
								{
									::std::uint_least64_t const mask{0x7F7F7F7F7F7F7F7FULL >> ((8u - nbytes) * 8u)};
#if defined(__GNUC__) || defined(__clang__)
									t = static_cast<I>(__builtin_ia32_pext_di(w, mask));
#else
									t = static_cast<I>(_pext_u64(w, mask));
#endif
									return {begin + nbytes, parse_code::ok};
								}
							}
						}
					}
#else
					if constexpr (digits >= 21)
					{
						if (rem >= 3u) [[likely]]
						{
							unsigned_char_type const b2{static_cast<unsigned_char_type>(begin[2])};
							if ((b2 & 0x80u) == 0u) [[likely]]
							{
								t = static_cast<I>(
									static_cast<U>(b0 & 0x7Fu) |
									(static_cast<U>(b1 & 0x7Fu) << 7u) |
									(static_cast<U>(b2) << 14u));
								return {begin + 3, parse_code::ok};
							}
							if constexpr (digits >= 28)
							{
								if (rem >= 4u) [[likely]]
								{
									unsigned_char_type const b3{static_cast<unsigned_char_type>(begin[3])};
									if ((b3 & 0x80u) == 0u) [[likely]]
									{
										t = static_cast<I>(
											static_cast<U>(b0 & 0x7Fu) |
											(static_cast<U>(b1 & 0x7Fu) << 7u) |
											(static_cast<U>(b2 & 0x7Fu) << 14u) |
											(static_cast<U>(b3) << 21u));
										return {begin + 4, parse_code::ok};
									}
								}
							}
						}
					}
#endif
				}
			}
		}
	}
	U tmp{};
	::std::size_t cnt{};
	t = 0;
	for (; begin != end; cnt += 7)
	{
		if constexpr (8 < ::std::numeric_limits<unsigned_char_type>::digits)
		{
			constexpr unsigned_char_type digits256{static_cast<unsigned_char_type>(256)};
			if (digits256 <= static_cast<unsigned_char_type>(*begin))
			{
				return {begin, parse_code::invalid};
			}
		}
		bool sign = static_cast<unsigned_char_type>(*begin) & 0x80;
		::std::uint_fast8_t byte{static_cast<::std::uint_fast8_t>(static_cast<unsigned_char_type>(*begin) & 0x7f)};
		++begin;
		if constexpr (::fast_io::details::my_signed_integral<I>)
		{
			constexpr auto lower_limit{remains ? 1u << (remains - 1) : 0};
			constexpr auto upper_limit{remains ? (0xffu << (remains - 1)) & 0x7f : 0x7f};
			if (cnt > digits - 7 && (cnt > digits || (byte >= lower_limit && byte < upper_limit))) [[unlikely]]
			{
				return {begin, parse_code::overflow};
			}
		}
		else
		{
			if (cnt > digits - 7 && (cnt > digits || byte >= (1u << remains))) [[unlikely]]
			{
				return {begin, parse_code::overflow};
			}
		}
		tmp |= static_cast<U>(byte) << cnt;
		if (!sign)
		{
			if constexpr (::fast_io::details::my_signed_integral<I>)
			{
				if (byte & 0x40 && cnt < digits - 7)
				{
					tmp |= static_cast<U>(-1) << (cnt + 7);
				}
			}
			t |= tmp;
			return {begin, parse_code::ok};
		}
	}
	return {begin, parse_code::invalid};
}

} // namespace details

template <::std::integral char_type, ::fast_io::details::my_integral I>
inline constexpr parse_result<char_type const *>
scan_context_define(io_reserve_type_t<char_type, manipulators::basic_leb128_get_put<I *>>, leb128_scan_state_t &state,
					char_type const *begin, char_type const *end, manipulators::basic_leb128_get_put<I *> t) noexcept
{
	return ::fast_io::details::scn_ctx_define_leb128_impl(state.group_count, begin, end, *t.reference);
}

template <::std::integral char_type, ::fast_io::details::my_integral I>
inline constexpr parse_code
scan_context_eof_define(io_reserve_type_t<char_type, manipulators::basic_leb128_get_put<I *>>, leb128_scan_state_t &,
						manipulators::basic_leb128_get_put<I *>) noexcept
{
	return parse_code::end_of_file;
}

template <::std::integral char_type, ::fast_io::details::my_integral I>
inline constexpr parse_result<char_type const *>
scan_contiguous_define(io_reserve_type_t<char_type, manipulators::basic_leb128_get_put<I *>>, char_type const *begin,
					   char_type const *end, manipulators::basic_leb128_get_put<I *> t) noexcept
{
	return ::fast_io::details::scn_cnt_define_leb128_impl(begin, end, *t.reference);
}

} // namespace fast_io
