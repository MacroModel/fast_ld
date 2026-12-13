#include <fast_ld/coff/coff_linker.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

#include <fast_ld/core/arena_pool.h>
#include <fast_ld/core/concurrent_symtab.h>
#include <fast_ld/core/endian_simd.h>
#include <fast_ld/core/hash_buildid.h>
#include <fast_ld/core/leb128_zstd_zlib.h>
#include <fast_ld/core/output_engine.h>
#include <fast_ld/core/simd_reloc.h>

namespace fast_ld::coff
{

namespace
{

using ::fast_ld::core::fld_string;
using ::fast_ld::core::fld_vec;
using ::fast_ld::core::ul16;
using ::fast_ld::core::ul32;
using ::fast_ld::core::ul64;

[[nodiscard]] constexpr char ascii_upper(char c) noexcept
{
	return (c >= 'a' && c <= 'z') ? static_cast<char>(c - ('a' - 'A')) : c;
}

[[nodiscard]] constexpr bool iequals(::std::string_view a, ::std::string_view b) noexcept
{
	if (a.size() != b.size())
	{
		return false;
	}
	for (::std::size_t i{}; i != a.size(); ++i)
	{
		if (ascii_upper(a[i]) != ascii_upper(b[i]))
		{
			return false;
		}
	}
	return true;
}

[[nodiscard]] constexpr bool istarts_with(::std::string_view s, ::std::string_view pfx) noexcept
{
	return s.size() >= pfx.size() && iequals(s.substr(0u, pfx.size()), pfx);
}

[[nodiscard]] bool parse_coff_u64(::std::string_view sv, ::std::uint64_t &out) noexcept
{
	if (sv.empty())
	{
		return false;
	}
	if (sv.size() > 2u && sv[0] == '0' && (sv[1] == 'x' || sv[1] == 'X'))
	{
		return ::fast_ld::core::scan_hex_u64_fast(sv.substr(2u), out);
	}
	return ::fast_ld::core::scan_dec_u64_fast(sv, out);
}

void parse_single_coff_flag(::std::string_view arg, coff_link_config &cfg)
{
	if (arg.empty())
	{
		return;
	}
	// Accept both `/FLAG:...` (MSVC/lld-link) and `-flag:...` / `--flag=...` (cross-Linux invocation!)
	::std::string_view body{arg};
	if (body[0] == '/' || body[0] == '-')
	{
		body.remove_prefix(1u);
		if (!body.empty() && body[0] == '-')
		{
			body.remove_prefix(1u);
		}
	}
	else
	{
		cfg.inputs.push_back(arg);
		return;
	}

	if (iequals(body, "version") || iequals(body, "v"))
	{
		cfg.print_version_only = true;
	}
	else if (iequals(body, "help") || iequals(body, "?"))
	{
		cfg.print_help_only = true;
	}
	else if (istarts_with(body, "out:"))
	{
		cfg.output_path = body.substr(4u);
	}
	else if (istarts_with(body, "implib:"))
	{
		cfg.implib_path = body.substr(7u);
	}
	else if (iequals(body, "dll"))
	{
		cfg.is_dll = true;
	}
	else if (iequals(body, "noentry"))
	{
		cfg.no_entry = true;
	}
	else if (istarts_with(body, "entry:"))
	{
		cfg.entry_symbol = body.substr(6u);
		cfg.no_entry = false;
	}
	else if (istarts_with(body, "machine:"))
	{
		::std::string_view const m{body.substr(8u)};
		if (iequals(m, "x64") || iequals(m, "amd64"))
		{
			cfg.machine = coff_machine_kind::amd64;
		}
		else if (iequals(m, "x86") || iequals(m, "i386"))
		{
			cfg.machine = coff_machine_kind::i386;
		}
		else if (iequals(m, "arm64"))
		{
			cfg.machine = coff_machine_kind::arm64;
		}
	}
	else if (istarts_with(body, "subsystem:"))
	{
		::std::string_view sub{body.substr(10u)};
		if (auto const comma{sub.find(',')}; comma != ::std::string_view::npos)
		{
			sub = sub.substr(0u, comma);
		}
		if (iequals(sub, "windows"))
		{
			cfg.subsystem = pe_subsystem_kind::windows_gui;
		}
		else if (iequals(sub, "efi_application"))
		{
			cfg.subsystem = pe_subsystem_kind::efi_application;
		}
		else
		{
			cfg.subsystem = pe_subsystem_kind::windows_cui;
		}
	}
	else if (istarts_with(body, "base:"))
	{
		if (parse_coff_u64(body.substr(5u), cfg.image_base))
		{
			cfg.has_image_base = true;
		}
	}
	else if (istarts_with(body, "stack:"))
	{
		::std::string_view st{body.substr(6u)};
		auto const comma{st.find(',')};
		if (comma != ::std::string_view::npos)
		{
			(void)parse_coff_u64(st.substr(0u, comma), cfg.stack_reserve);
			(void)parse_coff_u64(st.substr(comma + 1u), cfg.stack_commit);
		}
		else
		{
			(void)parse_coff_u64(st, cfg.stack_reserve);
		}
	}
	else if (istarts_with(body, "libpath:"))
	{
		cfg.libpaths.push_back(body.substr(8u));
	}
	else if (istarts_with(body, "L") && body.size() > 1u && arg[0] == '-')
	{
		cfg.libpaths.push_back(body.substr(1u));
	}
	else if (istarts_with(body, "l") && body.size() > 1u && arg[0] == '-' && arg[1] == 'l')
	{
		cfg.inputs.push_back(body.substr(1u));
	}
	else if (istarts_with(body, "defaultlib:"))
	{
		cfg.defaultlibs.push_back(body.substr(11u));
	}
	else if (istarts_with(body, "nodefaultlib:"))
	{
		cfg.nodefaultlibs.push_back(body.substr(13u));
	}
	else if (iequals(body, "nodefaultlib"))
	{
		cfg.no_default_lib = true;
	}
	else if (istarts_with(body, "export:"))
	{
		::std::string_view ex{body.substr(7u)};
		if (auto const eq{ex.find('=')}; eq != ::std::string_view::npos)
		{
			ex = ex.substr(0u, eq);
		}
		if (auto const comma{ex.find(',')}; comma != ::std::string_view::npos)
		{
			ex = ex.substr(0u, comma);
		}
		cfg.exports.push_back(ex);
	}
	else if (istarts_with(body, "include:"))
	{
		cfg.force_includes.push_back(body.substr(8u));
	}
	else if (istarts_with(body, "alternatename:"))
	{
		::std::string_view al{body.substr(14u)};
		if (auto const eq{al.find('=')}; eq != ::std::string_view::npos)
		{
			cfg.alternates.push_back({al.substr(0u, eq), al.substr(eq + 1u)});
		}
	}
	else if (istarts_with(body, "opt:"))
	{
		::std::string_view op{body.substr(4u)};
		if (istarts_with(op, "noref"))
		{
			cfg.opt_ref = false;
		}
		else if (istarts_with(op, "ref"))
		{
			cfg.opt_ref = true;
		}
		if (op.find("icf") != ::std::string_view::npos && op.find("noicf") == ::std::string_view::npos)
		{
			cfg.opt_icf = true;
		}
	}
	else if (iequals(body, "dynamicbase:no"))
	{
		cfg.dynamic_base = false;
	}
	else if (iequals(body, "nxcompat:no"))
	{
		cfg.nx_compat = false;
	}
	else if (iequals(body, "force:multiple") || iequals(body, "force"))
	{
		cfg.allow_multiple_def = true;
	}
	else if (istarts_with(body, "threads:"))
	{
		::std::uint64_t t{};
		if (parse_coff_u64(body.substr(8u), t))
		{
			cfg.thread_count = static_cast<::std::size_t>(t);
		}
	}
	else if (istarts_with(body, "lldltocache:") || istarts_with(body, "thinlto-cache-dir="))
	{
		auto const sep{body.find_first_of(":=")};
		cfg.lto.thinlto_cache_dir = body.substr(sep + 1u);
	}
	else if (arg[0] == '/' && arg.find('/') != ::std::string_view::npos && arg.find_first_of(":=") == ::std::string_view::npos)
	{
		// IMPORTANT on Linux/POSIX hosts: an absolute Unix path `/home/.../foo.obj` starts with `/`!
		cfg.inputs.push_back(arg);
	}
}

struct coff_reloc_rec
{
	::std::uint32_t vaddr{};
	::std::uint32_t sym_idx{};
	::std::uint16_t type{};
};

struct coff_sec_chunk
{
	::std::uint32_t file_id{};
	::std::uint32_t sec_idx{}; // 1-based COFF section number
	::std::string_view name{};
	::std::uint32_t size{};
	::std::uint32_t align{4u};
	::std::uint32_t characteristics{};
	::std::byte const *data{};
	fld_vec<coff_reloc_rec> relocs{};
	coff_sec_chunk *icf_leader{};
	::std::uint8_t comdat_selection{};
	bool alive{true};
	bool comdat_discarded{};
	bool gc_visited{};
	::std::uint32_t out_pe_sec{0xFFFFFFFFu};
	::std::uint32_t out_rva{};
};

struct coff_sym_rec
{
	::std::string_view name{};
	::std::uint64_t name_hash{};
	::std::uint32_t value{};
	::std::int16_t sec_num{}; // >0 section (1-based), 0 undef/common, -1 absolute
	::std::uint8_t storage_class{};
	::std::uint32_t weak_default_sym{0xFFFFFFFFu};
	bool valid{};
	void *global_slot{};
};

struct coff_obj_file
{
	::std::uint32_t file_id{};
	::std::uint32_t priority_order{};
	::std::string_view display_path{};
	::std::byte const *raw_data{};
	::std::size_t raw_size{};
	coff_machine_kind machine{coff_machine_kind::unknown};
	bool is_lazy{};
	movable_atomic<bool> alive{true};

	fld_vec<coff_sec_chunk> sections{}; // index 0 unused; 1..N are COFF 1-based sections!
	fld_vec<coff_sym_rec> symbols{};
	fld_vec<::std::uint32_t> sym_rva_lut{};
	fld_vec<::std::string_view> directives{};
};

struct coff_dll_import_def
{
	::std::string_view dll_name{};
	::std::string_view ext_func_name{};  // e.g. `ExitProcess` or `_ExitProcess@4`
	::std::string_view imp_ptr_name{};   // e.g. `__imp_ExitProcess`
	::std::string_view import_by_name{}; // unprefixed name exported by DLL (`ExitProcess`)
	::std::uint16_t hint_or_ordinal{};
	bool is_by_ordinal{};
	bool is_code{true};
	::std::uint32_t priority_order{};
	::std::uint32_t iat_rva{};
	::std::uint32_t thunk_rva{0xFFFFFFFFu};
};

enum class coff_sym_tier : ::std::uint8_t
{
	strong_obj = 1,
	comdat_or_common = 2,
	dll_import_ptr = 3,   // `__imp_Foo`
	dll_import_thunk = 4, // `Foo` synthesized jump stub to `__imp_Foo`
	weak_alias = 5,
	linker_synth = 6,
	undefined = 7
};

struct coff_global_payload
{
	::std::atomic<::std::uint64_t> best_rank{static_cast<::std::uint64_t>(coff_sym_tier::undefined) << 56u};
	::std::atomic<bool> referenced{false};
	::std::atomic<bool> needs_dll_thunk{false};
	::std::atomic<::std::uint32_t> common_size{0u};

	coff_sym_tier origin{coff_sym_tier::undefined};
	::std::uint32_t file_id{0xFFFFFFFFu};
	::std::uint32_t sym_idx{0xFFFFFFFFu};
	::std::uint32_t import_id{0xFFFFFFFFu};
	::std::uint32_t final_rva{};
};

using coff_symtab_t = ::fast_ld::core::concurrent_symbol_table<coff_global_payload>;
using coff_sym_slot_t = typename coff_symtab_t::slot_type;

[[nodiscard]] constexpr ::std::uint32_t decode_coff_sec_align(::std::uint32_t ch) noexcept
{
	::std::uint32_t const bits{(ch >> 20u) & 0xFu};
	return (bits == 0u) ? 4u : (1u << (bits - 1u));
}

[[nodiscard]] bool parse_coff_object(
	coff_obj_file &obj,
	::fast_ld::core::concurrent_bump_arena &arena,
	link_diagnostic &diag) noexcept
{
	if (obj.raw_size < sizeof(CoffFileHeader)) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("lld-link: truncated COFF header in ", obj.display_path);
		return false;
	}
	auto const *fh{reinterpret_cast<CoffFileHeader const *>(obj.raw_data)};
	obj.machine = static_cast<coff_machine_kind>(static_cast<::std::uint16_t>(fh->Machine));
	::std::uint16_t const nsecs{fh->NumberOfSections};
	::std::size_t const shdr_off{sizeof(CoffFileHeader) + fh->SizeOfOptionalHeader};
	if (shdr_off + static_cast<::std::size_t>(nsecs) * sizeof(CoffSectionHeader) > obj.raw_size) [[unlikely]]
	{
		return false;
	}
	auto const *shdrs{reinterpret_cast<CoffSectionHeader const *>(obj.raw_data + shdr_off)};

	::std::uint32_t const symtab_off{fh->PointerToSymbolTable};
	::std::uint32_t const nsyms{fh->NumberOfSymbols};
	::std::string_view strtab{};
	if (symtab_off != 0u && symtab_off + static_cast<::std::size_t>(nsyms) * sizeof(CoffSymbol18) + 4u <= obj.raw_size)
	{
		::std::size_t const str_off{symtab_off + static_cast<::std::size_t>(nsyms) * sizeof(CoffSymbol18)};
		::std::uint32_t const str_sz{::fast_ld::core::read_le<::std::uint32_t>(obj.raw_data + str_off)};
		if (str_sz >= 4u && str_off + str_sz <= obj.raw_size)
		{
			strtab = ::std::string_view{reinterpret_cast<char const *>(obj.raw_data + str_off), str_sz};
		}
	}

	auto read_strtab_off = [&](::std::size_t off) noexcept -> ::std::string_view {
		if (off >= strtab.size())
		{
			return {};
		}
		char const *p{strtab.data() + off};
		return {p, ::fast_ld::core::simd::find_nul_fast(p, strtab.size() - off)};
	};

