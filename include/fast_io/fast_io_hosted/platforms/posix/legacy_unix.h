#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <errno.h>

#if __has_include(<fcntl.h>)
#include <fcntl.h>
#endif
#if __has_include(<sys/types.h>)
#include <sys/types.h>
#endif
#if __has_include(<sys/stat.h>)
#include <sys/stat.h>
#endif
#if __has_include(<unistd.h>)
#include <unistd.h>
#endif
#if __has_include(<sys/time.h>)
#include <sys/time.h>
#endif
#if __has_include(<utime.h>)
#include <utime.h>
#endif
#if __has_include(<dirent.h>)
#include <dirent.h>
#endif
#if __has_include(<stdio.h>)
#include <stdio.h>
#endif

#if defined(FAST_IO_SIMULATE_HPUX) || defined(FAST_IO_SIMULATE_AIX) || defined(FAST_IO_SIMULATE_ZOS) || \
	defined(FAST_IO_SIMULATE_SOLARIS_LEGACY) || defined(FAST_IO_SIMULATE_UNIX_V7)
#ifndef FAST_IO_SIMULATE_LEGACY_UNIX
#define FAST_IO_SIMULATE_LEGACY_UNIX 1
#endif
#endif

#if (!defined(_WIN32) || defined(__WINE__)) && !defined(__MSDOS__) && !defined(__DJGPP__) && !defined(__wasi__) && \
	(!defined(__NEWLIB__) || defined(__CYGWIN__)) && !defined(_PICOLIBC__)

#if defined(FAST_IO_SIMULATE_LEGACY_UNIX) || !defined(AT_FDCWD) || defined(__hpux) ||                    \
	(defined(_AIX) && !defined(_AIX71)) || defined(__MVS__) || defined(__HOS_MVS__) || defined(__sgi) || \
	defined(__osf__) || defined(_SCO_DS) || defined(__minix) || defined(__UNIX_V7__)
#ifndef FAST_IO_LEGACY_UNIX_NO_AT
#define FAST_IO_LEGACY_UNIX_NO_AT 1
#endif
#endif

#if (defined(__sun) || defined(__SVR4) || defined(__svr4__)) && !defined(FAST_IO_LEGACY_UNIX_NO_AT) && \
	(!defined(_POSIX_C_SOURCE) || (_POSIX_C_SOURCE - 0) < 200809L)
#ifndef FAST_IO_LEGACY_UNIX_PARTIAL_AT
#define FAST_IO_LEGACY_UNIX_PARTIAL_AT 1
#endif
#endif

#if defined(FAST_IO_LEGACY_UNIX_NO_AT) || defined(FAST_IO_LEGACY_UNIX_PARTIAL_AT) || \
	(defined(__APPLE__) && defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__) && \
	 __ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__ < 101000)
#ifndef FAST_IO_LEGACY_UNIX_TRACK_DIRFD
#define FAST_IO_LEGACY_UNIX_TRACK_DIRFD 1
#endif
#endif

#if defined(FAST_IO_SIMULATE_LEGACY_UNIX) || defined(__MVS__) || defined(__HOS_MVS__) || defined(__sgi) || \
	defined(__osf__) || defined(__hpux) || (defined(_AIX) && !defined(_AIX71)) || defined(_SCO_DS) ||      \
	defined(__UNIX_V7__)
#ifndef FAST_IO_LEGACY_UNIX_NO_FDOPENDIR
#define FAST_IO_LEGACY_UNIX_NO_FDOPENDIR 1
#endif
#endif

#if defined(FAST_IO_SIMULATE_LEGACY_UNIX) || defined(__hpux) || defined(__sun) || defined(__MVS__) || \
	defined(__HOS_MVS__) || defined(__sgi) || defined(_SCO_DS) || defined(__UNIX_V7__)
#ifndef FAST_IO_LEGACY_UNIX_NO_D_TYPE
#define FAST_IO_LEGACY_UNIX_NO_D_TYPE 1
#endif
#endif

#if defined(FAST_IO_SIMULATE_LEGACY_UNIX) || defined(__hpux) || defined(_AIX) || defined(__MVS__) ||    \
	defined(__HOS_MVS__) || defined(__sgi) || defined(__osf__) || defined(__sun) || defined(__QNX__) || \
	defined(__minix) || defined(_SCO_DS) || defined(__UNIX_V7__)
#ifndef FAST_IO_LEGACY_UNIX_NO_PREADV
#define FAST_IO_LEGACY_UNIX_NO_PREADV 1
#endif
#endif

#if defined(FAST_IO_SIMULATE_UNIX_V7) || defined(__UNIX_V7__)
#ifndef FAST_IO_LEGACY_UNIX_NO_PREAD
#define FAST_IO_LEGACY_UNIX_NO_PREAD 1
#endif
#ifndef FAST_IO_LEGACY_UNIX_NO_READV
#define FAST_IO_LEGACY_UNIX_NO_READV 1
#endif
#ifndef FAST_IO_LEGACY_UNIX_V7_PRIMITIVES
#define FAST_IO_LEGACY_UNIX_V7_PRIMITIVES 1
#endif
#endif

