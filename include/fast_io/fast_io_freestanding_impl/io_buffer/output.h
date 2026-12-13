#pragma once

namespace fast_io
{

namespace details::io_buffer
{

template <::std::integral char_type, typename allocator_type, ::std::size_t buffersize>
inline constexpr void write_nullptr_case(basic_io_buffer_pointers<char_type> &__restrict pointers,
										 char_type const *first, char_type const *last)
{
	using typed_allocator_type = ::fast_io::typed_generic_allocator_adapter<allocator_type, char_type>;
	char_type *buffer_begin = typed_allocator_type::allocate(buffersize);
	char_type *buffer_curr = non_overlapped_copy(first, last, buffer_begin);
	pointers.buffer_begin = buffer_begin;
	pointers.buffer_curr = buffer_curr;
	pointers.buffer_end = buffer_begin + buffersize;
}

template <::std::integral char_type, typename optstmtype>
inline constexpr char_type const *write_some_typical_case(optstmtype &optstm,
														  basic_io_buffer_pointers<char_type> &__restrict pointers,
														  char_type const *first, char_type const *last)
{
	if constexpr (::fast_io::operations::decay::defines::has_any_of_write_or_seek_pwrite_bytes_operations<optstmtype>)
	{
		io_scatter_t const scatters[2]{
			{pointers.buffer_begin,
			 static_cast<::std::size_t>(reinterpret_cast<::std::byte const *>(pointers.buffer_curr) -
										reinterpret_cast<::std::byte const *>(pointers.buffer_begin))},
			{first, static_cast<::std::size_t>(reinterpret_cast<::std::byte const *>(last) -
											   reinterpret_cast<::std::byte const *>(first))}};
		auto [position, scpos]{::fast_io::operations::decay::scatter_write_some_bytes_decay_dispatch(optstm, scatters, 2)};
		if (position == 2)
		{
			pointers.buffer_curr = pointers.buffer_begin;
			return last;
		}
		else if (position == 1)
		{
			pointers.buffer_curr = pointers.buffer_begin;
			return first + scpos / sizeof(char_type);
		}
		else
		{
			scpos /= sizeof(char_type);
			pointers.buffer_curr =
				::fast_io::freestanding::copy_n(pointers.buffer_curr - scpos, scpos, pointers.buffer_begin);
			return first;
		}
	}
	else
	{
		basic_io_scatter_t<char_type> const scatters[2]{
			{pointers.buffer_begin, static_cast<::std::size_t>(pointers.buffer_curr - pointers.buffer_begin)},
			{first, static_cast<::std::size_t>(last - first)}};
		auto [position, scpos]{::fast_io::operations::decay::scatter_write_some_decay_dispatch(optstm, scatters, 2)};
		if (position == 2)
		{
			pointers.buffer_curr = pointers.buffer_begin;
			return last;
		}
		else if (position == 1)
		{
			pointers.buffer_curr = pointers.buffer_begin;
			return first + scpos;
		}
		else
		{
			pointers.buffer_curr =
				::fast_io::freestanding::copy_n(pointers.buffer_curr - scpos, scpos, pointers.buffer_begin);
			return first;
		}
	}
}

template <::std::integral char_type, typename optstmtype>
inline constexpr void write_all_typical_case(optstmtype &optstm,
											 basic_io_buffer_pointers<char_type> &__restrict pointers,
											 char_type const *first, char_type const *last)
{
	if constexpr (::fast_io::operations::decay::defines::has_any_of_write_bytes_operations<optstmtype>)
	{
		io_scatter_t const scatters[2]{
			{pointers.buffer_begin,
			 static_cast<::std::size_t>(reinterpret_cast<::std::byte const *>(pointers.buffer_curr) -
										reinterpret_cast<::std::byte const *>(pointers.buffer_begin))},
			{first, static_cast<::std::size_t>(reinterpret_cast<::std::byte const *>(last) -
											   reinterpret_cast<::std::byte const *>(first))}};
		::fast_io::operations::decay::scatter_write_all_bytes_decay_dispatch(optstm, scatters, 2);
	}
	else
	{
		basic_io_scatter_t<char_type> const scatters[2]{
			{pointers.buffer_begin, static_cast<::std::size_t>(pointers.buffer_curr - pointers.buffer_begin)},
			{first, static_cast<::std::size_t>(last - first)}};
		::fast_io::operations::decay::scatter_write_all_decay_dispatch(optstm, scatters, 2);
	}
	pointers.buffer_curr = pointers.buffer_begin;
}

template <::std::integral char_type, typename allocator_type, ::std::size_t buffer_size, typename optstmtype>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr char_type const *write_some_overflow_impl(optstmtype &optstm,
														   basic_io_buffer_pointers<char_type> &pointers,
														   char_type const *first, char_type const *last)
{
	::std::size_t const diff{static_cast<::std::size_t>(last - first)};
	if (pointers.buffer_begin == nullptr)
	{
		if (diff < buffer_size)
		{
			write_nullptr_case<char_type, allocator_type, buffer_size>(pointers, first, last);
			return last;
		}
		else
		{
			return ::fast_io::operations::decay::write_some_decay_dispatch(optstm, first, last);
		}
	}
	return write_some_typical_case<char_type>(optstm, pointers, first, last);
}

template <::std::integral char_type, typename optstmtype>
inline constexpr void write_all_nullptr_case(optstmtype &optstm, basic_io_buffer_pointers<char_type> &__restrict pointers,
											 char_type const *first, char_type const *last)
{
	if constexpr (::fast_io::operations::decay::defines::has_any_of_write_bytes_operations<optstmtype>)
	{
		io_scatter_t const scatters[2]{
			{reinterpret_cast<::std::byte const *>(pointers.buffer_begin ? pointers.buffer_begin : first),
			 static_cast<::std::size_t>(pointers.buffer_begin
											? (reinterpret_cast<::std::byte const *>(pointers.buffer_curr) -
											   reinterpret_cast<::std::byte const *>(pointers.buffer_begin))
											: 0u)},
			{reinterpret_cast<::std::byte const *>(first),
			 static_cast<::std::size_t>(reinterpret_cast<::std::byte const *>(last) -
										reinterpret_cast<::std::byte const *>(first))}};
		::fast_io::operations::decay::scatter_write_all_bytes_decay_dispatch(optstm, scatters, 2);
	}
	else
	{
		basic_io_scatter_t<char_type> const scatters[2]{
			{(pointers.buffer_begin ? pointers.buffer_begin : first),
			 static_cast<::std::size_t>(pointers.buffer_begin ? (pointers.buffer_curr - pointers.buffer_begin) : 0u)},
			{first, static_cast<::std::size_t>(last - first)}};
		::fast_io::operations::decay::scatter_write_all_decay_dispatch(optstm, scatters, 2);
	}
	pointers.buffer_curr = pointers.buffer_begin;
}

template <::std::integral char_type, typename allocator_type, ::std::size_t buffer_size, typename optstmtype>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr void write_all_overflow_impl(optstmtype &optstm, basic_io_buffer_pointers<char_type> &pointers,
											  char_type const *first, char_type const *last)
{
	::std::size_t const diff{static_cast<::std::size_t>(last - first)};
	if (pointers.buffer_begin == nullptr)
	{
		if (diff < buffer_size)
		{
			write_nullptr_case<char_type, allocator_type, buffer_size>(pointers, first, last);
		}
		else
		{
			::fast_io::operations::decay::write_all_decay_dispatch(optstm, first, last);
		}
		return;
	}
	write_all_typical_case<char_type>(optstm, pointers, first, last);
}

template <::std::integral char_type, typename optstmtype>
inline constexpr void output_stream_buffer_flush_impl(optstmtype &optstm, basic_io_buffer_pointers<char_type> &pointers)
{
	if (pointers.buffer_begin == pointers.buffer_curr)
	{
		return;
	}
	::fast_io::operations::decay::write_all_decay_dispatch(optstm, pointers.buffer_begin, pointers.buffer_curr);
	pointers.buffer_curr = pointers.buffer_begin;
}

template <::std::integral char_type, typename allocator_type, ::std::size_t buffer_size, typename optstmtype>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr void obuffer_minimum_size_flush_prepare_impl(optstmtype &optstm,
															  basic_io_buffer_pointers<char_type> &pointers)
{
	if (pointers.buffer_begin == pointers.buffer_curr)
	{
		if (pointers.buffer_begin == nullptr)
		{
			using typed_allocator_type = ::fast_io::typed_generic_allocator_adapter<allocator_type, char_type>;
			pointers.buffer_end =
				((pointers.buffer_curr = pointers.buffer_begin = typed_allocator_type::allocate(buffer_size)) +
				 buffer_size);
		}
	}
	else
	{
		::fast_io::operations::decay::write_all_decay_dispatch(optstm, pointers.buffer_begin, pointers.buffer_curr);
		pointers.buffer_curr = pointers.buffer_begin;
	}
}

} // namespace details::io_buffer

template <typename io_buffer_type>
inline constexpr typename io_buffer_type::output_char_type const *
write_some_overflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
						   typename io_buffer_type::output_char_type const *first,
						   typename io_buffer_type::output_char_type const *last)
{
	// Buffer overflow is one synchronous operation. Normalize the wrapped handle once, then let the flush/growth graph
	// borrow that exact result; repeated by-value helpers used to copy an observer at every fallback edge.
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	return ::fast_io::details::io_buffer::write_some_overflow_impl<typename io_buffer_type::output_char_type,
																   typename io_buffer_type::traits_type::allocator_type,
																   io_buffer_type::traits_type::output_buffer_size>(
		outref, iobref.iobptr->output_buffer, first, last);
}

