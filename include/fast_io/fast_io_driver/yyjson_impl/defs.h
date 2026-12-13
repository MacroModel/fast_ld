#pragma once

namespace fast_io::yyjson
{

inline constexpr unsigned major_version_value{0u};
inline constexpr unsigned minor_version_value{11u};
inline constexpr unsigned patch_version_value{0u};

/// @brief JSON dialect / specification version selector.
enum class spec : unsigned char
{
	rfc8259 = 0, ///< Standard RFC 8259 JSON (any JSON value at root, strict syntax, UTF-8).
	rfc7159 = 1, ///< RFC 7159 JSON (compatible with RFC 8259).
	rfc4627 = 2, ///< Legacy RFC 4627 JSON (requires array or object at root).
	jsonc = 3,   ///< JSON with Comments (`//`, `/* */`) and trailing commas.
	json5 = 4,   ///< Full JSON5 dialect (comments, trailing commas, `'...'`, unquoted keys, hex, Inf/NaN, etc.).
	ndjson = 5   ///< Newline-Delimited JSON / JSON Lines (`\n`-separated records, `stop_when_done`).
};

/// @brief Primary 3-bit value tag (`tag & 0x07`), binary-compatible with upstream `yyjson_type`.
enum class type : ::std::uint_least8_t
{
	none = 0u,
	raw = 1u,
	null = 2u,
	boolean = 3u,
	num = 4u,
	str = 5u,
	arr = 6u,
	obj = 7u
};

/// @brief 2-bit value subtype (`tag & 0x18`), extending upstream `yyjson_subtype` with `ext_num` & lazy raw tags.
enum class subtype : ::std::uint_least8_t
{
	none = 0u,
	false_v = 0u,
	true_v = static_cast<::std::uint_least8_t>(1u << 3u),
	uint = 0u,
	sint = static_cast<::std::uint_least8_t>(1u << 3u),
	real = static_cast<::std::uint_least8_t>(2u << 3u),
	ext_num = static_cast<::std::uint_least8_t>(3u << 3u),
	noesc = static_cast<::std::uint_least8_t>(1u << 3u),
	raw_num = static_cast<::std::uint_least8_t>(1u << 3u),
	raw_subtree = static_cast<::std::uint_least8_t>(2u << 3u)
};

/// @brief 3-bit extended numeric discriminator stored in `tag & 0xE0` when `subtype == subtype::ext_num`,
///        preserving all upper 56 bits (`tag >> 8`) for string/container/raw lengths so default `val` stays 16 bytes.
enum class ext_num_kind : ::std::uint_least8_t
{
	none = 0u,
	u128 = static_cast<::std::uint_least8_t>(1u << 5u),
	i128 = static_cast<::std::uint_least8_t>(2u << 5u),
	f128 = static_cast<::std::uint_least8_t>(3u << 5u),
	dec32 = static_cast<::std::uint_least8_t>(4u << 5u),
	dec64 = static_cast<::std::uint_least8_t>(5u << 5u),
	dec128 = static_cast<::std::uint_least8_t>(6u << 5u),
	bigint = static_cast<::std::uint_least8_t>(7u << 5u)
};

inline constexpr ::std::uint_least64_t type_mask{0x07u};
inline constexpr ::std::uint_least64_t subtype_mask{0x18u};
inline constexpr ::std::uint_least64_t ext_kind_mask{0xE0u};
inline constexpr ::std::uint_least64_t tag_byte_mask{0xFFu};
inline constexpr unsigned tag_len_shift{8u};

/// @brief Reader feature bitflags (superset of `yyjson_read_flag`).
enum class read_flag : ::std::uint_least32_t
{
	noflag = 0u,
	insitu = 1u << 0u,
	stop_when_done = 1u << 1u,
	allow_trailing_commas = 1u << 2u,
	allow_comments = 1u << 3u,
	allow_inf_and_nan = 1u << 4u,
	number_as_raw = 1u << 5u,
	allow_invalid_unicode = 1u << 6u,
	bignum_as_raw = 1u << 7u,
	allow_bom = 1u << 8u,
	allow_ext_number = 1u << 9u,
	allow_ext_escape = 1u << 10u,
	allow_ext_whitespace = 1u << 11u,
	allow_single_quoted_str = 1u << 12u,
	allow_unquoted_key = 1u << 13u,
	allow_unescaped_ctrl = 1u << 14u,
	borrow_strings = 1u << 15u, ///< Borrow unescaped strings directly from immutable input without copying.
	lazy_subtree = 1u << 16u,   ///< Defer nested containers at >= `lazy_depth` as SIMD-validated `raw_subtree` slices.
	require_root_ctn = 1u << 17u,
	jsonc = allow_comments | allow_trailing_commas | allow_bom,
	json5 = allow_trailing_commas | allow_comments | allow_inf_and_nan | allow_bom |
			allow_ext_number | allow_ext_escape | allow_ext_whitespace |
			allow_single_quoted_str | allow_unquoted_key | allow_unescaped_ctrl
};

[[nodiscard]] inline constexpr read_flag operator|(read_flag a, read_flag b) noexcept
{
	return static_cast<read_flag>(static_cast<::std::uint_least32_t>(a) | static_cast<::std::uint_least32_t>(b));
}
[[nodiscard]] inline constexpr read_flag operator&(read_flag a, read_flag b) noexcept
{
	return static_cast<read_flag>(static_cast<::std::uint_least32_t>(a) & static_cast<::std::uint_least32_t>(b));
}
[[nodiscard]] inline constexpr read_flag operator~(read_flag a) noexcept
{
	return static_cast<read_flag>(~static_cast<::std::uint_least32_t>(a));
}
inline constexpr read_flag &operator|=(read_flag &a, read_flag b) noexcept
{
	a = a | b;
	return a;
}
inline constexpr read_flag &operator&=(read_flag &a, read_flag b) noexcept
{
	a = a & b;
	return a;
}
[[nodiscard]] inline constexpr bool has_read_flag(read_flag flg, read_flag test) noexcept
{
	return (static_cast<::std::uint_least32_t>(flg) & static_cast<::std::uint_least32_t>(test)) != 0u;
}

/// @brief Writer feature bitflags (superset of `yyjson_write_flag`).
enum class write_flag : ::std::uint_least32_t
{
	noflag = 0u,
	pretty = 1u << 0u,
	escape_unicode = 1u << 1u,
	escape_slashes = 1u << 2u,
	allow_inf_and_nan = 1u << 3u,
	inf_and_nan_as_null = 1u << 4u,
	allow_invalid_unicode = 1u << 5u,
	pretty_two_spaces = 1u << 6u,
	newline_at_end = 1u << 7u,
	lowercase_hex = 1u << 8u,
	pretty_tabs = 1u << 9u,
	trailing_commas = 1u << 10u,
	crlf_newline = 1u << 11u,
	fp_to_float = 1u << 27u
};

[[nodiscard]] inline constexpr write_flag operator|(write_flag a, write_flag b) noexcept
{
	return static_cast<write_flag>(static_cast<::std::uint_least32_t>(a) | static_cast<::std::uint_least32_t>(b));
}
[[nodiscard]] inline constexpr write_flag operator&(write_flag a, write_flag b) noexcept
{
	return static_cast<write_flag>(static_cast<::std::uint_least32_t>(a) & static_cast<::std::uint_least32_t>(b));
}
[[nodiscard]] inline constexpr write_flag operator~(write_flag a) noexcept
{
	return static_cast<write_flag>(~static_cast<::std::uint_least32_t>(a));
}
inline constexpr write_flag &operator|=(write_flag &a, write_flag b) noexcept
{
	a = a | b;
	return a;
}
inline constexpr write_flag &operator&=(write_flag &a, write_flag b) noexcept
{
	a = a & b;
	return a;
}
[[nodiscard]] inline constexpr bool has_write_flag(write_flag flg, write_flag test) noexcept
{
	return (static_cast<::std::uint_least32_t>(flg) & static_cast<::std::uint_least32_t>(test)) != 0u;
}
[[nodiscard]] inline constexpr write_flag write_fp_to_fixed(unsigned prec) noexcept
{
	unsigned const clamped{prec > 15u ? 15u : prec};
	return static_cast<write_flag>(static_cast<::std::uint_least32_t>(clamped) << 28u);
}
[[nodiscard]] inline constexpr unsigned extract_write_fp_fixed_prec(write_flag flg) noexcept
{
	return static_cast<unsigned>(static_cast<::std::uint_least32_t>(flg) >> 28u);
}

[[nodiscard]] inline constexpr read_flag spec_to_read_flags(spec s) noexcept
{
	switch (s)
	{
	case spec::rfc8259:
	case spec::rfc7159:
		return read_flag::noflag;
	case spec::rfc4627:
		return read_flag::require_root_ctn;
	case spec::jsonc:
		return read_flag::jsonc;
	case spec::json5:
		return read_flag::json5;
	case spec::ndjson:
		return read_flag::stop_when_done;
	default:
		return read_flag::noflag;
	}
}

/// @brief Structured reader configuration for `mnp::yyjson_get` and direct DOM parsing.
struct read_options
{
	spec version{spec::rfc8259};
	read_flag flags{read_flag::noflag};
	::std::size_t max_depth{1024u};
	::std::size_t lazy_depth{SIZE_MAX}; ///< If `< SIZE_MAX` (or `lazy_subtree` set), containers at depth >= `lazy_depth` stay deferred `raw_subtree`.

