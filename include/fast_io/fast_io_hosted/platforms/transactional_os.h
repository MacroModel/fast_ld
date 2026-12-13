#pragma once

/**
 * @file transactional_os.h
 * @brief Cross-OS Hosted Provider Implementations for Transactional & Durable Storage CPOs:
 *        - Linux (`__NR_statx(STATX_WRITE_ATOMIC)`, `__NR_pwritev2(RWF_ATOMIC | RWF_DSYNC | RWF_SYNC)`,
 *          `__NR_fdatasync`, `__NR_fsync`, `__NR_sync_file_range`, `msync`)
 *        - Darwin / macOS (`F_FULLFSYNC`, `F_BARRIERFSYNC`, `fsync`, `msync`)
 *        - FreeBSD / NetBSD / OpenBSD / POSIX (`fdatasync`, `fsync`, `msync`)
 *        - Windows Win32 & NT/ZW (`NtFlushBuffersFileEx(FLUSH_FLAGS_FILE_DATA_SYNC_ONLY)`,
 *          `NtFlushBuffersFile`, `FlushFileBuffers`)
 *        - Hosted Region Adapters (`posix_region_file_writer`, `nt_region_file_writer`,
 *          `allocation_region_file_writer`, `basic_file_oregion`, `basic_file_ioregion`)
 */

#if !defined(_WIN32) && __has_include(<sys/mman.h>)
#include <sys/mman.h>
#endif

