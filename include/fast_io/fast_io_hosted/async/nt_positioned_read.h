#pragma once

namespace fast_io
{

/** @brief Describes one positioned byte read and its completion length. */
struct positioned_read_request
{
	::std::byte *data{};
	::std::uint_least32_t size{};
	::fast_io::uintfpos_t offset{};
	::std::uint_least32_t transferred{};
};

/** @brief Describes one positioned byte write and its completion length. */
struct positioned_write_request
{
	::std::byte const *data{};
	::std::uint_least32_t size{};
	::fast_io::uintfpos_t offset{};
	::std::uint_least32_t transferred{};
};

/** @brief Selects a positioned transport or identifies the one used for the most recent batch. */
enum class nt_positioned_backend : unsigned char
{
	event,
	completion_port,
	io_ring,
	apc,
	threadpool,
	automatic
};

namespace async::details
{

using nt_read_status = ::std::uint_least32_t;
using nt_positioned_slots = ::std::uint_least64_t;
inline constexpr ::std::size_t nt_positioned_batch_capacity{64u};
inline constexpr nt_read_status nt_read_pending{0x103u}, nt_read_eof{0xc0000011u};

/** @brief Owns a native handle and permits early release of an unused ring. */
struct nt_positioned_handle : ::fast_io::nt_file_factory
{
	constexpr nt_positioned_handle() noexcept : nt_file_factory{nullptr} {}

	void reset() noexcept
	{
		if (handle != nullptr)
			::fast_io::win32::nt::NtClose(::std::exchange(handle, nullptr));
	}
};

inline constexpr nt_read_status nt_positioned_win32_status(nt_read_status error) noexcept
{
	if (error == 38u) // ERROR_HANDLE_EOF
		return nt_read_eof;
	return error == 0u ? 0u : 0xc0070000u | (error & 0xffffu); // NTSTATUS_FROM_WIN32
}

inline void nt_retire_positioned_slot(nt_positioned_slots &pending, ::std::uintptr_t slot) noexcept
{
	if (slot >= nt_positioned_batch_capacity) [[unlikely]]
		::fast_io::fast_terminate();
	auto const bit{nt_positioned_slots{1u} << slot};
	if ((pending & bit) == 0u) [[unlikely]]
		::fast_io::fast_terminate();
	pending ^= bit;
}

/** @brief Tracks completions while retaining the first failure in request order. */
template <typename Request>
struct nt_positioned_io_batch
{
	static constexpr bool writing{::std::same_as<Request, positioned_write_request>};
	::std::span<Request> requests;
	nt_positioned_slots active{};
	nt_read_status count{};
	nt_read_status failure{};
	::std::size_t failed_slot{nt_positioned_batch_capacity};

