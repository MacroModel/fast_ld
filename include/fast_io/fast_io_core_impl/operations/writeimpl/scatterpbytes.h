/*
 * Positioned byte-scatter output synthesis (primitive operation sublayer).
 *
 * This is the native-byte counterpart of `scatterp.h`. It executes some/all
 * positioned scatter requests, advances both byte offsets and descriptor
 * cursors, and falls back only through capability-equivalent primitive paths.
 * It consumes already-materialized bytes and is independent of print/concat.
 */

namespace fast_io
{

namespace details
{

/// @brief Executes one positioned byte-scatter `some` request through typed positional output with bounded stack storage.
template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr io_scatter_status_t scatter_pwrite_some_bytes_via_typed_cold_impl(
	outstmtype &outsm, ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
	::fast_io::intfpos_t offset, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename outstmtype::output_char_type;
	static_assert(sizeof(char_type) == 1u);
	constexpr ::std::size_t capacity{::fast_io::details::scatter_byte_conversion_stack_capacity};
	::std::size_t const count{n < capacity ? n : capacity};
	::fast_io::basic_io_scatter_t<char_type> converted[capacity];
	::fast_io::details::scatter_materialize_one_byte_typed_descriptors(converted, pscatters, count);
	return ::fast_io::details::scatter_pwrite_some_cold_impl(outsm, converted, count, offset, sdir);
}

/// @brief Completes positioned byte-scatter output through typed positional chunks while preserving one-byte coordinates.
template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr void scatter_pwrite_all_bytes_via_typed_cold_impl(
	outstmtype &outsm, ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
	::fast_io::intfpos_t offset, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename outstmtype::output_char_type;
	static_assert(sizeof(char_type) == 1u);
	constexpr ::std::size_t capacity{::fast_io::details::scatter_byte_conversion_stack_capacity};
	::fast_io::basic_io_scatter_t<char_type> converted[capacity];
	if (n > capacity)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<true>(outsm, offset, sdir);
	}
	while (n != 0u)
	{
		::std::size_t const count{n < capacity ? n : capacity};
		::fast_io::details::scatter_materialize_one_byte_typed_descriptors(converted, pscatters, count);
		::fast_io::details::scatter_pwrite_all_cold_impl(outsm, converted, count, offset, sdir);
		offset = ::fast_io::fposoffadd_scatters(offset, converted, {count, 0u});
		pscatters += count;
		n -= count;
	}
}

// Byte-scatter scalarization is a semantic decomposition, not permission to discard empty descriptors. The shared
// output-range normalizer supplies a stable anchor for `{nullptr,0}`, after which equality-safe progress mapping proves
// that the explicit byte offset is unchanged. Every nonempty descriptor retains its original address and array bounds.

template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr io_scatter_status_t
scatter_pwrite_some_bytes_cold_impl(outstmtype &outsm, io_scatter_t const *pscatters, ::std::size_t n, intfpos_t off,
									::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename outstmtype::output_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::has_scatter_pwrite_some_bytes_overflow_define<outstmtype>)
	{
		::std::size_t const count{
			::fast_io::details::scatter_write_maximum_count_clamp<char_type, outstmtype>(n)};
		if constexpr (::fast_io::operations::decay::defines::has_pwrite_some_bytes_overflow_define<outstmtype>)
		{
			constexpr ::std::size_t vec_coal{::fast_io::details::scatter_vectored_coalesce_bytes_of<outstmtype>()};
			if constexpr (vec_coal != 0u)
			{
				if (count == 1u)
				{
					auto const [baseb, len] = pscatters[0];
					if (len == 0u)
					{
						return {1u, 0u};
					}
					::std::byte const *base{reinterpret_cast<::std::byte const *>(baseb)};
					auto const *written{::fast_io::details::pwrite_some_bytes_impl(outsm, base, base + len, off, sdir)};
					::std::size_t const sz{static_cast<::std::size_t>(written - base)};
					return sz == len ? io_scatter_status_t{1u, 0u} : io_scatter_status_t{0u, sz};
				}
				::std::size_t total{};
				if (!::std::is_constant_evaluated() && count >= 2u &&
					::fast_io::details::scatter_try_sum_under_limit(pscatters, count, vec_coal, total))
				{
					if (total == 0u)
					{
						return {count, 0u};
					}
					alignas(64)::std::byte stack_buf[vec_coal];
					::fast_io::details::scatter_copy_nonempty_to_bytes(pscatters, count, stack_buf);
					auto const *written{
						::fast_io::details::pwrite_some_bytes_impl(outsm, stack_buf, stack_buf + total, off, sdir)};
					return ::fast_io::scatter_size_to_status(
						static_cast<::std::size_t>(written - stack_buf), pscatters, count);
				}
			}
		}
		return scatter_pwrite_some_bytes_overflow_define(outsm, pscatters, count, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pwrite_some_bytes_overflow_define<outstmtype>)
	{
		constexpr ::std::size_t run_coal{::fast_io::details::scatter_scalar_run_coalesce_bytes_of<outstmtype>()};
		if constexpr (run_coal != 0u)
		{
			if (!::std::is_constant_evaluated() && n >= 2u)
			{
				alignas(64)::std::byte stack_buf[run_coal];
				::std::size_t used{};
				::std::size_t coalesced_n{};
				for (; coalesced_n != n; ++coalesced_n)
				{
					auto const [baseb, len] = pscatters[coalesced_n];
					if (len > run_coal - used)
					{
						break;
					}
					if (len != 0u)
					{
						::fast_io::details::non_overlapped_copy_n(
							reinterpret_cast<::std::byte const *>(baseb), len, stack_buf + used);
						used += len;
					}
				}
				if (coalesced_n >= 2u)
				{
					if (used == 0u)
					{
						return {coalesced_n, 0u};
					}
					auto const *written{
						::fast_io::details::pwrite_some_bytes_impl(outsm, stack_buf, stack_buf + used, off, sdir)};
					return ::fast_io::scatter_size_to_status(
						static_cast<::std::size_t>(written - stack_buf), pscatters, coalesced_n);
				}
			}
		}
		if (n > 1u)
		{
			::fast_io::details::pin_positioned_offset_for_multistep<true>(outsm, off, sdir);
		}
		for (::std::size_t i{}; i != n; ++i)
		{
			auto [baseb, len] = pscatters[i];
			::std::byte const *base{reinterpret_cast<::std::byte const *>(baseb)};
			auto const range{::fast_io::details::scatter_to_scalar_range(base, len)};
			auto written{::fast_io::details::pwrite_some_bytes_impl(outsm, range.first, range.last, off, sdir)};
			::std::ptrdiff_t const dfsz{
				::fast_io::details::output_pointer_distance(
					range.first, written)};
			::std::size_t sz{static_cast<::std::size_t>(dfsz)};
			if (sz != len)
			{
				return {i, sz};
			}
			off = ::fast_io::fposoffadd_nonegative(off, dfsz);
		}
		return {n, 0};
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pwrite_all_bytes_overflow_define<
						   outstmtype> ||
					   ::fast_io::operations::decay::defines::has_pwrite_all_bytes_overflow_define<outstmtype>)
	{
		::fast_io::details::scatter_pwrite_all_bytes_cold_impl(outsm, pscatters, n, off, sdir);
		return {n, 0};
	}
	else if constexpr (sizeof(char_type) == 1 &&
					   ::fast_io::operations::decay::defines::has_any_of_pwrite_operations<outstmtype>)
	{
		return ::fast_io::details::scatter_pwrite_some_bytes_via_typed_cold_impl(outsm, pscatters, n, off, sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::bytes_pwritable<outstmtype>,
					  "positioned byte-scatter output (scatter_pwrite_some_bytes) requires a non-cursor-mutating pwrite_*_define provider; seek+write fallback is forbidden");
		return {};
	}
}

template <typename outstmtype>
inline constexpr io_scatter_status_t scatter_pwrite_some_bytes_seq_bridge_impl(
	outstmtype &outsm, io_scatter_t const *pscatters, ::std::size_t n, ::fast_io::intfpos_t off,
	::fast_io::seekdir sdir)
{
	return ::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		return scatter_pwrite_some_bytes_cold_impl(outsm, pscatters, n, off, sdir);
	});
}