namespace fast_io
{

namespace details::tx_os
{

#if !defined(_WIN32) || defined(__CYGWIN__)

inline void posix_fd_sync_impl(int fd, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if (dm == ::fast_io::tx::durability_mode::none)
	{
		return;
	}
	if (dm == ::fast_io::tx::durability_mode::pmem_persist)
	{
		::fast_io::details::tx_isa::isa_memory_persist_fence();
		return;
	}
#if defined(__linux__) && defined(__NR_fsync)
	for (;;)
	{
#if defined(__NR_fdatasync)
		if (dm == ::fast_io::tx::durability_mode::data_only)
		{
			auto const r{::fast_io::system_call<__NR_fdatasync, int>(fd)};
			if (r == -EINTR)
			{
				continue;
			}
			::fast_io::linux_system_call_raise_error(r);
			return;
		}
#endif
		auto const r{::fast_io::system_call<__NR_fsync, int>(fd)};
		if (r == -EINTR)
		{
			continue;
		}
		::fast_io::linux_system_call_raise_error(r);
		return;
	}
#elif defined(__APPLE__)
	if (dm == ::fast_io::tx::durability_mode::full_physical)
	{
#if defined(F_FULLFSYNC)
		if (::fast_io::noexcept_call(::fcntl, fd, F_FULLFSYNC) == 0)
		{
			return;
		}
#endif
	}
	else if (dm == ::fast_io::tx::durability_mode::data_only)
	{
#if defined(F_BARRIERFSYNC)
		if (::fast_io::noexcept_call(::fcntl, fd, F_BARRIERFSYNC) == 0)
		{
			return;
		}
#endif
	}
	if (::fast_io::noexcept_call(::fsync, fd) != 0)
	{
		::fast_io::raise_posix_error();
	}
#else
	if (dm == ::fast_io::tx::durability_mode::data_only)
	{
#if defined(_POSIX_SYNCHRONIZED_IO) && _POSIX_SYNCHRONIZED_IO > 0 && !defined(__OpenBSD__)
		if (::fast_io::noexcept_call(::fdatasync, fd) != 0)
		{
			::fast_io::raise_posix_error();
		}
		return;
#endif
	}
	if (::fast_io::noexcept_call(::fsync, fd) != 0)
	{
		::fast_io::raise_posix_error();
	}
#endif
}

inline void posix_fd_sync_range_impl(int fd, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t bytes,
									 ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	(void)::fast_io::details::positioned_offset_add(off, bytes);
	if (dm == ::fast_io::tx::durability_mode::none || bytes == 0u)
	{
		return;
	}
#if defined(__linux__) && defined(__NR_sync_file_range) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
	if (dm == ::fast_io::tx::durability_mode::data_only)
	{
		// SYNC_FILE_RANGE_WAIT_BEFORE(1) | SYNC_FILE_RANGE_WRITE(2) | SYNC_FILE_RANGE_WAIT_AFTER(4) == 7
		for (;;)
		{
			auto const r{::fast_io::system_call<__NR_sync_file_range, int>(fd, off, bytes, 7u)};
			if (r == -EINTR)
			{
				continue;
			}
			if (r == 0)
			{
				return;
			}
			if (r != -ENOSYS && r != -EINVAL)
			{
				::fast_io::linux_system_call_raise_error(r);
			}
			break;
		}
	}
#endif
	posix_fd_sync_impl(fd, dm);
}

[[nodiscard]] inline ::fast_io::tx::atomic_write_granularity posix_fd_atomic_granularity(int fd) noexcept
{
#if defined(__linux__) && defined(__NR_statx) && defined(AT_EMPTY_PATH)
	::fast_io::linux_statxbuf stx{};
	constexpr unsigned mask{
		static_cast<unsigned>(::fast_io::linux_statx_mask::statx_basic_stats |
							  ::fast_io::linux_statx_mask::statx_dioalign |
							  ::fast_io::linux_statx_mask::statx_write_atomic)};
	auto const r{::fast_io::system_call<__NR_statx, int>(fd, "", AT_EMPTY_PATH, mask, __builtin_addressof(stx))};
	if (r == 0)
	{
		constexpr ::std::uint_least32_t write_atomic_bit{
			static_cast<::std::uint_least32_t>(::fast_io::linux_statx_mask::statx_write_atomic)};
		if ((stx.stx_mask & write_atomic_bit) != 0u && stx.stx_atomic_write_unit_min != 0u &&
			stx.stx_atomic_write_unit_max >= stx.stx_atomic_write_unit_min)
		{
			::std::size_t const align_b{stx.stx_dio_mem_align != 0u ? stx.stx_dio_mem_align
																	: stx.stx_atomic_write_unit_min};
			::std::size_t const opt_b{stx.stx_atomic_write_unit_max_opt != 0u ? stx.stx_atomic_write_unit_max_opt
																			  : stx.stx_atomic_write_unit_max};
			::std::size_t const segs{stx.stx_atomic_write_segments_max != 0u ? stx.stx_atomic_write_segments_max : 1u};
			return {stx.stx_atomic_write_unit_min, stx.stx_atomic_write_unit_max, opt_b, align_b, segs, true};
		}
		::std::size_t const blk{stx.stx_blksize != 0u ? stx.stx_blksize : 4096u};
		return {0u, 0u, 0u, blk, 0u, false};
	}
#endif
	struct ::stat st{};
	if (::fast_io::noexcept_call(::fstat, fd, __builtin_addressof(st)) == 0 && st.st_blksize > 0)
	{
		return {0u, 0u, 0u, static_cast<::std::size_t>(st.st_blksize), 0u, false};
	}
	return {0u, 0u, 0u, 4096u, 0u, false};
}

inline void posix_fd_pwrite_with_flags(
	int fd, ::std::byte const *first, ::std::byte const *last, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
	::fast_io::tx::durability_mode dm, bool require_atomic) FAST_IO_HERBCEPTIONS_THROWS
{
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	::std::size_t const total{static_cast<::std::size_t>(last - first)};
	(void)::fast_io::details::positioned_offset_add(off, total);
	if (total == 0u)
	{
		if (require_atomic) [[unlikely]]
		{
			::fast_io::raise_posix_error(EINVAL);
		}
		posix_fd_sync_impl(fd, dm);
		return;
	}

#if defined(__linux__) && defined(__NR_pwritev2) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
	unsigned const rwf{::fast_io::tx::tx_to_rwf_flags(dm, require_atomic)};
	if (rwf != 0u)
	{
		if (require_atomic)
		{
			// Untorn atomic write MUST complete in a single indivisible kernel submission.
			::fast_io::io_scatter_t const iov{first, total};
			auto const lo{static_cast<unsigned long>(static_cast<::std::uint_least64_t>(off))};
			for (;;)
			{
				auto const r{::fast_io::system_call<__NR_pwritev2, ::std::ptrdiff_t>(fd, &iov, 1u, lo, 0ul, rwf)};
				if (r == -EINTR)
				{
					continue;
				}
				::fast_io::linux_system_call_raise_error(r);
				if (static_cast<::std::size_t>(r) != total) [[unlikely]]
				{
					::fast_io::raise_posix_error(EIO);
				}
				return;
			}
		}
		else
		{
			::std::byte const *cur{first};
			::std::size_t rem{total};
			::fast_io::intfpos_t cur_off{off};
			bool pwritev2_supported{true};
			while (rem != 0u)
			{
				::fast_io::io_scatter_t const iov{cur, rem};
				auto const lo{static_cast<unsigned long>(static_cast<::std::uint_least64_t>(cur_off))};
				auto const r{::fast_io::system_call<__NR_pwritev2, ::std::ptrdiff_t>(fd, &iov, 1u, lo, 0ul, rwf)};
				if (r == -EINTR)
				{
					continue;
				}
				if (r == -ENOSYS || r == -EOPNOTSUPP)
				{
					pwritev2_supported = false;
					break;
				}
				::fast_io::linux_system_call_raise_error(r);
				if (r == 0) [[unlikely]]
				{
					::fast_io::raise_posix_error(ENOSPC);
				}
				cur += static_cast<::std::size_t>(r);
				rem -= static_cast<::std::size_t>(r);
				cur_off += static_cast<::fast_io::intfpos_t>(r);
			}
			if (pwritev2_supported)
			{
#if defined(__APPLE__)
				if (dm == ::fast_io::tx::durability_mode::full_physical)
				{
					posix_fd_sync_impl(fd, dm);
				}
#endif
				return;
			}
		}
	}
#endif

	if (require_atomic) [[unlikely]]
	{
#if defined(EOPNOTSUPP)
		::fast_io::raise_posix_error(EOPNOTSUPP);
#else
		::fast_io::raise_posix_error(EINVAL);
#endif
	}

	::std::byte const *cur{first};
	while (cur != last)
	{
		auto const *nxt{::fast_io::details::posix_pwrite_bytes_impl(fd, cur, last, off, ::fast_io::seekdir::beg)};
		::std::size_t const step{static_cast<::std::size_t>(nxt - cur)};
		if (step == 0u) [[unlikely]]
		{
			::fast_io::raise_posix_error(ENOSPC);
		}
		cur = nxt;
		off += static_cast<::fast_io::intfpos_t>(step);
	}
	posix_fd_sync_impl(fd, dm);
}

inline void posix_fd_scatter_atomic_pwrite(
	int fd, ::fast_io::io_scatter_t const *scs, ::std::size_t n, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
	::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	::std::size_t total{};
	if (!::fast_io::details::region_checked_scatter_total(scs, n, 1u, total)) [[unlikely]]
	{
		::fast_io::details::raise_region_overflow();
	}
	(void)::fast_io::details::positioned_offset_add(off, total);
#if defined(__linux__) && defined(__NR_pwritev2) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
	unsigned const rwf{::fast_io::tx::tx_to_rwf_flags(dm, true)};
	auto const lo{static_cast<unsigned long>(static_cast<::std::uint_least64_t>(off))};
	for (;;)
	{
		auto const r{::fast_io::system_call<__NR_pwritev2, ::std::ptrdiff_t>(fd, scs, n, lo, 0ul, rwf)};
		if (r == -EINTR)
		{
			continue;
		}
		::fast_io::linux_system_call_raise_error(r);
		if (static_cast<::std::size_t>(r) != total) [[unlikely]]
		{
			::fast_io::raise_posix_error(EIO);
		}
		return;
	}
#else
	(void)fd;
	(void)dm;
#if defined(EOPNOTSUPP)
	::fast_io::raise_posix_error(EOPNOTSUPP);
#else
	::fast_io::raise_posix_error(EINVAL);
#endif
#endif
}

inline void posix_fd_scatter_durable_pwrite(
	int fd, ::fast_io::io_scatter_t const *scs, ::std::size_t n, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
	::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	off = ::fast_io::details::posix_resolve_positioned_offset(fd, off, sdir);
	::std::size_t total{};
	if (!::fast_io::details::region_checked_scatter_total(scs, n, 1u, total)) [[unlikely]]
	{
		::fast_io::details::raise_region_overflow();
	}
	(void)::fast_io::details::positioned_offset_add(off, total);
	if (total == 0u)
	{
		posix_fd_sync_impl(fd, dm);
		return;
	}
#if defined(__linux__) && defined(__NR_pwritev2) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
	unsigned const rwf{::fast_io::tx::tx_to_rwf_flags(dm, false)};
	if (rwf != 0u && n <= 1024u)
	{
		auto const lo{static_cast<unsigned long>(static_cast<::std::uint_least64_t>(off))};
		for (;;)
		{
			auto const r{::fast_io::system_call<__NR_pwritev2, ::std::ptrdiff_t>(fd, scs, n, lo, 0ul, rwf)};
			if (r == -EINTR)
			{
				continue;
			}
			if (r == static_cast<::std::ptrdiff_t>(total)) [[likely]]
			{
				return;
			}
			if (r < 0 && r != -ENOSYS && r != -EOPNOTSUPP)
			{
				::fast_io::linux_system_call_raise_error(r);
			}
			if (r > 0)
			{
				// Complete any remaining tail bytes via offset-adjusted pwrite + sync
				::std::size_t skip{static_cast<::std::size_t>(r)};
				::fast_io::intfpos_t cur_off{off + static_cast<::fast_io::intfpos_t>(skip)};
				for (::std::size_t i{}; i != n; ++i)
				{
					if (skip >= scs[i].len)
					{
						skip -= scs[i].len;
						continue;
					}
					auto const *f{static_cast<::std::byte const *>(scs[i].base) + skip};
					auto const *l{static_cast<::std::byte const *>(scs[i].base) + scs[i].len};
					skip = 0u;
					posix_fd_pwrite_with_flags(
						fd, f, l, cur_off, ::fast_io::seekdir::beg, ::fast_io::tx::durability_mode::none, false);
					cur_off += static_cast<::fast_io::intfpos_t>(l - f);
				}
				posix_fd_sync_impl(fd, dm);
				return;
			}
			break;
		}
	}
#endif
	::fast_io::intfpos_t cur_off{off};
	for (::std::size_t i{}; i != n; ++i)
	{
		if (scs[i].len != 0u)
		{
			auto const *f{static_cast<::std::byte const *>(scs[i].base)};
			posix_fd_pwrite_with_flags(
				fd, f, f + scs[i].len, cur_off, ::fast_io::seekdir::beg, ::fast_io::tx::durability_mode::none, false);
			cur_off += static_cast<::fast_io::intfpos_t>(scs[i].len);
		}
	}
	posix_fd_sync_impl(fd, dm);
}

#endif // !defined(_WIN32) || defined(__CYGWIN__)

} // namespace details::tx_os

// ============================================================================
// 1. POSIX Descriptor Transactional & Durable CPO Definitions
// ============================================================================

#if !defined(_WIN32) || defined(__CYGWIN__)

template <posix_family family, ::std::integral ch_type>
[[nodiscard]] inline ::fast_io::tx::atomic_write_granularity
atomic_write_granularity_define(basic_posix_family_io_observer<family, ch_type> piob) noexcept
{
	return details::tx_os::posix_fd_atomic_granularity(piob.fd);
}

template <posix_family family, ::std::integral ch_type>
inline void atomic_pwrite_all_bytes_define(
	basic_posix_family_io_observer<family, ch_type> piob, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	details::tx_os::posix_fd_pwrite_with_flags(piob.fd, first, last, off, sdir, dm, true);
}

template <posix_family family, ::std::integral ch_type>
inline void scatter_atomic_pwrite_all_bytes_define(
	basic_posix_family_io_observer<family, ch_type> piob, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	details::tx_os::posix_fd_scatter_atomic_pwrite(piob.fd, scs, n, off, sdir, dm);
}

template <posix_family family, ::std::integral ch_type>
inline void durable_pwrite_all_bytes_define(
	basic_posix_family_io_observer<family, ch_type> piob, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	details::tx_os::posix_fd_pwrite_with_flags(piob.fd, first, last, off, sdir, dm, false);
}

template <posix_family family, ::std::integral ch_type>
inline void durable_scatter_pwrite_all_bytes_define(
	basic_posix_family_io_observer<family, ch_type> piob, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	details::tx_os::posix_fd_scatter_durable_pwrite(piob.fd, scs, n, off, sdir, dm);
}

template <posix_family family, ::std::integral ch_type>
inline void device_sync_define(basic_posix_family_io_observer<family, ch_type> piob,
							   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	details::tx_os::posix_fd_sync_impl(piob.fd, dm);
}

template <posix_family family, ::std::integral ch_type>
inline void device_sync_range_define(basic_posix_family_io_observer<family, ch_type> piob, ::fast_io::intfpos_t off,
									 ::fast_io::seekdir sdir, ::std::size_t bytes,
									 ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	details::tx_os::posix_fd_sync_range_impl(piob.fd, off, sdir, bytes, dm);
}

#endif

// ============================================================================
// 2. Windows Win32 & NT/ZW Transactional & Durable CPO Definitions
// ============================================================================

#if defined(_WIN32) || defined(__CYGWIN__)

template <nt_family family, ::std::integral ch_type>
[[nodiscard]] inline ::fast_io::tx::atomic_write_granularity
atomic_write_granularity_define(basic_nt_family_io_observer<family, ch_type>) noexcept
{
	return {0u, 0u, 0u, 4096u, 0u, false};
}

template <nt_family family, ::std::integral ch_type>
inline void device_sync_define(basic_nt_family_io_observer<family, ch_type> ntiob,
							   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if (dm == ::fast_io::tx::durability_mode::none)
	{
		return;
	}
	if (dm == ::fast_io::tx::durability_mode::pmem_persist)
	{
		::fast_io::details::tx_isa::isa_memory_persist_fence();
		return;
	}
	if (dm == ::fast_io::tx::durability_mode::data_only)
	{
		::fast_io::win32::nt::details::nt_data_sync_impl<family == nt_family::zw>(
			ntiob.handle, data_sync_flags::file_data_sync_only);
		return;
	}
	::fast_io::win32::nt::details::nt_flush_impl<family == nt_family::zw>(ntiob.handle);
}

template <nt_family family, ::std::integral ch_type>
inline void device_sync_range_define(basic_nt_family_io_observer<family, ch_type> ntiob, ::fast_io::intfpos_t off,
									 ::fast_io::seekdir sdir, ::std::size_t bytes,
									 ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const resolved{static_cast<::fast_io::intfpos_t>(
		::fast_io::win32::nt::details::nt_resolve_positioned_offset_impl<family == nt_family::zw>(
			ntiob.handle, off, sdir))};
	(void)::fast_io::details::positioned_offset_add(resolved, bytes);
	if (bytes != 0u)
	{
		device_sync_define(ntiob, dm);
	}
}

template <nt_family family, ::std::integral ch_type>
inline void durable_pwrite_all_bytes_define(
	basic_nt_family_io_observer<family, ch_type> ntiob, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::decay::pwrite_all_bytes_decay_dispatch(ntiob, first, last, off, sdir);
	device_sync_define(ntiob, dm);
}

template <nt_family family, ::std::integral ch_type>
inline void durable_scatter_pwrite_all_bytes_define(
	basic_nt_family_io_observer<family, ch_type> ntiob, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::decay::scatter_pwrite_all_bytes_decay_dispatch(ntiob, scs, n, off, sdir);
	device_sync_define(ntiob, dm);
}

template <nt_family family, ::std::integral ch_type>
inline void atomic_pwrite_all_bytes_define(
	basic_nt_family_io_observer<family, ch_type>, ::std::byte const *, ::std::byte const *,
	::fast_io::intfpos_t, ::fast_io::seekdir, ::fast_io::tx::durability_mode) FAST_IO_HERBCEPTIONS_THROWS
{
	raise_nt_error(0xC00000BBu); // STATUS_NOT_SUPPORTED
}

template <nt_family family, ::std::integral ch_type>
inline void scatter_atomic_pwrite_all_bytes_define(
	basic_nt_family_io_observer<family, ch_type>, ::fast_io::io_scatter_t const *, ::std::size_t,
	::fast_io::intfpos_t, ::fast_io::seekdir, ::fast_io::tx::durability_mode) FAST_IO_HERBCEPTIONS_THROWS
{
	raise_nt_error(0xC00000BBu); // STATUS_NOT_SUPPORTED
}

template <win32_family family, ::std::integral ch_type>
[[nodiscard]] inline ::fast_io::tx::atomic_write_granularity
atomic_write_granularity_define(basic_win32_family_io_observer<family, ch_type>) noexcept
{
	return {0u, 0u, 0u, 4096u, 0u, false};
}

template <win32_family family, ::std::integral ch_type>
inline void device_sync_define(basic_win32_family_io_observer<family, ch_type> wiob,
							   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if (dm == ::fast_io::tx::durability_mode::none)
	{
		return;
	}
	if (dm == ::fast_io::tx::durability_mode::pmem_persist)
	{
		::fast_io::details::tx_isa::isa_memory_persist_fence();
		return;
	}
	if (dm == ::fast_io::tx::durability_mode::data_only)
	{
		::fast_io::win32::details::win32_data_sync_impl(wiob.handle, data_sync_flags::file_data_sync_only);
		return;
	}
	::fast_io::win32::details::win32_flush_impl(wiob.handle);
}

template <win32_family family, ::std::integral ch_type>
inline void device_sync_range_define(basic_win32_family_io_observer<family, ch_type> wiob, ::fast_io::intfpos_t off,
									 ::fast_io::seekdir sdir, ::std::size_t bytes,
									 ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const resolved{static_cast<::fast_io::intfpos_t>(
		::fast_io::win32::nt::details::nt_resolve_positioned_offset_impl<false>(wiob.handle, off, sdir))};
	(void)::fast_io::details::positioned_offset_add(resolved, bytes);
	if (bytes != 0u)
	{
		device_sync_define(wiob, dm);
	}
}

template <win32_family family, ::std::integral ch_type>
inline void durable_pwrite_all_bytes_define(
	basic_win32_family_io_observer<family, ch_type> wiob, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::decay::pwrite_all_bytes_decay_dispatch(wiob, first, last, off, sdir);
	device_sync_define(wiob, dm);
}

template <win32_family family, ::std::integral ch_type>
inline void durable_scatter_pwrite_all_bytes_define(
	basic_win32_family_io_observer<family, ch_type> wiob, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::decay::scatter_pwrite_all_bytes_decay_dispatch(wiob, scs, n, off, sdir);
	device_sync_define(wiob, dm);
}

template <win32_family family, ::std::integral ch_type>
inline void atomic_pwrite_all_bytes_define(
	basic_win32_family_io_observer<family, ch_type>, ::std::byte const *, ::std::byte const *,
	::fast_io::intfpos_t, ::fast_io::seekdir, ::fast_io::tx::durability_mode) FAST_IO_HERBCEPTIONS_THROWS
{
	raise_win32_error(50u); // ERROR_NOT_SUPPORTED
}

template <win32_family family, ::std::integral ch_type>
inline void scatter_atomic_pwrite_all_bytes_define(
	basic_win32_family_io_observer<family, ch_type>, ::fast_io::io_scatter_t const *, ::std::size_t,
	::fast_io::intfpos_t, ::fast_io::seekdir, ::fast_io::tx::durability_mode) FAST_IO_HERBCEPTIONS_THROWS
{
	raise_win32_error(50u); // ERROR_NOT_SUPPORTED
}

#if defined(_WIN32) && !defined(__CYGWIN__)
template <posix_family family, ::std::integral ch_type>
[[nodiscard]] inline ::fast_io::tx::atomic_write_granularity
atomic_write_granularity_define(basic_posix_family_io_observer<family, ch_type> piob) noexcept
{
	return atomic_write_granularity_define(static_cast<basic_win32_io_observer<ch_type>>(piob));
}

template <posix_family family, ::std::integral ch_type>
inline void device_sync_define(basic_posix_family_io_observer<family, ch_type> piob,
							   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	device_sync_define(static_cast<basic_win32_io_observer<ch_type>>(piob), dm);
}

template <posix_family family, ::std::integral ch_type>
inline void device_sync_range_define(basic_posix_family_io_observer<family, ch_type> piob, ::fast_io::intfpos_t off,
									 ::fast_io::seekdir sdir, ::std::size_t bytes,
									 ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	device_sync_range_define(static_cast<basic_win32_io_observer<ch_type>>(piob), off, sdir, bytes, dm);
}

template <posix_family family, ::std::integral ch_type>
inline void durable_pwrite_all_bytes_define(
	basic_posix_family_io_observer<family, ch_type> piob, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	durable_pwrite_all_bytes_define(static_cast<basic_win32_io_observer<ch_type>>(piob), first, last, off, sdir, dm);
}

template <posix_family family, ::std::integral ch_type>
inline void durable_scatter_pwrite_all_bytes_define(
	basic_posix_family_io_observer<family, ch_type> piob, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	durable_scatter_pwrite_all_bytes_define(static_cast<basic_win32_io_observer<ch_type>>(piob), scs, n, off, sdir, dm);
}

template <posix_family family, ::std::integral ch_type>
inline void atomic_pwrite_all_bytes_define(
	basic_posix_family_io_observer<family, ch_type> piob, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	atomic_pwrite_all_bytes_define(static_cast<basic_win32_io_observer<ch_type>>(piob), first, last, off, sdir, dm);
}

template <posix_family family, ::std::integral ch_type>
inline void scatter_atomic_pwrite_all_bytes_define(
	basic_posix_family_io_observer<family, ch_type> piob, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	scatter_atomic_pwrite_all_bytes_define(static_cast<basic_win32_io_observer<ch_type>>(piob), scs, n, off, sdir, dm);
}
#endif

#endif

// ============================================================================
// 3. Hosted Bounded File Regions & Mapped Region File Writers
// ============================================================================

template <typename Obs, bool Readable>
[[nodiscard]] inline ::fast_io::tx::atomic_write_granularity
atomic_write_granularity_define(basic_file_region<Obs, Readable, true> const &reg) noexcept
	requires requires(Obs o) { { atomic_write_granularity_define(o) } noexcept; }
{
	return atomic_write_granularity_define(reg.native_observer());
}

template <typename Obs, bool Readable>
inline void atomic_rwrite_all_bytes_define(
	basic_file_region<Obs, Readable, true> &reg, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
	::std::byte const *first, ::std::byte const *last, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
	requires ::fast_io::tx::atomic_positioned_output_device<Obs>
{
	::std::size_t const resolved_off{::fast_io::details::resolve_region_raw_offset(reg.size(), off, sdir)};
	::std::size_t const len{static_cast<::std::size_t>(last - first)};
	::fast_io::intfpos_t const abs_off{reg.translate_offset_checked(resolved_off, len)};
	auto obs{reg.native_observer()};
	atomic_pwrite_all_bytes_define(obs, first, last, abs_off, ::fast_io::seekdir::beg, dm);
}

template <typename Obs, bool Readable>
inline void device_sync_define(basic_file_region<Obs, Readable, true> &reg,
							   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
	requires ::fast_io::tx::durable_sync_device<Obs>
{
	auto obs{reg.native_observer()};
	if constexpr (::fast_io::tx::range_durable_device<Obs>)
	{
		device_sync_range_define(
			obs, static_cast<::fast_io::intfpos_t>(reg.file_offset()), ::fast_io::seekdir::beg, reg.size(), dm);
	}
	else
	{
		device_sync_define(obs, dm);
	}
}

#if !defined(_WIN32) && !defined(__wasi__) && !defined(__MSDOS__)
inline void device_sync_define(posix_region_file_writer &w, ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if (dm == ::fast_io::tx::durability_mode::none)
	{
		return;
	}
	if (dm == ::fast_io::tx::durability_mode::pmem_persist)
	{
		if (w.data() != nullptr && w.size() != 0u)
		{
			::fast_io::details::tx_isa::isa_persist_memory(w.data(), w.size());
		}
		return;
	}
	if (w.is_shared_file_mapping() && w.data() != nullptr && w.size() != 0u)
	{
#if defined(MS_SYNC)
		if (::fast_io::noexcept_call(::msync, w.data(), w.size(), MS_SYNC) != 0)
		{
			::fast_io::raise_posix_error();
		}
#endif
	}
	if (w.native_handle() != -1)
	{
		details::tx_os::posix_fd_sync_impl(w.native_handle(), dm);
	}
}
#endif

#if defined(_WIN32) || defined(__CYGWIN__)
template <nt_family family>
inline void device_sync_define(nt_family_region_file_writer<family> &w,
							   ::fast_io::tx::durability_mode dm) FAST_IO_HERBCEPTIONS_THROWS
{
	if (dm == ::fast_io::tx::durability_mode::none)
	{
		return;
	}
	if (dm == ::fast_io::tx::durability_mode::pmem_persist)
	{
		if (w.data() != nullptr && w.size() != 0u)
		{
			::fast_io::details::tx_isa::isa_persist_memory(w.data(), w.size());
		}
		return;
	}
	if (w.data() != nullptr && w.size() != 0u)
	{
		void *base{w.data()};
		::std::size_t region_sz{w.size()};
		::fast_io::win32::nt::io_status_block isb{};
		auto const st{::fast_io::win32::nt::nt_flush_virtual_memory<family == nt_family::zw>(
			reinterpret_cast<void *>(static_cast<::std::ptrdiff_t>(-1)),
			__builtin_addressof(base), __builtin_addressof(region_sz), __builtin_addressof(isb))};
		if (st != 0u) [[unlikely]]
		{
			raise_nt_error(st);
		}
	}
	if (w.native_handle() != nullptr)
	{
		device_sync_define(basic_nt_family_io_observer<family, char>{w.native_handle()}, dm);
	}
}
#endif

template <typename RegionWriter>
	requires(::std::same_as<RegionWriter, allocation_region_file_writer>
#if !defined(_WIN32) && !defined(__wasi__) && !defined(__MSDOS__)
			 || ::std::same_as<RegionWriter, posix_region_file_writer>
#endif
#if defined(_WIN32) || defined(__CYGWIN__)
			 || ::std::same_as<RegionWriter, nt_region_file_writer> ||
			 ::std::same_as<RegionWriter, zw_region_file_writer>
#endif
			 )
inline void region_persist_define(
	RegionWriter &w, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t len) noexcept
{
	if (w.data() == nullptr)
	{
		return;
	}
	::std::size_t const rsize{w.size()};
	::std::size_t resolved_off{};
	if (sdir == ::fast_io::seekdir::beg)
	{
		if (off < 0 || static_cast<::std::uintmax_t>(off) > static_cast<::std::uintmax_t>(rsize))
		{
			return;
		}
		resolved_off = static_cast<::std::size_t>(off);
	}
	else if (sdir == ::fast_io::seekdir::end)
	{
		if (off > 0)
		{
			return;
		}
		::std::uintmax_t const back{off == 0 ? 0u : static_cast<::std::uintmax_t>(-(off + 1)) + 1u};
		if (back > static_cast<::std::uintmax_t>(rsize))
		{
			return;
		}
		resolved_off = rsize - static_cast<::std::size_t>(back);
	}
	else
	{
		return;
	}
	if (len <= rsize - resolved_off)
	{
		::fast_io::details::tx_isa::isa_persist_memory(w.data() + resolved_off, len);
	}
}

} // namespace fast_io
