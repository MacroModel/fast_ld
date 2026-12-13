#pragma once

#if defined(FAST_IO_ASYNC_FILE_PLACEMENT)
#include "file_cpu_placement.h"
#endif

namespace fast_io::async::details
{

/**
 * @brief Executes opaque synchronous CPOs while their coroutines are suspended by multiplexing directly
 *        onto `::fast_io::parallel::global_scheduler()` (Theorem 21: `0` per-loop `pthread_create`, `0` `malloc`,
 *        elastic blocking-I/O compensation, and automatic single-thread fallback).
 */
class workers
{
#if defined(FAST_IO_ASYNC_FILE_PLACEMENT)
	static inline thread_local ::std::size_t local_slot{};
	static inline thread_local file_cpu_placement placement{};
	static inline thread_local decltype(work_request::execute) previous_exec{};
#endif
	::fast_io::posix_pthread_mutex mutex;
	::pthread_cond_t completion_available = PTHREAD_COND_INITIALIZER;
	request_queue completed;
	::std::size_t outstanding{}, completed_count{};
	bool descriptor_armed{}, token_pending{}, condition_waiting{};
	int wake_read{-1}, wake_write{-1};

	/** @brief Opens a nonblocking kernel notification shared by all pool completions targeting this issuer. */
	bool open_notification() noexcept
	{
#if defined(FAST_IO_ASYNC_LINUX) && defined(O_CLOEXEC)
#if defined(FAST_IO_ASYNC_EVENTFD) && defined(__NR_eventfd2)
		wake_read = ::fast_io::system_call<__NR_eventfd2, int>(0u, EFD_CLOEXEC | EFD_NONBLOCK);
		if (wake_read >= 0)
		{
			wake_write = wake_read;
#if defined(FAST_IO_ASYNC_SELECT)
			if (wake_read >= FD_SETSIZE)
			{
				close_notification();
				return false;
			}
#endif
			return true;
		}
		if (wake_read != -ENOSYS)
		{
			return false;
		}
#endif
		int ends[2];
		if (::fast_io::details::linux_private_pipe(ends, true) < 0)
		{
			return false;
		}
		wake_read = ends[0];
		wake_write = ends[1];
#else
		int ends[2];
		if (::pipe(ends) == -1)
		{
			return false;
		}
		wake_read = ends[0];
		wake_write = ends[1];
		for (int fd : ends)
		{
			if (::fcntl(fd, F_SETFL, O_NONBLOCK) == -1 || ::fcntl(fd, F_SETFD, FD_CLOEXEC) == -1)
			{
				close_notification();
				return false;
			}
		}
#endif
#if defined(FAST_IO_ASYNC_SELECT)
		if (wake_read >= FD_SETSIZE)
		{
			close_notification();
			return false;
		}
#endif
		return wake_read >= 0;
	}

	/** @brief Closes each owned notification descriptor exactly once. */
	void close_notification() noexcept
	{
		if (wake_read >= 0)
		{
			::fast_io::details::sys_close(wake_read);
			if (wake_write != wake_read)
			{
				::fast_io::details::sys_close(wake_write);
			}
		}
		wake_read = wake_write = -1;
	}

	template <bool signal>
	void transfer_notification() noexcept
	{
		::std::uint_least64_t value{1};
		posix_request request{signal ? wake_write : wake_read, &value, sizeof(value), signal};
		request.perform();
	}

	static void execute_on_shared_pool(void *raw_req, [[maybe_unused]] ::std::size_t worker_slot) noexcept
	{
		auto &request{*static_cast<work_request *>(raw_req)};
		auto *self{reinterpret_cast<workers *>(request.next)};
		request.next = nullptr;
#if defined(FAST_IO_ASYNC_FILE_PLACEMENT)
		local_slot = worker_slot;
		if (request.execute != previous_exec)
		{
			placement.release();
			previous_exec = request.execute;
		}
#endif
		request.execute(request);

		::fast_io::io_lock_guard lock{self->mutex};
		if (self->completed.empty())
		{
			if (self->descriptor_armed)
			{
				self->transfer_notification<true>();
				self->token_pending = true;
			}
			else if (self->condition_waiting)
			{
				::pthread_cond_signal(&self->completion_available);
			}
		}
		self->completed.push(request);
		++self->completed_count;
		if (self->condition_waiting && self->completed_count == self->outstanding)
		{
			::pthread_cond_broadcast(&self->completion_available);
		}
	}

public:
#if defined(FAST_IO_ASYNC_FILE_PLACEMENT)
	static void place_file(::std::size_t width) noexcept
	{
		placement.select(width, local_slot);
	}
#endif

	workers() noexcept = default;
	workers(workers const &) = delete;
	workers &operator=(workers const &) = delete;

	/** @brief Drains any in-flight pool items belonging to this issuer and releases kernel notification. */
	~workers()
	{
		{
			::fast_io::io_lock_guard lock{mutex};
			while (outstanding != completed_count)
			{
				condition_waiting = true;
				::pthread_cond_wait(&completion_available, &mutex.mutex);
				condition_waiting = false;
			}
		}
		::pthread_cond_destroy(&completion_available);
		close_notification();
	}

#if defined(__GNUC__) && !defined(__clang__) && __has_cpp_attribute(__gnu__::__noinline__)
	[[__gnu__::__noinline__]]
#endif
	bool push(work_request &request) noexcept
	{
		if (wake_read < 0 && !open_notification())
		{
			return false;
		}
		{
			::fast_io::io_lock_guard lock{mutex};
			++outstanding;
		}
		request.next = reinterpret_cast<request_link *>(this);
		if (::fast_io::operations::schedule_blocking_io_task(
				::fast_io::parallel::global_scheduler(),
				execute_on_shared_pool,
				__builtin_addressof(request))) [[likely]]
		{
			return true;
		}
		request.next = nullptr;
		{
			::fast_io::io_lock_guard lock{mutex};
			--outstanding;
		}
		return false;
	}

	bool busy() const noexcept
	{
		return outstanding != 0u;
	}

	int arm_descriptor() noexcept
	{
		::fast_io::io_lock_guard lock{mutex};
		descriptor_armed = true;
		if (!completed.empty() && !token_pending)
		{
			transfer_notification<true>();
			token_pending = true;
		}
		return wake_read;
	}

	void reap(request_queue &ready, bool wait) noexcept
	{
		::fast_io::io_lock_guard lock{mutex};
		descriptor_armed = false;
		condition_waiting = wait;
		while (wait && completed.empty())
		{
			::pthread_cond_wait(&completion_available, &mutex.mutex);
		}
		condition_waiting = false;
		if (token_pending)
		{
			transfer_notification<false>();
			token_pending = false;
		}
		outstanding -= completed_count;
		completed_count = 0;
		ready.append(completed);
	}
};

} // namespace fast_io::async::details
