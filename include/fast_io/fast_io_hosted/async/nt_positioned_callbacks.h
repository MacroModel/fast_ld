#pragma once

namespace fast_io::async::details
{

struct nt_positioned_callback_result
{
	nt_read_status status;
	::std::uintptr_t bytes;
};

struct nt_positioned_apc_slot : ::fast_io::win32::overlapped
{
	::fast_io::win32::nt::io_status_block block;
	nt_positioned_callback_result result;
	nt_read_status *pending;

	static void FAST_IO_WINSTDCALL complete_nt(void *context, ::fast_io::win32::nt::io_status_block *iosb,
											   nt_read_status) noexcept
	{
		auto &slot{*static_cast<nt_positioned_apc_slot *>(context)};
		slot.result = {iosb->Status, iosb->Information};
		--*slot.pending;
	}

	static void FAST_IO_WINSTDCALL complete_win32(nt_read_status error, nt_read_status bytes,
												  ::fast_io::win32::overlapped *operation) noexcept
	{
		auto &slot{*static_cast<nt_positioned_apc_slot *>(operation)};
		slot.result = {nt_positioned_win32_status(error), bytes};
		--*slot.pending;
	}
};

template <typename Request>
inline nt_read_status nt_submit_positioned_apc_win32(void *file, nt_positioned_apc_slot &slot, Request const &request) noexcept
{
	using namespace ::fast_io::win32;
	constexpr bool writing{nt_positioned_io_batch<Request>::writing};
	using buffer_type = ::std::conditional_t<writing, void const *, void *>;
	using submit_fn = int(FAST_IO_WINSTDCALL *)(void *, buffer_type, nt_read_status, overlapped *,
		decltype(&nt_positioned_apc_slot::complete_win32)) noexcept;
	static auto const submit{[]() noexcept -> submit_fn {
		auto *module{GetModuleHandleW(u"kernel32.dll")};
		return module == nullptr ? nullptr : reinterpret_cast<submit_fn>(
			GetProcAddress(module, writing ? "WriteFileEx" : "ReadFileEx"));
	}()};
	if (submit == nullptr)
		return 0xc00000bbu; // STATUS_NOT_SUPPORTED
	nt_positioned_init_overlapped(slot, request);
	return submit(file, request.data, request.size, &slot, nt_positioned_apc_slot::complete_win32) != 0
		? nt_read_pending : nt_positioned_win32_status(GetLastError());
}

template <typename Request>
inline void nt_positioned_with_apc(void *file, nt_positioned_io_batch<Request> &batch) noexcept
{
	nt_positioned_apc_slot operations[nt_positioned_batch_capacity];
	nt_read_status pending{};
	for (auto slots{batch.active}; slots != 0u; slots &= slots - 1u)
	{
		auto const index{static_cast<::std::size_t>(::std::countr_zero(slots))};
		auto &slot{operations[index]};
		auto const &request{batch.requests[index]};
		slot.pending = &pending;
		auto status{nt_issue_positioned(file, nullptr, &slot, slot.block, request, nt_positioned_apc_slot::complete_nt)};
		if (status == 0xc0000002u || status == 0xc000001cu || status == 0xc00000bbu)
			status = nt_submit_positioned_apc_win32(file, slot, request);
		if (status == nt_read_pending || status == 0u)
			++pending;
		else
			slot.result = {status, 0u};
	}
	while (pending != 0u)
	{
		::std::int_least64_t timeout{-10000000};
		::fast_io::win32::nt::NtDelayExecution(true, &timeout);
	}
	for (auto slots{batch.active}; slots != 0u; slots &= slots - 1u)
	{
		auto const index{static_cast<::std::size_t>(::std::countr_zero(slots))};
		auto const &result{operations[index].result};
		batch.complete(index, result.status, result.bytes);
	}
}

struct nt_positioned_threadpool_slot : ::fast_io::win32::overlapped
{
	::fast_io::win32::nt::io_status_block block;
	nt_positioned_callback_result result;

	static void FAST_IO_WINSTDCALL complete_nt(void *, void *, void *context,
		::fast_io::win32::nt::io_status_block *iosb, void *) noexcept
	{
		static_cast<nt_positioned_threadpool_slot *>(context)->result = {iosb->Status, iosb->Information};
	}

