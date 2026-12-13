#pragma once

/*
 * ============================================================================
 * BELL LABS SIXTH EDITION UNIX (UNIX V6, 1975) PDP-11 `a.out` PLATFORM LAYER
 * ============================================================================
 *
 * Compatibility layer for `pdp11-aout` targeting Bell Labs Sixth Edition UNIX
 * (`usr/sys/ken/sysent.c`, `trap.c`, `sys2.c`, `sys4.c`, `param.h`, `ino.h`).
 *
 * UNIX V6 PDP-11 Trap ABI:
 * ------------------------
 *   - System calls use the PDP-11 `TRAP` instruction (`0104400 | nr`).
 *   - Implicit argument 0 (`fd` for `read`, `write`, `close`, `seek`, `dup`,
 *     `fstat`; exit code for `exit`) is passed in `r0`; return values arrive
 *     in `r0` (and `r1` for `pipe`).
 *   - Multi-word arguments use `sys indir` (`0104400`, nr = 0) pointing to a
 *     4-word `.bss` block `[0104400 | nr, arg1, arg2, arg3]` so `.text` remains
 *     pure/read-only (`0410` shared-text `a.out` compatible).
 *   - PSW Carry (`C` bit) is cleared (`0`) on success and set (`1`) on failure,
 *     with the V6 error number returned in `r0`.
 */

#if defined(__pdp11__)

#include "../posix_status.h"

