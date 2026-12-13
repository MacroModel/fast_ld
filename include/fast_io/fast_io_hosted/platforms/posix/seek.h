#pragma once

namespace fast_io
{
namespace details
{
inline ::fast_io::intfpos_t posix_seek_impl(int fd, ::fast_io::intfpos_t offset, seekdir s)
{
#if defined(__MSDOS__)
	if constexpr (sizeof(off_t) < sizeof(::fast_io::intfpos_t))
	{
		if (offset < static_cast<::fast_io::intfpos_t>(::std::numeric_limits<off_t>::min()) ||
			offset > static_cast<::fast_io::intfpos_t>(::std::numeric_limits<off_t>::max()))
		{
			throw_posix_error(EOVERFLOW);
		}
	}
	auto ret{noexcept_call(::lseek, fd, static_cast<off_t>(offset), static_cast<int>(s))};
	if (ret == -1)
	{
		throw_posix_error();
	}
	return static_cast<::fast_io::intfpos_t>(static_cast<my_make_unsigned_t<off_t>>(ret));
#elif defined(__linux__) && (defined(__NR_llseek) || defined(__NR__llseek))
	// The split-offset Linux ABI returns the full position through an output pointer.
	// Its availability depends on the kernel ABI, including when libc uses a 64-bit off_t.
#if defined(__NR_llseek)
	constexpr auto number{__NR_llseek};
#else
	constexpr auto number{__NR__llseek};
#endif
	::std::uint_least64_t result{};
	auto const bits{static_cast<::std::uint_least64_t>(offset)};
	auto const ret{system_call<number, int>(fd, static_cast<::std::uint_least32_t>(bits >> 32u),
											static_cast<::std::uint_least32_t>(bits), __builtin_addressof(result), static_cast<int>(s))};
	system_call_throw_error(ret);
	return static_cast<::fast_io::intfpos_t>(result);
#elif defined(__linux__) && defined(__NR_lseek) && defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ >= 8
	auto const ret{system_call<__NR_lseek, long>(fd, static_cast<long>(offset), static_cast<int>(s))};
	system_call_throw_error(ret);
	return static_cast<::fast_io::intfpos_t>(ret);
#elif (defined(_WIN32) && !defined(__WINE__) && !defined(__BIONIC__)) && !defined(__CYGWIN__)
	if constexpr (sizeof(::std::int_least64_t) < sizeof(::fast_io::intfpos_t))
	{
		if (offset < static_cast<::fast_io::intfpos_t>(::std::numeric_limits<::std::int_least64_t>::min()) ||
			offset > static_cast<::fast_io::intfpos_t>(::std::numeric_limits<::std::int_least64_t>::max()))
		{
			throw_posix_error(EOVERFLOW);
		}
	}
	auto ret(::fast_io::noexcept_call(::_lseeki64, fd, static_cast<::std::int_least64_t>(offset), static_cast<int>(s)));
	if (ret == -1) [[unlikely]]
	{
		throw_posix_error();
	}
	return static_cast<::fast_io::intfpos_t>(static_cast<::std::uint_least64_t>(ret));

#else
	if constexpr (sizeof(off_t) < sizeof(::fast_io::intfpos_t))
	{
		if (offset < static_cast<::fast_io::intfpos_t>(::std::numeric_limits<off_t>::min()) ||
			offset > static_cast<::fast_io::intfpos_t>(::std::numeric_limits<off_t>::max()))
		{
			throw_posix_error(EOVERFLOW);
		}
	}
	auto ret(::fast_io::noexcept_call(::lseek, fd, static_cast<off_t>(offset), static_cast<int>(s)));
	if (ret == -1) [[unlikely]]
	{
		throw_posix_error();
	}
	return static_cast<::fast_io::intfpos_t>(static_cast<::std::uint_least64_t>(ret));
#endif
}

#if !defined(_WIN32) || defined(__WINE__) || defined(__BIONIC__) || defined(__CYGWIN__)
inline ::fast_io::intfpos_t posix_cur_offset_bytes_impl(int fd) FAST_IO_HERBCEPTIONS_THROWS
{
#if defined(__MSDOS__)
	auto ret{noexcept_call(::lseek, fd, static_cast<off_t>(0), static_cast<int>(seekdir::cur))};
	if (ret == -1)
	{
		raise_posix_error();
	}
	return static_cast<::fast_io::intfpos_t>(static_cast<my_make_unsigned_t<off_t>>(ret));
#elif defined(__linux__) && (defined(__NR_llseek) || defined(__NR__llseek))
#if defined(__NR_llseek)
	constexpr auto number{__NR_llseek};
#else
	constexpr auto number{__NR__llseek};
#endif
	::std::uint_least64_t result{};
	auto const ret{system_call<number, int>(fd, 0u, 0u, __builtin_addressof(result), static_cast<int>(seekdir::cur))};
	system_call_raise_error(ret);
	return static_cast<::fast_io::intfpos_t>(result);
#elif defined(__linux__) && defined(__NR_lseek) && defined(__SIZEOF_LONG__) && __SIZEOF_LONG__ >= 8
	auto const ret{system_call<__NR_lseek, long>(fd, 0L, static_cast<int>(seekdir::cur))};
	system_call_raise_error(ret);
	return static_cast<::fast_io::intfpos_t>(ret);
#else
	auto ret(::fast_io::noexcept_call(::lseek, fd, static_cast<off_t>(0), static_cast<int>(seekdir::cur)));
	if (ret == -1) [[unlikely]]
	{
		raise_posix_error();
	}
	return static_cast<::fast_io::intfpos_t>(static_cast<::std::uint_least64_t>(ret));
#endif
}

inline ::fast_io::intfpos_t posix_end_offset_bytes_impl(int fd) FAST_IO_HERBCEPTIONS_THROWS
{
#if defined(__linux__) && defined(__NR_statx)
	::fast_io::linux_statxbuf statxbuf;
	auto const result{system_call<__NR_statx, int>(fd, "", 0x1000, 0x200U, __builtin_addressof(statxbuf))};
	if (result != -ENOSYS) [[likely]]
	{
		system_call_raise_error(result);
		if (statxbuf.stx_mask & 0x200U)
		{
			return ::fast_io::details::resolve_positioned_beg_raw(statxbuf.stx_size);
		}
	}
#endif
#if defined(__linux__) && defined(__USE_LARGEFILE64) && !defined(__MLIBC_O_CLOEXEC)
	struct stat64 st;
	if (::fast_io::noexcept_call(::fstat64, fd, __builtin_addressof(st)) == -1) [[unlikely]]
	{
		raise_posix_error();
	}
#else
	struct stat st;
	if (::fast_io::noexcept_call(::fstat, fd, __builtin_addressof(st)) == -1) [[unlikely]]
	{
		raise_posix_error();
	}
#endif
	return ::fast_io::details::resolve_positioned_beg_raw(st.st_size);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t
posix_add_positioned_delta(::fast_io::intfpos_t base_nonneg, ::fast_io::intfpos_t delta) FAST_IO_HERBCEPTIONS_THROWS
{
	if (base_nonneg < 0) [[unlikely]]
	{
		raise_posix_error(EINVAL);
	}
	::fast_io::uintfpos_t const ubase{static_cast<::fast_io::uintfpos_t>(base_nonneg)};
	if (delta < 0)
	{
		::fast_io::uintfpos_t const mag{
			static_cast<::fast_io::uintfpos_t>(0u) - static_cast<::fast_io::uintfpos_t>(delta)};
		if (mag > ubase) [[unlikely]]
		{
			raise_posix_error(EINVAL);
		}
		return static_cast<::fast_io::intfpos_t>(ubase - mag);
	}
	constexpr ::fast_io::uintfpos_t max_pos{
		static_cast<::fast_io::uintfpos_t>(::std::numeric_limits<::fast_io::intfpos_t>::max())};
	::fast_io::uintfpos_t const udelta{static_cast<::fast_io::uintfpos_t>(delta)};
	if (udelta > max_pos - ubase) [[unlikely]]
	{
		raise_posix_error(EOVERFLOW);
	}
	return static_cast<::fast_io::intfpos_t>(ubase + udelta);
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t
posix_resolve_positioned_offset(int fd, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
#if FAST_IO_HAS_BUILTIN(__builtin_constant_p)
	if (__builtin_constant_p(static_cast<::std::uint_least8_t>(sdir)))
	{
		if (sdir == ::fast_io::seekdir::beg)
		{
			if (off < 0) [[unlikely]]
			{
				raise_posix_error(EINVAL);
			}
			return off;
		}
		if (sdir == ::fast_io::seekdir::cur)
		{
			return posix_add_positioned_delta(posix_cur_offset_bytes_impl(fd), off);
		}
		if (sdir == ::fast_io::seekdir::end)
		{
			return posix_add_positioned_delta(posix_end_offset_bytes_impl(fd), off);
		}
		raise_posix_error(EINVAL);
	}
#endif
	switch (sdir)
	{
	case ::fast_io::seekdir::beg:
		if (off < 0) [[unlikely]]
		{
			raise_posix_error(EINVAL);
		}
		return off;
	case ::fast_io::seekdir::cur:
		return posix_add_positioned_delta(posix_cur_offset_bytes_impl(fd), off);
	case ::fast_io::seekdir::end:
		return posix_add_positioned_delta(posix_end_offset_bytes_impl(fd), off);
	default:
		raise_posix_error(EINVAL);
	}
}
#endif

template <::fast_io::posix_family family, ::std::integral char_type>
struct nonmutating_stream_offset_traits<::fast_io::basic_posix_family_io_observer<family, char_type>>
{
	static inline constexpr bool available = true;

	static inline bool try_query_cur_bytes(::fast_io::basic_posix_family_io_observer<family, char_type> bpiob,
										   ::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
#if (defined(_WIN32) && !defined(__WINE__) && !defined(__BIONIC__)) && !defined(__CYGWIN__)
		return nonmutating_stream_offset_traits<::fast_io::basic_win32_io_observer<char_type>>::try_query_cur_bytes(
			static_cast<::fast_io::basic_win32_io_observer<char_type>>(bpiob), out);
#else
		out = ::fast_io::details::posix_cur_offset_bytes_impl(bpiob.fd);
		return true;
#endif
	}

	static inline bool try_query_end_bytes(::fast_io::basic_posix_family_io_observer<family, char_type> bpiob,
										   ::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
#if (defined(_WIN32) && !defined(__WINE__) && !defined(__BIONIC__)) && !defined(__CYGWIN__)
		return nonmutating_stream_offset_traits<::fast_io::basic_win32_io_observer<char_type>>::try_query_end_bytes(
			static_cast<::fast_io::basic_win32_io_observer<char_type>>(bpiob), out);
#else
		out = ::fast_io::details::posix_end_offset_bytes_impl(bpiob.fd);
		return true;
#endif
	}
};

} // namespace details

template <::fast_io::posix_family family, ::std::integral char_type>
inline ::fast_io::intfpos_t io_stream_seek_bytes_define(::fast_io::basic_posix_family_io_observer<family, char_type> bpiob,
														::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
{
	return ::fast_io::details::posix_seek_impl(bpiob.fd, off, sdir);
}

} // namespace fast_io
