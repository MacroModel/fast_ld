#pragma once

/**
 * @file operations/transmitimpl/models_mnp_dispatch.h
 * @brief Two-layer `transmit` architecture across Stream (S), Positioned (P), and Bounded Region (R):
 *   1. `fast_io::operations::*transmit*`: rigid, single-segment, fixed-parameter primitives
 *      (mandatory `positioned_coordinate` on `P`, mandatory `region_coordinate` on `R`, no defaults,
 *      no `mnp::task_cur`, no two-argument `(off, sdir)` forms).
 *   2. `fast_io::io::*transmit*`: unified `mnp`-driven single-segment & multi-segment engine
 *      (`S` and `P` default to `mnp::dev_cur(0)` when unanchored; `R` requires mandatory initial
 *      `region_coordinate`; `S` mutates persistent cursor to end of final segment; `P` never mutates
 *      persistent cursor and distinguishes `mnp::dev_cur` vs `mnp::task_cur`; `R` is stateless and
 *      supports mid-call `mnp::task_cur`; supports `mnp::transmit_seg`, `mnp::transmit_eof_seg`,
 *      `mnp::src_pos`, `mnp::dst_pos`, `mnp::transfer_bytes`, `mnp::transfer_eof`, and
 *      `mnp::transcode_via`).
 */

namespace fast_io
{

namespace details
{

template <typename T>
concept ops_tx_count_arg =
	::std::convertible_to<T, ::std::uint_least64_t> &&
	!::fast_io::io_coordinate<::std::remove_cvref_t<T>> &&
	!is_loose_seekdir_anchor_v<::std::remove_cvref_t<T>>;

template <bool InIsReg, bool OutIsReg, bool HasCount, typename... Args>
inline constexpr bool valid_ops_2pos_pack_v = false;

template <bool InIsReg, bool OutIsReg, typename A0, typename A1, typename A2>
inline constexpr bool valid_ops_2pos_pack_v<InIsReg, OutIsReg, false, A0, A1, A2> =
	(InIsReg ? ::fast_io::region_coordinate<::std::remove_cvref_t<A0>>
			 : ::fast_io::positioned_coordinate<::std::remove_cvref_t<A0>>) &&
	(OutIsReg ? ::fast_io::region_byte_output_device<A1>
			  : ::fast_io::positioned_byte_output_device<A1>) &&
	(OutIsReg ? ::fast_io::region_coordinate<::std::remove_cvref_t<A2>>
			  : ::fast_io::positioned_coordinate<::std::remove_cvref_t<A2>>);

template <bool InIsReg, bool OutIsReg, typename A0, typename A1, typename A2, typename A3>
inline constexpr bool valid_ops_2pos_pack_v<InIsReg, OutIsReg, true, A0, A1, A2, A3> =
	valid_ops_2pos_pack_v<InIsReg, OutIsReg, false, A0, A1, A2> && ops_tx_count_arg<A3>;

} // namespace details

namespace operations
{

// ---- Rigid single-segment `operations::*transmit*` primitives ----

// 2. S -> P (`operations::sptransmit*`)
template <stream_input_device InS, positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InS, OutP, OutPos>)
inline ::fast_io::transmit_result sptransmit(InS &&in_s, OutP &&out_p, OutPos out_pos) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::until_eof,
		details::transmit_endpoint_model::stream,
		details::transmit_endpoint_model::positioned>(in_s, {}, out_p, out_pair, 0u)};
	return {res.transmitted};
}

template <stream_input_device InS, positioned_byte_output_device OutP, typename... Bad>
	requires(details::sync_only_intent<InS, OutP, Bad...> &&
			 !(sizeof...(Bad) == 1u && (::fast_io::positioned_coordinate<::std::remove_cvref_t<Bad>> && ...)))
inline void sptransmit(InS &&, OutP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::sptransmit requires a mandatory single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) for the destination.");

template <stream_input_device InS, positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InS, OutP, OutPos>)
inline ::fast_io::transmit_result sptransmit_some(InS &&in_s, OutP &&out_p, OutPos out_pos,
												  ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::some,
		details::transmit_endpoint_model::stream,
		details::transmit_endpoint_model::positioned>(in_s, {}, out_p, out_pair, bytes)};
	return {res.transmitted};
}

template <stream_input_device InS, positioned_byte_output_device OutP, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InS, OutP, BadPos, Rest...> && !::fast_io::positioned_coordinate<BadPos>)
inline void sptransmit_some(InS &&, OutP &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::sptransmit_some requires a mandatory single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) before the byte count.");

template <stream_input_device InS, positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InS, OutP, OutPos>)
inline ::fast_io::transmit_result sptransmit_all(InS &&in_s, OutP &&out_p, OutPos out_pos,
												 ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::all,
		details::transmit_endpoint_model::stream,
		details::transmit_endpoint_model::positioned>(in_s, {}, out_p, out_pair, bytes)};
	return {res.transmitted};
}

template <stream_input_device InS, positioned_byte_output_device OutP, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InS, OutP, BadPos, Rest...> && !::fast_io::positioned_coordinate<BadPos>)
inline void sptransmit_all(InS &&, OutP &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::sptransmit_all requires a mandatory single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) before the byte count.");

// 3. S -> R (`operations::srtransmit*`)
template <stream_input_device InS, region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InS, OutR, OutPos>)
inline ::fast_io::transmit_result srtransmit(InS &&in_s, OutR &&out_r, OutPos out_pos) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::until_eof,
		details::transmit_endpoint_model::stream,
		details::transmit_endpoint_model::region>(in_s, 0u, out_r, out_offset, 0u);
}

template <stream_input_device InS, region_byte_output_device OutR, typename... Bad>
	requires(details::sync_only_intent<InS, OutR, Bad...> &&
			 !(sizeof...(Bad) == 1u && (::fast_io::region_coordinate<::std::remove_cvref_t<Bad>> && ...)))
inline void srtransmit(InS &&, OutR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::srtransmit requires a mandatory single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) for the destination.");

template <stream_input_device InS, region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InS, OutR, OutPos>)
inline ::fast_io::transmit_result srtransmit_some(InS &&in_s, OutR &&out_r, OutPos out_pos,
												  ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::some,
		details::transmit_endpoint_model::stream,
		details::transmit_endpoint_model::region>(in_s, 0u, out_r, out_offset, bytes);
}

template <stream_input_device InS, region_byte_output_device OutR, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InS, OutR, BadPos, Rest...> && !::fast_io::region_coordinate<BadPos>)
inline void srtransmit_some(InS &&, OutR &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::srtransmit_some requires a mandatory single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) before the byte count.");

template <stream_input_device InS, region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InS, OutR, OutPos>)
inline ::fast_io::transmit_result srtransmit_all(InS &&in_s, OutR &&out_r, OutPos out_pos,
												 ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::all,
		details::transmit_endpoint_model::stream,
		details::transmit_endpoint_model::region>(in_s, 0u, out_r, out_offset, bytes);
}

template <stream_input_device InS, region_byte_output_device OutR, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InS, OutR, BadPos, Rest...> && !::fast_io::region_coordinate<BadPos>)
inline void srtransmit_all(InS &&, OutR &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::srtransmit_all requires a mandatory single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) before the byte count.");

// 4. P -> S (`operations::pstransmit*`)
template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos, stream_output_device OutS>
	requires(details::sync_only_intent<InP, InPos, OutS>)
