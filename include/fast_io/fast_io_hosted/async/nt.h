#pragma once

namespace fast_io::async::details
{

/** @brief Raises an NT completion status through the selected C++ error channel. */
[[noreturn]]
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline void raise_nt_status(::std::uint_least32_t status) FAST_IO_ASYNC_THROWS
{
#if defined(__HERBCEPTIONS__)
	throw throws static_cast<::std::nt_errc>(status);
#else
	::fast_io::throw_nt_error(status);
#endif
}

/** @brief Reports whether the current handle has a known implicit, synchronous file position. */
inline bool query_nt_synchronous_mode(void *stream, bool &synchronous) noexcept
{
	using namespace ::fast_io::win32::nt;
	io_status_block info{};
	::std::uint_least32_t mode{};
	auto const result{NtQueryInformationFile(stream, &info, &mode, sizeof(mode), file_information_class::FileModeInformation)};
	synchronous = result == 0 && (mode & 0x30u) != 0;
	return result == 0;
}

/** @brief Classifies the stable completion mode of one live file object. */
enum class nt_open_mode : unsigned char
{
	unqueried,
	opaque,
	synchronous,
	overlapped
};

/** @brief Tests the file object's synchronous category without acting on a query failure. */
inline nt_open_mode classify_nt_open_mode(void *file) noexcept
{
	bool synchronous;
	if (!query_nt_synchronous_mode(file, synchronous))
	{
		return nt_open_mode::opaque;
	}
	return synchronous ? nt_open_mode::synchronous : nt_open_mode::overlapped;
}

/**
 * @brief Holds the event and IO_STATUS_BLOCK of a sequential or positioned native NT operation.
 * @details When `offset < 0`, the shared implicit file position is used (`ByteOffset = nullptr`);
 *          when `offset >= 0`, stateless random-access semantics are preserved (`ByteOffset = &off_copy`)
 *          and concurrent batches route through Windows 11 22H2+ `IoRing`.
 */
struct nt_request : work_request
{
	void *stream;
	void const *buffer;
	::std::uint_least32_t size;
	::std::int_least64_t offset{-1};
	bool write;
	::fast_io::win32::nt::io_status_block block{};
	void *event{};
	void *owner_wait{};
	::std::uint_least32_t status{};
	nt_open_mode mode;

	/** @brief Records a sequential range and caps each native submission to an ULONG byte count. */
	constexpr nt_request(void *handle, void const *first, ::std::size_t length, bool output,
						 nt_open_mode known_mode = nt_open_mode::unqueried) noexcept
		: stream(handle), buffer(first), size(static_cast<::std::uint_least32_t>(
											 length > UINT32_MAX ? UINT32_MAX : length)),
		  write(output), mode(known_mode)
	{
		execute = [](work_request &item) noexcept { static_cast<nt_request &>(item).perform_blocking(); };
	}

	/** @brief Records an explicit-offset positioned range (`offset >= 0`). */
	constexpr nt_request(void *handle, void const *first, ::std::size_t length, bool output,
						 ::std::int_least64_t byte_off,
						 nt_open_mode known_mode = nt_open_mode::unqueried) noexcept
		: stream(handle), buffer(first), size(static_cast<::std::uint_least32_t>(
											 length > UINT32_MAX ? UINT32_MAX : length)),
		  offset(byte_off), write(output), mode(known_mode)
	{
		execute = [](work_request &item) noexcept { static_cast<nt_request &>(item).perform_blocking(); };
	}

	nt_request(nt_request const &) = delete;

	/** @brief Closes the private event after the issuer has observed completion. */
	~nt_request()
	{
		if (event != nullptr)
		{
			::fast_io::win32::nt::NtClose(event);
		}
	}

	void issue(void *idle_event = nullptr) noexcept
	{
		using namespace ::fast_io::win32::nt;
		if (mode != nt_open_mode::synchronous)
		{
			event = idle_event;
			if (event == nullptr)
			{
				status = NtCreateEvent(&event, 0x100002u, nullptr, event_type::SynchronizationEvent, 0);
				if (status != 0) [[unlikely]]
				{
					return;
				}
			}
		}
		block.Status = 0x103u;
		::std::int_least64_t off_copy{offset};
		::std::int_least64_t *off_ptr{offset >= 0 ? &off_copy : nullptr};
		status = write ? NtWriteFile(stream, event, nullptr, nullptr, &block, buffer, size, off_ptr, nullptr)
					   : NtReadFile(stream, event, nullptr, nullptr, &block, const_cast<void *>(buffer), size, off_ptr, nullptr);
	}

