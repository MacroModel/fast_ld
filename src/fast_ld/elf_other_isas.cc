#include <fast_ld/elf/elf_linker.h>

namespace fast_ld::elf
{

namespace linker_impl
{

bool run_elf_target_s390x(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::s390x>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

bool run_elf_target_sparc64(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::sparc64>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

bool run_elf_target_m68k(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::m68k>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

bool run_elf_target_sh4(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::sh4>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

bool run_elf_target_sh4be(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::sh4be>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

bool run_elf_target_alpha(
	elf_link_config &cfg,
	::fast_ld::core::concurrent_bump_arena &arena,
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> &owned_files,
	parsed_linker_script &merged_script,
	::fast_ld::core::fld_vec<raw_loaded_item> &loaded_items,
	link_diagnostic &diag)
{
	return link_elf_for_target_impl<elf_machine_target::alpha>(
		cfg, arena, owned_files, merged_script, loaded_items, diag);
}

namespace
{

[[nodiscard]] elf_machine_target infer_target_from_triple(::std::string_view tr) noexcept
{
	if (tr.starts_with("x86_64"))
	{
		return elf_machine_target::x86_64;
	}
	if (tr.starts_with("i386") || tr.starts_with("i486") || tr.starts_with("i586") || tr.starts_with("i686"))
	{
		return elf_machine_target::i386;
	}
	if (tr.starts_with("aarch64_be") || tr.starts_with("arm64_be"))
	{
		return elf_machine_target::arm64be;
	}
	if (tr.starts_with("aarch64") || tr.starts_with("arm64"))
	{
		return elf_machine_target::arm64;
	}
	if (tr.starts_with("armeb") || tr.starts_with("thumbeb"))
	{
		return elf_machine_target::arm32be;
	}
	if (tr.starts_with("arm") || tr.starts_with("thumb"))
	{
		return elf_machine_target::arm32;
	}
	if (tr.starts_with("riscv64be"))
	{
		return elf_machine_target::riscv64be;
	}
	if (tr.starts_with("riscv64"))
	{
		return elf_machine_target::riscv64;
	}
	if (tr.starts_with("riscv32be"))
	{
		return elf_machine_target::riscv32be;
	}
	if (tr.starts_with("riscv32"))
	{
		return elf_machine_target::riscv32;
	}
	if (tr.starts_with("loongarch64"))
	{
		return elf_machine_target::loongarch64;
	}
	if (tr.starts_with("loongarch32"))
	{
		return elf_machine_target::loongarch32;
	}
	if (tr.starts_with("powerpc64le") || tr.starts_with("ppc64le"))
	{
		return elf_machine_target::ppc64v2;
	}
	if (tr.starts_with("powerpc64") || tr.starts_with("ppc64"))
	{
		return elf_machine_target::ppc64v1;
	}
	if (tr.starts_with("powerpc") || tr.starts_with("ppc"))
	{
		return elf_machine_target::ppc32;
	}
	if (tr.starts_with("s390x"))
	{
		return elf_machine_target::s390x;
	}
	if (tr.starts_with("sparc64") || tr.starts_with("sparcv9"))
	{
		return elf_machine_target::sparc64;
	}
	if (tr.starts_with("m68k"))
	{
		return elf_machine_target::m68k;
	}
	if (tr.starts_with("sh4eb") || tr.starts_with("sheb"))
	{
		return elf_machine_target::sh4be;
	}
	if (tr.starts_with("sh4") || tr.starts_with("sh"))
	{
		return elf_machine_target::sh4;
	}
	if (tr.starts_with("alpha"))
	{
		return elf_machine_target::alpha;
	}
	return elf_machine_target::x86_64;
}

} // namespace

} // namespace linker_impl

errc link_elf_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept
{
	using namespace linker_impl;
	auto const now_ns = []() noexcept -> ::std::uint64_t {
		return static_cast<::std::uint64_t>(
			::std::chrono::duration_cast<::std::chrono::nanoseconds>(
				::std::chrono::steady_clock::now().time_since_epoch())
				.count());
	};
	::std::uint64_t const t_inv_start{now_ns()};
	::fast_ld::core::concurrent_bump_arena arena{};
	elf_link_config cfg{};
	if (!parse_elf_command_line(raw_args, num_raw_args, arena, cfg, diag))
	{
		return diag.code;
	}
	cfg.perf_start_ns = t_inv_start;

	if (cfg.print_version_only && cfg.inputs.empty())
	{
		::fast_io::io::println(::fast_io::out(), active_version_banner());
		return errc::ok;
	}
	if (cfg.print_help_only)
	{
		::fast_io::io::println(::fast_io::out(), active_version_banner(), "\nUsage: fld [options] file...\n"
																		  "  --thread-count=N  --no-threads  --perf\n"
																		  "  --[no-]archive-prealloc  --[no-]early-strip\n"
																		  "  --[no-]parallel-compression  (default on for large zstd sections)\n"
																		  "  --[no-]merge-debug-strings  (default on for eligible debug string tables)\n"
																		  "  --[no-]direct-debug-strings (default on for large merged string tables)\n"
																		  "  --[no-]simd-debug-strings   (default on for supported SIMD targets)\n"
																		  "  --[no-]pipeline-debug-strings (overlap string merging with layout)\n"
																		  "  --[no-]debug-tombstones (mark discarded DWARF addresses, default on)\n"
																		  "  --[no-]verify-debug-strings (check merged string copies, default on)\n"
																		  "  --[no-]lazy-dso  --[no-]mmap-relocs  --[no-]simd-relocs  --[no-]reuse-output\n"
																		  "  --[no-]fused-output  --[no-]stream-output  (default on, automatic thresholds)\n"
																		  "  --stream-threshold-mb=N  --no-undefined  -z defs  -z undefs\n"
																		  "  --compress-debug-sections=none|zlib[:0..9]|zstd[:1..22]");
		return errc::ok;
	}
	if (cfg.print_version_only)
	{
		::fast_io::io::println(::fast_io::out(), active_version_banner());
	}

	::fast_ld::core::library_search_cache lib_cache{};
	for (::std::string_view lp : cfg.library_paths)
	{
		if (lp.starts_with("=") && !cfg.sysroot.empty())
		{
			auto const full{::fast_io::concat_fast_io(cfg.sysroot, lp.substr(1u))};
			lib_cache.add_directory(arena.intern_string(::std::string_view{full.data(), full.size()}));
		}
		else
		{
			lib_cache.add_directory(lp);
		}
	}
	// Standard fallback system library directories when `-L` does not already list them:
	if (cfg.sysroot.empty())
	{
		lib_cache.add_directory("/lib/x86_64-linux-gnu");
		lib_cache.add_directory("/usr/lib/x86_64-linux-gnu");
		lib_cache.add_directory("/lib64");
		lib_cache.add_directory("/usr/lib64");
		lib_cache.add_directory("/lib");
		lib_cache.add_directory("/usr/lib");
	}
	else
	{
		for (::std::string_view sub : {"/lib", "/usr/lib", "/usr/local/lib"})
		{
			auto const sp{::fast_io::concat_fast_io(cfg.sysroot, sub)};
			lib_cache.add_directory(arena.intern_string(::std::string_view{sp.data(), sp.size()}));
		}
	}

	parsed_linker_script merged_script{};
	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> owned_files{};
	::fast_ld::core::fld_vec<raw_loaded_item> loaded_items{};
	::std::uint32_t next_priority{1u};

	// Load explicit `-T` scripts & `--version-script` files:
	for (::std::string_view sp : cfg.linker_scripts)
	{
		::fast_ld::core::mapped_input_file sf{};
		cfg.perf_open_done_ns = now_ns();
		bool ok{};
#if defined(__cpp_exceptions)
		try
#endif
		{
			sf = ::fast_ld::core::mapped_input_file{sp};
			ok = true;
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
			::std::string_view cands[1]{sp};
			ok = lib_cache.try_open_candidates(cands, 1u, sf);
		}
#endif
		if (!ok)
		{
			diag.code = errc::file_not_found;
			diag.message = ::fast_io::concat_fast_io("fast_ld: cannot open linker script: ", sp);
			return diag.code;
		}
		::std::string_view const txt{reinterpret_cast<char const *>(sf.data()), sf.size()};
		owned_files.push_back(::std::move(sf));
		parse_linker_script_text(txt, merged_script, false);
		for (::std::string_view sd : merged_script.search_dirs)
		{
			lib_cache.add_directory(sd);
		}
	}

	for (::std::string_view vp : cfg.version_scripts)
	{
#if defined(__cpp_exceptions)
		try
#endif
		{
			::fast_ld::core::mapped_input_file vf{vp};
			::std::string_view const txt{reinterpret_cast<char const *>(vf.data()), vf.size()};
			owned_files.push_back(::std::move(vf));
			parse_linker_script_text(txt, merged_script, true);
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
			diag.code = errc::file_not_found;
			diag.message = ::fast_io::concat_fast_io("fast_ld: cannot open version script: ", vp);
			return diag.code;
		}
#endif
	}

	// Recursive loader handling `.o`, `.so`, `.a` / thin `.a`, LLVM bitcode, and text GNU ld scripts (`libc.so`, `libgcc_s.so`)!
	::fast_ld::core::fld_vec<::std::string_view> seen_dso_paths{};
	::fast_ld::core::fld_vec<::std::string_view> seen_lazy_archive_paths{};
	auto ingest_mapped_file = [&](auto &self,
								  ::fast_ld::core::mapped_input_file &&mf,
								  elf_cli_input const &meta,
								  unsigned depth) -> bool {
		if (depth > 16u)
		{
			return true;
		}
		::std::byte const *ptr{mf.data()};
		::std::size_t const sz{mf.size()};
		::std::string_view const dpath{arena.intern_string(mf.path())};
		auto const kind{::fast_ld::core::classify_input_bytes(ptr, sz)};

		if (kind == ::fast_ld::core::input_magic_kind::elf_object_or_dso)
		{
			auto const *u{reinterpret_cast<::std::uint8_t const *>(ptr)};
			bool const isbe{u[5] == ELFDATA2MSB_V};
			::std::uint16_t const etype{
				isbe ? ::fast_ld::core::read_be<::std::uint16_t>(u + 16u)
					 : ::fast_ld::core::read_le<::std::uint16_t>(u + 16u)};
			if (etype == ET_DYN_V)
			{
				for (::std::string_view sp : seen_dso_paths)
				{
					if (sp == dpath)
					{
						if (!meta.as_needed)
						{
							for (auto &it : loaded_items)
							{
								if (it.is_dso && it.display_path == dpath)
								{
									it.as_needed = false;
								}
							}
						}
						return true;
					}
				}
				seen_dso_paths.push_back(dpath);
				owned_files.push_back(::std::move(mf));
				loaded_items.push_back(raw_loaded_item{
					dpath, {}, ptr, sz, next_priority++, false, meta.as_needed, false, true});
			}
			else
			{
				owned_files.push_back(::std::move(mf));
				loaded_items.push_back(raw_loaded_item{
					dpath, {}, ptr, sz, next_priority++, meta.in_start_lib, false, false, false});
			}
			return true;
		}

		if (kind == ::fast_ld::core::input_magic_kind::llvm_bitcode)
		{
			owned_files.push_back(::std::move(mf));
			loaded_items.push_back(raw_loaded_item{
				dpath, {}, ptr, sz, next_priority++, meta.in_start_lib, false, true, false});
			return true;
		}

		if (kind == ::fast_ld::core::input_magic_kind::archive ||
			kind == ::fast_ld::core::input_magic_kind::thin_archive)
		{
			if (!meta.whole_archive)
			{
				for (::std::string_view ap : seen_lazy_archive_paths)
				{
					if (ap == dpath)
					{
						return true;
					}
				}
				seen_lazy_archive_paths.push_back(dpath);
			}
			owned_files.push_back(::std::move(mf));
			::fast_ld::core::fld_vec<::fast_ld::core::archive_member_slice> members{};
			if (!::fast_ld::core::parse_archive_members(ptr, sz, arena, members))
			{
				diag.code = errc::corrupted_object;
				diag.message = ::fast_io::concat_fast_io("fast_ld: corrupted archive ", dpath);
				return false;
			}
			auto const [ar_dir, _]{::fast_ld::core::split_parent_and_filename(dpath)};
			for (auto const &mem : members)
			{
				::std::byte const *mptr{mem.data};
				::std::size_t msz{mem.size};
				::std::string_view mfile_path{dpath};
				::std::uint64_t m_ar_off{(!mem.is_thin_external && mptr >= ptr) ? static_cast<::std::uint64_t>(mptr - ptr) : 0ULL};
				if (mem.is_thin_external)
				{
					auto const ext_path{
						(!mem.name.empty() && mem.name[0] == '/')
							? ::fast_io::concat_fast_io(mem.name)
							: ::fast_io::concat_fast_io(ar_dir, "/", mem.name)};
#if defined(__cpp_exceptions)
					try
#endif
					{
						::fast_ld::core::mapped_input_file emf{
							::std::string_view{ext_path.data(), ext_path.size()}};
						mptr = emf.data();
						msz = emf.size();
						mfile_path = arena.intern_string(emf.path());
						m_ar_off = 0ULL;
						owned_files.push_back(::std::move(emf));
					}
#if defined(__cpp_exceptions)
					catch (::fast_io::error)
					{
						diag.code = errc::file_not_found;
						diag.message = ::fast_io::concat_fast_io("fast_ld: missing thin archive member ", ext_path);
						return false;
					}
#endif
				}
				auto const mkind{::fast_ld::core::classify_input_bytes(mptr, msz)};
				if (mkind == ::fast_ld::core::input_magic_kind::elf_object_or_dso)
				{
					loaded_items.push_back(raw_loaded_item{
						mfile_path, arena.intern_string(mem.name), mptr, msz, next_priority++,
						!meta.whole_archive, false, false, false, m_ar_off});
				}
				else if (mkind == ::fast_ld::core::input_magic_kind::llvm_bitcode)
				{
					loaded_items.push_back(raw_loaded_item{
						mfile_path, arena.intern_string(mem.name), mptr, msz, next_priority++,
						!meta.whole_archive, false, true, false, m_ar_off});
				}
			}
			return true;
		}

		if (kind == ::fast_ld::core::input_magic_kind::text_linker_script)
		{
			::std::string_view const txt{reinterpret_cast<char const *>(ptr), sz};
			owned_files.push_back(::std::move(mf));
			parsed_linker_script sub_script{};
			parse_linker_script_text(txt, sub_script, false);
			for (::std::string_view sd : sub_script.search_dirs)
			{
				lib_cache.add_directory(sd);
			}
			if (!sub_script.entry_symbol.empty() && merged_script.entry_symbol.empty())
			{
				merged_script.entry_symbol = sub_script.entry_symbol;
			}
			if (sub_script.has_sections_block)
			{
				merged_script.has_sections_block = true;
				for (auto &mr : sub_script.memory_regions)
				{
					merged_script.memory_regions.push_back(::std::move(mr));
				}
				for (auto &sc : sub_script.sections_cmds)
				{
					merged_script.sections_cmds.push_back(::std::move(sc));
				}
			}
			for (auto &ga : sub_script.global_assignments)
			{
				merged_script.global_assignments.push_back(::std::move(ga));
			}

			auto const [script_dir, _]{::fast_ld::core::split_parent_and_filename(dpath)};
			for (auto const &sinp : sub_script.inputs)
			{
				elf_cli_input sub_meta{
					sinp.path_or_lib,
					sinp.is_lib_flag,
					meta.as_needed || sinp.as_needed,
					meta.whole_archive,
					meta.static_mode,
					false};
				if (sinp.is_lib_flag)
				{
					::fast_ld::core::mapped_input_file sub_mf{};
					auto const so_nm{::fast_io::concat_fast_io("lib", sinp.path_or_lib, ".so")};
					auto const ar_nm{::fast_io::concat_fast_io("lib", sinp.path_or_lib, ".a")};
					::std::string_view cands[2]{
						{so_nm.data(), so_nm.size()},
						{ar_nm.data(), ar_nm.size()}};
					bool const ok{sub_meta.static_mode
									  ? lib_cache.try_open_candidates(cands + 1, 1u, sub_mf)
									  : lib_cache.try_open_candidates(cands, 2u, sub_mf)};
					if (!ok)
					{
						diag.code = errc::file_not_found;
						diag.message = ::fast_io::concat_fast_io("fast_ld: cannot find -l", sinp.path_or_lib);
						return false;
					}
					if (!self(self, ::std::move(sub_mf), sub_meta, depth + 1u))
					{
						return false;
					}
				}
				else
				{
					::fast_ld::core::mapped_input_file sub_mf{};
					bool opened{};
					auto try_open_direct_no_throw_miss = [&](::std::string_view path_sv) noexcept -> bool {
#if !defined(_WIN32)
						if (path_sv.size() < 512u) [[likely]]
						{
							char pbuf[512];
							__builtin_memcpy(pbuf, path_sv.data(), path_sv.size());
							pbuf[path_sv.size()] = '\0';
							if (::access(pbuf, R_OK) != 0)
							{
								return false;
							}
						}
#endif
#if defined(__cpp_exceptions)
						try
#endif
						{
							sub_mf = ::fast_ld::core::mapped_input_file{path_sv};
							return true;
						}
#if defined(__cpp_exceptions)
						catch (::fast_io::error)
						{
							return false;
						}
#endif
					};
					// 1) If starts with `/` and `--sysroot` is set, try `<sysroot><path>` first:
					if (!cfg.sysroot.empty() && sinp.path_or_lib.starts_with("/"))
					{
						auto const sr_p{::fast_io::concat_fast_io(cfg.sysroot, sinp.path_or_lib)};
						opened = try_open_direct_no_throw_miss(::std::string_view{sr_p.data(), sr_p.size()});
					}
					// 2) Try relative to script's parent directory if bare filename:
					if (!opened && sinp.path_or_lib.find('/') == ::std::string_view::npos)
					{
						auto const rel_p{::fast_io::concat_fast_io(script_dir, "/", sinp.path_or_lib)};
						opened = try_open_direct_no_throw_miss(::std::string_view{rel_p.data(), rel_p.size()});
					}
					// 3) Try direct path:
					if (!opened)
					{
						opened = try_open_direct_no_throw_miss(sinp.path_or_lib);
					}
					// 4) Try `-L` search cache:
					if (!opened)
					{
						::std::string_view cands[1]{sinp.path_or_lib};
						opened = lib_cache.try_open_candidates(cands, 1u, sub_mf);
					}
					if (!opened)
					{
						diag.code = errc::file_not_found;
						diag.message = ::fast_io::concat_fast_io(
							"fast_ld: cannot open script-referenced input: ", sinp.path_or_lib);
						return false;
					}
					if (!self(self, ::std::move(sub_mf), sub_meta, depth + 1u))
					{
						return false;
					}
				}
			}
			return true;
		}

		diag.code = errc::corrupted_object;
		diag.message = ::fast_io::concat_fast_io("fast_ld: unrecognized input file format: ", dpath);
		return false;
	};

	// Open all CLI positional files & `-l` libraries in PARALLEL across `linker_thread_pool`!
	for (auto const &sinp : merged_script.inputs)
	{
		cfg.inputs.push_back(elf_cli_input{sinp.path_or_lib, sinp.is_lib_flag, sinp.as_needed, false, cfg.is_static, false});
	}

	// Mark redundant duplicate `-l<lib>` CLI flags (e.g. `-lgcc_s -lgcc -lc -lgcc_s -lgcc`) so we don't repeat 25-dir `-L` probes!
	::fast_ld::core::fld_vec<::std::uint8_t> skip_dup_cli_lib(cfg.inputs.size(), 0u);
	for (::std::size_t idx{}; idx != cfg.inputs.size(); ++idx)
	{
		if (skip_dup_cli_lib[idx] != 0u)
		{
			continue;
		}
		auto const &inp{cfg.inputs[idx]};
		if (!inp.is_lib_flag || inp.whole_archive)
		{
			continue;
		}
		for (::std::size_t prev{}; prev < idx; ++prev)
		{
			auto const &pinp{cfg.inputs[prev]};
			if (pinp.is_lib_flag && !pinp.whole_archive && pinp.static_mode == inp.static_mode &&
				pinp.value == inp.value && (!pinp.as_needed || inp.as_needed))
			{
				skip_dup_cli_lib[idx] = 1u;
				break;
			}
		}
	}

	::fast_ld::core::fld_vec<::fast_ld::core::mapped_input_file> preopened_mfs(cfg.inputs.size());
	::std::atomic<::std::size_t> first_open_err{~::std::size_t{0}};
	{
		// Opening a modest number of archives is cheap. Avoid creating a
		// second pool whose workers would sleep throughout the actual link.
		::std::size_t const open_threads{
			cfg.thread_count ? cfg.thread_count : (cfg.inputs.size() <= 128u ? 1u : ::std::min<::std::size_t>(16u, ::fast_io::details::scheduler_os::cached_hardware_topology().logical_cpus))};
		::fast_ld::core::linker_thread_pool open_pool{open_threads};
		open_pool.parallel_for_index(cfg.inputs.size(), [&](::std::size_t idx, ::std::size_t) noexcept {
			if (skip_dup_cli_lib[idx] != 0u || first_open_err.load(::std::memory_order_relaxed) <= idx)
			{
				return;
			}
			auto const &inp{cfg.inputs[idx]};
			::fast_ld::core::mapped_input_file mf{};
			bool ok{};
			if (inp.is_lib_flag)
			{
				if (inp.value.starts_with(":"))
				{
					::std::string_view const exact{inp.value.substr(1u)};
					::std::string_view cands[1]{exact};
					ok = lib_cache.try_open_candidates(cands, 1u, mf);
				}
				else
				{
					auto const so_nm{::fast_io::concat_fast_io("lib", inp.value, ".so")};
					auto const ar_nm{::fast_io::concat_fast_io("lib", inp.value, ".a")};
					::std::string_view cands[2]{
						{so_nm.data(), so_nm.size()},
						{ar_nm.data(), ar_nm.size()}};
					ok = inp.static_mode
							 ? lib_cache.try_open_candidates(cands + 1, 1u, mf)
							 : lib_cache.try_open_candidates(cands, 2u, mf);
				}
			}
			else
			{
#if defined(__cpp_exceptions)
				try
#endif
				{
					mf = ::fast_ld::core::mapped_input_file{inp.value};
					ok = true;
				}
#if defined(__cpp_exceptions)
				catch (::fast_io::error)
				{
					ok = false;
				}
#endif
			}
			if (ok)
			{
				preopened_mfs[idx] = ::std::move(mf);
			}
			else
			{
				::std::size_t cur{first_open_err.load(::std::memory_order_relaxed)};
				while (idx < cur && !first_open_err.compare_exchange_weak(
										cur, idx, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
				{
				}
			}
		});
	}
	if (::std::size_t const bad_idx{first_open_err.load(::std::memory_order_relaxed)}; bad_idx < cfg.inputs.size())
	{
		auto const &inp{cfg.inputs[bad_idx]};
		diag.code = errc::file_not_found;
		diag.message = inp.is_lib_flag
						   ? ::fast_io::concat_fast_io("fast_ld: cannot find -l", inp.value)
						   : ::fast_io::concat_fast_io("fast_ld: cannot open file: ", inp.value);
		return diag.code;
	}

	for (::std::size_t idx{}; idx != cfg.inputs.size(); ++idx)
	{
		if (skip_dup_cli_lib[idx] != 0u)
		{
			continue;
		}
		if (!ingest_mapped_file(ingest_mapped_file, ::std::move(preopened_mfs[idx]), cfg.inputs[idx], 0u))
		{
			return diag.code;
		}
	}

	if (loaded_items.empty())
	{
		diag.code = errc::invalid_argument;
		diag.message = ::fast_io::concat_fast_io("fast_ld: no input files");
		return diag.code;
	}

	// Auto-detect `(target, osabi)` from first ELF input or LLVM bitcode triple when `-m` was omitted!
	if (cfg.target == elf_machine_target::auto_detect)
	{
		for (auto const &it : loaded_items)
		{
			if (!it.is_bitcode)
			{
				auto const [det_t, det_abi]{detect_elf_target_from_bytes(it.data, it.size)};
				if (det_t != elf_machine_target::auto_detect)
				{
					cfg.target = det_t;
					if (det_abi == elf_osabi_kind::freebsd)
					{
						cfg.osabi = det_abi;
					}
					break;
				}
			}
		}
		if (cfg.target == elf_machine_target::auto_detect)
		{
			for (auto const &it : loaded_items)
			{
				if (it.is_bitcode)
				{
					::fast_ld::lto::bitcode_module_info probe{};
					if (::fast_ld::lto::inspect_bitcode_module(
							it.data, it.size, it.display_path, arena, probe, diag, cfg.lto.explicit_liblto_path))
					{
						cfg.target = infer_target_from_triple(probe.target_triple);
						if (probe.target_triple.find("freebsd") != ::std::string_view::npos)
						{
							cfg.osabi = elf_osabi_kind::freebsd;
						}
					}
					break;
				}
			}
		}
		if (cfg.target == elf_machine_target::auto_detect)
		{
			cfg.target = elf_machine_target::x86_64;
		}
	}

	cfg.perf_open_done_ns = now_ns();
	bool ok{};
	switch (cfg.target)
	{
	case elf_machine_target::x86_64:
		ok = run_elf_target_x86_64(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::i386:
		ok = run_elf_target_i386(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::arm64:
		ok = run_elf_target_arm64(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::arm64be:
		ok = run_elf_target_arm64be(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::arm32:
		ok = run_elf_target_arm32(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::arm32be:
		ok = run_elf_target_arm32be(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::riscv64:
		ok = run_elf_target_riscv64(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::riscv64be:
		ok = run_elf_target_riscv64be(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::riscv32:
		ok = run_elf_target_riscv32(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::riscv32be:
		ok = run_elf_target_riscv32be(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::loongarch64:
		ok = run_elf_target_loongarch64(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::loongarch32:
		ok = run_elf_target_loongarch32(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::ppc64v2:
		ok = run_elf_target_ppc64v2(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::ppc64v1:
		ok = run_elf_target_ppc64v1(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::ppc32:
		ok = run_elf_target_ppc32(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::s390x:
		ok = run_elf_target_s390x(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::sparc64:
		ok = run_elf_target_sparc64(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::m68k:
		ok = run_elf_target_m68k(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::sh4:
		ok = run_elf_target_sh4(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::sh4be:
		ok = run_elf_target_sh4be(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::alpha:
		ok = run_elf_target_alpha(cfg, arena, owned_files, merged_script, loaded_items, diag);
		break;
	case elf_machine_target::auto_detect:
	default:
		diag.code = errc::unsupported_target;
		diag.message = ::fast_io::concat_fast_io("fast_ld: unsupported ELF target");
		return diag.code;
	}

	return ok ? errc::ok : (diag.code == errc::ok ? errc::internal_error : diag.code);
}

} // namespace fast_ld::elf
