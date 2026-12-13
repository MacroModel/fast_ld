#pragma once

namespace fast_io::transcoders
{
/** @brief Normalizes CRLF, lone CR, and lone LF to one output convention.
 * @details A CR already identifies one newline. Only a following LF can belong to the same newline.
 * This remains true across input windows and nonterminal flushes. The LF of an output CRLF pair can
 * independently await one more output slot.
 */
template <::std::integral Char, eol_scheme To>
	requires (To == eol_scheme::lf || To == eol_scheme::cr || To == eol_scheme::crlf)
struct basic_eol<Char, eol_scheme::mixed, To>
{
	/**
	 * @brief Allows a transfer to batch already available input.
	 * @details A completed CRLF prefix and its retained CR or LF identify
	 * the same stream at every legal window size. EOF remains independent
	 * of the publication window and no accepted output is retractable.
	 */
	friend constexpr ::std::true_type transcode_input_batch_define(
		::fast_io::transcode_reserve_t<basic_eol>) noexcept
	{
		return {};
	}

	using from_value_type = Char;
	using to_value_type = Char;

	template <bool Input>
	friend constexpr ::std::true_type async_transcode_step_define(
		transcode_reserve_t<basic_eol>, ::std::bool_constant<Input>) noexcept
	{
		return {};
	}

private:
	static constexpr Char cr{::fast_io::char_literal_v<u8'\r', Char>};
	static constexpr Char lf{::fast_io::char_literal_v<u8'\n', Char>};
	bool after_cr{};
	bool pending_lf{};

	/** @brief Describes the next action after committing a run of plain vectors. */
	enum class prefix_action : unsigned char
	{
		newline,
		scalar,
		packed
	};

#if (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	defined(__SSE2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
	static constexpr ::std::size_t vector_width{32u};
	using byte_vector [[gnu::vector_size(32)]] = char;
#else
	static constexpr ::std::size_t vector_width{16u};
	using byte_vector [[gnu::vector_size(16)]] = char;
#endif

	inline static unsigned vector_newline_mask(byte_vector source) noexcept
	{
		byte_vector crs{}, lfs{};
		crs += static_cast<char>(cr);
		lfs += static_cast<char>(lf);
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
		// With byte packing, LF can pass without any per-token work on this route.
		auto const matches{[&]
		{
			if constexpr (To == eol_scheme::lf)
				return __builtin_bit_cast(byte_vector, source == crs);
			else
				return __builtin_bit_cast(byte_vector, (source == crs) | (source == lfs));
		}()};
#else
		auto const matches{__builtin_bit_cast(byte_vector, (source == crs) | (source == lfs))};
#endif
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
		return static_cast<unsigned>(__builtin_ia32_pmovmskb256(matches));
#else
		return static_cast<unsigned>(__builtin_ia32_pmovmskb128(matches));
#endif
	}

#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
	static constexpr bool packing_available{
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
		true
#else
		To != eol_scheme::crlf
#endif
	};

	/** @brief Favors packed windows once the current vector has several newline tokens. */
	inline static bool prefers_packing(unsigned long long mask) noexcept
	{
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION) || defined(__POPCNT__)
		auto const count{::std::popcount(mask)};
		if constexpr (To == eol_scheme::crlf)
			return count >= 5;
		else
			return count > 2 || (count == 2 && (mask & (mask << 1u)) == 0u);
#else
		// Clearing the first two set bits distinguishes a single token, an
		// adjacent pair, and a persistently dense window without a software count.
		auto const remaining{mask & (mask - 1u)};
		return remaining != 0u &&
			((remaining & (remaining - 1u)) != 0u || (mask & (mask << 1u)) == 0u);
#endif
	}

#endif

