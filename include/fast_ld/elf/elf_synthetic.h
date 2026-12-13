#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include "../core/endian_simd.h"
#include "../core/hash_buildid.h"
#include "../core/output_engine.h"
#include "elf_objects.h"
#include "elf_compression.h"

namespace fast_ld::elf
{

struct string_table_builder
{
	::fast_ld::core::fld_vec<char> buf{};

	string_table_builder()
	{
		buf.push_back('\0');
	}

	void reserve(::std::size_t cap)
	{
		buf.reserve(cap);
	}

	[[nodiscard]] ::std::uint32_t add(::std::string_view sv)
	{
		if (sv.empty())
		{
			return 0u;
		}
		::std::size_t const old_sz{buf.size()};
		::std::uint32_t const off{static_cast<::std::uint32_t>(old_sz)};
		buf.resize(old_sz + sv.size() + 1u);
		__builtin_memcpy(buf.data() + old_sz, sv.data(), sv.size());
		buf[old_sz + sv.size()] = '\0';
		return off;
	}

	[[nodiscard]] ::std::uint32_t add_two(::std::string_view prefix, ::std::string_view suffix)
	{
		::std::size_t const old_sz{buf.size()};
		::std::uint32_t const off{static_cast<::std::uint32_t>(old_sz)};
		::std::size_t const p_sz{prefix.size()};
		::std::size_t const s_sz{suffix.size()};
		buf.resize(old_sz + p_sz + s_sz + 1u);
		if (p_sz != 0u)
		{
			__builtin_memcpy(buf.data() + old_sz, prefix.data(), p_sz);
		}
		if (s_sz != 0u)
		{
			__builtin_memcpy(buf.data() + old_sz + p_sz, suffix.data(), s_sz);
		}
		buf[old_sz + p_sz + s_sz] = '\0';
		return off;
	}

	[[nodiscard]] ::std::size_t size() const noexcept
	{
		return buf.size();
	}

