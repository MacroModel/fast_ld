#pragma once

namespace fast_io
{

struct scan_string_context
{
	bool copying{};
};

namespace details
{

template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type const *
scan_string_find_c_space_fast(char_type const *first, char_type const *last) noexcept
{
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__INTEL_COMPILER) &&            \
	(defined(__SSE2__) || defined(__x86_64__) || defined(_M_AMD64) || defined(_M_X64)) && \
	!(defined(__arm64ec__) || defined(_M_ARM64EC))
	FAST_IO_IF_NOT_CONSTEVAL
	{
		if constexpr (sizeof(char_type) == 1u && ::fast_io::details::is_ascii<char_type>)
		{
			if (static_cast<::std::size_t>(last - first) >= 16u) [[likely]]
			{
				using namespace ::fast_io::intrinsics;
				x86_64_v16qu chunk;
				__builtin_memcpy(__builtin_addressof(chunk), first, 16u);
				x86_64_v16qs const schunk{(x86_64_v16qs)chunk};
				x86_64_v16qs const shifted{(x86_64_v16qs)(chunk + x86_64_v16qu{
																	  0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77,
																	  0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77})};
				x86_64_v16qs const eq_space{
					schunk == x86_64_v16qs{0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20,
										   0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20}};
				x86_64_v16qs const eq_ctrl{
					x86_64_v16qs{-123, -123, -123, -123, -123, -123, -123, -123,
								 -123, -123, -123, -123, -123, -123, -123, -123} > shifted};
				::std::uint_least16_t const mask{static_cast<::std::uint_least16_t>(
					__builtin_ia32_pmovmskb128((x86_64_v16qi)(eq_space | eq_ctrl)))};
				if (mask != 0u) [[likely]]
				{
					return first + static_cast<unsigned>(::std::countr_zero(mask));
				}
				first += 16u;
			}
		}
	}
#endif
	return ::fast_io::find_c_space(first, last);
}

template <::std::integral char_type>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type const *
scan_string_find_lf_fast(char_type const *first, char_type const *last) noexcept
{
#if (defined(__GNUC__) || defined(__clang__)) && !defined(__INTEL_COMPILER) &&            \
	(defined(__SSE2__) || defined(__x86_64__) || defined(_M_AMD64) || defined(_M_X64)) && \
	!(defined(__arm64ec__) || defined(_M_ARM64EC))
	FAST_IO_IF_NOT_CONSTEVAL
	{
		if constexpr (sizeof(char_type) == 1u && ::fast_io::details::is_ascii<char_type>)
		{
			if (static_cast<::std::size_t>(last - first) >= 16u) [[likely]]
			{
				using namespace ::fast_io::intrinsics;
				x86_64_v16qs chunk;
				__builtin_memcpy(__builtin_addressof(chunk), first, 16u);
				x86_64_v16qs const eq_lf{
					chunk == x86_64_v16qs{0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a,
										  0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a, 0x0a}};
				::std::uint_least16_t const mask{static_cast<::std::uint_least16_t>(
					__builtin_ia32_pmovmskb128((x86_64_v16qi)eq_lf))};
				if (mask != 0u) [[likely]]
				{
					return first + static_cast<unsigned>(::std::countr_zero(mask));
				}
				first += 16u;
			}
		}
	}
#endif
	return ::fast_io::find_lf(first, last);
}

template <bool noskipws, bool line, ::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::parse_result<char_type const *>
scan_context_define_string_impl(bool &skip_space_done, char_type const *first, char_type const *last,
								::std::basic_string<char_type, traits, allocator_type> &ref)
{
	auto it{first};
	bool const was_started{skip_space_done};
	if constexpr (!noskipws && !line)
	{
		if (!was_started)
		{
			if (it != last && ::fast_io::char_category::is_c_space(*it))
			{
				++it;
				if (it != last && ::fast_io::char_category::is_c_space(*it)) [[unlikely]]
				{
					it = ::fast_io::find_none_c_space(it, last);
				}
			}
			if (it == last)
			{
				return {it, ::fast_io::parse_code::partial};
			}
			skip_space_done = true;
		}
	}
	else
	{
		skip_space_done = true;
	}
	char_type const *it_space;
	if constexpr (line)
	{
		it_space = ::fast_io::details::scan_string_find_lf_fast(it, last);
	}
	else
	{
		it_space = ::fast_io::details::scan_string_find_c_space_fast(it, last);
	}
	if (!was_started)
	{
		ref.assign(it, it_space);
	}
	else
	{
		ref.append(it, it_space);
	}
	if (it_space == last)
	{
		return {it_space, ::fast_io::parse_code::partial};
	}
	if constexpr (line)
	{
		++it_space;
	}
	return {it_space, ::fast_io::parse_code::ok};
}

template <bool noskipws, bool line, ::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::parse_result<char_type const *>
scan_contiguous_define_string_impl(char_type const *first, char_type const *last,
								   ::std::basic_string<char_type, traits, allocator_type> &ref)
{
	if (first == last) [[unlikely]]
	{
		return {last, ::fast_io::parse_code::end_of_file};
	}
	if constexpr (line)
	{
		auto it_lf{::fast_io::details::scan_string_find_lf_fast(first, last)};
		ref.assign(first, it_lf);
		if (it_lf != last)
		{
			++it_lf;
		}
		return {it_lf, ::fast_io::parse_code::ok};
	}
	else
	{
		auto it{first};
		if constexpr (!noskipws)
		{
			if (::fast_io::char_category::is_c_space(*it))
			{
				++it;
				if (it != last && ::fast_io::char_category::is_c_space(*it)) [[unlikely]]
				{
					it = ::fast_io::find_none_c_space(it, last);
				}
				if (it == last)
				{
					return {last, ::fast_io::parse_code::end_of_file};
				}
			}
		}
		auto const it_space{::fast_io::details::scan_string_find_c_space_fast(it, last)};
		ref.assign(it, it_space);
		return {it_space, ::fast_io::parse_code::ok};
	}
}

template <bool noskipws, bool line, ::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::parse_result<char_type const *>
scan_current_chunk_define_string_impl(char_type const *first, char_type const *last,
									  ::std::basic_string<char_type, traits, allocator_type> &ref)
{
	if (first == last) [[unlikely]]
	{
		return {first, ::fast_io::parse_code::partial};
	}
	if constexpr (line)
	{
		auto const it_lf{::fast_io::details::scan_string_find_lf_fast(first, last)};
		if (it_lf == last || it_lf + 1 == last) [[unlikely]]
		{
			return {first, ::fast_io::parse_code::partial};
		}
		ref.assign(first, it_lf);
		return {it_lf + 1, ::fast_io::parse_code::ok};
	}
	else
	{
		auto it{first};
		if constexpr (!noskipws)
		{
			if (::fast_io::char_category::is_c_space(*it))
			{
				++it;
				if (it != last && ::fast_io::char_category::is_c_space(*it)) [[unlikely]]
				{
					it = ::fast_io::find_none_c_space(it, last);
				}
				if (it == last)
				{
					return {first, ::fast_io::parse_code::partial};
				}
			}
		}
		auto const it_space{::fast_io::details::scan_string_find_c_space_fast(it, last)};
		if (it_space == last) [[unlikely]]
		{
			return {first, ::fast_io::parse_code::partial};
		}
		ref.assign(it, it_space);
		return {it_space, ::fast_io::parse_code::ok};
	}
}

inline constexpr ::fast_io::parse_code scan_context_eof_string_define_impl(bool skip_space_done) noexcept
{
	if (skip_space_done)
	{
		return ::fast_io::parse_code::ok;
	}
	else
	{
		return ::fast_io::parse_code::end_of_file;
	}
}

template <bool noskipws, bool line>
inline constexpr ::fast_io::manipulators::scalar_flags string_default_scalar_flags{.noskipws = noskipws, .line = line};

template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::parse_result<char_type const *>
scan_context_define_whole_string_impl(bool &notfirstround, char_type const *first, char_type const *last,
									  ::std::basic_string<char_type, traits, allocator_type> &ref)
{
	if (!notfirstround) [[unlikely]]
	{
		ref.assign(first, last);
		notfirstround = true;
	}
	else
	{
		ref.append(first, last);
	}
	return {last, ::fast_io::parse_code::partial};
}

template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::parse_code
scan_context_define_whole_string_eof_impl(bool notfirstround,
										  ::std::basic_string<char_type, traits, allocator_type> &ref)
{
	if (!notfirstround)
	{
		ref.clear();
	}
	return ::fast_io::parse_code::ok;
}

} // namespace details

