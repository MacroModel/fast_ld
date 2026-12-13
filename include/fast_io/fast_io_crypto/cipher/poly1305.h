#pragma once

#include "../../fast_io_core.h"
#include "../details/target.h"
#include "../hash/word_io.h"
#include <span>

#if defined(__SIZEOF_INT128__) && SIZE_MAX > UINT32_MAX && defined(__has_builtin)
#if defined(__AVX2__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256)
#if __has_builtin(__builtin_ia32_pmuludq256) && __has_builtin(__builtin_shufflevector)
#define FAST_IO_DETAIL_POLY1305_VECTOR
#endif
#elif defined(FAST_IO_DETAIL_CRYPTO_VECTOR128) && defined(__aarch64__) && defined(__ARM_NEON) && !defined(__AARCH64EB__)
#if __has_builtin(__builtin_convertvector) && __has_builtin(__builtin_shufflevector)
#define FAST_IO_DETAIL_POLY1305_VECTOR
#endif
#endif
#endif
#ifdef FAST_IO_DETAIL_POLY1305_VECTOR
#include "poly1305_vector.h"
#endif

namespace fast_io::details
{

/**
 * @brief Evaluates Poly1305 over complete or final bounded blocks.
 * @details All key and message arithmetic uses fixed-width unsigned operations.
 * Block loops depend on the length alone. The 44/44/42-bit representation
 * folds each 132-bit wrap back by 20. The 26-bit representation instead folds
 * a 130-bit wrap by 5. Clamping bounds every product before accumulation.
 */
class poly1305_state
{
	using word = ::std::uint64_t;
#if defined(__SIZEOF_INT128__) && SIZE_MAX > UINT32_MAX
	using wide = __uint128_t;
	static constexpr unsigned limbs{3}, width{44}, high_width{42};
#else
	using wide = word;
	static constexpr unsigned limbs{5}, width{26}, high_width{26};
#endif
	static constexpr word low_mask{(word{1} << width) - 1u};
	static constexpr word high_mask{(word{1} << high_width) - 1u};
	static constexpr word wrap{20u >> (limbs == 5 ? 2u : 0u)};
	word r[limbs], h[limbs]{}, pad[2];

	/** @brief Loads two little-endian words without overreading a short final block. */
	static inline void split(word low, word high, word (&out)[limbs]) noexcept
	{
		if constexpr (limbs == 3)
		{
			out[0] = low & low_mask;
			out[1] = ((low >> 44u) | (high << 20u)) & low_mask;
			out[2] = high >> 24u;
		}
		else
		{
			out[0] = low & low_mask;
			out[1] = (low >> 26u) & low_mask;
			out[2] = ((low >> 52u) | (high << 12u)) & low_mask;
			out[3] = (high >> 14u) & low_mask;
			out[4] = high >> 40u;
		}
	}

	/** @brief Advances the polynomial once, adding its high 1 for a full block. */
	inline void block(::std::byte const *data, bool full) noexcept
	{
		word words[limbs];
		split(crypto_load_le<word>(data), crypto_load_le<word>(data + 8u), words);
		for (unsigned i{}; i != limbs; ++i) { h[i] += words[i]; }
		h[limbs - 1u] += static_cast<word>(full) << (128u - (limbs - 1u) * width);

		wide d[limbs]{};
		word folded[limbs];
		for (unsigned i{}; i != limbs; ++i) { folded[i] = wrap * r[i]; }
		for (unsigned i{}; i != limbs; ++i)
		{
			for (unsigned j{}; j <= i; ++j) { d[i] += static_cast<wide>(h[j]) * r[i - j]; }
			for (unsigned j{i + 1u}; j != limbs; ++j) { d[i] += static_cast<wide>(h[j]) * folded[i + limbs - j]; }
		}
		for (unsigned i{}; i != limbs - 1u; ++i)
		{
			d[i + 1u] += d[i] >> width;
			h[i] = static_cast<word>(d[i]) & low_mask;
		}
		h[limbs - 1u] = static_cast<word>(d[limbs - 1u]) & high_mask;
		h[0] += 5u * static_cast<word>(d[limbs - 1u] >> high_width);
		h[1] += h[0] >> width;
		h[0] &= low_mask;
	}

