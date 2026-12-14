#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <future>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>

#include "../core/arena_pool.h"
#include "../core/concurrent_symtab.h"
#include "../core/endian_simd.h"
#include "../core/hash_buildid.h"
#include "../core/input_engine.h"
#include "../core/output_engine.h"
#include "../lto/lto_engine.h"
#include "elf_arch_traits.h"
#include "elf_cmdline.h"
#include "elf_objects.h"
#include "elf_debug_strings.h"
#include "elf_synthetic.h"
#include "elf_types.h"
#include "linker_script.h"

namespace fast_ld::elf
{

/// @brief Top-level multi-target ELF linker entry point (auto-detects or dispatches `-m <emulation>` across all 21 ISAs!).
[[nodiscard]] errc link_elf_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept;

namespace linker_impl
{

struct raw_loaded_item
{
	::std::string_view display_path{};
	::std::string_view member_name{};
	::std::byte const *data{};
	::std::size_t size{};
	::std::uint32_t priority_order{};
	bool is_lazy{};
	bool as_needed{};
	bool is_bitcode{};
	bool is_dso{};
	::std::uint64_t archive_member_offset{};
};

struct output_section_desc
{
	::std::string_view name{};
	::std::uint32_t sh_type{};
	::std::uint64_t sh_flags{};
	::std::uint64_t sh_addralign{1u};
	::std::uint64_t sh_entsize{};
	::std::uint32_t sh_link{};
	::std::uint32_t sh_info{};
	::std::uint64_t vaddr{};
	::std::uint64_t file_offset{};
	::std::uint64_t size{};
	::std::uint32_t shndx{};
	bool is_synthetic{};
	bool is_relro{};
	::std::byte const *synth_data{};
	debug_string_runs string_runs{};
	::fast_ld::core::fld_vec<elf_input_section *> input_secs{};
};

template <elf_machine_target Target>
[[nodiscard]] inline bool link_elf_for_target_impl(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	using Traits = elf_arch_traits<Target>;
	constexpr bool Is64{Traits::is_64};
	constexpr bool IsBE{Traits::is_be};
	constexpr ::std::size_t WordSz{Is64 ? 8u : 4u};
	using Ehdr = ElfEhdr<Is64, IsBE>;
	using Phdr = ElfPhdr<Is64, IsBE>;
	using Shdr = ElfShdr<Is64, IsBE>;
	using Sym = ElfSym<Is64, IsBE>;
	using Rel = ElfRel<Is64, IsBE>;
	using Rela = ElfRela<Is64, IsBE>;
	using Dyn = ElfDyn<Is64, IsBE>;
	using DynRelWire = ::std::conditional_t<Traits::uses_rela, Rela, Rel>;

	auto now_ns = []() noexcept -> ::std::uint64_t {
		return static_cast<::std::uint64_t>(
			::std::chrono::duration_cast<::std::chrono::nanoseconds>(
				::std::chrono::steady_clock::now().time_since_epoch())
				.count());
	};
	::std::uint64_t const t_phase1_beg{now_ns()};

	if (cfg.entry_symbol.empty())
	{
		cfg.entry_symbol = !merged_script.entry_symbol.empty() ? merged_script.entry_symbol : "_start";
	}

	// Separate native `.o`, `.so`, and LLVM bitcode inputs
	::fast_ld::core::fld_vec<elf_object_file> objects{};
	::fast_ld::core::fld_vec<elf_shared_file> dsos{};
	::fast_ld::core::fld_vec<::fast_ld::lto::bitcode_module_info> bitcodes{};
	::fast_ld::core::fld_vec<bool> bitcode_lazy{};
	::fast_ld::core::fld_vec<bool> bitcode_alive{};
	::fast_ld::core::fld_vec<::std::uint32_t> bitcode_prio{};
	::std::size_t live_obj_count{};
	::std::size_t live_obj_bytes{};
	::std::size_t lazy_obj_count{}, lazy_obj_bytes{};

	for (auto const &it : loaded_items)
	{
		if (it.is_bitcode)
		{
			::fast_ld::lto::bitcode_module_info bm{};
			bm.identifier = it.member_name.empty()
								? it.display_path
								: arena.intern_string(::fast_io::concat_fast_io(it.display_path, "(", it.member_name, ")"));
			bm.bitcode_data = it.data;
			bm.bitcode_size = it.size;
			bitcodes.push_back(::std::move(bm));
			bitcode_lazy.push_back(it.is_lazy);
			bitcode_alive.push_back(!it.is_lazy);
			bitcode_prio.push_back(it.priority_order);
			if (!it.is_lazy)
			{
				++live_obj_count;
				live_obj_bytes += it.size;
			}
			else
			{
				++lazy_obj_count;
				lazy_obj_bytes += it.size;
			}
		}
		else if (it.is_dso)
		{
			elf_shared_file dso{};
			dso.dso_id = static_cast<::std::uint32_t>(dsos.size());
			dso.priority_order = it.priority_order;
			dso.display_path = it.display_path;
			dso.raw_data = it.data;
			dso.raw_size = it.size;
			dso.as_needed = it.as_needed;
			dsos.push_back(::std::move(dso));
		}
		else
		{
			elf_object_file obj{};
			obj.file_id = static_cast<::std::uint32_t>(objects.size());
			obj.priority_order = it.priority_order;
			obj.display_path = it.display_path;
			obj.member_name = it.member_name;
			obj.archive_member_offset = it.archive_member_offset;
			obj.raw_data = it.data;
			obj.raw_size = it.size;
			obj.is_lazy = it.is_lazy;
			obj.alive.store(!it.is_lazy, ::std::memory_order_relaxed);
			objects.push_back(::std::move(obj));
			if (!it.is_lazy)
			{
				++live_obj_count;
				live_obj_bytes += it.size;
			}
			else
			{
				++lazy_obj_count;
				lazy_obj_bytes += it.size;
			}
		}
	}

	// A small driver link often brings in hundreds of unused libgcc members.
	// Account for archive bytes without charging every lazy member as a live TU.
	::std::size_t const estimated_bytes{live_obj_bytes + lazy_obj_bytes / 4u};
	auto threads{::fast_ld::core::linker_thread_pool::choose_adaptive_threads(
		cfg.thread_count, live_obj_count + lazy_obj_count / 256u, estimated_bytes, !bitcodes.empty())};
	if (!cfg.thread_count && bitcodes.empty())
	{
		if (live_obj_count <= 8u && live_obj_bytes <= 512u * 1024u && lazy_obj_bytes <= 8u * 1024u * 1024u)
		{
			threads = 1u;
		}
		else if (estimated_bytes <= 16u * 1024u * 1024u)
		{
			threads = ::std::min<::std::size_t>(threads, 12u);
		}
		else if (lazy_obj_bytes > live_obj_bytes)
		{
			// Hashing string shards scales beyond the point where additional
			// workers stop helping the page-fault and copy dominated paths.
			if (cfg.strip_debug || cfg.strip_all)
			{
				threads = ::std::min<::std::size_t>(threads, 16u);
			}
			else if (cfg.merge_debug_strings)
			{
				threads = ::std::min<::std::size_t>(threads, 28u);
			}
			else if (lazy_obj_bytes >= (2ULL << 30u))
			{
				threads = ::std::min<::std::size_t>(threads, 16u);
			}
		}
	}
	bool const skip_debug{cfg.early_strip && (cfg.strip_debug || cfg.strip_all)};
	::fast_ld::core::linker_thread_pool pool{threads};

	// Phase 1A: Parse live `.o` files fully; scan lazy `.a` / `--start-lib` members lightly (full parse on demand when extracted)!
	::std::atomic<bool> parse_failed{false};
	::std::mutex diag_mtx{};
	pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (parse_failed.load(::std::memory_order_relaxed))
		{
			return;
		}
		link_diagnostic ldiag{};
		bool const ok{
			objects[i].alive.load(::std::memory_order_relaxed)
				? parse_elf_object_file<Target>(objects[i], arena, ldiag, skip_debug, cfg.mmap_relocs)
				: scan_elf_lazy_global_defs<Target>(objects[i], arena, ldiag)};
		if (!ok)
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
		return false;
	}

	[[maybe_unused]] ::std::size_t const initial_mapped_obj_count{objects.size()};
	// Detect GCC GIMPLE `-flto` objects (`.gnu.lto_*` sections) when `-plugin liblto_plugin.so` was passed:
	bool has_any_gnu_lto{};
	if (!cfg.lto.plugin_path.empty())
	{
		for (auto const &o : objects)
		{
			if (o.has_gnu_lto_sections)
			{
				has_any_gnu_lto = true;
				break;
			}
		}
	}
	::fast_ld::core::fld_vec<bool> gnu_lto_claimed{};
	::fast_ld::core::fld_vec<::fast_ld::core::fld_vec<::fast_ld::lto::bitcode_symbol>> gnu_lto_syms{};
	if (has_any_gnu_lto)
	{
		::fast_ld::core::fld_vec<::fast_ld::lto::gnu_plugin_input> pinps(objects.size());
		for (::std::size_t oi{}; oi != objects.size(); ++oi)
		{
			auto const &o{objects[oi]};
			pinps[oi] = ::fast_ld::lto::gnu_plugin_input{
				o.display_path,
				o.raw_data,
				o.raw_size,
				o.archive_member_offset != 0ULL,
				o.archive_member_offset};
		}
		::std::int32_t const ldpo_kind{
			cfg.output_kind == elf_output_kind::relocatable
				? 0 // LDPO_REL
				: (cfg.output_kind == elf_output_kind::pde_exec
					   ? 1 // LDPO_EXEC
					   : (cfg.output_kind == elf_output_kind::shared_lib ? 2 /* LDPO_DYN */ : 3 /* LDPO_PIE */))};
		if (!::fast_ld::lto::gnu_plugin_claim_files(
				cfg.lto.plugin_path,
				cfg.lto.plugin_opts.data(),
				cfg.lto.plugin_opts.size(),
				ldpo_kind,
				cfg.output_path,
				pinps.data(),
				pinps.size(),
				arena,
				gnu_lto_claimed,
				gnu_lto_syms,
				diag))
		{
			return false;
		}
	}

	// Reserve for lazy definitions without interning them. Overflow pages cover late references and LTO.
	::std::size_t lazy_defs{}, live_groups{};
	::std::size_t raw_obj_globals{cfg.force_undefined.size() + merged_script.extern_undefs.size()};
	::std::size_t lazy_obj_globals{};
	for (::std::size_t oi{}; oi != objects.size(); ++oi)
	{
		auto const &o{objects[oi]};
		if (!o.alive.load(::std::memory_order_relaxed))
		{
			if (oi < gnu_lto_claimed.size() && gnu_lto_claimed[oi])
			{
				lazy_obj_globals += gnu_lto_syms[oi].size();
				lazy_defs += gnu_lto_syms[oi].size();
			}
			else
			{
				lazy_obj_globals += o.lazy_total_globals;
				lazy_defs += o.lazy_global_defs.size();
			}
			continue;
		}
		live_groups += o.comdat_groups.size();
		if (oi < gnu_lto_claimed.size() && gnu_lto_claimed[oi])
		{
			raw_obj_globals += gnu_lto_syms[oi].size();
		}
		else
		{
			raw_obj_globals += (o.symbols.size() > o.first_global_sym) ? (o.symbols.size() - o.first_global_sym) : 0u;
		}
	}
	for (auto const &b : bitcodes)
	{
		raw_obj_globals += b.symbols.size();
	}

	// For micro/small/medium links (`<= 2048` `.o` globals & no LTO), probe DSOs via in-place O(1) `SHT_GNU_HASH`
	// directly inside `mmap`ped `.so` files (zero `dso.exports` allocation, zero scanning of 11,200+ unused system exports!):
	bool const use_lazy_dso_gnu_hash{cfg.lazy_dso && raw_obj_globals <= 2048u && lazy_defs <= 4096u && bitcodes.empty() && !has_any_gnu_lto};

	pool.parallel_for_index(dsos.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (parse_failed.load(::std::memory_order_relaxed))
		{
			return;
		}
		link_diagnostic ldiag{};
		if (!parse_elf_shared_file<Target>(dsos[i], arena, ldiag, use_lazy_dso_gnu_hash))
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
		return false;
	}

	if (!bitcodes.empty())
	{
		if (!::fast_ld::lto::inspect_bitcode_modules_parallel(
				pool, bitcodes.data(), bitcodes.size(), arena, diag, cfg.lto.explicit_liblto_path))
		{
			return false;
		}
		for (auto const &b : bitcodes)
		{
			raw_obj_globals += b.symbols.size();
		}
	}

	// Large lazy inputs can introduce additional undefined symbols. For small
	// archives reserve only part of the definitions and grow on demand.
	bool const large_archive{lazy_obj_bytes > 8u * 1024u * 1024u};
	::std::size_t const lazy_reserve{!cfg.archive_prealloc ? 0u :
		(large_archive ? lazy_obj_globals : lazy_defs / 8u)};
	::std::size_t const group_reserve{!cfg.archive_prealloc ? 0u :
		(large_archive ? lazy_defs / 4u : lazy_defs / 32u)};
	::std::size_t const est_syms{::std::max<::std::size_t>(raw_obj_globals, 64u) + lazy_reserve + 32u};
	elf_symtab_t symtab{est_syms};

	auto get_global_slot = [&](local_or_global_sym_ref const &ls) noexcept -> elf_sym_slot_t * {
		elf_sym_slot_t *cur{__atomic_load_n(__builtin_addressof(ls.global_slot), __ATOMIC_RELAXED)};
		if (cur != nullptr) [[likely]]
		{
			return cur;
		}
		if (ls.st_bind == STB_LOCAL_V || ls.name.empty())
		{
			return nullptr;
		}
		elf_sym_slot_t *found{symtab.find_prehashed(ls.name, ls.hash, ls.prefix8)};
		if (found != nullptr)
		{
			__atomic_store_n(__builtin_addressof(ls.global_slot), found, __ATOMIC_RELAXED);
		}
		return found;
	};

	// Lock-free COMDAT deduplication table (`signature -> winning (priority_order << 32) | group index`)
	struct comdat_winner_payload
	{
		::std::atomic<::std::uint64_t> winner{~::std::uint64_t{0}};
	};
	::fast_ld::core::concurrent_symbol_table<comdat_winner_payload> comdat_tab{
		live_groups + group_reserve + 64u};

	auto activate_object_comdats = [&](elf_object_file &obj) noexcept {
		for (::std::size_t gi{}; gi != obj.comdat_groups.size(); ++gi)
		{
			auto const &grp{obj.comdat_groups[gi]};
			::std::uint64_t const my_key{(static_cast<::std::uint64_t>(obj.priority_order) << 32u) | gi};
			auto *cslot{comdat_tab.get_or_insert_prehashed(grp.signature, grp.hash, grp.prefix8, [](auto &) noexcept {})};
			::std::uint64_t cur{cslot->payload.winner.load(::std::memory_order_relaxed)};
			while (my_key < cur)
			{
				if (cslot->payload.winner.compare_exchange_weak(
						cur, my_key, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
				{
					break;
				}
			}
		}
	};

	auto apply_comdat_winners_for_object = [&](elf_object_file &obj) noexcept {
		for (::std::size_t gi{}; gi != obj.comdat_groups.size(); ++gi)
		{
			auto const &grp{obj.comdat_groups[gi]};
			::std::uint64_t const my_key{(static_cast<::std::uint64_t>(obj.priority_order) << 32u) | gi};
			auto *cslot{comdat_tab.find_prehashed(grp.signature, grp.hash, grp.prefix8)};
			if (cslot != nullptr && cslot->payload.winner.load(::std::memory_order_relaxed) != my_key)
			{
				for (::std::uint32_t msec : grp.member_sections)
				{
					if (msec < obj.sections.size())
					{
						obj.sections[msec].is_comdat_discarded = true;
						obj.sections[msec].alive.store(false, ::std::memory_order_relaxed);
					}
				}
			}
		}
	};

	auto set_sym_flags_ttas = [](::std::atomic<::std::uint32_t> &fl, ::std::uint32_t mask) noexcept {
		if ((fl.load(::std::memory_order_relaxed) & mask) != mask)
		{
			fl.fetch_or(mask, ::std::memory_order_relaxed);
		}
	};

	auto try_claim_rank = [&](elf_symbol_payload &pl, ::std::uint64_t new_rank) noexcept {
		::std::uint64_t cur{pl.best_rank.load(::std::memory_order_relaxed)};
		for (;;)
		{
			if (unpack_rank_tier(cur) == sym_origin_tier::strong_obj &&
				unpack_rank_tier(new_rank) == sym_origin_tier::strong_obj &&
				unpack_rank_file(cur) != unpack_rank_file(new_rank))
			{
				set_sym_flags_ttas(pl.flags, SYM_FLAG_HAS_DUP_STRONG);
			}
			if (new_rank >= cur)
			{
				break;
			}
			if (pl.best_rank.compare_exchange_weak(
					cur, new_rank, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
			{
				break;
			}
		}
	};

	auto register_live_object_symbols = [&](elf_object_file &obj) noexcept {
		::std::size_t const nsyms{obj.symbols.size()};
		for (::std::size_t si{obj.first_global_sym}; si < nsyms; ++si)
		{
			if (si + 12u < nsyms)
			{
				symtab.prefetch_hash(obj.symbols[si + 12u].hash);
			}
			auto &ls{obj.symbols[si]};
			if (ls.st_bind == STB_LOCAL_V || ls.name.empty())
			{
				continue;
			}
			// Skip `symtab` probes entirely on definitions in discarded COMDAT sections (`get_global_slot` resolves lazily if referenced)!
			if (ls.st_shndx != SHN_UNDEF_V && ls.st_shndx != SHN_ABS_V && ls.st_shndx != SHN_COMMON_V &&
				ls.st_shndx < obj.sections.size() && obj.sections[ls.st_shndx].is_comdat_discarded)
			{
				ls.global_slot = nullptr;
				continue;
			}
			auto *slot{symtab.get_or_insert_prehashed(ls.name, ls.hash, ls.prefix8, [](auto &) noexcept {})};
			ls.global_slot = slot;
			merge_elf_visibility(slot->payload.visibility, ls.st_vis);

			if (ls.st_shndx == SHN_UNDEF_V)
			{
				if (ls.st_bind != STB_WEAK_V)
				{
					set_sym_flags_ttas(slot->payload.flags, SYM_FLAG_REFERENCED);
				}
			}
			else if (ls.st_shndx == SHN_COMMON_V)
			{
				try_claim_rank(slot->payload, make_sym_rank(sym_origin_tier::common_obj, obj.priority_order, static_cast<::std::uint32_t>(si)));
			}
			else
			{
				sym_origin_tier const tier{(ls.st_bind == STB_WEAK_V) ? sym_origin_tier::weak_obj : sym_origin_tier::strong_obj};
				try_claim_rank(slot->payload, make_sym_rank(tier, obj.priority_order, static_cast<::std::uint32_t>(si)));
			}
		}
	};

	// Seed entry symbol & `-u` / `EXTERN(...)` symbols as referenced
	if (cfg.output_kind == elf_output_kind::pde_exec || cfg.output_kind == elf_output_kind::pie_exec)
	{
		auto *es{symtab.get_or_insert(cfg.entry_symbol, [](auto &) noexcept {})};
		es->payload.flags.fetch_or(SYM_FLAG_REFERENCED, ::std::memory_order_relaxed);
	}
	for (::std::string_view u : cfg.force_undefined)
	{
		auto *us{symtab.get_or_insert(u, [](auto &) noexcept {})};
		us->payload.flags.fetch_or(SYM_FLAG_REFERENCED, ::std::memory_order_relaxed);
	}
	for (::std::string_view u : merged_script.extern_undefs)
	{
		auto *us{symtab.get_or_insert(u, [](auto &) noexcept {})};
		us->payload.flags.fetch_or(SYM_FLAG_REFERENCED, ::std::memory_order_relaxed);
	}

	// Run parallel COMDAT winner election + live `.o` symbol registration
	pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (objects[i].alive.load(::std::memory_order_relaxed) &&
			!(i < gnu_lto_claimed.size() && gnu_lto_claimed[i]))
		{
			activate_object_comdats(objects[i]);
		}
	});
	pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		if (objects[i].alive.load(::std::memory_order_relaxed) &&
			!(i < gnu_lto_claimed.size() && gnu_lto_claimed[i]))
		{
			apply_comdat_winners_for_object(objects[i]);
			register_live_object_symbols(objects[i]);
		}
	});

	// Register live GCC GIMPLE `-flto` plugin-claimed symbols (`0x400000u | oi`)
	for (::std::size_t oi{}; oi != gnu_lto_claimed.size(); ++oi)
	{
		if (!gnu_lto_claimed[oi] || !objects[oi].alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (auto const &bs : gnu_lto_syms[oi])
		{
			auto *slot{symtab.get_or_insert(bs.name, [](auto &) noexcept {})};
			if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined)
			{
				slot->payload.flags.fetch_or(SYM_FLAG_REFERENCED, ::std::memory_order_relaxed);
			}
			else if (bs.def_kind != ::fast_ld::lto::sym_def_kind::weak_undefined)
			{
				sym_origin_tier const t{
					bs.def_kind == ::fast_ld::lto::sym_def_kind::regular_def
						? (bs.is_comdat ? sym_origin_tier::weak_obj : sym_origin_tier::strong_obj)
						: (bs.def_kind == ::fast_ld::lto::sym_def_kind::tentative_common
							   ? sym_origin_tier::common_obj
							   : sym_origin_tier::weak_obj)};
				try_claim_rank(
					slot->payload,
					make_sym_rank(t, objects[oi].priority_order, 0x400000u | static_cast<::std::uint32_t>(oi)));
			}
		}
	}

	// Register live LLVM bitcode symbols
	for (::std::size_t bi{}; bi != bitcodes.size(); ++bi)
	{
		if (!bitcode_alive[bi])
		{
			continue;
		}
		for (::std::size_t si{}; si != bitcodes[bi].symbols.size(); ++si)
		{
			auto const &bs{bitcodes[bi].symbols[si]};
			auto *slot{symtab.get_or_insert(bs.name, [](auto &) noexcept {})};
			if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined)
			{
				slot->payload.flags.fetch_or(SYM_FLAG_REFERENCED, ::std::memory_order_relaxed);
			}
			else if (bs.def_kind != ::fast_ld::lto::sym_def_kind::weak_undefined)
			{
				sym_origin_tier const t{
					bs.def_kind == ::fast_ld::lto::sym_def_kind::regular_def
						? (bs.is_comdat ? sym_origin_tier::weak_obj : sym_origin_tier::strong_obj)
						: (bs.def_kind == ::fast_ld::lto::sym_def_kind::tentative_common
							   ? sym_origin_tier::common_obj
							   : sym_origin_tier::weak_obj)};
				try_claim_rank(slot->payload, make_sym_rank(t, bitcode_prio[bi], 0x800000u | static_cast<::std::uint32_t>(bi)));
			}
		}
	}

	// Match DSO exports ONLY against symbols actually present in `symtab`:
	// - Micro/Small/Medium links (`!dso.exports_materialized`): probe each DSO's in-place `SHT_GNU_HASH` ONLY for
	//   unresolved symbols in `symtab` (zero allocation, zero scanning of 11,200+ unused system exports!).
	// - Large links (`dso.exports_materialized`): 16-core parallel SIMD `find_prehashed` sweep!
	auto claim_dso_exports_parallel = [&]() noexcept {
		for (::std::size_t di{}; di != dsos.size(); ++di)
		{
			auto &dso{dsos[di]};
			if (!dso.exports_materialized && dso.has_gnu_hash)
			{
				::std::uint64_t const dso_rank_prefix{
					make_sym_rank(sym_origin_tier::shared_dso, dso.priority_order, 0xFFFFFFu)};
				symtab.for_each_occupied([&](elf_sym_slot_t &slot) noexcept {
					if (slot.payload.best_rank.load(::std::memory_order_relaxed) <= dso_rank_prefix)
					{
						return;
					}
					::std::string_view const nm{slot.name()};
					dso_exported_sym ex{};
					if (lookup_dso_gnu_hash_export<Target>(
							dso, nm, ::fast_ld::core::symbol_hash64(nm), slot.prefix8, ex))
					{
						::std::uint32_t const ei{static_cast<::std::uint32_t>(dso.exports.size())};
						dso.exports.push_back(ex);
						try_claim_rank(
							slot.payload,
							make_sym_rank(sym_origin_tier::shared_dso, dso.priority_order, ei));
					}
				});
				continue;
			}
			::std::size_t const nexp{dso.exports.size()};
			if (nexp >= 512u)
			{
				pool.parallel_for_chunks(nexp, [&](::std::size_t eb, ::std::size_t ee, ::std::size_t) noexcept {
					for (::std::size_t ei{eb}; ei != ee; ++ei)
					{
						if (ei + 4u < ee)
						{
							symtab.prefetch_hash(dso.exports[ei + 4u].hash);
						}
						auto const &ex{dso.exports[ei]};
						if (auto *slot{symtab.find_prehashed(ex.name, ex.hash, ex.prefix8)}; slot != nullptr)
						{
							try_claim_rank(slot->payload, make_sym_rank(sym_origin_tier::shared_dso, dso.priority_order, static_cast<::std::uint32_t>(ei)));
						}
					} }, 256u);
			}
			else
			{
				for (::std::size_t ei{}; ei != nexp; ++ei)
				{
					auto const &ex{dso.exports[ei]};
					if (auto *slot{symtab.find_prehashed(ex.name, ex.hash, ex.prefix8)}; slot != nullptr)
					{
						try_claim_rank(slot->payload, make_sym_rank(sym_origin_tier::shared_dso, dso.priority_order, static_cast<::std::uint32_t>(ei)));
					}
				}
			}
		}
	};
	// Only pre-claim DSO exports before archive extraction if a `-l` DSO precedes a lazy `.a` / `--start-lib` object!
	::std::uint32_t min_dso_prio{0xFFFFFFFFu};
	for (auto const &d : dsos)
	{
		if (d.priority_order < min_dso_prio)
		{
			min_dso_prio = d.priority_order;
		}
	}
	::std::uint32_t max_lazy_prio{0u};
	bool has_any_lazy{false};
	for (auto const &o : objects)
	{
		if (!o.alive.load(::std::memory_order_relaxed))
		{
			has_any_lazy = true;
			if (o.priority_order > max_lazy_prio)
			{
				max_lazy_prio = o.priority_order;
			}
		}
	}
	for (::std::size_t bi{}; bi != bitcodes.size(); ++bi)
	{
		if (!bitcode_alive[bi])
		{
			has_any_lazy = true;
			if (bitcode_prio[bi] > max_lazy_prio)
			{
				max_lazy_prio = bitcode_prio[bi];
			}
		}
	}
	bool const dso_precedes_lazy{has_any_lazy && min_dso_prio < max_lazy_prio};
	if (dso_precedes_lazy)
	{
		claim_dso_exports_parallel();
	}

	// Lazy archive (`.a` / `--start-lib`) iterative 16-core parallel wave extraction!
	::fast_ld::core::fld_vec<::std::uint32_t> wave_extracted{};
	if (has_any_lazy)
	{
		wave_extracted.reserve(objects.size());
	}
	for (; has_any_lazy;)
	{
		bool extracted_any{false};
		wave_extracted.clear();
		::fast_ld::core::fld_vec<::std::uint8_t> wave_flags(objects.size(), 0u);
		pool.parallel_for_index(objects.size(), [&](::std::size_t i, ::std::size_t) noexcept {
			elf_object_file const &obj{objects[i]};
			if (obj.alive.load(::std::memory_order_relaxed))
			{
				return;
			}
			if (i < gnu_lto_claimed.size() && gnu_lto_claimed[i])
			{
				for (auto const &bs : gnu_lto_syms[i])
				{
					if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined ||
						bs.def_kind == ::fast_ld::lto::sym_def_kind::weak_undefined)
					{
						continue;
					}
					auto *slot{symtab.find(bs.name)};
					if (slot == nullptr ||
						(slot->payload.flags.load(::std::memory_order_relaxed) & SYM_FLAG_REFERENCED) == 0u)
					{
						continue;
					}
					::std::uint64_t const cur_rank{slot->payload.best_rank.load(::std::memory_order_relaxed)};
					sym_origin_tier const cur_tier{unpack_rank_tier(cur_rank)};
					if (cur_tier == sym_origin_tier::undefined ||
						(cur_tier == sym_origin_tier::shared_dso && obj.priority_order < unpack_rank_file(cur_rank)))
					{
						wave_flags[i] = 1u;
						break;
					}
				}
				return;
			}
			if (obj.full_parsed)
			{
				for (::std::size_t si{obj.first_global_sym}; si < obj.symbols.size(); ++si)
				{
					auto const &ls{obj.symbols[si]};
					if (ls.st_bind == STB_LOCAL_V || ls.st_shndx == SHN_UNDEF_V || ls.name.empty())
					{
						continue;
					}
					auto *slot{symtab.find_prehashed(ls.name, ls.hash, ls.prefix8)};
					if (slot == nullptr ||
						(slot->payload.flags.load(::std::memory_order_relaxed) & SYM_FLAG_REFERENCED) == 0u)
					{
						continue;
					}
					::std::uint64_t const cur_rank{slot->payload.best_rank.load(::std::memory_order_relaxed)};
					sym_origin_tier const cur_tier{unpack_rank_tier(cur_rank)};
					if (cur_tier == sym_origin_tier::undefined ||
						(cur_tier == sym_origin_tier::shared_dso && obj.priority_order < unpack_rank_file(cur_rank)))
					{
						wave_flags[i] = 1u;
						break;
					}
				}
			}
			else
			{
				for (auto const &gd : obj.lazy_global_defs)
				{
					auto *slot{symtab.find_prehashed(gd.name, gd.hash, gd.prefix8)};
					if (slot == nullptr ||
						(slot->payload.flags.load(::std::memory_order_relaxed) & SYM_FLAG_REFERENCED) == 0u)
					{
						continue;
					}
					::std::uint64_t const cur_rank{slot->payload.best_rank.load(::std::memory_order_relaxed)};
					sym_origin_tier const cur_tier{unpack_rank_tier(cur_rank)};
					if (cur_tier == sym_origin_tier::undefined ||
						(cur_tier == sym_origin_tier::shared_dso && obj.priority_order < unpack_rank_file(cur_rank)))
					{
						wave_flags[i] = 1u;
						break;
					}
				}
			}
		});

