#pragma once

namespace fast_io::yyjson
{

/// @brief Output manipulator carrier wrapping `basic_val` / `basic_doc` / `basic_mut_val` / `basic_mut_doc` + `write_options`.
template <typename Target>
struct yyjson_out_manip_t
{
	using manip_tag = ::fast_io::manip_tag_t;
	Target const *ptr{};
	write_options opts{};
};

/// @brief Input manipulator carrier wrapping `basic_doc<Config> &` + `read_options`.
template <typename Config>
struct yyjson_get_manip_t
{
	using manip_tag = ::fast_io::manip_tag_t;
	basic_doc<Config> *doc_ptr{};
	read_options opts{};
};

/// @brief Direct zero-DOM C++ value JSON output manipulator carrier.
template <typename T>
struct yyjson_direct_manip_t
{
	using manip_tag = ::fast_io::manip_tag_t;
	T const *ptr{};
	write_options opts{};
};

namespace details
{

template <typename Config>
struct yyjson_scan_context_state
{
	incremental_json_fsm<typename Config::char_type, typename Config::allocator_type> fsm{};
};

// --- Print Reserve Protocol for `basic_val`, `basic_doc`, `basic_mut_val`, `basic_mut_doc` ---

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
[[nodiscard]] inline constexpr ::std::size_t imut_val_reserve_size(
	basic_val<Config> const &v, write_options const &opts) noexcept
{
	return compute_imut_write_bound(v, opts);
}

[[noreturn]]
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline void raise_yyjson_print_reserve_error(errc c) FAST_IO_HERBCEPTIONS_THROWS
{
	throw_yyjson_error(c);
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
[[nodiscard]] inline constexpr char_type *imut_val_reserve_emit(
	char_type *iter, basic_val<Config> const &v, write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	errc ec{errc::ok};
	char_type *end{write_imut_val_to_ptr(iter, v, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		raise_yyjson_print_reserve_error(ec);
	}
	return end;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
[[nodiscard]] inline constexpr char_type *imut_doc_reserve_emit(
	char_type *iter, basic_doc<Config> const &d, write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	errc ec{errc::ok};
	char_type *end{write_imut_doc_to_ptr(iter, d, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		raise_yyjson_print_reserve_error(ec);
	}
	return end;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
[[nodiscard]] inline constexpr ::std::size_t mut_val_reserve_size(
	basic_mut_val<Config> const &v, write_options const &opts) noexcept
{
	return opts.leading_spaces + 16u + compute_mut_write_bound_rec(v, opts, 0u);
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
[[nodiscard]] inline constexpr char_type *mut_val_reserve_emit(
	char_type *iter, basic_mut_val<Config> const &v, write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	errc ec{errc::ok};
	char_type *end{write_mut_val_to_ptr(iter, v, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		raise_yyjson_print_reserve_error(ec);
	}
	return end;
}

// --- Direct C++ Value -> JSON Serializer (`yyjson_direct`) ---

template <typename T>
concept direct_string_like =
	requires(T const &s) {
		{ s.data() } -> ::std::convertible_to<char const *>;
		{ s.size() } -> ::std::convertible_to<::std::size_t>;
	} && !yyjson_any_number<T> && !yyjson_bool<T>;

template <typename T>
inline constexpr bool is_std_optional_like_v = false;

template <typename T>
concept direct_optional_like =
	requires(T const &o) {
		static_cast<bool>(o);
		*o;
	} && !direct_string_like<T> && !::std::is_pointer_v<::std::remove_cvref_t<T>>;

template <typename T>
concept direct_kv_pair_range =
	requires(T const &r) {
		r.begin();
		r.end();
	} && !direct_string_like<T> &&
	requires(T const &r) {
		typename ::std::remove_cvref_t<T>::mapped_type;
		(*r.begin()).first;
		(*r.begin()).second;
	};

template <typename T>
concept direct_seq_range =
	requires(T const &r) {
		r.begin();
		r.end();
	} && !direct_string_like<T> && !direct_kv_pair_range<T>;

template <::std::integral char_type, typename T>
[[nodiscard]] inline constexpr ::std::size_t direct_json_bound(T const &val, write_options const &opts, ::std::size_t depth) noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	::std::size_t const pad{opts.is_pretty() ? (4u + opts.leading_spaces + (depth + 1u) * opts.effective_indent_width()) : 2u};
	if constexpr (::std::same_as<clean_t, ::std::nullptr_t> || yyjson_bool<clean_t>)
	{
		return 8u + pad;
	}
	else if constexpr (yyjson_bigint<clean_t>)
	{
		return val.reserve_char_size() + 4u + pad;
	}
	else if constexpr (yyjson_any_number<clean_t>)
	{
		return 128u + pad;
	}
	else if constexpr (direct_string_like<clean_t>)
	{
		return static_cast<::std::size_t>(val.size()) * 6u + 6u + pad;
	}
	else if constexpr (direct_optional_like<clean_t>)
	{
		return static_cast<bool>(val) ? direct_json_bound<char_type>(*val, opts, depth) : (8u + pad);
	}
	else if constexpr (direct_kv_pair_range<clean_t>)
	{
		::std::size_t sum{8u + 2u * pad};
		for (auto const &kv : val)
		{
			sum += direct_json_bound<char_type>(kv.first, opts, depth + 1u) + 4u +
				   direct_json_bound<char_type>(kv.second, opts, depth + 1u);
		}
		return sum;
	}
	else if constexpr (direct_seq_range<clean_t>)
	{
		::std::size_t sum{8u + 2u * pad};
		for (auto const &elem : val)
		{
			sum += direct_json_bound<char_type>(elem, opts, depth + 1u);
		}
		return sum;
	}
	else
	{
		return 32u;
	}
}

template <::std::integral char_type, typename T>
[[nodiscard]] inline constexpr char_type *direct_json_emit(
	char_type *dst, T const &val, write_options const &opts, write_flag flg, ::std::size_t depth, errc &err_out) noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	bool const pretty{opts.is_pretty()};
	bool const crlf{has_write_flag(flg, write_flag::crlf_newline)};
	bool const use_tabs{has_write_flag(flg, write_flag::pretty_tabs)};
	unsigned const indent_step{opts.effective_indent_width()};
	::std::size_t const lead{opts.leading_spaces};

	if constexpr (::std::same_as<clean_t, ::std::nullptr_t>)
	{
		dst[0] = static_cast<char_type>(u8'n');
		dst[1] = static_cast<char_type>(u8'u');
		dst[2] = static_cast<char_type>(u8'l');
		dst[3] = static_cast<char_type>(u8'l');
		return dst + 4;
	}
	else if constexpr (yyjson_bool<clean_t>)
	{
		if (val)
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
	}
	else if constexpr (yyjson_int<clean_t>)
	{
		return emit_json_int_reserve<true, char_type>(dst, val);
	}
	else if constexpr (yyjson_bigint<clean_t>)
	{
		return val.emit_chars(dst);
	}
	else if constexpr (yyjson_any_float<clean_t>)
	{
		return emit_json_float<char_type, clean_t, true>(dst, val, flg, err_out);
	}
	else if constexpr (direct_string_like<clean_t>)
	{
		return emit_json_string_dispatch(
			dst, reinterpret_cast<char_type const *>(val.data()), static_cast<::std::size_t>(val.size()), false, flg, err_out);
	}
	else if constexpr (direct_optional_like<clean_t>)
	{
		if (!static_cast<bool>(val))
		{
			return direct_json_emit<char_type>(dst, nullptr, opts, flg, depth, err_out);
		}
		return direct_json_emit<char_type>(dst, *val, opts, flg, depth, err_out);
	}
	else if constexpr (direct_kv_pair_range<clean_t>)
	{
		*dst++ = static_cast<char_type>(u8'{');
		auto it{val.begin()};
		auto const ed{val.end()};
		if (it == ed)
		{
			*dst++ = static_cast<char_type>(u8'}');
			return dst;
		}
		bool first{true};
		for (; it != ed; ++it)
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
			dst = direct_json_emit<char_type>(dst, (*it).first, opts, flg, depth + 1u, err_out);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
			*dst++ = static_cast<char_type>(u8':');
			if (pretty)
			{
				*dst++ = static_cast<char_type>(u8' ');
			}
			dst = direct_json_emit<char_type>(dst, (*it).second, opts, flg, depth + 1u, err_out);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
		}
		if (has_write_flag(flg, write_flag::trailing_commas))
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
	else if constexpr (direct_seq_range<clean_t>)
	{
		*dst++ = static_cast<char_type>(u8'[');
		auto it{val.begin()};
		auto const ed{val.end()};
		if (it == ed)
		{
			*dst++ = static_cast<char_type>(u8']');
			return dst;
		}
		bool first{true};
		for (; it != ed; ++it)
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
			dst = direct_json_emit<char_type>(dst, *it, opts, flg, depth + 1u, err_out);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
		}
		if (has_write_flag(flg, write_flag::trailing_commas))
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
	else
	{
		static_assert(yyjson_any_number<clean_t>, "Unsupported type in mnp::yyjson_direct");
		return dst;
	}
}

} // namespace details

// ============================================================================
// CPO Definitions: `dynamic_reserve_printable` for DOM & Manipulators
// ============================================================================

template <typename Config>
inline constexpr yyjson_out_manip_t<basic_val<Config>> print_alias_define(
	::fast_io::io_alias_t, basic_val<Config> const &v) noexcept
{
	return {__builtin_addressof(v), {}};
}

template <typename Config>
inline constexpr yyjson_out_manip_t<basic_doc<Config>> print_alias_define(
	::fast_io::io_alias_t, basic_doc<Config> const &d) noexcept
{
	return {__builtin_addressof(d), {}};
}

template <typename Config>
inline constexpr yyjson_out_manip_t<basic_mut_val<Config>> print_alias_define(
	::fast_io::io_alias_t, basic_mut_val<Config> const &v) noexcept
{
	return {__builtin_addressof(v), {}};
}

template <typename Config>
inline constexpr yyjson_out_manip_t<basic_mut_doc<Config>> print_alias_define(
	::fast_io::io_alias_t, basic_mut_doc<Config> const &d) noexcept
{
	return {__builtin_addressof(d), {}};
}

template <::std::integral char_type, typename Target>
inline constexpr ::std::size_t print_reserve_static_stack_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<Target>>) noexcept
{
	return (4096u / sizeof(char_type)) != 0u ? (4096u / sizeof(char_type)) : 64u;
}

template <::std::integral char_type, typename T>
	requires(sizeof(char_type) == 1u)
inline constexpr ::std::size_t print_reserve_static_stack_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_direct_manip_t<T>>) noexcept
{
	return 4096u;
}

namespace details
{

#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES)) &&                                     \
	!defined(__MSDOS__) && !defined(__AVR__)
struct tls_json_write_scratch_slot
{
	void *ptr{};
	::std::size_t cap_bytes{};
	bool busy{};

	~tls_json_write_scratch_slot() noexcept
	{
		if (ptr != nullptr)
		{
			::fast_io::native_global_allocator::deallocate_n(ptr, cap_bytes);
		}
	}
};

inline tls_json_write_scratch_slot &get_tls_json_write_scratch_slot() noexcept
{
	thread_local tls_json_write_scratch_slot slot{};
	return slot;
}
#define FAST_IO_YYJSON_HAS_TLS_WRITE_SCRATCH 1
#endif

template <typename Allocator, ::std::integral Char>
struct typed_scratch_buffer_guard
{
	using adapter_t = ::fast_io::typed_generic_allocator_adapter<Allocator, Char>;
	Char *ptr{};
	::std::size_t cap{};
	bool from_tls{};

	inline constexpr explicit typed_scratch_buffer_guard(::std::size_t n) noexcept
	{
		if (n == 0u) [[unlikely]]
		{
			return;
		}
#if defined(FAST_IO_YYJSON_HAS_TLS_WRITE_SCRATCH)
		if constexpr ((::fast_io::asan::asan_status::current == ::fast_io::asan::asan_status::none) &&
					  (::std::same_as<Allocator, ::fast_io::native_global_allocator> ||
					   ::std::same_as<Allocator, ::fast_io::native_thread_local_allocator>))
		{
			FAST_IO_IF_NOT_CONSTEVAL
			{
				::std::size_t const need_bytes{n * sizeof(Char)};
				if (need_bytes <= 16777216u) [[likely]]
				{
					auto &slot{get_tls_json_write_scratch_slot()};
					if (!slot.busy) [[likely]]
					{
						if (need_bytes > slot.cap_bytes)
						{
							::std::size_t const new_bytes{
								(need_bytes + 65535u) & ~static_cast<::std::size_t>(65535u)};
							void *const np{::fast_io::native_global_allocator::allocate(new_bytes)};
							if (np != nullptr) [[likely]]
							{
								if (slot.ptr != nullptr)
								{
									::fast_io::native_global_allocator::deallocate_n(slot.ptr, slot.cap_bytes);
								}
								slot.ptr = np;
								slot.cap_bytes = new_bytes;
							}
						}
						if (need_bytes <= slot.cap_bytes) [[likely]]
						{
							slot.busy = true;
							from_tls = true;
							ptr = static_cast<Char *>(slot.ptr);
							cap = slot.cap_bytes / sizeof(Char);
							return;
						}
					}
				}
			}
		}
#endif
		ptr = adapter_t::allocate(n);
		cap = (ptr != nullptr ? n : 0u);
	}
	typed_scratch_buffer_guard(typed_scratch_buffer_guard const &) = delete;
	typed_scratch_buffer_guard &operator=(typed_scratch_buffer_guard const &) = delete;
	inline constexpr ~typed_scratch_buffer_guard()
	{
#if defined(FAST_IO_YYJSON_HAS_TLS_WRITE_SCRATCH)
		if (from_tls) [[likely]]
		{
			get_tls_json_write_scratch_slot().busy = false;
			return;
		}
#endif
		if (ptr != nullptr)
		{
			adapter_t::deallocate_n(ptr, cap);
		}
	}
};

template <typename T>
inline constexpr bool is_bounded_region_sink_ref_v = false;

template <::std::integral Char>
inline constexpr bool is_bounded_region_sink_ref_v<::fast_io::details::bounded_region_output_sink_ref<Char>> = true;

template <typename T>
inline constexpr bool is_owned_scratch_obuffer_v = false;

template <::std::integral Char, typename Dev>
inline constexpr bool is_owned_scratch_obuffer_v<::fast_io::details::positioned_output_sink_ref<Char, Dev>> = true;

template <typename Config, typename Output>
	requires(sizeof(typename Config::char_type) == 1u)
inline void stream_imut_val_to_window_sink(
	Output &outstm,
	typename Config::char_type *const buf_base,
	::std::size_t const buf_cap,
	basic_val<Config> const &root,
	bool const all_pad32,
	typename Config::char_type const *const b_beg,
	typename Config::char_type const *const b_lim,
	write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	char_type *win_beg{buf_base};
	char_type *win_end{buf_base + buf_cap};
	char_type *dst{buf_base};
	auto flush_fn = [&](char_type *&wb, char_type *&d, char_type *&, ::std::size_t keep_tail) FAST_IO_HERBCEPTIONS_THROWS -> bool {
		char_type *const emit_end{d - keep_tail};
		char_type saved[2];
		if (keep_tail != 0u)
		{
			__builtin_memcpy(saved, emit_end, keep_tail);
		}
		if (emit_end != wb)
		{
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, wb, emit_end);
		}
		if (keep_tail != 0u)
		{
			__builtin_memcpy(wb, saved, keep_tail);
		}
		d = wb + keep_tail;
		return true;
	};
	write_flag const flg{opts.effective_flags()};
	bool const nl_end{has_write_flag(flg, write_flag::newline_at_end)};
	errc ec{errc::ok};
	if (!opts.is_pretty())
	{
		(void)(all_pad32
				   ? stream_imut_val_minify_fast<true, Config>(
						 win_beg, win_end, dst, root, flg, nl_end, ec, b_beg, b_lim, false, flush_fn)
				   : stream_imut_val_minify_fast<false, Config>(
						 win_beg, win_end, dst, root, flg, nl_end, ec, b_beg, b_lim, false, flush_fn));
	}
	else
	{
		unsigned const indent_step{opts.effective_indent_width()};
		bool const use_tabs{has_write_flag(flg, write_flag::pretty_tabs)};
		(void)(all_pad32
				   ? stream_imut_val_pretty_fast<true, Config>(
						 win_beg, win_end, dst, root, flg, indent_step, use_tabs, nl_end, ec, b_beg, b_lim, false, flush_fn)
				   : stream_imut_val_pretty_fast<false, Config>(
						 win_beg, win_end, dst, root, flg, indent_step, use_tabs, nl_end, ec, b_beg, b_lim, false, flush_fn));
	}
	if (ec != errc::ok) [[unlikely]]
	{
		raise_yyjson_print_reserve_error(ec);
	}
	if (dst != win_beg)
	{
		::fast_io::operations::decay::write_all_decay_dispatch(outstm, win_beg, dst);
	}
}

template <typename Config, typename Output>
	requires(sizeof(typename Config::char_type) == 1u)
inline void stream_imut_val_direct_into_obuffer(
	Output &outstm,
	basic_val<Config> const &root,
	bool const all_pad32,
	typename Config::char_type const *const b_beg,
	typename Config::char_type const *const b_lim,
	write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	char_type *win_beg{obuffer_curr(outstm)};
	char_type *win_end{obuffer_end(outstm)};
	if (win_beg == nullptr || win_end == nullptr || static_cast<::std::size_t>(win_end - win_beg) < 512u)
	{
		if constexpr (requires { obuffer_minimum_size_flush_prepare_define(outstm); })
		{
			obuffer_minimum_size_flush_prepare_define(outstm);
		}
		else
		{
			::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(outstm);
		}
		win_beg = obuffer_curr(outstm);
		win_end = obuffer_end(outstm);
		if (win_beg == nullptr || win_end == nullptr || static_cast<::std::size_t>(win_end - win_beg) < 512u) [[unlikely]]
		{
			char_type stack_win[16384];
			stream_imut_val_to_window_sink(outstm, stack_win, 16384u, root, all_pad32, b_beg, b_lim, opts);
			return;
		}
	}
	char_type *dst{win_beg};
	auto flush_fn = [&](char_type *&wb, char_type *&d, char_type *&we, ::std::size_t keep_tail) FAST_IO_HERBCEPTIONS_THROWS -> bool {
		char_type *const emit_end{d - keep_tail};
		char_type saved[2];
		if (keep_tail != 0u)
		{
			__builtin_memcpy(saved, emit_end, keep_tail);
		}
		obuffer_set_curr(outstm, emit_end);
		if constexpr (requires { obuffer_minimum_size_flush_prepare_define(outstm); })
		{
			obuffer_minimum_size_flush_prepare_define(outstm);
		}
		else
		{
			::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(outstm);
		}
		wb = obuffer_curr(outstm);
		we = obuffer_end(outstm);
		if (keep_tail != 0u)
		{
			__builtin_memcpy(wb, saved, keep_tail);
		}
		d = wb + keep_tail;
		return true;
	};

	write_flag const flg{opts.effective_flags()};
	bool const nl_end{has_write_flag(flg, write_flag::newline_at_end)};
	errc ec{errc::ok};
	if (!opts.is_pretty())
	{
		(void)(all_pad32
				   ? stream_imut_val_minify_fast<true, Config>(
						 win_beg, win_end, dst, root, flg, nl_end, ec, b_beg, b_lim, false, flush_fn)
				   : stream_imut_val_minify_fast<false, Config>(
						 win_beg, win_end, dst, root, flg, nl_end, ec, b_beg, b_lim, false, flush_fn));
	}
	else
	{
		unsigned const indent_step{opts.effective_indent_width()};
		bool const use_tabs{has_write_flag(flg, write_flag::pretty_tabs)};
		(void)(all_pad32
				   ? stream_imut_val_pretty_fast<true, Config>(
						 win_beg, win_end, dst, root, flg, indent_step, use_tabs, nl_end, ec, b_beg, b_lim, false, flush_fn)
				   : stream_imut_val_pretty_fast<false, Config>(
						 win_beg, win_end, dst, root, flg, indent_step, use_tabs, nl_end, ec, b_beg, b_lim, false, flush_fn));
	}
	if (ec != errc::ok) [[unlikely]]
	{
		raise_yyjson_print_reserve_error(ec);
	}
	obuffer_set_curr(outstm, dst);
}

} // namespace details

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type print_put_area_preferred(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_val<Config>>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type print_put_area_preferred(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_doc<Config>>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename Output, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr void print_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_doc<Config>>>,
	Output &outstm,
	yyjson_out_manip_t<basic_doc<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	using clean_out = ::std::remove_cvref_t<Output>;
	auto const &d{*m.ptr};
	if (!d.has_root()) [[unlikely]]
	{
		details::raise_yyjson_print_reserve_error(errc::empty_content);
	}
	::std::size_t const bound{details::compute_imut_doc_write_bound(d, m.opts)};

	FAST_IO_IF_CONSTEVAL
	{
		::fast_io::details::local_operator_new_array_ptr<char_type> tmp(bound);
		char_type *const end{details::imut_doc_reserve_emit<char_type>(tmp.ptr, d, m.opts)};
		::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
		return;
	}

	if constexpr (details::is_bounded_region_sink_ref_v<clean_out>)
	{
		if (outstm.ptr->overflowed) [[unlikely]]
		{
			return;
		}
		char_type *const bcurr{obuffer_curr(outstm)};
		char_type *const bend{obuffer_end(outstm)};
		::std::size_t const avail{
			(bcurr != nullptr && bend != nullptr && bend >= bcurr)
				? static_cast<::std::size_t>(bend - bcurr)
				: 0u};
		if (avail >= bound) [[likely]]
		{
			errc ec{errc::ok};
			char_type *const end{details::write_imut_doc_to_ptr<Config, false>(bcurr, d, m.opts, ec)};
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
			obuffer_set_curr(outstm, end);
			return;
		}
		if constexpr (sizeof(char_type) == 1u)
		{
			auto const *const rp{d.root_ptr()};
			if (rp != nullptr && details::can_use_fast_stream_imut_val(*rp, m.opts)) [[likely]]
			{
				errc ec{errc::ok};
				bool ovf{};
				::std::size_t const written{
					details::write_imut_val_to_tight_buffer_fast<true>(
						bcurr, avail, *rp, d.strings_padded32(),
						d.borrow_pad32_begin(), d.borrow_pad32_limit(),
						m.opts, ec, ovf)};
				if (ec != errc::ok) [[unlikely]]
				{
					details::raise_yyjson_print_reserve_error(ec);
				}
				if (bcurr != nullptr)
				{
					obuffer_set_curr(outstm, bcurr + written);
				}
				if (ovf) [[unlikely]]
				{
					outstm.ptr->overflowed = true;
				}
				return;
			}
		}
		if (bound <= (2048u / sizeof(char_type)))
		{
			char_type sbuf[(2048u / sizeof(char_type)) != 0u ? (2048u / sizeof(char_type)) : 1u];
			char_type *const end{details::imut_doc_reserve_emit<char_type>(sbuf, d, m.opts)};
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, sbuf, end);
			return;
		}
		details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> tmp(bound + 32u);
		if (tmp.ptr == nullptr) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(errc::memory_allocation);
		}
		errc ec{errc::ok};
		char_type *const end{details::write_imut_doc_to_ptr<Config, true>(tmp.ptr, d, m.opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(ec);
		}
		::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
		return;
	}
	else if constexpr (::fast_io::operations::decay::defines::has_obuffer_basic_operations<clean_out>)
	{
		constexpr bool allow_put_overstore{
			details::is_owned_scratch_obuffer_v<clean_out> ||
			requires(clean_out &o) { obuffer_minimum_size_flush_prepare_define(o); }};

		char_type *bcurr{obuffer_curr(outstm)};
		char_type *bend{obuffer_end(outstm)};
		if (bcurr != nullptr && bend != nullptr && bend >= bcurr &&
			static_cast<::std::size_t>(bend - bcurr) >= bound) [[likely]]
		{
			errc ec{errc::ok};
			char_type *const end{details::write_imut_doc_to_ptr<Config, allow_put_overstore>(bcurr, d, m.opts, ec)};
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
			obuffer_set_curr(outstm, end);
			return;
		}
		if constexpr (requires(clean_out &o) { obuffer_minimum_size_flush_prepare_define(o); })
		{
			if (bound <= (131072u / sizeof(char_type)))
			{
				obuffer_minimum_size_flush_prepare_define(outstm);
				bcurr = obuffer_curr(outstm);
				bend = obuffer_end(outstm);
				if (bcurr != nullptr && bend != nullptr && bend >= bcurr &&
					static_cast<::std::size_t>(bend - bcurr) >= bound) [[likely]]
				{
					errc ec{errc::ok};
					char_type *const end{details::write_imut_doc_to_ptr<Config, true>(bcurr, d, m.opts, ec)};
					if (ec != errc::ok) [[unlikely]]
					{
						details::raise_yyjson_print_reserve_error(ec);
					}
					obuffer_set_curr(outstm, end);
					return;
				}
			}
		}
		constexpr ::std::size_t stack_elems{(16384u / sizeof(char_type)) != 0u ? (16384u / sizeof(char_type)) : 64u};
		if (bound <= stack_elems)
		{
			char_type stack_buf[stack_elems + 32u];
			errc ec{errc::ok};
			char_type *const end{details::write_imut_doc_to_ptr<Config, true>(stack_buf, d, m.opts, ec)};
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, stack_buf, end);
			return;
		}
		if constexpr (sizeof(char_type) == 1u)
		{
			// Cap peak heap buffer at 2 MiB for giant (> 16 MiB) JSONs while keeping 1-shot kernel write for <= 16 MiB!
			if (bound > 16777216u && details::can_use_fast_stream_imut_val(*d.root_ptr(), m.opts))
			{
				details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> win(2097152u);
				if (win.ptr == nullptr) [[unlikely]]
				{
					details::raise_yyjson_print_reserve_error(errc::memory_allocation);
				}
				details::stream_imut_val_to_window_sink(
					outstm, win.ptr, win.cap, *d.root_ptr(), d.strings_padded32(),
					d.borrow_pad32_begin(), d.borrow_pad32_limit(), m.opts);
				return;
			}
		}
		details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> tmp(bound + 32u);
		if (tmp.ptr == nullptr) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(errc::memory_allocation);
		}
		errc ec{errc::ok};
		char_type *const end{details::write_imut_doc_to_ptr<Config, true>(tmp.ptr, d, m.opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(ec);
		}
		::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
	}
	else
	{
		constexpr ::std::size_t stack_elems{(16384u / sizeof(char_type)) != 0u ? (16384u / sizeof(char_type)) : 64u};
		if (bound <= stack_elems)
		{
			char_type stack_buf[stack_elems + 32u];
			errc ec{errc::ok};
			char_type *const end{details::write_imut_doc_to_ptr<Config, true>(stack_buf, d, m.opts, ec)};
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, stack_buf, end);
			return;
		}
		details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> tmp(bound + 32u);
		if (tmp.ptr == nullptr) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(errc::memory_allocation);
		}
		errc ec{errc::ok};
		char_type *const end{details::write_imut_doc_to_ptr<Config, true>(tmp.ptr, d, m.opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(ec);
		}
		::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
	}
}

template <::std::integral char_type, typename Output, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr void print_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_val<Config>>>,
	Output &outstm,
	yyjson_out_manip_t<basic_val<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	using clean_out = ::std::remove_cvref_t<Output>;
	auto const &v{*m.ptr};

	FAST_IO_IF_CONSTEVAL
	{
		::std::size_t const bound{details::imut_val_reserve_size<char_type>(v, m.opts)};
		::fast_io::details::local_operator_new_array_ptr<char_type> tmp(bound);
		char_type *const end{details::imut_val_reserve_emit<char_type>(tmp.ptr, v, m.opts)};
		::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
		return;
	}

