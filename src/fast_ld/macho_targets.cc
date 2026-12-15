#include <fast_ld/macho/macho_linker.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#include <fast_io_crypto.h>

#include <fast_ld/core/arena_pool.h>
#include <fast_ld/core/concurrent_symtab.h>
#include <fast_ld/core/endian_simd.h>
#include <fast_ld/core/hash_buildid.h>
#include <fast_ld/core/leb128_zstd_zlib.h>
#include <fast_ld/core/output_engine.h>
#include <fast_ld/core/simd_reloc.h>

namespace fast_ld::macho
{

namespace
{

using ::fast_ld::core::encode_sleb128;
using ::fast_ld::core::encode_uleb128;
using ::fast_ld::core::fld_string;
using ::fast_ld::core::fld_vec;
using ::fast_ld::core::uleb128_size;

void append_uleb(fld_vec<::std::byte> &buf, ::std::uint64_t v)
{
	::std::byte tmp[10];
	::std::size_t const n{encode_uleb128(tmp, v)};
	for (::std::size_t i{}; i != n; ++i)
	{
		buf.push_back(tmp[i]);
	}
}

void append_sleb(fld_vec<::std::byte> &buf, ::std::int64_t v)
{
	::std::byte tmp[10];
	::std::size_t const n{encode_sleb128(tmp, v)};
	for (::std::size_t i{}; i != n; ++i)
	{
		buf.push_back(tmp[i]);
	}
}

[[nodiscard]] ::std::uint32_t parse_macos_ver_triplet(::std::string_view sv) noexcept
{
	::std::uint32_t parts[3]{14u, 0u, 0u};
	unsigned p{};
	::std::uint32_t acc{};
	bool any{};
	for (char c : sv)
	{
		if (c >= '0' && c <= '9')
		{
			acc = acc * 10u + static_cast<::std::uint32_t>(c - '0');
			any = true;
		}
		else if (c == '.')
		{
			if (p < 3u)
			{
				parts[p++] = acc;
			}
			acc = 0u;
			any = false;
		}
	}
	if (any && p < 3u)
	{
		parts[p] = acc;
	}
	return (parts[0] << 16u) | ((parts[1] & 0xFFu) << 8u) | (parts[2] & 0xFFu);
}

[[nodiscard]] ::std::string_view trim_fixed16(char const (&s)[16]) noexcept
{
	::std::size_t n{};
	while (n < 16u && s[n] != '\0')
	{
		++n;
	}
	return {s, n};
}

void write_fixed16(char (&dst)[16], ::std::string_view sv) noexcept
{
	__builtin_memset(dst, 0, 16u);
	__builtin_memcpy(dst, sv.data(), sv.size() < 16u ? sv.size() : 16u);
}

/// @brief Selects the matching architecture slice from an Apple Universal Fat binary (`0xCAFEBABE` / `0xCAFEBABF`).
[[nodiscard]] bool unwrap_macho_fat_slice(
	::std::byte const *&data,
	::std::size_t &size,
	macho_arch_kind desired_arch) noexcept
{
	if (size < 8u)
	{
		return false;
	}
	::std::uint32_t const magic{::fast_ld::core::read_be<::std::uint32_t>(data)};
	if (magic != FAT_MAGIC_BE_V && magic != FAT_MAGIC_64_BE_V)
	{
		return true;
	}
	bool const is_fat64{magic == FAT_MAGIC_64_BE_V};
	::std::uint32_t const nfat{::fast_ld::core::read_be<::std::uint32_t>(data + 4u)};
	::std::size_t const ent_sz{is_fat64 ? 32u : 20u};
	if (8u + nfat * ent_sz > size)
	{
		return false;
	}
	::std::uint32_t const want_cpu{
		desired_arch == macho_arch_kind::arm64 ? CPU_TYPE_ARM64_V : CPU_TYPE_X86_64_V};
	for (::std::uint32_t i{}; i != nfat; ++i)
	{
		::std::byte const *ep{data + 8u + i * ent_sz};
		::std::uint32_t const cputype{::fast_ld::core::read_be<::std::uint32_t>(ep + 0u)};
		::std::uint64_t const off{is_fat64 ? ::fast_ld::core::read_be<::std::uint64_t>(ep + 8u)
										   : ::fast_ld::core::read_be<::std::uint32_t>(ep + 8u)};
		::std::uint64_t const sz{is_fat64 ? ::fast_ld::core::read_be<::std::uint64_t>(ep + 16u)
										  : ::fast_ld::core::read_be<::std::uint32_t>(ep + 12u)};
		if ((desired_arch == macho_arch_kind::auto_detect &&
			 (cputype == CPU_TYPE_X86_64_V || cputype == CPU_TYPE_ARM64_V)) ||
			cputype == want_cpu)
		{
			if (off + sz <= size)
			{
				data += off;
				size = static_cast<::std::size_t>(sz);
				return true;
			}
		}
	}
	return false;
}

struct macho_sec_chunk
{
	::std::uint32_t file_id{};
	::std::uint32_t sec_num_1based{};
	::std::string_view segname{};
	::std::string_view sectname{};
	::std::uint64_t in_addr{};
	::std::uint64_t size{};
	::std::uint32_t align_p2{};
	::std::uint32_t flags{};
	::std::byte const *data{};
	fld_vec<MachoRelocInfo> relocs{};
	bool alive{true};
	bool gc_visited{};
	::std::uint32_t out_sec_idx{0xFFFFFFFFu};
	::std::uint64_t out_va{};
};

struct macho_sym_rec
{
	::std::string_view name{};
	::std::uint64_t name_hash{};
	::std::uint8_t n_type{};
	::std::uint8_t n_sect{}; // 1-based section index
	::std::uint16_t n_desc{};
	::std::uint64_t n_value{};
	void *global_slot{};
};

struct macho_sym_lut_entry
{
	::std::uint64_t final_va{};
	::std::uint64_t got_and_local{}; // `(got_slot_va & ~1ULL) | (sym_is_local ? 1ULL : 0ULL)`
};

struct macho_obj_file
{
	::std::uint32_t file_id{};
	::std::uint32_t priority_order{};
	::std::string_view display_path{};
	::std::byte const *raw_data{};
	::std::size_t raw_size{};
	macho_arch_kind arch{macho_arch_kind::auto_detect};
	bool is_lazy{};
	movable_atomic<bool> alive{true};

	fld_vec<macho_sec_chunk> sections{}; // 0 unused; 1..N are 1-based Mach-O section indices!
	fld_vec<macho_sym_rec> symbols{};
	fld_vec<macho_sym_lut_entry> sym_lut{};
};

struct macho_dylib_file
{
	::std::uint32_t dylib_id{}; // 0-based in `dylibs` vector
	::std::uint32_t priority_order{};
	::std::string_view install_name{};
	fld_vec<::std::string_view> exports{};
	movable_atomic<bool> is_needed{false};
	::std::uint32_t out_ordinal{1u}; // 1-based Mach-O two-level namespace ordinal!
};

enum class macho_sym_tier : ::std::uint8_t
{
	strong_obj = 1,
	weak_or_common = 2,
	dylib_import = 3,
	linker_synth = 4,
	undefined = 7
};

struct macho_global_payload
{
	::std::atomic<::std::uint64_t> best_rank{static_cast<::std::uint64_t>(macho_sym_tier::undefined) << 56u};
	::std::atomic<bool> referenced{false};
	::std::atomic<bool> needs_got{false};
	::std::atomic<bool> needs_stub{false};
	::std::atomic<bool> has_data_bind{false};
	::std::atomic<::std::uint64_t> common_size{0ULL};

	macho_sym_tier origin{macho_sym_tier::undefined};
	::std::uint32_t file_id{0xFFFFFFFFu};
	::std::uint32_t sym_idx{0xFFFFFFFFu};
	::std::uint32_t common_align_p2{3u};
	::std::uint32_t got_idx{0xFFFFFFFFu};
	::std::uint32_t stub_idx{0xFFFFFFFFu};
	::std::uint64_t final_va{};
};

using macho_symtab_t = ::fast_ld::core::concurrent_symbol_table<macho_global_payload>;
using macho_sym_slot_t = typename macho_symtab_t::slot_type;

[[nodiscard]] bool parse_macho_object(macho_obj_file &obj, link_diagnostic &diag) noexcept
{
	if (obj.raw_size < sizeof(MachHeader64)) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("ld64.fld: truncated Mach-O header in ", obj.display_path);
		return false;
	}
	auto const *mh{reinterpret_cast<MachHeader64 const *>(obj.raw_data)};
	if (mh->magic != MH_MAGIC_64_V) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("ld64.fld: unsupported Mach-O magic in ", obj.display_path);
		return false;
	}
	obj.arch = (mh->cputype == CPU_TYPE_ARM64_V) ? macho_arch_kind::arm64 : macho_arch_kind::x86_64;

	::std::size_t cmd_off{sizeof(MachHeader64)};
	::std::uint32_t const ncmds{mh->ncmds};
	obj.sections.clear();
	obj.sections.push_back(macho_sec_chunk{}); // index 0 dummy

	SymtabCommand const *sym_cmd{};
	for (::std::uint32_t ci{}; ci != ncmds; ++ci)
	{
		if (cmd_off + sizeof(LoadCommandHdr) > obj.raw_size)
		{
			return false;
		}
		auto const *lc{reinterpret_cast<LoadCommandHdr const *>(obj.raw_data + cmd_off)};
		if (lc->cmdsize < sizeof(LoadCommandHdr) || cmd_off + lc->cmdsize > obj.raw_size)
		{
			return false;
		}
		if (lc->cmd == LC_SEGMENT_64_V && lc->cmdsize >= sizeof(SegmentCommand64))
		{
			auto const *seg{reinterpret_cast<SegmentCommand64 const *>(obj.raw_data + cmd_off)};
			::std::uint32_t const nsects{seg->nsects};
			if (sizeof(SegmentCommand64) + static_cast<::std::size_t>(nsects) * sizeof(Section64) <= lc->cmdsize)
			{
				auto const *secs{reinterpret_cast<Section64 const *>(obj.raw_data + cmd_off + sizeof(SegmentCommand64))};
				for (::std::uint32_t si{}; si != nsects; ++si)
				{
					Section64 const &s{secs[si]};
					macho_sec_chunk sc{};
					sc.file_id = obj.file_id;
					sc.sec_num_1based = static_cast<::std::uint32_t>(obj.sections.size());
					sc.segname = trim_fixed16(s.segname);
					sc.sectname = trim_fixed16(s.sectname);
					sc.in_addr = s.addr;
					sc.size = s.size;
					sc.align_p2 = s.align > 16u ? 16u : static_cast<::std::uint32_t>(s.align);
					sc.flags = s.flags;
					if ((s.flags & 0xFFu) != S_ZEROFILL_V && s.size != 0u)
					{
						if (static_cast<::std::uint64_t>(s.offset) + s.size > obj.raw_size)
						{
							return false;
						}
						sc.data = obj.raw_data + s.offset;
					}
					if (sc.segname == "__LD" || sc.sectname == "__compact_unwind" || sc.segname == "__DWARF")
					{
						sc.alive = false;
					}
					if (s.nreloc != 0u)
					{
						if (static_cast<::std::uint64_t>(s.reloff) + static_cast<::std::uint64_t>(s.nreloc) * sizeof(MachoRelocInfo) > obj.raw_size)
						{
							return false;
						}
						auto const *rels{reinterpret_cast<MachoRelocInfo const *>(obj.raw_data + s.reloff)};
						sc.relocs.resize(s.nreloc);
						__builtin_memcpy(sc.relocs.data(), rels, static_cast<::std::size_t>(s.nreloc) * sizeof(MachoRelocInfo));
					}
					obj.sections.push_back(::std::move(sc));
				}
			}
		}
		else if (lc->cmd == LC_SYMTAB_V && lc->cmdsize >= sizeof(SymtabCommand))
		{
			sym_cmd = reinterpret_cast<SymtabCommand const *>(obj.raw_data + cmd_off);
		}
		cmd_off += lc->cmdsize;
	}

	if (sym_cmd != nullptr && sym_cmd->nsyms != 0u)
	{
		if (static_cast<::std::uint64_t>(sym_cmd->symoff) + static_cast<::std::uint64_t>(sym_cmd->nsyms) * sizeof(Nlist64) > obj.raw_size ||
			static_cast<::std::uint64_t>(sym_cmd->stroff) + sym_cmd->strsize > obj.raw_size)
		{
			return false;
		}
		auto const *nlists{reinterpret_cast<Nlist64 const *>(obj.raw_data + sym_cmd->symoff)};
		char const *strtab{reinterpret_cast<char const *>(obj.raw_data + sym_cmd->stroff)};
		::std::size_t const strsz{sym_cmd->strsize};
		obj.symbols.resize(sym_cmd->nsyms);
		for (::std::uint32_t i{}; i != sym_cmd->nsyms; ++i)
		{
			Nlist64 const &nl{nlists[i]};
			macho_sym_rec &dst{obj.symbols[i]};
			dst.n_type = nl.n_type;
			dst.n_sect = nl.n_sect;
			dst.n_desc = nl.n_desc;
			dst.n_value = nl.n_value;
			if (nl.n_strx < strsz)
			{
				char const *p{strtab + nl.n_strx};
				dst.name = ::std::string_view{p, ::fast_ld::core::simd::find_nul_fast(p, strsz - nl.n_strx)};
				if ((dst.n_type & N_EXT_V) != 0u && !dst.name.empty())
				{
					dst.name_hash = ::fast_ld::core::hash_symbol_name(dst.name);
				}
			}
		}
	}
	return true;
}

/// @brief Parses a Mach-O `.dylib` (`MH_DYLIB`) extracting its `LC_ID_DYLIB` install_name & exported global symbols!
[[nodiscard]] bool parse_macho_dylib(
	::std::byte const *data,
	::std::size_t size,
	::std::string_view fallback_path,
	::std::uint32_t priority,
	macho_dylib_file &out_dylib) noexcept
{
	if (size < sizeof(MachHeader64))
	{
		return false;
	}
	auto const *mh{reinterpret_cast<MachHeader64 const *>(data)};
	if (mh->magic != MH_MAGIC_64_V)
	{
		return false;
	}
	out_dylib.priority_order = priority;
	out_dylib.install_name = fallback_path;

	::std::size_t cmd_off{sizeof(MachHeader64)};
	SymtabCommand const *sym_cmd{};
	for (::std::uint32_t ci{}; ci != mh->ncmds && cmd_off + sizeof(LoadCommandHdr) <= size; ++ci)
	{
		auto const *lc{reinterpret_cast<LoadCommandHdr const *>(data + cmd_off)};
		if (lc->cmdsize < sizeof(LoadCommandHdr) || cmd_off + lc->cmdsize > size)
		{
			break;
		}
		if (lc->cmd == LC_ID_DYLIB_V && lc->cmdsize >= 24u)
		{
			::std::uint32_t const str_off{::fast_ld::core::read_le<::std::uint32_t>(data + cmd_off + 8u)};
			if (str_off < lc->cmdsize)
			{
				char const *p{reinterpret_cast<char const *>(data + cmd_off + str_off)};
				out_dylib.install_name = ::std::string_view{p, ::fast_ld::core::simd::find_nul_fast(p, lc->cmdsize - str_off)};
			}
		}
		else if (lc->cmd == LC_SYMTAB_V && lc->cmdsize >= sizeof(SymtabCommand))
		{
			sym_cmd = reinterpret_cast<SymtabCommand const *>(data + cmd_off);
		}
		cmd_off += lc->cmdsize;
	}

	if (sym_cmd != nullptr &&
		static_cast<::std::uint64_t>(sym_cmd->symoff) + static_cast<::std::uint64_t>(sym_cmd->nsyms) * sizeof(Nlist64) <= size &&
		static_cast<::std::uint64_t>(sym_cmd->stroff) + sym_cmd->strsize <= size)
	{
		auto const *nlists{reinterpret_cast<Nlist64 const *>(data + sym_cmd->symoff)};
		char const *strtab{reinterpret_cast<char const *>(data + sym_cmd->stroff)};
		::std::size_t const strsz{sym_cmd->strsize};
		for (::std::uint32_t i{}; i != sym_cmd->nsyms; ++i)
		{
			Nlist64 const &nl{nlists[i]};
			if ((nl.n_type & N_EXT_V) != 0u && (nl.n_type & N_PEXT_V) == 0u && (nl.n_type & N_TYPE_MASK_V) != N_UNDF_V &&
				nl.n_strx < strsz)
			{
				char const *p{strtab + nl.n_strx};
				::std::string_view const nm{p, ::fast_ld::core::simd::find_nul_fast(p, strsz - nl.n_strx)};
				if (!nm.empty())
				{
					out_dylib.exports.push_back(nm);
				}
			}
		}
	}
	return true;
}

/// @brief Parses an Apple Text-Based Dylib Stub (`.tbd` v3 / v4 YAML: `install-name:` + `symbols:` / `weak-symbols:`),
///        preserving the primary umbrella `install-name:` across multi-document `--- !tapi-tbd` re-exports (`libSystem.tbd`, `libc++.tbd`)
///        and filtering `targets:` blocks by architecture!
void parse_macho_tbd(
	::std::string_view text,
	::std::string_view fallback_path,
	::std::uint32_t priority,
	macho_arch_kind desired_arch,
	::fast_ld::core::concurrent_bump_arena &arena,
	macho_dylib_file &out_dylib)
{
	out_dylib.priority_order = priority;
	out_dylib.install_name = fallback_path;

	bool has_install_name{};
	bool target_arch_match{true};
	bool in_targets{};
	bool in_syms{};

	auto line_matches_arch = [&](::std::string_view sv) noexcept -> bool {
		if (desired_arch == macho_arch_kind::arm64)
		{
			return sv.find("arm64") != ::std::string_view::npos;
		}
		if (desired_arch == macho_arch_kind::x86_64)
		{
			return sv.find("x86_64") != ::std::string_view::npos;
		}
		return true;
	};

	::std::size_t pos{};
	while (pos < text.size())
	{
		::std::size_t const eol{text.find('\n', pos)};
		::std::string_view line{
			(eol == ::std::string_view::npos) ? text.substr(pos) : text.substr(pos, eol - pos)};
		pos = (eol == ::std::string_view::npos) ? text.size() : (eol + 1u);

		while (!line.empty() && static_cast<unsigned char>(line.front()) <= 0x20u)
		{
			line.remove_prefix(1u);
		}
		while (!line.empty() && static_cast<unsigned char>(line.back()) <= 0x20u)
		{
			line.remove_suffix(1u);
		}
		if (line.empty() || line.front() == '#')
		{
			continue;
		}
		if (line.starts_with("---") || line.starts_with("..."))
		{
			target_arch_match = true;
			in_targets = false;
			in_syms = false;
			continue;
		}

		if (in_targets)
		{
			if (line_matches_arch(line))
			{
				target_arch_match = true;
			}
			if (line.find(']') != ::std::string_view::npos)
			{
				in_targets = false;
			}
			continue;
		}

		if (line.starts_with("install-name:"))
		{
			in_syms = false;
			if (!has_install_name)
			{
				::std::string_view v{line.substr(13u)};
				while (!v.empty() && (v.front() == ' ' || v.front() == '\'' || v.front() == '"'))
				{
					v.remove_prefix(1u);
				}
				while (!v.empty() && (v.back() == ' ' || v.back() == '\'' || v.back() == '"'))
				{
					v.remove_suffix(1u);
				}
				if (!v.empty())
				{
					out_dylib.install_name = arena.intern_string(v);
					has_install_name = true;
				}
			}
			continue;
		}

		if (line.starts_with("targets:") || line.starts_with("- targets:"))
		{
			in_syms = false;
			if (desired_arch == macho_arch_kind::auto_detect)
			{
				target_arch_match = true;
			}
			else if (line.find('[') != ::std::string_view::npos)
			{
				target_arch_match = line_matches_arch(line);
			}
			else
			{
				target_arch_match = false;
			}
			in_targets = (line.find(']') == ::std::string_view::npos);
			continue;
		}

		if (line.starts_with("archs:") || line.starts_with("- archs:"))
		{
			in_syms = false;
			if (desired_arch != macho_arch_kind::auto_detect && line.find('[') != ::std::string_view::npos)
			{
				target_arch_match = line_matches_arch(line);
			}
			continue;
		}

		if (line.starts_with("symbols:"))
		{
			in_syms = true;
			line.remove_prefix(8u);
		}
		else if (line.starts_with("weak-symbols:"))
		{
			in_syms = true;
			line.remove_prefix(13u);
		}
		else if (in_syms && line.front() != '\'' && line.front() != '"' && line.front() != '[' &&
				 line.find(':') != ::std::string_view::npos)
		{
			in_syms = false;
			continue;
		}

		if (in_syms)
		{
			bool const closes_bracket{line.find(']') != ::std::string_view::npos};
			if (target_arch_match)
			{
				::std::size_t k{};
				while (k < line.size())
				{
					while (k < line.size() && (line[k] == ' ' || line[k] == '\t' || line[k] == '[' ||
											   line[k] == ']' || line[k] == ',' || line[k] == '\'' || line[k] == '"'))
					{
						++k;
					}
					::std::size_t const beg{k};
					while (k < line.size() && line[k] != ' ' && line[k] != '\t' && line[k] != '[' &&
						   line[k] != ']' && line[k] != ',' && line[k] != '\'' && line[k] != '"')
					{
						++k;
					}
					::std::string_view const tok{line.substr(beg, k - beg)};
					if (!tok.empty() && (tok[0] == '_' || tok == "dyld_stub_binder"))
					{
						// `text` points directly into `owned_files` mmap buffer for the entire link (zero arena copy!).
						out_dylib.exports.push_back(tok);
					}
				}
			}
			if (closes_bracket)
			{
				in_syms = false;
			}
		}
	}
}

