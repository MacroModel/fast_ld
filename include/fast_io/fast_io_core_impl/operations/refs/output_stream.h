#pragma once

/*
 * Normalized output-device capability matrix (CPO level).
 *
 * Against an output observer that has already crossed `output_stream_ref`,
 * this file recognizes coherent obuffer cursors, whole-record
 * `status_print_define`, typed and byte writes, sequential and positioned
 * writes, some/all variants, contiguous/scatter forms, line-buffering, and
 * reserve/flush hooks. Composite writable concepts describe available
 * primitive synthesis paths. Formatting and complete-record strategy are
 * selected by the IO print engine, not by these probes.
 */

namespace fast_io
{

/// @brief Seeds explicit-template-id parsing without supplying a viable status-print operation.
/// @details MSVC 19.35 and 19.36 reject a dependent `status_print_define<line>(...)` before late ADL when ordinary
///          lookup has not yet found a template; 19.34 and 19.37 accept the standard expression. This deleted
///          zero-parameter declaration gives those two frontends a template-name while remaining non-viable for every
///          real call, which always passes an output object. Provider overloads are still discovered and selected
///          exclusively by ADL, so capability identity and generated code are unchanged.
template <bool>
void status_print_define() = delete;

namespace details
{
/** @brief Certifies a synchronous print shortcut emits the ordinary formatted fields in order.
 * @details An async consumer may stage the same fields, then submit the bytes to the selected layers.
 * The return type identifies the overload that actually won ADL, including source-specific overrides.
 */
struct staged_print_equivalent
{};
} // namespace details

namespace operations::decay::defines
{

// `has_obuffer_basic_operations` is defined canonically in `concepts/region_io.h`
// so Layer 0 device concepts and Layer 1 operations share one C++20 atomic identity.

/// Detects the exact status-print expression used by the selected print operation.
///
/// A fixed probe such as `status_print_define<true>(stream, 0)` is not a valid
/// capability test: the customization is allowed to depend on both newline
/// ownership and the normalized argument types.  Such a probe can therefore
/// accept a stream for an expression that the dispatcher cannot call, or hide a
/// valid customization and incorrectly fall through to primitive I/O.  Keep the
/// complete expression in the concept identity so overload resolution here and
/// at the call site are provably the same operation. A void result gives the provider ownership
/// of the whole record. The library also recognizes an explicit equivalence tag when a
/// synchronous shortcut produces the ordinary fields and async staging may reproduce them.
///
/// For an empty `Args...` pack, `status_print_define<line>(stream)` is also the
/// provider's explicit opt-in to observing an otherwise empty logical record.
/// Without that exact expression the non-line dispatcher performs no primitive
/// output. Frontends which lower to an empty component pack must still enter the
/// IO dispatcher so this destination-owned decision is neither invented nor lost.
template <bool line, typename T, typename... Args>
concept has_status_print_define = requires(T out, Args... args) {
	requires ::std::same_as<decltype(status_print_define<line>(out, args...)), void> ||
				 ::std::same_as<decltype(status_print_define<line>(out, args...)), ::fast_io::details::staged_print_equivalent>;
};

/** @brief A void-returning customization owns the complete record and can change its representation. */
template <bool line, typename T, typename... Args>
concept has_indivisible_status_print = requires(T out, Args... args) {
	{ status_print_define<line>(out, args...) } -> ::std::same_as<void>;
};

// Scalar `some`, scatter `some`, `all`, and `char_put` atomic write/pwrite CPO concepts
// (`has_write_*_define`, `has_pwrite_*_define`, `has_output_stream_char_put_overflow_define`,
// `has_any_of_write_*`, `has_any_of_pwrite_*`) are defined canonically in `concepts/region_io.h`
// so both Layer 0 device concepts and Layer 1 operations share one C++20 atomic constraint identity.

/// @brief Recognizes a stream assertion that its current output extent cannot overflow.
/// @details Presence is the semantic marker; the exact bool result excludes unrelated status/count queries whose
///          spelling happens to match. Dispatch may use the assertion without inspecting an object-dependent value.
template <typename T>
concept has_obuffer_overflow_never_define = requires(T instm) {
	{
		obuffer_overflow_never(instm)
	} -> ::std::same_as<bool>;
};

/// @brief Recognizes the exact run-time line-buffering query protocol.
/// @details The current write consumers deliberately use the query's existence as a behavioral type marker: such a
///          stream may expose transient cursor/end relationships and therefore receives defensive range handling.
///          They do not interpret the returned value as a compile-time `true`. Requiring exactly `bool` still matters;
///          accepting an arbitrary callable (for example one returning an integer tag or `void`) would let an unrelated
///          overload opt the stream into that cursor policy accidentally.
template <typename T>
concept has_obuffer_is_line_buffering_define = requires(T outstm) {
	{ obuffer_is_line_buffering_define(outstm) } -> ::std::same_as<bool>;
};

template <typename stmtype>
concept has_any_of_write_or_seek_pwrite_bytes_operations =
	::fast_io::operations::decay::defines::has_any_of_write_bytes_operations<stmtype> ||
	(::fast_io::operations::decay::defines::has_output_or_io_stream_seek_bytes_define<stmtype> &&
	 ::fast_io::operations::decay::defines::has_any_of_pwrite_bytes_operations<stmtype>);

template <typename stmtype>
concept has_any_of_write_or_seek_pwrite_operations =
	::fast_io::operations::decay::defines::has_any_of_write_operations<stmtype> ||
	(::fast_io::operations::decay::defines::has_output_or_io_stream_seek_define<stmtype> &&
	 ::fast_io::operations::decay::defines::has_any_of_pwrite_operations<stmtype>);

template <typename stmtype>
concept writable =
	has_any_of_write_or_seek_pwrite_operations<stmtype> ||
	(sizeof(typename stmtype::output_char_type) == 1 && has_any_of_write_or_seek_pwrite_bytes_operations<stmtype>);

template <typename stmtype>
concept bytes_writable =
	has_any_of_write_or_seek_pwrite_bytes_operations<stmtype> ||
	(sizeof(typename stmtype::output_char_type) == 1 && has_any_of_write_or_seek_pwrite_operations<stmtype>);

/**
 * @brief Non-cursor-mutating Positioned (`P`) output capability on a normalized observer.
 * @details Formal Invariant (Non-Cursor-Mutation & DAG Acyclicity):
 *   - `P` (`pwrite_*`) MUST NEVER synthesize via `(seek + write + seek)`, which mutates the
 *     persistent device cursor (`dev_cur`), races under concurrent multi-threaded `P` access,
 *     leaves a corrupted cursor on exception, and creates a cycle with `S`-from-`(seek + P)`.
 *   - Therefore `pwritable` / `bytes_pwritable` depend strictly on genuine non-mutating
 *     5-argument `pwrite_*_define(obs, ..., off, sdir)` providers.
 */
template <typename stmtype>
concept pwritable =
	::fast_io::operations::decay::defines::has_any_of_pwrite_operations<stmtype> ||
	(sizeof(typename stmtype::output_char_type) == 1 &&
	 ::fast_io::operations::decay::defines::has_any_of_pwrite_bytes_operations<stmtype>);

template <typename stmtype>
concept bytes_pwritable =
	::fast_io::operations::decay::defines::has_any_of_pwrite_bytes_operations<stmtype> ||
	(sizeof(typename stmtype::output_char_type) == 1 &&
	 ::fast_io::operations::decay::defines::has_any_of_pwrite_operations<stmtype>);

/// @brief Recognizes a compile-time minimum-capacity guarantee and its matching refill operation.
/// @details The print cost model uses the advertised size as a non-type constant before any stream object exists.
///          Checking only an exact return type still admits a run-time function and later produces a hard error in a
///          variable template. Forming `compile_time_size_constant` is the SFINAE-friendly constant-expression proof.
///          A zero guarantee cannot enable a fast path, while values outside the pointer-difference domain cannot
///          describe one valid C++ put area. The refill operation returns `void` because its only result is the new
///          begin/current/end state queried after the call.
template <typename T>
concept has_obuffer_minimum_size_operations =
	requires {
		typename ::fast_io::details::compile_time_size_constant<obuffer_minimum_size_define(
			::fast_io::io_reserve_type<typename T::output_char_type, T>)>;
		{
			obuffer_minimum_size_define(::fast_io::io_reserve_type<typename T::output_char_type, T>)
		} -> ::std::same_as<::std::size_t>;
		requires(obuffer_minimum_size_define(
					 ::fast_io::io_reserve_type<typename T::output_char_type, T>) != 0u);
		requires(obuffer_minimum_size_define(
					 ::fast_io::io_reserve_type<typename T::output_char_type, T>) <
				 static_cast<::std::size_t>(PTRDIFF_MAX));
	} &&
	requires(T outstm) {
		{ obuffer_minimum_size_flush_prepare_define(outstm) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_obuffer_flush_reserve_define = requires(T outstm, ::std::size_t to_reserve) {
	{ obuffer_flush_reserve_define(outstm, to_reserve) } -> ::std::same_as<void>;
};

} // namespace operations::decay::defines

} // namespace fast_io