	[[nodiscard]] inline constexpr read_flag effective_flags() const noexcept
	{
		read_flag f{flags | spec_to_read_flags(version)};
		if (lazy_depth != SIZE_MAX)
		{
			f |= read_flag::lazy_subtree;
		}
		return f;
	}
};

/// @brief Structured writer configuration for `mnp::yyjson_out` / `mnp::yyjson_pretty` and direct serialization.
///        Packed into 8 bytes so `sizeof(yyjson_out_manip_t<T>) == 16` (2-register ABI value transport).
struct write_options
{
	spec version{spec::rfc8259};
	::std::uint_least8_t indent_spaces{0u};   ///< Spaces per indentation level when pretty-printing (`0` uses flag default: 4 or 2).
	::std::uint_least16_t leading_spaces{0u}; ///< Prefix spaces emitted at the start of line 0 and after every newline ("换行的前置空格").
	write_flag flags{write_flag::noflag};

	[[nodiscard]] inline constexpr write_flag effective_flags() const noexcept
	{
		write_flag f{flags};
		if (version == spec::json5)
		{
			f |= write_flag::allow_inf_and_nan;
		}
		else if (version == spec::ndjson)
		{
			f |= write_flag::newline_at_end;
		}
		if (indent_spaces != 0u)
		{
			f |= write_flag::pretty;
		}
		return f;
	}

	[[nodiscard]] inline constexpr unsigned effective_indent_width() const noexcept
	{
		write_flag const f{effective_flags()};
		if (has_write_flag(f, write_flag::pretty_tabs))
		{
			return 1u;
		}
		if (indent_spaces != 0u)
		{
			return indent_spaces;
		}
		if (has_write_flag(f, write_flag::pretty_two_spaces))
		{
			return 2u;
		}
		if (has_write_flag(f, write_flag::pretty))
		{
			return 4u;
		}
		return 0u;
	}