	obj.sections.resize(static_cast<::std::size_t>(nsecs) + 1u);
	for (::std::uint16_t i{}; i != nsecs; ++i)
	{
		CoffSectionHeader const &sh{shdrs[i]};
		coff_sec_chunk &sc{obj.sections[i + 1u]};
		sc.file_id = obj.file_id;
		sc.sec_idx = i + 1u;
		if (sh.Name[0] == '/')
		{
			::std::uint64_t off{};
			::std::string_view digits{sh.Name + 1, 7u};
			while (!digits.empty() && (digits.back() == '\0' || digits.back() == ' '))
			{
				digits.remove_suffix(1u);
			}
			if (parse_coff_u64(digits, off))
			{
				sc.name = read_strtab_off(static_cast<::std::size_t>(off));
			}
		}
		else
		{
			::std::size_t len{};
			while (len < 8u && sh.Name[len] != '\0')
			{
				++len;
			}
			sc.name = ::std::string_view{sh.Name, len};
		}
		sc.size = sh.SizeOfRawData;
		sc.align = decode_coff_sec_align(sh.Characteristics);
		sc.characteristics = sh.Characteristics;

		if (sh.PointerToRawData != 0u && sh.SizeOfRawData != 0u)
		{
			if (static_cast<::std::size_t>(sh.PointerToRawData) + sh.SizeOfRawData > obj.raw_size)
			{
				return false;
			}
			sc.data = obj.raw_data + sh.PointerToRawData;
		}

		// `.drectve` section holds embedded linker flags (e.g. `/DEFAULTLIB:"LIBCMT" /EXPORT:foo`)!
		if (sc.name == ".drectve" || (sc.characteristics & IMAGE_SCN_LNK_INFO_V) != 0u)
		{
			sc.alive = false;
			if (sc.data != nullptr && sc.size != 0u)
			{
				::std::string_view dtxt{reinterpret_cast<char const *>(sc.data), sc.size};
				// Strip UTF-8 BOM if present:
				if (dtxt.size() >= 3u && static_cast<unsigned char>(dtxt[0]) == 0xEFu &&
					static_cast<unsigned char>(dtxt[1]) == 0xBBu && static_cast<unsigned char>(dtxt[2]) == 0xBFu)
				{
					dtxt.remove_prefix(3u);
				}
				::std::size_t pos{};
				fld_string tok{};
				while (pos < dtxt.size())
				{
					while (pos < dtxt.size() && static_cast<unsigned char>(dtxt[pos]) <= 0x20u)
					{
						++pos;
					}
					if (pos >= dtxt.size())
					{
						break;
					}
					tok.clear();
					char q{};
					while (pos < dtxt.size())
					{
						char const c{dtxt[pos]};
						if (q == 0 && static_cast<unsigned char>(c) <= 0x20u)
						{
							break;
						}
						if (c == '"')
						{
							q = (q == 0) ? '"' : 0;
							++pos;
							continue;
						}
						tok.push_back(c);
						++pos;
					}
					if (!tok.empty())
					{
						obj.directives.push_back(arena.intern_string(::std::string_view{tok.data(), tok.size()}));
					}
				}
			}
			continue;
		}
		if ((sc.characteristics & (IMAGE_SCN_LNK_REMOVE_V | IMAGE_SCN_MEM_DISCARDABLE_V)) != 0u ||
			sc.name.starts_with(".debug") || sc.name == ".llvm_addrsig")
		{
			sc.alive = false;
			continue;
		}

		if (sh.NumberOfRelocations != 0u && sh.PointerToRelocations != 0u)
		{
			::std::size_t const nrel{sh.NumberOfRelocations};
			if (static_cast<::std::size_t>(sh.PointerToRelocations) + nrel * sizeof(CoffRelocation) > obj.raw_size)
			{
				return false;
			}
			auto const *rels{reinterpret_cast<CoffRelocation const *>(obj.raw_data + sh.PointerToRelocations)};
			sc.relocs.resize(nrel);
			for (::std::size_t r{}; r != nrel; ++r)
			{
				sc.relocs[r] = coff_reloc_rec{rels[r].VirtualAddress, rels[r].SymbolTableIndex, rels[r].Type};
			}
		}
	}

	if (symtab_off != 0u && nsyms != 0u)
	{
		obj.symbols.resize(nsyms);
		auto const *raw_syms{reinterpret_cast<CoffSymbol18 const *>(obj.raw_data + symtab_off)};
		for (::std::uint32_t si{}; si < nsyms;)
		{
			CoffSymbol18 const &rs{raw_syms[si]};
			coff_sym_rec &dst{obj.symbols[si]};
			dst.valid = true;
			if (::fast_ld::core::read_le<::std::uint32_t>(rs.ShortName) == 0u)
			{
				::std::uint32_t const off{::fast_ld::core::read_le<::std::uint32_t>(rs.ShortName + 4u)};
				dst.name = read_strtab_off(off);
			}
			else
			{
				::std::size_t len{};
				while (len < 8u && rs.ShortName[len] != '\0')
				{
					++len;
				}
				dst.name = ::std::string_view{rs.ShortName, len};
			}
			dst.value = rs.Value;
			dst.sec_num = rs.SectionNumber;
			dst.storage_class = rs.StorageClass;
			if (!dst.name.empty() &&
				(dst.storage_class == IMAGE_SYM_CLASS_EXTERNAL_V || dst.storage_class == IMAGE_SYM_CLASS_WEAK_EXTERNAL_V))
			{
				dst.name_hash = ::fast_ld::core::hash_symbol_name(dst.name);
			}

			::std::uint8_t const naux{rs.NumberOfAuxSymbols};
			if (naux != 0u && si + 1u < nsyms)
			{
				auto const *aux_bytes{reinterpret_cast<::std::uint8_t const *>(raw_syms + si + 1u)};
				// Section definition aux symbol with COMDAT selection byte at offset 14!
				if (rs.StorageClass == IMAGE_SYM_CLASS_STATIC_V && rs.Value == 0u &&
					rs.SectionNumber > 0 && static_cast<::std::size_t>(rs.SectionNumber) < obj.sections.size() &&
					(obj.sections[rs.SectionNumber].characteristics & IMAGE_SCN_LNK_COMDAT_V) != 0u)
				{
					obj.sections[rs.SectionNumber].comdat_selection = aux_bytes[14];
				}
				else if (rs.StorageClass == IMAGE_SYM_CLASS_WEAK_EXTERNAL_V)
				{
					dst.weak_default_sym = ::fast_ld::core::read_le<::std::uint32_t>(aux_bytes);
				}
			}
			si += 1u + naux;
		}
	}

	return true;
}

[[nodiscard]] bool parse_coff_short_import(
	::std::byte const *data,
	::std::size_t size,
	::std::uint32_t priority,
	::fast_ld::core::concurrent_bump_arena &arena,
	coff_machine_kind &inout_machine,
	coff_dll_import_def &out_imp) noexcept
{
	if (size < sizeof(CoffShortImportHeader))
	{
		return false;
	}
	auto const *hdr{reinterpret_cast<CoffShortImportHeader const *>(data)};
	if (hdr->Sig1 != 0x0000u || hdr->Sig2 != 0xFFFFu)
	{
		return false;
	}
	if (inout_machine == coff_machine_kind::unknown)
	{
		inout_machine = static_cast<coff_machine_kind>(static_cast<::std::uint16_t>(hdr->Machine));
	}
	char const *str_p{reinterpret_cast<char const *>(data + sizeof(CoffShortImportHeader))};
	::std::size_t const rem{size - sizeof(CoffShortImportHeader)};
	::std::size_t const sym_len{::fast_ld::core::simd::find_nul_fast(str_p, rem)};
	if (sym_len >= rem)
	{
		return false;
	}
	::std::string_view const sym_name{str_p, sym_len};
	char const *dll_p{str_p + sym_len + 1u};
	::std::size_t const dll_rem{rem - (sym_len + 1u)};
	::std::size_t const dll_len{::fast_ld::core::simd::find_nul_fast(dll_p, dll_rem)};
	::std::string_view const dll_name{dll_p, dll_len};

	::std::uint16_t const tinfo{hdr->TypeInfo};
	::std::uint16_t const imp_type{static_cast<::std::uint16_t>(tinfo & 0x3u)};        // 0=CODE, 1=DATA, 2=CONST
	::std::uint16_t const name_type{static_cast<::std::uint16_t>((tinfo >> 2u) & 7u)}; // 0=ORDINAL, 1=NAME, 2=NOPREFIX, 3=UNDECORATE

	out_imp = coff_dll_import_def{};
	out_imp.dll_name = arena.intern_string(dll_name);
	out_imp.ext_func_name = arena.intern_string(sym_name);
	out_imp.imp_ptr_name = arena.intern_string(::fast_io::concat_fast_io("__imp_", sym_name));
	out_imp.hint_or_ordinal = hdr->OrdinalOrHint;
	out_imp.is_by_ordinal = (name_type == 0u);
	out_imp.is_code = (imp_type == 0u);
	out_imp.priority_order = priority;

	::std::string_view exp_nm{sym_name};
	if (name_type == 2u || name_type == 3u)
	{
		if (!exp_nm.empty() && (exp_nm[0] == '_' || exp_nm[0] == '?' || exp_nm[0] == '@'))
		{
			exp_nm.remove_prefix(1u);
		}
		if (name_type == 3u)
		{
			if (auto const at{exp_nm.find('@')}; at != ::std::string_view::npos)
			{
				exp_nm = exp_nm.substr(0u, at);
			}
		}
	}
	out_imp.import_by_name = arena.intern_string(exp_nm);
	return true;
}

/// @brief Emits a standard COFF Short-Import `.lib` archive (with `/` First Linker Member symbol table so
///        MSVC `link.exe`, LLVM `lld-link`, and `fast_ld` all resolve `<sym>` and `__imp_<sym>` in O(1)!)
void emit_coff_short_import_lib(
	::std::string_view implib_path,
	::std::string_view dll_filename,
	coff_machine_kind machine,
	fld_vec<::std::string_view> const &export_names) noexcept
{
	if (implib_path.empty() || export_names.empty())
	{
		return;
	}
	::std::size_t const n_exp{export_names.size()};
	::std::size_t const n_ar_syms{n_exp * 2u}; // `<sym>` + `__imp_<sym>` per export

	::std::size_t sym_str_bytes{};
	for (::std::string_view sym : export_names)
	{
		sym_str_bytes += (sym.size() + 1u) + (6u + sym.size() + 1u);
	}
	::std::size_t const dir_payload_sz{4u + n_ar_syms * 4u + sym_str_bytes};
	::std::size_t cur_off{8u + 60u + dir_payload_sz + (dir_payload_sz & 1u)};

	fld_vec<::std::uint32_t> member_offsets(n_exp);
	for (::std::size_t i{}; i != n_exp; ++i)
	{
		if ((cur_off & 1u) != 0u)
		{
			++cur_off;
		}
		member_offsets[i] = static_cast<::std::uint32_t>(cur_off);
		::std::size_t const payload_sz{sizeof(CoffShortImportHeader) + export_names[i].size() + 1u + dll_filename.size() + 1u};
		cur_off += 60u + payload_sz;
	}

	fld_vec<::std::byte> ar{};
	ar.reserve(cur_off + 4u);
	auto push_bytes = [&](void const *p, ::std::size_t n) {
		::std::size_t const old{ar.size()};
		ar.resize(old + n);
		__builtin_memcpy(ar.data() + old, p, n);
	};
	auto push_be32 = [&](::std::uint32_t v) {
		::std::uint8_t const b[4]{
			static_cast<::std::uint8_t>(v >> 24u),
			static_cast<::std::uint8_t>(v >> 16u),
			static_cast<::std::uint8_t>(v >> 8u),
			static_cast<::std::uint8_t>(v)};
		push_bytes(b, 4u);
	};
	auto push_ar_hdr = [&](char const *name_field, ::std::size_t name_len, bool add_slash, ::std::size_t payload_sz) {
		char hdr60[60];
		__builtin_memset(hdr60, ' ', 60u);
		::std::size_t const copy_n{name_len < 15u ? name_len : 15u};
		__builtin_memcpy(hdr60, name_field, copy_n);
		if (add_slash)
		{
			hdr60[copy_n] = '/';
		}
		hdr60[16] = '0';
		hdr60[28] = '0';
		hdr60[34] = '0';
		hdr60[40] = '0';
		auto const sz_str{::fast_io::concat_fast_io(payload_sz)};
		__builtin_memcpy(hdr60 + 48u, sz_str.data(), sz_str.size() < 10u ? sz_str.size() : 10u);
		hdr60[58] = '`';
		hdr60[59] = '\n';
		push_bytes(hdr60, 60u);
	};

	push_bytes("!<arch>\n", 8u);

	// 1. Archive First Linker Member `/` (big-endian count + big-endian offsets + NUL-terminated symbol strings!)
	push_ar_hdr("/", 1u, false, dir_payload_sz);
	push_be32(static_cast<::std::uint32_t>(n_ar_syms));
	for (::std::size_t i{}; i != n_exp; ++i)
	{
		push_be32(member_offsets[i]);
		push_be32(member_offsets[i]);
	}
	for (::std::string_view sym : export_names)
	{
		push_bytes(sym.data(), sym.size());
		ar.push_back(::std::byte{0});
		push_bytes("__imp_", 6u);
		push_bytes(sym.data(), sym.size());
		ar.push_back(::std::byte{0});
	}
	if ((ar.size() & 1u) != 0u)
	{
		ar.push_back(::std::byte{'\n'});
	}

	// 2. Short-Import Object Members
	for (::std::size_t i{}; i != n_exp; ++i)
	{
		if ((ar.size() & 1u) != 0u)
		{
			ar.push_back(::std::byte{'\n'});
		}
		::std::string_view const sym{export_names[i]};
		::std::size_t const payload_sz{sizeof(CoffShortImportHeader) + sym.size() + 1u + dll_filename.size() + 1u};
		push_ar_hdr(dll_filename.data(), dll_filename.size(), true, payload_sz);

		CoffShortImportHeader sih{};
		sih.Sig1 = 0x0000u;
		sih.Sig2 = 0xFFFFu;
		sih.Version = 0u;
		sih.Machine = static_cast<::std::uint16_t>(machine);
		sih.SizeOfData = static_cast<::std::uint32_t>(sym.size() + 1u + dll_filename.size() + 1u);
		sih.OrdinalOrHint = static_cast<::std::uint16_t>(i);
		::std::uint16_t const ntype{
			static_cast<::std::uint16_t>((machine == coff_machine_kind::i386 && !sym.empty() && sym[0] == '_') ? 2u : 1u)};
		sih.TypeInfo = static_cast<::std::uint16_t>((ntype << 2u) | 0u);
		push_bytes(__builtin_addressof(sih), sizeof(sih));
		push_bytes(sym.data(), sym.size());
		ar.push_back(::std::byte{0});
		push_bytes(dll_filename.data(), dll_filename.size());
		ar.push_back(::std::byte{0});
	}

#if defined(__cpp_exceptions)
	try
#endif
	{
		::fast_ld::core::transactional_output_file out{implib_path, ar.size(), false};
		__builtin_memcpy(out.data(), ar.data(), ar.size());
		out.commit(false);
	}
#if defined(__cpp_exceptions)
	catch (...)
	{
	}
#endif
}

} // namespace

