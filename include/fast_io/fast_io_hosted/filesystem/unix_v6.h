#pragma once

/*
 * ============================================================================
 * BELL LABS UNIX V6 (1975) DIRECTORY ITERATION & RECURSIVE TRAVERSAL
 * ============================================================================
 *
 * Implements single-level (`current(at(dir))`) and arbitrary-depth recursive
 * (`recursive(at(dir))` with `depth(it)`) directory traversal over authentic
 * 16-byte Sixth Edition UNIX directory slots (`v6_direct`: 2-byte `d_ino` +
 * 14-byte `d_name[14]`).
 */

#if defined(__pdp11__)

#include "unix_v6_at.h"

namespace fast_io
{

namespace unix_v6::details
{

inline constexpr ::std::size_t max_v6_recursion_depth{12u};

template <bool stem, ::std::integral return_char_type>
	requires(sizeof(return_char_type) == 1u)
inline constexpr ::std::conditional_t<
	stem, ::fast_io::manipulators::basic_os_str_known_size_without_null_terminated<return_char_type>,
	::fast_io::manipulators::basic_os_c_str_with_known_size<return_char_type>>
v6_find_dot_and_sep(char const *beg_ptr, ::std::size_t namlen) noexcept
{
	using ret_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
		[[__gnu__::__may_alias__]]
#endif
		= return_char_type const *;
	char const *ed_ptr{beg_ptr + namlen};
	char const *f{beg_ptr};
	for (char const *cur{ed_ptr}; beg_ptr != cur; --cur)
	{
		if (cur[-1] == '.')
		{
			f = cur;
			break;
		}
	}
	::std::size_t diff{static_cast<::std::size_t>(f - beg_ptr)};
	if (diff < 2u || (diff == 2u && 2u < namlen && *beg_ptr == '.'))
	{
		if constexpr (stem)
		{
			return {reinterpret_cast<ret_ptr>(beg_ptr), namlen};
		}
		else
		{
			return {reinterpret_cast<ret_ptr>(ed_ptr), 0u};
		}
	}
	if constexpr (stem)
	{
		return {reinterpret_cast<ret_ptr>(beg_ptr), diff - 1u};
	}
	else
	{
		--f;
		return {reinterpret_cast<ret_ptr>(f), static_cast<::std::size_t>(ed_ptr - f)};
	}
}

inline ::std::uint_least8_t v6_extract_namlen(char const (&raw_name)[14], char (&out_name)[15]) noexcept
{
	::std::uint_least8_t len{};
	for (; len != 14u && raw_name[len] != '\0'; ++len)
	{
		out_name[len] = raw_name[len];
	}
	out_name[len] = '\0';
	return len;
}

inline file_type v6_probe_entry_type(unix_v6_at_entry dir_ent, char const *entry_name) noexcept
{
	char resolved[max_v6_path_bytes];
	if (entry_name[0] == '\0')
	{
		return file_type::not_found;
	}
	char const *base{dir_ent.dir_path};
	char const *rp{entry_name};
	if (base != nullptr && base[0] != '\0' && !(base[0] == '.' && base[1] == '\0'))
	{
		if (!v6_append_dot_component(base, entry_name, resolved))
		{
			return file_type::unknown;
		}
		rp = resolved;
	}
	v6_stat st{};
	auto const sr{v6_syscall_indir(sys_stat_nr, 0, ptr_to_u16(rp), ptr_to_u16(__builtin_addressof(st)))};
	if (sr.carry_error)
	{
		return file_type::unknown;
	}
	return v6_flags_to_file_type(st.st_flags);
}

struct v6_dir_cursor_state
{
	int dir_fd{-1};
	char const *dir_path{};
	::std::uint_least16_t d_ino{};
	char d_name[15]{};
	::std::uint_least8_t d_namlen{};
	file_type d_type{file_type::unknown};
};

} // namespace unix_v6::details

struct unix_v6_directory_entry
{
	using native_char_type = char;
	using char_type = char8_t;
	unix_v6::details::v6_dir_cursor_state const *cursor{};

