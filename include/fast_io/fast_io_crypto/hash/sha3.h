#pragma once

#include "word_io.h"
#include "../details/target.h"

namespace fast_io::details
{

inline constexpr unsigned char keccak_rotation[25]{
	0, 1, 62, 28, 27, 36, 44, 6, 55, 20, 3, 10, 43, 25, 39, 41, 45, 15, 21, 8, 18, 2, 61, 56, 14};
inline constexpr ::std::uint64_t keccak_round_constant[24]{
	0x0000000000000001ull, 0x0000000000008082ull, 0x800000000000808aull, 0x8000000080008000ull,
	0x000000000000808bull, 0x0000000080000001ull, 0x8000000080008081ull, 0x8000000000008009ull,
	0x000000000000008aull, 0x0000000000000088ull, 0x0000000080008009ull, 0x000000008000000aull,
	0x000000008000808bull, 0x800000000000008bull, 0x8000000000008089ull, 0x8000000000008003ull,
	0x8000000000008002ull, 0x8000000000000080ull, 0x000000000000800aull, 0x800000008000000aull,
	0x8000000080008081ull, 0x8000000000008080ull, 0x0000000080000001ull, 0x8000000080008008ull};

#if defined(FAST_IO_DETAIL_CRYPTO_ARM_SHA3) && \
	((defined(FAST_IO_CRYPTO_ARM_SHA3) && FAST_IO_CRYPTO_ARM_SHA3) || \
	 (!defined(FAST_IO_CRYPTO_ARM_SHA3) && (defined(__APPLE__) || (defined(__ARM_FEATURE_SME) && !defined(__ARM_FEATURE_SVE)))))
#define FAST_IO_KECCAK_ARM_SHA3
using keccak_sha3_lane [[gnu::vector_size(16)]] = ::std::uint64_t;
#endif

/** @brief Combines three Keccak words with XOR in the selected word representation. */
template <typename Word>
inline constexpr Word keccak_xor_three(Word a, Word b, Word c) noexcept
{
#ifdef FAST_IO_KECCAK_ARM_SHA3
	if constexpr (::std::same_as<Word, keccak_sha3_lane>)
	{
		Word out;
		__asm__("eor3 %0.16b, %1.16b, %2.16b, %3.16b" : "=w"(out) : "w"(a), "w"(b), "w"(c));
		return out;
	}
#endif
	return a ^ b ^ c;
}

/** @brief Computes one theta correction from the previous and next column parities. */
template <typename Word>
inline constexpr Word keccak_theta(Word previous, Word next) noexcept
{
#ifdef FAST_IO_KECCAK_ARM_SHA3
	if constexpr (::std::same_as<Word, keccak_sha3_lane>)
	{
		Word out;
		__asm__("rax1 %0.2d, %1.2d, %2.2d" : "=w"(out) : "w"(previous), "w"(next));
		return out;
	}
	else
#endif
	{
		return previous ^ ::std::rotl(next, 1);
	}
}

/** @brief Applies chi to one lane and its two cyclic row neighbors. */
template <typename Word>
inline constexpr Word keccak_chi(Word a, Word b, Word c) noexcept
{
#ifdef FAST_IO_KECCAK_ARM_SHA3
	if constexpr (::std::same_as<Word, keccak_sha3_lane>)
	{
		Word out;
		__asm__("bcax %0.16b, %1.16b, %2.16b, %3.16b" : "=w"(out) : "w"(a), "w"(c), "w"(b));
		return out;
	}
#endif
	return a ^ (~b & c);
}

/** @brief Applies the fixed inverse rho/pi routing to one destination lane. */
template <::std::size_t To, typename Word>
inline constexpr Word keccak_routed(Word const *a, Word const *d) noexcept
{
	constexpr auto x{(3u * (To / 5u) + To % 5u) % 5u};
	constexpr auto from{x + 5u * (To % 5u)};
	constexpr auto rotate{keccak_rotation[from]};
#ifdef FAST_IO_KECCAK_ARM_SHA3
	if constexpr (::std::same_as<Word, keccak_sha3_lane>)
	{
		Word out;
		__asm__("xar %0.2d, %1.2d, %2.2d, #%c3"
			: "=w"(out) : "w"(a[from]), "w"(d[x]), "i"((64u - rotate) % 64u));
		return out;
	}
	else
#endif
	{
		return ::std::rotl(a[from] ^ d[x], rotate);
	}
}

/** @brief Applies rho, pi and chi to one row and immediately publishes its five lanes. */
template <::std::size_t Row, typename Word>
inline constexpr void keccak_row(Word const *a, Word const *d, Word *out) noexcept
{
	constexpr auto base{Row * 5u};
	auto const b0{keccak_routed<base>(a, d)}, b1{keccak_routed<base + 1u>(a, d)};
	auto const b2{keccak_routed<base + 2u>(a, d)}, b3{keccak_routed<base + 3u>(a, d)};
	auto const b4{keccak_routed<base + 4u>(a, d)};
	out[base] = keccak_chi(b0, b1, b2);
	out[base + 1u] = keccak_chi(b1, b2, b3);
	out[base + 2u] = keccak_chi(b2, b3, b4);
	out[base + 3u] = keccak_chi(b3, b4, b0);
	out[base + 4u] = keccak_chi(b4, b0, b1);
}

/** @brief Computes a Keccak round in a separate state so that completed rows can be stored immediately. */
template <typename Word>
#ifdef FAST_IO_KECCAK_ARM_SHA3
[[gnu::always_inline]]
#endif
inline constexpr void keccak_round_to(Word const (&a)[25], Word (&out)[25], Word rc) noexcept
{
	Word const c[5]{
		keccak_xor_three(keccak_xor_three(a[0], a[5], a[10]), a[15], a[20]),
		keccak_xor_three(keccak_xor_three(a[1], a[6], a[11]), a[16], a[21]),
		keccak_xor_three(keccak_xor_three(a[2], a[7], a[12]), a[17], a[22]),
		keccak_xor_three(keccak_xor_three(a[3], a[8], a[13]), a[18], a[23]),
		keccak_xor_three(keccak_xor_three(a[4], a[9], a[14]), a[19], a[24])};
	Word const d[5]{keccak_theta(c[4], c[1]), keccak_theta(c[0], c[2]), keccak_theta(c[1], c[3]),
		keccak_theta(c[2], c[4]), keccak_theta(c[3], c[0])};
	keccak_row<0>(a, d, out);
	keccak_row<1>(a, d, out);
	keccak_row<2>(a, d, out);
	keccak_row<3>(a, d, out);
	keccak_row<4>(a, d, out);
	out[0] ^= rc;
}

#ifdef FAST_IO_KECCAK_ARM_SHA3
/**
 * @brief Uses Arm SHA3 instructions for a complete Keccak-f[1600] permutation.
 * @details Each state word occupies one 64-bit lane. The other lane is zero.
 * Theta, rho/pi, chi and iota use the fixed routes and constants of the scalar
 * permutation. All addresses and loop bounds are independent of the state.
 */
[[gnu::noinline]] inline void keccak_permute_arm(::std::uint64_t (&a)[25]) noexcept
{
	keccak_sha3_lane state[25], temporary[25];
	for (unsigned i{}; i != 25; ++i) { state[i] = keccak_sha3_lane{a[i], 0}; }
	for (unsigned round{}; round != 24; round += 2)
	{
		keccak_round_to(state, temporary, keccak_sha3_lane{keccak_round_constant[round], 0});
		keccak_round_to(temporary, state, keccak_sha3_lane{keccak_round_constant[round + 1u], 0});
	}
	for (unsigned i{}; i != 25; ++i) { a[i] = state[i][0]; }
}
#endif

/** @brief Alternates round input and output to keep each row's intermediates short lived. */
inline constexpr void keccak_permute(::std::uint64_t (&a)[25]) noexcept
{
#ifdef FAST_IO_KECCAK_ARM_SHA3
	if (!::std::is_constant_evaluated())
	{
		keccak_permute_arm(a);
		return;
	}
#endif
	::std::uint64_t temporary[25];
	for (unsigned round{}; round != 24; round += 2)
	{
		keccak_round_to(a, temporary, keccak_round_constant[round]);
		keccak_round_to(temporary, a, keccak_round_constant[round + 1u]);
	}
}

#undef FAST_IO_KECCAK_ARM_SHA3

template <::std::size_t Bytes>
class basic_sha3_context;

/**
 * @brief Byte-aligned FIPS 202 sponge shared by the SHA-3 and SHAKE interfaces.
 * @details Rate, domain suffix and the number of rounds are fixed by the interface. The permutation
 * addresses depend only on the round index. This state does not add message authentication.
 */
template <::std::size_t Rate, unsigned Domain>
class keccak_sponge
{
	template <::std::size_t Bytes>
	friend class basic_sha3_context;

