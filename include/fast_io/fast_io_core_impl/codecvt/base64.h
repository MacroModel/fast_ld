#pragma once

namespace fast_io::transcoders
{
namespace details
{
/** @brief Publishes the wire alphabet as ASCII octets even on hosts with a different execution encoding. */
inline constexpr auto base64_alphabet = [] {
	::fast_io::freestanding::array<char, 64> result{};
	for (unsigned i{}; i != 64; ++i)
	{
		result[i] = static_cast<char>(i < 26u ? 65u + i : i < 52u ? 71u + i
													  : i < 62u   ? i - 4u
													  : i == 62u  ? 43u
																  : 47u);
	}
	return result;
}();

/** @brief Converts a Base64 alphabet byte to a sextet, using 255 for padding or an invalid symbol. */
inline constexpr auto base64_inverse = [] {
	::fast_io::freestanding::array<unsigned char, 256> table{};
	for (auto &v : table.element)
	{
		v = 255;
	}
	for (unsigned i{}; i != 64; ++i)
	{
		table[static_cast<unsigned char>(base64_alphabet[i])] = static_cast<unsigned char>(i);
	}
	return table;
}();

#include "base64_x86.h"

#if defined(__has_builtin)
#if __has_builtin(__builtin_shufflevector) && __has_builtin(__builtin_bit_cast) && __CHAR_BIT__ == 8 &&                 \
	defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__ || __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__) && \
	defined(__SIZEOF_INT__) && __SIZEOF_INT__ == 4 && (defined(__ARM_NEON) || defined(__wasm_simd128__) || defined(__ALTIVEC__) || defined(__riscv_vector) || defined(__loongarch_sx) || (defined(__s390x__) && defined(__VEC__)))
#define FAST_IO_BASE64_GROUP_SIMD
#if defined(__clang__) && defined(__ALTIVEC__)
using b64_octets __attribute__((ext_vector_type(16))) = unsigned char;
using b64_words __attribute__((ext_vector_type(4))) = unsigned;
#else
using b64_octets [[gnu::vector_size(16)]] = unsigned char;
using b64_words [[gnu::vector_size(16)]] = unsigned;
#endif

/** @brief Places the low byte of each numeric word in the first memory lane of its quartet. */
inline b64_octets base64_word_bytes(b64_octets bytes) noexcept
{
	if constexpr (::std::endian::native == ::std::endian::big)
	{
		return __builtin_shufflevector(bytes, bytes, 3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
	}
	return bytes;
}

/** @brief Turns twelve source octets into sixteen sextets and maps every lane to the RFC 4648 alphabet. */
inline void base64_encode_four(unsigned char const *src, char *dest) noexcept
{
	b64_octets data{};
	__builtin_memcpy(__builtin_addressof(data), src, 12);
	auto arranged{__builtin_shufflevector(data, data, 2, 1, 0, 12, 5, 4, 3, 12, 8, 7, 6, 12, 11, 10, 9, 12)};
	auto word{__builtin_bit_cast(b64_words, base64_word_bytes(arranged))};
	auto parts{((word >> 18u) & 63u) | ((word >> 4u) & 0x3f00u) | ((word << 10u) & 0x3f0000u) | (word << 24u)};
	auto x{base64_word_bytes(__builtin_bit_cast(b64_octets, parts))};
	x &= 63;
	auto ascii{x + 65 + ((x > 25) & 6) - ((x > 51) & 75) - ((x > 61) & 15) + ((x == 63) & 3)};
	__builtin_memcpy(dest, __builtin_addressof(ascii), 16);
}

/** @brief Validates sixteen unpadded symbols before storing their twelve decoded octets. */
inline bool base64_decode_four(char const *src, unsigned char *dest) noexcept
{
	b64_octets c;
	__builtin_memcpy(__builtin_addressof(c), src, 16);
	auto upper{__builtin_bit_cast(b64_octets, (c >= 65) & (c <= 90))};
	auto lower{__builtin_bit_cast(b64_octets, (c >= 97) & (c <= 122))};
	auto digit{__builtin_bit_cast(b64_octets, (c >= 48) & (c <= 57))};
	auto plus{__builtin_bit_cast(b64_octets, c == 43)};
	auto slash{__builtin_bit_cast(b64_octets, c == 47)};
	auto valid{__builtin_bit_cast(b64_words, upper | lower | digit | plus | slash)};
	if ((valid[0] & valid[1] & valid[2] & valid[3]) != ~0u)
	{
		return false;
	}
	auto sextets{(upper & (c - 65)) | (lower & (c - 71)) | (digit & (c + 4)) | (plus & 62) | (slash & 63)};
	auto s{__builtin_bit_cast(b64_words, base64_word_bytes(sextets))};
	auto word{((s & 63u) << 18u) | ((s & 0x3f00u) << 4u) | ((s >> 10u) & 0xfc0u) | (s >> 24u)};
	auto bytes{base64_word_bytes(__builtin_bit_cast(b64_octets, word))};
	auto packed{__builtin_shufflevector(bytes, bytes, 2, 1, 0, 6, 5, 4, 10, 9, 8, 14, 13, 12, 0, 0, 0, 0)};
	__builtin_memcpy(dest, __builtin_addressof(packed), 12);
	return true;
}
#endif
#endif
/**
 * @brief Checks the wire range on targets where a char can represent more than one octet.
 * @details Specialization on the character width makes this check free on eight-bit targets.
 */
template <typename Octet>
inline constexpr bool base64_is_wire_quartet(Octet a, Octet b, Octet c, Octet d) noexcept
{
	if constexpr (::std::numeric_limits<Octet>::digits > 8)
	{
		return (a | b | c | d) <= 255u;
	}
	return true;
}
} // namespace details

/**
 * @brief Encodes complete RFC 4648 quanta. Each three input bytes require four writable output bytes.
 * @details The ranges must be disjoint. Padding belongs to the terminal quantum. No terminator is
 * written. Each vector load and store stays inside its declared range, even at a page boundary.
 */
inline constexpr void base64_encode_blocks(unsigned char const *src, ::std::size_t groups, char *dest) noexcept
{
#if defined(FAST_IO_BASE64_X86_SIMD)
	if (groups >= 4 && !::std::is_constant_evaluated())
	{
#ifdef FAST_IO_BASE64_X86_VBMI
		for (; groups >= 16; groups -= 16, src += 48, dest += 64)
		{
			details::base64_vbmi_encode(src, dest);
		}
#endif
#ifdef FAST_IO_BASE64_X86_AVX2
		if (groups >= 18)
		{
			details::base64_x86_encode_eight(src, dest);
			groups -= 8;
			src += 24;
			dest += 32;
			for (; groups >= 18; groups -= 16, src += 48, dest += 64)
			{
				details::base64_x86_encode_middle(src, dest);
				details::base64_x86_encode_middle(src + 24, dest + 32);
			}
		}
		for (; groups >= 8; groups -= 8, src += 24, dest += 32)
		{
			details::base64_x86_encode_eight(src, dest);
		}
#endif
		for (; groups >= 4; groups -= 4, src += 12, dest += 16)
		{
			details::base64_x86_encode_four(src, dest);
		}
	}
#elif defined(FAST_IO_BASE64_GROUP_SIMD)
	if (!::std::is_constant_evaluated())
	{
		while (groups >= 4)
		{
			details::base64_encode_four(src, dest);
			src += 12;
			dest += 16;
			groups -= 4;
		}
	}
#endif
	for (; groups != 0; --groups, src += 3, dest += 4)
	{
		unsigned a{src[0] & 255u}, b{src[1] & 255u}, c{src[2] & 255u};
		// Every sextet comes from at most two octets, including on hosts with a 16-bit unsigned int.
		dest[0] = details::base64_alphabet[a >> 2u];
		dest[1] = details::base64_alphabet[((a & 3u) << 4u) | (b >> 4u)];
		dest[2] = details::base64_alphabet[((b & 15u) << 2u) | (c >> 6u)];
		dest[3] = details::base64_alphabet[c & 63u];
	}
}

/**
 * @brief Decodes consecutive complete unpadded RFC 4648 quanta and returns the number consumed.
 * @details Each four source characters require three writable destination bytes in disjoint storage.
 * Padding or an invalid character stops the operation before the affected quartet. The caller can
 * distinguish a legal canonical terminal quartet from malformed data without losing its input cursor.
 */
inline constexpr ::std::size_t base64_decode_blocks(char const *src, ::std::size_t groups, unsigned char *dest) noexcept
{
	::std::size_t done{};
#if defined(FAST_IO_BASE64_X86_SIMD)
	if (!::std::is_constant_evaluated())
	{
#ifdef FAST_IO_BASE64_X86_VBMI
		while (groups - done >= 16 && details::base64_vbmi_decode(src, dest))
		{
			src += 64;
			dest += 48;
			done += 16;
		}
#endif
#ifdef FAST_IO_BASE64_X86_AVX2
		while (groups - done >= 8 && details::base64_x86_decode_eight(src, dest))
		{
			src += 32;
			dest += 24;
			done += 8;
		}
#endif
		while (groups - done >= 4 && details::base64_x86_decode_four(src, dest))
		{
			src += 16;
			dest += 12;
			done += 4;
		}
	}
#elif defined(FAST_IO_BASE64_GROUP_SIMD)
	if (!::std::is_constant_evaluated())
	{
		while (groups - done >= 4 && details::base64_decode_four(src, dest))
		{
			src += 16;
			dest += 12;
			done += 4;
		}
	}
#endif
	for (; done < groups; ++done, src += 4, dest += 3)
	{
		if (!details::base64_is_wire_quartet(static_cast<unsigned char>(src[0]),
											 static_cast<unsigned char>(src[1]), static_cast<unsigned char>(src[2]),
											 static_cast<unsigned char>(src[3])))
		{
			break;
		}
		auto const &lut{details::base64_inverse};
		unsigned a{lut[static_cast<unsigned char>(src[0])]}, b{lut[static_cast<unsigned char>(src[1])]};
		unsigned c{lut[static_cast<unsigned char>(src[2])]}, d{lut[static_cast<unsigned char>(src[3])]};
		if ((a | b | c | d) >= 64u)
		{
			break;
		}
		dest[0] = static_cast<unsigned char>(((a << 2u) | (b >> 4u)) & 255u);
		dest[1] = static_cast<unsigned char>(((b << 4u) | (c >> 2u)) & 255u);
		dest[2] = static_cast<unsigned char>(((c << 6u) | d) & 255u);
	}
	return done;
}

/**
 * @brief Stateful bounded RFC 4648 Base64 streaming encoder satisfying `transcoder` and `async_step_transcoder`.
 * @details Retains at most two unfinished source octets across arbitrary stream or coroutine boundaries, emits
 *          complete 3-to-4 quanta via the SIMD `base64_encode_blocks` kernel, and writes canonical `=` padding
 *          only at terminal `finish()`. Non-terminal sync flushes are inert so framing boundaries never inject
 *          spurious mid-stream `=` padding.
 */
class base64_encode
{
	template <bool Input>
	friend constexpr ::std::true_type
		async_transcode_step_define(::fast_io::transcode_reserve_t<base64_encode>, ::std::bool_constant<Input>) noexcept
	{
		return {};
	}

