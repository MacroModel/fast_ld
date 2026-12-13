#pragma once

/*
 * Positioned scalar input synthesis (primitive operation sublayer).
 *
 * This file derives typed and byte `pread_some`/`pread_all` operations from
 * positioned provider CPOs or valid seek-plus-sequential fallbacks, advancing
 * offsets with checked progress semantics. The same normalized observer is
 * borrowed for all attempts. Scanner selection and public scan reporting are
 * above this layer.
 */

namespace fast_io
{
namespace details
{

// Positional fallbacks borrow the same normalized observer as scalar reads. Offset advancement changes only the
// request coordinate; it is not a reason to reconstruct the device proxy. Keeping `insm` by reference also proves
// that a multi-attempt `pread_all` loop observes one proxy state and one synchronization domain throughout.
//
// An equal endpoint pair is the formal proof of an empty destination and may be represented by two null pointers.
// Empty scalar calls still cross the mutex/dispatch/CPO boundary because a provider may observe that request and its
// explicit offset. Consequently this layer never short-circuits solely on equality: it uses the shared input pointer
// helpers to map cardinality and returned-prefix progress without evaluating null subtraction or `nullptr + 0`.

/**
 * @brief Recognizes a copy-substitutable observer with a prvalue-callable scalar byte-pread leaf.
 * @details The ABI refinement includes the explicit ADL proof that observer
 *          copies denote the same external stream state. The expression test
 *          independently excludes providers whose semantics require a mutable
 *          observer identity. Neither object layout nor size can admit this
 *          path on its own.
 */
template <typename instmtype>
concept abi_value_direct_pread_some_bytes =
	::fast_io::operations::defines::abi_value_input_stream_ref_result<instmtype &> &&
	requires(instmtype &insm, ::std::byte *ptr, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
		{
			pread_some_bytes_underflow_define(instmtype{insm}, ptr, ptr, off, sdir)
		} -> ::std::same_as<::std::byte *>;
	};

template <typename instmtype>
	requires ::fast_io::details::abi_value_direct_pread_some_bytes<instmtype>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::byte *
pread_some_bytes_abi_value_direct_impl(
	instmtype insm, ::std::byte *first, ::std::byte *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	return pread_some_bytes_underflow_define(
		instmtype{insm}, first, last, off, sdir);
}

template <typename instmtype>
	requires ::fast_io::details::abi_value_direct_pread_some_bytes<instmtype>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
pread_all_bytes_abi_value_direct_impl(
	instmtype insm, ::std::byte *first, ::std::byte *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, off, sdir);
	for (;;)
	{
		auto next{pread_some_bytes_underflow_define(
			instmtype{insm}, first, last, off, sdir)};
		if (next == last)
		{
			return;
		}
		if (next == first)
		{
			::fast_io::details::raise_region_eof();
		}
		off = ::fast_io::fposoffadd_nonegative(
			off, ::fast_io::details::input_pointer_distance(first, next));
		first = next;
	}
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr ::std::byte *pread_some_bytes_cold_impl(instmtype &insm, ::std::byte *first, ::std::byte *last,
														 ::fast_io::intfpos_t off,
														 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void pread_all_bytes_cold_impl(instmtype &insm, ::std::byte *first, ::std::byte *last,
												::fast_io::intfpos_t off,
												::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr typename instmtype::input_char_type *
pread_some_cold_impl(instmtype &insm, typename instmtype::input_char_type *first,
					 typename instmtype::input_char_type *last, ::fast_io::intfpos_t off,
					 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::has_pread_some_underflow_define<instmtype>)
	{
		return pread_some_underflow_define(insm, first, last, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_all_underflow_define<instmtype>)
	{
		pread_all_underflow_define(insm, first, last, off, sdir);
		return last;
	}
	else if constexpr (::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<instmtype>)
	{
		if constexpr (sizeof(typename instmtype::input_char_type) == 1)
		{
			using char_type_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
				[[__gnu__::__may_alias__]]
#endif
				= char_type *;
			::std::byte *firstptr{reinterpret_cast<::std::byte *>(first)};
			::std::byte *ptr{pread_some_bytes_cold_impl(insm, firstptr, reinterpret_cast<::std::byte *>(last), off, sdir)};
			return reinterpret_cast<char_type_ptr>(ptr);
		}
		else
		{
			::fast_io::intfpos_t byte_off{::fast_io::details::checked_positioned_scale_unit<char_type>(off)};
			::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, byte_off, sdir);
			::std::byte *firstptr{reinterpret_cast<::std::byte *>(first)};
			::std::byte *ptr{
				pread_some_bytes_cold_impl(insm, firstptr, reinterpret_cast<::std::byte *>(last), byte_off, sdir)};
			::std::ptrdiff_t ptdf{
				::fast_io::details::input_pointer_distance(firstptr, ptr)};
			::std::size_t diff{static_cast<::std::size_t>(ptdf)};
			::std::size_t v{diff / sizeof(char_type)};
			::std::size_t const partial{diff % sizeof(char_type)};
			if (partial != 0)
			{
				byte_off = ::fast_io::fposoffadd_nonegative(byte_off, ptdf);
				pread_all_bytes_cold_impl(
					insm, ptr,
					::fast_io::details::input_pointer_advance(
						ptr, sizeof(char_type) - partial),
					byte_off, sdir);
				++v;
			}
			return ::fast_io::details::input_pointer_advance(first, v);
		}
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::preadable<instmtype>,
					  "positioned input (pread) requires a non-cursor-mutating pread_*_define provider; seek+read fallback is forbidden");
		return first;
	}
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr ::std::byte *pread_some_bytes_cold_impl(instmtype &insm, ::std::byte *first, ::std::byte *last,
														 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::has_pread_some_bytes_underflow_define<instmtype>)
	{
		return pread_some_bytes_underflow_define(insm, first, last, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<instmtype>)
	{
		::std::size_t const len{
			::fast_io::details::input_pointer_range_size(first, last)};
		io_scatter_t sc{first, len};
		auto const progress{::fast_io::scatter_status_one_size(
			scatter_pread_some_bytes_underflow_define(
				insm, __builtin_addressof(sc), 1, off, sdir),
			len)};
		return ::fast_io::details::input_pointer_advance(first, progress);
	}
	else if constexpr (sizeof(char_type) == 1 &&
					   (::fast_io::operations::decay::defines::has_pread_some_underflow_define<instmtype>))
	{
		using char_type_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
			[[__gnu__::__may_alias__]]
#endif
			= char_type *;
		auto const result{pread_some_underflow_define(
			insm, reinterpret_cast<char_type_ptr>(first), reinterpret_cast<char_type_ptr>(last), off, sdir)};
		return reinterpret_cast<::std::byte *>(result);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_all_bytes_underflow_define<instmtype>)
	{
		pread_all_bytes_underflow_define(insm, first, last, off, sdir);
		return last;
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype>)
	{
		io_scatter_t sc{
			first, ::fast_io::details::input_pointer_range_size(first, last)};
		scatter_pread_all_bytes_underflow_define(insm, __builtin_addressof(sc), 1, off, sdir);
		return last;
	}
	else if constexpr (sizeof(char_type) == 1 &&
					   ::fast_io::operations::decay::defines::has_pread_all_underflow_define<instmtype>)
	{
		using char_type_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
			[[__gnu__::__may_alias__]]
#endif
			= char_type *;
		pread_all_underflow_define(insm, reinterpret_cast<char_type_ptr>(first), reinterpret_cast<char_type_ptr>(last),
								   off, sdir);
		return last;
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::bytes_preadable<instmtype>,
					  "positioned byte input (pread_bytes) requires a non-cursor-mutating pread_*_define provider; seek+read fallback is forbidden");
		return first;
	}
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void pread_all_cold_impl(instmtype &insm, typename instmtype::input_char_type *first,
										  typename instmtype::input_char_type *last, ::fast_io::intfpos_t off,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::has_pread_all_underflow_define<instmtype>)
	{
		pread_all_underflow_define(insm, first, last, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_some_underflow_define<instmtype>)
	{
		if (sdir != ::fast_io::seekdir::beg)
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
		for (;;)
		{
			auto nit{pread_some_underflow_define(insm, first, last, off, sdir)};
			off = ::fast_io::fposoffadd_nonegative(
				off, ::fast_io::details::input_pointer_distance(first, nit));
			if (nit == last)
			{
				return;
			}
			if (nit == first)
			{
				::fast_io::details::raise_region_eof();
			}
			first = nit;
		}
	}
	else if constexpr (::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<instmtype>)
	{
		::fast_io::intfpos_t const byte_off{
			sizeof(char_type) == 1u ? off : ::fast_io::details::checked_positioned_scale_unit<char_type>(off)};
		pread_all_bytes_cold_impl(insm, reinterpret_cast<::std::byte *>(first), reinterpret_cast<::std::byte *>(last),
								  byte_off, sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::preadable<instmtype>,
					  "positioned input (pread_all) requires a non-cursor-mutating pread_*_define provider; seek+read fallback is forbidden");
	}
}

template <typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void pread_all_bytes_cold_impl(instmtype &insm, ::std::byte *first, ::std::byte *last,
												::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using char_type = typename instmtype::input_char_type;
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr (::fast_io::operations::decay::defines::has_pread_all_bytes_underflow_define<instmtype>)
	{
		pread_all_bytes_underflow_define(insm, first, last, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype>)
	{
		io_scatter_t sc{
			first, ::fast_io::details::input_pointer_range_size(first, last)};
		scatter_pread_all_bytes_underflow_define(insm, __builtin_addressof(sc), 1, off, sdir);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_pread_some_bytes_underflow_define<instmtype>)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, off, sdir);
		while (first != last)
		{
			auto nit{pread_some_bytes_underflow_define(insm, first, last, off, sdir)};
			if (nit == last)
			{
				return;
			}
			if (nit == first)
			{
				::fast_io::details::raise_region_eof();
			}
			off = ::fast_io::fposoffadd_nonegative(
				off, ::fast_io::details::input_pointer_distance(first, nit));
			first = nit;
		}
	}
	else if constexpr (::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<instmtype>)
	{
		::fast_io::details::pin_positioned_offset_for_multistep<false>(insm, off, sdir);
		for (;;)
		{
			::std::size_t const len{
				::fast_io::details::input_pointer_range_size(first, last)};
			io_scatter_t sc{first, len};
			::std::size_t sz{::fast_io::scatter_status_one_size(
				scatter_pread_some_bytes_underflow_define(insm, __builtin_addressof(sc), 1, off, sdir), len)};
			auto nit{
				::fast_io::details::input_pointer_advance(first, sz)};
			if (nit == last)
			{
				return;
			}
			if (nit == first)
			{
				::fast_io::details::raise_region_eof();
			}
			off = ::fast_io::fposoffadd_nonegative(off, sz);
			first = nit;
		}
	}
	else if constexpr (sizeof(char_type) == 1 &&
					   ::fast_io::operations::decay::defines::has_any_of_pread_operations<instmtype>)
	{
		using char_type_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
			[[__gnu__::__may_alias__]]
#endif
			= char_type *;
		char_type_ptr firstcptr{reinterpret_cast<char_type_ptr>(first)};
		char_type_ptr lastcptr{reinterpret_cast<char_type_ptr>(last)};
		::fast_io::details::pread_all_cold_impl(insm, firstcptr, lastcptr, off, sdir);
	}
	else
	{
		static_assert(::fast_io::operations::decay::defines::bytes_preadable<instmtype>,
					  "positioned byte input (pread_all_bytes) requires a non-cursor-mutating pread_*_define provider; seek+read fallback is forbidden");
	}
}

template <typename instmtype>
inline constexpr typename instmtype::input_char_type *
pread_some_seq_bridge_impl(instmtype &insm, typename instmtype::input_char_type *first,
						   typename instmtype::input_char_type *last, ::fast_io::intfpos_t off,
						   ::fast_io::seekdir sdir)
{
	return ::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		return pread_some_cold_impl(insm, first, last, off, sdir);
	});
}

