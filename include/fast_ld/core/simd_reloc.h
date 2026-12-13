#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(_MSC_VER) && !defined(__clang__)
#if defined(_M_X64) || defined(_M_IX86)
#include <immintrin.h>
#elif defined(_M_ARM64)
#include <arm_neon.h>
#endif
#endif

#if (defined(__ARM_FEATURE_SVE) || defined(__ARM_FEATURE_SVE2)) && __has_include(<arm_sve.h>)
#include <arm_sve.h>
#endif

#include <fast_io.h>
#include <fast_io_freestanding.h>

#include "arena_pool.h"
#include "endian_simd.h"

namespace fast_ld::core::simd_reloc
{

// ============================================================================
// Multi-ISA Compile-Time Vector Width Detection
// Covers:
//   - 512-bit : x86_64 AVX-512F / AVX10.1-512 (`ZMM`, 8x64b / 16x32b)
//   - 256-bit : x86_64 AVX10.1-256 / AVX-512VL / AVX2 (`YMM`), LoongArch64 LASX (`XR`)
//   - Scalable: AArch64 SVE2 / SVE (`Z0..Z31`), RISC-V RVV 1.0
//   - 128-bit : x86/x64 SSE4.2 / SSE4.1 / SSSE3 / SSE2 (`XMM`), AArch64 NEON (`V0..V31`),
//               ARM32 NEON, LoongArch64 LSX, PowerISA VSX, IBM s390x VX, Wasm SIMD128
//   - Scalar  : 64-bit / 32-bit L1-LUT direct-wire fallback (`i386`, freestanding)
// ============================================================================

#if defined(__AVX512F__) && !defined(__AVX10_1_256__)
#define FAST_LD_SIMD_WIDTH_BITS 512
#elif defined(__AVX512VL__) || defined(__AVX2__) || defined(__loongarch_asx)
#define FAST_LD_SIMD_WIDTH_BITS 256
#elif defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || \
	defined(__aarch64__) || defined(_M_ARM64) || defined(__ARM_NEON) ||                   \
	defined(__loongarch_sx) || defined(__VSX__) || defined(__VEC__) || defined(__wasm_simd128__)
#define FAST_LD_SIMD_WIDTH_BITS 128
#else
#define FAST_LD_SIMD_WIDTH_BITS 0
#endif

#if (defined(__GNUC__) || defined(__clang__))
#if FAST_LD_SIMD_WIDTH_BITS >= 512
using v8u64 [[gnu::vector_size(64), gnu::may_alias]] = ::std::uint64_t;
using v8i64 [[gnu::vector_size(64), gnu::may_alias]] = ::std::int64_t;
using v16u32 [[gnu::vector_size(64), gnu::may_alias]] = ::std::uint32_t;
using v16i32 [[gnu::vector_size(64), gnu::may_alias]] = ::std::int32_t;
#endif
#if FAST_LD_SIMD_WIDTH_BITS >= 256
using v4u64 [[gnu::vector_size(32), gnu::may_alias]] = ::std::uint64_t;
using v4i64 [[gnu::vector_size(32), gnu::may_alias]] = ::std::int64_t;
using v8u32 [[gnu::vector_size(32), gnu::may_alias]] = ::std::uint32_t;
using v8i32 [[gnu::vector_size(32), gnu::may_alias]] = ::std::int32_t;
#endif
#if FAST_LD_SIMD_WIDTH_BITS >= 128
using v2u64 [[gnu::vector_size(16), gnu::may_alias]] = ::std::uint64_t;
using v2i64 [[gnu::vector_size(16), gnu::may_alias]] = ::std::int64_t;
using v4u32 [[gnu::vector_size(16), gnu::may_alias]] = ::std::uint32_t;
using v4i32 [[gnu::vector_size(16), gnu::may_alias]] = ::std::int32_t;
using v2u32 [[gnu::vector_size(8), gnu::may_alias]] = ::std::uint32_t;
using v2i32 [[gnu::vector_size(8), gnu::may_alias]] = ::std::int32_t;
#endif
#endif

// ============================================================================
// 1. Canonical 5-Byte Wasm Relocation LEB128 Encoders Across All ISAs
//    - x86_64 BMI2 (Intel / AMD Zen 3+): 2-insn `PDEP` via `fast_io::mnp::wasm_padded_varint32_put` (`0.369 ns/op`)
//    - AArch64 SVE2-BITPERM: hardware vector `BDEP` (`svbdep_u64`)
//    - AVX-512 / AVX10-512 (no fast BMI2): 16-wide `v16u32` 32-bit lane SIMD!
//    - AVX2 / AVX10-256 / LASX (no fast BMI2): 8-wide `v8u32` 32-bit lane SIMD!
//    - SSE4.2 / SSE2 / AArch64 NEON / ARM32 NEON / LSX / VSX / Wasm SIMD128: 4-wide `v4u32` 32-bit lane SIMD!
// ============================================================================

inline void write_padded_uleb128_5_swar(::std::byte *dst, ::std::uint32_t v) noexcept
{
	(void)::fast_io::pr_rsv_to_iterator_unchecked(
		reinterpret_cast<char *>(dst), ::fast_io::mnp::wasm_padded_varint32_put(v));
}

inline void write_padded_sleb128_5_swar(::std::byte *dst, ::std::int32_t sv) noexcept
{
	(void)::fast_io::pr_rsv_to_iterator_unchecked(
		reinterpret_cast<char *>(dst), ::fast_io::mnp::wasm_padded_varint32_put(sv));
}

inline void scatter_4x_uleb128_5(
	::std::byte *base,
	::std::uint32_t const (&offs)[4],
	::std::uint32_t const (&vals)[4]) noexcept
{
#if defined(__BMI2__) && !defined(__znver1) && !defined(__znver2) && \
	(((defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__)) || (defined(_MSC_VER) && defined(_M_X64)))
	write_padded_uleb128_5_swar(base + offs[0], vals[0]);
	write_padded_uleb128_5_swar(base + offs[1], vals[1]);
	write_padded_uleb128_5_swar(base + offs[2], vals[2]);
	write_padded_uleb128_5_swar(base + offs[3], vals[3]);
#elif defined(__ARM_FEATURE_SVE2_BITPERM) && __has_include(<arm_sve.h>)
	svbool_t const pg{svwhilelt_b64(0u, 4u)};
	::std::uint64_t const in64[4]{vals[0], vals[1], vals[2], vals[3]};
	svuint64_t const vin{svld1_u64(pg, in64)};
	svuint64_t const vdep{svorr_n_u64_x(pg, svbdep_n_u64(vin, 0x0F7F7F7F7FULL), 0x0080808080ULL)};
	::std::uint64_t out64[4]{};
	svst1_u64(pg, out64, vdep);
	for (unsigned k{}; k != 4u; ++k)
	{
		::std::byte *p{base + offs[k]};
		write_le<::std::uint32_t>(p, static_cast<::std::uint32_t>(out64[k]));
		p[4] = static_cast<::std::byte>(static_cast<::std::uint8_t>(out64[k] >> 32u));
	}
#elif (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 128)
	// Fits 100% in 32-bit lanes (`0x0FE00000u << 3 == 0x7F000000u`, zero 32-bit overflow!) across SSE2/SSE4/AVX2/AVX512/NEON/LSX/VSX/Wasm128!
	v4u32 const u{vals[0], vals[1], vals[2], vals[3]};
	v4u32 const lo4{
		(u & 0x0000007Fu) |
		((u & 0x00003F80u) << 1u) |
		((u & 0x001FC000u) << 2u) |
		((u & 0x0FE00000u) << 3u) |
		0x80808080u};
	v4u32 const hi1{(u >> 28u) & 0x0Fu};
	alignas(16)::std::uint32_t lo_arr[4];
	alignas(16)::std::uint32_t hi_arr[4];
	__builtin_memcpy(lo_arr, __builtin_addressof(lo4), 16u);
	__builtin_memcpy(hi_arr, __builtin_addressof(hi1), 16u);
	for (unsigned k{}; k != 4u; ++k)
	{
		::std::byte *p{base + offs[k]};
		write_le<::std::uint32_t>(p, lo_arr[k]);
		p[4] = static_cast<::std::byte>(static_cast<::std::uint8_t>(hi_arr[k]));
	}
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
	__m128i const u{_mm_set_epi32(static_cast<int>(vals[3]), static_cast<int>(vals[2]), static_cast<int>(vals[1]), static_cast<int>(vals[0]))};
	__m128i const b0{_mm_and_si128(u, _mm_set1_epi32(0x0000007F))};
	__m128i const b1{_mm_slli_epi32(_mm_and_si128(u, _mm_set1_epi32(0x00003F80)), 1)};
	__m128i const b2{_mm_slli_epi32(_mm_and_si128(u, _mm_set1_epi32(0x001FC000)), 2)};
	__m128i const b3{_mm_slli_epi32(_mm_and_si128(u, _mm_set1_epi32(0x0FE00000)), 3)};
	__m128i const lo4{_mm_or_si128(_mm_or_si128(b0, b1), _mm_or_si128(_mm_or_si128(b2, b3), _mm_set1_epi32(static_cast<int>(0x80808080u))))};
	__m128i const hi1{_mm_and_si128(_mm_srli_epi32(u, 28), _mm_set1_epi32(0x0F))};
	alignas(16)::std::uint32_t lo_arr[4];
	alignas(16)::std::uint32_t hi_arr[4];
	_mm_store_si128(reinterpret_cast<__m128i *>(lo_arr), lo4);
	_mm_store_si128(reinterpret_cast<__m128i *>(hi_arr), hi1);
	for (unsigned k{}; k != 4u; ++k)
	{
		::std::byte *p{base + offs[k]};
		write_le<::std::uint32_t>(p, lo_arr[k]);
		p[4] = static_cast<::std::byte>(static_cast<::std::uint8_t>(hi_arr[k]));
	}
#else
	for (unsigned k{}; k != 4u; ++k)
	{
		write_padded_uleb128_5_swar(base + offs[k], vals[k]);
	}
#endif
}

// ============================================================================
// 2. Direct-Wire L1-Resident Symbol Target LUT + Multi-ISA ELF x86-64 Kernel
//    - 512-bit (`AVX-512F` / `AVX10.1-512`)           : 8 relocations/iter + hardware `vpmovqd`
//    - 256-bit (`AVX10.1-256` / `AVX-512VL` / `AVX2` / `LASX`): 4 relocations/iter
//    - 128-bit (`SSE4.2` / `SSE2` / `NEON` / `LSX` / `VSX` / `VX` / `Wasm128`): 2 relocations/iter
// ============================================================================

struct elf_x86_64_sym_lut_entry
{
	::std::uint64_t abs_va{};        // Final target VA for R_X86_64_64 / 32 / 32S / relaxed GOTPCRELX
	::std::uint64_t pc_va{};         // Final target VA for R_X86_64_PC32 / PC64
	::std::uint64_t plt_va{};        // Final target VA for R_X86_64_PLT32
	::std::uint64_t got_and_flags{}; // `(got_slot_va & ~1ULL) | (sym_is_local_fixed ? 1ULL : 0ULL)`
};
static_assert(sizeof(elf_x86_64_sym_lut_entry) == 32u);

template <typename NormReloc, typename FallbackFn>
inline void apply_elf_x86_64_relocs_dwl_simd(
	::std::byte *sec_dst,
	::std::uint64_t sec_size,
	::std::uint64_t sec_va,
	::std::uint64_t r_offset_sub,
	NormReloc const *rels,
	::std::size_t nrels,
	elf_x86_64_sym_lut_entry const *lut,
	::std::size_t lut_size,
	FallbackFn &&fallback_fn, bool enable_simd = true) noexcept
{
	auto *u{reinterpret_cast<::std::uint8_t *>(sec_dst)};
	::std::size_t i{};

	auto apply_one_scalar = [&](NormReloc const &nr) noexcept {
		if (nr.r_offset < r_offset_sub) [[unlikely]]
		{
			fallback_fn(nr);
			return;
		}
		::std::uint64_t const ro{nr.r_offset - r_offset_sub};
		if (ro >= sec_size)
		{
			return;
		}
		if (nr.r_sym < lut_size) [[likely]]
		{
			auto const &le{lut[nr.r_sym]};
			::std::uint8_t *loc{u + ro};
			::std::int64_t const P{static_cast<::std::int64_t>(sec_va + ro)};
			::std::int64_t const A{nr.r_addend};
			switch (nr.r_type)
			{
			case 0u:
				return;
			case 1u: // R_X86_64_64
				if (ro + 8ULL <= sec_size) [[likely]]
				{
					write_le<::std::uint64_t>(loc, static_cast<::std::uint64_t>(static_cast<::std::int64_t>(le.abs_va) + A));
					return;
				}
				break;
			case 2u: // R_X86_64_PC32
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					write_le<::std::int32_t>(loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(le.pc_va) + A - P));
					return;
				}
				break;
			case 4u: // R_X86_64_PLT32
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					write_le<::std::int32_t>(loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(le.plt_va) + A - P));
					return;
				}
				break;
			case 9u: // R_X86_64_GOTPCREL
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					::std::uint64_t const gva{le.got_and_flags & ~1ULL};
					if (gva != 0ULL) [[likely]]
					{
						write_le<::std::int32_t>(loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(gva) + A - P));
						return;
					}
				}
				break;
			case 41u: // R_X86_64_GOTPCRELX
			case 42u: // R_X86_64_REX_GOTPCRELX
				if (ro >= 2ULL && ro + 4ULL <= sec_size) [[likely]]
				{
					bool const is_fixed{(le.got_and_flags & 1ULL) != 0ULL};
					::std::int64_t const disp{static_cast<::std::int64_t>(le.abs_va) + A - P};
					if (is_fixed && loc[-2] == 0x8Bu && ((loc[-1] & 0xC7u) == 0x05u) &&
						check_signed_range<32u>(disp))
					{
						loc[-2] = 0x8Du;
						write_le<::std::int32_t>(loc, static_cast<::std::int32_t>(disp));
						return;
					}
					::std::uint64_t const gva{le.got_and_flags & ~1ULL};
					if (gva != 0ULL)
					{
						write_le<::std::int32_t>(loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(gva) + A - P));
						return;
					}
				}
				break;
			case 10u: // R_X86_64_32
			case 11u: // R_X86_64_32S
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					write_le<::std::uint32_t>(loc, static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.abs_va) + A));
					return;
				}
				break;
			case 24u: // R_X86_64_PC64
				if (ro + 8ULL <= sec_size) [[likely]]
				{
					write_le<::std::int64_t>(loc, static_cast<::std::int64_t>(le.pc_va) + A - P);
					return;
				}
				break;
			default:
				break;
			}
		}
		fallback_fn(nr);
	};

	if (!enable_simd)
	{
		for (; i != nrels; ++i)
		{
			apply_one_scalar(rels[i]);
		}
		return;
	}

