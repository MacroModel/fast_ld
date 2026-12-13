#pragma once

#include "../../fast_io_core.h"
#include <compare>
#include "../hash/word_io.h"
#include "../details/word_matrix.h"
#include "../details/target.h"
#include "chacha20_arm.h"
#include <span>

#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR128
#define FAST_IO_DETAIL_CHACHA_VECTOR
#endif

namespace fast_io::details
{

using chacha_word = ::std::uint32_t;
using chacha_state = ::fast_io::freestanding::array<chacha_word, 16>;
inline constexpr chacha_word chacha_constant[]{0x61707865u, 0x3320646eu, 0x79622d32u, 0x6b206574u};

/** @brief Uses an unsigned rotate for each word, including vector lanes. */
template <unsigned Count, typename Word>
inline constexpr Word chacha_rotate(Word value) noexcept
{
#if defined(__aarch64__) && !defined(__AARCH64EB__) && defined(__ARM_NEON) && \
	(!defined(__ARM_FEATURE_SVE2) || !defined(FAST_IO_CRYPTO_ARM_SVE)) && defined(FAST_IO_DETAIL_CHACHA_VECTOR)
	if constexpr (sizeof(Word) == 16u && Count == 16u)
	{
		Word out;
		__asm__("rev32 %0.8h, %1.8h" : "=w"(out) : "w"(value));
		return out;
	}
	if constexpr (sizeof(Word) == 16u && (Count == 7u || Count == 12u))
	{
		Word out;
		__asm__("shl %0.4s, %1.4s, #%c2\n\tsri %0.4s, %1.4s, #%c3"
			: "=&w"(out) : "w"(value), "i"(Count), "i"(32u - Count));
		return out;
	}
#endif
#if defined(FAST_IO_DETAIL_CHACHA_VECTOR) && \
	(defined(__SSSE3__) || defined(__ARM_NEON) || defined(__wasm_simd128__))
	if constexpr (sizeof(Word) > sizeof(chacha_word) && sizeof(Word) < 64u && Count % 8u == 0u &&
		::std::endian::native == ::std::endian::little)
	{
		using bytes [[gnu::vector_size(sizeof(Word))]] = unsigned char;
		return []<::std::size_t... I>(bytes data, ::std::index_sequence<I...>) noexcept
		{
			return ::std::bit_cast<Word>(__builtin_shufflevector(data, data,
				(I / 4u * 4u + (I + (32u - Count) / 8u) % 4u)...));
		}(::std::bit_cast<bytes>(value), ::std::make_index_sequence<sizeof(Word)>{});
	}
#endif
	return (value << Count) | (value >> (32u - Count));
}

/** @brief Executes the RFC 8439 quarter-round on one word or multiple independent lanes. */
template <typename Word>
inline constexpr void chacha_quarter(Word &a, Word &b, Word &c, Word &d) noexcept
{
	a += b;
	d = chacha_rotate<16>(d ^ a);
	c += d;
	b = chacha_rotate<12>(b ^ c);
	a += b;
	d = chacha_rotate<8>(d ^ a);
	c += d;
	b = chacha_rotate<7>(b ^ c);
}

/** @brief Applies ten column/diagonal pairs in RFC 8439 word order. */
template <typename Words>
inline constexpr void chacha_permute(Words &x) noexcept
{
	for (unsigned i{}; i != 10u; ++i)
	{
		chacha_quarter(x[0], x[4], x[8], x[12]);
		chacha_quarter(x[1], x[5], x[9], x[13]);
		chacha_quarter(x[2], x[6], x[10], x[14]);
		chacha_quarter(x[3], x[7], x[11], x[15]);
		chacha_quarter(x[0], x[5], x[10], x[15]);
		chacha_quarter(x[1], x[6], x[11], x[12]);
		chacha_quarter(x[2], x[7], x[8], x[13]);
		chacha_quarter(x[3], x[4], x[9], x[14]);
	}
}

/** @brief Loads the key and the four public counter/nonce words into the ChaCha input layout. */
inline chacha_state chacha_initialize(chacha_word const *key, ::std::byte const *nonce, chacha_word counter) noexcept
{
	chacha_state state;
	for (unsigned i{}; i != 4u; ++i) { state[i] = chacha_constant[i]; }
	for (unsigned i{}; i != 8u; ++i) { state[4u + i] = key[i]; }
	state[12] = counter;
	for (unsigned i{}; i != 3u; ++i) { state[13u + i] = crypto_load_le<chacha_word>(nonce + 4u * i); }
	return state;
}

#ifdef FAST_IO_DETAIL_CHACHA_VECTOR
using chacha_row [[gnu::vector_size(16)]] = chacha_word;

/** @brief Encodes each vector lane in RFC 8439 little-endian byte order. */
template <typename V>
inline V chacha_wire_words(V words) noexcept
{
	if constexpr (::std::endian::native == ::std::endian::little)
	{
		return words;
	}
	else
	{
		return []<::std::size_t... I>(V value, ::std::index_sequence<I...>) noexcept
		{
			return V{crypto_wire_word(static_cast<chacha_word>(value[I]))...};
		}(words, ::std::make_index_sequence<sizeof(V) / sizeof(chacha_word)>{});
	}
}

/** @brief Changes the column alignment independently in each 128-bit block. */
template <unsigned Shift, typename V, ::std::size_t... I>
inline V chacha_diagonal(V v, ::std::index_sequence<I...>) noexcept
{
	return __builtin_shufflevector(v, v, (I / 4u * 4u + (I + Shift) % 4u)...);
}

/** @brief Permutes complete rows, executing four quarter-rounds per 128 bits of vector width. */
template <typename V>
inline void chacha_permute_rows(V &a, V &b, V &c, V &d) noexcept
{
	constexpr ::std::make_index_sequence<sizeof(V) / sizeof(chacha_word)> words{};
	for (unsigned i{}; i != 10u; ++i)
	{
		chacha_quarter(a, b, c, d);
		b = chacha_diagonal<1>(b, words);
		c = chacha_diagonal<2>(c, words);
		d = chacha_diagonal<3>(d, words);
		chacha_quarter(a, b, c, d);
		b = chacha_diagonal<3>(b, words);
		c = chacha_diagonal<2>(c, words);
		d = chacha_diagonal<1>(d, words);
	}
}
#endif

/** @brief Writes one RFC 8439 block or one HChaCha20 subkey to bounded output. */
template <bool Subkey = false>
inline void chacha_block(chacha_state const &state, ::std::byte *out) noexcept
{
#ifdef FAST_IO_DETAIL_CHACHA_VECTOR
	chacha_row rows[4];
	::fast_io::secure_clear_guard erase{rows, 4u};
	for (unsigned i{}; i != 4u; ++i)
	{
		::fast_io::freestanding::my_memcpy(&rows[i], state.data() + 4u * i, sizeof(chacha_row));
	}
	chacha_permute_rows(rows[0], rows[1], rows[2], rows[3]);
	if constexpr (Subkey)
	{
		auto const first{chacha_wire_words(rows[0])}, last{chacha_wire_words(rows[3])};
		::fast_io::freestanding::my_memcpy(out, &first, sizeof(chacha_row));
		::fast_io::freestanding::my_memcpy(out + 16u, &last, sizeof(chacha_row));
	}
	else
	{
		for (unsigned i{}; i != 4u; ++i)
		{
			chacha_row original;
			::fast_io::freestanding::my_memcpy(&original, state.data() + 4u * i, sizeof(chacha_row));
			auto const block{chacha_wire_words(rows[i] + original)};
			::fast_io::freestanding::my_memcpy(out + 16u * i, &block, sizeof(chacha_row));
		}
	}
#else
	chacha_state words{state};
	::fast_io::secure_clear_guard erase{&words, 1u};
	chacha_permute(words);
	if constexpr (Subkey)
	{
		for (unsigned i{}; i != 4u; ++i)
		{
			crypto_store_le(out + 4u * i, words[i]);
			crypto_store_le(out + 16u + 4u * i, words[12u + i]);
		}
	}
	else
	{
		for (unsigned i{}; i != 16u; ++i) { crypto_store_le(out + 4u * i, words[i] + state[i]); }
	}
#endif
}

#ifdef FAST_IO_DETAIL_CHACHA_VECTOR
/** @brief Loads one row for up to two blocks, using the next counter in the second block. */
template <typename V>
inline V chacha_load_rows(chacha_state const &state, unsigned row) noexcept
{
	chacha_row first;
	::fast_io::freestanding::my_memcpy(&first, state.data() + 4u * row, sizeof(first));
	if constexpr (sizeof(V) == 16u) { return first; }
	else
	{
		auto second{first};
		if (row == 3u) { second += chacha_row{1u}; }
		return __builtin_shufflevector(first, second, 0, 1, 2, 3, 4, 5, 6, 7);
	}
}

#if defined(__AVX2__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256)
/**
 * @brief Derives the Poly1305 key and first encryption block in one two-block permutation.
 * @details The lower lanes compute the counter-zero block and return its
 * first 32 bytes. The upper lanes return all 64 bytes of counter one.
 * These are the two independent inputs prescribed by RFC 8439.
 */
inline void chacha_short_aead_material(chacha_state const &state, ::std::byte *material) noexcept
{
	using pair [[gnu::vector_size(32)]] = chacha_word;
	pair rows[4]{chacha_load_rows<pair>(state, 0u), chacha_load_rows<pair>(state, 1u),
		chacha_load_rows<pair>(state, 2u), chacha_load_rows<pair>(state, 3u)};
	::fast_io::secure_clear_guard erase{rows, 4u};
	chacha_permute_rows(rows[0], rows[1], rows[2], rows[3]);
	for (unsigned i{}; i != 4u; ++i)
	{
		auto const block{rows[i] + chacha_load_rows<pair>(state, i)};
		if (i < 2u)
		{
			auto const authenticator{__builtin_shufflevector(block, block, 0, 1, 2, 3)};
			::fast_io::freestanding::my_memcpy(material + 16u * i, &authenticator, 16u);
		}
		auto const keystream{__builtin_shufflevector(block, block, 4, 5, 6, 7)};
		::fast_io::freestanding::my_memcpy(material + 32u + 16u * i, &keystream, 16u);
	}
}
#endif

/** @brief Applies one or two complete row-ordered blocks directly to caller storage. */
template <typename V>
inline void chacha_xor_rows(chacha_state const &state, ::std::byte const *input, ::std::byte *out) noexcept
{
	V rows[4]{chacha_load_rows<V>(state, 0u), chacha_load_rows<V>(state, 1u),
		chacha_load_rows<V>(state, 2u), chacha_load_rows<V>(state, 3u)};
	::fast_io::secure_clear_guard erase{rows, 4u};
	chacha_permute_rows(rows[0], rows[1], rows[2], rows[3]);
	for (unsigned i{}; i != 4u; ++i)
	{
		auto const stream{chacha_wire_words(rows[i] + chacha_load_rows<V>(state, i))};
		chacha_row left;
		::fast_io::freestanding::my_memcpy(&left, input + 16u * i, 16u);
		if constexpr (sizeof(V) == 16u)
		{
			left ^= stream;
			::fast_io::freestanding::my_memcpy(out + 16u * i, &left, 16u);
		}
		else
		{
			chacha_row right;
			::fast_io::freestanding::my_memcpy(&right, input + 64u + 16u * i, 16u);
			left ^= __builtin_shufflevector(stream, stream, 0, 1, 2, 3);
			right ^= __builtin_shufflevector(stream, stream, 4, 5, 6, 7);
			::fast_io::freestanding::my_memcpy(out + 16u * i, &left, 16u);
			::fast_io::freestanding::my_memcpy(out + 64u + 16u * i, &right, 16u);
		}
	}
}

/** @brief Encrypts complete groups with a separate counter and read-only key and nonce. */
template <::std::size_t Lanes, typename V>
#if __has_cpp_attribute(gnu::noinline)
[[gnu::noinline]]
#endif
inline void chacha_xor_parallel(chacha_state const *__restrict state, ::std::byte const *input,
	::std::byte *out, ::std::size_t size) noexcept
{
	constexpr ::std::size_t batch{Lanes * 64u};
	V x[16];
	::fast_io::secure_clear_guard erase{x, 16u};
	constexpr auto indices{[]<::std::size_t... I>(::std::index_sequence<I...>) noexcept
	{
		return V{static_cast<chacha_word>(I)...};
	}(::std::make_index_sequence<Lanes>{})};
	auto counter{(*state)[12]};
	for (; size != 0; size -= batch, input += batch, out += batch, counter += static_cast<chacha_word>(Lanes))
	{
		for (unsigned i{}; i != 12u; ++i) { x[i] = V{} + (*state)[i]; }
		x[12] = (V{} + counter) + indices;
		for (unsigned i{13}; i != 16u; ++i) { x[i] = V{} + (*state)[i]; }
		chacha_permute(x);
		for (unsigned i{}; i != 12u; ++i) { x[i] += V{} + (*state)[i]; }
		x[12] += (V{} + counter) + indices;
		for (unsigned i{13}; i != 16u; ++i) { x[i] += V{} + (*state)[i]; }
		for (unsigned group{}; group != 16u; group += Lanes)
		{
			crypto_transpose_words<Lanes>(x + group);
			for (unsigned i{}; i != Lanes; ++i)
			{
				auto const offset{64u * i + 4u * group};
				V message;
				::fast_io::freestanding::my_memcpy(&message, input + offset, sizeof(V));
				message ^= chacha_wire_words(x[group + i]);
				::fast_io::freestanding::my_memcpy(out + offset, &message, sizeof(V));
			}
		}
	}
}

/** @brief Advances the caller's position by complete batches while leaving the suffix available. */
template <::std::size_t Lanes, typename V>
inline void chacha_xor_complete(chacha_state &state, ::std::byte const *&input,
	::std::byte *&out, ::std::size_t &size) noexcept
{
	constexpr ::std::size_t batch{Lanes * 64u};
	auto const used{size & ~(batch - 1u)};
	if (used == 0) { return; }
	chacha_xor_parallel<Lanes, V>(&state, input, out, used);
	state[12] += static_cast<chacha_word>(used / 64u);
	input += used;
	out += used;
	size -= used;
}
#endif

/** @brief Applies only the residual row-ordered blocks and the short final suffix. */
#if defined(__AVX2__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256) && __has_cpp_attribute(gnu::noinline)
[[gnu::noinline]]
#endif
inline void chacha_xor_tail(chacha_state &state, ::std::byte const *source,
	::std::byte *out, ::std::size_t size) noexcept
{
#ifdef FAST_IO_DETAIL_CHACHA_VECTOR
#if defined(__AVX2__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256)
	using medium [[gnu::vector_size(32)]] = chacha_word;
	for (; size >= 128u; size -= 128u, source += 128u, out += 128u)
	{
		chacha_xor_rows<medium>(state, source, out);
		state[12] += 2u;
	}
#endif
	for (; size >= 64u; size -= 64u, source += 64u, out += 64u)
	{
		chacha_xor_rows<chacha_row>(state, source, out);
		++state[12];
	}
#endif
	if (size == 0) { return; }
	::std::byte stream[64];
	::fast_io::secure_clear_guard erase{stream, 64u};
	for (; size >= 64u; size -= 64u, source += 64u, out += 64u)
	{
		chacha_block(state, stream);
		++state[12];
		for (unsigned i{}; i != 64u; ++i) { out[i] = source[i] ^ stream[i]; }
	}
	if (size != 0)
	{
		chacha_block(state, stream);
		for (::std::size_t i{}; i != size; ++i) { out[i] = source[i] ^ stream[i]; }
	}
}

/** @brief Uses the largest complete SIMD batch and enters the suffix routine only for residual bytes. */
inline void chacha_xor(chacha_state &state, ::std::byte const *source,
	::std::byte *out, ::std::size_t size) noexcept
{
#if defined(FAST_IO_CRYPTO_ARM_SVE) || defined(FAST_IO_CRYPTO_ARM_SME)
	auto const used{chacha_arm_xor_complete(state.data(), source, out, size)};
	if (used != 0)
	{
		state[12] += static_cast<chacha_word>(used / 64u);
		source += used;
		out += used;
		size -= used;
	}
#endif
#ifdef FAST_IO_DETAIL_CHACHA_VECTOR
#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR512
	using wide [[gnu::vector_size(64)]] = chacha_word;
	chacha_xor_complete<16, wide>(state, source, out, size);
#endif
#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR256
	using medium [[gnu::vector_size(32)]] = chacha_word;
	chacha_xor_complete<8, medium>(state, source, out, size);
#endif
#if !defined(__AVX2__) || !defined(FAST_IO_DETAIL_CRYPTO_VECTOR256)
	chacha_xor_complete<4, chacha_row>(state, source, out, size);
#endif
#endif
	if (size != 0) { chacha_xor_tail(state, source, out, size); }
}

/** @brief Tests the last legal IETF block before any caller output is written. */
inline constexpr bool chacha_can_xor(::std::size_t size, chacha_word start) noexcept
{
	return size / 64u + (size % 64u != 0) <= (1ULL << 32u) - start;
}

/** @brief Tests proper overlap of nonempty spans using the standard total pointer order. */
inline bool crypto_ranges_overlap(::std::span<::std::byte const> a,
	::std::span<::std::byte const> b) noexcept
{
	if (a.empty() || b.empty()) { return false; }
	::std::compare_three_way order;
	return order(a.data(), b.data() + b.size()) < 0 && order(b.data(), a.data() + a.size()) < 0;
}

} // namespace fast_io::details