	if constexpr (details::is_bounded_region_sink_ref_v<clean_out>)
	{
		if (outstm.ptr->overflowed) [[unlikely]]
		{
			return;
		}
		char_type *const bcurr{obuffer_curr(outstm)};
		char_type *const bend{obuffer_end(outstm)};
		::std::size_t const avail{
			(bcurr != nullptr && bend != nullptr && bend >= bcurr)
				? static_cast<::std::size_t>(bend - bcurr)
				: 0u};
		if constexpr (sizeof(char_type) == 1u)
		{
			if (details::can_use_fast_stream_imut_val(v, m.opts)) [[likely]]
			{
				// Single-pass in-place Region emit (eliminates $O(N)$ `compute_imut_write_bound` pre-walk AND `malloc`!)
				errc ec{errc::ok};
				bool ovf{};
				::std::size_t const written{
					details::write_imut_val_to_tight_buffer_fast<true>(
						bcurr, avail, v, false, nullptr, nullptr, m.opts, ec, ovf)};
				if (ec != errc::ok) [[unlikely]]
				{
					details::raise_yyjson_print_reserve_error(ec);
				}
				if (bcurr != nullptr)
				{
					obuffer_set_curr(outstm, bcurr + written);
				}
				if (ovf) [[unlikely]]
				{
					outstm.ptr->overflowed = true;
				}
				return;
			}
		}
		::std::size_t const bound{details::imut_val_reserve_size<char_type>(v, m.opts)};
		if (avail >= bound) [[likely]]
		{
			char_type *const end{details::imut_val_reserve_emit<char_type>(bcurr, v, m.opts)};
			obuffer_set_curr(outstm, end);
			return;
		}
		if (bound <= (2048u / sizeof(char_type)))
		{
			char_type sbuf[(2048u / sizeof(char_type)) != 0u ? (2048u / sizeof(char_type)) : 1u];
			char_type *const end{details::imut_val_reserve_emit<char_type>(sbuf, v, m.opts)};
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, sbuf, end);
			return;
		}
		details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> tmp(bound + 32u);
		if (tmp.ptr == nullptr) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(errc::memory_allocation);
		}
		errc ec{errc::ok};
		char_type *const end{details::write_imut_val_to_ptr<Config, true>(tmp.ptr, v, m.opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(ec);
		}
		::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
		return;
	}
	else if constexpr (sizeof(char_type) == 1u &&
					   ::fast_io::operations::decay::defines::has_obuffer_basic_operations<clean_out> &&
					   ::fast_io::operations::decay::defines::has_output_or_io_stream_buffer_flush_define<clean_out>)
	{
		if (details::can_use_fast_stream_imut_val(v, m.opts)) [[likely]]
		{
			// 1-pass direct put-area streaming into `obuf_file` / `iobuf_file` (0 pre-walk, 0 malloc!):
			details::stream_imut_val_direct_into_obuffer(outstm, v, false, nullptr, nullptr, m.opts);
			return;
		}
	}

	if constexpr (sizeof(char_type) == 1u)
	{
		if (details::can_use_fast_stream_imut_val(v, m.opts)) [[likely]]
		{
			::std::size_t const sub_vals{static_cast<::std::size_t>(v.unsafe_next() - __builtin_addressof(v))};
			if (sub_vals <= 1024u)
			{
				char_type stack_win[32768];
				details::stream_imut_val_to_window_sink(outstm, stack_win, 32768u, v, false, nullptr, nullptr, m.opts);
				return;
			}
		}
	}

	::std::size_t const bound{details::imut_val_reserve_size<char_type>(v, m.opts)};
	if constexpr (::fast_io::operations::decay::defines::has_obuffer_basic_operations<clean_out>)
	{
		char_type *const bcurr{obuffer_curr(outstm)};
		char_type *const bend{obuffer_end(outstm)};
		if (bcurr != nullptr && bend != nullptr && bend >= bcurr &&
			static_cast<::std::size_t>(bend - bcurr) >= bound) [[likely]]
		{
			char_type *const end{details::imut_val_reserve_emit<char_type>(bcurr, v, m.opts)};
			obuffer_set_curr(outstm, end);
			return;
		}
	}
	constexpr ::std::size_t stack_elems{(16384u / sizeof(char_type)) != 0u ? (16384u / sizeof(char_type)) : 64u};
	if (bound <= stack_elems)
	{
		char_type stack_buf[stack_elems + 32u];
		errc ec{errc::ok};
		char_type *const end{details::write_imut_val_to_ptr<Config, true>(stack_buf, v, m.opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(ec);
		}
		::fast_io::operations::decay::write_all_decay_dispatch(outstm, stack_buf, end);
		return;
	}
	details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> tmp(bound + 32u);
	if (tmp.ptr == nullptr) [[unlikely]]
	{
		details::raise_yyjson_print_reserve_error(errc::memory_allocation);
	}
	errc ec{errc::ok};
	char_type *const end{details::write_imut_val_to_ptr<Config, true>(tmp.ptr, v, m.opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		details::raise_yyjson_print_reserve_error(ec);
	}
	::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::size_t print_reserve_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_val<Config>>>,
	yyjson_out_manip_t<basic_val<Config>> m) noexcept
{
	return details::imut_val_reserve_size<char_type>(*m.ptr, m.opts) + 32u;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr char_type *print_reserve_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_val<Config>>>,
	char_type *iter,
	yyjson_out_manip_t<basic_val<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	FAST_IO_IF_CONSTEVAL
	{
		return details::imut_val_reserve_emit<char_type>(iter, *m.ptr, m.opts);
	}
	errc ec{errc::ok};
	char_type *const end{details::write_imut_val_to_ptr<Config, true>(iter, *m.ptr, m.opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		details::raise_yyjson_print_reserve_error(ec);
	}
	return end;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::size_t print_reserve_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_doc<Config>>>,
	yyjson_out_manip_t<basic_doc<Config>> m) noexcept
{
	return details::compute_imut_doc_write_bound(*m.ptr, m.opts) + 32u;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr char_type *print_reserve_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_doc<Config>>>,
	char_type *iter,
	yyjson_out_manip_t<basic_doc<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	FAST_IO_IF_CONSTEVAL
	{
		return details::imut_doc_reserve_emit<char_type>(iter, *m.ptr, m.opts);
	}
	errc ec{errc::ok};
	char_type *const end{details::write_imut_doc_to_ptr<Config, true>(iter, *m.ptr, m.opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		details::raise_yyjson_print_reserve_error(ec);
	}
	return end;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::size_t print_reserve_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_mut_val<Config>>>,
	yyjson_out_manip_t<basic_mut_val<Config>> m) noexcept
{
	return details::mut_val_reserve_size<char_type>(*m.ptr, m.opts);
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr char_type *print_reserve_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_mut_val<Config>>>,
	char_type *iter,
	yyjson_out_manip_t<basic_mut_val<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::mut_val_reserve_emit<char_type>(iter, *m.ptr, m.opts);
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::size_t print_reserve_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_mut_doc<Config>>>,
	yyjson_out_manip_t<basic_mut_doc<Config>> m) noexcept
{
	return m.ptr->has_root() ? details::mut_val_reserve_size<char_type>(*m.ptr->root_ptr(), m.opts) : 8u;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr char_type *print_reserve_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_mut_doc<Config>>>,
	char_type *iter,
	yyjson_out_manip_t<basic_mut_doc<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *rp{m.ptr->root_ptr()};
	if (rp == nullptr) [[unlikely]]
	{
		details::raise_yyjson_print_reserve_error(errc::empty_content);
	}
	return details::mut_val_reserve_emit<char_type>(iter, *rp, m.opts);
}

template <::std::integral char_type, typename T>
	requires(sizeof(char_type) == 1u)
inline constexpr ::std::size_t print_reserve_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_direct_manip_t<T>>,
	yyjson_direct_manip_t<T> m) noexcept
{
	return m.opts.leading_spaces + 16u + details::direct_json_bound<char_type>(*m.ptr, m.opts, 0u);
}

template <::std::integral char_type, typename T>
	requires(sizeof(char_type) == 1u)
inline constexpr char_type *print_reserve_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_direct_manip_t<T>>,
	char_type *iter,
	yyjson_direct_manip_t<T> m) FAST_IO_HERBCEPTIONS_THROWS
{
	write_flag const flg{m.opts.effective_flags()};
	if (m.opts.leading_spaces != 0u)
	{
		iter = details::emit_spaces_fast(iter, static_cast<char_type>(u8' '), m.opts.leading_spaces);
	}
	errc ec{errc::ok};
	char_type *end{details::direct_json_emit<char_type>(iter, *m.ptr, m.opts, flg, 0u, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		details::raise_yyjson_print_reserve_error(ec);
	}
	if (has_write_flag(flg, write_flag::newline_at_end))
	{
		if (has_write_flag(flg, write_flag::crlf_newline))
		{
			*end++ = static_cast<char_type>(u8'\r');
		}
		*end++ = static_cast<char_type>(u8'\n');
	}
	return end;
}

// ============================================================================
// CPO Definitions: Hybrid 100%-Accelerated `contiguous_scannable` +
//                  Arbitrary-Boundary State-Machine `context_scannable`!
// ============================================================================

template <typename Config>
inline constexpr yyjson_get_manip_t<Config> scan_alias_define(
	::fast_io::io_alias_t, basic_doc<Config> &d) noexcept
{
	// Default `scan` stops cleanly at the end of one JSON value (`stop_when_done`) so `io::scan(in, doc1, doc2)` works!
	read_options opts{};
	opts.flags = read_flag::stop_when_done;
	return {__builtin_addressof(d), opts};
}

/// @brief 1. 100%-Accelerated Contiguous & Padded-Contiguous Scan (`parse_by_scan`, `rscan`, contiguous `pscan`,
///           `padded_input_region`, `native_file_loader`, `padded_iregion_view`, `ibuffer_view`, `fast_io::to`).
template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::fast_io::parse_result<char_type const *> scan_contiguous_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>,
	char_type const *first, char_type const *last,
	yyjson_get_manip_t<Config> target) noexcept
{
	char_type const *consumed{first};
	::std::size_t err_pos{};
	errc const ec{details::dispatch_read_doc_contiguous(first, last, *target.doc_ptr, target.opts, consumed, err_pos)};
	return {consumed, errc_to_parse_code(ec)};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::fast_io::parse_result<char_type const *> scan_contiguous_padding_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>,
	char_type const *first, char_type const *last, ::std::size_t padding,
	yyjson_get_manip_t<Config> target) noexcept
{
	char_type const *consumed{first};
	::std::size_t err_pos{};
	errc const ec{
		details::dispatch_read_doc_contiguous(first, last, *target.doc_ptr, target.opts, consumed, err_pos, padding)};
	return {consumed, errc_to_parse_code(ec)};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type scan_contiguous_result_in_range(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>) noexcept
{
	return {};
}

/// @brief 2. Stateful Context Scanner (`io::scan` over pipes, sockets, and arbitrary 1-byte / N-byte chunk boundaries).
template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::fast_io::io_type_t<details::yyjson_scan_context_state<Config>> scan_context_type(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::fast_io::parse_result<char_type const *> scan_context_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>,
	details::yyjson_scan_context_state<Config> &st,
	char_type const *first, char_type const *last,
	yyjson_get_manip_t<Config> &target) noexcept
{
	if (!has_read_flag(target.opts.effective_flags(), read_flag::stop_when_done))
	{
		// Exact-EOF mode (`yyjson_exact_get`): accumulate all chunks until `scan_context_eof_define`!
		if (first != last)
		{
			st.fsm.started = true;
			st.fsm.buf.append(first, last);
		}
		return {last, ::fast_io::parse_code::partial};
	}

	auto r{st.fsm.feed_chunk(first, last, target.opts)};
	if (r.code != ::fast_io::parse_code::ok)
	{
		return r;
	}
	read_options inner{target.opts};
	inner.flags &= ~read_flag::stop_when_done;
	inner.flags &= ~read_flag::borrow_strings; // `st.fsm.buf` is temporary staging!
	char_type const *consumed{};
	::std::size_t err_pos{};
	errc const ec{details::dispatch_read_doc_contiguous(
		st.fsm.buf.data(), st.fsm.buf.data() + st.fsm.buf.size(), *target.doc_ptr, inner, consumed, err_pos)};
	st.fsm.reset();
	return {r.iter, errc_to_parse_code(ec)};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::fast_io::parse_code scan_context_eof_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>,
	details::yyjson_scan_context_state<Config> &st,
	yyjson_get_manip_t<Config> &target) noexcept
{
	if (!has_read_flag(target.opts.effective_flags(), read_flag::stop_when_done))
	{
		if (st.fsm.buf.empty())
		{
			return ::fast_io::parse_code::end_of_file;
		}
		read_options inner{target.opts};
		inner.flags &= ~read_flag::borrow_strings;
		char_type const *consumed{};
		::std::size_t err_pos{};
		errc const ec{details::dispatch_read_doc_contiguous(
			st.fsm.buf.data(), st.fsm.buf.data() + st.fsm.buf.size(), *target.doc_ptr, inner, consumed, err_pos)};
		st.fsm.reset();
		return errc_to_parse_code(ec);
	}

	auto const eof_ec{st.fsm.finish_at_eof()};
	if (eof_ec != ::fast_io::parse_code::ok)
	{
		st.fsm.reset();
		return eof_ec;
	}
	read_options inner{target.opts};
	inner.flags &= ~read_flag::stop_when_done;
	inner.flags &= ~read_flag::borrow_strings;
	char_type const *consumed{};
	::std::size_t err_pos{};
	errc const ec{details::dispatch_read_doc_contiguous(
		st.fsm.buf.data(), st.fsm.buf.data() + st.fsm.buf.size(), *target.doc_ptr, inner, consumed, err_pos)};
	st.fsm.reset();
	return errc_to_parse_code(ec);
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type scan_context_result_in_range(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>) noexcept
{
	return {};
}

/// @brief 3. Formal proof (`scan_context_terminal_contiguous_equivalent`) opting `ibuffer_view`, `rscan`,
///           contiguous `pscan`, and `fast_io::to` into 100%-accelerated zero-FSM `scan_contiguous_define`!
template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type scan_context_terminal_contiguous_equivalent(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type scan_context_terminal_padding_equivalent(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type to_terminal_contiguous_staging_preferred(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>) noexcept
{
	return {};
}

/// @brief 4. Transactional Current-Chunk Fast Accelerator (`current_chunk_context_scannable`):
///           Even on a refillable `ibuf_file`, if a self-delimiting JSON container/string/literal (`{...}`, `[...]`,
///           `"..."`, `true`, `false`, `null`) finishes strictly before `last` (`consumed < last`), parses it
///           in-place with ZERO `fsm.buf` copy!
template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::size_t scan_context_current_chunk_minimum_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>) noexcept
{
	return 16u;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::fast_io::parse_result<char_type const *> scan_context_current_chunk_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>,
	char_type const *first, char_type const *last,
	yyjson_get_manip_t<Config> &target) noexcept
{
	read_flag const flg{target.opts.effective_flags()};
	if (!has_read_flag(flg, read_flag::stop_when_done))
	{
		return {first, ::fast_io::parse_code::partial};
	}
	char_type const *p{details::simd::skip_whitespace(first, last)};
	if (p == last)
	{
		return {first, ::fast_io::parse_code::partial};
	}
	auto const c{static_cast<unsigned char>(*p)};
	// Self-delimiting roots (`{...}` or `[...]`) where closing bracket strictly precedes `last`:
	if (c == '{' || c == '[')
	{
		char_type const *probe{p};
		errc err{errc::ok};
		constexpr read_flag ext_m{read_flag::allow_comments | read_flag::allow_single_quoted_str};
		bool const ok{has_read_flag(flg, ext_m)
						  ? details::skip_balanced_container<true>(probe, last, target.opts.max_depth, err, flg)
						  : details::skip_balanced_container<false>(probe, last, target.opts.max_depth, err)};
		if (!ok)
		{
			if (err == errc::unexpected_end)
			{
				// Crosses refill boundary -> hand off untouched to `scan_context_define` FSM!
				return {first, ::fast_io::parse_code::partial};
			}
		}
		else if (probe < last)
		{
			read_options safe_opts{target.opts};
			safe_opts.flags &= ~read_flag::borrow_strings; // Refillable buffer will be overwritten on next refill!
			char_type const *consumed{};
			::std::size_t err_pos{};
			errc const ec{details::dispatch_read_doc_contiguous(p, probe, *target.doc_ptr, safe_opts, consumed, err_pos)};
			return {probe, errc_to_parse_code(ec)};
		}
	}
	return {first, ::fast_io::parse_code::partial};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type scan_context_current_chunk_result_in_range(
	::fast_io::io_reserve_type_t<char_type, yyjson_get_manip_t<Config>>) noexcept
{
	return {};
}

/// @brief Direct Stream (`S`) JSON Device Writer (`obuf_file`, `native_file`, `c_file_unlocked`, `filebuf_file`, string sinks, etc.)!
template <typename OutStream, typename Target>
	requires requires(Target const &t) { print_alias_define(::fast_io::io_alias, t); }
inline constexpr void
write_to_device(OutStream &&out, Target const &target, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using target_t = ::std::remove_cvref_t<Target>;
	using char_type = typename target_t::config_type::char_type;
	yyjson_out_manip_t<target_t> const m{__builtin_addressof(target), opts};
	if constexpr (::fast_io::operations::defines::has_output_or_io_stream_ref_define<::std::remove_cvref_t<OutStream>>)
	{
		decltype(auto) outref{::fast_io::operations::output_stream_ref(out)};
		if constexpr (requires {
						  print_define(::fast_io::io_reserve_type<char_type, yyjson_out_manip_t<target_t>>, outref, m);
					  })
		{
			print_define(::fast_io::io_reserve_type<char_type, yyjson_out_manip_t<target_t>>, outref, m);
			return;
		}
	}
	::fast_io::details::print_snapshot_fields<false>(::std::forward<OutStream>(out), m);
}

/// @brief Direct Positioned (`P`) JSON Device Writer (`native_file`, `obuf_file`, etc. with mandatory single-argument `positioned_coordinate`)!
template <typename PosDev, ::fast_io::positioned_coordinate Pos, typename Target>
	requires requires(Target const &t) { print_alias_define(::fast_io::io_alias, t); }
inline constexpr ::fast_io::intfpos_t
pwrite_to_device(PosDev &&dev, Pos pos, Target const &target, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using target_t = ::std::remove_cvref_t<Target>;
	using char_type = typename target_t::config_type::char_type;
	return ::fast_io::io::pprint<char_type>(
		::std::forward<PosDev>(dev), pos,
		yyjson_out_manip_t<target_t>{__builtin_addressof(target), opts});
}

// ============================================================================
// Multi-Threaded (Work-Stealing Pool) & Transactional Hosted Operations
// ============================================================================

#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))

namespace details
{

template <::std::integral char_type>
struct ndjson_byte_chunk_span
{
	char_type const *b{};
	char_type const *e{};
};

/// @brief $O(1)$ (`<= max_chunks`) `\n`-aligned byte range splitter for parallel NDJSON ingestion.
///        Eliminates the single-threaded full-buffer `memchr` pre-pass before `parallel_for`!
template <::std::integral char_type>
[[nodiscard]] inline ::std::size_t split_ndjson_byte_chunks(
	char_type const *first,
	char_type const *last,
	ndjson_byte_chunk_span<char_type> *out_chunks,
	::std::size_t max_chunks) noexcept
{
	::std::size_t const total_len{static_cast<::std::size_t>(last - first)};
	if (total_len == 0u || max_chunks == 0u)
	{
		return 0u;
	}
	::std::size_t target{total_len / 16384u};
	if (target < 1u)
	{
		target = 1u;
	}
	if (target > max_chunks)
	{
		target = max_chunks;
	}
	if (target == 1u)
	{
		out_chunks[0] = {first, last};
		return 1u;
	}
	::std::size_t const step{total_len / target};
	::std::size_t n_out{};
	char_type const *cur{first};
	for (::std::size_t c{}; c + 1u < target && cur < last; ++c)
	{
		::std::size_t const rem{static_cast<::std::size_t>(last - cur)};
		if (rem <= step)
		{
			break;
		}
		char_type const *probe{cur + step};
		char_type const *nl{};
		if constexpr (sizeof(char_type) == 1u)
		{
			auto const *found{static_cast<char_type const *>(
				__builtin_memchr(probe, static_cast<int>(u8'\n'), static_cast<::std::size_t>(last - probe)))};
			nl = (found != nullptr) ? (found + 1) : last;
		}
		else
		{
			nl = probe;
			while (nl != last && *nl != static_cast<char_type>(u8'\n'))
			{
				++nl;
			}
			if (nl != last)
			{
				++nl;
			}
		}
		out_chunks[n_out++] = {cur, nl};
		cur = nl;
	}
	if (cur < last)
	{
		out_chunks[n_out++] = {cur, last};
	}
	return n_out;
}

template <::std::integral char_type>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline char_type const *find_next_newline(
	char_type const *p, char_type const *end) noexcept
{
	if constexpr (sizeof(char_type) == 1u)
	{
		auto const *found{static_cast<char_type const *>(
			__builtin_memchr(p, static_cast<int>(u8'\n'), static_cast<::std::size_t>(end - p)))};
		return (found != nullptr) ? found : end;
	}
	else
	{
		char_type const *nl{p};
		while (nl != end && *nl != static_cast<char_type>(u8'\n'))
		{
			++nl;
		}
		return nl;
	}
}

/// @brief Relocates any arena-allocated strings / `ext_num_slab`s inside `vals[idx_b..idx_e)` whose pointers
///        fall outside `[backing_beg, backing_end]` into `dst_arena` (called only on the `<0.1%` escaped/ext_num path).
template <typename Config, typename Arena>
[[nodiscard]] inline bool relocate_nonborrowed_val_refs(
	basic_val<Config> *vals,
	::std::size_t idx_b,
	::std::size_t idx_e,
	typename Config::char_type const *backing_beg,
	typename Config::char_type const *backing_end,
	Arena &dst_arena) noexcept
{
	using char_type = typename Config::char_type;
	for (::std::size_t idx{idx_b}; idx != idx_e; ++idx)
	{
		basic_val<Config> &v{vals[idx]};
		if (v.is_str() || v.is_raw())
		{
			if (!(v.uni.str >= backing_beg && v.uni.str <= backing_end))
			{
				::std::size_t const slen{v.raw_len()};
				auto *nb{dst_arena.template allocate_chars<char_type>(slen + 1u)};
				if (nb == nullptr) [[unlikely]]
				{
					return false;
				}
				if (slen != 0u)
				{
					copy_elems(nb, v.uni.str, slen);
				}
				nb[slen] = char_type{};
				v.uni.str = nb;
			}
		}
		else if (v.is_num() && v.get_subtype() == subtype::ext_num)
		{
			auto const *old_slab{static_cast<ext_num_slab<char_type> const *>(v.uni.ext)};
			auto *new_slab{dst_arena.template construct<ext_num_slab<char_type>>(*old_slab)};
			if (new_slab == nullptr) [[unlikely]]
			{
				return false;
			}
			if (v.get_ext_kind() == ext_num_kind::bigint)
			{
				::std::size_t const blen{old_slab->data.slice.len};
				auto *bchars{dst_arena.template allocate_chars<char_type>(blen)};
				if (bchars == nullptr) [[unlikely]]
				{
					return false;
				}
				copy_elems(bchars, old_slab->data.slice.ptr, blen);
				new_slab->data.slice.ptr = bchars;
			}
			v.uni.ext = new_slab;
		}
	}
	return true;
}

} // namespace details

/// @brief Multi-threaded NDJSON / JSON-Lines parser using `fast_io::parallel::work_stealing_pool`!
///        Splits `[first, last)` in $O(1)$ into `\n`-aligned chunks and scans + parses lines in parallel per worker.
template <typename Config = default_config, typename Pool>
[[nodiscard]] inline ::fast_io::containers::vector<basic_doc<Config>, typename Config::allocator_type>
parallel_parse_ndjson(
	Pool &pool,
	::std::basic_string_view<typename Config::char_type> ndjson_text,
	read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using doc_t = basic_doc<Config>;
	using alloc_t = typename Config::allocator_type;

	read_options line_opts{opts};
	line_opts.version = spec::rfc8259;
	line_opts.flags = opts.effective_flags() & (~read_flag::stop_when_done);

	if (ndjson_text.size() >= 16384u)
	{
		details::ndjson_byte_chunk_span<char_type> byte_chunks[64];
		::std::size_t const num_chunks{details::split_ndjson_byte_chunks(
			ndjson_text.data(), ndjson_text.data() + ndjson_text.size(), byte_chunks, 64u)};
		if (num_chunks == 0u)
		{
			return {};
		}

		struct chunk_line_span
		{
			char_type const *b;
			char_type const *e;
		};
		::fast_io::containers::vector<::fast_io::containers::vector<chunk_line_span, alloc_t>, alloc_t> chunk_spans{};
		chunk_spans.resize(num_chunks);
		::fast_io::operations::parallel_for(
			pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_chunks, 1u},
			[&](::std::size_t bc, ::std::size_t ec_idx, ::std::size_t) noexcept {
				for (::std::size_t c{bc}; c != ec_idx; ++c)
				{
					char_type const *p{byte_chunks[c].b};
					char_type const *const cend{byte_chunks[c].e};
					auto &local_spans{chunk_spans[c]};
					local_spans.reserve((static_cast<::std::size_t>(cend - p) >> 6u) + 8u);
					while (p != cend)
					{
						char_type const *const nl{details::find_next_newline(p, cend)};
						char_type const *const ws_trim{details::simd::skip_whitespace(p, nl)};
						if (ws_trim != nl)
						{
							local_spans.push_back({ws_trim, nl});
						}
						p = (nl == cend) ? cend : (nl + 1);
					}
				}
			});

		::std::size_t chunk_offs[65];
		chunk_offs[0] = 0u;
		for (::std::size_t c{}; c != num_chunks; ++c)
		{
			chunk_offs[c + 1u] = chunk_offs[c] + chunk_spans[c].size();
		}
		::std::size_t const total_docs{chunk_offs[num_chunks]};
		::fast_io::containers::vector<doc_t, alloc_t> out_docs{};
		if (total_docs == 0u)
		{
			return out_docs;
		}
		out_docs.resize(total_docs);

		::std::atomic<unsigned> first_err{0u};
		char_type const *const full_end{ndjson_text.data() + ndjson_text.size()};
		::fast_io::operations::parallel_for(
			pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_chunks, 1u},
			[&](::std::size_t bc, ::std::size_t ec_idx, ::std::size_t) noexcept {
				for (::std::size_t c{bc}; c != ec_idx; ++c)
				{
					if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
					{
						return;
					}
					auto const &local_spans{chunk_spans[c]};
					::std::size_t const base{chunk_offs[c]};
					::std::size_t const n{local_spans.size()};
					for (::std::size_t j{}; j != n; ++j)
					{
						if ((j & 15u) == 0u && first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
						{
							return;
						}
						read_options c_opts{line_opts};
						if ((base + j) != 0u)
						{
							c_opts.flags &= (~read_flag::allow_bom);
						}
						char_type const *const sb{local_spans[j].b};
						char_type const *const se{local_spans[j].e};
						char_type const *consumed{};
						::std::size_t err_pos{};
						::std::size_t const tail_rem{static_cast<::std::size_t>(full_end - se)};
						::std::size_t const sentinel_pad{(se < full_end) ? tail_rem : 0u};
						errc const ec{details::dispatch_read_doc_contiguous(
							sb, se, out_docs[base + j], c_opts, consumed, err_pos, tail_rem, sentinel_pad)};
						if (ec != errc::ok) [[unlikely]]
						{
							unsigned expected{0u};
							(void)first_err.compare_exchange_strong(
								expected, static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
					}
				}
			});

		unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
		if (err_u != 0u) [[unlikely]]
		{
			throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
		}
		return FAST_IO_YYJSON_HC_MOVE_RETURN(out_docs);
	}

	struct line_span
	{
		char_type const *b;
		char_type const *e;
	};
	::fast_io::containers::vector<line_span, alloc_t> lines{};
	lines.reserve((ndjson_text.size() >> 6u) + 16u);
	char_type const *p{ndjson_text.data()};
	char_type const *const end{p + ndjson_text.size()};
	while (p != end)
	{
		char_type const *const nl{details::find_next_newline(p, end)};
		char_type const *const ws_trim{details::simd::skip_whitespace(p, nl)};
		if (ws_trim != nl)
		{
			lines.push_back({ws_trim, nl});
		}
		p = (nl == end) ? end : (nl + 1);
	}

	::std::size_t const n_lines{lines.size()};
	if (n_lines == 0u)
	{
		return {};
	}
	::fast_io::containers::vector<doc_t, alloc_t> out_docs{};
	out_docs.resize(n_lines);

	::std::atomic<unsigned> first_err{0u};
	::std::size_t const grain{n_lines < 64u ? 1u : 64u};
	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, n_lines, grain},
		[&](::std::size_t begin_i, ::std::size_t end_i, ::std::size_t) noexcept {
			for (::std::size_t i{begin_i}; i != end_i; ++i)
			{
				if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
				{
					return;
				}
				read_options i_opts{line_opts};
				if (i != 0u)
				{
					i_opts.flags &= (~read_flag::allow_bom);
				}
				char_type const *consumed{};
				::std::size_t err_pos{};
				::std::size_t const tail_rem{static_cast<::std::size_t>(end - lines[i].e)};
				errc const ec{details::dispatch_read_doc_contiguous(
					lines[i].b, lines[i].e, out_docs[i], i_opts, consumed, err_pos, tail_rem, tail_rem)};
				if (ec != errc::ok) [[unlikely]]
				{
					unsigned expected{0u};
					(void)first_err.compare_exchange_strong(
						expected, static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
					return;
				}
			}
		});

	unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
	if (err_u != 0u) [[unlikely]]
	{
		throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
	}
	return FAST_IO_YYJSON_HC_MOVE_RETURN(out_docs);
}

/// @brief Slab-batched multi-threaded NDJSON container eliminating per-record heap `malloc`/`free` contention!
///        Allocates at most 64 L3-resident worker chunk slabs regardless of whether the stream has 1,000 or 10,000,000 records.
template <typename Config = default_config>
class basic_ndjson_batch
{
public:
	using config_type = Config;
	using char_type = typename Config::char_type;
	using val_type = basic_val<Config>;
	using allocator_type = typename Config::allocator_type;

	struct record_meta
	{
		::std::size_t val_count{};
		::std::size_t read_bytes{};
		::std::size_t write_extra{};
		::std::size_t max_depth{};
	};

	struct chunk_slab
	{
		val_type const *tape_ptr{};
		basic_doc<Config> doc{};
		basic_arena<allocator_type> arena{};
	};

private:
	using val_alloc_adapter = ::fast_io::typed_generic_allocator_adapter<allocator_type, val_type>;
	using char_alloc_adapter = ::fast_io::typed_generic_allocator_adapter<allocator_type, char_type>;

	::fast_io::containers::vector<chunk_slab, allocator_type> slabs_{};
	::fast_io::containers::vector<val_type const *, allocator_type> roots_{};
	::fast_io::containers::vector<record_meta, allocator_type> metas_{};
	::fast_io::containers::vector<::fast_io::containers::vector<details::ndjson_chunk_rec_info, allocator_type>, allocator_type> chunk_recs_{};
	val_type *master_vals_{};
	::std::size_t master_vals_cap_{};
	char_type *master_chars_{};
	::std::size_t master_chars_cap_{};
	char_type const *borrow_pad32_beg_{};
	char_type const *borrow_pad32_lim_{};
	bool strings_padded32_{};

	inline void unbind_slab_windows() noexcept
	{
		for (auto &sl : slabs_)
		{
			sl.doc.bind_external_vals_window(nullptr, 0u);
			sl.tape_ptr = nullptr;
		}
	}

	inline void free_master_buffers() noexcept
	{
		unbind_slab_windows();
		if (master_vals_ != nullptr)
		{
			val_alloc_adapter::deallocate_n(master_vals_, master_vals_cap_);
			master_vals_ = nullptr;
			master_vals_cap_ = 0u;
		}
		if (master_chars_ != nullptr)
		{
			char_alloc_adapter::deallocate_n(master_chars_, master_chars_cap_);
			master_chars_ = nullptr;
			master_chars_cap_ = 0u;
		}
	}

public:
	constexpr basic_ndjson_batch() noexcept = default;
	basic_ndjson_batch(basic_ndjson_batch const &) = delete;
	basic_ndjson_batch &operator=(basic_ndjson_batch const &) = delete;

	constexpr basic_ndjson_batch(basic_ndjson_batch &&other) noexcept
		: slabs_{::std::move(other.slabs_)},
		  roots_{::std::move(other.roots_)},
		  metas_{::std::move(other.metas_)},
		  chunk_recs_{::std::move(other.chunk_recs_)},
		  master_vals_{other.master_vals_},
		  master_vals_cap_{other.master_vals_cap_},
		  master_chars_{other.master_chars_},
		  master_chars_cap_{other.master_chars_cap_},
		  borrow_pad32_beg_{other.borrow_pad32_beg_},
		  borrow_pad32_lim_{other.borrow_pad32_lim_},
		  strings_padded32_{other.strings_padded32_}
	{
		other.master_vals_ = nullptr;
		other.master_vals_cap_ = 0u;
		other.master_chars_ = nullptr;
		other.master_chars_cap_ = 0u;
		other.borrow_pad32_beg_ = nullptr;
		other.borrow_pad32_lim_ = nullptr;
		other.strings_padded32_ = false;
	}

	constexpr basic_ndjson_batch &operator=(basic_ndjson_batch &&other) noexcept
	{
		if (this != __builtin_addressof(other))
		{
			clear();
			slabs_ = ::std::move(other.slabs_);
			roots_ = ::std::move(other.roots_);
			metas_ = ::std::move(other.metas_);
			chunk_recs_ = ::std::move(other.chunk_recs_);
			master_vals_ = other.master_vals_;
			master_vals_cap_ = other.master_vals_cap_;
			master_chars_ = other.master_chars_;
			master_chars_cap_ = other.master_chars_cap_;
			borrow_pad32_beg_ = other.borrow_pad32_beg_;
			borrow_pad32_lim_ = other.borrow_pad32_lim_;
			strings_padded32_ = other.strings_padded32_;
			other.master_vals_ = nullptr;
			other.master_vals_cap_ = 0u;
			other.master_chars_ = nullptr;
			other.master_chars_cap_ = 0u;
			other.borrow_pad32_beg_ = nullptr;
			other.borrow_pad32_lim_ = nullptr;
			other.strings_padded32_ = false;
		}
		return *this;
	}

	~basic_ndjson_batch()
	{
		clear();
	}

	[[nodiscard]] inline constexpr ::std::size_t size() const noexcept
	{
		return roots_.size();
	}
	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return roots_.empty();
	}
	[[nodiscard]] inline constexpr val_type const &operator[](::std::size_t idx) const noexcept
	{
		return *roots_[idx];
	}
	[[nodiscard]] inline constexpr val_type const *root_ptr(::std::size_t idx) const noexcept
	{
		return roots_[idx];
	}
	[[nodiscard]] inline constexpr record_meta const &meta(::std::size_t idx) const noexcept
	{
		return metas_[idx];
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

	inline void clear() noexcept
	{
		roots_.clear();
		metas_.clear();
		chunk_recs_.clear();
		free_master_buffers();
		slabs_.clear();
		borrow_pad32_beg_ = nullptr;
		borrow_pad32_lim_ = nullptr;
		strings_padded32_ = false;
	}

	inline void init_from_parts(
		::fast_io::containers::vector<chunk_slab, allocator_type> &&slabs,
		::fast_io::containers::vector<val_type const *, allocator_type> &&roots,
		::fast_io::containers::vector<record_meta, allocator_type> &&metas,
		bool all_padded32,
		char_type const *b_beg = nullptr,
		char_type const *b_lim = nullptr) noexcept
	{
		free_master_buffers();
		slabs_ = ::std::move(slabs);
		roots_ = ::std::move(roots);
		metas_ = ::std::move(metas);
		strings_padded32_ = all_padded32;
		borrow_pad32_beg_ = b_beg;
		borrow_pad32_lim_ = b_lim;
	}

	[[nodiscard]] inline val_type *ensure_master_vals(::std::size_t needed_cap) noexcept
	{
		if (needed_cap <= master_vals_cap_)
		{
			return master_vals_;
		}
		unbind_slab_windows();
		if (master_vals_ != nullptr)
		{
			val_alloc_adapter::deallocate_n(master_vals_, master_vals_cap_);
			master_vals_ = nullptr;
			master_vals_cap_ = 0u;
		}
		master_vals_ = val_alloc_adapter::allocate(needed_cap);
		if (master_vals_ != nullptr) [[likely]]
		{
			master_vals_cap_ = needed_cap;
		}
		return master_vals_;
	}

	[[nodiscard]] inline char_type *ensure_master_chars(::std::size_t needed_cap) noexcept
	{
		if (needed_cap <= master_chars_cap_)
		{
			return master_chars_;
		}
		if (master_chars_ != nullptr)
		{
			char_alloc_adapter::deallocate_n(master_chars_, master_chars_cap_);
			master_chars_ = nullptr;
			master_chars_cap_ = 0u;
		}
		master_chars_ = char_alloc_adapter::allocate(needed_cap);
		if (master_chars_ != nullptr) [[likely]]
		{
			master_chars_cap_ = needed_cap;
		}
		return master_chars_;
	}

	inline ::fast_io::containers::vector<chunk_slab, allocator_type> &slabs_mut() noexcept
	{
		return slabs_;
	}
	inline ::fast_io::containers::vector<val_type const *, allocator_type> &roots_mut() noexcept
	{
		return roots_;
	}
	inline ::fast_io::containers::vector<record_meta, allocator_type> &metas_mut() noexcept
	{
		return metas_;
	}
	inline ::fast_io::containers::vector<::fast_io::containers::vector<details::ndjson_chunk_rec_info, allocator_type>, allocator_type> &
	chunk_recs_mut() noexcept
	{
		return chunk_recs_;
	}
	inline void set_pad32_state(bool all_padded32, char_type const *b_beg, char_type const *b_lim) noexcept
	{
		strings_padded32_ = all_padded32;
		borrow_pad32_beg_ = b_beg;
		borrow_pad32_lim_ = b_lim;
	}

	inline void upgrade_borrowed_pad32(char_type const *b_beg, char_type const *b_lim) noexcept
	{
		borrow_pad32_beg_ = b_beg;
		borrow_pad32_lim_ = b_lim;
		bool all_arenas_ok{true};
		for (auto &sl : slabs_)
		{
			if (!sl.doc.arena().empty() && !sl.doc.arena().ensure_simd_tail_pad32()) [[unlikely]]
			{
				all_arenas_ok = false;
			}
			if (!sl.arena.empty() && !sl.arena.ensure_simd_tail_pad32()) [[unlikely]]
			{
				all_arenas_ok = false;
			}
		}
		if (all_arenas_ok)
		{
			strings_padded32_ = true;
		}
	}
};

using ndjson_batch = basic_ndjson_batch<default_config>;

/// @brief Reusable in-place overload of `parallel_parse_ndjson_batch` retaining existing `chunk_slab` capacities across calls!
template <typename Config = default_config, typename Pool>
inline void
parallel_parse_ndjson_batch(
	Pool &pool,
	::std::basic_string_view<typename Config::char_type> ndjson_text,
	basic_ndjson_batch<Config> &out_batch,
	read_options opts = {},
	::std::size_t extra_input_pad_elems = 0u) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using val_t = basic_val<Config>;
	using doc_t = basic_doc<Config>;
	using batch_t = basic_ndjson_batch<Config>;
	using meta_t = typename batch_t::record_meta;

	details::ndjson_byte_chunk_span<char_type> byte_chunks[64];
	::std::size_t const num_chunks{details::split_ndjson_byte_chunks(
		ndjson_text.data(), ndjson_text.data() + ndjson_text.size(), byte_chunks, 64u)};
	if (num_chunks == 0u)
	{
		out_batch.roots_mut().clear();
		out_batch.metas_mut().clear();
		out_batch.set_pad32_state(false, nullptr, nullptr);
		return;
	}

	read_flag const flg_all{opts.effective_flags()};
	bool const caller_borrow{has_read_flag(flg_all, read_flag::borrow_strings)};
	constexpr read_flag ext_mask{
		read_flag::allow_trailing_commas | read_flag::allow_comments |
		read_flag::allow_inf_and_nan | read_flag::allow_ext_number |
		read_flag::allow_ext_escape | read_flag::allow_ext_whitespace |
		read_flag::allow_single_quoted_str | read_flag::allow_unquoted_key |
		read_flag::allow_bom | read_flag::allow_unescaped_ctrl |
		read_flag::number_as_raw | read_flag::lazy_subtree};
	bool const use_fast_flat{
		(sizeof(char_type) == 1u) && !has_read_flag(flg_all, ext_mask)};

	auto &slabs{out_batch.slabs_mut()};
	if (slabs.size() < num_chunks)
	{
		slabs.resize(num_chunks);
	}
	auto &chunk_recs{out_batch.chunk_recs_mut()};
	if (chunk_recs.size() < num_chunks)
	{
		chunk_recs.resize(num_chunks);
	}

	::std::size_t chunk_val_offs[65]{};
	val_t *master_vals{};
	char_type *master_chars{};
	ptrdiff_t master_chars_rebase{};
	if constexpr (sizeof(char_type) == 1u)
	{
		if (use_fast_flat) [[likely]]
		{
			for (::std::size_t c{}; c != num_chunks; ++c)
			{
				::std::size_t const clen{static_cast<::std::size_t>(byte_chunks[c].e - byte_chunks[c].b)};
				chunk_val_offs[c + 1u] = chunk_val_offs[c] + (clen >> 2u) + 128u;
			}
			master_vals = out_batch.ensure_master_vals(chunk_val_offs[num_chunks]);
			if (master_vals == nullptr) [[unlikely]]
			{
				out_batch.clear();
				throw_yyjson_error(errc::memory_allocation);
			}
			if (!caller_borrow)
			{
				master_chars = out_batch.ensure_master_chars(ndjson_text.size() + 68u);
				if (master_chars == nullptr) [[unlikely]]
				{
					out_batch.clear();
					throw_yyjson_error(errc::memory_allocation);
				}
				__builtin_memset(master_chars + ndjson_text.size(), 0, 68u * sizeof(char_type));
				master_chars_rebase = master_chars - ndjson_text.data();
			}
		}
	}

	::std::atomic<unsigned> first_err{0u};
	::std::atomic<bool> all_chunks_padded{!caller_borrow};
	char_type const *const full_end{ndjson_text.data() + ndjson_text.size()};

	read_options base_opts{opts};
	base_opts.version = spec::rfc8259;
	base_opts.flags = flg_all & (~read_flag::stop_when_done);

	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_chunks, 1u},
		[&](::std::size_t bc, ::std::size_t ec_idx, ::std::size_t) noexcept {
			doc_t ext_scratch{};
			for (::std::size_t c{bc}; c != ec_idx; ++c)
			{
				if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
				{
					return;
				}
				::std::size_t const clen{static_cast<::std::size_t>(byte_chunks[c].e - byte_chunks[c].b)};
				auto &slab{slabs[c]};
				slab.arena.reset_for_reuse();
				auto &recs{chunk_recs[c]};
				recs.clear();
				recs.reserve((clen >> 6u) + 8u);
				read_options c_opts{base_opts};
				if (c != 0u)
				{
					c_opts.flags &= (~read_flag::allow_bom);
				}

				if constexpr (sizeof(char_type) == 1u)
				{
					if (use_fast_flat) [[likely]]
					{
						slab.doc.bind_external_vals_window(
							master_vals + chunk_val_offs[c], chunk_val_offs[c + 1u] - chunk_val_offs[c]);
						char_type const *cb{byte_chunks[c].b};
						char_type const *ce{byte_chunks[c].e};
						::std::size_t sentinel_pad{};
						if (!caller_borrow)
						{
							if (clen != 0u) [[likely]]
							{
								details::copy_elems(master_chars + (cb - ndjson_text.data()), cb, clen);
							}
							cb += master_chars_rebase;
							ce += master_chars_rebase;
							sentinel_pad = static_cast<::std::size_t>((master_chars + ndjson_text.size()) - ce) + 68u;
							c_opts.flags |= read_flag::borrow_strings;
						}
						else
						{
							sentinel_pad = static_cast<::std::size_t>(full_end - ce) + extra_input_pad_elems;
						}
						::std::size_t item_cnt{};
						errc const ec{details::read_multi_chunk_rfc8259_flat<details::chunk_read_mode::ndjson, true>(
							cb, ce, slab.doc, c_opts, c_opts.max_depth, sentinel_pad,
							__builtin_addressof(recs), item_cnt)};
						if (ec != errc::ok) [[unlikely]]
						{
							unsigned expected{0u};
							(void)first_err.compare_exchange_strong(
								expected, static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
						slab.tape_ptr = slab.doc.vals_data();
						if (!caller_borrow && !slab.doc.arena().empty() && !slab.doc.arena().ensure_simd_tail_pad32()) [[unlikely]]
						{
							all_chunks_padded.store(false, ::std::memory_order_relaxed);
						}
						continue;
					}
				}

				// Extended syntax (JSONC/JSON5/lazy_subtree/non-1B char_type) fallback:
				char_type const *p{byte_chunks[c].b};
				char_type const *cend{byte_chunks[c].e};
				if (!caller_borrow && clen != 0u)
				{
					auto *owned{slab.arena.template allocate_chars<char_type>(clen + 68u)};
					if (owned == nullptr) [[unlikely]]
					{
						first_err.store(static_cast<unsigned>(errc::memory_allocation), ::std::memory_order_relaxed);
						return;
					}
					details::copy_elems(owned, p, clen);
					__builtin_memset(owned + clen, 0, 68u * sizeof(char_type));
					p = owned;
					cend = owned + clen;
				}
				char_type const *const backing_beg{p};
				char_type const *const backing_end{cend};
				read_options line_opts{c_opts};
				line_opts.flags |= read_flag::borrow_strings;

				::std::size_t tape_cap{(clen >> 1u) + 32u};
				if (!slab.doc.reserve_vals(tape_cap)) [[unlikely]]
				{
					first_err.store(static_cast<unsigned>(errc::memory_allocation), ::std::memory_order_relaxed);
					return;
				}
				::std::size_t tape_off{};
				while (p != cend)
				{
					if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
					{
						return;
					}
					char_type const *const nl{details::find_next_newline(p, cend)};
					char_type const *const ws_trim{details::simd::skip_whitespace(p, nl)};
					if (ws_trim != nl)
					{
						::std::size_t const line_len{static_cast<::std::size_t>(nl - ws_trim)};
						if (tape_off + line_len + 16u > slab.doc.vals_capacity())
						{
							slab.doc.set_counts(tape_off, 0u);
							tape_cap = (slab.doc.vals_capacity() << 1u) + line_len + 32u;
							if (!slab.doc.reserve_vals(tape_cap)) [[unlikely]]
							{
								first_err.store(static_cast<unsigned>(errc::memory_allocation), ::std::memory_order_relaxed);
								return;
							}
						}
						val_t *tape_raw{slab.doc.vals_data_mut()};
						ext_scratch.bind_external_vals_window(tape_raw + tape_off, slab.doc.vals_capacity() - tape_off);
						char_type const *consumed{};
						::std::size_t err_pos{};
						::std::size_t const tail_rem{
							!caller_borrow
								? (static_cast<::std::size_t>(cend - nl) + 68u)
								: (static_cast<::std::size_t>(full_end - nl) + extra_input_pad_elems)};
						::std::size_t const sentinel_pad{(!caller_borrow || nl < full_end) ? tail_rem : extra_input_pad_elems};
						errc const ec{details::dispatch_read_doc_contiguous(
							ws_trim, nl, ext_scratch, line_opts, consumed, err_pos, tail_rem, sentinel_pad)};
						if (ec != errc::ok) [[unlikely]]
						{
							unsigned expected{0u};
							(void)first_err.compare_exchange_strong(
								expected, static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
						line_opts.flags &= (~read_flag::allow_bom);
						::std::size_t const cnt{ext_scratch.val_count()};
						if (ext_scratch.vals_data_mut() != tape_raw + tape_off) [[unlikely]]
						{
							details::copy_elems(tape_raw + tape_off, ext_scratch.vals_data_mut(), cnt);
						}
						if (!ext_scratch.arena().empty()) [[unlikely]]
						{
							if (!details::relocate_nonborrowed_val_refs(
									tape_raw, tape_off, tape_off + cnt, backing_beg, backing_end, slab.arena)) [[unlikely]]
							{
								first_err.store(static_cast<unsigned>(errc::memory_allocation), ::std::memory_order_relaxed);
								return;
							}
						}
						recs.push_back({tape_off, cnt, ext_scratch.read_size(), ext_scratch.write_extra(), ext_scratch.max_depth()});
						tape_off += cnt;
					}
					p = (nl == cend) ? cend : (nl + 1);
				}
				ext_scratch.bind_external_vals_window(nullptr, 0u);
				slab.doc.set_counts(tape_off, clen);
				slab.tape_ptr = slab.doc.vals_data();
				if (!caller_borrow && !slab.arena.empty() && !slab.arena.ensure_simd_tail_pad32()) [[unlikely]]
				{
					all_chunks_padded.store(false, ::std::memory_order_relaxed);
				}
			}
		});

	unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
	if (err_u != 0u) [[unlikely]]
	{
		out_batch.clear();
		throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
	}

	::std::size_t rec_offs[65];
	rec_offs[0] = 0u;
	for (::std::size_t c{}; c != num_chunks; ++c)
	{
		rec_offs[c + 1u] = rec_offs[c] + chunk_recs[c].size();
	}
	::std::size_t const total_recs{rec_offs[num_chunks]};
	auto &roots{out_batch.roots_mut()};
	auto &metas{out_batch.metas_mut()};
	if (total_recs == 0u)
	{
		roots.clear();
		metas.clear();
		out_batch.set_pad32_state(false, nullptr, nullptr);
		return;
	}
	roots.resize(total_recs);
	metas.resize(total_recs);

	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_chunks, 1u},
		[&](::std::size_t bc, ::std::size_t ec_idx, ::std::size_t) noexcept {
			for (::std::size_t c{bc}; c != ec_idx; ++c)
			{
				val_t const *const tape_base{slabs[c].tape_ptr};
				auto const &recs{chunk_recs[c]};
				::std::size_t const base{rec_offs[c]};
				::std::size_t const n{recs.size()};
				for (::std::size_t j{}; j != n; ++j)
				{
					auto const &ri{recs[j]};
					roots[base + j] = tape_base + ri.tape_off;
					metas[base + j] = meta_t{ri.val_count, ri.read_bytes, ri.write_extra, ri.max_depth};
				}
			}
		});

	if (caller_borrow && extra_input_pad_elems >= 32u && !ndjson_text.empty())
	{
		out_batch.set_pad32_state(false, ndjson_text.data(), full_end);
		out_batch.upgrade_borrowed_pad32(ndjson_text.data(), full_end);
	}
	else
	{
		char_type const *const lim32{
			(caller_borrow && ndjson_text.size() >= 32u) ? (full_end - 32u) : nullptr};
		out_batch.set_pad32_state(
			all_chunks_padded.load(::std::memory_order_relaxed),
			lim32 != nullptr ? ndjson_text.data() : nullptr, lim32);
	}
}

/// @brief Zero-contention slab-batched multi-threaded NDJSON parser (`<= 64` L3-resident chunk slabs across all threads!).
template <typename Config = default_config, typename Pool>
[[nodiscard]] inline basic_ndjson_batch<Config>
parallel_parse_ndjson_batch(
	Pool &pool,
	::std::basic_string_view<typename Config::char_type> ndjson_text,
	read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	basic_ndjson_batch<Config> out_batch{};
	parallel_parse_ndjson_batch<Config>(pool, ndjson_text, out_batch, opts);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(out_batch);
}

/// @brief Multi-threaded NDJSON serializer using `fast_io::parallel::work_stealing_pool`!
///        Uses a single pre-allocated scratch slab (`0` worker `malloc` contention!), Block-0 direct in-place emission,
///        and `AllowTailOverstore = true` (`100%` `+32B` SIMD & inline Dragonbox even on `<= 24`-node records!).
template <typename Config = default_config, typename Pool>
[[nodiscard]] inline ::fast_io::containers::basic_string<typename Config::char_type, typename Config::allocator_type>
parallel_write_ndjson(
	Pool &pool,
	basic_doc<Config> const *docs,
	::std::size_t count,
	write_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using alloc_t = typename Config::allocator_type;
	using str_t = ::fast_io::containers::basic_string<char_type, alloc_t>;

	opts.flags |= write_flag::newline_at_end;
	if (count == 0u)
	{
		return {};
	}
	constexpr ::std::size_t max_blocks{32u};
	::std::size_t const block_docs{count <= max_blocks ? 1u : ((count + max_blocks - 1u) / max_blocks)};
	::std::size_t const num_blocks{(count + block_docs - 1u) / block_docs};

	::std::size_t scratch_offs[max_blocks + 1u]{};
	::std::size_t total_bound{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		::std::size_t const doc_beg{b * block_docs};
		::std::size_t const doc_end{(doc_beg + block_docs < count) ? (doc_beg + block_docs) : count};
		::std::size_t bnd{};
		for (::std::size_t i{doc_beg}; i != doc_end; ++i)
		{
			if (!docs[i].has_root()) [[unlikely]]
			{
				throw_yyjson_error(errc::empty_content);
			}
			bnd = ::fast_io::details::intrinsics::add_or_overflow_die(
				bnd, details::compute_imut_doc_write_bound(docs[i], opts));
		}
		total_bound = ::fast_io::details::intrinsics::add_or_overflow_die(total_bound, bnd);
		if (b != 0u)
		{
			scratch_offs[b + 1u] = ::fast_io::details::intrinsics::add_or_overflow_die(scratch_offs[b], bnd);
		}
	}

	str_t result{};
	strlike_reserve(::fast_io::io_strlike_type<char_type, str_t>, result, total_bound);
	char_type *const out_base{strlike_begin(::fast_io::io_strlike_type<char_type, str_t>, result)};

	if (num_blocks == 1u)
	{
		char_type *cur_out{out_base};
		for (::std::size_t i{}; i != count; ++i)
		{
			errc ec{errc::ok};
			cur_out = details::write_imut_doc_to_ptr<Config, true>(cur_out, docs[i], opts, ec);
			if (ec != errc::ok) [[unlikely]]
			{
				throw_yyjson_error(ec);
			}
		}
		strlike_set_curr(::fast_io::io_strlike_type<char_type, str_t>, result, cur_out);
		return FAST_IO_YYJSON_HC_MOVE_RETURN(result);
	}

	::fast_io::details::local_operator_new_array_ptr<char_type> scratch(scratch_offs[num_blocks]);
	char_type *const scratch_base{scratch.ptr};
	::std::size_t exact_lens[max_blocks]{};
	::std::atomic<unsigned> first_err{0u};

	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_blocks, 1u},
		[&](::std::size_t begin_b, ::std::size_t end_b, ::std::size_t) noexcept {
			for (::std::size_t b{begin_b}; b != end_b; ++b)
			{
				if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
				{
					return;
				}
				::std::size_t const doc_beg{b * block_docs};
				::std::size_t const doc_end{(doc_beg + block_docs < count) ? (doc_beg + block_docs) : count};
				char_type *const dst_start{(b == 0u) ? out_base : (scratch_base + scratch_offs[b])};
				char_type *cur_out{dst_start};
				for (::std::size_t i{doc_beg}; i != doc_end; ++i)
				{
					errc ec{errc::ok};
					cur_out = details::write_imut_doc_to_ptr<Config, true>(cur_out, docs[i], opts, ec);
					if (ec != errc::ok) [[unlikely]]
					{
						first_err.store(static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
						return;
					}
				}
				exact_lens[b] = static_cast<::std::size_t>(cur_out - dst_start);
			}
		});

	unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
	if (err_u != 0u) [[unlikely]]
	{
		throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
	}

	::std::size_t out_offs[max_blocks + 1u]{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		out_offs[b + 1u] = out_offs[b] + exact_lens[b];
	}
	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{1u, num_blocks, 1u},
		[&](::std::size_t begin_b, ::std::size_t end_b, ::std::size_t) noexcept {
			for (::std::size_t b{begin_b}; b != end_b; ++b)
			{
				if (exact_lens[b] != 0u)
				{
					details::copy_elems(out_base + out_offs[b], scratch_base + scratch_offs[b], exact_lens[b]);
				}
			}
		});
	strlike_set_curr(::fast_io::io_strlike_type<char_type, str_t>, result, out_base + out_offs[num_blocks]);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(result);
}

namespace details
{
template <typename Config>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::size_t
compute_ndjson_batch_record_bound(
	basic_ndjson_batch<Config> const &batch,
	::std::size_t idx,
	write_options const &opts,
	bool fast_o1_bound,
	bool trail_comma,
	bool pretty,
	::std::size_t lead,
	::std::size_t indent_w) noexcept
{
	auto const &m{batch.meta(idx)};
	if (fast_o1_bound && m.read_bytes != 0u) [[likely]]
	{
		::std::size_t bnd{lead + 96u + m.read_bytes + m.write_extra + (trail_comma ? m.val_count : 0u)};
		if (pretty)
		{
			::std::size_t const md{m.max_depth != 0u ? m.max_depth : 64u};
			bnd += m.val_count * (2u * (3u + lead + md * indent_w) + 2u);
		}
		return bnd;
	}
	return compute_imut_write_bound(batch[idx], opts);
}

template <typename Config>
[[nodiscard]] inline ::std::size_t
compute_ndjson_batch_total_bound(basic_ndjson_batch<Config> const &batch, write_options opts) noexcept
{
	::std::size_t const count{batch.size()};
	if (count == 0u)
	{
		return 0u;
	}
	opts.flags |= write_flag::newline_at_end;
	write_flag const flg{opts.effective_flags()};
	bool const esc_all{has_write_flag(flg, write_flag::escape_unicode | write_flag::escape_slashes)};
	bool const fast_o1_bound{!esc_all && extract_write_fp_fixed_prec(flg) == 0u};
	bool const trail_comma{has_write_flag(flg, write_flag::trailing_commas)};
	bool const pretty{opts.is_pretty()};
	::std::size_t const lead{opts.leading_spaces};
	::std::size_t const indent_w{opts.effective_indent_width()};
	::std::size_t total{};
	for (::std::size_t i{}; i != count; ++i)
	{
		total = ::fast_io::details::intrinsics::add_or_overflow_die(
			total, compute_ndjson_batch_record_bound(batch, i, opts, fast_o1_bound, trail_comma, pretty, lead, indent_w));
	}
	return total;
}

template <typename Config, bool AllowTailOverstore>
[[nodiscard]] inline typename Config::char_type *
emit_ndjson_batch_to_ptr(
	typename Config::char_type *dst,
	basic_ndjson_batch<Config> const &batch,
	write_options opts,
	errc &err_out) noexcept
{
	using char_type = typename Config::char_type;
	err_out = errc::ok;
	::std::size_t const count{batch.size()};
	if (count == 0u)
	{
		return dst;
	}
	opts.flags |= write_flag::newline_at_end;
	bool const all_pad32{batch.strings_padded32()};
	char_type const *const b_beg{batch.borrow_pad32_begin()};
	char_type const *const b_lim{batch.borrow_pad32_limit()};
	char_type *cur{dst};
	if (all_pad32)
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			cur = write_imut_val_to_ptr_core<true, true, Config, AllowTailOverstore>(cur, batch[i], opts, err_out);
			if (err_out != errc::ok) [[unlikely]]
			{
				return cur;
			}
		}
	}
	else
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			cur = write_imut_val_to_ptr_core<true, false, Config, AllowTailOverstore>(cur, batch[i], opts, err_out, b_beg, b_lim);
			if (err_out != errc::ok) [[unlikely]]
			{
				return cur;
			}
		}
	}
	return cur;
}
} // namespace details