	/** @brief Classifies each complete bounded vector once before emitting it or selecting the scalar tail. */
	inline static prefix_action copy_plain_prefix(Char const *&first, Char const *last, Char *&out, Char *out_last) noexcept
	{
		auto const input{static_cast<::std::size_t>(last - first)};
		auto const output{static_cast<::std::size_t>(out_last - out)};
		for (auto blocks{(input < output ? input : output) / vector_width}; blocks; --blocks)
		{
			byte_vector source;
			::fast_io::freestanding::my_memcpy(__builtin_addressof(source), first, vector_width);
			auto const mask{vector_newline_mask(source)};
			if (mask != 0u)
			{
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
				if constexpr (packing_available)
				{
					if (prefers_packing(mask))
						return prefix_action::packed;
				}
#endif
				// Reuse the first-match position without reading that prefix again.
				auto const count{static_cast<::std::size_t>(::std::countr_zero(mask))};
				if (count != 0u) ::fast_io::freestanding::my_memcpy(out, first, count);
				first += count;
				out += count;
				return prefix_action::newline;
			}
			::fast_io::freestanding::my_memcpy(out, __builtin_addressof(source), vector_width);
			first += vector_width;
			out += vector_width;
		}
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
		if constexpr (To == eol_scheme::lf)
		{
			// A sixteen-byte remainder still has enough room for one bounded load and store.
			constexpr ::std::ptrdiff_t width{16};
			if (last - first >= width && out_last - out >= width)
			{
				using bytes [[gnu::vector_size(16)]] = char;
				bytes value, needle{};
				needle += static_cast<char>(cr);
				::fast_io::freestanding::my_memcpy(__builtin_addressof(value), first, 16u);
				auto const hits{static_cast<unsigned>(
					__builtin_ia32_pmovmskb128(__builtin_bit_cast(bytes, value == needle)))};
				if (hits != 0u)
				{
					auto const skip{static_cast<::std::size_t>(::std::countr_zero(hits))};
					if (skip) ::fast_io::freestanding::my_memcpy(out, first, skip);
					first += skip;
					out += skip;
					return prefix_action::newline;
				}
				::fast_io::freestanding::my_memcpy(out, __builtin_addressof(value), 16u);
				first += width;
				out += width;
			}
		}
#endif

#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
		return prefix_action::scalar;
#else
		// The entry probe has already admitted the sparse loop on this target.
		while (first != last && out != out_last && *first != cr && *first != lf)
			*out++ = *first++;
		return prefix_action::newline;
#endif
	}
#endif

	/** @brief Uses portable vector equality before resolving a wide or non-x86 newline. */
	template <bool Probe>
	inline bool copy_plain_generic(Char const *&first, Char const *last, Char *&out, Char *end) noexcept
		requires ::fast_io::details::eol_vector_plain_copy<Char>
	{
#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT)
		if constexpr (Probe && sizeof(Char) == 2u && To != eol_scheme::crlf)
		{
			// Use the first changed vector's predicate when a sparse stream becomes dense.
			if (::fast_io::details::eol_copy_plain_groups<To != eol_scheme::lf, true>(first, last, out, end, cr, lf))
			{
				::fast_io::details::eol_compact_mixed_sse2<To>(first, last, out, end, after_cr);
				return true;
			}
		}
		else
#endif
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
		if constexpr (Probe && sizeof(Char) == 4u && To != eol_scheme::crlf)
		{
			if (::fast_io::details::eol_copy_plain_groups<To != eol_scheme::lf, true>(first, last, out, end, cr, lf))
			{
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
				::fast_io::details::eol_contract_dwords<eol_scheme::mixed, To>(first, last, out, end, after_cr);
#else
				::fast_io::details::eol_contract_mixed_four_dwords<To>(first, last, out, end, after_cr);
#endif
				return true;
			}
		}
		else
#endif
			::fast_io::details::eol_copy_plain_groups<To != eol_scheme::lf>(first, last, out, end, cr, lf);
		while (first != last && out != end && *first != cr && *first != lf)
		{
			*out++ = *first++;
		}
		return false;
	}

