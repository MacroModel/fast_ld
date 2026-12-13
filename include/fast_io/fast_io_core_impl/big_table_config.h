#pragma once

/*
Hierarchical Big-Table Configuration and Shared Lookup Tables
=============================================================

Overview
--------
By default, `fast_io` uses compact L1D-friendly tables (~10 KiB for the `DA`
floating-point core and ~400 B for `jeaiii` integer formatting) so cold and
mixed-workload callers incur minimal `.rodata` and data-cache footprint.

When maximum throughput on dedicated numeric formatting/parsing pipelines is
desired, callers may opt into Big-Table (`BT`) acceleration modes (~100 KiB for
the `DA_BT` suite, ~10x the default ~10 KiB `DA` cache) at three granularities:

  1. Master switch (enable every big table across `ftoa`, `atof`, `itoa`, `atoi`):
	 - `FAST_IO_ENABLE_ALL_BIG_TABLES` (or `FAST_IO_ALL_BIG_TABLES`)
	 WARNING: Enabling all big tables simultaneously instantiates ~140 KiB of
	 lookup tables across floating and integer paths. Although overlapping
	 mathematical and ASCII tables are deduplicated and shared across `ftoa`,
	 `atof`, `itoa`, and `decfloat`, simultaneously exercising every table in
	 one tight loop can exceed a 32-48 KiB L1D cache. Prefer enabling only the
	 category or per-algorithm macro(s) hot in your workload.

  2. Category switches:
	 - `FAST_IO_ENABLE_DA_BT`   (or `FAST_IO_DA_BT`):   all `ftoa` `DA_BT` modes (~100 KiB shared)
	 - `FAST_IO_ENABLE_ATOF_BT` (or `FAST_IO_ATOF_BT`): all `atof` `ATOF_BT` modes (shares `pow10`/`pow5` caches with `DA_BT`)
	 - `FAST_IO_ENABLE_INT_BT`  (or `FAST_IO_INT_BT`):  both `ITOA_BT` and `ATOI_BT` (shares `radix10000` ASCII cache with `DA_BT`)

  3. Per-algorithm switches:
	 - `FAST_IO_ENABLE_DA_BT_F32_SHORTEST`: `binary32` shortest (`DA_BT` pre-aligned cache + radix-10000 + unified 1-shuffle)
	 - `FAST_IO_ENABLE_DA_BT_F64_SHORTEST`: `binary64` shortest (`DA_BT` co-located SIMD/power bundle + `VPMULLW` + 1-shuffle)
	 - `FAST_IO_ENABLE_DA_BT_NARROW_FLT`:   `fp8`, `binary16`, `bfloat16` formatting (`2 KiB` direct `fp8` table + unified 16-bit `DA_BT`)
	 - `FAST_IO_ENABLE_DA_BT_PRECISION`:    fixed/scientific/general precision & 10 rounding modes (`DA_BT` shared `pow10` + `radix10000`)
	 - `FAST_IO_ENABLE_DA_BT_WIDE`:         `binary80`, `binary128`, `ibm128` formatting (step-27 `a[1]==0` `pow5_256` + hot cache)
	 - `FAST_IO_ENABLE_DA_BT_DECFLOAT`:     `decimal32`, `decimal64`, `decimal128` BID/DPD formatting (shared `radix10000` + DPD 4-byte LUT)
	 - `FAST_IO_ENABLE_ATOF_BT_F32`:        `binary32` parsing (contiguous `pow10_128` + 1-multiply 64-bit fast path)
	 - `FAST_IO_ENABLE_ATOF_BT_F64`:        `binary64` parsing (branchless contiguous `pow10_128` + precomputed `binary_power`)
	 - `FAST_IO_ENABLE_ATOF_BT_NARROW_FLT`: `fp8`, `binary16`, `bfloat16` parsing (1-multiply 64-bit fast path + `fp8` table)
	 - `FAST_IO_ENABLE_ATOF_BT_WIDE`:       `binary80`, `binary128`, `ibm128` parsing (shared step-27 `pow5_256` + hot cache)
	 - `FAST_IO_ENABLE_ATOF_BT_DECFLOAT`:   `decimal32`, `decimal64`, `decimal128` parsing (DPD 3-digit & radix-10000 fast paths)
	 - `FAST_IO_ENABLE_ITOA_BT`:            integer `itoa` base-10 radix-10000 4-digit table acceleration (shares `radix10000` with `DA_BT`)
	 - `FAST_IO_ENABLE_ATOI_BT`:            integer `atoi` validated 2-char decimal pair & base-2..36 lookup acceleration

Table Sharing Invariant
-----------------------
Each underlying constant array (`shared_radix10000_ascii_storage` [39.06 KiB],
`shared_pow10_128_bt_storage` [11.76 KiB], `shared_wide_pow5_256_bt_storage`
[27.38 KiB], and `decimal_dpd_bt_ascii_storage` [4.00 KiB]) is defined as a
single `inline constexpr` object in its lowest common layer and referenced by
all consumer algorithms. Enabling both `FAST_IO_DA_BT` and `FAST_IO_ATOF_BT`
(or `FAST_IO_ITOA_BT`) never duplicates any shared table in `.rodata` or L1D/L2.
*/