	void complete(::std::size_t slot, nt_read_status status, ::std::uintptr_t bytes) noexcept
	{
		auto &request{requests[slot]};
		if (status == 0u) [[likely]]
		{
			if (request.size < bytes) [[unlikely]]
				::fast_io::fast_terminate();
			request.transferred = static_cast<nt_read_status>(bytes);
			return;
		}
		request.transferred = 0u;
		if ((writing || status != nt_read_eof) && slot < failed_slot)
		{
			failure = status;
			failed_slot = slot;
		}
	}
};

using nt_positioned_batch = nt_positioned_io_batch<positioned_read_request>;

template <typename Request>
inline nt_read_status nt_issue_positioned(void *file, void *event, void *token,
	::fast_io::win32::nt::io_status_block &result, Request const &request,
	::fast_io::win32::nt::pio_apc_routine callback = nullptr) noexcept
{
	using namespace ::fast_io::win32::nt;
	::std::int_least64_t offset{static_cast<::std::int_least64_t>(request.offset)};
	if constexpr (::std::same_as<Request, positioned_write_request>)
		return NtWriteFile(file, event, callback, token, &result, request.data, request.size, &offset, nullptr);
	else
		return NtReadFile(file, event, callback, token, &result, request.data, request.size, &offset, nullptr);
}

template <typename Request>
inline void nt_positioned_init_overlapped(::fast_io::win32::overlapped &operation, Request const &request) noexcept
{
	operation = {};
	operation.dummy_union_name.dummy_struct_name = {static_cast<nt_read_status>(request.offset),
													static_cast<nt_read_status>(request.offset >> 32u)};
}

class nt_positioned_events
{
	nt_positioned_handle events[nt_positioned_batch_capacity];

public:
	template <typename Request>
	void submit(void *file, nt_positioned_io_batch<Request> &batch) noexcept
	{
		using namespace ::fast_io::win32::nt;
		io_status_block results[nt_positioned_batch_capacity];
		void *waiting[nt_positioned_batch_capacity];
		nt_positioned_slots pending{};
		nt_read_status count{}, index{};
		for (auto slots{batch.active}; slots != 0u; slots &= slots - 1u)
		{
			auto const slot{static_cast<::std::size_t>(::std::countr_zero(slots))};
			auto &event{events[index++]};
			auto const created{event.handle == nullptr
				? NtCreateEvent(&event.handle, 0x100002u, nullptr, event_type::SynchronizationEvent, 0) : 0u};
			auto &result{results[slot]};
			auto const status{created == 0u ? nt_issue_positioned(file, event.handle, nullptr, result, batch.requests[slot]) : created};
			if (status == nt_read_pending)
			{
				pending |= nt_positioned_slots{1u} << slot;
				waiting[count++] = event.handle;
			}
			else
				batch.complete(slot, status, status == 0u ? result.Information : 0u);
		}
		if (count == 0u)
			return;
		auto const waited{count == 1u ? NtWaitForSingleObject(waiting[0], 0, nullptr)
			: NtWaitForMultipleObjects(count, waiting, wait_type::WaitAll, 0, nullptr)};
		if (waited != 0u) [[unlikely]]
			::fast_io::fast_terminate();
		for (; pending != 0u; pending &= pending - 1u)
		{
			auto const slot{static_cast<::std::size_t>(::std::countr_zero(pending))};
			auto const &result{results[slot]};
			batch.complete(slot, result.Status, result.Information);
		}
	}
};

} // namespace async::details
} // namespace fast_io

#include "nt_positioned_port.h"
#include "nt_positioned_callbacks.h"
#if !defined(FAST_IO_DISABLE_NT_IORING)
#include "nt_positioned_ring.h"
#endif

namespace fast_io
{

/**
 * @brief Owns an NT file with exclusive completion routing and independent positioned I/O.
 * @details Open a regular file by its path. Requests use non-negative explicit byte offsets on an
 * overlapped file object. The object and its destination ranges are exclusively borrowed until
 * completion. Different objects have independent completion queues. No handle projection permits
 * outside code to change port association, notification flags, or the lifetime of accepted I/O.
 */
template <bool Write>
class basic_nt_positioned_file
{
	using request = ::std::conditional_t<Write, positioned_write_request, positioned_read_request>;
	using status = ::fast_io::async::details::nt_read_status;
	basic_nt_file<char> file;
	::fast_io::async::details::nt_positioned_port port;
	::fast_io::async::details::nt_positioned_threadpool threadpool;
	::fast_io::async::details::nt_positioned_events events;
#if !defined(FAST_IO_DISABLE_NT_IORING)
	::fast_io::async::details::nt_positioned_ring ring;
#endif
	nt_positioned_backend preferred, recent{};

public:
	using input_char_type = char;
	using output_char_type = char;

	/**
	 * @brief Opens its own file object with NT's overlapped random-access mode.
	 * @details An unavailable ring or thread pool falls back to the completion port or events.
	 * Opting into APC delivery permits alertable waits on the issuing thread.
	 */
	template <::fast_io::constructible_to_os_c_str Path>
	explicit basic_nt_positioned_file(Path const &path, nt_positioned_backend backend = nt_positioned_backend::automatic)
		: file(path, (Write ? open_mode::out : open_mode::in) | open_mode::no_block | open_mode::random_access | open_mode::shared_delete),
		  preferred(backend)
	{}

