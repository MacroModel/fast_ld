#pragma once

/**
 * @file
 * @brief Cryptographic primitives and supplied-key manipulators.
 * @details By default, crypto kernels use capabilities advertised by the compiler target.
 * FAST_IO_CRYPTO_MAX_SIMD_BITS limits the explicit kernel width to 128, 256, or 512.
 * Set it to 0 for portable library kernels. FAST_IO_CRYPTO_DISABLE_HARDWARE disables
 * dedicated crypto, CRC, and ADX backends while allowing software SIMD.
 * FAST_IO_CRYPTO_DISABLE_SVE and FAST_IO_CRYPTO_DISABLE_SME can be defined independently.
 * FAST_IO_CRYPTO_ARM_SHA3=0 selects the software permutation, and =1 selects the
 * hardware permutation on an enabled AArch64 SHA3 target.
 * Define options before the first fast_io crypto header, consistently across translation
 * units. Compiler-generated instructions remain governed by the compiler target flags.
 */
#if !defined(__cplusplus)
#error "You are not using a C++ compiler"
#endif

#if !defined(__cpp_concepts)
#error "fast_io requires at least C++20 standard compiler."
#else

#include "fast_io_crypto/primitives.h"

#include "fast_io_dsal/impl/misc/push_warnings.h"
#include "fast_io_dsal/impl/misc/push_macros.h"

#include "fast_io_crypto/manipulators.h"

#include "fast_io_dsal/impl/misc/pop_macros.h"
#include "fast_io_dsal/impl/misc/pop_warnings.h"

#endif
