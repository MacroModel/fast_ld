#pragma once

#if !defined(_WIN32) && !defined(__MSDOS__) && !defined(__wasi__) && !defined(__SINGLE_THREAD__) && \
	__has_include(<pthread.h>)
#include <pthread.h>
#endif

namespace fast_io
{

struct region_writer_options
{
	bool hugepage_hint{true};
	bool populate_write_hint{};
	bool preallocate_hint{};
	bool allow_anonymous_fallback{true};
	bool async_unmap_on_close{true};
	bool prefer_anonymous_writeback{};
};

class allocation_region_file_writer
{
public:
	using value_type = ::std::byte;
	using pointer = ::std::byte *;
	using const_pointer = ::std::byte const *;

private:
	::std::byte *buf{};
	::std::size_t cur_size{};
	::std::size_t cap_size{};
	int owned_fd{-1};
	bool committed{};

	static ::std::byte *alloc_bytes(::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (n == 0u)
		{
			return nullptr;
		}
#if FAST_IO_HAS_BUILTIN(__builtin_malloc)
		void *p{__builtin_malloc(n)};
#else
		void *p{::std::malloc(n)};
#endif
		if (p == nullptr) [[unlikely]]
		{
			raise_posix_error(ENOMEM);
		}
		return static_cast<::std::byte *>(p);
	}

	static void free_bytes(::std::byte *p) noexcept
	{
		if (p != nullptr)
		{
#if FAST_IO_HAS_BUILTIN(__builtin_free)
			__builtin_free(p);
#else
			::std::free(p);
#endif
		}
	}

	void destroy_nothrow() noexcept
	{
		if (owned_fd != -1)
		{
			int const fd{owned_fd};
			owned_fd = -1;
			if (buf != nullptr && cur_size != 0u)
			{
				::fast_io::details::close_allocation_file_loader_impl(
					fd, reinterpret_cast<char *>(buf), reinterpret_cast<char *>(buf + cur_size));
				buf = nullptr;
				cur_size = 0u;
				cap_size = 0u;
				return;
			}
#if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__WINE__) && !defined(__BIONIC__)
			::fast_io::noexcept_call(::_close, fd);
#else
			::fast_io::noexcept_call(::close, fd);
#endif
		}
		free_bytes(buf);
		buf = nullptr;
		cur_size = 0u;
		cap_size = 0u;
	}

	void flush_and_free() FAST_IO_HERBCEPTIONS_THROWS
	{
		if (owned_fd != -1)
		{
			int const fd{owned_fd};
			owned_fd = -1;
			if (buf != nullptr && cur_size != 0u)
			{
				posix_io_observer piob{fd};
				::fast_io::operations::decay::write_all_bytes_decay(piob, buf, buf + cur_size);
			}
#if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__WINE__) && !defined(__BIONIC__)
			::fast_io::noexcept_call(::_close, fd);
#else
			::fast_io::noexcept_call(::close, fd);
#endif
		}
		free_bytes(buf);
		buf = nullptr;
		cur_size = 0u;
		cap_size = 0u;
	}

public:
	inline constexpr allocation_region_file_writer() noexcept = default;

	template <::fast_io::constructible_to_os_c_str T>
	inline explicit allocation_region_file_writer(
		T const &filename, ::std::size_t reserve_bytes,
		open_mode om = open_mode::out | open_mode::creat | open_mode::trunc,
		perms pm = static_cast<perms>(436),
		[[maybe_unused]] region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		posix_file pf(filename, om, pm);
		buf = alloc_bytes(reserve_bytes);
		cur_size = reserve_bytes;
		cap_size = reserve_bytes;
		owned_fd = pf.release();
	}

	template <::fast_io::constructible_to_os_c_str T>
	inline explicit allocation_region_file_writer(
		native_at_entry ent, T const &filename, ::std::size_t reserve_bytes,
		open_mode om = open_mode::out | open_mode::creat | open_mode::trunc,
		perms pm = static_cast<perms>(436),
		[[maybe_unused]] region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		posix_file pf(ent, filename, om, pm);
		buf = alloc_bytes(reserve_bytes);
		cur_size = reserve_bytes;
		cap_size = reserve_bytes;
		owned_fd = pf.release();
	}

	inline allocation_region_file_writer(allocation_region_file_writer const &)
		FAST_IO_DELETED_REASON("allocation_region_file_writer uniquely owns file descriptor and buffer");
	inline allocation_region_file_writer &operator=(allocation_region_file_writer const &)
		FAST_IO_DELETED_REASON("allocation_region_file_writer uniquely owns file descriptor and buffer");

	inline constexpr allocation_region_file_writer(allocation_region_file_writer &&other) noexcept
		: buf(other.buf), cur_size(other.cur_size), cap_size(other.cap_size),
		  owned_fd(other.owned_fd), committed(other.committed)
	{
		other.buf = nullptr;
		other.cur_size = 0u;
		other.cap_size = 0u;
		other.owned_fd = -1;
		other.committed = false;
	}

	inline allocation_region_file_writer &operator=(allocation_region_file_writer &&other) noexcept
	{
		if (__builtin_addressof(other) == this) [[unlikely]]
		{
			return *this;
		}
		destroy_nothrow();
		buf = other.buf;
		cur_size = other.cur_size;
		cap_size = other.cap_size;
		owned_fd = other.owned_fd;
		committed = other.committed;
		other.buf = nullptr;
		other.cur_size = 0u;
		other.cap_size = 0u;
		other.owned_fd = -1;
		other.committed = false;
		return *this;
	}

	inline constexpr pointer data() noexcept
	{
		return buf;
	}
	inline constexpr const_pointer data() const noexcept
	{
		return buf;
	}
	inline constexpr ::std::size_t size() const noexcept
	{
		return cur_size;
	}
	inline constexpr ::std::size_t capacity() const noexcept
	{
		return cap_size;
	}
	inline constexpr bool empty() const noexcept
	{
		return cur_size == 0u;
	}