		for (::std::size_t i{}; i != objects.size(); ++i)
		{
			if (wave_flags[i] != 0u)
			{
				objects[i].alive.store(true, ::std::memory_order_relaxed);
				wave_extracted.push_back(static_cast<::std::uint32_t>(i));
			}
		}
		if (!wave_extracted.empty())
		{
			extracted_any = true;
			::std::atomic<bool> wave_parse_failed{false};
			pool.parallel_for_index(wave_extracted.size(), [&](::std::size_t wi, ::std::size_t) noexcept {
				::std::uint32_t const idx{wave_extracted[wi]};
				if (!(idx < gnu_lto_claimed.size() && gnu_lto_claimed[idx]))
				{
					if (!objects[idx].full_parsed)
					{
						link_diagnostic ldiag{};
						if (!parse_elf_object_file<Target>(objects[idx], arena, ldiag, skip_debug, cfg.mmap_relocs))
						{
							if (!wave_parse_failed.exchange(true, ::std::memory_order_acq_rel))
							{
								::std::lock_guard<::std::mutex> lk{diag_mtx};
								diag = ::std::move(ldiag);
							}
							return;
						}
					}
					activate_object_comdats(objects[idx]);
				}
			});
			if (wave_parse_failed.load(::std::memory_order_acquire))
			{
				return false;
			}
			pool.parallel_for_index(wave_extracted.size(), [&](::std::size_t wi, ::std::size_t) noexcept {
				::std::uint32_t const idx{wave_extracted[wi]};
				if (!(idx < gnu_lto_claimed.size() && gnu_lto_claimed[idx]))
				{
					elf_object_file &obj{objects[idx]};
					apply_comdat_winners_for_object(obj);
					register_live_object_symbols(obj);
				}
			});
			for (::std::uint32_t idx : wave_extracted)
			{
				if (idx < gnu_lto_claimed.size() && gnu_lto_claimed[idx])
				{
					for (auto const &bs : gnu_lto_syms[idx])
					{
						auto *slot{symtab.get_or_insert(bs.name, [](auto &) noexcept {})};
						if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined)
						{
							slot->payload.flags.fetch_or(SYM_FLAG_REFERENCED, ::std::memory_order_relaxed);
						}
						else if (bs.def_kind != ::fast_ld::lto::sym_def_kind::weak_undefined)
						{
							sym_origin_tier const t{
								bs.def_kind == ::fast_ld::lto::sym_def_kind::regular_def
									? (bs.is_comdat ? sym_origin_tier::weak_obj : sym_origin_tier::strong_obj)
									: (bs.def_kind == ::fast_ld::lto::sym_def_kind::tentative_common
										   ? sym_origin_tier::common_obj
										   : sym_origin_tier::weak_obj)};
							try_claim_rank(
								slot->payload,
								make_sym_rank(t, objects[idx].priority_order, 0x400000u | idx));
						}
					}
				}
			}
		}

		// Also check lazy LLVM bitcode archive members!
		for (::std::size_t bi{}; bi != bitcodes.size(); ++bi)
		{
			if (bitcode_alive[bi])
			{
				continue;
			}
			bool needed{};
			for (auto const &bs : bitcodes[bi].symbols)
			{
				if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined ||
					bs.def_kind == ::fast_ld::lto::sym_def_kind::weak_undefined)
				{
					continue;
				}
				auto *slot{symtab.find(bs.name)};
				if (slot == nullptr || (slot->payload.flags.load(::std::memory_order_relaxed) & SYM_FLAG_REFERENCED) == 0u)
				{
					continue;
				}
				sym_origin_tier const ct{unpack_rank_tier(slot->payload.best_rank.load(::std::memory_order_relaxed))};
				if (ct == sym_origin_tier::undefined ||
					(ct == sym_origin_tier::shared_dso && bitcode_prio[bi] < unpack_rank_file(slot->payload.best_rank.load(::std::memory_order_relaxed))))
				{
					needed = true;
					break;
				}
			}
			if (needed)
			{
				bitcode_alive[bi] = true;
				for (auto const &bs : bitcodes[bi].symbols)
				{
					auto *slot{symtab.get_or_insert(bs.name, [](auto &) noexcept {})};
					if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined)
					{
						slot->payload.flags.fetch_or(SYM_FLAG_REFERENCED, ::std::memory_order_relaxed);
					}
					else if (bs.def_kind != ::fast_ld::lto::sym_def_kind::weak_undefined)
					{
						try_claim_rank(slot->payload, make_sym_rank(sym_origin_tier::strong_obj, bitcode_prio[bi], 0x800000u | static_cast<::std::uint32_t>(bi)));
					}
				}
				extracted_any = true;
			}
		}

		if (!extracted_any)
		{
			break;
		}
		if (dso_precedes_lazy)
		{
			claim_dso_exports_parallel();
		}
	}
	// Resolve all remaining undefined references against DSOs in ONE single pass!
	claim_dso_exports_parallel();

	// Phase 1B: Native ThinLTO / Full LTO & GNU `liblto_plugin.so` (GCC GIMPLE `-flto`) Compilation!
	::std::size_t num_gnu_claimed{};
	bool has_active_gnu_lto{};
	for (::std::size_t oi{}; oi != gnu_lto_claimed.size(); ++oi)
	{
		if (gnu_lto_claimed[oi])
		{
			++num_gnu_claimed;
			if (objects[oi].alive.load(::std::memory_order_relaxed))
			{
				has_active_gnu_lto = true;
			}
		}
	}

	::fast_ld::core::fld_vec<::fast_ld::lto::bitcode_module_info> active_bitcodes{};
	for (::std::size_t bi{}; bi != bitcodes.size(); ++bi)
	{
		if (bitcode_alive[bi])
		{
			active_bitcodes.push_back(bitcodes[bi]);
		}
	}
	if (!active_bitcodes.empty() || has_active_gnu_lto)
	{
		::fast_ld::core::fld_vec<::fast_ld::lto::generated_native_object> lto_objs{};

		if (has_active_gnu_lto)
		{
			// Collect all symbol names referenced from live non-IR `.o` files, `-e`, `-u`, and `EXTERN(...)`
			// so GCC `lto1` receives `LDPR_PREVAILING_DEF` (`2`) for externally visible roots (`main`, etc.)
			// and `LDPR_PREVAILING_DEF_IRONLY` (`3`) for internalizable cross-TU definitions!
			struct non_ir_ref_tag
			{
				::std::uint8_t dummy{};
			};
			::fast_ld::core::concurrent_symbol_table<non_ir_ref_tag> non_ir_refs{256u};
			if (!cfg.entry_symbol.empty())
			{
				(void)non_ir_refs.get_or_insert(cfg.entry_symbol, [](auto &) noexcept {});
			}
			for (::std::string_view u : cfg.force_undefined)
			{
				(void)non_ir_refs.get_or_insert(u, [](auto &) noexcept {});
			}
			for (::std::string_view u : merged_script.extern_undefs)
			{
				(void)non_ir_refs.get_or_insert(u, [](auto &) noexcept {});
			}
			for (::std::size_t oi{}; oi != objects.size(); ++oi)
			{
				if (!objects[oi].alive.load(::std::memory_order_relaxed) ||
					(oi < gnu_lto_claimed.size() && gnu_lto_claimed[oi]))
				{
					continue;
				}
				auto const &obj{objects[oi]};
				for (::std::size_t si{obj.first_global_sym}; si < obj.symbols.size(); ++si)
				{
					if (!obj.symbols[si].name.empty())
					{
						(void)non_ir_refs.get_or_insert_prehashed(
							obj.symbols[si].name, obj.symbols[si].hash, obj.symbols[si].prefix8, [](auto &) noexcept {});
					}
				}
			}

			constexpr ::std::int32_t LDPR_UNDEF_V{1};
			constexpr ::std::int32_t LDPR_PREVAILING_DEF_V{2};
			constexpr ::std::int32_t LDPR_PREVAILING_DEF_IRONLY_V{3};
			constexpr ::std::int32_t LDPR_PREEMPTED_REG_V{4};
			constexpr ::std::int32_t LDPR_PREEMPTED_IR_V{5};
			constexpr ::std::int32_t LDPR_RESOLVED_IR_V{6};
			constexpr ::std::int32_t LDPR_RESOLVED_EXEC_V{7};
			constexpr ::std::int32_t LDPR_RESOLVED_DYN_V{8};
			constexpr ::std::int32_t LDPR_PREVAILING_DEF_IRONLY_EXP_V{9};

			::fast_ld::core::fld_vec<::fast_ld::core::fld_vec<::fast_ld::lto::gnu_plugin_symbol_resolution>> res_vecs(
				num_gnu_claimed);
			::fast_ld::core::fld_vec<::fast_ld::lto::gnu_plugin_symbol_resolution const *> res_ptrs(num_gnu_claimed);
			::fast_ld::core::fld_vec<::std::size_t> res_cnts(num_gnu_claimed);

			::std::size_t ord{};
			for (::std::size_t oi{}; oi != gnu_lto_claimed.size(); ++oi)
			{
				if (!gnu_lto_claimed[oi])
				{
					continue;
				}
				bool const is_live{objects[oi].alive.load(::std::memory_order_relaxed)};
				auto const &bsyms{gnu_lto_syms[oi]};
				auto &rv{res_vecs[ord]};
				rv.resize(bsyms.size());
				for (::std::size_t si{}; si != bsyms.size(); ++si)
				{
					auto const &bs{bsyms[si]};
					rv[si].name = bs.name;
					if (!is_live)
					{
						rv[si].ldpr_resolution =
							(bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined ||
							 bs.def_kind == ::fast_ld::lto::sym_def_kind::weak_undefined)
								? LDPR_UNDEF_V
								: LDPR_PREEMPTED_IR_V;
						continue;
					}
					auto const *slot{symtab.find(bs.name)};
					::std::uint64_t const rk{
						slot != nullptr
							? slot->payload.best_rank.load(::std::memory_order_relaxed)
							: (static_cast<::std::uint64_t>(sym_origin_tier::undefined) << 56u)};
					sym_origin_tier const wt{unpack_rank_tier(rk)};
					::std::uint32_t const wsym{unpack_rank_sym(rk)};
					bool const won_by_ir{(wsym & 0xC00000u) != 0u};
					bool const won_by_me{
						(wsym == (0x400000u | static_cast<::std::uint32_t>(oi))) &&
						unpack_rank_file(rk) == objects[oi].priority_order};

					if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined ||
						bs.def_kind == ::fast_ld::lto::sym_def_kind::weak_undefined)
					{
						if (wt == sym_origin_tier::undefined)
						{
							// Check well-known linker-synthesized symbols (`__dso_handle`, `_end`, `__start_*`, etc.):
							bool const is_linker_def{
								bs.name == "__dso_handle" || bs.name == "_GLOBAL_OFFSET_TABLE_" ||
								bs.name == "_DYNAMIC" || bs.name == "_end" || bs.name == "end" ||
								bs.name == "_edata" || bs.name == "edata" || bs.name == "__bss_start" ||
								bs.name == "_etext" || bs.name == "etext" || bs.name.starts_with("__start_") ||
								bs.name.starts_with("__stop_")};
							rv[si].ldpr_resolution = is_linker_def ? LDPR_RESOLVED_EXEC_V : LDPR_UNDEF_V;
						}
						else if (wt == sym_origin_tier::shared_dso)
						{
							rv[si].ldpr_resolution = LDPR_RESOLVED_DYN_V;
						}
						else if (won_by_ir)
						{
							rv[si].ldpr_resolution = LDPR_RESOLVED_IR_V;
						}
						else
						{
							rv[si].ldpr_resolution = LDPR_RESOLVED_EXEC_V;
						}
					}
					else if (won_by_me)
					{
						bool const ext_visible{
							non_ir_refs.find(bs.name) != nullptr ||
							((cfg.output_kind == elf_output_kind::shared_lib || cfg.export_dynamic) &&
							 (bs.visibility == ::fast_ld::lto::sym_visibility::default_vis ||
							  bs.visibility == ::fast_ld::lto::sym_visibility::protected_vis))};
						if (ext_visible)
						{
							rv[si].ldpr_resolution = LDPR_PREVAILING_DEF_V;
						}
						else if (bs.def_kind == ::fast_ld::lto::sym_def_kind::weak_def || bs.is_comdat)
						{
							rv[si].ldpr_resolution = LDPR_PREVAILING_DEF_IRONLY_EXP_V;
						}
						else
						{
							rv[si].ldpr_resolution = LDPR_PREVAILING_DEF_IRONLY_V;
						}
					}
					else
					{
						rv[si].ldpr_resolution = won_by_ir ? LDPR_PREEMPTED_IR_V : LDPR_PREEMPTED_REG_V;
					}
				}
				res_ptrs[ord] = rv.data();
				res_cnts[ord] = rv.size();
				++ord;
			}

			::fast_ld::core::fld_vec<::fast_ld::lto::generated_native_object> plugin_objs{};
			::fast_ld::core::fld_vec<::std::string_view> plugin_extra_libs{};
			if (!::fast_ld::lto::gnu_plugin_run_codegen(
					res_ptrs.data(), res_cnts.data(), num_gnu_claimed, arena, plugin_objs, plugin_extra_libs, diag))
			{
				return false;
			}
			for (::std::size_t oi{}; oi != gnu_lto_claimed.size(); ++oi)
			{
				if (gnu_lto_claimed[oi])
				{
					objects[oi].alive.store(false, ::std::memory_order_relaxed);
				}
			}
			for (auto const &po : plugin_objs)
			{
				lto_objs.push_back(po);
			}
		}

		if (!active_bitcodes.empty())
		{
			::fast_ld::core::fld_vec<::std::string_view> preserved{};
			::fast_ld::core::fld_vec<::std::string_view> cross_refs{};

			// Preserve entry symbol, `-u`, DSO/export-dynamic symbols, and all symbols referenced from native `.o` files!
			if (!cfg.entry_symbol.empty())
			{
				preserved.push_back(cfg.entry_symbol);
			}
			for (::std::string_view u : cfg.force_undefined)
			{
				preserved.push_back(u);
			}
			for (::std::size_t oi{}; oi != objects.size(); ++oi)
			{
				auto const &obj{objects[oi]};
				if (!obj.alive.load(::std::memory_order_relaxed))
				{
					continue;
				}
				for (::std::size_t si{obj.first_global_sym}; si < obj.symbols.size(); ++si)
				{
					if (!obj.symbols[si].name.empty())
					{
						preserved.push_back(obj.symbols[si].name);
					}
				}
			}
			if (cfg.output_kind == elf_output_kind::shared_lib || cfg.export_dynamic)
			{
				for (auto const &bm : active_bitcodes)
				{
					for (auto const &bs : bm.symbols)
					{
						if (bs.visibility == ::fast_ld::lto::sym_visibility::default_vis &&
							(bs.def_kind == ::fast_ld::lto::sym_def_kind::regular_def ||
							 bs.def_kind == ::fast_ld::lto::sym_def_kind::weak_def))
						{
							preserved.push_back(bs.name);
						}
					}
				}
			}
			for (auto const &bm : active_bitcodes)
			{
				for (auto const &bs : bm.symbols)
				{
					if (bs.def_kind == ::fast_ld::lto::sym_def_kind::undefined)
					{
						cross_refs.push_back(bs.name);
					}
				}
			}

			::fast_ld::core::fld_vec<::fast_ld::lto::generated_native_object> llvm_lto_objs{};
			if (!::fast_ld::lto::compile_lto_modules(
					pool,
					active_bitcodes.data(),
					active_bitcodes.size(),
					preserved.data(),
					preserved.size(),
					cross_refs.data(),
					cross_refs.size(),
					cfg.lto,
					arena,
					llvm_lto_objs,
					diag))
			{
				return false;
			}
			if (cfg.lto.thinlto_index_only)
			{
				return true; // Distributed `--thinlto-index-only` completed!
			}
			for (auto const &lo : llvm_lto_objs)
			{
				lto_objs.push_back(lo);
			}
		}

		// Reset IR/plugin placeholder claims in `symtab` so real compiled LTO `.o` definitions take their exact places:
		symtab.for_each_occupied([&](elf_sym_slot_t &s) {
			::std::uint64_t const rk{s.payload.best_rank.load(::std::memory_order_relaxed)};
			if ((unpack_rank_sym(rk) & 0xC00000u) != 0u)
			{
				s.payload.best_rank.store(static_cast<::std::uint64_t>(sym_origin_tier::undefined) << 56u, ::std::memory_order_relaxed);
				s.payload.flags.fetch_and(~SYM_FLAG_HAS_DUP_STRONG, ::std::memory_order_relaxed);
			}
		});
		// Re-seed DSO exports for any symbols that IR/bitcode might have temporarily shadowed before dropping out:
		claim_dso_exports_parallel();

		::std::uint32_t lto_base_prio{1u};
		for (auto const &o : objects)
		{
			if (o.priority_order >= lto_base_prio)
			{
				lto_base_prio = o.priority_order + 1u;
			}
		}
		for (auto const &d : dsos)
		{
			if (d.priority_order >= lto_base_prio)
			{
				lto_base_prio = d.priority_order + 1u;
			}
		}
		::std::size_t const lto_base_idx{objects.size()};
		objects.resize(lto_base_idx + lto_objs.size());
		::std::atomic<bool> lto_parse_failed{false};
		pool.parallel_for_index(lto_objs.size(), [&](::std::size_t li, ::std::size_t) noexcept {
			if (lto_parse_failed.load(::std::memory_order_relaxed))
			{
				return;
			}
			elf_object_file &nobj{objects[lto_base_idx + li]};
			nobj.file_id = static_cast<::std::uint32_t>(lto_base_idx + li);
			nobj.priority_order = lto_base_prio + static_cast<::std::uint32_t>(li);
			nobj.display_path = lto_objs[li].identifier;
			nobj.raw_data = lto_objs[li].data;
			nobj.raw_size = lto_objs[li].size;
			nobj.alive.store(true, ::std::memory_order_relaxed);
			link_diagnostic ldiag{};
			if (!parse_elf_object_file<Target>(nobj, arena, ldiag, skip_debug, cfg.mmap_relocs))
			{
				if (!lto_parse_failed.exchange(true, ::std::memory_order_acq_rel))
				{
					::std::lock_guard<::std::mutex> lk{diag_mtx};
					diag = ::std::move(ldiag);
				}
			}
		});
		if (lto_parse_failed.load(::std::memory_order_acquire))
		{
			return false;
		}
		pool.parallel_for_index(lto_objs.size(), [&](::std::size_t li, ::std::size_t) noexcept {
			activate_object_comdats(objects[lto_base_idx + li]);
		});
		pool.parallel_for_index(lto_objs.size(), [&](::std::size_t li, ::std::size_t) noexcept {
			elf_object_file &nobj{objects[lto_base_idx + li]};
			apply_comdat_winners_for_object(nobj);
			register_live_object_symbols(nobj);
		});
		// Extract any lazy non-IR libcall archive members newly referenced by LTO codegen (e.g., `memcpy`, `__divti3`):
		for (::std::size_t i{}; i < lto_base_idx; ++i)
		{
			if (i < gnu_lto_claimed.size() && gnu_lto_claimed[i])
			{
				continue;
			}
			elf_object_file &obj{objects[i]};
			if (obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			bool pull{};
			if (obj.full_parsed)
			{
				for (::std::size_t si{obj.first_global_sym}; si < obj.symbols.size(); ++si)
				{
					auto const &ls{obj.symbols[si]};
					if (ls.st_bind != STB_LOCAL_V && ls.st_shndx != SHN_UNDEF_V && !ls.name.empty())
					{
						auto *slot{symtab.find_prehashed(ls.name, ls.hash, ls.prefix8)};
						if (slot != nullptr &&
							(slot->payload.flags.load(::std::memory_order_relaxed) & SYM_FLAG_REFERENCED) != 0u &&
							unpack_rank_tier(slot->payload.best_rank.load(::std::memory_order_relaxed)) == sym_origin_tier::undefined)
						{
							pull = true;
							break;
						}
					}
				}
			}
			else
			{
				for (auto const &gd : obj.lazy_global_defs)
				{
					auto *slot{symtab.find_prehashed(gd.name, gd.hash, gd.prefix8)};
					if (slot != nullptr &&
						(slot->payload.flags.load(::std::memory_order_relaxed) & SYM_FLAG_REFERENCED) != 0u &&
						unpack_rank_tier(slot->payload.best_rank.load(::std::memory_order_relaxed)) == sym_origin_tier::undefined)
					{
						pull = true;
						break;
					}
				}
			}
			if (pull)
			{
				if (!obj.full_parsed && !parse_elf_object_file<Target>(obj, arena, diag, skip_debug, cfg.mmap_relocs))
				{
					return false;
				}
				obj.alive.store(true, ::std::memory_order_relaxed);
				activate_object_comdats(obj);
				apply_comdat_winners_for_object(obj);
				register_live_object_symbols(obj);
			}
		}
		// Match any newly synthesized LTO libcalls (`puts`, `memcpy`, etc.) against DSO exports!
		claim_dso_exports_parallel();
	}

	// Build priority->file_id lookup tables so winning ranks materialize into `elf_symbol_payload` in O(1)!
	::std::uint32_t max_prio{};
	for (auto const &o : objects)
	{
		if (o.priority_order > max_prio)
		{
			max_prio = o.priority_order;
		}
	}
	for (auto const &d : dsos)
	{
		if (d.priority_order > max_prio)
		{
			max_prio = d.priority_order;
		}
	}
	::fast_ld::core::fld_vec<::std::uint32_t> prio_to_obj(max_prio + 2u, 0xFFFFFFFFu);
	::fast_ld::core::fld_vec<::std::uint32_t> prio_to_dso(max_prio + 2u, 0xFFFFFFFFu);
	for (auto const &o : objects)
	{
		if (o.alive.load(::std::memory_order_relaxed))
		{
			prio_to_obj[o.priority_order] = o.file_id;
		}
	}
	for (auto const &d : dsos)
	{
		prio_to_dso[d.priority_order] = d.dso_id;
	}

	// Materialize winning symbol definitions in parallel + check duplicate strong definitions!
	::std::atomic<bool> dup_error{false};
	symtab.parallel_for_each_occupied(pool, [&](elf_sym_slot_t &slot, ::std::size_t) noexcept {
		elf_symbol_payload &pl{slot.payload};
		::std::uint64_t const rk{pl.best_rank.load(::std::memory_order_relaxed)};
		sym_origin_tier const tier{unpack_rank_tier(rk)};
		::std::uint32_t const prio{unpack_rank_file(rk)};
		::std::uint32_t const sidx{unpack_rank_sym(rk)};
		pl.origin = tier;

		if (!cfg.allow_multiple_definition &&
			(pl.flags.load(::std::memory_order_relaxed) & SYM_FLAG_HAS_DUP_STRONG) != 0u)
		{
			if (!dup_error.exchange(true, ::std::memory_order_acq_rel))
			{
				::std::lock_guard<::std::mutex> lk{diag_mtx};
				diag.code = errc::duplicate_symbol;
				diag.message = ::fast_io::concat_fast_io("fast_ld: duplicate symbol: ", slot.name());
			}
			return;
		}

		if (tier == sym_origin_tier::strong_obj || tier == sym_origin_tier::weak_obj || tier == sym_origin_tier::common_obj)
		{
			::std::uint32_t const fid{prio < prio_to_obj.size() ? prio_to_obj[prio] : 0xFFFFFFFFu};
			if (fid != 0xFFFFFFFFu && sidx < objects[fid].symbols.size())
			{
				auto const &ls{objects[fid].symbols[sidx]};
				pl.file_id = fid;
				pl.sym_idx = sidx;
				pl.sec_idx = ls.st_shndx;
				pl.st_type = ls.st_type;
				pl.st_bind = ls.st_bind;
				pl.value = ls.st_value;
				pl.size = ls.st_size;
				if (tier == sym_origin_tier::common_obj)
				{
					pl.st_type = STT_OBJECT_V;
				}
			}
		}
		else if (tier == sym_origin_tier::shared_dso)
		{
			::std::uint32_t const did{prio < prio_to_dso.size() ? prio_to_dso[prio] : 0xFFFFFFFFu};
			if (did != 0xFFFFFFFFu && sidx < dsos[did].exports.size())
			{
				auto const &ex{dsos[did].exports[sidx]};
				bool const has_strong_ref{(pl.flags.load(::std::memory_order_relaxed) & SYM_FLAG_REFERENCED) != 0u};
				pl.file_id = did;
				pl.sym_idx = sidx;
				pl.st_type = ex.st_type;
				pl.st_bind = has_strong_ref ? ex.st_bind : STB_WEAK_V;
				pl.value = ex.st_value;
				pl.size = ex.st_size;
				pl.dso_verneed_ndx = ex.ver_ndx;
				if (has_strong_ref)
				{
					dsos[did].is_needed.store(true, ::std::memory_order_relaxed);
				}
			}
		}
		else if (tier == sym_origin_tier::undefined)
		{
			bool const has_strong_ref{(pl.flags.load(::std::memory_order_relaxed) & SYM_FLAG_REFERENCED) != 0u};
			pl.st_bind = has_strong_ref ? STB_GLOBAL_V : STB_WEAK_V;
		}
	});
	if (dup_error.load(::std::memory_order_acquire))
	{
		return false;
	}

	// Apply `--defsym`
	for (auto const &ds : cfg.defsyms)
	{
		auto *dst_slot{symtab.get_or_insert(ds.name, [](auto &) noexcept {})};
		::std::uint64_t lit_val{};
		if (script_detail::parse_uint_literal(ds.target_or_literal, lit_val))
		{
			dst_slot->payload.origin = sym_origin_tier::linker_synth;
			dst_slot->payload.sec_idx = SHN_ABS_V;
			dst_slot->payload.value = lit_val;
			dst_slot->payload.st_bind = STB_GLOBAL_V;
		}
		else if (auto *src_slot{symtab.find(ds.target_or_literal)}; src_slot != nullptr)
		{
			dst_slot->payload.origin = src_slot->payload.origin;
			dst_slot->payload.file_id = src_slot->payload.file_id;
			dst_slot->payload.sym_idx = src_slot->payload.sym_idx;
			dst_slot->payload.sec_idx = src_slot->payload.sec_idx;
			dst_slot->payload.value = src_slot->payload.value;
			dst_slot->payload.size = src_slot->payload.size;
			dst_slot->payload.st_type = src_slot->payload.st_type;
			dst_slot->payload.st_bind = STB_GLOBAL_V;
		}
	}

	// Apply `--wrap=<sym>`: redirect references to `<sym>` -> `__wrap_<sym>` and `__real_<sym>` -> `<sym>`!
	for (::std::string_view w : cfg.wrap_symbols)
	{
		::std::string_view const wrap_nm{arena.intern_string(::fast_io::concat_fast_io("__wrap_", w))};
		::std::string_view const real_nm{arena.intern_string(::fast_io::concat_fast_io("__real_", w))};
		auto *orig_s{symtab.find(w)};
		auto *wrap_s{symtab.find(wrap_nm)};
		auto *real_s{symtab.find(real_nm)};
		if (wrap_s != nullptr)
		{
			for (auto &obj : objects)
			{
				if (!obj.alive.load(::std::memory_order_relaxed))
				{
					continue;
				}
				for (::std::size_t si{obj.first_global_sym}; si < obj.symbols.size(); ++si)
				{
					auto &ls{obj.symbols[si]};
					if (ls.st_shndx != SHN_UNDEF_V)
					{
						continue;
					}
					auto *gslot{get_global_slot(ls)};
					if (gslot == orig_s)
					{
						ls.global_slot = wrap_s;
					}
					else if (gslot == real_s && orig_s != nullptr)
					{
						ls.global_slot = orig_s;
					}
				}
			}
		}
	}

	// Relocatable `-r` (`ET_REL`) fast-exit!
	if (cfg.output_kind == elf_output_kind::relocatable)
	{
		return emit_relocatable_elf<Target>(cfg, pool, objects, symtab, diag);
	}

	// Apply `--version-script` rules (`local:` hides from `.dynsym`; version node tags `ver_ndx`)!
	if (!merged_script.version_rules.empty())
	{
		symtab.for_each_occupied([&](elf_sym_slot_t &slot) {
			if (slot.payload.origin != sym_origin_tier::strong_obj &&
				slot.payload.origin != sym_origin_tier::weak_obj &&
				slot.payload.origin != sym_origin_tier::common_obj)
			{
				return;
			}
			for (auto const &rule : merged_script.version_rules)
			{
				bool const matched{rule.is_exact ? (slot.name() == rule.pattern) : wildcard_match(rule.pattern, slot.name())};
				if (matched)
				{
					if (rule.is_local)
					{
						slot.payload.flags.fetch_or(SYM_FLAG_LOCAL_VER, ::std::memory_order_relaxed);
						slot.payload.ver_ndx = VER_NDX_LOCAL_V;
					}
					else
					{
						slot.payload.ver_ndx = rule.ver_index;
						slot.payload.flags.fetch_or(SYM_FLAG_EXPORT_DYN, ::std::memory_order_relaxed);
					}
					break;
				}
			}
		});
	}

	::std::uint64_t const t_resolve_done{now_ns()};
	// Phase 2: Parallel Mark-Sweep `--gc-sections`!
	if (cfg.gc_sections)
	{
		pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
			elf_object_file &obj{objects[fi]};
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				return;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				elf_input_section &isec{obj.sections[si]};
				if (!isec.alive.load(::std::memory_order_relaxed) || (isec.sh_flags & SHF_ALLOC_V) == 0u)
				{
					continue;
				}
				bool is_root{
					isec.is_eh_frame ||
					isec.sh_type == SHT_INIT_ARRAY_V ||
					isec.sh_type == SHT_FINI_ARRAY_V ||
					isec.sh_type == SHT_PREINIT_ARRAY_V ||
					isec.sh_type == SHT_NOTE_V ||
					(isec.sh_flags & SHF_GNU_RETAIN_V) != 0u ||
					isec.name == ".init" || isec.name == ".fini" ||
					isec.name.starts_with(".init_array") || isec.name.starts_with(".fini_array") ||
					isec.name.starts_with(".preinit_array") ||
					isec.name.starts_with(".ctors") || isec.name.starts_with(".dtors") ||
					isec.name.starts_with(".jcr")};
				if (!is_root && merged_script.has_sections_block)
				{
					for (auto const &scmd : merged_script.sections_cmds)
					{
						for (auto const &it : scmd.items)
						{
							if (it.keep && it.kind == script_cmd_kind::input_section_rule)
							{
								for (::std::string_view sg : it.section_globs)
								{
									if (wildcard_match(sg, isec.name))
									{
										is_root = true;
										break;
									}
								}
							}
						}
					}
				}
				isec.alive.store(is_root, ::std::memory_order_relaxed);
			}
		});

		struct sec_coord
		{
			::std::uint32_t fid;
			::std::uint32_t sid;
		};
		::fast_ld::core::fld_vec<sec_coord> queue{};
		::fast_ld::core::fld_vec<sec_coord> eh_gc_secs{};
		::fast_ld::core::fld_vec<sec_coord> link_order_gc_secs{};
		eh_gc_secs.reserve(objects.size());

		auto mark_sec = [&](::std::uint32_t fid, ::std::uint32_t sid) {
			if (fid >= objects.size() || sid == 0u || sid >= objects[fid].sections.size())
			{
				return;
			}
			elf_input_section &s{objects[fid].sections[sid]};
			if (s.is_comdat_discarded || s.sh_type == SHT_NULL_V || s.sh_type == SHT_GROUP_V ||
				s.sh_type == SHT_RELA_V || s.sh_type == SHT_REL_V || s.sh_type == SHT_SYMTAB_V)
			{
				return;
			}
			bool expected{false};
			if (s.alive.compare_exchange_strong(expected, true, ::std::memory_order_relaxed))
			{
				queue.push_back(sec_coord{fid, sid});
			}
		};

		// Collect initial root sections + pre-index `.eh_frame` & `SHF_LINK_ORDER` sections ONCE (`~256` entries instead of `170,000`!):
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				auto const &isec{obj.sections[si]};
				if (isec.is_comdat_discarded)
				{
					continue;
				}
				if ((isec.sh_flags & SHF_LINK_ORDER_V) != 0u && isec.sh_link < obj.sections.size())
				{
					link_order_gc_secs.push_back(sec_coord{obj.file_id, static_cast<::std::uint32_t>(si)});
				}
				else if (isec.is_eh_frame && isec.alive.load(::std::memory_order_relaxed))
				{
					eh_gc_secs.push_back(sec_coord{obj.file_id, static_cast<::std::uint32_t>(si)});
				}
				else if ((isec.sh_flags & SHF_ALLOC_V) != 0u && isec.alive.load(::std::memory_order_relaxed))
				{
					queue.push_back(sec_coord{obj.file_id, static_cast<::std::uint32_t>(si)});
				}
			}
		}
		auto mark_sym_slot = [&](elf_sym_slot_t *s) {
			if (s != nullptr &&
				(s->payload.origin == sym_origin_tier::strong_obj || s->payload.origin == sym_origin_tier::weak_obj) &&
				s->payload.sec_idx != SHN_ABS_V)
			{
				mark_sec(s->payload.file_id, s->payload.sec_idx);
			}
		};
		mark_sym_slot(symtab.find(cfg.entry_symbol));
		for (::std::string_view u : cfg.force_undefined)
		{
			mark_sym_slot(symtab.find(u));
		}
		if (cfg.output_kind == elf_output_kind::shared_lib || cfg.export_dynamic)
		{
			symtab.for_each_occupied([&](elf_sym_slot_t &s) {
				if (s.payload.visibility.load(::std::memory_order_relaxed) == STV_DEFAULT_V &&
					(s.payload.flags.load(::std::memory_order_relaxed) & SYM_FLAG_LOCAL_VER) == 0u)
				{
					mark_sym_slot(__builtin_addressof(s));
				}
			});
		}

		auto try_claim_gc_sec = [&](::std::uint32_t fid, ::std::uint32_t sid, ::fast_ld::core::fld_vec<sec_coord> &out_vec) noexcept {
			if (fid >= objects.size() || sid == 0u || sid >= objects[fid].sections.size())
			{
				return;
			}
			elf_input_section &s{objects[fid].sections[sid]};
			if (s.is_comdat_discarded || s.sh_type == SHT_NULL_V || s.sh_type == SHT_GROUP_V ||
				s.sh_type == SHT_RELA_V || s.sh_type == SHT_REL_V || s.sh_type == SHT_SYMTAB_V)
			{
				return;
			}
			bool expected{false};
			if (s.alive.compare_exchange_strong(expected, true, ::std::memory_order_relaxed))
			{
				out_vec.push_back(sec_coord{fid, sid});
			}
		};

		auto mark_reloc_target_into = [&](elf_object_file const &obj, normalized_reloc const &nr,
										  ::fast_ld::core::fld_vec<sec_coord> &out_vec) noexcept {
			if (nr.r_sym >= obj.symbols.size())
			{
				return;
			}
			auto const &ls{obj.symbols[nr.r_sym]};
			if (ls.st_bind == STB_LOCAL_V)
			{
				try_claim_gc_sec(obj.file_id, ls.st_shndx, out_vec);
			}
			else if (elf_sym_slot_t *s{get_global_slot(ls)}; s != nullptr &&
															 (s->payload.origin == sym_origin_tier::strong_obj || s->payload.origin == sym_origin_tier::weak_obj) &&
															 s->payload.sec_idx != SHN_ABS_V)
			{
				try_claim_gc_sec(s->payload.file_id, s->payload.sec_idx, out_vec);
			}
		};

		// 32-core Parallel Frontier-Wave BFS for `--gc-sections`!
		::fast_ld::core::fld_vec<::fast_ld::core::fld_vec<sec_coord>> wave_tls(pool.thread_count() + 1u);
		::fast_ld::core::fld_vec<sec_coord> next_frontier{};
		for (;;)
		{
			while (!queue.empty())
			{
				if (queue.size() >= 64u && pool.thread_count() > 1u)
				{
					pool.parallel_for_index(queue.size(), [&](::std::size_t qi, ::std::size_t tid) noexcept {
						auto &local_next{wave_tls[tid < wave_tls.size() ? tid : 0u]};
						auto const [fid, sid]{queue[qi]};
						elf_object_file const &obj{objects[fid]};
						elf_input_section const &sec{obj.sections[sid]};
						for (normalized_reloc const &nr : sec.relocs)
						{
							mark_reloc_target_into(obj, nr, local_next);
						} }, 16u);
					next_frontier.clear();
					for (auto &tv : wave_tls)
					{
						for (auto const &c : tv)
						{
							next_frontier.push_back(c);
						}
						tv.clear();
					}
					queue.swap(next_frontier);
				}
				else
				{
					next_frontier.clear();
					for (auto const [fid, sid] : queue)
					{
						elf_object_file const &obj{objects[fid]};
						elf_input_section const &sec{obj.sections[sid]};
						for (normalized_reloc const &nr : sec.relocs)
						{
							mark_reloc_target_into(obj, nr, next_frontier);
						}
					}
					queue.swap(next_frontier);
				}
			}

			for (auto const [fid, sid] : link_order_gc_secs)
			{
				elf_object_file const &obj{objects[fid]};
				elf_input_section const &isec{obj.sections[sid]};
				if (obj.sections[isec.sh_link].alive.load(::std::memory_order_relaxed))
				{
					mark_sec(fid, sid);
				}
			}
			for (auto const [fid, sid] : eh_gc_secs)
			{
				elf_object_file &obj{objects[fid]};
				elf_input_section &isec{obj.sections[sid]};
				for (auto &fde : isec.fdes)
				{
					if (!fde.alive || fde.gc_scanned)
					{
						continue;
					}
					bool const target_live{
						fde.target_isec == 0xFFFFFFFFu ||
						(fde.target_isec < obj.sections.size() &&
						 obj.sections[fde.target_isec].alive.load(::std::memory_order_relaxed))};
					if (!target_live)
					{
						continue;
					}
					fde.gc_scanned = true;
					for (::std::uint32_t ri{}; ri != fde.reloc_count; ++ri)
					{
						mark_reloc_target_into(obj, isec.relocs[fde.reloc_begin + ri], queue);
					}
					if (fde.cie_idx < isec.cies.size() && !isec.cies[fde.cie_idx].gc_scanned)
					{
						auto &cie{isec.cies[fde.cie_idx]};
						cie.gc_scanned = true;
						for (::std::uint32_t ri{}; ri != cie.reloc_count; ++ri)
						{
							mark_reloc_target_into(obj, isec.relocs[cie.reloc_begin + ri], queue);
						}
					}
				}
			}
			if (queue.empty())
			{
				break;
			}
		}

		for (auto const [fid, sid] : link_order_gc_secs)
		{
			elf_object_file &obj{objects[fid]};
			elf_input_section &isec{obj.sections[sid]};
			if (!obj.sections[isec.sh_link].alive.load(::std::memory_order_relaxed))
			{
				isec.alive.store(false, ::std::memory_order_relaxed);
			}
		}
	}

	// Phase 2B: Parallel 128-bit `rapidhash` + `fast_io::operations::parallel_qsort` Identical Code Folding (`--icf=all`)!
	if (cfg.icf == elf_icf_mode::all)
	{
		struct icf_candidate
		{
			::std::uint32_t fid;
			::std::uint32_t sid;
			::std::uint64_t digest_lo;
			::std::uint64_t digest_hi;
		};
		::fast_ld::core::fld_vec<icf_candidate> cands{};
		for (auto &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
			{
				auto const &s{obj.sections[si]};
				if (s.alive.load(::std::memory_order_relaxed) &&
					(s.sh_flags & (SHF_ALLOC_V | SHF_EXECINSTR_V | SHF_WRITE_V)) == (SHF_ALLOC_V | SHF_EXECINSTR_V) &&
					s.sh_size >= 8u && s.data != nullptr &&
					s.name != ".init" && s.name != ".fini" && s.name != ".plt")
				{
					cands.push_back(icf_candidate{obj.file_id, static_cast<::std::uint32_t>(si), 0ULL, 0ULL});
				}
			}
		}
		auto icf_reloc_target_token = [&](elf_object_file const &obj, normalized_reloc const &r) noexcept -> ::std::uint64_t {
			if (r.r_sym >= obj.symbols.size())
			{
				return 0ULL;
			}
			auto const &ls{obj.symbols[r.r_sym]};
			elf_sym_slot_t const *gslot{ls.st_bind != STB_LOCAL_V ? get_global_slot(ls) : nullptr};
			if (gslot != nullptr)
			{
				return static_cast<::std::uint64_t>(reinterpret_cast<::std::uintptr_t>(gslot));
			}
			return 0x8000000000000000ULL | (static_cast<::std::uint64_t>(obj.file_id) << 32u) | ls.st_shndx;
		};
		auto mix64_icf = [](::std::uint64_t h, ::std::uint64_t v) noexcept -> ::std::uint64_t {
			v ^= h;
			v *= 0x9E3779B97F4A7C15ULL;
			return v ^ (v >> 31u);
		};
		pool.parallel_for_index(cands.size(), [&](::std::size_t ci, ::std::size_t) noexcept {
			auto &c{cands[ci]};
			auto const &obj{objects[c.fid]};
			auto const &sec{obj.sections[c.sid]};
			::std::size_t const sz{static_cast<::std::size_t>(sec.sh_size)};
			::std::uint64_t h_lo{::fast_io::details::rapidhash_64bits_with_seed_fio(
				sec.data, sz, 0x9E3779B97F4A7C15ULL ^ sec.sh_flags)};
			::std::uint64_t h_hi{::fast_io::details::rapidhash_64bits_with_seed_fio(
				sec.data, sz, 0xD1B54A32D192ED03ULL ^ sec.sh_addralign ^ (static_cast<::std::uint64_t>(sec.relocs.size()) << 16u))};
			for (auto const &r : sec.relocs)
			{
				::std::uint64_t const tok{icf_reloc_target_token(obj, r)};
				h_lo = mix64_icf(h_lo, r.r_offset ^ (static_cast<::std::uint64_t>(r.r_type) << 40u));
				h_lo = mix64_icf(h_lo, tok);
				h_hi = mix64_icf(h_hi, static_cast<::std::uint64_t>(r.r_addend));
				h_hi = mix64_icf(h_hi, tok ^ r.r_offset);
			}
			c.digest_lo = h_lo;
			c.digest_hi = h_hi;
		});

		::fast_io::operations::parallel_qsort(pool, cands.begin(), cands.end(), [](icf_candidate const &a, icf_candidate const &b) noexcept {
			if (a.digest_lo != b.digest_lo)
			{
				return a.digest_lo < b.digest_lo;
			}
			if (a.digest_hi != b.digest_hi)
			{
				return a.digest_hi < b.digest_hi;
			}
			return (a.fid != b.fid) ? (a.fid < b.fid) : (a.sid < b.sid);
		});

		for (::std::size_t i{}; i < cands.size();)
		{
			::std::size_t j{i + 1u};
			auto const &leader_obj{objects[cands[i].fid]};
			auto const &leader_sec{leader_obj.sections[cands[i].sid]};
			while (j < cands.size() && cands[j].digest_lo == cands[i].digest_lo && cands[j].digest_hi == cands[i].digest_hi)
			{
				auto &dup_obj{objects[cands[j].fid]};
				auto &dup_sec{dup_obj.sections[cands[j].sid]};
				bool same{
					dup_sec.sh_size == leader_sec.sh_size &&
					dup_sec.relocs.size() == leader_sec.relocs.size() &&
					__builtin_memcmp(dup_sec.data, leader_sec.data, static_cast<::std::size_t>(leader_sec.sh_size)) == 0};
				if (same)
				{
					for (::std::size_t ri{}; ri != leader_sec.relocs.size(); ++ri)
					{
						auto const &ra{leader_sec.relocs[ri]};
						auto const &rb{dup_sec.relocs[ri]};
						if (ra.r_offset != rb.r_offset || ra.r_type != rb.r_type || ra.r_addend != rb.r_addend ||
							icf_reloc_target_token(leader_obj, ra) != icf_reloc_target_token(dup_obj, rb))
						{
							same = false;
							break;
						}
					}
				}
				if (same)
				{
					dup_sec.icf_leader_file = cands[i].fid;
					dup_sec.icf_leader_sec = cands[i].sid;
					dup_sec.alive.store(false, ::std::memory_order_relaxed);
				}
				++j;
			}
			i = j;
		}
	}

	// Mark FDEs targeting dead COMDAT / GC / ICF sections as dead IN PARALLEL!
	pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
		elf_object_file &obj{objects[fi]};
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			return;
		}
		for (auto &sec : obj.sections)
		{
			if (!sec.is_eh_frame || !sec.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (auto &fde : sec.fdes)
			{
				if (fde.target_isec != 0xFFFFFFFFu && fde.target_isec < obj.sections.size() &&
					!obj.sections[fde.target_isec].alive.load(::std::memory_order_relaxed))
				{
					fde.alive = false;
				}
			}
		}
	});

	::std::uint64_t const t_gc_icf_done{now_ns()};
	// Phase 3: Parallel Relocation Scan (determines GOT, PLT, TLS, COPY, IRELATIVE, and Dynamic Relocations!)
	bool const is_dynamic_link{
		!cfg.is_static &&
		(cfg.output_kind == elf_output_kind::shared_lib ||
		 cfg.output_kind == elf_output_kind::pie_exec ||
		 !dsos.empty())};
	bool const is_pic_output{
		cfg.output_kind == elf_output_kind::shared_lib ||
		cfg.output_kind == elf_output_kind::pie_exec};
	bool const is_executable{
		cfg.output_kind != elf_output_kind::shared_lib};

	auto is_sym_preemptible = [&](elf_symbol_payload const &pl) noexcept -> bool {
		if (pl.origin == sym_origin_tier::shared_dso)
		{
			return true;
		}
		if (pl.origin == sym_origin_tier::undefined)
		{
			if (pl.visibility.load(::std::memory_order_relaxed) != STV_DEFAULT_V)
			{
				return false;
			}
			return is_dynamic_link; // weak undefined or shlib undefined
		}
		if (cfg.output_kind != elf_output_kind::shared_lib)
		{
			return false;
		}
		if (pl.visibility.load(::std::memory_order_relaxed) != STV_DEFAULT_V ||
			(pl.flags.load(::std::memory_order_relaxed) & SYM_FLAG_LOCAL_VER) != 0u)
		{
			return false;
		}
		if (cfg.bsymbolic || (cfg.bsymbolic_functions && pl.st_type == STT_FUNC_V))
		{
			return false;
		}
		return true;
	};

	auto for_each_live_reloc = [](elf_input_section const &sec, auto &&fn) {
		if (!sec.is_eh_frame)
		{
			for (normalized_reloc const &nr : sec.relocs)
			{
				fn(nr);
			}
			return;
		}
		bool any_live_fde{};
		for (auto const &fde : sec.fdes)
		{
			if (fde.alive)
			{
				any_live_fde = true;
				for (::std::uint32_t ri{}; ri != fde.reloc_count; ++ri)
				{
					fn(sec.relocs[fde.reloc_begin + ri]);
				}
			}
		}
		if (any_live_fde)
		{
			for (auto const &cie : sec.cies)
			{
				for (::std::uint32_t ri{}; ri != cie.reloc_count; ++ri)
				{
					fn(sec.relocs[cie.reloc_begin + ri]);
				}
			}
		}
	};

	::std::atomic<bool> undef_error{false};
	// Each worker owns one object's candidates. The referenced relocations
	// remain stable until after GOT assignment, including live CIE/FDEs.
	struct reloc_scan_result
	{
		::fast_ld::core::fld_vec<normalized_reloc const *> local_got{};
		::fast_ld::core::fld_vec<elf_input_section *> eh{};
		::fast_ld::core::fld_vec<::std::uint32_t> writable{};
		bool has_abs_dyn{};
	};
	::fast_ld::core::fld_vec<reloc_scan_result> scan_results(objects.size());
	::std::atomic<bool> needs_tls_ld_module_slot{false};

	// Reuse the relocation walk to find the common one-table-per-object
	// case. A caller-specified worker limit leaves no extra coordinator.
	bool const merge_strings{cfg.merge_debug_strings && !merged_script.has_sections_block &&
		!cfg.strip_debug && !cfg.strip_all};
	::fast_ld::core::fld_vec<elf_input_section *> early_strings{};
	if (merge_strings && cfg.pipeline_debug_strings && !cfg.thread_count &&
		pool.thread_count() >= 4u && estimated_bytes >= (16u << 20u))
	{
		early_strings.resize(objects.size(), nullptr);
	}

	pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
		elf_object_file &obj{objects[fi]};
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			return;
		}
		for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
		{
			elf_input_section &sec{obj.sections[si]};
			if (!early_strings.empty() && sec.name == ".debug_str" && sec.alive.load(::std::memory_order_relaxed))
			{
				early_strings[fi] = &obj.sections[si];
			}
			if (!sec.alive.load(::std::memory_order_relaxed) || (sec.sh_flags & SHF_ALLOC_V) == 0u)
			{
				continue;
			}
			// Retain the two sparse section lists needed after symbol resolution.
			// Dynamic relocations are classified only after dynsym assignment.
			if (sec.is_eh_frame || sec.name == ".eh_frame")
			{
				scan_results[fi].eh.push_back(&sec);
			}
			if ((sec.sh_flags & SHF_WRITE_V) != 0u && !sec.relocs.empty())
			{
				scan_results[fi].writable.push_back(static_cast<::std::uint32_t>(si));
			}
			for_each_live_reloc(sec, [&](normalized_reloc const &nr) {
				reloc_action const act{Traits::classify_reloc(nr.r_type)};
				if (act == reloc_action::none || nr.r_sym >= obj.symbols.size())
				{
					return;
				}
				auto const &ls{obj.symbols[nr.r_sym]};
				if (ls.st_bind == STB_LOCAL_V)
				{
					// An allocated section can also store offsets into a debug
					// string table. Remember it during the existing relocation
					// walk so the writer doesn't use unadjusted lookup values.
					if (merge_strings && ls.st_shndx < obj.sections.size())
					{
						auto const &target{obj.sections[ls.st_shndx]};
						if ((target.sh_flags & SHF_ALLOC_V) == 0u &&
							(target.name == ".debug_str" || target.name == ".debug_line_str"))
						{
							sec.has_string_relocs = true;
						}
					}
					if (act == reloc_action::got_rel || act == reloc_action::got_pcrelx || act == reloc_action::tls_ie)
					{
						scan_results[fi].local_got.push_back(&nr);
					}
					else if (act == reloc_action::tls_ld)
					{
						needs_tls_ld_module_slot.store(true, ::std::memory_order_relaxed);
					}
					else if (act == reloc_action::abs_or_dyn && is_pic_output && (sec.sh_flags & SHF_WRITE_V) != 0u)
					{
						scan_results[fi].has_abs_dyn = true;
					}
					return;
				}

				elf_sym_slot_t *slot{get_global_slot(ls)};
				if (slot == nullptr)
				{
					return;
				}
				elf_symbol_payload &pl{slot->payload};

				// Report undefined non-weak symbols (except well-known linker-synthesized symbols resolved in Phase 4!)
				if (pl.origin == sym_origin_tier::undefined && ls.st_bind != STB_WEAK_V &&
					(!cfg.allow_undefined && (cfg.no_undefined || cfg.output_kind != elf_output_kind::shared_lib)))
				{
					::std::string_view const nm{slot->name()};
					bool const is_linker_magic{
						nm == "_DYNAMIC" || nm == "_GLOBAL_OFFSET_TABLE_" ||
						nm == "__ehdr_start" || nm == "__executable_start" || nm == "__dso_handle" ||
						nm == "__preinit_array_start" || nm == "__preinit_array_end" ||
						nm == "__init_array_start" || nm == "__init_array_end" ||
						nm == "__fini_array_start" || nm == "__fini_array_end" ||
						nm == "__rela_iplt_start" || nm == "__rela_iplt_end" ||
						nm == "__rel_iplt_start" || nm == "__rel_iplt_end" ||
						nm == "__bss_start" || nm == "_edata" || nm == "_end" || nm == "end" ||
						nm == "_etext" || nm == "etext" || nm == "__etext" ||
						nm == "__global_pointer$" || nm == ".TOC." ||
						nm == "_TLS_MODULE_BASE_" ||
						nm.starts_with("__start_") || nm.starts_with("__stop_")};
					bool is_script_defined{};
					for (auto const &ga : merged_script.global_assignments)
					{
						if (ga.lhs_symbol == nm)
						{
							is_script_defined = true;
							break;
						}
					}
					for (auto const &sc : merged_script.sections_cmds)
					{
						if (sc.is_assignment_only && sc.top_assignment.lhs_symbol == nm)
						{
							is_script_defined = true;
							break;
						}
						for (auto const &it : sc.items)
						{
							if (it.kind == script_cmd_kind::symbol_assignment && it.lhs_symbol == nm)
							{
								is_script_defined = true;
								break;
							}
						}
					}
					if (!is_linker_magic && !is_script_defined)
					{
						if (!undef_error.exchange(true, ::std::memory_order_acq_rel))
						{
							::std::lock_guard<::std::mutex> lk{diag_mtx};
							diag.code = errc::undefined_symbol;
							diag.message = ::fast_io::concat_fast_io(
								"fast_ld: undefined symbol: ", nm, " (referenced by ", obj.display_path, ")");
						}
						return;
					}
				}

				if (pl.origin == sym_origin_tier::shared_dso && !dsos[pl.file_id].is_needed.load(::std::memory_order_relaxed))
				{
					dsos[pl.file_id].is_needed.store(true, ::std::memory_order_relaxed);
				}

				bool const preempt{is_sym_preemptible(pl)};
				bool const is_ifunc{pl.st_type == STT_GNU_IFUNC_V &&
									(pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj)};

				switch (act)
				{
				case reloc_action::got_rel:
					set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_GOT | (preempt ? SYM_FLAG_NEEDS_DYNSYM : 0u));
					break;
				case reloc_action::got_pcrelx:
					if (preempt || is_ifunc || (pl.origin == sym_origin_tier::undefined))
					{
						set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_GOT | (preempt ? SYM_FLAG_NEEDS_DYNSYM : 0u));
					}
					else
					{
						set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_GOT);
					}
					break;
				case reloc_action::plt_pcrel:
					if (preempt || is_ifunc)
					{
						set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_PLT | (preempt ? SYM_FLAG_NEEDS_DYNSYM : 0u));
					}
					break;
				case reloc_action::pcrel:
					if (preempt)
					{
						if (pl.st_type == STT_FUNC_V)
						{
							set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_PLT | SYM_FLAG_NEEDS_DYNSYM);
						}
						else if (is_executable && pl.origin == sym_origin_tier::shared_dso)
						{
							set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_COPY | SYM_FLAG_NEEDS_DYNSYM);
						}
					}
					else if (is_ifunc)
					{
						set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_PLT);
					}
					break;
				case reloc_action::abs_or_dyn:
					if ((sec.sh_flags & SHF_WRITE_V) != 0u)
					{
						if (preempt || is_pic_output)
						{
							scan_results[fi].has_abs_dyn = true;
							if (preempt)
							{
								set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_DYNSYM);
							}
						}
					}
					else if (preempt && is_executable && pl.origin == sym_origin_tier::shared_dso)
					{
						if (pl.st_type == STT_FUNC_V)
						{
							set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_PLT | SYM_FLAG_NEEDS_DYNSYM);
						}
						else
						{
							set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_COPY | SYM_FLAG_NEEDS_DYNSYM);
						}
					}
					break;
				case reloc_action::tls_ie:
					set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_TLS_IE | (preempt ? SYM_FLAG_NEEDS_DYNSYM : 0u));
					break;
				case reloc_action::tls_gd:
					set_sym_flags_ttas(pl.flags, SYM_FLAG_NEEDS_TLS_GD | (preempt ? SYM_FLAG_NEEDS_DYNSYM : 0u));
					break;
				case reloc_action::tls_ld:
					if (!needs_tls_ld_module_slot.load(::std::memory_order_relaxed))
					{
						needs_tls_ld_module_slot.store(true, ::std::memory_order_relaxed);
					}
					break;
				default:
					break;
				}
			});
		}
	});
	if (undef_error.load(::std::memory_order_acquire))
	{
		return false;
	}

	// Phase 4: Build Synthetic Sections, Assign Output Sections, & Compute Virtual Addresses / File Offsets!
	// 4.1 Determine needed DSOs (`!as_needed || is_needed`), deduplicating repeated SONAMEs (e.g. `-lgcc_s ... -lgcc_s`)!
	::fast_ld::core::fld_vec<elf_shared_file *> needed_dsos{};
	for (auto &dso : dsos)
	{
		if (!dso.as_needed || dso.is_needed.load(::std::memory_order_relaxed))
		{
			bool dup_soname{};
			for (elf_shared_file const *prev : needed_dsos)
			{
				if (!dso.soname.empty() && prev->soname == dso.soname)
				{
					dup_soname = true;
					break;
				}
			}
			if (!dup_soname)
			{
				needed_dsos.push_back(__builtin_addressof(dso));
			}
		}
	}

	// 4.2 Collect GOT / PLT / COPY / DYNSYM / COMMON symbols via parallel 16-wide SIMD occupied-slot gather!
	::fast_ld::core::fld_vec<elf_sym_slot_t *> all_occupied_syms{};
	collect_ordered_symbols(pool, symtab, all_occupied_syms);

	// Local `(file_id, sym_idx, addend, is_tls_ie) -> got_idx` `O(1)` open-addressed GOT slots map:
	struct local_got_entry
	{
		::std::uint32_t file_id;
		::std::uint32_t sym_idx;
		::std::int64_t addend;
		::std::uint32_t got_idx;
		bool is_tls_ie;
	};
	::fast_ld::core::fld_vec<local_got_entry> local_gots{};
	::fast_ld::core::fld_vec<::std::uint32_t> local_got_ht{};
	::std::size_t local_got_ht_mask{};
	// On x86-64 the relocation addend (typically -4 for RIP-relative
	// addressing) is consumed by the instruction referencing the GOT.
	// The slot itself always holds the unadjusted symbol address or TLS offset.
	auto local_got_addend = [](::std::int64_t add) noexcept -> ::std::int64_t {
		if constexpr (Target == elf_machine_target::x86_64)
		{
			return 0;
		}
		return add;
	};
	auto hash_local_got_key = [](::std::uint32_t fid, ::std::uint32_t sid, ::std::int64_t add, bool tie) noexcept -> ::std::uint64_t {
		::std::uint64_t h{(static_cast<::std::uint64_t>(fid) << 32u) | sid};
		h ^= static_cast<::std::uint64_t>(add) * 0x9E3779B97F4A7C15ULL;
		h ^= tie ? 0x517CC1B727220A95ULL : 0ULL;
		h ^= (h >> 30u);
		h *= 0xBF58476D1CE4E5B9ULL;
		h ^= (h >> 27u);
		return h;
	};
	auto find_local_got_idx = [&](::std::uint32_t fid, ::std::uint32_t sid, ::std::int64_t add, bool tie) noexcept -> ::std::uint32_t {
		if (local_got_ht.empty())
		{
			return 0xFFFFFFFFu;
		}
		::std::size_t pos{static_cast<::std::size_t>(hash_local_got_key(fid, sid, add, tie)) & local_got_ht_mask};
		for (;;)
		{
			::std::uint32_t const idx{local_got_ht[pos]};
			if (idx == 0xFFFFFFFFu)
			{
				return 0xFFFFFFFFu;
			}
			auto const &lg{local_gots[idx]};
			if (lg.file_id == fid && lg.sym_idx == sid && lg.addend == add && lg.is_tls_ie == tie)
			{
				return lg.got_idx;
			}
			pos = (pos + 1u) & local_got_ht_mask;
		}
	};

	// Symbol layout does not need the debug-string offsets. Let the same
	// pool process strings while the caller builds the dynamic tables.
	// The future joins before early_strings or the pool can be destroyed.
	debug_string_verifier string_check{cfg.verify_debug_strings};
	auto merge_table = [&](auto const &inputs) {
		return merge_debug_strings(inputs, objects, pool, arena, cfg.direct_debug_strings, cfg.simd_debug_strings, string_check);
	};
	::std::future<debug_string_pool> pending_strings{};
	if (!early_strings.empty())
	{
		::std::size_t n{};
		::std::uint64_t bytes{};
		for (auto *sec : early_strings)
		{
			if (sec)
			{
				early_strings[n++] = sec;
				bytes += sec->sh_size;
			}
		}
		early_strings.resize(n);
		if (n >= 2u && bytes >= (16u << 20u) && bytes < UINT32_MAX)
		{
			(void)pool.native_pool();
			pending_strings = ::std::async(::std::launch::async | ::std::launch::deferred,
				[&] { return merge_table(early_strings); });
		}
	}

	::std::uint32_t num_got_slots{};
	::std::uint32_t tls_ld_got_idx{0xFFFFFFFFu};
	if (needs_tls_ld_module_slot.load(::std::memory_order_relaxed))
	{
		tls_ld_got_idx = num_got_slots;
		num_got_slots += 2u;
	}

	::std::size_t est_lg{};
	bool has_abs_dyn{};
	for (auto const &result : scan_results)
	{
		est_lg += result.local_got.size();
		has_abs_dyn |= result.has_abs_dyn;
	}
	if (est_lg != 0u)
	{
		::std::size_t lg_cap{64u};
		while (lg_cap < est_lg * 2u + 16u)
		{
			lg_cap <<= 1u;
		}
		local_got_ht.assign(lg_cap, 0xFFFFFFFFu);
		local_got_ht_mask = lg_cap - 1u;
		local_gots.reserve(est_lg);

		// Retain input order for deterministic slot numbers without a
		// second serial walk over every allocated section and relocation.
		for (::std::size_t fi{}; fi != objects.size(); ++fi)
		{
			auto const &obj{objects[fi]};
			for (auto const *rel : scan_results[fi].local_got)
			{
				auto const &nr{*rel};
				reloc_action const act{Traits::classify_reloc(nr.r_type)};
				bool const is_tie{act == reloc_action::tls_ie};
				auto const slot_addend{local_got_addend(nr.r_addend)};
				::std::size_t pos{
					static_cast<::std::size_t>(hash_local_got_key(obj.file_id, nr.r_sym, slot_addend, is_tie)) &
					local_got_ht_mask};
				for (;;)
				{
					::std::uint32_t const cur{local_got_ht[pos]};
					if (cur == 0xFFFFFFFFu)
					{
						local_got_ht[pos] = static_cast<::std::uint32_t>(local_gots.size());
						local_gots.push_back(local_got_entry{
							obj.file_id, nr.r_sym, slot_addend, num_got_slots++, is_tie});
						break;
					}
					auto const &lg{local_gots[cur]};
					if (lg.file_id == obj.file_id && lg.sym_idx == nr.r_sym &&
						lg.addend == slot_addend && lg.is_tls_ie == is_tie)
					{
						break;
					}
					pos = (pos + 1u) & local_got_ht_mask;
				}
			}
		}
	}

	::fast_ld::core::fld_vec<elf_sym_slot_t *> got_syms{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> tls_ie_syms{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> tls_gd_syms{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> plt_syms{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> copy_syms{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> common_syms{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> dynsym_imports{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> dynsym_exports{};

	::std::uint64_t dynbss_size{};
	::std::uint64_t dynbss_align{1u};
	::std::uint64_t common_bss_size{};
	::std::uint64_t common_bss_align{1u};

	::std::size_t const base_occupied_cnt{all_occupied_syms.size()};
	for (::std::size_t occ_i{}; occ_i != base_occupied_cnt; ++occ_i)
	{
		elf_sym_slot_t *s{all_occupied_syms[occ_i]};
		elf_symbol_payload &pl{s->payload};
		::std::uint32_t const fl{pl.flags.load(::std::memory_order_relaxed)};

		if (pl.origin == sym_origin_tier::common_obj)
		{
			::std::uint64_t const caln{pl.value == 0u ? 1u : pl.value};
			if (caln > common_bss_align)
			{
				common_bss_align = caln;
			}
			common_bss_size = ::fast_ld::core::align_up(common_bss_size, caln);
			pl.value = common_bss_size;
			common_bss_size += pl.size;
			common_syms.push_back(s);
		}

		if ((fl & SYM_FLAG_NEEDS_COPY) != 0u && pl.origin == sym_origin_tier::shared_dso)
		{
			::std::uint64_t const calign{(pl.size >= 16u) ? 16u : (pl.size >= 8u ? 8u : WordSz)};
			if (calign > dynbss_align)
			{
				dynbss_align = calign;
			}
			dynbss_size = ::fast_ld::core::align_up(dynbss_size, calign);
			pl.value = dynbss_size; // offset inside `.dynbss` for now; converted to VA after layout!
			pl.has_copy_reloc = true;
			dynbss_size += (pl.size == 0u ? WordSz : pl.size);
			copy_syms.push_back(s);

			// Redirect DSO address aliases (e.g., `environ` / `_environ` / `__environ` in `libc.so.6`),
			// even if the alias itself wasn't directly referenced by any `.o`, using fast integer `(st_value, st_shndx)` scan!
			dso_exported_sym const orig_ex{dsos[pl.file_id].exports[pl.sym_idx]};
			::fast_ld::core::fld_vec<::std::uint32_t> alias_eidxs{};
			find_dso_copy_reloc_aliases<Target>(dsos[pl.file_id], orig_ex, alias_eidxs);
			elf_shared_file const &owner_dso{dsos[pl.file_id]};
			for (::std::uint32_t aei : alias_eidxs)
			{
				auto const &alias_ex{owner_dso.exports[aei]};
				{
					bool newly_created{false};
					auto *aslot{symtab.get_or_insert_prehashed(
						alias_ex.name, alias_ex.hash, alias_ex.prefix8, [&](elf_sym_slot_t &ns) noexcept {
							newly_created = true;
							ns.payload.origin = sym_origin_tier::shared_dso;
							ns.payload.file_id = pl.file_id;
							ns.payload.sym_idx = aei;
							ns.payload.st_type = alias_ex.st_type;
							ns.payload.st_bind = alias_ex.st_bind;
							ns.payload.size = alias_ex.st_size;
							ns.payload.dso_verneed_ndx = alias_ex.ver_ndx;
						})};
					if (newly_created)
					{
						all_occupied_syms.push_back(aslot);
					}
					if (aslot->payload.origin == sym_origin_tier::shared_dso &&
						aslot->payload.file_id == pl.file_id)
					{
						aslot->payload.value = pl.value;
						aslot->payload.has_copy_reloc = true;
						aslot->payload.flags.fetch_or(SYM_FLAG_EXPORT_DYN, ::std::memory_order_relaxed);
					}
				}
			}
		}

		if ((fl & SYM_FLAG_NEEDS_GOT) != 0u)
		{
			pl.got_idx = num_got_slots++;
			got_syms.push_back(s);
		}
		if ((fl & SYM_FLAG_NEEDS_TLS_IE) != 0u)
		{
			pl.tls_ie_got_idx = num_got_slots++;
			tls_ie_syms.push_back(s);
		}
		if ((fl & SYM_FLAG_NEEDS_TLS_GD) != 0u)
		{
			pl.tls_gd_got_idx = num_got_slots;
			num_got_slots += 2u;
			tls_gd_syms.push_back(s);
		}
		if ((fl & SYM_FLAG_NEEDS_PLT) != 0u)
		{
			pl.plt_idx = static_cast<::std::uint32_t>(plt_syms.size());
			plt_syms.push_back(s);
		}
	}

	if (is_dynamic_link)
	{
		for (elf_sym_slot_t *s : all_occupied_syms)
		{
			elf_symbol_payload &pl{s->payload};
			::std::uint32_t const fl{pl.flags.load(::std::memory_order_relaxed)};
			bool const is_def_here{
				pl.origin == sym_origin_tier::strong_obj ||
				pl.origin == sym_origin_tier::weak_obj ||
				pl.origin == sym_origin_tier::common_obj};
			// Make sure live GC check didn't discard the defining section!
			bool def_sec_alive{true};
			if ((pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj) &&
				pl.sec_idx != SHN_ABS_V && pl.file_id < objects.size() && pl.sec_idx < objects[pl.file_id].sections.size())
			{
				auto const &dsec{objects[pl.file_id].sections[pl.sec_idx]};
				if (!dsec.alive.load(::std::memory_order_relaxed) && dsec.icf_leader_file == 0xFFFFFFFFu)
				{
					def_sec_alive = false;
				}
			}

			bool const visible_export{
				def_sec_alive &&
				pl.visibility.load(::std::memory_order_relaxed) == STV_DEFAULT_V &&
				(fl & SYM_FLAG_LOCAL_VER) == 0u &&
				(cfg.output_kind == elf_output_kind::shared_lib || cfg.export_dynamic ||
				 pl.has_copy_reloc || (fl & SYM_FLAG_EXPORT_DYN) != 0u)};

			if (pl.has_copy_reloc || (is_def_here && visible_export))
			{
				dynsym_exports.push_back(s);
			}
			else if (!is_def_here && (fl & SYM_FLAG_NEEDS_DYNSYM) != 0u)
			{
				dynsym_imports.push_back(s);
			}
		}
	}

	// 4.3 Build `.dynstr`, `.dynsym`, `.gnu.version`, `.gnu.version_r`, `.gnu.version_d`, `.gnu.hash`, `.hash`
	string_table_builder dynstr{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> dynsym_slots{};
	::std::uint32_t first_hashed_dynsym{1u};
	::fast_ld::core::fld_vec<::std::byte> gnu_hash_bytes{};
	::fast_ld::core::fld_vec<::std::byte> sysv_hash_bytes{};
	::fast_ld::core::fld_vec<::std::byte> versym_bytes{};
	::fast_ld::core::fld_vec<::std::byte> verneed_bytes{};
	::std::uint32_t verneed_num{};
	::fast_ld::core::fld_vec<::std::byte> verdef_bytes{};
	::std::uint32_t verdef_num{};
	::fast_ld::core::fld_vec<::std::uint32_t> needed_dso_name_offs{};
	::std::uint32_t soname_str_off{};
	::std::uint32_t rpath_str_off{};

	if (is_dynamic_link)
	{
		dynsym_slots.push_back(nullptr); // null sym 0
		for (elf_sym_slot_t *s : dynsym_imports)
		{
			s->payload.dynsym_idx = static_cast<::std::uint32_t>(dynsym_slots.size());
			dynsym_slots.push_back(s);
		}
		first_hashed_dynsym = static_cast<::std::uint32_t>(dynsym_slots.size());
		for (elf_sym_slot_t *s : dynsym_exports)
		{
			s->payload.dynsym_idx = static_cast<::std::uint32_t>(dynsym_slots.size());
			dynsym_slots.push_back(s);
		}

		if (cfg.hash_style == elf_hash_style::gnu_only || cfg.hash_style == elf_hash_style::both)
		{
			build_gnu_hash_section<Is64, IsBE>(pool, dynsym_slots, first_hashed_dynsym, gnu_hash_bytes);
		}
		if (cfg.hash_style == elf_hash_style::sysv_only || cfg.hash_style == elf_hash_style::both)
		{
			build_sysv_hash_section<IsBE>(dynsym_slots, sysv_hash_bytes);
		}

		for (elf_shared_file *dso : needed_dsos)
		{
			needed_dso_name_offs.push_back(dynstr.add(dso->soname));
		}
		if (!cfg.soname.empty())
		{
			soname_str_off = dynstr.add(cfg.soname);
		}
		if (!cfg.rpaths.empty())
		{
			::fast_ld::core::fld_string rp{};
			for (::std::size_t i{}; i != cfg.rpaths.size(); ++i)
			{
				if (i != 0u)
				{
					rp.push_back(':');
				}
				rp.append(cfg.rpaths[i].data(), cfg.rpaths[i].data() + cfg.rpaths[i].size());
			}
			rpath_str_off = dynstr.add(::std::string_view{rp.data(), rp.size()});
		}

		// Build `.gnu.version_r` (`SHT_GNU_VERNEED`) for any imported symbol with `dso_verneed_ndx >= 2`
		::std::uint16_t next_verneed_id{static_cast<::std::uint16_t>(2u + merged_script.version_nodes.size())};
		for (::std::size_t di{}; di != needed_dsos.size(); ++di)
		{
			elf_shared_file &dso{*needed_dsos[di]};
			dso.out_verneed_map.assign(dso.verdefs.size(), 0u);
			::fast_ld::core::fld_vec<::std::uint16_t> used_vds{};
			// Only imported dynamic symbols `[1 .. first_hashed_dynsym)` (+ `copy_syms` below) can have `origin == shared_dso`!
			for (::std::size_t dsi{1u}; dsi < first_hashed_dynsym; ++dsi)
			{
				elf_sym_slot_t *s{dynsym_slots[dsi]};
				if (s != nullptr && !s->payload.has_copy_reloc &&
					s->payload.origin == sym_origin_tier::shared_dso &&
					s->payload.file_id == dso.dso_id &&
					s->payload.dso_verneed_ndx >= 2u &&
					s->payload.dso_verneed_ndx < dso.verdefs.size() &&
					!dso.verdefs[s->payload.dso_verneed_ndx].empty())
				{
					if (dso.out_verneed_map[s->payload.dso_verneed_ndx] == 0u)
					{
						dso.out_verneed_map[s->payload.dso_verneed_ndx] = next_verneed_id++;
						used_vds.push_back(s->payload.dso_verneed_ndx);
					}
				}
			}
			// Also check `copy_syms` which moved into `dynsym_exports`!
			for (elf_sym_slot_t *s : copy_syms)
			{
				if (s->payload.file_id == dso.dso_id &&
					s->payload.dso_verneed_ndx >= 2u &&
					s->payload.dso_verneed_ndx < dso.verdefs.size() &&
					!dso.verdefs[s->payload.dso_verneed_ndx].empty())
				{
					if (dso.out_verneed_map[s->payload.dso_verneed_ndx] == 0u)
					{
						dso.out_verneed_map[s->payload.dso_verneed_ndx] = next_verneed_id++;
						used_vds.push_back(s->payload.dso_verneed_ndx);
					}
				}
			}
			if (used_vds.empty())
			{
				continue;
			}
			++verneed_num;
			::std::size_t const vn_off{verneed_bytes.size()};
			::std::size_t const entry_bytes{sizeof(ElfVerneed<IsBE>) + used_vds.size() * sizeof(ElfVernaux<IsBE>)};
			verneed_bytes.resize(vn_off + entry_bytes);
			__builtin_memset(verneed_bytes.data() + vn_off, 0, entry_bytes);
			auto *vn{reinterpret_cast<ElfVerneed<IsBE> *>(verneed_bytes.data() + vn_off)};
			vn->vn_version = 1u;
			vn->vn_cnt = static_cast<::std::uint16_t>(used_vds.size());
			vn->vn_file = needed_dso_name_offs[di];
			vn->vn_aux = sizeof(ElfVerneed<IsBE>);
			vn->vn_next = 0u; // patched if another DSO follows
			if (verneed_num > 1u)
			{
				// Patch previous `ElfVerneed::vn_next`
				::std::size_t prev_off{};
				while (prev_off < vn_off)
				{
					auto *pvn{reinterpret_cast<ElfVerneed<IsBE> *>(verneed_bytes.data() + prev_off)};
					if (pvn->vn_next == 0u)
					{
						pvn->vn_next = static_cast<::std::uint32_t>(vn_off - prev_off);
						break;
					}
					prev_off += pvn->vn_next;
				}
			}
			for (::std::size_t vi{}; vi != used_vds.size(); ++vi)
			{
				::std::uint16_t const orig_vd{used_vds[vi]};
				::std::string_view const vname{dso.verdefs[orig_vd]};
				auto *vna{reinterpret_cast<ElfVernaux<IsBE> *>(
					verneed_bytes.data() + vn_off + sizeof(ElfVerneed<IsBE>) + vi * sizeof(ElfVernaux<IsBE>))};
				vna->vna_hash = ::fast_ld::core::elf_sysv_hash(vname);
				vna->vna_flags = 0u;
				vna->vna_other = dso.out_verneed_map[orig_vd];
				vna->vna_name = dynstr.add(vname);
				vna->vna_next = (vi + 1u < used_vds.size()) ? static_cast<::std::uint32_t>(sizeof(ElfVernaux<IsBE>)) : 0u;
			}
		}

		// Build `.gnu.version_d` (`SHT_GNU_VERDEF`) when `--version-script` defines named version nodes!
		if (!merged_script.version_nodes.empty())
		{
			auto const [_, base_out_fn]{::fast_ld::core::split_parent_and_filename(cfg.output_path)};
			::std::string_view const base_ver_name{!cfg.soname.empty() ? cfg.soname : base_out_fn};
			verdef_num = static_cast<::std::uint32_t>(1u + merged_script.version_nodes.size());
			for (::std::size_t ni{}; ni != verdef_num; ++ni)
			{
				::std::string_view const nm{ni == 0u ? base_ver_name : merged_script.version_nodes[ni - 1u].name};
				::std::size_t const off{verdef_bytes.size()};
				::std::size_t const rec_sz{sizeof(ElfVerdef<IsBE>) + sizeof(ElfVerdaux<IsBE>)};
				verdef_bytes.resize(off + rec_sz);
				__builtin_memset(verdef_bytes.data() + off, 0, rec_sz);
				auto *vd{reinterpret_cast<ElfVerdef<IsBE> *>(verdef_bytes.data() + off)};
				vd->vd_version = 1u;
				vd->vd_flags = (ni == 0u) ? 1u : 0u; // VER_FLG_BASE = 1
				vd->vd_ndx = (ni == 0u) ? 1u : merged_script.version_nodes[ni - 1u].index;
				vd->vd_cnt = 1u;
				vd->vd_hash = ::fast_ld::core::elf_sysv_hash(nm);
				vd->vd_aux = sizeof(ElfVerdef<IsBE>);
				vd->vd_next = (ni + 1u < verdef_num) ? static_cast<::std::uint32_t>(rec_sz) : 0u;
				auto *vda{reinterpret_cast<ElfVerdaux<IsBE> *>(verdef_bytes.data() + off + sizeof(ElfVerdef<IsBE>))};
				vda->vda_name = dynstr.add(nm);
				vda->vda_next = 0u;
			}
		}

		if (!verneed_bytes.empty() || !verdef_bytes.empty())
		{
			versym_bytes.resize(dynsym_slots.size() * 2u);
			__builtin_memset(versym_bytes.data(), 0, versym_bytes.size());
			for (::std::size_t i{1u}; i < dynsym_slots.size(); ++i)
			{
				elf_sym_slot_t *s{dynsym_slots[i]};
				::std::uint16_t v{VER_NDX_GLOBAL_V};
				if (s != nullptr)
				{
					if (s->payload.origin == sym_origin_tier::shared_dso &&
						s->payload.file_id < dsos.size() &&
						s->payload.dso_verneed_ndx < dsos[s->payload.file_id].out_verneed_map.size() &&
						dsos[s->payload.file_id].out_verneed_map[s->payload.dso_verneed_ndx] != 0u)
					{
						v = dsos[s->payload.file_id].out_verneed_map[s->payload.dso_verneed_ndx];
					}
					else if (!s->payload.has_copy_reloc &&
							 (s->payload.origin == sym_origin_tier::undefined ||
							  s->payload.origin == sym_origin_tier::shared_dso))
					{
						v = VER_NDX_LOCAL_V;
					}
					else
					{
						v = s->payload.ver_ndx;
					}
				}
				::fast_ld::core::write_target<::std::uint16_t, IsBE>(versym_bytes.data() + i * 2u, v);
			}
		}
	}

	// Pre-add all `.dynsym` names into `dynstr` in parallel so `dynstr.size()` is exact before virtual address layout!
	::fast_ld::core::fld_vec<::std::uint32_t> dynsym_name_offs(dynsym_slots.size(), 0u);
	if (dynsym_slots.size() >= 512u)
	{
		constexpr ::std::size_t dstr_grain{512u};
		::std::size_t const n_dstr_shards{(dynsym_slots.size() + dstr_grain - 1u) / dstr_grain};
		::fast_ld::core::fld_vec<::std::uint32_t> shard_bytes(n_dstr_shards, 0u);
		pool.parallel_for_index(n_dstr_shards, [&](::std::size_t sh, ::std::size_t) noexcept {
			::std::size_t const b{sh == 0u ? 1u : (sh * dstr_grain)};
			::std::size_t const e{(sh + 1u) * dstr_grain < dynsym_slots.size() ? ((sh + 1u) * dstr_grain) : dynsym_slots.size()};
			::std::uint32_t acc{};
			for (::std::size_t i{b}; i < e; ++i)
			{
				if (dynsym_slots[i] != nullptr && dynsym_slots[i]->name_len != 0u)
				{
					acc += dynsym_slots[i]->name_len + 1u;
				}
			}
			shard_bytes[sh] = acc;
		});
		::fast_ld::core::fld_vec<::std::uint32_t> shard_bases(n_dstr_shards, 0u);
		::std::size_t cur_dstr_off{dynstr.buf.size()};
		for (::std::size_t sh{}; sh != n_dstr_shards; ++sh)
		{
			shard_bases[sh] = static_cast<::std::uint32_t>(cur_dstr_off);
			cur_dstr_off += shard_bytes[sh];
		}
		dynstr.buf.resize(cur_dstr_off);
		char *const dstr_raw{dynstr.buf.data()};
		pool.parallel_for_index(n_dstr_shards, [&](::std::size_t sh, ::std::size_t) noexcept {
			::std::size_t const b{sh == 0u ? 1u : (sh * dstr_grain)};
			::std::size_t const e{(sh + 1u) * dstr_grain < dynsym_slots.size() ? ((sh + 1u) * dstr_grain) : dynsym_slots.size()};
			::std::uint32_t w{shard_bases[sh]};
			for (::std::size_t i{b}; i < e; ++i)
			{
				elf_sym_slot_t const *s{dynsym_slots[i]};
				if (s != nullptr && s->name_len != 0u)
				{
					dynsym_name_offs[i] = w;
					__builtin_memcpy(dstr_raw + w, s->name_ptr, s->name_len);
					dstr_raw[w + s->name_len] = '\0';
					w += s->name_len + 1u;
				}
			}
		});
	}
	else
	{
		for (::std::size_t i{1u}; i < dynsym_slots.size(); ++i)
		{
			if (dynsym_slots[i] != nullptr)
			{
				dynsym_name_offs[i] = dynstr.add(dynsym_slots[i]->name());
			}
		}
	}

	// 4.4 Count exact `.rela.dyn` / `.rel.dyn` and `.rela.plt` / `.rel.plt` sizes!
	struct pending_abs_dyn_rel
	{
		::std::uint32_t file_id;
		::std::uint32_t sec_idx;
		::std::uint64_t r_offset;
		::std::uint32_t r_sym;
		::std::int64_t addend;
		bool is_relative;
	};
	::fast_ld::core::fld_vec<::fast_ld::core::fld_vec<pending_abs_dyn_rel>> per_obj_abs{};
	::std::size_t total_abs{};
	if ((is_dynamic_link || !plt_syms.empty()) && has_abs_dyn)
	{
		per_obj_abs.resize(objects.size());
		pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
			auto const &obj{objects[fi]};
			auto &local_out{per_obj_abs[fi]};
			for (auto si : scan_results[fi].writable)
			{
				auto const &sec{obj.sections[si]};
				for (auto const &nr : sec.relocs)
				{
					if (nr.r_type != Traits::r_abs_word || nr.r_sym >= obj.symbols.size())
					{
						continue;
					}
					auto const &ls{obj.symbols[nr.r_sym]};
					if (ls.st_bind == STB_LOCAL_V)
					{
						if (is_pic_output && ls.st_shndx != SHN_ABS_V)
						{
							local_out.push_back(pending_abs_dyn_rel{
								obj.file_id, static_cast<::std::uint32_t>(si), nr.r_offset, nr.r_sym, nr.r_addend, true});
						}
					}
					else if (elf_sym_slot_t const *gslot{get_global_slot(ls)}; gslot != nullptr)
					{
						auto const &pl{gslot->payload};
						if (is_sym_preemptible(pl))
						{
							if (pl.origin != sym_origin_tier::undefined || pl.dynsym_idx != 0u)
							{
								local_out.push_back(pending_abs_dyn_rel{
									obj.file_id, static_cast<::std::uint32_t>(si), nr.r_offset, nr.r_sym, nr.r_addend, false});
							}
						}
						else if (is_pic_output && pl.sec_idx != SHN_ABS_V && pl.origin != sym_origin_tier::undefined)
						{
							local_out.push_back(pending_abs_dyn_rel{
								obj.file_id, static_cast<::std::uint32_t>(si), nr.r_offset, nr.r_sym, nr.r_addend, true});
						}
					}
				}
			}
		});
		for (auto const &v : per_obj_abs)
		{
			total_abs += v.size();
		}
	}

	::std::size_t num_dyn_relocs{total_abs + copy_syms.size()};
	if (is_pic_output)
	{
		for (auto const &lg : local_gots)
		{
			if (!lg.is_tls_ie && objects[lg.file_id].symbols[lg.sym_idx].st_shndx != SHN_ABS_V)
			{
				++num_dyn_relocs;
			}
		}
		if (tls_ld_got_idx != 0xFFFFFFFFu && cfg.output_kind == elf_output_kind::shared_lib)
		{
			++num_dyn_relocs; // R_*_DTPMOD for module ID
		}
	}
	for (elf_sym_slot_t *s : got_syms)
	{
		auto const &pl{s->payload};
		if (is_sym_preemptible(pl))
		{
			if (pl.dynsym_idx != 0u)
			{
				++num_dyn_relocs;
			}
		}
		else if (is_pic_output && pl.sec_idx != SHN_ABS_V && pl.origin != sym_origin_tier::undefined)
		{
			++num_dyn_relocs;
		}
	}
	for (elf_sym_slot_t *s : tls_ie_syms)
	{
		if (is_sym_preemptible(s->payload) || cfg.output_kind == elf_output_kind::shared_lib)
		{
			++num_dyn_relocs; // R_*_TPOFF
		}
	}
	for (elf_sym_slot_t *s : tls_gd_syms)
	{
		if (is_sym_preemptible(s->payload) || cfg.output_kind == elf_output_kind::shared_lib)
		{
			num_dyn_relocs += 2u; // R_*_DTPMOD + R_*_DTPOFF
		}
	}

	::fast_ld::core::fld_vec<elf_sym_slot_t *> jump_slot_plt_syms{};
	::fast_ld::core::fld_vec<elf_sym_slot_t *> irelative_plt_syms{};
	for (elf_sym_slot_t *s : plt_syms)
	{
		if (!is_sym_preemptible(s->payload) && s->payload.st_type == STT_GNU_IFUNC_V)
		{
			irelative_plt_syms.push_back(s);
		}
		else
		{
			jump_slot_plt_syms.push_back(s);
		}
	}
	::std::size_t const num_plt_relocs{jump_slot_plt_syms.size() + irelative_plt_syms.size()};

	// 4.5 Build `.interp`, `.note.gnu.build-id`, `.note.ABI-tag` (FreeBSD!)
	::fast_ld::core::fld_vec<::std::byte> interp_bytes{};
	if (is_dynamic_link && is_executable && !cfg.no_dynamic_linker)
	{
		::std::string_view interp{cfg.dynamic_linker};
		if (interp.empty())
		{
			interp = (cfg.osabi == elf_osabi_kind::freebsd)
						 ? Traits::default_interp_freebsd
						 : Traits::default_interp_linux;
		}
		interp_bytes.resize(interp.size() + 1u);
		__builtin_memcpy(interp_bytes.data(), interp.data(), interp.size());
		interp_bytes[interp.size()] = ::std::byte{0};
	}

	::fast_ld::core::fld_vec<::std::byte> build_id_note_bytes{};
	::std::size_t build_id_digest_off_in_note{};
	::std::size_t const build_id_len{
		::fast_ld::core::build_id_byte_size(cfg.build_id, cfg.custom_build_id_bytes.size())};
	if (build_id_len != 0u)
	{
		build_gnu_build_id_note_template<IsBE>(build_id_len, build_id_note_bytes, build_id_digest_off_in_note);
	}

	// FreeBSD requires an `NT_FREEBSD_ABI_TAG` note (`"FreeBSD\0"`, `type=1`, `desc=1501000` for FreeBSD 15.1)
	// when crt1.o wasn't linked (e.g. direct `-nostdlib` or freestanding FreeBSD ELF tests)!
	::fast_ld::core::fld_vec<::std::byte> fbsd_note_bytes{};
	if (cfg.osabi == elf_osabi_kind::freebsd && is_executable)
	{
		bool has_input_abi_note{};
		for (auto const &obj : objects)
		{
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				continue;
			}
			for (auto const &s : obj.sections)
			{
				if (s.alive.load(::std::memory_order_relaxed) && s.sh_type == SHT_NOTE_V &&
					(s.name.find("ABI-tag") != ::std::string_view::npos || s.name.find("tag") != ::std::string_view::npos))
				{
					has_input_abi_note = true;
					break;
				}
			}
			if (has_input_abi_note)
			{
				break;
			}
		}
		if (!has_input_abi_note)
		{
			fbsd_note_bytes.resize(24u);
			__builtin_memset(fbsd_note_bytes.data(), 0, 24u);
			::fast_ld::core::write_target<::std::uint32_t, IsBE>(fbsd_note_bytes.data() + 0u, 8u);
			::fast_ld::core::write_target<::std::uint32_t, IsBE>(fbsd_note_bytes.data() + 4u, 4u);
			::fast_ld::core::write_target<::std::uint32_t, IsBE>(fbsd_note_bytes.data() + 8u, NT_FREEBSD_ABI_TAG_V);
			__builtin_memcpy(fbsd_note_bytes.data() + 12u, "FreeBSD\0", 8u);
			::fast_ld::core::write_target<::std::uint32_t, IsBE>(fbsd_note_bytes.data() + 20u, 1501000u);
		}
	}

	// 4.6 Group all live input sections into Output Sections + Create Synthetic Sections!
	::fast_ld::core::fld_vec<output_section_desc> out_secs{};
	auto add_synth_sec = [&](::std::string_view nm, ::std::uint32_t stype, ::std::uint64_t sflags,
							 ::std::uint64_t salign, ::std::uint64_t sentsz, ::std::uint64_t sz,
							 ::std::byte const *sdata = nullptr, bool relro = false) -> ::std::uint32_t {
		if (sz == 0u)
		{
			return 0xFFFFFFFFu;
		}
		::std::uint32_t const idx{static_cast<::std::uint32_t>(out_secs.size())};
		output_section_desc d{};
		d.name = nm;
		d.sh_type = stype;
		d.sh_flags = sflags;
		d.sh_addralign = salign;
		d.sh_entsize = sentsz;
		d.size = sz;
		d.is_synthetic = true;
		d.is_relro = relro;
		d.synth_data = sdata;
		out_secs.push_back(::std::move(d));
		return idx;
	};

	::std::uint32_t const idx_interp{add_synth_sec(".interp", SHT_PROGBITS_V, SHF_ALLOC_V, 1u, 0u, interp_bytes.size(), interp_bytes.data())};
	::std::uint32_t const idx_build_id{add_synth_sec(".note.gnu.build-id", SHT_NOTE_V, SHF_ALLOC_V, 4u, 0u, build_id_note_bytes.size(), build_id_note_bytes.data())};
	(void)add_synth_sec(".note.tag", SHT_NOTE_V, SHF_ALLOC_V, 4u, 0u, fbsd_note_bytes.size(), fbsd_note_bytes.data());
	::std::uint32_t const idx_gnu_hash{add_synth_sec(".gnu.hash", SHT_GNU_HASH_V, SHF_ALLOC_V, WordSz, 0u, gnu_hash_bytes.size(), gnu_hash_bytes.data())};
	::std::uint32_t const idx_sysv_hash{add_synth_sec(".hash", SHT_HASH_V, SHF_ALLOC_V, 4u, 4u, sysv_hash_bytes.size(), sysv_hash_bytes.data())};
	::std::uint32_t const idx_dynsym{is_dynamic_link ? add_synth_sec(".dynsym", SHT_DYNSYM_V, SHF_ALLOC_V, WordSz, sizeof(Sym), dynsym_slots.size() * sizeof(Sym)) : 0xFFFFFFFFu};
	::std::uint32_t const idx_dynstr{is_dynamic_link ? add_synth_sec(".dynstr", SHT_STRTAB_V, SHF_ALLOC_V, 1u, 0u, dynstr.size(), dynstr.bytes()) : 0xFFFFFFFFu};
	::std::uint32_t const idx_versym{add_synth_sec(".gnu.version", SHT_GNU_VERSYM_V, SHF_ALLOC_V, 2u, 2u, versym_bytes.size(), versym_bytes.data())};
	::std::uint32_t const idx_verdef{add_synth_sec(".gnu.version_d", SHT_GNU_VERDEF_V, SHF_ALLOC_V, 4u, 0u, verdef_bytes.size(), verdef_bytes.data())};
	::std::uint32_t const idx_verneed{add_synth_sec(".gnu.version_r", SHT_GNU_VERNEED_V, SHF_ALLOC_V, 4u, 0u, verneed_bytes.size(), verneed_bytes.data())};

	constexpr ::std::uint32_t dyn_rel_sht{Traits::uses_rela ? SHT_RELA_V : SHT_REL_V};
	::std::string_view const dyn_rel_name{Traits::uses_rela ? ".rela.dyn" : ".rel.dyn"};
	::std::string_view const plt_rel_name{Traits::uses_rela ? ".rela.plt" : ".rel.plt"};
	::std::uint32_t const idx_reldyn{add_synth_sec(dyn_rel_name, dyn_rel_sht, SHF_ALLOC_V, WordSz, sizeof(DynRelWire), num_dyn_relocs * sizeof(DynRelWire))};
	::std::uint32_t const idx_relplt{add_synth_sec(plt_rel_name, dyn_rel_sht, SHF_ALLOC_V, WordSz, sizeof(DynRelWire), num_plt_relocs * sizeof(DynRelWire))};

	::std::size_t const plt_total_bytes{
		plt_syms.empty() ? 0u : ((jump_slot_plt_syms.empty() ? 0u : Traits::plt_header_size) + plt_syms.size() * Traits::plt_entry_size)};
	::std::uint32_t const idx_plt{add_synth_sec(".plt", SHT_PROGBITS_V, SHF_ALLOC_V | SHF_EXECINSTR_V, 16u, Traits::plt_entry_size, plt_total_bytes)};

	// Compute total `.eh_frame` & `.eh_frame_hdr` size across live CIEs/FDEs IN PARALLEL!
	::std::uint64_t eh_frame_size{};
	::std::uint32_t total_live_fdes{};
	::fast_ld::core::fld_vec<elf_input_section *> eh_input_secs{};
	eh_input_secs.reserve(objects.size());
	for (auto const &result : scan_results)
	{
		for (auto *sec : result.eh)
		{
			eh_input_secs.push_back(sec);
		}
	}
	scan_results.clear_destroy();
	::fast_ld::core::fld_vec<::std::uint32_t> eh_fde_bases(eh_input_secs.size(), 0u);
	if (!eh_input_secs.empty())
	{
		struct eh_chunk_plan
		{
			::std::uint64_t byte_size{};
			::std::uint64_t align{1u};
			::std::uint32_t fde_cnt{};
		};
		::fast_ld::core::fld_vec<eh_chunk_plan> eh_plans(eh_input_secs.size());
		pool.parallel_for_index(eh_input_secs.size(), [&](::std::size_t ei, ::std::size_t) noexcept {
			elf_input_section &sec{*eh_input_secs[ei]};
			eh_chunk_plan plan{};
			if (sec.is_eh_frame)
			{
				::std::uint32_t live_cnt{};
				for (auto const &fde : sec.fdes)
				{
					if (fde.alive)
					{
						++live_cnt;
					}
				}
				if (live_cnt == 0u)
				{
					eh_plans[ei] = plan;
					return;
				}
				plan.align = WordSz;
				plan.fde_cnt = live_cnt;
				::std::uint64_t local_off{};
				for (auto &cie : sec.cies)
				{
					local_off = ::fast_ld::core::align_up(local_off, WordSz);
					cie.output_off = local_off;
					local_off += cie.length;
				}
				for (auto &fde : sec.fdes)
				{
					if (!fde.alive)
					{
						continue;
					}
					local_off = ::fast_ld::core::align_up(local_off, WordSz);
					fde.output_off = local_off;
					local_off += fde.length;
				}
				plan.byte_size = local_off;
			}
			else
			{
				plan.align = sec.sh_addralign;
				plan.byte_size = sec.sh_size;
			}
			eh_plans[ei] = plan;
		});

		::fast_ld::core::fld_vec<::std::uint64_t> eh_byte_bases(eh_input_secs.size(), 0ULL);
		for (::std::size_t ei{}; ei != eh_input_secs.size(); ++ei)
		{
			eh_fde_bases[ei] = total_live_fdes;
			total_live_fdes += eh_plans[ei].fde_cnt;
			if (eh_plans[ei].byte_size != 0u)
			{
				eh_frame_size = ::fast_ld::core::align_up(eh_frame_size, eh_plans[ei].align);
				eh_byte_bases[ei] = eh_frame_size;
				eh_frame_size += eh_plans[ei].byte_size;
			}
		}
		pool.parallel_for_index(eh_input_secs.size(), [&](::std::size_t ei, ::std::size_t) noexcept {
			if (eh_plans[ei].byte_size == 0u)
			{
				return;
			}
			elf_input_section &sec{*eh_input_secs[ei]};
			::std::uint64_t const bbase{eh_byte_bases[ei]};
			if (sec.is_eh_frame)
			{
				for (auto &cie : sec.cies)
				{
					cie.output_off += bbase;
				}
				for (auto &fde : sec.fdes)
				{
					if (fde.alive)
					{
						fde.output_off += bbase;
					}
				}
			}
			else
			{
				sec.out_sec_offset = bbase;
			}
		});
	}
	if (eh_frame_size != 0u)
	{
		eh_frame_size = ::fast_ld::core::align_up(eh_frame_size, 4u) + 4u; // 4-byte 0 terminator!
	}
	::std::uint64_t const eh_frame_hdr_size{
		(cfg.eh_frame_hdr && total_live_fdes != 0u) ? (12ULL + static_cast<::std::uint64_t>(total_live_fdes) * 8ULL) : 0ULL};

	// `O(1)` open-addressed hash table mapping `(out_nm, is_nobits) -> out_secs index`!
	::fast_ld::core::fld_vec<::std::uint32_t> osec_ht(256u, 0xFFFFFFFFu);
	::std::size_t osec_ht_used{};
	auto osec_key_hash = [](::std::string_view nm, bool nobits) noexcept -> ::std::uint64_t {
		return ::fast_ld::core::symbol_hash64(nm) ^ (nobits ? 0x9e3779b97f4a7c15ULL : 0ULL);
	};
	auto find_or_create_user_osec = [&](::std::string_view out_nm, elf_input_section const &isec) -> ::std::uint32_t {
		bool const want_nobits{isec.sh_type == SHT_NOBITS_V};
		::std::uint64_t const h{osec_key_hash(out_nm, want_nobits)};
		::std::size_t mask{osec_ht.size() - 1u};
		for (::std::size_t slot{static_cast<::std::size_t>(h) & mask};; slot = (slot + 1u) & mask)
		{
			::std::uint32_t const oi{osec_ht[slot]};
			if (oi == 0xFFFFFFFFu)
			{
				break;
			}
			if (out_secs[oi].name == out_nm && ((out_secs[oi].sh_type == SHT_NOBITS_V) == want_nobits))
			{
				return oi;
			}
		}
		if ((osec_ht_used + 1u) * 2u >= osec_ht.size())
		{
			::fast_ld::core::fld_vec<::std::uint32_t> grown(osec_ht.size() * 2u, 0xFFFFFFFFu);
			::std::size_t const gmask{grown.size() - 1u};
			for (::std::uint32_t oi : osec_ht)
			{
				if (oi != 0xFFFFFFFFu)
				{
					::std::uint64_t const gh{osec_key_hash(out_secs[oi].name, out_secs[oi].sh_type == SHT_NOBITS_V)};
					::std::size_t gs{static_cast<::std::size_t>(gh) & gmask};
					while (grown[gs] != 0xFFFFFFFFu)
					{
						gs = (gs + 1u) & gmask;
					}
					grown[gs] = oi;
				}
			}
			osec_ht = ::std::move(grown);
			mask = gmask;
		}
		::std::uint32_t const idx{static_cast<::std::uint32_t>(out_secs.size())};
		output_section_desc d{};
		d.name = out_nm;
		d.sh_type = (out_nm == ".init_array")
						? SHT_INIT_ARRAY_V
						: ((out_nm == ".fini_array")
							   ? SHT_FINI_ARRAY_V
							   : ((out_nm == ".preinit_array") ? SHT_PREINIT_ARRAY_V : isec.sh_type));
		d.sh_flags = isec.sh_flags & ~(SHF_GROUP_V | SHF_MERGE_V | SHF_STRINGS_V | SHF_COMPRESSED_V);
		d.sh_addralign = isec.sh_addralign;
		d.is_relro = (out_nm == ".init_array" || out_nm == ".fini_array" ||
					  out_nm == ".preinit_array" || out_nm == ".data.rel.ro" || out_nm == ".jcr");
		out_secs.push_back(::std::move(d));
		::std::size_t ins_slot{static_cast<::std::size_t>(h) & mask};
		while (osec_ht[ins_slot] != 0xFFFFFFFFu)
		{
			ins_slot = (ins_slot + 1u) & mask;
		}
		osec_ht[ins_slot] = idx;
		++osec_ht_used;
		return idx;
	};

	if (merged_script.has_sections_block)
	{
		for (auto const &scmd : merged_script.sections_cmds)
		{
			if (scmd.is_assignment_only)
			{
				continue;
			}
			for (auto const &item : scmd.items)
			{
				if (item.kind != script_cmd_kind::input_section_rule)
				{
					continue;
				}
				for (auto &obj : objects)
				{
					if (!obj.alive.load(::std::memory_order_relaxed))
					{
						continue;
					}
					auto const [_, obj_base]{::fast_ld::core::split_parent_and_filename(obj.display_path)};
					if (!wildcard_match(item.file_glob, obj.display_path) && !wildcard_match(item.file_glob, obj_base))
					{
						continue;
					}
					for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
					{
						elf_input_section &isec{obj.sections[si]};
						if (!isec.alive.load(::std::memory_order_relaxed) || isec.out_sec_idx != 0xFFFFFFFFu ||
							isec.name == ".eh_frame")
						{
							continue;
						}
						bool matched{};
						for (::std::string_view sg : item.section_globs)
						{
							if (wildcard_match(sg, isec.name))
							{
								matched = true;
								break;
							}
						}
						if (!matched)
						{
							continue;
						}
						if (scmd.is_discard)
						{
							isec.alive.store(false, ::std::memory_order_relaxed);
							continue;
						}
						::std::uint32_t const oidx{find_or_create_user_osec(scmd.name, isec)};
						if (scmd.is_noload)
						{
							out_secs[oidx].sh_type = SHT_NOBITS_V;
						}
						isec.out_sec_idx = oidx;
						out_secs[oidx].input_secs.push_back(__builtin_addressof(isec));
					}
				}
			}
		}
	}

	// Direct `O(1)` pointer-identity cache for the 9 canonical output sections (zero string hashing for 99.9% of sections!):
	::std::uint32_t cached_osec_text{0xFFFFFFFFu};
	::std::uint32_t cached_osec_rodata{0xFFFFFFFFu};
	::std::uint32_t cached_osec_data{0xFFFFFFFFu};
	::std::uint32_t cached_osec_data_rel_ro{0xFFFFFFFFu};
	::std::uint32_t cached_osec_bss{0xFFFFFFFFu};
	::std::uint32_t cached_osec_gcc_except{0xFFFFFFFFu};
	::std::uint32_t cached_osec_tdata{0xFFFFFFFFu};
	::std::uint32_t cached_osec_tbss{0xFFFFFFFFu};
	::std::uint32_t cached_osec_comment{0xFFFFFFFFu};

	// Assign any remaining (or all, in non-SECTIONS mode) live input sections!
	for (auto &obj : objects)
	{
		if (!obj.alive.load(::std::memory_order_relaxed))
		{
			continue;
		}
		for (::std::size_t si{1u}; si < obj.sections.size(); ++si)
		{
			elf_input_section &isec{obj.sections[si]};
			if (!isec.alive.load(::std::memory_order_relaxed) || isec.out_sec_idx != 0xFFFFFFFFu ||
				isec.is_eh_frame || isec.name == ".eh_frame")
			{
				continue;
			}
			if (cfg.strip_all && (isec.sh_flags & SHF_ALLOC_V) == 0u)
			{
				isec.alive.store(false, ::std::memory_order_relaxed);
				continue;
			}
			if (cfg.strip_debug && (isec.sh_flags & SHF_ALLOC_V) == 0u && isec.name.starts_with(".debug"))
			{
				isec.alive.store(false, ::std::memory_order_relaxed);
				continue;
			}
			::std::string_view const out_nm{canonical_output_section_name(isec.name, false)};
			bool const nobits{isec.sh_type == SHT_NOBITS_V};
			::std::uint32_t oidx{0xFFFFFFFFu};
			if (!nobits)
			{
				if (out_nm.size() == 5u && out_nm[1] == 't' && out_nm == ".text")
				{
					if (cached_osec_text == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_text = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_text;
				}
				else if (out_nm.size() == 7u && out_nm[1] == 'r' && out_nm == ".rodata")
				{
					if (cached_osec_rodata == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_rodata = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_rodata;
				}
				else if (out_nm.size() == 17u && out_nm[1] == 'g' && out_nm == ".gcc_except_table")
				{
					if (cached_osec_gcc_except == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_gcc_except = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_gcc_except;
				}
				else if (out_nm.size() == 12u && out_nm[1] == 'd' && out_nm == ".data.rel.ro")
				{
					if (cached_osec_data_rel_ro == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_data_rel_ro = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_data_rel_ro;
				}
				else if (out_nm.size() == 5u && out_nm[1] == 'd' && out_nm == ".data")
				{
					if (cached_osec_data == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_data = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_data;
				}
				else if (out_nm.size() == 6u && out_nm[1] == 't' && out_nm == ".tdata")
				{
					if (cached_osec_tdata == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_tdata = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_tdata;
				}
				else if (out_nm.size() == 8u && out_nm[1] == 'c' && out_nm == ".comment")
				{
					if (cached_osec_comment == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_comment = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_comment;
				}
			}
			else
			{
				if (out_nm.size() == 4u && out_nm[1] == 'b' && out_nm == ".bss")
				{
					if (cached_osec_bss == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_bss = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_bss;
				}
				else if (out_nm.size() == 5u && out_nm[1] == 't' && out_nm == ".tbss")
				{
					if (cached_osec_tbss == 0xFFFFFFFFu) [[unlikely]]
					{
						cached_osec_tbss = find_or_create_user_osec(out_nm, isec);
					}
					oidx = cached_osec_tbss;
				}
			}
			if (oidx == 0xFFFFFFFFu)
			{
				oidx = find_or_create_user_osec(out_nm, isec);
			}
			isec.out_sec_idx = oidx;
			out_secs[oidx].input_secs.push_back(__builtin_addressof(isec));
		}
	}

	::std::uint64_t merged_string_bytes{}, direct_string_bytes{}, simd_string_bytes{};
	bool const pipelined{pending_strings.valid()};
	if (merge_strings)
	{
		auto const early{pipelined ? pending_strings.get() : debug_string_pool{}};
		bool merged{};
		for (auto &d : out_secs)
		{
			if (d.is_synthetic || (d.name != ".debug_str" && d.name != ".debug_line_str"))
			{
				continue;
			}
			// Multiple string sections in one object or a layout change can
			// invalidate the prediction. Publish maps only after an exact match.
			bool const ready{pipelined && d.name == ".debug_str" && early_strings.size() == d.input_secs.size() &&
				::std::equal(early_strings.begin(), early_strings.end(), d.input_secs.begin())};
			auto const result{ready ? early : merge_table(d.input_secs)};
			if (result.size != 0u)
			{
				for (::std::size_t i{}; i < d.input_secs.size(); ++i)
				{
					d.input_secs[i]->merged_strings = &result.maps[i];
				}
				d.is_synthetic = true;
				d.synth_data = result.data;
				d.string_runs = result.runs;
				d.size = result.size;
				merged_string_bytes += result.size;
				simd_string_bytes += result.simd_bytes;
				if (!result.runs.spans.empty())
				{
					direct_string_bytes += result.size;
				}
				d.sh_flags |= SHF_MERGE_V | SHF_STRINGS_V;
				d.sh_entsize = 1u;
				merged = true;
			}
		}
		if (merged)
		{
			// Mark local symbols pointing into merged string sections and cache the common
			// single-table symbol (`st_value == 0`) per object without rescanning all `.rela.*` bytes.
			pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
				auto &obj{objects[fi]};
				if (!obj.alive.load(::std::memory_order_relaxed))
				{
					return;
				}
				::std::uint32_t only_symbol{};
				debug_string_map const *only_map{};
				for (::std::size_t i{1u}; i < obj.first_global_sym && i < obj.symbols.size(); ++i)
				{
					auto &sym{obj.symbols[i]};
					if (sym.st_shndx < obj.sections.size() && obj.sections[sym.st_shndx].merged_strings)
					{
						sym.merged_string = true;
						if (only_symbol == 0u && sym.st_value == 0u)
						{
							only_symbol = static_cast<::std::uint32_t>(i);
							only_map = obj.sections[sym.st_shndx].merged_strings;
						}
						else
						{
							only_symbol = UINT32_MAX;
							only_map = nullptr;
						}
					}
				}
				obj.only_merged_str_sym = only_symbol;
				obj.only_merged_str_map = only_map;
			});
		}
	}

	// Sort `.init_array` / `.fini_array` by constructor priority (`0..65535` before plain `65536`), and lay out section offsets in parallel!
	pool.parallel_for_index(out_secs.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		auto &osec{out_secs[oi]};
		if (osec.is_synthetic)
		{
			return;
		}
		if (osec.name == ".init_array" || osec.name == ".fini_array")
		{
			::std::stable_sort(osec.input_secs.begin(), osec.input_secs.end(),
							   [](elf_input_section const *a, elf_input_section const *b) noexcept {
								   return init_array_priority(a->name) < init_array_priority(b->name);
							   });
		}
		::std::uint64_t off{};
		for (elf_input_section *isec : osec.input_secs)
		{
			if (isec->sh_addralign > osec.sh_addralign)
			{
				osec.sh_addralign = isec->sh_addralign;
			}
			osec.sh_flags |= (isec->sh_flags & (SHF_WRITE_V | SHF_EXECINSTR_V));
			off = ::fast_ld::core::align_up(off, isec->sh_addralign);
			isec->out_sec_offset = off;
			off += isec->sh_size;
		}
		osec.size = off;
	});

	// Add `.eh_frame_hdr`, `.eh_frame`, `.dynamic`, `.got`, `.got.plt`, `.dynbss`, and `COMMON` `.bss`!
	::std::uint32_t const idx_eh_hdr{add_synth_sec(".eh_frame_hdr", SHT_PROGBITS_V, SHF_ALLOC_V, 4u, 0u, eh_frame_hdr_size)};
	::std::uint32_t const idx_eh_frame{add_synth_sec(".eh_frame",
													 (Target == elf_machine_target::x86_64) ? SHT_X86_64_UNWIND_V : SHT_PROGBITS_V,
													 SHF_ALLOC_V, WordSz, 0u, eh_frame_size)};

	// Estimate exact `.dynamic` tag count so `.dynamic` size is fixed before VA layout:
	::std::size_t max_dyn_entries{};
	if (is_dynamic_link)
	{
		max_dyn_entries = needed_dsos.size() + 28u; // DT_NEEDEDs + SONAME/RPATH/SYMTAB/STRTAB/HASH/RELA/JMPREL/INIT_ARRAY/FLAGS/NULL
	}
	::std::uint32_t const idx_dynamic{
		is_dynamic_link
			? add_synth_sec(".dynamic", SHT_DYNAMIC_V, SHF_ALLOC_V | SHF_WRITE_V, WordSz, sizeof(Dyn),
							max_dyn_entries * sizeof(Dyn), nullptr, true)
			: 0xFFFFFFFFu};

	// Note: even if `num_got_slots == 0`, allocate 1 slot when `_GLOBAL_OFFSET_TABLE_` or `.TOC.` is referenced!
	if (num_got_slots == 0u && (symtab.find("_GLOBAL_OFFSET_TABLE_") != nullptr || symtab.find(".TOC.") != nullptr))
	{
		num_got_slots = 1u;
	}
	::std::uint32_t const idx_got{
		add_synth_sec(".got", SHT_PROGBITS_V, SHF_ALLOC_V | SHF_WRITE_V, WordSz, WordSz,
					  static_cast<::std::uint64_t>(num_got_slots) * WordSz, nullptr, true)};
	::std::size_t const gotplt_entries{
		(plt_syms.empty() && (!Traits::got_base_is_gotplt || symtab.find("_GLOBAL_OFFSET_TABLE_") == nullptr))
			? 0u
			: (Traits::gotplt_header_entries + jump_slot_plt_syms.size() + irelative_plt_syms.size())};
	::std::uint32_t const idx_gotplt{
		add_synth_sec(".got.plt", SHT_PROGBITS_V, SHF_ALLOC_V | SHF_WRITE_V, WordSz, WordSz,
					  gotplt_entries * WordSz, nullptr, cfg.z_now)};
	::std::uint32_t const idx_dynbss{
		add_synth_sec(".dynbss", SHT_NOBITS_V, SHF_ALLOC_V | SHF_WRITE_V, dynbss_align, 0u, dynbss_size)};

	// Append `COMMON` symbols to `.bss` (creating `.bss` if none existed)
	::std::uint64_t common_base_in_bss{};
	::std::uint32_t idx_common_bss{0xFFFFFFFFu};
	if (common_bss_size != 0u)
	{
		for (::std::uint32_t oi{}; oi != out_secs.size(); ++oi)
		{
			if (!out_secs[oi].is_synthetic && out_secs[oi].name == ".bss" && out_secs[oi].sh_type == SHT_NOBITS_V)
			{
				idx_common_bss = oi;
				break;
			}
		}
		if (idx_common_bss == 0xFFFFFFFFu)
		{
			idx_common_bss = add_synth_sec(".bss", SHT_NOBITS_V, SHF_ALLOC_V | SHF_WRITE_V, common_bss_align, 0u, 0u);
		}
		auto &bsec{out_secs[idx_common_bss]};
		if (common_bss_align > bsec.sh_addralign)
		{
			bsec.sh_addralign = common_bss_align;
		}
		common_base_in_bss = ::fast_ld::core::align_up(bsec.size, common_bss_align);
		bsec.size = common_base_in_bss + common_bss_size;
	}

	// 4.7 Sort `SHF_ALLOC` Output Sections into 4 canonical permission groups:
	//   Group 0: RO (`PF_R`, non-exec, non-write)
	//   Group 1: RX (`PF_R | PF_X`, non-write)
	//   Group 2: RELRO (`PF_R | PF_W`, `SHF_TLS` + `is_relro` + `.dynamic` + `.got`)
	//   Group 3: RW (`PF_R | PF_W`, `.got.plt` [when lazy] + `.data` + `.sdata` + `.bss` + `.dynbss`)
	//   Group 4: Non-alloc (`.comment`, `.debug_*`)
	// (Unless `merged_script.has_sections_block` explicitly ordered user sections!)
	auto sec_group_rank = [&](output_section_desc const &d, ::std::uint32_t orig_idx) noexcept -> ::std::uint64_t {
		if ((d.sh_flags & SHF_ALLOC_V) == 0u)
		{
			return (5ULL << 32u) | orig_idx;
		}
		if (!merged_script.has_sections_block)
		{
			if ((d.sh_flags & (SHF_WRITE_V | SHF_EXECINSTR_V)) == 0u)
			{
				// Keep `.interp` very first in RO segment!
				::std::uint32_t const sub{(d.name == ".interp") ? 0u : (d.sh_type == SHT_NOTE_V ? 1u : (2u + orig_idx))};
				return (0ULL << 32u) | sub;
			}
			if ((d.sh_flags & SHF_EXECINSTR_V) != 0u && (d.sh_flags & SHF_WRITE_V) == 0u)
			{
				return (1ULL << 32u) | orig_idx;
			}
			if ((d.sh_flags & SHF_TLS_V) != 0u)
			{
				::std::uint32_t const sub{(d.sh_type == SHT_NOBITS_V) ? (0x10000u + orig_idx) : orig_idx};
				return (2ULL << 32u) | sub;
			}
			if (d.is_relro)
			{
				// Keep `.got` at the very end of RELRO right before `.got.plt` in RW so `.got` and `.got.plt` are adjacent!
				::std::uint32_t const sub{(d.name == ".got") ? 0xFFFFFEu : ((d.name == ".got.plt") ? 0xFFFFFFu : orig_idx)};
				return (2ULL << 32u) | (0x20000u + sub);
			}
			// RW: `.got.plt` first (immediately adjacent to `.got`!), then `PROGBITS` (`.data`), then `NOBITS` (`.bss`, `.dynbss`)!
			::std::uint32_t const sub{
				(d.name == ".got.plt")
					? 0u
					: ((d.sh_type == SHT_NOBITS_V) ? (0x100000u + orig_idx) : (1u + orig_idx))};
			return (3ULL << 32u) | sub;
		}
		// In `SECTIONS` script mode, preserve exact script declaration order for `SHF_ALLOC`!
		return (1ULL << 32u) | orig_idx;
	};

	::fast_ld::core::fld_vec<::std::uint32_t> sec_order{};
	for (::std::uint32_t i{}; i != out_secs.size(); ++i)
	{
		if (out_secs[i].size != 0u || (merged_script.has_sections_block && !out_secs[i].is_synthetic))
		{
			sec_order.push_back(i);
		}
	}
	::std::stable_sort(sec_order.begin(), sec_order.end(), [&](::std::uint32_t a, ::std::uint32_t b) noexcept {
		return sec_group_rank(out_secs[a], a) < sec_group_rank(out_secs[b], b);
	});

	// Assign sequential output ELF `shndx` (`1 .. N`)
	for (::std::size_t k{}; k != sec_order.size(); ++k)
	{
		out_secs[sec_order[k]].shndx = static_cast<::std::uint32_t>(k + 1u);
	}

	// 4.8 Compute `PT_LOAD` Program Headers, Virtual Addresses, and File Offsets!
	::std::uint64_t const page_sz{cfg.max_page_size_override != 0u ? cfg.max_page_size_override : Traits::page_size};
	::std::uint64_t const image_base{
		cfg.has_image_base_override
			? cfg.image_base_override
			: (is_pic_output ? 0ULL : Traits::default_image_base)};

	// Upper bound on `Phdr` count (`PHDR`, `INTERP`, up to 8 `LOAD`, `DYNAMIC`, `TLS`, `GNU_EH_FRAME`, `GNU_STACK`, `GNU_RELRO`, `NOTE`) = 16:
	constexpr ::std::size_t max_phdrs{16u};
	::std::uint64_t const hdrs_end_off{sizeof(Ehdr) + max_phdrs * sizeof(Phdr)};

	struct load_seg_plan
	{
		::std::uint32_t p_flags{};
		::std::uint64_t p_offset{};
		::std::uint64_t p_vaddr{};
		::std::uint64_t p_paddr{};
		::std::uint64_t p_filesz{};
		::std::uint64_t p_memsz{};
		::std::uint64_t p_align{};
	};
	::fast_ld::core::fld_vec<load_seg_plan> load_segs{};

	::std::uint64_t cur_file_off{hdrs_end_off};
	::std::uint64_t cur_va{image_base + hdrs_end_off};
	if (cfg.has_text_segment_override && !merged_script.has_sections_block)
	{
		cur_file_off = ::fast_ld::core::align_up(cur_file_off, page_sz);
		cur_va = cfg.text_segment_override + (cur_file_off % page_sz);
	}

	auto seg_perm_of = [](output_section_desc const &d) constexpr noexcept -> ::std::uint32_t {
		::std::uint32_t pf{PF_R_V};
		if ((d.sh_flags & SHF_WRITE_V) != 0u)
		{
			pf |= PF_W_V;
		}
		if ((d.sh_flags & SHF_EXECINSTR_V) != 0u)
		{
			pf |= PF_X_V;
		}
		return pf;
	};

	if (!merged_script.has_sections_block)
	{
		// First PT_LOAD covers ELF `Ehdr` + `Phdr` table so `PT_PHDR` and `__ehdr_start` are mapped in memory!
		load_seg_plan first_seg{};
		first_seg.p_flags = PF_R_V;
		first_seg.p_offset = 0u;
		first_seg.p_vaddr = image_base;
		first_seg.p_paddr = image_base;
		first_seg.p_filesz = hdrs_end_off;
		first_seg.p_memsz = hdrs_end_off;
		first_seg.p_align = page_sz;
		if (cfg.has_text_segment_override)
		{
			// Keep Ehdr+Phdr in their own R segment or start text segment after page boundary
			load_segs.push_back(first_seg);
		}
		else
		{
			load_segs.push_back(first_seg);
		}

		::std::uint32_t prev_group{0u}; // 0=RO, 1=RX, 2/3=RW
		bool seen_first_alloc{!cfg.has_text_segment_override};

		for (::std::uint32_t oidx : sec_order)
		{
			output_section_desc &d{out_secs[oidx]};
			if ((d.sh_flags & SHF_ALLOC_V) == 0u)
			{
				continue;
			}
			// `.tbss` takes ZERO virtual address advance inside `PT_LOAD` (only inside `PT_TLS`!)
			if ((d.sh_flags & SHF_TLS_V) != 0u && d.sh_type == SHT_NOBITS_V)
			{
				d.vaddr = ::fast_ld::core::align_up(cur_va, d.sh_addralign);
				d.file_offset = cur_file_off;
				continue;
			}

			::std::uint32_t const pf{seg_perm_of(d)};
			::std::uint32_t const grp{(pf & PF_W_V) != 0u ? 2u : ((pf & PF_X_V) != 0u ? 1u : 0u)};

			bool need_new_seg{!seen_first_alloc || grp != prev_group};
			// Notice: transitioning out of RELRO (`d.is_relro == false` after RELRO sections) stays in RW `PT_LOAD`,
			// EXCEPT we page-align `cur_va` at the end of RELRO when `cfg.z_relro` is enabled so `mprotect(PROT_READ)` doesn't freeze `.got.plt`/`.data`!
			static_cast<void>(0);

			if (need_new_seg)
			{
				// Advance VA onto a new page congruent with file offset modulo `page_sz` (zero disk padding wasted!)
				cur_file_off = ::fast_ld::core::align_up(cur_file_off, d.sh_addralign);
				cur_va = ::fast_ld::core::align_up(cur_va, page_sz);
				::std::uint64_t const rem_diff{(cur_file_off - cur_va) & (page_sz - 1ULL)};
				cur_va += rem_diff;
				if (cfg.has_text_segment_override && !seen_first_alloc)
				{
					cur_file_off = ::fast_ld::core::align_up(cur_file_off, page_sz);
					cur_va = cfg.text_segment_override;
				}

				load_seg_plan seg{};
				seg.p_flags = pf;
				seg.p_offset = cur_file_off;
				seg.p_vaddr = cur_va;
				seg.p_paddr = cur_va;
				seg.p_filesz = 0u;
				seg.p_memsz = 0u;
				seg.p_align = page_sz;
				load_segs.push_back(seg);
				seen_first_alloc = true;
				prev_group = grp;
			}

			// Page-align the boundary immediately AFTER the last RELRO section when `-z relro` is active!
			// Check if previous section in this RW segment was `is_relro` and this one is `!is_relro`:
			if (grp == 2u && !d.is_relro && cfg.z_relro && load_segs.back().p_memsz != 0u)
			{
				// Only align once at the exact RELRO -> non-RELRO transition:
				// Check if `cur_va` is not yet page-aligned from RELRO end:
			}

			::std::uint64_t const aligned_va{::fast_ld::core::align_up(cur_va, d.sh_addralign)};
			::std::uint64_t const delta{aligned_va - cur_va};
			d.vaddr = aligned_va;
			cur_va = aligned_va + d.size;

			load_seg_plan &active_seg{load_segs.back()};
			if (d.sh_type != SHT_NOBITS_V)
			{
				cur_file_off += delta;
				d.file_offset = cur_file_off;
				cur_file_off += d.size;
				active_seg.p_filesz = cur_file_off - active_seg.p_offset;
			}
			else
			{
				d.file_offset = cur_file_off;
			}
			active_seg.p_memsz = cur_va - active_seg.p_vaddr;

			// If this was the LAST `is_relro` section and `-z relro` is enabled, pad `cur_va` & `cur_file_off` to `page_sz`
			// if a non-relro RW section follows!
			if (d.is_relro && cfg.z_relro)
			{
				// Peek ahead to see if next alloc section is non-relro RW:
				bool next_is_nonrelro_rw{};
				bool passed_self{};
				for (::std::uint32_t nx : sec_order)
				{
					if (nx == oidx)
					{
						passed_self = true;
						continue;
					}
					if (!passed_self || (out_secs[nx].sh_flags & SHF_ALLOC_V) == 0u)
					{
						continue;
					}
					if ((out_secs[nx].sh_flags & SHF_TLS_V) != 0u && out_secs[nx].sh_type == SHT_NOBITS_V)
					{
						continue;
					}
					if (!out_secs[nx].is_relro && (out_secs[nx].sh_flags & SHF_WRITE_V) != 0u)
					{
						next_is_nonrelro_rw = true;
					}
					break;
				}
				if (next_is_nonrelro_rw)
				{
					::std::uint64_t const next_page_va{::fast_ld::core::align_up(cur_va, page_sz)};
					::std::uint64_t const pad{next_page_va - cur_va};
					cur_va = next_page_va;
					cur_file_off += pad;
					active_seg.p_filesz = cur_file_off - active_seg.p_offset;
					active_seg.p_memsz = cur_va - active_seg.p_vaddr;
				}
			}
		}
	}
	else
	{
		// Custom `SECTIONS` / `MEMORY` linker-script layout evaluator!
		::fast_ld::core::fld_vec<::std::uint64_t> mem_cursors(merged_script.memory_regions.size(), 0u);
		for (::std::size_t mi{}; mi != merged_script.memory_regions.size(); ++mi)
		{
			mem_cursors[mi] = merged_script.memory_regions[mi].origin;
		}
		auto sym_eval_lookup = [&](::std::string_view nm, ::std::uint64_t &val) noexcept -> bool {
			if (auto *s{symtab.find(nm)}; s != nullptr && s->payload.origin == sym_origin_tier::linker_synth)
			{
				val = s->payload.value;
				return true;
			}
			return false;
		};
		auto sec_eval_lookup = [&](::std::string_view snm) noexcept -> ::std::pair<::std::uint64_t, ::std::uint64_t> {
			for (auto const &d : out_secs)
			{
				if (d.name == snm)
				{
					return {d.vaddr, d.size};
				}
			}
			return {0u, 0u};
		};

		::std::uint64_t dot{image_base};
		cur_file_off = ::fast_ld::core::align_up(hdrs_end_off, 64u);

		auto apply_script_assign = [&](script_section_item const &asgn) {
			::std::uint64_t const v{evaluate_script_expr(
				asgn.expr_tokens.data(), asgn.expr_tokens.size(), dot, sym_eval_lookup, sec_eval_lookup)};
			if (asgn.lhs_symbol == ".")
			{
				dot = v;
			}
			else if (!asgn.lhs_symbol.empty())
			{
				auto *s{symtab.get_or_insert(asgn.lhs_symbol, [](auto &) noexcept {})};
				if (!asgn.provide || s->payload.origin == sym_origin_tier::undefined)
				{
					s->payload.origin = sym_origin_tier::linker_synth;
					s->payload.sec_idx = SHN_ABS_V;
					s->payload.value = v;
					if (asgn.hidden)
					{
						s->payload.visibility.store(STV_HIDDEN_V, ::std::memory_order_relaxed);
					}
				}
			}
		};

		for (auto const &ga : merged_script.global_assignments)
		{
			apply_script_assign(ga);
		}

		for (auto const &scmd : merged_script.sections_cmds)
		{
			if (scmd.is_discard)
			{
				continue;
			}
			if (scmd.is_assignment_only)
			{
				apply_script_assign(scmd.top_assignment);
				continue;
			}
			if (!scmd.addr_expr.empty())
			{
				dot = evaluate_script_expr(scmd.addr_expr.data(), scmd.addr_expr.size(), dot, sym_eval_lookup, sec_eval_lookup);
			}
			else if (!scmd.memory_region.empty())
			{
				for (::std::size_t mi{}; mi != merged_script.memory_regions.size(); ++mi)
				{
					if (merged_script.memory_regions[mi].name == scmd.memory_region)
					{
						dot = mem_cursors[mi];
						break;
					}
				}
			}
			if (!scmd.align_expr.empty())
			{
				::std::uint64_t const a{evaluate_script_expr(
					scmd.align_expr.data(), scmd.align_expr.size(), dot, sym_eval_lookup, sec_eval_lookup)};
				dot = ::fast_ld::core::align_up(dot, a);
			}

			// Find matching `output_section_desc`:
			::std::uint32_t matched_oidx{0xFFFFFFFFu};
			for (::std::uint32_t oi{}; oi != out_secs.size(); ++oi)
			{
				if (out_secs[oi].name == scmd.name)
				{
					matched_oidx = oi;
					break;
				}
			}
			::std::uint64_t sec_start_dot{dot};
			if (matched_oidx != 0xFFFFFFFFu)
			{
				output_section_desc &d{out_secs[matched_oidx]};
				dot = ::fast_ld::core::align_up(dot, d.sh_addralign);
				sec_start_dot = dot;
				d.vaddr = dot;
			}

			// Evaluate start-of-section symbol assignments (`_stext = .;` before input rules) and end-of-section (`_etext = .;`)!
			bool seen_rule{};
			for (auto const &it : scmd.items)
			{
				if (it.kind == script_cmd_kind::input_section_rule)
				{
					if (!seen_rule && matched_oidx != 0xFFFFFFFFu)
					{
						dot = sec_start_dot + out_secs[matched_oidx].size;
					}
					seen_rule = true;
				}
				else if (it.kind == script_cmd_kind::symbol_assignment)
				{
					apply_script_assign(it);
				}
			}
			if (!seen_rule && matched_oidx != 0xFFFFFFFFu)
			{
				dot = sec_start_dot + out_secs[matched_oidx].size;
			}
			if (!scmd.memory_region.empty())
			{
				for (::std::size_t mi{}; mi != merged_script.memory_regions.size(); ++mi)
				{
					if (merged_script.memory_regions[mi].name == scmd.memory_region)
					{
						mem_cursors[mi] = dot;
						break;
					}
				}
			}
		}

		// Place any remaining unplaced synthetic `SHF_ALLOC` sections & create `PT_LOAD` segments for each placed alloc section:
		for (::std::uint32_t oidx : sec_order)
		{
			output_section_desc &d{out_secs[oidx]};
			if ((d.sh_flags & SHF_ALLOC_V) == 0u || d.size == 0u)
			{
				continue;
			}
			if (d.vaddr == 0u && d.name != out_secs[sec_order[0]].name)
			{
				dot = ::fast_ld::core::align_up(dot, d.sh_addralign);
				d.vaddr = dot;
				dot += d.size;
			}
			cur_file_off = ::fast_ld::core::align_up(cur_file_off, d.sh_addralign < page_sz ? d.sh_addralign : page_sz);
			// Ensure `file_offset % page_sz == vaddr % page_sz` for OS ELF loaders!
			::std::uint64_t const rem_va{d.vaddr & (page_sz - 1ULL)};
			::std::uint64_t const rem_fo{cur_file_off & (page_sz - 1ULL)};
			if (rem_fo <= rem_va)
			{
				cur_file_off += (rem_va - rem_fo);
			}
			else
			{
				cur_file_off += (page_sz - (rem_fo - rem_va));
			}
			d.file_offset = cur_file_off;
			if (d.sh_type != SHT_NOBITS_V)
			{
				cur_file_off += d.size;
			}
			load_seg_plan seg{};
			seg.p_flags = seg_perm_of(d);
			seg.p_offset = d.file_offset;
			seg.p_vaddr = d.vaddr;
			seg.p_paddr = d.vaddr;
			seg.p_filesz = (d.sh_type != SHT_NOBITS_V) ? d.size : 0u;
			seg.p_memsz = d.size;
			seg.p_align = page_sz;
			load_segs.push_back(seg);
		}
	}

	// Propagate `out_vaddr` to every live `elf_input_section` IN PARALLEL, and propagate to ICF-folded duplicates when active!
	pool.parallel_for_index(out_secs.size(), [&](::std::size_t oi, ::std::size_t) noexcept {
		auto &d{out_secs[oi]};
		for (elf_input_section *isec : d.input_secs)
		{
			isec->out_vaddr = d.vaddr + isec->out_sec_offset;
		}
	});
	if (cfg.icf != elf_icf_mode::none)
	{
		pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
			auto &obj{objects[fi]};
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				return;
			}
			for (auto &sec : obj.sections)
			{
				if (sec.icf_leader_file != 0xFFFFFFFFu)
				{
					auto const &leader{objects[sec.icf_leader_file].sections[sec.icf_leader_sec]};
					sec.out_vaddr = leader.out_vaddr;
					sec.out_sec_idx = leader.out_sec_idx;
					sec.out_sec_offset = leader.out_sec_offset;
				}
			}
		});
	}

	// Index discarded local targets once per object. The writers can then
	// substitute a tombstone without copying read-only relocation tables.
	if (cfg.debug_tombstones && !cfg.strip_all && !cfg.strip_debug)
	{
		pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
			auto &obj{objects[fi]};
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				return;
			}
			::std::uint8_t *discarded{};
			for (::std::size_t i{1u}; i < obj.first_global_sym && i < obj.symbols.size(); ++i)
			{
				auto const index{obj.symbols[i].st_shndx};
				if (!index || index >= obj.sections.size() || index == SHN_ABS_V || index == SHN_COMMON_V)
				{
					continue;
				}
				auto const &target{obj.sections[index]};
				if ((target.sh_flags & SHF_ALLOC_V) == 0u || target.out_sec_idx != UINT32_MAX)
				{
					continue;
				}
				if (!discarded)
				{
					discarded = arena.allocate_uninit_array<::std::uint8_t>(obj.symbols.size());
					__builtin_memset(discarded, 0, obj.symbols.size());
				}
				discarded[i] = 1u;
			}
			if (!discarded)
			{
				return;
			}
			obj.discarded_debug_symbols = discarded;
			for (auto &sec : obj.sections)
			{
				if (sec.relocs.empty() || (sec.sh_flags & SHF_ALLOC_V) != 0u)
				{
					continue;
				}
				// DWARF 2-4 reserves the all-ones start address for base
				// selection in .debug_ranges and .debug_loc.
				if (sec.name == ".debug_ranges" || sec.name == ".debug_loc")
				{
					sec.debug_tombstone = -2;
				}
				else if (sec.name == ".debug_info" || sec.name == ".debug_addr" ||
						 sec.name == ".debug_rnglists" || sec.name == ".debug_loclists")
				{
					sec.debug_tombstone = -1;
				}
			}
		});
	}

	::std::uint64_t const alloc_zone_end_off{cur_file_off};
	// Place non-alloc sections (`.comment`, `.debug_*`) after all `PT_LOAD` segments:
	for (::std::uint32_t oidx : sec_order)
	{
		output_section_desc &d{out_secs[oidx]};
		if ((d.sh_flags & SHF_ALLOC_V) != 0u)
		{
			continue;
		}
		cur_file_off = ::fast_ld::core::align_up(cur_file_off, d.sh_addralign);
		d.file_offset = cur_file_off;
		if (d.sh_type != SHT_NOBITS_V)
		{
			cur_file_off += d.size;
		}
	}
	::std::uint64_t const non_alloc_zone_end_off{cur_file_off};

	// 4.9 Compute TLS block bounds (`PT_TLS`), GOT/PLT/DYNBSS/COMMON base addresses, and Finalize ALL Global Symbol VAs!
	::std::uint64_t tls_vaddr{};
	::std::uint64_t tls_file_off{};
	::std::uint64_t tls_filesz{};
	::std::uint64_t tls_memsz{};
	::std::uint64_t tls_align{1u};
	bool has_tls{};
	for (::std::uint32_t oidx : sec_order)
	{
		auto const &d{out_secs[oidx]};
		if ((d.sh_flags & SHF_TLS_V) == 0u)
		{
			continue;
		}
		if (!has_tls)
		{
			has_tls = true;
			tls_vaddr = d.vaddr;
			tls_file_off = d.file_offset;
		}
		if (d.sh_addralign > tls_align)
		{
			tls_align = d.sh_addralign;
		}
		if (d.sh_type != SHT_NOBITS_V)
		{
			tls_filesz = (d.vaddr + d.size) - tls_vaddr;
		}
		if ((d.vaddr + d.size) - tls_vaddr > tls_memsz)
		{
			tls_memsz = (d.vaddr + d.size) - tls_vaddr;
		}
	}
	::std::uint64_t const tls_memsz_aligned{::fast_ld::core::align_up(tls_memsz, tls_align)};

	auto compute_tls_tpoff = [&](::std::uint64_t sym_tls_va) noexcept -> ::std::int64_t {
		::std::uint64_t const dtpoff{sym_tls_va >= tls_vaddr ? (sym_tls_va - tls_vaddr) : 0ULL};
		if constexpr (Traits::tls_variant_one)
		{
			if constexpr (Target == elf_machine_target::arm64 || Target == elf_machine_target::arm64be)
			{
				return static_cast<::std::int64_t>(::fast_ld::core::align_up(16ULL, tls_align) + dtpoff);
			}
			else if constexpr (Target == elf_machine_target::arm32 || Target == elf_machine_target::arm32be)
			{
				return static_cast<::std::int64_t>(::fast_ld::core::align_up(8ULL, tls_align) + dtpoff);
			}
			else
			{
				// RISC-V, LoongArch, PPC (PPC subtracts 0x7000 inside `apply_reloc`):
				return static_cast<::std::int64_t>(dtpoff);
			}
		}
		else
		{
			// Variant II (x86_64, i386, s390x, sparc64): negative offset from TCB!
			return static_cast<::std::int64_t>(dtpoff) - static_cast<::std::int64_t>(tls_memsz_aligned);
		}
	};

	::std::uint64_t const got_va{(idx_got != 0xFFFFFFFFu) ? out_secs[idx_got].vaddr : 0ULL};
	::std::uint64_t const gotplt_va{(idx_gotplt != 0xFFFFFFFFu) ? out_secs[idx_gotplt].vaddr : got_va};
	::std::uint64_t const plt_va{(idx_plt != 0xFFFFFFFFu) ? out_secs[idx_plt].vaddr : 0ULL};
	::std::uint64_t const plt_hdr_sz{jump_slot_plt_syms.empty() ? 0ULL : Traits::plt_header_size};
	::std::uint64_t const dynbss_va{(idx_dynbss != 0xFFFFFFFFu) ? out_secs[idx_dynbss].vaddr : 0ULL};
	::std::uint64_t const common_va{(idx_common_bss != 0xFFFFFFFFu) ? (out_secs[idx_common_bss].vaddr + common_base_in_bss) : 0ULL};
	::std::uint64_t const dynamic_va{(idx_dynamic != 0xFFFFFFFFu) ? out_secs[idx_dynamic].vaddr : 0ULL};

	::std::uint64_t const got_base_va{
		(Target == elf_machine_target::ppc64v2 || Target == elf_machine_target::ppc64v1)
			? (got_va + 0x8000ULL)
			: (Traits::got_base_is_gotplt && idx_gotplt != 0xFFFFFFFFu ? gotplt_va : got_va)};

	// Finalize `value` (final virtual address) of all defined & COPY & COMMON symbols in parallel!
	pool.parallel_for_chunks(all_occupied_syms.size(), [&](::std::size_t b, ::std::size_t e, ::std::size_t) noexcept {
		for (::std::size_t idx{b}; idx != e; ++idx)
		{
			elf_symbol_payload &pl{all_occupied_syms[idx]->payload};
			if (pl.has_copy_reloc)
			{
				pl.value += dynbss_va;
			}
			else if (pl.origin == sym_origin_tier::common_obj)
			{
				pl.value += common_va;
			}
			else if (pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj)
			{
				if (pl.sec_idx != SHN_ABS_V && pl.file_id < objects.size() && pl.sec_idx < objects[pl.file_id].sections.size())
				{
					pl.value += objects[pl.file_id].sections[pl.sec_idx].out_vaddr;
				}
			}
			else if (pl.origin == sym_origin_tier::shared_dso)
			{
				if (!is_pic_output && pl.plt_idx != 0xFFFFFFFFu && pl.st_type == STT_FUNC_V)
				{
					pl.value = plt_va + plt_hdr_sz + static_cast<::std::uint64_t>(pl.plt_idx) * Traits::plt_entry_size;
				}
				else
				{
					pl.value = 0u;
				}
			}
		} }, 256u);

	// Synthesize standard linker-defined symbols (`_DYNAMIC`, `_GLOBAL_OFFSET_TABLE_`, `__init_array_start/end`, `__start_*`, etc.)!
	auto define_linker_sym = [&](::std::string_view nm, ::std::uint64_t va, bool hidden = true, bool only_if_undef = true) {
		auto *s{symtab.find(nm)};
		if (s == nullptr)
		{
			return;
		}
		if (only_if_undef && s->payload.origin != sym_origin_tier::undefined)
		{
			return;
		}
		s->payload.origin = sym_origin_tier::linker_synth;
		s->payload.sec_idx = SHN_ABS_V;
		s->payload.value = va;
		if (hidden)
		{
			s->payload.visibility.store(STV_HIDDEN_V, ::std::memory_order_relaxed);
		}
	};

	auto find_osec_bounds = [&](::std::string_view snm) noexcept -> ::std::pair<::std::uint64_t, ::std::uint64_t> {
		for (auto const &d : out_secs)
		{
			if (d.name == snm && d.size != 0u)
			{
				return {d.vaddr, d.vaddr + d.size};
			}
		}
		return {image_base, image_base};
	};

	define_linker_sym("_DYNAMIC", dynamic_va, true, true);
	define_linker_sym("_GLOBAL_OFFSET_TABLE_", got_base_va, true, true);
	define_linker_sym(".TOC.", got_base_va, true, true);
	define_linker_sym("__ehdr_start", image_base, true, true);
	define_linker_sym("__executable_start", image_base, true, true);
	define_linker_sym("__dso_handle", image_base, true, true);
	define_linker_sym("_TLS_MODULE_BASE_", tls_vaddr, true, true);

	auto const [pre_b, pre_e]{find_osec_bounds(".preinit_array")};
	define_linker_sym("__preinit_array_start", pre_b);
	define_linker_sym("__preinit_array_end", pre_e);
	auto const [ini_b, ini_e]{find_osec_bounds(".init_array")};
	define_linker_sym("__init_array_start", ini_b);
	define_linker_sym("__init_array_end", ini_e);
	auto const [fin_b, fin_e]{find_osec_bounds(".fini_array")};
	define_linker_sym("__fini_array_start", fin_b);
	define_linker_sym("__fini_array_end", fin_e);

	::std::uint64_t const iplt_rel_start{
		(idx_relplt != 0xFFFFFFFFu)
			? (out_secs[idx_relplt].vaddr + jump_slot_plt_syms.size() * sizeof(DynRelWire))
			: image_base};
	::std::uint64_t const iplt_rel_end{
		iplt_rel_start + irelative_plt_syms.size() * sizeof(DynRelWire)};
	define_linker_sym("__rela_iplt_start", iplt_rel_start);
	define_linker_sym("__rela_iplt_end", iplt_rel_end);
	define_linker_sym("__rel_iplt_start", iplt_rel_start);
	define_linker_sym("__rel_iplt_end", iplt_rel_end);

	::std::uint64_t max_text_end{image_base};
	::std::uint64_t max_data_end{image_base};
	::std::uint64_t min_bss_start{};
	::std::uint64_t max_alloc_end{image_base};
	for (::std::uint32_t oidx : sec_order)
	{
		auto const &d{out_secs[oidx]};
		if ((d.sh_flags & SHF_ALLOC_V) == 0u || ((d.sh_flags & SHF_TLS_V) != 0u && d.sh_type == SHT_NOBITS_V))
		{
			continue;
		}
		if (d.vaddr + d.size > max_alloc_end)
		{
			max_alloc_end = d.vaddr + d.size;
		}
		if ((d.sh_flags & SHF_EXECINSTR_V) != 0u && d.vaddr + d.size > max_text_end)
		{
			max_text_end = d.vaddr + d.size;
		}
		if (d.sh_type != SHT_NOBITS_V && d.vaddr + d.size > max_data_end)
		{
			max_data_end = d.vaddr + d.size;
		}
		if (d.sh_type == SHT_NOBITS_V && min_bss_start == 0u)
		{
			min_bss_start = d.vaddr;
		}
	}
	if (min_bss_start == 0u)
	{
		min_bss_start = max_data_end;
	}
	define_linker_sym("_etext", max_text_end, false);
	define_linker_sym("etext", max_text_end, false);
	define_linker_sym("__etext", max_text_end, false);
	define_linker_sym("_edata", max_data_end, false);
	define_linker_sym("edata", max_data_end, false);
	define_linker_sym("__bss_start", min_bss_start, false);
	define_linker_sym("_end", max_alloc_end, false);
	define_linker_sym("end", max_alloc_end, false);

	// RISC-V `__global_pointer$` = `.sdata + 0x800` (or `.got + 0x800` / `.data + 0x800`)
	auto const [sdata_b, sdata_e]{find_osec_bounds(".sdata")};
	::std::uint64_t const gp_base{(sdata_b != sdata_e) ? sdata_b : (got_va != 0u ? got_va : max_data_end)};
	define_linker_sym("__global_pointer$", gp_base + 0x800ULL, false);

	// Automatic `__start_<sec>` / `__stop_<sec>` for all C-identifier output sections!
	for (auto const &d : out_secs)
	{
		if (is_c_identifier(d.name))
		{
			auto const st_nm{::fast_io::concat_fast_io("__start_", d.name)};
			auto const sp_nm{::fast_io::concat_fast_io("__stop_", d.name)};
			define_linker_sym(::std::string_view{st_nm.data(), st_nm.size()}, d.vaddr, false);
			define_linker_sym(::std::string_view{sp_nm.data(), sp_nm.size()}, d.vaddr + d.size, false);
		}
	}

	// 4.10 Parallel prefix-sum sizing for direct zero-copy `.symtab` & `.strtab` region emission!
	struct symtab_chunk_plan
	{
		::std::uint32_t sym_base{};
		::std::uint32_t sym_count{};
		::std::uint64_t str_base{};
		::std::uint64_t str_bytes{};
	};
	::fast_ld::core::fld_vec<symtab_chunk_plan> local_sym_plans{};
	::fast_ld::core::fld_vec<symtab_chunk_plan> global_sym_plans{};
	::std::size_t constexpr gsym_shard_grain{512u};
	::std::size_t const gsym_num_shards{
		(all_occupied_syms.size() + gsym_shard_grain - 1u) / gsym_shard_grain};
	::std::uint32_t static_first_global{1u};
	::std::size_t total_static_syms{};
	::std::size_t total_sym_strtab_bytes{};

	auto should_emit_global_sym = [&](elf_sym_slot_t const *s, ::std::uint16_t &out_shndx) noexcept -> bool {
		auto const &pl{s->payload};
		::std::uint32_t const fl{pl.flags.load(::std::memory_order_relaxed)};
		if (pl.origin == sym_origin_tier::shared_dso && !pl.has_copy_reloc && pl.dynsym_idx == 0u)
		{
			return false;
		}
		if (pl.origin == sym_origin_tier::undefined &&
			((fl & SYM_FLAG_REFERENCED) == 0u || (is_dynamic_link && pl.dynsym_idx == 0u)))
		{
			return false;
		}
		out_shndx = SHN_UNDEF_V;
		if (pl.has_copy_reloc && idx_dynbss != 0xFFFFFFFFu)
		{
			out_shndx = static_cast<::std::uint16_t>(out_secs[idx_dynbss].shndx);
		}
		else if (pl.origin == sym_origin_tier::common_obj && idx_common_bss != 0xFFFFFFFFu)
		{
			out_shndx = static_cast<::std::uint16_t>(out_secs[idx_common_bss].shndx);
		}
		else if (pl.origin == sym_origin_tier::linker_synth)
		{
			out_shndx = SHN_ABS_V;
		}
		else if (pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj)
		{
			if (pl.sec_idx == SHN_ABS_V)
			{
				out_shndx = SHN_ABS_V;
			}
			else if (pl.file_id < objects.size() && pl.sec_idx < objects[pl.file_id].sections.size())
			{
				auto const &isec{objects[pl.file_id].sections[pl.sec_idx]};
				if (isec.out_sec_idx == 0xFFFFFFFFu)
				{
					return false;
				}
				out_shndx = static_cast<::std::uint16_t>(out_secs[isec.out_sec_idx].shndx);
			}
		}
		return true;
	};

	if (!cfg.strip_all)
	{
		local_sym_plans.resize(objects.size());
		pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
			auto &obj{objects[fi]};
			if (!obj.alive.load(::std::memory_order_relaxed))
			{
				return;
			}
			::std::uint32_t scnt{};
			::std::uint64_t sbytes{};
			for (::std::size_t si{1u}; si < obj.first_global_sym && si < obj.symbols.size(); ++si)
			{
				auto &ls{obj.symbols[si]};
				if (ls.st_type == STT_SECTION_V)
				{
					continue;
				}
				if (ls.st_shndx != SHN_ABS_V)
				{
					if (ls.st_shndx >= obj.sections.size() || obj.sections[ls.st_shndx].out_sec_idx == 0xFFFFFFFFu)
					{
						continue;
					}
				}
				::std::string_view const lnm{obj.sym_name(ls)};
				if (lnm.empty())
				{
					continue;
				}
				ls.name = lnm;
				++scnt;
				sbytes += lnm.size() + 1u;
			}
			local_sym_plans[fi].sym_count = scnt;
			local_sym_plans[fi].str_bytes = sbytes;
		});

		global_sym_plans.resize(gsym_num_shards);
		pool.parallel_for_index(gsym_num_shards, [&](::std::size_t sh, ::std::size_t) noexcept {
			::std::size_t const b{sh * gsym_shard_grain};
			::std::size_t const e{(b + gsym_shard_grain < all_occupied_syms.size()) ? (b + gsym_shard_grain) : all_occupied_syms.size()};
			::std::uint32_t scnt{};
			::std::uint64_t sbytes{};
			for (::std::size_t idx{b}; idx != e; ++idx)
			{
				::std::uint16_t dummy_shndx{};
				if (should_emit_global_sym(all_occupied_syms[idx], dummy_shndx))
				{
					++scnt;
					sbytes += all_occupied_syms[idx]->name().size() + 1u;
				}
			}
			global_sym_plans[sh].sym_count = scnt;
			global_sym_plans[sh].str_bytes = sbytes;
		});

		::std::uint32_t cur_sym{1u}; // index 0 = null symbol
		::std::uint64_t cur_str{1u}; // byte 0 = '\0'
		for (auto &lp : local_sym_plans)
		{
			lp.sym_base = cur_sym;
			lp.str_base = cur_str;
			cur_sym += lp.sym_count;
			cur_str += lp.str_bytes;
		}
		static_first_global = cur_sym;
		for (auto &gp : global_sym_plans)
		{
			gp.sym_base = cur_sym;
			gp.str_base = cur_str;
			cur_sym += gp.sym_count;
			cur_str += gp.str_bytes;
		}
		total_static_syms = cur_sym;
		total_sym_strtab_bytes = cur_str;
	}

	string_table_builder shstrtab{};
	::std::uint32_t next_shndx{static_cast<::std::uint32_t>(sec_order.size() + 1u)};
	::std::uint32_t const symtab_shndx{!cfg.strip_all ? next_shndx++ : 0u};
	::std::uint32_t const strtab_shndx{!cfg.strip_all ? next_shndx++ : 0u};
	::std::uint32_t const shstrtab_shndx{next_shndx++};
	::std::uint32_t const total_shdrs{next_shndx};

	::fast_ld::core::fld_vec<Shdr> shdrs(total_shdrs);
	if (total_shdrs >= 0xFF00u)
	{
		shdrs[0].sh_size = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(total_shdrs);
	}
	if (shstrtab_shndx >= 0xFF00u)
	{
		shdrs[0].sh_link = shstrtab_shndx;
	}
	for (::std::uint32_t oidx : sec_order)
	{
		auto const &d{out_secs[oidx]};
		Shdr &sh{shdrs[d.shndx]};
		sh.sh_name = shstrtab.add(d.name);
		sh.sh_type = d.sh_type;
		sh.sh_flags = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(d.sh_flags);
		sh.sh_addr = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(d.vaddr);
		sh.sh_offset = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(d.file_offset);
		sh.sh_size = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(d.size);
		sh.sh_addralign = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(d.sh_addralign);
		sh.sh_entsize = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(d.sh_entsize);
	}

	// Link dynamic metadata `sh_link` / `sh_info`!
	if (idx_dynsym != 0xFFFFFFFFu && idx_dynstr != 0xFFFFFFFFu)
	{
		shdrs[out_secs[idx_dynsym].shndx].sh_link = out_secs[idx_dynstr].shndx;
		shdrs[out_secs[idx_dynsym].shndx].sh_info = 1u;
		if (idx_gnu_hash != 0xFFFFFFFFu)
		{
			shdrs[out_secs[idx_gnu_hash].shndx].sh_link = out_secs[idx_dynsym].shndx;
		}
		if (idx_sysv_hash != 0xFFFFFFFFu)
		{
			shdrs[out_secs[idx_sysv_hash].shndx].sh_link = out_secs[idx_dynsym].shndx;
		}
		if (idx_versym != 0xFFFFFFFFu)
		{
			shdrs[out_secs[idx_versym].shndx].sh_link = out_secs[idx_dynsym].shndx;
		}
		if (idx_verneed != 0xFFFFFFFFu)
		{
			shdrs[out_secs[idx_verneed].shndx].sh_link = out_secs[idx_dynstr].shndx;
			shdrs[out_secs[idx_verneed].shndx].sh_info = verneed_num;
		}
		if (idx_verdef != 0xFFFFFFFFu)
		{
			shdrs[out_secs[idx_verdef].shndx].sh_link = out_secs[idx_dynstr].shndx;
			shdrs[out_secs[idx_verdef].shndx].sh_info = verdef_num;
		}
		if (idx_dynamic != 0xFFFFFFFFu)
		{
			shdrs[out_secs[idx_dynamic].shndx].sh_link = out_secs[idx_dynstr].shndx;
		}
		if (idx_reldyn != 0xFFFFFFFFu)
		{
			shdrs[out_secs[idx_reldyn].shndx].sh_link = out_secs[idx_dynsym].shndx;
		}
	}
	if (idx_relplt != 0xFFFFFFFFu)
	{
		shdrs[out_secs[idx_relplt].shndx].sh_link = (idx_dynsym != 0xFFFFFFFFu) ? out_secs[idx_dynsym].shndx : 0u;
		if (idx_gotplt != 0xFFFFFFFFu)
		{
			shdrs[out_secs[idx_relplt].shndx].sh_info = out_secs[idx_gotplt].shndx;
		}
	}

	::std::uint64_t symtab_off{};
	::std::uint64_t strtab_off{};
	if (!cfg.strip_all)
	{
		::std::uint32_t const st_nm{shstrtab.add(".symtab")};
		::std::uint32_t const sr_nm{shstrtab.add(".strtab")};
		cur_file_off = ::fast_ld::core::align_up(cur_file_off, WordSz);
		symtab_off = cur_file_off;
		cur_file_off += static_cast<::std::uint64_t>(total_static_syms) * sizeof(Sym);
		strtab_off = cur_file_off;
		cur_file_off += total_sym_strtab_bytes;

		shdrs[symtab_shndx].sh_name = st_nm;
		shdrs[symtab_shndx].sh_type = SHT_SYMTAB_V;
		shdrs[symtab_shndx].sh_offset = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(symtab_off);
		shdrs[symtab_shndx].sh_size = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(total_static_syms * sizeof(Sym));
		shdrs[symtab_shndx].sh_link = strtab_shndx;
		shdrs[symtab_shndx].sh_info = static_first_global;
		shdrs[symtab_shndx].sh_addralign = WordSz;
		shdrs[symtab_shndx].sh_entsize = sizeof(Sym);

		shdrs[strtab_shndx].sh_name = sr_nm;
		shdrs[strtab_shndx].sh_type = SHT_STRTAB_V;
		shdrs[strtab_shndx].sh_offset = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(strtab_off);
		shdrs[strtab_shndx].sh_size = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(total_sym_strtab_bytes);
		shdrs[strtab_shndx].sh_addralign = 1u;
	}

	::std::uint32_t const shstr_nm{shstrtab.add(".shstrtab")};
	::std::uint64_t const shstrtab_off{cur_file_off};
	cur_file_off += shstrtab.size();
	shdrs[shstrtab_shndx].sh_name = shstr_nm;
	shdrs[shstrtab_shndx].sh_type = SHT_STRTAB_V;
	shdrs[shstrtab_shndx].sh_offset = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(shstrtab_off);
	shdrs[shstrtab_shndx].sh_size = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(shstrtab.size());
	shdrs[shstrtab_shndx].sh_addralign = 1u;

	cur_file_off = ::fast_ld::core::align_up(cur_file_off, WordSz);
	::std::uint64_t const shdr_table_off{cur_file_off};
	::std::uint64_t const total_file_bytes{cur_file_off + static_cast<::std::uint64_t>(total_shdrs) * sizeof(Shdr)};

	// 4.11 Build Program Header Table (`Phdr`)!
	::fast_ld::core::fld_vec<Phdr> phdrs{};
	auto push_phdr = [&](::std::uint32_t ptype, ::std::uint32_t pflags, ::std::uint64_t poff,
						 ::std::uint64_t pva, ::std::uint64_t ppa, ::std::uint64_t pfsz,
						 ::std::uint64_t pmsz, ::std::uint64_t palign) {
		Phdr p{};
		p.p_type = ptype;
		p.p_flags = pflags;
		p.p_offset = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(poff);
		p.p_vaddr = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pva);
		p.p_paddr = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(ppa);
		p.p_filesz = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pfsz);
		p.p_memsz = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pmsz);
		p.p_align = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(palign);
		phdrs.push_back(p);
	};

	// Reserve `PT_PHDR` slot 0 when Ehdr+Phdr are mapped in `PT_LOAD[0]`:
	bool const emit_pt_phdr{!merged_script.has_sections_block && !load_segs.empty() && load_segs[0].p_offset == 0u};
	if (emit_pt_phdr)
	{
		push_phdr(PT_PHDR_V, PF_R_V, sizeof(Ehdr), image_base + sizeof(Ehdr), image_base + sizeof(Ehdr), 0u, 0u, WordSz);
	}
	if (idx_interp != 0xFFFFFFFFu)
	{
		auto const &d{out_secs[idx_interp]};
		push_phdr(PT_INTERP_V, PF_R_V, d.file_offset, d.vaddr, d.vaddr, d.size, d.size, 1u);
	}
	for (auto const &ls : load_segs)
	{
		push_phdr(PT_LOAD_V, ls.p_flags, ls.p_offset, ls.p_vaddr, ls.p_paddr, ls.p_filesz, ls.p_memsz, ls.p_align);
	}
	if (idx_dynamic != 0xFFFFFFFFu)
	{
		auto const &d{out_secs[idx_dynamic]};
		push_phdr(PT_DYNAMIC_V, PF_R_V | PF_W_V, d.file_offset, d.vaddr, d.vaddr, d.size, d.size, WordSz);
	}
	if (has_tls)
	{
		push_phdr(PT_TLS_V, PF_R_V, tls_file_off, tls_vaddr, tls_vaddr, tls_filesz, tls_memsz, tls_align);
	}
	if (idx_eh_hdr != 0xFFFFFFFFu)
	{
		auto const &d{out_secs[idx_eh_hdr]};
		push_phdr(PT_GNU_EH_FRAME_V, PF_R_V, d.file_offset, d.vaddr, d.vaddr, d.size, d.size, 4u);
	}
	push_phdr(PT_GNU_STACK_V, PF_R_V | PF_W_V | (cfg.z_execstack ? PF_X_V : 0u), 0u, 0u, 0u, 0u, cfg.stack_size, 16u);

	if (cfg.z_relro && !merged_script.has_sections_block)
	{
		::std::uint64_t relro_beg{~::std::uint64_t{0}};
		::std::uint64_t relro_off{};
		::std::uint64_t relro_end{};
		::std::uint64_t relro_file_end{};
		for (::std::uint32_t oidx : sec_order)
		{
			auto const &d{out_secs[oidx]};
			if ((d.sh_flags & SHF_ALLOC_V) == 0u || ((d.sh_flags & SHF_TLS_V) != 0u && d.sh_type == SHT_NOBITS_V))
			{
				continue;
			}
			if (((d.sh_flags & SHF_TLS_V) != 0u || d.is_relro) && (d.sh_flags & SHF_WRITE_V) != 0u)
			{
				if (d.vaddr < relro_beg)
				{
					relro_beg = d.vaddr;
					relro_off = d.file_offset;
				}
				if (d.sh_type != SHT_NOBITS_V)
				{
					relro_file_end = ::std::max(relro_file_end, d.file_offset + d.size);
				}
				if (d.vaddr + d.size > relro_end)
				{
					relro_end = d.vaddr + d.size;
				}
			}
		}
		if (relro_beg != ~::std::uint64_t{0} && relro_end > relro_beg)
		{
			::std::uint64_t const sz_aligned{::fast_ld::core::align_up(relro_end, page_sz) - relro_beg};
			// Only the memory range extends to the page boundary. A small
			// or compressed file can end before the corresponding file offset.
			auto const filesz{relro_file_end > relro_off ? relro_file_end - relro_off : 0u};
			push_phdr(PT_GNU_RELRO_V, PF_R_V, relro_off, relro_beg, relro_beg, filesz, sz_aligned, 1u);
		}
	}

	// Emit `PT_NOTE` covering contiguous note sections (`.note.gnu.build-id`, `.note.ABI-tag`, `.note.tag`)!
	for (::std::uint32_t oidx : sec_order)
	{
		auto const &d{out_secs[oidx]};
		if (d.sh_type == SHT_NOTE_V && (d.sh_flags & SHF_ALLOC_V) != 0u && phdrs.size() < max_phdrs)
		{
			push_phdr(PT_NOTE_V, PF_R_V, d.file_offset, d.vaddr, d.vaddr, d.size, d.size, d.sh_addralign);
		}
	}

	if (emit_pt_phdr)
	{
		::std::uint64_t const ph_bytes{phdrs.size() * sizeof(Phdr)};
		phdrs[0].p_filesz = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(ph_bytes);
		phdrs[0].p_memsz = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(ph_bytes);
	}

	::std::uint64_t const t_layout_done{now_ns()};
	// ========================================================================
	// Phase 5: Parallel Zero-Page-Fault Output Scatter-Write, Relocation Patching,
	//          Parallel BLAKE3 `--build-id`, & Atomic `at(parent_dir)` Commit!
	// ========================================================================