	void perform_blocking() noexcept
	{
		issue();
		if (status == 0x103u)
		{
			auto const waited{::fast_io::win32::nt::NtWaitForSingleObject(event == nullptr ? stream : event, 0, nullptr)};
			if (waited != 0) [[unlikely]]
			{
				::fast_io::fast_terminate();
			}
			status = block.Status;
		}
	}

	bool asynchronous_handle() noexcept
	{
		if (mode == nt_open_mode::unqueried)
		{
			mode = classify_nt_open_mode(stream);
		}
		return mode == nt_open_mode::overlapped;
	}

	bool may_have_completed() const noexcept
	{
		return *static_cast<::std::uint_least32_t const volatile *>(&block.Status) != 0x103u;
	}
};

using nt_positioned_request = nt_request;

#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC)
/** @brief General issuer-level Windows 11 22H2+ NT IoRing v300 engine (64 SQEs / 128 CQEs). */
class nt_general_ioring
{
	using u32 = ::std::uint_least32_t;
	static inline constexpr u32 ring_version{300u};
	static inline constexpr u32 sq_capacity{64u};
	static inline constexpr u32 cq_capacity{128u};
	static inline constexpr u32 op_read{1u}, op_write{5u};

	struct capabilities
	{
		u32 version, operation_count, features, submission, completion;
	};
	struct parameters
	{
		u32 version, submission, completion, required, advisory;
	};
	struct sqe
	{
		u32 opcode, flags;
		::std::uintptr_t token;
		u32 kinds, padding;
		void *file;
		void const *data;
		::std::int_least64_t offset;
		u32 size, io_flags;
		::std::byte reserved[8];
	};
	struct cqe
	{
		::std::uintptr_t token;
		u32 status, padding;
		::std::uintptr_t count;
	};
	struct submission_queue
	{
		u32 head, tail;
		::std::uint_least64_t reserved;
		sqe entries[sq_capacity];
	};
	struct completion_queue
	{
		u32 head, tail;
		cqe entries[cq_capacity];
	};
	struct mapping
	{
		u32 version, required, advisory, submission, submission_mask, completion, completion_mask;
		submission_queue *send;
		completion_queue *receive;
	};

	void *ring_handle{};
	submission_queue *send{};
	completion_queue *receive{};
	::fast_io::win32::nt::details::submit_io_ring_fn submit_fn{};
	u32 sq_tail{}, cq_head{}, in_flight{};
	bool probed{}, disabled{};
	request_queue overflow_pending{};

public:
	nt_general_ioring() noexcept = default;
	nt_general_ioring(nt_general_ioring const &) = delete;
	nt_general_ioring &operator=(nt_general_ioring const &) = delete;

	~nt_general_ioring()
	{
		if (ring_handle != nullptr)
		{
			::fast_io::win32::nt::NtClose(ring_handle);
		}
	}