	basic_nt_positioned_file(basic_nt_positioned_file const &) = delete;
	basic_nt_positioned_file &operator=(basic_nt_positioned_file const &) = delete;

	/** @brief Exposes the positioned endpoint to annotation binding without projecting a raw handle. */
	friend constexpr basic_nt_positioned_file &input_stream_ref_define(basic_nt_positioned_file &source) noexcept requires (!Write)
	{
		return source;
	}

	/** @brief Certifies one native completion observation point for an annotated positioned file. */
	friend constexpr ::std::true_type async_kernel_input_define(io_type_t<basic_nt_positioned_file>) noexcept requires (!Write)
	{
		return {};
	}

	friend constexpr basic_nt_positioned_file &output_stream_ref_define(basic_nt_positioned_file &sink) noexcept requires Write
	{
		return sink;
	}

	friend constexpr ::std::true_type async_kernel_output_define(io_type_t<basic_nt_positioned_file>) noexcept requires Write
	{
		return {};
	}

	/** @brief Reports which transport actually admitted the last nonempty batch. */
	[[nodiscard]] nt_positioned_backend last_backend() const noexcept { return recent; }

private:
	/** @brief Selects a transport from the validated request shape before admitting any buffers. */
	status perform(::std::span<request> requests) noexcept
	{
		using namespace ::fast_io::async::details;
		constexpr status invalid_parameter{0xc000000du};
		if (requests.size() > nt_positioned_batch_capacity)
			return invalid_parameter;
		nt_positioned_io_batch<request> batch{requests};
		for (::std::size_t slot{}; slot != requests.size(); ++slot)
		{
			auto const &request{requests[slot]};
			if (request.size == 0u)
				continue;
			if (request.data == nullptr || request.offset > static_cast<::fast_io::uintfpos_t>(INT64_MAX) - request.size)
				return invalid_parameter;
			batch.active |= nt_positioned_slots{1u} << slot;
			++batch.count;
		}
		if (batch.count != requests.size())
		{
			for (auto &request : requests)
				if (request.size == 0u)
					request.transferred = 0u;
		}
		if (batch.count == 0u)
			return 0u;
		auto *handle{file.native_handle()};
#if !defined(FAST_IO_DISABLE_NT_IORING)
		if ((preferred == nt_positioned_backend::automatic || preferred == nt_positioned_backend::io_ring) &&
			ring.submit_file(handle, batch))
		{
			recent = nt_positioned_backend::io_ring;
			return batch.failure;
		}
#endif
		if (preferred == nt_positioned_backend::apc)
		{
			recent = nt_positioned_backend::apc;
			nt_positioned_with_apc(handle, batch);
			return batch.failure;
		}
		if (preferred == nt_positioned_backend::threadpool && threadpool.open(handle))
		{
			recent = nt_positioned_backend::threadpool;
			threadpool.submit(handle, batch);
			return batch.failure;
		}
		if (preferred != nt_positioned_backend::event && port.open(handle))
		{
			recent = nt_positioned_backend::completion_port;
			port.read(handle, batch);
		}
		else
		{
			recent = nt_positioned_backend::event;
			events.submit(handle, batch);
		}
		return batch.failure;
	}

	/** @brief Keeps one native batch alive through the existing async scheduler. */
	struct batch_work : ::fast_io::async::details::work_request
	{
		basic_nt_positioned_file &file;
		::std::span<request> requests;
		::fast_io::async::details::io_context *issuer{};
		status result{};

		batch_work(basic_nt_positioned_file &endpoint, ::std::span<request> spans) noexcept
			: file(endpoint), requests(spans)
		{
			execute = [](work_request &work) noexcept {
				auto &self{static_cast<batch_work &>(work)};
				self.result = self.file.perform(self.requests);
			};
		}

