#pragma once

namespace fast_io::details
{

using poly_word = ::std::uint64_t;
#ifdef __AVX2__
using poly_lanes [[gnu::vector_size(32)]] = poly_word;
#else
using poly_lanes [[gnu::vector_size(16)]] = poly_word;
#endif
inline constexpr ::std::size_t poly_lane_count{sizeof(poly_lanes) / sizeof(poly_word)};
inline constexpr poly_word poly_mask26{(poly_word{1} << 26u) - 1u};

template <typename Word>
using poly26 = ::fast_io::freestanding::array<Word, 5>;

/** @brief Maps at most 130 bits to five radix-2^26 limbs without losing the two high bits. */
inline poly26<poly_word> poly26_from_words(poly_word low, poly_word high, poly_word top) noexcept
{
	return {{low & poly_mask26, (low >> 26u) & poly_mask26,
		((low >> 52u) | (high << 12u)) & poly_mask26, (high >> 14u) & poly_mask26,
		(high >> 40u) | (top << 24u)}};
}

/** @brief Multiplies low 32-bit factors in independent 64-bit lanes. */
inline poly_lanes poly26_mul(poly_lanes a, poly_lanes b) noexcept
{
#ifdef __AVX2__
	using native_words [[gnu::vector_size(32)]] = int;
	return ::std::bit_cast<poly_lanes>(__builtin_ia32_pmuludq256(
		::std::bit_cast<native_words>(a), ::std::bit_cast<native_words>(b)));
#else
	using narrow [[gnu::vector_size(8)]] = ::std::uint32_t;
	auto const x{__builtin_convertvector(a, narrow)};
	auto const y{__builtin_convertvector(b, narrow)};
	return __builtin_convertvector(x, poly_lanes) * __builtin_convertvector(y, poly_lanes);
#endif
}

/** @brief Multiplies operands while preparing the four public-position powers of the secret key. */
inline poly_word poly26_mul(poly_word a, poly_word b) noexcept { return a * b; }

/** @brief Evaluates a five-term coefficient with bounded 32-bit factors and 64-bit sums. */
template <typename Word>
inline Word poly26_dot(Word a, Word ar, Word b, Word br, Word c, Word cr,
	Word d, Word dr, Word e, Word er) noexcept
{
	return poly26_mul(a, ar) + poly26_mul(b, br) + poly26_mul(c, cr) +
		poly26_mul(d, dr) + poly26_mul(e, er);
}

#ifndef __AVX2__
/**
 * @brief Splits the Neon coefficient into independent widening multiply chains.
 * @details Each multiplicand is less than 2^32 by construction. Two
 * independent UMULL/UMLAL pairs keep the carried loop from serializing four
 * UMLAL instructions on one accumulator. The fifth product is independent.
 */
inline poly_lanes poly26_dot(poly_lanes a, poly_lanes ar, poly_lanes b, poly_lanes br,
	poly_lanes c, poly_lanes cr, poly_lanes d, poly_lanes dr, poly_lanes e, poly_lanes er) noexcept
{
	using narrow [[gnu::vector_size(8)]] = ::std::uint32_t;
	auto const two = [](poly_lanes x, poly_lanes xr, poly_lanes y, poly_lanes yr) noexcept
	{
		poly_lanes prod;
		__asm__("umull %0.2d, %1.2s, %2.2s\n\tumlal %0.2d, %3.2s, %4.2s"
			: "=&w"(prod) : "w"(__builtin_convertvector(x, narrow)), "w"(__builtin_convertvector(xr, narrow)),
			  "w"(__builtin_convertvector(y, narrow)), "w"(__builtin_convertvector(yr, narrow)));
		return prod;
	};
	return two(a, ar, b, br) + two(c, cr, d, dr) + poly26_mul(e, er);
}
#endif

/** @brief Folds each coefficient back by five on crossing the 130-bit boundary. */
template <typename Word>
inline poly26<Word> poly26_product(poly26<Word> const &a, poly26<Word> const &b,
	poly26<Word> const &folded) noexcept
{
	// Even a limb with a carried addition is below 3*2^26;
	// five folded 32-by-32 products fit in one 64-bit accumulator.
	Word d0{poly26_dot(a[0], b[0], a[1], folded[4], a[2], folded[3], a[3], folded[2], a[4], folded[1])};
	Word d1{poly26_dot(a[0], b[1], a[1], b[0], a[2], folded[4], a[3], folded[3], a[4], folded[2])};
	Word d2{poly26_dot(a[0], b[2], a[1], b[1], a[2], b[0], a[3], folded[4], a[4], folded[3])};
	Word d3{poly26_dot(a[0], b[3], a[1], b[2], a[2], b[1], a[3], b[0], a[4], folded[4])};
	Word d4{poly26_dot(a[0], b[4], a[1], b[3], a[2], b[2], a[3], b[1], a[4], b[0])};
	d1 += d0 >> 26u;
	d2 += d1 >> 26u;
	d3 += d2 >> 26u;
	d4 += d3 >> 26u;
	d0 = (d0 & poly_mask26) + (d4 >> 26u) * poly_word{5};
	d1 = (d1 & poly_mask26) + (d0 >> 26u);
	return {{d0 & poly_mask26, d1, d2 & poly_mask26, d3 & poly_mask26, d4 & poly_mask26}};
}

/** @brief Loads one vector group of complete Poly1305 blocks and inserts each full-block bit. */
inline poly26<poly_lanes> poly26_load_group(::std::byte const *data) noexcept
{
	poly_lanes a, b;
	::fast_io::freestanding::my_memcpy(&a, data, sizeof(a));
	::fast_io::freestanding::my_memcpy(&b, data + sizeof(a), sizeof(b));
#ifdef __AVX2__
	auto const low{__builtin_shufflevector(a, b, 0, 2, 4, 6)};
	auto const high{__builtin_shufflevector(a, b, 1, 3, 5, 7)};
#else
	auto const low{__builtin_shufflevector(a, b, 0, 2)};
	auto const high{__builtin_shufflevector(a, b, 1, 3)};
#endif
	return {{low & poly_mask26, (low >> 26u) & poly_mask26,
		((low >> 52u) | (high << 12u)) & poly_mask26, (high >> 14u) & poly_mask26,
		(high >> 40u) | (poly_word{1} << 24u)}};
}

/**
 * @brief Absorbs complete groups of P blocks using P independent lanes.
 * @details In group j each lane represents the input block at that position,
 * plus its prior lane multiplied by r^P. The initial authenticator h is
 * added to the first lane. Multiplication by [r^P,...,r] and addition
 * of the lanes reproduces the serial Horner polynomial exactly modulo
 * 2^130-5. Length alone controls entry and iteration. All products, folds
 * and the final carry passes use unsigned arithmetic and public addresses.
 */
#if __has_cpp_attribute(gnu::noinline)
[[gnu::noinline]]
#endif
inline void poly1305_absorb_vector(poly26<poly_word> const &r, poly26<poly_word> &h,
	::std::byte const *first, ::std::byte const *last) noexcept
{
	struct workspace
	{
		poly26<poly_word> powers[poly_lane_count], r5;
		poly26<poly_lanes> stride, stride5, factor, factor5, acc;
	} state;
	::fast_io::secure_clear_guard erase{&state, 1u};
	state.powers[0] = r;
	for (unsigned i{}; i != 5u; ++i) { state.r5[i] = 5u * r[i]; }
	for (::std::size_t i{1}; i != poly_lane_count; ++i)
	{
		state.powers[i] = poly26_product(state.powers[i - 1u], r, state.r5);
	}
	state.acc = poly26_load_group(first);
	for (unsigned i{}; i != 5u; ++i)
	{
		state.stride[i] = poly_lanes{} + state.powers[poly_lane_count - 1u][i];
		state.stride5[i] = state.stride[i] * poly_word{5};
		state.factor[i] = [&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept
		{
			return poly_lanes{state.powers[poly_lane_count - 1u - I][i]...};
		}(::std::make_index_sequence<poly_lane_count>{});
		state.factor5[i] = state.factor[i] * poly_word{5};
		state.acc[i][0] += h[i];
	}
	constexpr auto batch{16u * poly_lane_count};
	for (first += batch; first != last; first += batch)
	{
		state.acc = poly26_product(state.acc, state.stride, state.stride5);
		auto const group{poly26_load_group(first)};
		for (unsigned i{}; i != 5u; ++i) { state.acc[i] += group[i]; }
	}
	state.acc = poly26_product(state.acc, state.factor, state.factor5);
	for (unsigned i{}; i != 5u; ++i)
	{
		auto const v{state.acc[i]};
		h[i] = 0;
		for (::std::size_t lane{}; lane != poly_lane_count; ++lane) { h[i] += v[lane]; }
	}
	// After one fold, only a possible carry of one remains at the low limb.
	for (unsigned pass{}; pass != 2u; ++pass)
	{
		for (unsigned i{}; i != 4u; ++i)
		{
			h[i + 1u] += h[i] >> 26u;
			h[i] &= poly_mask26;
		}
		h[0] += 5u * (h[4] >> 26u);
		h[4] &= poly_mask26;
	}
}

} // namespace fast_io::details
