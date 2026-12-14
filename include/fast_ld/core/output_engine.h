#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#if !defined(_WIN32)
#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <process.h>
#endif

#include <fast_io.h>
#include <fast_io_device.h>

#include "input_engine.h"

namespace fast_ld::core
{

/// @brief Splits a filesystem path into `(parent_directory, filename)` across POSIX `/` and Windows `\\`.
[[nodiscard]] inline constexpr ::std::pair<::std::string_view, ::std::string_view>
split_parent_and_filename(::std::string_view full_path) noexcept
{
	::std::size_t last_sep{::std::string_view::npos};
	for (::std::size_t i{}; i != full_path.size(); ++i)
	{
		if (full_path[i] == '/' || full_path[i] == '\\')
		{
			last_sep = i;
		}
	}
	if (last_sep == ::std::string_view::npos)
	{
		return {".", full_path};
	}
	if (last_sep == 0u)
	{
		return {full_path.substr(0u, 1u), full_path.substr(1u)};
	}
	return {full_path.substr(0u, last_sep), full_path.substr(last_sep + 1u)};
}

[[nodiscard]] inline constexpr bool is_null_sink_path(::std::string_view path) noexcept
{
	return path == "/dev/null" || path == "NUL" || path == "nul";
}

/// @brief Enabled by the standalone CLI driver (`src/fast_ld/main.cc`) when not under ASan/TSan so successful
///        links invoke `fast_io::fast_exit(0)` (`__NR_exit_group`) immediately after committing the output file,
///        letting kernel `exit_mm()` unmap all 200+ input `mmap`s, arena slabs, and output mappings in ONE batch
///        with zero per-VMA `munmap()` syscalls or 16-core IPI TLB shootdowns!
[[nodiscard]] inline bool &cli_fast_exit_enabled() noexcept
{
	static bool v{false};
	return v;
}

inline void maybe_cli_fast_exit_ok() noexcept
{
	if (cli_fast_exit_enabled())
	{
		::fast_io::fast_exit(0);
	}
}

/// @brief Transactional + S/P/R adaptive linker output file powered by `fast_io::native_region_file_writer` + `at(parent_dir)`:
///        - `<= 64 MiB`: `prefer_anonymous_writeback = true` + `MADV_HUGEPAGE` + `fallocate` preallocation
///          (ZERO `ext4_page_mkwrite` `#PF` page-fault storms during parallel relocation scatter-writes!).
///        - `> 64 MiB`: `MAP_SHARED` + `fallocate` + `MADV_HUGEPAGE` / FreeBSD `MAP_ALIGNED_SUPER`!
///        - Reuse eligible output mappings when enabled. Otherwise stage into a sibling file and rename it.
///          Close shared writable mappings before returning so the caller can immediately execute the output.
class transactional_output_file
{
	static inline ::std::atomic<::std::uint64_t> temp_seq_{1u};
	static inline constexpr ::std::size_t anonymous_writeback_cutoff{64u * 1024u * 1024u};

	::fast_io::dir_file parent_dir_{};
	::fast_io::native_region_file_writer writer_{};
	fld_string target_filename_{};
	fld_string temp_filename_{};
	::std::size_t total_size_{};
	bool is_null_sink_{};
	bool reused_existing_{};
	bool committed_{};

	[[nodiscard]] static ::std::uint64_t current_pid_u64() noexcept
	{
#if defined(_WIN32)
		return static_cast<::std::uint64_t>(::_getpid());
#else
		return static_cast<::std::uint64_t>(::getpid());
#endif
	}

	[[nodiscard]] static ::fast_io::perms compute_effective_perms(bool executable) noexcept
	{
#if !defined(_WIN32)
		::mode_t const cur_umask{::umask(0)};
		::umask(cur_umask);
		::mode_t const base{static_cast<::mode_t>(executable ? 0777 : 0666)};
		return static_cast<::fast_io::perms>(base & ~cur_umask);
#else
		return executable ? static_cast<::fast_io::perms>(0755) : static_cast<::fast_io::perms>(0644);
#endif
	}

public:
	transactional_output_file() noexcept = default;
	transactional_output_file(transactional_output_file const &) = delete;
	transactional_output_file &operator=(transactional_output_file const &) = delete;