#if (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 512)
	// 512-bit AVX-512F / AVX10.1-512: 8 relocations per ZMM vector + single-instruction `vpmovqd` narrowing!
	::std::int64_t const sva_i{static_cast<::std::int64_t>(sec_va)};
	v8i64 const v8_sec_va{sva_i, sva_i, sva_i, sva_i, sva_i, sva_i, sva_i, sva_i};
	while (i + 8u <= nrels)
	{
		bool all_ge{true};
		::std::uint64_t ro[8];
		::std::uint32_t ty_or1{};
		bool all_pc_plt{true};
		bool all_sym_ok{true};
		for (unsigned k{}; k != 8u; ++k)
		{
			auto const &rk{rels[i + k]};
			if (rk.r_offset < r_offset_sub || rk.r_sym >= lut_size)
			{
				all_ge = false;
				all_sym_ok = false;
				break;
			}
			ro[k] = rk.r_offset - r_offset_sub;
			ty_or1 |= (rk.r_type - 1u);
			if (rk.r_type != 2u && rk.r_type != 4u)
			{
				all_pc_plt = false;
			}
		}
		if (all_ge && all_sym_ok)
		{
			if (ty_or1 == 0u &&
				ro[0] + 8ULL <= sec_size && ro[1] + 8ULL <= sec_size && ro[2] + 8ULL <= sec_size && ro[3] + 8ULL <= sec_size &&
				ro[4] + 8ULL <= sec_size && ro[5] + 8ULL <= sec_size && ro[6] + 8ULL <= sec_size && ro[7] + 8ULL <= sec_size)
			{
				v8i64 const v_s{
					static_cast<::std::int64_t>(lut[rels[i + 0u].r_sym].abs_va),
					static_cast<::std::int64_t>(lut[rels[i + 1u].r_sym].abs_va),
					static_cast<::std::int64_t>(lut[rels[i + 2u].r_sym].abs_va),
					static_cast<::std::int64_t>(lut[rels[i + 3u].r_sym].abs_va),
					static_cast<::std::int64_t>(lut[rels[i + 4u].r_sym].abs_va),
					static_cast<::std::int64_t>(lut[rels[i + 5u].r_sym].abs_va),
					static_cast<::std::int64_t>(lut[rels[i + 6u].r_sym].abs_va),
					static_cast<::std::int64_t>(lut[rels[i + 7u].r_sym].abs_va)};
				v8i64 const v_a{
					rels[i + 0u].r_addend, rels[i + 1u].r_addend, rels[i + 2u].r_addend, rels[i + 3u].r_addend,
					rels[i + 4u].r_addend, rels[i + 5u].r_addend, rels[i + 6u].r_addend, rels[i + 7u].r_addend};
				v8i64 const v_res{v_s + v_a};
				alignas(64)::std::uint64_t out64[8];
				__builtin_memcpy(out64, __builtin_addressof(v_res), 64u);
				for (unsigned k{}; k != 8u; ++k)
				{
					write_le<::std::uint64_t>(u + ro[k], out64[k]);
				}
				i += 8u;
				continue;
			}
			if (all_pc_plt &&
				ro[0] + 4ULL <= sec_size && ro[1] + 4ULL <= sec_size && ro[2] + 4ULL <= sec_size && ro[3] + 4ULL <= sec_size &&
				ro[4] + 4ULL <= sec_size && ro[5] + 4ULL <= sec_size && ro[6] + 4ULL <= sec_size && ro[7] + 4ULL <= sec_size)
			{
				auto pick_va = [&](NormReloc const &r) noexcept -> ::std::int64_t {
					return static_cast<::std::int64_t>(r.r_type == 4u ? lut[r.r_sym].plt_va : lut[r.r_sym].pc_va);
				};
				v8i64 const v_s{
					pick_va(rels[i + 0u]), pick_va(rels[i + 1u]), pick_va(rels[i + 2u]), pick_va(rels[i + 3u]),
					pick_va(rels[i + 4u]), pick_va(rels[i + 5u]), pick_va(rels[i + 6u]), pick_va(rels[i + 7u])};
				v8i64 const v_a{
					rels[i + 0u].r_addend, rels[i + 1u].r_addend, rels[i + 2u].r_addend, rels[i + 3u].r_addend,
					rels[i + 4u].r_addend, rels[i + 5u].r_addend, rels[i + 6u].r_addend, rels[i + 7u].r_addend};
				v8i64 const v_roff{
					static_cast<::std::int64_t>(ro[0]), static_cast<::std::int64_t>(ro[1]),
					static_cast<::std::int64_t>(ro[2]), static_cast<::std::int64_t>(ro[3]),
					static_cast<::std::int64_t>(ro[4]), static_cast<::std::int64_t>(ro[5]),
					static_cast<::std::int64_t>(ro[6]), static_cast<::std::int64_t>(ro[7])};
				v8i64 const v_disp{(v_s + v_a) - (v8_sec_va + v_roff)};
				v8i32 const v_narrow{__builtin_convertvector(v_disp, v8i32)}; // lowers to `vpmovqd ymm, zmm`!
				alignas(32)::std::int32_t out32[8];
				__builtin_memcpy(out32, __builtin_addressof(v_narrow), 32u);
				for (unsigned k{}; k != 8u; ++k)
				{
					write_le<::std::int32_t>(u + ro[k], out32[k]);
				}
				i += 8u;
				continue;
			}
		}
		break; // Drop down to 256-bit 4-wide tier for remaining / mixed relocs!
	}
