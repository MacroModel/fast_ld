#pragma once

#include "../hash/key_material.h"
#include "../../details/target.h"
#include <cstring>

#if defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(__PCLMUL__) && \
	(defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)) && !defined(_M_ARM64EC)
#if defined(_MSC_VER) && !defined(__clang__)
#include <immintrin.h>
#define FAST_IO_GHASH_CLMUL
#elif defined(__has_builtin)
#if defined(__SSE2__) && __has_builtin(__builtin_ia32_pclmulqdq128) && __has_builtin(__builtin_shufflevector)
#define FAST_IO_GHASH_CLMUL
#if defined(__AES__) && __has_builtin(__builtin_ia32_aesenc128) && __has_builtin(__builtin_ia32_aesenclast128)
#define FAST_IO_GCM_AES128_STITCHED
#endif
#if defined(FAST_IO_DETAIL_CRYPTO_VECTOR256) && defined(__AVX2__) && defined(__VPCLMULQDQ__) && \
	(__has_builtin(__builtin_ia32_pclmulqdq256) || __has_builtin(__builtin_ia32_vpclmulqdq_v4di))
#define FAST_IO_GHASH_VPCLMUL256
#if defined(__VAES__) && (__has_builtin(__builtin_ia32_aesenc256) || __has_builtin(__builtin_ia32_vaesenc_v32qi))
#define FAST_IO_GCM_VAES256_STITCHED
#endif
#if defined(FAST_IO_DETAIL_CRYPTO_VECTOR512) && defined(__AVX512BW__) && \
	(__has_builtin(__builtin_ia32_pclmulqdq512) || __has_builtin(__builtin_ia32_vpclmulqdq_v8di))
#define FAST_IO_GHASH_VPCLMUL512
#if defined(__VAES__) && (__has_builtin(__builtin_ia32_aesenc512) || __has_builtin(__builtin_ia32_vaesenc_v64qi))
#define FAST_IO_GCM_VAES512_STITCHED
#endif
#endif
#endif
#endif
#endif
#endif

#if defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(__aarch64__) && !defined(__AARCH64EB__) && \
	defined(__ARM_FEATURE_AES) && defined(__has_builtin)
#if __has_builtin(__builtin_shufflevector)
#define FAST_IO_GHASH_ARM_PMULL
#define FAST_IO_GHASH_CLMUL
#define FAST_IO_GCM_ARM_STITCHED
#if defined(FAST_IO_CRYPTO_ARM_SVE) && defined(__ARM_FEATURE_SVE2_AES)
#define FAST_IO_GHASH_ARM_SVE2
#endif
#endif
#endif

#ifdef FAST_IO_DETAIL_CRYPTO_RISCV_ZVKG
#define FAST_IO_GHASH_RISCV_ZVKG
#elif defined(FAST_IO_DETAIL_CRYPTO_HARDWARE) && defined(__riscv) && (__riscv_xlen == 64) && \
	(defined(__riscv_zbc) || defined(__riscv_zbkc)) && (defined(__GNUC__) || defined(__clang__)) && defined(__has_builtin)
#if __has_builtin(__builtin_shufflevector) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
#define FAST_IO_GHASH_RISCV_CLMUL
#define FAST_IO_GHASH_CLMUL
#endif
#endif

#ifdef FAST_IO_DETAIL_CRYPTO_POWER
#define FAST_IO_GHASH_POWER
#define FAST_IO_GHASH_CLMUL
#endif

