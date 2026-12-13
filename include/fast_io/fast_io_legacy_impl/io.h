#pragma once

/*
 * Public IO scenario facade (IO level).
 *
 * `fast_io::io::print`, `println`, `perr`, `perrln`, `panic`, `panicln`, and
 * `scan` add user-facing operation semantics around the generic freestanding
 * engines. This level distinguishes an explicit stream from a default native
 * sink, checks character-domain diagnostics, owns newline/error/cold/terminate
 * behavior, and converts reporting scan results to the documented public
 * result. It then normalizes the stream exactly once and enters the same
 * pre-normalization/decay print core used by
 * `operations::print_freestanding`, or the corresponding scan decay operation.
 *
 * The facade does not implement value formatting or raw device transfer.
 * Printable/scannable objects are normalized by the IO protocols, complete
 * operation strategy is selected by the freestanding engines, and final
 * read/write capability is supplied by device CPOs.
 */

#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
#include "defined_types.h"
#endif

namespace fast_io
{

namespace details::stream_segmented_io
{

template <typename T>
concept sync_explicit_output_stream_handle =
	::fast_io::operations::defines::has_output_or_io_stream_ref_define<::std::remove_reference_t<T> &>
#if defined(__HERBCEPTIONS__)
	|| ::fast_io::details::has_sync_transcode_print<T>
#endif
	;

template <typename T>
concept sync_explicit_input_stream_handle =
	::fast_io::operations::defines::has_input_or_io_stream_ref_define<::std::remove_reference_t<T> &>;

template <typename T>
concept stream_output_coordinate_seekable =
#if defined(__HERBCEPTIONS__)
	!::fast_io::details::has_sync_transcode_print<T> &&
#endif
	::fast_io::seekable_stream_output_device<T>;

template <typename T>
concept stream_input_coordinate_seekable =
	::fast_io::seekable_stream_input_device<T>;

template <::fast_io::io_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::details::positioned_intfpos_pair
extract_stream_seek_pair(Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::task_cur_coordinate<Pos>)
	{
		return {::fast_io::details::checked_positioned_scale_unit<char>(
					::fast_io::details::extract_coordinate_offset(pos)),
				::fast_io::seekdir::cur};
	}
	else
	{
		return ::fast_io::details::extract_positioned_intfpos_pair(pos);
	}
}

template <typename OutObs, ::fast_io::io_coordinate Pos>
inline constexpr void seek_normalized_output_observer(OutObs &outref, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	using obs_t = ::std::remove_cvref_t<OutObs>;
	auto const [off, sdir]{extract_stream_seek_pair(pos)};
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<obs_t>)
	{
		(void)::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(outref, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t>)
	{
		(void)::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(outref, off, sdir);
	}
	else
	{
		using char_type = typename obs_t::output_char_type;
		constexpr ::fast_io::intfpos_t unit_sz{static_cast<::fast_io::intfpos_t>(sizeof(char_type))};
		if constexpr (sizeof(char_type) > 1u)
		{
			if ((off % unit_sz) != 0) [[unlikely]]
			{
				::fast_io::details::raise_region_invalid();
			}
		}
		::fast_io::intfpos_t const unit_off{sizeof(char_type) == 1u ? off : (off / unit_sz)};
		if constexpr (::fast_io::operations::decay::defines::output_stream_seek_dispatchable<obs_t>)
		{
			(void)::fast_io::operations::decay::output_stream_seek_decay_dispatch(outref, unit_off, sdir);
		}
		else
		{
			(void)::fast_io::operations::decay::io_stream_seek_decay_dispatch(outref, unit_off, sdir);
		}
	}
}

template <typename InObs, ::fast_io::io_coordinate Pos>
inline constexpr void seek_normalized_input_observer(InObs &inref, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	using obs_t = ::std::remove_cvref_t<InObs>;
	auto const [off, sdir]{extract_stream_seek_pair(pos)};
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<obs_t>)
	{
		(void)::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(inref, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t>)
	{
		(void)::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(inref, off, sdir);
	}
	else
	{
		using char_type = typename obs_t::input_char_type;
		constexpr ::fast_io::intfpos_t unit_sz{static_cast<::fast_io::intfpos_t>(sizeof(char_type))};
		if constexpr (sizeof(char_type) > 1u)
		{
			if ((off % unit_sz) != 0) [[unlikely]]
			{
				::fast_io::details::raise_region_invalid();
			}
		}
		::fast_io::intfpos_t const unit_off{sizeof(char_type) == 1u ? off : (off / unit_sz)};
		if constexpr (::fast_io::operations::decay::defines::input_stream_seek_dispatchable<obs_t>)
		{
			(void)::fast_io::operations::decay::input_stream_seek_decay_dispatch(inref, unit_off, sdir);
		}
		else
		{
			(void)::fast_io::operations::decay::io_stream_seek_decay_dispatch(inref, unit_off, sdir);
		}
	}
}

template <bool SegLine, typename CharType, typename OutRef>
struct stream_print_payload_slice_invoker
{
	OutRef *out_ptr;