#endif

namespace fast_io::details::legacy_unix
{

inline constexpr int legacy_at_fdcwd_value{
#if defined(AT_FDCWD)
	AT_FDCWD
#else
	-100
#endif
};

inline constexpr int legacy_at_eaccess_flag{
#if defined(AT_EACCESS) && (AT_EACCESS != 0)
	AT_EACCESS
#else
	0x100
#endif
};

inline constexpr int legacy_at_symlink_nofollow_flag{
#if defined(AT_SYMLINK_NOFOLLOW) && (AT_SYMLINK_NOFOLLOW != 0)
	AT_SYMLINK_NOFOLLOW
#else
	0x200
#endif
};

inline constexpr int legacy_at_removedir_flag{
#if defined(AT_REMOVEDIR) && (AT_REMOVEDIR != 0)
	AT_REMOVEDIR
#else
	0x400
#endif
};

inline constexpr int legacy_at_no_automount_flag{
#if defined(AT_NO_AUTOMOUNT) && (AT_NO_AUTOMOUNT != 0)
	AT_NO_AUTOMOUNT
#else
	0x800
#endif
};

inline constexpr int legacy_at_empty_path_flag{
#if defined(AT_EMPTY_PATH) && (AT_EMPTY_PATH != 0)
	AT_EMPTY_PATH
#else
	0x1000
#endif
};

inline constexpr long legacy_utime_now_nsec{
#if defined(UTIME_NOW)
	UTIME_NOW
#else
	((1L << 30) - 1L)
#endif
};

inline constexpr long legacy_utime_omit_nsec{
#if defined(UTIME_OMIT)
	UTIME_OMIT
#else
	((1L << 30) - 2L)
#endif
};

inline constexpr int legacy_synthetic_o_directory{
#if defined(O_DIRECTORY)
	(static_cast<int>(O_DIRECTORY) != 0 ? static_cast<int>(O_DIRECTORY) : 0x20000000)
#else
	0x20000000
#endif
};

inline constexpr int legacy_synthetic_o_cloexec{
#if defined(O_CLOEXEC)
	(static_cast<int>(O_CLOEXEC) != 0 ? static_cast<int>(O_CLOEXEC) : 0x40000000)
#else
	0x40000000
#endif
};

inline constexpr int legacy_synthetic_o_nofollow{
#if defined(O_NOFOLLOW) && (O_NOFOLLOW != 0)
	O_NOFOLLOW
#else
	0x10000000
#endif
};

struct legacy_spinlock
{
	::std::atomic_flag flag = ATOMIC_FLAG_INIT;

	inline void lock() noexcept
	{
		while (flag.test_and_set(::std::memory_order_acquire))
		{
			while (flag.test(::std::memory_order_relaxed))
			{
#if defined(__x86_64__) || defined(__i386__)
				__builtin_ia32_pause();
#elif defined(__aarch64__)
				__asm__ __volatile__("yield" ::: "memory");
#endif
			}
		}
	}

	inline void unlock() noexcept
	{
		flag.clear(::std::memory_order_release);
	}
};

struct legacy_spinlock_guard
{
	legacy_spinlock &mtx;
	inline explicit legacy_spinlock_guard(legacy_spinlock &m) noexcept : mtx(m)
	{
		mtx.lock();
	}
	inline legacy_spinlock_guard(legacy_spinlock_guard const &) = delete;
	inline legacy_spinlock_guard &operator=(legacy_spinlock_guard const &) = delete;
	inline ~legacy_spinlock_guard()
	{
		mtx.unlock();
	}
};

struct legacy_path_buffer
{
	static inline constexpr ::std::size_t inline_capacity{4096u};
	char inline_buf[inline_capacity];
	char *ptr{};
	::std::size_t len{};
	bool heap_allocated{};

	inline legacy_path_buffer() noexcept : ptr(inline_buf), len(0u), heap_allocated(false)
	{
		inline_buf[0] = '\0';
	}
	inline legacy_path_buffer(legacy_path_buffer const &) = delete;
	inline legacy_path_buffer &operator=(legacy_path_buffer const &) = delete;

	inline ~legacy_path_buffer()
	{
		if (heap_allocated && ptr != nullptr)
		{
			::fast_io::native_global_allocator::deallocate(ptr);
		}
	}

	inline bool reserve_exact(::std::size_t needed_chars) noexcept
	{
		if (needed_chars + 1u <= inline_capacity)
		{
			if (heap_allocated && ptr != nullptr)
			{
				::fast_io::native_global_allocator::deallocate(ptr);
				heap_allocated = false;
			}
			ptr = inline_buf;
			return true;
		}
		char *mem{static_cast<char *>(::fast_io::native_global_allocator::allocate(needed_chars + 1u))};
		if (mem == nullptr)
		{
			errno = ENOMEM;
			return false;
		}
		if (heap_allocated && ptr != nullptr)
		{
			::fast_io::native_global_allocator::deallocate(ptr);
		}
		ptr = mem;
		heap_allocated = true;
		return true;
	}

