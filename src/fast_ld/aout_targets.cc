#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string_view>

#include <fast_io.h>
#include <fast_io_freestanding.h>

#include <fast_ld/aout/aout_linker.h>
#include <fast_ld/core/arena_pool.h>
#include <fast_ld/core/concurrent_symtab.h>
#include <fast_ld/core/endian_simd.h>
#include <fast_ld/core/hash_buildid.h>
#include <fast_ld/core/input_engine.h>
#include <fast_ld/core/leb128_zstd_zlib.h>
#include <fast_ld/core/output_engine.h>
#include <fast_ld/core/simd_reloc.h>

namespace fast_ld::aout
{

namespace
{

enum class aout_output_format : ::std::uint8_t
{
	zmagic = 0,      // 0413 demand-paged executable (default)
	nmagic = 1,      // 0410 pure read-only text (`-n`)
	omagic = 2,      // 0407 impure executable (`-N`)
	qmagic = 3,      // 0314 Linux compact page-0-unmapped demand-paged (`-qmagic` / `--oformat=a.out-i386-linux`)
	relocatable = 4, // `-r` merged relocatable `OMAGIC` `.o`
	flat_binary = 5  // `--oformat=binary`
};

struct aout_link_config
{
	::std::string_view output_path{"a.out"};
	::std::string_view entry_symbol{"_start"};
	::std::uint32_t text_base_vaddr{0x1000u};
	bool has_explicit_text_base{};
	::std::uint16_t machine_id{MID_I386_V};
	aout_output_format format{aout_output_format::zmagic};
	bool strip_all{};
	bool gc_sections{};
	::std::size_t thread_count{};
	::fast_ld::core::fld_vec<::std::string_view> lib_dirs{};
	::fast_ld::core::fld_vec<::std::string_view> inputs{};
	::fast_ld::core::fld_vec<bool> input_is_lib{};
};

struct aout_norm_reloc
{
	::std::uint32_t r_address{};
	::std::uint32_t sym_num{};
	::std::uint8_t length_log2{}; // 0=1B, 1=2B, 2=4B, 3=8B
	bool pcrel{};
	bool is_extern{};

	[[nodiscard]] inline constexpr bool is_ext32_fast() const noexcept
	{
		return is_extern && length_log2 == 2u;
	}
};

struct aout_sym_payload
{
	// Rank: `(tier << 56) | (prio << 24) | sym_idx`: tier 1 = defined, tier 2 = common, tier 7 = undefined
	::std::atomic<::std::uint64_t> best_rank{7ULL << 56u};
	::std::atomic<::std::uint32_t> common_max_size{0u};
	::std::atomic<::std::uint32_t> flags{0u}; // bit 0 = referenced, bit 1 = duplicate strong
	::std::uint32_t file_id{0xFFFFFFFFu};
	::std::uint32_t sym_idx{0xFFFFFFFFu};
	::std::uint32_t final_va{0u};
	::std::uint32_t reloc_out_sym_idx{0u};
	::std::uint8_t seg_type{N_UNDF_V};
};

using aout_symtab_t = ::fast_ld::core::concurrent_symbol_table<aout_sym_payload>;
using aout_sym_slot_t = typename aout_symtab_t::slot_type;

struct aout_sym_ref
{
	::std::string_view name{};
	::std::uint64_t hash{};
	::std::uint64_t prefix8{};
	mutable aout_sym_slot_t *global_slot{};
	::std::uint32_t n_value{};
	::std::uint8_t n_type{};
	::std::int8_t n_other{};
	::std::int16_t n_desc{};
};

struct aout_object_file
{
	::std::uint32_t file_id{};
	::std::uint32_t priority_order{};
	::std::string_view display_path{};
	::std::byte const *raw_data{};
	::std::size_t raw_size{};
	bool is_lazy{};
	movable_atomic<bool> alive{true};

	::std::uint16_t mid{};
	::std::byte const *text_data{};
	::std::uint32_t text_size{};
	::std::byte const *data_data{};
	::std::uint32_t data_size{};
	::std::uint32_t bss_size{};

	// Output layout coordinates:
	::std::uint32_t out_text_off{};
	::std::uint32_t out_data_off{};
	::std::uint32_t out_bss_off{};
	::std::uint32_t out_text_va{};
	::std::uint32_t out_data_va{};
	::std::uint32_t out_bss_va{};

