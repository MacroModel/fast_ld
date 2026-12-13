#pragma once

namespace fast_io::yyjson::details
{

template <::std::integral char_type>
inline constexpr char_type *emit_u16_hex4(char_type *dst, unsigned val16, bool lower_hex) noexcept
{
	char const *digits{lower_hex ? "0123456789abcdef" : "0123456789ABCDEF"};
	dst[0] = static_cast<char_type>(u8'\\');
	dst[1] = static_cast<char_type>(u8'u');
	dst[2] = static_cast<char_type>(static_cast<unsigned char>(digits[(val16 >> 12u) & 0x0Fu]));
	dst[3] = static_cast<char_type>(static_cast<unsigned char>(digits[(val16 >> 8u) & 0x0Fu]));
	dst[4] = static_cast<char_type>(static_cast<unsigned char>(digits[(val16 >> 4u) & 0x0Fu]));
	dst[5] = static_cast<char_type>(static_cast<unsigned char>(digits[val16 & 0x0Fu]));
	return dst + 6;
}

/// @brief Emits a JSON-quoted string `"..."` into `dst` (caller guarantees `6 * len + 4` capacity).
///        Fast-paths `is_noesc` strings with zero-PLT overlapping register copy!
template <bool EscapeSlashes, bool EscapeUnicode, ::std::integral char_type>
[[nodiscard]] inline constexpr char_type *emit_json_string_unchecked(
	char_type *dst,
	char_type const *src,
	::std::size_t len,
	bool is_noesc,
	write_flag flg,
	errc &err_out) noexcept
{
	*dst++ = static_cast<char_type>(u8'"');
	if (len == 0u)
	{
		*dst++ = static_cast<char_type>(u8'"');
		return dst;
	}
	if constexpr (!EscapeSlashes && !EscapeUnicode)
	{
		if (is_noesc) [[likely]]
		{
			copy_noesc_fast(dst, src, len);
			dst += len;
			*dst++ = static_cast<char_type>(u8'"');
			return dst;
		}
	}

	bool const allow_inv_utf{has_write_flag(flg, write_flag::allow_invalid_unicode)};
	bool const lower_hex{has_write_flag(flg, write_flag::lowercase_hex)};
	bool has_non_ascii{false};
	::std::size_t pos{};
	while (pos < len)
	{
		::std::size_t const copied{
			(!EscapeUnicode && !allow_inv_utf && !is_noesc)
				? simd::copy_string_until_escape_track_utf8<EscapeSlashes, EscapeUnicode>(
					  src + pos, len - pos, dst, has_non_ascii)
				: simd::copy_string_until_escape<EscapeSlashes, EscapeUnicode>(src + pos, len - pos, dst)};
		dst += copied;
		pos += copied;
		if (pos == len) [[likely]]
		{
			break;
		}

		auto const b0{static_cast<unsigned char>(src[pos])};
		if (b0 < 0x80u)
		{
			++pos;
			switch (b0)
			{
			case '"':
				dst[0] = static_cast<char_type>(u8'\\');
				dst[1] = static_cast<char_type>(u8'"');
				dst += 2;
				break;
			case '\\':
				dst[0] = static_cast<char_type>(u8'\\');
				dst[1] = static_cast<char_type>(u8'\\');
				dst += 2;
				break;
			case '/':
				dst[0] = static_cast<char_type>(u8'\\');
				dst[1] = static_cast<char_type>(u8'/');
				dst += 2;
				break;
			case '\b':
				dst[0] = static_cast<char_type>(u8'\\');
				dst[1] = static_cast<char_type>(u8'b');
				dst += 2;
				break;
			case '\f':
				dst[0] = static_cast<char_type>(u8'\\');
				dst[1] = static_cast<char_type>(u8'f');
				dst += 2;
				break;
			case '\n':
				dst[0] = static_cast<char_type>(u8'\\');
				dst[1] = static_cast<char_type>(u8'n');
				dst += 2;
				break;
			case '\r':
				dst[0] = static_cast<char_type>(u8'\\');
				dst[1] = static_cast<char_type>(u8'r');
				dst += 2;
				break;
			case '\t':
				dst[0] = static_cast<char_type>(u8'\\');
				dst[1] = static_cast<char_type>(u8't');
				dst += 2;
				break;
			default:
				dst = emit_u16_hex4(dst, b0, lower_hex);
				break;
			}
			continue;
		}

		// Non-ASCII byte (`b0 >= 0x80`) reached when `EscapeUnicode == true`:
		::std::uint_least32_t cp{};
		::std::size_t seq_len{};
		if (b0 >= 0xC2u && b0 <= 0xDFu && pos + 2u <= len)
		{
			auto const b1{static_cast<unsigned char>(src[pos + 1u])};
			if ((b1 & 0xC0u) == 0x80u)
			{
				cp = ((static_cast<::std::uint_least32_t>(b0 & 0x1Fu) << 6u) | (b1 & 0x3Fu));
				seq_len = 2u;
			}
		}
		else if (b0 >= 0xE0u && b0 <= 0xEFu && pos + 3u <= len)
		{
			auto const b1{static_cast<unsigned char>(src[pos + 1u])};
			auto const b2{static_cast<unsigned char>(src[pos + 2u])};
			if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u &&
				!((b0 == 0xE0u && b1 < 0xA0u) || (b0 == 0xEDu && b1 >= 0xA0u)))
			{
				cp = (static_cast<::std::uint_least32_t>(b0 & 0x0Fu) << 12u) |
					 (static_cast<::std::uint_least32_t>(b1 & 0x3Fu) << 6u) |
					 (b2 & 0x3Fu);
				seq_len = 3u;
			}
		}
		else if (b0 >= 0xF0u && b0 <= 0xF4u && pos + 4u <= len)
		{
			auto const b1{static_cast<unsigned char>(src[pos + 1u])};
			auto const b2{static_cast<unsigned char>(src[pos + 2u])};
			auto const b3{static_cast<unsigned char>(src[pos + 3u])};
			if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u &&
				!((b0 == 0xF0u && b1 < 0x90u) || (b0 == 0xF4u && b1 >= 0x90u)))
			{
				cp = (static_cast<::std::uint_least32_t>(b0 & 0x07u) << 18u) |
					 (static_cast<::std::uint_least32_t>(b1 & 0x3Fu) << 12u) |
					 (static_cast<::std::uint_least32_t>(b2 & 0x3Fu) << 6u) |
					 (b3 & 0x3Fu);
				seq_len = 4u;
			}
		}

		if (seq_len == 0u) [[unlikely]]
		{
			if (!allow_inv_utf)
			{
				err_out = errc::invalid_string;
				return dst;
			}
			pos += 1u;
			dst = emit_u16_hex4(dst, 0xFFFDu, lower_hex);
			continue;
		}
		pos += seq_len;
		if (cp <= 0xFFFFu)
		{
			dst = emit_u16_hex4(dst, static_cast<unsigned>(cp), lower_hex);
		}
		else
		{
			cp -= 0x10000u;
			unsigned const hi{0xD800u + static_cast<unsigned>(cp >> 10u)};
			unsigned const lo{0xDC00u + static_cast<unsigned>(cp & 0x3FFu)};
			dst = emit_u16_hex4(dst, hi, lower_hex);
			dst = emit_u16_hex4(dst, lo, lower_hex);
		}
	}
	if (!EscapeUnicode && !allow_inv_utf && !is_noesc && has_non_ascii)
	{
		if (!simd::validate_utf8_exact(src, src + len)) [[unlikely]]
		{
			err_out = errc::invalid_string;
			return dst;
		}
	}
	*dst++ = static_cast<char_type>(u8'"');
	return dst;
}

template <::std::integral char_type>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type *emit_json_string_dispatch(
	char_type *dst, char_type const *src, ::std::size_t len, bool is_noesc, write_flag flg, errc &err_out) noexcept
{
	bool const esc_slash{has_write_flag(flg, write_flag::escape_slashes)};
	bool const esc_uni{has_write_flag(flg, write_flag::escape_unicode)};
	if (!esc_slash && !esc_uni) [[likely]]
	{
		return emit_json_string_unchecked<false, false>(dst, src, len, is_noesc, flg, err_out);
	}
	if (esc_slash && !esc_uni)
	{
		return emit_json_string_unchecked<true, false>(dst, src, len, is_noesc, flg, err_out);
	}
	if (!esc_slash && esc_uni)
	{
		return emit_json_string_unchecked<false, true>(dst, src, len, false, flg, err_out);
	}
	return emit_json_string_unchecked<true, true>(dst, src, len, false, flg, err_out);
}

template <::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
[[nodiscard]] inline constexpr char_type *emit_json_string_escaped_cold(
	char_type *dst, char_type const *src, ::std::size_t len, bool is_noesc, write_flag flg, errc &err_out) noexcept
{
	return emit_json_string_dispatch(dst, src, len, is_noesc, flg, err_out);
}

template <typename Config, bool ExactBounds = false>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
[[nodiscard]] inline constexpr typename Config::char_type *emit_json_ext_number_slow(
	typename Config::char_type *dst,
	::std::uint_least64_t tag,
	typename basic_val<Config>::payload_union const &uni,
	write_flag flg,
	errc &err_out) noexcept
{
	using char_type = typename Config::char_type;
	auto const *slab{static_cast<ext_num_slab<char_type> const *>(uni.ext)};
	ext_num_kind const ek{static_cast<ext_num_kind>(tag & ext_kind_mask)};
	switch (ek)
	{
#if defined(__SIZEOF_INT128__) && __SIZEOF_INT128__ == 16
	case ext_num_kind::u128:
		return emit_json_int_reserve<ExactBounds, char_type>(dst, slab->data.u128);
	case ext_num_kind::i128:
		return emit_json_int_reserve<ExactBounds, char_type>(dst, slab->data.i128);
#endif
	case ext_num_kind::f128:
		return emit_json_float<char_type, ::fast_io::software_float128, ExactBounds>(dst, slab->data.f128, flg, err_out);
	case ext_num_kind::dec32:
		return emit_json_float<char_type, ::fast_io::decimal32_bid, ExactBounds>(dst, slab->data.d32, flg, err_out);
	case ext_num_kind::dec64:
		return emit_json_float<char_type, ::fast_io::decimal64_bid, ExactBounds>(dst, slab->data.d64, flg, err_out);
	case ext_num_kind::dec128:
		return emit_json_float<char_type, ::fast_io::decimal128_bid, ExactBounds>(dst, slab->data.d128, flg, err_out);
	case ext_num_kind::bigint:
		copy_elems(dst, slab->data.slice.ptr, slab->data.slice.len);
		return dst + slab->data.slice.len;
	default:
		err_out = errc::invalid_value_type;
		return dst;
	}
}

template <typename Config, bool ExactBounds = false>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr typename Config::char_type *emit_json_number_unchecked(
	typename Config::char_type *dst,
	::std::uint_least64_t tag,
	typename basic_val<Config>::payload_union const &uni,
	write_flag flg,
	errc &err_out) noexcept
{
	using char_type = typename Config::char_type;
	using sint_type = typename Config::sint_type;
	using uint_type = typename Config::uint_type;
	using real_type = typename Config::real_type;

	subtype const st{static_cast<subtype>(tag & subtype_mask)};
	switch (st)
	{
	case subtype::uint:
		if constexpr (sizeof(uint_type) == 8u)
		{
			if ((uni.u >> 32u) == 0u) [[likely]]
			{
				return emit_json_int_reserve<ExactBounds, char_type>(
					dst, static_cast<::std::uint_least32_t>(uni.u));
			}
		}
		return emit_json_int_reserve<ExactBounds, char_type>(dst, uni.u);
	case subtype::sint:
		if constexpr (sizeof(sint_type) == 8u && ::std::signed_integral<sint_type>)
		{
			bool const is_neg{uni.i < 0};
			::std::uint_least64_t const mag{
				is_neg ? (0ULL - static_cast<::std::uint_least64_t>(uni.i))
					   : static_cast<::std::uint_least64_t>(uni.i)};
			if constexpr (!ExactBounds)
			{
				*dst = static_cast<char_type>(u8'-');
				dst += static_cast<unsigned>(is_neg);
			}
			else if (is_neg)
			{
				*dst++ = static_cast<char_type>(u8'-');
			}
			if ((mag >> 32u) == 0u) [[likely]]
			{
				return emit_json_int_reserve<ExactBounds, char_type>(
					dst, static_cast<::std::uint_least32_t>(mag));
			}
			return emit_json_int_reserve<ExactBounds, char_type>(dst, mag);
		}
		return emit_json_int_reserve<ExactBounds, char_type>(dst, uni.i);
	case subtype::real:
		return emit_json_float<char_type, real_type, ExactBounds>(dst, uni.r, flg, err_out);
	case subtype::ext_num:
		return emit_json_ext_number_slow<Config, ExactBounds>(dst, tag, uni, flg, err_out);
	default:
		err_out = errc::invalid_value_type;
		return dst;
	}
}

template <typename Config, bool ExactBounds = false>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr typename Config::char_type *emit_json_number_default_fast(
	typename Config::char_type *dst,
	::std::uint_least64_t tag,
	typename basic_val<Config>::payload_union const &uni,
	errc &err_out) noexcept
{
	using char_type = typename Config::char_type;
	using sint_type = typename Config::sint_type;
	using uint_type = typename Config::uint_type;
	using real_type = typename Config::real_type;

	subtype const st{static_cast<subtype>(tag & subtype_mask)};
	if (st == subtype::uint) [[likely]]
	{
		if constexpr (sizeof(uint_type) == 8u)
		{
			if ((uni.u >> 32u) == 0u) [[likely]]
			{
				return emit_json_int_reserve<ExactBounds, char_type>(
					dst, static_cast<::std::uint_least32_t>(uni.u));
			}
		}
		return emit_json_int_reserve<ExactBounds, char_type>(dst, uni.u);
	}
	if (st == subtype::sint)
	{
		if constexpr (sizeof(sint_type) == 8u && ::std::signed_integral<sint_type>)
		{
			bool const is_neg{uni.i < 0};
			::std::uint_least64_t const mag{
				is_neg ? (0ULL - static_cast<::std::uint_least64_t>(uni.i))
					   : static_cast<::std::uint_least64_t>(uni.i)};
			if constexpr (!ExactBounds)
			{
				*dst = static_cast<char_type>(u8'-');
				dst += static_cast<unsigned>(is_neg);
			}
			else if (is_neg)
			{
				*dst++ = static_cast<char_type>(u8'-');
			}
			if ((mag >> 32u) == 0u) [[likely]]
			{
				return emit_json_int_reserve<ExactBounds, char_type>(
					dst, static_cast<::std::uint_least32_t>(mag));
			}
			return emit_json_int_reserve<ExactBounds, char_type>(dst, mag);
		}
		return emit_json_int_reserve<ExactBounds, char_type>(dst, uni.i);
	}
	if (st == subtype::real)
	{
		return emit_json_real_default_fast<char_type, real_type, ExactBounds>(dst, uni.r, err_out);
	}
	errc local_err{errc::ok};
	char_type *const res{emit_json_ext_number_slow<Config, ExactBounds>(dst, tag, uni, write_flag::noflag, local_err)};
	if (local_err != errc::ok) [[unlikely]]
	{
		err_out = local_err;
		return nullptr;
	}
	return res;
}