template <typename Config>
inline constexpr yyjson_out_manip_t<basic_ndjson_batch<Config>> print_alias_define(
	::fast_io::io_alias_t, basic_ndjson_batch<Config> const &b) noexcept
{
	write_options opts{};
	opts.version = spec::ndjson;
	opts.flags = write_flag::newline_at_end;
	return {__builtin_addressof(b), opts};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::true_type print_put_area_preferred(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_ndjson_batch<Config>>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr ::std::size_t print_reserve_size(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_ndjson_batch<Config>>>,
	yyjson_out_manip_t<basic_ndjson_batch<Config>> m) noexcept
{
	return details::compute_ndjson_batch_total_bound(*m.ptr, m.opts) + 32u;
}

template <::std::integral char_type, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr char_type *print_reserve_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_ndjson_batch<Config>>>,
	char_type *iter,
	yyjson_out_manip_t<basic_ndjson_batch<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	FAST_IO_IF_CONSTEVAL
	{
		errc ec{errc::ok};
		char_type *const end{details::emit_ndjson_batch_to_ptr<Config, false>(iter, *m.ptr, m.opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(ec);
		}
		return end;
	}
	errc ec{errc::ok};
	char_type *const end{details::emit_ndjson_batch_to_ptr<Config, true>(iter, *m.ptr, m.opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		details::raise_yyjson_print_reserve_error(ec);
	}
	return end;
}

template <::std::integral char_type, typename Output, typename Config>
	requires(::std::same_as<char_type, typename Config::char_type>)
inline constexpr void print_define(
	::fast_io::io_reserve_type_t<char_type, yyjson_out_manip_t<basic_ndjson_batch<Config>>>,
	Output &outstm,
	yyjson_out_manip_t<basic_ndjson_batch<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	using clean_out = ::std::remove_cvref_t<Output>;
	auto const &batch{*m.ptr};
	::std::size_t const count{batch.size()};
	if (count == 0u)
	{
		return;
	}
	write_options opts{m.opts};
	opts.flags |= write_flag::newline_at_end;
	write_flag const flg{opts.effective_flags()};
	bool const esc_all{has_write_flag(flg, write_flag::escape_unicode | write_flag::escape_slashes)};
	bool const fast_o1_bound{!esc_all && extract_write_fp_fixed_prec(flg) == 0u};
	bool const trail_comma{has_write_flag(flg, write_flag::trailing_commas)};
	bool const pretty{opts.is_pretty()};
	::std::size_t const lead{opts.leading_spaces};
	::std::size_t const indent_w{opts.effective_indent_width()};
	bool const all_pad32{batch.strings_padded32()};
	char_type const *const b_beg{batch.borrow_pad32_begin()};
	char_type const *const b_lim{batch.borrow_pad32_limit()};

	if constexpr (details::is_bounded_region_sink_ref_v<clean_out>)
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			if (outstm.ptr->overflowed) [[unlikely]]
			{
				return;
			}
			::std::size_t const rec_bound{
				details::compute_ndjson_batch_record_bound(batch, i, opts, fast_o1_bound, trail_comma, pretty, lead, indent_w)};
			char_type *const bcurr{obuffer_curr(outstm)};
			char_type *const bend{obuffer_end(outstm)};
			::std::size_t const avail{
				(bcurr != nullptr && bend != nullptr && bend >= bcurr)
					? static_cast<::std::size_t>(bend - bcurr)
					: 0u};
			if (avail >= rec_bound) [[likely]]
			{
				errc ec{errc::ok};
				char_type *const end{
					all_pad32
						? details::write_imut_val_to_ptr_core<true, true, Config, false>(bcurr, batch[i], opts, ec)
						: details::write_imut_val_to_ptr_core<true, false, Config, false>(bcurr, batch[i], opts, ec, b_beg, b_lim)};
				if (ec != errc::ok) [[unlikely]]
				{
					details::raise_yyjson_print_reserve_error(ec);
				}
				obuffer_set_curr(outstm, end);
				continue;
			}
			if constexpr (sizeof(char_type) == 1u)
			{
				if (details::can_use_fast_stream_imut_val(batch[i], opts)) [[likely]]
				{
					errc ec{errc::ok};
					bool ovf{};
					::std::size_t const written{
						details::write_imut_val_to_tight_buffer_fast<true>(
							bcurr, avail, batch[i], all_pad32, b_beg, b_lim, opts, ec, ovf)};
					if (ec != errc::ok) [[unlikely]]
					{
						details::raise_yyjson_print_reserve_error(ec);
					}
					if (bcurr != nullptr)
					{
						obuffer_set_curr(outstm, bcurr + written);
					}
					if (ovf) [[unlikely]]
					{
						outstm.ptr->overflowed = true;
						return;
					}
					continue;
				}
			}
			details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> tmp(rec_bound + 32u);
			if (tmp.ptr == nullptr) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(errc::memory_allocation);
			}
			errc ec{errc::ok};
			char_type *const end{
				all_pad32
					? details::write_imut_val_to_ptr_core<true, true, Config, true>(tmp.ptr, batch[i], opts, ec)
					: details::write_imut_val_to_ptr_core<true, false, Config, true>(tmp.ptr, batch[i], opts, ec, b_beg, b_lim)};
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
		}
		return;
	}
	else if constexpr (::fast_io::operations::decay::defines::has_obuffer_basic_operations<clean_out> &&
					   ::fast_io::operations::decay::defines::has_output_or_io_stream_buffer_flush_define<clean_out>)
	{
		constexpr bool allow_put_overstore{
			details::is_owned_scratch_obuffer_v<clean_out> ||
			requires(clean_out &o) { obuffer_minimum_size_flush_prepare_define(o); }};

		for (::std::size_t i{}; i != count; ++i)
		{
			::std::size_t const rec_bound{
				details::compute_ndjson_batch_record_bound(batch, i, opts, fast_o1_bound, trail_comma, pretty, lead, indent_w)};
			char_type *bcurr{obuffer_curr(outstm)};
			char_type *bend{obuffer_end(outstm)};
			if (bcurr != nullptr && bend != nullptr && bend >= bcurr &&
				static_cast<::std::size_t>(bend - bcurr) >= rec_bound) [[likely]]
			{
				errc ec{errc::ok};
				char_type *const end{
					all_pad32
						? details::write_imut_val_to_ptr_core<true, true, Config, allow_put_overstore>(bcurr, batch[i], opts, ec)
						: details::write_imut_val_to_ptr_core<true, false, Config, allow_put_overstore>(bcurr, batch[i], opts, ec, b_beg, b_lim)};
				if (ec != errc::ok) [[unlikely]]
				{
					details::raise_yyjson_print_reserve_error(ec);
				}
				obuffer_set_curr(outstm, end);
				continue;
			}
			if constexpr (requires(clean_out &o) { obuffer_minimum_size_flush_prepare_define(o); })
			{
				if (rec_bound <= (131072u / sizeof(char_type)))
				{
					obuffer_minimum_size_flush_prepare_define(outstm);
					bcurr = obuffer_curr(outstm);
					bend = obuffer_end(outstm);
					if (bcurr != nullptr && bend != nullptr && bend >= bcurr &&
						static_cast<::std::size_t>(bend - bcurr) >= rec_bound) [[likely]]
					{
						errc ec{errc::ok};
						char_type *const end{
							all_pad32
								? details::write_imut_val_to_ptr_core<true, true, Config, true>(bcurr, batch[i], opts, ec)
								: details::write_imut_val_to_ptr_core<true, false, Config, true>(bcurr, batch[i], opts, ec, b_beg, b_lim)};
						if (ec != errc::ok) [[unlikely]]
						{
							details::raise_yyjson_print_reserve_error(ec);
						}
						obuffer_set_curr(outstm, end);
						continue;
					}
				}
			}
			if constexpr (sizeof(char_type) == 1u)
			{
				if (details::can_use_fast_stream_imut_val(batch[i], opts)) [[likely]]
				{
					details::stream_imut_val_direct_into_obuffer(outstm, batch[i], all_pad32, b_beg, b_lim, opts);
					continue;
				}
			}
			details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> tmp(rec_bound + 32u);
			if (tmp.ptr == nullptr) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(errc::memory_allocation);
			}
			errc ec{errc::ok};
			char_type *const end{
				all_pad32
					? details::write_imut_val_to_ptr_core<true, true, Config, true>(tmp.ptr, batch[i], opts, ec)
					: details::write_imut_val_to_ptr_core<true, false, Config, true>(tmp.ptr, batch[i], opts, ec, b_beg, b_lim)};
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
		}
		return;
	}
	else
	{
		::std::size_t const total_bound{details::compute_ndjson_batch_total_bound(batch, opts)};
		if constexpr (::fast_io::operations::decay::defines::has_obuffer_basic_operations<clean_out>)
		{
			char_type *const bcurr{obuffer_curr(outstm)};
			char_type *const bend{obuffer_end(outstm)};
			if (bcurr != nullptr && bend != nullptr && bend >= bcurr &&
				static_cast<::std::size_t>(bend - bcurr) >= total_bound) [[likely]]
			{
				errc ec{errc::ok};
				char_type *const end{details::emit_ndjson_batch_to_ptr<Config, details::is_owned_scratch_obuffer_v<clean_out>>(
					bcurr, batch, opts, ec)};
				if (ec != errc::ok) [[unlikely]]
				{
					details::raise_yyjson_print_reserve_error(ec);
				}
				obuffer_set_curr(outstm, end);
				return;
			}
		}
		constexpr ::std::size_t stack_elems{(16384u / sizeof(char_type)) != 0u ? (16384u / sizeof(char_type)) : 64u};
		if (total_bound <= stack_elems)
		{
			char_type stack_buf[stack_elems + 32u];
			errc ec{errc::ok};
			char_type *const end{details::emit_ndjson_batch_to_ptr<Config, true>(stack_buf, batch, opts, ec)};
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, stack_buf, end);
			return;
		}
		if (total_bound <= (16777216u / sizeof(char_type)))
		{
			details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> tmp(total_bound + 32u);
			if (tmp.ptr == nullptr) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(errc::memory_allocation);
			}
			errc ec{errc::ok};
			char_type *const end{details::emit_ndjson_batch_to_ptr<Config, true>(tmp.ptr, batch, opts, ec)};
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, tmp.ptr, end);
			return;
		}
		constexpr ::std::size_t win_cap{(2097152u / sizeof(char_type)) != 0u ? (2097152u / sizeof(char_type)) : 4096u};
		details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> win(win_cap + 32u);
		if (win.ptr == nullptr) [[unlikely]]
		{
			details::raise_yyjson_print_reserve_error(errc::memory_allocation);
		}
		char_type *cur{win.ptr};
		char_type *const win_lim{win.ptr + win_cap};
		for (::std::size_t i{}; i != count; ++i)
		{
			::std::size_t const rec_bound{
				details::compute_ndjson_batch_record_bound(batch, i, opts, fast_o1_bound, trail_comma, pretty, lead, indent_w)};
			if (static_cast<::std::size_t>(win_lim - cur) < rec_bound)
			{
				if (cur != win.ptr)
				{
					::fast_io::operations::decay::write_all_decay_dispatch(outstm, win.ptr, cur);
					cur = win.ptr;
				}
				if (rec_bound > win_cap) [[unlikely]]
				{
					details::typed_scratch_buffer_guard<typename Config::allocator_type, char_type> big(rec_bound + 32u);
					if (big.ptr == nullptr) [[unlikely]]
					{
						details::raise_yyjson_print_reserve_error(errc::memory_allocation);
					}
					errc ec{errc::ok};
					char_type *const end{
						all_pad32
							? details::write_imut_val_to_ptr_core<true, true, Config, true>(big.ptr, batch[i], opts, ec)
							: details::write_imut_val_to_ptr_core<true, false, Config, true>(big.ptr, batch[i], opts, ec, b_beg, b_lim)};
					if (ec != errc::ok) [[unlikely]]
					{
						details::raise_yyjson_print_reserve_error(ec);
					}
					::fast_io::operations::decay::write_all_decay_dispatch(outstm, big.ptr, end);
					continue;
				}
			}
			errc ec{errc::ok};
			cur = all_pad32
					  ? details::write_imut_val_to_ptr_core<true, true, Config, true>(cur, batch[i], opts, ec)
					  : details::write_imut_val_to_ptr_core<true, false, Config, true>(cur, batch[i], opts, ec, b_beg, b_lim);
			if (ec != errc::ok) [[unlikely]]
			{
				details::raise_yyjson_print_reserve_error(ec);
			}
		}
		if (cur != win.ptr)
		{
			::fast_io::operations::decay::write_all_decay_dispatch(outstm, win.ptr, cur);
		}
	}
}