	::fast_ld::core::arena_span<aout_norm_reloc> text_relocs{};
	::fast_ld::core::arena_span<aout_norm_reloc> data_relocs{};
	::fast_ld::core::arena_span<aout_sym_ref> symbols{};
	::fast_ld::core::arena_span<::std::uint32_t> ext_sym_va_lut{};
};

[[nodiscard]] inline constexpr ::std::uint64_t
make_aout_rank(::std::uint8_t tier, ::std::uint32_t prio, ::std::uint32_t sym_idx) noexcept
{
	return (static_cast<::std::uint64_t>(tier) << 56u) |
		   ((static_cast<::std::uint64_t>(prio) & 0x00FFFFFFULL) << 24u) |
		   (static_cast<::std::uint64_t>(sym_idx) & 0x00FFFFFFULL);
}

[[nodiscard]] bool parse_aout_object(
	aout_object_file &obj,
	::fast_ld::core::concurrent_bump_arena &arena,
	link_diagnostic &diag) noexcept
{
	if (obj.raw_size < sizeof(aout_exec_hdr)) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): truncated exec header in ", obj.display_path);
		return false;
	}
	auto const *hdr{reinterpret_cast<aout_exec_hdr const *>(obj.raw_data)};
	::std::uint32_t const midmag{hdr->a_midmag};
	::std::uint16_t const mag{static_cast<::std::uint16_t>(midmag & 0xFFFFu)};
	if (mag != OMAGIC_V && mag != NMAGIC_V && mag != ZMAGIC_V && mag != QMAGIC_V) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): unrecognized a.out magic in ", obj.display_path);
		return false;
	}
	obj.mid = static_cast<::std::uint16_t>((midmag >> 16u) & 0x03FFu);
	obj.text_size = hdr->a_text;
	obj.data_size = hdr->a_data;
	obj.bss_size = hdr->a_bss;
	::std::uint32_t const syms_bytes{hdr->a_syms};
	::std::uint32_t const tr_bytes{hdr->a_trsize};
	::std::uint32_t const dr_bytes{hdr->a_drsize};

	::std::uint64_t cur{sizeof(aout_exec_hdr)};
	if (cur + obj.text_size + obj.data_size + tr_bytes + dr_bytes + syms_bytes > obj.raw_size) [[unlikely]]
	{
		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): section payload out of bounds in ", obj.display_path);
		return false;
	}
	obj.text_data = obj.raw_data + cur;
	cur += obj.text_size;
	obj.data_data = obj.raw_data + cur;
	cur += obj.data_size;

	auto decode_relocs = [&](::std::byte const *ptr, ::std::uint32_t bytes) noexcept -> ::fast_ld::core::arena_span<aout_norm_reloc> {
		::std::size_t const cnt{bytes / sizeof(aout_reloc_wire)};
		if (cnt == 0u)
		{
			return {};
		}
		auto const *raw{reinterpret_cast<aout_reloc_wire const *>(ptr)};
		auto *arr{arena.allocate_uninit_array<aout_norm_reloc>(cnt)};
		for (::std::size_t i{}; i != cnt; ++i)
		{
			::std::uint32_t const info{raw[i].r_info};
			arr[i] = aout_norm_reloc{
				raw[i].r_address,
				info & 0x00FFFFFFu,
				static_cast<::std::uint8_t>((info >> 25u) & 3u),
				((info >> 24u) & 1u) != 0u,
				((info >> 27u) & 1u) != 0u};
		}
		return {arr, cnt};
	};

	obj.text_relocs = decode_relocs(obj.raw_data + cur, tr_bytes);
	cur += tr_bytes;
	obj.data_relocs = decode_relocs(obj.raw_data + cur, dr_bytes);
	cur += dr_bytes;

	::std::byte const *sym_ptr{obj.raw_data + cur};
	cur += syms_bytes;
	::std::string_view strtab{};
	if (cur + 4u <= obj.raw_size)
	{
		::std::uint32_t const str_sz{::fast_ld::core::read_le<::std::uint32_t>(obj.raw_data + cur)};
		::std::size_t const avail{obj.raw_size - static_cast<::std::size_t>(cur)};
		::std::size_t const clamp_sz{(str_sz <= avail && str_sz >= 4u) ? str_sz : avail};
		strtab = ::std::string_view{reinterpret_cast<char const *>(obj.raw_data + cur), clamp_sz};
	}

	::std::size_t const nsyms{syms_bytes / sizeof(aout_nlist)};
	if (nsyms != 0u)
	{
		auto const *raw_syms{reinterpret_cast<aout_nlist const *>(sym_ptr)};
		auto *sarr{arena.allocate_uninit_array<aout_sym_ref>(nsyms)};
		for (::std::size_t i{}; i != nsyms; ++i)
		{
			aout_nlist const &nl{raw_syms[i]};
			aout_sym_ref &dst{sarr[i]};
			::std::uint32_t const sx{nl.n_strx};
			if (sx >= 4u && sx < strtab.size())
			{
				char const *p{strtab.data() + sx};
				dst.name = {p, ::fast_io::cstr_nlen(p, strtab.size() - sx)};
			}
			else
			{
				dst.name = {};
			}
			dst.global_slot = nullptr;
			dst.n_value = nl.n_value;
			dst.n_type = nl.n_type;
			dst.n_other = nl.n_other;
			dst.n_desc = nl.n_desc;
			if ((nl.n_type & N_EXT_V) != 0u && !dst.name.empty())
			{
				dst.hash = ::fast_ld::core::symbol_hash64(dst.name);
				dst.prefix8 = ::fast_ld::core::symbol_prefix8(dst.name);
			}
			else
			{
				dst.hash = 0ULL;
				dst.prefix8 = 0ULL;
			}
		}
		obj.symbols = {sarr, nsyms};
	}
	return true;
}

} // namespace