	transactional_output_file(::std::string_view output_path, ::std::size_t exact_bytes, bool executable = true, bool reuse = true,
							  bool compressing = false)
		: total_size_{exact_bytes},
		  is_null_sink_{is_null_sink_path(output_path)}
	{
		::fast_io::region_writer_options opts{};
		// Compression changes the final length. Avoid dirtying the entire
		// uncompressed file, but keep larger links backed by the filesystem.
		opts.prefer_anonymous_writeback = exact_bytes <= anonymous_writeback_cutoff ||
			(compressing && exact_bytes <= (2ULL << 30u));
		opts.hugepage_hint = (exact_bytes >= (2u * 1024u * 1024u));
		opts.populate_write_hint = false;
		// Preallocate contiguous extents on new files >= 2 MiB to eliminate ext4 delayed-alloc page_mkwrite contention
		// and enable 2 MiB large file folios (also cutting munmap teardown dramatically).
		opts.preallocate_hint = !opts.prefer_anonymous_writeback && (exact_bytes >= (2u * 1024u * 1024u));
		opts.allow_anonymous_fallback = true;
		opts.async_unmap_on_close = opts.prefer_anonymous_writeback;

		::fast_io::perms const pm{compute_effective_perms(executable)};

		if (is_null_sink_)
		{
			writer_ = ::fast_io::native_region_file_writer{
				output_path,
				exact_bytes,
				::fast_io::open_mode::out | ::fast_io::open_mode::follow,
				pm,
				opts};
			return;
		}

		auto const [parent_sv, fname_sv]{split_parent_and_filename(output_path)};
		parent_dir_ = ::fast_io::dir_file{parent_sv, ::fast_io::open_mode::follow};
		target_filename_.assign(::fast_io::containers::basic_string_view<char>{fname_sv.data(), fname_sv.size()});

#if !defined(_WIN32) && !defined(__APPLE__)
		// Fast incremental-build path (warm-page-cache in-place update): reuse existing owned regular file's warm page-cache
		// blocks via `MAP_SHARED` in-place (`O_RDWR | O_NOFOLLOW` automatically fails with `ETXTBSY` if running,
		// `ENOENT` if new, or `ELOOP` if symlink, cleanly falling back to sibling `.tmp` + `renameat`!).
		// On macOS a previously executed Mach-O file needs a fresh inode
		// because XNU caches code-signing state per vnode.
		if (reuse && exact_bytes != 0u)
		{
#if defined(__cpp_exceptions)
			try
#endif
			{
				::fast_io::posix_file existing_pf{
					at(parent_dir_),
					target_filename_,
					::fast_io::open_mode::out | ::fast_io::open_mode::in};
				struct ::stat st{};
				if (::fast_io::noexcept_call(::fstat, existing_pf.native_handle(), __builtin_addressof(st)) == 0 &&
					S_ISREG(st.st_mode) && st.st_nlink == 1u && st.st_uid == ::geteuid())
				{
					::fast_io::region_writer_options reuse_opts{};
					reuse_opts.hugepage_hint = (exact_bytes >= (2u * 1024u * 1024u));
					reuse_opts.populate_write_hint = false;
					reuse_opts.preallocate_hint = (exact_bytes >= (2u * 1024u * 1024u));
					reuse_opts.allow_anonymous_fallback = true;
					reuse_opts.async_unmap_on_close = false; // Ensure `i_writecount == 0` before `commit()` returns!
					reuse_opts.prefer_anonymous_writeback = false;
					writer_ = ::fast_io::native_region_file_writer{::std::move(existing_pf), exact_bytes, reuse_opts};
					reused_existing_ = true;
					return;
				}
			}
#if defined(__cpp_exceptions)
			catch (::fast_io::error)
			{
			}
#endif
		}
#endif

		::std::uint64_t const seq{temp_seq_.fetch_add(1u, ::std::memory_order_relaxed)};
		temp_filename_ = ::fast_io::concat_fast_io(
			".", fname_sv, ".fast_ld.", current_pid_u64(), ".", seq, ".tmp");

		writer_ = ::fast_io::native_region_file_writer{
			at(parent_dir_),
			temp_filename_,
			exact_bytes,
			::fast_io::open_mode::out | ::fast_io::open_mode::in | ::fast_io::open_mode::creat | ::fast_io::open_mode::trunc,
			pm,
			opts};
	}

