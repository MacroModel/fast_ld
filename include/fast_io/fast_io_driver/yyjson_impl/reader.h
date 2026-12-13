#pragma once

namespace fast_io::yyjson::details
{

// Exact powers of 10 in IEEE-754 binary64 (`10^0 .. 10^22`) for Clinger's 2-instruction exact float fast path.
inline constexpr double exact_pow10_f64[23]{
	1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7,
	1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
	1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

inline constexpr unsigned char hex_conv_lut256[256]{
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0x00u, 0x01u, 0x02u, 0x03u, 0x04u, 0x05u, 0x06u, 0x07u, 0x08u, 0x09u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu, 0x0Fu, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x0Eu, 0x0Fu, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u,
	0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u, 0xF0u};

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr unsigned hex_digit_val(unsigned char c) noexcept
{
	return hex_conv_lut256[c];
}

template <::std::integral char_type>
inline constexpr char_type *encode_utf8_codepoint(char_type *dst, ::std::uint_least32_t cp) noexcept
{
	if (cp <= 0x7Fu)
	{
		*dst++ = static_cast<char_type>(static_cast<unsigned char>(cp));
	}
	else if (cp <= 0x7FFu)
	{
		dst[0] = static_cast<char_type>(static_cast<unsigned char>(0xC0u | (cp >> 6u)));
		dst[1] = static_cast<char_type>(static_cast<unsigned char>(0x80u | (cp & 0x3Fu)));
		dst += 2;
	}
	else if (cp <= 0xFFFFu)
	{
		dst[0] = static_cast<char_type>(static_cast<unsigned char>(0xE0u | (cp >> 12u)));
		dst[1] = static_cast<char_type>(static_cast<unsigned char>(0x80u | ((cp >> 6u) & 0x3Fu)));
		dst[2] = static_cast<char_type>(static_cast<unsigned char>(0x80u | (cp & 0x3Fu)));
		dst += 3;
	}
	else
	{
		dst[0] = static_cast<char_type>(static_cast<unsigned char>(0xF0u | (cp >> 18u)));
		dst[1] = static_cast<char_type>(static_cast<unsigned char>(0x80u | ((cp >> 12u) & 0x3Fu)));
		dst[2] = static_cast<char_type>(static_cast<unsigned char>(0x80u | ((cp >> 6u) & 0x3Fu)));
		dst[3] = static_cast<char_type>(static_cast<unsigned char>(0x80u | (cp & 0x3Fu)));
		dst += 4;
	}
	return dst;
}

/// @brief Skips RFC 8259 + optional JSONC/JSON5 whitespace & `//` / `/* */` comments.
template <bool AllowComments, bool AllowExtWs, ::std::integral char_type>
[[nodiscard]] inline constexpr char_type const *
skip_ws_and_comments(char_type const *cur, char_type const *end, errc &err_out) noexcept
{
	for (;;)
	{
		cur = simd::skip_whitespace(cur, end);
		if (cur == end)
		{
			return cur;
		}
		if constexpr (AllowExtWs)
		{
			auto const b0{static_cast<unsigned char>(*cur)};
			if (b0 == 0x0Bu || b0 == 0x0Cu || b0 == 0xA0u)
			{
				++cur;
				continue;
			}
			if (b0 == 0xC2u && (end - cur) >= 2 && static_cast<unsigned char>(cur[1]) == 0xA0u)
			{
				cur += 2; // U+00A0 NBSP
				continue;
			}
			if (b0 == 0xE2u && (end - cur) >= 3)
			{
				auto const b1{static_cast<unsigned char>(cur[1])};
				auto const b2{static_cast<unsigned char>(cur[2])};
				if ((b1 == 0x80u && ((b2 >= 0x80u && b2 <= 0x8Au) || b2 == 0xA8u || b2 == 0xA9u || b2 == 0xAFu)) ||
					(b1 == 0x81u && b2 == 0x9Fu))
				{
					cur += 3;
					continue;
				}
			}
			if ((b0 == 0xE3u && (end - cur) >= 3 && static_cast<unsigned char>(cur[1]) == 0x80u && static_cast<unsigned char>(cur[2]) == 0x80u) ||
				(b0 == 0xEFu && (end - cur) >= 3 && static_cast<unsigned char>(cur[1]) == 0xBBu && static_cast<unsigned char>(cur[2]) == 0xBFu))
			{
				cur += 3;
				continue;
			}
		}
		if constexpr (AllowComments)
		{
			if (*cur == static_cast<char_type>(u8'/'))
			{
				if (end - cur < 2)
				{
					err_out = errc::unexpected_end;
					return cur;
				}
				char_type const c1{cur[1]};
				if (c1 == static_cast<char_type>(u8'/'))
				{
					cur += 2;
					while (cur != end && *cur != static_cast<char_type>(u8'\n') && *cur != static_cast<char_type>(u8'\r'))
					{
						++cur;
					}
					continue;
				}
				if (c1 == static_cast<char_type>(u8'*'))
				{
					cur += 2;
					bool closed{false};
					while (end - cur >= 2)
					{
						if (cur[0] == static_cast<char_type>(u8'*') && cur[1] == static_cast<char_type>(u8'/'))
						{
							cur += 2;
							closed = true;
							break;
						}
						++cur;
					}
					if (!closed)
					{
						err_out = errc::unexpected_end;
						return end;
					}
					continue;
				}
				err_out = errc::invalid_comment;
				return cur;
			}
		}
		return cur;
	}
}

struct null_string_arena
{
	template <::std::integral char_type>
	[[nodiscard]] inline constexpr char_type *allocate_chars(::std::size_t) noexcept
	{
		return nullptr;
	}
};

/// @brief Always-inline escaped JSON string body materializer (`*scan_utf == '\\'`), shared by `parse_string_rfc8259_cold`
///        (zero 11-argument stack-reference call overhead!) and `parse_json_string_escaped_slow`.
template <unsigned char QuoteCh, bool BorrowUnescaped, bool Insitu, bool PrefixAlreadyCopied = false, ::std::integral char_type, typename Arena>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool parse_json_string_escaped_body(
	char_type const *str_begin,
	char_type const *scan_utf,
	char_type const *&cur,
	char_type const *end,
	char_type *&str_cursor,
	Arena &arena,
	read_flag flg,
	::std::size_t &write_extra_out,
	::std::uint_least64_t &tag_out,
	char_type const *&ptr_out,
	errc &err_out) noexcept
{
	::std::size_t const prefix_len{static_cast<::std::size_t>(scan_utf - str_begin)};
	char_type *dst_base{};
	char_type *dst{};
	if constexpr (Insitu)
	{
		dst_base = const_cast<char_type *>(str_begin);
		dst = dst_base + prefix_len;
	}
	else
	{
		if constexpr (BorrowUnescaped)
		{
			if (str_cursor == nullptr)
			{
				str_cursor = arena.template allocate_chars<char_type>(static_cast<::std::size_t>(end - str_begin) + 16u);
				if (str_cursor == nullptr) [[unlikely]]
				{
					err_out = errc::memory_allocation;
					return false;
				}
			}
		}
		dst_base = str_cursor;
		if constexpr (!PrefixAlreadyCopied)
		{
			copy_noesc_fast(dst_base, str_begin, prefix_len);
		}
		dst = dst_base + prefix_len;
	}

	::std::size_t extra_acc{4u};
	if constexpr (QuoteCh != 0x22u)
	{
		extra_acc += prefix_len;
	}
	char_type const *p{scan_utf};
	while (p != end)
	{
		auto const ch{static_cast<unsigned char>(*p)};
		if (ch == QuoteCh)
		{
			::std::size_t const final_len{static_cast<::std::size_t>(dst - dst_base)};
			*dst = char_type{};
			if constexpr (!Insitu)
			{
				str_cursor = dst + 1u;
			}
			write_extra_out += extra_acc;
			tag_out = (static_cast<::std::uint_least64_t>(final_len) << tag_len_shift) |
					  static_cast<::std::uint_least64_t>(type::str);
			ptr_out = dst_base;
			cur = p + 1;
			return true;
		}
		if (ch == 0x5Cu)
		{
			++p;
			if (p == end) [[unlikely]]
			{
				err_out = errc::unexpected_end;
				cur = end;
				return false;
			}
			auto const esc{static_cast<unsigned char>(*p++)};
			switch (esc)
			{
			case '"':
				*dst++ = static_cast<char_type>(u8'"');
				extra_acc += 2u;
				break;
			case '\\':
				*dst++ = static_cast<char_type>(u8'\\');
				extra_acc += 2u;
				break;
			case '/':
				*dst++ = static_cast<char_type>(u8'/');
				break;
			case 'b':
				*dst++ = static_cast<char_type>(u8'\b');
				extra_acc += 2u;
				break;
			case 'f':
				*dst++ = static_cast<char_type>(u8'\f');
				extra_acc += 2u;
				break;
			case 'n':
				*dst++ = static_cast<char_type>(u8'\n');
				extra_acc += 2u;
				break;
			case 'r':
				*dst++ = static_cast<char_type>(u8'\r');
				extra_acc += 2u;
				break;
			case 't':
				*dst++ = static_cast<char_type>(u8'\t');
				extra_acc += 2u;
				break;
			case 'u':
			{
				for (;;)
				{
					if (end - p < 4) [[unlikely]]
					{
						err_out = errc::unexpected_end;
						cur = p;
						return false;
					}
					unsigned const h0{hex_digit_val(static_cast<unsigned char>(p[0]))};
					unsigned const h1{hex_digit_val(static_cast<unsigned char>(p[1]))};
					unsigned const h2{hex_digit_val(static_cast<unsigned char>(p[2]))};
					unsigned const h3{hex_digit_val(static_cast<unsigned char>(p[3]))};
					if (((h0 | h1 | h2 | h3) & 0xF0u) != 0u) [[unlikely]]
					{
						err_out = errc::invalid_string;
						cur = p;
						return false;
					}
					p += 4;
					::std::uint_least32_t cp{(h0 << 12u) | (h1 << 8u) | (h2 << 4u) | h3};
					if ((cp & 0xF800u) != 0xD800u) [[likely]]
					{
						if (cp >= 0x800u)
						{
							dst[0] = static_cast<char_type>(static_cast<unsigned char>(0xE0u | (cp >> 12u)));
							dst[1] = static_cast<char_type>(static_cast<unsigned char>(0x80u | ((cp >> 6u) & 0x3Fu)));
							dst[2] = static_cast<char_type>(static_cast<unsigned char>(0x80u | (cp & 0x3Fu)));
							dst += 3;
						}
						else if (cp >= 0x80u)
						{
							dst[0] = static_cast<char_type>(static_cast<unsigned char>(0xC0u | (cp >> 6u)));
							dst[1] = static_cast<char_type>(static_cast<unsigned char>(0x80u | (cp & 0x3Fu)));
							dst += 2;
						}
						else
						{
							if (cp < 0x20u || cp == 0x22u || cp == 0x5Cu)
							{
								extra_acc += 6u;
							}
							*dst++ = static_cast<char_type>(static_cast<unsigned char>(cp));
						}
					}
					else if (cp <= 0xDBFFu)
					{
						if (end - p >= 6 && p[0] == static_cast<char_type>(u8'\\') && p[1] == static_cast<char_type>(u8'u'))
						{
							unsigned const l0{hex_digit_val(static_cast<unsigned char>(p[2]))};
							unsigned const l1{hex_digit_val(static_cast<unsigned char>(p[3]))};
							unsigned const l2{hex_digit_val(static_cast<unsigned char>(p[4]))};
							unsigned const l3{hex_digit_val(static_cast<unsigned char>(p[5]))};
							if (((l0 | l1 | l2 | l3) & 0xF0u) == 0u)
							{
								::std::uint_least32_t const low{(l0 << 12u) | (l1 << 8u) | (l2 << 4u) | l3};
								if (low >= 0xDC00u && low <= 0xDFFFu) [[likely]]
								{
									p += 6;
									cp = 0x10000u + (((cp - 0xD800u) << 10u) | (low - 0xDC00u));
									dst[0] = static_cast<char_type>(static_cast<unsigned char>(0xF0u | (cp >> 18u)));
									dst[1] = static_cast<char_type>(static_cast<unsigned char>(0x80u | ((cp >> 12u) & 0x3Fu)));
									dst[2] = static_cast<char_type>(static_cast<unsigned char>(0x80u | ((cp >> 6u) & 0x3Fu)));
									dst[3] = static_cast<char_type>(static_cast<unsigned char>(0x80u | (cp & 0x3Fu)));
									dst += 4;
									if (end - p >= 6 && p[0] == static_cast<char_type>(u8'\\') && p[1] == static_cast<char_type>(u8'u'))
									{
										p += 2;
										continue;
									}
									break;
								}
							}
						}
						if (!has_read_flag(flg, read_flag::allow_invalid_unicode)) [[unlikely]]
						{
							err_out = errc::invalid_string;
							cur = p;
							return false;
						}
						dst = encode_utf8_codepoint(dst, cp);
					}
					else
					{
						if (!has_read_flag(flg, read_flag::allow_invalid_unicode)) [[unlikely]]
						{
							err_out = errc::invalid_string;
							cur = p;
							return false;
						}
						dst = encode_utf8_codepoint(dst, cp);
					}
					if (end - p >= 6 && p[0] == static_cast<char_type>(u8'\\') && p[1] == static_cast<char_type>(u8'u'))
					{
						p += 2;
						continue;
					}
					break;
				}
				break;
			}
			default:
				if (has_read_flag(flg, read_flag::allow_ext_escape))
				{
					if (esc == '\'')
					{
						*dst++ = static_cast<char_type>(u8'\'');
						break;
					}
					if (esc == '0' && (p == end || static_cast<unsigned>(static_cast<unsigned char>(*p) - '0') >= 10u))
					{
						*dst++ = char_type{};
						extra_acc += 6u;
						break;
					}
					if (esc == 'v')
					{
						*dst++ = static_cast<char_type>(u8'\v');
						extra_acc += 6u;
						break;
					}
					if (esc == 'a')
					{
						*dst++ = static_cast<char_type>(u8'\a');
						extra_acc += 6u;
						break;
					}
					if (esc == 'x' && end - p >= 2)
					{
						unsigned const x0{hex_digit_val(static_cast<unsigned char>(p[0]))};
						unsigned const x1{hex_digit_val(static_cast<unsigned char>(p[1]))};
						if ((x0 | x1) <= 0x0Fu)
						{
							p += 2;
							unsigned const xcp{(x0 << 4u) | x1};
							if (xcp < 0x20u || xcp == 0x22u || xcp == 0x5Cu)
							{
								extra_acc += 6u;
							}
							dst = encode_utf8_codepoint(dst, xcp);
							break;
						}
					}
					if (esc == '\n')
					{
						break;
					}
					if (esc == '\r')
					{
						if (p != end && *p == static_cast<char_type>(u8'\n'))
						{
							++p;
						}
						break;
					}
				}
				err_out = errc::invalid_string;
				cur = p - 1;
				return false;
			}
			continue;
		}
		if (ch < 0x20u) [[unlikely]]
		{
			if (!has_read_flag(flg, read_flag::allow_unescaped_ctrl))
			{
				err_out = errc::invalid_string;
				cur = p;
				return false;
			}
			extra_acc += 6u;
			*dst++ = *p++;
			continue;
		}
		if (ch < 0x80u)
		{
			if constexpr (QuoteCh == 0x22u)
			{
				// Fast 1..4-byte ASCII copy for single-char separators (`':'`, `' '`, `'/'`) between UTF-8 & `\n` escapes!
				*dst++ = *p++;
				bool short_stopped{false};
				for (unsigned k{}; k != 3u && p != end; ++k)
				{
					if (!simd::swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(*p)])
					{
						short_stopped = true;
						break;
					}
					*dst++ = *p++;
				}
				if (short_stopped || p == end || !simd::swar_ops::ascii_plain_str_lut[static_cast<unsigned char>(*p)])
				{
					continue;
				}
			}
			FAST_IO_IF_NOT_CONSTEVAL
			{
				if constexpr (sizeof(::std::size_t) >= 8u && sizeof(char_type) == 1u)
				{
					if (static_cast<::std::size_t>(end - p) >= 8u)
					{
						auto const stop_m{simd::swar_ops::string_stop_mask(simd::swar_ops::load_le(p), QuoteCh)};
						if (stop_m != 0ULL)
						{
							unsigned const run_n{simd::swar_ops::first_byte(stop_m)};
							if constexpr (QuoteCh != 0x22u)
							{
								extra_acc += run_n;
							}
							if constexpr (!Insitu)
							{
								simd::swar_ops::copy_word(dst, p);
							}
							else if (dst != p)
							{
								move_noesc_fast(dst, p, run_n);
							}
							dst += run_n;
							p += run_n;
							continue;
						}
					}
				}
			}
			char_type const *run_end{simd::scan_string_plain_ascii<QuoteCh>(p, end)};
			::std::size_t const run_n{static_cast<::std::size_t>(run_end - p)};
			if (run_n != 0u) [[likely]]
			{
				if constexpr (QuoteCh != 0x22u)
				{
					extra_acc += run_n;
				}
				if constexpr (Insitu)
				{
					if (dst != p)
					{
						move_noesc_fast(dst, p, run_n);
					}
				}
				else
				{
					copy_noesc_fast(dst, p, run_n);
				}
				dst += run_n;
				p = run_end;
				continue;
			}
			if constexpr (QuoteCh != 0x22u)
			{
				extra_acc += 2u;
			}
			*dst++ = *p++;
		}
		else
		{
			if (!has_read_flag(flg, read_flag::allow_invalid_unicode)) [[likely]]
			{
				if (!simd::consume_valid_utf8_fast<true>(p, end, dst)) [[unlikely]]
				{
					err_out = errc::invalid_string;
					cur = p;
					return false;
				}
			}
			else
			{
				char_type const *const utf_start{p};
				while (p != end && static_cast<unsigned char>(*p) >= 0x80u)
				{
					++p;
				}
				::std::size_t const un{static_cast<::std::size_t>(p - utf_start)};
				if constexpr (Insitu)
				{
					if (dst != utf_start)
					{
						move_noesc_fast(dst, utf_start, un);
					}
				}
				else
				{
					copy_noesc_fast(dst, utf_start, un);
				}
				dst += un;
			}
		}
	}
	err_out = errc::unexpected_end;
	cur = end;
	return false;
}

template <unsigned char QuoteCh, bool BorrowUnescaped, bool Insitu, bool PrefixAlreadyCopied = false, ::std::integral char_type, typename Arena>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
[[nodiscard]] inline constexpr bool parse_json_string_escaped_slow(
	char_type const *str_begin,
	char_type const *scan_utf,
	char_type const *&cur,
	char_type const *end,
	char_type *&str_cursor,
	Arena &arena,
	read_flag flg,
	::std::size_t &write_extra_out,
	::std::uint_least64_t &tag_out,
	char_type const *&ptr_out,
	errc &err_out) noexcept
{
	return parse_json_string_escaped_body<QuoteCh, BorrowUnescaped, Insitu, PrefixAlreadyCopied>(
		str_begin, scan_utf, cur, end, str_cursor, arena, flg, write_extra_out, tag_out, ptr_out, err_out);
}
/// @brief Decodes a JSON string starting at `*cur == quote_ch` (`"` or `'`), using SIMD plain-ASCII fast skip,
///        single-pass inline UTF-8 codepoint validation, and out-of-line cold `\uXXXX` escape decoding.
template <unsigned char QuoteCh, bool BorrowUnescaped, bool Insitu, ::std::integral char_type, typename Arena>
[[nodiscard]] inline constexpr bool parse_json_string_into(
	char_type const *&cur,
	char_type const *end,
	char_type *&str_cursor,
	Arena &arena,
	read_flag flg,
	::std::size_t &write_extra_out,
	::std::uint_least64_t &tag_out,
	char_type const *&ptr_out,
	errc &err_out) noexcept
{
	char_type const *const str_begin{cur + 1};
	FAST_IO_IF_NOT_CONSTEVAL
	{
		if constexpr (sizeof(char_type) == 1u && QuoteCh == 0x22u)
		{
			if (!has_read_flag(flg, read_flag::allow_unescaped_ctrl)) [[likely]]
			{
				constexpr bool copy_to_dst{!BorrowUnescaped && !Insitu};
				bool const check_utf8{!has_read_flag(flg, read_flag::allow_invalid_unicode)};
				char_type *const dst_base{str_cursor};
				char_type const *stop_or_next{};
				::std::size_t len{};
				auto const st{simd::scan_string_rfc8259_fast<copy_to_dst, Insitu>(
					str_begin, end, dst_base, check_utf8, stop_or_next, len)};
				if (st == simd::rfc8259_str_status::ok_noesc) [[likely]]
				{
					tag_out = (static_cast<::std::uint_least64_t>(len) << tag_len_shift) |
							  static_cast<::std::uint_least64_t>(type::str) |
							  static_cast<::std::uint_least64_t>(subtype::noesc);
					if constexpr (copy_to_dst)
					{
						ptr_out = dst_base;
						str_cursor = dst_base + len + 1u;
					}
					else
					{
						ptr_out = str_begin;
					}
					cur = stop_or_next;
					return true;
				}
				if (st == simd::rfc8259_str_status::hit_escape)
				{
					return parse_json_string_escaped_slow<0x22u, BorrowUnescaped, Insitu, copy_to_dst>(
						str_begin, stop_or_next, cur, end, str_cursor, arena, flg, write_extra_out, tag_out, ptr_out, err_out);
				}
				if (st == simd::rfc8259_str_status::ok_raw_utf8)
				{
					write_extra_out += len * 6u + 4u;
					tag_out = (static_cast<::std::uint_least64_t>(len) << tag_len_shift) |
							  static_cast<::std::uint_least64_t>(type::str);
					if constexpr (copy_to_dst)
					{
						ptr_out = dst_base;
						str_cursor = dst_base + len + 1u;
					}
					else
					{
						ptr_out = str_begin;
					}
					cur = stop_or_next;
					return true;
				}
				err_out = (st == simd::rfc8259_str_status::err_eof) ? errc::unexpected_end : errc::invalid_string;
				cur = stop_or_next;
				return false;
			}
		}
	}
	char_type const *p{simd::scan_string_plain_ascii<QuoteCh>(str_begin, end)};
	if (p != end && static_cast<unsigned char>(*p) == QuoteCh) [[likely]]
	{
		::std::size_t const len{static_cast<::std::size_t>(p - str_begin)};
		tag_out = (static_cast<::std::uint_least64_t>(len) << tag_len_shift) |
				  static_cast<::std::uint_least64_t>(type::str) |
				  static_cast<::std::uint_least64_t>(QuoteCh == 0x22u ? subtype::noesc : subtype::none);
		if constexpr (QuoteCh != 0x22u)
		{
			write_extra_out += len * 2u + 4u;
		}
		if constexpr (Insitu)
		{
			char_type *mut_p{const_cast<char_type *>(p)};
			*mut_p = char_type{};
			ptr_out = str_begin;
		}
		else if constexpr (BorrowUnescaped)
		{
			ptr_out = str_begin;
		}
		else
		{
			char_type *dst{str_cursor};
			copy_noesc_fast(dst, str_begin, len);
			dst[len] = char_type{};
			str_cursor = dst + len + 1u;
			ptr_out = dst;
		}
		cur = p + 1;
		return true;
	}

	// Non-ASCII UTF-8 without escapes or escaped string path:
	// Validate UTF-8 inline in a single pass and immediately resume SIMD plain-ASCII scanning on ASCII runs!
	bool const check_utf8{!has_read_flag(flg, read_flag::allow_invalid_unicode)};
	bool const allow_ctrl{has_read_flag(flg, read_flag::allow_unescaped_ctrl)};
	char_type const *scan_utf{p};
	while (scan_utf != end)
	{
		auto const c{static_cast<unsigned char>(*scan_utf)};
		if (c == QuoteCh)
		{
			::std::size_t const len{static_cast<::std::size_t>(scan_utf - str_begin)};
			bool const mark_noesc{QuoteCh == 0x22u && check_utf8 && !allow_ctrl};
			if (!mark_noesc)
			{
				write_extra_out += len * 6u + 4u;
			}
			tag_out = (static_cast<::std::uint_least64_t>(len) << tag_len_shift) |
					  static_cast<::std::uint_least64_t>(type::str) |
					  static_cast<::std::uint_least64_t>(mark_noesc ? subtype::noesc : subtype::none);
			if constexpr (Insitu)
			{
				*const_cast<char_type *>(scan_utf) = char_type{};
				ptr_out = str_begin;
			}
			else if constexpr (BorrowUnescaped)
			{
				ptr_out = str_begin;
			}
			else
			{
				char_type *dst{str_cursor};
				copy_noesc_fast(dst, str_begin, len);
				dst[len] = char_type{};
				str_cursor = dst + len + 1u;
				ptr_out = dst;
			}
			cur = scan_utf + 1;
			return true;
		}
		if (c == 0x5Cu)
		{
			break;
		}
		if (c < 0x80u)
		{
			if (c < 0x20u && !allow_ctrl) [[unlikely]]
			{
				err_out = errc::invalid_string;
				cur = scan_utf;
				return false;
			}
			++scan_utf;
			scan_utf = simd::scan_string_plain_ascii<QuoteCh>(scan_utf, end);
			continue;
		}
		if (!check_utf8)
		{
			++scan_utf;
			continue;
		}
		if (c >= 0xC2u && c <= 0xDFu)
		{
			if (end - scan_utf < 2 || (static_cast<unsigned char>(scan_utf[1]) & 0xC0u) != 0x80u) [[unlikely]]
			{
				err_out = errc::invalid_string;
				cur = scan_utf;
				return false;
			}
			scan_utf += 2;
		}
		else if (c >= 0xE0u && c <= 0xEFu)
		{
			if (end - scan_utf < 3) [[unlikely]]
			{
				err_out = errc::invalid_string;
				cur = scan_utf;
				return false;
			}
			auto const b1{static_cast<unsigned char>(scan_utf[1])};
			auto const b2{static_cast<unsigned char>(scan_utf[2])};
			if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u ||
				(c == 0xE0u && b1 < 0xA0u) || (c == 0xEDu && b1 >= 0xA0u)) [[unlikely]]
			{
				err_out = errc::invalid_string;
				cur = scan_utf;
				return false;
			}
			scan_utf += 3;
		}
		else if (c >= 0xF0u && c <= 0xF4u)
		{
			if (end - scan_utf < 4) [[unlikely]]
			{
				err_out = errc::invalid_string;
				cur = scan_utf;
				return false;
			}
			auto const b1{static_cast<unsigned char>(scan_utf[1])};
			auto const b2{static_cast<unsigned char>(scan_utf[2])};
			auto const b3{static_cast<unsigned char>(scan_utf[3])};
			if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u ||
				(c == 0xF0u && b1 < 0x90u) || (c == 0xF4u && b1 >= 0x90u)) [[unlikely]]
			{
				err_out = errc::invalid_string;
				cur = scan_utf;
				return false;
			}
			scan_utf += 4;
		}
		else [[unlikely]]
		{
			err_out = errc::invalid_string;
			cur = scan_utf;
			return false;
		}
		if (scan_utf != end && static_cast<unsigned char>(*scan_utf) < 0x80u)
		{
			scan_utf = simd::scan_string_plain_ascii<QuoteCh>(scan_utf, end);
		}
	}
	if (scan_utf == end) [[unlikely]]
	{
		err_out = errc::unexpected_end;
		cur = end;
		return false;
	}

	return parse_json_string_escaped_slow<QuoteCh, BorrowUnescaped, Insitu>(
		str_begin, scan_utf, cur, end, str_cursor, arena, flg, write_extra_out, tag_out, ptr_out, err_out);
}