/// @brief Builds a flat Mach-O `LC_DYLD_INFO_ONLY` Export Trie (1 root node with sorted terminal edges for exported symbols)!
void build_macho_export_trie(
	fld_vec<::std::pair<::std::string_view, ::std::uint64_t>> const &exports,
	fld_vec<::std::byte> &out_trie)
{
	out_trie.clear();
	if (exports.empty())
	{
		return;
	}
	// Two-pass fixed-point offset computation for 1 root node -> N leaf terminal nodes:
	fld_vec<::std::size_t> leaf_sizes(exports.size(), 0u);
	fld_vec<::std::size_t> leaf_offsets(exports.size(), 0u);
	for (::std::size_t i{}; i != exports.size(); ++i)
	{
		::std::size_t const info_sz{1u /* flags=0 */ + uleb128_size(exports[i].second)};
		leaf_sizes[i] = uleb128_size(info_sz) + info_sz + 1u /* 0 children */;
	}

	::std::size_t root_sz{32u};
	for (unsigned iter{}; iter != 4u; ++iter)
	{
		::std::size_t cur{root_sz};
		for (::std::size_t i{}; i != exports.size(); ++i)
		{
			leaf_offsets[i] = cur;
			cur += leaf_sizes[i];
		}
		::std::size_t new_root{1u /* terminal_size = 0 */ + uleb128_size(exports.size())};
		for (::std::size_t i{}; i != exports.size(); ++i)
		{
			new_root += exports[i].first.size() + 1u + uleb128_size(leaf_offsets[i]);
		}
		root_sz = new_root;
	}

	out_trie.push_back(::std::byte{0x00u}); // root is non-terminal
	append_uleb(out_trie, exports.size());
	for (::std::size_t i{}; i != exports.size(); ++i)
	{
		for (char c : exports[i].first)
		{
			out_trie.push_back(static_cast<::std::byte>(static_cast<unsigned char>(c)));
		}
		out_trie.push_back(::std::byte{0x00u});
		append_uleb(out_trie, leaf_offsets[i]);
	}
	for (::std::size_t i{}; i != exports.size(); ++i)
	{
		::std::size_t const info_sz{1u + uleb128_size(exports[i].second)};
		append_uleb(out_trie, info_sz);
		out_trie.push_back(::std::byte{0x00u}); // EXPORT_SYMBOL_FLAGS_KIND_REGULAR
		append_uleb(out_trie, exports[i].second);
		out_trie.push_back(::std::byte{0x00u}); // 0 children
	}
	while ((out_trie.size() & 7u) != 0u)
	{
		out_trie.push_back(::std::byte{0x00u});
	}
}

/// @brief Computes the exact byte size of an Apple `CS_SuperBlob` + `CS_CodeDirectory` v0x20400 SHA-256 ad-hoc signature!
[[nodiscard]] ::std::size_t compute_adhoc_codesign_size(::std::size_t code_limit, ::std::string_view ident) noexcept
{
	::std::size_t const num_pages{(code_limit + 4095u) / 4096u};
	::std::size_t const cd_hdr{88u}; // CS_CodeDirectory v0x20400 (with execSegBase/Limit/Flags)
	::std::size_t const ident_padded{::fast_ld::core::align_up(ident.size() + 1u, 4u)};
	::std::size_t const cd_total{cd_hdr + ident_padded + num_pages * 32u};
	::std::size_t const superblob_total{12u /* SuperBlob */ + 8u /* 1 BlobIndex */ + cd_total};
	return ::fast_ld::core::align_up(superblob_total, 16u);
}

/// @brief Parallel multi-core SHA-256 Apple `LC_CODE_SIGNATURE` writer (`CSMAGIC_EMBEDDED_SIGNATURE` + `CSMAGIC_CODEDIRECTORY`)!
void write_adhoc_codesign_parallel(
	::fast_ld::core::linker_thread_pool &pool,
	::std::byte *file_base,
	::std::size_t code_limit,
	::std::size_t sig_size,
	::std::string_view ident,
	::std::uint64_t text_file_off,
	::std::uint64_t text_file_sz,
	bool is_main_binary) noexcept
{
	::std::byte *sig{file_base + code_limit};
	__builtin_memset(sig, 0, sig_size);

	::std::size_t const num_pages{(code_limit + 4095u) / 4096u};
	constexpr ::std::uint32_t cd_hdr_sz{88u};
	::std::uint32_t const ident_off{cd_hdr_sz};
	::std::uint32_t const hash_off{static_cast<::std::uint32_t>(
		cd_hdr_sz + ::fast_ld::core::align_up(ident.size() + 1u, 4u))};
	::std::uint32_t const cd_len{static_cast<::std::uint32_t>(hash_off + num_pages * 32u)};
	::std::uint32_t const sb_len{20u + cd_len};

	// SuperBlob (`0xFADE0CC0`, Big-Endian!)
	::fast_ld::core::write_be<::std::uint32_t>(sig + 0u, 0xFADE0CC0u);
	::fast_ld::core::write_be<::std::uint32_t>(sig + 4u, sb_len);
	::fast_ld::core::write_be<::std::uint32_t>(sig + 8u, 1u);   // count = 1
	::fast_ld::core::write_be<::std::uint32_t>(sig + 12u, 0u);  // CSSLOT_CODEDIRECTORY = 0
	::fast_ld::core::write_be<::std::uint32_t>(sig + 16u, 20u); // offset = 20

	// CodeDirectory (`0xFADE0C02`, version `0x00020400`, flags `CS_ADHOC = 0x00000002`)
	::std::byte *cd{sig + 20u};
	::fast_ld::core::write_be<::std::uint32_t>(cd + 0u, 0xFADE0C02u);
	::fast_ld::core::write_be<::std::uint32_t>(cd + 4u, cd_len);
	::fast_ld::core::write_be<::std::uint32_t>(cd + 8u, 0x00020400u);
	::fast_ld::core::write_be<::std::uint32_t>(cd + 12u, 0x00020002u); // CS_ADHOC | CS_LINKER_SIGNED
	::fast_ld::core::write_be<::std::uint32_t>(cd + 16u, hash_off);
	::fast_ld::core::write_be<::std::uint32_t>(cd + 20u, ident_off);
	::fast_ld::core::write_be<::std::uint32_t>(cd + 24u, 0u); // nSpecialSlots = 0
	::fast_ld::core::write_be<::std::uint32_t>(cd + 28u, static_cast<::std::uint32_t>(num_pages));
	::fast_ld::core::write_be<::std::uint32_t>(cd + 32u, static_cast<::std::uint32_t>(code_limit));
	cd[36] = ::std::byte{32u};                                  // hashSize = 32 (SHA-256)
	cd[37] = ::std::byte{2u};                                   // hashType = CS_HASHTYPE_SHA256 (2)
	cd[38] = ::std::byte{0u};                                   // platform
	cd[39] = ::std::byte{12u};                                  // pageSize = 2^12 = 4096B
	::fast_ld::core::write_be<::std::uint32_t>(cd + 40u, 0u);   // spare2
	::fast_ld::core::write_be<::std::uint32_t>(cd + 44u, 0u);   // scatterOffset
	::fast_ld::core::write_be<::std::uint32_t>(cd + 48u, 0u);   // teamOffset
	::fast_ld::core::write_be<::std::uint32_t>(cd + 52u, 0u);   // spare3
	::fast_ld::core::write_be<::std::uint64_t>(cd + 56u, 0ULL); // codeLimit64
	::fast_ld::core::write_be<::std::uint64_t>(cd + 64u, text_file_off);
	::fast_ld::core::write_be<::std::uint64_t>(cd + 72u, text_file_sz);
	::fast_ld::core::write_be<::std::uint64_t>(cd + 80u, is_main_binary ? 1ULL : 0ULL); // CS_EXECSEG_MAIN_BINARY

	__builtin_memcpy(cd + ident_off, ident.data(), ident.size());

	// Hash 4 KiB pages in parallel using `fast_io::sha256_context` (hardware SHA-NI / ARMv8-SHA2) with 32 KiB grain!
	::std::byte *hashes_dst{cd + hash_off};
	pool.parallel_for_index(num_pages, [&](::std::size_t pi, ::std::size_t) noexcept {
		::std::size_t const beg{pi * 4096u};
		::std::size_t const end{(beg + 4096u < code_limit) ? (beg + 4096u) : code_limit};
		::fast_io::sha256_context sha{};
		sha.update(file_base + beg, file_base + end);
		sha.do_final();
		sha.digest_to_byte_ptr(hashes_dst + pi * 32u); }, 8u);
}

} // namespace