#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure::details
{
/** @brief HMAC-SHA-256 for the RFC 8188 extract and single-block expand steps. Both keys fit one SHA block. */
FAST_IO_GNU_ALWAYS_INLINE inline void record_hmac(::std::byte const *key, ::std::size_t key_length,
	::std::byte const *message, ::std::size_t length, ::std::byte (&digest)[32]) noexcept
{
	sha256_hmac({key,key_length},digest,bytes_view{message,length});
}

/** @brief AES-GCM with a 96-bit nonce, bounded additional data and a full authentication tag. */
class aes128gcm_key
{
	using word = ::std::uint_least64_t;
	::fast_io::aes128 cipher;

#ifdef FAST_IO_GHASH_RISCV_ZVKG
	// Hardware RISC-V Vector Crypto GHASH (`Zvkg`: `vghsh.vv` / `vgmul.vv`), operating directly on wire-order bytes.
	using field [[__gnu__::__vector_size__(16)]] = word;
	static constexpr unsigned group_size{16};
	field powers[group_size];

	FAST_IO_GNU_ALWAYS_INLINE static field field_xor(field a, field b) noexcept { return a ^ b; }
	FAST_IO_GNU_ALWAYS_INLINE static field reflect(field x) noexcept { return x; }

	FAST_IO_GNU_ALWAYS_INLINE static field load(unsigned char const *p) noexcept
	{
		field v;
		::std::memcpy(&v, p, 16);
		return v;
	}

	FAST_IO_GNU_ALWAYS_INLINE static field multiply(field a, field b) noexcept
	{
		alignas(16) field va{a}, vb{b};
		__asm__ volatile(
			"vsetivli zero, 4, e32, m1, ta, ma\n\t"
			"vle32.v v8, (%0)\n\t"
			"vle32.v v4, (%1)\n\t"
			"vgmul.vv v8, v4\n\t"
			"vse32.v v8, (%0)"
			:
			: "r"(&va), "r"(&vb)
			: "v4", "v8", "memory");
		return va;
	}

	FAST_IO_GNU_ALWAYS_INLINE field update(field state, unsigned char const *p) const noexcept
	{
		alignas(16) field vy{state}, vh{powers[0]};
		__asm__ volatile(
			"vsetivli zero, 16, e8, m1, ta, ma\n\t"
			"vle8.v v2, (%2)\n\t"
			"vsetivli zero, 4, e32, m1, ta, ma\n\t"
			"vle32.v v8, (%0)\n\t"
			"vle32.v v4, (%1)\n\t"
			"vghsh.vv v8, v4, v2\n\t"
			"vse32.v v8, (%0)"
			:
			: "r"(&vy), "r"(&vh), "r"(p)
			: "v2", "v4", "v8", "memory");
		return vy;
	}
#elif defined(FAST_IO_GHASH_CLMUL)
#if defined(FAST_IO_GHASH_ARM_PMULL) || defined(FAST_IO_GHASH_POWER) || defined(FAST_IO_GHASH_RISCV_CLMUL)
	using field [[__gnu__::__vector_size__(16)]] = word;
#else
	using field = ::fast_io::intrinsics::x86_64_m128i;
#endif
#ifdef FAST_IO_GHASH_VPCLMUL256
	using field256 [[__gnu__::__vector_size__(32)]] = long long;
#endif
#ifdef FAST_IO_GHASH_VPCLMUL512
	using field512 [[__gnu__::__vector_size__(64)]] = long long;
	static constexpr unsigned group_size{32};
#elif defined(FAST_IO_GHASH_VPCLMUL256) || defined(FAST_IO_GHASH_ARM_SVE2)
	static constexpr unsigned group_size{16};
#else
	static constexpr unsigned group_size{8};
#endif
	field powers[group_size];

#if defined(_MSC_VER) && !defined(__clang__)
	FAST_IO_GNU_ALWAYS_INLINE static field field_xor(field a, field b) noexcept { return _mm_xor_si128(a, b); }
	FAST_IO_GNU_ALWAYS_INLINE static field field_xor3(field a, field b, field c) noexcept { return _mm_xor_si128(_mm_xor_si128(a, b), c); }
	FAST_IO_GNU_ALWAYS_INLINE static field swap_halves(field a) noexcept { return _mm_shuffle_epi32(a, 0x4e); }
	FAST_IO_GNU_ALWAYS_INLINE static field to_high(field a) noexcept { return _mm_slli_si128(a, 8); }
	FAST_IO_GNU_ALWAYS_INLINE static field to_low(field a) noexcept { return _mm_srli_si128(a, 8); }

	template <int Select>
	FAST_IO_GNU_ALWAYS_INLINE static field carryless_product(field a, field b) noexcept { return _mm_clmulepi64_si128(a, b, Select); }

	FAST_IO_GNU_ALWAYS_INLINE static field reflect(field x) noexcept
	{
#if defined(__SSSE3__) || defined(__AVX2__)
		auto table{_mm_setr_epi8(0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15)};
		auto nibbles{_mm_set1_epi8(15)};
		return _mm_or_si128(_mm_slli_epi16(_mm_shuffle_epi8(table, _mm_and_si128(x, nibbles)), 4),
			_mm_shuffle_epi8(table, _mm_and_si128(_mm_srli_epi16(x, 4), nibbles)));
#else
		auto swap = []<int n>(field a, char low) noexcept {
			auto m{_mm_set1_epi8(low)};
			return _mm_or_si128(_mm_slli_epi16(_mm_and_si128(a, m), n), _mm_and_si128(_mm_srli_epi16(a, n), m));
		};
		return swap.template operator()<4>(swap.template operator()<2>(swap.template operator()<1>(x, 0x55), 0x33), 0x0f);
#endif
	}
#else
	FAST_IO_GNU_ALWAYS_INLINE static field field_xor(field a, field b) noexcept { return a ^ b; }
	FAST_IO_GNU_ALWAYS_INLINE static field field_xor3(field a, field b, field c) noexcept
	{
#if defined(FAST_IO_GHASH_ARM_PMULL) && defined(__ARM_FEATURE_SHA3)
		field out;
		__asm__("eor3 %0.16b, %1.16b, %2.16b, %3.16b" : "=w"(out) : "w"(a), "w"(b), "w"(c));
		return out;
#else
		return a ^ b ^ c;
#endif
	}
	FAST_IO_GNU_ALWAYS_INLINE static field swap_halves(field a) noexcept { return __builtin_shufflevector(a, a, 1, 0); }
	FAST_IO_GNU_ALWAYS_INLINE static field to_high(field a) noexcept { return __builtin_shufflevector(field{}, a, 0, 2); }
	FAST_IO_GNU_ALWAYS_INLINE static field to_low(field a) noexcept { return __builtin_shufflevector(a, field{}, 1, 2); }

#ifdef FAST_IO_GHASH_POWER
	FAST_IO_GNU_ALWAYS_INLINE static field polynomial_sum(field a, field b) noexcept
	{
		field result;
		__asm__("vpmsumd %0, %1, %2" : "=v"(result) : "v"(a), "v"(b));
		if constexpr (::std::endian::native == ::std::endian::big) { return swap_halves(result); }
		return result;
	}
#endif

	/** @brief Multiplies one selected pair of 64-bit polynomial coefficients. */
	template <int Select>
	FAST_IO_GNU_ALWAYS_INLINE static field carryless_product(field a, field b) noexcept
	{
#ifdef FAST_IO_GHASH_ARM_PMULL
		field result;
		if constexpr (Select == 17)
		{
			__asm__("pmull2 %0.1q, %1.2d, %2.2d" : "=w"(result) : "w"(a), "w"(b));
		}
		else
		{
			if constexpr ((Select & 1) != 0) { a = to_low(a); }
			if constexpr ((Select & 16) != 0) { b = to_low(b); }
			__asm__("pmull %0.1q, %1.1d, %2.1d" : "=w"(result) : "w"(a), "w"(b));
		}
		return result;
#elif defined(FAST_IO_GHASH_RISCV_CLMUL)
		::std::uint64_t const lhs{a[(Select & 1) != 0 ? 1 : 0]};
		::std::uint64_t const rhs{b[(Select & 16) != 0 ? 1 : 0]};
		::std::uint64_t lo, hi;
		__asm__("clmul %0, %2, %3\n\tclmulh %1, %2, %3" : "=&r"(lo), "=r"(hi) : "r"(lhs), "r"(rhs));
		return field{lo, hi};
#elif defined(FAST_IO_GHASH_POWER)
		if constexpr ((Select & 1) != 0) { a = to_low(a); }
		else { a = __builtin_shufflevector(a, field{}, 0, 2); }
		if constexpr ((Select & 16) != 0) { b = to_low(b); }
		return polynomial_sum(a, b);
#else
		return __builtin_ia32_pclmulqdq128(a, b, Select);
#endif
	}

	/** @brief Reflects octets into native polynomial order. Reapplying the transform restores wire order. */
	FAST_IO_GNU_ALWAYS_INLINE static field reflect(field x) noexcept
	{
#if defined(FAST_IO_GHASH_ARM_PMULL)
		field value;
		__asm__("rbit %0.16b, %1.16b" : "=w"(value) : "w"(x));
		return value;
#elif defined(FAST_IO_GHASH_RISCV_CLMUL)
#if defined(__riscv_zbkb)
		::std::uint64_t r0, r1;
		__asm__("brev8 %0, %1" : "=r"(r0) : "r"(x[0]));
		__asm__("brev8 %0, %1" : "=r"(r1) : "r"(x[1]));
		return field{r0, r1};
#else
		using bytes [[__gnu__::__vector_size__(16)]] = unsigned char;
		auto v{__builtin_bit_cast(bytes, x)};
		v = ((v & 0x55u) << 1u) | ((v >> 1u) & 0x55u);
		v = ((v & 0x33u) << 2u) | ((v >> 2u) & 0x33u);
		v = (v << 4u) | (v >> 4u);
		return __builtin_bit_cast(field, v);
#endif
#elif defined(FAST_IO_GHASH_POWER)
		using bytes [[__gnu__::__vector_size__(16)]] = unsigned char;
		auto v{::std::bit_cast<bytes>(x)};
		if constexpr (::std::endian::native == ::std::endian::big)
		{
			v = __builtin_shufflevector(v, v, 7, 6, 5, 4, 3, 2, 1, 0, 15, 14, 13, 12, 11, 10, 9, 8);
		}
		v = ((v & 0x55u) << 1u) | ((v >> 1u) & 0x55u);
		v = ((v & 0x33u) << 2u) | ((v >> 2u) & 0x33u);
		v = (v << 4u) | (v >> 4u);
		return ::std::bit_cast<field>(v);
#elif defined(__GFNI__) && __has_builtin(__builtin_ia32_vgf2p8affineqb_v16qi)
		using bytes = ::fast_io::intrinsics::x86_64_v16qi;
		constexpr auto reverse_word{::std::bit_cast<long long>(0x8040201008040201ULL)};
		constexpr field reverse{reverse_word, reverse_word};
		auto value{__builtin_bit_cast(bytes, x)};
		auto matrix{__builtin_bit_cast(bytes, reverse)};
		return __builtin_bit_cast(field, __builtin_ia32_vgf2p8affineqb_v16qi(value, matrix, 0));
#elif defined(__SSSE3__) && __has_builtin(__builtin_ia32_pshufb128)
		using bytes = ::fast_io::intrinsics::x86_64_v16qu;
		using shuffle_bytes = ::fast_io::intrinsics::x86_64_v16qi;
		auto v{__builtin_bit_cast(bytes, x)};
		constexpr shuffle_bytes table{0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
		auto low{__builtin_ia32_pshufb128(table, __builtin_bit_cast(shuffle_bytes, v & 15u))};
		auto high{__builtin_ia32_pshufb128(table, __builtin_bit_cast(shuffle_bytes, v >> 4u))};
		return __builtin_bit_cast(field, (__builtin_bit_cast(bytes, low) << 4u) | __builtin_bit_cast(bytes, high));
#else
		using bytes = ::fast_io::intrinsics::x86_64_v16qu;
		auto v{__builtin_bit_cast(bytes, x)};
		v = ((v & 0x55u) << 1u) | ((v >> 1u) & 0x55u);
		v = ((v & 0x33u) << 2u) | ((v >> 2u) & 0x33u);
		return __builtin_bit_cast(field, (v << 4u) | (v >> 4u));
#endif
	}
#endif

	FAST_IO_GNU_ALWAYS_INLINE static field load128_raw(void const *p) noexcept
	{
		field value;
		::std::memcpy(&value, p, 16);
		return value;
	}

	FAST_IO_GNU_ALWAYS_INLINE static field load(unsigned char const *p) noexcept
	{
		return reflect(load128_raw(p));
	}

	struct product
	{
		field lo{}, cross{}, hi{};

		FAST_IO_GNU_ALWAYS_INLINE void add(field a, field b) noexcept
		{
			lo = field_xor(lo, carryless_product<0>(a, b));
			hi = field_xor(hi, carryless_product<17>(a, b));
#ifdef FAST_IO_GHASH_POWER
			cross = field_xor(cross, polynomial_sum(a, swap_halves(b)));
#else
			auto ax{field_xor(a, swap_halves(a))};
			auto bx{field_xor(b, swap_halves(b))};
			cross = field_xor(cross, carryless_product<0>(ax, bx));
#endif
		}

		FAST_IO_GNU_ALWAYS_INLINE field reduce() const noexcept
		{
#ifdef FAST_IO_GHASH_POWER
			auto middle{cross};
#else
			auto middle{field_xor3(cross, lo, hi)};
#endif
			auto low{field_xor(lo, to_high(middle))};
			auto high{field_xor(hi, to_low(middle))};
			constexpr word coefficients[2]{0x87, 0};
			auto polynomial{::std::bit_cast<field>(coefficients)};
			auto a{carryless_product<0>(high, polynomial)};
			auto b{carryless_product<1>(high, polynomial)};
			return field_xor(field_xor(low, a),
				field_xor(to_high(b), carryless_product<1>(b, polynomial)));
		}
	};

	FAST_IO_GNU_ALWAYS_INLINE static field multiply(field a, field b) noexcept
	{
		product value;
		value.add(a, b);
		return value.reduce();
	}

	FAST_IO_GNU_ALWAYS_INLINE field update(field state, unsigned char const *p) const noexcept
	{
		return multiply(field_xor(state, load(p)), powers[0]);
	}

#ifdef FAST_IO_GHASH_VPCLMUL256
	FAST_IO_GNU_ALWAYS_INLINE static field256 reflect256(field256 x) noexcept
	{
#if defined(__GFNI__) && __has_builtin(__builtin_ia32_vgf2p8affineqb_v32qi)
		using bytes256 [[__gnu__::__vector_size__(32)]] = char;
		constexpr auto reverse_word{::std::bit_cast<long long>(0x8040201008040201ULL)};
		constexpr field256 reverse{reverse_word, reverse_word, reverse_word, reverse_word};
		return __builtin_bit_cast(field256, __builtin_ia32_vgf2p8affineqb_v32qi(
			__builtin_bit_cast(bytes256, x), __builtin_bit_cast(bytes256, reverse), 0));
#elif __has_builtin(__builtin_ia32_pshufb256)
		using ubytes256 [[__gnu__::__vector_size__(32)]] = unsigned char;
		using sbytes256 [[__gnu__::__vector_size__(32)]] = char;
		auto v{__builtin_bit_cast(ubytes256, x)};
		constexpr sbytes256 table{
			0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15,
			0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
		auto low{__builtin_ia32_pshufb256(table, __builtin_bit_cast(sbytes256, v & 15u))};
		auto high{__builtin_ia32_pshufb256(table, __builtin_bit_cast(sbytes256, v >> 4u))};
		return __builtin_bit_cast(field256, (__builtin_bit_cast(ubytes256, low) << 4u) | __builtin_bit_cast(ubytes256, high));
#else
		auto const lo{reflect(__builtin_shufflevector(x, x, 0, 1))};
		auto const hi{reflect(__builtin_shufflevector(x, x, 2, 3))};
		return __builtin_shufflevector(lo, hi, 0, 1, 2, 3);
#endif
	}

	FAST_IO_GNU_ALWAYS_INLINE static field256 load256_raw(void const *p) noexcept
	{
		field256 v;
		__builtin_memcpy(__builtin_addressof(v), p, 32);
		return v;
	}

	FAST_IO_GNU_ALWAYS_INLINE static field256 load256(unsigned char const *p) noexcept
	{
		return reflect256(load256_raw(p));
	}

	FAST_IO_GNU_ALWAYS_INLINE static field256 pack_powers(field low_lane, field high_lane) noexcept
	{
		return __builtin_shufflevector(low_lane, high_lane, 0, 1, 2, 3);
	}

	template <int Select>
	FAST_IO_GNU_ALWAYS_INLINE static field256 carryless_product256(field256 a, field256 b) noexcept
	{
#if __has_builtin(__builtin_ia32_pclmulqdq256)
		return __builtin_ia32_pclmulqdq256(a, b, Select);
#else
		return __builtin_ia32_vpclmulqdq_v4di(a, b, Select);
#endif
	}

	struct product256
	{
		field256 lo{}, cross{}, hi{};

		FAST_IO_GNU_ALWAYS_INLINE void add(field256 a, field256 b) noexcept
		{
			lo ^= carryless_product256<0x00>(a, b);
			hi ^= carryless_product256<0x11>(a, b);
			auto const ax{a ^ __builtin_shufflevector(a, a, 1, 0, 3, 2)};
			auto const bx{b ^ __builtin_shufflevector(b, b, 1, 0, 3, 2)};
			cross ^= carryless_product256<0x00>(ax, bx);
		}

		FAST_IO_GNU_ALWAYS_INLINE field reduce() const noexcept
		{
			product folded{
				__builtin_shufflevector(lo, lo, 0, 1) ^ __builtin_shufflevector(lo, lo, 2, 3),
				__builtin_shufflevector(cross, cross, 0, 1) ^ __builtin_shufflevector(cross, cross, 2, 3),
				__builtin_shufflevector(hi, hi, 0, 1) ^ __builtin_shufflevector(hi, hi, 2, 3)};
			return folded.reduce();
		}
	};
#endif

#ifdef FAST_IO_GHASH_VPCLMUL512
	FAST_IO_GNU_ALWAYS_INLINE static field512 reflect512(field512 x) noexcept
	{
#if defined(__GFNI__) && __has_builtin(__builtin_ia32_vgf2p8affineqb_v64qi)
		using bytes512 [[__gnu__::__vector_size__(64)]] = char;
		constexpr auto reverse_word{::std::bit_cast<long long>(0x8040201008040201ULL)};
		constexpr field512 reverse{
			reverse_word, reverse_word, reverse_word, reverse_word,
			reverse_word, reverse_word, reverse_word, reverse_word};
		return __builtin_bit_cast(field512, __builtin_ia32_vgf2p8affineqb_v64qi(
			__builtin_bit_cast(bytes512, x), __builtin_bit_cast(bytes512, reverse), 0));
#elif defined(__GNUC__) || defined(__clang__)
		using ubytes512 [[__gnu__::__vector_size__(64)]] = unsigned char;
		auto v{__builtin_bit_cast(ubytes512, x)};
		constexpr ubytes512 table{
			0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15,
			0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15,
			0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15,
			0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15};
		ubytes512 const low_idx{v & 15u}, high_idx{v >> 4u};
		ubytes512 low, high;
		__asm__("vpshufb {%2, %1, %0|%0, %1, %2}" : "=v"(low) : "v"(table), "v"(low_idx));
		__asm__("vpshufb {%2, %1, %0|%0, %1, %2}" : "=v"(high) : "v"(table), "v"(high_idx));
		return __builtin_bit_cast(field512, (low << 4u) | high);
#else
		auto const lo{reflect256(__builtin_shufflevector(x, x, 0, 1, 2, 3))};
		auto const hi{reflect256(__builtin_shufflevector(x, x, 4, 5, 6, 7))};
		return __builtin_shufflevector(lo, hi, 0, 1, 2, 3, 4, 5, 6, 7);
#endif
	}

	FAST_IO_GNU_ALWAYS_INLINE static field512 load512_raw(void const *p) noexcept
	{
		field512 v;
		__builtin_memcpy(__builtin_addressof(v), p, 64);
		return v;
	}

	FAST_IO_GNU_ALWAYS_INLINE static field512 load512(unsigned char const *p) noexcept
	{
		return reflect512(load512_raw(p));
	}

	FAST_IO_GNU_ALWAYS_INLINE static field512 pack_powers512(field p0, field p1, field p2, field p3) noexcept
	{
		return __builtin_shufflevector(pack_powers(p0, p1), pack_powers(p2, p3), 0, 1, 2, 3, 4, 5, 6, 7);
	}

	template <int Select>
	FAST_IO_GNU_ALWAYS_INLINE static field512 carryless_product512(field512 a, field512 b) noexcept
	{
#if __has_builtin(__builtin_ia32_pclmulqdq512)
		return __builtin_ia32_pclmulqdq512(a, b, Select);
#else
		return __builtin_ia32_vpclmulqdq_v8di(a, b, Select);
#endif
	}

	struct product512
	{
		field512 lo{}, cross{}, hi{};

		FAST_IO_GNU_ALWAYS_INLINE void add(field512 a, field512 b) noexcept
		{
			lo ^= carryless_product512<0x00>(a, b);
			hi ^= carryless_product512<0x11>(a, b);
			auto const ax{a ^ __builtin_shufflevector(a, a, 1, 0, 3, 2, 5, 4, 7, 6)};
			auto const bx{b ^ __builtin_shufflevector(b, b, 1, 0, 3, 2, 5, 4, 7, 6)};
			cross ^= carryless_product512<0x00>(ax, bx);
		}

		FAST_IO_GNU_ALWAYS_INLINE field reduce() const noexcept
		{
			product256 folded{
				__builtin_shufflevector(lo, lo, 0, 1, 2, 3) ^ __builtin_shufflevector(lo, lo, 4, 5, 6, 7),
				__builtin_shufflevector(cross, cross, 0, 1, 2, 3) ^ __builtin_shufflevector(cross, cross, 4, 5, 6, 7),
				__builtin_shufflevector(hi, hi, 0, 1, 2, 3) ^ __builtin_shufflevector(hi, hi, 4, 5, 6, 7)};
			return folded.reduce();
		}
	};
#endif

#elif defined(__SIZEOF_INT128__)
	// Software constant-time 5-bit-hole 64x64->128 carryless Karatsuba GHASH for 64-bit targets without hardware CLMUL
	// (e.g. x86_64 SSE2/SSE3/SSSE3/SSE4.1/SSE4.2 without -mpclmul, AArch64 without PMULL, RV64 without Zbc).
	struct field { ::std::uint64_t lo{}, hi{}; };
	static constexpr unsigned group_size{8};
	field powers[group_size];

	FAST_IO_GNU_ALWAYS_INLINE static constexpr ::std::uint64_t reflect_bytes64(::std::uint64_t v) noexcept
	{
		v = ((v & 0x5555555555555555ULL) << 1u) | ((v >> 1u) & 0x5555555555555555ULL);
		v = ((v & 0x3333333333333333ULL) << 2u) | ((v >> 2u) & 0x3333333333333333ULL);
		v = ((v & 0x0f0f0f0f0f0f0f0fULL) << 4u) | ((v >> 4u) & 0x0f0f0f0f0f0f0f0fULL);
		return v;
	}

	FAST_IO_GNU_ALWAYS_INLINE static field reflect(field x) noexcept
	{
		return {reflect_bytes64(x.lo), reflect_bytes64(x.hi)};
	}

	FAST_IO_GNU_ALWAYS_INLINE static field load(unsigned char const *p) noexcept
	{
		::std::uint64_t w0, w1;
		::std::memcpy(&w0, p, 8);
		::std::memcpy(&w1, p + 8, 8);
		if constexpr (::std::endian::native == ::std::endian::big)
		{
			w0 = ::fast_io::byte_swap(w0);
			w1 = ::fast_io::byte_swap(w1);
		}
		return {reflect_bytes64(w0), reflect_bytes64(w1)};
	}

	/**
	 * @brief Constant-time 64x64->128 carryless multiplication using 5-bit-spaced hole masks.
	 * @details Each mask has at most 13 set bits separated by 4 zero bits. Any pair of products in the same
	 * congruence class mod 5 accumulates at most 13 + 13 = 26 < 32 per 5-bit slot, preventing carry bleed.
	 */
	FAST_IO_GNU_ALWAYS_INLINE static constexpr __uint128_t ct_clmul64(::std::uint64_t x, ::std::uint64_t y) noexcept
	{
		constexpr ::std::uint64_t m0{0x1084210842108421ULL};
		constexpr ::std::uint64_t m1{m0 << 1u};
		constexpr ::std::uint64_t m2{m0 << 2u};
		constexpr ::std::uint64_t m3{m0 << 3u};
		constexpr ::std::uint64_t m4{0x0842108421084210ULL};
		constexpr __uint128_t M0{(static_cast<__uint128_t>(m1) << 64u) | m0};
		constexpr __uint128_t M1{M0 << 1u};
		constexpr __uint128_t M2{M0 << 2u};
		constexpr __uint128_t M3{M0 << 3u};
		constexpr __uint128_t M4{M0 << 4u};

		auto const x0{static_cast<__uint128_t>(x & m0)}, x1{static_cast<__uint128_t>(x & m1)};
		auto const x2{static_cast<__uint128_t>(x & m2)}, x3{static_cast<__uint128_t>(x & m3)};
		auto const x4{static_cast<__uint128_t>(x & m4)};
		auto const y0{static_cast<__uint128_t>(y & m0)}, y1{static_cast<__uint128_t>(y & m1)};
		auto const y2{static_cast<__uint128_t>(y & m2)}, y3{static_cast<__uint128_t>(y & m3)};
		auto const y4{static_cast<__uint128_t>(y & m4)};

		__uint128_t const c0{((x0 * y0 + x1 * y4) & M0) ^ ((x2 * y3 + x3 * y2) & M0) ^ ((x4 * y1) & M0)};
		__uint128_t const c1{((x0 * y1 + x1 * y0) & M1) ^ ((x2 * y4 + x3 * y3) & M1) ^ ((x4 * y2) & M1)};
		__uint128_t const c2{((x0 * y2 + x1 * y1) & M2) ^ ((x2 * y0 + x3 * y4) & M2) ^ ((x4 * y3) & M2)};
		__uint128_t const c3{((x0 * y3 + x1 * y2) & M3) ^ ((x2 * y1 + x3 * y0) & M3) ^ ((x4 * y4) & M3)};
		__uint128_t const c4{((x0 * y4 + x1 * y3) & M4) ^ ((x2 * y2 + x3 * y1) & M4) ^ ((x4 * y0) & M4)};
		return c0 ^ c1 ^ c2 ^ c3 ^ c4;
	}

	FAST_IO_GNU_ALWAYS_INLINE static constexpr field field_xor(field a, field b) noexcept
	{
		return {a.lo ^ b.lo, a.hi ^ b.hi};
	}

	struct product
	{
		__uint128_t lo{}, cross{}, hi{};

		FAST_IO_GNU_ALWAYS_INLINE void add(field a, field b) noexcept
		{
			lo ^= ct_clmul64(a.lo, b.lo);
			hi ^= ct_clmul64(a.hi, b.hi);
			cross ^= ct_clmul64(a.lo ^ a.hi, b.lo ^ b.hi);
		}

		FAST_IO_GNU_ALWAYS_INLINE field reduce() const noexcept
		{
			__uint128_t const middle{cross ^ lo ^ hi};
			__uint128_t const low{lo ^ (middle << 64u)};
			__uint128_t const high{hi ^ (middle >> 64u)};
			// Fold high * 0x87 in GF(2)[x] without branches (0x87 = x^7 + x^2 + x + 1).
			auto const h0{static_cast<::std::uint64_t>(high)};
			auto const h1{static_cast<::std::uint64_t>(high >> 64u)};
			auto mul87 = [](::std::uint64_t v) constexpr noexcept -> __uint128_t {
				__uint128_t const w{v};
				return (w << 7u) ^ (w << 2u) ^ (w << 1u) ^ w;
			};
			__uint128_t const a{mul87(h0)};
			__uint128_t const b{mul87(h1)};
			__uint128_t const b_hi_folded{mul87(static_cast<::std::uint64_t>(b >> 64u))};
			__uint128_t const res{low ^ a ^ (b << 64u) ^ b_hi_folded};
			return {static_cast<::std::uint64_t>(res), static_cast<::std::uint64_t>(res >> 64u)};
		}
	};

	FAST_IO_GNU_ALWAYS_INLINE static field multiply(field a, field b) noexcept
	{
		product value;
		value.add(a, b);
		return value.reduce();
	}

	FAST_IO_GNU_ALWAYS_INLINE field update(field state, unsigned char const *p) const noexcept
	{
		return multiply(field_xor(state, load(p)), powers[0]);
	}
#define FAST_IO_GHASH_CTMUL64
#else
	// 32-bit freestanding portable constant-time bit-level fallback.
	struct field { word high{}, low{}; };
	field h;

	FAST_IO_GNU_ALWAYS_INLINE static field load(unsigned char const *p) noexcept
	{
		field value;
		::std::memcpy(&value.high,p,8);
		::std::memcpy(&value.low,p+8,8);
		return {::fast_io::big_endian(value.high), ::fast_io::big_endian(value.low)};
	}
	FAST_IO_GNU_HOT field update(field state, unsigned char const *p) const noexcept
	{
		auto block{load(p)};
		auto v{h};
		field result{};
		word words[]{state.high ^ block.high, state.low ^ block.low};
		for (auto bits : words)
		{
			for (unsigned i{}; i != 64; ++i, bits <<= 1u)
			{
				auto const mask{opaque_value(static_cast<word>(word{} - (bits >> 63u)))};
				auto const carry{opaque_value(static_cast<word>(word{} - (v.low & 1u)))};
				result.high ^= v.high & mask;
				result.low ^= v.low & mask;
				v.low = (v.low >> 1u) | (v.high << 63u);
				v.high = (v.high >> 1u) ^ (carry & 0xe100000000000000ULL);
			}
		}
		::fast_io::secure_clear(&v, sizeof(v));
		::fast_io::secure_clear_array(words);
		return result;
	}
#endif

public:
	explicit aes128gcm_key(::std::byte const *key) noexcept : cipher(key)
	{
		unsigned char block[16]{};
		auto *bytes{reinterpret_cast<::std::byte *>(block)};
		cipher.encrypt(bytes,1,bytes);
#if defined(FAST_IO_GHASH_RISCV_ZVKG) || defined(FAST_IO_GHASH_CLMUL) || defined(FAST_IO_GHASH_CTMUL64)
		powers[0] = load(block);
		for (unsigned i{1}; i != group_size; ++i) { powers[i] = multiply(powers[i-1],powers[0]); }
#else
		h = load(block);
#endif
		::fast_io::secure_clear_array(block);
	}
	aes128gcm_key(aes128gcm_key const &) = delete;
	aes128gcm_key &operator=(aes128gcm_key const &) = delete;

	~aes128gcm_key() noexcept
	{
#if defined(FAST_IO_GHASH_RISCV_ZVKG) || defined(FAST_IO_GHASH_CLMUL) || defined(FAST_IO_GHASH_CTMUL64)
		::fast_io::secure_clear(powers,sizeof(powers));
#else
		::fast_io::secure_clear(&h,sizeof(h));
#endif
	}

	/** @brief Applies CTR to at most 2^32 - 2 payload blocks. Counter 1 masks the tag and payload starts at 2. */
	FAST_IO_GNU_HOT void crypt(unsigned char const (&nonce)[12], unsigned char const *src, ::std::size_t size, unsigned char *out) const noexcept
	{
		::std::byte counter[16]{};
		::std::memcpy(counter,nonce,12);
		counter[15] = ::std::byte{2};
		if (!size) return;
		auto n{cipher.transform_ctr_bulk(counter,reinterpret_cast<::std::byte const *>(src),reinterpret_cast<::std::byte *>(out),size)};
		src += n;
		out += n;
		size -= n;
		if (size)
		{
			::std::byte stream[256];
			auto index{static_cast<::std::uint_least32_t>(2u + n / 16u)};
			while (size)
			{
				auto batch{size < sizeof(stream) ? size : sizeof(stream)};
				auto blocks{(batch + 15u) / 16u};
				for (::std::size_t i{}; i != blocks; ++i)
				{
					auto wire{::fast_io::big_endian(index++)};
					::std::memcpy(stream + i*16u,nonce,12);
					::std::memcpy(stream + i*16u + 12u,&wire,4);
				}
				cipher.encrypt(stream,blocks,stream);
#ifdef FAST_IO_DETAIL_CRYPTO_RISCV_RVV
				::fast_io::details::aes::riscv_rvv_xor_bytes(
					stream, reinterpret_cast<::std::byte const *>(src), reinterpret_cast<::std::byte *>(out), batch);
#else
				for (::std::size_t i{}; i != batch; ++i) { out[i] = src[i] ^ ::std::to_integer<unsigned char>(stream[i]); }
#endif
				size -= batch;
				out += batch;
				src += batch;
			}
			::fast_io::secure_clear_array(stream);
		}
	}

private:
	FAST_IO_GNU_HOT FAST_IO_GNU_FLATTEN field hash_padded(field state, unsigned char const *p, ::std::size_t remaining) const noexcept
	{
#ifdef FAST_IO_GHASH_RISCV_ZVKG
		if (remaining >= 64u)
		{
			::std::size_t vl32;
			__asm__("vsetvli %0, %1, e32, m4, ta, ma" : "=r"(vl32) : "r"(64u));
			auto const batch_blocks{vl32 / 4u}; // 4..16 blocks per vector group
			auto const batch_bytes{batch_blocks * 16u};
			if (remaining >= batch_bytes)
			{
				alignas(16) field rev_powers[16]{};
				for (::std::size_t i{}; i != batch_blocks; ++i)
				{
					rev_powers[i] = powers[batch_blocks - 1u - i];
				}
				alignas(16) field y_buf[16]{};
				while (remaining >= batch_bytes)
				{
					for (::std::size_t i{1}; i != batch_blocks; ++i) { y_buf[i] = field{}; }
					y_buf[0] = state;
					__asm__ volatile(
						"vsetvli zero, %4, e8, m4, ta, ma\n\t"
						"vle8.v v16, (%2)\n\t"
						"vsetvli zero, %3, e32, m4, ta, ma\n\t"
						"vle32.v v8, (%0)\n\t"
						"vle32.v v12, (%1)\n\t"
						"vghsh.vv v8, v12, v16\n\t"
						"vse32.v v8, (%0)"
						:
						: "r"(y_buf), "r"(rev_powers), "r"(p), "r"(vl32), "r"(batch_bytes)
						: "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19", "memory");
					state = y_buf[0];
					for (::std::size_t i{1}; i != batch_blocks; ++i) { state ^= y_buf[i]; }
					p += batch_bytes;
					remaining -= batch_bytes;
				}
				::fast_io::secure_clear(y_buf, sizeof(y_buf));
				::fast_io::secure_clear(rev_powers, sizeof(rev_powers));
			}
		}
#endif
#ifdef FAST_IO_GHASH_ARM_SVE2
		if (remaining >= 128u)
		{
			auto const lanes{::fast_io::details::arm_crypto_lanes()};
			if (lanes >= 8u && ::fast_io::details::arm_crypto_lanes_allowed(lanes))
			{
				auto const q_per_vec{lanes / 4u}; // 2..16 quadwords per SVE register
				auto const nvecs{16u / q_per_vec};
				auto const batch_blocks{nvecs * q_per_vec};
				auto const batch_bytes{batch_blocks * 16u};
				auto const vl_bytes{lanes * 4u};
				if (remaining >= batch_bytes)
				{
					alignas(64) field rev_powers[16];
					for (::std::size_t i{}; i != batch_blocks; ++i)
					{
						rev_powers[i] = powers[batch_blocks - 1u - i];
					}
					__SVBool_t p_all;
					__asm__("ptrue %0.b" : "=Upl"(p_all));
					while (remaining >= batch_bytes)
					{
						__SVUint64_t zLo, zCross, zHi;
						__asm__(
							"mov %0.d, #0\n\tmov %1.d, #0\n\tmov %2.d, #0"
							: "=&w"(zLo), "=&w"(zCross), "=&w"(zHi));
						for (::std::size_t v{}; v != nvecs; ++v)
						{
							__SVUint64_t zData, zPow, zT0, zT1;
							auto const *src_v{p + v * vl_bytes};
							auto const *pow_v{reinterpret_cast<unsigned char const *>(rev_powers + v * q_per_vec)};
							__asm__ volatile(
								"ld1b {%0.b}, %2/z, [%3]\n\t"
								"rbit %0.b, %2/m, %0.b\n\t"
								"ld1b {%1.b}, %2/z, [%4]"
								: "=&w"(zData), "=&w"(zPow)
								: "Upl"(p_all), "r"(src_v), "r"(pow_v)
								: "memory");
							if (v == 0u)
							{
								alignas(64) unsigned char state_buf[256]{};
								__builtin_memcpy(state_buf, &state, 16u);
								__SVUint64_t zState;
								__asm__ volatile(
									"ld1b {%1.b}, %2/z, [%3]\n\t"
									"eor %0.d, %0.d, %1.d"
									: "+&w"(zData), "=&w"(zState)
									: "Upl"(p_all), "r"(state_buf)
									: "memory");
								::fast_io::secure_clear_array(state_buf);
							}
							__asm__(
								"pmullb %3.q, %5.d, %6.d\n\t"
								"eor %0.d, %0.d, %3.d\n\t"
								"pmullt %4.q, %5.d, %6.d\n\t"
								"eor %2.d, %2.d, %4.d\n\t"
								"trn2 %3.d, %5.d, %5.d\n\t"
								"eor %3.d, %3.d, %5.d\n\t"
								"trn2 %4.d, %6.d, %6.d\n\t"
								"eor %4.d, %4.d, %6.d\n\t"
								"pmullb %3.q, %3.d, %4.d\n\t"
								"eor %1.d, %1.d, %3.d"
								: "+&w"(zLo), "+&w"(zCross), "+&w"(zHi), "=&w"(zT0), "=&w"(zT1)
								: "w"(zData), "w"(zPow));
						}
						alignas(64) field fold_lo[16]{}, fold_cross[16]{}, fold_hi[16]{};
						__asm__ volatile(
							"st1b {%0.b}, %3, [%4]\n\t"
							"st1b {%1.b}, %3, [%5]\n\t"
							"st1b {%2.b}, %3, [%6]"
							:
							: "w"(zLo), "w"(zCross), "w"(zHi), "Upl"(p_all),
							  "r"(fold_lo), "r"(fold_cross), "r"(fold_hi)
							: "memory");
						product folded{fold_lo[0], fold_cross[0], fold_hi[0]};
						for (::std::size_t q{1}; q != q_per_vec; ++q)
						{
							folded.lo ^= fold_lo[q];
							folded.cross ^= fold_cross[q];
							folded.hi ^= fold_hi[q];
						}
						state = folded.reduce();
						::fast_io::secure_clear(fold_lo, sizeof(fold_lo));
						::fast_io::secure_clear(fold_cross, sizeof(fold_cross));
						::fast_io::secure_clear(fold_hi, sizeof(fold_hi));
						p += batch_bytes;
						remaining -= batch_bytes;
					}
					::fast_io::secure_clear(rev_powers, sizeof(rev_powers));
				}
			}
		}
#endif
#ifdef FAST_IO_GHASH_VPCLMUL512
		while (remaining >= 512u)
		{
			product512 acc;
			acc.add(load512(p) ^ pack_powers512(state, field{}, field{}, field{}),
				pack_powers512(powers[31], powers[30], powers[29], powers[28]));
			acc.add(load512(p + 64u), pack_powers512(powers[27], powers[26], powers[25], powers[24]));
			acc.add(load512(p + 128u), pack_powers512(powers[23], powers[22], powers[21], powers[20]));
			acc.add(load512(p + 192u), pack_powers512(powers[19], powers[18], powers[17], powers[16]));
			acc.add(load512(p + 256u), pack_powers512(powers[15], powers[14], powers[13], powers[12]));
			acc.add(load512(p + 320u), pack_powers512(powers[11], powers[10], powers[9], powers[8]));
			acc.add(load512(p + 384u), pack_powers512(powers[7], powers[6], powers[5], powers[4]));
			acc.add(load512(p + 448u), pack_powers512(powers[3], powers[2], powers[1], powers[0]));
			state = acc.reduce();
			p += 512u;
			remaining -= 512u;
		}
		if (remaining >= 256u)
		{
			product512 acc;
			acc.add(load512(p) ^ pack_powers512(state, field{}, field{}, field{}),
				pack_powers512(powers[15], powers[14], powers[13], powers[12]));
			acc.add(load512(p + 64u), pack_powers512(powers[11], powers[10], powers[9], powers[8]));
			acc.add(load512(p + 128u), pack_powers512(powers[7], powers[6], powers[5], powers[4]));
			acc.add(load512(p + 192u), pack_powers512(powers[3], powers[2], powers[1], powers[0]));
			state = acc.reduce();
			p += 256u;
			remaining -= 256u;
		}
#elif defined(FAST_IO_GHASH_VPCLMUL256)
		if (remaining >= 256u)
		{
			auto load_hp = [&](unsigned idx) noexcept -> field256 {
				return pack_powers(powers[15u - 2u * idx], powers[14u - 2u * idx]);
			};
			do
			{
				product256 acc;
				auto const b0{load256(p) ^ pack_powers(state, field{})};
				acc.add(b0, load_hp(0u));
				acc.add(load256(p + 32u), load_hp(1u));
				acc.add(load256(p + 64u), load_hp(2u));
				acc.add(load256(p + 96u), load_hp(3u));
				acc.add(load256(p + 128u), load_hp(4u));
				acc.add(load256(p + 160u), load_hp(5u));
				acc.add(load256(p + 192u), load_hp(6u));
				acc.add(load256(p + 224u), load_hp(7u));
				state = acc.reduce();
				p += 256u;
				remaining -= 256u;
			}
			while (remaining >= 256u);
		}
#elif defined(FAST_IO_GHASH_CLMUL) || defined(FAST_IO_GHASH_CTMUL64)
		while (remaining >= 16u * group_size)
		{
			product value;
			value.add(field_xor(state,load(p)),powers[group_size-1]);
			for (unsigned i{1}; i != group_size; ++i) { value.add(load(p + 16u*i),powers[group_size-1u-i]); }
			state = value.reduce();
			p += 16u * group_size;
			remaining -= 16u * group_size;
		}
#endif
#ifdef FAST_IO_GHASH_VPCLMUL256
		if (remaining >= 64u)
		{
			auto const pairs{static_cast<unsigned>(remaining / 32u)};
			auto const top{2u * pairs - 1u};
			product256 acc;
			acc.add(load256(p) ^ pack_powers(state, field{}), pack_powers(powers[top], powers[top - 1u]));
			for (unsigned i{1}; i != pairs; ++i)
			{
				acc.add(load256(p + 32u * i), pack_powers(powers[top - 2u * i], powers[top - 2u * i - 1u]));
			}
			state = acc.reduce();
			p += 32u * pairs;
			remaining -= 32u * pairs;
		}
#endif
#if defined(FAST_IO_GHASH_CLMUL) || defined(FAST_IO_GHASH_CTMUL64)
		if (remaining >= 32u)
		{
			auto blocks{static_cast<unsigned>(remaining / 16u)};
			product value;
			value.add(field_xor(state, load(p)), powers[blocks - 1]);
			for (unsigned i{1}; i != blocks; ++i)
			{
				value.add(load(p + 16u * i), powers[blocks - 1u - i]);
			}
			state = value.reduce();
			p += 16u * blocks;
			remaining -= 16u * blocks;
		}
#endif
		while (remaining >= 16u)
		{
			state = update(state, p);
			p += 16;
			remaining -= 16;
		}
		if (remaining)
		{
			unsigned char block[16]{};
			::std::memcpy(block,p,remaining);
			state = update(state,block);
			::fast_io::secure_clear_array(block);
		}
		return state;
	}

	FAST_IO_GNU_ALWAYS_INLINE void finalize_tag(field state, unsigned char const (&nonce)[12],
		::std::size_t aad_size, ::std::size_t text_size, unsigned char *out) const noexcept
	{
		unsigned char length_block[16]{};
		auto aad_bits{::fast_io::big_endian(static_cast<word>(aad_size) * 8u)};
		::std::memcpy(length_block,&aad_bits,8);
		auto bits{::fast_io::big_endian(static_cast<word>(text_size) * 8u)};
		::std::memcpy(length_block+8,&bits,8);
		state = update(state,length_block);
		unsigned char mask[16]{};
		::std::memcpy(mask,nonce,12);
		mask[15] = 1;
		auto *bytes{reinterpret_cast<::std::byte *>(mask)};
		cipher.encrypt(bytes,1,bytes);
#if defined(FAST_IO_GHASH_RISCV_ZVKG) || defined(FAST_IO_GHASH_CLMUL)
		field pad;
		::std::memcpy(&pad,mask,16);
		auto result{field_xor(reflect(state),pad)};
		::std::memcpy(out,&result,16);
		::fast_io::secure_clear(&pad,sizeof(pad));
#elif defined(FAST_IO_GHASH_CTMUL64)
		auto reflected{reflect(state)};
		if constexpr (::std::endian::native == ::std::endian::big)
		{
			reflected.lo = ::fast_io::byte_swap(reflected.lo);
			reflected.hi = ::fast_io::byte_swap(reflected.hi);
		}
		::std::uint64_t pad0, pad1;
		::std::memcpy(&pad0, mask, 8);
		::std::memcpy(&pad1, mask + 8, 8);
		reflected.lo ^= pad0;
		reflected.hi ^= pad1;
		::std::memcpy(out, &reflected.lo, 8);
		::std::memcpy(out + 8, &reflected.hi, 8);
		::fast_io::secure_clear(&reflected, sizeof(reflected));
#else
		state.high = ::fast_io::big_endian(state.high);
		state.low = ::fast_io::big_endian(state.low);
		::std::memcpy(out,&state.high,8);
		::std::memcpy(out+8,&state.low,8);
		for (unsigned i{}; i != 16; ++i) { out[i] ^= mask[i]; }
#endif
		::fast_io::secure_clear(&state,sizeof(state));
		::fast_io::secure_clear_array(mask);
	}

	FAST_IO_GNU_ALWAYS_INLINE void encrypt_tail_and_finalize(
		field state, unsigned char const (&nonce)[12], ::std::uint_least32_t next_index,
		unsigned char const *src, ::std::size_t size, unsigned char *dst,
		unsigned char *output_tag, ::std::size_t aad_size, ::std::size_t total_size) const noexcept
	{
		if (size)
		{
			::std::byte stream[256];
			auto blocks{(size + 15u) / 16u};
			for (::std::size_t i{}; i != blocks; ++i)
			{
				auto wire{::fast_io::big_endian(next_index++)};
				::std::memcpy(stream + i * 16u, nonce, 12);
				::std::memcpy(stream + i * 16u + 12u, &wire, 4);
			}
			cipher.encrypt(stream, blocks, stream);
			for (::std::size_t i{}; i != size; ++i)
			{
				dst[i] = src[i] ^ ::std::to_integer<unsigned char>(stream[i]);
			}
			::fast_io::secure_clear_array(stream);
			state = hash_padded(state, dst, size);
		}
		finalize_tag(state, nonce, aad_size, total_size, output_tag);
	}

#ifdef FAST_IO_GCM_VAES512_STITCHED
	FAST_IO_GNU_ALWAYS_INLINE static field512 vaes_round512(field512 s, field512 k) noexcept
	{
#if __has_builtin(__builtin_ia32_aesenc512)
		return __builtin_ia32_aesenc512(s, k);
#else
		using bytes512 [[__gnu__::__vector_size__(64)]] = char;
		return __builtin_bit_cast(field512, __builtin_ia32_vaesenc_v64qi(__builtin_bit_cast(bytes512, s), __builtin_bit_cast(bytes512, k)));
#endif
	}

	FAST_IO_GNU_ALWAYS_INLINE static field512 vaes_last512(field512 s, field512 k) noexcept
	{
#if __has_builtin(__builtin_ia32_aesenclast512)
		return __builtin_ia32_aesenclast512(s, k);
#else
		using bytes512 [[__gnu__::__vector_size__(64)]] = char;
		return __builtin_bit_cast(field512, __builtin_ia32_vaesenclast_v64qi(__builtin_bit_cast(bytes512, s), __builtin_bit_cast(bytes512, k)));
#endif
	}

	/** @brief Single-pass stitched 512-bit VAES + VPCLMULQDQ encryption for AVX-512 and AVX10-512 (32 ZMM registers). */
	FAST_IO_GNU_HOT FAST_IO_GNU_FLATTEN void seal_stitched_vaes512(
		unsigned char const (&nonce)[12], unsigned char const *src, ::std::size_t size,
		unsigned char *dst, unsigned char *output_tag, bytes_view aad) const noexcept
	{
		using u32x16 [[__gnu__::__vector_size__(64)]] = unsigned;
		using u8x64 [[__gnu__::__vector_size__(64)]] = unsigned char;

		auto state{hash_padded(field{}, reinterpret_cast<unsigned char const *>(aad.data()), aad.size())};
		auto const total_size{size};

		auto load_rk512 = [&](unsigned r) noexcept -> field512 {
			field k128{load128_raw(cipher.round_keys + 16u * r)};
			return pack_powers512(k128, k128, k128, k128);
		};
		auto load_hp512 = [&](unsigned idx, unsigned base_top) noexcept -> field512 {
			auto const top{base_top - 4u * idx};
			return pack_powers512(powers[top], powers[top - 1u], powers[top - 2u], powers[top - 3u]);
		};

		auto const rk0{load_rk512(0u)}, rk1{load_rk512(1u)}, rk2{load_rk512(2u)}, rk3{load_rk512(3u)};
		auto const rk4{load_rk512(4u)}, rk5{load_rk512(5u)}, rk6{load_rk512(6u)}, rk7{load_rk512(7u)};
		auto const rk8{load_rk512(8u)}, rk9{load_rk512(9u)}, rk10{load_rk512(10u)};

		unsigned w0, w1, w2;
		__builtin_memcpy(&w0, nonce, 4);
		__builtin_memcpy(&w1, nonce + 4, 4);
		__builtin_memcpy(&w2, nonce + 8, 4);
		u32x16 ctr_base{w0, w1, w2, 2u, w0, w1, w2, 3u, w0, w1, w2, 4u, w0, w1, w2, 5u};
		constexpr u32x16 step4{0, 0, 0, 4u, 0, 0, 0, 4u, 0, 0, 0, 4u, 0, 0, 0, 4u};
		constexpr u32x16 step32{0, 0, 0, 32u, 0, 0, 0, 32u, 0, 0, 0, 32u, 0, 0, 0, 32u};

		auto make_ctr = [&](u32x16 c) noexcept -> field512 {
			auto bytes{__builtin_bit_cast(u8x64, c)};
			auto swapped{__builtin_shufflevector(bytes, bytes,
				0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 15, 14, 13, 12,
				16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 31, 30, 29, 28,
				32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 47, 46, 45, 44,
				48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 63, 62, 61, 60)};
			return __builtin_bit_cast(field512, swapped) ^ rk0;
		};

		if (size >= 512u)
		{
			field512 s0{make_ctr(ctr_base)}, s1{make_ctr(ctr_base + step4)};
			field512 s2{make_ctr(ctr_base + step4 * 2u)}, s3{make_ctr(ctr_base + step4 * 3u)};
			field512 s4{make_ctr(ctr_base + step4 * 4u)}, s5{make_ctr(ctr_base + step4 * 5u)};
			field512 s6{make_ctr(ctr_base + step4 * 6u)}, s7{make_ctr(ctr_base + step4 * 7u)};
			ctr_base += step32;

			auto round_all = [&](field512 rkr) noexcept {
				s0 = vaes_round512(s0, rkr); s1 = vaes_round512(s1, rkr);
				s2 = vaes_round512(s2, rkr); s3 = vaes_round512(s3, rkr);
				s4 = vaes_round512(s4, rkr); s5 = vaes_round512(s5, rkr);
				s6 = vaes_round512(s6, rkr); s7 = vaes_round512(s7, rkr);
			};
			round_all(rk1); round_all(rk2); round_all(rk3); round_all(rk4); round_all(rk5);
			round_all(rk6); round_all(rk7); round_all(rk8); round_all(rk9);

			field512 c0{vaes_last512(s0, rk10) ^ load512_raw(src)};
			field512 c1{vaes_last512(s1, rk10) ^ load512_raw(src + 64u)};
			field512 c2{vaes_last512(s2, rk10) ^ load512_raw(src + 128u)};
			field512 c3{vaes_last512(s3, rk10) ^ load512_raw(src + 192u)};
			field512 c4{vaes_last512(s4, rk10) ^ load512_raw(src + 256u)};
			field512 c5{vaes_last512(s5, rk10) ^ load512_raw(src + 320u)};
			field512 c6{vaes_last512(s6, rk10) ^ load512_raw(src + 384u)};
			field512 c7{vaes_last512(s7, rk10) ^ load512_raw(src + 448u)};
			__builtin_memcpy(dst, &c0, 64); __builtin_memcpy(dst + 64u, &c1, 64);
			__builtin_memcpy(dst + 128u, &c2, 64); __builtin_memcpy(dst + 192u, &c3, 64);
			__builtin_memcpy(dst + 256u, &c4, 64); __builtin_memcpy(dst + 320u, &c5, 64);
			__builtin_memcpy(dst + 384u, &c6, 64); __builtin_memcpy(dst + 448u, &c7, 64);
			src += 512u; dst += 512u; size -= 512u;

			while (size >= 512u)
			{
				s0 = make_ctr(ctr_base); s1 = make_ctr(ctr_base + step4);
				s2 = make_ctr(ctr_base + step4 * 2u); s3 = make_ctr(ctr_base + step4 * 3u);
				s4 = make_ctr(ctr_base + step4 * 4u); s5 = make_ctr(ctr_base + step4 * 5u);
				s6 = make_ctr(ctr_base + step4 * 6u); s7 = make_ctr(ctr_base + step4 * 7u);
				ctr_base += step32;

				product512 acc;
				round_all(rk1); acc.add(reflect512(c0) ^ pack_powers512(state, field{}, field{}, field{}), load_hp512(0u, 31u));
				round_all(rk2); acc.add(reflect512(c1), load_hp512(1u, 31u));
				round_all(rk3); acc.add(reflect512(c2), load_hp512(2u, 31u));
				round_all(rk4); acc.add(reflect512(c3), load_hp512(3u, 31u));
				round_all(rk5); acc.add(reflect512(c4), load_hp512(4u, 31u));
				round_all(rk6); acc.add(reflect512(c5), load_hp512(5u, 31u));
				round_all(rk7); acc.add(reflect512(c6), load_hp512(6u, 31u));
				round_all(rk8); acc.add(reflect512(c7), load_hp512(7u, 31u));
				round_all(rk9); state = acc.reduce();

				c0 = vaes_last512(s0, rk10) ^ load512_raw(src);
				c1 = vaes_last512(s1, rk10) ^ load512_raw(src + 64u);
				c2 = vaes_last512(s2, rk10) ^ load512_raw(src + 128u);
				c3 = vaes_last512(s3, rk10) ^ load512_raw(src + 192u);
				c4 = vaes_last512(s4, rk10) ^ load512_raw(src + 256u);
				c5 = vaes_last512(s5, rk10) ^ load512_raw(src + 320u);
				c6 = vaes_last512(s6, rk10) ^ load512_raw(src + 384u);
				c7 = vaes_last512(s7, rk10) ^ load512_raw(src + 448u);
				__builtin_memcpy(dst, &c0, 64); __builtin_memcpy(dst + 64u, &c1, 64);
				__builtin_memcpy(dst + 128u, &c2, 64); __builtin_memcpy(dst + 192u, &c3, 64);
				__builtin_memcpy(dst + 256u, &c4, 64); __builtin_memcpy(dst + 320u, &c5, 64);
				__builtin_memcpy(dst + 384u, &c6, 64); __builtin_memcpy(dst + 448u, &c7, 64);
				src += 512u; dst += 512u; size -= 512u;
			}
			product512 acc;
			acc.add(reflect512(c0) ^ pack_powers512(state, field{}, field{}, field{}), load_hp512(0u, 31u));
			acc.add(reflect512(c1), load_hp512(1u, 31u));
			acc.add(reflect512(c2), load_hp512(2u, 31u));
			acc.add(reflect512(c3), load_hp512(3u, 31u));
			acc.add(reflect512(c4), load_hp512(4u, 31u));
			acc.add(reflect512(c5), load_hp512(5u, 31u));
			acc.add(reflect512(c6), load_hp512(6u, 31u));
			acc.add(reflect512(c7), load_hp512(7u, 31u));
			state = acc.reduce();
		}

		if (size >= 256u)
		{
			field512 s0{make_ctr(ctr_base)}, s1{make_ctr(ctr_base + step4)};
			field512 s2{make_ctr(ctr_base + step4 * 2u)}, s3{make_ctr(ctr_base + step4 * 3u)};
			ctr_base += step4 * 4u;
			auto round4 = [&](field512 rkr) noexcept {
				s0 = vaes_round512(s0, rkr); s1 = vaes_round512(s1, rkr);
				s2 = vaes_round512(s2, rkr); s3 = vaes_round512(s3, rkr);
			};
			round4(rk1); round4(rk2); round4(rk3); round4(rk4); round4(rk5);
			round4(rk6); round4(rk7); round4(rk8); round4(rk9);
			field512 const c0{vaes_last512(s0, rk10) ^ load512_raw(src)};
			field512 const c1{vaes_last512(s1, rk10) ^ load512_raw(src + 64u)};
			field512 const c2{vaes_last512(s2, rk10) ^ load512_raw(src + 128u)};
			field512 const c3{vaes_last512(s3, rk10) ^ load512_raw(src + 192u)};
			__builtin_memcpy(dst, &c0, 64); __builtin_memcpy(dst + 64u, &c1, 64);
			__builtin_memcpy(dst + 128u, &c2, 64); __builtin_memcpy(dst + 192u, &c3, 64);
			product512 acc;
			acc.add(reflect512(c0) ^ pack_powers512(state, field{}, field{}, field{}), load_hp512(0u, 15u));
			acc.add(reflect512(c1), load_hp512(1u, 15u));
			acc.add(reflect512(c2), load_hp512(2u, 15u));
			acc.add(reflect512(c3), load_hp512(3u, 15u));
			state = acc.reduce();
			src += 256u; dst += 256u; size -= 256u;
		}
		encrypt_tail_and_finalize(state, nonce, ctr_base[3], src, size, dst, output_tag, aad.size(), total_size);
	}
#endif

#ifdef FAST_IO_GCM_VAES256_STITCHED
	FAST_IO_GNU_ALWAYS_INLINE static field256 vaes_round256(field256 s, field256 k) noexcept
	{
#if __has_builtin(__builtin_ia32_aesenc256)
		return __builtin_ia32_aesenc256(s, k);
#else
		using bytes256 [[__gnu__::__vector_size__(32)]] = char;
		return __builtin_bit_cast(field256, __builtin_ia32_vaesenc_v32qi(__builtin_bit_cast(bytes256, s), __builtin_bit_cast(bytes256, k)));
#endif
	}

	FAST_IO_GNU_ALWAYS_INLINE static field256 vaes_last256(field256 s, field256 k) noexcept
	{
#if __has_builtin(__builtin_ia32_aesenclast256)
		return __builtin_ia32_aesenclast256(s, k);
#else
		using bytes256 [[__gnu__::__vector_size__(32)]] = char;
		return __builtin_bit_cast(field256, __builtin_ia32_vaesenclast_v32qi(__builtin_bit_cast(bytes256, s), __builtin_bit_cast(bytes256, k)));
#endif
	}

	/** @brief Single-pass stitched VAES-256 CTR + VPCLMULQDQ-256 GHASH encryption (AVX2 and AVX10-256). */
	FAST_IO_GNU_HOT FAST_IO_GNU_FLATTEN void seal_stitched_vaes256(
		unsigned char const (&nonce)[12], unsigned char const *src, ::std::size_t size,
		unsigned char *dst, unsigned char *output_tag, bytes_view aad) const noexcept
	{
		using u32x8 [[__gnu__::__vector_size__(32)]] = unsigned;
		using u8x32 [[__gnu__::__vector_size__(32)]] = unsigned char;

		auto state{hash_padded(field{}, reinterpret_cast<unsigned char const *>(aad.data()), aad.size())};
		auto const total_size{size};

		auto load_rk = [&](unsigned r) noexcept -> field256 {
			field k128{load128_raw(cipher.round_keys + 16u * r)};
			return pack_powers(k128, k128);
		};
		auto load_hp = [&](unsigned idx) noexcept -> field256 {
			return pack_powers(powers[15u - 2u * idx], powers[14u - 2u * idx]);
		};

		unsigned w0, w1, w2;
		__builtin_memcpy(&w0, nonce, 4);
		__builtin_memcpy(&w1, nonce + 4, 4);
		__builtin_memcpy(&w2, nonce + 8, 4);
		u32x8 ctr_base{w0, w1, w2, 2u, w0, w1, w2, 3u};
		constexpr u32x8 step2{0, 0, 0, 2u, 0, 0, 0, 2u};
		constexpr u32x8 step16{0, 0, 0, 16u, 0, 0, 0, 16u};
		auto const rk0{load_rk(0u)};
		auto const rk10{load_rk(10u)};

		auto make_ctr = [&](u32x8 c) noexcept -> field256 {
			auto bytes{__builtin_bit_cast(u8x32, c)};
			auto swapped{__builtin_shufflevector(bytes, bytes,
				0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 15, 14, 13, 12,
				16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 31, 30, 29, 28)};
			return __builtin_bit_cast(field256, swapped) ^ rk0;
		};

		field256 s0{make_ctr(ctr_base)}, s1{make_ctr(ctr_base + step2)};
		field256 s2{make_ctr(ctr_base + step2 * 2u)}, s3{make_ctr(ctr_base + step2 * 3u)};
		field256 s4{make_ctr(ctr_base + step2 * 4u)}, s5{make_ctr(ctr_base + step2 * 5u)};
		field256 s6{make_ctr(ctr_base + step2 * 6u)}, s7{make_ctr(ctr_base + step2 * 7u)};
		ctr_base += step16;

		for (unsigned r{1}; r != 10u; ++r)
		{
			auto const rkr{load_rk(r)};
			s0 = vaes_round256(s0, rkr); s1 = vaes_round256(s1, rkr);
			s2 = vaes_round256(s2, rkr); s3 = vaes_round256(s3, rkr);
			s4 = vaes_round256(s4, rkr); s5 = vaes_round256(s5, rkr);
			s6 = vaes_round256(s6, rkr); s7 = vaes_round256(s7, rkr);
		}
		field256 c0{vaes_last256(s0, rk10) ^ load256_raw(src)};
		field256 c1{vaes_last256(s1, rk10) ^ load256_raw(src + 32u)};
		field256 c2{vaes_last256(s2, rk10) ^ load256_raw(src + 64u)};
		field256 c3{vaes_last256(s3, rk10) ^ load256_raw(src + 96u)};
		field256 c4{vaes_last256(s4, rk10) ^ load256_raw(src + 128u)};
		field256 c5{vaes_last256(s5, rk10) ^ load256_raw(src + 160u)};
		field256 c6{vaes_last256(s6, rk10) ^ load256_raw(src + 192u)};
		field256 c7{vaes_last256(s7, rk10) ^ load256_raw(src + 224u)};
		__builtin_memcpy(dst, &c0, 32); __builtin_memcpy(dst + 32u, &c1, 32);
		__builtin_memcpy(dst + 64u, &c2, 32); __builtin_memcpy(dst + 96u, &c3, 32);
		__builtin_memcpy(dst + 128u, &c4, 32); __builtin_memcpy(dst + 160u, &c5, 32);
		__builtin_memcpy(dst + 192u, &c6, 32); __builtin_memcpy(dst + 224u, &c7, 32);
		src += 256u; dst += 256u; size -= 256u;

		while (size >= 256u)
		{
			s0 = make_ctr(ctr_base); s1 = make_ctr(ctr_base + step2);
			s2 = make_ctr(ctr_base + step2 * 2u); s3 = make_ctr(ctr_base + step2 * 3u);
			s4 = make_ctr(ctr_base + step2 * 4u); s5 = make_ctr(ctr_base + step2 * 5u);
			s6 = make_ctr(ctr_base + step2 * 6u); s7 = make_ctr(ctr_base + step2 * 7u);
			ctr_base += step16;

			auto step_round = [&](unsigned r) noexcept {
				auto const rkr{load_rk(r)};
				s0 = vaes_round256(s0, rkr); s1 = vaes_round256(s1, rkr);
				s2 = vaes_round256(s2, rkr); s3 = vaes_round256(s3, rkr);
				s4 = vaes_round256(s4, rkr); s5 = vaes_round256(s5, rkr);
				s6 = vaes_round256(s6, rkr); s7 = vaes_round256(s7, rkr);
			};

			product256 acc;
			step_round(1u); acc.add(reflect256(c0) ^ pack_powers(state, field{}), load_hp(0u));
			step_round(2u); acc.add(reflect256(c1), load_hp(1u));
			step_round(3u); acc.add(reflect256(c2), load_hp(2u));
			step_round(4u); acc.add(reflect256(c3), load_hp(3u));
			step_round(5u); acc.add(reflect256(c4), load_hp(4u));
			step_round(6u); acc.add(reflect256(c5), load_hp(5u));
			step_round(7u); acc.add(reflect256(c6), load_hp(6u));
			step_round(8u); acc.add(reflect256(c7), load_hp(7u));
			step_round(9u); state = acc.reduce();

			c0 = vaes_last256(s0, rk10) ^ load256_raw(src);
			c1 = vaes_last256(s1, rk10) ^ load256_raw(src + 32u);
			c2 = vaes_last256(s2, rk10) ^ load256_raw(src + 64u);
			c3 = vaes_last256(s3, rk10) ^ load256_raw(src + 96u);
			c4 = vaes_last256(s4, rk10) ^ load256_raw(src + 128u);
			c5 = vaes_last256(s5, rk10) ^ load256_raw(src + 160u);
			c6 = vaes_last256(s6, rk10) ^ load256_raw(src + 192u);
			c7 = vaes_last256(s7, rk10) ^ load256_raw(src + 224u);
			__builtin_memcpy(dst, &c0, 32); __builtin_memcpy(dst + 32u, &c1, 32);
			__builtin_memcpy(dst + 64u, &c2, 32); __builtin_memcpy(dst + 96u, &c3, 32);
			__builtin_memcpy(dst + 128u, &c4, 32); __builtin_memcpy(dst + 160u, &c5, 32);
			__builtin_memcpy(dst + 192u, &c6, 32); __builtin_memcpy(dst + 224u, &c7, 32);
			src += 256u; dst += 256u; size -= 256u;
		}

		product256 acc;
		acc.add(reflect256(c0) ^ pack_powers(state, field{}), load_hp(0u));
		acc.add(reflect256(c1), load_hp(1u));
		acc.add(reflect256(c2), load_hp(2u));
		acc.add(reflect256(c3), load_hp(3u));
		acc.add(reflect256(c4), load_hp(4u));
		acc.add(reflect256(c5), load_hp(5u));
		acc.add(reflect256(c6), load_hp(6u));
		acc.add(reflect256(c7), load_hp(7u));
		state = acc.reduce();

		encrypt_tail_and_finalize(state, nonce, ctr_base[3], src, size, dst, output_tag, aad.size(), total_size);
	}
#endif

#if defined(FAST_IO_GCM_AES128_STITCHED) && !defined(FAST_IO_GCM_VAES256_STITCHED)
	/** @brief Single-pass stitched 8-block 128-bit XMM AES-NI/VEX-AES + PCLMULQDQ encryption (SSE4/AVX/non-VAES AVX2). */
	FAST_IO_GNU_HOT FAST_IO_GNU_FLATTEN void seal_stitched_aes128(
		unsigned char const (&nonce)[12], unsigned char const *src, ::std::size_t size,
		unsigned char *dst, unsigned char *output_tag, bytes_view aad) const noexcept
	{
		using u32x4 [[__gnu__::__vector_size__(16)]] = unsigned;
		using u8x16 [[__gnu__::__vector_size__(16)]] = unsigned char;

		auto state{hash_padded(field{}, reinterpret_cast<unsigned char const *>(aad.data()), aad.size())};
		auto const total_size{size};

		unsigned w0, w1, w2;
		__builtin_memcpy(&w0, nonce, 4);
		__builtin_memcpy(&w1, nonce + 4, 4);
		__builtin_memcpy(&w2, nonce + 8, 4);
		::std::uint_least32_t ctr{2u};
		auto const rk0{load128_raw(cipher.round_keys)};
		auto const rk10{load128_raw(cipher.round_keys + 160u)};

		auto make_ctr128 = [&](::std::uint_least32_t c) noexcept -> field {
			u32x4 v{w0, w1, w2, c};
			auto bytes{__builtin_bit_cast(u8x16, v)};
			auto swapped{__builtin_shufflevector(bytes, bytes, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 15, 14, 13, 12)};
			return __builtin_bit_cast(field, swapped) ^ rk0;
		};

		field s0{make_ctr128(ctr + 0u)}, s1{make_ctr128(ctr + 1u)}, s2{make_ctr128(ctr + 2u)}, s3{make_ctr128(ctr + 3u)};
		field s4{make_ctr128(ctr + 4u)}, s5{make_ctr128(ctr + 5u)}, s6{make_ctr128(ctr + 6u)}, s7{make_ctr128(ctr + 7u)};
		ctr += 8u;

		for (unsigned r{1u}; r != 10u; ++r)
		{
			auto const rkr{load128_raw(cipher.round_keys + 16u * r)};
			s0 = __builtin_ia32_aesenc128(s0, rkr); s1 = __builtin_ia32_aesenc128(s1, rkr);
			s2 = __builtin_ia32_aesenc128(s2, rkr); s3 = __builtin_ia32_aesenc128(s3, rkr);
			s4 = __builtin_ia32_aesenc128(s4, rkr); s5 = __builtin_ia32_aesenc128(s5, rkr);
			s6 = __builtin_ia32_aesenc128(s6, rkr); s7 = __builtin_ia32_aesenc128(s7, rkr);
		}
		field c0{__builtin_ia32_aesenclast128(s0, rk10) ^ load128_raw(src)};
		field c1{__builtin_ia32_aesenclast128(s1, rk10) ^ load128_raw(src + 16u)};
		field c2{__builtin_ia32_aesenclast128(s2, rk10) ^ load128_raw(src + 32u)};
		field c3{__builtin_ia32_aesenclast128(s3, rk10) ^ load128_raw(src + 48u)};
		field c4{__builtin_ia32_aesenclast128(s4, rk10) ^ load128_raw(src + 64u)};
		field c5{__builtin_ia32_aesenclast128(s5, rk10) ^ load128_raw(src + 80u)};
		field c6{__builtin_ia32_aesenclast128(s6, rk10) ^ load128_raw(src + 96u)};
		field c7{__builtin_ia32_aesenclast128(s7, rk10) ^ load128_raw(src + 112u)};
		__builtin_memcpy(dst, &c0, 16); __builtin_memcpy(dst + 16u, &c1, 16);
		__builtin_memcpy(dst + 32u, &c2, 16); __builtin_memcpy(dst + 48u, &c3, 16);
		__builtin_memcpy(dst + 64u, &c4, 16); __builtin_memcpy(dst + 80u, &c5, 16);
		__builtin_memcpy(dst + 96u, &c6, 16); __builtin_memcpy(dst + 112u, &c7, 16);
		src += 128u; dst += 128u; size -= 128u;

		while (size >= 128u)
		{
			s0 = make_ctr128(ctr + 0u); s1 = make_ctr128(ctr + 1u); s2 = make_ctr128(ctr + 2u); s3 = make_ctr128(ctr + 3u);
			s4 = make_ctr128(ctr + 4u); s5 = make_ctr128(ctr + 5u); s6 = make_ctr128(ctr + 6u); s7 = make_ctr128(ctr + 7u);
			ctr += 8u;

			auto step_round = [&](unsigned r) noexcept {
				auto const rkr{load128_raw(cipher.round_keys + 16u * r)};
				s0 = __builtin_ia32_aesenc128(s0, rkr); s1 = __builtin_ia32_aesenc128(s1, rkr);
				s2 = __builtin_ia32_aesenc128(s2, rkr); s3 = __builtin_ia32_aesenc128(s3, rkr);
				s4 = __builtin_ia32_aesenc128(s4, rkr); s5 = __builtin_ia32_aesenc128(s5, rkr);
				s6 = __builtin_ia32_aesenc128(s6, rkr); s7 = __builtin_ia32_aesenc128(s7, rkr);
			};

			product acc;
			step_round(1u); acc.add(reflect(c0) ^ state, powers[7]);
			step_round(2u); acc.add(reflect(c1), powers[6]);
			step_round(3u); acc.add(reflect(c2), powers[5]);
			step_round(4u); acc.add(reflect(c3), powers[4]);
			step_round(5u); acc.add(reflect(c4), powers[3]);
			step_round(6u); acc.add(reflect(c5), powers[2]);
			step_round(7u); acc.add(reflect(c6), powers[1]);
			step_round(8u); acc.add(reflect(c7), powers[0]);
			step_round(9u); state = acc.reduce();

			c0 = __builtin_ia32_aesenclast128(s0, rk10) ^ load128_raw(src);
			c1 = __builtin_ia32_aesenclast128(s1, rk10) ^ load128_raw(src + 16u);
			c2 = __builtin_ia32_aesenclast128(s2, rk10) ^ load128_raw(src + 32u);
			c3 = __builtin_ia32_aesenclast128(s3, rk10) ^ load128_raw(src + 48u);
			c4 = __builtin_ia32_aesenclast128(s4, rk10) ^ load128_raw(src + 64u);
			c5 = __builtin_ia32_aesenclast128(s5, rk10) ^ load128_raw(src + 80u);
			c6 = __builtin_ia32_aesenclast128(s6, rk10) ^ load128_raw(src + 96u);
			c7 = __builtin_ia32_aesenclast128(s7, rk10) ^ load128_raw(src + 112u);
			__builtin_memcpy(dst, &c0, 16); __builtin_memcpy(dst + 16u, &c1, 16);
			__builtin_memcpy(dst + 32u, &c2, 16); __builtin_memcpy(dst + 48u, &c3, 16);
			__builtin_memcpy(dst + 64u, &c4, 16); __builtin_memcpy(dst + 80u, &c5, 16);
			__builtin_memcpy(dst + 96u, &c6, 16); __builtin_memcpy(dst + 112u, &c7, 16);
			src += 128u; dst += 128u; size -= 128u;
		}

		product acc;
		acc.add(reflect(c0) ^ state, powers[7]);
		acc.add(reflect(c1), powers[6]);
		acc.add(reflect(c2), powers[5]);
		acc.add(reflect(c3), powers[4]);
		acc.add(reflect(c4), powers[3]);
		acc.add(reflect(c5), powers[2]);
		acc.add(reflect(c6), powers[1]);
		acc.add(reflect(c7), powers[0]);
		state = acc.reduce();

		encrypt_tail_and_finalize(state, nonce, ctr, src, size, dst, output_tag, aad.size(), total_size);
	}
#endif

#ifdef FAST_IO_GCM_ARM_STITCHED
	FAST_IO_GNU_ALWAYS_INLINE static field arm_aese_mc(field s, field k) noexcept
	{
		__asm__("aese %0.16b, %1.16b\n\taesmc %0.16b, %0.16b" : "+w"(s) : "w"(k));
		return s;
	}

	FAST_IO_GNU_ALWAYS_INLINE static field arm_aese_last(field s, field penult, field final_k) noexcept
	{
		__asm__("aese %0.16b, %1.16b" : "+w"(s) : "w"(penult));
		return s ^ final_k;
	}

	/** @brief Single-pass stitched 8-block AArch64 AESE/AESMC + PMULL/PMULL2 (+ EOR3) encryption. */
	FAST_IO_GNU_HOT FAST_IO_GNU_FLATTEN void seal_stitched_arm(
		unsigned char const (&nonce)[12], unsigned char const *src, ::std::size_t size,
		unsigned char *dst, unsigned char *output_tag, bytes_view aad) const noexcept
	{
		using u32x4 [[__gnu__::__vector_size__(16)]] = unsigned;

		auto state{hash_padded(field{}, reinterpret_cast<unsigned char const *>(aad.data()), aad.size())};
		auto const total_size{size};

		unsigned w0, w1, w2;
		__builtin_memcpy(&w0, nonce, 4);
		__builtin_memcpy(&w1, nonce + 4, 4);
		__builtin_memcpy(&w2, nonce + 8, 4);
		::std::uint_least32_t ctr{2u};
		auto const rk9{load128_raw(cipher.round_keys + 144u)};
		auto const rk10{load128_raw(cipher.round_keys + 160u)};

		auto make_ctr128 = [&](::std::uint_least32_t c) noexcept -> field {
			u32x4 v{w0, w1, w2, ::fast_io::big_endian(c)};
			return __builtin_bit_cast(field, v);
		};

		field s0{make_ctr128(ctr + 0u)}, s1{make_ctr128(ctr + 1u)}, s2{make_ctr128(ctr + 2u)}, s3{make_ctr128(ctr + 3u)};
		field s4{make_ctr128(ctr + 4u)}, s5{make_ctr128(ctr + 5u)}, s6{make_ctr128(ctr + 6u)}, s7{make_ctr128(ctr + 7u)};
		ctr += 8u;

		for (unsigned r{}; r != 9u; ++r)
		{
			auto const rkr{load128_raw(cipher.round_keys + 16u * r)};
			s0 = arm_aese_mc(s0, rkr); s1 = arm_aese_mc(s1, rkr);
			s2 = arm_aese_mc(s2, rkr); s3 = arm_aese_mc(s3, rkr);
			s4 = arm_aese_mc(s4, rkr); s5 = arm_aese_mc(s5, rkr);
			s6 = arm_aese_mc(s6, rkr); s7 = arm_aese_mc(s7, rkr);
		}
		field c0{arm_aese_last(s0, rk9, rk10) ^ load128_raw(src)};
		field c1{arm_aese_last(s1, rk9, rk10) ^ load128_raw(src + 16u)};
		field c2{arm_aese_last(s2, rk9, rk10) ^ load128_raw(src + 32u)};
		field c3{arm_aese_last(s3, rk9, rk10) ^ load128_raw(src + 48u)};
		field c4{arm_aese_last(s4, rk9, rk10) ^ load128_raw(src + 64u)};
		field c5{arm_aese_last(s5, rk9, rk10) ^ load128_raw(src + 80u)};
		field c6{arm_aese_last(s6, rk9, rk10) ^ load128_raw(src + 96u)};
		field c7{arm_aese_last(s7, rk9, rk10) ^ load128_raw(src + 112u)};
		__builtin_memcpy(dst, &c0, 16); __builtin_memcpy(dst + 16u, &c1, 16);
		__builtin_memcpy(dst + 32u, &c2, 16); __builtin_memcpy(dst + 48u, &c3, 16);
		__builtin_memcpy(dst + 64u, &c4, 16); __builtin_memcpy(dst + 80u, &c5, 16);
		__builtin_memcpy(dst + 96u, &c6, 16); __builtin_memcpy(dst + 112u, &c7, 16);
		src += 128u; dst += 128u; size -= 128u;

		while (size >= 128u)
		{
			s0 = make_ctr128(ctr + 0u); s1 = make_ctr128(ctr + 1u); s2 = make_ctr128(ctr + 2u); s3 = make_ctr128(ctr + 3u);
			s4 = make_ctr128(ctr + 4u); s5 = make_ctr128(ctr + 5u); s6 = make_ctr128(ctr + 6u); s7 = make_ctr128(ctr + 7u);
			ctr += 8u;

			auto step_round = [&](unsigned r) noexcept {
				auto const rkr{load128_raw(cipher.round_keys + 16u * r)};
				s0 = arm_aese_mc(s0, rkr); s1 = arm_aese_mc(s1, rkr);
				s2 = arm_aese_mc(s2, rkr); s3 = arm_aese_mc(s3, rkr);
				s4 = arm_aese_mc(s4, rkr); s5 = arm_aese_mc(s5, rkr);
				s6 = arm_aese_mc(s6, rkr); s7 = arm_aese_mc(s7, rkr);
			};

			product acc;
			step_round(0u); acc.add(reflect(c0) ^ state, powers[7]);
			step_round(1u); acc.add(reflect(c1), powers[6]);
			step_round(2u); acc.add(reflect(c2), powers[5]);
			step_round(3u); acc.add(reflect(c3), powers[4]);
			step_round(4u); acc.add(reflect(c4), powers[3]);
			step_round(5u); acc.add(reflect(c5), powers[2]);
			step_round(6u); acc.add(reflect(c6), powers[1]);
			step_round(7u); acc.add(reflect(c7), powers[0]);
			step_round(8u); state = acc.reduce();

			c0 = arm_aese_last(s0, rk9, rk10) ^ load128_raw(src);
			c1 = arm_aese_last(s1, rk9, rk10) ^ load128_raw(src + 16u);
			c2 = arm_aese_last(s2, rk9, rk10) ^ load128_raw(src + 32u);
			c3 = arm_aese_last(s3, rk9, rk10) ^ load128_raw(src + 48u);
			c4 = arm_aese_last(s4, rk9, rk10) ^ load128_raw(src + 64u);
			c5 = arm_aese_last(s5, rk9, rk10) ^ load128_raw(src + 80u);
			c6 = arm_aese_last(s6, rk9, rk10) ^ load128_raw(src + 96u);
			c7 = arm_aese_last(s7, rk9, rk10) ^ load128_raw(src + 112u);
			__builtin_memcpy(dst, &c0, 16); __builtin_memcpy(dst + 16u, &c1, 16);
			__builtin_memcpy(dst + 32u, &c2, 16); __builtin_memcpy(dst + 48u, &c3, 16);
			__builtin_memcpy(dst + 64u, &c4, 16); __builtin_memcpy(dst + 80u, &c5, 16);
			__builtin_memcpy(dst + 96u, &c6, 16); __builtin_memcpy(dst + 112u, &c7, 16);
			src += 128u; dst += 128u; size -= 128u;
		}

		product acc;
		acc.add(reflect(c0) ^ state, powers[7]);
		acc.add(reflect(c1), powers[6]);
		acc.add(reflect(c2), powers[5]);
		acc.add(reflect(c3), powers[4]);
		acc.add(reflect(c4), powers[3]);
		acc.add(reflect(c5), powers[2]);
		acc.add(reflect(c6), powers[1]);
		acc.add(reflect(c7), powers[0]);
		state = acc.reduce();

		encrypt_tail_and_finalize(state, nonce, ctr, src, size, dst, output_tag, aad.size(), total_size);
	}
#endif

public:
	FAST_IO_GNU_HOT void tag(unsigned char const (&nonce)[12], unsigned char const *p, ::std::size_t size, unsigned char *out,
		bytes_view aad = {}) const noexcept
	{
		auto state{hash_padded(field{},reinterpret_cast<unsigned char const *>(aad.data()),aad.size())};
		state = hash_padded(state,p,size);
		finalize_tag(state, nonce, aad.size(), size, out);
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE static bool equal_tag(unsigned char const (&expected)[16], unsigned char const *received) noexcept
	{
		return ct_bytes_equal(expected, received, 16u);
	}

	/** @brief Encrypts one bounded message and appends its detached 128-bit authentication tag. */
	FAST_IO_GNU_HOT void seal(unsigned char const (&nonce)[12], unsigned char const *input, ::std::size_t size,
	          unsigned char *output, unsigned char *output_tag, bytes_view aad = {}) const noexcept
	{
#ifdef FAST_IO_GCM_VAES512_STITCHED
		if (size >= 256u)
		{
			seal_stitched_vaes512(nonce, input, size, output, output_tag, aad);
			return;
		}
#elif defined(FAST_IO_GCM_VAES256_STITCHED)
		if (size >= 256u)
		{
			seal_stitched_vaes256(nonce, input, size, output, output_tag, aad);
			return;
		}
#elif defined(FAST_IO_GCM_AES128_STITCHED)
		if (size >= 128u)
		{
			seal_stitched_aes128(nonce, input, size, output, output_tag, aad);
			return;
		}
#elif defined(FAST_IO_GCM_ARM_STITCHED)
#if defined(FAST_IO_GHASH_ARM_SVE2) || defined(FAST_IO_CRYPTO_ARM_SME)
		if (size >= 128u && size < 256u)
#else
		if (size >= 128u)
#endif
		{
			seal_stitched_arm(nonce, input, size, output, output_tag, aad);
			return;
		}
#endif
		crypt(nonce, input, size, output);
		tag(nonce, output, size, output_tag, aad);
	}

	/** @brief Checks the full 128-bit tag before decrypting any byte into the destination. */
	[[nodiscard]] FAST_IO_GNU_HOT bool try_open(unsigned char const (&nonce)[12], unsigned char const *input, ::std::size_t size,
	                            unsigned char const *input_tag, unsigned char *output, bytes_view aad = {}) const noexcept
	{
		unsigned char expected[16];
		tag(nonce, input, size, expected, aad);
		bool const matches{equal_tag(expected, input_tag)};
		::fast_io::secure_clear_array(expected);
		if (matches)
		{
			crypt(nonce, input, size, output);
		}
		return matches;
	}
};
} // namespace fast_io::secure::details

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"

#undef FAST_IO_GCM_ARM_STITCHED
#undef FAST_IO_GHASH_ARM_SVE2
#undef FAST_IO_GCM_VAES512_STITCHED
#undef FAST_IO_GHASH_VPCLMUL512
#undef FAST_IO_GCM_VAES256_STITCHED
#undef FAST_IO_GHASH_VPCLMUL256
#undef FAST_IO_GCM_AES128_STITCHED
#undef FAST_IO_GHASH_CTMUL64
#undef FAST_IO_GHASH_RISCV_ZVKG
#undef FAST_IO_GHASH_RISCV_CLMUL
#undef FAST_IO_GHASH_CLMUL
#undef FAST_IO_GHASH_ARM_PMULL
#undef FAST_IO_GHASH_POWER