errc link_coff_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept
{
	::fast_ld::core::concurrent_bump_arena arena{};
	fld_vec<::std::string_view> expanded_args{};
	::fast_ld::core::expand_response_arguments(raw_args, num_raw_args, arena, expanded_args);

	coff_link_config cfg{};
	for (::std::size_t i{}; i < expanded_args.size(); ++i)
	{
		::std::string_view const a{expanded_args[i]};
		if ((a == "-o" || a == "-out") && i + 1u < expanded_args.size())
		{
			cfg.output_path = expanded_args[++i];
			continue;
		}
		if (a == "-L" && i + 1u < expanded_args.size())
		{
			cfg.libpaths.push_back(expanded_args[++i]);
			continue;
		}
		if (a == "-mllvm" && i + 1u < expanded_args.size())
		{
			cfg.lto.mllvm_opts.push_back(expanded_args[++i]);
			continue;
		}
		parse_single_coff_flag(a, cfg);
	}

	if (cfg.print_version_only && cfg.inputs.empty())
	{
		::fast_io::io::println(active_version_banner(), " (lld-link & MSVC link.exe compatible)");
		return errc::ok;
	}
	if (cfg.print_help_only)
	{
		::fast_io::io::println(active_version_banner(), "\nUsage: lld-link [options] file...");
		return errc::ok;
	}
	if (cfg.inputs.empty())
	{
		diag.code = errc::invalid_argument;
		diag.message = ::fast_io::concat_fast_io("lld-link: no input files");
		return diag.code;
	}

	::fast_ld::core::linker_thread_pool pool{cfg.thread_count};
	::fast_ld::core::library_search_cache lib_cache{};
	for (::std::string_view lp : cfg.libpaths)
	{
		lib_cache.add_directory(lp);
	}
	lib_cache.add_directory(".");

	fld_vec<::fast_ld::core::mapped_input_file> owned_files{};
	fld_vec<coff_obj_file> objects{};
	fld_vec<coff_dll_import_def> dll_imports{};
	fld_vec<::fast_ld::lto::bitcode_module_info> bitcodes{};
	fld_vec<bool> bc_alive{};
	fld_vec<::std::uint32_t> bc_prio{};
	::std::uint32_t next_prio{1u};

	auto open_coff_file = [&](::std::string_view spec, ::fast_ld::core::mapped_input_file &out_mf, bool optional_defaultlib) -> bool {
#if defined(__cpp_exceptions)
		try
#endif
		{
			out_mf = ::fast_ld::core::mapped_input_file{spec};
			return true;
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
		}
#endif
		auto const c1{::fast_io::concat_fast_io(spec, ".lib")};
		auto const c2{::fast_io::concat_fast_io("lib", spec, ".dll.a")};
		auto const c3{::fast_io::concat_fast_io("lib", spec, ".a")};
		// Also try lowercase for case-sensitive Linux hosts linking against MinGW `libkernel32.a` / `kernel32.lib`!
		fld_string lower_spec{spec.data(), spec.data() + spec.size()};
		for (char &ch : lower_spec)
		{
			if (ch >= 'A' && ch <= 'Z')
			{
				ch = static_cast<char>(ch + ('a' - 'A'));
			}
		}
		if (lower_spec.size() > 4u && ::std::string_view{lower_spec.data() + lower_spec.size() - 4u, 4u} == ".lib")
		{
			lower_spec.resize(lower_spec.size() - 4u);
		}
		auto const c4{::fast_io::concat_fast_io(lower_spec, ".lib")};
		auto const c5{::fast_io::concat_fast_io("lib", lower_spec, ".a")};
		auto const c6{::fast_io::concat_fast_io("lib", lower_spec, ".dll.a")};

		::std::string_view cands[7]{
			spec,
			{c1.data(), c1.size()},
			{c2.data(), c2.size()},
			{c3.data(), c3.size()},
			{c4.data(), c4.size()},
			{c5.data(), c5.size()},
			{c6.data(), c6.size()}};
		if (lib_cache.try_open_candidates(cands, 7u, out_mf))
		{
			return true;
		}
		if (!optional_defaultlib)
		{
			diag.code = errc::file_not_found;
			diag.message = ::fast_io::concat_fast_io("lld-link: cannot open input file: ", spec);
		}
		return false;
	};

	auto ingest_coff_slice = [&](::std::byte const *ptr, ::std::size_t sz, ::std::string_view disp, bool is_lazy) -> bool {
		auto const kind{::fast_ld::core::classify_input_bytes(ptr, sz)};
		if (kind == ::fast_ld::core::input_magic_kind::coff_import_short)
		{
			coff_dll_import_def imp{};
			if (parse_coff_short_import(ptr, sz, next_prio++, arena, cfg.machine, imp))
			{
				dll_imports.push_back(imp);
			}
			return true;
		}
		if (kind == ::fast_ld::core::input_magic_kind::coff_object)
		{
			coff_obj_file obj{};
			obj.file_id = static_cast<::std::uint32_t>(objects.size());
			obj.priority_order = next_prio++;
			obj.display_path = disp;
			obj.raw_data = ptr;
			obj.raw_size = sz;
			obj.is_lazy = is_lazy;
			obj.alive.store(!is_lazy, ::std::memory_order_relaxed);
			objects.push_back(::std::move(obj));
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
				diag.message = ::fast_io::concat_fast_io("lld-link: corrupted .lib archive ", disp);
				return false;
			}
			for (auto const &mem : members)
			{
				auto const mk{::fast_ld::core::classify_input_bytes(mem.data, mem.size)};
				::std::string_view const mdisp{arena.intern_string(::fast_io::concat_fast_io(disp, "(", mem.name, ")"))};
				if (mk == ::fast_ld::core::input_magic_kind::coff_import_short)
				{
					coff_dll_import_def imp{};
					if (parse_coff_short_import(mem.data, mem.size, next_prio++, arena, cfg.machine, imp))
					{
						dll_imports.push_back(imp);
					}
				}
				else if (mk == ::fast_ld::core::input_magic_kind::coff_object)
				{
					coff_obj_file obj{};
					obj.file_id = static_cast<::std::uint32_t>(objects.size());
					obj.priority_order = next_prio++;
					obj.display_path = mdisp;
					obj.raw_data = mem.data;
					obj.raw_size = mem.size;
					obj.is_lazy = true;
					obj.alive.store(false, ::std::memory_order_relaxed);
					objects.push_back(::std::move(obj));
				}
				else if (mk == ::fast_ld::core::input_magic_kind::llvm_bitcode)
				{
					::fast_ld::lto::bitcode_module_info bm{};
					bm.identifier = mdisp;
					bm.bitcode_data = mem.data;
					bm.bitcode_size = mem.size;
					bitcodes.push_back(::std::move(bm));
					bc_alive.push_back(false);
					bc_prio.push_back(next_prio++);
				}
			}
			return true;
		}
		return true;
	};

	pool.set_work_estimate(cfg.inputs.size(), 0u);
	if (cfg.inputs.size() >= 4u)
	{
		fld_vec<::fast_ld::core::mapped_input_file> preopened(cfg.inputs.size());
		fld_vec<bool> preopened_ok(cfg.inputs.size(), false);
		::std::atomic<bool> open_err{false};
		::std::mutex open_mtx{};
		pool.parallel_for_index(cfg.inputs.size(), [&](::std::size_t ii, ::std::size_t) noexcept {
			if (open_err.load(::std::memory_order_relaxed))
			{
				return;
			}
			::fast_ld::core::mapped_input_file mf{};
#if defined(__cpp_exceptions)
			try
#endif
			{
				mf = ::fast_ld::core::mapped_input_file{cfg.inputs[ii]};
				preopened[ii] = ::std::move(mf);
				preopened_ok[ii] = true;
				return;
			}
#if defined(__cpp_exceptions)
			catch (::fast_io::error)
			{
			}
#endif
			// Fall back to `-L` / `.lib` candidate resolution under mutex if not a direct file path:
			::std::lock_guard<::std::mutex> lk{open_mtx};
			if (!open_err.load(::std::memory_order_relaxed))
			{
				if (open_coff_file(cfg.inputs[ii], preopened[ii], false))
				{
					preopened_ok[ii] = true;
				}
				else
				{
					open_err.store(true, ::std::memory_order_release);
				}
			}
		});
		if (open_err.load(::std::memory_order_acquire))
		{
			return diag.code;
		}
		owned_files.reserve(cfg.inputs.size());
		for (::std::size_t ii{}; ii != cfg.inputs.size(); ++ii)
		{
			if (!preopened_ok[ii])
			{
				return diag.code;
			}
			::std::byte const *ptr{preopened[ii].data()};
			::std::size_t const sz{preopened[ii].size()};
			::std::string_view const dpath{arena.intern_string(preopened[ii].path())};
			owned_files.push_back(::std::move(preopened[ii]));
			if (!ingest_coff_slice(ptr, sz, dpath, false))
			{
				return diag.code;
			}
		}
	}
	else
	{
		for (::std::string_view inp : cfg.inputs)
		{
			::fast_ld::core::mapped_input_file mf{};
			if (!open_coff_file(inp, mf, false))
			{
				return diag.code;
			}
			::std::byte const *ptr{mf.data()};
			::std::size_t const sz{mf.size()};
			::std::string_view const dpath{arena.intern_string(mf.path())};
			owned_files.push_back(::std::move(mf));
			if (!ingest_coff_slice(ptr, sz, dpath, false))
			{
				return diag.code;
			}
		}
	}
	{
		::std::size_t total_coff_bytes{};
		for (auto const &o : objects)
		{
			total_coff_bytes += o.raw_size;
		}
		pool.set_work_estimate(objects.size() + bitcodes.size(), total_coff_bytes);
	}

	// Parse all COFF `.obj` files & bitcode modules in parallel!
	::std::atomic<bool> failed{false};
	::std::mutex diag_mtx{};
	pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (failed.load(::std::memory_order_relaxed))
		{
			return;
		}
		link_diagnostic ldiag{};
		if (!parse_coff_object(objects[i], arena, ldiag))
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

	// Harvest `.drectve` flags from non-lazy `.obj` files (`/DEFAULTLIB:`, `/EXPORT:`, `/INCLUDE:`):
	for (::std::size_t i{}; i != objects.size(); ++i)
	{
		if (objects[i].alive.load(::std::memory_order_relaxed))
		{
			for (::std::string_view dv : objects[i].directives)
			{
				parse_single_coff_flag(dv, cfg);
			}
		}
	}
	if (!cfg.no_default_lib)
	{
		for (::std::string_view dl : cfg.defaultlibs)
		{
			bool blocked{};
			for (::std::string_view ndl : cfg.nodefaultlibs)
			{
				if (iequals(dl, ndl))
				{
					blocked = true;
					break;
				}
			}
			if (blocked)
			{
				continue;
			}
			::fast_ld::core::mapped_input_file mf{};
			if (open_coff_file(dl, mf, true))
			{
				::std::size_t const prev_n{objects.size()};
				::std::byte const *ptr{mf.data()};
				::std::size_t const sz{mf.size()};
				::std::string_view const dpath{arena.intern_string(mf.path())};
				owned_files.push_back(::std::move(mf));
				(void)ingest_coff_slice(ptr, sz, dpath, true);
				for (::std::size_t k{prev_n}; k < objects.size(); ++k)
				{
					if (!parse_coff_object(objects[k], arena, diag))
					{
						return diag.code;
					}
				}
			}
		}
	}

	// Auto-detect machine (`amd64` / `i386` / `arm64`) & default output filename!
	if (cfg.machine == coff_machine_kind::unknown)
	{
		for (auto const &o : objects)
		{
			if (o.machine != coff_machine_kind::unknown)
			{
				cfg.machine = o.machine;
				break;
			}
		}
		if (cfg.machine == coff_machine_kind::unknown && !bitcodes.empty())
		{
			::std::string_view const tr{bitcodes[0].target_triple};
			cfg.machine = (tr.starts_with("i386") || tr.starts_with("i686"))
							  ? coff_machine_kind::i386
							  : (tr.starts_with("aarch64") || tr.starts_with("arm64")
									 ? coff_machine_kind::arm64
									 : coff_machine_kind::amd64);
		}
		if (cfg.machine == coff_machine_kind::unknown)
		{
			cfg.machine = coff_machine_kind::amd64;
		}
	}
	bool const is_64{cfg.machine != coff_machine_kind::i386};
	if (!cfg.has_image_base)
	{
		cfg.image_base = is_64
							 ? (cfg.is_dll ? 0x180000000ULL : 0x140000000ULL)
							 : (cfg.is_dll ? 0x10000000ULL : 0x00400000ULL);
	}
	if (cfg.output_path.empty())
	{
		auto const [_, first_fn]{::fast_ld::core::split_parent_and_filename(cfg.inputs[0])};
		::std::size_t const dot{first_fn.find_last_of('.')};
		::std::string_view const stem{(dot != ::std::string_view::npos) ? first_fn.substr(0u, dot) : first_fn};
		cfg.output_path = arena.intern_string(::fast_io::concat_fast_io(stem, cfg.is_dll ? ".dll" : ".exe"));
	}

	// Build Concurrent Symbol Table!
	::std::size_t coff_est_syms{dll_imports.size() * 4u + 512u};
	for (auto const &o : objects)
	{
		coff_est_syms += (o.symbols.size() > 16u ? o.symbols.size() : 16u);
	}
	for (auto const &bm : bitcodes)
	{
		coff_est_syms += bm.symbols.size();
	}
	coff_symtab_t symtab{coff_est_syms};

	auto make_rank = [](coff_sym_tier t, ::std::uint32_t prio, ::std::uint32_t idx) constexpr noexcept -> ::std::uint64_t {
		return (static_cast<::std::uint64_t>(t) << 56u) |
			   ((static_cast<::std::uint64_t>(prio) & 0x00FFFFFFULL) << 24u) |
			   (static_cast<::std::uint64_t>(idx) & 0x00FFFFFFULL);
	};
	auto try_claim = [](coff_global_payload &pl, ::std::uint64_t nrk) noexcept {
		::std::uint64_t cur{pl.best_rank.load(::std::memory_order_relaxed)};
		while (nrk < cur && !pl.best_rank.compare_exchange_weak(cur, nrk, ::std::memory_order_relaxed))
		{
		}
	};

	auto register_coff_obj = [&](coff_obj_file &obj) noexcept {
		for (::std::size_t si{}; si != obj.symbols.size(); ++si)
		{
			auto &sy{obj.symbols[si]};
			if (!sy.valid || sy.name.empty() ||
				(sy.storage_class != IMAGE_SYM_CLASS_EXTERNAL_V && sy.storage_class != IMAGE_SYM_CLASS_WEAK_EXTERNAL_V))
			{
				continue;
			}
			::std::uint64_t const h{sy.name_hash != 0u ? sy.name_hash : ::fast_ld::core::hash_symbol_name(sy.name)};
			auto *slot{symtab.get_or_insert_prehashed(sy.name, h, [](auto &) noexcept {})};
			sy.global_slot = slot;
			if (sy.sec_num == 0 && sy.value == 0u)
			{
				if (sy.storage_class == IMAGE_SYM_CLASS_EXTERNAL_V)
				{
					slot->payload.referenced.store(true, ::std::memory_order_relaxed);
				}
				else if (sy.storage_class == IMAGE_SYM_CLASS_WEAK_EXTERNAL_V && sy.weak_default_sym < obj.symbols.size())
				{
					try_claim(slot->payload, make_rank(coff_sym_tier::weak_alias, obj.priority_order, static_cast<::std::uint32_t>(si)));
				}
			}
			else if (sy.sec_num == 0 && sy.value > 0u)
			{
				// COFF Common symbol (`SectionNumber == 0, Value == size`)!
				try_claim(slot->payload, make_rank(coff_sym_tier::comdat_or_common, obj.priority_order, static_cast<::std::uint32_t>(si)));
				::std::uint32_t cur_cs{slot->payload.common_size.load(::std::memory_order_relaxed)};
				while (sy.value > cur_cs &&
					   !slot->payload.common_size.compare_exchange_weak(cur_cs, sy.value, ::std::memory_order_relaxed))
				{
				}
			}
			else
			{
				bool is_comdat{};
				if (sy.sec_num > 0 && static_cast<::std::size_t>(sy.sec_num) < obj.sections.size())
				{
					is_comdat = ((obj.sections[sy.sec_num].characteristics & IMAGE_SCN_LNK_COMDAT_V) != 0u);
				}
				coff_sym_tier const tier{is_comdat ? coff_sym_tier::comdat_or_common : coff_sym_tier::strong_obj};
				try_claim(slot->payload, make_rank(tier, obj.priority_order, static_cast<::std::uint32_t>(si)));
			}
		}
	};

	auto discard_losing_comdats = [&](coff_obj_file &obj) noexcept {
		for (::std::size_t si{}; si != obj.symbols.size(); ++si)
		{
			auto const &sy{obj.symbols[si]};
			if (!sy.valid || sy.global_slot == nullptr || sy.sec_num <= 0 ||
				static_cast<::std::size_t>(sy.sec_num) >= obj.sections.size())
			{
				continue;
			}
			if ((obj.sections[sy.sec_num].characteristics & IMAGE_SCN_LNK_COMDAT_V) != 0u)
			{
				auto const *slot{static_cast<coff_sym_slot_t const *>(sy.global_slot)};
				::std::uint64_t const win{slot->payload.best_rank.load(::std::memory_order_relaxed)};
				if (((win >> 24u) & 0x00FFFFFFULL) != obj.priority_order)
				{
					obj.sections[sy.sec_num].comdat_discarded = true;
					obj.sections[sy.sec_num].alive = false;
				}
			}
		}
	};

	// Register DLL short imports (`__imp_Foo` AND `Foo` indirect thunk!)
	for (::std::uint32_t ii{}; ii != dll_imports.size(); ++ii)
	{
		auto const &imp{dll_imports[ii]};
		auto *imp_slot{symtab.get_or_insert(imp.imp_ptr_name, [](auto &) noexcept {})};
		try_claim(imp_slot->payload, make_rank(coff_sym_tier::dll_import_ptr, imp.priority_order, ii));
		if (imp.is_code)
		{
			auto *fn_slot{symtab.get_or_insert(imp.ext_func_name, [](auto &) noexcept {})};
			try_claim(fn_slot->payload, make_rank(coff_sym_tier::dll_import_thunk, imp.priority_order, ii));
		}
	}

	// Register active `.obj` symbols in parallel across 32 cores, then discard losing COMDATs deterministically!
	pool.parallel_for_index(objects.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		if (objects[oi].alive.load(::std::memory_order_relaxed))
		{
			register_coff_obj(objects[oi]);
		}
	});
	pool.parallel_for_index(objects.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		if (objects[oi].alive.load(::std::memory_order_relaxed))
		{
			discard_losing_comdats(objects[oi]);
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
				try_claim(slot->payload, make_rank(coff_sym_tier::strong_obj, bc_prio[bi], 0x800000u | static_cast<::std::uint32_t>(bi)));
			}
		}
	}

	// Auto-infer entry symbol (`mainCRTStartup` / `WinMainCRTStartup` / `_DllMainCRTStartup` / `main` / `_main` / `_start`)!
	auto infer_entry_name = [&]() -> ::std::string_view {
		if (cfg.no_entry)
		{
			return {};
		}
		if (!cfg.entry_symbol.empty())
		{
			if (cfg.machine == coff_machine_kind::i386 && symtab.find(cfg.entry_symbol) == nullptr)
			{
				::std::string_view const u_nm{arena.intern_string(::fast_io::concat_fast_io("_", cfg.entry_symbol))};
				if (symtab.find(u_nm) != nullptr)
				{
					return u_nm;
				}
			}
			return cfg.entry_symbol;
		}
		static constexpr ::std::string_view dll_cands64[]{"_DllMainCRTStartup", "DllMainCRTStartup", "DllMain"};
		static constexpr ::std::string_view dll_cands32[]{"__DllMainCRTStartup@12", "_DllMainCRTStartup@12", "_DllMain@12"};
		static constexpr ::std::string_view exe_cands64[]{"mainCRTStartup", "wmainCRTStartup", "WinMainCRTStartup", "main", "_start"};
		static constexpr ::std::string_view exe_cands32[]{"_mainCRTStartup", "_wmainCRTStartup", "_WinMainCRTStartup", "_main", "__start"};
		if (cfg.is_dll)
		{
			for (::std::string_view c : (is_64 ? ::std::span<::std::string_view const>{dll_cands64} : ::std::span<::std::string_view const>{dll_cands32}))
			{
				if (auto *s{symtab.find(c)}; s != nullptr)
				{
					return c;
				}
			}
			return {};
		}
		for (::std::string_view c : (is_64 ? ::std::span<::std::string_view const>{exe_cands64} : ::std::span<::std::string_view const>{exe_cands32}))
		{
			if (auto *s{symtab.find(c)}; s != nullptr)
			{
				return c;
			}
		}
		return is_64 ? "mainCRTStartup" : "_mainCRTStartup";
	};
	cfg.entry_symbol = infer_entry_name();
	if (!cfg.entry_symbol.empty())
	{
		if (auto *es{symtab.get_or_insert(cfg.entry_symbol, [](auto &) noexcept {})}; es != nullptr)
		{
			es->payload.referenced.store(true, ::std::memory_order_relaxed);
		}
	}
	for (::std::string_view ex : cfg.exports)
	{
		auto *s{symtab.get_or_insert(ex, [](auto &) noexcept {})};
		s->payload.referenced.store(true, ::std::memory_order_relaxed);
	}
	for (::std::string_view inc : cfg.force_includes)
	{
		auto *s{symtab.get_or_insert(inc, [](auto &) noexcept {})};
		s->payload.referenced.store(true, ::std::memory_order_relaxed);
	}

	// Lazy `.lib` archive extraction wave!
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
				if (!sy.valid || sy.storage_class != IMAGE_SYM_CLASS_EXTERNAL_V || (sy.sec_num == 0 && sy.value == 0u))
				{
					continue;
				}
				if (auto *slot{symtab.find(sy.name)};
					slot != nullptr && slot->payload.referenced.load(::std::memory_order_relaxed))
				{
					coff_sym_tier const ct{static_cast<coff_sym_tier>(slot->payload.best_rank.load(::std::memory_order_relaxed) >> 56u)};
					if (ct == coff_sym_tier::undefined || ct == coff_sym_tier::dll_import_thunk)
					{
						needed = true;
						break;
					}
				}
			}
			if (needed)
			{
				obj.alive.store(true, ::std::memory_order_relaxed);
				register_coff_obj(obj);
				discard_losing_comdats(obj);
				extracted = true;
			}
		}
		if (!extracted)
		{
			break;
		}
	}

	// Native ThinLTO / Full LTO Compilation for COFF!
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
		for (::std::string_view ex : cfg.exports)
		{
			preserved.push_back(ex);
		}
		for (auto const &o : objects)
		{
			if (o.alive.load(::std::memory_order_relaxed))
			{
				for (auto const &sy : o.symbols)
				{
					if (sy.valid && !sy.name.empty())
					{
						preserved.push_back(sy.name);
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
		if (cfg.lto.thinlto_index_only)
		{
			return errc::ok;
		}

		symtab.for_each_occupied([&](coff_sym_slot_t &s) {
			if ((s.payload.best_rank.load(::std::memory_order_relaxed) & 0x800000ULL) != 0ULL)
			{
				s.payload.best_rank.store(static_cast<::std::uint64_t>(coff_sym_tier::undefined) << 56u, ::std::memory_order_relaxed);
			}
		});
		::std::size_t const base_n{objects.size()};
		for (::std::size_t li{}; li != lto_objs.size(); ++li)
		{
			coff_obj_file nobj{};
			nobj.file_id = static_cast<::std::uint32_t>(objects.size());
			nobj.priority_order = static_cast<::std::uint32_t>(0x700000u + li);
			nobj.display_path = lto_objs[li].identifier;
			nobj.raw_data = lto_objs[li].data;
			nobj.raw_size = lto_objs[li].size;
			nobj.alive.store(true, ::std::memory_order_relaxed);
			if (!parse_coff_object(nobj, arena, diag))
			{
				return diag.code;
			}
			objects.push_back(::std::move(nobj));
		}
		for (::std::size_t i{base_n}; i < objects.size(); ++i)
		{
			register_coff_obj(objects[i]);
		}
		for (::std::size_t i{base_n}; i < objects.size(); ++i)
		{
			discard_losing_comdats(objects[i]);
		}
	}

	// Materialize winning COFF symbol definitions!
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
		auto *ib{symtab.get_or_insert(is_64 ? "__ImageBase" : "___ImageBase", [](auto &) noexcept {})};
		ib->payload.origin = coff_sym_tier::linker_synth;
		ib->payload.final_rva = 0u;
	}

	symtab.for_each_occupied([&](coff_sym_slot_t &s) {
		auto &pl{s.payload};
		if (pl.origin == coff_sym_tier::linker_synth)
		{
			return;
		}
		::std::uint64_t const rk{pl.best_rank.load(::std::memory_order_relaxed)};
		coff_sym_tier const tier{static_cast<coff_sym_tier>(rk >> 56u)};
		::std::uint32_t const prio{static_cast<::std::uint32_t>((rk >> 24u) & 0x00FFFFFFULL)};
		::std::uint32_t const idx{static_cast<::std::uint32_t>(rk & 0x00FFFFFFULL)};
		pl.origin = tier;
		if (tier == coff_sym_tier::strong_obj || tier == coff_sym_tier::comdat_or_common || tier == coff_sym_tier::weak_alias)
		{
			::std::uint32_t const fid{prio < prio_to_obj.size() ? prio_to_obj[prio] : 0xFFFFFFFFu};
			pl.file_id = fid;
			pl.sym_idx = idx;
		}
		else if (tier == coff_sym_tier::dll_import_ptr || tier == coff_sym_tier::dll_import_thunk)
		{
			pl.import_id = idx;
		}
	});

	// Apply `/ALTERNATENAME:from=to`
	for (auto const &[from_nm, to_nm] : cfg.alternates)
	{
		auto *fs{symtab.find(from_nm)};
		auto *ts{symtab.find(to_nm)};
		if (fs != nullptr && fs->payload.origin == coff_sym_tier::undefined && ts != nullptr)
		{
			fs->payload.origin = ts->payload.origin;
			fs->payload.file_id = ts->payload.file_id;
			fs->payload.sym_idx = ts->payload.sym_idx;
			fs->payload.import_id = ts->payload.import_id;
		}
	}

	// `/OPT:REF` Dead-Section Mark-Sweep & `/OPT:ICF` 128-bit `rapidhash` + `fast_io::operations::parallel_qsort` Folding!
	auto resolve_reloc_target_chunk = [&](coff_obj_file &ref_obj, coff_reloc_rec const &rr) noexcept -> coff_sec_chunk * {
		if (rr.sym_idx >= ref_obj.symbols.size())
		{
			return nullptr;
		}
		auto const &sy{ref_obj.symbols[rr.sym_idx]};
		if (sy.global_slot != nullptr)
		{
			auto const &pl{static_cast<coff_sym_slot_t const *>(sy.global_slot)->payload};
			if ((pl.origin == coff_sym_tier::strong_obj || pl.origin == coff_sym_tier::comdat_or_common) &&
				pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
			{
				auto const &dsy{objects[pl.file_id].symbols[pl.sym_idx]};
				if (dsy.sec_num > 0 && static_cast<::std::size_t>(dsy.sec_num) < objects[pl.file_id].sections.size())
				{
					return __builtin_addressof(objects[pl.file_id].sections[dsy.sec_num]);
				}
			}
			return nullptr;
		}
		if (sy.sec_num > 0 && static_cast<::std::size_t>(sy.sec_num) < ref_obj.sections.size())
		{
			return __builtin_addressof(ref_obj.sections[sy.sec_num]);
		}
		return nullptr;
	};

	if (cfg.opt_ref)
	{
		fld_vec<coff_sec_chunk *> wq{};
		auto enqueue_chunk = [&](coff_sec_chunk *sc) {
			if (sc != nullptr && sc->alive && !sc->comdat_discarded && !sc->gc_visited &&
				sc->name != ".pdata" && !sc->name.starts_with(".pdata$"))
			{
				sc->gc_visited = true;
				wq.push_back(sc);
			}
		};
		auto enqueue_sym_name = [&](::std::string_view nm) {
			if (nm.empty())
			{
				return;
			}
			if (auto *s{symtab.find(nm)}; s != nullptr)
			{
				auto const &pl{s->payload};
				if ((pl.origin == coff_sym_tier::strong_obj || pl.origin == coff_sym_tier::comdat_or_common) &&
					pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
				{
					auto const &dsy{objects[pl.file_id].symbols[pl.sym_idx]};
					if (dsy.sec_num > 0 && static_cast<::std::size_t>(dsy.sec_num) < objects[pl.file_id].sections.size())
					{
						enqueue_chunk(__builtin_addressof(objects[pl.file_id].sections[dsy.sec_num]));
					}
				}
			}
		};

		enqueue_sym_name(cfg.entry_symbol);
		for (::std::string_view ex : cfg.exports)
		{
			enqueue_sym_name(ex);
		}
		for (::std::string_view inc : cfg.force_includes)
		{
			enqueue_sym_name(inc);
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
				if (sc.name.starts_with(".CRT$") || sc.name == ".CRT" ||
					sc.name.starts_with(".tls") || sc.name.starts_with(".gfids") || sc.name.starts_with(".gljmp"))
				{
					enqueue_chunk(__builtin_addressof(sc));
				}
			}
		}

		for (::std::size_t head{}; head < wq.size(); ++head)
		{
			coff_sec_chunk *sc{wq[head]};
			auto &obj{objects[sc->file_id]};
			for (auto const &rr : sc->relocs)
			{
				enqueue_chunk(resolve_reloc_target_chunk(obj, rr));
			}
		}

		// Keep associative `.pdata` (and their referenced `.xdata`) ONLY for live `.text` chunks!
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				auto &sc{obj.sections[si]};
				if (!sc.alive || (sc.name != ".pdata" && !sc.name.starts_with(".pdata$")))
				{
					continue;
				}
				bool target_fn_alive{};
				if (!sc.relocs.empty())
				{
					if (coff_sec_chunk const *fn_sc{resolve_reloc_target_chunk(obj, sc.relocs[0])}; fn_sc != nullptr && fn_sc->gc_visited)
					{
						target_fn_alive = true;
					}
				}
				if (target_fn_alive)
				{
					sc.gc_visited = true;
					::std::size_t const wq_base{wq.size()};
					for (auto const &rr : sc.relocs)
					{
						enqueue_chunk(resolve_reloc_target_chunk(obj, rr));
					}
					for (::std::size_t head{wq_base}; head < wq.size(); ++head)
					{
						coff_sec_chunk *xsc{wq[head]};
						auto &xobj{objects[xsc->file_id]};
						for (auto const &xrr : xsc->relocs)
						{
							enqueue_chunk(resolve_reloc_target_chunk(xobj, xrr));
						}
					}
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

	if (cfg.opt_icf)
	{
		struct icf_coff_cand
		{
			::std::uint64_t h_lo{};
			::std::uint64_t h_hi{};
			coff_sec_chunk *sc{};
		};
		fld_vec<coff_sec_chunk *> icf_secs{};
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				auto &sc{obj.sections[si]};
				if (sc.alive && (sc.characteristics & IMAGE_SCN_LNK_COMDAT_V) != 0u &&
					(sc.characteristics & IMAGE_SCN_MEM_WRITE_V) == 0u &&
					sc.data != nullptr && sc.size >= 4u &&
					sc.name != ".pdata" && !sc.name.starts_with(".pdata$") && !sc.name.starts_with(".CRT"))
				{
					icf_secs.push_back(__builtin_addressof(sc));
				}
			}
		}
		if (icf_secs.size() >= 2u)
		{
			auto reloc_token = [&](coff_obj_file const &obj, coff_reloc_rec const &rr) noexcept -> ::std::uint64_t {
				if (rr.sym_idx >= obj.symbols.size())
				{
					return 0ULL;
				}
				auto const &sy{obj.symbols[rr.sym_idx]};
				if (sy.global_slot != nullptr)
				{
					return static_cast<::std::uint64_t>(reinterpret_cast<::std::uintptr_t>(sy.global_slot)) | 1ULL;
				}
				return (static_cast<::std::uint64_t>(obj.file_id) << 32u) |
					   (static_cast<::std::uint64_t>(static_cast<::std::uint16_t>(sy.sec_num)) << 16u) |
					   (sy.value & 0xFFFFu);
			};

			fld_vec<icf_coff_cand> cands(icf_secs.size());
			pool.parallel_for_index(icf_secs.size(), [&](::std::size_t ci, ::std::size_t) noexcept {
				coff_sec_chunk *sc{icf_secs[ci]};
				auto const &obj{objects[sc->file_id]};
				::std::uint64_t h0{::fast_ld::core::rapid_hash_bytes(sc->data, sc->size, 0xBDD89AA982704029ULL ^ sc->characteristics ^ (static_cast<::std::uint64_t>(sc->align) << 32u))};
				::std::uint64_t h1{::fast_ld::core::rapid_hash_bytes(sc->data, sc->size, 0x6A09E667F3BCC908ULL ^ sc->relocs.size())};
				for (auto const &rr : sc->relocs)
				{
					::std::uint64_t const tok{reloc_token(obj, rr)};
					::std::uint64_t const meta{(static_cast<::std::uint64_t>(rr.vaddr) << 16u) | rr.type};
					h0 = ::fast_ld::core::rapid_hash_bytes(__builtin_addressof(tok), sizeof(tok), h0 ^ meta);
					h1 = ::fast_ld::core::rapid_hash_bytes(__builtin_addressof(meta), sizeof(meta), h1 ^ tok);
				}
				cands[ci] = icf_coff_cand{h0, h1, sc};
			});

			::fast_io::operations::parallel_qsort(pool, cands.begin(), cands.end(), [](icf_coff_cand const &a, icf_coff_cand const &b) noexcept {
				if (a.h_lo != b.h_lo)
				{
					return a.h_lo < b.h_lo;
				}
				if (a.h_hi != b.h_hi)
				{
					return a.h_hi < b.h_hi;
				}
				if (a.sc->file_id != b.sc->file_id)
				{
					return a.sc->file_id < b.sc->file_id;
				}
				return a.sc->sec_idx < b.sc->sec_idx;
			});

			for (::std::size_t i{}; i < cands.size();)
			{
				::std::size_t j{i + 1u};
				while (j < cands.size() && cands[j].h_lo == cands[i].h_lo && cands[j].h_hi == cands[i].h_hi)
				{
					++j;
				}
				if (j - i >= 2u)
				{
					coff_sec_chunk *leader{cands[i].sc};
					auto const &lobj{objects[leader->file_id]};
					for (::std::size_t k{i + 1u}; k < j; ++k)
					{
						coff_sec_chunk *cand{cands[k].sc};
						if (cand->size != leader->size || cand->align > leader->align ||
							cand->relocs.size() != leader->relocs.size() ||
							__builtin_memcmp(cand->data, leader->data, leader->size) != 0)
						{
							continue;
						}
						auto const &cobj{objects[cand->file_id]};
						bool rels_eq{true};
						for (::std::size_t r{}; r != leader->relocs.size(); ++r)
						{
							if (leader->relocs[r].vaddr != cand->relocs[r].vaddr ||
								leader->relocs[r].type != cand->relocs[r].type ||
								reloc_token(lobj, leader->relocs[r]) != reloc_token(cobj, cand->relocs[r]))
							{
								rels_eq = false;
								break;
							}
						}
						if (rels_eq)
						{
							cand->icf_leader = leader;
							cand->alive = false;
						}
					}
				}
				i = j;
			}
		}
	}

	// Scan live relocations to identify needed DLL imports, synthesized jump thunks, and check undefined symbols!
	fld_vec<bool> import_used(dll_imports.size(), false);
	fld_vec<bool> import_needs_code_thunk(dll_imports.size(), false);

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
			for (auto const &rr : sc.relocs)
			{
				if (rr.sym_idx >= obj.symbols.size())
				{
					continue;
				}
				auto const &sy{obj.symbols[rr.sym_idx]};
				if (sy.global_slot == nullptr)
				{
					continue;
				}
				auto *slot{static_cast<coff_sym_slot_t *>(sy.global_slot)};
				auto const &pl{slot->payload};
				if (pl.origin == coff_sym_tier::undefined)
				{
					diag.code = errc::undefined_symbol;
					diag.message = ::fast_io::concat_fast_io(
						"lld-link: undefined symbol: ", slot->name(), " (referenced by ", obj.display_path, ")");
					return diag.code;
				}
				if (pl.origin == coff_sym_tier::dll_import_ptr && pl.import_id < dll_imports.size())
				{
					import_used[pl.import_id] = true;
				}
				else if (pl.origin == coff_sym_tier::dll_import_thunk && pl.import_id < dll_imports.size())
				{
					import_used[pl.import_id] = true;
					import_needs_code_thunk[pl.import_id] = true;
				}
			}
		}
	}

	// Group used DLL imports by DLL name (case-insensitive) for `.idata` (Import Directory + ILT + IAT + Hint/Name)!
	struct dll_import_group
	{
		::std::string_view dll_name{};
		fld_vec<::std::uint32_t> import_ids{};
		::std::uint32_t ilt_rva{};
		::std::uint32_t iat_rva{};
		::std::uint32_t dll_name_rva{};
	};
	fld_vec<dll_import_group> dll_groups{};
	fld_vec<::std::uint32_t> thunk_import_ids{};
	for (::std::uint32_t ii{}; ii != dll_imports.size(); ++ii)
	{
		if (!import_used[ii])
		{
			continue;
		}
		if (import_needs_code_thunk[ii])
		{
			thunk_import_ids.push_back(ii);
		}
		bool placed{};
		for (auto &g : dll_groups)
		{
			if (iequals(g.dll_name, dll_imports[ii].dll_name))
			{
				g.import_ids.push_back(ii);
				placed = true;
				break;
			}
		}
		if (!placed)
		{
			dll_import_group ng{};
			ng.dll_name = dll_imports[ii].dll_name;
			ng.import_ids.push_back(ii);
			dll_groups.push_back(::std::move(ng));
		}
	}

	// ========================================================================
	// Layout PE32 / PE32+ Sections:
	//   1. `.text`  (input code sections + DLL jump thunks!)
	//   2. `.rdata` (input read-only data + `.idata` Import Tables + `.edata` Export Table!)
	//   3. `.data`  (input writable data + `.bss` + COFF common symbols!)
	//   4. `.pdata` (x64 / ARM64 SEH exception directory if present)
	//   5. `.reloc` (page-grouped `IMAGE_BASE_RELOCATION` blocks for ASLR!)
	// ========================================================================
	constexpr ::std::uint32_t sect_align{0x1000u};
	constexpr ::std::uint32_t file_align{0x200u};
	::std::size_t const word_sz{is_64 ? 8u : 4u};
	::std::size_t const thunk_entry_sz{(cfg.machine == coff_machine_kind::arm64) ? 12u : 6u};

	fld_vec<coff_sec_chunk *> text_chunks{};
	fld_vec<coff_sec_chunk *> rdata_chunks{};
	fld_vec<coff_sec_chunk *> data_init_chunks{};
	fld_vec<coff_sec_chunk *> data_bss_chunks{};
	fld_vec<coff_sec_chunk *> pdata_chunks{};

	// Sort `$` grouped sections (e.g. `.CRT$XCA`, `.CRT$XCU`, `.CRT$XCZ`, `.rdata$zzz`) lexicographically by full name!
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
			if (sc.name == ".pdata" || sc.name.starts_with(".pdata$"))
			{
				pdata_chunks.push_back(__builtin_addressof(sc));
			}
			else if ((sc.characteristics & IMAGE_SCN_MEM_EXECUTE_V) != 0u || (sc.characteristics & IMAGE_SCN_CNT_CODE_V) != 0u)
			{
				text_chunks.push_back(__builtin_addressof(sc));
			}
			else if ((sc.characteristics & IMAGE_SCN_MEM_WRITE_V) == 0u)
			{
				rdata_chunks.push_back(__builtin_addressof(sc));
			}
			else if ((sc.characteristics & IMAGE_SCN_CNT_UNINITIALIZED_DATA_V) != 0u && sc.data == nullptr)
			{
				data_bss_chunks.push_back(__builtin_addressof(sc));
			}
			else
			{
				data_init_chunks.push_back(__builtin_addressof(sc));
			}
		}
	}

	auto sort_dollar_sections = [&](fld_vec<coff_sec_chunk *> &vec, bool skip_func_text_comdat) {
		if (vec.size() <= 1u)
		{
			return;
		}
		bool need_sort{};
		for (coff_sec_chunk const *sc : vec)
		{
			if (sc->name.find('$') != ::std::string_view::npos)
			{
				if (skip_func_text_comdat && sc->name.starts_with(".text$"))
				{
					continue;
				}
				need_sort = true;
				break;
			}
		}
		if (!need_sort)
		{
			return;
		}
		::fast_io::operations::parallel_timsort(pool, vec.begin(), vec.end(), [](coff_sec_chunk const *a, coff_sec_chunk const *b) noexcept {
			if (a->name != b->name)
			{
				return a->name < b->name;
			}
			if (a->file_id != b->file_id)
			{
				return a->file_id < b->file_id;
			}
			return a->sec_idx < b->sec_idx;
		});
	};
	sort_dollar_sections(text_chunks, true);
	sort_dollar_sections(rdata_chunks, false);
	sort_dollar_sections(data_init_chunks, false);

	struct pe_out_sec
	{
		char name[8]{};
		::std::uint32_t rva{};
		::std::uint32_t vsize{};
		::std::uint32_t raw_off{};
		::std::uint32_t raw_size{};
		::std::uint32_t characteristics{};
	};
	fld_vec<pe_out_sec> pe_secs{};
	::std::uint32_t cur_rva{sect_align};

	// 1. `.text`
	::std::uint32_t text_rva{cur_rva};
	::std::uint32_t text_off{};
	for (coff_sec_chunk *sc : text_chunks)
	{
		text_off = static_cast<::std::uint32_t>(::fast_ld::core::align_up(text_off, sc->align));
		sc->out_rva = text_rva + text_off;
		text_off += sc->size;
	}
	text_off = static_cast<::std::uint32_t>(::fast_ld::core::align_up(text_off, 4u));
	::std::uint32_t const thunks_base_off_in_text{text_off};
	for (::std::size_t ti{}; ti != thunk_import_ids.size(); ++ti)
	{
		dll_imports[thunk_import_ids[ti]].thunk_rva = text_rva + thunks_base_off_in_text + static_cast<::std::uint32_t>(ti * thunk_entry_sz);
		text_off += static_cast<::std::uint32_t>(thunk_entry_sz);
	}
	if (text_off == 0u)
	{
		text_off = 1u; // Keep at least `.text` section valid
	}
	{
		pe_out_sec ts{};
		__builtin_memcpy(ts.name, ".text\0\0\0", 8u);
		ts.rva = text_rva;
		ts.vsize = text_off;
		ts.raw_size = static_cast<::std::uint32_t>(::fast_ld::core::align_up(text_off, file_align));
		ts.characteristics = IMAGE_SCN_CNT_CODE_V | IMAGE_SCN_MEM_EXECUTE_V | IMAGE_SCN_MEM_READ_V;
		pe_secs.push_back(ts);
		cur_rva += static_cast<::std::uint32_t>(::fast_ld::core::align_up(text_off, sect_align));
	}

	// 2. `.rdata` (user `.rdata` + `.idata` IAT/ImportDir/ILT/HintNames + `.edata` Exports!)
	::std::uint32_t const rdata_rva{cur_rva};
	::std::uint32_t rdata_off{};
	for (coff_sec_chunk *sc : rdata_chunks)
	{
		rdata_off = static_cast<::std::uint32_t>(::fast_ld::core::align_up(rdata_off, sc->align));
		sc->out_rva = rdata_rva + rdata_off;
		rdata_off += sc->size;
	}

	// Layout `.idata` inside `.rdata`:
	::std::uint32_t iat_dir_rva{};
	::std::uint32_t iat_dir_size{};
	::std::uint32_t import_dir_rva{};
	::std::uint32_t import_dir_size{};
	fld_vec<::std::byte> idata_blob{};
	::std::uint32_t idata_off_in_rdata{};

	if (!dll_groups.empty())
	{
		rdata_off = static_cast<::std::uint32_t>(::fast_ld::core::align_up(rdata_off, word_sz));
		idata_off_in_rdata = rdata_off;
		::std::uint32_t const idata_base_rva{rdata_rva + idata_off_in_rdata};

		// Sub-region A: IAT arrays (each group followed by 1 null word terminator!)
		::std::uint32_t rel_cursor{};
		iat_dir_rva = idata_base_rva;
		for (auto &g : dll_groups)
		{
			g.iat_rva = idata_base_rva + rel_cursor;
			for (::std::uint32_t ii : g.import_ids)
			{
				dll_imports[ii].iat_rva = idata_base_rva + rel_cursor;
				rel_cursor += static_cast<::std::uint32_t>(word_sz);
			}
			rel_cursor += static_cast<::std::uint32_t>(word_sz); // null terminator
		}
		iat_dir_size = rel_cursor;

		// Sub-region B: `IMAGE_IMPORT_DESCRIPTOR` array (`(dll_groups.size() + 1) * 20` bytes)
		import_dir_rva = idata_base_rva + rel_cursor;
		import_dir_size = static_cast<::std::uint32_t>((dll_groups.size() + 1u) * 20u);
		::std::uint32_t const desc_rel_off{rel_cursor};
		rel_cursor += import_dir_size;

		// Sub-region C: ILT arrays
		rel_cursor = static_cast<::std::uint32_t>(::fast_ld::core::align_up(rel_cursor, word_sz));
		for (auto &g : dll_groups)
		{
			g.ilt_rva = idata_base_rva + rel_cursor;
			rel_cursor += static_cast<::std::uint32_t>((g.import_ids.size() + 1u) * word_sz);
		}

		// Sub-region D: Hint/Name entries & DLL name strings
		fld_vec<::std::uint32_t> imp_hint_name_rva(dll_imports.size(), 0u);
		for (auto &g : dll_groups)
		{
			for (::std::uint32_t ii : g.import_ids)
			{
				auto const &imp{dll_imports[ii]};
				if (!imp.is_by_ordinal)
				{
					rel_cursor = static_cast<::std::uint32_t>(::fast_ld::core::align_up(rel_cursor, 2u));
					imp_hint_name_rva[ii] = idata_base_rva + rel_cursor;
					rel_cursor += static_cast<::std::uint32_t>(2u + imp.import_by_name.size() + 1u);
					if ((rel_cursor & 1u) != 0u)
					{
						++rel_cursor;
					}
				}
			}
			g.dll_name_rva = idata_base_rva + rel_cursor;
			rel_cursor += static_cast<::std::uint32_t>(g.dll_name.size() + 1u);
		}

		// Materialize `idata_blob`!
		idata_blob.resize(rel_cursor);
		__builtin_memset(idata_blob.data(), 0, rel_cursor);

		for (::std::size_t gi{}; gi != dll_groups.size(); ++gi)
		{
			auto const &g{dll_groups[gi]};
			// Write descriptor `gi`
			::std::byte *dp{idata_blob.data() + desc_rel_off + gi * 20u};
			::fast_ld::core::write_le<::std::uint32_t>(dp + 0u, g.ilt_rva);
			::fast_ld::core::write_le<::std::uint32_t>(dp + 12u, g.dll_name_rva);
			::fast_ld::core::write_le<::std::uint32_t>(dp + 16u, g.iat_rva);

			// Write DLL name string
			__builtin_memcpy(idata_blob.data() + (g.dll_name_rva - idata_base_rva), g.dll_name.data(), g.dll_name.size());

			// Write ILT & IAT entries + Hint/Name
			for (::std::size_t ki{}; ki != g.import_ids.size(); ++ki)
			{
				::std::uint32_t const ii{g.import_ids[ki]};
				auto const &imp{dll_imports[ii]};
				::std::uint64_t entry_val{};
				if (imp.is_by_ordinal)
				{
					entry_val = (is_64 ? (1ULL << 63u) : (1ULL << 31u)) | imp.hint_or_ordinal;
				}
				else
				{
					entry_val = imp_hint_name_rva[ii];
					::std::byte *hp{idata_blob.data() + (imp_hint_name_rva[ii] - idata_base_rva)};
					::fast_ld::core::write_le<::std::uint16_t>(hp, imp.hint_or_ordinal);
					__builtin_memcpy(hp + 2u, imp.import_by_name.data(), imp.import_by_name.size());
				}
				::std::byte *iat_p{idata_blob.data() + (g.iat_rva - idata_base_rva) + ki * word_sz};
				::std::byte *ilt_p{idata_blob.data() + (g.ilt_rva - idata_base_rva) + ki * word_sz};
				if (is_64)
				{
					::fast_ld::core::write_le<::std::uint64_t>(iat_p, entry_val);
					::fast_ld::core::write_le<::std::uint64_t>(ilt_p, entry_val);
				}
				else
				{
					::fast_ld::core::write_le<::std::uint32_t>(iat_p, static_cast<::std::uint32_t>(entry_val));
					::fast_ld::core::write_le<::std::uint32_t>(ilt_p, static_cast<::std::uint32_t>(entry_val));
				}
			}
		}
		rdata_off += rel_cursor;
	}

	// Reserve `.edata` space inside `.rdata` if `cfg.exports` is non-empty!
	::std::uint32_t export_dir_rva{};
	::std::uint32_t export_dir_size{};
	::std::uint32_t edata_off_in_rdata{};
	fld_vec<::std::string_view> sorted_exports{cfg.exports};
	::fast_io::operations::parallel_qsort(pool, sorted_exports.begin(), sorted_exports.end());
	sorted_exports.erase(::std::unique(sorted_exports.begin(), sorted_exports.end()), sorted_exports.end());

	auto const [_, out_dll_base]{::fast_ld::core::split_parent_and_filename(cfg.output_path)};
	if (!sorted_exports.empty())
	{
		rdata_off = static_cast<::std::uint32_t>(::fast_ld::core::align_up(rdata_off, 4u));
		edata_off_in_rdata = rdata_off;
		export_dir_rva = rdata_rva + edata_off_in_rdata;
		::std::size_t const n{sorted_exports.size()};
		::std::size_t sz{40u + n * 4u + n * 4u + n * 2u + out_dll_base.size() + 1u};
		for (::std::string_view ex : sorted_exports)
		{
			sz += ex.size() + 1u;
		}
		export_dir_size = static_cast<::std::uint32_t>(sz);
		rdata_off += export_dir_size;
	}

	::std::uint32_t rdata_pe_idx{0xFFFFFFFFu};
	if (rdata_off != 0u)
	{
		pe_out_sec rs{};
		__builtin_memcpy(rs.name, ".rdata\0\0", 8u);
		rs.rva = rdata_rva;
		rs.vsize = rdata_off;
		rs.raw_size = static_cast<::std::uint32_t>(::fast_ld::core::align_up(rdata_off, file_align));
		rs.characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA_V | IMAGE_SCN_MEM_READ_V;
		rdata_pe_idx = static_cast<::std::uint32_t>(pe_secs.size());
		pe_secs.push_back(rs);
		cur_rva += static_cast<::std::uint32_t>(::fast_ld::core::align_up(rdata_off, sect_align));
	}

	// 3. `.data` (initialized `.data` + `.bss` + COFF common symbols!)
	::std::uint32_t const data_rva{cur_rva};
	::std::uint32_t data_init_sz{};
	for (coff_sec_chunk *sc : data_init_chunks)
	{
		data_init_sz = static_cast<::std::uint32_t>(::fast_ld::core::align_up(data_init_sz, sc->align));
		sc->out_rva = data_rva + data_init_sz;
		data_init_sz += sc->size;
	}
	::std::uint32_t data_total_vsz{data_init_sz};
	for (coff_sec_chunk *sc : data_bss_chunks)
	{
		data_total_vsz = static_cast<::std::uint32_t>(::fast_ld::core::align_up(data_total_vsz, sc->align));
		sc->out_rva = data_rva + data_total_vsz;
		data_total_vsz += sc->size;
	}
	symtab.for_each_occupied([&](coff_sym_slot_t &s) {
		::std::uint32_t const csz{s.payload.common_size.load(::std::memory_order_relaxed)};
		if (s.payload.origin == coff_sym_tier::comdat_or_common && csz != 0u)
		{
			auto const &obj{objects[s.payload.file_id]};
			if (obj.symbols[s.payload.sym_idx].sec_num == 0)
			{
				data_total_vsz = static_cast<::std::uint32_t>(::fast_ld::core::align_up(data_total_vsz, 16u));
				s.payload.final_rva = data_rva + data_total_vsz;
				data_total_vsz += csz;
			}
		}
	});
	[[maybe_unused]] ::std::uint32_t data_pe_idx{0xFFFFFFFFu};
	if (data_total_vsz != 0u)
	{
		pe_out_sec ds{};
		__builtin_memcpy(ds.name, ".data\0\0\0", 8u);
		ds.rva = data_rva;
		ds.vsize = data_total_vsz;
		ds.raw_size = (data_init_sz != 0u) ? static_cast<::std::uint32_t>(::fast_ld::core::align_up(data_init_sz, file_align)) : 0u;
		ds.characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA_V | IMAGE_SCN_MEM_READ_V | IMAGE_SCN_MEM_WRITE_V;
		data_pe_idx = static_cast<::std::uint32_t>(pe_secs.size());
		pe_secs.push_back(ds);
		cur_rva += static_cast<::std::uint32_t>(::fast_ld::core::align_up(data_total_vsz, sect_align));
	}

	// 4. `.pdata` (x64 / ARM64 SEH unwind directory!)
	::std::uint32_t pdata_rva{};
	::std::uint32_t pdata_sz{};
	[[maybe_unused]] ::std::uint32_t pdata_pe_idx{0xFFFFFFFFu};
	if (!pdata_chunks.empty())
	{
		pdata_rva = cur_rva;
		for (coff_sec_chunk *sc : pdata_chunks)
		{
			pdata_sz = static_cast<::std::uint32_t>(::fast_ld::core::align_up(pdata_sz, 4u));
			sc->out_rva = pdata_rva + pdata_sz;
			pdata_sz += sc->size;
		}
		pe_out_sec ps{};
		__builtin_memcpy(ps.name, ".pdata\0\0", 8u);
		ps.rva = pdata_rva;
		ps.vsize = pdata_sz;
		ps.raw_size = static_cast<::std::uint32_t>(::fast_ld::core::align_up(pdata_sz, file_align));
		ps.characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA_V | IMAGE_SCN_MEM_READ_V;
		pdata_pe_idx = static_cast<::std::uint32_t>(pe_secs.size());
		pe_secs.push_back(ps);
		cur_rva += static_cast<::std::uint32_t>(::fast_ld::core::align_up(pdata_sz, sect_align));
	}

	// Propagate leader `out_rva` to any `/OPT:ICF` folded COMDAT sections before finalizing symbol RVAs!
	if (cfg.opt_icf)
	{
		pool.parallel_for_index(objects.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
			auto &obj{objects[oi]};
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				return;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				auto &sc{obj.sections[si]};
				if (sc.icf_leader != nullptr)
				{
					sc.out_rva = sc.icf_leader->out_rva;
				}
			}
		});
	}

	// Finalize all Global Symbol RVAs!
	symtab.for_each_occupied([&](coff_sym_slot_t &s) {
		auto &pl{s.payload};
		if (pl.origin == coff_sym_tier::strong_obj || pl.origin == coff_sym_tier::comdat_or_common)
		{
			if (pl.file_id < objects.size() && pl.sym_idx < objects[pl.file_id].symbols.size())
			{
				auto const &sy{objects[pl.file_id].symbols[pl.sym_idx]};
				if (sy.sec_num > 0 && static_cast<::std::size_t>(sy.sec_num) < objects[pl.file_id].sections.size())
				{
					pl.final_rva = objects[pl.file_id].sections[sy.sec_num].out_rva + sy.value;
				}
				else if (sy.sec_num == -1)
				{
					pl.final_rva = sy.value;
				}
			}
		}
		else if (pl.origin == coff_sym_tier::dll_import_ptr && pl.import_id < dll_imports.size())
		{
			pl.final_rva = dll_imports[pl.import_id].iat_rva;
		}
		else if (pl.origin == coff_sym_tier::dll_import_thunk && pl.import_id < dll_imports.size())
		{
			pl.final_rva = dll_imports[pl.import_id].thunk_rva;
		}
	});
	// Resolve weak externals now that target default symbols have final RVAs:
	symtab.for_each_occupied([&](coff_sym_slot_t &s) {
		auto &pl{s.payload};
		if (pl.origin == coff_sym_tier::weak_alias && pl.file_id < objects.size())
		{
			auto const &obj{objects[pl.file_id]};
			auto const &sy{obj.symbols[pl.sym_idx]};
			if (sy.weak_default_sym < obj.symbols.size())
			{
				auto const &def_sy{obj.symbols[sy.weak_default_sym]};
				if (def_sy.global_slot != nullptr)
				{
					pl.final_rva = static_cast<coff_sym_slot_t const *>(def_sy.global_slot)->payload.final_rva;
				}
				else if (def_sy.sec_num > 0 && static_cast<::std::size_t>(def_sy.sec_num) < obj.sections.size())
				{
					pl.final_rva = obj.sections[def_sy.sec_num].out_rva + def_sy.value;
				}
			}
		}
	});

	// Pre-bake Direct-Wire L1-Resident `sym_rva_lut` per live COFF object in parallel across 32 threads!
	pool.parallel_for_index(objects.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		auto &obj{objects[oi]};
		if (!obj.alive.load(::std::memory_order_relaxed) || obj.symbols.empty())
		{
			return;
		}
		obj.sym_rva_lut.resize(obj.symbols.size(), 0u);
		for (::std::size_t si{}; si != obj.symbols.size(); ++si)
		{
			auto const &sy{obj.symbols[si]};
			if (!sy.valid)
			{
				continue;
			}
			if (sy.global_slot != nullptr)
			{
				obj.sym_rva_lut[si] = static_cast<coff_sym_slot_t const *>(sy.global_slot)->payload.final_rva;
			}
			else if (sy.sec_num > 0 && static_cast<::std::size_t>(sy.sec_num) < obj.sections.size())
			{
				obj.sym_rva_lut[si] = obj.sections[sy.sec_num].out_rva + sy.value;
			}
			else
			{
				obj.sym_rva_lut[si] = sy.value;
			}
		}
	});

	// 5. Build `.reloc` Base Relocation Table (packed 64-bit `(rva << 16) | type` sorted via `fast_io::operations::parallel_timsort`!)
	fld_vec<::std::uint64_t> base_relocs{};
	if (!is_64)
	{
		for (::std::uint32_t ii : thunk_import_ids)
		{
			base_relocs.push_back((static_cast<::std::uint64_t>(dll_imports[ii].thunk_rva + 2u) << 16u) | 3ULL);
		}
	}
	for (auto const &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
		{
			auto const &sc{obj.sections[si]};
			if (!sc.alive || sc.out_rva == 0u)
			{
				continue;
			}
			for (auto const &rr : sc.relocs)
			{
				if (cfg.machine == coff_machine_kind::amd64 && rr.type == IMAGE_REL_AMD64_ADDR64_V)
				{
					base_relocs.push_back((static_cast<::std::uint64_t>(sc.out_rva + rr.vaddr) << 16u) | 10ULL);
				}
				else if (cfg.machine == coff_machine_kind::arm64 && rr.type == IMAGE_REL_ARM64_ADDR64_V)
				{
					base_relocs.push_back((static_cast<::std::uint64_t>(sc.out_rva + rr.vaddr) << 16u) | 10ULL);
				}
				else if (cfg.machine == coff_machine_kind::i386 && rr.type == IMAGE_REL_I386_DIR32_V)
				{
					base_relocs.push_back((static_cast<::std::uint64_t>(sc.out_rva + rr.vaddr) << 16u) | 3ULL);
				}
			}
		}
	}
	if (base_relocs.size() > 1u)
	{
		::fast_io::operations::parallel_timsort(pool, base_relocs.begin(), base_relocs.end());
	}

	fld_vec<::std::byte> reloc_blob{};
	for (::std::size_t i{}; i < base_relocs.size();)
	{
		::std::uint32_t const page_rva{static_cast<::std::uint32_t>(base_relocs[i] >> 16u) & ~0xFFFu};
		::std::size_t j{i};
		while (j < base_relocs.size() && (static_cast<::std::uint32_t>(base_relocs[j] >> 16u) & ~0xFFFu) == page_rva)
		{
			++j;
		}
		::std::size_t const cnt{j - i};
		::std::size_t const padded_cnt{(cnt & 1u) != 0u ? (cnt + 1u) : cnt};
		::std::uint32_t const blk_sz{static_cast<::std::uint32_t>(8u + padded_cnt * 2u)};
		::std::size_t const off{reloc_blob.size()};
		reloc_blob.resize(off + blk_sz);
		__builtin_memset(reloc_blob.data() + off, 0, blk_sz);
		::fast_ld::core::write_le<::std::uint32_t>(reloc_blob.data() + off + 0u, page_rva);
		::fast_ld::core::write_le<::std::uint32_t>(reloc_blob.data() + off + 4u, blk_sz);
		for (::std::size_t k{}; k != cnt; ++k)
		{
			::std::uint32_t const rva_k{static_cast<::std::uint32_t>(base_relocs[i + k] >> 16u)};
			::std::uint16_t const ty_k{static_cast<::std::uint16_t>(base_relocs[i + k] & 0xFFFFu)};
			::std::uint16_t const entry{static_cast<::std::uint16_t>((ty_k << 12u) | (rva_k & 0xFFFu))};
			::fast_ld::core::write_le<::std::uint16_t>(reloc_blob.data() + off + 8u + k * 2u, entry);
		}
		i = j;
	}
	// Notice Windows 11 loader expects `.reloc` directory even when 0 relocs if `DYNAMIC_BASE` is set on a DLL (emit 1 dummy empty page block if needed):
	if (reloc_blob.empty() && cfg.dynamic_base)
	{
		reloc_blob.resize(12u);
		__builtin_memset(reloc_blob.data(), 0, 12u);
		::fast_ld::core::write_le<::std::uint32_t>(reloc_blob.data() + 0u, text_rva);
		::fast_ld::core::write_le<::std::uint32_t>(reloc_blob.data() + 4u, 12u);
	}

	::std::uint32_t reloc_dir_rva{};
	::std::uint32_t reloc_dir_size{};
	::std::uint32_t reloc_pe_idx{0xFFFFFFFFu};
	if (!reloc_blob.empty())
	{
		reloc_dir_rva = cur_rva;
		reloc_dir_size = static_cast<::std::uint32_t>(reloc_blob.size());
		pe_out_sec rls{};
		__builtin_memcpy(rls.name, ".reloc\0\0", 8u);
		rls.rva = reloc_dir_rva;
		rls.vsize = reloc_dir_size;
		rls.raw_size = static_cast<::std::uint32_t>(::fast_ld::core::align_up(reloc_dir_size, file_align));
		rls.characteristics = IMAGE_SCN_CNT_INITIALIZED_DATA_V | IMAGE_SCN_MEM_DISCARDABLE_V | IMAGE_SCN_MEM_READ_V;
		reloc_pe_idx = static_cast<::std::uint32_t>(pe_secs.size());
		pe_secs.push_back(rls);
		cur_rva += static_cast<::std::uint32_t>(::fast_ld::core::align_up(reloc_dir_size, sect_align));
	}

	::std::uint32_t const size_of_image{cur_rva};

	// Compute file offsets of PE headers & sections!
	::std::uint32_t const opt_hdr_sz{is_64 ? 240u : 224u};
	::std::uint32_t const headers_unaligned{
		64u /* DOS hdr */ + 4u /* PE\0\0 */ + 20u /* FileHdr */ + opt_hdr_sz +
		static_cast<::std::uint32_t>(pe_secs.size() * sizeof(CoffSectionHeader))};
	::std::uint32_t const size_of_headers{
		static_cast<::std::uint32_t>(::fast_ld::core::align_up(headers_unaligned, file_align))};

	::std::uint32_t cur_raw_off{size_of_headers};
	for (auto &ps : pe_secs)
	{
		if (ps.raw_size != 0u)
		{
			ps.raw_off = cur_raw_off;
			cur_raw_off += ps.raw_size;
		}
	}
	::std::size_t const total_pe_file_bytes{cur_raw_off};

	// Resolve Entry Point RVA!
	::std::uint32_t entry_rva{};
	if (!cfg.entry_symbol.empty())
	{
		if (auto *es{symtab.find(cfg.entry_symbol)}; es != nullptr && es->payload.origin != coff_sym_tier::undefined)
		{
			entry_rva = es->payload.final_rva;
		}
		else if (!cfg.is_dll)
		{
			diag.code = errc::undefined_symbol;
			diag.message = ::fast_io::concat_fast_io("lld-link: entry point must be defined: ", cfg.entry_symbol);
			return diag.code;
		}
	}

	// ========================================================================
	// Scatter-Write PE32/PE32+ Binary, Patch Relocations in Parallel, & Commit!
	// ========================================================================
