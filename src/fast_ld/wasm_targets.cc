#include <fast_ld/wasm/wasm_linker.h>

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

namespace fast_ld::wasm
{

namespace
{

using ::fast_ld::core::decode_sleb128;
using ::fast_ld::core::decode_uleb128;
using ::fast_ld::core::encode_sleb128;
using ::fast_ld::core::encode_uleb128;
using ::fast_ld::core::fld_string;
using ::fast_ld::core::fld_vec;
using ::fast_ld::core::uleb128_size;

[[nodiscard]] bool read_wasm_string(::std::byte const *&cur, ::std::byte const *end, ::std::string_view &out) noexcept
{
	::std::uint64_t len{};
	if (!decode_uleb128(cur, end, len) || static_cast<::std::size_t>(end - cur) < len)
	{
		return false;
	}
	out = ::std::string_view{reinterpret_cast<char const *>(cur), static_cast<::std::size_t>(len)};
	cur += len;
	return true;
}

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

void append_wasm_str(fld_vec<::std::byte> &buf, ::std::string_view sv)
{
	append_uleb(buf, sv.size());
	for (char c : sv)
	{
		buf.push_back(static_cast<::std::byte>(static_cast<unsigned char>(c)));
	}
}

void append_raw(fld_vec<::std::byte> &buf, ::std::byte const *p, ::std::size_t n)
{
	::std::size_t const old{buf.size()};
	buf.resize(old + n);
	if (n != 0u)
	{
		__builtin_memcpy(buf.data() + old, p, n);
	}
}

/// @brief Skips a Wasm `init_expr` (`... 0x0B`), returning `[expr_beg, expr_end_inclusive)`.
[[nodiscard]] bool skip_init_expr(::std::byte const *&cur, ::std::byte const *end,
								  ::std::byte const *&expr_beg, ::std::size_t &expr_len) noexcept
{
	expr_beg = cur;
	while (cur < end)
	{
		::std::uint8_t const op{static_cast<::std::uint8_t>(*cur++)};
		if (op == 0x0Bu) // end
		{
			expr_len = static_cast<::std::size_t>(cur - expr_beg);
			return true;
		}
		if (op == 0x41u || op == 0x42u) // i32.const / i64.const
		{
			::std::int64_t dummy{};
			if (!decode_sleb128(cur, end, dummy))
			{
				return false;
			}
		}
		else if (op == 0x23u || op == 0xD2u) // global.get / ref.func
		{
			::std::uint64_t dummy{};
			if (!decode_uleb128(cur, end, dummy))
			{
				return false;
			}
		}
		else if (op == 0x43u) // f32.const
		{
			if (end - cur < 4)
			{
				return false;
			}
			cur += 4;
		}
		else if (op == 0x44u) // f64.const
		{
			if (end - cur < 8)
			{
				return false;
			}
			cur += 8;
		}
		else if (op == 0xD0u) // ref.null
		{
			if (cur >= end)
			{
				return false;
			}
			++cur;
		}
	}
	return false;
}

struct wasm_functype
{
	fld_vec<::std::uint8_t> params{};
	fld_vec<::std::uint8_t> results{};

	[[nodiscard]] bool operator==(wasm_functype const &o) const noexcept
	{
		return params.size() == o.params.size() &&
			   results.size() == o.results.size() &&
			   (params.empty() || __builtin_memcmp(params.data(), o.params.data(), params.size()) == 0) &&
			   (results.empty() || __builtin_memcmp(results.data(), o.results.data(), results.size()) == 0);
	}
};

struct wasm_import_rec
{
	::std::string_view module_name{"env"};
	::std::string_view field_name{};
	::std::uint8_t kind{};
	::std::uint32_t type_idx{};
	::std::uint8_t global_valtype{};
	::std::uint8_t global_mut{};
	bool mem_is_64{};
};

struct wasm_reloc_rec
{
	::std::uint8_t type{};
	::std::uint32_t offset{}; // relative to target section payload (or rewritten relative to chunk body!)
	::std::uint32_t sym_idx{};
	::std::int64_t addend{};
};

struct wasm_func_chunk
{
	::std::uint32_t file_id{};
	::std::uint32_t def_idx{};
	::std::uint32_t type_idx{};
	::std::byte const *body{};
	::std::uint32_t body_size{};
	::std::uint32_t payload_off_in_code{};
	fld_vec<wasm_reloc_rec> relocs{};
	::std::string_view debug_name{};
	bool alive{true};
	bool comdat_discarded{};
	::std::uint32_t out_func_idx{0xFFFFFFFFu};
	::std::uint32_t out_code_body_off{};
	::std::uint32_t local_table_slot{};
};

struct wasm_data_chunk
{
	::std::uint32_t file_id{};
	::std::uint32_t seg_idx{};
	::std::string_view name{};
	::std::uint32_t align_p2{};
	::std::uint32_t seg_flags{};
	::std::byte const *bytes{};
	::std::uint32_t size{};
	::std::uint32_t payload_off_in_data{};
	fld_vec<wasm_reloc_rec> relocs{};
	bool alive{true};
	bool comdat_discarded{};
	::std::uint32_t out_seg_group{0xFFFFFFFFu};
	::std::uint64_t out_mem_addr{};
};

struct wasm_global_chunk
{
	::std::uint32_t file_id{};
	::std::uint32_t def_idx{};
	::std::uint8_t valtype{};
	::std::uint8_t mutability{};
	::std::byte const *init_expr{};
	::std::size_t init_expr_len{};
	bool alive{true};
	bool comdat_discarded{};
	::std::uint32_t out_global_idx{0xFFFFFFFFu};
};

struct wasm_sym_entry
{
	::std::uint8_t kind{};
	::std::uint32_t flags{};
	::std::string_view name{};
	::std::uint64_t name_hash{};
	::std::string_view import_module{"env"};
	::std::uint32_t elem_idx{};     // for func/global/table/tag (includes imported elements before defined!)
	::std::uint32_t data_seg_idx{}; // for defined data symbol
	::std::uint64_t data_offset{};
	::std::uint64_t data_size{};
	void *global_slot_ptr{};
};

struct wasm_sym_lut_entry
{
	::std::uint32_t idx32{};      // `out_func_idx` (for FUNCTION) or `out_global_idx` (for GLOBAL)
	::std::uint32_t table_slot{}; // 1-based `__indirect_function_table` slot
	::std::uint64_t mem_addr{};   // linear memory byte address (for DATA)
};

struct wasm_init_func_entry
{
	::std::uint32_t priority{};
	::std::uint32_t sym_idx{};
};

struct wasm_comdat_rec
{
	::std::string_view name{};
	fld_vec<::std::pair<::std::uint8_t, ::std::uint32_t>> entries{};
};

struct wasm_raw_sec
{
	::std::uint8_t id{};
	::std::string_view custom_name{};
	::std::byte const *payload{};
	::std::size_t payload_size{};
};

struct wasm_object_file
{
	::std::uint32_t file_id{};
	::std::uint32_t priority_order{};
	::std::string_view display_path{};
	::std::byte const *raw_data{};
	::std::size_t raw_size{};
	bool is_lazy{};
	bool is_wasm64{};
	movable_atomic<bool> alive{true};

	fld_vec<wasm_raw_sec> raw_secs{};
	fld_vec<wasm_functype> types{};
	fld_vec<::std::uint32_t> out_type_map{};

	fld_vec<wasm_import_rec> imports{};
	::std::uint32_t num_imported_funcs{};
	::std::uint32_t num_imported_globals{};
	::std::uint32_t num_imported_tables{};
	::std::uint32_t num_imported_tags{};
	fld_vec<::std::uint32_t> imported_func_type_indices{};
	fld_vec<wasm_import_rec> imported_func_recs{};
	fld_vec<wasm_import_rec> imported_global_recs{};

	fld_vec<wasm_func_chunk> funcs{};
	fld_vec<wasm_data_chunk> data_segs{};
	fld_vec<wasm_global_chunk> globals{};
	fld_vec<wasm_sym_entry> symbols{};
	fld_vec<wasm_sym_lut_entry> sym_lut{};
	fld_vec<wasm_init_func_entry> init_funcs{};
	fld_vec<wasm_comdat_rec> comdats{};
};

enum class wasm_sym_tier : ::std::uint8_t
{
	strong_def = 1,
	weak_def = 2,
	linker_synth = 3,
	undefined = 7
};

struct wasm_global_sym_payload
{
	::std::atomic<::std::uint64_t> best_rank{static_cast<::std::uint64_t>(wasm_sym_tier::undefined) << 56u};
	::std::atomic<::std::uint32_t> referenced{0u};
	::std::atomic<bool> force_export{false};
	::std::atomic<bool> hidden{false};
	::std::atomic<bool> needs_table_slot{false};
	::std::atomic<bool> undef_meta_claimed{false};

	wasm_sym_tier origin{wasm_sym_tier::undefined};
	::std::uint8_t kind{WASM_SYMTAB_FUNCTION};
	::std::uint32_t file_id{0xFFFFFFFFu};
	::std::uint32_t sym_idx{0xFFFFFFFFu};
	::std::string_view import_module{"env"};
	::std::string_view import_field{};

	// Resolved final values:
	::std::uint32_t out_func_idx{0xFFFFFFFFu};
	::std::uint32_t out_global_idx{0xFFFFFFFFu};
	::std::uint32_t out_table_slot{0u}; // 1-based index in `__indirect_function_table`
	::std::uint64_t out_mem_addr{};
	::std::uint32_t undef_type_idx{0xFFFFFFFFu};
};

using wasm_symtab_t = ::fast_ld::core::concurrent_symbol_table<wasm_global_sym_payload>;
using wasm_sym_slot_t = typename wasm_symtab_t::slot_type;

[[nodiscard]] bool parse_wasm_object(wasm_object_file &obj, link_diagnostic &diag) noexcept
{
	if (obj.raw_size < 8u || __builtin_memcmp(obj.raw_data, "\0asm\x01\x00\x00\x00", 8u) != 0) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("wasm-ld: invalid WebAssembly magic/version in ", obj.display_path);
		return false;
	}

	::std::byte const *cur{obj.raw_data + 8u};
	::std::byte const *end{obj.raw_data + obj.raw_size};
	::std::uint32_t code_sec_idx{0xFFFFFFFFu};
	::std::uint32_t data_sec_idx{0xFFFFFFFFu};

	while (cur < end)
	{
		::std::uint8_t const sec_id{static_cast<::std::uint8_t>(*cur++)};
		::std::uint64_t sec_len{};
		if (!decode_uleb128(cur, end, sec_len) || static_cast<::std::size_t>(end - cur) < sec_len) [[unlikely]]
		{
			diag.code = errc::corrupted_object;
			diag.message = ::fast_io::concat_fast_io("wasm-ld: truncated section in ", obj.display_path);
			return false;
		}
		::std::byte const *sec_beg{cur};
		::std::byte const *sec_end{cur + sec_len};
		cur = sec_end;

		wasm_raw_sec rs{};
		rs.id = sec_id;
		rs.payload = sec_beg;
		rs.payload_size = static_cast<::std::size_t>(sec_len);
		if (sec_id == WASM_SEC_CUSTOM)
		{
			::std::byte const *p{sec_beg};
			if (!read_wasm_string(p, sec_end, rs.custom_name))
			{
				return false;
			}
			rs.payload = p;
			rs.payload_size = static_cast<::std::size_t>(sec_end - p);
		}
		else if (sec_id == WASM_SEC_CODE)
		{
			code_sec_idx = static_cast<::std::uint32_t>(obj.raw_secs.size());
		}
		else if (sec_id == WASM_SEC_DATA)
		{
			data_sec_idx = static_cast<::std::uint32_t>(obj.raw_secs.size());
		}
		obj.raw_secs.push_back(rs);
	}

	fld_vec<::std::uint32_t> def_func_types{};