	template <typename... PArgs>
	FAST_IO_GNU_ALWAYS_INLINE constexpr void
	operator()(PArgs &&...pargs) const FAST_IO_HERBCEPTIONS_THROWS
	{
		constexpr bool seg_ok{
			::fast_io::operations::defines::print_freestanding_params_okay<
				CharType, PArgs &&...>};
		static_assert(seg_ok, "some types are not printable for print on the provided output stream");
		if constexpr (seg_ok)
		{
#if defined(__HERBCEPTIONS__)
			if constexpr (::fast_io::details::checked_print_record<SegLine, OutRef &, PArgs &&...>)
			{
				::fast_io::details::print_checked_record<SegLine>(*out_ptr, pargs...);
			}
			else
#endif
			{
				::fast_io::operations::decay::print_freestanding_compiler_constant_pre_normalization<
					SegLine>(*out_ptr, pargs...);
			}
		}
	}
};

template <bool Line, ::std::size_t S, typename CharType, typename... Args, typename OutRef, typename Tuple>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
stream_print_run_one_segment(OutRef &outref, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	using plan_t = ::fast_io::details::segmented_io::io_segment_plan<Args...>;
	constexpr auto seg{::fast_io::details::segmented_io::io_segment_plan_v<Args...>.segments[S]};
	constexpr bool seg_line{Line && (S + 1u == plan_t::segment_count)};
	if constexpr (seg.has_anchor)
	{
		seek_normalized_output_observer(
			outref, ::fast_io::details::segmented_io::forward_tuple_elem<seg.anchor_idx>(tup));
	}
	if constexpr (seg.payload_len != 0u || seg_line)
	{
		::fast_io::details::segmented_io::invoke_payload_slice<seg.payload_begin, seg.payload_len>(
			stream_print_payload_slice_invoker<seg_line, CharType, ::std::remove_reference_t<OutRef>>{
				__builtin_addressof(outref)},
			tup);
	}
}

template <bool Line, typename CharType, typename... Args, typename OutRef, typename Tuple, ::std::size_t... S>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
stream_print_run_all_segments(::std::index_sequence<S...>, OutRef &outref, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	(stream_print_run_one_segment<Line, S, CharType, Args...>(outref, tup), ...);
}

template <bool Line, typename T, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
print_segmented_explicit_stream(T &&t, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::basic_output_operation_guard<T &&> guard{t};
	decltype(auto) outref = guard.ref();
	using normalized_output = ::std::remove_cvref_t<decltype(outref)>;
	using char_type = typename normalized_output::output_char_type;
	using plan_t = ::fast_io::details::segmented_io::io_segment_plan<Args...>;
	auto tup{::fast_io::containers::forward_as_tuple(::std::forward<Args>(args)...)};
	stream_print_run_all_segments<Line, char_type, Args...>(
		::std::make_index_sequence<plan_t::segment_count>{}, outref, tup);
	guard.commit();
}

template <typename InRef>
struct stream_scan_payload_slice_invoker
{
	InRef *in_ptr;

	template <typename... PArgs>
	FAST_IO_GNU_ALWAYS_INLINE constexpr void
	operator()(PArgs &&...pargs) const FAST_IO_HERBCEPTIONS_THROWS
	{
		if constexpr ((::fast_io::details::decay::scan_semantic_target_argument_v<PArgs &&> || ...))
		{
			auto *ptr{in_ptr};
			auto run_flat = [ptr](auto &&...flat_args) FAST_IO_HERBCEPTIONS_THROWS -> void {
				::fast_io::operations::scan_explicit_normalized_ref_fastpath(
					*ptr, ::std::forward<decltype(flat_args)>(flat_args)...);
			};
			::fast_io::operations::decay::scan_semantic_targets_expand(
				run_flat, ::std::forward<PArgs>(pargs)...);
		}
		else
		{
			::fast_io::operations::scan_explicit_normalized_ref_fastpath(
				*in_ptr, ::std::forward<PArgs>(pargs)...);
		}
	}
};

template <::std::size_t S, typename... Args, typename InRef, typename Tuple>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
stream_scan_run_one_segment(InRef &inref, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr auto seg{::fast_io::details::segmented_io::io_segment_plan_v<Args...>.segments[S]};
	if constexpr (seg.has_anchor)
	{
		seek_normalized_input_observer(
			inref, ::fast_io::details::segmented_io::forward_tuple_elem<seg.anchor_idx>(tup));
	}
	if constexpr (seg.payload_len != 0u)
	{
		::fast_io::details::segmented_io::invoke_payload_slice<seg.payload_begin, seg.payload_len>(
			stream_scan_payload_slice_invoker<::std::remove_reference_t<InRef>>{
				__builtin_addressof(inref)},
			tup);
	}
}

template <typename... Args, typename InRef, typename Tuple, ::std::size_t... S>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
stream_scan_run_all_segments(::std::index_sequence<S...>, InRef &inref, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	(stream_scan_run_one_segment<S, Args...>(inref, tup), ...);
}

template <typename Input, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
scan_segmented_explicit_stream(Input &in, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(in);
	using plan_t = ::fast_io::details::segmented_io::io_segment_plan<Args...>;
	auto tup{::fast_io::containers::forward_as_tuple(::std::forward<Args>(args)...)};
	stream_scan_run_all_segments<Args...>(
		::std::make_index_sequence<plan_t::segment_count>{}, inref, tup);
}

} // namespace details::stream_segmented_io