/// @brief Parses an unquoted JSON5 object key identifier (`[A-Za-z0-9_$]` and valid non-ASCII UTF-8).
template <bool BorrowStrings, ::std::integral char_type>
[[nodiscard]] inline constexpr bool parse_json5_unquoted_key(
	char_type const *&cur, char_type const *end, char_type *&str_cursor,
	read_flag flg, ::std::uint_least64_t &tag_out, char_type const *&ptr_out, errc &err_out) noexcept
{
	auto is_id_start = [](unsigned char c) constexpr noexcept -> bool {
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '$' || c >= 0x80u;
	};
	auto is_id_cont = [](unsigned char c) constexpr noexcept -> bool {
		return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '$' || c >= 0x80u;
	};
	if (cur == end || !is_id_start(static_cast<unsigned char>(*cur))) [[unlikely]]
	{
		err_out = errc::unexpected_character;
		return false;
	}
	char_type const *const start{cur};
	bool has_non_ascii{static_cast<unsigned char>(*cur) >= 0x80u};
	++cur;
	while (cur != end && is_id_cont(static_cast<unsigned char>(*cur)))
	{
		has_non_ascii = has_non_ascii || (static_cast<unsigned char>(*cur) >= 0x80u);
		++cur;
	}
	if (has_non_ascii && !has_read_flag(flg, read_flag::allow_invalid_unicode) &&
		!simd::validate_utf8_exact(start, cur)) [[unlikely]]
	{
		err_out = errc::invalid_string;
		return false;
	}
	::std::size_t const len{static_cast<::std::size_t>(cur - start)};
	bool const mark_noesc{!has_non_ascii || !has_read_flag(flg, read_flag::allow_invalid_unicode)};
	tag_out = (static_cast<::std::uint_least64_t>(len) << tag_len_shift) |
			  static_cast<::std::uint_least64_t>(type::str) |
			  static_cast<::std::uint_least64_t>(mark_noesc ? subtype::noesc : subtype::none);
	if constexpr (BorrowStrings)
	{
		ptr_out = start;
	}
	else
	{
		char_type *dst{str_cursor};
		copy_elems(dst, start, len);
		dst[len] = char_type{};
		str_cursor = dst + len + 1u;
		ptr_out = dst;
	}
	return true;
}

/// @brief Cold out-of-line number fallback (`u128`, `bigint`, JSON5 `0x` hex / `Infinity` / `NaN`, `number_as_raw`,
///        >19-digit floats, exact halfway ties, and `dec32..dec128`), keeping `parse_json_number_into` 100%
///        register-resident with ZERO multi-kilobyte big-integer stack frames inside `read_doc_contiguous_core`!
template <typename Config, bool BorrowRaw, typename Arena>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
[[nodiscard]] inline constexpr bool parse_json_number_slow(
	typename Config::char_type const *const start,
	typename Config::char_type const *p,
	bool const neg,
	bool const is_float_tok,
	typename Config::char_type const *&cur,
	typename Config::char_type const *end,
	typename Config::char_type *&str_cursor,
	Arena &arena,
	read_flag flg,
	::std::size_t &write_extra_out,
	basic_val<Config> &val_out,
	errc &err_out) noexcept
{
	using char_type = typename Config::char_type;
	using sint_type = typename Config::sint_type;
	using uint_type = typename Config::uint_type;
	using real_type = typename Config::real_type;
	constexpr ::std::size_t real_write_pad{sizeof(real_type) <= 8u ? 32u : 128u};

	auto store_raw_slice = [&](char_type const *tok_b, char_type const *tok_e) constexpr noexcept -> bool {
		::std::size_t const n{static_cast<::std::size_t>(tok_e - tok_b)};
		val_out.tag = (static_cast<::std::uint_least64_t>(n) << tag_len_shift) |
					  static_cast<::std::uint_least64_t>(type::raw) |
					  static_cast<::std::uint_least64_t>(subtype::raw_num);
		if constexpr (BorrowRaw)
		{
			val_out.uni.str = tok_b;
		}
		else
		{
			char_type *dst{str_cursor};
			copy_noesc_fast(dst, tok_b, n);
			dst[n] = char_type{};
			str_cursor = dst + n + 1u;
			val_out.uni.str = dst;
		}
		cur = tok_e;
		return true;
	};

	bool const ext_num{has_read_flag(flg, read_flag::allow_ext_number)};

	// If `p == nullptr`, we entered from special JSON5 / Inf / NaN / Hex prefix starting at `cur_after_sign` (`val_out.uni.ofs` not used; recompute `q` from `start`):
	if (p == nullptr)
	{
		char_type const *q{start};
		if (*q == static_cast<char_type>(u8'-') || (ext_num && *q == static_cast<char_type>(u8'+')))
		{
			++q;
			if (q == end) [[unlikely]]
			{
				err_out = errc::unexpected_end;
				cur = end;
				return false;
			}
		}
		if (has_read_flag(flg, read_flag::allow_inf_and_nan))
		{
			auto const c0{static_cast<unsigned char>(*q)};
			if ((c0 | 0x20u) == 'i' || (c0 | 0x20u) == 'n')
			{
				if (end - q >= 8 &&
					((q[0] == 'I' && q[1] == 'n' && q[2] == 'f' && q[3] == 'i' &&
					  q[4] == 'n' && q[5] == 'i' && q[6] == 't' && q[7] == 'y') ||
					 (q[0] == 'i' && q[1] == 'n' && q[2] == 'f' && q[3] == 'i' &&
					  q[4] == 'n' && q[5] == 'i' && q[6] == 't' && q[7] == 'y')))
				{
					q += 8;
					if (has_read_flag(flg, read_flag::number_as_raw))
					{
						return store_raw_slice(start, q);
					}
					double const inf_v{neg ? -__builtin_huge_val() : __builtin_huge_val()};
					real_type rv{};
					(void)try_convert_number(inf_v, rv);
					write_extra_out += real_write_pad;
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
					val_out.uni.r = rv;
					cur = q;
					return true;
				}
				if (end - q >= 3 &&
					((q[0] == 'N' && q[1] == 'a' && q[2] == 'N') ||
					 (q[0] == 'n' && q[1] == 'a' && q[2] == 'n')))
				{
					q += 3;
					if (has_read_flag(flg, read_flag::number_as_raw))
					{
						return store_raw_slice(start, q);
					}
					double const nan_v{__builtin_nan("")};
					real_type rv{};
					(void)try_convert_number(nan_v, rv);
					write_extra_out += real_write_pad;
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
					val_out.uni.r = rv;
					cur = q;
					return true;
				}
			}
		}
		if (ext_num && end - q >= 3 && q[0] == static_cast<char_type>(u8'0') &&
			(q[1] == static_cast<char_type>(u8'x') || q[1] == static_cast<char_type>(u8'X')))
		{
			char_type const *hp{q + 2};
			if (hp == end || hex_digit_val(static_cast<unsigned char>(*hp)) > 0x0Fu) [[unlikely]]
			{
				err_out = errc::invalid_number;
				cur = hp;
				return false;
			}
			while (hp != end && hex_digit_val(static_cast<unsigned char>(*hp)) <= 0x0Fu)
			{
				++hp;
			}
			if (has_read_flag(flg, read_flag::number_as_raw))
			{
				return store_raw_slice(start, hp);
			}
			if (!neg)
			{
				uint_type uv{};
				if (parse_number_token_exact(start, hp, uv, flg))
				{
					write_extra_out += 44u;
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::uint);
					val_out.uni.u = uv;
					cur = hp;
					return true;
				}
			}
			else
			{
				sint_type sv{};
				if (parse_number_token_exact(start, hp, sv, flg))
				{
					write_extra_out += 44u;
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::sint);
					val_out.uni.i = sv;
					cur = hp;
					return true;
				}
			}
			if (has_read_flag(flg, read_flag::bignum_as_raw))
			{
				return store_raw_slice(start, hp);
			}
			err_out = errc::numeric_overflow;
			cur = start;
			return false;
		}
		err_out = errc::invalid_number;
		cur = q;
		return false;
	}

	if (has_read_flag(flg, read_flag::number_as_raw))
	{
		return store_raw_slice(start, p);
	}

	if (!is_float_tok)
	{
		if (has_read_flag(flg, read_flag::bignum_as_raw))
		{
			return store_raw_slice(start, p);
		}
#if defined(__SIZEOF_INT128__) && __SIZEOF_INT128__ == 16
		if (!neg)
		{
			__uint128_t u128{};
			if (parse_number_token_exact(start, p, u128, flg))
			{
				if constexpr (sizeof(uint_type) >= 16u)
				{
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::uint);
					val_out.uni.u = static_cast<uint_type>(u128);
					cur = p;
					return true;
				}
				void const *ext_p{};
				if (!store_extended_number_in_val<Config>(arena, val_out.tag, ext_p, u128)) [[unlikely]]
				{
					err_out = errc::memory_allocation;
					return false;
				}
				write_extra_out += 48u;
				val_out.uni.ext = ext_p;
				cur = p;
				return true;
			}
		}
		else
		{
			__int128_t i128{};
			if (parse_number_token_exact(start, p, i128, flg))
			{
				if constexpr (sizeof(sint_type) >= 16u)
				{
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::sint);
					val_out.uni.i = static_cast<sint_type>(i128);
					cur = p;
					return true;
				}
				void const *ext_p{};
				if (!store_extended_number_in_val<Config>(arena, val_out.tag, ext_p, i128)) [[unlikely]]
				{
					err_out = errc::memory_allocation;
					return false;
				}
				write_extra_out += 48u;
				val_out.uni.ext = ext_p;
				cur = p;
				return true;
			}
		}
#endif
		basic_bigint<typename Config::allocator_type> big{};
		if (big.parse_decimal(start, p, !ext_num).code == ::fast_io::parse_code::ok)
		{
			void const *ext_p{};
			if (!store_extended_number_in_val<Config>(arena, val_out.tag, ext_p, big)) [[unlikely]]
			{
				err_out = errc::memory_allocation;
				return false;
			}
			write_extra_out += big.reserve_char_size() + 8u;
			val_out.uni.ext = ext_p;
			cur = p;
			return true;
		}
		err_out = errc::invalid_number;
		cur = start;
		return false;
	}

	real_type rv{};
	char_type const *num_begin{start};
	if (ext_num && *num_begin == static_cast<char_type>(u8'+'))
	{
		++num_begin;
	}
	if (!ext_num)
	{
		auto r{::fast_io::io::parse_by_scan(num_begin, p, rv)};
		if (r.code == ::fast_io::parse_code::ok && r.iter == p && !is_nonfinite_float(rv))
		{
			write_extra_out += real_write_pad;
			val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
			val_out.uni.r = rv;
			cur = p;
			return true;
		}
		if (r.code == ::fast_io::parse_code::overflow && r.iter == p &&
			is_decimal_float_token_underflow_to_zero(num_begin, p))
		{
			(void)try_convert_number(neg ? -0.0 : 0.0, rv);
			write_extra_out += real_write_pad;
			val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
			val_out.uni.r = rv;
			cur = p;
			return true;
		}
		if (r.code == ::fast_io::parse_code::overflow || (r.code == ::fast_io::parse_code::ok && is_nonfinite_float(rv)))
		{
			if (has_read_flag(flg, read_flag::bignum_as_raw))
			{
				return store_raw_slice(start, p);
			}
			err_out = errc::numeric_overflow;
			cur = start;
			return false;
		}
	}
	else
	{
		char_type norm_buf[128];
		char_type const *scan_b{num_begin};
		char_type const *scan_e{p};
		if (*num_begin == static_cast<char_type>(u8'.') ||
			(neg && (num_begin + 1 != p) && num_begin[1] == static_cast<char_type>(u8'.')) ||
			p[-1] == static_cast<char_type>(u8'.'))
		{
			::std::size_t const raw_n{static_cast<::std::size_t>(p - num_begin)};
			if (raw_n + 4u <= sizeof(norm_buf) / sizeof(char_type))
			{
				::std::size_t w{};
				char_type const *q{num_begin};
				if (*q == static_cast<char_type>(u8'-'))
				{
					norm_buf[w++] = *q++;
				}
				if (q != p && *q == static_cast<char_type>(u8'.'))
				{
					norm_buf[w++] = static_cast<char_type>(u8'0');
				}
				while (q != p)
				{
					char_type const ch{*q++};
					norm_buf[w++] = ch;
					if (ch == static_cast<char_type>(u8'.') && (q == p || *q == static_cast<char_type>(u8'e') || *q == static_cast<char_type>(u8'E')))
					{
						norm_buf[w++] = static_cast<char_type>(u8'0');
					}
				}
				scan_b = norm_buf;
				scan_e = norm_buf + w;
			}
		}
		auto r{::fast_io::io::parse_by_scan(scan_b, scan_e, rv)};
		if (r.code == ::fast_io::parse_code::ok && r.iter == scan_e &&
			(has_read_flag(flg, read_flag::allow_inf_and_nan) || !is_nonfinite_float(rv)))
		{
			write_extra_out += real_write_pad;
			val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
			val_out.uni.r = rv;
			cur = p;
			return true;
		}
		if (r.code == ::fast_io::parse_code::overflow && r.iter == scan_e &&
			is_decimal_float_token_underflow_to_zero(scan_b, scan_e))
		{
			(void)try_convert_number(neg ? -0.0 : 0.0, rv);
			write_extra_out += real_write_pad;
			val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
			val_out.uni.r = rv;
			cur = p;
			return true;
		}
	}
	if (has_read_flag(flg, read_flag::bignum_as_raw))
	{
		return store_raw_slice(start, p);
	}
	err_out = errc::invalid_number;
	cur = start;
	return false;
}

/// @brief Fused 1-`umulh` Eisel-Lemire Stage-1 -> direct GPR `union` IEEE-754 bit-pack fast path for `double`
///        (`>99.7%` hit rate in 1 multiply with zero XMM transfers and zero `is_nonfinite_float` reloads),
///        falling back seamlessly to the full 2-multiply 128-bit Eisel-Lemire stage for ties/subnormals/other IEC559 types.
template <typename Config>
	requires(!yyjson_decimal<typename Config::real_type> &&
			 ::fast_io::details::scan_decfloat_compute_supported<typename Config::real_type>)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool try_store_eisel_lemire_real(
	::std::int_least32_t const net_exp,
	::std::uint_least64_t const sig,
	bool const neg,
	::std::size_t const tok_n,
	::std::size_t &write_extra_out,
	basic_val<Config> &val_out) noexcept
{
	using char_type = typename Config::char_type;
	using real_type = typename Config::real_type;
	constexpr ::std::size_t max_real_chars{json_float_reserve_bound<char_type, real_type>()};

	if constexpr (::std::same_as<real_type, double> &&
				  sizeof(double) == 8u &&
				  ::std::numeric_limits<double>::is_iec559)
	{
		if (sig == 0ULL)
		{
			if (tok_n < max_real_chars)
			{
				write_extra_out += (max_real_chars - tok_n);
			}
			val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
			val_out.uni.r = __builtin_bit_cast(double, static_cast<::std::uint_least64_t>(neg) << 63u);
			return true;
		}
		if (static_cast<unsigned>(net_exp + 342) <= 650u)
		{
			::std::int_least32_t const lz{static_cast<::std::int_least32_t>(::std::countl_zero(sig))};
			::std::uint_least64_t const sig_norm{sig << static_cast<unsigned>(lz)};
			auto const cache{::fast_io::details::compute_pow10_float64_scan(net_exp)};
			::std::uint_least64_t const ph{::fast_io::intrinsics::umulh(sig_norm, cache.hi)};
			::std::int_least32_t const ub{static_cast<::std::int_least32_t>(ph >> 63u)};
			unsigned const sh{static_cast<unsigned>(ub + 9)};
			::std::uint_least64_t const sh_mask{(::std::uint_least64_t{1u} << sh) - 1u};
			::std::uint_least64_t const tail{ph & sh_mask};
			::std::int_least32_t p2{static_cast<::std::int_least32_t>(
				::fast_io::details::scan_decfloat_binary_power(net_exp) + ub - lz + 1023)};
			if (static_cast<unsigned>(p2 - 1) < 0x7FEu && (tail - 1u) < (sh_mask - 1u))
			{
				::std::uint_least64_t m{ph >> sh};
				m = (m + (m & 1u)) >> 1u;
				if (m >= (::std::uint_least64_t{1u} << 53u))
				{
					m >>= 1u;
					++p2;
				}
				if (p2 < 0x7FF)
				{
					if (tok_n < max_real_chars)
					{
						write_extra_out += (max_real_chars - tok_n);
					}
					::std::uint_least64_t const ieee_bits{
						(static_cast<::std::uint_least64_t>(neg) << 63u) |
						(static_cast<::std::uint_least64_t>(static_cast<::std::uint_least32_t>(p2)) << 52u) |
						(m & 0x000FFFFFFFFFFFFFULL)};
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
					val_out.uni.r = __builtin_bit_cast(double, ieee_bits);
					return true;
				}
			}
		}
	}

	::fast_io::details::scan_decfloat_adjusted_mantissa adj{};
	if (::fast_io::details::scan_decfloat_compute_adjusted<real_type>(net_exp, sig, neg, adj) &&
		adj.power2 >= 0)
	{
		real_type rv{};
		auto const fc{::fast_io::details::scan_decfloat_assign_adjusted(rv, neg, sig, adj)};
		if (fc == ::fast_io::parse_code::ok)
		{
			if (tok_n < max_real_chars)
			{
				write_extra_out += (max_real_chars - tok_n);
			}
			val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
			val_out.uni.r = rv;
			return true;
		}
	}
	return false;
}

/// @brief Register-resident fast JSON number parser with SWAR 8-digit & 4-digit accumulation, 64-bit integer
///        fast path, Clinger 2-instruction `double`, and direct 128-bit Eisel-Lemire float conversion!
template <typename Config, bool BorrowRaw, typename Arena>
[[nodiscard]] inline constexpr bool parse_json_number_into(
	typename Config::char_type const *&cur,
	typename Config::char_type const *end,
	typename Config::char_type *&str_cursor,
	Arena &arena,
	read_flag flg,
	::std::size_t &write_extra_out,
	basic_val<Config> &val_out,
	errc &err_out) noexcept
{
	using char_type = typename Config::char_type;
	using sint_type = typename Config::sint_type;
	using uint_type = typename Config::uint_type;
	using real_type = typename Config::real_type;
	constexpr ::std::size_t real_write_pad{sizeof(real_type) <= 8u ? 32u : 128u};

	char_type const *const start{cur};
	char_type const *p{cur};

	bool neg{false};
	bool const ext_or_inf{has_read_flag(flg, read_flag::allow_ext_number | read_flag::allow_inf_and_nan)};
	if (*p == static_cast<char_type>(u8'-'))
	{
		neg = true;
		++p;
		if (p == end) [[unlikely]]
		{
			err_out = errc::unexpected_end;
			cur = end;
			return false;
		}
	}
	else if (ext_or_inf && *p == static_cast<char_type>(u8'+') && has_read_flag(flg, read_flag::allow_ext_number)) [[unlikely]]
	{
		++p;
		if (p == end) [[unlikely]]
		{
			err_out = errc::unexpected_end;
			cur = end;
			return false;
		}
	}

	auto is_digit = [](char_type c) constexpr noexcept -> bool {
		return static_cast<unsigned>(static_cast<unsigned char>(c) - static_cast<unsigned char>('0')) < 10u;
	};

	::std::uint_least64_t sig{};
	unsigned int_digits{};
	bool int_overflow64{false};

	if (*p == static_cast<char_type>(u8'0'))
	{
		if (ext_or_inf && (end - p) >= 2 && (p[1] == static_cast<char_type>(u8'x') || p[1] == static_cast<char_type>(u8'X'))) [[unlikely]]
		{
			return parse_json_number_slow<Config, BorrowRaw>(
				start, nullptr, neg, false, cur, end, str_cursor, arena, flg, write_extra_out, val_out, err_out);
		}
		++p;
		int_digits = 1u;
		if (p != end && is_digit(*p)) [[unlikely]]
		{
			err_out = errc::invalid_number;
			cur = p;
			return false;
		}
	}
	else if (is_digit(*p)) [[likely]]
	{
		bool swar_finished{false};
		FAST_IO_IF_NOT_CONSTEVAL
		{
			if constexpr (sizeof(char_type) == 1u)
			{
				if (static_cast<::std::size_t>(end - p) >= 8u) [[likely]]
				{
					unsigned n1{};
					::std::uint_least32_t v1{};
					parse_up_to_8digits_swar(reinterpret_cast<char const *>(p), n1, v1);
					sig = v1;
					p += n1;
					int_digits = n1;
					if (n1 < 8u) [[likely]]
					{
						swar_finished = true;
					}
					else if (static_cast<::std::size_t>(end - p) >= 8u) [[likely]]
					{
						unsigned n2{};
						::std::uint_least32_t v2{};
						parse_up_to_8digits_swar(reinterpret_cast<char const *>(p), n2, v2);
						if (n2 != 0u)
						{
							sig = sig * swar_pow10_u64[n2] + v2;
							p += n2;
							int_digits += n2;
						}
						if (n2 < 8u) [[likely]]
						{
							swar_finished = true;
						}
					}
				}
			}
		}
		if (!swar_finished)
		{
			if (int_digits == 0u)
			{
				sig = static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'));
				++p;
				int_digits = 1u;
			}
			while (p != end && int_digits < 19u)
			{
				unsigned const d{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
				if (d >= 10u)
				{
					break;
				}
				sig = sig * 10u + d;
				++p;
				++int_digits;
			}
			if (p != end && is_digit(*p)) [[unlikely]]
			{
				do
				{
					unsigned const d{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
					if (!int_overflow64)
					{
						if (sig > (UINT64_MAX - d) / 10u)
						{
							int_overflow64 = true;
						}
						else
						{
							sig = sig * 10u + d;
						}
					}
					++p;
					++int_digits;
				} while (p != end && is_digit(*p));
			}
		}
	}
	else [[unlikely]]
	{
		if (ext_or_inf)
		{
			if (has_read_flag(flg, read_flag::allow_ext_number) && *p == static_cast<char_type>(u8'.'))
			{
				// Fall through to `.5` decimal fraction below with `int_digits == 0`!
			}
			else
			{
				return parse_json_number_slow<Config, BorrowRaw>(
					start, nullptr, neg, false, cur, end, str_cursor, arena, flg, write_extra_out, val_out, err_out);
			}
		}
		else
		{
			err_out = errc::invalid_number;
			cur = p;
			return false;
		}
	}

	// Fast exit for pure 64-bit integer tokens (no `.`, `e`, `E` following!):
	if (p == end || (*p != static_cast<char_type>(u8'.') && *p != static_cast<char_type>(u8'e') && *p != static_cast<char_type>(u8'E')))
	{
		if (has_read_flag(flg, read_flag::number_as_raw)) [[unlikely]]
		{
			return parse_json_number_slow<Config, BorrowRaw>(
				start, p, neg, false, cur, end, str_cursor, arena, flg, write_extra_out, val_out, err_out);
		}
		if (!int_overflow64) [[likely]]
		{
			if (!neg)
			{
				uint_type uv{};
				if (try_convert_number(sig, uv)) [[likely]]
				{
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::uint);
					val_out.uni.u = uv;
					cur = p;
					return true;
				}
			}
			else if (sig == 0u) [[unlikely]]
			{
				real_type rv{};
				(void)try_convert_number(-0.0, rv);
				write_extra_out += real_write_pad;
				val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
				val_out.uni.r = rv;
				cur = p;
				return true;
			}
			else if (sig <= (static_cast<::std::uint_least64_t>(INT64_MAX) + 1ULL)) [[likely]]
			{
				::std::int_least64_t const s64{
					sig == (static_cast<::std::uint_least64_t>(INT64_MAX) + 1ULL)
						? INT64_MIN
						: -static_cast<::std::int_least64_t>(sig)};
				sint_type sv{};
				if (try_convert_number(s64, sv)) [[likely]]
				{
					val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::sint);
					val_out.uni.i = sv;
					cur = p;
					return true;
				}
			}
		}
		return parse_json_number_slow<Config, BorrowRaw>(
			start, p, neg, false, cur, end, str_cursor, arena, flg, write_extra_out, val_out, err_out);
	}

	// Floating-point / Decimal token (`.`, `e`, `E`):
	bool frac_truncated{false};
	::std::int_least32_t frac_digits{};

	if (*p == static_cast<char_type>(u8'.'))
	{
		++p;
		bool frac_swar_done{false};
		unsigned total_sig_digits{int_digits};
		FAST_IO_IF_NOT_CONSTEVAL
		{
			if constexpr (sizeof(char_type) == 1u)
			{
				if (!int_overflow64 && total_sig_digits <= 11u && static_cast<::std::size_t>(end - p) >= 8u) [[likely]]
				{
					unsigned fn1{};
					::std::uint_least32_t fv1{};
					parse_up_to_8digits_swar(reinterpret_cast<char const *>(p), fn1, fv1);
					if (fn1 == 0u) [[unlikely]]
					{
						if (!has_read_flag(flg, read_flag::allow_ext_number) || int_digits == 0u)
						{
							err_out = errc::invalid_number;
							cur = p;
							return false;
						}
						frac_swar_done = true;
					}
					else
					{
						sig = sig * swar_pow10_u64[fn1] + fv1;
						p += fn1;
						frac_digits = static_cast<::std::int_least32_t>(fn1);
						total_sig_digits += fn1;
						if (fn1 < 8u) [[likely]]
						{
							frac_swar_done = true;
						}
						else if (total_sig_digits <= 11u && static_cast<::std::size_t>(end - p) >= 8u) [[likely]]
						{
							unsigned fn2{};
							::std::uint_least32_t fv2{};
							parse_up_to_8digits_swar(reinterpret_cast<char const *>(p), fn2, fv2);
							if (fn2 != 0u)
							{
								sig = sig * swar_pow10_u64[fn2] + fv2;
								p += fn2;
								frac_digits += static_cast<::std::int_least32_t>(fn2);
								total_sig_digits += fn2;
							}
							if (fn2 < 8u) [[likely]]
							{
								frac_swar_done = true;
							}
						}
					}
				}
			}
		}
		if (!frac_swar_done)
		{
			if (frac_digits == 0 && (p == end || !is_digit(*p))) [[unlikely]]
			{
				if (!has_read_flag(flg, read_flag::allow_ext_number) || int_digits == 0u)
				{
					err_out = (p == end) ? errc::unexpected_end : errc::invalid_number;
					cur = p;
					return false;
				}
			}
			else
			{
				while (p != end && is_digit(*p))
				{
					unsigned const d{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
					if (!int_overflow64 && sig <= (UINT64_MAX - 9u) / 10u)
					{
						sig = sig * 10u + d;
						++frac_digits;
					}
					else
					{
						frac_truncated = true;
					}
					++p;
				}
			}
		}
	}

	::std::int_least32_t explicit_exp{};
	bool exp_huge{false};
	if (p != end && (*p == static_cast<char_type>(u8'e') || *p == static_cast<char_type>(u8'E')))
	{
		++p;
		bool exp_neg{false};
		if (p != end && (*p == static_cast<char_type>(u8'+') || *p == static_cast<char_type>(u8'-')))
		{
			exp_neg = (*p == static_cast<char_type>(u8'-'));
			++p;
		}
		if (p == end || !is_digit(*p)) [[unlikely]]
		{
			err_out = (p == end) ? errc::unexpected_end : errc::invalid_number;
			cur = p;
			return false;
		}
		while (p != end && is_digit(*p))
		{
			unsigned const d{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
			if (explicit_exp < 100000)
			{
				explicit_exp = explicit_exp * 10 + static_cast<::std::int_least32_t>(d);
			}
			else
			{
				exp_huge = true;
			}
			++p;
		}
		if (exp_neg)
		{
			explicit_exp = -explicit_exp;
		}
	}

	if (has_read_flag(flg, read_flag::number_as_raw)) [[unlikely]]
	{
		return parse_json_number_slow<Config, BorrowRaw>(
			start, p, neg, true, cur, end, str_cursor, arena, flg, write_extra_out, val_out, err_out);
	}

	if (!int_overflow64 && !frac_truncated && !exp_huge) [[likely]]
	{
		::std::int_least32_t const net_exp{explicit_exp - frac_digits};
		if constexpr (!yyjson_decimal<real_type> && ::fast_io::details::scan_decfloat_compute_supported<real_type>)
		{
			if (try_store_eisel_lemire_real<Config>(
					net_exp, sig, neg, static_cast<::std::size_t>(p - start), write_extra_out, val_out)) [[likely]]
			{
				cur = p;
				return true;
			}
		}
		if constexpr (::std::same_as<real_type, double>)
		{
			if (sig <= (1ULL << 53u) && net_exp >= -22 && net_exp <= 22)
			{
				double d{static_cast<double>(sig)};
				if (net_exp > 0)
				{
					d *= exact_pow10_f64[net_exp];
				}
				else if (net_exp < 0)
				{
					d /= exact_pow10_f64[-net_exp];
				}
				if (neg)
				{
					d = -d;
				}
				constexpr ::std::size_t max_real_chars{json_float_reserve_bound<char_type, double>()};
				::std::size_t const tok_n{static_cast<::std::size_t>(p - start)};
				if (tok_n < max_real_chars)
				{
					write_extra_out += (max_real_chars - tok_n);
				}
				val_out.tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
				val_out.uni.r = d;
				cur = p;
				return true;
			}
		}
	}

	return parse_json_number_slow<Config, BorrowRaw>(
		start, p, neg, true, cur, end, str_cursor, arena, flg, write_extra_out, val_out, err_out);
}

/// @brief Skips and validates balanced brackets/quotes of a JSON container starting at `*cur == '{'` or `'['`
///        for `lazy_subtree` deferred evaluation and parallel array splitting.
template <bool ExtendedSyntax, ::std::integral char_type>
[[nodiscard]] inline constexpr bool skip_balanced_container(
	char_type const *&cur,
	char_type const *end,
	::std::size_t max_depth,
	errc &err_out,
	read_flag flg = read_flag::noflag) noexcept
{
	char_type const open_ch{*cur};
	unsigned char stack_expect[1024];
	::std::size_t depth{1u};
	if (depth > max_depth || depth > sizeof(stack_expect)) [[unlikely]]
	{
		err_out = errc::depth_exceeded;
		return false;
	}
	stack_expect[0] = (open_ch == static_cast<char_type>(u8'{')) ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
	++cur;

	if constexpr (!ExtendedSyntax && sizeof(char_type) == 1u)
	{
		bool in_str{false};
		bool done{false};
		if (!simd::skip_balanced_container_rfc8259_simd(
				cur, end, stack_expect, sizeof(stack_expect), depth, max_depth, in_str, done, err_out)) [[unlikely]]
		{
			return false;
		}
		if (done) [[likely]]
		{
			return true;
		}
	}

	bool const allow_sq{ExtendedSyntax && has_read_flag(flg, read_flag::allow_single_quoted_str)};
	bool const allow_cmt{ExtendedSyntax && has_read_flag(flg, read_flag::allow_comments)};

	while (cur != end)
	{
		cur = simd::scan_to_structural_or_quote<ExtendedSyntax>(cur, end);
		if (cur == end)
		{
			break;
		}
		auto const c{static_cast<unsigned char>(*cur)};
		if (c == '"' || (allow_sq && c == '\''))
		{
			++cur;
			while (cur != end)
			{
				if (c == '"')
				{
					cur = simd::scan_string_plain_ascii<0x22u>(cur, end);
				}
				else
				{
					cur = simd::scan_string_plain_ascii<0x27u>(cur, end);
				}
				if (cur == end) [[unlikely]]
				{
					err_out = errc::unexpected_end;
					return false;
				}
				auto const sc{static_cast<unsigned char>(*cur)};
				if (sc == c)
				{
					++cur;
					break;
				}
				if (sc == 0x5Cu)
				{
					cur += 2;
					if (cur > end) [[unlikely]]
					{
						err_out = errc::unexpected_end;
						cur = end;
						return false;
					}
					continue;
				}
				++cur;
			}
			continue;
		}
		if constexpr (ExtendedSyntax)
		{
			if (allow_cmt && c == '/')
			{
				if (end - cur < 2) [[unlikely]]
				{
					err_out = errc::unexpected_end;
					return false;
				}
				if (cur[1] == static_cast<char_type>(u8'/'))
				{
					cur += 2;
					while (cur != end && *cur != static_cast<char_type>(u8'\n') && *cur != static_cast<char_type>(u8'\r'))
					{
						++cur;
					}
					continue;
				}
				if (cur[1] == static_cast<char_type>(u8'*'))
				{
					cur += 2;
					bool closed{false};
					while (end - cur >= 2)
					{
						if (cur[0] == static_cast<char_type>(u8'*') && cur[1] == static_cast<char_type>(u8'/'))
						{
							cur += 2;
							closed = true;
							break;
						}
						++cur;
					}
					if (!closed) [[unlikely]]
					{
						err_out = errc::unexpected_end;
						return false;
					}
					continue;
				}
			}
		}
		if (c == '{' || c == '[')
		{
			if (depth >= max_depth || depth >= sizeof(stack_expect)) [[unlikely]]
			{
				err_out = errc::depth_exceeded;
				return false;
			}
			stack_expect[depth++] = (c == '{') ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']');
			++cur;
			continue;
		}
		if (c == '}' || c == ']')
		{
			if (stack_expect[depth - 1u] != c) [[unlikely]]
			{
				err_out = errc::json_structure;
				return false;
			}
			++cur;
			--depth;
			if (depth == 0u)
			{
				return true;
			}
			continue;
		}
		++cur;
	}
	err_out = errc::unexpected_end;
	return false;
}

#if defined(__clang__) && __has_cpp_attribute(clang::preserve_most) && \
	!defined(_WIN32) && !defined(__CYGWIN__) && defined(__x86_64__)
#define FAST_IO_YYJSON_COLD_CC [[clang::preserve_most]]
#else
#define FAST_IO_YYJSON_COLD_CC
#endif

template <typename Config>
struct flat_cold_ctx
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;
	char_type const *first{};
	char_type const *last{};
	basic_doc<Config> *doc{};
	val_type *val_end{};
	char_type *str_alloc_end{};
	char_type *cold_str_cursor{};
	char_type const *err_cur{};
	::std::size_t write_extra_acc{};
	::std::size_t ctn_count{};
	::std::size_t max_seen_depth{};
	::std::size_t max_depth{};
	read_flag flg{read_flag::noflag};
	errc err{errc::ok};
	bool check_utf8{true};
	bool stop_done{false};
};