/// @brief Multi-threaded NDJSON serializer overload for `basic_ndjson_batch<Config>` using `+32B` SIMD padded string fast path!
template <typename Config = default_config, typename Pool>
[[nodiscard]] inline ::fast_io::containers::basic_string<typename Config::char_type, typename Config::allocator_type>
parallel_write_ndjson(
	Pool &pool,
	basic_ndjson_batch<Config> const &batch,
	write_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using alloc_t = typename Config::allocator_type;
	using str_t = ::fast_io::containers::basic_string<char_type, alloc_t>;

	::std::size_t const count{batch.size()};
	opts.flags |= write_flag::newline_at_end;
	if (count == 0u)
	{
		return {};
	}
	constexpr ::std::size_t max_blocks{32u};
	::std::size_t const block_docs{count <= max_blocks ? 1u : ((count + max_blocks - 1u) / max_blocks)};
	::std::size_t const num_blocks{(count + block_docs - 1u) / block_docs};

	write_flag const flg{opts.effective_flags()};
	bool const esc_all{has_write_flag(flg, write_flag::escape_unicode | write_flag::escape_slashes)};
	bool const fast_o1_bound{!esc_all && extract_write_fp_fixed_prec(flg) == 0u};
	bool const trail_comma{has_write_flag(flg, write_flag::trailing_commas)};
	bool const pretty{opts.is_pretty()};
	::std::size_t const lead{opts.leading_spaces};
	::std::size_t const indent_w{opts.effective_indent_width()};
	bool const all_pad32{batch.strings_padded32()};
	char_type const *const b_beg{batch.borrow_pad32_begin()};
	char_type const *const b_lim{batch.borrow_pad32_limit()};

	::std::size_t scratch_offs[max_blocks + 1u]{};
	::std::size_t total_bound{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		::std::size_t const doc_beg{b * block_docs};
		::std::size_t const doc_end{(doc_beg + block_docs < count) ? (doc_beg + block_docs) : count};
		::std::size_t bnd{};
		for (::std::size_t i{doc_beg}; i != doc_end; ++i)
		{
			bnd = ::fast_io::details::intrinsics::add_or_overflow_die(
				bnd, details::compute_ndjson_batch_record_bound(
						 batch, i, opts, fast_o1_bound, trail_comma, pretty, lead, indent_w));
		}
		total_bound = ::fast_io::details::intrinsics::add_or_overflow_die(total_bound, bnd);
		if (b != 0u)
		{
			scratch_offs[b + 1u] = ::fast_io::details::intrinsics::add_or_overflow_die(scratch_offs[b], bnd);
		}
	}

	str_t result{};
	strlike_reserve(::fast_io::io_strlike_type<char_type, str_t>, result, total_bound);
	char_type *const out_base{strlike_begin(::fast_io::io_strlike_type<char_type, str_t>, result)};

	if (num_blocks == 1u)
	{
		char_type *cur_out{out_base};
		for (::std::size_t i{}; i != count; ++i)
		{
			errc ec{errc::ok};
			cur_out = all_pad32
						  ? details::write_imut_val_to_ptr_core<true, true, Config, true>(cur_out, batch[i], opts, ec)
						  : details::write_imut_val_to_ptr_core<true, false, Config, true>(cur_out, batch[i], opts, ec, b_beg, b_lim);
			if (ec != errc::ok) [[unlikely]]
			{
				throw_yyjson_error(ec);
			}
		}
		strlike_set_curr(::fast_io::io_strlike_type<char_type, str_t>, result, cur_out);
		return FAST_IO_YYJSON_HC_MOVE_RETURN(result);
	}

	::fast_io::details::local_operator_new_array_ptr<char_type> scratch(scratch_offs[num_blocks]);
	char_type *const scratch_base{scratch.ptr};
	::std::size_t exact_lens[max_blocks]{};
	::std::atomic<unsigned> first_err{0u};

	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_blocks, 1u},
		[&](::std::size_t begin_b, ::std::size_t end_b, ::std::size_t) noexcept {
			for (::std::size_t b{begin_b}; b != end_b; ++b)
			{
				if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
				{
					return;
				}
				::std::size_t const doc_beg{b * block_docs};
				::std::size_t const doc_end{(doc_beg + block_docs < count) ? (doc_beg + block_docs) : count};
				char_type *const dst_start{(b == 0u) ? out_base : (scratch_base + scratch_offs[b])};
				char_type *cur_out{dst_start};
				if (all_pad32)
				{
					for (::std::size_t i{doc_beg}; i != doc_end; ++i)
					{
						errc ec{errc::ok};
						cur_out = details::write_imut_val_to_ptr_core<true, true, Config, true>(cur_out, batch[i], opts, ec);
						if (ec != errc::ok) [[unlikely]]
						{
							first_err.store(static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
					}
				}
				else
				{
					for (::std::size_t i{doc_beg}; i != doc_end; ++i)
					{
						errc ec{errc::ok};
						cur_out = details::write_imut_val_to_ptr_core<true, false, Config, true>(cur_out, batch[i], opts, ec, b_beg, b_lim);
						if (ec != errc::ok) [[unlikely]]
						{
							first_err.store(static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
					}
				}
				exact_lens[b] = static_cast<::std::size_t>(cur_out - dst_start);
			}
		});

	unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
	if (err_u != 0u) [[unlikely]]
	{
		throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
	}

	::std::size_t out_offs[max_blocks + 1u]{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		out_offs[b + 1u] = out_offs[b] + exact_lens[b];
	}
	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{1u, num_blocks, 1u},
		[&](::std::size_t begin_b, ::std::size_t end_b, ::std::size_t) noexcept {
			for (::std::size_t b{begin_b}; b != end_b; ++b)
			{
				if (exact_lens[b] != 0u)
				{
					details::copy_elems(out_base + out_offs[b], scratch_base + scratch_offs[b], exact_lens[b]);
				}
			}
		});
	strlike_set_curr(::fast_io::io_strlike_type<char_type, str_t>, result, out_base + out_offs[num_blocks]);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(result);
}

namespace details
{

template <::std::integral char_type>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline char_type const *
rfind_last_non_ws(char_type const *first, char_type const *last) noexcept
{
	while (last != first && simd::is_json_ws_byte(static_cast<unsigned char>(last[-1])))
	{
		--last;
	}
	return last;
}

template <::std::integral char_type>
struct comma_slice_span
{
	char_type const *b{};
	char_type const *e{};
};

/// @brief Parallel 64-Window Dual-State Speculative SIMD Structural Partitioner!
///        Partitions the interior `[body_beg, body_end)` of `[ ... ]` or `{ ... }` at depth-0 commas `,`
///        across up to 64 balanced slices in `< 25 us` for 6 MB (`0` single-threaded 32,768-element pre-scan!).
template <typename Pool, ::std::integral char_type>
	requires(sizeof(char_type) == 1u)
[[nodiscard]] inline ::std::size_t
parallel_partition_container_body_simd(
	Pool &pool,
	char_type const *const body_beg,
	char_type const *const body_end,
	comma_slice_span<char_type> *const out_slices,
	::std::size_t const max_slices,
	bool &balanced_ok_out) noexcept
{
	balanced_ok_out = true;
	::std::size_t const body_len{static_cast<::std::size_t>(body_end - body_beg)};
	if (body_len == 0u || max_slices == 0u)
	{
		return 0u;
	}
	::std::size_t num_win{body_len / 16384u};
	if (num_win < 4u)
	{
		num_win = 4u;
	}
	if (num_win > max_slices)
	{
		num_win = max_slices;
	}
	if (body_len < 4096u)
	{
		num_win = 1u;
	}

	char_type const *win_b[65];
	win_b[0] = body_beg;
	::std::size_t const step{body_len / num_win};
	::std::size_t actual_win{1u};
	for (::std::size_t w{1u}; w < num_win; ++w)
	{
		char_type const *p{body_beg + w * step};
		if (p <= win_b[actual_win - 1u])
		{
			continue;
		}
		while (p < body_end && p[-1] == static_cast<char_type>(u8'\\'))
		{
			++p;
		}
		if (p >= body_end)
		{
			break;
		}
		win_b[actual_win++] = p;
	}
	win_b[actual_win] = body_end;

	simd::structural_window_summary summaries[64];
	if (actual_win >= 4u && body_len >= 32768u)
	{
		::fast_io::operations::parallel_for(
			pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, actual_win, 1u},
			[&](::std::size_t bw, ::std::size_t ew, ::std::size_t) noexcept {
				for (::std::size_t w{bw}; w != ew; ++w)
				{
					summaries[w] = simd::summarize_structural_window_simd(win_b[w], win_b[w + 1u]);
				}
			});
	}
	else
	{
		for (::std::size_t w{}; w != actual_win; ++w)
		{
			summaries[w] = simd::summarize_structural_window_simd(win_b[w], win_b[w + 1u]);
		}
	}

	bool start_in_str[65]{};
	::std::int_least32_t start_depth[65]{};
	for (::std::size_t w{}; w != actual_win; ++w)
	{
		bool const s{start_in_str[w]};
		::std::int_least32_t const d{start_depth[w] + (s ? summaries[w].delta1 : summaries[w].delta0)};
		if (d < 0) [[unlikely]]
		{
			balanced_ok_out = false;
			return 0u;
		}
		start_depth[w + 1u] = d;
		start_in_str[w + 1u] = (s != (summaries[w].flip_in_str != 0u));
	}
	if (start_in_str[actual_win] || start_depth[actual_win] != 0) [[unlikely]]
	{
		balanced_ok_out = false;
		return 0u;
	}

	char_type const *commas[64]{};
	if (actual_win > 1u)
	{
		if (actual_win >= 8u && body_len >= 65536u)
		{
			::fast_io::operations::parallel_for(
				pool, ::fast_io::parallel::blocked_range<::std::size_t>{1u, actual_win, 1u},
				[&](::std::size_t bw, ::std::size_t ew, ::std::size_t) noexcept {
					for (::std::size_t w{bw}; w != ew; ++w)
					{
						::std::int_least32_t const min_d{
							start_depth[w] + (start_in_str[w] ? summaries[w].min_delta1 : summaries[w].min_delta0)};
						commas[w] = (min_d <= 0)
										? simd::snap_to_depth0_comma_simd(
											  win_b[w], win_b[w + 1u], start_in_str[w], start_depth[w])
										: nullptr;
					}
				});
		}
		else
		{
			for (::std::size_t w{1u}; w != actual_win; ++w)
			{
				::std::int_least32_t const min_d{
					start_depth[w] + (start_in_str[w] ? summaries[w].min_delta1 : summaries[w].min_delta0)};
				commas[w] = (min_d <= 0)
								? simd::snap_to_depth0_comma_simd(
									  win_b[w], win_b[w + 1u], start_in_str[w], start_depth[w])
								: nullptr;
			}
		}
	}

	::std::size_t n_slices{};
	char_type const *cur_b{body_beg};
	for (::std::size_t w{1u}; w != actual_win; ++w)
	{
		char_type const *const cm{commas[w]};
		if (cm != nullptr && cm >= cur_b && cm < body_end)
		{
			out_slices[n_slices++] = {cur_b, cm};
			cur_b = cm + 1;
		}
	}
	out_slices[n_slices++] = {cur_b, body_end};
	return n_slices;
}

/// @brief 1-Pass precomputed structural summary grid reused across all dominant-container descent levels (`0` redundant full-file scans!).
template <::std::integral char_type>
	requires(sizeof(char_type) == 1u)
struct precomputed_structural_grid
{
	char_type const *win_b[65]{};
	bool root_in_str[65]{};
	::std::int_least32_t root_depth[65]{};
	::std::int_least32_t win_low_depth[64]{};
	::std::size_t actual_win{};

	template <typename Pool>
	[[nodiscard]] inline bool init(
		Pool &pool, char_type const *const root_body_beg, char_type const *const root_body_end) noexcept
	{
		::std::size_t const body_len{static_cast<::std::size_t>(root_body_end - root_body_beg)};
		if (body_len == 0u)
		{
			return false;
		}
		::std::size_t num_win{body_len / 16384u};
		if (num_win < 4u)
		{
			num_win = 4u;
		}
		if (num_win > 64u)
		{
			num_win = 64u;
		}
		if (body_len < 4096u)
		{
			num_win = 1u;
		}

		win_b[0] = root_body_beg;
		::std::size_t const step{body_len / num_win};
		actual_win = 1u;
		for (::std::size_t w{1u}; w < num_win; ++w)
		{
			char_type const *p{root_body_beg + w * step};
			if (p <= win_b[actual_win - 1u])
			{
				continue;
			}
			while (p < root_body_end && p[-1] == static_cast<char_type>(u8'\\'))
			{
				++p;
			}
			if (p >= root_body_end)
			{
				break;
			}
			win_b[actual_win++] = p;
		}
		win_b[actual_win] = root_body_end;

		simd::structural_window_summary summaries[64];
		if (actual_win >= 4u && body_len >= 32768u)
		{
			::fast_io::operations::parallel_for(
				pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, actual_win, 1u},
				[&](::std::size_t bw, ::std::size_t ew, ::std::size_t) noexcept {
					for (::std::size_t w{bw}; w != ew; ++w)
					{
						summaries[w] = simd::summarize_structural_window_simd(win_b[w], win_b[w + 1u]);
					}
				});
		}
		else
		{
			for (::std::size_t w{}; w != actual_win; ++w)
			{
				summaries[w] = simd::summarize_structural_window_simd(win_b[w], win_b[w + 1u]);
			}
		}

		root_in_str[0] = false;
		root_depth[0] = 0;
		for (::std::size_t w{}; w != actual_win; ++w)
		{
			bool const s{root_in_str[w]};
			win_low_depth[w] = root_depth[w] + (s ? summaries[w].min_delta1 : summaries[w].min_delta0);
			::std::int_least32_t const d{root_depth[w] + (s ? summaries[w].delta1 : summaries[w].delta0)};
			if (d < 0) [[unlikely]]
			{
				return false;
			}
			root_depth[w + 1u] = d;
			root_in_str[w + 1u] = (s != (summaries[w].flip_in_str != 0u));
		}
		return !root_in_str[actual_win] && root_depth[actual_win] == 0;
	}

	template <typename Pool>
	[[nodiscard]] inline ::std::size_t extract_slices_at_depth(
		Pool &pool,
		char_type const *const body_beg,
		char_type const *const body_end,
		::std::size_t const outer_depth,
		comma_slice_span<char_type> *const out_slices,
		::std::size_t *const out_slice_start_win,
		::std::size_t &out_overlap_wins) const noexcept
	{
		if (body_beg >= body_end || actual_win == 0u)
		{
			out_overlap_wins = 0u;
			return 0u;
		}
		::std::size_t w_first{};
		while (w_first + 1u < actual_win && win_b[w_first + 1u] <= body_beg)
		{
			++w_first;
		}
		::std::size_t w_last{w_first + 1u};
		while (w_last < actual_win && win_b[w_last] < body_end)
		{
			++w_last;
		}
		out_overlap_wins = w_last - w_first;

		::std::int_least32_t const target_d{static_cast<::std::int_least32_t>(outer_depth)};
		char_type const *commas[64]{};
		::std::size_t need_scan_cnt{};
		for (::std::size_t w{w_first}; w != w_last; ++w)
		{
			char_type const *const seg_e{(win_b[w + 1u] < body_end) ? win_b[w + 1u] : body_end};
			bool const can_skip{(w > w_first) && (seg_e == win_b[w + 1u]) && (win_low_depth[w] > target_d)};
			if (!can_skip)
			{
				++need_scan_cnt;
			}
		}

		auto scan_one_win = [&](::std::size_t w) noexcept {
			char_type const *const seg_b{(w == w_first) ? body_beg : win_b[w]};
			char_type const *const seg_e{(win_b[w + 1u] < body_end) ? win_b[w + 1u] : body_end};
			if ((w > w_first) && (seg_e == win_b[w + 1u]) && (win_low_depth[w] > target_d))
			{
				commas[w] = nullptr;
				return;
			}
			bool const seg_in_str{(w == w_first) ? false : root_in_str[w]};
			::std::int_least32_t const seg_rel_d{(w == w_first) ? 0 : (root_depth[w] - target_d)};
			commas[w] = simd::snap_to_depth0_comma_simd(seg_b, seg_e, seg_in_str, seg_rel_d);
		};

		if (need_scan_cnt >= 6u && static_cast<::std::size_t>(body_end - body_beg) >= 65536u)
		{
			::fast_io::operations::parallel_for(
				pool, ::fast_io::parallel::blocked_range<::std::size_t>{w_first, w_last, 1u},
				[&](::std::size_t bw, ::std::size_t ew, ::std::size_t) noexcept {
					for (::std::size_t w{bw}; w != ew; ++w)
					{
						scan_one_win(w);
					}
				});
		}
		else
		{
			for (::std::size_t w{w_first}; w != w_last; ++w)
			{
				scan_one_win(w);
			}
		}

		::std::size_t n_slices{};
		char_type const *cur_b{body_beg};
		::std::size_t cur_start_w{w_first};
		for (::std::size_t w{w_first}; w != w_last; ++w)
		{
			char_type const *const cm{commas[w]};
			if (cm != nullptr && cm >= cur_b && cm < body_end)
			{
				out_slices[n_slices] = {cur_b, cm};
				out_slice_start_win[n_slices] = cur_start_w;
				++n_slices;
				cur_b = cm + 1;
				cur_start_w = w;
			}
		}
		out_slices[n_slices] = {cur_b, body_end};
		out_slice_start_win[n_slices] = cur_start_w;
		++n_slices;
		return n_slices;
	}
};

