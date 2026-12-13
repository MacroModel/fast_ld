#pragma once

#include "../../fast_io_core_impl/simd/x86_vector_width.h"

/**
 * @file
 * @brief Resolves crypto kernel capabilities from the translation target and user limits.
 * @details FAST_IO_CRYPTO_MAX_SIMD_BITS accepts 0, 128, 256, or 512. Zero selects
 * portable library kernels. An unspecified limit allows native and scalable
 * register widths. FAST_IO_CRYPTO_DISABLE_HARDWARE keeps software vector kernels
 * available while disabling dedicated hardware backends. The SVE and SME switches
 * independently remove those scalable backends. Use the same options in every
 * translation unit that shares fast_io definitions.
 */
#if defined(FAST_IO_CRYPTO_MAX_SIMD_BITS)
#if FAST_IO_CRYPTO_MAX_SIMD_BITS != 0 && FAST_IO_CRYPTO_MAX_SIMD_BITS != 128 && \
	FAST_IO_CRYPTO_MAX_SIMD_BITS != 256 && FAST_IO_CRYPTO_MAX_SIMD_BITS != 512
#error "FAST_IO_CRYPTO_MAX_SIMD_BITS must be 0, 128, 256, or 512"
#endif
#define FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS FAST_IO_CRYPTO_MAX_SIMD_BITS
#else
#define FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS 2048
#endif

#if FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS != 0 && !defined(FAST_IO_CRYPTO_DISABLE_HARDWARE)
#define FAST_IO_DETAIL_CRYPTO_HARDWARE
#endif

// These capabilities describe a single native register, including the minimum
// vector length guaranteed by an RVV translation target.
#if FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS >= 128 && defined(__has_builtin)
#if __has_builtin(__builtin_shufflevector)
#if defined(__SSE2__) || defined(__ARM_NEON) || defined(__wasm_simd128__) || defined(__ALTIVEC__) || \
	defined(__mips_msa) || \
	(defined(__ARM_FEATURE_MVE) && (__ARM_FEATURE_MVE & 1)) || \
	defined(__loongarch_sx) || (defined(__s390x__) && defined(__VEC__)) || \
	(defined(__riscv_vector) && __riscv_v_min_vlen >= 128)
#define FAST_IO_DETAIL_CRYPTO_VECTOR128
#endif

#if FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS >= 256 && \
	(defined(__AVX2__) || defined(__loongarch_asx) || (defined(__riscv_vector) && __riscv_v_min_vlen >= 256))
#define FAST_IO_DETAIL_CRYPTO_VECTOR256
#endif

#if FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS >= 512 && \
	(defined(FAST_IO_DETAIL_X86_VECTOR512) || (defined(__riscv_vector) && __riscv_v_min_vlen >= 512))
#define FAST_IO_DETAIL_CRYPTO_VECTOR512
#endif
#endif
#endif

#if FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS >= 128 && defined(__aarch64__) && !defined(__AARCH64EB__) && \
	(defined(__GNUC__) || defined(__clang__))
#if defined(__ARM_FEATURE_SVE) && !defined(FAST_IO_CRYPTO_DISABLE_SVE)
#define FAST_IO_CRYPTO_ARM_SVE
#endif
#if defined(__ARM_FEATURE_SME) && !defined(FAST_IO_CRYPTO_DISABLE_SME)
#define FAST_IO_CRYPTO_ARM_SME
#endif
#endif

#if defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(__SHA__) && \
	(((defined(__x86_64__) || defined(__i386__)) && defined(__SSE2__)) || \
	 ((defined(_M_X64) || defined(_M_IX86)) && defined(__SSSE3__) && !defined(_M_ARM64EC)))
#define FAST_IO_DETAIL_CRYPTO_X86_SHA
#endif

#if defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(__aarch64__) && !defined(__AARCH64EB__) && \
	(defined(__GNUC__) || defined(__clang__))
#if defined(__ARM_FEATURE_SHA2)
#define FAST_IO_DETAIL_CRYPTO_ARM_SHA2
#endif
#if defined(__ARM_FEATURE_SHA512)
#define FAST_IO_DETAIL_CRYPTO_ARM_SHA512
#endif
#if defined(__ARM_FEATURE_SHA3)
#define FAST_IO_DETAIL_CRYPTO_ARM_SHA3
#endif
#endif

#if defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(__riscv) && (defined(__GNUC__) || defined(__clang__))
#if defined(__riscv_zknh)
#define FAST_IO_DETAIL_CRYPTO_RISCV_SHA2
#endif
#if __riscv_xlen == 64
#if defined(__riscv_zkne)
#define FAST_IO_DETAIL_CRYPTO_RISCV_AES_ENCRYPT
#endif
#if defined(__riscv_zknd)
#define FAST_IO_DETAIL_CRYPTO_RISCV_AES_DECRYPT
#endif
#endif
#if FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS >= 128 && defined(__riscv_vector) && (!defined(__BYTE_ORDER__) || (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__))
#define FAST_IO_DETAIL_CRYPTO_RISCV_RVV
#if defined(__riscv_zvkned)
#define FAST_IO_DETAIL_CRYPTO_RISCV_ZVKNED
#endif
#if defined(__riscv_zvkg)
#define FAST_IO_DETAIL_CRYPTO_RISCV_ZVKG
#endif
#endif
#endif

#if defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR128) && \
	defined(__powerpc64__) && defined(__CRYPTO__) && defined(__VSX__)
#define FAST_IO_DETAIL_CRYPTO_POWER
#endif

#ifdef FAST_IO_CRYPTO_ARM_SHA3
#if FAST_IO_CRYPTO_ARM_SHA3 != 0 && FAST_IO_CRYPTO_ARM_SHA3 != 1
#error "FAST_IO_CRYPTO_ARM_SHA3 must be 0 or 1"
#elif FAST_IO_CRYPTO_ARM_SHA3 && !defined(FAST_IO_DETAIL_CRYPTO_ARM_SHA3)
#error "FAST_IO_CRYPTO_ARM_SHA3 requires an enabled little-endian AArch64 SHA3 target"
#endif
#endif