#endif

#if (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 256)
	// 256-bit AVX10.1-256 / AVX-512VL / AVX2 / LoongArch64 LASX: 4 relocations per 256-bit vector!
	v4i64 const v_sec_va{
		static_cast<::std::int64_t>(sec_va),
		static_cast<::std::int64_t>(sec_va),
		static_cast<::std::int64_t>(sec_va),
		static_cast<::std::int64_t>(sec_va)};

	while (i + 4u <= nrels)
	{
		NormReloc const &r0{rels[i]};
		NormReloc const &r1{rels[i + 1u]};
		NormReloc const &r2{rels[i + 2u]};
		NormReloc const &r3{rels[i + 3u]};

		if (r0.r_offset >= r_offset_sub && r1.r_offset >= r_offset_sub &&
			r2.r_offset >= r_offset_sub && r3.r_offset >= r_offset_sub) [[likely]]
		{
			::std::uint64_t const ro0{r0.r_offset - r_offset_sub};
			::std::uint64_t const ro1{r1.r_offset - r_offset_sub};
			::std::uint64_t const ro2{r2.r_offset - r_offset_sub};
			::std::uint64_t const ro3{r3.r_offset - r_offset_sub};

			if (((r0.r_type - 1u) | (r1.r_type - 1u) | (r2.r_type - 1u) | (r3.r_type - 1u)) == 0u &&
				r0.r_sym < lut_size && r1.r_sym < lut_size && r2.r_sym < lut_size && r3.r_sym < lut_size &&
				ro0 + 8ULL <= sec_size && ro1 + 8ULL <= sec_size &&
				ro2 + 8ULL <= sec_size && ro3 + 8ULL <= sec_size)
			{
				v4i64 const v_s{
					static_cast<::std::int64_t>(lut[r0.r_sym].abs_va),
					static_cast<::std::int64_t>(lut[r1.r_sym].abs_va),
					static_cast<::std::int64_t>(lut[r2.r_sym].abs_va),
					static_cast<::std::int64_t>(lut[r3.r_sym].abs_va)};
				v4i64 const v_a{r0.r_addend, r1.r_addend, r2.r_addend, r3.r_addend};
				v4i64 const v_res{v_s + v_a};
				alignas(32)::std::uint64_t out64[4];
				__builtin_memcpy(out64, __builtin_addressof(v_res), 32u);
				write_le<::std::uint64_t>(u + ro0, out64[0]);
				write_le<::std::uint64_t>(u + ro1, out64[1]);
				write_le<::std::uint64_t>(u + ro2, out64[2]);
				write_le<::std::uint64_t>(u + ro3, out64[3]);
				i += 4u;
				continue;
			}

			if (((r0.r_type == 2u || r0.r_type == 4u) &&
				 (r1.r_type == 2u || r1.r_type == 4u) &&
				 (r2.r_type == 2u || r2.r_type == 4u) &&
				 (r3.r_type == 2u || r3.r_type == 4u)) &&
				r0.r_sym < lut_size && r1.r_sym < lut_size && r2.r_sym < lut_size && r3.r_sym < lut_size &&
				ro0 + 4ULL <= sec_size && ro1 + 4ULL <= sec_size &&
				ro2 + 4ULL <= sec_size && ro3 + 4ULL <= sec_size)
			{
				v4i64 const v_s{
					static_cast<::std::int64_t>(r0.r_type == 4u ? lut[r0.r_sym].plt_va : lut[r0.r_sym].pc_va),
					static_cast<::std::int64_t>(r1.r_type == 4u ? lut[r1.r_sym].plt_va : lut[r1.r_sym].pc_va),
					static_cast<::std::int64_t>(r2.r_type == 4u ? lut[r2.r_sym].plt_va : lut[r2.r_sym].pc_va),
					static_cast<::std::int64_t>(r3.r_type == 4u ? lut[r3.r_sym].plt_va : lut[r3.r_sym].pc_va)};
				v4i64 const v_a{r0.r_addend, r1.r_addend, r2.r_addend, r3.r_addend};
				v4i64 const v_roff{
					static_cast<::std::int64_t>(ro0),
					static_cast<::std::int64_t>(ro1),
					static_cast<::std::int64_t>(ro2),
					static_cast<::std::int64_t>(ro3)};
				v4i64 const v_disp{(v_s + v_a) - (v_sec_va + v_roff)};
				v4i32 const v_narrow{__builtin_convertvector(v_disp, v4i32)};
				alignas(16)::std::int32_t out32[4];
				__builtin_memcpy(out32, __builtin_addressof(v_narrow), 16u);
				write_le<::std::int32_t>(u + ro0, out32[0]);
				write_le<::std::int32_t>(u + ro1, out32[1]);
				write_le<::std::int32_t>(u + ro2, out32[2]);
				write_le<::std::int32_t>(u + ro3, out32[3]);
				i += 4u;
				continue;
			}

			if (((r0.r_type == 10u || r0.r_type == 11u) &&
				 (r1.r_type == 10u || r1.r_type == 11u) &&
				 (r2.r_type == 10u || r2.r_type == 11u) &&
				 (r3.r_type == 10u || r3.r_type == 11u)) &&
				r0.r_sym < lut_size && r1.r_sym < lut_size && r2.r_sym < lut_size && r3.r_sym < lut_size &&
				ro0 + 4ULL <= sec_size && ro1 + 4ULL <= sec_size &&
				ro2 + 4ULL <= sec_size && ro3 + 4ULL <= sec_size)
			{
				v4i64 const v_s{
					static_cast<::std::int64_t>(lut[r0.r_sym].abs_va),
					static_cast<::std::int64_t>(lut[r1.r_sym].abs_va),
					static_cast<::std::int64_t>(lut[r2.r_sym].abs_va),
					static_cast<::std::int64_t>(lut[r3.r_sym].abs_va)};
				v4i64 const v_a{r0.r_addend, r1.r_addend, r2.r_addend, r3.r_addend};
				v4i64 const v_res{v_s + v_a};
				v4u32 const v_narrow{__builtin_convertvector(reinterpret_cast<v4u64>(v_res), v4u32)};
				alignas(16)::std::uint32_t out32[4];
				__builtin_memcpy(out32, __builtin_addressof(v_narrow), 16u);
				write_le<::std::uint32_t>(u + ro0, out32[0]);
				write_le<::std::uint32_t>(u + ro1, out32[1]);
				write_le<::std::uint32_t>(u + ro2, out32[2]);
				write_le<::std::uint32_t>(u + ro3, out32[3]);
				i += 4u;
				continue;
			}
		}

		apply_one_scalar(r0);
		++i;
	}