	friend constexpr ::std::true_type
		transcode_inert_sync_flush_define(::fast_io::transcode_reserve_t<base64_encode>) noexcept
	{
		return {};
	}

	unsigned char carry[2]{};
	unsigned char used{};
	bool finished{};

public:
	using from_value_type = ::std::byte;
	using to_value_type = ::std::byte;

	constexpr bool is_block_aligned() const noexcept
	{
		return used == 0u && !finished;
	}

	constexpr basic_transcode_process_result<::std::byte, ::std::byte>
	process(::std::byte const *p, ::std::byte const *last, ::std::byte *out, ::std::byte *end) noexcept
	{
		if (p == last)
		{
			return {p, out, transcode_step_status::need_input};
		}
		if (used != 0u)
		{
			::std::size_t const avail{static_cast<::std::size_t>(last - p)};
			::std::size_t const need{static_cast<::std::size_t>(3u - used)};
			if (avail < need)
			{
				carry[1] = static_cast<unsigned char>(*p);
				used = 2u;
				return {last, out, transcode_step_status::need_input};
			}
			if (static_cast<::std::size_t>(end - out) < 4u)
			{
				return {p, out, transcode_step_status::need_output};
			}
			unsigned char block[3]{carry[0], carry[1], 0u};
			for (::std::size_t i{}; i != need; ++i)
			{
				block[used + i] = static_cast<unsigned char>(p[i]);
			}
			char quartet[4]{};
			base64_encode_blocks(block, 1u, quartet);
			for (::std::size_t i{}; i != 4u; ++i)
			{
				out[i] = static_cast<::std::byte>(static_cast<unsigned char>(quartet[i]));
			}
			p += need;
			out += 4u;
			used = 0u;
		}
		::std::size_t const in_groups{static_cast<::std::size_t>(last - p) / 3u};
		::std::size_t const out_groups{static_cast<::std::size_t>(end - out) / 4u};
		::std::size_t const groups{in_groups < out_groups ? in_groups : out_groups};
		if (groups != 0u)
		{
			if (::std::is_constant_evaluated())
			{
				for (::std::size_t g{}; g != groups; ++g, p += 3u, out += 4u)
				{
					unsigned char const b[3]{
						static_cast<unsigned char>(p[0]),
						static_cast<unsigned char>(p[1]),
						static_cast<unsigned char>(p[2])};
					char q[4]{};
					base64_encode_blocks(b, 1u, q);
					for (::std::size_t i{}; i != 4u; ++i)
					{
						out[i] = static_cast<::std::byte>(static_cast<unsigned char>(q[i]));
					}
				}
			}
			else
			{
				base64_encode_blocks(
					reinterpret_cast<unsigned char const *>(p), groups, reinterpret_cast<char *>(out));
				p += groups * 3u;
				out += groups * 4u;
			}
		}
		::std::size_t const rem{static_cast<::std::size_t>(last - p)};
		if (rem >= 3u)
		{
			return {p, out, transcode_step_status::need_output};
		}
		for (::std::size_t i{}; i != rem; ++i)
		{
			carry[i] = static_cast<unsigned char>(p[i]);
		}
		used = static_cast<unsigned char>(rem);
		return {last, out, transcode_step_status::need_input};
	}