template <typename io_buffer_type>
inline constexpr void write_all_overflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
												typename io_buffer_type::output_char_type const *first,
												typename io_buffer_type::output_char_type const *last)
{
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	return ::fast_io::details::io_buffer::write_all_overflow_impl<typename io_buffer_type::output_char_type,
																  typename io_buffer_type::traits_type::allocator_type,
																  io_buffer_type::traits_type::output_buffer_size>(
		outref, iobref.iobptr->output_buffer, first, last);
}


namespace details::io_buffer
{

template <typename io_buffer_type>
inline constexpr void io_buffer_flush_dirty_output_before_positioned_io(
	basic_io_buffer_ref<io_buffer_type> iobref) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr ((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out)
	{
		if (iobref.iobptr->output_buffer.buffer_begin != iobref.iobptr->output_buffer.buffer_curr)
		{
			decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
			::fast_io::details::io_buffer::output_stream_buffer_flush_impl<typename io_buffer_type::output_char_type>(
				outref, iobref.iobptr->output_buffer);
		}
	}
}

template <typename io_buffer_type>
[[nodiscard]] inline constexpr ::fast_io::intfpos_t
io_buffer_adjust_positioned_cur_byte_offset(basic_io_buffer_ref<io_buffer_type> iobref,
											::fast_io::intfpos_t off,
											::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr ((io_buffer_type::traits_type::mode & buffer_mode::in) == buffer_mode::in)
	{
		if (sdir == ::fast_io::seekdir::cur)
		{
			auto const rem_elems{iobref.iobptr->input_buffer.buffer_end - iobref.iobptr->input_buffer.buffer_curr};
			if (rem_elems != 0)
			{
				auto const rem_bytes{
					::fast_io::details::checked_positioned_scale_unit<typename io_buffer_type::input_char_type>(
						rem_elems)};
				off = ::fast_io::details::checked_positioned_sub_relative_delta(off, rem_bytes);
			}
		}
	}
	return off;
}

template <typename target_char_type, typename io_buffer_type>
[[nodiscard]] inline constexpr ::fast_io::intfpos_t
io_buffer_adjust_positioned_cur_elem_offset(basic_io_buffer_ref<io_buffer_type> iobref,
											::fast_io::intfpos_t off,
											::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	if constexpr ((io_buffer_type::traits_type::mode & buffer_mode::in) == buffer_mode::in)
	{
		if (sdir == ::fast_io::seekdir::cur)
		{
			auto const rem_elems{iobref.iobptr->input_buffer.buffer_end - iobref.iobptr->input_buffer.buffer_curr};
			if (rem_elems != 0)
			{
				if constexpr (sizeof(typename io_buffer_type::input_char_type) == sizeof(target_char_type))
				{
					off = ::fast_io::details::checked_positioned_sub_relative_delta(
						off, static_cast<::fast_io::intfpos_t>(rem_elems));
				}
				else
				{
					auto const rem_bytes{
						::fast_io::details::checked_positioned_scale_unit<typename io_buffer_type::input_char_type>(
							rem_elems)};
					constexpr ::fast_io::intfpos_t unit_sz{static_cast<::fast_io::intfpos_t>(sizeof(target_char_type))};
					if ((rem_bytes % unit_sz) != 0)
					{
						::fast_io::details::raise_region_invalid();
					}
					off = ::fast_io::details::checked_positioned_sub_relative_delta(off, rem_bytes / unit_sz);
				}
			}
		}
	}
	return off;
}

} // namespace details::io_buffer

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::pwritable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr typename io_buffer_type::output_char_type const *
pwrite_some_overflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
							typename io_buffer_type::output_char_type const *first,
							typename io_buffer_type::output_char_type const *last,
							::fast_io::intfpos_t off,
							::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_elem_offset<
		typename io_buffer_type::output_char_type>(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	return ::fast_io::operations::decay::pwrite_some_decay_dispatch(outref, first, last, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::pwritable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr void pwrite_all_overflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
												 typename io_buffer_type::output_char_type const *first,
												 typename io_buffer_type::output_char_type const *last,
												 ::fast_io::intfpos_t off,
												 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_elem_offset<
		typename io_buffer_type::output_char_type>(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	::fast_io::operations::decay::pwrite_all_decay_dispatch(outref, first, last, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::bytes_pwritable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr ::std::byte const *
pwrite_some_bytes_overflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
								  ::std::byte const *first,
								  ::std::byte const *last,
								  ::fast_io::intfpos_t off,
								  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	return ::fast_io::operations::decay::pwrite_some_bytes_decay_dispatch(outref, first, last, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::bytes_pwritable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr void pwrite_all_bytes_overflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
													   ::std::byte const *first,
													   ::std::byte const *last,
													   ::fast_io::intfpos_t off,
													   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	::fast_io::operations::decay::pwrite_all_bytes_decay_dispatch(outref, first, last, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::bytes_pwritable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr ::fast_io::io_scatter_status_t
scatter_pwrite_some_bytes_overflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
										  ::fast_io::io_scatter_t const *pscatters,
										  ::std::size_t n,
										  ::fast_io::intfpos_t off,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	return ::fast_io::operations::decay::scatter_pwrite_some_bytes_decay_dispatch(outref, pscatters, n, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::bytes_pwritable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr void scatter_pwrite_all_bytes_overflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
															   ::fast_io::io_scatter_t const *pscatters,
															   ::std::size_t n,
															   ::fast_io::intfpos_t off,
															   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	::fast_io::operations::decay::scatter_pwrite_all_bytes_decay_dispatch(outref, pscatters, n, off, sdir);
}

template <typename io_buffer_type>
inline constexpr void output_stream_buffer_flush_define(basic_io_buffer_ref<io_buffer_type> iobref)
{
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	::fast_io::details::io_buffer::output_stream_buffer_flush_impl<typename io_buffer_type::output_char_type>(
		outref, iobref.iobptr->output_buffer);
}

template <typename io_buffer_type>
inline constexpr auto obuffer_begin(basic_io_buffer_ref<io_buffer_type> iobref) noexcept
{
	return iobref.iobptr->output_buffer.buffer_begin;
}

template <typename io_buffer_type>
inline constexpr auto obuffer_curr(basic_io_buffer_ref<io_buffer_type> iobref) noexcept
{
	return iobref.iobptr->output_buffer.buffer_curr;
}

template <typename io_buffer_type>
inline constexpr auto obuffer_end(basic_io_buffer_ref<io_buffer_type> iobref) noexcept
{
	return iobref.iobptr->output_buffer.buffer_end;
}

template <typename io_buffer_type>
inline constexpr void obuffer_set_curr(basic_io_buffer_ref<io_buffer_type> iobref,
									   typename basic_io_buffer_ref<io_buffer_type>::output_char_type *ptr) noexcept
{
	iobref.iobptr->output_buffer.buffer_curr = ptr;
}

/** @brief Returns a writable range only when all requested code units are already resident. */
template <typename Buffer>
inline constexpr auto output_stream_try_reserve_define(basic_io_buffer_ref<Buffer> ref, ::std::size_t count) noexcept
	-> typename Buffer::output_char_type *
{
	auto *p{obuffer_curr(ref)};
	return p && static_cast<::std::size_t>(obuffer_end(ref) - p) >= count ? p : nullptr;
}

/** @brief Publishes the used prefix after formatting into an immediately reserved area. */
template <typename Buffer>
inline constexpr void output_stream_commit_reserved_define(basic_io_buffer_ref<Buffer> ref, typename Buffer::output_char_type *last) noexcept
{
	obuffer_set_curr(ref, last);
}

/** @brief Commits a staged record into the current put area when no allocation, flush or device call is needed. */
template <typename Buffer>
inline constexpr bool output_stream_try_write_define(basic_io_buffer_ref<Buffer> out,
													 typename Buffer::output_char_type const *first, typename Buffer::output_char_type const *last) noexcept
{
	if (first == last)
	{
		return true;
	}
	auto *current{obuffer_curr(out)};
	if (current == nullptr || obuffer_end(out) - current < last - first)
	{
		return false;
	}
	obuffer_set_curr(out, ::fast_io::details::non_overlapped_copy(first, last, current));
	return true;
}

template <::std::integral char_type, typename io_buffer_type>
	requires(::std::same_as<char_type, typename basic_io_buffer_ref<io_buffer_type>::output_char_type>)
inline constexpr ::std::true_type print_compiler_constant_obuffer_materialization_safe(
	::fast_io::io_reserve_type_t<char_type, basic_io_buffer_ref<io_buffer_type>>) noexcept
{
	// basic_io_buffer_ref exposes one stable put area and cursor publication is a plain pointer assignment. Limit this
	// promise to compiler-constant materialization so unrelated deferred-commit strategies remain independently gated.
	return {};
}

/// @brief Authorizes one capacity-proven non-throwing bounded run in the owned output buffer.
/// @details `basic_io_buffer_ref` keeps its allocation and cursors stable until overflow or flush. Neither operation is
///          reachable after a full-run capacity proof, and the admitted formatter chain is separately non-throwing;
///          therefore publishing the final cursor is observationally equivalent to intermediate publications. This
///          narrow marker does not authorize general scatter folding or a capacity-miss write.
template <::std::integral char_type, typename io_buffer_type>
	requires(::std::same_as<char_type, typename basic_io_buffer_ref<io_buffer_type>::output_char_type>)
inline constexpr ::std::true_type print_single_pass_bounded_obuffer_materialization_safe(
	::fast_io::io_reserve_type_t<char_type, basic_io_buffer_ref<io_buffer_type>>) noexcept
{
	return {};
}

template <::std::integral char_type, typename io_buffer_type>
	requires(::std::same_as<char_type, typename basic_io_buffer_ref<io_buffer_type>::output_char_type>)
inline constexpr ::std::true_type obuffer_address_distance_safe_define(
	::fast_io::io_reserve_type_t<char_type, basic_io_buffer_ref<io_buffer_type>>) noexcept
{
	// The lazy state is exactly {nullptr,nullptr,nullptr}; every initialized state is one ordered allocation window.
	return {};
}

/// @brief Exposes the exact owning buffer only to the static-reserve staging strategy.
/// @details Formatting a signed full-width decimal into a stable local buffer is materially faster on AArch64 than
///          advancing the conversion directly through a large streaming put area. Returning the owner lets the final
///          short write retain the ordinary buffered write graph and its allocation/flush policy. The core dispatcher
///          admits this CPO only for that measured scalar/architecture combination; other reserve outputs continue to
///          use direct put-area materialization.
template <typename io_buffer_type>
inline constexpr io_buffer_type &print_static_reserve_staging_output_define(
	basic_io_buffer_ref<io_buffer_type> iobref) noexcept
{
	return *iobref.iobptr;
}

template <::std::integral char_type, typename io_buffer_type>
	requires(::std::same_as<char_type, typename basic_io_buffer_ref<io_buffer_type>::output_char_type>)
inline constexpr ::std::size_t
	obuffer_minimum_size_define(::fast_io::io_reserve_type_t<char_type, basic_io_buffer_ref<io_buffer_type>>)
{
	return io_buffer_type::traits_type::output_buffer_size;
}

template <typename io_buffer_type>
inline constexpr void obuffer_minimum_size_flush_prepare_define(basic_io_buffer_ref<io_buffer_type> iobref)
{
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	::fast_io::details::io_buffer::obuffer_minimum_size_flush_prepare_impl<
		typename io_buffer_type::output_char_type, typename io_buffer_type::traits_type::allocator_type,
		io_buffer_type::traits_type::output_buffer_size>(
		outref, iobref.iobptr->output_buffer);
}

/// @brief Publishes a pending buffered prefix and restores the owned output window for one bounded-run retry.
/// @details The caller invokes this only after a read-only whole-run preflight misses the current tail and proves the
///          same bound fits the full buffer. The ordinary flush-prepare operation preserves the pending prefix before
///          resetting the cursors; a second preflight may then materialize the complete record once. This is a narrow
///          retry CPO and does not authorize refresh after partial formatting or an unbounded source operation. Its
///          exception contract is exactly the existing flush contract: if publishing the old prefix fails, the
///          exception propagates before the new record is formatted or its cursor is committed. Core neither retries
///          that failed publication nor starts a second write, so the sink retains its established partial-write state.
template <typename io_buffer_type>
inline constexpr void print_single_pass_bounded_put_area_refresh(
	basic_io_buffer_ref<io_buffer_type> iobref)
{
	obuffer_minimum_size_flush_prepare_define(iobref);
}

namespace details::io_buffer
{

template <typename io_buffer_type>
using io_buffer_inner_out_obs_t = ::std::remove_cvref_t<
	decltype(::fast_io::operations::output_stream_ref(::std::declval<typename io_buffer_type::handle_type &>()))>;

} // namespace details::io_buffer

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::tx::durable_sync_device<::fast_io::details::io_buffer::io_buffer_inner_out_obs_t<io_buffer_type>>)
inline constexpr void device_sync_define(basic_io_buffer_ref<io_buffer_type> iobref,
										 ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	device_sync_define(outref, dm);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::tx::range_durable_device<::fast_io::details::io_buffer::io_buffer_inner_out_obs_t<io_buffer_type>>)
inline constexpr void device_sync_range_define(basic_io_buffer_ref<io_buffer_type> iobref,
											   ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
											   ::std::size_t bytes,
											   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	device_sync_range_define(outref, off, sdir, bytes, dm);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 requires(::fast_io::details::io_buffer::io_buffer_inner_out_obs_t<io_buffer_type> const &cu) {
				 { atomic_write_granularity_define(cu) } noexcept -> ::std::same_as<::fast_io::tx::atomic_write_granularity>;
			 })
[[nodiscard]] inline constexpr ::fast_io::tx::atomic_write_granularity
atomic_write_granularity_define(basic_io_buffer_ref<io_buffer_type> iobref) noexcept
{
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	return atomic_write_granularity_define(outref);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::tx::atomic_positioned_output_device<
				 ::fast_io::details::io_buffer::io_buffer_inner_out_obs_t<io_buffer_type>>)
inline constexpr void atomic_pwrite_all_bytes_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	atomic_pwrite_all_bytes_define(outref, first, last, off, sdir, dm);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::tx::vectored_atomic_positioned_output_device<
				 ::fast_io::details::io_buffer::io_buffer_inner_out_obs_t<io_buffer_type>>)
inline constexpr void scatter_atomic_pwrite_all_bytes_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	scatter_atomic_pwrite_all_bytes_define(outref, scs, n, off, sdir, dm);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::tx::fused_durable_positioned_output_device<
				 ::fast_io::details::io_buffer::io_buffer_inner_out_obs_t<io_buffer_type>>)
inline constexpr void durable_pwrite_all_bytes_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	durable_pwrite_all_bytes_define(outref, first, last, off, sdir, dm);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::out) == buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::tx::vectored_fused_durable_positioned_output_device<
				 ::fast_io::details::io_buffer::io_buffer_inner_out_obs_t<io_buffer_type>>)
inline constexpr void durable_scatter_pwrite_all_bytes_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	durable_scatter_pwrite_all_bytes_define(outref, scs, n, off, sdir, dm);
}

} // namespace fast_io