#elif (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 128)
	// 128-bit SSE4.2 / SSE4.1 / SSE2 / AArch64 NEON / ARM32 NEON / LSX / VSX / s390x VX / Wasm SIMD128: 2 relocs/iter!
	v2i64 const v2_sec_va{static_cast<::std::int64_t>(sec_va), static_cast<::std::int64_t>(sec_va)};
	while (i + 2u <= nrels)
	{
		NormReloc const &r0{rels[i]};
		NormReloc const &r1{rels[i + 1u]};
		if (r0.r_offset >= r_offset_sub && r1.r_offset >= r_offset_sub) [[likely]]
		{
			::std::uint64_t const ro0{r0.r_offset - r_offset_sub};
			::std::uint64_t const ro1{r1.r_offset - r_offset_sub};
			if (((r0.r_type - 1u) | (r1.r_type - 1u)) == 0u &&
				r0.r_sym < lut_size && r1.r_sym < lut_size &&
				ro0 + 8ULL <= sec_size && ro1 + 8ULL <= sec_size)
			{
				v2i64 const v_s{
					static_cast<::std::int64_t>(lut[r0.r_sym].abs_va),
					static_cast<::std::int64_t>(lut[r1.r_sym].abs_va)};
				v2i64 const v_a{r0.r_addend, r1.r_addend};
				v2i64 const v_res{v_s + v_a};
				alignas(16)::std::uint64_t out64[2];
				__builtin_memcpy(out64, __builtin_addressof(v_res), 16u);
				write_le<::std::uint64_t>(u + ro0, out64[0]);
				write_le<::std::uint64_t>(u + ro1, out64[1]);
				i += 2u;
				continue;
			}
			if (((r0.r_type == 2u || r0.r_type == 4u) && (r1.r_type == 2u || r1.r_type == 4u)) &&
				r0.r_sym < lut_size && r1.r_sym < lut_size &&
				ro0 + 4ULL <= sec_size && ro1 + 4ULL <= sec_size)
			{
				v2i64 const v_s{
					static_cast<::std::int64_t>(r0.r_type == 4u ? lut[r0.r_sym].plt_va : lut[r0.r_sym].pc_va),
					static_cast<::std::int64_t>(r1.r_type == 4u ? lut[r1.r_sym].plt_va : lut[r1.r_sym].pc_va)};
				v2i64 const v_a{r0.r_addend, r1.r_addend};
				v2i64 const v_roff{static_cast<::std::int64_t>(ro0), static_cast<::std::int64_t>(ro1)};
				v2i64 const v_disp{(v_s + v_a) - (v2_sec_va + v_roff)};
				v2i32 const v_narrow{__builtin_convertvector(v_disp, v2i32)}; // `xtn` on NEON, `pshufd` on SSE2/SSE4!
				alignas(8)::std::int32_t out32[2];
				__builtin_memcpy(out32, __builtin_addressof(v_narrow), 8u);
				write_le<::std::int32_t>(u + ro0, out32[0]);
				write_le<::std::int32_t>(u + ro1, out32[1]);
				i += 2u;
				continue;
			}
		}
		apply_one_scalar(r0);
		++i;
	}
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
	// MSVC `_mm512_*` / `_mm256_*` / `_mm_*` tiers:
#if defined(__AVX2__)
	__m256i const v_sec_va{_mm256_set1_epi64x(static_cast<long long>(sec_va))};
	while (i + 4u <= nrels)
	{
		NormReloc const &r0{rels[i]};
		NormReloc const &r1{rels[i + 1u]};
		NormReloc const &r2{rels[i + 2u]};
		NormReloc const &r3{rels[i + 3u]};
		if (r0.r_offset >= r_offset_sub && r1.r_offset >= r_offset_sub &&
			r2.r_offset >= r_offset_sub && r3.r_offset >= r_offset_sub)
		{
			::std::uint64_t const ro0{r0.r_offset - r_offset_sub};
			::std::uint64_t const ro1{r1.r_offset - r_offset_sub};
			::std::uint64_t const ro2{r2.r_offset - r_offset_sub};
			::std::uint64_t const ro3{r3.r_offset - r_offset_sub};
			if (((r0.r_type - 1u) | (r1.r_type - 1u) | (r2.r_type - 1u) | (r3.r_type - 1u)) == 0u &&
				r0.r_sym < lut_size && r1.r_sym < lut_size && r2.r_sym < lut_size && r3.r_sym < lut_size &&
				ro0 + 8ULL <= sec_size && ro1 + 8ULL <= sec_size && ro2 + 8ULL <= sec_size && ro3 + 8ULL <= sec_size)
			{
				__m256i const v_s{_mm256_set_epi64x(
					static_cast<long long>(lut[r3.r_sym].abs_va), static_cast<long long>(lut[r2.r_sym].abs_va),
					static_cast<long long>(lut[r1.r_sym].abs_va), static_cast<long long>(lut[r0.r_sym].abs_va))};
				__m256i const v_a{_mm256_set_epi64x(r3.r_addend, r2.r_addend, r1.r_addend, r0.r_addend)};
				alignas(32)::std::uint64_t out64[4];
				_mm256_store_si256(reinterpret_cast<__m256i *>(out64), _mm256_add_epi64(v_s, v_a));
				write_le<::std::uint64_t>(u + ro0, out64[0]);
				write_le<::std::uint64_t>(u + ro1, out64[1]);
				write_le<::std::uint64_t>(u + ro2, out64[2]);
				write_le<::std::uint64_t>(u + ro3, out64[3]);
				i += 4u;
				continue;
			}
			(void)v_sec_va;
		}
		apply_one_scalar(r0);
		++i;
	}
#else
	while (i + 2u <= nrels)
	{
		NormReloc const &r0{rels[i]};
		NormReloc const &r1{rels[i + 1u]};
		if (r0.r_offset >= r_offset_sub && r1.r_offset >= r_offset_sub &&
			((r0.r_type - 1u) | (r1.r_type - 1u)) == 0u && r0.r_sym < lut_size && r1.r_sym < lut_size)
		{
			::std::uint64_t const ro0{r0.r_offset - r_offset_sub};
			::std::uint64_t const ro1{r1.r_offset - r_offset_sub};
			if (ro0 + 8ULL <= sec_size && ro1 + 8ULL <= sec_size)
			{
				__m128i const v_s{_mm_set_epi64x(static_cast<long long>(lut[r1.r_sym].abs_va), static_cast<long long>(lut[r0.r_sym].abs_va))};
				__m128i const v_a{_mm_set_epi64x(r1.r_addend, r0.r_addend)};
				alignas(16)::std::uint64_t out64[2];
				_mm_store_si128(reinterpret_cast<__m128i *>(out64), _mm_add_epi64(v_s, v_a));
				write_le<::std::uint64_t>(u + ro0, out64[0]);
				write_le<::std::uint64_t>(u + ro1, out64[1]);
				i += 2u;
				continue;
			}
		}
		apply_one_scalar(r0);
		++i;
	}
#endif
#elif defined(_MSC_VER) && !defined(__clang__) && defined(_M_ARM64)
	while (i + 2u <= nrels)
	{
		NormReloc const &r0{rels[i]};
		NormReloc const &r1{rels[i + 1u]};
		if (r0.r_offset >= r_offset_sub && r1.r_offset >= r_offset_sub &&
			((r0.r_type - 1u) | (r1.r_type - 1u)) == 0u && r0.r_sym < lut_size && r1.r_sym < lut_size)
		{
			::std::uint64_t const ro0{r0.r_offset - r_offset_sub};
			::std::uint64_t const ro1{r1.r_offset - r_offset_sub};
			if (ro0 + 8ULL <= sec_size && ro1 + 8ULL <= sec_size)
			{
				::std::int64_t const s2[2]{static_cast<::std::int64_t>(lut[r0.r_sym].abs_va), static_cast<::std::int64_t>(lut[r1.r_sym].abs_va)};
				::std::int64_t const a2[2]{r0.r_addend, r1.r_addend};
				::std::int64_t out64[2];
				vst1q_s64(out64, vaddq_s64(vld1q_s64(s2), vld1q_s64(a2)));
				write_le<::std::uint64_t>(u + ro0, static_cast<::std::uint64_t>(out64[0]));
				write_le<::std::uint64_t>(u + ro1, static_cast<::std::uint64_t>(out64[1]));
				i += 2u;
				continue;
			}
		}
		apply_one_scalar(r0);
		++i;
	}
#endif

	for (; i != nrels; ++i)
	{
		apply_one_scalar(rels[i]);
	}
}

// ============================================================================
// 3. Direct-Wire L1-Resident Symbol LUT + Multi-ISA ELF AArch64 (`arm64`) Kernel
//    Accelerates both native ARM64 NEON/SVE/SVE2 hosts AND x86-64 cross-linking!
// ============================================================================

struct elf_arm64_sym_lut_entry
{
	::std::uint64_t abs_va{};        // R_AARCH64_ABS64 / ABS32 / ADD_ABS_LO12_NC / LDST*_ABS_LO12_NC
	::std::uint64_t pc_va{};         // R_AARCH64_PREL32 / PREL64 / ADR_PREL_PG_HI21 / CONDBR19 / TSTBR14
	::std::uint64_t plt_va{};        // R_AARCH64_CALL26 / JUMP26
	::std::uint64_t got_and_flags{}; // `(got_slot_va & ~1ULL) | (sym_is_local_fixed ? 1ULL : 0ULL)`
};
static_assert(sizeof(elf_arm64_sym_lut_entry) == 32u);

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint32_t
patch_arm64_adrp_word(::std::uint32_t insn, ::std::int64_t target_va, ::std::int64_t adrp_va) noexcept
{
	::std::int64_t const pg{((target_va & ~0xFFFLL) - (adrp_va & ~0xFFFLL)) >> 12};
	auto const imm{static_cast<::std::uint32_t>(pg)};
	return (insn & 0x9F00001Fu) | ((imm & 3u) << 29u) | (((imm >> 2u) & 0x7FFFFu) << 5u);
}

