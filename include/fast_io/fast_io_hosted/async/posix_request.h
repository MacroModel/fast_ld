#pragma once

namespace fast_io::async::details
{

#if defined(FAST_IO_ASYNC_SPLICE)
struct posix_request;

/** @brief Keeps a soft-linked sequence alive until every accepted or canceled SQE reports a completion. */
struct splice_submission
{
	posix_request *entries;
	unsigned count{}, remaining{};
};
#endif

#if defined(FAST_IO_ASYNC_URING)
/** @brief Classifies the implicit write position of one borrowed open file description. */
enum class ring_write_position : unsigned char
{
	unknown,
	stream,
	sequential
};

/**
 * @brief Checks whether an implicit-offset write may use a ring CQE to advance its range.
 * @details Only ESPIPE establishes a stream. A seekable or unknown device uses write(2) so that a
 * short positive result commits its prefix and advances the shared offset together. The zero
 * displacement preserves the current position, including on an independently shared descriptor.
 */
inline ring_write_position classify_ring_write_position(int fd) noexcept
{
#if defined(__NR_lseek)
	auto const stream{::fast_io::system_call<__NR_lseek, ::std::intptr_t>(fd, 0, SEEK_CUR) == -ESPIPE};
#else
	auto const stream{::lseek(fd, 0, SEEK_CUR) == -1 && errno == ESPIPE};
#endif
	return stream ? ring_write_position::stream : ring_write_position::sequential;
}
#endif

/** @brief Holds a raw POSIX operation and the progress published by its backend. */
struct posix_request : work_request
{
	int fd;
	void const *buffer;
	::std::size_t size;
	bool write;
	::fast_io::tx::sync_op_kind sync_op{::fast_io::tx::sync_op_kind::none};
	unsigned rw_flags{}; // Linux RWF_DSYNC (0x2) | RWF_SYNC (0x4) | RWF_ATOMIC (0x40)
	unsigned iov_count{};
	::std::int_least64_t explicit_offset{-1};
#if defined(FAST_IO_ASYNC_URING)
	ring_write_position position{ring_write_position::unknown};
#endif
#if defined(FAST_IO_ASYNC_SPLICE)
	int splice_source{-1};
	splice_submission *group{};
#endif
	::std::ptrdiff_t result{};
	posix_request *interest_next{};
	// A type-erased issuer callback records admission once. Workers never touch a coroutine's observation history.
	void (*admission)(posix_request &, bool) noexcept {};
	void admitted_on_issuer(bool wake = true) noexcept
	{
		if (admission)
		{
			auto notify{admission};
			admission = nullptr;
			notify(*this, wake);
		}
	}

#if defined(FAST_IO_ASYNC_SPLICE)
	/** @brief Reserves a request slot before a regular-file batch determines its two descriptors and length. */
	constexpr posix_request() noexcept : posix_request(-1, static_cast<void const *>(nullptr), ::std::size_t{0u}, true)
	{}
#endif

	/** @brief Records a byte range whose lifetime extends until the completion is consumed. */
	constexpr posix_request(int descriptor, void const *data, ::std::size_t bytes, bool output) noexcept
		: fd(descriptor), buffer(data), size(bytes), write(output)
	{
		execute = [](work_request &item) noexcept { static_cast<posix_request &>(item).perform(); };
	}

	/** @brief Records an explicit-offset positioned byte range without mutating the shared file cursor. */
	constexpr posix_request(int descriptor, void const *data, ::std::size_t bytes, bool output,
							::std::int_least64_t offset_val) noexcept
		: fd(descriptor), buffer(data), size(bytes), write(output), explicit_offset(offset_val)
	{
		execute = [](work_request &item) noexcept { static_cast<posix_request &>(item).perform(); };
	}