errc link_macho_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept
{
	::fast_ld::core::concurrent_bump_arena arena{};
	fld_vec<::std::string_view> args{};
	::fast_ld::core::expand_response_arguments(raw_args, num_raw_args, arena, args);

	macho_link_config cfg{};
	for (::std::size_t i{}; i < args.size(); ++i)
	{
		::std::string_view const a{args[i]};
		if (a.empty())
		{
			continue;
		}
		if (a == "-v" || a == "--version")
		{
			cfg.print_version_only = true;
			continue;
		}
		if (a == "-help" || a == "--help")
		{
			cfg.print_help_only = true;
			continue;
		}
		if (a == "-o" && i + 1u < args.size())
		{
			cfg.output_path = args[++i];
			continue;
		}
		if (a == "-arch" && i + 1u < args.size())
		{
			::std::string_view const ar{args[++i]};
			cfg.arch = (ar == "arm64" || ar == "arm64e" || ar == "aarch64")
						   ? macho_arch_kind::arm64
						   : macho_arch_kind::x86_64;
			continue;
		}
		if (a == "-dylib")
		{
			cfg.output_kind = macho_output_kind::mh_dylib;
			continue;
		}
		if (a == "-bundle")
		{
			cfg.output_kind = macho_output_kind::mh_bundle;
			continue;
		}
		if (a == "-r")
		{
			cfg.output_kind = macho_output_kind::mh_object;
			cfg.adhoc_codesign = false;
			continue;
		}
		if (a.starts_with("--threads="))
		{
			::std::uint64_t t{};
			if (::fast_ld::core::scan_dec_u64_fast(a.substr(10u), t))
			{
				cfg.thread_count = static_cast<::std::size_t>(t);
			}
			continue;
		}
		if (a == "-execute")
		{
			cfg.output_kind = macho_output_kind::mh_execute;
			continue;
		}
		if (a == "-e" && i + 1u < args.size())
		{
			cfg.entry_symbol = args[++i];
			continue;
		}
		if ((a == "-install_name" || a == "-dylib_install_name") && i + 1u < args.size())
		{
			cfg.install_name = args[++i];
			continue;
		}
		if (a == "-syslibroot" && i + 1u < args.size())
		{
			cfg.syslibroot = args[++i];
			continue;
		}
		if (a == "-rpath" && i + 1u < args.size())
		{
			cfg.rpaths.push_back(args[++i]);
			continue;
		}
		if (a == "-L" && i + 1u < args.size())
		{
			cfg.library_paths.push_back(args[++i]);
			continue;
		}
		if (a.starts_with("-L") && a.size() > 2u)
		{
			cfg.library_paths.push_back(a.substr(2u));
			continue;
		}
		if (a == "-F" && i + 1u < args.size())
		{
			cfg.framework_paths.push_back(args[++i]);
			continue;
		}
		if (a.starts_with("-F") && a.size() > 2u)
		{
			cfg.framework_paths.push_back(a.substr(2u));
			continue;
		}
		if (a == "-l" && i + 1u < args.size())
		{
			cfg.inputs.push_back(macho_cli_input{args[++i], true, false, false});
			continue;
		}
		if (a.starts_with("-l") && a.size() > 2u && a != "-lto_library")
		{
			cfg.inputs.push_back(macho_cli_input{a.substr(2u), true, false, false});
			continue;
		}
		if (a == "-lto_library" && i + 1u < args.size())
		{
			cfg.lto.explicit_liblto_path = args[++i];
			continue;
		}
		if (a == "-framework" && i + 1u < args.size())
		{
			cfg.inputs.push_back(macho_cli_input{args[++i], false, true, false});
			continue;
		}
		if (a == "-force_load" && i + 1u < args.size())
		{
			cfg.inputs.push_back(macho_cli_input{args[++i], false, false, true});
			continue;
		}
		if (a == "-u" && i + 1u < args.size())
		{
			cfg.force_undefined.push_back(args[++i]);
			continue;
		}
		if (a == "-dead_strip")
		{
			cfg.dead_strip = true;
			continue;
		}
		if (a == "-export_dynamic")
		{
			cfg.export_dynamic = true;
			continue;
		}
		if (a == "-adhoc_codesign")
		{
			cfg.adhoc_codesign = true;
			continue;
		}
		if (a == "-no_adhoc_codesign")
		{
			cfg.adhoc_codesign = false;
			continue;
		}
		if (a == "-nostdlib" || a == "-static")
		{
			cfg.no_system_dylib = (a == "-static");
			continue;
		}
		if (a == "-undefined" && i + 1u < args.size())
		{
			if (args[++i] == "dynamic_lookup")
			{
				cfg.allow_undefined_dynamic_lookup = true;
			}
			continue;
		}
		if (a == "-platform_version" && i + 3u < args.size())
		{
			(void)args[++i]; // platform ("macos")
			cfg.minos_encoded = parse_macos_ver_triplet(args[++i]);
			cfg.sdk_encoded = parse_macos_ver_triplet(args[++i]);
			continue;
		}
		if ((a == "-macosx_version_min" || a == "-macos_version_min") && i + 1u < args.size())
		{
			cfg.minos_encoded = parse_macos_ver_triplet(args[++i]);
			continue;
		}
		if (a.starts_with("--thinlto-cache-dir=") || a.starts_with("-cache_path_lto"))
		{
			if (a == "-cache_path_lto" && i + 1u < args.size())
			{
				cfg.lto.thinlto_cache_dir = args[++i];
			}
			else if (a.starts_with("--thinlto-cache-dir="))
			{
				cfg.lto.thinlto_cache_dir = a.substr(20u);
			}
			continue;
		}
		if (a == "-mllvm" && i + 1u < args.size())
		{
			cfg.lto.mllvm_opts.push_back(args[++i]);
			continue;
		}
		if ((a == "-sdk_version" || a == "-object_path_lto" || a == "-headerpad") && i + 1u < args.size())
		{
			++i;
			continue;
		}
		if (a[0] == '-')
		{
			continue;
		}
		cfg.inputs.push_back(macho_cli_input{a, false, false, false});
	}

	if (cfg.print_version_only && cfg.inputs.empty())
	{
		::fast_io::io::println(active_version_banner(), " (compatible with Apple ld64)");
		return errc::ok;
	}
	if (cfg.print_help_only)
	{
		::fast_io::io::println(active_version_banner(), "\nUsage: ld64.fld [options] file...");
		return errc::ok;
	}

	::fast_ld::core::linker_thread_pool pool{cfg.thread_count};
	::fast_ld::core::library_search_cache lib_cache{};
	for (::std::string_view lp : cfg.library_paths)
	{
		if (!cfg.syslibroot.empty() && lp.starts_with("/"))
		{
			auto const sp{::fast_io::concat_fast_io(cfg.syslibroot, lp)};
			lib_cache.add_directory(arena.intern_string(::std::string_view{sp.data(), sp.size()}));
		}
		lib_cache.add_directory(lp);
	}
	if (!cfg.syslibroot.empty())
	{
		auto const ulib{::fast_io::concat_fast_io(cfg.syslibroot, "/usr/lib")};
		lib_cache.add_directory(arena.intern_string(::std::string_view{ulib.data(), ulib.size()}));
	}

	fld_vec<::fast_ld::core::mapped_input_file> owned_files{};
	fld_vec<macho_obj_file> objects{};
	fld_vec<macho_dylib_file> dylibs{};
	fld_vec<::fast_ld::lto::bitcode_module_info> bitcodes{};
	fld_vec<bool> bc_alive{};
	fld_vec<::std::uint32_t> bc_prio{};
	::std::uint32_t next_prio{1u};

	auto ingest_macho_slice = [&](::std::byte const *ptr, ::std::size_t sz, ::std::string_view disp, bool is_lazy) -> bool {
		if (!unwrap_macho_fat_slice(ptr, sz, cfg.arch))
		{
			diag.code = errc::corrupted_object;
			diag.message = ::fast_io::concat_fast_io("ld64.fld: no matching slice in universal binary ", disp);
			return false;
		}
		auto const kind{::fast_ld::core::classify_input_bytes(ptr, sz)};
		if (kind == ::fast_ld::core::input_magic_kind::macho_64_le)
		{
			auto const *mh{reinterpret_cast<MachHeader64 const *>(ptr)};
			if (mh->filetype == MH_DYLIB_V)
			{
				macho_dylib_file dy{};
				dy.dylib_id = static_cast<::std::uint32_t>(dylibs.size());
				if (parse_macho_dylib(ptr, sz, disp, next_prio++, dy))
				{
					dylibs.push_back(::std::move(dy));
				}
			}
			else
			{
				macho_obj_file obj{};
				obj.file_id = static_cast<::std::uint32_t>(objects.size());
				obj.priority_order = next_prio++;
				obj.display_path = disp;
				obj.raw_data = ptr;
				obj.raw_size = sz;
				obj.is_lazy = is_lazy;
				obj.alive.store(!is_lazy, ::std::memory_order_relaxed);
				objects.push_back(::std::move(obj));
			}
			return true;
		}
		if (kind == ::fast_ld::core::input_magic_kind::macho_tbd ||
			(disp.ends_with(".tbd") && kind == ::fast_ld::core::input_magic_kind::text_linker_script))
		{
			macho_dylib_file dy{};
			dy.dylib_id = static_cast<::std::uint32_t>(dylibs.size());
			parse_macho_tbd(::std::string_view{reinterpret_cast<char const *>(ptr), sz}, disp, next_prio++, cfg.arch, arena, dy);
			dylibs.push_back(::std::move(dy));
			return true;
		}
		if (kind == ::fast_ld::core::input_magic_kind::llvm_bitcode)
		{
			::fast_ld::lto::bitcode_module_info bm{};
			bm.identifier = disp;
			bm.bitcode_data = ptr;
			bm.bitcode_size = sz;
			bitcodes.push_back(::std::move(bm));
			bc_alive.push_back(!is_lazy);
			bc_prio.push_back(next_prio++);
			return true;
		}
		if (kind == ::fast_ld::core::input_magic_kind::archive)
		{
			fld_vec<::fast_ld::core::archive_member_slice> members{};
			if (!::fast_ld::core::parse_archive_members(ptr, sz, arena, members))
			{
				diag.code = errc::corrupted_object;
				diag.message = ::fast_io::concat_fast_io("ld64.fld: corrupted archive ", disp);
				return false;
			}
			for (auto const &mem : members)
			{
				::std::byte const *mp{mem.data};
				::std::size_t msz{mem.size};
				if (!unwrap_macho_fat_slice(mp, msz, cfg.arch))
				{
					continue;
				}
				auto const mk{::fast_ld::core::classify_input_bytes(mp, msz)};
				::std::string_view const mdisp{arena.intern_string(::fast_io::concat_fast_io(disp, "(", mem.name, ")"))};
				if (mk == ::fast_ld::core::input_magic_kind::macho_64_le)
				{
					macho_obj_file obj{};
					obj.file_id = static_cast<::std::uint32_t>(objects.size());
					obj.priority_order = next_prio++;
					obj.display_path = mdisp;
					obj.raw_data = mp;
					obj.raw_size = msz;
					obj.is_lazy = !is_lazy ? false : true;
					obj.alive.store(!obj.is_lazy, ::std::memory_order_relaxed);
					objects.push_back(::std::move(obj));
				}
				else if (mk == ::fast_ld::core::input_magic_kind::llvm_bitcode)
				{
					::fast_ld::lto::bitcode_module_info bm{};
					bm.identifier = mdisp;
					bm.bitcode_data = mp;
					bm.bitcode_size = msz;
					bitcodes.push_back(::std::move(bm));
					bc_alive.push_back(!is_lazy ? true : false);
					bc_prio.push_back(next_prio++);
				}
			}
			return true;
		}
		return true;
	};

	pool.set_work_estimate(cfg.inputs.size(), 0u);
	fld_vec<::fast_ld::core::mapped_input_file> preopened_direct(cfg.inputs.size());
	fld_vec<bool> preopened_direct_ok(cfg.inputs.size(), false);
	if (cfg.inputs.size() >= 4u)
	{
		pool.parallel_for_index(cfg.inputs.size(), [&](::std::size_t ii, ::std::size_t) noexcept {
			auto const &inp{cfg.inputs[ii]};
			if (inp.is_framework || inp.is_lib_flag)
			{
				return;
			}
#if defined(__cpp_exceptions)
			try
#endif
			{
				preopened_direct[ii] = ::fast_ld::core::mapped_input_file{inp.value};
				preopened_direct_ok[ii] = true;
			}
#if defined(__cpp_exceptions)
			catch (::fast_io::error)
			{
			}
#endif
		});
	}

	for (::std::size_t ii{}; ii != cfg.inputs.size(); ++ii)
	{
		auto const &inp{cfg.inputs[ii]};
		if (inp.is_framework)
		{
			continue;
		}
		::fast_ld::core::mapped_input_file mf{};
		if (inp.is_lib_flag)
		{
			auto const c1{::fast_io::concat_fast_io("lib", inp.value, ".dylib")};
			auto const c2{::fast_io::concat_fast_io("lib", inp.value, ".tbd")};
			auto const c3{::fast_io::concat_fast_io("lib", inp.value, ".a")};
			::std::string_view cands[3]{{c1.data(), c1.size()}, {c2.data(), c2.size()}, {c3.data(), c3.size()}};
			if (!lib_cache.try_open_candidates(cands, 3u, mf))
			{
				if (inp.value == "System")
				{
					macho_dylib_file sys_dy{};
					sys_dy.dylib_id = static_cast<::std::uint32_t>(dylibs.size());
					sys_dy.priority_order = next_prio++;
					sys_dy.install_name = "/usr/lib/libSystem.B.dylib";
					sys_dy.is_needed.store(true, ::std::memory_order_relaxed);
					static constexpr ::std::string_view common_sys_syms[]{
						"_printf", "_puts", "_write", "_read", "_open", "_close", "_exit", "__exit",
						"_malloc", "_calloc", "_realloc", "_free", "_memcpy", "_memmove", "_memset",
						"_memcmp", "_strlen", "_strcmp", "_strncmp", "_getenv", "_snprintf",
						"___stack_chk_fail", "___stack_chk_guard", "___error", "_abort", "dyld_stub_binder"};
					for (::std::string_view cs : common_sys_syms)
					{
						sys_dy.exports.push_back(cs);
					}
					dylibs.push_back(::std::move(sys_dy));
					continue;
				}
				diag.code = errc::file_not_found;
				diag.message = ::fast_io::concat_fast_io("ld64.fld: library not found for -l", inp.value);
				return diag.code;
			}
		}
		else if (preopened_direct_ok[ii])
		{
			mf = ::std::move(preopened_direct[ii]);
		}
		else
		{
#if defined(__cpp_exceptions)
			try
#endif
			{
				mf = ::fast_ld::core::mapped_input_file{inp.value};
			}
#if defined(__cpp_exceptions)
			catch (::fast_io::error)
			{
				diag.code = errc::file_not_found;
				diag.message = ::fast_io::concat_fast_io("ld64.fld: file not found: ", inp.value);
				return diag.code;
			}
#endif
		}
		::std::byte const *ptr{mf.data()};
		::std::size_t const sz{mf.size()};
		::std::string_view const dpath{arena.intern_string(mf.path())};
		owned_files.push_back(::std::move(mf));
		if (!ingest_macho_slice(ptr, sz, dpath, !inp.force_load && dpath.ends_with(".a")))
		{
			return diag.code;
		}
	}
	{
		::std::size_t total_macho_in_bytes{};
		for (auto const &o : objects)
		{
			total_macho_in_bytes += o.raw_size;
		}
		pool.set_work_estimate(objects.size() + bitcodes.size(), total_macho_in_bytes);
	}

	if (objects.empty() && bitcodes.empty())
	{
		diag.code = errc::invalid_argument;
		diag.message = ::fast_io::concat_fast_io("ld64.fld: no object files specified");
		return diag.code;
	}

	// Parse Mach-O `.o` files & bitcode modules in parallel!
	::std::atomic<bool> failed{false};
	::std::mutex diag_mtx{};
	pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (failed.load(::std::memory_order_relaxed))
		{
			return;
		}
		link_diagnostic ldiag{};
		if (!parse_macho_object(objects[i], ldiag))
		{
			if (!failed.exchange(true, ::std::memory_order_acq_rel))
			{
				::std::lock_guard<::std::mutex> lk{diag_mtx};
				diag = ::std::move(ldiag);
			}
		}
	});
	if (failed.load(::std::memory_order_acquire))
	{
		return diag.code;
	}

	if (!bitcodes.empty())
	{
		if (!::fast_ld::lto::inspect_bitcode_modules_parallel(
				pool, bitcodes.data(), bitcodes.size(), arena, diag, cfg.lto.explicit_liblto_path))
		{
			return diag.code;
		}
	}

	if (cfg.arch == macho_arch_kind::auto_detect)
	{
		for (auto const &o : objects)
		{
			if (o.arch != macho_arch_kind::auto_detect)
			{
				cfg.arch = o.arch;
				break;
			}
		}
		if (cfg.arch == macho_arch_kind::auto_detect && !bitcodes.empty())
		{
			cfg.arch = (bitcodes[0].target_triple.starts_with("arm64") || bitcodes[0].target_triple.starts_with("aarch64"))
						   ? macho_arch_kind::arm64
						   : macho_arch_kind::x86_64;
		}
		if (cfg.arch == macho_arch_kind::auto_detect)
		{
			cfg.arch = macho_arch_kind::x86_64;
		}
	}

	// Build L2-Resident Concurrent Symbol Table sized strictly to `.o`/`.a`/bitcode symbols (zero `.tbd` bloat!)
	::std::size_t est_syms{512u + cfg.force_undefined.size() + (bitcodes.empty() ? 0u : 512u)};
	for (auto const &o : objects)
	{
		est_syms += o.symbols.size();
	}
	for (auto const &bm : bitcodes)
	{
		est_syms += bm.symbols.size();
	}
	macho_symtab_t symtab{est_syms};

	auto make_rank = [](macho_sym_tier t, ::std::uint32_t prio, ::std::uint32_t idx) constexpr noexcept -> ::std::uint64_t {
		return (static_cast<::std::uint64_t>(t) << 56u) |
			   ((static_cast<::std::uint64_t>(prio) & 0x00FFFFFFULL) << 24u) |
			   (static_cast<::std::uint64_t>(idx) & 0x00FFFFFFULL);
	};
	auto try_claim = [](macho_global_payload &pl, ::std::uint64_t nrk) noexcept {
		::std::uint64_t cur{pl.best_rank.load(::std::memory_order_relaxed)};
		while (nrk < cur && !pl.best_rank.compare_exchange_weak(cur, nrk, ::std::memory_order_relaxed))
		{
		}
	};

	auto register_macho_obj = [&](macho_obj_file &obj) noexcept {
		for (::std::size_t si{}; si != obj.symbols.size(); ++si)
		{
			auto &sy{obj.symbols[si]};
			if ((sy.n_type & N_EXT_V) == 0u || sy.name.empty())
			{
				continue;
			}
			::std::uint64_t const h{sy.name_hash != 0u ? sy.name_hash : ::fast_ld::core::hash_symbol_name(sy.name)};
			auto *slot{symtab.get_or_insert_prehashed(sy.name, h, [](auto &) noexcept {})};
			sy.global_slot = slot;
			::std::uint8_t const nt{static_cast<::std::uint8_t>(sy.n_type & N_TYPE_MASK_V)};
			if (nt == N_UNDF_V && sy.n_value == 0u)
			{
				if ((sy.n_desc & N_WEAK_REF_V) == 0u)
				{
					slot->payload.referenced.store(true, ::std::memory_order_relaxed);
				}
			}
			else if (nt == N_UNDF_V && sy.n_value > 0u)
			{
				// Mach-O Common symbol (`N_UNDF | N_EXT` with `n_value == size`)!
				try_claim(slot->payload, make_rank(macho_sym_tier::weak_or_common, obj.priority_order, static_cast<::std::uint32_t>(si)));
				::std::uint64_t cur_cs{slot->payload.common_size.load(::std::memory_order_relaxed)};
				while (sy.n_value > cur_cs &&
					   !slot->payload.common_size.compare_exchange_weak(cur_cs, sy.n_value, ::std::memory_order_relaxed))
				{
				}
			}
			else
			{
				bool const is_weak{(sy.n_desc & N_WEAK_DEF_V) != 0u};
				try_claim(slot->payload, make_rank(is_weak ? macho_sym_tier::weak_or_common : macho_sym_tier::strong_obj,
												   obj.priority_order, static_cast<::std::uint32_t>(si)));
			}
		}
	};

	if (cfg.output_kind == macho_output_kind::mh_execute && !cfg.entry_symbol.empty())
	{
		auto *es{symtab.get_or_insert(cfg.entry_symbol, [](auto &) noexcept {})};
		es->payload.referenced.store(true, ::std::memory_order_relaxed);
	}
	for (::std::string_view u : cfg.force_undefined)
	{
		auto *s{symtab.get_or_insert(u, [](auto &) noexcept {})};
		s->payload.referenced.store(true, ::std::memory_order_relaxed);
	}

	pool.parallel_for_index(objects.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		if (objects[oi].alive.load(::std::memory_order_relaxed))
		{
			register_macho_obj(objects[oi]);
		}
	});
	for (::std::size_t bi{}; bi != bitcodes.size(); ++bi)
	{
		if (!bc_alive[bi])
		{
			continue;
		}
		for (auto const &bs : bitcodes[bi].symbols)
		{
			auto *slot{symtab.get_or_insert(bs.name, [](auto &) noexcept {})};
			if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined)
			{
				slot->payload.referenced.store(true, ::std::memory_order_relaxed);
			}
			else if (bs.def_kind != ::fast_ld::lto::sym_def_kind::weak_undefined)
			{
				try_claim(slot->payload, make_rank(macho_sym_tier::strong_obj, bc_prio[bi], 0x800000u | static_cast<::std::uint32_t>(bi)));
			}
		}
	}
	auto match_dylib_exports = [&]() noexcept {
		for (::std::uint32_t di{}; di != dylibs.size(); ++di)
		{
			auto const &exs{dylibs[di].exports};
			::std::uint32_t const prio{dylibs[di].priority_order};
			if (exs.size() >= 2048u && pool.thread_count() > 1u)
			{
				pool.parallel_for_chunks(
					exs.size(),
					[&](::std::size_t b, ::std::size_t e, ::std::size_t) noexcept {
						for (::std::size_t k{b}; k != e; ++k)
						{
							if (auto *slot{symtab.find(exs[k])}; slot != nullptr)
							{
								try_claim(slot->payload, make_rank(macho_sym_tier::dylib_import, prio, di));
							}
						}
					},
					512u);
			}
			else
			{
				for (::std::string_view ex : exs)
				{
					if (auto *slot{symtab.find(ex)}; slot != nullptr)
					{
						try_claim(slot->payload, make_rank(macho_sym_tier::dylib_import, prio, di));
					}
				}
			}
		}
	};
	match_dylib_exports();

	// Lazy `.a` archive extraction loop!
	bool any_archive_extracted{};
	for (;;)
	{
		bool extracted{};
		for (auto &obj : objects)
		{
			if (obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			bool needed{};
			for (auto const &sy : obj.symbols)
			{
				if ((sy.n_type & N_EXT_V) == 0u || ((sy.n_type & N_TYPE_MASK_V) == N_UNDF_V && sy.n_value == 0u))
				{
					continue;
				}
				if (auto *slot{symtab.find(sy.name)};
					slot != nullptr && slot->payload.referenced.load(::std::memory_order_relaxed))
				{
					macho_sym_tier const ct{static_cast<macho_sym_tier>(slot->payload.best_rank.load(::std::memory_order_relaxed) >> 56u)};
					if (ct == macho_sym_tier::undefined ||
						(ct == macho_sym_tier::dylib_import &&
						 obj.priority_order < ((slot->payload.best_rank.load(::std::memory_order_relaxed) >> 24u) & 0x00FFFFFFULL)))
					{
						needed = true;
						break;
					}
				}
			}
			if (needed)
			{
				obj.alive.store(true, ::std::memory_order_relaxed);
				register_macho_obj(obj);
				extracted = true;
				any_archive_extracted = true;
			}
		}
		if (!extracted)
		{
			break;
		}
		match_dylib_exports();
	}
	(void)any_archive_extracted;

	// Native ThinLTO / Full LTO Compilation for Mach-O!
	fld_vec<::fast_ld::lto::bitcode_module_info> active_bcs{};
	for (::std::size_t bi{}; bi != bitcodes.size(); ++bi)
	{
		if (bc_alive[bi])
		{
			active_bcs.push_back(bitcodes[bi]);
		}
	}
	if (!active_bcs.empty())
	{
		fld_vec<::std::string_view> preserved{};
		fld_vec<::std::string_view> cross_refs{};
		if (!cfg.entry_symbol.empty())
		{
			preserved.push_back(cfg.entry_symbol);
		}
		for (auto const &o : objects)
		{
			if (o.alive.load(::std::memory_order_relaxed))
			{
				for (auto const &sy : o.symbols)
				{
					if (!sy.name.empty())
					{
						preserved.push_back(sy.name);
					}
				}
			}
		}
		if (cfg.output_kind != macho_output_kind::mh_execute)
		{
			for (auto const &bm : active_bcs)
			{
				for (auto const &bs : bm.symbols)
				{
					if (bs.visibility == ::fast_ld::lto::sym_visibility::default_vis)
					{
						preserved.push_back(bs.name);
					}
				}
			}
		}
		for (auto const &bm : active_bcs)
		{
			for (auto const &bs : bm.symbols)
			{
				if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined)
				{
					cross_refs.push_back(bs.name);
				}
			}
		}
		cfg.lto.pic = ::fast_ld::lto::pic_mode::pic_pie_or_shared;
		fld_vec<::fast_ld::lto::generated_native_object> lto_objs{};
		if (!::fast_ld::lto::compile_lto_modules(
				pool, active_bcs.data(), active_bcs.size(), preserved.data(), preserved.size(),
				cross_refs.data(), cross_refs.size(), cfg.lto, arena, lto_objs, diag))
		{
			return diag.code;
		}
		symtab.for_each_occupied([&](macho_sym_slot_t &s) {
			if ((s.payload.best_rank.load(::std::memory_order_relaxed) & 0x800000ULL) != 0ULL)
			{
				s.payload.best_rank.store(static_cast<::std::uint64_t>(macho_sym_tier::undefined) << 56u, ::std::memory_order_relaxed);
			}
		});
		::std::size_t const base_n{objects.size()};
		for (::std::size_t li{}; li != lto_objs.size(); ++li)
		{
			macho_obj_file nobj{};
			nobj.file_id = static_cast<::std::uint32_t>(objects.size());
			nobj.priority_order = static_cast<::std::uint32_t>(0x700000u + li);
			nobj.display_path = lto_objs[li].identifier;
			nobj.raw_data = lto_objs[li].data;
			nobj.raw_size = lto_objs[li].size;
			nobj.alive.store(true, ::std::memory_order_relaxed);
			if (!parse_macho_object(nobj, diag))
			{
				return diag.code;
			}
			objects.push_back(::std::move(nobj));
		}
		for (::std::size_t i{base_n}; i < objects.size(); ++i)
		{
			register_macho_obj(objects[i]);
		}
		match_dylib_exports();
		for (;;)
		{
			bool lto_extracted{};
			for (auto &obj : objects)
			{
				if (obj.alive.load(::std::memory_order_relaxed))
				{
					continue;
				}
				bool needed{};
				for (auto const &sy : obj.symbols)
				{
					if ((sy.n_type & N_EXT_V) == 0u || ((sy.n_type & N_TYPE_MASK_V) == N_UNDF_V && sy.n_value == 0u))
					{
						continue;
					}
					if (auto *slot{symtab.find(sy.name)};
						slot != nullptr && slot->payload.referenced.load(::std::memory_order_relaxed))
					{
						macho_sym_tier const ct{static_cast<macho_sym_tier>(slot->payload.best_rank.load(::std::memory_order_relaxed) >> 56u)};
						if (ct == macho_sym_tier::undefined)
						{
							needed = true;
							break;
						}
					}
				}
				if (needed)
				{
					obj.alive.store(true, ::std::memory_order_relaxed);
					register_macho_obj(obj);
					lto_extracted = true;
				}
			}
			if (!lto_extracted)
			{
				break;
			}
			match_dylib_exports();
		}
	}

	// Materialize winning Mach-O symbols!
	::std::uint32_t max_prio{};
	for (auto const &o : objects)
	{
		if (o.priority_order > max_prio)
		{
			max_prio = o.priority_order;
		}
	}
	fld_vec<::std::uint32_t> prio_to_obj(max_prio + 2u, 0xFFFFFFFFu);
	for (auto const &o : objects)
	{
		if (o.alive.load(::std::memory_order_relaxed))
		{
			prio_to_obj[o.priority_order] = o.file_id;
		}
	}

	{
		auto *mh_sym{symtab.get_or_insert(
			cfg.output_kind == macho_output_kind::mh_execute ? "__mh_execute_header" : "__mh_dylib_header",
			[](auto &) noexcept {})};
		mh_sym->payload.origin = macho_sym_tier::linker_synth;
		auto *dso_h{symtab.get_or_insert("___dso_handle", [](auto &) noexcept {})};
		dso_h->payload.origin = macho_sym_tier::linker_synth;
	}

	symtab.for_each_occupied([&](macho_sym_slot_t &s) {
		auto &pl{s.payload};
		if (pl.origin == macho_sym_tier::linker_synth)
		{
			return;
		}
		::std::uint64_t const rk{pl.best_rank.load(::std::memory_order_relaxed)};
		macho_sym_tier const tier{static_cast<macho_sym_tier>(rk >> 56u)};
		::std::uint32_t const prio{static_cast<::std::uint32_t>((rk >> 24u) & 0x00FFFFFFULL)};
		::std::uint32_t const idx{static_cast<::std::uint32_t>(rk & 0x00FFFFFFULL)};
		pl.origin = tier;
		if (tier == macho_sym_tier::strong_obj || tier == macho_sym_tier::weak_or_common)
		{
			pl.file_id = (prio < prio_to_obj.size()) ? prio_to_obj[prio] : 0xFFFFFFFFu;
			pl.sym_idx = idx;
		}
		else if (tier == macho_sym_tier::dylib_import)
		{
			pl.file_id = idx; // `dylib_id`!
		}
	});

	// ========================================================================
	// Fast Relocatable `MH_OBJECT` (`ld64 -r`) Parallel Object Merger!
	// ========================================================================
	if (cfg.output_kind == macho_output_kind::mh_object)
	{
		struct reloc_out_sec
		{
			::std::string_view segname{};
			::std::string_view sectname{};
			::std::uint64_t va{};
			::std::uint64_t size{};
			::std::uint32_t file_off{};
			::std::uint32_t rel_off{};
			::std::uint32_t nreloc{};
			::std::uint32_t align_p2{};
			::std::uint32_t flags{};
			::std::uint8_t out_n_sect{};
			bool is_zerofill{};
			fld_vec<macho_sec_chunk *> chunks{};
		};
		fld_vec<reloc_out_sec> rsecs{};
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				auto &sc{obj.sections[si]};
				if (sc.size == 0u && sc.relocs.empty())
				{
					continue;
				}
				bool const zf{((sc.flags & 0xFFu) == S_ZEROFILL_V)};
				bool placed{};
				for (auto &rs : rsecs)
				{
					if (rs.segname == sc.segname && rs.sectname == sc.sectname && rs.is_zerofill == zf)
					{
						if (sc.align_p2 > rs.align_p2)
						{
							rs.align_p2 = sc.align_p2;
						}
						rs.chunks.push_back(__builtin_addressof(sc));
						placed = true;
						break;
					}
				}
				if (!placed)
				{
					reloc_out_sec ns{};
					ns.segname = sc.segname;
					ns.sectname = sc.sectname;
					ns.align_p2 = sc.align_p2;
					ns.flags = sc.flags;
					ns.is_zerofill = zf;
					ns.chunks.push_back(__builtin_addressof(sc));
					rsecs.push_back(::std::move(ns));
				}
			}
		}

		for (::std::size_t i{}; i != rsecs.size(); ++i)
		{
			rsecs[i].out_n_sect = static_cast<::std::uint8_t>(i + 1u);
		}
		::std::size_t const seg_cmd_sz{sizeof(SegmentCommand64) + rsecs.size() * sizeof(Section64)};
		::std::size_t const r_sizeofcmds{seg_cmd_sz + sizeof(SymtabCommand) + sizeof(BuildVersionCommand)};
		::std::uint64_t r_vm_cur{};
		::std::uint64_t r_file_cur{::fast_ld::core::align_up(sizeof(MachHeader64) + r_sizeofcmds, 16u)};
		::std::uint64_t const seg_file_beg{r_file_cur};

		for (auto &rs : rsecs)
		{
			::std::uint64_t const al{1ULL << rs.align_p2};
			r_vm_cur = ::fast_ld::core::align_up(r_vm_cur, al);
			rs.va = r_vm_cur;
			if (!rs.is_zerofill)
			{
				r_file_cur = ::fast_ld::core::align_up(r_file_cur, al);
				rs.file_off = static_cast<::std::uint32_t>(r_file_cur);
			}
			::std::uint64_t soff{};
			::std::uint32_t nrel{};
			for (macho_sec_chunk *sc : rs.chunks)
			{
				soff = ::fast_ld::core::align_up(soff, 1ULL << sc->align_p2);
				sc->out_va = rs.va + soff;
				sc->out_sec_idx = rs.out_n_sect;
				soff += sc->size;
				nrel += static_cast<::std::uint32_t>(sc->relocs.size());
			}
			rs.size = soff;
			rs.nreloc = nrel;
			r_vm_cur += soff;
			if (!rs.is_zerofill)
			{
				r_file_cur += soff;
			}
		}
		::std::uint64_t const seg_file_sz{r_file_cur - seg_file_beg};

		// Build merged `Nlist64` symbol table + `strtab` & per-object symbol index map!
		fld_vec<char> r_strtab{};
		r_strtab.push_back(' ');
		r_strtab.push_back('\0');
		auto add_r_str = [&](::std::string_view sv) -> ::std::uint32_t {
			::std::uint32_t const off{static_cast<::std::uint32_t>(r_strtab.size())};
			for (char c : sv)
			{
				r_strtab.push_back(c);
			}
			r_strtab.push_back('\0');
			return off;
		};

		fld_vec<Nlist64> r_nlists{};
		// 1. Local symbols from all alive objects:
		fld_vec<fld_vec<::std::uint32_t>> sym_remap(objects.size());
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			sym_remap[obj.file_id].resize(obj.symbols.size(), 0u);
			for (::std::size_t si{}; si != obj.symbols.size(); ++si)
			{
				auto const &sy{obj.symbols[si]};
				if ((sy.n_type & N_EXT_V) != 0u)
				{
					continue;
				}
				::std::uint32_t const out_idx{static_cast<::std::uint32_t>(r_nlists.size())};
				sym_remap[obj.file_id][si] = out_idx;
				Nlist64 nl{};
				nl.n_strx = sy.name.empty() ? 0u : add_r_str(sy.name);
				nl.n_type = sy.n_type;
				nl.n_desc = sy.n_desc;
				if ((sy.n_type & N_TYPE_MASK_V) == N_SECT_V && sy.n_sect > 0u && sy.n_sect < obj.sections.size())
				{
					auto const &tsc{obj.sections[sy.n_sect]};
					nl.n_sect = static_cast<::std::uint8_t>(tsc.out_sec_idx);
					nl.n_value = tsc.out_va + (sy.n_value - tsc.in_addr);
				}
				else
				{
					nl.n_sect = sy.n_sect;
					nl.n_value = sy.n_value;
				}
				r_nlists.push_back(nl);
			}
		}

		// 2. External defined & undefined symbols from `symtab`:
		struct slot_idx_map
		{
			macho_sym_slot_t *slot{};
			::std::uint32_t out_idx{};
		};
		fld_vec<macho_sym_slot_t *> r_extdefs{};
		fld_vec<macho_sym_slot_t *> r_undefs{};
		symtab.for_each_occupied([&](macho_sym_slot_t &s) {
			if (s.payload.origin == macho_sym_tier::linker_synth)
			{
				return;
			}
			if (s.payload.origin == macho_sym_tier::strong_obj || s.payload.origin == macho_sym_tier::weak_or_common)
			{
				r_extdefs.push_back(__builtin_addressof(s));
			}
			else if (s.payload.referenced.load(::std::memory_order_relaxed))
			{
				r_undefs.push_back(__builtin_addressof(s));
			}
		});
		::fast_io::operations::parallel_qsort(pool, r_extdefs.begin(), r_extdefs.end(), [](auto const *a, auto const *b) noexcept {
			return a->name() < b->name();
		});
		::fast_io::operations::parallel_qsort(pool, r_undefs.begin(), r_undefs.end(), [](auto const *a, auto const *b) noexcept {
			return a->name() < b->name();
		});

		for (macho_sym_slot_t *s : r_extdefs)
		{
			s->payload.got_idx = static_cast<::std::uint32_t>(r_nlists.size()); // reuse `got_idx` to store `out_sym_idx`!
			auto const &pl{s->payload};
			Nlist64 nl{};
			nl.n_strx = add_r_str(s->name());
			::std::uint64_t const csz{pl.common_size.load(::std::memory_order_relaxed)};
			if (csz != 0u)
			{
				nl.n_type = N_UNDF_V | N_EXT_V;
				nl.n_value = csz;
			}
			else if (pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
			{
				auto const &sy{objects[pl.file_id].symbols[pl.sym_idx]};
				nl.n_type = sy.n_type;
				nl.n_desc = sy.n_desc;
				if ((sy.n_type & N_TYPE_MASK_V) == N_SECT_V && sy.n_sect > 0u && sy.n_sect < objects[pl.file_id].sections.size())
				{
					auto const &tsc{objects[pl.file_id].sections[sy.n_sect]};
					nl.n_sect = static_cast<::std::uint8_t>(tsc.out_sec_idx);
					nl.n_value = tsc.out_va + (sy.n_value - tsc.in_addr);
				}
				else
				{
					nl.n_value = sy.n_value;
				}
			}
			r_nlists.push_back(nl);
		}
		for (macho_sym_slot_t *s : r_undefs)
		{
			s->payload.got_idx = static_cast<::std::uint32_t>(r_nlists.size());
			Nlist64 nl{};
			nl.n_strx = add_r_str(s->name());
			nl.n_type = N_UNDF_V | N_EXT_V;
			r_nlists.push_back(nl);
		}
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (::std::size_t si{}; si != obj.symbols.size(); ++si)
			{
				auto const &sy{obj.symbols[si]};
				if ((sy.n_type & N_EXT_V) != 0u && sy.global_slot != nullptr)
				{
					sym_remap[obj.file_id][si] = static_cast<macho_sym_slot_t const *>(sy.global_slot)->payload.got_idx;
				}
			}
		}
		while ((r_strtab.size() & 7u) != 0u)
		{
			r_strtab.push_back('\0');
		}

		// Relocation tables after section data:
		r_file_cur = ::fast_ld::core::align_up(r_file_cur, 8ULL);
		for (auto &rs : rsecs)
		{
			if (rs.nreloc != 0u)
			{
				rs.rel_off = static_cast<::std::uint32_t>(r_file_cur);
				r_file_cur += static_cast<::std::uint64_t>(rs.nreloc) * sizeof(MachoRelocInfo);
			}
		}
		r_file_cur = ::fast_ld::core::align_up(r_file_cur, 8ULL);
		::std::uint32_t const r_symoff{static_cast<::std::uint32_t>(r_file_cur)};
		r_file_cur += r_nlists.size() * sizeof(Nlist64);
		::std::uint32_t const r_stroff{static_cast<::std::uint32_t>(r_file_cur)};
		r_file_cur += r_strtab.size();