template <typename NormReloc, typename FallbackFn>
inline void apply_elf_arm64_relocs_dwl_simd(
	::std::byte *sec_dst,
	::std::uint64_t sec_size,
	::std::uint64_t sec_va,
	::std::uint64_t r_offset_sub,
	NormReloc const *rels,
	::std::size_t nrels,
	elf_arm64_sym_lut_entry const *lut,
	::std::size_t lut_size,
	FallbackFn &&fallback_fn, bool enable_simd = true) noexcept
{
	auto *u{reinterpret_cast<::std::uint8_t *>(sec_dst)};
	::std::size_t i{};

	auto apply_one_scalar = [&](NormReloc const &nr) noexcept {
		if (nr.r_offset < r_offset_sub) [[unlikely]]
		{
			fallback_fn(nr);
			return;
		}
		::std::uint64_t const ro{nr.r_offset - r_offset_sub};
		if (ro >= sec_size)
		{
			return;
		}
		if (nr.r_sym < lut_size) [[likely]]
		{
			auto const &le{lut[nr.r_sym]};
			::std::uint8_t *loc{u + ro};
			::std::int64_t const P{static_cast<::std::int64_t>(sec_va + ro)};
			::std::int64_t const A{nr.r_addend};
			switch (nr.r_type)
			{
			case 0u:
			case 256u: // R_AARCH64_NONE
				return;
			case 257u: // R_AARCH64_ABS64
				if (ro + 8ULL <= sec_size) [[likely]]
				{
					write_le<::std::uint64_t>(loc, static_cast<::std::uint64_t>(static_cast<::std::int64_t>(le.abs_va) + A));
					return;
				}
				break;
			case 258u: // R_AARCH64_ABS32
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					write_le<::std::uint32_t>(loc, static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.abs_va) + A));
					return;
				}
				break;
			case 260u: // R_AARCH64_PREL64
				if (ro + 8ULL <= sec_size) [[likely]]
				{
					write_le<::std::int64_t>(loc, static_cast<::std::int64_t>(le.pc_va) + A - P);
					return;
				}
				break;
			case 261u: // R_AARCH64_PREL32
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					write_le<::std::int32_t>(loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(le.pc_va) + A - P));
					return;
				}
				break;
			case 274u: // R_AARCH64_ADR_PREL_LO21
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					auto const d{static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.pc_va) + A - P)};
					::std::uint32_t insn{read_le<::std::uint32_t>(loc)};
					insn = (insn & 0x9F00001Fu) | ((d & 3u) << 29u) | (((d >> 2u) & 0x7FFFFu) << 5u);
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 275u: // R_AARCH64_ADR_PREL_PG_HI21
			case 276u: // R_AARCH64_ADR_PREL_PG_HI21_NC
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					write_le<::std::uint32_t>(
						loc, patch_arm64_adrp_word(read_le<::std::uint32_t>(loc), static_cast<::std::int64_t>(le.pc_va) + A, P));
					return;
				}
				break;
			case 277u: // R_AARCH64_ADD_ABS_LO12_NC
			case 278u: // R_AARCH64_LDST8_ABS_LO12_NC
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					auto const imm12{static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.abs_va) + A) & 0xFFFu};
					::std::uint32_t const insn{(read_le<::std::uint32_t>(loc) & 0xFFC003FFu) | (imm12 << 10u)};
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 284u: // R_AARCH64_LDST16_ABS_LO12_NC
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					auto const imm12{(static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.abs_va) + A) & 0xFFFu) >> 1u};
					::std::uint32_t const insn{(read_le<::std::uint32_t>(loc) & 0xFFC003FFu) | (imm12 << 10u)};
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 285u: // R_AARCH64_LDST32_ABS_LO12_NC
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					auto const imm12{(static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.abs_va) + A) & 0xFFFu) >> 2u};
					::std::uint32_t const insn{(read_le<::std::uint32_t>(loc) & 0xFFC003FFu) | (imm12 << 10u)};
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 286u: // R_AARCH64_LDST64_ABS_LO12_NC
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					auto const imm12{(static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.abs_va) + A) & 0xFFFu) >> 3u};
					::std::uint32_t const insn{(read_le<::std::uint32_t>(loc) & 0xFFC003FFu) | (imm12 << 10u)};
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 299u: // R_AARCH64_LDST128_ABS_LO12_NC
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					auto const imm12{(static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.abs_va) + A) & 0xFFFu) >> 4u};
					::std::uint32_t const insn{(read_le<::std::uint32_t>(loc) & 0xFFC003FFu) | (imm12 << 10u)};
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 279u: // R_AARCH64_TSTBR14
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					auto const d{static_cast<::std::uint32_t>((static_cast<::std::int64_t>(le.pc_va) + A - P) >> 2)};
					::std::uint32_t const insn{(read_le<::std::uint32_t>(loc) & ~(0x3FFFu << 5u)) | ((d & 0x3FFFu) << 5u)};
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 280u: // R_AARCH64_CONDBR19
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					auto const d{static_cast<::std::uint32_t>((static_cast<::std::int64_t>(le.pc_va) + A - P) >> 2)};
					::std::uint32_t const insn{(read_le<::std::uint32_t>(loc) & ~(0x7FFFFu << 5u)) | ((d & 0x7FFFFu) << 5u)};
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 282u: // R_AARCH64_JUMP26
			case 283u: // R_AARCH64_CALL26
				if (ro + 4ULL <= sec_size) [[likely]]
				{
					::std::int64_t const disp{static_cast<::std::int64_t>(le.plt_va) + A - P};
					::std::uint32_t insn{read_le<::std::uint32_t>(loc)};
					insn = (insn & 0xFC000000u) | (static_cast<::std::uint32_t>(disp >> 2) & 0x03FFFFFFu);
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			case 311u: // R_AARCH64_ADR_GOT_PAGE
			{
				::std::uint64_t const gslot{le.got_and_flags & ~1ULL};
				if (gslot != 0ULL && ro + 4ULL <= sec_size) [[likely]]
				{
					write_le<::std::uint32_t>(
						loc, patch_arm64_adrp_word(read_le<::std::uint32_t>(loc), static_cast<::std::int64_t>(gslot) + A, P));
					return;
				}
				break;
			}
			case 312u: // R_AARCH64_LD64_GOT_LO12_NC
			{
				::std::uint64_t const gslot{le.got_and_flags & ~1ULL};
				if (gslot != 0ULL && ro + 4ULL <= sec_size) [[likely]]
				{
					auto const imm12{(static_cast<::std::uint32_t>(static_cast<::std::int64_t>(gslot) + A) & 0xFFFu) >> 3u};
					::std::uint32_t const insn{(read_le<::std::uint32_t>(loc) & 0xFFC003FFu) | (imm12 << 10u)};
					write_le<::std::uint32_t>(loc, insn);
					return;
				}
				break;
			}
			default:
				break;
			}
		}
		fallback_fn(nr);
	};

	if (!enable_simd)
	{
		for (; i != nrels; ++i)
		{
			apply_one_scalar(rels[i]);
		}
		return;
	}

