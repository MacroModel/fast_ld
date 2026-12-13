# `fast_io_driver` — Glass-Isolated Drivers & `fast_io::yyjson` User Manual

All headers under `include/fast_io_driver/` follow **strict glass isolation**: they introduce zero symbols, macros, or compile-time overhead unless explicitly `#include`d.

This manual provides the complete reference and engineering guide for **`<fast_io_driver/yyjson.h>`**, a header-only C++20/23/26 `fast_io`-native rewrite and extension of `yyjson` featuring:

- Parametric numeric, character, and allocator types (`u8`–`u128`, `i8`–`i128`, arbitrary-precision `bigint`, `f8`–`f128`, `dec32`–`dec128`, `char`/`char8_t`/`char16_t`/`char32_t`/`wchar_t`) while preserving a 16-byte default `yyjson::val` flat tape;
- Native-builtin multi-ISA SIMD (`x86_64` AVX-512BW / AVX2 / SSSE3 / SSE2, `AArch64` SME2 / SVE2 / SVE / NEON, `LoongArch64` LASX / LSX, `RV64` / `i686` SWAR, and `constexpr`);
- Full combinatorial `fast_io` **S / P / R** I/O (`print`/`scan`, `pprint`/`pscan`, `rprint`/`rscan`), `mnp::parallel` zero-compaction `writev`/`pwritev`, `mnp::async`, and `mnp::tx` transactional I/O;
- Complete `fast_io` `at(...)` / `drt(...)` / `native_file`-style hosted file APIs (`read_file`, `parallel_read_file`, `write_file`, `parallel_write_file`);
- Dual error ABI supporting deterministic Herbceptions (`-fherbceptions`, prioritized), standard C++ exceptions (`fast_io::error`), `-fno-exceptions`, and non-throwing `try_*` APIs.

---

## Table of Contents