	constexpr basic_transcode_drain_result<::std::byte>
	finish(::std::byte *out, ::std::byte *end) noexcept
	{
		if (used == 0u || finished)
		{
			finished = true;
			return {out, transcode_drain_status::complete};
		}
		if (static_cast<::std::size_t>(end - out) < 4u)
		{
			return {out, transcode_drain_status::need_output};
		}
		unsigned const a{carry[0] & 255u};
		unsigned const b{used > 1u ? (carry[1] & 255u) : 0u};
		out[0] = static_cast<::std::byte>(static_cast<unsigned char>(details::base64_alphabet[a >> 2u]));
		out[1] = static_cast<::std::byte>(static_cast<unsigned char>(details::base64_alphabet[((a & 3u) << 4u) | (b >> 4u)]));
		out[2] = static_cast<::std::byte>(static_cast<unsigned char>(used > 1u ? details::base64_alphabet[(b & 15u) << 2u] : '='));
		out[3] = static_cast<::std::byte>(static_cast<unsigned char>('='));
		used = 0u;
		finished = true;
		return {out + 4u, transcode_drain_status::complete};
	}
};

inline constexpr transcode_buffer_sizes
transcode_preferred_buffer_sizes_define(transcode_reserve_t<base64_encode>) noexcept
{
	return {3072u, 4096u};
}

inline constexpr ::std::size_t
transcode_min_output_size_define(transcode_reserve_t<base64_encode>, transcode_phase phase) noexcept
{
	return phase == transcode_phase::sync_flush ? 0u : 4u;
}

inline constexpr ::std::size_t
transcode_max_output_size_define(transcode_reserve_t<base64_encode>, ::std::size_t bytes, transcode_phase phase) noexcept
{
	if (phase == transcode_phase::sync_flush)
	{
		return 0u;
	}
	if (phase == transcode_phase::finish)
	{
		return 4u;
	}
	if (bytes == 0u)
	{
		return 0u;
	}
	constexpr ::std::size_t max_sz{::std::numeric_limits<::std::size_t>::max()};
	if (bytes > max_sz - 2u)
	{
		return max_sz;
	}
	::std::size_t const quanta{(bytes + 2u) / 3u};
	return quanta > max_sz / 4u ? max_sz : quanta * 4u;
}

inline constexpr basic_transcode_process_result<::std::byte, ::std::byte>
transcode_process_define(base64_encode &st, ::std::byte const *p, ::std::byte const *last,
						 ::std::byte *out, ::std::byte *end) noexcept
{
	return st.process(p, last, out, end);
}

inline constexpr basic_transcode_drain_result<::std::byte>
transcode_finish_define(base64_encode &st, ::std::byte *out, ::std::byte *end) noexcept
{
	return st.finish(out, end);
}

inline constexpr ::fast_io::transcode_block_ratio
	transcode_region_block_sizes_define(::fast_io::io_reserve_type_t<char, base64_encode>) noexcept
{
	return {3u, 4u};
}

inline constexpr bool transcode_block_aligned_define(base64_encode const &st) noexcept
{
	return st.is_block_aligned();
}

inline constexpr ::std::byte *transcode_at_block_define(
	base64_encode const &, ::std::uint_least64_t,
	::std::byte const *from_first, ::std::byte const *from_last,
	::std::byte *to_first, ::std::byte *to_last) noexcept
{
	::std::size_t const in_bytes{static_cast<::std::size_t>(from_last - from_first)};
	::std::size_t const groups{in_bytes / 3u};
	if (!::std::is_constant_evaluated() && (in_bytes % 3u) == 0u &&
		static_cast<::std::size_t>(to_last - to_first) >= groups * 4u)
	{
		base64_encode_blocks(
			reinterpret_cast<unsigned char const *>(from_first), groups, reinterpret_cast<char *>(to_first));
		return to_first + groups * 4u;
	}
	base64_encode local{};
	auto const r1{local.process(from_first, from_last, to_first, to_last)};
	auto const r2{local.finish(r1.to_next, to_last)};
	return r2.to_next;
}

enum class base64_decode_status : unsigned char
{
	need_input,
	need_output,
	invalid
};

struct base64_decode_try_result
{
	::std::byte const *input{};
	::std::byte *output{};
	base64_decode_status status{};
};

/**
 * @brief Stateful bounded canonical RFC 4648 Base64 streaming decoder satisfying `transcoder` and `async_step_transcoder`.
 * @details Validates every quartet, decodes bulk unpadded blocks via SIMD `base64_decode_blocks`, accepts canonical
 *          terminal `=` / `==` padding (rejecting non-zero pad bits, trailing symbols after padding, or truncated
 *          final quartets at `finish()`), and supports both C++ exceptions and deterministic Herbceptions.
 */
class base64_decode
{
	template <bool Input>
	friend constexpr ::std::true_type
		async_transcode_step_define(::fast_io::transcode_reserve_t<base64_decode>, ::std::bool_constant<Input>) noexcept
	{
		return {};
	}

