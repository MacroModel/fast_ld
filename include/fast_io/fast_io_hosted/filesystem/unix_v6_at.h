#pragma once

/*
 * ============================================================================
 * BELL LABS UNIX V6 (1975) `*at`-FAMILY FILESYSTEM OPERATIONS (`pdp11-aout`)
 * ============================================================================
 *
 * Implements the complete `fast_io` `*at` filesystem surface on Sixth Edition
 * UNIX (`unix_v6_*at` + `native_*at` overloads on `unix_v6_at_entry` and
 * `unix_v6_fs_dirent`):
 *   - Supported natively via V6 traps (`TRAP 0104400` / `sys indir`):
 *     `fstatat` (`stat`/`fstat`), `faccessat` (`stat` + `getuid`/`getgid`),
 *     `fchmodat` (`chmod`), `fchownat` (`chown`), `mkdirat` (`mknod(IFDIR)` +
 *     `.`/`..` `link`), `mknodat` (`mknod`), `unlinkat` (`unlink` + V6 `rmdir`
 *     empty-directory check & dot-unlink), `linkat` (`link`), `renameat`
 *     (`unlink` + `link` + `unlink`), and `unix_v6_sync` (`sync`).
 *   - Deterministically reporting `ENOSYS` (syscalls absent in 1975 UNIX V6):
 *     `symlinkat`, `readlinkat`, `utimensat`, `fsync`, `fdatasync`,
 *     `ftruncate`, `pread`, `pwrite`, `mmap`, `munmap`, `copy_file_range`.
 */

#if defined(__pdp11__)

#include "../platforms/unix_v6.h"

