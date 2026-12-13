#pragma once

namespace fast_io::details::pack_indexing
{

#if __cplusplus > 202302L && defined(__cpp_pack_indexing) && __cpp_pack_indexing >= 202311L
#define FAST_IO_HAS_CXX26_PACK_INDEXING 1
#else
#define FAST_IO_HAS_CXX26_PACK_INDEXING 0
#endif

#if __cplusplus >= 202302L && defined(__cpp_static_call_operator) && __cpp_static_call_operator >= 202207L
#define FAST_IO_STATIC_CALL_OPERATOR static
#define FAST_IO_STATIC_CALL_OPERATOR_CONST
#else
#define FAST_IO_STATIC_CALL_OPERATOR
#define FAST_IO_STATIC_CALL_OPERATOR_CONST const
#endif

#if !FAST_IO_HAS_CXX26_PACK_INDEXING

template <typename Fn,
		  typename A0, typename A1, typename A2, typename A3,
		  typename A4, typename A5, typename A6, typename A7,
		  typename A8, typename A9, typename A10, typename A11,
		  typename A12, typename A13, typename A14, typename A15,
		  typename A16, typename A17, typename A18, typename A19,
		  typename A20, typename A21, typename A22, typename A23,
		  typename A24, typename A25, typename A26, typename A27,
		  typename A28, typename A29, typename A30, typename A31,
		  typename A32, typename A33, typename A34, typename A35,
		  typename A36, typename A37, typename A38, typename A39,
		  typename A40, typename A41, typename A42, typename A43,
		  typename A44, typename A45, typename A46, typename A47,
		  typename A48, typename A49, typename A50, typename A51,
		  typename A52, typename A53, typename A54, typename A55,
		  typename A56, typename A57, typename A58, typename A59,
		  typename A60, typename A61, typename A62, typename A63>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void emit_4x16_nonfinal_cxx20(
	Fn &fn,
	A0 &&a0, A1 &&a1, A2 &&a2, A3 &&a3, A4 &&a4, A5 &&a5, A6 &&a6, A7 &&a7,
	A8 &&a8, A9 &&a9, A10 &&a10, A11 &&a11, A12 &&a12, A13 &&a13, A14 &&a14, A15 &&a15,
	A16 &&a16, A17 &&a17, A18 &&a18, A19 &&a19, A20 &&a20, A21 &&a21, A22 &&a22, A23 &&a23,
	A24 &&a24, A25 &&a25, A26 &&a26, A27 &&a27, A28 &&a28, A29 &&a29, A30 &&a30, A31 &&a31,
	A32 &&a32, A33 &&a33, A34 &&a34, A35 &&a35, A36 &&a36, A37 &&a37, A38 &&a38, A39 &&a39,
	A40 &&a40, A41 &&a41, A42 &&a42, A43 &&a43, A44 &&a44, A45 &&a45, A46 &&a46, A47 &&a47,
	A48 &&a48, A49 &&a49, A50 &&a50, A51 &&a51, A52 &&a52, A53 &&a53, A54 &&a54, A55 &&a55,
	A56 &&a56, A57 &&a57, A58 &&a58, A59 &&a59, A60 &&a60, A61 &&a61, A62 &&a62, A63 &&a63)
{
	fn(::std::false_type{},
	   ::std::forward<A0>(a0), ::std::forward<A1>(a1), ::std::forward<A2>(a2), ::std::forward<A3>(a3),
	   ::std::forward<A4>(a4), ::std::forward<A5>(a5), ::std::forward<A6>(a6), ::std::forward<A7>(a7),
	   ::std::forward<A8>(a8), ::std::forward<A9>(a9), ::std::forward<A10>(a10), ::std::forward<A11>(a11),
	   ::std::forward<A12>(a12), ::std::forward<A13>(a13), ::std::forward<A14>(a14), ::std::forward<A15>(a15));
	fn(::std::false_type{},
	   ::std::forward<A16>(a16), ::std::forward<A17>(a17), ::std::forward<A18>(a18), ::std::forward<A19>(a19),
	   ::std::forward<A20>(a20), ::std::forward<A21>(a21), ::std::forward<A22>(a22), ::std::forward<A23>(a23),
	   ::std::forward<A24>(a24), ::std::forward<A25>(a25), ::std::forward<A26>(a26), ::std::forward<A27>(a27),
	   ::std::forward<A28>(a28), ::std::forward<A29>(a29), ::std::forward<A30>(a30), ::std::forward<A31>(a31));
	fn(::std::false_type{},
	   ::std::forward<A32>(a32), ::std::forward<A33>(a33), ::std::forward<A34>(a34), ::std::forward<A35>(a35),
	   ::std::forward<A36>(a36), ::std::forward<A37>(a37), ::std::forward<A38>(a38), ::std::forward<A39>(a39),
	   ::std::forward<A40>(a40), ::std::forward<A41>(a41), ::std::forward<A42>(a42), ::std::forward<A43>(a43),
	   ::std::forward<A44>(a44), ::std::forward<A45>(a45), ::std::forward<A46>(a46), ::std::forward<A47>(a47));
	fn(::std::false_type{},
	   ::std::forward<A48>(a48), ::std::forward<A49>(a49), ::std::forward<A50>(a50), ::std::forward<A51>(a51),
	   ::std::forward<A52>(a52), ::std::forward<A53>(a53), ::std::forward<A54>(a54), ::std::forward<A55>(a55),
	   ::std::forward<A56>(a56), ::std::forward<A57>(a57), ::std::forward<A58>(a58), ::std::forward<A59>(a59),
	   ::std::forward<A60>(a60), ::std::forward<A61>(a61), ::std::forward<A62>(a62), ::std::forward<A63>(a63));
}

template <typename Fn,
		  typename A0, typename A1, typename A2, typename A3,
		  typename A4, typename A5, typename A6, typename A7,
		  typename A8, typename A9, typename A10, typename A11,
		  typename A12, typename A13, typename A14, typename A15,
		  typename A16, typename A17, typename A18, typename A19,
		  typename A20, typename A21, typename A22, typename A23,
		  typename A24, typename A25, typename A26, typename A27,
		  typename A28, typename A29, typename A30, typename A31,
		  typename A32, typename A33, typename A34, typename A35,
		  typename A36, typename A37, typename A38, typename A39,
		  typename A40, typename A41, typename A42, typename A43,
		  typename A44, typename A45, typename A46, typename A47,
		  typename A48, typename A49, typename A50, typename A51,
		  typename A52, typename A53, typename A54, typename A55,
		  typename A56, typename A57, typename A58, typename A59,
		  typename A60, typename A61, typename A62, typename A63>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool all_4x16_nonfinal_cxx20(
	Fn &fn,
	A0 &&a0, A1 &&a1, A2 &&a2, A3 &&a3, A4 &&a4, A5 &&a5, A6 &&a6, A7 &&a7,
	A8 &&a8, A9 &&a9, A10 &&a10, A11 &&a11, A12 &&a12, A13 &&a13, A14 &&a14, A15 &&a15,
	A16 &&a16, A17 &&a17, A18 &&a18, A19 &&a19, A20 &&a20, A21 &&a21, A22 &&a22, A23 &&a23,
	A24 &&a24, A25 &&a25, A26 &&a26, A27 &&a27, A28 &&a28, A29 &&a29, A30 &&a30, A31 &&a31,
	A32 &&a32, A33 &&a33, A34 &&a34, A35 &&a35, A36 &&a36, A37 &&a37, A38 &&a38, A39 &&a39,
	A40 &&a40, A41 &&a41, A42 &&a42, A43 &&a43, A44 &&a44, A45 &&a45, A46 &&a46, A47 &&a47,
	A48 &&a48, A49 &&a49, A50 &&a50, A51 &&a51, A52 &&a52, A53 &&a53, A54 &&a54, A55 &&a55,
	A56 &&a56, A57 &&a57, A58 &&a58, A59 &&a59, A60 &&a60, A61 &&a61, A62 &&a62, A63 &&a63)
{
	return fn(::std::false_type{},
			  ::std::forward<A0>(a0), ::std::forward<A1>(a1), ::std::forward<A2>(a2), ::std::forward<A3>(a3),
			  ::std::forward<A4>(a4), ::std::forward<A5>(a5), ::std::forward<A6>(a6), ::std::forward<A7>(a7),
			  ::std::forward<A8>(a8), ::std::forward<A9>(a9), ::std::forward<A10>(a10), ::std::forward<A11>(a11),
			  ::std::forward<A12>(a12), ::std::forward<A13>(a13), ::std::forward<A14>(a14), ::std::forward<A15>(a15)) &&
		   fn(::std::false_type{},
			  ::std::forward<A16>(a16), ::std::forward<A17>(a17), ::std::forward<A18>(a18), ::std::forward<A19>(a19),
			  ::std::forward<A20>(a20), ::std::forward<A21>(a21), ::std::forward<A22>(a22), ::std::forward<A23>(a23),
			  ::std::forward<A24>(a24), ::std::forward<A25>(a25), ::std::forward<A26>(a26), ::std::forward<A27>(a27),
			  ::std::forward<A28>(a28), ::std::forward<A29>(a29), ::std::forward<A30>(a30), ::std::forward<A31>(a31)) &&
		   fn(::std::false_type{},
			  ::std::forward<A32>(a32), ::std::forward<A33>(a33), ::std::forward<A34>(a34), ::std::forward<A35>(a35),
			  ::std::forward<A36>(a36), ::std::forward<A37>(a37), ::std::forward<A38>(a38), ::std::forward<A39>(a39),
			  ::std::forward<A40>(a40), ::std::forward<A41>(a41), ::std::forward<A42>(a42), ::std::forward<A43>(a43),
			  ::std::forward<A44>(a44), ::std::forward<A45>(a45), ::std::forward<A46>(a46), ::std::forward<A47>(a47)) &&
		   fn(::std::false_type{},
			  ::std::forward<A48>(a48), ::std::forward<A49>(a49), ::std::forward<A50>(a50), ::std::forward<A51>(a51),
			  ::std::forward<A52>(a52), ::std::forward<A53>(a53), ::std::forward<A54>(a54), ::std::forward<A55>(a55),
			  ::std::forward<A56>(a56), ::std::forward<A57>(a57), ::std::forward<A58>(a58), ::std::forward<A59>(a59),
			  ::std::forward<A60>(a60), ::std::forward<A61>(a61), ::std::forward<A62>(a62), ::std::forward<A63>(a63));
}

template <typename Fn, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void for_each_pack_tile16_cxx20(Fn &fn, Args &&...args)
{
	if constexpr (sizeof...(Args) == 0u)
	{
		(void)fn;
	}
	else if constexpr (sizeof...(Args) <= 16u)
	{
		fn(::std::true_type{}, ::std::forward<Args>(args)...);
	}
	else if constexpr (sizeof...(Args) >= 65u)
	{
		[&]<typename A0, typename A1, typename A2, typename A3,
			typename A4, typename A5, typename A6, typename A7,
			typename A8, typename A9, typename A10, typename A11,
			typename A12, typename A13, typename A14, typename A15,
			typename A16, typename A17, typename A18, typename A19,
			typename A20, typename A21, typename A22, typename A23,
			typename A24, typename A25, typename A26, typename A27,
			typename A28, typename A29, typename A30, typename A31,
			typename A32, typename A33, typename A34, typename A35,
			typename A36, typename A37, typename A38, typename A39,
			typename A40, typename A41, typename A42, typename A43,
			typename A44, typename A45, typename A46, typename A47,
			typename A48, typename A49, typename A50, typename A51,
			typename A52, typename A53, typename A54, typename A55,
			typename A56, typename A57, typename A58, typename A59,
			typename A60, typename A61, typename A62, typename A63,
			typename... Rest>(
			A0 &&a0, A1 &&a1, A2 &&a2, A3 &&a3, A4 &&a4, A5 &&a5, A6 &&a6, A7 &&a7,
			A8 &&a8, A9 &&a9, A10 &&a10, A11 &&a11, A12 &&a12, A13 &&a13, A14 &&a14, A15 &&a15,
			A16 &&a16, A17 &&a17, A18 &&a18, A19 &&a19, A20 &&a20, A21 &&a21, A22 &&a22, A23 &&a23,
			A24 &&a24, A25 &&a25, A26 &&a26, A27 &&a27, A28 &&a28, A29 &&a29, A30 &&a30, A31 &&a31,
			A32 &&a32, A33 &&a33, A34 &&a34, A35 &&a35, A36 &&a36, A37 &&a37, A38 &&a38, A39 &&a39,
			A40 &&a40, A41 &&a41, A42 &&a42, A43 &&a43, A44 &&a44, A45 &&a45, A46 &&a46, A47 &&a47,
			A48 &&a48, A49 &&a49, A50 &&a50, A51 &&a51, A52 &&a52, A53 &&a53, A54 &&a54, A55 &&a55,
			A56 &&a56, A57 &&a57, A58 &&a58, A59 &&a59, A60 &&a60, A61 &&a61, A62 &&a62, A63 &&a63,
			Rest &&...rest) constexpr {
			emit_4x16_nonfinal_cxx20(
				fn,
				::std::forward<A0>(a0), ::std::forward<A1>(a1), ::std::forward<A2>(a2), ::std::forward<A3>(a3),
				::std::forward<A4>(a4), ::std::forward<A5>(a5), ::std::forward<A6>(a6), ::std::forward<A7>(a7),
				::std::forward<A8>(a8), ::std::forward<A9>(a9), ::std::forward<A10>(a10), ::std::forward<A11>(a11),
				::std::forward<A12>(a12), ::std::forward<A13>(a13), ::std::forward<A14>(a14), ::std::forward<A15>(a15),
				::std::forward<A16>(a16), ::std::forward<A17>(a17), ::std::forward<A18>(a18), ::std::forward<A19>(a19),
				::std::forward<A20>(a20), ::std::forward<A21>(a21), ::std::forward<A22>(a22), ::std::forward<A23>(a23),
				::std::forward<A24>(a24), ::std::forward<A25>(a25), ::std::forward<A26>(a26), ::std::forward<A27>(a27),
				::std::forward<A28>(a28), ::std::forward<A29>(a29), ::std::forward<A30>(a30), ::std::forward<A31>(a31),
				::std::forward<A32>(a32), ::std::forward<A33>(a33), ::std::forward<A34>(a34), ::std::forward<A35>(a35),
				::std::forward<A36>(a36), ::std::forward<A37>(a37), ::std::forward<A38>(a38), ::std::forward<A39>(a39),
				::std::forward<A40>(a40), ::std::forward<A41>(a41), ::std::forward<A42>(a42), ::std::forward<A43>(a43),
				::std::forward<A44>(a44), ::std::forward<A45>(a45), ::std::forward<A46>(a46), ::std::forward<A47>(a47),
				::std::forward<A48>(a48), ::std::forward<A49>(a49), ::std::forward<A50>(a50), ::std::forward<A51>(a51),
				::std::forward<A52>(a52), ::std::forward<A53>(a53), ::std::forward<A54>(a54), ::std::forward<A55>(a55),
				::std::forward<A56>(a56), ::std::forward<A57>(a57), ::std::forward<A58>(a58), ::std::forward<A59>(a59),
				::std::forward<A60>(a60), ::std::forward<A61>(a61), ::std::forward<A62>(a62), ::std::forward<A63>(a63));
			for_each_pack_tile16_cxx20(fn, ::std::forward<Rest>(rest)...);
		}(::std::forward<Args>(args)...);
	}
	else
	{
		[&]<typename A0, typename A1, typename A2, typename A3,
			typename A4, typename A5, typename A6, typename A7,
			typename A8, typename A9, typename A10, typename A11,
			typename A12, typename A13, typename A14, typename A15,
			typename... Rest>(
			A0 &&a0, A1 &&a1, A2 &&a2, A3 &&a3, A4 &&a4, A5 &&a5, A6 &&a6, A7 &&a7,
			A8 &&a8, A9 &&a9, A10 &&a10, A11 &&a11, A12 &&a12, A13 &&a13, A14 &&a14, A15 &&a15,
			Rest &&...rest) constexpr {
			fn(::std::false_type{},
			   ::std::forward<A0>(a0), ::std::forward<A1>(a1), ::std::forward<A2>(a2), ::std::forward<A3>(a3),
			   ::std::forward<A4>(a4), ::std::forward<A5>(a5), ::std::forward<A6>(a6), ::std::forward<A7>(a7),
			   ::std::forward<A8>(a8), ::std::forward<A9>(a9), ::std::forward<A10>(a10), ::std::forward<A11>(a11),
			   ::std::forward<A12>(a12), ::std::forward<A13>(a13), ::std::forward<A14>(a14), ::std::forward<A15>(a15));
			for_each_pack_tile16_cxx20(fn, ::std::forward<Rest>(rest)...);
		}(::std::forward<Args>(args)...);
	}
}

template <typename Fn, typename... Args>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool all_pack_tiles16_cxx20(Fn &fn, Args &&...args)
{
	if constexpr (sizeof...(Args) == 0u)
	{
		(void)fn;
		return true;
	}
	else if constexpr (sizeof...(Args) <= 16u)
	{
		return fn(::std::true_type{}, ::std::forward<Args>(args)...);
	}
	else if constexpr (sizeof...(Args) >= 65u)
	{
		return [&]<typename A0, typename A1, typename A2, typename A3,
				   typename A4, typename A5, typename A6, typename A7,
				   typename A8, typename A9, typename A10, typename A11,
				   typename A12, typename A13, typename A14, typename A15,
				   typename A16, typename A17, typename A18, typename A19,
				   typename A20, typename A21, typename A22, typename A23,
				   typename A24, typename A25, typename A26, typename A27,
				   typename A28, typename A29, typename A30, typename A31,
				   typename A32, typename A33, typename A34, typename A35,
				   typename A36, typename A37, typename A38, typename A39,
				   typename A40, typename A41, typename A42, typename A43,
				   typename A44, typename A45, typename A46, typename A47,
				   typename A48, typename A49, typename A50, typename A51,
				   typename A52, typename A53, typename A54, typename A55,
				   typename A56, typename A57, typename A58, typename A59,
				   typename A60, typename A61, typename A62, typename A63,
				   typename... Rest>(
				   A0 &&a0, A1 &&a1, A2 &&a2, A3 &&a3, A4 &&a4, A5 &&a5, A6 &&a6, A7 &&a7,
				   A8 &&a8, A9 &&a9, A10 &&a10, A11 &&a11, A12 &&a12, A13 &&a13, A14 &&a14, A15 &&a15,
				   A16 &&a16, A17 &&a17, A18 &&a18, A19 &&a19, A20 &&a20, A21 &&a21, A22 &&a22, A23 &&a23,
				   A24 &&a24, A25 &&a25, A26 &&a26, A27 &&a27, A28 &&a28, A29 &&a29, A30 &&a30, A31 &&a31,
				   A32 &&a32, A33 &&a33, A34 &&a34, A35 &&a35, A36 &&a36, A37 &&a37, A38 &&a38, A39 &&a39,
				   A40 &&a40, A41 &&a41, A42 &&a42, A43 &&a43, A44 &&a44, A45 &&a45, A46 &&a46, A47 &&a47,
				   A48 &&a48, A49 &&a49, A50 &&a50, A51 &&a51, A52 &&a52, A53 &&a53, A54 &&a54, A55 &&a55,
				   A56 &&a56, A57 &&a57, A58 &&a58, A59 &&a59, A60 &&a60, A61 &&a61, A62 &&a62, A63 &&a63,
				   Rest &&...rest) constexpr -> bool {
			return all_4x16_nonfinal_cxx20(
					   fn,
					   ::std::forward<A0>(a0), ::std::forward<A1>(a1), ::std::forward<A2>(a2), ::std::forward<A3>(a3),
					   ::std::forward<A4>(a4), ::std::forward<A5>(a5), ::std::forward<A6>(a6), ::std::forward<A7>(a7),
					   ::std::forward<A8>(a8), ::std::forward<A9>(a9), ::std::forward<A10>(a10), ::std::forward<A11>(a11),
					   ::std::forward<A12>(a12), ::std::forward<A13>(a13), ::std::forward<A14>(a14), ::std::forward<A15>(a15),
					   ::std::forward<A16>(a16), ::std::forward<A17>(a17), ::std::forward<A18>(a18), ::std::forward<A19>(a19),
					   ::std::forward<A20>(a20), ::std::forward<A21>(a21), ::std::forward<A22>(a22), ::std::forward<A23>(a23),
					   ::std::forward<A24>(a24), ::std::forward<A25>(a25), ::std::forward<A26>(a26), ::std::forward<A27>(a27),
					   ::std::forward<A28>(a28), ::std::forward<A29>(a29), ::std::forward<A30>(a30), ::std::forward<A31>(a31),
					   ::std::forward<A32>(a32), ::std::forward<A33>(a33), ::std::forward<A34>(a34), ::std::forward<A35>(a35),
					   ::std::forward<A36>(a36), ::std::forward<A37>(a37), ::std::forward<A38>(a38), ::std::forward<A39>(a39),
					   ::std::forward<A40>(a40), ::std::forward<A41>(a41), ::std::forward<A42>(a42), ::std::forward<A43>(a43),
					   ::std::forward<A44>(a44), ::std::forward<A45>(a45), ::std::forward<A46>(a46), ::std::forward<A47>(a47),
					   ::std::forward<A48>(a48), ::std::forward<A49>(a49), ::std::forward<A50>(a50), ::std::forward<A51>(a51),
					   ::std::forward<A52>(a52), ::std::forward<A53>(a53), ::std::forward<A54>(a54), ::std::forward<A55>(a55),
					   ::std::forward<A56>(a56), ::std::forward<A57>(a57), ::std::forward<A58>(a58), ::std::forward<A59>(a59),
					   ::std::forward<A60>(a60), ::std::forward<A61>(a61), ::std::forward<A62>(a62), ::std::forward<A63>(a63)) &&
				   all_pack_tiles16_cxx20(fn, ::std::forward<Rest>(rest)...);
		}(::std::forward<Args>(args)...);
	}
	else
	{
		return [&]<typename A0, typename A1, typename A2, typename A3,
				   typename A4, typename A5, typename A6, typename A7,
				   typename A8, typename A9, typename A10, typename A11,
				   typename A12, typename A13, typename A14, typename A15,
				   typename... Rest>(
				   A0 &&a0, A1 &&a1, A2 &&a2, A3 &&a3, A4 &&a4, A5 &&a5, A6 &&a6, A7 &&a7,
				   A8 &&a8, A9 &&a9, A10 &&a10, A11 &&a11, A12 &&a12, A13 &&a13, A14 &&a14, A15 &&a15,
				   Rest &&...rest) constexpr -> bool {
			return fn(::std::false_type{},
					  ::std::forward<A0>(a0), ::std::forward<A1>(a1), ::std::forward<A2>(a2), ::std::forward<A3>(a3),
					  ::std::forward<A4>(a4), ::std::forward<A5>(a5), ::std::forward<A6>(a6), ::std::forward<A7>(a7),
					  ::std::forward<A8>(a8), ::std::forward<A9>(a9), ::std::forward<A10>(a10), ::std::forward<A11>(a11),
					  ::std::forward<A12>(a12), ::std::forward<A13>(a13), ::std::forward<A14>(a14), ::std::forward<A15>(a15)) &&
				   all_pack_tiles16_cxx20(fn, ::std::forward<Rest>(rest)...);
		}(::std::forward<Args>(args)...);
	}
}

#endif // !FAST_IO_HAS_CXX26_PACK_INDEXING

/// @brief Partitions an arbitrary parameter pack into fixed 16-argument tiles (plus one final 1..16 tail tile),
///        invoking `fn(std::bool_constant<IsLast>{}, tile_args...)` in strict left-to-right order.
/// @details Under C++26 (`__cpp_pack_indexing >= 202311L`), slices directly via `args...[16 * k + j]` in a single
///          flat fold with zero intermediate tuple/splitter instantiations. Under C++20/23, uses a Radix-64 -> 4x16
///          splitter requiring only ceil(N / 64) peel steps.
template <typename Fn, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void for_each_pack_tile16(Fn &&fn, Args &&...args)
{
	if constexpr (sizeof...(Args) == 0u)
	{
		(void)fn;
	}
	else
	{
#if FAST_IO_HAS_CXX26_PACK_INDEXING
		constexpr ::std::size_t total{sizeof...(Args)};
		constexpr ::std::size_t full_tiles{(total - 1u) / 16u};
		if constexpr (full_tiles != 0u)
		{
			[&]<::std::size_t... k>(::std::index_sequence<k...>) constexpr {
				(fn(::std::false_type{},
					::std::forward<Args...[16u * k + 0u]>(args...[16u * k + 0u]),
					::std::forward<Args...[16u * k + 1u]>(args...[16u * k + 1u]),
					::std::forward<Args...[16u * k + 2u]>(args...[16u * k + 2u]),
					::std::forward<Args...[16u * k + 3u]>(args...[16u * k + 3u]),
					::std::forward<Args...[16u * k + 4u]>(args...[16u * k + 4u]),
					::std::forward<Args...[16u * k + 5u]>(args...[16u * k + 5u]),
					::std::forward<Args...[16u * k + 6u]>(args...[16u * k + 6u]),
					::std::forward<Args...[16u * k + 7u]>(args...[16u * k + 7u]),
					::std::forward<Args...[16u * k + 8u]>(args...[16u * k + 8u]),
					::std::forward<Args...[16u * k + 9u]>(args...[16u * k + 9u]),
					::std::forward<Args...[16u * k + 10u]>(args...[16u * k + 10u]),
					::std::forward<Args...[16u * k + 11u]>(args...[16u * k + 11u]),
					::std::forward<Args...[16u * k + 12u]>(args...[16u * k + 12u]),
					::std::forward<Args...[16u * k + 13u]>(args...[16u * k + 13u]),
					::std::forward<Args...[16u * k + 14u]>(args...[16u * k + 14u]),
					::std::forward<Args...[16u * k + 15u]>(args...[16u * k + 15u])),
				 ...);
			}(::std::make_index_sequence<full_tiles>{});
		}
		constexpr ::std::size_t tail_base{16u * full_tiles};
		constexpr ::std::size_t tail_len{total - tail_base};
		[&]<::std::size_t... r>(::std::index_sequence<r...>) constexpr {
			fn(::std::true_type{},
			   ::std::forward<Args...[tail_base + r]>(args...[tail_base + r])...);
		}(::std::make_index_sequence<tail_len>{});
#else
		for_each_pack_tile16_cxx20(fn, ::std::forward<Args>(args)...);
#endif
	}
}

/// @brief Short-circuiting boolean counterpart of `for_each_pack_tile16`.
template <typename Fn, typename... Args>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool all_pack_tiles16(Fn &&fn, Args &&...args)
{
	if constexpr (sizeof...(Args) == 0u)
	{
		(void)fn;
		return true;
	}
	else
	{
#if FAST_IO_HAS_CXX26_PACK_INDEXING
		constexpr ::std::size_t total{sizeof...(Args)};
		constexpr ::std::size_t full_tiles{(total - 1u) / 16u};
		if constexpr (full_tiles != 0u)
		{
			bool const prefix_ok{[&]<::std::size_t... k>(::std::index_sequence<k...>) constexpr -> bool {
				return (fn(::std::false_type{},
						   ::std::forward<Args...[16u * k + 0u]>(args...[16u * k + 0u]),
						   ::std::forward<Args...[16u * k + 1u]>(args...[16u * k + 1u]),
						   ::std::forward<Args...[16u * k + 2u]>(args...[16u * k + 2u]),
						   ::std::forward<Args...[16u * k + 3u]>(args...[16u * k + 3u]),
						   ::std::forward<Args...[16u * k + 4u]>(args...[16u * k + 4u]),
						   ::std::forward<Args...[16u * k + 5u]>(args...[16u * k + 5u]),
						   ::std::forward<Args...[16u * k + 6u]>(args...[16u * k + 6u]),
						   ::std::forward<Args...[16u * k + 7u]>(args...[16u * k + 7u]),
						   ::std::forward<Args...[16u * k + 8u]>(args...[16u * k + 8u]),
						   ::std::forward<Args...[16u * k + 9u]>(args...[16u * k + 9u]),
						   ::std::forward<Args...[16u * k + 10u]>(args...[16u * k + 10u]),
						   ::std::forward<Args...[16u * k + 11u]>(args...[16u * k + 11u]),
						   ::std::forward<Args...[16u * k + 12u]>(args...[16u * k + 12u]),
						   ::std::forward<Args...[16u * k + 13u]>(args...[16u * k + 13u]),
						   ::std::forward<Args...[16u * k + 14u]>(args...[16u * k + 14u]),
						   ::std::forward<Args...[16u * k + 15u]>(args...[16u * k + 15u])) &&
						...);
			}(::std::make_index_sequence<full_tiles>{})};
			if (!prefix_ok)
			{
				return false;
			}
		}
		constexpr ::std::size_t tail_base{16u * full_tiles};
		constexpr ::std::size_t tail_len{total - tail_base};
		return [&]<::std::size_t... r>(::std::index_sequence<r...>) constexpr -> bool {
			return fn(::std::true_type{},
					  ::std::forward<Args...[tail_base + r]>(args...[tail_base + r])...);
		}(::std::make_index_sequence<tail_len>{});
#else
		return all_pack_tiles16_cxx20(fn, ::std::forward<Args>(args)...);
#endif
	}
}

/// @brief 8-argument register-friendly tile partitioner built directly via C++26 pack indexing (or splitting 16 -> 2x8
///        in C++20/23), minimizing stack-passed parameter overhead on 6-8 GPR calling conventions (x86-64/AArch64/LA64/RV64).
template <typename Fn, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void for_each_pack_tile8(Fn &&fn, Args &&...args)
{
	if constexpr (sizeof...(Args) == 0u)
	{
		(void)fn;
	}
	else
	{
#if FAST_IO_HAS_CXX26_PACK_INDEXING
		constexpr ::std::size_t total{sizeof...(Args)};
		constexpr ::std::size_t full_tiles{(total - 1u) / 8u};
		if constexpr (full_tiles != 0u)
		{
			[&]<::std::size_t... k>(::std::index_sequence<k...>) constexpr {
				(fn(::std::false_type{},
					::std::forward<Args...[8u * k + 0u]>(args...[8u * k + 0u]),
					::std::forward<Args...[8u * k + 1u]>(args...[8u * k + 1u]),
					::std::forward<Args...[8u * k + 2u]>(args...[8u * k + 2u]),
					::std::forward<Args...[8u * k + 3u]>(args...[8u * k + 3u]),
					::std::forward<Args...[8u * k + 4u]>(args...[8u * k + 4u]),
					::std::forward<Args...[8u * k + 5u]>(args...[8u * k + 5u]),
					::std::forward<Args...[8u * k + 6u]>(args...[8u * k + 6u]),
					::std::forward<Args...[8u * k + 7u]>(args...[8u * k + 7u])),
				 ...);
			}(::std::make_index_sequence<full_tiles>{});
		}
		constexpr ::std::size_t tail_base{8u * full_tiles};
		constexpr ::std::size_t tail_len{total - tail_base};
		[&]<::std::size_t... r>(::std::index_sequence<r...>) constexpr {
			fn(::std::true_type{},
			   ::std::forward<Args...[tail_base + r]>(args...[tail_base + r])...);
		}(::std::make_index_sequence<tail_len>{});
#else
		for_each_pack_tile16(
			[&]<bool IsLast16, typename... T16>(::std::bool_constant<IsLast16>, T16 &&...t16) constexpr {
				if constexpr (sizeof...(T16) <= 8u)
				{
					fn(::std::bool_constant<IsLast16>{}, ::std::forward<T16>(t16)...);
				}
				else
				{
					[&]<typename B0, typename B1, typename B2, typename B3,
						typename B4, typename B5, typename B6, typename B7,
						typename... Tail8>(
						B0 &&b0, B1 &&b1, B2 &&b2, B3 &&b3,
						B4 &&b4, B5 &&b5, B6 &&b6, B7 &&b7, Tail8 &&...tail8) constexpr {
						fn(::std::false_type{},
						   ::std::forward<B0>(b0), ::std::forward<B1>(b1), ::std::forward<B2>(b2), ::std::forward<B3>(b3),
						   ::std::forward<B4>(b4), ::std::forward<B5>(b5), ::std::forward<B6>(b6), ::std::forward<B7>(b7));
						fn(::std::bool_constant<IsLast16>{}, ::std::forward<Tail8>(tail8)...);
					}(::std::forward<T16>(t16)...);
				}
			},
			::std::forward<Args>(args)...);
#endif
	}
}

} // namespace fast_io::details::pack_indexing