	friend constexpr ::std::true_type
		transcode_inert_sync_flush_define(::fast_io::transcode_reserve_t<base64_decode>) noexcept
	{
		return {};
	}

	unsigned char carry[3]{};
	unsigned char used{};
	bool padded{};

	constexpr bool decode_single_quartet(unsigned char const q[4], ::std::byte *&out) noexcept
	{
		if (padded) [[unlikely]]
		{
			return false;
		}
		bool const third{q[2] != static_cast<unsigned char>('=')};
		bool const fourth{q[3] != static_cast<unsigned char>('=')};
		auto const &lut{details::base64_inverse};
		unsigned const a{lut[q[0]]};
		unsigned const b{lut[q[1]]};
		unsigned const c{third ? static_cast<unsigned>(lut[q[2]]) : 0u};
		unsigned const d{fourth ? static_cast<unsigned>(lut[q[3]]) : 0u};
		if (((a | b | c | d) >= 64u) || (!third && (fourth || (b & 15u) != 0u)) || (!fourth && (c & 3u) != 0u)) [[unlikely]]
		{
			return false;
		}
		*out++ = static_cast<::std::byte>(static_cast<unsigned char>(((a << 2u) | (b >> 4u)) & 255u));
		if (third)
		{
			*out++ = static_cast<::std::byte>(static_cast<unsigned char>(((b << 4u) | (c >> 2u)) & 255u));
		}
		if (fourth)
		{
			*out++ = static_cast<::std::byte>(static_cast<unsigned char>(((c << 6u) | d) & 255u));
		}
		else
		{
			padded = true;
		}
		return true;
	}

public:
	using from_value_type = ::std::byte;
	using to_value_type = ::std::byte;

