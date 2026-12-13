#pragma once

namespace fast_io::yyjson
{

template <typename Config = default_config>
struct basic_val;

template <typename Config = default_config>
class basic_doc;

template <typename Config = default_config>
struct basic_mut_val;

template <typename Config = default_config>
class basic_mut_doc;

namespace details
{

/// @brief Extended arena-allocated numeric payload keeping `sizeof(basic_val<default_config>) == 16`
///        while supporting full `u128`, `i128`, `f128`, `dec32`, `dec64`, `dec128`, and arbitrary-length `bigint`!
template <::std::integral char_type>
struct ext_num_slab
{
	union storage_u
	{
		::fast_io::decimal128_words w128;
		::fast_io::decimal32_bid d32;
		::fast_io::decimal64_bid d64;
		::fast_io::decimal128_bid d128;
#if defined(__SIZEOF_INT128__) && __SIZEOF_INT128__ == 16
		__uint128_t u128;
		__int128_t i128;
#endif
		::fast_io::software_float128 f128;
		struct raw_slice_s
		{
			char_type const *ptr;
			::std::size_t len;
		} slice;

		constexpr storage_u() noexcept : w128{}
		{}
	} data{};
};

template <::std::integral char_type>
[[nodiscard]] inline constexpr bool str_bytes_equal(
	char_type const *a, ::std::size_t alen, char_type const *b, ::std::size_t blen) noexcept
{
	if (alen != blen)
	{
		return false;
	}
	if (alen == 0u)
	{
		return true;
	}
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != alen; ++i)
		{
			if (a[i] != b[i])
			{
				return false;
			}
		}
		return true;
	}
	else
	{
		return __builtin_memcmp(a, b, alen * sizeof(char_type)) == 0;
	}
}

/// @brief Decodes one RFC 6901 JSON Pointer token (`~1` -> `/`, `~0` -> `~`) starting right after `'/'`.
template <::std::integral char_type>
[[nodiscard]] inline constexpr bool decode_json_pointer_token(
	char_type const *&cur, char_type const *end,
	char_type *scratch, ::std::size_t scratch_cap,
	char_type const *&tok_ptr, ::std::size_t &tok_len) noexcept
{
	char_type const *start{cur};
	bool has_tilde{false};
	while (cur != end && *cur != static_cast<char_type>(u8'/'))
	{
		if (*cur == static_cast<char_type>(u8'~'))
		{
			has_tilde = true;
		}
		++cur;
	}
	char_type const *tok_end{cur};
	if (!has_tilde)
	{
		tok_ptr = start;
		tok_len = static_cast<::std::size_t>(tok_end - start);
		return true;
	}
	::std::size_t out_n{};
	for (char_type const *p{start}; p != tok_end; ++p)
	{
		char_type ch{*p};
		if (ch == static_cast<char_type>(u8'~'))
		{
			++p;
			if (p == tok_end)
			{
				return false;
			}
			if (*p == static_cast<char_type>(u8'0'))
			{
				ch = static_cast<char_type>(u8'~');
			}
			else if (*p == static_cast<char_type>(u8'1'))
			{
				ch = static_cast<char_type>(u8'/');
			}
			else
			{
				return false;
			}
		}
		if (out_n >= scratch_cap)
		{
			return false;
		}
		scratch[out_n++] = ch;
	}
	tok_ptr = scratch;
	tok_len = out_n;
	return true;
}

template <::std::integral char_type>
[[nodiscard]] inline constexpr bool parse_array_index_token(
	char_type const *p, ::std::size_t len, ::std::size_t &idx_out) noexcept
{
	if (len == 0u)
	{
		return false;
	}
	if (len > 1u && p[0] == static_cast<char_type>(u8'0'))
	{
		return false; // RFC 6901 forbids leading zeros in array index
	}
	::std::size_t v{};
	for (::std::size_t i{}; i != len; ++i)
	{
		unsigned const d{static_cast<unsigned>(static_cast<unsigned char>(p[i])) - static_cast<unsigned>(u8'0')};
		if (d >= 10u)
		{
			return false;
		}
		if (v > (SIZE_MAX - d) / 10u)
		{
			return false;
		}
		v = v * 10u + d;
	}
	idx_out = v;
	return true;
}

template <typename Config, typename Arena>
[[nodiscard]] inline constexpr bool store_extended_number_in_val(
	Arena &arena, ::std::uint_least64_t &tag_out, void const *&ext_out, auto const &value) noexcept
{
	using char_type = typename Config::char_type;
	using val_t = ::std::remove_cvref_t<decltype(value)>;
	using slab_t = ext_num_slab<char_type>;

	if constexpr (yyjson_bigint<val_t>)
	{
		::std::size_t const cap{value.reserve_char_size()};
		auto *chars{arena.template allocate_chars<char_type>(cap)};
		if (chars == nullptr) [[unlikely]]
		{
			return false;
		}
		char_type *end{value.emit_chars(chars)};
		auto *slab{arena.template construct<slab_t>()};
		if (slab == nullptr) [[unlikely]]
		{
			return false;
		}
		slab->data.slice.ptr = chars;
		slab->data.slice.len = static_cast<::std::size_t>(end - chars);
		tag_out = static_cast<::std::uint_least64_t>(type::num) |
				  static_cast<::std::uint_least64_t>(subtype::ext_num) |
				  static_cast<::std::uint_least64_t>(ext_num_kind::bigint);
		ext_out = slab;
		return true;
	}
	else if constexpr (yyjson_unsigned_int<val_t> && sizeof(val_t) > 8u)
	{
		auto *slab{arena.template construct<slab_t>()};
		if (slab == nullptr) [[unlikely]]
		{
			return false;
		}
#if defined(__SIZEOF_INT128__) && __SIZEOF_INT128__ == 16
		slab->data.u128 = static_cast<__uint128_t>(value);
#endif
		tag_out = static_cast<::std::uint_least64_t>(type::num) |
				  static_cast<::std::uint_least64_t>(subtype::ext_num) |
				  static_cast<::std::uint_least64_t>(ext_num_kind::u128);
		ext_out = slab;
		return true;
	}
	else if constexpr (yyjson_signed_int<val_t> && sizeof(val_t) > 8u)
	{
		auto *slab{arena.template construct<slab_t>()};
		if (slab == nullptr) [[unlikely]]
		{
			return false;
		}
#if defined(__SIZEOF_INT128__) && __SIZEOF_INT128__ == 16
		slab->data.i128 = static_cast<__int128_t>(value);
#endif
		tag_out = static_cast<::std::uint_least64_t>(type::num) |
				  static_cast<::std::uint_least64_t>(subtype::ext_num) |
				  static_cast<::std::uint_least64_t>(ext_num_kind::i128);
		ext_out = slab;
		return true;
	}
	else if constexpr (yyjson_decimal<val_t>)
	{
		using binding = ::fast_io::details::decimal_interchange_binding<val_t>;
		auto *slab{arena.template construct<slab_t>()};
		if (slab == nullptr) [[unlikely]]
		{
			return false;
		}
		if constexpr (binding::bits == 32u)
		{
			slab->data.d32 = ::fast_io::details::interchange_numeric_cast<::fast_io::decimal32_bid>(value);
			tag_out = static_cast<::std::uint_least64_t>(type::num) |
					  static_cast<::std::uint_least64_t>(subtype::ext_num) |
					  static_cast<::std::uint_least64_t>(ext_num_kind::dec32);
		}
		else if constexpr (binding::bits == 64u)
		{
			slab->data.d64 = ::fast_io::details::interchange_numeric_cast<::fast_io::decimal64_bid>(value);
			tag_out = static_cast<::std::uint_least64_t>(type::num) |
					  static_cast<::std::uint_least64_t>(subtype::ext_num) |
					  static_cast<::std::uint_least64_t>(ext_num_kind::dec64);
		}
		else
		{
			slab->data.d128 = ::fast_io::details::interchange_numeric_cast<::fast_io::decimal128_bid>(value);
			tag_out = static_cast<::std::uint_least64_t>(type::num) |
					  static_cast<::std::uint_least64_t>(subtype::ext_num) |
					  static_cast<::std::uint_least64_t>(ext_num_kind::dec128);
		}
		ext_out = slab;
		return true;
	}
	else
	{
		// Extended binary float (`long double` / `float128`)
		auto *slab{arena.template construct<slab_t>()};
		if (slab == nullptr) [[unlikely]]
		{
			return false;
		}
		slab->data.f128 = ::fast_io::details::interchange_numeric_cast<::fast_io::software_float128>(value);
		tag_out = static_cast<::std::uint_least64_t>(type::num) |
				  static_cast<::std::uint_least64_t>(subtype::ext_num) |
				  static_cast<::std::uint_least64_t>(ext_num_kind::f128);
		ext_out = slab;
		return true;
	}
}

template <::std::integral char_type, yyjson_any_number OutT>
[[nodiscard]] inline constexpr bool extract_extended_number(
	ext_num_kind kind, void const *ext_ptr, OutT &out, read_flag flg = read_flag::noflag) noexcept
{
	if (ext_ptr == nullptr) [[unlikely]]
	{
		return false;
	}
	auto const *slab{static_cast<ext_num_slab<char_type> const *>(ext_ptr)};
	switch (kind)
	{
#if defined(__SIZEOF_INT128__) && __SIZEOF_INT128__ == 16
	case ext_num_kind::u128:
		return try_convert_number(slab->data.u128, out);
	case ext_num_kind::i128:
		return try_convert_number(slab->data.i128, out);
#endif
	case ext_num_kind::f128:
		return try_convert_number(slab->data.f128, out);
	case ext_num_kind::dec32:
		return try_convert_number(slab->data.d32, out);
	case ext_num_kind::dec64:
		return try_convert_number(slab->data.d64, out);
	case ext_num_kind::dec128:
		return try_convert_number(slab->data.d128, out);
	case ext_num_kind::bigint:
		return parse_number_token_exact(
			slab->data.slice.ptr, slab->data.slice.ptr + slab->data.slice.len, out, flg);
	default:
		return false;
	}
}

} // namespace details

/// @brief Flat contiguous immutable JSON value (`16 bytes` under `default_config`, matching `yyjson_val` cache density!).
template <typename Config>
struct basic_val
{
	using config_type = Config;
	using char_type = typename Config::char_type;
	using sint_type = typename Config::sint_type;
	using uint_type = typename Config::uint_type;
	using real_type = typename Config::real_type;
	using decimal_type = typename Config::decimal_type;
	using allocator_type = typename Config::allocator_type;
	using string_view_type = ::fast_io::containers::basic_string_view<char_type>;

	union payload_union
	{
		uint_type u;
		sint_type i;
		real_type r;
		char_type const *str;
		void const *ext;
		::std::size_t ofs; ///< For `arr` / `obj`: slot count to next sibling (`next == this + ofs`), `constexpr`-legal!

		constexpr payload_union() noexcept : u{}
		{}
	};

	::std::uint_least64_t tag{};
	payload_union uni{};

	[[nodiscard]] inline constexpr type get_type() const noexcept
	{
		return static_cast<type>(tag & type_mask);
	}

	[[nodiscard]] inline constexpr subtype get_subtype() const noexcept
	{
		return static_cast<subtype>(tag & subtype_mask);
	}