	bool available() noexcept
	{
		if (probed) [[likely]]
		{
			return ring_handle != nullptr && !disabled;
		}
		probed = true;
		auto const &api{::fast_io::win32::nt::details::get_async_native_exports()};
		capabilities caps{};
		if (api.query == nullptr || api.create == nullptr || api.submit == nullptr ||
			api.query(sizeof(caps), &caps) != 0u || caps.version < ring_version ||
			caps.operation_count <= op_write || caps.submission < sq_capacity || caps.completion < cq_capacity)
		{
			return false;
		}
		parameters req{ring_version, sq_capacity, cq_capacity, 0u, 0u};
		mapping queues{};
		void *candidate{};
		if (api.create(&candidate, sizeof(req), &req, sizeof(queues), &queues) != 0u ||
			queues.version != ring_version || queues.submission != sq_capacity || queues.completion != cq_capacity ||
			queues.send == nullptr || queues.receive == nullptr)
		{
			if (candidate != nullptr)
			{
				::fast_io::win32::nt::NtClose(candidate);
			}
			return false;
		}
		// NOP handshake validation.
		queues.send->entries[0] = {};
		queues.send->entries[0].token = 1u;
		::std::atomic_ref<u32>(queues.send->tail).store(1u, ::std::memory_order_release);
		constexpr ::std::int_least64_t probe_timeout{-1'000'000};
		if (api.submit(candidate, 0u, 1u, &probe_timeout) != 0u ||
			::std::atomic_ref<u32>(queues.send->head).load(::std::memory_order_acquire) != 1u ||
			::std::atomic_ref<u32>(queues.receive->tail).load(::std::memory_order_acquire) != 1u ||
			queues.receive->entries[0].status != 0u)
		{
			::fast_io::win32::nt::NtClose(candidate);
			return false;
		}
		::std::atomic_ref<u32>(queues.receive->head).store(1u, ::std::memory_order_release);
		ring_handle = candidate;
		send = queues.send;
		receive = queues.receive;
		submit_fn = api.submit;
		sq_tail = cq_head = 1u;
		return true;
	}

	bool busy() const noexcept
	{
		return in_flight != 0u || !overflow_pending.empty();
	}

private:
	bool stage_one(nt_positioned_request &request) noexcept
	{
		if (in_flight >= sq_capacity)
		{
			return false;
		}
		auto &entry{send->entries[sq_tail++ & (sq_capacity - 1u)]};
		entry = {};
		entry.opcode = request.write ? op_write : op_read;
		entry.token = reinterpret_cast<::std::uintptr_t>(::fast_io::freestanding::addressof(request));
		entry.file = request.stream;
		entry.data = request.buffer;
		entry.offset = request.offset;
		entry.size = request.size;
		request.status = 0x103u;
		request.wait_source = work_request::wait_kind::io_event;
		++in_flight;
		return true;
	}

public:
	bool push(nt_positioned_request &request) noexcept
	{
		if (!available())
		{
			return false;
		}
		if (!overflow_pending.empty() || !stage_one(request))
		{
			request.status = 0x103u;
			request.wait_source = work_request::wait_kind::io_event;
			overflow_pending.push(request);
		}
		return true;
	}

	void enter(bool wait) noexcept
	{
		if (ring_handle == nullptr || disabled)
		{
			return;
		}
		auto const consumed{::std::atomic_ref<u32>(send->head).load(::std::memory_order_acquire)};
		u32 const to_submit{sq_tail - consumed};
		if (to_submit == 0u && !wait)
		{
			return;
		}
		::std::atomic_ref<u32>(send->tail).store(sq_tail, ::std::memory_order_release);
		::std::int_least64_t const zero_timeout{};
		u32 const wait_count{wait && in_flight != 0u ? 1u : 0u};
		auto const st{submit_fn(ring_handle, 0u, wait_count, wait ? nullptr : &zero_timeout)};
		if (st != 0u && ::std::atomic_ref<u32>(send->head).load(::std::memory_order_acquire) == consumed &&
			to_submit != 0u) [[unlikely]]
		{
			// Fallback gracefully if a handle rejected IoRing submission before acceptance.
			for (u32 idx{consumed}; idx != sq_tail; ++idx)
			{
				auto *req{reinterpret_cast<nt_positioned_request *>(send->entries[idx & (sq_capacity - 1u)].token)};
				req->perform_blocking();
				--in_flight;
			}
			sq_tail = consumed;
			::std::atomic_ref<u32>(send->tail).store(sq_tail, ::std::memory_order_release);
			disabled = true;
		}
	}

