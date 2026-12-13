#pragma once

namespace fast_io::async::details
{

/** @brief Owns completion routing for one private, overlapped file object. */
class nt_positioned_port
{
	using block = ::fast_io::win32::nt::io_status_block;
	using packet = ::fast_io::win32::nt::details::io_completion_packet;
	using overlapped = ::fast_io::win32::overlapped;
	struct overlapped_entry
	{
		::std::uintptr_t key;
		overlapped *operation;
		::std::uintptr_t status;
		nt_read_status transferred;
	};
	using get_many_fn = int(FAST_IO_WINSTDCALL *)(void *, overlapped_entry *, nt_read_status,
												  nt_read_status *, nt_read_status, int) noexcept;
	using set_modes_fn = int(FAST_IO_WINSTDCALL *)(void *, unsigned char) noexcept;

	nt_positioned_handle port;
	::fast_io::win32::nt::details::async_native_exports const *native{};
	get_many_fn get_many{};
	bool tried{};
	bool skip_success{};

	bool open_native(void *file) noexcept
	{
		using namespace ::fast_io::win32::nt;
		auto const &api{::fast_io::win32::nt::details::get_async_native_exports()};
		if (api.create_completion == nullptr || (api.remove_completion_ex == nullptr && api.remove_completion == nullptr))
		{
			return false;
		}

		nt_positioned_handle candidate;
		constexpr nt_read_status access{0x100003u}; // SYNCHRONIZE | IO_COMPLETION_QUERY_STATE | IO_COMPLETION_MODIFY_STATE
		if (api.create_completion(&candidate.handle, access, nullptr, 1u) != 0u)
		{
			return false;
		}
		struct association
		{
			void *port, *key;
		} target{candidate.handle, this};
		block result;
		if (NtSetInformationFile(file, &result, &target, sizeof(target), file_information_class::FileCompletionInformation) != 0u)
		{
			return false;
		}
		port.handle = ::std::exchange(candidate.handle, nullptr);
		native = &api;

		nt_read_status flags{3u}; // FILE_SKIP_COMPLETION_PORT_ON_SUCCESS | FILE_SKIP_SET_EVENT_ON_HANDLE
		skip_success = NtSetInformationFile(file, &result, &flags, sizeof(flags),
											file_information_class::FileIoCompletionNotificationInformation) == 0u;
		return true;
	}

	bool open_win32(void *file) noexcept
	{
		using namespace ::fast_io::win32;
		port.handle = CreateIoCompletionPort(file, nullptr, reinterpret_cast<::std::uintptr_t>(this), 1u);
		if (port.handle == nullptr)
		{
			return false;
		}

		auto *module{GetModuleHandleW(u"kernel32.dll")};
		if (module != nullptr)
		{
			get_many = reinterpret_cast<get_many_fn>(GetProcAddress(module, "GetQueuedCompletionStatusEx"));
			auto set_modes{reinterpret_cast<set_modes_fn>(GetProcAddress(module, "SetFileCompletionNotificationModes"))};
			skip_success = set_modes != nullptr && set_modes(file, 3u) != 0;
		}
		return true;
	}

	template <typename Request>
	void read_native(void *file, nt_positioned_io_batch<Request> &batch) const noexcept
	{
		block status_blocks[nt_positioned_batch_capacity];
		nt_positioned_slots pending_slots{};
		nt_read_status pending{};
		for (auto slots{batch.active}; slots != 0u; slots &= slots - 1u)
		{
			auto const slot{static_cast<::std::size_t>(::std::countr_zero(slots))};
			auto const &request{batch.requests[slot]};
			auto &status_block{status_blocks[slot]};
			auto *token{reinterpret_cast<void *>(static_cast<::std::uintptr_t>(slot + 1u))};
			auto const status{nt_issue_positioned(file, nullptr, token, status_block, request)};
			if (status == nt_read_pending || (status == 0u && !skip_success))
			{
				pending_slots |= nt_positioned_slots{1u} << slot;
				++pending;
			}
			else
			{
				batch.complete(slot, status, status == 0u ? status_block.Information : 0u);
			}
		}

		packet packets[nt_positioned_batch_capacity];
		while (pending != 0u)
		{
			nt_read_status removed{1u};
			auto const result{native->remove_completion_ex != nullptr
								  ? native->remove_completion_ex(port.handle, packets, pending, &removed, nullptr, 0u)
								  : native->remove_completion(port.handle, &packets[0].key, &packets[0].context, &packets[0].result, nullptr)};
			if (result != 0u || removed == 0u || pending < removed) [[unlikely]]
			{
				::fast_io::fast_terminate();
			}
			for (nt_read_status i{}; i != removed; ++i)
			{
				auto const &item{packets[i]};
				auto const slot{reinterpret_cast<::std::uintptr_t>(item.context) - 1u};
				if (item.key != this) [[unlikely]]
				{
					::fast_io::fast_terminate();
				}
				nt_retire_positioned_slot(pending_slots, slot);
				batch.complete(slot, item.result.Status, item.result.Information);
			}
			pending -= removed;
		}
	}

