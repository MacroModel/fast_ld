#pragma once

namespace fast_io::async::details
{

inline constexpr nt_read_status positioned_ring_version{300u};
inline constexpr nt_read_status positioned_ring_cq_size{2u * nt_positioned_batch_capacity};
inline constexpr nt_read_status positioned_ring_read{1u}, positioned_ring_write{5u};

#if (defined(__x86_64__) || defined(_M_X64)) && !defined(_M_ARM64EC)
/** @brief Uses the negotiated x64 version-3 submission and completion layouts. */
class nt_positioned_native_ring
{
	using u32 = nt_read_status;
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
		::std::byte const *data;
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
		sqe entries[nt_positioned_batch_capacity];
	};
	struct completion_queue
	{
		u32 head, tail;
		cqe entries[positioned_ring_cq_size];
	};
	struct mapping
	{
		u32 version, required, advisory, submission, submission_mask, completion, completion_mask;
		submission_queue *send;
		completion_queue *receive;
	};
	static_assert(sizeof(capabilities) == 20u && sizeof(parameters) == 20u && sizeof(mapping) == 48u);
	static_assert(sizeof(sqe) == 64u && sizeof(cqe) == 24u);
	static_assert(offsetof(submission_queue, entries) == 16u && offsetof(completion_queue, entries) == 8u);

	nt_positioned_handle ring;
	submission_queue *send{};
	completion_queue *receive{};
	::fast_io::win32::nt::details::submit_io_ring_fn submit{};
	u32 tail{}, head{};
	bool tried{};

public:
	bool open(bool writing = false) noexcept
	{
		auto const &api{::fast_io::win32::nt::details::get_async_native_exports()};
		capabilities available{};
		constexpr u32 capacity{nt_positioned_batch_capacity}, completion{positioned_ring_cq_size};
		if (api.query == nullptr || api.create == nullptr || api.submit == nullptr ||
			api.query(sizeof(available), &available) != 0u || available.version < positioned_ring_version ||
			available.operation_count <= (writing ? positioned_ring_write : positioned_ring_read) ||
			available.submission < capacity || available.completion < completion)
		{
			return false;
		}
		parameters request{positioned_ring_version, capacity, completion, 0u, 0u};
		mapping queues{};
		nt_positioned_handle candidate;
		if (api.create(&candidate.handle, sizeof(request), &request, sizeof(queues), &queues) != 0u ||
			queues.version != positioned_ring_version || queues.submission != capacity || queues.completion != completion ||
			queues.submission_mask != capacity - 1u || queues.completion_mask != completion - 1u ||
			queues.send == nullptr || queues.receive == nullptr ||
			reinterpret_cast<::std::uintptr_t>(queues.send) % alignof(submission_queue) != 0u ||
			reinterpret_cast<::std::uintptr_t>(queues.receive) % alignof(completion_queue) != 0u)
		{
			return false;
		}

		// Verify both queue directions with a NOP before giving the kernel any caller buffer.
		auto *sq{queues.send};
		auto *cq{queues.receive};
		if (sq->head != 0u || sq->tail != 0u || cq->head != 0u || cq->tail != 0u)
		{
			return false;
		}
		sq->entries[0] = {};
		sq->entries[0].token = 1u;
		::std::atomic_ref<u32>(sq->tail).store(1u, ::std::memory_order_release);
		constexpr ::std::int_least64_t probe_timeout{-1'000'000}; // 100 ms in 100 ns units
		if (api.submit(candidate.handle, 0u, 1u, &probe_timeout) != 0u ||
			::std::atomic_ref<u32>(sq->head).load(::std::memory_order_acquire) != 1u ||
			::std::atomic_ref<u32>(cq->tail).load(::std::memory_order_acquire) != 1u ||
			cq->entries[0].token != 1u || cq->entries[0].status != 0u)
		{
			return false;
		}
		::std::atomic_ref<u32>(cq->head).store(1u, ::std::memory_order_release);
		ring.handle = ::std::exchange(candidate.handle, nullptr);
		send = sq;
		receive = cq;
		submit = api.submit;
		tail = head = 1u;
		return true;
	}

	void bind(void *file, bool writing = false) noexcept
	{
		for (auto &entry : send->entries)
		{
			entry = {};
			entry.opcode = writing ? positioned_ring_write : positioned_ring_read;
			entry.file = file;
		}
	}

	template <typename Request>
	bool read(nt_positioned_io_batch<Request> &batch) noexcept
	{
		if (ring.handle == nullptr)
		{
			return false;
		}
		auto next{tail};
		for (auto slots{batch.active}; slots != 0u; slots &= slots - 1u)
		{
			auto const slot{static_cast<::std::size_t>(::std::countr_zero(slots))};
			auto const &request{batch.requests[slot]};
			auto &entry{send->entries[next++ & (nt_positioned_batch_capacity - 1u)]};
			entry.token = slot;
			entry.data = request.data;
			entry.offset = static_cast<::std::int_least64_t>(request.offset);
			entry.size = request.size;
		}
		::std::atomic_ref<u32>(send->tail).store(next, ::std::memory_order_release);
		auto const status{submit(ring.handle, 0u, batch.count, nullptr)};
		auto const completed{::std::atomic_ref<u32>(receive->tail).load(::std::memory_order_acquire)};
		if (completed - head != batch.count) [[unlikely]]
		{
			// Only this issuer can submit. An untouched SQ head proves that no buffer was accepted.
			if (status != 0u && completed == head &&
				::std::atomic_ref<u32>(send->head).load(::std::memory_order_acquire) == tail)
			{
				ring.reset();
				return false;
			}
			::fast_io::fast_terminate();
		}
		tail = next;
		auto pending{batch.active};
		for (auto current{head}; current != completed; ++current)
		{
			auto const &item{receive->entries[current & (positioned_ring_cq_size - 1u)]};
			nt_retire_positioned_slot(pending, item.token);
			batch.complete(item.token, item.status, item.count);
		}
		head = completed;
		::std::atomic_ref<u32>(receive->head).store(completed, ::std::memory_order_release);
		return true;
	}
	/** @brief Tries the native ring once for this exclusively owned file. */
	template <typename Request>
	bool submit_file(void *file, nt_positioned_io_batch<Request> &batch) noexcept
	{
		if (ring.handle == nullptr && !tried)
		{
			tried = true;
			constexpr bool writing{nt_positioned_io_batch<Request>::writing};
			if (open(writing))
			{
				bind(file, writing);
			}
		}
		return read(batch);
	}
};

using nt_positioned_ring = nt_positioned_native_ring;
#else
struct nt_positioned_ring
{
	template <typename Request>
	constexpr bool submit_file(void *, nt_positioned_io_batch<Request> &) const noexcept
	{
		return false;
	}
};
#endif

} // namespace fast_io::async::details