	/**
	 * @brief Normalizes a bounded window with an optional plain or packed prefix.
	 * @details The byte contraction loop tracks one common limit. Consuming the
	 * LF from a CRLF pair can admit one additional source byte when the output
	 * bounds that limit. Expansion keeps its direct split-pair loop.
	 */
	template <bool vectorized, bool native_mask = true, bool probe_density = false>
	inline constexpr basic_transcode_process_result<Char, Char> process_units(
		Char const *first, Char const *last, Char *out, Char *out_last) noexcept
	{
		if constexpr (!vectorized && To != eol_scheme::crlf)
		{
			if (first == last || out == out_last)
				return {first, out, first == last ? transcode_step_status::need_input : transcode_step_status::need_output};

			auto const source{last - first};
			auto const space{out_last - out};
			auto const common{source < space ? source : space};
			auto limit{first + common};
			while (first != limit)
			{
				auto ch{*first++};
				if (ch == cr)
				{
					if (first == last) after_cr = true;
					else if (*first == lf)
					{
						++first;
						if (limit != last) ++limit;
					}
				}
				if constexpr (To == eol_scheme::lf)
					*out++ = ch == cr ? lf : ch;
				else
					*out++ = ch == lf ? cr : ch;
			}
		}
		else
		{
			while (first != last && out != out_last)
			{
				if constexpr (vectorized)
				{
					if constexpr (!native_mask)
					{
						if (copy_plain_generic<probe_density>(first, last, out, out_last))
							return process_units<false>(first, last, out, out_last);
					}
					else
					{
						auto const route{copy_plain_prefix(first, last, out, out_last)};
						if (route != prefix_action::newline)
						{
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
							if constexpr (packing_available)
							{
								if (route == prefix_action::packed)
								{
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION) && defined(__GNUC__) && !defined(__clang__)
									if constexpr (To == eol_scheme::crlf)
										::fast_io::details::eol_mixed_expand_blocks(first, last, out, out_last, after_cr);
									else
#endif
										::fast_io::details::eol_mixed_dense_blocks<To>(first, last, out, out_last, after_cr);
								}
							}
#endif
							return process_units<false>(first, last, out, out_last);
						}
					}
					if (first == last || out == out_last) break;
				}
				auto ch{*first++};
				if (ch == cr)
				{
					if (first == last) after_cr = true;
					else if (*first == lf) ++first;
				}
				else if constexpr (!vectorized)
				{
					if (ch != lf)
					{
						*out++ = ch;
						continue;
					}
				}
				if constexpr (To == eol_scheme::lf)
					*out++ = lf;
				else
					*out++ = cr;
				if constexpr (To == eol_scheme::crlf)
				{
					if (out == out_last)
					{
						pending_lf = true;
						break;
					}
					*out++ = lf;
				}
			}
		}
		return {first, out, first == last ? transcode_step_status::need_input : transcode_step_status::need_output};
	}

#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
	/** @brief Normalizes a byte window in one bounded scan after its unchanged prefix. */
	[[gnu::noinline]] inline basic_transcode_process_result<Char, Char> process_byte_contraction(
		Char const *first, Char const *last, Char *out, Char *out_last) noexcept
		requires (sizeof(Char) == 1u && To != eol_scheme::crlf)
	{
		::fast_io::details::eol_copy_plain_groups<To != eol_scheme::lf>(first, last, out, out_last, cr, lf);
		::fast_io::details::eol_contract_run<To>(first, last, out, out_last, after_cr);
		return process_units<false>(first, last, out, out_last);
	}

	/**
	 * @brief Contracts a word window after publishing its unchanged prefix.
	 * @details A grouped worker may leave a partial block. The scalar driver
	 * finishes the tail using the same pending CR state.
	 */
	[[gnu::noinline]] inline basic_transcode_process_result<Char, Char> process_word_window(
		Char const *first, Char const *last, Char *out, Char *out_last) noexcept
		requires (sizeof(Char) == 2u && To != eol_scheme::crlf)
	{
		::fast_io::details::eol_copy_plain_groups<To != eol_scheme::lf>(first, last, out, out_last, cr, lf);
		::fast_io::details::eol_contract_run<To>(first, last, out, out_last, after_cr);
		return process_units<false>(first, last, out, out_last);
	}
#endif

#if defined(FAST_IO_DETAIL_EOL_DWORDS)
	/** @brief Expands full dword vectors and hands the bounded tail to the shared state machine. */
	[[gnu::noinline]] inline basic_transcode_process_result<Char, Char> process_dword_expansion(
		Char const *first, Char const *last, Char *out, Char *end) noexcept
		requires (sizeof(Char) == 4u && To == eol_scheme::crlf)
	{
		if (*first != cr && *first != lf)
			::fast_io::details::eol_copy_plain_groups<true>(first, last, out, end, cr, lf);
		::fast_io::details::eol_expand_mixed_dwords(first, last, out, end, after_cr);
		return process_units<false>(first, last, out, end);
	}
#endif