	[[nodiscard]] ::std::byte const *bytes() const noexcept
	{
		return reinterpret_cast<::std::byte const *>(buf.data());
	}
};

[[nodiscard]] inline constexpr bool is_c_identifier(::std::string_view sv) noexcept
{
	if (sv.empty())
	{
		return false;
	}
	auto is_alpha = [](char c) constexpr noexcept {
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
	};
	if (!is_alpha(sv[0]))
	{
		return false;
	}
	for (::std::size_t i{1u}; i < sv.size(); ++i)
	{
		char const c{sv[i]};
		if (!is_alpha(c) && !(c >= '0' && c <= '9'))
		{
			return false;
		}
	}
	return true;
}

/// @brief `O(1)` first-byte-dispatched canonicalizer: `.text.foo` -> `.text`, `.rodata.str1.1` -> `.rodata`,
///        `.data.rel.ro.local` -> `.data.rel.ro`, `.gcc_except_table.foo` -> `.gcc_except_table`, `.bss.foo` -> `.bss`,
///        `.tdata.*` -> `.tdata`, `.tbss.*` -> `.tbss`, `.init_array.*` -> `.init_array`, `.ARM.exidx.*` -> `.ARM.exidx`, etc.
[[nodiscard]] inline constexpr ::std::string_view canonical_output_section_name(::std::string_view name, bool is_relocatable) noexcept
{
	if (is_relocatable || name.size() < 2u || name[0] != '.')
	{
		return name;
	}
	switch (name[1])
	{
	case 't':
		if (name == ".text" || name.starts_with(".text."))
		{
			return ".text";
		}
		if (name == ".tdata" || name.starts_with(".tdata."))
		{
			return ".tdata";
		}
		if (name == ".tbss" || name.starts_with(".tbss."))
		{
			return ".tbss";
		}
		if (name == ".toc" || name.starts_with(".toc."))
		{
			return ".toc";
		}
		break;
	case 'r':
		if (name == ".rodata" || name.starts_with(".rodata."))
		{
			return ".rodata";
		}
		break;
	case 'd':
		if (name == ".data.rel.ro" || name.starts_with(".data.rel.ro."))
		{
			return ".data.rel.ro";
		}
		if (name == ".data" || name.starts_with(".data."))
		{
			return ".data";
		}
		if (name == ".dtors" || name.starts_with(".dtors."))
		{
			return ".fini_array";
		}
		break;
	case 'b':
		if (name == ".bss" || name.starts_with(".bss."))
		{
			return ".bss";
		}
		break;
	case 'g':
		if (name == ".gcc_except_table" || name.starts_with(".gcc_except_table."))
		{
			return ".gcc_except_table";
		}
		if (name == ".got2" || name.starts_with(".got2."))
		{
			return ".got2";
		}
		break;
	case 'i':
		if (name == ".init_array" || name.starts_with(".init_array."))
		{
			return ".init_array";
		}
		break;
	case 'c':
		if (name == ".ctors" || name.starts_with(".ctors."))
		{
			return ".init_array";
		}
		break;
	case 'f':
		if (name == ".fini_array" || name.starts_with(".fini_array."))
		{
			return ".fini_array";
		}
		break;
	case 'p':
		if (name == ".preinit_array" || name.starts_with(".preinit_array."))
		{
			return ".preinit_array";
		}
		break;
	case 's':
		if (name == ".sdata" || name.starts_with(".sdata."))
		{
			return ".sdata";
		}
		if (name == ".sbss" || name.starts_with(".sbss."))
		{
			return ".sbss";
		}
		if (name == ".srodata" || name.starts_with(".srodata."))
		{
			return ".srodata";
		}
		break;
	case 'A':
		if (name == ".ARM.exidx" || name.starts_with(".ARM.exidx."))
		{
			return ".ARM.exidx";
		}
		if (name == ".ARM.extab" || name.starts_with(".ARM.extab."))
		{
			return ".ARM.extab";
		}
		break;
	default:
		break;
	}
	return name;
}

/// @brief Extracts `.init_array.<N>` priority (`0..65535`); plain `.init_array` sorts LAST (`65536`).
[[nodiscard]] inline constexpr ::std::uint32_t init_array_priority(::std::string_view name) noexcept
{
	if (name.starts_with(".init_array.") && name.size() > 12u)
	{
		::std::uint32_t p{};
		for (char c : name.substr(12u))
		{
			if (c >= '0' && c <= '9')
			{
				p = p * 10u + static_cast<::std::uint32_t>(c - '0');
			}
			else
			{
				return 65536u;
			}
		}
		return p;
	}
	if (name.starts_with(".ctors.") && name.size() > 7u)
	{
		::std::uint32_t p{};
		for (char c : name.substr(7u))
		{
			if (c >= '0' && c <= '9')
			{
				p = p * 10u + static_cast<::std::uint32_t>(c - '0');
			}
			else
			{
				return 65536u;
			}
		}
		return 65535u >= p ? (65535u - p) : 0u;
	}
	return 65536u;
}

/// @brief Builds ELF `.gnu.hash` section bytes (header + 64/32-bit Bloom filter + buckets + hash chains)
///        in parallel + `O(N)` counting-sort by bucket index!
template <bool Is64, bool IsBigEndian>
inline void build_gnu_hash_section(
	::fast_ld::core::linker_thread_pool &pool,
	::fast_ld::core::fld_vec<elf_sym_slot_t *> &dynsyms,
	::std::uint32_t first_hashed_idx,
	::fast_ld::core::fld_vec<::std::byte> &out_bytes)
{
	out_bytes.clear();
	::std::size_t const num_hashed{
		dynsyms.size() > first_hashed_idx ? (dynsyms.size() - first_hashed_idx) : 0u};

	::std::uint32_t const nbuckets{
		num_hashed == 0u ? 1u : static_cast<::std::uint32_t>((num_hashed / 2u) + 1u)};
	::std::uint32_t maskwords{1u};
	while (maskwords < (num_hashed / 4u + 1u))
	{
		maskwords <<= 1u;
	}
	::std::uint32_t const shift2{Is64 ? 6u : 5u};
	constexpr ::std::size_t word_bytes{Is64 ? 8u : 4u};

	struct hashed_entry
	{
		elf_sym_slot_t *slot{};
		::std::uint32_t h{};
		::std::uint32_t bucket{};
	};
	::fast_ld::core::fld_vec<hashed_entry> entries(num_hashed);
	if (num_hashed >= 512u)
	{
		pool.parallel_for_index(num_hashed, [&](::std::size_t i, ::std::size_t) noexcept {
			elf_sym_slot_t *s{dynsyms[first_hashed_idx + i]};
			::std::uint32_t const h{::fast_ld::core::elf_gnu_hash(s->name())};
			entries[i] = hashed_entry{s, h, h % nbuckets}; }, 256u);
	}
	else
	{
		for (::std::size_t i{}; i != num_hashed; ++i)
		{
			elf_sym_slot_t *s{dynsyms[first_hashed_idx + i]};
			::std::uint32_t const h{::fast_ld::core::elf_gnu_hash(s->name())};
			entries[i] = hashed_entry{s, h, h % nbuckets};
		}
	}

	// `O(N)` stable counting sort by `bucket` (`0 .. nbuckets - 1`):
	::fast_ld::core::fld_vec<hashed_entry> sorted(num_hashed);
	if (num_hashed != 0u)
	{
		::fast_ld::core::fld_vec<::std::uint32_t> bucket_offs(static_cast<::std::size_t>(nbuckets) + 1u, 0u);
		for (::std::size_t i{}; i != num_hashed; ++i)
		{
			++bucket_offs[entries[i].bucket + 1u];
		}
		for (::std::uint32_t b{}; b != nbuckets; ++b)
		{
			bucket_offs[b + 1u] += bucket_offs[b];
		}
		for (::std::size_t i{}; i != num_hashed; ++i)
		{
			::std::uint32_t const dst_pos{bucket_offs[entries[i].bucket]++};
			sorted[dst_pos] = entries[i];
		}
		for (::std::size_t i{}; i != num_hashed; ++i)
		{
			dynsyms[first_hashed_idx + i] = sorted[i].slot;
			sorted[i].slot->payload.dynsym_idx = static_cast<::std::uint32_t>(first_hashed_idx + i);
		}
	}

	::std::size_t const total_bytes{16u + maskwords * word_bytes + nbuckets * 4u + num_hashed * 4u};
	out_bytes.resize(total_bytes);
	__builtin_memset(out_bytes.data(), 0, total_bytes);

	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_bytes.data() + 0u, nbuckets);
	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_bytes.data() + 4u, first_hashed_idx);
	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_bytes.data() + 8u, maskwords);
	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_bytes.data() + 12u, shift2);

	::std::byte *bloom_ptr{out_bytes.data() + 16u};
	::std::byte *buckets_ptr{bloom_ptr + maskwords * word_bytes};
	::std::byte *chains_ptr{buckets_ptr + nbuckets * 4u};

	constexpr unsigned c_bits{Is64 ? 64u : 32u};
	for (::std::size_t i{}; i != num_hashed; ++i)
	{
		::std::uint32_t const h{sorted[i].h};
		::std::uint32_t const word_idx{(h / c_bits) & (maskwords - 1u)};
		if constexpr (Is64)
		{
			::std::uint64_t w{::fast_ld::core::read_target<::std::uint64_t, IsBigEndian>(bloom_ptr + word_idx * 8u)};
			w |= (1ULL << (h % 64u)) | (1ULL << ((h >> shift2) % 64u));
			::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(bloom_ptr + word_idx * 8u, w);
		}
		else
		{
			::std::uint32_t w{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(bloom_ptr + word_idx * 4u)};
			w |= (1u << (h % 32u)) | (1u << ((h >> shift2) % 32u));
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(bloom_ptr + word_idx * 4u, w);
		}

		::std::uint32_t const b{sorted[i].bucket};
		if (i == 0u || sorted[i - 1u].bucket != b)
		{
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(
				buckets_ptr + b * 4u, static_cast<::std::uint32_t>(first_hashed_idx + i));
		}
		bool const is_last{(i + 1u == num_hashed) || (sorted[i + 1u].bucket != b)};
		::std::uint32_t const chain_val{(h & ~1u) | (is_last ? 1u : 0u)};
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(chains_ptr + i * 4u, chain_val);
	}
}

