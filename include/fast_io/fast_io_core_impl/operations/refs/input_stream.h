#pragma once

/*
 * Normalized input-device capability matrix (CPO level).
 *
 * Against an input observer that has already crossed `input_stream_ref`, this
 * file recognizes coherent ibuffer cursors, whole-record `status_scan_define`,
 * typed and byte reads, sequential and positioned reads, some/all variants,
 * and contiguous/scatter forms. Composite `readable` concepts summarize which
 * primitive synthesis paths are available. No target scanning or refill loop
 * is executed here; scan/read algorithms consume these exact capabilities.
 */

namespace fast_io
{

namespace operations::decay::defines
{

// `has_ibuffer_basic_operations` is defined canonically in `concepts/region_io.h`
// so Layer 0 device concepts and Layer 1 operations share one C++20 atomic identity.

/// @brief Detects the exact status-scan expression that the dispatcher will invoke.
/// @details The former probe hard-coded an integer and a `<true>` template argument, while dispatch called an
///          unqualified non-templated expression with the actual scanner pack. A stream specialized for a textual
///          scanner could therefore be rejected, and a stream satisfying only the probe could still fail in the body.
///          Parameterizing the concept by Args makes recognition and invocation the same expression.
template <typename T, typename... Args>
concept has_status_scan_define = requires(T optstm, Args... args) {
	{ status_scan_define(optstm, args...) } -> ::std::same_as<bool>;
};

// Scalar `some`, scatter `some`, and `all` atomic read/pread CPO concepts
// (`has_read_*_define`, `has_pread_*_define`, `has_any_of_read_*`, `has_any_of_pread_*`)
// are defined canonically in `concepts/region_io.h` so both Layer 0 device concepts
// and Layer 1 operations share one C++20 atomic constraint identity.

template <typename T>
concept has_read_some_buffered_define = has_ibuffer_basic_operations<T> && requires(T &stream, typename T::input_char_type *ptr) {
	{ read_some_buffered_define(stream, ptr, ptr) } -> ::std::same_as<typename T::input_char_type *>;
};

/// @brief Recognizes input buffers that can report whether their current end is terminal.
/// @details The query is made on the already-decayed input observer. The old probe misspelled the customization
///          and routed the object through `output_stream_ref`, making every existing buffer-view and memory-map marker
///          invisible. Terminal knowledge lets hybrid scanners accept a successful parse ending exactly at `end`
///          without a speculative second parse. The bool value, rather than CPO presence, is the assertion: a backend
///          may use one observer type for run-time terminal and refillable modes. The exact result type keeps an
///          unrelated query with the same spelling from becoming a capability.
template <typename T>
concept has_ibuffer_underflow_never_define = requires(T instm) {
	{
		ibuffer_underflow_never(instm)
	} -> ::std::same_as<bool>;
};

template <typename stmtype>
concept has_any_of_read_or_seek_pread_bytes_operations =
	::fast_io::operations::decay::defines::has_any_of_read_bytes_operations<stmtype> ||
	(::fast_io::operations::decay::defines::has_input_or_io_stream_seek_bytes_define<stmtype> &&
	 ::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<stmtype>);

template <typename stmtype>
concept has_any_of_read_or_seek_pread_operations =
	::fast_io::operations::decay::defines::has_any_of_read_operations<stmtype> ||
	(::fast_io::operations::decay::defines::has_input_or_io_stream_seek_define<stmtype> &&
	 ::fast_io::operations::decay::defines::has_any_of_pread_operations<stmtype>);

template <typename stmtype>
concept readable =
	has_any_of_read_or_seek_pread_operations<stmtype> ||
	(sizeof(typename stmtype::input_char_type) == 1 && has_any_of_read_or_seek_pread_bytes_operations<stmtype>);

template <typename stmtype>
concept bytes_readable =
	has_any_of_read_or_seek_pread_bytes_operations<stmtype> ||
	(sizeof(typename stmtype::input_char_type) == 1 && has_any_of_read_or_seek_pread_operations<stmtype>);

/**
 * @brief Non-cursor-mutating Positioned (`P`) input capability on a normalized observer.
 * @details Formal Invariant (Non-Cursor-Mutation & DAG Acyclicity):
 *   - `P` (`pread_*`) MUST NEVER synthesize via `(seek + read + seek)`, which mutates the
 *     persistent device cursor (`dev_cur`), races under concurrent multi-threaded `P` access,
 *     leaves a corrupted cursor on exception, and creates a cycle with `S`-from-`(seek + P)`.
 *   - Therefore `preadable` / `bytes_preadable` depend strictly on genuine non-mutating
 *     5-argument `pread_*_define(obs, ..., off, sdir)` providers.
 */
template <typename stmtype>
concept preadable =
	::fast_io::operations::decay::defines::has_any_of_pread_operations<stmtype> ||
	(sizeof(typename stmtype::input_char_type) == 1 &&
	 ::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<stmtype>);

template <typename stmtype>
concept bytes_preadable =
	::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<stmtype> ||
	(sizeof(typename stmtype::input_char_type) == 1 &&
	 ::fast_io::operations::decay::defines::has_any_of_pread_operations<stmtype>);

/// @brief Recognizes a compile-time minimum input-window guarantee and its matching refill operation.
/// @details Consumers use the reported value as a non-type constant before an input object exists. Exact `size_t`
///          return typing alone still admits a run-time CPO and fails later in a variable template. Forming
///          `compile_time_size_constant` proves constant evaluation; nonzero and pointer-difference bounds prove that
///          the value describes one useful C++ buffer range. The prepare CPO returns exactly void because completion
///          is represented solely by the subsequently queried begin/current/end cursor state.
template <typename T>
concept has_ibuffer_minimum_size_operations =
	requires {
		typename ::fast_io::details::compile_time_size_constant<ibuffer_minimum_size_define(
			::fast_io::io_reserve_type<typename T::input_char_type, T>)>;
		{
			ibuffer_minimum_size_define(::fast_io::io_reserve_type<typename T::input_char_type, T>)
		} -> ::std::same_as<::std::size_t>;
		requires(ibuffer_minimum_size_define(
					 ::fast_io::io_reserve_type<typename T::input_char_type, T>) != 0u);
		requires(ibuffer_minimum_size_define(
					 ::fast_io::io_reserve_type<typename T::input_char_type, T>) <
				 static_cast<::std::size_t>(PTRDIFF_MAX));
	} &&
	requires(T instm) {
		{
			ibuffer_minimum_size_underflow_all_prepare_define(instm)
		} -> ::std::same_as<void>;
	};

} // namespace operations::decay::defines

} // namespace fast_io