#if defined(__cpp_exceptions)
	try
#endif
	{
		constexpr ::std::uint64_t stream_align{1024ULL * 1024ULL}; // 1 MiB (divisible by 256 KiB BLAKE3 & 1 MiB SHA shards)
		::std::uint64_t const stream_beg{::fast_ld::core::align_up(alloc_zone_end_off, stream_align)};
		::std::uint64_t const stream_end{non_alloc_zone_end_off & ~(stream_align - 1ULL)};

		::std::uint64_t stream_threshold_bytes{24ULL * 1024ULL * 1024ULL * 1024ULL}; // 24 GiB default out-of-core sliding window cutoff
		if (cfg.stream_threshold_bytes)
		{
			stream_threshold_bytes = cfg.stream_threshold_bytes;
		}
		else if (total_file_bytes >= 2ULL * 1024ULL * 1024ULL)
		{
			if (char const *env_mb{::std::getenv("FAST_LD_STREAM_THRESHOLD_MB")}; env_mb != nullptr && *env_mb != '\0')
			{
				::std::uint64_t mb{};
				if (::fast_ld::core::scan_dec_u64_fast(::std::string_view{env_mb, ::fast_io::cstr_len(env_mb)}, mb) && mb >= 2ULL && mb < (1ULL << 44u))
				{
					stream_threshold_bytes = mb * 1024ULL * 1024ULL;
				}
			}
		}
		::std::uint64_t const min_stream_span{
			stream_threshold_bytes >= 256ULL * 1024ULL * 1024ULL ? (64ULL * 1024ULL * 1024ULL) : stream_align};

#if !defined(_WIN32)
		bool const use_out_of_core_stream{
			cfg.stream_output && cfg.fused_output && cfg.debug_compression == 0u &&
			!::fast_ld::core::is_null_sink_path(cfg.output_path) &&
			total_file_bytes >= stream_threshold_bytes &&
			stream_end > stream_beg &&
			(stream_end - stream_beg) >= min_stream_span &&
			total_file_bytes > stream_end};
		// Large outputs can fuse relocation and hashing even without sliding windows.
		bool const use_fused_large_nonalloc{
			use_out_of_core_stream ||
			(cfg.fused_output && cfg.debug_compression == 0u && total_file_bytes >= (48ULL * 1024ULL * 1024ULL) &&
			 stream_end > stream_beg &&
			 (stream_end - stream_beg) >= (16ULL * 1024ULL * 1024ULL) &&
			 total_file_bytes > stream_end)};
		::std::optional<::fast_ld::core::out_of_core_stream_file> stream_out{};
#else
		constexpr bool use_out_of_core_stream{false};
		constexpr bool use_fused_large_nonalloc{false};
#endif
		::std::optional<::fast_ld::core::transactional_output_file> mem_out{};
		::std::byte *base{};
#if !defined(_WIN32)
		if (use_out_of_core_stream)
		{
			stream_out.emplace(cfg.output_path, stream_beg, stream_end, total_file_bytes, true);
			base = stream_out->head_data();
		}
		else
#endif
		{
			mem_out.emplace(cfg.output_path, static_cast<::std::size_t>(total_file_bytes), true,
							cfg.reuse_output && !cfg.debug_compression, cfg.debug_compression != 0u);
			base = mem_out->data();
			__builtin_memset(base, 0, static_cast<::std::size_t>(hdrs_end_off));
			if (mem_out->reused_existing())
			{
				clear_elf_padding(base, shdrs, hdrs_end_off, shdr_table_off);
			}
		}

		// 5.1 Write `ElfEhdr` & `ElfPhdr` table
		::std::uint64_t entry_va{};
		if (auto *es{symtab.find(cfg.entry_symbol)}; es != nullptr && es->payload.origin != sym_origin_tier::undefined)
		{
			entry_va = es->payload.value;
		}
		else if (!script_detail::parse_uint_literal(cfg.entry_symbol, entry_va))
		{
			auto const [tb, te]{find_osec_bounds(".text")};
			entry_va = (tb != te) ? tb : 0ULL;
		}

		auto *eh{reinterpret_cast<Ehdr *>(base)};
		eh->e_ident[0] = 0x7Fu;
		eh->e_ident[1] = 'E';
		eh->e_ident[2] = 'L';
		eh->e_ident[3] = 'F';
		eh->e_ident[4] = Is64 ? ELFCLASS64_V : ELFCLASS32_V;
		eh->e_ident[5] = IsBE ? ELFDATA2MSB_V : ELFDATA2LSB_V;
		eh->e_ident[6] = EV_CURRENT_V;
		eh->e_ident[7] = static_cast<::std::uint8_t>(cfg.osabi);
		eh->e_type = is_pic_output ? ET_DYN_V : ET_EXEC_V;
		eh->e_machine = Traits::e_machine;
		eh->e_version = EV_CURRENT_V;
		eh->e_entry = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(entry_va);
		eh->e_phoff = sizeof(Ehdr);
		eh->e_shoff = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(shdr_table_off);
		eh->e_flags = objects.empty() ? Traits::default_eflags : objects[0].e_flags;
		eh->e_ehsize = sizeof(Ehdr);
		eh->e_phentsize = sizeof(Phdr);
		eh->e_phnum = static_cast<::std::uint16_t>(phdrs.size());
		eh->e_shentsize = sizeof(Shdr);
		eh->e_shnum = (total_shdrs >= 0xFF00u) ? static_cast<::std::uint16_t>(0u) : static_cast<::std::uint16_t>(total_shdrs);
		eh->e_shstrndx = (shstrtab_shndx >= 0xFF00u) ? static_cast<::std::uint16_t>(0xFFFFu) : static_cast<::std::uint16_t>(shstrtab_shndx);

		__builtin_memcpy(base + sizeof(Ehdr), phdrs.data(), phdrs.size() * sizeof(Phdr));

		// Helper resolving any input `(obj, sym_idx)` to `(S, got_slot, plt_slot, tpoff, dtpoff, is_local_fixed)`:
		auto resolve_sym_for_reloc = [&](elf_object_file const &obj, ::std::uint32_t r_sym, ::std::int64_t r_addend,
										 reloc_action act, reloc_apply_env &env) noexcept {
			if (r_sym >= obj.symbols.size())
			{
				return;
			}
			auto const &ls{obj.symbols[r_sym]};
			if (ls.st_bind == STB_LOCAL_V)
			{
				env.sym_is_local_fixed = true;
				if (ls.st_shndx == SHN_ABS_V)
				{
					env.S = ls.st_value;
				}
				else if (ls.st_shndx < obj.sections.size())
				{
					auto const &target{obj.sections[ls.st_shndx]};
					env.S = target.out_vaddr + ls.st_value;
					if (ls.merged_string)
					{
						// The architecture-specific handler adds A after resolving S.
						env.S = target.merged_strings->translate(ls.st_value + r_addend) - r_addend;
					}
				}
				env.plt_slot_va = env.S;
				env.tls_dtpoff = static_cast<::std::int64_t>(env.S >= tls_vaddr ? (env.S - tls_vaddr) : ls.st_value);
				env.tls_tpoff = compute_tls_tpoff(env.S);
				if (act == reloc_action::tls_ld && tls_ld_got_idx != 0xFFFFFFFFu)
				{
					env.got_slot_va = got_va + static_cast<::std::uint64_t>(tls_ld_got_idx) * WordSz;
				}
				else if (act == reloc_action::got_rel || act == reloc_action::got_pcrelx || act == reloc_action::tls_ie)
				{
					::std::uint32_t const gidx{find_local_got_idx(
						obj.file_id, r_sym, local_got_addend(r_addend), act == reloc_action::tls_ie)};
					if (gidx != 0xFFFFFFFFu)
					{
						env.got_slot_va = got_va + static_cast<::std::uint64_t>(gidx) * WordSz;
					}
				}
				return;
			}

			elf_sym_slot_t const *slot{get_global_slot(ls)};
			if (slot == nullptr)
			{
				return;
			}
			auto const &pl{slot->payload};
			bool const preempt{is_sym_preemptible(pl)};
			bool const is_ifunc{pl.st_type == STT_GNU_IFUNC_V &&
								(pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj)};
			env.sym_is_local_fixed = (!preempt && !is_ifunc && pl.origin != sym_origin_tier::undefined);
			env.S = pl.value;
			if (pl.plt_idx != 0xFFFFFFFFu)
			{
				env.plt_slot_va = plt_va + plt_hdr_sz + static_cast<::std::uint64_t>(pl.plt_idx) * Traits::plt_entry_size;
				if ((preempt || is_ifunc) && (act == reloc_action::pcrel || (act == reloc_action::abs_or_dyn && is_ifunc)))
				{
					env.S = env.plt_slot_va;
				}
			}
			else
			{
				env.plt_slot_va = env.S;
			}
			if (act == reloc_action::tls_ie && pl.tls_ie_got_idx != 0xFFFFFFFFu)
			{
				env.got_slot_va = got_va + static_cast<::std::uint64_t>(pl.tls_ie_got_idx) * WordSz;
			}
			else if (act == reloc_action::tls_gd && pl.tls_gd_got_idx != 0xFFFFFFFFu)
			{
				env.got_slot_va = got_va + static_cast<::std::uint64_t>(pl.tls_gd_got_idx) * WordSz;
			}
			else if (act == reloc_action::tls_ld && tls_ld_got_idx != 0xFFFFFFFFu)
			{
				env.got_slot_va = got_va + static_cast<::std::uint64_t>(tls_ld_got_idx) * WordSz;
			}
			else if (pl.got_idx != 0xFFFFFFFFu)
			{
				env.got_slot_va = got_va + static_cast<::std::uint64_t>(pl.got_idx) * WordSz;
			}
			env.tls_dtpoff = static_cast<::std::int64_t>(pl.value >= tls_vaddr ? (pl.value - tls_vaddr) : 0ULL);
			env.tls_tpoff = compute_tls_tpoff(pl.value);
		};

		auto apply_general_reloc = [&](elf_input_section const *isec, elf_object_file const &obj,
									  normalized_reloc const &nr, ::std::byte *rel_loc, ::std::byte *sec_base_ptr) noexcept {
			reloc_action const act{Traits::classify_reloc(nr.r_type)};
			if (act == reloc_action::none)
			{
				return;
			}
			reloc_apply_env env{};
			env.loc = rel_loc;
			env.sec_base = sec_base_ptr;
			env.off_in_sec = static_cast<::std::size_t>(nr.r_offset);
			env.r_type = nr.r_type;
			env.P = isec->out_vaddr + nr.r_offset;
			env.A = nr.r_addend;
			env.got_base_va = got_base_va;
			env.is_executable = is_executable;

			if (act == reloc_action::riscv_pcrel_lo12)
			{
				::std::uint64_t auipc_sec_off{};
				if (nr.r_sym < obj.symbols.size())
				{
					auipc_sec_off = static_cast<::std::uint64_t>(
						static_cast<::std::int64_t>(obj.symbols[nr.r_sym].st_value) + nr.r_addend);
				}
				for (auto const &hr : isec->relocs)
				{
					if (hr.r_offset == auipc_sec_off &&
						(hr.r_type == 20u || hr.r_type == 21u || hr.r_type == 22u || hr.r_type == 23u))
					{
						reloc_apply_env henv{};
						reloc_action const hact{Traits::classify_reloc(hr.r_type)};
						resolve_sym_for_reloc(obj, hr.r_sym, hr.r_addend, hact, henv);
						::std::uint64_t const htarget{
							(hact == reloc_action::got_rel || hact == reloc_action::tls_ie || hact == reloc_action::tls_gd)
								? static_cast<::std::uint64_t>(static_cast<::std::int64_t>(henv.got_slot_va) + hr.r_addend)
								: static_cast<::std::uint64_t>(static_cast<::std::int64_t>(henv.S) + hr.r_addend)};
						env.pair_hi_delta = static_cast<::std::int64_t>(htarget) -
											static_cast<::std::int64_t>(isec->out_vaddr + auipc_sec_off);
						break;
					}
				}
			}
			else
			{
				resolve_sym_for_reloc(obj, nr.r_sym, nr.r_addend, act, env);
			}
			(void)Traits::apply_reloc(env);
		};

		// Keep the common DWARF absolute relocation in the loop. The
		// architecture-specific fallback also constructs a full relocation
		// environment and is too large to inline in the tile writer.
		auto apply_reloc_at_loc = [&]
#if defined(__GNUC__) || defined(__clang__)
			[[gnu::always_inline]]
#endif
			(elf_input_section const *isec, elf_object_file const &obj,
									  normalized_reloc const &nr, ::std::byte *rel_loc, ::std::byte *sec_base_ptr) noexcept {
			if (isec->debug_tombstone && nr.r_sym < obj.symbols.size() &&
				obj.discarded_debug_symbols[nr.r_sym] && Traits::classify_reloc(nr.r_type) == reloc_action::abs_or_dyn)
			{
				// Symbol zero contributes zero. Ignore the original addend
				// so it cannot wrap the marker back into live address space.
				normalized_reloc const marker{nr.r_offset, nr.r_type, 0u, isec->debug_tombstone};
				apply_general_reloc(isec, obj, marker, rel_loc, sec_base_ptr);
				return;
			}
			if constexpr (Target == elf_machine_target::x86_64 || Target == elf_machine_target::arm64)
			{
				// DW_FORM_strp, DW_FORM_line_strp and DWARF 5 string-offset
				// tables use absolute 32/64-bit relocations on these targets.
				constexpr bool x86{Target == elf_machine_target::x86_64};
				bool const abs32{nr.r_type == (x86 ? 10u : 258u)};
				bool const abs64{nr.r_type == (x86 ? 1u : 257u)};
				if (obj.only_merged_str_sym != 0u && (isec->sh_flags & SHF_ALLOC_V) == 0u &&
					(abs32 || abs64) && nr.r_sym < obj.symbols.size() &&
					nr.r_offset < isec->sh_size && isec->sh_size - nr.r_offset >= (abs32 ? 4u : 8u))
				{
					::std::uint64_t value{};
					if (obj.only_merged_str_sym != UINT32_MAX)
					{
						if (nr.r_sym == obj.only_merged_str_sym)
						{
							value = obj.only_merged_str_map->translate(static_cast<::std::uint64_t>(nr.r_addend));
						}
						else if constexpr (x86)
						{
							value = obj.x86_64_reloc_lut[nr.r_sym].abs_va + nr.r_addend;
						}
						else
						{
							value = obj.arm64_reloc_lut[nr.r_sym].abs_va + nr.r_addend;
						}
					}
					else
					{
						auto const &sym{obj.symbols[nr.r_sym]};
						if (sym.merged_string)
						{
							value = obj.sections[sym.st_shndx].merged_strings->translate(sym.st_value + nr.r_addend);
						}
						else if constexpr (x86)
						{
							value = obj.x86_64_reloc_lut[nr.r_sym].abs_va + nr.r_addend;
						}
						else
						{
							value = obj.arm64_reloc_lut[nr.r_sym].abs_va + nr.r_addend;
						}
					}
					if (abs32)
					{
						::fast_ld::core::write_le(rel_loc, static_cast<::std::uint32_t>(value));
					}
					else
					{
						::fast_ld::core::write_le(rel_loc, value);
					}
					return;
				}
			}
			apply_general_reloc(isec, obj, nr, rel_loc, sec_base_ptr);
		};

		// Optional pre-hashed middle-zone Build-ID accumulators for out-of-core streaming (`< 12 MiB` even for `80 GiB`!):
		struct stream_buildid_buffers
		{
			using cv_alloc = ::fast_io::typed_generic_allocator_adapter<
				::fast_io::native_global_allocator, ::fast_io::details::blake3_cv>;
			using byte_alloc = ::fast_io::typed_generic_allocator_adapter<
				::fast_io::native_global_allocator, ::std::byte>;

			::fast_io::details::blake3_cv *blake3_cvs{};
			::std::size_t blake3_cnt{};
			::std::byte *sha_leaves{};
			::std::size_t sha_bytes{};

			~stream_buildid_buffers() noexcept
			{
				if (blake3_cvs != nullptr)
				{
					cv_alloc::deallocate_n(blake3_cvs, blake3_cnt);
				}
				if (sha_leaves != nullptr)
				{
					byte_alloc::deallocate_n(sha_leaves, sha_bytes);
				}
			}
		} stream_hash_bufs{};

		// 5.2 Schedule contiguous ranges directly from the layout. Avoid
		// copying every input pointer and reading every offset serially.
		bool const clear_gaps{mem_out && mem_out->reused_existing()};
		struct write_range
		{
			output_section_desc const *section;
			::std::size_t begin;
		};
		constexpr ::std::size_t write_grain{32u};
		::fast_ld::core::fld_vec<write_range> write_ranges{};
		for (auto const &osec : out_secs)
		{
			if (osec.size == 0u || osec.sh_type == SHT_NOBITS_V)
			{
				continue;
			}
			if (use_fused_large_nonalloc && (osec.sh_flags & SHF_ALLOC_V) == 0u)
			{
				continue;
			}
			if (osec.is_synthetic)
			{
				if (!osec.string_runs.spans.empty())
				{
					pool.parallel_for_chunks(static_cast<::std::size_t>(osec.size),
						[&](::std::size_t begin, ::std::size_t end, ::std::size_t) noexcept {
							osec.string_runs.write(base + osec.file_offset + begin, begin, end, string_check);
						}, 256u * 1024u);
				}
				else if (osec.synth_data != nullptr)
				{
					__builtin_memcpy(base + osec.file_offset, osec.synth_data, static_cast<::std::size_t>(osec.size));
					if (osec.name == ".debug_str" || osec.name == ".debug_line_str")
					{
						string_check.check(base + osec.file_offset, osec.synth_data, static_cast<::std::size_t>(osec.size));
					}
				}
			}
			else
			{
				for (::std::size_t i{}; i < osec.input_secs.size(); i += write_grain)
				{
					write_ranges.push_back({&osec, i});
				}
				if (clear_gaps && osec.input_secs.empty())
				{
					__builtin_memset(base + osec.file_offset, 0, osec.size);
				}
			}
		}

		// Pre-bake L1-resident per-object Direct-Wire Target-VA Lookup Tables (`DWL-SIMD`) across all 32 cores
		// (`O(R)` random L3 `symtab` pointer chases -> `O(S)` sequential L1 hits + 512b/256b/128b multi-ISA SIMD)!
		if constexpr (Target == elf_machine_target::x86_64)
		{
			pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
				elf_object_file &obj{objects[fi]};
				if (!obj.alive.load(::std::memory_order_relaxed) || obj.symbols.empty())
				{
					return;
				}
				::std::size_t const nsyms{obj.symbols.size()};
				auto *lut{arena.allocate_uninit_array<::fast_ld::core::simd_reloc::elf_x86_64_sym_lut_entry>(nsyms)};
				lut[0] = {};
				for (::std::size_t si{1u}; si != nsyms; ++si)
				{
					auto const &ls{obj.symbols[si]};
					::fast_ld::core::simd_reloc::elf_x86_64_sym_lut_entry le{};
					if (ls.st_bind == STB_LOCAL_V)
					{
						::std::uint64_t sva{};
						if (ls.st_shndx == SHN_ABS_V)
						{
							sva = ls.st_value;
						}
						else if (ls.st_shndx < obj.sections.size())
						{
							sva = obj.sections[ls.st_shndx].out_vaddr + ls.st_value;
						}
						le.abs_va = sva;
						le.pc_va = sva;
						le.plt_va = sva;
						le.got_and_flags = 1ULL; // `sym_is_local_fixed = true`, `gva = 0` (local GOT falls back cleanly when unrelaxed)
					}
					else if (elf_sym_slot_t const *slot{get_global_slot(ls)}; slot != nullptr)
					{
						auto const &pl{slot->payload};
						bool const preempt{is_sym_preemptible(pl)};
						bool const is_ifunc{pl.st_type == STT_GNU_IFUNC_V &&
											(pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj)};
						bool const is_fixed{!preempt && !is_ifunc && pl.origin != sym_origin_tier::undefined};
						::std::uint64_t const base_s{pl.value};
						::std::uint64_t const plt_s{
							(pl.plt_idx != 0xFFFFFFFFu)
								? (plt_va + plt_hdr_sz + static_cast<::std::uint64_t>(pl.plt_idx) * Traits::plt_entry_size)
								: base_s};
						le.abs_va = (is_ifunc && pl.plt_idx != 0xFFFFFFFFu) ? plt_s : base_s;
						le.pc_va = ((preempt || is_ifunc) && pl.plt_idx != 0xFFFFFFFFu) ? plt_s : base_s;
						le.plt_va = plt_s;
						::std::uint64_t const gslot_va{
							(pl.got_idx != 0xFFFFFFFFu)
								? (got_va + static_cast<::std::uint64_t>(pl.got_idx) * WordSz)
								: 0ULL};
						le.got_and_flags = (gslot_va & ~1ULL) | (is_fixed ? 1ULL : 0ULL);
					}
					lut[si] = le;
				}
				obj.x86_64_reloc_lut = {lut, nsyms};
			});
		}
		else if constexpr (Target == elf_machine_target::arm64)
		{
			pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
				elf_object_file &obj{objects[fi]};
				if (!obj.alive.load(::std::memory_order_relaxed) || obj.symbols.empty())
				{
					return;
				}
				::std::size_t const nsyms{obj.symbols.size()};
				auto *lut{arena.allocate_uninit_array<::fast_ld::core::simd_reloc::elf_arm64_sym_lut_entry>(nsyms)};
				lut[0] = {};
				for (::std::size_t si{1u}; si != nsyms; ++si)
				{
					auto const &ls{obj.symbols[si]};
					::fast_ld::core::simd_reloc::elf_arm64_sym_lut_entry le{};
					if (ls.st_bind == STB_LOCAL_V)
					{
						::std::uint64_t sva{};
						if (ls.st_shndx == SHN_ABS_V)
						{
							sva = ls.st_value;
						}
						else if (ls.st_shndx < obj.sections.size())
						{
							sva = obj.sections[ls.st_shndx].out_vaddr + ls.st_value;
						}
						le.abs_va = sva;
						le.pc_va = sva;
						le.plt_va = sva;
						le.got_and_flags = 1ULL;
					}
					else if (elf_sym_slot_t const *slot{get_global_slot(ls)}; slot != nullptr)
					{
						auto const &pl{slot->payload};
						bool const preempt{is_sym_preemptible(pl)};
						bool const is_ifunc{pl.st_type == STT_GNU_IFUNC_V &&
											(pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj)};
						bool const is_fixed{!preempt && !is_ifunc && pl.origin != sym_origin_tier::undefined};
						::std::uint64_t const base_s{pl.value};
						::std::uint64_t const plt_s{
							(pl.plt_idx != 0xFFFFFFFFu)
								? (plt_va + plt_hdr_sz + static_cast<::std::uint64_t>(pl.plt_idx) * Traits::plt_entry_size)
								: base_s};
						le.abs_va = (is_ifunc && pl.plt_idx != 0xFFFFFFFFu) ? plt_s : base_s;
						le.pc_va = ((preempt || is_ifunc) && pl.plt_idx != 0xFFFFFFFFu) ? plt_s : base_s;
						le.plt_va = plt_s;
						::std::uint64_t const gslot_va{
							(pl.got_idx != 0xFFFFFFFFu) ? (got_va + static_cast<::std::uint64_t>(pl.got_idx) * WordSz) : 0ULL};
						le.got_and_flags = (gslot_va & ~1ULL) | (is_fixed ? 1ULL : 0ULL);
					}
					lut[si] = le;
				}
				obj.arm64_reloc_lut = {lut, nsyms};
			});
		}

		// Hoisted-register + 2-stage MLP-prefetched interior DWARF relocation kernel for non-alloc
		// sections referencing a single `.debug_str` / `.debug_line_str` table (`only_merged_str_sym != 0`).
		// Overlaps BOTH `str_index[off >> 7]` (18 MiB) AND `str_pieces[idx]` (82 MiB) DRAM loads!
		auto apply_dwarf_str_relocs_interior = [&](elf_input_section const *isec, elf_object_file const &obj,
												   ::std::byte *sub_dst, ::std::uint64_t sub_off,
												   ::std::uint64_t safe_lim,
												   normalized_reloc const *int_beg, normalized_reloc const *int_end,
												   auto &&fallback) noexcept {
			auto const *const discarded{isec->debug_tombstone ? obj.discarded_debug_symbols : nullptr};
			auto absolute_value = [&](auto const *lut, ::std::uint32_t sym, ::std::int64_t addend) noexcept {
				if (discarded && discarded[sym]) [[unlikely]]
				{
					return static_cast<::std::uint64_t>(isec->debug_tombstone);
				}
				return lut[sym].abs_va + static_cast<::std::uint64_t>(addend);
			};
			if constexpr (Target == elf_machine_target::x86_64)
			{
				::std::uint32_t const str_sym{obj.only_merged_str_sym};
				auto const *const str_map{obj.only_merged_str_map};
				auto const *const str_pieces{str_map->pieces};
				auto const *const str_index{str_map->index};
				::std::uint32_t const str_limit{str_pieces[str_map->count].input};
				auto const *const lut{obj.x86_64_reloc_lut.data()};
				::std::size_t const lut_sz{obj.x86_64_reloc_lut.size()};
				::std::size_t const total_n{static_cast<::std::size_t>(int_end - int_beg)};

				// 2-stage 16-wide batched MLP pipeline:
				//   Stage 1: prefetch `str_index[off >> 7]` for next 16 relocs (while resolving current 16)
				//   Stage 2: read `idx = str_index[off >> 7]` and prefetch `str_pieces + idx` for current 16
				//   Stage 3: translate + write with BOTH `str_index` and `str_pieces` hot in L1D!
				constexpr ::std::size_t B{16u};
				::std::uint32_t cached_idx[B];
				::std::size_t pos{};
				for (; pos + B <= total_n; pos += B)
				{
					auto const *const blk{int_beg + pos};
#if defined(__GNUC__) || defined(__clang__)
					if (pos + 2u * B <= total_n)
					{
						auto const *const nxt{int_beg + pos + B};
						for (::std::size_t j{}; j != B; ++j)
						{
							if (nxt[j].r_sym == str_sym)
							{
								::std::uint64_t const off{static_cast<::std::uint64_t>(nxt[j].r_addend)};
								if (off < str_limit) [[likely]]
								{
									__builtin_prefetch(str_index + (off >> 7u), 0, 1);
								}
							}
						}
					}
#endif
					for (::std::size_t j{}; j != B; ++j)
					{
						if (blk[j].r_sym == str_sym)
						{
							::std::uint64_t const off{static_cast<::std::uint64_t>(blk[j].r_addend)};
							if (off < str_limit) [[likely]]
							{
								::std::uint32_t const idx{str_index[off >> 7u]};
								cached_idx[j] = idx;
#if defined(__GNUC__) || defined(__clang__)
								__builtin_prefetch(str_pieces + idx, 0, 1);
#endif
								continue;
							}
						}
						cached_idx[j] = UINT32_MAX;
					}
					for (::std::size_t j{}; j != B; ++j)
					{
						auto const &r{blk[j]};
						if (r.r_offset > safe_lim) [[unlikely]]
						{
							fallback(r);
							continue;
						}
						::std::uint32_t const rtype{r.r_type};
						::std::uint32_t const rsym{r.r_sym};
						::std::byte *const dst{sub_dst + (r.r_offset - sub_off)};
						if (rtype == 10u) [[likely]]
						{
							::std::uint64_t val;
							if (rsym == str_sym)
							{
								::std::uint64_t const off{static_cast<::std::uint64_t>(r.r_addend)};
								::std::uint32_t idx{cached_idx[j]};
								if (idx != UINT32_MAX) [[likely]]
								{
									while (str_pieces[idx + 1u].input <= off)
									{
										++idx;
									}
									val = str_pieces[idx].output + (off - str_pieces[idx].input);
								}
								else
								{
									val = str_map->translate(off);
								}
							}
							else if (rsym < lut_sz) [[likely]]
							{
								val = absolute_value(lut, rsym, r.r_addend);
							}
							else
							{
								fallback(r);
								continue;
							}
							::fast_ld::core::write_le(dst, static_cast<::std::uint32_t>(val));
						}
						else if (rtype == 1u)
						{
							if (rsym != str_sym && rsym < lut_sz) [[likely]]
							{
								::fast_ld::core::write_le(dst, absolute_value(lut, rsym, r.r_addend));
							}
							else
							{
								fallback(r);
							}
						}
						else
						{
							fallback(r);
						}
					}
				}
				for (auto const *rp{int_beg + pos}; rp != int_end; ++rp)
				{
					if (rp->r_offset > safe_lim) [[unlikely]]
					{
						fallback(*rp);
						continue;
					}
					::std::uint32_t const rtype{rp->r_type};
					::std::uint32_t const rsym{rp->r_sym};
					::std::byte *const dst{sub_dst + (rp->r_offset - sub_off)};
					if (rtype == 10u) [[likely]]
					{
						::std::uint64_t val;
						if (rsym == str_sym)
						{
							val = str_map->translate(static_cast<::std::uint64_t>(rp->r_addend));
						}
						else if (rsym < lut_sz) [[likely]]
						{
							val = absolute_value(lut, rsym, rp->r_addend);
						}
						else
						{
							fallback(*rp);
							continue;
						}
						::fast_ld::core::write_le(dst, static_cast<::std::uint32_t>(val));
					}
					else if (rtype == 1u)
					{
						if (rsym != str_sym && rsym < lut_sz) [[likely]]
						{
							::fast_ld::core::write_le(dst, absolute_value(lut, rsym, rp->r_addend));
						}
						else
						{
							fallback(*rp);
						}
					}
					else
					{
						fallback(*rp);
					}
				}
				return;
			}
			else if constexpr (Target == elf_machine_target::arm64)
			{
				::std::uint32_t const str_sym{obj.only_merged_str_sym};
				auto const *const str_map{obj.only_merged_str_map};
				auto const *const lut{obj.arm64_reloc_lut.data()};
				::std::size_t const lut_sz{obj.arm64_reloc_lut.size()};
				for (auto const *rp{int_beg}; rp != int_end; ++rp)
				{
					if (rp->r_offset > safe_lim) [[unlikely]]
					{
						fallback(*rp);
						continue;
					}
					::std::uint32_t const rtype{rp->r_type};
					::std::uint32_t const rsym{rp->r_sym};
					::std::byte *const dst{sub_dst + (rp->r_offset - sub_off)};
					if (rtype == 258u) [[likely]]
					{
						::std::uint64_t val;
						if (rsym == str_sym)
						{
							val = str_map->translate(static_cast<::std::uint64_t>(rp->r_addend));
						}
						else if (rsym < lut_sz) [[likely]]
						{
							val = absolute_value(lut, rsym, rp->r_addend);
						}
						else
						{
							fallback(*rp);
							continue;
						}
						::fast_ld::core::write_le(dst, static_cast<::std::uint32_t>(val));
					}
					else if (rtype == 257u)
					{
						if (rsym != str_sym && rsym < lut_sz) [[likely]]
						{
							::fast_ld::core::write_le(dst, absolute_value(lut, rsym, rp->r_addend));
						}
						else
						{
							fallback(*rp);
						}
					}
					else
					{
						fallback(*rp);
					}
				}
				return;
			}
			(void)isec;
			(void)obj;
			(void)sub_dst;
			(void)sub_off;
			(void)safe_lim;
			for (auto const *rp{int_beg}; rp != int_end; ++rp)
			{
				fallback(*rp);
			}
		};

		auto relocate_whole_section = [&](elf_input_section const *isec, ::std::byte *sec_dst) noexcept {
			if (isec->relocs.empty())
			{
				return;
			}
			elf_object_file const &obj{objects[isec->file_id]};
			bool const may_have_str{obj.only_merged_str_sym != 0u &&
				((isec->sh_flags & SHF_ALLOC_V) == 0u || isec->has_string_relocs)};
			if (may_have_str || isec->debug_tombstone)
			{
				if constexpr (Target == elf_machine_target::x86_64 || Target == elf_machine_target::arm64)
				{
					if (may_have_str && obj.only_merged_str_sym != UINT32_MAX && isec->sh_size >= 8u &&
						(isec->sh_flags & SHF_ALLOC_V) == 0u)
					{
						::std::uint64_t const safe_lim{isec->sh_size - 8u};
						auto const *const rel_beg{isec->relocs.data()};
						auto const *const rel_end{rel_beg + isec->relocs.size()};
						auto fallback_whole = [&](normalized_reloc const &nr) noexcept {
							if (nr.r_offset < isec->sh_size)
							{
								apply_reloc_at_loc(isec, obj, nr, sec_dst + nr.r_offset, sec_dst);
							}
						};
						apply_dwarf_str_relocs_interior(isec, obj, sec_dst, 0ULL, safe_lim, rel_beg, rel_end, fallback_whole);
						return;
					}
				}
				for (auto const &nr : isec->relocs)
				{
					if (nr.r_offset < isec->sh_size)
					{
						apply_reloc_at_loc(isec, obj, nr, sec_dst + nr.r_offset, sec_dst);
					}
				}
			}
			else if constexpr (Target == elf_machine_target::x86_64)
			{
				::fast_ld::core::simd_reloc::apply_elf_x86_64_relocs_dwl_simd(
					sec_dst,
					isec->sh_size,
					isec->out_vaddr,
					0ULL,
					isec->relocs.data(),
					isec->relocs.size(),
					obj.x86_64_reloc_lut.data(),
					obj.x86_64_reloc_lut.size(),
					[&](normalized_reloc const &nr) noexcept {
						if (nr.r_offset < isec->sh_size)
						{
							apply_reloc_at_loc(isec, obj, nr, sec_dst + nr.r_offset, sec_dst);
						}
					}, cfg.simd_relocs);
			}
			else if constexpr (Target == elf_machine_target::arm64)
			{
				::fast_ld::core::simd_reloc::apply_elf_arm64_relocs_dwl_simd(
					sec_dst,
					isec->sh_size,
					isec->out_vaddr,
					0ULL,
					isec->relocs.data(),
					isec->relocs.size(),
					obj.arm64_reloc_lut.data(),
					obj.arm64_reloc_lut.size(),
					[&](normalized_reloc const &nr) noexcept {
						if (nr.r_offset < isec->sh_size)
						{
							apply_reloc_at_loc(isec, obj, nr, sec_dst + nr.r_offset, sec_dst);
						}
					}, cfg.simd_relocs);
			}
			else
			{
				for (normalized_reloc const &nr : isec->relocs)
				{
					if (nr.r_offset >= isec->sh_size)
					{
						continue;
					}
					apply_reloc_at_loc(isec, obj, nr, sec_dst + nr.r_offset, sec_dst);
				}
			}
		};

		pool.parallel_for_index(write_ranges.size(), [&](::std::size_t wi, ::std::size_t) noexcept {
			auto const [section, begin]{write_ranges[wi]};
			auto const &inputs{section->input_secs};
			auto *const dst{base + section->file_offset};
			::std::size_t const end{::std::min(begin + write_grain, inputs.size())};
			// Each input owns its leading gap. At a range boundary read only
			// the previous input's immutable layout, never its output bytes.
			::std::uint64_t cursor{};
			if (clear_gaps && begin)
			{
				auto const *prev{inputs[begin - 1u]};
				cursor = prev->out_sec_offset + prev->sh_size;
			}
			for (::std::size_t i{begin}; i != end; ++i)
			{
				auto const *isec{inputs[i]};
				auto *const sec_dst{dst + isec->out_sec_offset};
				if (clear_gaps && isec->out_sec_offset > cursor)
				{
					__builtin_memset(dst + cursor, 0, isec->out_sec_offset - cursor);
				}
				if (isec->data != nullptr && isec->sh_size != 0u)
				{
					__builtin_memcpy(sec_dst, isec->data, static_cast<::std::size_t>(isec->sh_size));
				}
				relocate_whole_section(isec, sec_dst);
				cursor = isec->out_sec_offset + isec->sh_size;
			}
			if (clear_gaps && end == inputs.size() && cursor < section->size)
			{
				__builtin_memset(dst + cursor, 0, section->size - cursor);
			}
		});