/// @brief Unified parallel RFC 8259 JSON document reader supporting BOTH top-level `[...]` / `{...}` AND nested
///        dominant-container documents (`twitter_feed.json`, `canada_geo.json`, `citm_catalog.json`)!
template <typename Config, typename Pool>
[[nodiscard]] inline basic_doc<Config>
parallel_parse_rfc8259_document(
	Pool &pool,
	::std::basic_string_view<typename Config::char_type> json_sv,
	read_options const &opts,
	::std::size_t const extra_input_pad_elems,
	bool const top_array_only) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using val_t = basic_val<Config>;
	using doc_t = basic_doc<Config>;
	using alloc_t = typename Config::allocator_type;

	read_flag const flg{opts.effective_flags()};
	constexpr read_flag unsupported_mask{
		read_flag::allow_trailing_commas | read_flag::allow_comments |
		read_flag::allow_inf_and_nan | read_flag::allow_ext_number |
		read_flag::allow_ext_escape | read_flag::allow_ext_whitespace |
		read_flag::allow_single_quoted_str | read_flag::allow_unquoted_key |
		read_flag::allow_unescaped_ctrl | read_flag::number_as_raw |
		read_flag::lazy_subtree | read_flag::stop_when_done};

	if constexpr (sizeof(char_type) != 1u)
	{
		return read<Config>(json_sv, opts);
	}
	else
	{
		if (json_sv.size() < 32768u || has_read_flag(flg, unsupported_mask))
		{
			return read<Config>(json_sv, opts);
		}

		char_type const *first{json_sv.data()};
		char_type const *const full_end{first + json_sv.size()};
		if (has_read_flag(flg, read_flag::allow_bom) && (full_end - first) >= 3 &&
			static_cast<unsigned char>(first[0]) == 0xEFu &&
			static_cast<unsigned char>(first[1]) == 0xBBu &&
			static_cast<unsigned char>(first[2]) == 0xBFu)
		{
			first += 3;
		}
		char_type const *ctn_open{simd::skip_whitespace(first, full_end)};
		if (ctn_open == full_end || (*ctn_open != static_cast<char_type>(u8'[') && *ctn_open != static_cast<char_type>(u8'{')))
		{
			return read<Config>(json_sv, opts);
		}
		if (top_array_only && *ctn_open != static_cast<char_type>(u8'['))
		{
			return read<Config>(json_sv, opts);
		}
		char_type const *const trailing_lim{rfind_last_non_ws(ctn_open, full_end)};
		char_type const root_expect_close{static_cast<char_type>(*ctn_open == static_cast<char_type>(u8'[') ? u8']' : u8'}')};
		if (trailing_lim <= ctn_open + 1 || trailing_lim[-1] != root_expect_close) [[unlikely]]
		{
			return read<Config>(json_sv, opts);
		}
		char_type const *ctn_close{trailing_lim - 1};
		if (opts.max_depth == 0u) [[unlikely]]
		{
			throw_yyjson_error(errc::depth_exceeded);
		}

		precomputed_structural_grid<char_type> grid{};
		if (!grid.init(pool, ctn_open + 1, ctn_close)) [[unlikely]]
		{
			return read<Config>(json_sv, opts);
		}

		// Partition `[ctn_open + 1, ctn_close)` using 1-pass `grid`, descending up to 8 levels with ZERO full-file re-scans!
		constexpr ::std::size_t max_descent{8u};
		::std::size_t outer_depth{};
		::std::size_t child_path[max_descent]{};
		comma_slice_span<char_type> slices[65];
		::std::size_t slice_start_win[65]{};
		::std::size_t overlap_wins{};
		::std::size_t num_slices{};

		for (;;)
		{
			char_type const *const body_ws{simd::skip_whitespace(ctn_open + 1, ctn_close)};
			if (body_ws == ctn_close)
			{
				return read<Config>(json_sv, opts);
			}
			num_slices = grid.extract_slices_at_depth(
				pool, ctn_open + 1, ctn_close, outer_depth, slices, slice_start_win, overlap_wins);
			if (num_slices == 0u) [[unlikely]]
			{
				return read<Config>(json_sv, opts);
			}

			if (!top_array_only && outer_depth < max_descent && (outer_depth + 1u) < opts.max_depth)
			{
				::std::size_t const cur_body_span{static_cast<::std::size_t>(ctn_close - (ctn_open + 1))};
				::std::size_t max_idx{};
				::std::size_t max_len{};
				for (::std::size_t s{}; s != num_slices; ++s)
				{
					::std::size_t const sl{static_cast<::std::size_t>(slices[s].e - slices[s].b)};
					if (sl > max_len)
					{
						max_len = sl;
						max_idx = s;
					}
				}
				// Descend when slices are coarse (`num_slices <= 8`) and one dominant child holds `> 50%` (or `< 4` slices):
				if (num_slices <= 8u && max_len >= 32768u && (num_slices < 4u || (max_len * 2u) > cur_body_span))
				{
					::std::size_t exact_child_idx{};
					char_type const *scan_p{ctn_open + 1};
					bool idx_ok{true};
					while (scan_p < slices[max_idx].b)
					{
						char_type const *cm{simd::snap_to_depth0_comma_simd(scan_p, slices[max_idx].b, false, 0)};
						if (cm == nullptr)
						{
							++exact_child_idx;
							break;
						}
						++exact_child_idx;
						scan_p = cm + 1;
						if (exact_child_idx > 256u)
						{
							idx_ok = false;
							break;
						}
					}
					// Verify `slices[max_idx]` has no interior depth-0 comma in $O(16\text{ KB})$!
					// Only `max_idx > 0` can have an uninspected tail `[slices[max_idx].b, min(e, win_b[w_prev + 1]))`!
					bool single_item_ok{idx_ok};
					if (single_item_ok && max_idx != 0u)
					{
						::std::size_t const w_prev{slice_start_win[max_idx]};
						char_type const *const w_end{grid.win_b[w_prev + 1u]};
						char_type const *const check_lim{(w_end < slices[max_idx].e) ? w_end : slices[max_idx].e};
						single_item_ok =
							(simd::snap_to_depth0_comma_simd(slices[max_idx].b, check_lim, false, 0) == nullptr);
					}
					if (single_item_ok)
					{
						char_type const *inner_p{simd::skip_whitespace(slices[max_idx].b, slices[max_idx].e)};
						if (*ctn_open == static_cast<char_type>(u8'{'))
						{
							if (inner_p != slices[max_idx].e && *inner_p == static_cast<char_type>(u8'"'))
							{
								char_type const *after_k{};
								::std::size_t klen{};
								auto const kst{simd::scan_string_rfc8259_fast<false, false>(
									inner_p + 1, slices[max_idx].e, static_cast<char_type *>(nullptr),
									!has_read_flag(flg, read_flag::allow_invalid_unicode), after_k, klen)};
								if (kst == simd::rfc8259_str_status::ok_noesc)
								{
									inner_p = simd::skip_whitespace(after_k, slices[max_idx].e);
									if (inner_p != slices[max_idx].e && *inner_p == static_cast<char_type>(u8':'))
									{
										inner_p = simd::skip_whitespace(inner_p + 1, slices[max_idx].e);
									}
									else
									{
										inner_p = slices[max_idx].e;
									}
								}
								else
								{
									inner_p = slices[max_idx].e;
								}
							}
							else
							{
								inner_p = slices[max_idx].e;
							}
						}
						if (inner_p != slices[max_idx].e &&
							(*inner_p == static_cast<char_type>(u8'[') || *inner_p == static_cast<char_type>(u8'{')))
						{
							char_type const *const inner_lim{rfind_last_non_ws(inner_p, slices[max_idx].e)};
							char_type const inner_exp{
								static_cast<char_type>(*inner_p == static_cast<char_type>(u8'[') ? u8']' : u8'}')};
							if (inner_lim > inner_p + 1 && inner_lim[-1] == inner_exp)
							{
								child_path[outer_depth++] = exact_child_idx;
								ctn_open = inner_p;
								ctn_close = inner_lim - 1;
								continue;
							}
						}
					}
				}
			}
			break;
		}

		if (overlap_wins < 16u && static_cast<::std::size_t>(ctn_close - (ctn_open + 1)) >= 65536u)
		{
			bool sub_ok{true};
			::std::size_t const fine_slices{
				parallel_partition_container_body_simd(pool, ctn_open + 1, ctn_close, slices, 64u, sub_ok)};
			if (!sub_ok || fine_slices == 0u) [[unlikely]]
			{
				return read<Config>(json_sv, opts);
			}
			num_slices = fine_slices;
		}

		if (num_slices < 2u)
		{
			return read<Config>(json_sv, opts);
		}

		bool const is_obj_split{*ctn_open == static_cast<char_type>(u8'{')};
		bool const caller_borrow{has_read_flag(flg, read_flag::borrow_strings)};
		doc_t merged{};
		ptrdiff_t rebase_delta{0};
		char_type *owned_copy{};
		if (!caller_borrow)
		{
			owned_copy = merged.arena().template allocate_chars<char_type>(json_sv.size() + 68u);
			if (owned_copy == nullptr) [[unlikely]]
			{
				throw_yyjson_error(errc::memory_allocation);
			}
			__builtin_memset(owned_copy + json_sv.size(), 0, 68u * sizeof(char_type));
			rebase_delta = owned_copy - json_sv.data();
		}

		read_options slice_opts{opts};
		slice_opts.version = spec::rfc8259;
		slice_opts.flags = (flg | read_flag::borrow_strings) & (~(read_flag::stop_when_done | read_flag::allow_bom));
		::std::size_t const inner_max_depth{opts.max_depth - outer_depth};

		struct slice_parse_state
		{
			doc_t doc{};
			::std::size_t items{};
		};
		::fast_io::containers::vector<slice_parse_state, alloc_t> states{};
		states.resize(num_slices);
		::std::size_t scratch_val_offs[66]{};
		for (::std::size_t s{}; s != num_slices; ++s)
		{
			::std::size_t const slen{static_cast<::std::size_t>(slices[s].e - slices[s].b)};
			scratch_val_offs[s + 1u] = scratch_val_offs[s] + (slen >> 2u) + 128u;
		}
		::fast_io::details::local_operator_new_array_ptr<val_t> scratch_vals(scratch_val_offs[num_slices]);
		val_t *const scratch_vals_base{scratch_vals.ptr};
		for (::std::size_t s{}; s != num_slices; ++s)
		{
			states[s].doc.bind_external_vals_window(
				scratch_vals_base + scratch_val_offs[s], scratch_val_offs[s + 1u] - scratch_val_offs[s]);
		}
		doc_t wrapper_doc{};
		::std::size_t const wrap_pre_len{
			(outer_depth != 0u) ? static_cast<::std::size_t>((ctn_open - json_sv.data()) + 1) : 0u};
		::std::size_t const wrap_suf_len{
			(outer_depth != 0u) ? static_cast<::std::size_t>(full_end - ctn_close) : 0u};
		::std::size_t const wrap_len{wrap_pre_len + wrap_suf_len};
		char_type *wbuf{};
		if (outer_depth != 0u)
		{
			wbuf = merged.arena().template allocate_chars<char_type>(wrap_len + 68u);
			if (wbuf == nullptr) [[unlikely]]
			{
				throw_yyjson_error(errc::memory_allocation);
			}
		}
		::std::atomic<unsigned> first_err{0u};
		::std::size_t const total_tasks{num_slices + (outer_depth != 0u ? 1u : 0u)};

		::fast_io::operations::parallel_for(
			pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, total_tasks, 1u},
			[&](::std::size_t bt, ::std::size_t et, ::std::size_t) noexcept {
				for (::std::size_t t{bt}; t != et; ++t)
				{
					if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
					{
						return;
					}
					if (t == num_slices)
					{
						// Parse outer wrapper (`json_sv[0..ctn_open] + json_sv[ctn_close..end]`, replacing inner body with `[]`/`{}`)!
						copy_elems(wbuf, json_sv.data(), wrap_pre_len);
						copy_elems(wbuf + wrap_pre_len, ctn_close, wrap_suf_len);
						__builtin_memset(wbuf + wrap_len, 0, 68u * sizeof(char_type));
						read_options wrap_opts{opts};
						wrap_opts.version = spec::rfc8259;
						wrap_opts.flags = (flg | read_flag::borrow_strings) & (~read_flag::stop_when_done);
						char_type const *w_consumed{};
						::std::size_t w_err_pos{};
						errc const wec{dispatch_read_doc_contiguous(
							wbuf, wbuf + wrap_len, wrapper_doc, wrap_opts, w_consumed, w_err_pos, 68u, 68u)};
						if (wec != errc::ok) [[unlikely]]
						{
							unsigned expected{0u};
							(void)first_err.compare_exchange_strong(
								expected, static_cast<unsigned>(static_cast<unsigned char>(wec)), ::std::memory_order_relaxed);
							return;
						}
						continue;
					}

					char_type const *sb{slices[t].b};
					char_type const *se{slices[t].e};
					if (!caller_borrow)
					{
						// Copy this worker's slice (plus trailing `,` separator) into `owned_copy` in parallel, warming L1/L2!
						::std::size_t const copy_len{
							static_cast<::std::size_t>(se - sb) + ((t + 1u < num_slices) ? 1u : 0u)};
						copy_elems(owned_copy + (sb - json_sv.data()), sb, copy_len);
						sb += rebase_delta;
						se += rebase_delta;
					}
					::std::size_t const sentinel_pad{
						!caller_borrow
							? (static_cast<::std::size_t>((owned_copy + json_sv.size()) - se) + 68u)
							: (static_cast<::std::size_t>(full_end - se) + extra_input_pad_elems)};
					auto &st{states[t]};
					errc const ec{
						is_obj_split
							? read_multi_chunk_rfc8259_flat<chunk_read_mode::object_slice, true>(
								  sb, se, st.doc, slice_opts, inner_max_depth, sentinel_pad, static_cast<void **>(nullptr), st.items)
							: read_multi_chunk_rfc8259_flat<chunk_read_mode::array_slice, true>(
								  sb, se, st.doc, slice_opts, inner_max_depth, sentinel_pad, static_cast<void **>(nullptr), st.items)};
					if (ec != errc::ok) [[unlikely]]
					{
						unsigned expected{0u};
						(void)first_err.compare_exchange_strong(
							expected, static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
						return;
					}
				}
			});

		unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
		if (err_u != 0u) [[unlikely]]
		{
			throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
		}

		::std::size_t slice_val_offs[66];
		slice_val_offs[0] = 0u;
		::std::size_t total_inner_items{};
		::std::size_t total_write_extra{};
		::std::size_t max_inner_seen_depth{1u};
		::std::size_t total_inner_ctns{};
		for (::std::size_t s{}; s != num_slices; ++s)
		{
			::std::size_t const sv_cnt{states[s].doc.val_count() - 1u}; // Slot 0 is dummy container header
			slice_val_offs[s + 1u] = slice_val_offs[s] + sv_cnt;
			total_inner_items += states[s].items;
			total_write_extra += states[s].doc.write_extra();
			if (states[s].doc.max_depth() > max_inner_seen_depth)
			{
				max_inner_seen_depth = states[s].doc.max_depth();
			}
			total_inner_ctns += (states[s].doc.ctn_count() - 1u);
			if (!states[s].doc.arena().empty())
			{
				merged.arena().adopt_dynamic_chunks(states[s].doc.arena());
			}
		}
		::std::size_t const inner_vals_count{slice_val_offs[num_slices]};

		::std::size_t placeholder_idx{0u};
		::std::size_t anc_indices[max_descent]{};
		if (outer_depth != 0u)
		{
			val_t const *const wvals{wrapper_doc.vals_data()};
			::std::size_t cur_idx{};
			bool path_valid{wrapper_doc.val_count() != 0u};
			for (::std::size_t d{}; d != outer_depth && path_valid; ++d)
			{
				anc_indices[d] = cur_idx;
				val_t const *const cp{wvals + cur_idx};
				if (!cp->is_ctn() || child_path[d] >= cp->raw_len()) [[unlikely]]
				{
					path_valid = false;
					break;
				}
				val_t const *p{cp + 1};
				if (cp->is_obj())
				{
					for (::std::size_t j{}; j != child_path[d]; ++j)
					{
						++p;
						p = p->unsafe_next();
					}
					++p;
				}
				else
				{
					for (::std::size_t j{}; j != child_path[d]; ++j)
					{
						p = p->unsafe_next();
					}
				}
				cur_idx = static_cast<::std::size_t>(p - wvals);
			}
			if (!path_valid || !wvals[cur_idx].is_ctn() || wvals[cur_idx].raw_len() != 0u || wvals[cur_idx].uni.ofs != 1u) [[unlikely]]
			{
				return read<Config>(json_sv, opts);
			}
			placeholder_idx = cur_idx;
			merged.arena().adopt_dynamic_chunks(wrapper_doc.arena());
		}

		::std::size_t const wrap_vals_count{(outer_depth != 0u) ? wrapper_doc.val_count() : 1u};
		::std::size_t const total_vals{wrap_vals_count + inner_vals_count};
		if (!merged.reserve_vals(total_vals)) [[unlikely]]
		{
			throw_yyjson_error(errc::memory_allocation);
		}
		val_t *const dst_vals{merged.vals_data_mut()};

		if (outer_depth == 0u)
		{
			dst_vals[0].tag = (static_cast<::std::uint_least64_t>(total_inner_items) << tag_len_shift) |
							  static_cast<::std::uint_least64_t>(is_obj_split ? type::obj : type::arr);
			dst_vals[0].uni.ofs = total_vals;
		}
		else
		{
			val_t const *const wvals{wrapper_doc.vals_data()};
			copy_elems(dst_vals, wvals, placeholder_idx + 1u);
			for (::std::size_t d{}; d != outer_depth; ++d)
			{
				dst_vals[anc_indices[d]].uni.ofs += inner_vals_count;
			}
			dst_vals[placeholder_idx].tag = (static_cast<::std::uint_least64_t>(total_inner_items) << tag_len_shift) |
											static_cast<::std::uint_least64_t>(is_obj_split ? type::obj : type::arr);
			dst_vals[placeholder_idx].uni.ofs = 1u + inner_vals_count;
			::std::size_t const suf_vals{wrap_vals_count - (placeholder_idx + 1u)};
			if (suf_vals != 0u)
			{
				copy_elems(
					dst_vals + placeholder_idx + 1u + inner_vals_count,
					wvals + placeholder_idx + 1u,
					suf_vals);
			}
			total_write_extra += wrapper_doc.write_extra();
		}

		::std::size_t const inner_dst_base{placeholder_idx + 1u};
		::fast_io::operations::parallel_for(
			pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_slices, 1u},
			[&](::std::size_t bs, ::std::size_t es, ::std::size_t) noexcept {
				for (::std::size_t s{bs}; s != es; ++s)
				{
					::std::size_t const cnt{states[s].doc.val_count() - 1u};
					if (cnt != 0u)
					{
						copy_elems(
							dst_vals + inner_dst_base + slice_val_offs[s],
							states[s].doc.vals_data() + 1u,
							cnt);
					}
				}
			});

		if (!caller_borrow)
		{
			merged.set_string_pad32_info(true);
		}
		else if (extra_input_pad_elems >= 32u)
		{
			// Note: if `outer_depth != 0u`, `wrapper_doc.arena()` was adopted into `merged.arena()`, which ALSO owns `+32B` guard bytes!
			bool const arena_ok{merged.arena().empty() || merged.arena().ensure_simd_tail_pad32()};
			merged.set_string_pad32_info(arena_ok, json_sv.data(), full_end);
		}
		else
		{
			char_type const *const lim32{json_sv.size() >= 32u ? (full_end - 32u) : nullptr};
			merged.set_string_pad32_info(false, lim32 != nullptr ? json_sv.data() : nullptr, lim32);
		}

		::std::size_t const merged_max_depth{
			(outer_depth != 0u && wrapper_doc.max_depth() > outer_depth + max_inner_seen_depth)
				? wrapper_doc.max_depth()
				: (outer_depth + max_inner_seen_depth)};
		::std::size_t const merged_ctns{
			((outer_depth != 0u) ? wrapper_doc.ctn_count() : 1u) + total_inner_ctns};
		merged.add_write_extra(total_write_extra);
		merged.set_counts(total_vals, json_sv.size(), merged_max_depth, merged_ctns);
		return FAST_IO_YYJSON_HC_MOVE_RETURN(merged);
	}
}

} // namespace details

/// @brief Multi-threaded Top-Level JSON Array Parser (`[elem_0, ..., elem_{N-1}]`) powered by the
///        Parallel 64-Window Dual-State Speculative SIMD Structural Partitioner + Fused Slice Flat Reader!
template <typename Config = default_config, typename Pool>
[[nodiscard]] inline basic_doc<Config>
parallel_parse_top_array(
	Pool &pool,
	::std::basic_string_view<typename Config::char_type> json_sv,
	read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_parse_rfc8259_document<Config>(pool, json_sv, opts, 0u, true);
}

/// @brief General Multi-Threaded Single-Document JSON Reader (`[...]` arrays, `{...}` objects, AND nested
///        dominant-array documents like `twitter_feed.json`, `canada_geo.json`, and `citm_catalog.json`)!
template <typename Config = default_config, typename Pool>
[[nodiscard]] inline basic_doc<Config>
parallel_read(
	Pool &pool,
	::std::basic_string_view<typename Config::char_type> json_sv,
	read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_parse_rfc8259_document<Config>(pool, json_sv, opts, 0u, false);
}

namespace details
{
template <::std::integral CharT, ::fast_io::contiguous_input_region Reg>
[[nodiscard]] inline constexpr ::std::basic_string_view<CharT>
contiguous_region_as_sv(Reg const &reg, ::std::size_t offset = 0u) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	if (offset > rsize || ((rsize - offset) % sizeof(CharT)) != 0u || (offset % sizeof(CharT)) != 0u) [[unlikely]]
	{
		throw_yyjson_error(errc::invalid_parameter);
	}
	auto const *raw_base{region_input_data_define(reg)};
	if (raw_base == nullptr || rsize == offset)
	{
		return {};
	}
	using val_t = ::std::remove_const_t<::std::remove_pointer_t<decltype(raw_base)>>;
	CharT const *first{};
	if constexpr (::std::same_as<val_t, CharT>)
	{
		first = raw_base + (offset / sizeof(CharT));
	}
	else
	{
		first = reinterpret_cast<CharT const *>(reinterpret_cast<::std::byte const *>(raw_base) + offset);
	}
	return {first, (rsize - offset) / sizeof(CharT)};
}
} // namespace details

/// @brief S/P/R Region (`::fast_io::contiguous_input_region`) overload for `parallel_parse_ndjson`!
template <typename Config = default_config, typename Pool, ::fast_io::contiguous_input_region Reg>
	requires(!::std::convertible_to<Reg const &, ::std::basic_string_view<typename Config::char_type>> ||
			 ::fast_io::padded_input_region<Reg>)
[[nodiscard]] inline ::fast_io::containers::vector<basic_doc<Config>, typename Config::allocator_type>
parallel_parse_ndjson(Pool &pool, Reg const &reg, read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_parse_ndjson<Config>(
		pool, details::contiguous_region_as_sv<typename Config::char_type>(reg), opts);
}

/// @brief S/P/R Region (`::fast_io::contiguous_input_region` / `::fast_io::padded_input_region`) overload for `parallel_parse_ndjson_batch`!
template <typename Config = default_config, typename Pool, ::fast_io::contiguous_input_region Reg>
	requires(!::std::convertible_to<Reg const &, ::std::basic_string_view<typename Config::char_type>> ||
			 ::fast_io::padded_input_region<Reg>)
inline void
parallel_parse_ndjson_batch(
	Pool &pool, Reg const &reg, basic_ndjson_batch<Config> &out_batch, read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	auto const sv{details::contiguous_region_as_sv<char_type>(reg)};
	::std::size_t const pad_elems{::fast_io::region_input_padding(reg) / sizeof(char_type)};
	parallel_parse_ndjson_batch<Config>(pool, sv, out_batch, opts, pad_elems);
}

template <typename Config = default_config, typename Pool, ::fast_io::contiguous_input_region Reg>
	requires(!::std::convertible_to<Reg const &, ::std::basic_string_view<typename Config::char_type>> ||
			 ::fast_io::padded_input_region<Reg>)
[[nodiscard]] inline basic_ndjson_batch<Config>
parallel_parse_ndjson_batch(Pool &pool, Reg const &reg, read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	basic_ndjson_batch<Config> out_batch{};
	parallel_parse_ndjson_batch<Config>(pool, reg, out_batch, opts);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(out_batch);
}

/// @brief S/P/R Region (`::fast_io::contiguous_input_region`) overload for `parallel_parse_top_array`!
template <typename Config = default_config, typename Pool, ::fast_io::contiguous_input_region Reg>
	requires(!::std::convertible_to<Reg const &, ::std::basic_string_view<typename Config::char_type>> ||
			 ::fast_io::padded_input_region<Reg>)
[[nodiscard]] inline basic_doc<Config>
parallel_parse_top_array(Pool &pool, Reg const &reg, read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	auto const sv{details::contiguous_region_as_sv<char_type>(reg)};
	::std::size_t const pad_elems{::fast_io::region_input_padding(reg) / sizeof(char_type)};
	return details::parallel_parse_rfc8259_document<Config>(pool, sv, opts, pad_elems, true);
}

/// @brief S/P/R Region (`::fast_io::contiguous_input_region` / `::fast_io::padded_input_region`) overload for `parallel_read`!
template <typename Config = default_config, typename Pool, ::fast_io::contiguous_input_region Reg>
	requires(!::std::convertible_to<Reg const &, ::std::basic_string_view<typename Config::char_type>> ||
			 ::fast_io::padded_input_region<Reg>)
[[nodiscard]] inline basic_doc<Config>
parallel_read(Pool &pool, Reg const &reg, read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	auto const sv{details::contiguous_region_as_sv<char_type>(reg)};
	::std::size_t const pad_elems{::fast_io::region_input_padding(reg) / sizeof(char_type)};
	return details::parallel_parse_rfc8259_document<Config>(pool, sv, opts, pad_elems, false);
}

namespace details
{

/// @brief Zero-compaction `writev` helper: unwraps `obuf_file`/`iobuf_file` (`basic_io_buffer_ref`) so any pending
///        dirty put-area bytes are prepended into `iov_with_head_slot[0]` and ALL parallel worker slices are flushed
///        to the underlying OS file descriptor in ONE SINGLE `writev` syscall!
template <typename OutRef>
inline constexpr void scatter_write_all_bytes_fast_stream(
	OutRef &outref,
	::fast_io::io_scatter_t *iov_with_head_slot,
	::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	if (n == 0u)
	{
		return;
	}
	if constexpr (requires {
					  outref.iobptr->output_buffer.buffer_begin;
					  outref.iobptr->output_buffer.buffer_curr;
					  outref.iobptr->output_buffer.buffer_end;
					  ::fast_io::operations::output_stream_ref(outref.iobptr->handle);
				  })
	{
		auto &ptrs{outref.iobptr->output_buffer};
		if (ptrs.buffer_begin != nullptr && ptrs.buffer_curr != ptrs.buffer_begin)
		{
			::std::size_t const pend_bytes{static_cast<::std::size_t>(
				reinterpret_cast<::std::byte const *>(ptrs.buffer_curr) -
				reinterpret_cast<::std::byte const *>(ptrs.buffer_begin))};
			iov_with_head_slot[0] = {ptrs.buffer_begin, pend_bytes};
			decltype(auto) under_ref{::fast_io::operations::output_stream_ref(outref.iobptr->handle)};
			::fast_io::operations::decay::scatter_write_all_bytes_decay_dispatch(
				under_ref, iov_with_head_slot, n + 1u);
			ptrs.buffer_curr = ptrs.buffer_begin;
			return;
		}
		decltype(auto) under_ref{::fast_io::operations::output_stream_ref(outref.iobptr->handle)};
		::fast_io::operations::decay::scatter_write_all_bytes_decay_dispatch(
			under_ref, iov_with_head_slot + 1u, n);
		return;
	}
	else
	{
		::fast_io::operations::decay::scatter_write_all_bytes_decay_dispatch(
			outref, iov_with_head_slot + 1u, n);
	}
}

template <typename Config, bool RegionOverflowDomain, typename Pool, ::fast_io::region_output_device Reg,
		  ::fast_io::region_coordinate Pos>
[[nodiscard]] inline ::std::size_t
parallel_write_ndjson_to_region_core(
	Pool &pool, Reg &&out_reg, Pos pos,
	basic_ndjson_batch<Config> const &batch,
	write_options opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;

	::std::size_t const rsize{region_size_define(out_reg)};
	::std::size_t const base_byte_off{::fast_io::details::resolve_region_offset(rsize, pos)};
	::std::size_t const avail_bytes{rsize - base_byte_off};

	::std::size_t const count{batch.size()};
	opts.flags |= write_flag::newline_at_end;
	if (count == 0u)
	{
		return base_byte_off;
	}
	constexpr ::std::size_t max_blocks{32u};
	::std::size_t const block_docs{count <= max_blocks ? 1u : ((count + max_blocks - 1u) / max_blocks)};
	::std::size_t const num_blocks{(count + block_docs - 1u) / block_docs};

	write_flag const flg{opts.effective_flags()};
	bool const esc_all{has_write_flag(flg, write_flag::escape_unicode | write_flag::escape_slashes)};
	bool const fast_o1_bound{!esc_all && extract_write_fp_fixed_prec(flg) == 0u};
	bool const trail_comma{has_write_flag(flg, write_flag::trailing_commas)};
	bool const pretty{opts.is_pretty()};
	::std::size_t const lead{opts.leading_spaces};
	::std::size_t const indent_w{opts.effective_indent_width()};
	bool const all_pad32{batch.strings_padded32()};
	char_type const *const b_beg{batch.borrow_pad32_begin()};
	char_type const *const b_lim{batch.borrow_pad32_limit()};

	::std::size_t block_bounds[max_blocks]{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		::std::size_t const doc_beg{b * block_docs};
		::std::size_t const doc_end{(doc_beg + block_docs < count) ? (doc_beg + block_docs) : count};
		::std::size_t bnd{};
		for (::std::size_t i{doc_beg}; i != doc_end; ++i)
		{
			bnd = ::fast_io::details::intrinsics::add_or_overflow_die(
				bnd, compute_ndjson_batch_record_bound(
						 batch, i, opts, fast_o1_bound, trail_comma, pretty, lead, indent_w));
		}
		block_bounds[b] = bnd;
	}

	::std::size_t scratch_offs[max_blocks + 1u]{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		scratch_offs[b + 1u] = ::fast_io::details::intrinsics::add_or_overflow_die(scratch_offs[b], block_bounds[b]);
	}

	::fast_io::details::local_operator_new_array_ptr<char_type> scratch(scratch_offs[num_blocks] + 32u);
	char_type *const scratch_base{scratch.ptr};
	::std::size_t exact_lens[max_blocks]{};
	::std::atomic<unsigned> first_err{0u};

	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_blocks, 1u},
		[&](::std::size_t begin_b, ::std::size_t end_b, ::std::size_t) noexcept {
			for (::std::size_t b{begin_b}; b != end_b; ++b)
			{
				if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
				{
					return;
				}
				::std::size_t const doc_beg{b * block_docs};
				::std::size_t const doc_end{(doc_beg + block_docs < count) ? (doc_beg + block_docs) : count};
				char_type *const dst_start{scratch_base + scratch_offs[b]};
				char_type *cur_out{dst_start};
				if (all_pad32)
				{
					for (::std::size_t i{doc_beg}; i != doc_end; ++i)
					{
						errc ec{errc::ok};
						cur_out = write_imut_val_to_ptr_core<true, true, Config, true>(cur_out, batch[i], opts, ec);
						if (ec != errc::ok) [[unlikely]]
						{
							first_err.store(static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
					}
				}
				else
				{
					for (::std::size_t i{doc_beg}; i != doc_end; ++i)
					{
						errc ec{errc::ok};
						cur_out = write_imut_val_to_ptr_core<true, false, Config, true>(cur_out, batch[i], opts, ec, b_beg, b_lim);
						if (ec != errc::ok) [[unlikely]]
						{
							first_err.store(static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
					}
				}
				exact_lens[b] = static_cast<::std::size_t>(cur_out - dst_start);
			}
		});

	unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
	if (err_u != 0u) [[unlikely]]
	{
		throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
	}

	::std::size_t byte_offsets[max_blocks + 1u]{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		byte_offsets[b + 1u] = ::fast_io::details::intrinsics::add_or_overflow_die(
			byte_offsets[b], exact_lens[b] * sizeof(char_type));
	}
	::std::size_t const total_bytes{byte_offsets[num_blocks]};
	if (total_bytes > avail_bytes) [[unlikely]]
	{
		if constexpr (RegionOverflowDomain)
		{
			::fast_io::details::raise_region_overflow();
		}
		else
		{
			throw_yyjson_error(errc::buffer_too_small);
		}
	}

	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		auto *dst_bytes{reinterpret_cast<::std::byte *>(region_output_data_define(out_reg)) + base_byte_off};
		::fast_io::operations::parallel_for(
			pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_blocks, 1u},
			[&](::std::size_t begin_b, ::std::size_t end_b, ::std::size_t) noexcept {
				for (::std::size_t b{begin_b}; b != end_b; ++b)
				{
					::std::size_t const cb{exact_lens[b] * sizeof(char_type)};
					if (cb != 0u)
					{
						__builtin_memcpy(dst_bytes + byte_offsets[b], scratch_base + scratch_offs[b], cb);
					}
				}
			});
	}
	else
	{
		for (::std::size_t b{}; b != num_blocks; ++b)
		{
			::std::size_t const cb{exact_lens[b] * sizeof(char_type)};
			if (cb != 0u)
			{
				::fast_io::operations::rwrite_all_bytes(
					out_reg, ::fast_io::mnp::beg(base_byte_off + byte_offsets[b]),
					reinterpret_cast<::std::byte const *>(scratch_base + scratch_offs[b]), cb);
			}
		}
	}
	return base_byte_off + total_bytes;
}

/// @brief Zero-compaction multi-threaded NDJSON scatter serializer: invokes `scatter_sink(iov_with_head_slot, n_iov, total_bytes)`
///        directly over up to 32 worker slices (`0` Stage-2 compaction `memcpy`s, `1` single `writev` / `pwritev` syscall)!
template <typename Config, typename Pool, typename ScatterSinkFn>
inline ::std::size_t
parallel_serialize_ndjson_batch_scatters(
	Pool &pool,
	basic_ndjson_batch<Config> const &batch,
	write_options opts,
	ScatterSinkFn &&scatter_sink) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	::std::size_t const count{batch.size()};
	opts.flags |= write_flag::newline_at_end;
	if (count == 0u)
	{
		::fast_io::io_scatter_t empty_iov[2]{};
		scatter_sink(empty_iov, ::std::size_t{0u}, ::std::size_t{0u});
		return 0u;
	}
	constexpr ::std::size_t max_blocks{32u};
	::std::size_t const block_docs{count <= max_blocks ? 1u : ((count + max_blocks - 1u) / max_blocks)};
	::std::size_t const num_blocks{(count + block_docs - 1u) / block_docs};

	write_flag const flg{opts.effective_flags()};
	bool const esc_all{has_write_flag(flg, write_flag::escape_unicode | write_flag::escape_slashes)};
	bool const fast_o1_bound{!esc_all && extract_write_fp_fixed_prec(flg) == 0u};
	bool const trail_comma{has_write_flag(flg, write_flag::trailing_commas)};
	bool const pretty{opts.is_pretty()};
	::std::size_t const lead{opts.leading_spaces};
	::std::size_t const indent_w{opts.effective_indent_width()};
	bool const all_pad32{batch.strings_padded32()};
	char_type const *const b_beg{batch.borrow_pad32_begin()};
	char_type const *const b_lim{batch.borrow_pad32_limit()};