template <typename Config>
struct flat_grow_pair
{
	basic_val<Config> *val{};
	basic_val<Config> *ctn{};
};

template <typename Config>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
FAST_IO_YYJSON_COLD_CC [[nodiscard]] inline flat_grow_pair<Config> grow_flat_vals_slow(
	flat_cold_ctx<Config> &ctx,
	basic_val<Config> *const val,
	basic_val<Config> *const ctn) noexcept
{
	auto &doc_out{*ctx.doc};
	auto *const old_vals{doc_out.vals_data_mut()};
	::std::size_t const old_cap{doc_out.vals_capacity()};
	::std::size_t const used_vals{static_cast<::std::size_t>(val - old_vals)};
	::std::size_t const ctn_ofs{static_cast<::std::size_t>(ctn - old_vals)};
	::std::size_t const new_cap{old_cap + (old_cap >> 1u) + 16u};
	doc_out.set_counts(used_vals, 0u);
	if (!doc_out.reserve_vals(new_cap)) [[unlikely]]
	{
		return {};
	}
	auto *const new_vals{doc_out.vals_data_mut()};
	::std::size_t const actual_cap{doc_out.vals_capacity()};
	ctx.val_end = new_vals + actual_cap - 4u;
	return {new_vals + used_vals, new_vals + ctn_ofs};
}

template <::std::integral char_type>
struct cold_str_result
{
	char_type const *cur{};
	char_type *str_cursor{};
};

template <bool BorrowStrings, bool Insitu, typename Config>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
FAST_IO_YYJSON_COLD_CC [[nodiscard]] inline cold_str_result<typename Config::char_type> parse_string_rfc8259_cold(
	flat_cold_ctx<Config> &ctx,
	typename Config::char_type const *const str_begin,
	typename Config::char_type const *const p_resume,
	typename Config::char_type *str_cursor,
	basic_val<Config> *const dst_val) noexcept
{
	using char_type = typename Config::char_type;
	constexpr bool copy_to_dst{!BorrowStrings && !Insitu};
	if constexpr (!copy_to_dst)
	{
		str_cursor = ctx.cold_str_cursor;
	}
	char_type *const dst_base{str_cursor};
	char_type const *const last{ctx.last};
	if (p_resume != nullptr && p_resume != last && static_cast<unsigned char>(*p_resume) == 0x5Cu)
	{
		char_type const *next_cur{};
		::std::size_t extra{};
		char_type const *str_p{};
		errc err{errc::ok};
		if (!parse_json_string_escaped_body<0x22u, BorrowStrings, Insitu, copy_to_dst>(
				str_begin, p_resume, next_cur, last, str_cursor, ctx.doc->arena(), ctx.flg, extra, dst_val->tag, str_p, err))
		{
			ctx.err = err;
			ctx.err_cur = next_cur;
			return {nullptr, str_cursor};
		}
		if constexpr (!copy_to_dst)
		{
			ctx.cold_str_cursor = str_cursor;
		}
		ctx.write_extra_acc += extra;
		dst_val->uni.str = str_p;
		return {next_cur, str_cursor};
	}
	char_type const *stop_or_next{};
	::std::size_t len{};
	auto const st{simd::scan_string_rfc8259_fast<copy_to_dst, Insitu>(
		str_begin, last, dst_base, ctx.check_utf8, stop_or_next, len, p_resume)};
	if (st == simd::rfc8259_str_status::ok_noesc) [[likely]]
	{
		dst_val->tag = (static_cast<::std::uint_least64_t>(len) << tag_len_shift) |
					   static_cast<::std::uint_least64_t>(type::str) |
					   static_cast<::std::uint_least64_t>(subtype::noesc);
		if constexpr (copy_to_dst)
		{
			dst_val->uni.str = dst_base;
			str_cursor = dst_base + len + 1u;
		}
		else
		{
			dst_val->uni.str = str_begin;
		}
		return {stop_or_next, str_cursor};
	}
	if (st == simd::rfc8259_str_status::hit_escape)
	{
		char_type const *next_cur{};
		::std::size_t extra{};
		char_type const *str_p{};
		errc err{errc::ok};
		if (!parse_json_string_escaped_body<0x22u, BorrowStrings, Insitu, copy_to_dst>(
				str_begin, stop_or_next, next_cur, last, str_cursor, ctx.doc->arena(), ctx.flg, extra, dst_val->tag, str_p, err))
		{
			ctx.err = err;
			ctx.err_cur = next_cur;
			return {nullptr, str_cursor};
		}
		if constexpr (!copy_to_dst)
		{
			ctx.cold_str_cursor = str_cursor;
		}
		ctx.write_extra_acc += extra;
		dst_val->uni.str = str_p;
		return {next_cur, str_cursor};
	}
	if (st == simd::rfc8259_str_status::ok_raw_utf8)
	{
		dst_val->tag = (static_cast<::std::uint_least64_t>(len) << tag_len_shift) |
					   static_cast<::std::uint_least64_t>(type::str);
		if constexpr (copy_to_dst)
		{
			dst_val->uni.str = dst_base;
			str_cursor = dst_base + len + 1u;
		}
		else
		{
			dst_val->uni.str = str_begin;
		}
		ctx.write_extra_acc += len * 6u + 4u;
		return {stop_or_next, str_cursor};
	}
	ctx.err = (st == simd::rfc8259_str_status::err_eof) ? errc::unexpected_end : errc::invalid_string;
	ctx.err_cur = stop_or_next;
	return {nullptr, str_cursor};
}

/// @brief Tier-1 inline zero-bounds-branch string parser when `last - (cur_io + 1) >= 64` holds!
///        Returns 16-byte register pair from cold fallback (zero `sret` stack buffers, zero `&` spills!).
template <bool BorrowStrings, bool Insitu, bool AllowInlineUtf8 = false, typename Config>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool parse_string_rfc8259_known64(
	typename Config::char_type const *&cur_io,
	[[maybe_unused]] typename Config::char_type *&str_cursor,
	flat_cold_ctx<Config> &ctx,
	basic_val<Config> *const dst_val,
	typename Config::char_type const *const last_in = nullptr,
	bool const check_utf8_in = true) noexcept
{
	using char_type = typename Config::char_type;
	constexpr bool copy_to_dst{!BorrowStrings && !Insitu};
	char_type const *const str_begin{cur_io + 1};
	char_type *const dst_base{copy_to_dst ? str_cursor : nullptr};
	char_type const *const end_p{last_in != nullptr ? last_in : ctx.last};
	bool const chk_utf8{last_in != nullptr ? check_utf8_in : ctx.check_utf8};
	char_type const *next_or_resume{};
	::std::size_t len{};
	if (simd::try_scan_string_rfc8259_short64<copy_to_dst, Insitu, AllowInlineUtf8>(
			str_begin, end_p, dst_base, next_or_resume, len, chk_utf8))
	{
		dst_val->tag = (static_cast<::std::uint_least64_t>(len) << tag_len_shift) |
					   static_cast<::std::uint_least64_t>(type::str) |
					   static_cast<::std::uint_least64_t>(subtype::noesc);
		if constexpr (copy_to_dst)
		{
			dst_val->uni.str = dst_base;
			str_cursor = dst_base + len + 1u;
		}
		else
		{
			dst_val->uni.str = str_begin;
		}
		cur_io = next_or_resume;
		return true;
	}
	auto const cold{parse_string_rfc8259_cold<BorrowStrings, Insitu>(
		ctx, str_begin, next_or_resume, dst_base, dst_val)};
	if (cold.cur == nullptr)
	{
		return false;
	}
	if constexpr (copy_to_dst)
	{
		str_cursor = cold.str_cursor;
	}
	cur_io = cold.cur;
	return true;
}

template <typename Config, bool BorrowRaw>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
FAST_IO_YYJSON_COLD_CC [[nodiscard]] inline cold_str_result<typename Config::char_type> parse_number_rfc8259_cold(
	flat_cold_ctx<Config> &ctx,
	typename Config::char_type const *cur_in,
	typename Config::char_type *str_cursor_in,
	basic_val<Config> *const dst_val) noexcept
{
	if constexpr (BorrowRaw)
	{
		str_cursor_in = ctx.cold_str_cursor;
	}
	::std::size_t extra{};
	errc err{errc::ok};
	if (!parse_json_number_into<Config, BorrowRaw>(
			cur_in, ctx.last, str_cursor_in, ctx.doc->arena(), ctx.flg, extra, *dst_val, err))
	{
		ctx.err = err;
		ctx.err_cur = cur_in;
		return {nullptr, str_cursor_in};
	}
	if constexpr (BorrowRaw)
	{
		ctx.cold_str_cursor = str_cursor_in;
	}
	ctx.write_extra_acc += extra;
	return {cur_in, str_cursor_in};
}