	[[nodiscard]] inline constexpr bool is_pretty() const noexcept
	{
		write_flag const f{effective_flags()};
		return has_write_flag(f, write_flag::pretty | write_flag::pretty_two_spaces | write_flag::pretty_tabs) ||
			   indent_spaces != 0u;
	}
};

/// @brief Unified error code for `fast_io::yyjson`, registered as a native `fast_io::error_domain`.
enum class errc : ::std::uint_least8_t
{
	ok = 0u,
	invalid_parameter = 1u,
	memory_allocation = 2u,
	empty_content = 3u,
	unexpected_content = 4u,
	unexpected_end = 5u,
	unexpected_character = 6u,
	json_structure = 7u,
	invalid_comment = 8u,
	invalid_number = 9u,
	invalid_string = 10u,
	invalid_literal = 11u,
	depth_exceeded = 12u,
	more_input_needed = 13u,
	invalid_value_type = 14u,
	nan_or_inf = 15u,
	buffer_too_small = 16u,
	type_mismatch = 17u,
	numeric_overflow = 18u,
	out_of_range = 19u,
	invalid_pointer = 20u,
	patch_failed = 21u,
	patch_test_failed = 22u
};

struct read_error_info
{
	errc code{errc::ok};
	::std::size_t pos{};
};

[[nodiscard]] inline constexpr char const *errc_name(errc c) noexcept
{
	switch (c)
	{
	case errc::ok:
		return "yyjson::ok";
	case errc::invalid_parameter:
		return "yyjson::invalid_parameter";
	case errc::memory_allocation:
		return "yyjson::memory_allocation";
	case errc::empty_content:
		return "yyjson::empty_content";
	case errc::unexpected_content:
		return "yyjson::unexpected_content";
	case errc::unexpected_end:
		return "yyjson::unexpected_end";
	case errc::unexpected_character:
		return "yyjson::unexpected_character";
	case errc::json_structure:
		return "yyjson::json_structure";
	case errc::invalid_comment:
		return "yyjson::invalid_comment";
	case errc::invalid_number:
		return "yyjson::invalid_number";
	case errc::invalid_string:
		return "yyjson::invalid_string";
	case errc::invalid_literal:
		return "yyjson::invalid_literal";
	case errc::depth_exceeded:
		return "yyjson::depth_exceeded";
	case errc::more_input_needed:
		return "yyjson::more_input_needed";
	case errc::invalid_value_type:
		return "yyjson::invalid_value_type";
	case errc::nan_or_inf:
		return "yyjson::nan_or_inf";
	case errc::buffer_too_small:
		return "yyjson::buffer_too_small";
	case errc::type_mismatch:
		return "yyjson::type_mismatch";
	case errc::numeric_overflow:
		return "yyjson::numeric_overflow";
	case errc::out_of_range:
		return "yyjson::out_of_range";
	case errc::invalid_pointer:
		return "yyjson::invalid_pointer";
	case errc::patch_failed:
		return "yyjson::patch_failed";
	case errc::patch_test_failed:
		return "yyjson::patch_test_failed";
	default:
		return "yyjson::unknown_error";
	}
}

inline constexpr ::std::size_t domain_define(::fast_io::error_type_t<errc>) noexcept
{
	if constexpr (sizeof(::std::size_t) <= sizeof(::std::uint_least16_t))
	{
		return 0x796Au;
	}
	else if constexpr (sizeof(::std::size_t) <= sizeof(::std::uint_least32_t))
	{
		return 0x79796A73u;
	}
	else
	{
		return 0x79796A736F6E5F64ULL; // "yyjson_d"
	}
}

inline constexpr ::std::size_t yyjson_domain_value{domain_define(::fast_io::error_type<errc>)};

inline constexpr bool equivalent_define(::fast_io::error_type_t<errc>, ::fast_io::error e, errc c) noexcept
{
	return e.domain == yyjson_domain_value && e.code == static_cast<::std::size_t>(static_cast<unsigned char>(c));
}

inline constexpr errc to_code_define(::fast_io::error_type_t<errc>, ::fast_io::error e) noexcept
{
	return e.domain == yyjson_domain_value ? static_cast<errc>(static_cast<unsigned char>(e.code)) : errc::ok;
}

template <::std::integral char_type>
inline constexpr ::std::size_t print_reserve_size(::fast_io::io_reserve_type_t<char_type, errc>) noexcept
{
	return 32u;
}

template <::std::integral char_type>
inline constexpr char_type *print_reserve_define(::fast_io::io_reserve_type_t<char_type, errc>, char_type *iter, errc c) noexcept
{
	char const *s{errc_name(c)};
	while (*s != '\0')
	{
		*iter++ = static_cast<char_type>(static_cast<unsigned char>(*s++));
	}
	return iter;
}

} // namespace fast_io::yyjson

#if defined(__HERBCEPTIONS__)
namespace std
{
/// @brief Deterministic Herbceptions (`__HERBCEPTIONS__`) domain for `fast_io::yyjson::errc` (`hc` prioritized over `cxxeh`).
template <>
class error_domain<::fast_io::yyjson::errc>
{
private:
	static constexpr ::std::errc generic(::std::size_t value) noexcept
	{
		using yy_err = ::fast_io::yyjson::errc;
		switch (static_cast<yy_err>(static_cast<unsigned char>(value)))
		{
		case yy_err::invalid_parameter:
		case yy_err::invalid_value_type:
		case yy_err::type_mismatch:
		case yy_err::invalid_pointer:
			return ::std::errc::invalid_argument;
		case yy_err::memory_allocation:
			return ::std::errc::not_enough_memory;
		case yy_err::buffer_too_small:
			return ::std::errc::no_buffer_space;
		case yy_err::numeric_overflow:
		case yy_err::depth_exceeded:
			return ::std::errc::value_too_large;
		case yy_err::out_of_range:
			return ::std::errc::result_out_of_range;
		case yy_err::more_input_needed:
			return ::std::errc::operation_would_block;
		default:
			return ::std::errc::protocol_error;
		}
	}

	static constexpr bool equivalent(::std::size_t value, ::std::error_domain_singleton const *other, ::std::size_t code_val) noexcept
	{
		return other == &singleton ? value == code_val : generic(value) == other->do_to_errc(code_val);
	}

	static void describe(
		::std::size_t value,
		::std::error_query_information query,
		::std::error_reporter_encoding encoding,
		void *cookie,
		::std::error_reporter_io_cookie_function emit) noexcept
	{
		if (encoding != ::std::error_reporter_encoding::utf8 || emit == nullptr)
		{
			return;
		}
		unsigned const q{static_cast<unsigned>(query)};
		bool const want_name{(q & static_cast<unsigned>(::std::error_query_information::name)) != 0u};
		bool const want_msg{(q & static_cast<unsigned>(::std::error_query_information::message)) != 0u};
		constexpr char domain_str[]{"fast_io.yyjson"};
		constexpr char sep_str[]{": "};
		if (want_name && want_msg)
		{
			char const *msg{::fast_io::yyjson::errc_name(static_cast<::fast_io::yyjson::errc>(static_cast<unsigned char>(value)))};
			::std::size_t mlen{};
			while (msg[mlen] != '\0')
			{
				++mlen;
			}
			::std::io_scatter_t const parts[3]{
				{domain_str, sizeof(domain_str) - 1u},
				{sep_str, sizeof(sep_str) - 1u},
				{msg, mlen}};
			emit(cookie, parts, 3u);
		}
		else if (want_name)
		{
			::std::io_scatter_t const part{domain_str, sizeof(domain_str) - 1u};
			emit(cookie, &part, 1u);
		}
		else if (want_msg)
		{
			char const *msg{::fast_io::yyjson::errc_name(static_cast<::fast_io::yyjson::errc>(static_cast<unsigned char>(value)))};
			::std::size_t mlen{};
			while (msg[mlen] != '\0')
			{
				++mlen;
			}
			::std::io_scatter_t const part{msg, mlen};
			emit(cookie, &part, 1u);
		}
	}

#if defined(__cpp_exceptions) && !(defined(_MSC_VER) && (!defined(_HAS_EXCEPTIONS) || _HAS_EXCEPTIONS == 0))
	[[noreturn]] static void throw_legacy(::std::size_t value, ::std::legacy_exception_abi)
	{
		throw ::fast_io::error{::fast_io::yyjson::yyjson_domain_value, value};
	}
#endif