errc link_aout_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept
{
	::fast_ld::core::concurrent_bump_arena arena{};
	::fast_ld::core::fld_vec<::std::string_view> args{};
	::fast_ld::core::expand_response_arguments(raw_args, num_raw_args, arena, args);

	aout_link_config cfg{};
	for (::std::size_t i{}; i < args.size(); ++i)
	{
		::std::string_view const a{args[i]};
		if (a == "-v" || a == "--version")
		{
			::fast_io::io::println(::fast_ld::active_version_banner(), " [classic UNIX a.out engine]");
			return errc::ok;
		}
		if (a == "-o" && i + 1u < args.size())
		{
			cfg.output_path = args[++i];
		}
		else if (a.starts_with("-o") && a.size() > 2u)
		{
			cfg.output_path = a.substr(2u);
		}
		else if ((a == "-e" || a == "--entry") && i + 1u < args.size())
		{
			cfg.entry_symbol = args[++i];
		}
		else if (a == "-N" || a == "--omagic")
		{
			cfg.format = aout_output_format::omagic;
		}
		else if (a == "-n" || a == "--nmagic")
		{
			cfg.format = aout_output_format::nmagic;
		}
		else if (a == "-qmagic" || a == "--qmagic")
		{
			cfg.format = aout_output_format::qmagic;
		}
		else if (a == "-zmagic" || a == "--zmagic")
		{
			cfg.format = aout_output_format::zmagic;
		}
		else if (a == "-r" || a == "--relocatable")
		{
			cfg.format = aout_output_format::relocatable;
		}
		else if (a.starts_with("--oformat="))
		{
			::std::string_view const fmt{a.substr(10u)};
			if (fmt == "binary")
			{
				cfg.format = aout_output_format::flat_binary;
			}
			else if (fmt.find("linux") != ::std::string_view::npos)
			{
				cfg.format = aout_output_format::qmagic;
			}
			else
			{
				cfg.format = aout_output_format::zmagic;
			}
		}
		else if (a == "--oformat" && i + 1u < args.size())
		{
			::std::string_view const fmt{args[++i]};
			if (fmt == "binary")
			{
				cfg.format = aout_output_format::flat_binary;
			}
			else if (fmt.find("linux") != ::std::string_view::npos)
			{
				cfg.format = aout_output_format::qmagic;
			}
		}
		else if (a == "-m" && i + 1u < args.size())
		{
			::std::string_view const emu{args[++i]};
			if (emu.find("m68k") != ::std::string_view::npos)
			{
				cfg.machine_id = MID_M68K_V;
			}
			else if (emu.find("sparc") != ::std::string_view::npos)
			{
				cfg.machine_id = MID_SPARC_V;
			}
		}
		else if (a.starts_with("-Ttext="))
		{
			::std::uint64_t tv{};
			if (::fast_ld::core::scan_hex_u64_fast(a.substr(7u), tv))
			{
				cfg.text_base_vaddr = static_cast<::std::uint32_t>(tv);
				cfg.has_explicit_text_base = true;
			}
		}
		else if (a == "-Ttext" && i + 1u < args.size())
		{
			::std::uint64_t tv{};
			if (::fast_ld::core::scan_hex_u64_fast(args[++i], tv))
			{
				cfg.text_base_vaddr = static_cast<::std::uint32_t>(tv);
				cfg.has_explicit_text_base = true;
			}
		}
		else if (a == "-s" || a == "--strip-all")
		{
			cfg.strip_all = true;
		}
		else if (a == "--gc-sections")
		{
			cfg.gc_sections = true;
		}
		else if (a.starts_with("--threads=") || a.starts_with("--thread-count="))
		{
			::std::uint64_t tc{};
			auto const eq{a.find('=')};
			if (::fast_ld::core::scan_dec_u64_fast(a.substr(eq + 1u), tc))
			{
				cfg.thread_count = static_cast<::std::size_t>(tc);
			}
		}
		else if (a == "-L" && i + 1u < args.size())
		{
			cfg.lib_dirs.push_back(args[++i]);
		}
		else if (a.starts_with("-L") && a.size() > 2u)
		{
			cfg.lib_dirs.push_back(a.substr(2u));
		}
		else if (a == "-l" && i + 1u < args.size())
		{
			cfg.inputs.push_back(args[++i]);
			cfg.input_is_lib.push_back(true);
		}
		else if (a.starts_with("-l") && a.size() > 2u)
		{
			cfg.inputs.push_back(a.substr(2u));
			cfg.input_is_lib.push_back(true);
		}
		else if (!a.empty() && a[0] != '-')
		{
			cfg.inputs.push_back(a);
			cfg.input_is_lib.push_back(false);
		}
	}

	if (cfg.inputs.empty())
	{
		diag.code = errc::invalid_argument;
		diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): no input files specified");
		return diag.code;
	}

	// Resolve `-l<name>` paths via `library_search_cache` & open all input files IN PARALLEL across 32 threads!
	::fast_ld::core::library_search_cache lib_cache{};
	for (::std::string_view dir : cfg.lib_dirs)
	{
		lib_cache.add_directory(dir);
	}
	lib_cache.add_directory(".");

	::fast_ld::core::linker_thread_pool open_pool{
		::fast_ld::core::linker_thread_pool::choose_adaptive_threads(cfg.thread_count, cfg.inputs.size(), cfg.inputs.size() * 65536u)};
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> owned_files(cfg.inputs.size());
	::std::atomic<::std::size_t> open_err_idx{~::std::size_t{0}};
	::std::mutex lib_open_mtx{};
	open_pool.parallel_for_index(cfg.inputs.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (open_err_idx.load(::std::memory_order_relaxed) != ~::std::size_t{0})
		{
			return;
		}
		if (cfg.input_is_lib[i])
		{
			auto const cand{::fast_io::concat_fast_io("lib", cfg.inputs[i], ".a")};
			::std::string_view cands[2]{{cand.data(), cand.size()}, cfg.inputs[i]};
			::std::lock_guard<::std::mutex> lk{lib_open_mtx};
			if (!lib_cache.try_open_candidates(cands, 2u, owned_files[i]))
			{
				::std::size_t exp{~::std::size_t{0}};
				(void)open_err_idx.compare_exchange_strong(exp, i, ::std::memory_order_relaxed);
			}
			return;
		}
#if defined(__cpp_exceptions)
		try
#endif
		{
			owned_files[i] = ::fast_ld::core::mapped_input_file{cfg.inputs[i]};
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
			::std::size_t exp{~::std::size_t{0}};
			(void)open_err_idx.compare_exchange_strong(exp, i, ::std::memory_order_relaxed);
		}
#endif
	});
	if (::std::size_t const bad{open_err_idx.load(::std::memory_order_acquire)}; bad != ~::std::size_t{0})
	{
		diag.code = errc::file_not_found;
		diag.message = cfg.input_is_lib[bad]
						   ? ::fast_io::concat_fast_io("fast_ld(a.out): cannot find -l", cfg.inputs[bad])
						   : ::fast_io::concat_fast_io("fast_ld(a.out): cannot open input file ", cfg.inputs[bad]);
		return diag.code;
	}

	// Unpack direct `.o` files & `.a` archive members:
	::fast_ld::core::fld_vec<aout_object_file> objects{};
	::std::size_t live_cnt{};
	::std::size_t live_bytes{};
	::std::uint32_t prio_seq{1u};
	for (::std::size_t i{}; i != owned_files.size(); ++i)
	{
		auto const &mf{owned_files[i]};
		::std::string_view const dpath{arena.intern_string(mf.path())};
		if (::fast_ld::core::classify_input_bytes(mf.data(), mf.size()) == ::fast_ld::core::input_magic_kind::archive)
		{
			::fast_ld::core::fld_vec<::fast_ld::core::archive_member_slice> members{};
			if (!::fast_ld::core::parse_archive_members(mf.data(), mf.size(), arena, members))
			{
				diag.code = errc::corrupted_object;
				diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): corrupted archive ", dpath);
				return diag.code;
			}
			for (auto const &m : members)
			{
				if (m.data == nullptr || !is_aout_object_magic(m.data, m.size))
				{
					continue;
				}
				aout_object_file obj{};
				obj.file_id = static_cast<::std::uint32_t>(objects.size());
				obj.priority_order = prio_seq++;
				obj.display_path = arena.intern_string(::fast_io::concat_fast_io(dpath, "(", m.name, ")"));
				obj.raw_data = m.data;
				obj.raw_size = m.size;
				obj.is_lazy = true;
				obj.alive.store(false, ::std::memory_order_relaxed);
				objects.push_back(::std::move(obj));
			}
		}
		else
		{
			aout_object_file obj{};
			obj.file_id = static_cast<::std::uint32_t>(objects.size());
			obj.priority_order = prio_seq++;
			obj.display_path = dpath;
			obj.raw_data = mf.data();
			obj.raw_size = mf.size();
			obj.is_lazy = false;
			obj.alive.store(true, ::std::memory_order_relaxed);
			objects.push_back(::std::move(obj));
			++live_cnt;
			live_bytes += mf.size();
		}
	}

	::fast_ld::core::linker_thread_pool pool{
		::fast_ld::core::linker_thread_pool::choose_adaptive_threads(cfg.thread_count, live_cnt + (objects.size() / 64u), live_bytes)};

	// Phase 1: Parse all `a.out` `.o` files IN PARALLEL across 32 threads!
	::std::atomic<bool> parse_failed{false};
	::std::mutex diag_mtx{};
	pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (parse_failed.load(::std::memory_order_relaxed))
		{
			return;
		}
		link_diagnostic ldiag{};
		if (!parse_aout_object(objects[i], arena, ldiag))
		{
			if (!parse_failed.exchange(true, ::std::memory_order_acq_rel))
			{
				::std::lock_guard<::std::mutex> lk{diag_mtx};
				diag = ::std::move(ldiag);
			}
		}
	});
	if (parse_failed.load(::std::memory_order_acquire))
	{
		return diag.code;
	}

	// Phase 2: Lock-free Concurrent Symbol Resolution + Iterative `.a` Archive Wave Extraction!
	::std::size_t est_syms{64u};
	for (auto const &o : objects)
	{
		if (o.alive.load(::std::memory_order_relaxed))
		{
			est_syms += o.symbols.size();
		}
	}
	aout_symtab_t symtab{est_syms + 64u};

	auto register_obj_syms = [&](aout_object_file &obj) noexcept {
		for (::std::size_t si{}; si != obj.symbols.size(); ++si)
		{
			auto &s{obj.symbols[si]};
			if ((s.n_type & N_EXT_V) == 0u || s.name.empty())
			{
				continue;
			}
			auto *slot{symtab.get_or_insert_prehashed(s.name, s.hash, s.prefix8, [](auto &) noexcept {})};
			s.global_slot = slot;
			::std::uint8_t const seg{static_cast<::std::uint8_t>(s.n_type & N_TYPE_MASK_V)};
			if (seg == N_UNDF_V && s.n_value == 0u)
			{
				slot->payload.flags.fetch_or(1u, ::std::memory_order_relaxed);
			}
			else if (seg == N_COMM_V || (seg == N_UNDF_V && s.n_value != 0u))
			{
				// Tentative COMMON block (`n_value` == byte size in `a.out`!)
				::std::uint32_t cur_sz{slot->payload.common_max_size.load(::std::memory_order_relaxed)};
				while (s.n_value > cur_sz &&
					   !slot->payload.common_max_size.compare_exchange_weak(
						   cur_sz, s.n_value, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
				{
				}
				::std::uint64_t const rk{make_aout_rank(2u, obj.priority_order, static_cast<::std::uint32_t>(si))};
				::std::uint64_t cur{slot->payload.best_rank.load(::std::memory_order_relaxed)};
				while (rk < cur &&
					   !slot->payload.best_rank.compare_exchange_weak(
						   cur, rk, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
				{
				}
			}
			else
			{
				::std::uint64_t const rk{make_aout_rank(1u, obj.priority_order, static_cast<::std::uint32_t>(si))};
				::std::uint64_t cur{slot->payload.best_rank.load(::std::memory_order_relaxed)};
				for (;;)
				{
					if ((cur >> 56u) == 1u && ((cur >> 24u) & 0xFFFFFFULL) != obj.priority_order)
					{
						slot->payload.flags.fetch_or(2u, ::std::memory_order_relaxed);
					}
					if (rk >= cur ||
						slot->payload.best_rank.compare_exchange_weak(
							cur, rk, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
					{
						break;
					}
				}
			}
		}
	};

	if (cfg.format != aout_output_format::relocatable && !cfg.entry_symbol.empty())
	{
		auto *es{symtab.get_or_insert(cfg.entry_symbol, [](auto &) noexcept {})};
		es->payload.flags.fetch_or(1u, ::std::memory_order_relaxed);
	}

	pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (objects[i].alive.load(::std::memory_order_relaxed))
		{
			register_obj_syms(objects[i]);
		}
	});

	// Iterative lazy `.a` archive extraction waves:
	for (;;)
	{
		::fast_ld::core::fld_vec<::std::uint32_t> newly_pulled{};
		for (auto &obj : objects)
		{
			if (obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			bool pull{};
			for (auto const &s : obj.symbols)
			{
				if ((s.n_type & N_EXT_V) == 0u || s.name.empty())
				{
					continue;
				}
				::std::uint8_t const seg{static_cast<::std::uint8_t>(s.n_type & N_TYPE_MASK_V)};
				if (seg != N_UNDF_V || s.n_value != 0u)
				{
					auto *slot{symtab.find_prehashed(s.name, s.hash, s.prefix8)};
					if (slot != nullptr &&
						(slot->payload.flags.load(::std::memory_order_relaxed) & 1u) != 0u &&
						(slot->payload.best_rank.load(::std::memory_order_relaxed) >> 56u) == 7u)
					{
						pull = true;
						break;
					}
				}
			}
			if (pull)
			{
				obj.alive.store(true, ::std::memory_order_relaxed);
				newly_pulled.push_back(obj.file_id);
			}
		}
		if (newly_pulled.empty())
		{
			break;
		}
		pool.parallel_for_index(newly_pulled.size(), [&](::std::size_t wi, ::std::size_t) noexcept {
			register_obj_syms(objects[newly_pulled[wi]]);
		});
	}

	// Materialize winning definitions & check duplicates / undefined symbols:
	::fast_ld::core::fld_vec<::std::uint32_t> prio_to_fid(prio_seq + 2u, 0xFFFFFFFFu);
	for (auto const &o : objects)
	{
		if (o.alive.load(::std::memory_order_relaxed))
		{
			prio_to_fid[o.priority_order] = o.file_id;
		}
	}

	::fast_ld::core::fld_vec<aout_sym_slot_t *> occupied_syms{};
	symtab.for_each_occupied([&](aout_sym_slot_t &s) { occupied_syms.push_back(__builtin_addressof(s)); });

	::std::uint32_t common_bss_total{};
	for (aout_sym_slot_t *slot : occupied_syms)
	{
		auto &pl{slot->payload};
		::std::uint32_t const fl{pl.flags.load(::std::memory_order_relaxed)};
		if ((fl & 2u) != 0u)
		{
			diag.code = errc::duplicate_symbol;
			diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): duplicate symbol: ", slot->name());
			return diag.code;
		}
		::std::uint64_t const rk{pl.best_rank.load(::std::memory_order_relaxed)};
		::std::uint8_t const tier{static_cast<::std::uint8_t>(rk >> 56u)};
		if (tier == 1u)
		{
			::std::uint32_t const fid{prio_to_fid[static_cast<::std::uint32_t>((rk >> 24u) & 0xFFFFFFULL)]};
			::std::uint32_t const sidx{static_cast<::std::uint32_t>(rk & 0xFFFFFFULL)};
			pl.file_id = fid;
			pl.sym_idx = sidx;
			pl.seg_type = static_cast<::std::uint8_t>(objects[fid].symbols[sidx].n_type & N_TYPE_MASK_V);
		}
		else if (tier == 2u)
		{
			pl.seg_type = N_COMM_V;
			if (cfg.format != aout_output_format::relocatable)
			{
				common_bss_total = static_cast<::std::uint32_t>(::fast_ld::core::align_up(common_bss_total, 4u));
				pl.final_va = common_bss_total; // offset within common `.bss` tail
				common_bss_total += pl.common_max_size.load(::std::memory_order_relaxed);
			}
		}
		else if (cfg.format != aout_output_format::relocatable && (fl & 1u) != 0u)
		{
			::std::string_view const nm{slot->name()};
			bool const is_linker_def{
				nm == "_etext" || nm == "etext" || nm == "_edata" || nm == "edata" ||
				nm == "_end" || nm == "end" || nm == "__bss_start"};
			if (!is_linker_def && nm != cfg.entry_symbol)
			{
				diag.code = errc::undefined_symbol;
				diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): undefined symbol: ", nm);
				return diag.code;
			}
		}
	}

	// Phase 3: Compute Segment Layout (`text`, `data`, `bss`) & Virtual Addresses!
	::std::uint32_t raw_text_total{};
	::std::uint32_t raw_data_total{};
	::std::uint32_t raw_bss_total{};
	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		raw_text_total = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_text_total, 4u));
		obj.out_text_off = raw_text_total;
		raw_text_total += obj.text_size;

		raw_data_total = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_data_total, 4u));
		obj.out_data_off = raw_data_total;
		raw_data_total += obj.data_size;

		raw_bss_total = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_bss_total, 4u));
		obj.out_bss_off = raw_bss_total;
		raw_bss_total += obj.bss_size;
	}
	::std::uint32_t const common_bss_off{static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_bss_total, 4u))};
	raw_bss_total = common_bss_off + common_bss_total;

	constexpr ::std::uint32_t page_sz{0x1000u};
	::std::uint32_t text_base_va{};
	::std::uint32_t out_a_text{raw_text_total};
	::std::uint32_t out_a_data{raw_data_total};
	::std::uint32_t out_a_bss{raw_bss_total};
	::std::uint32_t text_file_off{sizeof(aout_exec_hdr)};
	::std::uint32_t data_base_va{};

	switch (cfg.format)
	{
	case aout_output_format::relocatable:
		text_base_va = 0u;
		data_base_va = out_a_text;
		break;
	case aout_output_format::flat_binary:
		text_base_va = cfg.has_explicit_text_base ? cfg.text_base_vaddr : 0u;
		out_a_text = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_text_total, 16u));
		data_base_va = text_base_va + out_a_text;
		text_file_off = 0u;
		break;
	case aout_output_format::omagic:
		text_base_va = cfg.has_explicit_text_base ? cfg.text_base_vaddr : 0x1000u;
		out_a_text = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_text_total, 4u));
		out_a_data = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_data_total, 4u));
		data_base_va = text_base_va + out_a_text;
		break;
	case aout_output_format::nmagic:
		text_base_va = cfg.has_explicit_text_base ? cfg.text_base_vaddr : 0x1000u;
		out_a_text = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_text_total, 4u));
		out_a_data = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_data_total, 4u));
		data_base_va = static_cast<::std::uint32_t>(::fast_ld::core::align_up(text_base_va + out_a_text, page_sz));
		break;
	case aout_output_format::qmagic:
		// Linux QMAGIC maps the 32-byte `exec` header inside `.text` at `0x1000`, so `.text` code begins at `0x1020`!
		text_base_va = cfg.has_explicit_text_base ? cfg.text_base_vaddr : (page_sz + sizeof(aout_exec_hdr));
		out_a_text = static_cast<::std::uint32_t>(
			::fast_ld::core::align_up(sizeof(aout_exec_hdr) + raw_text_total, page_sz) - sizeof(aout_exec_hdr));
		out_a_data = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_data_total, page_sz));
		data_base_va = text_base_va + out_a_text;
		break;
	case aout_output_format::zmagic:
	default:
		text_base_va = cfg.has_explicit_text_base ? cfg.text_base_vaddr : 0x1000u;
		out_a_text = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_text_total, page_sz));
		out_a_data = static_cast<::std::uint32_t>(::fast_ld::core::align_up(raw_data_total, page_sz));
		data_base_va = text_base_va + out_a_text;
		text_file_off = page_sz; // Standard 4 KiB page-aligned ZMAGIC `.text` file offset!
		break;
	}
	::std::uint32_t const bss_base_va{data_base_va + out_a_data};

	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		obj.out_text_va = text_base_va + obj.out_text_off;
		obj.out_data_va = data_base_va + obj.out_data_off;
		obj.out_bss_va = bss_base_va + obj.out_bss_off;
	}

	// Finalize all global symbol VAs!
	for (aout_sym_slot_t *slot : occupied_syms)
	{
		auto &pl{slot->payload};
		if (pl.file_id != 0xFFFFFFFFu)
		{
			auto const &obj{objects[pl.file_id]};
			auto const &ls{obj.symbols[pl.sym_idx]};
			::std::uint32_t const in_data_base{obj.text_size};
			::std::uint32_t const in_bss_base{obj.text_size + obj.data_size};
			if (pl.seg_type == N_TEXT_V)
			{
				pl.final_va = obj.out_text_va + ls.n_value;
			}
			else if (pl.seg_type == N_DATA_V)
			{
				pl.final_va = obj.out_data_va + (ls.n_value - in_data_base);
			}
			else if (pl.seg_type == N_BSS_V)
			{
				pl.final_va = obj.out_bss_va + (ls.n_value - in_bss_base);
			}
			else
			{
				pl.final_va = ls.n_value;
			}
		}
		else if (pl.seg_type == N_COMM_V && cfg.format != aout_output_format::relocatable)
		{
			pl.seg_type = N_BSS_V;
			pl.final_va += bss_base_va + common_bss_off;
		}
		else
		{
			::std::string_view const nm{slot->name()};
			if (nm == "_etext" || nm == "etext")
			{
				pl.seg_type = N_ABS_V;
				pl.final_va = text_base_va + out_a_text;
			}
			else if (nm == "_edata" || nm == "edata" || nm == "__bss_start")
			{
				pl.seg_type = N_ABS_V;
				pl.final_va = bss_base_va;
			}
			else if (nm == "_end" || nm == "end")
			{
				pl.seg_type = N_ABS_V;
				pl.final_va = bss_base_va + out_a_bss;
			}
		}
	}

	// Relocatable `-r` output fast-path: merge `.text`, `.data`, relocation tables, `nlist` `.symtab`, and `.strtab`!
	if (cfg.format == aout_output_format::relocatable)
	{
		::fast_ld::core::fld_vec<aout_nlist> out_syms{};
		::fast_ld::core::fld_vec<char> out_strtab(4u, '\0');
		auto add_str = [&](::std::string_view sv) -> ::std::uint32_t {
			if (sv.empty())
			{
				return 0u;
			}
			::std::uint32_t const off{static_cast<::std::uint32_t>(out_strtab.size())};
			out_strtab.resize(off + sv.size() + 1u);
			__builtin_memcpy(out_strtab.data() + off, sv.data(), sv.size());
			out_strtab[off + sv.size()] = '\0';
			return off;
		};

		for (aout_sym_slot_t *slot : occupied_syms)
		{
			auto &pl{slot->payload};
			aout_nlist nl{};
			nl.n_strx = add_str(slot->name());
			if (pl.seg_type == N_COMM_V)
			{
				nl.n_type = N_UNDF_V | N_EXT_V;
				nl.n_value = pl.common_max_size.load(::std::memory_order_relaxed);
			}
			else if (pl.file_id != 0xFFFFFFFFu)
			{
				nl.n_type = pl.seg_type | N_EXT_V;
				nl.n_value = pl.final_va;
			}
			else
			{
				nl.n_type = N_UNDF_V | N_EXT_V;
				nl.n_value = 0u;
			}
			pl.reloc_out_sym_idx = static_cast<::std::uint32_t>(out_syms.size());
			out_syms.push_back(nl);
		}

		::fast_ld::core::fld_vec<aout_reloc_wire> out_trel{};
		::fast_ld::core::fld_vec<aout_reloc_wire> out_drel{};
		for (auto const &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			auto emit_merged_relocs = [&](auto const &in_rels, ::std::uint32_t out_sec_off, auto &dst_vec) {
				for (auto const &r : in_rels)
				{
					::std::uint32_t out_snum{r.sym_num};
					if (r.is_extern && r.sym_num < obj.symbols.size() && obj.symbols[r.sym_num].global_slot != nullptr)
					{
						out_snum = obj.symbols[r.sym_num].global_slot->payload.reloc_out_sym_idx;
					}
					::std::uint32_t const info{
						(out_snum & 0x00FFFFFFu) |
						(static_cast<::std::uint32_t>(r.pcrel ? 1u : 0u) << 24u) |
						(static_cast<::std::uint32_t>(r.length_log2 & 3u) << 25u) |
						(static_cast<::std::uint32_t>(r.is_extern ? 1u : 0u) << 27u)};
					aout_reloc_wire w{};
					w.r_address = out_sec_off + r.r_address;
					w.r_info = info;
					dst_vec.push_back(w);
				}
			};
			emit_merged_relocs(obj.text_relocs, obj.out_text_off, out_trel);
			emit_merged_relocs(obj.data_relocs, obj.out_data_off, out_drel);
		}
		::fast_ld::core::write_le<::std::uint32_t>(out_strtab.data(), static_cast<::std::uint32_t>(out_strtab.size()));

		::std::uint32_t const tr_sz{static_cast<::std::uint32_t>(out_trel.size() * sizeof(aout_reloc_wire))};
		::std::uint32_t const dr_sz{static_cast<::std::uint32_t>(out_drel.size() * sizeof(aout_reloc_wire))};
		::std::uint32_t const sym_sz{static_cast<::std::uint32_t>(out_syms.size() * sizeof(aout_nlist))};
		::std::size_t const total_bytes{
			sizeof(aout_exec_hdr) + out_a_text + out_a_data + tr_sz + dr_sz + sym_sz + out_strtab.size()};

#if defined(__cpp_exceptions)
		try
#endif
		{
			::fast_ld::core::transactional_output_file out{cfg.output_path, total_bytes, false};
			::std::byte *base{out.data()};
			__builtin_memset(base, 0, sizeof(aout_exec_hdr) + out_a_text + out_a_data);
			auto *eh{reinterpret_cast<aout_exec_hdr *>(base)};
			eh->a_midmag = (static_cast<::std::uint32_t>(cfg.machine_id) << 16u) | OMAGIC_V;
			eh->a_text = out_a_text;
			eh->a_data = out_a_data;
			eh->a_bss = out_a_bss;
			eh->a_syms = sym_sz;
			eh->a_entry = 0u;
			eh->a_trsize = tr_sz;
			eh->a_drsize = dr_sz;

			::std::byte *text_dst{base + sizeof(aout_exec_hdr)};
			::std::byte *data_dst{text_dst + out_a_text};
			pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
				auto const &obj{objects[fi]};
				if (!obj.alive.load(::std::memory_order_relaxed))
				{
					return;
				}
				if (obj.text_size != 0u)
				{
					__builtin_memcpy(text_dst + obj.out_text_off, obj.text_data, obj.text_size);
				}
				if (obj.data_size != 0u)
				{
					__builtin_memcpy(data_dst + obj.out_data_off, obj.data_data, obj.data_size);
				}
				// Adjust local internal relocations for shifted section offsets in merged `.o`:
				auto adjust_local_rels = [&](::std::byte *sec_p, ::std::uint32_t sec_sz, ::std::uint32_t in_this,
											 ::std::uint32_t out_this, auto const &rels) noexcept {
					for (auto const &r : rels)
					{
						if (r.length_log2 != 2u || r.r_address + 4u > sec_sz)
						{
							continue;
						}
						if (r.is_extern)
						{
							if (r.pcrel && out_this != in_this)
							{
								::std::uint32_t const cur_v{::fast_ld::core::read_le<::std::uint32_t>(sec_p + r.r_address)};
								::fast_ld::core::write_le<::std::uint32_t>(sec_p + r.r_address, cur_v - (out_this - in_this));
							}
							continue;
						}
						::std::uint8_t const tseg{static_cast<::std::uint8_t>(r.sym_num & N_TYPE_MASK_V)};
						::std::uint32_t const in_t{
							tseg == N_DATA_V ? obj.text_size : (tseg == N_BSS_V ? (obj.text_size + obj.data_size) : 0u)};
						::std::uint32_t const out_t{
							tseg == N_TEXT_V ? obj.out_text_va
											 : (tseg == N_DATA_V ? obj.out_data_va
																 : (tseg == N_BSS_V ? (out_a_text + out_a_data + obj.out_bss_off) : 0u))};
						::std::uint32_t delta{out_t - in_t};
						if (r.pcrel)
						{
							delta -= (out_this - in_this);
						}
						if (delta != 0u)
						{
							::std::uint32_t const cur_v{::fast_ld::core::read_le<::std::uint32_t>(sec_p + r.r_address)};
							::fast_ld::core::write_le<::std::uint32_t>(sec_p + r.r_address, cur_v + delta);
						}
					}
				};
				adjust_local_rels(text_dst + obj.out_text_off, obj.text_size, 0u, obj.out_text_va, obj.text_relocs);
				adjust_local_rels(data_dst + obj.out_data_off, obj.data_size, obj.text_size, obj.out_data_va, obj.data_relocs);
			});

			::std::size_t off{sizeof(aout_exec_hdr) + out_a_text + out_a_data};
			if (tr_sz != 0u)
			{
				__builtin_memcpy(base + off, out_trel.data(), tr_sz);
				off += tr_sz;
			}
			if (dr_sz != 0u)
			{
				__builtin_memcpy(base + off, out_drel.data(), dr_sz);
				off += dr_sz;
			}
			if (sym_sz != 0u)
			{
				__builtin_memcpy(base + off, out_syms.data(), sym_sz);
				off += sym_sz;
			}
			__builtin_memcpy(base + off, out_strtab.data(), out_strtab.size());
			out.commit(false);
			::fast_ld::core::maybe_cli_fast_exit_ok();
			return errc::ok;
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
			diag.code = errc::io_failure;
			diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): failed to write output ", cfg.output_path);
			return diag.code;
		}