	// First pass: standard sections (`Type`, `Import`, `Function`, `Global`, `Code`, `Data`)
	for (auto const &rs : obj.raw_secs)
	{
		::std::byte const *p{rs.payload};
		::std::byte const *se{rs.payload + rs.payload_size};
		if (rs.id == WASM_SEC_TYPE)
		{
			::std::uint64_t cnt{};
			if (!decode_uleb128(p, se, cnt))
			{
				return false;
			}
			obj.types.resize(static_cast<::std::size_t>(cnt));
			for (::std::size_t i{}; i != cnt; ++i)
			{
				if (p >= se || static_cast<::std::uint8_t>(*p++) != 0x60u)
				{
					return false;
				}
				::std::uint64_t np{};
				if (!decode_uleb128(p, se, np) || static_cast<::std::size_t>(se - p) < np)
				{
					return false;
				}
				obj.types[i].params.resize(static_cast<::std::size_t>(np));
				for (::std::size_t k{}; k != np; ++k)
				{
					obj.types[i].params[k] = static_cast<::std::uint8_t>(*p++);
				}
				::std::uint64_t nr{};
				if (!decode_uleb128(p, se, nr) || static_cast<::std::size_t>(se - p) < nr)
				{
					return false;
				}
				obj.types[i].results.resize(static_cast<::std::size_t>(nr));
				for (::std::size_t k{}; k != nr; ++k)
				{
					obj.types[i].results[k] = static_cast<::std::uint8_t>(*p++);
				}
			}
		}
		else if (rs.id == WASM_SEC_IMPORT)
		{
			::std::uint64_t cnt{};
			if (!decode_uleb128(p, se, cnt))
			{
				return false;
			}
			for (::std::size_t i{}; i != cnt; ++i)
			{
				wasm_import_rec imp{};
				if (!read_wasm_string(p, se, imp.module_name) ||
					!read_wasm_string(p, se, imp.field_name) || p >= se)
				{
					return false;
				}
				imp.kind = static_cast<::std::uint8_t>(*p++);
				if (imp.kind == WASM_EXT_FUNC)
				{
					::std::uint64_t tidx{};
					if (!decode_uleb128(p, se, tidx))
					{
						return false;
					}
					imp.type_idx = static_cast<::std::uint32_t>(tidx);
					++obj.num_imported_funcs;
					obj.imported_func_type_indices.push_back(imp.type_idx);
					obj.imported_func_recs.push_back(imp);
				}
				else if (imp.kind == WASM_EXT_GLOBAL)
				{
					if (se - p < 2)
					{
						return false;
					}
					imp.global_valtype = static_cast<::std::uint8_t>(*p++);
					imp.global_mut = static_cast<::std::uint8_t>(*p++);
					++obj.num_imported_globals;
					obj.imported_global_recs.push_back(imp);
				}
				else if (imp.kind == WASM_EXT_MEMORY)
				{
					::std::uint64_t lim_flags{};
					::std::uint64_t lim_init{};
					if (!decode_uleb128(p, se, lim_flags) || !decode_uleb128(p, se, lim_init))
					{
						return false;
					}
					if ((lim_flags & 1u) != 0u)
					{
						::std::uint64_t lim_max{};
						if (!decode_uleb128(p, se, lim_max))
						{
							return false;
						}
					}
					if ((lim_flags & 4u) != 0u)
					{
						imp.mem_is_64 = true;
						obj.is_wasm64 = true;
					}
				}
				else if (imp.kind == WASM_EXT_TABLE)
				{
					if (p >= se)
					{
						return false;
					}
					++p; // elemtype
					::std::uint64_t lim_flags{};
					::std::uint64_t lim_init{};
					if (!decode_uleb128(p, se, lim_flags) || !decode_uleb128(p, se, lim_init))
					{
						return false;
					}
					if ((lim_flags & 1u) != 0u)
					{
						::std::uint64_t lim_max{};
						if (!decode_uleb128(p, se, lim_max))
						{
							return false;
						}
					}
					++obj.num_imported_tables;
				}
				else if (imp.kind == WASM_EXT_TAG)
				{
					if (p >= se)
					{
						return false;
					}
					++p; // attr
					::std::uint64_t tidx{};
					if (!decode_uleb128(p, se, tidx))
					{
						return false;
					}
					imp.type_idx = static_cast<::std::uint32_t>(tidx);
					++obj.num_imported_tags;
				}
				obj.imports.push_back(imp);
			}
		}
		else if (rs.id == WASM_SEC_FUNCTION)
		{
			::std::uint64_t cnt{};
			if (!decode_uleb128(p, se, cnt))
			{
				return false;
			}
			def_func_types.resize(static_cast<::std::size_t>(cnt));
			for (::std::size_t i{}; i != cnt; ++i)
			{
				::std::uint64_t tidx{};
				if (!decode_uleb128(p, se, tidx))
				{
					return false;
				}
				def_func_types[i] = static_cast<::std::uint32_t>(tidx);
			}
		}
		else if (rs.id == WASM_SEC_GLOBAL)
		{
			::std::uint64_t cnt{};
			if (!decode_uleb128(p, se, cnt))
			{
				return false;
			}
			obj.globals.resize(static_cast<::std::size_t>(cnt));
			for (::std::size_t i{}; i != cnt; ++i)
			{
				if (se - p < 2)
				{
					return false;
				}
				obj.globals[i].file_id = obj.file_id;
				obj.globals[i].def_idx = static_cast<::std::uint32_t>(i);
				obj.globals[i].valtype = static_cast<::std::uint8_t>(*p++);
				obj.globals[i].mutability = static_cast<::std::uint8_t>(*p++);
				if (!skip_init_expr(p, se, obj.globals[i].init_expr, obj.globals[i].init_expr_len))
				{
					return false;
				}
			}
		}
		else if (rs.id == WASM_SEC_CODE)
		{
			::std::uint64_t cnt{};
			if (!decode_uleb128(p, se, cnt))
			{
				return false;
			}
			obj.funcs.resize(static_cast<::std::size_t>(cnt));
			for (::std::size_t i{}; i != cnt; ++i)
			{
				::std::uint64_t bsz{};
				if (!decode_uleb128(p, se, bsz) || static_cast<::std::size_t>(se - p) < bsz)
				{
					return false;
				}
				wasm_func_chunk &fc{obj.funcs[i]};
				fc.file_id = obj.file_id;
				fc.def_idx = static_cast<::std::uint32_t>(i);
				fc.type_idx = (i < def_func_types.size()) ? def_func_types[i] : 0u;
				fc.body = p;
				fc.body_size = static_cast<::std::uint32_t>(bsz);
				fc.payload_off_in_code = static_cast<::std::uint32_t>(p - rs.payload);
				p += bsz;
			}
		}
		else if (rs.id == WASM_SEC_DATA)
		{
			::std::uint64_t cnt{};
			if (!decode_uleb128(p, se, cnt))
			{
				return false;
			}
			obj.data_segs.resize(static_cast<::std::size_t>(cnt));
			for (::std::size_t i{}; i != cnt; ++i)
			{
				::std::uint64_t mode{};
				if (!decode_uleb128(p, se, mode))
				{
					return false;
				}
				if ((mode & 1u) == 0u) // active segment has optional memidx (if mode==2) + offset init_expr
				{
					if ((mode & 2u) != 0u)
					{
						::std::uint64_t memidx{};
						if (!decode_uleb128(p, se, memidx))
						{
							return false;
						}
					}
					::std::byte const *eb{};
					::std::size_t el{};
					if (!skip_init_expr(p, se, eb, el))
					{
						return false;
					}
				}
				::std::uint64_t dsz{};
				if (!decode_uleb128(p, se, dsz) || static_cast<::std::size_t>(se - p) < dsz)
				{
					return false;
				}
				wasm_data_chunk &dc{obj.data_segs[i]};
				dc.file_id = obj.file_id;
				dc.seg_idx = static_cast<::std::uint32_t>(i);
				dc.bytes = p;
				dc.size = static_cast<::std::uint32_t>(dsz);
				dc.payload_off_in_data = static_cast<::std::uint32_t>(p - rs.payload);
				p += dsz;
			}
		}
	}

	// Second pass: `linking` v2 metadata & `reloc.*` relocation tables!
	for (auto const &rs : obj.raw_secs)
	{
		if (rs.id != WASM_SEC_CUSTOM)
		{
			continue;
		}
		::std::byte const *p{rs.payload};
		::std::byte const *se{rs.payload + rs.payload_size};

		if (rs.custom_name == "linking")
		{
			::std::uint64_t ver{};
			if (!decode_uleb128(p, se, ver) || ver != 2u)
			{
				diag.code = errc::corrupted_object;
				diag.message = ::fast_io::concat_fast_io("wasm-ld: unsupported Wasm linking metadata version in ", obj.display_path);
				return false;
			}
			while (p < se)
			{
				::std::uint8_t const sub_type{static_cast<::std::uint8_t>(*p++)};
				::std::uint64_t sub_len{};
				if (!decode_uleb128(p, se, sub_len) || static_cast<::std::size_t>(se - p) < sub_len)
				{
					return false;
				}
				::std::byte const *sp{p};
				::std::byte const *sse{p + sub_len};
				p = sse;

				if (sub_type == WASM_SEGMENT_INFO)
				{
					::std::uint64_t cnt{};
					if (!decode_uleb128(sp, sse, cnt))
					{
						return false;
					}
					for (::std::size_t i{}; i != cnt; ++i)
					{
						::std::string_view nm{};
						::std::uint64_t al{};
						::std::uint64_t fl{};
						if (!read_wasm_string(sp, sse, nm) ||
							!decode_uleb128(sp, sse, al) ||
							!decode_uleb128(sp, sse, fl))
						{
							return false;
						}
						if (i < obj.data_segs.size())
						{
							obj.data_segs[i].name = nm;
							obj.data_segs[i].align_p2 = static_cast<::std::uint32_t>(al);
							obj.data_segs[i].seg_flags = static_cast<::std::uint32_t>(fl);
						}
					}
				}
				else if (sub_type == WASM_INIT_FUNCS)
				{
					::std::uint64_t cnt{};
					if (!decode_uleb128(sp, sse, cnt))
					{
						return false;
					}
					for (::std::size_t i{}; i != cnt; ++i)
					{
						::std::uint64_t prio{};
						::std::uint64_t sidx{};
						if (!decode_uleb128(sp, sse, prio) || !decode_uleb128(sp, sse, sidx))
						{
							return false;
						}
						obj.init_funcs.push_back(wasm_init_func_entry{
							static_cast<::std::uint32_t>(prio), static_cast<::std::uint32_t>(sidx)});
					}
				}
				else if (sub_type == WASM_COMDAT_INFO)
				{
					::std::uint64_t cnt{};
					if (!decode_uleb128(sp, sse, cnt))
					{
						return false;
					}
					for (::std::size_t i{}; i != cnt; ++i)
					{
						wasm_comdat_rec cr{};
						::std::uint64_t cflags{};
						::std::uint64_t nent{};
						if (!read_wasm_string(sp, sse, cr.name) ||
							!decode_uleb128(sp, sse, cflags) ||
							!decode_uleb128(sp, sse, nent))
						{
							return false;
						}
						for (::std::size_t e{}; e != nent; ++e)
						{
							if (sp >= sse)
							{
								return false;
							}
							::std::uint8_t const ek{static_cast<::std::uint8_t>(*sp++)};
							::std::uint64_t ei{};
							if (!decode_uleb128(sp, sse, ei))
							{
								return false;
							}
							cr.entries.push_back({ek, static_cast<::std::uint32_t>(ei)});
						}
						obj.comdats.push_back(::std::move(cr));
					}
				}
				else if (sub_type == WASM_SYMBOL_TABLE)
				{
					::std::uint64_t cnt{};
					if (!decode_uleb128(sp, sse, cnt))
					{
						return false;
					}
					obj.symbols.resize(static_cast<::std::size_t>(cnt));
					for (::std::size_t i{}; i != cnt; ++i)
					{
						if (sp >= sse)
						{
							return false;
						}
						wasm_sym_entry &sy{obj.symbols[i]};
						sy.kind = static_cast<::std::uint8_t>(*sp++);
						::std::uint64_t fl{};
						if (!decode_uleb128(sp, sse, fl))
						{
							return false;
						}
						sy.flags = static_cast<::std::uint32_t>(fl);
						bool const is_undef{(sy.flags & WASM_SYM_UNDEFINED) != 0u};
						bool const explicit_nm{(sy.flags & WASM_SYM_EXPLICIT_NAME) != 0u};

						if (sy.kind == WASM_SYMTAB_FUNCTION || sy.kind == WASM_SYMTAB_GLOBAL ||
							sy.kind == WASM_SYMTAB_TAG || sy.kind == WASM_SYMTAB_TABLE)
						{
							::std::uint64_t eidx{};
							if (!decode_uleb128(sp, sse, eidx))
							{
								return false;
							}
							sy.elem_idx = static_cast<::std::uint32_t>(eidx);
							if (!is_undef || explicit_nm)
							{
								if (!read_wasm_string(sp, sse, sy.name))
								{
									return false;
								}
							}
							if (is_undef)
							{
								if (sy.kind == WASM_SYMTAB_FUNCTION && sy.elem_idx < obj.imported_func_recs.size())
								{
									sy.import_module = obj.imported_func_recs[sy.elem_idx].module_name;
									if (!explicit_nm)
									{
										sy.name = obj.imported_func_recs[sy.elem_idx].field_name;
									}
								}
								else if (sy.kind == WASM_SYMTAB_GLOBAL && sy.elem_idx < obj.imported_global_recs.size())
								{
									sy.import_module = obj.imported_global_recs[sy.elem_idx].module_name;
									if (!explicit_nm)
									{
										sy.name = obj.imported_global_recs[sy.elem_idx].field_name;
									}
								}
							}
							else if (sy.kind == WASM_SYMTAB_FUNCTION && sy.elem_idx >= obj.num_imported_funcs)
							{
								::std::uint32_t const df{sy.elem_idx - obj.num_imported_funcs};
								if (df < obj.funcs.size())
								{
									obj.funcs[df].debug_name = sy.name;
								}
							}
						}
						else if (sy.kind == WASM_SYMTAB_DATA)
						{
							if (!read_wasm_string(sp, sse, sy.name))
							{
								return false;
							}
							if (!is_undef)
							{
								::std::uint64_t seg{};
								::std::uint64_t off{};
								::std::uint64_t sz{};
								if (!decode_uleb128(sp, sse, seg) ||
									!decode_uleb128(sp, sse, off) ||
									!decode_uleb128(sp, sse, sz))
								{
									return false;
								}
								sy.data_seg_idx = static_cast<::std::uint32_t>(seg);
								sy.data_offset = off;
								sy.data_size = sz;
							}
						}
						else if (sy.kind == WASM_SYMTAB_SECTION)
						{
							::std::uint64_t sidx{};
							if (!decode_uleb128(sp, sse, sidx))
							{
								return false;
							}
							sy.elem_idx = static_cast<::std::uint32_t>(sidx);
							if (sy.elem_idx < obj.raw_secs.size())
							{
								sy.name = obj.raw_secs[sy.elem_idx].custom_name;
							}
						}
						if ((sy.flags & WASM_SYM_BINDING_LOCAL) == 0u && !sy.name.empty() && sy.kind != WASM_SYMTAB_SECTION)
						{
							sy.name_hash = ::fast_ld::core::hash_symbol_name(sy.name);
						}
					}
				}
			}
		}
		else if (rs.custom_name.starts_with("reloc."))
		{
			::std::uint64_t target_sec{};
			::std::uint64_t rcnt{};
			if (!decode_uleb128(p, se, target_sec) || !decode_uleb128(p, se, rcnt))
			{
				return false;
			}

			::std::size_t chunk_cursor{};
			for (::std::size_t ri{}; ri != rcnt; ++ri)
			{
				if (p >= se)
				{
					return false;
				}
				wasm_reloc_rec rr{};
				rr.type = static_cast<::std::uint8_t>(*p++);
				::std::uint64_t roff{};
				::std::uint64_t rsym{};
				if (!decode_uleb128(p, se, roff) || !decode_uleb128(p, se, rsym))
				{
					return false;
				}
				rr.offset = static_cast<::std::uint32_t>(roff);
				rr.sym_idx = static_cast<::std::uint32_t>(rsym);
				if (wasm_reloc_has_addend(rr.type))
				{
					if (!decode_sleb128(p, se, rr.addend))
					{
						return false;
					}
				}
				if (rr.type == R_WASM_MEMORY_ADDR_LEB64 || rr.type == R_WASM_MEMORY_ADDR_SLEB64 ||
					rr.type == R_WASM_MEMORY_ADDR_I64)
				{
					obj.is_wasm64 = true;
				}

				if (target_sec == code_sec_idx)
				{
					while (chunk_cursor + 1u < obj.funcs.size() &&
						   rr.offset >= obj.funcs[chunk_cursor].payload_off_in_code + obj.funcs[chunk_cursor].body_size)
					{
						++chunk_cursor;
					}
					if (chunk_cursor < obj.funcs.size() &&
						rr.offset >= obj.funcs[chunk_cursor].payload_off_in_code &&
						rr.offset < obj.funcs[chunk_cursor].payload_off_in_code + obj.funcs[chunk_cursor].body_size)
					{
						rr.offset -= obj.funcs[chunk_cursor].payload_off_in_code;
						obj.funcs[chunk_cursor].relocs.push_back(rr);
					}
				}
				else if (target_sec == data_sec_idx)
				{
					while (chunk_cursor + 1u < obj.data_segs.size() &&
						   rr.offset >= obj.data_segs[chunk_cursor].payload_off_in_data + obj.data_segs[chunk_cursor].size)
					{
						++chunk_cursor;
					}
					if (chunk_cursor < obj.data_segs.size() &&
						rr.offset >= obj.data_segs[chunk_cursor].payload_off_in_data &&
						rr.offset < obj.data_segs[chunk_cursor].payload_off_in_data + obj.data_segs[chunk_cursor].size)
					{
						rr.offset -= obj.data_segs[chunk_cursor].payload_off_in_data;
						obj.data_segs[chunk_cursor].relocs.push_back(rr);
					}
				}
			}
		}
	}