namespace fast_io
{

namespace unix_v6
{

// Authentic UNIX V6 error constants (`usr/include/errno.h` + POSIX `ENOSYS` extension)
inline constexpr int eperm_value{1};
inline constexpr int enoent_value{2};
inline constexpr int eio_value{5};
inline constexpr int ebadf_value{9};
inline constexpr int eacces_value{13};
inline constexpr int ebusy_value{16};
inline constexpr int eexist_value{17};
inline constexpr int exdev_value{18};
inline constexpr int enotdir_value{20};
inline constexpr int eisdir_value{21};
inline constexpr int einval_value{22};
inline constexpr int emfile_value{24};
inline constexpr int enospc_value{28};
inline constexpr int erofs_value{30};
inline constexpr int emlink_value{31};
inline constexpr int enosys_value{
#if defined(ENOSYS)
	ENOSYS
#else
	38
#endif
};
inline constexpr int enotempty_value{
#if defined(ENOTEMPTY)
	ENOTEMPTY
#else
	39
#endif
};

// Authentic 36-byte UNIX V6 `stat` layout (`usr/sys/ken/sys2.c:stat1`)
struct v6_stat
{
	::std::int_least16_t st_dev{};
	::std::uint_least16_t st_inumber{};
	::std::uint_least16_t st_flags{};
	::std::uint_least8_t st_nlinks{};
	::std::uint_least8_t st_uid{};
	::std::uint_least8_t st_gid{};
	::std::uint_least8_t st_size0{};
	::std::uint_least16_t st_size1{};
	::std::uint_least16_t st_addr[8]{};
	::std::uint_least16_t st_actime[2]{};
	::std::uint_least16_t st_modtime[2]{};
};
static_assert(sizeof(v6_stat) == 36u);

// Authentic 16-byte UNIX V6 directory slot (`usr/sys/param.h:DIRSIZ = 14`)
struct v6_direct
{
	::std::uint_least16_t d_ino{};
	char d_name[14]{};
};
static_assert(sizeof(v6_direct) == 16u);

// UNIX V6 `i_mode` / `st_flags` bitmasks (`usr/sys/ino.h`)
inline constexpr ::std::uint_least16_t v6_ialloc{0100000u};
inline constexpr ::std::uint_least16_t v6_ifmt{060000u};
inline constexpr ::std::uint_least16_t v6_ifreg{000000u};
inline constexpr ::std::uint_least16_t v6_ifchr{020000u};
inline constexpr ::std::uint_least16_t v6_ifdir{040000u};
inline constexpr ::std::uint_least16_t v6_ifblk{060000u};

namespace details
{

inline constexpr ::std::uint_least16_t trap_base{0104400u};
inline constexpr ::std::uint_least16_t sys_indir_nr{0u};
inline constexpr ::std::uint_least16_t sys_exit_nr{1u};
inline constexpr ::std::uint_least16_t sys_fork_nr{2u};
inline constexpr ::std::uint_least16_t sys_read_nr{3u};
inline constexpr ::std::uint_least16_t sys_write_nr{4u};
inline constexpr ::std::uint_least16_t sys_open_nr{5u};
inline constexpr ::std::uint_least16_t sys_close_nr{6u};
inline constexpr ::std::uint_least16_t sys_wait_nr{7u};
inline constexpr ::std::uint_least16_t sys_creat_nr{8u};
inline constexpr ::std::uint_least16_t sys_link_nr{9u};
inline constexpr ::std::uint_least16_t sys_unlink_nr{10u};
inline constexpr ::std::uint_least16_t sys_chdir_nr{12u};
inline constexpr ::std::uint_least16_t sys_mknod_nr{14u};
inline constexpr ::std::uint_least16_t sys_chmod_nr{15u};
inline constexpr ::std::uint_least16_t sys_chown_nr{16u};
inline constexpr ::std::uint_least16_t sys_stat_nr{18u};
inline constexpr ::std::uint_least16_t sys_seek_nr{19u};
inline constexpr ::std::uint_least16_t sys_getpid_nr{20u};
inline constexpr ::std::uint_least16_t sys_getuid_nr{24u};
inline constexpr ::std::uint_least16_t sys_fstat_nr{28u};
inline constexpr ::std::uint_least16_t sys_sync_nr{36u};
inline constexpr ::std::uint_least16_t sys_dup_nr{41u};
inline constexpr ::std::uint_least16_t sys_pipe_nr{42u};
inline constexpr ::std::uint_least16_t sys_getgid_nr{47u};

inline constexpr ::std::size_t max_v6_path_bytes{128u};

#if defined(__GXX_WEAK__) && !__GXX_WEAK__ && !defined(__ELF__)
extern ::std::uint_least16_t v6_indir_block[4] __asm__("__fast_io_unix_v6_indir");
__asm__(".comm __fast_io_unix_v6_indir,8");
extern int v6_last_error_code __asm__("__fast_io_unix_v6_errno");
__asm__(".comm __fast_io_unix_v6_errno,2");
using v6_noexcept_trap_hook_t = void (*)(int) noexcept;
extern v6_noexcept_trap_hook_t v6_noexcept_trap_hook __asm__("__fast_io_unix_v6_errhook");
__asm__(".comm __fast_io_unix_v6_errhook,2");
#else
inline ::std::uint_least16_t v6_indir_block[4]{};
inline int v6_last_error_code{};
using v6_noexcept_trap_hook_t = void (*)(int) noexcept;
inline v6_noexcept_trap_hook_t v6_noexcept_trap_hook{};
#endif

struct v6_trap_result
{
	::std::int_least16_t r0{};
	::std::int_least16_t r1{};
	bool carry_error{};
};

[[noreturn]] inline void throw_v6_error(int err_code)
{
	v6_last_error_code = err_code;
#if defined(__cpp_exceptions)
	throw_posix_error(err_code);
#else
	if (v6_noexcept_trap_hook != nullptr)
	{
		v6_noexcept_trap_hook(err_code);
	}
	fast_terminate();
#endif
}

inline v6_trap_result v6_syscall_r0_only(::std::uint_least16_t nr, ::std::int_least16_t r0_in = 0) noexcept
{
	v6_indir_block[0] = static_cast<::std::uint_least16_t>(trap_base | nr);
	::std::int_least16_t r0_val{r0_in};
	::std::int_least16_t r1_val{};
	::std::uint_least16_t err_flag{};
	__asm__ volatile(
		"mov %[in_r0], r0\n\t"
		"clr %[eflag]\n\t"
		".word 0104400\n\t"
		".word __fast_io_unix_v6_indir\n\t"
		"bcc 1f\n\t"
		"mov $1, %[eflag]\n\t"
		"1:\n\t"
		"mov r0, %[out_r0]\n\t"
		"mov r1, %[out_r1]\n\t"
		: [out_r0] "=r"(r0_val), [out_r1] "=r"(r1_val), [eflag] "=&r"(err_flag)
		: [in_r0] "r"(r0_in), "m"(v6_indir_block)
		: "r0", "r1", "cc", "memory");
	return {r0_val, r1_val, err_flag != 0u};
}

inline v6_trap_result v6_syscall_indir(::std::uint_least16_t nr, ::std::int_least16_t r0_in,
									   ::std::uint_least16_t a1, ::std::uint_least16_t a2 = 0u,
									   ::std::uint_least16_t a3 = 0u) noexcept
{
	v6_indir_block[0] = static_cast<::std::uint_least16_t>(trap_base | nr);
	v6_indir_block[1] = a1;
	v6_indir_block[2] = a2;
	v6_indir_block[3] = a3;
	::std::int_least16_t r0_val{r0_in};
	::std::int_least16_t r1_val{};
	::std::uint_least16_t err_flag{};
	__asm__ volatile(
		"mov %[in_r0], r0\n\t"
		"clr %[eflag]\n\t"
		".word 0104400\n\t"
		".word __fast_io_unix_v6_indir\n\t"
		"bcc 1f\n\t"
		"mov $1, %[eflag]\n\t"
		"1:\n\t"
		"mov r0, %[out_r0]\n\t"
		"mov r1, %[out_r1]\n\t"
		: [out_r0] "=r"(r0_val), [out_r1] "=r"(r1_val), [eflag] "=&r"(err_flag)
		: [in_r0] "r"(r0_in), "m"(v6_indir_block)
		: "r0", "r1", "cc", "memory");
	return {r0_val, r1_val, err_flag != 0u};
}

inline constexpr ::std::uint_least16_t ptr_to_u16(void const *p) noexcept
{
	return static_cast<::std::uint_least16_t>(reinterpret_cast<::std::uintptr_t>(p));
}

inline constexpr ::std::size_t v6_cstr_len(char const *s) noexcept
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

inline constexpr file_type v6_flags_to_file_type(::std::uint_least16_t flags) noexcept
{
	switch (flags & v6_ifmt)
	{
	case v6_ifdir:
		return file_type::directory;
	case v6_ifchr:
		return file_type::character;
	case v6_ifblk:
		return file_type::block;
	default:
		return file_type::regular;
	}
}

inline constexpr posix_file_status v6_stat_to_posix_status(v6_stat const &st) noexcept
{
	::std::uint_least32_t const sz24{
		(static_cast<::std::uint_least32_t>(st.st_size0) << 16u) |
		static_cast<::std::uint_least32_t>(st.st_size1)};
	::std::int_least64_t const atim_sec{
		static_cast<::std::int_least32_t>(
			(static_cast<::std::uint_least32_t>(st.st_actime[0]) << 16u) |
			static_cast<::std::uint_least32_t>(st.st_actime[1]))};
	::std::int_least64_t const mtim_sec{
		static_cast<::std::int_least32_t>(
			(static_cast<::std::uint_least32_t>(st.st_modtime[0]) << 16u) |
			static_cast<::std::uint_least32_t>(st.st_modtime[1]))};
	bool const is_dev{(st.st_flags & v6_ifmt) == v6_ifchr || (st.st_flags & v6_ifmt) == v6_ifblk};
	return posix_file_status{
		static_cast<::std::uintmax_t>(static_cast<::std::uint_least16_t>(st.st_dev)),
		static_cast<::std::uintmax_t>(st.st_inumber),
		static_cast<perms>(st.st_flags & 07777u),
		v6_flags_to_file_type(st.st_flags),
		static_cast<::std::uintmax_t>(st.st_nlinks),
		static_cast<::std::uintmax_t>(st.st_uid),
		static_cast<::std::uintmax_t>(st.st_gid),
		is_dev ? static_cast<::std::uintmax_t>(st.st_addr[0]) : 0u,
		static_cast<::std::uintmax_t>(sz24),
		512u,
		static_cast<::std::uintmax_t>((sz24 + 511u) >> 9u),
		unix_timestamp{atim_sec, 0},
		unix_timestamp{mtim_sec, 0},
		unix_timestamp{mtim_sec, 0},
		unix_timestamp{0, 0},
		0u,
		0u};
}

} // namespace details

} // namespace unix_v6

enum class unix_v6_at_flags : ::std::uint_least16_t
{
	none = 0u,
	eaccess = 0x0001u,
	symlink_nofollow = 0x0002u,
	no_automount = 0x0004u,
	removedir = 0x0008u,
	empty_path = 0x0010u
};

inline constexpr unix_v6_at_flags operator&(unix_v6_at_flags x, unix_v6_at_flags y) noexcept
{
	return static_cast<unix_v6_at_flags>(static_cast<::std::uint_least16_t>(x) & static_cast<::std::uint_least16_t>(y));
}
inline constexpr unix_v6_at_flags operator|(unix_v6_at_flags x, unix_v6_at_flags y) noexcept
{
	return static_cast<unix_v6_at_flags>(static_cast<::std::uint_least16_t>(x) | static_cast<::std::uint_least16_t>(y));
}
inline constexpr unix_v6_at_flags operator^(unix_v6_at_flags x, unix_v6_at_flags y) noexcept
{
	return static_cast<unix_v6_at_flags>(static_cast<::std::uint_least16_t>(x) ^ static_cast<::std::uint_least16_t>(y));
}
inline constexpr unix_v6_at_flags operator~(unix_v6_at_flags x) noexcept
{
	return static_cast<unix_v6_at_flags>(~static_cast<::std::uint_least16_t>(x));
}
inline constexpr unix_v6_at_flags &operator&=(unix_v6_at_flags &x, unix_v6_at_flags y) noexcept
{
	return x = x & y;
}
inline constexpr unix_v6_at_flags &operator|=(unix_v6_at_flags &x, unix_v6_at_flags y) noexcept
{
	return x = x | y;
}
inline constexpr unix_v6_at_flags &operator^=(unix_v6_at_flags &x, unix_v6_at_flags y) noexcept
{
	return x = x ^ y;
}

/** @brief Path-anchored UNIX V6 directory handle for `*at`-family operations (`fd == -100` denotes CWD). */
struct unix_v6_at_entry
{
	int fd{-1};
	char const *dir_path{};
};

inline constexpr unix_v6_at_entry unix_v6_at_fdcwd() noexcept
{
	return {-100, "."};
}

struct unix_v6_fs_dirent
{
	unix_v6_at_entry dir{};
	char const *filename{};
};

namespace unix_v6::details
{

inline char const *v6_resolve_at_path(unix_v6_at_entry ent, char const *subpath,
									  char (&out)[max_v6_path_bytes], bool allow_empty = false)
{
	if (subpath == nullptr)
	{
		throw_v6_error(einval_value);
	}
	if (subpath[0] == '\0')
	{
		if (!allow_empty)
		{
			throw_v6_error(enoent_value);
		}
		if (ent.dir_path != nullptr && ent.dir_path[0] != '\0')
		{
			return ent.dir_path;
		}
		if (ent.fd == -100)
		{
			return ".";
		}
		throw_v6_error(ebadf_value);
	}
	if (subpath[0] == '/')
	{
		return subpath;
	}
	char const *base{ent.dir_path};
	if (base == nullptr || base[0] == '\0')
	{
		if (ent.fd == -100)
		{
			return subpath;
		}
		throw_v6_error(ebadf_value);
	}
	if (base[0] == '.' && base[1] == '\0')
	{
		return subpath;
	}
	::std::size_t const blen{v6_cstr_len(base)};
	::std::size_t const slen{v6_cstr_len(subpath)};
	bool const need_sep{base[blen - 1u] != '/'};
	::std::size_t const total{blen + (need_sep ? 1u : 0u) + slen};
	if (total >= max_v6_path_bytes)
	{
		throw_v6_error(einval_value);
	}
	::std::size_t pos{};
	for (::std::size_t i{}; i != blen; ++i)
	{
		out[pos++] = base[i];
	}
	if (need_sep)
	{
		out[pos++] = '/';
	}
	for (::std::size_t i{}; i != slen; ++i)
	{
		out[pos++] = subpath[i];
	}
	out[pos] = '\0';
	return out;
}

template <typename PathType>
inline decltype(auto) v6_with_cstr(PathType const &path, auto &&fn)
{
	if constexpr (::std::convertible_to<PathType const &, char const *>)
	{
		char const *p{path};
		return fn(p);
	}
	else if constexpr (requires { path.c_str(); })
	{
		return fn(reinterpret_cast<char const *>(path.c_str()));
	}
	else if constexpr (requires { path.data(); path.size(); })
	{
		::std::size_t const n{static_cast<::std::size_t>(path.size())};
		if (n >= max_v6_path_bytes)
		{
			throw_v6_error(einval_value);
		}
		char tmp[max_v6_path_bytes];
		auto const *src{reinterpret_cast<char const *>(path.data())};
		for (::std::size_t i{}; i != n; ++i)
		{
			tmp[i] = src[i];
		}
		tmp[n] = '\0';
		return fn(static_cast<char const *>(tmp));
	}
	else
	{
		static_assert(::std::convertible_to<PathType const &, char const *>, "unsupported UNIX V6 path type");
	}
}

inline int v6_open_cstr(char const *path, open_mode om, perms pm)
{
	bool const want_read{(om & open_mode::in) != open_mode::none};
	bool const want_write{(om & (open_mode::out | open_mode::app)) != open_mode::none};
	bool const want_creat{(om & (open_mode::creat | open_mode::trunc)) != open_mode::none ||
						  (want_write && !want_read)};
	::std::uint_least16_t const path_ptr{ptr_to_u16(path)};
	if (want_creat)
	{
		::std::uint_least16_t const mode_bits{static_cast<::std::uint_least16_t>(pm) & 0777u};
		auto const cr{v6_syscall_indir(sys_creat_nr, 0, path_ptr, mode_bits)};
		if (cr.carry_error)
		{
			throw_v6_error(cr.r0);
		}
		if (!want_read)
		{
			return cr.r0;
		}
		v6_syscall_r0_only(sys_close_nr, cr.r0);
	}
	::std::uint_least16_t const v6_mode{
		(want_read && want_write) ? 2u : (want_write ? 1u : 0u)};
	auto const res{v6_syscall_indir(sys_open_nr, 0, path_ptr, v6_mode)};
	if (res.carry_error)
	{
		throw_v6_error(res.r0);
	}
	if ((om & open_mode::directory) != open_mode::none)
	{
		v6_stat st{};
		auto const fs{v6_syscall_indir(sys_fstat_nr, res.r0, ptr_to_u16(__builtin_addressof(st)))};
		if (fs.carry_error || (st.st_flags & v6_ifmt) != v6_ifdir)
		{
			v6_syscall_r0_only(sys_close_nr, res.r0);
			throw_v6_error(fs.carry_error ? fs.r0 : enotdir_value);
		}
	}
	if ((om & open_mode::app) != open_mode::none)
	{
		v6_syscall_indir(sys_seek_nr, res.r0, 0u, 2u);
	}
	return res.r0;
}

inline int v6_openat_cstr(unix_v6_at_entry ent, char const *subpath, open_mode om, perms pm)
{
	char buf[max_v6_path_bytes];
	char const *resolved{v6_resolve_at_path(ent, subpath, buf)};
	return v6_open_cstr(resolved, om, pm);
}

inline ::std::byte *v6_read_some_bytes(int fd, ::std::byte *first, ::std::byte *last)
{
	::std::size_t const total{static_cast<::std::size_t>(last - first)};
	if (total == 0u)
	{
		return first;
	}
	::std::uint_least16_t const chunk{total > 32767u ? 32767u : static_cast<::std::uint_least16_t>(total)};
	auto const res{v6_syscall_indir(sys_read_nr, static_cast<::std::int_least16_t>(fd), ptr_to_u16(first), chunk)};
	if (res.carry_error)
	{
		throw_v6_error(res.r0);
	}
	return first + static_cast<::std::uint_least16_t>(res.r0);
}

inline ::std::byte const *v6_write_some_bytes(int fd, ::std::byte const *first, ::std::byte const *last)
{
	::std::size_t const total{static_cast<::std::size_t>(last - first)};
	if (total == 0u)
	{
		return first;
	}
	::std::uint_least16_t const chunk{total > 32767u ? 32767u : static_cast<::std::uint_least16_t>(total)};
	auto const res{v6_syscall_indir(sys_write_nr, static_cast<::std::int_least16_t>(fd), ptr_to_u16(first), chunk)};
	if (res.carry_error)
	{
		throw_v6_error(res.r0);
	}
	return first + static_cast<::std::uint_least16_t>(res.r0);
}

inline ::fast_io::intfpos_t v6_seek_bytes(int fd, ::fast_io::intfpos_t offset, seekdir sdir)
{
	::std::int_least16_t const fd16{static_cast<::std::int_least16_t>(fd)};
	if (sdir == seekdir::beg && offset >= 0 && offset <= 65535)
	{
		auto const r{v6_syscall_indir(sys_seek_nr, fd16, static_cast<::std::uint_least16_t>(offset), 0u)};
		if (r.carry_error)
		{
			throw_v6_error(r.r0);
		}
		return offset;
	}
	if (sdir == seekdir::beg && offset > 65535)
	{
		::std::uint_least16_t const blocks{static_cast<::std::uint_least16_t>(offset >> 9)};
		::std::uint_least16_t const rem{static_cast<::std::uint_least16_t>(offset & 511)};
		auto const r1{v6_syscall_indir(sys_seek_nr, fd16, blocks, 3u)};
		if (r1.carry_error)
		{
			throw_v6_error(r1.r0);
		}
		if (rem != 0u)
		{
			auto const r2{v6_syscall_indir(sys_seek_nr, fd16, rem, 1u)};
			if (r2.carry_error)
			{
				throw_v6_error(r2.r0);
			}
		}
		return offset;
	}
	::std::uint_least16_t const ptrname{sdir == seekdir::cur ? 1u : (sdir == seekdir::end ? 2u : 0u)};
	auto const r{v6_syscall_indir(
		sys_seek_nr, fd16, static_cast<::std::uint_least16_t>(static_cast<::std::int_least16_t>(offset)), ptrname)};
	if (r.carry_error)
	{
		throw_v6_error(r.r0);
	}
	return offset;
}

inline posix_file_status v6_fstat_impl(int fd)
{
	if (fd < 0)
	{
		throw_v6_error(ebadf_value);
	}
	v6_stat st{};
	auto const r{v6_syscall_indir(sys_fstat_nr, static_cast<::std::int_least16_t>(fd), ptr_to_u16(__builtin_addressof(st)))};
	if (r.carry_error)
	{
		throw_v6_error(r.r0);
	}
	return v6_stat_to_posix_status(st);
}

inline int v6_dup_fd(int fd)
{
	if (fd < 0)
	{
		throw_v6_error(ebadf_value);
	}
	auto const r{v6_syscall_r0_only(sys_dup_nr, static_cast<::std::int_least16_t>(fd))};
	if (r.carry_error)
	{
		throw_v6_error(r.r0);
	}
	return r.r0;
}

} // namespace unix_v6::details

template <::std::integral ch_type>
class basic_unix_v6_io_observer
{
public:
	using char_type = ch_type;
	using input_char_type = char_type;
	using output_char_type = char_type;
	using native_handle_type = int;
	native_handle_type fd{-1};