	constexpr unsigned pending_bytes() const noexcept
	{
		return used;
	}

	constexpr base64_decode_try_result
	try_process(::std::byte const *p, ::std::byte const *last, ::std::byte *out, ::std::byte *end) noexcept
	{
		if (p == last)
		{
			return {p, out, base64_decode_status::need_input};
		}
		if (padded) [[unlikely]]
		{
			return {p, out, base64_decode_status::invalid};
		}
		if (used != 0u)
		{
			::std::size_t const avail{static_cast<::std::size_t>(last - p)};
			::std::size_t const need{static_cast<::std::size_t>(4u - used)};
			if (avail < need)
			{
				for (::std::size_t i{}; i != avail; ++i)
				{
					carry[used + i] = static_cast<unsigned char>(p[i]);
				}
				used = static_cast<unsigned char>(used + avail);
				return {last, out, base64_decode_status::need_input};
			}
			if (static_cast<::std::size_t>(end - out) < 3u)
			{
				return {p, out, base64_decode_status::need_output};
			}
			unsigned char q[4]{carry[0], carry[1], carry[2], 0u};
			for (::std::size_t i{}; i != need; ++i)
			{
				q[used + i] = static_cast<unsigned char>(p[i]);
			}
			if (!decode_single_quartet(q, out)) [[unlikely]]
			{
				return {p, out, base64_decode_status::invalid};
			}
			p += need;
			used = 0u;
			if (padded && p != last) [[unlikely]]
			{
				return {p, out, base64_decode_status::invalid};
			}
		}
		if (!padded)
		{
			::std::size_t const in_groups{static_cast<::std::size_t>(last - p) / 4u};
			::std::size_t const out_groups{static_cast<::std::size_t>(end - out) / 3u};
			::std::size_t const groups{in_groups < out_groups ? in_groups : out_groups};
			if (groups != 0u)
			{
				::std::size_t done{};
				if (::std::is_constant_evaluated())
				{
					for (; done != groups; ++done, p += 4u)
					{
						unsigned char const q[4]{
							static_cast<unsigned char>(p[0]),
							static_cast<unsigned char>(p[1]),
							static_cast<unsigned char>(p[2]),
							static_cast<unsigned char>(p[3])};
						if (q[2] == static_cast<unsigned char>('=') || q[3] == static_cast<unsigned char>('='))
						{
							break;
						}
						if (!decode_single_quartet(q, out)) [[unlikely]]
						{
							return {p, out, base64_decode_status::invalid};
						}
					}
				}
				else
				{
					done = base64_decode_blocks(
						reinterpret_cast<char const *>(p), groups, reinterpret_cast<unsigned char *>(out));
					p += done * 4u;
					out += done * 3u;
				}
				if (done < groups)
				{
					unsigned char const q[4]{
						static_cast<unsigned char>(p[0]),
						static_cast<unsigned char>(p[1]),
						static_cast<unsigned char>(p[2]),
						static_cast<unsigned char>(p[3])};
					if (!decode_single_quartet(q, out)) [[unlikely]]
					{
						return {p, out, base64_decode_status::invalid};
					}
					p += 4u;
					if (padded && p != last) [[unlikely]]
					{
						return {p, out, base64_decode_status::invalid};
					}
				}
			}
		}
		::std::size_t const rem{static_cast<::std::size_t>(last - p)};
		if (rem >= 4u)
		{
			return {p, out, base64_decode_status::need_output};
		}
		if (rem != 0u && padded) [[unlikely]]
		{
			return {p, out, base64_decode_status::invalid};
		}
		for (::std::size_t i{}; i != rem; ++i)
		{
			carry[i] = static_cast<unsigned char>(p[i]);
		}
		used = static_cast<unsigned char>(rem);
		return {last, out, base64_decode_status::need_input};
	}

#if defined(__HERBCEPTIONS__)
	friend basic_transcode_process_result<::std::byte, ::std::byte>
	transcode_process_checked_define(transcoder_ref<base64_decode> ref, ::std::byte const *first,
									 ::std::byte const *last, ::std::byte *out, ::std::byte *end) throws
	{
		auto const r{ref.ptr->try_process(first, last, out, end)};
		if (r.status == base64_decode_status::invalid) [[unlikely]]
		{
			::fast_io::details::raise_scan_error(parse_code::invalid);
		}
		return {r.input, r.output, r.status == base64_decode_status::need_output ? transcode_step_status::need_output : transcode_step_status::need_input};
	}

