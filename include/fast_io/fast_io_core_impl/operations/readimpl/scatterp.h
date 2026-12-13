#pragma once

/*
 * Positioned typed scatter-input synthesis (primitive operation sublayer).
 *
 * The algorithms combine an explicit byte position with typed destination
 * descriptor progress, using positioned scatter CPOs when available and
 * coherent byte/contiguous fallbacks otherwise. Offset units and partial state
 * remain explicit. The normalized observer is borrowed once and no target
 * parsing occurs here.
 */

namespace fast_io
{

namespace details
{

// A positional scatter loop advances an explicit offset while borrowing one observer. This separation is deliberate:
// offset arithmetic belongs to request state, whereas proxy construction belongs exclusively to the public boundary.
// Scalarization also preserves one call per descriptor, including `{nullptr,0}`. The shared input-range normalizer
// substitutes a stable writable anchor only for that null-empty representation; its equal endpoints prove zero
// progress, so the following descriptor receives the same positional origin while the scalar CPO remains observable.
template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr io_scatter_status_t scatter_pread_some_bytes_cold_impl(instmtype &insm, io_scatter_t const *pscatters,
																		::std::size_t n, ::fast_io::intfpos_t off,
																		::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void scatter_pread_all_bytes_cold_impl(instmtype &insm, io_scatter_t const *pscatters, ::std::size_t n,
														::fast_io::intfpos_t off,
														::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void
scatter_pread_all_cold_impl(instmtype &insm,
							basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters, ::std::size_t n,
							::fast_io::intfpos_t off,
							::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

/// @brief Reads typed scatter data through byte-positional primitives while preserving an exact byte origin.
/// @details The caller proves byte-pread capability and supplies a byte-valued origin. When that origin comes from byte
///          seek it need not be character-aligned. Each byte-pread result has the exact pointer type required by
///          subtraction, and its semantic progress contract keeps it within the submitted destination. A partial
///          character is completed before typed status escapes, proving that every reported element has a fully
///          initialized object representation and that retrying from the status cannot overlap or skip bytes. Noinline
///          confines the bounded descriptor workspace to this cold protocol bridge on aggressive inliners.
template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr io_scatter_status_t scatter_pread_some_typed_at_byte_offset_herb_impl(
	instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
	::std::size_t n, ::fast_io::intfpos_t byte_offset, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	if constexpr (sizeof(char_type) == 1u)
	{
		constexpr ::std::size_t capacity{::fast_io::details::scatter_read_byte_conversion_stack_capacity};
		::std::size_t const count{n < capacity ? n : capacity};
		::fast_io::io_scatter_t converted[capacity];
		::fast_io::details::scatter_read_materialize_byte_descriptors(converted, pscatters, count);
		return ::fast_io::details::scatter_pread_some_bytes_cold_impl(
			insm, converted, count, byte_offset, sdir);
	}
	::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, byte_offset, sdir);
	for (::std::size_t i{}; i != n; ++i)
	{
		auto [base_typed_const, length] = pscatters[i];
		char_type *const base_typed{const_cast<char_type *>(base_typed_const)};
		auto const range{
			::fast_io::details::scatter_to_input_scalar_range(
				base_typed, length)};
		::std::byte *const base{reinterpret_cast<::std::byte *>(range.first)};
		::std::byte *const end{reinterpret_cast<::std::byte *>(range.last)};
		::std::byte *read{
			::fast_io::details::pread_some_bytes_impl(insm, base, end, byte_offset, sdir)};
		::std::ptrdiff_t const byte_difference{
			::fast_io::details::input_pointer_distance(base, read)};
		byte_offset = ::fast_io::fposoffadd_nonegative(byte_offset, byte_difference);
		::std::size_t const partial_bytes{
			static_cast<::std::size_t>(byte_difference) % sizeof(char_type)};
		::std::size_t typed_progress{
			static_cast<::std::size_t>(byte_difference) / sizeof(char_type)};
		if (partial_bytes != 0u)
		{
			::std::size_t const remaining_bytes{sizeof(char_type) - partial_bytes};
			::fast_io::details::pread_all_bytes_impl(
				insm, read,
				::fast_io::details::input_pointer_advance(
					read, remaining_bytes),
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

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr void scatter_pread_all_typed_at_byte_offset_herb_impl(
	instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
	::std::size_t n, ::fast_io::intfpos_t byte_offset, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t capacity{::fast_io::details::scatter_read_byte_conversion_stack_capacity};
	::fast_io::io_scatter_t converted[capacity];
	if (n > capacity)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, byte_offset, sdir);
	}
	while (n != 0u)
	{
		::std::size_t const count{n < capacity ? n : capacity};
		::fast_io::details::scatter_read_materialize_byte_descriptors(converted, pscatters, count);
		::fast_io::details::scatter_pread_all_bytes_cold_impl(
			insm, converted, count, byte_offset, sdir);
		byte_offset = ::fast_io::fposoffadd_scatters(byte_offset, converted, {count, 0u});
		pscatters += count;
		n -= count;
	}
}

template <typename instmtype>
inline constexpr io_scatter_status_t scatter_pread_some_typed_at_byte_offset_seq_bridge_impl(
	instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
	::std::size_t n, ::fast_io::intfpos_t byte_offset, ::fast_io::seekdir sdir)
{
	return ::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		return scatter_pread_some_typed_at_byte_offset_herb_impl(
			insm, pscatters, n, byte_offset, sdir);
	});
}

template <typename instmtype>
inline constexpr void scatter_pread_all_typed_at_byte_offset_seq_bridge_impl(
	instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
	::std::size_t n, ::fast_io::intfpos_t byte_offset, ::fast_io::seekdir sdir)
{
	::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		scatter_pread_all_typed_at_byte_offset_herb_impl(
			insm, pscatters, n, byte_offset, sdir);
	});
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr io_scatter_status_t
scatter_pread_some_cold_impl(instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
							 ::std::size_t n, ::fast_io::intfpos_t off,
							 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	auto const scale_byte_off = [&]() FAST_IO_HERBCEPTIONS_THROWS -> ::fast_io::intfpos_t {
		return sizeof(char_type) == 1u ? off : ::fast_io::details::checked_positioned_scale_unit<char_type>(off);
	};
	if constexpr (sizeof(char_type) == 1u &&
				  (::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<instmtype> ||
				   ::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype>))
	{
		return ::fast_io::details::scatter_pread_some_typed_at_byte_offset_herb_impl(
			insm, pscatters, n, scale_byte_off(), sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype>)
	{
		::fast_io::details::scatter_pread_all_typed_at_byte_offset_herb_impl(
			insm, pscatters, n, scale_byte_off(), sdir);
		return {n, 0};
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_some_underflow_define<instmtype>)
	{
		if (n > 1u && sdir != ::fast_io::seekdir::beg)
		{
			::fast_io::intfpos_t base_bytes{};
			if ((sdir == ::fast_io::seekdir::cur && ::fast_io::details::try_query_nonmutating_cur_bytes<false>(insm, base_bytes)) ||
				(sdir == ::fast_io::seekdir::end && ::fast_io::details::try_query_nonmutating_end_bytes<false>(insm, base_bytes)))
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
			auto [basec, len] = pscatters[i];
			char_type *base{const_cast<char_type *>(basec)};
			auto const range{
				::fast_io::details::scatter_to_input_scalar_range(base, len)};
			char_type *it{::fast_io::details::pread_some_impl(
				insm, range.first, range.last, off, sdir)};
			if (it != range.last)
			{
				return {i, ::fast_io::details::input_pointer_range_size(
							   range.first, it)};
			}
			off = ::fast_io::fposoffadd_nonegative(off, len);
		}
		return {n, 0};
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_all_underflow_define<instmtype>)
	{
		::fast_io::details::scatter_pread_all_cold_impl(insm, pscatters, n, off, sdir);
		return {n, 0};
	}
	else if constexpr (::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<instmtype>)
	{
		return ::fast_io::details::scatter_pread_some_typed_at_byte_offset_herb_impl(
			insm, pscatters, n, scale_byte_off(), sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::preadable<instmtype>,
					  "positioned scatter input (scatter_pread_some) requires a non-cursor-mutating pread_*_define provider; seek+read fallback is forbidden");
		return {};
	}
}

template <typename instmtype>
inline constexpr io_scatter_status_t
scatter_pread_some_seq_bridge_impl(instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
								   ::std::size_t n, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	return ::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		return scatter_pread_some_cold_impl(insm, pscatters, n, off, sdir);
	});
}

template <typename instmtype>
inline constexpr io_scatter_status_t
scatter_pread_some_impl(instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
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
			return ::fast_io::details::scatter_pread_some_impl(unlocked, pscatters, n, off, sdir);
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
		return ::fast_io::details::scatter_pread_some_cold_impl(insm, pscatters, n, off, sdir);
	}
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void
scatter_pread_all_cold_impl(instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
							::std::size_t n, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	auto const scale_byte_off = [&]() FAST_IO_HERBCEPTIONS_THROWS -> ::fast_io::intfpos_t {
		return sizeof(char_type) == 1u ? off : ::fast_io::details::checked_positioned_scale_unit<char_type>(off);
	};
	if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype> ||
				  (sizeof(char_type) == 1u &&
				   ::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<instmtype>))
	{
		::fast_io::details::scatter_pread_all_typed_at_byte_offset_herb_impl(
			insm, pscatters, n, scale_byte_off(), sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_all_underflow_define<instmtype> ||
					   ::fast_io::operations::decay::defines::has_pread_some_underflow_define<instmtype>)
	{
		if (n > 1u && sdir != ::fast_io::seekdir::beg)
		{
			::fast_io::intfpos_t base_bytes{};
			if ((sdir == ::fast_io::seekdir::cur && ::fast_io::details::try_query_nonmutating_cur_bytes<false>(insm, base_bytes)) ||
				(sdir == ::fast_io::seekdir::end && ::fast_io::details::try_query_nonmutating_end_bytes<false>(insm, base_bytes)))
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
			auto [basec, len] = *i;
			auto *base{const_cast<typename instmtype::input_char_type *>(basec)};
			auto const range{
				::fast_io::details::scatter_to_input_scalar_range(base, len)};
			::fast_io::details::pread_all_impl(
				insm, range.first, range.last, off, sdir);
			off = ::fast_io::fposoffadd_nonegative(off, len);
		}
	}
	else if constexpr (::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<instmtype>)
	{
		::fast_io::details::scatter_pread_all_typed_at_byte_offset_herb_impl(
			insm, pscatters, n, scale_byte_off(), sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::preadable<instmtype>,
					  "positioned scatter input (scatter_pread_all) requires a non-cursor-mutating pread_*_define provider; seek+read fallback is forbidden");
	}
}

template <typename instmtype>
inline constexpr void
scatter_pread_all_seq_bridge_impl(instmtype &insm, basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
								  ::std::size_t n, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		scatter_pread_all_cold_impl(insm, pscatters, n, off, sdir);
	});
}

template <typename instmtype>
inline constexpr void scatter_pread_all_impl(instmtype &insm,
											 basic_io_scatter_t<typename instmtype::input_char_type> const *pscatters,
											 ::std::size_t n, ::fast_io::intfpos_t off,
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
			return ::fast_io::details::scatter_pread_all_impl(unlocked, pscatters, n, off, sdir);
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
		return ::fast_io::details::scatter_pread_all_cold_impl(insm, pscatters, n, off, sdir);
	}
}

} // namespace details

} // namespace fast_io
