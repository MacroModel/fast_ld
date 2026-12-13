#pragma once

namespace fast_io::details::aes
{

using power_aes_block [[gnu::vector_size(16)]] = unsigned char;
using power_aes_halves [[gnu::vector_size(16)]] = ::std::uint64_t;

#if defined(__LITTLE_ENDIAN__) && !defined(__POWER9_VECTOR__)
/** @brief Reverses the bytes within both doublewords exchanged by the Power8 VSX load and store. */
inline power_aes_block power_aes_reverse_words(power_aes_block value) noexcept
{
	// In the little-endian vector ABI, element zero is the rightmost register byte.
	constexpr power_aes_block indices{8, 9, 10, 11, 12, 13, 14, 15, 0, 1, 2, 3, 4, 5, 6, 7};
	power_aes_block out;
	__asm__("vperm %0, %1, %1, %2" : "=v"(out) : "v"(value), "v"(indices));
	return out;
}
#endif

/**
 * @brief Loads a block or round key with its first byte in the most significant register byte.
 * @details The ISA 3.0 byte load gives the required order on both endian modes.
 * ISA 2.07 little-endian doubleword loads need one permutation within each half.
 * The memory operand describes exactly the sixteen potentially unaligned bytes read.
 */
inline power_aes_block load_power_aes_block(void const *first) noexcept
{
	power_aes_block value;
#if defined(__LITTLE_ENDIAN__)
	auto const &bytes{*static_cast<unsigned char const (*)[16]>(first)};
#if defined(__POWER9_VECTOR__)
	__asm__("lxvb16x %x0, 0, %1" : "=wa"(value) : "r"(first), "m"(bytes));
#else
	__asm__("lxvd2x %x0, 0, %1" : "=wa"(value) : "r"(first), "m"(bytes));
	value = power_aes_reverse_words(value);
#endif
#else
	__builtin_memcpy(&value, first, sizeof(value));
#endif
	return value;
}

/** @brief Writes one whole AES state in the caller's canonical byte order. */
inline void store_power_aes_block(::std::byte *first, power_aes_block value) noexcept
{
#if defined(__LITTLE_ENDIAN__)
	auto &bytes{*reinterpret_cast<unsigned char (*)[16]>(first)};
#if defined(__POWER9_VECTOR__)
	__asm__("stxvb16x %x1, 0, %2" : "=m"(bytes) : "wa"(value), "r"(first));
#else
	value = power_aes_reverse_words(value);
	__asm__("stxvd2x %x1, 0, %2" : "=m"(bytes) : "wa"(value), "r"(first));
#endif
#else
	__builtin_memcpy(first, &value, sizeof(value));
#endif
}

/** @brief Substitutes the four key bytes using bytewise VSBOX. */
inline ::std::uint_least32_t power_aes_sub_word(::std::uint_least32_t word) noexcept
{
	using words [[gnu::vector_size(16)]] = ::std::uint_least32_t;
	words value{word, word, word, word};
	__asm__("vsbox %0, %0" : "+v"(value));
	return value[0];
}

/** @brief Applies a complete forward or inverse Power AES round in vector registers. */
template <bool Inverse, bool Last>
inline power_aes_block power_aes_round(power_aes_block value, power_aes_block key) noexcept
{
	power_aes_block result;
	if constexpr (Inverse && Last) { __asm__("vncipherlast %0, %1, %2" : "=v"(result) : "v"(value), "v"(key)); }
	else if constexpr (Inverse) { __asm__("vncipher %0, %1, %2" : "=v"(result) : "v"(value), "v"(key)); }
	else if constexpr (Last) { __asm__("vcipherlast %0, %1, %2" : "=v"(result) : "v"(value), "v"(key)); }
	else { __asm__("vcipher %0, %1, %2" : "=v"(result) : "v"(value), "v"(key)); }
	return result;
}

/**
 * @brief Transforms independent states with one canonical FIPS 197 schedule.
 * @details VNCIPHER adds the inverse-direction round key before InvMixColumns,
 * so that direction uses the unmodified schedule in reverse order. The public
 * round and lane numbers determine the memory accesses. Substitution and all
 * column operations take place in dedicated instructions.
 */
template <::std::size_t Rounds, bool Inverse, ::std::size_t Lanes>
inline void power_aes_permute(::std::uint_least8_t const *keys, power_aes_block (&states)[Lanes]) noexcept
{
	auto const initial{load_power_aes_block(keys + (Inverse ? 16u * Rounds : 0u))};
	for (auto &state : states) { state ^= initial; }
	for (::std::size_t round{1u}; round != Rounds; ++round)
	{
		auto const key{load_power_aes_block(keys + 16u * (Inverse ? Rounds - round : round))};
		for (auto &state : states) { state = power_aes_round<Inverse, false>(state, key); }
	}
	auto const final{load_power_aes_block(keys + (Inverse ? 0u : 16u * Rounds))};
	for (auto &state : states) { state = power_aes_round<Inverse, true>(state, final); }
}

/** @brief Reads one complete group before writing it, allowing exact in-place processing. */
template <::std::size_t Rounds, bool Inverse, ::std::size_t Lanes>
inline void power_aes_group(::std::uint_least8_t const *keys, ::std::byte const *from, ::std::byte *to) noexcept
{
	power_aes_block states[Lanes];
	for (::std::size_t i{}; i != Lanes; ++i) { states[i] = load_power_aes_block(from + 16u * i); }
	power_aes_permute<Rounds, Inverse>(keys, states);
	for (::std::size_t i{}; i != Lanes; ++i) { store_power_aes_block(to + 16u * i, states[i]); }
}

/** @brief Interleaves four independent cipher chains with a bounded single-block tail. */
template <::std::size_t Rounds, bool Inverse>
inline void power_aes_blocks(::std::uint_least8_t const *keys, ::std::byte const *from,
	::std::size_t blocks, ::std::byte *to) noexcept
{
	for (; blocks >= 4u; blocks -= 4u, from += 64u, to += 64u)
	{
		power_aes_group<Rounds, Inverse, 4u>(keys, from, to);
	}
	for (; blocks != 0; --blocks, from += 16u, to += 16u)
	{
		power_aes_group<Rounds, Inverse, 1u>(keys, from, to);
	}
}

/**
 * @brief Applies whole groups of CTR keystream directly to caller storage.
 * @details The counter occupies the physical register halves in network order.
 * The common increment path handles any carry beyond the lower half.
 */
template <::std::size_t Rounds>
inline ::std::size_t power_aes_ctr_bulk(::std::uint_least8_t const *keys, ::std::byte *counter,
	::std::byte const *source, ::std::byte *destination, ::std::size_t size) noexcept
{
	auto const bytes{size & ~::std::size_t{63}};
	if (bytes == 0) { return 0; }
	constexpr unsigned high_index{::std::endian::native == ::std::endian::little ? 1u : 0u};
	constexpr unsigned low_index{1u - high_index};
	auto const initial{::std::bit_cast<power_aes_halves>(load_power_aes_block(counter))};
	auto const high{initial[high_index]};
	auto low{initial[low_index]};
	auto const count{bytes / 16u};
	if (count > (::std::numeric_limits<::std::uint64_t>::max)() - low) { return 0; }
	for (auto const end{low + count}; low != end; low += 4u, source += 64u, destination += 64u)
	{
		power_aes_block states[4];
		for (unsigned i{}; i != 4u; ++i)
		{
			power_aes_halves value;
			value[high_index] = high;
			value[low_index] = low + i;
			states[i] = ::std::bit_cast<power_aes_block>(value);
		}
		power_aes_permute<Rounds, false>(keys, states);
		for (unsigned i{}; i != 4u; ++i)
		{
			store_power_aes_block(destination + 16u * i, states[i] ^ load_power_aes_block(source + 16u * i));
		}
	}
	auto const wire{::fast_io::big_endian(low)};
	__builtin_memcpy(counter + 8u, &wire, sizeof(wire));
	return bytes;
}

} // namespace fast_io::details::aes
