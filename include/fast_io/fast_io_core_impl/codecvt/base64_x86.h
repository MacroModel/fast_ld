#pragma once

#include "../simd/x86_vector_width.h"

#if defined(__SSSE3__) && defined(__has_builtin)
#if __has_builtin(__builtin_ia32_pshufb128) && \
	__has_builtin(__builtin_bit_cast) && __CHAR_BIT__ == 8 && \
	defined(__SIZEOF_INT__) && __SIZEOF_INT__ == 4
#define FAST_IO_BASE64_X86_SIMD

#if defined(__AVX2__) && __has_builtin(__builtin_shufflevector)
#define FAST_IO_BASE64_X86_AVX2
#endif

using b64_x86_bytes [[gnu::vector_size(16)]] = char;

/** @brief Selects fixed element widths for the byte, word and mixed-width x86 operations. */
template <::std::size_t bytes>
struct base64_x86_lanes;

template <>
struct base64_x86_lanes<16>
{
	using words [[gnu::vector_size(16)]] = unsigned;
	using signed_words [[gnu::vector_size(16)]] = int;
	using halves [[gnu::vector_size(16)]] = short;
	using octets [[gnu::vector_size(16)]] = unsigned char;
	using signed_octets [[gnu::vector_size(16)]] = signed char;
	using dwords [[gnu::vector_size(16)]] = long long;
};

#ifdef FAST_IO_BASE64_X86_AVX2
template <>
struct base64_x86_lanes<32>
{
	using words [[gnu::vector_size(32)]] = unsigned;
	using signed_words [[gnu::vector_size(32)]] = int;
	using halves [[gnu::vector_size(32)]] = short;
	using octets [[gnu::vector_size(32)]] = unsigned char;
	using signed_octets [[gnu::vector_size(32)]] = signed char;
	using dwords [[gnu::vector_size(32)]] = long long;
};
#endif

/** @brief Duplicates a 16-byte shuffle table when the instruction has two independent lanes. */
template <typename V>
inline constexpr V base64_x86_table(b64_x86_bytes table) noexcept
{
	if constexpr (sizeof(V) == 16)
	{
		return table;
	}
#ifdef FAST_IO_BASE64_X86_AVX2
	else
	{
		return __builtin_shufflevector(table, table,
			0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
			0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15);
	}
#endif
}

/** @brief Looks up byte lanes in a table local to their 128-bit lane. */
template <typename V>
inline V base64_x86_shuffle(V table, V indices) noexcept
{
	if constexpr (sizeof(V) == 16)
	{
		return __builtin_ia32_pshufb128(table, indices);
	}
#ifdef FAST_IO_BASE64_X86_AVX2
	else
	{
		return __builtin_ia32_pshufb256(table, indices);
	}
#endif
}

/**
 * @brief Encodes four quanta in each lane of a vector already arranged as B,A,C,B per triple.
 * @details Unsigned high-half products move the first and third sextets into place.
 * The low-half products move the second and fourth, leaving disjoint bytes.
 */
