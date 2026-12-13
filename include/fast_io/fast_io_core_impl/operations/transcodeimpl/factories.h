#pragma once

/**
 * @file
 * @brief Provides type-deducing factories for transcoder stream adapters.
 *
 * Factories select borrowed versus owned handle storage from the argument's
 * lifetime category. Public character inference uses an integral engine
 * endpoint when available; a std::byte endpoint inherits the underlying stream
 * character type unless the caller explicitly supplies PublicChar.
 */

namespace fast_io
{

namespace details
{

/** @brief Keeps an explicitly requested public output character type. */
template <typename requested_public_char, typename source_unit,
		  typename underlying_char>
struct otranscoder_public_char_selector
{
	using type = requested_public_char;
};

/** @brief Infers output characters from an integral source or the stream type. */
template <typename source_unit, typename underlying_char>
struct otranscoder_public_char_selector<void, source_unit, underlying_char>
{
	using type = ::std::conditional_t<::std::integral<source_unit>, source_unit,
									  underlying_char>;
};

/** @brief Keeps an explicitly requested public input character type. */
template <typename requested_public_char, typename transformed_unit,
		  typename underlying_char>
struct itranscoder_public_char_selector
{
	using type = requested_public_char;
};

/** @brief Infers input characters from an integral target or the stream type. */
template <typename transformed_unit, typename underlying_char>
struct itranscoder_public_char_selector<void, transformed_unit,
										underlying_char>
{
	using type = ::std::conditional_t<::std::integral<transformed_unit>,
									  transformed_unit, underlying_char>;
};

/** @brief Enforces that transcoder decorators ONLY wrap valid I/O stream objects (never bare printable/scannable values). */
template <typename Handle>
concept transcoder_output_handle =
	requires(Handle &&h) {
		::fast_io::details::make_otranscoder_handle_storage(::std::forward<Handle>(h));
	} &&
	requires(decltype(::fast_io::details::make_otranscoder_handle_storage(::std::declval<Handle &&>())) &st) {
		::fast_io::operations::output_stream_ref(st.get());
	};

template <typename Handle>
concept transcoder_input_handle =
	requires(Handle &&h) {
		::fast_io::details::make_itranscoder_handle_storage(::std::forward<Handle>(h));
	} &&
	requires(decltype(::fast_io::details::make_itranscoder_handle_storage(::std::declval<Handle &&>())) &st) {
		::fast_io::operations::input_stream_ref(st.get());
	};

template <typename Handle>
concept transcoder_io_handle = transcoder_input_handle<Handle> && transcoder_output_handle<Handle>;

} // namespace details

/**
 * @brief Creates an output transcoder with lifetime-safe handle storage.
 *
 * The public domain is the engine source. Integral sources expose their unit
 * type directly; byte sources default to the underlying output character type.
 */
template <typename requested_public_char = void, typename handle,
		  typename engine, typename Capacity = transcode_buffer_capacity<>>
	requires(::fast_io::details::transcoder_output_handle<handle> &&
			 (::std::same_as<requested_public_char, void> ||
			  ::std::integral<requested_public_char>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<engine>> &&
			 ::std::constructible_from<::std::remove_cvref_t<engine>, engine &&> && details::is_transcode_buffer_capacity<Capacity>)
inline auto make_otranscoder(handle &&output, engine &&transcode_engine, Capacity)
{
	// The engine source is the adapter's public output domain. The engine target
	// is independently checked against the normalized underlying output ref by
	// basic_otranscoder.
	using engine_type = ::std::remove_cvref_t<engine>;
	using engine_ref_type =
		::fast_io::operations::transcode_engine_ref_t<engine_type>;
	using handle_storage_type = decltype(::fast_io::details::make_otranscoder_handle_storage(
		::std::forward<handle>(output)));
	using normalized_output_ref_type = ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
		::std::declval<handle_storage_type &>().get()))>;
	using public_char_type = typename ::fast_io::details::
		otranscoder_public_char_selector<
			requested_public_char,
			::fast_io::transcode_from_value_t<engine_ref_type>,
			typename normalized_output_ref_type::output_char_type>::type;
	using standard = ::fast_io::basic_otranscoder<public_char_type, handle_storage_type, engine_type>;
	using adapter_type = ::fast_io::basic_otranscoder<public_char_type, handle_storage_type, engine_type,
		typename Capacity::template output_traits<typename standard::traits_type>>;
	return adapter_type{
		::fast_io::details::make_otranscoder_handle_storage(
			::std::forward<handle>(output)),
		engine_type(::std::forward<engine>(transcode_engine))};
}

