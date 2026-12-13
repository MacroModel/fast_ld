#pragma once

#include "../../simd/x86_vector_width.h"

/**
 * @file
 * @brief Implements stateful bounded end-of-line conversion.
 *
 * CRLF expansion/contraction may split at either source or destination
 * boundaries. pending_character records exactly that one unresolved code unit,
 * and sync-flush/finish drain it without accessing an unbounded destination.
 */

namespace fast_io
{

namespace transcoders
{

/** @brief Identifies supported logical and platform-native newline encodings. */
enum class eol_scheme
{
	lf,
	crlf,
	cr,
	nl,    /* EBCDIC */
	mixed, /* CRLF, CR and LF in the same input */
#if 0
	lfcr,
	newline,
#endif
#if (defined(_WIN32) && !defined(__WINE__)) || defined(__CYGWIN__) || defined(__MSDOS__)
	// Windows-family native text convention.
	native = crlf
#else
	// POSIX and other platforms use LF as the native convention.
	native = lf
#endif
};

} // namespace transcoders
} // namespace fast_io

#include "eol_dense.h"

namespace fast_io::transcoders
{

/** @brief Stateful bounded engine converting between newline conventions. */
template <::std::integral char_type, eol_scheme from_scheme, eol_scheme to_scheme>
struct basic_eol
{
	static_assert(from_scheme != eol_scheme::mixed && to_scheme != eol_scheme::mixed,
				  "mixed input requires an LF, CR, or CRLF output convention");
	/** @brief Permits the serial async driver to suspend between bounded steps while this engine retains its state. */
	template <bool Input>
	friend constexpr ::std::true_type async_transcode_step_define(::fast_io::transcode_reserve_t<basic_eol>, ::std::bool_constant<Input>) noexcept
	{
		return {};
	}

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

	using from_value_type = char_type;
	using to_value_type = char_type;

	bool pending_character{};

private:
	static constexpr bool expands_crlf{
		to_scheme == eol_scheme::crlf &&
		(from_scheme == eol_scheme::lf || from_scheme == eol_scheme::cr)};
	static constexpr bool contracts_crlf{
		from_scheme == eol_scheme::crlf &&
		(to_scheme == eol_scheme::lf || to_scheme == eol_scheme::cr)};

	struct copy_prefix_result
	{
		char_type const *from_next;
		char_type *to_next;
	};

	/**
	 * @brief Writes the byte prefix covered by its first and last complete groups.
	 * @details The caller supplies a snapshot of the first group and a count between
	 * one and two group widths. The last group is also loaded before either store.
	 */
	template <::std::size_t Width, typename Vector>
	inline static void copy_matched_prefix(Vector const &head, char_type const *from,
										   char_type *to, ::std::size_t count) noexcept
	{
		// The head and tail cover the prefix without extending either span.
		// Read the tail first so in-place contraction can reuse the same storage.
		unsigned char tail[Width];
		auto const offset{count - Width};
		::fast_io::freestanding::my_memcpy(tail, from + offset, Width);
		::fast_io::freestanding::my_memcpy(to, __builtin_addressof(head), Width);
		::fast_io::freestanding::my_memcpy(to + offset, tail, Width);
	}

