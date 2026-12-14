#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "../core/arena_pool.h"
#include "../core/concurrent_symtab.h"
#include "../core/endian_simd.h"
#include "../core/hash_buildid.h"
#include "../core/input_engine.h"
#include "../core/leb128_zstd_zlib.h"
#include "../core/output_engine.h"
#include "../core/simd_reloc.h"
#include "elf_arch_traits.h"
#include "elf_cmdline.h"
#include "elf_types.h"

namespace fast_ld::elf
{

// ELF64 little-endian Rela layout. An ar member can start on a two-byte
// boundary even when its relocation section is aligned within the object.
// Tell the compiler that every field may require an unaligned load.
#pragma pack(push, 1)
struct normalized_reloc
{
	::std::uint64_t r_offset{};
	::std::uint32_t r_type{};
	::std::uint32_t r_sym{};
	::std::int64_t r_addend{};
};
#pragma pack(pop)
static_assert(sizeof(normalized_reloc) == 24u && alignof(normalized_reloc) == 1u);
static_assert(offsetof(normalized_reloc, r_type) == 8u && offsetof(normalized_reloc, r_sym) == 12u &&
			  offsetof(normalized_reloc, r_addend) == 16u);

struct eh_cie_piece
{
	::std::uint32_t input_off{};
	::std::uint32_t length{}; // total bytes including 4-byte length field
	::std::uint64_t output_off{};
	::std::uint32_t reloc_begin{0xFFFFFFFFu};
	::std::uint32_t reloc_count{};
	::std::uint8_t fde_ptr_enc{};
	bool gc_scanned{};
};

struct eh_fde_piece
{
	::std::uint32_t input_off{};
	::std::uint32_t length{}; // total bytes including 4-byte length field
	::std::uint32_t cie_idx{};
	::std::uint32_t target_isec{0xFFFFFFFFu};
	::std::uint32_t reloc_begin{0xFFFFFFFFu};
	::std::uint32_t reloc_count{};
	::std::uint64_t output_off{};
	bool alive{true};
	bool gc_scanned{};
};

struct debug_string_map;

struct elf_input_section
{
	::std::uint32_t file_id{};
	::std::uint32_t sec_idx{};
	::std::string_view name{};
	::std::uint32_t sh_type{};
	::std::uint64_t sh_flags{};
	::std::uint64_t sh_size{};
	::std::uint64_t sh_addralign{1u};
	::std::uint64_t sh_entsize{};
	::std::uint32_t sh_link{};
	::std::uint32_t sh_info{};
	::std::byte const *data{};
	::fast_ld::core::arena_span<normalized_reloc const> relocs{};

	// Layout & GC/ICF state:
	movable_atomic<bool> alive{true};
	bool is_comdat_discarded{};
	bool is_eh_frame{};
	bool has_string_relocs{};
	::std::int8_t debug_tombstone{};
	debug_string_map const *merged_strings{};
	::std::uint32_t icf_leader_file{0xFFFFFFFFu};
	::std::uint32_t icf_leader_sec{0xFFFFFFFFu};
	::std::uint32_t out_sec_idx{0xFFFFFFFFu};
	::std::uint64_t out_sec_offset{};
	::std::uint64_t out_vaddr{};

	// Split `.eh_frame` records when `is_eh_frame == true`:
	::fast_ld::core::arena_span<eh_cie_piece> cies{};
	::fast_ld::core::arena_span<eh_fde_piece> fdes{};
};

enum class sym_origin_tier : ::std::uint8_t
{
	strong_obj = 1,
	common_obj = 2,
	weak_obj = 3,
	shared_dso = 4,
	lazy_archive = 5,
	linker_synth = 6,
	undefined = 7
};

inline constexpr ::std::uint32_t SYM_FLAG_REFERENCED{1u << 0u};
inline constexpr ::std::uint32_t SYM_FLAG_NEEDS_GOT{1u << 1u};
inline constexpr ::std::uint32_t SYM_FLAG_NEEDS_PLT{1u << 2u};
inline constexpr ::std::uint32_t SYM_FLAG_NEEDS_COPY{1u << 3u};
inline constexpr ::std::uint32_t SYM_FLAG_NEEDS_TLS_IE{1u << 4u};
inline constexpr ::std::uint32_t SYM_FLAG_NEEDS_TLS_GD{1u << 5u};
inline constexpr ::std::uint32_t SYM_FLAG_NEEDS_DYNSYM{1u << 6u};
inline constexpr ::std::uint32_t SYM_FLAG_EXPORT_DYN{1u << 7u};
inline constexpr ::std::uint32_t SYM_FLAG_LOCAL_VER{1u << 8u};
inline constexpr ::std::uint32_t SYM_FLAG_WRAP_TARGET{1u << 9u};
inline constexpr ::std::uint32_t SYM_FLAG_HAS_DUP_STRONG{1u << 10u};

struct elf_symbol_payload
{
	// Rank key: `(tier << 56) | (file_order << 24) | sym_index`. Smallest uint64_t wins via lock-free CAS!
	::std::atomic<::std::uint64_t> best_rank{static_cast<::std::uint64_t>(sym_origin_tier::undefined) << 56u};
	::std::uint64_t value{}; // Section-relative offset (in `.o`), alignment (`SHN_COMMON` pre-layout), or final VA!
	::std::uint64_t size{};
	::std::atomic<::std::uint32_t> flags{0u};
	::std::uint32_t file_id{0xFFFFFFFFu};
	::std::uint32_t sym_idx{0xFFFFFFFFu};
	::std::uint32_t sec_idx{0xFFFFFFFFu};

	// Synthetic table indices & versioning:
	::std::uint32_t got_idx{0xFFFFFFFFu};
	::std::uint32_t tls_ie_got_idx{0xFFFFFFFFu};
	::std::uint32_t tls_gd_got_idx{0xFFFFFFFFu};
	::std::uint32_t plt_idx{0xFFFFFFFFu};
	::std::uint32_t dynsym_idx{0u};
	::std::uint16_t ver_ndx{VER_NDX_GLOBAL_V};
	::std::uint16_t dso_verneed_ndx{VER_NDX_GLOBAL_V};