template <typename V>
inline V base64_x86_encode_arranged(V arranged) noexcept
{
	using words = typename base64_x86_lanes<sizeof(V)>::words;
	using halves = typename base64_x86_lanes<sizeof(V)>::halves;
	using octets = typename base64_x86_lanes<sizeof(V)>::octets;
	using signed_octets = typename base64_x86_lanes<sizeof(V)>::signed_octets;
	auto const bits{__builtin_bit_cast(words, arranged)};
	auto const first_third{__builtin_bit_cast(halves, bits & 0x0fc0fc00u)};
	auto const second_fourth{__builtin_bit_cast(halves, bits & 0x003f03f0u)};
	auto const high_scale{__builtin_bit_cast(halves, words{} + 0x04000040u)};
	auto const low_scale{__builtin_bit_cast(halves, words{} + 0x01000010u)};
	halves high;
	if constexpr (sizeof(V) == 16)
	{
		high = __builtin_ia32_pmulhuw128(first_third, high_scale);
	}
#ifdef FAST_IO_BASE64_X86_AVX2
	else
	{
		high = __builtin_ia32_pmulhuw256(first_third, high_scale);
	}
#endif
	auto const sextets{__builtin_bit_cast(octets, high | (second_fourth * low_scale))};
	auto const threshold{octets{} + 51};
	octets excess;
#if defined(__clang__)
	excess = __builtin_elementwise_sub_sat(sextets, threshold);
#else
	if constexpr (sizeof(V) == 16)
	{
		excess = __builtin_bit_cast(octets, __builtin_ia32_psubusb128(
			__builtin_bit_cast(V, sextets), __builtin_bit_cast(V, threshold)));
	}
#ifdef FAST_IO_BASE64_X86_AVX2
	else
	{
		excess = __builtin_bit_cast(octets, __builtin_ia32_psubusb256(
			__builtin_bit_cast(V, sextets), __builtin_bit_cast(V, threshold)));
	}
#endif
#endif
	// A–Z use bucket 0, a–z bucket 1, and sextets 52–63 buckets 2–13.
	auto const indices{excess - __builtin_bit_cast(octets, __builtin_bit_cast(signed_octets, sextets) > 25)};
	constexpr char digit_offset{static_cast<char>(-4)};
	auto const offsets{base64_x86_table<V>(
		b64_x86_bytes{65, 71, digit_offset, digit_offset, digit_offset, digit_offset,
			digit_offset, digit_offset, digit_offset, digit_offset, digit_offset, digit_offset,
			static_cast<char>(-19), static_cast<char>(-16), 0, 0})};
	return __builtin_bit_cast(V, sextets +
		__builtin_bit_cast(octets, base64_x86_shuffle(offsets, __builtin_bit_cast(V, indices))));
}

/** @brief Packs four complete triples into a 16-byte result without reading past them. */
inline void base64_x86_encode_four(unsigned char const *src, char *dest) noexcept
{
	unsigned long long first;
	unsigned last;
	__builtin_memcpy(__builtin_addressof(first), src, 8);
	__builtin_memcpy(__builtin_addressof(last), src + 8, 4);
	using limbs [[gnu::vector_size(16)]] = unsigned long long;
	auto const data{__builtin_bit_cast(b64_x86_bytes, limbs{first, last})};
	auto const arranged{base64_x86_shuffle(data, b64_x86_bytes{
		1, 0, 2, 1, 4, 3, 5, 4, 7, 6, 8, 7, 10, 9, 11, 10})};
	auto const encoded{base64_x86_encode_arranged(arranged)};
	__builtin_memcpy(dest, __builtin_addressof(encoded), 16);
}

/**
 * @brief Lists the rejected high-nibble groups for each low nibble of a wire symbol.
 * @details The bits reject '+' and '/' outside b/f, digits above 9, A–O or a–o
 * with low nibble 0, and P–Z or p–z above a, respectively. Every entry rejects
 * high nibbles outside 2–7.
 */
inline constexpr b64_x86_bytes base64_x86_reject_low{
	21, 17, 17, 17, 17, 17, 17, 17, 17, 17, 19, 26, 27, 27, 27, 26};

/**
 * @brief Tests the full input vector and packs each group of four sextets in one 32-bit word.
 * @details The high nibble selects one of four alphabet ranges. A bit in the low-nibble
 * table rejects a symbol in that range. Bit 4 rejects all unused high nibbles.
 */