	inline explicit constexpr operator unix_v6_dir_io_observer() const noexcept
	{
		return {cursor->dir_fd, cursor->dir_path};
	}
};

inline constexpr unix_v6_at_entry at(unix_v6_directory_entry ent) noexcept
{
	return {ent.cursor->dir_fd, ent.cursor->dir_path};
}

inline constexpr unix_v6_fs_dirent drt(unix_v6_directory_entry ent) noexcept
{
	return {{ent.cursor->dir_fd, ent.cursor->dir_path}, ent.cursor->d_name};
}

inline constexpr ::fast_io::manipulators::basic_os_c_str_with_known_size<char>
native_filename(unix_v6_directory_entry ent) noexcept
{
	return {ent.cursor->d_name, ent.cursor->d_namlen};
}

inline ::fast_io::manipulators::basic_os_c_str_with_known_size<char8_t>
u8filename(unix_v6_directory_entry ent) noexcept
{
	using char8_may_alias_const_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
		[[__gnu__::__may_alias__]]
#endif
		= char8_t const *;
	return {reinterpret_cast<char8_may_alias_const_ptr>(ent.cursor->d_name), ent.cursor->d_namlen};
}

inline constexpr ::std::uint_least64_t inode_ul64(unix_v6_directory_entry ent) noexcept
{
	return static_cast<::std::uint_least64_t>(ent.cursor->d_ino);
}

inline constexpr file_type type(unix_v6_directory_entry ent) noexcept
{
	return ent.cursor->d_type;
}

inline constexpr bool is_dot(unix_v6_directory_entry ent) noexcept
{
	char const *n{ent.cursor->d_name};
	return n[0] == '.' && (n[1] == '\0' || (n[1] == '.' && n[2] == '\0'));
}

inline auto native_extension(unix_v6_directory_entry ent) noexcept
{
	return unix_v6::details::v6_find_dot_and_sep<false, char>(ent.cursor->d_name, ent.cursor->d_namlen);
}

inline auto native_stem(unix_v6_directory_entry ent) noexcept
{
	return unix_v6::details::v6_find_dot_and_sep<true, char>(ent.cursor->d_name, ent.cursor->d_namlen);
}

inline auto u8extension(unix_v6_directory_entry ent) noexcept
{
	return unix_v6::details::v6_find_dot_and_sep<false, char8_t>(ent.cursor->d_name, ent.cursor->d_namlen);
}

inline auto u8stem(unix_v6_directory_entry ent) noexcept
{
	return unix_v6::details::v6_find_dot_and_sep<true, char8_t>(ent.cursor->d_name, ent.cursor->d_namlen);
}

inline cross_code_cvt_t<char8_t> print_alias_define(io_alias_t, unix_v6_directory_entry ent) noexcept
{
	using char8_const_may_alias_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
		[[__gnu__::__may_alias__]]
#endif
		= char8_t const *;
	return {{reinterpret_cast<char8_const_may_alias_ptr>(ent.cursor->d_name), ent.cursor->d_namlen}};
}

// ============================================================================
// SINGLE-LEVEL DIRECTORY ITERATOR (`current(unix_v6_at_entry)`)
// ============================================================================

struct unix_v6_directory_generator
{
	unix_v6_directory_file dir_fl{};
	mutable unix_v6::v6_direct batch[8]{};
	mutable ::std::uint_least8_t batch_idx{};
	mutable ::std::uint_least8_t batch_len{};
	mutable bool finished{true};
	mutable unix_v6::details::v6_dir_cursor_state current_entry{};