	/**
	 * @brief Commits the bounded prefix before the next unresolved delimiter.
	 *
	 * The committed output represents the entire consumed prefix. Neither cursor
	 * crosses its bound and either source/output is exhausted or *from_next is
	 * delimiter. On admitted SIMD targets, lane equality produces either
	 * canonical zero/all-ones byte predicates (AArch64, AVX2, and SSE2) or a
	 * direct AVX-512 k-mask. AArch64 horizontal maximum, x86 movemask, and the
	 * direct k-mask are zero exactly when every lane differs from delimiter. The
	 * portable byte path applies the standard zero-byte lemma
	 * `(x - 0x01..) & ~x & 0x80..` after XOR with a repeated delimiter. Both
	 * kernels test the complete block before committing it, so a detected
	 * delimiter can only shorten the scalar suffix; neither kernel can copy
	 * across an unresolved match. An SSE2 expansion vector with every lane matched may
	 * write sixteen complete pairs when all thirty-two output slots are available.
	 * The equality predicates and block stores are independent of native byte order.
	 */
	template <bool Accelerate>
	inline static constexpr copy_prefix_result transform_prefix(
		char_type const *from_first, char_type const *from_last,
		char_type *to_first, char_type *to_last,
		char_type delimiter) noexcept
	{
		if (Accelerate && !__builtin_is_constant_evaluated())
		{
			if constexpr (sizeof(char_type) == 1u)
			{
#if ((defined(__aarch64__) || defined(__arm64__)) && defined(__ARM_NEON) && \
	 (defined(__clang__) || (defined(__GNUC__) && !defined(__clang__))))
				// Keep the byte-domain projection inside the native branch which consumes it. Portable targets compare the
				// original character value below, so a wider declaration would be an unused object under strict diagnostics.
				unsigned char const delimiter_byte{
					static_cast<unsigned char>(delimiter)};
				constexpr ::std::size_t vector_size{16u};
				using native_u8x16 [[gnu::vector_size(16)]] = unsigned char;
				native_u8x16 const delimiters{
					delimiter_byte, delimiter_byte, delimiter_byte, delimiter_byte,
					delimiter_byte, delimiter_byte, delimiter_byte, delimiter_byte,
					delimiter_byte, delimiter_byte, delimiter_byte, delimiter_byte,
					delimiter_byte, delimiter_byte, delimiter_byte, delimiter_byte};
				for (;;)
				{
					::std::size_t const from_size{
						static_cast<::std::size_t>(from_last - from_first)};
					::std::size_t const to_size{
						static_cast<::std::size_t>(to_last - to_first)};
					if (vector_size > from_size || vector_size > to_size)
					{
						break;
					}
					native_u8x16 source;
					::fast_io::freestanding::my_memcpy(
						__builtin_addressof(source), from_first, vector_size);
					auto const compared{source == delimiters};
					native_u8x16 const matches{
						__builtin_bit_cast(native_u8x16, compared)};
					unsigned char maximum_match;
#if defined(__clang__)
					maximum_match = static_cast<unsigned char>(
						__builtin_neon_vmaxvq_u8(matches));
#else
					maximum_match = static_cast<unsigned char>(
						__builtin_aarch64_reduc_umax_scal_v16qi_uu(matches));
#endif
					if (maximum_match != 0u)
					{
						break;
					}
					::fast_io::freestanding::my_memcpy(
						to_first, __builtin_addressof(source), vector_size);
					from_first += vector_size;
					to_first += vector_size;
				}
#elif (((defined(__x86_64__) || defined(__i386__)) &&     \
		!defined(__arm64ec__) && !defined(_M_ARM64EC)) && \
	   defined(__SSE2__) &&                               \
	   FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128))
				// The x86 equality vectors operate on the unsigned byte representation; non-x86 fallbacks do not need this
				// projection and therefore cannot inherit an unused declaration from the SIMD implementation.
				unsigned char const delimiter_byte{
					static_cast<unsigned char>(delimiter)};
#if defined(FAST_IO_DETAIL_X86_VECTOR512) && defined(__AVX512BW__) && \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpb512_mask)
				// A 64-byte iteration is selected only for translation units whose
				// target explicitly enables AVX-512F and AVX-512BW. Targets which
				// avoid wide-vector frequency or power costs retain the AVX2/SSE2
				// fallback without a runtime-dispatch or code-size penalty.
				constexpr ::std::size_t native_vector_size{64u};
				using native_u8_vector [[gnu::vector_size(64)]] = unsigned char;
				using native_char_vector [[gnu::vector_size(64)]] = char;
#elif defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
				constexpr ::std::size_t native_vector_size{32u};
				using native_u8_vector [[gnu::vector_size(32)]] = unsigned char;
				using native_char_vector [[gnu::vector_size(32)]] = char;
#else
				constexpr ::std::size_t native_vector_size{16u};
				using native_u8_vector [[gnu::vector_size(16)]] = unsigned char;
				using native_char_vector [[gnu::vector_size(16)]] = char;
#endif
				native_u8_vector delimiters{};
				// GNU vector scalar addition broadcasts the unsigned delimiter byte
				// without an aggregate construction.  Because the vector is
				// zero-initialized, every lane becomes the delimiter's exact modulo-256
				// bit pattern; this also gives older GCC releases one vpbroadcastb
				// instead of scalar materialization through a temporary stack object.
				delimiters += delimiter_byte;
#if defined(FAST_IO_DETAIL_X86_VECTOR512) && defined(__AVX512BW__) && \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpb512_mask)
				::std::size_t const source_block_count{
					static_cast<::std::size_t>(from_last - from_first) /
					native_vector_size};
				::std::size_t const destination_block_count{
					static_cast<::std::size_t>(to_last - to_first) /
					native_vector_size};
				::std::size_t remaining_blocks{
					source_block_count < destination_block_count
						? source_block_count
						: destination_block_count};
				// Compute the common bounded block count once for AVX-512. Rechecking
				// two pointer differences after every committed 64-byte vector made
				// Clang retain two dependent countdown chains. The minimum proves that
				// every remaining load and store fits both ranges; a matching block is
				// still left uncommitted for the scalar first-match suffix. AVX2 and
				// SSE2 deliberately retain their pointer-bound loop below: their
				// shorter blocks do not amortize this quotient setup on small ranges.
				for (; remaining_blocks != 0u; --remaining_blocks)
#else
				for (;;)
#endif
				{
#if !(defined(FAST_IO_DETAIL_X86_VECTOR512) && defined(__AVX512BW__) && \
	  FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpb512_mask))
					::std::size_t const from_size{
						static_cast<::std::size_t>(from_last - from_first)};
					::std::size_t const to_size{
						static_cast<::std::size_t>(to_last - to_first)};
					if (native_vector_size > from_size ||
						native_vector_size > to_size)
					{
						break;
					}
#endif
					native_u8_vector source;
					::fast_io::freestanding::my_memcpy(
						__builtin_addressof(source), from_first, native_vector_size);
#if defined(FAST_IO_DETAIL_X86_VECTOR512) && defined(__AVX512BW__) && \
	FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpb512_mask)
					// The AVX-512 comparison builtin requires a plain-char vector,
					// although equality itself is independent of byte signedness.
					// These bit-casts retain the unsigned source and delimiter bit
					// patterns exactly; no value conversion can alter a high-bit lane.
					native_char_vector const source_bits{
						__builtin_bit_cast(native_char_vector, source)};
					native_char_vector const delimiter_bits{
						__builtin_bit_cast(native_char_vector, delimiters)};
					unsigned long long const match_mask{
						static_cast<unsigned long long>(
							__builtin_ia32_ucmpb512_mask(
								source_bits, delimiter_bits, 0, ~0ULL))};
#else
					auto const compared{source == delimiters};
					// GCC requires the exact plain-char vector ABI type for each
					// pmovmskb builtin; the bit-cast preserves every comparison bit.
					native_char_vector const matches{
						__builtin_bit_cast(native_char_vector, compared)};
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
					unsigned int const match_mask{static_cast<unsigned int>(
						__builtin_ia32_pmovmskb256(matches))};
#else
					unsigned int const match_mask{static_cast<unsigned int>(
						__builtin_ia32_pmovmskb128(matches))};
#endif
#endif
					// The range checks prove that the selected 64-byte AVX-512BW,
					// 32-byte AVX2, or 16-byte SSE2 iteration cannot cross either
					// bound.  AVX-512 produces its predicate directly in a k-mask;
					// AVX2/SSE2 first produce canonical byte predicates and then
					// reduce their sign bits with movemask.  In either representation,
					// mask == 0 iff every lane is plain and the whole block may be
					// committed. An AVX2 match with at least eight preceding bytes
					// can commit them with two fixed-size stores. Short matches
					// and other targets leave the matching block to the scalar tail.
					if (match_mask != 0u)
					{
#if !defined(__AVX2__) && defined(__clang__) && \
	!(defined(__AVX512F__) && defined(__AVX512BW__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpb512_mask))
						if constexpr (expands_crlf)
						{
							if (match_mask == 0xffffu && to_size >= 32u)
							{
								// The existing predicate proves all sixteen units expand into complete pairs.
								constexpr unsigned char pair[]{static_cast<unsigned char>(::fast_io::char_literal_v<u8'\r', char_type>),
															   static_cast<unsigned char>(::fast_io::char_literal_v<u8'\n', char_type>)};
								using words [[gnu::vector_size(16)]] = unsigned short;
								auto const block{words{} + __builtin_bit_cast(unsigned short, pair)};
								::fast_io::freestanding::my_memcpy(to_first, __builtin_addressof(block), 16u);
								::fast_io::freestanding::my_memcpy(to_first + 16u, __builtin_addressof(block), 16u);
								from_first += 16u;
								to_first += 32u;
								continue;
							}
						}
#endif
						if constexpr (native_vector_size == 32u)
						{
							if ((match_mask & 0xffu) == 0u)
							{
								auto const count{static_cast<::std::size_t>(::std::countr_zero(match_mask))};
								if (count >= 16u)
								{
									copy_matched_prefix<16>(source, from_first, to_first, count);
								}
								else
								{
									copy_matched_prefix<8>(source, from_first, to_first, count);
								}
								return {from_first + count, to_first + count};
							}
						}
						break;
					}
					::fast_io::freestanding::my_memcpy(
						to_first, __builtin_addressof(source), native_vector_size);
					from_first += native_vector_size;
					to_first += native_vector_size;
				}