	[[nodiscard]] inline constexpr ext_num_kind get_ext_kind() const noexcept
	{
		return static_cast<ext_num_kind>(tag & ext_kind_mask);
	}

	[[nodiscard]] inline constexpr ::std::size_t raw_len() const noexcept
	{
		return static_cast<::std::size_t>(tag >> tag_len_shift);
	}

	[[nodiscard]] inline constexpr bool is_none() const noexcept
	{
		return get_type() == type::none;
	}
	[[nodiscard]] inline constexpr bool is_raw() const noexcept
	{
		return get_type() == type::raw;
	}
	[[nodiscard]] inline constexpr bool is_lazy_subtree() const noexcept
	{
		return get_type() == type::raw && get_subtype() == subtype::raw_subtree;
	}
	[[nodiscard]] inline constexpr bool is_raw_num() const noexcept
	{
		return get_type() == type::raw && get_subtype() == subtype::raw_num;
	}
	[[nodiscard]] inline constexpr bool is_null() const noexcept
	{
		return get_type() == type::null;
	}
	[[nodiscard]] inline constexpr bool is_bool() const noexcept
	{
		return get_type() == type::boolean;
	}
	[[nodiscard]] inline constexpr bool is_true() const noexcept
	{
		return (tag & (type_mask | subtype_mask)) ==
			   (static_cast<::std::uint_least64_t>(type::boolean) | static_cast<::std::uint_least64_t>(subtype::true_v));
	}
	[[nodiscard]] inline constexpr bool is_false() const noexcept
	{
		return (tag & (type_mask | subtype_mask)) ==
			   (static_cast<::std::uint_least64_t>(type::boolean) | static_cast<::std::uint_least64_t>(subtype::false_v));
	}
	[[nodiscard]] inline constexpr bool is_num() const noexcept
	{
		return get_type() == type::num;
	}
	[[nodiscard]] inline constexpr bool is_uint() const noexcept
	{
		return get_type() == type::num &&
			   (get_subtype() == subtype::uint || (get_subtype() == subtype::ext_num && get_ext_kind() == ext_num_kind::u128));
	}
	[[nodiscard]] inline constexpr bool is_sint() const noexcept
	{
		return get_type() == type::num &&
			   (get_subtype() == subtype::sint || (get_subtype() == subtype::ext_num && get_ext_kind() == ext_num_kind::i128));
	}
	[[nodiscard]] inline constexpr bool is_int() const noexcept
	{
		return is_uint() || is_sint();
	}
	[[nodiscard]] inline constexpr bool is_real() const noexcept
	{
		return get_type() == type::num &&
			   (get_subtype() == subtype::real || (get_subtype() == subtype::ext_num && get_ext_kind() == ext_num_kind::f128));
	}
	[[nodiscard]] inline constexpr bool is_decimal() const noexcept
	{
		if (get_type() != type::num || get_subtype() != subtype::ext_num)
		{
			return false;
		}
		auto const k{get_ext_kind()};
		return k == ext_num_kind::dec32 || k == ext_num_kind::dec64 || k == ext_num_kind::dec128;
	}
	[[nodiscard]] inline constexpr bool is_bignum() const noexcept
	{
		return get_type() == type::num && get_subtype() == subtype::ext_num && get_ext_kind() == ext_num_kind::bigint;
	}
	[[nodiscard]] inline constexpr bool is_str() const noexcept
	{
		return get_type() == type::str;
	}
	[[nodiscard]] inline constexpr bool is_str_noesc() const noexcept
	{
		return (tag & (type_mask | subtype_mask)) ==
			   (static_cast<::std::uint_least64_t>(type::str) | static_cast<::std::uint_least64_t>(subtype::noesc));
	}
	[[nodiscard]] inline constexpr bool is_arr() const noexcept
	{
		return get_type() == type::arr;
	}
	[[nodiscard]] inline constexpr bool is_obj() const noexcept
	{
		return get_type() == type::obj;
	}
	[[nodiscard]] inline constexpr bool is_ctn() const noexcept
	{
		return get_type() == type::arr || get_type() == type::obj;
	}