	inline char const *c_str() const noexcept
	{
		return ptr;
	}
};

inline ::std::size_t legacy_cstr_len(char const *s) noexcept
{
	if (s == nullptr)
	{
		return 0u;
	}
	::std::size_t n{};
	while (s[n] != '\0')
	{
		++n;
	}
	return n;
}

inline char *legacy_dup_string(char const *s, ::std::size_t n) noexcept
{
	char *p{static_cast<char *>(::fast_io::native_global_allocator::allocate(n + 1u))};
	if (p == nullptr)
	{
		return nullptr;
	}
	if (n != 0u)
	{
		__builtin_memcpy(p, s, n);
	}
	p[n] = '\0';
	return p;
}

#if (!defined(_WIN32) || defined(__WINE__)) && !defined(__MSDOS__) && !defined(__DJGPP__) && !defined(__wasi__)

struct legacy_fd_entry
{
	int fd{-1};
	char *path{};
	::std::size_t len{};
};

struct legacy_dirp_entry
{
	void *dirp{};
	int owned_fd{-1};
};

class legacy_dirfd_registry_table
{
public:
	legacy_spinlock lock{};
	legacy_fd_entry *entries{};
	::std::size_t capacity{};
	legacy_dirp_entry *dir_entries{};
	::std::size_t dir_capacity{};

	inline bool ensure_fd_slot(int fd) noexcept
	{
		if (fd < 0)
		{
			return false;
		}
		::std::size_t const ufd{static_cast<::std::size_t>(fd)};
		if (ufd < capacity)
		{
			return true;
		}
		::std::size_t new_cap{capacity == 0u ? 128u : capacity * 2u};
		while (new_cap <= ufd)
		{
			new_cap *= 2u;
		}
		auto *new_arr{static_cast<legacy_fd_entry *>(
			::fast_io::native_global_allocator::allocate(new_cap * sizeof(legacy_fd_entry)))};
		if (new_arr == nullptr)
		{
			return false;
		}
		for (::std::size_t i{}; i != new_cap; ++i)
		{
			new_arr[i] = {-1, nullptr, 0u};
		}
		if (entries != nullptr)
		{
			for (::std::size_t i{}; i != capacity; ++i)
			{
				new_arr[i] = entries[i];
			}
			::fast_io::native_global_allocator::deallocate(entries);
		}
		entries = new_arr;
		capacity = new_cap;
		return true;
	}

	inline void set_fd_path_unlocked(int fd, char const *path_str, ::std::size_t path_len) noexcept
	{
		if (!ensure_fd_slot(fd))
		{
			return;
		}
		::std::size_t const ufd{static_cast<::std::size_t>(fd)};
		char *copy{legacy_dup_string(path_str, path_len)};
		if (copy == nullptr)
		{
			return;
		}
		if (entries[ufd].path != nullptr)
		{
			::fast_io::native_global_allocator::deallocate(entries[ufd].path);
		}
		entries[ufd].fd = fd;
		entries[ufd].path = copy;
		entries[ufd].len = path_len;
	}

	inline void erase_fd_unlocked(int fd) noexcept
	{
		if (fd < 0 || static_cast<::std::size_t>(fd) >= capacity)
		{
			return;
		}
		::std::size_t const ufd{static_cast<::std::size_t>(fd)};
		if (entries[ufd].path != nullptr)
		{
			::fast_io::native_global_allocator::deallocate(entries[ufd].path);
			entries[ufd].path = nullptr;
		}
		entries[ufd].fd = -1;
		entries[ufd].len = 0u;
	}

	inline void dup_fd_unlocked(int oldfd, int newfd) noexcept
	{
		if (oldfd == newfd || newfd < 0)
		{
			return;
		}
		if (oldfd >= 0 && static_cast<::std::size_t>(oldfd) < capacity &&
			entries[static_cast<::std::size_t>(oldfd)].path != nullptr)
		{
			auto const &src{entries[static_cast<::std::size_t>(oldfd)]};
			set_fd_path_unlocked(newfd, src.path, src.len);
		}
		else
		{
			erase_fd_unlocked(newfd);
		}
	}

	inline bool copy_fd_path_unlocked(int fd, legacy_path_buffer &out) const noexcept
	{
		if (fd < 0 || static_cast<::std::size_t>(fd) >= capacity)
		{
			return false;
		}
		auto const &ent{entries[static_cast<::std::size_t>(fd)]};
		if (ent.path == nullptr)
		{
			return false;
		}
		if (!out.reserve_exact(ent.len))
		{
			return false;
		}
		if (ent.len != 0u)
		{
			__builtin_memcpy(out.ptr, ent.path, ent.len);
		}
		out.ptr[ent.len] = '\0';
		out.len = ent.len;
		return true;
	}

