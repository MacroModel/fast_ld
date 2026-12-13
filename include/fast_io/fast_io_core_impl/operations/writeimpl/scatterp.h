#pragma once

/*
 * Positioned typed scatter-output synthesis (primitive operation sublayer).
 *
 * The algorithms here combine an explicit byte position with typed scatter
 * descriptor progress, using positioned scatter CPOs when available and
 * coherent byte/contiguous fallbacks otherwise. Offset units and partial
 * descriptor state remain explicit. The normalized observer is borrowed once;
 * no formatting or destination selection occurs here.
 */

namespace fast_io
{

namespace details
{

// Positioned scalarization preserves descriptor order and one CPO call per descriptor. In particular, a null-empty
// descriptor contributes zero to the explicit offset but is represented by the shared stable typed anchor before a
// scalar provider sees it. This is representation normalization only: nonempty ranges and named empty bases retain
// their original provenance, and the status/offset recurrence is unchanged.

template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr io_scatter_status_t scatter_pwrite_some_bytes_cold_impl(outstmtype &outsm,
																		 io_scatter_t const *pscatters, ::std::size_t n,
																		 ::fast_io::intfpos_t off,
																		 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void scatter_pwrite_all_bytes_cold_impl(outstmtype &outsm, io_scatter_t const *pscatters,
														 ::std::size_t n, ::fast_io::intfpos_t off,
														 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void
scatter_pwrite_all_cold_impl(outstmtype &outsm,
							 basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
							 ::std::size_t n, ::fast_io::intfpos_t off,
							 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

/// @brief Emits typed scatter data through byte-positional primitives without changing the byte origin's unit.
/// @details The caller proves a byte-pwrite primitive and supplies an already-byte-valued origin. A byte-seek consumer
///          may provide an origin which is not divisible by the character width, so converting it to a character index
///          and back is not semantics-preserving. Every scalar
///          result is constrained by the pwrite concept to be a pointer and by the primitive semantic contract to lie
///          in the submitted range. Completing a partial character before returning keeps the public status in typed
///          elements and prevents a later retry from splitting one object representation. The noinline boundary keeps
///          the bounded one-byte descriptor workspace out of hot seek-synthesis callers on compilers that inline cold
///          functions aggressively.
template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr io_scatter_status_t scatter_pwrite_some_typed_at_byte_offset_herb_impl(
	outstmtype &outsm, basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
	::std::size_t n, ::fast_io::intfpos_t byte_offset, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename outstmtype::output_char_type;
	if constexpr (sizeof(char_type) == 1u)
	{
		constexpr ::std::size_t capacity{::fast_io::details::scatter_byte_conversion_stack_capacity};
		::std::size_t const count{n < capacity ? n : capacity};
		::fast_io::io_scatter_t converted[capacity];
		::fast_io::details::scatter_materialize_byte_descriptors(converted, pscatters, count);
		return ::fast_io::details::scatter_pwrite_some_bytes_cold_impl(
			outsm, converted, count, byte_offset, sdir);
	}
	::fast_io::details::pin_positioned_offset_for_multistep<true>(outsm, byte_offset, sdir);
	for (::std::size_t i{}; i != n; ++i)
	{
		auto [base_typed, length] = pscatters[i];
		auto const range{::fast_io::details::scatter_to_scalar_range(base_typed, length)};
		::std::byte const *const base{reinterpret_cast<::std::byte const *>(range.first)};
		::std::byte const *const end{reinterpret_cast<::std::byte const *>(range.last)};
		::std::byte const *written{
			::fast_io::details::pwrite_some_bytes_impl(outsm, base, end, byte_offset, sdir)};
		::std::ptrdiff_t const byte_difference{
			::fast_io::details::output_pointer_distance(base, written)};
		byte_offset = ::fast_io::fposoffadd_nonegative(byte_offset, byte_difference);
		::std::size_t const partial_bytes{
			static_cast<::std::size_t>(byte_difference) % sizeof(char_type)};
		::std::size_t typed_progress{
			static_cast<::std::size_t>(byte_difference) / sizeof(char_type)};
		if (partial_bytes != 0u)
		{
			::std::size_t const remaining_bytes{sizeof(char_type) - partial_bytes};
			::fast_io::details::pwrite_all_bytes_impl(
				outsm, written,
				::fast_io::details::output_pointer_advance(
					written, remaining_bytes),
				byte_offset, sdir);
			byte_offset = ::fast_io::fposoffadd_nonegative(byte_offset, remaining_bytes);
			++typed_progress;
		}
		if (typed_progress != length)
		{
			return {i, typed_progress};
		}
	}
	return {n, 0u};
}

template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr void scatter_pwrite_all_typed_at_byte_offset_herb_impl(
	outstmtype &outsm, basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
	::std::size_t n, ::fast_io::intfpos_t byte_offset, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t capacity{::fast_io::details::scatter_byte_conversion_stack_capacity};
	::fast_io::io_scatter_t converted[capacity];
	if (n > capacity)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<true>(outsm, byte_offset, sdir);
	}
	while (n != 0u)
	{
		::std::size_t const count{n < capacity ? n : capacity};
		::fast_io::details::scatter_materialize_byte_descriptors(converted, pscatters, count);
		::fast_io::details::scatter_pwrite_all_bytes_cold_impl(
			outsm, converted, count, byte_offset, sdir);
		byte_offset = ::fast_io::fposoffadd_scatters(byte_offset, converted, {count, 0u});
		pscatters += count;
		n -= count;
	}
}

template <typename outstmtype>
inline constexpr io_scatter_status_t scatter_pwrite_some_typed_at_byte_offset_seq_bridge_impl(
	outstmtype &outsm, basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
	::std::size_t n, ::fast_io::intfpos_t byte_offset, ::fast_io::seekdir sdir)
{
	return ::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		return scatter_pwrite_some_typed_at_byte_offset_herb_impl(
			outsm, pscatters, n, byte_offset, sdir);
	});
}

template <typename outstmtype>
inline constexpr void scatter_pwrite_all_typed_at_byte_offset_seq_bridge_impl(
	outstmtype &outsm, basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
	::std::size_t n, ::fast_io::intfpos_t byte_offset, ::fast_io::seekdir sdir)
{
	::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		scatter_pwrite_all_typed_at_byte_offset_herb_impl(
			outsm, pscatters, n, byte_offset, sdir);
	});
}

