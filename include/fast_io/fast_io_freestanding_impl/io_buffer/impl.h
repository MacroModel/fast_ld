#pragma once

#include "mode.h"
#include "io_buffer.h"
#include "io_buffer_ref.h"
#include "output.h"
#include "input.h"
#include "destroy.h"

namespace fast_io
{

namespace details
{

template <typename io_buffer_type>
struct nonmutating_stream_offset_traits<::fast_io::basic_io_buffer_ref<io_buffer_type>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline constexpr bool
	try_query_cur_bytes(::fast_io::basic_io_buffer_ref<io_buffer_type> iobref,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		constexpr auto mode{io_buffer_type::traits_type::mode};
		::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
		if constexpr ((mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in)
		{
			decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
			if (!::fast_io::details::try_query_nonmutating_cur_bytes<false>(inref, out))
			{
				return false;
			}
			auto const rem_elems{iobref.iobptr->input_buffer.buffer_end - iobref.iobptr->input_buffer.buffer_curr};
			if (rem_elems != 0)
			{
				::fast_io::intfpos_t const rem_bytes{
					::fast_io::details::checked_positioned_scale_unit<typename io_buffer_type::input_char_type>(
						rem_elems)};
				out = ::fast_io::details::checked_positioned_add_delta(out, -rem_bytes);
			}
			return true;
		}
		else
		{
			decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
			return ::fast_io::details::try_query_nonmutating_cur_bytes<true>(outref, out);
		}
	}

	[[nodiscard]] static inline constexpr bool
	try_query_end_bytes(::fast_io::basic_io_buffer_ref<io_buffer_type> iobref,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		constexpr auto mode{io_buffer_type::traits_type::mode};
		::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
		if constexpr ((mode & ::fast_io::buffer_mode::out) == ::fast_io::buffer_mode::out)
		{
			decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
			return ::fast_io::details::try_query_nonmutating_end_bytes<true>(outref, out);
		}
		else
		{
			decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
			return ::fast_io::details::try_query_nonmutating_end_bytes<false>(inref, out);
		}
	}
};

} // namespace details

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in &&
			 (io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::out) == ::fast_io::buffer_mode::out)
inline constexpr void io_stream_buffer_flush_define(basic_io_buffer_ref<io_buffer_type> iobref)
{
	output_stream_buffer_flush_define(iobref);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in &&
			 ::fast_io::operations::defines::has_input_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 (::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<
				  ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					  ::std::declval<typename io_buffer_type::handle_type &>()))>> ||
			  ::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<
				  ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					  ::std::declval<typename io_buffer_type::handle_type &>()))>>))
inline constexpr ::fast_io::intfpos_t input_stream_seek_bytes_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	if constexpr ((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::out) == ::fast_io::buffer_mode::out)
	{
		if (iobref.iobptr->output_buffer.buffer_begin != iobref.iobptr->output_buffer.buffer_curr)
		{
			output_stream_buffer_flush_define(iobref);
		}
	}
	iobref.iobptr->input_buffer.buffer_curr = iobref.iobptr->input_buffer.buffer_end;
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	using inref_t = ::std::remove_cvref_t<decltype(inref)>;
	if constexpr (::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<inref_t>)
	{
		return ::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(inref, off, sdir);
	}
	else
	{
		return ::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(inref, off, sdir);
	}
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in &&
			 ::fast_io::operations::defines::has_input_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 (::fast_io::operations::decay::defines::input_stream_seek_dispatchable<
				  ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					  ::std::declval<typename io_buffer_type::handle_type &>()))>> ||
			  ::fast_io::operations::decay::defines::io_stream_seek_dispatchable<
				  ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					  ::std::declval<typename io_buffer_type::handle_type &>()))>>))
inline constexpr ::fast_io::intfpos_t input_stream_seek_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	if constexpr ((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::out) == ::fast_io::buffer_mode::out)
	{
		if (iobref.iobptr->output_buffer.buffer_begin != iobref.iobptr->output_buffer.buffer_curr)
		{
			output_stream_buffer_flush_define(iobref);
		}
	}
	iobref.iobptr->input_buffer.buffer_curr = iobref.iobptr->input_buffer.buffer_end;
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	using inref_t = ::std::remove_cvref_t<decltype(inref)>;
	if constexpr (::fast_io::operations::decay::defines::input_stream_seek_dispatchable<inref_t>)
	{
		return ::fast_io::operations::decay::input_stream_seek_decay_dispatch(inref, off, sdir);
	}
	else
	{
		return ::fast_io::operations::decay::io_stream_seek_decay_dispatch(inref, off, sdir);
	}
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::out) == ::fast_io::buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 (::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<
				  ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					  ::std::declval<typename io_buffer_type::handle_type &>()))>> ||
			  ::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<
				  ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					  ::std::declval<typename io_buffer_type::handle_type &>()))>>))
