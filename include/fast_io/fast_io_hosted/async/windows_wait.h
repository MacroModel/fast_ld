#pragma once

namespace fast_io::async::details
{
#if defined(FAST_IO_ASYNC_WIN9X)
extern "C" FAST_IO_DLLIMPORT ::std::uint_least32_t FAST_IO_WINSTDCALL WaitForMultipleObjects(
	::std::uint_least32_t, void *const *, int, ::std::uint_least32_t) noexcept;
extern "C" FAST_IO_DLLIMPORT void *FAST_IO_WINSTDCALL CreateEventA(
	::fast_io::win32::security_attributes *, int, int, char const *) noexcept;
extern "C" FAST_IO_DLLIMPORT int FAST_IO_WINSTDCALL SetEvent(void *) noexcept;
#endif

/**
 * @brief Multiplexes operation-owned events and blocking fallback requests on Windows by routing
 *        blocking work onto `::fast_io::parallel::global_scheduler()` (Theorem 21: `0` per-request
 *        `CreateThread` / `RtlCreateUserThread`, recycled kernel events, single-thread fallback).
 */
class windows_wait
{
	request_link *pending{};
	static inline constexpr ::std::uint_least32_t timed_out{0x102u};
	static inline constexpr ::std::uint_least32_t wait_limit{64u};
	void *idle_events[wait_limit]{};
	unsigned idle_count{};

	template <typename RetireEvent>
	void retire(work_request &request, request_queue &ready, RetireEvent &retire_event) noexcept
	{
		if (request.wait_source == work_request::wait_kind::thread)
		{
#if defined(FAST_IO_ASYNC_NT)
			::fast_io::win32::nt::NtClose(request.wait_handle);
#else
			::fast_io::win32::CloseHandle(request.wait_handle);
#endif
		}
		else if (request.wait_source == work_request::wait_kind::worker_event)
		{
			recycle_event(request.wait_handle);
		}
		else
		{
			retire_event(request);
		}
		ready.push(request);
	}

	static ::std::uint_least32_t wait_group(::std::uint_least32_t size, void *const *handles,
											bool all, bool unbounded, bool short_wait) noexcept
	{
#if defined(FAST_IO_ASYNC_NT)
		using namespace ::fast_io::win32::nt;
		::std::uint_least64_t timeout{short_wait ? static_cast<::std::uint_least64_t>(-10000) : 0u};
		return NtWaitForMultipleObjects(size, handles, all ? wait_type::WaitAll : wait_type::WaitAny,
										0, unbounded ? nullptr : &timeout);
#else
		return WaitForMultipleObjects(size, handles, all, unbounded ? UINT32_MAX : static_cast<unsigned>(short_wait));
#endif
	}

	template <typename CompletionHint>
	static bool all_may_be_ready(work_request *const *requests, ::std::uint_least32_t size,
								 CompletionHint &completion_hint) noexcept
	{
		if (size < 4u)
		{
			return false;
		}
		for (::std::uint_least32_t i{}; i != size; ++i)
		{
			if (!completion_hint(*requests[i]))
			{
				return false;
			}
		}
		return true;
	}

	template <typename RetireEvent, typename CompletionHint>
#if __has_cpp_attribute(__gnu__::__noinline__)
	[[__gnu__::__noinline__]]
#endif
	void wait_many(request_queue &ready, bool block, RetireEvent &retire_event, CompletionHint &completion_hint) noexcept
	{
		bool allow_short_wait{};
		do
		{
			for (auto **start{&pending}; *start != nullptr;)
			{
				void *handles[wait_limit];
				work_request *requests[wait_limit];
				::std::uint_least32_t size{};
				auto *next{*start};
				do
				{
					auto *request{static_cast<work_request *>(next)};
					handles[size] = request->wait_handle;
					requests[size++] = request;
					next = request->next;
				} while (next != nullptr && size != wait_limit);

				if (all_may_be_ready(requests, size, completion_hint))
				{
					auto const status{wait_group(size, handles, true, false, false)};
					if (status == 0)
					{
						*start = next;
						for (::std::uint_least32_t i{}; i != size; ++i)
						{
							retire(*requests[i], ready, retire_event);
						}
						return;
					}
					if (status != timed_out) [[unlikely]]
					{
						::fast_io::fast_terminate();
					}
				}

				bool const first_group{start == &pending};
				auto const status{wait_group(size, handles, false, block && first_group && next == nullptr,
											 allow_short_wait && first_group)};
				if (status < size)
				{
					auto *request{requests[status]};
					(status == 0 ? *start : requests[status - 1u]->next) = request->next;
					retire(*request, ready, retire_event);
					return;
				}
				if (status != timed_out) [[unlikely]]
				{
					::fast_io::fast_terminate();
				}
				start = &requests[size - 1u]->next;
			}
			allow_short_wait = true;
		} while (block);
	}

protected:
	bool has_wait_handles() const noexcept
	{
		return pending != nullptr;
	}

