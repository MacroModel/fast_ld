#pragma once

#include "../details/target.h"

#ifdef FAST_IO_DETAIL_CRYPTO_RISCV_SHA2
namespace fast_io::details
{

enum class sha2_operation : unsigned char
{
	sum0,
	sum1,
	schedule0,
	schedule1
};

/**
 * @brief Evaluates one SHA-224 or SHA-256 mixing function with a Zknh instruction.
 * @details The destination type retains the low 32 bits of the instruction's
 * result on both RV32 and RV64. The sign extension on RV64 is thereby discarded.
 */
template <sha2_operation Operation>
[[gnu::always_inline]] inline ::std::uint_least32_t riscv_sha256_mix(::std::uint_least32_t word) noexcept
{
	::std::uint_least32_t result;
	if constexpr (Operation == sha2_operation::sum0) { __asm__("sha256sum0 %0, %1" : "=r"(result) : "r"(word)); }
	else if constexpr (Operation == sha2_operation::sum1) { __asm__("sha256sum1 %0, %1" : "=r"(result) : "r"(word)); }
	else if constexpr (Operation == sha2_operation::schedule0) { __asm__("sha256sig0 %0, %1" : "=r"(result) : "r"(word)); }
	else { __asm__("sha256sig1 %0, %1" : "=r"(result) : "r"(word)); }
	return result;
}

/**
 * @brief Evaluates one SHA-384 or SHA-512 mixing function with Zknh.
 * @details RV64 computes the whole result in one register. RV32 uses paired
 * instructions with reversed operands to obtain the high half. The transform
 * uses a fixed instruction sequence and performs no memory accesses.
 */
template <sha2_operation Operation>
[[gnu::always_inline]] inline ::std::uint_least64_t riscv_sha512_mix(::std::uint_least64_t word) noexcept
{
#if __riscv_xlen == 64
	::std::uint_least64_t result;
	if constexpr (Operation == sha2_operation::sum0) { __asm__("sha512sum0 %0, %1" : "=r"(result) : "r"(word)); }
	else if constexpr (Operation == sha2_operation::sum1) { __asm__("sha512sum1 %0, %1" : "=r"(result) : "r"(word)); }
	else if constexpr (Operation == sha2_operation::schedule0) { __asm__("sha512sig0 %0, %1" : "=r"(result) : "r"(word)); }
	else { __asm__("sha512sig1 %0, %1" : "=r"(result) : "r"(word)); }
	return result;
#else
	auto const low{static_cast<::std::uint_least32_t>(word)};
	auto const high{static_cast<::std::uint_least32_t>(word >> 32u)};
	::std::uint_least32_t result_low, result_high;
	if constexpr (Operation == sha2_operation::sum0)
	{
		__asm__("sha512sum0r %0, %2, %3\n\tsha512sum0r %1, %3, %2"
			: "=&r"(result_low), "=r"(result_high) : "r"(low), "r"(high));
	}
	else if constexpr (Operation == sha2_operation::sum1)
	{
		__asm__("sha512sum1r %0, %2, %3\n\tsha512sum1r %1, %3, %2"
			: "=&r"(result_low), "=r"(result_high) : "r"(low), "r"(high));
	}
	else if constexpr (Operation == sha2_operation::schedule0)
	{
		__asm__("sha512sig0l %0, %2, %3\n\tsha512sig0h %1, %3, %2"
			: "=&r"(result_low), "=r"(result_high) : "r"(low), "r"(high));
	}
	else
	{
		__asm__("sha512sig1l %0, %2, %3\n\tsha512sig1h %1, %3, %2"
			: "=&r"(result_low), "=r"(result_high) : "r"(low), "r"(high));
	}
	return (static_cast<::std::uint_least64_t>(result_high) << 32u) | result_low;
#endif
}

} // namespace fast_io::details
#endif