inline namespace io
{

// All explicit-output print facades below establish the same operation
// lifetime boundary. A borrowed/lvalue stream is merely normalized once; an
// opted-in owning temporary is checked-finished only after successful emission.
// This applies uniformly to print/println, diagnostic output, and debug output.

/** @brief Prints arguments to an explicit stream or the default output fallback. */
#if defined(__HERBCEPTIONS__)
template <typename T, typename... Args>
	requires((::fast_io::details::has_sync_transcode_print<T> || ::fast_io::details::checked_print_record<false, T, Args...>) &&
			 !::fast_io::details::pack_has_io_coordinate_v<T, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...>)
inline void print(T &&t, Args &&...args) throws
{
	if constexpr (::fast_io::details::has_sync_transcode_print<T>)
	{
		::fast_io::details::sync_print_transcode<false>(::std::forward<T>(t), ::std::forward<Args>(args)...);
	}
	else
	{
		::fast_io::details::print_checked_record<false>(::std::forward<T>(t), ::std::forward<Args>(args)...);
	}
}
#endif

template <typename T, typename... Args>
	requires(
#if defined(__HERBCEPTIONS__)
		!::fast_io::details::has_sync_transcode_print<T> && !::fast_io::details::checked_print_record<false, T, Args...> &&
#endif
		!::fast_io::details::pack_has_io_coordinate_v<T, Args...> &&
		!::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
		!::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
		(!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
		!::fast_io::details::has_parallel_intent<T, Args...>)
// GCC 11--16 leave this facade outlined at -O3. That boundary hides source-expression constants from the core
// __builtin_constant_p gate and adds a public-wrapper call to the unknown-value path. Removing only this marker makes
// every tested constant int/double obuffer wrapper call the runtime formatter; on GCC 11 and 12 it also slows a runtime
// int/double obuffer loop by 10--12%. This is a measured compile-time tradeoff: at sixteen call sites forcing costs
// roughly 1.5--2.8x compilation across GCC 11--16, but runtime text changes by only about -1.5% to +3% because the
// compiler still shares the lower continuation. An explicitly noinline continuation was rejected because it reproduced
// an approximately 12% runtime regression. Clang 17--23 performs that direct-scalar facade decision unaided. A separate
// recursive dynamic-star condition audit proves that this same facade is jointly necessary in the six-edge chain on
// Clang 21--23: deleting it restores a reachable proxy/native formatter graph after the format level has selected the
// active IO record. Clang 16--20 still fail with the complete chain and add 6.8--22.1 KiB of text, so the Clang range
// starts at the first proved endpoint and remains future-open.
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 21 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr void print(T &&t, Args &&...args)
{
	constexpr bool device_and_type_ok{
		::fast_io::operations::defines::print_freestanding_okay_for_line<false, T, Args...>};
	if constexpr (device_and_type_ok)
	{
		// Emit to the explicit device under one success-only output guard.
		::fast_io::operations::basic_output_operation_guard<T &&> guard{t};
		decltype(auto) outref = guard.ref();
		using normalized_output = ::std::remove_cvref_t<decltype(outref)>;
		using char_type = typename normalized_output::output_char_type;
		if constexpr (::fast_io::details::decay::print_fixed_public_run_available<
						  normalized_output, char_type, decltype(args)...>())
		{
			::fast_io::details::decay::print_fixed_public_run<false, normalized_output, char_type>(outref, args...);
		}
		else
		{
			::fast_io::operations::decay::
				print_freestanding_compiler_constant_pre_normalization<false>(
					outref, args...);
		}
		guard.commit();
	}
	else
	{
		// Diagnose the explicit form or reinterpret the first argument as payload.
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES)) &&                                     \
	__has_include(<stdio.h>)
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		if constexpr (device_ok)
		{
			// The first argument is a device, so only argument printability failed.
			if constexpr (::fast_io::details::has_raw_print_arg<Args...>)
			{
				// Produce the dedicated diagnostic for forbidden raw print arguments.
				::fast_io::details::print_raw_static_assert<Args...>();
			}
			else
			{
				// Report the general explicit-device printable constraint failure.
				static_assert(device_and_type_ok,
							  "some types are not printable for print on the provided output stream");
			}
		}
		else
		{
			// Treat all arguments as payload for the hosted default output stream.
			constexpr bool type_ok{::fast_io::operations::defines::print_freestanding_params_okay<char, T, Args...>};
			if constexpr (type_ok)
			{
				// Continue through the default-output source-normalization boundary.
				::fast_io::details::print_after_source_pre_normalization<false>(
					t, args...);
			}
			else
			{
				// Diagnose invalid payload types without touching the default device.
				if constexpr (::fast_io::details::has_raw_print_arg<T, Args...>)
				{
					// Prefer the more actionable raw-argument diagnostic.
					::fast_io::details::print_raw_static_assert<T, Args...>();
				}
				else
				{
					// Report the default-output printable constraint failure.
					// clang-format off
static_assert(type_ok, "some types are not printable for print on default C's stdout");
					// clang-format on
				}
			}
		}
#else
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		// clang-format off
static_assert(device_ok, "freestanding environment must provide IO device for print");
static_assert(device_and_type_ok, "some types are not printable for print");
		// clang-format on
#endif
	}
}

/** @brief Prints arguments followed by a newline with guarded output lifetime. */
#if defined(__HERBCEPTIONS__)
template <typename T, typename... Args>
	requires((::fast_io::details::has_sync_transcode_print<T> || ::fast_io::details::checked_print_record<true, T, Args...>) &&
			 !::fast_io::details::pack_has_io_coordinate_v<T, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...>)
inline void println(T &&t, Args &&...args) throws
{
	if constexpr (::fast_io::details::has_sync_transcode_print<T>)
	{
		::fast_io::details::sync_print_transcode<true>(::std::forward<T>(t), ::std::forward<Args>(args)...);
	}
	else
	{
		::fast_io::details::print_checked_record<true>(::std::forward<T>(t), ::std::forward<Args>(args)...);
	}
}
#endif

