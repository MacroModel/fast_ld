#pragma once

#include "chacha20.h"
#include "poly1305.h"

#if defined(__AVX2__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256)
#define FAST_IO_DETAIL_CHACHA_SHORT_AEAD
#endif

namespace fast_io::details
{

/** @brief Appends the public little-endian lengths to the padded authentication input. */
inline void chacha_finish_tag(poly1305_state &auth, ::std::size_t aad,
	::std::size_t text, ::std::byte *tag) noexcept
{
	::std::byte lengths[16];
	crypto_store_le(lengths, static_cast<::std::uint64_t>(aad));
	crypto_store_le(lengths + 8u, static_cast<::std::uint64_t>(text));
	auth.absorb<true>(lengths);
	auth.finish(tag);
}

#ifdef FAST_IO_DETAIL_CHACHA_SHORT_AEAD
/**
 * @brief Seals or opens at most one complete ChaCha20 payload block.
 * @details The key and keystream are computed together, and the addressable
 * material is wiped. Associated data is absorbed before any output updates.
 * Opening verifies the complete tag before the first plaintext write.
 */
template <bool Open>
#if __has_cpp_attribute(gnu::noinline)
[[gnu::noinline]]
#endif
inline bool chacha_short_aead(chacha_state const &state, ::std::span<::std::byte const> aad,
	::std::byte const *source, ::std::byte *out, ::std::size_t size) noexcept
{
	::std::byte material[96];
	::fast_io::secure_clear_guard erase{material, 96u};
	chacha_short_aead_material(state, material);
	poly1305_state auth{material};
	auth.absorb<true>(aad);
	if constexpr (Open)
	{
		auth.absorb<true>({source, size});
		chacha_finish_tag(auth, aad.size(), size, material);
		if (!poly1305_tag_equal(material, source + size)) { return false; }
	}
	for (::std::size_t i{}; i != size; ++i) { out[i] = source[i] ^ material[32u + i]; }
	if constexpr (!Open)
	{
		auth.absorb<true>({out, size});
		chacha_finish_tag(auth, aad.size(), size, out + size);
	}
	return true;
}
#endif

} // namespace fast_io::details

namespace fast_io
{

/**
 * @brief Authenticated ChaCha20 encryption with the RFC 8439 or extended nonce format.
 * @details NonceBytes is 12 for RFC 8439 or 24 for XChaCha20-Poly1305.
 * A nonce must never be reused with the same key. XChaCha20 derives a
 * subkey with HChaCha20 and forms the IETF nonce from four zero bytes
 * followed by the final eight nonce bytes. Counter zero generates the
 * one-time Poly1305 key, and message encryption starts at counter one.
 * The complete tag is verified before decrypting any bytes. Cipher and
 * authenticator control flow and addresses are independent of the key and
 * data, apart from the final authentication decision. Lengths are public.
 */
template <::std::size_t NonceBytes>
	requires (NonceBytes == 12u || NonceBytes == 24u)
class basic_chacha20_poly1305_key
{
	using bytes_view = ::std::span<::std::byte const>;
	details::chacha_word words[8];

	/** @brief Prepares counter zero, reducing a 192-bit nonce with HChaCha20 when selected. */
	inline details::chacha_state initialize(::std::span<::std::byte const, NonceBytes> nonce) const noexcept
	{
		using namespace details;
		auto state{chacha_initialize(words, nonce.data(), 0)};
		if constexpr (NonceBytes == 24u)
		{
			for (unsigned i{}; i != 4u; ++i) { state[12u + i] = crypto_load_le<chacha_word>(nonce.data() + 4u * i); }
			::std::byte subkey[32];
			::fast_io::secure_clear_guard erase{subkey, 32u};
			chacha_block<true>(state, subkey);
			for (unsigned i{}; i != 8u; ++i) { state[4u + i] = crypto_load_le<chacha_word>(subkey + 4u * i); }
			state[12] = state[13] = 0;
			state[14] = crypto_load_le<chacha_word>(nonce.data() + 16u);
			state[15] = crypto_load_le<chacha_word>(nonce.data() + 20u);
		}
		return state;
	}