	[[nodiscard]] inline constexpr ::std::size_t size() const noexcept
	{
		return is_ctn() || is_str() || is_raw() ? raw_len() : 0u;
	}

	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return size() == 0u;
	}

	[[nodiscard]] inline constexpr bool arr_is_flat() const noexcept
	{
		return is_arr() && (raw_len() + 1u == uni.ofs);
	}

	[[nodiscard]] inline constexpr basic_val const *unsafe_next() const noexcept
	{
		return this + (is_ctn() ? uni.ofs : 1u);
	}

	[[nodiscard]] inline constexpr string_view_type unsafe_str_view() const noexcept
	{
		return string_view_type{uni.str, raw_len()};
	}

	[[nodiscard]] inline constexpr string_view_type str_view() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!is_str()) [[unlikely]]
		{
			throw_yyjson_error(errc::type_mismatch);
		}
		return unsafe_str_view();
	}

	[[nodiscard]] inline constexpr string_view_type raw_view() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!is_raw()) [[unlikely]]
		{
			throw_yyjson_error(errc::type_mismatch);
		}
		return unsafe_str_view();
	}

	/// @brief Non-throwing extraction supporting `bool`, `u8..u128`, `i8..i128`, `f8..f128`, `dec32..dec128`,
	///        `basic_bigint`, and `string_view` — including automatic on-demand parsing of `raw` deferred numbers!
	template <typename T>
	[[nodiscard]] inline constexpr bool try_get(T &out, read_flag flg = read_flag::noflag) const noexcept
	{
		using clean_t = ::std::remove_cvref_t<T>;
		if constexpr (details::yyjson_bool<clean_t>)
		{
			if (!is_bool())
			{
				return false;
			}
			out = is_true();
			return true;
		}
		else if constexpr (::std::same_as<clean_t, string_view_type> ||
						   ::std::same_as<clean_t, ::std::basic_string_view<char_type>>)
		{
			if (!is_str() && !is_raw())
			{
				return false;
			}
			out = clean_t{uni.str, raw_len()};
			return true;
		}
		else if constexpr (details::yyjson_any_number<clean_t>)
		{
			if (is_raw())
			{
				return details::parse_number_token_exact(uni.str, uni.str + raw_len(), out, flg);
			}
			if (!is_num())
			{
				return false;
			}
			switch (get_subtype())
			{
			case subtype::uint:
				return details::try_convert_number(uni.u, out);
			case subtype::sint:
				return details::try_convert_number(uni.i, out);
			case subtype::real:
				return details::try_convert_number(uni.r, out);
			case subtype::ext_num:
				return details::extract_extended_number<char_type>(get_ext_kind(), uni.ext, out, flg);
			default:
				return false;
			}
		}
		else
		{
			static_assert(details::yyjson_any_number<clean_t>, "Unsupported type in basic_val::try_get<T>");
			return false;
		}
	}

	template <typename T>
	[[nodiscard]] inline constexpr T get(read_flag flg = read_flag::noflag) const FAST_IO_HERBCEPTIONS_THROWS
	{
		using clean_t = ::std::remove_cvref_t<T>;
		if constexpr (::std::same_as<clean_t, ::fast_io::containers::basic_string<char_type, allocator_type>> ||
					  requires(char_type const *p, ::std::size_t n) { clean_t(p, n); })
		{
			if constexpr (!details::yyjson_any_number<clean_t> && !details::yyjson_bool<clean_t> &&
						  !::std::same_as<clean_t, string_view_type> &&
						  !::std::same_as<clean_t, ::std::basic_string_view<char_type>>)
			{
				if (!is_str() && !is_raw()) [[unlikely]]
				{
					throw_yyjson_error(errc::type_mismatch);
				}
				return clean_t(uni.str, raw_len());
			}
		}
		clean_t res{};
		if (!try_get(res, flg)) [[unlikely]]
		{
			throw_yyjson_error(is_num() || is_raw() ? errc::numeric_overflow : errc::type_mismatch);
		}
		return res;
	}

	template <typename T>
	[[nodiscard]] inline constexpr T get_or(T fallback, read_flag flg = read_flag::noflag) const noexcept
	{
		T res{};
		return try_get(res, flg) ? res : fallback;
	}

	/// @brief Zero-overhead range view over JSON arrays.
	struct array_iterator
	{
		basic_val const *cur{};
		::std::size_t rem{};

		[[nodiscard]] inline constexpr basic_val const &operator*() const noexcept
		{
			return *cur;
		}
		[[nodiscard]] inline constexpr basic_val const *operator->() const noexcept
		{
			return cur;
		}
		inline constexpr array_iterator &operator++() noexcept
		{
			cur = cur->unsafe_next();
			--rem;
			return *this;
		}
		[[nodiscard]] inline constexpr bool operator==(array_iterator const &other) const noexcept
		{
			return rem == other.rem;
		}
	};

	struct array_view
	{
		basic_val const *arr_val{};

		[[nodiscard]] inline constexpr ::std::size_t size() const noexcept
		{
			return arr_val == nullptr ? 0u : arr_val->raw_len();
		}
		[[nodiscard]] inline constexpr bool empty() const noexcept
		{
			return size() == 0u;
		}
		[[nodiscard]] inline constexpr array_iterator begin() const noexcept
		{
			::std::size_t const n{size()};
			return {n == 0u ? nullptr : (arr_val + 1), n};
		}
		[[nodiscard]] inline constexpr array_iterator end() const noexcept
		{
			return {nullptr, 0u};
		}
	};

	struct obj_member
	{
		string_view_type key;
		basic_val const &val;
	};

	struct object_iterator
	{
		basic_val const *cur_key{};
		::std::size_t rem{};

		[[nodiscard]] inline constexpr obj_member operator*() const noexcept
		{
			basic_val const *v{cur_key + 1};
			return {cur_key->unsafe_str_view(), *v};
		}
		inline constexpr object_iterator &operator++() noexcept
		{
			basic_val const *v{cur_key + 1};
			cur_key = v->unsafe_next();
			--rem;
			return *this;
		}
		[[nodiscard]] inline constexpr bool operator==(object_iterator const &other) const noexcept
		{
			return rem == other.rem;
		}
	};

	struct object_view
	{
		basic_val const *obj_val{};

		[[nodiscard]] inline constexpr ::std::size_t size() const noexcept
		{
			return obj_val == nullptr ? 0u : obj_val->raw_len();
		}
		[[nodiscard]] inline constexpr bool empty() const noexcept
		{
			return size() == 0u;
		}
		[[nodiscard]] inline constexpr object_iterator begin() const noexcept
		{
			::std::size_t const n{size()};
			return {n == 0u ? nullptr : (obj_val + 1), n};
		}
		[[nodiscard]] inline constexpr object_iterator end() const noexcept
		{
			return {nullptr, 0u};
		}
	};

	[[nodiscard]] inline constexpr array_view as_array() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!is_arr()) [[unlikely]]
		{
			throw_yyjson_error(errc::type_mismatch);
		}
		return {this};
	}

	[[nodiscard]] inline constexpr object_view as_object() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!is_obj()) [[unlikely]]
		{
			throw_yyjson_error(errc::type_mismatch);
		}
		return {this};
	}

	[[nodiscard]] inline constexpr basic_val const *find_index(::std::size_t idx) const noexcept
	{
		if (!is_arr()) [[unlikely]]
		{
			return nullptr;
		}
		::std::size_t const len{raw_len()};
		if (idx >= len) [[unlikely]]
		{
			return nullptr;
		}
		if (len + 1u == uni.ofs) [[likely]]
		{
			// $O(1)$ flat array fast path!
			return this + 1 + idx;
		}
		basic_val const *p{this + 1};
		for (::std::size_t i{}; i != idx; ++i)
		{
			p = p->unsafe_next();
		}
		return p;
	}

	[[nodiscard]] inline constexpr basic_val const *find(::std::basic_string_view<char_type> key) const noexcept
	{
		if (!is_obj()) [[unlikely]]
		{
			return nullptr;
		}
		::std::size_t const n{raw_len()};
		basic_val const *k{this + 1};
		for (::std::size_t i{}; i != n; ++i)
		{
			basic_val const *v{k + 1};
			if (details::str_bytes_equal(k->uni.str, k->raw_len(), key.data(), key.size()))
			{
				return v;
			}
			k = v->unsafe_next();
		}
		return nullptr;
	}

	template <typename StrLike>
		requires(::std::same_as<::std::remove_cvref_t<StrLike>, string_view_type> ||
				 (::std::is_convertible_v<StrLike const &, char_type const *> &&
				  !::std::integral<::std::remove_cvref_t<StrLike>> &&
				  !::std::same_as<::std::remove_cvref_t<StrLike>, ::std::nullptr_t>))
	[[nodiscard]] inline constexpr basic_val const *find(StrLike const &key) const noexcept
	{
		if constexpr (::std::same_as<::std::remove_cvref_t<StrLike>, string_view_type>)
		{
			return find(::std::basic_string_view<char_type>{key.data(), key.size()});
		}
		else
		{
			char_type const *const p{key};
			return p != nullptr ? find(::std::basic_string_view<char_type>{p, details::cstr_len(p)}) : nullptr;
		}
	}

	[[nodiscard]] inline constexpr basic_val const &at(::std::size_t idx) const FAST_IO_HERBCEPTIONS_THROWS
	{
		basic_val const *p{find_index(idx)};
		if (p == nullptr) [[unlikely]]
		{
			throw_yyjson_error(is_arr() ? errc::out_of_range : errc::type_mismatch);
		}
		return *p;
	}

	[[nodiscard]] inline constexpr basic_val const &at(::std::basic_string_view<char_type> key) const FAST_IO_HERBCEPTIONS_THROWS
	{
		basic_val const *p{find(key)};
		if (p == nullptr) [[unlikely]]
		{
			throw_yyjson_error(is_obj() ? errc::out_of_range : errc::type_mismatch);
		}
		return *p;
	}

	template <typename StrLike>
		requires(::std::same_as<::std::remove_cvref_t<StrLike>, string_view_type> ||
				 (::std::is_convertible_v<StrLike const &, char_type const *> &&
				  !::std::integral<::std::remove_cvref_t<StrLike>> &&
				  !::std::same_as<::std::remove_cvref_t<StrLike>, ::std::nullptr_t>))
	[[nodiscard]] inline constexpr basic_val const &at(StrLike const &key) const FAST_IO_HERBCEPTIONS_THROWS
	{
		if constexpr (::std::same_as<::std::remove_cvref_t<StrLike>, string_view_type>)
		{
			return at(::std::basic_string_view<char_type>{key.data(), key.size()});
		}
		else
		{
			char_type const *const p{key};
			if (p == nullptr) [[unlikely]]
			{
				throw_yyjson_error(is_obj() ? errc::out_of_range : errc::type_mismatch);
			}
			return at(::std::basic_string_view<char_type>{p, details::cstr_len(p)});
		}
	}

	[[nodiscard]] inline constexpr basic_val const &operator[](::std::size_t idx) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return at(idx);
	}

	[[nodiscard]] inline constexpr basic_val const &operator[](::std::basic_string_view<char_type> key) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return at(key);
	}

	template <typename StrLike>
		requires(::std::same_as<::std::remove_cvref_t<StrLike>, string_view_type> ||
				 (::std::is_convertible_v<StrLike const &, char_type const *> &&
				  !::std::integral<::std::remove_cvref_t<StrLike>> &&
				  !::std::same_as<::std::remove_cvref_t<StrLike>, ::std::nullptr_t>))
	[[nodiscard]] inline constexpr basic_val const &operator[](StrLike const &key) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return at(key);
	}

	/// @brief RFC 6901 JSON Pointer lookup (e.g. `""`, `"/users/0/name"`, `"/a~1b/m~0n"`).
	[[nodiscard]] inline constexpr basic_val const *ptr_get(::std::basic_string_view<char_type> pointer) const noexcept
	{
		if (pointer.empty())
		{
			return this;
		}
		if (pointer[0] != static_cast<char_type>(u8'/'))
		{
			return nullptr;
		}
		char_type scratch[512];
		char_type const *cur{pointer.data()};
		char_type const *const end{pointer.data() + pointer.size()};
		basic_val const *node{this};
		while (cur != end)
		{
			++cur; // skip '/'
			char_type const *tok_p{};
			::std::size_t tok_n{};
			if (!details::decode_json_pointer_token(cur, end, scratch, sizeof(scratch) / sizeof(char_type), tok_p, tok_n))
			{
				return nullptr;
			}
			if (node->is_obj())
			{
				node = node->find(::std::basic_string_view<char_type>{tok_p, tok_n});
			}
			else if (node->is_arr())
			{
				::std::size_t idx{};
				if (!details::parse_array_index_token(tok_p, tok_n, idx))
				{
					return nullptr;
				}
				node = node->find_index(idx);
			}
			else
			{
				return nullptr;
			}
			if (node == nullptr)
			{
				return nullptr;
			}
		}
		return node;
	}

	/// @brief Structural deep equality between two `basic_val` subtrees.
	[[nodiscard]] friend inline constexpr bool operator==(basic_val const &a, basic_val const &b) noexcept
	{
		type const ta{a.get_type()};
		if (ta != b.get_type())
		{
			return false;
		}
		switch (ta)
		{
		case type::none:
		case type::null:
			return true;
		case type::boolean:
			return a.is_true() == b.is_true();
		case type::str:
		case type::raw:
			return details::str_bytes_equal(a.uni.str, a.raw_len(), b.uni.str, b.raw_len());
		case type::num:
		{
			if (a.get_subtype() == b.get_subtype() && a.get_subtype() != subtype::ext_num)
			{
				if (a.get_subtype() == subtype::uint)
				{
					return a.uni.u == b.uni.u;
				}
				if (a.get_subtype() == subtype::sint)
				{
					return a.uni.i == b.uni.i;
				}
				return a.uni.r == b.uni.r;
			}
			double da{}, db{};
			if (a.try_get(da) && b.try_get(db))
			{
				return da == db;
			}
			return false;
		}
		case type::arr:
		{
			if (a.raw_len() != b.raw_len())
			{
				return false;
			}
			array_view const ava{__builtin_addressof(a)};
			array_view const avb{__builtin_addressof(b)};
			auto ia{ava.begin()};
			auto ib{avb.begin()};
			auto const ea{ava.end()};
			for (; ia != ea; ++ia, ++ib)
			{
				if (!(*ia == *ib))
				{
					return false;
				}
			}
			return true;
		}
		case type::obj:
		{
			if (a.raw_len() != b.raw_len())
			{
				return false;
			}
			for (auto [k, v] : object_view{__builtin_addressof(a)})
			{
				auto const *bv{b.find(k)};
				if (bv == nullptr || !(v == *bv))
				{
					return false;
				}
			}
			return true;
		}
		default:
			return false;
		}
	}
};

static_assert(sizeof(basic_val<default_config>) == 16u, "default yyjson::val must remain exactly 16 bytes!");

/// @brief Owns a parsed flat JSON document (`basic_val<Config>[]` + string/bignum bump arena).
template <typename Config>
class basic_doc
{
public:
	using config_type = Config;
	using val_type = basic_val<Config>;
	using char_type = typename Config::char_type;
	using allocator_type = typename Config::allocator_type;
	using val_alloc_adapter = ::fast_io::typed_generic_allocator_adapter<allocator_type, val_type>;

private:
	val_type *vals_{};
	::std::size_t val_cap_{};
	::std::size_t val_count_{};
	::std::size_t ctn_count_{};
	::std::size_t read_bytes_{};
	::std::size_t max_depth_{};
	::std::size_t write_extra_{};
	char_type const *borrow_pad32_beg_{};
	char_type const *borrow_pad32_lim_{};
	basic_arena<allocator_type> arena_{};
	bool vals_in_arena_{false};
	bool vals_ext_window_{false};
	bool strings_padded32_{false};

	inline constexpr void free_vals() noexcept
	{
		if (vals_ != nullptr && !vals_in_arena_)
		{
			FAST_IO_IF_CONSTEVAL
			{
				delete[] vals_;
			}
			else
			{
				val_alloc_adapter::deallocate_n(vals_, val_cap_);
			}
		}
		vals_ = nullptr;
		val_cap_ = 0u;
		val_count_ = 0u;
		vals_in_arena_ = false;
		vals_ext_window_ = false;
	}

public:
	constexpr basic_doc() noexcept = default;

	/// @brief Constructs a zero-malloc document backed by a pre-allocated external memory pool!
	constexpr basic_doc(void *external_pool, ::std::size_t pool_bytes, bool allow_heap_fallback = false) noexcept
		: arena_{external_pool, pool_bytes, allow_heap_fallback}
	{}

	constexpr basic_doc(basic_doc const &) = delete;
	constexpr basic_doc &operator=(basic_doc const &) = delete;

	constexpr basic_doc(basic_doc &&other) noexcept
		: vals_{other.vals_},
		  val_cap_{other.val_cap_},
		  val_count_{other.val_count_},
		  ctn_count_{other.ctn_count_},
		  read_bytes_{other.read_bytes_},
		  max_depth_{other.max_depth_},
		  write_extra_{other.write_extra_},
		  borrow_pad32_beg_{other.borrow_pad32_beg_},
		  borrow_pad32_lim_{other.borrow_pad32_lim_},
		  arena_{::std::move(other.arena_)},
		  vals_in_arena_{other.vals_in_arena_},
		  vals_ext_window_{other.vals_ext_window_},
		  strings_padded32_{other.strings_padded32_}
	{
		other.vals_ = nullptr;
		other.val_cap_ = 0u;
		other.val_count_ = 0u;
		other.ctn_count_ = 0u;
		other.read_bytes_ = 0u;
		other.max_depth_ = 0u;
		other.write_extra_ = 0u;
		other.borrow_pad32_beg_ = nullptr;
		other.borrow_pad32_lim_ = nullptr;
		other.vals_in_arena_ = false;
		other.vals_ext_window_ = false;
		other.strings_padded32_ = false;
	}