	friend basic_transcode_drain_result<::std::byte>
	transcode_finish_checked_define(transcoder_ref<base64_decode> ref, ::std::byte *out, ::std::byte *) throws
	{
		if (ref.ptr->pending_bytes() != 0u) [[unlikely]]
		{
			::fast_io::details::raise_scan_error(parse_code::invalid);
		}
		return {out, transcode_drain_status::complete};
	}
#endif
};

inline constexpr transcode_buffer_sizes
transcode_preferred_buffer_sizes_define(transcode_reserve_t<base64_decode>) noexcept
{
	return {4096u, 3072u};
}

inline constexpr ::std::size_t
transcode_min_output_size_define(transcode_reserve_t<base64_decode>, transcode_phase phase) noexcept
{
	return phase == transcode_phase::process ? 3u : 0u;
}

inline constexpr ::std::size_t
transcode_max_output_size_define(transcode_reserve_t<base64_decode>, ::std::size_t bytes, transcode_phase phase) noexcept
{
	if (phase != transcode_phase::process || bytes == 0u)
	{
		return 0u;
	}
	constexpr ::std::size_t max_sz{::std::numeric_limits<::std::size_t>::max()};
	if (bytes > max_sz - 3u)
	{
		return max_sz;
	}
	::std::size_t const quanta{(bytes + 3u) / 4u};
	return quanta > max_sz / 3u ? max_sz : quanta * 3u;
}

inline basic_transcode_process_result<::std::byte, ::std::byte>
transcode_process_define(base64_decode &st, ::std::byte const *p, ::std::byte const *last,
						 ::std::byte *out, ::std::byte *end)
{
	auto const r{st.try_process(p, last, out, end)};
	if (r.status == base64_decode_status::invalid) [[unlikely]]
	{
		::fast_io::throw_parse_code(::fast_io::parse_code::invalid);
	}
	return {r.input, r.output, r.status == base64_decode_status::need_output ? transcode_step_status::need_output : transcode_step_status::need_input};
}

inline basic_transcode_drain_result<::std::byte>
transcode_finish_define(base64_decode &st, ::std::byte *out, ::std::byte *)
{
	if (st.pending_bytes() != 0u) [[unlikely]]
	{
		::fast_io::throw_parse_code(::fast_io::parse_code::invalid);
	}
	return {out, transcode_drain_status::complete};
}

inline constexpr ::fast_io::transcode_block_ratio
	transcode_region_block_sizes_define(::fast_io::io_reserve_type_t<char, base64_decode>) noexcept
{
	return {4u, 3u};
}

inline constexpr bool transcode_block_aligned_define(base64_decode const &st) noexcept
{
	return st.pending_bytes() == 0u;
}

inline constexpr ::std::true_type
	transcode_keep_final_block_serial_define(::fast_io::io_reserve_type_t<char, base64_decode>) noexcept
{
	return {};
}

inline ::std::byte *transcode_at_block_define(
	base64_decode const &, ::std::uint_least64_t,
	::std::byte const *from_first, ::std::byte const *from_last,
	::std::byte *to_first, ::std::byte *to_last)
{
	base64_decode local{};
	auto const r1{transcode_process_define(local, from_first, from_last, to_first, to_last)};
	auto const r2{transcode_finish_define(local, r1.to_next, to_last)};
	return r2.to_next;
}

} // namespace fast_io::transcoders

#undef FAST_IO_BASE64_GROUP_SIMD
#undef FAST_IO_BASE64_X86_SIMD
#undef FAST_IO_BASE64_X86_VBMI
#undef FAST_IO_BASE64_X86_AVX2
