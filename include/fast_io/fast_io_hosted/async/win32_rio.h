#pragma once

namespace fast_io::async::details
{

struct win32_rio_buffer
{
	void *id;
	::std::uint_least32_t offset, length;
};

struct win32_rio_completion
{
	::std::int_least32_t status;
	::std::uint_least32_t bytes;
	::std::uint_least64_t socket_context, request_context;
};

struct win32_rio_notification
{
	::std::uint_least32_t type;
	union
	{
		struct
		{
			void *handle;
			int reset;
		} event;
		struct
		{
			void *handle, *key, *overlapped;
		} port;
	};
};

struct win32_rio_functions
{
	using u32 = ::std::uint_least32_t;
	using transfer_fn = int(FAST_IO_WINSTDCALL *)(void *, win32_rio_buffer *, u32, u32, void *) noexcept;
	using transfer_ex_fn = int(FAST_IO_WINSTDCALL *)(void *, win32_rio_buffer *, u32, win32_rio_buffer *,
													 win32_rio_buffer *, win32_rio_buffer *, win32_rio_buffer *, u32, void *) noexcept;
	u32 size{sizeof(win32_rio_functions)};
	transfer_fn receive{};
	transfer_ex_fn receive_ex{};
	transfer_fn send{};
	transfer_ex_fn send_ex{};
	void(FAST_IO_WINSTDCALL *close_queue)(void *) noexcept {};
	void *(FAST_IO_WINSTDCALL *create_queue)(u32, win32_rio_notification *) noexcept {};
	void *(FAST_IO_WINSTDCALL *create_request_queue)(::std::size_t, u32, u32, u32, u32, void *, void *, void *) noexcept {};
	u32(FAST_IO_WINSTDCALL *dequeue)(void *, win32_rio_completion *, u32) noexcept {};
	void(FAST_IO_WINSTDCALL *deregister)(void *) noexcept {};
	int(FAST_IO_WINSTDCALL *notify)(void *) noexcept {};
	void *(FAST_IO_WINSTDCALL *register_buffer)(char *, u32) noexcept {};
	int(FAST_IO_WINSTDCALL *resize_queue)(void *, u32) noexcept {};
	int(FAST_IO_WINSTDCALL *resize_request_queue)(void *, u32, u32) noexcept {};

	u32 load(::std::size_t socket) noexcept
	{
		using namespace ::fast_io::win32;
		using ioctl_fn = int(FAST_IO_WINSTDCALL *)(::std::size_t, u32, void *, u32, void *, u32, u32 *,
												   overlapped *, lpwsaoverlapped_completion_routine) noexcept;
		static auto const ioctl{[]() noexcept -> ioctl_fn {
			auto *module{GetModuleHandleW(u"ws2_32.dll")};
			return module == nullptr ? nullptr : reinterpret_cast<ioctl_fn>(GetProcAddress(module, "WSAIoctl"));
		}()};
		if (ioctl == nullptr)
		{
			return 10045u; // WSAEOPNOTSUPP
		}
		guid extension{0x8509e081u, 0x96ddu, 0x4005u, {0xb1u, 0x65u, 0x9eu, 0x2eu, 0xe8u, 0xc7u, 0x9eu, 0x3fu}}; // WSAID_MULTIPLE_RIO
		u32 bytes{};
		constexpr u32 get_extension{0xc8000024u}; // SIO_GET_MULTIPLE_EXTENSION_FUNCTION_POINTER
		if (ioctl(socket, get_extension, &extension, sizeof(extension), this, sizeof(*this), &bytes, nullptr, nullptr) != 0)
		{
			return static_cast<u32>(WSAGetLastError());
		}
		return receive && send && close_queue && create_queue && create_request_queue && dequeue && deregister && notify && register_buffer
				   ? 0u
				   : 10045u;
	}
};

} // namespace fast_io::async::details

