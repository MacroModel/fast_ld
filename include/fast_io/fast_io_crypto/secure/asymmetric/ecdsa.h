#pragma once

#include "ecdsa_math.h"
#include "../entropy.h"
#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure
{

/** @brief Uncompressed SEC 1 public point, including the leading 04 octet. */
template <ecdsa_curve Curve>
using ecdsa_public_key = ::std::array<::std::byte, 1 + 2 * details::ecdsa_parameters<Curve>::bytes>;
/** @brief IEEE P1363 signature with two fixed-width unsigned big-endian integers. */
template <ecdsa_curve Curve>
using ecdsa_signature = ::std::array<::std::byte, 2 * details::ecdsa_parameters<Curve>::bytes>;

namespace details
{

/** @brief Owns the RFC 6979 HMAC state and the encoded private key used to initialize it. */
template <ecdsa_curve Curve>
class ecdsa_nonce
{
	using math = ecdsa_math<Curve>;
	using params = typename math::params;
	using hash = typename params::hash;
	using number = typename math::number;
	static inline constexpr ::std::size_t hash_bytes{hash::digest_size};
	private_bytes<hash_bytes> k, v;

	/** @brief Updates K with the given domain byte and already encoded input values. */
	template <typename... Parts>
	inline void rekey(::std::byte octet, Parts const &...parts) noexcept
	{
		fixed_hash_hmac<hash, params::hash_block_size>(k.value, k.value.data(), v.value, bytes_view{&octet, 1}, parts...);
		advance();
	}

	/** @brief Generates the next HMAC output block in place. */
	inline void advance() noexcept
	{
		fixed_hash_hmac<hash, params::hash_block_size>(k.value, v.value.data(), v.value);
	}

public:
	/** @brief Seeds K and V with int2octets(x) and bits2octets(H(m)). */
	explicit ecdsa_nonce(number const &secret, number const &z) noexcept
	{
		private_bytes<params::bytes> x_octets, z_octets;
		nat_to_be(secret, x_octets.value.data(), params::bytes);
		nat_to_be(z, z_octets.value.data(), params::bytes);
		v.value.fill(::std::byte{1});
		rekey(::std::byte{0}, x_octets.value, z_octets.value);
		rekey(::std::byte{1}, x_octets.value, z_octets.value);
	}

	/** @brief Returns RFC 6979's next candidate before the required scalar-range test. */
	inline number candidate() noexcept
	{
		private_bytes<params::bytes> material;
		::std::size_t position{};
		while (position != params::bytes)
		{
			advance();
			auto const remaining{params::bytes - position};
			auto const copied{remaining < hash_bytes ? remaining : hash_bytes};
			::fast_io::freestanding::my_memcpy(material.value.data() + position, v.value.data(), copied);
			position += copied;
		}
		return math::leftmost_bits(material.value.data(), params::bytes);
	}

	/** @brief Performs the prescribed RFC 6979 transition after a rejected candidate. */
	inline void retry() noexcept { rekey(::std::byte{}); }
};

/** @brief Computes the curve's selected message hash and reduces the truncated integer modulo n. */
template <ecdsa_curve Curve>
inline auto ecdsa_message_number(bytes_view message) noexcept
{
	using math = ecdsa_math<Curve>;
	using hash = typename math::params::hash;
	hash h;
	::fast_io::none_secure_clear(reinterpret_cast<::std::byte *>(__builtin_addressof(h)), sizeof(h));
	h.reset();
	::fast_io::secure_clear_guard erase_h{&h, 1};
	private_bytes<hash::digest_size> digest;
	hash_part(h, message);
	h.do_final();
	h.digest_to_byte_ptr(digest.value.data());
	return math::order.reduce_once(math::leftmost_bits(digest.value.data(), digest.value.size()));
}

/** @brief Consumes a canonical positive DER INTEGER into a fixed-width output integer. */
template <::std::size_t Width>
inline bool ecdsa_der_integer(bytes_view &input, ::std::byte *out) noexcept
{
	if (input.size() < 3 || input[0] != ::std::byte{2}) { return false; }
	auto size{::std::to_integer<::std::size_t>(input[1])};
	if (size == 0 || size > Width + 1 || size > input.size() - 2) { return false; }
	auto first{input.data() + 2};
	if ((first[0] & ::std::byte{128}) != ::std::byte{}) { return false; }
	input = input.subspan(size + 2);
	if (size > 1 && first[0] == ::std::byte{})
	{
		if ((first[1] & ::std::byte{128}) == ::std::byte{}) { return false; }
		++first;
		--size;
	}
	if (size > Width) { return false; }
	::fast_io::none_secure_clear(out, Width - size);
	::fast_io::freestanding::my_memcpy(out + Width - size, first, size);
	return true;
}

} // namespace details

/**
 * @brief Owns a validated private scalar for a NIST ECDSA signing key.
 * @details Signatures use RFC 6979 with SHA-256, SHA-384 or SHA-512 for P-256,
 * P-384 or P-521 respectively. Scalar multiplication and inversion use fixed-limb
 * operations without scalar-indexed memory loads. RFC 6979 retries invalid nonces
 * and the exceptional zero signature coordinates. Owning scalar and HMAC buffers
 * are erased on destruction. Copying is disabled.
 */
template <ecdsa_curve Curve>
class ecdsa_signing_key
{
	using math = details::ecdsa_math<Curve>;
	using params = typename math::params;
	using number = typename math::number;
	number scalar;
	ecdsa_public_key<Curve> key{};
	bool active{true};

	/** @brief Executes RFC 6979 deterministic signing without exception unwinding across secret nonces. */
	[[nodiscard]] FAST_IO_GNU_HOT ecdsa_signature<Curve> sign_active(details::bytes_view message) const noexcept
	{
		auto z{details::ecdsa_message_number<Curve>(message)};
		::fast_io::secure_clear_guard erase_z{&z, 1};
		details::ecdsa_nonce<Curve> nonce{scalar, z};
		auto d_mont{math::order.encode(scalar)};
		::fast_io::secure_clear_guard erase_d{&d_mont, 1};
		for (;; nonce.retry())
		{
			auto k{nonce.candidate()};
			::fast_io::secure_clear_guard erase_k{&k, 1};
			if (!math::valid_scalar(k)) { continue; }
			auto point{math::secret_base_product(k)};
			::fast_io::secure_clear_guard erase_point{&point, 1};
			auto x{math::affine_x(point)};
			::fast_io::secure_clear_guard erase_x{&x, 1};
			auto r{math::order.reduce_once(x)};
			::fast_io::secure_clear_guard erase_r{&r, 1};
			if (details::nat_zero(r)) { continue; }
			auto k_inv_mont{math::order.invert_odd(k)};
			::fast_io::secure_clear_guard erase_inverse{&k_inv_mont, 1};
			auto rd_norm{math::order.mul(r, d_mont)};
			::fast_io::secure_clear_guard erase_rd{&rd_norm, 1};
			auto response_norm{math::order.add(z, rd_norm)};
			::fast_io::secure_clear_guard erase_response{&response_norm, 1};
			auto s{math::order.mul(k_inv_mont, response_norm)};
			::fast_io::secure_clear_guard erase_s{&s, 1};
			if (details::nat_zero(s)) { continue; }
			ecdsa_signature<Curve> signature;
			details::nat_to_be(r, signature.data(), params::bytes);
			details::nat_to_be(s, signature.data() + params::bytes, params::bytes);
			return signature;
		}
	}

public:
	/** @brief Imports an exact-width unsigned big-endian scalar and derives the SEC 1 public point. */
	explicit ecdsa_signing_key(::std::span<::std::byte const, params::bytes> private_key) FAST_IO_HERBCEPTIONS_THROWS
		: scalar(details::nat_from_be<number::capacity / details::crypto_limb_bits>(private_key.data(), params::bytes))
	{
		// The guard covers constructor failure before this object's destructor can run.
		if (!math::valid_scalar(scalar))
		{
			::fast_io::secure_clear(&scalar, sizeof(scalar));
			details::public_key_failure(errc::configuration);
		}
		auto point{math::secret_base_product(scalar)};
		::fast_io::secure_clear_guard erase{&point, 1};
		number x, y;
		math::affine(point, x, y);
		key[0] = ::std::byte{4};
		details::nat_to_be(x, key.data() + 1, params::bytes);
		details::nat_to_be(y, key.data() + 1 + params::bytes, params::bytes);
	}

	ecdsa_signing_key(ecdsa_signing_key const &) = delete;
	ecdsa_signing_key &operator=(ecdsa_signing_key const &) = delete;

	/** @brief Transfers key ownership and erases the moved-from scalar. */
	ecdsa_signing_key(ecdsa_signing_key &&other) noexcept
		: scalar(other.scalar), key(other.key), active(::std::exchange(other.active, false))
	{
		::fast_io::secure_clear(&other.scalar, sizeof(other.scalar));
	}

	ecdsa_signing_key &operator=(ecdsa_signing_key &&other) noexcept
	{
		if (__builtin_addressof(other) != this)
		{
			scalar = other.scalar;
			key = other.key;
			active = ::std::exchange(other.active, false);
			::fast_io::secure_clear(&other.scalar, sizeof(other.scalar));
		}
		return *this;
	}

	/** @brief Erases the retained private scalar. */
	~ecdsa_signing_key() noexcept { ::fast_io::secure_clear(&scalar, sizeof(scalar)); }

	/** @brief Samples a uniform scalar in [1,n-1] using the platform CSPRNG. */
	[[nodiscard]] static ecdsa_signing_key generate() FAST_IO_HERBCEPTIONS_THROWS
	{
		details::private_bytes<params::bytes> bytes;
		for (;;)
		{
			details::public_key_random(bytes.value.data(), bytes.value.size());
			if constexpr (params::bits % 8u != 0)
			{
				bytes.value[0] &= static_cast<::std::byte>((1u << (params::bits % 8u)) - 1u);
			}
			auto value{details::nat_from_be<number::capacity / details::crypto_limb_bits>(bytes.value.data(), params::bytes)};
			::fast_io::secure_clear_guard erase{&value, 1};
			if (math::valid_scalar(value)) { return ecdsa_signing_key{bytes.value}; }
		}
	}

	/** @brief Returns the public SEC 1 encoding. */
	[[nodiscard]] inline ecdsa_public_key<Curve> const &public_key() const noexcept { return key; }

	/** @brief Non-throwing signing entry point for active keys. */
	[[nodiscard]] inline bool try_sign(details::bytes_view message, ecdsa_signature<Curve> &out) const noexcept
	{
		if (!active) { return false; }
		out = sign_active(message);
		return true;
	}

	/** @brief Signs a message and returns a fixed-width IEEE P1363 signature. */
	[[nodiscard]] inline ecdsa_signature<Curve> sign(details::bytes_view message) const FAST_IO_HERBCEPTIONS_THROWS
	{
		details::public_key_check(active, errc::configuration);
		return sign_active(message);
	}
};

/** @brief Verifies an IEEE P1363 signature against an uncompressed SEC 1 point and a message. */
template <ecdsa_curve Curve>
[[nodiscard]] inline bool ecdsa_verify(ecdsa_public_key<Curve> const &key, details::bytes_view message,
	ecdsa_signature<Curve> const &signature) noexcept
{
	using math = details::ecdsa_math<Curve>;
	using number = typename math::number;
	using params = typename math::params;
	constexpr auto limbs{number::capacity / details::crypto_limb_bits};
	auto const r{details::nat_from_be<limbs>(signature.data(), params::bytes)};
	auto const s{details::nat_from_be<limbs>(signature.data() + params::bytes, params::bytes)};
	if (!math::valid_scalar(r) || !math::valid_scalar(s)) { return false; }
	typename math::point q;
	if (!math::decode_public(key.data(), q)) { return false; }
	auto const z{details::ecdsa_message_number<Curve>(message)};
	auto const w_mont{math::order.invert_public_odd(s)};
	auto const a{math::order.mul(z, w_mont)};
	auto const b{math::order.mul(r, w_mont)};
	auto const result{math::public_product(a, b, q)};
	return math::has_x_mod_order(result, r);
}

/** @brief Holds a DER-encoded signature and its exact length. */
template <ecdsa_curve Curve>
struct ecdsa_der_signature
{
	::std::array<::std::byte, 2 * details::ecdsa_parameters<Curve>::bytes + 9> bytes;
	::std::size_t size;
};

/** @brief Converts the fixed-width signature to its canonical DER SEQUENCE of two integers. */
template <ecdsa_curve Curve>
inline ecdsa_der_signature<Curve> ecdsa_encode_der(ecdsa_signature<Curve> const &signature) noexcept
{
	constexpr auto width{details::ecdsa_parameters<Curve>::bytes};
	auto integer = [](auto first) noexcept {
		auto last{first + width};
		while (first + 1 != last && *first == ::std::byte{}) { ++first; }
		return details::bytes_view{first, last};
	};
	auto const r{integer(signature.data())}, s{integer(signature.data() + width)};
	auto needs_zero = [](details::bytes_view value) noexcept { return (value.front() & ::std::byte{128}) != ::std::byte{}; };
	auto const contents{4u + r.size() + s.size() + needs_zero(r) + needs_zero(s)};
	ecdsa_der_signature<Curve> out{};
	auto p{out.bytes.data()};
	*p++ = ::std::byte{0x30};
	if (contents >= 128u) { *p++ = ::std::byte{0x81}; }
	*p++ = static_cast<::std::byte>(contents);
	details::bytes_view const parts[2]{r, s};
	for (auto part : parts)
	{
		*p++ = ::std::byte{2};
		auto const zero{needs_zero(part)};
		*p++ = static_cast<::std::byte>(part.size() + zero);
		if (zero) { *p++ = ::std::byte{}; }
		::fast_io::freestanding::my_memcpy(p, part.data(), part.size());
		p += part.size();
	}
	out.size = static_cast<::std::size_t>(p - out.bytes.data());
	return out;
}

/** @brief Verifies a strict DER signature, rejecting nonminimal integers and trailing bytes. */
template <ecdsa_curve Curve>
[[nodiscard]] inline bool ecdsa_verify_der(ecdsa_public_key<Curve> const &key, details::bytes_view message,
	details::bytes_view signature) noexcept
{
	if (signature.size() < 2 || signature[0] != ::std::byte{0x30}) { return false; }
	auto size{::std::to_integer<::std::size_t>(signature[1])};
	signature = signature.subspan(2);
	if (size == 0x81u)
	{
		if (signature.empty()) { return false; }
		size = ::std::to_integer<::std::size_t>(signature.front());
		if (size < 128u) { return false; }
		signature = signature.subspan(1);
	}
	else if (size >= 128u) { return false; }
	if (size != signature.size()) { return false; }
	constexpr auto width{details::ecdsa_parameters<Curve>::bytes};
	ecdsa_signature<Curve> raw;
	return details::ecdsa_der_integer<width>(signature, raw.data()) &&
		details::ecdsa_der_integer<width>(signature, raw.data() + width) && signature.empty() &&
		ecdsa_verify<Curve>(key, message, raw);
}

using ecdsa_p256_signing_key = ecdsa_signing_key<ecdsa_curve::p256>;
using ecdsa_p384_signing_key = ecdsa_signing_key<ecdsa_curve::p384>;
using ecdsa_p521_signing_key = ecdsa_signing_key<ecdsa_curve::p521>;

} // namespace fast_io::secure

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"