#else
				// The portable word kernel preserves the same all-or-nothing commit
				// proof for targets without a native 16-byte any-match reduction and
				// leaves every sub-word tail to the scalar postcondition loop.
				constexpr ::std::size_t word_size{sizeof(::std::size_t)};
				constexpr unsigned char byte_max{
					::std::numeric_limits<unsigned char>::max()};
				constexpr ::std::size_t ones{
					::std::numeric_limits<::std::size_t>::max() / byte_max};
				constexpr ::std::size_t highs{ones * (byte_max / 2u + 1u)};
				::std::size_t const repeated{
					ones * static_cast<unsigned char>(delimiter)};

				for (;;)
				{
					::std::size_t const from_size{
						static_cast<::std::size_t>(from_last - from_first)};
					::std::size_t const to_size{
						static_cast<::std::size_t>(to_last - to_first)};
					if (word_size * 2u > from_size || word_size * 2u > to_size)
					{
						break;
					}

					::std::size_t first_word;
					::std::size_t second_word;
					::fast_io::freestanding::my_memcpy(
						__builtin_addressof(first_word), from_first, word_size);
					::fast_io::freestanding::my_memcpy(
						__builtin_addressof(second_word), from_first + word_size,
						word_size);
					::std::size_t const first_match{first_word ^ repeated};
					::std::size_t const second_match{second_word ^ repeated};
					::std::size_t const match_mask{
						((first_match - ones) & ~first_match & highs) |
						((second_match - ones) & ~second_match & highs)};
					if (match_mask != 0u)
					{
						break;
					}
					::fast_io::freestanding::my_memcpy(
						to_first, __builtin_addressof(first_word), word_size);
					::fast_io::freestanding::my_memcpy(
						to_first + word_size, __builtin_addressof(second_word),
						word_size);
					from_first += word_size * 2u;
					to_first += word_size * 2u;
				}
