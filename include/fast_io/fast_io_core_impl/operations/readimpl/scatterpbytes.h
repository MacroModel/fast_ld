/*
 * Positioned byte-scatter input synthesis (primitive operation sublayer).
 *
 * This is the native-byte counterpart of `scatterp.h`. It executes some/all
 * positioned scatter reads, advances both byte offsets and descriptor cursors,
 * and falls back only through capability-equivalent primitive paths. It
 * provides bytes to callers without interpreting them as scan syntax.
 */

namespace fast_io
{

namespace details
{

/// @brief Executes one positioned byte-scatter `some` request through typed positional input with bounded stack storage.
template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr io_scatter_status_t scatter_pread_some_bytes_via_typed_cold_impl(
	instmtype &insm, ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
	::fast_io::intfpos_t offset, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	static_assert(sizeof(char_type) == 1u);
	constexpr ::std::size_t capacity{::fast_io::details::scatter_read_byte_conversion_stack_capacity};
	::std::size_t const count{n < capacity ? n : capacity};
	::fast_io::basic_io_scatter_t<char_type> converted[capacity];
	::fast_io::details::scatter_read_materialize_one_byte_typed_descriptors(converted, pscatters, count);
	return ::fast_io::details::scatter_pread_some_cold_impl(insm, converted, count, offset, sdir);
}

/// @brief Completes positioned byte-scatter input through typed positional chunks while preserving one-byte coordinates.
template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr void scatter_pread_all_bytes_via_typed_cold_impl(
	instmtype &insm, ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
	::fast_io::intfpos_t offset, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	static_assert(sizeof(char_type) == 1u);
	constexpr ::std::size_t capacity{::fast_io::details::scatter_read_byte_conversion_stack_capacity};
	::fast_io::basic_io_scatter_t<char_type> converted[capacity];
	if (n > capacity)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, offset, sdir);
	}
	while (n != 0u)
	{
		::std::size_t const count{n < capacity ? n : capacity};
		::fast_io::details::scatter_read_materialize_one_byte_typed_descriptors(converted, pscatters, count);
		::fast_io::details::scatter_pread_all_cold_impl(insm, converted, count, offset, sdir);
		offset = ::fast_io::fposoffadd_scatters(offset, converted, {count, 0u});
		pscatters += count;
		n -= count;
	}
}

// Byte-position and descriptor progress are local algorithm state. They must not trigger additional observer value
// transports; every fallback in this file consequently accepts the boundary-owned observer by reference.
// A scalar fallback must still visit every descriptor. The shared mutable byte-range normalizer maps `{nullptr,0}` to
// equal pointers at a stable anchor, making its zero cardinality and unchanged offset well-defined without suppressing
// the provider call; positive extents continue to require a writable array exactly as the native scatter protocol does.

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr io_scatter_status_t scatter_pread_some_bytes_cold_impl(instmtype &insm, io_scatter_t const *pscatters,
																		::std::size_t n, intfpos_t off,
																		::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<instmtype>)
	{
		::std::size_t const count{
			::fast_io::details::scatter_read_maximum_count_clamp<char_type, instmtype>(n)};
		return scatter_pread_some_bytes_underflow_define(insm, pscatters, count, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_some_bytes_underflow_define<instmtype>)
	{
		if (n > 1u)
		{
			::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, off, sdir);
		}
		for (::std::size_t i{}; i != n; ++i)
		{
			auto [baseb, len] = pscatters[i];
			::std::byte *base{reinterpret_cast<::std::byte *>(const_cast<void *>(baseb))};
			auto const range{
				::fast_io::details::scatter_to_input_scalar_range(base, len)};
			auto written{::fast_io::details::pread_some_bytes_impl(
				insm, range.first, range.last, off, sdir)};
			::std::ptrdiff_t const dfsz{
				::fast_io::details::input_pointer_distance(
					range.first, written)};
			::std::size_t const sz{static_cast<::std::size_t>(dfsz)};
			if (sz != len)
			{
				return {i, sz};
			}
			off = ::fast_io::fposoffadd_nonegative(off, dfsz);
		}
		return {n, 0};
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype> ||
					   ::fast_io::operations::decay::defines::has_pread_all_bytes_underflow_define<instmtype>)
	{
		::fast_io::details::scatter_pread_all_bytes_cold_impl(insm, pscatters, n, off, sdir);
		return {n, 0};
	}
	else if constexpr (sizeof(char_type) == 1 &&
					   ::fast_io::operations::decay::defines::has_any_of_pread_operations<instmtype>)
	{
		return ::fast_io::details::scatter_pread_some_bytes_via_typed_cold_impl(insm, pscatters, n, off, sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::bytes_preadable<instmtype>,
					  "positioned byte-scatter input (scatter_pread_some_bytes) requires a non-cursor-mutating pread_*_define provider; seek+read fallback is forbidden");
		return {};
	}
}

template <typename instmtype>
inline constexpr io_scatter_status_t scatter_pread_some_bytes_seq_bridge_impl(
	instmtype &insm, io_scatter_t const *pscatters, ::std::size_t n, ::fast_io::intfpos_t off,
	::fast_io::seekdir sdir)
{
	return ::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		return scatter_pread_some_bytes_cold_impl(insm, pscatters, n, off, sdir);
	});
}

