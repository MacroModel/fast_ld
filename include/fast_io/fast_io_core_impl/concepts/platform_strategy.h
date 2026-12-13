#pragma once

/*
 * ============================================================================
 * FORMAL PLATFORM STRATEGY & SUBMISSION/COMPLETION RING CONCEPTS
 * ============================================================================
 *
 * Theorem 11 (Two-Regime Optimal Scatter Syscall Selection):
 * ----------------------------------------------------------
 * Let D be an unbuffered byte output observer receiving a non-empty descriptor
 * sequence S = ((p_0, l_0), ..., (p_{k-1}, l_{k-1})) with total byte extent
 * B = sum_{i=0}^{k-1} l_i. Let C_sys > 0 be the kernel transition fixed cost,
 * c_iov * k be the kernel iovec/WSABUF import + multi-segment page-pinning
 * cost, and c_copy * B be the L1D stack-coalescing copy cost.
 *
 *   (1) Single-Descriptor Degeneracy (k = 1):
 *       C_scalar(1, B) = C_sys < C_sys + c_iov = C_vec(1, B).
 *       Routing k = 1 directly to `write`/`pwrite` strictly dominates `writev`
 *       / `pwritev` for every payload size B >= 0 while preserving atomicity.
 *
 *   (2) Vectored-Syscall Regime (`scatter_io_capability::vectored_syscall`,
 *       e.g. POSIX `writev`/`pwritev` on Linux, FreeBSD, Darwin/macOS):
 *       For k >= 2, stack-coalesced scalar write costs C_sys + c_copy * B,
 *       whereas vectored `writev` costs C_sys + c_iov(k). Because c_copy * B <
 *       c_iov(k) iff B <= T_vec := floor(c_iov(2) / c_copy) (~512 B on modern
 *       x86-64/ARM64 kernels where `__import_iovec` + `iov_iter` setup costs
 *       ~30-38 ns vs < 3 ns L1D copy), coalescing all k descriptors into one
 *       stack buffer when B <= T_vec and dispatching zero-copy `writev`/`pwritev`
 *       (clamped to `max_vectored_count`, e.g. UIO_MAXIOV = 1024) when B > T_vec
 *       achieves the lower envelope min(C_scalar_coalesced, C_vec) everywhere.
 *       Message-preserving transports (e.g. Winsock datagram-capable sockets)
 *       set T_vec = 0 so `WSASend` always preserves exact call/message framing.
 *
 *   (3) Scalar-Only Syscall Regime (`scatter_io_capability::scalar_only`,
 *       e.g. Windows `nt_file` `NtWriteFile` and `win32_file` `WriteFile`,
 *       where `NtWriteFileGather` requires page-aligned, page-sized segments):
 *       Naive descriptor iteration executes k syscalls at cost k * C_sys.
 *       With stack accumulator capacity W = `scalar_run_coalesce_bytes` (8192 B
 *       on NT/Win32, ~450 ns per syscall), greedy run-coalescing appends every
 *       descriptor with l_i <= W / 2 into the stack window (flushing in 1
 *       syscall when full) and flushes + writes any large descriptor l_i > W / 2
 *       directly zero-copy. For small-fragment byte sum B_small and k_large
 *       large fragments, total syscalls satisfy:
 *           N_sys <= ceil(2 * B_small / W) + 2 * k_large,
 *       and N_sys == 1 whenever B <= W, reducing syscall count by up to W-fold
 *       with zero heap allocation and exact short-write / exception prefixes.
 *
 * Theorem 12 (Submission/Completion Ring Amortization & SPSC Linearizability):
 * ----------------------------------------------------------------------------
 * Unlike readiness reactors (`epoll`/`poll`/`select`, which still require O(N)
 * `read`/`write` syscalls per N operations: N_sys = N + 1) or per-request handle
 * multiplexers (`WaitForMultipleObjects`: N_sys = 2N), a Submission/Completion
 * Ring R = (SQ, CQ, capacity Q, stage, enter, reap) stages m <= Q requests in
 * user-space memory (`stage`, 0 syscalls), publishes them with a release store
 * to `sq_tail` and transitions to the kernel once (`enter`, 1 syscall: Linux
 * `io_uring_enter`, Windows 11 22H2+ `NtSubmitIoRing`, or BSD/Darwin batched
 * `kevent` changelist+eventlist), and harvests all m completions with an
 * acquire load of `cq_tail` (`reap`, 0 syscalls):
 *     N_sys(N) = ceil(N / Q),   lim_{N -> Q} N_sys(N) / N = 1 / Q.
 * Single-issuer SPSC ordering (`store(sq_tail, release)` -> kernel acquire ->
 * kernel `store(cq_tail, release)` -> issuer `load(cq_tail, acquire)`) proves
 * strict happens-before between caller buffer preparation, kernel DMA/copy, and
 * coroutine frame resumption without locks or per-operation kernel objects.
 */

namespace fast_io
{

enum class scatter_io_capability : unsigned char
{
	scalar_only = 0,
	vectored_syscall = 1
};

struct scatter_write_strategy_policy
{
	scatter_io_capability capability{scatter_io_capability::scalar_only};
	::std::size_t vectored_coalesce_bytes{};
	::std::size_t scalar_run_coalesce_bytes{};
	::std::size_t max_vectored_count{1u};
};

template <typename T>
concept scatter_write_strategy_stream = requires {
	{
		scatter_write_strategy_define(::fast_io::io_type<::std::remove_cvref_t<T>>)
	} noexcept -> ::std::same_as<::fast_io::scatter_write_strategy_policy>;
	typename ::fast_io::details::compile_time_size_constant<
		scatter_write_strategy_define(::fast_io::io_type<::std::remove_cvref_t<T>>).vectored_coalesce_bytes>;
	typename ::fast_io::details::compile_time_size_constant<
		scatter_write_strategy_define(::fast_io::io_type<::std::remove_cvref_t<T>>).scalar_run_coalesce_bytes>;
	typename ::fast_io::details::compile_time_size_constant<
		scatter_write_strategy_define(::fast_io::io_type<::std::remove_cvref_t<T>>).max_vectored_count>;
	requires(scatter_write_strategy_define(::fast_io::io_type<::std::remove_cvref_t<T>>).max_vectored_count != 0u);
};

namespace async
{

/**
 * @brief Formal concept for batched Submission/Completion Ring engines.
 * @details Unifies Linux `io_uring` (`uring`), Windows 11 22H2+ `IoRing` (`nt_io_ring`),
 *          and BSD/macOS batched changelist+eventlist `kqueue` (`kqueue_wait`).
 *          Staging mutates only user-space ring/changelist slots (`noexcept`, 0 syscalls);
 *          `ring_enter_define` amortizes submission and optional completion waiting into a
 *          single kernel transition per batch.
 */
template <typename Ring, typename Request>
concept submission_completion_ring = requires(Ring &ring, Ring const &cring, Request &req, bool wait_for_completion) {
	{ ring_available_define(ring) } noexcept -> ::std::same_as<bool>;
	{ ring_busy_define(cring) } noexcept -> ::std::same_as<bool>;
	{ ring_stage_define(ring, req) } noexcept -> ::std::same_as<bool>;
	{ ring_enter_define(ring, wait_for_completion) } noexcept -> ::std::same_as<void>;
};

} // namespace async

} // namespace fast_io