template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr io_type_t<scan_string_context> scan_context_type(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>) noexcept
{
	return {};
}

/// The string scanner obtains its cursor only from the bounded whitespace/line-feed searches above. Assigning or
/// appending to the destination cannot alter the supplied input span, so every transition returns a member of the
/// original closed range for every supported character type.
template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr ::std::true_type scan_context_result_in_range(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>) noexcept
{
	return {};
}

/// Default `std::basic_string` token scanning appends every character up to the first C whitespace and accepts that
/// accumulated token at EOF. For a source-proved nonempty whitespace-free fragment, range construction therefore has
/// the identical value while avoiding a redundant delimiter search and context transition.
template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::std::true_type scan_c_space_free_fragment_constructible(
	io_reserve_type_t<char_type,
					  ::std::basic_string<char_type, traits, allocator_type>>) noexcept
{
	return {};
}

template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr parse_result<char_type const *> scan_context_define(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>,
	scan_string_context &skip_space_done, char_type const *first, char_type const *last,
	::fast_io::manipulators::scalar_manip_t<flags, ::std::basic_string<char_type, traits, allocator_type> &> str)
{
	return ::fast_io::details::scan_context_define_string_impl<flags.noskipws, flags.line>(skip_space_done.copying,
																						   first, last, str.reference);
}