/// @brief Builds classic SVR4 `.hash` section bytes (`--hash-style=sysv` or `--hash-style=both`).
template <bool IsBigEndian>
inline void build_sysv_hash_section(
	::fast_ld::core::fld_vec<elf_sym_slot_t *> const &dynsyms,
	::fast_ld::core::fld_vec<::std::byte> &out_bytes)
{
	::std::uint32_t const nchain{static_cast<::std::uint32_t>(dynsyms.size())};
	::std::uint32_t const nbucket{nchain <= 1u ? 1u : nchain};
	out_bytes.resize(static_cast<::std::size_t>(2u + nbucket + nchain) * 4u);
	__builtin_memset(out_bytes.data(), 0, out_bytes.size());

	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_bytes.data() + 0u, nbucket);
	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_bytes.data() + 4u, nchain);
	::std::byte *buckets{out_bytes.data() + 8u};
	::std::byte *chains{buckets + nbucket * 4u};

	for (::std::uint32_t i{1u}; i < nchain; ++i)
	{
		if (dynsyms[i] == nullptr)
		{
			continue;
		}
		::std::uint32_t const b{::fast_ld::core::elf_sysv_hash(dynsyms[i]->name()) % nbucket};
		::std::uint32_t const prev{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(buckets + b * 4u)};
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(buckets + b * 4u, i);
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(chains + i * 4u, prev);
	}
}

/// @brief Builds ELF `.note.gnu.build-id` section header (`namesz=4`, `descsz=N`, `type=NT_GNU_BUILD_ID`, `"GNU\0"` + digest space).
template <bool IsBigEndian>
inline void build_gnu_build_id_note_template(
	::std::size_t digest_len,
	::fast_ld::core::fld_vec<::std::byte> &out_note,
	::std::size_t &out_digest_offset_in_note)
{
	out_note.resize(16u + ::fast_ld::core::align_up(digest_len, 4u));
	__builtin_memset(out_note.data(), 0, out_note.size());
	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_note.data() + 0u, 4u);
	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_note.data() + 4u, static_cast<::std::uint32_t>(digest_len));
	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(out_note.data() + 8u, NT_GNU_BUILD_ID_V);
	__builtin_memcpy(out_note.data() + 12u, "GNU\0", 4u);
	out_digest_offset_in_note = 16u;
}

// Reusing a file mapping preserves previous bytes in alignment gaps. Only
// clear the holes so large contiguous sections need no second memory pass.
template <typename Headers>
inline void clear_elf_padding(::std::byte *base, Headers const &headers,
							  ::std::uint64_t cursor, ::std::uint64_t table_off)
{
	for (::std::size_t i{1u}; i < headers.size(); ++i)
	{
		auto const &sh{headers[i]};
		if (sh.sh_type == SHT_NOBITS_V || !sh.sh_size)
		{
			continue;
		}
		::std::uint64_t const off{sh.sh_offset};
		if (off > cursor)
		{
			__builtin_memset(base + cursor, 0, off - cursor);
		}
		cursor = ::std::max(cursor, off + sh.sh_size);
	}
	if (cursor < table_off)
	{
		__builtin_memset(base + cursor, 0, table_off - cursor);
	}
}

// Concurrent insertion order is scheduling-dependent, including across overflow pages.
// Compare a cached hash first so only hash collisions need string comparisons.
inline void collect_ordered_symbols(::fast_ld::core::linker_thread_pool &pool,
									elf_symtab_t &symtab,
									::fast_ld::core::fld_vec<elf_sym_slot_t *> &slots)
{
	symtab.collect_occupied_parallel(pool, slots);
	if (slots.size() > 1u)
	{
		::fast_io::operations::parallel_qsort(pool, slots.begin(), slots.end(),
			[](elf_sym_slot_t const *a, elf_sym_slot_t const *b) noexcept {
				return a->order_hash != b->order_hash ? a->order_hash < b->order_hash : a->name() < b->name();
			});
	}
}