		/** @brief Completes an isolated batch inline so cached reads need no extra thread. */
		bool await_ready() noexcept
		{
			using namespace ::fast_io::async::details;
			issuer = platform_context();
			if (issuer != nullptr && !(current_loop->standalone_root && current_loop->ready.empty()))
				return false;
			result = file.perform(requests);
			return true;
		}

		/** @brief Lets the existing issuer make progress on other work while this batch joins. */
		bool await_suspend(::std::coroutine_handle<> handle) noexcept
		{
			continuation = handle;
			if (issuer->submit(static_cast<work_request &>(*this)))
				return true;
			result = file.perform(requests);
			return false;
		}

		/** @brief Returns the error only after destination ownership has returned to the issuer. */
		status await_resume() const noexcept { return result; }
	};

	static ::fast_io::async::task<void> join_batch(basic_nt_positioned_file &file, ::std::span<request> requests)
	{
		using namespace ::fast_io::async::details;
		auto const failed{co_await batch_work{file, requests}};
		if (failed != 0u)
			co_await store_native_error{{raise_nt_status, failed}};
	}

	friend auto async_pread_batch_define(basic_nt_positioned_file &source,
		::std::span<positioned_read_request> requests) requires (!Write)
	{
		return join_batch(source, requests);
	}

	friend auto async_pwrite_batch_define(basic_nt_positioned_file &sink,
		::std::span<positioned_write_request> requests) requires Write
	{
		return join_batch(sink, requests);
	}
};

using nt_positioned_file = basic_nt_positioned_file<false>;
using nt_positioned_output_file = basic_nt_positioned_file<true>;

inline namespace io
{

/**
 * @brief Reads up to 64 independent ranges from the one marked positioned endpoint.
 * @details Each nonempty destination must stay live and disjoint from the other destinations
 * and request metadata until completion. EOF publishes zero bytes, and a final fragment
 * publishes its actual length. An error is delivered after every submitted read has retired.
 * The same file may be used for another batch once this one completes.
 */
template <typename Source>
	requires ::fast_io::async::annotated_operand<Source> &&
		requires(Source &&source, ::std::span<positioned_read_request> requests) {
			{ async_pread_batch_define(::fast_io::async::details::value_operand(static_cast<Source &&>(source)), requests) }
				-> ::std::same_as<::fast_io::async::task<void>>;
		} && (::fast_io::async::details::in_levels<Source>::count == 1u &&
			  ::fast_io::async::details::in_levels<Source>::kind(0u) == ::fast_io::async::point_kind::transport)
[[nodiscard]] inline auto pread_batch(Source &&source, ::std::span<positioned_read_request> requests)
{
	// A standalone join can retire the batch on its issuer without entering the scheduler.
	return ::fast_io::async::details::make_io_operation<false, true>([&] {
		return async_pread_batch_define(::fast_io::async::details::value_operand(static_cast<Source &&>(source)), requests);
	});
}

/**
 * @brief Writes up to 64 independent ranges to an exclusively owned positioned output file.
 * @details Opening the output creates or truncates it. Each nonempty file range must be disjoint.
 * Keep the input bytes and request metadata alive through completion. Completion reports the actual
 * length per request. Every admitted write retires before the first failure in input order is raised.
 */
template <typename Sink>
	requires ::fast_io::async::annotated_operand<Sink> &&
		requires(Sink &&sink, ::std::span<positioned_write_request> requests) {
			{ async_pwrite_batch_define(::fast_io::async::details::value_operand(static_cast<Sink &&>(sink)), requests) }
				-> ::std::same_as<::fast_io::async::task<void>>;
		} && (::fast_io::async::details::out_levels<Sink>::count == 1u &&
			  ::fast_io::async::details::out_levels<Sink>::kind(0u) == ::fast_io::async::point_kind::transport)
[[nodiscard]] inline auto pwrite_batch(Sink &&sink, ::std::span<positioned_write_request> requests)
{
	return ::fast_io::async::details::make_io_operation<false, true>([&] {
		return async_pwrite_batch_define(::fast_io::async::details::value_operand(static_cast<Sink &&>(sink)), requests);
	});
}

} // namespace io
} // namespace fast_io