#if defined(FAST_IO_ALL_BIG_TABLES) && !defined(FAST_IO_ENABLE_ALL_BIG_TABLES)
#define FAST_IO_ENABLE_ALL_BIG_TABLES 1
#endif

#if defined(FAST_IO_ENABLE_ALL_BIG_TABLES)
#if !defined(FAST_IO_ENABLE_DA_BT)
#define FAST_IO_ENABLE_DA_BT 1
#endif
#if !defined(FAST_IO_ENABLE_ATOF_BT)
#define FAST_IO_ENABLE_ATOF_BT 1
#endif
#if !defined(FAST_IO_ENABLE_INT_BT)
#define FAST_IO_ENABLE_INT_BT 1
#endif
#endif

#if defined(FAST_IO_DA_BT) && !defined(FAST_IO_ENABLE_DA_BT)
#define FAST_IO_ENABLE_DA_BT 1
#endif

#if defined(FAST_IO_ATOF_BT) && !defined(FAST_IO_ENABLE_ATOF_BT)
#define FAST_IO_ENABLE_ATOF_BT 1
#endif

#if defined(FAST_IO_INT_BT) && !defined(FAST_IO_ENABLE_INT_BT)
#define FAST_IO_ENABLE_INT_BT 1
#endif

#if defined(FAST_IO_ENABLE_DA_BT)
#if !defined(FAST_IO_ENABLE_DA_BT_F32_SHORTEST)
#define FAST_IO_ENABLE_DA_BT_F32_SHORTEST 1
#endif
#if !defined(FAST_IO_ENABLE_DA_BT_F64_SHORTEST)
#define FAST_IO_ENABLE_DA_BT_F64_SHORTEST 1
#endif
#if !defined(FAST_IO_ENABLE_DA_BT_NARROW_FLT)
#define FAST_IO_ENABLE_DA_BT_NARROW_FLT 1
#endif
#if !defined(FAST_IO_ENABLE_DA_BT_PRECISION)
#define FAST_IO_ENABLE_DA_BT_PRECISION 1
#endif
#if !defined(FAST_IO_ENABLE_DA_BT_WIDE)
#define FAST_IO_ENABLE_DA_BT_WIDE 1
#endif
#if !defined(FAST_IO_ENABLE_DA_BT_DECFLOAT)
#define FAST_IO_ENABLE_DA_BT_DECFLOAT 1
#endif
#endif

#if defined(FAST_IO_ENABLE_ATOF_BT)
#if !defined(FAST_IO_ENABLE_ATOF_BT_F32)
#define FAST_IO_ENABLE_ATOF_BT_F32 1
#endif
#if !defined(FAST_IO_ENABLE_ATOF_BT_F64)
#define FAST_IO_ENABLE_ATOF_BT_F64 1
#endif
#if !defined(FAST_IO_ENABLE_ATOF_BT_NARROW_FLT)
#define FAST_IO_ENABLE_ATOF_BT_NARROW_FLT 1
#endif
#if !defined(FAST_IO_ENABLE_ATOF_BT_WIDE)
#define FAST_IO_ENABLE_ATOF_BT_WIDE 1
#endif
#if !defined(FAST_IO_ENABLE_ATOF_BT_DECFLOAT)
#define FAST_IO_ENABLE_ATOF_BT_DECFLOAT 1
#endif
#endif