	inline bool register_dirp_unlocked(void *dirp, int owned_fd) noexcept
	{
		if (dirp == nullptr)
		{
			return false;
		}
		for (::std::size_t i{}; i != dir_capacity; ++i)
		{
			if (dir_entries[i].dirp == nullptr)
			{
				dir_entries[i].dirp = dirp;
				dir_entries[i].owned_fd = owned_fd;
				return true;
			}
		}
		::std::size_t const new_cap{dir_capacity == 0u ? 64u : dir_capacity * 2u};
		auto *new_arr{static_cast<legacy_dirp_entry *>(
			::fast_io::native_global_allocator::allocate(new_cap * sizeof(legacy_dirp_entry)))};
		if (new_arr == nullptr)
		{
			return false;
		}
		for (::std::size_t i{}; i != new_cap; ++i)
		{
			new_arr[i] = {nullptr, -1};
		}
		if (dir_entries != nullptr)
		{
			for (::std::size_t i{}; i != dir_capacity; ++i)
			{
				new_arr[i] = dir_entries[i];
			}
			::fast_io::native_global_allocator::deallocate(dir_entries);
		}
		new_arr[dir_capacity] = {dirp, owned_fd};
		dir_entries = new_arr;
		dir_capacity = new_cap;
		return true;
	}

	inline int find_dirp_fd_unlocked(void *dirp) const noexcept
	{
		if (dirp == nullptr)
		{
			return -1;
		}
		for (::std::size_t i{}; i != dir_capacity; ++i)
		{
			if (dir_entries[i].dirp == dirp)
			{
				return dir_entries[i].owned_fd;
			}
		}
		return -1;
	}