	/** @brief Normalizes all limbs before canonical selection or a change of radix. */
	inline void normalize() noexcept
	{
		// A second pass propagates the possible final fold of five.
		for (unsigned pass{}; pass != 2u; ++pass)
		{
			for (unsigned i{}; i != limbs - 1u; ++i)
			{
				h[i + 1u] += h[i] >> width;
				h[i] &= low_mask;
			}
			h[0] += 5u * (h[limbs - 1u] >> high_width);
			h[limbs - 1u] &= high_mask;
		}
	}

#ifdef FAST_IO_DETAIL_POLY1305_VECTOR
	/** @brief Changes the accumulator to radix 26 for complete SIMD batches and resumes in radix 44. */
	inline void absorb_vector(::std::byte const *first, ::std::byte const *last) noexcept
	{
		auto key{poly26_from_words(r[0] | (r[1] << 44u), (r[1] >> 20u) | (r[2] << 24u), 0)};
		::fast_io::secure_clear_guard erase_key{&key, 1u};
		normalize();
		auto value{poly26_from_words(h[0] | (h[1] << 44u), (h[1] >> 20u) | (h[2] << 24u), h[2] >> 40u)};
		::fast_io::secure_clear_guard erase_value{&value, 1u};
		poly1305_absorb_vector(key, value, first, last);
		auto const low{value[0] | (value[1] << 26u) | (value[2] << 52u)};
		auto const high{(value[2] >> 12u) | (value[3] << 14u) | (value[4] << 40u)};
		split(low, high, h);
		h[2] |= (value[4] >> 24u) << 40u;
	}
#endif

public:
	/** @brief Clamps the first half of the 32-byte one-time key and retains the final addition pad. */
	explicit poly1305_state(::std::byte const *key) noexcept
	{
		split(crypto_load_le<word>(key) & 0x0ffffffc0fffffffULL,
			crypto_load_le<word>(key + 8u) & 0x0ffffffc0ffffffcULL, r);
		pad[0] = crypto_load_le<word>(key + 16u);
		pad[1] = crypto_load_le<word>(key + 24u);
	}
	poly1305_state(poly1305_state const &) = delete;
	poly1305_state &operator=(poly1305_state const &) = delete;
	~poly1305_state() { ::fast_io::secure_clear(this, sizeof(*this)); }

	/** @brief Absorbs full blocks and a final partial block, optionally after RFC 8439 zero padding. */
	template <bool Pad>
	inline void absorb(::std::span<::std::byte const> input) noexcept
	{
		auto first{input.data()};
		auto size{input.size()};
#ifdef FAST_IO_DETAIL_POLY1305_VECTOR
		if (size >= 512u)
		{
			auto const batched{size & ~(poly_lane_count * 16u - 1u)};
			absorb_vector(first, first + batched);
			first += batched;
			size -= batched;
		}
#endif
		for (; size >= 16u; size -= 16u, first += 16u) { block(first, true); }
		if (size == 0) { return; }
		::std::byte tail[16]{};
		::fast_io::secure_clear_guard erase{tail, 16u};
		crypto_copy_bytes(tail, first, size);
		if constexpr (!Pad) { tail[size] = ::std::byte{1}; }
		block(tail, Pad);
	}

	/** @brief Chooses the canonical residue without control flow on the authenticator and writes a 128-bit tag. */
	inline void finish(::std::byte *out) noexcept
	{
		normalize();

		// Adding five overflows the 130-bit range exactly when h is at least p.
		word canonical[limbs];
		canonical[0] = h[0] + 5u;
		for (unsigned i{1}; i != limbs; ++i)
		{
			canonical[i] = h[i] + (canonical[i - 1u] >> width);
			canonical[i - 1u] &= low_mask;
		}
		auto mask{word{} - (canonical[limbs - 1u] >> high_width)};
#if defined(__GNUC__) || defined(__clang__)
		__asm__("" : "+r"(mask));
#else
		word volatile opaque{mask};
		mask = opaque;
#endif
		canonical[limbs - 1u] &= high_mask;
		for (unsigned i{}; i != limbs; ++i) { h[i] ^= (h[i] ^ canonical[i]) & mask; }

		word low, high;
		if constexpr (limbs == 3)
		{
			low = h[0] | (h[1] << 44u);
			high = (h[1] >> 20u) | (h[2] << 24u);
		}
		else
		{
			low = h[0] | (h[1] << 26u) | (h[2] << 52u);
			high = (h[2] >> 12u) | (h[3] << 14u) | (h[4] << 40u);
		}
		auto const sum{low + pad[0]};
		crypto_store_le(out, sum);
		crypto_store_le(out + 8u, high + pad[1] + static_cast<word>(sum < low));
		::fast_io::secure_clear_array(canonical);
	}
};

/** @brief Compares every tag byte before disclosing equality. */
inline bool poly1305_tag_equal(::std::byte const *a, ::std::byte const *b) noexcept
{
	using word = ::std::uint64_t;
	return ((crypto_load_le<word>(a) ^ crypto_load_le<word>(b)) |
		(crypto_load_le<word>(a + 8u) ^ crypto_load_le<word>(b + 8u))) == 0;
}

} // namespace fast_io::details

namespace fast_io
{

/**
 * @brief Computes the 16-byte RFC 8439 Poly1305 tag.
 * @details The key must be unique to the message. Its first half is clamped
 * internally. For a reusable encryption key, use the ChaCha20-Poly1305 AEAD.
 */
inline void poly1305_authenticate(::std::span<::std::byte const, 32> one_time_key,
	::std::span<::std::byte const> input, ::std::span<::std::byte, 16> tag) noexcept
{
	details::poly1305_state state{one_time_key.data()};
	state.absorb<false>(input);
	state.finish(tag.data());
}

/** @brief Checks a complete Poly1305 tag without an early exit on a mismatching byte. */
[[nodiscard]] inline bool poly1305_verify(::std::span<::std::byte const, 32> one_time_key,
	::std::span<::std::byte const> input, ::std::span<::std::byte const, 16> tag) noexcept
{
	::std::byte actual[16];
	::fast_io::secure_clear_guard erase{actual, 16u};
	poly1305_authenticate(one_time_key, input, actual);
	return details::poly1305_tag_equal(actual, tag.data());
}

} // namespace fast_io

#undef FAST_IO_DETAIL_POLY1305_VECTOR
