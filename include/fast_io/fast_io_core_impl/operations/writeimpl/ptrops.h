#pragma once

/*
 * Public pointer-range output operations (`operations` namespace).
 *
 * `write_some`, `write_all`, and their byte/positioned variants accept a user
 * stream handle, invoke `output_stream_ref` exactly once, validate character
 * compatibility, and enter the normalized primitive synthesis layer. They are
 * direct transfer APIs for existing memory ranges, not aliases of
 * `print_freestanding` and not formatting operations.
 *
 * The one normalization is owned by basic_output_operation_guard. This also
 * gives every pointer/scatter/positioned entry the same success-only checked
 * finish semantics for explicitly opted-in temporary owners.
 */


namespace fast_io
{

namespace operations
{

/** @brief Writes a bounded typed prefix and returns its first unwritten unit. */
template <typename outstmtype, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr char_type const *write_some(outstmtype &&outstm, char_type const *first, char_type const *last)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	return ::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			return ::fast_io::details::write_some_impl(outsm, first, last);
		});
}

#if defined(__HERBCEPTIONS__)
/** @brief Preserves a borrowed checked writer's ABI at the public pointer-range entry. */
template <typename Output, ::std::integral Char>
	requires decay::borrowed_checked_writer<Output, Char>
inline constexpr void write_all(Output &&out, Char const *first, Char const *last)
	throws(decay::checked_write_all_throws<::std::remove_reference_t<Output>, Char>)
{
	write_all_checked_define(out, first, last);
}

/** @brief Passes an object-representation range to a borrowed observer's declared byte writer. */
template <typename Output>
	requires decay::borrowed_checked_writer<Output, ::std::byte>
inline constexpr void write_all_bytes(Output &&out, ::std::byte const *first, ::std::byte const *last)
	throws(decay::checked_write_all_throws<::std::remove_reference_t<Output>, ::std::byte>)
{
	write_all_checked_define(out, first, last);
}

/** @brief Submits the nonempty byte scatters through the borrowed observer's checked range writer. */
template <typename Output>
	requires decay::borrowed_checked_writer<Output, ::std::byte>
inline constexpr void scatter_write_all_bytes(Output &&out, io_scatter_t const *segments, ::std::size_t count)
	throws(decay::checked_write_all_throws<::std::remove_reference_t<Output>, ::std::byte>)
{
	decay::write_checked_scatters(out, segments, count);
}

/** @brief Preserves the checked element writer's exception channel across scatter boundaries. */
template <typename Output>
	requires decay::borrowed_checked_writer<Output>
inline constexpr void scatter_write_all(Output &&out, basic_io_scatter_t<typename ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(out))>::output_char_type> const *segments, ::std::size_t count)
	throws(decay::checked_write_all_throws<::std::remove_reference_t<Output>>)
{
	decay::write_checked_scatters(out, segments, count);
}

/** @brief Reports the entire typed range as consumed when the checked writer succeeds. */
template <typename Output, ::std::integral Char>
	requires decay::borrowed_checked_writer<Output, Char>
inline constexpr Char const *write_some(Output &&out, Char const *first, Char const *last)
	throws(decay::checked_write_all_throws<::std::remove_reference_t<Output>, Char>)
{
	write_all(out, first, last);
	return last;
}

/** @brief Reports the byte cursor after a complete checked byte write. */
template <typename Output>
	requires decay::borrowed_checked_writer<Output, ::std::byte>
inline constexpr ::std::byte const *write_some_bytes(Output &&out, ::std::byte const *first, ::std::byte const *last)
	throws(decay::checked_write_all_throws<::std::remove_reference_t<Output>, ::std::byte>)
{
	write_all_bytes(out, first, last);
	return last;
}

/** @brief Reports complete byte-scatter progress after the last checked write. */
template <typename Output>
	requires decay::borrowed_checked_writer<Output, ::std::byte>
inline constexpr io_scatter_status_t scatter_write_some_bytes(Output &&out, io_scatter_t const *segments, ::std::size_t count)
	throws(decay::checked_write_all_throws<::std::remove_reference_t<Output>, ::std::byte>)
{
	scatter_write_all_bytes(out, segments, count);
	return {count, 0u};
}

/** @brief Reports complete element-scatter progress after the last checked write. */
template <typename Output>
	requires decay::borrowed_checked_writer<Output>
inline constexpr io_scatter_status_t scatter_write_some(Output &&out, basic_io_scatter_t<typename ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(out))>::output_char_type> const *segments, ::std::size_t count)
	throws(decay::checked_write_all_throws<::std::remove_reference_t<Output>>)
{
	scatter_write_all(out, segments, count);
	return {count, 0u};
}
#endif

/** @brief Writes an entire typed pointer range or propagates failure. */
template <typename outstmtype, ::std::integral char_type>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void write_all(outstmtype &&outstm, char_type const *first, char_type const *last)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	return ::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			::fast_io::details::write_all_impl(outsm, first, last);
		});
}