namespace fast_io
{

namespace unix_v6::details
{

inline void v6_extract_parent_dir(char const *path, char (&parent)[max_v6_path_bytes]) noexcept
{
	::std::size_t len{v6_cstr_len(path)};
	while (len > 1u && path[len - 1u] == '/')
	{
		--len;
	}
	::std::size_t slash_pos{len};
	while (slash_pos != 0u && path[slash_pos - 1u] != '/')
	{
		--slash_pos;
	}
	if (slash_pos == 0u)
	{
		parent[0] = '.';
		parent[1] = '\0';
		return;
	}
	if (slash_pos == 1u)
	{
		parent[0] = '/';
		parent[1] = '\0';
		return;
	}
	::std::size_t const plen{slash_pos - 1u};
	for (::std::size_t i{}; i != plen; ++i)
	{
		parent[i] = path[i];
	}
	parent[plen] = '\0';
}

inline bool v6_append_dot_component(char const *dir, char const *dot_suffix, char (&out)[max_v6_path_bytes]) noexcept
{
	::std::size_t const dlen{v6_cstr_len(dir)};
	::std::size_t const slen{v6_cstr_len(dot_suffix)};
	bool const need_sep{dlen == 0u || dir[dlen - 1u] != '/'};
	if (dlen + (need_sep ? 1u : 0u) + slen >= max_v6_path_bytes)
	{
		return false;
	}
	::std::size_t pos{};
	for (::std::size_t i{}; i != dlen; ++i)
	{
		out[pos++] = dir[i];
	}
	if (need_sep)
	{
		out[pos++] = '/';
	}
	for (::std::size_t i{}; i != slen; ++i)
	{
		out[pos++] = dot_suffix[i];
	}
	out[pos] = '\0';
	return true;
}

inline posix_file_status v6_fstatat_cstr(unix_v6_at_entry ent, char const *path, unix_v6_at_flags flags)
{
	bool const allow_empty{(flags & unix_v6_at_flags::empty_path) != unix_v6_at_flags::none};
	if (allow_empty && path != nullptr && path[0] == '\0' && ent.fd >= 0)
	{
		return v6_fstat_impl(ent.fd);
	}
	char resolved[max_v6_path_bytes];
	char const *rp{v6_resolve_at_path(ent, path, resolved, allow_empty)};
	v6_stat st{};
	auto const r{v6_syscall_indir(sys_stat_nr, 0, ptr_to_u16(rp), ptr_to_u16(__builtin_addressof(st)))};
	if (r.carry_error)
	{
		throw_v6_error(r.r0);
	}
	return v6_stat_to_posix_status(st);
}

inline void v6_faccessat_cstr(unix_v6_at_entry ent, char const *path, access_how mode, unix_v6_at_flags flags)
{
	bool const allow_empty{(flags & unix_v6_at_flags::empty_path) != unix_v6_at_flags::none};
	char resolved[max_v6_path_bytes];
	char const *rp{v6_resolve_at_path(ent, path, resolved, allow_empty)};
	v6_stat st{};
	auto const sr{v6_syscall_indir(sys_stat_nr, 0, ptr_to_u16(rp), ptr_to_u16(__builtin_addressof(st)))};
	if (sr.carry_error)
	{
		throw_v6_error(sr.r0);
	}
	if (mode == access_how::f_ok)
	{
		return;
	}
	bool const use_euid{(flags & unix_v6_at_flags::eaccess) != unix_v6_at_flags::none};
	auto const ur{v6_syscall_r0_only(sys_getuid_nr, 0)};
	auto const gr{v6_syscall_r0_only(sys_getgid_nr, 0)};
	::std::uint_least16_t const raw_uid{static_cast<::std::uint_least16_t>(ur.r0)};
	::std::uint_least16_t const raw_gid{static_cast<::std::uint_least16_t>(gr.r0)};
	::std::uint_least8_t const uid{
		static_cast<::std::uint_least8_t>(use_euid ? ((raw_uid >> 8u) & 0xffu) : (raw_uid & 0xffu))};
	::std::uint_least8_t const gid{
		static_cast<::std::uint_least8_t>(use_euid ? ((raw_gid >> 8u) & 0xffu) : (raw_gid & 0xffu))};

	::std::uint_least16_t req{};
	if ((mode & access_how::r_ok) != access_how::f_ok)
	{
		req |= 04u;
	}
	if ((mode & access_how::w_ok) != access_how::f_ok)
	{
		req |= 02u;
	}
	if ((mode & access_how::x_ok) != access_how::f_ok)
	{
		req |= 01u;
	}
	if (uid == 0u)
	{
		if ((req & 01u) != 0u && (st.st_flags & v6_ifmt) != v6_ifdir && (st.st_flags & 0111u) == 0u)
		{
			throw_v6_error(eacces_value);
		}
		return;
	}
	::std::uint_least16_t granted{};
	if (uid == st.st_uid)
	{
		granted = (st.st_flags >> 6u) & 07u;
	}
	else if (gid == st.st_gid)
	{
		granted = (st.st_flags >> 3u) & 07u;
	}
	else
	{
		granted = st.st_flags & 07u;
	}
	if ((granted & req) != req)
	{
		throw_v6_error(eacces_value);
	}
}

inline void v6_fchmodat_cstr(unix_v6_at_entry ent, char const *path, perms mode, unix_v6_at_flags flags)
{
	bool const allow_empty{(flags & unix_v6_at_flags::empty_path) != unix_v6_at_flags::none};
	char resolved[max_v6_path_bytes];
	char const *rp{v6_resolve_at_path(ent, path, resolved, allow_empty)};
	auto const r{v6_syscall_indir(sys_chmod_nr, 0, ptr_to_u16(rp), static_cast<::std::uint_least16_t>(mode) & 07777u)};
	if (r.carry_error)
	{
		throw_v6_error(r.r0);
	}
}

inline void v6_fchownat_cstr(unix_v6_at_entry ent, char const *path, ::std::uintmax_t owner, ::std::uintmax_t group,
							 unix_v6_at_flags flags)
{
	bool const allow_empty{(flags & unix_v6_at_flags::empty_path) != unix_v6_at_flags::none};
	char resolved[max_v6_path_bytes];
	char const *rp{v6_resolve_at_path(ent, path, resolved, allow_empty)};
	// UNIX V6 `sys chown` packs `(gid << 8) | uid` into one 16-bit argument word (`usr/sys/ken/sys4.c:chown`).
	::std::uint_least16_t const packed_owner{
		static_cast<::std::uint_least16_t>(((group & 0xffu) << 8u) | (owner & 0xffu))};
	auto const r{v6_syscall_indir(sys_chown_nr, 0, ptr_to_u16(rp), packed_owner)};
	if (r.carry_error)
	{
		throw_v6_error(r.r0);
	}
}

inline void v6_mknodat_cstr(unix_v6_at_entry ent, char const *path, ::std::uint_least16_t mode, ::std::uint_least16_t dev)
{
	char resolved[max_v6_path_bytes];
	char const *rp{v6_resolve_at_path(ent, path, resolved)};
	auto const r{v6_syscall_indir(sys_mknod_nr, 0, ptr_to_u16(rp), mode, dev)};
	if (r.carry_error)
	{
		throw_v6_error(r.r0);
	}
}

inline void v6_mkdirat_cstr(unix_v6_at_entry ent, char const *path, perms perm)
{
	char resolved[max_v6_path_bytes];
	char const *rp{v6_resolve_at_path(ent, path, resolved)};
	char dot_self[max_v6_path_bytes];
	char dot_parent[max_v6_path_bytes];
	char parent_dir[max_v6_path_bytes];
	if (!v6_append_dot_component(rp, ".", dot_self) || !v6_append_dot_component(rp, "..", dot_parent))
	{
		throw_v6_error(einval_value);
	}
	v6_extract_parent_dir(rp, parent_dir);

	::std::uint_least16_t const dir_mode{
		static_cast<::std::uint_least16_t>(v6_ialloc | v6_ifdir | (static_cast<::std::uint_least16_t>(perm) & 0777u))};
	auto const mr{v6_syscall_indir(sys_mknod_nr, 0, ptr_to_u16(rp), dir_mode, 0u)};
	if (mr.carry_error)
	{
		throw_v6_error(mr.r0);
	}
	auto const l1{v6_syscall_indir(sys_link_nr, 0, ptr_to_u16(rp), ptr_to_u16(dot_self))};
	if (l1.carry_error && l1.r0 != eexist_value)
	{
		v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(rp));
		throw_v6_error(l1.r0);
	}
	auto const l2{v6_syscall_indir(sys_link_nr, 0, ptr_to_u16(parent_dir), ptr_to_u16(dot_parent))};
	if (l2.carry_error && l2.r0 != eexist_value)
	{
		v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(dot_self));
		v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(rp));
		throw_v6_error(l2.r0);
	}
}

