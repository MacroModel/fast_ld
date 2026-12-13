#pragma once

#include "../../../fast_io_core.h"
#include "number_theory.h"
#include <span>
#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure::details
{

using x448_word = crypto_limb;
using x448_wide = crypto_wide_limb;
inline constexpr unsigned x448_width{crypto_limb_bits == 64u ? 56u : 28u};
inline constexpr unsigned x448_limbs{448u / x448_width};
inline constexpr unsigned x448_half{x448_limbs / 2u};
inline constexpr x448_word x448_mask{(x448_word{1} << x448_width) - 1u};

/** @brief Represents an X448 field value in little-endian radix 2^56 or 2^28. */
struct x448_field
{
	x448_word words[x448_limbs]{};
};

/**
 * @brief Folds eight wide coefficients through p = 2^448 - 2^224 - 1 in registers.
 * @details For radix 56 (N = 8, half = 4), each top carry C adds to limbs 0 and 4.
 * Propagating from limbs 0..3 and 4..7 in straight-line register operations avoids
 * memory round-trips and loop-branch overhead while keeping timing data-independent.
 */
template <unsigned Width = x448_width>
	requires (Width == 56u)
FAST_IO_GNU_ALWAYS_INLINE inline x448_field x448_carry_radix56(
	x448_wide c0, x448_wide c1, x448_wide c2, x448_wide c3,
	x448_wide c4, x448_wide c5, x448_wide c6, x448_wide c7) noexcept
{
	x448_word w0, w1, w2, w3, w4, w5, w6, w7;
	c1 += c0 >> 56u; w0 = static_cast<x448_word>(c0) & x448_mask;
	c2 += c1 >> 56u; w1 = static_cast<x448_word>(c1) & x448_mask;
	c3 += c2 >> 56u; w2 = static_cast<x448_word>(c2) & x448_mask;
	c4 += c3 >> 56u; w3 = static_cast<x448_word>(c3) & x448_mask;
	c5 += c4 >> 56u; w4 = static_cast<x448_word>(c4) & x448_mask;
	c6 += c5 >> 56u; w5 = static_cast<x448_word>(c5) & x448_mask;
	c7 += c6 >> 56u; w6 = static_cast<x448_word>(c6) & x448_mask;
	auto const fold{static_cast<x448_word>(c7 >> 56u)};
	w7 = static_cast<x448_word>(c7) & x448_mask;

	w0 += fold;
	w1 += w0 >> 56u; w0 &= x448_mask;
	w2 += w1 >> 56u; w1 &= x448_mask;
	w3 += w2 >> 56u; w2 &= x448_mask;
	w4 += (w3 >> 56u) + fold; w3 &= x448_mask;
	w5 += w4 >> 56u; w4 &= x448_mask;
	w6 += w5 >> 56u; w5 &= x448_mask;
	w7 += w6 >> 56u; w6 &= x448_mask;

	auto const fold2{w7 >> 56u};
	w7 &= x448_mask;
	w0 += fold2;
	w1 += w0 >> 56u; w0 &= x448_mask;
	w4 += fold2;
	w5 += w4 >> 56u; w4 &= x448_mask;

	return {{w0, w1, w2, w3, w4, w5, w6, w7}};
}

/**
 * @brief Folds coefficients through p = 2^448 - 2^224 - 1.
 */
FAST_IO_GNU_ALWAYS_INLINE inline x448_field x448_carry(x448_wide const *coefficient) noexcept
{
	if constexpr (x448_width == 56u)
	{
		return x448_carry_radix56(
			coefficient[0], coefficient[1], coefficient[2], coefficient[3],
			coefficient[4], coefficient[5], coefficient[6], coefficient[7]);
	}
	x448_field out;
	x448_wide high{};
	for (unsigned i{}; i != x448_limbs; ++i)
	{
		auto const value{coefficient[i] + high};
		out.words[i] = static_cast<x448_word>(value) & x448_mask;
		high = value >> x448_width;
	}
	auto fold{static_cast<::std::uint64_t>(high)};
	for (unsigned pass{}; pass != 2u; ++pass)
	{
		auto carry{fold};
		for (unsigned i{}; i != x448_limbs; ++i)
		{
			auto const value{out.words[i] + carry + (i == x448_half ? fold : 0u)};
			out.words[i] = static_cast<x448_word>(value) & x448_mask;
			carry = value >> x448_width;
		}
		fold = carry;
	}
	return out;
}

/** @brief Adds two normalized field elements, using available headroom in radix 56. */
FAST_IO_GNU_ALWAYS_INLINE inline x448_field x448_add(x448_field const &a, x448_field const &b) noexcept
{
	if constexpr (x448_width == 56)
	{
		x448_field sum;
		for (unsigned i{}; i != x448_limbs; ++i) { sum.words[i] = a.words[i] + b.words[i]; }
		return sum;
	}
	else
	{
		x448_wide coefficient[x448_limbs];
		for (unsigned i{}; i != x448_limbs; ++i) { coefficient[i] = static_cast<x448_wide>(a.words[i]) + b.words[i]; }
		return x448_carry(coefficient);
	}
}

/** @brief Subtracts normalized operands after adding two moduli. Radix-56 results are below 3B per limb. */
FAST_IO_GNU_ALWAYS_INLINE inline x448_field x448_sub(x448_field const &a, x448_field const &b) noexcept
{
	if constexpr (x448_width == 56)
	{
		x448_field difference;
		for (unsigned i{}; i != x448_limbs; ++i)
		{
			auto const p{static_cast<x448_word>(x448_mask - (i == x448_half))};
			difference.words[i] = a.words[i] + 2u * p - b.words[i];
		}
		return difference;
	}
	else
	{
		x448_wide coefficient[x448_limbs];
		for (unsigned i{}; i != x448_limbs; ++i)
		{
			auto const p{static_cast<x448_word>(x448_mask - (i == x448_half))};
			coefficient[i] = static_cast<x448_wide>(a.words[i]) + 2u * p - b.words[i];
		}
		return x448_carry(coefficient);
	}
}

/** @brief Computes one fixed diagonal of a four-limb product or square purely in GPR registers. */
template <unsigned Degree, bool Square>
FAST_IO_GNU_ALWAYS_INLINE inline x448_wide x448_half_diagonal_reg(
	x448_word a0, x448_word a1, x448_word a2, x448_word a3,
	x448_word b0, x448_word b1, x448_word b2, x448_word b3) noexcept
{
	if constexpr (Square)
	{
		(void)b0; (void)b1; (void)b2; (void)b3;
		if constexpr (Degree == 0u) { return static_cast<x448_wide>(a0) * a0; }
		else if constexpr (Degree == 1u) { return static_cast<x448_wide>(a0) * (a1 * 2u); }
		else if constexpr (Degree == 2u) { return static_cast<x448_wide>(a0) * (a2 * 2u) + static_cast<x448_wide>(a1) * a1; }
		else if constexpr (Degree == 3u) { return static_cast<x448_wide>(a0) * (a3 * 2u) + static_cast<x448_wide>(a1) * (a2 * 2u); }
		else if constexpr (Degree == 4u) { return static_cast<x448_wide>(a1) * (a3 * 2u) + static_cast<x448_wide>(a2) * a2; }
		else if constexpr (Degree == 5u) { return static_cast<x448_wide>(a2) * (a3 * 2u); }
		else { return static_cast<x448_wide>(a3) * a3; }
	}
	else
	{
		if constexpr (Degree == 0u) { return static_cast<x448_wide>(a0) * b0; }
		else if constexpr (Degree == 1u) { return static_cast<x448_wide>(a0) * b1 + static_cast<x448_wide>(a1) * b0; }
		else if constexpr (Degree == 2u) { return static_cast<x448_wide>(a0) * b2 + static_cast<x448_wide>(a1) * b1 + static_cast<x448_wide>(a2) * b0; }
		else if constexpr (Degree == 3u) { return static_cast<x448_wide>(a0) * b3 + static_cast<x448_wide>(a1) * b2 + static_cast<x448_wide>(a2) * b1 + static_cast<x448_wide>(a3) * b0; }
		else if constexpr (Degree == 4u) { return static_cast<x448_wide>(a1) * b3 + static_cast<x448_wide>(a2) * b2 + static_cast<x448_wide>(a3) * b1; }
		else if constexpr (Degree == 5u) { return static_cast<x448_wide>(a2) * b3 + static_cast<x448_wide>(a3) * b2; }
		else { return static_cast<x448_wide>(a3) * b3; }
	}
}

/**
 * @brief Recombines three half-width products directly into register-resident reduced diagonals.
 * @details Write a=a0+Ra1 and b=b0+Rb1 with R=B^4 and R^2 congruent to R+1.
 * If W=a0b0, T=a1b1 and U=(a0+a1)(b0+b1), the product is W+T+R(U-W).
 * Keeping all half-sums in scalar GPR registers avoids store-forwarding stalls completely.
 */
template <bool Square>
FAST_IO_GNU_ALWAYS_INLINE inline x448_field x448_karatsuba_radix56(
	x448_field const &a, x448_field const &b) noexcept
	requires (x448_width == 56u)
{
	auto const a0{a.words[0]}, a1{a.words[1]}, a2{a.words[2]}, a3{a.words[3]};
	auto const a4{a.words[4]}, a5{a.words[5]}, a6{a.words[6]}, a7{a.words[7]};
	auto const sa0{a0 + a4}, sa1{a1 + a5}, sa2{a2 + a6}, sa3{a3 + a7};

	auto const b0{Square ? a0 : b.words[0]}, b1{Square ? a1 : b.words[1]};
	auto const b2{Square ? a2 : b.words[2]}, b3{Square ? a3 : b.words[3]};
	auto const b4{Square ? a4 : b.words[4]}, b5{Square ? a5 : b.words[5]};
	auto const b6{Square ? a6 : b.words[6]}, b7{Square ? a7 : b.words[7]};
	auto const sb0{Square ? sa0 : (b0 + b4)}, sb1{Square ? sa1 : (b1 + b5)};
	auto const sb2{Square ? sa2 : (b2 + b6)}, sb3{Square ? sa3 : (b3 + b7)};

	auto const l0{x448_half_diagonal_reg<0, Square>(a0, a1, a2, a3, b0, b1, b2, b3)};
	auto const h0{x448_half_diagonal_reg<0, Square>(a4, a5, a6, a7, b4, b5, b6, b7)};
	auto const c0{x448_half_diagonal_reg<0, Square>(sa0, sa1, sa2, sa3, sb0, sb1, sb2, sb3) - l0};

	auto const l1{x448_half_diagonal_reg<1, Square>(a0, a1, a2, a3, b0, b1, b2, b3)};
	auto const h1{x448_half_diagonal_reg<1, Square>(a4, a5, a6, a7, b4, b5, b6, b7)};
	auto const c1{x448_half_diagonal_reg<1, Square>(sa0, sa1, sa2, sa3, sb0, sb1, sb2, sb3) - l1};

	auto const l2{x448_half_diagonal_reg<2, Square>(a0, a1, a2, a3, b0, b1, b2, b3)};
	auto const h2{x448_half_diagonal_reg<2, Square>(a4, a5, a6, a7, b4, b5, b6, b7)};
	auto const c2{x448_half_diagonal_reg<2, Square>(sa0, sa1, sa2, sa3, sb0, sb1, sb2, sb3) - l2};

	auto const l3{x448_half_diagonal_reg<3, Square>(a0, a1, a2, a3, b0, b1, b2, b3)};
	auto const h3{x448_half_diagonal_reg<3, Square>(a4, a5, a6, a7, b4, b5, b6, b7)};
	auto const c3{x448_half_diagonal_reg<3, Square>(sa0, sa1, sa2, sa3, sb0, sb1, sb2, sb3) - l3};

	auto const l4{x448_half_diagonal_reg<4, Square>(a0, a1, a2, a3, b0, b1, b2, b3)};
	auto const h4{x448_half_diagonal_reg<4, Square>(a4, a5, a6, a7, b4, b5, b6, b7)};
	auto const c4{x448_half_diagonal_reg<4, Square>(sa0, sa1, sa2, sa3, sb0, sb1, sb2, sb3) - l4};

	auto const l5{x448_half_diagonal_reg<5, Square>(a0, a1, a2, a3, b0, b1, b2, b3)};
	auto const h5{x448_half_diagonal_reg<5, Square>(a4, a5, a6, a7, b4, b5, b6, b7)};
	auto const c5{x448_half_diagonal_reg<5, Square>(sa0, sa1, sa2, sa3, sb0, sb1, sb2, sb3) - l5};

	auto const l6{x448_half_diagonal_reg<6, Square>(a0, a1, a2, a3, b0, b1, b2, b3)};
	auto const h6{x448_half_diagonal_reg<6, Square>(a4, a5, a6, a7, b4, b5, b6, b7)};
	auto const c6{x448_half_diagonal_reg<6, Square>(sa0, sa1, sa2, sa3, sb0, sb1, sb2, sb3) - l6};

	return x448_carry_radix56(
		l0 + h0 + c4,
		l1 + h1 + c5,
		l2 + h2 + c6,
		l3 + h3,
		l4 + h4 + c0 + c4,
		l5 + h5 + c1 + c5,
		l6 + h6 + c2 + c6,
		c3);
}

/**
 * @brief Forms the field product or square with register-resident Karatsuba half-sums on 64-bit targets.
 */
template <bool Square = false>
FAST_IO_GNU_HOT FAST_IO_GNU_FLATTEN inline x448_field x448_product(x448_field const &a, x448_field const &b, x448_wide *work) noexcept
{
	if constexpr (x448_width == 56)
	{
		(void)work;
		return x448_karatsuba_radix56<Square>(a, b);
	}
	for (unsigned i{}; i != 2u * x448_limbs - 1u; ++i) { work[i] = 0; }
	for (unsigned i{}; i != x448_limbs; ++i)
	{
		auto const first{static_cast<x448_wide>(a.words[i])};
		if constexpr (Square)
		{
			work[i + i] += first * first;
			for (unsigned j{i + 1u}; j != x448_limbs; ++j) { work[i + j] += 2u * first * a.words[j]; }
		}
		else
		{
			for (unsigned j{}; j != x448_limbs; ++j) { work[i + j] += first * b.words[j]; }
		}
	}
	for (unsigned i{2u * x448_limbs - 1u}; i-- != x448_limbs;)
	{
		work[i - x448_limbs] += work[i];
		work[i - x448_half] += work[i];
	}
	return x448_carry(work);
}

/** @brief Multiplies by a public small Montgomery ladder constant before normalizing. */
template <x448_word Constant>
FAST_IO_GNU_ALWAYS_INLINE inline x448_field x448_mul_small(x448_field const &a, x448_wide *work) noexcept
{
	if constexpr (x448_width == 56u)
	{
		(void)work;
		return x448_carry_radix56(
			static_cast<x448_wide>(a.words[0]) * Constant,
			static_cast<x448_wide>(a.words[1]) * Constant,
			static_cast<x448_wide>(a.words[2]) * Constant,
			static_cast<x448_wide>(a.words[3]) * Constant,
			static_cast<x448_wide>(a.words[4]) * Constant,
			static_cast<x448_wide>(a.words[5]) * Constant,
			static_cast<x448_wide>(a.words[6]) * Constant,
			static_cast<x448_wide>(a.words[7]) * Constant);
	}
	for (unsigned i{}; i != x448_limbs; ++i) { work[i] = static_cast<x448_wide>(a.words[i]) * Constant; }
	return x448_carry(work);
}

/** @brief Exchanges both operands using an opaque, all-ones secret mask. */
FAST_IO_GNU_ALWAYS_INLINE inline void x448_swap(x448_field &a, x448_field &b, x448_word bit) noexcept
{
	auto const mask{opaque_crypto_mask(x448_word{} - bit)};
	for (unsigned i{}; i != x448_limbs; ++i)
	{
		auto const difference{(a.words[i] ^ b.words[i]) & mask};
		a.words[i] ^= difference;
		b.words[i] ^= difference;
	}
}

/** @brief Computes the fixed exponent p-2, including the zero-to-zero ladder case. */
FAST_IO_GNU_NOINLINE FAST_IO_GNU_HOT inline x448_field x448_inverse(x448_field const &base, x448_wide *work) noexcept
{
	x448_field powers[8];
	::fast_io::secure_clear_guard erase{powers, 8u};
	powers[0] = base;
	auto square = [&](x448_field value, unsigned count) noexcept
	{
		for (unsigned i{}; i != count; ++i) { value = x448_product<true>(value, value, work); }
		return value;
	};
	for (unsigned i{1}; i != 8u; ++i)
	{
		powers[i] = x448_product(square(powers[i - 1u], 1u << (i - 1u)), powers[i - 1u], work);
	}
	// p-2 has 223 ones, a zero, 222 ones, then the two bits 01.
	auto run{powers[7]};
	constexpr unsigned steps[]{6u, 4u, 3u, 2u, 1u};
	for (auto i : steps) { run = x448_product(square(run, 1u << i), powers[i], work); }
	auto prefix{x448_product(square(run, 1), base, work)};
	prefix = x448_product(square(prefix, 223), run, work);
	auto result{x448_product(square(prefix, 2), base, work)};
	::fast_io::secure_clear(&run, sizeof(run));
	::fast_io::secure_clear(&prefix, sizeof(prefix));
	return result;
}

/** @brief Reads all 448 input bits, including an RFC 7748 noncanonical u-coordinate. */
FAST_IO_GNU_ALWAYS_INLINE inline x448_field x448_decode(::std::byte const *in) noexcept
{
	x448_field value;
	for (unsigned i{}; i != 56u; ++i)
	{
		auto const bit{i * 8u}, word{bit / x448_width}, shift{bit % x448_width};
		auto const byte{::std::to_integer<x448_word>(in[i])};
		value.words[word] |= (byte << shift) & x448_mask;
		if (shift + 8u > x448_width) { value.words[word + 1u] |= byte >> (x448_width - shift); }
	}
	return value;
}

/** @brief Writes a canonical little-endian u-coordinate using one masked field subtraction. */
FAST_IO_GNU_ALWAYS_INLINE inline void x448_encode(x448_field const &value, ::std::byte *out) noexcept
{
	x448_field reduced;
	x448_word borrow{};
	for (unsigned i{}; i != x448_limbs; ++i)
	{
		auto const delta{value.words[i] - (x448_mask - (i == x448_half)) - borrow};
		borrow = delta >> (crypto_limb_bits - 1u);
		reduced.words[i] = delta & x448_mask;
	}
	auto const mask{opaque_crypto_mask(x448_word{} - (borrow ^ 1u))};
	for (unsigned i{}; i != x448_limbs; ++i)
	{
		reduced.words[i] = (reduced.words[i] & mask) | (value.words[i] & ~mask);
	}
	for (unsigned i{}; i != 56u; ++i)
	{
		auto const bit{i * 8u}, word{bit / x448_width}, shift{bit % x448_width};
		auto byte{reduced.words[word] >> shift};
		if (shift + 8u > x448_width) { byte |= reduced.words[word + 1u] << (x448_width - shift); }
		out[i] = static_cast<::std::byte>(byte & 255u);
	}
	::fast_io::secure_clear(&reduced, sizeof(reduced));
}

/**
 * @brief Executes all 448 RFC 7748 ladder steps.
 * @details The projective pairs track adjacent multiples of the input point.
 * A masked exchange puts them in the order required for each differential
 * addition and doubling. Scalar bits change only the exchanged values.
 * The ladder and inversion use no secret branches or table indices. The
 * addressable scalar and shared arithmetic workspace are wiped on return.
 */
template <bool BasePoint = false>
FAST_IO_GNU_HOT inline void x448_multiply(::std::span<::std::byte, 56> out,
	::std::span<::std::byte const, 56> secret, ::std::span<::std::byte const, 56> peer) noexcept
{
	struct workspace
	{
		x448_field x2, z2, x3, z3, a, b, aa, bb, e, c, d, da, cb;
		x448_wide product[2u * x448_limbs - 1u];
		::std::byte scalar[56];
	} state;
	::fast_io::secure_clear_guard erase{&state, 1u};
	::fast_io::freestanding::my_memcpy(state.scalar, secret.data(), 56u);
	state.scalar[0] &= ::std::byte{252};
	state.scalar[55] |= ::std::byte{128};

	auto const x1{BasePoint ? x448_field{{5u}} : x448_decode(peer.data())};
	state.x2.words[0] = 1;
	state.x3 = x1;
	state.z3.words[0] = 1;
	auto mul = [&](x448_field const &a, x448_field const &b) noexcept { return x448_product(a, b, state.product); };
	auto sq = [&](x448_field const &a) noexcept { return x448_product<true>(a, a, state.product); };

	x448_word swap{};
	for (unsigned position{448u}; position-- != 0;)
	{
		auto const bit{(::std::to_integer<x448_word>(state.scalar[position / 8u]) >> (position % 8u)) & 1u};
		x448_swap(state.x2, state.x3, swap ^ bit);
		x448_swap(state.z2, state.z3, swap ^ bit);
		swap = bit;
		state.a = x448_add(state.x2, state.z2);
		state.b = x448_sub(state.x2, state.z2);
		state.aa = sq(state.a);
		state.bb = sq(state.b);
		state.e = x448_sub(state.aa, state.bb);
		state.c = x448_add(state.x3, state.z3);
		state.d = x448_sub(state.x3, state.z3);
		state.da = mul(state.d, state.a);
		state.cb = mul(state.c, state.b);
		state.x3 = sq(x448_add(state.da, state.cb));
		state.b = sq(x448_sub(state.da, state.cb));
		if constexpr (BasePoint) { state.z3 = x448_mul_small<5u>(state.b, state.product); }
		else { state.z3 = mul(x1, state.b); }
		state.x2 = mul(state.aa, state.bb);
		state.z2 = mul(state.e, x448_add(state.aa, x448_mul_small<39081u>(state.e, state.product)));
	}
	x448_swap(state.x2, state.x3, swap);
	x448_swap(state.z2, state.z3, swap);
	state.a = x448_inverse(state.z2, state.product);
	state.b = mul(state.x2, state.a);
	x448_encode(state.b, out.data());
}

} // namespace fast_io::secure::details

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"