	~transactional_output_file() noexcept
	{
		if (!committed_ && !is_null_sink_)
		{
#if defined(__cpp_exceptions)
			try
#endif
			{
				writer_.close();
			}
#if defined(__cpp_exceptions)
			catch (...)
			{
			}
			try
#endif
			{
				if (reused_existing_ && !target_filename_.empty())
				{
					::fast_io::native_unlinkat(at(parent_dir_), target_filename_);
				}
				else if (!temp_filename_.empty())
				{
					::fast_io::native_unlinkat(at(parent_dir_), temp_filename_);
				}
			}
#if defined(__cpp_exceptions)
			catch (...)
			{
			}
#endif
		}
	}

	[[nodiscard]] bool reused_existing() const noexcept
	{
		return reused_existing_;
	}

	[[nodiscard]] ::std::byte *data() noexcept
	{
		return writer_.data();
	}

	[[nodiscard]] ::std::byte const *data() const noexcept
	{
		return writer_.data();
	}

	[[nodiscard]] ::std::size_t size() const noexcept
	{
		return total_size_;
	}

	[[nodiscard]] ::fast_io::byte_oregion_view view() noexcept
	{
		return {writer_.data(), total_size_};
	}

	[[nodiscard]] ::fast_io::byte_ioregion_view ioview() noexcept
	{
		return {writer_.data(), total_size_};
	}

	void commit(bool executable = true, ::std::size_t final_size = 0u)
	{
		if (committed_)
		{
			return;
		}
		writer_.commit(final_size ? final_size : total_size_);
		// A writable MAP_SHARED mapping may outlive waitpid during thread-group
		// teardown. Unmap synchronously to prevent ETXTBSY on an immediate exec.
		if (reused_existing_ || total_size_ > anonymous_writeback_cutoff)
		{
			writer_.close();
		}
		else if (cli_fast_exit_enabled())
		{
			writer_.close_for_process_exit();
		}
		else
		{
			writer_.close_async_unmap();
		}
		if (!is_null_sink_)
		{
			::fast_io::perms const pm{compute_effective_perms(executable)};
			if (reused_existing_)
			{
#if defined(__cpp_exceptions)
				try
#endif
				{
					::fast_io::native_fchmodat(at(parent_dir_), target_filename_, pm);
				}
#if defined(__cpp_exceptions)
				catch (::fast_io::error)
				{
				}
#endif
			}
			else
			{
#if defined(__cpp_exceptions)
				try
#endif
				{
					::fast_io::native_fchmodat(at(parent_dir_), temp_filename_, pm);
				}
#if defined(__cpp_exceptions)
				catch (::fast_io::error)
				{
				}
#endif
				::fast_io::native_renameat(at(parent_dir_), temp_filename_, at(parent_dir_), target_filename_);
			}
		}
		committed_ = true;
	}
};

#if !defined(_WIN32)
/// @brief Out-of-core streaming output engine for multi-gigabyte / 80+ GiB LLVM Debug binaries inside memory-capped cgroups:
///        - Keeps ONLY `head_buf` (`[0 .. stream_beg)`, `SHF_ALLOC` segments) and `tail_buf` (`[stream_end .. total_size)`, `.symtab`/`.strtab`/`Shdr`) in RAM.
///        - Streams the multi-tens-of-GiB non-alloc `.debug_*` middle zone `[stream_beg .. stream_end)` via parallel `4 MiB` thread-local L3 tiles + `pwrite`
///          with zero `MAP_SHARED` `ext4_page_mkwrite` page faults, fused single-pass BLAKE3/SHA `--build-id` hashing, and sliding-window page-cache eviction!
class out_of_core_stream_file
{
	using byte_alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, ::std::byte>;
	static inline ::std::atomic<::std::uint64_t> stream_seq_{1u};

	::fast_io::dir_file parent_dir_{};
	::fast_io::posix_file file_{};
	fld_string target_filename_{};
	fld_string temp_filename_{};
	::std::byte *head_buf_{};
	::std::byte *tail_buf_{};
	::std::uint64_t stream_beg_{};
	::std::uint64_t stream_end_{};
	::std::uint64_t total_size_{};
	bool reused_existing_{};
	bool committed_{};

	[[nodiscard]] static ::fast_io::perms compute_perms(bool executable) noexcept
	{
		::mode_t const cur_umask{::umask(0)};
		::umask(cur_umask);
		::mode_t const base{static_cast<::mode_t>(executable ? 0777 : 0666)};
		return static_cast<::fast_io::perms>(base & ~cur_umask);
	}

public:
	out_of_core_stream_file() noexcept = default;
	out_of_core_stream_file(out_of_core_stream_file const &) = delete;
	out_of_core_stream_file &operator=(out_of_core_stream_file const &) = delete;