#endif
			}
			else if constexpr (::fast_io::details::eol_vector_plain_copy<char_type>)
			{
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
				if constexpr (sizeof(char_type) == 2u && contracts_crlf)
				{
					if (from_last - from_first >= 256 && to_last - to_first >= 128)
					{
						// This matching group already has enough CRs to amortize compaction.
						if (::fast_io::details::eol_copy_plain_groups<false, true>(
								from_first, from_last, to_first, to_last, delimiter))
						{
							bool terminal{};
							::fast_io::details::eol_contract_words<to_scheme>(
								from_first, from_last, to_first, to_last, terminal);
						}
					}
					else
					{
						::fast_io::details::eol_copy_plain_groups<false>(
							from_first, from_last, to_first, to_last, delimiter);
					}
				}
				else
#endif
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
					if constexpr (sizeof(char_type) == 4u && expands_crlf)
				{
					// Reuse the delimiter mask at the end of the plain run.
					if (::fast_io::details::eol_copy_plain_groups<false, true>(
							from_first, from_last, to_first, to_last, delimiter))
					{
						::fast_io::details::eol_expand_dwords(from_first, from_last, to_first, to_last, delimiter);
					}
				}
				else if constexpr (sizeof(char_type) == 4u && contracts_crlf)
				{
					if (from_last - from_first >= 256 && to_last - to_first >= 128)
					{
						// The current vector proves the dense block before dispatch.
						if (::fast_io::details::eol_copy_plain_groups<false, true>(
								from_first, from_last, to_first, to_last, delimiter))
						{
							bool terminal{};
							::fast_io::details::eol_contract_dwords<from_scheme, to_scheme>(
								from_first, from_last, to_first, to_last, terminal);
						}
					}
					else
					{
						::fast_io::details::eol_copy_plain_groups<false>(
							from_first, from_last, to_first, to_last, delimiter);
					}
				}
				else
#endif
					::fast_io::details::eol_copy_plain_groups<false>(
						from_first, from_last, to_first, to_last, delimiter);
			}
		}

		while (from_first != from_last && to_first != to_last &&
			   *from_first != delimiter)
		{
			*to_first = *from_first;
			++from_first;
			++to_first;
		}
		return {from_first, to_first};
	}

	/** @brief Derives the process status from the remaining bounded source range. */
	inline static constexpr ::fast_io::basic_transcode_process_result<char_type, char_type>
	process_result(char_type const *from_next, char_type const *from_last,
				   char_type *to_next) noexcept
	{
		return {from_next, to_next,
				from_next == from_last
					? ::fast_io::transcode_step_status::need_input
					: ::fast_io::transcode_step_status::need_output};
	}

	/** @brief Emits the single code unit retained across a bounded call boundary. */
	inline constexpr ::fast_io::basic_transcode_drain_result<char_type>
	drain(char_type *to_first, char_type *to_last) noexcept
	{
		if constexpr (!(expands_crlf || contracts_crlf))
		{
			// Formal invariant: every other EOL mapping consumes and emits one code
			// unit in the same process step, so process never creates drain state.
			return {to_first, ::fast_io::transcode_drain_status::complete};
		}
		else
		{
			// A pending LF completes an earlier CR insertion; a pending CR from CRLF
			// contraction becomes literal when no following LF is available.
			if (!pending_character)
			{
				// No expansion or contraction state remains to be emitted.
				return {to_first, ::fast_io::transcode_drain_status::complete};
			}
			if (to_first == to_last)
			{
				// Preserve pending state until the caller supplies writable capacity.
				return {to_first, ::fast_io::transcode_drain_status::need_output};
			}
			if constexpr (expands_crlf)
			{
				// Complete the LF half of an earlier CRLF expansion.
				*to_first = ::fast_io::char_literal_v<u8'\n', char_type>;
			}
			else
			{
				// Emit an unmatched CR retained by CRLF contraction.
				*to_first = ::fast_io::char_literal_v<u8'\r', char_type>;
			}
			pending_character = false;
			return {to_first + 1, ::fast_io::transcode_drain_status::complete};
		}
	}

	/**
	 * @brief Converts the next bounded window after the driver resolves the retained unit.
	 * @details In the scalar expansion loop, the number of writable slots equals
	 * the distance to the source limit plus slack. Writing the additional LF
	 * spends one slot from slack or retreats that limit by one code unit.
	 * In a contraction, two source units can emit one output unit. Consuming a
	 * pair extends the limit by one when the destination originally bounded it.
	 */
	template <bool Accelerate, bool Packed = false>
	inline constexpr ::fast_io::basic_transcode_process_result<char_type, char_type>
	process_impl(char_type const *from_first, char_type const *from_last,
				 char_type *to_first, char_type *to_last) noexcept
	{
		if constexpr (expands_crlf)
		{
			// Expand each source newline to CRLF, retaining a split trailing LF.
			constexpr char_type from_character{
				::fast_io::char_literal_v < from_scheme == eol_scheme::lf ? u8'\n' : u8'\r', char_type > };

#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
			if constexpr (Packed)
			{
				::fast_io::details::eol_dense_blocks<from_scheme, to_scheme>(
					from_first, from_last, to_first, to_last);
			}
#endif
			if constexpr (!Accelerate)
			{
				if (from_first == from_last || to_first == to_last)
				{
					return process_result(from_first, from_last, to_first);
				}

				// The writable slots equal the remaining common extent plus slack.
				auto const input{from_last - from_first};
				auto const output{to_last - to_first};
				auto const common{input < output ? input : output};
				auto limit{from_first + common};
				auto slack{output - common};
				while (from_first != limit)
				{
					auto const value{*from_first++};
					if (value != from_character)
					{
						*to_first++ = value;
						continue;
					}
					*to_first++ = ::fast_io::char_literal_v<u8'\r', char_type>;
					if (slack != 0)
					{
						--slack;
					}
					else if (from_first == limit)
					{
						pending_character = true;
						break;
					}
					else
					{
						--limit;
					}
					*to_first++ = ::fast_io::char_literal_v<u8'\n', char_type>;
				}
				return process_result(from_first, from_last, to_first);
			}
			else
			{
				while (from_first != from_last && to_first != to_last)
				{
					auto const copied{transform_prefix<true>(from_first, from_last, to_first, to_last, from_character)};
					from_first = copied.from_next;
					to_first = copied.to_next;
					if (from_first == from_last || to_first == to_last)
					{
						break;
					}
					++from_first;
					*to_first = ::fast_io::char_literal_v<u8'\r', char_type>;
					++to_first;
					if (to_first == to_last)
					{
						// Remember that the LF half must lead the next process/drain call.
						pending_character = true;
						break;
					}
					*to_first = ::fast_io::char_literal_v<u8'\n', char_type>;
					++to_first;
				}
			}
		}
		else if constexpr (contracts_crlf)
		{
			// Contract CRLF pairs while preserving unmatched CR code units.
			constexpr char_type to_character{
				::fast_io::char_literal_v < to_scheme == eol_scheme::lf ? u8'\n' : u8'\r', char_type > };

#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
			if constexpr (Packed)
			{
				::fast_io::details::eol_dense_blocks<from_scheme, to_scheme>(
					from_first, from_last, to_first, to_last);
			}
#endif
			if constexpr (!Accelerate)
			{
				if (from_first == from_last || to_first == to_last)
				{
					return process_result(from_first, from_last, to_first);
				}

				// Consuming two source units permits one additional unit in an output-limited run.
				auto const input{from_last - from_first};
				auto const output{to_last - to_first};
				auto const common{input < output ? input : output};
				auto limit{from_first + common};
				constexpr auto cr{::fast_io::char_literal_v<u8'\r', char_type>};
				constexpr auto lf{::fast_io::char_literal_v<u8'\n', char_type>};
				while (from_first != limit)
				{
					auto value{*from_first++};
					if (value == cr)
					{
						if (from_first == from_last)
						{
							pending_character = true;
							break;
						}
						if (*from_first == lf)
						{
							++from_first;
							if (limit != from_last)
							{
								++limit;
							}
							value = to_character;
						}
					}
					*to_first++ = value;
				}
				return process_result(from_first, from_last, to_first);
			}
			else
			{
				while (from_first != from_last && to_first != to_last)
				{
					constexpr auto delimiter{::fast_io::char_literal_v<u8'\r', char_type>};
					auto const copied{transform_prefix<true>(from_first, from_last, to_first, to_last, delimiter)};
					from_first = copied.from_next;
					to_first = copied.to_next;
					if (from_first == from_last || to_first == to_last)
					{
						break;
					}
					++from_first;
					if (from_first == from_last)
					{
						// Retain a trailing CR until more input or terminal drain.
						pending_character = true;
						break;
					}
					// Source lookahead is available even if only one output slot remains.
					bool const paired{*from_first == ::fast_io::char_literal_v<u8'\n', char_type>};
					from_first += static_cast<unsigned>(paired);
					*to_first++ = paired ? to_character : delimiter;
				}
			}
		}
		else if constexpr ((from_scheme == eol_scheme::lf &&
							to_scheme == eol_scheme::cr) ||
						   (from_scheme == eol_scheme::cr &&
							to_scheme == eol_scheme::lf))
		{
			// Substitute single-unit LF and CR conventions without expansion.
			constexpr bool from_cr{from_scheme == eol_scheme::cr};
			constexpr char_type from_character{
				from_cr ? ::fast_io::char_literal_v<u8'\r', char_type>
						: ::fast_io::char_literal_v<u8'\n', char_type>};
			constexpr char_type to_character{
				from_cr ? ::fast_io::char_literal_v<u8'\n', char_type>
						: ::fast_io::char_literal_v<u8'\r', char_type>};
			if (from_first == from_last || to_first == to_last)
			{
				return process_result(from_first, from_last, to_first);
			}
			// One input unit always emits one output unit. A single common bound
			// lets the compiler vectorize the replacement independently of density.
			::std::size_t const source_size{static_cast<::std::size_t>(from_last - from_first)};
			::std::size_t const destination_size{static_cast<::std::size_t>(to_last - to_first)};
			::std::size_t const count{source_size < destination_size ? source_size : destination_size};
#if ((defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	 defined(__SSE2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128)) ||                       \
	((defined(__aarch64__) || defined(__arm64__)) && defined(__ARM_NEON) && (defined(__GNUC__) || defined(__clang__)))
			if constexpr (::fast_io::details::eol_vector_plain_copy<char_type>)
			{
				constexpr auto bytes{::fast_io::details::eol_plain_vector_bytes};
				constexpr auto lanes{bytes / sizeof(char_type)};
				if (!__builtin_is_constant_evaluated() && count - lanes <= lanes)
				{
					// A destination inside the source's rightward suffix needs the scalar forward order.
					auto const distance{reinterpret_cast<::std::uintptr_t>(to_first) -
										reinterpret_cast<::std::uintptr_t>(from_first)};
					if (distance == 0u || distance >= count * sizeof(char_type))
					{
						using unit = ::std::make_unsigned_t<char_type>;
						using vector [[gnu::vector_size(bytes)]] = unit;
						vector const delimiter{vector{} + static_cast<unit>(from_character)};
						vector const delta{vector{} + static_cast<unit>(from_character ^ to_character)};
						vector head;
						::fast_io::freestanding::my_memcpy(__builtin_addressof(head), from_first, bytes);
						head ^= __builtin_bit_cast(vector, head == delimiter) & delta;
						if (count == lanes)
						{
							::fast_io::freestanding::my_memcpy(to_first, __builtin_addressof(head), bytes);
						}
						else
						{
							// The two snapshots cover the full extent without reading beyond it.
							auto const offset{count - lanes};
							vector tail;
							::fast_io::freestanding::my_memcpy(__builtin_addressof(tail), from_first + offset, bytes);
							tail ^= __builtin_bit_cast(vector, tail == delimiter) & delta;
							::fast_io::freestanding::my_memcpy(to_first, __builtin_addressof(head), bytes);
							::fast_io::freestanding::my_memcpy(to_first + offset, __builtin_addressof(tail), bytes);
						}
						return process_result(from_first + count, from_last, to_first + count);
					}
				}
			}
#endif
			for (::std::size_t i{}; i != count; ++i)
			{
				char_type const ch{from_first[i]};
				to_first[i] = ch == from_character ? to_character : ch;
			}
			from_first += count;
			to_first += count;
		}
		else if constexpr ((from_scheme == eol_scheme::lf &&
							to_scheme == eol_scheme::nl) ||
						   (from_scheme == eol_scheme::nl &&
							to_scheme == eol_scheme::lf))
		{
			// Substitute between ASCII LF and the execution-set NL character.
			constexpr bool from_nl{from_scheme == eol_scheme::nl};
			constexpr char_type from_character{
				from_nl
					? ::fast_io::details::execution_newline_literal<char_type>()
					: ::fast_io::char_literal_v<u8'\n', char_type>};
			constexpr char_type to_character{
				from_nl
					? ::fast_io::char_literal_v<u8'\n', char_type>
					: ::fast_io::details::execution_newline_literal<char_type>()};
			while (from_first != from_last && to_first != to_last)
			{
				// Preserve ordinary runs and rewrite exactly one delimiter per step.
				auto const copied{transform_prefix<Accelerate>(
					from_first, from_last, to_first, to_last, from_character)};
				from_first = copied.from_next;
				to_first = copied.to_next;
				if (from_first == from_last || to_first == to_last)
				{
					break;
				}
				*to_first = to_character;
				++from_first;
				++to_first;
			}
		}
		else
		{
			if (from_first == from_last || to_first == to_last)
			{
				// Identity conversion has no state to drain. Preserve the appropriate need-input/need-output status while
				// avoiding subtraction and pointer advancement on a valid all-null empty range.
				return process_result(from_first, from_last, to_first);
			}
			// The protocol does not require disjoint source and destination ranges.
			// Therefore the copied prefix has snapshot semantics even when either
			// range begins inside the other: overlapped_copy uses a temporary during
			// constant evaluation and memmove at run time. Exact in-place identity
			// needs no copy, but both cursors still advance by the maximal common
			// extent selected by the two independent bounds.
			::std::size_t const from_size{
				static_cast<::std::size_t>(from_last - from_first)};
			::std::size_t const to_size{
				static_cast<::std::size_t>(to_last - to_first)};
			::std::size_t const copy_size{
				from_size < to_size ? from_size : to_size};
			if (from_first == to_first)
			{
				to_first += copy_size;
			}
			else if (__builtin_is_constant_evaluated())
			{
				to_first = ::fast_io::freestanding::overlapped_copy(
					from_first, from_first + copy_size, to_first);
			}
			else
			{
				// The bounds above prove a nonempty copy, including overlapping ranges.
				auto const bytes{copy_size * sizeof(char_type)};
				if constexpr (sizeof(char_type) == 1u && ::fast_io::details::eol_vector_plain_copy<char_type>)
				{
					if (bytes - 16u <= 16u)
					{
						// Snapshot both halves before either store to preserve overlapping copy.
						unsigned char head[16];
						::fast_io::freestanding::my_memcpy(head, from_first, 16u);
						copy_matched_prefix<16>(head, from_first, to_first, copy_size);
						return process_result(from_first + copy_size, from_last, to_first + copy_size);
					}
				}
				::fast_io::freestanding::my_memmove(to_first, from_first, bytes);
				to_first += copy_size;
			}
			from_first += copy_size;
		}
		return process_result(from_first, from_last, to_first);
	}