template <typename outstmtype>
inline constexpr io_scatter_status_t scatter_pwrite_some_bytes_impl(outstmtype &outsm, io_scatter_t const *pscatters,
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
			return ::fast_io::details::scatter_pwrite_some_bytes_impl(unlocked, pscatters, n, off, sdir);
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
		return ::fast_io::details::scatter_pwrite_some_bytes_cold_impl(outsm, pscatters, n, off, sdir);
	}
}

template <typename outstmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void scatter_pwrite_all_bytes_cold_impl(outstmtype &outsm, io_scatter_t const *pscatters,
														 ::std::size_t n, ::fast_io::intfpos_t off,
														 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename outstmtype::output_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::has_pwrite_all_bytes_overflow_define<outstmtype> ||
				  ::fast_io::operations::decay::defines::has_pwrite_some_bytes_overflow_define<outstmtype>)
	{
		constexpr ::std::size_t vec_coal{::fast_io::details::scatter_vectored_coalesce_bytes_of<outstmtype>()};
		if constexpr (vec_coal != 0u)
		{
			if (n == 1u)
			{
				auto const [baseb, len] = pscatters[0];
				if (len != 0u)
				{
					::std::byte const *base{reinterpret_cast<::std::byte const *>(baseb)};
					::fast_io::details::pwrite_all_bytes_impl(outsm, base, base + len, off, sdir);
				}
				return;
			}
			::std::size_t total{};
			if (!::std::is_constant_evaluated() &&
				::fast_io::details::scatter_try_sum_under_limit(pscatters, n, vec_coal, total))
			{
				if (total != 0u)
				{
					alignas(64)::std::byte stack_buf[vec_coal];
					::fast_io::details::scatter_copy_nonempty_to_bytes(pscatters, n, stack_buf);
					::fast_io::details::pwrite_all_bytes_impl(outsm, stack_buf, stack_buf + total, off, sdir);
				}
				return;
			}
		}
	}
	if constexpr (::fast_io::operations::decay::defines::has_scatter_pwrite_all_bytes_overflow_define<outstmtype>)
	{
		constexpr ::std::size_t maximum{
			::fast_io::details::scatter_write_maximum_count_or_unlimited<char_type, outstmtype>()};
		if (maximum < n)
		{
			::fast_io::details::pin_positioned_offset_for_multistep<true>(outsm, off, sdir);
		}
		while (maximum < n)
		{
			scatter_pwrite_all_bytes_overflow_define(outsm, pscatters, maximum, off, sdir);
			off = ::fast_io::fposoffadd_scatters(off, pscatters, {maximum, 0u});
			pscatters += maximum;
			n -= maximum;
		}
		scatter_pwrite_all_bytes_overflow_define(outsm, pscatters, n, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pwrite_all_bytes_overflow_define<outstmtype>)
	{
		if (n > 1u)
		{
			::fast_io::details::pin_positioned_offset_for_multistep<true>(outsm, off, sdir);
		}
		for (auto i{pscatters}, e{pscatters + n}; i != e; ++i)
		{
			auto [basep, len] = *i;
			::std::byte const *base{reinterpret_cast<::std::byte const *>(basep)};
			auto const range{::fast_io::details::scatter_to_scalar_range(base, len)};
			::fast_io::details::pwrite_all_bytes_impl(outsm, range.first, range.last, off, sdir);
			off = ::fast_io::fposoffadd_nonegative(off, len);
		}
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pwrite_some_bytes_overflow_define<outstmtype>)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<true>(outsm, off, sdir);
		for (;;)
		{
			auto ret{::fast_io::details::scatter_pwrite_some_bytes_impl(outsm, pscatters, n, off, sdir)};
			::std::size_t retpos{ret.position};
			if (retpos == n)
			{
				return;
			}
			::std::size_t pisc{ret.position_in_scatter};
			off = ::fast_io::fposoffadd_scatters(off, pscatters, ret);
			if (pisc)
			{
				auto pi = pscatters[ret.position];
				::std::byte const *base{reinterpret_cast<::std::byte const *>(pi.base)};
				auto const range{
					::fast_io::details::scatter_to_scalar_range(base, pi.len)};
				::fast_io::details::pwrite_all_bytes_impl(
					outsm,
					::fast_io::details::output_pointer_advance(
						range.first, pisc),
					range.last, off, sdir);
				off = ::fast_io::fposoffadd_nonegative(off, pi.len - pisc);
				++retpos;
			}
			pscatters += retpos;
			n -= retpos;
		}
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pwrite_some_bytes_overflow_define<outstmtype>)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<true>(outsm, off, sdir);
		constexpr ::std::size_t run_coal{::fast_io::details::scatter_scalar_run_coalesce_bytes_of<outstmtype>()};
		if constexpr (run_coal != 0u)
		{
			if (!::std::is_constant_evaluated() && n >= 2u)
			{
				alignas(64)::std::byte stack_buf[run_coal];
				::std::size_t used{};
				for (auto i{pscatters}, e{pscatters + n}; i != e; ++i)
				{
					auto const [basep, len] = *i;
					if (len == 0u)
					{
						continue;
					}
					if (len > (run_coal >> 1u))
					{
						if (used != 0u)
						{
							::fast_io::details::pwrite_all_bytes_impl(outsm, stack_buf, stack_buf + used, off, sdir);
							off = ::fast_io::fposoffadd_nonegative(off, used);
							used = 0u;
						}
						::std::byte const *base{reinterpret_cast<::std::byte const *>(basep)};
						::fast_io::details::pwrite_all_bytes_impl(outsm, base, base + len, off, sdir);
						off = ::fast_io::fposoffadd_nonegative(off, len);
					}
					else
					{
						if (len > run_coal - used)
						{
							::fast_io::details::pwrite_all_bytes_impl(outsm, stack_buf, stack_buf + used, off, sdir);
							off = ::fast_io::fposoffadd_nonegative(off, used);
							used = 0u;
						}
						::fast_io::details::non_overlapped_copy_n(
							reinterpret_cast<::std::byte const *>(basep), len, stack_buf + used);
						used += len;
					}
				}
				if (used != 0u)
				{
					::fast_io::details::pwrite_all_bytes_impl(outsm, stack_buf, stack_buf + used, off, sdir);
				}
				return;
			}
		}
		for (auto i{pscatters}, e{pscatters + n}; i != e; ++i)
		{
			auto [basep, len] = *i;
			::std::byte const *base{reinterpret_cast<::std::byte const *>(basep)};
			auto const range{::fast_io::details::scatter_to_scalar_range(base, len)};
			::fast_io::details::pwrite_all_bytes_impl(outsm, range.first, range.last, off, sdir);
			off = ::fast_io::fposoffadd_nonegative(off, len);
		}
	}
	else if constexpr (sizeof(char_type) == 1 &&
					   ::fast_io::operations::decay::defines::has_any_of_pwrite_operations<outstmtype>)
	{
		::fast_io::details::scatter_pwrite_all_bytes_via_typed_cold_impl(outsm, pscatters, n, off, sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::bytes_pwritable<outstmtype>,
					  "positioned byte-scatter output (scatter_pwrite_all_bytes) requires a non-cursor-mutating pwrite_*_define provider; seek+write fallback is forbidden");
	}
}

template <typename outstmtype>
inline constexpr void scatter_pwrite_all_bytes_seq_bridge_impl(
	outstmtype &outsm, io_scatter_t const *pscatters, ::std::size_t n, ::fast_io::intfpos_t off,
	::fast_io::seekdir sdir)
{
	::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		scatter_pwrite_all_bytes_cold_impl(outsm, pscatters, n, off, sdir);
	});
}

template <typename outstmtype>
inline constexpr void scatter_pwrite_all_bytes_impl(outstmtype &outsm, io_scatter_t const *pscatters, ::std::size_t n,
													::fast_io::intfpos_t off,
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
			return ::fast_io::details::scatter_pwrite_all_bytes_impl(unlocked, pscatters, n, off, sdir);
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
		return ::fast_io::details::scatter_pwrite_all_bytes_cold_impl(outsm, pscatters, n, off, sdir);
	}
}

} // namespace details

} // namespace fast_io