inline ::fast_io::transmit_result pstransmit(InP &&in_p, InPos in_pos, OutS &&out_s) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::until_eof,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::stream>(in_p, in_pair, out_s, {}, 0u)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InP, BadPos, Rest...> && !::fast_io::positioned_coordinate<BadPos>)
inline void pstransmit(InP &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pstransmit requires a mandatory single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the source.");

template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos, stream_output_device OutS>
	requires(details::sync_only_intent<InP, InPos, OutS>)
inline ::fast_io::transmit_result pstransmit_some(InP &&in_p, InPos in_pos, OutS &&out_s,
												  ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::some,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::stream>(in_p, in_pair, out_s, {}, bytes)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InP, BadPos, Rest...> && !::fast_io::positioned_coordinate<BadPos>)
inline void pstransmit_some(InP &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pstransmit_some requires a mandatory single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the source.");

template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos, stream_output_device OutS>
	requires(details::sync_only_intent<InP, InPos, OutS>)
inline ::fast_io::transmit_result pstransmit_all(InP &&in_p, InPos in_pos, OutS &&out_s,
												 ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::all,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::stream>(in_p, in_pair, out_s, {}, bytes)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InP, BadPos, Rest...> && !::fast_io::positioned_coordinate<BadPos>)
inline void pstransmit_all(InP &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pstransmit_all requires a mandatory single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the source.");

// 5. P -> P (`operations::pptransmit*`)
template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos,
		  positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InP, InPos, OutP, OutPos>)
inline ::fast_io::transmit_result pptransmit(InP &&in_p, InPos in_pos,
											 OutP &&out_p, OutPos out_pos) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::until_eof,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::positioned>(in_p, in_pair, out_p, out_pair, 0u)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename... Bad>
	requires(details::sync_only_intent<InP, Bad...> && !details::valid_ops_2pos_pack_v<false, false, false, Bad...>)
inline void pptransmit(InP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pptransmit requires mandatory single-argument positioned_coordinate anchors for both source and destination: operations::pptransmit(in, in_pos, out, out_pos).");

template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos,
		  positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InP, InPos, OutP, OutPos>)
inline ::fast_io::transmit_result pptransmit_some(InP &&in_p, InPos in_pos,
												  OutP &&out_p, OutPos out_pos,
												  ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::some,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::positioned>(in_p, in_pair, out_p, out_pair, bytes)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename... Bad>
	requires(details::sync_only_intent<InP, Bad...> && !details::valid_ops_2pos_pack_v<false, false, true, Bad...>)
inline void pptransmit_some(InP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pptransmit_some requires mandatory single-argument positioned_coordinate anchors for both source and destination: operations::pptransmit_some(in, in_pos, out, out_pos, bytes).");

template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos,
		  positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InP, InPos, OutP, OutPos>)
inline ::fast_io::transmit_result pptransmit_all(InP &&in_p, InPos in_pos,
												 OutP &&out_p, OutPos out_pos,
												 ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::all,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::positioned>(in_p, in_pair, out_p, out_pair, bytes)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename... Bad>
	requires(details::sync_only_intent<InP, Bad...> && !details::valid_ops_2pos_pack_v<false, false, true, Bad...>)
inline void pptransmit_all(InP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pptransmit_all requires mandatory single-argument positioned_coordinate anchors for both source and destination: operations::pptransmit_all(in, in_pos, out, out_pos, bytes).");

// 6. P -> R (`operations::prtransmit*`)
template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos,
		  region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InP, InPos, OutR, OutPos>)
inline ::fast_io::transmit_result prtransmit(InP &&in_p, InPos in_pos,
											 OutR &&out_r, OutPos out_pos) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::until_eof,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::region>(
		in_p, in_pair, out_r, {static_cast<::fast_io::intfpos_t>(out_offset), ::fast_io::seekdir::beg}, 0u)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename... Bad>
	requires(details::sync_only_intent<InP, Bad...> && !details::valid_ops_2pos_pack_v<false, true, false, Bad...>)
inline void prtransmit(InP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::prtransmit requires mandatory single-argument positioned_coordinate (source) and region_coordinate (destination) anchors: operations::prtransmit(in, in_pos, out, out_pos).");

template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos,
		  region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InP, InPos, OutR, OutPos>)
inline ::fast_io::transmit_result prtransmit_some(InP &&in_p, InPos in_pos,
												  OutR &&out_r, OutPos out_pos,
												  ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::some,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::region>(
		in_p, in_pair, out_r, {static_cast<::fast_io::intfpos_t>(out_offset), ::fast_io::seekdir::beg}, bytes)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename... Bad>
	requires(details::sync_only_intent<InP, Bad...> && !details::valid_ops_2pos_pack_v<false, true, true, Bad...>)
inline void prtransmit_some(InP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::prtransmit_some requires mandatory single-argument positioned_coordinate (source) and region_coordinate (destination) anchors: operations::prtransmit_some(in, in_pos, out, out_pos, bytes).");

template <positioned_byte_input_device InP, ::fast_io::positioned_coordinate InPos,
		  region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InP, InPos, OutR, OutPos>)
inline ::fast_io::transmit_result prtransmit_all(InP &&in_p, InPos in_pos,
												 OutR &&out_r, OutPos out_pos,
												 ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const in_pair{details::pin_positioned_device_pair<false>(in_p, in_pos)};
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::all,
		details::transmit_endpoint_model::positioned,
		details::transmit_endpoint_model::region>(
		in_p, in_pair, out_r, {static_cast<::fast_io::intfpos_t>(out_offset), ::fast_io::seekdir::beg}, bytes)};
	return {res.transmitted};
}

template <positioned_byte_input_device InP, typename... Bad>
	requires(details::sync_only_intent<InP, Bad...> && !details::valid_ops_2pos_pack_v<false, true, true, Bad...>)
inline void prtransmit_all(InP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::prtransmit_all requires mandatory single-argument positioned_coordinate (source) and region_coordinate (destination) anchors: operations::prtransmit_all(in, in_pos, out, out_pos, bytes).");

// 7. R -> S (`operations::rstransmit*`)
template <region_byte_input_device InR, ::fast_io::region_coordinate InPos, stream_output_device OutS>
	requires(details::sync_only_intent<InR, InPos, OutS>)
inline ::fast_io::transmit_result rstransmit(InR &&in_r, InPos in_pos, OutS &&out_s) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::until_eof,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::stream>(in_r, in_offset, out_s, 0u, 0u);
}

template <region_byte_input_device InR, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InR, BadPos, Rest...> && !::fast_io::region_coordinate<BadPos>)
inline void rstransmit(InR &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rstransmit requires a mandatory single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the source.");

template <region_byte_input_device InR, ::fast_io::region_coordinate InPos, stream_output_device OutS>
	requires(details::sync_only_intent<InR, InPos, OutS>)
inline ::fast_io::transmit_result rstransmit_some(InR &&in_r, InPos in_pos, OutS &&out_s,
												  ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::some,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::stream>(in_r, in_offset, out_s, 0u, bytes);
}

template <region_byte_input_device InR, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InR, BadPos, Rest...> && !::fast_io::region_coordinate<BadPos>)
inline void rstransmit_some(InR &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rstransmit_some requires a mandatory single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the source.");

template <region_byte_input_device InR, ::fast_io::region_coordinate InPos, stream_output_device OutS>
	requires(details::sync_only_intent<InR, InPos, OutS>)
inline ::fast_io::transmit_result rstransmit_all(InR &&in_r, InPos in_pos, OutS &&out_s,
												 ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::all,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::stream>(in_r, in_offset, out_s, 0u, bytes);
}

template <region_byte_input_device InR, typename BadPos, typename... Rest>
	requires(details::sync_only_intent<InR, BadPos, Rest...> && !::fast_io::region_coordinate<BadPos>)
inline void rstransmit_all(InR &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rstransmit_all requires a mandatory single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the source.");

// 8. R -> P (`operations::rptransmit*`)
template <region_byte_input_device InR, ::fast_io::region_coordinate InPos,
		  positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InR, InPos, OutP, OutPos>)
inline ::fast_io::transmit_result rptransmit(InR &&in_r, InPos in_pos,
											 OutP &&out_p, OutPos out_pos) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::until_eof,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::positioned>(
		in_r, {static_cast<::fast_io::intfpos_t>(in_offset), ::fast_io::seekdir::beg}, out_p, out_pair, 0u)};
	return {res.transmitted};
}

template <region_byte_input_device InR, typename... Bad>
	requires(details::sync_only_intent<InR, Bad...> && !details::valid_ops_2pos_pack_v<true, false, false, Bad...>)
inline void rptransmit(InR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rptransmit requires mandatory single-argument region_coordinate (source) and positioned_coordinate (destination) anchors: operations::rptransmit(in, in_pos, out, out_pos).");

template <region_byte_input_device InR, ::fast_io::region_coordinate InPos,
		  positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InR, InPos, OutP, OutPos>)
inline ::fast_io::transmit_result rptransmit_some(InR &&in_r, InPos in_pos,
												  OutP &&out_p, OutPos out_pos,
												  ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::some,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::positioned>(
		in_r, {static_cast<::fast_io::intfpos_t>(in_offset), ::fast_io::seekdir::beg}, out_p, out_pair, bytes)};
	return {res.transmitted};
}

template <region_byte_input_device InR, typename... Bad>
	requires(details::sync_only_intent<InR, Bad...> && !details::valid_ops_2pos_pack_v<true, false, true, Bad...>)
inline void rptransmit_some(InR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rptransmit_some requires mandatory single-argument region_coordinate (source) and positioned_coordinate (destination) anchors: operations::rptransmit_some(in, in_pos, out, out_pos, bytes).");

template <region_byte_input_device InR, ::fast_io::region_coordinate InPos,
		  positioned_byte_output_device OutP, ::fast_io::positioned_coordinate OutPos>
	requires(details::sync_only_intent<InR, InPos, OutP, OutPos>)
inline ::fast_io::transmit_result rptransmit_all(InR &&in_r, InPos in_pos,
												 OutP &&out_p, OutPos out_pos,
												 ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	auto const out_pair{details::pin_positioned_device_pair<true>(out_p, out_pos)};
	auto const res{details::transmit_unified_engine_pair<
		details::transmit_completion_mode::all,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::positioned>(
		in_r, {static_cast<::fast_io::intfpos_t>(in_offset), ::fast_io::seekdir::beg}, out_p, out_pair, bytes)};
	return {res.transmitted};
}

template <region_byte_input_device InR, typename... Bad>
	requires(details::sync_only_intent<InR, Bad...> && !details::valid_ops_2pos_pack_v<true, false, true, Bad...>)
inline void rptransmit_all(InR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rptransmit_all requires mandatory single-argument region_coordinate (source) and positioned_coordinate (destination) anchors: operations::rptransmit_all(in, in_pos, out, out_pos, bytes).");

// 9. R -> R (`operations::rrtransmit*`, constexpr!)
template <region_byte_input_device InR, ::fast_io::region_coordinate InPos,
		  region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InR, InPos, OutR, OutPos>)
inline constexpr ::fast_io::transmit_result rrtransmit(InR &&in_r, InPos in_pos,
													   OutR &&out_r, OutPos out_pos) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::until_eof,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::region>(in_r, in_offset, out_r, out_offset, 0u);
}

template <region_byte_input_device InR, typename... Bad>
	requires(details::sync_only_intent<InR, Bad...> && !details::valid_ops_2pos_pack_v<true, true, false, Bad...>)
inline constexpr void rrtransmit(InR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rrtransmit requires mandatory single-argument region_coordinate anchors for both source and destination: operations::rrtransmit(in, in_pos, out, out_pos).");

template <region_byte_input_device InR, ::fast_io::region_coordinate InPos,
		  region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InR, InPos, OutR, OutPos>)
inline constexpr ::fast_io::transmit_result rrtransmit_some(InR &&in_r, InPos in_pos,
															OutR &&out_r, OutPos out_pos,
															::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::some,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::region>(in_r, in_offset, out_r, out_offset, bytes);
}

template <region_byte_input_device InR, typename... Bad>
	requires(details::sync_only_intent<InR, Bad...> && !details::valid_ops_2pos_pack_v<true, true, true, Bad...>)
inline constexpr void rrtransmit_some(InR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rrtransmit_some requires mandatory single-argument region_coordinate anchors for both source and destination: operations::rrtransmit_some(in, in_pos, out, out_pos, bytes).");

template <region_byte_input_device InR, ::fast_io::region_coordinate InPos,
		  region_byte_output_device OutR, ::fast_io::region_coordinate OutPos>
	requires(details::sync_only_intent<InR, InPos, OutR, OutPos>)
inline constexpr ::fast_io::transmit_result rrtransmit_all(InR &&in_r, InPos in_pos,
														   OutR &&out_r, OutPos out_pos,
														   ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_offset{details::resolve_region_offset(region_size_define(in_r), in_pos)};
	::std::size_t const out_offset{details::resolve_region_offset(region_size_define(out_r), out_pos)};
	return details::transmit_unified_engine<
		details::transmit_completion_mode::all,
		details::transmit_endpoint_model::region,
		details::transmit_endpoint_model::region>(in_r, in_offset, out_r, out_offset, bytes);
}

template <region_byte_input_device InR, typename... Bad>
	requires(details::sync_only_intent<InR, Bad...> && !details::valid_ops_2pos_pack_v<true, true, true, Bad...>)
inline constexpr void rrtransmit_all(InR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rrtransmit_all requires mandatory single-argument region_coordinate anchors for both source and destination: operations::rrtransmit_all(in, in_pos, out, out_pos, bytes).");

} // namespace operations

// =========================================================================
// Unified `mnp`-Driven Single-Segment & Multi-Segment `io::*transmit*`
// =========================================================================

namespace details::transmit_mnp
{

template <transmit_endpoint_model M, typename T>
consteval bool matches_out_endpoint() noexcept
{
	if constexpr (M == transmit_endpoint_model::stream)
	{
		return ::fast_io::stream_output_device<T>;
	}
	else if constexpr (M == transmit_endpoint_model::positioned)
	{
		return ::fast_io::positioned_byte_output_device<T>;
	}
	else
	{
		return ::fast_io::region_byte_output_device<T>;
	}
}

template <typename T>
consteval bool is_seekable_in_stream() noexcept
{
	if constexpr (!::fast_io::operations::defines::has_input_or_io_stream_ref_define<::std::remove_reference_t<T> &>)
	{
		return false;
	}
	else
	{
		using obs_t = ::std::remove_cvref_t<
			decltype(::fast_io::operations::input_stream_ref(::std::declval<::std::remove_reference_t<T> &>()))>;
		return ::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<obs_t> ||
			   ::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t> ||
			   ::fast_io::operations::decay::defines::input_stream_seek_dispatchable<obs_t> ||
			   ::fast_io::operations::decay::defines::io_stream_seek_dispatchable<obs_t>;
	}
}

template <typename T>
consteval bool is_seekable_out_stream() noexcept
{
	if constexpr (!::fast_io::operations::defines::has_output_or_io_stream_ref_define<::std::remove_reference_t<T> &>)
	{
		return false;
	}
	else
	{
		using obs_t = ::std::remove_cvref_t<
			decltype(::fast_io::operations::output_stream_ref(::std::declval<::std::remove_reference_t<T> &>()))>;
		return ::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<obs_t> ||
			   ::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t> ||
			   ::fast_io::operations::decay::defines::output_stream_seek_dispatchable<obs_t> ||
			   ::fast_io::operations::decay::defines::io_stream_seek_dispatchable<obs_t>;
	}
}

template <typename Stm, ::fast_io::io_coordinate Pos>
inline constexpr void seek_stream_input_for_transmit(Stm &stm, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(stm);
	using obs_t = ::std::remove_cvref_t<decltype(inref)>;
	positioned_intfpos_pair const pair{
		::fast_io::task_cur_coordinate<Pos>
			? positioned_intfpos_pair{checked_positioned_scale_unit<char>(extract_coordinate_offset(pos)),
									  ::fast_io::seekdir::cur}
			: extract_positioned_intfpos_pair(pos)};
	validate_positioned_request_coord(pair.off, pair.sdir);
	if constexpr (::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<obs_t>)
	{
		(void)::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(inref, pair.off, pair.sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t>)
	{
		(void)::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(inref, pair.off, pair.sdir);
	}
	else
	{
		using ch_t = typename obs_t::input_char_type;
		constexpr ::fast_io::intfpos_t u_sz{static_cast<::fast_io::intfpos_t>(sizeof(ch_t))};
		if constexpr (sizeof(ch_t) > 1u)
		{
			if ((pair.off % u_sz) != 0) [[unlikely]]
			{
				raise_region_invalid();
			}
		}
		::fast_io::intfpos_t const u_off{sizeof(ch_t) == 1u ? pair.off : (pair.off / u_sz)};
		if constexpr (::fast_io::operations::decay::defines::input_stream_seek_dispatchable<obs_t>)
		{
			(void)::fast_io::operations::decay::input_stream_seek_decay_dispatch(inref, u_off, pair.sdir);
		}
		else
		{
			(void)::fast_io::operations::decay::io_stream_seek_decay_dispatch(inref, u_off, pair.sdir);
		}
	}
}

template <typename Stm, ::fast_io::io_coordinate Pos>
inline constexpr void seek_stream_output_for_transmit(Stm &stm, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(stm);
	using obs_t = ::std::remove_cvref_t<decltype(outref)>;
	positioned_intfpos_pair const pair{
		::fast_io::task_cur_coordinate<Pos>
			? positioned_intfpos_pair{checked_positioned_scale_unit<char>(extract_coordinate_offset(pos)),
									  ::fast_io::seekdir::cur}
			: extract_positioned_intfpos_pair(pos)};
	validate_positioned_request_coord(pair.off, pair.sdir);
	if constexpr (::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<obs_t>)
	{
		(void)::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(outref, pair.off, pair.sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t>)
	{
		(void)::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(outref, pair.off, pair.sdir);
	}
	else
	{
		using ch_t = typename obs_t::output_char_type;
		constexpr ::fast_io::intfpos_t u_sz{static_cast<::fast_io::intfpos_t>(sizeof(ch_t))};
		if constexpr (sizeof(ch_t) > 1u)
		{
			if ((pair.off % u_sz) != 0) [[unlikely]]
			{
				raise_region_invalid();
			}
		}
		::fast_io::intfpos_t const u_off{sizeof(ch_t) == 1u ? pair.off : (pair.off / u_sz)};
		if constexpr (::fast_io::operations::decay::defines::output_stream_seek_dispatchable<obs_t>)
		{
			(void)::fast_io::operations::decay::output_stream_seek_decay_dispatch(outref, u_off, pair.sdir);
		}
		else
		{
			(void)::fast_io::operations::decay::io_stream_seek_decay_dispatch(outref, u_off, pair.sdir);
		}
	}
}

enum class coord_flavor : unsigned char
{
	none = 0,
	reg_ok = 1,
	dev_cur = 2,
	task_cur = 3
};

template <typename C>
consteval coord_flavor classify_coord_type() noexcept
{
	using clean_t = ::std::remove_cvref_t<C>;
	if constexpr (::fast_io::task_cur_coordinate<clean_t>)
	{
		return coord_flavor::task_cur;
	}
	else if constexpr (::fast_io::region_coordinate<clean_t>)
	{
		return coord_flavor::reg_ok;
	}
	else if constexpr (::fast_io::positioned_coordinate<clean_t>)
	{
		return coord_flavor::dev_cur;
	}
	else
	{
		return coord_flavor::none;
	}
}

enum class tok_kind : unsigned char
{
	unknown = 0,
	loose_seekdir = 1,
	coord = 2,
	byte_count = 3,
	ctrl_src = 4,
	ctrl_dst = 5,
	ctrl_bytes = 6,
	ctrl_eof = 7,
	ctrl_seg = 8,
	ctrl_transcode = 9
};

struct tok_meta
{
	tok_kind kind{tok_kind::unknown};
	bool can_be_out_ep{};
	bool out_ep_seekable{};
	coord_flavor c1{coord_flavor::none};
	coord_flavor c2{coord_flavor::none};
};

template <transmit_endpoint_model OutM, typename T>
consteval tok_meta inspect_token() noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	tok_meta m{};
	m.can_be_out_ep = matches_out_endpoint<OutM, T>();
	if constexpr (OutM == transmit_endpoint_model::stream)
	{
		if (m.can_be_out_ep)
		{
			m.out_ep_seekable = is_seekable_out_stream<T>();
		}
	}
	if constexpr (is_loose_seekdir_anchor_v<clean_t>)
	{
		m.kind = tok_kind::loose_seekdir;
	}
	else if constexpr (::fast_io::io_coordinate<clean_t>)
	{
		m.kind = tok_kind::coord;
		m.c1 = classify_coord_type<clean_t>();
	}
	else if constexpr (::fast_io::transmit_src_pos_control<clean_t>)
	{
		m.kind = tok_kind::ctrl_src;
		m.c1 = classify_coord_type<typename clean_t::coordinate_type>();
	}
	else if constexpr (::fast_io::transmit_dst_pos_control<clean_t>)
	{
		m.kind = tok_kind::ctrl_dst;
		m.c1 = classify_coord_type<typename clean_t::coordinate_type>();
	}
	else if constexpr (::fast_io::transmit_transfer_bytes_control<clean_t>)
	{
		m.kind = tok_kind::ctrl_bytes;
	}
	else if constexpr (::fast_io::transmit_transfer_eof_control<clean_t>)
	{
		m.kind = tok_kind::ctrl_eof;
	}
	else if constexpr (::fast_io::transmit_segment_control<clean_t>)
	{
		m.kind = tok_kind::ctrl_seg;
		m.c1 = classify_coord_type<typename clean_t::in_coordinate_type>();
		m.c2 = classify_coord_type<typename clean_t::out_coordinate_type>();
	}
	else if constexpr (::fast_io::transmit_transcode_control<clean_t>)
	{
		if constexpr (::fast_io::bounded_transcoder<::std::remove_cvref_t<typename clean_t::engine_type>>)
		{
			m.kind = tok_kind::ctrl_transcode;
		}
	}
	else if constexpr (::std::integral<clean_t> && !::std::same_as<clean_t, bool>)
	{
		m.kind = tok_kind::byte_count;
	}
	return m;
}

enum class anchor_src_mode : unsigned char
{
	none = 0,
	direct_coord = 1,
	wrapped_ctrl = 2,
	seg_desc = 3
};

enum class count_src_mode : unsigned char
{
	until_eof_mode = 0,
	direct_int = 1,
	wrapped_ctrl_bytes = 2,
	seg_desc = 3
};

struct planned_tx_segment
{
	anchor_src_mode in_mode{anchor_src_mode::none};
	::std::size_t in_idx{};
	anchor_src_mode out_mode{anchor_src_mode::none};
	::std::size_t out_idx{};
	count_src_mode cnt_mode{count_src_mode::until_eof_mode};
	::std::size_t cnt_idx{};
};

/*
 * Error codes:
 *   0 = valid
 *   1 = loose 2-arg seekdir tag
 *   2 = no matching output endpoint (do not claim call in overload resolution)
 *   3 = mnp::dev_cur passed to bounded region (R)
 *   4 = mnp::task_cur passed as initial anchor of bounded region (R)
 *   5 = missing mandatory initial region_coordinate on bounded region (R)
 *   6 = bare integer offset or malformed transmit control / missing byte count
 *   7 = coordinate anchor passed for non-seekable stream (S)
 */
template <::std::size_t Cap>
struct transmit_compile_plan
{
	int error_code{};
	::std::size_t out_ep_idx{};
	bool has_transcode{};
	::std::size_t transcode_idx{};
	::std::size_t num_segments{};
	planned_tx_segment segments[Cap]{};
};

template <transmit_completion_mode DefaultMode, transmit_endpoint_model InM, transmit_endpoint_model OutM,
		  typename InEp, typename... Tail>
consteval auto build_transmit_plan() noexcept
{
	constexpr ::std::size_t K{sizeof...(Tail)};
	constexpr ::std::size_t Cap{K + 2u};
	transmit_compile_plan<Cap> plan{};
	if constexpr (K == 0u)
	{
		plan.error_code = 2;
		return plan;
	}
	else
	{
		tok_meta const toks[K]{inspect_token<OutM, Tail>()...};
		bool any_out_ep{false};
		bool any_loose_seekdir{false};
		for (::std::size_t i{}; i != K; ++i)
		{
			if (toks[i].can_be_out_ep)
			{
				any_out_ep = true;
			}
			if (toks[i].kind == tok_kind::loose_seekdir)
			{
				any_loose_seekdir = true;
			}
		}
		if (!any_out_ep)
		{
			plan.error_code = 2;
			return plan;
		}
		if (any_loose_seekdir)
		{
			plan.error_code = 1;
			return plan;
		}

		// Locate `out_ep_idx`: index 0 (no leading `in_pos`) or index 1 (leading `in_pos` at index 0).
		::std::size_t out_i{};
		if (toks[0].can_be_out_ep)
		{
			out_i = 0u;
		}
		else if (K >= 2u && toks[1].can_be_out_ep)
		{
			out_i = 1u;
		}
		else
		{
			plan.error_code = 2;
			return plan;
		}
		plan.out_ep_idx = out_i;

		constexpr bool in_seekable{InM == transmit_endpoint_model::stream ? is_seekable_in_stream<InEp>() : true};
		bool const out_seekable{OutM == transmit_endpoint_model::stream ? toks[out_i].out_ep_seekable : true};

		bool in_established{false};
		bool out_established{false};

		auto check_in_coord = [&](coord_flavor cf) noexcept -> int {
			if (InM == transmit_endpoint_model::region)
			{
				if (cf == coord_flavor::dev_cur)
				{
					return 3;
				}
				if (cf == coord_flavor::task_cur && !in_established)
				{
					return 4;
				}
			}
			else if (InM == transmit_endpoint_model::stream && !in_seekable)
			{
				return 7;
			}
			return 0;
		};
		auto check_out_coord = [&](coord_flavor cf) noexcept -> int {
			if (OutM == transmit_endpoint_model::region)
			{
				if (cf == coord_flavor::dev_cur)
				{
					return 3;
				}
				if (cf == coord_flavor::task_cur && !out_established)
				{
					return 4;
				}
			}
			else if (OutM == transmit_endpoint_model::stream && !out_seekable)
			{
				return 7;
			}
			return 0;
		};

		anchor_src_mode pend_in_mode{anchor_src_mode::none};
		::std::size_t pend_in_idx{};
		anchor_src_mode pend_out_mode{anchor_src_mode::none};
		::std::size_t pend_out_idx{};

		if (out_i == 1u)
		{
			if (toks[0].kind == tok_kind::coord)
			{
				int const ec{check_in_coord(toks[0].c1)};
				if (ec != 0)
				{
					plan.error_code = ec;
					return plan;
				}
				pend_in_mode = anchor_src_mode::direct_coord;
				pend_in_idx = 0u;
			}
			else if (toks[0].kind == tok_kind::ctrl_src)
			{
				int const ec{check_in_coord(toks[0].c1)};
				if (ec != 0)
				{
					plan.error_code = ec;
					return plan;
				}
				pend_in_mode = anchor_src_mode::wrapped_ctrl;
				pend_in_idx = 0u;
			}
			else
			{
				plan.error_code = 6;
				return plan;
			}
		}

		auto emit_seg = [&](count_src_mode cm, ::std::size_t cidx) noexcept -> int {
			if (InM == transmit_endpoint_model::region && !in_established && pend_in_mode == anchor_src_mode::none)
			{
				return 5;
			}
			if (OutM == transmit_endpoint_model::region && !out_established && pend_out_mode == anchor_src_mode::none)
			{
				return 5;
			}
			plan.segments[plan.num_segments++] = {
				pend_in_mode, pend_in_idx, pend_out_mode, pend_out_idx, cm, cidx};
			in_established = true;
			out_established = true;
			pend_in_mode = anchor_src_mode::none;
			pend_out_mode = anchor_src_mode::none;
			return 0;
		};

		for (::std::size_t i{out_i + 1u}; i < K; ++i)
		{
			tok_kind const tk{toks[i].kind};
			if (tk == tok_kind::ctrl_transcode)
			{
				if (plan.has_transcode)
				{
					plan.error_code = 6;
					return plan;
				}
				plan.has_transcode = true;
				plan.transcode_idx = i;
				continue;
			}
			if (tk == tok_kind::ctrl_src)
			{
				if (pend_in_mode != anchor_src_mode::none)
				{
					plan.error_code = 6;
					return plan;
				}
				int const ec{check_in_coord(toks[i].c1)};
				if (ec != 0)
				{
					plan.error_code = ec;
					return plan;
				}
				pend_in_mode = anchor_src_mode::wrapped_ctrl;
				pend_in_idx = i;
				continue;
			}
			if (tk == tok_kind::ctrl_dst)
			{
				if (pend_out_mode != anchor_src_mode::none)
				{
					plan.error_code = 6;
					return plan;
				}
				int const ec{check_out_coord(toks[i].c1)};
				if (ec != 0)
				{
					plan.error_code = ec;
					return plan;
				}
				pend_out_mode = anchor_src_mode::wrapped_ctrl;
				pend_out_idx = i;
				continue;
			}
			if (tk == tok_kind::ctrl_seg)
			{
				if (pend_in_mode != anchor_src_mode::none || pend_out_mode != anchor_src_mode::none)
				{
					plan.error_code = 6;
					return plan;
				}
				int const ec_in{check_in_coord(toks[i].c1)};
				if (ec_in != 0)
				{
					plan.error_code = ec_in;
					return plan;
				}
				int const ec_out{check_out_coord(toks[i].c2)};
				if (ec_out != 0)
				{
					plan.error_code = ec_out;
					return plan;
				}
				pend_in_mode = anchor_src_mode::seg_desc;
				pend_in_idx = i;
				pend_out_mode = anchor_src_mode::seg_desc;
				pend_out_idx = i;
				int const ec_em{emit_seg(count_src_mode::seg_desc, i)};
				if (ec_em != 0)
				{
					plan.error_code = ec_em;
					return plan;
				}
				continue;
			}
			if (tk == tok_kind::ctrl_bytes)
			{
				int const ec_em{emit_seg(count_src_mode::wrapped_ctrl_bytes, i)};
				if (ec_em != 0)
				{
					plan.error_code = ec_em;
					return plan;
				}
				continue;
			}
			if (tk == tok_kind::ctrl_eof)
			{
				int const ec_em{emit_seg(count_src_mode::until_eof_mode, i)};
				if (ec_em != 0)
				{
					plan.error_code = ec_em;
					return plan;
				}
				continue;
			}
			if (tk == tok_kind::coord)
			{
				if (plan.num_segments == 0u && pend_out_mode == anchor_src_mode::none)
				{
					int const ec{check_out_coord(toks[i].c1)};
					if (ec != 0)
					{
						plan.error_code = ec;
						return plan;
					}
					pend_out_mode = anchor_src_mode::direct_coord;
					pend_out_idx = i;
					if constexpr (DefaultMode == transmit_completion_mode::until_eof)
					{
						// Check if next non-transcode token is an explicit transfer trigger (`ctrl_bytes` / `ctrl_eof`)
						::std::size_t nxt{i + 1u};
						while (nxt < K && toks[nxt].kind == tok_kind::ctrl_transcode)
						{
							++nxt;
						}
						if (nxt == K || (toks[nxt].kind != tok_kind::ctrl_bytes && toks[nxt].kind != tok_kind::ctrl_eof))
						{
							int const ec_em{emit_seg(count_src_mode::until_eof_mode, 0u)};
							if (ec_em != 0)
							{
								plan.error_code = ec_em;
								return plan;
							}
						}
					}
					continue;
				}
				// Continuation positional anchor(s): look ahead for paired `(in_coord, out_coord)`
				if (pend_in_mode != anchor_src_mode::none || pend_out_mode != anchor_src_mode::none)
				{
					plan.error_code = 6;
					return plan;
				}
				::std::size_t nxt{i + 1u};
				while (nxt < K && toks[nxt].kind == tok_kind::ctrl_transcode)
				{
					if (!plan.has_transcode)
					{
						plan.has_transcode = true;
						plan.transcode_idx = nxt;
					}
					else
					{
						plan.error_code = 6;
						return plan;
					}
					++nxt;
				}
				if (nxt < K && toks[nxt].kind == tok_kind::coord)
				{
					int const ec_in{check_in_coord(toks[i].c1)};
					if (ec_in != 0)
					{
						plan.error_code = ec_in;
						return plan;
					}
					int const ec_out{check_out_coord(toks[nxt].c1)};
					if (ec_out != 0)
					{
						plan.error_code = ec_out;
						return plan;
					}
					pend_in_mode = anchor_src_mode::direct_coord;
					pend_in_idx = i;
					pend_out_mode = anchor_src_mode::direct_coord;
					pend_out_idx = nxt;
					i = nxt;
				}
				else if constexpr (InM == transmit_endpoint_model::stream && OutM != transmit_endpoint_model::stream)
				{
					int const ec_out{check_out_coord(toks[i].c1)};
					if (ec_out != 0)
					{
						plan.error_code = ec_out;
						return plan;
					}
					pend_out_mode = anchor_src_mode::direct_coord;
					pend_out_idx = i;
				}
				else if constexpr (InM != transmit_endpoint_model::stream && OutM == transmit_endpoint_model::stream)
				{
					int const ec_in{check_in_coord(toks[i].c1)};
					if (ec_in != 0)
					{
						plan.error_code = ec_in;
						return plan;
					}
					pend_in_mode = anchor_src_mode::direct_coord;
					pend_in_idx = i;
				}
				else
				{
					plan.error_code = 6;
					return plan;
				}
				if constexpr (DefaultMode == transmit_completion_mode::until_eof)
				{
					::std::size_t peek{i + 1u};
					while (peek < K && toks[peek].kind == tok_kind::ctrl_transcode)
					{
						++peek;
					}
					if (peek == K || (toks[peek].kind != tok_kind::ctrl_bytes && toks[peek].kind != tok_kind::ctrl_eof))
					{
						int const ec_em{emit_seg(count_src_mode::until_eof_mode, 0u)};
						if (ec_em != 0)
						{
							plan.error_code = ec_em;
							return plan;
						}
					}
				}
				continue;
			}
			if (tk == tok_kind::byte_count)
			{
				if constexpr (DefaultMode == transmit_completion_mode::until_eof)
				{
					plan.error_code = 6;
					return plan;
				}
				else
				{
					if (plan.num_segments > 0u &&
						pend_in_mode == anchor_src_mode::none &&
						pend_out_mode == anchor_src_mode::none)
					{
						plan.error_code = 6;
						return plan;
					}
					int const ec_em{emit_seg(count_src_mode::direct_int, i)};
					if (ec_em != 0)
					{
						plan.error_code = ec_em;
						return plan;
					}
					continue;
				}
			}
			plan.error_code = 6;
			return plan;
		}

		if (plan.num_segments == 0u)
		{
			if constexpr (DefaultMode == transmit_completion_mode::until_eof)
			{
				int const ec_em{emit_seg(count_src_mode::until_eof_mode, 0u)};
				if (ec_em != 0)
				{
					plan.error_code = ec_em;
					return plan;
				}
			}
			else
			{
				if ((InM == transmit_endpoint_model::region && pend_in_mode == anchor_src_mode::none) ||
					(OutM == transmit_endpoint_model::region && pend_out_mode == anchor_src_mode::none))
				{
					plan.error_code = 5;
					return plan;
				}
				plan.error_code = 6;
				return plan;
			}
		}
		else if (pend_in_mode != anchor_src_mode::none || pend_out_mode != anchor_src_mode::none)
		{
			plan.error_code = 6;
			return plan;
		}

		return plan;
	}
}

template <transmit_completion_mode DefaultMode, transmit_endpoint_model InM, transmit_endpoint_model OutM,
		  typename InEp, typename... Tail>
inline constexpr auto transmit_plan_v{build_transmit_plan<DefaultMode, InM, OutM, InEp, Tail...>()};

template <transmit_completion_mode Mode, transmit_endpoint_model InM, transmit_endpoint_model OutM,
		  typename InEp, typename OutEp, typename Engine>
[[nodiscard]] inline constexpr transmit_pair_step_result
transmit_transcode_segment_pair(InEp &in_ep, positioned_intfpos_pair in_pair,
								OutEp &out_ep, positioned_intfpos_pair out_pair,
								::std::uint_least64_t requested,
								Engine const &proto_eng) FAST_IO_HERBCEPTIONS_THROWS
{
	transmit_source_adapter<InM, InEp> src{in_ep, in_pair.off, in_pair.sdir};
	transmit_sink_adapter<OutM, OutEp> dst{out_ep, out_pair.off, out_pair.sdir};
	if constexpr (Mode == transmit_completion_mode::all && InM == transmit_endpoint_model::region)
	{
		if (requested > src.remaining_limit()) [[unlikely]]
		{
			raise_region_eof();
		}
	}
	bool has_in_cap{Mode != transmit_completion_mode::until_eof};
	::std::uint_least64_t in_cap{requested};
	if constexpr (InM == transmit_endpoint_model::region)
	{
		::std::uint_least64_t const lim{src.remaining_limit()};
		if (!has_in_cap || lim < in_cap)
		{
			in_cap = lim;
			has_in_cap = true;
		}
	}

	auto eng{proto_eng};
	using eng_t = ::std::remove_cvref_t<Engine>;
	using from_u = typename eng_t::from_value_type;
	using to_u = typename eng_t::to_value_type;
	if (has_in_cap && (in_cap % sizeof(from_u)) != 0u) [[unlikely]]
	{
		raise_region_invalid();
	}

	::fast_io::uintfpos_t written_total{};
	auto emit = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
		::std::size_t const n{static_cast<::std::size_t>(l - f)};
		if (n != 0u)
		{
			if constexpr (OutM == transmit_endpoint_model::region)
			{
				if (n > dst.remaining_limit()) [[unlikely]]
				{
					raise_region_overflow();
				}
			}
			dst.write_all(f, l);
			written_total += n;
		}
	};

	constexpr ::std::size_t in_buf_bytes{4096u};
	constexpr ::std::size_t out_buf_units{(4096u / sizeof(to_u)) > 64u ? (4096u / sizeof(to_u)) : 64u};
	alignas(from_u)::std::byte raw_in[in_buf_bytes]{};
	to_u out_units[out_buf_units]{};
	::std::size_t carry{};
	::std::uint_least64_t consumed_in{};

	for (;;)
	{
		if (has_in_cap && consumed_in == in_cap)
		{
			break;
		}
		::std::size_t want{in_buf_bytes - carry};
		if (has_in_cap && (in_cap - consumed_in) < want)
		{
			want = static_cast<::std::size_t>(in_cap - consumed_in);
		}
		::std::byte *got_end{want != 0u ? src.read_some(raw_in + carry, raw_in + carry + want) : (raw_in + carry)};
		::std::size_t const got{static_cast<::std::size_t>(got_end - (raw_in + carry))};
		if (got == 0u)
		{
			if (Mode == transmit_completion_mode::all && has_in_cap && consumed_in < in_cap) [[unlikely]]
			{
				raise_region_eof();
			}
			break;
		}
		consumed_in += got;
		::std::size_t const avail{carry + got};
		::std::size_t const whole_units{avail / sizeof(from_u)};
		auto const *f_cur{reinterpret_cast<from_u const *>(raw_in)};
		auto const *f_end{f_cur + whole_units};
		while (f_cur != f_end)
		{
			auto const res{::fast_io::operations::transcode_process(
				eng, f_cur, f_end, out_units, out_units + out_buf_units)};
			if (res.to_next != out_units)
			{
				emit(reinterpret_cast<::std::byte const *>(out_units),
					 reinterpret_cast<::std::byte const *>(res.to_next));
			}
			if (res.from_next == f_cur && res.to_next == out_units)
			{
				break;
			}
			f_cur = res.from_next;
		}
		::std::size_t const consumed_whole{static_cast<::std::size_t>(f_cur - reinterpret_cast<from_u const *>(raw_in)) * sizeof(from_u)};
		carry = avail - consumed_whole;
		if (carry != 0u && consumed_whole != 0u)
		{
			FAST_IO_IF_CONSTEVAL
			{
				for (::std::size_t k{}; k != carry; ++k)
				{
					raw_in[k] = raw_in[consumed_whole + k];
				}
			}
			else
			{
				__builtin_memmove(raw_in, raw_in + consumed_whole, carry);
			}
		}
		if (consumed_whole == 0u && avail == in_buf_bytes) [[unlikely]]
		{
			raise_region_invalid();
		}
	}
	if (carry != 0u) [[unlikely]]
	{
		raise_region_invalid();
	}
	for (;;)
	{
		auto const fin{::fast_io::operations::transcode_finish(eng, out_units, out_units + out_buf_units)};
		if (fin.to_next != out_units)
		{
			emit(reinterpret_cast<::std::byte const *>(out_units),
				 reinterpret_cast<::std::byte const *>(fin.to_next));
		}
		if (fin.status == transcode_drain_status::complete)
		{
			break;
		}
		if (fin.to_next == out_units) [[unlikely]]
		{
			raise_region_invalid();
		}
	}
	return {written_total, {src.pos, src.sdir}, {dst.pos, dst.sdir}};
}

template <bool IsOutput, transmit_endpoint_model M, typename Ep, ::fast_io::io_coordinate Coord>
inline constexpr void apply_transmit_anchor(Ep &ep, positioned_intfpos_pair &active,
											bool &established, Coord const &coord) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (M == transmit_endpoint_model::stream)
	{
		if constexpr (IsOutput)
		{
			seek_stream_output_for_transmit(ep, coord);
		}
		else
		{
			seek_stream_input_for_transmit(ep, coord);
		}
		established = true;
	}
	else if constexpr (M == transmit_endpoint_model::positioned)
	{
		if constexpr (::fast_io::task_cur_coordinate<Coord>)
		{
			if (!established)
			{
				active = pin_positioned_device_pair<IsOutput>(ep, ::fast_io::mnp::dev_cur(0));
				established = true;
			}
			active.off = resolve_positioned_task_cur_offset(active.off, active.sdir, coord);
		}
		else
		{
			active = pin_positioned_device_pair<IsOutput>(ep, coord);
			established = true;
		}
	}
	else
	{
		::std::size_t const rsize{region_size_define(ep)};
		if constexpr (::fast_io::task_cur_coordinate<Coord>)
		{
			::std::size_t const nxt{resolve_region_task_cur_offset(rsize, static_cast<::std::size_t>(active.off), coord)};
			active = {static_cast<::fast_io::intfpos_t>(nxt), ::fast_io::seekdir::beg};
		}
		else
		{
			::std::size_t const nxt{resolve_region_offset(rsize, coord)};
			active = {static_cast<::fast_io::intfpos_t>(nxt), ::fast_io::seekdir::beg};
		}
		established = true;
	}
}

template <transmit_completion_mode Mode, transmit_endpoint_model InM, transmit_endpoint_model OutM,
		  bool HasTranscode, typename InEp, typename OutEp, typename TranscodeEng>
[[nodiscard]] inline constexpr transmit_pair_step_result
run_one_transmit_segment(InEp &in_ep, positioned_intfpos_pair in_pair,
						 OutEp &out_ep, positioned_intfpos_pair out_pair,
						 ::std::uint_least64_t bytes, TranscodeEng const &eng) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (HasTranscode)
	{
		return transmit_transcode_segment_pair<Mode, InM, OutM>(in_ep, in_pair, out_ep, out_pair, bytes, eng);
	}
	else if constexpr (InM == transmit_endpoint_model::stream && OutM == transmit_endpoint_model::stream)
	{
		if constexpr (Mode == transmit_completion_mode::some &&
					  requires { ::fast_io::operations::transmit_bytes_some(out_ep, in_ep, bytes); })
		{
			return {::fast_io::operations::transmit_bytes_some(out_ep, in_ep, bytes), in_pair, out_pair};
		}
		else if constexpr (Mode == transmit_completion_mode::all &&
						   requires { ::fast_io::operations::transmit_bytes_all(out_ep, in_ep, bytes); })
		{
			::fast_io::operations::transmit_bytes_all(out_ep, in_ep, bytes);
			return {bytes, in_pair, out_pair};
		}
		else if constexpr (Mode == transmit_completion_mode::until_eof &&
						   requires { ::fast_io::operations::transmit_until_eof(out_ep, in_ep); })
		{
			auto const r{::fast_io::operations::transmit_until_eof(out_ep, in_ep)};
			return {r.transmitted, in_pair, out_pair};
		}
		else
		{
			return transmit_unified_engine_pair<Mode, InM, OutM>(in_ep, in_pair, out_ep, out_pair, bytes);
		}
	}
	else if constexpr (InM == transmit_endpoint_model::region && OutM == transmit_endpoint_model::region &&
					   contiguous_input_region<::std::remove_cvref_t<InEp>> &&
					   contiguous_output_region<::std::remove_cvref_t<OutEp>>)
	{
		auto const r{transmit_contiguous_rr_fast_impl<Mode>(
			in_ep, static_cast<::std::size_t>(in_pair.off), out_ep, static_cast<::std::size_t>(out_pair.off), bytes)};
		::fast_io::intfpos_t const step_b{static_cast<::fast_io::intfpos_t>(r.transmitted)};
		return {r.transmitted,
				{in_pair.off + step_b, ::fast_io::seekdir::beg},
				{out_pair.off + step_b, ::fast_io::seekdir::beg}};
	}
	else
	{
		return transmit_unified_engine_pair<Mode, InM, OutM>(in_ep, in_pair, out_ep, out_pair, bytes);
	}
}

template <transmit_completion_mode DefaultMode, transmit_endpoint_model InM, transmit_endpoint_model OutM,
		  typename InEp, typename... Tail>
[[nodiscard]] inline constexpr ::fast_io::transmit_result
execute_io_transmit(InEp &in_ep, Tail &&...tail) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr auto plan{transmit_plan_v<DefaultMode, InM, OutM, InEp, Tail...>};
	static_assert(plan.error_code == 0);
	auto tup{::fast_io::containers::forward_as_tuple(::fast_io::freestanding::forward<Tail>(tail)...)};
	auto &out_ep{::fast_io::containers::get<plan.out_ep_idx>(tup)};

	if constexpr (InM == transmit_endpoint_model::region && OutM == transmit_endpoint_model::region &&
				  contiguous_input_region<::std::remove_cvref_t<InEp>> &&
				  contiguous_output_region<::std::remove_cvref_t<decltype(out_ep)>> &&
				  !plan.has_transcode && plan.num_segments == 1u &&
				  plan.segments[0].in_mode == anchor_src_mode::direct_coord &&
				  plan.segments[0].out_mode == anchor_src_mode::direct_coord &&
				  (plan.segments[0].cnt_mode == count_src_mode::until_eof_mode ||
				   plan.segments[0].cnt_mode == count_src_mode::direct_int))
	{
		constexpr auto seg0{plan.segments[0]};
		auto const &in_c{::fast_io::containers::get<seg0.in_idx>(tup)};
		auto const &out_c{::fast_io::containers::get<seg0.out_idx>(tup)};
		if constexpr (::fast_io::region_coordinate<::std::remove_cvref_t<decltype(in_c)>> &&
					  ::fast_io::region_coordinate<::std::remove_cvref_t<decltype(out_c)>>)
		{
			::std::size_t const in_off{resolve_region_offset(region_size_define(in_ep), in_c)};
			::std::size_t const out_off{resolve_region_offset(region_size_define(out_ep), out_c)};
			if constexpr (seg0.cnt_mode == count_src_mode::until_eof_mode)
			{
				return transmit_contiguous_rr_fast_impl<transmit_completion_mode::until_eof>(
					in_ep, in_off, out_ep, out_off, 0u);
			}
			else
			{
				auto const raw_n{::fast_io::containers::get<seg0.cnt_idx>(tup)};
				if constexpr (::std::signed_integral<::std::remove_cvref_t<decltype(raw_n)>>)
				{
					if (raw_n < 0) [[unlikely]]
					{
						raise_region_invalid();
					}
				}
				return transmit_contiguous_rr_fast_impl<DefaultMode>(
					in_ep, in_off, out_ep, out_off, static_cast<::std::uint_least64_t>(raw_n));
			}
		}
	}

	[[maybe_unused]] int const dummy_eng{};
	auto get_eng = [&]() constexpr noexcept -> decltype(auto) {
		if constexpr (plan.has_transcode)
		{
			return (::fast_io::containers::get<plan.transcode_idx>(tup).engine);
		}
		else
		{
			return (dummy_eng);
		}
	};

	positioned_intfpos_pair in_active{};
	positioned_intfpos_pair out_active{};
	bool in_est{false};
	bool out_est{false};
	::fast_io::uintfpos_t total_tx{};

	[&]<::std::size_t... S>(::std::index_sequence<S...>) constexpr FAST_IO_HERBCEPTIONS_THROWS {
		(([&]() constexpr FAST_IO_HERBCEPTIONS_THROWS {
			 constexpr auto seg{plan.segments[S]};
			 if constexpr (seg.in_mode == anchor_src_mode::direct_coord)
			 {
				 apply_transmit_anchor<false, InM>(
					 in_ep, in_active, in_est, ::fast_io::containers::get<seg.in_idx>(tup));
			 }
			 else if constexpr (seg.in_mode == anchor_src_mode::wrapped_ctrl)
			 {
				 apply_transmit_anchor<false, InM>(
					 in_ep, in_active, in_est, ::fast_io::containers::get<seg.in_idx>(tup).coord);
			 }
			 else if constexpr (seg.in_mode == anchor_src_mode::seg_desc)
			 {
				 apply_transmit_anchor<false, InM>(
					 in_ep, in_active, in_est, ::fast_io::containers::get<seg.in_idx>(tup).in_coord);
			 }
			 else if constexpr (InM == transmit_endpoint_model::positioned)
			 {
				 if (!in_est)
				 {
					 in_active = pin_positioned_device_pair<false>(in_ep, ::fast_io::mnp::dev_cur(0));
					 in_est = true;
				 }
			 }

			 if constexpr (seg.out_mode == anchor_src_mode::direct_coord)
			 {
				 apply_transmit_anchor<true, OutM>(
					 out_ep, out_active, out_est, ::fast_io::containers::get<seg.out_idx>(tup));
			 }
			 else if constexpr (seg.out_mode == anchor_src_mode::wrapped_ctrl)
			 {
				 apply_transmit_anchor<true, OutM>(
					 out_ep, out_active, out_est, ::fast_io::containers::get<seg.out_idx>(tup).coord);
			 }
			 else if constexpr (seg.out_mode == anchor_src_mode::seg_desc)
			 {
				 apply_transmit_anchor<true, OutM>(
					 out_ep, out_active, out_est, ::fast_io::containers::get<seg.out_idx>(tup).out_coord);
			 }
			 else if constexpr (OutM == transmit_endpoint_model::positioned)
			 {
				 if (!out_est)
				 {
					 out_active = pin_positioned_device_pair<true>(out_ep, ::fast_io::mnp::dev_cur(0));
					 out_est = true;
				 }
			 }

			 transmit_pair_step_result step{};
			 if constexpr (seg.cnt_mode == count_src_mode::until_eof_mode)
			 {
				 step = run_one_transmit_segment<
					 transmit_completion_mode::until_eof, InM, OutM, plan.has_transcode>(
					 in_ep, in_active, out_ep, out_active, 0u, get_eng());
			 }
			 else if constexpr (seg.cnt_mode == count_src_mode::direct_int)
			 {
				 auto const raw_n{::fast_io::containers::get<seg.cnt_idx>(tup)};
				 if constexpr (::std::signed_integral<::std::remove_cvref_t<decltype(raw_n)>>)
				 {
					 if (raw_n < 0) [[unlikely]]
					 {
						 raise_region_invalid();
					 }
				 }
				 step = run_one_transmit_segment<DefaultMode, InM, OutM, plan.has_transcode>(
					 in_ep, in_active, out_ep, out_active, static_cast<::std::uint_least64_t>(raw_n), get_eng());
			 }
			 else if constexpr (seg.cnt_mode == count_src_mode::wrapped_ctrl_bytes)
			 {
				 constexpr transmit_completion_mode eff_mode{
					 DefaultMode == transmit_completion_mode::some
						 ? transmit_completion_mode::some
						 : transmit_completion_mode::all};
				 step = run_one_transmit_segment<eff_mode, InM, OutM, plan.has_transcode>(
					 in_ep, in_active, out_ep, out_active,
					 ::fast_io::containers::get<seg.cnt_idx>(tup).bytes, get_eng());
			 }
			 else
			 {
				 auto const &sd{::fast_io::containers::get<seg.cnt_idx>(tup)};
				 if (sd.until_eof)
				 {
					 step = run_one_transmit_segment<
						 transmit_completion_mode::until_eof, InM, OutM, plan.has_transcode>(
						 in_ep, in_active, out_ep, out_active, 0u, get_eng());
				 }
				 else
				 {
					 constexpr transmit_completion_mode eff_mode{
						 DefaultMode == transmit_completion_mode::some
							 ? transmit_completion_mode::some
							 : transmit_completion_mode::all};
					 step = run_one_transmit_segment<eff_mode, InM, OutM, plan.has_transcode>(
						 in_ep, in_active, out_ep, out_active, sd.bytes, get_eng());
				 }
			 }
			 in_active = step.next_in;
			 out_active = step.next_out;
			 total_tx += step.transmitted;
		 }()),
		 ...);
	}(::std::make_index_sequence<plan.num_segments>{});

	return {total_tx};
}

} // namespace details::transmit_mnp