template <typename V>
inline bool base64_x86_decode_words(V symbols, V &words_out) noexcept
{
	using halves = typename base64_x86_lanes<sizeof(V)>::halves;
	using words = typename base64_x86_lanes<sizeof(V)>::signed_words;
#if defined(__SSE4_1__) || defined(FAST_IO_BASE64_X86_AVX2)
	using dwords = typename base64_x86_lanes<sizeof(V)>::dwords;
#endif
	auto const hi{__builtin_bit_cast(V, (__builtin_bit_cast(halves, symbols) >> 4) & 0x0f0f)};
	auto const lo{symbols & 15};
	auto const bad_hi{base64_x86_shuffle(base64_x86_table<V>(
		b64_x86_bytes{16, 16, 1, 2, 4, 8, 4, 8, 16, 16, 16, 16, 16, 16, 16, 16}), hi)};
	auto const bad_lo{base64_x86_shuffle(base64_x86_table<V>(base64_x86_reject_low), lo)};
	auto const invalid{bad_hi & bad_lo};
	if constexpr (sizeof(V) == 16)
	{
#ifdef __SSE4_1__
		auto const bits{__builtin_bit_cast(dwords, invalid)};
		if (!__builtin_ia32_ptestz128(bits, bits))
#else
		if (__builtin_ia32_pmovmskb128(__builtin_bit_cast(V, invalid == 0)) != 0xffff)
#endif
		{
			return false;
		}
	}
#ifdef FAST_IO_BASE64_X86_AVX2
	else
	{
		auto const bits{__builtin_bit_cast(dwords, invalid)};
		if (!__builtin_ia32_ptestz256(bits, bits))
		{
			return false;
		}
	}
#endif
	auto const offsets{base64_x86_shuffle(base64_x86_table<V>(
		b64_x86_bytes{0, 0, 19, 4, static_cast<char>(-65), static_cast<char>(-65), static_cast<char>(-71), static_cast<char>(-71), 0, 0, 0, 0, 0, 0, 0, 0}), hi)};
	// '/' shares the '+' range but needs offset 16 instead of 19.
	auto const sextets{symbols + offsets - (__builtin_bit_cast(V, symbols == 47) & 3)};
	auto const scale{__builtin_bit_cast(V, halves{} + 0x0140)};
	auto const pair_scale{__builtin_bit_cast(halves, words{} + 0x00011000)};
	if constexpr (sizeof(V) == 16)
	{
		auto const pairs{__builtin_ia32_pmaddubsw128(sextets, scale)};
		words_out = __builtin_bit_cast(V, __builtin_ia32_pmaddwd128(pairs, pair_scale));
	}
#ifdef FAST_IO_BASE64_X86_AVX2
	else
	{
		auto const pairs{__builtin_ia32_pmaddubsw256(sextets, scale)};
		words_out = __builtin_bit_cast(V, __builtin_ia32_pmaddwd256(pairs, pair_scale));
	}
#endif
	return true;
}

/** @brief Places the three bytes of each 24-bit word in wire order and packs them within each lane. */
template <typename V>
inline V base64_x86_pack(V words) noexcept
{
	constexpr char zero_lane{static_cast<char>(-1)};
	auto const order{base64_x86_table<V>(
		b64_x86_bytes{2, 1, 0, 6, 5, 4, 10, 9, 8, 14, 13, 12, zero_lane, zero_lane, zero_lane, zero_lane})};
	return base64_x86_shuffle(words, order);
}

/** @brief Decodes four quanta and commits their bytes only after all sixteen symbols validate. */
inline bool base64_x86_decode_four(char const *src, unsigned char *dest) noexcept
{
	b64_x86_bytes symbols, words;
	__builtin_memcpy(__builtin_addressof(symbols), src, 16);
	if (!base64_x86_decode_words(symbols, words))
	{
		return false;
	}
	auto const packed{base64_x86_pack(words)};
	__builtin_memcpy(dest, __builtin_addressof(packed), 12);
	return true;
}

#ifdef FAST_IO_BASE64_X86_AVX2
using b64_x86_wide_bytes [[gnu::vector_size(32)]] = char;

/** @brief Encodes eight quanta with two bounded, overlapping 16-byte loads. */
inline void base64_x86_encode_eight(unsigned char const *src, char *dest) noexcept
{
	b64_x86_bytes left, right;
	__builtin_memcpy(__builtin_addressof(left), src, 16);
	__builtin_memcpy(__builtin_addressof(right), src + 8, 16);
	auto const data{__builtin_shufflevector(left, right,
		0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
		16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31)};
	auto const arranged{base64_x86_shuffle(data, b64_x86_wide_bytes{
		1, 0, 2, 1, 4, 3, 5, 4, 7, 6, 8, 7, 10, 9, 11, 10,
		5, 4, 6, 5, 8, 7, 9, 8, 11, 10, 12, 11, 14, 13, 15, 14})};
	auto const encoded{base64_x86_encode_arranged(arranged)};
	__builtin_memcpy(dest, __builtin_addressof(encoded), 32);
}

/**
 * @brief Encodes a vector whose groups start four bytes after the load address.
 * @details The caller has processed at least four leading bytes and reserved at
 * least 28 more, making the whole 32-byte load valid. Only the middle 24 bytes
 * participate in the shuffle.
 */