#if defined(FAST_IO_ENABLE_INT_BT)
#if !defined(FAST_IO_ENABLE_ITOA_BT)
#define FAST_IO_ENABLE_ITOA_BT 1
#endif
#if !defined(FAST_IO_ENABLE_ATOI_BT)
#define FAST_IO_ENABLE_ATOI_BT 1
#endif
#endif

namespace fast_io::details::big_table
{

inline constexpr bool da_bt_f32_shortest{
#if defined(FAST_IO_ENABLE_DA_BT_F32_SHORTEST)
	true
#else
	false
#endif
};

inline constexpr bool da_bt_f64_shortest{
#if defined(FAST_IO_ENABLE_DA_BT_F64_SHORTEST)
	true
#else
	false
#endif
};

inline constexpr bool da_bt_narrow_flt{
#if defined(FAST_IO_ENABLE_DA_BT_NARROW_FLT)
	true
#else
	false
#endif
};

inline constexpr bool da_bt_precision{
#if defined(FAST_IO_ENABLE_DA_BT_PRECISION)
	true
#else
	false
#endif
};

inline constexpr bool da_bt_wide{
#if defined(FAST_IO_ENABLE_DA_BT_WIDE)
	true
#else
	false
#endif
};

inline constexpr bool da_bt_decfloat{
#if defined(FAST_IO_ENABLE_DA_BT_DECFLOAT)
	true
#else
	false
#endif
};

inline constexpr bool atof_bt_f32{
#if defined(FAST_IO_ENABLE_ATOF_BT_F32)
	true
#else
	false
#endif
};

inline constexpr bool atof_bt_f64{
#if defined(FAST_IO_ENABLE_ATOF_BT_F64)
	true
#else
	false
#endif
};

inline constexpr bool atof_bt_narrow_flt{
#if defined(FAST_IO_ENABLE_ATOF_BT_NARROW_FLT)
	true
#else
	false
#endif
};

inline constexpr bool atof_bt_wide{
#if defined(FAST_IO_ENABLE_ATOF_BT_WIDE)
	true
#else
	false
#endif
};

inline constexpr bool atof_bt_decfloat{
#if defined(FAST_IO_ENABLE_ATOF_BT_DECFLOAT)
	true
#else
	false
#endif
};

inline constexpr bool itoa_bt{
#if defined(FAST_IO_ENABLE_ITOA_BT)
	true
#else
	false
#endif
};

inline constexpr bool atoi_bt{
#if defined(FAST_IO_ENABLE_ATOI_BT)
	true
#else
	false
#endif
};

inline constexpr bool need_shared_radix10000{
	da_bt_f32_shortest || da_bt_narrow_flt || da_bt_precision || da_bt_decfloat || itoa_bt};

inline constexpr bool need_shared_pow10_128_bt{
	atof_bt_f32 || atof_bt_f64 || atof_bt_narrow_flt || atof_bt_wide || da_bt_precision};

inline constexpr bool need_shared_wide_pow5_256_bt{
	da_bt_wide || atof_bt_wide};

/*
Shared Radix-10000 4-Digit Table (`39.06 KiB` for 1-byte execution encodings):
Stores `[d0, d1, d2, d3]` in sequential array order (`elements[0..3]`), which is
invariant across little-endian, big-endian, and PDP-11 middle-endian memory
layouts when copied with `typed_memcpy` or `my_memcpy`. Furthermore, `char` (when
ASCII) and `char8_t` share a single physical `char8_t` storage instance so mixed
`char`/`char8_t` translation units never duplicate the 40,000-byte table.
*/
template <::std::integral char_type>
struct alignas(4u * sizeof(char_type)) radix10000_quad
{
	char_type elements[4u];
};

template <::std::integral char_type>
struct alignas(64) shared_radix10000_table_type
{
	radix10000_quad<char_type> data[10000u]{};