	::std::size_t scratch_offs[max_blocks + 1u]{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		::std::size_t const doc_beg{b * block_docs};
		::std::size_t const doc_end{(doc_beg + block_docs < count) ? (doc_beg + block_docs) : count};
		::std::size_t bnd{};
		for (::std::size_t i{doc_beg}; i != doc_end; ++i)
		{
			bnd = ::fast_io::details::intrinsics::add_or_overflow_die(
				bnd, compute_ndjson_batch_record_bound(
						 batch, i, opts, fast_o1_bound, trail_comma, pretty, lead, indent_w));
		}
		scratch_offs[b + 1u] = ::fast_io::details::intrinsics::add_or_overflow_die(scratch_offs[b], bnd);
	}

	::fast_io::details::local_operator_new_array_ptr<char_type> scratch(scratch_offs[num_blocks] + 32u);
	char_type *const scratch_base{scratch.ptr};
	::std::size_t exact_lens[max_blocks]{};
	::std::atomic<unsigned> first_err{0u};

	::fast_io::operations::parallel_for(
		pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_blocks, 1u},
		[&](::std::size_t begin_b, ::std::size_t end_b, ::std::size_t) noexcept {
			for (::std::size_t b{begin_b}; b != end_b; ++b)
			{
				if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
				{
					return;
				}
				::std::size_t const doc_beg{b * block_docs};
				::std::size_t const doc_end{(doc_beg + block_docs < count) ? (doc_beg + block_docs) : count};
				char_type *const dst_start{scratch_base + scratch_offs[b]};
				char_type *cur_out{dst_start};
				if (all_pad32)
				{
					for (::std::size_t i{doc_beg}; i != doc_end; ++i)
					{
						errc ec{errc::ok};
						cur_out = write_imut_val_to_ptr_core<true, true, Config, true>(cur_out, batch[i], opts, ec);
						if (ec != errc::ok) [[unlikely]]
						{
							first_err.store(static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
					}
				}
				else
				{
					for (::std::size_t i{doc_beg}; i != doc_end; ++i)
					{
						errc ec{errc::ok};
						cur_out = write_imut_val_to_ptr_core<true, false, Config, true>(cur_out, batch[i], opts, ec, b_beg, b_lim);
						if (ec != errc::ok) [[unlikely]]
						{
							first_err.store(static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
							return;
						}
					}
				}
				exact_lens[b] = static_cast<::std::size_t>(cur_out - dst_start);
			}
		});

	unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
	if (err_u != 0u) [[unlikely]]
	{
		throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
	}

	::fast_io::io_scatter_t iov[max_blocks + 2u]{};
	::std::size_t n_iov{};
	::std::size_t total_bytes{};
	for (::std::size_t b{}; b != num_blocks; ++b)
	{
		::std::size_t const cb{exact_lens[b] * sizeof(char_type)};
		if (cb != 0u)
		{
			iov[1u + n_iov++] = {scratch_base + scratch_offs[b], cb};
			total_bytes = ::fast_io::details::intrinsics::add_or_overflow_die(total_bytes, cb);
		}
	}
	scatter_sink(iov, n_iov, total_bytes);
	return total_bytes;
}

} // namespace details

/// @brief Direct multi-threaded NDJSON serializer into an S/P/R `::fast_io::region_output_device`!
template <typename Config = default_config, typename Pool, ::fast_io::region_output_device Reg,
		  ::fast_io::region_coordinate Pos>
[[nodiscard]] inline ::std::size_t
parallel_write_ndjson_to_region(
	Pool &pool, Reg &&out_reg, Pos pos,
	basic_ndjson_batch<Config> const &batch,
	write_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_ndjson_to_region_core<Config, false>(
		pool, ::std::forward<Reg>(out_reg), pos, batch, opts);
}

template <typename Config = default_config, typename Pool, ::fast_io::commit_capable_region Reg>
inline ::std::size_t
parallel_write_ndjson_and_commit(
	Pool &pool, Reg &writer_reg,
	basic_ndjson_batch<Config> const &batch,
	write_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const end_off{
		parallel_write_ndjson_to_region<Config>(pool, writer_reg, ::fast_io::mnp::beg(0u), batch, opts)};
	::fast_io::operations::commit(writer_reg, end_off);
	return end_off;
}

namespace details
{

template <typename Config>
[[nodiscard]] inline ::std::size_t
compute_fast_slice_write_bound(
	basic_val<Config> const *first_val,
	basic_val<Config> const *end_val,
	bool pretty,
	unsigned indent_step,
	::std::size_t max_possible_depth) noexcept
{
	using char_type = typename Config::char_type;
	::std::size_t const line_pad{pretty ? (4u + max_possible_depth * indent_step) : 2u};
	::std::size_t total{96u};
	for (basic_val<Config> const *p{first_val}; p != end_val; ++p)
	{
		::std::uint_least64_t const tag{p->tag};
		unsigned const vt{static_cast<unsigned>(tag & type_mask)};
		::std::size_t item_sz{line_pad};
		if (vt == static_cast<unsigned>(type::str))
		{
			::std::size_t const slen{static_cast<::std::size_t>(tag >> tag_len_shift)};
			item_sz += (((tag & subtype_mask) == static_cast<::std::uint_least64_t>(subtype::noesc)) ? slen : (slen * 6u)) + 4u;
		}
		else if (vt == static_cast<unsigned>(type::num))
		{
			if ((tag & subtype_mask) == static_cast<::std::uint_least64_t>(subtype::ext_num) &&
				p->get_ext_kind() == ext_num_kind::bigint) [[unlikely]]
			{
				auto const *slab{static_cast<ext_num_slab<char_type> const *>(p->uni.ext)};
				item_sz += slab->data.slice.len + 4u;
			}
			else
			{
				item_sz += (sizeof(typename Config::real_type) <= 8u &&
							sizeof(typename Config::uint_type) <= 8u &&
							sizeof(typename Config::sint_type) <= 8u &&
							(tag & subtype_mask) != static_cast<::std::uint_least64_t>(subtype::ext_num))
							   ? 32u
							   : 128u;
			}
		}
		else if (vt == static_cast<unsigned>(type::raw))
		{
			item_sz += static_cast<::std::size_t>(tag >> tag_len_shift) + 4u;
		}
		else
		{
			item_sz += 8u + (((vt & 0x06u) == 0x06u) ? line_pad : 0u);
		}
		total = ::fast_io::details::intrinsics::add_or_overflow_die(total, item_sz);
	}
	return total;
}

template <bool AllStringsPadded32, typename Config>
[[nodiscard]] inline typename Config::char_type *
emit_single_imut_node_at_level(
	typename Config::char_type *dst,
	basic_val<Config> const &node,
	write_options const &opts,
	::std::size_t base_level,
	errc &err_out,
	typename Config::char_type const *b_beg,
	typename Config::char_type const *b_lim) noexcept
{
	write_options sub_opts{opts};
	sub_opts.flags &= (~write_flag::newline_at_end);
	return write_imut_val_to_ptr_core<true, AllStringsPadded32, Config, true>(
		dst, node, sub_opts, err_out, b_beg, b_lim, base_level);
}

template <bool AllStringsPadded32, typename Config>
[[nodiscard]] inline typename Config::char_type *
emit_parallel_outer_prefix(
	typename Config::char_type *dst,
	basic_val<Config> const *const *anc_ptrs,
	::std::size_t const *child_indices,
	::std::size_t d_split,
	write_options const &opts,
	bool pretty,
	unsigned indent_step,
	bool use_tabs,
	write_flag flg,
	errc &err_out,
	typename Config::char_type const *b_beg,
	typename Config::char_type const *b_lim) noexcept
{
	using char_type = typename Config::char_type;
	for (::std::size_t d{}; d != d_split; ++d)
	{
		auto const *anc{anc_ptrs[d]};
		bool const is_obj{anc->is_obj()};
		*dst++ = static_cast<char_type>(is_obj ? u8'{' : u8'[');
		if (pretty)
		{
			*dst++ = static_cast<char_type>(u8'\n');
		}
		auto const *p{anc + 1};
		::std::size_t const target_j{child_indices[d]};
		for (::std::size_t j{}; j != target_j; ++j)
		{
			if (pretty)
			{
				dst = emit_pretty_indent_fast(dst, (d + 1u) * indent_step, use_tabs, true);
			}
			if (is_obj)
			{
				dst = emit_json_string_dispatch(dst, p->uni.str, p->raw_len(), p->is_str_noesc(), flg, err_out);
				if (err_out != errc::ok) [[unlikely]]
				{
					return dst;
				}
				*dst++ = static_cast<char_type>(u8':');
				if (pretty)
				{
					*dst++ = static_cast<char_type>(u8' ');
				}
				++p;
			}
			dst = emit_single_imut_node_at_level<AllStringsPadded32>(dst, *p, opts, d + 1u, err_out, b_beg, b_lim);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
			*dst++ = static_cast<char_type>(u8',');
			if (pretty)
			{
				*dst++ = static_cast<char_type>(u8'\n');
			}
			p = p->unsafe_next();
		}
		if (pretty)
		{
			dst = emit_pretty_indent_fast(dst, (d + 1u) * indent_step, use_tabs, true);
		}
		if (is_obj)
		{
			dst = emit_json_string_dispatch(dst, p->uni.str, p->raw_len(), p->is_str_noesc(), flg, err_out);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
			*dst++ = static_cast<char_type>(u8':');
			if (pretty)
			{
				*dst++ = static_cast<char_type>(u8' ');
			}
		}
	}
	auto const *split_ctn{anc_ptrs[d_split]};
	*dst++ = static_cast<char_type>(split_ctn->is_obj() ? u8'{' : u8'[');
	if (pretty)
	{
		*dst++ = static_cast<char_type>(u8'\n');
	}
	return dst;
}

template <bool AllStringsPadded32, typename Config>
[[nodiscard]] inline typename Config::char_type *
emit_parallel_outer_suffix(
	typename Config::char_type *dst,
	basic_val<Config> const *const *anc_ptrs,
	::std::size_t const *child_indices,
	::std::size_t d_split,
	write_options const &opts,
	bool pretty,
	unsigned indent_step,
	bool use_tabs,
	bool nl_end,
	write_flag flg,
	errc &err_out,
	typename Config::char_type const *b_beg,
	typename Config::char_type const *b_lim) noexcept
{
	using char_type = typename Config::char_type;
	if (pretty)
	{
		*dst++ = static_cast<char_type>(u8'\n');
		dst = emit_pretty_indent_fast(dst, d_split * indent_step, use_tabs, false);
	}
	*dst++ = static_cast<char_type>(anc_ptrs[d_split]->is_obj() ? u8'}' : u8']');

	for (::std::size_t step{}; step != d_split; ++step)
	{
		::std::size_t const d{d_split - 1u - step};
		auto const *anc{anc_ptrs[d]};
		bool const is_obj{anc->is_obj()};
		::std::size_t const total_j{anc->raw_len()};
		auto const *p{anc_ptrs[d + 1u]->unsafe_next()};
		for (::std::size_t j{child_indices[d] + 1u}; j < total_j; ++j)
		{
			*dst++ = static_cast<char_type>(u8',');
			if (pretty)
			{
				*dst++ = static_cast<char_type>(u8'\n');
				dst = emit_pretty_indent_fast(dst, (d + 1u) * indent_step, use_tabs, false);
			}
			if (is_obj)
			{
				dst = emit_json_string_dispatch(dst, p->uni.str, p->raw_len(), p->is_str_noesc(), flg, err_out);
				if (err_out != errc::ok) [[unlikely]]
				{
					return dst;
				}
				*dst++ = static_cast<char_type>(u8':');
				if (pretty)
				{
					*dst++ = static_cast<char_type>(u8' ');
				}
				++p;
			}
			// Safe exact-bounds serialize for trailing wrapper siblings:
			write_options sub_opts{opts};
			sub_opts.flags &= (~write_flag::newline_at_end);
			dst = write_imut_val_to_ptr_core<true, AllStringsPadded32, Config, false>(
				dst, *p, sub_opts, err_out, b_beg, b_lim, d + 1u);
			if (err_out != errc::ok) [[unlikely]]
			{
				return dst;
			}
			p = p->unsafe_next();
		}
		if (pretty)
		{
			*dst++ = static_cast<char_type>(u8'\n');
			dst = emit_pretty_indent_fast(dst, d * indent_step, use_tabs, false);
		}
		*dst++ = static_cast<char_type>(is_obj ? u8'}' : u8']');
	}
	if (nl_end)
	{
		*dst++ = static_cast<char_type>(u8'\n');
	}
	return dst;
}

template <typename Config, bool RegionOverflowDomain = false, typename Pool, typename ScatterSinkFn = ::std::nullptr_t>
[[nodiscard]] inline bool
try_parallel_serialize_imut_core(
	Pool &pool,
	basic_val<Config> const &root,
	::std::size_t doc_max_depth,
	bool all_pad32,
	typename Config::char_type const *b_beg,
	typename Config::char_type const *b_lim,
	write_options const &opts,
	::fast_io::containers::basic_string<typename Config::char_type, typename Config::allocator_type> *out_str,
	typename Config::char_type *contig_reg_dst,
	::std::size_t contig_reg_cap_elems,
	::std::size_t &written_elems_out,
	ScatterSinkFn *scatter_sink = nullptr) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using val_t = basic_val<Config>;
	using alloc_t = typename Config::allocator_type;
	using str_t = ::fast_io::containers::basic_string<char_type, alloc_t>;

	if constexpr (sizeof(char_type) != 1u)
	{
		return false;
	}
	else
	{
		if constexpr (requires { ::fast_io::operations::scheduler_is_single_threaded(pool); })
		{
			if (::fast_io::operations::scheduler_is_single_threaded(pool))
			{
				return false;
			}
		}
		write_flag const flg{opts.effective_flags()};
		if (!root.is_ctn() || root.empty() || opts.leading_spaces != 0u ||
			has_write_flag(flg, write_flag::escape_slashes | write_flag::escape_unicode |
									write_flag::crlf_newline | write_flag::trailing_commas))
		{
			return false;
		}
		::std::size_t const root_vals{static_cast<::std::size_t>(root.unsafe_next() - __builtin_addressof(root))};
		if (root_vals < 2048u)
		{
			return false;
		}

		// Descend up to 8 levels when `K <= 64` and a single child container holds `> 75%` of nodes!
		constexpr ::std::size_t max_descent{8u};
		val_t const *anc_ptrs[max_descent + 1u]{};
		::std::size_t child_indices[max_descent]{};
		::std::size_t d_split{};
		anc_ptrs[0] = __builtin_addressof(root);

		while (d_split < max_descent)
		{
			val_t const *const cur_c{anc_ptrs[d_split]};
			::std::size_t const k{cur_c->raw_len()};
			if (k == 0u || k > 64u)
			{
				break;
			}
			::std::size_t const cur_sub_vals{static_cast<::std::size_t>(cur_c->unsafe_next() - cur_c)};
			bool const is_obj{cur_c->is_obj()};
			val_t const *p{cur_c + 1};
			val_t const *dom_val{};
			::std::size_t dom_j{};
			::std::size_t dom_span{};
			for (::std::size_t j{}; j != k; ++j)
			{
				if (is_obj)
				{
					++p;
				}
				val_t const *const next_p{p->unsafe_next()};
				::std::size_t const sp{static_cast<::std::size_t>(next_p - p)};
				if (sp > dom_span)
				{
					dom_span = sp;
					dom_val = p;
					dom_j = j;
				}
				p = next_p;
			}
			if (dom_val != nullptr && dom_val->is_ctn() && dom_val->raw_len() >= 4u &&
				dom_span >= 2048u && (k < 4u || dom_span > (cur_sub_vals * 3u) / 4u))
			{
				child_indices[d_split] = dom_j;
				++d_split;
				anc_ptrs[d_split] = dom_val;
				continue;
			}
			break;
		}

		val_t const *const split_c{anc_ptrs[d_split]};
		::std::size_t const total_items{split_c->raw_len()};
		if (total_items < 4u)
		{
			return false;
		}

		constexpr ::std::size_t max_blocks{32u};
		::std::size_t const split_inner_vals{static_cast<::std::size_t>(split_c->unsafe_next() - (split_c + 1))};
		::std::size_t const target_vals_per_block{(split_inner_vals + max_blocks - 1u) / max_blocks};

		struct ctn_slice_block
		{
			val_t const *first_val{};
			val_t const *end_val{};
			::std::size_t item_count{};
		};
		ctn_slice_block blocks[max_blocks]{};
		::std::size_t num_blocks{};
		{
			bool const split_obj{split_c->is_obj()};
			val_t const *p{split_c + 1};
			val_t const *blk_beg{p};
			::std::size_t blk_items{};
			for (::std::size_t j{}; j != total_items; ++j)
			{
				if (split_obj)
				{
					++p;
				}
				p = p->unsafe_next();
				++blk_items;
				if (num_blocks + 1u < max_blocks && (j + 1u) < total_items &&
					static_cast<::std::size_t>(p - blk_beg) >= target_vals_per_block)
				{
					blocks[num_blocks++] = {blk_beg, p, blk_items};
					blk_beg = p;
					blk_items = 0u;
				}
			}
			if (blk_items != 0u)
			{
				blocks[num_blocks++] = {blk_beg, p, blk_items};
			}
		}
		if (num_blocks < 2u)
		{
			return false;
		}

		bool const pretty{opts.is_pretty()};
		unsigned const indent_step{opts.effective_indent_width()};
		bool const use_tabs{has_write_flag(flg, write_flag::pretty_tabs)};
		bool const nl_end{has_write_flag(flg, write_flag::newline_at_end)};
		unsigned const split_ctn_obj{static_cast<unsigned>(split_c->is_obj())};
		::std::size_t const max_possible_depth{doc_max_depth != 0u ? (doc_max_depth + 2u) : 128u};

		// Compute parallel per-block bounds + wrapper prefix/suffix bounds:
		::std::size_t block_bounds[max_blocks]{};
		::fast_io::operations::parallel_for(
			pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_blocks, 1u},
			[&](::std::size_t bb, ::std::size_t eb, ::std::size_t) noexcept {
				for (::std::size_t b{bb}; b != eb; ++b)
				{
					block_bounds[b] = compute_fast_slice_write_bound(
						blocks[b].first_val, blocks[b].end_val, pretty, indent_step, max_possible_depth);
				}
			});

		::std::size_t const pre_bound{
			compute_fast_slice_write_bound(__builtin_addressof(root), split_c + 1, pretty, indent_step, max_possible_depth)};
		::std::size_t const suf_bound{
			compute_fast_slice_write_bound(split_c->unsafe_next(), root.unsafe_next(), pretty, indent_step, max_possible_depth) +
			(d_split + 2u) * (4u + max_possible_depth * indent_step)};

		::std::size_t total_bound{::fast_io::details::intrinsics::add_or_overflow_die(pre_bound, suf_bound)};
		::std::size_t scratch_offs[max_blocks + 1u]{};
		for (::std::size_t b{}; b != num_blocks; ++b)
		{
			total_bound = ::fast_io::details::intrinsics::add_or_overflow_die(total_bound, block_bounds[b]);
			scratch_offs[b + 1u] = ::fast_io::details::intrinsics::add_or_overflow_die(scratch_offs[b], block_bounds[b]);
		}

		char_type *final_dst{};
		bool direct_into_final{false};
		if (out_str != nullptr)
		{
			strlike_reserve(::fast_io::io_strlike_type<char_type, str_t>, *out_str, total_bound + 32u);
			final_dst = strlike_begin(::fast_io::io_strlike_type<char_type, str_t>, *out_str);
			direct_into_final = true;
		}

		// Emit prefix (`[` / `{` or outer wrapper up to `split_c` open) on calling thread so Block 0 can write directly right after prefix!
		::fast_io::details::local_operator_new_array_ptr<char_type> pre_tmp(direct_into_final ? 0u : (pre_bound + 32u));
		char_type *const pre_base{direct_into_final ? final_dst : pre_tmp.ptr};
		errc pre_ec{errc::ok};
		char_type *const pre_end{
			all_pad32
				? emit_parallel_outer_prefix<true>(
					  pre_base, anc_ptrs, child_indices, d_split, opts, pretty, indent_step, use_tabs, flg, pre_ec, b_beg, b_lim)
				: emit_parallel_outer_prefix<false>(
					  pre_base, anc_ptrs, child_indices, d_split, opts, pretty, indent_step, use_tabs, flg, pre_ec, b_beg, b_lim)};
		if (pre_ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(pre_ec);
		}
		::std::size_t const pre_exact{static_cast<::std::size_t>(pre_end - pre_base)};

		::std::size_t const scratch_need{
			direct_into_final ? (scratch_offs[num_blocks] - block_bounds[0]) : scratch_offs[num_blocks]};
		::std::size_t const blk0_shift{direct_into_final ? block_bounds[0] : 0u};
		::fast_io::details::local_operator_new_array_ptr<char_type> scratch(scratch_need + 32u);
		char_type *const scratch_base{scratch.ptr};
		::std::size_t exact_lens[max_blocks]{};
		::std::atomic<unsigned> first_err{0u};

		::fast_io::operations::parallel_for(
			pool, ::fast_io::parallel::blocked_range<::std::size_t>{0u, num_blocks, 1u},
			[&](::std::size_t bb, ::std::size_t eb, ::std::size_t) noexcept {
				for (::std::size_t b{bb}; b != eb; ++b)
				{
					if (first_err.load(::std::memory_order_relaxed) != 0u) [[unlikely]]
					{
						return;
					}
					char_type *const dst_start{
						(b == 0u && direct_into_final)
							? (final_dst + pre_exact)
							: (scratch_base + (scratch_offs[b] - blk0_shift))};
					char_type *cur_out{dst_start};
					if (b != 0u)
					{
						*cur_out++ = static_cast<char_type>(u8',');
						if (pretty)
						{
							*cur_out++ = static_cast<char_type>(u8'\n');
						}
					}
					errc ec{errc::ok};
					if (!pretty)
					{
						cur_out = all_pad32
									  ? write_imut_val_minify_fast<true, Config, true, true>(
											cur_out, *blocks[b].first_val, flg, false, ec, b_beg, b_lim, split_ctn_obj, blocks[b].item_count)
									  : write_imut_val_minify_fast<false, Config, true, true>(
											cur_out, *blocks[b].first_val, flg, false, ec, b_beg, b_lim, split_ctn_obj, blocks[b].item_count);
					}
					else
					{
						cur_out = all_pad32
									  ? write_imut_val_pretty_fast<true, Config, true, true>(
											cur_out, *blocks[b].first_val, flg, indent_step, use_tabs, false, ec, b_beg, b_lim,
											d_split, split_ctn_obj, blocks[b].item_count)
									  : write_imut_val_pretty_fast<false, Config, true, true>(
											cur_out, *blocks[b].first_val, flg, indent_step, use_tabs, false, ec, b_beg, b_lim,
											d_split, split_ctn_obj, blocks[b].item_count);
					}
					if (ec != errc::ok) [[unlikely]]
					{
						first_err.store(static_cast<unsigned>(static_cast<unsigned char>(ec)), ::std::memory_order_relaxed);
						return;
					}
					exact_lens[b] = static_cast<::std::size_t>(cur_out - dst_start);
				}
			});

		unsigned const err_u{first_err.load(::std::memory_order_relaxed)};
		if (err_u != 0u) [[unlikely]]
		{
			throw_yyjson_error(static_cast<errc>(static_cast<unsigned char>(err_u)));
		}

		// Format suffix into temporary exact-bounds scratch so even tight `contig_reg_cap_elems < total_bound` never overstores!
		::fast_io::details::local_operator_new_array_ptr<char_type> suf_tmp(suf_bound + 32u);
		errc suf_ec{errc::ok};
		char_type *const suf_end{
			all_pad32
				? emit_parallel_outer_suffix<true>(
					  suf_tmp.ptr, anc_ptrs, child_indices, d_split, opts, pretty, indent_step, use_tabs, nl_end, flg, suf_ec, b_beg, b_lim)
				: emit_parallel_outer_suffix<false>(
					  suf_tmp.ptr, anc_ptrs, child_indices, d_split, opts, pretty, indent_step, use_tabs, nl_end, flg, suf_ec, b_beg, b_lim)};
		if (suf_ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(suf_ec);
		}
		::std::size_t const suf_exact{static_cast<::std::size_t>(suf_end - suf_tmp.ptr)};

		::std::size_t out_offs[max_blocks + 1u]{};
		out_offs[0] = pre_exact;
		for (::std::size_t b{}; b != num_blocks; ++b)
		{
			out_offs[b + 1u] = out_offs[b] + exact_lens[b];
		}
		::std::size_t const total_exact{out_offs[num_blocks] + suf_exact};

		if constexpr (!::std::same_as<ScatterSinkFn, ::std::nullptr_t>)
		{
			if (scatter_sink != nullptr)
			{
				// Zero-compaction `writev` / `pwritev` path: leave `iov[0]` free for `obuf_file` pending put-area bytes!
				::fast_io::io_scatter_t iov[max_blocks + 3u]{};
				::std::size_t n_iov{};
				if (pre_exact != 0u)
				{
					iov[1u + n_iov++] = {pre_base, pre_exact * sizeof(char_type)};
				}
				for (::std::size_t b{}; b != num_blocks; ++b)
				{
					if (exact_lens[b] != 0u)
					{
						iov[1u + n_iov++] = {
							scratch_base + (scratch_offs[b] - blk0_shift),
							exact_lens[b] * sizeof(char_type)};
					}
				}
				if (suf_exact != 0u)
				{
					iov[1u + n_iov++] = {suf_tmp.ptr, suf_exact * sizeof(char_type)};
				}
				(*scatter_sink)(iov, n_iov, total_exact * sizeof(char_type));
				written_elems_out = total_exact;
				return true;
			}
		}

		if (out_str == nullptr)
		{
			if (total_exact > contig_reg_cap_elems) [[unlikely]]
			{
				if constexpr (RegionOverflowDomain)
				{
					::fast_io::details::raise_region_overflow();
				}
				else
				{
					throw_yyjson_error(errc::buffer_too_small);
				}
			}
			if (!direct_into_final)
			{
				final_dst = contig_reg_dst;
				if (pre_exact != 0u)
				{
					copy_elems(final_dst, pre_base, pre_exact);
				}
			}
		}

		::std::size_t const start_copy_b{direct_into_final ? 1u : 0u};
		if (start_copy_b < num_blocks)
		{
			::fast_io::operations::parallel_for(
				pool, ::fast_io::parallel::blocked_range<::std::size_t>{start_copy_b, num_blocks, 1u},
				[&](::std::size_t bb, ::std::size_t eb, ::std::size_t) noexcept {
					for (::std::size_t b{bb}; b != eb; ++b)
					{
						if (exact_lens[b] != 0u)
						{
							copy_elems(
								final_dst + out_offs[b],
								scratch_base + (scratch_offs[b] - blk0_shift),
								exact_lens[b]);
						}
					}
				});
		}
		if (suf_exact != 0u)
		{
			copy_elems(final_dst + out_offs[num_blocks], suf_tmp.ptr, suf_exact);
		}
		if (out_str != nullptr)
		{
			strlike_set_curr(::fast_io::io_strlike_type<char_type, str_t>, *out_str, final_dst + total_exact);
		}
		written_elems_out = total_exact;
		return true;
	}
}

} // namespace details

/// @brief General Multi-Threaded Single-Document JSON Serializer (`basic_doc` / `basic_val` -> `basic_string`)!
template <typename Config = default_config, typename Pool>
[[nodiscard]] inline ::fast_io::containers::basic_string<typename Config::char_type, typename Config::allocator_type>
parallel_write(
	Pool &pool,
	basic_doc<Config> const &d,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	if (!d.has_root()) [[unlikely]]
	{
		throw_yyjson_error(errc::empty_content);
	}
	using char_type = typename Config::char_type;
	using str_t = ::fast_io::containers::basic_string<char_type, typename Config::allocator_type>;
	str_t out{};
	::std::size_t written{};
	if (details::try_parallel_serialize_imut_core<Config>(
			pool, *d.root_ptr(), d.max_depth(), d.strings_padded32(),
			d.borrow_pad32_begin(), d.borrow_pad32_limit(), opts,
			__builtin_addressof(out), nullptr, 0u, written))
	{
		return FAST_IO_YYJSON_HC_MOVE_RETURN(out);
	}
	return write_to_string(d, opts);
}

template <typename Config = default_config, typename Pool>
[[nodiscard]] inline ::fast_io::containers::basic_string<typename Config::char_type, typename Config::allocator_type>
parallel_write(
	Pool &pool,
	basic_val<Config> const &root,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	using str_t = ::fast_io::containers::basic_string<char_type, typename Config::allocator_type>;
	str_t out{};
	::std::size_t written{};
	if (details::try_parallel_serialize_imut_core<Config>(
			pool, root, 0u, false, nullptr, nullptr, opts,
			__builtin_addressof(out), nullptr, 0u, written))
	{
		return FAST_IO_YYJSON_HC_MOVE_RETURN(out);
	}
	return write_to_string(root, opts);
}

namespace details
{

template <bool RegionOverflowDomain, typename Pool, ::fast_io::region_output_device Reg, ::fast_io::region_coordinate Pos, typename Config>
[[nodiscard]] inline ::std::size_t
parallel_write_doc_to_region_core(
	Pool &pool, Reg &&out_reg, Pos pos,
	basic_doc<Config> const &d,
	write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	if (!d.has_root()) [[unlikely]]
	{
		throw_yyjson_error(errc::empty_content);
	}
	using char_type = typename Config::char_type;
	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		::std::size_t const rsize{region_size_define(out_reg)};
		::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
		::std::size_t const avail_bytes{rsize - offset};
		if (sizeof(char_type) == 1u || (offset % alignof(char_type)) == 0u) [[likely]]
		{
			auto *dst{reinterpret_cast<char_type *>(
				reinterpret_cast<::std::byte *>(region_output_data_define(out_reg)) + offset)};
			::std::size_t written_elems{};
			if (try_parallel_serialize_imut_core<Config, RegionOverflowDomain>(
					pool, *d.root_ptr(), d.max_depth(), d.strings_padded32(),
					d.borrow_pad32_begin(), d.borrow_pad32_limit(), opts,
					nullptr, dst, avail_bytes / sizeof(char_type), written_elems))
			{
				return offset + written_elems * sizeof(char_type);
			}
		}
	}
	else
	{
		auto str{::fast_io::yyjson::parallel_write<Config>(pool, d, opts)};
		::std::size_t const rsize{region_size_define(out_reg)};
		::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
		::std::size_t const exact_bytes{str.size() * sizeof(char_type)};
		if (exact_bytes > (rsize - offset)) [[unlikely]]
		{
			if constexpr (RegionOverflowDomain)
			{
				::fast_io::details::raise_region_overflow();
			}
			else
			{
				throw_yyjson_error(errc::buffer_too_small);
			}
		}
		if (exact_bytes != 0u)
		{
			::fast_io::operations::rwrite_all_bytes(
				out_reg, ::fast_io::mnp::beg(offset),
				reinterpret_cast<::std::byte const *>(str.data()), exact_bytes);
		}
		return offset + exact_bytes;
	}
	if constexpr (RegionOverflowDomain)
	{
		return ::fast_io::io::rprint<char_type>(
			::std::forward<Reg>(out_reg), pos,
			yyjson_out_manip_t<basic_doc<Config>>{__builtin_addressof(d), opts});
	}
	else
	{
		return write_to_region(::std::forward<Reg>(out_reg), pos, d, opts);
	}
}