	constexpr basic_doc &operator=(basic_doc &&other) noexcept
	{
		if (this != __builtin_addressof(other))
		{
			clear();
			vals_ = other.vals_;
			val_cap_ = other.val_cap_;
			val_count_ = other.val_count_;
			ctn_count_ = other.ctn_count_;
			read_bytes_ = other.read_bytes_;
			max_depth_ = other.max_depth_;
			write_extra_ = other.write_extra_;
			borrow_pad32_beg_ = other.borrow_pad32_beg_;
			borrow_pad32_lim_ = other.borrow_pad32_lim_;
			arena_ = ::std::move(other.arena_);
			vals_in_arena_ = other.vals_in_arena_;
			vals_ext_window_ = other.vals_ext_window_;
			strings_padded32_ = other.strings_padded32_;
			other.vals_ = nullptr;
			other.val_cap_ = 0u;
			other.val_count_ = 0u;
			other.ctn_count_ = 0u;
			other.read_bytes_ = 0u;
			other.max_depth_ = 0u;
			other.write_extra_ = 0u;
			other.borrow_pad32_beg_ = nullptr;
			other.borrow_pad32_lim_ = nullptr;
			other.vals_in_arena_ = false;
			other.vals_ext_window_ = false;
			other.strings_padded32_ = false;
		}
		return *this;
	}

	constexpr ~basic_doc()
	{
		free_vals();
	}

	inline constexpr void clear() noexcept
	{
		free_vals();
		arena_.clear();
		ctn_count_ = 0u;
		read_bytes_ = 0u;
		max_depth_ = 0u;
		write_extra_ = 0u;
		borrow_pad32_beg_ = nullptr;
		borrow_pad32_lim_ = nullptr;
		strings_padded32_ = false;
	}

	/// @brief Rewinds the document for in-place reuse (`try_read` / `scan`) while retaining `vals_` and primary arena slab!
	inline constexpr void reset_for_reuse() noexcept
	{
		FAST_IO_IF_CONSTEVAL
		{
			clear();
		}
		else
		{
			if (vals_in_arena_ && !vals_ext_window_)
			{
				vals_ = nullptr;
				val_cap_ = 0u;
				vals_in_arena_ = false;
			}
			val_count_ = 0u;
			ctn_count_ = 0u;
			read_bytes_ = 0u;
			max_depth_ = 0u;
			write_extra_ = 0u;
			borrow_pad32_beg_ = nullptr;
			borrow_pad32_lim_ = nullptr;
			strings_padded32_ = false;
			arena_.reset_for_reuse();
		}
	}

	[[nodiscard]] inline constexpr bool has_root() const noexcept
	{
		return vals_ != nullptr && val_count_ != 0u;
	}

	[[nodiscard]] inline constexpr explicit operator bool() const noexcept
	{
		return has_root();
	}

	[[nodiscard]] inline constexpr val_type const *root_ptr() const noexcept
	{
		return has_root() ? vals_ : nullptr;
	}

	[[nodiscard]] inline constexpr val_type const &root() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!has_root()) [[unlikely]]
		{
			throw_yyjson_error(errc::empty_content);
		}
		return *vals_;
	}

	[[nodiscard]] inline constexpr val_type const &operator[](::std::size_t idx) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return root()[idx];
	}

	[[nodiscard]] inline constexpr val_type const &operator[](::std::basic_string_view<char_type> key) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return root()[key];
	}

	template <typename StrLike>
		requires(::std::same_as<::std::remove_cvref_t<StrLike>, ::fast_io::containers::basic_string_view<char_type>> ||
				 (::std::is_convertible_v<StrLike const &, char_type const *> &&
				  !::std::integral<::std::remove_cvref_t<StrLike>> &&
				  !::std::same_as<::std::remove_cvref_t<StrLike>, ::std::nullptr_t>))
	[[nodiscard]] inline constexpr val_type const &operator[](StrLike const &key) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return root()[key];
	}

	[[nodiscard]] inline constexpr val_type const *ptr_get(::std::basic_string_view<char_type> pointer) const noexcept
	{
		return has_root() ? vals_->ptr_get(pointer) : nullptr;
	}

	[[nodiscard]] inline constexpr ::std::size_t val_count() const noexcept
	{
		return val_count_;
	}
	[[nodiscard]] inline constexpr ::std::size_t ctn_count() const noexcept
	{
		return ctn_count_;
	}
	[[nodiscard]] inline constexpr ::std::size_t read_size() const noexcept
	{
		return read_bytes_;
	}
	[[nodiscard]] inline constexpr ::std::size_t max_depth() const noexcept
	{
		return max_depth_;
	}
	[[nodiscard]] inline constexpr ::std::size_t write_extra() const noexcept
	{
		return write_extra_;
	}
	inline constexpr void add_write_extra(::std::size_t extra) noexcept
	{
		write_extra_ += extra;
	}
	[[nodiscard]] inline constexpr bool strings_padded32() const noexcept
	{
		return strings_padded32_;
	}
	[[nodiscard]] inline constexpr char_type const *borrow_pad32_begin() const noexcept
	{
		return borrow_pad32_beg_;
	}
	[[nodiscard]] inline constexpr char_type const *borrow_pad32_limit() const noexcept
	{
		return borrow_pad32_lim_;
	}
	inline constexpr void set_string_pad32_info(
		bool all_padded32, char_type const *borrow_beg = nullptr, char_type const *borrow_lim = nullptr) noexcept
	{
		strings_padded32_ = all_padded32;
		borrow_pad32_beg_ = borrow_beg;
		borrow_pad32_lim_ = borrow_lim;
	}
	[[nodiscard]] inline constexpr basic_arena<allocator_type> &arena() noexcept
	{
		return arena_;
	}
	[[nodiscard]] inline constexpr basic_arena<allocator_type> const &arena() const noexcept
	{
		return arena_;
	}
	[[nodiscard]] inline constexpr val_type const *vals_data() const noexcept
	{
		return vals_;
	}

	inline constexpr void adopt_arena_vals(val_type *arena_buf, ::std::size_t cap) noexcept
	{
		free_vals();
		vals_ = arena_buf;
		val_cap_ = cap;
		val_count_ = 0u;
		vals_in_arena_ = true;
		vals_ext_window_ = false;
	}

	inline constexpr void bind_external_vals_window(val_type *ext_buf, ::std::size_t cap) noexcept
	{
		free_vals();
		vals_ = ext_buf;
		val_cap_ = cap;
		val_count_ = 0u;
		vals_in_arena_ = true;
		vals_ext_window_ = true;
	}

	/// @brief Internal reader hook to allocate / grow the flat `val_type` tape.
	[[nodiscard]] inline constexpr bool reserve_vals(::std::size_t new_cap) noexcept
	{
		if (new_cap <= val_cap_)
		{
			return true;
		}
		val_type *new_buf{};
		bool new_in_arena{false};
		FAST_IO_IF_CONSTEVAL
		{
			new_buf = new val_type[new_cap]{};
		}
		else
		{
			if (arena_.is_external_only())
			{
				if (new_cap > SIZE_MAX / sizeof(val_type)) [[unlikely]]
				{
					return false;
				}
				new_buf = reinterpret_cast<val_type *>(arena_.allocate_bytes(new_cap * sizeof(val_type), alignof(val_type)));
				if (new_buf == nullptr) [[unlikely]]
				{
					return false;
				}
				new_in_arena = true;
			}
			else
			{
				new_buf = val_alloc_adapter::allocate(new_cap);
				if (new_buf == nullptr) [[unlikely]]
				{
					return false;
				}
			}
		}
		if (vals_ != nullptr && val_count_ != 0u)
		{
			FAST_IO_IF_CONSTEVAL
			{
				for (::std::size_t i{}; i != val_count_; ++i)
				{
					new_buf[i] = vals_[i];
				}
			}
			else
			{
				__builtin_memcpy(new_buf, vals_, val_count_ * sizeof(val_type));
			}
		}
		::std::size_t const saved_count{val_count_};
		free_vals();
		vals_ = new_buf;
		val_cap_ = new_cap;
		val_count_ = saved_count;
		vals_in_arena_ = new_in_arena;
		vals_ext_window_ = false;
		return true;
	}

	[[nodiscard]] inline constexpr val_type *vals_data_mut() noexcept
	{
		return vals_;
	}
	[[nodiscard]] inline constexpr ::std::size_t vals_capacity() const noexcept
	{
		return val_cap_;
	}
	inline constexpr void set_counts(
		::std::size_t vcount,
		::std::size_t rbytes,
		::std::size_t mdepth = 0u,
		::std::size_t ccount = SIZE_MAX) noexcept
	{
		val_count_ = vcount;
		ctn_count_ = (ccount > vcount ? vcount : ccount);
		read_bytes_ = rbytes;
		max_depth_ = mdepth;
	}

	[[nodiscard]] inline constexpr basic_mut_doc<Config> to_mut_doc() const FAST_IO_HERBCEPTIONS_THROWS;
};

/// @brief Mutable JSON value node using `yyjson_mut_val`'s circular singly-linked list (`uni.tail` -> last element,
///        `tail->next` -> first element) for $O(1)$ `append`, `prepend`, and zero-reallocation arena edits!
template <typename Config>
struct basic_mut_val
{
	using config_type = Config;
	using char_type = typename Config::char_type;
	using sint_type = typename Config::sint_type;
	using uint_type = typename Config::uint_type;
	using real_type = typename Config::real_type;
	using string_view_type = ::fast_io::containers::basic_string_view<char_type>;

	union payload_union
	{
		uint_type u;
		sint_type i;
		real_type r;
		char_type const *str;
		void const *ext;
		basic_mut_val *tail; ///< Circular list tail: for `arr`, `tail->next` is head; for `obj`, `tail` is last key (`tail->next->next` is first key).

		constexpr payload_union() noexcept : u{}
		{}
	};

	::std::uint_least64_t tag{};
	payload_union uni{};
	basic_mut_val *next{};

	[[nodiscard]] inline constexpr type get_type() const noexcept
	{
		return static_cast<type>(tag & type_mask);
	}
	[[nodiscard]] inline constexpr subtype get_subtype() const noexcept
	{
		return static_cast<subtype>(tag & subtype_mask);
	}
	[[nodiscard]] inline constexpr ext_num_kind get_ext_kind() const noexcept
	{
		return static_cast<ext_num_kind>(tag & ext_kind_mask);
	}
	[[nodiscard]] inline constexpr ::std::size_t raw_len() const noexcept
	{
		return static_cast<::std::size_t>(tag >> tag_len_shift);
	}