public:
	/** @brief Converts as much source as bounded destination capacity permits. */
	inline constexpr ::fast_io::basic_transcode_process_result<char_type, char_type>
	process(char_type const *from_first, char_type const *from_last,
			char_type *to_first, char_type *to_last) noexcept
	{
		if constexpr (expands_crlf || contracts_crlf)
		{
			// Complete the retained token before sampling the current live window.
			if (pending_character)
			{
				if (to_first == to_last || (contracts_crlf && from_first == from_last))
				{
					return process_result(from_first, from_last, to_first);
				}
				if constexpr (expands_crlf)
				{
					*to_first++ = ::fast_io::char_literal_v<u8'\n', char_type>;
				}
				else
				{
					bool const paired{*from_first == ::fast_io::char_literal_v<u8'\n', char_type>};
					from_first += static_cast<unsigned>(paired);
					constexpr auto contracted{::fast_io::char_literal_v < to_scheme == eol_scheme::lf ? u8'\n' : u8'\r', char_type > };
					*to_first++ = paired ? contracted : ::fast_io::char_literal_v<u8'\r', char_type>;
				}
				pending_character = false;
			}
		}

#if defined(__GNUC__) && !defined(__clang__) && defined(__SSE2__) && !defined(__AVX2__) && !defined(FAST_IO_DETAIL_EOL_PACKED_BYTES) && \
	(defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC)
		if constexpr (sizeof(char_type) == 1u && expands_crlf && ::fast_io::details::eol_vector_plain_copy<char_type>)
		{
			constexpr auto selected{::fast_io::char_literal_v < from_scheme == eol_scheme::lf ? u8'\n' : u8'\r', char_type > };
			// GCC retains the extra condition in the SSE back edge. Test the uniform path once per bounded window.
			if (!__builtin_is_constant_evaluated() && from_first != from_last && to_first != to_last &&
				from_last - from_first >= 32 && to_last - to_first >= 64 && *from_first == selected)
			{
				::fast_io::details::eol_expand_uniform_prefix(from_first, from_last, to_first, to_last, selected);
				if (from_first == from_last || to_first == to_last)
				{
					return process_result(from_first, from_last, to_first);
				}
			}
		}
#endif

#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT) || (defined(FAST_IO_DETAIL_EOL_PACKED_BYTES) && !defined(__AVX2__))
		if constexpr (sizeof(char_type) == 1u && ::fast_io::details::eol_vector_plain_copy<char_type> &&
#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT)
					  contracts_crlf)
#else
					  expands_crlf)