public:
	constexpr basic_transcode_process_result<Char, Char> process(
		Char const *first, Char const *last, Char *out, Char *out_last) noexcept
	{
		if constexpr (To == eol_scheme::crlf)
		{
			if (pending_lf && out != out_last)
			{
				*out++ = lf;
				pending_lf = false;
			}
		}
		if (after_cr && first != last && out != out_last)
		{
			if (*first == lf) ++first;
			after_cr = false;
		}
#if defined(FAST_IO_DETAIL_EOL_SSE2_UNPAIRED)
		if constexpr (sizeof(Char) == 1u && To != eol_scheme::crlf)
		{
			if (!__builtin_is_constant_evaluated() && first != last && out != out_last)
			{
				constexpr auto width{static_cast<::std::ptrdiff_t>(16u / sizeof(Char))};
				auto const available{last - first};
#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT)
				if constexpr (To == eol_scheme::lf)
				{
					if (available == 32 && out_last - out >= 32)
					{
						// The two predicates include the cross-vector CRLF pair.
						using bytes [[gnu::vector_size(16)]] = char;
						constexpr bytes crs{bytes{} + static_cast<char>(cr)};
						constexpr bytes lfs{bytes{} + static_cast<char>(lf)};
						constexpr bytes delta{bytes{} + static_cast<char>(cr ^ lf)};
						bytes lo, hi;
						::fast_io::freestanding::my_memcpy(__builtin_addressof(lo), first, 16u);
						::fast_io::freestanding::my_memcpy(__builtin_addressof(hi), first + 16u, 16u);
						auto const low_cr{__builtin_bit_cast(bytes, lo == crs)};
						auto const high_cr{__builtin_bit_cast(bytes, hi == crs)};
						auto const bits=[](bytes b) noexcept {
							return static_cast<unsigned>(__builtin_ia32_pmovmskb128(b));
						};
						auto const cr_mask{bits(low_cr) | (bits(high_cr) << 16u)};
						if (cr_mask == 0u || ((cr_mask << 1u) &
							(bits(__builtin_bit_cast(bytes, lo == lfs)) |
							 (bits(__builtin_bit_cast(bytes, hi == lfs)) << 16u))) == 0u)
						{
							// Every input unit has exactly one output unit in this window.
							lo ^= low_cr & delta;
							hi ^= high_cr & delta;
							::fast_io::freestanding::my_memcpy(out, __builtin_addressof(lo), 16u);
							::fast_io::freestanding::my_memcpy(out + 16u, __builtin_addressof(hi), 16u);
							after_cr = (cr_mask >> 31u) != 0u;
							return {last, out + 32u, transcode_step_status::need_input};
						}
					}
				}
#endif
				if (available >= width && available <= 32 && out_last - out >= available)
				{
					::fast_io::details::eol_map_unpaired_groups<To>(first, last, out, out_last, after_cr);
					if (first == last) return {first, out, transcode_step_status::need_input};
				}
			}
		}
#endif
#if (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	defined(__SSE2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)
		if constexpr (sizeof(Char) == 1u)
		{
			if (!__builtin_is_constant_evaluated() && first != last && out != out_last &&
				last - first >= static_cast<::std::ptrdiff_t>(vector_width) &&
				out_last - out >= static_cast<::std::ptrdiff_t>(vector_width))
			{
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
				if constexpr (To != eol_scheme::crlf)
				{
					if (last - first == static_cast<::std::ptrdiff_t>(vector_width))
					{
						// A vector with no internal CRLF has exactly one output unit per input unit.
						byte_vector source, crs{}, lfs{}, delta{};
						crs += static_cast<char>(cr);
						lfs += static_cast<char>(lf);
						delta += static_cast<char>(cr ^ lf);
						::fast_io::freestanding::my_memcpy(__builtin_addressof(source), first, vector_width);
						auto const cr_lanes{__builtin_bit_cast(byte_vector, source == crs)};
						auto const lf_lanes{__builtin_bit_cast(byte_vector, source == lfs)};
						auto const cr_bits{static_cast<unsigned>(__builtin_ia32_pmovmskb256(cr_lanes))};
						auto const lf_bits{static_cast<unsigned>(__builtin_ia32_pmovmskb256(lf_lanes))};
						auto const removed{lf_bits & (cr_bits << 1u)};
#if !defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
						if (removed == 0u)
#endif
						{
							// The last CR may still consume an LF from the next publication.
							after_cr = (cr_bits >> (vector_width - 1u)) != 0u;
							auto const normalized{source ^ (delta & (To == eol_scheme::lf ? cr_lanes : lf_lanes))};
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
							if (removed != 0u)
							{
								::fast_io::details::eol_pack_block32(normalized, removed, out);
								return {last, out, transcode_step_status::need_input};
							}
#endif
							::fast_io::freestanding::my_memcpy(out, __builtin_addressof(normalized), vector_width);
							return {last, out + vector_width, transcode_step_status::need_input};
						}
					}
				}
#endif
#if !defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
				// SSE without packing samples once before entering the sparse loop.
				// With both SSSE3 and POPCNT, one entry probe preserves the short
				// packed loop. Later dense groups can still enter the packed path.
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES) && !defined(__POPCNT__)
				if constexpr (!packing_available)
#endif
				{
					byte_vector source;
					::fast_io::freestanding::my_memcpy(__builtin_addressof(source), first, vector_width);
					auto const mask{vector_newline_mask(source)};
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES) && defined(__POPCNT__)
					if constexpr (packing_available)
					{
						if (prefers_packing(mask))
						{
							::fast_io::details::eol_mixed_dense_blocks<To>(first, last, out, out_last, after_cr);
							return process_units<false>(first, last, out, out_last);
						}
					}
#endif
					if (::std::popcount(mask) > static_cast<int>(vector_width / 4u))
					{
#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT)
						if constexpr (To != eol_scheme::crlf)
						{
							if (last - first >= 64)
								::fast_io::details::eol_compact_mixed_sse2<To>(
									first, last, out, out_last, after_cr);
						}
#endif
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES) && !defined(__AVX2__)
						if constexpr (To == eol_scheme::crlf)
						{
							if (last - first >= 64 && out_last - out >= 64)
								::fast_io::details::eol_expand_shuffle_run<eol_scheme::mixed>(
									first, last, out, out_last, after_cr);
						}
#endif
						return process_units<false>(first, last, out, out_last);
					}
				}
