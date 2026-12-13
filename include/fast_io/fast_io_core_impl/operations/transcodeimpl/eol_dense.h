#pragma once

namespace fast_io::details
{
#if (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	defined(__SSE2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)
inline constexpr ::std::size_t eol_plain_vector_bytes{
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
	32u
#else
	16u
#endif
};
#elif (defined(__aarch64__) || defined(__arm64__)) && defined(__ARM_NEON) && \
	(defined(__GNUC__) || defined(__clang__))
inline constexpr ::std::size_t eol_plain_vector_bytes{16u};
#else
inline constexpr ::std::size_t eol_plain_vector_bytes{};
#endif

/** @brief Indicates that the active target can test a complete group of code units. */
template <typename Char>
inline constexpr bool eol_vector_plain_copy{eol_plain_vector_bytes != 0u &&
											(sizeof(Char) == 1u || sizeof(Char) == 2u || sizeof(Char) == 4u) &&
											!::std::same_as<::std::remove_cv_t<Char>, bool>};

/**
 * @brief Expands a bounded run of identical newline code units.
 * @details Replicating the delimiter in an integer word matches its repeated
 * native object representation at either endianness. Each full comparison
 * commits complete CRLF pairs, leaving the caller to handle any split pair.
 */
template <typename Char>
	requires eol_vector_plain_copy<Char>
[[gnu::always_inline]] inline void eol_expand_uniform_prefix(Char const *&source, Char const *last,
															 Char *&destination, Char *end, Char delimiter) noexcept
{
	using word = ::std::uint_least64_t;
	using unit = ::std::make_unsigned_t<Char>;
	constexpr ::std::size_t group{sizeof(word) / sizeof(Char)};
	constexpr auto repeat{(static_cast<word>(-1)) / static_cast<word>((::std::numeric_limits<unit>::max)())};
	auto const needle{static_cast<word>(static_cast<unit>(delimiter)) * repeat};
	struct output_pattern
	{
		Char units[2u * group];
	};
	constexpr auto packed{[] {
		output_pattern pattern{};
		for (::std::size_t i{}; i != 2u * group; i += 2u)
		{
			pattern.units[i] = ::fast_io::char_literal_v<u8'\r', Char>;
			pattern.units[i + 1u] = ::fast_io::char_literal_v<u8'\n', Char>;
		}
		return pattern;
	}()};
	auto first{source};
	auto out{destination};
	auto const readable{static_cast<::std::size_t>(last - first) / group};
	auto const writable{static_cast<::std::size_t>(end - out) / (2u * group)};
	for (auto count{readable < writable ? readable : writable}; count; --count)
	{
		word current;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(current), first, sizeof current);
		if (current != needle)
		{
			break;
		}
		::fast_io::freestanding::my_memcpy(out, packed.units, sizeof packed.units);
		first += group;
		out += 2u * group;
	}
	source = first;
	destination = out;
}

/**
 * @brief Selects the sparse loop when a bounded sample contains at most one newline.
 * @details Each matching code unit contributes exactly one bit after the byte
 * predicate is masked. An early second match declines the sparse loop. The probe
 * is read-only and only inspects the thirty-two admitted input code units.
 */
template <bool Two, typename Char>
inline bool eol_wide_sparse(Char const *first, Char const *last, Char delimiter, Char other = {}) noexcept
{
	if (last - first < 64)
	{
		return false;
	}
#if (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	defined(__SSE2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)
	using unsigned_unit = ::std::make_unsigned_t<Char>;
	using lanes [[gnu::vector_size(eol_plain_vector_bytes)]] = unsigned_unit;
	using bytes [[gnu::vector_size(eol_plain_vector_bytes)]] = char;
	constexpr auto units{eol_plain_vector_bytes / sizeof(Char)};
	constexpr auto unit_bits{sizeof(Char) == 4u ? 0x11111111u : sizeof(Char) == 2u ? 0x55555555u
																				   : ~0u};
	lanes needle{}, second{};
	needle += static_cast<unsigned_unit>(delimiter);
	if constexpr (Two)
	{
		second += static_cast<unsigned_unit>(other);
	}
	unsigned found{};
	for (unsigned i{}; i != 32u; i += units)
	{
		lanes value;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first + i, eol_plain_vector_bytes);
		auto const matches{[&] {
			if constexpr (Two)
			{
				return (value == needle) | (value == second);
			}
			else
			{
				return value == needle;
			}
		}()};
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
		auto const bits{static_cast<unsigned>(__builtin_ia32_pmovmskb256(__builtin_bit_cast(bytes, matches))) & unit_bits};
#else
		auto const bits{static_cast<unsigned>(__builtin_ia32_pmovmskb128(__builtin_bit_cast(bytes, matches))) & unit_bits};
#endif
		if (bits && (found || (bits & (bits - 1u))))
		{
			return false;
		}
		found |= bits;
	}
	return true;
#elif (defined(__aarch64__) || defined(__arm64__)) && defined(__ARM_NEON) &&  \
	((defined(__clang__) && FAST_IO_HAS_BUILTIN(__builtin_neon_vaddvq_u8)) || \
	 (!defined(__clang__) && FAST_IO_HAS_BUILTIN(__builtin_aarch64_reduc_plus_scal_v16qi_uu)))
	using unsigned_unit = ::std::make_unsigned_t<Char>;
	using lanes [[gnu::vector_size(16)]] = unsigned_unit;
	using bytes [[gnu::vector_size(16)]] = unsigned char;
	constexpr auto units{16u / sizeof(Char)};
	lanes needle{}, second{}, counts{};
	needle += static_cast<unsigned_unit>(delimiter);
	if constexpr (Two)
	{
		second += static_cast<unsigned_unit>(other);
	}
	for (unsigned i{}; i != 32u; i += units)
	{
		lanes value;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first + i, 16u);
		auto const matches{[&] {
			if constexpr (Two)
			{
				return (value == needle) | (value == second);
			}
			else
			{
				return value == needle;
			}
		}()};
		// Each true predicate is all ones, so subtracting it adds one hit.
		counts -= __builtin_bit_cast(lanes, matches);
	}
	// The count is at most thirty-two. Each lane has only one nonzero byte.
#if defined(__clang__)
	return __builtin_neon_vaddvq_u8(__builtin_bit_cast(bytes, counts)) <= 1u;
#else
	return __builtin_aarch64_reduc_plus_scal_v16qi_uu(__builtin_bit_cast(bytes, counts)) <= 1u;
#endif
#else
	bool found{};
	for (unsigned i{}; i != 32u; ++i)
	{
		auto const c{first[i]};
		if (c == delimiter || (Two && c == other))
		{
			if (found)
			{
				return false;
			}
			found = true;
		}
	}
	return true;
#endif
}

#if (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	defined(__AVX512BW__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpb512_mask) &&                  \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpw512_mask) && FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpd512_mask)
#define FAST_IO_DETAIL_EOL_AVX512_PREFIX

template <typename Unit>
using eol_vector512 [[gnu::vector_size(64)]] = Unit;

/** @brief Compares complete code units directly in the AVX-512 mask domain. */
template <typename Unit>
inline unsigned long long eol_wide_equal512(eol_vector512<Unit> value, eol_vector512<Unit> delimiter) noexcept
{
	if constexpr (sizeof(Unit) == 1u)
	{
		using bits = eol_vector512<char>;
		return __builtin_ia32_ucmpb512_mask(__builtin_bit_cast(bits, value),
											__builtin_bit_cast(bits, delimiter), 0, ~0ull);
	}
	else if constexpr (sizeof(Unit) == 2u)
	{
		using bits = eol_vector512<short>;
		return __builtin_ia32_ucmpw512_mask(__builtin_bit_cast(bits, value),
											__builtin_bit_cast(bits, delimiter), 0, ~0u);
	}
	else
	{
		using bits = eol_vector512<int>;
		return __builtin_ia32_ucmpd512_mask(__builtin_bit_cast(bits, value),
											__builtin_bit_cast(bits, delimiter), 0, 0xffffu);
	}
}
#endif

/**
 * @brief Copies complete SIMD groups before a matching code unit.
 * @details A single common bound proves each load and store. Full code-unit
 * comparisons prevent a byte inside a wide character from becoming a newline.
 * A mixed group remains uncommitted. When requested, the existing match
 * mask distinguishes a block with enough matches to enter the packed path.
 * For a two-delimiter predicate one CRLF pair alone is insufficient.
 */
template <bool Two, bool Probe = false, typename Char>
	requires eol_vector_plain_copy<Char>
inline bool eol_copy_plain_groups(Char const *&source_cursor, Char const *last, Char *&destination_cursor, Char *end,
								  Char delimiter, Char other = {}) noexcept
{
	bool packed{};
#if ((defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	 defined(__SSE2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)) ||                       \
	((defined(__aarch64__) || defined(__arm64__)) && defined(__ARM_NEON) && (defined(__GNUC__) || defined(__clang__)))
	// Keep cursors in local values so a character store cannot alias the bookkeeping.
	auto first{source_cursor};
	auto out{destination_cursor};
#if defined(FAST_IO_DETAIL_EOL_AVX512_PREFIX)
	// Wide loads amortize the mask test on long spans. The narrow loop below
	// still handles a short window or the prefix of a matching wide group.
	constexpr ::std::size_t wide_units{64u / sizeof(Char)};
	if (last - first >= 128 && end - out >= 128)
	{
		using wide_unit = ::std::make_unsigned_t<Char>;
		using wide_vector = eol_vector512<wide_unit>;
		wide_vector first_delimiter{}, second_delimiter{};
		first_delimiter += static_cast<wide_unit>(delimiter);
		if constexpr (Two)
		{
			second_delimiter += static_cast<wide_unit>(other);
		}
		auto const src{static_cast<::std::size_t>(last - first)};
		auto const dst{static_cast<::std::size_t>(end - out)};
		for (auto blocks{(src < dst ? src : dst) / wide_units}; blocks; --blocks)
		{
			wide_vector value;
			::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, 64u);
			auto matched{eol_wide_equal512<wide_unit>(value, first_delimiter)};
			if constexpr (Two)
			{
				matched |= eol_wide_equal512<wide_unit>(value, second_delimiter);
			}
			if (matched != 0u)
			{
				break;
			}
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), 64u);
			first += wide_units;
			out += wide_units;
		}
	}