	bool step_next() const
	{
		int const fd{dir_fl.native_handle()};
		if (fd < 0)
		{
			finished = true;
			return false;
		}
		for (;;)
		{
			if (batch_idx >= batch_len)
			{
				auto const rd{unix_v6::details::v6_syscall_indir(
					unix_v6::details::sys_read_nr,
					static_cast<::std::int_least16_t>(fd),
					unix_v6::details::ptr_to_u16(batch),
					sizeof(batch))};
				if (rd.carry_error)
				{
					unix_v6::details::throw_v6_error(rd.r0);
				}
				::std::uint_least16_t const bytes{static_cast<::std::uint_least16_t>(rd.r0)};
				batch_len = static_cast<::std::uint_least8_t>(bytes / sizeof(unix_v6::v6_direct));
				batch_idx = 0u;
				if (batch_len == 0u)
				{
					finished = true;
					return false;
				}
			}
			auto const &slot{batch[batch_idx++]};
			if (slot.d_ino == 0u)
			{
				continue;
			}
			current_entry.dir_fd = fd;
			current_entry.dir_path = dir_fl.c_str();
			current_entry.d_ino = slot.d_ino;
			current_entry.d_namlen = unix_v6::details::v6_extract_namlen(slot.d_name, current_entry.d_name);
			current_entry.d_type = unix_v6::details::v6_probe_entry_type(
				{fd, dir_fl.c_str()}, current_entry.d_name);
			finished = false;
			return true;
		}
	}
};

struct unix_v6_directory_iterator
{
	unix_v6_directory_generator const *gen{};
};

inline unix_v6_directory_entry operator*(unix_v6_directory_iterator it) noexcept
{
	return {__builtin_addressof(it.gen->current_entry)};
}

inline unix_v6_directory_iterator &operator++(unix_v6_directory_iterator &it)
{
	it.gen->step_next();
	return it;
}

inline constexpr bool operator==(::std::default_sentinel_t, unix_v6_directory_iterator it) noexcept
{
	return it.gen == nullptr || it.gen->finished;
}

inline constexpr bool operator==(unix_v6_directory_iterator it, ::std::default_sentinel_t) noexcept
{
	return it.gen == nullptr || it.gen->finished;
}

inline constexpr bool operator!=(::std::default_sentinel_t, unix_v6_directory_iterator it) noexcept
{
	return it.gen != nullptr && !it.gen->finished;
}

inline constexpr bool operator!=(unix_v6_directory_iterator it, ::std::default_sentinel_t) noexcept
{
	return it.gen != nullptr && !it.gen->finished;
}

inline unix_v6_directory_iterator begin(unix_v6_directory_generator const &gen)
{
	int const fd{gen.dir_fl.native_handle()};
	if (fd < 0)
	{
		gen.finished = true;
		return {__builtin_addressof(gen)};
	}
	unix_v6::details::v6_seek_bytes(fd, 0, seekdir::beg);
	gen.batch_idx = 0u;
	gen.batch_len = 0u;
	gen.finished = false;
	gen.step_next();
	return {__builtin_addressof(gen)};
}

inline constexpr ::std::default_sentinel_t end(unix_v6_directory_generator const &) noexcept
{
	return {};
}

inline unix_v6_directory_generator current(unix_v6_at_entry ent)
{
	return {.dir_fl = unix_v6_directory_file(ent, "")};
}

// ============================================================================
// RECURSIVE DIRECTORY ITERATOR (`recursive(unix_v6_at_entry)` + `depth(it)`)
// ============================================================================

struct unix_v6_recursive_directory_generator
{
	struct frame_t
	{
		int fd{-1};
		::std::uint_least16_t path_len{};
		::std::uint_least32_t next_offset{};
	};

	unix_v6_directory_file root_dir{};
	mutable frame_t frames[unix_v6::details::max_v6_recursion_depth]{};
	mutable ::std::size_t active_frames{};
	mutable char rolling_path[unix_v6::details::max_v6_path_bytes]{};
	mutable bool descend_pending{};
	mutable unix_v6::details::v6_dir_cursor_state current_entry{};

	inline constexpr unix_v6_recursive_directory_generator() noexcept = default;

	inline explicit unix_v6_recursive_directory_generator(unix_v6_directory_file &&root) noexcept
		: root_dir(static_cast<unix_v6_directory_file &&>(root))
	{
	}

	inline unix_v6_recursive_directory_generator(unix_v6_recursive_directory_generator const &) = delete;
	inline unix_v6_recursive_directory_generator &operator=(unix_v6_recursive_directory_generator const &) = delete;