	/** @brief Validates the RFC length fields, counter range and permitted overlap. */
	static inline bool shape(bytes_view source, bytes_view destination, ::std::size_t text, bytes_view aad) noexcept
	{
		if constexpr (sizeof(::std::size_t) > sizeof(::std::uint64_t))
		{
			if (aad.size() > (::std::numeric_limits<::std::uint64_t>::max)()) { return false; }
		}
		return details::chacha_can_xor(text, 1) &&
			(source.data() == destination.data() || !details::crypto_ranges_overlap(source, destination));
	}

public:
	static inline constexpr ::std::size_t key_size{32}, nonce_size{NonceBytes}, tag_size{16};

	/** @brief Decodes a fixed-size secret and retains no borrow of the caller's storage. */
	explicit basic_chacha20_poly1305_key(::std::span<::std::byte const, key_size> key) noexcept
	{
		for (unsigned i{}; i != 8u; ++i)
		{
			words[i] = details::crypto_load_le<details::chacha_word>(key.data() + 4u * i);
		}
	}
	basic_chacha20_poly1305_key(basic_chacha20_poly1305_key const &) = delete;
	basic_chacha20_poly1305_key &operator=(basic_chacha20_poly1305_key const &) = delete;
	~basic_chacha20_poly1305_key() { ::fast_io::secure_clear_array(words); }

	/** @brief Seals into exactly plaintext.size()+16 bytes, allowing exact in-place encryption. */
	[[nodiscard]] bool try_seal(::std::span<::std::byte const, nonce_size> nonce, bytes_view aad,
		bytes_view plain, ::std::span<::std::byte> out) const noexcept
	{
		if (out.size() < tag_size || out.size() - tag_size != plain.size() || !shape(plain, out, plain.size(), aad))
		{
			return false;
		}
		auto state{initialize(nonce)};
		::fast_io::secure_clear_guard erase_state{&state, 1u};
#ifdef FAST_IO_DETAIL_CHACHA_SHORT_AEAD
		if (!plain.empty() && plain.size() <= 64u)
		{
			return details::chacha_short_aead<false>(state, aad, plain.data(), out.data(), plain.size());
		}
#endif
		::std::byte first[64];
		::fast_io::secure_clear_guard erase_first{first, 64u};
		details::chacha_block(state, first);
		details::poly1305_state auth{first};
		auth.absorb<true>(aad);
		state[12] = 1u;
		details::chacha_xor(state, plain.data(), out.data(), plain.size());
		auth.absorb<true>(out.first(plain.size()));
		details::chacha_finish_tag(auth, aad.size(), plain.size(), out.data() + plain.size());
		return true;
	}

	/** @brief Opens a complete ciphertext and tag, leaving output untouched on any failure. */
	[[nodiscard]] bool try_open(::std::span<::std::byte const, nonce_size> nonce, bytes_view aad,
		bytes_view sealed, ::std::span<::std::byte> out) const noexcept
	{
		if (sealed.size() < tag_size || sealed.size() - tag_size != out.size() || !shape(sealed, out, out.size(), aad))
		{
			return false;
		}
		auto state{initialize(nonce)};
		::fast_io::secure_clear_guard erase_state{&state, 1u};
#ifdef FAST_IO_DETAIL_CHACHA_SHORT_AEAD
		if (!out.empty() && out.size() <= 64u)
		{
			return details::chacha_short_aead<true>(state, aad, sealed.data(), out.data(), out.size());
		}
#endif
		::std::byte first[64];
		::fast_io::secure_clear_guard erase_first{first, 64u};
		details::chacha_block(state, first);
		details::poly1305_state auth{first};
		auth.absorb<true>(aad);
		auth.absorb<true>(sealed.first(out.size()));
		details::chacha_finish_tag(auth, aad.size(), out.size(), first);
		if (!details::poly1305_tag_equal(first, sealed.data() + out.size())) { return false; }
		state[12] = 1u;
		details::chacha_xor(state, sealed.data(), out.data(), out.size());
		return true;
	}
};

using chacha20_poly1305_key = basic_chacha20_poly1305_key<12>;
using xchacha20_poly1305_key = basic_chacha20_poly1305_key<24>;

} // namespace fast_io

#ifdef FAST_IO_DETAIL_CHACHA_SHORT_AEAD
#undef FAST_IO_DETAIL_CHACHA_SHORT_AEAD
#endif