template <typename T, typename... Args>
	requires(
#if defined(__HERBCEPTIONS__)
		!::fast_io::details::has_sync_transcode_print<T> && !::fast_io::details::checked_print_record<true, T, Args...> &&
#endif
		!::fast_io::details::pack_has_io_coordinate_v<T, Args...> &&
		!::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
		!::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
		(!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
		!::fast_io::details::has_parallel_intent<T, Args...>)
// Keep the line-terminating facade on the same measured GCC policy as print. GCC 11--16 otherwise outline it and lose
// both caller-expression constant discovery and the small unknown-value hot path, whereas Clang 17--23 needs no
// override. The lower continuation remains compiler-shareable, which bounds text growth at larger call-site counts.
#if defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr void println(T &&t, Args &&...args)
{
	constexpr bool device_and_type_ok{
		::fast_io::operations::defines::print_freestanding_okay_for_line<true, T, Args...>};
	if constexpr (device_and_type_ok)
	{
		// Emit the explicit line record under one success-only output guard.
		::fast_io::operations::basic_output_operation_guard<T &&> guard{t};
		decltype(auto) outref = guard.ref();
		using normalized_output = ::std::remove_cvref_t<decltype(outref)>;
		using char_type = typename normalized_output::output_char_type;
		if constexpr (::fast_io::details::decay::print_fixed_public_run_available<
						  normalized_output, char_type, decltype(args)...>())
		{
			::fast_io::details::decay::print_fixed_public_run<true, normalized_output, char_type>(outref, args...);
		}
		else
		{
			::fast_io::operations::decay::
				print_freestanding_compiler_constant_pre_normalization<true>(
					outref, args...);
		}
		guard.commit();
	}
	else
	{
		// Diagnose the explicit form or select hosted default-output semantics.
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES)) &&                                     \
	__has_include(<stdio.h>)
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		if constexpr (device_ok)
		{
			// The explicit device is valid, leaving only payload-type failure.
			if constexpr (::fast_io::details::has_raw_print_arg<Args...>)
			{
				// Produce the dedicated forbidden-raw-argument diagnostic.
				::fast_io::details::print_raw_static_assert<Args...>();
			}
			else
			{
				// Report the general explicit-device printable failure.
				static_assert(device_and_type_ok,
							  "some types are not printable for println on the provided output stream");
			}
		}
		else
		{
			// Treat the first argument as payload for hosted default output.
			constexpr bool type_ok{::fast_io::operations::defines::print_freestanding_params_okay<char, T, Args...>};
			if constexpr (type_ok)
			{
				// Continue through default-output normalization with line semantics.
				::fast_io::details::print_after_source_pre_normalization<true>(
					t, args...);
			}
			else
			{
				// Diagnose payloads before any default device is observed.
				if constexpr (::fast_io::details::has_raw_print_arg<T, Args...>)
				{
					// Prefer the dedicated raw-argument constraint diagnostic.
					::fast_io::details::print_raw_static_assert<T, Args...>();
				}
				else
				{
					// Report the default-output line-printable failure.
					static_assert(type_ok, "some types are not printable for print on default C's stdout");
				}
			}
		}
#else
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		// clang-format off
static_assert(device_ok, "freestanding environment must provide IO device for println");
static_assert(device_and_type_ok, "some types are not printable for println");
		// clang-format on
#endif
	}
}

/** @brief Prints diagnostics without a newline under guarded output lifetime. */
template <typename T, typename... Args>
inline constexpr void perr(T &&t, Args &&...args)
{
	constexpr bool device_and_type_ok{
		::fast_io::operations::defines::print_freestanding_okay_for_line<false, T, Args...>};
	if constexpr (device_and_type_ok)
	{
		// Emit to the explicit diagnostic device under one output guard.
		::fast_io::operations::basic_output_operation_guard<T &&> guard{t};
		decltype(auto) outref = guard.ref();
		::fast_io::operations::decay::
			print_freestanding_compiler_constant_pre_normalization_cold<false>(
				outref, args...);
		guard.commit();
	}
	else
	{
		// Diagnose the explicit form or select the hosted native error sink.
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && !defined(_LIBCPP_FREESTANDING) && \
	  !defined(__AVR__)) ||                                                                                            \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		if constexpr (device_ok)
		{
			// The explicit device is valid, so diagnose its payload arguments.
			if constexpr (::fast_io::details::has_raw_print_arg<Args...>)
			{
				// Produce the dedicated forbidden-raw-argument diagnostic.
				::fast_io::details::print_raw_static_assert<Args...>();
			}
			else
			{
				// Report the general explicit diagnostic-print constraint failure.
				static_assert(device_and_type_ok,
							  "some types are not printable for perr on the provided output stream");
			}
		}
		else
		{
			// Treat every argument as payload for the native error sink.
			constexpr bool type_ok{::fast_io::operations::defines::print_freestanding_params_okay<char, T, Args...>};
			if constexpr (type_ok)
			{
				// Continue through the cold default-error normalization path.
				::fast_io::details::perr_after_source_pre_normalization<false>(
					t, args...);
			}
			else
			{
				// Diagnose invalid payload before obtaining the error sink.
				if constexpr (::fast_io::details::has_raw_print_arg<T, Args...>)
				{
					// Prefer the dedicated raw-argument diagnostic.
					::fast_io::details::print_raw_static_assert<T, Args...>();
				}
				else
				{
					// Report the native-error printable constraint failure.
					// clang-format off
static_assert(type_ok, "some types are not printable for perr on native err");
					// clang-format on
				}
			}
		}
#else
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		// clang-format off
static_assert(device_ok, "freestanding environment must provide IO device for perr");
static_assert(device_and_type_ok, "some types are not printable for perr");
		// clang-format on
#endif
	}
}

