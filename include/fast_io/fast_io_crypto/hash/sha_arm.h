#pragma once

#include "../details/target.h"

#if defined(FAST_IO_DETAIL_CRYPTO_ARM_SHA2) || defined(FAST_IO_DETAIL_CRYPTO_ARM_SHA512)
namespace fast_io::details
{

using arm_sha_u32 [[gnu::vector_size(16)]] = ::std::uint_least32_t;
using arm_sha_u64 [[gnu::vector_size(16)]] = ::std::uint_least64_t;

/** @brief Loads a complete register from a state, constant table, or unaligned input. */
template <typename Vector>
[[gnu::always_inline]] inline Vector arm_sha_load(void const *source) noexcept
{
	Vector value;
	::fast_io::freestanding::my_memcpy(&value, source, sizeof(value));
	return value;
}

/** @brief Loads four FIPS 180-4 message words in round order. */
[[gnu::always_inline]] inline arm_sha_u32 arm_sha_load_be32(void const *source) noexcept
{
	auto words{arm_sha_load<arm_sha_u32>(source)};
	__asm__("rev32 %0.16b, %1.16b" : "=w"(words) : "w"(words));
	return words;
}

/** @brief Loads two FIPS 180-4 message words in round order. */
[[gnu::always_inline]] inline arm_sha_u64 arm_sha_load_be64(void const *source) noexcept
{
	auto words{arm_sha_load<arm_sha_u64>(source)};
	__asm__("rev64 %0.16b, %1.16b" : "=w"(words) : "w"(words));
	return words;
}

} // namespace fast_io::details
#endif
