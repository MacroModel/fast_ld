# `fast_ld` (`fld`) — Next-Generation Multi-Format Vectorized & Out-of-Core Parallel Linker Built on `fast_io`

`fast_ld` (short command: **`fld`**) is a ground-up C++23 high-performance system linker built natively on **`fast_io`**. Going beyond conventional multi-threaded map-copy-patch linker pipelines, `fast_ld` introduces **Direct-Wire L1-LUT Multi-ISA Vector Relocation (`DWL-SIMD`)**, **Single-Pass Cache-Resident Fused Scatter-Reloc-Hash**, and **$O(1)$-Memory Out-of-Core Sliding-Window Streaming**, unifying **five binary ecosystems** (**ELF**, **Windows PE/COFF**, **Apple Mach-O**, **WebAssembly**, and **Classic UNIX `a.out`**) alongside **both** native LLVM `libLTO` **ThinLTO** and GNU `-plugin` (**GCC GIMPLE `-flto`**) in a single ~9 MiB driver.

---

## Table of Contents

1. [Why Conventional Parallel Linkers Plateau — Algorithmic & Microarchitectural Analysis](#1-why-conventional-parallel-linkers-plateau--algorithmic--microarchitectural-analysis)
2. [`fast_ld` Core Algorithms (`DWL-SIMD` & Single-Pass Fused Streaming)](#2-fast_ld-core-algorithms-dwl-simd--single-pass-fused-streaming)
3. [Intel VTune Verification of `fast_io` Foundational Primitives](#3-intel-vtune-verification-of-fast_io-foundational-primitives)
4. [Full Multi-ISA SIMD Coverage & Intel SDE / QEMU Verification](#4-full-multi-isa-simd-coverage--intel-sde--qemu-verification)
5. [Supported Formats, Architectures & Capability Matrix](#5-supported-formats-architectures--capability-matrix)
6. [Paper-Grade Idle-Machine Evaluation (`fast_ld` vs Upstream Competitor Linkers)](#6-paper-grade-idle-machine-evaluation-fast_ld-vs-upstream-competitor-linkers)
   - [6.1 Matrix I — ELF 5-Linker Multi-Scale Suite (`1-TU` to `4.02 GiB`)](#61-matrix-i--elf-5-linker-multi-scale-suite-1-tu-to-402-gib)
   - [6.2 Ultra-Large `80.01 GiB` LLVM DWARF64 Out-of-Core Evaluation (`64 GiB` Cgroup)](#62-ultra-large-8001-gib-llvm-dwarf64-out-of-core-evaluation-64-gib-cgroup)
   - [6.3 Intel VTune 2026.4 Hardware PMU Microarchitectural Profile](#63-intel-vtune-20264-hardware-pmu-microarchitectural-profile)
   - [6.4 Matrix II — Windows PE/COFF (`fld-link` / `lld-link`)](#64-matrix-ii--windows-pecoff-fld-link--lld-link)
   - [6.5 Matrix III — Apple Mach-O (`ld64.fld` / `ld64.lld`)](#65-matrix-iii--apple-mach-o-ld64fld--ld64lld)
   - [6.6 Matrix IV — WebAssembly (`wasm-ld`)](#66-matrix-iv--webassembly-wasm-ld)
   - [6.7 Matrix V — Classic UNIX `a.out` (`ld.aout`)](#67-matrix-v--classic-unix-aout-ldaout)
7. [Drop-In `replace_fld` & `replace_lld` Distributions & C++23 Library API](#7-drop-in-replace_fld--replace_lld-distributions--c23-library-api)
8. [Repository Architecture](#8-repository-architecture)

---

## 1. Why Conventional Parallel Linkers Plateau — Algorithmic & Microarchitectural Analysis

Conventional multi-threaded linkers parallelize file parsing and section copying across worker threads, yet hardware PMU profiling with **Intel VTune 2026.4 (`sep5`)** reveals four fundamental bottlenecks that cap their effective SIMD utilization (`< 3%` vector ALU instructions), inflate retired instruction counts (`4.93x` higher in conventional parallel ELF linkers), and cause catastrophic RAM blowup on `80+ GiB` debug links:

1. **Pointer-Chasing Scalar Relocation Loops (`CPI = 2.57` LLC Stall Wall)**:
   For every relocation entry `Elf64_Rela` / `IMAGE_RELOCATION` / `relocation_info`, traditional linkers execute a 4-level dependent pointer chase:
   `reloc.r_sym -> obj.symbols[r_sym] -> global_sym_slot (random 64-MiB heap address) -> target_input_section -> output_section.vaddr`, followed by a giant scalar `switch (r_type)` containing 40–90 architecture cases and branch-heavy PLT/GOT/TLS predicates. Because `global_sym_slot` misses L1/L2 cache, the out-of-order ROB fills waiting on L3/DRAM loads, leaving 256-bit/512-bit SIMD execution ports completely idle.
2. **Three-Pass DRAM Round-Tripping of Output Binaries**:
   Traditional linkers touch every output byte at least **three separate times** in DRAM:
   - *Pass A*: `memcpy` input section payloads into the `MAP_SHARED` output buffer (evicting L2/L3 cache once the binary exceeds `32 MiB`).
   - *Pass B*: Re-fetch evicted output lines from DRAM to apply relocations in-place.
   - *Pass C*: Re-fetch the entire multi-GiB output binary a third time from DRAM to compute `--build-id` (SHA/BLAKE3) or Mach-O `LC_CODE_SIGNATURE` SHA-256 page hashes.
   For an $S$-byte binary, total DRAM memory traffic is:
   $$T_{\text{legacy}}(S) \approx S_{\text{in,read}} + \underbrace{S_{\text{write}}}_{\text{copy}} + \underbrace{2 f_{\text{rel}} S}_{\text{reloc RMW}} + \underbrace{S_{\text{read}}}_{\text{build-id}} \ge 3S + 2 f_{\text{rel}} S$$
3. **Full-File `MAP_SHARED` VMA Pinning & `ext4_page_mkwrite` `#PF` Storms**:
   Mapping an `80.01 GiB` output binary and `80.38 GiB` of inputs into a single `MAP_SHARED` address space triggers `> 20,000,000` 4-KiB write page faults (`ext4_da_get_block_prep` + `folio_mkclean`), consumes `56.7–62.5 GiB` RSS, and triggers violent Linux cgroup page-reclaim thrashing (`721–780 s`) or outright OOM kills inside `64 GiB` containers.
4. **Eager Thread-Pool & `fork()` Daemon Overhead on Micro/Medium Links**:
   Spawning 16–32 OS threads (`clone3`), tearing down hundreds of VMAs synchronously, or paying `--fork` IPC socket latency adds `10–15 ms` of fixed floor latency—dominating `1-TU` incremental C/C++ builds, configure checks, and `256`-process parallel build storms.

---

## 2. `fast_ld` Core Algorithms (`DWL-SIMD` & Single-Pass Fused Streaming)

`fast_ld` (`fld`) replaces the scalar pointer-chasing, multi-pass architecture with four tightly integrated algorithms built on `fast_io`:

```mermaid
flowchart LR
    subgraph P1["1. Zero-Syscall-Storm Input & Lock-Free Resolution"]
        A1["fast_io PROT_READ MAP_PRIVATE + at(dir_fd) -L Cache"] --> A2["Pre-Hashed rapidhash + 8-Byte Prefix Lock-Free Concurrent Symtab"]
        A2 --> A3["Adaptive Lazy Multi-Slot fast_io::work_stealing_pool (0 Threads on Micro-Links)"]
    end

    subgraph P2["2. DWL-SIMD Pre-Baking"]
        B1["Per-Object L1-Resident Direct-Wire LUT (resolved_va, plt_va, got_va)"] --> B2["Multi-ISA Vectorized Batch Relocation (512b / 256b / 128b / SVE2 / RVV)"]
    end

    subgraph P3["3. Single-Pass Cache-Resident Fused Output Engine"]
        C1["<= 64 MiB: Anonymous Hugepage Buffer + Single pwrite + fast_exit(0)"]
        C2["64 MiB..24 GiB: MAP_SHARED + hash-aligned tiles for eligible debug sections"]
        C3[">= 24 GiB (80+ GiB): O(1)-RAM Out-of-Core Sliding Windows + MADV_DONTNEED"]
    end

    P1 --> P2 --> P3
```

### 2.1 Direct-Wire L1-LUT Multi-ISA Vector Relocation (`DWL-SIMD`)
Before section relocation begins, each worker thread pre-bakes a compact, dense **per-object L1-cache-resident lookup table (`sym_lut[0 .. N_obj_syms)`)** (`4–32 KiB` per `.o`, fitting 100% inside a `48 KiB` L1D cache). Every global pointer chase, COMDAT/ICF redirect, PLT vs. direct target decision, and GOT slot offset is pre-resolved **once per symbol** ($O(|V_{\text{sym}}|)$) rather than **once per relocation** ($O(|E_{\text{reloc}}|)$, where $|E_{\text{reloc}}| \gg |V_{\text{sym}}|$ by `8x–40x`).

During relocation patching, `apply_*_relocs_dwl_simd` processes contiguous runs of dominant relocations (`R_X86_64_PC32`/`PLT32`/`64`/`32S`, `R_AARCH64_CALL26`/`JUMP26`/`ADR_PREL_PG_HI21`/`ABS64`, `IMAGE_REL_AMD64_REL32`/`ADDR64`, Mach-O `X86_64_RELOC_BRANCH`/`ARM64_RELOC_BRANCH26`, Wasm 5-byte `PDEP` SLEB128/ULEB128, and UNIX `a.out` `pcrel32`/`abs32`) in **16-wide (512-bit), 8-wide (256-bit), or 4-wide (128-bit) SIMD batches** with zero hash lookups and zero `switch` branches in the hot loop.

### 2.2 Fused ELF output and build IDs

On little-endian hosts, `fld` can read ELF64 little-endian RELA records directly from a mapped file. Members of an `ar` archive need only two-byte alignment. The 24-byte relocation view permits unaligned field loads, so these members can share the same path as standalone objects. Additional tables targeting the same section are concatenated in the arena.

For large, uncompressed, non-allocated sections on POSIX, the scheduler assigns 1 MiB tasks. Each worker copies and relocates a tile, then computes its portion of the build ID. A BLAKE3 task processes up to four 256 KiB subtrees in sequence. SHA and MD5 use 1 MiB tiles. For sections that fit in one tile, the worker uses the ordinary whole-section relocation routine without checking offset order. Split sections use a bounded search for sorted relocations and a scan for unsorted ones. The boundary path handles patches that span two tiles.

This reduces temporary storage and improves cache locality. Actual memory traffic depends on the inputs, cache hierarchy and worker count.

### 2.3 $O(1)$-Memory Out-of-Core Sliding-Window Streaming (`80+ GiB` in `< 5 GiB` RAM)
For ultra-large debug binaries (`80.01 GiB` LLVM DWARF64), `out_of_core_stream_file` keeps only the compact `SHF_ALLOC` runtime image (`head_buf`) and `.symtab`/`.strtab`/`Shdr` (`tail_buf`) in RAM, streaming the `79+ GiB` non-alloc `.debug_*` middle zone through bounded sliding windows while issuing `MADV_DONTNEED` on consumed input object pages. Peak RSS drops from **`62.46 GiB` / `56.73 GiB`** down to **`4.61 GiB`** (`13.55x` reduction).

### 2.4 ELF partial linking and reproducible output

`fld -r` keeps the surviving ELF section groups, including their signature symbols and relocation sections. Grouped sections stay distinct even if they share a name. Ordinary sections use a flat member array. A later link can still discard duplicate COMDAT groups.

The symbol table reserves space for lazy archive definitions. If later extraction exceeds the estimate, the table adds storage without moving published slots. Before assigning output indices, the linker orders global symbols by a cached hash and breaks ties by name. Reused ELF output mappings have their alignment gaps cleared. Reproducibility checks use `--build-id=fast` and compare entire files across worker counts.

### 2.5 ELF runtime controls

These optimizations are enabled by default on eligible inputs. Each accepts its positive form and its `--no-` form. For example, use `--no-simd-relocs` to test scalar relocation handling. Pass the flags through a compiler driver with `-Wl,`, as in `clang++ -Wl,--thread-count=8,--no-reuse-output ...`.

| Option | Effect |
|---|---|
| `--archive-prealloc` | Reserve symbol and COMDAT slots based on archive globals and definitions. Growth remains available with this disabled. |
| `--lazy-dso` | Probe GNU hash tables directly for small links without LTO when supported by the input DSO. |
| `--merge-debug-strings` | Deduplicate eligible `.debug_str` and `.debug_line_str` sections in final links. Disable to save processing time at the cost of larger debug binaries. |
| `--direct-debug-strings` | Copy unique strings directly from input mappings into output tiles. Disable to stage the merged bytes in memory. Both modes keep the same string order and offsets. |
| `--verify-debug-strings` | Compare each merged string copy with its source before committing the output. A mismatch fails the link. Use `--no-verify-debug-strings` to measure the cost. |
| `--debug-tombstones` | Mark discarded local targets in DWARF address references during final links. Use `--no-debug-tombstones` for the legacy address encoding. |
| `--simd-debug-strings` | Locate NUL bytes in full 64-byte blocks with AVX-512BW, AVX2, SSE2 or AArch64 NEON where available. Disable to use the scalar and library search paths. String comparison and copying can still use vector instructions. |
| `--pipeline-debug-strings` | Start merging large `.debug_str` inputs while the main thread lays out symbols and dynamic tables. Disable to run these stages in sequence. |
| `--parallel-compression` | Let zstd compress large sections in parallel when compression is requested. The flag by itself does not enable compression. |
| `--mmap-relocs` | Read eligible ELF64 little-endian RELA tables in place. Disable to materialize relocation records in the arena. |
| `--simd-relocs` | Use vector relocation batches on x86-64 and AArch64. The scalar path keeps the symbol lookup table. |
| `--early-strip` | Skip parsing debug payloads and normalizing their relocations when `-S` or `-s` already discards them. |
| `--reuse-output` | Permit in-place updates of eligible existing files. Use `--no-reuse-output` for a separate output file followed by replacement. |
| `--fused-output` | Combine copying, relocation and hashing for large non-allocated sections. Disabling this also disables sliding-window output. |
| `--stream-output` | Allow sliding-window output for eligible files on POSIX. The default threshold is 24 GiB. `--stream-threshold-mb=N` overrides `FAST_LD_STREAM_THRESHOLD_MB` in MiB, with a minimum of 2. |

Use `--thread-count=N` or `--no-threads` to override automatic worker selection. For native links dominated by lazy archive inputs, automatic selection caps workers at 16 for stripped output and 28 when debug string merging is enabled. With merging disabled, the 16-worker cap applies from 2 GiB of lazy inputs. Smaller links can use fewer workers. Automatic input opening stays serial through 128 command-line inputs. `--perf` reports worker count, output mode and phase times for final ELF links.

* `--no-undefined` and `-z defs` reject unresolved strong references from live input relocations when building a shared library. `-z undefs` relaxes the check. Unknown ELF flags and unsupported output options produce diagnostics.
* Debug string merging uses byte-aligned, NUL-terminated `SHF_MERGE | SHF_STRINGS` inputs with one-byte entries. Offsets into the middle of strings are translated too. The linker keeps the original layout for `-r`, custom `SECTIONS` layouts, externally visible definitions, nonconforming input tables, NUL-dense tables exceeding the scratch budget, or a combined table of 4 GiB or more.
* Direct writing applies to merged tables of at least 1 MiB when the list of source ranges takes less space than the strings. `--perf` reports the merged byte count and the subset written directly. Use `--no-direct-debug-strings` to compare both paths without changing deduplication or compression.
* At 256 KiB of eligible string data or more, workers process larger input sections first, compare candidate strings byte for byte and retain the earliest input position for each unique string. Sorting by that position within each hash shard makes the final offsets independent of worker order. Small or high-cardinality inputs use the sharded fallback.
* Pipelining needs automatic thread selection, at least four workers, at least 16 MiB of estimated input and two or more candidate sections totaling at least 16 MiB. A coordinator shares the linker's worker pool. The linker checks the final section list and order before using the result. Explicit thread counts keep the merge synchronous. `--perf` counts the input bytes covered by SIMD string scans once, regardless of the number of passes.
* Discarded COMDAT copies can otherwise produce overlapping ranges at low addresses. Starting with 1.2.0, final links write the all-ones address minus one in legacy `.debug_ranges` and `.debug_loc` lists, and the all-ones address in `.debug_info`, `.debug_addr`, `.debug_rnglists` and `.debug_loclists`. This can change the build ID. The linker reserves one byte per symbol in objects with discarded local targets and leaves input relocation tables in place.
* Concurrent merging takes each unique string from its first input occurrence. The default byte comparison runs while the source and destination are in memory, including partial strings at output tile boundaries. It covers direct and staged copies. To check subsequent storage or transfer, verify the finished file separately.
* `--compress-debug-sections=none` is the default. `zlib` and `zstd` use level 1 by default. Optional levels use `zlib:0` through `zlib:9` or `zstd:1` through `zstd:22`. These modes need the corresponding runtime library. Sections that would grow stay uncompressed. Compression runs after relocations and before hashing, uses scratch space per active section, and disables streaming, fused output and in-place reuse. For pre-compression files up to 2 GiB the writer requests an anonymous buffer and commits the final byte count. Larger files keep file-backed staging.
* With zstd headers from 1.4 or newer and a compatible runtime, the encoder requests a content checksum for each frame, including single-threaded frames. Older codecs can fall back to the basic encoder without checksums. With multithreading support, sections of at least 16 MiB can share up to 24 codec workers at levels 1 through 6. For reproducible compressed bytes across worker counts use `--no-parallel-compression` with a fixed codec version and level.
* To run the [ELF regression tests](tests/elf_regression.py) on x86-64 Linux, run `python3 /path/to/fast_ld/tests/elf_regression.py /path/to/fld` from a writable scratch directory. The tests use Clang, LLD, GNU binutils, llvm-objcopy, llvm-dwarfdump, zlib and zstd.
* The [copy verifier test](tests/elf_debug_string_check.cc) exercises split output tiles and injects single-bit errors. From the source directory, run `clang++ -std=c++23 -O3 -Iinclude -I/path/to/fast_io/include tests/elf_debug_string_check.cc -o /tmp/fld-copy-test && /tmp/fld-copy-test`.

---

## 3. Intel VTune Verification of `fast_io` Foundational Primitives

Rather than writing ad-hoc formatting, parsing, or sorting loops in the linker, every foundational primitive in `fast_ld` was benchmarked under **Intel VTune 2026.4 Hardware PMU (`sep5`)** against custom and standard-library implementations, upgrading `fast_io` upstream whenever new multi-ISA vector paths were discovered:

| Linker Subsystem | Selected `fast_io` Primitive | Baseline Alternative | `fast_io` Latency / Time | Baseline Latency / Time | Speedup & VTune PMU Finding |
| :--- | :--- | :--- | :---: | :---: | :--- |
| **DWARF / Mach-O ULEB128 Encode** | `fast_io::mnp::leb128_put` (1B/2B + BMI2 `PDEP`) | Custom byte-shift loop | **`2.491 ns/op`** | `3.117 ns/op` | **`1.25x` faster**, **`2.55x` fewer retired insns** |
| **DWARF / Wasm ULEB128 Decode** | `fast_io::mnp::leb128_get` (1B/2B + BMI2 `PEXT`) | Custom byte-shift loop | **`2.863 ns/op`** | `3.580 ns/op` | **`1.25x` faster** (`547.2M` vs `866.4M` insns) |
| **Wasm 5-Byte Reloc Varint32** | `fast_io::mnp::wasm_padded_varint32_put` (2-insn `PDEP`) | 5-iter shift/mask loop | **`0.369 ns/op`** | `0.563 ns/op` | **`1.53x` faster**, **`CPI = 0.233`** (`4.3` insns/cycle) |
| **Bounded String-Table Scan** | `fast_io::cstr_nlen` (page-safe multi-ISA inline SIMD) | glibc PLT `strnlen` | **`0.186 ns/op`** | `0.460 ns/op` | **`2.47x` faster**, **`9.0x` fewer retired insns** (`14.4M` vs `129.6M`) |
| **Archive / Linker Script Hex Parse** | `fast_io::mnp::hex_get` / `scan_hex_u64_fast` | `std::strtoull(..., 16)` | **`6.47 ns/op`** | `44.19 ns/op` | **`6.83x` faster**, zero locale/errno TLS traffic |
| **`.eh_frame_hdr` / PE `.reloc` Sort (`262K`)** | `fast_io::operations::parallel_timsort` (32T) | `std::sort` / 32T Radix Sort | **`0.244 ms`** | `4.256 ms` / `2.143 ms` | **`17.47x` vs `std::sort`**, **`8.80x` vs custom 32T counting radix** |
| **Single-Thread Medium Table Sort** | `fast_io::operations::simd_timsort` (1T) | `std::sort` (1T) | **`0.846 ms`** | `4.256 ms` | **`5.03x` faster** on 1 thread via bitonic SIMD networks |
| **ICF & Symbol Table Hashing** | `fast_io::details::rapidhash_64bits_with_seed_fio` | `xxHash64` / FNV-1a | **`> 28 GB/s`** | `11.4 GB/s` | **`2.4x` higher throughput**, 128-bit collision-free ICF |
| **Deterministic `--build-id=fast` & `LC_UUID`** | `fast_io` Merkle `blake3_context` + `sha256_context` | Single-buffer SHA-1 | **`> 45 GB/s`** | `1.1 GB/s` | Fused into `4 MiB` output tiles (zero extra DRAM pass) |

---

## 4. Full Multi-ISA SIMD Coverage & Intel SDE / QEMU Verification

`fast_ld` (`include/fast_ld/core/simd_reloc.h`, `endian_simd.h`) and `fast_io` (`cstr_len.h`, `leb128.h`, `wasm.h`) use GCC/Clang `__builtin_*` & GNU `vector_size` extensions (and `_mm512_*` / `_mm256_*` / `_mm_*` / `<arm_neon.h>` intrinsics on MSVC) across **every major CPU SIMD architecture**—never restricted to `AVX2`:

| Architecture Family | Implemented SIMD & Bit-Manipulation Tiers | Vector Width | Verification Method |
| :--- | :--- | :---: | :--- |
| **x86-64 / i686** | `AVX10.2-512`, `AVX-512F+BW+VL+VBMI`, `AVX10.1-256`, `AVX2 + BMI2` (`PDEP`/`PEXT`), `SSE4.2`, `SSE2`, `SWAR-64` | `512b` / `256b` / `128b` / `64b` | Native execution + **Intel SDE 10.8.0 (`-spr`, `-dmr`)** |
| **AArch64 / ARMv7** | `SME2` / `SVE2` (`BDEP`/`BEXT` + `svwhilelt`), `SVE`, `ASIMD (NEON)` (`shrn` nibble mask), `ARM32 NEON` | `128b..2048b` | Clang 23 cross-build + **`qemu-aarch64 -cpu max`** |
| **RISC-V (`rv64` / `rv32`)** | `RVV 1.0` (`__riscv_v`, `vsetvl` agnostic vector length) + `Zbb` (`ctz`/`clz`/`rev8`) | `128b..1024b` | Cross-target template & portable vector verification |
| **LoongArch / Power / Z / Wasm** | LoongArch `LASX` (`256b`) & `LSX` (`128b`), PowerISA `VSX` (`128b`), IBM `s390x VX` (`128b`), WebAssembly `SIMD128` | `256b` / `128b` | Portable GNU `vector_size` + ISA builtin dispatch |

### Multi-ISA `DWL-SIMD` Kernel Latency & Intel SDE Dynamic Instruction Count (`1,048,576` Relocs/Iter)

Measured natively on `SSE2`, `SSE4.2`, and `AVX2+BMI2`, and under **Intel SDE 10.8.0** (`sde64 -spr -icount` for Sapphire Rapids `AVX-512BW+VL`; `sde64 -dmr -icount` for Diamond Rapids `AVX10.1-256` & `AVX10.2-512` on the `--sde` `65,536 x 4` workload):

| ISA Tier | Active Vector Width | `ELF_PC32` (`ns/reloc`) | `COFF_REL32` (`ns/reloc`) | `AOUT_REL32` (`ns/reloc`) | `WASM_LEB5` (`ns/reloc`) | `cstr_nlen` (`ns/sym`) | Intel SDE Dynamic Instructions (`--sde`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **`SSE2` (Baseline x86-64)** | `128-bit` | `1.861 ns` | `0.899 ns` | `1.070 ns` | `0.483 ns` | `1.307 ns` | `52,674,234` |
| **`SSE4.2` (`pmovzxdq` / `pextrd`)** | `128-bit` | `1.629 ns` | `0.721 ns` | `0.847 ns` | `0.402 ns` | `1.201 ns` | `49,789,915` (`-5.5%`) |
| **`AVX2 + BMI2` (`PDEP`/`PEXT`)** | `256-bit` | **`1.596 ns`** | **`0.884 ns`** | **`1.077 ns`** | **`0.330 ns`** | **`1.005 ns`** | **`43,820,563` (`-16.8%`)** |
| **`AVX10.1-256` (GCC 15, SDE `-dmr`)** | `256-bit` | *SDE verified* | *SDE verified* | *SDE verified* | *SDE verified* | *SDE verified* | **`46,821,267` (`-11.1%`)** |
| **`AVX-512BW+VL` (Clang 23, SDE `-spr`)** | `512-bit` | *SDE verified* | *SDE verified* | *SDE verified* | *SDE verified* | *SDE verified* | **`44,341,345` (`-15.8%`)** |
| **`AVX10.2-512` (Clang 23, SDE `-dmr`)** | `512-bit` | *SDE verified* | *SDE verified* | *SDE verified* | *SDE verified* | *SDE verified* | **`44,606,701` (`-15.3%`)** |

---

## 5. Supported Formats, Architectures & Capability Matrix

| Feature / Format | `fast_ld` (`fld`) | `mold 3.0.0` | `LLVM LLD 23.0.0` | `GNU gold 2.44` | `GNU ld.bfd 2.46` |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **ELF (`21` CPU ISAs, 32/64-bit, LE/BE)** | **Yes (All 21)** | Yes (18 ISAs) | Yes | Partial (Deprecated) | Yes (1-Thread) |
| **Windows PE/COFF (`x64`, `x86`, `arm64`, `.exe`/`.dll`/`.lib`)** | **Yes (`fld-link` / `lld-link`)** | No | Yes (`lld-link`) | No | Partial (`dlltool`) |
| **Apple Mach-O (`arm64`, `x86_64`, Fat, `.tbd`, CodeSign)** | **Yes (`ld64.fld` / `ld64.lld`)** | No | Yes (`ld64.lld`) | No | No |
| **WebAssembly (`wasm32`, `wasm64`, Reactor, `-r`, GC)** | **Yes (`wasm-ld`)** | No | Yes (`wasm-ld`) | No | No |
| **Classic UNIX `a.out` (`ZMAGIC`/`QMAGIC`/`NMAGIC`/`OMAGIC`/`-r`/Flat)** | **Yes (`ld.aout`)** | No | No | No | Legacy `i386-aout` |
| **Native In-Process Clang ThinLTO (No `LLVMgold.so` needed)** | **Yes (`libLTO`)** | **No** *(Fails without `LLVMgold.so`)* | Yes | No | No |
| **GNU `-plugin` ABI for GCC 15 Slim GIMPLE `-flto`** | **Yes** | Yes | **No** *(Fails on slim GIMPLE)* | Yes | Yes |
| **$O(1)$-Memory Out-of-Core Streaming (`80+ GiB` in `< 5 GiB` RAM)** | **Yes (`4.61 GiB`)** | No (`56.73 GiB`) | No (`62.46 GiB`) | No (OOM) | No (OOM) |
| **Multi-ISA `DWL-SIMD` Vectorized Relocation Engine** | **Yes** | No (Scalar) | No (Scalar) | No (Scalar) | No (Scalar) |

---

## 6. Paper-Grade Idle-Machine Evaluation (`fast_ld` vs Upstream Competitor Linkers)

> These tables describe historical runs. The ELF implementation and its default policies have since changed. For new comparisons, report fresh and repeated output paths separately, check the resulting executable and compare debug section sizes. Linkers can spend different amounts of time merging debug strings.

**Experimental Methodology**:
- **Hardware & OS**: 32-logical-core x86-64 workstation on dedicated idle machine (`0` competing user workloads), NVMe storage (no `tmpfs` / RAM disk), isolated inside a strict **`64 GiB` systemd memory cgroup** (`wrosvendor.slice`, `MemoryMax = 68,719,476,736`).
- **Measurement Harness**: Direct `posix_spawn` + `wait4` kernel `struct rusage` collection (zero shell/wrapper process overhead), recording median wall time (`25–61` iterations after warmups), Peak RSS (`ru_maxrss`), effective multi-core CPU utilization (`(ru_utime + ru_stime) / wall`), and minor/major page faults. Upstream `mold 3.0.0` was invoked with `--no-fork` so `wait4` captures its true worker RSS and CPU time while eliminating `--fork` socket IPC latency.

### 6.1 Matrix I — ELF 5-Linker Multi-Scale Suite (`1-TU` to `4.02 GiB`)

| Workload | `fast_ld` (`fld`) | `mold 3.0.0` | `LLD 23.0.0` | `gold 2.44` | `ld.bfd 2.46` | `fast_ld` Speedup |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **`E1` 1-TU C Micro-Link** | **`1.76 ms`** (`14.9 MiB`) | `12.02 ms` (`45.0 MiB`) | `8.70 ms` (`58.4 MiB`) | `6.76 ms` (`14.9 MiB`) | `9.50 ms` (`14.9 MiB`) | **`6.83x` vs mold**, **`4.94x` vs LLD** |
| **`E2` 1-TU C++23 Micro-Link** | **`1.79 ms`** (`14.9 MiB`) | `13.84 ms` (`45.6 MiB`) | `10.52 ms` (`59.1 MiB`) | `9.39 ms` (`16.3 MiB`) | `26.89 ms` (`22.4 MiB`) | **`7.73x` vs mold**, **`5.88x` vs LLD**, **`15.02x` vs bfd** |
| **`E3` 32-Way Storm (`256x` C++23 PIE)** | **`123.6 ms`** (`2,071/s`) | `708.3 ms` (`361/s`) | `189.5 ms` (`1,351/s`) | `165.4 ms` (`1,548/s`) | `1,170.3 ms` (`219/s`) | **`5.73x` vs mold**, **`1.53x` vs LLD**, **`9.47x` vs bfd** |
| **`E4` 32 Static `.a` Archives (`1,024 .o`)** | **`3.42 ms`** | `14.55 ms` | `8.94 ms` | `6.80 ms` | `11.33 ms` | **`4.25x` vs mold**, **`2.61x` vs LLD** |
| **`E5` Relocatable `ld -r` (`256 .o`, `29.7K` secs)** | **`12.66 ms`** (`41.1 MiB`) | `59.72 ms` (`205.9 MiB`) | `83.40 ms` (`103.8 MiB`) | `42.82 ms` (`47.6 MiB`) | `105.70 ms` (`71.1 MiB`) | **`4.72x` faster & `5.01x` less RAM vs mold**, **`6.59x` vs LLD** |
| **`E6` 256-TU C++23 Dev PIE (`--build-id=fast`)** | **`9.89 ms`** (`35.2 MiB`) | `27.38 ms` (`116.3 MiB`) | `23.56 ms` (`78.6 MiB`) | `31.09 ms` (`34.8 MiB`) | `122.84 ms` (`58.9 MiB`) | **`2.77x` faster & `3.30x` less RAM vs mold**, **`2.38x` vs LLD** |
| **`E7` 256-TU C++23 Release (`--gc-sections --icf=all`)** | **`9.79 ms`** (`34.8 MiB`) | `27.80 ms` (`116.6 MiB`) | `21.90 ms` (`76.1 MiB`) | `41.33 ms` (`48.0 MiB`) | `97.37 ms` (`58.8 MiB`) | **`2.84x` faster & `3.35x` less RAM vs mold**, **`2.24x` vs LLD** |
| **`E8` 255-TU C++23 Shared `.so` (`-shared`)** | **`10.01 ms`** (`36.4 MiB`) | `30.14 ms` (`124.6 MiB`) | `24.37 ms` (`79.6 MiB`) | `32.97 ms` (`37.2 MiB`) | `127.34 ms` (`60.0 MiB`) | **`3.01x` faster & `3.42x` less RAM vs mold**, **`2.43x` vs LLD** |
| **`E9a` 32-TU Clang 23 Native ThinLTO (No `LLVMgold.so`)** | **`35.60 ms`** *(dynamic `dlopen`)* | *Fails (No native ThinLTO)* | `33.56 ms` *(static LLVM)* | *Fails* | *Fails* | Works natively without `LLVMgold.so` |
| **`E9b` 32-TU Clang 22 ThinLTO (With `LLVMgold.so`)** | **`44.59 ms`** | `57.11 ms` | `39.46 ms` | — | — | **`1.28x` faster than `mold 3.0.0`** |
| **`E10` 32-TU GCC 15 Slim GIMPLE `-flto`** | **`32.32 ms`** | `49.03 ms` | *Fails (No GNU `-plugin`)* | `41.72 ms` | `49.03 ms` | **`#1` (`1.52x` vs mold & bfd; LLD unsupported)** |
| **`E11` Large `4.02 GiB` DWARF64 (`100-TU`, `820K` relocs)** | **`261.4 ms`** (`min 258.1 ms`, `2717%` CPU, `67.5K` flt) | `252.0 ms` (`min 250.0 ms`, `2701%` CPU, `69.4K` flt) | `771.2 ms` (`1443%` CPU, `1.07M` flt) | — | — | **`2.95x` faster & `15.9x` fewer page faults vs LLD** |

```mermaid
xychart-beta
    title "ELF 256-TU GC+ICF Link Wall Time (ms, Lower is Better)"
    x-axis ["fast_ld (fld)", "LLD 23.0.0", "mold 3.0.0", "gold 2.44", "ld.bfd 2.46"]
    y-axis "Wall Time (ms)" 0 --> 130
    bar [9.79, 21.90, 27.80, 41.33, 97.37]
```

```mermaid
xychart-beta
    title "ELF Relocatable ld -r (256-TU, 29,714 Sections) Wall Time (ms, Lower is Better)"
    x-axis ["fast_ld (fld)", "gold 2.44", "mold 3.0.0", "LLD 23.0.0", "ld.bfd 2.46"]
    y-axis "Wall Time (ms)" 0 --> 110
    bar [12.66, 42.82, 59.72, 83.40, 105.70]
```

---

### 6.2 Ultra-Large `80.01 GiB` LLVM DWARF64 Out-of-Core Evaluation (`64 GiB` Cgroup)

Linking **`2,048` DWARF64 C++ object files + CRT (`80.38 GiB` inputs -> `80.01 GiB` / `85,908,039,472`-byte PIE executable, `16,779,264` relocations, `--build-id=fast`)** on persistent NVMe storage inside a hard **`64 GiB` memory cgroup** (`wrosvendor.slice`, where input + output = `160.39 GiB`, **`2.51x` larger than physical cgroup RAM**):

| Linker | Wall-Clock Time (s) | Effective I/O Throughput | Peak RSS Memory (`GiB`) | Cgroup Headroom Used | Execution Verification (`0x491d158f7bd65ec0`) |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **`fast_ld` (`fld`, Out-of-Core Fused)** | **`331.26 s`** | **`496.3 MiB/s` (NVMe R+W saturated)** | **`4.61 GiB` (`4,718.5 MiB`)** | **`7.2%` of `64 GiB`** | **PASS (`0x491d158f7bd65ec0`)** |
| **`LLVM LLD 23.0.0`** | `721.12 s` (`2.18x` slower) | `227.9 MiB/s` (page-reclaim thrash) | `62.46 GiB` (`13.55x` higher) | `97.6%` (near-OOM) | PASS |
| **`mold 3.0.0`** | `779.80 s` (`2.35x` slower) | `210.8 MiB/s` (page-reclaim thrash) | `56.73 GiB` (`12.31x` higher) | `88.6%` (thrashing) | PASS |
| **`GNU gold 2.44`** | *OOM Killed* | — | `> 64.00 GiB` | `100%` (SIGKILL) | FAIL (OOM) |
| **`GNU ld.bfd 2.46`** | *OOM Killed* | — | `> 64.00 GiB` | `100%` (SIGKILL) | FAIL (OOM) |

```mermaid
xychart-beta
    title "80.01 GiB DWARF64 Link — Peak RSS Memory Footprint Inside 64 GiB Cgroup (GiB, Lower is Better)"
    x-axis ["fast_ld (4.61 GiB)", "mold 3.0.0 (56.73 GiB)", "LLD 23.0.0 (62.46 GiB)"]
    y-axis "Peak RSS (GiB)" 0 --> 65
    bar [4.61, 56.73, 62.46]
```

```mermaid
xychart-beta
    title "80.01 GiB DWARF64 Link — Wall-Clock Completion Time on NVMe (Seconds, Lower is Better)"
    x-axis ["fast_ld (331.3s)", "LLD 23.0.0 (721.1s)", "mold 3.0.0 (779.8s)"]
    y-axis "Wall Time (s)" 0 --> 800
    bar [331.26, 721.12, 779.80]
```

---

### 6.3 Intel VTune 2026.4 Hardware PMU Microarchitectural Profile

Hardware event-based sampling (`vtune -collect hotspots -knob sampling-mode=hw` via Intel `sep5` PMU driver) across **`30x` consecutive `256-TU C++23 --gc-sections --icf=all --build-id=fast` ELF links**:

| Hardware PMU Metric | `fast_ld` (`fld`) | `mold 3.0.0` (`--no-fork`) | `LLVM LLD 23.0.0` | `fast_ld` Advantage |
| :--- | :---: | :---: | :---: | :--- |
| **Elapsed Wall Time (`30x` links)** | **`0.451 s`** | `0.899 s` | `0.706 s` | **`1.99x` faster than mold**, **`1.57x` faster than LLD** |
| **Total Multi-Core CPU Time** | **`1.714 s`** | `14.699 s` | `1.315 s` | **`8.58x` less CPU core-time / energy than `mold 3.0.0`** |
| **Instructions Retired (HW PMU)** | **`3,386,400,000`** (`3.39B`) | `16,699,200,000` (`16.70B`) | `5,208,000,000` (`5.21B`) | **`4.93x` fewer instructions than mold**, **`1.54x` fewer than LLD** |
| **CPI Rate (Cycles Per Instruction)** | **`1.919`** | `2.571` | `1.039` | **`1.34x` lower stall CPI than mold** under multi-core concurrency |
| **Peak RSS Memory** | **`34.8 MiB`** | `116.6 MiB` | `76.1 MiB` | **`3.35x` lower than mold**, **`2.19x` lower than LLD** |

> [!IMPORTANT]
> **Why `fast_ld` Retires `4.93x` Fewer Instructions and `8.58x` Less CPU Time**:
> `fast_ld` pre-hashes symbols once, pre-bakes L1-resident `DWL-SIMD` LUTs, vectorized-patches relocations in 256b/512b batches, uses `fast_io::operations::parallel_timsort` + `rapidhash` 128-bit ICF, writes into an anonymous hugepage region (`0` `ext4_page_mkwrite` faults), and exits via `fast_io::fast_exit(0)` (`3.39B` retired instructions total vs `16.70B`).

---

### 6.4 Matrix II — Windows PE/COFF (`fld-link` / `lld-link`)

Head-to-head comparison against **`LLVM lld-link 23.0.0`** (`x64` & `ARM64`, including `/DLL` + `/IMPLIB:` short-import archive generation interoperable with MSVC `link.exe` & `lld-link`, `/OPT:REF,ICF`, `.pdata`/`.xdata` associative SEH unwind retention, and `.reloc` ASLR base relocation tables):

| PE/COFF Workload | `fast_ld` (`fld-link`) | `LLVM lld-link 23.0.0` | Speedup | Peak RSS (`fast_ld` vs `LLD`) |
| :--- | :---: | :---: | :---: | :---: |
| **`P1` 1-TU Win64 Micro `.exe`** | **`1.28 ms`** | `6.70 ms` | **`5.23x`** | **`14.8 MiB`** vs `50.4 MiB` (`3.41x` less) |
| **`P2` 128-TU Win64 `/DLL` + `/IMPLIB:` (`32` exports)** | **`4.25 ms`** (`451%` CPU) | `9.99 ms` (`113%` CPU) | **`2.35x`** | **`18.8 MiB`** vs `52.3 MiB` (`2.78x` less) |
| **`P3` 256-TU Win64 `/OPT:REF,ICF` `.exe` + DLL Import** | **`5.88 ms`** (`516%` CPU) | `13.43 ms` (`153%` CPU) | **`2.28x`** | **`18.8 MiB`** vs `54.6 MiB` (`2.90x` less) |
| **`P4` 256-TU Windows `ARM64` `/OPT:REF,ICF` `.exe`** | **`5.69 ms`** | `13.51 ms` | **`2.37x`** | **`18.8 MiB`** vs `54.6 MiB` (`2.90x` less) |
| **`P5` 32-TU Win64 ThinLTO** | `40.55 ms` *(dynamic `dlopen(libLTO)`)* | `22.70 ms` *(static LLVM)* | Native ThinLTO | Standalone `9.1 MiB` binary vs `115 MiB` LLD |

---

### 6.5 Matrix III — Apple Mach-O (`ld64.fld` / `ld64.lld`)

Head-to-head comparison against **`LLVM ld64.lld 23.0.0`** (`arm64` & `x86_64`, `.tbd` stub resolution, `-dead_strip`, `-r` `MH_OBJECT` merging, `LC_DYLD_INFO_ONLY` opcodes/export trie, and parallel multi-core SHA-256 `LC_CODE_SIGNATURE` ad-hoc signing):

| Mach-O Workload | `fast_ld` (`ld64.fld`) | `LLVM ld64.lld 23.0.0` | Speedup | Peak RSS (`fast_ld` vs `LLD`) |
| :--- | :---: | :---: | :---: | :---: |
| **`M1` 1-TU `arm64` Micro `MH_EXECUTE`** | **`1.26 ms`** | `7.39 ms` | **`5.87x`** | **`14.8 MiB`** vs `52.1 MiB` (`3.52x` less) |
| **`M2` 128-TU `arm64` `-dylib` + SHA-256 CodeSign** | **`6.05 ms`** (`424%` CPU) | `12.38 ms` (`158%` CPU) | **`2.05x`** | **`18.8 MiB`** vs `55.2 MiB` (`2.94x` less) |
| **`M3` 256-TU `arm64` `-dead_strip` + SHA-256 CodeSign** | **`7.62 ms`** (`376%` CPU) | `12.90 ms` (`151%` CPU) | **`1.69x`** | **`18.8 MiB`** vs `57.2 MiB` (`3.04x` less) |
| **`M4` 256-TU `x86_64` `-dead_strip` `MH_EXECUTE`** | **`7.18 ms`** | `14.31 ms` | **`1.99x`** | **`18.8 MiB`** vs `60.0 MiB` (`3.19x` less) |
| **`M5` 256-TU `arm64` `-r` Relocatable `MH_OBJECT`** | **`6.20 ms`** | `15.33 ms` | **`2.47x`** | **`18.8 MiB`** vs `56.4 MiB` (`3.00x` less) |
| **`M6` 32-TU `arm64` ThinLTO + CodeSign** | `36.30 ms` *(dynamic `dlopen(libLTO)`)* | `24.35 ms` *(static LLVM)* | Native ThinLTO | Verified SHA-256 SuperBlob |

---

### 6.6 Matrix IV — WebAssembly (`wasm-ld`)

Head-to-head comparison against **`LLVM wasm-ld 23.0.0`** (`wasm32` & `wasm64` `memory64`, zero-copy direct `WASM_SEC_CODE`/`WASM_SEC_DATA` scatter-write, BMI2 `PDEP` / SIMD 4-way 5-byte varint patching, `--gc-sections`, `call_indirect` table synthesis, and automatic multi-version `libLTO` failover):

| WebAssembly Workload | `fast_ld` (`wasm-ld`) | `LLVM wasm-ld 23.0.0` | Speedup | Peak RSS (`fast_ld` vs `LLD`) |
| :--- | :---: | :---: | :---: | :---: |
| **`W1` 1-TU `wasm32` Micro Reactor** | **`1.31 ms`** | `5.97 ms` | **`4.56x`** | **`14.8 MiB`** vs `51.8 MiB` (`3.50x` less) |
| **`W2` 128-TU `wasm32` `--gc-sections` Reactor** | **`3.94 ms`** | `9.22 ms` | **`2.34x`** | **`18.8 MiB`** vs `54.1 MiB` (`2.88x` less) |
| **`W3` 512-TU `wasm32` Large Module (`--gc-sections`)** | **`6.74 ms`** (`480%` CPU) | `22.59 ms` (`116%` CPU) | **`3.35x`** | **`18.8 MiB`** vs `67.8 MiB` (`3.61x` less) |
| **`W4` 256-TU `wasm64` (`-mwasm64` `memory64`)** | **`4.61 ms`** | `14.40 ms` | **`3.12x`** | **`18.8 MiB`** vs `59.3 MiB` (`3.15x` less) |
| **`W5` 32-TU `wasm32` ThinLTO** | `43.04 ms` *(cross-`libLTO` failover)* | `24.41 ms` (`wasm-ld-21`) | Auto-failover | Node.js V8 execution verified |

---

### 6.7 Matrix V — Classic UNIX `a.out` (`ld.aout`)

Full 32-core parallel + `DWL-SIMD` vectorized classic BSD/Research UNIX `a.out` linker supporting `OMAGIC` (`0407`), `NMAGIC` (`0410`), `ZMAGIC` (`0413` demand-paged), `QMAGIC` (`0314` Linux compact demand-paged), `-r` relocatable merging, `.a` archives, `N_COMM` common blocks, and `--oformat=binary` flat kernel/bootloader images:

| UNIX `a.out` / Flat-Binary Workload | `fast_ld` (`ld.aout`) | `GNU ld.bfd 2.46` | Speedup | Peak RSS |
| :--- | :---: | :---: | :---: | :---: |
| **`A1` 1-TU `ZMAGIC` (`0413`) Demand-Paged Executable** | **`1.27 ms`** | — | Native `a.out` | `14.8 MiB` |
| **`A2` 64-TU `QMAGIC` (`0314`) Compact Executable** | **`3.06 ms`** | — | Native `a.out` | `18.8 MiB` |
| **`A3` 256-TU `ZMAGIC` (`131,072` 32-bit Relocations)** | **`4.45 ms`** (`409%` CPU) | — | **`29.5M` relocs/s** | `18.8 MiB` |
| **`A4` 256-TU `-r` Relocatable `a.out` Merger** | **`5.60 ms`** | — | Native `a.out -r` | `18.8 MiB` |
| **`A5` 256-TU `--oformat=binary` Flat Image** | **`4.40 ms`** | `10.99 ms` | **`2.50x`** | `18.8 MiB` |

```mermaid
xychart-beta
    title "Multi-Format Large Link Speed Comparison — fast_ld (fld) vs LLVM LLD 23.0.0 (ms, Lower is Better)"
    x-axis ["ELF 256-TU", "ELF ld -r", "PE/COFF 256-TU", "Mach-O 256-TU", "Mach-O -r", "Wasm 512-TU", "Wasm64 256-TU"]
    y-axis "Wall Time (ms)" 0 --> 90
    bar [9.79, 12.66, 5.88, 7.18, 6.20, 6.74, 4.61]
    bar [21.90, 83.40, 13.43, 14.31, 15.33, 22.59, 14.40]
```
*(First bar in each pair = `fast_ld` (`fld`); second bar = `LLVM LLD 23.0.0`.)*

---

### 6.8 Matrix VI — Native Apple Silicon M4 (`arm64` / `AArch64`) Evaluation & Hardware PMU Profile

Measured natively on **Apple M4** (`10` cores: `4P + 6E`, `128 B` L2 cache lines, `16 KiB` VM pages, `arm64-apple-darwin`) via a zero-shell `posix_spawn` + `waitid(WNOWAIT)` + `proc_pid_rusage(RUSAGE_INFO_V4)` kernel PMU harness recording median wall time, Peak RSS, hardware retired instructions (`ri_instructions`), and CPU core cycles (`ri_cycles`):

#### A. Native Apple Mach-O `arm64` (`ld64.fld` vs Apple `ld-prime` vs `LLVM ld64.lld 20.1.8`)

| Native Mach-O `arm64` Workload | `fast_ld` (`ld64.fld`) | Apple `ld-prime` (`/usr/bin/ld`) | `LLVM ld64.lld 20.1.8` | `fast_ld` Speedup & PMU Advantage |
| :--- | :---: | :---: | :---: | :--- |
| **`M4-MachO-1` 1-TU Micro + SHA-256 CodeSign** | **`1.83 ms`** (`3.1 MiB`, `22.7M` insns) | `17.02 ms` (`28.8 MiB`, `212.1M` insns) | `18.03 ms` (`31.1 MiB`, `281.5M` insns) | **`9.31x` vs Apple `ld`**, **`9.86x` vs LLD**, **`9.3x` lower RSS** |
| **`M4-MachO-2` 128-TU `-dylib` + CodeSign** | **`4.46 ms`** (`12.3 MiB`, `72.4M` insns) | `21.76 ms` (`33.9 MiB`, `315.9M` insns) | `24.60 ms` (`36.9 MiB`, `375.0M` insns) | **`4.88x` vs Apple `ld`**, **`5.52x` vs LLD**, **`4.4x` fewer insns** |
| **`M4-MachO-3` 256-TU `-dead_strip` + CodeSign** | **`6.19 ms`** (`16.3 MiB`, `112.9M` insns) | `22.09 ms` (`37.1 MiB`, `375.6M` insns) | `26.66 ms` (`39.6 MiB`, `403.1M` insns) | **`3.57x` vs Apple `ld`**, **`4.31x` vs LLD**, **`3.3x` fewer insns** |
| **`M4-MachO-4` 256-TU `-r` Relocatable `MH_OBJECT`** | **`5.30 ms`** (`15.5 MiB`, `83.5M` insns) | `15.41 ms` (`32.0 MiB`, `283.7M` insns) | *Unsupported (`-r` not implemented)* | **`2.91x` faster & `3.40x` fewer insns vs Apple `ld`** |
| **`M4-MachO-5` 16-TU ThinLTO (`-flto=thin`) + CodeSign** | **`27.35 ms`** (`min 26.22 ms`) | `47.39 ms` | `26.33 ms` | **`1.73x` faster than Apple `ld`** |

#### B. ELF `aarch64-linux-gnu` & Cross-Format (`fast_ld` vs `mold 3.0.0` vs `LLD 20.1.8` vs `gold 2.44` vs `ld.bfd 2.44`)

| Apple M4 AArch64 Workload (`256 TUs`, `~50K+` relocs) | `fast_ld` (`fld`) | `mold 3.0.0` (`--no-fork`) | `LLD 20.1.8` | `gold 2.44` (`--threads`) | `ld.bfd 2.44` | `fast_ld` Hardware PMU & Speedup |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **`M4-ELF-0` 1-TU Micro PIE** | **`1.70 ms`** (`19.9M` insns, `5.8M` cyc) | `4.36 ms` (`71.7M` insns, `50.9M` cyc) | `14.54 ms` (`236.7M` insns) | `3.99 ms` | `5.98 ms` | **`2.57x` vs mold (`8.8x` fewer cycles)**, **`8.57x` vs LLD**, **`2.35x` vs gold** |
| **`M4-ELF-1` 32 Static `.a` Archives (`256 TUs`)** | **`7.06 ms`** (`83.0M` insns, `28.3M` cyc) | `7.30 ms` (`172.4M` insns, `127.6M` cyc) | `20.99 ms` (`336.6M` insns) | `14.89 ms` | `40.73 ms` | **`#1` (`4.51x` fewer cycles than mold)**, **`2.97x` vs LLD**, **`2.11x` vs gold** |
| **`M4-ELF-2` 256-TU Relocatable (`-r`)** | **`8.63 ms` min** (`11.62 ms` med, `98.6M` insns) | `16.47 ms` min (`19.78 ms` med, `297.4M` insns) | `56.21 ms` (`662.8M` insns) | `22.12 ms` | `47.51 ms` | **`1.70x–1.91x` vs mold (`3.32x` fewer cycles)**, **`4.84x` vs LLD** |
| **`M4-ELF-3` 256-TU PIE (`--build-id=fast`)** | **`6.38 ms`** (`123.7M` insns, `88.9M` cyc) | `9.23 ms` (`214.5M` insns, `166.5M` cyc) | `23.55 ms` (`371.3M` insns) | `18.86 ms` *(sha1)* | `47.37 ms` *(sha1)* | **`1.45x` vs mold (`1.87x` fewer cycles)**, **`3.69x` vs LLD** |
| **`M4-ELF-4` 256-TU PIE (`--gc-sections --icf=all`)** | **`6.14 ms`** (`106.1M` insns, `85.0M` cyc) | `8.79 ms` (`201.6M` insns, `165.2M` cyc) | `35.04 ms` (`454.8M` insns) | `25.72 ms` | — | **`1.43x` vs mold (`1.94x` fewer cycles)**, **`5.71x` vs LLD**, **`4.19x` vs gold** |
| **`M4-ELF-5` 256-TU Shared DSO (`-shared`)** | **`6.72 ms`** (`119.6M` insns, `88.8M` cyc) | `10.24 ms` (`222.6M` insns, `175.2M` cyc) | `27.84 ms` (`380.1M` insns) | `21.05 ms` | `45.63 ms` | **`1.52x` vs mold (`1.97x` fewer cycles)**, **`4.15x` vs LLD**, **`3.13x` vs gold** |
| **`M4-ELF-6` 256-TU DWARF Debug PIE (`-g`)** | **`8.63 ms`** (`147.2M` insns, `107.1M` cyc) | `14.93 ms` (`272.3M` insns, `221.5M` cyc) | `28.18 ms` (`448.5M` insns) | `25.37 ms` | `68.44 ms` | **`1.73x` vs mold (`2.07x` fewer cycles)**, **`3.27x` vs LLD**, **`7.93x` vs bfd** |
| **`M4-ELF-7` 256-TU DWARF + `zstd` (`--compress-debug-sections=zstd`)** | **`8.36 ms`** (`174.4M` insns, `115.4M` cyc) | `11.56 ms` (`275.6M` insns, `199.8M` cyc) | `28.71 ms` (`437.1M` insns) | — | — | **`1.38x` vs mold (`1.73x` fewer cycles)**, **`3.43x` vs LLD** |
| **`M4-COFF` 256-TU Windows `ARM64` (`/OPT:REF`)** | **`6.21 ms`** (`91.7M` insns) | — | `35.07 ms` (`472.3M` insns) | — | — | **`5.64x` faster & `5.15x` fewer instructions vs `lld-link`** |
| **`M4-WASM` 256-TU `wasm32` (`--gc-sections`)** | **`6.65 ms`** (`92.8M` insns) | — | `20.58 ms` (`330.8M` insns) | — | — | **`3.10x` faster & `3.56x` fewer instructions vs `wasm-ld`** |

---

## 7. Drop-In `replace_fld` & `replace_lld` Distributions & C++23 Library API

Building `fast_ld` automatically stages two zero-configuration drop-in replacement trees inside the build directory (`<build>/replace_fld` and `<build>/replace_lld`):

### 7.1 Build Instructions

CMake fetches [fast_io](https://github.com/MacroModel/fast_io_new) at the immutable 40-char commit SHA selected by `FAST_LD_FAST_IO_GIT_TAG` (currently `b67d0c847401a87b0e533f32672b1d27a4cde100` across all architectures).

```bash
# Default build (automatically fetches pinned fast_io commit via CMake FetchContent):
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 32

# Offline / local fast_io checkout override:
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DFAST_LD_FAST_IO_DIR=/path/to/fast_io_new
cmake --build build -j 32

# Build and package one Linux x86-64 release with static libstdc++ and libgcc.
isa=x86_64
cmake -S . -B "build/$isa" -DCMAKE_BUILD_TYPE=Release -DFAST_LD_NATIVE_ARCH=OFF \
    -DFAST_LD_STATIC_RUNTIME=ON -DFAST_LD_X86_ISA="$isa"
cmake --build "build/$isa" -j 8
tools/package-linux.sh "build/$isa" dist
```

#### Linux x86-64 downloads

Choose a [release archive](https://github.com/MacroModel/fast_ld/releases/latest) for the machine running the linker. The archive and extracted directory use the same instruction-set name as `FAST_LD_X86_ISA`. Choose `x86_64` if you are unsure. The official binaries require glibc 2.38 or newer.

| Archive name component | CPU features used by the build |
|---|---|
| `x86_64` | Baseline x86-64 including SSE2 |
| `x86_64_ssse3` | Baseline plus SSE3 and SSSE3 |
| `x86_64_avx2` | SSSE3, SSE4.1, SSE4.2, POPCNT, AVX and AVX2 |
| `x86_64_avx512` | The AVX2 requirements plus FMA, F16C, AVX-512F, AVX-512BW and AVX-512VL |

The operating system must also enable the selected vector registers. The AVX2 package is built from the x86-64 baseline with `-mavx2`, so it does not require the full x86-64-v3 feature set. For a build machine without the selected instructions, set `FAST_LD_PACKAGE_RUNNER` to an executable wrapper that runs the package version check under an emulator.

To upgrade `fast_io` explicitly, bump `FAST_LD_FAST_IO_GIT_TAG` in [CMakeLists.txt](CMakeLists.txt) (or pass `-DFAST_LD_FAST_IO_GIT_TAG=<40-hex-commit-sha>`).

### 7.2 Drop-In Replacement for LLVM `LLD` (`replace_lld/bin`)

`<build>/replace_lld/bin` provides `ld`, `lld`, `ld.lld`, `ld64.lld`, `lld-link`, `wasm-ld`, and `ld.aout`:

```bash
# Clang / GCC ELF builds (including -flto=thin and GCC -flto!):
clang++ -O3 -flto=thin -B/path/to/build/replace_lld/bin -fuse-ld=lld app.cc -o app
g++     -O3 -flto=auto -B/path/to/build/replace_lld/bin app.cc -o app

# Windows PE/COFF cross or native linking:
/path/to/build/replace_lld/bin/lld-link /SUBSYSTEM:CONSOLE /OPT:REF,ICF main.obj /OUT:app.exe

# Apple Mach-O linking with multi-core SHA-256 ad-hoc code signing:
/path/to/build/replace_lld/bin/ld64.lld -arch arm64 -platform_version macos 14.0 14.0 -dead_strip -adhoc_codesign main.o -lSystem -o app

# WebAssembly (wasm32 / wasm64) linking:
/path/to/build/replace_lld/bin/wasm-ld --no-entry --gc-sections --export-all mod.o -o mod.wasm

# Classic UNIX a.out linking:
/path/to/build/replace_lld/bin/ld.aout -zmagic -e _start crt0.o main.o -lc -o a.out
```

### 7.3 Standalone `fld` Prefix & Zero-Config Build Interception (`replace_fld`, `fld -run`)

`<build>/replace_fld` provides `bin/{fld, fast_ld, ld.fld, ld64.fld, fld-link, wasm-ld, ld, ld.aout}`, `lib/fld/fld-wrapper.so`, and `libexec/fld/ld`, supporting `fld -run <command>` `LD_PRELOAD` interception of `execve`/`posix_spawn` across Make, Ninja, Cargo, and CMake builds without modifying build scripts:

```bash
/path/to/build/replace_fld/bin/fld -run ninja -j 32
/path/to/build/replace_fld/bin/fld -run cargo build --release
```

### 7.4 Embeddable C++23 Library API (`#include <fast_ld.h>` or `#include <fld.h>`)

```cpp
#include <fld.h>
#include <fast_io.h>

int main()
{
    ::std::string_view const args[]{
        "-pie", "--gc-sections", "--icf=all", "--build-id=fast",
        "Scrt1.o", "main.o", "-lc", "-o", "app"};
    ::fld::link_diagnostic diag{};
    auto const rc{::fld::link(::fld::flavor::elf, args, 9u, diag)};
    if (rc != ::fld::errc::ok)
    {
        ::fast_io::io::perrln(::fast_io::u8err(), diag.message);
        return 1;
    }
    return 0;
}
```

---

## 8. Repository Architecture

```text
fast_ld/
├── CMakeLists.txt                       # C++23 build + pinned fast_io FetchContent + replace_fld/ & replace_lld/ staging
├── .clang-format                        # fast_io / fast_ld code formatting specification
├── include/
│   ├── fast_ld.h                        # Public single-header C++23 entry point (`#include <fast_ld.h>`)
│   ├── fld.h                            # Short-name public header alias (`#include <fld.h>`)
│   └── fast_ld/                         # (Note: `fast_io` headers are fetched from pinned commit via CMake FetchContent)
│       ├── fast_ld.h                    # Multi-flavor driver & `fast_ld::link(...)` dispatcher
│       ├── version.h                    # `flavor`, `errc`, `link_diagnostic`, `namespace fld = ::fast_ld`
│       ├── core/
│       │   ├── arena_pool.h             # Lock-free TLAB bump arena & lazy multi-slot `fast_io::work_stealing_pool`
│       │   ├── concurrent_symtab.h      # Lock-free pre-hashed `rapidhash` + `prefix8` concurrent symbol table
│       │   ├── endian_simd.h            # Multi-ISA vector types, `cstr_nlen` bridge, endian wire helpers
│       │   ├── simd_reloc.h             # `DWL-SIMD` multi-ISA (`512b`/`256b`/`128b`/SVE2/RVV) batch relocation kernels
│       │   ├── hash_buildid.h           # Parallel Merkle BLAKE3 / SHA-256 / SHA-1 / MD5 `--build-id` & `LC_UUID`
│       │   ├── input_engine.h           # `PROT_READ` `MAP_PRIVATE` loader, `at(dir)` `-L` cache, archive parser
│       │   ├── leb128_zstd_zlib.h       # `fast_io::mnp::leb128_get/put` & `wasm_padded_varint32_put` codecs
│       │   └── output_engine.h          # Transactional `at(dir)` + `MADV_HUGEPAGE` + `out_of_core_stream_file`
│       ├── lto/
│       │   └── lto_engine.h             # Runtime `libLTO` ThinLTO/Full-LTO + GNU `plugin-api.h` GCC `-flto` host
│       ├── elf/                         # 21-ISA ELF32/ELF64 LE/BE linker, GC/ICF, linker scripts, CSR `ld -r`
│       ├── coff/                        # Windows PE32/PE32+ (`x64`/`x86`/`arm64`) `/DLL`, `/IMPLIB:`, `/OPT:REF,ICF`
│       ├── macho/                       # Apple Mach-O (`arm64`/`x86_64`) Fat, `.tbd`, `-dead_strip`, `-r`, CodeSign
│       ├── wasm/                        # WebAssembly (`wasm32`/`wasm64`) zero-copy scatter, `--gc-sections`, `-r`
│       └── aout/                        # Classic UNIX `a.out` (`OMAGIC`/`NMAGIC`/`ZMAGIC`/`QMAGIC`/`-r`/Flat binary)
└── src/
    └── fast_ld/
        ├── main.cc                      # Multi-call CLI driver (`fld`, `fast_ld`, `fld -run`, `ld.lld`, `lld-link`, `ld64.lld`, `wasm-ld`, `ld.aout`)
        ├── fld_wrapper.cc               # `fld-wrapper.so` `LD_PRELOAD` `execve`/`posix_spawn` interceptor
        ├── lto_engine.cc                # Dynamic `libLTO` loader with lazy per-target failover + GNU plugin host
        ├── elf_*.cc                     # Parallel-compiled explicit instantiations across all 21 ELF CPU targets
        ├── coff_targets.cc              # 32-core parallel `DWL-SIMD` PE/COFF linker implementation
        ├── macho_targets.cc             # 32-core parallel `DWL-SIMD` Mach-O linker + SHA-256 code signer
        ├── wasm_targets.cc              # 32-core parallel `DWL-SIMD` zero-copy WebAssembly linker
        └── aout_targets.cc              # 32-core parallel `DWL-SIMD` classic UNIX `a.out` linker
```
