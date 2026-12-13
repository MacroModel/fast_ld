#pragma once

#if !defined(_LIBCPP_HAS_NO_FILESYSTEM) || defined(_LIBCPP_HAS_FSTREAM)

namespace fast_io
{

namespace details
{

template <::std::integral char_type, typename traits_type>
inline void filebuf_flush_dirty_output_before_positioned_io(::std::basic_filebuf<char_type, traits_type> *fb)
	FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob{fb};
	if constexpr (::fast_io::operations::decay::defines::has_obuffer_basic_operations<decltype(fiob)>)
	{
		if (obuffer_begin(fiob) != obuffer_curr(fiob))
		{
			::fast_io::details::streambuf_flush_impl(fb);
		}
	}
	else
	{
		::fast_io::details::streambuf_flush_impl(fb);
	}
}

template <::std::integral char_type, typename traits_type>
inline void filebuf_prepare_positioned_io(::std::basic_filebuf<char_type, traits_type> *fb,
										  ::fast_io::intfpos_t &off,
										  ::fast_io::seekdir &sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	filebuf_flush_dirty_output_before_positioned_io(fb);
#if !defined(_MSVC_STL_UPDATE)
	if constexpr (sizeof(char_type) == 1u &&
				  ::fast_io::operations::decay::defines::has_ibuffer_basic_operations<
					  ::fast_io::basic_filebuf_io_observer<char_type, traits_type>>)
	{
		if (sdir == ::fast_io::seekdir::cur)
		{
			::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob{fb};
			auto const rem{ibuffer_end(fiob) - ibuffer_curr(fiob)};
			if (rem != 0)
			{
				off = ::fast_io::details::checked_positioned_sub_relative_delta(
					off, static_cast<::fast_io::intfpos_t>(rem));
			}
		}
	}
#endif
}

template <::std::integral char_type, typename traits_type>
inline ::std::byte *filebuf_pread_bytes_impl(::std::basic_filebuf<char_type, traits_type> *fb, ::std::byte *first,
											 ::std::byte *last, ::fast_io::intfpos_t off,
											 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	filebuf_prepare_positioned_io(fb, off, sdir);
	return ::fast_io::details::c_pread_bytes_impl<::fast_io::c_family::native_unlocked>(
		::fast_io::details::streambuf_hack::fp_hack(fb), first, last, off, sdir);
}

template <::std::integral char_type, typename traits_type>
inline ::std::byte const *filebuf_pwrite_bytes_impl(::std::basic_filebuf<char_type, traits_type> *fb,
													::std::byte const *first, ::std::byte const *last,
													::fast_io::intfpos_t off,
													::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	filebuf_prepare_positioned_io(fb, off, sdir);
	return ::fast_io::details::c_pwrite_bytes_impl<::fast_io::c_family::native_unlocked>(
		::fast_io::details::streambuf_hack::fp_hack(fb), first, last, off, sdir);
}

template <::std::integral char_type, typename traits_type>
inline ::fast_io::io_scatter_status_t
filebuf_scatter_pread_bytes_impl(::std::basic_filebuf<char_type, traits_type> *fb,
								 ::fast_io::io_scatter_t const *pscatter, ::std::size_t n,
								 ::fast_io::intfpos_t off,
								 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	filebuf_prepare_positioned_io(fb, off, sdir);
	return ::fast_io::details::c_scatter_pread_bytes_impl<::fast_io::c_family::native_unlocked>(
		::fast_io::details::streambuf_hack::fp_hack(fb), pscatter, n, off, sdir);
}

template <::std::integral char_type, typename traits_type>
inline ::fast_io::io_scatter_status_t
filebuf_scatter_pwrite_bytes_impl(::std::basic_filebuf<char_type, traits_type> *fb,
								  ::fast_io::io_scatter_t const *pscatter, ::std::size_t n,
								  ::fast_io::intfpos_t off,
								  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	filebuf_prepare_positioned_io(fb, off, sdir);
	return ::fast_io::details::c_scatter_pwrite_bytes_impl<::fast_io::c_family::native_unlocked>(
		::fast_io::details::streambuf_hack::fp_hack(fb), pscatter, n, off, sdir);
}

template <::std::integral char_type, typename traits_type>
struct nonmutating_stream_offset_traits<::fast_io::basic_filebuf_io_observer<char_type, traits_type>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline bool
	try_query_cur_bytes(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		filebuf_flush_dirty_output_before_positioned_io(fiob.fb);
		::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
			::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
		if (!::fast_io::details::try_query_nonmutating_cur_bytes<false>(cobs, out))
		{
			return false;
		}
#if !defined(_MSVC_STL_UPDATE)
		if constexpr (sizeof(char_type) == 1u &&
					  ::fast_io::operations::decay::defines::has_ibuffer_basic_operations<
						  ::fast_io::basic_filebuf_io_observer<char_type, traits_type>>)
		{
			auto const rem{ibuffer_end(fiob) - ibuffer_curr(fiob)};
			if (rem != 0)
			{
				out = ::fast_io::details::checked_positioned_add_delta(
					out, -static_cast<::fast_io::intfpos_t>(rem));
			}
		}
#endif
		return true;
	}