	[[nodiscard]] inline constexpr ::std::byte &operator[](::std::size_t idx) const noexcept
	{
		if (idx >= cur_size) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		return buf[idx];
	}
#if (__cplusplus >= 202302L) && defined(__cpp_multidimensional_subscript) && __cpp_multidimensional_subscript >= 202110L
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_ioregion_view operator[](Pos pos, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
	{
		return subregion(pos, count);
	}
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_iregion_view operator[](Pos pos, ::std::size_t count) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return subregion(pos, count);
	}
#endif
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_ioregion_view subregion(Pos pos, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const offset{details::resolve_region_offset(cur_size, pos)};
		if (!details::region_range_valid(cur_size, offset, count)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		return {buf == nullptr ? nullptr : buf + offset, count};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_ioregion_view subregion(Off, Anchor, ::std::size_t)
		FAST_IO_DELETED_REASON("allocation_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_ioregion_view subregion(Off, ::std::size_t, Anchor)
		FAST_IO_DELETED_REASON("allocation_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_iregion_view subregion(Pos pos, ::std::size_t count) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const offset{details::resolve_region_offset(cur_size, pos)};
		if (!details::region_range_valid(cur_size, offset, count)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		return {buf == nullptr ? nullptr : buf + offset, count};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_iregion_view subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("allocation_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_iregion_view subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("allocation_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename BadPos>
		requires(!::fast_io::region_coordinate<BadPos>)
	inline constexpr void subregion(BadPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("allocation_region_file_writer::subregion() requires a single-argument region_coordinate (fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir)).");

	[[nodiscard]] inline constexpr byte_ioregion_view subregion_unchecked(::std::size_t offset, ::std::size_t count) noexcept
	{
		return {buf + offset, count};
	}

	[[nodiscard]] inline constexpr byte_iregion_view subregion_unchecked(::std::size_t offset, ::std::size_t count) const noexcept
	{
		return {buf + offset, count};
	}

	inline void commit(::std::size_t final_bytes) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (final_bytes > cap_size) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		cur_size = final_bytes;
		committed = true;
	}

	inline void close() FAST_IO_HERBCEPTIONS_THROWS
	{
		flush_and_free();
	}

	inline void close_async_unmap() FAST_IO_HERBCEPTIONS_THROWS
	{
		flush_and_free();
	}

	inline void close_for_process_exit() FAST_IO_HERBCEPTIONS_THROWS
	{
		flush_and_free();
	}

	inline ~allocation_region_file_writer()
	{
		destroy_nothrow();
	}
};

inline constexpr region_cache_policy
region_cache_policy_define(io_reserve_type_t<char, allocation_region_file_writer>) noexcept
{
	return {8u * 1024u * 1024u, 65536u, false};
}

#if !defined(_WIN32) && !defined(__MSDOS__) && (!defined(__wasm__) || defined(_WASI_EMULATED_MMAN)) && \
	!defined(_PICOLIBC__) && (!defined(__NEWLIB__) || defined(__CYGWIN__))

namespace details
{

#if !defined(__wasi__) && !defined(__SINGLE_THREAD__) && !defined(FAST_IO_SINGLE_THREAD)
struct posix_async_unmap_payload
{
	void *addr{};
	::std::size_t len{};
	int fd{-1};
};

inline void posix_async_unmap_task_leaf(void *raw, ::std::size_t) noexcept
{
	auto *p{static_cast<posix_async_unmap_payload *>(raw)};
	void *const addr{p->addr};
	::std::size_t const len{p->len};
	int const fd{p->fd};
#if FAST_IO_HAS_BUILTIN(__builtin_free)
	__builtin_free(p);
#else
	::std::free(p);
#endif
	if (addr != nullptr && addr != reinterpret_cast<void *>(static_cast<::std::intptr_t>(-1)) && len != 0u)
	{
		sys_munmap_nothrow(addr, len);
	}
	if (fd != -1)
	{
		sys_close(fd);
	}
}
#endif

inline void posix_dispatch_async_unmap(void *addr, ::std::size_t len, int fd) noexcept
{
#if !defined(__wasi__) && !defined(__SINGLE_THREAD__) && !defined(FAST_IO_SINGLE_THREAD)
	static constexpr ::std::size_t async_unmap_threshold{4u * 1024u * 1024u};
	if (len >= async_unmap_threshold)
	{
#if FAST_IO_HAS_BUILTIN(__builtin_malloc)
		auto *payload{static_cast<posix_async_unmap_payload *>(__builtin_malloc(sizeof(posix_async_unmap_payload)))};
#else
		auto *payload{static_cast<posix_async_unmap_payload *>(::std::malloc(sizeof(posix_async_unmap_payload)))};
#endif
		if (payload != nullptr)
		{
			*payload = {addr, len, fd};
			if (::fast_io::details::submit_global_detached_task(posix_async_unmap_task_leaf, payload)) [[likely]]
			{
				return;
			}
#if FAST_IO_HAS_BUILTIN(__builtin_free)
			__builtin_free(payload);
#else
			::std::free(payload);
#endif
		}
	}
#endif
	if (addr != nullptr && addr != reinterpret_cast<void *>(static_cast<::std::intptr_t>(-1)) && len != 0u)
	{
		sys_munmap_nothrow(addr, len);
	}
	if (fd != -1)
	{
		sys_close(fd);
	}
}

enum class posix_region_backing_kind : unsigned char
{
	none = 0,
	shared_mmap = 1,
	anonymous_writeback = 2,
	anonymous_discard = 3
};

struct posix_region_mapping_state
{
	::std::byte *addr{};
	::std::size_t logical_size{};
	::std::size_t mapped_size{};
	int fd{-1};
	posix_region_backing_kind kind{posix_region_backing_kind::none};
	bool async_unmap{};
};

inline void posix_apply_region_madvise([[maybe_unused]] void *addr, [[maybe_unused]] ::std::size_t bytes,
									   [[maybe_unused]] region_writer_options const &opts) noexcept
{
#if defined(MADV_HUGEPAGE)
	if (opts.hugepage_hint && bytes >= (2u * 1024u * 1024u))
	{
		::fast_io::noexcept_call(::madvise, addr, bytes, MADV_HUGEPAGE);
	}
#endif
#if defined(MADV_POPULATE_WRITE)
	if (opts.populate_write_hint && bytes != 0u)
	{
		::fast_io::noexcept_call(::madvise, addr, bytes, MADV_POPULATE_WRITE);
	}
#endif
}

inline posix_region_mapping_state posix_create_region_mapping(
	int fd, bool owns_fd, ::std::size_t reserve_bytes, region_writer_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	posix_file_factory fd_guard{owns_fd ? fd : -1};
	if (reserve_bytes == 0u)
	{
		struct ::stat st{};
		if (::fast_io::noexcept_call(::fstat, fd, __builtin_addressof(st)) == 0 && S_ISREG(st.st_mode))
		{
			posix_truncate_impl(fd, 0u);
		}
		int const saved_fd{fd_guard.fd};
		fd_guard.fd = -1;
		return {nullptr, 0u, 0u, saved_fd, posix_region_backing_kind::none, opts.async_unmap_on_close};
	}

	struct ::stat st{};
	bool const stat_ok{::fast_io::noexcept_call(::fstat, fd, __builtin_addressof(st)) == 0};
	bool const is_reg{stat_ok && S_ISREG(st.st_mode)};
	bool const is_chr{stat_ok && S_ISCHR(st.st_mode)};

	if (is_reg)
	{
		if (!opts.prefer_anonymous_writeback)
		{
			bool size_ready{static_cast<::std::uintmax_t>(st.st_size) == static_cast<::std::uintmax_t>(reserve_bytes)};
#if defined(__linux__) && defined(__NR_fallocate)
			if (opts.preallocate_hint && sizeof(::std::size_t) >= 8u &&
				static_cast<::std::uintmax_t>(st.st_size) < static_cast<::std::uintmax_t>(reserve_bytes))
			{
				if (::fast_io::system_call<__NR_fallocate, int>(fd, 0, 0u, reserve_bytes) == 0)
				{
					size_ready = true;
				}
			}
#endif
			if (!size_ready)
			{
				posix_truncate_impl(fd, reserve_bytes);
			}
			int map_flags{MAP_SHARED};
#if defined(MAP_ALIGNED_SUPER) && defined(__FreeBSD__)
			if (opts.hugepage_hint && reserve_bytes >= (2u * 1024u * 1024u))
			{
				void *super_addr{::mmap(nullptr, reserve_bytes, PROT_READ | PROT_WRITE,
										MAP_SHARED | MAP_ALIGNED_SUPER, fd, 0)};
				if (super_addr != MAP_FAILED)
				{
					int const saved_fd{fd_guard.fd};
					fd_guard.fd = -1;
					return {static_cast<::std::byte *>(super_addr), reserve_bytes, reserve_bytes,
							saved_fd, posix_region_backing_kind::shared_mmap, opts.async_unmap_on_close};
				}
			}
#endif
			void *mapped{
#if defined(__linux__) && defined(__NR_mmap) && !defined(__NR_mmap2) && !defined(__s390__) && !defined(__s390x__)
				[&]() noexcept -> void * {
					auto const r{::fast_io::system_call<__NR_mmap, ::std::intptr_t>(
						nullptr, reserve_bytes, PROT_READ | PROT_WRITE, map_flags, fd, 0u)};
					return static_cast<::std::uintptr_t>(r) >= static_cast<::std::uintptr_t>(-4095)
							   ? MAP_FAILED
							   : reinterpret_cast<void *>(static_cast<::std::uintptr_t>(r));
				}()
#else
				::mmap(nullptr, reserve_bytes, PROT_READ | PROT_WRITE, map_flags, fd, 0)
#endif
			};
			if (mapped != MAP_FAILED) [[likely]]
			{
				posix_apply_region_madvise(mapped, reserve_bytes, opts);
				int const saved_fd{fd_guard.fd};
				fd_guard.fd = -1;
				return {static_cast<::std::byte *>(mapped), reserve_bytes, reserve_bytes,
						saved_fd, posix_region_backing_kind::shared_mmap, opts.async_unmap_on_close};
			}
			if (!opts.allow_anonymous_fallback)
			{
				raise_posix_error();
			}
		}
	}
	else if (!opts.allow_anonymous_fallback)
	{
		raise_posix_error(ENODEV);
	}

	int anon_flags{MAP_PRIVATE};
#if defined(MAP_ANONYMOUS)
	anon_flags |= MAP_ANONYMOUS;
#elif defined(MAP_ANON)
	anon_flags |= MAP_ANON;
#endif
	void *anon{sys_mmap(nullptr, reserve_bytes, PROT_READ | PROT_WRITE, anon_flags, -1, 0)};
	if (reserve_bytes >= (64u * 1024u * 1024u))
	{
		posix_apply_region_madvise(anon, reserve_bytes, opts);
	}
	bool is_dev_null{};
	if (is_chr)
	{
		struct ::stat null_st{};
		if (::fast_io::noexcept_call(::stat, "/dev/null", __builtin_addressof(null_st)) == 0 &&
			S_ISCHR(null_st.st_mode) && st.st_rdev == null_st.st_rdev)
		{
			is_dev_null = true;
		}
	}
	int const saved_fd{fd_guard.fd};
	fd_guard.fd = -1;
	return {static_cast<::std::byte *>(anon),
			reserve_bytes,
			reserve_bytes,
			saved_fd,
			is_dev_null ? posix_region_backing_kind::anonymous_discard
						: posix_region_backing_kind::anonymous_writeback,
			opts.async_unmap_on_close};
}

} // namespace details

/**
 * @brief Cross-POSIX `MAP_SHARED` bounded Region output file arena with 2 MiB THP advisory hints,
 *        special-file anonymous fallback, exact commit truncation, and async background `munmap`.
 */
class posix_region_file_writer
{
public:
	using value_type = ::std::byte;
	using pointer = ::std::byte *;
	using const_pointer = ::std::byte const *;

private:
	details::posix_region_mapping_state state{};

	template <bool ThrowOnError>
	void finish_impl(bool force_async_unmap)
#if defined(__HERBCEPTIONS__)
		throws(ThrowOnError)
#else
		noexcept(!ThrowOnError)
#endif
	{
		auto cur{state};
		state = {};
		if (cur.kind == details::posix_region_backing_kind::none)
		{
			if (cur.fd != -1)
			{
				if constexpr (ThrowOnError)
				{
					details::sys_close_throw_error(cur.fd);
				}
				else
				{
					details::sys_close(cur.fd);
				}
			}
			return;
		}
		if (cur.kind == details::posix_region_backing_kind::anonymous_writeback &&
			cur.fd != -1 && cur.logical_size != 0u)
		{
			struct ::stat st{};
			bool const is_reg_out{
				::fast_io::noexcept_call(::fstat, cur.fd, __builtin_addressof(st)) == 0 && S_ISREG(st.st_mode)};
#if !defined(__MSDOS__)
			if (is_reg_out)
			{
				auto const *p{cur.addr};
				::std::size_t off{};
				::std::size_t rem{cur.logical_size};
				while (rem != 0u)
				{
					auto const r{::fast_io::noexcept_call(::pwrite, cur.fd, p, rem, static_cast<off_t>(off))};
					if (r <= 0) [[unlikely]]
					{
						if (errno == EINTR)
						{
							continue;
						}
						if constexpr (ThrowOnError)
						{
							int const err{errno != 0 ? errno : EIO};
							if (cur.addr != nullptr && cur.mapped_size != 0u)
							{
								details::sys_munmap_nothrow(cur.addr, cur.mapped_size);
							}
							details::sys_close(cur.fd);
							raise_posix_error(err);
						}
						else
						{
							break;
						}
					}
					p += r;
					off += static_cast<::std::size_t>(r);
					rem -= static_cast<::std::size_t>(r);
				}
				if (static_cast<::std::uintmax_t>(st.st_size) > static_cast<::std::uintmax_t>(cur.logical_size))
				{
					if constexpr (ThrowOnError)
					{
						details::posix_truncate_impl(cur.fd, cur.logical_size);
					}
					else
					{
						::fast_io::noexcept_call(::ftruncate, cur.fd, static_cast<off_t>(cur.logical_size));
					}
				}
			}
			else
#endif
			{
				if constexpr (ThrowOnError)
				{
					posix_io_observer piob{cur.fd};
					::fast_io::operations::decay::write_all_bytes_decay(piob, cur.addr, cur.addr + cur.logical_size);
				}
				else
				{
					auto const *p{cur.addr};
					::std::size_t rem{cur.logical_size};
					while (rem != 0u)
					{
						auto const r{::fast_io::noexcept_call(::write, cur.fd, p, rem)};
						if (r <= 0)
						{
							break;
						}
						p += r;
						rem -= static_cast<::std::size_t>(r);
					}
				}
			}
		}
		else if (cur.kind == details::posix_region_backing_kind::shared_mmap &&
				 cur.fd != -1 && cur.logical_size < cur.mapped_size)
		{
			if constexpr (ThrowOnError)
			{
				details::posix_truncate_impl(cur.fd, cur.logical_size);
			}
			else
			{
				::fast_io::noexcept_call(::ftruncate, cur.fd, static_cast<off_t>(cur.logical_size));
			}
		}

		if (force_async_unmap || cur.async_unmap)
		{
			if (cur.fd != -1)
			{
				if constexpr (ThrowOnError)
				{
					details::sys_close_throw_error(cur.fd);
				}
				else
				{
					details::sys_close(cur.fd);
				}
				cur.fd = -1;
			}
			details::posix_dispatch_async_unmap(cur.addr, cur.mapped_size, -1);
		}
		else
		{
			if (cur.addr != nullptr && cur.mapped_size != 0u)
			{
				details::sys_munmap_nothrow(cur.addr, cur.mapped_size);
			}
			if (cur.fd != -1)
			{
				if constexpr (ThrowOnError)
				{
					details::sys_close_throw_error(cur.fd);
				}
				else
				{
					details::sys_close(cur.fd);
				}
			}
		}
	}

	void finish_internal_nothrow() noexcept
	{
		finish_impl<false>(false);
	}

	void finish_internal(bool force_async_unmap) FAST_IO_HERBCEPTIONS_THROWS
	{
		finish_impl<true>(force_async_unmap);
	}

public:
	inline constexpr posix_region_file_writer() noexcept = default;

	inline explicit posix_region_file_writer(
		posix_at_entry ent, ::std::size_t reserve_bytes, region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
		: state(details::posix_create_region_mapping(ent.fd, false, reserve_bytes, opts))
	{
	}

	inline explicit posix_region_file_writer(
		posix_file &&pf, ::std::size_t reserve_bytes, region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		int const raw_fd{pf.release()};
		state = details::posix_create_region_mapping(raw_fd, true, reserve_bytes, opts);
	}

	template <::fast_io::constructible_to_os_c_str T>
	inline explicit posix_region_file_writer(
		T const &filename, ::std::size_t reserve_bytes,
		open_mode om = open_mode::out | open_mode::in | open_mode::creat | open_mode::trunc,
		perms pm = static_cast<perms>(436),
		region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		posix_file pf(filename, om | open_mode::in | open_mode::out, pm);
		int const raw_fd{pf.release()};
		state = details::posix_create_region_mapping(raw_fd, true, reserve_bytes, opts);
	}

	template <::fast_io::constructible_to_os_c_str T>
	inline explicit posix_region_file_writer(
		native_at_entry ent, T const &filename, ::std::size_t reserve_bytes,
		open_mode om = open_mode::out | open_mode::in | open_mode::creat | open_mode::trunc,
		perms pm = static_cast<perms>(436),
		region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		posix_file pf(ent, filename, om | open_mode::in | open_mode::out, pm);
		int const raw_fd{pf.release()};
		state = details::posix_create_region_mapping(raw_fd, true, reserve_bytes, opts);
	}

	inline posix_region_file_writer(posix_region_file_writer const &)
		FAST_IO_DELETED_REASON("posix_region_file_writer uniquely owns mmap region and descriptor");
	inline posix_region_file_writer &operator=(posix_region_file_writer const &)
		FAST_IO_DELETED_REASON("posix_region_file_writer uniquely owns mmap region and descriptor");

	inline constexpr posix_region_file_writer(posix_region_file_writer &&other) noexcept
		: state(other.state)
	{
		other.state = {};
	}

	inline posix_region_file_writer &operator=(posix_region_file_writer &&other) noexcept
	{
		if (__builtin_addressof(other) == this) [[unlikely]]
		{
			return *this;
		}
		finish_internal_nothrow();
		state = other.state;
		other.state = {};
		return *this;
	}

	inline constexpr pointer data() noexcept
	{
		return state.addr;
	}
	inline constexpr const_pointer data() const noexcept
	{
		return state.addr;
	}
	inline constexpr ::std::size_t size() const noexcept
	{
		return state.logical_size;
	}
	inline constexpr ::std::size_t capacity() const noexcept
	{
		return state.mapped_size;
	}
	inline constexpr bool empty() const noexcept
	{
		return state.logical_size == 0u;
	}
	inline constexpr pointer begin() const noexcept
	{
		return state.addr;
	}
	inline constexpr pointer end() const noexcept
	{
		return state.addr == nullptr ? nullptr : state.addr + state.logical_size;
	}

	[[nodiscard]] inline constexpr ::std::byte &operator[](::std::size_t idx) const noexcept
	{
		if (idx >= state.logical_size) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		return state.addr[idx];
	}
#if (__cplusplus >= 202302L) && defined(__cpp_multidimensional_subscript) && __cpp_multidimensional_subscript >= 202110L
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_ioregion_view operator[](Pos pos, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
	{
		return subregion(pos, count);
	}
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_iregion_view operator[](Pos pos, ::std::size_t count) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return subregion(pos, count);
	}
#endif
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_ioregion_view subregion(Pos pos, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const offset{details::resolve_region_offset(state.logical_size, pos)};
		if (!details::region_range_valid(state.logical_size, offset, count)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		return {state.addr == nullptr ? nullptr : state.addr + offset, count};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_ioregion_view subregion(Off, Anchor, ::std::size_t)
		FAST_IO_DELETED_REASON("posix_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_ioregion_view subregion(Off, ::std::size_t, Anchor)
		FAST_IO_DELETED_REASON("posix_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_iregion_view subregion(Pos pos, ::std::size_t count) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const offset{details::resolve_region_offset(state.logical_size, pos)};
		if (!details::region_range_valid(state.logical_size, offset, count)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		return {state.addr == nullptr ? nullptr : state.addr + offset, count};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_iregion_view subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("posix_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_iregion_view subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("posix_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename BadPos>
		requires(!::fast_io::region_coordinate<BadPos>)
	inline constexpr void subregion(BadPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("posix_region_file_writer::subregion() requires a single-argument region_coordinate (fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir)).");

	[[nodiscard]] inline constexpr byte_ioregion_view subregion_unchecked(::std::size_t offset, ::std::size_t count) noexcept
	{
		return {state.addr + offset, count};
	}

	[[nodiscard]] inline constexpr byte_iregion_view subregion_unchecked(::std::size_t offset, ::std::size_t count) const noexcept
	{
		return {state.addr + offset, count};
	}

	inline void commit(::std::size_t final_bytes) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (final_bytes > state.mapped_size) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		state.logical_size = final_bytes;
	}

	inline void close() FAST_IO_HERBCEPTIONS_THROWS
	{
		finish_internal(false);
	}

	inline void close_async_unmap() FAST_IO_HERBCEPTIONS_THROWS
	{
		finish_internal(true);
	}

	inline void close_for_process_exit() FAST_IO_HERBCEPTIONS_THROWS
	{
		auto cur{state};
		state = {};
		if (cur.kind == details::posix_region_backing_kind::anonymous_writeback &&
			cur.fd != -1 && cur.logical_size != 0u)
		{
			struct ::stat st{};
			bool const is_reg_out{
				::fast_io::noexcept_call(::fstat, cur.fd, __builtin_addressof(st)) == 0 && S_ISREG(st.st_mode)};
#if !defined(__MSDOS__)
			if (is_reg_out)
			{
				auto const *p{cur.addr};
				::std::size_t off{};
				::std::size_t rem{cur.logical_size};
				while (rem != 0u)
				{
					auto const r{::fast_io::noexcept_call(::pwrite, cur.fd, p, rem, static_cast<off_t>(off))};
					if (r <= 0) [[unlikely]]
					{
						if (errno == EINTR)
						{
							continue;
						}
						int const err{errno != 0 ? errno : EIO};
						details::sys_close(cur.fd);
						raise_posix_error(err);
					}
					p += r;
					off += static_cast<::std::size_t>(r);
					rem -= static_cast<::std::size_t>(r);
				}
				if (static_cast<::std::uintmax_t>(st.st_size) > static_cast<::std::uintmax_t>(cur.logical_size))
				{
					details::posix_truncate_impl(cur.fd, cur.logical_size);
				}
			}
			else
#endif
			{
				posix_io_observer piob{cur.fd};
				::fast_io::operations::decay::write_all_bytes_decay(piob, cur.addr, cur.addr + cur.logical_size);
			}
		}
		else if (cur.kind == details::posix_region_backing_kind::shared_mmap &&
				 cur.fd != -1 && cur.logical_size < cur.mapped_size)
		{
			details::posix_truncate_impl(cur.fd, cur.logical_size);
		}
		if (cur.fd != -1)
		{
			details::sys_close_throw_error(cur.fd);
		}
	}

	[[nodiscard]] inline constexpr int native_handle() const noexcept
	{
		return state.fd;
	}

	[[nodiscard]] inline constexpr bool is_shared_file_mapping() const noexcept
	{
		return state.kind == details::posix_region_backing_kind::shared_mmap;
	}

	inline ~posix_region_file_writer()
	{
		finish_internal_nothrow();
	}
};

inline constexpr region_cache_policy
region_cache_policy_define(io_reserve_type_t<char, posix_region_file_writer>) noexcept
{
	return {18u * 1024u * 1024u, 2u * 1024u * 1024u, true};
}
inline constexpr region_cache_policy
region_cache_policy_define(posix_region_file_writer const &w) noexcept
{
	return w.is_shared_file_mapping()
			   ? region_cache_policy{18u * 1024u * 1024u, 2u * 1024u * 1024u, true}
			   : region_cache_policy{8u * 1024u * 1024u, 262144u, false};
}

#endif

#if defined(_WIN32) || defined(__CYGWIN__)

template <::fast_io::nt_family family>
	requires(family == ::fast_io::nt_family::nt || family == ::fast_io::nt_family::zw)
class nt_family_region_file_writer
{
public:
	using value_type = ::std::byte;
	using pointer = ::std::byte *;
	using const_pointer = ::std::byte const *;

private:
	::std::byte *addr{};
	::std::size_t logical_size{};
	::std::size_t mapped_size{};
	void *file_handle{};
	bool owns_file{};
	bool async_unmap{};

	static void unmap_reaper_task_leaf(void *param, ::std::size_t) noexcept
	{
		::fast_io::win32::nt::nt_unmap_view_of_section<family == ::fast_io::nt_family::zw>(
			::fast_io::win32::nt::details::nt_file_loader_current_process(), param);
	}

	void init_from_handle(void *handle, bool own, ::std::size_t reserve_bytes,
						  bool want_async_unmap) FAST_IO_HERBCEPTIONS_THROWS
	{
		async_unmap = want_async_unmap;
		::fast_io::nt_family_file_factory<family> guard{own ? handle : nullptr};
		::fast_io::win32::nt::details::nt_truncate_impl<family == ::fast_io::nt_family::zw>(handle, reserve_bytes);
		if (reserve_bytes == 0u)
		{
			file_handle = guard.handle;
			owns_file = own;
			guard.handle = nullptr;
			return;
		}
		::fast_io::win32::nt::object_attributes objAttr{};
		objAttr.Length = sizeof(objAttr);
		::std::uint_least64_t max_sz{static_cast<::std::uint_least64_t>(reserve_bytes)};
		void *section{};
		constexpr ::std::uint_least32_t section_access{0x000F0000u | 0x0001u | 0x0002u | 0x0004u};
		constexpr ::std::uint_least32_t page_rw{0x04u};
		constexpr ::std::uint_least32_t sec_commit{0x08000000u};
		auto status{::fast_io::win32::nt::nt_create_section<family == ::fast_io::nt_family::zw>(
			__builtin_addressof(section), section_access, __builtin_addressof(objAttr),
			__builtin_addressof(max_sz), page_rw, sec_commit, handle)};
		if (status)
		{
			raise_nt_error(status);
		}
		::fast_io::basic_nt_family_file<family, char> sec_guard{section};
		void *view_base{};
		::std::size_t view_size{reserve_bytes};
		status = ::fast_io::win32::nt::nt_map_view_of_section<family == ::fast_io::nt_family::zw>(
			section, ::fast_io::win32::nt::details::nt_file_loader_current_process(),
			__builtin_addressof(view_base), 0u, 0u, nullptr, __builtin_addressof(view_size),
			static_cast<::fast_io::win32::nt::section_inherit>(2), 0u, page_rw);
		if (status)
		{
			raise_nt_error(status);
		}
		addr = static_cast<::std::byte *>(view_base);
		logical_size = reserve_bytes;
		mapped_size = reserve_bytes;
		file_handle = own ? guard.handle : handle;
		owns_file = own;
		guard.handle = nullptr;
	}

	template <bool ThrowOnError>
	void finish_nt_impl(bool force_async_unmap)
#if defined(__HERBCEPTIONS__)
		throws(ThrowOnError)
#else
		noexcept(!ThrowOnError)
#endif
	{
		auto *cur_addr{addr};
		auto const cur_log{logical_size};
		auto const cur_map{mapped_size};
		void *cur_fh{file_handle};
		bool const cur_own{owns_file};
		bool const do_async{(force_async_unmap || async_unmap) && cur_log == cur_map && cur_map >= (4u * 1024u * 1024u)};
		addr = nullptr;
		logical_size = 0u;
		mapped_size = 0u;
		file_handle = nullptr;
		owns_file = false;
		async_unmap = false;

		if (do_async && cur_addr != nullptr)
		{
			if (cur_own && cur_fh != nullptr)
			{
				auto const st{::fast_io::win32::nt::nt_close<family == ::fast_io::nt_family::zw>(cur_fh)};
				if constexpr (ThrowOnError)
				{
					if (st != 0u) [[unlikely]]
					{
						::fast_io::win32::nt::nt_unmap_view_of_section<family == ::fast_io::nt_family::zw>(
							::fast_io::win32::nt::details::nt_file_loader_current_process(), cur_addr);
						raise_nt_error(st);
					}
				}
				else
				{
					(void)st;
				}
			}
			if (::fast_io::details::submit_global_detached_task(unmap_reaper_task_leaf, cur_addr)) [[likely]]
			{
				return;
			}
			::fast_io::win32::nt::nt_unmap_view_of_section<family == ::fast_io::nt_family::zw>(
				::fast_io::win32::nt::details::nt_file_loader_current_process(), cur_addr);
			return;
		}

		if (cur_addr != nullptr)
		{
			::fast_io::win32::nt::nt_unmap_view_of_section<family == ::fast_io::nt_family::zw>(
				::fast_io::win32::nt::details::nt_file_loader_current_process(), cur_addr);
		}
		if (cur_fh != nullptr && cur_log < cur_map)
		{
			if constexpr (ThrowOnError)
			{
				::fast_io::win32::nt::details::nt_truncate_impl<family == ::fast_io::nt_family::zw>(cur_fh, cur_log);
			}
			else
			{
				::std::uint_least64_t eof{static_cast<::std::uint_least64_t>(cur_log)};
				::fast_io::win32::nt::io_status_block isb;
				::fast_io::win32::nt::nt_set_information_file<family == ::fast_io::nt_family::zw>(
					cur_fh, __builtin_addressof(isb), __builtin_addressof(eof), sizeof(eof),
					::fast_io::win32::nt::file_information_class::FileEndOfFileInformation);
			}
		}
		if (cur_own && cur_fh != nullptr)
		{
			auto const st{::fast_io::win32::nt::nt_close<family == ::fast_io::nt_family::zw>(cur_fh)};
			if constexpr (ThrowOnError)
			{
				if (st != 0u) [[unlikely]]
				{
					raise_nt_error(st);
				}
			}
			else
			{
				(void)st;
			}
		}
	}

	void finish_internal_nothrow() noexcept
	{
		finish_nt_impl<false>(false);
	}

	void finish_internal(bool force_async_unmap) FAST_IO_HERBCEPTIONS_THROWS
	{
		finish_nt_impl<true>(force_async_unmap);
	}

public:
	inline constexpr nt_family_region_file_writer() noexcept = default;

	inline explicit nt_family_region_file_writer(
		::fast_io::nt_at_entry ent, ::std::size_t reserve_bytes, region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		init_from_handle(ent.handle, false, reserve_bytes, opts.async_unmap_on_close);
	}

	inline explicit nt_family_region_file_writer(
		::fast_io::basic_nt_family_file<family, char> &&nf, ::std::size_t reserve_bytes,
		region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		void *raw{nf.release()};
		init_from_handle(raw, true, reserve_bytes, opts.async_unmap_on_close);
	}

	template <::fast_io::constructible_to_os_c_str T>
	inline explicit nt_family_region_file_writer(
		T const &filename, ::std::size_t reserve_bytes,
		open_mode om = open_mode::out | open_mode::in | open_mode::creat | open_mode::trunc,
		perms pm = static_cast<perms>(436),
		region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		::fast_io::basic_nt_family_file<family, char> nf(filename, om | open_mode::in | open_mode::out, pm);
		void *raw{nf.release()};
		init_from_handle(raw, true, reserve_bytes, opts.async_unmap_on_close);
	}

	template <::fast_io::constructible_to_os_c_str T>
	inline explicit nt_family_region_file_writer(
		::fast_io::nt_at_entry ent, T const &filename, ::std::size_t reserve_bytes,
		open_mode om = open_mode::out | open_mode::in | open_mode::creat | open_mode::trunc,
		perms pm = static_cast<perms>(436),
		region_writer_options const &opts = {}) FAST_IO_HERBCEPTIONS_THROWS
	{
		::fast_io::basic_nt_family_file<family, char> nf(ent, filename, om | open_mode::in | open_mode::out, pm);
		void *raw{nf.release()};
		init_from_handle(raw, true, reserve_bytes, opts.async_unmap_on_close);
	}

	inline nt_family_region_file_writer(nt_family_region_file_writer const &)
		FAST_IO_DELETED_REASON("nt_family_region_file_writer uniquely owns NT section view and handle");
	inline nt_family_region_file_writer &operator=(nt_family_region_file_writer const &)
		FAST_IO_DELETED_REASON("nt_family_region_file_writer uniquely owns NT section view and handle");

	inline constexpr nt_family_region_file_writer(nt_family_region_file_writer &&other) noexcept
		: addr(other.addr), logical_size(other.logical_size), mapped_size(other.mapped_size),
		  file_handle(other.file_handle), owns_file(other.owns_file), async_unmap(other.async_unmap)
	{
		other.addr = nullptr;
		other.logical_size = 0u;
		other.mapped_size = 0u;
		other.file_handle = nullptr;
		other.owns_file = false;
		other.async_unmap = false;
	}

	inline nt_family_region_file_writer &operator=(nt_family_region_file_writer &&other) noexcept
	{
		if (__builtin_addressof(other) == this) [[unlikely]]
		{
			return *this;
		}
		finish_internal_nothrow();
		addr = other.addr;
		logical_size = other.logical_size;
		mapped_size = other.mapped_size;
		file_handle = other.file_handle;
		owns_file = other.owns_file;
		async_unmap = other.async_unmap;
		other.addr = nullptr;
		other.logical_size = 0u;
		other.mapped_size = 0u;
		other.file_handle = nullptr;
		other.owns_file = false;
		other.async_unmap = false;
		return *this;
	}

	inline constexpr pointer data() noexcept
	{
		return addr;
	}
	inline constexpr const_pointer data() const noexcept
	{
		return addr;
	}
	inline constexpr void *native_handle() const noexcept
	{
		return file_handle;
	}
	inline constexpr ::std::size_t size() const noexcept
	{
		return logical_size;
	}
	inline constexpr ::std::size_t capacity() const noexcept
	{
		return mapped_size;
	}
	inline constexpr bool empty() const noexcept
	{
		return logical_size == 0u;
	}
	inline constexpr pointer begin() const noexcept
	{
		return addr;
	}
	inline constexpr pointer end() const noexcept
	{
		return addr == nullptr ? nullptr : addr + logical_size;
	}

	[[nodiscard]] inline constexpr ::std::byte &operator[](::std::size_t idx) const noexcept
	{
		if (idx >= logical_size) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		return addr[idx];
	}
#if (__cplusplus >= 202302L) && defined(__cpp_multidimensional_subscript) && __cpp_multidimensional_subscript >= 202110L
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_ioregion_view operator[](Pos pos, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
	{
		return subregion(pos, count);
	}
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_iregion_view operator[](Pos pos, ::std::size_t count) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return subregion(pos, count);
	}
#endif
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_ioregion_view subregion(Pos pos, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const offset{details::resolve_region_offset(logical_size, pos)};
		if (!details::region_range_valid(logical_size, offset, count)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		return {addr == nullptr ? nullptr : addr + offset, count};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_ioregion_view subregion(Off, Anchor, ::std::size_t)
		FAST_IO_DELETED_REASON("nt_family_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_ioregion_view subregion(Off, ::std::size_t, Anchor)
		FAST_IO_DELETED_REASON("nt_family_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_iregion_view subregion(Pos pos, ::std::size_t count) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const offset{details::resolve_region_offset(logical_size, pos)};
		if (!details::region_range_valid(logical_size, offset, count)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		return {addr == nullptr ? nullptr : addr + offset, count};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_iregion_view subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("nt_family_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_iregion_view subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("nt_family_region_file_writer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename BadPos>
		requires(!::fast_io::region_coordinate<BadPos>)
	inline constexpr void subregion(BadPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("nt_family_region_file_writer::subregion() requires a single-argument region_coordinate (fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir)).");

	[[nodiscard]] inline constexpr byte_ioregion_view subregion_unchecked(::std::size_t offset, ::std::size_t count) noexcept
	{
		return {addr + offset, count};
	}

	[[nodiscard]] inline constexpr byte_iregion_view subregion_unchecked(::std::size_t offset, ::std::size_t count) const noexcept
	{
		return {addr + offset, count};
	}

	inline void commit(::std::size_t final_bytes) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (final_bytes > mapped_size) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		logical_size = final_bytes;
	}

	inline void close() FAST_IO_HERBCEPTIONS_THROWS
	{
		finish_internal(false);
	}

	inline void close_async_unmap() FAST_IO_HERBCEPTIONS_THROWS
	{
		finish_internal(true);
	}

	inline void close_for_process_exit() FAST_IO_HERBCEPTIONS_THROWS
	{
		finish_internal(true);
	}

	inline ~nt_family_region_file_writer()
	{
		finish_internal_nothrow();
	}
};

using nt_region_file_writer = nt_family_region_file_writer<::fast_io::nt_family::nt>;
using zw_region_file_writer = nt_family_region_file_writer<::fast_io::nt_family::zw>;
using win32_region_file_writer = nt_region_file_writer;

template <::fast_io::nt_family family>
inline constexpr region_cache_policy
region_cache_policy_define(io_reserve_type_t<char, nt_family_region_file_writer<family>>) noexcept
{
	return {16u * 1024u * 1024u, 2u * 1024u * 1024u, true};
}

#endif

namespace details
{
template <typename W>
inline constexpr bool is_region_file_writer_v = ::std::same_as<W, allocation_region_file_writer>
#if !defined(_WIN32) && !defined(__MSDOS__) && (!defined(__wasm__) || defined(_WASI_EMULATED_MMAN)) && \
	!defined(_PICOLIBC__) && (!defined(__NEWLIB__) || defined(__CYGWIN__))
												|| ::std::same_as<W, posix_region_file_writer>
#endif
#if defined(_WIN32) || defined(__CYGWIN__)
												|| ::std::same_as<W, nt_region_file_writer> ||
												::std::same_as<W, zw_region_file_writer>
#endif
	;
} // namespace details

template <typename W>
	requires details::is_region_file_writer_v<W>
inline constexpr ::std::byte *region_output_data_define(W &w) noexcept
{
	return w.data();
}

template <typename W>
	requires details::is_region_file_writer_v<W>
inline constexpr ::std::byte const *region_input_data_define(W const &w) noexcept
{
	return w.data();
}

template <typename W>
	requires details::is_region_file_writer_v<W>
inline constexpr ::std::size_t region_size_define(W const &w) noexcept
{
	return w.size();
}

template <typename W>
	requires details::is_region_file_writer_v<W>
inline constexpr byte_ioregion_view
region_subregion_define(W &w, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
						::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	return w.subregion(::fast_io::fpos(off, sdir), count);
}

template <typename W>
	requires details::is_region_file_writer_v<W>
inline constexpr byte_iregion_view
region_subregion_define(W const &w, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
						::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	return w.subregion(::fast_io::fpos(off, sdir), count);
}

template <typename W>
	requires details::is_region_file_writer_v<W>
inline void region_commit_define(W &w, ::std::size_t final_bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	w.commit(final_bytes);
}

template <typename W>
	requires details::is_region_file_writer_v<W>
inline basic_io_scatter_t<char> print_alias_define(io_alias_t, W const &w) noexcept
{
	return {reinterpret_cast<char const *>(w.data()), w.size()};
}

template <typename W>
	requires details::is_region_file_writer_v<W>
inline constexpr ::std::true_type print_borrowed_scatter_source(io_reserve_type_t<char, W>) noexcept
{
	return {};
}

} // namespace fast_io