	inline constexpr native_handle_type native_handle() const noexcept
	{
		return fd;
	}
	inline explicit constexpr operator bool() const noexcept
	{
		return fd >= 0;
	}
	inline constexpr native_handle_type release() noexcept
	{
		int const tmp{fd};
		fd = -1;
		return tmp;
	}
};

template <::std::integral ch_type>
inline constexpr ::std::true_type stream_ref_value_transport_safe_define(
	::fast_io::io_type_t<basic_unix_v6_io_observer<ch_type>>) noexcept
{
	return {};
}

template <::std::integral ch_type>
inline constexpr basic_unix_v6_io_observer<ch_type>
io_stream_ref_define(basic_unix_v6_io_observer<ch_type> obs) noexcept
{
	return obs;
}

template <::std::integral ch_type>
inline ::std::byte *read_some_bytes_underflow_define(
	basic_unix_v6_io_observer<ch_type> obs, ::std::byte *first, ::std::byte *last)
{
	return unix_v6::details::v6_read_some_bytes(obs.fd, first, last);
}

template <::std::integral ch_type>
inline ::std::byte const *write_some_bytes_overflow_define(
	basic_unix_v6_io_observer<ch_type> obs, ::std::byte const *first, ::std::byte const *last)
{
	return unix_v6::details::v6_write_some_bytes(obs.fd, first, last);
}

template <::std::integral ch_type>
inline ::fast_io::intfpos_t io_stream_seek_bytes_define(
	basic_unix_v6_io_observer<ch_type> obs, ::fast_io::intfpos_t offset, seekdir sdir)
{
	return unix_v6::details::v6_seek_bytes(obs.fd, offset, sdir);
}

template <::std::integral ch_type>
inline posix_file_status status(basic_unix_v6_io_observer<ch_type> obs)
{
	return unix_v6::details::v6_fstat_impl(obs.fd);
}

// UNIX V6 (1975) has no `ftruncate` syscall (introduced in 4.2BSD); deterministically reports `ENOSYS`.
template <::std::integral ch_type>
inline void truncate(basic_unix_v6_io_observer<ch_type>, ::std::uintmax_t)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

template <::std::integral ch_type>
class basic_unix_v6_file : public basic_unix_v6_io_observer<ch_type>
{
public:
	using typename basic_unix_v6_io_observer<ch_type>::char_type;
	using typename basic_unix_v6_io_observer<ch_type>::input_char_type;
	using typename basic_unix_v6_io_observer<ch_type>::output_char_type;
	using typename basic_unix_v6_io_observer<ch_type>::native_handle_type;