/** @brief Writes a bounded byte prefix and returns its first unwritten byte. */
template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::std::byte const *write_some_bytes(outstmtype &&outstm, ::std::byte const *first,
													 ::std::byte const *last)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	return ::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			return ::fast_io::details::write_some_bytes_impl(outsm, first, last);
		});
}

/** @brief Writes an entire byte pointer range or propagates failure. */
template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void write_all_bytes(outstmtype &&outstm, ::std::byte const *first, ::std::byte const *last)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	return ::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			::fast_io::details::write_all_bytes_impl(outsm, first, last);
		});
}

/** @brief Partially writes byte scatters and returns scatter progress. */
template <typename outstmtype>
inline constexpr io_scatter_status_t scatter_write_some_bytes(outstmtype &&outstm, io_scatter_t const *pscatter,
															  ::std::size_t len)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	return ::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			return ::fast_io::details::scatter_write_some_bytes_impl(
				outsm, pscatter, len);
		});
}

/** @brief Writes every byte scatter entry or propagates failure. */
template <typename outstmtype>
inline constexpr void scatter_write_all_bytes(outstmtype &&outstm, io_scatter_t const *pscatter, ::std::size_t len)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			::fast_io::details::scatter_write_all_bytes_impl(
				outsm, pscatter, len);
		});
}

/** @brief Partially writes typed scatters and returns scatter progress. */
template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr io_scatter_status_t scatter_write_some(
	outstmtype &&outstm,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const
		*pscatter,
	::std::size_t len)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	return ::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			return ::fast_io::details::scatter_write_some_impl(
				outsm, pscatter, len);
		});
}

/** @brief Writes every typed scatter entry or propagates failure. */
template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void scatter_write_all(
	outstmtype &&outstm,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const
		*pscatter,
	::std::size_t len)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	return ::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			::fast_io::details::scatter_write_all_impl(outsm, pscatter, len);
		});
}

} // namespace operations

namespace details
{
template <typename T>
concept sync_output_stream_ref_target =
	!::fast_io::async::details::has_async_intent<T> &&
	!::fast_io::details::has_parallel_intent<T> &&
	!requires(::std::remove_reference_t<T> &t) { positioned_output_ref_define(t); } &&
	!requires(::std::remove_reference_t<T> &t) { positioned_io_ref_define(t); } &&
	requires(T &t) { ::fast_io::operations::output_stream_ref(t); };
} // namespace details