	return true;
}

[[nodiscard]] bool parse_wasm_command_line(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	::fast_ld::core::concurrent_bump_arena &arena,
	wasm_link_config &cfg,
	link_diagnostic &diag)
{
	fld_vec<::std::string_view> args{};
	::fast_ld::core::expand_response_arguments(raw_args, num_raw_args, arena, args);

	bool cur_whole_archive{};
	auto parse_u64 = [](::std::string_view sv, ::std::uint64_t &out) noexcept -> bool {
		if (sv.empty())
		{
			return false;
		}
		if (sv.size() > 2u && sv[0] == '0' && (sv[1] == 'x' || sv[1] == 'X'))
		{
			return ::fast_ld::core::scan_hex_u64_fast(sv.substr(2u), out);
		}
		return ::fast_ld::core::scan_dec_u64_fast(sv, out);
	};

	auto consume_val = [&](::std::size_t &i, ::std::string_view cur, ::std::string_view pfx, ::std::string_view &out) -> bool {
		if (cur == pfx)
		{
			if (i + 1u < args.size())
			{
				out = args[++i];
				return true;
			}
			return false;
		}
		if (cur.size() > pfx.size() && cur.starts_with(pfx) && cur[pfx.size()] == '=')
		{
			out = cur.substr(pfx.size() + 1u);
			return true;
		}
		return false;
	};

	for (::std::size_t i{}; i < args.size(); ++i)
	{
		::std::string_view const arg{args[i]};
		if (arg.empty())
		{
			continue;
		}
		if (arg == "-v" || arg == "--version")
		{
			cfg.print_version_only = true;
			continue;
		}
		if (arg == "--help" || arg == "-help")
		{
			cfg.print_help_only = true;
			continue;
		}
		::std::string_view val{};
		if (consume_val(i, arg, "-o", val) || consume_val(i, arg, "--output", val))
		{
			cfg.output_path = val;
			continue;
		}
		if (arg.starts_with("-o") && arg.size() > 2u)
		{
			cfg.output_path = arg.substr(2u);
			continue;
		}
		if (arg == "-mwasm64" || (consume_val(i, arg, "-m", val) && val == "wasm64"))
		{
			cfg.is_wasm64 = true;
			continue;
		}
		if (arg == "-mwasm32" || (arg == "-m" && i + 1u < args.size() && args[i + 1u] == "wasm32"))
		{
			if (arg == "-m")
			{
				++i;
			}
			cfg.is_wasm64 = false;
			continue;
		}
		if (arg == "--no-entry")
		{
			cfg.no_entry = true;
			continue;
		}
		if (arg == "--reactor")
		{
			cfg.is_reactor = true;
			cfg.entry_symbol = "_initialize";
			continue;
		}
		if (consume_val(i, arg, "-e", val) || consume_val(i, arg, "--entry", val))
		{
			cfg.entry_symbol = val;
			cfg.no_entry = false;
			continue;
		}
		if (arg == "-r" || arg == "--relocatable")
		{
			cfg.relocatable = true;
			cfg.no_entry = true;
			cfg.gc_sections = false;
			cfg.allow_undefined = true;
			cfg.export_memory = false;
			continue;
		}
		if (arg == "--gc-sections")
		{
			cfg.gc_sections = true;
			continue;
		}
		if (arg == "--no-gc-sections")
		{
			cfg.gc_sections = false;
			continue;
		}
		if (arg == "-s" || arg == "--strip-all")
		{
			cfg.strip_all = true;
			continue;
		}
		if (arg == "-S" || arg == "--strip-debug")
		{
			cfg.strip_debug = true;
			continue;
		}
		if (arg == "--export-all")
		{
			cfg.export_all = true;
			continue;
		}
		if (arg == "--export-dynamic" || arg == "-E")
		{
			cfg.export_dynamic = true;
			continue;
		}
		if (arg == "--export-table")
		{
			cfg.export_table = true;
			continue;
		}
		if (arg == "--growable-table")
		{
			cfg.growable_table = true;
			continue;
		}
		if (arg == "--import-memory")
		{
			cfg.import_memory = true;
			cfg.export_memory = false;
			continue;
		}
		if (arg == "--export-memory")
		{
			cfg.export_memory = true;
			continue;
		}
		if (arg == "--shared-memory")
		{
			cfg.shared_memory = true;
			continue;
		}
		if (arg == "--import-table")
		{
			cfg.import_table = true;
			continue;
		}
		if (arg == "--allow-undefined" || arg == "--import-undefined")
		{
			cfg.allow_undefined = true;
			continue;
		}
		if (arg == "--stack-first")
		{
			cfg.stack_first = true;
			continue;
		}
		if (consume_val(i, arg, "--export", val))
		{
			cfg.explicit_exports.push_back(val);
			continue;
		}
		if (consume_val(i, arg, "-u", val) || consume_val(i, arg, "--undefined", val))
		{
			cfg.force_undefined.push_back(val);
			continue;
		}
		if (consume_val(i, arg, "--global-base", val))
		{
			(void)parse_u64(val, cfg.global_base);
			continue;
		}
		if (consume_val(i, arg, "--initial-memory", val) || consume_val(i, arg, "--initial-heap", val))
		{
			(void)parse_u64(val, cfg.initial_memory);
			continue;
		}
		if (consume_val(i, arg, "--max-memory", val))
		{
			(void)parse_u64(val, cfg.max_memory);
			continue;
		}
		if (arg == "-z" && i + 1u < args.size())
		{
			val = args[++i];
			if (val.starts_with("stack-size="))
			{
				(void)parse_u64(val.substr(11u), cfg.stack_size);
			}
			continue;
		}
		if (arg.starts_with("-zstack-size="))
		{
			(void)parse_u64(arg.substr(13u), cfg.stack_size);
			continue;
		}
		if (arg == "--whole-archive")
		{
			cur_whole_archive = true;
			continue;
		}
		if (arg == "--no-whole-archive")
		{
			cur_whole_archive = false;
			continue;
		}
		if (consume_val(i, arg, "-L", val) || consume_val(i, arg, "--library-path", val))
		{
			cfg.library_paths.push_back(val);
			continue;
		}
		if (arg.starts_with("-L") && arg.size() > 2u)
		{
			cfg.library_paths.push_back(arg.substr(2u));
			continue;
		}
		if (consume_val(i, arg, "-l", val) || consume_val(i, arg, "--library", val))
		{
			cfg.inputs.push_back(wasm_cli_input{val, true, cur_whole_archive});
			continue;
		}
		if (arg.starts_with("-l") && arg.size() > 2u)
		{
			cfg.inputs.push_back(wasm_cli_input{arg.substr(2u), true, cur_whole_archive});
			continue;
		}
		if (consume_val(i, arg, "--threads", val) || consume_val(i, arg, "--thread-count", val))
		{
			::std::uint64_t t{};
			if (parse_u64(val, t))
			{
				cfg.thread_count = static_cast<::std::size_t>(t);
			}
			continue;
		}
		if (consume_val(i, arg, "--thinlto-cache-dir", val))
		{
			cfg.lto.thinlto_cache_dir = val;
			continue;
		}
		if (consume_val(i, arg, "--thinlto-jobs", val))
		{
			::std::uint64_t j{};
			if (parse_u64(val, j))
			{
				cfg.lto.thinlto_jobs = static_cast<::std::uint32_t>(j);
			}
			continue;
		}
		if (arg == "--thinlto-index-only")
		{
			cfg.lto.thinlto_index_only = true;
			continue;
		}
		if (consume_val(i, arg, "--thinlto-index-only", val))
		{
			cfg.lto.thinlto_index_only = true;
			cfg.lto.thinlto_index_only_rsp = val;
			continue;
		}
		if (consume_val(i, arg, "-mllvm", val))
		{
			cfg.lto.mllvm_opts.push_back(val);
			continue;
		}
		if (arg[0] == '-')
		{
			continue;
		}
		cfg.inputs.push_back(wasm_cli_input{arg, false, cur_whole_archive});
	}
	(void)diag;
	return true;
}

} // namespace

