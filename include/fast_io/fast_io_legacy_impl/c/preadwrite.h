#pragma once

namespace fast_io
{

namespace details
{
inline ::std::byte *posix_pread_bytes_impl(int fd, ::std::byte *first, ::std::byte *last,
										   ::fast_io::intfpos_t off,
										   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;
inline ::std::byte const *posix_pwrite_bytes_impl(int fd, ::std::byte const *first, ::std::byte const *last,
												  ::fast_io::intfpos_t off,
												  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;
inline ::fast_io::io_scatter_status_t
posix_scatter_pread_bytes_impl(int fd, ::fast_io::io_scatter_t const *pscatter, ::std::size_t n,
							   ::fast_io::intfpos_t off,
							   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;
inline ::fast_io::io_scatter_status_t
posix_scatter_pwrite_bytes_impl(int fd, ::fast_io::io_scatter_t const *pscatter, ::std::size_t n,
								::fast_io::intfpos_t off,
								::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS;

[[nodiscard]] inline bool c_has_dirty_output_unlocked_check(FILE *fp) noexcept
{
	::fast_io::basic_c_io_observer_unlocked<char> uobs{fp};
	if constexpr (::fast_io::operations::decay::defines::has_obuffer_basic_operations<decltype(uobs)>)
	{
#if (defined(_WIN32) && !defined(__WINE__) && !defined(__BIONIC__)) && !defined(__CYGWIN__)
		return ::fast_io::details::wincrt_fp_is_dirty_impl(reinterpret_cast<::fast_io::details::crt_iobuf const *>(fp)) &&
			   obuffer_begin(uobs) != obuffer_curr(uobs);
#elif defined(__LLVM_LIBC_TYPES_FILE_H__)
		return ::fast_io::details::llvmlibc_hack::llvm_libc_has_dirty_output(fp);
#elif defined(__UCLIBC__) && defined(__STDIO_BUFFERS)
		return ((fp->__modeflags & __FLAG_WRITING) != 0) && obuffer_begin(uobs) != obuffer_curr(uobs);
#elif defined(__MLIBC_O_CLOEXEC)
		return fp->__dirty_begin != fp->__dirty_end;
#elif defined(__GLIBC__)
		if (obuffer_begin(uobs) != obuffer_curr(uobs))
		{
			return true;
		}
#if WCHAR_MAX == UINT_LEAST32_MAX
		if (fp->_mode > 0)
		{
			::fast_io::wc_io_observer_unlocked wuobs{fp};
			return obuffer_begin(wuobs) != obuffer_curr(wuobs);
		}
#endif
		return false;
#elif defined(__serenity__)
		auto const *sfp{reinterpret_cast<::fast_io::details::serenity_file_model const *>(fp)};
		return ((sfp->m_flags & 2u) != 0u) && (sfp->m_buffer.m_begin != 0u);
#elif defined(__MSDOS__)
		return ((fp->_flag & 0x010020) != 0) && obuffer_begin(uobs) != obuffer_curr(uobs);
#elif defined(__BIONIC__)
		return ((reinterpret_cast<::fast_io::details::sFILE const *>(fp)->_flag & 0x0008) != 0) &&
			   obuffer_begin(uobs) != obuffer_curr(uobs);
#elif (defined(__BSD_VISIBLE) && !defined(__OpenBSD__)) || defined(__DARWIN_C_LEVEL) || \
	(defined(__NEWLIB__) && !defined(__CUSTOM_FILE_IO__))
		return ((fp->_flags & 0x0008) != 0) && obuffer_begin(uobs) != obuffer_curr(uobs);
#else
		return obuffer_begin(uobs) != obuffer_curr(uobs);
#endif
	}
	else
	{
		return false;
	}
}

template <::fast_io::c_family family>
inline void c_flush_dirty_output_before_positioned_io(FILE *fp) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::basic_c_family_io_observer<family, char> locked_obs{fp};
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(locked_obs)};
		c_flush_dirty_output_before_positioned_io<::fast_io::c_family::native_unlocked>(fp);
	}
	else
	{
		::fast_io::basic_c_io_observer_unlocked<char> uobs{fp};
		if constexpr (::fast_io::operations::decay::defines::has_obuffer_basic_operations<decltype(uobs)>)
		{
			if (c_has_dirty_output_unlocked_check(fp))
			{
				::fast_io::details::my_c_io_flush_impl<family>(fp);
			}
		}
		else
		{
#if !defined(__AVR__) && !defined(_PICOLIBC__)
#if defined(F_GETFL) && defined(O_ACCMODE) && defined(O_RDONLY)
			int const fd{::fast_io::details::my_fileno_impl<family>(fp)};
			if (fd >= 0)
			{
				int const fl{::fast_io::noexcept_call(::fcntl, fd, F_GETFL)};
				if (fl >= 0 && (fl & O_ACCMODE) != O_RDONLY)
				{
					::fast_io::details::my_c_io_flush_impl<family>(fp);
				}
			}
#else
			(void)::fast_io::noexcept_call(::fflush, fp);
#endif
#endif
		}
	}
}

template <::fast_io::c_family family>
inline void c_prepare_positioned_io_unlocked(FILE *fp, ::fast_io::intfpos_t &off,
											 ::fast_io::seekdir &sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::validate_positioned_request_coord(off, sdir);
	c_flush_dirty_output_before_positioned_io<::fast_io::c_family::native_unlocked>(fp);
	if (sdir == ::fast_io::seekdir::cur)
	{
		off = ::fast_io::details::checked_positioned_add_delta(
			::fast_io::details::my_c_io_tell_impl<::fast_io::c_family::native_unlocked>(fp), off);
		if (off < 0) [[unlikely]]
		{
			::fast_io::details::raise_region_invalid();
		}
		sdir = ::fast_io::seekdir::beg;
	}
}

template <::fast_io::c_family family>
inline ::std::byte *c_pread_bytes_impl(FILE *fp, ::std::byte *first, ::std::byte *last,
									   ::fast_io::intfpos_t off,
									   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::basic_c_family_io_observer<family, char> locked_obs{fp};
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(locked_obs)};
		return c_pread_bytes_impl<::fast_io::c_family::native_unlocked>(fp, first, last, off, sdir);
	}
	else
	{
		c_prepare_positioned_io_unlocked<family>(fp, off, sdir);
		return posix_pread_bytes_impl(::fast_io::details::my_fileno_impl<family>(fp), first, last, off, sdir);
	}
}

template <::fast_io::c_family family>
inline ::std::byte const *c_pwrite_bytes_impl(FILE *fp, ::std::byte const *first, ::std::byte const *last,
											  ::fast_io::intfpos_t off,
											  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::basic_c_family_io_observer<family, char> locked_obs{fp};
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(locked_obs)};
		return c_pwrite_bytes_impl<::fast_io::c_family::native_unlocked>(fp, first, last, off, sdir);
	}
	else
	{
		c_prepare_positioned_io_unlocked<family>(fp, off, sdir);
		return posix_pwrite_bytes_impl(::fast_io::details::my_fileno_impl<family>(fp), first, last, off, sdir);
	}
}