template <::fast_io::manipulators::scalar_flags flags, ::std::integral char_type, typename traits,
		  typename allocator_type>
inline constexpr ::fast_io::parse_code scan_context_eof_define(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>,
	scan_string_context skip_space_done,
	::fast_io::manipulators::scalar_manip_t<flags, ::std::basic_string<char_type, traits, allocator_type> &>) noexcept
{
	return ::fast_io::details::scan_context_eof_string_define_impl(skip_space_done.copying);
}

template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr parse_result<char_type const *> scan_contiguous_define(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>,
	char_type const *first, char_type const *last,
	::fast_io::manipulators::scalar_manip_t<flags, ::std::basic_string<char_type, traits, allocator_type> &> str)
{
	return ::fast_io::details::scan_contiguous_define_string_impl<flags.noskipws, flags.line>(
		first, last, str.reference);
}

template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr ::std::true_type scan_contiguous_result_in_range(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>) noexcept
{
	return {};
}

template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr ::std::true_type scan_context_terminal_contiguous_equivalent(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>) noexcept
{
	return {};
}

template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr ::std::size_t scan_context_current_chunk_minimum_size(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>) noexcept
{
	return 1u;
}

template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr parse_result<char_type const *> scan_context_current_chunk_define(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>,
	char_type const *first, char_type const *last,
	::fast_io::manipulators::scalar_manip_t<flags, ::std::basic_string<char_type, traits, allocator_type> &> str)
{
	return ::fast_io::details::scan_current_chunk_define_string_impl<flags.noskipws, flags.line>(
		first, last, str.reference);
}

template <::std::integral char_type, ::fast_io::manipulators::scalar_flags flags, typename traits,
		  typename allocator_type>
inline constexpr ::std::true_type scan_context_current_chunk_result_in_range(
	io_reserve_type_t<char_type, ::fast_io::manipulators::scalar_manip_t<
									 flags, ::std::basic_string<char_type, traits, allocator_type> &>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::manipulators::scalar_manip_t<::fast_io::details::string_default_scalar_flags<false, false>,
														 ::std::basic_string<char_type, traits, allocator_type> &>
scan_alias_define(io_alias_t, ::std::basic_string<char_type, traits, allocator_type> &t) noexcept
{
	return {t};
}

template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr io_type_t<::fast_io::scan_string_context>
scan_context_type(io_reserve_type_t<char_type, ::fast_io::manipulators::whole_get_t<
												   ::std::basic_string<char_type, traits, allocator_type> &>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr parse_result<char_type const *> scan_context_define(
	io_reserve_type_t<char_type,
					  ::fast_io::manipulators::whole_get_t<::std::basic_string<char_type, traits, allocator_type> &>>,
	::fast_io::scan_string_context &ctx, char_type const *first, char_type const *last,
	::fast_io::manipulators::whole_get_t<::std::basic_string<char_type, traits, allocator_type> &> str)
{
	return ::fast_io::details::scan_context_define_whole_string_impl(ctx.copying, first, last, str.reference);
}

template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::parse_code scan_context_eof_define(
	io_reserve_type_t<char_type,
					  ::fast_io::manipulators::whole_get_t<::std::basic_string<char_type, traits, allocator_type> &>>,
	::fast_io::scan_string_context ctx,
	::fast_io::manipulators::whole_get_t<::std::basic_string<char_type, traits, allocator_type> &> str) noexcept
{
	return ::fast_io::details::scan_context_define_whole_string_eof_impl(ctx.copying, str.reference);
}

namespace manipulators
{

/// @brief Reads one line into a `std::basic_string` destination.
/// @details Characters up to the line-feed delimiter are stored; ordinary spaces are preserved. The destination is
///          borrowed and modified by the scan. The line feed is consumed but not stored, and a preceding carriage
///          return remains part of the resulting string.
template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::manipulators::scalar_manip_t<::fast_io::details::string_default_scalar_flags<false, true>,
														 ::std::basic_string<char_type, traits, allocator_type> &>
line_get(::std::basic_string<char_type, traits, allocator_type> &line_str) noexcept
{
	return {line_str};
}

/// @brief Reads the complete remaining input into a `std::basic_string` destination.
/// @details Whitespace and line breaks are treated as data; completion is determined by the whole-input scan protocol.
template <::std::integral char_type, typename traits, typename allocator_type>
inline constexpr ::fast_io::manipulators::whole_get_t<::std::basic_string<char_type, traits, allocator_type> &>
whole_get(::std::basic_string<char_type, traits, allocator_type> &whole_str) noexcept
{
	return {whole_str};
}

} // namespace manipulators

} // namespace fast_io