errc link_wasm_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept
{
	::fast_ld::core::concurrent_bump_arena arena{};
	wasm_link_config cfg{};
	if (!parse_wasm_command_line(raw_args, num_raw_args, arena, cfg, diag))
	{
		return diag.code;
	}
	if (cfg.print_version_only && cfg.inputs.empty())
	{
		::fast_io::io::println(active_version_banner(), " (wasm-ld compatible)");
		return errc::ok;
	}
	if (cfg.print_help_only)
	{
		::fast_io::io::println(active_version_banner(), "\nUsage: wasm-ld [options] file...");
		return errc::ok;
	}

	::fast_ld::core::linker_thread_pool pool{cfg.thread_count};
	::fast_ld::core::library_search_cache lib_cache{};
	for (::std::string_view lp : cfg.library_paths)
	{
		lib_cache.add_directory(lp);
	}

	struct loaded_wasm_slice
	{
		::std::string_view display_path;
		::std::byte const *data;
		::std::size_t size;
		::std::uint32_t priority;
		bool is_lazy;
		bool is_bitcode;
	};
	fld_vec<::fast_ld::core::mapped_input_file> owned_files{};
	fld_vec<loaded_wasm_slice> slices{};
	::std::uint32_t next_prio{1u};

	pool.set_work_estimate(cfg.inputs.size(), 0u);
	fld_vec<::fast_ld::core::mapped_input_file> preopened_direct(cfg.inputs.size());
	fld_vec<bool> preopened_direct_ok(cfg.inputs.size(), false);
	if (cfg.inputs.size() >= 4u)
	{
		pool.parallel_for_index(cfg.inputs.size(), [&](::std::size_t ii, ::std::size_t) noexcept {
			if (cfg.inputs[ii].is_lib_flag)
			{
				return;
			}
#if defined(__cpp_exceptions)
			try
#endif
			{
				preopened_direct[ii] = ::fast_ld::core::mapped_input_file{cfg.inputs[ii].value};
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
		::fast_ld::core::mapped_input_file mf{};
		if (inp.is_lib_flag)
		{
			auto const ar_nm{::fast_io::concat_fast_io("lib", inp.value, ".a")};
			::std::string_view cands[2]{
				{ar_nm.data(), ar_nm.size()},
				inp.value};
			if (!lib_cache.try_open_candidates(cands, 2u, mf))
			{
				diag.code = errc::file_not_found;
				diag.message = ::fast_io::concat_fast_io("wasm-ld: cannot find -l", inp.value);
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
				diag.message = ::fast_io::concat_fast_io("wasm-ld: cannot open file ", inp.value);
				return diag.code;
			}
#endif
		}

		::std::byte const *ptr{mf.data()};
		::std::size_t const sz{mf.size()};
		::std::string_view const dpath{arena.intern_string(mf.path())};
		auto const kind{::fast_ld::core::classify_input_bytes(ptr, sz)};
		owned_files.push_back(::std::move(mf));

		if (kind == ::fast_ld::core::input_magic_kind::wasm_object)
		{
			slices.push_back(loaded_wasm_slice{dpath, ptr, sz, next_prio++, false, false});
		}
		else if (kind == ::fast_ld::core::input_magic_kind::llvm_bitcode)
		{
			slices.push_back(loaded_wasm_slice{dpath, ptr, sz, next_prio++, false, true});
		}
		else if (kind == ::fast_ld::core::input_magic_kind::archive)
		{
			fld_vec<::fast_ld::core::archive_member_slice> members{};
			if (!::fast_ld::core::parse_archive_members(ptr, sz, arena, members))
			{
				diag.code = errc::corrupted_object;
				diag.message = ::fast_io::concat_fast_io("wasm-ld: corrupted archive ", dpath);
				return diag.code;
			}
			for (auto const &mem : members)
			{
				auto const mk{::fast_ld::core::classify_input_bytes(mem.data, mem.size)};
				::std::string_view const mdisp{
					arena.intern_string(::fast_io::concat_fast_io(dpath, "(", mem.name, ")"))};
				if (mk == ::fast_ld::core::input_magic_kind::wasm_object)
				{
					slices.push_back(loaded_wasm_slice{mdisp, mem.data, mem.size, next_prio++, !inp.whole_archive, false});
				}
				else if (mk == ::fast_ld::core::input_magic_kind::llvm_bitcode)
				{
					slices.push_back(loaded_wasm_slice{mdisp, mem.data, mem.size, next_prio++, !inp.whole_archive, true});
				}
			}
		}
		else
		{
			diag.code = errc::corrupted_object;
			diag.message = ::fast_io::concat_fast_io("wasm-ld: unrecognized file format ", dpath);
			return diag.code;
		}
	}

	if (slices.empty())
	{
		diag.code = errc::invalid_argument;
		diag.message = ::fast_io::concat_fast_io("wasm-ld: no input files");
		return diag.code;
	}

	fld_vec<wasm_object_file> objects{};
	fld_vec<::fast_ld::lto::bitcode_module_info> bitcodes{};
	fld_vec<bool> bc_alive{};
	fld_vec<::std::uint32_t> bc_prio{};

	for (auto const &sl : slices)
	{
		if (sl.is_bitcode)
		{
			::fast_ld::lto::bitcode_module_info bm{};
			bm.identifier = sl.display_path;
			bm.bitcode_data = sl.data;
			bm.bitcode_size = sl.size;
			bitcodes.push_back(::std::move(bm));
			bc_alive.push_back(!sl.is_lazy);
			bc_prio.push_back(sl.priority);
		}
		else
		{
			wasm_object_file obj{};
			obj.file_id = static_cast<::std::uint32_t>(objects.size());
			obj.priority_order = sl.priority;
			obj.display_path = sl.display_path;
			obj.raw_data = sl.data;
			obj.raw_size = sl.size;
			obj.is_lazy = sl.is_lazy;
			obj.alive.store(!sl.is_lazy, ::std::memory_order_relaxed);
			objects.push_back(::std::move(obj));
		}
	}

	{
		::std::size_t total_wasm_in_bytes{};
		for (auto const &sl : slices)
		{
			total_wasm_in_bytes += sl.size;
		}
		pool.set_work_estimate(slices.size(), total_wasm_in_bytes);
	}

	// Parse Wasm objects & bitcode modules in parallel!
	::std::atomic<bool> failed{false};
	::std::mutex diag_mtx{};
	pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (failed.load(::std::memory_order_relaxed))
		{
			return;
		}
		link_diagnostic ldiag{};
		if (!parse_wasm_object(objects[i], ldiag))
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
		for (auto const &bm : bitcodes)
		{
			if (bm.target_triple.starts_with("wasm64"))
			{
				cfg.is_wasm64 = true;
			}
		}
	}
	for (auto const &o : objects)
	{
		if (o.is_wasm64)
		{
			cfg.is_wasm64 = true;
		}
	}

	// Build Concurrent Symbol Table & COMDAT Table
	::std::size_t est_syms{512u};
	for (auto const &o : objects)
	{
		est_syms += o.symbols.size();
	}
	for (auto const &b : bitcodes)
	{
		est_syms += b.symbols.size();
	}
	wasm_symtab_t symtab{est_syms};

	struct wasm_comdat_payload
	{
		::std::atomic<::std::uint64_t> winner{~::std::uint64_t{0}};
	};
	::fast_ld::core::concurrent_symbol_table<wasm_comdat_payload> comdat_tab{objects.size() * 8u + 64u};

	auto make_rank = [](wasm_sym_tier t, ::std::uint32_t prio, ::std::uint32_t sidx) constexpr noexcept -> ::std::uint64_t {
		return (static_cast<::std::uint64_t>(t) << 56u) |
			   ((static_cast<::std::uint64_t>(prio) & 0x00FFFFFFULL) << 24u) |
			   (static_cast<::std::uint64_t>(sidx) & 0x00FFFFFFULL);
	};
	auto try_claim = [](wasm_global_sym_payload &pl, ::std::uint64_t nrk) noexcept {
		::std::uint64_t cur{pl.best_rank.load(::std::memory_order_relaxed)};
		while (nrk < cur)
		{
			if (pl.best_rank.compare_exchange_weak(cur, nrk, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
			{
				break;
			}
		}
	};

	auto register_wasm_comdats = [&](wasm_object_file &obj) noexcept {
		for (auto const &cr : obj.comdats)
		{
			auto *cs{comdat_tab.get_or_insert(cr.name, [](auto &) noexcept {})};
			::std::uint64_t const my_key{(static_cast<::std::uint64_t>(obj.priority_order) << 32u) | obj.file_id};
			::std::uint64_t cur{cs->payload.winner.load(::std::memory_order_relaxed)};
			while (my_key < cur && !cs->payload.winner.compare_exchange_weak(cur, my_key, ::std::memory_order_relaxed))
			{
			}
		}
	};

	auto register_wasm_syms_after_comdat = [&](wasm_object_file &obj) noexcept {
		for (auto const &cr : obj.comdats)
		{
			auto const *cs{comdat_tab.find(cr.name)};
			::std::uint64_t const my_key{(static_cast<::std::uint64_t>(obj.priority_order) << 32u) | obj.file_id};
			if (cs != nullptr && cs->payload.winner.load(::std::memory_order_relaxed) != my_key)
			{
				for (auto const &[ek, ei] : cr.entries)
				{
					if (ek == 0u && ei < obj.data_segs.size())
					{
						obj.data_segs[ei].comdat_discarded = true;
						obj.data_segs[ei].alive = false;
					}
					else if (ek == 1u && ei >= obj.num_imported_funcs && (ei - obj.num_imported_funcs) < obj.funcs.size())
					{
						obj.funcs[ei - obj.num_imported_funcs].comdat_discarded = true;
						obj.funcs[ei - obj.num_imported_funcs].alive = false;
					}
				}
			}
		}

		for (::std::size_t si{}; si != obj.symbols.size(); ++si)
		{
			auto &sy{obj.symbols[si]};
			if ((sy.flags & WASM_SYM_BINDING_LOCAL) != 0u || sy.name.empty() || sy.kind == WASM_SYMTAB_SECTION)
			{
				continue;
			}
			// Skip definitions belonging to discarded COMDAT chunks!
			if ((sy.flags & WASM_SYM_UNDEFINED) == 0u)
			{
				if (sy.kind == WASM_SYMTAB_FUNCTION && sy.elem_idx >= obj.num_imported_funcs)
				{
					auto const df{sy.elem_idx - obj.num_imported_funcs};
					if (df < obj.funcs.size() && obj.funcs[df].comdat_discarded)
					{
						continue;
					}
				}
				else if (sy.kind == WASM_SYMTAB_DATA && sy.data_seg_idx < obj.data_segs.size() &&
						 obj.data_segs[sy.data_seg_idx].comdat_discarded)
				{
					continue;
				}
			}

			::std::uint64_t const h{sy.name_hash != 0u ? sy.name_hash : ::fast_ld::core::hash_symbol_name(sy.name)};
			auto *slot{symtab.get_or_insert_prehashed(sy.name, h, [](auto &) noexcept {})};
			sy.global_slot_ptr = slot;
			if ((sy.flags & WASM_SYM_EXPORTED) != 0u)
			{
				slot->payload.force_export.store(true, ::std::memory_order_relaxed);
			}
			if ((sy.flags & WASM_SYM_VISIBILITY_HIDDEN) != 0u)
			{
				slot->payload.hidden.store(true, ::std::memory_order_relaxed);
			}
			if ((sy.flags & WASM_SYM_UNDEFINED) != 0u)
			{
				if ((sy.flags & WASM_SYM_BINDING_WEAK) == 0u)
				{
					slot->payload.referenced.store(1u, ::std::memory_order_relaxed);
				}
				if (!slot->payload.undef_meta_claimed.exchange(true, ::std::memory_order_acq_rel))
				{
					slot->payload.import_module = sy.import_module;
					slot->payload.import_field = sy.name;
					slot->payload.kind = sy.kind;
					slot->payload.file_id = obj.file_id;
					slot->payload.sym_idx = static_cast<::std::uint32_t>(si);
				}
			}
			else
			{
				wasm_sym_tier const tier{((sy.flags & WASM_SYM_BINDING_WEAK) != 0u) ? wasm_sym_tier::weak_def : wasm_sym_tier::strong_def};
				try_claim(slot->payload, make_rank(tier, obj.priority_order, static_cast<::std::uint32_t>(si)));
			}
		}
	};

	auto register_wasm_obj = [&](wasm_object_file &obj) noexcept {
		register_wasm_comdats(obj);
		register_wasm_syms_after_comdat(obj);
	};

	if (!cfg.no_entry && !cfg.entry_symbol.empty())
	{
		auto *es{symtab.get_or_insert(cfg.entry_symbol, [](auto &) noexcept {})};
		es->payload.referenced.store(1u, ::std::memory_order_relaxed);
		es->payload.force_export.store(true, ::std::memory_order_relaxed);
	}
	for (::std::string_view ex : cfg.explicit_exports)
	{
		auto *s{symtab.get_or_insert(ex, [](auto &) noexcept {})};
		s->payload.referenced.store(1u, ::std::memory_order_relaxed);
		s->payload.force_export.store(true, ::std::memory_order_relaxed);
	}
	for (::std::string_view u : cfg.force_undefined)
	{
		auto *s{symtab.get_or_insert(u, [](auto &) noexcept {})};
		s->payload.referenced.store(1u, ::std::memory_order_relaxed);
	}

	pool.parallel_for_index(objects.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		if (objects[oi].alive.load(::std::memory_order_relaxed))
		{
			register_wasm_comdats(objects[oi]);
		}
	});
	pool.parallel_for_index(objects.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		if (objects[oi].alive.load(::std::memory_order_relaxed))
		{
			register_wasm_syms_after_comdat(objects[oi]);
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
				slot->payload.referenced.store(1u, ::std::memory_order_relaxed);
			}
			else if (bs.def_kind != ::fast_ld::lto::sym_def_kind::weak_undefined)
			{
				try_claim(slot->payload, make_rank(wasm_sym_tier::strong_def, bc_prio[bi], 0x800000u | static_cast<::std::uint32_t>(bi)));
			}
		}
	}

	// Lazy archive extraction loop for `.a` Wasm objects & bitcode!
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
				if ((sy.flags & (WASM_SYM_BINDING_LOCAL | WASM_SYM_UNDEFINED)) != 0u || sy.name.empty())
				{
					continue;
				}
				if (auto *slot{symtab.find(sy.name)};
					slot != nullptr && slot->payload.referenced.load(::std::memory_order_relaxed) != 0u &&
					static_cast<wasm_sym_tier>(slot->payload.best_rank.load(::std::memory_order_relaxed) >> 56u) == wasm_sym_tier::undefined)
				{
					needed = true;
					break;
				}
			}
			if (needed)
			{
				obj.alive.store(true, ::std::memory_order_relaxed);
				register_wasm_obj(obj);
				extracted = true;
			}
		}
		for (::std::size_t bi{}; bi != bitcodes.size(); ++bi)
		{
			if (bc_alive[bi])
			{
				continue;
			}
			for (auto const &bs : bitcodes[bi].symbols)
			{
				if (bs.def_kind != ::fast_ld::lto::sym_def_kind::undefined &&
					bs.def_kind != ::fast_ld::lto::sym_def_kind::weak_undefined)
				{
					if (auto *slot{symtab.find(bs.name)};
						slot != nullptr && slot->payload.referenced.load(::std::memory_order_relaxed) != 0u &&
						static_cast<wasm_sym_tier>(slot->payload.best_rank.load(::std::memory_order_relaxed) >> 56u) == wasm_sym_tier::undefined)
					{
						bc_alive[bi] = true;
						for (auto const &b2 : bitcodes[bi].symbols)
						{
							auto *s2{symtab.get_or_insert(b2.name, [](auto &) noexcept {})};
							if (b2.def_kind == ::fast_ld::lto::sym_def_kind::undefined)
							{
								s2->payload.referenced.store(1u, ::std::memory_order_relaxed);
							}
							else if (b2.def_kind != ::fast_ld::lto::sym_def_kind::weak_undefined)
							{
								try_claim(s2->payload, make_rank(wasm_sym_tier::strong_def, bc_prio[bi], 0x800000u | static_cast<::std::uint32_t>(bi)));
							}
						}
						extracted = true;
						break;
					}
				}
			}
		}
		if (!extracted)
		{
			break;
		}
	}

	// Compile Wasm ThinLTO / Full LTO bitcode modules via `libLTO`!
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
		if (!cfg.no_entry && !cfg.entry_symbol.empty())
		{
			preserved.push_back(cfg.entry_symbol);
		}
		for (::std::string_view ex : cfg.explicit_exports)
		{
			preserved.push_back(ex);
		}
		for (auto const &obj : objects)
		{
			if (obj.alive.load(::std::memory_order_relaxed))
			{
				for (auto const &sy : obj.symbols)
				{
					if (!sy.name.empty())
					{
						preserved.push_back(sy.name);
					}
				}
			}
		}
		if (cfg.export_all || cfg.export_dynamic)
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

		cfg.lto.pic = ::fast_ld::lto::pic_mode::static_non_pic;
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

		symtab.for_each_occupied([&](wasm_sym_slot_t &s) {
			::std::uint64_t const rk{s.payload.best_rank.load(::std::memory_order_relaxed)};
			if ((rk & 0x800000ULL) != 0ULL)
			{
				s.payload.best_rank.store(static_cast<::std::uint64_t>(wasm_sym_tier::undefined) << 56u, ::std::memory_order_relaxed);
			}
		});

		::std::size_t const base_n{objects.size()};
		for (::std::size_t li{}; li != lto_objs.size(); ++li)
		{
			wasm_object_file nobj{};
			nobj.file_id = static_cast<::std::uint32_t>(objects.size());
			nobj.priority_order = static_cast<::std::uint32_t>(0x700000u + li);
			nobj.display_path = lto_objs[li].identifier;
			nobj.raw_data = lto_objs[li].data;
			nobj.raw_size = lto_objs[li].size;
			nobj.alive.store(true, ::std::memory_order_relaxed);
			if (!parse_wasm_object(nobj, diag))
			{
				return diag.code;
			}
			objects.push_back(::std::move(nobj));
		}
		for (::std::size_t i{base_n}; i < objects.size(); ++i)
		{
			register_wasm_obj(objects[i]);
		}
		// Extract any archive libcalls newly referenced by LTO codegen!
		for (::std::size_t i{}; i < base_n; ++i)
		{
			if (objects[i].alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (auto const &sy : objects[i].symbols)
			{
				if ((sy.flags & (WASM_SYM_BINDING_LOCAL | WASM_SYM_UNDEFINED)) == 0u && !sy.name.empty())
				{
					if (auto *slot{symtab.find(sy.name)};
						slot != nullptr && slot->payload.referenced.load(::std::memory_order_relaxed) != 0u &&
						static_cast<wasm_sym_tier>(slot->payload.best_rank.load(::std::memory_order_relaxed) >> 56u) == wasm_sym_tier::undefined)
					{
						objects[i].alive.store(true, ::std::memory_order_relaxed);
						register_wasm_obj(objects[i]);
						break;
					}
				}
			}
		}
	}

	// Materialize winning Wasm symbol definitions!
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

	symtab.for_each_occupied([&](wasm_sym_slot_t &s) {
		auto &pl{s.payload};
		::std::uint64_t const rk{pl.best_rank.load(::std::memory_order_relaxed)};
		wasm_sym_tier const tier{static_cast<wasm_sym_tier>(rk >> 56u)};
		::std::uint32_t const prio{static_cast<::std::uint32_t>((rk >> 24u) & 0x00FFFFFFULL)};
		::std::uint32_t const sidx{static_cast<::std::uint32_t>(rk & 0x00FFFFFFULL)};
		pl.origin = tier;
		if (tier == wasm_sym_tier::strong_def || tier == wasm_sym_tier::weak_def)
		{
			::std::uint32_t const fid{prio < prio_to_obj.size() ? prio_to_obj[prio] : 0xFFFFFFFFu};
			if (fid != 0xFFFFFFFFu && sidx < objects[fid].symbols.size())
			{
				pl.file_id = fid;
				pl.sym_idx = sidx;
				pl.kind = objects[fid].symbols[sidx].kind;
			}
		}
	});

	// Pre-define standard synthetic Wasm linker symbols (`__stack_pointer`, `__wasm_call_ctors`, `__data_end`, `__heap_base`, etc.)!
	auto ensure_synth_data_sym = [&](::std::string_view nm) -> wasm_sym_slot_t * {
		auto *s{symtab.get_or_insert(nm, [](auto &) noexcept {})};
		if (s->payload.origin == wasm_sym_tier::undefined)
		{
			s->payload.origin = wasm_sym_tier::linker_synth;
			s->payload.kind = WASM_SYMTAB_DATA;
		}
		return s;
	};
	wasm_sym_slot_t *sym_stack_ptr{symtab.get_or_insert("__stack_pointer", [](auto &) noexcept {})};
	if (sym_stack_ptr->payload.origin == wasm_sym_tier::undefined)
	{
		sym_stack_ptr->payload.origin = wasm_sym_tier::linker_synth;
		sym_stack_ptr->payload.kind = WASM_SYMTAB_GLOBAL;
	}
	wasm_sym_slot_t *sym_call_ctors{symtab.get_or_insert("__wasm_call_ctors", [](auto &) noexcept {})};
	if (sym_call_ctors->payload.origin == wasm_sym_tier::undefined)
	{
		sym_call_ctors->payload.origin = wasm_sym_tier::linker_synth;
		sym_call_ctors->payload.kind = WASM_SYMTAB_FUNCTION;
	}
	wasm_sym_slot_t *sym_table{symtab.get_or_insert("__indirect_function_table", [](auto &) noexcept {})};
	if (sym_table->payload.origin == wasm_sym_tier::undefined)
	{
		sym_table->payload.origin = wasm_sym_tier::linker_synth;
		sym_table->payload.kind = WASM_SYMTAB_TABLE;
	}
	wasm_sym_slot_t *sym_data_end{ensure_synth_data_sym("__data_end")};
	wasm_sym_slot_t *sym_heap_base{ensure_synth_data_sym("__heap_base")};
	wasm_sym_slot_t *sym_heap_end{ensure_synth_data_sym("__heap_end")};
	wasm_sym_slot_t *sym_global_base{ensure_synth_data_sym("__global_base")};
	wasm_sym_slot_t *sym_memory_base{ensure_synth_data_sym("__memory_base")};
	wasm_sym_slot_t *sym_table_base{ensure_synth_data_sym("__table_base")};
	wasm_sym_slot_t *sym_stack_low{ensure_synth_data_sym("__stack_low")};
	wasm_sym_slot_t *sym_stack_high{ensure_synth_data_sym("__stack_high")};
	wasm_sym_slot_t *sym_dso_handle{ensure_synth_data_sym("__dso_handle")};

	// Mark-Sweep `--gc-sections` across Wasm function chunks, data chunks, and global chunks!
	if (cfg.gc_sections)
	{
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (auto &fc : obj.funcs)
			{
				fc.alive = false;
			}
			for (auto &dc : obj.data_segs)
			{
				dc.alive = ((dc.seg_flags & 4u) != 0u && !dc.comdat_discarded);
			}
			for (auto &gc : obj.globals)
			{
				gc.alive = false;
			}
		}

		struct gc_work_item
		{
			::std::uint8_t kind; // 0=func, 1=data, 2=global
			::std::uint32_t fid;
			::std::uint32_t idx;
		};
		fld_vec<gc_work_item> wq{};

		auto mark_target_sym = [&](wasm_object_file &ref_obj, wasm_sym_entry const &sy) {
			wasm_object_file *def_obj{};
			wasm_sym_entry const *def_sy{};
			if ((sy.flags & WASM_SYM_BINDING_LOCAL) != 0u)
			{
				def_obj = __builtin_addressof(ref_obj);
				def_sy = __builtin_addressof(sy);
			}
			else if (sy.global_slot_ptr != nullptr)
			{
				auto *slot{static_cast<wasm_sym_slot_t *>(sy.global_slot_ptr)};
				slot->payload.referenced.store(1u, ::std::memory_order_relaxed);
				if (slot->payload.origin == wasm_sym_tier::strong_def || slot->payload.origin == wasm_sym_tier::weak_def)
				{
					def_obj = __builtin_addressof(objects[slot->payload.file_id]);
					def_sy = __builtin_addressof(def_obj->symbols[slot->payload.sym_idx]);
				}
			}
			if (def_obj == nullptr || def_sy == nullptr || (def_sy->flags & WASM_SYM_UNDEFINED) != 0u)
			{
				return;
			}
			if (def_sy->kind == WASM_SYMTAB_FUNCTION && def_sy->elem_idx >= def_obj->num_imported_funcs)
			{
				::std::uint32_t const df{def_sy->elem_idx - def_obj->num_imported_funcs};
				if (df < def_obj->funcs.size() && !def_obj->funcs[df].comdat_discarded && !def_obj->funcs[df].alive)
				{
					def_obj->funcs[df].alive = true;
					wq.push_back(gc_work_item{0u, def_obj->file_id, df});
				}
			}
			else if (def_sy->kind == WASM_SYMTAB_DATA && def_sy->data_seg_idx < def_obj->data_segs.size())
			{
				::std::uint32_t const ds{def_sy->data_seg_idx};
				if (!def_obj->data_segs[ds].comdat_discarded && !def_obj->data_segs[ds].alive)
				{
					def_obj->data_segs[ds].alive = true;
					wq.push_back(gc_work_item{1u, def_obj->file_id, ds});
				}
			}
			else if (def_sy->kind == WASM_SYMTAB_GLOBAL && def_sy->elem_idx >= def_obj->num_imported_globals)
			{
				::std::uint32_t const dg{def_sy->elem_idx - def_obj->num_imported_globals};
				if (dg < def_obj->globals.size() && !def_obj->globals[dg].comdat_discarded && !def_obj->globals[dg].alive)
				{
					def_obj->globals[dg].alive = true;
					wq.push_back(gc_work_item{2u, def_obj->file_id, dg});
				}
			}
		};

		// Roots: entry point, explicit exports, `WASM_SYM_EXPORTED` / `WASM_SYM_NO_STRIP`, `export_all`, and `WASM_INIT_FUNCS`!
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (auto const &inf : obj.init_funcs)
			{
				if (inf.sym_idx < obj.symbols.size())
				{
					mark_target_sym(obj, obj.symbols[inf.sym_idx]);
				}
			}
			for (auto const &sy : obj.symbols)
			{
				if ((sy.flags & (WASM_SYM_EXPORTED | WASM_SYM_NO_STRIP)) != 0u ||
					(cfg.export_all && (sy.flags & (WASM_SYM_BINDING_LOCAL | WASM_SYM_VISIBILITY_HIDDEN | WASM_SYM_UNDEFINED)) == 0u))
				{
					mark_target_sym(obj, sy);
				}
			}
		}
		symtab.for_each_occupied([&](wasm_sym_slot_t &s) {
			if ((s.payload.force_export.load(::std::memory_order_relaxed) ||
				 (!cfg.no_entry && s.name() == cfg.entry_symbol)) &&
				(s.payload.origin == wasm_sym_tier::strong_def || s.payload.origin == wasm_sym_tier::weak_def))
			{
				auto &dobj{objects[s.payload.file_id]};
				mark_target_sym(dobj, dobj.symbols[s.payload.sym_idx]);
			}
		});

		::std::size_t head{};
		while (head < wq.size())
		{
			auto const it{wq[head++]};
			auto &obj{objects[it.fid]};
			if (it.kind == 0u)
			{
				for (auto const &rr : obj.funcs[it.idx].relocs)
				{
					if (rr.sym_idx < obj.symbols.size())
					{
						mark_target_sym(obj, obj.symbols[rr.sym_idx]);
					}
				}
			}
			else if (it.kind == 1u)
			{
				for (auto const &rr : obj.data_segs[it.idx].relocs)
				{
					if (rr.sym_idx < obj.symbols.size())
					{
						mark_target_sym(obj, obj.symbols[rr.sym_idx]);
					}
				}
			}
		}
	}

	// Deduplicate Function Signatures (`Type` section) & Collect Imported Functions + Live Defined Functions!
	fld_vec<wasm_functype> out_types{};
	auto intern_functype = [&](wasm_functype const &ft) -> ::std::uint32_t {
		for (::std::uint32_t ti{}; ti != out_types.size(); ++ti)
		{
			if (out_types[ti] == ft)
			{
				return ti;
			}
		}
		::std::uint32_t const idx{static_cast<::std::uint32_t>(out_types.size())};
		out_types.push_back(ft);
		return idx;
	};

	// Type 0: `() -> ()` (used by synthesized `__wasm_call_ctors`!)
	::std::uint32_t const void_to_void_type{intern_functype(wasm_functype{})};

	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		obj.out_type_map.resize(obj.types.size());
		for (::std::size_t ti{}; ti != obj.types.size(); ++ti)
		{
			obj.out_type_map[ti] = intern_functype(obj.types[ti]);
		}
	}

	// Scan live relocations to find which undefined imports are ACTUALLY referenced + which functions need `__indirect_function_table` slots!
	fld_vec<wasm_sym_slot_t *> imported_func_syms{};
	struct local_table_func
	{
		::std::uint32_t fid;
		::std::uint32_t def_idx;
		::std::uint32_t table_slot;
	};
	fld_vec<local_table_func> local_table_funcs{};
	fld_vec<wasm_sym_slot_t *> global_table_funcs{};

	auto check_reloc_ref = [&](wasm_object_file &obj, wasm_reloc_rec const &rr) -> bool {
		if (rr.sym_idx >= obj.symbols.size())
		{
			return true;
		}
		auto const &sy{obj.symbols[rr.sym_idx]};
		bool const is_tbl_rel{
			rr.type == R_WASM_TABLE_INDEX_SLEB || rr.type == R_WASM_TABLE_INDEX_I32 ||
			rr.type == R_WASM_TABLE_INDEX_REL_SLEB || rr.type == R_WASM_TABLE_INDEX_SLEB64 ||
			rr.type == R_WASM_TABLE_INDEX_I64};

		if ((sy.flags & WASM_SYM_BINDING_LOCAL) != 0u)
		{
			if (is_tbl_rel && sy.kind == WASM_SYMTAB_FUNCTION && sy.elem_idx >= obj.num_imported_funcs)
			{
				::std::uint32_t const df{sy.elem_idx - obj.num_imported_funcs};
				bool exists{};
				for (auto const &lt : local_table_funcs)
				{
					if (lt.fid == obj.file_id && lt.def_idx == df)
					{
						exists = true;
						break;
					}
				}
				if (!exists)
				{
					local_table_funcs.push_back(local_table_func{obj.file_id, df, 0u});
				}
			}
			return true;
		}

		auto *slot{static_cast<wasm_sym_slot_t *>(sy.global_slot_ptr)};
		if (slot == nullptr)
		{
			return true;
		}
		auto &pl{slot->payload};
		if (pl.origin == wasm_sym_tier::undefined)
		{
			// In Wasm/WASI, imports with explicit non-`env` module (e.g. `wasi_snapshot_preview1::fd_write`) are ALWAYS allowed Wasm host imports!
			bool const is_explicit_host_import{pl.import_module != "env" || cfg.allow_undefined || ((sy.flags & WASM_SYM_BINDING_WEAK) != 0u)};
			if (!is_explicit_host_import && pl.kind != WASM_SYMTAB_FUNCTION)
			{
				diag.code = errc::undefined_symbol;
				diag.message = ::fast_io::concat_fast_io("wasm-ld: undefined symbol: ", slot->name());
				return false;
			}
			if (pl.kind == WASM_SYMTAB_FUNCTION)
			{
				if (!is_explicit_host_import)
				{
					diag.code = errc::undefined_symbol;
					diag.message = ::fast_io::concat_fast_io("wasm-ld: undefined function symbol: ", slot->name());
					return false;
				}
				if (pl.undef_type_idx == 0xFFFFFFFFu)
				{
					// Extract signature from the referencing object's import entry!
					if (sy.elem_idx < obj.imported_func_type_indices.size())
					{
						::std::uint32_t const orig_t{obj.imported_func_type_indices[sy.elem_idx]};
						pl.undef_type_idx = (orig_t < obj.out_type_map.size()) ? obj.out_type_map[orig_t] : void_to_void_type;
					}
					else
					{
						pl.undef_type_idx = void_to_void_type;
					}
					pl.import_module = sy.import_module;
					pl.import_field = slot->name();
					imported_func_syms.push_back(slot);
				}
			}
		}
		if (is_tbl_rel && pl.kind == WASM_SYMTAB_FUNCTION)
		{
			if (!pl.needs_table_slot.exchange(true, ::std::memory_order_relaxed))
			{
				global_table_funcs.push_back(slot);
			}
		}
		return true;
	};

	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (auto const &fc : obj.funcs)
		{
			if (!fc.alive)
			{
				continue;
			}
			for (auto const &rr : fc.relocs)
			{
				if (!check_reloc_ref(obj, rr))
				{
					return diag.code;
				}
			}
		}
		for (auto const &dc : obj.data_segs)
		{
			if (!dc.alive)
			{
				continue;
			}
			for (auto const &rr : dc.relocs)
			{
				if (!check_reloc_ref(obj, rr))
				{
					return diag.code;
				}
			}
		}
	}

	// Assign Final Function Indices:
	// `[0 .. imported_func_syms.size())` = Wasm Host Imports
	// `[imported_func_syms.size()]`      = `__wasm_call_ctors` (synthesized!)
	// `[imported_func_syms.size() + 1 ..]` = Live Defined Functions!
	::std::uint32_t next_func_idx{};
	for (wasm_sym_slot_t *s : imported_func_syms)
	{
		s->payload.out_func_idx = next_func_idx++;
	}
	::std::uint32_t const ctors_func_idx{next_func_idx++};
	sym_call_ctors->payload.out_func_idx = ctors_func_idx;

	fld_vec<wasm_func_chunk *> live_funcs{};
	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (auto &fc : obj.funcs)
		{
			if (fc.alive)
			{
				fc.out_func_idx = next_func_idx++;
				live_funcs.push_back(__builtin_addressof(fc));
			}
		}
	}

	// Propagate `out_func_idx` to global function symbols:
	symtab.for_each_occupied([&](wasm_sym_slot_t &s) {
		auto &pl{s.payload};
		if ((pl.origin == wasm_sym_tier::strong_def || pl.origin == wasm_sym_tier::weak_def) &&
			pl.kind == WASM_SYMTAB_FUNCTION)
		{
			auto const &obj{objects[pl.file_id]};
			auto const &sy{obj.symbols[pl.sym_idx]};
			if (sy.elem_idx >= obj.num_imported_funcs)
			{
				::std::uint32_t const df{sy.elem_idx - obj.num_imported_funcs};
				if (df < obj.funcs.size())
				{
					pl.out_func_idx = obj.funcs[df].out_func_idx;
				}
			}
		}
	});

	// Assign `__indirect_function_table` slots (`1 .. K`, slot 0 is null trap!)
	::std::uint32_t next_table_slot{1u};
	fld_vec<::std::uint32_t> table_elem_func_indices{};
	for (auto &lt : local_table_funcs)
	{
		::std::uint32_t const fidx{objects[lt.fid].funcs[lt.def_idx].out_func_idx};
		if (fidx != 0xFFFFFFFFu)
		{
			lt.table_slot = next_table_slot++;
			objects[lt.fid].funcs[lt.def_idx].local_table_slot = lt.table_slot;
			table_elem_func_indices.push_back(fidx);
		}
	}
	for (wasm_sym_slot_t *s : global_table_funcs)
	{
		if (s->payload.out_func_idx != 0xFFFFFFFFu)
		{
			s->payload.out_table_slot = next_table_slot++;
			table_elem_func_indices.push_back(s->payload.out_func_idx);
		}
	}

	// Assign Globals: Global 0 = `__stack_pointer` (mutable `i32`/`i64`), followed by any live defined globals!
	::std::uint32_t next_global_idx{};
	sym_stack_ptr->payload.out_global_idx = next_global_idx++;
	fld_vec<wasm_global_chunk *> live_globals{};
	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (auto &gc : obj.globals)
		{
			if (!cfg.gc_sections || gc.alive)
			{
				gc.out_global_idx = next_global_idx++;
				live_globals.push_back(__builtin_addressof(gc));
			}
		}
	}
	symtab.for_each_occupied([&](wasm_sym_slot_t &s) {
		auto &pl{s.payload};
		if ((pl.origin == wasm_sym_tier::strong_def || pl.origin == wasm_sym_tier::weak_def) &&
			pl.kind == WASM_SYMTAB_GLOBAL)
		{
			auto const &obj{objects[pl.file_id]};
			auto const &sy{obj.symbols[pl.sym_idx]};
			if (sy.elem_idx >= obj.num_imported_globals)
			{
				::std::uint32_t const dg{sy.elem_idx - obj.num_imported_globals};
				if (dg < obj.globals.size())
				{
					pl.out_global_idx = obj.globals[dg].out_global_idx;
				}
			}
		}
	});

	// Layout Linear Memory (`--stack-first`: `[0 .. stack_high]` stack, then `.rodata`/`.data`, then `.bss`, then `__heap_base`)!
	::std::uint64_t const stack_sz_aligned{::fast_ld::core::align_up(cfg.stack_size, 16ULL)};
	::std::uint64_t const stack_low_va{cfg.stack_first ? 0ULL : 0ULL};
	::std::uint64_t const stack_high_va{stack_sz_aligned};
	::std::uint64_t mem_cursor{cfg.stack_first ? stack_high_va : cfg.global_base};
	::std::uint64_t const global_base_va{mem_cursor};

	// Merge active non-BSS data segments first, then BSS (`.bss*` / all-zero segments) so `.bss` takes ZERO bytes on disk!
	auto is_bss_seg = [](wasm_data_chunk const &dc) noexcept -> bool {
		if (dc.name.starts_with(".bss") || dc.name.starts_with(".tbss"))
		{
			return true;
		}
		for (::std::uint32_t i{}; i != dc.size; ++i)
		{
			if (dc.bytes[i] != ::std::byte{0})
			{
				return false;
			}
		}
		return dc.relocs.empty() && dc.size >= 64u;
	};

	fld_vec<wasm_data_chunk *> active_data_chunks{};
	fld_vec<wasm_data_chunk *> bss_data_chunks{};
	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (auto &dc : obj.data_segs)
		{
			if (!dc.alive)
			{
				continue;
			}
			if (is_bss_seg(dc))
			{
				bss_data_chunks.push_back(__builtin_addressof(dc));
			}
			else
			{
				active_data_chunks.push_back(__builtin_addressof(dc));
			}
		}
	}

	::std::uint64_t const active_data_base_va{mem_cursor};
	for (wasm_data_chunk *dc : active_data_chunks)
	{
		::std::uint64_t const align_bytes{1ULL << (dc->align_p2 > 20u ? 20u : dc->align_p2)};
		mem_cursor = ::fast_ld::core::align_up(mem_cursor, align_bytes);
		dc->out_mem_addr = mem_cursor;
		mem_cursor += dc->size;
	}
	::std::uint64_t const active_data_end_va{mem_cursor};

	for (wasm_data_chunk *dc : bss_data_chunks)
	{
		::std::uint64_t const align_bytes{1ULL << (dc->align_p2 > 20u ? 20u : dc->align_p2)};
		mem_cursor = ::fast_ld::core::align_up(mem_cursor, align_bytes);
		dc->out_mem_addr = mem_cursor;
		mem_cursor += dc->size;
	}

	::std::uint64_t const data_end_va{mem_cursor};
	::std::uint64_t const heap_base_va{::fast_ld::core::align_up(data_end_va, 16ULL)};
	constexpr ::std::uint64_t wasm_page_bytes{65536ULL};
	::std::uint64_t initial_pages{::fast_ld::core::align_up(heap_base_va == 0u ? 1u : heap_base_va, wasm_page_bytes) / wasm_page_bytes};
	if (cfg.initial_memory != 0u)
	{
		::std::uint64_t const req_pages{::fast_ld::core::align_up(cfg.initial_memory, wasm_page_bytes) / wasm_page_bytes};
		if (req_pages > initial_pages)
		{
			initial_pages = req_pages;
		}
	}
	if (initial_pages < 2u)
	{
		initial_pages = 2u; // At least 128 KiB initial linear memory (stack + initial heap page)
	}
	::std::uint64_t const heap_end_va{initial_pages * wasm_page_bytes};

	// Finalize all Data symbol addresses!
	sym_data_end->payload.out_mem_addr = data_end_va;
	sym_heap_base->payload.out_mem_addr = heap_base_va;
	sym_heap_end->payload.out_mem_addr = heap_end_va;
	sym_global_base->payload.out_mem_addr = global_base_va;
	sym_memory_base->payload.out_mem_addr = 0ULL;
	sym_table_base->payload.out_mem_addr = 1ULL;
	sym_stack_low->payload.out_mem_addr = stack_low_va;
	sym_stack_high->payload.out_mem_addr = stack_high_va;
	sym_dso_handle->payload.out_mem_addr = global_base_va;

	symtab.for_each_occupied([&](wasm_sym_slot_t &s) {
		auto &pl{s.payload};
		if ((pl.origin == wasm_sym_tier::strong_def || pl.origin == wasm_sym_tier::weak_def) &&
			pl.kind == WASM_SYMTAB_DATA)
		{
			auto const &obj{objects[pl.file_id]};
			auto const &sy{obj.symbols[pl.sym_idx]};
			if ((sy.flags & WASM_SYM_ABSOLUTE) != 0u)
			{
				pl.out_mem_addr = sy.data_offset;
			}
			else if (sy.data_seg_idx < obj.data_segs.size())
			{
				pl.out_mem_addr = obj.data_segs[sy.data_seg_idx].out_mem_addr + sy.data_offset;
			}
		}
	});

	// Synthesize `__wasm_call_ctors` body calling all live `WASM_INIT_FUNCS` sorted by `priority`!
	struct resolved_ctor
	{
		::std::uint32_t priority;
		::std::uint32_t file_order;
		::std::uint32_t func_idx;
		::std::uint32_t num_results;
	};
	fld_vec<resolved_ctor> ctors{};
	for (auto const &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (auto const &inf : obj.init_funcs)
		{
			if (inf.sym_idx >= obj.symbols.size())
			{
				continue;
			}
			auto const &sy{obj.symbols[inf.sym_idx]};
			::std::uint32_t fidx{0xFFFFFFFFu};
			::std::uint32_t nres{};
			if ((sy.flags & WASM_SYM_BINDING_LOCAL) != 0u)
			{
				if (sy.elem_idx >= obj.num_imported_funcs && (sy.elem_idx - obj.num_imported_funcs) < obj.funcs.size())
				{
					auto const &fc{obj.funcs[sy.elem_idx - obj.num_imported_funcs]};
					if (fc.alive)
					{
						fidx = fc.out_func_idx;
						nres = static_cast<::std::uint32_t>(obj.types[fc.type_idx].results.size());
					}
				}
			}
			else if (sy.global_slot_ptr != nullptr)
			{
				auto *slot{static_cast<wasm_sym_slot_t *>(sy.global_slot_ptr)};
				fidx = slot->payload.out_func_idx;
				if (slot->payload.file_id < objects.size())
				{
					auto const &dobj{objects[slot->payload.file_id]};
					auto const &dsy{dobj.symbols[slot->payload.sym_idx]};
					if (dsy.elem_idx >= dobj.num_imported_funcs &&
						(dsy.elem_idx - dobj.num_imported_funcs) < dobj.funcs.size())
					{
						auto const &fc{dobj.funcs[dsy.elem_idx - dobj.num_imported_funcs]};
						nres = static_cast<::std::uint32_t>(dobj.types[fc.type_idx].results.size());
					}
				}
			}
			if (fidx != 0xFFFFFFFFu)
			{
				ctors.push_back(resolved_ctor{inf.priority, obj.priority_order, fidx, nres});
			}
		}
	}
	::std::stable_sort(ctors.begin(), ctors.end(), [](resolved_ctor const &a, resolved_ctor const &b) noexcept {
		return (a.priority != b.priority) ? (a.priority < b.priority) : (a.file_order < b.file_order);
	});

	fld_vec<::std::byte> ctors_body{};
	ctors_body.push_back(::std::byte{0x00u}); // 0 local decls
	for (auto const &ct : ctors)
	{
		ctors_body.push_back(::std::byte{0x10u}); // call
		append_uleb(ctors_body, ct.func_idx);
		for (::std::uint32_t r{}; r != ct.num_results; ++r)
		{
			ctors_body.push_back(::std::byte{0x1Au}); // drop
		}
	}
	ctors_body.push_back(::std::byte{0x0Bu}); // end

	// ========================================================================
	// Assemble All Output Wasm Sections & Patch Relocations in Parallel!
	// ========================================================================

	// 1. Type Section
	fld_vec<::std::byte> sec_type{};
	append_uleb(sec_type, out_types.size());
	for (auto const &ft : out_types)
	{
		sec_type.push_back(::std::byte{0x60u});
		append_uleb(sec_type, ft.params.size());
		for (::std::uint8_t pt : ft.params)
		{
			sec_type.push_back(static_cast<::std::byte>(pt));
		}
		append_uleb(sec_type, ft.results.size());
		for (::std::uint8_t rt : ft.results)
		{
			sec_type.push_back(static_cast<::std::byte>(rt));
		}
	}

	// 2. Import Section (`--import-memory`, `--import-table`, plus imported host functions!)
	fld_vec<::std::byte> sec_import{};
	::std::size_t const num_imports{
		imported_func_syms.size() + (cfg.import_memory ? 1u : 0u) + (cfg.import_table ? 1u : 0u)};
	if (num_imports != 0u)
	{
		append_uleb(sec_import, num_imports);
		if (cfg.import_memory)
		{
			append_wasm_str(sec_import, "env");
			append_wasm_str(sec_import, "memory");
			sec_import.push_back(static_cast<::std::byte>(WASM_EXT_MEMORY));
			::std::uint8_t mflags{static_cast<::std::uint8_t>(
				(cfg.max_memory != 0u || cfg.shared_memory ? 1u : 0u) |
				(cfg.shared_memory ? 2u : 0u) |
				(cfg.is_wasm64 ? 4u : 0u))};
			sec_import.push_back(static_cast<::std::byte>(mflags));
			append_uleb(sec_import, initial_pages);
			if ((mflags & 1u) != 0u)
			{
				::std::uint64_t const max_p{cfg.max_memory != 0u ? (cfg.max_memory / wasm_page_bytes) : initial_pages};
				append_uleb(sec_import, max_p);
			}
		}
		if (cfg.import_table)
		{
			append_wasm_str(sec_import, "env");
			append_wasm_str(sec_import, "__indirect_function_table");
			sec_import.push_back(static_cast<::std::byte>(WASM_EXT_TABLE));
			sec_import.push_back(static_cast<::std::byte>(WASM_VAL_FUNCREF));
			sec_import.push_back(::std::byte{0x00u});
			append_uleb(sec_import, next_table_slot);
		}
		for (wasm_sym_slot_t *s : imported_func_syms)
		{
			append_wasm_str(sec_import, s->payload.import_module);
			append_wasm_str(sec_import, s->payload.import_field);
			sec_import.push_back(static_cast<::std::byte>(WASM_EXT_FUNC));
			append_uleb(sec_import, s->payload.undef_type_idx);
		}
	}

	// 3. Function Section (`__wasm_call_ctors` + `live_funcs`)
	fld_vec<::std::byte> sec_func{};
	append_uleb(sec_func, 1u + live_funcs.size());
	append_uleb(sec_func, void_to_void_type);
	for (wasm_func_chunk const *fc : live_funcs)
	{
		auto const &obj{objects[fc->file_id]};
		::std::uint32_t const mapped_t{(fc->type_idx < obj.out_type_map.size()) ? obj.out_type_map[fc->type_idx] : void_to_void_type};
		append_uleb(sec_func, mapped_t);
	}

	// 4. Table Section (unless `--import-table`)
	fld_vec<::std::byte> sec_table{};
	if (!cfg.import_table && (!table_elem_func_indices.empty() || cfg.export_table))
	{
		append_uleb(sec_table, 1u);
		sec_table.push_back(static_cast<::std::byte>(WASM_VAL_FUNCREF));
		if (cfg.growable_table)
		{
			sec_table.push_back(::std::byte{0x00u});
			append_uleb(sec_table, next_table_slot);
		}
		else
		{
			sec_table.push_back(::std::byte{0x01u});
			append_uleb(sec_table, next_table_slot);
			append_uleb(sec_table, next_table_slot);
		}
	}

	// 5. Memory Section (unless `--import-memory`)
	fld_vec<::std::byte> sec_mem{};
	if (!cfg.import_memory)
	{
		append_uleb(sec_mem, 1u);
		::std::uint8_t mflags{static_cast<::std::uint8_t>(
			(cfg.max_memory != 0u || cfg.shared_memory ? 1u : 0u) |
			(cfg.shared_memory ? 2u : 0u) |
			(cfg.is_wasm64 ? 4u : 0u))};
		sec_mem.push_back(static_cast<::std::byte>(mflags));
		append_uleb(sec_mem, initial_pages);
		if ((mflags & 1u) != 0u)
		{
			::std::uint64_t const max_p{cfg.max_memory != 0u ? (cfg.max_memory / wasm_page_bytes) : initial_pages};
			append_uleb(sec_mem, max_p);
		}
	}

	// 6. Global Section (`__stack_pointer` + `live_globals`)
	fld_vec<::std::byte> sec_global{};
	append_uleb(sec_global, 1u + live_globals.size());
	sec_global.push_back(static_cast<::std::byte>(cfg.is_wasm64 ? WASM_VAL_I64 : WASM_VAL_I32));
	sec_global.push_back(::std::byte{0x01u});                                      // mutable!
	sec_global.push_back(static_cast<::std::byte>(cfg.is_wasm64 ? 0x42u : 0x41u)); // i64.const / i32.const
	append_sleb(sec_global, static_cast<::std::int64_t>(stack_high_va));
	sec_global.push_back(::std::byte{0x0Bu});
	for (wasm_global_chunk const *gc : live_globals)
	{
		sec_global.push_back(static_cast<::std::byte>(gc->valtype));
		sec_global.push_back(static_cast<::std::byte>(gc->mutability));
		append_raw(sec_global, gc->init_expr, gc->init_expr_len);
	}

	// 7. Export Section (`memory`, `__indirect_function_table` if requested, entry point, explicit/annotated exports!)
	struct wasm_export_item
	{
		::std::string_view name;
		::std::uint8_t kind;
		::std::uint32_t idx;
	};
	fld_vec<wasm_export_item> exports{};
	if (cfg.export_memory && !cfg.import_memory)
	{
		exports.push_back(wasm_export_item{"memory", WASM_EXT_MEMORY, 0u});
	}
	if (cfg.export_table)
	{
		exports.push_back(wasm_export_item{"__indirect_function_table", WASM_EXT_TABLE, 0u});
	}

	// Check entry symbol existence when `!cfg.no_entry`:
	if (!cfg.no_entry && !cfg.entry_symbol.empty())
	{
		auto *es{symtab.find(cfg.entry_symbol)};
		if (es == nullptr || es->payload.origin == wasm_sym_tier::undefined || es->payload.out_func_idx == 0xFFFFFFFFu)
		{
			if (!cfg.is_reactor)
			{
				diag.code = errc::undefined_symbol;
				diag.message = ::fast_io::concat_fast_io("wasm-ld: entry symbol not defined (pass --no-entry for library): ", cfg.entry_symbol);
				return diag.code;
			}
		}
	}

	symtab.for_each_occupied([&](wasm_sym_slot_t &s) {
		auto const &pl{s.payload};
		if (pl.origin == wasm_sym_tier::undefined)
		{
			return;
		}
		bool const should_exp{
			pl.force_export.load(::std::memory_order_relaxed) ||
			(!cfg.no_entry && s.name() == cfg.entry_symbol) ||
			((cfg.export_all || cfg.export_dynamic) && !pl.hidden.load(::std::memory_order_relaxed) &&
			 pl.origin != wasm_sym_tier::linker_synth)};
		if (!should_exp)
		{
			return;
		}
		if (pl.kind == WASM_SYMTAB_FUNCTION && pl.out_func_idx != 0xFFFFFFFFu)
		{
			exports.push_back(wasm_export_item{s.name(), WASM_EXT_FUNC, pl.out_func_idx});
		}
		else if (pl.kind == WASM_SYMTAB_GLOBAL && pl.out_global_idx != 0xFFFFFFFFu)
		{
			exports.push_back(wasm_export_item{s.name(), WASM_EXT_GLOBAL, pl.out_global_idx});
		}
	});
	::fast_io::operations::parallel_qsort(pool, exports.begin(), exports.end(), [](wasm_export_item const &a, wasm_export_item const &b) noexcept {
		return a.name < b.name;
	});

	fld_vec<::std::byte> sec_export{};
	if (!exports.empty() && !cfg.relocatable)
	{
		append_uleb(sec_export, exports.size());
		for (auto const &ex : exports)
		{
			append_wasm_str(sec_export, ex.name);
			sec_export.push_back(static_cast<::std::byte>(ex.kind));
			append_uleb(sec_export, ex.idx);
		}
	}

	// 9. Element Section (populates `__indirect_function_table[1 .. 1+N)`)
	fld_vec<::std::byte> sec_elem{};
	if (!table_elem_func_indices.empty())
	{
		append_uleb(sec_elem, 1u);
		sec_elem.push_back(::std::byte{0x00u}); // active table 0
		sec_elem.push_back(::std::byte{0x41u}); // i32.const 1
		append_sleb(sec_elem, 1);
		sec_elem.push_back(::std::byte{0x0Bu});
		append_uleb(sec_elem, table_elem_func_indices.size());
		for (::std::uint32_t fidx : table_elem_func_indices)
		{
			append_uleb(sec_elem, fidx);
		}
	}

	// Pre-bake Direct-Wire L1-Resident `sym_lut` per live Wasm object in parallel across 32 threads!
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
			wasm_sym_lut_entry le{};
			if ((sy.flags & WASM_SYM_BINDING_LOCAL) != 0u)
			{
				if (sy.kind == WASM_SYMTAB_FUNCTION && sy.elem_idx >= obj.num_imported_funcs)
				{
					::std::uint32_t const df{sy.elem_idx - obj.num_imported_funcs};
					if (df < obj.funcs.size())
					{
						le.idx32 = (obj.funcs[df].out_func_idx != 0xFFFFFFFFu) ? obj.funcs[df].out_func_idx : 0u;
						le.table_slot = obj.funcs[df].local_table_slot;
					}
				}
				else if (sy.kind == WASM_SYMTAB_DATA && sy.data_seg_idx < obj.data_segs.size())
				{
					le.mem_addr = obj.data_segs[sy.data_seg_idx].out_mem_addr + sy.data_offset;
				}
				else if (sy.kind == WASM_SYMTAB_GLOBAL && sy.elem_idx >= obj.num_imported_globals)
				{
					::std::uint32_t const dg{sy.elem_idx - obj.num_imported_globals};
					if (dg < obj.globals.size())
					{
						le.idx32 = (obj.globals[dg].out_global_idx != 0xFFFFFFFFu) ? obj.globals[dg].out_global_idx : 0u;
					}
				}
			}
			else if (sy.global_slot_ptr != nullptr)
			{
				auto const &pl{static_cast<wasm_sym_slot_t const *>(sy.global_slot_ptr)->payload};
				if (sy.kind == WASM_SYMTAB_GLOBAL)
				{
					le.idx32 = (pl.out_global_idx != 0xFFFFFFFFu) ? pl.out_global_idx : 0u;
				}
				else
				{
					le.idx32 = (pl.out_func_idx != 0xFFFFFFFFu) ? pl.out_func_idx : 0u;
				}
				le.table_slot = pl.out_table_slot;
				le.mem_addr = pl.out_mem_addr;
			}
			obj.sym_lut[si] = le;
		}
	});

	// 10 & 11. Compute Exact `Code` & `Data` Section Sizes (Zero Intermediate Heap Buffers — Direct Zero-Copy Output Scatter!)
	::std::size_t code_payload_bytes{
		uleb128_size(1u + live_funcs.size()) + uleb128_size(ctors_body.size()) + ctors_body.size()};
	for (wasm_func_chunk *fc : live_funcs)
	{
		code_payload_bytes += uleb128_size(fc->body_size);
		fc->out_code_body_off = static_cast<::std::uint32_t>(code_payload_bytes);
		code_payload_bytes += fc->body_size;
	}

	fld_vec<::std::byte> data_sec_prefix{};
	::std::size_t merged_data_sz{};
	if (active_data_end_va > active_data_base_va)
	{
		merged_data_sz = static_cast<::std::size_t>(active_data_end_va - active_data_base_va);
		append_uleb(data_sec_prefix, 1u);
		if (cfg.relocatable)
		{
			// In relocatable Wasm `.o` (`wasm-ld -r`), data segments are passive (`mode = 1`) or active at 0!
			data_sec_prefix.push_back(::std::byte{0x00u});
			data_sec_prefix.push_back(static_cast<::std::byte>(cfg.is_wasm64 ? 0x42u : 0x41u));
			append_sleb(data_sec_prefix, 0);
			data_sec_prefix.push_back(::std::byte{0x0Bu});
		}
		else
		{
			data_sec_prefix.push_back(::std::byte{0x00u}); // active memory 0
			data_sec_prefix.push_back(static_cast<::std::byte>(cfg.is_wasm64 ? 0x42u : 0x41u));
			append_sleb(data_sec_prefix, static_cast<::std::int64_t>(active_data_base_va));
			data_sec_prefix.push_back(::std::byte{0x0Bu});
		}
		append_uleb(data_sec_prefix, merged_data_sz);
	}
	::std::size_t const data_payload_bytes{
		merged_data_sz != 0u ? (data_sec_prefix.size() + merged_data_sz) : 0u};

	// Optional `linking` v2 + `reloc.CODE` + `reloc.DATA` custom sections for `wasm-ld -r` relocatable object output!
	fld_vec<::std::byte> sec_linking_custom{};
	fld_vec<::std::byte> sec_reloc_code{};
	fld_vec<::std::byte> sec_reloc_data{};
	if (cfg.relocatable)
	{
		append_wasm_str(sec_linking_custom, "linking");
		append_uleb(sec_linking_custom, 2u); // linking metadata version 2
		if (merged_data_sz != 0u)
		{
			fld_vec<::std::byte> seg_sub{};
			append_uleb(seg_sub, 1u);
			append_wasm_str(seg_sub, ".data");
			append_uleb(seg_sub, 3u); // align 2^3 = 8
			append_uleb(seg_sub, 0u);
			sec_linking_custom.push_back(static_cast<::std::byte>(WASM_SEGMENT_INFO));
			append_uleb(sec_linking_custom, seg_sub.size());
			append_raw(sec_linking_custom, seg_sub.data(), seg_sub.size());
		}
		fld_vec<::std::byte> sym_sub{};
		struct reloc_out_sym
		{
			::std::uint8_t kind;
			::std::uint32_t flags;
			::std::string_view name;
			::std::uint32_t elem_idx;
			::std::uint64_t data_off;
			::std::uint64_t data_sz;
		};
		fld_vec<reloc_out_sym> rsyms{};
		fld_vec<::std::uint32_t> func_to_rsym(next_func_idx, 0xFFFFFFFFu);
		fld_vec<::std::uint32_t> global_to_rsym(next_global_idx, 0xFFFFFFFFu);
		::std::uint32_t data_base_rsym{0xFFFFFFFFu};

		if (merged_data_sz != 0u)
		{
			data_base_rsym = static_cast<::std::uint32_t>(rsyms.size());
			rsyms.push_back(reloc_out_sym{WASM_SYMTAB_DATA, WASM_SYM_BINDING_LOCAL, ".data", 0u, 0u, merged_data_sz});
		}
		{
			global_to_rsym[sym_stack_ptr->payload.out_global_idx] = static_cast<::std::uint32_t>(rsyms.size());
			rsyms.push_back(reloc_out_sym{WASM_SYMTAB_GLOBAL, WASM_SYM_VISIBILITY_HIDDEN, "__stack_pointer", sym_stack_ptr->payload.out_global_idx, 0u, 0u});
		}
		for (wasm_sym_slot_t const *s : imported_func_syms)
		{
			func_to_rsym[s->payload.out_func_idx] = static_cast<::std::uint32_t>(rsyms.size());
			rsyms.push_back(reloc_out_sym{WASM_SYMTAB_FUNCTION, WASM_SYM_UNDEFINED, s->name(), s->payload.out_func_idx, 0u, 0u});
		}
		symtab.for_each_occupied([&](wasm_sym_slot_t &s) {
			auto const &pl{s.payload};
			if (pl.origin != wasm_sym_tier::strong_def && pl.origin != wasm_sym_tier::weak_def)
			{
				return;
			}
			::std::uint32_t fl{pl.origin == wasm_sym_tier::weak_def ? WASM_SYM_BINDING_WEAK : 0u};
			if (pl.hidden.load(::std::memory_order_relaxed))
			{
				fl |= WASM_SYM_VISIBILITY_HIDDEN;
			}
			if (pl.kind == WASM_SYMTAB_FUNCTION && pl.out_func_idx != 0xFFFFFFFFu)
			{
				if (func_to_rsym[pl.out_func_idx] == 0xFFFFFFFFu)
				{
					func_to_rsym[pl.out_func_idx] = static_cast<::std::uint32_t>(rsyms.size());
				}
				rsyms.push_back(reloc_out_sym{WASM_SYMTAB_FUNCTION, fl, s.name(), pl.out_func_idx, 0u, 0u});
			}
			else if (pl.kind == WASM_SYMTAB_DATA && merged_data_sz != 0u && pl.out_mem_addr >= active_data_base_va)
			{
				auto const &dsy{objects[pl.file_id].symbols[pl.sym_idx]};
				rsyms.push_back(reloc_out_sym{WASM_SYMTAB_DATA, fl, s.name(), 0u, pl.out_mem_addr - active_data_base_va, dsy.data_size});
			}
			else if (pl.kind == WASM_SYMTAB_GLOBAL && pl.out_global_idx != 0xFFFFFFFFu)
			{
				if (global_to_rsym[pl.out_global_idx] == 0xFFFFFFFFu)
				{
					global_to_rsym[pl.out_global_idx] = static_cast<::std::uint32_t>(rsyms.size());
				}
				rsyms.push_back(reloc_out_sym{WASM_SYMTAB_GLOBAL, fl, s.name(), pl.out_global_idx, 0u, 0u});
			}
		});
		// Ensure every live local function / global also has a local symbol entry so internal relocs remain valid!
		for (wasm_func_chunk const *fc : live_funcs)
		{
			if (fc->out_func_idx < func_to_rsym.size() && func_to_rsym[fc->out_func_idx] == 0xFFFFFFFFu)
			{
				func_to_rsym[fc->out_func_idx] = static_cast<::std::uint32_t>(rsyms.size());
				rsyms.push_back(reloc_out_sym{WASM_SYMTAB_FUNCTION, WASM_SYM_BINDING_LOCAL, fc->debug_name.empty() ? ".Lfunc" : fc->debug_name, fc->out_func_idx, 0u, 0u});
			}
		}
		for (wasm_global_chunk const *gc : live_globals)
		{
			if (gc->out_global_idx < global_to_rsym.size() && global_to_rsym[gc->out_global_idx] == 0xFFFFFFFFu)
			{
				global_to_rsym[gc->out_global_idx] = static_cast<::std::uint32_t>(rsyms.size());
				rsyms.push_back(reloc_out_sym{WASM_SYMTAB_GLOBAL, WASM_SYM_BINDING_LOCAL, ".Lglob", gc->out_global_idx, 0u, 0u});
			}
		}

		append_uleb(sym_sub, rsyms.size());
		for (auto const &rs : rsyms)
		{
			sym_sub.push_back(static_cast<::std::byte>(rs.kind));
			append_uleb(sym_sub, rs.flags);
			if (rs.kind == WASM_SYMTAB_FUNCTION || rs.kind == WASM_SYMTAB_GLOBAL)
			{
				append_uleb(sym_sub, rs.elem_idx);
				if ((rs.flags & WASM_SYM_UNDEFINED) == 0u)
				{
					append_wasm_str(sym_sub, rs.name);
				}
			}
			else if (rs.kind == WASM_SYMTAB_DATA)
			{
				append_wasm_str(sym_sub, rs.name);
				append_uleb(sym_sub, 0u); // seg 0
				append_uleb(sym_sub, rs.data_off);
				append_uleb(sym_sub, rs.data_sz);
			}
		}
		sec_linking_custom.push_back(static_cast<::std::byte>(WASM_SYMBOL_TABLE));
		append_uleb(sec_linking_custom, sym_sub.size());
		append_raw(sec_linking_custom, sym_sub.data(), sym_sub.size());

		// Compute 0-based Wasm section indices of `CODE` & `DATA` in output module:
		::std::uint32_t sec_idx_cur{};
		sec_idx_cur += (!sec_type.empty() ? 1u : 0u);
		sec_idx_cur += (!sec_import.empty() ? 1u : 0u);
		sec_idx_cur += (!sec_func.empty() ? 1u : 0u);
		sec_idx_cur += (!sec_table.empty() ? 1u : 0u);
		sec_idx_cur += (!sec_mem.empty() ? 1u : 0u);
		sec_idx_cur += (!sec_global.empty() ? 1u : 0u);
		sec_idx_cur += (!sec_export.empty() ? 1u : 0u);
		sec_idx_cur += (!sec_elem.empty() ? 1u : 0u);
		::std::uint32_t const out_code_sec_idx{sec_idx_cur};
		::std::uint32_t const out_data_sec_idx{sec_idx_cur + (code_payload_bytes != 0u ? 1u : 0u)};

		auto emit_reloc_entry = [&](fld_vec<::std::byte> &rbuf, wasm_object_file const &obj, ::std::uint32_t base_off, wasm_reloc_rec const &rr) -> bool {
			if (rr.type == R_WASM_TYPE_INDEX_LEB)
			{
				::std::uint32_t const mt{rr.sym_idx < obj.out_type_map.size() ? obj.out_type_map[rr.sym_idx] : 0u};
				rbuf.push_back(static_cast<::std::byte>(rr.type));
				append_uleb(rbuf, base_off + rr.offset);
				append_uleb(rbuf, mt);
				return true;
			}
			if (rr.sym_idx >= obj.sym_lut.size())
			{
				return false;
			}
			auto const &le{obj.sym_lut[rr.sym_idx]};
			if (rr.type == R_WASM_FUNCTION_INDEX_LEB || rr.type == R_WASM_TABLE_INDEX_SLEB ||
				rr.type == R_WASM_TABLE_INDEX_I32 || rr.type == R_WASM_TABLE_INDEX_REL_SLEB)
			{
				if (le.idx32 >= func_to_rsym.size() || func_to_rsym[le.idx32] == 0xFFFFFFFFu)
				{
					return false;
				}
				rbuf.push_back(static_cast<::std::byte>(rr.type));
				append_uleb(rbuf, base_off + rr.offset);
				append_uleb(rbuf, func_to_rsym[le.idx32]);
				return true;
			}
			if (rr.type == R_WASM_GLOBAL_INDEX_LEB || rr.type == R_WASM_GLOBAL_INDEX_I32)
			{
				if (le.idx32 >= global_to_rsym.size() || global_to_rsym[le.idx32] == 0xFFFFFFFFu)
				{
					return false;
				}
				rbuf.push_back(static_cast<::std::byte>(rr.type));
				append_uleb(rbuf, base_off + rr.offset);
				append_uleb(rbuf, global_to_rsym[le.idx32]);
				return true;
			}
			if (wasm_reloc_has_addend(rr.type) && data_base_rsym != 0xFFFFFFFFu)
			{
				rbuf.push_back(static_cast<::std::byte>(rr.type));
				append_uleb(rbuf, base_off + rr.offset);
				append_uleb(rbuf, data_base_rsym);
				append_sleb(rbuf, static_cast<::std::int64_t>(le.mem_addr - active_data_base_va) + rr.addend);
				return true;
			}
			return false;
		};

		fld_vec<::std::byte> rcode_entries{};
		::std::size_t rcode_cnt{};
		for (wasm_func_chunk const *fc : live_funcs)
		{
			auto const &obj{objects[fc->file_id]};
			for (auto const &rr : fc->relocs)
			{
				if (emit_reloc_entry(rcode_entries, obj, fc->out_code_body_off, rr))
				{
					++rcode_cnt;
				}
			}
		}
		if (rcode_cnt != 0u)
		{
			append_wasm_str(sec_reloc_code, "reloc.CODE");
			append_uleb(sec_reloc_code, out_code_sec_idx);
			append_uleb(sec_reloc_code, rcode_cnt);
			append_raw(sec_reloc_code, rcode_entries.data(), rcode_entries.size());
		}

		fld_vec<::std::byte> rdata_entries{};
		::std::size_t rdata_cnt{};
		for (wasm_data_chunk const *dc : active_data_chunks)
		{
			auto const &obj{objects[dc->file_id]};
			::std::uint32_t const base_in_data{static_cast<::std::uint32_t>(data_sec_prefix.size() + (dc->out_mem_addr - active_data_base_va))};
			for (auto const &rr : dc->relocs)
			{
				if (emit_reloc_entry(rdata_entries, obj, base_in_data, rr))
				{
					++rdata_cnt;
				}
			}
		}
		if (rdata_cnt != 0u)
		{
			append_wasm_str(sec_reloc_data, "reloc.DATA");
			append_uleb(sec_reloc_data, out_data_sec_idx);
			append_uleb(sec_reloc_data, rdata_cnt);
			append_raw(sec_reloc_data, rdata_entries.data(), rdata_entries.size());
		}
	}

	// 12. Optional `name` Custom Section (unless `--strip-all`)
	fld_vec<::std::byte> sec_name_custom{};
	if (!cfg.strip_all)
	{
		fld_vec<::std::byte> fn_sub{};
		::std::size_t named_cnt{1u + imported_func_syms.size()};
		for (wasm_func_chunk const *fc : live_funcs)
		{
			if (!fc->debug_name.empty())
			{
				++named_cnt;
			}
		}
		append_uleb(fn_sub, named_cnt);
		for (wasm_sym_slot_t const *s : imported_func_syms)
		{
			append_uleb(fn_sub, s->payload.out_func_idx);
			append_wasm_str(fn_sub, s->name());
		}
		append_uleb(fn_sub, ctors_func_idx);
		append_wasm_str(fn_sub, "__wasm_call_ctors");
		for (wasm_func_chunk const *fc : live_funcs)
		{
			if (!fc->debug_name.empty())
			{
				append_uleb(fn_sub, fc->out_func_idx);
				append_wasm_str(fn_sub, fc->debug_name);
			}
		}
		append_wasm_str(sec_name_custom, "name");
		sec_name_custom.push_back(::std::byte{0x01u}); // subsection 1: function names
		append_uleb(sec_name_custom, fn_sub.size());
		append_raw(sec_name_custom, fn_sub.data(), fn_sub.size());
	}

	// Multi-ISA `DWL-SIMD` + Direct-Wire L1 `sym_lut` Wasm Relocation Kernel (`PDEP` / `SVE2 BDEP` / `v4u32` SIMD)!
	auto apply_wasm_relocs_fast = [&](wasm_object_file const &obj,
									  ::std::byte *dst_base,
									  ::std::uint32_t chunk_sz,
									  wasm_reloc_rec const *rels,
									  ::std::size_t nrels) noexcept {
		wasm_sym_lut_entry const *lut_p{obj.sym_lut.data()};
		::std::size_t const lut_n{obj.sym_lut.size()};
		::std::uint32_t const *tmap_p{obj.out_type_map.data()};
		::std::size_t const tmap_n{obj.out_type_map.size()};
		::std::uint64_t const mem_sub{cfg.relocatable ? active_data_base_va : 0ULL};

		::std::size_t i{};
		while (i + 4u <= nrels)
		{
			::std::uint32_t offs[4];
			::std::uint32_t vals[4];
			bool batch4_ok{true};
			for (unsigned k{}; k != 4u; ++k)
			{
				wasm_reloc_rec const &rk{rels[i + k]};
				if (rk.offset + 5u > chunk_sz || (k != 0u && rk.offset <= rels[i + k - 1u].offset + 4u))
				{
					batch4_ok = false;
					break;
				}
				offs[k] = rk.offset;
				if (rk.type == R_WASM_FUNCTION_INDEX_LEB || rk.type == R_WASM_GLOBAL_INDEX_LEB)
				{
					if (rk.sym_idx >= lut_n)
					{
						batch4_ok = false;
						break;
					}
					vals[k] = lut_p[rk.sym_idx].idx32;
				}
				else if (rk.type == R_WASM_MEMORY_ADDR_LEB)
				{
					if (rk.sym_idx >= lut_n)
					{
						batch4_ok = false;
						break;
					}
					vals[k] = static_cast<::std::uint32_t>(static_cast<::std::int64_t>(lut_p[rk.sym_idx].mem_addr - mem_sub) + rk.addend);
				}
				else if (rk.type == R_WASM_TYPE_INDEX_LEB)
				{
					vals[k] = (rk.sym_idx < tmap_n) ? tmap_p[rk.sym_idx] : 0u;
				}
				else
				{
					batch4_ok = false;
					break;
				}
			}
			if (batch4_ok)
			{
				::fast_ld::core::simd_reloc::scatter_4x_uleb128_5(dst_base, offs, vals);
				i += 4u;
				continue;
			}
			break;
		}

		for (; i != nrels; ++i)
		{
			wasm_reloc_rec const &rr{rels[i]};
			if (rr.offset + 4u > chunk_sz)
			{
				continue;
			}
			::std::byte *loc{dst_base + rr.offset};
			if (rr.type == R_WASM_TYPE_INDEX_LEB)
			{
				if (rr.offset + 5u <= chunk_sz)
				{
					::fast_ld::core::write_padded_uleb128_5(loc, rr.sym_idx < tmap_n ? tmap_p[rr.sym_idx] : 0u);
				}
				continue;
			}
			if (rr.sym_idx >= lut_n)
			{
				continue;
			}
			wasm_sym_lut_entry const &le{lut_p[rr.sym_idx]};
			::std::int64_t const addr_with_add{static_cast<::std::int64_t>(le.mem_addr - mem_sub) + rr.addend};

			switch (rr.type)
			{
			case R_WASM_FUNCTION_INDEX_LEB:
			case R_WASM_GLOBAL_INDEX_LEB:
				if (rr.offset + 5u <= chunk_sz)
				{
					::fast_ld::core::write_padded_uleb128_5(loc, le.idx32);
				}
				break;
			case R_WASM_TABLE_INDEX_SLEB:
			case R_WASM_TABLE_INDEX_REL_SLEB:
				if (rr.offset + 5u <= chunk_sz)
				{
					::fast_ld::core::write_padded_sleb128_5(loc, static_cast<::std::int32_t>(le.table_slot));
				}
				break;
			case R_WASM_TABLE_INDEX_I32:
				::fast_ld::core::write_le<::std::uint32_t>(loc, le.table_slot);
				break;
			case R_WASM_TABLE_INDEX_SLEB64:
				if (rr.offset + 10u <= chunk_sz)
				{
					::fast_ld::core::write_padded_sleb128_10(loc, static_cast<::std::int64_t>(le.table_slot));
				}
				break;
			case R_WASM_TABLE_INDEX_I64:
				if (rr.offset + 8u <= chunk_sz)
				{
					::fast_ld::core::write_le<::std::uint64_t>(loc, le.table_slot);
				}
				break;
			case R_WASM_MEMORY_ADDR_LEB:
				if (rr.offset + 5u <= chunk_sz)
				{
					::fast_ld::core::write_padded_uleb128_5(loc, static_cast<::std::uint32_t>(addr_with_add));
				}
				break;
			case R_WASM_MEMORY_ADDR_SLEB:
			case R_WASM_MEMORY_ADDR_REL_SLEB:
			case 22u:
				if (rr.offset + 5u <= chunk_sz)
				{
					::fast_ld::core::write_padded_sleb128_5(loc, static_cast<::std::int32_t>(addr_with_add));
				}
				break;
			case R_WASM_MEMORY_ADDR_I32:
				::fast_ld::core::write_le<::std::uint32_t>(loc, static_cast<::std::uint32_t>(addr_with_add));
				break;
			case R_WASM_MEMORY_ADDR_LEB64:
				if (rr.offset + 10u <= chunk_sz)
				{
					::fast_ld::core::write_padded_uleb128_10(loc, static_cast<::std::uint64_t>(addr_with_add));
				}
				break;
			case R_WASM_MEMORY_ADDR_SLEB64:
			case R_WASM_MEMORY_ADDR_REL_SLEB64:
			case 23u:
				if (rr.offset + 10u <= chunk_sz)
				{
					::fast_ld::core::write_padded_sleb128_10(loc, addr_with_add);
				}
				break;
			case R_WASM_MEMORY_ADDR_I64:
				if (rr.offset + 8u <= chunk_sz)
				{
					::fast_ld::core::write_le<::std::uint64_t>(loc, static_cast<::std::uint64_t>(addr_with_add));
				}
				break;
			case R_WASM_GLOBAL_INDEX_I32:
				::fast_ld::core::write_le<::std::uint32_t>(loc, le.idx32);
				break;
			case R_WASM_TABLE_NUMBER_LEB:
				if (rr.offset + 5u <= chunk_sz)
				{
					::fast_ld::core::write_padded_uleb128_5(loc, 0u);
				}
				break;
			default:
				break;
			}
		}
	};

	// Calculate exact final `.wasm` binary size & scatter-write DIRECTLY into `transactional_output_file`!
	auto const wasm_sec_wire_size = [](fld_vec<::std::byte> const &payload) noexcept -> ::std::size_t {
		return payload.empty() ? 0u : (1u + uleb128_size(payload.size()) + payload.size());
	};
	auto const wasm_raw_wire_size = [](::std::size_t payload_sz) noexcept -> ::std::size_t {
		return payload_sz == 0u ? 0u : (1u + uleb128_size(payload_sz) + payload_sz);
	};
	::std::size_t const total_wasm_bytes{
		8u +
		wasm_sec_wire_size(sec_type) +
		wasm_sec_wire_size(sec_import) +
		wasm_sec_wire_size(sec_func) +
		wasm_sec_wire_size(sec_table) +
		wasm_sec_wire_size(sec_mem) +
		wasm_sec_wire_size(sec_global) +
		wasm_sec_wire_size(sec_export) +
		wasm_sec_wire_size(sec_elem) +
		wasm_raw_wire_size(code_payload_bytes) +
		wasm_raw_wire_size(data_payload_bytes) +
		wasm_sec_wire_size(sec_linking_custom) +
		wasm_sec_wire_size(sec_reloc_code) +
		wasm_sec_wire_size(sec_reloc_data) +
		wasm_sec_wire_size(sec_name_custom)};