#endif
	}

	// Phase 4: Pre-bake per-object L1 `ext_sym_va_lut[]` IN PARALLEL across 32 threads!
	pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
		auto &obj{objects[fi]};
		if (!obj.alive.load(::std::memory_order_relaxed) || obj.symbols.empty())
		{
			return;
		}
		auto *lut{arena.allocate_uninit_array<::std::uint32_t>(obj.symbols.size())};
		for (::std::size_t si{}; si != obj.symbols.size(); ++si)
		{
			auto const &s{obj.symbols[si]};
			aout_sym_slot_t const *gslot{s.global_slot};
			if (gslot == nullptr && (s.n_type & N_EXT_V) != 0u && !s.name.empty())
			{
				gslot = symtab.find_prehashed(s.name, s.hash, s.prefix8);
			}
			lut[si] = (gslot != nullptr) ? gslot->payload.final_va : s.n_value;
		}
		obj.ext_sym_va_lut = {lut, obj.symbols.size()};
	});

	// Size parallel `nlist` `.symtab` & 4-byte-prefixed `.strtab` when `!strip_all && format != flat_binary`:
	struct aout_sym_chunk
	{
		::std::uint32_t sym_base{};
		::std::uint32_t sym_cnt{};
		::std::uint32_t str_base{};
		::std::uint32_t str_bytes{};
	};
	::fast_ld::core::fld_vec<aout_sym_chunk> gsym_chunks{};
	::std::size_t constexpr gsym_grain{256u};
	::std::uint32_t total_out_syms{};
	::std::uint32_t total_strtab_bytes{4u};
	if (!cfg.strip_all && cfg.format != aout_output_format::flat_binary)
	{
		::std::size_t const nshards{(occupied_syms.size() + gsym_grain - 1u) / gsym_grain};
		gsym_chunks.resize(nshards);
		pool.parallel_for_index(nshards, [&](::std::size_t sh, ::std::size_t) noexcept {
			::std::size_t const b{sh * gsym_grain};
			::std::size_t const e{(b + gsym_grain < occupied_syms.size()) ? (b + gsym_grain) : occupied_syms.size()};
			::std::uint32_t sc{};
			::std::uint32_t sb{};
			for (::std::size_t k{b}; k != e; ++k)
			{
				if (occupied_syms[k]->payload.seg_type != N_UNDF_V)
				{
					++sc;
					sb += static_cast<::std::uint32_t>(occupied_syms[k]->name().size() + 1u);
				}
			}
			gsym_chunks[sh].sym_cnt = sc;
			gsym_chunks[sh].str_bytes = sb;
		});
		for (auto &ch : gsym_chunks)
		{
			ch.sym_base = total_out_syms;
			ch.str_base = total_strtab_bytes;
			total_out_syms += ch.sym_cnt;
			total_strtab_bytes += ch.str_bytes;
		}
	}

	::std::uint32_t const out_a_syms{total_out_syms * static_cast<::std::uint32_t>(sizeof(aout_nlist))};
	::std::uint32_t const data_file_off{text_file_off + out_a_text};
	::std::uint32_t const sym_file_off{data_file_off + out_a_data};
	::std::uint32_t const str_file_off{sym_file_off + out_a_syms};
	::std::size_t const total_file_bytes{
		cfg.format == aout_output_format::flat_binary
			? (static_cast<::std::size_t>(out_a_text) + out_a_data)
			: (static_cast<::std::size_t>(str_file_off) + (!cfg.strip_all ? total_strtab_bytes : 4u))};

	::std::uint32_t entry_va{text_base_va};
	if (auto const *es{symtab.find(cfg.entry_symbol)}; es != nullptr && es->payload.seg_type != N_UNDF_V)
	{
		entry_va = es->payload.final_va;
	}

	// Phase 5: Parallel Scatter-Copy + Multi-ISA `apply_aout_32_relocs_dwl_simd` + Atomic Commit!