	template <typename Request>
	void read_win32(void *file, nt_positioned_io_batch<Request> &batch) const noexcept
	{
		using namespace ::fast_io::win32;
		overlapped operations[nt_positioned_batch_capacity];
		nt_positioned_slots pending_slots{};
		nt_read_status pending{};
		for (auto slots{batch.active}; slots != 0u; slots &= slots - 1u)
		{
			auto const slot{static_cast<::std::size_t>(::std::countr_zero(slots))};
			auto const &request{batch.requests[slot]};
			auto &operation{operations[slot]};
			nt_positioned_init_overlapped(operation, request);
			nt_read_status bytes{};
			bool immediate;
			if constexpr (nt_positioned_io_batch<Request>::writing)
				immediate = WriteFile(file, request.data, request.size, &bytes, &operation) != 0;
			else
				immediate = ReadFile(file, request.data, request.size, &bytes, &operation) != 0;
			auto const error{immediate ? 0u : GetLastError()};
			if (error == 997u || (immediate && !skip_success)) // ERROR_IO_PENDING
			{
				pending_slots |= nt_positioned_slots{1u} << slot;
				++pending;
			}
			else
			{
				batch.complete(slot, nt_positioned_win32_status(error), bytes);
			}
		}

		auto retire = [&](::std::uintptr_t key, overlapped *operation, nt_read_status bytes) noexcept {
			auto const address{reinterpret_cast<::std::uintptr_t>(operation)};
			auto const offset{address - reinterpret_cast<::std::uintptr_t>(operations)};
			if (key != reinterpret_cast<::std::uintptr_t>(this) || offset >= sizeof(operations) || offset % sizeof(overlapped) != 0u) [[unlikely]]
			{
				::fast_io::fast_terminate();
			}
			auto const slot{offset / sizeof(overlapped)};
			nt_retire_positioned_slot(pending_slots, slot);
			batch.complete(slot, static_cast<nt_read_status>(operation->Internal), bytes);
		};
		while (pending != 0u)
		{
			if (get_many != nullptr)
			{
				overlapped_entry entries[nt_positioned_batch_capacity];
				nt_read_status removed{};
				if (get_many(port.handle, entries, pending, &removed, UINT32_MAX, 0) == 0 || removed == 0u || pending < removed) [[unlikely]]
				{
					::fast_io::fast_terminate();
				}
				for (nt_read_status i{}; i != removed; ++i)
				{
					retire(entries[i].key, entries[i].operation, entries[i].transferred);
				}
				pending -= removed;
			}
			else
			{
				nt_read_status bytes{};
				::std::size_t key{};
				overlapped *operation{};
				GetQueuedCompletionStatus(port.handle, &bytes, &key, &operation, UINT32_MAX);
				retire(key, operation, bytes);
				--pending;
			}
		}
	}

public:
	bool open(void *file) noexcept
	{
		if (tried)
		{
			return port.handle != nullptr;
		}
		tried = true;
		return open_native(file) || open_win32(file);
	}

	template <typename Request>
	void read(void *file, nt_positioned_io_batch<Request> &batch) const noexcept
	{
		if (native != nullptr)
		{
			read_native(file, batch);
		}
		else
		{
			read_win32(file, batch);
		}
	}
};

} // namespace fast_io::async::details