	inline unix_v6_recursive_directory_generator(unix_v6_recursive_directory_generator &&other) noexcept
		: root_dir(static_cast<unix_v6_directory_file &&>(other.root_dir)),
		  active_frames(other.active_frames),
		  descend_pending(other.descend_pending),
		  current_entry(other.current_entry)
	{
		for (::std::size_t i{}; i != unix_v6::details::max_v6_recursion_depth; ++i)
		{
			frames[i] = other.frames[i];
			other.frames[i] = {};
		}
		for (::std::size_t i{}; i != sizeof(rolling_path); ++i)
		{
			rolling_path[i] = other.rolling_path[i];
			if (rolling_path[i] == '\0')
			{
				break;
			}
		}
		if (active_frames != 0u)
		{
			current_entry.dir_path = rolling_path;
		}
		other.active_frames = 0u;
		other.descend_pending = false;
	}

	void close_pushed_frames() const noexcept
	{
		while (active_frames > 1u)
		{
			--active_frames;
			if (frames[active_frames].fd >= 0)
			{
				unix_v6::details::v6_syscall_r0_only(
					unix_v6::details::sys_close_nr,
					static_cast<::std::int_least16_t>(frames[active_frames].fd));
				frames[active_frames].fd = -1;
			}
		}
		active_frames = 0u;
		descend_pending = false;
	}

	inline ~unix_v6_recursive_directory_generator()
	{
		close_pushed_frames();
	}

	void start() const
	{
		close_pushed_frames();
		int const rfd{root_dir.native_handle()};
		if (rfd < 0)
		{
			return;
		}
		char const *rpath{root_dir.c_str()};
		::std::size_t const rlen{unix_v6::details::v6_cstr_len(rpath)};
		for (::std::size_t i{}; i != rlen; ++i)
		{
			rolling_path[i] = rpath[i];
		}
		rolling_path[rlen] = '\0';
		unix_v6::details::v6_seek_bytes(rfd, 0, seekdir::beg);
		frames[0] = {rfd, static_cast<::std::uint_least16_t>(rlen), 0u};
		active_frames = 1u;
		descend_pending = false;
		step_next();
	}