namespace fast_io
{

/**
 * @brief Reusable ChaCha20 key for the IETF 96-bit nonce and a 32-bit block counter.
 * @details Callers reserve disjoint counter ranges for each nonce under a key.
 * Use an authenticated construction such as ChaCha20-Poly1305 for messages.
 * The raw stream cipher supplies confidentiality only. Rounds use fixed
 * additions, XORs, rotations and public-address loads. The key is erased on
 * destruction, and exact in-place transformation is supported.
 */
class chacha20_key
{
	details::chacha_word words[8];

public:
	/** @brief Decodes an exact 256-bit ChaCha key without allocation. */
	explicit chacha20_key(::std::span<::std::byte const, 32> key) noexcept
	{
		for (unsigned i{}; i != 8u; ++i) { words[i] = details::crypto_load_le<details::chacha_word>(key.data() + 4u * i); }
	}
	chacha20_key(chacha20_key const &) = delete;
	chacha20_key &operator=(chacha20_key const &) = delete;
	~chacha20_key() { ::fast_io::secure_clear_array(words); }

	/** @brief Transforms a whole bounded range. A shape, overlap or counter error leaves output untouched. */
	[[nodiscard]] bool try_xor(::std::span<::std::byte const, 12> nonce, ::std::uint32_t first_block,
		::std::span<::std::byte const> source, ::std::span<::std::byte> out) const noexcept
	{
		if (source.size() != out.size() || !details::chacha_can_xor(source.size(), first_block) ||
			(source.data() != out.data() && details::crypto_ranges_overlap(source, out)))
		{
			return false;
		}
		if (source.empty()) { return true; }
		auto state{details::chacha_initialize(words, nonce.data(), first_block)};
		::fast_io::secure_clear_guard erase{&state, 1u};
		details::chacha_xor(state, source.data(), out.data(), out.size());
		return true;
	}
};

} // namespace fast_io

#undef FAST_IO_DETAIL_CHACHA_VECTOR