template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type *emit_spaces_fast(char_type *dst, char_type ch, ::std::size_t count) noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			*dst++ = ch;
		}
		return dst;
	}
	else
	{
		if (count != 0u)
		{
			if constexpr (sizeof(char_type) == 1u)
			{
				if (count <= 16u && ch == static_cast<char_type>(u8' ')) [[likely]]
				{
					constexpr char spaces16[16]{
						' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
						' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};
					copy_noesc_fast(dst, reinterpret_cast<char_type const *>(spaces16), count);
					return dst + count;
				}
			}
			__builtin_memset(dst, static_cast<unsigned char>(ch), count);
			dst += count;
		}
		return dst;
	}
}

template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type *emit_newline_and_indent(
	char_type *dst, bool crlf, ::std::size_t leading_spaces, bool use_tabs, ::std::size_t indent_units) noexcept
{
	if (crlf)
	{
		*dst++ = static_cast<char_type>(u8'\r');
	}
	*dst++ = static_cast<char_type>(u8'\n');
	if (leading_spaces != 0u)
	{
		dst = emit_spaces_fast(dst, static_cast<char_type>(u8' '), leading_spaces);
	}
	if (indent_units != 0u)
	{
		dst = emit_spaces_fast(dst, static_cast<char_type>(use_tabs ? u8'\t' : u8' '), indent_units);
	}
	return dst;
}

/// @brief Computes conservative upper bound (in characters) for serializing an immutable `basic_val<Config>` subtree.
template <typename Config>
[[nodiscard]] inline constexpr ::std::size_t compute_imut_write_bound(
	basic_val<Config> const &root, write_options const &opts) noexcept
{
	using char_type = typename Config::char_type;
	write_flag const flg{opts.effective_flags()};
	bool const pretty{opts.is_pretty()};
	::std::size_t const per_level_indent{opts.effective_indent_width()};
	::std::size_t const lead{opts.leading_spaces};
	bool const esc_all{has_write_flag(flg, write_flag::escape_unicode | write_flag::escape_slashes)};

	basic_val<Config> const *const end{root.unsafe_next()};
	::std::size_t total{lead + 96u};
	::std::size_t max_possible_depth{64u};
	if (pretty)
	{
		// Count containers to bound maximum nesting indent cleanly
		::std::size_t ctn_cnt{};
		for (basic_val<Config> const *p{__builtin_addressof(root)}; p != end; ++p)
		{
			if (p->is_ctn())
			{
				++ctn_cnt;
			}
		}
		max_possible_depth = ctn_cnt < 256u ? (ctn_cnt + 1u) : 256u;
	}
	::std::size_t const line_overhead{pretty ? (2u + lead + max_possible_depth * per_level_indent + 4u) : 2u};

	for (basic_val<Config> const *p{__builtin_addressof(root)}; p != end; ++p)
	{
		::std::size_t item_sz{line_overhead};
		switch (p->get_type())
		{
		case type::null:
		case type::boolean:
			item_sz += 8u;
			break;
		case type::raw:
			// If `raw_subtree` is written with `leading_spaces` or pretty, raw bytes copy verbatim
			item_sz += p->raw_len() + 4u;
			break;
		case type::str:
			if (p->is_str_noesc() && !esc_all) [[likely]]
			{
				item_sz += p->raw_len() + 4u;
			}
			else
			{
				item_sz += p->raw_len() * 6u + 4u;
			}
			break;
		case type::num:
			if (p->get_subtype() == subtype::ext_num)
			{
				if (p->get_ext_kind() == ext_num_kind::bigint)
				{
					auto const *slab{static_cast<ext_num_slab<char_type> const *>(p->uni.ext)};
					item_sz += slab->data.slice.len + 4u;
				}
				else
				{
					item_sz += 128u;
				}
			}
			else if (p->get_subtype() == subtype::real)
			{
				item_sz += (sizeof(typename Config::real_type) <= 8u && extract_write_fp_fixed_prec(flg) == 0u) ? 32u : 128u;
			}
			else
			{
				item_sz += (sizeof(typename Config::uint_type) <= 8u && sizeof(typename Config::sint_type) <= 8u) ? 22u : 44u;
			}
			break;
		case type::arr:
		case type::obj:
			item_sz += 8u + line_overhead;
			break;
		default:
			item_sz += 8u;
			break;
		}
		total = ::fast_io::details::intrinsics::add_or_overflow_die(total, item_sz);
	}
	return total;
}

/// @brief $O(1)$ upper-bound reserve computation for an entire parsed `basic_doc<Config>`!
///        Eliminates the full-DOM pre-walk in `io::rprint`, `io::print`, `concat_fast_io`, and `write_to_string`.
template <typename Config>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t compute_imut_doc_write_bound(
	basic_doc<Config> const &d, write_options const &opts) noexcept
{
	if (!d.has_root()) [[unlikely]]
	{
		return 8u;
	}
	write_flag const flg{opts.effective_flags()};
	bool const esc_all{has_write_flag(flg, write_flag::escape_unicode | write_flag::escape_slashes)};
	::std::size_t const rbytes{d.read_size()};
	if (rbytes != 0u && !esc_all && extract_write_fp_fixed_prec(flg) == 0u) [[likely]]
	{
		::std::size_t const lead{opts.leading_spaces};
		::std::size_t const nvals{d.val_count()};
		::std::size_t const nctns{d.ctn_count()};
		bool const trail_comma{has_write_flag(flg, write_flag::trailing_commas)};
		::std::size_t total{lead + 96u + rbytes + d.write_extra() + (trail_comma ? nvals : 0u)};
		if (opts.is_pretty())
		{
			::std::size_t const mdepth{d.max_depth() != 0u ? d.max_depth() : 64u};
			::std::size_t const indent_w{opts.effective_indent_width()};
			::std::size_t const nl_lines{nvals + nctns + 2u};
			::std::size_t const per_line{2u + lead + mdepth * indent_w};
			if (nl_lines > (SIZE_MAX - total - nvals) / per_line) [[unlikely]]
			{
				::fast_io::fast_terminate();
			}
			total += nl_lines * per_line + nvals;
		}
		return total;
	}
	return compute_imut_write_bound(*d.root_ptr(), opts);
}

inline constexpr char pretty_spaces64_table[64]{
	' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
	' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
	' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
	' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '};

inline constexpr char pretty_tabs32_table[32]{
	'\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t',
	'\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t', '\t'};

template <typename Config>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#endif
[[nodiscard]] inline constexpr typename Config::char_type *emit_json_number_cold_dispatch(
	typename Config::char_type *dst,
	::std::uint_least64_t tag,
	typename basic_val<Config>::payload_union const &uni,
	write_flag flg,
	bool default_num_fmt,
	bool exact_bounds,
	errc &err_out) noexcept
{
	if (exact_bounds)
	{
		if (default_num_fmt) [[likely]]
		{
			return emit_json_number_default_fast<Config, true>(dst, tag, uni, err_out);
		}
		errc local_err{errc::ok};
		auto *const res{emit_json_number_unchecked<Config, true>(dst, tag, uni, flg, local_err)};
		if (local_err != errc::ok) [[unlikely]]
		{
			err_out = local_err;
			return nullptr;
		}
		return res;
	}
	errc local_err{errc::ok};
	auto *const res{emit_json_number_unchecked<Config, false>(dst, tag, uni, flg, local_err)};
	if (local_err != errc::ok) [[unlikely]]
	{
		err_out = local_err;
		return nullptr;
	}
	return res;
}

template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline char_type *
emit_pretty_indent_fast(char_type *dst, ::std::size_t const indent_bytes, bool const use_tabs, bool const safe_overstore32) noexcept
{
	if (indent_bytes == 0u)
	{
		return dst;
	}
	if (!use_tabs) [[likely]]
	{
		if (indent_bytes <= 32u) [[likely]]
		{
			if (safe_overstore32) [[likely]]
			{
				__builtin_memcpy(dst, pretty_spaces64_table, 32u);
			}
			else
			{
				copy_noesc_fast(dst, reinterpret_cast<char_type const *>(pretty_spaces64_table), indent_bytes);
			}
			return dst + indent_bytes;
		}
		if (indent_bytes <= 64u)
		{
			__builtin_memcpy(dst, pretty_spaces64_table, 32u);
			__builtin_memcpy(dst + indent_bytes - 32u, pretty_spaces64_table, 32u);
			return dst + indent_bytes;
		}
		__builtin_memset(dst, ' ', indent_bytes);
		return dst + indent_bytes;
	}
	if (indent_bytes <= 32u) [[likely]]
	{
		if (safe_overstore32) [[likely]]
		{
			__builtin_memcpy(dst, pretty_tabs32_table, 32u);
		}
		else
		{
			copy_noesc_fast(dst, reinterpret_cast<char_type const *>(pretty_tabs32_table), indent_bytes);
		}
		return dst + indent_bytes;
	}
	__builtin_memset(dst, '\t', indent_bytes);
	return dst + indent_bytes;
}

/// @brief Zero-lambda, parity-counted (`ctn_len = len << ctn_obj`), DSB-uOp-cache-resident flat Minify serializer!
///        Uses `safe_val_lim = root_end - 24` when `!AllowTailOverstore` so 99.95% of nodes run 100% branchless `+32B`
///        SIMD & single-copy Dragonbox while strictly guaranteeing zero overstore past the returned end pointer; when
///        `AllowTailOverstore` is true (owned `+96B`-padded string/tile buffers), 100% of nodes take the fast path!
template <bool AllStringsPadded32, typename Config, bool AllowTailOverstore = false, bool IsSlice = false>
	requires(sizeof(typename Config::char_type) == 1u)
[[nodiscard]] inline typename Config::char_type *write_imut_val_minify_fast(
	typename Config::char_type *dst,
	basic_val<Config> const &root,
	write_flag const flg,
	bool const nl_end,
	errc &err_out,
	typename Config::char_type const *const borrow_pad32_beg,
	typename Config::char_type const *const borrow_pad32_lim,
	[[maybe_unused]] unsigned const slice_ctn_obj = 0u,
	[[maybe_unused]] ::std::size_t const slice_items = 0u) noexcept
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;

	bool const default_num_fmt{
		!has_write_flag(flg, write_flag::allow_inf_and_nan | write_flag::inf_and_nan_as_null | write_flag::fp_to_float) &&
		extract_write_fp_fixed_prec(flg) == 0u};

	::std::size_t stack[1024];
	::std::size_t depth{};
	val_type const *val{__builtin_addressof(root)};
	[[maybe_unused]] val_type const *const root_end{IsSlice ? val : root.unsafe_next()};
	[[maybe_unused]] val_type const *const safe_val_lim{
		(AllowTailOverstore || IsSlice)
			? root_end
			: ((static_cast<::std::size_t>(root_end - val) > 24u) ? (root_end - 24u) : val)};
	unsigned ctn_obj{};
	::std::size_t ctn_len{};
	if constexpr (IsSlice)
	{
		ctn_obj = slice_ctn_obj;
		ctn_len = slice_items << slice_ctn_obj;
	}
	else
	{
		ctn_obj = static_cast<unsigned>(val->is_obj());
		ctn_len = val->raw_len() << ctn_obj;
		*dst++ = static_cast<char_type>(0x5Bu | (ctn_obj << 5u));
		++val;
	}