inline namespace io
{

#define FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(FUNC_NAME, DEF_MODE, IN_CONCEPT, IN_MODEL, OUT_MODEL, EXCLUDE_2ARG_SS)                                                                                                                                                                                                                                     \
	template <IN_CONCEPT InEp, typename... Tail>                                                                                                                                                                                                                                                                                                        \
		requires(details::sync_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                                            \
				 !(EXCLUDE_2ARG_SS && sizeof...(Tail) == 1u &&                                                                                                                                                                                                                                                                                          \
				   (details::transmit_mnp::matches_out_endpoint<details::transmit_endpoint_model::OUT_MODEL, Tail>() &&                                                                                                                                                                                                                                 \
					...)) &&                                                                                                                                                                                                                                                                                                                            \
				 details::transmit_mnp::transmit_plan_v<                                                                                                                                                                                                                                                                                                \
					 details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                       \
					 details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                        \
					 details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                                        \
						 .error_code == 0)                                                                                                                                                                                                                                                                                                              \
	inline constexpr ::fast_io::transmit_result FUNC_NAME(InEp &&in_ep, Tail &&...tail) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                                     \
	{                                                                                                                                                                                                                                                                                                                                                   \
		return details::transmit_mnp::execute_io_transmit<                                                                                                                                                                                                                                                                                              \
			details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                                \
			details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                                 \
			details::transmit_endpoint_model::OUT_MODEL>(in_ep, ::fast_io::freestanding::forward<Tail>(tail)...);                                                                                                                                                                                                                                       \
	}                                                                                                                                                                                                                                                                                                                                                   \
	template <IN_CONCEPT InEp, typename... Tail>                                                                                                                                                                                                                                                                                                        \
		requires(details::sync_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                                            \
				 details::transmit_mnp::transmit_plan_v<                                                                                                                                                                                                                                                                                                \
					 details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                       \
					 details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                        \
					 details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                                        \
						 .error_code == 1)                                                                                                                                                                                                                                                                                                              \
	inline constexpr void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");                                                                             \
	template <IN_CONCEPT InEp, typename... Tail>                                                                                                                                                                                                                                                                                                        \
		requires(details::sync_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                                            \
				 details::transmit_mnp::transmit_plan_v<                                                                                                                                                                                                                                                                                                \
					 details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                       \
					 details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                        \
					 details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                                        \
						 .error_code == 3)                                                                                                                                                                                                                                                                                                              \
	inline constexpr void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) from segment 2 onward.");                                                                                                      \
	template <IN_CONCEPT InEp, typename... Tail>                                                                                                                                                                                                                                                                                                        \
		requires(details::sync_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                                            \
				 details::transmit_mnp::transmit_plan_v<                                                                                                                                                                                                                                                                                                \
					 details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                       \
					 details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                        \
					 details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                                        \
						 .error_code == 4)                                                                                                                                                                                                                                                                                                              \
	inline constexpr void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid from segment 2 onward.");                                                                                                         \
	template <IN_CONCEPT InEp, typename... Tail>                                                                                                                                                                                                                                                                                                        \
		requires(details::sync_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                                            \
				 details::transmit_mnp::transmit_plan_v<                                                                                                                                                                                                                                                                                                \
					 details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                       \
					 details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                        \
					 details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                                        \
						 .error_code == 5)                                                                                                                                                                                                                                                                                                              \
	inline constexpr void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: bounded region I/O (R) endpoints require a mandatory single-argument region_coordinate anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)).");                                                                                                                                 \
	template <IN_CONCEPT InEp, typename... Tail>                                                                                                                                                                                                                                                                                                        \
		requires(details::sync_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                                            \
				 details::transmit_mnp::transmit_plan_v<                                                                                                                                                                                                                                                                                                \
					 details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                       \
					 details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                        \
					 details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                                        \
						 .error_code == 6)                                                                                                                                                                                                                                                                                                              \
	inline constexpr void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: malformed transmit arguments (bare integer offsets are forbidden — wrap offsets in mnp::beg/dev_cur/task_cur/end/fpos; mid-call single anchors on 2-positioned pairs must use mnp::src_pos/mnp::dst_pos or paired (in_pos, out_pos); *_some/*_all segments require a byte count)."); \
	template <IN_CONCEPT InEp, typename... Tail>                                                                                                                                                                                                                                                                                                        \
		requires(details::sync_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                                            \
				 details::transmit_mnp::transmit_plan_v<                                                                                                                                                                                                                                                                                                \
					 details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                       \
					 details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                        \
					 details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                                        \
						 .error_code == 7)                                                                                                                                                                                                                                                                                                              \
	inline constexpr void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: position anchors on a stream (S) endpoint require a seekable stream.")

// 1. S -> S (`transmit`, `transmit_some`, `transmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(transmit, until_eof, stream_input_device, stream, stream, true);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(transmit_some, some, stream_input_device, stream, stream, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(transmit_all, all, stream_input_device, stream, stream, false);

// 2. S -> P (`sptransmit`, `sptransmit_some`, `sptransmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(sptransmit, until_eof, stream_input_device, stream, positioned, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(sptransmit_some, some, stream_input_device, stream, positioned, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(sptransmit_all, all, stream_input_device, stream, positioned, false);

// 3. S -> R (`srtransmit`, `srtransmit_some`, `srtransmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(srtransmit, until_eof, stream_input_device, stream, region, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(srtransmit_some, some, stream_input_device, stream, region, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(srtransmit_all, all, stream_input_device, stream, region, false);

// 4. P -> S (`pstransmit`, `pstransmit_some`, `pstransmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(pstransmit, until_eof, positioned_byte_input_device, positioned, stream, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(pstransmit_some, some, positioned_byte_input_device, positioned, stream, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(pstransmit_all, all, positioned_byte_input_device, positioned, stream, false);

// 5. P -> P (`pptransmit`, `pptransmit_some`, `pptransmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(pptransmit, until_eof, positioned_byte_input_device, positioned, positioned, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(pptransmit_some, some, positioned_byte_input_device, positioned, positioned, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(pptransmit_all, all, positioned_byte_input_device, positioned, positioned, false);

// 6. P -> R (`prtransmit`, `prtransmit_some`, `prtransmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(prtransmit, until_eof, positioned_byte_input_device, positioned, region, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(prtransmit_some, some, positioned_byte_input_device, positioned, region, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(prtransmit_all, all, positioned_byte_input_device, positioned, region, false);

// 7. R -> S (`rstransmit`, `rstransmit_some`, `rstransmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rstransmit, until_eof, region_byte_input_device, region, stream, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rstransmit_some, some, region_byte_input_device, region, stream, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rstransmit_all, all, region_byte_input_device, region, stream, false);

// 8. R -> P (`rptransmit`, `rptransmit_some`, `rptransmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rptransmit, until_eof, region_byte_input_device, region, positioned, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rptransmit_some, some, region_byte_input_device, region, positioned, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rptransmit_all, all, region_byte_input_device, region, positioned, false);

// 9. R -> R (`rrtransmit`, `rrtransmit_some`, `rrtransmit_all`)
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rrtransmit, until_eof, region_byte_input_device, region, region, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rrtransmit_some, some, region_byte_input_device, region, region, false);
FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY(rrtransmit_all, all, region_byte_input_device, region, region, false);

#undef FAST_IO_DEFINE_IO_MNP_TRANSMIT_ENTRY

} // namespace io

} // namespace fast_io
