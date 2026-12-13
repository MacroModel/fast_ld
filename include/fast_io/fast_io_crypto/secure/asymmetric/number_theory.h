#pragma once

#include "../../../fast_io_core.h"
#include "../../details/target.h"
#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure::details
{

#if defined(__SIZEOF_INT128__) && SIZE_MAX > UINT32_MAX
using crypto_limb = ::std::uint64_t;
using crypto_wide_limb = __uint128_t;
#else
using crypto_limb = ::std::uint32_t;
using crypto_wide_limb = ::std::uint64_t;
#endif

inline constexpr unsigned crypto_limb_bits{::std::numeric_limits<crypto_limb>::digits};
inline constexpr unsigned crypto_limb_bytes{crypto_limb_bits / 8u};

/** @brief Fixed-capacity unsigned integer in little-endian limb order. */
template <::std::size_t Limbs>
struct fixed_nat
{
	static inline constexpr ::std::size_t capacity{Limbs * crypto_limb_bits};
	crypto_limb limb[Limbs]{};
};

template <::std::size_t Bits>
using crypto_uint = fixed_nat<(Bits + crypto_limb_bits - 1u) / crypto_limb_bits>;

/**
 * @brief Hides a secret selection mask from compiler control-flow specialization.
 * @details The mask enters only bitwise selection. GNU front ends see an opaque
 * register value. Other front ends read it through volatile storage.
 */
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE_ARTIFICIAL inline constexpr crypto_limb opaque_crypto_mask(crypto_limb mask) noexcept
{
#if defined(__GNUC__) || defined(__clang__)
	if (!__builtin_is_constant_evaluated())
	{
		__asm__ __volatile__("" : "+r"(mask));
	}
#else
	if (!::std::is_constant_evaluated())
	{
		crypto_limb volatile stored{mask};
		return stored;
	}
#endif
	return mask;
}

/** @brief Returns an all-ones mask exactly when a word is zero. */
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE_ARTIFICIAL inline constexpr crypto_limb ct_zero_mask(crypto_limb value) noexcept
{
	value = opaque_crypto_mask(value);
	auto const bit{(value | (crypto_limb{} - value)) >> (crypto_limb_bits - 1u)};
	return opaque_crypto_mask(bit - 1u);
}

/** @brief Decodes at most the capacity in big-endian octets. */
template <::std::size_t N>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr fixed_nat<N> nat_from_be(::std::byte const *in, ::std::size_t bytes) noexcept
{
	fixed_nat<N> value;
	for (::std::size_t i{}; i != bytes; ++i)
	{
		value.limb[i / crypto_limb_bytes] |=
			::std::to_integer<crypto_limb>(in[bytes - 1u - i]) << (8u * (i % crypto_limb_bytes));
	}
	return value;
}

/** @brief Writes the requested low bytes in big-endian order. */
template <::std::size_t N>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void nat_to_be(fixed_nat<N> const &value, ::std::byte *out, ::std::size_t bytes) noexcept
{
	for (::std::size_t i{}; i != bytes; ++i)
	{
		out[bytes - 1u - i] = static_cast<::std::byte>(
			(value.limb[i / crypto_limb_bytes] >> (8u * (i % crypto_limb_bytes))) & 255u);
	}
}

/** @brief Parses a compile-time hexadecimal constant into fixed-capacity limbs. */
template <::std::size_t Bits, ::std::size_t N>
inline consteval crypto_uint<Bits> nat_hex(char8_t const (&hex)[N]) noexcept
{
	static_assert((N - 1u) * 4u <= crypto_uint<Bits>::capacity);
	crypto_uint<Bits> result;
	for (::std::size_t i{}; i != N - 1u; ++i)
	{
		auto const ch{hex[N - 2u - i]};
		auto const value{static_cast<crypto_limb>(ch <= u8'9' ? ch - u8'0' : ch - u8'a' + 10)};
		result.limb[(4u * i) / crypto_limb_bits] |= value << ((4u * i) % crypto_limb_bits);
	}
	return result;
}

/** @brief Returns one public-position bit from a fixed-size value. */
template <::std::size_t N>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE_ARTIFICIAL inline constexpr crypto_limb nat_bit(fixed_nat<N> const &v, ::std::size_t bit) noexcept
{
	return (v.limb[bit / crypto_limb_bits] >> (bit % crypto_limb_bits)) & 1u;
}

/** @brief Returns the mask for a zero integer without early exit. */
template <::std::size_t N>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr crypto_limb nat_zero(fixed_nat<N> const &a) noexcept
{
	crypto_limb bits{};
	for (auto word : a.limb) { bits |= word; }
	return ct_zero_mask(bits);
}

/** @brief Returns the mask for equality without exiting on a mismatching limb. */
template <::std::size_t N>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr crypto_limb nat_equal(fixed_nat<N> const &a, fixed_nat<N> const &b) noexcept
{
	crypto_limb bits{};
	for (::std::size_t i{}; i != N; ++i) { bits |= a.limb[i] ^ b.limb[i]; }
	return ct_zero_mask(bits);
}

/**
 * @brief Copies the source value only when the mask is all ones, using wide SIMD vectors when available.
 * @details The mask passes through an opaque register barrier first, preventing branch synthesis at -O0/-O1/-O3.
 */
template <::std::size_t N>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void nat_select(fixed_nat<N> &dst, fixed_nat<N> const &src, crypto_limb mask) noexcept
{
	mask = opaque_crypto_mask(mask);
	for (::std::size_t i{}; i != N; ++i)
	{
		dst.limb[i] ^= (dst.limb[i] ^ src.limb[i]) & mask;
	}
}

/** @brief Exchanges fixed-width values with XOR masking. */
template <::std::size_t N>
FAST_IO_GNU_ALWAYS_INLINE inline void nat_swap(fixed_nat<N> &a, fixed_nat<N> &b, crypto_limb mask) noexcept
{
	mask = opaque_crypto_mask(mask);
	for (::std::size_t i{}; i != N; ++i)
	{
		auto const difference{(a.limb[i] ^ b.limb[i]) & mask};
		a.limb[i] ^= difference;
		b.limb[i] ^= difference;
	}
}

/** @brief Adds two values and returns the carry beyond the fixed capacity. */
template <::std::size_t N>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr crypto_limb nat_add(fixed_nat<N> const &a, fixed_nat<N> const &b, fixed_nat<N> &out) noexcept
{
	crypto_wide_limb carry{};
	for (::std::size_t i{}; i != N; ++i)
	{
		carry += static_cast<crypto_wide_limb>(a.limb[i]) + b.limb[i];
		out.limb[i] = static_cast<crypto_limb>(carry);
		carry >>= crypto_limb_bits;
	}
	return static_cast<crypto_limb>(carry);
}

/** @brief Subtracts two values and returns the borrow beyond the fixed capacity. */
template <::std::size_t N>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr crypto_limb nat_sub(fixed_nat<N> const &a, fixed_nat<N> const &b, fixed_nat<N> &out) noexcept
{
	crypto_wide_limb carry{1};
	for (::std::size_t i{}; i != N; ++i)
	{
		carry += static_cast<crypto_wide_limb>(a.limb[i]) + static_cast<crypto_limb>(~b.limb[i]);
		out.limb[i] = static_cast<crypto_limb>(carry);
		carry >>= crypto_limb_bits;
	}
	return static_cast<crypto_limb>(1u - carry);
}

/** @brief Returns a mask for an unsigned less-than comparison over the whole value without stack residue or early exit. */
template <::std::size_t N>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr crypto_limb nat_less(fixed_nat<N> const &a, fixed_nat<N> const &b) noexcept
{
	crypto_wide_limb carry{1};
	for (::std::size_t i{}; i != N; ++i)
	{
		auto const ai{opaque_crypto_mask(a.limb[i])};
		carry += static_cast<crypto_wide_limb>(ai) + static_cast<crypto_limb>(~b.limb[i]);
		carry >>= crypto_limb_bits;
	}
	return opaque_crypto_mask(crypto_limb{} - static_cast<crypto_limb>(1u - static_cast<crypto_limb>(carry)));
}

/** @brief Multiplies fixed-capacity values without a variable-length carry propagation. */
template <::std::size_t A, ::std::size_t B>
FAST_IO_GNU_HOT inline constexpr fixed_nat<A + B> nat_product(fixed_nat<A> const &a, fixed_nat<B> const &b) noexcept
{
	fixed_nat<A + B> out;
	for (::std::size_t i{}; i != A; ++i)
	{
		crypto_wide_limb carry{};
		for (::std::size_t j{}; j != B; ++j)
		{
			carry += static_cast<crypto_wide_limb>(a.limb[i]) * b.limb[j] + out.limb[i + j];
			out.limb[i + j] = static_cast<crypto_limb>(carry);
			carry >>= crypto_limb_bits;
		}
		out.limb[i + B] = static_cast<crypto_limb>(carry);
	}
	return out;
}

#include "number_theory_x86.h"
#include "number_theory_arm.h"
#include "number_theory_riscv.h"

/**
 * @brief Fixed-limb modular arithmetic for an odd modulus of at least three.
 * @details Inputs to modular operations are reduced. The modulus and exponent
 * may be secret. Loop bounds and addresses depend on the fixed capacity and
 * public offsets.
 */
template <::std::size_t N>
class montgomery_modulus
{
	using value = fixed_nat<N>;
	using wide_scratch = fixed_nat<2u * N>;
	using signed_limb = ::std::make_signed_t<crypto_limb>;
#if defined(__SIZEOF_INT128__) && SIZE_MAX > UINT32_MAX
	using signed_wide = __int128_t;
#else
	using signed_wide = ::std::int64_t;
#endif
	static inline constexpr unsigned divstep_batch{crypto_limb_bits == 64u ? 60u : 28u};

	crypto_limb negative_inverse{};
	value rr{};

	/** @brief Subtracts the modulus when the (optionally extended) candidate is at least the modulus. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value reduce_candidate(value a, crypto_limb high) const noexcept
	{
		value reduced;
		auto const borrow{nat_sub(a, modulus, reduced)};
		nat_select(a, reduced, crypto_limb{} - (high | (borrow ^ 1u)));
		return a;
	}

	/** @brief Computes `(c_f * f + c_g * g) >> divstep_batch` for signed `(N+1)`-limb values. */
	FAST_IO_GNU_ALWAYS_INLINE static inline constexpr void lincomb_shift(
		value const &f, signed_limb f_sign, value const &g, signed_limb g_sign,
		signed_limb c_f, signed_limb c_g, value &out, signed_limb &out_sign) noexcept
	{
		constexpr unsigned rem_shift{crypto_limb_bits - divstep_batch};
		signed_wide acc{static_cast<signed_wide>(c_f) * f.limb[0] + static_cast<signed_wide>(c_g) * g.limb[0]};
		crypto_limb prev{static_cast<crypto_limb>(acc) >> divstep_batch};
		signed_wide carry{acc >> crypto_limb_bits};
		for (::std::size_t i{1}; i != N; ++i)
		{
			acc = carry + static_cast<signed_wide>(c_f) * f.limb[i] + static_cast<signed_wide>(c_g) * g.limb[i];
			auto const lo{static_cast<crypto_limb>(acc)};
			out.limb[i - 1u] = prev | (lo << rem_shift);
			prev = lo >> divstep_batch;
			carry = acc >> crypto_limb_bits;
		}
		signed_wide const top{carry + static_cast<signed_wide>(c_f) * f_sign + static_cast<signed_wide>(c_g) * g_sign};
		out.limb[N - 1u] = prev | (static_cast<crypto_limb>(top) << rem_shift);
		out_sign = static_cast<signed_limb>(top >> divstep_batch);
	}

	/** @brief Computes `(c_d * d + c_e * e) * 2^{-divstep_batch} mod modulus` in `[0, modulus)`. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value lincomb_mod(
		value const &d, value const &e, signed_limb c_d, signed_limb c_e) const noexcept
	{
		constexpr unsigned rem_shift{crypto_limb_bits - divstep_batch};
		constexpr crypto_limb step_mask{(crypto_limb{1} << divstep_batch) - 1u};
		signed_wide acc{static_cast<signed_wide>(c_d) * d.limb[0] + static_cast<signed_wide>(c_e) * e.limb[0]};
		crypto_limb const w{(static_cast<crypto_limb>(acc) * negative_inverse) & step_mask};
		acc += static_cast<signed_wide>(w) * modulus.limb[0];
		crypto_limb prev{static_cast<crypto_limb>(acc) >> divstep_batch};
		signed_wide carry{acc >> crypto_limb_bits};
		value out;
		for (::std::size_t i{1}; i != N; ++i)
		{
			acc = carry + static_cast<signed_wide>(c_d) * d.limb[i] + static_cast<signed_wide>(c_e) * e.limb[i] +
				static_cast<signed_wide>(w) * modulus.limb[i];
			auto const lo{static_cast<crypto_limb>(acc)};
			out.limb[i - 1u] = prev | (lo << rem_shift);
			prev = lo >> divstep_batch;
			carry = acc >> crypto_limb_bits;
		}
		out.limb[N - 1u] = prev | (static_cast<crypto_limb>(carry) << rem_shift);
		signed_limb const q_top{static_cast<signed_limb>(carry >> divstep_batch)};
		auto const neg_mask{opaque_crypto_mask(crypto_limb{} - (static_cast<crypto_limb>(q_top) >> (crypto_limb_bits - 1u)))};
		crypto_wide_limb fix_carry{};
		for (::std::size_t i{}; i != N; ++i)
		{
			fix_carry += static_cast<crypto_wide_limb>(out.limb[i]) + (modulus.limb[i] & neg_mask);
			out.limb[i] = static_cast<crypto_limb>(fix_carry);
			fix_carry >>= crypto_limb_bits;
		}
		auto const high{static_cast<crypto_limb>(static_cast<crypto_limb>(q_top) + static_cast<crypto_limb>(fix_carry))};
		return reduce_candidate(out, high);
	}

	/** @brief Multiplies using caller-owned scratch storage so wide loops wipe scratch once at exit. */
	FAST_IO_GNU_HOT inline constexpr value mul_with_scratch(value const &a, value const &b, wide_scratch &scratch) const noexcept
	{
		if (!::std::is_constant_evaluated())
		{
#ifdef FAST_IO_MONTGOMERY_X86_ADX
			if constexpr (N == 4u)
			{
				(void)scratch;
				return montgomery_mul_x86_4(a, b, modulus, negative_inverse);
			}
			else if constexpr (N == 6u)
			{
				(void)scratch;
				return montgomery_mul_x86_6(a, b, modulus, negative_inverse);
			}
#endif
#if defined(FAST_IO_MONTGOMERY_X86_ADX) || defined(FAST_IO_MONTGOMERY_X86_BASE)
			if constexpr (N >= 4u)
			{
				for (::std::size_t i{}; i != N; ++i) { scratch.limb[i] = 0; }
				crypto_limb high{};
				for (auto word : b.limb)
				{
					auto const top{static_cast<crypto_wide_limb>(montgomery_addmul_x86<N>(scratch.limb, a.limb, word)) + high};
					auto const cancel{scratch.limb[0] * negative_inverse};
					auto const upper{top + montgomery_addmul_x86<N, true>(scratch.limb, modulus.limb, cancel)};
					scratch.limb[N - 1u] = static_cast<crypto_limb>(upper);
					high = static_cast<crypto_limb>(upper >> crypto_limb_bits);
				}
				value out;
				for (::std::size_t i{}; i != N; ++i) { out.limb[i] = scratch.limb[i]; }
				return reduce_candidate(out, high);
			}
#elif defined(FAST_IO_MONTGOMERY_ARM64)
			if constexpr (N == 4u)
			{
				(void)scratch;
				return montgomery_mul_arm64_4(a, b, modulus, negative_inverse);
			}
			else if constexpr (N == 6u)
			{
				(void)scratch;
				return montgomery_mul_arm64_6(a, b, modulus, negative_inverse);
			}
			else if constexpr (N >= 4u)
			{
				for (::std::size_t i{}; i != N; ++i) { scratch.limb[i] = 0; }
				crypto_limb high{};
				for (auto word : b.limb)
				{
					auto const top{static_cast<crypto_wide_limb>(montgomery_addmul_arm64<N>(scratch.limb, a.limb, word)) + high};
					auto const cancel{scratch.limb[0] * negative_inverse};
					auto const upper{top + montgomery_addmul_arm64<N, true>(scratch.limb, modulus.limb, cancel)};
					scratch.limb[N - 1u] = static_cast<crypto_limb>(upper);
					high = static_cast<crypto_limb>(upper >> crypto_limb_bits);
				}
				value out;
				for (::std::size_t i{}; i != N; ++i) { out.limb[i] = scratch.limb[i]; }
				return reduce_candidate(out, high);
			}
#elif defined(FAST_IO_MONTGOMERY_RISCV64)
			if constexpr (N == 4u)
			{
				(void)scratch;
				return montgomery_mul_rv64_4(a, b, modulus, negative_inverse);
			}
			else if constexpr (N == 6u)
			{
				(void)scratch;
				return montgomery_mul_rv64_6(a, b, modulus, negative_inverse);
			}
			else if constexpr (N >= 4u)
			{
				for (::std::size_t i{}; i != N; ++i) { scratch.limb[i] = 0; }
				crypto_limb high{};
				for (auto word : b.limb)
				{
					auto const top{static_cast<crypto_wide_limb>(montgomery_addmul_rv64<N>(scratch.limb, a.limb, word)) + high};
					auto const cancel{scratch.limb[0] * negative_inverse};
					auto const upper{top + montgomery_addmul_rv64<N, true>(scratch.limb, modulus.limb, cancel)};
					scratch.limb[N - 1u] = static_cast<crypto_limb>(upper);
					high = static_cast<crypto_limb>(upper >> crypto_limb_bits);
				}
				value out;
				for (::std::size_t i{}; i != N; ++i) { out.limb[i] = scratch.limb[i]; }
				return reduce_candidate(out, high);
			}
#endif
		}
		for (::std::size_t i{}; i != N; ++i) { scratch.limb[i] = 0; }
		crypto_limb high{};
		for (::std::size_t i{}; i != N; ++i)
		{
			crypto_wide_limb carry{};
			for (::std::size_t j{}; j != N; ++j)
			{
				carry += static_cast<crypto_wide_limb>(a.limb[j]) * b.limb[i] + scratch.limb[j];
				scratch.limb[j] = static_cast<crypto_limb>(carry);
				carry >>= crypto_limb_bits;
			}
			auto const top{carry + high};
			auto const cancel{scratch.limb[0] * negative_inverse};
			carry = (static_cast<crypto_wide_limb>(cancel) * modulus.limb[0] + scratch.limb[0]) >> crypto_limb_bits;
			for (::std::size_t j{1}; j != N; ++j)
			{
				carry += static_cast<crypto_wide_limb>(cancel) * modulus.limb[j] + scratch.limb[j];
				scratch.limb[j - 1u] = static_cast<crypto_limb>(carry);
				carry >>= crypto_limb_bits;
			}
			carry += static_cast<crypto_limb>(top);
			scratch.limb[N - 1u] = static_cast<crypto_limb>(carry);
			high = static_cast<crypto_limb>((top >> crypto_limb_bits) + (carry >> crypto_limb_bits));
		}
		value out;
		for (::std::size_t i{}; i != N; ++i) { out.limb[i] = scratch.limb[i]; }
		return reduce_candidate(out, high);
	}

	/** @brief Squares using caller-owned scratch storage so wide loops wipe scratch once at exit. */
	FAST_IO_GNU_HOT inline constexpr value sqr_with_scratch(value const &a, wide_scratch &prod) const noexcept
	{
		if (!::std::is_constant_evaluated())
		{
#ifdef FAST_IO_MONTGOMERY_X86_ADX
			if constexpr (N == 4u)
			{
				(void)prod;
				return montgomery_sqr_x86_4(a, modulus, negative_inverse);
			}
			else if constexpr (N == 6u)
			{
				(void)prod;
				return montgomery_mul_x86_6(a, a, modulus, negative_inverse);
			}
#endif
#if defined(FAST_IO_MONTGOMERY_X86_ADX) || defined(FAST_IO_MONTGOMERY_X86_BASE)
			if constexpr (N >= 8u)
			{
				for (auto &w : prod.limb) { w = 0; }
				[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept {
					((prod.limb[I + N] = montgomery_addmul_count_x86<N - 1u - I>(
						prod.limb + 2u * I + 1u, a.limb + I + 1u, a.limb[I])), ...);
				}(::std::make_index_sequence<N - 1u>{});

				montgomery_sqr_diag_x86<N>(prod.limb, a.limb);

				crypto_limb high{};
				for (::std::size_t i{}; i != N; ++i)
				{
					auto const cancel{prod.limb[i] * negative_inverse};
					auto const carry_out{montgomery_addmul_count_x86<N, 0u>(prod.limb + i, modulus.limb, cancel)};
					auto const sum{static_cast<crypto_wide_limb>(prod.limb[i + N]) + carry_out + high};
					prod.limb[i + N] = static_cast<crypto_limb>(sum);
					high = static_cast<crypto_limb>(sum >> crypto_limb_bits);
				}
				value out;
				for (::std::size_t i{}; i != N; ++i) { out.limb[i] = prod.limb[i + N]; }
				return reduce_candidate(out, high);
			}
#elif defined(FAST_IO_MONTGOMERY_ARM64)
			if constexpr (N == 4u)
			{
				(void)prod;
				return montgomery_mul_arm64_4(a, a, modulus, negative_inverse);
			}
			else if constexpr (N == 6u)
			{
				(void)prod;
				return montgomery_mul_arm64_6(a, a, modulus, negative_inverse);
			}
			else if constexpr (N >= 8u)
			{
				for (auto &w : prod.limb) { w = 0; }
				[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept {
					((prod.limb[I + N] = montgomery_addmul_count_arm64<N - 1u - I>(
						prod.limb + 2u * I + 1u, a.limb + I + 1u, a.limb[I])), ...);
				}(::std::make_index_sequence<N - 1u>{});

				crypto_limb top_bit{};
				for (::std::size_t i{1}; i != 2u * N - 1u; ++i)
				{
					auto const cur{prod.limb[i]};
					prod.limb[i] = (cur << 1u) | top_bit;
					top_bit = cur >> (crypto_limb_bits - 1u);
				}
				prod.limb[2u * N - 1u] = top_bit;

				crypto_wide_limb diag_carry{};
				for (::std::size_t i{}; i != N; ++i)
				{
					auto const sq{static_cast<crypto_wide_limb>(a.limb[i]) * a.limb[i]};
					diag_carry += static_cast<crypto_limb>(sq) + static_cast<crypto_wide_limb>(prod.limb[2u * i]);
					prod.limb[2u * i] = static_cast<crypto_limb>(diag_carry);
					diag_carry = (diag_carry >> crypto_limb_bits) + (sq >> crypto_limb_bits) + prod.limb[2u * i + 1u];
					prod.limb[2u * i + 1u] = static_cast<crypto_limb>(diag_carry);
					diag_carry >>= crypto_limb_bits;
				}

				crypto_limb high{};
				for (::std::size_t i{}; i != N; ++i)
				{
					auto const cancel{prod.limb[i] * negative_inverse};
					auto const carry_out{montgomery_addmul_count_arm64<N, 0u>(prod.limb + i, modulus.limb, cancel)};
					auto const sum{static_cast<crypto_wide_limb>(prod.limb[i + N]) + carry_out + high};
					prod.limb[i + N] = static_cast<crypto_limb>(sum);
					high = static_cast<crypto_limb>(sum >> crypto_limb_bits);
				}
				value out;
				for (::std::size_t i{}; i != N; ++i) { out.limb[i] = prod.limb[i + N]; }
				return reduce_candidate(out, high);
			}
#elif defined(FAST_IO_MONTGOMERY_RISCV64)
			if constexpr (N == 4u)
			{
				(void)prod;
				return montgomery_mul_rv64_4(a, a, modulus, negative_inverse);
			}
			else if constexpr (N == 6u)
			{
				(void)prod;
				return montgomery_mul_rv64_6(a, a, modulus, negative_inverse);
			}
			else if constexpr (N >= 8u)
			{
				for (auto &w : prod.limb) { w = 0; }
				[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept {
					((prod.limb[I + N] = montgomery_addmul_count_rv64<N - 1u - I>(
						prod.limb + 2u * I + 1u, a.limb + I + 1u, a.limb[I])), ...);
				}(::std::make_index_sequence<N - 1u>{});

				crypto_limb top_bit{};
				for (::std::size_t i{1}; i != 2u * N - 1u; ++i)
				{
					auto const cur{prod.limb[i]};
					prod.limb[i] = (cur << 1u) | top_bit;
					top_bit = cur >> (crypto_limb_bits - 1u);
				}
				prod.limb[2u * N - 1u] = top_bit;

				crypto_wide_limb diag_carry{};
				for (::std::size_t i{}; i != N; ++i)
				{
					auto const sq{static_cast<crypto_wide_limb>(a.limb[i]) * a.limb[i]};
					diag_carry += static_cast<crypto_limb>(sq) + static_cast<crypto_wide_limb>(prod.limb[2u * i]);
					prod.limb[2u * i] = static_cast<crypto_limb>(diag_carry);
					diag_carry = (diag_carry >> crypto_limb_bits) + (sq >> crypto_limb_bits) + prod.limb[2u * i + 1u];
					prod.limb[2u * i + 1u] = static_cast<crypto_limb>(diag_carry);
					diag_carry >>= crypto_limb_bits;
				}

				crypto_limb high{};
				for (::std::size_t i{}; i != N; ++i)
				{
					auto const cancel{prod.limb[i] * negative_inverse};
					auto const carry_out{montgomery_addmul_count_rv64<N, 0u>(prod.limb + i, modulus.limb, cancel)};
					auto const sum{static_cast<crypto_wide_limb>(prod.limb[i + N]) + carry_out + high};
					prod.limb[i + N] = static_cast<crypto_limb>(sum);
					high = static_cast<crypto_limb>(sum >> crypto_limb_bits);
				}
				value out;
				for (::std::size_t i{}; i != N; ++i) { out.limb[i] = prod.limb[i + N]; }
				return reduce_candidate(out, high);
			}
#endif
		}
		for (auto &w : prod.limb) { w = 0; }
		for (::std::size_t i{}; i + 1u < N; ++i)
		{
			crypto_wide_limb carry{};
			for (::std::size_t j{i + 1u}; j != N; ++j)
			{
				carry += static_cast<crypto_wide_limb>(a.limb[i]) * a.limb[j] + prod.limb[i + j];
				prod.limb[i + j] = static_cast<crypto_limb>(carry);
				carry >>= crypto_limb_bits;
			}
			prod.limb[i + N] = static_cast<crypto_limb>(carry);
		}
		crypto_limb top_bit{};
		for (::std::size_t i{1}; i != 2u * N - 1u; ++i)
		{
			auto const cur{prod.limb[i]};
			prod.limb[i] = (cur << 1u) | top_bit;
			top_bit = cur >> (crypto_limb_bits - 1u);
		}
		prod.limb[2u * N - 1u] = top_bit;

		crypto_wide_limb diag_carry{};
		for (::std::size_t i{}; i != N; ++i)
		{
			auto const sq{static_cast<crypto_wide_limb>(a.limb[i]) * a.limb[i]};
			diag_carry += static_cast<crypto_limb>(sq) + static_cast<crypto_wide_limb>(prod.limb[2u * i]);
			prod.limb[2u * i] = static_cast<crypto_limb>(diag_carry);
			diag_carry = (diag_carry >> crypto_limb_bits) + (sq >> crypto_limb_bits) + prod.limb[2u * i + 1u];
			prod.limb[2u * i + 1u] = static_cast<crypto_limb>(diag_carry);
			diag_carry >>= crypto_limb_bits;
		}

		crypto_limb high{};
		for (::std::size_t i{}; i != N; ++i)
		{
			auto const cancel{prod.limb[i] * negative_inverse};
			crypto_wide_limb carry{(static_cast<crypto_wide_limb>(cancel) * modulus.limb[0] + prod.limb[i]) >> crypto_limb_bits};
			for (::std::size_t j{1}; j != N; ++j)
			{
				carry += static_cast<crypto_wide_limb>(cancel) * modulus.limb[j] + prod.limb[i + j];
				prod.limb[i + j] = static_cast<crypto_limb>(carry);
				carry >>= crypto_limb_bits;
			}
			auto const sum{static_cast<crypto_wide_limb>(prod.limb[i + N]) + static_cast<crypto_limb>(carry) + high};
			prod.limb[i + N] = static_cast<crypto_limb>(sum);
			high = static_cast<crypto_limb>(sum >> crypto_limb_bits);
		}
		value out;
		for (::std::size_t i{}; i != N; ++i) { out.limb[i] = prod.limb[i + N]; }
		return reduce_candidate(out, high);
	}

public:
	value modulus;
	value one;

	/** @brief Constructs the Montgomery constants with a fixed number of modular doublings. */
	explicit constexpr montgomery_modulus(value const &n) noexcept : modulus(n)
	{
		crypto_limb inverse{1};
		for (unsigned bits{1}; bits < crypto_limb_bits; bits *= 2u)
		{
			inverse *= 2u - modulus.limb[0] * inverse;
		}
		negative_inverse = crypto_limb{} - inverse;
		one.limb[0] = 1;
		for (::std::size_t i{}; i != value::capacity; ++i) { one = add(one, one); }
		rr = one;
		for (::std::size_t i{}; i != value::capacity; ++i) { rr = add(rr, rr); }
	}

	/** @brief Adds two reduced residues in either their normal or Montgomery representation. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value add(value const &a, value const &b) const noexcept
	{
		value sum;
		auto const carry{nat_add(a, b, sum)};
		return reduce_candidate(sum, carry);
	}

	/** @brief Subtracts two reduced residues and masks in the modulus on borrow. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value sub(value const &a, value const &b) const noexcept
	{
		value diff;
		auto const borrow{nat_sub(a, b, diff)};
		auto const mask{opaque_crypto_mask(crypto_limb{} - borrow)};
		crypto_wide_limb carry{};
		for (::std::size_t i{}; i != N; ++i)
		{
			carry += static_cast<crypto_wide_limb>(diff.limb[i]) + (modulus.limb[i] & mask);
			diff.limb[i] = static_cast<crypto_limb>(carry);
			carry >>= crypto_limb_bits;
		}
		return diff;
	}

	/** @brief Subtracts an odd full-width modulus from a candidate already known to be below 2n. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value reduce_once(value const &a) const noexcept { return reduce_candidate(a, 0); }

	/** @brief Multiplies reduced residues by coarsely integrated operand scanning. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value mul(value const &a, value const &b) const noexcept
	{
		if (!::std::is_constant_evaluated())
		{
#ifdef FAST_IO_MONTGOMERY_X86_ADX
			if constexpr (N == 4u) { return montgomery_mul_x86_4(a, b, modulus, negative_inverse); }
			if constexpr (N == 6u) { return montgomery_mul_x86_6(a, b, modulus, negative_inverse); }
#elif defined(FAST_IO_MONTGOMERY_ARM64)
			if constexpr (N == 4u) { return montgomery_mul_arm64_4(a, b, modulus, negative_inverse); }
			if constexpr (N == 6u) { return montgomery_mul_arm64_6(a, b, modulus, negative_inverse); }
#elif defined(FAST_IO_MONTGOMERY_RISCV64)
			if constexpr (N == 4u) { return montgomery_mul_rv64_4(a, b, modulus, negative_inverse); }
			if constexpr (N == 6u) { return montgomery_mul_rv64_6(a, b, modulus, negative_inverse); }
#endif
		}
		wide_scratch scratch;
		auto const out{mul_with_scratch(a, b, scratch)};
		if constexpr (N >= 8u)
		{
			if (!::std::is_constant_evaluated()) { ::fast_io::secure_clear(&scratch, sizeof(scratch)); }
		}
		return out;
	}

	/** @brief Squares a reduced Montgomery residue exploiting off-diagonal symmetry. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value sqr(value const &a) const noexcept
	{
		if (!::std::is_constant_evaluated())
		{
#ifdef FAST_IO_MONTGOMERY_X86_ADX
			if constexpr (N == 4u) { return montgomery_sqr_x86_4(a, modulus, negative_inverse); }
			if constexpr (N == 6u) { return montgomery_mul_x86_6(a, a, modulus, negative_inverse); }
#elif defined(FAST_IO_MONTGOMERY_ARM64)
			if constexpr (N == 4u) { return montgomery_mul_arm64_4(a, a, modulus, negative_inverse); }
			if constexpr (N == 6u) { return montgomery_mul_arm64_6(a, a, modulus, negative_inverse); }
#elif defined(FAST_IO_MONTGOMERY_RISCV64)
			if constexpr (N == 4u) { return montgomery_mul_rv64_4(a, a, modulus, negative_inverse); }
			if constexpr (N == 6u) { return montgomery_mul_rv64_6(a, a, modulus, negative_inverse); }
#endif
		}
		wide_scratch scratch;
		auto const out{sqr_with_scratch(a, scratch)};
		if constexpr (N >= 8u)
		{
			if (!::std::is_constant_evaluated()) { ::fast_io::secure_clear(&scratch, sizeof(scratch)); }
		}
		return out;
	}

	/** @brief Converts a reduced normal residue into Montgomery representation. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value encode(value const &normal) const noexcept { return mul(normal, rr); }

	/** @brief Decodes a Montgomery residue into its canonical normal representation. */
	FAST_IO_GNU_ALWAYS_INLINE inline constexpr value decode(value const &encoded) const noexcept
	{
		value raw_one;
		raw_one.limb[0] = 1;
		return mul(encoded, raw_one);
	}

	/** @brief Reduces a wider public or secret source with a fixed number of masked doublings. */
	template <::std::size_t M>
	inline constexpr value reduce(fixed_nat<M> const &input) const noexcept
	{
		value out;
		for (::std::size_t j{fixed_nat<M>::capacity}; j-- != 0;)
		{
			out = add(out, out);
			value bit;
			bit.limb[0] = nat_bit(input, j);
			out = add(out, bit);
		}
		return out;
	}

	/** @brief Raises a Montgomery residue to the public exponent 65,537. */
	FAST_IO_GNU_HOT inline constexpr value exponent65537(value const &base) const noexcept
	{
		wide_scratch scratch;
		auto out{base};
		for (unsigned i{}; i != 16; ++i) { out = sqr_with_scratch(out, scratch); }
		out = mul_with_scratch(out, base, scratch);
		if (!::std::is_constant_evaluated()) { ::fast_io::secure_clear(&scratch, sizeof(scratch)); }
		return out;
	}

	/**
	 * @brief Raises a Montgomery residue to a fixed-capacity exponent.
	 * @details Secret exponents use a fixed 5-bit (for wide exponents) or 4-bit window,
	 * fixed squarings, and full constant-time SIMD table scans via masked selection.
	 * On AVX-512 IFMA / AVX10 / AVX-IFMA targets, RSA-sized secret exponentiations run
	 * in radix-2^52 using `vpmadd52luq` / `vpmadd52huq`.
	 */
	template <bool PublicExponent, ::std::size_t M>
	FAST_IO_GNU_HOT inline constexpr value exponent(value const &base, fixed_nat<M> const &exponent_value) const noexcept
	{
		constexpr unsigned window_bits{(!PublicExponent && M >= 8u) ? 5u : 4u};
		constexpr unsigned table_size{1u << window_bits};
		constexpr ::std::size_t total_bits{fixed_nat<M>::capacity};
		constexpr ::std::size_t full_windows{total_bits / window_bits};
		constexpr unsigned top_rem{static_cast<unsigned>(total_bits % window_bits)};

		auto extract_window = [&](::std::size_t low_bit, unsigned width) constexpr noexcept -> crypto_limb {
			auto const word_idx{low_bit / crypto_limb_bits};
			auto const bit_off{static_cast<unsigned>(low_bit % crypto_limb_bits)};
			crypto_limb bits{exponent_value.limb[word_idx] >> bit_off};
			if (bit_off + width > crypto_limb_bits && word_idx + 1u < M)
			{
				bits |= exponent_value.limb[word_idx + 1u] << (crypto_limb_bits - bit_off);
			}
			return bits & ((crypto_limb{1} << width) - 1u);
		};

#ifdef FAST_IO_MONTGOMERY_X86_IFMA
		if constexpr (!PublicExponent && (N == 16u || N == 24u || N == 32u))
		{
			if (!::std::is_constant_evaluated())
			{
				using ifma_ctx = ifma_montgomery_context<N>;
				using elem52 = typename ifma_ctx::elem52;
				ifma_ctx ctx{modulus, negative_inverse};
				::fast_io::secure_clear_guard erase_ctx{&ctx, 1u};

				value base_shifted{base}, one_shifted{one};
				for (unsigned b{}; b != ifma_ctx::extra_bits; ++b)
				{
					base_shifted = add(base_shifted, base_shifted);
					one_shifted = add(one_shifted, one_shifted);
				}

				struct ifma_work
				{
					elem52 table[table_size];
					elem52 chosen;
					elem52 out;
					elem52 back;
				} work;
				::fast_io::secure_clear_guard erase_work{&work, 1u};

				work.table[0] = ifma_ctx::unpack_to_52(one_shifted);
				work.table[1] = ifma_ctx::unpack_to_52(base_shifted);
				::fast_io::secure_clear(&base_shifted, sizeof(base_shifted));
				::fast_io::secure_clear(&one_shifted, sizeof(one_shifted));

				for (unsigned i{2}; i != table_size; ++i)
				{
					if ((i & 1u) == 0u) { work.table[i] = ctx.mul(work.table[i / 2u], work.table[i / 2u]); }
					else { work.table[i] = ctx.mul(work.table[i - 1u], work.table[1]); }
				}

				work.out = work.table[0];
				if constexpr (top_rem != 0u)
				{
					auto const top_idx{extract_window(full_windows * window_bits, top_rem)};
					work.chosen = {};
					for (unsigned t{}; t != (1u << top_rem); ++t)
					{
						ifma_ctx::select(work.chosen, work.table[t], ct_zero_mask(top_idx ^ t));
					}
					work.out = work.chosen;
				}

				for (::std::size_t w{full_windows}; w-- != 0;)
				{
					auto const index{extract_window(w * window_bits, window_bits)};
					if (w + 1u != full_windows || top_rem != 0u)
					{
						for (unsigned i{}; i != window_bits; ++i) { work.out = ctx.mul(work.out, work.out); }
					}
					work.chosen = {};
					for (unsigned t{}; t != table_size; ++t)
					{
						ifma_ctx::select(work.chosen, work.table[t], ct_zero_mask(index ^ t));
					}
					if (w + 1u == full_windows && top_rem == 0u)
					{
						work.out = work.chosen;
					}
					else
					{
						work.out = ctx.mul(work.out, work.chosen);
					}
				}
				work.back = ifma_ctx::unpack_to_52(one);
				work.out = ctx.mul(work.out, work.back);
				return ifma_ctx::pack_to_64(work.out);
			}
		}
#endif

		value table[table_size];
		wide_scratch scratch;
		[[maybe_unused]] value chosen;
		table[0] = one;
		table[1] = base;
		for (unsigned i{2}; i != table_size; ++i)
		{
			if ((i & 1u) == 0u) { table[i] = sqr_with_scratch(table[i / 2u], scratch); }
			else { table[i] = mul_with_scratch(table[i - 1u], base, scratch); }
		}

		auto out{one};
		bool started{!PublicExponent};
		if constexpr (top_rem != 0u)
		{
			auto const top_idx{extract_window(full_windows * window_bits, top_rem)};
			if constexpr (PublicExponent)
			{
				if (top_idx != 0u)
				{
					out = table[top_idx];
					started = true;
				}
			}
			else
			{
				chosen = {};
				for (unsigned t{}; t != (1u << top_rem); ++t)
				{
					nat_select(chosen, table[t], ct_zero_mask(top_idx ^ t));
				}
				out = chosen;
			}
		}

		for (::std::size_t w{full_windows}; w-- != 0;)
		{
			auto const index{extract_window(w * window_bits, window_bits)};
			if constexpr (PublicExponent)
			{
				if (!started)
				{
					if (index != 0u)
					{
						out = table[index];
						started = true;
					}
					continue;
				}
				for (unsigned i{}; i != window_bits; ++i) { out = sqr_with_scratch(out, scratch); }
				if (index != 0u) { out = mul_with_scratch(out, table[index], scratch); }
			}
			else
			{
				if (w + 1u != full_windows || top_rem != 0u)
				{
					for (unsigned i{}; i != window_bits; ++i) { out = sqr_with_scratch(out, scratch); }
				}
				chosen = {};
				for (unsigned t{}; t != table_size; ++t) { nat_select(chosen, table[t], ct_zero_mask(index ^ t)); }
				if (w + 1u == full_windows && top_rem == 0u)
				{
					out = chosen;
				}
				else
				{
					out = mul_with_scratch(out, chosen, scratch);
				}
			}
		}
		if (!::std::is_constant_evaluated())
		{
			::fast_io::secure_clear(table, sizeof(table));
			::fast_io::secure_clear(&scratch, sizeof(scratch));
			if constexpr (!PublicExponent) { ::fast_io::secure_clear(&chosen, sizeof(chosen)); }
		}
		return out;
	}

	/**
	 * @brief Inverts an invertible normal residue in constant time using batched Bernstein-Yang divsteps,
	 * returning a Montgomery residue (`normal^-1 * R mod modulus`).
	 */
	FAST_IO_GNU_HOT inline constexpr value invert_odd(value const &normal) const noexcept
	{
		constexpr ::std::size_t total_steps{(49u * value::capacity + 80u) / 17u};
		constexpr ::std::size_t batches{(total_steps + divstep_batch - 1u) / divstep_batch};

		struct workspace
		{
			value f, g, d, e, next_f, next_g;
			signed_limb f_sign{}, g_sign{}, delta{1};
		} state{modulus, normal, {}, one, {}, {}, 0, 0, 1};

		for (::std::size_t batch{}; batch != batches; ++batch)
		{
			crypto_limb f0{state.f.limb[0]}, g0{state.g.limb[0]};
			signed_limb u{1}, v{}, q{}, r{1};
			signed_limb delta{state.delta};
#if defined(FAST_IO_MONTGOMERY_X86_ADX) || defined(FAST_IO_MONTGOMERY_X86_BASE)
			if (!::std::is_constant_evaluated())
			{
				divsteps_60_x86(f0, g0, delta, u, v, q, r);
			}
			else
#elif defined(FAST_IO_MONTGOMERY_ARM64)
			if (!::std::is_constant_evaluated())
			{
				divsteps_60_arm64(f0, g0, delta, u, v, q, r);
			}
			else
#elif defined(FAST_IO_MONTGOMERY_RISCV64)
			if (!::std::is_constant_evaluated())
			{
				divsteps_60_rv64(f0, g0, delta, u, v, q, r);
			}
			else
#endif
			{
				for (unsigned step{}; step != divstep_batch; ++step)
				{
					auto const g_odd{g0 & 1u};
					auto const d_pos{(crypto_limb{} - static_cast<crypto_limb>(delta)) >> (crypto_limb_bits - 1u)};
					auto swap_mask{crypto_limb{} - (d_pos & g_odd)};
					auto odd_mask{crypto_limb{} - g_odd};
					if (!::std::is_constant_evaluated())
					{
#if defined(__GNUC__) || defined(__clang__)
						__asm__ __volatile__("" : "+r"(swap_mask), "+r"(odd_mask));
#else
						swap_mask = opaque_crypto_mask(swap_mask);
						odd_mask = opaque_crypto_mask(odd_mask);
#endif
					}
					auto const s_swap{static_cast<signed_limb>(swap_mask)};
					auto const s_odd{static_cast<signed_limb>(odd_mask)};

					delta = static_cast<signed_limb>((delta ^ s_swap) - s_swap);
					auto const f0_neg{crypto_limb{} - f0};
					auto const next_f0{f0 ^ ((f0 ^ g0) & swap_mask)};
					auto const pre_g0{g0 ^ ((g0 ^ f0_neg) & swap_mask)};

					auto const neg_u{static_cast<signed_limb>(crypto_limb{} - static_cast<crypto_limb>(u))};
					auto const neg_v{static_cast<signed_limb>(crypto_limb{} - static_cast<crypto_limb>(v))};
					auto const next_u{static_cast<signed_limb>(u ^ ((u ^ q) & s_swap))};
					auto const next_v{static_cast<signed_limb>(v ^ ((v ^ r) & s_swap))};
					auto const pre_q{static_cast<signed_limb>(q ^ ((q ^ neg_u) & s_swap))};
					auto const pre_r{static_cast<signed_limb>(r ^ ((r ^ neg_v) & s_swap))};

					delta = static_cast<signed_limb>(delta + 1);
					f0 = next_f0;
					g0 = (pre_g0 + (next_f0 & odd_mask)) >> 1u;

					q = static_cast<signed_limb>(static_cast<crypto_limb>(pre_q) + static_cast<crypto_limb>(next_u & s_odd));
					r = static_cast<signed_limb>(static_cast<crypto_limb>(pre_r) + static_cast<crypto_limb>(next_v & s_odd));
					u = static_cast<signed_limb>(static_cast<crypto_limb>(next_u) << 1u);
					v = static_cast<signed_limb>(static_cast<crypto_limb>(next_v) << 1u);
				}
			}
			state.delta = delta;

			signed_limb next_f_sign{}, next_g_sign{};
			lincomb_shift(state.f, state.f_sign, state.g, state.g_sign, u, v, state.next_f, next_f_sign);
			lincomb_shift(state.f, state.f_sign, state.g, state.g_sign, q, r, state.next_g, next_g_sign);
			state.f = state.next_f;
			state.g = state.next_g;
			state.f_sign = next_f_sign;
			state.g_sign = next_g_sign;

			auto const next_d{lincomb_mod(state.d, state.e, u, v)};
			auto const next_e{lincomb_mod(state.d, state.e, q, r)};
			state.d = next_d;
			state.e = next_e;
		}

		auto out{state.d};
		auto const neg_f{opaque_crypto_mask(static_cast<crypto_limb>(state.f_sign))};
		auto const negated{sub({}, out)};
		nat_select(out, negated, neg_f);
		if (!::std::is_constant_evaluated()) { ::fast_io::secure_clear(&state, sizeof(state)); }
		return out;
	}

	/**
	 * @brief Fast variable-time modular inverse for PUBLIC verification inputs only (e.g. ECDSA signature `s`),
	 * returning a Montgomery residue (`normal^-1 * R mod modulus`).
	 */
	FAST_IO_GNU_HOT inline constexpr value invert_public_odd(value const &normal) const noexcept
	{
		constexpr ::std::size_t total_steps{(49u * value::capacity + 80u) / 17u};
		constexpr ::std::size_t batches{(total_steps + divstep_batch - 1u) / divstep_batch};

		value f{modulus}, g{normal}, d{}, e{one}, next_f, next_g;
		signed_limb f_sign{}, g_sign{}, delta{1};

		for (::std::size_t batch{}; batch != batches && !nat_zero(g); ++batch)
		{
			crypto_limb f0{f.limb[0]}, g0{g.limb[0]};
			signed_limb u{1}, v{}, q{}, r{1};
			for (unsigned step{}; step != divstep_batch; ++step)
			{
				if (g0 & 1u)
				{
					if (delta > 0)
					{
						delta = static_cast<signed_limb>(1 - delta);
						auto const old_f0{f0};
						f0 = g0;
						g0 = (g0 - old_f0) >> 1u;
						auto const old_u{u}, old_v{v};
						u = static_cast<signed_limb>(static_cast<crypto_limb>(q) << 1u);
						v = static_cast<signed_limb>(static_cast<crypto_limb>(r) << 1u);
						q = static_cast<signed_limb>(q - old_u);
						r = static_cast<signed_limb>(r - old_v);
					}
					else
					{
						delta = static_cast<signed_limb>(1 + delta);
						g0 = (g0 + f0) >> 1u;
						q = static_cast<signed_limb>(q + u);
						r = static_cast<signed_limb>(r + v);
						u = static_cast<signed_limb>(static_cast<crypto_limb>(u) << 1u);
						v = static_cast<signed_limb>(static_cast<crypto_limb>(v) << 1u);
					}
				}
				else
				{
					delta = static_cast<signed_limb>(1 + delta);
					g0 >>= 1u;
					u = static_cast<signed_limb>(static_cast<crypto_limb>(u) << 1u);
					v = static_cast<signed_limb>(static_cast<crypto_limb>(v) << 1u);
				}
			}
			signed_limb next_f_sign{}, next_g_sign{};
			lincomb_shift(f, f_sign, g, g_sign, u, v, next_f, next_f_sign);
			lincomb_shift(f, f_sign, g, g_sign, q, r, next_g, next_g_sign);
			f = next_f;
			g = next_g;
			f_sign = next_f_sign;
			g_sign = next_g_sign;

			auto const next_d{lincomb_mod(d, e, u, v)};
			auto const next_e{lincomb_mod(d, e, q, r)};
			d = next_d;
			e = next_e;
		}
		return f_sign < 0 ? sub({}, d) : d;
	}

	/** @brief Inverts a PUBLIC Montgomery residue over a known prime (for verification only). */
	FAST_IO_GNU_HOT inline constexpr value invert_public_prime(value const &a) const noexcept
	{
		return encode(invert_public_odd(a));
	}

	/** @brief Inverts a Montgomery residue over a known prime. */
	template <bool PublicModulus>
	inline constexpr value invert_prime(value const &a) const noexcept
	{
		if constexpr (PublicModulus)
		{
			if (::std::is_constant_evaluated())
			{
				return encode(invert_public_odd(a));
			}
			auto inv_norm{invert_odd(a)};
			auto const res{encode(inv_norm)};
			::fast_io::secure_clear(&inv_norm, sizeof(inv_norm));
			return res;
		}
		value two, power;
		two.limb[0] = 2;
		nat_sub(modulus, two, power);
		auto const inverse{exponent<PublicModulus>(a, power)};
		if constexpr (!PublicModulus)
		{
			if (!::std::is_constant_evaluated()) { ::fast_io::secure_clear(&power, sizeof(power)); }
		}
		return inverse;
	}
};

} // namespace fast_io::secure::details

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"

#undef FAST_IO_MONTGOMERY_X86_IFMA
#undef FAST_IO_MONTGOMERY_X86_BASE
#undef FAST_IO_MONTGOMERY_X86_ADX
#undef FAST_IO_MONTGOMERY_ARM64
#undef FAST_IO_MONTGOMERY_RISCV64