val_begin:
{
	::std::uint_least64_t const tag{val->tag};
	unsigned const low_b{static_cast<unsigned>(tag & 0xFFu)};
	if ((low_b & static_cast<unsigned>(type_mask | subtype_mask)) ==
		(static_cast<unsigned>(type::str) | static_cast<unsigned>(subtype::noesc))) [[likely]]
	{
		unsigned const is_key{ctn_obj & static_cast<unsigned>(~ctn_len) & 1u};
		::std::size_t const slen{static_cast<::std::size_t>(tag >> tag_len_shift)};
		char_type const *const s{val->uni.str};
		if constexpr (AllStringsPadded32)
		{
			if (AllowTailOverstore || val < safe_val_lim || slen >= 32u) [[likely]]
			{
				dst = emit_quoted_noesc_padded32_delim(dst, s, slen, is_key);
				goto val_end;
			}
		}
		else if ((AllowTailOverstore || val < safe_val_lim || slen >= 32u) &&
				 borrow_pad32_lim != nullptr && s >= borrow_pad32_beg && s <= borrow_pad32_lim) [[likely]]
		{
			dst = emit_quoted_noesc_padded32_delim(dst, s, slen, is_key);
			goto val_end;
		}
		dst[0] = static_cast<char_type>(u8'"');
		copy_noesc_fast(dst + 1, s, slen);
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
		::std::uint_least16_t const tail2{static_cast<::std::uint_least16_t>(is_key != 0u ? 0x3A22u : 0x2C22u)};
		__builtin_memcpy(dst + slen + 1u, __builtin_addressof(tail2), 2u);
#else
		dst[slen + 1u] = static_cast<char_type>(u8'"');
		dst[slen + 2u] = static_cast<char_type>(is_key != 0u ? u8':' : u8',');
#endif
		dst += slen + 3u;
		goto val_end;
	}
	unsigned const vt{low_b & static_cast<unsigned>(type_mask)};
	if (vt == static_cast<unsigned>(type::num))
	{
		char_type *next_dst;
		if (default_num_fmt && (AllowTailOverstore || val < safe_val_lim)) [[likely]]
		{
			next_dst = emit_json_number_default_fast<Config, false>(dst, tag, val->uni, err_out);
		}
		else
		{
			next_dst = emit_json_number_cold_dispatch<Config>(
				dst, tag, val->uni, flg, default_num_fmt, (!AllowTailOverstore && val >= safe_val_lim), err_out);
		}
		if (next_dst == nullptr) [[unlikely]]
		{
			return dst;
		}
		dst = next_dst;
		*dst++ = static_cast<char_type>(u8',');
		goto val_end;
	}
	if ((vt & 0x06u) == 0x06u)
	{
		unsigned const child_obj{static_cast<unsigned>(vt == static_cast<unsigned>(type::obj))};
		::std::size_t const child_raw_len{static_cast<::std::size_t>(tag >> tag_len_shift)};
		if (child_raw_len == 0u) [[unlikely]]
		{
			dst[0] = static_cast<char_type>(0x5Bu | (child_obj << 5u));
			dst[1] = static_cast<char_type>(0x5Du | (child_obj << 5u));
			dst[2] = static_cast<char_type>(u8',');
			dst += 3;
			goto val_end;
		}
		if (depth >= 1024u) [[unlikely]]
		{
			err_out = errc::depth_exceeded;
			return dst;
		}
		stack[depth++] = (ctn_len << 1u) | static_cast<::std::size_t>(ctn_obj);
		ctn_obj = child_obj;
		ctn_len = child_raw_len << child_obj;
		*dst++ = static_cast<char_type>(0x5Bu | (child_obj << 5u));
		++val;
		goto val_begin;
	}
	if (vt == static_cast<unsigned>(type::boolean))
	{
		bool const b{(low_b & static_cast<unsigned>(subtype_mask)) != 0u};
		if (AllowTailOverstore || val < safe_val_lim) [[likely]]
		{
			__builtin_memcpy(dst, b ? "true,   " : "false,  ", 8u);
			dst += 6u - static_cast<unsigned>(b);
		}
		else if (b)
		{
			__builtin_memcpy(dst, "true", 4u);
			dst[4] = static_cast<char_type>(u8',');
			dst += 5u;
		}
		else
		{
			__builtin_memcpy(dst, "fals", 4u);
			__builtin_memcpy(dst + 4, "e,", 2u);
			dst += 6u;
		}
		goto val_end;
	}
	if (vt == static_cast<unsigned>(type::null))
	{
		__builtin_memcpy(dst, "null", 4u);
		dst[4] = static_cast<char_type>(u8',');
		dst += 5u;
		goto val_end;
	}
	if (vt == static_cast<unsigned>(type::str))
	{
		unsigned const is_key{ctn_obj & static_cast<unsigned>(~ctn_len) & 1u};
		dst = emit_json_string_escaped_cold(
			dst, val->uni.str, static_cast<::std::size_t>(tag >> tag_len_shift), false, flg, err_out);
		if (err_out != errc::ok) [[unlikely]]
		{
			return dst;
		}
		*dst++ = static_cast<char_type>(is_key ? u8':' : u8',');
		goto val_end;
	}
	if (vt == static_cast<unsigned>(type::raw))
	{
		::std::size_t const rn{static_cast<::std::size_t>(tag >> tag_len_shift)};
		copy_noesc_fast(dst, val->uni.str, rn);
		dst += rn;
		*dst++ = static_cast<char_type>(u8',');
		goto val_end;
	}
	err_out = errc::invalid_value_type;
	return dst;
}

val_end:
	++val;
	if (--ctn_len == 0u) [[unlikely]]
	{
		goto ctn_end;
	}
	goto val_begin;

ctn_end:
	if constexpr (IsSlice)
	{
		if (depth == 0u) [[unlikely]]
		{
			return dst - 1;
		}
	}
	dst[-1] = static_cast<char_type>(0x5Du | (ctn_obj << 5u));
	if constexpr (!IsSlice)
	{
		if (depth == 0u) [[unlikely]]
		{
			if (nl_end)
			{
				*dst++ = static_cast<char_type>(u8'\n');
			}
			return dst;
		}
	}
	*dst++ = static_cast<char_type>(u8',');
	{
		::std::size_t const packed{stack[--depth]};
		ctn_obj = static_cast<unsigned>(packed & 1u);
		ctn_len = (packed >> 1u) - 1u;
		if (ctn_len != 0u) [[likely]]
		{
			goto val_begin;
		}
		goto ctn_end;
	}
}

/// @brief Zero-lambda, parity-counted, branchless-indent Pretty serializer (`LF`, `leading_spaces == 0`).
///        Guarantees strictly zero overstore past the returned end pointer when `!AllowTailOverstore`.
template <bool AllStringsPadded32, typename Config, bool AllowTailOverstore = false, bool IsSlice = false>
	requires(sizeof(typename Config::char_type) == 1u)
[[nodiscard]] inline typename Config::char_type *write_imut_val_pretty_fast(
	typename Config::char_type *dst,
	basic_val<Config> const &root,
	write_flag const flg,
	unsigned const indent_step,
	bool const use_tabs,
	bool const nl_end,
	errc &err_out,
	typename Config::char_type const *const borrow_pad32_beg,
	typename Config::char_type const *const borrow_pad32_lim,
	::std::size_t const base_level = 0u,
	[[maybe_unused]] unsigned const slice_ctn_obj = 0u,
	[[maybe_unused]] ::std::size_t const slice_items = 0u) noexcept
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;

	bool const default_num_fmt{
		!has_write_flag(flg, write_flag::allow_inf_and_nan | write_flag::inf_and_nan_as_null | write_flag::fp_to_float) &&
		extract_write_fp_fixed_prec(flg) == 0u};

	::std::size_t stack[1024];
	::std::size_t depth{};
	::std::size_t level{base_level + 1u};
	val_type const *val{__builtin_addressof(root)};
	[[maybe_unused]] val_type const *const root_end{IsSlice ? val : root.unsafe_next()};
	[[maybe_unused]] val_type const *const safe_val_lim{
		(AllowTailOverstore || IsSlice)
			? root_end
			: ((static_cast<::std::size_t>(root_end - val) > 24u) ? (root_end - 24u) : val)};
	unsigned ctn_obj{};
	::std::size_t ctn_len{};
	if constexpr (IsSlice)
	{
		ctn_obj = slice_ctn_obj;
		ctn_len = slice_items << slice_ctn_obj;
	}
	else
	{
		ctn_obj = static_cast<unsigned>(val->is_obj());
		ctn_len = val->raw_len() << ctn_obj;
		dst[0] = static_cast<char_type>(0x5Bu | (ctn_obj << 5u));
		dst[1] = static_cast<char_type>(u8'\n');
		dst += 2;
		++val;
	}

val_begin:
{
	::std::uint_least64_t const tag{val->tag};
	unsigned const low_b{static_cast<unsigned>(tag & 0xFFu)};
	unsigned const no_indent{ctn_obj & static_cast<unsigned>(ctn_len) & 1u};
	::std::size_t const cur_indent{no_indent ? 0u : (level * indent_step)};
	bool const safe_ov{AllowTailOverstore || (val < safe_val_lim)};
	if ((low_b & static_cast<unsigned>(type_mask | subtype_mask)) ==
		(static_cast<unsigned>(type::str) | static_cast<unsigned>(subtype::noesc))) [[likely]]
	{
		unsigned const is_key{ctn_obj & static_cast<unsigned>(~ctn_len) & 1u};
		dst = emit_pretty_indent_fast(dst, cur_indent, use_tabs, safe_ov);
		::std::size_t const slen{static_cast<::std::size_t>(tag >> tag_len_shift)};
		char_type const *const s{val->uni.str};
		if constexpr (AllStringsPadded32)
		{
			if (safe_ov || slen >= 32u) [[likely]]
			{
				dst = emit_quoted_noesc_padded32(dst, s, slen);
			}
			else
			{
				*dst++ = static_cast<char_type>(u8'"');
				copy_noesc_fast(dst, s, slen);
				dst += slen;
				*dst++ = static_cast<char_type>(u8'"');
			}
		}
		else if ((safe_ov || slen >= 32u) &&
				 borrow_pad32_lim != nullptr && s >= borrow_pad32_beg && s <= borrow_pad32_lim) [[likely]]
		{
			dst = emit_quoted_noesc_padded32(dst, s, slen);
		}
		else
		{
			*dst++ = static_cast<char_type>(u8'"');
			copy_noesc_fast(dst, s, slen);
			dst += slen;
			*dst++ = static_cast<char_type>(u8'"');
		}
		dst[0] = static_cast<char_type>(is_key ? u8':' : u8',');
		dst[1] = static_cast<char_type>(is_key ? u8' ' : u8'\n');
		dst += 2;
		goto val_end;
	}
	unsigned const vt{low_b & static_cast<unsigned>(type_mask)};
	if (vt == static_cast<unsigned>(type::num))
	{
		dst = emit_pretty_indent_fast(dst, cur_indent, use_tabs, safe_ov);
		char_type *next_dst;
		if (default_num_fmt && safe_ov) [[likely]]
		{
			next_dst = emit_json_number_default_fast<Config, false>(dst, tag, val->uni, err_out);
		}
		else
		{
			next_dst = emit_json_number_cold_dispatch<Config>(
				dst, tag, val->uni, flg, default_num_fmt, !safe_ov, err_out);
		}
		if (next_dst == nullptr) [[unlikely]]
		{
			return dst;
		}
		dst = next_dst;
		dst[0] = static_cast<char_type>(u8',');
		dst[1] = static_cast<char_type>(u8'\n');
		dst += 2;
		goto val_end;
	}
	if ((vt & 0x06u) == 0x06u)
	{
		unsigned const child_obj{static_cast<unsigned>(vt == static_cast<unsigned>(type::obj))};
		::std::size_t const child_raw_len{static_cast<::std::size_t>(tag >> tag_len_shift)};
		dst = emit_pretty_indent_fast(dst, cur_indent, use_tabs, safe_ov);
		if (child_raw_len == 0u) [[unlikely]]
		{
			dst[0] = static_cast<char_type>(0x5Bu | (child_obj << 5u));
			dst[1] = static_cast<char_type>(0x5Du | (child_obj << 5u));
			dst[2] = static_cast<char_type>(u8',');
			dst[3] = static_cast<char_type>(u8'\n');
			dst += 4;
			goto val_end;
		}
		if (depth >= 1024u) [[unlikely]]
		{
			err_out = errc::depth_exceeded;
			return dst;
		}
		stack[depth++] = (ctn_len << 1u) | static_cast<::std::size_t>(ctn_obj);
		ctn_obj = child_obj;
		ctn_len = child_raw_len << child_obj;
		++level;
		dst[0] = static_cast<char_type>(0x5Bu | (child_obj << 5u));
		dst[1] = static_cast<char_type>(u8'\n');
		dst += 2;
		++val;
		goto val_begin;
	}
	if (vt == static_cast<unsigned>(type::boolean))
	{
		dst = emit_pretty_indent_fast(dst, cur_indent, use_tabs, safe_ov);
		bool const b{(low_b & static_cast<unsigned>(subtype_mask)) != 0u};
		if (safe_ov) [[likely]]
		{
			__builtin_memcpy(dst, b ? "true,\n  " : "false,\n ", 8u);
			dst += 7u - static_cast<unsigned>(b);
		}
		else if (b)
		{
			__builtin_memcpy(dst, "true", 4u);
			__builtin_memcpy(dst + 4, ",\n", 2u);
			dst += 6u;
		}
		else
		{
			__builtin_memcpy(dst, "fals", 4u);
			__builtin_memcpy(dst + 3, "se,\n", 4u);
			dst += 7u;
		}
		goto val_end;
	}
	if (vt == static_cast<unsigned>(type::null))
	{
		dst = emit_pretty_indent_fast(dst, cur_indent, use_tabs, safe_ov);
		__builtin_memcpy(dst, "null", 4u);
		__builtin_memcpy(dst + 4, ",\n", 2u);
		dst += 6u;
		goto val_end;
	}
	if (vt == static_cast<unsigned>(type::str))
	{
		unsigned const is_key{ctn_obj & static_cast<unsigned>(~ctn_len) & 1u};
		dst = emit_pretty_indent_fast(dst, cur_indent, use_tabs, safe_ov);
		dst = emit_json_string_escaped_cold(
			dst, val->uni.str, static_cast<::std::size_t>(tag >> tag_len_shift), false, flg, err_out);
		if (err_out != errc::ok) [[unlikely]]
		{
			return dst;
		}
		dst[0] = static_cast<char_type>(is_key ? u8':' : u8',');
		dst[1] = static_cast<char_type>(is_key ? u8' ' : u8'\n');
		dst += 2;
		goto val_end;
	}
	if (vt == static_cast<unsigned>(type::raw))
	{
		dst = emit_pretty_indent_fast(dst, cur_indent, use_tabs, safe_ov);
		::std::size_t const rn{static_cast<::std::size_t>(tag >> tag_len_shift)};
		copy_noesc_fast(dst, val->uni.str, rn);
		dst += rn;
		dst[0] = static_cast<char_type>(u8',');
		dst[1] = static_cast<char_type>(u8'\n');
		dst += 2;
		goto val_end;
	}
	err_out = errc::invalid_value_type;
	return dst;
}

val_end:
	++val;
	if (--ctn_len == 0u) [[unlikely]]
	{
		goto ctn_end;
	}
	goto val_begin;

ctn_end:
	if constexpr (IsSlice)
	{
		if (depth == 0u) [[unlikely]]
		{
			return dst - 2;
		}
	}
	dst[-2] = static_cast<char_type>(u8'\n');
	--dst;
	--level;
	dst = emit_pretty_indent_fast(dst, level * indent_step, use_tabs, (AllowTailOverstore || IsSlice));
	*dst++ = static_cast<char_type>(0x5Du | (ctn_obj << 5u));
	if constexpr (!IsSlice)
	{
		if (depth == 0u) [[unlikely]]
		{
			goto doc_end;
		}
	}
	{
		::std::size_t const packed{stack[--depth]};
		ctn_obj = static_cast<unsigned>(packed & 1u);
		ctn_len = (packed >> 1u) - 1u;
		dst[0] = static_cast<char_type>(u8',');
		dst[1] = static_cast<char_type>(u8'\n');
		dst += 2;
		if (ctn_len != 0u) [[likely]]
		{
			goto val_begin;
		}
		goto ctn_end;
	}

doc_end:
#if defined(__GNUC__) || defined(__clang__)
	__attribute__((__unused__));
