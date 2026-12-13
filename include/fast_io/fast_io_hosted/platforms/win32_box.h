#pragma once

#if defined(_MSC_VER) && !defined(_KERNEL_MODE)
#pragma comment(lib, "user32.lib")
#endif

namespace fast_io
{

template <::fast_io::win32_family family, ::std::integral ch_type>
struct basic_win32_family_box_t
{
	using char_type = ch_type;
	using output_char_type = char_type;
	using family_char_type = ::std::conditional_t<family == ::fast_io::win32_family::ansi_9x, char8_t, char16_t>;
	family_char_type const *lpCaption{};
	::std::uint_least32_t uType{};
#if 0
//to do support wLanguageId
	::std::uint_least16_t wLanguageId{};
#endif
};

template <::std::integral char_type>
using basic_win32_box_9xa_t = basic_win32_family_box_t<::fast_io::win32_family::ansi_9x, char_type>;
using win32_box_9xa_t = basic_win32_box_9xa_t<char>;
using wwin32_box_9xa_t = basic_win32_box_9xa_t<wchar_t>;
using u8win32_box_9xa_t = basic_win32_box_9xa_t<char8_t>;
using u16win32_box_9xa_t = basic_win32_box_9xa_t<char16_t>;
using u32win32_box_9xa_t = basic_win32_box_9xa_t<char32_t>;

template <::std::integral char_type>
using basic_win32_box_ntw_t = basic_win32_family_box_t<::fast_io::win32_family::wide_nt, char_type>;
using win32_box_ntw_t = basic_win32_box_ntw_t<char>;
using wwin32_box_ntw_t = basic_win32_box_ntw_t<wchar_t>;
using u8win32_box_ntw_t = basic_win32_box_ntw_t<char8_t>;
using u16win32_box_ntw_t = basic_win32_box_ntw_t<char16_t>;
using u32win32_box_ntw_t = basic_win32_box_ntw_t<char32_t>;

template <::std::integral char_type>
using basic_win32_box_t = basic_win32_family_box_t<::fast_io::win32_family::native, char_type>;
using win32_box_t = basic_win32_box_t<char>;
using wwin32_box_t = basic_win32_box_t<wchar_t>;
using u8win32_box_t = basic_win32_box_t<char8_t>;
using u16win32_box_t = basic_win32_box_t<char16_t>;
using u32win32_box_t = basic_win32_box_t<char32_t>;

namespace details
{

template <::fast_io::win32_family family, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline void win32_box_converter_path_impl(char_type const *first, char_type const *last)
{
	win32_family_api_encoding_converter<family> converter(first, static_cast<::std::size_t>(last - first));
	win32_box_write_impl<family>(converter.buffer_data, converter.buffer_data_end);
}

template <::fast_io::win32_family family, ::std::integral ch_type>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline void win32_box_converter_scatter_path_impl(basic_win32_family_box_t<family, ch_type> bx,
												  io_scatter_t const *scatters, ::std::size_t n)
{
	using chtypenocref = ::std::remove_cvref_t<ch_type>;
	if (n == 0)
	{
		return;
	}
	auto [total_bytes, position] = ::fast_io::find_scatter_total_size_overflow(scatters, n);
	if (total_bytes == SIZE_MAX || position != n || (total_bytes % sizeof(chtypenocref)) != 0u)
	{
		throw_win32_error(0x00000057);
	}
	::std::size_t const totalsize{total_bytes / sizeof(chtypenocref)};
	::fast_io::details::buffer_alloc_arr_ptr<chtypenocref, true> buffer(totalsize + 1u);
	::std::byte *byte_dest{reinterpret_cast<::std::byte *>(buffer.ptr)};
	for (auto i{scatters}, e{i + n}; i != e; ++i)
	{
		auto [scbs, sclen] = *i;
		if (sclen != 0u)
		{
			byte_dest = ::fast_io::details::non_overlapped_copy_n(
				reinterpret_cast<::std::byte const *>(scbs), sclen, byte_dest);
		}
	}
	chtypenocref *dest{buffer.ptr + totalsize};
	dest = ::fast_io::freestanding::remove(buffer.ptr, dest, 0);
	if constexpr (family == ::fast_io::win32_family::ansi_9x &&
				  (sizeof(chtypenocref) == sizeof(char8_t) &&
				   ::fast_io::execution_charset_encoding_scheme<chtypenocref>() == ::fast_io::encoding_scheme::utf))
	{
		*dest = 0;
		if (!::fast_io::win32::MessageBoxA(nullptr, reinterpret_cast<char const *>(buffer.ptr),
										   reinterpret_cast<char const *>(bx.lpCaption), bx.uType))
		{
			throw_win32_error();
		}
	}
	else if constexpr (family == ::fast_io::win32_family::wide_nt &&
					   (sizeof(chtypenocref) == sizeof(char16_t) &&
						::fast_io::execution_charset_encoding_scheme<chtypenocref>() ==
							::fast_io::encoding_scheme::utf))
	{
		*dest = 0;
		using char16_may_alias_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
			[[__gnu__::__may_alias__]]
#endif
			= char16_t const *;
		if (!::fast_io::win32::MessageBoxW(nullptr, reinterpret_cast<char16_may_alias_ptr>(buffer.ptr),
										   reinterpret_cast<char16_may_alias_ptr>(bx.lpCaption), bx.uType))
		{
			throw_win32_error();
		}
	}
	else
	{
		win32_family_api_encoding_converter<family> converter(buffer.ptr,
															  static_cast<::std::size_t>(dest - buffer.ptr));
		if constexpr (family == ::fast_io::win32_family::ansi_9x)
		{
			if (!::fast_io::win32::MessageBoxA(nullptr, reinterpret_cast<char const *>(converter.buffer_data),
											   reinterpret_cast<char const *>(bx.lpCaption), bx.uType))
			{
				throw_win32_error();
			}
		}
		else
		{
			using char16_may_alias_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
				[[__gnu__::__may_alias__]]
#endif
				= char16_t const *;
			if (!::fast_io::win32::MessageBoxW(nullptr,
											   reinterpret_cast<char16_may_alias_ptr>(converter.buffer_data),
											   reinterpret_cast<char16_may_alias_ptr>(bx.lpCaption), bx.uType))
			{
				throw_win32_error();
			}
		}
	}
}

} // namespace details

template <::fast_io::win32_family family, ::std::integral ch_type>
inline constexpr basic_win32_family_box_t<family, ch_type>
output_stream_ref_define(basic_win32_family_box_t<family, ch_type> other) noexcept
{
	return other;
}

template <::fast_io::win32_family family, ::std::integral ch_type>
inline void scatter_write_all_bytes_overflow_define(basic_win32_family_box_t<family, ch_type> bx,
													io_scatter_t const *scatters, ::std::size_t n)
{
	::fast_io::details::win32_box_converter_scatter_path_impl<family>(bx, scatters, n);
}

} // namespace fast_io