#if defined(__cpp_exceptions)
		try
#endif
		{
			::fast_ld::core::transactional_output_file out{cfg.output_path, static_cast<::std::size_t>(r_file_cur), false};
			::std::byte *base{out.data()};
			__builtin_memset(base, 0, static_cast<::std::size_t>(r_file_cur));

			auto *mh{reinterpret_cast<MachHeader64 *>(base)};
			mh->magic = MH_MAGIC_64_V;
			mh->cputype = (cfg.arch == macho_arch_kind::arm64) ? CPU_TYPE_ARM64_V : CPU_TYPE_X86_64_V;
			mh->cpusubtype = (cfg.arch == macho_arch_kind::arm64) ? CPU_SUBTYPE_ARM64_ALL_V : CPU_SUBTYPE_X86_64_ALL_V;
			mh->filetype = MH_OBJECT_V;
			mh->ncmds = 3u;
			mh->sizeofcmds = static_cast<::std::uint32_t>(r_sizeofcmds);
			mh->flags = 0x00002000u; // MH_SUBSECTIONS_VIA_SYMBOLS

			::std::size_t lc{sizeof(MachHeader64)};
			auto *seg{reinterpret_cast<SegmentCommand64 *>(base + lc)};
			seg->cmd = LC_SEGMENT_64_V;
			seg->cmdsize = static_cast<::std::uint32_t>(seg_cmd_sz);
			seg->vmaddr = 0ULL;
			seg->vmsize = r_vm_cur;
			seg->fileoff = seg_file_beg;
			seg->filesize = seg_file_sz;
			seg->maxprot = 7u;
			seg->initprot = 7u;
			seg->nsects = static_cast<::std::uint32_t>(rsecs.size());
			auto *sarr{reinterpret_cast<Section64 *>(base + lc + sizeof(SegmentCommand64))};
			for (::std::size_t i{}; i != rsecs.size(); ++i)
			{
				write_fixed16(sarr[i].sectname, rsecs[i].sectname);
				write_fixed16(sarr[i].segname, rsecs[i].segname);
				sarr[i].addr = rsecs[i].va;
				sarr[i].size = rsecs[i].size;
				sarr[i].offset = rsecs[i].file_off;
				sarr[i].align = rsecs[i].align_p2;
				sarr[i].reloff = rsecs[i].rel_off;
				sarr[i].nreloc = rsecs[i].nreloc;
				sarr[i].flags = rsecs[i].flags;
			}
			lc += seg_cmd_sz;

			auto *st{reinterpret_cast<SymtabCommand *>(base + lc)};
			st->cmd = LC_SYMTAB_V;
			st->cmdsize = sizeof(SymtabCommand);
			st->symoff = r_symoff;
			st->nsyms = static_cast<::std::uint32_t>(r_nlists.size());
			st->stroff = r_stroff;
			st->strsize = static_cast<::std::uint32_t>(r_strtab.size());
			lc += sizeof(SymtabCommand);

			auto *bv{reinterpret_cast<BuildVersionCommand *>(base + lc)};
			bv->cmd = LC_BUILD_VERSION_V;
			bv->cmdsize = sizeof(BuildVersionCommand);
			bv->platform = 1u;
			bv->minos = cfg.minos_encoded;
			bv->sdk = cfg.sdk_encoded;

			pool.parallel_for_index(rsecs.size(), [&](::std::size_t ri, ::std::size_t) noexcept {
				auto const &rs{rsecs[ri]};
				auto *rel_dst{rs.rel_off != 0u ? reinterpret_cast<MachoRelocInfo *>(base + rs.rel_off) : nullptr};
				::std::size_t rel_cur{};
				for (macho_sec_chunk const *sc : rs.chunks)
				{
					if (!rs.is_zerofill && sc->data != nullptr && sc->size != 0u)
					{
						__builtin_memcpy(base + rs.file_off + (sc->out_va - rs.va), sc->data, static_cast<::std::size_t>(sc->size));
					}
					auto const &obj{objects[sc->file_id]};
					for (auto const &rel : sc->relocs)
					{
						MachoRelocInfo nr{rel};
						if (!(cfg.arch == macho_arch_kind::arm64 && rel.type() == 10u))
						{
							nr.r_address = static_cast<::std::int32_t>(static_cast<::std::uint32_t>(rel.r_address) + static_cast<::std::uint32_t>(sc->out_va - rs.va));
							::std::uint32_t rinfo{static_cast<::std::uint32_t>(rel.r_info)};
							::std::uint32_t const snum{rinfo & 0x00FFFFFFu};
							if (rel.is_extern())
							{
								::std::uint32_t const nsym{snum < sym_remap[obj.file_id].size() ? sym_remap[obj.file_id][snum] : 0u};
								rinfo = (rinfo & 0xFF000000u) | (nsym & 0x00FFFFFFu);
							}
							else if (snum > 0u && snum < obj.sections.size())
							{
								rinfo = (rinfo & 0xFF000000u) | (obj.sections[snum].out_sec_idx & 0x00FFFFFFu);
							}
							nr.r_info = rinfo;
						}
						if (rel_dst != nullptr)
						{
							rel_dst[rel_cur++] = nr;
						}
					}
				}
			});

			if (!r_nlists.empty())
			{
				__builtin_memcpy(base + r_symoff, r_nlists.data(), r_nlists.size() * sizeof(Nlist64));
			}
			__builtin_memcpy(base + r_stroff, r_strtab.data(), r_strtab.size());
			out.commit(false);
			::fast_ld::core::maybe_cli_fast_exit_ok();
			return errc::ok;
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
			diag.code = errc::io_failure;
			diag.message = ::fast_io::concat_fast_io("ld64.fld: failed to write MH_OBJECT ", cfg.output_path);
			return diag.code;
		}