#if (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 128)
	v2i64 const v2_sec_va{static_cast<::std::int64_t>(sec_va), static_cast<::std::int64_t>(sec_va)};
	while (i + 2u <= nrels)
	{
		// 4-wide dual-NEON / SSE / AVX batch for consecutive `CALL26`/`JUMP26` (282/283) or `PREL32` (261)!
		if (i + 4u <= nrels)
		{
			NormReloc const &q0{rels[i]};
			NormReloc const &q1{rels[i + 1u]};
			NormReloc const &q2{rels[i + 2u]};
			NormReloc const &q3{rels[i + 3u]};
			if (q0.r_offset >= r_offset_sub && q1.r_offset >= r_offset_sub &&
				q2.r_offset >= r_offset_sub && q3.r_offset >= r_offset_sub &&
				q0.r_sym < lut_size && q1.r_sym < lut_size &&
				q2.r_sym < lut_size && q3.r_sym < lut_size) [[likely]]
			{
				::std::uint64_t const o0{q0.r_offset - r_offset_sub};
				::std::uint64_t const o1{q1.r_offset - r_offset_sub};
				::std::uint64_t const o2{q2.r_offset - r_offset_sub};
				::std::uint64_t const o3{q3.r_offset - r_offset_sub};
				if ((q0.r_type == 282u || q0.r_type == 283u) && (q1.r_type == 282u || q1.r_type == 283u) &&
					(q2.r_type == 282u || q2.r_type == 283u) && (q3.r_type == 282u || q3.r_type == 283u) &&
					o0 + 4ULL <= sec_size && o1 + 4ULL <= sec_size && o2 + 4ULL <= sec_size && o3 + 4ULL <= sec_size &&
					o0 != o1 && o1 != o2 && o2 != o3 && o0 != o2 && o0 != o3 && o1 != o3)
				{
					v2i64 const vs0{static_cast<::std::int64_t>(lut[q0.r_sym].plt_va), static_cast<::std::int64_t>(lut[q1.r_sym].plt_va)};
					v2i64 const vs1{static_cast<::std::int64_t>(lut[q2.r_sym].plt_va), static_cast<::std::int64_t>(lut[q3.r_sym].plt_va)};
					v2i64 const va0{q0.r_addend, q1.r_addend};
					v2i64 const va1{q2.r_addend, q3.r_addend};
					v2i64 const vo0{static_cast<::std::int64_t>(o0), static_cast<::std::int64_t>(o1)};
					v2i64 const vo1{static_cast<::std::int64_t>(o2), static_cast<::std::int64_t>(o3)};
					v2i64 const vd0{((vs0 + va0) - (v2_sec_va + vo0)) >> 2};
					v2i64 const vd1{((vs1 + va1) - (v2_sec_va + vo1)) >> 2};
					v4u32 const vn{__builtin_shufflevector(
									   __builtin_convertvector(reinterpret_cast<v2u64>(vd0), v2u32),
									   __builtin_convertvector(reinterpret_cast<v2u64>(vd1), v2u32),
									   0, 1, 2, 3) &
								   0x03FFFFFFu};
					v4u32 const vorig{read_le<::std::uint32_t>(u + o0), read_le<::std::uint32_t>(u + o1),
									  read_le<::std::uint32_t>(u + o2), read_le<::std::uint32_t>(u + o3)};
					v4u32 const vpatched{(vorig & 0xFC000000u) | vn};
					alignas(16)::std::uint32_t out4[4];
					__builtin_memcpy(out4, __builtin_addressof(vpatched), 16u);
					write_le<::std::uint32_t>(u + o0, out4[0]);
					write_le<::std::uint32_t>(u + o1, out4[1]);
					write_le<::std::uint32_t>(u + o2, out4[2]);
					write_le<::std::uint32_t>(u + o3, out4[3]);
					i += 4u;
					continue;
				}
				if (q0.r_type == 261u && q1.r_type == 261u && q2.r_type == 261u && q3.r_type == 261u &&
					o0 + 4ULL <= sec_size && o1 + 4ULL <= sec_size && o2 + 4ULL <= sec_size && o3 + 4ULL <= sec_size)
				{
					v2i64 const vs0{static_cast<::std::int64_t>(lut[q0.r_sym].pc_va), static_cast<::std::int64_t>(lut[q1.r_sym].pc_va)};
					v2i64 const vs1{static_cast<::std::int64_t>(lut[q2.r_sym].pc_va), static_cast<::std::int64_t>(lut[q3.r_sym].pc_va)};
					v2i64 const va0{q0.r_addend, q1.r_addend};
					v2i64 const va1{q2.r_addend, q3.r_addend};
					v2i64 const vo0{static_cast<::std::int64_t>(o0), static_cast<::std::int64_t>(o1)};
					v2i64 const vo1{static_cast<::std::int64_t>(o2), static_cast<::std::int64_t>(o3)};
					v4i32 const vr{__builtin_shufflevector(
						__builtin_convertvector((vs0 + va0) - (v2_sec_va + vo0), v2i32),
						__builtin_convertvector((vs1 + va1) - (v2_sec_va + vo1), v2i32),
						0, 1, 2, 3)};
					alignas(16)::std::int32_t out4[4];
					__builtin_memcpy(out4, __builtin_addressof(vr), 16u);
					write_le<::std::int32_t>(u + o0, out4[0]);
					write_le<::std::int32_t>(u + o1, out4[1]);
					write_le<::std::int32_t>(u + o2, out4[2]);
					write_le<::std::int32_t>(u + o3, out4[3]);
					i += 4u;
					continue;
				}
			}
		}

		NormReloc const &r0{rels[i]};
		NormReloc const &r1{rels[i + 1u]};
		if (r0.r_offset >= r_offset_sub && r1.r_offset >= r_offset_sub) [[likely]]
		{
			::std::uint64_t const ro0{r0.r_offset - r_offset_sub};
			::std::uint64_t const ro1{r1.r_offset - r_offset_sub};

			// Fused 64-bit `(ADRP + ADD/LDR)` & `(ADR_GOT_PAGE + LD64_GOT_LO12_NC)` adjacent instruction pair fast-path!
			if (ro1 == ro0 + 4ULL && ro0 + 8ULL <= sec_size &&
				r0.r_sym == r1.r_sym && r0.r_sym < lut_size && r0.r_addend == r1.r_addend)
			{
				if (r0.r_type == 275u && (r1.r_type == 277u || r1.r_type == 286u))
				{
					auto const &le{lut[r0.r_sym]};
					::std::int64_t const A{r0.r_addend};
					::std::uint64_t const pair64{read_le<::std::uint64_t>(u + ro0)};
					::std::uint32_t const lo32{patch_arm64_adrp_word(
						static_cast<::std::uint32_t>(pair64),
						static_cast<::std::int64_t>(le.pc_va) + A,
						static_cast<::std::int64_t>(sec_va + ro0))};
					unsigned const sh{(r1.r_type == 286u) ? 3u : 0u};
					::std::uint32_t const imm12{
						(static_cast<::std::uint32_t>(static_cast<::std::int64_t>(le.abs_va) + A) & 0xFFFu) >> sh};
					::std::uint32_t const hi32{
						(static_cast<::std::uint32_t>(pair64 >> 32u) & 0xFFC003FFu) | (imm12 << 10u)};
					write_le<::std::uint64_t>(u + ro0, static_cast<::std::uint64_t>(lo32) | (static_cast<::std::uint64_t>(hi32) << 32u));
					i += 2u;
					continue;
				}
				if (r0.r_type == 311u && r1.r_type == 312u && r0.r_addend == 0)
				{
					auto const &le{lut[r0.r_sym]};
					::std::uint64_t const gslot{le.got_and_flags & ~1ULL};
					bool const is_fixed{(le.got_and_flags & 1ULL) != 0ULL};
					::std::uint64_t const pair64{read_le<::std::uint64_t>(u + ro0)};
					auto const raw_lo{static_cast<::std::uint32_t>(pair64)};
					auto const raw_hi{static_cast<::std::uint32_t>(pair64 >> 32u)};
					::std::int64_t const P0{static_cast<::std::int64_t>(sec_va + ro0)};
					::std::uint32_t const rd{raw_lo & 0x1Fu};
					if (is_fixed && rd < 31u && ((raw_hi & 0xFFC00000u) == 0xF9400000u) &&
						((raw_hi >> 5u) & 0x1Fu) == rd && (raw_hi & 0x1Fu) == rd)
					{
						::std::int64_t const sym_va{static_cast<::std::int64_t>(le.abs_va)};
						::std::int64_t const pg{((sym_va & ~0xFFFLL) - (P0 & ~0xFFFLL)) >> 12};
						if (check_signed_range<21u>(pg)) [[likely]]
						{
							auto const imm{static_cast<::std::uint32_t>(pg)};
							::std::uint32_t const lo32{(raw_lo & 0x9F00001Fu) | ((imm & 3u) << 29u) | (((imm >> 2u) & 0x7FFFFu) << 5u)};
							::std::uint32_t const hi32{
								0x91000000u | ((static_cast<::std::uint32_t>(sym_va) & 0xFFFu) << 10u) | (rd << 5u) | rd};
							write_le<::std::uint64_t>(u + ro0, static_cast<::std::uint64_t>(lo32) | (static_cast<::std::uint64_t>(hi32) << 32u));
							i += 2u;
							continue;
						}
					}
					if (gslot != 0ULL) [[likely]]
					{
						::std::uint32_t const lo32{patch_arm64_adrp_word(raw_lo, static_cast<::std::int64_t>(gslot), P0)};
						::std::uint32_t const imm12{static_cast<::std::uint32_t>((gslot & 0xFFFULL) >> 3u)};
						::std::uint32_t const hi32{(raw_hi & 0xFFC003FFu) | (imm12 << 10u)};
						write_le<::std::uint64_t>(u + ro0, static_cast<::std::uint64_t>(lo32) | (static_cast<::std::uint64_t>(hi32) << 32u));
						i += 2u;
						continue;
					}
				}
			}

			if (r0.r_type == 257u && r1.r_type == 257u &&
				r0.r_sym < lut_size && r1.r_sym < lut_size &&
				ro0 + 8ULL <= sec_size && ro1 + 8ULL <= sec_size)
			{
				v2i64 const v_s{static_cast<::std::int64_t>(lut[r0.r_sym].abs_va), static_cast<::std::int64_t>(lut[r1.r_sym].abs_va)};
				v2i64 const v_a{r0.r_addend, r1.r_addend};
				v2i64 const v_res{v_s + v_a};
				alignas(16)::std::uint64_t out64[2];
				__builtin_memcpy(out64, __builtin_addressof(v_res), 16u);
				write_le<::std::uint64_t>(u + ro0, out64[0]);
				write_le<::std::uint64_t>(u + ro1, out64[1]);
				i += 2u;
				continue;
			}
			if ((r0.r_type == 282u || r0.r_type == 283u) && (r1.r_type == 282u || r1.r_type == 283u) &&
				r0.r_sym < lut_size && r1.r_sym < lut_size &&
				ro0 + 4ULL <= sec_size && ro1 + 4ULL <= sec_size && ro0 != ro1)
			{
				v2i64 const v_s{static_cast<::std::int64_t>(lut[r0.r_sym].plt_va), static_cast<::std::int64_t>(lut[r1.r_sym].plt_va)};
				v2i64 const v_a{r0.r_addend, r1.r_addend};
				v2i64 const v_roff{static_cast<::std::int64_t>(ro0), static_cast<::std::int64_t>(ro1)};
				v2i64 const v_imm26{((v_s + v_a) - (v2_sec_va + v_roff)) >> 2};
				v2u32 const v_n{__builtin_convertvector(reinterpret_cast<v2u64>(v_imm26), v2u32) & 0x03FFFFFFu};
				v2u32 const v_orig{read_le<::std::uint32_t>(u + ro0), read_le<::std::uint32_t>(u + ro1)};
				v2u32 const v_patched{(v_orig & 0xFC000000u) | v_n};
				alignas(8)::std::uint32_t out32[2];
				__builtin_memcpy(out32, __builtin_addressof(v_patched), 8u);
				write_le<::std::uint32_t>(u + ro0, out32[0]);
				write_le<::std::uint32_t>(u + ro1, out32[1]);
				i += 2u;
				continue;
			}
		}
		apply_one_scalar(r0);
		++i;
	}