	bool step_next() const
	{
		if (active_frames == 0u)
		{
			return false;
		}
		if (descend_pending)
		{
			descend_pending = false;
			if (active_frames >= unix_v6::details::max_v6_recursion_depth)
			{
				unix_v6::details::throw_v6_error(unix_v6::einval_value);
			}
			::std::size_t const cur_len{frames[active_frames - 1u].path_len};
			bool const is_dot_root{cur_len == 1u && rolling_path[0] == '.'};
			::std::size_t new_len{};
			if (is_dot_root)
			{
				for (::std::uint_least8_t i{}; i != current_entry.d_namlen; ++i)
				{
					rolling_path[new_len++] = current_entry.d_name[i];
				}
				rolling_path[new_len] = '\0';
			}
			else
			{
				bool const need_sep{cur_len != 0u && rolling_path[cur_len - 1u] != '/'};
				if (cur_len + (need_sep ? 1u : 0u) + current_entry.d_namlen >= sizeof(rolling_path))
				{
					unix_v6::details::throw_v6_error(unix_v6::einval_value);
				}
				new_len = cur_len;
				if (need_sep)
				{
					rolling_path[new_len++] = '/';
				}
				for (::std::uint_least8_t i{}; i != current_entry.d_namlen; ++i)
				{
					rolling_path[new_len++] = current_entry.d_name[i];
				}
				rolling_path[new_len] = '\0';
			}
			int const child_fd{
				unix_v6::details::v6_open_cstr(rolling_path, open_mode::in | open_mode::directory, static_cast<perms>(0))};
			frames[active_frames++] = {child_fd, static_cast<::std::uint_least16_t>(new_len), 0u};
		}

		while (active_frames != 0u)
		{
			auto &top{frames[active_frames - 1u]};
			unix_v6::details::v6_seek_bytes(top.fd, static_cast<::fast_io::intfpos_t>(top.next_offset), seekdir::beg);
			unix_v6::v6_direct slot{};
			auto const rd{unix_v6::details::v6_syscall_indir(
				unix_v6::details::sys_read_nr,
				static_cast<::std::int_least16_t>(top.fd),
				unix_v6::details::ptr_to_u16(__builtin_addressof(slot)),
				sizeof(slot))};
			if (rd.carry_error)
			{
				unix_v6::details::throw_v6_error(rd.r0);
			}
			if (static_cast<::std::uint_least16_t>(rd.r0) < sizeof(slot))
			{
				// Pop exhausted directory level
				if (active_frames > 1u)
				{
					unix_v6::details::v6_syscall_r0_only(
						unix_v6::details::sys_close_nr, static_cast<::std::int_least16_t>(top.fd));
					top.fd = -1;
					--active_frames;
					auto const &parent{frames[active_frames - 1u]};
					if (parent.path_len == 1u && root_dir.c_str()[0] == '.' && root_dir.c_str()[1] == '\0')
					{
						rolling_path[0] = '.';
						rolling_path[1] = '\0';
					}
					else
					{
						rolling_path[parent.path_len] = '\0';
					}
				}
				else
				{
					active_frames = 0u;
				}
				continue;
			}
			top.next_offset += sizeof(slot);
			if (slot.d_ino == 0u || unix_v6::details::v6_is_dot_slot(slot.d_name))
			{
				continue;
			}
			current_entry.dir_fd = top.fd;
			current_entry.dir_path = rolling_path;
			current_entry.d_ino = slot.d_ino;
			current_entry.d_namlen = unix_v6::details::v6_extract_namlen(slot.d_name, current_entry.d_name);
			current_entry.d_type = unix_v6::details::v6_probe_entry_type(
				{top.fd, rolling_path}, current_entry.d_name);
			descend_pending = (current_entry.d_type == file_type::directory);
			return true;
		}
		return false;
	}
};

struct unix_v6_recursive_directory_iterator
{
	unix_v6_recursive_directory_generator const *gen{};
};

inline unix_v6_directory_entry operator*(unix_v6_recursive_directory_iterator it) noexcept
{
	return {__builtin_addressof(it.gen->current_entry)};
}

inline unix_v6_recursive_directory_iterator &operator++(unix_v6_recursive_directory_iterator &it)
{
	it.gen->step_next();
	return it;
}

inline constexpr ::std::size_t depth(unix_v6_recursive_directory_iterator it) noexcept
{
	return (it.gen == nullptr || it.gen->active_frames == 0u) ? 0u : (it.gen->active_frames - 1u);
}

inline constexpr bool operator==(::std::default_sentinel_t, unix_v6_recursive_directory_iterator it) noexcept
{
	return it.gen == nullptr || it.gen->active_frames == 0u;
}

inline constexpr bool operator==(unix_v6_recursive_directory_iterator it, ::std::default_sentinel_t) noexcept
{
	return it.gen == nullptr || it.gen->active_frames == 0u;
}

inline constexpr bool operator!=(::std::default_sentinel_t, unix_v6_recursive_directory_iterator it) noexcept
{
	return it.gen != nullptr && it.gen->active_frames != 0u;
}

inline constexpr bool operator!=(unix_v6_recursive_directory_iterator it, ::std::default_sentinel_t) noexcept
{
	return it.gen != nullptr && it.gen->active_frames != 0u;
}

inline unix_v6_recursive_directory_iterator begin(unix_v6_recursive_directory_generator const &gen)
{
	gen.start();
	return {__builtin_addressof(gen)};
}

inline constexpr ::std::default_sentinel_t end(unix_v6_recursive_directory_generator const &) noexcept
{
	return {};
}

inline unix_v6_recursive_directory_generator recursive(unix_v6_at_entry ent)
{
	return unix_v6_recursive_directory_generator{unix_v6_directory_file(ent, "")};
}

} // namespace fast_io

#endif