/// @brief Dedicated `ET_REL` (`-r` / `--relocatable`) partial linker merging all active `.o` sections, symbols, and relocations!
template <elf_machine_target Target>
[[nodiscard]] inline bool emit_relocatable_elf(
	elf_link_config const &cfg,
	::fast_ld::core::linker_thread_pool &pool,
	::fast_ld::core::fld_vec<elf_object_file> &objects,
	elf_symtab_t &symtab,
	link_diagnostic &diag)
{
	using Traits = elf_arch_traits<Target>;
	constexpr bool Is64{Traits::is_64};
	constexpr bool IsBE{Traits::is_be};
	using Ehdr = ElfEhdr<Is64, IsBE>;
	using Shdr = ElfShdr<Is64, IsBE>;
	using Sym = ElfSym<Is64, IsBE>;
	using Rela = ElfRela<Is64, IsBE>;

	struct rel_out_sec
	{
		::std::string_view name{};
		::std::uint32_t sh_type{};
		::std::uint64_t sh_flags{};
		::std::uint64_t sh_addralign{1u};
		::std::uint64_t sh_entsize{};
		::std::uint64_t sh_offset{};
		::std::uint64_t sh_size{};
		::std::uint32_t out_shndx{};
		::std::uint32_t sec_sym_idx{};
		::std::uint32_t member_begin{};
		::std::uint32_t member_count{};
		::std::uint32_t member_write_cursor{};
		::std::uint32_t rela_shndx{};
		::std::uint32_t rela_count{};
		::std::uint64_t rela_offset{};
	};

	using uint_word = typename elf_wire_types<Is64, IsBE>::uint_word;
	using sint_word = typename elf_wire_types<Is64, IsBE>::sint_word;
	constexpr ::std::uint32_t shn_loreserve_v{0xFF00u};
	constexpr ::std::uint16_t shn_xindex_v{0xFFFFu};
	constexpr ::std::uint32_t sht_symtab_shndx_v{18u};
	constexpr ::std::uint64_t merge_flag_mask{SHF_ALLOC_V | SHF_WRITE_V | SHF_EXECINSTR_V | SHF_TLS_V | SHF_GROUP_V};

	::std::size_t total_isecs{};
	::std::size_t total_input_syms{};
	for (auto const &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		if (obj.sections.size() > 1u)
		{
			total_isecs += obj.sections.size() - 1u;
		}
		total_input_syms += obj.symbols.size();
	}

	::std::size_t ht_cap{64u};
	while (ht_cap < (total_isecs * 2u + 16u))
	{
		ht_cap <<= 1u;
	}
	::std::size_t const ht_mask{ht_cap - 1u};
	struct sec_ht_slot
	{
		::std::uint64_t hash{};
		::std::uint32_t osec_idx{0xFFFFFFFFu};
	};
	::fast_ld::core::fld_vec<sec_ht_slot> sec_ht(ht_cap);

	::fast_ld::core::fld_vec<rel_out_sec> out_secs{};
	out_secs.reserve(total_isecs);
	::std::size_t placed_isecs{};

	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
		{
			elf_input_section &isec{obj.sections[si]};
			if (!isec.alive.load(::std::memory_order_relaxed) || isec.sh_type == SHT_GROUP_V ||
				(cfg.strip_debug && (isec.sh_flags & SHF_ALLOC_V) == 0u && isec.name.starts_with(".debug")))
			{
				continue;
			}
			::std::uint64_t const f_key{isec.sh_flags & merge_flag_mask};
			// A grouped section belongs to exactly one group, even when names match.
			bool const grouped{(isec.sh_flags & SHF_GROUP_V) != 0u};
			::std::uint64_t const seed{(grouped ? placed_isecs : 0u) ^ (static_cast<::std::uint64_t>(isec.sh_type) << 32u) ^ f_key ^ 0x9E3779B97F4A7C15ULL};
			::std::uint64_t h{::fast_ld::core::symbol_hash64(isec.name, seed)};
			if (h == 0u)
			{
				h = 1u;
			}
			::std::size_t probe{static_cast<::std::size_t>(h) & ht_mask};
			::std::uint32_t found{0xFFFFFFFFu};
			for (;;)
			{
				sec_ht_slot &sl{sec_ht[probe]};
				if (sl.osec_idx == 0xFFFFFFFFu)
				{
					found = static_cast<::std::uint32_t>(out_secs.size());
					sl.hash = h;
					sl.osec_idx = found;
					rel_out_sec nsec{};
					nsec.name = isec.name;
					nsec.sh_type = isec.sh_type;
					nsec.sh_flags = isec.sh_flags;
					nsec.sh_addralign = isec.sh_addralign;
					nsec.sh_entsize = isec.sh_entsize;
					out_secs.push_back(nsec);
					break;
				}
				if (!grouped && sl.hash == h)
				{
					rel_out_sec const &cand{out_secs[sl.osec_idx]};
					if (cand.sh_type == isec.sh_type &&
						((cand.sh_flags ^ isec.sh_flags) & merge_flag_mask) == 0u &&
						cand.name == isec.name)
					{
						found = sl.osec_idx;
						break;
					}
				}
				probe = (probe + 1u) & ht_mask;
			}
			rel_out_sec &osec{out_secs[found]};
			if (isec.sh_addralign > osec.sh_addralign)
			{
				osec.sh_addralign = isec.sh_addralign;
			}
			::std::uint64_t const aligned{::fast_ld::core::align_up(osec.sh_size, isec.sh_addralign)};
			isec.out_sec_idx = found;
			isec.out_sec_offset = aligned;
			osec.sh_size = aligned + isec.sh_size;
			++osec.member_count;
			osec.rela_count += static_cast<::std::uint32_t>(isec.relocs.size());
			++placed_isecs;
		}
	}

	// Build single flat CSR `flat_members` array (zero per-section `fld_vec` heap allocations!)
	::fast_ld::core::fld_vec<elf_input_section *> flat_members(placed_isecs);
	::std::uint32_t csr_off{};
	// SHT_GROUP headers must precede their members. Rebuild relocation membership
	// from each retained target, since input REL/RELA sections were normalized.
	struct rel_group
	{
		elf_input_section const *source{};
		::std::uint32_t shndx{};
		::std::uint32_t count{};
	};
	::fast_ld::core::fld_vec<rel_group> groups{};
	::std::uint32_t cur_shndx{1u};
	auto visit_group = [&](elf_input_section const &group, auto visit) {
		auto const &obj{objects[group.file_id]};
		for (::std::size_t w{1u}; w < group.sh_size / 4u; ++w)
		{
			auto const idx{::fast_ld::core::read_target<::std::uint32_t, IsBE>(group.data + w * 4u)};
			if (idx < obj.sections.size() && obj.sections[idx].out_sec_idx != 0xFFFFFFFFu)
			{
				visit(out_secs[obj.sections[idx].out_sec_idx]);
			}
		}
	};
	for (auto const &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (auto const &sec : obj.sections)
		{
			if (sec.sh_type != SHT_GROUP_V || sec.data == nullptr || sec.sh_size < 8u)
			{
				continue;
			}
			::std::uint32_t count{};
			visit_group(sec, [&](rel_out_sec const &os) { count += os.rela_count ? 2u : 1u; });
			if (count != 0u)
			{
				if (sec.sh_info == 0u || sec.sh_info >= obj.symbols.size())
				{
					diag.code = errc::invalid_argument;
					diag.message = ::fast_io::concat_fast_io("fast_ld: invalid group signature in ", obj.display_path);
					return false;
				}
				groups.push_back(rel_group{__builtin_addressof(sec), cur_shndx++, count});
			}
		}
	}
	for (auto &osec : out_secs)
	{
		osec.out_shndx = cur_shndx++;
		osec.member_begin = csr_off;
		osec.member_write_cursor = csr_off;
		csr_off += osec.member_count;
	}
	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
		{
			elf_input_section &isec{obj.sections[si]};
			if (!isec.alive.load(::std::memory_order_relaxed) || isec.sh_type == SHT_GROUP_V || isec.out_sec_idx == 0xFFFFFFFFu)
			{
				continue;
			}
			flat_members[out_secs[isec.out_sec_idx].member_write_cursor++] = __builtin_addressof(isec);
		}
	}

	bool const need_symtab_shndx{cur_shndx >= shn_loreserve_v};

	// Build unified `.symtab` + `.strtab` (locals first: section symbols + file locals; then globals!)
	string_table_builder strtab{};
	strtab.reserve(total_input_syms * 16u + 64u);
	::fast_ld::core::fld_vec<Sym> syms{};
	syms.reserve(out_secs.size() + total_input_syms + 16u);
	::fast_ld::core::fld_vec<::std::uint32_t> sym_ext_shndx{};
	if (need_symtab_shndx)
	{
		sym_ext_shndx.reserve(out_secs.size() + total_input_syms + 16u);
	}

	auto push_sym = [&](Sym s, ::std::uint32_t real_shndx, bool is_real_sec) -> ::std::uint32_t {
		::std::uint32_t const idx{static_cast<::std::uint32_t>(syms.size())};
		::std::uint32_t ext_val{};
		if (is_real_sec && real_shndx >= shn_loreserve_v)
		{
			s.st_shndx = shn_xindex_v;
			ext_val = real_shndx;
		}
		else
		{
			s.st_shndx = static_cast<::std::uint16_t>(real_shndx);
		}
		syms.push_back(s);
		if (need_symtab_shndx)
		{
			sym_ext_shndx.push_back(ext_val);
		}
		return idx;
	};

	(void)push_sym(Sym{}, 0u, false); // null sym 0

	for (auto &osec : out_secs)
	{
		Sym ss{};
		ss.st_name = 0u;
		ss.st_info = static_cast<::std::uint8_t>((STB_LOCAL_V << 4u) | STT_SECTION_V);
		osec.sec_sym_idx = push_sym(ss, osec.out_shndx, true);
	}

	// Single flat `flat_sym_remap` table `(file_id, local_sym_idx) -> out_sym_idx`
	::fast_ld::core::fld_vec<::std::size_t> sym_remap_base(objects.size());
	::std::size_t remap_total{};
	for (::std::size_t fi{}; fi != objects.size(); ++fi)
	{
		sym_remap_base[fi] = remap_total;
		if (objects[fi].alive.load(::std::memory_order_relaxed))
		{
			remap_total += objects[fi].symbols.size();
		}
	}
	::fast_ld::core::fld_vec<::std::uint32_t> flat_sym_remap(remap_total);

	for (::std::size_t fi{}; fi != objects.size(); ++fi)
	{
		elf_object_file &obj{objects[fi]};
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		::std::uint32_t *const fmap{flat_sym_remap.data() + sym_remap_base[fi]};
		for (::std::size_t si{1u}; si < obj.symbols.size(); ++si)
		{
			auto const &ls{obj.symbols[si]};
			if (ls.st_bind != STB_LOCAL_V)
			{
				continue;
			}
			if (ls.st_type == STT_SECTION_V)
			{
				if (ls.st_shndx < obj.sections.size() && obj.sections[ls.st_shndx].out_sec_idx != 0xFFFFFFFFu)
				{
					fmap[si] = out_secs[obj.sections[ls.st_shndx].out_sec_idx].sec_sym_idx;
				}
				continue;
			}
			Sym os{};
			os.st_name = strtab.add(obj.sym_name(ls));
			os.st_info = static_cast<::std::uint8_t>((STB_LOCAL_V << 4u) | ls.st_type);
			os.st_other = ls.st_vis;
			os.st_size = static_cast<uint_word>(ls.st_size);
			::std::uint32_t target_shndx{};
			bool is_real_sec{};
			if (ls.st_shndx == SHN_ABS_V)
			{
				target_shndx = SHN_ABS_V;
				os.st_value = static_cast<uint_word>(ls.st_value);
			}
			else if (ls.st_shndx < obj.sections.size() && obj.sections[ls.st_shndx].out_sec_idx != 0xFFFFFFFFu)
			{
				auto const &isec{obj.sections[ls.st_shndx]};
				target_shndx = out_secs[isec.out_sec_idx].out_shndx;
				is_real_sec = true;
				os.st_value = static_cast<uint_word>(isec.out_sec_offset + ls.st_value);
			}
			else
			{
				continue;
			}
			fmap[si] = push_sym(os, target_shndx, is_real_sec);
		}
	}

	// Local signature symbols may refer to the input group itself.
	for (auto const &g : groups)
	{
		auto const &sec{*g.source};
		auto const &obj{objects[sec.file_id]};
		auto const &ls{obj.symbols[sec.sh_info]};
		auto &mapped{flat_sym_remap[sym_remap_base[sec.file_id] + sec.sh_info]};
		if (mapped == 0u && ls.st_bind == STB_LOCAL_V)
		{
			Sym sig{};
			sig.st_name = strtab.add(obj.sym_name(ls));
			sig.st_info = ls.st_type;
			mapped = push_sym(sig, g.shndx, true);
		}
	}
	::std::uint32_t const first_global{static_cast<::std::uint32_t>(syms.size())};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> ordered{};
	collect_ordered_symbols(pool, symtab, ordered);
	for (auto *ptr : ordered)
	{
		auto &slot{*ptr};
		elf_symbol_payload &pl{slot.payload};
		Sym gs{};
		gs.st_name = strtab.add(slot.name());
		gs.st_info = static_cast<::std::uint8_t>((pl.st_bind << 4u) | pl.st_type);
		gs.st_other = pl.visibility.load(::std::memory_order_relaxed);
		gs.st_size = static_cast<uint_word>(pl.size);
		::std::uint32_t target_shndx{};
		bool is_real_sec{};
		if (pl.origin == sym_origin_tier::common_obj)
		{
			target_shndx = SHN_COMMON_V;
			gs.st_value = static_cast<uint_word>(pl.value == 0u ? 1u : pl.value);
		}
		else if (pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj)
		{
			if (pl.sec_idx == SHN_ABS_V)
			{
				target_shndx = SHN_ABS_V;
				gs.st_value = static_cast<uint_word>(pl.value);
			}
			else if (pl.file_id < objects.size() && pl.sec_idx < objects[pl.file_id].sections.size())
			{
				auto const &isec{objects[pl.file_id].sections[pl.sec_idx]};
				if (isec.out_sec_idx != 0xFFFFFFFFu)
				{
					target_shndx = out_secs[isec.out_sec_idx].out_shndx;
					is_real_sec = true;
					gs.st_value = static_cast<uint_word>(isec.out_sec_offset + pl.value);
				}
			}
		}
		pl.dynsym_idx = push_sym(gs, target_shndx, is_real_sec);
	}

	for (::std::size_t fi{}; fi != objects.size(); ++fi)
	{
		elf_object_file &obj{objects[fi]};
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		::std::uint32_t *const fmap{flat_sym_remap.data() + sym_remap_base[fi]};
		for (::std::size_t si{1u}; si < obj.symbols.size(); ++si)
		{
			auto &ls{obj.symbols[si]};
			if (ls.st_bind != STB_LOCAL_V)
			{
				elf_sym_slot_t *gslot{ls.global_slot};
				if (gslot == nullptr && !ls.name.empty())
				{
					gslot = symtab.find_prehashed(ls.name, ls.hash, ls.prefix8);
					ls.global_slot = gslot;
				}
				if (gslot != nullptr)
				{
					fmap[si] = gslot->payload.dynsym_idx;
				}
			}
		}
	}

	for (auto &osec : out_secs)
	{
		if (osec.rela_count != 0u)
		{
			osec.rela_shndx = cur_shndx++;
		}
	}

	::std::uint32_t const symtab_shndx{cur_shndx++};
	::std::uint32_t const symtab_shndx_sec{need_symtab_shndx ? cur_shndx++ : 0u};
	::std::uint32_t const strtab_shndx{cur_shndx++};
	::std::uint32_t const shstrtab_shndx{cur_shndx++};
	::std::uint32_t const total_shdrs{cur_shndx};

	string_table_builder shstrtab{};
	shstrtab.reserve(out_secs.size() * 24u + 128u);
	::fast_ld::core::fld_vec<Shdr> shdrs(total_shdrs);
	::std::uint64_t file_off{sizeof(Ehdr)};
	for (auto const &g : groups)
	{
		auto const &src{*g.source};
		auto &sh{shdrs[g.shndx]};
		sh.sh_name = shstrtab.add(src.name);
		sh.sh_type = SHT_GROUP_V;
		sh.sh_addralign = 4u;
		sh.sh_entsize = 4u;
		sh.sh_info = flat_sym_remap[sym_remap_base[src.file_id] + src.sh_info];
		sh.sh_link = symtab_shndx;
		sh.sh_offset = static_cast<uint_word>(file_off);
		sh.sh_size = static_cast<uint_word>((g.count + 1u) * 4u);
		file_off += (g.count + 1u) * 4u;
	}

	// Suffix-share `".rela" + osec.name` with `osec.name` (`r_name_off + 5u`) — zero temporary strings and ~50% smaller `.shstrtab`!
	for (auto &osec : out_secs)
	{
		Shdr &sh{shdrs[osec.out_shndx]};
		if (osec.rela_shndx != 0u)
		{
			::std::uint32_t const r_name_off{shstrtab.add_two(".rela", osec.name)};
			shdrs[osec.rela_shndx].sh_name = r_name_off;
			sh.sh_name = r_name_off + 5u;
		}
		else
		{
			sh.sh_name = shstrtab.add(osec.name);
		}
		sh.sh_type = osec.sh_type;
		sh.sh_flags = static_cast<uint_word>(osec.sh_flags);
		sh.sh_addralign = static_cast<uint_word>(osec.sh_addralign);
		sh.sh_entsize = static_cast<uint_word>(osec.sh_entsize);
		sh.sh_size = static_cast<uint_word>(osec.sh_size);
		if (osec.sh_type != SHT_NOBITS_V && osec.sh_size != 0u)
		{
			file_off = ::fast_ld::core::align_up(file_off, osec.sh_addralign);
			osec.sh_offset = file_off;
			sh.sh_offset = static_cast<uint_word>(file_off);
			file_off += osec.sh_size;
		}
		else
		{
			sh.sh_offset = static_cast<uint_word>(file_off);
		}
	}

	for (auto &osec : out_secs)
	{
		if (osec.rela_shndx == 0u)
		{
			continue;
		}
		Shdr &rsh{shdrs[osec.rela_shndx]};
		rsh.sh_type = SHT_RELA_V;
		rsh.sh_flags = SHF_INFO_LINK_V | (osec.sh_flags & SHF_GROUP_V);
		rsh.sh_link = symtab_shndx;
		rsh.sh_info = osec.out_shndx;
		rsh.sh_addralign = Is64 ? 8u : 4u;
		rsh.sh_entsize = sizeof(Rela);
		file_off = ::fast_ld::core::align_up(file_off, Is64 ? 8u : 4u);
		osec.rela_offset = file_off;
		rsh.sh_offset = static_cast<uint_word>(file_off);
		::std::uint64_t const rbytes{static_cast<::std::uint64_t>(osec.rela_count) * sizeof(Rela)};
		rsh.sh_size = static_cast<uint_word>(rbytes);
		file_off += rbytes;
	}

	::std::uint32_t const symtab_name{shstrtab.add(".symtab")};
	::std::uint32_t const symtab_shndx_name{need_symtab_shndx ? shstrtab.add(".symtab_shndx") : 0u};
	::std::uint32_t const strtab_name{shstrtab.add(".strtab")};
	::std::uint32_t const shstrtab_name{shstrtab.add(".shstrtab")};

	file_off = ::fast_ld::core::align_up(file_off, Is64 ? 8u : 4u);
	::std::uint64_t const symtab_off{file_off};
	::std::uint64_t const symtab_bytes{syms.size() * sizeof(Sym)};
	file_off += symtab_bytes;

	::std::uint64_t symtab_shndx_off{};
	::std::uint64_t symtab_shndx_bytes{};
	if (need_symtab_shndx)
	{
		file_off = ::fast_ld::core::align_up(file_off, 4u);
		symtab_shndx_off = file_off;
		symtab_shndx_bytes = sym_ext_shndx.size() * sizeof(::std::uint32_t);
		file_off += symtab_shndx_bytes;
	}

	::std::uint64_t const strtab_off{file_off};
	file_off += strtab.size();

	::std::uint64_t const shstrtab_off{file_off};
	file_off += shstrtab.size();

	file_off = ::fast_ld::core::align_up(file_off, Is64 ? 8u : 4u);
	::std::uint64_t const shdr_off{file_off};
	file_off += static_cast<::std::uint64_t>(total_shdrs) * sizeof(Shdr);

	if (total_shdrs >= shn_loreserve_v)
	{
		shdrs[0].sh_size = static_cast<uint_word>(total_shdrs);
	}
	if (shstrtab_shndx >= shn_loreserve_v)
	{
		shdrs[0].sh_link = shstrtab_shndx;
	}

	shdrs[symtab_shndx].sh_name = symtab_name;
	shdrs[symtab_shndx].sh_type = SHT_SYMTAB_V;
	shdrs[symtab_shndx].sh_offset = static_cast<uint_word>(symtab_off);
	shdrs[symtab_shndx].sh_size = static_cast<uint_word>(symtab_bytes);
	shdrs[symtab_shndx].sh_link = strtab_shndx;
	shdrs[symtab_shndx].sh_info = first_global;
	shdrs[symtab_shndx].sh_addralign = Is64 ? 8u : 4u;
	shdrs[symtab_shndx].sh_entsize = sizeof(Sym);

	if (need_symtab_shndx)
	{
		shdrs[symtab_shndx_sec].sh_name = symtab_shndx_name;
		shdrs[symtab_shndx_sec].sh_type = sht_symtab_shndx_v;
		shdrs[symtab_shndx_sec].sh_offset = static_cast<uint_word>(symtab_shndx_off);
		shdrs[symtab_shndx_sec].sh_size = static_cast<uint_word>(symtab_shndx_bytes);
		shdrs[symtab_shndx_sec].sh_link = symtab_shndx;
		shdrs[symtab_shndx_sec].sh_addralign = 4u;
		shdrs[symtab_shndx_sec].sh_entsize = 4u;
	}

	shdrs[strtab_shndx].sh_name = strtab_name;
	shdrs[strtab_shndx].sh_type = SHT_STRTAB_V;
	shdrs[strtab_shndx].sh_offset = static_cast<uint_word>(strtab_off);
	shdrs[strtab_shndx].sh_size = static_cast<uint_word>(strtab.size());
	shdrs[strtab_shndx].sh_addralign = 1u;

	shdrs[shstrtab_shndx].sh_name = shstrtab_name;
	shdrs[shstrtab_shndx].sh_type = SHT_STRTAB_V;
	shdrs[shstrtab_shndx].sh_offset = static_cast<uint_word>(shstrtab_off);
	shdrs[shstrtab_shndx].sh_size = static_cast<uint_word>(shstrtab.size());
	shdrs[shstrtab_shndx].sh_addralign = 1u;

