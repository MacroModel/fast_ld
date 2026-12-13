#pragma once

/**
 * @file yyjson.h
 * @brief Complete Glass-Isolated C++20/23/26 `fast_io`-Native Rewrite of `yyjson`.
 *        See `include/fast_io_driver/readme.md` for the complete English user manual and examples.
 *
 * Architectural Highlights:
 *  1. 100% Glass Driver Isolation: Zero symbols, macros, or compile-time side effects unless explicitly `#include`d.
 *  2. Parametric Data Types & Full Extended Numeric Domain (`basic_config<CharT, SintT, UintT, RealT, DecT, Alloc>`):
 *     - Freely substitute default integer (`SintT` / `UintT`) or floating-point (`RealT` / `DecT`) types while keeping
 *       default `sizeof(yyjson::val) == 16` bytes (4 values per 64B cache line, flat position-independent DFS tape).
 *     - Native support for `u8`–`u128`, `i8`–`i128`, arbitrary-precision `yyjson::bigint` (overcoming C `yyjson`'s
 *       64-bit ceiling), binary floating-point `f8` (`float8_e4m3fn`, `float8_e5m2`), `f16` (`float16`, `bfloat16`),
 *       `f32`, `f64`, `f80`, `f128`, and IEEE-754 decimal interchange `dec32`, `dec64`, `dec128`.
 *  3. Deferred / Lazy Parsing & Zero-Copy Modes:
 *     - `read_flag::number_as_raw` & `read_flag::bignum_as_raw` (on-demand evaluation via `val.get<T>()`),
 *     - `read_flag::lazy_subtree` / `mnp::yyjson_lazy_get(doc, depth)` (SIMD bracket-validated deferred subtrees,
 *       materialized on demand via `yyjson::materialize_subtree(val)`),
 *     - `yyjson::ondemand_value` (0-allocation lazy field cursor),
 *     - `read_flag::borrow_strings` & `yyjson::read_insitu` (0-allocation string slices).
 *  4. Multi-ISA Native-Builtin SIMD & Fused Pipeline Algorithms:
 *     - GCC/Clang 100% native vector types + `__builtin_*` (zero `<immintrin.h>`/`<x86intrin.h>`), MSVC `_mm*`:
 *       `x86_64` (`AVX-512BW` 64B, `AVX2` 32B, `SSSE3` 16B, `SSE2` 16B), `AArch64` (`SME2`/`SVE2`/`SVE` + `NEON`),
 *       `LoongArch64` (`LASX` 256b + `LSX` 128b), `RISC-V 64` (`RV64GC` SWAR), + `constexpr`.
 *     - Fused integer/float `union` reader (1-`umulh` Eisel-Lemire Stage-1 GPR IEEE-754 bit-pack + dual-word SWAR)
 *       and fused `tag`-dispatched writer (`+-0.0` / small integer `double` + 16-bit `":` / `",` delimiter fusion).
 *  5. Full `fast_io` Combinatorial S/P/R I/O & Dual Error-ABI (`__HERBCEPTIONS__` prioritized + C++ EH + `-fno-exceptions`):
 *     - S / P / R (`io::print`/`io::scan`, `io::pprint`/`io::pscan`, `io::rprint`/`io::rscan`, `fmt::{print,pprint,rprint}`
 *       with single-argument `mnp::beg`/`mnp::dev_cur`/`mnp::task_cur`/`mnp::end`/`fpos` coordinate anchors & mid-call
 *       segmented I/O, `padded_input_region` + `commit_capable_region`, `parse_by_scan`, `concat_fast_io`, `to`),
 *     - Hybrid Scanner Lattice: 100%-accelerated zero-FSM `scan_contiguous_define` & `scan_contiguous_padding_define`
 *       on complete/padded contiguous views (`parse_by_scan`, `rscan`, contiguous `pscan`, `native_file_loader`,
 *       `padded_iregion_view`, `ibuffer_view`) + resumable pushdown state machine (`scan_context_define`) across
 *       arbitrary 1-byte / N-byte stream partition boundaries!
 *     - 4-Quadrant Execution (Sync / `mnp::async` x 1T / `mnp::parallel` + `parallel_parse_ndjson`,
 *       `parallel_write_ndjson`, `parallel_write_ndjson_to_region`, `parallel_parse_top_array`), and Transactional
 *       (`mnp::tx::atomic_record` + `mut_doc::transaction` + atomic RFC 6902 JSON Patch).
 */

#if __has_include(<string_view>)
#include <string_view>
#endif

#include "../fast_io_freestanding.h"
#include "../fast_io_unit/fp8.h"
#include "../fast_io_unit/binary.h"
#include "../fast_io_unit/decimal.h"
#include "../fast_io_dsal/string_view.h"
#include "../fast_io_dsal/string.h"
#include "../fast_io_dsal/vector.h"

#if ((__STDC_HOSTED__ == 1 && (!defined(_GLIBCXX_HOSTED) || _GLIBCXX_HOSTED == 1) && \
	  !defined(_LIBCPP_FREESTANDING)) ||                                             \
	 defined(FAST_IO_ENABLE_HOSTED_FEATURES))
#include "../fast_io_hosted.h"
#endif

#include "../fast_io_dsal/impl/misc/push_macros.h"
#include "../fast_io_dsal/impl/misc/push_warnings.h"

#include "yyjson_impl/defs.h"
#include "yyjson_impl/bigint_numeric.h"
#include "yyjson_impl/simd.h"
#include "yyjson_impl/val_doc.h"
#include "yyjson_impl/reader.h"
#include "yyjson_impl/writer.h"
#include "yyjson_impl/io_integration.h"

#ifdef FAST_IO_YYJSON_HAS_X86_SIMD
#undef FAST_IO_YYJSON_HAS_X86_SIMD
#endif
#ifdef FAST_IO_YYJSON_HAS_NEON
#undef FAST_IO_YYJSON_HAS_NEON
#endif
#ifdef FAST_IO_YYJSON_HAS_LSX
#undef FAST_IO_YYJSON_HAS_LSX
#endif
#ifdef FAST_IO_YYJSON_HAS_UNICODE_SIMD
#undef FAST_IO_YYJSON_HAS_UNICODE_SIMD
#endif
#ifdef FAST_IO_YYJSON_HAS_UTF_WIDE_LOOKUP
#undef FAST_IO_YYJSON_HAS_UTF_WIDE_LOOKUP
#endif
#ifdef FAST_IO_YYJSON_COLD_CC
#undef FAST_IO_YYJSON_COLD_CC
#endif
#ifdef FAST_IO_YYJSON_HC_MOVE_RETURN
#undef FAST_IO_YYJSON_HC_MOVE_RETURN
#endif

#include "../fast_io_dsal/impl/misc/pop_macros.h"
#include "../fast_io_dsal/impl/misc/pop_warnings.h"