#endif
	using unit = ::std::make_unsigned_t<Char>;
	using vector [[gnu::vector_size(eol_plain_vector_bytes)]] = unit;
	constexpr auto units{eol_plain_vector_bytes / sizeof(Char)};
	vector needle{}, second{};
	needle += static_cast<unit>(delimiter);
	if constexpr (Two)
	{
		second += static_cast<unit>(other);
	}
	auto const input{static_cast<::std::size_t>(last - first)};
	auto const output{static_cast<::std::size_t>(end - out)};
	for (auto count{(input < output ? input : output) / units}; count; --count)
	{
		vector source;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(source), first, eol_plain_vector_bytes);
		auto const matches{[&] {
			if constexpr (Two)
			{
				return (source == needle) | (source == second);
			}
			else
			{
				return source == needle;
			}
		}()};
#if (defined(__aarch64__) || defined(__arm64__)) && defined(__ARM_NEON)
		using u8 [[gnu::vector_size(16)]] = unsigned char;
#if defined(__clang__)
		bool const have_match{__builtin_neon_vmaxvq_u8(__builtin_bit_cast(u8, matches)) != 0u};
#else
		bool const have_match{__builtin_aarch64_reduc_umax_scal_v16qi_uu(__builtin_bit_cast(u8, matches)) != 0u};
#endif
#elif defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
		using bytes [[gnu::vector_size(eol_plain_vector_bytes)]] = char;
		auto const mask{static_cast<unsigned>(__builtin_ia32_pmovmskb256(__builtin_bit_cast(bytes, matches)))};
		bool const have_match{mask != 0u};

#else
		using bytes [[gnu::vector_size(eol_plain_vector_bytes)]] = char;
		auto const mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(__builtin_bit_cast(bytes, matches)))};
		bool const have_match{mask != 0u};
#endif
		if (have_match)
		{
#if (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && defined(__SSE2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)
			if constexpr (Probe)
			{
				constexpr auto one_bit_per_unit{sizeof(Char) == 1u ? ~0u : sizeof(Char) == 2u ? 0x55555555u
																							  : 0x11111111u};
				auto const hits{mask & one_bit_per_unit};
				auto const after_first{hits & (hits - 1u)};
				if constexpr (Two)
				{
					packed = (after_first & (after_first - 1u)) != 0u;
				}
				else
				{
					packed = after_first != 0u;
				}
			}
#endif
			break;
		}
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(source), eol_plain_vector_bytes);
		first += units;
		out += units;
	}
	source_cursor = first;
	destination_cursor = out;
#else
	(void)source_cursor;
	(void)last;
	(void)destination_cursor;
	(void)end;
	(void)delimiter;
	(void)other;
#endif
	return packed;
}
} // namespace fast_io::details

#if (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	defined(__SSE2__) && !defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)
#define FAST_IO_DETAIL_EOL_SSE2_UNPAIRED 1
namespace fast_io::details
{
#if !defined(__SSSE3__) && FAST_IO_HAS_BUILTIN(__builtin_shufflevector)
#define FAST_IO_DETAIL_EOL_SSE2_COMPACT 1

/**
 * @brief Collapses independently bounded pairs with at most one removed unit.
 * @details The low and high unit each contain an all-ones removal predicate or
 * zero. A deleted low unit takes the original high value and clears its old
 * slot. A deleted high unit simply clears its slot.
 */
template <unsigned Bits, typename Vector>
inline auto eol_compact_pairs_sse2(Vector values, Vector removed) noexcept
{
	constexpr auto low_mask{(1ull << Bits) - 1u};
	auto const removed_low{removed & low_mask};
	return (values & ~(removed | (removed_low << Bits))) | ((values >> Bits) & removed_low);
}

/** @brief Commits four independently compacted groups of two, three, or four bytes. */
template <typename Char, typename Groups>
inline void eol_store_compact_groups_sse2(Char *&out, Groups groups, unsigned removed) noexcept
{
	auto const group_size = [](unsigned mask) noexcept {
		if constexpr (sizeof(Char) == 1u)
		{
			return 4u - ((mask & 3u) != 0u) - ((mask & 12u) != 0u);
		}
		else
		{
			return mask ? 2u : 4u;
		}
	};
	auto *const bytes{reinterpret_cast<unsigned char *>(out)};
	auto const a{groups[0u]}, b{groups[1u]}, c{groups[2u]}, d{groups[3u]};
	auto const n0{group_size(removed & 15u)};
	auto const n1{group_size((removed >> 4u) & 15u)};
	auto const n2{group_size((removed >> 8u) & 15u)};
	auto const n3{group_size(removed >> 12u)};
	// The next group always has room to overwrite the current group's padding.
	::fast_io::freestanding::my_memcpy(bytes, __builtin_addressof(a), 4u);
	::fast_io::freestanding::my_memcpy(bytes + n0, __builtin_addressof(b), 4u);
	::fast_io::freestanding::my_memcpy(bytes + n0 + n1, __builtin_addressof(c), 4u);
	auto *const tail{bytes + n0 + n1 + n2};
	if (n3 == 4u)
	{
		::fast_io::freestanding::my_memcpy(tail, __builtin_addressof(d), 4u);
	}
	else
	{
		::fast_io::freestanding::my_memcpy(tail, __builtin_addressof(d), 2u);
		if constexpr (sizeof(Char) == 1u)
		{
			if (n3 == 3u)
			{
				tail[2u] = static_cast<unsigned char>(d >> 16u);
			}
		}
	}
	out += (n0 + n1 + n2 + n3) / sizeof(Char);
}

/**
 * @brief Packs one byte group using the nonadjacent-CRLF removal predicate.
 * @details Pair compaction leaves two independent groups inside each dword.
 * A shortened lower pair shifts the high pair down one byte. No group stores
 * past its final committed prefix once its neighbour's bytes are included.
 */
template <typename Char, typename Vector>
inline void eol_compact_byte_group_sse2(Char *&out, Vector mapped, Vector removed, unsigned mask) noexcept
{
	using words [[gnu::vector_size(16)]] = ::std::uint16_t;
	using dwords [[gnu::vector_size(16)]] = ::std::uint32_t;
	auto const pairs{__builtin_bit_cast(dwords, ::fast_io::details::eol_compact_pairs_sse2<8u>(
													__builtin_bit_cast(words, mapped), __builtin_bit_cast(words, removed)))};
	auto const lower_short{__builtin_bit_cast(dwords, (__builtin_bit_cast(dwords, removed) & 0xffffu) != 0u)};
	auto const high{pairs & 0xffff0000u};
	auto const combined{pairs ^ (((high >> 8u) ^ high) & lower_short)};
	::fast_io::details::eol_store_compact_groups_sse2(out, combined, mask);
}

/**
 * @brief Stores a byte vector with one LF removed using two exact eight-byte stores.
 * @details The low part is selected before the deletion and the shifted part
 * is selected after it. These stores overlap by one already correct byte.
 */
template <typename Char, typename Vector>
inline void eol_contract_single_sse2(Char *out, Vector source, unsigned mask) noexcept
{
	using words [[gnu::vector_size(16)]] = ::std::uint64_t;
	auto const value{__builtin_bit_cast(words, source)};
	auto const lane{static_cast<unsigned>(::std::countr_zero(mask))};
	auto low{value[0u]}, high{value[1u]};
	auto const cut{~::std::uint64_t{} << ((lane & 7u) * 8u)};
	if (lane < 8u)
	{
		auto const suffix{(low >> 8u) | (high << 56u)};
		low ^= (low ^ suffix) & cut;
		high >>= 8u;
	}
	else
	{
		high ^= (high ^ (high >> 8u)) & cut;
	}
	auto const tail{(high << 8u) | (low >> 56u)};
	::fast_io::freestanding::my_memcpy(out, __builtin_addressof(low), 8u);
	::fast_io::freestanding::my_memcpy(out + 7u, __builtin_addressof(tail), 8u);
}

/**
 * @brief Converts a bounded fixed-CRLF byte window on SSE2.
 * @details An isolated CR is preserved. The last CR of a group may consume
 * one additional LF from the same input window. If that CR is terminal in
 * the supplied window, the scalar caller retains it until the next step.
 */
template <::fast_io::transcoders::eol_scheme To, typename Char>
	requires(sizeof(Char) == 1u)
[[gnu::noinline]] inline void eol_contract_fixed_sse2(Char const *&source, Char const *last,
													  Char *&destination, Char *end) noexcept
{
	using enum ::fast_io::transcoders::eol_scheme;
	using bytes [[gnu::vector_size(16)]] = char;
	constexpr auto cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	constexpr bytes crs{bytes{} + static_cast<char>(cr_char)};
	constexpr bytes lfs{bytes{} + static_cast<char>(lf_char)};
	constexpr bytes delta{bytes{} + static_cast<char>(cr_char ^ lf_char)};
	auto first{source};
	auto out{destination};
	while (last - first >= 16 && end - out >= 16)
	{
		bytes value;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, 16u);
		auto const is_cr{__builtin_bit_cast(bytes, value == crs)};
		auto const after{first + 16u};
		auto const cr_mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(is_cr))};
		if (cr_mask == 0u)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), 16u);
			first = after;
			out += 16u;
			continue;
		}

		bool edge_pair{};
		if ((cr_mask & 0x8000u) != 0u)
		{
			if (after == last)
			{
				break;
			}
			edge_pair = *after == lf_char;
		}
		auto const is_lf{__builtin_bit_cast(bytes, value == lfs)};
		auto const preceding_cr{__builtin_shufflevector(bytes{}, is_cr,
														0, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30)};
		auto const removed{is_lf & preceding_cr};
		auto const mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(removed))};
		if constexpr (To == lf)
		{
			auto const edge{bytes{} + static_cast<char>(-static_cast<int>(edge_pair))};
			auto const following_lf{__builtin_shufflevector(is_lf, edge,
															1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16)};
			value ^= is_cr & following_lf & delta;
		}
		if (mask == 0u)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), 16u);
			out += 16u;
		}
		else if ((mask & (mask - 1u)) == 0u)
		{
			::fast_io::details::eol_contract_single_sse2(out, value, mask);
			out += 15u;
		}
		else
		{
			::fast_io::details::eol_compact_byte_group_sse2(out, value, removed, mask);
		}
		first = after + static_cast<unsigned>(edge_pair);
	}
	source = first;
	destination = out;
}

/**
 * @brief Compacts a bounded mixed-newline window with SSE2 operations.
 * @details Only the LF of CRLF drops out. Two adjacent code units therefore
 * cannot both be discarded. A first pass compacts pairs in their vector lanes.
 * Byte input merges two pairs per dword before a bounded store. The final CR
 * predicate is carried across physical lanes and resolved at the window edge.
 */
template <::fast_io::transcoders::eol_scheme To, typename Char>
	requires(sizeof(Char) == 1u || sizeof(Char) == 2u)