	inline constexpr basic_unix_v6_file() noexcept = default;
	inline explicit constexpr basic_unix_v6_file(int fd_val) noexcept
		: basic_unix_v6_io_observer<ch_type>{fd_val}
	{
	}

	template <typename PathType>
		requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
	inline explicit basic_unix_v6_file(PathType const &path, open_mode om, perms pm = static_cast<perms>(0644))
		: basic_unix_v6_io_observer<ch_type>{
			  unix_v6::details::v6_with_cstr(path, [&](char const *p) { return unix_v6::details::v6_open_cstr(p, om, pm); })}
	{
	}

	template <typename PathType>
		requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
	inline explicit basic_unix_v6_file(unix_v6_at_entry ent, PathType const &subpath, open_mode om,
									   perms pm = static_cast<perms>(0644))
		: basic_unix_v6_io_observer<ch_type>{
			  unix_v6::details::v6_with_cstr(subpath, [&](char const *p) {
				  return unix_v6::details::v6_openat_cstr(ent, p, om, pm);
			  })}
	{
	}

	inline explicit basic_unix_v6_file(unix_v6_fs_dirent fsd, open_mode om, perms pm = static_cast<perms>(0644))
		: basic_unix_v6_io_observer<ch_type>{unix_v6::details::v6_openat_cstr(fsd.dir, fsd.filename, om, pm)}
	{
	}