/**
 * @brief Creates an input transcoder with lifetime-safe handle storage.
 *
 * The public domain is the engine target. Integral targets expose their unit
 * type directly; byte targets default to the underlying input character type.
 */
template <typename requested_public_char = void, typename handle,
		  typename engine, typename Capacity = transcode_buffer_capacity<>>
	requires(::fast_io::details::transcoder_input_handle<handle> &&
			 (::std::same_as<requested_public_char, void> ||
			  ::std::integral<requested_public_char>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<engine>> &&
			 ::std::constructible_from<::std::remove_cvref_t<engine>, engine &&> && details::is_transcode_buffer_capacity<Capacity>)
inline auto make_itranscoder(handle &&input, engine &&transcode_engine, Capacity)
{
	// Input direction reverses that relation: the underlying stream feeds the
	// engine source and the engine target defines the public decoded domain.
	using engine_type = ::std::remove_cvref_t<engine>;
	using engine_ref_type =
		::fast_io::operations::transcode_engine_ref_t<engine_type>;
	using handle_storage_type = decltype(::fast_io::details::make_itranscoder_handle_storage(
		::std::forward<handle>(input)));
	using normalized_input_ref_type = ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
		::std::declval<handle_storage_type &>().get()))>;
	using public_char_type = typename ::fast_io::details::
		itranscoder_public_char_selector<
			requested_public_char,
			::fast_io::transcode_to_value_t<engine_ref_type>,
			typename normalized_input_ref_type::input_char_type>::type;
	using standard = ::fast_io::basic_itranscoder<public_char_type, handle_storage_type, engine_type>;
	using adapter_type = ::fast_io::basic_itranscoder<public_char_type, handle_storage_type, engine_type,
		typename Capacity::template input_traits<typename standard::traits_type>>;
	return adapter_type{
		::fast_io::details::make_itranscoder_handle_storage(
			::std::forward<handle>(input)),
		engine_type(::std::forward<engine>(transcode_engine))};
}

/**
 * @brief Creates a duplex transcoder with independent input and output engines.
 *
 * Both child adapters borrow one parent-owned handle. Input refill is tied to
 * output sync-flush, while terminal finish remains direction-specific.
 */
template <typename requested_input_char = void,
		  typename requested_output_char = void, typename handle,
		  typename input_engine, typename output_engine, typename InputCapacity = transcode_buffer_capacity<>,
		  typename OutputCapacity = transcode_buffer_capacity<>>
	requires(::fast_io::details::transcoder_io_handle<handle> &&
			 (::std::same_as<requested_input_char, void> ||
			  ::std::integral<requested_input_char>) &&
			 (::std::same_as<requested_output_char, void> ||
			  ::std::integral<requested_output_char>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<input_engine>> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<output_engine>> &&
			 ::std::constructible_from<::std::remove_cvref_t<input_engine>,
									   input_engine &&> &&
			 ::std::constructible_from<::std::remove_cvref_t<output_engine>,
									   output_engine &&> && details::is_transcode_buffer_capacity<InputCapacity> &&
			 details::is_transcode_buffer_capacity<OutputCapacity>)
inline auto make_iotranscoder(handle &&io, input_engine &&input_transcode_engine,
							  output_engine &&output_transcode_engine, InputCapacity, OutputCapacity = {})
{
	// Both directional character domains are inferred independently before the
	// parent constructs two child adapters over one shared handle storage.
	using input_engine_type = ::std::remove_cvref_t<input_engine>;
	using output_engine_type = ::std::remove_cvref_t<output_engine>;
	using input_engine_ref_type =
		::fast_io::operations::transcode_engine_ref_t<input_engine_type>;
	using output_engine_ref_type =
		::fast_io::operations::transcode_engine_ref_t<output_engine_type>;
	using handle_storage_type = decltype(::fast_io::details::make_itranscoder_handle_storage(
		::std::forward<handle>(io)));
	using normalized_input_ref_type = ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
		::std::declval<handle_storage_type &>().get()))>;
	using normalized_output_ref_type = ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
		::std::declval<handle_storage_type &>().get()))>;
	using input_char_type = typename ::fast_io::details::
		itranscoder_public_char_selector<
			requested_input_char,
			::fast_io::transcode_to_value_t<input_engine_ref_type>,
			typename normalized_input_ref_type::input_char_type>::type;
	using output_char_type = typename ::fast_io::details::
		otranscoder_public_char_selector<
			requested_output_char,
			::fast_io::transcode_from_value_t<output_engine_ref_type>,
			typename normalized_output_ref_type::output_char_type>::type;
	using standard = ::fast_io::basic_iotranscoder<
		input_char_type, output_char_type, handle_storage_type,
		input_engine_type, output_engine_type>;
	using adapter_type = ::fast_io::basic_iotranscoder<input_char_type, output_char_type, handle_storage_type,
		input_engine_type, output_engine_type, typename InputCapacity::template input_traits<typename standard::input_traits_type>,
		typename OutputCapacity::template output_traits<typename standard::output_traits_type>>;
	return adapter_type{
		::fast_io::details::make_itranscoder_handle_storage(
			::std::forward<handle>(io)),
		input_engine_type(
			::std::forward<input_engine>(input_transcode_engine)),
		output_engine_type(
			::std::forward<output_engine>(output_transcode_engine))};
}