	// Finalized attributes:
	::std::atomic<::std::uint8_t> visibility{STV_DEFAULT_V};
	sym_origin_tier origin{sym_origin_tier::undefined};
	::std::uint8_t st_type{STT_NOTYPE_V};
	::std::uint8_t st_bind{STB_GLOBAL_V};
	bool has_copy_reloc{};
};

using elf_symtab_t = ::fast_ld::core::concurrent_symbol_table<elf_symbol_payload>;
using elf_sym_slot_t = typename elf_symtab_t::slot_type;

[[nodiscard]] inline constexpr ::std::uint64_t
make_sym_rank(sym_origin_tier tier, ::std::uint32_t file_order, ::std::uint32_t sym_idx) noexcept
{
	return (static_cast<::std::uint64_t>(tier) << 56u) |
		   ((static_cast<::std::uint64_t>(file_order) & 0x00FFFFFFULL) << 24u) |
		   (static_cast<::std::uint64_t>(sym_idx) & 0x00FFFFFFULL);
}

[[nodiscard]] inline constexpr sym_origin_tier unpack_rank_tier(::std::uint64_t rank) noexcept
{
	return static_cast<sym_origin_tier>(rank >> 56u);
}
[[nodiscard]] inline constexpr ::std::uint32_t unpack_rank_file(::std::uint64_t rank) noexcept
{
	return static_cast<::std::uint32_t>((rank >> 24u) & 0x00FFFFFFULL);
}
[[nodiscard]] inline constexpr ::std::uint32_t unpack_rank_sym(::std::uint64_t rank) noexcept
{
	return static_cast<::std::uint32_t>(rank & 0x00FFFFFFULL);
}

inline void merge_elf_visibility(::std::atomic<::std::uint8_t> &dst_vis, ::std::uint8_t new_vis) noexcept
{
	if (new_vis == STV_DEFAULT_V)
	{
		return;
	}
	// Restrictive order: INTERNAL(1) > HIDDEN(2) > PROTECTED(3) > DEFAULT(0)
	auto rank_v = [](::std::uint8_t v) constexpr noexcept -> unsigned {
		return v == STV_INTERNAL_V ? 3u : (v == STV_HIDDEN_V ? 2u : (v == STV_PROTECTED_V ? 1u : 0u));
	};
	::std::uint8_t cur{dst_vis.load(::std::memory_order_relaxed)};
	while (rank_v(new_vis) > rank_v(cur))
	{
		if (dst_vis.compare_exchange_weak(cur, new_vis, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
		{
			break;
		}
	}
}

struct local_or_global_sym_ref
{
	::std::string_view name{};
	::std::uint64_t hash{};
	::std::uint64_t prefix8{};
	mutable elf_sym_slot_t *global_slot{};
	::std::uint64_t st_value{};
	::std::uint64_t st_size{};
	::std::uint32_t st_shndx{};
	::std::uint8_t st_bind{};
	::std::uint8_t st_type{};
	::std::uint8_t st_vis{};
	bool merged_string{};
};
static_assert(sizeof(local_or_global_sym_ref) == 64u);

struct comdat_group_entry
{
	::std::string_view signature{};
	::std::uint64_t hash{};
	::std::uint64_t prefix8{};
	::fast_ld::core::arena_span<::std::uint32_t> member_sections{};
};

struct lazy_global_def_ref
{
	::std::string_view name{};
	::std::uint64_t hash{};
	::std::uint64_t prefix8{};
};

struct elf_object_file
{
	::std::uint32_t file_id{};
	::std::uint32_t priority_order{};
	::std::string_view display_path{};
	::std::string_view member_name{};
	::std::uint64_t archive_member_offset{};
	::std::byte const *raw_data{};
	::std::size_t raw_size{};
	::std::uint32_t e_flags{};
	::std::uint32_t first_global_sym{};
	::std::uint32_t lazy_total_globals{};
	::std::uint32_t only_merged_str_sym{};
	debug_string_map const *only_merged_str_map{};
	::std::uint8_t const *discarded_debug_symbols{};
	bool is_lazy{};
	bool full_parsed{};
	bool has_gnu_lto_sections{};
	movable_atomic<bool> alive{true};

	::std::string_view strtab_view{};
	::fast_ld::core::arena_span<elf_input_section> sections{};
	::fast_ld::core::arena_span<local_or_global_sym_ref> symbols{};
	::fast_ld::core::arena_span<comdat_group_entry> comdat_groups{};
	::fast_ld::core::arena_span<lazy_global_def_ref> lazy_global_defs{};
	::fast_ld::core::arena_span<::fast_ld::core::simd_reloc::elf_x86_64_sym_lut_entry> x86_64_reloc_lut{};
	::fast_ld::core::arena_span<::fast_ld::core::simd_reloc::elf_arm64_sym_lut_entry> arm64_reloc_lut{};

	[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::string_view
	sym_name(local_or_global_sym_ref const &ls) const noexcept
	{
		if (!ls.name.empty() || ls.st_bind != STB_LOCAL_V)
		{
			return ls.name;
		}
		::std::uint32_t const off{static_cast<::std::uint32_t>(ls.hash)};
		if (off == 0u || off >= strtab_view.size())
		{
			return {};
		}
		char const *p{strtab_view.data() + off};
		return {p, ::fast_io::cstr_nlen(p, strtab_view.size() - off)};
	}
};

struct dso_exported_sym
{
	::std::string_view name{};
	::std::uint64_t hash{};
	::std::uint64_t prefix8{};
	::std::uint16_t st_shndx{};
	::std::uint64_t st_value{};
	::std::uint64_t st_size{};
	::std::uint8_t st_bind{};
	::std::uint8_t st_type{};
	::std::uint16_t ver_ndx{VER_NDX_GLOBAL_V};
};

struct elf_shared_file
{
	::std::uint32_t dso_id{};
	::std::uint32_t priority_order{};
	::std::string_view display_path{};
	::std::string_view soname{};
	::std::byte const *raw_data{};
	::std::size_t raw_size{};
	bool as_needed{};
	movable_atomic<bool> is_needed{false};

	// Zero-copy `SHT_GNU_HASH` (`DT_GNU_HASH`) + `SHT_DYNSYM` views for O(1) on-demand micro/medium-link lookups!
	bool has_gnu_hash{};
	bool exports_materialized{};
	::std::uint32_t gnu_nbuckets{};
	::std::uint32_t gnu_symoffset{};
	::std::uint32_t gnu_maskwords{};
	::std::uint32_t gnu_shift2{};
	::std::byte const *gnu_bloom_ptr{};
	::std::byte const *gnu_buckets_ptr{};
	::std::byte const *gnu_chains_ptr{};
	::std::byte const *dynsym_ptr{};
	::std::size_t dynsym_count{};
	::std::byte const *versym_ptr{};
	::std::size_t versym_count{};
	::std::string_view dynstr_view{};

	::fast_ld::core::fld_vec<::std::string_view> verdefs{}; // indexed by `vd_ndx`
	::fast_ld::core::fld_vec<dso_exported_sym> exports{};
	::fast_ld::core::fld_vec<::std::uint16_t> out_verneed_map{}; // `vd_ndx -> output verneed index`
};

namespace eh_detail
{

[[nodiscard]] inline ::std::uint8_t parse_cie_fde_encoding(::std::byte const *cie_bytes, ::std::size_t cie_len, bool is_64, bool is_be) noexcept
{
	if (cie_len < 10u)
	{
		return 0u;
	}
	::std::byte const *p{cie_bytes + 8u}; // skip 4-byte length + 4-byte CIE_id(0)
	::std::byte const *end{cie_bytes + cie_len};
	if (p >= end)
	{
		return 0u;
	}
	::std::uint8_t const version{static_cast<::std::uint8_t>(*p++)};
	char const *aug_start{reinterpret_cast<char const *>(p)};
	::std::size_t const aug_len{::fast_ld::core::simd::find_nul_fast(aug_start, static_cast<::std::size_t>(end - p))};
	if (p + aug_len >= end)
	{
		return 0u;
	}
	::std::string_view const aug{aug_start, aug_len};
	p += aug_len + 1u;
	if (!aug.starts_with("z"))
	{
		return 0u;
	}
	if (version >= 4u)
	{
		if (p + 2u > end)
		{
			return 0u;
		}
		p += 2u; // address_size + segment_size
	}
	::std::uint64_t dummy_u{};
	::std::int64_t dummy_s{};
	if (!::fast_ld::core::decode_uleb128(p, end, dummy_u) ||
		!::fast_ld::core::decode_sleb128(p, end, dummy_s))
	{
		return 0u;
	}
	if (version == 1u)
	{
		if (p >= end)
		{
			return 0u;
		}
		++p;
	}
	else if (!::fast_ld::core::decode_uleb128(p, end, dummy_u))
	{
		return 0u;
	}
	// z-augmentation length:
	::std::uint64_t z_len{};
	if (!::fast_ld::core::decode_uleb128(p, end, z_len) || p + z_len > end)
	{
		return 0u;
	}
	for (::std::size_t i{1u}; i < aug.size(); ++i)
	{
		char const c{aug[i]};
		if (c == 'R')
		{
			return p < end ? static_cast<::std::uint8_t>(*p) : 0u;
		}
		if (c == 'L')
		{
			if (p >= end)
			{
				return 0u;
			}
			++p;
		}
		else if (c == 'P')
		{
			if (p >= end)
			{
				return 0u;
			}
			::std::uint8_t const penc{static_cast<::std::uint8_t>(*p++)};
			::std::size_t psz{};
			switch (penc & 0x0Fu)
			{
			case 0x00u:
				psz = is_64 ? 8u : 4u;
				break;
			case 0x02u:
			case 0x0Au:
				psz = 2u;
				break;
			case 0x03u:
			case 0x0Bu:
				psz = 4u;
				break;
			case 0x04u:
			case 0x0Cu:
				psz = 8u;
				break;
			case 0x01u:
				(void)::fast_ld::core::decode_uleb128(p, end, dummy_u);
				break;
			case 0x09u:
				(void)::fast_ld::core::decode_sleb128(p, end, dummy_s);
				break;
			default:
				return 0u;
			}
			(void)is_be;
			if (p + psz > end)
			{
				return 0u;
			}
			p += psz;
		}
		else if (c == 'S' || c == 'B')
		{
			// Zero-byte flags
		}
		else
		{
			break;
		}
	}
	return 0u;
}

template <bool Is64, bool IsBigEndian>
inline void split_eh_frame_section(
	elf_input_section &sec,
	elf_object_file const &obj,
	::fast_ld::core::concurrent_bump_arena &arena)
{
	sec.cies.clear();
	sec.fdes.clear();
	::std::byte const *base{sec.data};
	::std::size_t const total{static_cast<::std::size_t>(sec.sh_size)};

	// Fast pass 1: count CIEs and FDEs so both slices are allocated once in `arena` (`0` heap `malloc` calls)!
	::std::size_t num_cies{};
	::std::size_t num_fdes{};
	{
		::std::size_t off{};
		while (off + 4u <= total)
		{
			::std::uint32_t const rec_len{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(base + off)};
			if (rec_len == 0u)
			{
				break;
			}
			if (rec_len == 0xFFFFFFFFu || off + 4u + rec_len > total || rec_len < 4u)
			{
				sec.is_eh_frame = false;
				return;
			}
			::std::uint32_t const cie_id{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(base + off + 4u)};
			if (cie_id == 0u)
			{
				++num_cies;
			}
			else
			{
				++num_fdes;
			}
			off += 4u + rec_len;
		}
	}

	auto *cie_arr{arena.allocate_uninit_array<eh_cie_piece>(num_cies)};
	auto *fde_arr{arena.allocate_uninit_array<eh_fde_piece>(num_fdes)};
	::std::size_t cie_w{};
	::std::size_t fde_w{};

	::std::size_t off{};
	::std::size_t rel_cursor{};
	::std::size_t const nrels{sec.relocs.size()};

	while (off + 4u <= total)
	{
		::std::uint32_t const rec_len{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(base + off)};
		if (rec_len == 0u)
		{
			break;
		}
		::std::size_t const full_len{4u + rec_len};
		::std::uint32_t const cie_id{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(base + off + 4u)};

		while (rel_cursor < nrels && sec.relocs[rel_cursor].r_offset < off)
		{
			++rel_cursor;
		}
		::std::uint32_t const r_beg{static_cast<::std::uint32_t>(rel_cursor)};
		while (rel_cursor < nrels && sec.relocs[rel_cursor].r_offset < off + full_len)
		{
			++rel_cursor;
		}
		::std::uint32_t const r_cnt{static_cast<::std::uint32_t>(rel_cursor) - r_beg};

		if (cie_id == 0u)
		{
			eh_cie_piece cie{};
			cie.input_off = static_cast<::std::uint32_t>(off);
			cie.length = static_cast<::std::uint32_t>(full_len);
			cie.reloc_begin = r_beg;
			cie.reloc_count = r_cnt;
			cie.fde_ptr_enc = parse_cie_fde_encoding(base + off, full_len, Is64, IsBigEndian);
			cie_arr[cie_w++] = cie;
		}
		else
		{
			::std::uint32_t const cie_target_off{static_cast<::std::uint32_t>((off + 4u) - cie_id)};
			::std::uint32_t matched_cie{0u};
			for (::std::uint32_t ci{}; ci != cie_w; ++ci)
			{
				if (cie_arr[ci].input_off == cie_target_off)
				{
					matched_cie = ci;
					break;
				}
			}
			eh_fde_piece fde{};
			fde.input_off = static_cast<::std::uint32_t>(off);
			fde.length = static_cast<::std::uint32_t>(full_len);
			fde.cie_idx = matched_cie;
			fde.reloc_begin = r_beg;
			fde.reloc_count = r_cnt;
			if (r_cnt != 0u)
			{
				::std::uint32_t const sym_i{sec.relocs[r_beg].r_sym};
				if (sym_i < obj.symbols.size())
				{
					::std::uint32_t const shndx{obj.symbols[sym_i].st_shndx};
					if (shndx != SHN_UNDEF_V && shndx < obj.sections.size())
					{
						fde.target_isec = shndx;
					}
				}
			}
			fde_arr[fde_w++] = fde;
		}
		off += full_len;
	}
	sec.cies = {cie_arr, cie_w};
	sec.fdes = {fde_arr, fde_w};
}

} // namespace eh_detail

/// @brief Decodes ELF `SHT_CREL` compact relocation sections (`count_and_flags` ULEB128 header + delta stream) into `arena`!
inline ::fast_ld::core::arena_span<normalized_reloc const> decode_crel_relocs_arena(
	::std::byte const *data,
	::std::size_t size,
	::fast_ld::core::arena_span<normalized_reloc const> existing,
	::fast_ld::core::concurrent_bump_arena &arena) noexcept
{
	::std::byte const *cur{data};
	::std::byte const *end{data + size};
	::std::uint64_t hdr{};
	if (!::fast_ld::core::decode_uleb128(cur, end, hdr))
	{
		return existing;
	}
	::std::size_t const count{static_cast<::std::size_t>(hdr >> 3u)};
	bool const has_addend{((hdr >> 2u) & 1u) != 0u};
	unsigned const shift{static_cast<unsigned>(hdr & 3u)};

	auto *dst{arena.allocate_uninit_array<normalized_reloc>(existing.size() + count)};
	if (!existing.empty())
	{
		__builtin_memcpy(dst, existing.data(), existing.size() * sizeof(normalized_reloc));
	}
	::std::size_t w{existing.size()};

	::std::uint64_t offset{};
	::std::int64_t symidx{};
	::std::int64_t type{};
	::std::int64_t addend{};

	for (::std::size_t i{}; i != count && cur < end; ++i)
	{
		::std::uint8_t const flags{static_cast<::std::uint8_t>(*cur++)};
		::std::uint64_t const delta_off{static_cast<::std::uint64_t>(flags >> (has_addend ? 3u : 2u))};
		if ((flags & 0x80u) != 0u)
		{
			::std::uint64_t hi{};
			if (!::fast_ld::core::decode_uleb128(cur, end, hi))
			{
				break;
			}
			offset += (((delta_off & (has_addend ? 0x0Fu : 0x1Fu)) | (hi << (has_addend ? 4u : 5u))) << shift);
		}
		else
		{
			offset += (delta_off << shift);
		}
		if ((flags & 1u) != 0u)
		{
			::std::int64_t ds{};
			if (!::fast_ld::core::decode_sleb128(cur, end, ds))
			{
				break;
			}
			symidx += ds;
		}
		if ((flags & 2u) != 0u)
		{
			::std::int64_t dt{};
			if (!::fast_ld::core::decode_sleb128(cur, end, dt))
			{
				break;
			}
			type += dt;
		}
		if (has_addend && (flags & 4u) != 0u)
		{
			::std::int64_t da{};
			if (!::fast_ld::core::decode_sleb128(cur, end, da))
			{
				break;
			}
			addend += da;
		}
		dst[w++] = normalized_reloc{
			offset,
			static_cast<::std::uint32_t>(type),
			static_cast<::std::uint32_t>(symidx),
			has_addend ? addend : 0};
	}
	return {dst, w};
}

/// @brief Thread-safe parser for a single ELF `.o` relocatable object file (supports 32/64-bit, LE/BE,
///        `SHN_XINDEX` >65535 sections, `SHF_COMPRESSED` zlib/zstd, `SHT_REL`/`SHT_RELA`/`SHT_CREL`,
///        `SHT_GROUP` COMDAT, and `.eh_frame` CIE/FDE splitting!).
template <elf_machine_target Target>
[[nodiscard]] inline bool parse_elf_object_file(
	elf_object_file &obj,
	::fast_ld::core::concurrent_bump_arena &arena,
	link_diagnostic &diag, bool skip_debug = false, bool mmap_relocs = true) noexcept
{
	using Traits = elf_arch_traits<Target>;
	constexpr bool Is64{Traits::is_64};
	constexpr bool IsBE{Traits::is_be};
	using Ehdr = ElfEhdr<Is64, IsBE>;
	using Shdr = ElfShdr<Is64, IsBE>;
	using Sym = ElfSym<Is64, IsBE>;
	using Rel = ElfRel<Is64, IsBE>;
	using Rela = ElfRela<Is64, IsBE>;
	using Chdr = ElfChdr<Is64, IsBE>;

	if (obj.raw_size < sizeof(Ehdr)) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld: truncated ELF header in ", obj.display_path);
		return false;
	}
	obj.full_parsed = true;
	auto const *eh{reinterpret_cast<Ehdr const *>(obj.raw_data)};
	obj.e_flags = eh->e_flags;

	::std::uint64_t const shoff{eh->e_shoff};
	if (shoff == 0u || shoff + sizeof(Shdr) > obj.raw_size) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld: missing section headers in ", obj.display_path);
		return false;
	}
	auto const *shdrs{reinterpret_cast<Shdr const *>(obj.raw_data + shoff)};
	::std::uint32_t shnum{eh->e_shnum};
	if (shnum == 0u)
	{
		shnum = static_cast<::std::uint32_t>(shdrs[0].sh_size);
	}
	if (shoff + static_cast<::std::uint64_t>(shnum) * sizeof(Shdr) > obj.raw_size) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld: out-of-bounds section header table in ", obj.display_path);
		return false;
	}

	::std::uint32_t shstrndx{eh->e_shstrndx};
	if (shstrndx == SHN_XINDEX_V)
	{
		shstrndx = shdrs[0].sh_link;
	}
	::std::string_view shstrtab{};
	if (shstrndx < shnum)
	{
		::std::uint64_t const off{shdrs[shstrndx].sh_offset};
		::std::uint64_t const sz{shdrs[shstrndx].sh_size};
		if (off + sz <= obj.raw_size)
		{
			shstrtab = ::std::string_view{reinterpret_cast<char const *>(obj.raw_data + off), static_cast<::std::size_t>(sz)};
		}
	}

	auto read_str = [](::std::string_view tab, ::std::uint32_t name_off) noexcept -> ::std::string_view {
		if (name_off >= tab.size())
		{
			return {};
		}
		char const *p{tab.data() + name_off};
		::std::size_t const max_n{tab.size() - name_off};
		return {p, ::fast_ld::core::simd::find_nul_fast(p, max_n)};
	};

	obj.sections = arena.allocate_span<elf_input_section>(shnum);
	::std::uint32_t symtab_sec{0xFFFFFFFFu};
	::std::uint32_t symtab_shndx_sec{0xFFFFFFFFu};
	::std::uint32_t group_count{};

	for (::std::uint32_t i{}; i != shnum; ++i)
	{
		Shdr const &sh{shdrs[i]};
		elf_input_section &isec{obj.sections[i]};
		isec.file_id = obj.file_id;
		isec.sec_idx = i;
		isec.name = read_str(shstrtab, sh.sh_name);
		isec.sh_type = sh.sh_type;
		isec.sh_flags = sh.sh_flags;
		isec.sh_size = sh.sh_size;
		isec.sh_addralign = (sh.sh_addralign == 0u) ? 1u : static_cast<::std::uint64_t>(sh.sh_addralign);
		isec.sh_entsize = sh.sh_entsize;
		isec.sh_link = sh.sh_link;
		isec.sh_info = sh.sh_info;

		if (sh.sh_type == SHT_SYMTAB_V)
		{
			symtab_sec = i;
		}
		else if (sh.sh_type == SHT_SYMTAB_SHNDX_V)
		{
			symtab_shndx_sec = i;
		}
		else if (sh.sh_type == SHT_GROUP_V)
		{
			++group_count;
		}

		if (isec.name.starts_with(".gnu.lto_"))
		{
			obj.has_gnu_lto_sections = true;
		}
		if (i == 0u || i == shstrndx || sh.sh_type == SHT_NULL_V ||
			(sh.sh_type == SHT_STRTAB_V && (sh.sh_flags & SHF_ALLOC_V) == 0u) ||
			(sh.sh_flags & SHF_EXCLUDE_V) != 0u ||
			isec.name == ".note.GNU-stack" || isec.name.starts_with(".llvm_addrsig"))
		{
			isec.alive.store(false, ::std::memory_order_relaxed);
		}

		// -S/-s can skip decompression and relocation normalization altogether.
		if (skip_debug && (isec.sh_flags & SHF_ALLOC_V) == 0u && isec.name.starts_with(".debug"))
		{
			isec.alive.store(false, ::std::memory_order_relaxed);
			continue;
		}

		if (sh.sh_type != SHT_NOBITS_V && sh.sh_type != SHT_NULL_V && sh.sh_size != 0u)
		{
			::std::uint64_t const off{sh.sh_offset};
			::std::uint64_t const sz{sh.sh_size};
			if (off + sz > obj.raw_size) [[unlikely]]
			{
				diag.code = errc::corrupted_object;
				diag.message = ::fast_io::concat_fast_io("fast_ld: section payload out of bounds in ", obj.display_path);
				return false;
			}
			isec.data = obj.raw_data + off;

			// Decompress `SHF_COMPRESSED` (`ELFCOMPRESS_ZLIB` / `ELFCOMPRESS_ZSTD`) right into `arena`!
			if ((sh.sh_flags & SHF_COMPRESSED_V) != 0u && sz >= sizeof(Chdr))
			{
				auto const *ch{reinterpret_cast<Chdr const *>(isec.data)};
				::std::uint32_t const ctype{ch->ch_type};
				::std::size_t const uncomp_sz{static_cast<::std::size_t>(ch->ch_size)};
				::std::byte const *comp_src{isec.data + sizeof(Chdr)};
				::std::size_t const comp_len{static_cast<::std::size_t>(sz) - sizeof(Chdr)};
				::std::byte *uncomp_dst{arena.allocate_bytes(uncomp_sz == 0u ? 1u : uncomp_sz, 16u)};
				bool ok{};
				if (ctype == ELFCOMPRESS_ZLIB_V)
				{
					ok = ::fast_ld::core::decompress_zlib(comp_src, comp_len, uncomp_dst, uncomp_sz);
				}
				else if (ctype == ELFCOMPRESS_ZSTD_V)
				{
					ok = ::fast_ld::core::decompress_zstd(comp_src, comp_len, uncomp_dst, uncomp_sz);
				}
				if (!ok) [[unlikely]]
				{
					diag.code = errc::corrupted_object;
					diag.message = ::fast_io::concat_fast_io(
						"fast_ld: failed to decompress SHF_COMPRESSED section '", isec.name, "' in ", obj.display_path);
					return false;
				}
				isec.data = uncomp_dst;
				isec.sh_size = uncomp_sz;
				isec.sh_addralign = (ch->ch_addralign == 0u) ? 1u : static_cast<::std::uint64_t>(ch->ch_addralign);
				isec.sh_flags &= ~SHF_COMPRESSED_V;
			}
		}
	}

	// Parse `.symtab` & pre-hash all global symbols (`symbol_hash64` + `symbol_prefix8` computed ONCE in parallel!)
	if (symtab_sec != 0xFFFFFFFFu)
	{
		elf_input_section const &st_sec{obj.sections[symtab_sec]};
		obj.sections[symtab_sec].alive.store(false, ::std::memory_order_relaxed);
		obj.first_global_sym = st_sec.sh_info;

		::std::string_view strtab{};
		if (st_sec.sh_link < shnum)
		{
			obj.sections[st_sec.sh_link].alive.store(false, ::std::memory_order_relaxed);
			strtab = ::std::string_view{
				reinterpret_cast<char const *>(obj.sections[st_sec.sh_link].data),
				static_cast<::std::size_t>(obj.sections[st_sec.sh_link].sh_size)};
		}
		obj.strtab_view = strtab;
		::std::byte const *xndx_ptr{};
		::std::size_t xndx_cnt{};
		if (symtab_shndx_sec != 0xFFFFFFFFu)
		{
			obj.sections[symtab_shndx_sec].alive.store(false, ::std::memory_order_relaxed);
			xndx_ptr = obj.sections[symtab_shndx_sec].data;
			xndx_cnt = static_cast<::std::size_t>(obj.sections[symtab_shndx_sec].sh_size / 4u);
		}

		::std::size_t const nsyms{static_cast<::std::size_t>(st_sec.sh_size / sizeof(Sym))};
		auto const *raw_syms{reinterpret_cast<Sym const *>(st_sec.data)};
		auto *sym_arr{arena.allocate_uninit_array<local_or_global_sym_ref>(nsyms)};
		obj.symbols = {sym_arr, nsyms};

		for (::std::size_t si{}; si != nsyms; ++si)
		{
			Sym const &rs{raw_syms[si]};
			local_or_global_sym_ref &dst{sym_arr[si]};
			::std::uint8_t const bind_v{rs.bind()};
			dst.global_slot = nullptr;
			dst.st_value = rs.st_value;
			dst.st_size = rs.st_size;
			::std::uint32_t shndx{rs.st_shndx};
			if (shndx == SHN_XINDEX_V && si < xndx_cnt && xndx_ptr != nullptr) [[unlikely]]
			{
				shndx = ::fast_ld::core::read_target<::std::uint32_t, IsBE>(xndx_ptr + si * 4u);
			}
			dst.st_shndx = shndx;
			dst.st_bind = bind_v;
			dst.st_type = rs.type();
			dst.st_vis = rs.visibility();
			dst.merged_string = false;

			if (bind_v != STB_LOCAL_V)
			{
				dst.name = (rs.st_name == 0u) ? ::std::string_view{} : read_str(strtab, rs.st_name);
				if (!dst.name.empty())
				{
					// Strip `@version` or `@@version` suffix if present in `.symver` global symbol names:
					if (auto const at_pos{dst.name.find('@')}; at_pos != ::std::string_view::npos) [[unlikely]]
					{
						dst.name = dst.name.substr(0u, at_pos);
					}
					dst.hash = ::fast_ld::core::symbol_hash64(dst.name);
					dst.prefix8 = ::fast_ld::core::symbol_prefix8(dst.name);
				}
				else
				{
					dst.hash = 0ULL;
					dst.prefix8 = 0ULL;
				}
			}
			else
			{
				// Defer `.strtab` NUL-length scan on `STB_LOCAL` symbols (`80%+` of `.symtab`) until `.symtab` emission!
				dst.name = {};
				dst.hash = rs.st_name;
				dst.prefix8 = 0ULL;
			}
		}
	}

	// Parse `SHT_GROUP` (`GRP_COMDAT`) and `SHT_REL` / `SHT_RELA` / `SHT_CREL` relocation sections (100% arena-allocated)!
	comdat_group_entry *grp_arr{group_count != 0u ? arena.allocate_uninit_array<comdat_group_entry>(group_count) : nullptr};
	::std::size_t grp_w{};

	for (::std::uint32_t i{1u}; i != shnum; ++i)
	{
		elf_input_section &sec{obj.sections[i]};
		if (sec.sh_type == SHT_GROUP_V)
		{
			sec.alive.store(false, ::std::memory_order_relaxed);
			if (sec.sh_size >= 4u && sec.data != nullptr)
			{
				::std::uint32_t const grp_flags{::fast_ld::core::read_target<::std::uint32_t, IsBE>(sec.data)};
				if ((grp_flags & GRP_COMDAT_V) != 0u)
				{
					comdat_group_entry grp{};
					if (sec.sh_info < obj.symbols.size())
					{
						grp.signature = obj.sym_name(obj.symbols[sec.sh_info]);
						if (grp.signature.empty() && obj.symbols[sec.sh_info].st_shndx < shnum)
						{
							grp.signature = obj.sections[obj.symbols[sec.sh_info].st_shndx].name;
						}
					}
					if (!grp.signature.empty())
					{
						grp.hash = ::fast_ld::core::symbol_hash64(grp.signature);
						grp.prefix8 = ::fast_ld::core::symbol_prefix8(grp.signature);
						::std::size_t const nwords{static_cast<::std::size_t>(sec.sh_size / 4u)};
						::std::uint32_t *mem_arr{
							nwords > 1u ? arena.allocate_uninit_array<::std::uint32_t>(nwords - 1u) : nullptr};
						::std::size_t mem_w{};
						for (::std::size_t w{1u}; w < nwords; ++w)
						{
							::std::uint32_t const mem_sec{
								::fast_ld::core::read_target<::std::uint32_t, IsBE>(sec.data + w * 4u)};
							if (mem_sec < shnum)
							{
								mem_arr[mem_w++] = mem_sec;
							}
						}
						grp.member_sections = {mem_arr, mem_w};
						grp_arr[grp_w++] = grp;
					}
				}
			}
		}
		else if (sec.sh_type == SHT_RELA_V || sec.sh_type == SHT_REL_V || sec.sh_type == SHT_CREL_V)
		{
			sec.alive.store(false, ::std::memory_order_relaxed);
			::std::uint32_t const target_sec{sec.sh_info};
			if (target_sec == 0u || target_sec >= shnum || sec.data == nullptr)
			{
				continue;
			}
			elf_input_section &tsec{obj.sections[target_sec]};
			if (skip_debug && (tsec.sh_flags & SHF_ALLOC_V) == 0u && tsec.name.starts_with(".debug"))
			{
				continue;
			}
			if (sec.sh_type == SHT_RELA_V)
			{
				::std::size_t const cnt{static_cast<::std::size_t>(sec.sh_size / sizeof(Rela))};
				::std::size_t const prev{tsec.relocs.size()};
				if constexpr (Is64 && !IsBE && (::std::endian::native == ::std::endian::little))
				{
					// A second table for this section still needs concatenation.
					if (mmap_relocs && prev == 0u) [[likely]]
					{
						tsec.relocs = {reinterpret_cast<normalized_reloc const *>(sec.data), cnt};
						continue;
					}
				}
				auto const *relas{reinterpret_cast<Rela const *>(sec.data)};
				auto *dst{arena.allocate_uninit_array<normalized_reloc>(prev + cnt)};
				if (prev != 0u)
				{
					__builtin_memcpy(dst, tsec.relocs.data(), prev * sizeof(normalized_reloc));
				}
				for (::std::size_t r{}; r != cnt; ++r)
				{
					dst[prev + r] = normalized_reloc{
						relas[r].r_offset, relas[r].type(), relas[r].sym(), relas[r].r_addend};
				}
				tsec.relocs = {dst, prev + cnt};
			}
			else if (sec.sh_type == SHT_REL_V)
			{
				::std::size_t const cnt{static_cast<::std::size_t>(sec.sh_size / sizeof(Rel))};
				auto const *rels{reinterpret_cast<Rel const *>(sec.data)};
				::std::size_t const prev{tsec.relocs.size()};
				auto *dst{arena.allocate_uninit_array<normalized_reloc>(prev + cnt)};
				if (prev != 0u)
				{
					__builtin_memcpy(dst, tsec.relocs.data(), prev * sizeof(normalized_reloc));
				}
				for (::std::size_t r{}; r != cnt; ++r)
				{
					::std::uint64_t const roff{rels[r].r_offset};
					::std::uint32_t const rtype{rels[r].type()};
					::std::int64_t add{};
					if constexpr (!Traits::uses_rela)
					{
						if (tsec.data != nullptr && roff + 4u <= tsec.sh_size)
						{
							add = Traits::read_rel_addend(tsec.data + roff, rtype);
						}
						else if (tsec.data != nullptr && roff < tsec.sh_size)
						{
							add = static_cast<::std::int8_t>(*reinterpret_cast<::std::uint8_t const *>(tsec.data + roff));
						}
					}
					dst[prev + r] = normalized_reloc{roff, rtype, rels[r].sym(), add};
				}
				tsec.relocs = {dst, prev + cnt};
			}
			else
			{
				tsec.relocs = decode_crel_relocs_arena(
					sec.data, static_cast<::std::size_t>(sec.sh_size), tsec.relocs, arena);
			}
		}
	}
	obj.comdat_groups = {grp_arr, grp_w};

	// Split `.eh_frame` CIE/FDE records so dead COMDAT / `--gc-sections` FDEs drop out cleanly!
	for (::std::uint32_t i{1u}; i != shnum; ++i)
	{
		elf_input_section &sec{obj.sections[i]};
		if (sec.name == ".eh_frame" && (sec.sh_flags & SHF_ALLOC_V) != 0u && sec.data != nullptr && sec.sh_size >= 4u)
		{
			sec.is_eh_frame = true;
			eh_detail::split_eh_frame_section<Is64, IsBE>(sec, obj, arena);
		}
	}

	return true;
}

template <elf_machine_target Target>
inline void materialize_all_dso_exports(elf_shared_file &dso) noexcept
{
	if (dso.exports_materialized || dso.dynsym_ptr == nullptr)
	{
		dso.exports_materialized = true;
		return;
	}
	using Traits = elf_arch_traits<Target>;
	constexpr bool Is64{Traits::is_64};
	constexpr bool IsBE{Traits::is_be};
	using Sym = ElfSym<Is64, IsBE>;

	auto read_str = [](::std::string_view tab, ::std::uint32_t off) noexcept -> ::std::string_view {
		if (off >= tab.size())
		{
			return {};
		}
		char const *p{tab.data() + off};
		return {p, ::fast_ld::core::simd::find_nul_fast(p, tab.size() - off)};
	};

	auto const *syms{reinterpret_cast<Sym const *>(dso.dynsym_ptr)};
	::std::size_t const nsyms{dso.dynsym_count};
	::std::size_t const already{dso.exports.size()};
	if (already == 0u)
	{
		dso.exports.reserve(nsyms);
	}
	for (::std::size_t i{1u}; i < nsyms; ++i)
	{
		Sym const &s{syms[i]};
		if (s.st_shndx == SHN_UNDEF_V || s.bind() == STB_LOCAL_V)
		{
			continue;
		}
		::std::uint16_t ver{VER_NDX_GLOBAL_V};
		if (dso.versym_ptr != nullptr && i < dso.versym_count)
		{
			::std::uint16_t const raw_v{::fast_ld::core::read_target<::std::uint16_t, IsBE>(dso.versym_ptr + i * 2u)};
			if ((raw_v & VERSYM_HIDDEN_V) != 0u)
			{
				continue;
			}
			ver = raw_v;
		}
		::std::string_view const nm{read_str(dso.dynstr_view, s.st_name)};
		if (nm.empty())
		{
			continue;
		}
		bool dup{};
		for (::std::size_t j{}; j != already; ++j)
		{
			if (dso.exports[j].name == nm)
			{
				dup = true;
				break;
			}
		}
		if (dup)
		{
			continue;
		}
		dso.exports.push_back(dso_exported_sym{
			nm,
			::fast_ld::core::symbol_hash64(nm),
			::fast_ld::core::symbol_prefix8(nm),
			static_cast<::std::uint16_t>(s.st_shndx),
			s.st_value,
			s.st_size,
			s.bind(),
			s.type(),
			ver});
	}
	dso.exports_materialized = true;
}

/// @brief Ultra-lightweight Stage-1 scanner for lazy `.a` / `--start-lib` object members:
///        reads ONLY `ElfEhdr` + `SHT_SYMTAB` global definitions (`[sh_info .. nsyms)`), completely skipping
///        section allocation, relocation parsing, COMDAT parsing, local symbols, and `.eh_frame` CIE/FDE splitting
///        until (and unless!) the archive member is actually extracted!
template <elf_machine_target Target>
[[nodiscard]] inline bool scan_elf_lazy_global_defs(
	elf_object_file &obj,
	::fast_ld::core::concurrent_bump_arena &arena,
	link_diagnostic &diag) noexcept
{
	using Traits = elf_arch_traits<Target>;
	constexpr bool Is64{Traits::is_64};
	constexpr bool IsBE{Traits::is_be};
	using Ehdr = ElfEhdr<Is64, IsBE>;
	using Shdr = ElfShdr<Is64, IsBE>;
	using Sym = ElfSym<Is64, IsBE>;

	if (obj.raw_size < sizeof(Ehdr)) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld: truncated ELF header in ", obj.display_path);
		return false;
	}
	auto const *eh{reinterpret_cast<Ehdr const *>(obj.raw_data)};
	obj.e_flags = eh->e_flags;