	inline static constexpr ::std::error_domain_singleton singleton{
		.do_equivalent = equivalent,
		.do_query_information = describe,
		.do_to_errc = generic,
#if defined(__cpp_exceptions) && !(defined(_MSC_VER) && (!defined(_HAS_EXCEPTIONS) || _HAS_EXCEPTIONS == 0))
		.do_throw_legacy_exception = throw_legacy,
#endif
	};

public:
	static constexpr ::std::error_domain_singleton const *domain() noexcept
	{
		return &singleton;
	}
	static constexpr ::std::size_t code(::fast_io::yyjson::errc value) noexcept
	{
		return static_cast<::std::size_t>(static_cast<unsigned char>(value));
	}
	static constexpr ::fast_io::yyjson::errc from_std_error(::std::error const &e) noexcept
	{
		return e.domain() == &singleton
				   ? static_cast<::fast_io::yyjson::errc>(static_cast<unsigned char>(e.code()))
				   : ::fast_io::yyjson::errc::ok;
	}
};
} // namespace std
#endif

namespace fast_io::yyjson
{

#if defined(__HERBCEPTIONS__)
#define FAST_IO_YYJSON_HC_MOVE_RETURN(x) ::fast_io::freestanding::move(x)
#else
#define FAST_IO_YYJSON_HC_MOVE_RETURN(x) x
#endif

/// @brief Raises a `yyjson::errc` failure through the active exception ABI (`__HERBCEPTIONS__` prioritized over `__cpp_exceptions`).
[[noreturn]]
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline void throw_yyjson_error([[maybe_unused]] errc c) FAST_IO_HERBCEPTIONS_THROWS
{
#if defined(__HERBCEPTIONS__)
	throw throws c;
#elif defined(__cpp_exceptions)
#if defined(_MSC_VER) && (!defined(_HAS_EXCEPTIONS) || _HAS_EXCEPTIONS == 0)
	::fast_io::fast_terminate();
#else
	throw ::fast_io::error{yyjson_domain_value, static_cast<::std::size_t>(static_cast<unsigned char>(c))};
#endif
#else
	::fast_io::fast_terminate();
#endif
}

[[nodiscard]] inline constexpr ::fast_io::parse_code errc_to_parse_code(errc c) noexcept
{
	switch (c)
	{
	case errc::ok:
		return ::fast_io::parse_code::ok;
	case errc::empty_content:
		return ::fast_io::parse_code::end_of_file;
	case errc::unexpected_end:
		return ::fast_io::parse_code::invalid;
	case errc::more_input_needed:
		return ::fast_io::parse_code::partial;
	case errc::numeric_overflow:
	case errc::depth_exceeded:
		return ::fast_io::parse_code::overflow;
	default:
		return ::fast_io::parse_code::invalid;
	}
}

/// @brief Parametric type configuration for `fast_io::yyjson`, allowing free substitution of integer, unsigned,
///        binary floating-point, decimal floating-point, character, and allocator types.
template <
	::std::integral CharT = char,
	typename SintT = ::std::int_least64_t,
	typename UintT = ::std::uint_least64_t,
	typename RealT = double,
	typename DecT = ::fast_io::decimal64,
	typename Allocator = ::fast_io::native_global_allocator>
	requires(sizeof(CharT) == 1u)
struct basic_config
{
	using char_type = CharT;
	using sint_type = SintT;
	using uint_type = UintT;
	using real_type = RealT;
	using decimal_type = DecT;
	using allocator_type = Allocator;
};

using default_config = basic_config<>;

namespace details
{

template <::std::integral char_type>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t cstr_len(char_type const *s) noexcept
{
	if (s == nullptr) [[unlikely]]
	{
		return 0u;
	}
	FAST_IO_IF_CONSTEVAL
	{
		::std::size_t n{};
		while (s[n] != char_type{})
		{
			++n;
		}
		return n;
	}
	else
	{
		if constexpr (sizeof(char_type) == 1u)
		{
			return __builtin_strlen(reinterpret_cast<char const *>(s));
		}
		else
		{
			::std::size_t n{};
			while (s[n] != char_type{})
			{
				++n;
			}
			return n;
		}
	}
}

template <typename T>
inline constexpr void copy_elems(T *dst, T const *src, ::std::size_t count) noexcept
{
	if (count == 0u)
	{
		return;
	}
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			dst[i] = src[i];
		}
	}
	else
	{
		::fast_io::freestanding::my_memcpy(dst, src, count * sizeof(T));
	}
}

/// @brief Zero-PLT overlapping head+tail register copy for short JSON keys/strings (`<= 32` bytes),
///        eliminating dynamic-linker `memmove`/`memcpy` call overhead while staying 100% in-bounds for ASan/UBSan.
template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void copy_noesc_fast(
	char_type *dst, char_type const *src, ::std::size_t len) noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != len; ++i)
		{
			dst[i] = src[i];
		}
	}
	else
	{
		if constexpr (sizeof(char_type) == 1u)
		{
			if (len <= 32u) [[likely]]
			{
				if (len >= 16u)
				{
					__builtin_memcpy(dst, src, 16u);
					__builtin_memcpy(dst + len - 16u, src + len - 16u, 16u);
				}
				else if (len >= 8u)
				{
					__builtin_memcpy(dst, src, 8u);
					__builtin_memcpy(dst + len - 8u, src + len - 8u, 8u);
				}
				else if (len >= 4u)
				{
					__builtin_memcpy(dst, src, 4u);
					__builtin_memcpy(dst + len - 4u, src + len - 4u, 4u);
				}
				else if (len != 0u)
				{
					dst[0] = src[0];
					dst[len >> 1u] = src[len >> 1u];
					dst[len - 1u] = src[len - 1u];
				}
				return;
			}
		}
		::fast_io::freestanding::my_memcpy(dst, src, len * sizeof(char_type));
	}
}