/// @brief Ultra-lean 100%-register-resident RFC 8259 number parser when `last - cur_io >= 65` holds!
///        Combines constant-offset unrolled GPR `1..19`-digit integer scanning (decoupling `cur_next` from value math
///        with zero XMM port stalls) + 64-bit GPR SWAR float fractions + Eisel-Lemire 128-bit `mulx`!
template <typename Config, bool BorrowRaw>
	requires(sizeof(typename Config::char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool parse_number_rfc8259_known64(
	typename Config::char_type const *&cur_io,
	[[maybe_unused]] typename Config::char_type *&str_cursor,
	flat_cold_ctx<Config> &ctx,
	basic_val<Config> *const val_out) noexcept
{
	using char_type = typename Config::char_type;
	using sint_type = typename Config::sint_type;
	using uint_type = typename Config::uint_type;
	using real_type = typename Config::real_type;

	char_type const *const cur_in{cur_io};
	{
		char_type const *p{cur_in};
		bool const neg{*p == static_cast<char_type>(u8'-')};
		p += static_cast<unsigned>(neg);

		::std::uint_least64_t sig{};
		unsigned int_digits{};
		unsigned d{static_cast<unsigned>(static_cast<unsigned char>(p[0]) - static_cast<unsigned char>('0'))};
		if (d == 0u)
		{
			++p;
			d = static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'));
			if (d != static_cast<unsigned>(0u - 2u))
			{
				if (d < 10u)
				{
					goto cold_fallback;
				}
				if ((d & ~0x20u) != 21u)
				{
					if (!neg)
					{
						uint_type uv{};
						if (try_convert_number(0ULL, uv))
						{
							val_out->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::uint);
							val_out->uni.u = uv;
							cur_io = p;
							return true;
						}
					}
					else if constexpr (!yyjson_decimal<real_type>)
					{
						real_type rv{};
						if (try_convert_number(-0.0, rv))
						{
							constexpr ::std::size_t max_real_chars{json_float_reserve_bound<char_type, real_type>()};
							if constexpr (2u < max_real_chars)
							{
								ctx.write_extra_acc += (max_real_chars - 2u);
							}
							val_out->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
							val_out->uni.r = rv;
							cur_io = p;
							return true;
						}
					}
				}
			}
			int_digits = 1u;
		}
		else
		{
			if (d >= 10u)
			{
				goto cold_fallback;
			}
			if constexpr (sizeof(::std::size_t) < 8u)
			{
				::std::uint_least32_t sig32{d};
#define FAST_IO_YYJSON_SCAN_INT_DIGIT32(idx)                                                         \
	d = static_cast<unsigned>(static_cast<unsigned char>(p[idx]) - static_cast<unsigned char>('0')); \
	if (d < 10u)                                                                                     \
	{                                                                                                \
		sig32 = sig32 * 10u + d;                                                                     \
	}                                                                                                \
	else                                                                                             \
	{                                                                                                \
		sig = sig32;                                                                                 \
		p += (idx);                                                                                  \
		int_digits = (idx);                                                                          \
		goto int_done;                                                                               \
	}
				FAST_IO_YYJSON_SCAN_INT_DIGIT32(1u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT32(2u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT32(3u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT32(4u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT32(5u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT32(6u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT32(7u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT32(8u)
#undef FAST_IO_YYJSON_SCAN_INT_DIGIT32
				sig = sig32;
#define FAST_IO_YYJSON_SCAN_INT_DIGIT(idx)                                                           \
	d = static_cast<unsigned>(static_cast<unsigned char>(p[idx]) - static_cast<unsigned char>('0')); \
	if (d < 10u)                                                                                     \
	{                                                                                                \
		sig = sig * 10u + d;                                                                         \
	}                                                                                                \
	else                                                                                             \
	{                                                                                                \
		p += (idx);                                                                                  \
		int_digits = (idx);                                                                          \
		goto int_done;                                                                               \
	}
				FAST_IO_YYJSON_SCAN_INT_DIGIT(9u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(10u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(11u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(12u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(13u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(14u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(15u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(16u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(17u)
				FAST_IO_YYJSON_SCAN_INT_DIGIT(18u)
#undef FAST_IO_YYJSON_SCAN_INT_DIGIT
				d = static_cast<unsigned>(static_cast<unsigned char>(p[19u]) - static_cast<unsigned char>('0'));
				if (d < 10u) [[unlikely]]
				{
					goto cold_fallback;
				}
				p += 19u;
				int_digits = 19u;
			}
			else
			{
				// Constant-offset unrolled 1..19 integer digits (enables 1-cycle TAGE branch-predicted pointer forwarding
				// across `twitter.json` 18-digit IDs, `citm_catalog.json` 9-digit IDs, and `canada.json` 1..3-digit leads!):
				sig = d;
#define FAST_IO_YYJSON_SCAN_INT_HEAD64(idx)                                                          \
	d = static_cast<unsigned>(static_cast<unsigned char>(p[idx]) - static_cast<unsigned char>('0')); \
	if (d < 10u)                                                                                     \
	{                                                                                                \
		sig = sig * 10u + d;                                                                         \
	}                                                                                                \
	else                                                                                             \
	{                                                                                                \
		p += (idx);                                                                                  \
		int_digits = (idx);                                                                          \
		goto int_done;                                                                               \
	}
				FAST_IO_YYJSON_SCAN_INT_HEAD64(1u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(2u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(3u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(4u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(5u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(6u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(7u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(8u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(9u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(10u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(11u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(12u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(13u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(14u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(15u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(16u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(17u)
				FAST_IO_YYJSON_SCAN_INT_HEAD64(18u)
#undef FAST_IO_YYJSON_SCAN_INT_HEAD64
				d = static_cast<unsigned>(static_cast<unsigned char>(p[19u]) - static_cast<unsigned char>('0'));
				if (d < 10u)
				{
					goto cold_fallback;
				}
				p += 19u;
				int_digits = 19u;
			}
		}
	int_done:;

		if (d != static_cast<unsigned>(0u - 2u) && (d & ~0x20u) != 21u)
		{
			if (!neg)
			{
				uint_type uv{};
				if (try_convert_number(sig, uv))
				{
					val_out->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::uint);
					val_out->uni.u = uv;
					cur_io = p;
					return true;
				}
			}
			else if ((sig - 1ULL) <= static_cast<::std::uint_least64_t>(INT64_MAX))
			{
				::std::int_least64_t const s64{static_cast<::std::int_least64_t>(0ULL - sig)};
				sint_type sv{};
				if (try_convert_number(s64, sv))
				{
					val_out->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::sint);
					val_out->uni.i = sv;
					cur_io = p;
					return true;
				}
			}
			goto cold_fallback;
		}

		if constexpr (!yyjson_decimal<real_type> && ::fast_io::details::scan_decfloat_compute_supported<real_type>)
		{
			::std::int_least32_t frac_digits{};
			if (d == static_cast<unsigned>(0u - 2u))
			{
				++p;
				if (int_digits <= 3u)
				{
					if constexpr (sizeof(::std::size_t) < 8u)
					{
						::std::uint_least32_t sig_lo{static_cast<::std::uint_least32_t>(sig)};
						// Block 0 (up to 4 digits -> total <= 7 digits, fits 100% in 32-bit GPR!):
						::std::uint_least32_t c0{};
						__builtin_memcpy(__builtin_addressof(c0), p, 4u);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
						c0 = __builtin_bswap32(c0);
#endif
						::std::uint_least32_t const d0{c0 ^ 0x30303030u};
						::std::uint_least32_t const n0{(d0 | (d0 + 0x06060606u)) & 0xF0F0F0F0u};
						if (n0 != 0u)
						{
							unsigned const fn{static_cast<unsigned>(__builtin_ctz(n0)) >> 3u};
							if (fn == 0u) [[unlikely]]
							{
								goto cold_fallback;
							}
							sig = sig_lo * static_cast<::std::uint_least32_t>(swar_pow10_u64[fn]) +
								  swar4_eval_shifted(d0 << ((4u - fn) << 3u));
							p += fn;
							frac_digits = static_cast<::std::int_least32_t>(fn);
						}
						else
						{
							sig_lo = sig_lo * 10000u + swar4_eval_shifted(d0);
							p += 4u;
							frac_digits = 4;
							// Up to 3 more 4-digit 32-bit SWAR blocks (total <= 16 fractional digits):
							for (unsigned blk{}; blk != 3u; ++blk)
							{
								::std::uint_least32_t ck{};
								__builtin_memcpy(__builtin_addressof(ck), p, 4u);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
								ck = __builtin_bswap32(ck);
#endif
								::std::uint_least32_t const dk{ck ^ 0x30303030u};
								::std::uint_least32_t const nk{(dk | (dk + 0x06060606u)) & 0xF0F0F0F0u};
								if (nk != 0u)
								{
									unsigned const fn{static_cast<unsigned>(__builtin_ctz(nk)) >> 3u};
									if (blk == 0u)
									{
										sig = static_cast<::std::uint_least64_t>(sig_lo) * swar_pow10_u64[fn] +
											  (fn != 0u ? swar4_eval_shifted(dk << ((4u - fn) << 3u)) : 0u);
									}
									else if (fn != 0u)
									{
										sig = sig * swar_pow10_u64[fn] + swar4_eval_shifted(dk << ((4u - fn) << 3u));
									}
									p += fn;
									frac_digits += static_cast<::std::int_least32_t>(fn);
									goto frac32_done;
								}
								if (blk == 0u)
								{
									sig = static_cast<::std::uint_least64_t>(sig_lo) * 10000ULL + swar4_eval_shifted(dk);
								}
								else
								{
									sig = sig * 10000ULL + swar4_eval_shifted(dk);
								}
								p += 4u;
								frac_digits += 4;
							}
							if (static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0')) < 10u)
							{
								goto cold_fallback;
							}
						frac32_done:;
						}
					}
					else
					{
						::std::uint_least64_t chunk0{};
						__builtin_memcpy(__builtin_addressof(chunk0), p, 8u);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
						chunk0 = __builtin_bswap64(chunk0);
#endif
						::std::uint_least64_t const d0_swar{chunk0 ^ 0x3030303030303030ULL};
						::std::uint_least64_t const non0{(d0_swar | (d0_swar + 0x0606060606060606ULL)) & 0xF0F0F0F0F0F0F0F0ULL};
						if (non0 != 0ULL)
						{
							unsigned const fn1{static_cast<unsigned>(__builtin_ctzll(non0)) >> 3u};
							if (fn1 == 0u)
							{
								goto cold_fallback;
							}
							sig = sig * swar_pow10_u64[fn1] + swar8_eval_shifted(d0_swar << ((8u - fn1) << 3u));
							p += fn1;
							frac_digits = static_cast<::std::int_least32_t>(fn1);
						}
						else
						{
							::std::uint_least64_t chunk1{};
							__builtin_memcpy(__builtin_addressof(chunk1), p + 8, 8u);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
							chunk1 = __builtin_bswap64(chunk1);
#endif
							sig = sig * 100000000ULL + swar8_eval_shifted(d0_swar);
							::std::uint_least64_t const d1_swar{chunk1 ^ 0x3030303030303030ULL};
							::std::uint_least64_t const non1{(d1_swar | (d1_swar + 0x0606060606060606ULL)) & 0xF0F0F0F0F0F0F0F0ULL};
							if (non1 != 0ULL)
							{
								unsigned const fn2{static_cast<unsigned>(__builtin_ctzll(non1)) >> 3u};
								if (fn2 != 0u)
								{
									sig = sig * swar_pow10_u64[fn2] + swar8_eval_shifted(d1_swar << ((8u - fn2) << 3u));
								}
								p += 8u + fn2;
								frac_digits = static_cast<::std::int_least32_t>(8u + fn2);
							}
							else
							{
								sig = sig * 100000000ULL + swar8_eval_shifted(d1_swar);
								p += 16u;
								frac_digits = 16;
								unsigned const fd16{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
								if (fd16 < 10u)
								{
									if (int_digits >= 3u)
									{
										goto cold_fallback;
									}
									sig = sig * 10u + fd16;
									++p;
									frac_digits = 17;
									unsigned const fd17{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
									if (fd17 < 10u)
									{
										if (int_digits >= 2u)
										{
											goto cold_fallback;
										}
										sig = sig * 10u + fd17;
										++p;
										frac_digits = 18;
										if (static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0')) < 10u)
										{
											goto cold_fallback;
										}
									}
								}
							}
						}
					}
				}
				else if (int_digits <= 11u)
				{
					unsigned fn1{};
					::std::uint_least32_t fv1{};
					parse_up_to_8digits_swar(reinterpret_cast<char const *>(p), fn1, fv1);
					if (fn1 == 0u ||
						(fn1 == 8u &&
						 static_cast<unsigned>(static_cast<unsigned char>(p[8]) - static_cast<unsigned char>('0')) < 10u))
					{
						goto cold_fallback;
					}
					sig = sig * swar_pow10_u64[fn1] + fv1;
					p += fn1;
					frac_digits = static_cast<::std::int_least32_t>(fn1);
				}
				else
				{
					goto cold_fallback;
				}
			}

			::std::int_least32_t net_exp{-frac_digits};
			if ((static_cast<unsigned char>(*p) | 0x20u) == static_cast<unsigned char>('e'))
			{
				++p;
				bool const eneg{*p == static_cast<char_type>(u8'-')};
				if (eneg || *p == static_cast<char_type>(u8'+'))
				{
					++p;
				}
				unsigned ed{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
				if (ed >= 10u)
				{
					goto cold_fallback;
				}
				++p;
				unsigned const ed1{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
				if (ed1 < 10u)
				{
					ed = ed * 10u + ed1;
					++p;
					unsigned const ed2{static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0'))};
					if (ed2 < 10u)
					{
						ed = ed * 10u + ed2;
						++p;
						if (static_cast<unsigned>(static_cast<unsigned char>(*p) - static_cast<unsigned char>('0')) < 10u)
						{
							goto cold_fallback;
						}
					}
				}
				net_exp += eneg ? -static_cast<::std::int_least32_t>(ed) : static_cast<::std::int_least32_t>(ed);
			}

			if (try_store_eisel_lemire_real<Config>(
					net_exp, sig, neg, static_cast<::std::size_t>(p - cur_in), ctx.write_extra_acc, *val_out))
			{
				cur_io = p;
				return true;
			}
		}
	}

cold_fallback:
	auto const cold{parse_number_rfc8259_cold<Config, BorrowRaw>(
		ctx, cur_in, BorrowRaw ? nullptr : str_cursor, val_out)};
	if (cold.cur == nullptr)
	{
		return false;
	}
	if constexpr (!BorrowRaw)
	{
		str_cursor = cold.str_cursor;
	}
	cur_io = cold.cur;
	return true;
}

template <bool BorrowStrings, bool Insitu, typename Config>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
FAST_IO_YYJSON_COLD_CC [[nodiscard]] inline cold_str_result<typename Config::char_type> parse_root_scalar_rfc8259_cold(
	flat_cold_ctx<Config> &ctx,
	typename Config::char_type const *cur,
	typename Config::char_type *str_cursor,
	basic_val<Config> *const dst_val) noexcept
{
	auto const *const last{ctx.last};
	auto const root_ch{static_cast<unsigned char>(*cur)};
	if (root_ch == '"')
	{
		return parse_string_rfc8259_cold<BorrowStrings, Insitu>(
			ctx, cur + 1, cur + 1, str_cursor, dst_val);
	}
	if ((root_ch >= '0' && root_ch <= '9') || root_ch == '-')
	{
		return parse_number_rfc8259_cold < Config, BorrowStrings || Insitu > (ctx, cur, str_cursor, dst_val);
	}
	if (root_ch == 't')
	{
		if (last - cur >= 4 && cur[1] == 'r' && cur[2] == 'u' && cur[3] == 'e')
		{
			dst_val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::true_v);
			return {cur + 4, str_cursor};
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		ctx.err_cur = cur;
		return {nullptr, str_cursor};
	}
	if (root_ch == 'f')
	{
		if (last - cur >= 5 && cur[1] == 'a' && cur[2] == 'l' && cur[3] == 's' && cur[4] == 'e')
		{
			dst_val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::false_v);
			return {cur + 5, str_cursor};
		}
		ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
		ctx.err_cur = cur;
		return {nullptr, str_cursor};
	}
	if (root_ch == 'n')
	{
		if (last - cur >= 4 && cur[1] == 'u' && cur[2] == 'l' && cur[3] == 'l')
		{
			dst_val->tag = static_cast<::std::uint_least64_t>(type::null);
			return {cur + 4, str_cursor};
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		ctx.err_cur = cur;
		return {nullptr, str_cursor};
	}
	ctx.err = errc::unexpected_character;
	ctx.err_cur = cur;
	return {nullptr, str_cursor};
}

template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool
skip_pretty_indent_known64(char_type const *&cur, char_type const *const last, unsigned char &ch_out) noexcept
{
	if constexpr (sizeof(::std::size_t) >= 8u)
	{
		char_type const *const base{cur};
		char_type const *p4{};
#define FAST_IO_YYJSON_INDENT_STEP4(off)                             \
	{                                                                \
		::std::uint_least32_t s4{};                                  \
		__builtin_memcpy(__builtin_addressof(s4), base + (off), 4u); \
		if (s4 != 0x20202020u)                                       \
		{                                                            \
			p4 = base + (off);                                       \
			goto indent_check4;                                      \
		}                                                            \
	}
		FAST_IO_YYJSON_INDENT_STEP4(0u)
		FAST_IO_YYJSON_INDENT_STEP4(4u)
		FAST_IO_YYJSON_INDENT_STEP4(8u)
		FAST_IO_YYJSON_INDENT_STEP4(12u)
		FAST_IO_YYJSON_INDENT_STEP4(16u)
		FAST_IO_YYJSON_INDENT_STEP4(20u)
		FAST_IO_YYJSON_INDENT_STEP4(24u)
		FAST_IO_YYJSON_INDENT_STEP4(28u)
#undef FAST_IO_YYJSON_INDENT_STEP4
		cur = base + 32u;
		goto indent_tail;
	indent_check4:
	{
		auto const c0{static_cast<unsigned char>(p4[0u])};
		if (c0 != 0x20u)
		{
			cur = p4;
			if (c0 > 0x20u)
			{
				ch_out = c0;
				return true;
			}
			goto indent_tail;
		}
		auto const c1{static_cast<unsigned char>(p4[1u])};
		if (c1 != 0x20u)
		{
			cur = p4 + 1u;
			if (c1 > 0x20u)
			{
				ch_out = c1;
				return true;
			}
			goto indent_tail;
		}
		auto const c2{static_cast<unsigned char>(p4[2u])};
		if (c2 != 0x20u)
		{
			cur = p4 + 2u;
			if (c2 > 0x20u)
			{
				ch_out = c2;
				return true;
			}
			goto indent_tail;
		}
		auto const c3{static_cast<unsigned char>(p4[3u])};
		cur = p4 + 3u;
		if (c3 > 0x20u)
		{
			ch_out = c3;
			return true;
		}
	}
	indent_tail:
		cur = simd::skip_whitespace_simd_tail(cur, last);
	}
	else
	{
		cur = simd::skip_whitespace(cur, last);
	}
	if (cur == last)
	{
		return false;
	}
	ch_out = static_cast<unsigned char>(*cur);
	return true;
}

/// @brief Zero-lambda, 100%-register-resident flat `goto` RFC 8259 DOM reader (`sizeof(char_type) == 1`).
///        Zero local variables ever have `&` taken across non-inlined calls, keeping `cur`, `val`, `val_end`,
///        `ctn`, `ctn_len`, `str_cursor`, and `safe_end` permanently in CPU registers with 0 stack spills!
template <bool BorrowStrings, bool Insitu, typename Config, bool PrettyHint = false>
	requires(sizeof(typename Config::char_type) == 1u)
[[nodiscard]] inline errc read_doc_rfc8259_flat(
	typename Config::char_type const *const first,
	typename Config::char_type const *const last,
	basic_doc<Config> &doc_out,
	read_options const &opts,
	typename Config::char_type const *&consumed_out,
	::std::size_t &err_pos_out,
	::std::size_t const padding_elems = 0u,
	::std::size_t const sentinel_padded_elems = 0u) noexcept
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	constexpr ::std::uint_least32_t lit_true_u32{0x74727565u};
	constexpr ::std::uint_least32_t lit_fals_u32{0x66616C73u};
	constexpr ::std::uint_least32_t lit_null_u32{0x6E756C6Cu};
#else
	constexpr ::std::uint_least32_t lit_true_u32{0x65757274u};
	constexpr ::std::uint_least32_t lit_fals_u32{0x736C6166u};
	constexpr ::std::uint_least32_t lit_null_u32{0x6C6C756Eu};
#endif

	doc_out.reset_for_reuse();
	read_flag const flg{opts.effective_flags()};
	char_type const *cur{first};
	err_pos_out = 0u;

	if (first == last)
	{
		consumed_out = first;
		return errc::empty_content;
	}

	if (has_read_flag(flg, read_flag::allow_bom) && (last - cur) >= 3 &&
		static_cast<unsigned char>(cur[0]) == 0xEFu &&
		static_cast<unsigned char>(cur[1]) == 0xBBu &&
		static_cast<unsigned char>(cur[2]) == 0xBFu)
	{
		cur += 3;
	}

	if (static_cast<unsigned char>(*cur) <= 0x20u)
	{
		cur = simd::skip_whitespace(cur, last);
		if (cur == last)
		{
			err_pos_out = static_cast<::std::size_t>(cur - first);
			consumed_out = cur;
			return errc::empty_content;
		}
	}

	::std::size_t const input_rem{static_cast<::std::size_t>(last - cur)};
	bool const stop_done{has_read_flag(flg, read_flag::stop_when_done)};
	::std::size_t const est_vals_raw{
		stop_done
			? (input_rem < 512u ? ((input_rem >> 2u) + 16u) : 64u)
			: ((input_rem >> (PrettyHint ? 3u : 2u)) + 16u)};
	::std::size_t const est_vals{est_vals_raw < 16u ? 16u : est_vals_raw};

	char_type *str_cursor{};
	char_type *str_alloc_end{};
	if constexpr (!Insitu && !BorrowStrings)
	{
		::std::size_t const str_chars{input_rem + 64u};
		::std::size_t const str_bytes{str_chars * sizeof(char_type)};
		bool combined_ok{false};
		if (!stop_done && doc_out.arena().has_external_buffer())
		{
			::std::size_t const max_vals{(input_rem >> 1u) + 16u};
			if (doc_out.vals_capacity() < max_vals &&
				max_vals <= (SIZE_MAX - str_bytes) / sizeof(val_type) &&
				doc_out.arena().current_chunk_avail() >= max_vals * sizeof(val_type) + str_bytes + 64u)
			{
				::std::size_t const vals_bytes{max_vals * sizeof(val_type)};
				char *slab{doc_out.arena().allocate_bytes(vals_bytes + str_bytes, alignof(val_type))};
				if (slab != nullptr)
				{
					doc_out.adopt_arena_vals(reinterpret_cast<val_type *>(slab), max_vals);
					str_cursor = reinterpret_cast<char_type *>(slab + vals_bytes);
					str_alloc_end = str_cursor + str_chars;
					combined_ok = true;
				}
			}
		}
		if (!combined_ok && doc_out.vals_capacity() < est_vals)
		{
			::std::size_t const vals_bytes{est_vals * sizeof(val_type)};
			char *slab{doc_out.arena().allocate_bytes(vals_bytes + str_bytes, alignof(val_type))};
			if (slab == nullptr)
			{
				return errc::memory_allocation;
			}
			doc_out.adopt_arena_vals(reinterpret_cast<val_type *>(slab), est_vals);
			str_cursor = reinterpret_cast<char_type *>(slab + vals_bytes);
			str_alloc_end = str_cursor + str_chars;
			combined_ok = true;
		}
		if (!combined_ok)
		{
			str_cursor = doc_out.arena().template allocate_chars<char_type>(str_chars);
			if (str_cursor == nullptr || !doc_out.reserve_vals(est_vals))
			{
				return errc::memory_allocation;
			}
			str_alloc_end = str_cursor + str_chars;
		}
	}
	else
	{
		bool pool_vals_ok{false};
		if (!stop_done && doc_out.arena().has_external_buffer())
		{
			::std::size_t const max_vals{(input_rem >> 1u) + 16u};
			if (doc_out.vals_capacity() < max_vals &&
				max_vals <= SIZE_MAX / sizeof(val_type) &&
				doc_out.arena().current_chunk_avail() >= max_vals * sizeof(val_type) + 64u)
			{
				char *slab{doc_out.arena().allocate_bytes(max_vals * sizeof(val_type), alignof(val_type))};
				if (slab != nullptr)
				{
					doc_out.adopt_arena_vals(reinterpret_cast<val_type *>(slab), max_vals);
					pool_vals_ok = true;
				}
			}
		}
		if (!pool_vals_ok && !doc_out.reserve_vals(est_vals))
		{
			return errc::memory_allocation;
		}
	}

	flat_cold_ctx<Config> ctx{};
	ctx.first = first;
	ctx.last = last;
	ctx.doc = __builtin_addressof(doc_out);
	ctx.str_alloc_end = str_alloc_end;
	ctx.max_seen_depth = 1u;
	ctx.max_depth = opts.max_depth;
	bool const check_utf8{!has_read_flag(flg, read_flag::allow_invalid_unicode)};
	ctx.flg = flg;
	ctx.check_utf8 = check_utf8;
	ctx.stop_done = stop_done;

	val_type *val{doc_out.vals_data_mut()};
	val_type *val_end{val + doc_out.vals_capacity() - 4u};
	ctx.val_end = val_end;
	val_type *ctn{val};
	::std::size_t ctn_len{};
	::std::size_t depth{1u};
	::std::size_t ctn_count{};
	::std::size_t max_seen_depth{1u};
	::std::size_t const max_depth{opts.max_depth};
	::std::size_t const logical_span{static_cast<::std::size_t>(last - first)};
	::std::size_t const safe_phys_span{
		(sentinel_padded_elems <= (~::std::size_t{} - logical_span)) ? (logical_span + sentinel_padded_elems) : ~::std::size_t{}};
	::std::size_t const safe_avail{(safe_phys_span >= 68u) ? (safe_phys_span - 68u) : 0u};
	char_type const *const safe_end{first + (safe_avail < logical_span ? safe_avail : logical_span)};

	auto const root_ch{static_cast<unsigned char>(*cur)};
	if (root_ch == '{')
	{
		if (max_depth == 0u)
		{
			goto fail_depth;
		}
		val[0].tag = static_cast<::std::uint_least64_t>(type::obj);
		val[0].uni.ofs = 0u;
		++val;
		ctn_count = 1u;
		++cur;
		goto obj_first_key;
	}
	if (root_ch == '[')
	{
		if (max_depth == 0u)
		{
			goto fail_depth;
		}
		val[0].tag = static_cast<::std::uint_least64_t>(type::arr);
		val[0].uni.ofs = 0u;
		++val;
		ctn_count = 1u;
		++cur;
		goto arr_first_val;
	}
	if (has_read_flag(flg, read_flag::require_root_ctn))
	{
		ctx.err = errc::json_structure;
		goto fail_at_cur;
	}
	max_seen_depth = 0u;
	{
		auto const rc{parse_root_scalar_rfc8259_cold<BorrowStrings, Insitu>(
			ctx, cur, str_cursor, val)};
		if (rc.cur == nullptr)
		{
			goto fail_from_ctx;
		}
		cur = rc.cur;
		if constexpr (!Insitu && !BorrowStrings)
		{
			str_cursor = rc.str_cursor;
		}
	}
	++val;
	goto doc_end;

obj_first_key:
	if constexpr (PrettyHint)
	{
		if (cur < safe_end)
		{
			if (*cur == static_cast<char_type>(u8'\n'))
			{
				++cur;
			}
			unsigned char nch{};
			if (!skip_pretty_indent_known64(cur, last, nch))
			{
				goto fail_eof;
			}
			if (nch == 0x22u && cur < safe_end)
			{
				goto obj_key_known64;
			}
			if (nch == static_cast<unsigned char>('}'))
			{
				++cur;
				goto obj_close;
			}
			goto obj_key_tail;
		}
	}
	if (cur < safe_end)
	{
		if (*cur == static_cast<char_type>(u8'"'))
		{
			goto obj_key_known64;
		}
		if (static_cast<unsigned char>(*cur) <= 0x20u)
		{
			cur = simd::skip_whitespace(cur, last);
			if (cur == last)
			{
				goto fail_eof;
			}
			if (*cur == static_cast<char_type>(u8'"') && cur < safe_end)
			{
				goto obj_key_known64;
			}
		}
	}
	else
	{
		cur = simd::skip_whitespace(cur, last);
		if (cur == last)
		{
			goto fail_eof;
		}
	}
	if (*cur == static_cast<char_type>(u8'}'))
	{
		++cur;
		goto obj_close;
	}
	goto obj_key_tail;

obj_next_key:
	if constexpr (PrettyHint)
	{
		if (cur < safe_end)
		{
			if (*cur == static_cast<char_type>(u8'\n'))
			{
				++cur;
			}
			unsigned char nch{};
			if (!skip_pretty_indent_known64(cur, last, nch))
			{
				goto fail_eof;
			}
			if (nch == 0x22u && cur < safe_end)
			{
				goto obj_key_known64;
			}
			goto obj_key_tail;
		}
	}
	if (cur < safe_end)
	{
		if (*cur == static_cast<char_type>(u8'"'))
		{
			goto obj_key_known64;
		}
		if (static_cast<unsigned char>(*cur) <= 0x20u)
		{
			cur = simd::skip_whitespace(cur, last);
			if (cur == last)
			{
				goto fail_eof;
			}
			if (*cur == static_cast<char_type>(u8'"') && cur < safe_end)
			{
				goto obj_key_known64;
			}
		}
	}
	else
	{
		cur = simd::skip_whitespace(cur, last);
		if (cur == last)
		{
			goto fail_eof;
		}
	}

obj_key_tail:
	if (*cur != static_cast<char_type>(u8'"'))
	{
		ctx.err = errc::json_structure;
		goto fail_at_cur;
	}
	if (val >= val_end)
	{
		auto const gr{grow_flat_vals_slow(ctx, val, ctn)};
		if (gr.val == nullptr)
		{
			goto fail_oom;
		}
		val = gr.val;
		ctn = gr.ctn;
		val_end = ctx.val_end;
	}
	{
		auto const kc{parse_string_rfc8259_cold<BorrowStrings, Insitu>(
			ctx, cur + 1, cur + 1, str_cursor, val)};
		if (kc.cur == nullptr)
		{
			goto fail_from_ctx;
		}
		cur = kc.cur;
		if constexpr (!Insitu && !BorrowStrings)
		{
			str_cursor = kc.str_cursor;
		}
	}
	++val;
	goto obj_after_key;

obj_key_known64:
	if (val >= val_end)
	{
		auto const gr{grow_flat_vals_slow(ctx, val, ctn)};
		if (gr.val == nullptr)
		{
			goto fail_oom;
		}
		val = gr.val;
		ctn = gr.ctn;
		val_end = ctx.val_end;
	}
	if (!parse_string_rfc8259_known64<BorrowStrings, Insitu>(
			cur, str_cursor, ctx, val, last, check_utf8))
	{
		goto fail_from_ctx;
	}
	++val;

obj_after_key:
	if (cur < safe_end)
	{
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ != __ORDER_BIG_ENDIAN__)
		::std::uint_least32_t ksep{};
		__builtin_memcpy(__builtin_addressof(ksep), cur, 4u);
		if constexpr (PrettyHint)
		{
			if ((ksep & 0xFFFFu) == 0x203Au && static_cast<unsigned char>(ksep >> 16u) > 0x20u)
			{
				cur += 2;
				goto obj_val_known64;
			}
			if ((ksep & 0xFFu) == 0x3Au && static_cast<unsigned char>((ksep >> 8u) & 0xFFu) > 0x20u)
			{
				++cur;
				goto obj_val_known64;
			}
		}
		else
		{
			if ((ksep & 0xFFu) == 0x3Au && static_cast<unsigned char>((ksep >> 8u) & 0xFFu) > 0x20u)
			{
				++cur;
				goto obj_val_known64;
			}
			if ((ksep & 0xFFFFu) == 0x203Au && static_cast<unsigned char>(ksep >> 16u) > 0x20u)
			{
				cur += 2;
				goto obj_val_known64;
			}
		}
#endif
		if (*cur == static_cast<char_type>(u8':'))
		{
			++cur;
			if (*cur == static_cast<char_type>(u8' '))
			{
				++cur;
			}
			if (static_cast<unsigned char>(*cur) > 0x20u)
			{
				goto obj_val_known64;
			}
			cur = simd::skip_whitespace(cur, last);
			if (cur == last)
			{
				goto fail_eof;
			}
			if (cur < safe_end)
			{
				goto obj_val_known64;
			}
			goto obj_val_tail;
		}
	}
	cur = simd::skip_whitespace(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (*cur != static_cast<char_type>(u8':'))
	{
		ctx.err = errc::json_structure;
		goto fail_at_cur;
	}
	++cur;
	cur = simd::skip_whitespace(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (cur < safe_end)
	{
		goto obj_val_known64;
	}
	goto obj_val_tail;

obj_val_known64:
{
	auto const vch{static_cast<unsigned char>(*cur)};
	if (vch == '"')
	{
		if (!parse_string_rfc8259_known64<BorrowStrings, Insitu, true>(
				cur, str_cursor, ctx, val, last, check_utf8))
		{
			goto fail_from_ctx;
		}
		++val;
		++ctn_len;
		goto obj_after_val;
	}
	if ((vch >= '0' && vch <= '9') || vch == '-')
	{
		if (!parse_number_rfc8259_known64<Config, (BorrowStrings || Insitu)>(cur, str_cursor, ctx, val))
		{
			goto fail_from_ctx;
		}
		++val;
		++ctn_len;
		goto obj_after_val;
	}
	switch (vch)
	{
	case '{':
		if (depth >= max_depth)
		{
			goto fail_depth;
		}
		++ctn_len;
		ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
				   static_cast<::std::uint_least64_t>(type::obj);
		val->uni.ofs = static_cast<::std::size_t>(val - ctn);
		ctn = val;
		++val;
		ctn_len = 0u;
		++ctn_count;
		++depth;
		if (depth > max_seen_depth)
		{
			max_seen_depth = depth;
		}
		++cur;
		goto obj_first_key;
	case '[':
		if (depth >= max_depth)
		{
			goto fail_depth;
		}
		++ctn_len;
		ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
				   static_cast<::std::uint_least64_t>(type::obj);
		val->uni.ofs = static_cast<::std::size_t>(val - ctn);
		ctn = val;
		++val;
		ctn_len = 0u;
		++ctn_count;
		++depth;
		if (depth > max_seen_depth)
		{
			max_seen_depth = depth;
		}
		++cur;
		goto arr_first_val;
	case 't':
	{
		::std::uint_least32_t w4{};
		__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
		if (w4 == lit_true_u32)
		{
			val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
					   static_cast<::std::uint_least64_t>(subtype::true_v);
			++val;
			cur += 4;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	case 'f':
	{
		::std::uint_least32_t w4{};
		__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
		if (w4 == lit_fals_u32 && cur[4] == static_cast<char_type>(u8'e'))
		{
			val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
					   static_cast<::std::uint_least64_t>(subtype::false_v);
			++val;
			cur += 5;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	case 'n':
	{
		::std::uint_least32_t w4{};
		__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
		if (w4 == lit_null_u32)
		{
			val->tag = static_cast<::std::uint_least64_t>(type::null);
			++val;
			cur += 4;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	default:
		ctx.err = errc::unexpected_character;
		goto fail_at_cur;
	}
}

obj_val_tail:
{
	auto const vch{static_cast<unsigned char>(*cur)};
	if (vch == '"')
	{
		auto const vc{parse_string_rfc8259_cold<BorrowStrings, Insitu>(
			ctx, cur + 1, cur + 1, str_cursor, val)};
		if (vc.cur == nullptr)
		{
			goto fail_from_ctx;
		}
		cur = vc.cur;
		if constexpr (!Insitu && !BorrowStrings)
		{
			str_cursor = vc.str_cursor;
		}
		++val;
		++ctn_len;
		goto obj_after_val;
	}
	if ((vch >= '0' && vch <= '9') || vch == '-')
	{
		auto const nc{parse_number_rfc8259_cold < Config, BorrowStrings || Insitu > (ctx, cur, str_cursor, val)};
		if (nc.cur == nullptr)
		{
			goto fail_from_ctx;
		}
		cur = nc.cur;
		if constexpr (!Insitu && !BorrowStrings)
		{
			str_cursor = nc.str_cursor;
		}
		++val;
		++ctn_len;
		goto obj_after_val;
	}
	if (vch == '{' || vch == '[')
	{
		goto obj_val_known64;
	}
	if (vch == 't')
	{
		if (last - cur >= 4 && cur[1] == 'r' && cur[2] == 'u' && cur[3] == 'e')
		{
			val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
					   static_cast<::std::uint_least64_t>(subtype::true_v);
			++val;
			cur += 4;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	if (vch == 'f')
	{
		if (last - cur >= 5 && cur[1] == 'a' && cur[2] == 'l' && cur[3] == 's' && cur[4] == 'e')
		{
			val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
					   static_cast<::std::uint_least64_t>(subtype::false_v);
			++val;
			cur += 5;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	if (vch == 'n')
	{
		if (last - cur >= 4 && cur[1] == 'u' && cur[2] == 'l' && cur[3] == 'l')
		{
			val->tag = static_cast<::std::uint_least64_t>(type::null);
			++val;
			cur += 4;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	ctx.err = errc::unexpected_character;
	goto fail_at_cur;
}

obj_after_val:
	if constexpr (PrettyHint)
	{
		if (cur < safe_end)
		{
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ != __ORDER_BIG_ENDIAN__)
			::std::uint_least16_t vsep{};
			__builtin_memcpy(__builtin_addressof(vsep), cur, 2u);
			if (vsep == 0x0A2Cu)
			{
				cur += 2;
				unsigned char nch{};
				if (!skip_pretty_indent_known64(cur, last, nch))
				{
					goto fail_eof;
				}
				if (nch == 0x22u && cur < safe_end)
				{
					goto obj_key_known64;
				}
				goto obj_key_tail;
			}
#endif
			if (*cur == static_cast<char_type>(u8','))
			{
				++cur;
				if (*cur == static_cast<char_type>(u8'\n'))
				{
					++cur;
					unsigned char nch{};
					if (!skip_pretty_indent_known64(cur, last, nch))
					{
						goto fail_eof;
					}
					if (nch == 0x22u && cur < safe_end)
					{
						goto obj_key_known64;
					}
					goto obj_key_tail;
				}
				if (*cur == static_cast<char_type>(u8'"'))
				{
					goto obj_key_known64;
				}
				goto obj_next_key;
			}
			if (*cur == static_cast<char_type>(u8'\n'))
			{
				++cur;
				unsigned char nch{};
				if (!skip_pretty_indent_known64(cur, last, nch))
				{
					goto fail_eof;
				}
				if (nch == static_cast<unsigned char>('}'))
				{
					++cur;
					goto obj_close;
				}
				if (nch == static_cast<unsigned char>(','))
				{
					++cur;
					goto obj_next_key;
				}
				ctx.err = errc::json_structure;
				goto fail_at_cur;
			}
			if (*cur == static_cast<char_type>(u8'}'))
			{
				++cur;
				goto obj_close;
			}
		}
	}
	if (cur < safe_end)
	{
		if (*cur == static_cast<char_type>(u8','))
		{
			++cur;
			if (*cur == static_cast<char_type>(u8'"'))
			{
				goto obj_key_known64;
			}
			goto obj_next_key;
		}
		if (*cur == static_cast<char_type>(u8'}'))
		{
			++cur;
			goto obj_close;
		}
	}
	cur = simd::skip_whitespace(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (*cur == static_cast<char_type>(u8','))
	{
		++cur;
		goto obj_next_key;
	}
	if (*cur == static_cast<char_type>(u8'}'))
	{
		++cur;
		goto obj_close;
	}
	ctx.err = errc::json_structure;
	goto fail_at_cur;

obj_close:
{
	::std::size_t const pdelta{ctn->uni.ofs};
	ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
			   static_cast<::std::uint_least64_t>(type::obj);
	ctn->uni.ofs = static_cast<::std::size_t>(val - ctn);
	--depth;
	if (pdelta == 0u)
	{
		goto doc_end;
	}
	ctn -= pdelta;
	ctn_len = static_cast<::std::size_t>(ctn->tag >> tag_len_shift);
	if ((ctn->tag & type_mask) == static_cast<::std::uint_least64_t>(type::obj))
	{
		goto obj_after_val;
	}
	goto arr_after_val;
}

arr_first_val:
	if constexpr (PrettyHint)
	{
		if (cur < safe_end)
		{
			if (static_cast<unsigned char>(*cur) > 0x20u)
			{
				if (*cur == static_cast<char_type>(u8']'))
				{
					++cur;
					goto arr_close;
				}
				goto arr_val_known64;
			}
			if (*cur == static_cast<char_type>(u8'\n'))
			{
				++cur;
			}
			unsigned char nch{};
			if (!skip_pretty_indent_known64(cur, last, nch))
			{
				goto fail_eof;
			}
			if (nch == static_cast<unsigned char>(']'))
			{
				++cur;
				goto arr_close;
			}
			if (cur < safe_end)
			{
				goto arr_val_known64;
			}
			goto arr_val_tail;
		}
	}
	if (cur < safe_end)
	{
		if (static_cast<unsigned char>(*cur) > 0x20u)
		{
			if (*cur == static_cast<char_type>(u8']'))
			{
				++cur;
				goto arr_close;
			}
			goto arr_val_known64;
		}
	}
	cur = simd::skip_whitespace(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (*cur == static_cast<char_type>(u8']'))
	{
		++cur;
		goto arr_close;
	}
	if (cur < safe_end)
	{
		goto arr_val_known64;
	}
	goto arr_val_tail;

arr_next_val:
	if (cur < safe_end)
	{
		if (static_cast<unsigned char>(*cur) > 0x20u)
		{
			goto arr_val_known64;
		}
	}
	cur = simd::skip_whitespace(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (cur < safe_end)
	{
		goto arr_val_known64;
	}
	goto arr_val_tail;

arr_val_known64:
	if (val >= val_end)
	{
		auto const gr{grow_flat_vals_slow(ctx, val, ctn)};
		if (gr.val == nullptr)
		{
			goto fail_oom;
		}
		val = gr.val;
		ctn = gr.ctn;
		val_end = ctx.val_end;
	}
	{
		auto const vch{static_cast<unsigned char>(*cur)};
		if ((vch >= '0' && vch <= '9') || vch == '-')
		{
			if (!parse_number_rfc8259_known64<Config, (BorrowStrings || Insitu)>(cur, str_cursor, ctx, val))
			{
				goto fail_from_ctx;
			}
			++val;
			++ctn_len;
			goto arr_after_val;
		}
		if (vch == '"')
		{
			if (!parse_string_rfc8259_known64<BorrowStrings, Insitu, true>(
					cur, str_cursor, ctx, val, last))
			{
				goto fail_from_ctx;
			}
			++val;
			++ctn_len;
			goto arr_after_val;
		}
		switch (vch)
		{
		case '[':
			if (depth >= max_depth)
			{
				goto fail_depth;
			}
			++ctn_len;
			ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
					   static_cast<::std::uint_least64_t>(type::arr);
			val->uni.ofs = static_cast<::std::size_t>(val - ctn);
			ctn = val;
			++val;
			ctn_len = 0u;
			++ctn_count;
			++depth;
			if (depth > max_seen_depth)
			{
				max_seen_depth = depth;
			}
			++cur;
			goto arr_first_val;
		case '{':
			if (depth >= max_depth)
			{
				goto fail_depth;
			}
			++ctn_len;
			ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
					   static_cast<::std::uint_least64_t>(type::arr);
			val->uni.ofs = static_cast<::std::size_t>(val - ctn);
			ctn = val;
			++val;
			ctn_len = 0u;
			++ctn_count;
			++depth;
			if (depth > max_seen_depth)
			{
				max_seen_depth = depth;
			}
			++cur;
			goto obj_first_key;
		case 't':
		{
			::std::uint_least32_t w4{};
			__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
			if (w4 == lit_true_u32)
			{
				val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::true_v);
				++val;
				cur += 4;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		case 'f':
		{
			::std::uint_least32_t w4{};
			__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
			if (w4 == lit_fals_u32 && cur[4] == static_cast<char_type>(u8'e'))
			{
				val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::false_v);
				++val;
				cur += 5;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		case 'n':
		{
			::std::uint_least32_t w4{};
			__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
			if (w4 == lit_null_u32)
			{
				val->tag = static_cast<::std::uint_least64_t>(type::null);
				++val;
				cur += 4;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		default:
			ctx.err = errc::unexpected_character;
			goto fail_at_cur;
		}
	}

arr_val_tail:
	if (val >= val_end)
	{
		auto const gr{grow_flat_vals_slow(ctx, val, ctn)};
		if (gr.val == nullptr)
		{
			goto fail_oom;
		}
		val = gr.val;
		ctn = gr.ctn;
		val_end = ctx.val_end;
	}
	{
		auto const vch{static_cast<unsigned char>(*cur)};
		if ((vch >= '0' && vch <= '9') || vch == '-')
		{
			auto const nc{parse_number_rfc8259_cold < Config, BorrowStrings || Insitu > (ctx, cur, str_cursor, val)};
			if (nc.cur == nullptr)
			{
				goto fail_from_ctx;
			}
			cur = nc.cur;
			if constexpr (!Insitu && !BorrowStrings)
			{
				str_cursor = nc.str_cursor;
			}
			++val;
			++ctn_len;
			goto arr_after_val;
		}
		if (vch == '"')
		{
			auto const vc{parse_string_rfc8259_cold<BorrowStrings, Insitu>(
				ctx, cur + 1, cur + 1, str_cursor, val)};
			if (vc.cur == nullptr)
			{
				goto fail_from_ctx;
			}
			cur = vc.cur;
			if constexpr (!Insitu && !BorrowStrings)
			{
				str_cursor = vc.str_cursor;
			}
			++val;
			++ctn_len;
			goto arr_after_val;
		}
		if (vch == '[' || vch == '{')
		{
			goto arr_val_known64;
		}
		if (vch == 't')
		{
			if (last - cur >= 4 && cur[1] == 'r' && cur[2] == 'u' && cur[3] == 'e')
			{
				val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::true_v);
				++val;
				cur += 4;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		if (vch == 'f')
		{
			if (last - cur >= 5 && cur[1] == 'a' && cur[2] == 'l' && cur[3] == 's' && cur[4] == 'e')
			{
				val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::false_v);
				++val;
				cur += 5;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		if (vch == 'n')
		{
			if (last - cur >= 4 && cur[1] == 'u' && cur[2] == 'l' && cur[3] == 'l')
			{
				val->tag = static_cast<::std::uint_least64_t>(type::null);
				++val;
				cur += 4;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		ctx.err = errc::unexpected_character;
		goto fail_at_cur;
	}

arr_after_val:
	if constexpr (PrettyHint)
	{
		if (cur < safe_end)
		{
			if (*cur == static_cast<char_type>(u8','))
			{
				++cur;
				auto next_ch{static_cast<unsigned char>(*cur)};
				if (next_ch > 0x20u)
				{
					goto arr_val_known64;
				}
				if (next_ch == 0x20u)
				{
					++cur;
					next_ch = static_cast<unsigned char>(*cur);
					if (next_ch > 0x20u)
					{
						goto arr_val_known64;
					}
				}
				if (next_ch == 0x0Au)
				{
					++cur;
				}
				unsigned char nch{};
				if (!skip_pretty_indent_known64(cur, last, nch))
				{
					goto fail_eof;
				}
				if (cur < safe_end)
				{
					goto arr_val_known64;
				}
				goto arr_val_tail;
			}
			if (*cur == static_cast<char_type>(u8'\n'))
			{
				++cur;
				unsigned char nch{};
				if (!skip_pretty_indent_known64(cur, last, nch))
				{
					goto fail_eof;
				}
				if (nch == static_cast<unsigned char>(']'))
				{
					++cur;
					goto arr_close;
				}
				if (nch == static_cast<unsigned char>(','))
				{
					++cur;
					goto arr_next_val;
				}
				ctx.err = errc::json_structure;
				goto fail_at_cur;
			}
			if (*cur == static_cast<char_type>(u8']'))
			{
				++cur;
				goto arr_close;
			}
		}
	}
	if (cur < safe_end)
	{
		if (*cur == static_cast<char_type>(u8','))
		{
			++cur;
			auto next_ch{static_cast<unsigned char>(*cur)};
			if (next_ch > 0x20u)
			{
				goto arr_val_known64;
			}
			if (next_ch == 0x20u)
			{
				++cur;
				if (static_cast<unsigned char>(*cur) > 0x20u)
				{
					goto arr_val_known64;
				}
			}
			goto arr_next_val;
		}
		if (*cur == static_cast<char_type>(u8']'))
		{
			++cur;
			goto arr_close;
		}
	}
	cur = simd::skip_whitespace(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (*cur == static_cast<char_type>(u8','))
	{
		++cur;
		goto arr_next_val;
	}
	if (*cur == static_cast<char_type>(u8']'))
	{
		++cur;
		goto arr_close;
	}
	ctx.err = errc::json_structure;
	goto fail_at_cur;

arr_close:
{
	::std::size_t const pdelta{ctn->uni.ofs};
	ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
			   static_cast<::std::uint_least64_t>(type::arr);
	ctn->uni.ofs = static_cast<::std::size_t>(val - ctn);
	--depth;
	if (pdelta == 0u)
	{
		goto doc_end;
	}
	ctn -= pdelta;
	ctn_len = static_cast<::std::size_t>(ctn->tag >> tag_len_shift);
	if ((ctn->tag & type_mask) == static_cast<::std::uint_least64_t>(type::obj))
	{
		goto obj_after_val;
	}
	goto arr_after_val;
}

doc_end:
	if (!stop_done && cur != last)
	{
		char_type const *const after{simd::skip_whitespace(cur, last)};
		if (after != last)
		{
			err_pos_out = static_cast<::std::size_t>(after - first);
			consumed_out = after;
			doc_out.clear();
			return errc::unexpected_content;
		}
		cur = after;
	}

	{
		auto &doc_ref{doc_out};
		::std::size_t const consumed_bytes{static_cast<::std::size_t>(cur - first)};
		::std::size_t const total_vals{static_cast<::std::size_t>(val - doc_ref.vals_data_mut())};
		if constexpr (!Insitu && !BorrowStrings)
		{
			if (str_cursor != nullptr && static_cast<::std::size_t>(str_alloc_end - str_cursor) >= 32u)
			{
				__builtin_memset(str_cursor, 0, 32u);
				doc_ref.arena().trim_last_allocation(str_alloc_end, str_cursor + 32u);
				doc_ref.set_string_pad32_info(true);
			}
			else
			{
				doc_ref.set_string_pad32_info(doc_ref.arena().ensure_simd_tail_pad32());
			}
		}
		else
		{
			if (padding_elems >= 32u)
			{
				bool const arena_ok{doc_ref.arena().empty() || doc_ref.arena().ensure_simd_tail_pad32()};
				doc_ref.set_string_pad32_info(arena_ok, first, last);
			}
			else
			{
				::std::size_t const lspan{static_cast<::std::size_t>(last - first)};
				char_type const *const lim32{
					(lspan + padding_elems >= 32u) ? (first + (lspan + padding_elems - 32u)) : nullptr};
				doc_ref.set_string_pad32_info(false, lim32 != nullptr ? first : nullptr, lim32);
			}
		}
		doc_ref.add_write_extra(ctx.write_extra_acc);
		doc_ref.set_counts(total_vals, consumed_bytes, max_seen_depth, ctn_count);
		consumed_out = cur;
		return errc::ok;
	}

fail_depth:
	ctx.err = errc::depth_exceeded;
	goto fail_at_cur;

fail_eof:
	err_pos_out = static_cast<::std::size_t>(ctx.last - ctx.first);
	consumed_out = ctx.last;
	ctx.doc->clear();
	return errc::unexpected_end;

fail_oom:
	ctx.doc->clear();
	return errc::memory_allocation;

fail_at_cur:
	ctx.err_cur = cur;

fail_from_ctx:
	err_pos_out = static_cast<::std::size_t>(ctx.err_cur - ctx.first);
	consumed_out = ctx.err_cur;
	ctx.doc->clear();
	return ctx.err;
}

enum class chunk_read_mode : unsigned char
{
	ndjson = 0u,
	array_slice = 1u,
	object_slice = 2u
};

struct ndjson_chunk_rec_info
{
	::std::size_t tape_off{};
	::std::size_t val_count{};
	::std::size_t read_bytes{};
	::std::size_t write_extra{};
	::std::size_t max_depth{};
};

/// @brief Fused streaming multi-record / container-slice RFC 8259 flat reader (`sizeof(char_type) == 1u`)!
///        Eliminates per-line `memchr` pre-scans, 32,768x `basic_doc` resets, and 98 MB `clen + 16` page-fault storms:
///        - `chunk_read_mode::ndjson`: parses all newline-separated records in `[first, last)` in ONE continuous
///          register-resident loop directly into `doc_out` (`est_vals = (span >> 2) + 64`, growing seamlessly if needed).
///        - `chunk_read_mode::array_slice`: parses `ws elem_0 *( ws ',' ws elem_k ) ws` into `doc_out.vals[1..total_vals)`.
///        - `chunk_read_mode::object_slice`: parses `ws "k0":v0 *( ws ',' ws "km":vm ) ws` into `doc_out.vals[1..total_vals)`.
template <chunk_read_mode Mode, bool BorrowStrings, typename Config, typename RecVec = void *>
	requires(sizeof(typename Config::char_type) == 1u)
[[nodiscard]] inline errc read_multi_chunk_rfc8259_flat(
	typename Config::char_type const *const first,
	typename Config::char_type const *const last,
	basic_doc<Config> &doc_out,
	read_options const &opts,
	::std::size_t const effective_max_depth,
	::std::size_t const sentinel_padded_elems,
	[[maybe_unused]] RecVec *const ndjson_recs_out,
	::std::size_t &item_count_out) noexcept
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;

#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	constexpr ::std::uint_least32_t lit_true_u32{0x74727565u};
	constexpr ::std::uint_least32_t lit_fals_u32{0x66616C73u};
	constexpr ::std::uint_least32_t lit_null_u32{0x6E756C6Cu};
#else
	constexpr ::std::uint_least32_t lit_true_u32{0x65757274u};
	constexpr ::std::uint_least32_t lit_fals_u32{0x736C6166u};
	constexpr ::std::uint_least32_t lit_null_u32{0x6C6C756Eu};
#endif

	doc_out.reset_for_reuse();
	item_count_out = 0u;
	read_flag const flg{opts.effective_flags()};
	char_type const *cur{first};

	if (first == last) [[unlikely]]
	{
		return (Mode == chunk_read_mode::ndjson) ? errc::ok : errc::json_structure;
	}

	if constexpr (Mode == chunk_read_mode::ndjson)
	{
		if (has_read_flag(flg, read_flag::allow_bom) && (last - cur) >= 3 &&
			static_cast<unsigned char>(cur[0]) == 0xEFu &&
			static_cast<unsigned char>(cur[1]) == 0xBBu &&
			static_cast<unsigned char>(cur[2]) == 0xBFu)
		{
			cur += 3;
		}
	}

	::std::size_t const input_rem{static_cast<::std::size_t>(last - cur)};
	::std::size_t const est_vals_raw{(input_rem >> 2u) + 64u};
	::std::size_t const est_vals{est_vals_raw < 32u ? 32u : est_vals_raw};

	char_type *str_cursor{};
	char_type *str_alloc_end{};
	if constexpr (!BorrowStrings)
	{
		::std::size_t const str_chars{input_rem + 68u};
		str_cursor = doc_out.arena().template allocate_chars<char_type>(str_chars);
		if (str_cursor == nullptr || !doc_out.reserve_vals(est_vals)) [[unlikely]]
		{
			doc_out.clear();
			return errc::memory_allocation;
		}
		str_alloc_end = str_cursor + str_chars;
	}
	else
	{
		if (!doc_out.reserve_vals(est_vals)) [[unlikely]]
		{
			doc_out.clear();
			return errc::memory_allocation;
		}
	}

	flat_cold_ctx<Config> ctx{};
	ctx.first = first;
	ctx.last = last;
	ctx.doc = __builtin_addressof(doc_out);
	ctx.str_alloc_end = str_alloc_end;
	ctx.max_seen_depth = 1u;
	ctx.max_depth = effective_max_depth;
	bool const check_utf8{!has_read_flag(flg, read_flag::allow_invalid_unicode)};
	ctx.flg = flg;
	ctx.check_utf8 = check_utf8;
	ctx.stop_done = (Mode == chunk_read_mode::ndjson);

	val_type *val{doc_out.vals_data_mut()};
	val_type *val_end{val + doc_out.vals_capacity() - 4u};
	ctx.val_end = val_end;
	val_type *ctn{val};
	::std::size_t ctn_len{};
	::std::size_t depth{1u};
	::std::size_t ctn_count{};
	::std::size_t max_seen_depth{1u};
	::std::size_t const max_depth{effective_max_depth};

	::std::size_t const logical_span{static_cast<::std::size_t>(last - first)};
	::std::size_t const safe_phys_span{
		(sentinel_padded_elems <= (~::std::size_t{} - logical_span)) ? (logical_span + sentinel_padded_elems) : ~::std::size_t{}};
	::std::size_t const safe_avail{(safe_phys_span >= 68u) ? (safe_phys_span - 68u) : 0u};
	char_type const *const safe_end{first + (safe_avail < logical_span ? safe_avail : logical_span)};

	[[maybe_unused]] ::std::size_t rec_val_off{};
	[[maybe_unused]] char_type const *rec_char_start{};

	auto skip_ctn_ws = [](char_type const *p, char_type const *const end_p) noexcept -> char_type const * {
		if constexpr (Mode == chunk_read_mode::ndjson)
		{
			while (p != end_p &&
				   (*p == static_cast<char_type>(u8' ') ||
					*p == static_cast<char_type>(u8'\t') ||
					*p == static_cast<char_type>(u8'\r')))
			{
				++p;
			}
			return p;
		}
		else
		{
			return simd::skip_whitespace(p, end_p);
		}
	};

	if constexpr (Mode == chunk_read_mode::array_slice)
	{
		if (max_depth == 0u)
		{
			goto fail_depth;
		}
		val[0].tag = static_cast<::std::uint_least64_t>(type::arr);
		val[0].uni.ofs = 0u;
		ctn = val;
		++val;
		ctn_len = 0u;
		depth = 1u;
		ctn_count = 1u;
		goto arr_next_val;
	}
	else if constexpr (Mode == chunk_read_mode::object_slice)
	{
		if (max_depth == 0u)
		{
			goto fail_depth;
		}
		val[0].tag = static_cast<::std::uint_least64_t>(type::obj);
		val[0].uni.ofs = 0u;
		ctn = val;
		++val;
		ctn_len = 0u;
		depth = 1u;
		ctn_count = 1u;
		goto obj_next_key;
	}

ndjson_next_record:
#if defined(__GNUC__) || defined(__clang__)
	__attribute__((__unused__));
#endif
	if constexpr (Mode == chunk_read_mode::ndjson)
	{
		if (cur == last)
		{
			goto chunk_all_done;
		}
		if (static_cast<unsigned char>(*cur) <= 0x20u)
		{
			cur = simd::skip_whitespace(cur, last);
			if (cur == last)
			{
				goto chunk_all_done;
			}
		}
		if (val >= val_end)
		{
			auto const gr{grow_flat_vals_slow(ctx, val, val)};
			if (gr.val == nullptr)
			{
				goto fail_oom;
			}
			val = gr.val;
			val_end = ctx.val_end;
		}
		rec_val_off = static_cast<::std::size_t>(val - doc_out.vals_data_mut());
		rec_char_start = cur;
		ctx.write_extra_acc = 0u;
		max_seen_depth = 1u;
		ctn_count = 0u;
		ctn = val;
		ctn_len = 0u;
		depth = 1u;

		auto const root_ch{static_cast<unsigned char>(*cur)};
		if (root_ch == '{')
		{
			if (max_depth == 0u)
			{
				goto fail_depth;
			}
			val[0].tag = static_cast<::std::uint_least64_t>(type::obj);
			val[0].uni.ofs = 0u;
			++val;
			ctn_count = 1u;
			++cur;
			goto obj_first_key;
		}
		if (root_ch == '[')
		{
			if (max_depth == 0u)
			{
				goto fail_depth;
			}
			val[0].tag = static_cast<::std::uint_least64_t>(type::arr);
			val[0].uni.ofs = 0u;
			++val;
			ctn_count = 1u;
			++cur;
			goto arr_first_val;
		}
		if (has_read_flag(flg, read_flag::require_root_ctn))
		{
			ctx.err = errc::json_structure;
			goto fail_at_cur;
		}
		max_seen_depth = 0u;
		{
			auto const rc{parse_root_scalar_rfc8259_cold<BorrowStrings, false>(ctx, cur, str_cursor, val)};
			if (rc.cur == nullptr)
			{
				goto fail_from_ctx;
			}
			cur = rc.cur;
			if constexpr (!BorrowStrings)
			{
				str_cursor = rc.str_cursor;
			}
		}
		++val;
		goto ndjson_record_done;
	}

obj_first_key:
	if (cur < safe_end)
	{
		if (*cur == static_cast<char_type>(u8'"'))
		{
			goto obj_key_known64;
		}
		if (static_cast<unsigned char>(*cur) <= 0x20u)
		{
			cur = skip_ctn_ws(cur, last);
			if (cur == last)
			{
				goto fail_eof;
			}
			if (*cur == static_cast<char_type>(u8'"') && cur < safe_end)
			{
				goto obj_key_known64;
			}
		}
	}
	else
	{
		cur = skip_ctn_ws(cur, last);
		if (cur == last)
		{
			goto fail_eof;
		}
	}
	if (*cur == static_cast<char_type>(u8'}'))
	{
		++cur;
		goto obj_close;
	}
	goto obj_key_tail;

obj_next_key:
	if (cur < safe_end)
	{
		if (*cur == static_cast<char_type>(u8'"'))
		{
			goto obj_key_known64;
		}
		if (static_cast<unsigned char>(*cur) <= 0x20u)
		{
			cur = skip_ctn_ws(cur, last);
			if (cur == last)
			{
				goto fail_eof;
			}
			if (*cur == static_cast<char_type>(u8'"') && cur < safe_end)
			{
				goto obj_key_known64;
			}
		}
	}
	else
	{
		cur = skip_ctn_ws(cur, last);
		if (cur == last)
		{
			goto fail_eof;
		}
	}

obj_key_tail:
	if (*cur != static_cast<char_type>(u8'"'))
	{
		ctx.err = errc::json_structure;
		goto fail_at_cur;
	}
	if (val >= val_end)
	{
		auto const gr{grow_flat_vals_slow(ctx, val, ctn)};
		if (gr.val == nullptr)
		{
			goto fail_oom;
		}
		val = gr.val;
		ctn = gr.ctn;
		val_end = ctx.val_end;
	}
	{
		auto const kc{parse_string_rfc8259_cold<BorrowStrings, false>(ctx, cur + 1, cur + 1, str_cursor, val)};
		if (kc.cur == nullptr)
		{
			goto fail_from_ctx;
		}
		cur = kc.cur;
		if constexpr (!BorrowStrings)
		{
			str_cursor = kc.str_cursor;
		}
	}
	++val;
	goto obj_after_key;

obj_key_known64:
	if (val >= val_end)
	{
		auto const gr{grow_flat_vals_slow(ctx, val, ctn)};
		if (gr.val == nullptr)
		{
			goto fail_oom;
		}
		val = gr.val;
		ctn = gr.ctn;
		val_end = ctx.val_end;
	}
	if (!parse_string_rfc8259_known64<BorrowStrings, false>(cur, str_cursor, ctx, val, last, check_utf8))
	{
		goto fail_from_ctx;
	}
	++val;

obj_after_key:
	if (cur < safe_end)
	{
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ != __ORDER_BIG_ENDIAN__)
		::std::uint_least32_t ksep{};
		__builtin_memcpy(__builtin_addressof(ksep), cur, 4u);
		if ((ksep & 0xFFu) == 0x3Au && static_cast<unsigned char>((ksep >> 8u) & 0xFFu) > 0x20u)
		{
			++cur;
			goto obj_val_known64;
		}
		if ((ksep & 0xFFFFu) == 0x203Au && static_cast<unsigned char>(ksep >> 16u) > 0x20u)
		{
			cur += 2;
			goto obj_val_known64;
		}
#endif
		if (*cur == static_cast<char_type>(u8':'))
		{
			++cur;
			if (*cur == static_cast<char_type>(u8' '))
			{
				++cur;
			}
			if (static_cast<unsigned char>(*cur) > 0x20u)
			{
				goto obj_val_known64;
			}
			cur = skip_ctn_ws(cur, last);
			if (cur == last)
			{
				goto fail_eof;
			}
			if (cur < safe_end)
			{
				goto obj_val_known64;
			}
			goto obj_val_tail;
		}
	}
	cur = skip_ctn_ws(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (*cur != static_cast<char_type>(u8':'))
	{
		ctx.err = errc::json_structure;
		goto fail_at_cur;
	}
	++cur;
	cur = skip_ctn_ws(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (cur < safe_end)
	{
		goto obj_val_known64;
	}
	goto obj_val_tail;

obj_val_known64:
{
	auto const vch{static_cast<unsigned char>(*cur)};
	if (vch == '"')
	{
		if (!parse_string_rfc8259_known64<BorrowStrings, false, true>(cur, str_cursor, ctx, val, last, check_utf8))
		{
			goto fail_from_ctx;
		}
		++val;
		++ctn_len;
		goto obj_after_val;
	}
	if ((vch >= '0' && vch <= '9') || vch == '-')
	{
		if (!parse_number_rfc8259_known64<Config, BorrowStrings>(cur, str_cursor, ctx, val))
		{
			goto fail_from_ctx;
		}
		++val;
		++ctn_len;
		goto obj_after_val;
	}
	switch (vch)
	{
	case '{':
		if (depth >= max_depth)
		{
			goto fail_depth;
		}
		++ctn_len;
		ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
				   static_cast<::std::uint_least64_t>(type::obj);
		val->uni.ofs = static_cast<::std::size_t>(val - ctn);
		ctn = val;
		++val;
		ctn_len = 0u;
		++ctn_count;
		++depth;
		if (depth > max_seen_depth)
		{
			max_seen_depth = depth;
		}
		++cur;
		goto obj_first_key;
	case '[':
		if (depth >= max_depth)
		{
			goto fail_depth;
		}
		++ctn_len;
		ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
				   static_cast<::std::uint_least64_t>(type::obj);
		val->uni.ofs = static_cast<::std::size_t>(val - ctn);
		ctn = val;
		++val;
		ctn_len = 0u;
		++ctn_count;
		++depth;
		if (depth > max_seen_depth)
		{
			max_seen_depth = depth;
		}
		++cur;
		goto arr_first_val;
	case 't':
	{
		::std::uint_least32_t w4{};
		__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
		if (w4 == lit_true_u32)
		{
			val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
					   static_cast<::std::uint_least64_t>(subtype::true_v);
			++val;
			cur += 4;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	case 'f':
	{
		::std::uint_least32_t w4{};
		__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
		if (w4 == lit_fals_u32 && cur[4] == static_cast<char_type>(u8'e'))
		{
			val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
					   static_cast<::std::uint_least64_t>(subtype::false_v);
			++val;
			cur += 5;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	case 'n':
	{
		::std::uint_least32_t w4{};
		__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
		if (w4 == lit_null_u32)
		{
			val->tag = static_cast<::std::uint_least64_t>(type::null);
			++val;
			cur += 4;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	default:
		ctx.err = errc::unexpected_character;
		goto fail_at_cur;
	}
}

obj_val_tail:
{
	auto const vch{static_cast<unsigned char>(*cur)};
	if (vch == '"')
	{
		auto const vc{parse_string_rfc8259_cold<BorrowStrings, false>(ctx, cur + 1, cur + 1, str_cursor, val)};
		if (vc.cur == nullptr)
		{
			goto fail_from_ctx;
		}
		cur = vc.cur;
		if constexpr (!BorrowStrings)
		{
			str_cursor = vc.str_cursor;
		}
		++val;
		++ctn_len;
		goto obj_after_val;
	}
	if ((vch >= '0' && vch <= '9') || vch == '-')
	{
		auto const nc{parse_number_rfc8259_cold<Config, BorrowStrings>(ctx, cur, str_cursor, val)};
		if (nc.cur == nullptr)
		{
			goto fail_from_ctx;
		}
		cur = nc.cur;
		if constexpr (!BorrowStrings)
		{
			str_cursor = nc.str_cursor;
		}
		++val;
		++ctn_len;
		goto obj_after_val;
	}
	if (vch == '{' || vch == '[')
	{
		goto obj_val_known64;
	}
	if (vch == 't')
	{
		if (last - cur >= 4 && cur[1] == 'r' && cur[2] == 'u' && cur[3] == 'e')
		{
			val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
					   static_cast<::std::uint_least64_t>(subtype::true_v);
			++val;
			cur += 4;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	if (vch == 'f')
	{
		if (last - cur >= 5 && cur[1] == 'a' && cur[2] == 'l' && cur[3] == 's' && cur[4] == 'e')
		{
			val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
					   static_cast<::std::uint_least64_t>(subtype::false_v);
			++val;
			cur += 5;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	if (vch == 'n')
	{
		if (last - cur >= 4 && cur[1] == 'u' && cur[2] == 'l' && cur[3] == 'l')
		{
			val->tag = static_cast<::std::uint_least64_t>(type::null);
			++val;
			cur += 4;
			++ctn_len;
			goto obj_after_val;
		}
		ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
		goto fail_at_cur;
	}
	ctx.err = errc::unexpected_character;
	goto fail_at_cur;
}

obj_after_val:
	if (cur < safe_end)
	{
		if (*cur == static_cast<char_type>(u8','))
		{
			++cur;
			if (*cur == static_cast<char_type>(u8'"'))
			{
				goto obj_key_known64;
			}
			goto obj_next_key;
		}
		if (*cur == static_cast<char_type>(u8'}'))
		{
			if constexpr (Mode == chunk_read_mode::object_slice)
			{
				if (depth == 1u)
				{
					ctx.err = errc::json_structure;
					goto fail_at_cur;
				}
			}
			++cur;
			goto obj_close;
		}
	}
	cur = skip_ctn_ws(cur, last);
	if (cur == last)
	{
		if constexpr (Mode == chunk_read_mode::object_slice)
		{
			if (depth == 1u)
			{
				goto slice_done;
			}
		}
		goto fail_eof;
	}
	if (*cur == static_cast<char_type>(u8','))
	{
		++cur;
		goto obj_next_key;
	}
	if (*cur == static_cast<char_type>(u8'}'))
	{
		if constexpr (Mode == chunk_read_mode::object_slice)
		{
			if (depth == 1u)
			{
				ctx.err = errc::json_structure;
				goto fail_at_cur;
			}
		}
		++cur;
		goto obj_close;
	}
	ctx.err = errc::json_structure;
	goto fail_at_cur;

obj_close:
{
	::std::size_t const pdelta{ctn->uni.ofs};
	ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
			   static_cast<::std::uint_least64_t>(type::obj);
	ctn->uni.ofs = static_cast<::std::size_t>(val - ctn);
	--depth;
	if (pdelta == 0u)
	{
		goto ndjson_record_done;
	}
	ctn -= pdelta;
	ctn_len = static_cast<::std::size_t>(ctn->tag >> tag_len_shift);
	if ((ctn->tag & type_mask) == static_cast<::std::uint_least64_t>(type::obj))
	{
		goto obj_after_val;
	}
	goto arr_after_val;
}

arr_first_val:
	if (cur < safe_end)
	{
		if (static_cast<unsigned char>(*cur) > 0x20u)
		{
			if (*cur == static_cast<char_type>(u8']'))
			{
				++cur;
				goto arr_close;
			}
			goto arr_val_known64;
		}
	}
	cur = skip_ctn_ws(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (*cur == static_cast<char_type>(u8']'))
	{
		++cur;
		goto arr_close;
	}
	if (cur < safe_end)
	{
		goto arr_val_known64;
	}
	goto arr_val_tail;

arr_next_val:
	if (cur < safe_end)
	{
		if (static_cast<unsigned char>(*cur) > 0x20u)
		{
			goto arr_val_known64;
		}
	}
	cur = skip_ctn_ws(cur, last);
	if (cur == last)
	{
		goto fail_eof;
	}
	if (cur < safe_end)
	{
		goto arr_val_known64;
	}
	goto arr_val_tail;

arr_val_known64:
	if (val >= val_end)
	{
		auto const gr{grow_flat_vals_slow(ctx, val, ctn)};
		if (gr.val == nullptr)
		{
			goto fail_oom;
		}
		val = gr.val;
		ctn = gr.ctn;
		val_end = ctx.val_end;
	}
	{
		auto const vch{static_cast<unsigned char>(*cur)};
		if ((vch >= '0' && vch <= '9') || vch == '-')
		{
			if (!parse_number_rfc8259_known64<Config, BorrowStrings>(cur, str_cursor, ctx, val))
			{
				goto fail_from_ctx;
			}
			++val;
			++ctn_len;
			goto arr_after_val;
		}
		if (vch == '"')
		{
			if (!parse_string_rfc8259_known64<BorrowStrings, false, true>(cur, str_cursor, ctx, val, last, check_utf8))
			{
				goto fail_from_ctx;
			}
			++val;
			++ctn_len;
			goto arr_after_val;
		}
		switch (vch)
		{
		case '[':
			if (depth >= max_depth)
			{
				goto fail_depth;
			}
			++ctn_len;
			ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
					   static_cast<::std::uint_least64_t>(type::arr);
			val->uni.ofs = static_cast<::std::size_t>(val - ctn);
			ctn = val;
			++val;
			ctn_len = 0u;
			++ctn_count;
			++depth;
			if (depth > max_seen_depth)
			{
				max_seen_depth = depth;
			}
			++cur;
			goto arr_first_val;
		case '{':
			if (depth >= max_depth)
			{
				goto fail_depth;
			}
			++ctn_len;
			ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
					   static_cast<::std::uint_least64_t>(type::arr);
			val->uni.ofs = static_cast<::std::size_t>(val - ctn);
			ctn = val;
			++val;
			ctn_len = 0u;
			++ctn_count;
			++depth;
			if (depth > max_seen_depth)
			{
				max_seen_depth = depth;
			}
			++cur;
			goto obj_first_key;
		case 't':
		{
			::std::uint_least32_t w4{};
			__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
			if (w4 == lit_true_u32)
			{
				val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::true_v);
				++val;
				cur += 4;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		case 'f':
		{
			::std::uint_least32_t w4{};
			__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
			if (w4 == lit_fals_u32 && cur[4] == static_cast<char_type>(u8'e'))
			{
				val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::false_v);
				++val;
				cur += 5;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		case 'n':
		{
			::std::uint_least32_t w4{};
			__builtin_memcpy(__builtin_addressof(w4), cur, 4u);
			if (w4 == lit_null_u32)
			{
				val->tag = static_cast<::std::uint_least64_t>(type::null);
				++val;
				cur += 4;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		default:
			ctx.err = errc::unexpected_character;
			goto fail_at_cur;
		}
	}

arr_val_tail:
	if (val >= val_end)
	{
		auto const gr{grow_flat_vals_slow(ctx, val, ctn)};
		if (gr.val == nullptr)
		{
			goto fail_oom;
		}
		val = gr.val;
		ctn = gr.ctn;
		val_end = ctx.val_end;
	}
	{
		auto const vch{static_cast<unsigned char>(*cur)};
		if ((vch >= '0' && vch <= '9') || vch == '-')
		{
			auto const nc{parse_number_rfc8259_cold<Config, BorrowStrings>(ctx, cur, str_cursor, val)};
			if (nc.cur == nullptr)
			{
				goto fail_from_ctx;
			}
			cur = nc.cur;
			if constexpr (!BorrowStrings)
			{
				str_cursor = nc.str_cursor;
			}
			++val;
			++ctn_len;
			goto arr_after_val;
		}
		if (vch == '"')
		{
			auto const vc{parse_string_rfc8259_cold<BorrowStrings, false>(ctx, cur + 1, cur + 1, str_cursor, val)};
			if (vc.cur == nullptr)
			{
				goto fail_from_ctx;
			}
			cur = vc.cur;
			if constexpr (!BorrowStrings)
			{
				str_cursor = vc.str_cursor;
			}
			++val;
			++ctn_len;
			goto arr_after_val;
		}
		if (vch == '[' || vch == '{')
		{
			goto arr_val_known64;
		}
		if (vch == 't')
		{
			if (last - cur >= 4 && cur[1] == 'r' && cur[2] == 'u' && cur[3] == 'e')
			{
				val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::true_v);
				++val;
				cur += 4;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		if (vch == 'f')
		{
			if (last - cur >= 5 && cur[1] == 'a' && cur[2] == 'l' && cur[3] == 's' && cur[4] == 'e')
			{
				val->tag = static_cast<::std::uint_least64_t>(type::boolean) |
						   static_cast<::std::uint_least64_t>(subtype::false_v);
				++val;
				cur += 5;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		if (vch == 'n')
		{
			if (last - cur >= 4 && cur[1] == 'u' && cur[2] == 'l' && cur[3] == 'l')
			{
				val->tag = static_cast<::std::uint_least64_t>(type::null);
				++val;
				cur += 4;
				++ctn_len;
				goto arr_after_val;
			}
			ctx.err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			goto fail_at_cur;
		}
		ctx.err = errc::unexpected_character;
		goto fail_at_cur;
	}

arr_after_val:
	if (cur < safe_end)
	{
		if (*cur == static_cast<char_type>(u8','))
		{
			++cur;
			auto next_ch{static_cast<unsigned char>(*cur)};
			if (next_ch > 0x20u)
			{
				goto arr_val_known64;
			}
			if (next_ch == 0x20u)
			{
				++cur;
				if (static_cast<unsigned char>(*cur) > 0x20u)
				{
					goto arr_val_known64;
				}
			}
			goto arr_next_val;
		}
		if (*cur == static_cast<char_type>(u8']'))
		{
			if constexpr (Mode == chunk_read_mode::array_slice)
			{
				if (depth == 1u)
				{
					ctx.err = errc::json_structure;
					goto fail_at_cur;
				}
			}
			++cur;
			goto arr_close;
		}
	}
	cur = skip_ctn_ws(cur, last);
	if (cur == last)
	{
		if constexpr (Mode == chunk_read_mode::array_slice)
		{
			if (depth == 1u)
			{
				goto slice_done;
			}
		}
		goto fail_eof;
	}
	if (*cur == static_cast<char_type>(u8','))
	{
		++cur;
		goto arr_next_val;
	}
	if (*cur == static_cast<char_type>(u8']'))
	{
		if constexpr (Mode == chunk_read_mode::array_slice)
		{
			if (depth == 1u)
			{
				ctx.err = errc::json_structure;
				goto fail_at_cur;
			}
		}
		++cur;
		goto arr_close;
	}
	ctx.err = errc::json_structure;
	goto fail_at_cur;

arr_close:
{
	::std::size_t const pdelta{ctn->uni.ofs};
	ctn->tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
			   static_cast<::std::uint_least64_t>(type::arr);
	ctn->uni.ofs = static_cast<::std::size_t>(val - ctn);
	--depth;
	if (pdelta == 0u)
	{
		goto ndjson_record_done;
	}
	ctn -= pdelta;
	ctn_len = static_cast<::std::size_t>(ctn->tag >> tag_len_shift);
	if ((ctn->tag & type_mask) == static_cast<::std::uint_least64_t>(type::obj))
	{
		goto obj_after_val;
	}
	goto arr_after_val;
}

ndjson_record_done:
	if constexpr (Mode == chunk_read_mode::ndjson)
	{
		::std::size_t const cur_val_off{static_cast<::std::size_t>(val - doc_out.vals_data_mut())};
		::std::size_t const rec_vals{cur_val_off - rec_val_off};
		::std::size_t const rec_bytes{static_cast<::std::size_t>(cur - rec_char_start)};
		if (cur != last)
		{
			if (*cur == static_cast<char_type>(u8'\n'))
			{
				++cur;
			}
			else if (*cur == static_cast<char_type>(u8'\r') && (cur + 1 != last) && cur[1] == static_cast<char_type>(u8'\n'))
			{
				cur += 2;
			}
			else
			{
				while (cur != last &&
					   (*cur == static_cast<char_type>(u8' ') ||
						*cur == static_cast<char_type>(u8'\t') ||
						*cur == static_cast<char_type>(u8'\r')))
				{
					++cur;
				}
				if (cur != last)
				{
					if (*cur != static_cast<char_type>(u8'\n'))
					{
						doc_out.clear();
						return errc::unexpected_content;
					}
					++cur;
				}
			}
		}
		ndjson_recs_out->push_back(
			ndjson_chunk_rec_info{rec_val_off, rec_vals, rec_bytes, ctx.write_extra_acc, max_seen_depth});
		++item_count_out;
		goto ndjson_next_record;
	}

slice_done:
#if defined(__GNUC__) || defined(__clang__)
	__attribute__((__unused__));
#endif
	if constexpr (Mode != chunk_read_mode::ndjson)
	{
		item_count_out = ctn_len;
	}

chunk_all_done:
#if defined(__GNUC__) || defined(__clang__)
	__attribute__((__unused__));
#endif
	{
		::std::size_t const total_vals{static_cast<::std::size_t>(val - doc_out.vals_data_mut())};
		if constexpr (!BorrowStrings)
		{
			if (str_cursor != nullptr && static_cast<::std::size_t>(str_alloc_end - str_cursor) >= 32u)
			{
				__builtin_memset(str_cursor, 0, 32u);
				doc_out.arena().trim_last_allocation(str_alloc_end, str_cursor + 32u);
				doc_out.set_string_pad32_info(true);
			}
			else
			{
				doc_out.set_string_pad32_info(doc_out.arena().ensure_simd_tail_pad32());
			}
		}
		else if (!doc_out.arena().empty())
		{
			doc_out.set_string_pad32_info(doc_out.arena().ensure_simd_tail_pad32());
		}
		doc_out.add_write_extra(ctx.write_extra_acc);
		doc_out.set_counts(total_vals, static_cast<::std::size_t>(cur - first), max_seen_depth, ctn_count);
		return errc::ok;
	}

fail_depth:
	ctx.err = errc::depth_exceeded;
	goto fail_at_cur;

fail_eof:
	doc_out.clear();
	return errc::unexpected_end;

fail_oom:
	doc_out.clear();
	return errc::memory_allocation;

fail_at_cur:
	ctx.err_cur = cur;

fail_from_ctx:
	doc_out.clear();
	return ctx.err;
}

/// @brief Core single-pass contiguous flat-DOM parser (`yyjson_read_opts` C++20/23/26 rewrite).
///        Specializes `<ExtendedSyntax, BorrowStrings, Insitu>` at compile time so standard RFC 8259 JSON pays
///        ZERO branches for JSON5/comments and stores parent links in-place inside `vals[ctn_idx]` with 0 stack mallocs!
template <bool ExtendedSyntax, bool BorrowStrings, bool Insitu, typename Config>
[[nodiscard]] inline constexpr errc read_doc_contiguous_core(
	typename Config::char_type const *first,
	typename Config::char_type const *last,
	basic_doc<Config> &doc_out,
	read_options const &opts,
	typename Config::char_type const *&consumed_out,
	::std::size_t &err_pos_out,
	::std::size_t const padding_elems = 0u,
	::std::size_t const sentinel_padded_elems = 0u) noexcept
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;

	FAST_IO_IF_NOT_CONSTEVAL
	{
		if constexpr (sizeof(char_type) == 1u && !ExtendedSyntax)
		{
			if (!has_read_flag(opts.effective_flags(), read_flag::lazy_subtree | read_flag::allow_unescaped_ctrl | read_flag::number_as_raw)) [[likely]]
			{
				char_type const *p0{first};
				while (p0 != last && static_cast<unsigned char>(*p0) <= 0x20u &&
					   simd::is_json_ws_byte(static_cast<unsigned char>(*p0)))
				{
					++p0;
				}
				if ((last - p0) >= 3 &&
					static_cast<unsigned char>(p0[1]) <= 0x20u &&
					static_cast<unsigned char>(p0[2]) <= 0x20u)
				{
					return read_doc_rfc8259_flat<BorrowStrings, Insitu, Config, true>(
						first, last, doc_out, opts, consumed_out, err_pos_out, padding_elems, sentinel_padded_elems);
				}
				return read_doc_rfc8259_flat<BorrowStrings, Insitu, Config, false>(
					first, last, doc_out, opts, consumed_out, err_pos_out, padding_elems, sentinel_padded_elems);
			}
		}
	}

	doc_out.reset_for_reuse();
	read_flag const flg{opts.effective_flags()};
	char_type const *cur{first};
	err_pos_out = 0u;

	if (first == last) [[unlikely]]
	{
		consumed_out = first;
		return errc::empty_content;
	}

	// Optional UTF-8 BOM (`EF BB BF`)
	if (has_read_flag(flg, read_flag::allow_bom) && (last - cur) >= 3 &&
		static_cast<unsigned char>(cur[0]) == 0xEFu &&
		static_cast<unsigned char>(cur[1]) == 0xBBu &&
		static_cast<unsigned char>(cur[2]) == 0xBFu)
	{
		cur += 3;
	}

	errc err{errc::ok};
	auto skip_ws = [&](char_type const *p) constexpr noexcept -> char_type const * {
		if constexpr (!ExtendedSyntax)
		{
			return simd::skip_whitespace(p, last);
		}
		else
		{
			bool const cmt_en{has_read_flag(flg, read_flag::allow_comments)};
			bool const ews_en{has_read_flag(flg, read_flag::allow_ext_whitespace)};
			if (!cmt_en && !ews_en)
			{
				return simd::skip_whitespace(p, last);
			}
			if (cmt_en && ews_en)
			{
				return skip_ws_and_comments<true, true>(p, last, err);
			}
			if (cmt_en)
			{
				return skip_ws_and_comments<true, false>(p, last, err);
			}
			return skip_ws_and_comments<false, true>(p, last, err);
		}
	};

	cur = skip_ws(cur);
	if (err != errc::ok) [[unlikely]]
	{
		err_pos_out = static_cast<::std::size_t>(cur - first);
		consumed_out = cur;
		return err;
	}
	if (cur == last) [[unlikely]]
	{
		err_pos_out = static_cast<::std::size_t>(cur - first);
		consumed_out = cur;
		return errc::empty_content;
	}

	::std::size_t const input_rem{static_cast<::std::size_t>(last - cur)};
	::std::size_t const est_vals_raw{
		has_read_flag(flg, read_flag::stop_when_done)
			? (input_rem < 512u ? ((input_rem >> 3u) + 8u) : 64u)
			: ((input_rem >> 3u) + 8u)};
	::std::size_t const est_vals{est_vals_raw < 16u ? 16u : est_vals_raw};

	// In `BorrowStrings` mode, `str_cursor` is allocated lazily ONLY if an actual `\` escape is encountered (0 arena allocs!).
	// In Owning mode (`!Insitu && !BorrowStrings`), combine `vals` + string slab into ONE single arena allocation!
	char_type *str_cursor{};
	::std::size_t write_extra_acc{};
	if constexpr (!Insitu && !BorrowStrings)
	{
		bool combined_ok{false};
		FAST_IO_IF_NOT_CONSTEVAL
		{
			if (doc_out.vals_capacity() < est_vals)
			{
				::std::size_t const vals_bytes{est_vals * sizeof(val_type)};
				::std::size_t const str_bytes{(input_rem + 64u) * sizeof(char_type)};
				char *slab{doc_out.arena().allocate_bytes(vals_bytes + str_bytes, alignof(val_type))};
				if (slab == nullptr) [[unlikely]]
				{
					return errc::memory_allocation;
				}
				doc_out.adopt_arena_vals(reinterpret_cast<val_type *>(slab), est_vals);
				str_cursor = reinterpret_cast<char_type *>(slab + vals_bytes);
				combined_ok = true;
			}
		}
		if (!combined_ok)
		{
			str_cursor = doc_out.arena().template allocate_chars<char_type>(input_rem + 64u);
			if (str_cursor == nullptr || !doc_out.reserve_vals(est_vals)) [[unlikely]]
			{
				return errc::memory_allocation;
			}
		}
	}
	else
	{
		if (!doc_out.reserve_vals(est_vals)) [[unlikely]]
		{
			return errc::memory_allocation;
		}
	}

	val_type *vals{doc_out.vals_data_mut()};
	::std::size_t val_cap{doc_out.vals_capacity()};
	::std::size_t val_idx{0u};
	::std::size_t max_seen_depth{1u};

	auto ensure_slots = [&](::std::size_t needed) constexpr noexcept -> bool {
		if (val_idx + needed <= val_cap) [[likely]]
		{
			return true;
		}
		::std::size_t new_cap{val_cap + (val_cap >> 1u) + needed + 8u};
		doc_out.set_counts(val_idx, 0u);
		if (!doc_out.reserve_vals(new_cap)) [[unlikely]]
		{
			return false;
		}
		vals = doc_out.vals_data_mut();
		val_cap = doc_out.vals_capacity();
		return true;
	};

	auto parse_scalar_or_str = [&](val_type &dst_val) constexpr noexcept -> bool {
		auto const ch{static_cast<unsigned char>(*cur)};
		if (ch == '"')
		{
			char_type const *str_p{};
			if (!parse_json_string_into<0x22u, BorrowStrings, Insitu>(
					cur, last, str_cursor, doc_out.arena(), flg, write_extra_acc, dst_val.tag, str_p, err))
			{
				return false;
			}
			dst_val.uni.str = str_p;
			return true;
		}
		if constexpr (ExtendedSyntax)
		{
			if (ch == '\'' && has_read_flag(flg, read_flag::allow_single_quoted_str))
			{
				char_type const *str_p{};
				if (!parse_json_string_into<0x27u, BorrowStrings, Insitu>(
						cur, last, str_cursor, doc_out.arena(), flg, write_extra_acc, dst_val.tag, str_p, err))
				{
					return false;
				}
				dst_val.uni.str = str_p;
				return true;
			}
		}
		if (ch == 't')
		{
			if (last - cur >= 4 && cur[1] == 'r' && cur[2] == 'u' && cur[3] == 'e') [[likely]]
			{
				dst_val.tag = static_cast<::std::uint_least64_t>(type::boolean) |
							  static_cast<::std::uint_least64_t>(subtype::true_v);
				cur += 4;
				return true;
			}
			err = (last - cur < 4) ? errc::unexpected_end : errc::invalid_literal;
			return false;
		}
		if (ch == 'f')
		{
			if (last - cur >= 5 && cur[1] == 'a' && cur[2] == 'l' && cur[3] == 's' && cur[4] == 'e') [[likely]]
			{
				dst_val.tag = static_cast<::std::uint_least64_t>(type::boolean) |
							  static_cast<::std::uint_least64_t>(subtype::false_v);
				cur += 5;
				return true;
			}
			err = (last - cur < 5) ? errc::unexpected_end : errc::invalid_literal;
			return false;
		}
		if (ch == 'n')
		{
			if (last - cur >= 4 && cur[1] == 'u' && cur[2] == 'l' && cur[3] == 'l') [[likely]]
			{
				dst_val.tag = static_cast<::std::uint_least64_t>(type::null);
				cur += 4;
				return true;
			}
			if constexpr (ExtendedSyntax)
			{
				if (has_read_flag(flg, read_flag::allow_inf_and_nan) && last - cur >= 3 && cur[1] == 'a' && cur[2] == 'n')
				{
					return parse_json_number_into < Config, BorrowStrings || Insitu > (cur, last, str_cursor, doc_out.arena(), flg, write_extra_acc, dst_val, err);
				}
			}
			err = (last - cur < (ExtendedSyntax && has_read_flag(flg, read_flag::allow_inf_and_nan) && last - cur >= 2 && cur[1] == 'a' ? 3 : 4))
					  ? errc::unexpected_end
					  : errc::invalid_literal;
			return false;
		}
		if ((ch >= '0' && ch <= '9') || ch == '-' ||
			(ExtendedSyntax && (ch == '+' || ch == '.' || (ch | 0x20u) == 'i' || (ch | 0x20u) == 'n')))
		{
			return parse_json_number_into < Config, BorrowStrings || Insitu > (cur, last, str_cursor, doc_out.arena(), flg, write_extra_acc, dst_val, err);
		}
		err = errc::unexpected_character;
		return false;
	};

	auto const root_ch{static_cast<unsigned char>(*cur)};
	if (root_ch != '{' && root_ch != '[')
	{
		if (has_read_flag(flg, read_flag::require_root_ctn)) [[unlikely]]
		{
			err_pos_out = static_cast<::std::size_t>(cur - first);
			consumed_out = cur;
			return errc::json_structure;
		}
		if (!parse_scalar_or_str(vals[0])) [[unlikely]]
		{
			err_pos_out = static_cast<::std::size_t>(cur - first);
			consumed_out = cur;
			doc_out.clear();
			return err;
		}
		val_idx = 1u;
	}
	else
	{
		// Root container (`{` or `[`) — iterative in-place parent-delta state machine!
		if (opts.max_depth == 0u) [[unlikely]]
		{
			err_pos_out = static_cast<::std::size_t>(cur - first);
			consumed_out = cur;
			doc_out.clear();
			return errc::depth_exceeded;
		}
		if (has_read_flag(flg, read_flag::lazy_subtree) && opts.lazy_depth == 0u)
		{
			char_type const *const sub_start{cur};
			if (!skip_balanced_container<ExtendedSyntax>(cur, last, opts.max_depth, err, flg)) [[unlikely]]
			{
				err_pos_out = static_cast<::std::size_t>(cur - first);
				consumed_out = cur;
				doc_out.clear();
				return err;
			}
			::std::size_t const sub_n{static_cast<::std::size_t>(cur - sub_start)};
			vals[0].tag = (static_cast<::std::uint_least64_t>(sub_n) << tag_len_shift) |
						  static_cast<::std::uint_least64_t>(type::raw) |
						  static_cast<::std::uint_least64_t>(subtype::raw_subtree);
			if constexpr (BorrowStrings || Insitu)
			{
				vals[0].uni.str = sub_start;
			}
			else
			{
				char_type *dst{str_cursor};
				copy_elems(dst, sub_start, sub_n);
				dst[sub_n] = char_type{};
				str_cursor = dst + sub_n + 1u;
				vals[0].uni.str = dst;
			}
			val_idx = 1u;
		}
		else
		{
			::std::size_t ctn_idx{0u};
			::std::size_t ctn_len{0u};
			::std::size_t depth{1u};
			bool is_obj_ctn{root_ch == '{'};
			vals[0].tag = static_cast<::std::uint_least64_t>(is_obj_ctn ? type::obj : type::arr);
			vals[0].uni.ofs = 0u; // 0 == root marker!
			val_idx = 1u;
			++cur;

			bool at_ctn_start{true};
			bool after_child_close{false};
			bool root_done{false};
			bool const lazy_en{has_read_flag(flg, read_flag::lazy_subtree)};

			auto skip_ws_inline = [&](char_type const *q) constexpr noexcept -> char_type const * {
				if constexpr (!ExtendedSyntax)
				{
					if (q != last && static_cast<unsigned char>(*q) > 0x20u) [[likely]]
					{
						return q;
					}
					return simd::skip_whitespace(q, last);
				}
				else
				{
					return skip_ws(q);
				}
			};

			auto close_current_ctn = [&]() constexpr noexcept -> bool {
				::std::size_t const parent_delta{vals[ctn_idx].uni.ofs};
				vals[ctn_idx].tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
									(vals[ctn_idx].tag & tag_byte_mask);
				vals[ctn_idx].uni.ofs = val_idx - ctn_idx;
				--depth;
				if (parent_delta == 0u)
				{
					return true; // Root container closed!
				}
				ctn_idx -= parent_delta;
				ctn_len = static_cast<::std::size_t>(vals[ctn_idx].tag >> tag_len_shift);
				is_obj_ctn = (vals[ctn_idx].get_type() == type::obj);
				return false;
			};

			auto push_or_lazy_child = [&](unsigned char vch, bool &pushed_out) constexpr noexcept -> bool {
				pushed_out = false;
				if (depth >= opts.max_depth) [[unlikely]]
				{
					err = errc::depth_exceeded;
					return false;
				}
				if (lazy_en && depth >= opts.lazy_depth)
				{
					char_type const *const sub_b{cur};
					if (!skip_balanced_container<ExtendedSyntax>(cur, last, opts.max_depth - depth, err, flg)) [[unlikely]]
					{
						return false;
					}
					::std::size_t const sub_n{static_cast<::std::size_t>(cur - sub_b)};
					val_type &slot{vals[val_idx++]};
					slot.tag = (static_cast<::std::uint_least64_t>(sub_n) << tag_len_shift) |
							   static_cast<::std::uint_least64_t>(type::raw) |
							   static_cast<::std::uint_least64_t>(subtype::raw_subtree);
					if constexpr (BorrowStrings || Insitu)
					{
						slot.uni.str = sub_b;
					}
					else
					{
						char_type *dst{str_cursor};
						copy_noesc_fast(dst, sub_b, sub_n);
						dst[sub_n] = char_type{};
						str_cursor = dst + sub_n + 1u;
						slot.uni.str = dst;
					}
					++ctn_len;
					return true;
				}
				++ctn_len;
				vals[ctn_idx].tag = (static_cast<::std::uint_least64_t>(ctn_len) << tag_len_shift) |
									(vals[ctn_idx].tag & tag_byte_mask);
				::std::size_t const child_idx{val_idx++};
				bool const child_obj{vch == '{'};
				vals[child_idx].tag = static_cast<::std::uint_least64_t>(child_obj ? type::obj : type::arr);
				vals[child_idx].uni.ofs = child_idx - ctn_idx;
				ctn_idx = child_idx;
				ctn_len = 0u;
				is_obj_ctn = child_obj;
				++depth;
				if (depth > max_seen_depth)
				{
					max_seen_depth = depth;
				}
				++cur;
				at_ctn_start = true;
				pushed_out = true;
				return true;
			};

			for (;;)
			{
				if (after_child_close)
				{
					cur = skip_ws_inline(cur);
					if constexpr (ExtendedSyntax)
					{
						if (err != errc::ok) [[unlikely]]
						{
							err_pos_out = static_cast<::std::size_t>(cur - first);
							consumed_out = cur;
							doc_out.clear();
							return err;
						}
					}
					if (cur == last) [[unlikely]]
					{
						err_pos_out = static_cast<::std::size_t>(last - first);
						consumed_out = last;
						doc_out.clear();
						return errc::unexpected_end;
					}
					char_type const expected_close{static_cast<char_type>(is_obj_ctn ? u8'}' : u8']')};
					if (*cur == static_cast<char_type>(u8',')) [[likely]]
					{
						++cur;
						after_child_close = false;
						at_ctn_start = false;
						if constexpr (ExtendedSyntax)
						{
							if (has_read_flag(flg, read_flag::allow_trailing_commas))
							{
								cur = skip_ws_inline(cur);
								if (err != errc::ok || cur == last) [[unlikely]]
								{
									err_pos_out = static_cast<::std::size_t>(cur - first);
									consumed_out = cur;
									doc_out.clear();
									return err != errc::ok ? err : errc::unexpected_end;
								}
								if (*cur == expected_close)
								{
									++cur;
									if (close_current_ctn())
									{
										break;
									}
									after_child_close = true;
									continue;
								}
							}
						}
					}
					else if (*cur == expected_close)
					{
						++cur;
						if (close_current_ctn())
						{
							break;
						}
						continue;
					}
					else [[unlikely]]
					{
						err_pos_out = static_cast<::std::size_t>(cur - first);
						consumed_out = cur;
						doc_out.clear();
						return errc::json_structure;
					}
				}

				if (is_obj_ctn)
				{
					// Tight Object Member Loop (`"key":val, "key2":val2, ...`)
					for (;;)
					{
						cur = skip_ws_inline(cur);
						if constexpr (ExtendedSyntax)
						{
							if (err != errc::ok) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
						}
						if (cur == last) [[unlikely]]
						{
							err_pos_out = static_cast<::std::size_t>(last - first);
							consumed_out = last;
							doc_out.clear();
							return errc::unexpected_end;
						}
						if (at_ctn_start)
						{
							if (*cur == static_cast<char_type>(u8'}'))
							{
								++cur;
								if (close_current_ctn())
								{
									root_done = true;
								}
								else
								{
									after_child_close = true;
								}
								break;
							}
							at_ctn_start = false;
						}
						else if constexpr (ExtendedSyntax)
						{
							if (*cur == static_cast<char_type>(u8'}') && has_read_flag(flg, read_flag::allow_trailing_commas))
							{
								++cur;
								if (close_current_ctn())
								{
									root_done = true;
								}
								else
								{
									after_child_close = true;
								}
								break;
							}
						}

						if (val_idx + 2u > val_cap && !ensure_slots(2u)) [[unlikely]]
						{
							doc_out.clear();
							return errc::memory_allocation;
						}
						val_type &key_slot{vals[val_idx]};
						auto const kch{static_cast<unsigned char>(*cur)};
						bool key_ok{false};
						char_type const *key_str_p{};
						if (kch == '"') [[likely]]
						{
							key_ok = parse_json_string_into<0x22u, BorrowStrings, Insitu>(
								cur, last, str_cursor, doc_out.arena(), flg, write_extra_acc, key_slot.tag, key_str_p, err);
						}
						else if constexpr (ExtendedSyntax)
						{
							if (kch == '\'' && has_read_flag(flg, read_flag::allow_single_quoted_str))
							{
								key_ok = parse_json_string_into<0x27u, BorrowStrings, Insitu>(
									cur, last, str_cursor, doc_out.arena(), flg, write_extra_acc, key_slot.tag, key_str_p, err);
							}
							else if (has_read_flag(flg, read_flag::allow_unquoted_key))
							{
								key_ok = parse_json5_unquoted_key < BorrowStrings || Insitu > (cur, last, str_cursor, flg, key_slot.tag, key_str_p, err);
								write_extra_acc += 4u;
							}
							else
							{
								err = errc::json_structure;
							}
						}
						else
						{
							err = errc::json_structure;
						}
						if (!key_ok) [[unlikely]]
						{
							err_pos_out = static_cast<::std::size_t>(cur - first);
							consumed_out = cur;
							doc_out.clear();
							return err;
						}
						key_slot.uni.str = key_str_p;
						++val_idx;

						cur = skip_ws_inline(cur);
						if constexpr (ExtendedSyntax)
						{
							if (err != errc::ok) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
						}
						if (cur == last || *cur != static_cast<char_type>(u8':')) [[unlikely]]
						{
							err_pos_out = static_cast<::std::size_t>(cur - first);
							consumed_out = cur;
							doc_out.clear();
							return cur == last ? errc::unexpected_end : errc::json_structure;
						}
						++cur;
						cur = skip_ws_inline(cur);
						if constexpr (ExtendedSyntax)
						{
							if (err != errc::ok) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
						}
						if (cur == last) [[unlikely]]
						{
							err_pos_out = static_cast<::std::size_t>(last - first);
							consumed_out = last;
							doc_out.clear();
							return errc::unexpected_end;
						}

						auto const vch{static_cast<unsigned char>(*cur)};
						if (vch == '{' || vch == '[')
						{
							bool pushed{false};
							if (!push_or_lazy_child(vch, pushed)) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
							if (pushed)
							{
								break;
							}
						}
						else
						{
							if (!parse_scalar_or_str(vals[val_idx])) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
							++val_idx;
							++ctn_len;
						}

						cur = skip_ws_inline(cur);
						if constexpr (ExtendedSyntax)
						{
							if (err != errc::ok) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
						}
						if (cur != last && *cur == static_cast<char_type>(u8',')) [[likely]]
						{
							++cur;
							continue;
						}
						if (cur != last && *cur == static_cast<char_type>(u8'}'))
						{
							++cur;
							if (close_current_ctn())
							{
								root_done = true;
							}
							else
							{
								after_child_close = true;
							}
							break;
						}
						err_pos_out = static_cast<::std::size_t>(cur - first);
						consumed_out = cur;
						doc_out.clear();
						return cur == last ? errc::unexpected_end : errc::json_structure;
					}
				}
				else
				{
					// Tight Array Element Loop (`elem0, elem1, elem2, ...`)
					for (;;)
					{
						cur = skip_ws_inline(cur);
						if constexpr (ExtendedSyntax)
						{
							if (err != errc::ok) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
						}
						if (cur == last) [[unlikely]]
						{
							err_pos_out = static_cast<::std::size_t>(last - first);
							consumed_out = last;
							doc_out.clear();
							return errc::unexpected_end;
						}
						if (at_ctn_start)
						{
							if (*cur == static_cast<char_type>(u8']'))
							{
								++cur;
								if (close_current_ctn())
								{
									root_done = true;
								}
								else
								{
									after_child_close = true;
								}
								break;
							}
							at_ctn_start = false;
						}
						else if constexpr (ExtendedSyntax)
						{
							if (*cur == static_cast<char_type>(u8']') && has_read_flag(flg, read_flag::allow_trailing_commas))
							{
								++cur;
								if (close_current_ctn())
								{
									root_done = true;
								}
								else
								{
									after_child_close = true;
								}
								break;
							}
						}

						if (val_idx + 1u > val_cap && !ensure_slots(1u)) [[unlikely]]
						{
							doc_out.clear();
							return errc::memory_allocation;
						}

						auto const vch{static_cast<unsigned char>(*cur)};
						if (vch == '{' || vch == '[')
						{
							bool pushed{false};
							if (!push_or_lazy_child(vch, pushed)) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
							if (pushed)
							{
								break;
							}
						}
						else
						{
							if (!parse_scalar_or_str(vals[val_idx])) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
							++val_idx;
							++ctn_len;
						}

						cur = skip_ws_inline(cur);
						if constexpr (ExtendedSyntax)
						{
							if (err != errc::ok) [[unlikely]]
							{
								err_pos_out = static_cast<::std::size_t>(cur - first);
								consumed_out = cur;
								doc_out.clear();
								return err;
							}
						}
						if (cur != last && *cur == static_cast<char_type>(u8',')) [[likely]]
						{
							++cur;
							continue;
						}
						if (cur != last && *cur == static_cast<char_type>(u8']'))
						{
							++cur;
							if (close_current_ctn())
							{
								root_done = true;
							}
							else
							{
								after_child_close = true;
							}
							break;
						}
						err_pos_out = static_cast<::std::size_t>(cur - first);
						consumed_out = cur;
						doc_out.clear();
						return cur == last ? errc::unexpected_end : errc::json_structure;
					}
				}

				if (root_done)
				{
					break;
				}
			}
		}
	}

	if (!has_read_flag(flg, read_flag::stop_when_done))
	{
		char_type const *after{skip_ws(cur)};
		if (err != errc::ok) [[unlikely]]
		{
			err_pos_out = static_cast<::std::size_t>(after - first);
			consumed_out = after;
			doc_out.clear();
			return err;
		}
		if (after != last) [[unlikely]]
		{
			err_pos_out = static_cast<::std::size_t>(after - first);
			consumed_out = after;
			doc_out.clear();
			return errc::unexpected_content;
		}
		cur = after;
	}

	::std::size_t const consumed_bytes{static_cast<::std::size_t>(cur - first)};
	if constexpr (!Insitu && !BorrowStrings)
	{
		doc_out.set_string_pad32_info(doc_out.arena().ensure_simd_tail_pad32());
	}
	else
	{
		if (padding_elems >= 32u)
		{
			bool const arena_ok{doc_out.arena().empty() || doc_out.arena().ensure_simd_tail_pad32()};
			doc_out.set_string_pad32_info(arena_ok, first, last);
		}
		else
		{
			::std::size_t const lspan{static_cast<::std::size_t>(last - first)};
			char_type const *const lim32{
				(lspan + padding_elems >= 32u) ? (first + (lspan + padding_elems - 32u)) : nullptr};
			doc_out.set_string_pad32_info(false, lim32 != nullptr ? first : nullptr, lim32);
		}
	}
	doc_out.add_write_extra(write_extra_acc);
	doc_out.set_counts(val_idx, consumed_bytes, max_seen_depth);
	consumed_out = cur;
	return errc::ok;
}

template <typename Config>
[[nodiscard]] inline constexpr errc dispatch_read_doc_contiguous(
	typename Config::char_type const *first,
	typename Config::char_type const *last,
	basic_doc<Config> &doc_out,
	read_options const &opts,
	typename Config::char_type const *&consumed_out,
	::std::size_t &err_pos_out,
	::std::size_t const padding_elems = 0u,
	::std::size_t const sentinel_padded_elems = 0u) noexcept
{
	read_flag const flg{opts.effective_flags()};
	constexpr read_flag ext_mask{
		read_flag::allow_trailing_commas | read_flag::allow_comments |
		read_flag::allow_inf_and_nan | read_flag::allow_ext_number |
		read_flag::allow_ext_escape | read_flag::allow_ext_whitespace |
		read_flag::allow_single_quoted_str | read_flag::allow_unquoted_key};
	bool const ext{has_read_flag(flg, ext_mask)};
	bool const borrow{has_read_flag(flg, read_flag::borrow_strings)};
	if (!ext) [[likely]]
	{
		if (borrow)
		{
			return read_doc_contiguous_core<false, true, false>(
				first, last, doc_out, opts, consumed_out, err_pos_out, padding_elems, sentinel_padded_elems);
		}
		return read_doc_contiguous_core<false, false, false>(
			first, last, doc_out, opts, consumed_out, err_pos_out, padding_elems, sentinel_padded_elems);
	}
	if (borrow)
	{
		return read_doc_contiguous_core<true, true, false>(
			first, last, doc_out, opts, consumed_out, err_pos_out, padding_elems, sentinel_padded_elems);
	}
	return read_doc_contiguous_core<true, false, false>(
		first, last, doc_out, opts, consumed_out, err_pos_out, padding_elems, sentinel_padded_elems);
}

/// @brief Resumable Incremental Pushdown State Machine (`incremental_json_fsm`) for `context_scannable` (`io::scan`)
///        and `yyjson::incremental_reader`, guaranteeing 100%-exact suspension and resumption across ANY chunk
///        partition boundary (even 1-byte chunks splitting `\uD83D\uDE00`, `/*...*/`, `-1.23e-4`, or `true`!).
template <::std::integral char_type, typename Allocator = ::fast_io::native_global_allocator>
struct incremental_json_fsm
{
	enum class phase : unsigned char
	{
		leading_ws = 0,
		leading_bom1,
		leading_bom2,
		leading_ext_c2,
		leading_ext_e2,
		leading_ext_e2_80,
		leading_ext_e2_81,
		leading_ext_e3,
		leading_ext_e3_80,
		leading_slash,
		leading_line_comment,
		leading_block_comment,
		leading_block_star,
		ctn_body,
		ctn_slash,
		ctn_line_comment,
		ctn_block_comment,
		ctn_block_star,
		in_dquote,
		in_dquote_esc,
		in_squote,
		in_squote_esc,
		root_literal,
		root_n_second,
		num_after_sign,
		num_zero,
		num_hex_first,
		num_hex,
		num_int,
		num_dot,
		num_frac_first,
		num_frac,
		num_exp_sign,
		num_exp_first,
		num_exp,
		finished
	};

	::fast_io::containers::basic_string<char_type, Allocator> buf{};
	::fast_io::containers::vector<unsigned char, Allocator> bracket_stack{};
	phase state{phase::leading_ws};
	char const *literal_expect{};
	unsigned literal_idx{};
	unsigned literal_len{};
	bool started{false};
	bool allow_ext_num_active{false};

	inline constexpr void reset() noexcept
	{
		buf.clear();
		bracket_stack.clear();
		state = phase::leading_ws;
		literal_expect = nullptr;
		literal_idx = 0u;
		literal_len = 0u;
		started = false;
		allow_ext_num_active = false;
	}

	/// @brief Feeds a chunk `[first, last)` into the FSM, consuming ONLY up to the exact end of one JSON value.
	///        Returns `parse_code::partial` if more bytes are needed, `parse_code::ok` when a complete root value has
	///        been framed, or `parse_code::invalid`/`overflow` on syntax/depth failure.
	[[nodiscard]] inline constexpr ::fast_io::parse_result<char_type const *>
	feed_chunk(char_type const *first, char_type const *last, read_options const &opts) noexcept
	{
		read_flag const flg{opts.effective_flags()};
		bool const allow_cmt{has_read_flag(flg, read_flag::allow_comments)};
		bool const allow_sq{has_read_flag(flg, read_flag::allow_single_quoted_str)};
		bool const allow_inf{has_read_flag(flg, read_flag::allow_inf_and_nan)};
		bool const allow_ext_num{has_read_flag(flg, read_flag::allow_ext_number)};
		bool const allow_ext_ws{has_read_flag(flg, read_flag::allow_ext_whitespace)};
		allow_ext_num_active = allow_ext_num;

		auto start_root_num_char = [&](unsigned char ch) constexpr noexcept -> bool {
			if (ch == '0')
			{
				state = phase::num_zero;
				return true;
			}
			if (ch >= '1' && ch <= '9')
			{
				state = phase::num_int;
				return true;
			}
			if (allow_ext_num && ch == '.')
			{
				state = phase::num_frac_first;
				return true;
			}
			if (allow_inf && (ch == 'I' || ch == 'i'))
			{
				literal_expect = (ch == 'I') ? "Infinity" : "infinity";
				literal_idx = 1u;
				literal_len = 8u;
				state = phase::root_literal;
				return true;
			}
			if (allow_inf && (ch == 'N' || ch == 'n'))
			{
				literal_expect = (ch == 'N') ? "NaN" : "nan";
				literal_idx = 1u;
				literal_len = 3u;
				state = phase::root_literal;
				return true;
			}
			return false;
		};

		char_type const *p{first};
		while (p != last)
		{
			auto const c{static_cast<unsigned char>(*p)};
			switch (state)
			{
			case phase::leading_ws:
				if (simd::is_json_ws_byte(c))
				{
					p = simd::skip_whitespace(p, last);
					continue;
				}
				if (allow_ext_ws)
				{
					if (c == 0x0Bu || c == 0x0Cu || c == 0xA0u)
					{
						++p;
						continue;
					}
					if (c == 0xC2u)
					{
						started = true;
						state = phase::leading_ext_c2;
						++p;
						continue;
					}
					if (c == 0xE2u)
					{
						started = true;
						state = phase::leading_ext_e2;
						++p;
						continue;
					}
					if (c == 0xE3u)
					{
						started = true;
						state = phase::leading_ext_e3;
						++p;
						continue;
					}
					if (c == 0xEFu)
					{
						started = true;
						state = phase::leading_bom1;
						++p;
						continue;
					}
				}
				if (!started && has_read_flag(flg, read_flag::allow_bom) && c == 0xEFu)
				{
					started = true;
					state = phase::leading_bom1;
					++p;
					continue;
				}
				if (allow_cmt && c == '/')
				{
					started = true;
					state = phase::leading_slash;
					++p;
					continue;
				}
				started = true;
				if (c == '{' || c == '[')
				{
					if (opts.max_depth == 0u)
					{
						return {p, ::fast_io::parse_code::overflow};
					}
					bracket_stack.push_back(c == '{' ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']'));
					buf.push_back(*p++);
					state = phase::ctn_body;
					continue;
				}
				if (c == '"')
				{
					buf.push_back(*p++);
					state = phase::in_dquote;
					continue;
				}
				if (allow_sq && c == '\'')
				{
					buf.push_back(*p++);
					state = phase::in_squote;
					continue;
				}
				if (c == 't')
				{
					literal_expect = "true";
					literal_idx = 1u;
					literal_len = 4u;
					buf.push_back(*p++);
					state = phase::root_literal;
					continue;
				}
				if (c == 'f')
				{
					literal_expect = "false";
					literal_idx = 1u;
					literal_len = 5u;
					buf.push_back(*p++);
					state = phase::root_literal;
					continue;
				}
				if (c == 'n')
				{
					buf.push_back(*p++);
					if (allow_inf)
					{
						state = phase::root_n_second;
					}
					else
					{
						literal_expect = "null";
						literal_idx = 1u;
						literal_len = 4u;
						state = phase::root_literal;
					}
					continue;
				}
				if (c == '-' || (allow_ext_num && c == '+'))
				{
					buf.push_back(*p++);
					state = phase::num_after_sign;
					continue;
				}
				if (start_root_num_char(c))
				{
					buf.push_back(*p++);
					continue;
				}
				return {p, ::fast_io::parse_code::invalid};

			case phase::leading_bom1:
				if (c != 0xBBu)
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				state = phase::leading_bom2;
				++p;
				continue;

			case phase::leading_bom2:
				if (c != 0xBFu)
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				state = phase::leading_ws;
				++p;
				continue;

			case phase::leading_ext_c2:
				if (c != 0xA0u)
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				state = phase::leading_ws;
				++p;
				continue;

			case phase::leading_ext_e2:
				if (c == 0x80u)
				{
					state = phase::leading_ext_e2_80;
					++p;
					continue;
				}
				if (c == 0x81u)
				{
					state = phase::leading_ext_e2_81;
					++p;
					continue;
				}
				return {p, ::fast_io::parse_code::invalid};

			case phase::leading_ext_e2_80:
				if ((c >= 0x80u && c <= 0x8Au) || c == 0xA8u || c == 0xA9u || c == 0xAFu)
				{
					state = phase::leading_ws;
					++p;
					continue;
				}
				return {p, ::fast_io::parse_code::invalid};

			case phase::leading_ext_e2_81:
				if (c == 0x9Fu)
				{
					state = phase::leading_ws;
					++p;
					continue;
				}
				return {p, ::fast_io::parse_code::invalid};

			case phase::leading_ext_e3:
				if (c != 0x80u)
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				state = phase::leading_ext_e3_80;
				++p;
				continue;

			case phase::leading_ext_e3_80:
				if (c != 0x80u)
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				state = phase::leading_ws;
				++p;
				continue;

			case phase::leading_slash:
				if (c == '/')
				{
					state = phase::leading_line_comment;
					++p;
					continue;
				}
				if (c == '*')
				{
					state = phase::leading_block_comment;
					++p;
					continue;
				}
				return {p, ::fast_io::parse_code::invalid};

			case phase::leading_line_comment:
				if (c == '\n' || c == '\r')
				{
					state = phase::leading_ws;
				}
				++p;
				continue;

			case phase::leading_block_comment:
				if (c == '*')
				{
					state = phase::leading_block_star;
				}
				++p;
				continue;

			case phase::leading_block_star:
				if (c == '/')
				{
					state = phase::leading_ws;
					++p;
					continue;
				}
				if (c != '*')
				{
					state = phase::leading_block_comment;
				}
				++p;
				continue;

			case phase::in_dquote:
			{
				char_type const *run{simd::scan_string_plain_ascii<0x22u>(p, last)};
				if (run != p)
				{
					buf.append(p, run);
					p = run;
					if (p == last)
					{
						break;
					}
				}
				auto const sc{static_cast<unsigned char>(*p)};
				buf.push_back(*p++);
				if (sc == '"')
				{
					if (bracket_stack.empty())
					{
						state = phase::finished;
						return {p, ::fast_io::parse_code::ok};
					}
					state = phase::ctn_body;
				}
				else if (sc == '\\')
				{
					state = phase::in_dquote_esc;
				}
				continue;
			}

			case phase::in_dquote_esc:
				buf.push_back(*p++);
				state = phase::in_dquote;
				continue;

			case phase::in_squote:
				buf.push_back(*p++);
				if (c == '\'')
				{
					if (bracket_stack.empty())
					{
						state = phase::finished;
						return {p, ::fast_io::parse_code::ok};
					}
					state = phase::ctn_body;
				}
				else if (c == '\\')
				{
					state = phase::in_squote_esc;
				}
				continue;

			case phase::in_squote_esc:
				buf.push_back(*p++);
				state = phase::in_squote;
				continue;

			case phase::ctn_body:
			{
				if (c == '"')
				{
					buf.push_back(*p++);
					state = phase::in_dquote;
					continue;
				}
				if (allow_sq && c == '\'')
				{
					buf.push_back(*p++);
					state = phase::in_squote;
					continue;
				}
				if (allow_cmt && c == '/')
				{
					buf.push_back(*p++);
					state = phase::ctn_slash;
					continue;
				}
				if (c == '{' || c == '[')
				{
					if (bracket_stack.size() >= opts.max_depth)
					{
						return {p, ::fast_io::parse_code::overflow};
					}
					bracket_stack.push_back(c == '{' ? static_cast<unsigned char>('}') : static_cast<unsigned char>(']'));
					buf.push_back(*p++);
					continue;
				}
				if (c == '}' || c == ']')
				{
					if (bracket_stack.empty() || bracket_stack.back() != c) [[unlikely]]
					{
						return {p, ::fast_io::parse_code::invalid};
					}
					bracket_stack.pop_back();
					buf.push_back(*p++);
					if (bracket_stack.empty())
					{
						state = phase::finished;
						return {p, ::fast_io::parse_code::ok};
					}
					continue;
				}
				// Fast scan across plain body bytes until next structural/quote/comment character!
				char_type const *next_s{allow_cmt || allow_sq
											? simd::scan_to_structural_or_quote<true>(p + 1, last)
											: simd::scan_to_structural_or_quote<false>(p + 1, last)};
				buf.append(p, next_s);
				p = next_s;
				continue;
			}

			case phase::ctn_slash:
				buf.push_back(*p++);
				if (c == '/')
				{
					state = phase::ctn_line_comment;
				}
				else if (c == '*')
				{
					state = phase::ctn_block_comment;
				}
				else
				{
					return {p - 1, ::fast_io::parse_code::invalid};
				}
				continue;

			case phase::ctn_line_comment:
				buf.push_back(*p++);
				if (c == '\n' || c == '\r')
				{
					state = phase::ctn_body;
				}
				continue;

			case phase::ctn_block_comment:
				buf.push_back(*p++);
				if (c == '*')
				{
					state = phase::ctn_block_star;
				}
				continue;

			case phase::ctn_block_star:
				buf.push_back(*p++);
				if (c == '/')
				{
					state = phase::ctn_body;
				}
				else if (c != '*')
				{
					state = phase::ctn_block_comment;
				}
				continue;

			case phase::root_literal:
				if (c != static_cast<unsigned char>(literal_expect[literal_idx])) [[unlikely]]
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				buf.push_back(*p++);
				++literal_idx;
				if (literal_idx == literal_len)
				{
					state = phase::finished;
					return {p, ::fast_io::parse_code::ok};
				}
				continue;

			case phase::root_n_second:
				if (c == 'u')
				{
					literal_expect = "null";
					literal_idx = 2u;
					literal_len = 4u;
					buf.push_back(*p++);
					state = phase::root_literal;
					continue;
				}
				if (c == 'a')
				{
					literal_expect = "nan";
					literal_idx = 2u;
					literal_len = 3u;
					buf.push_back(*p++);
					state = phase::root_literal;
					continue;
				}
				return {p, ::fast_io::parse_code::invalid};

			case phase::num_after_sign:
				if (!start_root_num_char(c)) [[unlikely]]
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				buf.push_back(*p++);
				continue;

			case phase::num_zero:
				if (allow_ext_num && (c == 'x' || c == 'X'))
				{
					buf.push_back(*p++);
					state = phase::num_hex_first;
					continue;
				}
				if (c >= '0' && c <= '9') [[unlikely]]
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				if (c == '.')
				{
					buf.push_back(*p++);
					state = phase::num_dot;
					continue;
				}
				if (c == 'e' || c == 'E')
				{
					buf.push_back(*p++);
					state = phase::num_exp_sign;
					continue;
				}
				state = phase::finished;
				return {p, ::fast_io::parse_code::ok};

			case phase::num_hex_first:
				if (hex_digit_val(c) > 0x0Fu) [[unlikely]]
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				buf.push_back(*p++);
				state = phase::num_hex;
				continue;

			case phase::num_hex:
				if (hex_digit_val(c) <= 0x0Fu)
				{
					buf.push_back(*p++);
					continue;
				}
				state = phase::finished;
				return {p, ::fast_io::parse_code::ok};

			case phase::num_int:
				if (c >= '0' && c <= '9')
				{
					buf.push_back(*p++);
					continue;
				}
				if (c == '.')
				{
					buf.push_back(*p++);
					state = phase::num_dot;
					continue;
				}
				if (c == 'e' || c == 'E')
				{
					buf.push_back(*p++);
					state = phase::num_exp_sign;
					continue;
				}
				state = phase::finished;
				return {p, ::fast_io::parse_code::ok};

			case phase::num_dot:
				if (c >= '0' && c <= '9')
				{
					buf.push_back(*p++);
					state = phase::num_frac;
					continue;
				}
				if (allow_ext_num)
				{
					if (c == 'e' || c == 'E')
					{
						buf.push_back(*p++);
						state = phase::num_exp_sign;
						continue;
					}
					state = phase::finished;
					return {p, ::fast_io::parse_code::ok};
				}
				return {p, ::fast_io::parse_code::invalid};

			case phase::num_frac_first:
				if (c < '0' || c > '9') [[unlikely]]
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				buf.push_back(*p++);
				state = phase::num_frac;
				continue;

			case phase::num_frac:
				if (c >= '0' && c <= '9')
				{
					buf.push_back(*p++);
					continue;
				}
				if (c == 'e' || c == 'E')
				{
					buf.push_back(*p++);
					state = phase::num_exp_sign;
					continue;
				}
				state = phase::finished;
				return {p, ::fast_io::parse_code::ok};

			case phase::num_exp_sign:
				if (c == '+' || c == '-')
				{
					buf.push_back(*p++);
					state = phase::num_exp_first;
					continue;
				}
				if (c >= '0' && c <= '9')
				{
					buf.push_back(*p++);
					state = phase::num_exp;
					continue;
				}
				return {p, ::fast_io::parse_code::invalid};

			case phase::num_exp_first:
				if (c < '0' || c > '9') [[unlikely]]
				{
					return {p, ::fast_io::parse_code::invalid};
				}
				buf.push_back(*p++);
				state = phase::num_exp;
				continue;

			case phase::num_exp:
				if (c >= '0' && c <= '9')
				{
					buf.push_back(*p++);
					continue;
				}
				state = phase::finished;
				return {p, ::fast_io::parse_code::ok};

			case phase::finished:
				return {p, ::fast_io::parse_code::ok};
			}
		}
		return {last, ::fast_io::parse_code::partial};
	}

	[[nodiscard]] inline constexpr ::fast_io::parse_code finish_at_eof() noexcept
	{
		if (state == phase::finished || state == phase::num_zero || state == phase::num_hex ||
			state == phase::num_int || state == phase::num_frac || state == phase::num_exp ||
			(state == phase::num_dot && allow_ext_num_active))
		{
			state = phase::finished;
			return ::fast_io::parse_code::ok;
		}
		if (!started || state == phase::leading_ws || state == phase::leading_line_comment)
		{
			return ::fast_io::parse_code::end_of_file;
		}
		return ::fast_io::parse_code::invalid;
	}
};

} // namespace fast_io::yyjson::details

namespace fast_io::yyjson
{

/// @brief Parses a contiguous JSON buffer `[first, last)` into `basic_doc<Config>` (throws `yyjson::errc` / `fast_io::error` on error).
template <typename Config = default_config>
[[nodiscard]] inline constexpr basic_doc<Config>
read(typename Config::char_type const *first, typename Config::char_type const *last,
	 read_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	basic_doc<Config> d{};
	typename Config::char_type const *consumed{};
	::std::size_t err_pos{};
	errc const ec{details::dispatch_read_doc_contiguous(first, last, d, opts, consumed, err_pos)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	return FAST_IO_YYJSON_HC_MOVE_RETURN(d);
}

template <typename Config = default_config>
[[nodiscard]] inline constexpr basic_doc<Config>
read(::std::basic_string_view<typename Config::char_type> sv, read_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return read<Config>(sv.data(), sv.data() + sv.size(), opts);
}

template <typename Config = default_config>
[[nodiscard]] inline constexpr errc
try_read(typename Config::char_type const *first, typename Config::char_type const *last,
		 basic_doc<Config> &doc_out, read_options const &opts = {}, read_error_info *err_info = nullptr) noexcept
{
	typename Config::char_type const *consumed{};
	::std::size_t err_pos{};
	errc const ec{details::dispatch_read_doc_contiguous(first, last, doc_out, opts, consumed, err_pos)};
	if (err_info != nullptr)
	{
		err_info->code = ec;
		err_info->pos = err_pos;
	}
	return ec;
}

template <typename Config = default_config>
[[nodiscard]] inline constexpr errc
try_read(::std::basic_string_view<typename Config::char_type> sv,
		 basic_doc<Config> &doc_out, read_options const &opts = {}, read_error_info *err_info = nullptr) noexcept
{
	return try_read<Config>(sv.data(), sv.data() + sv.size(), doc_out, opts, err_info);
}

/// @brief Non-throwing S/P/R Region (`::fast_io::contiguous_input_region` / `::fast_io::padded_input_region`) reader!
///        Automatically exploits `::fast_io::region_input_padding(reg)` (`native_file_loader`, `allocation_file_loader`,
///        `padded_iregion_view`, `iregion_view`, `byte_iregion_view`) for zero-copy `+32B` SIMD padded string borrowing!
template <typename Config = default_config, ::fast_io::contiguous_input_region Reg,
		  ::fast_io::region_coordinate Pos>
	requires(!::std::convertible_to<Reg const &, ::std::basic_string_view<typename Config::char_type>> ||
			 ::fast_io::padded_input_region<Reg>)
[[nodiscard]] inline constexpr errc
try_read(Reg const &reg, Pos pos, basic_doc<Config> &doc_out,
		 read_options const &opts = {}, read_error_info *err_info = nullptr) noexcept
{
	using char_type = typename Config::char_type;
	::std::size_t const rsize{region_size_define(reg)};
	auto const raw_off{::fast_io::details::extract_coordinate_offset(pos)};
	using raw_off_t = ::std::remove_cvref_t<decltype(raw_off)>;
	::fast_io::seekdir const sdir{::fast_io::details::extract_coordinate_seekdir(pos)};
	::std::size_t offset{};
	if (sdir == ::fast_io::seekdir::beg)
	{
		if constexpr (::std::signed_integral<raw_off_t>)
		{
			if (raw_off < 0) [[unlikely]]
			{
				if (err_info != nullptr)
				{
					err_info->code = errc::out_of_range;
					err_info->pos = 0u;
				}
				return errc::out_of_range;
			}
		}
		if (static_cast<::fast_io::uintfpos_t>(raw_off) > static_cast<::fast_io::uintfpos_t>(rsize)) [[unlikely]]
		{
			if (err_info != nullptr)
			{
				err_info->code = errc::out_of_range;
				err_info->pos = 0u;
			}
			return errc::out_of_range;
		}
		offset = static_cast<::std::size_t>(raw_off);
	}
	else if (sdir == ::fast_io::seekdir::end)
	{
		if constexpr (::std::unsigned_integral<raw_off_t>)
		{
			if (raw_off != 0u) [[unlikely]]
			{
				if (err_info != nullptr)
				{
					err_info->code = errc::out_of_range;
					err_info->pos = 0u;
				}
				return errc::out_of_range;
			}
			offset = rsize;
		}
		else
		{
			if (raw_off > 0) [[unlikely]]
			{
				if (err_info != nullptr)
				{
					err_info->code = errc::out_of_range;
					err_info->pos = 0u;
				}
				return errc::out_of_range;
			}
			::fast_io::uintfpos_t const neg_mag{
				static_cast<::fast_io::uintfpos_t>(0u) - static_cast<::fast_io::uintfpos_t>(raw_off)};
			if (neg_mag > static_cast<::fast_io::uintfpos_t>(rsize)) [[unlikely]]
			{
				if (err_info != nullptr)
				{
					err_info->code = errc::out_of_range;
					err_info->pos = 0u;
				}
				return errc::out_of_range;
			}
			offset = rsize - static_cast<::std::size_t>(neg_mag);
		}
	}
	else
	{
		if (err_info != nullptr)
		{
			err_info->code = errc::invalid_parameter;
			err_info->pos = 0u;
		}
		return errc::invalid_parameter;
	}
	::std::size_t const avail_bytes{rsize - offset};
	if ((avail_bytes % sizeof(char_type)) != 0u || (offset % sizeof(char_type)) != 0u) [[unlikely]]
	{
		if (err_info != nullptr)
		{
			err_info->code = errc::invalid_parameter;
			err_info->pos = 0u;
		}
		return errc::invalid_parameter;
	}
	auto const *raw_base{region_input_data_define(reg)};
	using val_t = ::std::remove_const_t<::std::remove_pointer_t<decltype(raw_base)>>;
	::std::size_t const pad_elems{::fast_io::region_input_padding(reg) / sizeof(char_type)};
	char_type const *first{};
	char_type const *last{};
	if (raw_base != nullptr)
	{
		if constexpr (::std::same_as<val_t, char_type>)
		{
			first = raw_base + (offset / sizeof(char_type));
		}
		else
		{
			first = reinterpret_cast<char_type const *>(
				reinterpret_cast<::std::byte const *>(raw_base) + offset);
		}
		last = first + (avail_bytes / sizeof(char_type));
	}
	char_type const *consumed{};
	::std::size_t err_pos{};
	errc const ec{details::dispatch_read_doc_contiguous(first, last, doc_out, opts, consumed, err_pos, pad_elems)};
	if (err_info != nullptr)
	{
		err_info->code = ec;
		err_info->pos = err_pos;
	}
	return ec;
}

template <typename Config = default_config, ::fast_io::contiguous_input_region Reg>
	requires(!::std::convertible_to<Reg const &, ::std::basic_string_view<typename Config::char_type>> ||
			 ::fast_io::padded_input_region<Reg>)
[[nodiscard]] inline constexpr errc
try_read(Reg const &reg, basic_doc<Config> &doc_out,
		 read_options const &opts = {}, read_error_info *err_info = nullptr) noexcept
{
	return try_read<Config>(reg, ::fast_io::mnp::beg(0u), doc_out, opts, err_info);
}

/// @brief S/P/R Region (`::fast_io::region_input_device`: both contiguous/padded AND non-contiguous `basic_file_iregion`!)
///        JSON reader with explicit `::fast_io::region_coordinate` (`mnp::beg(off)`, `mnp::end(-off)`, `fpos`).
template <typename Config = default_config, ::fast_io::region_input_device Reg,
		  ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr basic_doc<Config>
read(Reg const &reg, Pos pos, read_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	if constexpr (::fast_io::contiguous_input_region<Reg>)
	{
		::std::size_t const rsize{region_size_define(reg)};
		::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
		::std::size_t const avail_bytes{rsize - offset};
		if ((avail_bytes % sizeof(char_type)) != 0u || (offset % sizeof(char_type)) != 0u) [[unlikely]]
		{
			throw_yyjson_error(errc::invalid_parameter);
		}
		auto const *raw_base{region_input_data_define(reg)};
		using val_t = ::std::remove_const_t<::std::remove_pointer_t<decltype(raw_base)>>;
		::std::size_t const pad_elems{::fast_io::region_input_padding(reg) / sizeof(char_type)};
		char_type const *first{};
		char_type const *last{};
		if (raw_base != nullptr)
		{
			if constexpr (::std::same_as<val_t, char_type>)
			{
				first = raw_base + (offset / sizeof(char_type));
			}
			else
			{
				first = reinterpret_cast<char_type const *>(
					reinterpret_cast<::std::byte const *>(raw_base) + offset);
			}
			last = first + (avail_bytes / sizeof(char_type));
		}
		basic_doc<Config> d{};
		char_type const *consumed{};
		::std::size_t err_pos{};
		errc const ec{details::dispatch_read_doc_contiguous(first, last, d, opts, consumed, err_pos, pad_elems)};
		if (ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(ec);
		}
		return FAST_IO_YYJSON_HC_MOVE_RETURN(d);
	}
	else
	{
		// Non-contiguous `region_input_device` (e.g. `basic_file_iregion` / `basic_file_ioregion`):
		// Stage directly into `d.arena()` with `+68` zeroed SIMD sentinel elements (1 syscall, 0 extra heap copies!).
		::std::size_t const rsize{region_size_define(reg)};
		::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
		::std::size_t const avail_bytes{rsize - offset};
		if ((avail_bytes % sizeof(char_type)) != 0u) [[unlikely]]
		{
			throw_yyjson_error(errc::invalid_parameter);
		}
		if (avail_bytes == 0u) [[unlikely]]
		{
			throw_yyjson_error(errc::empty_content);
		}
		basic_doc<Config> d{};
		::std::size_t const n_elems{avail_bytes / sizeof(char_type)};
		auto *staged{d.arena().template allocate_chars<char_type>(n_elems + 68u)};
		if (staged == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::memory_allocation);
		}
		::fast_io::operations::rread_all_bytes(
			const_cast<Reg &>(reg), ::fast_io::mnp::beg(offset),
			reinterpret_cast<::std::byte *>(staged), avail_bytes);
		__builtin_memset(staged + n_elems, 0, 68u * sizeof(char_type));
		read_options arena_opts{opts};
		arena_opts.flags |= read_flag::borrow_strings;
		char_type const *consumed{};
		::std::size_t err_pos{};
		errc const ec{details::dispatch_read_doc_contiguous(
			staged, staged + n_elems, d, arena_opts, consumed, err_pos, 68u, 68u)};
		if (ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(ec);
		}
		return FAST_IO_YYJSON_HC_MOVE_RETURN(d);
	}
}

template <typename Config = default_config, ::fast_io::region_input_device Reg>
	requires(!::std::convertible_to<Reg const &, ::std::basic_string_view<typename Config::char_type>> ||
			 ::fast_io::padded_input_region<Reg>)
[[nodiscard]] inline constexpr basic_doc<Config>
read(Reg const &reg, read_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return read<Config>(reg, ::fast_io::mnp::beg(0u), opts);
}

/// @brief Non-throwing zero-copy in-place (`INSITU`) reader reusing `doc_out`'s `vals` tape capacity!
template <typename Config = default_config>
[[nodiscard]] inline constexpr errc
try_read_insitu(typename Config::char_type *mutable_buf, ::std::size_t len,
				basic_doc<Config> &doc_out, read_options opts = {}, read_error_info *err_info = nullptr) noexcept
{
	opts.flags |= read_flag::insitu;
	typename Config::char_type const *consumed{};
	::std::size_t err_pos{};
	read_flag const flg{opts.effective_flags()};
	constexpr read_flag ext_mask{
		read_flag::allow_trailing_commas | read_flag::allow_comments |
		read_flag::allow_inf_and_nan | read_flag::allow_ext_number |
		read_flag::allow_ext_escape | read_flag::allow_ext_whitespace |
		read_flag::allow_single_quoted_str | read_flag::allow_unquoted_key};
	errc const ec{
		has_read_flag(flg, ext_mask)
			? details::read_doc_contiguous_core<true, true, true>(mutable_buf, mutable_buf + len, doc_out, opts, consumed, err_pos)
			: details::read_doc_contiguous_core<false, true, true>(mutable_buf, mutable_buf + len, doc_out, opts, consumed, err_pos)};
	if (err_info != nullptr)
	{
		err_info->code = ec;
		err_info->pos = err_pos;
	}
	return ec;
}

/// @brief Zero-copy in-place (`INSITU`) reader modifying `mutable_buf[0 .. len)` directly without allocating string storage!
template <typename Config = default_config>
[[nodiscard]] inline constexpr basic_doc<Config>
read_insitu(typename Config::char_type *mutable_buf, ::std::size_t len, read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	basic_doc<Config> d{};
	errc const ec{try_read_insitu<Config>(mutable_buf, len, d, opts)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	return FAST_IO_YYJSON_HC_MOVE_RETURN(d);
}

/// @brief Materializes a deferred `lazy_subtree` (`is_lazy_subtree()`) value on demand into its own `basic_doc<Config>`!
template <typename Config>
[[nodiscard]] inline constexpr basic_doc<Config>
materialize_subtree(basic_val<Config> const &lazy_val, read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	if (!lazy_val.is_raw()) [[unlikely]]
	{
		throw_yyjson_error(errc::type_mismatch);
	}
	opts.lazy_depth = SIZE_MAX;
	opts.flags &= ~read_flag::lazy_subtree;
	auto const sv{lazy_val.unsafe_str_view()};
	return read<Config>(sv.data(), sv.data() + sv.size(), opts);
}

/// @brief Public incremental / streaming reader (`yyjson_incr_state` C++20 counterpart) supporting arbitrary byte-by-byte chunks.
template <typename Config = default_config>
class basic_incremental_reader
{
public:
	using char_type = typename Config::char_type;
	using doc_type = basic_doc<Config>;

private:
	details::incremental_json_fsm<char_type, typename Config::allocator_type> fsm_{};
	read_options opts_{};

public:
	explicit constexpr basic_incremental_reader(read_options opts = {}) noexcept : opts_{opts}
	{}

	inline constexpr void reset() noexcept
	{
		fsm_.reset();
	}

	/// @brief Feeds `[first, last)`. Returns `{next_ptr, parse_code::partial}` if more input is needed, or
	///        `{next_ptr, parse_code::ok}` and populates `doc_out` as soon as a complete JSON value is framed!
	[[nodiscard]] inline constexpr ::fast_io::parse_result<char_type const *>
	feed(char_type const *first, char_type const *last, doc_type &doc_out) noexcept
	{
		auto r{fsm_.feed_chunk(first, last, opts_)};
		if (r.code != ::fast_io::parse_code::ok)
		{
			return r;
		}
		read_options inner{opts_};
		inner.flags &= ~read_flag::stop_when_done;
		char_type const *consumed{};
		::std::size_t err_pos{};
		errc const ec{details::dispatch_read_doc_contiguous(
			fsm_.buf.data(), fsm_.buf.data() + fsm_.buf.size(), doc_out, inner, consumed, err_pos)};
		fsm_.reset();
		if (ec != errc::ok) [[unlikely]]
		{
			return {r.iter, errc_to_parse_code(ec)};
		}
		return {r.iter, ::fast_io::parse_code::ok};
	}

	[[nodiscard]] inline constexpr ::fast_io::parse_code finish_eof(doc_type &doc_out) noexcept
	{
		auto const ec_eof{fsm_.finish_at_eof()};
		if (ec_eof != ::fast_io::parse_code::ok)
		{
			fsm_.reset();
			return ec_eof;
		}
		read_options inner{opts_};
		inner.flags &= ~read_flag::stop_when_done;
		char_type const *consumed{};
		::std::size_t err_pos{};
		errc const ec{details::dispatch_read_doc_contiguous(
			fsm_.buf.data(), fsm_.buf.data() + fsm_.buf.size(), doc_out, inner, consumed, err_pos)};
		fsm_.reset();
		return errc_to_parse_code(ec);
	}
};

using incremental_reader = basic_incremental_reader<default_config>;

/// @brief Zero-allocation On-Demand JSON View (`ondemand_value`) for ultra-fast field lookup without building a DOM!
template <::std::integral CharT = char>
	requires(sizeof(CharT) == 1u)
class basic_ondemand_value
{
public:
	using char_type = CharT;

private:
	char_type const *first_{};
	char_type const *last_{};
	read_flag flags_{read_flag::noflag};

	[[nodiscard]] inline constexpr char_type const *skip_ws(char_type const *p) const noexcept
	{
		errc dummy{errc::ok};
		bool const cmt_en{has_read_flag(flags_, read_flag::allow_comments)};
		bool const ews_en{has_read_flag(flags_, read_flag::allow_ext_whitespace)};
		if (!cmt_en && !ews_en)
		{
			return details::simd::skip_whitespace(p, last_);
		}
		if (cmt_en && ews_en)
		{
			return details::skip_ws_and_comments<true, true>(p, last_, dummy);
		}
		if (cmt_en)
		{
			return details::skip_ws_and_comments<true, false>(p, last_, dummy);
		}
		return details::skip_ws_and_comments<false, true>(p, last_, dummy);
	}

	[[nodiscard]] inline constexpr bool skip_any_value(char_type const *&p) const noexcept
	{
		p = skip_ws(p);
		if (p == last_)
		{
			return false;
		}
		auto const c{static_cast<unsigned char>(*p)};
		errc err{errc::ok};
		if (c == '{' || c == '[')
		{
			return has_read_flag(flags_, read_flag::allow_comments | read_flag::allow_single_quoted_str)
					   ? details::skip_balanced_container<true>(p, last_, 1024u, err, flags_)
					   : details::skip_balanced_container<false>(p, last_, 1024u, err);
		}
		if (c == '"')
		{
			++p;
			while (p != last_)
			{
				p = details::simd::scan_string_plain_ascii<0x22u>(p, last_);
				if (p == last_)
				{
					return false;
				}
				if (*p == static_cast<char_type>(u8'"'))
				{
					++p;
					return true;
				}
				if (*p == static_cast<char_type>(u8'\\'))
				{
					p += 2;
					if (p > last_)
					{
						return false;
					}
					continue;
				}
				++p;
			}
			return false;
		}
		while (p != last_)
		{
			auto const ch{static_cast<unsigned char>(*p)};
			if (details::simd::is_json_ws_byte(ch) || ch == ',' || ch == '}' || ch == ']' || ch == '/')
			{
				break;
			}
			++p;
		}
		return true;
	}

public:
	constexpr basic_ondemand_value() noexcept = default;
	constexpr basic_ondemand_value(char_type const *f, char_type const *l, read_flag flg = read_flag::noflag) noexcept
		: first_{f}, last_{l}, flags_{flg}
	{}
	explicit constexpr basic_ondemand_value(::std::basic_string_view<char_type> sv, read_flag flg = read_flag::noflag) noexcept
		: first_{sv.data()}, last_{sv.data() + sv.size()}, flags_{flg}
	{}

	[[nodiscard]] inline constexpr bool valid() const noexcept
	{
		return first_ != nullptr && first_ < last_;
	}
	[[nodiscard]] inline constexpr explicit operator bool() const noexcept
	{
		return valid();
	}

	[[nodiscard]] inline constexpr basic_ondemand_value operator[](::std::basic_string_view<char_type> target_key) const noexcept
	{
		char_type const *p{skip_ws(first_)};
		if (p == nullptr || p == last_ || *p != static_cast<char_type>(u8'{'))
		{
			return {};
		}
		++p;
		char_type key_scratch[256];
		for (;;)
		{
			p = skip_ws(p);
			if (p == last_ || *p == static_cast<char_type>(u8'}'))
			{
				return {};
			}
			if (*p != static_cast<char_type>(u8'"'))
			{
				return {};
			}
			char_type const *const key_b{p + 1};
			char_type const *const key_scan{details::simd::scan_string_plain_ascii<0x22u>(key_b, last_)};
			bool key_match{false};
			if (key_scan != last_ && *key_scan == static_cast<char_type>(u8'"')) [[likely]]
			{
				::std::size_t const kn{static_cast<::std::size_t>(key_scan - key_b)};
				key_match = details::str_bytes_equal(key_b, kn, target_key.data(), target_key.size());
				p = key_scan + 1;
			}
			else
			{
				char_type *cursor{key_scratch};
				details::null_string_arena dummy_arena{};
				::std::size_t dummy_extra{};
				::std::uint_least64_t kt{};
				char_type const *kp{};
				errc err{errc::ok};
				if (static_cast<::std::size_t>(last_ - p) <= sizeof(key_scratch) / sizeof(char_type) &&
					details::parse_json_string_into<0x22u, true, false>(
						p, last_, cursor, dummy_arena, flags_, dummy_extra, kt, kp, err))
				{
					::std::size_t const kn{static_cast<::std::size_t>(kt >> tag_len_shift)};
					key_match = details::str_bytes_equal(kp, kn, target_key.data(), target_key.size());
				}
				else
				{
					return {};
				}
			}
			p = skip_ws(p);
			if (p == last_ || *p != static_cast<char_type>(u8':'))
			{
				return {};
			}
			++p;
			p = skip_ws(p);
			char_type const *const val_start{p};
			if (key_match && p != last_ && (*p == static_cast<char_type>(u8'{') || *p == static_cast<char_type>(u8'[')))
			{
				return {val_start, last_, flags_};
			}
			if (!skip_any_value(p))
			{
				return {};
			}
			if (key_match)
			{
				return {val_start, p, flags_};
			}
			p = skip_ws(p);
			if (p != last_ && *p == static_cast<char_type>(u8','))
			{
				++p;
				continue;
			}
			return {};
		}
	}

	[[nodiscard]] inline constexpr basic_ondemand_value operator[](::std::size_t target_idx) const noexcept
	{
		char_type const *p{skip_ws(first_)};
		if (p == nullptr || p == last_ || *p != static_cast<char_type>(u8'['))
		{
			return {};
		}
		++p;
		for (::std::size_t idx{};; ++idx)
		{
			p = skip_ws(p);
			if (p == last_ || *p == static_cast<char_type>(u8']'))
			{
				return {};
			}
			char_type const *const val_start{p};
			if (idx == target_idx && (*p == static_cast<char_type>(u8'{') || *p == static_cast<char_type>(u8'[')))
			{
				return {val_start, last_, flags_};
			}
			if (!skip_any_value(p))
			{
				return {};
			}
			if (idx == target_idx)
			{
				return {val_start, p, flags_};
			}
			p = skip_ws(p);
			if (p != last_ && *p == static_cast<char_type>(u8','))
			{
				++p;
				continue;
			}
			return {};
		}
	}

	template <typename T>
	[[nodiscard]] inline constexpr T get() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!valid()) [[unlikely]]
		{
			throw_yyjson_error(errc::out_of_range);
		}
		char_type const *p{skip_ws(first_)};
		char_type const *e{last_};
		while (e != p && details::simd::is_json_ws_byte(static_cast<unsigned char>(e[-1])))
		{
			--e;
		}
		using clean_t = ::std::remove_cvref_t<T>;
		if constexpr (details::yyjson_bool<clean_t>)
		{
			if (e - p == 4 && p[0] == 't' && p[1] == 'r' && p[2] == 'u' && p[3] == 'e')
			{
				return true;
			}
			if (e - p == 5 && p[0] == 'f' && p[1] == 'a' && p[2] == 'l' && p[3] == 's' && p[4] == 'e')
			{
				return false;
			}
			throw_yyjson_error(errc::type_mismatch);
		}
		else if constexpr (::std::same_as<clean_t, ::std::basic_string_view<char_type>> ||
						   ::std::same_as<clean_t, ::fast_io::containers::basic_string_view<char_type>>)
		{
			if (e - p >= 2 && p[0] == '"' && e[-1] == '"')
			{
				auto const *scan{details::simd::scan_string_plain_ascii<0x22u>(p + 1, e)};
				if (scan == e - 1)
				{
					return clean_t{p + 1, static_cast<::std::size_t>((e - 1) - (p + 1))};
				}
			}
			throw_yyjson_error(errc::invalid_string);
		}
		else if constexpr (details::yyjson_any_number<clean_t>)
		{
			clean_t out{};
			if (!details::parse_number_token_exact(p, e, out, flags_)) [[unlikely]]
			{
				throw_yyjson_error(errc::invalid_number);
			}
			return out;
		}
		else
		{
			static_assert(details::yyjson_any_number<clean_t>, "Unsupported type in basic_ondemand_value::get<T>");
			return {};
		}
	}
};

using ondemand_value = basic_ondemand_value<char>;

} // namespace fast_io::yyjson