	::std::uint64_t const shoff{eh->e_shoff};
	if (shoff == 0u || shoff + sizeof(Shdr) > obj.raw_size) [[unlikely]]
	{
		return true;
	}
	auto const *shdrs{reinterpret_cast<Shdr const *>(obj.raw_data + shoff)};
	::std::uint32_t shnum{eh->e_shnum};
	if (shnum == 0u)
	{
		shnum = static_cast<::std::uint32_t>(shdrs[0].sh_size);
	}
	if (shoff + static_cast<::std::uint64_t>(shnum) * sizeof(Shdr) > obj.raw_size) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld: out-of-bounds section header table in ", obj.display_path);
		return false;
	}

	::std::uint32_t shstrndx{eh->e_shstrndx};
	if (shstrndx == SHN_XINDEX_V)
	{
		shstrndx = shdrs[0].sh_link;
	}
	if (shstrndx < shnum)
	{
		::std::uint64_t const off{shdrs[shstrndx].sh_offset};
		::std::uint64_t const sz{shdrs[shstrndx].sh_size};
		if (off + sz <= obj.raw_size)
		{
			::std::string_view const shstrtab{
				reinterpret_cast<char const *>(obj.raw_data + off), static_cast<::std::size_t>(sz)};
			if (shstrtab.find(".gnu.lto_") != ::std::string_view::npos)
			{
				obj.has_gnu_lto_sections = true;
			}
		}
	}

	for (::std::uint32_t i{1u}; i < shnum; ++i)
	{
		Shdr const &sh{shdrs[i]};
		if (sh.sh_type != SHT_SYMTAB_V)
		{
			continue;
		}
		::std::uint64_t const sym_off{sh.sh_offset};
		::std::uint64_t const sym_sz{sh.sh_size};
		::std::uint32_t const str_sec{sh.sh_link};
		if (sym_off + sym_sz > obj.raw_size || str_sec >= shnum)
		{
			break;
		}
		::std::uint64_t const str_off{shdrs[str_sec].sh_offset};
		::std::uint64_t const str_sz{shdrs[str_sec].sh_size};
		if (str_off + str_sz > obj.raw_size)
		{
			break;
		}
		::std::string_view const strtab{
			reinterpret_cast<char const *>(obj.raw_data + str_off), static_cast<::std::size_t>(str_sz)};
		auto const *syms{reinterpret_cast<Sym const *>(obj.raw_data + sym_off)};
		::std::size_t const nsyms{static_cast<::std::size_t>(sym_sz / sizeof(Sym))};
		::std::size_t const first_glob{sh.sh_info < nsyms ? static_cast<::std::size_t>(sh.sh_info) : 1u};
		obj.lazy_total_globals = static_cast<::std::uint32_t>(nsyms > first_glob ? (nsyms - first_glob) : 0u);

		::std::size_t def_cnt{};
		for (::std::size_t si{first_glob}; si < nsyms; ++si)
		{
			Sym const &s{syms[si]};
			if (s.st_shndx != SHN_UNDEF_V && s.bind() != STB_LOCAL_V && s.st_name < strtab.size() &&
				strtab[s.st_name] != '\0')
			{
				++def_cnt;
			}
		}
		if (def_cnt != 0u)
		{
			obj.lazy_global_defs = arena.allocate_span<lazy_global_def_ref>(def_cnt);
			::std::size_t w{};
			for (::std::size_t si{first_glob}; si < nsyms; ++si)
			{
				Sym const &s{syms[si]};
				if (s.st_shndx != SHN_UNDEF_V && s.bind() != STB_LOCAL_V && s.st_name < strtab.size())
				{
					char const *p{strtab.data() + s.st_name};
					::std::size_t const nlen{
						::fast_ld::core::simd::find_nul_fast(p, strtab.size() - s.st_name)};
					if (nlen != 0u)
					{
						::std::string_view const nm{p, nlen};
						obj.lazy_global_defs[w++] = lazy_global_def_ref{
							nm, ::fast_ld::core::symbol_hash64(nm), ::fast_ld::core::symbol_prefix8(nm)};
					}
				}
			}
		}
		break;
	}
	return true;
}