#if defined(__cpp_exceptions)
	try
#endif
	{
		::fast_ld::core::transactional_output_file out{cfg.output_path, total_pe_file_bytes, true};
		::std::byte *base{out.data()};
		__builtin_memset(base, 0, total_pe_file_bytes);

		// 1. Write DOS Header (`MZ` + `e_lfanew = 64`) & `"PE\0\0"`
		base[0] = ::std::byte{'M'};
		base[1] = ::std::byte{'Z'};
		::fast_ld::core::write_le<::std::uint32_t>(base + 60u, 64u);
		__builtin_memcpy(base + 64u, "PE\0\0", 4u);

		// 2. Write `CoffFileHeader`
		auto *fh{reinterpret_cast<CoffFileHeader *>(base + 68u)};
		fh->Machine = static_cast<::std::uint16_t>(cfg.machine);
		fh->NumberOfSections = static_cast<::std::uint16_t>(pe_secs.size());
		fh->TimeDateStamp = 0u; // Deterministic reproducible PE builds!
		fh->SizeOfOptionalHeader = static_cast<::std::uint16_t>(opt_hdr_sz);
		::std::uint16_t file_chars{0x0002u}; // IMAGE_FILE_EXECUTABLE_IMAGE
		if (is_64)
		{
			file_chars |= 0x0020u; // IMAGE_FILE_LARGE_ADDRESS_AWARE
		}
		else
		{
			file_chars |= 0x0100u; // IMAGE_FILE_32BIT_MACHINE
			if (cfg.large_address_aware)
			{
				file_chars |= 0x0020u;
			}
		}
		if (cfg.is_dll)
		{
			file_chars |= 0x2000u; // IMAGE_FILE_DLL
		}
		fh->Characteristics = file_chars;

		// 3. Write `IMAGE_OPTIONAL_HEADER64` (`0x20B`) or `IMAGE_OPTIONAL_HEADER32` (`0x10B`)
		::std::byte *opt{base + 88u};
		::fast_ld::core::write_le<::std::uint16_t>(opt + 0u, is_64 ? 0x020Bu : 0x010Bu);
		opt[2] = ::std::byte{14u}; // MajorLinkerVersion
		opt[3] = ::std::byte{0u};
		::fast_ld::core::write_le<::std::uint32_t>(opt + 4u, pe_secs[0].raw_size); // SizeOfCode
		::std::uint32_t init_data_total{};
		for (::std::size_t si{1u}; si < pe_secs.size(); ++si)
		{
			init_data_total += pe_secs[si].raw_size;
		}
		::fast_ld::core::write_le<::std::uint32_t>(opt + 8u, init_data_total);
		::fast_ld::core::write_le<::std::uint32_t>(opt + 16u, entry_rva);
		::fast_ld::core::write_le<::std::uint32_t>(opt + 20u, text_rva);

		::std::uint16_t dll_chars{};
		if (cfg.dynamic_base)
		{
			dll_chars |= 0x0040u; // DYNAMIC_BASE
			if (is_64)
			{
				dll_chars |= 0x0020u; // HIGH_ENTROPY_VA
			}
		}
		if (cfg.nx_compat)
		{
			dll_chars |= 0x0100u; // NX_COMPAT
		}
		if (cfg.subsystem != pe_subsystem_kind::efi_application)
		{
			dll_chars |= 0x8000u; // TERMINAL_SERVER_AWARE
		}

		::std::byte *ddir{};
		if (is_64)
		{
			::fast_ld::core::write_le<::std::uint64_t>(opt + 24u, cfg.image_base);
			::fast_ld::core::write_le<::std::uint32_t>(opt + 32u, sect_align);
			::fast_ld::core::write_le<::std::uint32_t>(opt + 36u, file_align);
			::fast_ld::core::write_le<::std::uint16_t>(opt + 40u, 6u); // MajorOperatingSystemVersion (Win Vista..Win 11)
			::fast_ld::core::write_le<::std::uint16_t>(opt + 48u, 6u); // MajorSubsystemVersion
			::fast_ld::core::write_le<::std::uint32_t>(opt + 56u, size_of_image);
			::fast_ld::core::write_le<::std::uint32_t>(opt + 60u, size_of_headers);
			::fast_ld::core::write_le<::std::uint16_t>(opt + 68u, static_cast<::std::uint16_t>(cfg.subsystem));
			::fast_ld::core::write_le<::std::uint16_t>(opt + 70u, dll_chars);
			::fast_ld::core::write_le<::std::uint64_t>(opt + 72u, cfg.stack_reserve);
			::fast_ld::core::write_le<::std::uint64_t>(opt + 80u, cfg.stack_commit);
			::fast_ld::core::write_le<::std::uint64_t>(opt + 88u, cfg.heap_reserve);
			::fast_ld::core::write_le<::std::uint64_t>(opt + 96u, cfg.heap_commit);
			::fast_ld::core::write_le<::std::uint32_t>(opt + 108u, 16u); // NumberOfRvaAndSizes
			ddir = opt + 112u;
		}
		else
		{
			::fast_ld::core::write_le<::std::uint32_t>(opt + 24u, rdata_pe_idx != 0xFFFFFFFFu ? rdata_rva : text_rva); // BaseOfData
			::fast_ld::core::write_le<::std::uint32_t>(opt + 28u, static_cast<::std::uint32_t>(cfg.image_base));
			::fast_ld::core::write_le<::std::uint32_t>(opt + 32u, sect_align);
			::fast_ld::core::write_le<::std::uint32_t>(opt + 36u, file_align);
			::fast_ld::core::write_le<::std::uint16_t>(opt + 40u, 6u);
			::fast_ld::core::write_le<::std::uint16_t>(opt + 48u, 6u);
			::fast_ld::core::write_le<::std::uint32_t>(opt + 56u, size_of_image);
			::fast_ld::core::write_le<::std::uint32_t>(opt + 60u, size_of_headers);
			::fast_ld::core::write_le<::std::uint16_t>(opt + 68u, static_cast<::std::uint16_t>(cfg.subsystem));
			::fast_ld::core::write_le<::std::uint16_t>(opt + 70u, dll_chars);
			::fast_ld::core::write_le<::std::uint32_t>(opt + 72u, static_cast<::std::uint32_t>(cfg.stack_reserve));
			::fast_ld::core::write_le<::std::uint32_t>(opt + 76u, static_cast<::std::uint32_t>(cfg.stack_commit));
			::fast_ld::core::write_le<::std::uint32_t>(opt + 80u, static_cast<::std::uint32_t>(cfg.heap_reserve));
			::fast_ld::core::write_le<::std::uint32_t>(opt + 84u, static_cast<::std::uint32_t>(cfg.heap_commit));
			::fast_ld::core::write_le<::std::uint32_t>(opt + 92u, 16u);
			ddir = opt + 96u;
		}

		// Populate Data Directories (`0`=EXPORT, `1`=IMPORT, `3`=EXCEPTION/.pdata, `5`=BASERELOC, `12`=IAT):
		auto set_ddir = [&](unsigned idx, ::std::uint32_t rva, ::std::uint32_t sz) noexcept {
			::fast_ld::core::write_le<::std::uint32_t>(ddir + idx * 8u + 0u, rva);
			::fast_ld::core::write_le<::std::uint32_t>(ddir + idx * 8u + 4u, sz);
		};
		if (export_dir_size != 0u)
		{
			set_ddir(0u, export_dir_rva, export_dir_size);
		}
		if (import_dir_size != 0u)
		{
			set_ddir(1u, import_dir_rva, import_dir_size);
		}
		if (pdata_sz != 0u)
		{
			set_ddir(3u, pdata_rva, pdata_sz);
		}
		if (reloc_dir_size != 0u)
		{
			set_ddir(5u, reloc_dir_rva, reloc_dir_size);
		}
		if (iat_dir_size != 0u)
		{
			set_ddir(12u, iat_dir_rva, iat_dir_size);
		}

		// 4. Write Section Headers
		auto *sh_dst{reinterpret_cast<CoffSectionHeader *>(opt + opt_hdr_sz)};
		for (::std::size_t i{}; i != pe_secs.size(); ++i)
		{
			__builtin_memcpy(sh_dst[i].Name, pe_secs[i].name, 8u);
			sh_dst[i].VirtualSize = pe_secs[i].vsize;
			sh_dst[i].VirtualAddress = pe_secs[i].rva;
			sh_dst[i].SizeOfRawData = pe_secs[i].raw_size;
			sh_dst[i].PointerToRawData = pe_secs[i].raw_off;
			sh_dst[i].Characteristics = pe_secs[i].characteristics;
		}

		// Map RVA -> output buffer pointer helper:
		auto rva_to_ptr = [&](::std::uint32_t rva) noexcept -> ::std::byte * {
			for (auto const &ps : pe_secs)
			{
				if (ps.raw_size != 0u && rva >= ps.rva && rva < ps.rva + ps.raw_size)
				{
					return base + ps.raw_off + (rva - ps.rva);
				}
			}
			return nullptr;
		};

		// 5. Write DLL indirect jump thunks in `.text`!
		for (::std::uint32_t ii : thunk_import_ids)
		{
			auto const &imp{dll_imports[ii]};
			::std::byte *tp{rva_to_ptr(imp.thunk_rva)};
			if (tp == nullptr)
			{
				continue;
			}
			if (cfg.machine == coff_machine_kind::amd64)
			{
				// jmp qword ptr [rip + disp32]: FF 25 <iat_rva - (thunk_rva + 6)>
				tp[0] = ::std::byte{0xFFu};
				tp[1] = ::std::byte{0x25u};
				::fast_ld::core::write_le<::std::int32_t>(
					tp + 2u, static_cast<::std::int32_t>(imp.iat_rva) - static_cast<::std::int32_t>(imp.thunk_rva + 6u));
			}
			else if (cfg.machine == coff_machine_kind::i386)
			{
				// jmp dword ptr [image_base + iat_rva]: FF 25 <va32>
				tp[0] = ::std::byte{0xFFu};
				tp[1] = ::std::byte{0x25u};
				::fast_ld::core::write_le<::std::uint32_t>(tp + 2u, static_cast<::std::uint32_t>(cfg.image_base) + imp.iat_rva);
			}
			else if (cfg.machine == coff_machine_kind::arm64)
			{
				// adrp x16, page(iat); ldr x16, [x16, lo12(iat)]; br x16
				::std::int64_t const pg{
					(static_cast<::std::int64_t>(imp.iat_rva & ~0xFFFu) - static_cast<::std::int64_t>(imp.thunk_rva & ~0xFFFu)) >> 12};
				auto const u{static_cast<::std::uint32_t>(pg)};
				::fast_ld::core::write_le<::std::uint32_t>(
					tp + 0u, 0x90000010u | ((u & 3u) << 29u) | (((u >> 2u) & 0x7FFFFu) << 5u));
				::fast_ld::core::write_le<::std::uint32_t>(
					tp + 4u, 0xF9400210u | (((imp.iat_rva & 0xFFFu) >> 3u) << 10u));
				::fast_ld::core::write_le<::std::uint32_t>(tp + 8u, 0xD61F0200u);
			}
		}

		// 6. Write `.idata`, `.edata`, and `.reloc` synthetic blobs!
		if (!idata_blob.empty() && rdata_pe_idx != 0xFFFFFFFFu)
		{
			__builtin_memcpy(base + pe_secs[rdata_pe_idx].raw_off + idata_off_in_rdata,
							 idata_blob.data(), idata_blob.size());
		}
		if (!sorted_exports.empty() && rdata_pe_idx != 0xFFFFFFFFu)
		{
			::std::byte *ep{base + pe_secs[rdata_pe_idx].raw_off + edata_off_in_rdata};
			::std::uint32_t const n{static_cast<::std::uint32_t>(sorted_exports.size())};
			::std::uint32_t const eat_off{40u};
			::std::uint32_t const enpt_off{eat_off + n * 4u};
			::std::uint32_t const ord_off{enpt_off + n * 4u};
			::std::uint32_t str_off{ord_off + n * 2u};

			::fast_ld::core::write_le<::std::uint32_t>(ep + 12u, export_dir_rva + str_off); // Name RVA
			__builtin_memcpy(ep + str_off, out_dll_base.data(), out_dll_base.size());
			str_off += static_cast<::std::uint32_t>(out_dll_base.size() + 1u);

			::fast_ld::core::write_le<::std::uint32_t>(ep + 16u, 1u); // Ordinal Base = 1
			::fast_ld::core::write_le<::std::uint32_t>(ep + 20u, n);  // NumberOfFunctions
			::fast_ld::core::write_le<::std::uint32_t>(ep + 24u, n);  // NumberOfNames
			::fast_ld::core::write_le<::std::uint32_t>(ep + 28u, export_dir_rva + eat_off);
			::fast_ld::core::write_le<::std::uint32_t>(ep + 32u, export_dir_rva + enpt_off);
			::fast_ld::core::write_le<::std::uint32_t>(ep + 36u, export_dir_rva + ord_off);

			for (::std::uint32_t i{}; i != n; ++i)
			{
				::std::string_view const enm{sorted_exports[i]};
				::std::uint32_t fn_rva{};
				if (auto *s{symtab.find(enm)}; s != nullptr)
				{
					fn_rva = s->payload.final_rva;
				}
				::fast_ld::core::write_le<::std::uint32_t>(ep + eat_off + i * 4u, fn_rva);
				::fast_ld::core::write_le<::std::uint32_t>(ep + enpt_off + i * 4u, export_dir_rva + str_off);
				::fast_ld::core::write_le<::std::uint16_t>(ep + ord_off + i * 2u, static_cast<::std::uint16_t>(i));
				__builtin_memcpy(ep + str_off, enm.data(), enm.size());
				str_off += static_cast<::std::uint32_t>(enm.size() + 1u);
			}
		}
		if (reloc_pe_idx != 0xFFFFFFFFu && !reloc_blob.empty())
		{
			__builtin_memcpy(base + pe_secs[reloc_pe_idx].raw_off, reloc_blob.data(), reloc_blob.size());
		}

		// 7. Scatter-Copy All Live Input Chunks & Apply COFF Relocations in Parallel!
		fld_vec<coff_sec_chunk *> all_file_backed_chunks{};
		all_file_backed_chunks.reserve(text_chunks.size() + rdata_chunks.size() + data_init_chunks.size() + pdata_chunks.size());
		for (auto *c : text_chunks)
		{
			all_file_backed_chunks.push_back(c);
		}
		for (auto *c : rdata_chunks)
		{
			all_file_backed_chunks.push_back(c);
		}
		for (auto *c : data_init_chunks)
		{
			all_file_backed_chunks.push_back(c);
		}
		for (auto *c : pdata_chunks)
		{
			all_file_backed_chunks.push_back(c);
		}

		pool.parallel_for_index(all_file_backed_chunks.size(), [&](::std::size_t ci, ::std::size_t) noexcept {
			coff_sec_chunk const *sc{all_file_backed_chunks[ci]};
			::std::byte *dst{rva_to_ptr(sc->out_rva)};
			if (dst == nullptr)
			{
				return;
			}
			if (sc->data != nullptr && sc->size != 0u)
			{
				__builtin_memcpy(dst, sc->data, sc->size);
			}
			if (sc->relocs.empty())
			{
				return;
			}
			auto const &obj{objects[sc->file_id]};
			::std::uint32_t const *lut_p{obj.sym_rva_lut.data()};
			::std::size_t const lut_n{obj.sym_rva_lut.size()};

			auto apply_coff_reloc_scalar = [&](coff_reloc_rec const &rr) noexcept {
				if (rr.vaddr >= sc->size || rr.sym_idx >= lut_n)
				{
					return;
				}
				::std::byte *loc{dst + rr.vaddr};
				::std::uint32_t const P_rva{sc->out_rva + rr.vaddr};
				::std::uint32_t const S_rva{lut_p[rr.sym_idx]};

				if (cfg.machine == coff_machine_kind::amd64)
				{
					switch (rr.type)
					{
					case IMAGE_REL_AMD64_ADDR64_V:
						::fast_ld::core::write_le<::std::uint64_t>(
							loc, ::fast_ld::core::read_le<::std::uint64_t>(loc) + cfg.image_base + S_rva);
						break;
					case IMAGE_REL_AMD64_ADDR32_V:
						::fast_ld::core::write_le<::std::uint32_t>(
							loc, static_cast<::std::uint32_t>(::fast_ld::core::read_le<::std::uint32_t>(loc) + cfg.image_base + S_rva));
						break;
					case IMAGE_REL_AMD64_ADDR32NB_V:
						::fast_ld::core::write_le<::std::uint32_t>(
							loc, ::fast_ld::core::read_le<::std::uint32_t>(loc) + S_rva);
						break;
					case IMAGE_REL_AMD64_REL32_V:
					case IMAGE_REL_AMD64_REL32_1_V:
					case IMAGE_REL_AMD64_REL32_2_V:
					case IMAGE_REL_AMD64_REL32_3_V:
					case IMAGE_REL_AMD64_REL32_4_V:
					case IMAGE_REL_AMD64_REL32_5_V:
					{
						::std::int32_t const extra{static_cast<::std::int32_t>(rr.type - IMAGE_REL_AMD64_REL32_V)};
						::std::int32_t const add{::fast_ld::core::read_le<::std::int32_t>(loc)};
						::fast_ld::core::write_le<::std::int32_t>(
							loc, static_cast<::std::int32_t>(S_rva) + add - static_cast<::std::int32_t>(P_rva + 4u + extra));
						break;
					}
					case IMAGE_REL_AMD64_SECREL_V:
						for (auto const &ps : pe_secs)
						{
							if (S_rva >= ps.rva && S_rva < ps.rva + ps.vsize)
							{
								::fast_ld::core::write_le<::std::uint32_t>(
									loc, ::fast_ld::core::read_le<::std::uint32_t>(loc) + (S_rva - ps.rva));
								break;
							}
						}
						break;
					default:
						break;
					}
				}
				else if (cfg.machine == coff_machine_kind::i386)
				{
					switch (rr.type)
					{
					case IMAGE_REL_I386_DIR32_V:
						::fast_ld::core::write_le<::std::uint32_t>(
							loc, ::fast_ld::core::read_le<::std::uint32_t>(loc) + static_cast<::std::uint32_t>(cfg.image_base) + S_rva);
						break;
					case IMAGE_REL_I386_DIR32NB_V:
						::fast_ld::core::write_le<::std::uint32_t>(
							loc, ::fast_ld::core::read_le<::std::uint32_t>(loc) + S_rva);
						break;
					case IMAGE_REL_I386_REL32_V:
					{
						::std::int32_t const add{::fast_ld::core::read_le<::std::int32_t>(loc)};
						::fast_ld::core::write_le<::std::int32_t>(
							loc, static_cast<::std::int32_t>(S_rva) + add - static_cast<::std::int32_t>(P_rva + 4u));
						break;
					}
					default:
						break;
					}
				}
				else if (cfg.machine == coff_machine_kind::arm64)
				{
					switch (rr.type)
					{
					case IMAGE_REL_ARM64_ADDR64_V:
						::fast_ld::core::write_le<::std::uint64_t>(
							loc, ::fast_ld::core::read_le<::std::uint64_t>(loc) + cfg.image_base + S_rva);
						break;
					case IMAGE_REL_ARM64_ADDR32NB_V:
						::fast_ld::core::write_le<::std::uint32_t>(
							loc, ::fast_ld::core::read_le<::std::uint32_t>(loc) + S_rva);
						break;
					case IMAGE_REL_ARM64_BRANCH26_V:
					{
						::std::int32_t const d{static_cast<::std::int32_t>(S_rva) - static_cast<::std::int32_t>(P_rva)};
						::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
						insn = (insn & 0xFC000000u) | (static_cast<::std::uint32_t>(d >> 2) & 0x03FFFFFFu);
						::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
						break;
					}
					case IMAGE_REL_ARM64_PAGEBASE_REL21_V:
					{
						::std::int64_t const pg{
							(static_cast<::std::int64_t>(S_rva & ~0xFFFu) - static_cast<::std::int64_t>(P_rva & ~0xFFFu)) >> 12};
						auto const u{static_cast<::std::uint32_t>(pg)};
						::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
						insn &= ~((3u << 29u) | (0x7FFFFu << 5u));
						insn |= ((u & 3u) << 29u) | (((u >> 2u) & 0x7FFFFu) << 5u);
						::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
						break;
					}
					case IMAGE_REL_ARM64_PAGEOFFSET_12A_V:
					{
						::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
						insn = (insn & ~(0xFFFu << 10u)) | ((S_rva & 0xFFFu) << 10u);
						::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
						break;
					}
					case IMAGE_REL_ARM64_PAGEOFFSET_12L_V:
					{
						::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
						unsigned const scale{(insn >> 30u) & 3u};
						insn = (insn & ~(0xFFFu << 10u)) | (((S_rva & 0xFFFu) >> scale) << 10u);
						::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
						break;
					}
					default:
						break;
					}
				}
			};

			if (cfg.machine == coff_machine_kind::amd64)
			{
				::fast_ld::core::simd_reloc::apply_coff_amd64_relocs_dwl_simd(
					dst,
					sc->size,
					sc->out_rva,
					cfg.image_base,
					sc->relocs.data(),
					sc->relocs.size(),
					lut_p,
					lut_n,
					apply_coff_reloc_scalar);
			}
			else
			{
				for (auto const &rr : sc->relocs)
				{
					apply_coff_reloc_scalar(rr);
				}
			}
		});

		out.commit(true);

		// Emit companion `.lib` import library if `/DLL` has exports!
		if (cfg.is_dll && !sorted_exports.empty())
		{
			::std::string_view imp_p{cfg.implib_path};
			if (imp_p.empty() && cfg.output_path.size() > 4u)
			{
				imp_p = arena.intern_string(::fast_io::concat_fast_io(
					cfg.output_path.substr(0u, cfg.output_path.size() - 4u), ".lib"));
			}
			emit_coff_short_import_lib(imp_p, out_dll_base, cfg.machine, sorted_exports);
		}
		::fast_ld::core::maybe_cli_fast_exit_ok();
		return errc::ok;
	}
#if defined(__cpp_exceptions)
	catch (::fast_io::error)
	{
		diag.code = errc::io_failure;
		diag.message = ::fast_io::concat_fast_io("lld-link: failed to write PE output ", cfg.output_path);
		return diag.code;
	}
#endif
}

} // namespace fast_ld::coff