inline bool v6_is_dot_slot(char const (&name)[14]) noexcept
{
	return name[0] == '.' && (name[1] == '\0' || (name[1] == '.' && name[2] == '\0'));
}

inline void v6_unlinkat_cstr(unix_v6_at_entry ent, char const *path, unix_v6_at_flags flags)
{
	char resolved[max_v6_path_bytes];
	char const *rp{v6_resolve_at_path(ent, path, resolved)};
	v6_stat st{};
	auto const sr{v6_syscall_indir(sys_stat_nr, 0, ptr_to_u16(rp), ptr_to_u16(__builtin_addressof(st)))};
	if (sr.carry_error)
	{
		throw_v6_error(sr.r0);
	}
	bool const is_dir{(st.st_flags & v6_ifmt) == v6_ifdir};
	if ((flags & unix_v6_at_flags::removedir) != unix_v6_at_flags::none)
	{
		if (!is_dir)
		{
			throw_v6_error(enotdir_value);
		}
		// Verify directory contains no live entries other than `.` and `..` before unlinking.
		auto const opn{v6_syscall_indir(sys_open_nr, 0, ptr_to_u16(rp), 0u)};
		if (opn.carry_error)
		{
			throw_v6_error(opn.r0);
		}
		v6_direct slots[8]{};
		for (;;)
		{
			auto const rd{v6_syscall_indir(sys_read_nr, opn.r0, ptr_to_u16(slots), sizeof(slots))};
			if (rd.carry_error)
			{
				v6_syscall_r0_only(sys_close_nr, opn.r0);
				throw_v6_error(rd.r0);
			}
			::std::uint_least16_t const bytes{static_cast<::std::uint_least16_t>(rd.r0)};
			if (bytes < sizeof(v6_direct))
			{
				break;
			}
			::std::size_t const cnt{bytes / sizeof(v6_direct)};
			for (::std::size_t i{}; i != cnt; ++i)
			{
				if (slots[i].d_ino != 0u && !v6_is_dot_slot(slots[i].d_name))
				{
					v6_syscall_r0_only(sys_close_nr, opn.r0);
					throw_v6_error(enotempty_value);
				}
			}
		}
		v6_syscall_r0_only(sys_close_nr, opn.r0);

		char dot_self[max_v6_path_bytes];
		char dot_parent[max_v6_path_bytes];
		if (v6_append_dot_component(rp, "..", dot_parent))
		{
			v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(dot_parent));
		}
		if (v6_append_dot_component(rp, ".", dot_self))
		{
			v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(dot_self));
		}
		auto const ur{v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(rp))};
		if (ur.carry_error)
		{
			throw_v6_error(ur.r0);
		}
		return;
	}
	if (is_dir)
	{
		throw_v6_error(eisdir_value);
	}
	auto const ur{v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(rp))};
	if (ur.carry_error)
	{
		throw_v6_error(ur.r0);
	}
}