/// @brief Fast integer-filtered DSO copy-relocation alias finder: scans `ElfSym` `(st_value, st_shndx)` in L2 cache
///        without hashing or materializing 4,800+ unrelated `libstdc++.so.6` / `libc.so.6` symbols!
template <elf_machine_target Target>
inline void find_dso_copy_reloc_aliases(
	elf_shared_file &dso,
	dso_exported_sym const &orig_ex,
	::fast_ld::core::fld_vec<::std::uint32_t> &out_indices) noexcept
{
	out_indices.clear();
	if (dso.exports_materialized)
	{
		for (::std::size_t aei{}; aei != dso.exports.size(); ++aei)
		{
			auto const &ex{dso.exports[aei]};
			if (ex.st_shndx == orig_ex.st_shndx && ex.st_value == orig_ex.st_value && ex.name != orig_ex.name)
			{
				out_indices.push_back(static_cast<::std::uint32_t>(aei));
			}
		}
		return;
	}
	if (dso.dynsym_ptr == nullptr)
	{
		return;
	}
	using Traits = elf_arch_traits<Target>;
	constexpr bool Is64{Traits::is_64};
	constexpr bool IsBE{Traits::is_be};
	using Sym = ElfSym<Is64, IsBE>;

	auto const *syms{reinterpret_cast<Sym const *>(dso.dynsym_ptr)};
	::std::size_t const nsyms{dso.dynsym_count};
	for (::std::size_t i{1u}; i < nsyms; ++i)
	{
		Sym const &s{syms[i]};
		if (s.st_value != orig_ex.st_value || static_cast<::std::uint16_t>(s.st_shndx) != orig_ex.st_shndx ||
			s.st_shndx == SHN_UNDEF_V || s.bind() == STB_LOCAL_V)
		{
			continue;
		}
		::std::uint16_t ver{VER_NDX_GLOBAL_V};
		if (dso.versym_ptr != nullptr && i < dso.versym_count)
		{
			::std::uint16_t const raw_v{::fast_ld::core::read_target<::std::uint16_t, IsBE>(dso.versym_ptr + i * 2u)};
			if ((raw_v & VERSYM_HIDDEN_V) != 0u)
			{
				continue;
			}
			ver = raw_v;
		}
		if (s.st_name >= dso.dynstr_view.size())
		{
			continue;
		}
		char const *p{dso.dynstr_view.data() + s.st_name};
		::std::string_view const nm{
			p, ::fast_ld::core::simd::find_nul_fast(p, dso.dynstr_view.size() - s.st_name)};
		if (nm.empty() || nm == orig_ex.name)
		{
			continue;
		}
		::std::uint32_t found_idx{0xFFFFFFFFu};
		for (::std::size_t j{}; j != dso.exports.size(); ++j)
		{
			if (dso.exports[j].name == nm)
			{
				found_idx = static_cast<::std::uint32_t>(j);
				break;
			}
		}
		if (found_idx == 0xFFFFFFFFu)
		{
			found_idx = static_cast<::std::uint32_t>(dso.exports.size());
			dso.exports.push_back(dso_exported_sym{
				nm,
				::fast_ld::core::symbol_hash64(nm),
				::fast_ld::core::symbol_prefix8(nm),
				static_cast<::std::uint16_t>(s.st_shndx),
				s.st_value,
				s.st_size,
				s.bind(),
				s.type(),
				ver});
		}
		out_indices.push_back(found_idx);
	}
}

