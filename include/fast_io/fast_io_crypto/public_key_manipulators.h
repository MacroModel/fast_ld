#pragma once
/** @file @brief Binary output manipulators for Ed25519 and X25519. */
#include "secure/asymmetric/public_key.h"
#include "manipulators.h"

namespace fast_io::manipulators
{
/** @brief Borrows a 32-byte Ed25519 seed and the message. Every seed has a defined RFC 8032 expansion. */
struct ed25519_signing
{
	using manip_tag = ::fast_io::manip_tag_t;
	::std::span<::std::byte const, 32> seed;
	::fast_io::secure::details::bytes_view message;
};

/** @brief Wraps one message for deterministic Ed25519 signing. Keep the seed secret and both borrows stable. */
[[nodiscard]] inline constexpr ed25519_signing ed25519_sign(::std::span<::std::byte const, 32> seed,
	::fast_io::secure::details::bytes_view message) noexcept { return {seed, message}; }

/** @brief Supplies the fixed RFC 8032 signature length without executing a signature. */
template <::fast_io::secure::details::octet_character Char>
inline constexpr ::std::size_t print_reserve_size(io_reserve_type_t<Char, ed25519_signing>) noexcept { return 64; }

/** @brief Expands the seed and signs only when the I/O planner emits the selected field. */
template <::fast_io::secure::details::octet_character Char>
inline Char *print_reserve_define(io_reserve_type_t<Char, ed25519_signing>, Char *out, ed25519_signing value) noexcept
{
	auto signature{::fast_io::secure::ed25519_signing_key::sign_from_seed(value.seed, value.message)};
	::std::memcpy(out, signature.data(), signature.size());
	return out + signature.size();
}

/** @brief Borrows one scalar for output of its X25519 public coordinate. */
struct x25519_public_value
{
	using manip_tag = ::fast_io::manip_tag_t;
	::std::span<::std::byte const, 32> scalar;
};

/** @brief Wraps a private scalar for public-key derivation without performing key agreement. */
[[nodiscard]] inline constexpr x25519_public_value x25519_public(::std::span<::std::byte const, 32> scalar) noexcept
{ return {scalar}; }

/** @brief Reports the fixed RFC 7748 public-key extent. */
template <::fast_io::secure::details::octet_character Char>
inline constexpr ::std::size_t print_reserve_size(io_reserve_type_t<Char, x25519_public_value>) noexcept { return 32; }

/** @brief Emits a public key. The scalar and its clamped intermediate are never printed. */
template <::fast_io::secure::details::octet_character Char>
inline Char *print_reserve_define(io_reserve_type_t<Char, x25519_public_value>, Char *out, x25519_public_value value) noexcept
{
	auto public_key{::fast_io::secure::x25519_private_key::public_from_scalar(value.scalar)};
	::std::memcpy(out, public_key.data(), public_key.size());
	return out + public_key.size();
}
}
