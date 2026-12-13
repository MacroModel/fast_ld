#pragma once

/*
Referenced from
https://github.com/sunfishcode/wasm-reference-manual/blob/master/WebAssembly.md#primitive-encoding-types
*/

namespace fast_io
{

namespace manipulators
{

/// @brief Serializes a floating value in WebAssembly's little-endian IEC 60559 binary form.
/// @details The output is the raw 32/64/etc. representation selected by `T`, not a textual floating spelling.
template <::std::floating_point T>
inline constexpr auto wasm_float_put(T t)
{
	return ::fast_io::manipulators::iec559_le_put(t);
}

/// @brief Deserializes a WebAssembly little-endian IEC 60559 floating value into `t`.
/// @details Exactly the destination representation width is consumed as binary bytes.
template <::std::floating_point T>
inline constexpr auto wasm_float_get(T &t)
{
	return ::fast_io::manipulators::iec559_le_get(t);
}

/// @brief Serializes an integer using WebAssembly signed/unsigned variable-integer encoding.
/// @details This delegates to signed or unsigned LEB128 according to `T` and emits binary continuation bytes.
template <::fast_io::details::my_integral T>
inline constexpr auto wasm_varint_put(T t)
{
	return ::fast_io::manipulators::leb128_put(t);
}

/// @brief Deserializes a WebAssembly variable integer into `t`.
/// @details Destination signedness selects signed versus unsigned LEB128 decoding.
template <::fast_io::details::my_integral T>
inline constexpr auto wasm_varint_get(T &t)
{
	return ::fast_io::manipulators::leb128_get(t);
}

/// @brief Serializes an integer as WebAssembly's fixed 32-bit little-endian field.
/// @details Exactly four binary bytes are emitted; out-of-range narrowing follows `le_put<32>` validation.
template <::fast_io::details::my_integral T>
inline constexpr auto wasm_uint32_put(T t)
{
	return ::fast_io::manipulators::le_put<32>(t);
}

/// @brief Deserializes a WebAssembly fixed 32-bit little-endian field into `t`.
/// @details Exactly four bytes are consumed and no textual integer grammar is involved.
template <::fast_io::details::my_integral T>
inline constexpr auto wasm_uint32_get(T &t)
{
	return ::fast_io::manipulators::le_get<32>(t);
}

/// @brief Serializes an integer as WebAssembly's fixed 64-bit little-endian field.
/// @details Exactly eight binary bytes are emitted; range handling follows `le_put<64>`.
template <::fast_io::details::my_integral T>
inline constexpr auto wasm_uint64_put(T t)
{
	return ::fast_io::manipulators::le_put<64>(t);
}

/// @brief Deserializes a WebAssembly fixed 64-bit little-endian field into `t`.
/// @details Exactly eight bytes are consumed as binary data.
template <::fast_io::details::my_integral T>
inline constexpr auto wasm_uint64_get(T &t)
{
	return ::fast_io::manipulators::le_get<64>(t);
}

/// @brief Carrier for canonical 5-byte padded WebAssembly 32-bit LEB128 relocation immediates (`80 80 80 80 00`).
template <typename value_type>
struct basic_wasm_padded_varint32_put
{
	using manip_tag = manip_tag_t;
	value_type value;
};

/// @brief Serializes a 32-bit signed or unsigned integer into WebAssembly's canonical fixed 5-byte padded LEB128 form.
template <::fast_io::details::my_integral T>
	requires(sizeof(T) <= 4u)
inline constexpr auto wasm_padded_varint32_put(T t) noexcept
{
	if constexpr (::fast_io::details::my_unsigned_integral<T>)
	{
		return basic_wasm_padded_varint32_put<::std::uint_least32_t>{static_cast<::std::uint_least32_t>(t)};
	}
	else
	{
		return basic_wasm_padded_varint32_put<::std::int_least32_t>{static_cast<::std::int_least32_t>(t)};
	}
}

} // namespace manipulators

template <::std::integral char_type, typename T>
inline constexpr ::std::size_t
print_reserve_size(io_reserve_type_t<char_type, ::fast_io::manipulators::basic_wasm_padded_varint32_put<T>>) noexcept
{
	return 5u;
}

template <::std::integral char_type, typename T>
inline constexpr char_type *
print_reserve_define(io_reserve_type_t<char_type, ::fast_io::manipulators::basic_wasm_padded_varint32_put<T>>,
					 char_type *iter,
					 ::fast_io::manipulators::basic_wasm_padded_varint32_put<T> v) noexcept
{
	using unsigned_char_type = ::std::make_unsigned_t<char_type>;
#if defined(__BMI2__) && !defined(__znver1) && !defined(__znver2) && \
	(((defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)) || (defined(_MSC_VER) && defined(_M_X64)))
	if constexpr (sizeof(char_type) == 1u)
	{
		if (!__builtin_is_constant_evaluated())
		{
			::std::uint_least64_t const raw_u{static_cast<::std::uint_least32_t>(v.value)};
#if defined(__GNUC__) || defined(__clang__)
			::std::uint_least64_t w{__builtin_ia32_pdep_di(raw_u, 0x0F7F7F7F7FULL) | 0x0080808080ULL};
#else
			::std::uint_least64_t w{_pdep_u64(raw_u, 0x0F7F7F7F7FULL) | 0x0080808080ULL};
#endif
			if constexpr (::fast_io::details::my_signed_integral<T>)
			{
				if (v.value < 0)
				{
					w |= (0x70ULL << 32u);
				}
			}
			__builtin_memcpy(iter, __builtin_addressof(w), 4u);
			iter[4] = static_cast<char_type>(static_cast<unsigned_char_type>((w >> 32u) & 0x7Fu));
			return iter + 5;
		}
	}
#endif
	::std::uint_least32_t const u{static_cast<::std::uint_least32_t>(v.value)};
	iter[0] = static_cast<char_type>(static_cast<unsigned_char_type>((u & 0x7Fu) | 0x80u));
	iter[1] = static_cast<char_type>(static_cast<unsigned_char_type>(((u >> 7u) & 0x7Fu) | 0x80u));
	iter[2] = static_cast<char_type>(static_cast<unsigned_char_type>(((u >> 14u) & 0x7Fu) | 0x80u));
	iter[3] = static_cast<char_type>(static_cast<unsigned_char_type>(((u >> 21u) & 0x7Fu) | 0x80u));
	if constexpr (::fast_io::details::my_signed_integral<T>)
	{
		iter[4] = static_cast<char_type>(static_cast<unsigned_char_type>((static_cast<::std::uint_least32_t>(v.value >> 28)) & 0x7Fu));
	}
	else
	{
		iter[4] = static_cast<char_type>(static_cast<unsigned_char_type>((u >> 28u) & 0x0Fu));
	}
	return iter + 5;
}

} // namespace fast_io