	::std::uint64_t state[25]{};
	::std::byte buffer[Rate];
	::std::size_t used{};
	bool finalized{};

	/** @brief Absorbs an entire rate block and immediately permutes the combined state. */
	inline constexpr void absorb(::std::byte const *in) noexcept
	{
		for (::std::size_t i{}; i != Rate / 8; ++i)
		{
			state[i] ^= crypto_load_le<::std::uint64_t>(in + 8 * i);
		}
		keccak_permute(state);
	}

	/** @brief Gives a fixed SHA-3 digest access to the first rate block only. */
	inline constexpr void digest(::std::byte *dest, ::std::size_t bytes) const noexcept
	{
		if (!finalized || bytes > Rate) [[unlikely]] { ::fast_io::fast_terminate(); }
		crypto_extract_le(state, 0, dest, bytes);
	}

public:
	/** @brief Clears the sponge and returns to the input phase. */
	inline constexpr void reset() noexcept
	{
		for (auto &lane : state) { lane = 0; }
		used = 0;
		finalized = false;
	}

	/** @brief Absorbs a byte range without allocating or retaining the caller's storage. */
	inline constexpr void update(::std::byte const *first, ::std::byte const *last) noexcept
	{
		if (first == last) { return; }
		if (finalized) [[unlikely]] { ::fast_io::fast_terminate(); }
		auto size{static_cast<::std::size_t>(last - first)};
		if (used != 0)
		{
			auto const room{Rate - used};
			if (size < room)
			{
				crypto_copy_bytes(buffer + used, first, size);
				used += size;
				return;
			}
			crypto_copy_bytes(buffer + used, first, room);
			absorb(buffer);
			first += room;
			size -= room;
		}
		while (size >= Rate)
		{
			absorb(first);
			first += Rate;
			size -= Rate;
		}
		crypto_copy_bytes(buffer, first, size);
		used = size;
	}

