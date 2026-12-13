#pragma once

#if defined(__APPLE__) || defined(__DARWIN_C_LEVEL)
#include <TargetConditionals.h>
#endif

namespace fast_io
{

namespace details
{

#ifndef __wasi__
inline ::std::byte *posix_pread_bytes_impl(int fd, ::std::byte *first, ::std::byte *last,
										   ::fast_io::intfpos_t off,
										   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const len{static_cast<::std::size_t>(last - first)};
#if defined(FAST_IO_LEGACY_UNIX_NO_PREAD)
	if (sdir == ::fast_io::seekdir::beg && off < 0) [[unlikely]]
	{
		::fast_io::raise_posix_error(EINVAL);
	}
	if (sdir != ::fast_io::seekdir::beg && sdir != ::fast_io::seekdir::cur && sdir != ::fast_io::seekdir::end) [[unlikely]]
	{
		::fast_io::raise_posix_error(EINVAL);
	}
	::fast_io::details::legacy_unix::legacy_spinlock_guard guard(
		::fast_io::details::legacy_unix::global_legacy_pread_lock());
	auto const saved{::fast_io::noexcept_call(::lseek, fd, static_cast<off_t>(0), SEEK_CUR)};
	if (saved == static_cast<off_t>(-1))
	{
		::fast_io::raise_posix_error();
	}
	if (::fast_io::noexcept_call(::lseek, fd, static_cast<off_t>(off), static_cast<int>(sdir)) == static_cast<off_t>(-1))
	{
		int const err{errno};
		(void)::fast_io::noexcept_call(::lseek, fd, saved, SEEK_SET);
		::fast_io::raise_posix_error(err);
	}
	auto const ret{::fast_io::noexcept_call(::read, fd, first, len)};
	int const rerr{errno};
	(void)::fast_io::noexcept_call(::lseek, fd, saved, SEEK_SET);
	if (ret == -1)
	{
		::fast_io::raise_posix_error(rerr);
	}
	return first + ret;
#else
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
#if defined(__linux__) && defined(__NR_pread64) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__) && \
	!defined(FAST_IO_SIMULATE_LEGACY_UNIX)
	auto const sret{::fast_io::system_call<__NR_pread64, ::std::ptrdiff_t>(fd, first, len, off)};
	if (sret != -ENOSYS) [[likely]]
	{
		::fast_io::linux_system_call_raise_error(sret);
		return first + sret;
	}
#endif
	auto ret{::fast_io::noexcept_call(::pread, fd, first, len, off)};
	if (ret == -1)
	{
		::fast_io::raise_posix_error();
	}
	return first + ret;
#endif
}

inline ::std::byte const *posix_pwrite_bytes_impl(int fd, ::std::byte const *first, ::std::byte const *last,
												  ::fast_io::intfpos_t off,
												  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const len{static_cast<::std::size_t>(last - first)};
#if defined(FAST_IO_LEGACY_UNIX_NO_PREAD)
	if (sdir == ::fast_io::seekdir::beg && off < 0) [[unlikely]]
	{
		::fast_io::raise_posix_error(EINVAL);
	}
	if (sdir != ::fast_io::seekdir::beg && sdir != ::fast_io::seekdir::cur && sdir != ::fast_io::seekdir::end) [[unlikely]]
	{
		::fast_io::raise_posix_error(EINVAL);
	}
	::fast_io::details::legacy_unix::legacy_spinlock_guard guard(
		::fast_io::details::legacy_unix::global_legacy_pread_lock());
	auto const saved{::fast_io::noexcept_call(::lseek, fd, static_cast<off_t>(0), SEEK_CUR)};
	if (saved == static_cast<off_t>(-1))
	{
		::fast_io::raise_posix_error();
	}
	if (::fast_io::noexcept_call(::lseek, fd, static_cast<off_t>(off), static_cast<int>(sdir)) == static_cast<off_t>(-1))
	{
		int const err{errno};
		(void)::fast_io::noexcept_call(::lseek, fd, saved, SEEK_SET);
		::fast_io::raise_posix_error(err);
	}
	auto const ret{::fast_io::noexcept_call(::write, fd, first, len)};
	int const werr{errno};
	(void)::fast_io::noexcept_call(::lseek, fd, saved, SEEK_SET);
	if (ret == -1)
	{
		::fast_io::raise_posix_error(werr);
	}
	return first + ret;
#else
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
#if defined(__linux__) && defined(__NR_pwrite64) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__) && \
	!defined(FAST_IO_SIMULATE_LEGACY_UNIX)
	auto const sret{::fast_io::system_call<__NR_pwrite64, ::std::ptrdiff_t>(fd, first, len, off)};
	if (sret != -ENOSYS) [[likely]]
	{
		::fast_io::linux_system_call_raise_error(sret);
		return first + sret;
	}
#endif
	auto ret{::fast_io::noexcept_call(::pwrite, fd, first, len, off)};
	if (ret == -1)
	{
		::fast_io::raise_posix_error();
	}
	return first + ret;
#endif
}
#endif

#if defined(__linux__) && (defined(__NR_preadv) || defined(__NR_pwritev))
/** @brief Completes one nonempty positional span when the kernel predates vectored positional I/O.
 * @details A 'some' result may stop after any positive prefix. Skipping empty descriptors preserves
 * the original offset and lets the existing scatter-all engine advance correctly after short reads and writes.
 */
template <bool Write>
inline ::std::ptrdiff_t linux_positional_scatter_prefix(int fd, ::fast_io::io_scatter_t const *scatters,
														::std::size_t n, ::fast_io::intfpos_t offset) noexcept
{
	for (::std::size_t i{}; i != n; ++i)
	{
		auto const [data, length]{scatters[i]};
		if (length == 0)
		{
			continue;
		}
#if defined(__NR_pread64) && defined(__NR_pwrite64) && defined(__x86_64__) && !defined(__ILP32__)
		return ::fast_io::system_call<Write ? __NR_pwrite64 : __NR_pread64, ::std::ptrdiff_t>(fd, data, length, offset);
#else
		// libc supplies the target ABI's off_t splitting and alignment conventions.
		auto const result{Write ? ::pwrite(fd, data, length, offset) : ::pread(fd, const_cast<void *>(data), length, offset)};
		return result < 0 ? -errno : result;
#endif
	}
	return 0;
}
#endif

inline ::fast_io::io_scatter_status_t
posix_scatter_pread_bytes_impl(int fd, ::fast_io::io_scatter_t const *pscatter, ::std::size_t n,
							   ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	n = ::std::min(n, ::fast_io::details::posix_scatter_maximum_count);
#if defined(FAST_IO_LEGACY_UNIX_NO_PREADV)
	for (::std::size_t i{}; i != n; ++i)
	{
		auto const len{pscatter[i].len};
		if (len == 0u)
		{
			continue;
		}
		auto first{static_cast<::std::byte *>(const_cast<void *>(pscatter[i].base))};
		auto last{posix_pread_bytes_impl(fd, first, first + len, off, sdir)};
		auto status{scatter_size_to_status(static_cast<::std::size_t>(last - first), pscatter + i, n - i)};
		status.position += i;
		return status;
	}
	return {n, 0u};
#elif defined(__linux__) && defined(__NR_preadv)
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	auto ret{system_call<__NR_preadv, ::std::ptrdiff_t>(fd, pscatter, n, off)};
	if (ret == -ENOSYS) [[unlikely]]
	{
		ret = linux_positional_scatter_prefix<false>(fd, pscatter, n, off);
	}
	::fast_io::linux_system_call_raise_error(ret);
#elif defined(__wasi__)
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	using iovec_may_alias_const_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
		[[__gnu__::__may_alias__]]
#endif
		= __wasi_iovec_t const *;
	::std::size_t ret;
	auto val{noexcept_call(__wasi_fd_pread, fd, reinterpret_cast<iovec_may_alias_const_ptr>(pscatter), n,
						   static_cast<__wasi_filesize_t>(off), __builtin_addressof(ret))};
	if (val)
	{
		::fast_io::raise_posix_error(val);
	}
#else
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	using iovec_may_alias_const_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
		[[__gnu__::__may_alias__]]
#endif
		= struct iovec const *;

	::std::ptrdiff_t ret{};
#if defined(TARGET_OS_VISION) && TARGET_OS_VISION
	for (::std::size_t i{}; i != n; ++i)
	{
		auto const len{pscatter[i].len};
		if (len == 0)
		{
			continue;
		}
		auto first{static_cast<::std::byte *>(const_cast<void *>(pscatter[i].base))};
		ret = ::fast_io::noexcept_call(::pread, fd, first, len, off);
		if (ret == -1)
		{
			::fast_io::raise_posix_error();
		}
		auto status{scatter_size_to_status(static_cast<::std::size_t>(ret), pscatter + i, n - i)};
		status.position += i;
		return status;
	}
	return {n, 0};
#elif (defined(__APPLE__) || defined(__DARWIN_C_LEVEL)) && FAST_IO_HAS_BUILTIN(__builtin_available)
	if (__builtin_available(macOS 10.16, iOS 14.0, tvOS 14.0, watchOS 7.0, *)) [[likely]]
	{
		ret = ::fast_io::noexcept_call(::preadv, fd, reinterpret_cast<iovec_may_alias_const_ptr>(pscatter),
									   static_cast<int>(n), off);
	}
	else
	{
		for (::std::size_t i{}; i != n; ++i)
		{
			auto const len{pscatter[i].len};
			if (len == 0)
			{
				continue;
			}
			auto first{static_cast<::std::byte *>(const_cast<void *>(pscatter[i].base))};
			ret = ::fast_io::noexcept_call(::pread, fd, first, len, off);
			if (ret == -1)
			{
				::fast_io::raise_posix_error();
			}
			auto status{scatter_size_to_status(static_cast<::std::size_t>(ret), pscatter + i, n - i)};
			status.position += i;
			return status;
		}
		return {n, 0};
	}
#else
	ret = ::fast_io::noexcept_call(::preadv, fd, reinterpret_cast<iovec_may_alias_const_ptr>(pscatter),
								   static_cast<int>(n), off);
#endif
	if (ret == -1)
	{
		::fast_io::raise_posix_error();
	}
#endif
#if !defined(FAST_IO_LEGACY_UNIX_NO_PREADV)
	return scatter_size_to_status(static_cast<::std::size_t>(ret), pscatter, n);
#endif
}

inline ::fast_io::io_scatter_status_t
posix_scatter_pwrite_bytes_impl(int fd, ::fast_io::io_scatter_t const *pscatter, ::std::size_t n,
								::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	n = ::std::min(n, ::fast_io::details::posix_scatter_maximum_count);
#if defined(FAST_IO_LEGACY_UNIX_NO_PREADV)
	for (::std::size_t i{}; i != n; ++i)
	{
		auto const len{pscatter[i].len};
		if (len == 0u)
		{
			continue;
		}
		auto first{static_cast<::std::byte const *>(pscatter[i].base)};
		auto last{posix_pwrite_bytes_impl(fd, first, first + len, off, sdir)};
		auto status{scatter_size_to_status(static_cast<::std::size_t>(last - first), pscatter + i, n - i)};
		status.position += i;
		return status;
	}
	return {n, 0u};
#elif defined(__linux__) && defined(__NR_pwritev)
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	auto ret{system_call<__NR_pwritev, ::std::ptrdiff_t>(fd, pscatter, n, off)};
	if (ret == -ENOSYS) [[unlikely]]
	{
		ret = linux_positional_scatter_prefix<true>(fd, pscatter, n, off);
	}
	::fast_io::linux_system_call_raise_error(ret);
#elif defined(__wasi__)
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	using iovec_may_alias_const_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
		[[__gnu__::__may_alias__]]
#endif
		= __wasi_ciovec_t const *;
	::std::size_t ret;
	auto val{noexcept_call(__wasi_fd_pwrite, fd, reinterpret_cast<iovec_may_alias_const_ptr>(pscatter), n,
						   static_cast<__wasi_filesize_t>(off), __builtin_addressof(ret))};
	if (val)
	{
		::fast_io::raise_posix_error(val);
	}
#else
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	using iovec_may_alias_const_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
		[[__gnu__::__may_alias__]]
#endif
		= struct iovec const *;

	::std::ptrdiff_t ret{};
#if defined(TARGET_OS_VISION) && TARGET_OS_VISION
	for (::std::size_t i{}; i != n; ++i)
	{
		auto const len{pscatter[i].len};
		if (len == 0)
		{
			continue;
		}
		auto first{static_cast<::std::byte const *>(pscatter[i].base)};
		ret = ::fast_io::noexcept_call(::pwrite, fd, first, len, off);
		if (ret == -1)
		{
			::fast_io::raise_posix_error();
		}
		auto status{scatter_size_to_status(static_cast<::std::size_t>(ret), pscatter + i, n - i)};
		status.position += i;
		return status;
	}
	return {n, 0};
#elif (defined(__APPLE__) || defined(__DARWIN_C_LEVEL)) && FAST_IO_HAS_BUILTIN(__builtin_available)
	if (__builtin_available(macOS 10.16, iOS 14.0, tvOS 14.0, watchOS 7.0, *)) [[likely]]
	{
		ret = ::fast_io::noexcept_call(::pwritev, fd, reinterpret_cast<iovec_may_alias_const_ptr>(pscatter),
									   static_cast<int>(n), off);
	}
	else
	{
		for (::std::size_t i{}; i != n; ++i)
		{
			auto const len{pscatter[i].len};
			if (len == 0)
			{
				continue;
			}
			auto first{static_cast<::std::byte const *>(pscatter[i].base)};
			ret = ::fast_io::noexcept_call(::pwrite, fd, first, len, off);
			if (ret == -1)
			{
				::fast_io::raise_posix_error();
			}
			auto status{scatter_size_to_status(static_cast<::std::size_t>(ret), pscatter + i, n - i)};
			status.position += i;
			return status;
		}
		return {n, 0};
	}
#else
	ret = ::fast_io::noexcept_call(::pwritev, fd, reinterpret_cast<iovec_may_alias_const_ptr>(pscatter),
								   static_cast<int>(n), off);
#endif
	if (ret == -1)
	{
		::fast_io::raise_posix_error();
	}
#endif
#if !defined(FAST_IO_LEGACY_UNIX_NO_PREADV)
	return scatter_size_to_status(static_cast<::std::size_t>(ret), pscatter, n);
#endif
}

} // namespace details

#ifndef __wasi__

template <::std::integral char_type>
inline ::std::byte *pread_some_bytes_underflow_define(::fast_io::basic_posix_io_observer<char_type> piob,
													  ::std::byte *first, ::std::byte *last,
													  ::fast_io::intfpos_t off,
													  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::posix_pread_bytes_impl(piob.fd, first, last, off, sdir);
}

template <::std::integral char_type>
inline ::std::byte const *pwrite_some_bytes_overflow_define(::fast_io::basic_posix_io_observer<char_type> piob,
															::std::byte const *first, ::std::byte const *last,
															::fast_io::intfpos_t off,
															::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::posix_pwrite_bytes_impl(piob.fd, first, last, off, sdir);
}

#endif

template <::std::integral char_type>
inline ::fast_io::io_scatter_status_t
scatter_pread_some_bytes_underflow_define(::fast_io::basic_posix_io_observer<char_type> piob,
										  ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
										  ::fast_io::intfpos_t fpos,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::posix_scatter_pread_bytes_impl(piob.fd, pscatters, n, fpos, sdir);
}

template <::std::integral char_type>
inline ::fast_io::io_scatter_status_t
scatter_pwrite_some_bytes_overflow_define(::fast_io::basic_posix_io_observer<char_type> piob,
										  ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
										  ::fast_io::intfpos_t fpos,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::posix_scatter_pwrite_bytes_impl(piob.fd, pscatters, n, fpos, sdir);
}

#if defined(__linux__) && !defined(FAST_IO_SIMULATE_LEGACY_UNIX) && \
	(defined(__NR_copy_file_range) || defined(__NR_sendfile64) || defined(__NR_sendfile) || defined(__NR_splice))
template <::std::integral char_type>
inline ::std::ptrdiff_t zero_copy_file_range_define(::fast_io::basic_posix_io_observer<char_type> piob,
													::std::int_least64_t *in_off, int out_fd,
													::std::int_least64_t *out_off, ::std::size_t len,
													bool &unsupported) FAST_IO_HERBCEPTIONS_THROWS
{
#if defined(__NR_copy_file_range)
	for (;;)
	{
		auto const ret{::fast_io::system_call<__NR_copy_file_range, ::std::ptrdiff_t>(
			piob.fd, in_off, out_fd, out_off, len, 0u)};
		if (ret >= 0)
		{
			return ret;
		}
		if (ret == -EINTR)
		{
			continue;
		}
		if (ret != -ENOSYS && ret != -EXDEV && ret != -EINVAL && ret != -EOPNOTSUPP &&
			ret != -EBADF && ret != -EPERM && ret != -EISDIR)
		{
			::fast_io::linux_system_call_raise_error(ret);
		}
		break;
	}
#endif
	if (out_off == nullptr)
	{
#if defined(__NR_sendfile64)
		for (;;)
		{
			auto const sret{::fast_io::system_call<__NR_sendfile64, ::std::ptrdiff_t>(out_fd, piob.fd, in_off, len)};
			if (sret >= 0)
			{
				return sret;
			}
			if (sret == -EINTR)
			{
				continue;
			}
			if (sret != -ENOSYS && sret != -EINVAL && sret != -EOPNOTSUPP &&
				sret != -EBADF && sret != -ESPIPE && sret != -EISDIR && sret != -EOVERFLOW)
			{
				::fast_io::linux_system_call_raise_error(sret);
			}
			break;
		}
#elif defined(__NR_sendfile) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
		for (;;)
		{
			auto const sret{::fast_io::system_call<__NR_sendfile, ::std::ptrdiff_t>(out_fd, piob.fd, in_off, len)};
			if (sret >= 0)
			{
				return sret;
			}
			if (sret == -EINTR)
			{
				continue;
			}
			if (sret != -ENOSYS && sret != -EINVAL && sret != -EOPNOTSUPP &&
				sret != -EBADF && sret != -ESPIPE && sret != -EISDIR && sret != -EOVERFLOW)
			{
				::fast_io::linux_system_call_raise_error(sret);
			}
			break;
		}
#endif
	}
#if defined(__NR_splice)
	for (;;)
	{
		auto const spret{::fast_io::system_call<__NR_splice, ::std::ptrdiff_t>(
			piob.fd, in_off, out_fd, out_off, len, 0u)};
		if (spret >= 0)
		{
			return spret;
		}
		if (spret == -EINTR)
		{
			continue;
		}
		if (spret != -ENOSYS && spret != -EINVAL && spret != -EOPNOTSUPP &&
			spret != -EBADF && spret != -ESPIPE && spret != -EISDIR)
		{
			::fast_io::linux_system_call_raise_error(spret);
		}
		break;
	}
#endif
	unsupported = true;
	return -1;
}
#elif defined(__FreeBSD__) && __FreeBSD__ >= 13 && !defined(FAST_IO_SIMULATE_LEGACY_UNIX)
template <::std::integral char_type>
inline ::std::ptrdiff_t zero_copy_file_range_define(::fast_io::basic_posix_io_observer<char_type> piob,
													::std::int_least64_t *in_off, int out_fd,
													::std::int_least64_t *out_off, ::std::size_t len,
													bool &unsupported) FAST_IO_HERBCEPTIONS_THROWS
{
	static_assert(sizeof(off_t) == sizeof(::std::int_least64_t));
	for (;;)
	{
		auto const ret{::fast_io::noexcept_call(
			::copy_file_range, piob.fd, reinterpret_cast<off_t *>(in_off),
			out_fd, reinterpret_cast<off_t *>(out_off), len, 0u)};
		if (ret >= 0)
		{
			return static_cast<::std::ptrdiff_t>(ret);
		}
		int const err{errno};
		if (err == EINTR)
		{
			continue;
		}
		if (err == ENOSYS || err == EXDEV || err == EINVAL || err == EOPNOTSUPP ||
			err == EBADF || err == EPERM || err == EISDIR)
		{
			unsupported = true;
			return -1;
		}
		::fast_io::raise_posix_error(err);
	}
}
#endif

} // namespace fast_io