[[gnu::noinline]] inline void eol_compact_mixed_sse2(Char const *&source, Char const *last,
													 Char *&destination, Char *end, bool &after_cr) noexcept
{
	using enum ::fast_io::transcoders::eol_scheme;
	using unit = ::std::make_unsigned_t<Char>;
	using lanes [[gnu::vector_size(16)]] = unit;
	using signed_bytes [[gnu::vector_size(16)]] = char;
	using dwords [[gnu::vector_size(16)]] = ::std::uint32_t;
	constexpr ::std::ptrdiff_t width{16u / sizeof(Char)};
	constexpr auto cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	constexpr lanes crs{lanes{} + static_cast<unit>(cr_char)};
	constexpr lanes lfs{lanes{} + static_cast<unit>(lf_char)};
	constexpr lanes delta{lanes{} + static_cast<unit>(cr_char ^ lf_char)};
	auto first{source};
	auto out{destination};
	lanes previous_cr{};
	while (last - first >= width && end - out >= width)
	{
		lanes value;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, 16u);
		auto const cm{__builtin_bit_cast(lanes, value == crs)};
		auto const lm{__builtin_bit_cast(lanes, value == lfs)};
		auto const left = []<::std::size_t... I>(lanes prior, lanes current, ::std::index_sequence<I...>) noexcept {
			return __builtin_shufflevector(prior, current, (width + I - 1u)...);
		}(previous_cr, cm, ::std::make_index_sequence<width>{});
		previous_cr = cm;
		auto const removed{lm & left};
		auto const mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(__builtin_bit_cast(signed_bytes, removed)))};
		auto const mapped{value ^ ((To == lf ? cm : lm) & delta)};
		first += width;
		if (mask == 0u)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(mapped), 16u);
			out += width;
		}
		else if constexpr (sizeof(Char) == 1u)
		{
			::fast_io::details::eol_compact_byte_group_sse2(out, mapped, removed, mask);
		}
		else
		{
			auto const pairs{::fast_io::details::eol_compact_pairs_sse2<16u>(
				__builtin_bit_cast(dwords, mapped), __builtin_bit_cast(dwords, removed))};
			::fast_io::details::eol_store_compact_groups_sse2(out, pairs, mask);
		}
	}

	if (previous_cr[width - 1u] != 0u)
	{
		if (first == last)
		{
			after_cr = true;
		}
		else if (*first == lf_char)
		{
			++first;
		}
	}
	source = first;
	destination = out;
}

#endif

/**
 * @brief Maps complete short groups without an internal CRLF pair.
 * @details Full-width comparisons detect all pairs. The first group containing
 * a pair remains uncommitted for the ordinary bounded loop. A trailing CR
 * resolves an independent LF at the input edge before another group is loaded.
 */
template <::fast_io::transcoders::eol_scheme To, typename Char>
	requires(sizeof(Char) == 1u || sizeof(Char) == 2u || sizeof(Char) == 4u)
inline void eol_map_unpaired_groups(Char const *&source, Char const *last,
									Char *&destination, Char *end, bool &after_cr) noexcept
{
	using enum ::fast_io::transcoders::eol_scheme;
	using unit = ::std::make_unsigned_t<Char>;
	using vector [[gnu::vector_size(16)]] = unit;
	using bytes [[gnu::vector_size(16)]] = char;
	constexpr auto width{16u / sizeof(Char)};
	constexpr auto cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	constexpr vector crs{vector{} + static_cast<unit>(cr_char)};
	constexpr vector lfs{vector{} + static_cast<unit>(lf_char)};
	constexpr vector delta{vector{} + static_cast<unit>(cr_char ^ lf_char)};
	auto first{source};
	auto out{destination};
	while (last - first >= static_cast<::std::ptrdiff_t>(width) &&
		   end - out >= static_cast<::std::ptrdiff_t>(width))
	{
		vector value;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, 16u);
		auto const is_cr{__builtin_bit_cast(vector, value == crs)};
		auto const cb{static_cast<unsigned>(__builtin_ia32_pmovmskb128(__builtin_bit_cast(bytes, is_cr)))};
		if (cb != 0u)
		{
			auto const is_lf{__builtin_bit_cast(vector, value == lfs)};
			auto const lb{static_cast<unsigned>(__builtin_ia32_pmovmskb128(__builtin_bit_cast(bytes, is_lf)))};
			if ((lb & (cb << sizeof(Char))) != 0u)
			{
				break;
			}
			value ^= delta & (To == lf ? is_cr : is_lf);
		}
		else if constexpr (To == cr)
		{
			value ^= delta & __builtin_bit_cast(vector, value == lfs);
		}
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), 16u);
		first += width;
		out += width;
		if ((cb & 0x8000u) != 0u)
		{
			if (first == last)
			{
				after_cr = true;
			}
			else if (*first == lf_char)
			{
				++first;
			}
		}
	}
	source = first;
	destination = out;
}
} // namespace fast_io::details
#endif

#if (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	defined(__SSSE3__) && FAST_IO_HAS_BUILTIN(__builtin_shufflevector) &&                          \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_pshufb128) &&                                               \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)
#define FAST_IO_DETAIL_EOL_PACKED_BYTES 1

#if defined(__x86_64__) && defined(__AVX2__) && defined(__BMI2__) &&                                    \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_pshufb256) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256) && \
	(FAST_IO_HAS_BUILTIN(__builtin_elementwise_pdep) || FAST_IO_HAS_BUILTIN(__builtin_ia32_pdep_si))
#define FAST_IO_DETAIL_EOL_PACKED_EXPANSION 1
#endif

#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_movmskps256) && \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_permvarsi256) && FAST_IO_HAS_BUILTIN(__builtin_ia32_maskstored256)
#define FAST_IO_DETAIL_EOL_DWORDS 1
#endif

#if defined(__AVX512VBMI2__) && defined(__AVX512VL__) && defined(__POPCNT__) &&              \
	((defined(__clang__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_compressstoreqi128_mask) &&   \
	  FAST_IO_HAS_BUILTIN(__builtin_ia32_compressstoreqi256_mask)) ||                        \
	 (!defined(__clang__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_compressstoreuqi128_mask) && \
	  FAST_IO_HAS_BUILTIN(__builtin_ia32_compressstoreuqi256_mask)))
#define FAST_IO_DETAIL_EOL_NATIVE_COMPRESS 1
#endif