	/** @brief Records an explicit-offset positioned byte range with optional Linux RWF_* flags. */
	constexpr posix_request(int descriptor, void const *data, ::std::size_t bytes, bool output,
							::std::int_least64_t offset_val, unsigned rwf) noexcept
		: fd(descriptor), buffer(data), size(bytes), write(output), rw_flags(rwf), explicit_offset(offset_val)
	{
		execute = [](work_request &item) noexcept { static_cast<posix_request &>(item).perform(); };
	}

	/** @brief Records a descriptor or byte-range durability barrier (`IORING_OP_FSYNC` / `IORING_OP_SYNC_FILE_RANGE`). */
	static constexpr posix_request make_sync_request(int descriptor, ::fast_io::tx::sync_op_kind kind,
													 ::std::int_least64_t offset_val = 0,
													 ::std::size_t bytes = 0u) noexcept
	{
		posix_request req{descriptor, static_cast<void const *>(nullptr), bytes, true, offset_val};
		req.sync_op = kind;
		return req;
	}

	/** @brief Records a vectored scatter batch (`io_scatter_t const *`) at stream cursor or explicit offset. */
	template <typename ScatterPtr>
		requires ::std::same_as<ScatterPtr, ::fast_io::io_scatter_t const *>
	constexpr posix_request(int descriptor, ScatterPtr scatters, unsigned count,
							bool output, ::std::int_least64_t offset_val = -1, unsigned rwf = 0u) noexcept
		: fd(descriptor), buffer(scatters), size(count), write(output), rw_flags(rwf), iov_count(count), explicit_offset(offset_val)
	{
		execute = [](work_request &item) noexcept { static_cast<posix_request &>(item).perform(); };
	}

	/** @brief Determines whether a readiness retry is safe without changing descriptor flags. */
	bool nonblocking() const noexcept
	{
#if defined(F_GETFL) && defined(O_NONBLOCK)
#if defined(__linux__) && defined(__NR_fcntl)
		auto const flags{::fast_io::system_call<__NR_fcntl, int>(fd, F_GETFL)};
#else
		auto const flags{::fcntl(fd, F_GETFL)};
#endif
		return flags >= 0 && (flags & O_NONBLOCK) != 0;
#else
		return false;
#endif
	}

#if defined(FAST_IO_ASYNC_URING)
	bool ring_offset_safe() const noexcept
	{
		return sync_op != ::fast_io::tx::sync_op_kind::none || explicit_offset >= 0 || !write ||
			   position == ring_write_position::stream ||
			   (position == ring_write_position::unknown && classify_ring_write_position(fd) == ring_write_position::stream);
	}
#endif

	void perform_sync_fallback() noexcept
	{
		using sk = ::fast_io::tx::sync_op_kind;
#if defined(FAST_IO_ASYNC_LINUX)
		if (sync_op == sk::sync_file_range)
		{
#if defined(__NR_sync_file_range) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
			result = ::fast_io::system_call<__NR_sync_file_range, ::std::ptrdiff_t>(fd, explicit_offset, size, 7u);
			if (result != -ENOSYS && result != -EINVAL)
			{
				return;
			}
#endif
		}
#if defined(__NR_fdatasync)
		if (sync_op == sk::fdatasync || sync_op == sk::sync_file_range)
		{
			result = ::fast_io::system_call<__NR_fdatasync, ::std::ptrdiff_t>(fd);
			return;
		}
#endif
		result = ::fast_io::system_call<__NR_fsync, ::std::ptrdiff_t>(fd);
#else
#if defined(__APPLE__)
#if defined(F_FULLFSYNC)
		if (sync_op == sk::fullfsync)
		{
			if (::fcntl(fd, F_FULLFSYNC) == 0)
			{
				result = 0;
				return;
			}
		}
#endif
#if defined(F_BARRIERFSYNC)
		if (sync_op == sk::fdatasync || sync_op == sk::sync_file_range)
		{
			if (::fcntl(fd, F_BARRIERFSYNC) == 0)
			{
				result = 0;
				return;
			}
		}
#endif
#elif defined(_POSIX_SYNCHRONIZED_IO) && _POSIX_SYNCHRONIZED_IO > 0 && !defined(__OpenBSD__)
		if (sync_op == sk::fdatasync || sync_op == sk::sync_file_range)
		{
			result = ::fdatasync(fd) == -1 ? -errno : 0;
			return;
		}
#endif
		result = ::fsync(fd) == -1 ? -errno : 0;
#endif
	}