#endif
		{
			if (!__builtin_is_constant_evaluated() && from_first != from_last && to_first != to_last)
			{
				constexpr auto delimiter{::fast_io::char_literal_v < from_scheme == eol_scheme::lf ? u8'\n' : u8'\r', char_type > };
				auto const readable{from_last - from_first};
				auto const writable{to_last - to_first};
				auto const common{readable < writable ? readable : writable};
				if (common >= 16 && common <= 32)
				{
					// Two overlapping snapshots cover exactly the supplied prefix.
					// Proving the complete range is plain makes the two stores exact.
					using bytes [[gnu::vector_size(16)]] = char;
					constexpr bytes needle{bytes{} + static_cast<char>(delimiter)};
					auto const tail_offset{common - 16};
					bytes head, tail;
					::fast_io::freestanding::my_memcpy(__builtin_addressof(head), from_first, 16u);
					::fast_io::freestanding::my_memcpy(__builtin_addressof(tail), from_first + tail_offset, 16u);
					auto const match{__builtin_bit_cast(bytes, (head == needle) | (tail == needle))};
					if (__builtin_ia32_pmovmskb128(match) == 0)
					{
						::fast_io::freestanding::my_memcpy(to_first, __builtin_addressof(head), 16u);
						::fast_io::freestanding::my_memcpy(to_first + tail_offset, __builtin_addressof(tail), 16u);
						return process_result(from_first + common, from_last, to_first + common);
					}
					if constexpr (expands_crlf)
					{
						if (readable == 32 && writable >= 64 &&
							static_cast<unsigned>(__builtin_ia32_pmovmskb128(
								__builtin_bit_cast(bytes, (head == needle) & (tail == needle)))) == 0xffffu)
						{
							// Both full source vectors consist entirely of this delimiter.
							constexpr char cr{::fast_io::char_literal_v<u8'\r', char>};
							constexpr char lf{::fast_io::char_literal_v<u8'\n', char>};
							constexpr char pairs[16]{cr, lf, cr, lf, cr, lf, cr, lf, cr, lf, cr, lf, cr, lf, cr, lf};
							for (unsigned i{}; i != 64u; i += 16u)
							{
								::fast_io::freestanding::my_memcpy(to_first + i, __builtin_addressof(pairs), 16u);
							}
							return {from_last, to_first + 64u, transcode_step_status::need_input};
						}
					}
				}
				if constexpr (expands_crlf)
				{
					// Repeated delimiters emit complete pairs without shuffling.
					if (*from_first == delimiter)
					{
						::fast_io::details::eol_expand_uniform_prefix(from_first, from_last, to_first, to_last, delimiter);
						if (from_first == from_last || to_first == to_last)
						{
							return process_result(from_first, from_last, to_first);
						}
					}
					// After the uniform prefix, a tiny changed destination needs the split-pair state.
					if (to_last - to_first < 32)
					{
						return process_impl<false>(from_first, from_last, to_first, to_last);
					}
				}
				// A single common capacity bounds the unchanged run. No packing
				// path is visited when the group comparison finds only plain text.
				::fast_io::details::eol_copy_plain_groups<false>(from_first, from_last, to_first, to_last, delimiter);
				if (from_last - from_first >= 16 && to_last - to_first >= 16)
				{
#if defined(FAST_IO_DETAIL_EOL_SSE2_COMPACT)
					::fast_io::details::eol_contract_fixed_sse2<to_scheme>(from_first, from_last, to_first, to_last);
#else
					::fast_io::details::eol_expand_legacy_bytes<from_scheme>(from_first, from_last, to_first, to_last);
#endif
				}
				return process_impl<false>(from_first, from_last, to_first, to_last);
			}
		}