/** @brief Prints diagnostics plus a newline under guarded output lifetime. */
template <typename T, typename... Args>
inline constexpr void perrln(T &&t, Args &&...args)
{
	constexpr bool device_and_type_ok{
		::fast_io::operations::defines::print_freestanding_okay_for_line<true, T, Args...>};
	if constexpr (device_and_type_ok)
	{
		// Emit the explicit diagnostic line under one output guard.
		::fast_io::operations::basic_output_operation_guard<T &&> guard{t};
		decltype(auto) outref = guard.ref();
		::fast_io::operations::decay::
			print_freestanding_compiler_constant_pre_normalization_cold<true>(
				outref, args...);
		guard.commit();
	}
	else
	{
		// Diagnose the explicit form or select the hosted native error sink.
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && !defined(_LIBCPP_FREESTANDING) && \
	  !defined(__AVR__)) ||                                                                                            \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		if constexpr (device_ok)
		{
			// The explicit device is valid, so diagnose only its payload.
			if constexpr (::fast_io::details::has_raw_print_arg<Args...>)
			{
				// Produce the dedicated forbidden-raw-argument diagnostic.
				::fast_io::details::print_raw_static_assert<Args...>();
			}
			else
			{
				// Report the general explicit diagnostic-line constraint failure.
				static_assert(device_and_type_ok,
							  "some types are not printable for perrln on the provided output stream");
			}
		}
		else
		{
			// Treat every argument as payload for the native error sink.
			constexpr bool type_ok{::fast_io::operations::defines::print_freestanding_params_okay<char, T, Args...>};
			if constexpr (type_ok)
			{
				// Continue through cold default-error normalization with a newline.
				::fast_io::details::perr_after_source_pre_normalization<true>(
					t, args...);
			}
			else
			{
				// Diagnose invalid payload before obtaining the error sink.
				if constexpr (::fast_io::details::has_raw_print_arg<T, Args...>)
				{
					// Prefer the dedicated raw-argument diagnostic.
					::fast_io::details::print_raw_static_assert<T, Args...>();
				}
				else
				{
					// Report the native-error line-printable constraint failure.
					// clang-format off
static_assert(type_ok, "some types are not printable for perrln on native err");
					// clang-format on
				}
			}
		}
#else
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		// clang-format off
static_assert(device_ok, "freestanding environment must provide IO device for perrln");
static_assert(device_and_type_ok, "some types are not printable for perrln");
		// clang-format on
#endif
	}
}

namespace panic_details
{

/// @brief Owns panic's exact historical perr/catch/terminate operation in a dedicated cold continuation.
/// @details This is a semantic fallback boundary, not a promise that an outlined public panic wrapper adds no call
///          frame. Current compilers may retain both functions when their noreturn/cold inline threshold is zero.
template <bool line, typename... Args>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
[[noreturn]] inline constexpr void fallback(Args &&...args) noexcept
{
#ifdef __cpp_exceptions
	try
	{
#endif
		if constexpr (sizeof...(Args) == 0u)
		{
			// A hosted source-free panic still owns one diagnostic print record.
			// The default error sink is normalized once, after which the print
			// level invokes an exact empty-status operation, emits a requested
			// newline, or discards an unobservable non-line record. A freestanding
			// build has no library-owned default error sink and terminates directly.
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
			::fast_io::details::perr_after_source_pre_normalization<line>();
#endif
		}
		else if constexpr (line)
		{
			// Route a nonempty line panic through the diagnostic newline facade.
			::fast_io::io::perrln(::std::forward<Args>(args)...);
		}
		else
		{
			// Route a nonempty non-line panic through the diagnostic facade.
			::fast_io::io::perr(::std::forward<Args>(args)...);
		}
#ifdef __cpp_exceptions
	}
	catch (...)
	{
		// Panic suppresses diagnostic failures because termination is unconditional.
	}
#endif
	::fast_io::fast_terminate();
}

} // namespace panic_details

/// @brief Prints an optional diagnostic through perr and terminates.
/// @details The speculative source gate is deliberately ordinary-inline. Current Clang and GCC may outline a noreturn
///          call at an effective zero inline threshold, in which case caller-literal `__builtin_constant_p` evidence is
///          unavailable and the exact cold fallback is selected. Do not force this diagnostic front door inline merely
///          to recover that optional strategy; the structural gate remains here for callers/targets which inline it
///          naturally and for future source representations carrying compile-time storage in their type. Consequently
///          this interface promises neither caller-literal folding nor a single generated call frame on current tools.
///          A source-free call still enters the same cold print-level fallback: ordinary native error output ignores
///          the empty record, while a future default sink with an exact zero-argument status operation may observe it.
template <typename... Args>
[[noreturn]] inline constexpr void panic(Args &&...args) noexcept
{
	if constexpr (sizeof...(Args) == 0u)
	{
		// A source-free panic uses the dedicated default diagnostic fallback.
		::fast_io::io::panic_details::fallback<false>();
	}
	else
	{
		// Try the constant diagnostic arm before the exact cold fallback.
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
#ifdef __cpp_exceptions
		try
		{
			// Isolate optional diagnostic work from the termination guarantee.
#endif
			if (::fast_io::details::
					panic_try_compiler_constant_pre_normalization<false, Args...>(args...))
			{
				// Successful emission terminates before fallback can repeat it.
				::fast_io::fast_terminate();
			}
#ifdef __cpp_exceptions
		}
		catch (...)
		{
			// Convert any diagnostic exception to immediate termination.
			::fast_io::fast_terminate();
		}
#endif
#endif
		::fast_io::io::panic_details::fallback<false>(
			::std::forward<Args>(args)...);
	}
}

/** @brief Prints a line diagnostic if possible and unconditionally terminates. */
template <typename... Args>
	requires(sizeof...(Args) != 0)