namespace fast_io::details
{
using eol_shuffle_vector [[gnu::vector_size(16)]] = char;
using eol_shuffle_words [[gnu::vector_size(16)]] = ::std::uint64_t;

inline constexpr auto eol_contract_shuffles = [] {
	struct table_type
	{
		::std::uint64_t value[256]{};
	} table;
	for (unsigned mask{}; mask != 256; ++mask)
	{
		unsigned lane{};
		auto control{0x8080808080808080ull};
		for (unsigned i{}; i != 8; ++i)
		{
			if ((mask & (1u << i)) == 0u)
			{
				control ^= (0x80ull | i) << (lane * 8u);
				++lane;
			}
		}
		// PSHUFB ignores bits 4 through 6. Each used row retains at least
		// four bytes. Store the number of retained bytes minus one there.
		table.value[mask] = control | (((static_cast<::std::uint64_t>(lane) - 1u) & 7u) << 4u);
	}
	return table;
}();

inline void eol_store_word_prefix(void *output, ::std::uint64_t word, unsigned count) noexcept
{
	// On x86 four through eight low bytes are live. A pair of four-byte
	// stores covers the live prefix exactly without touching the suffix.
	auto out{static_cast<unsigned char *>(output)};
	if (count == 8u)
	{
		::fast_io::freestanding::my_memcpy(out, &word, 8u);
	}
	else
	{
		unsigned offset{count - 4u};
		auto const tail{word >> (offset * 8u)};
		::fast_io::freestanding::my_memcpy(out, &word, 4u);
		::fast_io::freestanding::my_memcpy(out + offset, &tail, 4u);
	}
}

/** @brief Broadcasts one byte to the shuffle indices' vector domain. */
inline eol_shuffle_vector eol_splat_byte(char ch) noexcept
{
	eol_shuffle_vector lanes{};
	return lanes + ch;
}

/**
 * @brief Selects four source bytes and their optional suffix units from eight interleaved bytes.
 * @details Every input code unit is kept. The unused selector bits already encode the
 * number of retained bytes, allowing four independently bounded groups to share one table.
 */
template <::std::size_t UnitBytes>
inline constexpr auto eol_expand_selector = [] {
	struct table_type
	{
		::std::uint_least64_t entries[16];
	} table{};
	for (unsigned mask{}; mask != 16u; ++mask)
	{
		unsigned discarded{};
		for (unsigned lane{}; lane != 4u / UnitBytes; ++lane)
		{
			if ((mask & (1u << (lane * UnitBytes))) == 0u)
			{
				discarded |= ((1u << UnitBytes) - 1u) << ((2u * lane + 1u) * UnitBytes);
			}
		}
		table.entries[mask] = eol_contract_shuffles.value[discarded];
	}
	return table;
}();

/** @brief Inserts exactly one CRLF suffix byte with one shuffle and two exact stores. */
template <typename Char>
inline void eol_expand_one(eol_shuffle_vector values, eol_shuffle_vector lfs, unsigned extra, Char *out) noexcept
{
	constexpr eol_shuffle_vector indices{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
	auto const lane{static_cast<unsigned>(::std::countr_zero(extra))};
	auto const inserted{eol_splat_byte(static_cast<char>(lane + 1u))};
	// The shuffle duplicates the CR. A single exact byte store replaces the
	// duplicate after both pieces of the seventeen-byte result are present.
	auto const control{indices + __builtin_bit_cast(eol_shuffle_vector, inserted <= indices)};
	auto const shuffled{__builtin_ia32_pshufb128(values, control)};
	::fast_io::freestanding::my_memcpy(out, __builtin_addressof(shuffled), 16u);
	out[16] = static_cast<Char>(values[15]);
	out[lane + 1u] = static_cast<Char>(lfs[0]);
}

#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
inline unsigned eol_deposit(unsigned bits, unsigned mask) noexcept
{
#if FAST_IO_HAS_BUILTIN(__builtin_elementwise_pdep)
	return __builtin_elementwise_pdep(bits, mask);
#else
	return __builtin_ia32_pdep_si(bits, mask);
#endif
}

using eol_pack_bytes32 [[gnu::vector_size(32)]] = char;

/**
 * @brief Compacts four bounded groups of eight bytes in source order.
 * @details Each group retains at least four bytes. The first three
 * eight-byte stores stay within their own and their successor's combined
 * committed prefix. The last store writes only the live tail.
 */
template <typename Char>
	requires(sizeof(Char) == 1u)
inline void eol_pack_block32(eol_pack_bytes32 source, unsigned suppressed, Char *&out) noexcept
{
#if defined(FAST_IO_DETAIL_EOL_NATIVE_COMPRESS)
	auto *output{reinterpret_cast<eol_pack_bytes32 *>(out)};
#if defined(__clang__)
	__builtin_ia32_compressstoreqi256_mask(output, source, ~suppressed);
#else
	__builtin_ia32_compressstoreuqi256_mask(output, source, ~suppressed);
#endif
	out += 32u - static_cast<unsigned>(::std::popcount(suppressed));
#else
	using words [[gnu::vector_size(32)]] = ::std::uint64_t;
	constexpr auto high_half{0x0808080808080808ull};
	words control{eol_contract_shuffles.value[suppressed & 255u],
				  eol_contract_shuffles.value[(suppressed >> 8u) & 255u] | high_half,
				  eol_contract_shuffles.value[(suppressed >> 16u) & 255u],
				  eol_contract_shuffles.value[suppressed >> 24u] | high_half};
	auto const packed{__builtin_bit_cast(words, __builtin_ia32_pshufb256(source, __builtin_bit_cast(eol_pack_bytes32, control)))};
	// Each successor supplies at least four bytes. An eight-byte store for
	// each of the first three groups therefore stays inside the final committed
	// prefix. The following group replaces every overlapping byte in order.
	unsigned const n0{static_cast<unsigned>((control[0] >> 4u) & 7u) + 1u};
	unsigned const n1{static_cast<unsigned>((control[1] >> 4u) & 7u) + 1u};
	unsigned const n2{static_cast<unsigned>((control[2] >> 4u) & 7u) + 1u};
	unsigned const n3{static_cast<unsigned>((control[3] >> 4u) & 7u) + 1u};
	auto const w0{packed[0]}, w1{packed[1]}, w2{packed[2]};
	::fast_io::freestanding::my_memcpy(out, __builtin_addressof(w0), 8u);
	::fast_io::freestanding::my_memcpy(out + n0, __builtin_addressof(w1), 8u);
	::fast_io::freestanding::my_memcpy(out + n0 + n1, __builtin_addressof(w2), 8u);
	out += n0 + n1 + n2;
	eol_store_word_prefix(out, packed[3], n3);
	out += n3;
#endif
}

/** @brief Inserts an LF after each selected lane of a bounded sixteen-byte block.
 * @details Every low input byte is kept. The mask supplies only extra high bytes,
 * so each four-input group commits between four and eight bytes. A caller has
 * bounded the complete block by its worst-case expansion.
 */
template <bool Mixed = false, typename Char>
inline void eol_expand_block(eol_shuffle_vector first_of_pair, eol_shuffle_vector lfs,
							 unsigned extras, Char *&out) noexcept
{
	auto const pairs{__builtin_shufflevector(first_of_pair, lfs,
											 0, 16, 1, 17, 2, 18, 3, 19, 4, 20, 5, 21, 6, 22, 7, 23, 8, 24, 9, 25, 10, 26, 11, 27, 12, 28, 13, 29, 14, 30, 15, 31)};
	if (extras == 0xffffu)
	{
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(pairs), 32u);
		out += 32;
		return;
	}
#if !defined(FAST_IO_DETAIL_EOL_NATIVE_COMPRESS)
	if (::std::has_single_bit(extras))
	{
		eol_expand_one(first_of_pair, lfs, extras, out);
		out += 17;
		return;
	}
#endif
#if defined(FAST_IO_DETAIL_EOL_NATIVE_COMPRESS)
	::fast_io::details::eol_pack_block32(pairs, eol_deposit(extras, 0xaaaaaaaau) ^ 0xaaaaaaaau, out);
#else
	if constexpr (!Mixed)
	{
		::fast_io::details::eol_pack_block32(pairs, eol_deposit(extras, 0xaaaaaaaau) ^ 0xaaaaaaaau, out);
	}
	else
	{
		// Each bit selects the odd lane of its interleaved pair. Four input bits
		// therefore index an eight-byte selector directly, without depositing bits.
		using words [[gnu::vector_size(32)]] = ::std::uint64_t;
		constexpr auto &table{eol_expand_selector<1u>.entries};
		constexpr ::std::uint64_t upper{0x0808080808080808ull};
		words const control{table[extras & 15u], table[(extras >> 4u) & 15u] | upper,
							table[(extras >> 8u) & 15u], table[extras >> 12u] | upper};
		auto const value{__builtin_bit_cast(words, __builtin_ia32_pshufb256(
													   pairs, __builtin_bit_cast(eol_pack_bytes32, control)))};
		// Independent prefix counts leave all store addresses ready at once.
		unsigned const offset1{4u + static_cast<unsigned>(::std::popcount(extras & 15u))};
		unsigned const offset2{8u + static_cast<unsigned>(::std::popcount(extras & 255u))};
		unsigned const offset3{12u + static_cast<unsigned>(::std::popcount(extras & 4095u))};
		unsigned const n3{4u + static_cast<unsigned>(::std::popcount(extras >> 12u))};
		auto const w0{value[0u]}, w1{value[1u]}, w2{value[2u]};
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(w0), 8u);
		::fast_io::freestanding::my_memcpy(out + offset1, __builtin_addressof(w1), 8u);
		::fast_io::freestanding::my_memcpy(out + offset2, __builtin_addressof(w2), 8u);
		eol_store_word_prefix(out + offset3, value[3u], n3);
		out += offset3 + n3;
	}
#endif
}

#endif

/** @brief Interleaves one half of the input with one candidate suffix per code unit. */
template <::std::size_t Half, typename Unit, typename Vector, ::std::size_t... I>
inline auto eol_interleave_suffix(Vector values, Vector suffixes, ::std::index_sequence<I...>) noexcept
{
	constexpr auto units{sizeof(Vector) / sizeof(Unit)};
	return __builtin_shufflevector(values, suffixes, (Half * (units / 2u) + I / 2u + I % 2u * units)...);
}

/**
 * @brief Stores a complete expanded vector using two shuffles and an exact suffix.
 * @details Each eight-byte candidate group retains at least four bytes. Each of the
 * first three overlapping eight-byte stores stays within the committed prefix
 * of that group and its successor. The successor overwrites all padding.
 */
template <typename Char, typename Vector>
inline void eol_expand_shuffle_store(Vector values, Vector suffixes, unsigned extras, Char *&out) noexcept
{
	using unit = ::std::make_unsigned_t<Char>;
	constexpr auto width{16u / sizeof(Char)};
	using indices = ::std::make_index_sequence<width>;
	auto const lo{eol_interleave_suffix<0u, unit>(values, suffixes, indices{})};
	auto const hi{eol_interleave_suffix<1u, unit>(values, suffixes, indices{})};
	if (extras == 0xffffu)
	{
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(lo), 16u);
		::fast_io::freestanding::my_memcpy(out + width, __builtin_addressof(hi), 16u);
		out += 2u * width;
		return;
	}
	constexpr auto &entries{eol_expand_selector<sizeof(Char)>.entries};
	constexpr auto upper{0x0808080808080808ull};
	auto const c0{entries[extras & 15u]};
	auto const c1{entries[(extras >> 4u) & 15u]};
	auto const c2{entries[(extras >> 8u) & 15u]};
	auto const c3{entries[extras >> 12u]};
	auto const low_control{__builtin_bit_cast(eol_shuffle_vector, eol_shuffle_words{c0, c1 | upper})};
	auto const high_control{__builtin_bit_cast(eol_shuffle_vector, eol_shuffle_words{c2, c3 | upper})};
	auto const low{__builtin_bit_cast(eol_shuffle_words,
									  __builtin_ia32_pshufb128(__builtin_bit_cast(eol_shuffle_vector, lo), low_control))};
	auto const high{__builtin_bit_cast(eol_shuffle_words,
									   __builtin_ia32_pshufb128(__builtin_bit_cast(eol_shuffle_vector, hi), high_control))};
	auto const n0{static_cast<unsigned>((c0 >> 4u) & 7u) + 1u};
	auto const n1{static_cast<unsigned>((c1 >> 4u) & 7u) + 1u};
	auto const n2{static_cast<unsigned>((c2 >> 4u) & 7u) + 1u};
	auto const n3{static_cast<unsigned>((c3 >> 4u) & 7u) + 1u};
	auto const low_tail{low[1u]}, high_head{high[0u]};
	auto *const bytes{reinterpret_cast<unsigned char *>(out)};
	::fast_io::freestanding::my_memcpy(bytes, __builtin_addressof(low), 8u);
	::fast_io::freestanding::my_memcpy(bytes + n0, __builtin_addressof(low_tail), 8u);
	::fast_io::freestanding::my_memcpy(bytes + n0 + n1, __builtin_addressof(high_head), 8u);
	eol_store_word_prefix(bytes + n0 + n1 + n2, high[1u], n3);
	out += (n0 + n1 + n2 + n3) / sizeof(Char);
}

/**
 * @brief Expands admitted SSSE3 groups into CRLF with one comparison per delimiter.
 * @details One complete group requires room for two output groups. The packed
 * store publishes only the actual prefix. A mixed terminal CR publishes CRLF
 * and records whether a future window may begin with its redundant LF.
 */
template <::fast_io::transcoders::eol_scheme From, typename Char>
	requires(sizeof(Char) == 1u || sizeof(Char) == 2u)
