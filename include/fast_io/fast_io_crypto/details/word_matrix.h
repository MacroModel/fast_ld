#pragma once

#if defined(__has_builtin)
#if __has_builtin(__builtin_shufflevector)
namespace fast_io::details
{

/** @brief Interleaves equal groups of two word vectors with compile-time lane indices. */
template <::std::size_t Step, bool High, typename V, ::std::size_t... I>
inline V crypto_zip_words(V a, V b, ::std::index_sequence<I...>) noexcept
{
	return __builtin_shufflevector(a, b,
		((I / (2u * Step)) * (2u * Step) + (High ? Step : 0u) + I % Step +
			((I / Step) % 2u) * sizeof...(I))...);
}

#if defined(__AVX2__)
/** @brief Transposes eight words using in-lane unpacks followed by 128-bit exchanges. */
template <typename V>
inline void crypto_transpose_eight_avx2(V *a) noexcept
{
	for (unsigned i{}; i != 8u; i += 2u)
	{
		auto const x{a[i]}, y{a[i + 1u]};
		a[i] = __builtin_shufflevector(x, y, 0, 8, 1, 9, 4, 12, 5, 13);
		a[i + 1u] = __builtin_shufflevector(x, y, 2, 10, 3, 11, 6, 14, 7, 15);
	}
	for (unsigned i{}; i != 8u; i += 4u)
	{
		auto const x{a[i]}, y{a[i + 1u]}, z{a[i + 2u]}, w{a[i + 3u]};
		a[i] = __builtin_shufflevector(x, z, 0, 1, 8, 9, 4, 5, 12, 13);
		a[i + 1u] = __builtin_shufflevector(x, z, 2, 3, 10, 11, 6, 7, 14, 15);
		a[i + 2u] = __builtin_shufflevector(y, w, 0, 1, 8, 9, 4, 5, 12, 13);
		a[i + 3u] = __builtin_shufflevector(y, w, 2, 3, 10, 11, 6, 7, 14, 15);
	}
	for (unsigned i{}; i != 4u; ++i)
	{
		auto const x{a[i]}, y{a[i + 4u]};
		a[i] = __builtin_shufflevector(x, y, 0, 1, 2, 3, 8, 9, 10, 11);
		a[i + 4u] = __builtin_shufflevector(x, y, 4, 5, 6, 7, 12, 13, 14, 15);
	}
}
#endif

/**
 * @brief Transposes a square matrix of independent words between lane and stream order.
 * @details Each stage interleaves equal neighboring groups. After step S,
 * the 2S lanes of each group hold one column from 2S consecutive rows.
 * The final stage establishes the complete transpose. Word sizes, groups
 * and shuffle indices are public and fixed by the target.
 */
template <::std::size_t Count, ::std::size_t Step = 1, typename V>
inline void crypto_transpose_words(V *rows) noexcept
{
	static_assert(Count >= 2 && (Count & (Count - 1u)) == 0);
#if defined(__AVX2__)
	if constexpr (Count == 8 && Step == 1 && sizeof(V) == 32u)
	{
		crypto_transpose_eight_avx2(rows);
		return;
	}
#endif
	for (::std::size_t i{}; i != Count; i += 2u * Step)
	{
		V group[2u * Step];
		for (::std::size_t j{}; j != Step; ++j)
		{
			auto const a{rows[i + j]}, b{rows[i + Step + j]};
			group[j] = crypto_zip_words<Step, false>(a, b, ::std::make_index_sequence<Count>{});
			group[j + Step] = crypto_zip_words<Step, true>(a, b, ::std::make_index_sequence<Count>{});
		}
		for (::std::size_t j{}; j != 2u * Step; ++j) { rows[i + j] = group[j]; }
	}
	if constexpr (2u * Step != Count) { crypto_transpose_words<Count, 2u * Step>(rows); }
}

} // namespace fast_io::details
#endif
#endif