template <::fast_io::c_family family>
inline ::fast_io::io_scatter_status_t
c_scatter_pread_bytes_impl(FILE *fp, ::fast_io::io_scatter_t const *pscatter, ::std::size_t n,
						   ::fast_io::intfpos_t off,
						   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::basic_c_family_io_observer<family, char> locked_obs{fp};
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(locked_obs)};
		return c_scatter_pread_bytes_impl<::fast_io::c_family::native_unlocked>(fp, pscatter, n, off, sdir);
	}
	else
	{
		c_prepare_positioned_io_unlocked<family>(fp, off, sdir);
		return posix_scatter_pread_bytes_impl(::fast_io::details::my_fileno_impl<family>(fp), pscatter, n, off, sdir);
	}
}

template <::fast_io::c_family family>
inline ::fast_io::io_scatter_status_t
c_scatter_pwrite_bytes_impl(FILE *fp, ::fast_io::io_scatter_t const *pscatter, ::std::size_t n,
							::fast_io::intfpos_t off,
							::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::basic_c_family_io_observer<family, char> locked_obs{fp};
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(locked_obs)};
		return c_scatter_pwrite_bytes_impl<::fast_io::c_family::native_unlocked>(fp, pscatter, n, off, sdir);
	}
	else
	{
		c_prepare_positioned_io_unlocked<family>(fp, off, sdir);
		return posix_scatter_pwrite_bytes_impl(::fast_io::details::my_fileno_impl<family>(fp), pscatter, n, off, sdir);
	}
}