[[gnu::noinline]] inline void eol_expand_shuffle_run(Char const *&source, Char const *last,
													 Char *&destination, Char *end, bool &after_cr) noexcept
{
	using enum ::fast_io::transcoders::eol_scheme;
	using unit = ::std::make_unsigned_t<Char>;
	using lanes [[gnu::vector_size(16)]] = unit;
	constexpr ::std::ptrdiff_t width{16u / sizeof(Char)};
	constexpr auto cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	constexpr lanes crs{lanes{} + static_cast<unit>(cr_char)};
	constexpr lanes lfs{lanes{} + static_cast<unit>(lf_char)};
	constexpr lanes delta{lanes{} + static_cast<unit>(cr_char ^ lf_char)};
	auto first{source};
	auto out{destination};
	auto mask = [](lanes predicate) noexcept {
		return static_cast<unsigned>(__builtin_ia32_pmovmskb128(__builtin_bit_cast(eol_shuffle_vector, predicate)));
	};
	while (last - first >= width && end - out >= 2 * width)
	{
		lanes value;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, 16u);
		unsigned extras{};
		bool trailing_cr{};
		if constexpr (From == mixed)
		{
			auto const cm{__builtin_bit_cast(lanes, value == crs)};
			auto const lm{__builtin_bit_cast(lanes, value == lfs)};
			auto const cb{mask(cm)}, lb{mask(lm)};
			auto const leading{lb & ~(cb << sizeof(Char))};
			auto const trailing{cb & ~(lb >> sizeof(Char))};
			extras = leading | trailing;
			trailing_cr = (cb & 0x8000u) != 0u;
			// Reconstruct the native lane predicate for isolated LF.
			auto const previous = []<::std::size_t... I>(lanes predicates, ::std::index_sequence<I...>) noexcept {
				return __builtin_shufflevector(lanes{}, predicates, (I == 0u ? 0u : width + I - 1u)...);
			}(cm, ::std::make_index_sequence<width>{});
			value ^= delta & lm & ~previous;
		}
		else
		{
			auto const selected{__builtin_bit_cast(lanes, value == (From == lf ? lfs : crs))};
			extras = mask(selected);
			if constexpr (From == lf)
			{
				value ^= delta & selected;
			}
		}
		first += width;
		if (extras == 0u)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), 16u);
			out += width;
		}
		else
		{
			::fast_io::details::eol_expand_shuffle_store(value, lfs, extras, out);
		}
		if constexpr (From == mixed)
		{
			// Resolution on the right edge is part of the same logical input token.
			if (trailing_cr)
			{
				if (first == last)
				{
					after_cr = true;
				}
				else if (*first == lf_char)
				{
					++first;
				}
			}
		}
	}
	source = first;
	destination = out;
}

/**
 * @brief Expands byte groups in one traversal on targets with SSSE3.
 * @details A plain vector requires 16 output bytes, one isolated newline
 * requires 17, and a general changed group needs up to 32. Groups that
 * cannot meet their bound are left to the scalar split-pair state.
 */
template <::fast_io::transcoders::eol_scheme From, typename Char>
	requires(sizeof(Char) == 1u)
[[gnu::noinline]] inline void eol_expand_legacy_bytes(Char const *&source, Char const *last, Char *&destination, Char *end) noexcept
{
	using enum ::fast_io::transcoders::eol_scheme;
	constexpr Char lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	constexpr Char cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf_lanes{eol_shuffle_vector{} + static_cast<char>(lf_char)};
	constexpr auto needle{eol_shuffle_vector{} + static_cast<char>(From == lf ? lf_char : cr_char)};
	constexpr auto delta{eol_shuffle_vector{} + static_cast<char>(lf_char ^ cr_char)};
	auto first{source};
	auto out{destination};
	while (last - first >= 16 && end - out >= 16)
	{
		eol_shuffle_vector value;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, 16u);
		auto const selected{__builtin_bit_cast(eol_shuffle_vector, value == needle)};
		auto const mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(selected))};
		if (mask == 0u)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), 16u);
			out += 16;
		}
		else if (mask == 0xffffu)
		{
			// The admitted low half has eight identical units. Continue the run
			// with the shared packed stores, including split-capacity windows.
			constexpr auto delimiter{From == lf ? lf_char : cr_char};
			::fast_io::details::eol_expand_uniform_prefix(first, last, out, end, delimiter);
			continue;
		}
		else
		{
			auto const mapped{From == lf ? value ^ (delta & selected) : value};
			if ((mask & (mask - 1u)) == 0u)
			{
				if (end - out < 17)
				{
					break;
				}
				eol_expand_one(mapped, lf_lanes, mask, out);
				out += 17;
			}
			else
			{
				if (end - out < 32)
				{
					break;
				}
				eol_expand_shuffle_store(mapped, lf_lanes, mask, out);
			}
		}
		first += 16;
	}
	source = first;
	destination = out;
}

/** @brief Removes one byte, leaving the remaining fifteen bytes in source order. */
template <typename Char>
inline void eol_contract_one(eol_shuffle_vector values, unsigned removed, Char *out) noexcept
{
	constexpr eol_shuffle_vector indices{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
	auto const position{static_cast<char>(::std::countr_zero(removed))};
	auto const control{indices - __builtin_bit_cast(eol_shuffle_vector, eol_splat_byte(position) <= indices)};
	auto const compact{__builtin_ia32_pshufb128(values, control)};
	auto const tail{__builtin_shufflevector(compact, compact, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0, 0, 0, 0, 0, 0, 0)};
	::fast_io::freestanding::my_memcpy(out, __builtin_addressof(compact), 8u);
	::fast_io::freestanding::my_memcpy(out + 7, __builtin_addressof(tail), 8u);
}

/** @brief Keeps the selected bytes of one block in source order.
 * @details Within each eight-byte group at most half the lanes can be removed
 * by disjoint CRLF pairs. Every fixed-width store stays within the two groups'
 * combined committed prefix, including when one group has exactly four bytes.
 */
#if (defined(__clang__) && defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)) || (!defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION) && !defined(__POPCNT__))
template <bool SinglePair = true, typename Char>
#else
template <typename Char>
#endif
inline void eol_contract_block(eol_shuffle_vector source, unsigned removed, Char *&out) noexcept
{
#if defined(FAST_IO_DETAIL_EOL_NATIVE_COMPRESS)
	// Each discarded lane is the LF of a CRLF pair. Hardware compaction
	// keeps the other lanes in their original order and commits them exactly.
	auto *output{reinterpret_cast<eol_shuffle_vector *>(out)};
	auto const keep{static_cast<unsigned short>(~removed)};
#if defined(__clang__)
	__builtin_ia32_compressstoreqi128_mask(output, source, keep);
#else
	__builtin_ia32_compressstoreuqi128_mask(output, source, keep);
#endif
	out += 16u - static_cast<unsigned>(::std::popcount(removed));
#else
#if (defined(__clang__) && defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)) || (!defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION) && !defined(__POPCNT__))
	if constexpr (SinglePair)
#endif
		if (::std::has_single_bit(removed))
		{
			eol_contract_one(source, removed, out);
			out += 15;
			return;
		}
	constexpr auto high_half{0x0808080808080808ull};
	auto const low_control{eol_contract_shuffles.value[removed & 255u]};
	auto const high_control{eol_contract_shuffles.value[removed >> 8u] | high_half};
	eol_shuffle_words const control{low_control, high_control};
	auto const packed{__builtin_bit_cast(eol_shuffle_words,
										 __builtin_ia32_pshufb128(source, __builtin_bit_cast(eol_shuffle_vector, control)))};
	auto const low_count{static_cast<unsigned>((low_control >> 4u) & 7u) + 1u};
	auto const high_count{static_cast<unsigned>((high_control >> 4u) & 7u) + 1u};
	::fast_io::freestanding::my_memcpy(out, __builtin_addressof(packed), 8u);
	eol_store_word_prefix(out + low_count, packed[1], high_count);
	out += low_count + high_count;
#endif
}

#if !defined(FAST_IO_DETAIL_EOL_DWORDS)
/**
 * @brief Compacts a mixed four-lane dword block with one byte shuffle.
 * @details An LF can follow either the preceding block's last CR or an earlier
 * CR inside this block. Removed lanes cannot be adjacent, so two, three, or four
 * dwords remain. The carry is resolved against the next input when leaving
 * the SIMD loop, even if the destination has no room for another vector.
 */
template <::fast_io::transcoders::eol_scheme To, typename Char>
	requires(sizeof(Char) == 4u)
inline void eol_contract_mixed_four_dwords(Char const *&source, Char const *last,
										   Char *&destination, Char *end, bool &after_cr) noexcept
{
	using enum ::fast_io::transcoders::eol_scheme;
	using unit = ::std::make_unsigned_t<Char>;
	using lanes [[gnu::vector_size(16)]] = unit;
	using mask_lanes [[gnu::vector_size(16)]] = float;
	constexpr auto selectors{[] {
		struct row_type
		{
			char bytes[16];
		};
		struct table_type
		{
			row_type rows[16]{};
		} table;
		for (unsigned key{}; key != 16u; ++key)
		{
			unsigned offset{};
			for (unsigned i{}; i != 4u; ++i)
			{
				if ((key & (1u << i)) != 0u)
				{
					continue;
				}
				for (unsigned byte{}; byte != 4u; ++byte)
				{
					table.rows[key].bytes[offset++] = static_cast<char>(4u * i + byte);
				}
			}
		}
		return table;
	}()};
	constexpr Char cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr Char lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	lanes const crs{lanes{} + static_cast<unit>(cr_char)};
	lanes const lfs{lanes{} + static_cast<unit>(lf_char)};
	lanes const delta{lanes{} + static_cast<unit>(cr_char ^ lf_char)};
	constexpr auto mask = [](lanes predicate) noexcept {
		return static_cast<unsigned>(__builtin_ia32_movmskps(__builtin_bit_cast(mask_lanes, predicate)));
	};

	auto first{source};
	auto out{destination};
	unsigned previous_cr{};
	while (last - first >= 4 && end - out >= 4)
	{
		lanes value;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, 16u);
		auto const is_cr{__builtin_bit_cast(lanes, value == crs)};
		auto const cr_bits{mask(is_cr)};
		first += 4;
		if ((cr_bits | previous_cr) == 0u)
		{
			if constexpr (To == cr)
			{
				value ^= delta & __builtin_bit_cast(lanes, value == lfs);
			}
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), 16u);
			out += 4;
			continue;
		}
		auto const is_lf{__builtin_bit_cast(lanes, value == lfs)};
		auto const lf_bits{mask(is_lf)};
		auto const removed{lf_bits & ((cr_bits << 1u) | previous_cr)};
		previous_cr = cr_bits >> 3u;
		auto const mapped{value ^ (delta & (To == lf ? is_cr : is_lf))};
		if (removed == 0u)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(mapped), 16u);
			out += 4;
		}
		else if ((cr_bits | lf_bits) == 15u)
		{
			// All kept lanes have the same value. No selector load or shuffle is needed.
			constexpr auto newline{To == lf ? lf_char : cr_char};
			constexpr Char pair[]{newline, newline};
			::fast_io::freestanding::my_memcpy(out, pair, 8u);
			out += 2;
			if ((removed & (removed - 1u)) == 0u)
			{
				*out++ = newline;
			}
		}
		else
		{
			auto const indices{__builtin_bit_cast(eol_shuffle_vector, selectors.rows[removed])};
			auto const packed{__builtin_ia32_pshufb128(__builtin_bit_cast(eol_shuffle_vector, mapped), indices)};
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(packed), 8u);
			out += 2;
			// One discarded LF leaves three dwords. Two leave only the stored pair.
			if ((removed & (removed - 1u)) == 0u)
			{
				auto const tail{__builtin_bit_cast(lanes, packed)[2]};
				::fast_io::freestanding::my_memcpy(out, __builtin_addressof(tail), 4u);
				++out;
			}
		}
	}
	if (previous_cr != 0u)
	{
		if (first == last)
		{
			after_cr = true;
		}
		else if (*first == lf_char)
		{
			++first;
		}
	}
	source = first;
	destination = out;
}
#endif