template <typename instmtype>
inline constexpr ::std::byte *pread_some_bytes_seq_bridge_impl(instmtype &insm, ::std::byte *first, ::std::byte *last,
															   ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	return ::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		return pread_some_bytes_cold_impl(insm, first, last, off, sdir);
	});
}

template <typename instmtype>
inline constexpr void pread_all_seq_bridge_impl(instmtype &insm, typename instmtype::input_char_type *first,
												typename instmtype::input_char_type *last, ::fast_io::intfpos_t off,
												::fast_io::seekdir sdir)
{
	::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		pread_all_cold_impl(insm, first, last, off, sdir);
	});
}

template <typename instmtype>
inline constexpr void pread_all_bytes_seq_bridge_impl(instmtype &insm, ::std::byte *first, ::std::byte *last,
													  ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	::fast_io::details::bridge_herb_to_sequential_stream([&]() FAST_IO_HERBCEPTIONS_THROWS {
		pread_all_bytes_cold_impl(insm, first, last, off, sdir);
	});
}

template <typename instmtype>
inline constexpr typename instmtype::input_char_type *
pread_some_impl(instmtype &insm, typename instmtype::input_char_type *first, typename instmtype::input_char_type *last,
				::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<instmtype>)
	{
		if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<instmtype>)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::input_stream_mutex_ref_decay(insm)};
			decltype(auto) unlocked = ::fast_io::operations::decay::input_stream_unlocked_ref_decay(insm);
			return ::fast_io::details::pread_some_impl(unlocked, first, last, off, sdir);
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
		if constexpr (
			!::fast_io::operations::decay::defines::has_any_of_pread_operations<instmtype> &&
			sizeof(typename instmtype::input_char_type) == 1u &&
			::fast_io::details::abi_value_direct_pread_some_bytes<instmtype>)
		{
			auto first_bytes{reinterpret_cast<::std::byte *>(first)};
			auto result{::fast_io::details::pread_some_bytes_abi_value_direct_impl(
				insm, first_bytes, reinterpret_cast<::std::byte *>(last), off, sdir)};
			return ::fast_io::details::input_pointer_advance(
				first, static_cast<::std::size_t>(
						   ::fast_io::details::input_pointer_distance(
							   first_bytes, result)));
		}
		return ::fast_io::details::pread_some_cold_impl(insm, first, last, off, sdir);
	}
}