template <bool RegionOverflowDomain, typename Pool, ::fast_io::region_output_device Reg, ::fast_io::region_coordinate Pos, typename Config>
[[nodiscard]] inline ::std::size_t
parallel_write_val_to_region_core(
	Pool &pool, Reg &&out_reg, Pos pos,
	basic_val<Config> const &root,
	write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		::std::size_t const rsize{region_size_define(out_reg)};
		::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
		::std::size_t const avail_bytes{rsize - offset};
		if (sizeof(char_type) == 1u || (offset % alignof(char_type)) == 0u) [[likely]]
		{
			auto *dst{reinterpret_cast<char_type *>(
				reinterpret_cast<::std::byte *>(region_output_data_define(out_reg)) + offset)};
			::std::size_t written_elems{};
			if (try_parallel_serialize_imut_core<Config, RegionOverflowDomain>(
					pool, root, 0u, false, nullptr, nullptr, opts,
					nullptr, dst, avail_bytes / sizeof(char_type), written_elems))
			{
				return offset + written_elems * sizeof(char_type);
			}
		}
	}
	else
	{
		auto str{::fast_io::yyjson::parallel_write<Config>(pool, root, opts)};
		::std::size_t const rsize{region_size_define(out_reg)};
		::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
		::std::size_t const exact_bytes{str.size() * sizeof(char_type)};
		if (exact_bytes > (rsize - offset)) [[unlikely]]
		{
			if constexpr (RegionOverflowDomain)
			{
				::fast_io::details::raise_region_overflow();
			}
			else
			{
				throw_yyjson_error(errc::buffer_too_small);
			}
		}
		if (exact_bytes != 0u)
		{
			::fast_io::operations::rwrite_all_bytes(
				out_reg, ::fast_io::mnp::beg(offset),
				reinterpret_cast<::std::byte const *>(str.data()), exact_bytes);
		}
		return offset + exact_bytes;
	}
	if constexpr (RegionOverflowDomain)
	{
		return ::fast_io::io::rprint<char_type>(
			::std::forward<Reg>(out_reg), pos,
			yyjson_out_manip_t<basic_val<Config>>{__builtin_addressof(root), opts});
	}
	else
	{
		return write_to_region(::std::forward<Reg>(out_reg), pos, root, opts);
	}
}

} // namespace details

/// @brief Direct Multi-Threaded Single-Document / NDJSON Batch Serializer into an S/P/R `::fast_io::region_output_device`!
template <typename Pool, ::fast_io::region_output_device Reg, ::fast_io::region_coordinate Pos, typename Config>
[[nodiscard]] inline ::std::size_t
parallel_write_to_region(
	Pool &pool, Reg &&out_reg, Pos pos,
	basic_doc<Config> const &d,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_doc_to_region_core<false>(
		pool, ::std::forward<Reg>(out_reg), pos, d, opts);
}

template <typename Pool, ::fast_io::region_output_device Reg, ::fast_io::region_coordinate Pos, typename Config>
[[nodiscard]] inline ::std::size_t
parallel_write_to_region(
	Pool &pool, Reg &&out_reg, Pos pos,
	basic_val<Config> const &root,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_val_to_region_core<false>(
		pool, ::std::forward<Reg>(out_reg), pos, root, opts);
}

template <typename Pool, ::fast_io::region_output_device Reg, ::fast_io::region_coordinate Pos, typename Config>
[[nodiscard]] inline ::std::size_t
parallel_write_to_region(
	Pool &pool, Reg &&out_reg, Pos pos,
	basic_ndjson_batch<Config> const &batch,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_ndjson_to_region_core<Config, false>(
		pool, ::std::forward<Reg>(out_reg), pos, batch, opts);
}

template <typename Pool, ::fast_io::commit_capable_region Reg, typename Target>
	requires requires(Target const &t) { typename ::std::remove_cvref_t<Target>::config_type; }
inline ::std::size_t
parallel_write_and_commit(
	Pool &pool, Reg &writer_reg,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const end_off{
		parallel_write_to_region(pool, writer_reg, ::fast_io::mnp::beg(0u), target, opts)};
	::fast_io::operations::commit(writer_reg, end_off);
	return end_off;
}

/// @brief Zero-Compaction Multi-Threaded Stream (`S`) Writer (`obuf_file`, `native_file`, `c_file_unlocked`, etc. via 1-shot `writev`)!
template <typename Pool, typename OutStream, typename Config>
inline ::std::size_t
parallel_write_to_device(
	Pool &pool, OutStream &&out,
	basic_doc<Config> const &d,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	if (!d.has_root()) [[unlikely]]
	{
		throw_yyjson_error(errc::empty_content);
	}
	using char_type = typename Config::char_type;
	decltype(auto) outref{::fast_io::operations::output_stream_ref(out)};
	using clean_ref = ::std::remove_cvref_t<decltype(outref)>;
	if constexpr (details::is_owned_scratch_obuffer_v<clean_ref>)
	{
		if constexpr (::std::same_as<typename clean_ref::output_char_type, char_type> &&
					  ::std::same_as<typename clean_ref::allocator_type, typename Config::allocator_type>)
		{
			if (outref.sptr != nullptr && outref.sptr->empty())
			{
				::std::size_t written{};
				if (details::try_parallel_serialize_imut_core<Config>(
						pool, *d.root_ptr(), d.max_depth(), d.strings_padded32(),
						d.borrow_pad32_begin(), d.borrow_pad32_limit(), opts,
						outref.sptr, nullptr, 0u, written))
				{
					return written * sizeof(char_type);
				}
			}
		}
	}
	::std::size_t written_bytes{};
	auto scatter_sink = [&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t total_bytes) FAST_IO_HERBCEPTIONS_THROWS {
		details::scatter_write_all_bytes_fast_stream(outref, iov, n_iov);
		written_bytes = total_bytes;
	};
	::std::size_t written_elems{};
	if (details::try_parallel_serialize_imut_core<Config>(
			pool, *d.root_ptr(), d.max_depth(), d.strings_padded32(),
			d.borrow_pad32_begin(), d.borrow_pad32_limit(), opts,
			nullptr, nullptr, 0u, written_elems, __builtin_addressof(scatter_sink)))
	{
		return written_bytes;
	}
	write_to_device(outref, d, opts);
	return 0u;
}

template <typename Pool, typename OutStream, typename Config>
inline ::std::size_t
parallel_write_to_device(
	Pool &pool, OutStream &&out,
	basic_val<Config> const &root,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	decltype(auto) outref{::fast_io::operations::output_stream_ref(out)};
	using clean_ref = ::std::remove_cvref_t<decltype(outref)>;
	if constexpr (details::is_owned_scratch_obuffer_v<clean_ref>)
	{
		if constexpr (::std::same_as<typename clean_ref::output_char_type, char_type> &&
					  ::std::same_as<typename clean_ref::allocator_type, typename Config::allocator_type>)
		{
			if (outref.sptr != nullptr && outref.sptr->empty())
			{
				::std::size_t written{};
				if (details::try_parallel_serialize_imut_core<Config>(
						pool, root, 0u, false, nullptr, nullptr, opts,
						outref.sptr, nullptr, 0u, written))
				{
					return written * sizeof(char_type);
				}
			}
		}
	}
	::std::size_t written_bytes{};
	auto scatter_sink = [&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t total_bytes) FAST_IO_HERBCEPTIONS_THROWS {
		details::scatter_write_all_bytes_fast_stream(outref, iov, n_iov);
		written_bytes = total_bytes;
	};
	::std::size_t written_elems{};
	if (details::try_parallel_serialize_imut_core<Config>(
			pool, root, 0u, false, nullptr, nullptr, opts,
			nullptr, nullptr, 0u, written_elems, __builtin_addressof(scatter_sink)))
	{
		return written_bytes;
	}
	write_to_device(outref, root, opts);
	return 0u;
}

template <typename Pool, typename OutStream, typename Config>
inline ::std::size_t
parallel_write_to_device(
	Pool &pool, OutStream &&out,
	basic_ndjson_batch<Config> const &batch,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (requires { ::fast_io::operations::scheduler_is_single_threaded(pool); })
	{
		if (::fast_io::operations::scheduler_is_single_threaded(pool))
		{
			write_to_device(::std::forward<OutStream>(out), batch, opts);
			return 0u;
		}
	}
	decltype(auto) outref{::fast_io::operations::output_stream_ref(out)};
	return details::parallel_serialize_ndjson_batch_scatters<Config>(
		pool, batch, opts,
		[&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t) FAST_IO_HERBCEPTIONS_THROWS {
			details::scatter_write_all_bytes_fast_stream(outref, iov, n_iov);
		});
}

/// @brief Zero-Compaction Multi-Threaded Positioned (`P`) Writer (`native_file`, `obuf_file` via 1-shot `pwritev`)!
template <typename Pool, typename PosDev, ::fast_io::positioned_coordinate Pos, typename Config>
inline ::fast_io::intfpos_t
parallel_pwrite_to_device(
	Pool &pool, PosDev &&dev, Pos pos,
	basic_doc<Config> const &d,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	if (!d.has_root()) [[unlikely]]
	{
		throw_yyjson_error(errc::empty_content);
	}
	auto const [offset, sdir]{::fast_io::details::pin_pprint_endpoint_pair(dev, pos)};
	::std::size_t written_bytes{};
	auto scatter_sink = [&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t total_bytes) FAST_IO_HERBCEPTIONS_THROWS {
		if (n_iov != 0u)
		{
			::fast_io::operations::scatter_pwrite_all_bytes(
				dev, ::fast_io::fpos(offset, sdir), iov + 1u, n_iov);
		}
		written_bytes = total_bytes;
	};
	::std::size_t written_elems{};
	if (details::try_parallel_serialize_imut_core<Config>(
			pool, *d.root_ptr(), d.max_depth(), d.strings_padded32(),
			d.borrow_pad32_begin(), d.borrow_pad32_limit(), opts,
			nullptr, nullptr, 0u, written_elems, __builtin_addressof(scatter_sink)))
	{
		return ::fast_io::details::positioned_offset_step_add(offset, sdir, written_bytes);
	}
	return pwrite_to_device(dev, ::fast_io::fpos(offset, sdir), d, opts);
}

template <typename Pool, typename PosDev, ::fast_io::positioned_coordinate Pos, typename Config>
inline ::fast_io::intfpos_t
parallel_pwrite_to_device(
	Pool &pool, PosDev &&dev, Pos pos,
	basic_val<Config> const &root,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{::fast_io::details::pin_pprint_endpoint_pair(dev, pos)};
	::std::size_t written_bytes{};
	auto scatter_sink = [&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t total_bytes) FAST_IO_HERBCEPTIONS_THROWS {
		if (n_iov != 0u)
		{
			::fast_io::operations::scatter_pwrite_all_bytes(
				dev, ::fast_io::fpos(offset, sdir), iov + 1u, n_iov);
		}
		written_bytes = total_bytes;
	};
	::std::size_t written_elems{};
	if (details::try_parallel_serialize_imut_core<Config>(
			pool, root, 0u, false, nullptr, nullptr, opts,
			nullptr, nullptr, 0u, written_elems, __builtin_addressof(scatter_sink)))
	{
		return ::fast_io::details::positioned_offset_step_add(offset, sdir, written_bytes);
	}
	return pwrite_to_device(dev, ::fast_io::fpos(offset, sdir), root, opts);
}

template <typename Pool, typename PosDev, ::fast_io::positioned_coordinate Pos, typename Config>
inline ::fast_io::intfpos_t
parallel_pwrite_to_device(
	Pool &pool, PosDev &&dev, Pos pos,
	basic_ndjson_batch<Config> const &batch,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{::fast_io::details::pin_pprint_endpoint_pair(dev, pos)};
	if constexpr (requires { ::fast_io::operations::scheduler_is_single_threaded(pool); })
	{
		if (::fast_io::operations::scheduler_is_single_threaded(pool))
		{
			return pwrite_to_device(dev, ::fast_io::fpos(offset, sdir), batch, opts);
		}
	}
	::std::size_t const written_bytes{details::parallel_serialize_ndjson_batch_scatters<Config>(
		pool, batch, opts,
		[&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t) FAST_IO_HERBCEPTIONS_THROWS {
			if (n_iov != 0u)
			{
				::fast_io::operations::scatter_pwrite_all_bytes(
					dev, ::fast_io::fpos(offset, sdir), iov + 1u, n_iov);
			}
		})};
	return ::fast_io::details::positioned_offset_step_add(offset, sdir, written_bytes);
}

// --- Glass-Isolated `fast_io::io` `mnp::parallel` S / P / R ADL Hooks ---

template <typename Sched, ::fast_io::region_output_device Reg, typename Config>
inline ::std::size_t
parallel_rprint_item_define(
	Sched &sched, Reg &out_reg, ::std::size_t dst_offset,
	yyjson_out_manip_t<basic_doc<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_doc_to_region_core<true>(
		sched, out_reg, ::fast_io::mnp::beg(dst_offset), *m.ptr, m.opts);
}

template <typename Sched, ::fast_io::region_output_device Reg, typename Config>
inline ::std::size_t
parallel_rprint_item_define(
	Sched &sched, Reg &out_reg, ::std::size_t dst_offset,
	yyjson_out_manip_t<basic_val<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_val_to_region_core<true>(
		sched, out_reg, ::fast_io::mnp::beg(dst_offset), *m.ptr, m.opts);
}

template <typename Sched, ::fast_io::region_output_device Reg, typename Config>
inline ::std::size_t
parallel_rprint_item_define(
	Sched &sched, Reg &out_reg, ::std::size_t dst_offset,
	yyjson_out_manip_t<basic_ndjson_batch<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (requires { ::fast_io::operations::scheduler_is_single_threaded(sched); })
	{
		if (::fast_io::operations::scheduler_is_single_threaded(sched))
		{
			return ::fast_io::io::rprint<typename Config::char_type>(
				out_reg, ::fast_io::mnp::beg(dst_offset), m);
		}
	}
	return details::parallel_write_ndjson_to_region_core<Config, true>(
		sched, out_reg, ::fast_io::mnp::beg(dst_offset), *m.ptr, m.opts);
}

template <typename Sched, typename PosDev, typename Config>
	requires(::fast_io::positioned_byte_output_device<::std::remove_cvref_t<PosDev>>)
inline ::fast_io::intfpos_t
parallel_pprint_item_define(
	Sched &sched, PosDev &dev, ::fast_io::intfpos_t dst_offset,
	yyjson_out_manip_t<basic_doc<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_pwrite_to_device(sched, dev, ::fast_io::mnp::beg(dst_offset), *m.ptr, m.opts);
}

template <typename Sched, typename PosDev, typename Config>
	requires(::fast_io::positioned_byte_output_device<::std::remove_cvref_t<PosDev>>)
inline ::fast_io::intfpos_t
parallel_pprint_item_define(
	Sched &sched, PosDev &dev, ::fast_io::intfpos_t dst_offset,
	yyjson_out_manip_t<basic_val<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_pwrite_to_device(sched, dev, ::fast_io::mnp::beg(dst_offset), *m.ptr, m.opts);
}

template <typename Sched, typename PosDev, typename Config>
	requires(::fast_io::positioned_byte_output_device<::std::remove_cvref_t<PosDev>>)
inline ::fast_io::intfpos_t
parallel_pprint_item_define(
	Sched &sched, PosDev &dev, ::fast_io::intfpos_t dst_offset,
	yyjson_out_manip_t<basic_ndjson_batch<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_pwrite_to_device(sched, dev, ::fast_io::mnp::beg(dst_offset), *m.ptr, m.opts);
}

template <typename Sched, typename OutStream, typename Config>
	requires(::fast_io::operations::defines::has_output_or_io_stream_ref_define<::std::remove_cvref_t<OutStream>>)
inline void
parallel_print_item_define(
	Sched &sched, OutStream &out,
	yyjson_out_manip_t<basic_doc<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	(void)parallel_write_to_device(sched, out, *m.ptr, m.opts);
}

template <typename Sched, typename OutStream, typename Config>
	requires(::fast_io::operations::defines::has_output_or_io_stream_ref_define<::std::remove_cvref_t<OutStream>>)
inline void
parallel_print_item_define(
	Sched &sched, OutStream &out,
	yyjson_out_manip_t<basic_val<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	(void)parallel_write_to_device(sched, out, *m.ptr, m.opts);
}

template <typename Sched, typename OutStream, typename Config>
	requires(::fast_io::operations::defines::has_output_or_io_stream_ref_define<::std::remove_cvref_t<OutStream>>)
inline void
parallel_print_item_define(
	Sched &sched, OutStream &out,
	yyjson_out_manip_t<basic_ndjson_batch<Config>> m) FAST_IO_HERBCEPTIONS_THROWS
{
	(void)parallel_write_to_device(sched, out, *m.ptr, m.opts);
}

inline constexpr ::fast_io::open_mode default_read_file_open_mode{::fast_io::open_mode::in};
inline constexpr ::fast_io::open_mode default_write_file_open_mode{::fast_io::open_mode::out};
inline constexpr ::fast_io::perms default_file_perms{static_cast<::fast_io::perms>(436)};