/**
 * @brief Contracts mixed or fixed CRLF groups after a bounded density check.
 * @details In an untouched run, one count bounds the corresponding full loads
 * and stores. Consuming an LF beyond the group invalidates that input bound.
 * Contraction within the group only frees output capacity. Each suppressed
 * code unit contributes all of its adjacent byte bits, and adjacent units
 * cannot be suppressed. With one or two bytes per unit, every
 * eight-byte packing group therefore retains at least four bytes.
 * Fixed CRLF preserves an unmatched CR. A terminal CR is left for the
 * caller's scalar state because its replacement depends on the next window.
 */
template <::fast_io::transcoders::eol_scheme To,
		  ::fast_io::transcoders::eol_scheme From = ::fast_io::transcoders::eol_scheme::mixed, typename Char>
	requires((From == ::fast_io::transcoders::eol_scheme::mixed && sizeof(Char) == 1u) || sizeof(Char) == 2u)
inline void eol_contract_run(
	Char const *&source_cursor, Char const *last, Char *&destination_cursor, Char *end, bool &after_cr) noexcept
{
	using enum ::fast_io::transcoders::eol_scheme;
	using unit = ::std::make_unsigned_t<Char>;
	constexpr ::std::size_t span{
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
		32u
#else
		16u
#endif
	};
	using words [[gnu::vector_size(span)]] = unit;
	using bytes [[gnu::vector_size(span)]] = char;
	constexpr auto width{static_cast<::std::ptrdiff_t>(span / sizeof(Char))};
	constexpr Char cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr Char lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	words crs{}, lfs{}, difference{};
	crs += static_cast<unit>(cr_char);
	lfs += static_cast<unit>(lf_char);
	difference += static_cast<unit>(cr_char ^ lf_char);
	auto first{source_cursor};
	auto out{destination_cursor};
	auto bits = [](words predicate) noexcept {
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
		return static_cast<unsigned>(__builtin_ia32_pmovmskb256(__builtin_bit_cast(bytes, predicate)));
#else
		return static_cast<unsigned>(__builtin_ia32_pmovmskb128(__builtin_bit_cast(bytes, predicate)));
#endif
	};

	for (;;)
	{
		auto const source{last - first};
		auto const available{end - out};
		auto groups{(source < available ? source : available) / width};
		if (groups == 0)
		{
			break;
		}
		while (groups-- != 0)
		{
			words value;
			::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, span);
			auto const cr_lanes{__builtin_bit_cast(words, value == crs)};
			auto const cr_bits{bits(cr_lanes)};
			first += width;
			if (cr_bits == 0u)
			{
				if constexpr (From == mixed && To == cr)
				{
					value ^= difference & __builtin_bit_cast(words, value == lfs);
				}
				::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), span);
				out += width;
				continue;
			}
			auto const lf_lanes{__builtin_bit_cast(words, value == lfs)};
			auto const lf_bits{bits(lf_lanes)};
			auto const removed{lf_bits & (cr_bits << sizeof(Char))};
			bool edge_pair{};
			if (cr_bits >> (span - 1u))
			{
				if (first == last)
				{
					if constexpr (From == mixed)
					{
						after_cr = true;
					}
					else
					{
						// A fixed CRLF needs another input unit before deciding the final CR.
						source_cursor = first - width;
						destination_cursor = out;
						return;
					}
				}
				else
				{
					edge_pair = *first == lf_char;
				}
			}
			auto mapped{value};
			if constexpr (From == mixed)
			{
				mapped ^= difference & (To == lf ? cr_lanes : lf_lanes);
			}
			else if constexpr (To == lf)
			{
				// A CR is replaced only when its successor is the discarded LF.
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
				auto following{__builtin_shufflevector(lf_lanes, words{}, 1, 2, 3, 4, 5, 6, 7, 8,
													   9, 10, 11, 12, 13, 14, 15, 16)};
#else
				auto following{__builtin_shufflevector(lf_lanes, words{}, 1, 2, 3, 4, 5, 6, 7, 8)};
#endif
				following[width - 1] = edge_pair ? (::std::numeric_limits<unit>::max)() : unit{};
				mapped ^= difference & cr_lanes & following;
			}
			if (removed == 0u)
			{
				::fast_io::freestanding::my_memcpy(out, __builtin_addressof(mapped), span);
				out += width;
			}
			else
			{
				auto *const begin{reinterpret_cast<unsigned char *>(out)};
				auto *commit{begin};
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
#if !defined(FAST_IO_DETAIL_EOL_NATIVE_COMPRESS)
				if constexpr (sizeof(Char) == 1u)
				{
					if ((removed & (removed - 1u)) == 0u)
					{
						// Shuffle just the affected half. The unaffected half is already contiguous.
						auto const packed{__builtin_bit_cast(bytes, mapped)};
						auto const low{__builtin_shufflevector(packed, packed, 0, 1, 2, 3, 4, 5, 6, 7,
															   8, 9, 10, 11, 12, 13, 14, 15)};
						auto const high{__builtin_shufflevector(packed, packed, 16, 17, 18, 19, 20, 21, 22, 23,
																24, 25, 26, 27, 28, 29, 30, 31)};
						if ((removed & 0xffffu) != 0u)
						{
							eol_contract_one(low, removed, commit);
							::fast_io::freestanding::my_memcpy(commit + 15, __builtin_addressof(high), 16u);
						}
						else
						{
							::fast_io::freestanding::my_memcpy(commit, __builtin_addressof(low), 16u);
							eol_contract_one(high, removed >> 16u, commit + 16);
						}
						commit += 31;
					}
					else
					{
						::fast_io::details::eol_pack_block32(__builtin_bit_cast(bytes, mapped), removed, commit);
					}
				}
				else
#endif
					::fast_io::details::eol_pack_block32(__builtin_bit_cast(bytes, mapped), removed, commit);
#else
				// Byte shuffles preserve each complete code unit's native representation.
				auto const low{eol_contract_shuffles.value[removed & 255u]};
				auto const high{eol_contract_shuffles.value[removed >> 8u] | 0x0808080808080808ull};
				eol_shuffle_words const control{low, high};
				auto const packed{__builtin_bit_cast(eol_shuffle_words, __builtin_ia32_pshufb128(
																			__builtin_bit_cast(bytes, mapped), __builtin_bit_cast(bytes, control)))};
				auto const n0{static_cast<unsigned>((low >> 4u) & 7u) + 1u};
				auto const n1{static_cast<unsigned>((high >> 4u) & 7u) + 1u};
				::fast_io::freestanding::my_memcpy(commit, __builtin_addressof(packed), 8u);
				eol_store_word_prefix(commit + n0, packed[1], n1);
				commit += n0 + n1;
#endif
				out += (commit - begin) / static_cast<::std::ptrdiff_t>(sizeof(Char));
			}
			first += static_cast<unsigned>(edge_pair);
			// An edge pair consumes one extra unit. In-block removal only frees capacity.
			if (edge_pair)
			{
				break;
			}
		}
	}
	source_cursor = first;
	destination_cursor = out;
}


/**
 * @brief Contracts words in a known packed window and exposes the scalar remainder.
 * @details Isolating the larger fixed-scheme worker retains the small-window caller
 * and its register allocation, including on targets without a native compress instruction.
 */
template <::fast_io::transcoders::eol_scheme To, typename Char>
	requires(sizeof(Char) == 2u)
[[gnu::noinline]] inline void eol_contract_words(Char const *&source, Char const *last, Char *&destination,
												 Char *end, bool &pending) noexcept
{
	::fast_io::details::eol_contract_run<To, ::fast_io::transcoders::eol_scheme::crlf>(
		source, last, destination, end, pending);
}

/** @brief Copies an entire plain vector run using one common bounded block count. */
template <::fast_io::transcoders::eol_scheme From, typename Char>
inline void eol_copy_plain_blocks(Char const *&source_cursor, Char const *last, Char *&destination_cursor, Char *end) noexcept
{
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256) && !defined(FAST_IO_DETAIL_EOL_AVX512_PREFIX)
	// Keep cursors in local values so a character store cannot alias the bookkeeping.
	auto first{source_cursor};
	auto out{destination_cursor};
	using enum ::fast_io::transcoders::eol_scheme;
	using bytes [[gnu::vector_size(32)]] = char;
	bytes crs{}, lfs{};
	crs += static_cast<char>(::fast_io::char_literal_v<u8'\r', Char>);
	lfs += static_cast<char>(::fast_io::char_literal_v<u8'\n', Char>);
	auto const from_blocks{(last - first) / 32};
	auto const to_blocks{(end - out) / 32};
	auto blocks{from_blocks < to_blocks ? from_blocks : to_blocks};
	for (; blocks; --blocks)
	{
		bytes source;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(source), first, 32u);
		auto const match{[&] {
			if constexpr (From == mixed)
			{
				return (source == crs) | (source == lfs);
			}
			else if constexpr (From == lf)
			{
				return source == lfs;
			}
			else
			{
				return source == crs;
			}
		}()};
		if (__builtin_ia32_pmovmskb256(__builtin_bit_cast(bytes, match)))
		{
			break;
		}
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(source), 32u);
		first += 32;
		out += 32;
	}
	source_cursor = first;
	destination_cursor = out;
#else
	using enum ::fast_io::transcoders::eol_scheme;
	constexpr auto delimiter{::fast_io::char_literal_v < From == lf ? u8'\n' : u8'\r', Char > };
	::fast_io::details::eol_copy_plain_groups<From == mixed>(
		source_cursor, last, destination_cursor, end, delimiter, ::fast_io::char_literal_v<u8'\n', Char>);
#endif
}

/**
 * @brief Converts complete byte blocks for fixed-scheme EOL engines.
 * @details The sixteen-byte block is admitted only with space for its maximum
 * output. A CR at the right edge may consume one extra input LF. The contracted
 * output always has space for that pair, and the scalar state machine handles
 * the final unresolved CR of a fixed CRLF source. For mixed input a terminal CR
 * has already identified a complete newline; after_cr remembers to skip a
 * leading LF in the next window.
 */