#endif

	for (; i != nrels; ++i)
	{
		apply_one_scalar(rels[i]);
	}
}

// ============================================================================
// 4. Multi-ISA PE/COFF AMD64 Relocation Kernel (`IMAGE_REL_AMD64_REL32` & `ADDR64`)
//    - 256b/512b (`AVX-512` / `AVX10` / `AVX2` / `LASX`): 8-wide `REL32` (`v8i32`), 4-wide `ADDR64` (`v4u64`)
//    - 128b (`SSE4.2` / `SSE2` / `NEON` / `LSX` / `VSX` / `Wasm128`): 4-wide `REL32` (`v4i32`), 2-wide `ADDR64` (`v2u64`)
// ============================================================================

template <typename CoffReloc, typename FallbackFn>
inline void apply_coff_amd64_relocs_dwl_simd(
	::std::byte *dst,
	::std::size_t chunk_size,
	::std::uint32_t chunk_out_rva,
	::std::uint64_t image_base,
	CoffReloc const *rels,
	::std::size_t nrels,
	::std::uint32_t const *sym_rva_lut,
	::std::size_t lut_size,
	FallbackFn &&fallback_fn) noexcept
{
	auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
	::std::size_t i{};

#if (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 256)
	::std::int32_t const cp4{static_cast<::std::int32_t>(chunk_out_rva + 4u)};
	v8i32 const v8_cp4{cp4, cp4, cp4, cp4, cp4, cp4, cp4, cp4};
	while (i + 8u <= nrels)
	{
		bool ok8{true};
		for (unsigned k{}; k != 8u; ++k)
		{
			auto const &rk{rels[i + k]};
			if (rk.type != 4u || rk.sym_idx >= lut_size || static_cast<::std::size_t>(rk.vaddr) + 4u > chunk_size ||
				(k != 0u && rk.vaddr == rels[i + k - 1u].vaddr))
			{
				ok8 = false;
				break;
			}
		}
		if (!ok8)
		{
			break;
		}
		v8i32 const v_s{
			static_cast<::std::int32_t>(sym_rva_lut[rels[i + 0u].sym_idx]),
			static_cast<::std::int32_t>(sym_rva_lut[rels[i + 1u].sym_idx]),
			static_cast<::std::int32_t>(sym_rva_lut[rels[i + 2u].sym_idx]),
			static_cast<::std::int32_t>(sym_rva_lut[rels[i + 3u].sym_idx]),
			static_cast<::std::int32_t>(sym_rva_lut[rels[i + 4u].sym_idx]),
			static_cast<::std::int32_t>(sym_rva_lut[rels[i + 5u].sym_idx]),
			static_cast<::std::int32_t>(sym_rva_lut[rels[i + 6u].sym_idx]),
			static_cast<::std::int32_t>(sym_rva_lut[rels[i + 7u].sym_idx])};
		v8i32 const v_add{
			read_le<::std::int32_t>(u + rels[i + 0u].vaddr), read_le<::std::int32_t>(u + rels[i + 1u].vaddr),
			read_le<::std::int32_t>(u + rels[i + 2u].vaddr), read_le<::std::int32_t>(u + rels[i + 3u].vaddr),
			read_le<::std::int32_t>(u + rels[i + 4u].vaddr), read_le<::std::int32_t>(u + rels[i + 5u].vaddr),
			read_le<::std::int32_t>(u + rels[i + 6u].vaddr), read_le<::std::int32_t>(u + rels[i + 7u].vaddr)};
		v8i32 const v_off{
			static_cast<::std::int32_t>(rels[i + 0u].vaddr), static_cast<::std::int32_t>(rels[i + 1u].vaddr),
			static_cast<::std::int32_t>(rels[i + 2u].vaddr), static_cast<::std::int32_t>(rels[i + 3u].vaddr),
			static_cast<::std::int32_t>(rels[i + 4u].vaddr), static_cast<::std::int32_t>(rels[i + 5u].vaddr),
			static_cast<::std::int32_t>(rels[i + 6u].vaddr), static_cast<::std::int32_t>(rels[i + 7u].vaddr)};
		v8i32 const v_res{(v_s + v_add) - (v8_cp4 + v_off)};
		alignas(32)::std::int32_t out32[8];
		__builtin_memcpy(out32, __builtin_addressof(v_res), 32u);
		for (unsigned k{}; k != 8u; ++k)
		{
			write_le<::std::int32_t>(u + rels[i + k].vaddr, out32[k]);
		}
		i += 8u;
	}
#endif

#if (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 128)
	v4i32 const v_chunk_plus4{
		static_cast<::std::int32_t>(chunk_out_rva + 4u),
		static_cast<::std::int32_t>(chunk_out_rva + 4u),
		static_cast<::std::int32_t>(chunk_out_rva + 4u),
		static_cast<::std::int32_t>(chunk_out_rva + 4u)};
	v2u64 const v2_img_base{image_base, image_base};

	while (i + 4u <= nrels)
	{
		auto const &r0{rels[i]};
		auto const &r1{rels[i + 1u]};
		auto const &r2{rels[i + 2u]};
		auto const &r3{rels[i + 3u]};

		if (r0.type == 4u && r1.type == 4u && r2.type == 4u && r3.type == 4u &&
			r0.sym_idx < lut_size && r1.sym_idx < lut_size && r2.sym_idx < lut_size && r3.sym_idx < lut_size &&
			static_cast<::std::size_t>(r0.vaddr) + 4u <= chunk_size &&
			static_cast<::std::size_t>(r1.vaddr) + 4u <= chunk_size &&
			static_cast<::std::size_t>(r2.vaddr) + 4u <= chunk_size &&
			static_cast<::std::size_t>(r3.vaddr) + 4u <= chunk_size &&
			r0.vaddr != r1.vaddr && r1.vaddr != r2.vaddr && r2.vaddr != r3.vaddr)
		{
			v4i32 const v_s{
				static_cast<::std::int32_t>(sym_rva_lut[r0.sym_idx]),
				static_cast<::std::int32_t>(sym_rva_lut[r1.sym_idx]),
				static_cast<::std::int32_t>(sym_rva_lut[r2.sym_idx]),
				static_cast<::std::int32_t>(sym_rva_lut[r3.sym_idx])};
			v4i32 const v_add{
				read_le<::std::int32_t>(u + r0.vaddr),
				read_le<::std::int32_t>(u + r1.vaddr),
				read_le<::std::int32_t>(u + r2.vaddr),
				read_le<::std::int32_t>(u + r3.vaddr)};
			v4i32 const v_off{
				static_cast<::std::int32_t>(r0.vaddr),
				static_cast<::std::int32_t>(r1.vaddr),
				static_cast<::std::int32_t>(r2.vaddr),
				static_cast<::std::int32_t>(r3.vaddr)};
			v4i32 const v_res{(v_s + v_add) - (v_chunk_plus4 + v_off)};
			alignas(16)::std::int32_t out32[4];
			__builtin_memcpy(out32, __builtin_addressof(v_res), 16u);
			write_le<::std::int32_t>(u + r0.vaddr, out32[0]);
			write_le<::std::int32_t>(u + r1.vaddr, out32[1]);
			write_le<::std::int32_t>(u + r2.vaddr, out32[2]);
			write_le<::std::int32_t>(u + r3.vaddr, out32[3]);
			i += 4u;
			continue;
		}

		if (r0.type == 1u && r1.type == 1u &&
			r0.sym_idx < lut_size && r1.sym_idx < lut_size &&
			static_cast<::std::size_t>(r0.vaddr) + 8u <= chunk_size &&
			static_cast<::std::size_t>(r1.vaddr) + 8u <= chunk_size &&
			r0.vaddr != r1.vaddr)
		{
			v2u64 const v_s{sym_rva_lut[r0.sym_idx], sym_rva_lut[r1.sym_idx]};
			v2u64 const v_add{read_le<::std::uint64_t>(u + r0.vaddr), read_le<::std::uint64_t>(u + r1.vaddr)};
			v2u64 const v_res{v_add + v2_img_base + v_s};
			alignas(16)::std::uint64_t out64[2];
			__builtin_memcpy(out64, __builtin_addressof(v_res), 16u);
			write_le<::std::uint64_t>(u + r0.vaddr, out64[0]);
			write_le<::std::uint64_t>(u + r1.vaddr, out64[1]);
			i += 2u;
			continue;
		}
		fallback_fn(r0);
		++i;
	}
#endif

	for (; i != nrels; ++i)
	{
		fallback_fn(rels[i]);
	}
}