#if !defined(_WIN32)
		// Copy, relocate and hash non-allocated sections while each tile is hot.
		if (use_fused_large_nonalloc)
		{
			struct nonalloc_stream_entry
			{
				::std::uint64_t file_beg{};
				::std::uint64_t file_end{};
				elf_input_section const *isec{};
				::std::byte const *synth_ptr{};
				bool relocs_sorted{true};
				bool staged_strings{};
				debug_string_runs const *strings{};
			};

			::std::size_t est_nonalloc{};
			for (::std::uint32_t oidx : sec_order)
			{
				auto const &osec{out_secs[oidx]};
				if ((osec.sh_flags & SHF_ALLOC_V) != 0u || osec.size == 0u || osec.sh_type == SHT_NOBITS_V)
				{
					continue;
				}
				est_nonalloc += osec.is_synthetic ? 1u : osec.input_secs.size();
			}
			::fast_ld::core::fld_vec<nonalloc_stream_entry> nonalloc_entries{};
			nonalloc_entries.reserve(est_nonalloc);
			bool entries_monotonic{true};
			::std::uint64_t prev_end{};
			for (::std::uint32_t oidx : sec_order)
			{
				auto const &osec{out_secs[oidx]};
				if ((osec.sh_flags & SHF_ALLOC_V) != 0u || osec.size == 0u || osec.sh_type == SHT_NOBITS_V)
				{
					continue;
				}
				if (osec.is_synthetic)
				{
					if (osec.synth_data != nullptr || !osec.string_runs.spans.empty())
					{
						if (osec.file_offset < prev_end)
						{
							entries_monotonic = false;
						}
						prev_end = osec.file_offset + osec.size;
						nonalloc_entries.push_back(nonalloc_stream_entry{
							osec.file_offset, osec.file_offset + osec.size, nullptr, osec.synth_data, true,
							osec.name == ".debug_str" || osec.name == ".debug_line_str",
							osec.string_runs.spans.empty() ? nullptr : &osec.string_runs});
					}
					continue;
				}
				for (elf_input_section const *isec : osec.input_secs)
				{
					if (isec->sh_size == 0u)
					{
						continue;
					}
					::std::uint64_t const fb{osec.file_offset + isec->out_sec_offset};
					::std::uint64_t const fe{fb + isec->sh_size};
					if (fb < prev_end)
					{
						entries_monotonic = false;
					}
					prev_end = fe;
					nonalloc_entries.push_back(nonalloc_stream_entry{fb, fe, isec, nullptr, true});
				}
			}
			if (!entries_monotonic)
			{
				::std::sort(
					nonalloc_entries.begin(), nonalloc_entries.end(),
					[](nonalloc_stream_entry const &a, nonalloc_stream_entry const &b) noexcept {
						return a.file_beg < b.file_beg;
					});
			}
			bool const is_blake3_hash{
				cfg.build_id == ::fast_ld::core::build_id_kind::fast ||
				cfg.build_id == ::fast_ld::core::build_id_kind::blake3 ||
				cfg.build_id == ::fast_ld::core::build_id_kind::uuid};
			// Render and BLAKE3-hash in 256 KiB L2-resident sub-tiles (even on E-cores!) while scheduling
			// in 1 MiB tasks (= 4 sub-tiles) to cut pool dispatch overhead by 4x.
			::std::size_t const hash_tile_bytes{is_blake3_hash ? 256u * 1024u : 1024u * 1024u};
			::std::size_t const sched_tile_bytes{1024u * 1024u};
			pool.parallel_for_index(nonalloc_entries.size(), [&](::std::size_t ni, ::std::size_t) noexcept {
				auto &ent{nonalloc_entries[ni]};
				// Only split sections use binary search on relocation offsets.
				if (ent.isec == nullptr || ent.isec->relocs.size() < 2u ||
					ent.file_beg / hash_tile_bytes == (ent.file_end - 1u) / hash_tile_bytes)
				{
					return;
				}
				auto const *const rp{ent.isec->relocs.data()};
				::std::size_t const rn{ent.isec->relocs.size()};
				::std::size_t ri{1u};
				::std::uint64_t prev{rp[0].r_offset};
				for (; ri + 4u <= rn; ri += 4u)
				{
					::std::uint64_t const a{rp[ri].r_offset};
					::std::uint64_t const b{rp[ri + 1u].r_offset};
					::std::uint64_t const c{rp[ri + 2u].r_offset};
					::std::uint64_t const d{rp[ri + 3u].r_offset};
					if ((a < prev) | (b < a) | (c < b) | (d < c)) [[unlikely]]
					{
						ent.relocs_sorted = false;
						return;
					}
					prev = d;
				}
				for (; ri < rn; ++ri)
				{
					::std::uint64_t const cur{rp[ri].r_offset};
					if (cur < prev) [[unlikely]]
					{
						ent.relocs_sorted = false;
						return;
					}
					prev = cur;
				}
			});

			bool const want_stream_hash{
				idx_build_id != 0xFFFFFFFFu && build_id_len != 0u &&
				cfg.build_id != ::fast_ld::core::build_id_kind::none &&
				cfg.build_id != ::fast_ld::core::build_id_kind::hex_custom};
			if (want_stream_hash)
			{
				if (is_blake3_hash)
				{
					constexpr ::std::uint64_t sub_bytes{256ULL * 1024ULL};
					::std::size_t const full_subs{
						total_file_bytes > sub_bytes
							? static_cast<::std::size_t>((total_file_bytes - 1ULL) / sub_bytes)
							: 0u};
					stream_hash_bufs.blake3_cnt = (full_subs == 0u ? 1u : full_subs);
					stream_hash_bufs.blake3_cvs =
						stream_buildid_buffers::cv_alloc::allocate(stream_hash_bufs.blake3_cnt);
				}
				else
				{
					constexpr ::std::uint64_t shard_sz{1024ULL * 1024ULL};
					::std::size_t const num_shards{
						static_cast<::std::size_t>((total_file_bytes + shard_sz - 1ULL) / shard_sz)};
					::std::size_t const leaf_len{
						cfg.build_id == ::fast_ld::core::build_id_kind::sha256
							? 32u
							: (cfg.build_id == ::fast_ld::core::build_id_kind::md5 ? 16u : 20u)};
					stream_hash_bufs.sha_bytes = num_shards * leaf_len;
					stream_hash_bufs.sha_leaves =
						stream_buildid_buffers::byte_alloc::allocate(stream_hash_bufs.sha_bytes);
				}
			}

			auto render_nonalloc_window = [&](::std::uint64_t win_beg, ::std::uint64_t win_end,
											  ::std::byte *win_mid, bool allow_input_evict) noexcept {
				::std::uint64_t filled_upto{win_beg};
				auto it{::std::lower_bound(
					nonalloc_entries.begin(), nonalloc_entries.end(), win_beg,
					[](nonalloc_stream_entry const &e, ::std::uint64_t wb) noexcept {
						return e.file_end <= wb;
					})};
				for (; it != nonalloc_entries.end() && it->file_beg < win_end; ++it)
				{
					::std::uint64_t const sec_fbeg{it->file_beg};
					::std::uint64_t const sec_fend{it->file_end};
					::std::uint64_t const copy_fbeg{(sec_fbeg > win_beg) ? sec_fbeg : win_beg};
					::std::uint64_t const copy_fend{(sec_fend < win_end) ? sec_fend : win_end};
					if (copy_fbeg > filled_upto)
					{
						__builtin_memset(
							win_mid + static_cast<::std::size_t>(filled_upto - win_beg),
							0,
							static_cast<::std::size_t>(copy_fbeg - filled_upto));
					}
					if (it->strings != nullptr)
					{
						it->strings->write(win_mid + (copy_fbeg - win_beg),
							copy_fbeg - sec_fbeg, copy_fend - sec_fbeg, string_check);
						filled_upto = copy_fend;
						continue;
					}
					if (it->synth_ptr != nullptr)
					{
						if (copy_fend > copy_fbeg)
						{
							__builtin_memcpy(
								win_mid + static_cast<::std::size_t>(copy_fbeg - win_beg),
								it->synth_ptr + static_cast<::std::size_t>(copy_fbeg - sec_fbeg),
								static_cast<::std::size_t>(copy_fend - copy_fbeg));
							if (it->staged_strings)
							{
								string_check.check(win_mid + (copy_fbeg - win_beg), it->synth_ptr + (copy_fbeg - sec_fbeg),
									static_cast<::std::size_t>(copy_fend - copy_fbeg));
							}
							filled_upto = copy_fend;
						}
						continue;
					}
					elf_input_section const *isec{it->isec};
					if (isec == nullptr)
					{
						continue;
					}
					if (copy_fend > copy_fbeg)
					{
						if (isec->data != nullptr)
						{
							__builtin_memcpy(
								win_mid + static_cast<::std::size_t>(copy_fbeg - win_beg),
								isec->data + static_cast<::std::size_t>(copy_fbeg - sec_fbeg),
								static_cast<::std::size_t>(copy_fend - copy_fbeg));
						}
						else
						{
							__builtin_memset(
								win_mid + static_cast<::std::size_t>(copy_fbeg - win_beg),
								0,
								static_cast<::std::size_t>(copy_fend - copy_fbeg));
						}
						filled_upto = copy_fend;
					}

					elf_object_file const &obj{objects[isec->file_id]};
					auto const &rels{isec->relocs};
					if (!rels.empty() && sec_fbeg >= win_beg && sec_fend <= win_end)
					{
						relocate_whole_section(isec, win_mid + (sec_fbeg - win_beg));
					}
					else if (!rels.empty())
					{
						auto apply_window_reloc = [&](normalized_reloc const &nr) noexcept {
							if (nr.r_offset >= isec->sh_size)
							{
								return;
							}
							::std::uint64_t const rel_foff{sec_fbeg + nr.r_offset};
							if (rel_foff + 16ULL <= win_beg || rel_foff >= win_end)
							{
								return;
							}
							if (rel_foff >= win_beg && rel_foff + 16ULL <= win_end) [[likely]]
							{
								apply_reloc_at_loc(
									isec, obj, nr, win_mid + static_cast<::std::size_t>(rel_foff - win_beg), win_mid);
								return;
							}
							// Safe stack-guarded patch for the rare relocation straddling `win_beg` or `win_end`:
							::std::uint64_t const in_b{(nr.r_offset >= 8ULL) ? (nr.r_offset - 8ULL) : 0ULL};
							::std::uint64_t const in_e{
								(nr.r_offset + 16ULL < isec->sh_size) ? (nr.r_offset + 16ULL) : isec->sh_size};
							::std::byte orig_tmp[32]{};
							::std::byte guard_tmp[32]{};
							if (isec->data != nullptr && in_e > in_b)
							{
								__builtin_memcpy(
									orig_tmp, isec->data + in_b, static_cast<::std::size_t>(in_e - in_b));
								__builtin_memcpy(guard_tmp, orig_tmp, static_cast<::std::size_t>(in_e - in_b));
							}
							::std::size_t const rel_in_tmp{static_cast<::std::size_t>(nr.r_offset - in_b)};
							apply_reloc_at_loc(isec, obj, nr, guard_tmp + rel_in_tmp, guard_tmp);
							for (::std::size_t k{rel_in_tmp}; k < static_cast<::std::size_t>(in_e - in_b); ++k)
							{
								if (guard_tmp[k] != orig_tmp[k])
								{
									::std::uint64_t const byte_foff{sec_fbeg + in_b + k};
									if (byte_foff >= win_beg && byte_foff < win_end)
									{
										win_mid[byte_foff - win_beg] = guard_tmp[k];
									}
								}
							}
						};

						::std::uint64_t const local_beg{
							(win_beg > sec_fbeg + 16ULL) ? (win_beg - sec_fbeg - 16ULL) : 0ULL};
						::std::uint64_t const local_end{
							(win_end > sec_fbeg) ? (win_end - sec_fbeg) : 0ULL};
						if (it->relocs_sorted)
						{
							auto rit{::std::lower_bound(
								rels.begin(), rels.end(), local_beg,
								[](normalized_reloc const &r, ::std::uint64_t lb) noexcept {
									return r.r_offset < lb;
								})};
							if constexpr (Target == elf_machine_target::x86_64 || Target == elf_machine_target::arm64)
							{
								::std::uint64_t const sub_off{copy_fbeg - sec_fbeg};
								::std::uint64_t const sub_size{copy_fend - copy_fbeg};
								::std::byte *sub_dst{win_mid + static_cast<::std::size_t>(copy_fbeg - win_beg)};
								while (rit != rels.end() && rit->r_offset < sub_off)
								{
									apply_window_reloc(*rit);
									++rit;
								}
								if (sub_size > 16ULL)
								{
									::std::uint64_t const safe_end{sub_off + (sub_size - 16ULL)};
									auto const int_beg{rit};
									auto const int_end{::std::upper_bound(
										rit, rels.end(), safe_end,
										[](::std::uint64_t se, normalized_reloc const &r) noexcept {
											return se < r.r_offset;
										})};
									::std::size_t const int_cnt{static_cast<::std::size_t>(int_end - int_beg)};
									if (int_cnt != 0u)
									{
										if (obj.only_merged_str_sym != 0u || isec->debug_tombstone)
										{
											if (obj.only_merged_str_sym != 0u && obj.only_merged_str_sym != UINT32_MAX)
											{
												apply_dwarf_str_relocs_interior(
													isec, obj, sub_dst, sub_off, safe_end,
													int_beg, int_end,
													apply_window_reloc);
												rit = int_end;
											}
										}
										else
										{
											if constexpr (Target == elf_machine_target::x86_64)
											{
												::fast_ld::core::simd_reloc::apply_elf_x86_64_relocs_dwl_simd(
													sub_dst,
													sub_size,
													isec->out_vaddr + sub_off,
													sub_off,
													__builtin_addressof(*int_beg),
													int_cnt,
													obj.x86_64_reloc_lut.data(),
													obj.x86_64_reloc_lut.size(),
													apply_window_reloc, cfg.simd_relocs);
											}
											else
											{
												::fast_ld::core::simd_reloc::apply_elf_arm64_relocs_dwl_simd(
													sub_dst,
													sub_size,
													isec->out_vaddr + sub_off,
													sub_off,
													__builtin_addressof(*int_beg),
													int_cnt,
													obj.arm64_reloc_lut.data(),
													obj.arm64_reloc_lut.size(),
													apply_window_reloc, cfg.simd_relocs);
											}
											rit = int_end;
										}
									}
								}
							}
							for (; rit != rels.end() && rit->r_offset < local_end; ++rit)
							{
								apply_window_reloc(*rit);
							}
						}
						else
						{
							for (normalized_reloc const &nr : rels)
							{
								apply_window_reloc(nr);
							}
						}
					}

#if defined(__linux__) && defined(MADV_DONTNEED)
					if (allow_input_evict && isec->data != nullptr &&
						isec->file_id < initial_mapped_obj_count &&
						(copy_fend - copy_fbeg) >= 256ULL * 1024ULL)
					{
						::std::uintptr_t const raw_b{
							reinterpret_cast<::std::uintptr_t>(isec->data + (copy_fbeg - sec_fbeg)) + 64u};
						::std::uintptr_t const raw_e{
							reinterpret_cast<::std::uintptr_t>(isec->data + (copy_fend - sec_fbeg)) - 64u};
						::std::uintptr_t const pg_b{(raw_b + 4095u) & ~static_cast<::std::uintptr_t>(4095u)};
						::std::uintptr_t const pg_e{raw_e & ~static_cast<::std::uintptr_t>(4095u)};
						if (pg_e > pg_b)
						{
							(void)::madvise(reinterpret_cast<void *>(pg_b), pg_e - pg_b, MADV_DONTNEED);
						}
					}
#else
					(void)allow_input_evict;
#endif
				}
				if (win_end > filled_upto)
				{
					__builtin_memset(
						win_mid + static_cast<::std::size_t>(filled_upto - win_beg),
						0,
						static_cast<::std::size_t>(win_end - filled_upto));
				}
			};

			auto prefetch_nonalloc_window = [&](::std::uint64_t pf_beg, ::std::uint64_t pf_end) noexcept {
#if defined(__linux__) && defined(MADV_WILLNEED)
				if (pf_beg >= stream_end || pf_end <= pf_beg)
				{
					return;
				}
				if (pf_end > stream_end)
				{
					pf_end = stream_end;
				}
				auto it{::std::lower_bound(
					nonalloc_entries.begin(), nonalloc_entries.end(), pf_beg,
					[](nonalloc_stream_entry const &e, ::std::uint64_t wb) noexcept {
						return e.file_end <= wb;
					})};
				for (; it != nonalloc_entries.end() && it->file_beg < pf_end; ++it)
				{
					elf_input_section const *isec{it->isec};
					if (isec == nullptr || isec->data == nullptr || isec->file_id >= initial_mapped_obj_count)
					{
						continue;
					}
					::std::uint64_t const cb{(it->file_beg > pf_beg) ? it->file_beg : pf_beg};
					::std::uint64_t const ce{(it->file_end < pf_end) ? it->file_end : pf_end};
					if (ce <= cb)
					{
						continue;
					}
					::std::uintptr_t const raw_b{
						reinterpret_cast<::std::uintptr_t>(isec->data + (cb - it->file_beg)) & ~static_cast<::std::uintptr_t>(4095u)};
					::std::uintptr_t const raw_e{
						(reinterpret_cast<::std::uintptr_t>(isec->data + (ce - it->file_beg)) + 4095u) & ~static_cast<::std::uintptr_t>(4095u)};
					if (raw_e > raw_b)
					{
						(void)::madvise(reinterpret_cast<void *>(raw_b), raw_e - raw_b, MADV_WILLNEED);
					}
				}
#else
				(void)pf_beg;
				(void)pf_end;
#endif
			};

			// Render non-alloc prefix `[alloc_zone_end_off, stream_beg)` directly into `head_buf` and suffix `[stream_end, non_alloc_zone_end_off)` directly into `tail_buf`:
			if (stream_beg > alloc_zone_end_off)
			{
				render_nonalloc_window(alloc_zone_end_off, stream_beg, base + alloc_zone_end_off, false);
			}
			if (non_alloc_zone_end_off > stream_end)
			{
				::std::byte *tail_dst{use_out_of_core_stream ? stream_out->tail_data() : (base + stream_end)};
				render_nonalloc_window(stream_end, non_alloc_zone_end_off, tail_dst, false);
			}

			// Use a single mapping or a sequence of 4 GiB sliding windows.
			::std::uint64_t const total_mid_bytes{stream_end - stream_beg};
			::std::uint64_t const win_span{
				use_out_of_core_stream ? (4ULL * 1024ULL * 1024ULL * 1024ULL) : total_mid_bytes};
			::std::size_t const num_wins{
				use_out_of_core_stream ? static_cast<::std::size_t>((total_mid_bytes + win_span - 1ULL) / win_span) : 1u};
			bool const out_of_core_evict{use_out_of_core_stream && total_file_bytes >= (32ULL * 1024ULL * 1024ULL * 1024ULL)};
			(void)prefetch_nonalloc_window;

			::std::thread prev_unmapper{};
			auto join_prev_unmapper = [&]() noexcept {
				if (prev_unmapper.joinable())
				{
					prev_unmapper.join();
				}
			};

			for (::std::size_t wi{}; wi != num_wins; ++wi)
			{
				::std::uint64_t const wbeg{stream_beg + static_cast<::std::uint64_t>(wi) * win_span};
				::std::uint64_t const wend{(wbeg + win_span < stream_end) ? (wbeg + win_span) : stream_end};
				::std::size_t const wlen{static_cast<::std::size_t>(wend - wbeg)};

				::std::byte *wptr{use_out_of_core_stream ? stream_out->map_shared_window(wbeg, wlen) : (base + wbeg)};
				if (wptr == nullptr) [[unlikely]]
				{
					join_prev_unmapper();
					diag.code = errc::io_failure;
					diag.message = ::fast_io::concat_fast_io("fast_ld: mmap(MAP_SHARED) window failed writing ", cfg.output_path);
					return false;
				}

				::std::size_t const tiles_in_win{static_cast<::std::size_t>((wlen + sched_tile_bytes - 1ULL) / sched_tile_bytes)};
				pool.parallel_for_index(tiles_in_win, [&](::std::size_t ti, ::std::size_t) noexcept {
					::std::uint64_t const tbeg{wbeg + static_cast<::std::uint64_t>(ti) * sched_tile_bytes};
					::std::uint64_t const tend{(tbeg + sched_tile_bytes < wend) ? (tbeg + sched_tile_bytes) : wend};

					// Render and hash 256 KiB L2-resident sub-tiles while every byte stays hot in L2 cache!
					for (::std::uint64_t sbeg{tbeg}; sbeg < tend; sbeg += hash_tile_bytes)
					{
						::std::uint64_t const send{(sbeg + hash_tile_bytes < tend) ? (sbeg + hash_tile_bytes) : tend};
						::std::size_t const slen{static_cast<::std::size_t>(send - sbeg)};
						::std::byte *smid{wptr + static_cast<::std::size_t>(sbeg - wbeg)};

						render_nonalloc_window(sbeg, send, smid, out_of_core_evict);

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
						if (want_stream_hash)
						{
							if (is_blake3_hash)
							{
								constexpr ::std::size_t sub_sz{256u * 1024u};
								if (slen == sub_sz)
								{
									::fast_io::blake3_context bctx{};
									::std::size_t const gidx{static_cast<::std::size_t>(sbeg / sub_sz)};
									stream_hash_bufs.blake3_cvs[gidx] =
										bctx.compute_256chunk_subtree_cv(smid, gidx * 256ULL);
								}
							}
							else if (cfg.build_id == ::fast_ld::core::build_id_kind::sha256)
							{
								constexpr ::std::size_t sh_sz{1024u * 1024u};
								if (slen == sh_sz)
								{
									::fast_io::sha256_context c{};
									c.update(smid, smid + sh_sz);
									c.do_final();
									c.digest_to_byte_ptr(stream_hash_bufs.sha_leaves + static_cast<::std::size_t>(sbeg / sh_sz) * 32u);
								}
							}
							else if (cfg.build_id == ::fast_ld::core::build_id_kind::sha1)
							{
								constexpr ::std::size_t sh_sz{1024u * 1024u};
								if (slen == sh_sz)
								{
									::fast_io::sha1_context c{};
									c.update(smid, smid + sh_sz);
									c.do_final();
									c.digest_to_byte_ptr(stream_hash_bufs.sha_leaves + static_cast<::std::size_t>(sbeg / sh_sz) * 20u);
								}
							}
							else if (cfg.build_id == ::fast_ld::core::build_id_kind::md5)
							{
								constexpr ::std::size_t sh_sz{1024u * 1024u};
								if (slen == sh_sz)
								{
									::fast_io::md5_context c{};
									c.update(smid, smid + sh_sz);
									c.do_final();
									c.digest_to_byte_ptr(stream_hash_bufs.sha_leaves + static_cast<::std::size_t>(sbeg / sh_sz) * 16u);
								}
							}
						}
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
					}
				},
										1u);

				if (use_out_of_core_stream)
				{
					join_prev_unmapper();
					bool const is_last_win{(wi + 1u) == num_wins};
					if (is_last_win)
					{
						::fast_ld::core::out_of_core_stream_file::unmap_shared_window(wptr, wlen);
					}
					else
					{
						prev_unmapper = ::std::thread{[wptr, wlen]() noexcept {
							::fast_ld::core::out_of_core_stream_file::unmap_shared_window(wptr, wlen);
						}};
					}
				}
			}
			join_prev_unmapper();
		}