#endif
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
				if constexpr (To != eol_scheme::crlf)
				{
					if (last - first >= 128 && out_last - out >= 64)
						return process_byte_contraction(first, last, out, out_last);
				}
#endif
				return process_units<true>(first, last, out, out_last);
			}
		}
		else
#endif
		if constexpr (::fast_io::details::eol_vector_plain_copy<Char>)
		{
			if (!__builtin_is_constant_evaluated())
			{
				if (first != last && out != out_last)
				{
					if (out_last - out < 128 || last - first < 64)
					{
#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT) && defined(__GNUC__) && !defined(__clang__)
						if constexpr (sizeof(Char) == 2u && To == eol_scheme::cr)
						{
							auto const input{last - first}, space{out_last - out};
							if (space >= 16 && space < 24 && input > space &&
								*first != cr && *first != lf)
							{
								// Snapshot all source groups before writing overlapping output groups.
								using units [[gnu::vector_size(16)]] = ::std::uint16_t;
								using bytes [[gnu::vector_size(16)]] = char;
								constexpr units crs{units{} + static_cast<::std::uint16_t>(cr)};
								constexpr units lfs{units{} + static_cast<::std::uint16_t>(lf)};
								units head, mid, tail;
								auto const offset{space - 8};
								::fast_io::freestanding::my_memcpy(__builtin_addressof(head), first, 16u);
								::fast_io::freestanding::my_memcpy(__builtin_addressof(mid), first + 8, 16u);
								::fast_io::freestanding::my_memcpy(__builtin_addressof(tail), first + offset, 16u);
								auto const newline{
									(head == crs) | (head == lfs) | (mid == crs) | (mid == lfs) | (tail == crs) | (tail == lfs)};
								if (!__builtin_ia32_pmovmskb128(__builtin_bit_cast(bytes, newline)))
								{
									::fast_io::freestanding::my_memcpy(out, __builtin_addressof(head), 16u);
									::fast_io::freestanding::my_memcpy(out + 8, __builtin_addressof(mid), 16u);
									::fast_io::freestanding::my_memcpy(out + offset, __builtin_addressof(tail), 16u);
									return {first + space, out + space, transcode_step_status::need_output};
								}
							}
						}
#endif
#if defined(FAST_IO_DETAIL_EOL_SSE2_UNPAIRED)
						// A leading LF already has the final representation on this word route.
						constexpr bool keep_leading_lf{sizeof(Char) == 2u && To == eol_scheme::lf};
						if (*first != cr && (keep_leading_lf || *first != lf))
#else
						if (*first != cr && *first != lf)
#endif
						{
							::fast_io::details::eol_copy_plain_groups<To != eol_scheme::lf>(first, last, out, out_last, cr, lf);
							if (first == last)
								return {first, out, transcode_step_status::need_input};
						}
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
						if constexpr (sizeof(Char) == 4u && To != eol_scheme::crlf)
						{
							// A full vector can decide every pair within the short common window.
							if (last - first >= 8 && out_last - out >= 8)
								::fast_io::details::eol_contract_dwords<eol_scheme::mixed, To>(
									first, last, out, out_last, after_cr);
						}
#endif
#if defined(FAST_IO_DETAIL_EOL_SSE2_UNPAIRED)
						if constexpr ((sizeof(Char) == 2u || sizeof(Char) == 4u) && To == eol_scheme::cr)
						{
							// Only changed short windows need the additional pair check.
							auto const remaining{last - first};
							if (remaining >= 8 && remaining <= 32 && out_last - out >= remaining)
								::fast_io::details::eol_map_unpaired_groups<To>(first, last, out, out_last, after_cr);
						}
#endif
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
						if constexpr (sizeof(Char) == 2u && To != eol_scheme::crlf)
						{
							// The supplied short window still admits whole groups before its scalar tail.
							auto const remaining{last - first};
							if (remaining >= 16 && remaining <= 32 && out_last - out >= remaining)
								return process_word_window(first, last, out, out_last);
						}
#endif
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
						if constexpr (sizeof(Char) == 4u && To == eol_scheme::crlf)
						{
							if (last - first >= 8 && out_last - out >= 16)
								return process_dword_expansion(first, last, out, out_last);
						}
#endif
					}
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
					else if constexpr (sizeof(Char) == 2u && To != eol_scheme::crlf)
						return process_word_window(first, last, out, out_last);
#if !defined(FAST_IO_DETAIL_EOL_DWORDS)
					else if constexpr (sizeof(Char) == 4u && To != eol_scheme::crlf)
						return process_units<true, false, true>(first, last, out, out_last);
#endif
#endif
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
					else if constexpr (sizeof(Char) == 4u && To == eol_scheme::crlf)
						return process_dword_expansion(first, last, out, out_last);
#endif
					else if (::fast_io::details::eol_wide_sparse<To != eol_scheme::lf>(first, last, cr, lf))
					{
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
						if constexpr (sizeof(Char) == 4u && To != eol_scheme::crlf)
						{
							// Small windows complete after very few runs and skip density work.
							if (last - first >= 256)
								return process_units<true, false, true>(first, last, out, out_last);
						}
#endif
#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT)
						if constexpr (sizeof(Char) == 2u && To != eol_scheme::crlf)
							return process_units<true, false, true>(first, last, out, out_last);
#endif
						return process_units<true, false>(first, last, out, out_last);
					}
#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT)
					else if constexpr (sizeof(Char) == 2u && To != eol_scheme::crlf)
						::fast_io::details::eol_compact_mixed_sse2<To>(
							first, last, out, out_last, after_cr);
#endif
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
					else if constexpr (sizeof(Char) == 2u && To == eol_scheme::crlf)
					{
						::fast_io::details::eol_copy_plain_groups<true>(first, last, out, out_last, cr, lf);
						::fast_io::details::eol_expand_shuffle_run<eol_scheme::mixed>(
							first, last, out, out_last, after_cr);
					}
#endif
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
					else if constexpr (sizeof(Char) == 4u)
						::fast_io::details::eol_contract_dwords<eol_scheme::mixed, To>(first, last, out, out_last, after_cr);
#endif
				}
			}
		}
		return process_units<false>(first, last, out, out_last);
	}

	/** @brief Publishes a split output pair while preserving the input CR across a nonterminal flush. */
	constexpr basic_transcode_drain_result<Char> sync_flush(Char *out, Char *out_last) noexcept
	{
		if constexpr (To == eol_scheme::crlf)
		{
			if (pending_lf)
			{
				if (out == out_last) return {out, transcode_drain_status::need_output};
				*out++ = lf;
				pending_lf = false;
			}
		}
		return {out, transcode_drain_status::complete};
	}

	/** @brief The last input CR was emitted when accepted. Only an unfinished output pair needs capacity. */
	constexpr basic_transcode_drain_result<Char> finish(Char *out, Char *out_last) noexcept
	{
		after_cr = false;
		return sync_flush(out, out_last);
	}
};

using to_lf = basic_eol<char, eol_scheme::mixed, eol_scheme::lf>;
using to_cr = basic_eol<char, eol_scheme::mixed, eol_scheme::cr>;
using to_crlf = basic_eol<char, eol_scheme::mixed, eol_scheme::crlf>;

} // namespace fast_io::transcoders