	void perform_post_write_rwf_sync() noexcept
	{
		if (result < 0 || !write || (rw_flags & 0x0eu) == 0u)
		{
			return;
		}
		auto const saved_op{sync_op};
		auto const saved_res{result};
		sync_op = (rw_flags & 0x08u) != 0u
					  ? ::fast_io::tx::sync_op_kind::fullfsync
					  : ((rw_flags & 0x04u) != 0u ? ::fast_io::tx::sync_op_kind::fsync
												  : ::fast_io::tx::sync_op_kind::fdatasync);
		perform_sync_fallback();
		sync_op = saved_op;
		if (result >= 0)
		{
			result = saved_res;
		}
	}

	/** @brief Performs one raw request, retrying interruptions that transferred no bytes. */
	void perform() noexcept
	{
		do
		{
			if (sync_op != ::fast_io::tx::sync_op_kind::none)
			{
				perform_sync_fallback();
				continue;
			}
#if defined(FAST_IO_ASYNC_SPLICE)
			if (splice_source >= 0)
			{
				result = ::fast_io::system_call<__NR_splice, ::std::ptrdiff_t>(splice_source, nullptr, fd, nullptr, size, 0u);
				continue;
			}
#endif
			if (iov_count != 0u)
			{
				auto const *scatters{static_cast<::fast_io::io_scatter_t const *>(buffer)};
#if defined(FAST_IO_ASYNC_LINUX)
				if (explicit_offset >= 0)
				{
#if defined(__NR_pwritev2) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
					if (write && rw_flags != 0u)
					{
						auto const lo{static_cast<unsigned long>(static_cast<::std::uint_least64_t>(explicit_offset))};
						result = ::fast_io::system_call<__NR_pwritev2, ::std::ptrdiff_t>(
							fd, scatters, iov_count, lo, 0ul, rw_flags & 0x47u);
						if (result >= 0 || (rw_flags & 0x40u) != 0u || (result != -ENOSYS && result != -EOPNOTSUPP))
						{
							continue;
						}
					}
#endif
					if (write && (rw_flags & 0x40u) != 0u)
					{
						result = -EOPNOTSUPP;
						continue;
					}
#if defined(__NR_pwritev) && defined(__NR_preadv)
					result = write ? ::fast_io::system_call<__NR_pwritev, ::std::ptrdiff_t>(fd, scatters, iov_count, explicit_offset)
								   : ::fast_io::system_call<__NR_preadv, ::std::ptrdiff_t>(fd, scatters, iov_count, explicit_offset);
					if (result != -ENOSYS)
					{
						perform_post_write_rwf_sync();
						continue;
					}
#endif
					result = write
								 ? ::fast_io::details::linux_positional_scatter_prefix<true>(fd, scatters, iov_count, explicit_offset)
								 : ::fast_io::details::linux_positional_scatter_prefix<false>(fd, scatters, iov_count, explicit_offset);
					perform_post_write_rwf_sync();
				}
				else
				{
					result = write ? ::fast_io::system_call<__NR_writev, ::std::ptrdiff_t>(fd, scatters, iov_count)
								   : ::fast_io::system_call<__NR_readv, ::std::ptrdiff_t>(fd, scatters, iov_count);
				}
#else
				if (write && (rw_flags & 0x40u) != 0u)
				{
#if defined(EOPNOTSUPP)
					result = -EOPNOTSUPP;
#else
					result = -EINVAL;
#endif
					continue;
				}
				using iovec_ptr
#if __has_cpp_attribute(__gnu__::__may_alias__)
					[[__gnu__::__may_alias__]]
#endif
					= struct iovec const *;
				if (explicit_offset >= 0)
				{
#if ((defined(__APPLE__) && defined(__MACH__) && defined(__MAC_OS_X_VERSION_MIN_REQUIRED) && __MAC_OS_X_VERSION_MIN_REQUIRED >= 110000) || \
	 defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__))
					result = write ? ::pwritev(fd, reinterpret_cast<iovec_ptr>(scatters), static_cast<int>(iov_count), explicit_offset)
								   : ::preadv(fd, reinterpret_cast<iovec_ptr>(scatters), static_cast<int>(iov_count), explicit_offset);
#else
					result = -ENOSYS;
					for (unsigned i{}; i != iov_count; ++i)
					{
						if (scatters[i].len == 0u)
						{
							continue;
						}
						result = write ? ::pwrite(fd, scatters[i].base, scatters[i].len, explicit_offset)
									   : ::pread(fd, const_cast<void *>(scatters[i].base), scatters[i].len, explicit_offset);
						break;
					}
#endif
				}
				else
				{
					result = write ? ::writev(fd, reinterpret_cast<iovec_ptr>(scatters), static_cast<int>(iov_count))
								   : ::readv(fd, reinterpret_cast<iovec_ptr>(scatters), static_cast<int>(iov_count));
				}
				if (result == -1)
				{
					result = -errno;
				}
				perform_post_write_rwf_sync();
#endif
				continue;
			}
			if (explicit_offset >= 0)
			{
#if defined(FAST_IO_ASYNC_LINUX) && defined(__NR_pwritev2) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
				if (write && rw_flags != 0u)
				{
					::fast_io::io_scatter_t const one_iov{buffer, size};
					auto const lo{static_cast<unsigned long>(static_cast<::std::uint_least64_t>(explicit_offset))};
					auto const hi{static_cast<unsigned long>(0u)};
					result = ::fast_io::system_call<__NR_pwritev2, ::std::ptrdiff_t>(fd, &one_iov, 1u, lo, hi, rw_flags & 0x47u);
					if (result >= 0 || (rw_flags & 0x40u) != 0u || (result != -ENOSYS && result != -EOPNOTSUPP))
					{
						continue;
					}
				}
#endif
				if (write && (rw_flags & 0x40u) != 0u)
				{
#if defined(EOPNOTSUPP)
					result = -EOPNOTSUPP;
#else
					result = -EINVAL;
#endif
					continue;
				}
#if defined(FAST_IO_ASYNC_LINUX) && defined(__NR_pwrite64) && defined(__NR_pread64) && (SIZE_MAX > UINT32_MAX) && !defined(__ILP32__)
				result = write ? ::fast_io::system_call<__NR_pwrite64, ::std::ptrdiff_t>(fd, buffer, size, explicit_offset)
							   : ::fast_io::system_call<__NR_pread64, ::std::ptrdiff_t>(fd, const_cast<void *>(buffer), size, explicit_offset);
				if (result != -ENOSYS)
				{
					perform_post_write_rwf_sync();
					continue;
				}
#endif
				result = write ? ::pwrite(fd, buffer, size, explicit_offset)
							   : ::pread(fd, const_cast<void *>(buffer), size, explicit_offset);
				if (result == -1)
				{
					result = -errno;
				}
				perform_post_write_rwf_sync();
				continue;
			}
#if defined(FAST_IO_ASYNC_LINUX)
			result = write ? ::fast_io::system_call<__NR_write, ::std::ptrdiff_t>(fd, buffer, size)
						   : ::fast_io::system_call<__NR_read, ::std::ptrdiff_t>(fd, buffer, size);
#else
			result = write ? ::write(fd, buffer, size) : ::read(fd, const_cast<void *>(buffer), size);
			if (result == -1)
			{
				result = -errno;
			}
#endif
		} while (result == -EINTR);
	}
};

} // namespace fast_io::async::details