[[noreturn]] inline constexpr void panicln(Args &&...args) noexcept
{
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
#ifdef __cpp_exceptions
	try
	{
		// Isolate optional line-diagnostic work from the termination guarantee.
#endif
		if (::fast_io::details::
				panic_try_compiler_constant_pre_normalization<true, Args...>(args...))
		{
			// Successful line emission terminates before fallback can repeat it.
			::fast_io::fast_terminate();
		}
#ifdef __cpp_exceptions
	}
	catch (...)
	{
		// Convert any line-diagnostic exception to immediate termination.
		::fast_io::fast_terminate();
	}
#endif
#endif
	::fast_io::io::panic_details::fallback<true>(
		::std::forward<Args>(args)...);
}

// Allow debug print
#ifndef FAST_IO_DISABLE_DEBUG_PRINT
// With debugging. We output to POSIX fd or Win32 Handle directly instead of C's stdout.
/** @brief Emits debug arguments without a newline under guarded output lifetime. */
template <typename T, typename... Args>
inline constexpr void debug_print(T &&t, Args &&...args)
{
	constexpr bool device_and_type_ok{
		::fast_io::operations::defines::print_freestanding_okay_for_line<false, T, Args...>};
	if constexpr (device_and_type_ok)
	{
		// Emit to the explicit debug device under one success-only output guard.
		::fast_io::operations::basic_output_operation_guard<T &&> guard{t};
		decltype(auto) outref = guard.ref();
		::fast_io::operations::decay::
			print_freestanding_compiler_constant_pre_normalization<false>(
				outref, args...);
		guard.commit();
	}
	else
	{
		// Diagnose the explicit form or select the native debug-output fallback.
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		if constexpr (device_ok)
		{
			// The explicit debug device is valid, so diagnose its payload.
			if constexpr (::fast_io::details::has_raw_print_arg<Args...>)
			{
				// Produce the dedicated forbidden-raw-argument diagnostic.
				::fast_io::details::print_raw_static_assert<Args...>();
			}
			else
			{
				// Report the general explicit debug-print constraint failure.
				static_assert(device_and_type_ok,
							  "some types are not printable for debug_print on the provided output stream");
			}
		}
		else
		{
			// Treat all arguments as payload for the platform debug sink.
			constexpr bool type_ok{::fast_io::operations::defines::print_freestanding_params_okay<char, T, Args...>};
			if constexpr (type_ok)
			{
				// Attempt constant emission before entering the cold debug path.
				if (::fast_io::details::debug_print_try_default_compiler_constant<false>(
						t, args...))
				{
					// The constant arm already emitted the complete debug record.
					return;
				}
				fast_io::details::debug_print_after_source_pre_normalization<false>(
					t, args...);
			}
			else
			{
				// Diagnose invalid debug payload before observing the native sink.
				if constexpr (::fast_io::details::has_raw_print_arg<T, Args...>)
				{
					// Prefer the dedicated raw-argument diagnostic.
					::fast_io::details::print_raw_static_assert<T, Args...>();
				}
				else
				{
					// Report the native-debug printable constraint failure.
					// clang-format off
static_assert(type_ok, "some types are not printable for debug_print on native out");
					// clang-format on
				}
			}
		}
#else
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		// clang-format off
static_assert(device_ok, "freestanding environment must provide IO device for debug_print");
static_assert(device_and_type_ok, "some types are not printable for debug_print on native out");
		// clang-format on
#endif
	}
}

/** @brief Emits debug arguments plus a newline under guarded output lifetime. */
template <typename T, typename... Args>
inline constexpr void debug_println(T &&t, Args &&...args)
{
	constexpr bool device_and_type_ok{
		::fast_io::operations::defines::print_freestanding_okay_for_line<true, T, Args...>};
	if constexpr (device_and_type_ok)
	{
		// Emit the explicit debug line under one success-only output guard.
		::fast_io::operations::basic_output_operation_guard<T &&> guard{t};
		decltype(auto) outref = guard.ref();
		::fast_io::operations::decay::
			print_freestanding_compiler_constant_pre_normalization<true>(
				outref, args...);
		guard.commit();
	}
	else
	{
		// Diagnose the explicit form or select native debug-output fallback.
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		if constexpr (device_ok)
		{
			// The explicit debug device is valid, so diagnose its payload.
			if constexpr (::fast_io::details::has_raw_print_arg<Args...>)
			{
				// Produce the dedicated forbidden-raw-argument diagnostic.
				::fast_io::details::print_raw_static_assert<Args...>();
			}
			else
			{
				// Report the general explicit debug-line constraint failure.
				static_assert(device_and_type_ok,
							  "some types are not printable for debug_println on the provided output stream");
			}
		}
		else
		{
			// Treat all arguments as payload for the platform debug sink.
			constexpr bool type_ok{::fast_io::operations::defines::print_freestanding_params_okay<char, T, Args...>};
			if constexpr (type_ok)
			{
				// Attempt constant line emission before the cold debug path.
				if (::fast_io::details::debug_print_try_default_compiler_constant<true>(
						t, args...))
				{
					// The constant arm already emitted the complete debug line.
					return;
				}
				fast_io::details::debug_print_after_source_pre_normalization<true>(
					t, args...);
			}
			else
			{
				// Diagnose invalid debug payload before observing the native sink.
				if constexpr (::fast_io::details::has_raw_print_arg<T, Args...>)
				{
					// Prefer the dedicated raw-argument diagnostic.
					::fast_io::details::print_raw_static_assert<T, Args...>();
				}
				else
				{
					// Report the native-debug line-printable constraint failure.
					// clang-format off
static_assert(type_ok, "some types are not printable for debug_println on native out");
					// clang-format on
				}
			}
		}
#else
		constexpr bool device_ok{::fast_io::operations::defines::has_output_or_io_stream_ref_define<
			::std::remove_reference_t<T> &>};
		// clang-format off
static_assert(device_ok, "freestanding environment must provide IO device for debug_println");
static_assert(device_and_type_ok, "some types are not printable for debug_println on native out");
		// clang-format on
#endif
	}
}