	[[nodiscard]] inline constexpr bool is_null() const noexcept
	{
		return get_type() == type::null;
	}
	[[nodiscard]] inline constexpr bool is_bool() const noexcept
	{
		return get_type() == type::boolean;
	}
	[[nodiscard]] inline constexpr bool is_true() const noexcept
	{
		return (tag & (type_mask | subtype_mask)) ==
			   (static_cast<::std::uint_least64_t>(type::boolean) | static_cast<::std::uint_least64_t>(subtype::true_v));
	}
	[[nodiscard]] inline constexpr bool is_num() const noexcept
	{
		return get_type() == type::num;
	}
	[[nodiscard]] inline constexpr bool is_raw() const noexcept
	{
		return get_type() == type::raw;
	}
	[[nodiscard]] inline constexpr bool is_str() const noexcept
	{
		return get_type() == type::str;
	}
	[[nodiscard]] inline constexpr bool is_str_noesc() const noexcept
	{
		return (tag & (type_mask | subtype_mask)) ==
			   (static_cast<::std::uint_least64_t>(type::str) | static_cast<::std::uint_least64_t>(subtype::noesc));
	}
	[[nodiscard]] inline constexpr bool is_arr() const noexcept
	{
		return get_type() == type::arr;
	}
	[[nodiscard]] inline constexpr bool is_obj() const noexcept
	{
		return get_type() == type::obj;
	}
	[[nodiscard]] inline constexpr bool is_ctn() const noexcept
	{
		return is_arr() || is_obj();
	}
	[[nodiscard]] inline constexpr ::std::size_t size() const noexcept
	{
		return is_ctn() || is_str() || is_raw() ? raw_len() : 0u;
	}
	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return size() == 0u;
	}

	[[nodiscard]] inline constexpr string_view_type unsafe_str_view() const noexcept
	{
		return string_view_type{uni.str, raw_len()};
	}

	template <typename T>
	[[nodiscard]] inline constexpr bool try_get(T &out, read_flag flg = read_flag::noflag) const noexcept
	{
		using clean_t = ::std::remove_cvref_t<T>;
		if constexpr (details::yyjson_bool<clean_t>)
		{
			if (!is_bool())
			{
				return false;
			}
			out = is_true();
			return true;
		}
		else if constexpr (::std::same_as<clean_t, string_view_type> ||
						   ::std::same_as<clean_t, ::std::basic_string_view<char_type>>)
		{
			if (!is_str() && !is_raw())
			{
				return false;
			}
			out = clean_t{uni.str, raw_len()};
			return true;
		}
		else if constexpr (details::yyjson_any_number<clean_t>)
		{
			if (is_raw())
			{
				return details::parse_number_token_exact(uni.str, uni.str + raw_len(), out, flg);
			}
			if (!is_num())
			{
				return false;
			}
			switch (get_subtype())
			{
			case subtype::uint:
				return details::try_convert_number(uni.u, out);
			case subtype::sint:
				return details::try_convert_number(uni.i, out);
			case subtype::real:
				return details::try_convert_number(uni.r, out);
			case subtype::ext_num:
				return details::extract_extended_number<char_type>(get_ext_kind(), uni.ext, out, flg);
			default:
				return false;
			}
		}
		else
		{
			return false;
		}
	}

	template <typename T>
	[[nodiscard]] inline constexpr T get(read_flag flg = read_flag::noflag) const FAST_IO_HERBCEPTIONS_THROWS
	{
		T out{};
		if (!try_get(out, flg)) [[unlikely]]
		{
			throw_yyjson_error(is_num() || is_raw() ? errc::numeric_overflow : errc::type_mismatch);
		}
		return out;
	}

	/// @brief $O(1)$ circular-list append to a mutable array.
	inline constexpr bool arr_append(basic_mut_val *item) noexcept
	{
		if (!is_arr() || item == nullptr) [[unlikely]]
		{
			return false;
		}
		::std::size_t const len{raw_len()};
		if (len == 0u)
		{
			item->next = item;
			uni.tail = item;
		}
		else
		{
			item->next = uni.tail->next;
			uni.tail->next = item;
			uni.tail = item;
		}
		tag = ((static_cast<::std::uint_least64_t>(len + 1u)) << tag_len_shift) | (tag & tag_byte_mask);
		return true;
	}

	/// @brief $O(1)$ circular-list prepend to a mutable array.
	inline constexpr bool arr_prepend(basic_mut_val *item) noexcept
	{
		if (!is_arr() || item == nullptr) [[unlikely]]
		{
			return false;
		}
		::std::size_t const len{raw_len()};
		if (len == 0u)
		{
			item->next = item;
			uni.tail = item;
		}
		else
		{
			item->next = uni.tail->next;
			uni.tail->next = item;
		}
		tag = ((static_cast<::std::uint_least64_t>(len + 1u)) << tag_len_shift) | (tag & tag_byte_mask);
		return true;
	}

	inline constexpr bool arr_insert(::std::size_t idx, basic_mut_val *item) noexcept
	{
		if (!is_arr() || item == nullptr) [[unlikely]]
		{
			return false;
		}
		::std::size_t const len{raw_len()};
		if (idx > len)
		{
			return false;
		}
		if (idx == len)
		{
			return arr_append(item);
		}
		if (idx == 0u)
		{
			return arr_prepend(item);
		}
		basic_mut_val *prev{uni.tail->next};
		for (::std::size_t i{1u}; i != idx; ++i)
		{
			prev = prev->next;
		}
		item->next = prev->next;
		prev->next = item;
		tag = ((static_cast<::std::uint_least64_t>(len + 1u)) << tag_len_shift) | (tag & tag_byte_mask);
		return true;
	}

	inline constexpr basic_mut_val *arr_remove(::std::size_t idx) noexcept
	{
		if (!is_arr()) [[unlikely]]
		{
			return nullptr;
		}
		::std::size_t const len{raw_len()};
		if (idx >= len)
		{
			return nullptr;
		}
		if (len == 1u)
		{
			basic_mut_val *removed{uni.tail};
			uni.tail = nullptr;
			tag &= tag_byte_mask;
			return removed;
		}
		basic_mut_val *prev{uni.tail};
		for (::std::size_t i{}; i != idx; ++i)
		{
			prev = prev->next;
		}
		basic_mut_val *removed{prev->next};
		prev->next = removed->next;
		if (removed == uni.tail)
		{
			uni.tail = prev;
		}
		tag = ((static_cast<::std::uint_least64_t>(len - 1u)) << tag_len_shift) | (tag & tag_byte_mask);
		return removed;
	}

	/// @brief $O(1)$ circular-list append of `(key, val)` to a mutable object.
	inline constexpr bool obj_add(basic_mut_val *key_node, basic_mut_val *val_node) noexcept
	{
		if (!is_obj() || key_node == nullptr || !key_node->is_str() || val_node == nullptr) [[unlikely]]
		{
			return false;
		}
		::std::size_t const len{raw_len()};
		key_node->next = val_node;
		if (len == 0u)
		{
			val_node->next = key_node;
			uni.tail = key_node;
		}
		else
		{
			basic_mut_val *head_key{uni.tail->next->next};
			val_node->next = head_key;
			uni.tail->next->next = key_node;
			uni.tail = key_node;
		}
		tag = ((static_cast<::std::uint_least64_t>(len + 1u)) << tag_len_shift) | (tag & tag_byte_mask);
		return true;
	}

	/// @brief Replaces first matching key or appends `(key_node, val_node)`.
	inline constexpr bool obj_put(basic_mut_val *key_node, basic_mut_val *val_node) noexcept
	{
		if (!is_obj() || key_node == nullptr || !key_node->is_str() || val_node == nullptr) [[unlikely]]
		{
			return false;
		}
		::std::size_t const len{raw_len()};
		if (len == 0u)
		{
			return obj_add(key_node, val_node);
		}
		basic_mut_val *k{uni.tail->next->next};
		for (::std::size_t i{}; i != len; ++i)
		{
			basic_mut_val *v{k->next};
			if (details::str_bytes_equal(k->uni.str, k->raw_len(), key_node->uni.str, key_node->raw_len()))
			{
				val_node->next = v->next;
				k->next = val_node;
				return true;
			}
			k = v->next;
		}
		return obj_add(key_node, val_node);
	}

	inline constexpr basic_mut_val *obj_remove(::std::basic_string_view<char_type> key) noexcept
	{
		if (!is_obj()) [[unlikely]]
		{
			return nullptr;
		}
		::std::size_t const len{raw_len()};
		if (len == 0u)
		{
			return nullptr;
		}
		basic_mut_val *prev_key{uni.tail};
		basic_mut_val *k{prev_key->next->next};
		for (::std::size_t i{}; i != len; ++i)
		{
			basic_mut_val *v{k->next};
			if (details::str_bytes_equal(k->uni.str, k->raw_len(), key.data(), key.size()))
			{
				if (len == 1u)
				{
					uni.tail = nullptr;
					tag &= tag_byte_mask;
				}
				else
				{
					prev_key->next->next = v->next;
					if (k == uni.tail)
					{
						uni.tail = prev_key;
					}
					tag = ((static_cast<::std::uint_least64_t>(len - 1u)) << tag_len_shift) | (tag & tag_byte_mask);
				}
				return v;
			}
			prev_key = k;
			k = v->next;
		}
		return nullptr;
	}

	[[nodiscard]] inline constexpr basic_mut_val *find_index(::std::size_t idx) const noexcept
	{
		if (!is_arr())
		{
			return nullptr;
		}
		::std::size_t const len{raw_len()};
		if (idx >= len)
		{
			return nullptr;
		}
		basic_mut_val *cur{uni.tail->next};
		for (::std::size_t i{}; i != idx; ++i)
		{
			cur = cur->next;
		}
		return cur;
	}

	[[nodiscard]] inline constexpr basic_mut_val *find(::std::basic_string_view<char_type> key) const noexcept
	{
		if (!is_obj())
		{
			return nullptr;
		}
		::std::size_t const len{raw_len()};
		if (len == 0u)
		{
			return nullptr;
		}
		basic_mut_val *k{uni.tail->next->next};
		for (::std::size_t i{}; i != len; ++i)
		{
			basic_mut_val *v{k->next};
			if (details::str_bytes_equal(k->uni.str, k->raw_len(), key.data(), key.size()))
			{
				return v;
			}
			k = v->next;
		}
		return nullptr;
	}

	template <typename StrLike>
		requires(::std::same_as<::std::remove_cvref_t<StrLike>, string_view_type> ||
				 (::std::is_convertible_v<StrLike const &, char_type const *> &&
				  !::std::integral<::std::remove_cvref_t<StrLike>> &&
				  !::std::same_as<::std::remove_cvref_t<StrLike>, ::std::nullptr_t>))
	[[nodiscard]] inline constexpr basic_mut_val *find(StrLike const &key) const noexcept
	{
		if constexpr (::std::same_as<::std::remove_cvref_t<StrLike>, string_view_type>)
		{
			return find(::std::basic_string_view<char_type>{key.data(), key.size()});
		}
		else
		{
			char_type const *const p{key};
			return p != nullptr ? find(::std::basic_string_view<char_type>{p, details::cstr_len(p)}) : nullptr;
		}
	}

	struct mut_array_iterator
	{
		basic_mut_val *cur{};
		::std::size_t rem{};

		[[nodiscard]] inline constexpr basic_mut_val &operator*() const noexcept
		{
			return *cur;
		}
		[[nodiscard]] inline constexpr basic_mut_val *operator->() const noexcept
		{
			return cur;
		}
		inline constexpr mut_array_iterator &operator++() noexcept
		{
			cur = cur->next;
			--rem;
			return *this;
		}
		[[nodiscard]] inline constexpr bool operator==(mut_array_iterator const &o) const noexcept
		{
			return rem == o.rem;
		}
	};

	struct mut_array_view
	{
		basic_mut_val const *arr_val{};
		[[nodiscard]] inline constexpr ::std::size_t size() const noexcept
		{
			return arr_val ? arr_val->raw_len() : 0u;
		}
		[[nodiscard]] inline constexpr mut_array_iterator begin() const noexcept
		{
			::std::size_t const n{size()};
			return {n == 0u ? nullptr : arr_val->uni.tail->next, n};
		}
		[[nodiscard]] inline constexpr mut_array_iterator end() const noexcept
		{
			return {nullptr, 0u};
		}
	};

	struct mut_obj_member
	{
		string_view_type key;
		basic_mut_val &val;
	};

	struct mut_object_iterator
	{
		basic_mut_val *cur_key{};
		::std::size_t rem{};

		[[nodiscard]] inline constexpr mut_obj_member operator*() const noexcept
		{
			return {cur_key->unsafe_str_view(), *(cur_key->next)};
		}
		inline constexpr mut_object_iterator &operator++() noexcept
		{
			cur_key = cur_key->next->next;
			--rem;
			return *this;
		}
		[[nodiscard]] inline constexpr bool operator==(mut_object_iterator const &o) const noexcept
		{
			return rem == o.rem;
		}
	};

	struct mut_object_view
	{
		basic_mut_val const *obj_val{};
		[[nodiscard]] inline constexpr ::std::size_t size() const noexcept
		{
			return obj_val ? obj_val->raw_len() : 0u;
		}
		[[nodiscard]] inline constexpr mut_object_iterator begin() const noexcept
		{
			::std::size_t const n{size()};
			return {n == 0u ? nullptr : obj_val->uni.tail->next->next, n};
		}
		[[nodiscard]] inline constexpr mut_object_iterator end() const noexcept
		{
			return {nullptr, 0u};
		}
	};

	[[nodiscard]] inline constexpr mut_array_view as_array() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!is_arr()) [[unlikely]]
		{
			throw_yyjson_error(errc::type_mismatch);
		}
		return {this};
	}

	[[nodiscard]] inline constexpr mut_object_view as_object() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!is_obj()) [[unlikely]]
		{
			throw_yyjson_error(errc::type_mismatch);
		}
		return {this};
	}

	[[nodiscard]] friend inline constexpr bool operator==(basic_mut_val const &a, basic_mut_val const &b) noexcept
	{
		type const ta{a.get_type()};
		if (ta != b.get_type())
		{
			return false;
		}
		switch (ta)
		{
		case type::none:
		case type::null:
			return true;
		case type::boolean:
			return a.is_true() == b.is_true();
		case type::str:
		case type::raw:
			return details::str_bytes_equal(a.uni.str, a.raw_len(), b.uni.str, b.raw_len());
		case type::num:
		{
			double da{}, db{};
			if (a.try_get(da) && b.try_get(db))
			{
				return da == db;
			}
			return false;
		}
		case type::arr:
		{
			if (a.raw_len() != b.raw_len())
			{
				return false;
			}
			mut_array_view const ava{__builtin_addressof(a)};
			mut_array_view const avb{__builtin_addressof(b)};
			auto ia{ava.begin()};
			auto ib{avb.begin()};
			auto const ea{ava.end()};
			for (; ia != ea; ++ia, ++ib)
			{
				if (!(*ia == *ib))
				{
					return false;
				}
			}
			return true;
		}
		case type::obj:
		{
			if (a.raw_len() != b.raw_len())
			{
				return false;
			}
			for (auto [k, v] : mut_object_view{__builtin_addressof(a)})
			{
				auto const *bv{b.find({k.data(), k.size()})};
				if (bv == nullptr || !(v == *bv))
				{
					return false;
				}
			}
			return true;
		}
		default:
			return false;
		}
	}
};

