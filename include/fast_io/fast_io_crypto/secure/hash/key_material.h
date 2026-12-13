#pragma once
#include "../../primitives.h"
#include <array>
#include <span>
#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure::details
{
using bytes_view = ::std::span<::std::byte const>;

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE_ARTIFICIAL inline unsigned char *octets(::std::byte *p) noexcept
{
	return reinterpret_cast<unsigned char *>(p);
}
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE_ARTIFICIAL inline unsigned char const *octets(::std::byte const *p) noexcept
{
	return reinterpret_cast<unsigned char const *>(p);
}

/**
 * @brief Blocks compiler value-range, algebraic, and branch-specialization analyses across a secret value.
 * @details On GNU/Clang targets, keeps the value in general-purpose register(s) with zero instructions emitted.
 */
template <typename T>
	requires (::std::is_integral_v<T>)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE_ARTIFICIAL inline constexpr T opaque_value(T value) noexcept
{
#if defined(__GNUC__) || defined(__clang__)
	if (!__builtin_is_constant_evaluated())
	{
		if constexpr (sizeof(T) <= sizeof(::std::size_t))
		{
			__asm__ __volatile__("" : "+r"(value));
		}
		else if constexpr (sizeof(T) == 2u * sizeof(::std::size_t))
		{
			struct words_pair
			{
				::std::size_t low;
				::std::size_t high;
			};
			auto parts{__builtin_bit_cast(words_pair, value)};
			__asm__ __volatile__("" : "+r"(parts.low), "+r"(parts.high));
			value = __builtin_bit_cast(T, parts);
		}
		else
		{
			T volatile stored{value};
			value = stored;
		}
	}
#else
	if (!::std::is_constant_evaluated())
	{
		T volatile stored{value};
		value = stored;
	}
#endif
	return value;
}

/** @brief Compares two fixed-length byte sequences in constant time without short-circuiting. */
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool ct_bytes_equal(void const *lhs, void const *rhs, ::std::size_t n) noexcept
{
	auto const *a{static_cast<unsigned char const *>(lhs)};
	auto const *b{static_cast<unsigned char const *>(rhs)};
	unsigned diff{};
	for (::std::size_t i{}; i != n; ++i)
	{
		diff |= static_cast<unsigned>(a[i]) ^ static_cast<unsigned>(b[i]);
	}
	diff = opaque_value(diff);
	auto const eq{(diff - 1u) >> (::std::numeric_limits<unsigned>::digits - 1u)};
	return opaque_value(eq) != 0u;
}

/** @brief Tests whether all n bytes are zero in constant time without early exit. */
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool ct_bytes_is_zero(void const *data, ::std::size_t n) noexcept
{
	auto const *p{static_cast<unsigned char const *>(data)};
	unsigned any{};
	for (::std::size_t i{}; i != n; ++i)
	{
		any |= static_cast<unsigned>(p[i]);
	}
	any = opaque_value(any);
	auto const zero{(any - 1u) >> (::std::numeric_limits<unsigned>::digits - 1u)};
	return opaque_value(zero) != 0u;
}

template <::std::size_t N>
struct private_bytes
{
	::std::array<::std::byte,N> value{};
	constexpr private_bytes() noexcept = default;
	private_bytes(private_bytes const &) = delete;
	private_bytes &operator=(private_bytes const &) = delete;
	private_bytes(private_bytes &&other) noexcept : value(other.value) { other.clear(); }
	private_bytes &operator=(private_bytes &&other) noexcept
	{
		if (__builtin_addressof(other) != this)
		{
			value = other.value;
			other.clear();
		}
		return *this;
	}
	FAST_IO_GNU_ALWAYS_INLINE void clear() noexcept { ::fast_io::secure_clear(value.data(),N); }
	~private_bytes() noexcept { clear(); }
};

inline void hash_part(auto &hash, bytes_view part) noexcept
{
	if (!part.empty()) hash.update(part.data(),part.data()+part.size());
}

template <::std::size_t N>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE_ARTIFICIAL inline bytes_view label_bytes(char8_t const (&label)[N]) noexcept
{
	return {reinterpret_cast<::std::byte const *>(label),N-1};
}

/**
 * @brief Computes HMAC with a fixed-output hash and its compression block size.
 * @details The encoding and pad handling are independent of key contents.
 * The destination may alias an input that has already been absorbed.
 */
template <typename Hash, ::std::size_t Block, typename... Parts>
FAST_IO_GNU_HOT inline void fixed_hash_hmac(bytes_view key, ::std::byte *result, Parts const &...parts) noexcept
{
	Hash hash;
	::fast_io::secure_clear_guard erase_hash{&hash,1};
	private_bytes<Block + Hash::digest_size> message;
	::std::span<::std::byte, Block> pad{message.value.data(), Block};
	if (key.size() > Block)
	{
		hash_part(hash,key);
		hash.do_final();
		hash.digest_to_byte_ptr(pad.data());
		hash.reset();
	}
	else if (!key.empty()) ::fast_io::freestanding::my_memcpy(pad.data(),key.data(),key.size());
	for (auto &b : pad) b ^= ::std::byte{0x36};
	hash_part(hash,pad);
	(hash_part(hash,parts),...);
	hash.do_final();
	// Build the outer pad and inner digest as one contiguous hash input.
	hash.digest_to_byte_ptr(message.value.data() + Block);
	hash.reset();
	for (auto &b : pad) b ^= ::std::byte{0x36 ^ 0x5c};
	hash_part(hash,message.value);
	hash.do_final();
	hash.digest_to_byte_ptr(result);
}

/** @brief Preserves the existing SHA-256 HMAC interface for TLS, HPKE and AEAD. */
template <typename... Parts>
FAST_IO_GNU_ALWAYS_INLINE inline void sha256_hmac(bytes_view key, ::std::byte *result, Parts const &...parts) noexcept
{
	fixed_hash_hmac<::fast_io::sha256_context, 64>(key, result, parts...);
}
} // namespace fast_io::secure::details

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"
