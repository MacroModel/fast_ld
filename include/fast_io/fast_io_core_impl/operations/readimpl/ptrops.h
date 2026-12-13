#pragma once

/*
 * Public pointer-range input operations (`operations` namespace).
 *
 * `read_some`, `read_all`, and their byte/positioned variants accept a user
 * stream handle, invoke `input_stream_ref` exactly once, validate character
 * compatibility, and enter normalized primitive synthesis. They transfer into
 * existing memory ranges; `io::scan` is the separate higher-level operation
 * that interprets those characters as target values.
 */

namespace fast_io
{

namespace operations
{

// A stream-ref customization is an ownership boundary, not a cheap conversion that internal fallbacks may repeat.
// `decltype(auto)` preserves a customization that deliberately returns an lvalue reference and materializes exactly
// one local owner when it returns a proxy prvalue. Every details-layer routine consequently receives the same object
// by reference. This proof is independent of whether a target ABI classifies a particular aggregate in registers;
// ABI-specific value transport can be selected at this boundary without introducing copies in the fallback graph.

template <typename instmtype, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr char_type *read_some(instmtype &&instm, char_type *first, char_type *last)
{
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::read_some_impl(insmref, first, last);
}

template <typename instmtype, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void read_all(instmtype &&instm, char_type *first, char_type *last)
{
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::read_all_impl(insmref, first, last);
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::std::byte *read_some_bytes(instmtype &&instm, ::std::byte *first, ::std::byte *last)
{
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::read_some_bytes_impl(insmref, first, last);
}
template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void read_all_bytes(instmtype &&instm, ::std::byte *first, ::std::byte *last)
{
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::read_all_bytes_impl(insmref, first, last);
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr io_scatter_status_t scatter_read_some_bytes(instmtype &&instm, io_scatter_t const *pscatter,
															 ::std::size_t len)
{
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::scatter_read_some_bytes_impl(insmref, pscatter, len);
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void scatter_read_all_bytes(instmtype &&instm, io_scatter_t const *pscatter, ::std::size_t len)
{
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	::fast_io::details::scatter_read_all_bytes_impl(insmref, pscatter, len);
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr io_scatter_status_t scatter_read_some(
	instmtype &&instm,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::input_stream_ref(instm))>::input_char_type> const
		*pscatter,
	::std::size_t len)
{
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::scatter_read_some_impl(insmref, pscatter, len);
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void scatter_read_all(
	instmtype &&instm,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::input_stream_ref(instm))>::input_char_type> const
		*pscatter,
	::std::size_t len)
{
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::scatter_read_all_impl(insmref, pscatter, len);
}

} // namespace operations

namespace details
{
template <typename T>
concept sync_input_stream_ref_target =
	!::fast_io::async::details::has_async_intent<T> &&
	!::fast_io::details::has_parallel_intent<T> &&
	!requires(::std::remove_reference_t<T> &t) { positioned_input_ref_define(t); } &&
	!requires(::std::remove_reference_t<T> &t) { positioned_io_ref_define(t); } &&
	requires(T &t) { ::fast_io::operations::input_stream_ref(t); };
} // namespace details

namespace operations
{

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::fast_io::positioned_coordinate Pos, ::std::integral char_type>
	requires(::std::same_as<char_type, typename ::std::remove_cvref_t<
										   decltype(::fast_io::operations::input_stream_ref(::std::declval<instmtype &>()))>::input_char_type>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr char_type *pread_some(instmtype &&instm, Pos pos, char_type *first, char_type *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::pread_some_impl(insmref, first, last, off, sdir);
}

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::std::integral char_type, typename TrailingPos>
	requires(::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>)
inline constexpr char_type *pread_some(instmtype &&, char_type *, char_type *, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::pread_some error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: pread_some(dev, mnp::beg(off), first, last).");

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::fast_io::positioned_coordinate Pos, ::std::integral char_type>
	requires(::std::same_as<char_type, typename ::std::remove_cvref_t<
										   decltype(::fast_io::operations::input_stream_ref(::std::declval<instmtype &>()))>::input_char_type>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void pread_all(instmtype &&instm, Pos pos, char_type *first, char_type *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::pread_all_impl(insmref, first, last, off, sdir);
}

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::std::integral char_type, typename TrailingPos>
	requires(::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>)
inline constexpr void pread_all(instmtype &&, char_type *, char_type *, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::pread_all error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: pread_all(dev, mnp::beg(off), first, last).");

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::fast_io::positioned_coordinate Pos, typename FirstPtr>
	requires(::std::convertible_to<FirstPtr, ::std::byte *> && !::std::integral<::std::remove_cvref_t<FirstPtr>>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::std::byte *pread_some_bytes(instmtype &&instm, Pos pos, FirstPtr first, ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::pread_some_bytes_impl(insmref, static_cast<::std::byte *>(first), last, off, sdir);
}

template <::fast_io::details::sync_input_stream_ref_target instmtype, typename FirstPtr, typename TrailingPos>
	requires(::std::convertible_to<FirstPtr, ::std::byte *> && !::std::integral<::std::remove_cvref_t<FirstPtr>> &&
			 (::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>))
inline constexpr ::std::byte *pread_some_bytes(instmtype &&, FirstPtr, ::std::byte *, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::pread_some_bytes error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: pread_some_bytes(dev, mnp::beg(off), first, last).");

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::fast_io::positioned_coordinate Pos, typename FirstPtr>
	requires(::std::convertible_to<FirstPtr, ::std::byte *> && !::std::integral<::std::remove_cvref_t<FirstPtr>>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void pread_all_bytes(instmtype &&instm, Pos pos, FirstPtr first, ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::pread_all_bytes_impl(insmref, static_cast<::std::byte *>(first), last, off, sdir);
}

template <::fast_io::details::sync_input_stream_ref_target instmtype, typename FirstPtr, typename TrailingPos>
	requires(::std::convertible_to<FirstPtr, ::std::byte *> && !::std::integral<::std::remove_cvref_t<FirstPtr>> &&
			 (::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>))
inline constexpr void pread_all_bytes(instmtype &&, FirstPtr, ::std::byte *, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::pread_all_bytes error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: pread_all_bytes(dev, mnp::beg(off), first, last).");

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::fast_io::positioned_coordinate Pos, typename ScatterPtr>
	requires(::std::convertible_to<ScatterPtr, io_scatter_t const *> &&
			 !::std::integral<::std::remove_cvref_t<ScatterPtr>>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr io_scatter_status_t scatter_pread_some_bytes(instmtype &&instm, Pos pos, ScatterPtr pscatter,
															  ::std::size_t len) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::scatter_pread_some_bytes_impl(insmref, static_cast<io_scatter_t const *>(pscatter), len, off, sdir);
}

template <::fast_io::details::sync_input_stream_ref_target instmtype, typename ScatterPtr, typename TrailingPos>
	requires(::std::convertible_to<ScatterPtr, io_scatter_t const *> &&
			 !::std::integral<::std::remove_cvref_t<ScatterPtr>> &&
			 (::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>))
inline constexpr io_scatter_status_t scatter_pread_some_bytes(instmtype &&, ScatterPtr, ::std::size_t, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pread_some_bytes error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: scatter_pread_some_bytes(dev, mnp::beg(off), scatters, len).");

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::fast_io::positioned_coordinate Pos, typename ScatterPtr>
	requires(::std::convertible_to<ScatterPtr, io_scatter_t const *> &&
			 !::std::integral<::std::remove_cvref_t<ScatterPtr>>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void scatter_pread_all_bytes(instmtype &&instm, Pos pos, ScatterPtr pscatter, ::std::size_t len) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	::fast_io::details::scatter_pread_all_bytes_impl(insmref, static_cast<io_scatter_t const *>(pscatter), len, off, sdir);
}

template <::fast_io::details::sync_input_stream_ref_target instmtype, typename ScatterPtr, typename TrailingPos>
	requires(::std::convertible_to<ScatterPtr, io_scatter_t const *> &&
			 !::std::integral<::std::remove_cvref_t<ScatterPtr>> &&
			 (::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>))
inline constexpr void scatter_pread_all_bytes(instmtype &&, ScatterPtr, ::std::size_t, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pread_all_bytes error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: scatter_pread_all_bytes(dev, mnp::beg(off), scatters, len).");

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::fast_io::positioned_coordinate Pos>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr io_scatter_status_t scatter_pread_some(
	instmtype &&instm, Pos pos,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::input_stream_ref(instm))>::input_char_type> const
		*pscatter,
	::std::size_t len) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::scatter_pread_some_impl(insmref, pscatter, len, off, sdir);
}

template <::fast_io::details::sync_input_stream_ref_target instmtype, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void scatter_pread_some(
	instmtype &&instm, BadPos,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::input_stream_ref(instm))>::input_char_type> const *,
	::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pread_some requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <::fast_io::details::sync_input_stream_ref_target instmtype, ::fast_io::positioned_coordinate Pos>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void scatter_pread_all(
	instmtype &&instm, Pos pos,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::input_stream_ref(instm))>::input_char_type> const
		*pscatter,
	::std::size_t len) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	decltype(auto) insmref = ::fast_io::operations::input_stream_ref(instm);
	return ::fast_io::details::scatter_pread_all_impl(insmref, pscatter, len, off, sdir);
}

template <::fast_io::details::sync_input_stream_ref_target instmtype, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void scatter_pread_all(
	instmtype &&instm, BadPos,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::input_stream_ref(instm))>::input_char_type> const *,
	::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pread_all requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

} // namespace operations

} // namespace fast_io