/// @brief Mutable JSON document (`yyjson_mut_doc` C++20 counterpart) with arena-backed node/string creation,
///        transactional rollback (`transaction`), RFC 6901 JSON Pointer, RFC 6902 Atomic JSON Patch, and RFC 7386 Merge Patch!
template <typename Config>
class basic_mut_doc
{
public:
	using config_type = Config;
	using mut_val_type = basic_mut_val<Config>;
	using imut_val_type = basic_val<Config>;
	using char_type = typename Config::char_type;
	using sint_type = typename Config::sint_type;
	using uint_type = typename Config::uint_type;
	using real_type = typename Config::real_type;
	using allocator_type = typename Config::allocator_type;

private:
	mut_val_type *root_{};
	basic_arena<allocator_type> arena_{};

	[[nodiscard]] inline constexpr mut_val_type *alloc_node() FAST_IO_HERBCEPTIONS_THROWS
	{
		FAST_IO_IF_CONSTEVAL
		{
			// Note: under constant evaluation, allocate via arena or track; for simplicity use construct in arena.
		}
		auto *n{arena_.template construct<mut_val_type>()};
		if (n == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::memory_allocation);
		}
		return n;
	}

	static inline constexpr ::std::size_t count_subtree_vals(mut_val_type const *v) noexcept
	{
		if (v == nullptr)
		{
			return 0u;
		}
		if (v->is_arr())
		{
			::std::size_t sum{1u};
			for (auto const &child : typename mut_val_type::mut_array_view{v})
			{
				sum += count_subtree_vals(__builtin_addressof(child));
			}
			return sum;
		}
		if (v->is_obj())
		{
			::std::size_t sum{1u};
			for (auto [k, child] : typename mut_val_type::mut_object_view{v})
			{
				(void)k;
				sum += 1u + count_subtree_vals(__builtin_addressof(child));
			}
			return sum;
		}
		return 1u;
	}

	inline constexpr void flatten_into_doc(
		mut_val_type const *src, basic_doc<Config> &dst_doc, ::std::size_t &cursor) const FAST_IO_HERBCEPTIONS_THROWS
	{
		auto *vals{dst_doc.vals_data_mut()};
		::std::size_t const my_idx{cursor++};
		vals[my_idx].tag = src->tag;
		if (src->is_arr())
		{
			for (auto const &child : src->as_array())
			{
				flatten_into_doc(__builtin_addressof(child), dst_doc, cursor);
			}
			vals[my_idx].uni.ofs = cursor - my_idx;
		}
		else if (src->is_obj())
		{
			::std::size_t const n{src->raw_len()};
			if (n != 0u)
			{
				mut_val_type const *k{src->uni.tail->next->next};
				for (::std::size_t i{}; i != n; ++i)
				{
					mut_val_type const *v{k->next};
					// Copy key into dst_doc arena
					::std::size_t const klen{k->raw_len()};
					auto *kchars{dst_doc.arena().template allocate_chars<char_type>(klen + 1u)};
					if (kchars == nullptr) [[unlikely]]
					{
						throw_yyjson_error(errc::memory_allocation);
					}
					if (klen != 0u)
					{
						details::copy_elems(kchars, k->uni.str, klen);
					}
					kchars[klen] = char_type{};
					::std::size_t const k_idx{cursor++};
					vals[k_idx].tag = k->tag;
					vals[k_idx].uni.str = kchars;
					flatten_into_doc(v, dst_doc, cursor);
					k = v->next;
				}
			}
			vals[my_idx].uni.ofs = cursor - my_idx;
		}
		else if (src->is_str() || src->is_raw())
		{
			::std::size_t const slen{src->raw_len()};
			auto *schars{dst_doc.arena().template allocate_chars<char_type>(slen + 1u)};
			if (schars == nullptr) [[unlikely]]
			{
				throw_yyjson_error(errc::memory_allocation);
			}
			if (slen != 0u)
			{
				details::copy_elems(schars, src->uni.str, slen);
			}
			schars[slen] = char_type{};
			vals[my_idx].uni.str = schars;
		}
		else if (src->is_num() && src->get_subtype() == subtype::ext_num)
		{
			auto const *old_slab{static_cast<details::ext_num_slab<char_type> const *>(src->uni.ext)};
			auto *new_slab{dst_doc.arena().template construct<details::ext_num_slab<char_type>>(*old_slab)};
			if (new_slab == nullptr) [[unlikely]]
			{
				throw_yyjson_error(errc::memory_allocation);
			}
			if (src->get_ext_kind() == ext_num_kind::bigint)
			{
				::std::size_t const blen{old_slab->data.slice.len};
				auto *bchars{dst_doc.arena().template allocate_chars<char_type>(blen)};
				if (bchars == nullptr) [[unlikely]]
				{
					throw_yyjson_error(errc::memory_allocation);
				}
				details::copy_elems(bchars, old_slab->data.slice.ptr, blen);
				new_slab->data.slice.ptr = bchars;
			}
			vals[my_idx].uni.ext = new_slab;
		}
		else
		{
			switch (src->get_type())
			{
			case type::num:
				if (src->get_subtype() == subtype::uint)
				{
					vals[my_idx].uni.u = src->uni.u;
				}
				else if (src->get_subtype() == subtype::sint)
				{
					vals[my_idx].uni.i = src->uni.i;
				}
				else
				{
					vals[my_idx].uni.r = src->uni.r;
				}
				break;
			default:
				break;
			}
		}
	}