1. [Quick Start & Headers](#1-quick-start--headers)
2. [Parametric Configuration & Extended Numeric Types](#2-parametric-configuration--extended-numeric-types)
3. [DOM Navigation, Mutation, JSON Pointer, Patch, & Transactions](#3-dom-navigation-mutation-json-pointer-patch--transactions)
4. [Dialects, Parsing Options, Lazy Subtrees, & On-Demand Cursors](#4-dialects-parsing-options-lazy-subtrees--on-demand-cursors)
5. [Manipulator Reference (`mnp::*` & `mnp::*_get`)](#5-manipulator-reference-mnp--mnp_get)
6. [S / P / R Combinatorial I/O & Output Strategy Guide](#6-s--p--r-combinatorial-io--output-strategy-guide)
7. [Hosted File APIs (`at`, `drt`, `io_temp`, `io_dup`, `open_mode`, `perms`)](#7-hosted-file-apis-at-drt-io_temp-io_dup-open_mode-perms)
8. [Multi-Threaded (`mnp::parallel`), Async, & NDJSON Batch Pipelines](#8-multi-threaded-mnpparallel-async--ndjson-batch-pipelines)
9. [Error Handling (`-fherbceptions`, C++ Exceptions, `-fno-exceptions`)](#9-error-handling--fherbceptions-c-exceptions--fno-exceptions)
10. [Compile-Time (`constexpr`) & Freestanding Usage](#10-compile-time-constexpr--freestanding-usage)
11. [Benchmarks — `aarch64-apple-darwin` (Apple Series M4)](#11-benchmarks--aarch64-apple-darwin-apple-series-m4)

---

## 1. Quick Start & Headers

| Environment | Headers to Include |
| :--- | :--- |
| **Freestanding / Core** (parsing, DOM, string/buffer/region serialization, `constexpr`) | `#include <fast_io_driver/yyjson.h>` |
| **Hosted** (files, `obuf_file`, `dir_file`, `io::print`/`scan`, `work_stealing_pool`) | `#include <fast_io.h>`<br>`#include <fast_io_device.h>`<br>`#include <fast_io_driver/yyjson.h>` |

```cpp
#include <fast_io.h>
#include <fast_io_device.h>
#include <fast_io_driver/yyjson.h>

namespace yj = fast_io::yyjson;
namespace mnp = fast_io::manipulators;

int main()
{
    // 1. Parse JSON (zero-copy mmap + 68-byte zeroed SIMD sentinel on POSIX)
    yj::doc d = yj::read_file("input.json");

    // 2. Query values
    auto name = d["service"].as_string_view();
    auto port = d["port"].get<std::uint16_t>();
    auto ratio = d["ratio"].get<double>();

    // 3. Print formatted JSON to a buffered file (fast_io Stream S)
    fast_io::obuf_file out{"output.json"};
    fast_io::io::print(out, mnp::yyjson_pretty(d, /*indent_spaces=*/2, /*leading_spaces=*/0, /*newline_at_end=*/true));

    // 4. Or write atomically relative to a directory handle (fast_io at() idiom)
    fast_io::dir_file dir{"configs"};
    yj::write_file(fast_io::at(dir), "service.json", d, {.flags = yj::write_flag::pretty});
}
```

---

## 2. Parametric Configuration & Extended Numeric Types

### Customizing `basic_config`

All DOM types (`basic_doc<Config>`, `basic_val<Config>`, `basic_mut_doc<Config>`, `basic_mut_val<Config>`, `basic_ndjson_batch<Config>`) are parameterized on `basic_config`:

```cpp
template <
    std::integral CharT = char,
    typename SintT = std::int_least64_t,
    typename UintT = std::uint_least64_t,
    typename RealT = double,
    typename DecT = fast_io::decimal64_bid,
    typename Allocator = fast_io::native_global_allocator>
struct basic_config;
```

Default aliases (`default_config = basic_config<>`):

- `yyjson::doc`, `yyjson::val`, `yyjson::mut_doc`, `yyjson::mut_val`, `yyjson::ndjson_batch`, `yyjson::bigint`, `yyjson::ondemand_value`.
- Under `default_config`, `sizeof(yyjson::val) == 16` bytes (4 nodes per 64-byte cache line in a flat position-independent DFS tape).

```cpp
// Example: UTF-8 (char8_t) document using 128-bit integers and IEEE-754 decimal128
using finance_cfg = yj::basic_config<
    char8_t,
    __int128_t,
    __uint128_t,
    double,
    fast_io::decimal128_bid>;

auto fdoc = yj::read<finance_cfg>(u8R"({"amount":99999999999999999999999999.75})");
```

### Full Extended Numeric Domain

Unlike C `yyjson` (which caps integers at 64-bit), `fast_io::yyjson` transparently stores overflowed/extended numeric values in an arena `ext_num_slab` while keeping ordinary 64-bit numbers inline:

- **Integers**: `std::int8_t`..`std::int64_t`, `__int128_t`, `std::uint8_t`..`std::uint64_t`, `__uint128_t`, and arbitrary-precision `yyjson::bigint`.
- **Binary Floating-Point**: `fast_io::float8_e4m3fn`, `fast_io::float8_e5m2`, `fast_io::float16`, `fast_io::bfloat16`, `float`, `double`, `long double` (`f80`), and `fast_io::software_float128` (`f128`).
- **Decimal Floating-Point**: `fast_io::decimal32_bid` (`dec32`), `fast_io::decimal64_bid` (`dec64`), `fast_io::decimal128_bid` (`dec128`).

```cpp
auto d = yj::read(R"({"u128":340282366920938463463374607431768211455,"big":1234567890123456789012345678901234567890,"price":19.95})");

auto max128 = d["u128"].get<__uint128_t>();
auto big = d["big"].get<yj::bigint>();
auto price = d["price"].get<fast_io::decimal64_bid>();
```

### Zero-DOM Direct C++ Serialization (`mnp::yyjson_direct`)

Encode native C++ values (scalars, `u128`/`i128`, `f8`–`f128`, `dec32`–`dec128`, `bigint`, strings, ranges, maps) directly into any `fast_io` sink without constructing a DOM:

```cpp
std::vector<__uint128_t> ids{1, 2, (static_cast<__uint128_t>(1) << 100u)};
fast_io::obuf_file obf{"ids.json"};
fast_io::io::println(obf, mnp::yyjson_direct(ids));
```

---

## 3. DOM Navigation, Mutation, JSON Pointer, Patch, & Transactions

### Reading & Querying Immutable Documents (`doc` / `val`)

```cpp
yj::doc d = yj::read(R"({"users":[{"id":1,"name":"Alice"},{"id":2,"name":"Bob"}]})");

// Subscript lookup (throws on missing key / out-of-range / type mismatch)
auto first_name = d["users"][0]["name"].as_string_view();

// Non-throwing pointer lookup
if (auto const *v = d.root().find("users"))
{
    for (auto const &elem : v->as_array())
    {
        for (auto [key, val] : elem.as_object())
        {
            // iterate key/value pairs
        }
    }
}

// RFC 6901 JSON Pointer
auto const *alice = d.at_pointer("/users/0/name");

// Reuse the same `doc` in hot loops to keep tape & primary arena slab warm
yj::doc reusable{};
for (std::string_view payload : inputs)
{
    reusable.reset_for_reuse();
    yj::read_error_info err{};
    if (yj::try_read(payload, reusable, {}, &err) == yj::errc::ok)
    {
        // process reusable.root()
    }
}
```

### Mutating Documents (`mut_doc` / `mut_val`), Transactions, & RFC 6902 / 7386 Patch

Convert an immutable `doc` to a `mut_doc` (or build from scratch), mutate with transactional rollback safety, and optionally freeze back to an immutable `doc`:

```cpp
yj::mut_doc md = d.to_mut_doc();

// Manual RAII transaction: automatically rolls back if `tx.commit()` is not reached
{
    yj::mut_doc::transaction tx{md};
    auto *users = md.root().find("users");
    auto *new_user = md.obj();
    new_user->obj_put(md.str("id"), md.num(3));
    new_user->obj_put(md.str("name"), md.str("Carol"));
    users->arr_push(new_user);
    tx.commit();
}

// Atomic RFC 6902 JSON Patch (all-or-nothing rollback on any failed op/test)
auto patch = yj::read(R"([
    {"op":"test","path":"/users/0/name","value":"Alice"},
    {"op":"replace","path":"/users/0/name","value":"Alicia"}
])");
md.apply_patch(patch.root()); // or md.try_apply_patch(patch.root())

// RFC 7386 JSON Merge Patch
auto merge = yj::read(R"({"version":2,"deprecated":null})");
md.set_root(md.merge_patch(md.root_ptr(), merge.root()));
```

---

## 4. Dialects, Parsing Options, Lazy Subtrees, & On-Demand Cursors

### Supported Dialects (`yj::spec`)

| `spec` | Behavior |
| :--- | :--- |
| `spec::rfc8259` | Strict RFC 8259 JSON (default). |
| `spec::rfc7159` | RFC 7159 compatible. |
| `spec::rfc4627` | Requires root value to be an object or array. |
| `spec::jsonc` | Allows `//` and `/* */` comments, trailing commas, and UTF-8 BOM. |
| `spec::json5` | Full JSON5: comments, trailing commas, `'single quotes'`, unquoted keys, hex integers, `Infinity`/`NaN`, extended escapes/whitespace. |
| `spec::ndjson` | Newline-delimited JSON / JSON Lines (`stop_when_done` per record). |

### Zero-Copy & Deferred Parsing Modes

1. **In-Situ Parsing (`read_insitu`)**: Mutates a writable buffer (`+64` bytes padding recommended) in place to unescape strings with zero string copies.
2. **String Borrowing (`read_flag::borrow_strings`)**: References unescaped strings directly in immutable input (valid while the source buffer/region outlives `doc`).
3. **Raw / Deferred Numbers (`read_flag::number_as_raw`, `read_flag::bignum_as_raw`)**: Keeps number lexemes as raw slices and parses them on demand when `val.get<T>()` is called.
4. **Lazy Subtree Parsing (`read_flag::lazy_subtree` / `read_options::lazy_depth`)**: Validates nested containers at depth `>= lazy_depth` with SIMD bracket matching and stores them as `raw_subtree`; materialize only the branch you need via `yj::materialize_subtree(val)`:

   ```cpp
   auto d = yj::read(json_text, {.flags = yj::read_flag::lazy_subtree, .lazy_depth = 1});
   if (d["event_type"].as_string_view() == "payment")
   {
       yj::doc payload = yj::materialize_subtree(d["payload"]);
       auto cents = payload["amount_cents"].get<std::int64_t>();
   }
   ```

5. **Zero-Allocation On-Demand Cursor (`yj::ondemand_value`)**: Lookup fields directly in raw JSON text without allocating any DOM nodes:

   ```cpp
   yj::ondemand_value root{json_text};
   auto uid = root["meta"]["user_id"].get<std::uint64_t>();
   ```

---

## 5. Manipulator Reference (`mnp::*` & `mnp::*_get`)

### Output Manipulators

| Manipulator | Description |
| :--- | :--- |
| `mnp::yyjson_out(target, write_options{})` | Full control via `write_options` (`version`, `indent_spaces`, `leading_spaces`, `flags`). |
| `mnp::yyjson_pretty(target, indent=4, leading_spaces=0, newline_at_end=false)` | Pretty-print with configurable indentation, leading prefix spaces on every line, and optional trailing newline. |
| `mnp::yyjson_tabs(target, leading_spaces=0, newline_at_end=false)` | Pretty-print using `\t` indentation. |
| `mnp::yyjson_minify(target, leading_spaces=0, newline_at_end=false)` | Compact minified JSON with optional leading spaces / trailing newline. |
| `mnp::yyjson_ndjson(target)` | Minified JSON followed by `\n` (`spec::ndjson`). |
| `mnp::yyjson_ver(target, spec, extra_flags={})` | Dialect-controlled output (e.g., `spec::json5` permits `Inf`/`NaN`). |
| `mnp::yyjson_direct(cpp_value, write_options{})` | Zero-DOM direct encoding of C++ values/containers. |

Key `write_flag` bits: `pretty`, `pretty_two_spaces`, `pretty_tabs`, `newline_at_end`, `crlf_newline`, `trailing_commas`, `escape_unicode`, `escape_slashes`, `allow_inf_and_nan`, `inf_and_nan_as_null`, `allow_invalid_unicode`, `lowercase_hex`, `fp_to_float`, `write_fp_to_fixed(prec)`.

### Input (`scan` / `pscan` / `rscan` / `parse_by_scan`) Manipulators

| Manipulator | Description |
| :--- | :--- |
| `mnp::yyjson_get(doc, read_options{})` | Stream-composable JSON scan (sets `stop_when_done`). |
| `mnp::yyjson_exact_get(doc, read_options{})` | Strict full-input scan rejecting trailing non-whitespace tokens. |
| `mnp::yyjson_borrow_get(doc, read_options{})` | Zero-copy string-borrowing scan for contiguous views (`rscan`, `parse_by_scan`, `mmap`). |
| `mnp::jsonc_get(doc)` | Scan JSONC (ignores `//` & `/* */` comments, allows trailing commas & BOM). |
| `mnp::json5_get(doc)` | Scan full JSON5. |
| `mnp::ndjson_get(doc)` | Scan one NDJSON line/record. |
| `mnp::yyjson_lazy_get(doc, lazy_depth=1, borrow=false)` | Deferred subtree scan. |

---

## 6. S / P / R Combinatorial I/O & Output Strategy Guide

`fast_io::yyjson` integrates natively into all three `fast_io` I/O models:

- **S (Stream — `io::print`, `io::println`, `io::scan`)**: Growable sequential streams (`obuf_file`, `native_file`, `c_file_unlocked`, `filebuf_file`, pipes, sockets, strings).
  - *Scanner*: Automatically selects a 100%-accelerated zero-FSM contiguous parser (`scan_contiguous_define` / `scan_contiguous_padding_define`) on complete contiguous views (`parse_by_scan`, `ibuffer_view`, `native_file_loader`), and seamlessly falls back to a resumable pushdown state machine (`scan_context_define`) across arbitrary 1-byte or N-byte stream partition boundaries (`ibuf_file`, pipes, sockets).
  - *Printer*: Uses `print_put_area_preferred` + `print_define`:
    - Direct zero-`malloc` put-area emit into `obuf_file` (`<= 128 KiB`);
    - 1-pass zero-prewalk put-area streaming for `basic_val` subtrees;
    - `<= 16 KiB` stack buffer -> `<= 16 MiB` L3/TLB-warm per-thread reusable scratch (`0` minor page faults) -> `> 16 MiB` bounded `2 MiB` streaming window.
- **P (Positioned — `io::pprint`, `io::pscan`)**: Offset-addressed OS files using single-argument anchors (`mnp::beg(off)`, `mnp::dev_cur(off)`, `mnp::task_cur(off)`, `mnp::end(off)`, `fpos`) and mid-call segmented I/O without mutating the OS file offset.
- **R (Region — `io::rprint`, `io::rscan`)**: Fixed-extent, non-growing address spaces `[0, region_size)` (`basic_oregion_view`, `basic_iregion_view`, `padded_iregion_view`, `native_file_loader`, `native_region_file_writer`).
  - **Does `rprint` need the exact length or `max_bound` upfront?** A Region cannot grow, so `region_size >= exact_json_bytes` is required. However, even when `exact_bytes <= region_size < max_bound` (a **tight region**), `yyjson` uses its zero-`malloc` SSA streaming writer (`write_imut_val_to_tight_buffer_fast`) to emit 99.99% in-place and finish the final `< 192` bytes through a `2 KiB` stack stage with **zero heap allocation and zero overstore**.

### Practical Output Selection Matrix (Where to Write & Which API to Use)

| Priority / Scenario | Recommended Target & API | Why |
| :--- | :--- | :--- |
| **Multi-core large JSON / NDJSON to file (`>= 512 KiB`)** | `io::print(mnp::parallel(pool, obf), doc)` or `io::pprint(mnp::parallel(pool, nf), mnp::beg(off), doc)` | 32-slice parallel serialize + **zero-compaction 1-shot `writev`/`pwritev`** (`12–15.4 GB/s` ext4, `51.7 GB/s` `/dev/null`). |
| **Default single-threaded file output (many small docs, logs, NDJSON, or mixed text+JSON)** | `fast_io::obuf_file` + `io::print` / `io::println` | Persistent `128 KiB` user-space put-area coalesces small writes with zero `malloc` (`5.63 GB/s` on 6 KB batches vs `1.02 GB/s` unbuffered `native_file`). |
| **Single large write to an open OS file / concurrent offset writes (`pwrite`)** | `fast_io::native_file` + `io::print` / `io::pprint` | `native_file` has no persistent user-space buffer (direct syscall to OS page cache); matches `obuf_file` (`7.2–8.85 GB/s` ext4) on single large writes and avoids flush bookkeeping. |
| **One-shot whole-file save (`open + write + close`) with error atomicity** | `yyjson::write_file(...)` / `yyjson::parallel_write_file(pool, ...)` | **Serializes before `open()`**: errors (e.g., `NaN`/`Inf`) never create or truncate the file on disk; beats `MAP_SHARED` `native_region_file_writer` by avoiding `ext4_page_mkwrite` page faults. |
| **Giant JSON (`> 32 MiB` / multi-GB) with capped RAM** | `io::print(obuf_file, doc)` or `yyjson::write_file(...)` | Automatically engages the **`2 MiB` bounded rolling window** regardless of output size. |
| **Subtree export (`basic_val`) to file** | `io::print(obuf_file, doc["sub"])` | Dedicated 1-pass streaming writer skips the `O(N)` bound pre-walk (`4.13 GB/s` ext4). |
| **Pre-allocated memory, network TX buffer, shared memory, or fixed protocol slot** | `io::rprint(oreg, mnp::beg(0), doc)` (or `mnp::parallel(pool, oreg)`) | Zero-`malloc` in-place encoding even on tight buffers (`exact_bytes <= cap < max_bound`), up to `31.8 GB/s` multi-threaded. |
| **Legacy `FILE*` interop (single-threaded)** | `fast_io::c_io_observer_unlocked{fp}` / `c_file_unlocked` + `io::print` | `7.25–8.81 GB/s` ext4 (`~2x` faster than upstream C `yyjson_write_fp`). |

> **Note on `native_file` vs `obuf_file`**: `native_file` is a lightweight OS handle wrapper with **no persistent user-space buffer** (each `print` issues a syscall straight into the OS page cache). Use `obuf_file` whenever emitting multiple small JSON records or mixing prefixes/newlines; use `native_file` for single large writes, concurrent `io::pprint` offset writes, or immediate visibility to other processes without flushing.

### S / P / R Examples

```cpp
// --- S (Stream): print & resumable scan across arbitrary stream buffers ---
{
    fast_io::obuf_file obf{"stream.ndjson"};
    fast_io::io::print(obf, mnp::yyjson_ndjson(doc1), mnp::yyjson_ndjson(doc2));
}
{
    fast_io::ibuf_file ibf{"stream.ndjson"};
    yj::doc r1{}, r2{};
    fast_io::io::scan(ibf, mnp::ndjson_get(r1), mnp::ndjson_get(r2));
}

// --- P (Positioned): single-argument anchors & mid-call segmented offsets ---
{
    fast_io::native_file nf{"pack.bin", fast_io::open_mode::out | fast_io::open_mode::in | fast_io::open_mode::creat | fast_io::open_mode::trunc};
    auto end1 = fast_io::io::pprint(nf, mnp::beg(64), doc1, mnp::task_cur(16), doc2);

    yj::doc s1{}, s2{};
    auto scanned = fast_io::io::pscan(nf, mnp::beg(64), s1, mnp::task_cur(16), s2);
    (void)end1;
    (void)scanned;
}

// --- R (Region): zero-malloc tight buffer encode & zero-copy padded decode ---
{
    std::string buf(exact_or_larger_cap, '\0');
    fast_io::basic_oregion_view<char> oreg{buf.data(), buf.size()};
    std::size_t written = fast_io::io::rprint(oreg, mnp::beg(0), mnp::yyjson_pretty(doc1));

    fast_io::basic_iregion_view<char> ireg{buf.data(), written};
    yj::doc parsed{};
    (void)fast_io::io::rscan(ireg, mnp::beg(0), mnp::yyjson_borrow_get(parsed));
}
```

---

## 7. Hosted File APIs (`at`, `drt`, `io_temp`, `io_dup`, `open_mode`, `perms`)

`read_file`, `parallel_read_file`, `write_file`, and `parallel_write_file` mirror **`fast_io::native_file`** and **`fast_io::native_file_loader`** construction patterns identically across POSIX, Linux, macOS, BSD, WASI, Win32, and Windows NT.

### Complete Overload Family

| Construction Style | `write_file` / `parallel_write_file(pool, ...)` | `read_file` / `parallel_read_file(pool, ...)` |
| :--- | :--- | :--- |
| **Path** (`constructible_to_os_c_str`) | `write_file(path, target, [opts], [om], [pm])` | `read_file<Cfg>(path, [opts], [om], [pm])` |
| **Directory-relative `at(...)`** (`at(dir)` / `at_fdcwd()`) | `write_file(ent, path, target, [opts], [om], [pm])` | `read_file<Cfg>(ent, path, [opts], [om], [pm])` |
| **Directory entry `drt(...)`** (`native_fs_dirent`) | `write_file(drt(entry), target, [opts], [om], [pm])` | `read_file<Cfg>(drt(entry), [opts], [om], [pm])` |
| **Open file `at(nf)`** (`native_at_entry`) | `write_file(at(nf), target, [opts])` *(non-owning)* | `read_file<Cfg>(at(nf), [opts])` *(mmap open fd)* |
| **Non-owning handle** (`native_io_observer` / lvalue `native_file`) | `write_file(obs, target, [opts])` *(does not close)* | *(use `read_file(at(obs))`)* |
| **Owned handle** (`native_file &&` / `file_factory_type &&`) | `write_file(std::move(nf), target, [opts])` *(writes & closes)* | — |
| **Duplicated handle** (`fast_io::io_dup`) | `write_file(fast_io::io_dup, obs, target, [opts])` *(dups, writes, closes dup)* | — |
| **Anonymous temp file** (`fast_io::io_temp`) | `write_file(fast_io::io_temp, target, [opts]) -> native_file` *(rewound to 0)* | *(pair with `read_file(at(tmp))`)* |
| **Windows NT kernel namespace** (`fast_io::io_kernel`) | `write_file(io_kernel, [ent], path, target, [opts], [om], [pm])` | `read_file<Cfg>(io_kernel, [ent], path, [opts], [om], [pm])` |

- Default modes: `default_write_file_open_mode = fast_io::open_mode::out` (create/truncate; follows `fast_io`'s `O_NOFOLLOW` symlink-safe default), `default_read_file_open_mode = fast_io::open_mode::in`, `default_file_perms = fast_io::perms{436}` (`0664`).
- `write_file` and `parallel_write_file` accept any writable target: `basic_doc`, `basic_val`, `basic_ndjson_batch`, `basic_mut_doc`, or `basic_mut_val` (including `char8_t`/`char16_t`/`char32_t`/`wchar_t` configs via `write_all_bytes`).
- **Serialize-Before-Open Guarantee**: For `<= 32 MiB` outputs (and all `parallel_write_file` paths), serialization completes before the OS file is opened. If serialization fails (e.g., `NaN`/`Inf` under strict RFC 8259), no new file is created and any existing file is left untouched.

### Examples of All `at` & `native_file` Patterns

```cpp
#include <fast_io.h>
#include <fast_io_device.h>
#include <fast_io_driver/yyjson.h>

namespace yj = fast_io::yyjson;

void file_api_examples(yj::doc const &d, fast_io::parallel::work_stealing_pool &pool)
{
    // 1. Directory-relative `at(dir)` & `at_fdcwd()` (safe against CWD races / TOCTOU)
    fast_io::dir_file dir{"data"};
    yj::write_file(fast_io::at(dir), "report.json", d, {.flags = yj::write_flag::pretty});
    auto back = yj::read_file(fast_io::at(dir), "report.json");
    (void)yj::write_file(fast_io::at_fdcwd(), "local.json", back);

    // 2. Custom `open_mode` & POSIX `perms` (shorthand without spelling `write_options{}`)
    //    a) Atomic exclusive creation (fails if file already exists)
    yj::write_file(fast_io::at(dir), "once.json", d,
                   fast_io::open_mode::out | fast_io::open_mode::creat | fast_io::open_mode::excl);

    //    b) Append NDJSON records without truncating
    yj::write_file(fast_io::at(dir), "events.ndjson", d,
                   yj::write_options{.flags = yj::write_flag::newline_at_end},
                   fast_io::open_mode::app);

    //    c) Restricted 0600 permissions for sensitive secrets
    yj::write_file(fast_io::at(dir), "secret.json", d,
                   fast_io::open_mode::out, static_cast<fast_io::perms>(0600));

    // 3. Directory traversal with `drt(entry)` (zero path string concatenation!)
    for (auto const &ent : fast_io::current(fast_io::at(dir)))
    {
        auto name = fast_io::native_filename(ent);
        if (std::string_view{name.data(), name.size()}.ends_with(".json"))
        {
            auto cur = yj::read_file(fast_io::drt(ent));
            yj::write_file(fast_io::drt(ent), cur, {.flags = yj::write_flag::pretty});
        }
    }

    // 4. Anonymous OS temporary file (`io_temp`) -> returns rewound `native_file`
    fast_io::native_file tmp = yj::write_file(fast_io::io_temp, d);
    auto from_tmp = yj::read_file(fast_io::at(tmp)); // zero-copy mmap on the open fd!

    // 5. Duplicated handle (`io_dup`), moved `native_file &&`, & non-owning observer
    fast_io::native_file nf{fast_io::at(dir), "shared.json",
                            fast_io::open_mode::out | fast_io::open_mode::in | fast_io::open_mode::creat | fast_io::open_mode::trunc};
    yj::write_file(fast_io::io_dup, nf, d); // writes via dup'd fd and closes only the dup
    yj::write_file(nf, d);                  // non-owning observer write (nf stays open)
    yj::write_file(fast_io::at(nf), d);     // equivalent via native_at_entry
    yj::write_file(std::move(nf), d);       // takes ownership, writes, and closes

    // 6. Parallel multi-threaded file I/O (1-shot writev + zero-copy mmap parallel parse)
    yj::parallel_write_file(pool, fast_io::at(dir), "big.json", d, {.flags = yj::write_flag::pretty});
    auto big_back = yj::parallel_read_file(pool, fast_io::at(dir), "big.json");
}
```

---

## 8. Multi-Threaded (`mnp::parallel`), Async, & NDJSON Batch Pipelines

### Single-Document & NDJSON Parallel Parsing / Serialization

```cpp
// Tip: On hybrid P+E CPUs (e.g., 8P+16E), sizing the pool to the P-core count (e.g., 8)
// delivers the highest and most predictable real-file write throughput.
fast_io::parallel::work_stealing_pool pool{8u};

// 1. Parallel parse of large single documents or top-level arrays
fast_io::native_file_loader loader{"large.json"};
auto doc = yj::parallel_read(pool, loader);           // or yj::parallel_read_file(pool, "large.json")
auto arr = yj::parallel_parse_top_array(pool, loader);

// 2. Parallel parse & serialize of NDJSON batches (flat shared arena)
fast_io::native_file_loader nd_loader{"events.ndjson"};
yj::ndjson_batch batch = yj::parallel_parse_ndjson_batch(pool, nd_loader);

// 3. Zero-compaction parallel output across all three S / P / R models:
{
    // S: prepends any buffered obuf_file bytes into iov[0] and flushes all worker slices in 1 writev
    fast_io::obuf_file obf{"out.json"};
    fast_io::io::print(mnp::parallel(pool, obf), mnp::yyjson_pretty(doc));

    // P: flushes all worker slices at offset 0 in 1 pwritev
    fast_io::native_file nf{"out_pos.json", fast_io::open_mode::out};
    (void)fast_io::io::pprint(mnp::parallel(pool, nf), mnp::beg(0), mnp::yyjson_pretty(doc));

    // R: parallel direct emit into a contiguous output region (supports tight exact capacity)
    std::string reg_buf(exact_cap, '\0');
    fast_io::basic_oregion_view<char> oreg{reg_buf.data(), reg_buf.size()};
    (void)fast_io::io::rprint(mnp::parallel(pool, oreg), mnp::beg(0), mnp::yyjson_pretty(doc));

    // Whole-file NDJSON batch parallel write
    (void)yj::parallel_write_file(pool, "out_batch.ndjson", batch);
}
```

### Async (`mnp::async`) & Transactional (`mnp::tx`) Composition

Because `yyjson` integrates via `fast_io`'s standard formatting/scanning CPOs, it composes orthogonally with `fast_io`'s async schedulers (`mnp::async`) and transactional endpoints (`mnp::tx::atomic_record`):

```cpp
// Transactional atomic record emission
fast_io::io::print(mnp::tx::atomic_record(tx_sink), mnp::yyjson_ndjson(doc));
```

---

## 9. Error Handling (`-fherbceptions`, C++ Exceptions, `-fno-exceptions`)

`fast_io::yyjson` follows `fast_io`'s unified deterministic error priority:

1. **`__HERBCEPTIONS__` (`Clang 24 -fherbceptions`, prioritized even if `-fexceptions` is also enabled)**:
   - Throwing APIs are annotated `FAST_IO_HERBCEPTIONS_THROWS` and propagate deterministic `std::error` carrying `yyjson::errc` (`e.is_code_of<yyjson::errc>()`, `std::herbception_cast<yyjson::errc>(e)`).

   ```cpp
   try
   {
       auto d = yj::read("{invalid}");
   }
   catch throws(std::error e)
   {
       if (e == yj::errc::json_structure)
       {
           // handle deterministically with zero unwind tables
       }
   }
   ```

2. **Standard C++ Exceptions (`__cpp_exceptions` without `__HERBCEPTIONS__`)**:
   - Throws `fast_io::error{yj::yyjson_domain, static_cast<std::uintptr_t>(ec)}`.
3. **`-fno-exceptions` (without `-fherbceptions`)**:
   - Use non-throwing `yj::try_read(...)` (with optional `yj::read_error_info` giving exact byte offset & code), `val.find(...)`, `doc.at_pointer(...)`, and `md.try_apply_patch(...)`. Unhandled throwing overloads call `fast_io::fast_terminate()`.

---

## 10. Compile-Time (`constexpr`) & Freestanding Usage

- **`constexpr` Evaluation**: Core DOM parsing (`read`, `try_read`), querying (`operator[]`, `at_pointer`, `get<T>`), mutation (`mut_doc`, `apply_patch`), and serialization (`write_to_string`, `write_to_buffer`, `io::rprint`) are `constexpr`-capable in C++20/23/26.
- **Freestanding / Custom Allocators**: Supply a `fast_io::custom_global_allocator` (or pass an allocator directly as the 6th template parameter of `basic_config`) and `#include <fast_io_driver/yyjson.h>` with `-ffreestanding -fno-exceptions -fno-rtti` — zero OS or libc++ runtime dependencies are required for core JSON processing.

---

## 11. Benchmarks — `aarch64-apple-darwin` (Apple Series M4)

### 11.1 Experimental Setup, Baselines, & Measurement Protocol

| Parameter | Specification |
| :--- | :--- |
| **SoC & Architecture** | **Apple M4** (`aarch64-apple-darwin`, ARMv9.2-A, 128-bit NEON / ASIMD, 128 B cache line, 16 KiB OS page) |
| **Hybrid Core Topology** | **10 physical cores** = **4 Performance (P) cores** (8-wide decode/retire OOO, ~4.4 GHz, 192 KiB L1I + 128 KiB L1D, **16 MiB shared L2**) + **6 Efficiency (E) cores** (4-wide OOO, 128 KiB L1I + 64 KiB L1D, **4 MiB shared L2**) |
| **Memory & Storage** | 16 GiB LPDDR5X unified memory (~120 GB/s peak bandwidth), macOS Darwin XNU APFS NVMe SSD |
| **Compiler & Flags** | Apple Clang `21.0.0` (`clang-2100.4.1.1`), `-O3 -DNDEBUG -std=c++20 -mcpu=apple-m4` (identical flags across all C and C++ targets) |
| **Compared Engines** | 1. **`fast_io::yyjson`** (`<fast_io_driver/yyjson.h>`, header-only C++20 native vector builtins, zero `<arm_neon.h>`)<br>2. **Upstream C `yyjson` (trunk)** (`ibireme/yyjson` commit `be9bd74bb3`, compiled with `-O3 -DNDEBUG -mcpu=apple-m4`)<br>3. **Upstream C++ `simdjson` (trunk)** (`simdjson/simdjson` commit `3895ad6ffd`, `arm64` NEON kernel; isolated 1T TU without `SIMDJSON_THREADS_ENABLED` + 2T pipelined TU with `-DSIMDJSON_THREADS_ENABLED=1`) |
| **Timing & PMU Protocol** | `QOS_CLASS_USER_INTERACTIVE` P-core scheduling; **2 warmup + 11 interleaved forward/reverse timed rounds** (`clock_gettime_nsec_np(CLOCK_UPTIME_RAW)`, `1.87%` median CV across 258 in-memory series); hardware PMU cycles, retired instructions, and IPC collected via XNU `proc_pid_rusage(RUSAGE_INFO_V6)` (`ri_cycles`, `ri_instructions`); **1 GB/s = 10⁹ bytes/s** (input bytes/s for parsing & queries; exact serialized output bytes/s for writing). |

---

### 11.2 Single-Threaded DOM Parsing & Serialization (7 Standard Corpora)

![Apple M4 Single-Threaded DOM Parsing and Serialization](./benchmarks/fig1_dom_parse_serialize_m4.svg)

#### Table 11.1 — Single-Threaded DOM Parsing Throughput (`GB/s`, Median of 11 Interleaved Rounds, 1T P-Core)

`fast_io::yyjson` achieves a **7 / 7 clean sweep** across every single-document corpus against both upstream C `yyjson` (trunk) and `simdjson` (trunk), reaching **9.998 GB/s** on `gsoc-2018.json` and **7.350 GB/s** on `citm_catalog.json`:

| Corpus (Size) | `fast_io` (`reuse+borrow`) | `fast_io` (`reuse+insitu`) | `fast_io` (`reuse`) | `fast_io` (`fresh`) | `yyjson` trunk (`pool`) | `yyjson` trunk (`pool+insitu`) | `yyjson` trunk (`fresh`) | `simdjson` DOM (`reuse`) | `fast_io` Speedup vs `yyjson` (`pool`) / `simdjson` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `twitter.json` (0.63 MB) | **5.167** | 5.092 | 4.934 | 4.913 | 4.754 | 5.017 | 4.745 | 5.134 | **1.09×** / **1.01×** |
| `twitterescaped.json` (0.56 MB) | **4.274** | 4.221 | 4.088 | 4.117 | 3.583 | 3.716 | 3.590 | 3.552 | **1.19×** / **1.20×** |
| `canada.json` (2.25 MB) | **2.605** | 2.596 | 2.553 | 2.560 | 1.976 | 2.036 | 1.979 | 1.812 | **1.32×** / **1.44×** |
| `citm_catalog.json` (1.73 MB) | 7.174 | 7.329 | **7.350** | 7.272 | 4.984 | 5.311 | 4.993 | 5.616 | **1.47×** / **1.31×** |
| `gsoc-2018.json` (3.33 MB) | **9.998** | 9.828 | 9.639 | 9.754 | 4.958 | 5.282 | 4.867 | 6.580 | **2.02×** / **1.52×** |
| `marine_ik.json` (2.98 MB) | **2.332** | 2.326 | 2.324 | 2.316 | 2.001 | 2.061 | 1.682 | 1.798 | **1.17×** / **1.30×** |
| `semanticscholar` (8.59 MB) | **4.729** | 4.658 | 4.589 | 4.635 | 3.282 | 3.476 | 3.194 | 3.772 | **1.44×** / **1.25×** |
| **7-Corpus GeoMean** | **4.628** | **4.599** | **4.526** | **4.535** | 3.419 | 3.586 | 3.315 | 3.628 | **+35.4%** (`1.35×`) / **+27.6%** (`1.28×`) |

#### Table 11.2 — Single-Threaded DOM Serialization Throughput (`GB/s` Output, Minified & 4-Space Pretty-Printed)

`fast_io::yyjson` leads on **7 / 7 corpora** in both minified and pretty-printed serialization (`simdjson` provides no built-in pretty printer):

| Corpus | Minify: `fast_io` (`write_to_string`) | Minify: `fast_io` (`rprint`) | Minify: `yyjson` (`pool`) | Minify: `simdjson` (`to_string`) | Pretty (4-sp): `fast_io` (`string`) | Pretty (4-sp): `fast_io` (`rprint`) | Pretty (4-sp): `yyjson` (`pool`) | `fast_io` Speedup (Minify vs `yy`/`sj` · Pretty vs `yy`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `twitter.json` | **7.566** | 6.813 | 6.789 | 2.633 | **10.363** | 9.880 | 7.263 | **1.11×** / **2.87×** · **1.43×** |
| `twitterescaped.json` | **5.519** | 5.146 | 4.945 | 2.587 | **7.973** | 7.748 | 5.797 | **1.12×** / **2.13×** · **1.38×** |
| `canada.json` | 2.370 | **2.389** | 1.710 | 1.260 | 7.739 | **8.321** | 5.402 | **1.40×** / **1.90×** · **1.54×** |
| `citm_catalog.json` | **5.347** | 4.890 | 4.535 | 1.237 | **14.289** | 13.138 | 9.565 | **1.18×** / **4.32×** · **1.49×** |
| `gsoc-2018.json` | **10.613** | 10.242 | 6.203 | 6.323 | **10.794** | 10.619 | 6.375 | **1.71×** / **1.68×** · **1.69×** |
| `marine_ik.json` | 1.564 | **1.580** | 1.413 | 0.807 | 8.738 | **9.073** | 6.368 | **1.12×** / **1.96×** · **1.42×** |
| `semanticscholar` | **12.980** | 11.461 | 7.162 | 2.994 | **14.110** | 13.319 | 8.346 | **1.81×** / **4.34×** · **1.69×** |
| **7-Corpus GeoMean** | **5.278** | **4.980** | 3.999 | 2.069 | **10.283** | **10.102** | 6.890 | **1.32×** / **2.55×** · **1.49×** |

---

### 11.3 NDJSON (JSON Lines) Throughput & Hybrid `4P + 6E` Multi-Core Scaling

![Apple M4 NDJSON Throughput and Hybrid 4P+6E Scaling](./benchmarks/fig2_ndjson_throughput_scaling_m4.svg)

#### Table 11.3 — Single-Threaded NDJSON Parse & Serialize (`GB/s`) vs `yyjson` Trunk & `simdjson` (`1T` / `2T` Pipelined)

Note the architectural distinction: `fast_io::yyjson` materializes a **random-access, simultaneously live multi-record DOM batch** (`ndjson_batch`, where all `N` parsed records remain queryable, mutable, and parallel-serializable at once), whereas `simdjson::parse_many` / `iterate_many` reuses a **single rolling 1-document tape buffer** whose previous document is invalidated on `++it` (and caps parallelism at a 2-thread Stage-1 / Stage-2 pipeline):

| NDJSON Corpus (Size, Records) | `fast_io` Batch (`1T borrow`) | `fast_io` `io::scan` (`1T`) | `yyjson` (`1T pool`) | `yyjson` (`1T insitu`) | `simdjson` `parse_many` (`1T` / `2T pipe`) | Serialize: `fast_io` (`1T rprint`) | Serialize: `yyjson` (`1T pool`) | Serialize: `simdjson` (`1T to_string`) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `amazon_cellphones` (0.28 MB, 793L) | **4.511** | 3.863 | 3.145 | 3.668 | 4.665 / 4.670 | 6.411 | **6.465** | 2.017 |
| `semanticscholar` (8.59 MB, 5,000L) | **4.564** | 4.402 | 3.113 | 3.398 | 7.181 / 6.004 | **10.109** | 5.258 | 2.629 |
| `semanticscholar_4x` (34.35 MB, 20,000L) | **4.618** | 4.482 | 3.143 | 3.397 | 5.896 / 5.794 | **10.452** | 4.630 | 2.628 |
| `twitter_statuses` (33.13 MB, 7,100L) | **4.603** | 4.269 | 3.828 | 4.104 | 7.231 / 6.972 | **6.585** | 5.138 | 2.434 |

#### Table 11.4 — Multi-Core NDJSON Scaling Across Apple M4's Hybrid `4P + 6E` Topology (`1T` → `10T`, `GB/s`)

With `fast_io::parallel::work_stealing_pool`, `parallel_parse_ndjson_batch` scales nearly linearly across the 4 Performance cores (`3.69×` at `4T`) and continues harvesting all 6 Efficiency cores cleanly without straggler collapse — reaching **26.19 GB/s** (`7.71×` faster than `yyjson` trunk `insitu` and `4.44×` faster than `simdjson::parse_many`):

| Workload & Corpus | `1T` (1P) | `2T` (2P) | `4T` (4P) | `6T` (4P+2E) | `8T` (4P+4E) | `10T` (4P+6E) | Peak Speedup vs `1T` / vs `simdjson` |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `semanticscholar_4x.ndjson` — Parse (`borrow`) | 4.740 | 9.216 | 17.497 | 21.582 | 24.441 | **26.190** | **5.53×** vs 1T / **4.44×** vs `simdjson` |
| `semanticscholar_4x.ndjson` — Parse (`copy`) | 4.337 | 8.273 | 14.605 | 16.605 | 18.375 | **19.405** | **4.47×** vs 1T / **3.29×** vs `simdjson` |
| `semanticscholar_4x.ndjson` — Serialize (`parallel_rprint`) | 10.480 | 16.536 | 17.754 | 18.935 | 19.601 | **19.790** | **4.27×** vs `yyjson` / **7.53×** vs `simdjson` |
| `twitter_statuses.ndjson` — Parse (`borrow`) | 4.552 | 8.728 | 16.255 | 19.834 | 23.091 | **24.284** | **5.33×** vs 1T / **3.36×** vs `simdjson` |
| `twitter_statuses.ndjson` — Parse (`copy`) | 4.152 | 7.957 | 13.841 | 15.644 | 16.941 | **18.233** | **4.39×** vs 1T / **2.52×** vs `simdjson` |
| `twitter_statuses.ndjson` — Serialize (`parallel_rprint`) | 6.375 | 10.915 | 15.890 | 17.253 | **17.304** | 16.952 | **3.37×** vs `yyjson` / **7.11×** vs `simdjson` |

---

### 11.4 Single-Document Parallelism & End-to-End macOS APFS / `/dev/null` File I/O

![Apple M4 Single-Document Parallelism and Hosted File I/O](./benchmarks/fig3_doc_scaling_fileio_m4.svg)

#### Table 11.5 — Large Single-Document (`semanticscholar_4x.json`, 34.37 MB) Parallel Scaling & Hosted File I/O (`GB/s`)

Neither upstream C `yyjson` nor `simdjson` supports multi-threaded parsing or serialization of a single JSON document. `fast_io::yyjson::parallel_read` partitions a single RFC 8259 container via 64-byte NEON structural bracket/quote/escape summarization and merges into one contiguous flat `doc`:

| Benchmark Category & Workload | `1T` | `2T` | `4T` (4P) | `8T` (4P+4E) | `10T` (4P+6E) | `yyjson` Trunk (`1T`) | `simdjson` (`1T`) | Peak `fast_io` Advantage |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **In-Memory `parallel_read` (`borrow`, 34.4 MB)** | 3.426 | 6.509 | 11.215 | 15.109 | **15.776** | 3.136 | 3.656 | **5.03×** vs `yyjson` / **4.31×** vs `simdjson` |
| **In-Memory `parallel_rprint` (Minify, 34.4 MB)** | 11.466 | 11.638 | **13.200** | 12.063 | 11.439 | 7.159 | 2.908 | **1.84×** vs `yyjson` / **4.54×** vs `simdjson` |
| **In-Memory `parallel_rprint` (Pretty, 47.1 MB out)** | 13.228 | 13.060 | **14.620** | 13.582 | 13.255 | 8.253 | N/A | **1.77×** vs `yyjson` |
| **APFS `read_file` / `parallel_read_file` (8.59 MB)** | 4.139 | — | 9.063 | 11.106 | **11.916** | 3.115 | 3.313 | **3.83×** vs `yyjson` / **3.60×** vs `simdjson` |
| **APFS `read_file` / `parallel_read_file` (34.4 MB)** | 3.924 | — | 8.628 | 10.460 | **11.461** | 2.775 | 2.973 | **4.13×** vs `yyjson` / **3.86×** vs `simdjson` |
| **APFS File Write (`obuf_file` / `write_file`, 8.59 MB)** | **1.383** / 1.253 | — | 1.212 | 0.940 | — | 0.932 | 0.919 | **1.48×** vs `yyjson` / **1.50×** vs `simdjson` |
| **Zero-Compaction `/dev/null` (`native_file` / `writev`, 34.4 MB)** | 13.563 | — | **16.548** | 15.760 | 14.605 | 7.402 | N/A | **2.24×** vs `yyjson_write_fp` |

> **Hybrid P+E Guidance on Apple Silicon**: Read-dominated and compute-dense tasks (`parallel_read`, `parallel_read_file`, `parallel_parse_ndjson_batch`) scale monotonically all the way to **`10T` (`4P + 6E`)** via dynamic work-stealing. Conversely, pure memory-bandwidth-saturated single-document serialization (`parallel_rprint` and `parallel writev`) reaches peak efficiency on the **`4P` pool (`4T`)** (`13.20–16.55 GB/s`), avoiding E-core barrier stragglers and unified memory controller contention; on real APFS single-file writes, XNU's per-inode VFS write lock makes `1T` `fast_io::obuf_file` (`1.383 GB/s`) optimal.

---

### 11.5 Hardware PMU Microarchitecture, Selective On-Demand Queries, & Engineering Analysis

![Apple M4 Hardware PMU Microarchitecture, Selective Extraction, and Speedup Summary](./benchmarks/fig4_ondemand_pmu_summary_m4.svg)

#### Table 11.6 — Apple M4 Hardware PMU Counters (`proc_pid_rusage(RUSAGE_INFO_V6)`, 1T P-Core)

Direct hardware PMU telemetry explains *why* `fast_io::yyjson` outperforms both `yyjson` trunk and `simdjson` on Apple M4: `fast_io::yyjson` retires **24.8% fewer instructions/byte than `yyjson`** and **20.3% fewer instructions/byte than `simdjson`** while simultaneously sustaining **6.51 average IPC** (peaking at **7.57–7.58 IPC** out of Apple M4's 8-wide retirement ceiling!):

| Corpus | `fast_io::yyjson (borrow)` (`GB/s` · `Cyc/B` · `Ins/B` · `IPC`) | `yyjson trunk (pool)` (`GB/s` · `Cyc/B` · `Ins/B` · `IPC`) | `simdjson DOM (reuse)` (`GB/s` · `Cyc/B` · `Ins/B` · `IPC`) | Minify Serialize PMU: `fast_io (rprint)` vs `yyjson` vs `simdjson` (`Cyc/B` · `IPC`) |
| :--- | :---: | :---: | :---: | :---: |
| `twitter.json` | `5.353` · `0.822` · **5.117** · `6.22` | `5.125` · `0.856` · `5.585` · `6.53` | `5.413` · **0.800** · `5.599` · **7.00** | `0.619` (`5.07`) vs **0.598** (`6.30`) vs `1.577` (`4.35`) |
| `twitterescaped.json` | **4.463** · **0.951** · **7.204** · **7.57** | `3.712` · `1.139` · `8.242` · `7.24` | `3.582` · `1.169` · `8.190` · `7.00` | **0.813** (`5.60`) vs `0.824` (`6.47`) vs `1.560` (`4.40`) |
| `canada.json` | **2.698** · **1.592** · **10.563** · `6.63` | `2.051` · `2.065` · `14.578` · **7.06** | `1.889` · `2.264` · `15.264` · `6.74` | **1.742** (**7.42**) vs `2.437` (`5.65`) vs `3.327` (`4.06`) |
| `citm_catalog.json` | **6.738** · **0.567** · **4.220** · **7.45** | `5.112` · `0.846` · `5.717` · `6.76` | `5.803` · `0.744` · `5.139` · `6.91` | **0.829** (`6.78`) vs `0.906` (`7.95`) vs `3.382` (`3.75`) |
| `gsoc-2018.json` | **10.660** · **0.399** · **2.499** · **6.27** | `5.228` · `0.839` · `4.641` · `5.53` | `6.800` · `0.637` · `3.450` · `5.42` | **0.412** (**5.51**) vs `0.666` (`5.13`) vs `0.655` (`4.84`) |
| `marine_ik.json` | **2.437** · **1.795** · **10.642** · `5.93` | `2.052` · `2.049` · `13.058` · **6.37** | `1.855` · `2.307` · `14.647` · `6.35` | **2.585** (**7.08**) vs `2.890` (`5.94`) vs `5.115` (`4.71`) |
| `semanticscholar` | **5.122** · **0.847** · **4.675** · **5.52** | `3.410` · `1.284` · `6.450` · `5.02` | `4.205` · `1.018` · `5.495` · `5.40` | **0.364** (**4.58**) vs `0.579` (`4.22`) vs `1.428` (`3.85`) |
| **7-Corpus GeoMean / Mean IPC** | **4.789** · **0.886** · **5.736** · **6.51** | `3.563` · `1.208` · `7.626` · `6.36` | `3.792` · `1.130` · `7.196` · `6.40` | **0.834** (**6.01**) vs `1.028` (`5.95`) vs `2.010` (`4.28`) |

#### Table 11.7 — Selective / On-Demand Field Extraction (`GB/s`)

| Selective Query Workload | `fast_io` `ondemand_value` (`1T`) | `fast_io` `lazy_subtree` (`1T`) | `fast_io` Batch+Query (`1T` / `4T` / `10T`) | `simdjson` On-Demand / `iterate_many` (`1T` / `2T`) | `simdjson` DOM / `parse_many` (`1T`) | `yyjson` Trunk (`1T pool`) | `fast_io` Speedup vs `simdjson` On-Demand |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **`twitter.json` (`search_metadata` lookup, skipping 100 tweets)** | **19.147** (`33.0 µs`) | **19.120** (`33.0 µs`) | `5.165` (1T full DOM) | `7.793` (`81.0 µs`) | `5.147` | `4.777` | **2.46×** (`1T` vs `1T`) |
| **`semanticscholar.ndjson` (5,000 papers `year` aggregation)** | — | — | `4.651` / **14.650** / **20.576** | `8.165` / `6.887` | `7.166` | `3.133` | **2.52×** (`10T` vs `1T` OD) |

#### 11.6 Key AArch64 / Apple M4 Microarchitectural Optimizations

1. **Breaking the NEON `fmov` SIMD→GPR Pointer Data-Dependency Wall (3-Tier Hybrid String Scanner)**:
   - On `x86_64`, `_mm_movemask_epi8` (`pmovmskb`) transfers a 16-byte vector mask to a GPR in ~2–3 cycles. On Apple M4, extracting a byte index from NEON (`shrn.8b` + `fmov` + `rbit`/`clz`) crosses the SIMD→GPR cluster boundary (~5–6 cycles extra transfer stall, ~18–19 cycles end-to-end from `ldr q` to the next token's `cur` pointer). In a single-pass parser where token `N+1`'s address depends on token `N`'s string length, pure NEON string scanning serializes token dispatch and collapses IPC from `>6.5` down to `~2.8–3.1`.
   - `fast_io::yyjson` solves this on AArch64 with a **3-tier hybrid scanner** (`try_scan_string_rfc8259_short64` + `try_finish_string_rfc8259_neon_utf8` in `simd.h`):
     - **Tier-1a (`0..15 B` fixed-schema keys & short values)**: A 16-step TAGE-branch-predicted `ascii_plain_str_lut` check computes `cur = str_begin + (idx + 1u)` using **compile-time immediate offsets**, converting a 19-cycle data dependency into 1-cycle speculative control-flow pointer forwarding across 5–6 tokens simultaneously (**IPC 7.45–7.57**).
     - **Tier-1b (`16..31 B` timestamps, URLs, & snowflake IDs)**: Two branchless 64-bit GPR SWAR words (`0` NEON `fmov` stalls and `0` variable-length TAGE mispredictions).
     - **Tier-2 (`>= 32 B` & multi-byte UTF-8)**: A register-pair leaf finisher (`try_finish_string_rfc8259_neon_utf8`) combining 64-bit dual-`seq3` (`6 B/iter`) RFC 3629 UTF-8 validation with 32-byte dual-NEON vector sweeping (**10.66 GB/s** on `gsoc-2018.json`) while keeping 15 UTF-8 mask constants completely out of the hot parser's GPR allocator.
2. **64-Byte Branchless NEON Structural & Escape Folding (`movemask64` + `addp.16b`)**:
   - Pairwise `addp.16b` (`__builtin_neon_vpaddq_v` with bitmasks `0x01, 0x02, ..., 0x80`) packs four 16-byte NEON comparisons into a single 64-bit bitmask via **one `fmov` per 64 bytes**. Combined with branchless `resolve_unescaped_quotes64` and `prefix_xor64`, `skip_balanced_container_rfc8259_simd` sweeps escaped tweets and nested containers at **19.15 GB/s** on 1 core (`2.46×` faster than `simdjson` On-Demand).
3. **4-Byte Constant-Offset Pretty-Indent Folding & BTB Set-Aliasing Elimination**:
   - `PrettyHint` specialization (`read_doc_rfc8259_flat<..., true>`) folds leading 4-space indentation via `0x20202020u` 32-bit checks (`skip_pretty_indent_known64`) into a single shared `indent_check4` exit block and fuses `": "` + `",\n"` delimiter loads, cutting instruction count on `citm_catalog.json` to **4.22 Ins/B** (`0.567 Cyc/B`, **7.35 GB/s**) while shrinking hot loop footprint below Apple M4's 8 KiB BTB set-aliasing boundary.
4. **Eliminating Apple Clang 21 `HotColdSplitting`, `-Oz` `MachineOutliner`, & `preserve_most` Traps on Darwin ARM64**:
   - Removing `[[clang::preserve_most]]` on AArch64 (which saved/restored 208 bytes of `x1..x15`/`q0..q7` on cold calls), hoisting scalar parser state out of aliased `flat_cold_ctx &`, and eliminating `.cold.*` splits inside `read_doc_rfc8259_flat` and `read_multi_chunk_rfc8259_flat` removed 100% of hot-loop stack spills.