	inline int take_dirp_fd_unlocked(void *dirp) noexcept
	{
		if (dirp == nullptr)
		{
			return -1;
		}
		for (::std::size_t i{}; i != dir_capacity; ++i)
		{
			if (dir_entries[i].dirp == dirp)
			{
				int const fd{dir_entries[i].owned_fd};
				dir_entries[i].dirp = nullptr;
				dir_entries[i].owned_fd = -1;
				return fd;
			}
		}
		return -1;
	}
};

inline legacy_dirfd_registry_table &global_legacy_dirfd_registry() noexcept
{
	static legacy_dirfd_registry_table table{};
	return table;
}

inline legacy_spinlock &global_legacy_pread_lock() noexcept
{
	static legacy_spinlock mtx{};
	return mtx;
}

inline bool probe_os_fd_path_fallback(int fd, [[maybe_unused]] legacy_path_buffer &out) noexcept
{
	if (fd < 0)
	{
		return false;
	}
#if defined(F_GETPATH) && defined(PATH_MAX)
	if (out.reserve_exact(PATH_MAX))
	{
		if (::fcntl(fd, F_GETPATH, out.ptr) != -1)
		{
			out.len = legacy_cstr_len(out.ptr);
			return true;
		}
	}
#endif
#if !defined(FAST_IO_SIMULATE_UNIX_V7) && !defined(__UNIX_V7__)
	// Probe /proc/self/fd/<fd> (Linux, Solaris/procfs, QNX, AIX procfs) if mounted and readable.
	char proc_link[64]{"/proc/self/fd/"};
	::std::size_t pos{14u};
	unsigned int u{static_cast<unsigned int>(fd)};
	char rev[16];
	::std::size_t rlen{};
	do
	{
		rev[rlen++] = static_cast<char>('0' + (u % 10u));
		u /= 10u;
	} while (u != 0u);
	while (rlen != 0u)
	{
		proc_link[pos++] = rev[--rlen];
	}
	proc_link[pos] = '\0';
	if (out.reserve_exact(4095u))
	{
		auto const n{::readlink(proc_link, out.ptr, 4095u)};
		if (n > 0 && n < 4095)
		{
			out.ptr[n] = '\0';
			out.len = static_cast<::std::size_t>(n);
			return true;
		}
	}
#endif
	return false;
}

inline bool join_base_and_rel(char const *base, ::std::size_t base_len, char const *rel, ::std::size_t rel_len,
							  legacy_path_buffer &out) noexcept
{
	while (base_len > 1u && base[base_len - 1u] == '/')
	{
		--base_len;
	}
	if (rel_len == 0u || (rel_len == 1u && rel[0] == '.'))
	{
		if (!out.reserve_exact(base_len))
		{
			return false;
		}
		__builtin_memcpy(out.ptr, base, base_len);
		out.ptr[base_len] = '\0';
		out.len = base_len;
		return true;
	}
	bool const base_is_root{(base_len == 1u && base[0] == '/')};
	::std::size_t const total{base_len + (base_is_root ? 0u : 1u) + rel_len};
	if (!out.reserve_exact(total))
	{
		return false;
	}
	__builtin_memcpy(out.ptr, base, base_len);
	::std::size_t off{base_len};
	if (!base_is_root)
	{
		out.ptr[off++] = '/';
	}
	__builtin_memcpy(out.ptr + off, rel, rel_len);
	out.ptr[total] = '\0';
	out.len = total;
	return true;
}

inline bool resolve_at_path(int dirfd, char const *pathname, legacy_path_buffer &out, bool allow_empty = false) noexcept
{
	if (pathname == nullptr)
	{
		errno = EFAULT;
		return false;
	}
	::std::size_t const plen{legacy_cstr_len(pathname)};
	if (plen == 0u)
	{
		if (!allow_empty)
		{
			errno = ENOENT;
			return false;
		}
		if (dirfd == legacy_at_fdcwd_value)
		{
			if (!out.reserve_exact(1u))
			{
				return false;
			}
			out.ptr[0] = '.';
			out.ptr[1] = '\0';
			out.len = 1u;
			return true;
		}
		auto &reg{global_legacy_dirfd_registry()};
		{
			legacy_spinlock_guard guard(reg.lock);
			if (reg.copy_fd_path_unlocked(dirfd, out))
			{
				return true;
			}
		}
		if (probe_os_fd_path_fallback(dirfd, out))
		{
			return true;
		}
		errno = EBADF;
		return false;
	}
	if (pathname[0] == '/' || dirfd == legacy_at_fdcwd_value)
	{
		if (!out.reserve_exact(plen))
		{
			return false;
		}
		__builtin_memcpy(out.ptr, pathname, plen);
		out.ptr[plen] = '\0';
		out.len = plen;
		return true;
	}
	if (dirfd < 0)
	{
		errno = EBADF;
		return false;
	}
	struct stat dst{};
	if (::fstat(dirfd, __builtin_addressof(dst)) != 0)
	{
		return false;
	}
	if (!S_ISDIR(dst.st_mode))
	{
		errno = ENOTDIR;
		return false;
	}
	legacy_path_buffer base_buf{};
	bool found{};
	{
		auto &reg{global_legacy_dirfd_registry()};
		legacy_spinlock_guard guard(reg.lock);
		found = reg.copy_fd_path_unlocked(dirfd, base_buf);
	}
	if (!found)
	{
		found = probe_os_fd_path_fallback(dirfd, base_buf);
	}
	if (!found)
	{
		errno = EBADF;
		return false;
	}
	return join_base_and_rel(base_buf.ptr, base_buf.len, pathname, plen, out);
}

inline void register_opened_fd_path(int fd, char const *resolved_path) noexcept
{
	if (fd < 0 || resolved_path == nullptr)
	{
		return;
	}
	::std::size_t const rlen{legacy_cstr_len(resolved_path)};
	if (rlen == 0u)
	{
		return;
	}
	legacy_path_buffer abs_buf{};
	char const *store_ptr{resolved_path};
	::std::size_t store_len{rlen};
	if (resolved_path[0] != '/')
	{
		char cwd_buf[4096];
		if (::getcwd(cwd_buf, sizeof(cwd_buf)) != nullptr)
		{
			if (join_base_and_rel(cwd_buf, legacy_cstr_len(cwd_buf), resolved_path, rlen, abs_buf))
			{
				store_ptr = abs_buf.ptr;
				store_len = abs_buf.len;
			}
		}
	}
	auto &reg{global_legacy_dirfd_registry()};
	legacy_spinlock_guard guard(reg.lock);
	reg.set_fd_path_unlocked(fd, store_ptr, store_len);
}

inline void notify_fd_dup(int oldfd, int newfd) noexcept
{
#if defined(FAST_IO_LEGACY_UNIX_TRACK_DIRFD) || defined(FAST_IO_LEGACY_UNIX_NO_FDOPENDIR)
	auto &reg{global_legacy_dirfd_registry()};
	legacy_spinlock_guard guard(reg.lock);
	reg.dup_fd_unlocked(oldfd, newfd);
#else
	(void)oldfd;
	(void)newfd;
#endif
}

inline void notify_fd_close(int fd) noexcept
{
#if defined(FAST_IO_LEGACY_UNIX_TRACK_DIRFD) || defined(FAST_IO_LEGACY_UNIX_NO_FDOPENDIR)
	auto &reg{global_legacy_dirfd_registry()};
	legacy_spinlock_guard guard(reg.lock);
	reg.erase_fd_unlocked(fd);
#else
	(void)fd;
#endif
}

#if __has_include(<dirent.h>)
inline DIR *legacy_fdopendir(int fd) noexcept
{
	if (fd < 0)
	{
		errno = EBADF;
		return nullptr;
	}
	struct stat st{};
	if (::fstat(fd, __builtin_addressof(st)) != 0)
	{
		return nullptr;
	}
	if (!S_ISDIR(st.st_mode))
	{
		errno = ENOTDIR;
		return nullptr;
	}
	legacy_path_buffer path_buf{};
	bool found{};
	{
		auto &reg{global_legacy_dirfd_registry()};
		legacy_spinlock_guard guard(reg.lock);
		found = reg.copy_fd_path_unlocked(fd, path_buf);
	}
	if (!found)
	{
		found = probe_os_fd_path_fallback(fd, path_buf);
	}
	if (!found)
	{
		errno = EBADF;
		return nullptr;
	}
	DIR *dp{::opendir(path_buf.c_str())};
	if (dp == nullptr)
	{
		return nullptr;
	}
	auto &reg{global_legacy_dirfd_registry()};
	legacy_spinlock_guard guard(reg.lock);
	if (!reg.register_dirp_unlocked(dp, fd))
	{
		::closedir(dp);
		errno = ENOMEM;
		return nullptr;
	}
	return dp;
}

template <typename DirType>
inline int legacy_extract_dir_struct_fd(DirType *dp) noexcept
{
	if constexpr (requires(DirType *d) { dirfd(d); })
	{
		return dirfd(dp);
	}
	else if constexpr (requires(DirType *d) { d->dd_fd; })
	{
		return dp->dd_fd;
	}
	else if constexpr (requires(DirType *d) { d->__dd_fd; })
	{
		return dp->__dd_fd;
	}
	else if constexpr (requires(DirType *d) { d->d_fd; })
	{
		return dp->d_fd;
	}
	else
	{
		return -1;
	}
}

inline int legacy_dirp_to_fd(DIR *dp) noexcept
{
	if (dp == nullptr)
	{
		return -1;
	}
	{
		auto &reg{global_legacy_dirfd_registry()};
		legacy_spinlock_guard guard(reg.lock);
		int const tracked{reg.find_dirp_fd_unlocked(dp)};
		if (tracked != -1)
		{
			return tracked;
		}
	}
	return legacy_extract_dir_struct_fd(dp);
}

inline int legacy_closedir(DIR *dp) noexcept
{
	if (dp == nullptr)
	{
		errno = EBADF;
		return -1;
	}
	int owned_fd{-1};
	{
		auto &reg{global_legacy_dirfd_registry()};
		legacy_spinlock_guard guard(reg.lock);
		owned_fd = reg.take_dirp_fd_unlocked(dp);
		if (owned_fd != -1)
		{
			reg.erase_fd_unlocked(owned_fd);
		}
	}
	int const ret{::closedir(dp)};
	if (owned_fd != -1)
	{
		::close(owned_fd);
	}
	return ret;
}
#endif

inline int legacy_openat(int dirfd, char const *pathname, int flags, mode_t mode) noexcept
{
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, false))
	{
		return -1;
	}
	[[maybe_unused]] bool const want_directory{(flags & legacy_synthetic_o_directory) != 0};
	[[maybe_unused]] bool const want_cloexec{(flags & legacy_synthetic_o_cloexec) != 0};
	[[maybe_unused]] bool const want_nofollow{(flags & legacy_synthetic_o_nofollow) != 0};

	int real_flags{flags};