template <typename... Args>
	requires(sizeof...(Args) != 0)
inline constexpr void debug_perr(Args &&...args)
{
	::fast_io::io::perr(::std::forward<Args>(args)...);
}

template <typename... Args>
	requires(sizeof...(Args) != 0)
inline constexpr void debug_perrln(Args &&...args)
{
	::fast_io::io::perrln(::std::forward<Args>(args)...);
}
#endif

#if defined(__clang__) && __clang_major__ >= 23 && defined(__SSE4_1__) && \
	(defined(__x86_64__) || defined(_M_AMD64) || defined(_M_X64)) &&      \
	!(defined(__arm64ec__) || defined(_M_ARM64EC))
/*
Clang 23 and later assign the native uint64 decimal scalar controller a cost
above their ordinary caller-inline threshold after the SSE parser is
instantiated. Keep only the library-owned terminal view spelling at the public
scalar boundary: the named proxy still enters scan_single_impl, so cursor
validation and parse errors have one implementation. Signed targets (including
the historical terminal '-' rule), padded views, custom sources, status CPOs,
mutex streams, and multi-target packs remain on the general dispatcher.
*/
template <::std::integral char_type,
		  ::fast_io::details::my_unsigned_integral T>
	requires(sizeof(char_type) == sizeof(char8_t) &&
			 ::fast_io::details::is_ascii<char_type> &&
			 sizeof(T) == sizeof(::std::uint_least64_t))
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#endif
inline constexpr void
scan(::fast_io::basic_ibuffer_view<char_type> &in, T &value) FAST_IO_HERBCEPTIONS_THROWS
{
	auto inref{::fast_io::operations::input_stream_ref(in)};
	auto arg{::fast_io::io_scan_forward<char_type>(
		::fast_io::io_scan_alias(value))};
	if (!::fast_io::details::scan_single_impl<>(inref, arg))
	{
		::fast_io::details::raise_scan_error(::fast_io::parse_code::end_of_file);
	}
}
#endif

/** @brief Scans each field in order. Exhaustion before the next required field raises end_of_file. */
template <typename input, typename... Args>
	requires(!::fast_io::details::pack_has_io_coordinate_v<input, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<input, Args...> &&
			 !::fast_io::async::details::marked_device<input> && !::fast_io::async::details::contains_annotation<input>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<input, Args...> &&
			 !::fast_io::details::has_parallel_intent<input, Args...>)
inline constexpr void scan(input &&in, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	// Normalization observes the named input as an lvalue, including when the
	// caller supplied a temporary whose full-expression lifetime covers scan.
	// Probe that exact expression: forwarding the owner here would change the
	// synchronous borrowing contract and could select an unrelated consuming CPO.
	constexpr bool device_error{::fast_io::operations::defines::has_input_or_io_stream_ref_define<
		::std::remove_reference_t<input> &>};
	if constexpr (device_error)
	{
		return ::fast_io::operations::scan_explicit(in, args...);
	}
	else
	{
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES)) &&                                     \
	__has_include(<stdio.h>)
		return ::fast_io::details::scan_after_io_scan_forward(
			::fast_io::io_scan_forward<char>(::fast_io::io_scan_alias(in)),
			::fast_io::io_scan_forward<char>(::fast_io::io_scan_alias(args))...);
#else
		// clang-format off
static_assert(device_error, "freestanding environment must provide IO device");
		// clang-format on
#endif
	}
}

#if defined(__linux__) && defined(__x86_64__) && defined(__clang__) &&                  \
	(__clang_major__ >= 24 || (__clang_major__ == 22 && !defined(__cpp_exceptions))) && \
	!defined(__HERBCEPTIONS__) && !defined(__arm64ec__) && !defined(_ARM64EC)
/** @brief Inlines the resident unsigned transaction for this specialization of the public scanner. */
template <>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
scan<::fast_io::basic_ibuffer_view<char> &, unsigned &>(::fast_io::basic_ibuffer_view<char> &input, unsigned &target)
{
	using Ref = ::fast_io::basic_ibuffer_view_ref<char>;
	if constexpr (::std::numeric_limits<unsigned>::digits == 32 &&
				  ::fast_io::details::io_buffer::plain_integer_window<Ref, unsigned &>)
	{
		auto ref{::fast_io::operations::input_stream_ref(input)};
		if (!::std::is_constant_evaluated() &&
			::fast_io::details::io_buffer::try_scan_resident_unsigned(ref, target)) [[likely]]
		{
			return;
		}
		[[clang::noinline]] return ::fast_io::operations::scan_explicit_ref(ref, target);
	}
	else
	{
		return ::fast_io::operations::scan_explicit(input, target);
	}
}
#endif

#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES)) &&                                     \
	__has_include(<stdio.h>)
template <typename T, typename... Args>
	requires(!::fast_io::async::details::has_async_intent<T, Args...> &&
			 ::fast_io::details::has_parallel_intent<T, Args...> &&
			 !::fast_io::details::parallel_io_kernels::is_parallel_output_endpoint<T>())
inline void print(T &&t, Args &&...args)
{
	auto output{::fast_io::c_stdout()};
	::fast_io::io::print(output, ::std::forward<T>(t), ::std::forward<Args>(args)...);
}

template <typename T, typename... Args>
	requires(!::fast_io::async::details::has_async_intent<T, Args...> &&
			 ::fast_io::details::has_parallel_intent<T, Args...> &&
			 !::fast_io::details::parallel_io_kernels::is_parallel_output_endpoint<T>())