#endif
	}

	// `-dead_strip` Live-Section Mark-Sweep!
	if (cfg.dead_strip)
	{
		fld_vec<macho_sec_chunk *> wq{};
		auto enqueue_chunk = [&](macho_sec_chunk *sc) {
			if (sc != nullptr && sc->alive && !sc->gc_visited)
			{
				sc->gc_visited = true;
				wq.push_back(sc);
			}
		};
		auto enqueue_slot = [&](macho_sym_slot_t *s) {
			if (s == nullptr)
			{
				return;
			}
			auto const &pl{s->payload};
			if ((pl.origin == macho_sym_tier::strong_obj || pl.origin == macho_sym_tier::weak_or_common) &&
				pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
			{
				auto const &sy{objects[pl.file_id].symbols[pl.sym_idx]};
				if (sy.n_sect > 0u && sy.n_sect < objects[pl.file_id].sections.size())
				{
					enqueue_chunk(__builtin_addressof(objects[pl.file_id].sections[sy.n_sect]));
				}
			}
		};

		if (cfg.output_kind == macho_output_kind::mh_execute && !cfg.entry_symbol.empty())
		{
			enqueue_slot(symtab.find(cfg.entry_symbol));
		}
		for (::std::string_view u : cfg.force_undefined)
		{
			enqueue_slot(symtab.find(u));
		}
		if (cfg.output_kind != macho_output_kind::mh_execute)
		{
			symtab.for_each_occupied([&](macho_sym_slot_t &s) {
				auto const &pl{s.payload};
				if ((pl.origin == macho_sym_tier::strong_obj || pl.origin == macho_sym_tier::weak_or_common) &&
					pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
				{
					if ((objects[pl.file_id].symbols[pl.sym_idx].n_type & N_PEXT_V) == 0u)
					{
						enqueue_slot(__builtin_addressof(s));
					}
				}
			});
		}
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				auto &sc{obj.sections[si]};
				if (!sc.alive)
				{
					continue;
				}
				// `S_MOD_INIT_FUNC_POINTERS` (0x09) or `S_ATTR_NO_DEAD_STRIP` (`0x10000000u`):
				if ((sc.flags & 0xFFu) == S_MOD_INIT_FUNC_POINTERS_V || (sc.flags & 0x10000000u) != 0u)
				{
					enqueue_chunk(__builtin_addressof(sc));
				}
			}
			for (auto const &sy : obj.symbols)
			{
				if ((sy.n_desc & 0x0020u /* N_NO_DEAD_STRIP */) != 0u && sy.n_sect > 0u && sy.n_sect < obj.sections.size())
				{
					enqueue_chunk(__builtin_addressof(obj.sections[sy.n_sect]));
				}
			}
		}

		for (::std::size_t head{}; head < wq.size(); ++head)
		{
			macho_sec_chunk *sc{wq[head]};
			auto &obj{objects[sc->file_id]};
			if (sc->segname == "__TEXT" && sc->sectname == "__text")
			{
				// Keep exception LSDA (`__gcc_except_tab` / `__eh_frame`) alive when `__text` in `obj` is live!
				for (::std::size_t esi{1u}; esi < obj.sections.size(); ++esi)
				{
					auto &esc{obj.sections[esi]};
					if (esc.alive && (esc.sectname == "__gcc_except_tab" || esc.sectname == "__eh_frame"))
					{
						enqueue_chunk(__builtin_addressof(esc));
					}
				}
			}
			for (auto const &rel : sc->relocs)
			{
				if (cfg.arch == macho_arch_kind::arm64 && rel.type() == 10u)
				{
					continue;
				}
				::std::uint32_t const snum{rel.symnum()};
				if (rel.is_extern())
				{
					if (snum < obj.symbols.size())
					{
						auto const &sy{obj.symbols[snum]};
						if (sy.global_slot != nullptr)
						{
							enqueue_slot(static_cast<macho_sym_slot_t *>(sy.global_slot));
						}
						else if (sy.n_sect > 0u && sy.n_sect < obj.sections.size())
						{
							enqueue_chunk(__builtin_addressof(obj.sections[sy.n_sect]));
						}
					}
				}
				else if (snum > 0u && snum < obj.sections.size())
				{
					enqueue_chunk(__builtin_addressof(obj.sections[snum]));
				}
			}
		}

		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				if (obj.sections[si].alive)
				{
					obj.sections[si].alive = obj.sections[si].gc_visited;
				}
			}
		}
	}

	// Ensure `/usr/lib/libSystem.B.dylib` is available on macOS 12+ (`dyld4` mandates >=1 `LC_LOAD_DYLIB` on `MH_EXECUTE`)!
	::std::uint32_t fallback_libsystem_id{0xFFFFFFFFu};
	for (auto const &dy : dylibs)
	{
		if (dy.install_name.find("libSystem") != ::std::string_view::npos)
		{
			fallback_libsystem_id = dy.dylib_id;
			break;
		}
	}
	if (fallback_libsystem_id == 0xFFFFFFFFu && !cfg.no_system_dylib && cfg.output_kind != macho_output_kind::mh_object)
	{
		macho_dylib_file sys_dy{};
		sys_dy.dylib_id = static_cast<::std::uint32_t>(dylibs.size());
		sys_dy.install_name = "/usr/lib/libSystem.B.dylib";
		sys_dy.is_needed.store(true, ::std::memory_order_relaxed);
		fallback_libsystem_id = sys_dy.dylib_id;
		dylibs.push_back(::std::move(sys_dy));
	}

	// Scan relocations across all live sections to determine GOT & Stub allocations!
	fld_vec<macho_sym_slot_t *> got_syms{};
	fld_vec<macho_sym_slot_t *> stub_syms{};

	for (auto const &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
		{
			auto const &sc{obj.sections[si]};
			if (!sc.alive)
			{
				continue;
			}
			for (auto const &rel : sc.relocs)
			{
				if (!rel.is_extern())
				{
					continue;
				}
				::std::uint32_t const snum{rel.symnum()};
				if (snum >= obj.symbols.size() || obj.symbols[snum].global_slot == nullptr)
				{
					continue;
				}
				auto *slot{static_cast<macho_sym_slot_t *>(obj.symbols[snum].global_slot)};
				auto &pl{slot->payload};

				if (pl.origin == macho_sym_tier::undefined)
				{
					if (cfg.allow_undefined_dynamic_lookup || fallback_libsystem_id != 0xFFFFFFFFu)
					{
						// Bind via `libSystem.B.dylib` or `BIND_SPECIAL_DYLIB_FLAT_LOOKUP` when linking against system symbols without full SDK `.tbd`!
						if (!cfg.allow_undefined_dynamic_lookup && slot->name().starts_with("_") && fallback_libsystem_id != 0xFFFFFFFFu &&
							dylibs[fallback_libsystem_id].exports.empty())
						{
							pl.origin = macho_sym_tier::dylib_import;
							pl.file_id = fallback_libsystem_id;
						}
						else if (!cfg.allow_undefined_dynamic_lookup)
						{
							diag.code = errc::undefined_symbol;
							diag.message = ::fast_io::concat_fast_io(
								"ld64.fld: undefined symbol: ", slot->name(), " (referenced by ", obj.display_path, ")");
							return diag.code;
						}
					}
					else
					{
						diag.code = errc::undefined_symbol;
						diag.message = ::fast_io::concat_fast_io(
							"ld64.fld: undefined symbol: ", slot->name(), " (referenced by ", obj.display_path, ")");
						return diag.code;
					}
				}

				if (pl.origin == macho_sym_tier::dylib_import && pl.file_id < dylibs.size())
				{
					dylibs[pl.file_id].is_needed.store(true, ::std::memory_order_relaxed);
				}

				unsigned const rtype{rel.type()};
				bool const is_branch{
					(cfg.arch == macho_arch_kind::x86_64 && rtype == 2u /* X86_64_RELOC_BRANCH */) ||
					(cfg.arch == macho_arch_kind::arm64 && rtype == 2u /* ARM64_RELOC_BRANCH26 */)};
				bool const is_got{
					(cfg.arch == macho_arch_kind::x86_64 && (rtype == 3u || rtype == 4u)) ||
					(cfg.arch == macho_arch_kind::arm64 && (rtype == 5u || rtype == 6u || rtype == 7u))};

				if (is_branch && (pl.origin == macho_sym_tier::dylib_import || pl.origin == macho_sym_tier::undefined))
				{
					if (!pl.needs_stub.exchange(true, ::std::memory_order_relaxed))
					{
						stub_syms.push_back(slot);
					}
					if (!pl.needs_got.exchange(true, ::std::memory_order_relaxed))
					{
						got_syms.push_back(slot);
					}
				}
				else if (is_got)
				{
					if (!pl.needs_got.exchange(true, ::std::memory_order_relaxed))
					{
						got_syms.push_back(slot);
					}
				}
				else if (rtype == 0u /* UNSIGNED */ && rel.length_log2() == 3u && !rel.pcrel() &&
						 sc.segname != "__TEXT" &&
						 (pl.origin == macho_sym_tier::dylib_import || pl.origin == macho_sym_tier::undefined))
				{
					pl.has_data_bind.store(true, ::std::memory_order_relaxed);
				}
			}
		}
	}

	// Scan `__LD,__compact_unwind` records across alive objects to register personality GOT slots (`___gxx_personality_v0`),
	// count live unwind records & LSDAs, and prepare exact single-pass `__TEXT,__unwind_info` synthesis!
	struct compact_unwind_raw_rec
	{
		::std::uint32_t file_id{};
		::std::uint32_t cu_sec_idx{};
		::std::uint32_t rec_off{};
		::std::uint32_t range_len{};
		::std::uint32_t encoding{};
		::std::int32_t func_rel_idx{-1};
		::std::int32_t pers_rel_idx{-1};
		::std::int32_t lsda_rel_idx{-1};
		::std::uint8_t pers_index_1based{};
		bool has_lsda{};
	};
	fld_vec<compact_unwind_raw_rec> cu_raw_records{};
	fld_vec<macho_sym_slot_t *> cu_personalities{};

	for (auto const &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
		{
			auto const &sc{obj.sections[si]};
			if (sc.sectname != "__compact_unwind" || sc.data == nullptr || sc.size < 32u)
			{
				continue;
			}
			::std::size_t const nrecs{static_cast<::std::size_t>(sc.size / 32ULL)};
			fld_vec<::std::int32_t> f_rel(nrecs, -1);
			fld_vec<::std::int32_t> p_rel(nrecs, -1);
			fld_vec<::std::int32_t> l_rel(nrecs, -1);
			for (::std::size_t ri{}; ri != sc.relocs.size(); ++ri)
			{
				auto const &rel{sc.relocs[ri]};
				if (cfg.arch == macho_arch_kind::arm64 && rel.type() == 10u)
				{
					continue;
				}
				::std::uint32_t const roff{static_cast<::std::uint32_t>(rel.r_address)};
				::std::size_t const r_idx{roff >> 5u};
				if (r_idx >= nrecs)
				{
					continue;
				}
				unsigned const fld_off{roff & 31u};
				if (fld_off == 0u)
				{
					f_rel[r_idx] = static_cast<::std::int32_t>(ri);
				}
				else if (fld_off == 16u)
				{
					p_rel[r_idx] = static_cast<::std::int32_t>(ri);
				}
				else if (fld_off == 24u)
				{
					l_rel[r_idx] = static_cast<::std::int32_t>(ri);
				}
			}

			for (::std::size_t r_idx{}; r_idx != nrecs; ++r_idx)
			{
				::std::uint32_t const rec_off{static_cast<::std::uint32_t>(r_idx * 32u)};
				::std::uint32_t const rlen{::fast_ld::core::read_le<::std::uint32_t>(sc.data + rec_off + 8u)};
				if (rlen == 0u || f_rel[r_idx] < 0)
				{
					continue;
				}
				// Verify the target function's section survived `-dead_strip` (and did not lose weak coalescing if external):
				auto const &frel{sc.relocs[static_cast<::std::size_t>(f_rel[r_idx])]};
				bool func_alive{};
				if (frel.is_extern())
				{
					::std::uint32_t const snum{frel.symnum()};
					if (snum < obj.symbols.size())
					{
						auto const &sy{obj.symbols[snum]};
						if (sy.n_sect > 0u && sy.n_sect < obj.sections.size() && obj.sections[sy.n_sect].alive)
						{
							func_alive = true;
						}
					}
				}
				else
				{
					::std::uint32_t const tsec{frel.symnum()};
					if (tsec > 0u && tsec < obj.sections.size() && obj.sections[tsec].alive)
					{
						func_alive = true;
					}
				}
				if (!func_alive)
				{
					continue;
				}

				compact_unwind_raw_rec crec{};
				crec.file_id = obj.file_id;
				crec.cu_sec_idx = static_cast<::std::uint32_t>(si);
				crec.rec_off = rec_off;
				crec.range_len = rlen;
				crec.encoding = ::fast_ld::core::read_le<::std::uint32_t>(sc.data + rec_off + 12u);
				crec.func_rel_idx = f_rel[r_idx];
				crec.pers_rel_idx = p_rel[r_idx];
				crec.lsda_rel_idx = l_rel[r_idx];
				crec.has_lsda = (l_rel[r_idx] >= 0) ||
								(::fast_ld::core::read_le<::std::uint64_t>(sc.data + rec_off + 24u) != 0ULL);

				if (p_rel[r_idx] >= 0)
				{
					auto const &prel{sc.relocs[static_cast<::std::size_t>(p_rel[r_idx])]};
					if (prel.is_extern() && prel.symnum() < obj.symbols.size() &&
						obj.symbols[prel.symnum()].global_slot != nullptr)
					{
						auto *pslot{static_cast<macho_sym_slot_t *>(obj.symbols[prel.symnum()].global_slot)};
						auto &ppl{pslot->payload};
						if (ppl.origin == macho_sym_tier::undefined && !cfg.allow_undefined_dynamic_lookup)
						{
							if (pslot->name().starts_with("_") && fallback_libsystem_id != 0xFFFFFFFFu &&
								dylibs[fallback_libsystem_id].exports.empty())
							{
								ppl.origin = macho_sym_tier::dylib_import;
								ppl.file_id = fallback_libsystem_id;
							}
							else
							{
								diag.code = errc::undefined_symbol;
								diag.message = ::fast_io::concat_fast_io(
									"ld64.fld: undefined personality symbol: ", pslot->name(), " (referenced by ", obj.display_path, ")");
								return diag.code;
							}
						}
						if (ppl.origin == macho_sym_tier::dylib_import && ppl.file_id < dylibs.size())
						{
							dylibs[ppl.file_id].is_needed.store(true, ::std::memory_order_relaxed);
						}
						if (!ppl.needs_got.exchange(true, ::std::memory_order_relaxed))
						{
							got_syms.push_back(pslot);
						}
						::std::uint8_t pidx{};
						for (::std::size_t pi{}; pi != cu_personalities.size(); ++pi)
						{
							if (cu_personalities[pi] == pslot)
							{
								pidx = static_cast<::std::uint8_t>(pi + 1u);
								break;
							}
						}
						if (pidx == 0u && cu_personalities.size() < 3u)
						{
							cu_personalities.push_back(pslot);
							pidx = static_cast<::std::uint8_t>(cu_personalities.size());
						}
						crec.pers_index_1based = pidx;
					}
				}
				cu_raw_records.push_back(crec);
			}
		}
	}

	::fast_io::operations::parallel_qsort(pool, got_syms.begin(), got_syms.end(), [](auto const *a, auto const *b) noexcept { return a->name() < b->name(); });
	::fast_io::operations::parallel_qsort(pool, stub_syms.begin(), stub_syms.end(), [](auto const *a, auto const *b) noexcept { return a->name() < b->name(); });
	for (::std::uint32_t i{}; i != got_syms.size(); ++i)
	{
		got_syms[i]->payload.got_idx = i;
	}
	for (::std::uint32_t i{}; i != stub_syms.size(); ++i)
	{
		stub_syms[i]->payload.stub_idx = i;
	}

	// Determine needed dylibs & assign 1-based `out_ordinal` (`dyld4` requires >=1 `LC_LOAD_DYLIB` on every `MH_EXECUTE`/`MH_DYLIB`/`MH_BUNDLE`!):
	fld_vec<macho_dylib_file *> needed_dylibs{};
	for (auto &dy : dylibs)
	{
		if (dy.is_needed.load(::std::memory_order_relaxed))
		{
			dy.out_ordinal = static_cast<::std::uint32_t>(needed_dylibs.size() + 1u);
			needed_dylibs.push_back(__builtin_addressof(dy));
		}
	}
	if (needed_dylibs.empty() && !cfg.no_system_dylib && fallback_libsystem_id < dylibs.size())
	{
		auto &sdy{dylibs[fallback_libsystem_id]};
		sdy.is_needed.store(true, ::std::memory_order_relaxed);
		sdy.out_ordinal = 1u;
		needed_dylibs.push_back(__builtin_addressof(sdy));
	}

	// ========================================================================
	// Layout Mach-O 64-bit Segments & Sections (`__PAGEZERO`, `__TEXT`, `__DATA`, `__LINKEDIT`)
	// ========================================================================
	::std::uint64_t const page_sz{(cfg.arch == macho_arch_kind::arm64) ? 0x4000ULL : 0x1000ULL};
	::std::uint64_t const text_base_va{
		(cfg.output_kind == macho_output_kind::mh_execute) ? 0x100000000ULL : 0x0ULL};
	::std::size_t const stub_entry_sz{(cfg.arch == macho_arch_kind::arm64) ? 12u : 6u};

	struct macho_out_sec
	{
		::std::string_view segname{};
		::std::string_view sectname{};
		::std::uint64_t va{};
		::std::uint64_t size{};
		::std::uint32_t file_off{};
		::std::uint32_t align_p2{};
		::std::uint32_t flags{};
		::std::uint8_t out_n_sect{}; // 1-based across all output sections!
		bool is_zerofill{};
		bool is_synth{};
		fld_vec<macho_sec_chunk *> chunks{};
	};

	fld_vec<macho_out_sec> text_secs{};
	fld_vec<macho_out_sec> data_secs{};

	auto add_input_chunk_to = [](fld_vec<macho_out_sec> &list, ::std::string_view seg, ::std::string_view sect, macho_sec_chunk *sc) {
		bool const zf{((sc->flags & 0xFFu) == S_ZEROFILL_V)};
		for (auto &os : list)
		{
			if (!os.is_synth && os.sectname == sect && os.is_zerofill == zf)
			{
				if (sc->align_p2 > os.align_p2)
				{
					os.align_p2 = sc->align_p2;
				}
				os.chunks.push_back(sc);
				return;
			}
		}
		macho_out_sec ns{};
		ns.segname = seg;
		ns.sectname = sect;
		ns.align_p2 = sc->align_p2;
		ns.flags = sc->flags;
		ns.is_zerofill = zf;
		ns.chunks.push_back(sc);
		list.push_back(::std::move(ns));
	};

	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
		{
			auto &sc{obj.sections[si]};
			if (!sc.alive || sc.size == 0u)
			{
				continue;
			}
			if (sc.segname == "__TEXT")
			{
				add_input_chunk_to(text_secs, "__TEXT", sc.sectname, __builtin_addressof(sc));
			}
			else
			{
				add_input_chunk_to(data_secs, "__DATA", sc.sectname, __builtin_addressof(sc));
			}
		}
	}

	// Ensure `__TEXT,__text` exists even if empty, and add `__TEXT,__stubs` if `stub_syms` is non-empty!
	bool has_text_sect{};
	for (auto const &os : text_secs)
	{
		if (os.sectname == "__text")
		{
			has_text_sect = true;
			break;
		}
	}
	if (!has_text_sect)
	{
		macho_out_sec ts{};
		ts.segname = "__TEXT";
		ts.sectname = "__text";
		ts.align_p2 = 2u;
		ts.flags = S_REGULAR_V | S_ATTR_PURE_INSTRUCTIONS_V | S_ATTR_SOME_INSTRUCTIONS_V;
		ts.is_synth = true;
		ts.size = 4u;
		text_secs.insert(text_secs.begin(), ::std::move(ts));
	}
	::std::uint32_t stubs_idx_in_text{0xFFFFFFFFu};
	if (!stub_syms.empty())
	{
		macho_out_sec ss{};
		ss.segname = "__TEXT";
		ss.sectname = "__stubs";
		ss.align_p2 = 2u;
		ss.flags = S_REGULAR_V | S_ATTR_PURE_INSTRUCTIONS_V | S_ATTR_SOME_INSTRUCTIONS_V;
		ss.is_synth = true;
		ss.size = stub_syms.size() * stub_entry_sz;
		stubs_idx_in_text = static_cast<::std::uint32_t>(text_secs.size());
		text_secs.push_back(::std::move(ss));
	}

	::std::uint32_t unwind_idx_in_text{0xFFFFFFFFu};
	if (!cu_raw_records.empty())
	{
		::std::size_t const n_cu{cu_raw_records.size()};
		::std::size_t n_lsda{};
		for (auto const &cr : cu_raw_records)
		{
			if (cr.has_lsda)
			{
				++n_lsda;
			}
		}
		::std::size_t const n_pages{(n_cu + 510u) / 511u};
		::std::size_t const hdr_and_pers{28u + cu_personalities.size() * 4u};
		::std::size_t const idx_and_lsda{hdr_and_pers + (n_pages + 1u) * 12u + n_lsda * 8u};
		::std::size_t const pages_off{::fast_ld::core::align_up(idx_and_lsda, 4u)};
		::std::size_t const last_page_entries{n_cu - (n_pages - 1u) * 511u};
		::std::size_t const unwind_total_sz{pages_off + (n_pages - 1u) * 4096u + (8u + last_page_entries * 8u)};

		macho_out_sec us{};
		us.segname = "__TEXT";
		us.sectname = "__unwind_info";
		us.align_p2 = 2u;
		us.flags = S_REGULAR_V;
		us.is_synth = true;
		us.size = unwind_total_sz;
		unwind_idx_in_text = static_cast<::std::uint32_t>(text_secs.size());
		text_secs.push_back(::std::move(us));
	}

	// Add `__DATA,__got` (at start of `__DATA` so `LC_DYLD_INFO_ONLY` bind opcodes target segment index `data_seg_idx`, offset `0`!)
	::std::uint32_t got_idx_in_data{0xFFFFFFFFu};
	if (!got_syms.empty())
	{
		macho_out_sec gs{};
		gs.segname = "__DATA";
		gs.sectname = "__got";
		gs.align_p2 = 3u;
		gs.flags = S_NON_LAZY_SYMBOL_POINTERS_V;
		gs.is_synth = true;
		gs.size = got_syms.size() * 8u;
		data_secs.insert(data_secs.begin(), ::std::move(gs));
		got_idx_in_data = 0u;
	}

	// Sort `data_secs` so `is_zerofill` sections (`__bss`, `__common`) come at the VERY END of `__DATA`!
	::std::stable_sort(data_secs.begin(), data_secs.end(), [](macho_out_sec const &a, macho_out_sec const &b) noexcept {
		return static_cast<int>(a.is_zerofill) < static_cast<int>(b.is_zerofill);
	});
	// Re-find `got_idx_in_data` after stable sort:
	for (::std::uint32_t i{}; i != data_secs.size(); ++i)
	{
		if (data_secs[i].is_synth && data_secs[i].sectname == "__got")
		{
			got_idx_in_data = i;
			break;
		}
	}

	// Append Mach-O `COMMON` symbols (`__DATA,__common` zerofill) at the end of `data_secs`!
	::std::uint64_t common_total_sz{};
	symtab.for_each_occupied([&](macho_sym_slot_t &s) {
		::std::uint64_t const csz{s.payload.common_size.load(::std::memory_order_relaxed)};
		if (s.payload.origin == macho_sym_tier::weak_or_common && csz != 0u)
		{
			common_total_sz = ::fast_ld::core::align_up(common_total_sz, 8ULL) + csz;
		}
	});
	::std::uint32_t common_idx_in_data{0xFFFFFFFFu};
	if (common_total_sz != 0u)
	{
		macho_out_sec cs{};
		cs.segname = "__DATA";
		cs.sectname = "__common";
		cs.align_p2 = 3u;
		cs.flags = S_ZEROFILL_V;
		cs.is_zerofill = true;
		cs.is_synth = true;
		cs.size = common_total_sz;
		common_idx_in_data = static_cast<::std::uint32_t>(data_secs.size());
		data_secs.push_back(::std::move(cs));
	}

	// Assign 1-based `out_n_sect` across `text_secs` + `data_secs`!
	::std::uint8_t next_n_sect{1u};
	for (auto &os : text_secs)
	{
		os.out_n_sect = next_n_sect++;
	}
	for (auto &os : data_secs)
	{
		os.out_n_sect = next_n_sect++;
	}

	// Calculate exact `sizeofcmds` so `__TEXT` sections start cleanly right after Load Commands!
	bool const has_pagezero{cfg.output_kind == macho_output_kind::mh_execute};
	bool const has_data_seg{!data_secs.empty()};
	::std::size_t sizeofcmds{};
	if (has_pagezero)
	{
		sizeofcmds += sizeof(SegmentCommand64);
	}
	sizeofcmds += sizeof(SegmentCommand64) + text_secs.size() * sizeof(Section64);
	if (has_data_seg)
	{
		sizeofcmds += sizeof(SegmentCommand64) + data_secs.size() * sizeof(Section64);
	}
	sizeofcmds += sizeof(SegmentCommand64); // `__LINKEDIT`
	sizeofcmds += sizeof(DyldInfoCommand);  // `LC_DYLD_INFO_ONLY`
	sizeofcmds += sizeof(SymtabCommand);    // `LC_SYMTAB`
	sizeofcmds += sizeof(DysymtabCommand);  // `LC_DYSYMTAB`
	if (cfg.output_kind == macho_output_kind::mh_execute)
	{
		sizeofcmds += 32u;                       // `LC_LOAD_DYLINKER` `"/usr/lib/dyld"` (12 + 14 = 26 -> aligned to 8 = 32!)
		sizeofcmds += sizeof(EntryPointCommand); // `LC_MAIN` (24B)
	}
	else if (cfg.output_kind == macho_output_kind::mh_dylib)
	{
		auto const [_, base_fn]{::fast_ld::core::split_parent_and_filename(cfg.output_path)};
		::std::string_view const id_nm{!cfg.install_name.empty() ? cfg.install_name : base_fn};
		sizeofcmds += static_cast<::std::size_t>(::fast_ld::core::align_up(24u + id_nm.size() + 1u, 8u));
	}
	sizeofcmds += sizeof(UuidCommand);         // `LC_UUID` (24B)
	sizeofcmds += sizeof(BuildVersionCommand); // `LC_BUILD_VERSION` (24B)
	for (auto const *dy : needed_dylibs)
	{
		sizeofcmds += static_cast<::std::size_t>(::fast_ld::core::align_up(24u + dy->install_name.size() + 1u, 8u));
	}
	for (::std::string_view rp : cfg.rpaths)
	{
		sizeofcmds += static_cast<::std::size_t>(::fast_ld::core::align_up(12u + rp.size() + 1u, 8u));
	}
	if (cfg.adhoc_codesign)
	{
		sizeofcmds += sizeof(LinkeditDataCommand); // `LC_CODE_SIGNATURE` (16B)
	}

	// Layout `__TEXT` sections starting right after `sizeof(MachHeader64) + sizeofcmds` (with 64B headerpad)!
	::std::uint64_t cur_off{::fast_ld::core::align_up(sizeof(MachHeader64) + sizeofcmds + 64u, 16u)};
	for (auto &os : text_secs)
	{
		::std::uint64_t const al{1ULL << os.align_p2};
		cur_off = ::fast_ld::core::align_up(cur_off, al);
		os.file_off = static_cast<::std::uint32_t>(cur_off);
		os.va = text_base_va + cur_off;
		if (!os.is_synth)
		{
			::std::uint64_t soff{};
			for (macho_sec_chunk *sc : os.chunks)
			{
				soff = ::fast_ld::core::align_up(soff, 1ULL << sc->align_p2);
				sc->out_va = os.va + soff;
				sc->out_sec_idx = os.out_n_sect;
				soff += sc->size;
			}
			os.size = soff;
		}
		cur_off += os.size;
	}
	::std::uint64_t const text_seg_filesize{::fast_ld::core::align_up(cur_off, page_sz)};
	::std::uint64_t const text_seg_vmsize{text_seg_filesize};

	// Layout `__DATA` sections!
	::std::uint64_t const data_seg_fileoff{text_seg_filesize};
	::std::uint64_t const data_seg_vmaddr{text_base_va + text_seg_vmsize};
	::std::uint64_t data_file_cur{data_seg_fileoff};
	::std::uint64_t data_vm_cur{data_seg_vmaddr};

	for (auto &os : data_secs)
	{
		::std::uint64_t const al{1ULL << os.align_p2};
		data_vm_cur = ::fast_ld::core::align_up(data_vm_cur, al);
		os.va = data_vm_cur;
		if (!os.is_zerofill)
		{
			data_file_cur = data_seg_fileoff + (data_vm_cur - data_seg_vmaddr);
			os.file_off = static_cast<::std::uint32_t>(data_file_cur);
		}
		else
		{
			os.file_off = 0u;
		}
		if (!os.is_synth)
		{
			::std::uint64_t soff{};
			for (macho_sec_chunk *sc : os.chunks)
			{
				soff = ::fast_ld::core::align_up(soff, 1ULL << sc->align_p2);
				sc->out_va = os.va + soff;
				sc->out_sec_idx = os.out_n_sect;
				soff += sc->size;
			}
			os.size = soff;
		}
		data_vm_cur += os.size;
		if (!os.is_zerofill)
		{
			data_file_cur = data_seg_fileoff + (data_vm_cur - data_seg_vmaddr);
		}
	}
	::std::uint64_t const data_seg_filesize{
		has_data_seg ? ::fast_ld::core::align_up(data_file_cur - data_seg_fileoff, page_sz) : 0ULL};
	::std::uint64_t const data_seg_vmsize{
		has_data_seg ? ::fast_ld::core::align_up(data_vm_cur - data_seg_vmaddr, page_sz) : 0ULL};

	// Finalize all Global Symbol VAs!
	::std::uint64_t const stubs_base_va{(stubs_idx_in_text != 0xFFFFFFFFu) ? text_secs[stubs_idx_in_text].va : 0ULL};
	::std::uint64_t const got_base_va{(got_idx_in_data != 0xFFFFFFFFu) ? data_secs[got_idx_in_data].va : 0ULL};
	::std::uint64_t common_cur_va{(common_idx_in_data != 0xFFFFFFFFu) ? data_secs[common_idx_in_data].va : 0ULL};

	symtab.for_each_occupied([&](macho_sym_slot_t &s) {
		auto &pl{s.payload};
		::std::uint64_t const csz{pl.common_size.load(::std::memory_order_relaxed)};
		if (pl.origin == macho_sym_tier::linker_synth)
		{
			pl.final_va = text_base_va;
		}
		else if (pl.origin == macho_sym_tier::weak_or_common && csz != 0u)
		{
			common_cur_va = ::fast_ld::core::align_up(common_cur_va, 8ULL);
			pl.final_va = common_cur_va;
			common_cur_va += csz;
		}
		else if (pl.origin == macho_sym_tier::strong_obj || pl.origin == macho_sym_tier::weak_or_common)
		{
			if (pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
			{
				auto const &sy{objects[pl.file_id].symbols[pl.sym_idx]};
				if ((sy.n_type & N_TYPE_MASK_V) == N_ABS_V)
				{
					pl.final_va = sy.n_value;
				}
				else if (sy.n_sect > 0u && sy.n_sect < objects[pl.file_id].sections.size())
				{
					auto const &sc{objects[pl.file_id].sections[sy.n_sect]};
					pl.final_va = sc.out_va + (sy.n_value - sc.in_addr);
				}
			}
		}
		else if (pl.stub_idx != 0xFFFFFFFFu)
		{
			pl.final_va = stubs_base_va + static_cast<::std::uint64_t>(pl.stub_idx) * stub_entry_sz;
		}
	});

	// Pre-bake Direct-Wire L1-Resident `sym_lut` per live Mach-O object in parallel across 32 cores!
	pool.parallel_for_index(objects.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		auto &obj{objects[oi]};
		if (!obj.alive.load(::std::memory_order_relaxed) || obj.symbols.empty())
		{
			return;
		}
		obj.sym_lut.resize(obj.symbols.size());
		for (::std::size_t si{}; si != obj.symbols.size(); ++si)
		{
			auto const &sy{obj.symbols[si]};
			macho_sym_lut_entry le{};
			if (sy.global_slot != nullptr)
			{
				auto const &pl{static_cast<macho_sym_slot_t const *>(sy.global_slot)->payload};
				le.final_va = pl.final_va;
				::std::uint64_t const gva{(pl.got_idx != 0xFFFFFFFFu) ? (got_base_va + static_cast<::std::uint64_t>(pl.got_idx) * 8u) : 0ULL};
				bool const loc{(pl.origin != macho_sym_tier::dylib_import && pl.origin != macho_sym_tier::undefined)};
				le.got_and_local = (gva & ~1ULL) | (loc ? 1ULL : 0ULL);
			}
			else if (sy.n_sect > 0u && sy.n_sect < obj.sections.size())
			{
				auto const &tsc{obj.sections[sy.n_sect]};
				le.final_va = tsc.out_va + (sy.n_value - tsc.in_addr);
				le.got_and_local = 1ULL;
			}
			else
			{
				le.final_va = sy.n_value;
				le.got_and_local = 1ULL;
			}
			obj.sym_lut[si] = le;
		}
	});

	// Verify Entry Symbol for `MH_EXECUTE`!
	::std::uint64_t entry_off_in_file{};
	if (cfg.output_kind == macho_output_kind::mh_execute)
	{
		auto *es{symtab.find(cfg.entry_symbol)};
		if (es == nullptr || es->payload.origin == macho_sym_tier::undefined || es->payload.final_va < text_base_va)
		{
			diag.code = errc::undefined_symbol;
			diag.message = ::fast_io::concat_fast_io("ld64.fld: undefined entry point symbol: ", cfg.entry_symbol);
			return diag.code;
		}
		entry_off_in_file = es->payload.final_va - text_base_va;
	}

	// ========================================================================
	// Build `__LINKEDIT` Contents:
	//   1. `rebase` opcodes (`LC_DYLD_INFO_ONLY` for ASLR pointers inside `__DATA`!)
	//   2. `bind` opcodes (`LC_DYLD_INFO_ONLY` binding `__DATA,__got` slots!)
	//   3. `export` trie (`LC_DYLD_INFO_ONLY` for exported global symbols!)
	//   4. `symtab` (`Nlist64`) + `strtab`
	//   5. `LC_CODE_SIGNATURE` (parallel SHA-256 SuperBlob!)
	// ========================================================================
	::std::uint8_t const data_seg_ordinal{static_cast<::std::uint8_t>(has_pagezero ? 2u : 1u)};

	// 1. Collect ASLR Rebase offsets & external `__DATA` pointer Bind records (`UNSIGNED` 8-byte pointers & local GOT slots!)
	struct macho_data_bind_rec
	{
		macho_sym_slot_t *slot{};
		::std::uint64_t data_offset{};
		::std::int64_t addend{};
	};
	fld_vec<::std::uint64_t> rebase_offsets_in_data{};
	fld_vec<macho_data_bind_rec> data_binds{};

	for (::std::size_t gi{}; gi != got_syms.size(); ++gi)
	{
		auto const &pl{got_syms[gi]->payload};
		if (pl.origin != macho_sym_tier::dylib_import && pl.origin != macho_sym_tier::undefined)
		{
			rebase_offsets_in_data.push_back((got_base_va - data_seg_vmaddr) + gi * 8u);
		}
	}
	for (auto const &os : data_secs)
	{
		if (os.is_synth || os.is_zerofill)
		{
			continue;
		}
		for (macho_sec_chunk const *sc : os.chunks)
		{
			auto const &obj{objects[sc->file_id]};
			::std::int64_t pending_add{};
			bool prev_sub{};
			for (auto const &rel : sc->relocs)
			{
				unsigned const rtype{rel.type()};
				if (cfg.arch == macho_arch_kind::arm64 && rtype == 10u /* ARM64_RELOC_ADDEND */)
				{
					::std::uint32_t const raw24{rel.symnum()};
					pending_add = (raw24 & 0x800000u) != 0u
									  ? static_cast<::std::int64_t>(static_cast<::std::int32_t>(raw24 | 0xFF000000u))
									  : static_cast<::std::int64_t>(raw24);
					continue;
				}
				if ((cfg.arch == macho_arch_kind::x86_64 && rtype == 5u) ||
					(cfg.arch == macho_arch_kind::arm64 && rtype == 1u))
				{
					prev_sub = true;
					continue;
				}
				if (!prev_sub && rtype == 0u /* UNSIGNED */ && rel.length_log2() == 3u /* 8-byte */ && !rel.pcrel())
				{
					::std::uint32_t const roff{static_cast<::std::uint32_t>(rel.r_address)};
					::std::uint64_t const doff{(sc->out_va - data_seg_vmaddr) + roff};
					macho_sym_slot_t *ext_bind_slot{};
					if (rel.is_extern())
					{
						::std::uint32_t const snum{rel.symnum()};
						if (snum < obj.symbols.size() && obj.symbols[snum].global_slot != nullptr)
						{
							auto *sl{static_cast<macho_sym_slot_t *>(obj.symbols[snum].global_slot)};
							if (sl->payload.origin == macho_sym_tier::dylib_import ||
								sl->payload.origin == macho_sym_tier::undefined)
							{
								ext_bind_slot = sl;
							}
						}
					}
					if (ext_bind_slot != nullptr)
					{
						::std::int64_t imp_add{pending_add};
						if (sc->data != nullptr && static_cast<::std::uint64_t>(roff) + 8ULL <= sc->size)
						{
							imp_add += ::fast_ld::core::read_le<::std::int64_t>(sc->data + roff);
						}
						data_binds.push_back(macho_data_bind_rec{ext_bind_slot, doff, imp_add});
					}
					else
					{
						rebase_offsets_in_data.push_back(doff);
					}
				}
				pending_add = 0;
				prev_sub = false;
			}
		}
	}
	if (rebase_offsets_in_data.size() > 1u)
	{
		::fast_io::operations::parallel_timsort(pool, rebase_offsets_in_data.begin(), rebase_offsets_in_data.end());
	}

	fld_vec<::std::byte> rebase_opcodes{};
	if (!rebase_offsets_in_data.empty() && has_data_seg)
	{
		rebase_opcodes.push_back(::std::byte{0x11u}); // REBASE_OPCODE_SET_TYPE_IMM | REBASE_TYPE_POINTER (1)
		::std::size_t r_idx{};
		while (r_idx < rebase_offsets_in_data.size())
		{
			::std::uint64_t const start_off{rebase_offsets_in_data[r_idx]};
			::std::size_t run{1u};
			while (r_idx + run < rebase_offsets_in_data.size() &&
				   rebase_offsets_in_data[r_idx + run] == start_off + run * 8ULL)
			{
				++run;
			}
			rebase_opcodes.push_back(static_cast<::std::byte>(0x20u | data_seg_ordinal)); // SET_SEGMENT_AND_OFFSET_ULEB
			append_uleb(rebase_opcodes, start_off);
			if (run <= 15u)
			{
				rebase_opcodes.push_back(static_cast<::std::byte>(0x50u | run)); // DO_REBASE_IMM_TIMES(run)
			}
			else
			{
				rebase_opcodes.push_back(::std::byte{0x60u}); // DO_REBASE_ULEB_TIMES
				append_uleb(rebase_opcodes, run);
			}
			r_idx += run;
		}
		rebase_opcodes.push_back(::std::byte{0x00u}); // REBASE_OPCODE_DONE
		while ((rebase_opcodes.size() & 7u) != 0u)
		{
			rebase_opcodes.push_back(::std::byte{0x00u});
		}
	}

	// 2. Build `bind` opcodes for imported `__DATA,__got` entries AND imported `__DATA` 8-byte pointers (e.g. RTTI/vtables)!
	fld_vec<::std::byte> bind_opcodes{};
	::std::int64_t cur_bind_addend{};
	auto emit_one_bind = [&](macho_sym_slot_t *s, ::std::uint64_t data_off, ::std::int64_t addend) {
		auto const &pl{s->payload};
		if (bind_opcodes.empty())
		{
			bind_opcodes.push_back(::std::byte{0x51u}); // BIND_OPCODE_SET_TYPE_IMM | BIND_TYPE_POINTER (1)
		}
		if (pl.origin == macho_sym_tier::dylib_import && pl.file_id < dylibs.size())
		{
			::std::uint32_t const ord{dylibs[pl.file_id].out_ordinal};
			if (ord <= 15u)
			{
				bind_opcodes.push_back(static_cast<::std::byte>(0x10u | ord)); // SET_DYLIB_ORDINAL_IMM
			}
			else
			{
				bind_opcodes.push_back(::std::byte{0x20u}); // SET_DYLIB_ORDINAL_ULEB
				append_uleb(bind_opcodes, ord);
			}
		}
		else
		{
			// `BIND_SPECIAL_DYLIB_FLAT_LOOKUP` (`-2` -> `0x3E`):
			bind_opcodes.push_back(::std::byte{0x3Eu});
		}
		bind_opcodes.push_back(::std::byte{0x40u}); // SET_SYMBOL_TRAILING_FLAGS_IMM(0)
		for (char c : s->name())
		{
			bind_opcodes.push_back(static_cast<::std::byte>(static_cast<unsigned char>(c)));
		}
		bind_opcodes.push_back(::std::byte{0x00u});
		if (addend != cur_bind_addend)
		{
			bind_opcodes.push_back(::std::byte{0x60u}); // BIND_OPCODE_SET_ADDEND_SLEB
			append_sleb(bind_opcodes, addend);
			cur_bind_addend = addend;
		}
		bind_opcodes.push_back(static_cast<::std::byte>(0x70u | data_seg_ordinal)); // SET_SEGMENT_AND_OFFSET_ULEB
		append_uleb(bind_opcodes, data_off);
		bind_opcodes.push_back(::std::byte{0x90u}); // BIND_OPCODE_DO_BIND
	};
	for (::std::size_t gi{}; gi != got_syms.size(); ++gi)
	{
		auto *s{got_syms[gi]};
		auto const &pl{s->payload};
		if (pl.origin != macho_sym_tier::dylib_import && pl.origin != macho_sym_tier::undefined)
		{
			continue;
		}
		emit_one_bind(s, (got_base_va - data_seg_vmaddr) + gi * 8u, 0);
	}
	for (auto const &db : data_binds)
	{
		emit_one_bind(db.slot, db.data_offset, db.addend);
	}
	if (!bind_opcodes.empty())
	{
		bind_opcodes.push_back(::std::byte{0x00u}); // BIND_OPCODE_DONE
		while ((bind_opcodes.size() & 7u) != 0u)
		{
			bind_opcodes.push_back(::std::byte{0x00u});
		}
	}

	// 3. Build Export Trie + `LC_SYMTAB` (`extdefs` then `undefs`)!
	fld_vec<::std::pair<::std::string_view, ::std::uint64_t>> exported_trie_syms{};
	fld_vec<macho_sym_slot_t *> symtab_extdefs{};
	fld_vec<macho_sym_slot_t *> symtab_undefs{};

	bool const export_all_globals{
		cfg.output_kind != macho_output_kind::mh_execute || cfg.export_dynamic};
	symtab.for_each_occupied([&](macho_sym_slot_t &s) {
		auto const &pl{s.payload};
		if (pl.origin == macho_sym_tier::strong_obj || pl.origin == macho_sym_tier::weak_or_common)
		{
			bool is_pext{};
			if (pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
			{
				is_pext = ((objects[pl.file_id].symbols[pl.sym_idx].n_type & N_PEXT_V) != 0u);
			}
			if (!is_pext)
			{
				symtab_extdefs.push_back(__builtin_addressof(s));
				if (pl.final_va >= text_base_va &&
					(export_all_globals || pl.origin == macho_sym_tier::weak_or_common || s.name() == "__mh_execute_header"))
				{
					exported_trie_syms.push_back({s.name(), pl.final_va - text_base_va});
				}
			}
		}
		else if ((pl.origin == macho_sym_tier::dylib_import || pl.origin == macho_sym_tier::undefined) &&
				 (pl.got_idx != 0xFFFFFFFFu || pl.stub_idx != 0xFFFFFFFFu || pl.has_data_bind.load(::std::memory_order_relaxed)))
		{
			symtab_undefs.push_back(__builtin_addressof(s));
		}
	});
	::fast_io::operations::parallel_qsort(pool, exported_trie_syms.begin(), exported_trie_syms.end(), [](auto const &a, auto const &b) noexcept {
		return a.first < b.first;
	});
	::fast_io::operations::parallel_qsort(pool, symtab_extdefs.begin(), symtab_extdefs.end(), [](auto const *a, auto const *b) noexcept {
		return a->name() < b->name();
	});
	::fast_io::operations::parallel_qsort(pool, symtab_undefs.begin(), symtab_undefs.end(), [](auto const *a, auto const *b) noexcept {
		return a->name() < b->name();
	});

	fld_vec<::std::byte> export_trie_bytes{};
	build_macho_export_trie(exported_trie_syms, export_trie_bytes);

	// 4. Build `Nlist64` array & `strtab`!
	fld_vec<char> macho_strtab{};
	macho_strtab.push_back(' ');
	macho_strtab.push_back('\0');
	auto add_macho_str = [&](::std::string_view sv) -> ::std::uint32_t {
		::std::uint32_t const off{static_cast<::std::uint32_t>(macho_strtab.size())};
		for (char c : sv)
		{
			macho_strtab.push_back(c);
		}
		macho_strtab.push_back('\0');
		return off;
	};

	fld_vec<Nlist64> out_nlists{};
	out_nlists.reserve(symtab_extdefs.size() + symtab_undefs.size());
	for (macho_sym_slot_t const *s : symtab_extdefs)
	{
		auto const &pl{s->payload};
		Nlist64 nl{};
		nl.n_strx = add_macho_str(s->name());
		nl.n_type = N_SECT_V | N_EXT_V;
		nl.n_value = pl.final_va;
		if (pl.common_size.load(::std::memory_order_relaxed) != 0u && common_idx_in_data != 0xFFFFFFFFu)
		{
			nl.n_sect = data_secs[common_idx_in_data].out_n_sect;
		}
		else if (pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
		{
			auto const &sy{objects[pl.file_id].symbols[pl.sym_idx]};
			if ((sy.n_type & N_TYPE_MASK_V) == N_ABS_V)
			{
				nl.n_type = N_ABS_V | N_EXT_V;
				nl.n_sect = 0u;
			}
			else if (sy.n_sect > 0u && sy.n_sect < objects[pl.file_id].sections.size())
			{
				nl.n_sect = static_cast<::std::uint8_t>(objects[pl.file_id].sections[sy.n_sect].out_sec_idx);
			}
		}
		out_nlists.push_back(nl);
	}
	for (macho_sym_slot_t const *s : symtab_undefs)
	{
		auto const &pl{s->payload};
		Nlist64 nl{};
		nl.n_strx = add_macho_str(s->name());
		nl.n_type = N_UNDF_V | N_EXT_V;
		nl.n_sect = 0u;
		::std::uint16_t const ord{
			(pl.origin == macho_sym_tier::dylib_import && pl.file_id < dylibs.size())
				? static_cast<::std::uint16_t>(dylibs[pl.file_id].out_ordinal)
				: static_cast<::std::uint16_t>(0xFEu)};
		nl.n_desc = static_cast<::std::uint16_t>(ord << 8u);
		out_nlists.push_back(nl);
	}
	while ((macho_strtab.size() & 7u) != 0u)
	{
		macho_strtab.push_back('\0');
	}

	// Compute `__LINKEDIT` exact file offsets!
	::std::uint64_t const linkedit_fileoff{data_seg_fileoff + data_seg_filesize};
	::std::uint64_t const linkedit_vmaddr{data_seg_vmaddr + data_seg_vmsize};
	::std::uint64_t le_cur{linkedit_fileoff};

	::std::uint32_t const rebase_off{rebase_opcodes.empty() ? 0u : static_cast<::std::uint32_t>(le_cur)};
	le_cur += rebase_opcodes.size();
	::std::uint32_t const bind_off{bind_opcodes.empty() ? 0u : static_cast<::std::uint32_t>(le_cur)};
	le_cur += bind_opcodes.size();
	::std::uint32_t const export_off{export_trie_bytes.empty() ? 0u : static_cast<::std::uint32_t>(le_cur)};
	le_cur += export_trie_bytes.size();

	le_cur = ::fast_ld::core::align_up(le_cur, 8ULL);
	::std::uint32_t const symtab_off{static_cast<::std::uint32_t>(le_cur)};
	le_cur += out_nlists.size() * sizeof(Nlist64);
	::std::uint32_t const strtab_off{static_cast<::std::uint32_t>(le_cur)};
	le_cur += macho_strtab.size();

	auto const [_, out_ident_base]{::fast_ld::core::split_parent_and_filename(cfg.output_path)};
	::std::uint32_t codesig_off{};
	::std::uint32_t codesig_sz{};
	if (cfg.adhoc_codesign)
	{
		le_cur = ::fast_ld::core::align_up(le_cur, 16ULL);
		codesig_off = static_cast<::std::uint32_t>(le_cur);
		codesig_sz = static_cast<::std::uint32_t>(compute_adhoc_codesign_size(le_cur, out_ident_base));
		le_cur += codesig_sz;
	}

	::std::uint64_t const total_macho_bytes{le_cur};
	::std::uint64_t const linkedit_filesize{total_macho_bytes - linkedit_fileoff};
	::std::uint64_t const linkedit_vmsize{::fast_ld::core::align_up(linkedit_filesize == 0u ? 1u : linkedit_filesize, page_sz)};

	// ========================================================================
	// Write Complete Mach-O 64-bit Image, Patch Relocations in Parallel,
	// Compute Deterministic BLAKE3 `LC_UUID` & Parallel SHA-256 `LC_CODE_SIGNATURE`, & Commit!
	// ========================================================================
#if defined(__cpp_exceptions)
	try
#endif
	{
		::fast_ld::core::transactional_output_file out{
			cfg.output_path, static_cast<::std::size_t>(total_macho_bytes), true};
		::std::byte *base{out.data()};
		__builtin_memset(base, 0, static_cast<::std::size_t>(total_macho_bytes));

		// 1. Write `MachHeader64` & Load Commands!
		::std::uint32_t ncmds_written{};
		::std::size_t lc_cur{sizeof(MachHeader64)};

		if (has_pagezero)
		{
			auto *pz{reinterpret_cast<SegmentCommand64 *>(base + lc_cur)};
			pz->cmd = LC_SEGMENT_64_V;
			pz->cmdsize = sizeof(SegmentCommand64);
			write_fixed16(pz->segname, "__PAGEZERO");
			pz->vmaddr = 0ULL;
			pz->vmsize = 0x100000000ULL;
			lc_cur += sizeof(SegmentCommand64);
			++ncmds_written;
		}

		// `__TEXT` Segment + Sections
		{
			::std::uint32_t const csz{static_cast<::std::uint32_t>(
				sizeof(SegmentCommand64) + text_secs.size() * sizeof(Section64))};
			auto *ts{reinterpret_cast<SegmentCommand64 *>(base + lc_cur)};
			ts->cmd = LC_SEGMENT_64_V;
			ts->cmdsize = csz;
			write_fixed16(ts->segname, "__TEXT");
			ts->vmaddr = text_base_va;
			ts->vmsize = text_seg_vmsize;
			ts->fileoff = 0ULL;
			ts->filesize = text_seg_filesize;
			ts->maxprot = 5u; // R | X
			ts->initprot = 5u;
			ts->nsects = static_cast<::std::uint32_t>(text_secs.size());
			auto *sec_arr{reinterpret_cast<Section64 *>(base + lc_cur + sizeof(SegmentCommand64))};
			for (::std::size_t i{}; i != text_secs.size(); ++i)
			{
				write_fixed16(sec_arr[i].sectname, text_secs[i].sectname);
				write_fixed16(sec_arr[i].segname, "__TEXT");
				sec_arr[i].addr = text_secs[i].va;
				sec_arr[i].size = text_secs[i].size;
				sec_arr[i].offset = text_secs[i].file_off;
				sec_arr[i].align = text_secs[i].align_p2;
				sec_arr[i].flags = text_secs[i].flags;
			}
			lc_cur += csz;
			++ncmds_written;
		}

		// `__DATA` Segment + Sections
		if (has_data_seg)
		{
			::std::uint32_t const csz{static_cast<::std::uint32_t>(
				sizeof(SegmentCommand64) + data_secs.size() * sizeof(Section64))};
			auto *ds{reinterpret_cast<SegmentCommand64 *>(base + lc_cur)};
			ds->cmd = LC_SEGMENT_64_V;
			ds->cmdsize = csz;
			write_fixed16(ds->segname, "__DATA");
			ds->vmaddr = data_seg_vmaddr;
			ds->vmsize = data_seg_vmsize;
			ds->fileoff = data_seg_fileoff;
			ds->filesize = data_seg_filesize;
			ds->maxprot = 3u; // R | W
			ds->initprot = 3u;
			ds->nsects = static_cast<::std::uint32_t>(data_secs.size());
			auto *sec_arr{reinterpret_cast<Section64 *>(base + lc_cur + sizeof(SegmentCommand64))};
			for (::std::size_t i{}; i != data_secs.size(); ++i)
			{
				write_fixed16(sec_arr[i].sectname, data_secs[i].sectname);
				write_fixed16(sec_arr[i].segname, "__DATA");
				sec_arr[i].addr = data_secs[i].va;
				sec_arr[i].size = data_secs[i].size;
				sec_arr[i].offset = data_secs[i].file_off;
				sec_arr[i].align = data_secs[i].align_p2;
				sec_arr[i].flags = data_secs[i].flags;
			}
			lc_cur += csz;
			++ncmds_written;
		}

		// `__LINKEDIT` Segment
		{
			auto *le{reinterpret_cast<SegmentCommand64 *>(base + lc_cur)};
			le->cmd = LC_SEGMENT_64_V;
			le->cmdsize = sizeof(SegmentCommand64);
			write_fixed16(le->segname, "__LINKEDIT");
			le->vmaddr = linkedit_vmaddr;
			le->vmsize = linkedit_vmsize;
			le->fileoff = linkedit_fileoff;
			le->filesize = linkedit_filesize;
			le->maxprot = 1u; // VM_PROT_READ
			le->initprot = 1u;
			lc_cur += sizeof(SegmentCommand64);
			++ncmds_written;
		}

		// `LC_DYLD_INFO_ONLY`
		{
			auto *di{reinterpret_cast<DyldInfoCommand *>(base + lc_cur)};
			di->cmd = LC_DYLD_INFO_ONLY_V;
			di->cmdsize = sizeof(DyldInfoCommand);
			di->rebase_off = rebase_off;
			di->rebase_size = static_cast<::std::uint32_t>(rebase_opcodes.size());
			di->bind_off = bind_off;
			di->bind_size = static_cast<::std::uint32_t>(bind_opcodes.size());
			di->export_off = export_off;
			di->export_size = static_cast<::std::uint32_t>(export_trie_bytes.size());
			lc_cur += sizeof(DyldInfoCommand);
			++ncmds_written;
		}

		// `LC_SYMTAB` & `LC_DYSYMTAB`
		{
			auto *st{reinterpret_cast<SymtabCommand *>(base + lc_cur)};
			st->cmd = LC_SYMTAB_V;
			st->cmdsize = sizeof(SymtabCommand);
			st->symoff = symtab_off;
			st->nsyms = static_cast<::std::uint32_t>(out_nlists.size());
			st->stroff = strtab_off;
			st->strsize = static_cast<::std::uint32_t>(macho_strtab.size());
			lc_cur += sizeof(SymtabCommand);
			++ncmds_written;

			auto *dst{reinterpret_cast<DysymtabCommand *>(base + lc_cur)};
			dst->cmd = LC_DYSYMTAB_V;
			dst->cmdsize = sizeof(DysymtabCommand);
			dst->ilocalsym = 0u;
			dst->nlocalsym = 0u;
			dst->iextdefsym = 0u;
			dst->nextdefsym = static_cast<::std::uint32_t>(symtab_extdefs.size());
			dst->iundefsym = static_cast<::std::uint32_t>(symtab_extdefs.size());
			dst->nundefsym = static_cast<::std::uint32_t>(symtab_undefs.size());
			lc_cur += sizeof(DysymtabCommand);
			++ncmds_written;
		}

		if (cfg.output_kind == macho_output_kind::mh_execute)
		{
			// `LC_LOAD_DYLINKER` `"/usr/lib/dyld"`
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 0u, LC_LOAD_DYLINKER_V);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 4u, 32u);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 8u, 12u);
			__builtin_memcpy(base + lc_cur + 12u, "/usr/lib/dyld\0", 14u);
			lc_cur += 32u;
			++ncmds_written;

			// `LC_MAIN`
			auto *mc{reinterpret_cast<EntryPointCommand *>(base + lc_cur)};
			mc->cmd = LC_MAIN_V;
			mc->cmdsize = sizeof(EntryPointCommand);
			mc->entryoff = entry_off_in_file;
			mc->stacksize = cfg.stack_size;
			lc_cur += sizeof(EntryPointCommand);
			++ncmds_written;
		}
		else if (cfg.output_kind == macho_output_kind::mh_dylib)
		{
			::std::string_view const id_nm{!cfg.install_name.empty() ? cfg.install_name : out_ident_base};
			::std::uint32_t const csz{static_cast<::std::uint32_t>(::fast_ld::core::align_up(24u + id_nm.size() + 1u, 8u))};
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 0u, LC_ID_DYLIB_V);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 4u, csz);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 8u, 24u);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 12u, 1u);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 16u, 0x00010000u);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 20u, 0x00010000u);
			__builtin_memcpy(base + lc_cur + 24u, id_nm.data(), id_nm.size());
			lc_cur += csz;
			++ncmds_written;
		}

		// `LC_UUID` (offset saved so we stamp BLAKE3 UUID after section patching!)
		::std::size_t const uuid_bytes_off{lc_cur + 8u};
		{
			auto *uc{reinterpret_cast<UuidCommand *>(base + lc_cur)};
			uc->cmd = LC_UUID_V;
			uc->cmdsize = sizeof(UuidCommand);
			lc_cur += sizeof(UuidCommand);
			++ncmds_written;
		}

		// `LC_BUILD_VERSION` (`PLATFORM_MACOS = 1`)
		{
			auto *bv{reinterpret_cast<BuildVersionCommand *>(base + lc_cur)};
			bv->cmd = LC_BUILD_VERSION_V;
			bv->cmdsize = sizeof(BuildVersionCommand);
			bv->platform = 1u;
			bv->minos = cfg.minos_encoded;
			bv->sdk = cfg.sdk_encoded;
			bv->ntools = 0u;
			lc_cur += sizeof(BuildVersionCommand);
			++ncmds_written;
		}

		// `LC_LOAD_DYLIB` commands
		for (auto const *dy : needed_dylibs)
		{
			::std::uint32_t const csz{static_cast<::std::uint32_t>(
				::fast_ld::core::align_up(24u + dy->install_name.size() + 1u, 8u))};
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 0u, LC_LOAD_DYLIB_V);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 4u, csz);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 8u, 24u);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 12u, 2u);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 16u, 0x00010000u);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 20u, 0x00010000u);
			__builtin_memcpy(base + lc_cur + 24u, dy->install_name.data(), dy->install_name.size());
			lc_cur += csz;
			++ncmds_written;
		}

		// `LC_RPATH` commands
		for (::std::string_view rp : cfg.rpaths)
		{
			::std::uint32_t const csz{static_cast<::std::uint32_t>(::fast_ld::core::align_up(12u + rp.size() + 1u, 8u))};
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 0u, LC_RPATH_V);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 4u, csz);
			::fast_ld::core::write_le<::std::uint32_t>(base + lc_cur + 8u, 12u);
			__builtin_memcpy(base + lc_cur + 12u, rp.data(), rp.size());
			lc_cur += csz;
			++ncmds_written;
		}

		// `LC_CODE_SIGNATURE`
		if (cfg.adhoc_codesign)
		{
			auto *cs{reinterpret_cast<LinkeditDataCommand *>(base + lc_cur)};
			cs->cmd = LC_CODE_SIGNATURE_V;
			cs->cmdsize = sizeof(LinkeditDataCommand);
			cs->dataoff = codesig_off;
			cs->datasize = codesig_sz;
			lc_cur += sizeof(LinkeditDataCommand);
			++ncmds_written;
		}

		// Finalize `MachHeader64`!
		{
			auto *mh{reinterpret_cast<MachHeader64 *>(base)};
			mh->magic = MH_MAGIC_64_V;
			mh->cputype = (cfg.arch == macho_arch_kind::arm64) ? CPU_TYPE_ARM64_V : CPU_TYPE_X86_64_V;
			mh->cpusubtype = (cfg.arch == macho_arch_kind::arm64) ? CPU_SUBTYPE_ARM64_ALL_V : CPU_SUBTYPE_X86_64_ALL_V;
			mh->filetype = static_cast<::std::uint32_t>(cfg.output_kind);
			mh->ncmds = ncmds_written;
			mh->sizeofcmds = static_cast<::std::uint32_t>(sizeofcmds);
			::std::uint32_t mflags{MH_DYLDLINK_V | MH_TWOLEVEL_V};
			if (!cfg.allow_undefined_dynamic_lookup)
			{
				mflags |= MH_NOUNDEFS_V;
			}
			if (cfg.output_kind == macho_output_kind::mh_execute)
			{
				mflags |= MH_PIE_V;
			}
			mh->flags = mflags;
		}

		// 2. Write `__TEXT,__stubs` & `__DATA,__got`!
		if (stubs_idx_in_text != 0xFFFFFFFFu)
		{
			::std::byte *sp{base + text_secs[stubs_idx_in_text].file_off};
			for (::std::size_t i{}; i != stub_syms.size(); ++i)
			{
				::std::uint64_t const stub_va{stubs_base_va + i * stub_entry_sz};
				::std::uint64_t const got_slot_va{got_base_va + static_cast<::std::uint64_t>(stub_syms[i]->payload.got_idx) * 8u};
				::std::byte *ep{sp + i * stub_entry_sz};
				if (cfg.arch == macho_arch_kind::x86_64)
				{
					ep[0] = ::std::byte{0xFFu};
					ep[1] = ::std::byte{0x25u};
					::fast_ld::core::write_le<::std::int32_t>(
						ep + 2u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(got_slot_va) - static_cast<::std::int64_t>(stub_va + 6ULL)));
				}
				else
				{
					::std::int64_t const pg{
						static_cast<::std::int64_t>((got_slot_va & ~0xFFFULL) - (stub_va & ~0xFFFULL)) >> 12};
					auto const u{static_cast<::std::uint32_t>(pg)};
					::fast_ld::core::write_le<::std::uint32_t>(
						ep + 0u, 0x90000010u | ((u & 3u) << 29u) | (((u >> 2u) & 0x7FFFFu) << 5u));
					::fast_ld::core::write_le<::std::uint32_t>(
						ep + 4u, 0xF9400210u | ((static_cast<::std::uint32_t>((got_slot_va & 0xFFFULL) >> 3u)) << 10u));
					::fast_ld::core::write_le<::std::uint32_t>(ep + 8u, 0xD61F0200u);
				}
			}
		}
		if (got_idx_in_data != 0xFFFFFFFFu)
		{
			::std::byte *gp{base + data_secs[got_idx_in_data].file_off};
			for (::std::size_t i{}; i != got_syms.size(); ++i)
			{
				auto const &pl{got_syms[i]->payload};
				if (pl.origin != macho_sym_tier::dylib_import && pl.origin != macho_sym_tier::undefined)
				{
					::fast_ld::core::write_le<::std::uint64_t>(gp + i * 8u, pl.final_va);
				}
			}
		}

		// 2b. Synthesize `__TEXT,__unwind_info` (`UNWIND_SECTION_VERSION = 1`, `UNWIND_SECOND_LEVEL_REGULAR = 2`)!
		if (unwind_idx_in_text != 0xFFFFFFFFu && !cu_raw_records.empty())
		{
			struct resolved_unwind_rec
			{
				::std::uint32_t func_off{};
				::std::uint32_t range_len{};
				::std::uint32_t encoding{};
				::std::uint32_t lsda_off{};
			};
			fld_vec<resolved_unwind_rec> u_recs{};
			u_recs.reserve(cu_raw_records.size());

			for (auto const &cr : cu_raw_records)
			{
				auto const &obj{objects[cr.file_id]};
				auto const &sc{obj.sections[cr.cu_sec_idx]};
				::std::byte const *rp{sc.data + cr.rec_off};

				auto resolve_cu_ptr = [&](::std::int32_t rel_idx, ::std::uint32_t fld_off, bool prefer_local_sec) noexcept -> ::std::uint64_t {
					::std::uint64_t const in_v{::fast_ld::core::read_le<::std::uint64_t>(rp + fld_off)};
					if (rel_idx < 0)
					{
						return in_v;
					}
					auto const &rel{sc.relocs[static_cast<::std::size_t>(rel_idx)]};
					if (rel.is_extern())
					{
						::std::uint32_t const snum{rel.symnum()};
						if (snum < obj.symbols.size())
						{
							auto const &sy{obj.symbols[snum]};
							if (!prefer_local_sec && sy.global_slot != nullptr)
							{
								return static_cast<macho_sym_slot_t const *>(sy.global_slot)->payload.final_va + in_v;
							}
							if (sy.n_sect > 0u && sy.n_sect < obj.sections.size())
							{
								auto const &tsc{obj.sections[sy.n_sect]};
								return tsc.out_va + (sy.n_value - tsc.in_addr) + in_v;
							}
							if (sy.global_slot != nullptr)
							{
								return static_cast<macho_sym_slot_t const *>(sy.global_slot)->payload.final_va + in_v;
							}
						}
						return 0ULL;
					}
					::std::uint32_t const tsec{rel.symnum()};
					if (tsec > 0u && tsec < obj.sections.size())
					{
						auto const &tsc{obj.sections[tsec]};
						return tsc.out_va + (in_v - tsc.in_addr);
					}
					return 0ULL;
				};

				::std::uint64_t const f_va{resolve_cu_ptr(cr.func_rel_idx, 0u, true)};
				if (f_va < text_base_va)
				{
					continue;
				}
				::std::uint64_t const l_va{cr.has_lsda ? resolve_cu_ptr(cr.lsda_rel_idx, 24u, false) : 0ULL};
				bool const actual_lsda{l_va > text_base_va};

				::std::uint32_t enc{cr.encoding & ~0x70000000u};
				if (cr.pers_index_1based != 0u)
				{
					enc |= (static_cast<::std::uint32_t>(cr.pers_index_1based & 3u) << 28u);
				}
				if (actual_lsda)
				{
					enc |= 0x40000000u; // UNWIND_HAS_LSDA
				}

				resolved_unwind_rec ur{};
				ur.func_off = static_cast<::std::uint32_t>(f_va - text_base_va);
				ur.range_len = cr.range_len;
				ur.encoding = enc;
				ur.lsda_off = actual_lsda ? static_cast<::std::uint32_t>(l_va - text_base_va) : 0u;
				u_recs.push_back(ur);
			}

			if (!u_recs.empty())
			{
				::fast_io::operations::parallel_qsort(pool, u_recs.begin(), u_recs.end(), [](auto const &a, auto const &b) noexcept {
					return a.func_off < b.func_off;
				});
				::std::size_t uw{1u};
				for (::std::size_t ui{1u}; ui < u_recs.size(); ++ui)
				{
					if (u_recs[ui].func_off != u_recs[uw - 1u].func_off)
					{
						u_recs[uw++] = u_recs[ui];
					}
				}
				u_recs.resize(uw);

				::std::size_t const n_u{u_recs.size()};
				::std::size_t const n_pages{(n_u + 510u) / 511u};
				fld_vec<::std::pair<::std::uint32_t, ::std::uint32_t>> lsda_entries{};
				fld_vec<::std::uint32_t> page_first_lsda_idx(n_pages + 1u, 0u);
				for (::std::size_t pi{}; pi != n_pages; ++pi)
				{
					page_first_lsda_idx[pi] = static_cast<::std::uint32_t>(lsda_entries.size());
					::std::size_t const pb{pi * 511u};
					::std::size_t const pe{(pb + 511u < n_u) ? (pb + 511u) : n_u};
					for (::std::size_t ei{pb}; ei != pe; ++ei)
					{
						if (u_recs[ei].lsda_off != 0u)
						{
							lsda_entries.push_back({u_recs[ei].func_off, u_recs[ei].lsda_off});
						}
					}
				}
				page_first_lsda_idx[n_pages] = static_cast<::std::uint32_t>(lsda_entries.size());

				::std::byte *up{base + text_secs[unwind_idx_in_text].file_off};
				::std::uint32_t const pers_off{28u};
				::std::uint32_t const pers_cnt{static_cast<::std::uint32_t>(cu_personalities.size())};
				::std::uint32_t const idx_off{pers_off + pers_cnt * 4u};
				::std::uint32_t const idx_cnt{static_cast<::std::uint32_t>(n_pages + 1u)};
				::std::uint32_t const lsda_off_base{idx_off + idx_cnt * 12u};
				::std::uint32_t const pages_off_base{static_cast<::std::uint32_t>(
					::fast_ld::core::align_up(lsda_off_base + lsda_entries.size() * 8u, 4u))};

				// `unwind_info_section_header` (28 bytes):
				::fast_ld::core::write_le<::std::uint32_t>(up + 0u, 1u); // UNWIND_SECTION_VERSION = 1
				::fast_ld::core::write_le<::std::uint32_t>(up + 4u, 28u);
				::fast_ld::core::write_le<::std::uint32_t>(up + 8u, 0u);
				::fast_ld::core::write_le<::std::uint32_t>(up + 12u, pers_off);
				::fast_ld::core::write_le<::std::uint32_t>(up + 16u, pers_cnt);
				::fast_ld::core::write_le<::std::uint32_t>(up + 20u, idx_off);
				::fast_ld::core::write_le<::std::uint32_t>(up + 24u, idx_cnt);

				// Personality GOT pointer image-relative offsets:
				for (::std::uint32_t pi{}; pi != pers_cnt; ++pi)
				{
					::std::uint64_t const gslot_va{
						got_base_va + static_cast<::std::uint64_t>(cu_personalities[pi]->payload.got_idx) * 8u};
					::fast_ld::core::write_le<::std::uint32_t>(
						up + pers_off + pi * 4u, static_cast<::std::uint32_t>(gslot_va - text_base_va));
				}

				// Top-level `unwind_info_section_header_index_entry` array + sentinel:
				for (::std::size_t pi{}; pi != n_pages; ++pi)
				{
					::std::byte *ip{up + idx_off + pi * 12u};
					::fast_ld::core::write_le<::std::uint32_t>(ip + 0u, u_recs[pi * 511u].func_off);
					::fast_ld::core::write_le<::std::uint32_t>(ip + 4u, pages_off_base + static_cast<::std::uint32_t>(pi * 4096u));
					::fast_ld::core::write_le<::std::uint32_t>(ip + 8u, lsda_off_base + page_first_lsda_idx[pi] * 8u);
				}
				{
					auto const &last_u{u_recs.back()};
					::std::byte *sip{up + idx_off + n_pages * 12u};
					::fast_ld::core::write_le<::std::uint32_t>(sip + 0u, last_u.func_off + last_u.range_len + 1u);
					::fast_ld::core::write_le<::std::uint32_t>(sip + 4u, 0u);
					::fast_ld::core::write_le<::std::uint32_t>(sip + 8u, lsda_off_base + page_first_lsda_idx[n_pages] * 8u);
				}

				// LSDA index entries:
				for (::std::size_t li{}; li != lsda_entries.size(); ++li)
				{
					::std::byte *lp{up + lsda_off_base + li * 8u};
					::fast_ld::core::write_le<::std::uint32_t>(lp + 0u, lsda_entries[li].first);
					::fast_ld::core::write_le<::std::uint32_t>(lp + 4u, lsda_entries[li].second);
				}

				// Second-level `UNWIND_SECOND_LEVEL_REGULAR` (`kind = 2`) pages:
				for (::std::size_t pi{}; pi != n_pages; ++pi)
				{
					::std::size_t const pb{pi * 511u};
					::std::size_t const pe{(pb + 511u < n_u) ? (pb + 511u) : n_u};
					::std::uint16_t const cnt{static_cast<::std::uint16_t>(pe - pb)};
					::std::byte *pp{up + pages_off_base + pi * 4096u};
					::fast_ld::core::write_le<::std::uint32_t>(pp + 0u, 2u); // UNWIND_SECOND_LEVEL_REGULAR
					::fast_ld::core::write_le<::std::uint16_t>(pp + 4u, 8u); // entryPageOffset = 8
					::fast_ld::core::write_le<::std::uint16_t>(pp + 6u, cnt);
					for (::std::uint16_t k{}; k != cnt; ++k)
					{
						::std::byte *ep{pp + 8u + static_cast<::std::size_t>(k) * 8u};
						::fast_ld::core::write_le<::std::uint32_t>(ep + 0u, u_recs[pb + k].func_off);
						::fast_ld::core::write_le<::std::uint32_t>(ep + 4u, u_recs[pb + k].encoding);
					}
				}
			}
		}

		// 3. Scatter-Copy All Live Input Sections & Patch Mach-O Relocations in Parallel!
		fld_vec<::std::pair<macho_sec_chunk *, ::std::uint32_t>> work_chunks{};
		for (auto const &os : text_secs)
		{
			if (!os.is_synth)
			{
				for (macho_sec_chunk *sc : os.chunks)
				{
					work_chunks.push_back({sc, os.file_off + static_cast<::std::uint32_t>(sc->out_va - os.va)});
				}
			}
		}
		for (auto const &os : data_secs)
		{
			if (!os.is_synth && !os.is_zerofill)
			{
				for (macho_sec_chunk *sc : os.chunks)
				{
					work_chunks.push_back({sc, os.file_off + static_cast<::std::uint32_t>(sc->out_va - os.va)});
				}
			}
		}

		pool.parallel_for_index(work_chunks.size(), [&](::std::size_t wi, ::std::size_t) noexcept {
			auto const [sc, out_foff]{work_chunks[wi]};
			::std::byte *dst{base + out_foff};
			if (sc->data != nullptr && sc->size != 0u)
			{
				__builtin_memcpy(dst, sc->data, static_cast<::std::size_t>(sc->size));
			}
			if (sc->relocs.empty())
			{
				return;
			}
			auto const &obj{objects[sc->file_id]};
			macho_sym_lut_entry const *lut_p{obj.sym_lut.data()};
			::std::size_t const lut_n{obj.sym_lut.size()};
			MachoRelocInfo const *rels{sc->relocs.data()};
			::std::size_t const nrels{sc->relocs.size()};

			::std::int64_t pending_arm64_addend{};
			::std::uint64_t pending_subtractor_va{};
			bool has_subtractor{};

			for (::std::size_t ri{}; ri < nrels; ++ri)
			{
#if (defined(__GNUC__) || defined(__clang__)) && (FAST_LD_SIMD_WIDTH_BITS >= 128)
				// Multi-ISA SIMD & Fused-Pair fast-path (`AVX-512` / `AVX10` / `AVX2` / `SSE4.2` / `SSE2` / `NEON` / `LASX` / `Wasm128`)
				// for Mach-O `arm64` `BRANCH26` (4-wide / 2-wide) + fused `(PAGEOFF12, PAGE21)` & `(GOT_LOAD_PAGEOFF12, GOT_LOAD_PAGE21)`!
				if (!has_subtractor && pending_arm64_addend == 0 && ri + 2u <= nrels)
				{
					if (cfg.arch == macho_arch_kind::arm64 && ri + 4u <= nrels)
					{
						MachoRelocInfo const &q0{rels[ri]};
						MachoRelocInfo const &q1{rels[ri + 1u]};
						MachoRelocInfo const &q2{rels[ri + 2u]};
						MachoRelocInfo const &q3{rels[ri + 3u]};
						if (q0.is_extern() && q1.is_extern() && q2.is_extern() && q3.is_extern() &&
							q0.type() == 2u && q1.type() == 2u && q2.type() == 2u && q3.type() == 2u)
						{
							::std::uint32_t const s0{q0.symnum()}, s1{q1.symnum()}, s2{q2.symnum()}, s3{q3.symnum()};
							::std::uint32_t const o0{static_cast<::std::uint32_t>(q0.r_address)};
							::std::uint32_t const o1{static_cast<::std::uint32_t>(q1.r_address)};
							::std::uint32_t const o2{static_cast<::std::uint32_t>(q2.r_address)};
							::std::uint32_t const o3{static_cast<::std::uint32_t>(q3.r_address)};
							if (s0 < lut_n && s1 < lut_n && s2 < lut_n && s3 < lut_n &&
								static_cast<::std::uint64_t>(o0) + 4ULL <= sc->size &&
								static_cast<::std::uint64_t>(o1) + 4ULL <= sc->size &&
								static_cast<::std::uint64_t>(o2) + 4ULL <= sc->size &&
								static_cast<::std::uint64_t>(o3) + 4ULL <= sc->size &&
								o0 != o1 && o1 != o2 && o2 != o3 && o0 != o2 && o0 != o3 && o1 != o3)
							{
								using ::fast_ld::core::simd_reloc::v2i64;
								using ::fast_ld::core::simd_reloc::v2u32;
								using ::fast_ld::core::simd_reloc::v2u64;
								using ::fast_ld::core::simd_reloc::v4u32;
								v2i64 const vs0{static_cast<::std::int64_t>(lut_p[s0].final_va), static_cast<::std::int64_t>(lut_p[s1].final_va)};
								v2i64 const vs1{static_cast<::std::int64_t>(lut_p[s2].final_va), static_cast<::std::int64_t>(lut_p[s3].final_va)};
								v2i64 const vp0{static_cast<::std::int64_t>(sc->out_va + o0), static_cast<::std::int64_t>(sc->out_va + o1)};
								v2i64 const vp1{static_cast<::std::int64_t>(sc->out_va + o2), static_cast<::std::int64_t>(sc->out_va + o3)};
								v2i64 const vd0{(vs0 - vp0) >> 2};
								v2i64 const vd1{(vs1 - vp1) >> 2};
								v4u32 const vn{__builtin_shufflevector(
												   __builtin_convertvector(reinterpret_cast<v2u64>(vd0), v2u32),
												   __builtin_convertvector(reinterpret_cast<v2u64>(vd1), v2u32),
												   0, 1, 2, 3) &
											   0x03FFFFFFu};
								v4u32 const vorig{::fast_ld::core::read_le<::std::uint32_t>(dst + o0),
												  ::fast_ld::core::read_le<::std::uint32_t>(dst + o1),
												  ::fast_ld::core::read_le<::std::uint32_t>(dst + o2),
												  ::fast_ld::core::read_le<::std::uint32_t>(dst + o3)};
								v4u32 const vpatched{(vorig & 0xFC000000u) | vn};
								alignas(16)::std::uint32_t out4[4];
								__builtin_memcpy(out4, __builtin_addressof(vpatched), 16u);
								::fast_ld::core::write_le<::std::uint32_t>(dst + o0, out4[0]);
								::fast_ld::core::write_le<::std::uint32_t>(dst + o1, out4[1]);
								::fast_ld::core::write_le<::std::uint32_t>(dst + o2, out4[2]);
								::fast_ld::core::write_le<::std::uint32_t>(dst + o3, out4[3]);
								ri += 3u;
								continue;
							}
						}
					}

					MachoRelocInfo const &r0{rels[ri]};
					MachoRelocInfo const &r1{rels[ri + 1u]};
					if (r0.is_extern() && r1.is_extern())
					{
						::std::uint32_t const s0{r0.symnum()};
						::std::uint32_t const s1{r1.symnum()};
						::std::uint32_t const o0{static_cast<::std::uint32_t>(r0.r_address)};
						::std::uint32_t const o1{static_cast<::std::uint32_t>(r1.r_address)};
						unsigned const t0{r0.type()};
						unsigned const t1{r1.type()};
						if (s0 < lut_n && s1 < lut_n && o0 != o1 &&
							static_cast<::std::uint64_t>(o0) + 4ULL <= sc->size &&
							static_cast<::std::uint64_t>(o1) + 4ULL <= sc->size)
						{
							// Mach-O `arm64` emits `(PAGEOFF12, PAGE21)` (4, 3) or `(GOT_LOAD_PAGEOFF12, GOT_LOAD_PAGE21)` (6, 5)
							// in descending `r_address` order (`o0 == o1 + 4`) for ~80% of symbol accesses!
							if (cfg.arch == macho_arch_kind::arm64 && s0 == s1 &&
								((t0 == 4u && t1 == 3u && o1 + 4u == o0) || (t0 == 3u && t1 == 4u && o0 + 4u == o1)))
							{
								::std::uint32_t const base_o{(t1 == 3u) ? o1 : o0};
								::std::uint64_t const tgt{lut_p[s0].final_va};
								::std::uint64_t const pair64{::fast_ld::core::read_le<::std::uint64_t>(dst + base_o)};
								::std::uint32_t const lo32{::fast_ld::core::simd_reloc::patch_arm64_adrp_word(
									static_cast<::std::uint32_t>(pair64),
									static_cast<::std::int64_t>(tgt),
									static_cast<::std::int64_t>(sc->out_va + base_o))};
								auto hi32{static_cast<::std::uint32_t>(pair64 >> 32u)};
								unsigned const scale{((hi32 & 0x3B000000u) == 0x39000000u) ? ((hi32 >> 30u) & 3u) : 0u};
								hi32 = (hi32 & ~(0xFFFu << 10u)) | ((static_cast<::std::uint32_t>((tgt & 0xFFFULL) >> scale) & 0xFFFu) << 10u);
								::fast_ld::core::write_le<::std::uint64_t>(
									dst + base_o, static_cast<::std::uint64_t>(lo32) | (static_cast<::std::uint64_t>(hi32) << 32u));
								ri += 1u;
								continue;
							}
							if (cfg.arch == macho_arch_kind::arm64 && s0 == s1 &&
								((t0 == 6u && t1 == 5u && o1 + 4u == o0) || (t0 == 5u && t1 == 6u && o0 + 4u == o1)))
							{
								::std::uint32_t const base_o{(t1 == 5u) ? o1 : o0};
								auto const &le{lut_p[s0]};
								::std::uint64_t const gslot{le.got_and_local & ~1ULL};
								bool const is_loc{(le.got_and_local & 1ULL) != 0ULL};
								::std::uint64_t const pair64{::fast_ld::core::read_le<::std::uint64_t>(dst + base_o)};
								auto const raw_lo{static_cast<::std::uint32_t>(pair64)};
								auto const raw_hi{static_cast<::std::uint32_t>(pair64 >> 32u)};
								::std::int64_t const P0{static_cast<::std::int64_t>(sc->out_va + base_o)};
								::std::uint32_t const rd{raw_lo & 0x1Fu};
								if (is_loc && rd < 31u && ((raw_hi & 0xFFC00000u) == 0xF9400000u) &&
									((raw_hi >> 5u) & 0x1Fu) == rd && (raw_hi & 0x1Fu) == rd)
								{
									::std::int64_t const sym_va{static_cast<::std::int64_t>(le.final_va)};
									::std::int64_t const pg{((sym_va & ~0xFFFLL) - (P0 & ~0xFFFLL)) >> 12};
									if (::fast_ld::core::check_signed_range<21u>(pg)) [[likely]]
									{
										auto const imm{static_cast<::std::uint32_t>(pg)};
										::std::uint32_t const lo32{(raw_lo & 0x9F00001Fu) | ((imm & 3u) << 29u) | (((imm >> 2u) & 0x7FFFFu) << 5u)};
										::std::uint32_t const hi32{
											0x91000000u | ((static_cast<::std::uint32_t>(sym_va) & 0xFFFu) << 10u) | (rd << 5u) | rd};
										::fast_ld::core::write_le<::std::uint64_t>(
											dst + base_o, static_cast<::std::uint64_t>(lo32) | (static_cast<::std::uint64_t>(hi32) << 32u));
										ri += 1u;
										continue;
									}
								}
								::std::uint32_t const lo32{::fast_ld::core::simd_reloc::patch_arm64_adrp_word(
									raw_lo, static_cast<::std::int64_t>(gslot), P0)};
								::std::uint32_t const hi32{
									(raw_hi & ~(0xFFFu << 10u)) | ((static_cast<::std::uint32_t>((gslot & 0xFFFULL) >> 3u) & 0xFFFu) << 10u)};
								::fast_ld::core::write_le<::std::uint64_t>(
									dst + base_o, static_cast<::std::uint64_t>(lo32) | (static_cast<::std::uint64_t>(hi32) << 32u));
								ri += 1u;
								continue;
							}
							if (cfg.arch == macho_arch_kind::x86_64 &&
								(t0 == 1u || t0 == 2u) && (t1 == 1u || t1 == 2u))
							{
								using ::fast_ld::core::simd_reloc::v2i32;
								using ::fast_ld::core::simd_reloc::v2i64;
								v2i64 const v_s{static_cast<::std::int64_t>(lut_p[s0].final_va), static_cast<::std::int64_t>(lut_p[s1].final_va)};
								v2i64 const v_add{::fast_ld::core::read_le<::std::int32_t>(dst + o0), ::fast_ld::core::read_le<::std::int32_t>(dst + o1)};
								v2i64 const v_p{static_cast<::std::int64_t>(sc->out_va + o0 + 4ULL), static_cast<::std::int64_t>(sc->out_va + o1 + 4ULL)};
								v2i32 const v_res{__builtin_convertvector((v_s + v_add) - v_p, v2i32)};
								alignas(8)::std::int32_t out32[2];
								__builtin_memcpy(out32, __builtin_addressof(v_res), 8u);
								::fast_ld::core::write_le<::std::int32_t>(dst + o0, out32[0]);
								::fast_ld::core::write_le<::std::int32_t>(dst + o1, out32[1]);
								ri += 1u;
								continue;
							}
							if (cfg.arch == macho_arch_kind::arm64 && t0 == 2u && t1 == 2u)
							{
								using ::fast_ld::core::simd_reloc::v2i64;
								using ::fast_ld::core::simd_reloc::v2u32;
								using ::fast_ld::core::simd_reloc::v2u64;
								v2i64 const v_s{static_cast<::std::int64_t>(lut_p[s0].final_va), static_cast<::std::int64_t>(lut_p[s1].final_va)};
								v2i64 const v_p{static_cast<::std::int64_t>(sc->out_va + o0), static_cast<::std::int64_t>(sc->out_va + o1)};
								v2i64 const v_imm26{(v_s - v_p) >> 2};
								v2u32 const v_n{__builtin_convertvector(reinterpret_cast<v2u64>(v_imm26), v2u32) & 0x03FFFFFFu};
								v2u32 const v_orig{::fast_ld::core::read_le<::std::uint32_t>(dst + o0), ::fast_ld::core::read_le<::std::uint32_t>(dst + o1)};
								v2u32 const v_patched{(v_orig & 0xFC000000u) | v_n};
								alignas(8)::std::uint32_t out32[2];
								__builtin_memcpy(out32, __builtin_addressof(v_patched), 8u);
								::fast_ld::core::write_le<::std::uint32_t>(dst + o0, out32[0]);
								::fast_ld::core::write_le<::std::uint32_t>(dst + o1, out32[1]);
								ri += 1u;
								continue;
							}
						}
					}
				}
#endif
				auto const &rel{rels[ri]};
				unsigned const rtype{rel.type()};
				if (cfg.arch == macho_arch_kind::arm64 && rtype == 10u /* ARM64_RELOC_ADDEND */)
				{
					::std::uint32_t const raw24{rel.symnum()};
					pending_arm64_addend = (raw24 & 0x800000u) != 0u
											   ? static_cast<::std::int64_t>(static_cast<::std::int32_t>(raw24 | 0xFF000000u))
											   : static_cast<::std::int64_t>(raw24);
					continue;
				}

				::std::uint32_t const roff{static_cast<::std::uint32_t>(rel.r_address)};
				if (roff >= sc->size)
				{
					pending_arm64_addend = 0;
					has_subtractor = false;
					continue;
				}
				::std::byte *loc{dst + roff};
				::std::uint64_t const out_P{sc->out_va + roff};
				::std::uint64_t const in_P{sc->in_addr + roff};

				::std::uint64_t S{};
				::std::uint64_t got_slot_va{};
				bool sym_is_local{};

				if (rel.is_extern())
				{
					::std::uint32_t const snum{rel.symnum()};
					if (snum < lut_n) [[likely]]
					{
						auto const &le{lut_p[snum]};
						S = le.final_va;
						got_slot_va = le.got_and_local & ~1ULL;
						sym_is_local = (le.got_and_local & 1ULL) != 0ULL;
					}
				}
				else
				{
					// Section-based `!r_extern` Mach-O relocation (`r_symbolnum` is 1-based target section index!)
					sym_is_local = true;
					::std::uint32_t const tsec_idx{rel.symnum()};
					if (tsec_idx > 0u && tsec_idx < obj.sections.size())
					{
						auto const &tsc{obj.sections[tsec_idx]};
						if (cfg.arch == macho_arch_kind::x86_64)
						{
							if (rel.pcrel())
							{
								::std::int32_t const imp{::fast_ld::core::read_le<::std::int32_t>(loc)};
								::std::uint64_t const target_in_va{
									static_cast<::std::uint64_t>(static_cast<::std::int64_t>(in_P + 4ULL) + imp)};
								S = tsc.out_va + (target_in_va - tsc.in_addr);
								::fast_ld::core::write_le<::std::int32_t>(
									loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(S) - static_cast<::std::int64_t>(out_P + 4ULL)));
								continue;
							}
							else if (rel.length_log2() == 3u)
							{
								::std::uint64_t const target_in_va{::fast_ld::core::read_le<::std::uint64_t>(loc)};
								S = tsc.out_va + (target_in_va - tsc.in_addr);
								::fast_ld::core::write_le<::std::uint64_t>(loc, S);
								continue;
							}
						}
						else
						{
							S = (rtype == 0u || rtype == 1u) ? (tsc.out_va - tsc.in_addr) : tsc.out_va;
						}
					}
				}

				if ((cfg.arch == macho_arch_kind::x86_64 && rtype == 5u) ||
					(cfg.arch == macho_arch_kind::arm64 && rtype == 1u))
				{
					pending_subtractor_va = S;
					has_subtractor = true;
					continue;
				}

				if (cfg.arch == macho_arch_kind::x86_64)
				{
					switch (rtype)
					{
					case 0u: // X86_64_RELOC_UNSIGNED
						if (rel.length_log2() == 3u)
						{
							::std::int64_t v{::fast_ld::core::read_le<::std::int64_t>(loc) + static_cast<::std::int64_t>(S)};
							if (has_subtractor)
							{
								v -= static_cast<::std::int64_t>(pending_subtractor_va);
							}
							::fast_ld::core::write_le<::std::uint64_t>(loc, static_cast<::std::uint64_t>(v));
						}
						else if (rel.length_log2() == 2u)
						{
							::std::int32_t v{::fast_ld::core::read_le<::std::int32_t>(loc) + static_cast<::std::int32_t>(S)};
							if (has_subtractor)
							{
								v -= static_cast<::std::int32_t>(pending_subtractor_va);
							}
							::fast_ld::core::write_le<::std::uint32_t>(loc, static_cast<::std::uint32_t>(v));
						}
						break;
					case 1u: // SIGNED
					case 2u: // BRANCH
					case 6u: // SIGNED_1
					case 7u: // SIGNED_2
					case 8u: // SIGNED_4
					{
						::std::int64_t const add{::fast_ld::core::read_le<::std::int32_t>(loc)};
						::fast_ld::core::write_le<::std::int32_t>(
							loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(S) + add - static_cast<::std::int64_t>(out_P + 4ULL)));
						break;
					}
					case 3u: // GOT_LOAD (`mov foo@GOTPCREL(%rip), %reg` -> relaxable to `lea` when local!)
						if (sym_is_local && roff >= 2u && reinterpret_cast<::std::uint8_t *>(loc)[-2] == 0x8Bu)
						{
							reinterpret_cast<::std::uint8_t *>(loc)[-2] = 0x8Du;
							::std::int64_t const add{::fast_ld::core::read_le<::std::int32_t>(loc)};
							::fast_ld::core::write_le<::std::int32_t>(
								loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(S) + add - static_cast<::std::int64_t>(out_P + 4ULL)));
							break;
						}
						[[fallthrough]];
					case 4u: // GOT
					{
						::std::int64_t const add{::fast_ld::core::read_le<::std::int32_t>(loc)};
						::fast_ld::core::write_le<::std::int32_t>(
							loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(got_slot_va) + add - static_cast<::std::int64_t>(out_P + 4ULL)));
						break;
					}
					default:
						break;
					}
				}
				else // ARM64 Mach-O
				{
					::std::int64_t const A{pending_arm64_addend};
					switch (rtype)
					{
					case 0u: // UNSIGNED
						if (rel.length_log2() == 3u)
						{
							::std::int64_t v{::fast_ld::core::read_le<::std::int64_t>(loc) + static_cast<::std::int64_t>(S) + A};
							if (has_subtractor)
							{
								v -= static_cast<::std::int64_t>(pending_subtractor_va);
							}
							::fast_ld::core::write_le<::std::uint64_t>(loc, static_cast<::std::uint64_t>(v));
						}
						else if (rel.length_log2() == 2u)
						{
							::std::int32_t v{::fast_ld::core::read_le<::std::int32_t>(loc) + static_cast<::std::int32_t>(S + A)};
							if (has_subtractor)
							{
								v -= static_cast<::std::int32_t>(pending_subtractor_va);
							}
							::fast_ld::core::write_le<::std::uint32_t>(loc, static_cast<::std::uint32_t>(v));
						}
						break;
					case 2u: // BRANCH26
					{
						::std::int64_t const d{static_cast<::std::int64_t>(S) + A - static_cast<::std::int64_t>(out_P)};
						::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
						insn = (insn & 0xFC000000u) | (static_cast<::std::uint32_t>(d >> 2) & 0x03FFFFFFu);
						::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
						break;
					}
					case 3u: // PAGE21
					case 5u: // GOT_LOAD_PAGE21
					{
						::std::uint64_t const tgt{
							(rtype == 5u) ? got_slot_va : static_cast<::std::uint64_t>(static_cast<::std::int64_t>(S) + A)};
						::std::int64_t const pg{
							static_cast<::std::int64_t>((tgt & ~0xFFFULL) - (out_P & ~0xFFFULL)) >> 12};
						auto const u{static_cast<::std::uint32_t>(pg)};
						::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
						insn &= ~((3u << 29u) | (0x7FFFFu << 5u));
						insn |= ((u & 3u) << 29u) | (((u >> 2u) & 0x7FFFFu) << 5u);
						::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
						break;
					}
					case 4u: // PAGEOFF12
					case 6u: // GOT_LOAD_PAGEOFF12
					{
						::std::uint64_t const tgt{
							(rtype == 6u) ? got_slot_va : static_cast<::std::uint64_t>(static_cast<::std::int64_t>(S) + A)};
						::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
						// Check if `ldr/str` (bit 28..25 has load/store encoding `(insn & 0x3B000000) == 0x39000000`), else `add` (scale=0):
						unsigned const scale{((insn & 0x3B000000u) == 0x39000000u) ? ((insn >> 30u) & 3u) : 0u};
						insn = (insn & ~(0xFFFu << 10u)) | ((static_cast<::std::uint32_t>((tgt & 0xFFFULL) >> scale) & 0xFFFu) << 10u);
						::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
						break;
					}
					case 7u: // POINTER_TO_GOT
						::fast_ld::core::write_le<::std::int32_t>(
							loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(got_slot_va) - static_cast<::std::int64_t>(out_P)));
						break;
					default:
						break;
					}
				}
				pending_arm64_addend = 0;
				has_subtractor = false;
			}
		});

		// 4. Write `__LINKEDIT` blobs (`rebase`, `bind`, `export_trie`, `symtab`, `strtab`)!
		if (!rebase_opcodes.empty())
		{
			__builtin_memcpy(base + rebase_off, rebase_opcodes.data(), rebase_opcodes.size());
		}
		if (!bind_opcodes.empty())
		{
			__builtin_memcpy(base + bind_off, bind_opcodes.data(), bind_opcodes.size());
		}
		if (!export_trie_bytes.empty())
		{
			__builtin_memcpy(base + export_off, export_trie_bytes.data(), export_trie_bytes.size());
		}
		if (!out_nlists.empty())
		{
			__builtin_memcpy(base + symtab_off, out_nlists.data(), out_nlists.size() * sizeof(Nlist64));
		}
		__builtin_memcpy(base + strtab_off, macho_strtab.data(), macho_strtab.size());

		// 5. Stamp Deterministic Parallel BLAKE3 `LC_UUID` BEFORE computing `LC_CODE_SIGNATURE`!
		::fast_ld::core::compute_build_id_parallel(
			pool,
			base,
			cfg.adhoc_codesign ? static_cast<::std::size_t>(codesig_off) : static_cast<::std::size_t>(total_macho_bytes),
			::fast_ld::core::build_id_kind::uuid,
			base + uuid_bytes_off);

		// 6. Compute Parallel Multi-Core SHA-256 Ad-Hoc `LC_CODE_SIGNATURE`!
		if (cfg.adhoc_codesign && codesig_sz != 0u)
		{
			write_adhoc_codesign_parallel(
				pool,
				base,
				codesig_off,
				codesig_sz,
				out_ident_base,
				0ULL,
				text_seg_filesize,
				cfg.output_kind == macho_output_kind::mh_execute);
		}

		out.commit(true);
		::fast_ld::core::maybe_cli_fast_exit_ok();
		return errc::ok;
	}
#if defined(__cpp_exceptions)
	catch (::fast_io::error)
	{
		diag.code = errc::io_failure;
		diag.message = ::fast_io::concat_fast_io("ld64.fld: failed to write Mach-O binary ", cfg.output_path);
		return diag.code;
	}
#endif
}

} // namespace fast_ld::macho
