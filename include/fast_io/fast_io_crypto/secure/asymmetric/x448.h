#pragma once

#include "curve448.h"
#include "../entropy.h"
#include "../hash/key_material.h"

#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure
{

/** @brief Holds the RFC 7748 little-endian X448 public coordinate. */
using x448_public_key = ::std::array<::std::byte, 56>;

/**
 * @brief An X448 key agreement key with a fixed-time scalar ladder.
 * @details Key agreement rejects all-zero results and preserves the caller's
 * destination on failure. A protocol binds the two public keys and any
 * identities into its authentication and key derivation. The result is a
 * shared field coordinate and must be passed through that protocol's KDF.
 * Import accepts any 56 input bytes and applies RFC 7748 pruning per operation.
 * Moving erases the old secret and disables the source object.
 */
class x448_private_key
{
	details::private_bytes<56> scalar;
	bool active{true};

public:
	/** @brief Owns exactly one supplied scalar without keeping a borrow. */
	explicit x448_private_key(::std::span<::std::byte const, 56> secret) noexcept
	{
		::fast_io::freestanding::my_memcpy(scalar.value.data(), secret.data(), 56u);
	}

	x448_private_key(x448_private_key const &) = delete;
	x448_private_key &operator=(x448_private_key const &) = delete;

	/** @brief Transfers ownership and disables agreement through the old key. */
	x448_private_key(x448_private_key &&other) noexcept
		: scalar(::std::move(other.scalar)), active(::std::exchange(other.active, false)) {}

	x448_private_key &operator=(x448_private_key &&other) noexcept
	{
		if (__builtin_addressof(other) != this)
		{
			scalar = ::std::move(other.scalar);
			active = ::std::exchange(other.active, false);
		}
		return *this;
	}

	~x448_private_key() noexcept = default;

	/** @brief Obtains 56 bytes from the platform's cryptographic generator. */
	[[nodiscard]] static x448_private_key generate() FAST_IO_HERBCEPTIONS_THROWS
	{
		details::private_bytes<56> fresh;
		details::public_key_random(fresh.value.data(), fresh.value.size());
		return x448_private_key{fresh.value};
	}

	/** @brief Computes the RFC 7748 base-point product from a supplied scalar. */
	[[nodiscard]] FAST_IO_GNU_HOT static x448_public_key public_from_scalar(::std::span<::std::byte const, 56> secret) noexcept
	{
		constexpr x448_public_key base{::std::byte{5}};
		x448_public_key key;
		details::x448_multiply<true>(key, secret, base);
		return key;
	}

	[[nodiscard]] bool try_public_key(x448_public_key &out) const noexcept
	{
		if (!active) { return false; }
		out = public_from_scalar(scalar.value);
		return true;
	}

	/** @brief Returns the public coordinate of an active private key. */
	[[nodiscard]] x448_public_key public_key() const FAST_IO_HERBCEPTIONS_THROWS
	{
		details::public_key_check(active, errc::configuration);
		return public_from_scalar(scalar.value);
	}

	/** @brief Commits the agreed coordinate only after testing all 56 bytes for a nonzero result. */
	[[nodiscard]] FAST_IO_GNU_HOT bool try_agree(x448_public_key const &peer, ::std::span<::std::byte, 56> out) const noexcept
	{
		if (!active) { return false; }
		details::private_bytes<56> result;
		details::x448_multiply(result.value, scalar.value, peer);
		if (details::ct_bytes_is_zero(result.value.data(), result.value.size())) { return false; }
		::fast_io::freestanding::my_memcpy(out.data(), result.value.data(), 56u);
		return true;
	}

	/** @brief Reports an invalid key state or peer through the active exception ABI. */
	void agree(x448_public_key const &peer, ::std::span<::std::byte, 56> out) const FAST_IO_HERBCEPTIONS_THROWS
	{
		details::public_key_check(active, errc::configuration);
		details::public_key_check(try_agree(peer, out), errc::peer_identity);
	}
};

} // namespace fast_io::secure

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"