#endif

		if constexpr (sizeof(char_type) != 1u && ::fast_io::details::eol_vector_plain_copy<char_type> &&
					  (expands_crlf || contracts_crlf))
		{
			constexpr auto selected{::fast_io::char_literal_v < from_scheme == eol_scheme::lf ? u8'\n' : u8'\r', char_type > };
			if (!__builtin_is_constant_evaluated())
			{
				if (from_first != from_last && to_first != to_last)
				{
					auto const writable{to_last - to_first};
					if (writable < 128 || from_last - from_first < 64)
					{
						if (*from_first != selected)
						{
							::fast_io::details::eol_copy_plain_groups<false>(
								from_first, from_last, to_first, to_last, selected);
						}
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
						if constexpr (expands_crlf && sizeof(char_type) == 4u)
						{
							// A full group needs at most two output slots per input unit.
							if (from_last - from_first >= 4 && to_last - to_first >= 8)
							{
								::fast_io::details::eol_expand_dwords(
									from_first, from_last, to_first, to_last, selected);
							}
						}
						else
#endif
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
							if constexpr (expands_crlf && sizeof(char_type) == 2u)
						{
							// One input word can commit two complete output words.
							constexpr ::std::ptrdiff_t group{sizeof(::std::uint_least64_t) / sizeof(char_type)};
							if (from_last - from_first >= group && to_last - to_first >= 2 * group &&
								*from_first == selected)
							{
								::fast_io::details::eol_expand_uniform_prefix(from_first, from_last, to_first, to_last, selected);
							}
						}
#endif
#if !defined(FAST_IO_DETAIL_EOL_DWORDS)
						else if constexpr (expands_crlf)
						{
							// A native word comparison proves a complete group of repeated pairs.
							constexpr ::std::ptrdiff_t group{sizeof(::std::uint_least64_t) / sizeof(char_type)};
							if (from_last - from_first >= group && writable >= 2 * group)
							{
								::fast_io::details::eol_expand_uniform_prefix(from_first, from_last, to_first, to_last, selected);
							}
						}
#endif
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
						if constexpr (contracts_crlf && sizeof(char_type) == 4u)
						{
							// The worker preserves an unresolved CR at the supplied input boundary.
							if (from_last - from_first >= 8 && to_last - to_first >= 8)
							{
								::fast_io::details::eol_contract_dwords<from_scheme, to_scheme>(
									from_first, from_last, to_first, to_last, pending_character);
							}
						}
#endif
					}
					else if (::fast_io::details::eol_wide_sparse<false>(
								 from_first, from_last, selected))
					{
						return process_impl<true>(from_first, from_last, to_first, to_last);
					}
					else if constexpr (expands_crlf)
					{
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
						if constexpr (sizeof(char_type) == 4u)
						{
							::fast_io::details::eol_expand_dwords(from_first, from_last, to_first, to_last, selected);
						}
						else
#endif
						// A repeated newline prefix expands directly into complete pairs.
						{
							if (*from_first == selected)
							{
								::fast_io::details::eol_expand_uniform_prefix(
									from_first, from_last, to_first, to_last, selected);
							}
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
							if constexpr (sizeof(char_type) == 2u)
							{
								// This path already rejected the sparse 32-unit sample.
								if (from_last - from_first >= 8 && to_last - to_first >= 16)
								{
									::fast_io::details::eol_expand_shuffle_run<from_scheme>(
										from_first, from_last, to_first, to_last, pending_character);
								}
							}
#endif
						}
					}
#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
					else if constexpr (sizeof(char_type) == 2u && contracts_crlf)
					{
						::fast_io::details::eol_contract_words<to_scheme>(
							from_first, from_last, to_first, to_last, pending_character);
					}
#endif
#if defined(FAST_IO_DETAIL_EOL_DWORDS)
					else if constexpr (sizeof(char_type) == 4u && contracts_crlf)
					{
						::fast_io::details::eol_contract_dwords<from_scheme, to_scheme>(
							from_first, from_last, to_first, to_last, pending_character);
					}
#endif
				}
				return process_impl<false>(from_first, from_last, to_first, to_last);
			}
		}

#if defined(FAST_IO_DETAIL_EOL_PACKED_BYTES)
		if constexpr (sizeof(char_type) == 1u && (contracts_crlf
#if defined(FAST_IO_DETAIL_EOL_PACKED_EXPANSION)
												  || expands_crlf
#endif
												  ))
		{
			// A contraction's full input group fits a single vector of output.
			constexpr auto group{contracts_crlf ? 16 : 32};
			if (!__builtin_is_constant_evaluated() && from_first != from_last && to_first != to_last &&
				from_last - from_first >= group && to_last - to_first >= group)
			{
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
				// A delimiter-free terminal vector needs neither the packed loop nor its scalar suffix.
				if (from_last - from_first == 32 && to_last - to_first >= 32)
				{
					using bytes [[gnu::vector_size(32)]] = char;
					constexpr auto delimiter{::fast_io::char_literal_v <
														 from_scheme ==
													 eol_scheme::lf
												 ? u8'\n'
												 : u8'\r',
											 char_type > };
					bytes source, needle{};
					needle += static_cast<char>(delimiter);
					::fast_io::freestanding::my_memcpy(__builtin_addressof(source), from_first, 32u);
					if (__builtin_ia32_pmovmskb256(__builtin_bit_cast(bytes, source == needle)) == 0)
					{
						::fast_io::freestanding::my_memcpy(to_first, __builtin_addressof(source), 32u);
						return process_result(from_last, from_last, to_first + 32u);
					}
				}
#endif
				return process_impl<false, true>(from_first, from_last, to_first, to_last);
			}
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
			// Packed admission above covers every span large enough for an AVX2 prefix.
			return process_impl<false>(from_first, from_last, to_first, to_last);
#endif
		}
#if defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256)
		else
#endif
#elif (defined(__x86_64__) || defined(__i386__)) && !defined(__arm64ec__) && !defined(_M_ARM64EC) && \
	defined(__AVX2__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb256) &&                          \
	!(defined(__AVX512F__) && defined(__AVX512BW__) && FAST_IO_HAS_BUILTIN(__builtin_ia32_ucmpb512_mask))
		if constexpr (sizeof(char_type) == 1u && (expands_crlf || contracts_crlf))
		{
			// One bounded sample per process call avoids per-delimiter vector probes on short lines.
			if (!__builtin_is_constant_evaluated() && from_first != from_last && to_first != to_last &&
				from_last - from_first >= 32 && to_last - to_first >= 32)
			{
				using bytes [[gnu::vector_size(32)]] = char;
				bytes source, delimiters{};
				constexpr auto delimiter{::fast_io::char_literal_v < from_scheme == eol_scheme::lf ? u8'\n' : u8'\r', char_type > };
				delimiters += static_cast<char>(delimiter);
				::fast_io::freestanding::my_memcpy(__builtin_addressof(source), from_first, 32u);
				auto const mask{static_cast<unsigned>(__builtin_ia32_pmovmskb256(__builtin_bit_cast(bytes, source == delimiters)))};
				if (::std::popcount(mask) > 3)
				{
					return process_impl<false>(from_first, from_last, to_first, to_last);
				}
			}
		}