	out_of_core_stream_file(
		::std::string_view output_path,
		::std::uint64_t stream_beg,
		::std::uint64_t stream_end,
		::std::uint64_t total_bytes,
		bool executable = true)
		: stream_beg_{stream_beg},
		  stream_end_{stream_end},
		  total_size_{total_bytes}
	{
		auto const [parent_sv, fname_sv]{split_parent_and_filename(output_path)};
		parent_dir_ = ::fast_io::dir_file{parent_sv, ::fast_io::open_mode::follow};
		target_filename_.assign(::fast_io::containers::basic_string_view<char>{fname_sv.data(), fname_sv.size()});
		::fast_io::perms const pm{compute_perms(executable)};

#if !defined(__APPLE__)
#if defined(__cpp_exceptions)
		try
#endif
		{
			::fast_io::posix_file existing_pf{
				at(parent_dir_),
				target_filename_,
				::fast_io::open_mode::out | ::fast_io::open_mode::in};
			struct ::stat st{};
			if (::fast_io::noexcept_call(::fstat, existing_pf.native_handle(), __builtin_addressof(st)) == 0 &&
				S_ISREG(st.st_mode) && st.st_nlink == 1u && st.st_uid == ::geteuid())
			{
				file_ = ::std::move(existing_pf);
				reused_existing_ = true;
			}
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
		}
#endif
#endif

		if (!reused_existing_)
		{
			::std::uint64_t const seq{stream_seq_.fetch_add(1u, ::std::memory_order_relaxed)};
			temp_filename_ = ::fast_io::concat_fast_io(
				".", fname_sv, ".fast_ld_stream.", static_cast<::std::uint64_t>(::getpid()), ".", seq, ".tmp");
			file_ = ::fast_io::posix_file{
				at(parent_dir_),
				temp_filename_,
				::fast_io::open_mode::out | ::fast_io::open_mode::in | ::fast_io::open_mode::creat | ::fast_io::open_mode::trunc,
				pm};
		}

		int const fd{file_.native_handle()};
		if (::ftruncate(fd, static_cast<::off_t>(total_size_)) != 0) [[unlikely]]
		{
#if defined(__cpp_exceptions)
			::fast_io::throw_posix_error();
#else
			::fast_io::fast_terminate();
#endif
		}

		::std::size_t const head_sz{static_cast<::std::size_t>(stream_beg_)};
		::std::size_t const tail_sz{static_cast<::std::size_t>(total_size_ - stream_end_)};
		head_buf_ = byte_alloc::allocate(head_sz == 0u ? 1u : head_sz);
		tail_buf_ = byte_alloc::allocate(tail_sz == 0u ? 1u : tail_sz);
		if (head_buf_ == nullptr || tail_buf_ == nullptr) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		if (head_sz != 0u)
		{
			__builtin_memset(head_buf_, 0, head_sz);
		}
		if (tail_sz != 0u)
		{
			__builtin_memset(tail_buf_, 0, tail_sz);
		}
	}

	~out_of_core_stream_file() noexcept
	{
		::std::size_t const head_sz{static_cast<::std::size_t>(stream_beg_)};
		::std::size_t const tail_sz{static_cast<::std::size_t>(total_size_ - stream_end_)};
		if (head_buf_ != nullptr)
		{
			byte_alloc::deallocate_n(head_buf_, head_sz == 0u ? 1u : head_sz);
			head_buf_ = nullptr;
		}
		if (tail_buf_ != nullptr)
		{
			byte_alloc::deallocate_n(tail_buf_, tail_sz == 0u ? 1u : tail_sz);
			tail_buf_ = nullptr;
		}
		if (!committed_)
		{
#if defined(__cpp_exceptions)
			try
#endif
			{
				file_.close();
			}
#if defined(__cpp_exceptions)
			catch (...)
			{
			}
			try
#endif
			{
				if (reused_existing_ && !target_filename_.empty())
				{
					::fast_io::native_unlinkat(at(parent_dir_), target_filename_);
				}
				else if (!temp_filename_.empty())
				{
					::fast_io::native_unlinkat(at(parent_dir_), temp_filename_);
				}
			}
#if defined(__cpp_exceptions)
			catch (...)
			{
			}
#endif
		}
	}