inline void v6_linkat_cstr(unix_v6_at_entry oldent, char const *oldpath,
						   unix_v6_at_entry newent, char const *newpath)
{
	char old_buf[max_v6_path_bytes];
	char new_buf[max_v6_path_bytes];
	char const *op{v6_resolve_at_path(oldent, oldpath, old_buf)};
	char const *np{v6_resolve_at_path(newent, newpath, new_buf)};
	auto const r{v6_syscall_indir(sys_link_nr, 0, ptr_to_u16(op), ptr_to_u16(np))};
	if (r.carry_error)
	{
		throw_v6_error(r.r0);
	}
}

inline void v6_renameat_cstr(unix_v6_at_entry oldent, char const *oldpath,
							 unix_v6_at_entry newent, char const *newpath)
{
	char old_buf[max_v6_path_bytes];
	char new_buf[max_v6_path_bytes];
	char const *op{v6_resolve_at_path(oldent, oldpath, old_buf)};
	char const *np{v6_resolve_at_path(newent, newpath, new_buf)};

	v6_stat old_st{};
	auto const osr{v6_syscall_indir(sys_stat_nr, 0, ptr_to_u16(op), ptr_to_u16(__builtin_addressof(old_st)))};
	if (osr.carry_error)
	{
		throw_v6_error(osr.r0);
	}
	v6_stat new_st{};
	auto const nsr{v6_syscall_indir(sys_stat_nr, 0, ptr_to_u16(np), ptr_to_u16(__builtin_addressof(new_st)))};
	if (!nsr.carry_error)
	{
		if (old_st.st_dev == new_st.st_dev && old_st.st_inumber == new_st.st_inumber)
		{
			return;
		}
		if ((new_st.st_flags & v6_ifmt) == v6_ifdir)
		{
			throw_v6_error(eisdir_value);
		}
		auto const u1{v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(np))};
		if (u1.carry_error)
		{
			throw_v6_error(u1.r0);
		}
	}
	auto const lr{v6_syscall_indir(sys_link_nr, 0, ptr_to_u16(op), ptr_to_u16(np))};
	if (lr.carry_error)
	{
		throw_v6_error(lr.r0);
	}
	auto const u2{v6_syscall_indir(sys_unlink_nr, 0, ptr_to_u16(op))};
	if (u2.carry_error)
	{
		throw_v6_error(u2.r0);
	}
}

} // namespace unix_v6::details