public:
	constexpr basic_mut_doc() noexcept = default;
	constexpr basic_mut_doc(void *external_pool, ::std::size_t pool_bytes, bool allow_heap_fallback = false) noexcept
		: arena_{external_pool, pool_bytes, allow_heap_fallback}
	{}

	constexpr basic_mut_doc(basic_mut_doc const &) = delete;
	constexpr basic_mut_doc &operator=(basic_mut_doc const &) = delete;
	constexpr basic_mut_doc(basic_mut_doc &&other) noexcept
		: root_{other.root_}, arena_{::std::move(other.arena_)}
	{
		other.root_ = nullptr;
	}
	constexpr basic_mut_doc &operator=(basic_mut_doc &&other) noexcept
	{
		if (this != __builtin_addressof(other))
		{
			root_ = other.root_;
			arena_ = ::std::move(other.arena_);
			other.root_ = nullptr;
		}
		return *this;
	}

	inline constexpr void clear() noexcept
	{
		root_ = nullptr;
		arena_.clear();
	}

	[[nodiscard]] inline constexpr bool has_root() const noexcept
	{
		return root_ != nullptr;
	}
	[[nodiscard]] inline constexpr explicit operator bool() const noexcept
	{
		return root_ != nullptr;
	}
	[[nodiscard]] inline constexpr mut_val_type *root_ptr() noexcept
	{
		return root_;
	}
	[[nodiscard]] inline constexpr mut_val_type const *root_ptr() const noexcept
	{
		return root_;
	}
	inline constexpr void set_root(mut_val_type *r) noexcept
	{
		root_ = r;
	}

	[[nodiscard]] inline constexpr mut_val_type &root() FAST_IO_HERBCEPTIONS_THROWS
	{
		if (root_ == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::empty_content);
		}
		return *root_;
	}

	[[nodiscard]] inline constexpr mut_val_type const &root() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (root_ == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::empty_content);
		}
		return *root_;
	}

	[[nodiscard]] inline constexpr basic_arena<allocator_type> &arena() noexcept
	{
		return arena_;
	}

	// --- Node Factories ---
	[[nodiscard]] inline constexpr mut_val_type *null() FAST_IO_HERBCEPTIONS_THROWS
	{
		auto *v{alloc_node()};
		v->tag = static_cast<::std::uint_least64_t>(type::null);
		return v;
	}

	[[nodiscard]] inline constexpr mut_val_type *boolean(bool b) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto *v{alloc_node()};
		v->tag = static_cast<::std::uint_least64_t>(type::boolean) |
				 static_cast<::std::uint_least64_t>(b ? subtype::true_v : subtype::false_v);
		return v;
	}

	template <details::yyjson_any_number NumT>
	[[nodiscard]] inline constexpr mut_val_type *num(NumT const &value) FAST_IO_HERBCEPTIONS_THROWS
	{
		using clean_t = ::std::remove_cvref_t<NumT>;
		auto *v{alloc_node()};
		if constexpr (details::yyjson_unsigned_int<clean_t>)
		{
			if constexpr (sizeof(clean_t) <= sizeof(uint_type))
			{
				v->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::uint);
				v->uni.u = static_cast<uint_type>(value);
				return v;
			}
			else
			{
				uint_type narrowed{};
				if (details::try_convert_number(value, narrowed))
				{
					v->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::uint);
					v->uni.u = narrowed;
					return v;
				}
				if (!details::store_extended_number_in_val<Config>(arena_, v->tag, v->uni.ext, value)) [[unlikely]]
				{
					throw_yyjson_error(errc::memory_allocation);
				}
				return v;
			}
		}
		else if constexpr (details::yyjson_signed_int<clean_t>)
		{
			if (value >= 0)
			{
				using u_t = ::fast_io::details::my_make_unsigned_t<clean_t>;
				auto const uv{static_cast<u_t>(value)};
				uint_type narrowed{};
				if (details::try_convert_number(uv, narrowed))
				{
					v->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::uint);
					v->uni.u = narrowed;
					return v;
				}
			}
			sint_type snarrowed{};
			if (details::try_convert_number(value, snarrowed))
			{
				v->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::sint);
				v->uni.i = snarrowed;
				return v;
			}
			void const *ext_p{};
			if (!details::store_extended_number_in_val<Config>(arena_, v->tag, ext_p, value)) [[unlikely]]
			{
				throw_yyjson_error(errc::memory_allocation);
			}
			v->uni.ext = ext_p;
			return v;
		}
		else if constexpr (details::yyjson_binary_float<clean_t>)
		{
			if constexpr (::std::same_as<clean_t, real_type> ||
						  (sizeof(clean_t) <= sizeof(real_type) && details::yyjson_binary_float<real_type>))
			{
				real_type rv{};
				if (details::try_convert_number(value, rv))
				{
					v->tag = static_cast<::std::uint_least64_t>(type::num) | static_cast<::std::uint_least64_t>(subtype::real);
					v->uni.r = rv;
					return v;
				}
			}
			void const *ext_p{};
			if (!details::store_extended_number_in_val<Config>(arena_, v->tag, ext_p, value)) [[unlikely]]
			{
				throw_yyjson_error(errc::memory_allocation);
			}
			v->uni.ext = ext_p;
			return v;
		}
		else
		{
			// Decimal (`dec32..dec128`) or `bigint`: preserve exact decimal cohort/precision via extended slab!
			void const *ext_p{};
			if (!details::store_extended_number_in_val<Config>(arena_, v->tag, ext_p, value)) [[unlikely]]
			{
				throw_yyjson_error(errc::memory_allocation);
			}
			v->uni.ext = ext_p;
			return v;
		}
	}

	[[nodiscard]] inline constexpr mut_val_type *str_ref(::std::basic_string_view<char_type> sv) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto *v{alloc_node()};
		v->tag = (static_cast<::std::uint_least64_t>(sv.size()) << tag_len_shift) |
				 static_cast<::std::uint_least64_t>(type::str);
		v->uni.str = sv.data();
		return v;
	}

	[[nodiscard]] inline constexpr mut_val_type *str(::std::basic_string_view<char_type> sv) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto *v{alloc_node()};
		auto *buf{arena_.template allocate_chars<char_type>(sv.size() + 1u)};
		if (buf == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::memory_allocation);
		}
		if (!sv.empty())
		{
			details::copy_elems(buf, sv.data(), sv.size());
		}
		buf[sv.size()] = char_type{};
		v->tag = (static_cast<::std::uint_least64_t>(sv.size()) << tag_len_shift) |
				 static_cast<::std::uint_least64_t>(type::str);
		v->uni.str = buf;
		return v;
	}

	[[nodiscard]] inline constexpr mut_val_type *raw(::std::basic_string_view<char_type> sv) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto *v{alloc_node()};
		auto *buf{arena_.template allocate_chars<char_type>(sv.size() + 1u)};
		if (buf == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::memory_allocation);
		}
		if (!sv.empty())
		{
			details::copy_elems(buf, sv.data(), sv.size());
		}
		buf[sv.size()] = char_type{};
		v->tag = (static_cast<::std::uint_least64_t>(sv.size()) << tag_len_shift) |
				 static_cast<::std::uint_least64_t>(type::raw);
		v->uni.str = buf;
		return v;
	}

	[[nodiscard]] inline constexpr mut_val_type *arr() FAST_IO_HERBCEPTIONS_THROWS
	{
		auto *v{alloc_node()};
		v->tag = static_cast<::std::uint_least64_t>(type::arr);
		return v;
	}

	[[nodiscard]] inline constexpr mut_val_type *obj() FAST_IO_HERBCEPTIONS_THROWS
	{
		auto *v{alloc_node()};
		v->tag = static_cast<::std::uint_least64_t>(type::obj);
		return v;
	}

	/// @brief Deep-clones an immutable `basic_val` subtree into this `basic_mut_doc`.
	[[nodiscard]] inline constexpr mut_val_type *clone_from(imut_val_type const &src) FAST_IO_HERBCEPTIONS_THROWS
	{
		switch (src.get_type())
		{
		case type::null:
			return null();
		case type::boolean:
			return boolean(src.is_true());
		case type::str:
			return str({src.uni.str, src.raw_len()});
		case type::raw:
			return raw({src.uni.str, src.raw_len()});
		case type::num:
		{
			auto *v{alloc_node()};
			v->tag = src.tag;
			if (src.get_subtype() == subtype::uint)
			{
				v->uni.u = src.uni.u;
			}
			else if (src.get_subtype() == subtype::sint)
			{
				v->uni.i = src.uni.i;
			}
			else if (src.get_subtype() == subtype::real)
			{
				v->uni.r = src.uni.r;
			}
			else
			{
				auto const *old_slab{static_cast<details::ext_num_slab<char_type> const *>(src.uni.ext)};
				auto *new_slab{arena_.template construct<details::ext_num_slab<char_type>>(*old_slab)};
				if (new_slab == nullptr) [[unlikely]]
				{
					throw_yyjson_error(errc::memory_allocation);
				}
				if (src.get_ext_kind() == ext_num_kind::bigint)
				{
					::std::size_t const blen{old_slab->data.slice.len};
					auto *bchars{arena_.template allocate_chars<char_type>(blen)};
					if (bchars == nullptr) [[unlikely]]
					{
						throw_yyjson_error(errc::memory_allocation);
					}
					details::copy_elems(bchars, old_slab->data.slice.ptr, blen);
					new_slab->data.slice.ptr = bchars;
				}
				v->uni.ext = new_slab;
			}
			return v;
		}
		case type::arr:
		{
			auto *a{arr()};
			for (auto const &elem : src.as_array())
			{
				a->arr_append(clone_from(elem));
			}
			return a;
		}
		case type::obj:
		{
			auto *o{obj()};
			for (auto [k, val] : src.as_object())
			{
				o->obj_add(str({k.data(), k.size()}), clone_from(val));
			}
			return o;
		}
		default:
			return null();
		}
	}

	/// @brief Deep-clones a `basic_mut_val` subtree into this `basic_mut_doc`.
	[[nodiscard]] inline constexpr mut_val_type *clone_mut(mut_val_type const &src) FAST_IO_HERBCEPTIONS_THROWS
	{
		switch (src.get_type())
		{
		case type::null:
			return null();
		case type::boolean:
			return boolean(src.is_true());
		case type::str:
			return str({src.uni.str, src.raw_len()});
		case type::raw:
			return raw({src.uni.str, src.raw_len()});
		case type::num:
		{
			auto *v{alloc_node()};
			v->tag = src.tag;
			if (src.get_subtype() == subtype::uint)
			{
				v->uni.u = src.uni.u;
			}
			else if (src.get_subtype() == subtype::sint)
			{
				v->uni.i = src.uni.i;
			}
			else if (src.get_subtype() == subtype::real)
			{
				v->uni.r = src.uni.r;
			}
			else
			{
				auto const *old_slab{static_cast<details::ext_num_slab<char_type> const *>(src.uni.ext)};
				auto *new_slab{arena_.template construct<details::ext_num_slab<char_type>>(*old_slab)};
				if (new_slab == nullptr) [[unlikely]]
				{
					throw_yyjson_error(errc::memory_allocation);
				}
				if (src.get_ext_kind() == ext_num_kind::bigint)
				{
					::std::size_t const blen{old_slab->data.slice.len};
					auto *bchars{arena_.template allocate_chars<char_type>(blen)};
					if (bchars == nullptr) [[unlikely]]
					{
						throw_yyjson_error(errc::memory_allocation);
					}
					details::copy_elems(bchars, old_slab->data.slice.ptr, blen);
					new_slab->data.slice.ptr = bchars;
				}
				v->uni.ext = new_slab;
			}
			return v;
		}
		case type::arr:
		{
			auto *a{arr()};
			for (auto const &elem : src.as_array())
			{
				a->arr_append(clone_mut(elem));
			}
			return a;
		}
		case type::obj:
		{
			auto *o{obj()};
			for (auto [k, val] : src.as_object())
			{
				o->obj_add(str({k.data(), k.size()}), clone_mut(val));
			}
			return o;
		}
		default:
			return null();
		}
	}

	/// @brief Materializes an immutable flat `basic_doc<Config>` (`yyjson_mut_doc_imut_copy`).
	[[nodiscard]] inline constexpr basic_doc<Config> to_doc() const FAST_IO_HERBCEPTIONS_THROWS
	{
		if (root_ == nullptr)
		{
			return {};
		}
		basic_doc<Config> out{};
		::std::size_t const total{count_subtree_vals(root_)};
		if (!out.reserve_vals(total)) [[unlikely]]
		{
			throw_yyjson_error(errc::memory_allocation);
		}
		::std::size_t cursor{};
		flatten_into_doc(root_, out, cursor);
		out.set_counts(cursor, 0u);
		return FAST_IO_YYJSON_HC_MOVE_RETURN(out);
	}

	/// @brief RFC 6901 JSON Pointer lookup on `basic_mut_doc`.
	[[nodiscard]] inline constexpr mut_val_type *ptr_get(::std::basic_string_view<char_type> pointer) const noexcept
	{
		if (root_ == nullptr)
		{
			return nullptr;
		}
		if (pointer.empty())
		{
			return root_;
		}
		if (pointer[0] != static_cast<char_type>(u8'/'))
		{
			return nullptr;
		}
		char_type scratch[512];
		char_type const *cur{pointer.data()};
		char_type const *const end{pointer.data() + pointer.size()};
		mut_val_type *node{root_};
		while (cur != end)
		{
			++cur;
			char_type const *tok_p{};
			::std::size_t tok_n{};
			if (!details::decode_json_pointer_token(cur, end, scratch, sizeof(scratch) / sizeof(char_type), tok_p, tok_n))
			{
				return nullptr;
			}
			if (node->is_obj())
			{
				node = node->find(::std::basic_string_view<char_type>{tok_p, tok_n});
			}
			else if (node->is_arr())
			{
				::std::size_t idx{};
				if (!details::parse_array_index_token(tok_p, tok_n, idx))
				{
					return nullptr;
				}
				node = node->find_index(idx);
			}
			else
			{
				return nullptr;
			}
			if (node == nullptr)
			{
				return nullptr;
			}
		}
		return node;
	}