	void reap(request_queue &ready) noexcept
	{
		if (ring_handle == nullptr)
		{
			return;
		}
		if (disabled)
		{
			while (!overflow_pending.empty())
			{
				auto &req{static_cast<nt_positioned_request &>(overflow_pending.pop())};
				req.perform_blocking();
				ready.push(req);
			}
			return;
		}
		auto const end{::std::atomic_ref<u32>(receive->tail).load(::std::memory_order_acquire)};
		if (cq_head == end)
		{
			return;
		}
		for (u32 idx{cq_head}; idx != end; ++idx)
		{
			auto const &item{receive->entries[idx & (cq_capacity - 1u)]};
			auto &req{*reinterpret_cast<nt_positioned_request *>(item.token)};
			req.status = item.status;
			req.block.Status = item.status;
			req.block.Information = item.count;
			ready.push(req);
		}
		in_flight -= (end - cq_head);
		cq_head = end;
		::std::atomic_ref<u32>(receive->head).store(end, ::std::memory_order_release);
		while (!overflow_pending.empty() &&
			   stage_one(static_cast<nt_positioned_request &>(overflow_pending.front())))
		{
			overflow_pending.pop();
		}
	}
};

inline bool ring_available_define(nt_general_ioring &ring) noexcept
{
	return ring.available();
}

inline bool ring_busy_define(nt_general_ioring const &ring) noexcept
{
	return ring.busy();
}

inline bool ring_stage_define(nt_general_ioring &ring, nt_positioned_request &req) noexcept
{
	return ring.push(req);
}

inline void ring_enter_define(nt_general_ioring &ring, bool wait) noexcept
{
	ring.enter(wait);
}

static_assert(::fast_io::async::submission_completion_ring<nt_general_ioring, nt_positioned_request>);
#endif

/** @brief Uses Winsock's overlapped protocol on a borrowed socket without taking its completion port. */
struct nt_socket_request : work_request
{
	using u32 = ::std::uint_least32_t;
	static constexpr u32 pending{997u}; // WSA_IO_PENDING
	::std::size_t socket;
	::fast_io::win32::wsabuf buffer;
	bool write;
	nt_open_mode mode;
	::fast_io::win32::overlapped operation{};
	void *event{};
	u32 bytes{}, flags{}, error{};

	nt_socket_request(::std::size_t handle, void const *data, ::std::size_t size, bool output,
					  nt_open_mode known = nt_open_mode::unqueried) noexcept
		: socket(handle), buffer{static_cast<u32>(size > UINT32_MAX ? UINT32_MAX : size),
								 const_cast<char *>(static_cast<char const *>(data))},
		  write(output), mode(known)
	{
		execute = [](work_request &work) noexcept { static_cast<nt_socket_request &>(work).perform_blocking(); };
	}

	nt_socket_request(nt_socket_request const &) = delete;

	~nt_socket_request()
	{
		if (event != nullptr)
		{
			::fast_io::win32::nt::NtClose(event);
		}
	}

	bool asynchronous_handle() noexcept
	{
		if (mode == nt_open_mode::unqueried)
		{
			mode = classify_nt_open_mode(reinterpret_cast<void *>(socket));
		}
		return mode == nt_open_mode::overlapped;
	}

	void issue_io(::fast_io::win32::overlapped *over) noexcept
	{
		using namespace ::fast_io::win32;
		auto const result{write ? WSASend(socket, &buffer, 1u, &bytes, 0u, over, nullptr)
								: WSARecv(socket, &buffer, 1u, &bytes, &flags, over, nullptr)};
		if (result != 0)
		{
			error = static_cast<u32>(WSAGetLastError());
		}
	}

	bool issue(void *idle) noexcept
	{
		using namespace ::fast_io::win32::nt;
		event = idle;
		if (event == nullptr)
		{
			auto const status{NtCreateEvent(&event, 0x100002u, nullptr, event_type::SynchronizationEvent, 0)};
			if (status != 0u) [[unlikely]]
			{
				error = rtl_nt_status_to_dos_error(status);
				return false;
			}
		}
		// The low bit keeps the operation out of any IOCP already associated with the socket.
		operation.hEvent = reinterpret_cast<void *>(reinterpret_cast<::std::uintptr_t>(event) | 1u);
		issue_io(&operation);
		return error == pending;
	}

	void finish() noexcept
	{
		using namespace ::fast_io::win32;
		error = WSAGetOverlappedResult(socket, &operation, &bytes, 0, &flags) != 0
					? 0u
					: static_cast<u32>(WSAGetLastError());
	}