namespace details
{

template <typename Target>
concept yyjson_file_writable_target =
	requires(Target const &t) { typename ::std::remove_cvref_t<Target>::config_type; };

template <typename AtEntry>
concept yyjson_open_file_at_entry =
	::std::same_as<::std::remove_cvref_t<AtEntry>, ::fast_io::native_at_entry> &&
	(requires(AtEntry e) { ::fast_io::native_io_observer{e.fd}; } || requires(AtEntry e) { ::fast_io::native_io_observer{e.handle}; });

template <typename AtEntry>
	requires yyjson_open_file_at_entry<AtEntry>
[[nodiscard]] inline constexpr ::fast_io::native_io_observer
at_entry_to_native_io_observer(AtEntry ent) noexcept
{
	if constexpr (requires { ::fast_io::native_io_observer{ent.fd}; })
	{
		return ::fast_io::native_io_observer{ent.fd};
	}
	else
	{
		return ::fast_io::native_io_observer{ent.handle};
	}
}

template <typename Config>
[[nodiscard]] inline basic_doc<Config>
read_doc_from_file_loader(::fast_io::native_file_loader const &loader, read_options opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename Config::char_type;
	opts.flags &= ~read_flag::borrow_strings;
#if !defined(_WIN32) && !defined(__MSDOS__) && (!defined(__wasm__) || defined(_WASI_EMULATED_MMAN)) && \
	!defined(_PICOLIBC__) && (!defined(__NEWLIB__) || defined(__CYGWIN__))
	::std::size_t const rsize{loader.size()};
	if ((rsize % sizeof(char_type)) != 0u) [[unlikely]]
	{
		throw_yyjson_error(errc::invalid_parameter);
	}
	char const *const raw_p{region_input_data_define(loader)};
	auto const *const first{raw_p != nullptr ? reinterpret_cast<char_type const *>(raw_p) : nullptr};
	auto const *const last{first != nullptr ? (first + (rsize / sizeof(char_type))) : nullptr};
	::std::size_t const pad_elems{first != nullptr ? (loader.padding_size() / sizeof(char_type)) : 0u};
	basic_doc<Config> d{};
	char_type const *consumed{};
	::std::size_t err_pos{};
	errc const ec{details::dispatch_read_doc_contiguous(first, last, d, opts, consumed, err_pos, pad_elems, pad_elems)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	return FAST_IO_YYJSON_HC_MOVE_RETURN(d);
#else
	return read<Config>(loader, opts);
#endif
}

template <typename Config, typename... LoaderArgs>
[[nodiscard]] inline ::fast_io::native_file_loader
open_padded_file_loader(LoaderArgs &&...args)
{
#if !defined(_WIN32) && !defined(__MSDOS__) && (!defined(__wasm__) || defined(_WASI_EMULATED_MMAN)) && \
	!defined(_PICOLIBC__) && (!defined(__NEWLIB__) || defined(__CYGWIN__))
	::fast_io::posix_mmap_options const mopts{PROT_READ, MAP_PRIVATE, ::fast_io::file_loader_extra_bytes{68u}};
	return ::fast_io::native_file_loader{mopts, ::std::forward<LoaderArgs>(args)...};
#else
	return ::fast_io::native_file_loader{::std::forward<LoaderArgs>(args)...};
#endif
}

} // namespace details

/// @brief Hosted zero-copy-mapped JSON file readers (`native_file_loader` + `+68B` zeroed SIMD sentinel),
///        mirroring `native_file_loader` / `native_file` construction (`path`, `at(dir)+path`, `drt(ent)`, `at(open_file)`, `io_kernel`).
template <typename Config = default_config, ::fast_io::constructible_to_os_c_str PathT>
[[nodiscard]] inline basic_doc<Config>
read_file(
	PathT const &filename,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const loader{details::open_padded_file_loader<Config>(filename, om | ::fast_io::open_mode::in, pm)};
	return details::read_doc_from_file_loader<Config>(loader, opts);
}

template <typename Config = default_config, ::fast_io::constructible_to_os_c_str PathT>
[[nodiscard]] inline basic_doc<Config>
read_file(
	::fast_io::native_at_entry ent,
	PathT const &filename,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const loader{details::open_padded_file_loader<Config>(ent, filename, om | ::fast_io::open_mode::in, pm)};
	return details::read_doc_from_file_loader<Config>(loader, opts);
}

template <typename Config = default_config>
[[nodiscard]] inline basic_doc<Config>
read_file(
	::fast_io::native_fs_dirent fsdirent,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const loader{details::open_padded_file_loader<Config>(fsdirent, om | ::fast_io::open_mode::in, pm)};
	return details::read_doc_from_file_loader<Config>(loader, opts);
}

template <typename Config = default_config>
	requires requires(::fast_io::native_at_entry e) { details::open_padded_file_loader<Config>(e); }
[[nodiscard]] inline basic_doc<Config>
read_file(::fast_io::native_at_entry open_file_ent, read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const loader{details::open_padded_file_loader<Config>(open_file_ent)};
	return details::read_doc_from_file_loader<Config>(loader, opts);
}

template <typename Config = default_config, ::fast_io::constructible_to_os_c_str PathT>
	requires requires(PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		details::open_padded_file_loader<Config>(::fast_io::io_kernel, p, om, pm);
	}
[[nodiscard]] inline basic_doc<Config>
read_file(
	::fast_io::io_kernel_t,
	PathT const &filename,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const loader{
		details::open_padded_file_loader<Config>(::fast_io::io_kernel, filename, om | ::fast_io::open_mode::in, pm)};
	return details::read_doc_from_file_loader<Config>(loader, opts);
}

template <typename Config = default_config, ::fast_io::constructible_to_os_c_str PathT>
	requires requires(::fast_io::native_at_entry e, PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		details::open_padded_file_loader<Config>(::fast_io::io_kernel, e, p, om, pm);
	}
[[nodiscard]] inline basic_doc<Config>
read_file(
	::fast_io::io_kernel_t,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const loader{
		details::open_padded_file_loader<Config>(::fast_io::io_kernel, ent, filename, om | ::fast_io::open_mode::in, pm)};
	return details::read_doc_from_file_loader<Config>(loader, opts);
}

/// @brief Hosted zero-copy-mapped multi-threaded JSON file readers (`native_file_loader` + `parallel_read`).
template <typename Config = default_config, typename Pool, ::fast_io::constructible_to_os_c_str PathT>
[[nodiscard]] inline basic_doc<Config>
parallel_read_file(
	Pool &pool,
	PathT const &filename,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	opts.flags &= ~read_flag::borrow_strings;
	auto const loader{details::open_padded_file_loader<Config>(filename, om | ::fast_io::open_mode::in, pm)};
	return parallel_read<Config>(pool, loader, opts);
}

template <typename Config = default_config, typename Pool, ::fast_io::constructible_to_os_c_str PathT>
[[nodiscard]] inline basic_doc<Config>
parallel_read_file(
	Pool &pool,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	opts.flags &= ~read_flag::borrow_strings;
	auto const loader{details::open_padded_file_loader<Config>(ent, filename, om | ::fast_io::open_mode::in, pm)};
	return parallel_read<Config>(pool, loader, opts);
}

template <typename Config = default_config, typename Pool>
[[nodiscard]] inline basic_doc<Config>
parallel_read_file(
	Pool &pool,
	::fast_io::native_fs_dirent fsdirent,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	opts.flags &= ~read_flag::borrow_strings;
	auto const loader{details::open_padded_file_loader<Config>(fsdirent, om | ::fast_io::open_mode::in, pm)};
	return parallel_read<Config>(pool, loader, opts);
}

template <typename Config = default_config, typename Pool>
	requires requires(::fast_io::native_at_entry e) { details::open_padded_file_loader<Config>(e); }
[[nodiscard]] inline basic_doc<Config>
parallel_read_file(
	Pool &pool,
	::fast_io::native_at_entry open_file_ent,
	read_options opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	opts.flags &= ~read_flag::borrow_strings;
	auto const loader{details::open_padded_file_loader<Config>(open_file_ent)};
	return parallel_read<Config>(pool, loader, opts);
}

template <typename Config = default_config, typename Pool, ::fast_io::constructible_to_os_c_str PathT>
	requires requires(PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		details::open_padded_file_loader<Config>(::fast_io::io_kernel, p, om, pm);
	}
[[nodiscard]] inline basic_doc<Config>
parallel_read_file(
	Pool &pool,
	::fast_io::io_kernel_t,
	PathT const &filename,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	opts.flags &= ~read_flag::borrow_strings;
	auto const loader{
		details::open_padded_file_loader<Config>(::fast_io::io_kernel, filename, om | ::fast_io::open_mode::in, pm)};
	return parallel_read<Config>(pool, loader, opts);
}

template <typename Config = default_config, typename Pool, ::fast_io::constructible_to_os_c_str PathT>
	requires requires(::fast_io::native_at_entry e, PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		details::open_padded_file_loader<Config>(::fast_io::io_kernel, e, p, om, pm);
	}
[[nodiscard]] inline basic_doc<Config>
parallel_read_file(
	Pool &pool,
	::fast_io::io_kernel_t,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	read_options opts = {},
	::fast_io::open_mode om = default_read_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	opts.flags &= ~read_flag::borrow_strings;
	auto const loader{
		details::open_padded_file_loader<Config>(::fast_io::io_kernel, ent, filename, om | ::fast_io::open_mode::in, pm)};
	return parallel_read<Config>(pool, loader, opts);
}

namespace details
{

template <typename CharT, typename InnerOut>
struct byte_counting_write_sink
{
	using output_char_type = CharT;
	InnerOut outref;
	::std::size_t *bytes_written_ptr{};
};

template <typename CharT, typename InnerOut>
inline constexpr byte_counting_write_sink<CharT, InnerOut>
output_stream_ref_define(byte_counting_write_sink<CharT, InnerOut> s) noexcept
{
	return s;
}

template <typename CharT, typename InnerOut>
inline constexpr void
write_all_overflow_define(byte_counting_write_sink<CharT, InnerOut> s, CharT const *first, CharT const *last)
{
	if (first != last)
	{
		::fast_io::operations::decay::write_all_bytes_decay_dispatch(
			s.outref,
			reinterpret_cast<::std::byte const *>(first),
			reinterpret_cast<::std::byte const *>(last));
		*s.bytes_written_ptr += static_cast<::std::size_t>(last - first) * sizeof(CharT);
	}
}

template <typename Target>
[[nodiscard]] inline typename Target::config_type::char_type *
emit_any_target_to_overstore_ptr(
	typename Target::config_type::char_type *dst,
	Target const &target,
	write_options const &opts,
	errc &ec) noexcept
{
	using config_t = typename Target::config_type;
	if constexpr (::std::same_as<Target, basic_doc<config_t>>)
	{
		return write_imut_doc_to_ptr<config_t, true>(dst, target, opts, ec);
	}
	else if constexpr (::std::same_as<Target, basic_val<config_t>>)
	{
		return write_imut_val_to_ptr<config_t, true>(dst, target, opts, ec);
	}
	else if constexpr (::std::same_as<Target, basic_ndjson_batch<config_t>>)
	{
		return emit_ndjson_batch_to_ptr<config_t, true>(dst, target, opts, ec);
	}
	else if constexpr (::std::same_as<Target, basic_mut_val<config_t>>)
	{
		return write_mut_val_to_ptr<config_t>(dst, target, opts, ec);
	}
	else
	{
		return write_mut_val_to_ptr<config_t>(dst, *target.root_ptr(), opts, ec);
	}
}

template <typename Target>
[[nodiscard]] inline ::std::size_t
compute_any_target_write_bound_elems(Target const &target, write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using target_t = ::std::remove_cvref_t<Target>;
	using config_t = typename target_t::config_type;
	if constexpr (::std::same_as<target_t, basic_doc<config_t>>)
	{
		if (!target.has_root()) [[unlikely]]
		{
			throw_yyjson_error(errc::empty_content);
		}
		return compute_imut_doc_write_bound(target, opts);
	}
	else if constexpr (::std::same_as<target_t, basic_val<config_t>>)
	{
		return compute_imut_write_bound(target, opts);
	}
	else if constexpr (::std::same_as<target_t, basic_ndjson_batch<config_t>>)
	{
		return compute_ndjson_batch_total_bound(target, opts);
	}
	else if constexpr (::std::same_as<target_t, basic_mut_val<config_t>>)
	{
		return opts.leading_spaces + 16u + compute_mut_write_bound_rec(target, opts, 0u);
	}
	else
	{
		auto const *rp{target.root_ptr()};
		if (rp == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::empty_content);
		}
		return opts.leading_spaces + 16u + compute_mut_write_bound_rec(*rp, opts, 0u);
	}
}

/// @brief Core serialize-before-open file writer engine shared by all `write_file` overloads
///        (`path`, `at(dir)+path`, `drt(ent)`, `io_kernel`, `io_dup`, `io_temp`, `file_factory`, `native_file &&`, `native_io_observer`)!
///        `sink_action` is invoked ONLY AFTER serialization succeeds (for `<= 32 MiB`) or to provide the sink for `> 32 MiB` streaming.
template <typename OpenAndWriteContigFn, typename OpenAndStreamFn, typename Target>
inline ::std::size_t
write_file_core_dispatch(
	OpenAndWriteContigFn &&write_contig_fn,
	OpenAndStreamFn &&stream_fn,
	Target const &target,
	write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using target_t = ::std::remove_cvref_t<Target>;
	using config_t = typename target_t::config_type;
	using char_type = typename config_t::char_type;

	::std::size_t const bound_elems{compute_any_target_write_bound_elems(target, opts)};
	constexpr ::std::size_t stack_elems{(16384u / sizeof(char_type)) != 0u ? (16384u / sizeof(char_type)) : 64u};
	if (bound_elems <= stack_elems)
	{
		char_type stack_buf[stack_elems + 32u];
		errc ec{errc::ok};
		char_type *const end{emit_any_target_to_overstore_ptr(stack_buf, target, opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(ec);
		}
		::std::size_t const exact_bytes{static_cast<::std::size_t>(end - stack_buf) * sizeof(char_type)};
		write_contig_fn(reinterpret_cast<::std::byte const *>(stack_buf), exact_bytes);
		return exact_bytes;
	}

	::std::size_t const bound_bytes{
		::fast_io::details::intrinsics::mul_or_overflow_die(bound_elems, sizeof(char_type))};
	if (bound_bytes <= 33554432u)
	{
		typed_scratch_buffer_guard<typename config_t::allocator_type, char_type> buf(bound_elems + 32u);
		if (buf.ptr == nullptr) [[unlikely]]
		{
			throw_yyjson_error(errc::memory_allocation);
		}
		errc ec{errc::ok};
		char_type *const end{emit_any_target_to_overstore_ptr(buf.ptr, target, opts, ec)};
		if (ec != errc::ok) [[unlikely]]
		{
			throw_yyjson_error(ec);
		}
		::std::size_t const exact_bytes{static_cast<::std::size_t>(end - buf.ptr) * sizeof(char_type)};
		write_contig_fn(reinterpret_cast<::std::byte const *>(buf.ptr), exact_bytes);
		return exact_bytes;
	}

	// Giant (> 32 MiB) JSON / NDJSON output: stream through a bounded 2 MiB window!
	if constexpr (sizeof(char_type) == 1u &&
				  (::std::same_as<target_t, basic_doc<config_t>> || ::std::same_as<target_t, basic_val<config_t>>))
	{
		auto const &root_ref{[&]() noexcept -> basic_val<config_t> const & {
			if constexpr (::std::same_as<target_t, basic_doc<config_t>>)
			{
				return *target.root_ptr();
			}
			else
			{
				return target;
			}
		}()};
		if (can_use_fast_stream_imut_val(root_ref, opts))
		{
			typed_scratch_buffer_guard<typename config_t::allocator_type, char_type> win(2097152u);
			if (win.ptr == nullptr) [[unlikely]]
			{
				throw_yyjson_error(errc::memory_allocation);
			}
			bool all_pad32{false};
			char_type const *b_beg{nullptr};
			char_type const *b_lim{nullptr};
			if constexpr (::std::same_as<target_t, basic_doc<config_t>>)
			{
				all_pad32 = target.strings_padded32();
				b_beg = target.borrow_pad32_begin();
				b_lim = target.borrow_pad32_limit();
			}
			::std::size_t written_bytes{};
			stream_fn([&](auto &out_ref) FAST_IO_HERBCEPTIONS_THROWS {
				byte_counting_write_sink<char_type, ::std::remove_cvref_t<decltype(out_ref)>> sink{
					out_ref, __builtin_addressof(written_bytes)};
				stream_imut_val_to_window_sink(sink, win.ptr, win.cap, root_ref, all_pad32, b_beg, b_lim, opts);
			});
			return written_bytes;
		}
	}
	if constexpr (::std::same_as<target_t, basic_ndjson_batch<config_t>>)
	{
		::std::size_t written_bytes{};
		stream_fn([&](auto &out_ref) FAST_IO_HERBCEPTIONS_THROWS {
			byte_counting_write_sink<char_type, ::std::remove_cvref_t<decltype(out_ref)>> sink{
				out_ref, __builtin_addressof(written_bytes)};
			print_define(::fast_io::io_reserve_type<char_type, yyjson_out_manip_t<target_t>>,
						 sink, yyjson_out_manip_t<target_t>{__builtin_addressof(target), opts});
		});
		return written_bytes;
	}

	typed_scratch_buffer_guard<typename config_t::allocator_type, char_type> buf(bound_elems + 32u);
	if (buf.ptr == nullptr) [[unlikely]]
	{
		throw_yyjson_error(errc::memory_allocation);
	}
	errc ec{errc::ok};
	char_type *const end{emit_any_target_to_overstore_ptr(buf.ptr, target, opts, ec)};
	if (ec != errc::ok) [[unlikely]]
	{
		throw_yyjson_error(ec);
	}
	::std::size_t const exact_bytes{static_cast<::std::size_t>(end - buf.ptr) * sizeof(char_type)};
	write_contig_fn(reinterpret_cast<::std::byte const *>(buf.ptr), exact_bytes);
	return exact_bytes;
}

template <typename OpenFileFn, typename Target>
inline ::std::size_t
write_file_with_opener(OpenFileFn &&open_nf, Target const &target, write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	return write_file_core_dispatch(
		[&](::std::byte const *ptr, ::std::size_t nbytes) {
			::fast_io::native_file nf{open_nf()};
			if (nbytes != 0u)
			{
				::fast_io::operations::write_all_bytes(nf, ptr, ptr + nbytes);
			}
			nf.close();
		},
		[&](auto &&emit_to_ref) FAST_IO_HERBCEPTIONS_THROWS {
			::fast_io::native_file nf{open_nf()};
			decltype(auto) nf_ref{::fast_io::operations::output_stream_ref(nf)};
			emit_to_ref(nf_ref);
			nf.close();
		},
		target, opts);
}

template <typename Target>
inline ::std::size_t
write_file_to_observer(::fast_io::native_io_observer iob, Target const &target, write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	return write_file_core_dispatch(
		[&](::std::byte const *ptr, ::std::size_t nbytes) {
			if (nbytes != 0u)
			{
				::fast_io::operations::write_all_bytes(iob, ptr, ptr + nbytes);
			}
		},
		[&](auto &&emit_to_ref) FAST_IO_HERBCEPTIONS_THROWS {
			decltype(auto) nf_ref{::fast_io::operations::output_stream_ref(iob)};
			emit_to_ref(nf_ref);
		},
		target, opts);
}

template <typename Pool, typename ScatterEmitFn, typename FallbackWriteFn, typename Target>
inline ::std::size_t
parallel_write_file_core_dispatch(
	Pool &pool,
	ScatterEmitFn &&scatter_emit_fn,
	FallbackWriteFn &&fallback_fn,
	Target const &target,
	write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using target_t = ::std::remove_cvref_t<Target>;
	using config_t = typename target_t::config_type;

	if constexpr (::std::same_as<target_t, basic_doc<config_t>>)
	{
		if (!target.has_root()) [[unlikely]]
		{
			throw_yyjson_error(errc::empty_content);
		}
		::std::size_t written_bytes{};
		auto scatter_sink = [&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t total_bytes) FAST_IO_HERBCEPTIONS_THROWS {
			scatter_emit_fn(iov, n_iov);
			written_bytes = total_bytes;
		};
		::std::size_t written_elems{};
		if (try_parallel_serialize_imut_core<config_t>(
				pool, *target.root_ptr(), target.max_depth(), target.strings_padded32(),
				target.borrow_pad32_begin(), target.borrow_pad32_limit(), opts,
				nullptr, nullptr, 0u, written_elems, __builtin_addressof(scatter_sink)))
		{
			return written_bytes;
		}
		return fallback_fn();
	}
	else if constexpr (::std::same_as<target_t, basic_val<config_t>>)
	{
		::std::size_t written_bytes{};
		auto scatter_sink = [&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t total_bytes) FAST_IO_HERBCEPTIONS_THROWS {
			scatter_emit_fn(iov, n_iov);
			written_bytes = total_bytes;
		};
		::std::size_t written_elems{};
		if (try_parallel_serialize_imut_core<config_t>(
				pool, target, 0u, false, nullptr, nullptr, opts,
				nullptr, nullptr, 0u, written_elems, __builtin_addressof(scatter_sink)))
		{
			return written_bytes;
		}
		return fallback_fn();
	}
	else if constexpr (::std::same_as<target_t, basic_ndjson_batch<config_t>>)
	{
		if constexpr (requires { ::fast_io::operations::scheduler_is_single_threaded(pool); })
		{
			if (::fast_io::operations::scheduler_is_single_threaded(pool))
			{
				return fallback_fn();
			}
		}
		return parallel_serialize_ndjson_batch_scatters<config_t>(
			pool, target, opts,
			[&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov, ::std::size_t) FAST_IO_HERBCEPTIONS_THROWS {
				scatter_emit_fn(iov, n_iov);
			});
	}
	else
	{
		return fallback_fn();
	}
}

template <typename Pool, typename OpenFileFn, typename Target>
inline ::std::size_t
parallel_write_file_with_opener(
	Pool &pool, OpenFileFn &&open_nf, Target const &target, write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_write_file_core_dispatch(
		pool,
		[&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov) FAST_IO_HERBCEPTIONS_THROWS {
			::fast_io::native_file nf{open_nf()};
			if (n_iov != 0u)
			{
				decltype(auto) nf_ref{::fast_io::operations::output_stream_ref(nf)};
				scatter_write_all_bytes_fast_stream(nf_ref, iov, n_iov);
			}
			nf.close();
		},
		[&]() FAST_IO_HERBCEPTIONS_THROWS -> ::std::size_t {
			return write_file_with_opener(open_nf, target, opts);
		},
		target, opts);
}

template <typename Pool, typename Target>
inline ::std::size_t
parallel_write_file_to_observer(
	Pool &pool, ::fast_io::native_io_observer iob, Target const &target, write_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_write_file_core_dispatch(
		pool,
		[&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov) FAST_IO_HERBCEPTIONS_THROWS {
			if (n_iov != 0u)
			{
				decltype(auto) nf_ref{::fast_io::operations::output_stream_ref(iob)};
				scatter_write_all_bytes_fast_stream(nf_ref, iov, n_iov);
			}
		},
		[&]() FAST_IO_HERBCEPTIONS_THROWS -> ::std::size_t {
			return write_file_to_observer(iob, target, opts);
		},
		target, opts);
}

} // namespace details

/// @brief Hosted ultra-low-latency atomic-on-serialize-error JSON file writers!
///        Mirrors `fast_io::native_file` construction patterns:
///        - Path (`filename`, optional `write_options`, `open_mode`, `perms`),
///        - Directory-relative `at(...)` (`native_at_entry` from `at(dir)` / `at_fdcwd()` + `filename`),
///        - Directory entry `drt(...)` (`native_fs_dirent`),
///        - NT kernel object namespace (`io_kernel` + `filename` or `io_kernel` + `at(dir)` + `filename`),
///        - Anonymous temporary file (`io_temp` -> returns rewound `native_file`),
///        - Duplicated handle (`io_dup`, `native_io_observer`),
///        - Owned file factory (`native_file::file_factory_type &&`) & moved `native_file &&`,
///        - Non-owning open handle (`native_io_observer` / `at(open_file)`).
///        Serializes in user space (`<= 16 KiB` stack / `<= 32 MiB` TLS hot scratch) BEFORE opening the OS file
///        (so serialization errors never truncate or create files), and caps RAM at `2 MiB` for `> 32 MiB` files!

// 1. Path (`filename`)
template <::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	PathT const &filename,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::write_file_with_opener(
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{filename, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	PathT const &filename,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return write_file(filename, target, write_options{}, om, pm);
}

// 2. Directory-relative `at(...)` (`native_at_entry` + `filename`)
template <::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	::fast_io::native_at_entry ent,
	PathT const &filename,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::write_file_with_opener(
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{ent, filename, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	::fast_io::native_at_entry ent,
	PathT const &filename,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return write_file(ent, filename, target, write_options{}, om, pm);
}

// 3. Directory iterator entry `drt(...)` (`native_fs_dirent`)
template <details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	::fast_io::native_fs_dirent fsdirent,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::write_file_with_opener(
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{fsdirent, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	::fast_io::native_fs_dirent fsdirent,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return write_file(fsdirent, target, write_options{}, om, pm);
}

// 4. NT kernel object namespace (`io_kernel` + path / `io_kernel` + `at(dir)` + path)
template <::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
	requires requires(PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		::fast_io::native_file{::fast_io::io_kernel, p, om, pm};
	}
inline ::std::size_t
write_file(
	::fast_io::io_kernel_t,
	PathT const &filename,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::write_file_with_opener(
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{::fast_io::io_kernel, filename, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
	requires requires(PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		::fast_io::native_file{::fast_io::io_kernel, p, om, pm};
	}
inline ::std::size_t
write_file(
	::fast_io::io_kernel_t,
	PathT const &filename,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return write_file(::fast_io::io_kernel, filename, target, write_options{}, om, pm);
}

template <::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
	requires requires(::fast_io::native_at_entry e, PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		::fast_io::native_file{::fast_io::io_kernel, e, p, om, pm};
	}
inline ::std::size_t
write_file(
	::fast_io::io_kernel_t,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::write_file_with_opener(
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{::fast_io::io_kernel, ent, filename, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
	requires requires(::fast_io::native_at_entry e, PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		::fast_io::native_file{::fast_io::io_kernel, e, p, om, pm};
	}
inline ::std::size_t
write_file(
	::fast_io::io_kernel_t,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return write_file(::fast_io::io_kernel, ent, filename, target, write_options{}, om, pm);
}

// 5. Anonymous OS temporary file (`io_temp`) -> returns ready-to-read `native_file` rewound to offset 0!
template <details::yyjson_file_writable_target Target>
	requires requires { ::fast_io::native_file{::fast_io::io_temp}; }
[[nodiscard]] inline ::fast_io::native_file
write_file(::fast_io::io_temp_t, Target const &target, write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::native_file out_nf{};
	(void)details::write_file_core_dispatch(
		[&](::std::byte const *ptr, ::std::size_t nbytes) {
			out_nf = ::fast_io::native_file{::fast_io::io_temp};
			if (nbytes != 0u)
			{
				::fast_io::operations::write_all_bytes(out_nf, ptr, ptr + nbytes);
			}
			(void)::fast_io::operations::io_stream_seek_bytes(out_nf, 0, ::fast_io::seekdir::beg);
		},
		[&](auto &&emit_to_ref) FAST_IO_HERBCEPTIONS_THROWS {
			out_nf = ::fast_io::native_file{::fast_io::io_temp};
			decltype(auto) nf_ref{::fast_io::operations::output_stream_ref(out_nf)};
			emit_to_ref(nf_ref);
			(void)::fast_io::operations::io_stream_seek_bytes(out_nf, 0, ::fast_io::seekdir::beg);
		},
		target, opts);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(out_nf);
}

// 6. Duplicated OS handle (`io_dup`, `native_io_observer`) — writes and closes the duplicate while preserving `iob`!
template <details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	::fast_io::io_dup_t,
	::fast_io::native_io_observer iob,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::write_file_with_opener(
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{::fast_io::io_dup, iob};
		},
		target, opts);
}

// 7. File factory (`native_file::file_factory_type &&`) & moved `native_file &&` — takes ownership, writes, closes!
template <details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	typename ::fast_io::native_file::file_factory_type &&factory,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::native_file nf{::std::move(factory)};
	::std::size_t const n{details::write_file_to_observer(nf, target, opts)};
	nf.close();
	return n;
}

template <details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	::fast_io::native_file &&nf,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::native_file owned{::std::move(nf)};
	::std::size_t const n{details::write_file_to_observer(owned, target, opts)};
	owned.close();
	return n;
}

// 8. Non-owning open handle (`native_io_observer` / `at(open_file)`) — writes without closing!
template <details::yyjson_file_writable_target Target>
inline ::std::size_t
write_file(
	::fast_io::native_io_observer iob,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::write_file_to_observer(iob, target, opts);
}

template <details::yyjson_file_writable_target Target>
	requires details::yyjson_open_file_at_entry<::fast_io::native_at_entry>
inline ::std::size_t
write_file(
	::fast_io::native_at_entry open_file_ent,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::write_file_to_observer(details::at_entry_to_native_io_observer(open_file_ent), target, opts);
}

/// @brief Hosted zero-compaction multi-threaded JSON / NDJSON file writers:
///        Serializes across 32 workers **BEFORE** opening `native_file`, then flushes all slices in ONE `writev` syscall!
///        Mirrors all `write_file` / `native_file` construction forms (`path`, `at(dir)+path`, `drt(ent)`, `io_kernel`,
///        `io_temp`, `io_dup`, `file_factory`, `native_file &&`, `native_io_observer`, `at(open_file)`).

// 1. Path (`filename`)
template <typename Pool, ::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	PathT const &filename,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_file_with_opener(
		pool,
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{filename, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <typename Pool, ::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	PathT const &filename,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_write_file(pool, filename, target, write_options{}, om, pm);
}

// 2. Directory-relative `at(...)` (`native_at_entry` + `filename`)
template <typename Pool, ::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_file_with_opener(
		pool,
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{ent, filename, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <typename Pool, ::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_write_file(pool, ent, filename, target, write_options{}, om, pm);
}

// 3. Directory iterator entry `drt(...)` (`native_fs_dirent`)
template <typename Pool, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::native_fs_dirent fsdirent,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_file_with_opener(
		pool,
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{fsdirent, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <typename Pool, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::native_fs_dirent fsdirent,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_write_file(pool, fsdirent, target, write_options{}, om, pm);
}

// 4. NT kernel object namespace (`io_kernel`)
template <typename Pool, ::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
	requires requires(PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		::fast_io::native_file{::fast_io::io_kernel, p, om, pm};
	}
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::io_kernel_t,
	PathT const &filename,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_file_with_opener(
		pool,
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{::fast_io::io_kernel, filename, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <typename Pool, ::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
	requires requires(PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		::fast_io::native_file{::fast_io::io_kernel, p, om, pm};
	}
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::io_kernel_t,
	PathT const &filename,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_write_file(pool, ::fast_io::io_kernel, filename, target, write_options{}, om, pm);
}

template <typename Pool, ::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
	requires requires(::fast_io::native_at_entry e, PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		::fast_io::native_file{::fast_io::io_kernel, e, p, om, pm};
	}
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::io_kernel_t,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	Target const &target,
	write_options const &opts = {},
	::fast_io::open_mode om = default_write_file_open_mode,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_file_with_opener(
		pool,
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{::fast_io::io_kernel, ent, filename, om | ::fast_io::open_mode::out, pm};
		},
		target, opts);
}

template <typename Pool, ::fast_io::constructible_to_os_c_str PathT, details::yyjson_file_writable_target Target>
	requires requires(::fast_io::native_at_entry e, PathT const &p, ::fast_io::open_mode om, ::fast_io::perms pm) {
		::fast_io::native_file{::fast_io::io_kernel, e, p, om, pm};
	}
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::io_kernel_t,
	::fast_io::native_at_entry ent,
	PathT const &filename,
	Target const &target,
	::fast_io::open_mode om,
	::fast_io::perms pm = default_file_perms) FAST_IO_HERBCEPTIONS_THROWS
{
	return parallel_write_file(pool, ::fast_io::io_kernel, ent, filename, target, write_options{}, om, pm);
}

// 5. Anonymous OS temporary file (`io_temp`) -> returns ready-to-read rewound `native_file`!
template <typename Pool, details::yyjson_file_writable_target Target>
	requires requires { ::fast_io::native_file{::fast_io::io_temp}; }
[[nodiscard]] inline ::fast_io::native_file
parallel_write_file(
	Pool &pool,
	::fast_io::io_temp_t,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::native_file out_nf{};
	(void)details::parallel_write_file_core_dispatch(
		pool,
		[&](::fast_io::io_scatter_t *iov, ::std::size_t n_iov) FAST_IO_HERBCEPTIONS_THROWS {
			out_nf = ::fast_io::native_file{::fast_io::io_temp};
			if (n_iov != 0u)
			{
				decltype(auto) nf_ref{::fast_io::operations::output_stream_ref(out_nf)};
				details::scatter_write_all_bytes_fast_stream(nf_ref, iov, n_iov);
			}
			(void)::fast_io::operations::io_stream_seek_bytes(out_nf, 0, ::fast_io::seekdir::beg);
		},
		[&]() FAST_IO_HERBCEPTIONS_THROWS -> ::std::size_t {
			out_nf = write_file(::fast_io::io_temp, target, opts);
			return 0u;
		},
		target, opts);
	return FAST_IO_YYJSON_HC_MOVE_RETURN(out_nf);
}

// 6. Duplicated OS handle (`io_dup`, `native_io_observer`)
template <typename Pool, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::io_dup_t,
	::fast_io::native_io_observer iob,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_file_with_opener(
		pool,
		[&]() -> ::fast_io::native_file {
			return ::fast_io::native_file{::fast_io::io_dup, iob};
		},
		target, opts);
}

// 7. File factory & moved `native_file &&`
template <typename Pool, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	typename ::fast_io::native_file::file_factory_type &&factory,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::native_file nf{::std::move(factory)};
	::std::size_t const n{details::parallel_write_file_to_observer(pool, nf, target, opts)};
	nf.close();
	return n;
}

template <typename Pool, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::native_file &&nf,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::native_file owned{::std::move(nf)};
	::std::size_t const n{details::parallel_write_file_to_observer(pool, owned, target, opts)};
	owned.close();
	return n;
}

// 8. Non-owning open handle (`native_io_observer` / `at(open_file)`)
template <typename Pool, details::yyjson_file_writable_target Target>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::native_io_observer iob,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_file_to_observer(pool, iob, target, opts);
}

template <typename Pool, details::yyjson_file_writable_target Target>
	requires details::yyjson_open_file_at_entry<::fast_io::native_at_entry>
inline ::std::size_t
parallel_write_file(
	Pool &pool,
	::fast_io::native_at_entry open_file_ent,
	Target const &target,
	write_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::parallel_write_file_to_observer(
		pool, details::at_entry_to_native_io_observer(open_file_ent), target, opts);
}

#endif // HOSTED

} // namespace fast_io::yyjson

// ============================================================================
// Public `fast_io::manipulators` (`mnp::*` & `mnp::*_get`) Extensions
// (100% glass-isolated: present ONLY when `<fast_io_driver/yyjson.h>` is included!)
// ============================================================================

namespace fast_io::manipulators
{

/// @brief General JSON output manipulator with full `yyjson::write_options`.
template <typename Target>
	requires requires(Target const &t) { ::fast_io::yyjson::print_alias_define(::fast_io::io_alias, t); }
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_out_manip_t<::std::remove_cvref_t<Target>>
yyjson_out(Target const &target, ::fast_io::yyjson::write_options opts = {}) noexcept
{
	return {__builtin_addressof(target), opts};
}

/// @brief Pretty-prints JSON with configurable `indent_spaces`, `leading_spaces` ("换行的前置空格"), and `newline_at_end` ("换行输出").
template <typename Target>
	requires requires(Target const &t) { ::fast_io::yyjson::print_alias_define(::fast_io::io_alias, t); }
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_out_manip_t<::std::remove_cvref_t<Target>>
yyjson_pretty(
	Target const &target,
	::std::uint_least16_t indent_spaces = 4u,
	::std::uint_least16_t leading_spaces = 0u,
	bool newline_at_end = false) noexcept
{
	::fast_io::yyjson::write_options opts{};
	opts.flags = ::fast_io::yyjson::write_flag::pretty |
				 (newline_at_end ? ::fast_io::yyjson::write_flag::newline_at_end : ::fast_io::yyjson::write_flag::noflag);
	opts.indent_spaces = static_cast<::std::uint_least8_t>(indent_spaces > 255u ? 255u : indent_spaces);
	opts.leading_spaces = leading_spaces;
	return {__builtin_addressof(target), opts};
}

/// @brief Pretty-prints JSON using tab (`\t`) indentation plus optional `leading_spaces` and `newline_at_end`.
template <typename Target>
	requires requires(Target const &t) { ::fast_io::yyjson::print_alias_define(::fast_io::io_alias, t); }
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_out_manip_t<::std::remove_cvref_t<Target>>
yyjson_tabs(
	Target const &target,
	::std::uint_least16_t leading_spaces = 0u,
	bool newline_at_end = false) noexcept
{
	::fast_io::yyjson::write_options opts{};
	opts.flags = ::fast_io::yyjson::write_flag::pretty_tabs |
				 (newline_at_end ? ::fast_io::yyjson::write_flag::newline_at_end : ::fast_io::yyjson::write_flag::noflag);
	opts.leading_spaces = leading_spaces;
	return {__builtin_addressof(target), opts};
}

/// @brief Minified JSON output with optional `leading_spaces` and `newline_at_end`.
template <typename Target>
	requires requires(Target const &t) { ::fast_io::yyjson::print_alias_define(::fast_io::io_alias, t); }
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_out_manip_t<::std::remove_cvref_t<Target>>
yyjson_minify(
	Target const &target,
	::std::uint_least16_t leading_spaces = 0u,
	bool newline_at_end = false) noexcept
{
	::fast_io::yyjson::write_options opts{};
	opts.flags = newline_at_end ? ::fast_io::yyjson::write_flag::newline_at_end : ::fast_io::yyjson::write_flag::noflag;
	opts.leading_spaces = leading_spaces;
	return {__builtin_addressof(target), opts};
}

/// @brief NDJSON / JSON-Lines record manipulator (minified + trailing `\n`).
template <typename Target>
	requires requires(Target const &t) { ::fast_io::yyjson::print_alias_define(::fast_io::io_alias, t); }
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_out_manip_t<::std::remove_cvref_t<Target>>
yyjson_ndjson(Target const &target) noexcept
{
	::fast_io::yyjson::write_options opts{};
	opts.version = ::fast_io::yyjson::spec::ndjson;
	opts.flags = ::fast_io::yyjson::write_flag::newline_at_end;
	return {__builtin_addressof(target), opts};
}

/// @brief JSON dialect / version-controlled output manipulator (`rfc8259`, `jsonc`, `json5`, `ndjson`).
template <typename Target>
	requires requires(Target const &t) { ::fast_io::yyjson::print_alias_define(::fast_io::io_alias, t); }
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_out_manip_t<::std::remove_cvref_t<Target>>
yyjson_ver(Target const &target, ::fast_io::yyjson::spec ver, ::fast_io::yyjson::write_flag extra = ::fast_io::yyjson::write_flag::noflag) noexcept
{
	::fast_io::yyjson::write_options opts{};
	opts.version = ver;
	opts.flags = extra;
	return {__builtin_addressof(target), opts};
}

/// @brief Direct zero-DOM C++ value -> JSON output manipulator (`u8..u128`, `f8..f128`, `dec32..dec128`, `bigint`, strings, ranges, maps).
template <typename T>
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_direct_manip_t<::std::remove_cvref_t<T>>
yyjson_direct(T const &val, ::fast_io::yyjson::write_options opts = {}) noexcept
{
	return {__builtin_addressof(val), opts};
}

// --- Input / Scan `*_get` Manipulators ---

/// @brief General JSON scan manipulator (`mnp::yyjson_get(doc, opts)`). Defaults `stop_when_done` for stream composition.
template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_get_manip_t<Config>
yyjson_get(::fast_io::yyjson::basic_doc<Config> &d, ::fast_io::yyjson::read_options opts = {}) noexcept
{
	opts.flags |= ::fast_io::yyjson::read_flag::stop_when_done;
	return {__builtin_addressof(d), opts};
}

/// @brief Strict full-input JSON scan manipulator rejecting any trailing non-whitespace tokens (`!stop_when_done`).
template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_get_manip_t<Config>
yyjson_exact_get(::fast_io::yyjson::basic_doc<Config> &d, ::fast_io::yyjson::read_options opts = {}) noexcept
{
	opts.flags &= ~::fast_io::yyjson::read_flag::stop_when_done;
	return {__builtin_addressof(d), opts};
}

/// @brief Zero-copy string-borrowing scan manipulator for `parse_by_scan`, `rscan`, or `mmap` regions!
template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_get_manip_t<Config>
yyjson_borrow_get(::fast_io::yyjson::basic_doc<Config> &d, ::fast_io::yyjson::read_options opts = {}) noexcept
{
	opts.flags |= ::fast_io::yyjson::read_flag::borrow_strings | ::fast_io::yyjson::read_flag::stop_when_done;
	return {__builtin_addressof(d), opts};
}

/// @brief JSONC scan manipulator (ignores `//` and `/* */` comments, allows trailing commas & UTF-8 BOM).
template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_get_manip_t<Config>
jsonc_get(::fast_io::yyjson::basic_doc<Config> &d) noexcept
{
	::fast_io::yyjson::read_options opts{};
	opts.version = ::fast_io::yyjson::spec::jsonc;
	opts.flags = ::fast_io::yyjson::read_flag::jsonc | ::fast_io::yyjson::read_flag::stop_when_done;
	return {__builtin_addressof(d), opts};
}

/// @brief Full JSON5 scan manipulator (comments, trailing commas, `'...'`, unquoted keys, `0x...`, `Infinity`/`NaN`).
template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_get_manip_t<Config>
json5_get(::fast_io::yyjson::basic_doc<Config> &d) noexcept
{
	::fast_io::yyjson::read_options opts{};
	opts.version = ::fast_io::yyjson::spec::json5;
	opts.flags = ::fast_io::yyjson::read_flag::json5 | ::fast_io::yyjson::read_flag::stop_when_done;
	return {__builtin_addressof(d), opts};
}

/// @brief NDJSON / JSON-Lines record scan manipulator.
template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_get_manip_t<Config>
ndjson_get(::fast_io::yyjson::basic_doc<Config> &d) noexcept
{
	::fast_io::yyjson::read_options opts{};
	opts.version = ::fast_io::yyjson::spec::ndjson;
	opts.flags = ::fast_io::yyjson::read_flag::stop_when_done;
	return {__builtin_addressof(d), opts};
}

/// @brief Deferred / Lazy Subtree scan manipulator: parses top levels up to `lazy_depth`, deferring deeper `{...}` / `[...]` as `raw_subtree`!
template <typename Config>
[[nodiscard]] inline constexpr ::fast_io::yyjson::yyjson_get_manip_t<Config>
yyjson_lazy_get(::fast_io::yyjson::basic_doc<Config> &d, ::std::size_t lazy_depth = 1u, bool borrow = false) noexcept
{
	::fast_io::yyjson::read_options opts{};
	opts.lazy_depth = lazy_depth;
	opts.flags = ::fast_io::yyjson::read_flag::lazy_subtree | ::fast_io::yyjson::read_flag::stop_when_done |
				 (borrow ? ::fast_io::yyjson::read_flag::borrow_strings : ::fast_io::yyjson::read_flag::noflag);
	return {__builtin_addressof(d), opts};
}

} // namespace fast_io::manipulators

#ifdef FAST_IO_YYJSON_HAS_TLS_WRITE_SCRATCH
#undef FAST_IO_YYJSON_HAS_TLS_WRITE_SCRATCH
#endif