	static void FAST_IO_WINSTDCALL complete_win32(void *, void *, void *operation, nt_read_status error,
		::std::size_t bytes, void *) noexcept
	{
		auto *slot{static_cast<nt_positioned_threadpool_slot *>(static_cast<::fast_io::win32::overlapped *>(operation))};
		slot->result = {nt_positioned_win32_status(error), bytes};
	}
};

struct nt_positioned_threadpool_api
{
	using simple_fn = void(FAST_IO_WINSTDCALL *)(void *) noexcept;
	using wait_fn = void(FAST_IO_WINSTDCALL *)(void *, nt_read_status) noexcept;
	using nt_create_fn = nt_read_status(FAST_IO_WINSTDCALL *)(void **, void *,
		decltype(&nt_positioned_threadpool_slot::complete_nt), void *, void *) noexcept;
	using win32_create_fn = void *(FAST_IO_WINSTDCALL *)(void *,
		decltype(&nt_positioned_threadpool_slot::complete_win32), void *, void *) noexcept;
	nt_create_fn nt_create{};
	win32_create_fn win32_create{};
	simple_fn start{}, cancel{}, close{};
	wait_fn wait{};
};

class nt_positioned_threadpool
{
	void *pool{};
	nt_positioned_threadpool_api const *api{};
	bool tried{};

public:
	nt_positioned_threadpool() noexcept = default;
	nt_positioned_threadpool(nt_positioned_threadpool const &) = delete;
	nt_positioned_threadpool &operator=(nt_positioned_threadpool const &) = delete;
	~nt_positioned_threadpool()
	{
		if (pool != nullptr)
			api->close(pool);
	}

	bool open(void *file) noexcept
	{
		using namespace ::fast_io::win32;
		using exports = nt_positioned_threadpool_api;
		if (tried)
			return pool != nullptr;
		tried = true;
		static auto const native{[]() noexcept {
			using namespace ::fast_io::win32::nt::details;
			auto *module{async_native_library()};
			if (module == nullptr)
				return exports{};
			return exports{
				async_native_symbol<exports::nt_create_fn>(module, "TpAllocIoCompletion"), nullptr,
				async_native_symbol<exports::simple_fn>(module, "TpStartAsyncIoOperation"),
				async_native_symbol<exports::simple_fn>(module, "TpCancelAsyncIoOperation"),
				async_native_symbol<exports::simple_fn>(module, "TpReleaseIoCompletion"),
				async_native_symbol<exports::wait_fn>(module, "TpWaitForIoCompletion")};
		}()};
		if (native.nt_create && native.start && native.cancel && native.close && native.wait &&
			native.nt_create(&pool, file, nt_positioned_threadpool_slot::complete_nt, nullptr, nullptr) == 0u)
		{
			api = &native;
			return true;
		}
		static auto const win32{[]() noexcept {
			auto *module{GetModuleHandleW(u"kernel32.dll")};
			if (module == nullptr)
				return exports{};
			return exports{nullptr,
				reinterpret_cast<exports::win32_create_fn>(GetProcAddress(module, "CreateThreadpoolIo")),
				reinterpret_cast<exports::simple_fn>(GetProcAddress(module, "StartThreadpoolIo")),
				reinterpret_cast<exports::simple_fn>(GetProcAddress(module, "CancelThreadpoolIo")),
				reinterpret_cast<exports::simple_fn>(GetProcAddress(module, "CloseThreadpoolIo")),
				reinterpret_cast<exports::wait_fn>(GetProcAddress(module, "WaitForThreadpoolIoCallbacks"))};
		}()};
		pool = nullptr;
		if (win32.win32_create && win32.start && win32.cancel && win32.close && win32.wait)
			pool = win32.win32_create(file, nt_positioned_threadpool_slot::complete_win32, nullptr, nullptr);
		api = &win32;
		return pool != nullptr;
	}

	template <typename Request>
	void submit(void *file, nt_positioned_io_batch<Request> &batch) const noexcept
	{
		using namespace ::fast_io::win32;
		nt_positioned_threadpool_slot operations[nt_positioned_batch_capacity];
		for (auto slots{batch.active}; slots != 0u; slots &= slots - 1u)
		{
			auto const index{static_cast<::std::size_t>(::std::countr_zero(slots))};
			auto &slot{operations[index]};
			auto const &request{batch.requests[index]};
			api->start(pool);
			nt_read_status status;
			if (api->nt_create != nullptr)
				status = nt_issue_positioned(file, nullptr, &slot, slot.block, request);
			else
			{
				nt_positioned_init_overlapped(slot, request);
				nt_read_status bytes{};
				int success;
				if constexpr (nt_positioned_io_batch<Request>::writing)
					success = WriteFile(file, request.data, request.size, &bytes, &slot);
				else
					success = ReadFile(file, request.data, request.size, &bytes, &slot);
				if (success != 0)
					continue;
				auto const error{GetLastError()};
				status = error == 997u ? nt_read_pending : nt_positioned_win32_status(error);
			}
			if (status != 0u && status != nt_read_pending)
			{
				api->cancel(pool);
				slot.result = {status, 0u};
			}
		}
		api->wait(pool, 0u);
		for (auto slots{batch.active}; slots != 0u; slots &= slots - 1u)
		{
			auto const index{static_cast<::std::size_t>(::std::countr_zero(slots))};
			auto const &result{operations[index].result};
			batch.complete(index, result.status, result.bytes);
		}
	}
};

} // namespace fast_io::async::details