	inline basic_unix_v6_file(basic_unix_v6_file const &other)
	{
		if (other.fd >= 0)
		{
			this->fd = unix_v6::details::v6_dup_fd(other.fd);
		}
	}

	inline basic_unix_v6_file &operator=(basic_unix_v6_file const &other)
	{
		if (__builtin_addressof(other) == this)
		{
			return *this;
		}
		int const new_fd{other.fd >= 0 ? unix_v6::details::v6_dup_fd(other.fd) : -1};
		if (this->fd >= 0)
		{
			unix_v6::details::v6_syscall_r0_only(
				unix_v6::details::sys_close_nr, static_cast<::std::int_least16_t>(this->fd));
		}
		this->fd = new_fd;
		return *this;
	}

	inline constexpr basic_unix_v6_file(basic_unix_v6_file &&other) noexcept
		: basic_unix_v6_io_observer<ch_type>{other.fd}
	{
		other.fd = -1;
	}

	inline basic_unix_v6_file &operator=(basic_unix_v6_file &&other) noexcept
	{
		if (__builtin_addressof(other) == this)
		{
			return *this;
		}
		if (this->fd >= 0)
		{
			unix_v6::details::v6_syscall_r0_only(
				unix_v6::details::sys_close_nr, static_cast<::std::int_least16_t>(this->fd));
		}
		this->fd = other.fd;
		other.fd = -1;
		return *this;
	}

