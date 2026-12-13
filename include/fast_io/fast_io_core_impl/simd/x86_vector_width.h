#pragma once

// An AVX10.1 target can advertise the AVX-512 instruction subsets while
// providing only 128-bit and 256-bit forms. Check the width contract separately.
#if defined(__AVX512F__)
#if defined(__clang__)
#if !defined(__AVX10_1__) || defined(__AVX10_1_512__) || defined(__AVX10_2_512__)
#define FAST_IO_DETAIL_X86_VECTOR512
#endif
#elif !defined(__AVX10_1_256__) || defined(__AVX10_1__) || defined(__AVX10_1_512__)
#define FAST_IO_DETAIL_X86_VECTOR512
#endif
#endif