template <::fast_io::transcoders::eol_scheme From, ::fast_io::transcoders::eol_scheme To, typename Char>
inline void eol_dense_blocks(Char const *&source_cursor, Char const *last, Char *&destination_cursor, Char *end) noexcept
{
	// Keep cursors in local values so a character store cannot alias the bookkeeping.
	auto first{source_cursor};
	auto out{destination_cursor};
	using enum ::fast_io::transcoders::eol_scheme;
	constexpr bool expanding{To == crlf};
	constexpr ::std::ptrdiff_t width{16};
	constexpr ::std::ptrdiff_t capacity{expanding ? 2 * width : width};
	constexpr auto cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	eol_shuffle_vector crs{}, lfs{}, delta{};
	crs += static_cast<char>(cr_char);
	lfs += static_cast<char>(lf_char);
	delta += static_cast<char>(cr_char ^ lf_char);
	bool plain{true};
	while (last - first >= width && end - out >= capacity)
	{
		if (plain)
		{
			eol_copy_plain_blocks<From>(first, last, out, end);
			if (last - first < width || end - out < capacity)
			{
				break;
			}
		}

		eol_shuffle_vector source;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(source), first, width);
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
		if constexpr (expanding)
		{
			auto const selected{__builtin_bit_cast(eol_shuffle_vector, source == (From == lf ? lfs : crs))};
			auto const extras{static_cast<unsigned>(__builtin_ia32_pmovmskb128(selected))};
			plain = (extras & (extras - 1u)) == 0u;
			if (extras == 0u)
			{
				::fast_io::freestanding::my_memcpy(out, __builtin_addressof(source), width);
				out += width;
			}
			else
			{
				auto const mapped{From == lf ? source ^ (delta & selected) : source};
				eol_expand_block(mapped, lfs, extras, out);
			}
			first += width;
		}
		else
#endif
		{
			auto const is_cr{__builtin_bit_cast(eol_shuffle_vector, source == crs)};
			auto const is_lf{__builtin_bit_cast(eol_shuffle_vector, source == lfs)};
			auto const cr_mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(is_cr))};
			auto const lf_mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(is_lf))};
			auto const removed{lf_mask & (cr_mask << 1u)};
			plain = (cr_mask & (cr_mask - 1u)) == 0u;
			bool const trailing_cr{(cr_mask & 0x8000u) != 0u};
			auto const after{first + width};
			if (trailing_cr && after == last)
			{
				// The fixed contraction driver retains this unresolved terminal CR.
				break;
			}
			bool const next_is_pair{trailing_cr && after != last && *after == lf_char};
			auto mapped{source};
			if constexpr (To == lf)
			{
				// Only paired CR changes in the fixed-scheme conversion.
				auto next_lf{__builtin_shufflevector(is_lf, eol_shuffle_vector{},
													 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16)};
				next_lf[15] = next_is_pair ? static_cast<char>(-1) : char{};
				mapped ^= delta & is_cr & next_lf;
			}
			if (removed != 0u)
			{
				eol_contract_block(mapped, removed, out);
			}
			else
			{
				::fast_io::freestanding::my_memcpy(out, __builtin_addressof(mapped), width);
				out += width;
			}

			first = after + static_cast<unsigned>(next_is_pair);
		}
	}
	source_cursor = first;
	destination_cursor = out;
}

/** @brief Compacts or expands mixed newline tokens within complete sixteen-byte windows. */
template <::fast_io::transcoders::eol_scheme To, typename Char>
inline void eol_mixed_dense_blocks(Char const *&source_cursor, Char const *last, Char *&destination_cursor, Char *end, bool &after_cr) noexcept
{
	// Keep cursors in local values so a character store cannot alias the bookkeeping.
	auto first{source_cursor};
	auto out{destination_cursor};
	using enum ::fast_io::transcoders::eol_scheme;
	constexpr ::std::ptrdiff_t width{16};
	constexpr ::std::ptrdiff_t capacity{To == crlf ? 2 * width : width};
	constexpr auto cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	eol_shuffle_vector crs{}, lfs{}, delta{};
	crs += static_cast<char>(cr_char);
	lfs += static_cast<char>(lf_char);
	delta += static_cast<char>(cr_char ^ lf_char);
	while (first != last && out != end && last - first >= width && end - out >= capacity)
	{
		eol_shuffle_vector source;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(source), first, width);
		auto const is_cr{__builtin_bit_cast(eol_shuffle_vector, source == crs)};
		auto const is_lf{__builtin_bit_cast(eol_shuffle_vector, source == lfs)};
		auto const cr_mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(is_cr))};
		auto const lf_mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(is_lf))};
		auto const removed{lf_mask & (cr_mask << 1u)};
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
		if constexpr (To == crlf)
		{
			// Keep every complete internal CRLF pair. The last CR receives a
			// second slot even if its LF is just outside this vector window.
			auto const extras{(lf_mask & ~removed) | (cr_mask & ~(lf_mask >> 1u))};
			if (extras == 0u)
			{
				::fast_io::freestanding::my_memcpy(out, __builtin_addressof(source), width);
				out += width;
			}
			else
			{
				auto const previous_cr{__builtin_shufflevector(eol_shuffle_vector{}, is_cr,
															   0, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30)};
				eol_expand_block<true>(source ^ (delta & is_lf & ~previous_cr), lfs, extras, out);
			}
		}
		else
#endif
		{
			auto const mapped{source ^ (delta & (To == lf ? is_cr : is_lf))};
			if (removed == 0u)
			{
				::fast_io::freestanding::my_memcpy(out, __builtin_addressof(mapped), width);
				out += width;
			}
			else
			{
#if defined(FAST_IO_DETAIL_EOL_NATIVE_COMPRESS)
				eol_contract_block(mapped, removed, out);
#elif (defined(__clang__) && defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)) || (!defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION) && !defined(__POPCNT__))
				eol_contract_block<false>(mapped, removed, out);
#else
				// CRLF pairs cannot overlap. Removing their LF leaves at least
				// four bytes per eight input lanes, so each packed store is bounded.
				unsigned a{removed & 255u}, b{removed >> 8u};
				eol_shuffle_words control{eol_contract_shuffles.value[a], eol_contract_shuffles.value[b] | 0x0808080808080808ull};
				auto packed{__builtin_bit_cast(eol_shuffle_words,
											   __builtin_ia32_pshufb128(mapped, __builtin_bit_cast(eol_shuffle_vector, control)))};
				auto n0{static_cast<unsigned>(8 - ::std::popcount(a))};
				auto n1{static_cast<unsigned>(8 - ::std::popcount(b))};
				eol_store_word_prefix(out, packed[0], n0);
				out += n0;
				eol_store_word_prefix(out, packed[1], n1);
				out += n1;
#endif
			}
		}
		first += width;
		if (cr_mask & 0x8000u)
		{
			// The scalar step would consume an available LF with the CR, even
			// if emitting this newline exactly filled the bounded destination.
			if (first == last)
			{
				after_cr = true;
			}
			else if (*first == lf_char)
			{
				++first;
			}
		}
	}
	source_cursor = first;
	destination_cursor = out;
}
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
using eol_dword_units [[gnu::vector_size(32)]] = unsigned;
using eol_dword_lanes [[gnu::vector_size(32)]] = int;

/**
 * @brief Commits a contiguous prefix of permuted four-byte code units.
 * @details VPERMD uses the low three bits of each four-bit field as an index.
 * The high bit is moved into the store predicate's sign bit. The same selector
 * therefore commits only the occupied lanes and leaves the remaining output untouched.
 */
template <typename Char>
inline void eol_store_dword_prefix(Char *out, eol_dword_units values, unsigned indices) noexcept
{
	constexpr eol_dword_units shifts{0, 4, 8, 12, 16, 20, 24, 28};
	auto const selectors{(eol_dword_units{} + indices) >> shifts};
	auto const packed{__builtin_ia32_permvarsi256(
		__builtin_bit_cast(eol_dword_lanes, values), __builtin_bit_cast(eol_dword_lanes, selectors))};
	__builtin_ia32_maskstored256(reinterpret_cast<eol_dword_lanes *>(out),
								 __builtin_bit_cast(eol_dword_lanes, selectors << 28u), packed);
}

using eol_dword_group [[gnu::vector_size(16)]] = unsigned;

/** @brief Lists the retained original and suffix indices for all four-lane masks. */
inline constexpr auto eol_dword_expansion_indices = [] {
	struct index_table
	{
		unsigned index[16];
	} table{};
	for (unsigned mask{}; mask != 16u; ++mask)
	{
		unsigned offset{};
		for (unsigned lane{}; lane != 4u; ++lane)
		{
			table.index[mask] |= (lane | 8u) << offset;
			offset += 4u;
			if ((mask & (1u << lane)) != 0u)
			{
				table.index[mask] |= 12u << offset;
				offset += 4u;
			}
		}
	}
	return table;
}();

/** @brief Writes four converted code units and each requested LF within a proved eight-unit window. */
template <typename Char>
inline void eol_expand_dword_group(Char *&out, eol_dword_group values, unsigned extras) noexcept
{
	if (extras == 0u)
	{
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(values), 16u);
		out += 4;
		return;
	}
	constexpr auto lf{static_cast<unsigned>(::fast_io::char_literal_v<u8'\n', Char>)};
	if (extras == 15u)
	{
		// Eight known output lanes need no permutation or masked store.
		constexpr auto cr{static_cast<unsigned>(::fast_io::char_literal_v<u8'\r', Char>)};
		constexpr eol_dword_units pairs{cr, lf, cr, lf, cr, lf, cr, lf};
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(pairs), 32u);
		out += 8;
		return;
	}
	eol_dword_group const suffixes{eol_dword_group{} + lf};
	auto const sources{__builtin_shufflevector(values, suffixes, 0, 1, 2, 3, 4, 5, 6, 7)};
	auto const emitted{4 + ::std::popcount(extras)};
	eol_store_dword_prefix(out, sources, eol_dword_expansion_indices.index[extras]);
	out += emitted;
}

/**
 * @brief Expands a bounded group of four wide code units into at most eight.
 * @details Every input contributes its first glyph. A delimiter contributes
 * a CR followed by an additional LF. The index table retains exactly
 * those slots in input order.
 */
template <typename Char>
	requires(sizeof(Char) == 4u)
[[gnu::noinline]] inline void eol_expand_dwords(Char const *&source, Char const *last,
												Char *&destination, Char *end, Char delimiter) noexcept
{
	using units = eol_dword_group;
	using bits [[gnu::vector_size(16)]] = float;
	constexpr auto cr{static_cast<unsigned>(::fast_io::char_literal_v<u8'\r', Char>)};
	units const needle{units{} + static_cast<unsigned>(delimiter)};
	units const replacement{units{} + (static_cast<unsigned>(delimiter) ^ cr)};
	auto first{source};
	auto out{destination};
	while (last - first >= 4 && end - out >= 8)
	{
		units values;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(values), first, 16u);
		auto const matches{__builtin_bit_cast(units, values == needle)};
		auto const selected{static_cast<unsigned>(
			__builtin_ia32_movmskps(__builtin_bit_cast(bits, matches)))};
		values ^= replacement & matches;
		eol_expand_dword_group(out, values, selected);
		first += 4;
	}
	source = first;
	destination = out;
}