/** @brief Creates a default-capacity output adapter with the original two-argument factory signature. */
template <typename requested_public_char = void, typename handle,
		  typename engine>
	requires(::fast_io::details::transcoder_output_handle<handle> &&
			 (::std::same_as<requested_public_char, void> ||
			  ::std::integral<requested_public_char>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<engine>> &&
			 ::std::constructible_from<::std::remove_cvref_t<engine>, engine &&>)
inline auto make_otranscoder(handle &&output, engine &&transcode_engine)
{
	return ::fast_io::make_otranscoder<requested_public_char>(
		::std::forward<handle>(output), ::std::forward<engine>(transcode_engine), transcode_buffer_capacity<>{});
}

/** @brief Creates a default-capacity input adapter with the original two-argument factory signature. */
template <typename requested_public_char = void, typename handle,
		  typename engine>
	requires(::fast_io::details::transcoder_input_handle<handle> &&
			 (::std::same_as<requested_public_char, void> ||
			  ::std::integral<requested_public_char>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<engine>> &&
			 ::std::constructible_from<::std::remove_cvref_t<engine>, engine &&>)
inline auto make_itranscoder(handle &&input, engine &&transcode_engine)
{
	return ::fast_io::make_itranscoder<requested_public_char>(
		::std::forward<handle>(input), ::std::forward<engine>(transcode_engine), transcode_buffer_capacity<>{});
}

/** @brief Creates a duplex adapter with the default input and output capacities. */
template <typename requested_input_char = void,
		  typename requested_output_char = void, typename handle,
		  typename input_engine, typename output_engine>
	requires(::fast_io::details::transcoder_io_handle<handle> &&
			 (::std::same_as<requested_input_char, void> ||
			  ::std::integral<requested_input_char>) &&
			 (::std::same_as<requested_output_char, void> ||
			  ::std::integral<requested_output_char>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<input_engine>> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<output_engine>> &&
			 ::std::constructible_from<::std::remove_cvref_t<input_engine>,
									   input_engine &&> &&
			 ::std::constructible_from<::std::remove_cvref_t<output_engine>,
									   output_engine &&>)
inline auto make_iotranscoder(handle &&io, input_engine &&input_transcode_engine,
							  output_engine &&output_transcode_engine)
{
	return ::fast_io::make_iotranscoder<requested_input_char, requested_output_char>(
		::std::forward<handle>(io), ::std::forward<input_engine>(input_transcode_engine),
		::std::forward<output_engine>(output_transcode_engine), transcode_buffer_capacity<>{});
}

/** @brief Accepts a capacity supplied exclusively in the explicit template argument list. */
template <typename Char, typename Handle, typename Engine, typename Capacity>
inline auto make_otranscoder(Handle &&out, Engine &&engine)
	-> decltype(::fast_io::make_otranscoder<Char>(::std::forward<Handle>(out), ::std::forward<Engine>(engine), Capacity{}))
{
	return ::fast_io::make_otranscoder<Char>(::std::forward<Handle>(out), ::std::forward<Engine>(engine), Capacity{});
}

template <typename Char, typename Handle, typename Engine, typename Capacity>
inline auto make_itranscoder(Handle &&in, Engine &&engine)
	-> decltype(::fast_io::make_itranscoder<Char>(::std::forward<Handle>(in), ::std::forward<Engine>(engine), Capacity{}))
{
	return ::fast_io::make_itranscoder<Char>(::std::forward<Handle>(in), ::std::forward<Engine>(engine), Capacity{});
}

template <typename InputChar, typename OutputChar, typename Handle, typename Input, typename Output,
		  typename InputCapacity, typename OutputCapacity = transcode_buffer_capacity<>>
inline auto make_iotranscoder(Handle &&io, Input &&input, Output &&output)
	-> decltype(::fast_io::make_iotranscoder<InputChar, OutputChar>(::std::forward<Handle>(io),
		::std::forward<Input>(input), ::std::forward<Output>(output), InputCapacity{}, OutputCapacity{}))
{
	return ::fast_io::make_iotranscoder<InputChar, OutputChar>(::std::forward<Handle>(io),
		::std::forward<Input>(input), ::std::forward<Output>(output), InputCapacity{}, OutputCapacity{});
}

/**
 * @brief Stacks output engines from the physical sink outward, retaining each intermediate owner.
 * @details make_otranscoder(sink, inner, outer) is equivalent to make_otranscoder(make_otranscoder(sink,
 * inner), outer). Writes visit outer first. Finishing the stack forwards each trailer through all
 * downstream engines before finishing the next owned layer. PublicChar applies to the outermost layer.
 */
template <typename PublicChar = void, typename Handle, typename Inner, typename Outer, typename... More>
	requires(::fast_io::details::transcoder_output_handle<Handle> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Inner>> && ::fast_io::bounded_transcoder<::std::remove_cvref_t<Outer>> &&
			 (::fast_io::bounded_transcoder<::std::remove_cvref_t<More>> && ...))
inline auto make_otranscoder(Handle &&sink, Inner &&inner, Outer &&outer, More &&...more)
{
	return ::fast_io::make_otranscoder<PublicChar>(
		::fast_io::make_otranscoder(::std::forward<Handle>(sink), ::std::forward<Inner>(inner)),
		::std::forward<Outer>(outer), ::std::forward<More>(more)...);
}

/**
 * @brief Stacks input engines from the physical source outward.
 * @details Input visits the engines in argument order. Each layer presents all of its final decoded units
 * before signalling EOF to the next. Intermediate adapters own their buffers across partial reads.
 */
template <typename PublicChar = void, typename Handle, typename Inner, typename Outer, typename... More>
	requires(::fast_io::details::transcoder_input_handle<Handle> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Inner>> && ::fast_io::bounded_transcoder<::std::remove_cvref_t<Outer>> &&
			 (::fast_io::bounded_transcoder<::std::remove_cvref_t<More>> && ...))
inline auto make_itranscoder(Handle &&source, Inner &&inner, Outer &&outer, More &&...more)
{
	return ::fast_io::make_itranscoder<PublicChar>(
		::fast_io::make_itranscoder(::std::forward<Handle>(source), ::std::forward<Inner>(inner)),
		::std::forward<Outer>(outer), ::std::forward<More>(more)...);
}

/**
 * @brief Stacks input/output engine pairs from the duplex handle outward.
 * @details Each adjacent pair supplies the decoder and encoder of one layer. Input proceeds from inner to
 * outer, output from outer to inner. A read's tied flush keeps each output direction open for later writes.
 */
template <typename InputChar = void, typename OutputChar = void, typename Handle, typename InnerIn, typename InnerOut,
		  typename OuterIn, typename OuterOut, typename... More>
	requires(::fast_io::details::transcoder_io_handle<Handle> &&
			 sizeof...(More) % 2u == 0u && ::fast_io::bounded_transcoder<::std::remove_cvref_t<InnerIn>> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<InnerOut>> && ::fast_io::bounded_transcoder<::std::remove_cvref_t<OuterIn>> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<OuterOut>> && (::fast_io::bounded_transcoder<::std::remove_cvref_t<More>> && ...))
inline auto make_iotranscoder(Handle &&handle, InnerIn &&inner_in, InnerOut &&inner_out, OuterIn &&outer_in,
							 OuterOut &&outer_out, More &&...more)
{
	return ::fast_io::make_iotranscoder<InputChar, OutputChar>(
		::fast_io::make_iotranscoder(::std::forward<Handle>(handle), ::std::forward<InnerIn>(inner_in), ::std::forward<InnerOut>(inner_out)),
		::std::forward<OuterIn>(outer_in), ::std::forward<OuterOut>(outer_out), ::std::forward<More>(more)...);
}

} // namespace fast_io