inline void println(T &&t, Args &&...args)
{
	auto output{::fast_io::c_stdout()};
	::fast_io::io::println(output, ::std::forward<T>(t), ::std::forward<Args>(args)...);
}
#endif

template <typename T, typename... Args>
	requires(::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...>)
inline constexpr void print(T &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::print error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");

template <typename T, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<T, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...> &&
			 ::fast_io::details::stream_segmented_io::sync_explicit_output_stream_handle<T> &&
			 !::fast_io::details::stream_segmented_io::stream_output_coordinate_seekable<T>)
inline constexpr void print(T &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::print error: position anchors (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, fpos) on a stream (S) require a seekable output stream.");

template <typename T, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...> &&
			 ::fast_io::details::stream_segmented_io::stream_output_coordinate_seekable<T>)
inline constexpr void print(T &&t, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::stream_segmented_io::print_segmented_explicit_stream<false>(
		::std::forward<T>(t), ::std::forward<Args>(args)...);
}

template <typename T, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<T, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...> &&
			 !::fast_io::details::stream_segmented_io::sync_explicit_output_stream_handle<T>)
inline constexpr void print([[maybe_unused]] T &&t, [[maybe_unused]] Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES)) &&                                     \
	__has_include(<stdio.h>)
	auto output{::fast_io::c_stdout()};
	::fast_io::io::print(output, ::std::forward<T>(t), ::std::forward<Args>(args)...);
#else
	static_assert(::fast_io::details::stream_segmented_io::sync_explicit_output_stream_handle<T>,
				  "freestanding environment must provide IO device for print");
#endif
}

template <typename T, typename... Args>
	requires(::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...>)
inline constexpr void println(T &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::println error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");

template <typename T, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<T, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...> &&
			 ::fast_io::details::stream_segmented_io::sync_explicit_output_stream_handle<T> &&
			 !::fast_io::details::stream_segmented_io::stream_output_coordinate_seekable<T>)
inline constexpr void println(T &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::println error: position anchors (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, fpos) on a stream (S) require a seekable output stream.");

template <typename T, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...> &&
			 ::fast_io::details::stream_segmented_io::stream_output_coordinate_seekable<T>)
inline constexpr void println(T &&t, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::stream_segmented_io::print_segmented_explicit_stream<true>(
		::std::forward<T>(t), ::std::forward<Args>(args)...);
}

template <typename T, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<T, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<T, Args...> &&
			 !::fast_io::async::details::marked_device<T> && !::fast_io::async::details::contains_annotation<T>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<T, Args...> &&
			 !::fast_io::details::has_parallel_intent<T, Args...> &&
			 !::fast_io::details::stream_segmented_io::sync_explicit_output_stream_handle<T>)
inline constexpr void println([[maybe_unused]] T &&t, [[maybe_unused]] Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES)) &&                                     \
	__has_include(<stdio.h>)
	auto output{::fast_io::c_stdout()};
	::fast_io::io::println(output, ::std::forward<T>(t), ::std::forward<Args>(args)...);
#else
	static_assert(::fast_io::details::stream_segmented_io::sync_explicit_output_stream_handle<T>,
				  "freestanding environment must provide IO device for println");
#endif
}

template <typename input, typename... Args>
	requires(::fast_io::details::pack_has_loose_seekdir_anchor_v<input, Args...> &&
			 !::fast_io::async::details::marked_device<input> && !::fast_io::async::details::contains_annotation<input>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<input, Args...> &&
			 !::fast_io::details::has_parallel_intent<input, Args...>)
inline constexpr void scan(input &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::scan error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");

template <typename input, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<input, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<input, Args...> &&
			 !::fast_io::async::details::marked_device<input> && !::fast_io::async::details::contains_annotation<input>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<input, Args...> &&
			 !::fast_io::details::has_parallel_intent<input, Args...> &&
			 ::fast_io::details::stream_segmented_io::sync_explicit_input_stream_handle<input> &&
			 !::fast_io::details::stream_segmented_io::stream_input_coordinate_seekable<input>)
inline constexpr void scan(input &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::scan error: position anchors (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, fpos) on a stream (S) require a seekable input stream.");

template <typename input, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<input, Args...> &&
			 !::fast_io::async::details::marked_device<input> && !::fast_io::async::details::contains_annotation<input>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<input, Args...> &&
			 !::fast_io::details::has_parallel_intent<input, Args...> &&
			 ::fast_io::details::stream_segmented_io::stream_input_coordinate_seekable<input>)
inline constexpr void scan(input &&in, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::stream_segmented_io::scan_segmented_explicit_stream(in, ::std::forward<Args>(args)...);
}

template <typename input, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<input, Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<input, Args...> &&
			 !::fast_io::async::details::marked_device<input> && !::fast_io::async::details::contains_annotation<input>() &&
			 (!::fast_io::async::annotated_operand<Args> && ...) && !::fast_io::async::details::has_async_intent<input, Args...> &&
			 !::fast_io::details::has_parallel_intent<input, Args...> &&
			 !::fast_io::details::stream_segmented_io::sync_explicit_input_stream_handle<input>)
inline constexpr void scan([[maybe_unused]] input &&in, [[maybe_unused]] Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES)) &&                                     \
	__has_include(<stdio.h>)
	auto in_stm{::fast_io::c_stdin()};
	::fast_io::io::scan(in_stm, ::std::forward<input>(in), ::std::forward<Args>(args)...);
#else
	static_assert(::fast_io::details::stream_segmented_io::sync_explicit_input_stream_handle<input>,
				  "freestanding environment must provide IO device for scan");
#endif
}

} // namespace io

} // namespace fast_io