template <typename instmtype>
inline constexpr void pread_all_impl(instmtype &insm, typename instmtype::input_char_type *first,
									 typename instmtype::input_char_type *last, ::fast_io::intfpos_t off,
									 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<instmtype>)
	{
		if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<instmtype>)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::input_stream_mutex_ref_decay(insm)};
			decltype(auto) unlocked = ::fast_io::operations::decay::input_stream_unlocked_ref_decay(insm);
			return ::fast_io::details::pread_all_impl(unlocked, first, last, off, sdir);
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
		if constexpr (
			!::fast_io::operations::decay::defines::has_any_of_pread_operations<instmtype> &&
			sizeof(typename instmtype::input_char_type) == 1u &&
			!::fast_io::operations::decay::defines::has_pread_all_bytes_underflow_define<instmtype> &&
			!::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype> &&
			::fast_io::details::abi_value_direct_pread_some_bytes<instmtype>)
		{
			return ::fast_io::details::pread_all_bytes_abi_value_direct_impl(
				insm, reinterpret_cast<::std::byte *>(first),
				reinterpret_cast<::std::byte *>(last), off, sdir);
		}
		::fast_io::details::pread_all_cold_impl(insm, first, last, off, sdir);
	}
}

template <typename instmtype>
inline constexpr ::std::byte *pread_some_bytes_impl(instmtype &insm, ::std::byte *first, ::std::byte *last,
													::fast_io::intfpos_t off,
													::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<instmtype>)
	{
		if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<instmtype>)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::input_stream_mutex_ref_decay(insm)};
			decltype(auto) unlocked = ::fast_io::operations::decay::input_stream_unlocked_ref_decay(insm);
			return ::fast_io::details::pread_some_bytes_impl(unlocked, first, last, off, sdir);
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
		if constexpr (::fast_io::details::abi_value_direct_pread_some_bytes<instmtype>)
		{
			return ::fast_io::details::pread_some_bytes_abi_value_direct_impl(
				insm, first, last, off, sdir);
		}
		return ::fast_io::details::pread_some_bytes_cold_impl(insm, first, last, off, sdir);
	}
}