#endif
	if (nl_end)
	{
		*dst++ = static_cast<char_type>(u8'\n');
	}
	return dst;
}

/// @brief Iterative (zero-recursion!) high-speed serializer for flat `basic_val<Config>` directly into `dst`.
///        Keeps active container state `(cur_rem, cur_is_obj, cur_not_first)` in CPU registers and uses 16B/32B
///        branch-minimal SIMD string emission when `AllStringsPadded32` or `[borrow_pad32_beg, borrow_pad32_lim]` holds!
template <bool PrettyOrFormatted, bool AllStringsPadded32, typename Config, bool AllowTailOverstore = false>
[[nodiscard]] inline constexpr typename Config::char_type *write_imut_val_to_ptr_core(
	typename Config::char_type *dst,
	basic_val<Config> const &root,
	write_options const &opts,
	errc &err_out,
	typename Config::char_type const *const borrow_pad32_beg = nullptr,
	typename Config::char_type const *const borrow_pad32_lim = nullptr,
	::std::size_t const base_pretty_level = 0u) noexcept
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;

	write_flag const flg{opts.effective_flags()};
	bool const no_special_esc{!has_write_flag(flg, write_flag::escape_slashes | write_flag::escape_unicode)};
	bool const crlf{has_write_flag(flg, write_flag::crlf_newline)};
	bool const trail_comma{has_write_flag(flg, write_flag::trailing_commas)};
	bool const nl_end{has_write_flag(flg, write_flag::newline_at_end)};
	bool const pretty{opts.is_pretty()};
	bool const use_tabs{has_write_flag(flg, write_flag::pretty_tabs)};
	unsigned const indent_step{opts.effective_indent_width()};
	::std::size_t const lead{opts.leading_spaces};

	FAST_IO_IF_NOT_CONSTEVAL
	{
		if constexpr (sizeof(char_type) == 1u)
		{
			if (no_special_esc && root.is_ctn() && !root.empty()) [[likely]]
			{
				if constexpr (!PrettyOrFormatted)
				{
					return write_imut_val_minify_fast<AllStringsPadded32, Config, AllowTailOverstore>(
						dst, root, flg, false, err_out, borrow_pad32_beg, borrow_pad32_lim);
				}
				else
				{
					if (!pretty && lead == 0u && !crlf && !trail_comma)
					{
						return write_imut_val_minify_fast<AllStringsPadded32, Config, AllowTailOverstore>(
							dst, root, flg, nl_end, err_out, borrow_pad32_beg, borrow_pad32_lim);
					}
					if (pretty && lead == 0u && !crlf && !trail_comma) [[likely]]
					{
						return write_imut_val_pretty_fast<AllStringsPadded32, Config, AllowTailOverstore>(
							dst, root, flg, indent_step, use_tabs, nl_end, err_out, borrow_pad32_beg, borrow_pad32_lim,
							base_pretty_level);
					}
				}
			}
		}
	}

	if constexpr (PrettyOrFormatted)
	{
		if (lead != 0u && base_pretty_level == 0u)
		{
			dst = emit_spaces_fast(dst, static_cast<char_type>(u8' '), lead);
		}
	}

	auto emit_noesc_quoted = [&](char_type const *s, ::std::size_t slen) constexpr noexcept {
		if constexpr (AllStringsPadded32)
		{
			if (AllowTailOverstore || slen >= 32u)
			{
				dst = emit_quoted_noesc_padded32(dst, s, slen);
				return;
			}
		}
		else if ((AllowTailOverstore || slen >= 32u) &&
				 borrow_pad32_lim != nullptr && s >= borrow_pad32_beg && s <= borrow_pad32_lim)
		{
			dst = emit_quoted_noesc_padded32(dst, s, slen);
			return;
		}
		*dst++ = static_cast<char_type>(u8'"');
		copy_noesc_fast(dst, s, slen);
		dst += slen;
		*dst++ = static_cast<char_type>(u8'"');
	};

	::std::size_t stack[1024]; // Packed parent frame: `(rem_items << 2u) | (not_first << 1u) | is_obj`
	::std::size_t depth{};
	val_type const *p{__builtin_addressof(root)};

	auto emit_leaf = [&](val_type const &v) constexpr noexcept -> bool {
		switch (v.get_type())
		{
		case type::null:
			dst[0] = static_cast<char_type>(u8'n');
			dst[1] = static_cast<char_type>(u8'u');
			dst[2] = static_cast<char_type>(u8'l');
			dst[3] = static_cast<char_type>(u8'l');
			dst += 4;
			return true;
		case type::boolean:
			if (v.is_true())
			{
				dst[0] = static_cast<char_type>(u8't');
				dst[1] = static_cast<char_type>(u8'r');
				dst[2] = static_cast<char_type>(u8'u');
				dst[3] = static_cast<char_type>(u8'e');
				dst += 4;
			}
			else
			{
				dst[0] = static_cast<char_type>(u8'f');
				dst[1] = static_cast<char_type>(u8'a');
				dst[2] = static_cast<char_type>(u8'l');
				dst[3] = static_cast<char_type>(u8's');
				dst[4] = static_cast<char_type>(u8'e');
				dst += 5;
			}
			return true;
		case type::str:
			if (no_special_esc && v.is_str_noesc()) [[likely]]
			{
				emit_noesc_quoted(v.uni.str, v.raw_len());
				return true;
			}
			dst = emit_json_string_dispatch(dst, v.uni.str, v.raw_len(), v.is_str_noesc(), flg, err_out);
			return err_out == errc::ok;
		case type::raw:
		{
			::std::size_t const rn{v.raw_len()};
			copy_noesc_fast(dst, v.uni.str, rn);
			dst += rn;
			return true;
		}
		case type::num:
			dst = emit_json_number_unchecked<Config, (!AllowTailOverstore)>(dst, v.tag, v.uni, flg, err_out);
			return err_out == errc::ok;
		default:
			err_out = errc::invalid_value_type;
			return false;
		}
	};

	if (!p->is_ctn())
	{
		if (!emit_leaf(*p)) [[unlikely]]
		{
			return dst;
		}
	}
	else
	{
		bool cur_is_obj{p->is_obj()};
		::std::size_t cur_rem{p->raw_len()};
		*dst++ = static_cast<char_type>(cur_is_obj ? u8'{' : u8'[');
		if (cur_rem == 0u)
		{
			*dst++ = static_cast<char_type>(cur_is_obj ? u8'}' : u8']');
		}
		else
		{
			bool cur_not_first{false};
			depth = 1u;
			++p;
			for (;;)
			{
				if (cur_rem == 0u)
				{
					char_type const close_ch{static_cast<char_type>(cur_is_obj ? u8'}' : u8']')};
					--depth;
					if constexpr (PrettyOrFormatted)
					{
						if (trail_comma)
						{
							*dst++ = static_cast<char_type>(u8',');
						}
						if (pretty)
						{
							dst = emit_newline_and_indent(dst, crlf, lead, use_tabs, (base_pretty_level + depth) * indent_step);
						}
					}
					*dst++ = close_ch;
					if (depth == 0u)
					{
						break;
					}
					::std::size_t const packed{stack[depth - 1u]};
					cur_rem = packed >> 2u;
					cur_not_first = ((packed >> 1u) & 1u) != 0u;
					cur_is_obj = (packed & 1u) != 0u;
					continue;
				}

				if (cur_not_first)
				{
					*dst++ = static_cast<char_type>(u8',');
				}
				cur_not_first = true;
				--cur_rem;

				if constexpr (PrettyOrFormatted)
				{
					if (pretty)
					{
						dst = emit_newline_and_indent(dst, crlf, lead, use_tabs, (base_pretty_level + depth) * indent_step);
					}
				}

				if (cur_is_obj)
				{
					if (no_special_esc && p->is_str_noesc()) [[likely]]
					{
						emit_noesc_quoted(p->uni.str, p->raw_len());
					}
					else
					{
						dst = emit_json_string_dispatch(dst, p->uni.str, p->raw_len(), p->is_str_noesc(), flg, err_out);
						if (err_out != errc::ok) [[unlikely]]
						{
							return dst;
						}
					}
					++p;
					*dst++ = static_cast<char_type>(u8':');
					if constexpr (PrettyOrFormatted)
					{
						if (pretty)
						{
							*dst++ = static_cast<char_type>(u8' ');
						}
					}
				}

				if (p->is_ctn())
				{
					bool const child_obj{p->is_obj()};
					::std::size_t const child_n{p->raw_len()};
					*dst++ = static_cast<char_type>(child_obj ? u8'{' : u8'[');
					++p;
					if (child_n == 0u)
					{
						*dst++ = static_cast<char_type>(child_obj ? u8'}' : u8']');
					}
					else
					{
						if (depth >= 1024u) [[unlikely]]
						{
							err_out = errc::depth_exceeded;
							return dst;
						}
						stack[depth - 1u] = (cur_rem << 2u) |
											(static_cast<::std::size_t>(cur_not_first) << 1u) |
											static_cast<::std::size_t>(cur_is_obj);
						++depth;
						cur_rem = child_n;
						cur_is_obj = child_obj;
						cur_not_first = false;
					}
				}
				else
				{
					if (!emit_leaf(*p)) [[unlikely]]
					{
						return dst;
					}
					++p;
				}
			}
		}
	}

	if constexpr (PrettyOrFormatted)
	{
		if (nl_end)
		{
			if (crlf)
			{
				*dst++ = static_cast<char_type>(u8'\r');
			}
			*dst++ = static_cast<char_type>(u8'\n');
		}
	}
	return dst;
}

template <typename Config, bool AllowTailOverstore = false>
[[nodiscard]] inline constexpr typename Config::char_type *write_imut_val_to_ptr(
	typename Config::char_type *dst,
	basic_val<Config> const &root,
	write_options const &opts,
	errc &err_out) noexcept
{
	write_flag const flg{opts.effective_flags()};
	bool const formatted{opts.is_pretty() || opts.leading_spaces != 0u ||
						 has_write_flag(flg, write_flag::trailing_commas | write_flag::newline_at_end | write_flag::crlf_newline)};
	if (!formatted) [[likely]]
	{
		return write_imut_val_to_ptr_core<false, false, Config, AllowTailOverstore>(dst, root, opts, err_out);
	}
	return write_imut_val_to_ptr_core<true, false, Config, AllowTailOverstore>(dst, root, opts, err_out);
}

template <typename Config, bool AllowTailOverstore = false>
[[nodiscard]] inline constexpr typename Config::char_type *write_imut_doc_to_ptr(
	typename Config::char_type *dst,
	basic_doc<Config> const &d,
	write_options const &opts,
	errc &err_out) noexcept
{
	auto const *rp{d.root_ptr()};
	if (rp == nullptr) [[unlikely]]
	{
		err_out = errc::empty_content;
		return dst;
	}
	write_flag const flg{opts.effective_flags()};
	bool const formatted{opts.is_pretty() || opts.leading_spaces != 0u ||
						 has_write_flag(flg, write_flag::trailing_commas | write_flag::newline_at_end | write_flag::crlf_newline)};
	if (d.strings_padded32())
	{
		if (!formatted) [[likely]]
		{
			return write_imut_val_to_ptr_core<false, true, Config, AllowTailOverstore>(dst, *rp, opts, err_out);
		}
		return write_imut_val_to_ptr_core<true, true, Config, AllowTailOverstore>(dst, *rp, opts, err_out);
	}
	if (!formatted) [[likely]]
	{
		return write_imut_val_to_ptr_core<false, false, Config, AllowTailOverstore>(
			dst, *rp, opts, err_out, d.borrow_pad32_begin(), d.borrow_pad32_limit());
	}
	return write_imut_val_to_ptr_core<true, false, Config, AllowTailOverstore>(
		dst, *rp, opts, err_out, d.borrow_pad32_begin(), d.borrow_pad32_limit());
}

template <typename Char>
struct stream_window_state
{
	Char *wb;
	Char *d;
	Char *we;
	bool ok;
};

/// @brief Zero-allocation windowed streaming Minify serializer for both tight fixed regions (`rprint` when `cap < bound`)
///        and reusable buffered output streams (`obuf_file`, `c_file_unlocked`, `pprint`, `> 16 MiB` giant files).
///        Keeps `win_beg`, `win_end`, and `dst` in pure SSA registers (never address-taken in the hot loop) to avoid C++ `char*` TBAA spills!
template <bool AllStringsPadded32, typename Config, typename FlushFn>
	requires(sizeof(typename Config::char_type) == 1u)
[[nodiscard]] inline bool stream_imut_val_minify_fast(
	typename Config::char_type *&win_beg_io,
	typename Config::char_type *&win_end_io,
	typename Config::char_type *&dst_io,
	basic_val<Config> const &root,
	write_flag const flg,
	bool const nl_end,
	errc &err_out,
	typename Config::char_type const *const borrow_pad32_beg,
	typename Config::char_type const *const borrow_pad32_lim,
	bool const exact_last24_guard,
	FlushFn &flush_fn) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;

	char_type *win_beg{win_beg_io};
	char_type *win_end{win_end_io};
	char_type *dst{dst_io};

	auto call_flush = [&flush_fn](char_type *wb_v, char_type *d_v, char_type *we_v, ::std::size_t keep_tail) FAST_IO_HERBCEPTIONS_THROWS -> stream_window_state<char_type> {
		bool const ok_v{flush_fn(wb_v, d_v, we_v, keep_tail)};
		return {wb_v, d_v, we_v, ok_v};
	};

	bool const default_num_fmt{
		!has_write_flag(flg, write_flag::allow_inf_and_nan | write_flag::inf_and_nan_as_null | write_flag::fp_to_float) &&
		extract_write_fp_fixed_prec(flg) == 0u};

	::std::size_t stack[1024];
	::std::size_t depth{};
	val_type const *val{__builtin_addressof(root)};
	val_type const *const root_end{root.unsafe_next()};
	val_type const *const safe_val_lim{
		!exact_last24_guard
			? root_end
			: ((static_cast<::std::size_t>(root_end - val) > 24u) ? (root_end - 24u) : val)};

	if (static_cast<::std::size_t>(win_end - dst) < 160u) [[unlikely]]
	{
		auto const st{call_flush(win_beg, dst, win_end, 0u)};
		win_beg = st.wb;
		dst = st.d;
		win_end = st.we;
		if (!st.ok) [[unlikely]]
		{
			win_beg_io = win_beg;
			win_end_io = win_end;
			dst_io = dst;
			return false;
		}
	}
	unsigned ctn_obj{static_cast<unsigned>(val->is_obj())};
	::std::size_t ctn_len{val->raw_len() << ctn_obj};
	*dst++ = static_cast<char_type>(0x5Bu | (ctn_obj << 5u));
	++val;