namespace operations
{

/** @brief Partially writes a typed range at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos, ::std::integral char_type>
	requires(::std::same_as<char_type, typename ::std::remove_cvref_t<
										   decltype(::fast_io::operations::output_stream_ref(::std::declval<outstmtype &>()))>::output_char_type>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr char_type const *pwrite_some(outstmtype &&outstm, Pos pos, char_type const *first, char_type const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	auto const res{::fast_io::details::pwrite_some_impl(guard.ref(), first, last, off, sdir)};
	guard.commit();
	return res;
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::std::integral char_type, typename TrailingPos>
	requires(::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>)
inline constexpr char_type const *pwrite_some(outstmtype &&, char_type const *, char_type const *, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_some error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: pwrite_some(dev, mnp::beg(off), first, last).");

/** @brief Writes a complete typed range at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos, ::std::integral char_type>
	requires(::std::same_as<char_type, typename ::std::remove_cvref_t<
										   decltype(::fast_io::operations::output_stream_ref(::std::declval<outstmtype &>()))>::output_char_type>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void pwrite_all(outstmtype &&outstm, Pos pos, char_type const *first, char_type const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	::fast_io::details::pwrite_all_impl(guard.ref(), first, last, off, sdir);
	guard.commit();
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::std::integral char_type, typename TrailingPos>
	requires(::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>)
inline constexpr void pwrite_all(outstmtype &&, char_type const *, char_type const *, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_all error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: pwrite_all(dev, mnp::beg(off), first, last).");

/** @brief Partially writes a byte range at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos, typename FirstPtr>
	requires(::std::convertible_to<FirstPtr, ::std::byte const *> && !::std::integral<::std::remove_cvref_t<FirstPtr>>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::std::byte const *pwrite_some_bytes(outstmtype &&outstm, Pos pos, FirstPtr first, ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	auto const res{::fast_io::details::pwrite_some_bytes_impl(guard.ref(), static_cast<::std::byte const *>(first), last, off, sdir)};
	guard.commit();
	return res;
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename FirstPtr, typename TrailingPos>
	requires(::std::convertible_to<FirstPtr, ::std::byte const *> && !::std::integral<::std::remove_cvref_t<FirstPtr>> &&
			 (::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>))
inline constexpr ::std::byte const *pwrite_some_bytes(outstmtype &&, FirstPtr, ::std::byte const *, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_some_bytes error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: pwrite_some_bytes(dev, mnp::beg(off), first, last).");

/** @brief Writes a complete byte range at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos, typename FirstPtr>
	requires(::std::convertible_to<FirstPtr, ::std::byte const *> && !::std::integral<::std::remove_cvref_t<FirstPtr>>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void pwrite_all_bytes(outstmtype &&outstm, Pos pos, FirstPtr first, ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	::fast_io::details::pwrite_all_bytes_impl(guard.ref(), static_cast<::std::byte const *>(first), last, off, sdir);
	guard.commit();
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename FirstPtr, typename TrailingPos>
	requires(::std::convertible_to<FirstPtr, ::std::byte const *> && !::std::integral<::std::remove_cvref_t<FirstPtr>> &&
			 (::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>))
inline constexpr void pwrite_all_bytes(outstmtype &&, FirstPtr, ::std::byte const *, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_all_bytes error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: pwrite_all_bytes(dev, mnp::beg(off), first, last).");

/** @brief Partially writes byte scatters at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos, typename ScatterPtr>
	requires(::std::convertible_to<ScatterPtr, io_scatter_t const *> &&
			 !::std::integral<::std::remove_cvref_t<ScatterPtr>>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr io_scatter_status_t scatter_pwrite_some_bytes(outstmtype &&outstm, Pos pos, ScatterPtr pscatter,
															   ::std::size_t len) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	auto const res{::fast_io::details::scatter_pwrite_some_bytes_impl(guard.ref(), static_cast<io_scatter_t const *>(pscatter), len, off, sdir)};
	guard.commit();
	return res;
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename ScatterPtr, typename TrailingPos>
	requires(::std::convertible_to<ScatterPtr, io_scatter_t const *> &&
			 !::std::integral<::std::remove_cvref_t<ScatterPtr>> &&
			 (::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>))
inline constexpr io_scatter_status_t scatter_pwrite_some_bytes(outstmtype &&, ScatterPtr, ::std::size_t, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_some_bytes error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: scatter_pwrite_some_bytes(dev, mnp::beg(off), scatters, len).");

/** @brief Writes all byte scatters at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos, typename ScatterPtr>
	requires(::std::convertible_to<ScatterPtr, io_scatter_t const *> &&
			 !::std::integral<::std::remove_cvref_t<ScatterPtr>>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void scatter_pwrite_all_bytes(outstmtype &&outstm, Pos pos, ScatterPtr pscatter, ::std::size_t len) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	::fast_io::details::scatter_pwrite_all_bytes_impl(guard.ref(), static_cast<io_scatter_t const *>(pscatter), len, off, sdir);
	guard.commit();
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename ScatterPtr, typename TrailingPos>
	requires(::std::convertible_to<ScatterPtr, io_scatter_t const *> &&
			 !::std::integral<::std::remove_cvref_t<ScatterPtr>> &&
			 (::fast_io::io_coordinate<TrailingPos> || ::fast_io::io_offset_value<TrailingPos>))
inline constexpr void scatter_pwrite_all_bytes(outstmtype &&, ScatterPtr, ::std::size_t, TrailingPos)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_all_bytes error: trailing position parameter is removed; place the single-argument position anchor immediately after the device: scatter_pwrite_all_bytes(dev, mnp::beg(off), scatters, len).");

/** @brief Partially writes typed scatters at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr io_scatter_status_t scatter_pwrite_some(
	outstmtype &&outstm, Pos pos,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const
		*pscatter,
	::std::size_t len) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	auto const res{::fast_io::details::scatter_pwrite_some_impl(guard.ref(), pscatter, len, off, sdir)};
	guard.commit();
	return res;
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void scatter_pwrite_some(
	outstmtype &&outstm, BadPos,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const *,
	::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_some requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/** @brief Writes all typed scatters at an explicit leading output position anchor. */
template <::fast_io::details::sync_output_stream_ref_target outstmtype, ::fast_io::positioned_coordinate Pos>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void scatter_pwrite_all(
	outstmtype &&outstm, Pos pos,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const
		*pscatter,
	::std::size_t len) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::extract_positioned_intfpos_pair(pos)};
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	::fast_io::details::scatter_pwrite_all_impl(guard.ref(), pscatter, len, off, sdir);
	guard.commit();
}

template <::fast_io::details::sync_output_stream_ref_target outstmtype, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline constexpr void scatter_pwrite_all(
	outstmtype &&outstm, BadPos,
	basic_io_scatter_t<typename ::std::remove_cvref_t<
		decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type> const *,
	::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_all requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

/**
 * @brief Writes a single character to the output stream.
 * @tparam outstmtype The type of the output stream to write to, which should satisfy the output_stream concept.
 * @param outstm The output stream to write to.
 * @param ch The character to write to the output stream.
 * @note This function is marked constexpr, allowing its invocation in constant expressions.
 */
template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void char_put(outstmtype &&outstm,
							   typename ::std::remove_cvref_t<
								   decltype(::fast_io::operations::output_stream_ref(outstm))>::output_char_type ch)
{
	::fast_io::operations::basic_output_operation_guard<outstmtype &&> guard{outstm};
	::fast_io::operations::output_operation_guard_invoke(
		guard, [&](auto &outsm) {
			::fast_io::details::char_put_impl(outsm, ch);
		});
}

} // namespace operations

} // namespace fast_io