	void *take_event() noexcept
	{
		if (idle_count != 0u)
		{
			return idle_events[--idle_count];
		}
		void *ev{};
#if defined(FAST_IO_ASYNC_NT)
		using namespace ::fast_io::win32::nt;
		if (NtCreateEvent(&ev, 0x100002u, nullptr, event_type::SynchronizationEvent, 0) != 0u)
		{
			return nullptr;
		}
#else
		ev = CreateEventA(nullptr, 0, 0, nullptr);
#endif
		return ev;
	}

	void recycle_event(void *event) noexcept
	{
		if (event == nullptr)
		{
			return;
		}
		if (idle_count != wait_limit)
		{
			idle_events[idle_count++] = event;
		}
		else
		{
#if defined(FAST_IO_ASYNC_NT)
			::fast_io::win32::nt::NtClose(event);
#else
			::fast_io::win32::CloseHandle(event);
#endif
		}
	}

	template <typename RetireEvent, typename CompletionHint>
	void wait_with(request_queue &ready, bool block, RetireEvent retire_event, CompletionHint completion_hint) noexcept
	{
		if (pending == nullptr) [[unlikely]]
		{
			if (block)
			{
				::fast_io::fast_terminate();
			}
			return;
		}
		if (pending->next != nullptr)
		{
			wait_many(ready, block, retire_event, completion_hint);
			return;
		}
		auto &request{*static_cast<work_request *>(pending)};
#if defined(FAST_IO_ASYNC_NT)
		::std::uint_least64_t timeout{};
		auto const status{::fast_io::win32::nt::NtWaitForSingleObject(request.wait_handle, 0, block ? nullptr : &timeout)};
#else
		auto const status{::fast_io::win32::WaitForSingleObject(request.wait_handle, block ? UINT32_MAX : 0u)};
#endif
		if (status == 0)
		{
			pending = nullptr;
			retire(request, ready, retire_event);
		}
		else if (status != timed_out || block) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
	}

	void add(work_request &request) noexcept
	{
		request.next = pending;
		pending = ::fast_io::freestanding::addressof(request);
	}

	static void execute_on_shared_pool(void *argument, ::std::size_t) noexcept
	{
		auto &request{*static_cast<work_request *>(argument)};
		void *const event{request.wait_handle};
		request.execute(request);
#if defined(FAST_IO_ASYNC_NT)
		if (::fast_io::win32::nt::NtSetEvent(event, nullptr) != 0u) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
#else
		if (SetEvent(event) == 0) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
#endif
	}

public:
	windows_wait() noexcept = default;
	windows_wait(windows_wait const &) = delete;
	windows_wait &operator=(windows_wait const &) = delete;

	~windows_wait()
	{
		while (idle_count != 0u)
		{
			void *const ev{idle_events[--idle_count]};
#if defined(FAST_IO_ASYNC_NT)
			::fast_io::win32::nt::NtClose(ev);
#else
			::fast_io::win32::CloseHandle(ev);
#endif
		}
	}

	/**
	 * @brief Dispatches blocking work onto `parallel::global_scheduler()` (`0` OS threads spawned per call).
	 * @return `true` if queued on pool; `false` in single-thread fallback mode so caller executes inline!
	 */
	bool push(work_request &request) noexcept
	{
		void *const event{take_event()};
		if (event == nullptr)
		{
			return false;
		}
		request.wait_handle = event;
		request.wait_source = work_request::wait_kind::worker_event;
		add(request);
		if (::fast_io::operations::schedule_blocking_io_task(
				::fast_io::parallel::global_scheduler(),
				execute_on_shared_pool,
				__builtin_addressof(request))) [[likely]]
		{
			return true;
		}
		// Roll back `add(request)` cleanly so single-thread fallback runs synchronously inline:
		pending = request.next;
		request.next = nullptr;
		request.wait_handle = nullptr;
		recycle_event(event);
		return false;
	}

	void wait(request_queue &ready, bool block = true) noexcept
	{
		wait_with(ready, block, [](work_request &) noexcept {}, [](work_request const &) noexcept { return false; });
	}
};

} // namespace fast_io::async::details