val_begin:
	if (static_cast<::std::size_t>(win_end - dst) < 160u) [[unlikely]]
	{
		auto const st{call_flush(win_beg, dst, win_end, 0u)};
		win_beg = st.wb;
		dst = st.d;
		win_end = st.we;
		if (!st.ok) [[unlikely]]
		{
			win_beg_io = win_beg;
			win_end_io = win_end;
			dst_io = dst;
			return false;
		}
	}
	{
		::std::uint_least64_t const tag{val->tag};
		unsigned const low_b{static_cast<unsigned>(tag & 0xFFu)};
		bool const safe_ov{val < safe_val_lim};
		if ((low_b & static_cast<unsigned>(type_mask | subtype_mask)) ==
			(static_cast<unsigned>(type::str) | static_cast<unsigned>(subtype::noesc))) [[likely]]
		{
			unsigned const is_key{ctn_obj & static_cast<unsigned>(~ctn_len) & 1u};
			::std::size_t const slen{static_cast<::std::size_t>(tag >> tag_len_shift)};
			char_type const *const s{val->uni.str};
			if (static_cast<::std::size_t>(win_end - dst) >= slen + 36u) [[likely]]
			{
				if constexpr (AllStringsPadded32)
				{
					if (safe_ov || slen >= 32u) [[likely]]
					{
						dst = emit_quoted_noesc_padded32_delim(dst, s, slen, is_key);
						goto val_end;
					}
				}
				else if ((safe_ov || slen >= 32u) &&
						 borrow_pad32_lim != nullptr && s >= borrow_pad32_beg && s <= borrow_pad32_lim) [[likely]]
				{
					dst = emit_quoted_noesc_padded32_delim(dst, s, slen, is_key);
					goto val_end;
				}
				dst[0] = static_cast<char_type>(u8'"');
				copy_noesc_fast(dst + 1, s, slen);
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
				::std::uint_least16_t const tail2{static_cast<::std::uint_least16_t>(is_key != 0u ? 0x3A22u : 0x2C22u)};
				__builtin_memcpy(dst + slen + 1u, __builtin_addressof(tail2), 2u);
#else
				dst[slen + 1u] = static_cast<char_type>(u8'"');
				dst[slen + 2u] = static_cast<char_type>(is_key != 0u ? u8':' : u8',');
#endif
				dst += slen + 3u;
				goto val_end;
			}
			{
				auto const st{call_flush(win_beg, dst, win_end, 0u)};
				win_beg = st.wb;
				dst = st.d;
				win_end = st.we;
				if (!st.ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
			}
			*dst++ = static_cast<char_type>(u8'"');
			char_type const *sp{s};
			::std::size_t rem{slen};
			while (rem != 0u)
			{
				::std::size_t const cap_here{
					static_cast<::std::size_t>(win_end - dst) > 8u ? (static_cast<::std::size_t>(win_end - dst) - 8u) : 0u};
				if (cap_here == 0u)
				{
					auto const st{call_flush(win_beg, dst, win_end, 0u)};
					win_beg = st.wb;
					dst = st.d;
					win_end = st.we;
					if (!st.ok) [[unlikely]]
					{
						win_beg_io = win_beg;
						win_end_io = win_end;
						dst_io = dst;
						return false;
					}
					continue;
				}
				::std::size_t const take{rem < cap_here ? rem : cap_here};
				copy_noesc_fast(dst, sp, take);
				dst += take;
				sp += take;
				rem -= take;
				if (rem != 0u)
				{
					auto const st{call_flush(win_beg, dst, win_end, 0u)};
					win_beg = st.wb;
					dst = st.d;
					win_end = st.we;
					if (!st.ok) [[unlikely]]
					{
						win_beg_io = win_beg;
						win_end_io = win_end;
						dst_io = dst;
						return false;
					}
				}
			}
			dst[0] = static_cast<char_type>(u8'"');
			dst[1] = static_cast<char_type>(is_key != 0u ? u8':' : u8',');
			dst += 2;
			goto val_end;
		}
		unsigned const vt{low_b & static_cast<unsigned>(type_mask)};
		if (vt == static_cast<unsigned>(type::num))
		{
			char_type *next_dst;
			if (default_num_fmt && safe_ov) [[likely]]
			{
				next_dst = emit_json_number_default_fast<Config, false>(dst, tag, val->uni, err_out);
			}
			else
			{
				if (val->get_subtype() == subtype::ext_num && val->get_ext_kind() == ext_num_kind::bigint)
				{
					auto const *slab{static_cast<ext_num_slab<char_type> const *>(val->uni.ext)};
					::std::size_t rem{slab->data.slice.len};
					char_type const *sp{slab->data.slice.ptr};
					while (rem != 0u)
					{
						::std::size_t const cap_here{
							static_cast<::std::size_t>(win_end - dst) > 8u ? (static_cast<::std::size_t>(win_end - dst) - 8u) : 0u};
						if (cap_here == 0u)
						{
							auto const st{call_flush(win_beg, dst, win_end, 0u)};
							win_beg = st.wb;
							dst = st.d;
							win_end = st.we;
							if (!st.ok) [[unlikely]]
							{
								win_beg_io = win_beg;
								win_end_io = win_end;
								dst_io = dst;
								return false;
							}
							continue;
						}
						::std::size_t const take{rem < cap_here ? rem : cap_here};
						copy_noesc_fast(dst, sp, take);
						dst += take;
						sp += take;
						rem -= take;
					}
					*dst++ = static_cast<char_type>(u8',');
					goto val_end;
				}
				next_dst = emit_json_number_cold_dispatch<Config>(
					dst, tag, val->uni, flg, default_num_fmt, !safe_ov, err_out);
			}
			if (next_dst == nullptr) [[unlikely]]
			{
				win_beg_io = win_beg;
				win_end_io = win_end;
				dst_io = dst;
				return false;
			}
			dst = next_dst;
			*dst++ = static_cast<char_type>(u8',');
			goto val_end;
		}
		if ((vt & 0x06u) == 0x06u)
		{
			unsigned const child_obj{static_cast<unsigned>(vt == static_cast<unsigned>(type::obj))};
			::std::size_t const child_raw_len{static_cast<::std::size_t>(tag >> tag_len_shift)};
			if (child_raw_len == 0u) [[unlikely]]
			{
				dst[0] = static_cast<char_type>(0x5Bu | (child_obj << 5u));
				dst[1] = static_cast<char_type>(0x5Du | (child_obj << 5u));
				dst[2] = static_cast<char_type>(u8',');
				dst += 3;
				goto val_end;
			}
			if (depth >= 1024u) [[unlikely]]
			{
				err_out = errc::depth_exceeded;
				win_beg_io = win_beg;
				win_end_io = win_end;
				dst_io = dst;
				return false;
			}
			stack[depth++] = (ctn_len << 1u) | static_cast<::std::size_t>(ctn_obj);
			ctn_obj = child_obj;
			ctn_len = child_raw_len << child_obj;
			*dst++ = static_cast<char_type>(0x5Bu | (child_obj << 5u));
			++val;
			goto val_begin;
		}
		if (vt == static_cast<unsigned>(type::boolean))
		{
			bool const b{(low_b & static_cast<unsigned>(subtype_mask)) != 0u};
			if (safe_ov) [[likely]]
			{
				__builtin_memcpy(dst, b ? "true,   " : "false,  ", 8u);
				dst += 6u - static_cast<unsigned>(b);
			}
			else if (b)
			{
				__builtin_memcpy(dst, "true,", 5u);
				dst += 5u;
			}
			else
			{
				__builtin_memcpy(dst, "false,", 6u);
				dst += 6u;
			}
			goto val_end;
		}
		if (vt == static_cast<unsigned>(type::null))
		{
			__builtin_memcpy(dst, "null,", 5u);
			dst += 5u;
			goto val_end;
		}
		if (vt == static_cast<unsigned>(type::str))
		{
			unsigned const is_key{ctn_obj & static_cast<unsigned>(~ctn_len) & 1u};
			::std::size_t const slen{static_cast<::std::size_t>(tag >> tag_len_shift)};
			if (slen <= (SIZE_MAX - 16u) / 6u &&
				static_cast<::std::size_t>(win_end - dst) >= slen * 6u + 8u) [[likely]]
			{
				dst = emit_json_string_escaped_cold(dst, val->uni.str, slen, false, flg, err_out);
				if (err_out != errc::ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
				*dst++ = static_cast<char_type>(is_key ? u8':' : u8',');
				goto val_end;
			}
			{
				auto const st{call_flush(win_beg, dst, win_end, 0u)};
				win_beg = st.wb;
				dst = st.d;
				win_end = st.we;
				if (!st.ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
			}
			*dst++ = static_cast<char_type>(u8'"');
			char_type const *sp{val->uni.str};
			::std::size_t rem{slen};
			while (rem != 0u)
			{
				::std::size_t const max_in{
					(static_cast<::std::size_t>(win_end - dst) > 32u)
						? ((static_cast<::std::size_t>(win_end - dst) - 32u) / 6u)
						: 0u};
				if (max_in < 4u)
				{
					auto const st{call_flush(win_beg, dst, win_end, 0u)};
					win_beg = st.wb;
					dst = st.d;
					win_end = st.we;
					if (!st.ok) [[unlikely]]
					{
						win_beg_io = win_beg;
						win_end_io = win_end;
						dst_io = dst;
						return false;
					}
					continue;
				}
				::std::size_t take{rem < max_in ? rem : max_in};
				if (take > 256u)
				{
					take = 256u;
				}
				if (take < rem)
				{
					while (take > 4u && (static_cast<unsigned char>(sp[take]) & 0xC0u) == 0x80u)
					{
						--take;
					}
				}
				char_type tmp_q[1632];
				char_type *const te{emit_json_string_escaped_cold(tmp_q, sp, take, false, flg, err_out)};
				if (err_out != errc::ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
				::std::size_t const body_n{static_cast<::std::size_t>((te - 1) - (tmp_q + 1))};
				if (body_n != 0u)
				{
					copy_noesc_fast(dst, tmp_q + 1, body_n);
					dst += body_n;
				}
				sp += take;
				rem -= take;
			}
			if (static_cast<::std::size_t>(win_end - dst) < 4u) [[unlikely]]
			{
				auto const st{call_flush(win_beg, dst, win_end, 0u)};
				win_beg = st.wb;
				dst = st.d;
				win_end = st.we;
				if (!st.ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
			}
			dst[0] = static_cast<char_type>(u8'"');
			dst[1] = static_cast<char_type>(is_key ? u8':' : u8',');
			dst += 2;
			goto val_end;
		}
		if (vt == static_cast<unsigned>(type::raw))
		{
			::std::size_t rem{static_cast<::std::size_t>(tag >> tag_len_shift)};
			char_type const *sp{val->uni.str};
			while (rem != 0u)
			{
				::std::size_t const cap_here{
					static_cast<::std::size_t>(win_end - dst) > 8u ? (static_cast<::std::size_t>(win_end - dst) - 8u) : 0u};
				if (cap_here == 0u)
				{
					auto const st{call_flush(win_beg, dst, win_end, 0u)};
					win_beg = st.wb;
					dst = st.d;
					win_end = st.we;
					if (!st.ok) [[unlikely]]
					{
						win_beg_io = win_beg;
						win_end_io = win_end;
						dst_io = dst;
						return false;
					}
					continue;
				}
				::std::size_t const take{rem < cap_here ? rem : cap_here};
				copy_noesc_fast(dst, sp, take);
				dst += take;
				sp += take;
				rem -= take;
			}
			*dst++ = static_cast<char_type>(u8',');
			goto val_end;
		}
		err_out = errc::invalid_value_type;
		win_beg_io = win_beg;
		win_end_io = win_end;
		dst_io = dst;
		return false;
	}

val_end:
	++val;
	if (--ctn_len == 0u) [[unlikely]]
	{
		goto ctn_end;
	}
	goto val_begin;

ctn_end:
	if (static_cast<::std::size_t>(win_end - dst) < 8u) [[unlikely]]
	{
		auto const st{call_flush(win_beg, dst, win_end, 1u)};
		win_beg = st.wb;
		dst = st.d;
		win_end = st.we;
		if (!st.ok) [[unlikely]]
		{
			win_beg_io = win_beg;
			win_end_io = win_end;
			dst_io = dst;
			return false;
		}
	}
	dst[-1] = static_cast<char_type>(0x5Du | (ctn_obj << 5u));
	if (depth == 0u) [[unlikely]]
	{
		if (nl_end)
		{
			*dst++ = static_cast<char_type>(u8'\n');
		}
		win_beg_io = win_beg;
		win_end_io = win_end;
		dst_io = dst;
		return true;
	}
	*dst++ = static_cast<char_type>(u8',');
	{
		::std::size_t const packed{stack[--depth]};
		ctn_obj = static_cast<unsigned>(packed & 1u);
		ctn_len = (packed >> 1u) - 1u;
		if (ctn_len != 0u) [[likely]]
		{
			goto val_begin;
		}
		goto ctn_end;
	}
}

/// @brief Zero-allocation windowed streaming Pretty serializer (`LF`, `leading_spaces == 0`).
///        Keeps `win_beg`, `win_end`, and `dst` in pure SSA registers and hoists `if (no_indent == 0u)`!
template <bool AllStringsPadded32, typename Config, typename FlushFn>
	requires(sizeof(typename Config::char_type) == 1u)
[[nodiscard]] inline bool stream_imut_val_pretty_fast(
	typename Config::char_type *&win_beg_io,
	typename Config::char_type *&win_end_io,
	typename Config::char_type *&dst_io,
	basic_val<Config> const &root,
	write_flag const flg,
	unsigned const indent_step,
	bool const use_tabs,
	bool const nl_end,
	errc &err_out,
	typename Config::char_type const *const borrow_pad32_beg,
	typename Config::char_type const *const borrow_pad32_lim,
	bool const exact_last24_guard,
	FlushFn &flush_fn) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;

	char_type *win_beg{win_beg_io};
	char_type *win_end{win_end_io};
	char_type *dst{dst_io};

	auto call_flush = [&flush_fn](char_type *wb_v, char_type *d_v, char_type *we_v, ::std::size_t keep_tail) FAST_IO_HERBCEPTIONS_THROWS -> stream_window_state<char_type> {
		bool const ok_v{flush_fn(wb_v, d_v, we_v, keep_tail)};
		return {wb_v, d_v, we_v, ok_v};
	};

	auto emit_indent_cold = [&flush_fn, use_tabs](char_type *wb_v, char_type *d_v, char_type *we_v, ::std::size_t ind_bytes) FAST_IO_HERBCEPTIONS_THROWS -> stream_window_state<char_type> {
		int const fill_ch{use_tabs ? '\t' : ' '};
		while (ind_bytes != 0u)
		{
			::std::size_t const avail_h{
				static_cast<::std::size_t>(we_v - d_v) > 96u ? (static_cast<::std::size_t>(we_v - d_v) - 96u) : 0u};
			if (avail_h == 0u)
			{
				if (!flush_fn(wb_v, d_v, we_v, 0u))
				{
					return {wb_v, d_v, we_v, false};
				}
				continue;
			}
			::std::size_t const take{ind_bytes < avail_h ? ind_bytes : avail_h};
			__builtin_memset(d_v, fill_ch, take);
			d_v += take;
			ind_bytes -= take;
		}
		return {wb_v, d_v, we_v, true};
	};

	bool const default_num_fmt{
		!has_write_flag(flg, write_flag::allow_inf_and_nan | write_flag::inf_and_nan_as_null | write_flag::fp_to_float) &&
		extract_write_fp_fixed_prec(flg) == 0u};

	::std::size_t stack[1024];
	::std::size_t depth{};
	::std::size_t level{1u};
	val_type const *val{__builtin_addressof(root)};
	val_type const *const root_end{root.unsafe_next()};
	val_type const *const safe_val_lim{
		!exact_last24_guard
			? root_end
			: ((static_cast<::std::size_t>(root_end - val) > 24u) ? (root_end - 24u) : val)};

	if (static_cast<::std::size_t>(win_end - dst) < 192u) [[unlikely]]
	{
		auto const st{call_flush(win_beg, dst, win_end, 0u)};
		win_beg = st.wb;
		dst = st.d;
		win_end = st.we;
		if (!st.ok) [[unlikely]]
		{
			win_beg_io = win_beg;
			win_end_io = win_end;
			dst_io = dst;
			return false;
		}
	}
	unsigned ctn_obj{static_cast<unsigned>(val->is_obj())};
	::std::size_t ctn_len{val->raw_len() << ctn_obj};
	dst[0] = static_cast<char_type>(0x5Bu | (ctn_obj << 5u));
	dst[1] = static_cast<char_type>(u8'\n');
	dst += 2;
	++val;

val_begin:
	if (static_cast<::std::size_t>(win_end - dst) < 192u) [[unlikely]]
	{
		auto const st{call_flush(win_beg, dst, win_end, 0u)};
		win_beg = st.wb;
		dst = st.d;
		win_end = st.we;
		if (!st.ok) [[unlikely]]
		{
			win_beg_io = win_beg;
			win_end_io = win_end;
			dst_io = dst;
			return false;
		}
	}
	{
		::std::uint_least64_t const tag{val->tag};
		unsigned const low_b{static_cast<unsigned>(tag & 0xFFu)};
		unsigned const no_indent{ctn_obj & static_cast<unsigned>(ctn_len) & 1u};
		bool const safe_ov{val < safe_val_lim};
		if (no_indent == 0u)
		{
			::std::size_t const cur_indent{level * indent_step};
			if (cur_indent <= 64u && static_cast<::std::size_t>(win_end - dst) >= cur_indent + 96u) [[likely]]
			{
				dst = emit_pretty_indent_fast(dst, cur_indent, use_tabs, safe_ov);
			}
			else
			{
				auto const st{emit_indent_cold(win_beg, dst, win_end, cur_indent)};
				win_beg = st.wb;
				dst = st.d;
				win_end = st.we;
				if (!st.ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
			}
		}
		if ((low_b & static_cast<unsigned>(type_mask | subtype_mask)) ==
			(static_cast<unsigned>(type::str) | static_cast<unsigned>(subtype::noesc))) [[likely]]
		{
			unsigned const is_key{ctn_obj & static_cast<unsigned>(~ctn_len) & 1u};
			::std::size_t const slen{static_cast<::std::size_t>(tag >> tag_len_shift)};
			char_type const *const s{val->uni.str};
			if (static_cast<::std::size_t>(win_end - dst) >= slen + 38u) [[likely]]
			{
				if constexpr (AllStringsPadded32)
				{
					if (safe_ov || slen >= 32u) [[likely]]
					{
						dst = emit_quoted_noesc_padded32(dst, s, slen);
					}
					else
					{
						*dst++ = static_cast<char_type>(u8'"');
						copy_noesc_fast(dst, s, slen);
						dst += slen;
						*dst++ = static_cast<char_type>(u8'"');
					}
				}
				else if ((safe_ov || slen >= 32u) &&
						 borrow_pad32_lim != nullptr && s >= borrow_pad32_beg && s <= borrow_pad32_lim) [[likely]]
				{
					dst = emit_quoted_noesc_padded32(dst, s, slen);
				}
				else
				{
					*dst++ = static_cast<char_type>(u8'"');
					copy_noesc_fast(dst, s, slen);
					dst += slen;
					*dst++ = static_cast<char_type>(u8'"');
				}
				dst[0] = static_cast<char_type>(is_key ? u8':' : u8',');
				dst[1] = static_cast<char_type>(is_key ? u8' ' : u8'\n');
				dst += 2;
				goto val_end;
			}
			{
				auto const st{call_flush(win_beg, dst, win_end, 0u)};
				win_beg = st.wb;
				dst = st.d;
				win_end = st.we;
				if (!st.ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
			}
			*dst++ = static_cast<char_type>(u8'"');
			char_type const *sp{s};
			::std::size_t rem{slen};
			while (rem != 0u)
			{
				::std::size_t const cap_here{
					static_cast<::std::size_t>(win_end - dst) > 8u ? (static_cast<::std::size_t>(win_end - dst) - 8u) : 0u};
				if (cap_here == 0u)
				{
					auto const st{call_flush(win_beg, dst, win_end, 0u)};
					win_beg = st.wb;
					dst = st.d;
					win_end = st.we;
					if (!st.ok) [[unlikely]]
					{
						win_beg_io = win_beg;
						win_end_io = win_end;
						dst_io = dst;
						return false;
					}
					continue;
				}
				::std::size_t const take{rem < cap_here ? rem : cap_here};
				copy_noesc_fast(dst, sp, take);
				dst += take;
				sp += take;
				rem -= take;
				if (rem != 0u)
				{
					auto const st{call_flush(win_beg, dst, win_end, 0u)};
					win_beg = st.wb;
					dst = st.d;
					win_end = st.we;
					if (!st.ok) [[unlikely]]
					{
						win_beg_io = win_beg;
						win_end_io = win_end;
						dst_io = dst;
						return false;
					}
				}
			}
			dst[0] = static_cast<char_type>(u8'"');
			dst[1] = static_cast<char_type>(is_key ? u8':' : u8',');
			dst[2] = static_cast<char_type>(is_key ? u8' ' : u8'\n');
			dst += 3;
			goto val_end;
		}
		unsigned const vt{low_b & static_cast<unsigned>(type_mask)};
		if (vt == static_cast<unsigned>(type::num))
		{
			char_type *next_dst;
			if (default_num_fmt && safe_ov) [[likely]]
			{
				next_dst = emit_json_number_default_fast<Config, false>(dst, tag, val->uni, err_out);
			}
			else
			{
				if (val->get_subtype() == subtype::ext_num && val->get_ext_kind() == ext_num_kind::bigint)
				{
					auto const *slab{static_cast<ext_num_slab<char_type> const *>(val->uni.ext)};
					::std::size_t rem{slab->data.slice.len};
					char_type const *sp{slab->data.slice.ptr};
					while (rem != 0u)
					{
						::std::size_t const cap_here{
							static_cast<::std::size_t>(win_end - dst) > 8u ? (static_cast<::std::size_t>(win_end - dst) - 8u) : 0u};
						if (cap_here == 0u)
						{
							auto const st{call_flush(win_beg, dst, win_end, 0u)};
							win_beg = st.wb;
							dst = st.d;
							win_end = st.we;
							if (!st.ok) [[unlikely]]
							{
								win_beg_io = win_beg;
								win_end_io = win_end;
								dst_io = dst;
								return false;
							}
							continue;
						}
						::std::size_t const take{rem < cap_here ? rem : cap_here};
						copy_noesc_fast(dst, sp, take);
						dst += take;
						sp += take;
						rem -= take;
					}
					dst[0] = static_cast<char_type>(u8',');
					dst[1] = static_cast<char_type>(u8'\n');
					dst += 2;
					goto val_end;
				}
				next_dst = emit_json_number_cold_dispatch<Config>(
					dst, tag, val->uni, flg, default_num_fmt, !safe_ov, err_out);
			}
			if (next_dst == nullptr) [[unlikely]]
			{
				win_beg_io = win_beg;
				win_end_io = win_end;
				dst_io = dst;
				return false;
			}
			dst = next_dst;
			dst[0] = static_cast<char_type>(u8',');
			dst[1] = static_cast<char_type>(u8'\n');
			dst += 2;
			goto val_end;
		}
		if ((vt & 0x06u) == 0x06u)
		{
			unsigned const child_obj{static_cast<unsigned>(vt == static_cast<unsigned>(type::obj))};
			::std::size_t const child_raw_len{static_cast<::std::size_t>(tag >> tag_len_shift)};
			if (child_raw_len == 0u) [[unlikely]]
			{
				dst[0] = static_cast<char_type>(0x5Bu | (child_obj << 5u));
				dst[1] = static_cast<char_type>(0x5Du | (child_obj << 5u));
				dst[2] = static_cast<char_type>(u8',');
				dst[3] = static_cast<char_type>(u8'\n');
				dst += 4;
				goto val_end;
			}
			if (depth >= 1024u) [[unlikely]]
			{
				err_out = errc::depth_exceeded;
				win_beg_io = win_beg;
				win_end_io = win_end;
				dst_io = dst;
				return false;
			}
			stack[depth++] = (ctn_len << 1u) | static_cast<::std::size_t>(ctn_obj);
			ctn_obj = child_obj;
			ctn_len = child_raw_len << child_obj;
			++level;
			dst[0] = static_cast<char_type>(0x5Bu | (child_obj << 5u));
			dst[1] = static_cast<char_type>(u8'\n');
			dst += 2;
			++val;
			goto val_begin;
		}
		if (vt == static_cast<unsigned>(type::boolean))
		{
			bool const b{(low_b & static_cast<unsigned>(subtype_mask)) != 0u};
			if (safe_ov) [[likely]]
			{
				__builtin_memcpy(dst, b ? "true,\n  " : "false,\n ", 8u);
				dst += 7u - static_cast<unsigned>(b);
			}
			else if (b)
			{
				__builtin_memcpy(dst, "true,\n", 6u);
				dst += 6u;
			}
			else
			{
				__builtin_memcpy(dst, "false,\n", 7u);
				dst += 7u;
			}
			goto val_end;
		}
		if (vt == static_cast<unsigned>(type::null))
		{
			__builtin_memcpy(dst, "null,\n", 6u);
			dst += 6u;
			goto val_end;
		}
		if (vt == static_cast<unsigned>(type::str))
		{
			unsigned const is_key{ctn_obj & static_cast<unsigned>(~ctn_len) & 1u};
			::std::size_t const slen{static_cast<::std::size_t>(tag >> tag_len_shift)};
			if (slen <= (SIZE_MAX - 16u) / 6u &&
				static_cast<::std::size_t>(win_end - dst) >= slen * 6u + 12u) [[likely]]
			{
				dst = emit_json_string_escaped_cold(dst, val->uni.str, slen, false, flg, err_out);
				if (err_out != errc::ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
				dst[0] = static_cast<char_type>(is_key ? u8':' : u8',');
				dst[1] = static_cast<char_type>(is_key ? u8' ' : u8'\n');
				dst += 2;
				goto val_end;
			}
			{
				auto const st{call_flush(win_beg, dst, win_end, 0u)};
				win_beg = st.wb;
				dst = st.d;
				win_end = st.we;
				if (!st.ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
			}
			*dst++ = static_cast<char_type>(u8'"');
			char_type const *sp{val->uni.str};
			::std::size_t rem{slen};
			while (rem != 0u)
			{
				::std::size_t const max_in{
					(static_cast<::std::size_t>(win_end - dst) > 32u)
						? ((static_cast<::std::size_t>(win_end - dst) - 32u) / 6u)
						: 0u};
				if (max_in < 4u)
				{
					auto const st{call_flush(win_beg, dst, win_end, 0u)};
					win_beg = st.wb;
					dst = st.d;
					win_end = st.we;
					if (!st.ok) [[unlikely]]
					{
						win_beg_io = win_beg;
						win_end_io = win_end;
						dst_io = dst;
						return false;
					}
					continue;
				}
				::std::size_t take{rem < max_in ? rem : max_in};
				if (take > 256u)
				{
					take = 256u;
				}
				if (take < rem)
				{
					while (take > 4u && (static_cast<unsigned char>(sp[take]) & 0xC0u) == 0x80u)
					{
						--take;
					}
				}
				char_type tmp_q[1632];
				char_type *const te{emit_json_string_escaped_cold(tmp_q, sp, take, false, flg, err_out)};
				if (err_out != errc::ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
				::std::size_t const body_n{static_cast<::std::size_t>((te - 1) - (tmp_q + 1))};
				if (body_n != 0u)
				{
					copy_noesc_fast(dst, tmp_q + 1, body_n);
					dst += body_n;
				}
				sp += take;
				rem -= take;
			}
			if (static_cast<::std::size_t>(win_end - dst) < 8u) [[unlikely]]
			{
				auto const st{call_flush(win_beg, dst, win_end, 0u)};
				win_beg = st.wb;
				dst = st.d;
				win_end = st.we;
				if (!st.ok) [[unlikely]]
				{
					win_beg_io = win_beg;
					win_end_io = win_end;
					dst_io = dst;
					return false;
				}
			}
			dst[0] = static_cast<char_type>(u8'"');
			dst[1] = static_cast<char_type>(is_key ? u8':' : u8',');
			dst[2] = static_cast<char_type>(is_key ? u8' ' : u8'\n');
			dst += 3;
			goto val_end;
		}
		if (vt == static_cast<unsigned>(type::raw))
		{
			::std::size_t rem{static_cast<::std::size_t>(tag >> tag_len_shift)};
			char_type const *sp{val->uni.str};
			while (rem != 0u)
			{
				::std::size_t const cap_here{
					static_cast<::std::size_t>(win_end - dst) > 8u ? (static_cast<::std::size_t>(win_end - dst) - 8u) : 0u};
				if (cap_here == 0u)
				{
					auto const st{call_flush(win_beg, dst, win_end, 0u)};
					win_beg = st.wb;
					dst = st.d;
					win_end = st.we;
					if (!st.ok) [[unlikely]]
					{
						win_beg_io = win_beg;
						win_end_io = win_end;
						dst_io = dst;
						return false;
					}
					continue;
				}
				::std::size_t const take{rem < cap_here ? rem : cap_here};
				copy_noesc_fast(dst, sp, take);
				dst += take;
				sp += take;
				rem -= take;
			}
			dst[0] = static_cast<char_type>(u8',');
			dst[1] = static_cast<char_type>(u8'\n');
			dst += 2;
			goto val_end;
		}
		err_out = errc::invalid_value_type;
		win_beg_io = win_beg;
		win_end_io = win_end;
		dst_io = dst;
		return false;
	}

val_end:
	++val;
	if (--ctn_len == 0u) [[unlikely]]
	{
		goto ctn_end;
	}
	goto val_begin;

ctn_end:
	dst[-2] = static_cast<char_type>(u8'\n');
	--dst;
	--level;
	if (level != 0u)
	{
		::std::size_t const close_indent{level * indent_step};
		if (close_indent <= 64u && static_cast<::std::size_t>(win_end - dst) >= close_indent + 96u) [[likely]]
		{
			dst = emit_pretty_indent_fast(dst, close_indent, use_tabs, false);
		}
		else
		{
			auto const st{emit_indent_cold(win_beg, dst, win_end, close_indent)};
			win_beg = st.wb;
			dst = st.d;
			win_end = st.we;
			if (!st.ok) [[unlikely]]
			{
				win_beg_io = win_beg;
				win_end_io = win_end;
				dst_io = dst;
				return false;
			}
		}
	}
	if (static_cast<::std::size_t>(win_end - dst) < 8u) [[unlikely]]
	{
		auto const st{call_flush(win_beg, dst, win_end, 0u)};
		win_beg = st.wb;
		dst = st.d;
		win_end = st.we;
		if (!st.ok) [[unlikely]]
		{
			win_beg_io = win_beg;
			win_end_io = win_end;
			dst_io = dst;
			return false;
		}
	}
	*dst++ = static_cast<char_type>(0x5Du | (ctn_obj << 5u));
	if (depth == 0u) [[unlikely]]
	{
		if (nl_end)
		{
			*dst++ = static_cast<char_type>(u8'\n');
		}
		win_beg_io = win_beg;
		win_end_io = win_end;
		dst_io = dst;
		return true;
	}
	{
		::std::size_t const packed{stack[--depth]};
		ctn_obj = static_cast<unsigned>(packed & 1u);
		ctn_len = (packed >> 1u) - 1u;
		dst[0] = static_cast<char_type>(u8',');
		dst[1] = static_cast<char_type>(u8'\n');
		dst += 2;
		if (ctn_len != 0u) [[likely]]
		{
			goto val_begin;
		}
		goto ctn_end;
	}
}

/// @brief Checks whether `opts` + `root` are eligible for the fast 1-byte streaming Minify/Pretty engines.
template <typename Config>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool can_use_fast_stream_imut_val(
	basic_val<Config> const &root, write_options const &opts) noexcept
{
	if constexpr (sizeof(typename Config::char_type) != 1u)
	{
		return false;
	}
	else
	{
		write_flag const flg{opts.effective_flags()};
		return opts.leading_spaces == 0u && root.is_ctn() && !root.empty() &&
			   !has_write_flag(flg, write_flag::escape_slashes | write_flag::escape_unicode |
										write_flag::crlf_newline | write_flag::trailing_commas);
	}
}

/// @brief Zero-`malloc` in-place tight-buffer serializer (`cap < bound`): writes 99.99% directly into `[buf, buf + cap - 192)`
///        and finishes the final `< 192` bytes through a 2 KiB stack buffer with strictly zero post-end overstore!
template <bool ClampOnOverflow, typename Config>
	requires(sizeof(typename Config::char_type) == 1u)
[[nodiscard]] inline ::std::size_t write_imut_val_to_tight_buffer_fast(
	typename Config::char_type *const buf,
	::std::size_t const cap,
	basic_val<Config> const &root,
	bool const all_pad32,
	typename Config::char_type const *const b_beg,
	typename Config::char_type const *const b_lim,
	write_options const &opts,
	errc &err_out,
	bool &overflowed_out) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	overflowed_out = false;
	char_type tail_stage[2048];
	bool in_direct{cap >= 512u};
	char_type *buf_cur{buf};
	char_type *const buf_end{buf + cap};
	char_type *win_beg{in_direct ? buf : tail_stage};
	char_type *win_end{in_direct ? buf_end : (tail_stage + sizeof(tail_stage))};
	char_type *dst{win_beg};

	auto flush_fn = [&](char_type *&wb, char_type *&d, char_type *&we, ::std::size_t keep_tail) noexcept -> bool {
		if (in_direct)
		{
			buf_cur = d - keep_tail;
			if (keep_tail != 0u)
			{
				__builtin_memcpy(tail_stage, buf_cur, keep_tail);
			}
			in_direct = false;
			wb = tail_stage;
			we = tail_stage + sizeof(tail_stage);
			d = tail_stage + keep_tail;
			return true;
		}
		::std::size_t const emit_n{static_cast<::std::size_t>((d - keep_tail) - tail_stage)};
		::std::size_t const rem_cap{static_cast<::std::size_t>(buf_end - buf_cur)};
		if (emit_n > rem_cap) [[unlikely]]
		{
			if constexpr (ClampOnOverflow)
			{
				if (rem_cap != 0u)
				{
					__builtin_memcpy(buf_cur, tail_stage, rem_cap);
					buf_cur += rem_cap;
				}
			}
			overflowed_out = true;
			return false;
		}
		if (emit_n != 0u)
		{
			__builtin_memcpy(buf_cur, tail_stage, emit_n);
			buf_cur += emit_n;
		}
		if (keep_tail != 0u)
		{
			char_type saved[2];
			__builtin_memcpy(saved, d - keep_tail, keep_tail);
			__builtin_memcpy(tail_stage, saved, keep_tail);
		}
		d = tail_stage + keep_tail;
		return true;
	};

	write_flag const flg{opts.effective_flags()};
	bool const nl_end{has_write_flag(flg, write_flag::newline_at_end)};
	bool ok{};
	if (!opts.is_pretty())
	{
		ok = all_pad32
				 ? stream_imut_val_minify_fast<true, Config>(
					   win_beg, win_end, dst, root, flg, nl_end, err_out, b_beg, b_lim, true, flush_fn)
				 : stream_imut_val_minify_fast<false, Config>(
					   win_beg, win_end, dst, root, flg, nl_end, err_out, b_beg, b_lim, true, flush_fn);
	}
	else
	{
		unsigned const indent_step{opts.effective_indent_width()};
		bool const use_tabs{has_write_flag(flg, write_flag::pretty_tabs)};
		ok = all_pad32
				 ? stream_imut_val_pretty_fast<true, Config>(
					   win_beg, win_end, dst, root, flg, indent_step, use_tabs, nl_end, err_out, b_beg, b_lim, true, flush_fn)
				 : stream_imut_val_pretty_fast<false, Config>(
					   win_beg, win_end, dst, root, flg, indent_step, use_tabs, nl_end, err_out, b_beg, b_lim, true, flush_fn);
	}
	if (ok)
	{
		ok = flush_fn(win_beg, dst, win_end, 0u);
	}
	if (!ok && err_out == errc::ok && !overflowed_out)
	{
		overflowed_out = true;
	}
	return static_cast<::std::size_t>(buf_cur - buf);
}

/// @brief Computes conservative upper bound for serializing a mutable `basic_mut_val<Config>` subtree.
template <typename Config>
[[nodiscard]] inline constexpr ::std::size_t compute_mut_write_bound_rec(
	basic_mut_val<Config> const &v, write_options const &opts, ::std::size_t depth) noexcept
{
	using char_type = typename Config::char_type;
	bool const pretty{opts.is_pretty()};
	::std::size_t const indent_w{opts.effective_indent_width()};
	::std::size_t const lead{opts.leading_spaces};
	::std::size_t const line_pad{pretty ? (4u + lead + (depth + 1u) * indent_w) : 2u};

	switch (v.get_type())
	{
	case type::null:
	case type::boolean:
		return 8u + line_pad;
	case type::raw:
		return v.raw_len() + 4u + line_pad;
	case type::str:
		return v.raw_len() * 6u + 6u + line_pad;
	case type::num:
		if (v.get_subtype() == subtype::ext_num && v.get_ext_kind() == ext_num_kind::bigint)
		{
			auto const *slab{static_cast<ext_num_slab<char_type> const *>(v.uni.ext)};
			return slab->data.slice.len + 4u + line_pad;
		}
		return 128u + line_pad;
	case type::arr:
	{
		::std::size_t sum{8u + 2u * line_pad};
		for (auto const &child : typename basic_mut_val<Config>::mut_array_view{__builtin_addressof(v)})
		{
			sum = ::fast_io::details::intrinsics::add_or_overflow_die(
				sum, compute_mut_write_bound_rec(child, opts, depth + 1u));
		}
		return sum;
	}
	case type::obj:
	{
		::std::size_t sum{8u + 2u * line_pad};
		for (auto [k, child] : typename basic_mut_val<Config>::mut_object_view{__builtin_addressof(v)})
		{
			sum = ::fast_io::details::intrinsics::add_or_overflow_die(
				sum, k.size() * 6u + 8u + compute_mut_write_bound_rec(child, opts, depth + 1u));
		}
		return sum;
	}
	default:
		return 16u;
	}
}

template <typename Config>
[[nodiscard]] inline constexpr typename Config::char_type *write_mut_val_node(
	typename Config::char_type *dst,
	basic_mut_val<Config> const &v,
	write_options const &opts,
	write_flag flg,
	::std::size_t depth,
	errc &err_out) noexcept
{
	using char_type = typename Config::char_type;
	bool const pretty{opts.is_pretty()};
	bool const crlf{has_write_flag(flg, write_flag::crlf_newline)};
	bool const use_tabs{has_write_flag(flg, write_flag::pretty_tabs)};
	bool const trail_comma{has_write_flag(flg, write_flag::trailing_commas)};
	unsigned const indent_step{opts.effective_indent_width()};
	::std::size_t const lead{opts.leading_spaces};

	if (depth >= 1024u) [[unlikely]]
	{
		err_out = errc::depth_exceeded;
		return dst;
	}

	switch (v.get_type())
	{
	case type::null:
		dst[0] = static_cast<char_type>(u8'n');
		dst[1] = static_cast<char_type>(u8'u');
		dst[2] = static_cast<char_type>(u8'l');
		dst[3] = static_cast<char_type>(u8'l');
		return dst + 4;
	case type::boolean:
		if (v.is_true())
		{
			dst[0] = static_cast<char_type>(u8't');
			dst[1] = static_cast<char_type>(u8'r');
			dst[2] = static_cast<char_type>(u8'u');
			dst[3] = static_cast<char_type>(u8'e');
			return dst + 4;
		}
		dst[0] = static_cast<char_type>(u8'f');
		dst[1] = static_cast<char_type>(u8'a');
		dst[2] = static_cast<char_type>(u8'l');
		dst[3] = static_cast<char_type>(u8's');
		dst[4] = static_cast<char_type>(u8'e');
		return dst + 5;
	case type::str:
		return emit_json_string_dispatch(dst, v.uni.str, v.raw_len(), v.is_str_noesc(), flg, err_out);
	case type::raw:
		copy_elems(dst, v.uni.str, v.raw_len());
		return dst + v.raw_len();
	case type::num:
	{
		typename basic_val<Config>::payload_union tmp_u{};
		if (v.get_subtype() == subtype::uint)
		{
			tmp_u.u = v.uni.u;
		}
		else if (v.get_subtype() == subtype::sint)
		{
			tmp_u.i = v.uni.i;
		}
		else if (v.get_subtype() == subtype::real)
		{
			tmp_u.r = v.uni.r;
		}
		else
		{
			tmp_u.ext = v.uni.ext;
		}
		return emit_json_number_unchecked<Config, true>(dst, v.tag, tmp_u, flg, err_out);
	}
	case type::arr:
	{
		*dst++ = static_cast<char_type>(u8'[');
		if (v.raw_len() == 0u)
		{
			*dst++ = static_cast<char_type>(u8']');
			return dst;
		}
		bool first{true};
		for (auto const &child : typename basic_mut_val<Config>::mut_array_view{__builtin_addressof(v)})
		{
			if (!first)
			{
				*dst++ = static_cast<char_type>(u8',');
			}
			first = false;
			if (pretty)
			{
				dst = emit_newline_and_indent(dst, crlf, lead, use_tabs, (depth + 1u) * indent_step);
			}
			dst = write_mut_val_node(dst, child, opts, flg, depth + 1u, err_out);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
		}
		if (trail_comma)
		{
			*dst++ = static_cast<char_type>(u8',');
		}
		if (pretty)
		{
			dst = emit_newline_and_indent(dst, crlf, lead, use_tabs, depth * indent_step);
		}
		*dst++ = static_cast<char_type>(u8']');
		return dst;
	}
	case type::obj:
	{
		*dst++ = static_cast<char_type>(u8'{');
		if (v.raw_len() == 0u)
		{
			*dst++ = static_cast<char_type>(u8'}');
			return dst;
		}
		bool first{true};
		for (auto [k, child] : typename basic_mut_val<Config>::mut_object_view{__builtin_addressof(v)})
		{
			if (!first)
			{
				*dst++ = static_cast<char_type>(u8',');
			}
			first = false;
			if (pretty)
			{
				dst = emit_newline_and_indent(dst, crlf, lead, use_tabs, (depth + 1u) * indent_step);
			}
			dst = emit_json_string_dispatch(dst, k.data(), k.size(), false, flg, err_out);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
			*dst++ = static_cast<char_type>(u8':');
			if (pretty)
			{
				*dst++ = static_cast<char_type>(u8' ');
			}
			dst = write_mut_val_node(dst, child, opts, flg, depth + 1u, err_out);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
		}
		if (trail_comma)
		{
			*dst++ = static_cast<char_type>(u8',');
		}
		if (pretty)
		{
			dst = emit_newline_and_indent(dst, crlf, lead, use_tabs, depth * indent_step);
		}
		*dst++ = static_cast<char_type>(u8'}');
		return dst;
	}
	default:
		err_out = errc::invalid_value_type;
		return dst;
	}
}

template <typename Config>
[[nodiscard]] inline constexpr typename Config::char_type *write_mut_val_to_ptr(
	typename Config::char_type *dst,
	basic_mut_val<Config> const &root,
	write_options const &opts,
	errc &err_out) noexcept
{
	using char_type = typename Config::char_type;
	write_flag const flg{opts.effective_flags()};
	if (opts.leading_spaces != 0u)
	{
		dst = emit_spaces_fast(dst, static_cast<char_type>(u8' '), opts.leading_spaces);
	}
	dst = write_mut_val_node(dst, root, opts, flg, 0u, err_out);
	if (err_out == errc::ok && has_write_flag(flg, write_flag::newline_at_end))
	{
		if (has_write_flag(flg, write_flag::crlf_newline))
		{
			*dst++ = static_cast<char_type>(u8'\r');
		}
		*dst++ = static_cast<char_type>(u8'\n');
	}
	return dst;
}

} // namespace fast_io::yyjson::details

namespace fast_io::yyjson
{

/// @brief Serializes a `basic_val<Config>` or `basic_doc<Config>` into a pre-allocated buffer `[buf, buf + cap)`,
///        returning the number of characters written (zero heap allocations when `cap >= compute_imut_write_bound`).
template <typename Config>
[[nodiscard]] inline constexpr ::std::size_t
write_to_buffer(typename Config::char_type *buf, ::std::size_t cap,
				basic_val<Config> const &root, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	FAST_IO_IF_NOT_CONSTEVAL
	{
		if constexpr (sizeof(typename Config::char_type) == 1u)
		{
			if (details::can_use_fast_stream_imut_val(root, opts)) [[likely]]
			{
				errc ec{errc::ok};
				bool overflowed{};
				::std::size_t const written{
					details::write_imut_val_to_tight_buffer_fast<false>(
						buf, cap, root, false, nullptr, nullptr, opts, ec, overflowed)};
				if (ec != errc::ok) [[unlikely]]
				{
					throw_yyjson_error(ec);
				}
				if (overflowed) [[unlikely]]
				{
					throw_yyjson_error(errc::buffer_too_small);
				}
				return written;
			}
		}
	}
	::std::size_t const bound{details::compute_imut_write_bound(root, opts)};
	errc ec{errc::ok};
	if (cap >= bound) [[likely]]
	{
		auto *end{details::write_imut_val_to_ptr(buf, root, opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(ec);
		}
		return static_cast<::std::size_t>(end - buf);
	}
	// Tight buffer fallback: format into temporary scratch and verify exact fit!
	::fast_io::details::local_operator_new_array_ptr<typename Config::char_type> tmp(bound);
	auto *end{details::write_imut_val_to_ptr<Config, true>(tmp.ptr, root, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	::std::size_t const exact{static_cast<::std::size_t>(end - tmp.ptr)};
	if (exact > cap) [[unlikely]]
	{
		throw_yyjson_error(errc::buffer_too_small);
	}
	if (exact != 0u)
	{
		details::copy_elems(buf, tmp.ptr, exact);
	}
	return exact;
}

template <typename Config>
[[nodiscard]] inline constexpr ::std::size_t
write_to_buffer(typename Config::char_type *buf, ::std::size_t cap,
				basic_doc<Config> const &d, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const bound{details::compute_imut_doc_write_bound(d, opts)};
	errc ec{errc::ok};
	if (cap >= bound) [[likely]]
	{
		auto *end{details::write_imut_doc_to_ptr(buf, d, opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(ec);
		}
		return static_cast<::std::size_t>(end - buf);
	}
	FAST_IO_IF_NOT_CONSTEVAL
	{
		if constexpr (sizeof(typename Config::char_type) == 1u)
		{
			auto const *const rp{d.root_ptr()};
			if (rp != nullptr && details::can_use_fast_stream_imut_val(*rp, opts)) [[likely]]
			{
				bool overflowed{};
				::std::size_t const written{
					details::write_imut_val_to_tight_buffer_fast<false>(
						buf, cap, *rp, d.strings_padded32(),
						d.borrow_pad32_begin(), d.borrow_pad32_limit(),
						opts, ec, overflowed)};
				if (ec != errc::ok) [[unlikely]]
				{
					throw_yyjson_error(ec);
				}
				if (overflowed) [[unlikely]]
				{
					throw_yyjson_error(errc::buffer_too_small);
				}
				return written;
			}
		}
	}
	::fast_io::details::local_operator_new_array_ptr<typename Config::char_type> tmp(bound);
	auto *end{details::write_imut_doc_to_ptr<Config, true>(tmp.ptr, d, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	::std::size_t const exact{static_cast<::std::size_t>(end - tmp.ptr)};
	if (exact > cap) [[unlikely]]
	{
		throw_yyjson_error(errc::buffer_too_small);
	}
	if (exact != 0u)
	{
		details::copy_elems(buf, tmp.ptr, exact);
	}
	return exact;
}

template <typename Config>
[[nodiscard]] inline constexpr ::std::size_t
write_to_buffer(typename Config::char_type *buf, ::std::size_t cap,
				basic_mut_val<Config> const &root, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const bound{opts.leading_spaces + 16u + details::compute_mut_write_bound_rec(root, opts, 0u)};
	errc ec{errc::ok};
	if (cap >= bound) [[likely]]
	{
		auto *end{details::write_mut_val_to_ptr(buf, root, opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(ec);
		}
		return static_cast<::std::size_t>(end - buf);
	}
	::fast_io::details::local_operator_new_array_ptr<typename Config::char_type> tmp(bound);
	auto *end{details::write_mut_val_to_ptr(tmp.ptr, root, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	::std::size_t const exact{static_cast<::std::size_t>(end - tmp.ptr)};
	if (exact > cap) [[unlikely]]
	{
		throw_yyjson_error(errc::buffer_too_small);
	}
	if (exact != 0u)
	{
		details::copy_elems(buf, tmp.ptr, exact);
	}
	return exact;
}

template <typename Config>
[[nodiscard]] inline constexpr ::std::size_t
write_to_buffer(typename Config::char_type *buf, ::std::size_t cap,
				basic_mut_doc<Config> const &d, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *rp{d.root_ptr()};
	if (rp == nullptr) [[unlikely]]
	{
		throw_yyjson_error(errc::empty_content);
	}
	return write_to_buffer(buf, cap, *rp, opts);
}

/// @brief Zero-copy S/P/R Region (`::fast_io::region_output_device`) JSON serializer returning the new region byte offset!
///        Writes directly in-place on `::fast_io::contiguous_output_region` (`oregion_view`, `byte_oregion_view`,
///        `native_region_file_writer`, `allocation_region_file_writer`) and via `rwrite_all_bytes` on non-contiguous regions.
template <::fast_io::region_output_device Reg, ::fast_io::region_coordinate Pos, typename Target>
	requires requires(Target const &t) { typename ::std::remove_cvref_t<Target>::config_type; }
[[nodiscard]] inline constexpr ::std::size_t
write_to_region(Reg &&reg, Pos pos, Target const &target, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using target_t = ::std::remove_cvref_t<Target>;
	using config_t = typename target_t::config_type;
	using char_type = typename config_t::char_type;

	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
	::std::size_t const avail_bytes{rsize - offset};
	::std::size_t const avail_elems{avail_bytes / sizeof(char_type)};

	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		auto *raw_base{region_output_data_define(reg)};
		using elem_t = ::std::remove_pointer_t<decltype(raw_base)>;
		if constexpr (::std::same_as<elem_t, char_type>)
		{
			if (sizeof(char_type) == 1u || (offset % sizeof(char_type)) == 0u) [[likely]]
			{
				char_type *dst{raw_base + (offset / sizeof(char_type))};
				::std::size_t const written_elems{write_to_buffer(dst, avail_elems, target, opts)};
				return offset + written_elems * sizeof(char_type);
			}
		}
		else if constexpr (::std::same_as<elem_t, ::std::byte>)
		{
			FAST_IO_IF_NOT_CONSTEVAL
			{
				if (sizeof(char_type) == 1u ||
					((reinterpret_cast<::std::uintptr_t>(raw_base) + offset) % alignof(char_type)) == 0u) [[likely]]
				{
					auto *dst{reinterpret_cast<char_type *>(raw_base + offset)};
					::std::size_t const written_elems{write_to_buffer(dst, avail_elems, target, opts)};
					return offset + written_elems * sizeof(char_type);
				}
			}
		}
	}

	::std::size_t bound{};
	if constexpr (::std::same_as<target_t, basic_val<config_t>>)
	{
		bound = details::compute_imut_write_bound(target, opts);
	}
	else if constexpr (::std::same_as<target_t, basic_doc<config_t>>)
	{
		bound = details::compute_imut_doc_write_bound(target, opts);
	}
	else if constexpr (::std::same_as<target_t, basic_mut_val<config_t>>)
	{
		bound = opts.leading_spaces + 16u + details::compute_mut_write_bound_rec(target, opts, 0u);
	}
	else
	{
		auto const *rp{target.root_ptr()};
		if (rp == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::empty_content);
		}
		bound = opts.leading_spaces + 16u + details::compute_mut_write_bound_rec(*rp, opts, 0u);
	}

	constexpr ::std::size_t stack_elems{(2048u / sizeof(char_type)) != 0u ? (2048u / sizeof(char_type)) : 1u};
	if (bound <= stack_elems)
	{
		char_type stack_buf[stack_elems]{};
		::std::size_t const exact_elems{write_to_buffer(stack_buf, stack_elems, target, opts)};
		::std::size_t const exact_bytes{exact_elems * sizeof(char_type)};
		if (exact_bytes > avail_bytes) [[unlikely]]
		{
			throw_yyjson_error(errc::buffer_too_small);
		}
		if (exact_bytes != 0u)
		{
			::fast_io::operations::rwrite_all_bytes(
				reg, ::fast_io::mnp::beg(offset), reinterpret_cast<::std::byte const *>(stack_buf), exact_bytes);
		}
		return offset + exact_bytes;
	}
	::fast_io::details::local_operator_new_array_ptr<char_type> tmp(bound);
	::std::size_t const exact_elems{write_to_buffer(tmp.ptr, bound, target, opts)};
	::std::size_t const exact_bytes{exact_elems * sizeof(char_type)};
	if (exact_bytes > avail_bytes) [[unlikely]]
	{
		throw_yyjson_error(errc::buffer_too_small);
	}
	if (exact_bytes != 0u)
	{
		::fast_io::operations::rwrite_all_bytes(
			reg, ::fast_io::mnp::beg(offset), reinterpret_cast<::std::byte const *>(tmp.ptr), exact_bytes);
	}
	return offset + exact_bytes;
}

/// @brief Fused zero-copy serialize + `operations::commit` for `::fast_io::commit_capable_region`
///        (`native_region_file_writer`, `allocation_region_file_writer`)!
template <::fast_io::commit_capable_region Reg, typename Target>
	requires requires(Target const &t) { typename ::std::remove_cvref_t<Target>::config_type; }
inline ::std::size_t
write_and_commit(Reg &reg, Target const &target, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const end_off{write_to_region(reg, ::fast_io::mnp::beg(0u), target, opts)};
	::fast_io::operations::commit(reg, end_off);
	return end_off;
}

template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::containers::basic_string<typename Config::char_type, typename Config::allocator_type>
write_to_string(basic_val<Config> const &root, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using str_t = ::fast_io::containers::basic_string<char_type, typename Config::allocator_type>;
	str_t out{};
	::std::size_t const bound{details::compute_imut_write_bound(root, opts)};
	strlike_reserve(::fast_io::io_strlike_type<char_type, str_t>, out, bound);
	char_type *beg{strlike_begin(::fast_io::io_strlike_type<char_type, str_t>, out)};
	errc ec{errc::ok};
	char_type *end{details::write_imut_val_to_ptr<Config, true>(beg, root, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	strlike_set_curr(::fast_io::io_strlike_type<char_type, str_t>, out, end);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(out);
}

template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::containers::basic_string<typename Config::char_type, typename Config::allocator_type>
write_to_string(basic_doc<Config> const &d, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using str_t = ::fast_io::containers::basic_string<char_type, typename Config::allocator_type>;
	str_t out{};
	::std::size_t const bound{details::compute_imut_doc_write_bound(d, opts)};
	strlike_reserve(::fast_io::io_strlike_type<char_type, str_t>, out, bound);
	char_type *beg{strlike_begin(::fast_io::io_strlike_type<char_type, str_t>, out)};
	errc ec{errc::ok};
	char_type *end{details::write_imut_doc_to_ptr<Config, true>(beg, d, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	strlike_set_curr(::fast_io::io_strlike_type<char_type, str_t>, out, end);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(out);
}

template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::containers::basic_string<typename Config::char_type, typename Config::allocator_type>
write_to_string(basic_mut_doc<Config> const &d, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using str_t = ::fast_io::containers::basic_string<char_type, typename Config::allocator_type>;
	str_t out{};
	::std::size_t const bound{opts.leading_spaces + 16u + details::compute_mut_write_bound_rec(d.root(), opts, 0u)};
	strlike_reserve(::fast_io::io_strlike_type<char_type, str_t>, out, bound);
	char_type *beg{strlike_begin(::fast_io::io_strlike_type<char_type, str_t>, out)};
	errc ec{errc::ok};
	char_type *end{details::write_mut_val_to_ptr(beg, d.root(), opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	strlike_set_curr(::fast_io::io_strlike_type<char_type, str_t>, out, end);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(out);
}

} // namespace fast_io::yyjson