// 1. `fstatat`
template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline posix_file_status unix_v6_fstatat(unix_v6_at_entry ent, PathType const &path,
										 unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	return unix_v6::details::v6_with_cstr(path, [&](char const *p) {
		return unix_v6::details::v6_fstatat_cstr(ent, p, flags);
	});
}

inline posix_file_status unix_v6_fstatat(unix_v6_fs_dirent fsd,
										 unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	return unix_v6::details::v6_fstatat_cstr(fsd.dir, fsd.filename, flags);
}

template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline posix_file_status native_fstatat(unix_v6_at_entry ent, PathType const &path,
										unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	return unix_v6_fstatat(ent, path, flags);
}

inline posix_file_status native_fstatat(unix_v6_fs_dirent fsd,
										unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	return unix_v6_fstatat(fsd, flags);
}

// 2. `faccessat`
template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void unix_v6_faccessat(unix_v6_at_entry ent, PathType const &path, access_how mode,
							  unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6::details::v6_with_cstr(path, [&](char const *p) {
		unix_v6::details::v6_faccessat_cstr(ent, p, mode, flags);
	});
}

template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void native_faccessat(unix_v6_at_entry ent, PathType const &path, access_how mode,
							 unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6_faccessat(ent, path, mode, flags);
}

// 3. `fchmodat`
template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void unix_v6_fchmodat(unix_v6_at_entry ent, PathType const &path, perms mode,
							 unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6::details::v6_with_cstr(path, [&](char const *p) {
		unix_v6::details::v6_fchmodat_cstr(ent, p, mode, flags);
	});
}

template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void native_fchmodat(unix_v6_at_entry ent, PathType const &path, perms mode,
							unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6_fchmodat(ent, path, mode, flags);
}

// 4. `fchownat`
template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void unix_v6_fchownat(unix_v6_at_entry ent, PathType const &path, ::std::uintmax_t owner, ::std::uintmax_t group,
							 unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6::details::v6_with_cstr(path, [&](char const *p) {
		unix_v6::details::v6_fchownat_cstr(ent, p, owner, group, flags);
	});
}

template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void native_fchownat(unix_v6_at_entry ent, PathType const &path, ::std::uintmax_t owner, ::std::uintmax_t group,
							unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6_fchownat(ent, path, owner, group, flags);
}

// 5. `mkdirat` & `mknodat`
template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void unix_v6_mkdirat(unix_v6_at_entry ent, PathType const &path, perms perm = static_cast<perms>(0755))
{
	unix_v6::details::v6_with_cstr(path, [&](char const *p) {
		unix_v6::details::v6_mkdirat_cstr(ent, p, perm);
	});
}

template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void native_mkdirat(unix_v6_at_entry ent, PathType const &path, perms perm = static_cast<perms>(0755))
{
	unix_v6_mkdirat(ent, path, perm);
}

template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void unix_v6_mknodat(unix_v6_at_entry ent, PathType const &path, ::std::uint_least16_t mode, ::std::uint_least16_t dev = 0u)
{
	unix_v6::details::v6_with_cstr(path, [&](char const *p) {
		unix_v6::details::v6_mknodat_cstr(ent, p, mode, dev);
	});
}

template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void native_mknodat(unix_v6_at_entry ent, PathType const &path, ::std::uint_least16_t mode, ::std::uint_least16_t dev = 0u)
{
	unix_v6_mknodat(ent, path, mode, dev);
}

// 6. `unlinkat`
template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void unix_v6_unlinkat(unix_v6_at_entry ent, PathType const &path, unix_v6_at_flags flags = {})
{
	unix_v6::details::v6_with_cstr(path, [&](char const *p) {
		unix_v6::details::v6_unlinkat_cstr(ent, p, flags);
	});
}

inline void unix_v6_unlinkat(unix_v6_fs_dirent fsd, unix_v6_at_flags flags = {})
{
	unix_v6::details::v6_unlinkat_cstr(fsd.dir, fsd.filename, flags);
}

template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void native_unlinkat(unix_v6_at_entry ent, PathType const &path, unix_v6_at_flags flags = {})
{
	unix_v6_unlinkat(ent, path, flags);
}