#if defined(__cpp_exceptions)
	try
#endif
	{
		::fast_ld::core::transactional_output_file out{cfg.output_path, static_cast<::std::size_t>(file_off), false,
			cfg.reuse_output && !cfg.debug_compression, cfg.debug_compression != 0u};
		::std::byte *base{out.data()};
		if (out.reused_existing())
		{
			clear_elf_padding(base, shdrs, sizeof(Ehdr), shdr_off);
		}
		__builtin_memset(base, 0, sizeof(Ehdr));
		auto *eh{reinterpret_cast<Ehdr *>(base)};
		eh->e_ident[0] = 0x7Fu;
		eh->e_ident[1] = 'E';
		eh->e_ident[2] = 'L';
		eh->e_ident[3] = 'F';
		eh->e_ident[4] = Is64 ? ELFCLASS64_V : ELFCLASS32_V;
		eh->e_ident[5] = IsBE ? ELFDATA2MSB_V : ELFDATA2LSB_V;
		eh->e_ident[6] = EV_CURRENT_V;
		eh->e_ident[7] = static_cast<::std::uint8_t>(cfg.osabi);
		eh->e_type = ET_REL_V;
		eh->e_machine = Traits::e_machine;
		eh->e_version = EV_CURRENT_V;
		eh->e_shoff = static_cast<uint_word>(shdr_off);
		eh->e_flags = objects.empty() ? Traits::default_eflags : objects[0].e_flags;
		eh->e_ehsize = sizeof(Ehdr);
		eh->e_shentsize = sizeof(Shdr);
		eh->e_shnum = total_shdrs >= shn_loreserve_v ? static_cast<::std::uint16_t>(0u) : static_cast<::std::uint16_t>(total_shdrs);
		eh->e_shstrndx = shstrtab_shndx >= shn_loreserve_v ? shn_xindex_v : static_cast<::std::uint16_t>(shstrtab_shndx);

		for (auto const &g : groups)
		{
			auto *dst{base + static_cast<uint_word>(shdrs[g.shndx].sh_offset)};
			__builtin_memcpy(dst, g.source->data, 4u);
			visit_group(*g.source, [&](rel_out_sec const &os) {
				::fast_ld::core::write_target<::std::uint32_t, IsBE>(dst += 4u, os.out_shndx);
				if (os.rela_shndx != 0u)
				{
					::fast_ld::core::write_target<::std::uint32_t, IsBE>(dst += 4u, os.rela_shndx);
				}
			});
		}

		pool.parallel_for_index(out_secs.size(), [&](::std::size_t i, ::std::size_t) noexcept {
			auto const &osec{out_secs[i]};
			elf_input_section *const *const mem_beg{flat_members.data() + osec.member_begin};
			if (osec.sh_type != SHT_NOBITS_V && osec.sh_size != 0u)
			{
				::std::byte *const sec_dst{base + osec.sh_offset};
				::std::uint64_t prev_end{};
				for (::std::uint32_t mi{}; mi != osec.member_count; ++mi)
				{
					elf_input_section const *const isec{mem_beg[mi]};
					if (isec->out_sec_offset > prev_end)
					{
						__builtin_memset(sec_dst + prev_end, 0, static_cast<::std::size_t>(isec->out_sec_offset - prev_end));
					}
					if (isec->data != nullptr && isec->sh_size != 0u)
					{
						__builtin_memcpy(sec_dst + isec->out_sec_offset,
										 isec->data,
										 static_cast<::std::size_t>(isec->sh_size));
					}
					else if (isec->sh_size != 0u)
					{
						__builtin_memset(sec_dst + isec->out_sec_offset, 0, static_cast<::std::size_t>(isec->sh_size));
					}
					prev_end = isec->out_sec_offset + isec->sh_size;
				}
				if (osec.sh_size > prev_end)
				{
					__builtin_memset(sec_dst + prev_end, 0, static_cast<::std::size_t>(osec.sh_size - prev_end));
				}
			}
			if (osec.rela_shndx != 0u && osec.rela_count != 0u)
			{
				auto *out_r{reinterpret_cast<Rela *>(base + osec.rela_offset)};
				for (::std::uint32_t mi{}; mi != osec.member_count; ++mi)
				{
					elf_input_section const *const isec{mem_beg[mi]};
					elf_object_file const &obj{objects[isec->file_id]};
					::std::uint32_t const *const fmap{flat_sym_remap.data() + sym_remap_base[isec->file_id]};
					for (normalized_reloc const &nr : isec->relocs)
					{
						Rela orl{};
						orl.r_offset = static_cast<uint_word>(isec->out_sec_offset + nr.r_offset);
						::std::int64_t add{nr.r_addend};
						::std::uint32_t out_sym{};
						if (nr.r_sym < obj.symbols.size())
						{
							out_sym = fmap[nr.r_sym];
							auto const &ls{obj.symbols[nr.r_sym]};
							if (ls.st_bind == STB_LOCAL_V && ls.st_type == STT_SECTION_V && ls.st_shndx < obj.sections.size())
							{
								add += static_cast<::std::int64_t>(obj.sections[ls.st_shndx].out_sec_offset);
							}
						}
						::std::uint32_t const out_type{(nr.r_sym != 0u && out_sym == 0u) ? 0u : nr.r_type};
						orl.set_info(out_sym, out_type);
						orl.r_addend = static_cast<sint_word>(add);
						*out_r++ = orl;
					}
				}
			}
		});

		__builtin_memcpy(base + symtab_off, syms.data(), static_cast<::std::size_t>(symtab_bytes));
		if (need_symtab_shndx && symtab_shndx_bytes != 0u)
		{
			if constexpr (!IsBE)
			{
				__builtin_memcpy(base + symtab_shndx_off, sym_ext_shndx.data(), static_cast<::std::size_t>(symtab_shndx_bytes));
			}
			else
			{
				::std::byte *dst_x{base + symtab_shndx_off};
				for (::std::size_t xi{}; xi != sym_ext_shndx.size(); ++xi)
				{
					::fast_ld::core::write_target<::std::uint32_t, IsBE>(dst_x + xi * 4u, sym_ext_shndx[xi]);
				}
			}
		}
		__builtin_memcpy(base + strtab_off, strtab.bytes(), strtab.size());
		__builtin_memcpy(base + shstrtab_off, shstrtab.bytes(), shstrtab.size());
		__builtin_memcpy(base + shdr_off, shdrs.data(), static_cast<::std::size_t>(total_shdrs) * sizeof(Shdr));
		auto final_size{static_cast<::std::size_t>(file_off)};
		if (cfg.debug_compression && !compress_debug_sections<Is64, IsBE>(
				pool, cfg.debug_compression, cfg.compression_level, cfg.parallel_compression,
				base, shdrs, shstrtab.bytes(), final_size, diag))
		{
			return false;
		}
		out.commit(false, final_size);
		::fast_ld::core::maybe_cli_fast_exit_ok();
		return true;
	}
#if defined(__cpp_exceptions)
	catch (::fast_io::error)
	{
		diag.code = errc::io_failure;
		diag.message = ::fast_io::concat_fast_io("fast_ld: failed to write relocatable output ", cfg.output_path);
		return false;
	}
#endif
}

} // namespace fast_ld::elf
