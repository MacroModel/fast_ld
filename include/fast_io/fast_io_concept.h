#pragma once

/*
 * Public customization vocabulary and formal concept architecture (CPO/protocol level).
 *
 * ============================================================================
 * FORMAL ARCHITECTURE & SOUNDNESS SPECIFICATION OF `fast_io` CONCEPTS
 * ============================================================================
 *
 * 1. Foundational Layer (Layer 0: Two Orthogonal Object Domains)
 * --------------------------------------------------------------
 * All entities participating in `fast_io` belong to two orthogonal base domains
 * parameterized over an integral code-unit alphabet C:
 *
 *   (A) Value / Operand Objects (被输入输出对象, V = V_out(C) u V_in(C) u V_str(C)):
 *       - V_out(C) (`printable_object<C, T>`): Printable value producers, normalized
 *         once via `io_print_forward<C>(io_print_alias(x))` into either concrete
 *         leaf protocols (`reserve_printable`, `dynamic_reserve_printable`,
 *         `scatter_printable`, `reserve_scatters_printable`, `precise_reserve_printable`,
 *         `staged_printable`, `context_printable`, `direct_printable_to`) or
 *         transparent semantic AST nodes (`pack`, `condition`, `width`, `io_null`).
 *       - V_in(C) (`scannable_object<C, T>`, `terminal_scannable_object<C, T>`):
 *         Scannable value consumers, normalized once via
 *         `io_scan_forward<C>(io_scan_alias(x))` into concrete leaf protocols
 *         (`precise_reserve_scannable`, `contiguous_scannable`,
 *         `terminal_contiguous_padding_scannable`, `context_scannable`,
 *         `bounded_to_scannable`) or transparent semantic scan AST nodes
 *         (`scan_pack`, `scan_cond`, proxy-holding `pack`/`cond`, `io_null`).
 *       - V_str(C) (`strlike<C, T>`): String-like constructible/resizable contiguous
 *         containers serving as direct materialization codomains for `concat`.
 *
 *   (B) I/O Stream / Device Objects (输入输出对象, S = S_in u S_out, S_io = S_in n S_out):
 *       - S_in (`input_stream_object<S>`): Normalizes via `input_stream_ref` to an
 *         observer exposing `input_char_type` and read/ibuffer/pread/scatter CPOs.
 *       - S_out (`output_stream_object<S>`): Normalizes via `output_stream_ref` to an
 *         observer exposing `output_char_type` and write/obuffer/pwrite/scatter CPOs.
 *       - S_io (`io_stream_object<S>`): Duplex endpoints satisfying S_in n S_out
 *         (e.g., sockets, pipes, duplex protocol/TLS transcoders).
 *
 * 2. The Four Core Operations (Layer 1: 2x2 Domain-Codomain Matrix & Variants)
 * ----------------------------------------------------------------------------
 * Every high-level operation is one of the four canonical morphisms between V and S:
 *
 *   (1) `print` / `println`  : V_out(C)* -> S_out(C)   (`printable_to_stream`)
 *       - Variant `fmt`      : Compile-time format AST lowered into V_out(C)* -> `print`/`concat`/`to`.
 *       - Variant `concat`   : V_out(C)* -> V_str(C)   (`concat_constructible`), direct strlike
 *                              allocation/construction without an intermediate scan pass.
 *   (2) `scan`               : S_in(C) -> V_in(C)*     (`scannable_from_stream`)
 *       - Variant `parse_by_scan` : [C const*, C const*) -> V_in(C) (`parse_by_scannable`),
 *                              terminal contiguous range parser returning `parse_result<C const*>`.
 *   (3) `transmit`           : S_in(C_1) -> S_out(C_2) (`transmittable_between`)
 *                              Stream-to-stream morphism unifying raw buffer/scatter copy,
 *                              OS zero-copy offload, and fused single/multi-stage transcoders.
 *   (4) `to<T>`              : V_out(C)* -> V_in(C)    (`convertible_to`), constructs fresh T.
 *       - Variant `inplace_to`    : (T&, V_out(C)*) -> void (`inplace_convertible_to`),
 *                              mutates an existing target T in place.
 *
 * 3. Manipulator Algebra (`mnp`) & Lossless Semantic Forwarding Theorem
 * ---------------------------------------------------------------------
 *   - Non-semantic `mnp` (`hex`, `hex_get`, `leb128_put/get`, `base64_*`, `whole_get`,
 *     `line_get`, `be_get`, `aes128_gcm_*`, ...): Value-domain adapters X -> V(C) that
 *     perform single-value representation or basic transcoding by defining leaf CPOs.
 *   - Semantic `mnp` (`pack`, `scan_pack`, `cond`, `scan_cond`, `width`/`left`/`right`/
 *     `middle`/`internal`, `static_arg`, `io_null`, `parameter`): Free monoid/branching
 *     combinators directly recognized and flattened by `print`, `fmt`, `concat`, `scan`,
 *     `parse_by_scan`, `to`, and `inplace_to` *before* strategy selection.
 *   - Theorem (Lossless Concept Preservation): Flattening `(pack(a_1,...,a_k), io_null)`
 *     and selecting `cond(p, b_1, b_2)` prior to buffer/syscall/scanner selection is a
 *     strict monoid homomorphism:
 *       spell(pack(x, y)) = spell(x) ++ spell(y),   spell(io_null) = epsilon,
 *       parse(scan_pack(u, v), s) = bind(parse(u, s), u' => parse(v, u')).
 *     Consequently, the terminal operation observes the exact static reserve bounds,
 *     borrowed scatter descriptors, `c_space_free` lexical proofs, resident integer
 *     windows, and `bounded_to_scannable` upper bounds of every active leaf without
 *     type erasure or dynamic-buffer fallback.
 *
 * 4. Stream Transcoder Monoid & `transmit` Fusion Theorem
 * -------------------------------------------------------
 *   - Stream transcoders (`transcoded`, `transcode_observer`, `io_transcode`,
 *     `transcode_pipeline`: UTF-8/16/32, CRLF, Base64, AES-CTR/AES-GCM, TLS 1.3) live
 *     on S: for any D in S_d, tau(D) in S_d (d in {in, out, io}), hence every single- or
 *     multi-stage transcoder composes uniformly across `print`, `scan`, and `transmit`.
 *   - Theorem (Prefix-Finish Homomorphism & `transmit` Fusion): Each stateful transcoder
 *     tau = (Q, q_0, delta_step, delta_finish) satisfies chunk-partition invariance:
 *     for all partitions u_1...u_m = x, fold(delta_step, q_0, u_1..u_m) ++ delta_finish
 *     yields the unique canonical output [[tau]](x) (or fails at the minimal invalid
 *     prefix). Under associative pipeline composition (tau_k o ... o tau_1), `transmit`
 *     fuses source and sink decorator chains into one streaming plan `tau_out o tau_in`,
 *     eliminating intermediate stream materialization while preserving finish/error order.
 *
 * 5. Mandatory Synchronous Base & Optional Multi-Segment Asynchronous Calculus
 * ----------------------------------------------------------------------------
 *   - Synchronous support is mandatory across all protocols; asynchronous wrapping
 *     (`async(x)` / `async<Selectors...>(x)`) is strictly optional and additive.
 *   - An async operation induces a finite strict partial order (DAG) of observation
 *     points (P, <) (`operation_points`, `async_order.h`). Linear chains (stacked
 *     transcoders on one endpoint or sequential checkpoints of one producer) are totally
 *     ordered; independent endpoints/operands remain concurrent (incomparable in <).
 *   - Each selected start point p in P returns a `co_await`-able handle (`when_started`),
 *     partitioning execution into alternating segments:
 *       Sync Issue --start(p_1)--> Async Segment 1 --resume--> Sync Bridge
 *                  --start(p_2)--> Async Segment 2 --> ... --> Terminal Join,
 *     with offloaded state owned inside the operation's relocatable coroutine/state frame.
 *   - Theorem (Observation Monotonicity & Causal Soundness): Every point transitions
 *     monotonically in {unreached -> started | skipped | failed}, and for all p < q,
 *     recording `started(q)` implies `started(p) || skipped(p)` is already committed in
 *     the operation history before any coroutine awaiting `q` is resumed.
 *
 * 6. Concept Minimalism, Byte-Scatter Unification & Error-Channel Optimality
 * --------------------------------------------------------------------------
 *   - Canonical Stream Scatter Unification: Stream-level scatter CPOs operate
 *     exclusively on byte-sized `io_scatter_t` (`scatter_{write,read,pwrite,pread}_
 *     {some,all}_bytes_{overflow,underflow}_define`), matching OS kernel scatter/gather
 *     descriptors (`iovec` / `WSABUF`) without strict-aliasing hazards or 1-KiB
 *     descriptor-conversion stack buffers, while value-domain producers emit typed
 *     `basic_io_scatter_t<C>` (`scatter_printable`, `reserve_scatters_printable`).
 *   - Canonical Padding Scan: SIMD-overread contiguous scanners implement the single
 *     compile-time-bounded `terminal_contiguous_padding_scannable<C, T>` protocol.
 *   - Dual Error-ABI Closure (`cxxeh` & `herbceptions`): Every synchronous and
 *     asynchronous CPO preserves deterministic `throws` propagation under
 *     `-fherbceptions` (O(1) register-returned `std::error` discrimination) alongside
 *     zero-cost normal-path Itanium EH (`cxxeh`).
 *
 * 7. Platform Syscall Strategy & Submission/Completion Ring Algebra
 * -----------------------------------------------------------------
 *   - Two-Regime Scatter Strategy (`scatter_write_strategy_stream`, Theorem 11):
 *     Classifies devices into `vectored_syscall` (`writev`/`pwritev`, `WSASend`) vs
 *     `scalar_only` (`NtWriteFile`, `WriteFile`). Single scatters (`k = 1`) bypass
 *     kernel `iovec` import directly; small vectored batches (`B < T_vec`, 512 B on
 *     POSIX) coalesce on L1D stack into 1 `write`/`pwrite`; scalar-only streams apply
 *     greedy 8 KiB stack run-coalescing (`N_sys <= ceil(2*B_small/W) + 2*k_large`).
 *   - Submission/Completion Ring (`async::submission_completion_ring`, Theorem 12):
 *     Unifies Linux `io_uring` (`COOP_TASKRUN | SINGLE_ISSUER`), Windows 11 22H2+
 *     `IoRing` (`NtCreateIoRing` / `NtSubmitIoRing`), and BSD/macOS batched `kqueue`
 *     (`EV_ADD | EV_ONESHOT` inline changelist), amortizing N operations into
 *     `ceil(N / Q)` syscalls under lock-free SPSC release/acquire ordering.
 *
 * 8. Three-Model I/O Access Architecture (`region_io.h`)
 * ------------------------------------------------------
 *   - Formal separation of access models and orthogonal capabilities:
 *       Stream (S):     `stream_input_device`, `stream_output_device`, `stream_io_device`.
 *       Positioned (P): `positioned_input_device`, `positioned_output_device`, `positioned_io_device`.
 *       Region (R):     `region_input_device`, `region_output_device`, `region_io_device`.
 *     Independent capability refinements: `contiguous_*_region`, `padded_input_region`,
 *     `cache_temporal_output_region`, `commit_capable_region`, `sliceable_*_region`,
 *     `positioned_byte/char_*_device`, `async::native_positioned_*`.
 *   - Theorems 13 & 14 (Disjoint Subregion Commutativity & Non-Temporal Cache Bypass):
 *     Disjoint subregions `[o_i, o_i + l_i)` commute and execute lock-free across P
 *     threads with 0 syscalls, pointer-converging leaf templates,
 *     and non-temporal streaming stores (`VMOVNTDQ`) when exceeding L3 cache capacity.
 *
 * 9. Multi-Threaded Work-Stealing, Cache/NUMA Topology, & Coroutine Task I/O
 * --------------------------------------------------------------------------
 *   - Clean 4-level CDP scheduler lattice (`parallel::scheduler` ->
 *     `parallel::work_stealing_scheduler` -> `parallel::locality_affinity_scheduler`, plus
 *     compile-time `parallel::deterministic_serial_scheduler`), hardware cache/NUMA
 *     topology (`cache_topology_provider`, `numa_allocator_device`),
 *     splittable ranges (`parallel::splittable_range`), and unified
 *     Stream + Positioned + Region + Async + Parallel CPOs.
 */