	inline void close()
	{
		if (this->fd >= 0)
		{
			int const cur{this->fd};
			this->fd = -1;
			auto const r{unix_v6::details::v6_syscall_r0_only(
				unix_v6::details::sys_close_nr, static_cast<::std::int_least16_t>(cur))};
			if (r.carry_error)
			{
				unix_v6::details::throw_v6_error(r.r0);
			}
		}
	}

	inline ~basic_unix_v6_file()
	{
		if (this->fd >= 0)
		{
			unix_v6::details::v6_syscall_r0_only(
				unix_v6::details::sys_close_nr, static_cast<::std::int_least16_t>(this->fd));
		}
	}
};

template <::std::integral ch_type>
struct basic_unix_v6_pipe
{
	using char_type = ch_type;
	basic_unix_v6_file<ch_type> pipes[2]{};

	inline constexpr basic_unix_v6_file<ch_type> &in() noexcept
	{
		return pipes[0];
	}
	inline constexpr basic_unix_v6_file<ch_type> &out() noexcept
	{
		return pipes[1];
	}
};

template <::std::integral ch_type = char>
inline basic_unix_v6_pipe<ch_type> unix_v6_pipe()
{
	auto const r{unix_v6::details::v6_syscall_r0_only(unix_v6::details::sys_pipe_nr, 0)};
	if (r.carry_error)
	{
		unix_v6::details::throw_v6_error(r.r0);
	}
	basic_unix_v6_pipe<ch_type> p{};
	p.pipes[0].fd = r.r0;
	p.pipes[1].fd = r.r1;
	return p;
}

/** @brief Path-retaining UNIX V6 directory handle supporting `*at` path resolution & 16-byte V6 directory reads. */
class unix_v6_dir_io_observer
{
public:
	int fd{-1};
	char const *path_ptr{};

