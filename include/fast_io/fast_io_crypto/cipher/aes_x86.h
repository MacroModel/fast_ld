#pragma once

namespace fast_io::details::aes
{

using x86_aes_block [[gnu::vector_size(16)]] = long long;

/**
 * @brief Computes the FIPS 197 SubWord operation with one AES last-round instruction.
 * @details Identical columns make ShiftRows an identity. With a zero round key,
 * AESENCLAST substitutes each byte without a secret-indexed memory access.
 */
inline ::std::uint_least32_t x86_aes_sub_word(::std::uint_least32_t word) noexcept
{
	auto repeated{static_cast<::std::uint_least64_t>(word) | (static_cast<::std::uint_least64_t>(word) << 32u)};
	auto lane{static_cast<long long>(repeated)};
	auto transformed{__builtin_ia32_aesenclast128(x86_aes_block{lane, lane}, x86_aes_block{})};
	return static_cast<::std::uint_least32_t>(transformed[0]);
}

/** @brief Loads a complete unaligned block without imposing a vector type or alignment on caller storage. */
inline x86_aes_block load_x86_aes_block(void const *p) noexcept
{
	x86_aes_block value;
	__builtin_memcpy(__builtin_addressof(value), p, sizeof(value));
	return value;
}

/**
 * @brief Transforms independent AES blocks using the canonical FIPS-197 key schedule.
 * @details Interleaving independent block states lets the core issue rounds before the preceding
 * block's round completes. The inverse cipher applies InvMixColumns only to the intermediate round keys.
 * All input lanes are loaded before storing results, including the exact in-place case.
 */
template <::std::size_t rounds, bool inverse, ::std::size_t lanes>
inline void x86_aes_group(::std::uint_least8_t const *keys, ::std::byte const *from, ::std::byte *to) noexcept
{
	x86_aes_block states[lanes];
	auto const first{load_x86_aes_block(keys + (inverse ? rounds : 0u) * 16u)};
	for (::std::size_t i{}; i != lanes; ++i)
	{
		states[i] = load_x86_aes_block(from + 16u * i) ^ first;
	}
	for (::std::size_t r{1u}; r != rounds; ++r)
	{
		auto key{load_x86_aes_block(keys + (inverse ? rounds - r : r) * 16u)};
		if constexpr (inverse)
		{
			key = __builtin_ia32_aesimc128(key);
		}
		for (auto &state : states)
		{
			if constexpr (inverse)
			{
				state = __builtin_ia32_aesdec128(state, key);
			}
			else
			{
				state = __builtin_ia32_aesenc128(state, key);
			}
		}
	}
	auto const last{load_x86_aes_block(keys + (inverse ? 0u : rounds) * 16u)};
	for (::std::size_t i{}; i != lanes; ++i)
	{
		if constexpr (inverse)
		{
			states[i] = __builtin_ia32_aesdeclast128(states[i], last);
		}
		else
		{
			states[i] = __builtin_ia32_aesenclast128(states[i], last);
		}
		__builtin_memcpy(to + 16u * i, __builtin_addressof(states[i]), sizeof(states[i]));
	}
}

#if defined(__VAES__) && defined(__AVX2__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256) && __has_builtin(__builtin_bit_cast)
#if __has_builtin(__builtin_ia32_aesenc256) && __has_builtin(__builtin_ia32_aesenclast256) && \
	__has_builtin(__builtin_ia32_aesdec256) && __has_builtin(__builtin_ia32_aesdeclast256)
#define FAST_IO_DETAIL_AES_VAES256
#elif __has_builtin(__builtin_ia32_vaesenc_v32qi) && __has_builtin(__builtin_ia32_vaesenclast_v32qi) && \
	__has_builtin(__builtin_ia32_vaesdec_v32qi) && __has_builtin(__builtin_ia32_vaesdeclast_v32qi)
#define FAST_IO_DETAIL_AES_VAES256
#endif
#endif

#ifdef FAST_IO_DETAIL_AES_VAES256
#if defined(FAST_IO_DETAIL_CRYPTO_VECTOR512) && defined(__AVX512BW__) && \
	((__has_builtin(__builtin_ia32_aesenc512) && __has_builtin(__builtin_ia32_aesenclast512) && \
	  __has_builtin(__builtin_ia32_aesdec512) && __has_builtin(__builtin_ia32_aesdeclast512)) || \
	 (__has_builtin(__builtin_ia32_vaesenc_v64qi) && __has_builtin(__builtin_ia32_vaesenclast_v64qi) && \
	  __has_builtin(__builtin_ia32_vaesdec_v64qi) && __has_builtin(__builtin_ia32_vaesdeclast_v64qi)))
#define FAST_IO_DETAIL_AES_VAES512
#endif

#ifdef FAST_IO_DETAIL_AES_VAES512
using x86_aes_wide [[gnu::vector_size(64)]] = long long;
#else
using x86_aes_wide [[gnu::vector_size(32)]] = long long;
#endif

inline constexpr ::std::size_t x86_aes_group_bytes{256u};
inline constexpr ::std::size_t x86_aes_wide_count{x86_aes_group_bytes / sizeof(x86_aes_wide)};
using x86_aes_counters [[gnu::vector_size(sizeof(x86_aes_wide))]] = unsigned long long;

/** @brief Loads and broadcasts one round key, optionally applying InvMixColumns first. */
template <bool Mix = false>
[[gnu::always_inline]] inline x86_aes_wide load_x86_aes_wide_key(void const *key) noexcept
{
#ifdef FAST_IO_DETAIL_AES_VAES512
	x86_aes_wide out;
	if constexpr (Mix)
	{
		auto const block{__builtin_ia32_aesimc128(load_x86_aes_block(key))};
		// Every destination quarter selects the valid low quarter of the register.
		__asm__("vshufi64x2 {$0, %g1, %g1, %0|%0, %g1, %g1, 0}" : "=v"(out) : "v"(block));
	}
	else
	{
		// GCC can otherwise widen the source through a stack temporary.
		__asm__("vbroadcasti32x4 {%1, %0|%0, %1}" : "=v"(out) : "m"(*static_cast<::std::byte const (*)[16]>(key)));
	}
	return out;
#else
	auto block{load_x86_aes_block(key)};
	if constexpr (Mix) { block = __builtin_ia32_aesimc128(block); }
	return __builtin_shufflevector(block, block, 0, 1, 0, 1);
#endif
}

/** @brief Applies the selected AES round to all independent 128-bit lanes in one register. */
template <bool inverse, bool last>
inline x86_aes_wide x86_aes_wide_round(x86_aes_wide state, x86_aes_wide key) noexcept
{
#if defined(FAST_IO_DETAIL_AES_VAES512) && __has_builtin(__builtin_ia32_aesenc512)
	if constexpr (inverse && last) { return __builtin_ia32_aesdeclast512(state, key); }
	else if constexpr (inverse) { return __builtin_ia32_aesdec512(state, key); }
	else if constexpr (last) { return __builtin_ia32_aesenclast512(state, key); }
	else { return __builtin_ia32_aesenc512(state, key); }
#elif defined(FAST_IO_DETAIL_AES_VAES512)
	using bytes [[gnu::vector_size(64)]] = char;
	auto s{__builtin_bit_cast(bytes, state)}, k{__builtin_bit_cast(bytes, key)};
	if constexpr (inverse && last) { return __builtin_bit_cast(x86_aes_wide, __builtin_ia32_vaesdeclast_v64qi(s, k)); }
	else if constexpr (inverse) { return __builtin_bit_cast(x86_aes_wide, __builtin_ia32_vaesdec_v64qi(s, k)); }
	else if constexpr (last) { return __builtin_bit_cast(x86_aes_wide, __builtin_ia32_vaesenclast_v64qi(s, k)); }
	else { return __builtin_bit_cast(x86_aes_wide, __builtin_ia32_vaesenc_v64qi(s, k)); }
#elif __has_builtin(__builtin_ia32_aesenc256)
	if constexpr (inverse && last) { return __builtin_ia32_aesdeclast256(state, key); }
	else if constexpr (inverse) { return __builtin_ia32_aesdec256(state, key); }
	else if constexpr (last) { return __builtin_ia32_aesenclast256(state, key); }
	else { return __builtin_ia32_aesenc256(state, key); }
#else
	using bytes [[gnu::vector_size(32)]] = char;
	auto s{__builtin_bit_cast(bytes, state)}, k{__builtin_bit_cast(bytes, key)};
	if constexpr (inverse && last) { return __builtin_bit_cast(x86_aes_wide, __builtin_ia32_vaesdeclast_v32qi(s, k)); }
	else if constexpr (inverse) { return __builtin_bit_cast(x86_aes_wide, __builtin_ia32_vaesdec_v32qi(s, k)); }
	else if constexpr (last) { return __builtin_bit_cast(x86_aes_wide, __builtin_ia32_vaesenclast_v32qi(s, k)); }
	else { return __builtin_bit_cast(x86_aes_wide, __builtin_ia32_vaesenc_v32qi(s, k)); }
#endif
}

/** @brief Interleaves the independent vector dependencies for one 16-block group. */
template <::std::size_t rounds, bool inverse>
[[gnu::always_inline]] inline void x86_aes_wide_rounds(::std::uint_least8_t const *keys,
	x86_aes_wide (&states)[x86_aes_wide_count]) noexcept
{
	for (::std::size_t r{1}; r != rounds; ++r)
	{
		auto key{load_x86_aes_wide_key<inverse>(keys + (inverse ? rounds - r : r) * 16u)};
		for (auto &state : states) { state = x86_aes_wide_round<inverse, false>(state, key); }
	}
}

/** @brief Loads one unaligned group of AES lanes from caller storage. */
[[gnu::always_inline]] inline x86_aes_wide load_x86_aes_wide_block(::std::byte const *from) noexcept
{
	x86_aes_wide value;
	__builtin_memcpy(__builtin_addressof(value), from, sizeof(value));
	return value;
}

/** @brief Transforms a complete 16-block group using only complete registers. */
template <::std::size_t rounds, bool inverse, ::std::size_t... I>
inline void x86_aes_wide_group(::std::uint_least8_t const *keys, ::std::byte const *from,
	::std::byte *to, ::std::index_sequence<I...>) noexcept
{
	auto const initial{load_x86_aes_wide_key(keys + (inverse ? rounds : 0u) * 16u)};
	x86_aes_wide states[]{(load_x86_aes_wide_block(from + sizeof(x86_aes_wide) * I) ^ initial)...};
	x86_aes_wide_rounds<rounds, inverse>(keys, states);
	auto const last{load_x86_aes_wide_key(keys + (inverse ? 0u : rounds) * 16u)};
	for (::std::size_t i{}; i != x86_aes_wide_count; ++i)
	{
		auto value{x86_aes_wide_round<inverse, true>(states[i], last)};
		__builtin_memcpy(to + sizeof(value) * i, __builtin_addressof(value), sizeof(value));
	}
}

/** @brief Broadcasts the unchanged wire prefix and the first host-order low counter. */
template <::std::size_t... I>
[[gnu::always_inline]] inline x86_aes_counters x86_aes_ctr_origin(::std::uint_least64_t high, ::std::uint_least64_t low,
	::std::index_sequence<I...>) noexcept
{
	return x86_aes_counters{((I % 2u == 0u) ? high : low)...};
}

/** @brief Adds public offsets to the low halves and writes them in counter byte order. */
template <::std::size_t... I>
[[gnu::always_inline]] inline x86_aes_wide x86_aes_ctr_lanes(x86_aes_counters origin, unsigned index,
	::std::index_sequence<I...>) noexcept
{
	using bytes [[gnu::vector_size(sizeof(x86_aes_wide))]] = unsigned char;
	constexpr ::std::size_t blocks_per_vector{sizeof(x86_aes_wide) / 16u};
	auto const offsets{x86_aes_counters{((I % 2u == 0u) ? 0u : blocks_per_vector * index + I / 2u)...}};
	auto raw{__builtin_bit_cast(bytes, origin + offsets)};
	return []<::std::size_t... J>(bytes value, ::std::index_sequence<J...>) noexcept
	{
		return __builtin_bit_cast(x86_aes_wide, __builtin_shufflevector(value, value,
			((J % 16u < 8u) ? J : J / 16u * 16u + 23u - J % 16u)...));
	}(raw, ::std::make_index_sequence<sizeof(bytes)>{});
}
#endif

/**
 * @brief Encrypts and XORs complete sixteen-block CTR groups without a keystream buffer.
 * @details The public counter's low 64 bits must hold the complete run without carrying.
 * A declined run keeps the source, destination and counter intact for the portable path.
 * The last AES instruction feeds the XOR directly. Secret bytes never select an address.
 */
template <::std::size_t rounds>
inline ::std::size_t x86_aes_ctr_bulk(::std::uint_least8_t const *keys, ::std::byte *counter,
	::std::byte const *source, ::std::byte *destination, ::std::size_t size) noexcept
{
#ifdef FAST_IO_DETAIL_AES_VAES256
	::std::uint_least64_t words[2];
	__builtin_memcpy(words, counter, 16);
	auto low{::fast_io::big_endian(words[1])};
	auto const blocks{(size / x86_aes_group_bytes) * 16u};
	if (blocks == 0 || blocks > ::std::numeric_limits<::std::uint_least64_t>::max() - low) { return 0; }
	auto const initial{load_x86_aes_wide_key(keys)};
	auto const last{load_x86_aes_wide_key(keys + rounds * 16u)};
	constexpr auto width{sizeof(x86_aes_wide)};
	constexpr auto lanes{::std::make_index_sequence<width / sizeof(long long)>{}};
	for (auto end{low + blocks}; low != end; low += 16u, source += x86_aes_group_bytes, destination += x86_aes_group_bytes)
	{
		x86_aes_wide states[x86_aes_wide_count];
		auto const origin{x86_aes_ctr_origin(words[0], low, lanes)};
		for (unsigned i{}; i != x86_aes_wide_count; ++i)
		{
			states[i] = x86_aes_ctr_lanes(origin, i, lanes) ^ initial;
		}
		x86_aes_wide_rounds<rounds, false>(keys, states);
		for (::std::size_t i{}; i != x86_aes_wide_count; ++i)
		{
			auto const input{load_x86_aes_wide_block(source + width * i)};
			auto value{x86_aes_wide_round<false, true>(states[i], last) ^ input};
			__builtin_memcpy(destination + width * i, __builtin_addressof(value), width);
		}
	}
	auto next{::fast_io::big_endian(low)};
	__builtin_memcpy(counter + 8, __builtin_addressof(next), 8);
	return blocks * 16u;
#else
	::std::uint_least64_t words[2];
	__builtin_memcpy(words, counter, 16);
	auto low{::fast_io::big_endian(words[1])};
	auto const blocks{size / 16u};
	if (blocks == 0 || blocks > ::std::numeric_limits<::std::uint_least64_t>::max() - low) { return 0; }

	using u64x2 [[gnu::vector_size(16)]] = unsigned long long;
	using u8x16 [[gnu::vector_size(16)]] = unsigned char;
	auto const initial{load_x86_aes_block(keys)};
	auto const last{load_x86_aes_block(keys + rounds * 16u)};
	auto make_ctr128 = [&](::std::uint_least64_t c) noexcept -> x86_aes_block {
		u64x2 raw{words[0], c};
		auto bytes{__builtin_bit_cast(u8x16, raw)};
		auto swapped{__builtin_shufflevector(bytes, bytes, 0, 1, 2, 3, 4, 5, 6, 7, 15, 14, 13, 12, 11, 10, 9, 8)};
		return __builtin_bit_cast(x86_aes_block, swapped) ^ initial;
	};

	::std::size_t rem_blocks{blocks};
	while (rem_blocks >= 8u)
	{
		x86_aes_block states[8]{
			make_ctr128(low + 0u), make_ctr128(low + 1u), make_ctr128(low + 2u), make_ctr128(low + 3u),
			make_ctr128(low + 4u), make_ctr128(low + 5u), make_ctr128(low + 6u), make_ctr128(low + 7u)};
		for (::std::size_t r{1u}; r != rounds; ++r)
		{
			auto const rk{load_x86_aes_block(keys + r * 16u)};
			for (auto &st : states) { st = __builtin_ia32_aesenc128(st, rk); }
		}
		for (unsigned i{}; i != 8u; ++i)
		{
			auto const ct{__builtin_ia32_aesenclast128(states[i], last) ^ load_x86_aes_block(source + 16u * i)};
			__builtin_memcpy(destination + 16u * i, __builtin_addressof(ct), 16);
		}
		low += 8u;
		source += 128u;
		destination += 128u;
		rem_blocks -= 8u;
	}
	while (rem_blocks != 0u)
	{
		auto st{make_ctr128(low)};
		for (::std::size_t r{1u}; r != rounds; ++r)
		{
			st = __builtin_ia32_aesenc128(st, load_x86_aes_block(keys + r * 16u));
		}
		auto const ct{__builtin_ia32_aesenclast128(st, last) ^ load_x86_aes_block(source)};
		__builtin_memcpy(destination, __builtin_addressof(ct), 16);
		++low;
		source += 16u;
		destination += 16u;
		--rem_blocks;
	}
	auto next{::fast_io::big_endian(low)};
	__builtin_memcpy(counter + 8, __builtin_addressof(next), 8);
	return blocks * 16u;
#endif
}

/** @brief Handles arbitrary block counts, including zero and a final partial group of independent blocks. */
template <::std::size_t rounds, bool inverse>
inline void x86_aes_blocks(::std::uint_least8_t const *keys, ::std::byte const *from, ::std::size_t blocks, ::std::byte *to) noexcept
{
#ifdef FAST_IO_DETAIL_AES_VAES256
	while (blocks >= 16u)
	{
		x86_aes_wide_group<rounds, inverse>(keys, from, to, ::std::make_index_sequence<x86_aes_wide_count>{});
		from += x86_aes_group_bytes;
		to += x86_aes_group_bytes;
		blocks -= 16u;
	}
#endif
	while (blocks >= 4u)
	{
		x86_aes_group<rounds, inverse, 4u>(keys, from, to);
		from += 64u;
		to += 64u;
		blocks -= 4u;
	}
	while (blocks != 0u)
	{
		x86_aes_group<rounds, inverse, 1u>(keys, from, to);
		from += 16u;
		to += 16u;
		--blocks;
	}
}

} // namespace fast_io::details::aes

#undef FAST_IO_DETAIL_AES_VAES512
#undef FAST_IO_DETAIL_AES_VAES256