#if !defined(__cplusplus)
#error "You must be using a C++ compiler"
#endif
#if !defined(__cpp_concepts)
#error "fast_io requires at least a C++20 standard compiler."
#else

#include <version>
#include <cstddef>
#include <type_traits>
#include <concepts>
#include <cstdint>
// Public protocol concepts form numeric capacity constants without relying on a higher-level umbrella header.
#include <limits>

#if defined(__HERBCEPTIONS__)
/*
`throws` changes a function's canonical type and return ABI, so recognizing the
keyword without the matching std::error definition would be an unsafe partial
configuration.  The experimental compiler publishes no versioned `__cpp_*`
macro yet; require both its language-mode macro and the runtime header rather
than inferring support from a vendor version.
*/
#if __has_include(<herbceptions/error>)
#include <herbceptions/error>
#else
#error "Herbception mode requires <herbceptions/error> from the matching runtime"
#endif
#endif

#include "fast_io_dsal/impl/misc/push_macros.h"
#include "fast_io_dsal/impl/misc/push_warnings.h"

#include "fast_io_freestanding_impl/stack/impl.h"

#include "fast_io_core_impl/freestanding/addressof.h"
#include "fast_io_core_impl/concepts/impl.h"

#include "fast_io_dsal/impl/misc/pop_macros.h"
#include "fast_io_dsal/impl/misc/pop_warnings.h"

#endif