inline void base64_x86_encode_middle(unsigned char const *src, char *dest) noexcept
{
	b64_x86_wide_bytes data;
	__builtin_memcpy(__builtin_addressof(data), src - 4, 32);
	auto const arranged{base64_x86_shuffle(data, b64_x86_wide_bytes{
		5, 4, 6, 5, 8, 7, 9, 8, 11, 10, 12, 11, 14, 13, 15, 14,
		1, 0, 2, 1, 4, 3, 5, 4, 7, 6, 8, 7, 10, 9, 11, 10})};
	auto const encoded{base64_x86_encode_arranged(arranged)};
	__builtin_memcpy(dest, __builtin_addressof(encoded), 32);
}

/** @brief Decodes eight quanta and transfers exactly twenty-four bytes to the destination. */
inline bool base64_x86_decode_eight(char const *src, unsigned char *dest) noexcept
{
	using words [[gnu::vector_size(32)]] = unsigned;
	b64_x86_wide_bytes symbols, decoded;
	__builtin_memcpy(__builtin_addressof(symbols), src, 32);
	if (!base64_x86_decode_words(symbols, decoded))
	{
		return false;
	}
	auto const lanes{__builtin_bit_cast(words, base64_x86_pack(decoded))};
	auto const packed{__builtin_shufflevector(lanes, lanes, 0, 1, 2, 4, 5, 6, 3, 7)};
	__builtin_memcpy(dest, __builtin_addressof(packed), 24);
	return true;
}
#endif
#if defined(FAST_IO_DETAIL_X86_VECTOR512) && defined(__AVX512VBMI__) && defined(__AVX512BW__) && \
	__has_builtin(__builtin_ia32_loaddquqi512_mask) && \
	(__has_builtin(__builtin_ia32_permvarqi512) || __has_builtin(__builtin_ia32_permvarqi512_mask))
#define FAST_IO_BASE64_X86_VBMI

using b64_vbmi_bytes [[gnu::vector_size(64)]] = char;
using b64_vbmi_words [[gnu::vector_size(64)]] = unsigned;
inline constexpr unsigned long long base64_first_48_bytes{(1ull << 48) - 1};

/** @brief Uses all 64 bytes of a VBMI table to map the corresponding 64 byte indices. */
inline b64_vbmi_bytes base64_vbmi_shuffle(b64_vbmi_bytes data, b64_vbmi_bytes indices) noexcept
{
#if __has_builtin(__builtin_ia32_permvarqi512)
	return __builtin_ia32_permvarqi512(data, indices);
#else
	return __builtin_ia32_permvarqi512_mask(data, indices, b64_vbmi_bytes{}, ~0ull);
#endif
}

/**
 * @brief Encodes sixteen quanta with a bounded 48-byte load and a 64-byte alphabet lookup.
 * @details Each 64-bit lane holds C,B,A,unused,F,E,D,unused. Reading six bits at
 * positions 18, 12, 6, 0 and then at those positions plus 32 yields the two
 * corresponding Base64 quartets in wire order.
 */
inline void base64_vbmi_encode(unsigned char const *src, char *dest) noexcept
{
#if defined(__clang__)
	auto const data{__builtin_ia32_loaddquqi512_mask(
		reinterpret_cast<b64_vbmi_bytes const *>(src), b64_vbmi_bytes{}, base64_first_48_bytes)};
#else
	auto const data{__builtin_ia32_loaddquqi512_mask(
		reinterpret_cast<char const *>(src), b64_vbmi_bytes{}, base64_first_48_bytes)};
#endif
	constexpr b64_vbmi_bytes gather{
		2, 1, 0, 0, 5, 4, 3, 0, 8, 7, 6, 0, 11, 10, 9, 0,
		14, 13, 12, 0, 17, 16, 15, 0, 20, 19, 18, 0, 23, 22, 21, 0,
		26, 25, 24, 0, 29, 28, 27, 0, 32, 31, 30, 0, 35, 34, 33, 0,
		38, 37, 36, 0, 41, 40, 39, 0, 44, 43, 42, 0, 47, 46, 45, 0};
	using lanes [[gnu::vector_size(64)]] = unsigned long long;
	constexpr auto offsets{lanes{} + 0x20262c3200060c12ull};
	auto const grouped{base64_vbmi_shuffle(data, gather)};
#if __has_builtin(__builtin_ia32_vpmultishiftqb512)
	auto const sextets{__builtin_ia32_vpmultishiftqb512(__builtin_bit_cast(b64_vbmi_bytes, offsets), grouped)};
#else
	auto const sextets{__builtin_ia32_vpmultishiftqb512_mask(
		__builtin_bit_cast(b64_vbmi_bytes, offsets), grouped, b64_vbmi_bytes{}, ~0ull)};
#endif
	b64_vbmi_bytes alphabet;
	__builtin_memcpy(__builtin_addressof(alphabet), base64_alphabet.data(), 64);
	auto const encoded{base64_vbmi_shuffle(alphabet, sextets)};
	__builtin_memcpy(dest, __builtin_addressof(encoded), 64);
}