#endif
			return process_impl<true>(from_first, from_last, to_first, to_last);
	}

	/** @brief Nonterminally emits any pending split newline code unit. */
	inline constexpr ::fast_io::basic_transcode_drain_result<char_type>
	sync_flush(char_type *to_first, char_type *to_last) noexcept
	{
		return drain(to_first, to_last);
	}

	/** @brief Terminally emits any pending expansion or unmatched CR. */
	inline constexpr ::fast_io::basic_transcode_drain_result<char_type>
	finish(char_type *to_first, char_type *to_last) noexcept
	{
		return drain(to_first, to_last);
	}
};

/** @brief Exposes bounded newline processing through the transcode process CPO. */
template <::std::integral char_type, eol_scheme from_scheme, eol_scheme to_scheme>
inline constexpr ::fast_io::basic_transcode_process_result<char_type, char_type>
transcode_process_define(
	basic_eol<char_type, from_scheme, to_scheme> &engine,
	char_type const *from_first, char_type const *from_last,
	char_type *to_first, char_type *to_last) noexcept
{
	return engine.process(from_first, from_last, to_first, to_last);
}

/** @brief Exposes nonterminal newline drain through the sync-flush CPO. */
template <::std::integral char_type, eol_scheme from_scheme, eol_scheme to_scheme>
inline constexpr ::fast_io::basic_transcode_drain_result<char_type>
transcode_sync_flush_define(
	basic_eol<char_type, from_scheme, to_scheme> &engine,
	char_type *to_first, char_type *to_last) noexcept
{
	return engine.sync_flush(to_first, to_last);
}

/** @brief Exposes terminal newline drain through the finish CPO. */
template <::std::integral char_type, eol_scheme from_scheme, eol_scheme to_scheme>
inline constexpr ::fast_io::basic_transcode_drain_result<char_type>
transcode_finish_define(
	basic_eol<char_type, from_scheme, to_scheme> &engine,
	char_type *to_first, char_type *to_last) noexcept
{
	return engine.finish(to_first, to_last);
}

/** @brief Guarantees that every newline phase can progress with one output unit. */
template <::std::integral char_type, eol_scheme from_scheme, eol_scheme to_scheme>
inline constexpr ::std::size_t transcode_min_output_size_define(
	::fast_io::transcode_reserve_t<basic_eol<char_type, from_scheme, to_scheme>>,
	::fast_io::transcode_phase) noexcept
{
	return 1u;
}

/** @brief A split CRLF pair retains its pending code unit until the next process range or final drain. */
template <::std::integral Char, eol_scheme From, eol_scheme To>
inline constexpr ::std::true_type transcode_output_prefixes_define(transcode_reserve_t<basic_eol<Char, From, To>>) noexcept
{
	return {};
}

template <::std::integral Char, eol_scheme From, eol_scheme To>
inline constexpr ::std::size_t transcode_sync_boundary_define(
	basic_eol<Char, From, To> const &, Char const *first, Char const *last, ::std::size_t approx_pos) noexcept
{
	::std::size_t const total{static_cast<::std::size_t>(last - first)};
	if (approx_pos == 0u || approx_pos >= total)
	{
		return approx_pos < total ? approx_pos : total;
	}
	if (first[approx_pos - 1u] == static_cast<Char>(13) && first[approx_pos] == static_cast<Char>(10))
	{
		return approx_pos + 1u;
	}
	return approx_pos;
}

template <::std::integral Char, eol_scheme From, eol_scheme To>
inline constexpr ::std::size_t transcode_max_expansion_define(
	::fast_io::io_reserve_type_t<char, basic_eol<Char, From, To>>, ::std::size_t units) noexcept
{
	return units * 2u + 8u;
}

template <::std::integral Char, eol_scheme From, eol_scheme To>
inline constexpr basic_eol<Char, From, To> transcode_fresh_engine_define(basic_eol<Char, From, To> const &) noexcept
{
	return {};
}

using lf_to_crlf = basic_eol<char, eol_scheme::lf, eol_scheme::crlf>;
using crlf_to_lf = basic_eol<char, eol_scheme::crlf, eol_scheme::lf>;
using lf_to_cr = basic_eol<char, eol_scheme::lf, eol_scheme::cr>;
using cr_to_lf = basic_eol<char, eol_scheme::cr, eol_scheme::lf>;
using cr_to_crlf = basic_eol<char, eol_scheme::cr, eol_scheme::crlf>;
using crlf_to_cr = basic_eol<char, eol_scheme::crlf, eol_scheme::cr>;

using wlf_to_crlf = basic_eol<wchar_t, eol_scheme::lf, eol_scheme::crlf>;
using wcrlf_to_lf = basic_eol<wchar_t, eol_scheme::crlf, eol_scheme::lf>;

using u8lf_to_crlf = basic_eol<char8_t, eol_scheme::lf, eol_scheme::crlf>;
using u8crlf_to_lf = basic_eol<char8_t, eol_scheme::crlf, eol_scheme::lf>;

using u16lf_to_crlf = basic_eol<char16_t, eol_scheme::lf, eol_scheme::crlf>;
using u16crlf_to_lf = basic_eol<char16_t, eol_scheme::crlf, eol_scheme::lf>;

using u32lf_to_crlf = basic_eol<char32_t, eol_scheme::lf, eol_scheme::crlf>;
using u32crlf_to_lf = basic_eol<char32_t, eol_scheme::crlf, eol_scheme::lf>;

} // namespace fast_io::transcoders

#include "eol_normalize.h"

#undef FAST_IO_DETAIL_EOL_SSE2_COMPACT
#undef FAST_IO_DETAIL_EOL_SSE2_UNPAIRED
#undef FAST_IO_DETAIL_EOL_DWORDS
#undef FAST_IO_DETAIL_EOL_PACKED_EXPANSION
#undef FAST_IO_DETAIL_EOL_PACKED_BYTES
