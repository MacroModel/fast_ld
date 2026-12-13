#pragma once

namespace fast_io::details
{
template <typename H>
using eol_input_ref = transcode_endpoint_ref_t<true, ::std::remove_cvref_t<decltype(
	operations::input_stream_ref(::std::declval<H &>()))>>;
template <typename H>
using eol_output_ref = transcode_endpoint_ref_t<false, ::std::remove_cvref_t<decltype(
	operations::output_stream_ref(::std::declval<H &>()))>>;

template <typename H>
concept eol_readable = requires { typename eol_input_ref<H>::input_char_type; } &&
	::std::integral<typename eol_input_ref<H>::input_char_type> &&
	(operations::decay::defines::readable<eol_input_ref<H>> ||
	 operations::decay::defines::has_ibuffer_basic_operations<eol_input_ref<H>>);
template <typename H>
concept eol_writable = requires { typename eol_output_ref<H>::output_char_type; } &&
	::std::integral<typename eol_output_ref<H>::output_char_type> &&
	operations::decay::defines::writable<eol_output_ref<H>>;

template <typename H>
concept eol_endpoint = (eol_readable<H> || eol_writable<H>) &&
	(::std::is_lvalue_reference_v<H> || ::std::constructible_from<::std::remove_cvref_t<H>,H &&>);

template <transcoders::eol_scheme To, typename Handle, typename Capacity>
inline auto make_eol_endpoint(Handle &&handle, Capacity capacity)
{
	if constexpr (eol_readable<Handle> && eol_writable<Handle>)
		return basic_transcode_endpoint{make_iotranscoder(::std::forward<Handle>(handle),
			transcoders::basic_eol_output_stage<typename eol_input_ref<Handle>::input_char_type,To>{},
			transcoders::basic_eol_output_stage<typename eol_output_ref<Handle>::output_char_type,To>{}, capacity, capacity)};
	else if constexpr (eol_readable<Handle>)
		return basic_transcode_endpoint{make_itranscoder(::std::forward<Handle>(handle),
			transcoders::basic_eol_output_stage<typename eol_input_ref<Handle>::input_char_type,To>{}, capacity)};
	else
		return basic_transcode_endpoint{make_otranscoder(::std::forward<Handle>(handle),
			transcoders::basic_eol_output_stage<typename eol_output_ref<Handle>::output_char_type,To>{}, capacity)};
}
}

namespace fast_io
{
inline namespace io
{
/** @brief Normalizes CRLF, lone CR, and lone LF to LF on each supported direction of the endpoint. */
template <details::eol_endpoint H, typename Capacity = transcode_buffer_capacity<>>
	requires details::is_transcode_buffer_capacity<Capacity>
[[nodiscard]] inline auto to_lf(H &&handle, Capacity capacity = {})
{
	return details::make_eol_endpoint<transcoders::eol_scheme::lf>(::std::forward<H>(handle), capacity);
}

/** @brief Normalizes CRLF, lone CR, and lone LF to CR on each supported direction of the endpoint. */
template <details::eol_endpoint H, typename Capacity = transcode_buffer_capacity<>>
	requires details::is_transcode_buffer_capacity<Capacity>
[[nodiscard]] inline auto to_cr(H &&handle, Capacity capacity = {})
{
	return details::make_eol_endpoint<transcoders::eol_scheme::cr>(::std::forward<H>(handle), capacity);
}

/** @brief Normalizes CRLF, lone CR, and lone LF to CRLF on each supported direction of the endpoint. */
template <details::eol_endpoint H, typename Capacity = transcode_buffer_capacity<>>
	requires details::is_transcode_buffer_capacity<Capacity>
[[nodiscard]] inline auto to_crlf(H &&handle, Capacity capacity = {})
{
	return details::make_eol_endpoint<transcoders::eol_scheme::crlf>(::std::forward<H>(handle), capacity);
}
}
}