/// @brief Overlap-safe register head+tail move for in-situ string unescaping (`dst <= src`),
///        loading both head and tail before storing so `dst < src < dst + len` never corrupts overlapping bytes or trips ASan.
template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void move_noesc_fast(
	char_type *dst, char_type const *src, ::std::size_t len) noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != len; ++i)
		{
			dst[i] = src[i];
		}
	}
	else
	{
		if constexpr (sizeof(char_type) == 1u)
		{
			if (len <= 32u) [[likely]]
			{
				if (len >= 16u)
				{
					char buf_h[16];
					char buf_t[16];
					__builtin_memcpy(buf_h, src, 16u);
					__builtin_memcpy(buf_t, src + len - 16u, 16u);
					__builtin_memcpy(dst, buf_h, 16u);
					__builtin_memcpy(dst + len - 16u, buf_t, 16u);
				}
				else if (len >= 8u)
				{
					::std::uint_least64_t bh{};
					::std::uint_least64_t bt{};
					__builtin_memcpy(__builtin_addressof(bh), src, 8u);
					__builtin_memcpy(__builtin_addressof(bt), src + len - 8u, 8u);
					__builtin_memcpy(dst, __builtin_addressof(bh), 8u);
					__builtin_memcpy(dst + len - 8u, __builtin_addressof(bt), 8u);
				}
				else if (len >= 4u)
				{
					::std::uint_least32_t bh{};
					::std::uint_least32_t bt{};
					__builtin_memcpy(__builtin_addressof(bh), src, 4u);
					__builtin_memcpy(__builtin_addressof(bt), src + len - 4u, 4u);
					__builtin_memcpy(dst, __builtin_addressof(bh), 4u);
					__builtin_memcpy(dst + len - 4u, __builtin_addressof(bt), 4u);
				}
				else if (len != 0u)
				{
					char_type const c0{src[0]};
					char_type const cm{src[len >> 1u]};
					char_type const c1{src[len - 1u]};
					dst[0] = c0;
					dst[len >> 1u] = cm;
					dst[len - 1u] = c1;
				}
				return;
			}
		}
		::fast_io::freestanding::my_memmove(dst, src, len * sizeof(char_type));
	}
}

/// @brief Branch-minimal 8B/16B/32B SIMD/GPR quoted-string emitter when `src` is guaranteed to have `>= 32` readable
///        bytes (`strings_padded32` arena slab or interior of `[first, last - 32]`) and `dst` has `>= 64` slack bytes.
///        Adapts chunk width to the active ISA (`32B` on AVX/LASX, `16B` fast-tier on 128-bit SSE2/NEON/LSX,
///        and `8B` fast-tier on pure `i686` / `RV64GC` scalar GPRs) to avoid redundant narrow loads/stores!
template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void copy_padded32_body_fast(
	char_type *dst1, char_type const *src, ::std::size_t slen) noexcept
{
	if constexpr (sizeof(char_type) == 1u)
	{
#if defined(__AVX__) || defined(__loongarch_asx)
		if (slen <= 32u) [[likely]]
		{
			__builtin_memcpy(dst1, src, 32u);
			return;
		}
#elif defined(__SSE2__) || defined(__ARM_NEON) || defined(__loongarch_sx) || defined(_M_X64) || \
	(defined(_M_IX86_FP) && _M_IX86_FP >= 2) || defined(_M_ARM64)
		if (slen <= 16u) [[likely]]
		{
			__builtin_memcpy(dst1, src, 16u);
			return;
		}
		if (slen <= 32u) [[likely]]
		{
			__builtin_memcpy(dst1, src, 32u);
			return;
		}
#else
		if (slen <= 8u) [[likely]]
		{
			__builtin_memcpy(dst1, src, 8u);
			return;
		}
		if (slen <= 16u) [[likely]]
		{
			__builtin_memcpy(dst1, src, 16u);
			return;
		}
		if (slen <= 32u)
		{
			__builtin_memcpy(dst1, src, 32u);
			return;
		}
#endif
		char_type *d{dst1};
		char_type const *s{src};
		char_type const *const s_end32{src + slen - 32u};
		do
		{
			__builtin_memcpy(d, s, 32u);
			d += 32u;
			s += 32u;
		} while (s < s_end32);
		__builtin_memcpy(dst1 + slen - 32u, src + slen - 32u, 32u);
	}
	else
	{
		::fast_io::freestanding::my_memcpy(dst1, src, slen * sizeof(char_type));
	}
}

template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type *emit_quoted_noesc_padded32(
	char_type *dst, char_type const *src, ::std::size_t slen) noexcept
{
	*dst = static_cast<char_type>(u8'"');
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != slen; ++i)
		{
			dst[1u + i] = src[i];
		}
	}
	else
	{
		copy_padded32_body_fast(dst + 1, src, slen);
	}
	dst[slen + 1u] = static_cast<char_type>(u8'"');
	return dst + slen + 2u;
}

/// @brief Fused 32B-padded quoted-string + delimiter (`":` or `",`) emitter combining the closing quote
///        and separator into a single unaligned 16-bit store on byte streams.
template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type *emit_quoted_noesc_padded32_delim(
	char_type *dst, char_type const *src, ::std::size_t slen, unsigned const is_key) noexcept
{
	*dst = static_cast<char_type>(u8'"');
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != slen; ++i)
		{
			dst[1u + i] = src[i];
		}
		dst[slen + 1u] = static_cast<char_type>(u8'"');
		dst[slen + 2u] = static_cast<char_type>(is_key != 0u ? u8':' : u8',');
		return dst + slen + 3u;
	}
	else
	{
		if constexpr (sizeof(char_type) == 1u)
		{
			copy_padded32_body_fast(dst + 1, src, slen);
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
			::std::uint_least16_t const tail2{static_cast<::std::uint_least16_t>(is_key != 0u ? 0x3A22u : 0x2C22u)};
			__builtin_memcpy(dst + slen + 1u, __builtin_addressof(tail2), 2u);
#else
			dst[slen + 1u] = static_cast<char_type>(u8'"');
			dst[slen + 2u] = static_cast<char_type>(is_key != 0u ? u8':' : u8',');
#endif
			return dst + slen + 3u;
		}
		else
		{
			::fast_io::freestanding::my_memcpy(dst + 1, src, slen * sizeof(char_type));
			dst[slen + 1u] = static_cast<char_type>(u8'"');
			dst[slen + 2u] = static_cast<char_type>(is_key != 0u ? u8':' : u8',');
			return dst + slen + 3u;
		}
	}
}