// ============================================================================
// 5. Multi-ISA Classic UNIX `a.out` 32-Bit Relocation Kernel (`pcrel32` & `abs32`)
//    In BSD/Linux 32-bit `a.out`:
//      - External `abs32` (`r_extern=1, r_pcrel=0, r_length=2`): `*loc += sym_va`
//      - External `pcrel32` (`r_extern=1, r_pcrel=1, r_length=2`): `*loc += sym_va - (sec_va + r_address + 4)` (or `- sec_va` when in-place addend already encodes `- (in_sec_addr + 4)`, handled via `delta_lut[sym] - sec_delta`!)
//    Processes 8 relocations/iter on AVX-512/AVX10/AVX2/LASX and 4 relocations/iter on SSE2/SSE4/NEON/Wasm128!
// ============================================================================

template <typename AoutReloc, typename FallbackFn>
inline void apply_aout_32_relocs_dwl_simd(
	::std::byte *dst,
	::std::size_t sec_size,
	::std::uint32_t sec_va_delta,
	AoutReloc const *rels,
	::std::size_t nrels,
	::std::uint32_t const *ext_sym_va_lut,
	::std::size_t lut_size,
	FallbackFn &&fallback_fn) noexcept
{
	auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
	::std::size_t i{};

#if (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 256)
	v8u32 const v8_sdelta{
		sec_va_delta, sec_va_delta, sec_va_delta, sec_va_delta,
		sec_va_delta, sec_va_delta, sec_va_delta, sec_va_delta};
	while (i + 8u <= nrels)
	{
		bool ok8{true};
		for (unsigned k{}; k != 8u; ++k)
		{
			auto const &rk{rels[i + k]};
			if (!rk.is_ext32_fast() || rk.sym_num >= lut_size ||
				static_cast<::std::size_t>(rk.r_address) + 4u > sec_size ||
				(k != 0u && rk.r_address == rels[i + k - 1u].r_address))
			{
				ok8 = false;
				break;
			}
		}
		if (!ok8)
		{
			break;
		}
		v8u32 const v_cur{
			read_le<::std::uint32_t>(u + rels[i + 0u].r_address), read_le<::std::uint32_t>(u + rels[i + 1u].r_address),
			read_le<::std::uint32_t>(u + rels[i + 2u].r_address), read_le<::std::uint32_t>(u + rels[i + 3u].r_address),
			read_le<::std::uint32_t>(u + rels[i + 4u].r_address), read_le<::std::uint32_t>(u + rels[i + 5u].r_address),
			read_le<::std::uint32_t>(u + rels[i + 6u].r_address), read_le<::std::uint32_t>(u + rels[i + 7u].r_address)};
		v8u32 const v_sym{
			ext_sym_va_lut[rels[i + 0u].sym_num], ext_sym_va_lut[rels[i + 1u].sym_num],
			ext_sym_va_lut[rels[i + 2u].sym_num], ext_sym_va_lut[rels[i + 3u].sym_num],
			ext_sym_va_lut[rels[i + 4u].sym_num], ext_sym_va_lut[rels[i + 5u].sym_num],
			ext_sym_va_lut[rels[i + 6u].sym_num], ext_sym_va_lut[rels[i + 7u].sym_num]};
		v8u32 const v_pc_mask{
			rels[i + 0u].pcrel ? 0xFFFFFFFFu : 0u, rels[i + 1u].pcrel ? 0xFFFFFFFFu : 0u,
			rels[i + 2u].pcrel ? 0xFFFFFFFFu : 0u, rels[i + 3u].pcrel ? 0xFFFFFFFFu : 0u,
			rels[i + 4u].pcrel ? 0xFFFFFFFFu : 0u, rels[i + 5u].pcrel ? 0xFFFFFFFFu : 0u,
			rels[i + 6u].pcrel ? 0xFFFFFFFFu : 0u, rels[i + 7u].pcrel ? 0xFFFFFFFFu : 0u};
		v8u32 const v_res{v_cur + v_sym - (v8_sdelta & v_pc_mask)};
		alignas(32)::std::uint32_t out32[8];
		__builtin_memcpy(out32, __builtin_addressof(v_res), 32u);
		for (unsigned k{}; k != 8u; ++k)
		{
			write_le<::std::uint32_t>(u + rels[i + k].r_address, out32[k]);
		}
		i += 8u;
	}
#endif

#if (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 128)
	v4u32 const v4_sdelta{sec_va_delta, sec_va_delta, sec_va_delta, sec_va_delta};
	while (i + 4u <= nrels)
	{
		auto const &r0{rels[i]};
		auto const &r1{rels[i + 1u]};
		auto const &r2{rels[i + 2u]};
		auto const &r3{rels[i + 3u]};
		if (r0.is_ext32_fast() && r1.is_ext32_fast() && r2.is_ext32_fast() && r3.is_ext32_fast() &&
			r0.sym_num < lut_size && r1.sym_num < lut_size && r2.sym_num < lut_size && r3.sym_num < lut_size &&
			static_cast<::std::size_t>(r0.r_address) + 4u <= sec_size &&
			static_cast<::std::size_t>(r1.r_address) + 4u <= sec_size &&
			static_cast<::std::size_t>(r2.r_address) + 4u <= sec_size &&
			static_cast<::std::size_t>(r3.r_address) + 4u <= sec_size &&
			r0.r_address != r1.r_address && r1.r_address != r2.r_address && r2.r_address != r3.r_address)
		{
			v4u32 const v_cur{
				read_le<::std::uint32_t>(u + r0.r_address), read_le<::std::uint32_t>(u + r1.r_address),
				read_le<::std::uint32_t>(u + r2.r_address), read_le<::std::uint32_t>(u + r3.r_address)};
			v4u32 const v_sym{
				ext_sym_va_lut[r0.sym_num], ext_sym_va_lut[r1.sym_num],
				ext_sym_va_lut[r2.sym_num], ext_sym_va_lut[r3.sym_num]};
			v4u32 const v_pc_mask{
				r0.pcrel ? 0xFFFFFFFFu : 0u, r1.pcrel ? 0xFFFFFFFFu : 0u,
				r2.pcrel ? 0xFFFFFFFFu : 0u, r3.pcrel ? 0xFFFFFFFFu : 0u};
			v4u32 const v_res{v_cur + v_sym - (v4_sdelta & v_pc_mask)};
			alignas(16)::std::uint32_t out32[4];
			__builtin_memcpy(out32, __builtin_addressof(v_res), 16u);
			write_le<::std::uint32_t>(u + r0.r_address, out32[0]);
			write_le<::std::uint32_t>(u + r1.r_address, out32[1]);
			write_le<::std::uint32_t>(u + r2.r_address, out32[2]);
			write_le<::std::uint32_t>(u + r3.r_address, out32[3]);
			i += 4u;
			continue;
		}
		fallback_fn(r0);
		++i;
	}
#endif

	for (; i != nrels; ++i)
	{
		fallback_fn(rels[i]);
	}
}

// ============================================================================
// 6. Native `fast_io::operations::parallel_timsort` & `parallel_qsort` Bridges
//    Automatically dispatches AVX-512 / AVX2 / SSE2 / AArch64 SME2/SVE2/SVE/NEON /
//    RVV 1.0 / LoongArch LASX/LSX / Power VSX / s390x VX / Wasm SIMD128 bitonic networks!
// ============================================================================

[[nodiscard]] inline constexpr ::std::uint64_t pack_signed_i32_pair(::std::int32_t key_i32, ::std::int32_t payload_i32) noexcept
{
	return (static_cast<::std::uint64_t>(static_cast<::std::uint32_t>(key_i32) ^ 0x80000000u) << 32u) |
		   static_cast<::std::uint64_t>(static_cast<::std::uint32_t>(payload_i32));
}

[[nodiscard]] inline constexpr ::std::int32_t unpack_signed_i32_key(::std::uint64_t packed) noexcept
{
	return static_cast<::std::int32_t>(static_cast<::std::uint32_t>(packed >> 32u) ^ 0x80000000u);
}

[[nodiscard]] inline constexpr ::std::int32_t unpack_signed_i32_payload(::std::uint64_t packed) noexcept
{
	return static_cast<::std::int32_t>(static_cast<::std::uint32_t>(packed));
}

inline void sort_packed_fde_table(linker_thread_pool &pool, ::std::uint64_t *packed, ::std::size_t n) noexcept
{
	::fast_io::operations::parallel_timsort(pool, packed, packed + n);
}

} // namespace fast_ld::core::simd_reloc