namespace fast_io
{

enum class win32_rio_wait : unsigned char
{
	event,
	completion_port,
	poll
};

/** @brief Creates a socket that can be connected or listened on before registering its I/O window. */
[[nodiscard]] inline native_socket_file make_win32_rio_socket(sock_family family,
															  sock_type type = sock_type::stream, sock_protocol protocol = sock_protocol::tcp) FAST_IO_THROWS
{
	constexpr ::std::uint_least32_t flags{0x181u}; // WSA_FLAG_REGISTERED_IO | WSA_FLAG_NO_HANDLE_INHERIT | WSA_FLAG_OVERLAPPED
	return native_socket_file{::fast_io::win32::details::open_win32_socket_raw_impl<win32_family::wide_nt>(
		to_win32_sock_family(family), to_win32_sock_type(type), to_win32_sock_protocol(protocol), flags)};
}

/**
 * @brief Owns a connected WSA_FLAG_REGISTERED_IO socket and one registered byte window.
 * @details Keep the window live through destruction. Use one operation at a time, and avoid
 * borrowing the selected range until it completes. Polling keeps a CPU active while waiting.
 */
class win32_registered_socket
{
	using u32 = ::std::uint_least32_t;
	using completion = ::fast_io::async::byte_completion;
	::fast_io::native_socket_file socket;
	::fast_io::async::details::win32_rio_functions api;
	::fast_io::async::details::nt_positioned_handle signal;
	::fast_io::win32::overlapped notification_operation{};
	::fast_io::win32::nt::details::remove_io_completion_fn remove_notification{};
	void *queue{}, *requests{}, *registration{};
	u32 capacity;
	win32_rio_wait wait_mode;
	bool notifications{true};
	::std::atomic_flag busy{};
	static constexpr ::std::uintptr_t invalid_registration{0xffffffffu};

	void close_queue() noexcept
	{
		socket.reset();
		if (queue != nullptr)
		{
			api.close_queue(queue);
		}
	}

	bool wait_for_notification() noexcept
	{
		if (api.notify(queue) != 0)
		{
			return false;
		}
		if (wait_mode == win32_rio_wait::event)
		{
			return ::fast_io::win32::nt::NtWaitForSingleObject(signal.handle, 0, nullptr) == 0u;
		}
		if (remove_notification != nullptr)
		{
			void *key{}, *operation{};
			::fast_io::win32::nt::io_status_block result;
			return remove_notification(signal.handle, &key, &operation, &result, nullptr) == 0u &&
				   key == this && operation == &notification_operation;
		}
		u32 bytes{};
		::std::size_t key{};
		::fast_io::win32::overlapped *operation{};
		return ::fast_io::win32::GetQueuedCompletionStatus(signal.handle, &bytes, &key, &operation, UINT32_MAX) != 0 &&
			   key == reinterpret_cast<::std::uintptr_t>(this) && operation == &notification_operation;
	}

	bool begin(u32 offset, u32 length, bool write, completion &result) noexcept
	{
		using namespace ::fast_io::async::details;
		using ::fast_io::win32::WSAGetLastError;
		if (offset > capacity || length > capacity - offset)
		{
			result = {0u, {raise_winsock_status, 10022u}}; // WSAEINVAL
			return false;
		}
		if (length == 0u)
		{
			result = {};
			return false;
		}
		if (busy.test_and_set(::std::memory_order_acquire))
		{
			result = {0u, {raise_winsock_status, 10037u}}; // WSAEALREADY
			return false;
		}
		win32_rio_buffer span{registration, offset, length};
		if ((write ? api.send : api.receive)(requests, &span, 1u, 0u, nullptr) == 0)
		{
			result = {0u, {raise_winsock_status, static_cast<u32>(WSAGetLastError())}};
			busy.clear(::std::memory_order_release);
			return false;
		}
		return true;
	}

	completion finish(u32 length) noexcept
	{
		using namespace ::fast_io::async::details;
		win32_rio_completion result;
		u32 removed;
		do
		{
			removed = api.dequeue(queue, &result, 1u);
		} while (removed == 0u);
		if (removed != 1u || result.bytes > length) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		busy.clear(::std::memory_order_release);
		return result.status == 0 ? completion{result.bytes, {}} : completion{0u, {raise_winsock_status, static_cast<u32>(result.status)}};
	}

	completion perform(u32 offset, u32 length, bool write) noexcept
	{
		completion result;
		if (!begin(offset, length, write, result))
		{
			return result;
		}
		if (wait_mode != win32_rio_wait::poll && notifications)
		{
			notifications = wait_for_notification();
		}
		// The accepted operation owns its buffer until dequeue, including after notification failure.
		return finish(length);
	}

	struct socket_work : ::fast_io::async::details::work_request
	{
		win32_registered_socket &owner;
		u32 offset, length;
		bool write;
		completion result{};

		socket_work(win32_registered_socket &stream, u32 start, u32 size, bool sending) noexcept
			: owner(stream), offset(start), length(size), write(sending)
		{
			execute = [](work_request &work) noexcept {
				auto &self{static_cast<socket_work &>(work)};
				self.result = self.owner.perform(self.offset, self.length, self.write);
			};
		}
		bool await_ready() const noexcept
		{
			return false;
		}
		bool await_suspend(::std::coroutine_handle<> resume) noexcept
		{
			using namespace ::fast_io::async::details;
			continuation = resume;
			if (auto *context{platform_context()}; context != nullptr &&
												   !(current_loop->standalone_root && current_loop->ready.empty()))
			{
				if (owner.wait_mode == win32_rio_wait::event)
				{
					if (!owner.begin(offset, length, write, result))
					{
						return false;
					}
					if (owner.notifications && owner.api.notify(owner.queue) == 0)
					{
						execute = [](work_request &work) noexcept {
							auto &self{static_cast<socket_work &>(work)};
							self.result = self.owner.finish(self.length);
						};
						context->submit_callback_event(*this, owner.signal.handle);
						return true;
					}
					owner.notifications = false;
					result = owner.finish(length);
					return false;
				}
				if (context->submit(*this))
				{
					return true;
				}
			}
			execute(*this);
			return false;
		}
		completion await_resume() const noexcept
		{
			return result;
		}
	};