	inline constexpr int native_handle() const noexcept
	{
		return fd;
	}
	inline explicit constexpr operator bool() const noexcept
	{
		return fd >= 0;
	}
};

inline constexpr unix_v6_at_entry at(unix_v6_dir_io_observer dob) noexcept
{
	return {dob.fd, dob.path_ptr};
}

class unix_v6_directory_file
{
	int fd_{-1};
	char path_buf_[unix_v6::details::max_v6_path_bytes]{};

	void assign_path(char const *src)
	{
		::std::size_t const len{unix_v6::details::v6_cstr_len(src)};
		if (len >= sizeof(path_buf_))
		{
			unix_v6::details::throw_v6_error(unix_v6::einval_value);
		}
		for (::std::size_t i{}; i != len; ++i)
		{
			path_buf_[i] = src[i];
		}
		path_buf_[len] = '\0';
	}

	void init_open(char const *resolved_path)
	{
		assign_path(resolved_path);
		fd_ = unix_v6::details::v6_open_cstr(path_buf_, open_mode::in | open_mode::directory, static_cast<perms>(0));
	}

public:
	inline constexpr unix_v6_directory_file() noexcept = default;

	template <typename PathType>
		requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
	inline explicit unix_v6_directory_file(PathType const &dirname)
	{
		unix_v6::details::v6_with_cstr(dirname, [&](char const *p) { init_open(p); });
	}