inline void native_unlinkat(unix_v6_fs_dirent fsd, unix_v6_at_flags flags = {})
{
	unix_v6_unlinkat(fsd, flags);
}

// 7. `linkat`
template <typename OldPath, typename NewPath>
	requires((::std::convertible_to<OldPath const &, char const *> || ::fast_io::constructible_to_os_c_str<OldPath>) &&
			 (::std::convertible_to<NewPath const &, char const *> || ::fast_io::constructible_to_os_c_str<NewPath>))
inline void unix_v6_linkat(unix_v6_at_entry oldent, OldPath const &oldpath,
						   unix_v6_at_entry newent, NewPath const &newpath,
						   [[maybe_unused]] unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6::details::v6_with_cstr(oldpath, [&](char const *op) {
		unix_v6::details::v6_with_cstr(newpath, [&](char const *np) {
			unix_v6::details::v6_linkat_cstr(oldent, op, newent, np);
		});
	});
}

template <typename OldPath, typename NewPath>
	requires((::std::convertible_to<OldPath const &, char const *> || ::fast_io::constructible_to_os_c_str<OldPath>) &&
			 (::std::convertible_to<NewPath const &, char const *> || ::fast_io::constructible_to_os_c_str<NewPath>))
inline void native_linkat(unix_v6_at_entry oldent, OldPath const &oldpath,
						  unix_v6_at_entry newent, NewPath const &newpath,
						  unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6_linkat(oldent, oldpath, newent, newpath, flags);
}

// 8. `renameat`
template <typename OldPath, typename NewPath>
	requires((::std::convertible_to<OldPath const &, char const *> || ::fast_io::constructible_to_os_c_str<OldPath>) &&
			 (::std::convertible_to<NewPath const &, char const *> || ::fast_io::constructible_to_os_c_str<NewPath>))
inline void unix_v6_renameat(unix_v6_at_entry oldent, OldPath const &oldpath,
							 unix_v6_at_entry newent, NewPath const &newpath)
{
	unix_v6::details::v6_with_cstr(oldpath, [&](char const *op) {
		unix_v6::details::v6_with_cstr(newpath, [&](char const *np) {
			unix_v6::details::v6_renameat_cstr(oldent, op, newent, np);
		});
	});
}

template <typename NewPath>
	requires(::std::convertible_to<NewPath const &, char const *> || ::fast_io::constructible_to_os_c_str<NewPath>)
inline void unix_v6_renameat(unix_v6_fs_dirent fsd, unix_v6_at_entry newent, NewPath const &newpath)
{
	unix_v6::details::v6_with_cstr(newpath, [&](char const *np) {
		unix_v6::details::v6_renameat_cstr(fsd.dir, fsd.filename, newent, np);
	});
}

template <typename OldPath, typename NewPath>
	requires((::std::convertible_to<OldPath const &, char const *> || ::fast_io::constructible_to_os_c_str<OldPath>) &&
			 (::std::convertible_to<NewPath const &, char const *> || ::fast_io::constructible_to_os_c_str<NewPath>))
inline void native_renameat(unix_v6_at_entry oldent, OldPath const &oldpath,
							unix_v6_at_entry newent, NewPath const &newpath)
{
	unix_v6_renameat(oldent, oldpath, newent, newpath);
}

template <typename NewPath>
	requires(::std::convertible_to<NewPath const &, char const *> || ::fast_io::constructible_to_os_c_str<NewPath>)
inline void native_renameat(unix_v6_fs_dirent fsd, unix_v6_at_entry newent, NewPath const &newpath)
{
	unix_v6_renameat(fsd, newent, newpath);
}

// 9. `chdir` & `sync`
template <typename PathType>
	requires(::std::convertible_to<PathType const &, char const *> || ::fast_io::constructible_to_os_c_str<PathType>)
inline void unix_v6_chdir(PathType const &path)
{
	unix_v6::details::v6_with_cstr(path, [&](char const *p) {
		auto const r{unix_v6::details::v6_syscall_indir(unix_v6::details::sys_chdir_nr, 0, unix_v6::details::ptr_to_u16(p))};
		if (r.carry_error)
		{
			unix_v6::details::throw_v6_error(r.r0);
		}
	});
}