	static ::fast_io::async::task<::std::size_t> transfer(win32_registered_socket &socket, u32 offset, u32 length, bool write) FAST_IO_ASYNC_THROWS
	{
		using namespace ::fast_io::async::details;
		auto const result{co_await socket_work{socket, offset, length, write}};
		if (result.error.raise != nullptr)
		{
			co_await store_native_error{result.error};
		}
		co_return result.transferred;
	}

public:
	win32_registered_socket(::fast_io::native_socket_file &&stream, ::std::span<::std::byte> buffer,
							win32_rio_wait wait = win32_rio_wait::event) FAST_IO_THROWS
		: socket(static_cast<::fast_io::native_socket_file &&>(stream)),
		  capacity(static_cast<u32>(buffer.size())),
		  wait_mode(wait)
	{
		using namespace ::fast_io::win32::nt;
		using ::fast_io::win32::WSAGetLastError;
		if (buffer.empty() || buffer.size() > UINT32_MAX)
		{
			::fast_io::throw_win32_error(10022u); // WSAEINVAL
		}
		if (auto const error{api.load(socket.native_handle())}; error != 0u)
		{
			::fast_io::throw_win32_error(error);
		}
		::fast_io::async::details::win32_rio_notification notification{};
		if (wait == win32_rio_wait::event)
		{
			auto const status{NtCreateEvent(&signal.handle, 0x100002u, nullptr, event_type::SynchronizationEvent, 0)};
			if (status != 0u)
			{
				::fast_io::throw_nt_error(status);
			}
			notification.type = 1u; // RIO_EVENT_COMPLETION
			notification.event = {signal.handle, 0};
		}
		else if (wait == win32_rio_wait::completion_port)
		{
			auto const &native{::fast_io::win32::nt::details::get_async_native_exports()};
			if (native.create_completion != nullptr && native.remove_completion != nullptr &&
				native.create_completion(&signal.handle, 0x100003u, nullptr, 1u) == 0u)
			{
				remove_notification = native.remove_completion;
			}
			else
			{
				signal.handle = ::fast_io::win32::CreateIoCompletionPort(reinterpret_cast<void *>(UINTPTR_MAX), nullptr, 0u, 1u);
				if (signal.handle == nullptr)
				{
					::fast_io::throw_win32_error();
				}
			}
			notification.type = 2u; // RIO_IOCP_COMPLETION
			notification.port = {signal.handle, this, &notification_operation};
		}
		queue = api.create_queue(2u, signal.handle == nullptr ? nullptr : &notification);
		if (queue == nullptr)
		{
			::fast_io::throw_win32_error(static_cast<u32>(WSAGetLastError()));
		}
		requests = api.create_request_queue(socket.native_handle(), 1u, 1u, 1u, 1u, queue, queue, nullptr);
		if (requests != nullptr)
		{
			registration = api.register_buffer(reinterpret_cast<char *>(buffer.data()), capacity);
			if (reinterpret_cast<::std::uintptr_t>(registration) != invalid_registration)
			{
				return;
			}
		}
		auto const error{static_cast<u32>(WSAGetLastError())};
		close_queue();
		::fast_io::throw_win32_error(error);
	}

	win32_registered_socket(win32_registered_socket const &) = delete;
	win32_registered_socket &operator=(win32_registered_socket const &) = delete;
	~win32_registered_socket()
	{
		close_queue();
		api.deregister(registration);
	}

	/** @brief Issues one receive into the registered window and returns its actual byte count. */
	[[nodiscard]] auto receive_some(u32 offset, u32 length)
	{
		::fast_io::async::details::enable_platform();
		return ::fast_io::async::details::make_io_operation<false, true>(transfer, *this, offset, length, false);
	}

	/** @brief Issues one send from the registered window and returns its actual byte count. */
	[[nodiscard]] auto send_some(u32 offset, u32 length)
	{
		::fast_io::async::details::enable_platform();
		return ::fast_io::async::details::make_io_operation<false, true>(transfer, *this, offset, length, true);
	}
};

} // namespace fast_io