private:
	[[nodiscard]] inline constexpr bool resolve_parent_and_leaf(
		::std::basic_string_view<char_type> pointer,
		mut_val_type *&parent_out,
		char_type *leaf_scratch, ::std::size_t scratch_cap,
		char_type const *&leaf_p, ::std::size_t &leaf_n) const noexcept
	{
		if (pointer.empty() || pointer[0] != static_cast<char_type>(u8'/') || root_ == nullptr)
		{
			return false;
		}
		::std::size_t last_slash{};
		for (::std::size_t i{}; i != pointer.size(); ++i)
		{
			if (pointer[i] == static_cast<char_type>(u8'/'))
			{
				last_slash = i;
			}
		}
		mut_val_type *parent{last_slash == 0u ? root_ : ptr_get(pointer.substr(0u, last_slash))};
		if (parent == nullptr)
		{
			return false;
		}
		char_type const *cur{pointer.data() + last_slash + 1u};
		char_type const *end{pointer.data() + pointer.size()};
		if (!details::decode_json_pointer_token(cur, end, leaf_scratch, scratch_cap, leaf_p, leaf_n))
		{
			return false;
		}
		parent_out = parent;
		return true;
	}

public:
	/// @brief RFC 6902 `add` operation on `basic_mut_doc`.
	[[nodiscard]] inline constexpr bool ptr_add(::std::basic_string_view<char_type> pointer, mut_val_type *new_val) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (new_val == nullptr)
		{
			return false;
		}
		if (pointer.empty())
		{
			root_ = new_val;
			return true;
		}
		mut_val_type *parent{};
		char_type scratch[512];
		char_type const *leaf_p{};
		::std::size_t leaf_n{};
		if (!resolve_parent_and_leaf(pointer, parent, scratch, sizeof(scratch) / sizeof(char_type), leaf_p, leaf_n))
		{
			return false;
		}
		if (parent->is_obj())
		{
			return parent->obj_put(str({leaf_p, leaf_n}), new_val);
		}
		if (parent->is_arr())
		{
			if (leaf_n == 1u && leaf_p[0] == static_cast<char_type>(u8'-'))
			{
				return parent->arr_append(new_val);
			}
			::std::size_t idx{};
			if (!details::parse_array_index_token(leaf_p, leaf_n, idx))
			{
				return false;
			}
			return parent->arr_insert(idx, new_val);
		}
		return false;
	}

	/// @brief RFC 6902 `remove` operation on `basic_mut_doc`.
	[[nodiscard]] inline constexpr mut_val_type *ptr_remove(::std::basic_string_view<char_type> pointer) noexcept
	{
		mut_val_type *parent{};
		char_type scratch[512];
		char_type const *leaf_p{};
		::std::size_t leaf_n{};
		if (!resolve_parent_and_leaf(pointer, parent, scratch, sizeof(scratch) / sizeof(char_type), leaf_p, leaf_n))
		{
			return nullptr;
		}
		if (parent->is_obj())
		{
			return parent->obj_remove({leaf_p, leaf_n});
		}
		if (parent->is_arr())
		{
			::std::size_t idx{};
			if (!details::parse_array_index_token(leaf_p, leaf_n, idx))
			{
				return nullptr;
			}
			return parent->arr_remove(idx);
		}
		return nullptr;
	}

	/// @brief RFC 6902 `replace` operation on `basic_mut_doc`.
	[[nodiscard]] inline constexpr bool ptr_replace(::std::basic_string_view<char_type> pointer, mut_val_type *new_val) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (new_val == nullptr)
		{
			return false;
		}
		if (pointer.empty())
		{
			if (root_ == nullptr)
			{
				return false;
			}
			root_ = new_val;
			return true;
		}
		mut_val_type *parent{};
		char_type scratch[512];
		char_type const *leaf_p{};
		::std::size_t leaf_n{};
		if (!resolve_parent_and_leaf(pointer, parent, scratch, sizeof(scratch) / sizeof(char_type), leaf_p, leaf_n))
		{
			return false;
		}
		if (parent->is_obj())
		{
			if (parent->find({leaf_p, leaf_n}) == nullptr)
			{
				return false;
			}
			return parent->obj_put(str({leaf_p, leaf_n}), new_val);
		}
		if (parent->is_arr())
		{
			::std::size_t idx{};
			if (!details::parse_array_index_token(leaf_p, leaf_n, idx) || idx >= parent->raw_len())
			{
				return false;
			}
			(void)parent->arr_remove(idx);
			return parent->arr_insert(idx, new_val);
		}
		return false;
	}

	/// @brief RAII Transactional DOM Guard: snapshots the current DOM tree into the arena before mutation;
	///        if not `commit()`ted (e.g. an exception or RFC 6902 `test` fails), restores the exact prior tree & reclaims arena memory!
	class transaction
	{
		basic_mut_doc &doc_;
		typename basic_arena<allocator_type>::checkpoint_state cp_;
		mut_val_type *saved_clone_{};
		bool active_{true};

	public:
		explicit constexpr transaction(basic_mut_doc &d) FAST_IO_HERBCEPTIONS_THROWS
			: doc_{d},
			  cp_{},
			  saved_clone_{d.root_ ? d.clone_mut(*d.root_) : nullptr}
		{
			// Take checkpoint right AFTER `saved_clone_` so rollback reclaims all tentative mutations while keeping `saved_clone_` valid!
			cp_ = doc_.arena_.checkpoint();
		}

		transaction(transaction const &) = delete;
		transaction &operator=(transaction const &) = delete;

		inline constexpr void commit() noexcept
		{
			active_ = false;
		}

		inline constexpr void rollback() noexcept
		{
			if (active_)
			{
				doc_.arena_.rollback(cp_);
				doc_.root_ = saved_clone_;
				active_ = false;
			}
		}

		constexpr ~transaction()
		{
			rollback();
		}
	};

	/// @brief Applies an RFC 6902 JSON Patch array **atomically** (all-or-nothing transactional semantics!).
	[[nodiscard]] inline constexpr errc try_apply_patch(imut_val_type const &patch_arr) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!patch_arr.is_arr())
		{
			return errc::patch_failed;
		}
		transaction tx{*this};
		auto lit_sv = [](char const *s, ::std::size_t n) constexpr noexcept {
			return ::std::basic_string_view<char_type>{reinterpret_cast<char_type const *>(s), n};
		};
		for (auto const &op_obj : patch_arr.as_array())
		{
			if (!op_obj.is_obj())
			{
				return errc::patch_failed;
			}
			auto const *op_v{op_obj.find(lit_sv("op", 2u))};
			auto const *path_v{op_obj.find(lit_sv("path", 4u))};
			if (op_v == nullptr || !op_v->is_str() || path_v == nullptr || !path_v->is_str())
			{
				return errc::patch_failed;
			}
			::std::basic_string_view<char_type> const op{op_v->uni.str, op_v->raw_len()};
			::std::basic_string_view<char_type> const path{path_v->uni.str, path_v->raw_len()};

			if (details::str_bytes_equal(op.data(), op.size(), reinterpret_cast<char_type const *>("add"), 3u))
			{
				auto const *val_v{op_obj.find(lit_sv("value", 5u))};
				if (val_v == nullptr || !ptr_add(path, clone_from(*val_v)))
				{
					return errc::patch_failed;
				}
			}
			else if (details::str_bytes_equal(op.data(), op.size(), reinterpret_cast<char_type const *>("remove"), 6u))
			{
				if (ptr_remove(path) == nullptr)
				{
					return errc::patch_failed;
				}
			}
			else if (details::str_bytes_equal(op.data(), op.size(), reinterpret_cast<char_type const *>("replace"), 7u))
			{
				auto const *val_v{op_obj.find(lit_sv("value", 5u))};
				if (val_v == nullptr || !ptr_replace(path, clone_from(*val_v)))
				{
					return errc::patch_failed;
				}
			}
			else if (details::str_bytes_equal(op.data(), op.size(), reinterpret_cast<char_type const *>("move"), 4u))
			{
				auto const *from_v{op_obj.find(lit_sv("from", 4u))};
				if (from_v == nullptr || !from_v->is_str())
				{
					return errc::patch_failed;
				}
				::std::basic_string_view<char_type> const from{from_v->uni.str, from_v->raw_len()};
				if (from == path)
				{
					continue;
				}
				mut_val_type *removed{ptr_remove(from)};
				if (removed == nullptr || !ptr_add(path, removed))
				{
					return errc::patch_failed;
				}
			}
			else if (details::str_bytes_equal(op.data(), op.size(), reinterpret_cast<char_type const *>("copy"), 4u))
			{
				auto const *from_v{op_obj.find(lit_sv("from", 4u))};
				if (from_v == nullptr || !from_v->is_str())
				{
					return errc::patch_failed;
				}
				mut_val_type const *src_node{ptr_get({from_v->uni.str, from_v->raw_len()})};
				if (src_node == nullptr || !ptr_add(path, clone_mut(*src_node)))
				{
					return errc::patch_failed;
				}
			}
			else if (details::str_bytes_equal(op.data(), op.size(), reinterpret_cast<char_type const *>("test"), 4u))
			{
				auto const *val_v{op_obj.find(lit_sv("value", 5u))};
				mut_val_type const *cur_node{ptr_get(path)};
				if (val_v == nullptr || cur_node == nullptr)
				{
					return errc::patch_test_failed;
				}
				mut_val_type const *expected{clone_from(*val_v)};
				if (!(*cur_node == *expected))
				{
					return errc::patch_test_failed;
				}
			}
			else
			{
				return errc::patch_failed;
			}
		}
		tx.commit();
		return errc::ok;
	}

	inline constexpr void apply_patch(imut_val_type const &patch_arr) FAST_IO_HERBCEPTIONS_THROWS
	{
		errc const ec{try_apply_patch(patch_arr)};
		if (ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(ec);
		}
	}

	/// @brief Applies an RFC 7386 JSON Merge Patch to `target` (or root).
	[[nodiscard]] inline constexpr mut_val_type *merge_patch(mut_val_type *target, imut_val_type const &patch) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!patch.is_obj())
		{
			return clone_from(patch);
		}
		mut_val_type *dest{(target != nullptr && target->is_obj()) ? target : obj()};
		for (auto [k, pv] : patch.as_object())
		{
			::std::basic_string_view<char_type> const ksv{k.data(), k.size()};
			if (pv.is_null())
			{
				(void)dest->obj_remove(ksv);
			}
			else
			{
				mut_val_type *existing{dest->find(ksv)};
				dest->obj_put(str(ksv), merge_patch(existing, pv));
			}
		}
		return dest;
	}
};

template <typename Config>
[[nodiscard]] inline constexpr basic_mut_doc<Config> basic_doc<Config>::to_mut_doc() const FAST_IO_HERBCEPTIONS_THROWS
{
	basic_mut_doc<Config> mdoc{};
	if (has_root())
	{
		mdoc.set_root(mdoc.clone_from(root()));
	}
	return FAST_IO_YYJSON_HC_MOVE_RETURN(mdoc);
}

using val = basic_val<default_config>;
using doc = basic_doc<default_config>;
using mut_val = basic_mut_val<default_config>;
using mut_doc = basic_mut_doc<default_config>;

} // namespace fast_io::yyjson