inline void unix_v6_sync() noexcept
{
	unix_v6::details::v6_syscall_r0_only(unix_v6::details::sys_sync_nr, 0);
}

// ============================================================================
// 10. AUTHENTIC `ENOSYS` OPERATIONS (NOT PRESENT IN 1975 BELL LABS UNIX V6)
// ============================================================================

// Symbolic links were introduced in 4.1aBSD (1982); UNIX V6 has only hard links (`sys link`).
template <typename OldPath, typename NewPath>
inline void unix_v6_symlinkat([[maybe_unused]] OldPath const &, [[maybe_unused]] unix_v6_at_entry,
							  [[maybe_unused]] NewPath const &)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

template <typename OldPath, typename NewPath>
inline void native_symlinkat(OldPath const &oldpath, unix_v6_at_entry newent, NewPath const &newpath)
{
	unix_v6_symlinkat(oldpath, newent, newpath);
}

// `readlink` / `readlinkat`: no symlinks exist in UNIX V6 -> `ENOSYS`.
template <::std::integral char_type = char, typename PathType>
inline void unix_v6_readlinkat([[maybe_unused]] unix_v6_at_entry, [[maybe_unused]] PathType const &)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

template <::std::integral char_type = char, typename PathType>
inline void native_readlinkat(unix_v6_at_entry ent, PathType const &path)
{
	unix_v6_readlinkat<char_type>(ent, path);
}

// `utime` / `utimensat`: `sys utime` (`nr = 30`) did not exist until UNIX V7 (1979); V6 slot 30 (`smdate`) was `nosys`.
template <typename PathType, typename TimeOpt = ::std::uint_least32_t>
inline void unix_v6_utimensat([[maybe_unused]] unix_v6_at_entry, [[maybe_unused]] PathType const &,
							  [[maybe_unused]] TimeOpt = {}, [[maybe_unused]] TimeOpt = {},
							  [[maybe_unused]] TimeOpt = {},
							  [[maybe_unused]] unix_v6_at_flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

template <typename PathType, typename TimeOpt = ::std::uint_least32_t>
inline void native_utimensat(unix_v6_at_entry ent, PathType const &path,
							 TimeOpt creation_time = {}, TimeOpt last_access_time = {},
							 TimeOpt last_modification_time = {},
							 unix_v6_at_flags flags = unix_v6_at_flags::symlink_nofollow)
{
	unix_v6_utimensat(ent, path, creation_time, last_access_time, last_modification_time, flags);
}

// Per-descriptor `fsync` / `fdatasync` / `ftruncate` / `fchdir` / `pread` / `pwrite` / `mmap` / `copy_file_range`:
// all absent in 1975 UNIX V6 -> deterministic `ENOSYS`.
template <::std::integral ch_type>
inline void unix_v6_fsync([[maybe_unused]] basic_unix_v6_io_observer<ch_type>)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

template <::std::integral ch_type>
inline void unix_v6_fdatasync([[maybe_unused]] basic_unix_v6_io_observer<ch_type>)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

template <::std::integral ch_type>
inline void unix_v6_ftruncate([[maybe_unused]] basic_unix_v6_io_observer<ch_type>, [[maybe_unused]] ::std::uintmax_t)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

inline void unix_v6_fchdir([[maybe_unused]] int)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

inline void *unix_v6_mmap([[maybe_unused]] void *, [[maybe_unused]] ::std::size_t, [[maybe_unused]] int,
						  [[maybe_unused]] int, [[maybe_unused]] int, [[maybe_unused]] ::std::ptrdiff_t)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

inline void unix_v6_copy_file_range([[maybe_unused]] int, [[maybe_unused]] int, [[maybe_unused]] ::std::size_t)
{
	unix_v6::details::throw_v6_error(unix_v6::enosys_value);
}

} // namespace fast_io

#endif