template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr io_scatter_status_t
scatter_pwrite_some_cold_impl(outstmtype &outsm,
							  basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
							  ::std::size_t n, ::fast_io::intfpos_t off,
							  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename outstmtype::output_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	auto const scale_byte_off = [&]() FAST_IO_HERBCEPTIONS_THROWS -> ::fast_io::intfpos_t {
		return sizeof(char_type) == 1u ? off : ::fast_io::details::checked_positioned_scale_unit<char_type>(off);
	};
	if constexpr (sizeof(char_type) == 1u &&
				  (::fast_io::operations::decay::defines::has_scatter_pwrite_some_bytes_overflow_define<outstmtype> ||
				   ::fast_io::operations::decay::defines::has_scatter_pwrite_all_bytes_overflow_define<outstmtype>))
	{
		return ::fast_io::details::scatter_pwrite_some_typed_at_byte_offset_herb_impl(
			outsm, pscatters, n, scale_byte_off(), sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pwrite_all_bytes_overflow_define<outstmtype>)
	{
		::fast_io::details::scatter_pwrite_all_typed_at_byte_offset_herb_impl(
			outsm, pscatters, n, scale_byte_off(), sdir);
		return {n, 0};
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pwrite_some_overflow_define<outstmtype>)
	{
		if (n > 1u && sdir != ::fast_io::seekdir::beg)
		{
			::fast_io::intfpos_t base_bytes{};
			if ((sdir == ::fast_io::seekdir::cur && ::fast_io::details::try_query_nonmutating_cur_bytes<true>(outsm, base_bytes)) ||
				(sdir == ::fast_io::seekdir::end && ::fast_io::details::try_query_nonmutating_end_bytes<true>(outsm, base_bytes)))
			{
				::fast_io::intfpos_t const abs_bytes{::fast_io::details::checked_positioned_add_delta(
					base_bytes, ::fast_io::details::checked_positioned_scale_unit<char_type>(off))};
				if constexpr (sizeof(char_type) != 1u)
				{
					if ((static_cast<::fast_io::uintfpos_t>(abs_bytes) % sizeof(char_type)) != 0u) [[unlikely]]
					{
						::fast_io::details::raise_region_invalid();
					}
					off = static_cast<::fast_io::intfpos_t>(static_cast<::fast_io::uintfpos_t>(abs_bytes) / sizeof(char_type));
				}
				else
				{
					off = abs_bytes;
				}
				sdir = ::fast_io::seekdir::beg;
			}
		}
		for (::std::size_t i{}; i != n; ++i)
		{
			auto [base, len] = pscatters[i];
			auto const range{::fast_io::details::scatter_to_scalar_range(base, len)};
			auto written{::fast_io::details::pwrite_some_impl(outsm, range.first, range.last, off, sdir)};
			::std::size_t const sz{
				::fast_io::details::output_pointer_range_size(
					range.first, written)};
			if (sz != len)
			{
				return {i, sz};
			}
			off = ::fast_io::fposoffadd_nonegative(off, len);
		}
		return {n, 0};
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pwrite_all_overflow_define<outstmtype>)
	{
		::fast_io::details::scatter_pwrite_all_cold_impl(outsm, pscatters, n, off, sdir);
		return {n, 0};
	}
	else if constexpr (::fast_io::operations::decay::defines::has_any_of_pwrite_bytes_operations<outstmtype>)
	{
		return ::fast_io::details::scatter_pwrite_some_typed_at_byte_offset_herb_impl(
			outsm, pscatters, n, scale_byte_off(), sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::pwritable<outstmtype>,
					  "positioned scatter output (scatter_pwrite_some) requires a non-cursor-mutating pwrite_*_define provider; seek+write fallback is forbidden");
		return {};
	}
}

template <typename outstmtype>
inline constexpr io_scatter_status_t
scatter_pwrite_some_seq_bridge_impl(outstmtype &outsm,
									basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
									::std::size_t n, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	return ::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		return scatter_pwrite_some_cold_impl(outsm, pscatters, n, off, sdir);
	});
}