#if !defined(O_DIRECTORY) || defined(FAST_IO_SIMULATE_LEGACY_UNIX)
	real_flags &= ~legacy_synthetic_o_directory;
#endif
#if !defined(O_CLOEXEC) || defined(FAST_IO_SIMULATE_LEGACY_UNIX)
	real_flags &= ~legacy_synthetic_o_cloexec;
#endif
#if !defined(O_NOFOLLOW) || defined(FAST_IO_SIMULATE_LEGACY_UNIX)
	real_flags &= ~legacy_synthetic_o_nofollow;
	if (want_nofollow)
	{
#if defined(S_ISLNK) && !defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES)
		struct stat lst{};
		if (::lstat(resolved.c_str(), __builtin_addressof(lst)) == 0 && S_ISLNK(lst.st_mode))
		{
			errno = ELOOP;
			return -1;
		}
#endif
	}
#endif

	int const fd{::open(resolved.c_str(), real_flags, mode)};
	if (fd < 0)
	{
		return -1;
	}

	struct stat st{};
	bool const have_stat{(::fstat(fd, __builtin_addressof(st)) == 0)};
	if (want_directory)
	{
		if (!have_stat || !S_ISDIR(st.st_mode))
		{
			::close(fd);
			errno = ENOTDIR;
			return -1;
		}
	}

#if defined(F_SETFD) && defined(FD_CLOEXEC)
	if (want_cloexec)
	{
		(void)::fcntl(fd, F_SETFD, FD_CLOEXEC);
	}
#else
	(void)want_cloexec;
#endif

	if (!have_stat || S_ISDIR(st.st_mode))
	{
		register_opened_fd_path(fd, resolved.c_str());
	}
	return fd;
}

inline int legacy_fstatat(int dirfd, char const *pathname, struct stat *buf, int flags) noexcept
{
	if (buf == nullptr)
	{
		errno = EFAULT;
		return -1;
	}
	bool const empty_ok{(flags & legacy_at_empty_path_flag) != 0};
	if (empty_ok && pathname != nullptr && pathname[0] == '\0' && dirfd != legacy_at_fdcwd_value)
	{
		return ::fstat(dirfd, buf);
	}
	int const allowed{legacy_at_symlink_nofollow_flag | legacy_at_no_automount_flag | legacy_at_empty_path_flag};
	if ((flags & ~allowed) != 0)
	{
		errno = EINVAL;
		return -1;
	}
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, empty_ok))
	{
		return -1;
	}
	if ((flags & legacy_at_symlink_nofollow_flag) != 0)
	{
#if !defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES)
		return ::lstat(resolved.c_str(), buf);
#else
		return ::stat(resolved.c_str(), buf);
#endif
	}
	return ::stat(resolved.c_str(), buf);
}