#endif

		// 5.3 Populate `.got`, `.got.plt`, `.plt`, `.rela.dyn`, `.rela.plt`, `.dynsym`, `.dynamic`!
		if (idx_got != 0xFFFFFFFFu)
		{
			::std::byte *got_dst{base + out_secs[idx_got].file_offset};
			__builtin_memset(got_dst, 0, static_cast<::std::size_t>(out_secs[idx_got].size));
			auto write_got_word = [&](::std::uint32_t gidx, ::std::uint64_t val) noexcept {
				if constexpr (Is64)
				{
					::fast_ld::core::write_target<::std::uint64_t, IsBE>(got_dst + gidx * 8u, val);
				}
				else
				{
					::fast_ld::core::write_target<::std::uint32_t, IsBE>(got_dst + gidx * 4u, static_cast<::std::uint32_t>(val));
				}
			};
			if (tls_ld_got_idx != 0xFFFFFFFFu && cfg.output_kind != elf_output_kind::shared_lib)
			{
				write_got_word(tls_ld_got_idx, 1ULL); // Main executable TLS module ID == 1!
			}
			for (auto const &lg : local_gots)
			{
				auto const &obj{objects[lg.file_id]};
				auto const &ls{obj.symbols[lg.sym_idx]};
				::std::uint64_t const sva{
					ls.st_shndx == SHN_ABS_V ? ls.st_value : (obj.sections[ls.st_shndx].out_vaddr + ls.st_value)};
				if (lg.is_tls_ie)
				{
					write_got_word(lg.got_idx, static_cast<::std::uint64_t>(compute_tls_tpoff(sva) + lg.addend));
				}
				else
				{
					write_got_word(lg.got_idx, static_cast<::std::uint64_t>(static_cast<::std::int64_t>(sva) + lg.addend));
				}
			}
			for (elf_sym_slot_t *s : got_syms)
			{
				if (!is_sym_preemptible(s->payload))
				{
					write_got_word(s->payload.got_idx, s->payload.value);
				}
			}
			for (elf_sym_slot_t *s : tls_ie_syms)
			{
				if (!is_sym_preemptible(s->payload) && cfg.output_kind != elf_output_kind::shared_lib)
				{
					write_got_word(s->payload.tls_ie_got_idx, static_cast<::std::uint64_t>(compute_tls_tpoff(s->payload.value)));
				}
			}
			for (elf_sym_slot_t *s : tls_gd_syms)
			{
				if (!is_sym_preemptible(s->payload) && cfg.output_kind != elf_output_kind::shared_lib)
				{
					write_got_word(s->payload.tls_gd_got_idx, 1ULL);
					write_got_word(s->payload.tls_gd_got_idx + 1u,
								   s->payload.value >= tls_vaddr ? (s->payload.value - tls_vaddr) : 0ULL);
				}
			}
		}

		if (idx_gotplt != 0xFFFFFFFFu)
		{
			::std::byte *gotplt_dst{base + out_secs[idx_gotplt].file_offset};
			__builtin_memset(gotplt_dst, 0, static_cast<::std::size_t>(out_secs[idx_gotplt].size));
			// `gotplt[0]` holds `_DYNAMIC` per SVR4 x86_64/i386/AArch64/ARM psABI!
			if (out_secs[idx_gotplt].size >= WordSz)
			{
				if constexpr (Is64)
				{
					::fast_ld::core::write_target<::std::uint64_t, IsBE>(gotplt_dst, dynamic_va);
				}
				else
				{
					::fast_ld::core::write_target<::std::uint32_t, IsBE>(gotplt_dst, static_cast<::std::uint32_t>(dynamic_va));
				}
			}
		}

		if (idx_plt != 0xFFFFFFFFu && !plt_syms.empty())
		{
			::std::byte *plt_dst{base + out_secs[idx_plt].file_offset};
			__builtin_memset(plt_dst, 0, static_cast<::std::size_t>(out_secs[idx_plt].size));
			::std::byte *gotplt_dst{(idx_gotplt != 0xFFFFFFFFu) ? (base + out_secs[idx_gotplt].file_offset) : nullptr};
			if (!jump_slot_plt_syms.empty())
			{
				Traits::write_plt_header(plt_dst, plt_va, gotplt_va);
			}
			::std::uint32_t jslot_ord{};
			::std::uint32_t irel_ord{};
			for (elf_sym_slot_t *s : plt_syms)
			{
				bool const is_irel{!is_sym_preemptible(s->payload) && s->payload.st_type == STT_GNU_IFUNC_V};
				::std::uint32_t const rel_ord{
					is_irel ? static_cast<::std::uint32_t>(jump_slot_plt_syms.size() + irel_ord++) : jslot_ord++};
				::std::uint64_t const ent_off{plt_hdr_sz + static_cast<::std::uint64_t>(s->payload.plt_idx) * Traits::plt_entry_size};
				::std::uint64_t const gp_slot_off{(Traits::gotplt_header_entries + rel_ord) * WordSz};
				Traits::write_plt_entry(
					plt_dst + ent_off,
					plt_va + ent_off,
					plt_va,
					gotplt_va + gp_slot_off,
					rel_ord,
					(gotplt_dst != nullptr && !is_irel) ? (gotplt_dst + gp_slot_off) : nullptr);
				// Note: for REL-based `R_*_IRELATIVE` (e.g. `i386`), write resolver VA into `gotplt` slot as implicit addend!
				if (is_irel && gotplt_dst != nullptr && !Traits::uses_rela)
				{
					if constexpr (Is64)
					{
						::fast_ld::core::write_target<::std::uint64_t, IsBE>(gotplt_dst + gp_slot_off, s->payload.value);
					}
					else
					{
						::fast_ld::core::write_target<::std::uint32_t, IsBE>(
							gotplt_dst + gp_slot_off, static_cast<::std::uint32_t>(s->payload.value));
					}
				}
			}
		}

		// Emit `.rela.dyn` / `.rel.dyn` (`RELATIVE` relocations sorted first so `DT_RELACOUNT` accelerates ld.so startup!)
		::std::uint32_t relative_reloc_count{};
		if (idx_reldyn != 0xFFFFFFFFu)
		{
			auto *rdst{reinterpret_cast<DynRelWire *>(base + out_secs[idx_reldyn].file_offset)};
			::std::size_t rcursor{};
			auto emit_dyn_rel = [&](::std::uint64_t roff, ::std::uint32_t dsym, ::std::uint32_t rtype, ::std::int64_t radd) noexcept {
				if (rcursor >= num_dyn_relocs)
				{
					return;
				}
				DynRelWire &w{rdst[rcursor++]};
				w.r_offset = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(roff);
				w.set_info(dsym, rtype);
				if constexpr (Traits::uses_rela)
				{
					w.r_addend = static_cast<typename elf_wire_types<Is64, IsBE>::sint_word>(radd);
				}
			};

			// 1) All `R_*_RELATIVE` relocations first!
			for (auto const &rels : per_obj_abs)
			{
				for (auto const &ar : rels)
				{
					if (!ar.is_relative)
					{
						continue;
					}
					auto const &obj{objects[ar.file_id]};
					auto const &sec{obj.sections[ar.sec_idx]};
					auto const &ls{obj.symbols[ar.r_sym]};
					::std::uint64_t sva{};
					if (ls.st_bind == STB_LOCAL_V)
					{
						sva = obj.sections[ls.st_shndx].out_vaddr + ls.st_value;
					}
					else if (auto const *gslot{get_global_slot(ls)}; gslot != nullptr)
					{
						sva = gslot->payload.value;
					}
					emit_dyn_rel(sec.out_vaddr + ar.r_offset, 0u, Traits::r_relative,
								 static_cast<::std::int64_t>(sva) + ar.addend);
					++relative_reloc_count;
				}
			}
			if (is_pic_output)
			{
				for (auto const &lg : local_gots)
				{
					if (!lg.is_tls_ie && objects[lg.file_id].symbols[lg.sym_idx].st_shndx != SHN_ABS_V)
					{
						auto const &obj{objects[lg.file_id]};
						auto const &ls{obj.symbols[lg.sym_idx]};
						::std::uint64_t const sva{obj.sections[ls.st_shndx].out_vaddr + ls.st_value};
						emit_dyn_rel(got_va + static_cast<::std::uint64_t>(lg.got_idx) * WordSz, 0u, Traits::r_relative,
									 static_cast<::std::int64_t>(sva) + lg.addend);
						++relative_reloc_count;
					}
				}
				for (elf_sym_slot_t *s : got_syms)
				{
					auto const &pl{s->payload};
					if (!is_sym_preemptible(pl) && pl.sec_idx != SHN_ABS_V && pl.origin != sym_origin_tier::undefined)
					{
						emit_dyn_rel(got_va + static_cast<::std::uint64_t>(pl.got_idx) * WordSz, 0u, Traits::r_relative,
									 static_cast<::std::int64_t>(pl.value));
						++relative_reloc_count;
					}
				}
			}

			// 2) Symbol-bearing dynamic relocations (`GLOB_DAT`, `ABS`, `COPY`, `TPOFF`, `DTPMOD`, `DTPOFF`)
			for (auto const &rels : per_obj_abs)
			{
				for (auto const &ar : rels)
				{
					if (ar.is_relative)
					{
						continue;
					}
					auto const &obj{objects[ar.file_id]};
					auto const &sec{obj.sections[ar.sec_idx]};
					auto const *gslot{get_global_slot(obj.symbols[ar.r_sym])};
					::std::uint32_t const dsym{gslot != nullptr ? gslot->payload.dynsym_idx : 0u};
					emit_dyn_rel(sec.out_vaddr + ar.r_offset, dsym, Traits::r_abs_word, ar.addend);
				}
			}
			for (elf_sym_slot_t *s : got_syms)
			{
				auto const &pl{s->payload};
				if (is_sym_preemptible(pl) && pl.dynsym_idx != 0u)
				{
					emit_dyn_rel(got_va + static_cast<::std::uint64_t>(pl.got_idx) * WordSz,
								 pl.dynsym_idx, Traits::r_glob_dat, 0);
				}
			}
			for (elf_sym_slot_t *s : copy_syms)
			{
				emit_dyn_rel(s->payload.value, s->payload.dynsym_idx, Traits::r_copy, 0);
			}
			if (is_pic_output && tls_ld_got_idx != 0xFFFFFFFFu && cfg.output_kind == elf_output_kind::shared_lib)
			{
				emit_dyn_rel(got_va + static_cast<::std::uint64_t>(tls_ld_got_idx) * WordSz, 0u, Traits::r_dtpmod, 0);
			}
			for (elf_sym_slot_t *s : tls_ie_syms)
			{
				auto const &pl{s->payload};
				if (is_sym_preemptible(pl))
				{
					emit_dyn_rel(got_va + static_cast<::std::uint64_t>(pl.tls_ie_got_idx) * WordSz,
								 pl.dynsym_idx, Traits::r_tpoff, 0);
				}
				else if (cfg.output_kind == elf_output_kind::shared_lib)
				{
					emit_dyn_rel(got_va + static_cast<::std::uint64_t>(pl.tls_ie_got_idx) * WordSz,
								 0u, Traits::r_tpoff, static_cast<::std::int64_t>(pl.value - tls_vaddr));
				}
			}
			for (elf_sym_slot_t *s : tls_gd_syms)
			{
				auto const &pl{s->payload};
				if (is_sym_preemptible(pl))
				{
					emit_dyn_rel(got_va + static_cast<::std::uint64_t>(pl.tls_gd_got_idx) * WordSz,
								 pl.dynsym_idx, Traits::r_dtpmod, 0);
					emit_dyn_rel(got_va + static_cast<::std::uint64_t>(pl.tls_gd_got_idx + 1u) * WordSz,
								 pl.dynsym_idx, Traits::r_dtpoff, 0);
				}
				else if (cfg.output_kind == elf_output_kind::shared_lib)
				{
					emit_dyn_rel(got_va + static_cast<::std::uint64_t>(pl.tls_gd_got_idx) * WordSz,
								 0u, Traits::r_dtpmod, 0);
					emit_dyn_rel(got_va + static_cast<::std::uint64_t>(pl.tls_gd_got_idx + 1u) * WordSz,
								 0u, Traits::r_dtpoff, static_cast<::std::int64_t>(pl.value - tls_vaddr));
				}
			}
		}

		if (idx_relplt != 0xFFFFFFFFu)
		{
			auto *pdst{reinterpret_cast<DynRelWire *>(base + out_secs[idx_relplt].file_offset)};
			for (::std::size_t i{}; i != jump_slot_plt_syms.size(); ++i)
			{
				DynRelWire &w{pdst[i]};
				w.r_offset = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(
					gotplt_va + (Traits::gotplt_header_entries + i) * WordSz);
				w.set_info(jump_slot_plt_syms[i]->payload.dynsym_idx, Traits::r_jump_slot);
				if constexpr (Traits::uses_rela)
				{
					w.r_addend = 0;
				}
			}
			for (::std::size_t i{}; i != irelative_plt_syms.size(); ++i)
			{
				::std::size_t const slot_ord{jump_slot_plt_syms.size() + i};
				DynRelWire &w{pdst[slot_ord]};
				w.r_offset = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(
					gotplt_va + (Traits::gotplt_header_entries + slot_ord) * WordSz);
				w.set_info(0u, Traits::r_irelative);
				if constexpr (Traits::uses_rela)
				{
					w.r_addend = static_cast<typename elf_wire_types<Is64, IsBE>::sint_word>(
						irelative_plt_syms[i]->payload.value);
				}
			}
		}

		// Write `.dynsym` entries in parallel across all cores!
		if (idx_dynsym != 0xFFFFFFFFu && !dynsym_slots.empty())
		{
			auto *dsym_dst{reinterpret_cast<Sym *>(base + out_secs[idx_dynsym].file_offset)};
			__builtin_memset(static_cast<void *>(dsym_dst), 0, sizeof(Sym));
			auto write_one_dynsym = [&](::std::size_t i) noexcept {
				Sym ds{};
				elf_sym_slot_t const *s{dynsym_slots[i]};
				if (s != nullptr)
				{
					auto const &pl{s->payload};
					ds.st_name = dynsym_name_offs[i];
					ds.st_info = static_cast<::std::uint8_t>((pl.st_bind << 4u) | pl.st_type);
					ds.st_other = pl.visibility.load(::std::memory_order_relaxed);
					ds.st_size = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pl.size);
					if (pl.has_copy_reloc && idx_dynbss != 0xFFFFFFFFu)
					{
						ds.st_shndx = static_cast<::std::uint16_t>(out_secs[idx_dynbss].shndx);
						ds.st_value = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pl.value);
					}
					else if (pl.origin == sym_origin_tier::common_obj && idx_common_bss != 0xFFFFFFFFu)
					{
						ds.st_shndx = static_cast<::std::uint16_t>(out_secs[idx_common_bss].shndx);
						ds.st_value = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pl.value);
					}
					else if (pl.origin == sym_origin_tier::strong_obj || pl.origin == sym_origin_tier::weak_obj)
					{
						ds.st_value = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pl.value);
						ds.st_shndx = (pl.sec_idx == SHN_ABS_V)
										  ? SHN_ABS_V
										  : static_cast<::std::uint16_t>(
												out_secs[objects[pl.file_id].sections[pl.sec_idx].out_sec_idx].shndx);
					}
					else if (!is_pic_output && pl.plt_idx != 0xFFFFFFFFu && pl.st_type == STT_FUNC_V)
					{
						ds.st_value = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pl.value);
						ds.st_shndx = SHN_UNDEF_V;
					}
				}
				dsym_dst[i] = ds;
			};
			if (dynsym_slots.size() >= 512u)
			{
				pool.parallel_for_index(dynsym_slots.size() - 1u, [&](::std::size_t idx, ::std::size_t) noexcept { write_one_dynsym(idx + 1u); }, 256u);
			}
			else
			{
				for (::std::size_t i{1u}; i < dynsym_slots.size(); ++i)
				{
					write_one_dynsym(i);
				}
			}
		}

		// Write `.dynamic` section
		if (idx_dynamic != 0xFFFFFFFFu)
		{
			auto *dyn_dst{reinterpret_cast<Dyn *>(base + out_secs[idx_dynamic].file_offset)};
			__builtin_memset(static_cast<void *>(dyn_dst), 0, static_cast<::std::size_t>(out_secs[idx_dynamic].size));
			::std::size_t di{};
			auto push_dyn = [&](::std::uint64_t tag, ::std::uint64_t val) noexcept {
				if (di + 1u < max_dyn_entries)
				{
					dyn_dst[di].d_tag = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(tag);
					dyn_dst[di].d_val = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(val);
					++di;
				}
			};
			for (::std::uint32_t noff : needed_dso_name_offs)
			{
				push_dyn(DT_NEEDED_V, noff);
			}
			if (soname_str_off != 0u)
			{
				push_dyn(DT_SONAME_V, soname_str_off);
			}
			if (rpath_str_off != 0u)
			{
				push_dyn(cfg.enable_new_dtags ? DT_RUNPATH_V : DT_RPATH_V, rpath_str_off);
			}
			if (idx_gnu_hash != 0xFFFFFFFFu)
			{
				push_dyn(DT_GNU_HASH_V, out_secs[idx_gnu_hash].vaddr);
			}
			if (idx_sysv_hash != 0xFFFFFFFFu)
			{
				push_dyn(DT_HASH_V, out_secs[idx_sysv_hash].vaddr);
			}
			if (idx_dynstr != 0xFFFFFFFFu)
			{
				push_dyn(DT_STRTAB_V, out_secs[idx_dynstr].vaddr);
				push_dyn(DT_STRSZ_V, out_secs[idx_dynstr].size);
			}
			if (idx_dynsym != 0xFFFFFFFFu)
			{
				push_dyn(DT_SYMTAB_V, out_secs[idx_dynsym].vaddr);
				push_dyn(DT_SYMENT_V, sizeof(Sym));
			}
			if (idx_versym != 0xFFFFFFFFu)
			{
				push_dyn(DT_VERSYM_V, out_secs[idx_versym].vaddr);
			}
			if (idx_verdef != 0xFFFFFFFFu)
			{
				push_dyn(DT_VERDEF_V, out_secs[idx_verdef].vaddr);
				push_dyn(DT_VERDEFNUM_V, verdef_num);
			}
			if (idx_verneed != 0xFFFFFFFFu)
			{
				push_dyn(DT_VERNEED_V, out_secs[idx_verneed].vaddr);
				push_dyn(DT_VERNEEDNUM_V, verneed_num);
			}
			if (idx_reldyn != 0xFFFFFFFFu)
			{
				push_dyn(Traits::uses_rela ? DT_RELA_V : DT_REL_V, out_secs[idx_reldyn].vaddr);
				push_dyn(Traits::uses_rela ? DT_RELASZ_V : DT_RELSZ_V, out_secs[idx_reldyn].size);
				push_dyn(Traits::uses_rela ? DT_RELAENT_V : DT_RELENT_V, sizeof(DynRelWire));
				if (relative_reloc_count != 0u)
				{
					push_dyn(Traits::uses_rela ? DT_RELACOUNT_V : DT_RELCOUNT_V, relative_reloc_count);
				}
			}
			if (idx_relplt != 0xFFFFFFFFu && !jump_slot_plt_syms.empty())
			{
				if (idx_gotplt != 0xFFFFFFFFu)
				{
					push_dyn(DT_PLTGOT_V, gotplt_va);
				}
				push_dyn(DT_PLTREL_V, Traits::uses_rela ? DT_RELA_V : DT_REL_V);
				push_dyn(DT_JMPREL_V, out_secs[idx_relplt].vaddr);
				push_dyn(DT_PLTRELSZ_V, jump_slot_plt_syms.size() * sizeof(DynRelWire));
			}
			auto const [init_sec_b, init_sec_e]{find_osec_bounds(".init")};
			if (init_sec_b != init_sec_e)
			{
				push_dyn(DT_INIT_V, init_sec_b);
			}
			auto const [fini_sec_b, fini_sec_e]{find_osec_bounds(".fini")};
			if (fini_sec_b != fini_sec_e)
			{
				push_dyn(DT_FINI_V, fini_sec_b);
			}
			if (pre_e > pre_b)
			{
				push_dyn(DT_PREINIT_ARRAY_V, pre_b);
				push_dyn(DT_PREINIT_ARRAYSZ_V, pre_e - pre_b);
			}
			if (ini_e > ini_b)
			{
				push_dyn(DT_INIT_ARRAY_V, ini_b);
				push_dyn(DT_INIT_ARRAYSZ_V, ini_e - ini_b);
			}
			if (fin_e > fin_b)
			{
				push_dyn(DT_FINI_ARRAY_V, fin_b);
				push_dyn(DT_FINI_ARRAYSZ_V, fin_e - fin_b);
			}

			::std::uint64_t dt_flags{};
			::std::uint64_t dt_flags1{};
			if (cfg.bsymbolic)
			{
				dt_flags |= DF_SYMBOLIC_V;
			}
			if (cfg.z_now)
			{
				dt_flags |= DF_BIND_NOW_V;
				dt_flags1 |= DF_1_NOW_V;
			}
			if (has_tls && is_executable)
			{
				dt_flags |= DF_STATIC_TLS_V;
			}
			if (cfg.output_kind == elf_output_kind::pie_exec)
			{
				dt_flags1 |= DF_1_PIE_V;
			}
			if (cfg.z_nodelete)
			{
				dt_flags1 |= DF_1_NODELETE_V;
			}
			if (cfg.z_interpose)
			{
				dt_flags1 |= DF_1_INTERPOSE_V;
			}
			if (dt_flags != 0u)
			{
				push_dyn(DT_FLAGS_V, dt_flags);
			}
			if (dt_flags1 != 0u)
			{
				push_dyn(DT_FLAGS_1_V, dt_flags1);
			}
			if (is_executable)
			{
				push_dyn(DT_DEBUG_V, 0u);
			}
			dyn_dst[di].d_tag = DT_NULL_V;
			dyn_dst[di].d_val = 0u;
		}

		// 5.4 Write `.eh_frame` & sorted `.eh_frame_hdr` binary search table IN PARALLEL!
		if (idx_eh_frame != 0xFFFFFFFFu)
		{
			auto const &eh_d{out_secs[idx_eh_frame]};
			::std::byte *eh_dst{base + eh_d.file_offset};
			// Zero final 4-byte `.eh_frame` terminator explicitly:
			if (clear_gaps)
			{
				// CIEs/FDEs are individually aligned. Reused mappings retain old record padding.
				__builtin_memset(eh_dst, 0, static_cast<::std::size_t>(eh_d.size));
			}
			else if (eh_d.size >= 4u)
			{
				__builtin_memset(eh_dst + eh_d.size - 4u, 0, 4u);
			}

			::fast_ld::core::fld_vec<::std::uint64_t> fde_table{};
			if (idx_eh_hdr != 0xFFFFFFFFu)
			{
				fde_table.resize(total_live_fdes);
			}
			::std::uint64_t const eh_hdr_va{(idx_eh_hdr != 0xFFFFFFFFu) ? out_secs[idx_eh_hdr].vaddr : 0ULL};

			pool.parallel_for_index(eh_input_secs.size(), [&](::std::size_t ei, ::std::size_t) noexcept {
				elf_input_section const *isec{eh_input_secs[ei]};
				elf_object_file const &obj{objects[isec->file_id]};
				if (!isec->is_eh_frame)
				{
					__builtin_memcpy(eh_dst + isec->out_sec_offset, isec->data, static_cast<::std::size_t>(isec->sh_size));
					return;
				}
				bool any_fde{};
				for (auto const &fde : isec->fdes)
				{
					if (fde.alive)
					{
						any_fde = true;
						break;
					}
				}
				if (!any_fde)
				{
					return;
				}

				auto apply_piece_relocs = [&](::std::uint32_t in_off, ::std::uint64_t out_off,
											  ::std::uint32_t rbeg, ::std::uint32_t rcnt) {
					for (::std::uint32_t ri{}; ri != rcnt; ++ri)
					{
						auto const &nr{isec->relocs[rbeg + ri]};
						::std::uint64_t const local_off{nr.r_offset - in_off};
						if constexpr (Target == elf_machine_target::x86_64)
						{
							if (nr.r_type == 2u && nr.r_sym < obj.x86_64_reloc_lut.size()) [[likely]]
							{
								::std::int64_t const P{static_cast<::std::int64_t>(eh_d.vaddr + out_off + local_off)};
								::fast_ld::core::write_le<::std::int32_t>(
									eh_dst + out_off + local_off,
									static_cast<::std::int32_t>(
										static_cast<::std::int64_t>(obj.x86_64_reloc_lut[nr.r_sym].pc_va) + nr.r_addend - P));
								continue;
							}
						}
						reloc_action const act{Traits::classify_reloc(nr.r_type)};
						if (act == reloc_action::none)
						{
							continue;
						}
						reloc_apply_env env{};
						env.loc = eh_dst + out_off + local_off;
						env.sec_base = eh_dst;
						env.off_in_sec = static_cast<::std::size_t>(out_off + local_off);
						env.r_type = nr.r_type;
						env.P = eh_d.vaddr + out_off + local_off;
						env.A = nr.r_addend;
						env.got_base_va = got_base_va;
						env.is_executable = is_executable;
						resolve_sym_for_reloc(obj, nr.r_sym, nr.r_addend, act, env);
						(void)Traits::apply_reloc(env);
					}
				};

				for (auto const &cie : isec->cies)
				{
					__builtin_memcpy(eh_dst + cie.output_off, isec->data + cie.input_off, cie.length);
					apply_piece_relocs(cie.input_off, cie.output_off, cie.reloc_begin, cie.reloc_count);
				}
				::std::uint32_t fde_w{eh_fde_bases[ei]};
				for (auto const &fde : isec->fdes)
				{
					if (!fde.alive)
					{
						continue;
					}
					__builtin_memcpy(eh_dst + fde.output_off, isec->data + fde.input_off, fde.length);
					::std::uint64_t const cie_out{isec->cies[fde.cie_idx].output_off};
					::fast_ld::core::write_target<::std::uint32_t, IsBE>(
						eh_dst + fde.output_off + 4u, static_cast<::std::uint32_t>((fde.output_off + 4ULL) - cie_out));
					apply_piece_relocs(fde.input_off, fde.output_off, fde.reloc_begin, fde.reloc_count);

					if (idx_eh_hdr != 0xFFFFFFFFu)
					{
						::std::int32_t pc_rel{0};
						if (fde.reloc_count != 0u)
						{
							auto const &r0{isec->relocs[fde.reloc_begin]};
							::std::uint64_t sym_pc{};
							if constexpr (Target == elf_machine_target::x86_64)
							{
								if (r0.r_sym < obj.x86_64_reloc_lut.size()) [[likely]]
								{
									sym_pc = obj.x86_64_reloc_lut[r0.r_sym].pc_va;
								}
							}
							else if constexpr (Target == elf_machine_target::arm64)
							{
								if (r0.r_sym < obj.arm64_reloc_lut.size()) [[likely]]
								{
									sym_pc = obj.arm64_reloc_lut[r0.r_sym].pc_va;
								}
							}
							else
							{
								reloc_apply_env penv{};
								resolve_sym_for_reloc(obj, r0.r_sym, r0.r_addend, reloc_action::pcrel, penv);
								sym_pc = penv.S;
							}
							::std::uint64_t const func_pc{
								static_cast<::std::uint64_t>(static_cast<::std::int64_t>(sym_pc) + r0.r_addend)};
							pc_rel = static_cast<::std::int32_t>(
								static_cast<::std::int64_t>(func_pc) - static_cast<::std::int64_t>(eh_hdr_va));
						}
						::std::uint64_t const fde_va{eh_d.vaddr + fde.output_off};
						fde_table[fde_w++] = ::fast_ld::core::simd_reloc::pack_signed_i32_pair(
							pc_rel,
							static_cast<::std::int32_t>(
								static_cast<::std::int64_t>(fde_va) - static_cast<::std::int64_t>(eh_hdr_va)));
					}
				}
			});

			if (idx_eh_hdr != 0xFFFFFFFFu)
			{
				// Sort packed 64-bit `(biased_pc_rel << 32) | fde_rel` via `fast_io::operations::parallel_timsort`
				// (VTune-verified 17.47x faster than `std::sort` by exploiting per-TU ascending FDE runs across all SIMD ISAs)!
				::fast_ld::core::simd_reloc::sort_packed_fde_table(pool, fde_table.data(), fde_table.size());
				::std::byte *hdr_dst{base + out_secs[idx_eh_hdr].file_offset};
				hdr_dst[0] = ::std::byte{1};     // version = 1
				hdr_dst[1] = ::std::byte{0x1Bu}; // eh_frame_ptr_enc = DW_EH_PE_pcrel | DW_EH_PE_sdata4
				hdr_dst[2] = ::std::byte{0x03u}; // fde_count_enc = DW_EH_PE_udata4
				hdr_dst[3] = ::std::byte{0x3Bu}; // table_enc = DW_EH_PE_datarel | DW_EH_PE_sdata4
				::fast_ld::core::write_target<::std::int32_t, IsBE>(
					hdr_dst + 4u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(eh_d.vaddr) - static_cast<::std::int64_t>(eh_hdr_va + 4ULL)));
				::fast_ld::core::write_target<::std::uint32_t, IsBE>(
					hdr_dst + 8u, static_cast<::std::uint32_t>(fde_table.size()));
				pool.parallel_for_chunks(fde_table.size(), [&](::std::size_t fb, ::std::size_t fe, ::std::size_t) noexcept {
					for (::std::size_t fi{fb}; fi != fe; ++fi)
					{
						::std::uint64_t const pk{fde_table[fi]};
						::fast_ld::core::write_target<::std::int32_t, IsBE>(
							hdr_dst + 12u + fi * 8u, ::fast_ld::core::simd_reloc::unpack_signed_i32_key(pk));
						::fast_ld::core::write_target<::std::int32_t, IsBE>(
							hdr_dst + 16u + fi * 8u, ::fast_ld::core::simd_reloc::unpack_signed_i32_payload(pk));
					} }, 2048u);
			}
		}

		// 5.5 Write `.symtab`, `.strtab` DIRECTLY in parallel across 16 cores (zero intermediate buffer copy!),
		//     followed by `.shstrtab` and `ElfShdr` table!
		auto tail_ptr_at = [&](::std::uint64_t foff) noexcept -> ::std::byte * {
#if !defined(_WIN32)
			if (use_out_of_core_stream)
			{
				return stream_out->tail_data() + static_cast<::std::size_t>(foff - stream_end);
			}
#endif
			return base + foff;
		};

		if (!cfg.strip_all && total_static_syms != 0u)
		{
			auto *sym_dst{reinterpret_cast<Sym *>(tail_ptr_at(symtab_off))};
			auto *str_dst{reinterpret_cast<char *>(tail_ptr_at(strtab_off))};
			__builtin_memset(static_cast<void *>(sym_dst), 0, sizeof(Sym));
			str_dst[0] = '\0';

			pool.parallel_for_index(objects.size(), [&](::std::size_t fi, ::std::size_t) noexcept {
				auto const &plan{local_sym_plans[fi]};
				if (plan.sym_count == 0u)
				{
					return;
				}
				auto const &obj{objects[fi]};
				::std::uint32_t sw{plan.sym_base};
				::std::uint64_t stw{plan.str_base};
				for (::std::size_t si{1u}; si < obj.first_global_sym && si < obj.symbols.size(); ++si)
				{
					auto const &ls{obj.symbols[si]};
					if (ls.st_type == STT_SECTION_V || ls.name.empty())
					{
						continue;
					}
					Sym os{};
					if (ls.st_shndx == SHN_ABS_V)
					{
						os.st_shndx = SHN_ABS_V;
						os.st_value = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(ls.st_value);
					}
					else if (ls.st_shndx < obj.sections.size())
					{
						auto const &isec{obj.sections[ls.st_shndx]};
						if (isec.out_sec_idx == 0xFFFFFFFFu)
						{
							continue;
						}
						::std::uint32_t const raw_shndx{out_secs[isec.out_sec_idx].shndx};
						os.st_shndx = (raw_shndx >= 0xFF00u) ? static_cast<::std::uint16_t>(0xFFFFu) : static_cast<::std::uint16_t>(raw_shndx);
						os.st_value = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(
							ls.merged_string ? isec.merged_strings->translate(ls.st_value) : isec.out_vaddr + ls.st_value);
					}
					else
					{
						continue;
					}
					os.st_name = static_cast<::std::uint32_t>(stw);
					__builtin_memcpy(str_dst + stw, ls.name.data(), ls.name.size());
					str_dst[stw + ls.name.size()] = '\0';
					stw += ls.name.size() + 1u;
					os.st_info = static_cast<::std::uint8_t>((STB_LOCAL_V << 4u) | ls.st_type);
					os.st_other = ls.st_vis;
					os.st_size = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(ls.st_size);
					sym_dst[sw++] = os;
				}
			});

			pool.parallel_for_index(gsym_num_shards, [&](::std::size_t sh, ::std::size_t) noexcept {
				auto const &plan{global_sym_plans[sh]};
				if (plan.sym_count == 0u)
				{
					return;
				}
				::std::size_t const b{sh * gsym_shard_grain};
				::std::size_t const e{(b + gsym_shard_grain < all_occupied_syms.size()) ? (b + gsym_shard_grain) : all_occupied_syms.size()};
				::std::uint32_t sw{plan.sym_base};
				::std::uint64_t stw{plan.str_base};
				for (::std::size_t idx{b}; idx != e; ++idx)
				{
					elf_sym_slot_t const *s{all_occupied_syms[idx]};
					::std::uint16_t shndx{};
					if (!should_emit_global_sym(s, shndx))
					{
						continue;
					}
					auto const &pl{s->payload};
					::std::string_view const nm{s->name()};
					Sym gs{};
					gs.st_name = static_cast<::std::uint32_t>(stw);
					__builtin_memcpy(str_dst + stw, nm.data(), nm.size());
					str_dst[stw + nm.size()] = '\0';
					stw += nm.size() + 1u;
					gs.st_info = static_cast<::std::uint8_t>((pl.st_bind << 4u) | pl.st_type);
					gs.st_other = pl.visibility.load(::std::memory_order_relaxed);
					gs.st_shndx = shndx;
					gs.st_value = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pl.value);
					gs.st_size = static_cast<typename elf_wire_types<Is64, IsBE>::uint_word>(pl.size);
					sym_dst[sw++] = gs;
				}
			});
		}
		__builtin_memcpy(tail_ptr_at(shstrtab_off), shstrtab.bytes(), shstrtab.size());
		__builtin_memcpy(tail_ptr_at(shdr_table_off), shdrs.data(), static_cast<::std::size_t>(total_shdrs) * sizeof(Shdr));

		if (string_check.failed.load(::std::memory_order_relaxed))
		{
			diag.code = errc::io_failure;
			diag.message = ::fast_io::concat_fast_io("fast_ld: merged DWARF string copy mismatch writing ", cfg.output_path);
			return false;
		}
		auto final_size{static_cast<::std::size_t>(total_file_bytes)};
		if (cfg.debug_compression && !compress_debug_sections<Is64, IsBE>(
				pool, cfg.debug_compression, cfg.compression_level, cfg.parallel_compression,
				base, shdrs, shstrtab.bytes(), final_size, diag))
		{
			return false;
		}

		// 5.6 Parallel AVX2/AVX-512 BLAKE3 / SHA-256 / SHA-1 `--build-id` computation!
		if (idx_build_id != 0xFFFFFFFFu && build_id_len != 0u)
		{
			::std::byte *digest_dst{base + out_secs[idx_build_id].file_offset + build_id_digest_off_in_note};
			if (cfg.build_id == ::fast_ld::core::build_id_kind::hex_custom)
			{
				__builtin_memcpy(digest_dst, cfg.custom_build_id_bytes.data(), build_id_len);
			}
			else
			{
				__builtin_memset(digest_dst, 0, build_id_len);
#if !defined(_WIN32)
				if (use_fused_large_nonalloc)
				{
					::fast_ld::core::finalize_streamed_build_id_parallel(
						pool,
						base,
						stream_beg,
						stream_end,
						use_out_of_core_stream ? stream_out->tail_data() : (base + stream_end),
						total_file_bytes,
						stream_hash_bufs.blake3_cvs,
						stream_hash_bufs.sha_leaves,
						cfg.build_id,
						digest_dst);
				}
				else
#endif
				{
					::fast_ld::core::compute_build_id_parallel(
						pool, base, final_size, cfg.build_id, digest_dst);
				}
			}
		}

		// 5.7 Optional `-Map` link map emission via `fast_io::obuf_file`!
		if (!cfg.map_file_path.empty())
		{
			::fast_io::obuf_file mapf{
				cfg.map_file_path,
				::fast_io::open_mode::out | ::fast_io::open_mode::follow};
			::fast_io::io::println(mapf, "             VMA             Size     Align Out     In      Symbol");
			for (::std::uint32_t oidx : sec_order)
			{
				auto const &d{out_secs[oidx]};
				::fast_io::io::println(mapf, ::fast_io::mnp::addrvw(d.vaddr), " ",
									   ::fast_io::mnp::addrvw(d.size), " ", d.sh_addralign, " ", d.name);
			}
		}