/// @brief Zero-allocation O(1) in-place `SHT_GNU_HASH` (`DT_GNU_HASH`) symbol lookup directly inside a `mmap`ped `.so`!
template <elf_machine_target Target>
[[nodiscard]] inline bool lookup_dso_gnu_hash_export(
	elf_shared_file const &dso,
	::std::string_view name,
	::std::uint64_t pre_hash,
	::std::uint64_t pre_pfx8,
	dso_exported_sym &out_ex) noexcept
{
	if (!dso.has_gnu_hash || dso.gnu_nbuckets == 0u || dso.gnu_maskwords == 0u || dso.dynsym_ptr == nullptr)
	{
		return false;
	}
	using Traits = elf_arch_traits<Target>;
	constexpr bool Is64{Traits::is_64};
	constexpr bool IsBE{Traits::is_be};
	using Sym = ElfSym<Is64, IsBE>;
	using BloomWord = ::std::conditional_t<Is64, ::std::uint64_t, ::std::uint32_t>;
	constexpr unsigned BloomBits{Is64 ? 64u : 32u};

	::std::uint32_t const h1{::fast_ld::core::elf_gnu_hash(name)};
	::std::uint32_t const word_idx{(h1 / BloomBits) & (dso.gnu_maskwords - 1u)};
	BloomWord const bw{::fast_ld::core::read_target<BloomWord, IsBE>(dso.gnu_bloom_ptr + word_idx * sizeof(BloomWord))};
	unsigned const b1{h1 & (BloomBits - 1u)};
	unsigned const b2{(h1 >> (dso.gnu_shift2 & 31u)) & (BloomBits - 1u)};
	if (((bw >> b1) & 1u) == 0u || ((bw >> b2) & 1u) == 0u)
	{
		return false;
	}

	::std::uint32_t sym_idx{
		::fast_ld::core::read_target<::std::uint32_t, IsBE>(dso.gnu_buckets_ptr + (h1 % dso.gnu_nbuckets) * 4u)};
	if (sym_idx < dso.gnu_symoffset)
	{
		return false;
	}
	auto const *syms{reinterpret_cast<Sym const *>(dso.dynsym_ptr)};
	::std::size_t const max_chain{dso.dynsym_count};
	for (; sym_idx < max_chain; ++sym_idx)
	{
		::std::uint32_t const ch{
			::fast_ld::core::read_target<::std::uint32_t, IsBE>(dso.gnu_chains_ptr + (sym_idx - dso.gnu_symoffset) * 4u)};
		if (((ch ^ h1) >> 1u) == 0u)
		{
			Sym const &s{syms[sym_idx]};
			if (s.st_shndx != SHN_UNDEF_V && s.bind() != STB_LOCAL_V &&
				s.st_name + name.size() < dso.dynstr_view.size())
			{
				char const *sp{dso.dynstr_view.data() + s.st_name};
				if (sp[name.size()] == '\0' && ::fast_ld::core::simd::bytes_equal_fast(sp, name.data(), name.size()))
				{
					::std::uint16_t ver{VER_NDX_GLOBAL_V};
					bool hidden_ver{};
					if (dso.versym_ptr != nullptr && sym_idx < dso.versym_count)
					{
						::std::uint16_t const raw_v{
							::fast_ld::core::read_target<::std::uint16_t, IsBE>(dso.versym_ptr + sym_idx * 2u)};
						if ((raw_v & VERSYM_HIDDEN_V) != 0u)
						{
							hidden_ver = true;
						}
						ver = raw_v;
					}
					if (!hidden_ver)
					{
						out_ex = dso_exported_sym{
							::std::string_view{sp, name.size()},
							pre_hash,
							pre_pfx8,
							static_cast<::std::uint16_t>(s.st_shndx),
							s.st_value,
							s.st_size,
							s.bind(),
							s.type(),
							ver};
						return true;
					}
				}
			}
		}
		if ((ch & 1u) != 0u)
		{
			break;
		}
	}
	return false;
}