inline int legacy_faccessat(int dirfd, char const *pathname, int mode, int flags) noexcept
{
	int const allowed{legacy_at_eaccess_flag | legacy_at_symlink_nofollow_flag};
	if ((flags & ~allowed) != 0)
	{
		errno = EINVAL;
		return -1;
	}
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, false))
	{
		return -1;
	}
	return ::access(resolved.c_str(), mode);
}

inline int legacy_fchmodat(int dirfd, char const *pathname, mode_t mode, int flags) noexcept
{
	if ((flags & ~legacy_at_symlink_nofollow_flag) != 0)
	{
		errno = EINVAL;
		return -1;
	}
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, false))
	{
		return -1;
	}
	if ((flags & legacy_at_symlink_nofollow_flag) != 0)
	{
#if defined(S_ISLNK) && !defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES)
		struct stat lst{};
		if (::lstat(resolved.c_str(), __builtin_addressof(lst)) == 0 && S_ISLNK(lst.st_mode))
		{
			errno = EOPNOTSUPP;
			return -1;
		}
#endif
	}
	return ::chmod(resolved.c_str(), mode);
}

inline int legacy_fchownat(int dirfd, char const *pathname, uid_t owner, gid_t group, int flags) noexcept
{
	bool const empty_ok{(flags & legacy_at_empty_path_flag) != 0};
	if (empty_ok && pathname != nullptr && pathname[0] == '\0' && dirfd != legacy_at_fdcwd_value)
	{
#if !defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES)
		return ::fchown(dirfd, owner, group);
#endif
	}
	int const allowed{legacy_at_symlink_nofollow_flag | legacy_at_empty_path_flag};
	if ((flags & ~allowed) != 0)
	{
		errno = EINVAL;
		return -1;
	}
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, empty_ok))
	{
		return -1;
	}
	if ((flags & legacy_at_symlink_nofollow_flag) != 0)
	{
#if !defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES)
		return ::lchown(resolved.c_str(), owner, group);
#else
		return ::chown(resolved.c_str(), owner, group);
#endif
	}
	return ::chown(resolved.c_str(), owner, group);
}

inline int legacy_utimensat(int dirfd, char const *pathname, struct timespec const *times, int flags) noexcept
{
	if ((flags & ~legacy_at_symlink_nofollow_flag) != 0)
	{
		errno = EINVAL;
		return -1;
	}
	legacy_path_buffer resolved{};
	if (pathname == nullptr)
	{
		if (dirfd == legacy_at_fdcwd_value || !resolve_at_path(dirfd, "", resolved, true))
		{
			errno = EFAULT;
			return -1;
		}
	}
	else if (!resolve_at_path(dirfd, pathname, resolved, false))
	{
		return -1;
	}

	if (times == nullptr)
	{
#if !defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES) && __has_include(<sys/time.h>)
		return ::utimes(resolved.c_str(), nullptr);
#elif __has_include(<utime.h>)
		return ::utime(resolved.c_str(), nullptr);
#else
		errno = ENOSYS;
		return -1;
#endif
	}

	struct stat cur_st{};
	bool have_cur{};
	struct timeval tv[2]{};
	for (::std::size_t i{}; i != 2u; ++i)
	{
		if (times[i].tv_nsec == legacy_utime_now_nsec)
		{
			struct timeval now_tv{};
			(void)::gettimeofday(__builtin_addressof(now_tv), nullptr);
			tv[i] = now_tv;
			continue;
		}
		if (times[i].tv_nsec == legacy_utime_omit_nsec)
		{
			if (!have_cur)
			{
				if (legacy_fstatat(dirfd, pathname, __builtin_addressof(cur_st), flags) != 0)
				{
					return -1;
				}
				have_cur = true;
			}
			tv[i].tv_sec = (i == 0u) ? cur_st.st_atime : cur_st.st_mtime;
			tv[i].tv_usec = 0;
			continue;
		}
		if (times[i].tv_nsec < 0 || times[i].tv_nsec >= 1000000000L)
		{
			errno = EINVAL;
			return -1;
		}
		tv[i].tv_sec = times[i].tv_sec;
		tv[i].tv_usec = static_cast<decltype(tv[i].tv_usec)>(times[i].tv_nsec / 1000L);
	}

#if !defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES) && __has_include(<sys/time.h>)
	return ::utimes(resolved.c_str(), tv);
#elif __has_include(<utime.h>)
	struct utimbuf utb{};
	utb.actime = tv[0].tv_sec;
	utb.modtime = tv[1].tv_sec;
	return ::utime(resolved.c_str(), __builtin_addressof(utb));
#else
	errno = ENOSYS;
	return -1;
#endif
}

inline int legacy_mkdirat(int dirfd, char const *pathname, mode_t mode) noexcept
{
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, false))
	{
		return -1;
	}
