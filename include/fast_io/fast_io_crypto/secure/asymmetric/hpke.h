#pragma once
/** @file RFC 9180 base-mode HPKE with DHKEM(X25519, HKDF-SHA256), HKDF-SHA256 and AES-128-GCM. */
#include "../../manipulators.h"
#include "public_key.h"
#include <vector>
#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure
{
namespace details
{
inline constexpr char8_t hpke_kem_suite[]{u8"KEM\x00\x20"};
inline constexpr char8_t hpke_suite[]{u8"HPKE\x00\x20\x00\x01\x00\x01"};

template <typename... Parts>
FAST_IO_GNU_ALWAYS_INLINE inline void hpke_extract(::std::byte *out,bytes_view salt,bytes_view suite,bytes_view label,Parts const &...parts) noexcept
{ sha256_hmac(salt,out,label_bytes(u8"HPKE-v1"),suite,label,parts...); }

template <typename... Parts>
FAST_IO_GNU_HOT inline void hpke_expand_unchecked(::std::span<::std::byte> out,bytes_view prk,bytes_view suite,bytes_view label,Parts const &...parts) noexcept
{
	::std::byte length[]{static_cast<::std::byte>(out.size() >> 8u),static_cast<::std::byte>(out.size() & 255u)};
	private_bytes<32> block;
	bytes_view previous{};
	for (unsigned i{1}; !out.empty(); ++i)
	{
		::std::byte counter{static_cast<::std::byte>(i)};
		sha256_hmac(prk,block.value.data(),previous,length,label_bytes(u8"HPKE-v1"),suite,label,parts...,bytes_view{&counter,1});
		previous = block.value;
		auto size{out.size() < 32 ? out.size() : 32u};
		::fast_io::freestanding::my_memcpy(out.data(),block.value.data(),size);
		out = out.subspan(size);
	}
}

template <typename... Parts>
inline void hpke_expand(::std::span<::std::byte> out,bytes_view prk,bytes_view suite,bytes_view label,Parts const &...parts)
#if !defined(FAST_IO_CPP_EXCEPTIONS)
	noexcept
#endif
{
	check(out.size() <= 255u*32u,errc::configuration);
	hpke_expand_unchecked(out,prk,suite,label,parts...);
}

struct hpke_material
{
	x25519_public_key encapsulation;
	private_bytes<16> key;
	private_bytes<12> nonce;
	private_bytes<32> exporter;
};

/** @brief Executes the RFC 9180 Base-mode key schedule without exception unwinding across intermediate secrets. */
FAST_IO_GNU_HOT inline hpke_material hpke_derive_material(bytes_view dh,
	x25519_public_key const &enc,x25519_public_key const &recipient,bytes_view info) noexcept
{
	private_bytes<32> prk,shared,secret;
	auto kem{label_bytes(hpke_kem_suite)}, suite{label_bytes(hpke_suite)};
	hpke_extract(prk.value.data(),{},kem,label_bytes(u8"eae_prk"),dh);
	hpke_expand_unchecked(shared.value,prk.value,kem,label_bytes(u8"shared_secret"),enc,recipient);
	::std::byte context[65]{};
	hpke_extract(context+1,{},suite,label_bytes(u8"psk_id_hash"));
	hpke_extract(context+33,{},suite,label_bytes(u8"info_hash"),info);
	hpke_extract(secret.value.data(),shared.value,suite,label_bytes(u8"secret"));
	hpke_material material{enc,{},{},{}};
	hpke_expand_unchecked(material.key.value,secret.value,suite,label_bytes(u8"key"),context);
	hpke_expand_unchecked(material.nonce.value,secret.value,suite,label_bytes(u8"base_nonce"),context);
	hpke_expand_unchecked(material.exporter.value,secret.value,suite,label_bytes(u8"exp"),context);
	::fast_io::secure_clear_array(context);
	return material;
}

inline hpke_material hpke_schedule(x25519_private_key const &own,x25519_public_key const &peer,
	x25519_public_key const &enc,x25519_public_key const &recipient,bytes_view info)
{
	private_bytes<32> dh;
	own.agree(peer,dh.value);
	return hpke_derive_material(dh.value,enc,recipient,info);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool hpke_overlap(bytes_view a,bytes_view b) noexcept
{
	if (a.empty() || b.empty()) return false;
	::std::less<::std::byte const *> less;
	return less(a.data(),b.data()+b.size()) && less(b.data(),a.data()+a.size());
}
} // namespace details

/** @brief Ordered HPKE context. The sender transmits encapsulated_key() once, and each application supplies its message boundaries. */
template <bool Sender>
class basic_hpke_context
{
	x25519_public_key enc;
	details::aes128gcm_key cipher;
	details::private_bytes<12> nonce;
	details::private_bytes<32> exporter;
	::std::uint_least64_t sequence{}, blocks{};

	explicit basic_hpke_context(details::hpke_material &&material) noexcept
		: enc(material.encapsulation), cipher(material.key.value.data()), nonce(::std::move(material.nonce)),
		  exporter(::std::move(material.exporter)) {}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE bool begin_message(::std::size_t size, details::bytes_view aad, unsigned char (&iv)[12]) noexcept
	{
		constexpr ::std::uint_least64_t block_budget{1ULL << 32u};
		if (size > (1ULL << 36u)-32u || aad.size() > (1ULL << 36u)) return false;
		auto cost{2u + (static_cast<::std::uint_least64_t>(size)+15u)/16u + (static_cast<::std::uint_least64_t>(aad.size())+15u)/16u};
		if (cost > block_budget - blocks) return false;
		blocks += cost;
		::fast_io::freestanding::my_memcpy(iv,nonce.value.data(),12);
		auto seq{sequence};
		for (unsigned i{}; i != 8; ++i, seq >>= 8u) iv[11-i] ^= static_cast<unsigned char>(seq);
		return true;
	}

public:
	basic_hpke_context(basic_hpke_context const &) = delete;
	basic_hpke_context &operator=(basic_hpke_context const &) = delete;
	~basic_hpke_context() noexcept = default;

	[[nodiscard]] static basic_hpke_context setup(x25519_public_key const &recipient,details::bytes_view info = {}) requires Sender
	{
		auto ephemeral{x25519_private_key::generate()};
		return basic_hpke_context{details::hpke_schedule(ephemeral,recipient,ephemeral.public_key(),recipient,info)};
	}
	[[nodiscard]] static basic_hpke_context setup(x25519_private_key const &recipient,x25519_public_key const &encapsulation,
		details::bytes_view info = {}) requires (!Sender)
	{
		return basic_hpke_context{details::hpke_schedule(recipient,encapsulation,encapsulation,recipient.public_key(),info)};
	}
	[[nodiscard]] x25519_public_key const &encapsulated_key() const noexcept { return enc; }

	/** @brief Non-throwing HPKE seal that wipes its derived per-message IV in-frame. */
	[[nodiscard]] FAST_IO_GNU_HOT ::std::optional<errc> try_seal(details::bytes_view aad,details::bytes_view plain,
		::std::span<::std::byte> out) noexcept requires Sender
	{
		if (out.size() < 16 || out.size()-16 != plain.size() ||
			(out.data()!=plain.data() && details::hpke_overlap(out,plain)) || details::hpke_overlap(out,aad))
		{
			return errc::configuration;
		}
		unsigned char iv[12];
		if (!begin_message(plain.size(),aad,iv)) return errc::usage_limit;
		auto dest{details::octets(out.data())};
		cipher.seal(iv,details::octets(plain.data()),plain.size(),dest,dest+plain.size(),aad);
		::fast_io::secure_clear_array(iv);
		++sequence;
		return {};
	}

	/** @brief Seals into a destination of exactly plaintext.size()+16 bytes. Exact in-place encryption is supported. */
	void seal(details::bytes_view aad,details::bytes_view plain,::std::span<::std::byte> out) requires Sender
	{
		if (auto error{try_seal(aad,plain,out)}) [[unlikely]] details::fail(*error);
	}

	/** @brief Verifies the full tag before writing. A failed authentication leaves the output and sequence unchanged. */
	[[nodiscard]] FAST_IO_GNU_HOT ::std::optional<errc> try_open(details::bytes_view aad,details::bytes_view ciphertext,
		::std::span<::std::byte> out) noexcept requires (!Sender)
	{
		if (ciphertext.size() < 16) return errc::invalid_message;
		if (ciphertext.size()-16 != out.size() || (out.data()!=ciphertext.data() && details::hpke_overlap(out,ciphertext)))
			return errc::configuration;
		unsigned char iv[12];
		if (!begin_message(out.size(),aad,iv)) return errc::usage_limit;
		auto data{details::octets(ciphertext.data())};
		bool const ok{cipher.try_open(iv,data,out.size(),data+out.size(),details::octets(out.data()),aad)};
		::fast_io::secure_clear_array(iv);
		if (!ok) return errc::authentication;
		++sequence;
		return {};
	}

	void open(details::bytes_view aad,details::bytes_view ciphertext,::std::span<::std::byte> out) requires (!Sender)
	{
		if (auto error{try_open(aad,ciphertext,out)}) [[unlikely]] details::fail(*error);
	}
	void export_secret(details::bytes_view context,::std::span<::std::byte> out) const
	{
		details::check(!details::hpke_overlap(context,out),errc::configuration);
		details::hpke_expand(out,exporter.value,details::label_bytes(details::hpke_suite),details::label_bytes(u8"sec"),context);
	}
};
using hpke_sender = basic_hpke_context<true>;
using hpke_recipient = basic_hpke_context<false>;
} // namespace fast_io::secure

namespace fast_io::manipulators
{
/** @brief Owns one RFC 9180 ciphertext and its full tag. Its sender advances only when the field is constructed. */
class hpke_sealed_message
{
	::std::vector<::std::byte> ciphertext;
public:
	using manip_tag = manip_tag_t;
	hpke_sealed_message(secure::hpke_sender &sender,secure::details::bytes_view aad,secure::details::bytes_view plain)
	{
		secure::details::check(secure::gcm_record_size_fits(plain.size(),aad.size()) && aad.size() <= (1ULL << 36u),
			secure::errc::usage_limit);
		ciphertext.resize(plain.size()+16u);
		sender.seal(aad,plain,ciphertext);
	}
	hpke_sealed_message(hpke_sealed_message const &) = default;
	hpke_sealed_message &operator=(hpke_sealed_message const &) = default;
	hpke_sealed_message(hpke_sealed_message &&) noexcept = default;
	hpke_sealed_message &operator=(hpke_sealed_message &&) noexcept = default;
	~hpke_sealed_message() noexcept = default;
	[[nodiscard]] secure::details::bytes_view bytes() const noexcept { return ciphertext; }
};

[[nodiscard]] inline hpke_sealed_message hpke_seal(secure::hpke_sender &sender,
	secure::details::bytes_view aad,secure::details::bytes_view plaintext)
{ return hpke_sealed_message{sender,aad,plaintext}; }

template <secure::details::octet_character Char>
inline ::std::size_t print_reserve_size(io_reserve_type_t<Char,hpke_sealed_message>,hpke_sealed_message const &message) noexcept
{ return message.bytes().size(); }
template <secure::details::octet_character Char>
inline Char *print_reserve_define(io_reserve_type_t<Char,hpke_sealed_message>,Char *out,hpke_sealed_message const &message) noexcept
{
	auto bytes{message.bytes()};
	if (bytes.empty()) return out;
	::std::memcpy(out,bytes.data(),bytes.size());
	return out+bytes.size();
}

/** @brief Binds the next message in an existing Base-mode recipient context. The caller frames size+16 octets,
 * keeps the recipient, AAD and destination alive until completion, and arranges the encapsulated key separately.
 * Authentication commits the destination and advances the sequence. Base mode provides no sender identity.
 */
struct hpke_open_target
{
	using manip_tag = manip_tag_t;
	secure::hpke_recipient *recipient;
	secure::details::bytes_view aad;
	::std::span<::std::byte> destination;
};
[[nodiscard]] inline hpke_open_target hpke_open(secure::hpke_recipient &recipient,secure::details::bytes_view aad,
	::std::span<::std::byte> destination) noexcept
{ return {__builtin_addressof(recipient),aad,destination}; }

template <secure::details::octet_character Char>
inline constexpr auto scan_context_type(io_reserve_type_t<Char,hpke_open_target>) noexcept { return io_type<basic_gcm_scan_state<Char>>; }
template <secure::details::octet_character Char>
inline constexpr ::std::true_type scan_context_result_in_range(io_reserve_type_t<Char,hpke_open_target>) noexcept { return {}; }
template <secure::details::octet_character Char>
inline parse_result<Char const *> scan_context_define(io_reserve_type_t<Char,hpke_open_target>,basic_gcm_scan_state<Char> &state,
	Char const *first,Char const *last,hpke_open_target const &value) noexcept
{
	if (!secure::gcm_record_size_fits(value.destination.size(),value.aad.size()) || value.aad.size() > (1ULL << 36u))
		return {first,parse_code::overflow};
	return scan_authenticated_field(state,first,last,value.destination,[&](auto source,auto,auto size) noexcept {
		auto error{value.recipient->try_open(value.aad,{reinterpret_cast<::std::byte const *>(source),size+16u},value.destination)};
		if (!error) return parse_code::ok;
		return *error == secure::errc::usage_limit ? parse_code::overflow : parse_code::invalid;
	});
}
template <secure::details::octet_character Char>
inline constexpr parse_code scan_context_eof_define(io_reserve_type_t<Char,hpke_open_target>,basic_gcm_scan_state<Char> &state,
	hpke_open_target const &value) noexcept
{
	if (!secure::gcm_record_size_fits(value.destination.size(),value.aad.size()) || value.aad.size() > (1ULL << 36u))
		return parse_code::overflow;
	return state.used ? parse_code::invalid : parse_code::end_of_file;
}
}

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"