#if defined(__cpp_exceptions)
	try
#endif
	{
		::fast_ld::core::transactional_output_file out{cfg.output_path, total_wasm_bytes, !cfg.relocatable};
		::std::byte *wp{out.data()};
		__builtin_memcpy(wp, "\0asm\x01\x00\x00\x00", 8u);
		wp += 8u;
		auto write_sec_direct = [&](::std::uint8_t sec_id, fld_vec<::std::byte> const &payload) noexcept {
			if (payload.empty())
			{
				return;
			}
			*wp++ = static_cast<::std::byte>(sec_id);
			wp += encode_uleb128(wp, payload.size());
			__builtin_memcpy(wp, payload.data(), payload.size());
			wp += payload.size();
		};
		write_sec_direct(WASM_SEC_TYPE, sec_type);
		write_sec_direct(WASM_SEC_IMPORT, sec_import);
		write_sec_direct(WASM_SEC_FUNCTION, sec_func);
		write_sec_direct(WASM_SEC_TABLE, sec_table);
		write_sec_direct(WASM_SEC_MEMORY, sec_mem);
		write_sec_direct(WASM_SEC_GLOBAL, sec_global);
		write_sec_direct(WASM_SEC_EXPORT, sec_export);
		write_sec_direct(WASM_SEC_ELEMENT, sec_elem);

		// Direct Zero-Copy 32-Core Parallel `WASM_SEC_CODE` Scatter & Multi-ISA `DWL-SIMD` Relocation Patching!
		if (code_payload_bytes != 0u)
		{
			*wp++ = static_cast<::std::byte>(WASM_SEC_CODE);
			wp += encode_uleb128(wp, code_payload_bytes);
			::std::byte *code_payload_ptr{wp};
			wp += code_payload_bytes;

			::std::size_t cur_off{};
			cur_off += encode_uleb128(code_payload_ptr + cur_off, 1u + live_funcs.size());
			cur_off += encode_uleb128(code_payload_ptr + cur_off, ctors_body.size());
			__builtin_memcpy(code_payload_ptr + cur_off, ctors_body.data(), ctors_body.size());
			cur_off += ctors_body.size();
			for (wasm_func_chunk *fc : live_funcs)
			{
				cur_off += encode_uleb128(code_payload_ptr + cur_off, fc->body_size);
				cur_off += fc->body_size;
			}

			pool.parallel_for_index(live_funcs.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
				wasm_func_chunk const *fc{live_funcs[fi]};
				::std::byte *dst{code_payload_ptr + fc->out_code_body_off};
				if (fc->body_size != 0u)
				{
					__builtin_memcpy(dst, fc->body, fc->body_size);
				}
				if (!fc->relocs.empty())
				{
					apply_wasm_relocs_fast(objects[fc->file_id], dst, fc->body_size, fc->relocs.data(), fc->relocs.size());
				}
			});
		}

		// Direct Zero-Copy 32-Core Parallel `WASM_SEC_DATA` Scatter & Multi-ISA `DWL-SIMD` Relocation Patching!
		if (data_payload_bytes != 0u)
		{
			*wp++ = static_cast<::std::byte>(WASM_SEC_DATA);
			wp += encode_uleb128(wp, data_payload_bytes);
			__builtin_memcpy(wp, data_sec_prefix.data(), data_sec_prefix.size());
			::std::byte *data_body_ptr{wp + data_sec_prefix.size()};
			wp += data_payload_bytes;

			__builtin_memset(data_body_ptr, 0, merged_data_sz);
			pool.parallel_for_index(active_data_chunks.size(), [&](::std::size_t di, ::std::size_t) noexcept {
				wasm_data_chunk const *dc{active_data_chunks[di]};
				::std::byte *dst{data_body_ptr + static_cast<::std::size_t>(dc->out_mem_addr - active_data_base_va)};
				if (dc->size != 0u)
				{
					__builtin_memcpy(dst, dc->bytes, dc->size);
				}
				if (!dc->relocs.empty())
				{
					apply_wasm_relocs_fast(objects[dc->file_id], dst, dc->size, dc->relocs.data(), dc->relocs.size());
				}
			});
		}

		write_sec_direct(WASM_SEC_CUSTOM, sec_linking_custom);
		write_sec_direct(WASM_SEC_CUSTOM, sec_reloc_code);
		write_sec_direct(WASM_SEC_CUSTOM, sec_reloc_data);
		write_sec_direct(WASM_SEC_CUSTOM, sec_name_custom);

		out.commit(!cfg.relocatable);
		::fast_ld::core::maybe_cli_fast_exit_ok();
		return errc::ok;
	}
#if defined(__cpp_exceptions)
	catch (::fast_io::error)
	{
		diag.code = errc::io_failure;
		diag.message = ::fast_io::concat_fast_io("wasm-ld: failed to write output ", cfg.output_path);
		return diag.code;
	}
#endif
}

} // namespace fast_ld::wasm