#if defined(__UNIX_V7__) && !defined(FAST_IO_SIMULATE_UNIX_V7)
	// Authentic Bell Labs UNIX V7 lacked mkdir(2) syscall; superuser created directories via mknod(S_IFDIR) + link(".", "..").
	mode_t const dmode{static_cast<mode_t>(S_IFDIR | (mode & 07777))};
	if (::mknod(resolved.c_str(), dmode, 0) != 0)
	{
		return -1;
	}
	legacy_path_buffer dot_buf{};
	legacy_path_buffer dotdot_buf{};
	if (join_base_and_rel(resolved.ptr, resolved.len, ".", 1u, dot_buf))
	{
		(void)::link(resolved.c_str(), dot_buf.c_str());
	}
	if (join_base_and_rel(resolved.ptr, resolved.len, "..", 2u, dotdot_buf))
	{
		// Parent directory precedes last '/'
		::std::size_t slash{resolved.len};
		while (slash > 0u && resolved.ptr[slash - 1u] == '/')
		{
			--slash;
		}
		while (slash > 0u && resolved.ptr[slash - 1u] != '/')
		{
			--slash;
		}
		if (slash == 0u)
		{
			(void)::link(".", dotdot_buf.c_str());
		}
		else
		{
			legacy_path_buffer parent_buf{};
			if (parent_buf.reserve_exact(slash == 1u ? 1u : slash - 1u))
			{
				::std::size_t const plen{slash == 1u ? 1u : slash - 1u};
				__builtin_memcpy(parent_buf.ptr, resolved.ptr, plen);
				parent_buf.ptr[plen] = '\0';
				(void)::link(parent_buf.c_str(), dotdot_buf.c_str());
			}
		}
	}
	return 0;
#else
	return ::mkdir(resolved.c_str(), mode);
#endif
}

inline int legacy_mknodat(int dirfd, char const *pathname, mode_t mode, dev_t dev) noexcept
{
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, false))
	{
		return -1;
	}
	return ::mknod(resolved.c_str(), mode, dev);
}

inline int legacy_unlinkat(int dirfd, char const *pathname, int flags) noexcept
{
	if ((flags & ~legacy_at_removedir_flag) != 0)
	{
		errno = EINVAL;
		return -1;
	}
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, false))
	{
		return -1;
	}
	if ((flags & legacy_at_removedir_flag) != 0)
	{
		return ::rmdir(resolved.c_str());
	}
	return ::unlink(resolved.c_str());
}

inline int legacy_renameat(int olddirfd, char const *oldpath, int newdirfd, char const *newpath) noexcept
{
	legacy_path_buffer old_res{};
	legacy_path_buffer new_res{};
	if (!resolve_at_path(olddirfd, oldpath, old_res, false) ||
		!resolve_at_path(newdirfd, newpath, new_res, false))
	{
		return -1;
	}
#if defined(__UNIX_V7__) && !defined(FAST_IO_SIMULATE_UNIX_V7)
	(void)::unlink(new_res.c_str());
	if (::link(old_res.c_str(), new_res.c_str()) != 0)
	{
		return -1;
	}
	return ::unlink(old_res.c_str());
#else
	return ::rename(old_res.c_str(), new_res.c_str());
#endif
}

inline int legacy_linkat(int olddirfd, char const *oldpath, int newdirfd, char const *newpath, int flags) noexcept
{
	int const allowed{
#ifdef AT_SYMLINK_FOLLOW
		AT_SYMLINK_FOLLOW
#else
		0x400
#endif
	};
	if ((flags & ~allowed) != 0)
	{
		errno = EINVAL;
		return -1;
	}
	legacy_path_buffer old_res{};
	legacy_path_buffer new_res{};
	if (!resolve_at_path(olddirfd, oldpath, old_res, false) ||
		!resolve_at_path(newdirfd, newpath, new_res, false))
	{
		return -1;
	}
	return ::link(old_res.c_str(), new_res.c_str());
}

inline int legacy_symlinkat(char const *oldpath, int newdirfd, char const *newpath) noexcept
{
	if (oldpath == nullptr)
	{
		errno = EFAULT;
		return -1;
	}
#if defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES)
	(void)newdirfd;
	(void)newpath;
	errno = ENOSYS;
	return -1;
#else
	legacy_path_buffer new_res{};
	if (!resolve_at_path(newdirfd, newpath, new_res, false))
	{
		return -1;
	}
	return ::symlink(oldpath, new_res.c_str());
#endif
}

inline ::std::make_signed_t<::std::size_t> legacy_readlinkat(
	int dirfd, char const *pathname, char *buf, ::std::size_t bufsiz) noexcept
{
	if (buf == nullptr)
	{
		errno = EFAULT;
		return -1;
	}
#if defined(FAST_IO_LEGACY_UNIX_V7_PRIMITIVES)
	(void)dirfd;
	(void)pathname;
	(void)bufsiz;
	errno = ENOSYS;
	return -1;
#else
	legacy_path_buffer resolved{};
	if (!resolve_at_path(dirfd, pathname, resolved, false))
	{
		return -1;
	}
	return static_cast<::std::make_signed_t<::std::size_t>>(::readlink(resolved.c_str(), buf, bufsiz));
#endif
}

#else

inline constexpr void notify_fd_dup(int, int) noexcept
{}
inline constexpr void notify_fd_close(int) noexcept
{}
template <typename DirPtr>
inline constexpr int legacy_dirp_to_fd(DirPtr) noexcept
{
	return -1;
}

#endif

} // namespace fast_io::details::legacy_unix