#if defined(__cpp_exceptions)
	try
#endif
	{
		::fast_ld::core::transactional_output_file out{
			cfg.output_path, total_file_bytes, cfg.format != aout_output_format::relocatable};
		::std::byte *base{out.data()};
		if (text_file_off != 0u)
		{
			__builtin_memset(base, 0, text_file_off);
		}
		if (out_a_text > raw_text_total)
		{
			__builtin_memset(base + text_file_off + raw_text_total, 0, out_a_text - raw_text_total);
		}
		if (out_a_data > raw_data_total)
		{
			__builtin_memset(base + data_file_off + raw_data_total, 0, out_a_data - raw_data_total);
		}

		if (cfg.format != aout_output_format::flat_binary)
		{
			::std::uint16_t const out_magic{
				cfg.format == aout_output_format::omagic
					? OMAGIC_V
					: (cfg.format == aout_output_format::nmagic
						   ? NMAGIC_V
						   : (cfg.format == aout_output_format::qmagic ? QMAGIC_V : ZMAGIC_V))};
			auto *eh{reinterpret_cast<aout_exec_hdr *>(base)};
			eh->a_midmag = (static_cast<::std::uint32_t>(cfg.machine_id) << 16u) | out_magic;
			eh->a_text = out_a_text;
			eh->a_data = out_a_data;
			eh->a_bss = out_a_bss;
			eh->a_syms = out_a_syms;
			eh->a_entry = entry_va;
			eh->a_trsize = 0u;
			eh->a_drsize = 0u;
		}

		pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
			auto const &obj{objects[fi]};
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				return;
			}
			auto patch_aout_sec = [&](::std::byte *dst, ::std::byte const *src, ::std::uint32_t sz,
									  ::std::uint32_t in_sec_va, ::std::uint32_t out_sec_va,
									  ::fast_ld::core::arena_span<aout_norm_reloc> const &rels) noexcept {
				if (sz == 0u)
				{
					return;
				}
				__builtin_memcpy(dst, src, sz);
				if (rels.empty())
				{
					return;
				}
				::std::uint32_t const sec_delta{out_sec_va - in_sec_va};
				auto scalar_fallback = [&](aout_norm_reloc const &r) noexcept {
					::std::size_t const width{1ULL << r.length_log2};
					if (static_cast<::std::size_t>(r.r_address) + width > sz)
					{
						return;
					}
					::std::uint32_t add_val{};
					if (r.is_extern)
					{
						add_val = (r.sym_num < obj.ext_sym_va_lut.size()) ? obj.ext_sym_va_lut[r.sym_num] : 0u;
					}
					else
					{
						::std::uint8_t const tseg{static_cast<::std::uint8_t>(r.sym_num & N_TYPE_MASK_V)};
						::std::uint32_t const in_t{
							tseg == N_DATA_V ? obj.text_size : (tseg == N_BSS_V ? (obj.text_size + obj.data_size) : 0u)};
						::std::uint32_t const out_t{
							tseg == N_TEXT_V ? obj.out_text_va
											 : (tseg == N_DATA_V ? obj.out_data_va
																 : (tseg == N_BSS_V ? obj.out_bss_va : 0u))};
						add_val = out_t - in_t;
					}
					if (r.pcrel)
					{
						add_val -= sec_delta;
					}
					::std::byte *loc{dst + r.r_address};
					if (r.length_log2 == 2u)
					{
						::fast_ld::core::write_le<::std::uint32_t>(
							loc, ::fast_ld::core::read_le<::std::uint32_t>(loc) + add_val);
					}
					else if (r.length_log2 == 1u)
					{
						::fast_ld::core::write_le<::std::uint16_t>(
							loc, static_cast<::std::uint16_t>(::fast_ld::core::read_le<::std::uint16_t>(loc) + add_val));
					}
					else if (r.length_log2 == 0u)
					{
						*loc = static_cast<::std::byte>(static_cast<::std::uint8_t>(*loc) + static_cast<::std::uint8_t>(add_val));
					}
				};
				::fast_ld::core::simd_reloc::apply_aout_32_relocs_dwl_simd(
					dst, sz, sec_delta, rels.data(), rels.size(),
					obj.ext_sym_va_lut.data(), obj.ext_sym_va_lut.size(), scalar_fallback);
			};

			patch_aout_sec(
				base + text_file_off + obj.out_text_off, obj.text_data, obj.text_size,
				0u, obj.out_text_va, obj.text_relocs);
			patch_aout_sec(
				base + data_file_off + obj.out_data_off, obj.data_data, obj.data_size,
				obj.text_size, obj.out_data_va, obj.data_relocs);
		});

		if (cfg.format != aout_output_format::flat_binary)
		{
			if (!cfg.strip_all && total_out_syms != 0u)
			{
				auto *sym_dst{reinterpret_cast<aout_nlist *>(base + sym_file_off)};
				auto *str_dst{reinterpret_cast<char *>(base + str_file_off)};
				::fast_ld::core::write_le<::std::uint32_t>(str_dst, total_strtab_bytes);
				pool.parallel_for_index(gsym_chunks.size(), [&](::std::size_t sh, ::std::size_t) noexcept {
					auto const &ch{gsym_chunks[sh]};
					if (ch.sym_cnt == 0u)
					{
						return;
					}
					::std::size_t const b{sh * gsym_grain};
					::std::size_t const e{(b + gsym_grain < occupied_syms.size()) ? (b + gsym_grain) : occupied_syms.size()};
					::std::uint32_t sw{ch.sym_base};
					::std::uint32_t stw{ch.str_base};
					for (::std::size_t k{b}; k != e; ++k)
					{
						auto const *s{occupied_syms[k]};
						if (s->payload.seg_type == N_UNDF_V)
						{
							continue;
						}
						::std::string_view const nm{s->name()};
						aout_nlist nl{};
						nl.n_strx = stw;
						__builtin_memcpy(str_dst + stw, nm.data(), nm.size());
						str_dst[stw + nm.size()] = '\0';
						stw += static_cast<::std::uint32_t>(nm.size() + 1u);
						nl.n_type = s->payload.seg_type | N_EXT_V;
						nl.n_value = s->payload.final_va;
						sym_dst[sw++] = nl;
					}
				});
			}
			else
			{
				::fast_ld::core::write_le<::std::uint32_t>(base + str_file_off, 4u);
			}
		}

		out.commit(true);
		::fast_ld::core::maybe_cli_fast_exit_ok();
		return errc::ok;
	}
#if defined(__cpp_exceptions)
	catch (::fast_io::error)
	{
		diag.code = errc::io_failure;
		diag.message = ::fast_io::concat_fast_io("fast_ld(a.out): failed to write output ", cfg.output_path);
		return diag.code;
	}
#endif
}

} // namespace fast_ld::aout