	/** @brief Applies the public domain suffix and the final pad10*1 bit exactly once. */
	inline constexpr void do_final() noexcept
	{
		if (finalized) { return; }
		::fast_io::none_secure_clear(buffer + used, Rate - used);
		buffer[used] = static_cast<::std::byte>(Domain);
		buffer[Rate - 1] |= ::std::byte{128};
		absorb(buffer);
		used = 0;
		finalized = true;
	}

	/** @brief Consumes XOF output in order. Subsequent calls resume at the next byte. */
	inline constexpr void squeeze(::std::byte *first, ::std::byte *last) noexcept
	{
		if (first == last) { return; }
		do_final();
		auto size{static_cast<::std::size_t>(last - first)};
		while (size != 0)
		{
			if (used == Rate)
			{
				keccak_permute(state);
				used = 0;
			}
			auto const available{Rate - used};
			auto const count{size < available ? size : available};
			crypto_extract_le(state, used, first, count);
			used += count;
			first += count;
			size -= count;
		}
	}
};

/** @brief Provides the fixed SHA-3 digest lifecycle and output-device customization. */
template <::std::size_t Bytes>
class basic_sha3_context
{
	keccak_sponge<200 - 2 * Bytes, 0x06> sponge;

public:
	static inline constexpr ::std::size_t digest_size{Bytes};
	/** @brief Restores the empty-message state. */
	inline constexpr void reset() noexcept { sponge.reset(); }
	/** @brief Absorbs a byte range before finalization. */
	inline constexpr void update(::std::byte const *first, ::std::byte const *last) noexcept { sponge.update(first, last); }
	/** @brief Applies SHA-3 domain separation and padding. */
	inline constexpr void do_final() noexcept { sponge.do_final(); }
	/** @brief Writes the fixed-size digest after finalization. */
	inline constexpr void digest_to_byte_ptr(::std::byte *out) const noexcept { sponge.digest(out, Bytes); }
};

/** @brief Certifies that SHA-3 absorption completes entirely in the caller's memory. */
template <::std::size_t Bytes>
inline constexpr ::std::true_type hash_update_immediate_define(io_type_t<basic_sha3_context<Bytes>>) noexcept { return {}; }

/** @brief Certifies that a SHAKE sponge absorbs input immediately. */
template <::std::size_t Rate, unsigned Domain>
inline constexpr ::std::true_type hash_update_immediate_define(io_type_t<keccak_sponge<Rate, Domain>>) noexcept { return {}; }

} // namespace fast_io::details

namespace fast_io
{

using sha3_224_context = details::basic_sha3_context<28>;
using sha3_256_context = details::basic_sha3_context<32>;
using sha3_384_context = details::basic_sha3_context<48>;
using sha3_512_context = details::basic_sha3_context<64>;
using shake128_context = details::keccak_sponge<168, 0x1f>;
using shake256_context = details::keccak_sponge<136, 0x1f>;

} // namespace fast_io