/**
 * @brief Decodes sixteen quanta through the complete ASCII inverse alphabet.
 * @details A set top bit in an input or a lookup result rejects the batch.
 * The final permute gathers exactly 48 decoded bytes, which a masked store commits.
 */
inline bool base64_vbmi_decode(char const *src, unsigned char *dest) noexcept
{
	using halves [[gnu::vector_size(64)]] = short;
	using words [[gnu::vector_size(64)]] = int;
	b64_vbmi_bytes input, low, high;
	__builtin_memcpy(__builtin_addressof(input), src, 64);
	__builtin_memcpy(__builtin_addressof(low), base64_inverse.data(), 64);
	__builtin_memcpy(__builtin_addressof(high), base64_inverse.data() + 64, 64);
#if __has_builtin(__builtin_ia32_vpermi2varqi512)
	auto const sextets{__builtin_ia32_vpermi2varqi512(low, input, high)};
#else
	auto const sextets{__builtin_ia32_vpermi2varqi512_mask(low, input, high, ~0ull)};
#endif
	auto const tagged{input | sextets};
	using signed_bytes [[gnu::vector_size(64)]] = signed char;
	auto const reject{__builtin_bit_cast(b64_vbmi_bytes, __builtin_bit_cast(signed_bytes, tagged) < 0)};
	if (__builtin_ia32_ucmpb512_mask(reject, b64_vbmi_bytes{}, 4, ~0ull) != 0)
	{
		return false;
	}
	constexpr auto pair_scale{halves{} + 0x0140};
	constexpr auto word_scale{words{} + 0x00011000};
#if __has_builtin(__builtin_ia32_pmaddubsw512)
	auto const pairs{__builtin_ia32_pmaddubsw512(sextets, __builtin_bit_cast(b64_vbmi_bytes, pair_scale))};
	auto const data{__builtin_ia32_pmaddwd512(pairs, __builtin_bit_cast(halves, word_scale))};
#else
	auto const pairs{__builtin_ia32_pmaddubsw512_mask(
		sextets, __builtin_bit_cast(b64_vbmi_bytes, pair_scale), halves{}, ~0u)};
	auto const data{__builtin_ia32_pmaddwd512_mask(pairs, __builtin_bit_cast(halves, word_scale), words{}, 0xffffu)};
#endif
	constexpr b64_vbmi_bytes gather{
		2, 1, 0, 6, 5, 4, 10, 9, 8, 14, 13, 12,
		18, 17, 16, 22, 21, 20, 26, 25, 24, 30, 29, 28,
		34, 33, 32, 38, 37, 36, 42, 41, 40, 46, 45, 44,
		50, 49, 48, 54, 53, 52, 58, 57, 56, 62, 61, 60};
	auto const packed{base64_vbmi_shuffle(__builtin_bit_cast(b64_vbmi_bytes, data), gather)};
#if defined(__clang__)
	__builtin_ia32_storedquqi512_mask(reinterpret_cast<b64_vbmi_bytes *>(dest), packed, base64_first_48_bytes);
#else
	__builtin_ia32_storedquqi512_mask(reinterpret_cast<char *>(dest), packed, base64_first_48_bytes);
#endif
	return true;
}
#endif
#endif

#endif