using eol_dword_indices [[gnu::vector_size(8)]] = unsigned char;

/**
 * @brief Lists the original-lane and inserted-delimiter order for a four-unit group.
 * @details An isolated LF inserts CR before its original lane. An isolated CR
 * inserts LF after its original lane. Disjoint masks therefore contribute
 * exactly one extra lane for each unpaired delimiter.
 */
inline constexpr auto eol_mixed_dword_indices = [] {
	struct index_row
	{
		unsigned char lanes[8];
	};
	struct index_table
	{
		index_row rows[256];
	} table{};
	for (unsigned pattern{}; pattern != 256u; ++pattern)
	{
		auto const leading{pattern & 15u};
		auto const trailing{pattern >> 4u};
		if ((leading & trailing) != 0u)
		{
			continue;
		}
		unsigned next{};
		for (unsigned lane{}; lane != 4u; ++lane)
		{
			auto const bit{1u << lane};
			if ((leading & bit) != 0u)
			{
				table.rows[pattern].lanes[next++] = 4u;
			}
			table.rows[pattern].lanes[next++] = static_cast<unsigned char>(lane);
			if ((trailing & bit) != 0u)
			{
				table.rows[pattern].lanes[next++] = 5u;
			}
		}
	}
	return table;
}();

/** @brief Writes exactly the normalized lanes of a four-unit group within its eight available slots. */
template <typename Char>
inline void eol_expand_mixed_dword_group(Char *&out, eol_dword_group input,
										 unsigned leading, unsigned trailing) noexcept
{
	auto const inserted{leading | trailing};
	if (inserted == 0u)
	{
		::fast_io::freestanding::my_memcpy(out, __builtin_addressof(input), 16u);
		out += 4;
		return;
	}
	constexpr eol_dword_group delimiters{
		static_cast<unsigned>(::fast_io::char_literal_v<u8'\r', Char>),
		static_cast<unsigned>(::fast_io::char_literal_v<u8'\n', Char>), 0u, 0u};
	constexpr eol_dword_lanes positions{0, 1, 2, 3, 4, 5, 6, 7};
	auto const values{__builtin_shufflevector(input, delimiters, 0, 1, 2, 3, 4, 5, 6, 7)};
	auto const selectors{__builtin_convertvector(
		__builtin_bit_cast(eol_dword_indices, eol_mixed_dword_indices.rows[leading | (trailing << 4u)]), eol_dword_lanes)};
	auto const expanded{__builtin_ia32_permvarsi256(__builtin_bit_cast(eol_dword_lanes, values), selectors)};
	auto const count{4 + ::std::popcount(inserted)};
	auto const mask{__builtin_bit_cast(eol_dword_lanes, positions < (eol_dword_lanes{} + count))};
	__builtin_ia32_maskstored256(reinterpret_cast<eol_dword_lanes *>(out), mask, expanded);
	out += count;
}

/**
 * @brief Normalizes eight mixed four-byte code units per admitted input group.
 * @details The group has sixteen output slots, so every isolated newline fits.
 * Pair masks span the two halves of the loaded vector. A CR in the last lane
 * emits a complete pair. It consumes the following LF when accessible or
 * records the obligation for the next input window.
 */
template <typename Char>
	requires(sizeof(Char) == 4u)
inline void eol_expand_mixed_dwords(Char const *&source, Char const *last,
									Char *&destination, Char *end, bool &after_cr) noexcept
{
	using bits [[gnu::vector_size(32)]] = float;
	constexpr auto cr{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf{::fast_io::char_literal_v<u8'\n', Char>};
	eol_dword_units const crs{eol_dword_units{} + static_cast<unsigned>(cr)};
	eol_dword_units const lfs{eol_dword_units{} + static_cast<unsigned>(lf)};
	auto first{source};
	auto out{destination};
	while (last - first >= 8 && end - out >= 16)
	{
		eol_dword_units values;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(values), first, 32u);
		auto const cr_lanes{__builtin_bit_cast(bits, values == crs)};
		auto const lf_lanes{__builtin_bit_cast(bits, values == lfs)};
		auto const matches{__builtin_bit_cast(bits, (values == crs) | (values == lfs))};
		if (__builtin_ia32_movmskps256(matches) == 0)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(values), 32u);
			first += 8;
			out += 8;
			continue;
		}
		auto const cr_bits{static_cast<unsigned>(__builtin_ia32_movmskps256(cr_lanes))};
		auto const lf_bits{static_cast<unsigned>(__builtin_ia32_movmskps256(lf_lanes))};
		auto const leading{lf_bits & ~(cr_bits << 1u)};
		auto const trailing{cr_bits & ~(lf_bits >> 1u)};
		first += 8;
		if ((leading | trailing) == 0u)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(values), 32u);
			out += 8;
		}
		else
		{
			auto const low{__builtin_shufflevector(values, values, 0, 1, 2, 3)};
			auto const high{__builtin_shufflevector(values, values, 4, 5, 6, 7)};
			eol_expand_mixed_dword_group(out, low, leading & 15u, trailing & 15u);
			eol_expand_mixed_dword_group(out, high, leading >> 4u, trailing >> 4u);
			if ((cr_bits & 128u) != 0u)
			{
				if (first == last)
				{
					after_cr = true;
				}
				else if (*first == lf)
				{
					++first;
				}
			}
		}
	}
	source = first;
	destination = out;
}

/**
 * @brief Encodes the stable permutation and exact store mask for dword contraction.
 * @details The first lane cannot be the right half of an in-vector CRLF pair.
 * Each table key therefore describes lanes one through seven. The low three bits
 * of each output nibble identify its input lane, and bit three enables its store.
 */
inline constexpr auto eol_dword_contraction_indices = [] {
	struct index_table
	{
		unsigned index[128];
	} table{};
	for (unsigned key{}; key != 128u; ++key)
	{
		unsigned shift{};
		for (unsigned lane{}; lane != 8u; ++lane)
		{
			if (((key << 1u) & (1u << lane)) != 0u)
			{
				continue;
			}
			table.index[key] |= (lane | 8u) << shift;
			shift += 4u;
		}
	}
	return table;
}();

/**
 * @brief Collapses CRLF pairs in eight four-byte code units.
 * @details The LF-pair mask is computed from both complete code-unit predicates.
 * Lane seven's CR may consume a following LF even when the destination becomes
 * full. The caller handles a fixed CRLF's terminal CR through the scalar state.
 */
template <::fast_io::transcoders::eol_scheme From, ::fast_io::transcoders::eol_scheme To, typename Char>
	requires(sizeof(Char) == 4u && !::std::same_as<Char, bool>)
[[gnu::noinline]] inline void eol_contract_dwords(Char const *&from, Char const *last, Char *&destination, Char *end,
												  bool &after_cr) noexcept
{
	using enum ::fast_io::transcoders::eol_scheme;
	using units [[gnu::vector_size(32)]] = unsigned;
	using bits [[gnu::vector_size(32)]] = float;
	constexpr ::std::ptrdiff_t width{8};
	constexpr auto cr_char{::fast_io::char_literal_v<u8'\r', Char>};
	constexpr auto lf_char{::fast_io::char_literal_v<u8'\n', Char>};
	units crs{}, lfs{}, delta{};
	crs += static_cast<unsigned>(cr_char);
	lfs += static_cast<unsigned>(lf_char);
	delta += static_cast<unsigned>(cr_char ^ lf_char);
	auto first{from};
	auto out{destination};
	while (last - first >= width && end - out >= width)
	{
		units values;
		::fast_io::freestanding::my_memcpy(__builtin_addressof(values), first, 32u);
		auto const is_cr{__builtin_bit_cast(units, values == crs)};
		auto const cb{static_cast<unsigned>(__builtin_ia32_movmskps256(__builtin_bit_cast(bits, is_cr)))};
		if (cb == 0u)
		{
			// A vector without CR cannot contract, but mixed-to-CR still maps isolated LF.
			if constexpr (From == mixed && To == cr)
			{
				values ^= delta & __builtin_bit_cast(units, values == lfs);
			}
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(values), 32u);
			first += width;
			out += width;
			continue;
		}
		auto const is_lf{__builtin_bit_cast(units, values == lfs)};
		auto const lb{static_cast<unsigned>(__builtin_ia32_movmskps256(__builtin_bit_cast(bits, is_lf)))};
		auto const after{first + width};
		bool const trailing_cr{(cb & 128u) != 0u};
		if constexpr (From == crlf)
		{
			if (trailing_cr && after == last)
			{
				break;
			}
		}
		bool const edge_pair{trailing_cr && after != last && *after == lf_char};
		auto const removed{lb & (cb << 1u)};
		if constexpr (From == mixed)
		{
			values ^= delta & (To == lf ? is_cr : is_lf);
		}
		else if constexpr (To == lf)
		{
			auto following{__builtin_shufflevector(is_lf, units{}, 1, 2, 3, 4, 5, 6, 7, 8)};
			following[7] = edge_pair ? ~0u : 0u;
			values ^= delta & is_cr & following;
		}
		if (removed == 0u)
		{
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(values), 32u);
			out += width;
		}
		else
		{
			eol_store_dword_prefix(out, values, eol_dword_contraction_indices.index[removed >> 1u]);
			out += 8 - ::std::popcount(removed);
		}
		first = after + static_cast<unsigned>(edge_pair);
		if constexpr (From == mixed)
		{
			if (trailing_cr && after == last)
			{
				after_cr = true;
			}
		}
	}
	from = first;
	destination = out;
}
#endif

#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION) && defined(__GNUC__) && !defined(__clang__)
/**
 * @brief Runs packed mixed-to-CRLF expansion across one call boundary.
 * @details A separate register allocation scope keeps the byte expansion
 * loop independent of the scalar driver's cursors on GCC.
 */
template <typename Char>
[[__gnu__::__noinline__]] inline void eol_mixed_expand_blocks(Char const *&first, Char const *last,
															  Char *&out, Char *end, bool &after_cr) noexcept
{
	eol_mixed_dense_blocks<::fast_io::transcoders::eol_scheme::crlf>(first, last, out, end, after_cr);
}
#endif
} // namespace fast_io::details
#undef FAST_IO_DETAIL_EOL_NATIVE_COMPRESS
#endif

#undef FAST_IO_DETAIL_EOL_AVX512_PREFIX
