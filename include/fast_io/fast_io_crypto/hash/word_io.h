#pragma once

namespace fast_io::details
{

/** @brief Loads one little-endian hash word from byte-aligned storage. */
template <::std::unsigned_integral Word>
inline constexpr Word crypto_load_le(::std::byte const *first) noexcept
{
	static_assert(CHAR_BIT == 8);
	Word result;
	::fast_io::freestanding::type_punning_from_bytes(first, result);
#if defined(__mips_msa) && defined(__MIPSEB__) && defined(__GNUC__) && !defined(__clang__)
	// GCC can reorder the bytes of adjacent scalar loads when vectorizing for big-endian MSA.
	if (!::std::is_constant_evaluated()) { __asm__("" : "+r"(result)); }
#endif
	return ::fast_io::little_endian(result);
}

/** @brief Gives one native word the byte representation used on the wire. */
template <::std::unsigned_integral Word>
inline constexpr Word crypto_wire_word(Word value) noexcept
{
	auto wire{::fast_io::little_endian(value)};
#if defined(__mips_msa) && defined(__MIPSEB__) && defined(__GNUC__) && !defined(__clang__)
	// Preserve scalar byte ordering at the store boundary while leaving explicit SIMD rounds available.
	if (!::std::is_constant_evaluated()) { __asm__("" : "+r"(wire)); }
#endif
	return wire;
}

/** @brief Writes the little-endian representation of one hash word to byte-aligned storage. */
template <::std::unsigned_integral Word>
inline constexpr void crypto_store_le(::std::byte *first, Word value) noexcept
{
	::fast_io::freestanding::type_punning_to_bytes(crypto_wire_word(value), first);
}

/** @brief Copies hash input without typed aliasing or an alignment precondition. */
inline constexpr void crypto_copy_bytes(::std::byte *dest, ::std::byte const *source, ::std::size_t n) noexcept
{
	if (n != 0)
	{
		::fast_io::freestanding::nonoverlapped_bytes_copy_n(source, n, dest);
	}
}

/** @brief Writes a little-endian byte range of a native-word state. */
template <::std::unsigned_integral Word>
inline constexpr void crypto_extract_le(Word const *state, ::std::size_t offset,
	::std::byte *out, ::std::size_t size) noexcept
{
	constexpr ::std::size_t width{sizeof(Word)};
	if constexpr (::std::endian::native == ::std::endian::little)
	{
		if (!::std::is_constant_evaluated())
		{
			crypto_copy_bytes(out, reinterpret_cast<::std::byte const *>(state) + offset, size);
			return;
		}
	}
	for (; size != 0 && offset % width != 0; ++offset, ++out, --size)
	{
		*out = static_cast<::std::byte>((state[offset / width] >> (8u * (offset % width))) & 255u);
	}
	for (; size >= width; offset += width, out += width, size -= width)
	{
		crypto_store_le(out, state[offset / width]);
	}
	for (::std::size_t i{}; i != size; ++i)
	{
		out[i] = static_cast<::std::byte>((state[offset / width] >> (8u * i)) & 255u);
	}
}

} // namespace fast_io::details