	consteval shared_radix10000_table_type() noexcept
	{
		for (::std::uint_least32_t i{}; i != 10000u; ++i)
		{
			auto const d0{i / 1000u};
			auto const d1{(i / 100u) % 10u};
			auto const d2{(i / 10u) % 10u};
			auto const d3{i % 10u};
			data[i].elements[0] = ::fast_io::char_literal_add<char_type>(d0);
			data[i].elements[1] = ::fast_io::char_literal_add<char_type>(d1);
			data[i].elements[2] = ::fast_io::char_literal_add<char_type>(d2);
			data[i].elements[3] = ::fast_io::char_literal_add<char_type>(d3);
		}
	}
};

#if defined(FAST_IO_ENABLE_DA_BT_F32_SHORTEST) || defined(FAST_IO_ENABLE_DA_BT_NARROW_FLT) || \
	defined(FAST_IO_ENABLE_DA_BT_PRECISION) || defined(FAST_IO_ENABLE_DA_BT_DECFLOAT) ||      \
	defined(FAST_IO_ENABLE_ITOA_BT)
#if __has_cpp_attribute(__gnu__::__visibility__) && 'A' == 0x41
[[__gnu__::__visibility__("hidden")]]
#endif
inline constexpr shared_radix10000_table_type<char8_t> shared_radix10000_ascii_storage{};

template <::std::integral char_type>
inline constexpr shared_radix10000_table_type<char_type> shared_radix10000_typed_storage{};

template <::std::integral char_type>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr auto const *
shared_radix10000_entry_ptr(::std::size_t index) noexcept
{
	if constexpr (sizeof(char_type) == 1u && ::fast_io::details::is_ascii<char_type>)
	{
		return shared_radix10000_ascii_storage.data[index].elements;
	}
	else
	{
		return shared_radix10000_typed_storage<char_type>.data[index].elements;
	}
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::uint_least32_t
shared_radix10000_ascii_u32(::std::size_t index) noexcept
{
	return __builtin_bit_cast(::std::uint_least32_t, shared_radix10000_ascii_storage.data[index]);
}
#endif

#if defined(FAST_IO_ENABLE_ATOI_BT) || defined(FAST_IO_ENABLE_ATOF_BT_DECFLOAT)
/*
Shared Validated 2-Byte ASCII Decimal Pair & Base-36 Pair Table (`5.06 KiB`):
Indexed by `d0 * 256 + c1` for `d0 = unsigned(c0 - '0') < 10` and unsigned byte `c1`:
  - `dec_pair[d0 * 256 + c1] < 100u` iff `c1 in ['0'..'9']`, yielding `10 * d0 + (c1 - '0')` in ONE load.
  - `dec_pair[d0 * 256 + c1] == 0xffu` iff `c1` is NOT a decimal digit while `d0` is already validated.
Shared across `ATOI_BT` and `ATOF_BT_DECFLOAT` without duplication.
*/
struct alignas(64) shared_atoi_bt_tables_type
{
	::std::uint_least8_t dec_pair[10u * 256u]{};
	::std::uint_least16_t base36_pair[36u * 36u]{};

	consteval shared_atoi_bt_tables_type() noexcept
	{
		for (::std::size_t i{}; i != 10u * 256u; ++i)
		{
			dec_pair[i] = 0xffu;
		}
		for (::std::uint_least32_t d0{}; d0 != 10u; ++d0)
		{
			for (::std::uint_least32_t d1{}; d1 != 10u; ++d1)
			{
				dec_pair[d0 * 256u + (static_cast<::std::uint_least32_t>(u8'0') + d1)] =
					static_cast<::std::uint_least8_t>(d0 * 10u + d1);
			}
		}
		for (::std::uint_least32_t d0{}; d0 != 36u; ++d0)
		{
			for (::std::uint_least32_t d1{}; d1 != 36u; ++d1)
			{
				base36_pair[d0 * 36u + d1] = static_cast<::std::uint_least16_t>(d0 * 36u + d1);
			}
		}
	}
};

#if __has_cpp_attribute(__gnu__::__visibility__) && 'A' == 0x41
[[__gnu__::__visibility__("hidden")]]
#endif
inline constexpr shared_atoi_bt_tables_type shared_atoi_bt_tables{};
#endif

} // namespace fast_io::details::big_table