	void perform_blocking() noexcept
	{
		if (asynchronous_handle())
		{
			if (issue(nullptr))
			{
				if (::fast_io::win32::nt::NtWaitForSingleObject(event, 0, nullptr) != 0u) [[unlikely]]
				{
					::fast_io::fast_terminate();
				}
				finish();
			}
		}
		else
		{
			issue_io(nullptr);
		}
	}
};

/** @brief Adds native asynchronous file requests to the Windows wait set. */
class nt_wait : public windows_wait
{
	void (*finish_socket)(nt_socket_request &) noexcept {};
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC)
	nt_general_ioring ioring;
#endif

public:
	using windows_wait::push;

	void recycle_positioned_event(nt_positioned_request &req) noexcept
	{
		recycle_event(::std::exchange(req.event, nullptr));
	}

	/** @brief Reclaims consumed synchronization events and harvests IoRing completions. */
	void wait(request_queue &ready, bool block = true) noexcept
	{
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC)
		if (ioring.busy())
		{
			ioring.reap(ready);
			if (ready.empty())
			{
				bool const ring_only{!this->has_wait_handles()};
				ioring.enter(block && ring_only);
				ioring.reap(ready);
			}
			if (!this->has_wait_handles())
			{
				return;
			}
			if (!ready.empty())
			{
				block = false;
			}
		}
#endif
		if (!this->has_wait_handles())
		{
			return;
		}
		wait_with(ready, block, [this](work_request &work) noexcept {
			if (work.wait_source == work_request::wait_kind::socket_event)
			{
				auto &request{static_cast<nt_socket_request &>(work)};
				finish_socket(request);
				recycle_event(::std::exchange(request.event, nullptr));
			}
			else if (work.wait_source == work_request::wait_kind::callback_event)
			{
				work.execute(work);
			}
			else
			{
				recycle_event(::std::exchange(static_cast<nt_request &>(work).event, nullptr));
			} }, [](work_request const &work) noexcept { return work.wait_source == work_request::wait_kind::io_event && static_cast<nt_request const &>(work).may_have_completed(); });
	}

	/** @brief Watches an operation-owned event whose issuer callback retires its completion. */
	void push_callback_event(work_request &request, void *event) noexcept
	{
		request.wait_handle = event;
		request.wait_source = work_request::wait_kind::callback_event;
		add(request);
	}

	/**
	 * @brief Submits a native request while retaining its sequential file-position contract.
	 * @details A recognized synchronous handle can complete inline during an isolated outermost wait.
	 * A batch or application-supplied pump retains the worker path for blocking requests. An overlapped
	 * handle still owns a private event until the kernel has completed the request.
	 */
	bool push(nt_request &request, [[maybe_unused]] bool isolated) noexcept
	{
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC)
		if (request.offset >= 0 && !isolated && ioring.push(request))
		{
			return true;
		}
#endif
		if (request.asynchronous_handle())
		{
			request.issue(take_event());
			if (request.status != 0x103u)
			{
				// Inline completion did not consume the signal through a wait.
				if (request.event != nullptr &&
					::fast_io::win32::nt::NtResetEvent(request.event, nullptr) == 0)
				{
					recycle_event(::std::exchange(request.event, nullptr));
				}
				return false;
			}
			// The awaiter owns this event. The wait set borrows it through completion.
			request.wait_handle = request.event;
			add(request);
			return true;
		}
#if !defined(__SINGLE_THREAD__)
		if (!(isolated && request.mode == nt_open_mode::synchronous) && push(static_cast<work_request &>(request)))
		{
			return true;
		}
#endif
		request.perform_blocking();
		return false;
	}

	bool push(nt_socket_request &request, [[maybe_unused]] bool isolated) noexcept
	{
		if (request.asynchronous_handle())
		{
			if (request.issue(take_event()))
			{
				finish_socket = [](nt_socket_request &socket) noexcept { socket.finish(); };
				request.wait_source = work_request::wait_kind::socket_event;
				request.wait_handle = request.event;
				add(request);
				return true;
			}
			if (request.event != nullptr && ::fast_io::win32::nt::NtResetEvent(request.event, nullptr) == 0u)
			{
				recycle_event(::std::exchange(request.event, nullptr));
			}
			return false;
		}
#if !defined(__SINGLE_THREAD__)
		if (!isolated && push(static_cast<work_request &>(request)))
		{
			return true;
		}
#endif
		request.perform_blocking();
		return false;
	}
};

} // namespace fast_io::async::details