inline constexpr ::fast_io::intfpos_t output_stream_seek_bytes_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	if constexpr ((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in)
	{
		if (sdir == ::fast_io::seekdir::cur)
		{
			off = ::fast_io::details::adjust_instm_offset(
				(iobref.iobptr->input_buffer.buffer_end - iobref.iobptr->input_buffer.buffer_curr) *
					static_cast<::std::ptrdiff_t>(sizeof(typename io_buffer_type::input_char_type)),
				off);
		}
		iobref.iobptr->input_buffer.buffer_curr = iobref.iobptr->input_buffer.buffer_end;
	}
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	using outref_t = ::std::remove_cvref_t<decltype(outref)>;
	if constexpr (::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<outref_t>)
	{
		return ::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(outref, off, sdir);
	}
	else
	{
		return ::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(outref, off, sdir);
	}
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::out) == ::fast_io::buffer_mode::out &&
			 ::fast_io::operations::defines::has_output_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 (::fast_io::operations::decay::defines::output_stream_seek_dispatchable<
				  ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					  ::std::declval<typename io_buffer_type::handle_type &>()))>> ||
			  ::fast_io::operations::decay::defines::io_stream_seek_dispatchable<
				  ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
					  ::std::declval<typename io_buffer_type::handle_type &>()))>>))
inline constexpr ::fast_io::intfpos_t output_stream_seek_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	if constexpr ((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in &&
				  sizeof(typename io_buffer_type::input_char_type) == sizeof(typename io_buffer_type::output_char_type))
	{
		if (sdir == ::fast_io::seekdir::cur)
		{
			off = ::fast_io::details::adjust_instm_offset(
				iobref.iobptr->input_buffer.buffer_end - iobref.iobptr->input_buffer.buffer_curr, off);
		}
		iobref.iobptr->input_buffer.buffer_curr = iobref.iobptr->input_buffer.buffer_end;
	}
	else if constexpr ((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in)
	{
		iobref.iobptr->input_buffer.buffer_curr = iobref.iobptr->input_buffer.buffer_end;
	}
	decltype(auto) outref = ::fast_io::operations::output_stream_ref(iobref.iobptr->handle);
	using outref_t = ::std::remove_cvref_t<decltype(outref)>;
	if constexpr (::fast_io::operations::decay::defines::output_stream_seek_dispatchable<outref_t>)
	{
		return ::fast_io::operations::decay::output_stream_seek_decay_dispatch(outref, off, sdir);
	}
	else
	{
		return ::fast_io::operations::decay::io_stream_seek_decay_dispatch(outref, off, sdir);
	}
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in &&
			 (io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::out) == ::fast_io::buffer_mode::out &&
			 ::fast_io::operations::defines::has_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::io_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr ::fast_io::intfpos_t io_stream_seek_bytes_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	iobref.iobptr->input_buffer.buffer_curr = iobref.iobptr->input_buffer.buffer_end;
	decltype(auto) ioref = ::fast_io::operations::io_stream_ref(iobref.iobptr->handle);
	return ::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(ioref, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::in) == ::fast_io::buffer_mode::in &&
			 (io_buffer_type::traits_type::mode & ::fast_io::buffer_mode::out) == ::fast_io::buffer_mode::out &&
			 ::fast_io::operations::defines::has_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::io_stream_seek_dispatchable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::io_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr ::fast_io::intfpos_t io_stream_seek_define(
	basic_io_buffer_ref<io_buffer_type> iobref, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	iobref.iobptr->input_buffer.buffer_curr = iobref.iobptr->input_buffer.buffer_end;
	decltype(auto) ioref = ::fast_io::operations::io_stream_ref(iobref.iobptr->handle);
	return ::fast_io::operations::decay::io_stream_seek_decay_dispatch(ioref, off, sdir);
}

template <typename handletype, typename allocator_type = ::fast_io::native_global_allocator>
using basic_ibuf =
	basic_io_buffer<handletype, basic_io_buffer_traits<::fast_io::buffer_mode::in, allocator_type,
													   typename ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
														   *static_cast<handletype *>(nullptr)))>::input_char_type,
													   void>>;

template <typename handletype, typename allocator_type = ::fast_io::native_global_allocator>
using basic_obuf =
	basic_io_buffer<handletype, basic_io_buffer_traits<::fast_io::buffer_mode::out, allocator_type, void,
													   typename ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
														   *static_cast<handletype *>(nullptr)))>::output_char_type>>;

template <typename handletype, typename allocator_type = ::fast_io::native_global_allocator>
using basic_iobuf =
	basic_io_buffer<handletype, basic_io_buffer_traits<::fast_io::buffer_mode::in | ::fast_io::buffer_mode::out |
														   ::fast_io::buffer_mode::tie,
													   allocator_type,
													   typename ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
														   *static_cast<handletype *>(nullptr)))>::input_char_type,
													   typename ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(
														   *static_cast<handletype *>(nullptr)))>::output_char_type>>;

} // namespace fast_io

#include "io_buffer_transcode_ref.h"