template <typename outstmtype>
inline constexpr io_scatter_status_t
scatter_pwrite_some_impl(outstmtype &outsm, basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
						 ::std::size_t n, ::fast_io::intfpos_t off,
						 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if (n == 0u)
	{
		return {};
	}
	if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_mutex_ref_define<outstmtype>)
	{
		if constexpr (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<outstmtype>)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::output_stream_mutex_ref_decay(outsm)};
			decltype(auto) unlocked = ::fast_io::operations::decay::output_stream_unlocked_ref_decay(outsm);
			return ::fast_io::details::scatter_pwrite_some_impl(unlocked, pscatters, n, off, sdir);
		}
		else
		{
			static_assert(
				::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<outstmtype>,
				"an output mutex marker requires a complete, character-preserving, type-progressing unlocked protocol");
		}
	}
	else
	{
		if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_buffer_flush_define<outstmtype>)
		{
			::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(outsm);
		}
		return ::fast_io::details::scatter_pwrite_some_cold_impl(outsm, pscatters, n, off, sdir);
	}
}

template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void
scatter_pwrite_all_cold_impl(outstmtype &outsm,
							 basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
							 ::std::size_t n, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename outstmtype::output_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	auto const scale_byte_off = [&]() FAST_IO_HERBCEPTIONS_THROWS -> ::fast_io::intfpos_t {
		return sizeof(char_type) == 1u ? off : ::fast_io::details::checked_positioned_scale_unit<char_type>(off);
	};
	if constexpr (::fast_io::operations::decay::defines::has_scatter_pwrite_all_bytes_overflow_define<outstmtype> ||
				  (sizeof(char_type) == 1u &&
				   ::fast_io::operations::decay::defines::has_scatter_pwrite_some_bytes_overflow_define<outstmtype>))
	{
		::fast_io::details::scatter_pwrite_all_typed_at_byte_offset_herb_impl(
			outsm, pscatters, n, scale_byte_off(), sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pwrite_all_overflow_define<outstmtype> ||
					   ::fast_io::operations::decay::defines::has_pwrite_some_overflow_define<outstmtype>)
	{
		if (n > 1u && sdir != ::fast_io::seekdir::beg)
		{
			::fast_io::intfpos_t base_bytes{};
			if ((sdir == ::fast_io::seekdir::cur && ::fast_io::details::try_query_nonmutating_cur_bytes<true>(outsm, base_bytes)) ||
				(sdir == ::fast_io::seekdir::end && ::fast_io::details::try_query_nonmutating_end_bytes<true>(outsm, base_bytes)))
			{
				::fast_io::intfpos_t const abs_bytes{::fast_io::details::checked_positioned_add_delta(
					base_bytes, ::fast_io::details::checked_positioned_scale_unit<char_type>(off))};
				if constexpr (sizeof(char_type) != 1u)
				{
					if ((static_cast<::fast_io::uintfpos_t>(abs_bytes) % sizeof(char_type)) != 0u) [[unlikely]]
					{
						::fast_io::details::raise_region_invalid();
					}
					off = static_cast<::fast_io::intfpos_t>(static_cast<::fast_io::uintfpos_t>(abs_bytes) / sizeof(char_type));
				}
				else
				{
					off = abs_bytes;
				}
				sdir = ::fast_io::seekdir::beg;
			}
		}
		for (auto i{pscatters}, e{pscatters + n}; i != e; ++i)
		{
			auto [base, len] = *i;
			auto const range{::fast_io::details::scatter_to_scalar_range(base, len)};
			::fast_io::details::pwrite_all_impl(outsm, range.first, range.last, off, sdir);
			off = ::fast_io::fposoffadd_nonegative(off, len);
		}
	}
	else if constexpr (::fast_io::operations::decay::defines::has_any_of_pwrite_bytes_operations<outstmtype>)
	{
		::fast_io::details::scatter_pwrite_all_typed_at_byte_offset_herb_impl(
			outsm, pscatters, n, scale_byte_off(), sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::pwritable<outstmtype>,
					  "positioned scatter output (scatter_pwrite_all) requires a non-cursor-mutating pwrite_*_define provider; seek+write fallback is forbidden");
	}
}

template <typename outstmtype>
inline constexpr void
scatter_pwrite_all_seq_bridge_impl(outstmtype &outsm,
								   basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
								   ::std::size_t n, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		scatter_pwrite_all_cold_impl(outsm, pscatters, n, off, sdir);
	});
}

template <typename outstmtype>
inline constexpr void
scatter_pwrite_all_impl(outstmtype &outsm, basic_io_scatter_t<typename outstmtype::output_char_type> const *pscatters,
						::std::size_t n, ::fast_io::intfpos_t off,
						::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if (n == 0u)
	{
		return;
	}
	if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_mutex_ref_define<outstmtype>)
	{
		if constexpr (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<outstmtype>)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::output_stream_mutex_ref_decay(outsm)};
			decltype(auto) unlocked = ::fast_io::operations::decay::output_stream_unlocked_ref_decay(outsm);
			return ::fast_io::details::scatter_pwrite_all_impl(unlocked, pscatters, n, off, sdir);
		}
		else
		{
			static_assert(
				::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<outstmtype>,
				"an output mutex marker requires a complete, character-preserving, type-progressing unlocked protocol");
		}
	}
	else
	{
		if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_buffer_flush_define<outstmtype>)
		{
			::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(outsm);
		}
		return ::fast_io::details::scatter_pwrite_all_cold_impl(outsm, pscatters, n, off, sdir);
	}
}

} // namespace details

} // namespace fast_io