/// @brief Thread-safe parser for an ELF `.so` shared library (`ET_DYN`): extracts `DT_SONAME`, `.gnu.version_d`
///        version names, `.gnu.version` hidden flags, and either records a zero-copy `SHT_GNU_HASH` view
///        (when `lazy_gnu_hash_mode == true`) or pre-hashes all default exported dynamic symbols!
template <elf_machine_target Target>
[[nodiscard]] inline bool parse_elf_shared_file(
	elf_shared_file &dso,
	::fast_ld::core::concurrent_bump_arena &arena,
	link_diagnostic &diag,
	bool lazy_gnu_hash_mode = false) noexcept
{
	(void)arena;
	using Traits = elf_arch_traits<Target>;
	constexpr bool Is64{Traits::is_64};
	constexpr bool IsBE{Traits::is_be};
	using Ehdr = ElfEhdr<Is64, IsBE>;
	using Shdr = ElfShdr<Is64, IsBE>;
	using Sym = ElfSym<Is64, IsBE>;
	using Dyn = ElfDyn<Is64, IsBE>;
	constexpr ::std::size_t BloomWordSz{Is64 ? 8u : 4u};

	if (dso.raw_size < sizeof(Ehdr)) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld: truncated DSO header in ", dso.display_path);
		return false;
	}
	auto const *eh{reinterpret_cast<Ehdr const *>(dso.raw_data)};
	::std::uint64_t const shoff{eh->e_shoff};
	if (shoff == 0u || shoff + sizeof(Shdr) > dso.raw_size)
	{
		return true;
	}
	auto const *shdrs{reinterpret_cast<Shdr const *>(dso.raw_data + shoff)};
	::std::uint32_t shnum{eh->e_shnum};
	if (shnum == 0u)
	{
		shnum = static_cast<::std::uint32_t>(shdrs[0].sh_size);
	}
	if (shoff + static_cast<::std::uint64_t>(shnum) * sizeof(Shdr) > dso.raw_size) [[unlikely]]
	{
		return false;
	}

	::std::uint32_t dynsym_idx{0xFFFFFFFFu};
	::std::uint32_t dynamic_idx{0xFFFFFFFFu};
	::std::uint32_t versym_idx{0xFFFFFFFFu};
	::std::uint32_t verdef_idx{0xFFFFFFFFu};
	::std::uint32_t gnu_hash_idx{0xFFFFFFFFu};

	for (::std::uint32_t i{1u}; i != shnum; ++i)
	{
		switch (shdrs[i].sh_type)
		{
		case SHT_DYNSYM_V:
			dynsym_idx = i;
			break;
		case SHT_DYNAMIC_V:
			dynamic_idx = i;
			break;
		case SHT_GNU_VERSYM_V:
			versym_idx = i;
			break;
		case SHT_GNU_VERDEF_V:
			verdef_idx = i;
			break;
		case SHT_GNU_HASH_V:
			gnu_hash_idx = i;
			break;
		default:
			break;
		}
	}
	if (dynsym_idx == 0xFFFFFFFFu)
	{
		auto const [_, base_fn]{::fast_ld::core::split_parent_and_filename(dso.display_path)};
		dso.soname = base_fn;
		return true;
	}

	Shdr const &sym_sh{shdrs[dynsym_idx]};
	::std::string_view dynstr{};
	if (sym_sh.sh_link < shnum)
	{
		Shdr const &str_sh{shdrs[sym_sh.sh_link]};
		if (str_sh.sh_offset + str_sh.sh_size <= dso.raw_size)
		{
			dynstr = ::std::string_view{
				reinterpret_cast<char const *>(dso.raw_data + str_sh.sh_offset),
				static_cast<::std::size_t>(str_sh.sh_size)};
		}
	}
	dso.dynstr_view = dynstr;
	auto read_str = [](::std::string_view tab, ::std::uint32_t off) noexcept -> ::std::string_view {
		if (off >= tab.size())
		{
			return {};
		}
		char const *p{tab.data() + off};
		return {p, ::fast_ld::core::simd::find_nul_fast(p, tab.size() - off)};
	};

	if (dynamic_idx != 0xFFFFFFFFu)
	{
		Shdr const &dyn_sh{shdrs[dynamic_idx]};
		if (dyn_sh.sh_offset + dyn_sh.sh_size <= dso.raw_size)
		{
			::std::size_t const ndyn{static_cast<::std::size_t>(dyn_sh.sh_size / sizeof(Dyn))};
			auto const *dyns{reinterpret_cast<Dyn const *>(dso.raw_data + dyn_sh.sh_offset)};
			for (::std::size_t i{}; i != ndyn; ++i)
			{
				if (dyns[i].d_tag == DT_NULL_V)
				{
					break;
				}
				if (dyns[i].d_tag == DT_SONAME_V)
				{
					dso.soname = read_str(dynstr, static_cast<::std::uint32_t>(dyns[i].d_val));
				}
			}
		}
	}
	if (dso.soname.empty())
	{
		auto const [_, base_fn]{::fast_ld::core::split_parent_and_filename(dso.display_path)};
		dso.soname = base_fn;
	}

	if (verdef_idx != 0xFFFFFFFFu)
	{
		Shdr const &vd_sh{shdrs[verdef_idx]};
		if (vd_sh.sh_offset + vd_sh.sh_size <= dso.raw_size)
		{
			::std::byte const *vd_base{dso.raw_data + vd_sh.sh_offset};
			::std::size_t const vd_sz{static_cast<::std::size_t>(vd_sh.sh_size)};
			::std::size_t off{};
			while (off + sizeof(ElfVerdef<IsBE>) <= vd_sz)
			{
				auto const *vd{reinterpret_cast<ElfVerdef<IsBE> const *>(vd_base + off)};
				::std::uint16_t const ndx{static_cast<::std::uint16_t>(vd->vd_ndx & 0x7FFFu)};
				if ((vd->vd_flags & 1u) == 0u && vd->vd_cnt != 0u && off + vd->vd_aux + sizeof(ElfVerdaux<IsBE>) <= vd_sz)
				{
					auto const *vda{reinterpret_cast<ElfVerdaux<IsBE> const *>(vd_base + off + vd->vd_aux)};
					if (ndx >= dso.verdefs.size())
					{
						dso.verdefs.resize(static_cast<::std::size_t>(ndx) + 1u);
					}
					dso.verdefs[ndx] = read_str(dynstr, vda->vda_name);
				}
				if (vd->vd_next == 0u)
				{
					break;
				}
				off += vd->vd_next;
			}
		}
	}

	if (versym_idx != 0xFFFFFFFFu)
	{
		Shdr const &vs_sh{shdrs[versym_idx]};
		if (vs_sh.sh_offset + vs_sh.sh_size <= dso.raw_size)
		{
			dso.versym_ptr = dso.raw_data + vs_sh.sh_offset;
			dso.versym_count = static_cast<::std::size_t>(vs_sh.sh_size / 2u);
		}
	}

	if (sym_sh.sh_offset + sym_sh.sh_size <= dso.raw_size)
	{
		dso.dynsym_ptr = dso.raw_data + sym_sh.sh_offset;
		dso.dynsym_count = static_cast<::std::size_t>(sym_sh.sh_size / sizeof(Sym));
	}

	if (gnu_hash_idx != 0xFFFFFFFFu && dso.dynsym_ptr != nullptr)
	{
		Shdr const &gh_sh{shdrs[gnu_hash_idx]};
		if (gh_sh.sh_offset + gh_sh.sh_size <= dso.raw_size && gh_sh.sh_size >= 16u)
		{
			::std::byte const *gh{dso.raw_data + gh_sh.sh_offset};
			::std::uint32_t const nbuckets{::fast_ld::core::read_target<::std::uint32_t, IsBE>(gh + 0u)};
			::std::uint32_t const symoffset{::fast_ld::core::read_target<::std::uint32_t, IsBE>(gh + 4u)};
			::std::uint32_t const maskwords{::fast_ld::core::read_target<::std::uint32_t, IsBE>(gh + 8u)};
			::std::uint32_t const shift2{::fast_ld::core::read_target<::std::uint32_t, IsBE>(gh + 12u)};
			::std::uint64_t const bloom_bytes{static_cast<::std::uint64_t>(maskwords) * BloomWordSz};
			::std::uint64_t const buckets_bytes{static_cast<::std::uint64_t>(nbuckets) * 4ULL};
			::std::uint64_t const chains_cnt{(dso.dynsym_count > symoffset) ? (dso.dynsym_count - symoffset) : 0u};
			if (nbuckets != 0u && maskwords != 0u && (maskwords & (maskwords - 1u)) == 0u &&
				16ULL + bloom_bytes + buckets_bytes + chains_cnt * 4ULL <= gh_sh.sh_size)
			{
				dso.has_gnu_hash = true;
				dso.gnu_nbuckets = nbuckets;
				dso.gnu_symoffset = symoffset;
				dso.gnu_maskwords = maskwords;
				dso.gnu_shift2 = shift2;
				dso.gnu_bloom_ptr = gh + 16u;
				dso.gnu_buckets_ptr = gh + 16u + bloom_bytes;
				dso.gnu_chains_ptr = gh + 16u + bloom_bytes + buckets_bytes;
			}
		}
	}

	if (!lazy_gnu_hash_mode || !dso.has_gnu_hash)
	{
		materialize_all_dso_exports<Target>(dso);
	}

	return true;
}

} // namespace fast_ld::elf
