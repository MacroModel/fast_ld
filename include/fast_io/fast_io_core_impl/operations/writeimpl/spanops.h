#pragma once

/*
 * Public span-based output operations (`operations` namespace).
 *
 * These overloads preserve span shape and return the unconsumed suffix for
 * `some` operations while sharing the same single stream-normalization and
 * primitive synthesis rules as pointer ranges. They are convenience front
 * doors over transfer CPOs; they do not add print semantics or allocation.
 * Their public lifetime boundary uses basic_output_operation_guard so return
 * shapes stay unchanged while opted-in temporary owners finish after success.
 */


namespace fast_io::operations
{

/** @brief Partially writes a typed span and returns its written prefix. */
template <typename outstmtype, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::containers::span<char_type const> write_some_span(outstmtype &&outstm, ::fast_io::containers::span<char_type const> sp)
#if defined(__HERBCEPTIONS__)
	throws(decay::borrowed_checked_write_throws<outstmtype, char_type>)
#endif
{
	auto last{::fast_io::operations::write_some(::std::forward<outstmtype>(outstm), sp.data(), sp.data() + sp.size())};
	return ::fast_io::containers::span<char_type const>(sp.data(), last);
}

/** @brief Writes every element of a typed span. */
template <typename outstmtype, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void write_all_span(outstmtype &&outstm, ::fast_io::containers::span<char_type const> sp)
#if defined(__HERBCEPTIONS__)
	throws(decay::borrowed_checked_write_throws<outstmtype, char_type>)
#endif
{
	::fast_io::operations::write_all(::std::forward<outstmtype>(outstm), sp.data(), sp.data() + sp.size());
}

/**
 * @brief Partially writes a byte span and returns its written prefix.
 *
 * The legacy character template slot remains defaulted for source compatibility
 * with code that explicitly named both historical template arguments.
 */
template <typename outstmtype, ::std::integral legacy_char_type = char>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::containers::span<::std::byte const> write_some_bytes_span(outstmtype &&outstm, ::fast_io::containers::span<::std::byte const> sp)
#if defined(__HERBCEPTIONS__)
	throws(decay::borrowed_checked_write_throws<outstmtype, ::std::byte>)
#endif
{
	auto last{::fast_io::operations::write_some_bytes(::std::forward<outstmtype>(outstm), sp.data(), sp.data() + sp.size())};
	return ::fast_io::containers::span<::std::byte const>(sp.data(), last);
}

/** @brief Writes every byte of a span while retaining legacy template syntax. */
template <typename outstmtype, ::std::integral legacy_char_type = char>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void write_all_bytes_span(outstmtype &&outstm, ::fast_io::containers::span<::std::byte const> sp)
#if defined(__HERBCEPTIONS__)
	throws(decay::borrowed_checked_write_throws<outstmtype, ::std::byte>)
#endif
{
	::fast_io::operations::write_all_bytes(::std::forward<outstmtype>(outstm), sp.data(), sp.data() + sp.size());
}

/** @brief Partially writes a span of byte scatters and returns progress. */
template <typename outstmtype>
inline constexpr io_scatter_status_t scatter_write_some_bytes_span(outstmtype &&outstm, ::fast_io::containers::span<::fast_io::io_scatter_t const> sp)
#if defined(__HERBCEPTIONS__)
	throws(decay::borrowed_checked_write_throws<outstmtype, ::std::byte>)
#endif
{
	return ::fast_io::operations::scatter_write_some_bytes(::std::forward<outstmtype>(outstm), sp.data(), sp.size());
}

/** @brief Writes every entry in a span of byte scatters. */
template <typename outstmtype>
inline constexpr void scatter_write_all_bytes_span(outstmtype &&outstm, ::fast_io::containers::span<::fast_io::io_scatter_t const> sp)
#if defined(__HERBCEPTIONS__)
	throws(decay::borrowed_checked_write_throws<outstmtype, ::std::byte>)
#endif
{
	::fast_io::operations::scatter_write_all_bytes(::std::forward<outstmtype>(outstm), sp.data(), sp.size());
}

/** @brief Partially writes a span of typed scatters and returns progress. */
template <typename outstmtype>
inline constexpr io_scatter_status_t scatter_write_some_span(
	outstmtype &&outstm,
	::fast_io::containers::span<::fast_io::basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const>
		sp)
#if defined(__HERBCEPTIONS__)
	throws(decay::borrowed_checked_write_throws<outstmtype, typename ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type>)
#endif
{
	return ::fast_io::operations::scatter_write_some(::std::forward<outstmtype>(outstm), sp.data(), sp.size());
}

/** @brief Writes every entry in a span of typed scatters. */
template <typename outstmtype>
inline constexpr void scatter_write_all_span(
	outstmtype &&outstm,
	::fast_io::containers::span<::fast_io::basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const>
		sp)
#if defined(__HERBCEPTIONS__)
	throws(decay::borrowed_checked_write_throws<outstmtype, typename ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type>)
#endif
{
	::fast_io::operations::scatter_write_all(::std::forward<outstmtype>(outstm), sp.data(), sp.size());
}

/** @brief Partially writes a typed span at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::containers::span<char_type const> pwrite_some_span(outstmtype &&outstm, Pos pos, ::fast_io::containers::span<char_type const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto first{sp.data()};
	auto last{first + sp.size()};
	return ::fast_io::containers::span<char_type const>(
		first, ::fast_io::operations::pwrite_some(::std::forward<outstmtype>(outstm), pos, first, last));
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename BadPos, ::std::integral char_type>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void pwrite_some_span(outstmtype &&, BadPos, ::fast_io::containers::span<char_type const>)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_some_span requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/** @brief Writes a complete typed span at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void pwrite_all_span(outstmtype &&outstm, Pos pos, ::fast_io::containers::span<char_type const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto first{sp.data()};
	::fast_io::operations::pwrite_all(::std::forward<outstmtype>(outstm), pos, first, first + sp.size());
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename BadPos, ::std::integral char_type>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void pwrite_all_span(outstmtype &&, BadPos, ::fast_io::containers::span<char_type const>)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_all_span requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/** @brief Partially writes a byte span at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::std::integral legacy_char_type = char,
		  ::fast_io::positioned_coordinate Pos>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::containers::span<::std::byte const> pwrite_some_bytes_span(outstmtype &&outstm, Pos pos, ::fast_io::containers::span<::std::byte const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto first{sp.data()};
	auto last{first + sp.size()};
	return ::fast_io::containers::span<::std::byte const>(
		first, ::fast_io::operations::pwrite_some_bytes(::std::forward<outstmtype>(outstm), pos, first, last));
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::std::integral legacy_char_type = char, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void pwrite_some_bytes_span(outstmtype &&, BadPos, ::fast_io::containers::span<::std::byte const>)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_some_bytes_span requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/** @brief Writes a complete byte span at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::std::integral legacy_char_type = char,
		  ::fast_io::positioned_coordinate Pos>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void pwrite_all_bytes_span(outstmtype &&outstm, Pos pos, ::fast_io::containers::span<::std::byte const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto first{sp.data()};
	::fast_io::operations::pwrite_all_bytes(::std::forward<outstmtype>(outstm), pos, first, first + sp.size());
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::std::integral legacy_char_type = char, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void pwrite_all_bytes_span(outstmtype &&, BadPos, ::fast_io::containers::span<::std::byte const>)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_all_bytes_span requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/** @brief Partially writes byte-scatter spans at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos>
inline constexpr io_scatter_status_t scatter_pwrite_some_bytes_span(outstmtype &&outstm, Pos pos, ::fast_io::containers::span<::fast_io::io_scatter_t const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::operations::scatter_pwrite_some_bytes(::std::forward<outstmtype>(outstm), pos, sp.data(), sp.size());
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void scatter_pwrite_some_bytes_span(outstmtype &&, BadPos, ::fast_io::containers::span<::fast_io::io_scatter_t const>)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_some_bytes_span requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/** @brief Writes all byte-scatter spans at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos>
inline constexpr void scatter_pwrite_all_bytes_span(outstmtype &&outstm, Pos pos, ::fast_io::containers::span<::fast_io::io_scatter_t const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::scatter_pwrite_all_bytes(::std::forward<outstmtype>(outstm), pos, sp.data(), sp.size());
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void scatter_pwrite_all_bytes_span(outstmtype &&, BadPos, ::fast_io::containers::span<::fast_io::io_scatter_t const>)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_all_bytes_span requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/** @brief Partially writes typed-scatter spans at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos>
inline constexpr io_scatter_status_t scatter_pwrite_some_span(
	outstmtype &&outstm, Pos pos,
	::fast_io::containers::span<::fast_io::basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const>
		sp) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::operations::scatter_pwrite_some(::std::forward<outstmtype>(outstm), pos, sp.data(), sp.size());
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void scatter_pwrite_some_span(
	outstmtype &&outstm, BadPos,
	::fast_io::containers::span<::fast_io::basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const>)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_some_span requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/** @brief Writes all typed-scatter spans at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos>
inline constexpr void scatter_pwrite_all_span(
	outstmtype &&outstm, Pos pos,
	::fast_io::containers::span<::fast_io::basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const>
		sp) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::scatter_pwrite_all(::std::forward<outstmtype>(outstm), pos, sp.data(), sp.size());
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void scatter_pwrite_all_span(
	outstmtype &&outstm, BadPos,
	::fast_io::containers::span<::fast_io::basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const>)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_all_span requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

} // namespace fast_io::operations