/// @brief SWAR 8-digit & 4-digit little-endian ASCII digit block parsers (`0` branches per 8 digits!).
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool try_parse_8digits_swar(
	char const *p, ::std::uint_least32_t &out_val) noexcept
{
	::std::uint_least64_t chunk{};
	__builtin_memcpy(__builtin_addressof(chunk), p, 8u);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	chunk = __builtin_bswap64(chunk);
#endif
	::std::uint_least64_t val{chunk - 0x3030303030303030ULL};
	::std::uint_least64_t const check{(chunk + 0x4646464646464646ULL) | val};
	if ((check & 0x8080808080808080ULL) != 0ULL)
	{
		return false;
	}
	val = (val * 2561ULL) >> 8u;
	val = ((val & 0x00FF00FF00FF00FFULL) * 6553601ULL) >> 16u;
	out_val = static_cast<::std::uint_least32_t>(((val & 0x0000FFFF0000FFFFULL) * 42949672960001ULL) >> 32u);
	return true;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline bool try_parse_4digits_swar(
	char const *p, ::std::uint_least32_t &out_val) noexcept
{
	::std::uint_least32_t chunk{};
	__builtin_memcpy(__builtin_addressof(chunk), p, 4u);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	chunk = __builtin_bswap32(chunk);
#endif
	::std::uint_least32_t val{chunk - 0x30303030u};
	::std::uint_least32_t const check{(chunk + 0x46464646u) | val};
	if ((check & 0x80808080u) != 0u)
	{
		return false;
	}
	val = (val * 2561u) >> 8u;
	out_val = ((val & 0x00FF00FFu) * 6553601u) >> 16u;
	return true;
}

inline constexpr ::std::uint_least64_t swar_pow10_u64[9]{
	1ULL,
	10ULL,
	100ULL,
	1000ULL,
	10000ULL,
	100000ULL,
	1000000ULL,
	10000000ULL,
	100000000ULL};

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least32_t swar8_eval_shifted(::std::uint_least64_t d) noexcept
{
	d = (d * 2561ULL) >> 8u;
	d = ((d & 0x00FF00FF00FF00FFULL) * 6553601ULL) >> 16u;
	return static_cast<::std::uint_least32_t>(((d & 0x0000FFFF0000FFFFULL) * 42949672960001ULL) >> 32u);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least32_t swar4_eval_shifted(::std::uint_least32_t d) noexcept
{
	d = (d * 2561u) >> 8u;
	return ((d & 0x00FF00FFu) * 6553601u) >> 16u;
}

/// @brief Branchless variable-length `0..8` ASCII digit SWAR parser (`end - p >= 8` required by caller).
///        Eliminates per-digit branches on random-length `1..8` digit integers and float fractions!
FAST_IO_GNU_ALWAYS_INLINE inline void parse_up_to_8digits_swar(
	char const *p, unsigned &count_out, ::std::uint_least32_t &val_out) noexcept
{
	::std::uint_least64_t chunk{};
	__builtin_memcpy(__builtin_addressof(chunk), p, 8u);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	chunk = __builtin_bswap64(chunk);
#endif
	::std::uint_least64_t const d{chunk ^ 0x3030303030303030ULL};
	::std::uint_least64_t const non_digit{(d | (d + 0x0606060606060606ULL)) & 0xF0F0F0F0F0F0F0F0ULL};
	if (non_digit != 0ULL) [[likely]]
	{
		unsigned const n{static_cast<unsigned>(__builtin_ctzll(non_digit)) >> 3u};
		count_out = n;
		if (n == 0u) [[unlikely]]
		{
			val_out = 0u;
			return;
		}
		val_out = swar8_eval_shifted(d << ((8u - n) << 3u));
		return;
	}
	count_out = 8u;
	val_out = swar8_eval_shifted(d);
}

/// @brief 100% branchless `1..8` ASCII digit SWAR parser when `p[0]` is ALREADY verified to be in `'0'..'9'`
///        and `end - p >= 8` holds! Zero data-dependent branches across 1, 2, 3, 4, 5, 6, 7, and 8 digits!
FAST_IO_GNU_ALWAYS_INLINE inline void parse_1to8_digits_swar_known_first(
	char const *p, unsigned &count_out, ::std::uint_least32_t &val_out) noexcept
{
	::std::uint_least64_t chunk{};
	__builtin_memcpy(__builtin_addressof(chunk), p, 8u);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
	chunk = __builtin_bswap64(chunk);
#endif
	::std::uint_least64_t const d{chunk ^ 0x3030303030303030ULL};
	::std::uint_least64_t const non_digit{(d | (d + 0x0606060606060606ULL)) & 0xF0F0F0F0F0F0F0F0ULL};
	unsigned const bit_pos{non_digit != 0ULL ? static_cast<unsigned>(__builtin_ctzll(non_digit)) : 64u};
	unsigned const n{bit_pos >> 3u};
	count_out = n;
	val_out = swar8_eval_shifted(d << ((8u - n) << 3u));
}

struct arena_chunk_header
{
	arena_chunk_header *next{};
	::std::size_t alloc_bytes{};
};

struct consteval_node_base
{
	consteval_node_base *next{};
	constexpr virtual ~consteval_node_base() = default;
};

template <typename T>
struct consteval_array_node final : consteval_node_base
{
	T *ptr{};

	constexpr explicit consteval_array_node(consteval_node_base *nxt, ::std::size_t n)
		: ptr{new T[n]{}}
	{
		this->next = nxt;
	}

	constexpr ~consteval_array_node() override
	{
		delete[] ptr;
	}
};

template <typename T>
struct consteval_obj_node final : consteval_node_base
{
	T obj;

	template <typename... Args>
	constexpr explicit consteval_obj_node(consteval_node_base *nxt, Args &&...args)
		: obj(::std::forward<Args>(args)...)
	{
		this->next = nxt;
	}

	constexpr ~consteval_obj_node() override = default;
};

} // namespace details

/// @brief High-speed geometric bump/pool arena (`yyjson_alc` C++20 counterpart) supporting:
///        1. Zero-malloc external user buffer (`basic_arena(buf, cap)`),
///        2. Chunked bump allocation via `fast_io`'s allocator adapter (and typed nodes under `consteval`),
///        3. $O(1)$ `checkpoint()` / `rollback()` for atomic DOM / JSON Patch transactions.
template <typename Allocator = ::fast_io::native_global_allocator>
class basic_arena
{
public:
	using allocator_type = Allocator;
	using byte_alloc_adapter = ::fast_io::typed_generic_allocator_adapter<Allocator, char>;

	struct checkpoint_state
	{
		details::arena_chunk_header *head{};
		char *cur{};
		char *end{};
		details::consteval_node_base *ce_head{};
	};

private:
	details::arena_chunk_header *head_{};
	char *cur_{};
	char *end_{};
	char *ext_begin_{};
	char *ext_end_{};
	::std::size_t next_chunk_size_{512u};
	details::consteval_node_base *ce_head_{};
	bool external_only_{false};

	inline constexpr void free_chunks_until(
		details::arena_chunk_header *stop,
		details::consteval_node_base *ce_stop = nullptr) noexcept
	{
		FAST_IO_IF_CONSTEVAL
		{
			while (ce_head_ != ce_stop)
			{
				auto *victim{ce_head_};
				ce_head_ = victim->next;
				delete victim;
			}
		}
		else
		{
			while (head_ != stop)
			{
				auto *victim{head_};
				head_ = victim->next;
				byte_alloc_adapter::deallocate_n(reinterpret_cast<char *>(victim), victim->alloc_bytes);
			}
		}
	}

public:
	constexpr basic_arena() noexcept = default;

	/// @brief Initializes a fixed external pool (no dynamic heap allocations if `allow_fallback == false`).
	constexpr basic_arena(void *external_buf, ::std::size_t cap, bool allow_fallback = false) noexcept
		: head_{nullptr},
		  cur_{static_cast<char *>(external_buf)},
		  end_{external_buf == nullptr ? nullptr : static_cast<char *>(external_buf) + cap},
		  ext_begin_{static_cast<char *>(external_buf)},
		  ext_end_{external_buf == nullptr ? nullptr : static_cast<char *>(external_buf) + cap},
		  next_chunk_size_{512u},
		  ce_head_{nullptr},
		  external_only_{!allow_fallback}
	{}

	constexpr basic_arena(basic_arena const &) = delete;
	constexpr basic_arena &operator=(basic_arena const &) = delete;

	constexpr basic_arena(basic_arena &&other) noexcept
		: head_{other.head_},
		  cur_{other.cur_},
		  end_{other.end_},
		  ext_begin_{other.ext_begin_},
		  ext_end_{other.ext_end_},
		  next_chunk_size_{other.next_chunk_size_},
		  ce_head_{other.ce_head_},
		  external_only_{other.external_only_}
	{
		other.head_ = nullptr;
		other.cur_ = nullptr;
		other.end_ = nullptr;
		other.ext_begin_ = nullptr;
		other.ext_end_ = nullptr;
		other.ce_head_ = nullptr;
	}

	constexpr basic_arena &operator=(basic_arena &&other) noexcept
	{
		if (this != __builtin_addressof(other))
		{
			clear();
			head_ = other.head_;
			cur_ = other.cur_;
			end_ = other.end_;
			ext_begin_ = other.ext_begin_;
			ext_end_ = other.ext_end_;
			next_chunk_size_ = other.next_chunk_size_;
			ce_head_ = other.ce_head_;
			external_only_ = other.external_only_;
			other.head_ = nullptr;
			other.cur_ = nullptr;
			other.end_ = nullptr;
			other.ext_begin_ = nullptr;
			other.ext_end_ = nullptr;
			other.ce_head_ = nullptr;
		}
		return *this;
	}

	constexpr ~basic_arena()
	{
		clear();
	}

	inline constexpr void clear() noexcept
	{
		free_chunks_until(nullptr, nullptr);
		cur_ = ext_begin_;
		end_ = ext_end_;
		next_chunk_size_ = 512u;
	}

	/// @brief Rewinds the arena in $O(1)$ while retaining the primary slab (or external pool) to avoid `munmap`/`mmap` churn!
	inline constexpr void reset_for_reuse() noexcept
	{
		FAST_IO_IF_CONSTEVAL
		{
			clear();
		}
		else
		{
			if (ext_begin_ != nullptr)
			{
				free_chunks_until(nullptr, nullptr);
				cur_ = ext_begin_;
				end_ = ext_end_;
				return;
			}
			if (head_ != nullptr)
			{
				details::arena_chunk_header *old{head_->next};
				head_->next = nullptr;
				while (old != nullptr)
				{
					auto *victim{old};
					old = victim->next;
					byte_alloc_adapter::deallocate_n(reinterpret_cast<char *>(victim), victim->alloc_bytes);
				}
				cur_ = reinterpret_cast<char *>(head_) + sizeof(details::arena_chunk_header);
				end_ = reinterpret_cast<char *>(head_) + head_->alloc_bytes - 32u;
			}
			else
			{
				cur_ = nullptr;
				end_ = nullptr;
			}
		}
	}

	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return head_ == nullptr && ce_head_ == nullptr && cur_ == ext_begin_;
	}

	[[nodiscard]] inline constexpr bool is_external_only() const noexcept
	{
		return external_only_;
	}

	[[nodiscard]] inline constexpr bool has_external_buffer() const noexcept
	{
		return ext_begin_ != nullptr;
	}

	[[nodiscard]] inline constexpr ::std::size_t current_chunk_avail() const noexcept
	{
		return cur_ == nullptr ? 0u : static_cast<::std::size_t>(end_ - cur_);
	}

	/// @brief Returns unused tail bytes of the most recent bump allocation back to the active chunk cursor.
	inline constexpr void trim_last_allocation(void const *expected_end, void *new_end) noexcept
	{
		FAST_IO_IF_NOT_CONSTEVAL
		{
			if (cur_ == static_cast<char const *>(expected_end) &&
				static_cast<char *>(new_end) <= cur_)
			{
				cur_ = static_cast<char *>(new_end);
			}
		}
	}

	/// @brief Returns `true` if all bytes allocated in this arena are backed by `>= 32` initialized trailing guard bytes.
	[[nodiscard]] inline constexpr bool ensure_simd_tail_pad32() noexcept
	{
		FAST_IO_IF_CONSTEVAL
		{
			return false;
		}
		else
		{
			if (ext_begin_ == nullptr)
			{
				return head_ != nullptr;
			}
			if (head_ == nullptr && cur_ != nullptr && static_cast<::std::size_t>(end_ - cur_) >= 32u)
			{
				__builtin_memset(cur_, 0, 32u);
				return true;
			}
			return false;
		}
	}

	[[nodiscard]] inline constexpr checkpoint_state checkpoint() const noexcept
	{
		return {head_, cur_, end_, ce_head_};
	}

	inline constexpr void rollback(checkpoint_state cp) noexcept
	{
		free_chunks_until(cp.head, cp.ce_head);
		cur_ = cp.cur;
		end_ = cp.end;
	}

	/// @brief Adopts all dynamically allocated chunks from `other` in $O(1)$ without moving or invalidating any pointers!
	inline constexpr void adopt_dynamic_chunks(basic_arena &other) noexcept
	{
		FAST_IO_IF_CONSTEVAL
		{
			if (other.ce_head_ != nullptr)
			{
				auto *tail{other.ce_head_};
				while (tail->next != nullptr)
				{
					tail = tail->next;
				}
				tail->next = ce_head_;
				ce_head_ = other.ce_head_;
				other.ce_head_ = nullptr;
			}
		}
		else
		{
			if (other.head_ != nullptr)
			{
				auto *tail{other.head_};
				while (tail->next != nullptr)
				{
					tail = tail->next;
				}
				if (head_ != nullptr)
				{
					tail->next = head_->next;
					head_->next = other.head_;
				}
				else
				{
					head_ = other.head_;
					if (ext_begin_ == nullptr)
					{
						cur_ = other.cur_;
						end_ = other.end_;
					}
				}
				other.head_ = nullptr;
				other.cur_ = other.ext_begin_;
				other.end_ = other.ext_end_;
			}
		}
	}

	[[nodiscard]] inline constexpr char *allocate_bytes(::std::size_t bytes, ::std::size_t align = alignof(::std::max_align_t)) noexcept
	{
		if (bytes == 0u)
		{
			bytes = 1u;
		}
		FAST_IO_IF_CONSTEVAL
		{
			auto *node{new details::consteval_array_node<char>(ce_head_, bytes)};
			ce_head_ = node;
			return node->ptr;
		}
		else
		{
			if (cur_ != nullptr)
			{
				auto const addr{reinterpret_cast<::std::uintptr_t>(cur_)};
				auto const aligned{(addr + (align - 1u)) & ~static_cast<::std::uintptr_t>(align - 1u)};
				::std::size_t const pad{static_cast<::std::size_t>(aligned - addr)};
				::std::size_t const avail{static_cast<::std::size_t>(end_ - cur_)};
				if (pad <= avail && bytes <= avail - pad) [[likely]]
				{
					char *res{cur_ + pad};
					cur_ = res + bytes;
					return res;
				}
			}
			if (external_only_) [[unlikely]]
			{
				return nullptr;
			}
			::std::size_t const hdr_sz{(sizeof(details::arena_chunk_header) + (align - 1u)) & ~(align - 1u)};
			::std::size_t chunk_payload{next_chunk_size_};
			if (chunk_payload < bytes + align)
			{
				chunk_payload = bytes + align;
			}
			if (next_chunk_size_ < (1u << 20u))
			{
				next_chunk_size_ = chunk_payload + (chunk_payload >> 1u);
			}
			::std::size_t const total{hdr_sz + chunk_payload + 32u};
			char *raw{byte_alloc_adapter::allocate(total)};
			if (raw == nullptr) [[unlikely]]
			{
				return nullptr;
			}
			__builtin_memset(raw + total - 32u, 0, 32u);
			auto *hdr{reinterpret_cast<details::arena_chunk_header *>(raw)};
			hdr->next = head_;
			hdr->alloc_bytes = total;
			head_ = hdr;

			char *p{raw + sizeof(details::arena_chunk_header)};
			auto const addr{reinterpret_cast<::std::uintptr_t>(p)};
			auto const aligned{(addr + (align - 1u)) & ~static_cast<::std::uintptr_t>(align - 1u)};
			char *res{p + static_cast<::std::size_t>(aligned - addr)};
			cur_ = res + bytes;
			end_ = raw + total - 32u;
			return res;
		}
	}

	template <::std::integral CharT = char>
	[[nodiscard]] inline constexpr CharT *allocate_chars(::std::size_t count) noexcept
	{
		if (count == 0u)
		{
			count = 1u;
		}
		FAST_IO_IF_CONSTEVAL
		{
			auto *node{new details::consteval_array_node<CharT>(ce_head_, count)};
			ce_head_ = node;
			return node->ptr;
		}
		else
		{
			return reinterpret_cast<CharT *>(allocate_bytes(count * sizeof(CharT), alignof(CharT)));
		}
	}

	template <typename T, typename... Args>
	[[nodiscard]] inline constexpr T *construct(Args &&...args) noexcept(noexcept(T(::std::forward<Args>(args)...)))
	{
		FAST_IO_IF_CONSTEVAL
		{
			auto *node{new details::consteval_obj_node<T>(ce_head_, ::std::forward<Args>(args)...)};
			ce_head_ = node;
			return __builtin_addressof(node->obj);
		}
		else
		{
			void *mem{allocate_bytes(sizeof(T), alignof(T))};
			if (mem == nullptr) [[unlikely]]
			{
				return nullptr;
			}
			return ::std::construct_at(reinterpret_cast<T *>(mem), ::std::forward<Args>(args)...);
		}
	}
};

/// @brief Computes worst-case memory ceiling for reading a JSON buffer of `len` bytes (mirrors `yyjson_read_max_memory_usage`).
[[nodiscard]] inline constexpr ::std::size_t read_max_memory_usage(::std::size_t len, read_flag flg = read_flag::noflag) noexcept
{
	::std::size_t const copy_extra{
		(has_read_flag(flg, read_flag::insitu) || has_read_flag(flg, read_flag::borrow_strings)) ? 0u : 1u};
	::std::size_t const mul{12u + copy_extra};
	constexpr ::std::size_t pad{512u};
	if (has_read_flag(flg, read_flag::stop_when_done) && len < 256u)
	{
		len = 256u;
	}
	if (len >= (SIZE_MAX - pad - mul) / mul)
	{
		return 0u;
	}
	return len * mul + pad;
}

} // namespace fast_io::yyjson