	template <typename PathType>
		requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
	inline explicit unix_v6_directory_file(unix_v6_at_entry ent, PathType const &subpath)
	{
		unix_v6::details::v6_with_cstr(subpath, [&](char const *p) {
			char resolved[unix_v6::details::max_v6_path_bytes];
			char const *rp{unix_v6::details::v6_resolve_at_path(ent, p, resolved, true)};
			init_open(rp);
		});
	}

	inline explicit unix_v6_directory_file(unix_v6_fs_dirent fsd)
	{
		char resolved[unix_v6::details::max_v6_path_bytes];
		char const *rp{unix_v6::details::v6_resolve_at_path(fsd.dir, fsd.filename, resolved)};
		init_open(rp);
	}

	inline unix_v6_directory_file(unix_v6_directory_file const &other)
	{
		if (other.fd_ >= 0)
		{
			assign_path(other.path_buf_);
			fd_ = unix_v6::details::v6_dup_fd(other.fd_);
		}
	}

	inline unix_v6_directory_file &operator=(unix_v6_directory_file const &other)
	{
		if (__builtin_addressof(other) == this)
		{
			return *this;
		}
		unix_v6_directory_file tmp(other);
		*this = static_cast<unix_v6_directory_file &&>(tmp);
		return *this;
	}

	inline constexpr unix_v6_directory_file(unix_v6_directory_file &&other) noexcept
		: fd_(other.fd_)
	{
		for (::std::size_t i{}; i != sizeof(path_buf_); ++i)
		{
			path_buf_[i] = other.path_buf_[i];
			if (path_buf_[i] == '\0')
			{
				break;
			}
		}
		other.fd_ = -1;
		other.path_buf_[0] = '\0';
	}

	inline unix_v6_directory_file &operator=(unix_v6_directory_file &&other) noexcept
	{
		if (__builtin_addressof(other) == this)
		{
			return *this;
		}
		if (fd_ >= 0)
		{
			unix_v6::details::v6_syscall_r0_only(
				unix_v6::details::sys_close_nr, static_cast<::std::int_least16_t>(fd_));
		}
		fd_ = other.fd_;
		for (::std::size_t i{}; i != sizeof(path_buf_); ++i)
		{
			path_buf_[i] = other.path_buf_[i];
			if (path_buf_[i] == '\0')
			{
				break;
			}
		}
		other.fd_ = -1;
		other.path_buf_[0] = '\0';
		return *this;
	}

	inline constexpr int native_handle() const noexcept
	{
		return fd_;
	}
	inline constexpr char const *c_str() const noexcept
	{
		return path_buf_;
	}
	inline explicit constexpr operator bool() const noexcept
	{
		return fd_ >= 0;
	}
	inline constexpr operator unix_v6_dir_io_observer() const noexcept
	{
		return {fd_, path_buf_};
	}

	inline void close()
	{
		if (fd_ >= 0)
		{
			int const cur{fd_};
			fd_ = -1;
			path_buf_[0] = '\0';
			auto const r{unix_v6::details::v6_syscall_r0_only(
				unix_v6::details::sys_close_nr, static_cast<::std::int_least16_t>(cur))};
			if (r.carry_error)
			{
				unix_v6::details::throw_v6_error(r.r0);
			}
		}
	}

	inline ~unix_v6_directory_file()
	{
		if (fd_ >= 0)
		{
			unix_v6::details::v6_syscall_r0_only(
				unix_v6::details::sys_close_nr, static_cast<::std::int_least16_t>(fd_));
		}
	}
};

inline constexpr unix_v6_at_entry at(unix_v6_directory_file const &dir) noexcept
{
	return {dir.native_handle(), dir.c_str()};
}

using unix_v6_io_observer = basic_unix_v6_io_observer<char>;
using unix_v6_file = basic_unix_v6_file<char>;

inline constexpr unix_v6_io_observer unix_v6_stdin() noexcept
{
	return {0};
}
inline constexpr unix_v6_io_observer unix_v6_stdout() noexcept
{
	return {1};
}
inline constexpr unix_v6_io_observer unix_v6_stderr() noexcept
{
	return {2};
}

} // namespace fast_io

#endif