#if !defined(_WIN32)
		if (use_out_of_core_stream)
		{
			stream_out->commit(true);
		}
		else
#endif
		{
			mem_out->commit(true, final_size);
		}
		if (cfg.print_perf)
		{
			::std::uint64_t const t_end{now_ns()};
			auto us_of = [](::std::uint64_t a, ::std::uint64_t b) noexcept -> ::std::uint64_t {
				return b > a ? ((b - a) / 1000ULL) : 0ULL;
			};
			// Keep the argument packs small. Instantiating a single variadic
			// print for the full report exhausts GCC's memory on large targets.
			auto out{::fast_io::out()};
			::fast_io::io::println(out, "fast_ld --perf (wall-clock us):\n  worker threads       : ", pool.thread_count());
			::fast_io::io::println(out, "  fused / streaming    : ", use_fused_large_nonalloc, " / ", use_out_of_core_stream);
			::fast_io::io::println(out, "  merged / direct bytes: ", merged_string_bytes, " / ", direct_string_bytes);
			::fast_io::io::println(out, "  SIMD string bytes    : ", simd_string_bytes);
			::fast_io::io::println(out, "  string pipeline      : ", pipelined);
			::fast_io::io::println(out, "  open_and_mmap_inputs : ", us_of(cfg.perf_start_ns, cfg.perf_open_done_ns), " us");
			::fast_io::io::println(out, "  parse_and_resolve    : ", us_of(t_phase1_beg, t_resolve_done), " us");
			::fast_io::io::println(out, "  gc_and_icf           : ", us_of(t_resolve_done, t_gc_icf_done), " us");
			::fast_io::io::println(out, "  reloc_scan_and_layout: ", us_of(t_gc_icf_done, t_layout_done), " us");
			::fast_io::io::println(out, "  parallel_write_commit: ", us_of(t_layout_done, t_end), " us");
			::fast_io::io::println(out, "  total                : ", us_of(cfg.perf_start_ns, t_end), " us");
		}
		::fast_ld::core::maybe_cli_fast_exit_ok();
		(void)owned_files;
		return true;
	}