template <::fast_io::c_family family, ::std::integral char_type>
struct nonmutating_stream_offset_traits<::fast_io::basic_c_family_io_observer<family, char_type>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline bool
	try_query_cur_bytes(::fast_io::basic_c_family_io_observer<family, char_type> piob,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::io_stream_mutex_ref_decay(piob)};
			return nonmutating_stream_offset_traits<
				::fast_io::basic_c_family_io_observer<::fast_io::c_family::native_unlocked, char_type>>::
				try_query_cur_bytes({piob.fp}, out);
		}
		else
		{
			c_flush_dirty_output_before_positioned_io<::fast_io::c_family::native_unlocked>(piob.fp);
			out = ::fast_io::details::my_c_io_tell_impl<::fast_io::c_family::native_unlocked>(piob.fp);
			return true;
		}
	}

	[[nodiscard]] static inline bool
	try_query_end_bytes(::fast_io::basic_c_family_io_observer<family, char_type> piob,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
#if defined(__AVR__)
		(void)piob;
		(void)out;
		return false;
#else
		if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
		{
			::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
				::fast_io::operations::decay::io_stream_mutex_ref_decay(piob)};
			return nonmutating_stream_offset_traits<
				::fast_io::basic_c_family_io_observer<::fast_io::c_family::native_unlocked, char_type>>::
				try_query_end_bytes({piob.fp}, out);
		}
		else
		{
			c_flush_dirty_output_before_positioned_io<::fast_io::c_family::native_unlocked>(piob.fp);
			::fast_io::basic_posix_io_observer<char_type> pobs{
				::fast_io::details::my_fileno_impl<::fast_io::c_family::native_unlocked>(piob.fp)};
			return ::fast_io::details::try_query_nonmutating_end_bytes<false>(pobs, out);
		}
#endif
	}
};

} // namespace details

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::operations::decay::defines::has_pread_some_bytes_underflow_define<
		::fast_io::basic_posix_io_observer<char_type>>
inline ::std::byte *pread_some_bytes_underflow_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
													  ::std::byte *first, ::std::byte *last,
													  ::fast_io::intfpos_t off,
													  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::c_pread_bytes_impl<family>(piob.fp, first, last, off, sdir);
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::operations::decay::defines::has_pwrite_some_bytes_overflow_define<
		::fast_io::basic_posix_io_observer<char_type>>
inline ::std::byte const *
pwrite_some_bytes_overflow_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
								  ::std::byte const *first, ::std::byte const *last,
								  ::fast_io::intfpos_t off,
								  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::c_pwrite_bytes_impl<family>(piob.fp, first, last, off, sdir);
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<
		::fast_io::basic_posix_io_observer<char_type>>
inline ::fast_io::io_scatter_status_t
scatter_pread_some_bytes_underflow_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
										  ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
										  ::fast_io::intfpos_t fpos,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::c_scatter_pread_bytes_impl<family>(piob.fp, pscatters, n, fpos, sdir);
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::operations::decay::defines::has_scatter_pwrite_some_bytes_overflow_define<
		::fast_io::basic_posix_io_observer<char_type>>
inline ::fast_io::io_scatter_status_t
scatter_pwrite_some_bytes_overflow_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
										  ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
										  ::fast_io::intfpos_t fpos,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::c_scatter_pwrite_bytes_impl<family>(piob.fp, pscatters, n, fpos, sdir);
}

#if !defined(__AVR__) && !defined(_PICOLIBC__)
template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::tx::durable_sync_device<::fast_io::basic_posix_io_observer<char_type>>
inline void device_sync_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
							   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(piob)};
		device_sync_define(
			::fast_io::basic_c_family_io_observer<::fast_io::c_family::native_unlocked, char_type>{piob.fp}, dm);
	}
	else
	{
		::fast_io::details::c_flush_dirty_output_before_positioned_io<::fast_io::c_family::native_unlocked>(piob.fp);
		::fast_io::basic_posix_io_observer<char_type> pobs{
			::fast_io::details::my_fileno_impl<::fast_io::c_family::native_unlocked>(piob.fp)};
		device_sync_define(pobs, dm);
	}
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::tx::range_durable_device<::fast_io::basic_posix_io_observer<char_type>>
inline void device_sync_range_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
									 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t bytes,
									 ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(piob)};
		device_sync_range_define(
			::fast_io::basic_c_family_io_observer<::fast_io::c_family::native_unlocked, char_type>{piob.fp},
			off, sdir, bytes, dm);
	}
	else
	{
		::fast_io::details::c_prepare_positioned_io_unlocked<family>(piob.fp, off, sdir);
		::fast_io::basic_posix_io_observer<char_type> pobs{
			::fast_io::details::my_fileno_impl<::fast_io::c_family::native_unlocked>(piob.fp)};
		device_sync_range_define(pobs, off, sdir, bytes, dm);
	}
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires requires(::fast_io::basic_posix_io_observer<char_type> const &cp) {
		{ atomic_write_granularity_define(cp) } noexcept -> ::std::same_as<::fast_io::tx::atomic_write_granularity>;
	}