	[[nodiscard]] int native_fd() const noexcept
	{
		return file_.native_handle();
	}
	[[nodiscard]] ::std::byte *head_data() noexcept
	{
		return head_buf_;
	}
	[[nodiscard]] ::std::byte *tail_data() noexcept
	{
		return tail_buf_;
	}
	[[nodiscard]] ::std::size_t head_size() const noexcept
	{
		return static_cast<::std::size_t>(stream_beg_);
	}
	[[nodiscard]] ::std::size_t tail_size() const noexcept
	{
		return static_cast<::std::size_t>(total_size_ - stream_end_);
	}

	[[nodiscard]] ::std::byte *map_shared_window(::std::uint64_t file_off, ::std::size_t len) const noexcept
	{
		void *p{::mmap(
			nullptr,
			len,
			PROT_READ | PROT_WRITE,
			MAP_SHARED,
			file_.native_handle(),
			static_cast<::off_t>(file_off))};
		if (p == MAP_FAILED) [[unlikely]]
		{
			return nullptr;
		}
#if defined(MADV_HUGEPAGE)
		(void)::madvise(p, len, MADV_HUGEPAGE);
#endif
		return static_cast<::std::byte *>(p);
	}

	static void unmap_shared_window(::std::byte *ptr, ::std::size_t len) noexcept
	{
		if (ptr != nullptr && len != 0u)
		{
			(void)::munmap(ptr, len);
		}
	}

	[[nodiscard]] bool pwrite_exact(::std::uint64_t file_off, ::std::byte const *src, ::std::size_t len) const noexcept
	{
		int const fd{file_.native_handle()};
		::std::size_t done{};
		while (done < len)
		{
			ssize_t const n{::pwrite(fd, src + done, len - done, static_cast<::off_t>(file_off + done))};
			if (n > 0) [[likely]]
			{
				done += static_cast<::std::size_t>(n);
			}
			else if (n < 0 && errno == EINTR)
			{
				continue;
			}
			else
			{
				return false;
			}
		}
		return true;
	}

	void kickstart_writeback(::std::uint64_t beg, ::std::uint64_t len) const noexcept
	{
#if defined(__linux__) && defined(SYNC_FILE_RANGE_WRITE)
		(void)::sync_file_range(
			file_.native_handle(), static_cast<::off64_t>(beg), static_cast<::off64_t>(len), SYNC_FILE_RANGE_WRITE);
#else
		(void)beg;
		(void)len;
#endif
	}

	void evict_written_window(::std::uint64_t beg, ::std::uint64_t len) const noexcept
	{
#if defined(__linux__) && defined(SYNC_FILE_RANGE_WAIT_BEFORE) && defined(POSIX_FADV_DONTNEED)
		int const fd{file_.native_handle()};
		(void)::sync_file_range(
			fd, static_cast<::off64_t>(beg), static_cast<::off64_t>(len),
			SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER);
		(void)::posix_fadvise(fd, static_cast<::off_t>(beg), static_cast<::off_t>(len), POSIX_FADV_DONTNEED);
#else
		(void)beg;
		(void)len;
#endif
	}

	void commit(bool executable = true)
	{
		if (committed_)
		{
			return;
		}
		if (stream_beg_ != 0u)
		{
			if (!pwrite_exact(0ULL, head_buf_, static_cast<::std::size_t>(stream_beg_)))
			{
				::fast_io::throw_posix_error();
			}
		}
		if (total_size_ > stream_end_)
		{
			if (!pwrite_exact(stream_end_, tail_buf_, static_cast<::std::size_t>(total_size_ - stream_end_)))
			{
				::fast_io::throw_posix_error();
			}
		}
		file_.close();

		::fast_io::perms const pm{compute_perms(executable)};
		if (reused_existing_)
		{
#if defined(__cpp_exceptions)
			try
#endif
			{
				::fast_io::native_fchmodat(at(parent_dir_), target_filename_, pm);
			}
#if defined(__cpp_exceptions)
			catch (::fast_io::error)
			{
			}
#endif
		}
		else
		{
#if defined(__cpp_exceptions)
			try
#endif
			{
				::fast_io::native_fchmodat(at(parent_dir_), temp_filename_, pm);
			}
#if defined(__cpp_exceptions)
			catch (::fast_io::error)
			{
			}
#endif
			::fast_io::native_renameat(at(parent_dir_), temp_filename_, at(parent_dir_), target_filename_);
		}
		committed_ = true;
	}
};
#endif

} // namespace fast_ld::core