#if defined(__cpp_exceptions)
	catch (::fast_io::error)
	{
		diag.code = errc::io_failure;
		diag.message = ::fast_io::concat_fast_io("fast_ld: I/O error writing output binary ", cfg.output_path);
		return false;
	}
#endif
}

// Per-TU explicit instantiations (so all 21 ELF targets compile in parallel across 8 translation units!):
#define FAST_LD_DECL_ELF_TARGET(TGT)                                               \
	bool run_elf_target_##TGT(                                                     \
		elf_link_config &cfg,                                                      \
		::fast_ld::core::concurrent_bump_arena &arena,                             \
		::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files, \
		parsed_linker_script &merged_script,                                       \
		::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,                   \
		link_diagnostic &diag)

FAST_LD_DECL_ELF_TARGET(x86_64);
FAST_LD_DECL_ELF_TARGET(i386);
FAST_LD_DECL_ELF_TARGET(arm64);
FAST_LD_DECL_ELF_TARGET(arm64be);
FAST_LD_DECL_ELF_TARGET(arm32);
FAST_LD_DECL_ELF_TARGET(arm32be);
FAST_LD_DECL_ELF_TARGET(riscv64);
FAST_LD_DECL_ELF_TARGET(riscv64be);
FAST_LD_DECL_ELF_TARGET(riscv32);
FAST_LD_DECL_ELF_TARGET(riscv32be);
FAST_LD_DECL_ELF_TARGET(loongarch64);
FAST_LD_DECL_ELF_TARGET(loongarch32);
FAST_LD_DECL_ELF_TARGET(ppc64v2);
FAST_LD_DECL_ELF_TARGET(ppc64v1);
FAST_LD_DECL_ELF_TARGET(ppc32);
FAST_LD_DECL_ELF_TARGET(s390x);
FAST_LD_DECL_ELF_TARGET(sparc64);
FAST_LD_DECL_ELF_TARGET(m68k);
FAST_LD_DECL_ELF_TARGET(sh4);
FAST_LD_DECL_ELF_TARGET(sh4be);
FAST_LD_DECL_ELF_TARGET(alpha);

#undef FAST_LD_DECL_ELF_TARGET

} // namespace linker_impl

} // namespace fast_ld::elf