template <typename instmtype>
inline constexpr void pread_all_bytes_impl(instmtype &insm, ::std::byte *first, ::std::byte *last,
										   ::fast_io::intfpos_t off,
										   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<instmtype>)
	{
		if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<instmtype>)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::input_stream_mutex_ref_decay(insm)};
			decltype(auto) unlocked = ::fast_io::operations::decay::input_stream_unlocked_ref_decay(insm);
			return ::fast_io::details::pread_all_bytes_impl(unlocked, first, last, off, sdir);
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
		if constexpr (::fast_io::operations::decay::defines::has_pread_all_bytes_underflow_define<instmtype>)
		{
			::fast_io::details::validate_positioned_request_coord(off, sdir);
			pread_all_bytes_underflow_define(insm, first, last, off, sdir);
			return;
		}
		if constexpr (
			!::fast_io::operations::decay::defines::has_pread_all_bytes_underflow_define<instmtype> &&
			!::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<instmtype> &&
			::fast_io::details::abi_value_direct_pread_some_bytes<instmtype>)
		{
			return ::fast_io::details::pread_all_bytes_abi_value_direct_impl(
				insm, first, last, off, sdir);
		}
		::fast_io::details::pread_all_bytes_cold_impl(insm, first, last, off, sdir);
	}
}

} // namespace details

} // namespace fast_io