	[[nodiscard]] static inline bool
	try_query_end_bytes(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		filebuf_flush_dirty_output_before_positioned_io(fiob.fb);
		::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
			::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
		return ::fast_io::details::try_query_nonmutating_end_bytes<false>(cobs, out);
	}
};

} // namespace details

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::operations::decay::defines::has_pread_some_bytes_underflow_define<
		::fast_io::basic_c_io_observer_unlocked<char_type>>
inline ::std::byte *pread_some_bytes_underflow_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
													  ::std::byte *first, ::std::byte *last,
													  ::fast_io::intfpos_t off,
													  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::filebuf_pread_bytes_impl(fiob.fb, first, last, off, sdir);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::operations::decay::defines::has_pwrite_some_bytes_overflow_define<
		::fast_io::basic_c_io_observer_unlocked<char_type>>
inline ::std::byte const *
pwrite_some_bytes_overflow_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
								  ::std::byte const *first, ::std::byte const *last,
								  ::fast_io::intfpos_t off,
								  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::filebuf_pwrite_bytes_impl(fiob.fb, first, last, off, sdir);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<
		::fast_io::basic_c_io_observer_unlocked<char_type>>
inline ::fast_io::io_scatter_status_t
scatter_pread_some_bytes_underflow_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
										  ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
										  ::fast_io::intfpos_t fpos,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::filebuf_scatter_pread_bytes_impl(fiob.fb, pscatters, n, fpos, sdir);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::operations::decay::defines::has_scatter_pwrite_some_bytes_overflow_define<
		::fast_io::basic_c_io_observer_unlocked<char_type>>
inline ::fast_io::io_scatter_status_t
scatter_pwrite_some_bytes_overflow_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
										  ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
										  ::fast_io::intfpos_t fpos,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::filebuf_scatter_pwrite_bytes_impl(fiob.fb, pscatters, n, fpos, sdir);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::tx::durable_sync_device<::fast_io::basic_c_io_observer_unlocked<char_type>>
inline void device_sync_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
							   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::filebuf_flush_dirty_output_before_positioned_io(fiob.fb);
	::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
		::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
	device_sync_define(cobs, dm);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::tx::range_durable_device<::fast_io::basic_c_io_observer_unlocked<char_type>>
inline void device_sync_range_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
									 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t bytes,
									 ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::filebuf_prepare_positioned_io(fiob.fb, off, sdir);
	::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
		::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
	device_sync_range_define(cobs, off, sdir, bytes, dm);
}

template <::std::integral char_type, typename traits_type>
	requires requires(::fast_io::basic_c_io_observer_unlocked<char_type> const &cc) {
		{ atomic_write_granularity_define(cc) } noexcept -> ::std::same_as<::fast_io::tx::atomic_write_granularity>;
	}
[[nodiscard]] inline ::fast_io::tx::atomic_write_granularity
atomic_write_granularity_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob) noexcept
{
	::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
		::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
	return atomic_write_granularity_define(cobs);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::tx::atomic_positioned_output_device<::fast_io::basic_c_io_observer_unlocked<char_type>>
inline void atomic_pwrite_all_bytes_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
										   ::std::byte const *first, ::std::byte const *last,
										   ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
										   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::filebuf_prepare_positioned_io(fiob.fb, off, sdir);
	::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
		::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
	atomic_pwrite_all_bytes_define(cobs, first, last, off, sdir, dm);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::tx::vectored_atomic_positioned_output_device<::fast_io::basic_c_io_observer_unlocked<char_type>>
inline void scatter_atomic_pwrite_all_bytes_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
												   ::fast_io::io_scatter_t const *scs, ::std::size_t n,
												   ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
												   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::filebuf_prepare_positioned_io(fiob.fb, off, sdir);
	::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
		::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
	scatter_atomic_pwrite_all_bytes_define(cobs, scs, n, off, sdir, dm);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::tx::fused_durable_positioned_output_device<::fast_io::basic_c_io_observer_unlocked<char_type>>
inline void durable_pwrite_all_bytes_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
											::std::byte const *first, ::std::byte const *last,
											::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
											::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::filebuf_prepare_positioned_io(fiob.fb, off, sdir);
	::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
		::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
	durable_pwrite_all_bytes_define(cobs, first, last, off, sdir, dm);
}

template <::std::integral char_type, typename traits_type>
	requires ::fast_io::tx::vectored_fused_durable_positioned_output_device<
		::fast_io::basic_c_io_observer_unlocked<char_type>>
inline void durable_scatter_pwrite_all_bytes_define(::fast_io::basic_filebuf_io_observer<char_type, traits_type> fiob,
													::fast_io::io_scatter_t const *scs, ::std::size_t n,
													::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
													::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::filebuf_prepare_positioned_io(fiob.fb, off, sdir);
	::fast_io::basic_c_io_observer_unlocked<char_type> cobs{
		::fast_io::details::streambuf_hack::fp_hack(fiob.fb)};
	durable_scatter_pwrite_all_bytes_define(cobs, scs, n, off, sdir, dm);
}

} // namespace fast_io

#endif