template <typename instmtype>
inline constexpr io_scatter_status_t scatter_pread_some_bytes_impl(instmtype &insm, io_scatter_t const *pscatters,
																   ::std::size_t n, ::fast_io::intfpos_t off,
																   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if (n == 0u)
	{
		return {};
	}
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<instmtype>)
	{
		if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<instmtype>)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::input_stream_mutex_ref_decay(insm)};
			decltype(auto) unlocked = ::fast_io::operations::decay::input_stream_unlocked_ref_decay(insm);
			return ::fast_io::details::scatter_pread_some_bytes_impl(unlocked, pscatters, n, off, sdir);
		}
		else
		{
			static_assert(
				::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<instmtype>,
				"an input mutex marker requires a complete, character-preserving, type-progressing unlocked protocol");
		}
	}
	else
	{
		return ::fast_io::details::scatter_pread_some_bytes_cold_impl(insm, pscatters, n, off, sdir);
	}
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void scatter_pread_all_bytes_cold_impl(instmtype &insm, io_scatter_t const *pscatters, ::std::size_t n,
														::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype>)
	{
		constexpr ::std::size_t maximum{
			::fast_io::details::scatter_read_maximum_count_or_unlimited<char_type, instmtype>()};
		if (maximum < n)
		{
			::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, off, sdir);
		}
		while (maximum < n)
		{
			scatter_pread_all_bytes_underflow_define(insm, pscatters, maximum, off, sdir);
			off = ::fast_io::fposoffadd_scatters(off, pscatters, {maximum, 0u});
			pscatters += maximum;
			n -= maximum;
		}
		scatter_pread_all_bytes_underflow_define(insm, pscatters, n, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_all_bytes_underflow_define<instmtype>)
	{
		if (n > 1u)
		{
			::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, off, sdir);
		}
		for (auto i{pscatters}, e{pscatters + n}; i != e; ++i)
		{
			auto [basep, len] = *i;
			::std::byte *base{reinterpret_cast<::std::byte *>(const_cast<void *>(basep))};
			auto const range{
				::fast_io::details::scatter_to_input_scalar_range(base, len)};
			::fast_io::details::pread_all_bytes_impl(
				insm, range.first, range.last, off, sdir);
			off = ::fast_io::fposoffadd_nonegative(off, len);
		}
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<instmtype>)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, off, sdir);
		for (;;)
		{
			auto ret{::fast_io::details::scatter_pread_some_bytes_impl(insm, pscatters, n, off, sdir)};
			::std::size_t retpos{ret.position};
			if (retpos == n)
			{
				return;
			}
			::std::size_t pisc{ret.position_in_scatter};
			if (retpos == 0u && pisc == 0u)
			{
				::fast_io::details::raise_region_eof();
			}
			off = ::fast_io::fposoffadd_scatters(off, pscatters, ret);
			if (pisc)
			{
				auto pi = pscatters[ret.position];
				::std::byte *pibase{reinterpret_cast<::std::byte *>(const_cast<void *>(pi.base))};
				auto const range{
					::fast_io::details::scatter_to_input_scalar_range(
						pibase, pi.len)};
				::fast_io::details::pread_all_bytes_impl(
					insm,
					::fast_io::details::input_pointer_advance(
						range.first, pisc),
					range.last, off, sdir);
				off = ::fast_io::fposoffadd_nonegative(off, pi.len - pisc);
				++retpos;
			}
			pscatters += retpos;
			n -= retpos;
		}
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_some_bytes_underflow_define<instmtype>)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, off, sdir);
		for (auto i{pscatters}, e{pscatters + n}; i != e; ++i)
		{
			auto [basep, len] = *i;
			::std::byte *base{reinterpret_cast<::std::byte *>(const_cast<void *>(basep))};
			auto const range{
				::fast_io::details::scatter_to_input_scalar_range(base, len)};
			::fast_io::details::pread_all_bytes_impl(
				insm, range.first, range.last, off, sdir);
			off = ::fast_io::fposoffadd_nonegative(off, len);
		}
	}
	else if constexpr (sizeof(char_type) == 1 &&
					   ::fast_io::operations::decay::defines::has_any_of_pread_operations<instmtype>)
	{
		::fast_io::details::scatter_pread_all_bytes_via_typed_cold_impl(insm, pscatters, n, off, sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::bytes_preadable<instmtype>,
					  "positioned byte-scatter input (scatter_pread_all_bytes) requires a non-cursor-mutating pread_*_define provider; seek+read fallback is forbidden");
	}
}

template <typename instmtype>
inline constexpr void scatter_pread_all_bytes_seq_bridge_impl(
	instmtype &insm, io_scatter_t const *pscatters, ::std::size_t n, ::fast_io::intfpos_t off,
	::fast_io::seekdir sdir)
{
	::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		scatter_pread_all_bytes_cold_impl(insm, pscatters, n, off, sdir);
	});
}

template <typename instmtype>
inline constexpr void scatter_pread_all_bytes_impl(instmtype &insm, io_scatter_t const *pscatters, ::std::size_t n,
												   ::fast_io::intfpos_t off,
												   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if (n == 0u)
	{
		return;
	}
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<instmtype>)
	{
		if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<instmtype>)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::input_stream_mutex_ref_decay(insm)};
			decltype(auto) unlocked = ::fast_io::operations::decay::input_stream_unlocked_ref_decay(insm);
			return ::fast_io::details::scatter_pread_all_bytes_impl(unlocked, pscatters, n, off, sdir);
		}
		else
		{
			static_assert(
				::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<instmtype>,
				"an input mutex marker requires a complete, character-preserving, type-progressing unlocked protocol");
		}
	}
	else
	{
		return ::fast_io::details::scatter_pread_all_bytes_cold_impl(insm, pscatters, n, off, sdir);
	}
}

} // namespace details

} // namespace fast_io