[[nodiscard]] inline ::fast_io::tx::atomic_write_granularity
atomic_write_granularity_define(::fast_io::basic_c_family_io_observer<family, char_type> piob) noexcept
{
	::fast_io::basic_posix_io_observer<char_type> pobs{::fast_io::details::my_fileno_impl<family>(piob.fp)};
	return atomic_write_granularity_define(pobs);
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::tx::atomic_positioned_output_device<::fast_io::basic_posix_io_observer<char_type>>
inline void atomic_pwrite_all_bytes_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
										   ::std::byte const *first, ::std::byte const *last,
										   ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
										   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(piob)};
		atomic_pwrite_all_bytes_define(
			::fast_io::basic_c_family_io_observer<::fast_io::c_family::native_unlocked, char_type>{piob.fp},
			first, last, off, sdir, dm);
	}
	else
	{
		::fast_io::details::c_prepare_positioned_io_unlocked<family>(piob.fp, off, sdir);
		::fast_io::basic_posix_io_observer<char_type> pobs{
			::fast_io::details::my_fileno_impl<::fast_io::c_family::native_unlocked>(piob.fp)};
		atomic_pwrite_all_bytes_define(pobs, first, last, off, sdir, dm);
	}
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::tx::vectored_atomic_positioned_output_device<::fast_io::basic_posix_io_observer<char_type>>
inline void scatter_atomic_pwrite_all_bytes_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
												   ::fast_io::io_scatter_t const *scs, ::std::size_t n,
												   ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
												   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(piob)};
		scatter_atomic_pwrite_all_bytes_define(
			::fast_io::basic_c_family_io_observer<::fast_io::c_family::native_unlocked, char_type>{piob.fp},
			scs, n, off, sdir, dm);
	}
	else
	{
		::fast_io::details::c_prepare_positioned_io_unlocked<family>(piob.fp, off, sdir);
		::fast_io::basic_posix_io_observer<char_type> pobs{
			::fast_io::details::my_fileno_impl<::fast_io::c_family::native_unlocked>(piob.fp)};
		scatter_atomic_pwrite_all_bytes_define(pobs, scs, n, off, sdir, dm);
	}
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::tx::fused_durable_positioned_output_device<::fast_io::basic_posix_io_observer<char_type>>
inline void durable_pwrite_all_bytes_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
											::std::byte const *first, ::std::byte const *last,
											::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
											::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(piob)};
		durable_pwrite_all_bytes_define(
			::fast_io::basic_c_family_io_observer<::fast_io::c_family::native_unlocked, char_type>{piob.fp},
			first, last, off, sdir, dm);
	}
	else
	{
		::fast_io::details::c_prepare_positioned_io_unlocked<family>(piob.fp, off, sdir);
		::fast_io::basic_posix_io_observer<char_type> pobs{
			::fast_io::details::my_fileno_impl<::fast_io::c_family::native_unlocked>(piob.fp)};
		durable_pwrite_all_bytes_define(pobs, first, last, off, sdir, dm);
	}
}

template <::fast_io::c_family family, ::std::integral char_type>
	requires ::fast_io::tx::vectored_fused_durable_positioned_output_device<::fast_io::basic_posix_io_observer<char_type>>
inline void durable_scatter_pwrite_all_bytes_define(::fast_io::basic_c_family_io_observer<family, char_type> piob,
													::fast_io::io_scatter_t const *scs, ::std::size_t n,
													::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
													::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (family == ::fast_io::c_family::standard || family == ::fast_io::c_family::emulated)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(piob)};
		durable_scatter_pwrite_all_bytes_define(
			::fast_io::basic_c_family_io_observer<::fast_io::c_family::native_unlocked, char_type>{piob.fp},
			scs, n, off, sdir, dm);
	}
	else
	{
		::fast_io::details::c_prepare_positioned_io_unlocked<family>(piob.fp, off, sdir);
		::fast_io::basic_posix_io_observer<char_type> pobs{
			::fast_io::details::my_fileno_impl<::fast_io::c_family::native_unlocked>(piob.fp)};
		durable_scatter_pwrite_all_bytes_define(pobs, scs, n, off, sdir, dm);
	}
}
#endif

} // namespace fast_io
