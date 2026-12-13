#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../core/hash_buildid.h"
#include "../core/input_engine.h"
#include "../lto/lto_engine.h"
#include "../version.h"
#include "elf_types.h"
#include "linker_script.h"

namespace fast_ld::elf
{

enum class elf_output_kind : ::std::uint_least8_t
{
	pde_exec = 0,   // `-no-pie` (`ET_EXEC`)
	pie_exec = 1,   // `-pie` (`ET_DYN` + `DF_1_PIE`)
	shared_lib = 2, // `-shared` (`ET_DYN`)
	relocatable = 3 // `-r` (`ET_REL`)
};

enum class elf_hash_style : ::std::uint_least8_t
{
	gnu_only = 1,
	sysv_only = 2,
	both = 3
};

enum class elf_icf_mode : ::std::uint_least8_t
{
	none = 0,
	safe = 1,
	all = 2
};

struct elf_cli_input
{
	::std::string_view value{};
	bool is_lib_flag{};   // `-lfoo` or `-l:libfoo.a`
	bool as_needed{};     // `--as-needed` state at point of input
	bool whole_archive{}; // `--whole-archive` state at point of input
	bool static_mode{};   // `-Bstatic` state at point of input
	bool in_start_lib{};  // `--start-lib ... --end-lib` lazy `.o` mode
};

struct elf_defsym_entry
{
	::std::string_view name{};
	::std::string_view target_or_literal{};
};

struct elf_link_config
{
	elf_machine_target target{elf_machine_target::auto_detect};
	elf_osabi_kind osabi{elf_osabi_kind::sysv_or_linux};
	elf_output_kind output_kind{elf_output_kind::pie_exec};
	bool output_kind_explicit{};
	bool is_static{};

	::std::string_view output_path{"a.out"};
	::std::string_view entry_symbol{};
	::std::string_view dynamic_linker{};
	bool no_dynamic_linker{};
	::std::string_view soname{};
	::std::string_view sysroot{};
	::std::string_view map_file_path{};

	::fast_ld::core::fld_vec<::std::string_view> library_paths{};
	::fast_ld::core::fld_vec<::std::string_view> rpaths{};
	::fast_ld::core::fld_vec<elf_cli_input> inputs{};
	::fast_ld::core::fld_vec<::std::string_view> linker_scripts{};
	::fast_ld::core::fld_vec<::std::string_view> version_scripts{};
	::fast_ld::core::fld_vec<::std::string_view> dynamic_lists{};
	::fast_ld::core::fld_vec<::std::string_view> force_undefined{};
	::fast_ld::core::fld_vec<::std::string_view> wrap_symbols{};
	::fast_ld::core::fld_vec<elf_defsym_entry> defsyms{};

	bool gc_sections{};
	elf_icf_mode icf{elf_icf_mode::none};
	bool strip_all{};
	bool strip_debug{};
	bool eh_frame_hdr{true};
	bool export_dynamic{};
	bool bsymbolic{};
	bool bsymbolic_functions{};
	bool enable_new_dtags{true};
	bool z_relro{true};
	bool z_now{};
	bool z_execstack{};
	bool z_nodelete{};
	bool z_interpose{};
	bool allow_shlib_undefined{true};
	bool allow_multiple_definition{};
	bool fatal_warnings{};
	bool print_version_only{};
	bool print_help_only{};
	bool print_perf{};
	::std::uint64_t perf_start_ns{};
	::std::uint64_t perf_open_done_ns{};

	::std::uint64_t image_base_override{};
	bool has_image_base_override{};
	::std::uint64_t text_segment_override{};
	bool has_text_segment_override{};
	::std::uint64_t max_page_size_override{};
	::std::uint64_t stack_size{};

	elf_hash_style hash_style{elf_hash_style::gnu_only};
	::fast_ld::core::build_id_kind build_id{::fast_ld::core::build_id_kind::none};
	::fast_ld::core::fld_vec<::std::byte> custom_build_id_bytes{};

	::std::size_t thread_count{};
	::fast_ld::lto::lto_options lto{};
};

namespace cmdline_detail
{

[[nodiscard]] inline bool parse_u64_arg(::std::string_view sv, ::std::uint64_t &out) noexcept
{
	return script_detail::parse_uint_literal(sv, out);
}

[[nodiscard]] inline constexpr int hex_nibble(char c) noexcept
{
	if (c >= '0' && c <= '9')
	{
		return c - '0';
	}
	if (c >= 'a' && c <= 'f')
	{
		return c - 'a' + 10;
	}
	if (c >= 'A' && c <= 'F')
	{
		return c - 'A' + 10;
	}
	return -1;
}

inline void parse_build_id_value(::std::string_view val, elf_link_config &cfg)
{
	if (val.empty() || val == "fast" || val == "tree")
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::fast;
	}
	else if (val == "blake3")
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::blake3;
	}
	else if (val == "sha256")
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::sha256;
	}
	else if (val == "sha1")
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::sha1;
	}
	else if (val == "md5")
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::md5;
	}
	else if (val == "uuid")
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::uuid;
	}
	else if (val == "none")
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::none;
	}
	else if (val.starts_with("0x") || val.starts_with("0X"))
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::hex_custom;
		cfg.custom_build_id_bytes.clear();
		val.remove_prefix(2u);
		for (::std::size_t i{}; i + 1u < val.size(); i += 2u)
		{
			int const hi{hex_nibble(val[i])};
			int const lo{hex_nibble(val[i + 1u])};
			if (hi >= 0 && lo >= 0)
			{
				cfg.custom_build_id_bytes.push_back(static_cast<::std::byte>((hi << 4) | lo));
			}
		}
	}
	else
	{
		cfg.build_id = ::fast_ld::core::build_id_kind::fast;
	}
}

inline void apply_plugin_opt(::std::string_view opt, elf_link_config &cfg)
{
	cfg.lto.plugin_opts.push_back(opt);
	if (opt == "thinlto-index-only")
	{
		cfg.lto.thinlto_index_only = true;
	}
	else if (opt.starts_with("thinlto-index-only="))
	{
		cfg.lto.thinlto_index_only = true;
		cfg.lto.thinlto_index_only_rsp = opt.substr(19u);
	}
	else if (opt.starts_with("cache-dir="))
	{
		cfg.lto.thinlto_cache_dir = opt.substr(10u);
	}
	else if (opt.starts_with("mcpu="))
	{
		cfg.lto.cpu = opt.substr(5u);
	}
	else if (opt.starts_with("jobs="))
	{
		::std::uint64_t j{};
		if (parse_u64_arg(opt.substr(5u), j))
		{
			cfg.lto.thinlto_jobs = static_cast<::std::uint32_t>(j);
		}
	}
	else if (opt.starts_with("thinlto-prefix-replace="))
	{
		::std::string_view const rest{opt.substr(23u)};
		auto const semi{rest.find(';')};
		if (semi != ::std::string_view::npos)
		{
			cfg.lto.thinlto_prefix_old = rest.substr(0u, semi);
			cfg.lto.thinlto_prefix_new = rest.substr(semi + 1u);
		}
	}
	else if (opt.starts_with("thinlto-object-suffix-replace="))
	{
		::std::string_view const rest{opt.substr(30u)};
		auto const semi{rest.find(';')};
		if (semi != ::std::string_view::npos)
		{
			cfg.lto.thinlto_obj_suffix_old = rest.substr(0u, semi);
			cfg.lto.thinlto_obj_suffix_new = rest.substr(semi + 1u);
		}
	}
}

} // namespace cmdline_detail

[[nodiscard]] inline bool parse_elf_command_line(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	::fast_ld::core::concurrent_bump_arena &arena,
	elf_link_config &cfg,
	link_diagnostic &diag)
{
	::fast_ld::core::fld_vec<::std::string_view> args{};
	::fast_ld::core::expand_response_arguments(raw_args, num_raw_args, arena, args);

	bool cur_as_needed{};
	bool cur_whole_archive{};
	bool cur_bstatic{};
	bool cur_start_lib{};

	auto consume_val = [&](::std::size_t &i, ::std::string_view cur, ::std::string_view prefix, ::std::string_view &out) -> bool {
		if (cur == prefix)
		{
			if (i + 1u >= args.size())
			{
				diag.code = errc::invalid_argument;
				diag.message = ::fast_io::concat_fast_io("fast_ld: missing argument after ", prefix);
				return false;
			}
			out = args[++i];
			return true;
		}
		if (cur.size() > prefix.size() && cur.starts_with(prefix) && cur[prefix.size()] == '=')
		{
			out = cur.substr(prefix.size() + 1u);
			return true;
		}
		return false;
	};

	auto normalize_dash = [](::std::string_view a) noexcept -> ::std::string_view {
		if (a.starts_with("--") && a.size() > 2u)
		{
			return a;
		}
		return a;
	};

	for (::std::size_t i{}; i < args.size(); ++i)
	{
		::std::string_view const arg{normalize_dash(args[i])};
		if (arg.empty())
		{
			continue;
		}

		if (arg == "-v" || arg == "-V" || arg == "--version")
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
		if (arg == "-o" || arg == "--output")
		{
			if (i + 1u >= args.size())
			{
				diag.code = errc::invalid_argument;
				diag.message = ::fast_io::concat_fast_io("fast_ld: missing argument for -o");
				return false;
			}
			cfg.output_path = args[++i];
			continue;
		}
		if (arg.starts_with("-o") && arg.size() > 2u && !arg.starts_with("-O"))
		{
			if (arg.starts_with("--output="))
			{
				cfg.output_path = arg.substr(9u);
			}
			else
			{
				cfg.output_path = arg.substr(2u);
			}
			continue;
		}
		if (arg.starts_with("--output="))
		{
			cfg.output_path = arg.substr(9u);
			continue;
		}

		if (arg == "-m")
		{
			if (i + 1u >= args.size())
			{
				diag.code = errc::invalid_argument;
				diag.message = ::fast_io::concat_fast_io("fast_ld: missing argument for -m");
				return false;
			}
			auto const [tgt, abi]{parse_emulation_name(args[++i])};
			if (tgt != elf_machine_target::auto_detect)
			{
				cfg.target = tgt;
				cfg.osabi = abi;
			}
			continue;
		}
		if (arg.starts_with("-m") && arg != "-mllvm" && !arg.starts_with("-mllvm="))
		{
			auto const [tgt, abi]{parse_emulation_name(arg.substr(2u))};
			if (tgt != elf_machine_target::auto_detect)
			{
				cfg.target = tgt;
				cfg.osabi = abi;
				continue;
			}
		}

		if (arg == "-shared" || arg == "--shared" || arg == "-Bshareable")
		{
			cfg.output_kind = elf_output_kind::shared_lib;
			cfg.output_kind_explicit = true;
			continue;
		}
		if (arg == "-pie" || arg == "--pie" || arg == "--pic-executable")
		{
			cfg.output_kind = elf_output_kind::pie_exec;
			cfg.output_kind_explicit = true;
			continue;
		}
		if (arg == "-no-pie" || arg == "--no-pie" || arg == "-nopie")
		{
			cfg.output_kind = elf_output_kind::pde_exec;
			cfg.output_kind_explicit = true;
			continue;
		}
		if (arg == "-r" || arg == "--relocatable" || arg == "-i")
		{
			cfg.output_kind = elf_output_kind::relocatable;
			cfg.output_kind_explicit = true;
			continue;
		}
		if (arg == "-static" || arg == "--static")
		{
			cfg.is_static = true;
			cur_bstatic = true;
			if (!cfg.output_kind_explicit)
			{
				cfg.output_kind = elf_output_kind::pde_exec;
			}
			continue;
		}
		if (arg == "-Bstatic" || arg == "-dn" || arg == "-non_shared")
		{
			cur_bstatic = true;
			continue;
		}
		if (arg == "-Bdynamic" || arg == "-dy" || arg == "-call_shared")
		{
			cur_bstatic = false;
			continue;
		}
		if (arg == "--as-needed" || arg == "-as-needed")
		{
			cur_as_needed = true;
			continue;
		}
		if (arg == "--no-as-needed" || arg == "-no-as-needed")
		{
			cur_as_needed = false;
			continue;
		}
		if (arg == "--whole-archive" || arg == "-whole-archive")
		{
			cur_whole_archive = true;
			continue;
		}
		if (arg == "--no-whole-archive" || arg == "-no-whole-archive")
		{
			cur_whole_archive = false;
			continue;
		}
		if (arg == "--start-group" || arg == "-(" || arg == "--end-group" || arg == "-)")
		{
			// Parallel lazy archive symbol resolution handles arbitrary mutual archive cycles automatically!
			continue;
		}
		if (arg == "--start-lib")
		{
			cur_start_lib = true;
			continue;
		}
		if (arg == "--end-lib")
		{
			cur_start_lib = false;
			continue;
		}

		if (arg == "-L" || arg == "--library-path")
		{
			if (i + 1u < args.size())
			{
				cfg.library_paths.push_back(args[++i]);
			}
			continue;
		}
		if (arg.starts_with("-L") && arg.size() > 2u)
		{
			cfg.library_paths.push_back(arg.substr(2u));
			continue;
		}
		if (arg.starts_with("--library-path="))
		{
			cfg.library_paths.push_back(arg.substr(15u));
			continue;
		}

		if (arg == "-l" || arg == "--library")
		{
			if (i + 1u < args.size())
			{
				cfg.inputs.push_back(elf_cli_input{args[++i], true, cur_as_needed, cur_whole_archive, cur_bstatic, cur_start_lib});
			}
			continue;
		}
		if (arg.starts_with("-l") && arg.size() > 2u)
		{
			cfg.inputs.push_back(elf_cli_input{arg.substr(2u), true, cur_as_needed, cur_whole_archive, cur_bstatic, cur_start_lib});
			continue;
		}
		if (arg.starts_with("--library="))
		{
			cfg.inputs.push_back(elf_cli_input{arg.substr(10u), true, cur_as_needed, cur_whole_archive, cur_bstatic, cur_start_lib});
			continue;
		}

		if (consume_val(i, arg, "-e", val) || consume_val(i, arg, "--entry", val))
		{
			cfg.entry_symbol = val;
			continue;
		}
		if (arg.starts_with("-e") && arg.size() > 2u && !arg.starts_with("-eh") && !arg.starts_with("-export"))
		{
			cfg.entry_symbol = arg.substr(2u);
			continue;
		}

		if (consume_val(i, arg, "-I", val) || consume_val(i, arg, "-dynamic-linker", val) ||
			consume_val(i, arg, "--dynamic-linker", val))
		{
			cfg.dynamic_linker = val;
			continue;
		}
		if (arg == "--no-dynamic-linker" || arg == "-no-dynamic-linker")
		{
			cfg.no_dynamic_linker = true;
			continue;
		}

		if (consume_val(i, arg, "-soname", val) || consume_val(i, arg, "--soname", val) ||
			consume_val(i, arg, "-h", val))
		{
			cfg.soname = val;
			continue;
		}
		if (consume_val(i, arg, "-rpath", val) || consume_val(i, arg, "--rpath", val) ||
			consume_val(i, arg, "-R", val))
		{
			cfg.rpaths.push_back(val);
			continue;
		}
		if (consume_val(i, arg, "--sysroot", val))
		{
			cfg.sysroot = val;
			continue;
		}
		if (consume_val(i, arg, "-Map", val) || consume_val(i, arg, "--Map", val))
		{
			cfg.map_file_path = val;
			continue;
		}

		if (consume_val(i, arg, "-T", val) || consume_val(i, arg, "--script", val))
		{
			cfg.linker_scripts.push_back(val);
			continue;
		}
		if (arg.starts_with("-T") && arg.size() > 2u && !arg.starts_with("-Tbss") &&
			!arg.starts_with("-Tdata") && !arg.starts_with("-Ttext"))
		{
			cfg.linker_scripts.push_back(arg.substr(2u));
			continue;
		}
		if (consume_val(i, arg, "-Ttext", val) || consume_val(i, arg, "-Ttext-segment", val) ||
			consume_val(i, arg, "--Ttext", val) || consume_val(i, arg, "--section-start=.text", val))
		{
			if (cmdline_detail::parse_u64_arg(val, cfg.text_segment_override))
			{
				cfg.has_text_segment_override = true;
			}
			continue;
		}
		if (consume_val(i, arg, "--image-base", val))
		{
			if (cmdline_detail::parse_u64_arg(val, cfg.image_base_override))
			{
				cfg.has_image_base_override = true;
			}
			continue;
		}
		if (consume_val(i, arg, "--version-script", val))
		{
			cfg.version_scripts.push_back(val);
			continue;
		}
		if (consume_val(i, arg, "--dynamic-list", val))
		{
			cfg.dynamic_lists.push_back(val);
			continue;
		}

		if (consume_val(i, arg, "-u", val) || consume_val(i, arg, "--undefined", val))
		{
			cfg.force_undefined.push_back(val);
			continue;
		}
		if (arg.starts_with("-u") && arg.size() > 2u)
		{
			cfg.force_undefined.push_back(arg.substr(2u));
			continue;
		}
		if (consume_val(i, arg, "--wrap", val) || consume_val(i, arg, "-wrap", val))
		{
			cfg.wrap_symbols.push_back(val);
			continue;
		}
		if (consume_val(i, arg, "--defsym", val) || consume_val(i, arg, "-defsym", val))
		{
			auto const eq{val.find('=')};
			if (eq != ::std::string_view::npos)
			{
				cfg.defsyms.push_back(elf_defsym_entry{val.substr(0u, eq), val.substr(eq + 1u)});
			}
			continue;
		}

		if (arg == "--gc-sections" || arg == "-gc-sections")
		{
			cfg.gc_sections = true;
			continue;
		}
		if (arg == "--no-gc-sections" || arg == "-no-gc-sections")
		{
			cfg.gc_sections = false;
			continue;
		}
		if (consume_val(i, arg, "--icf", val))
		{
			cfg.icf = (val == "all") ? elf_icf_mode::all : (val == "safe" ? elf_icf_mode::safe : elf_icf_mode::none);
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
		if (arg == "--eh-frame-hdr" || arg == "-eh-frame-hdr")
		{
			cfg.eh_frame_hdr = true;
			continue;
		}
		if (arg == "--no-eh-frame-hdr")
		{
			cfg.eh_frame_hdr = false;
			continue;
		}
		if (arg == "-E" || arg == "--export-dynamic" || arg == "-export-dynamic")
		{
			cfg.export_dynamic = true;
			continue;
		}
		if (arg == "--no-export-dynamic")
		{
			cfg.export_dynamic = false;
			continue;
		}
		if (arg == "-Bsymbolic" || arg == "--Bsymbolic")
		{
			cfg.bsymbolic = true;
			continue;
		}
		if (arg == "-Bsymbolic-functions" || arg == "--Bsymbolic-functions")
		{
			cfg.bsymbolic_functions = true;
			continue;
		}
		if (arg == "--enable-new-dtags")
		{
			cfg.enable_new_dtags = true;
			continue;
		}
		if (arg == "--disable-new-dtags")
		{
			cfg.enable_new_dtags = false;
			continue;
		}
		if (arg == "--allow-shlib-undefined")
		{
			cfg.allow_shlib_undefined = true;
			continue;
		}
		if (arg == "--no-allow-shlib-undefined")
		{
			cfg.allow_shlib_undefined = false;
			continue;
		}
		if (arg == "--allow-multiple-definition" || arg == "-zmuldefs")
		{
			cfg.allow_multiple_definition = true;
			continue;
		}
		if (arg == "--fatal-warnings")
		{
			cfg.fatal_warnings = true;
			continue;
		}
		if (arg == "--no-fatal-warnings")
		{
			cfg.fatal_warnings = false;
			continue;
		}

		if (arg == "--build-id")
		{
			cfg.build_id = ::fast_ld::core::build_id_kind::fast;
			continue;
		}
		if (arg.starts_with("--build-id="))
		{
			cmdline_detail::parse_build_id_value(arg.substr(11u), cfg);
			continue;
		}

		if (consume_val(i, arg, "--hash-style", val) || consume_val(i, arg, "-hash-style", val))
		{
			if (val == "gnu")
			{
				cfg.hash_style = elf_hash_style::gnu_only;
			}
			else if (val == "sysv")
			{
				cfg.hash_style = elf_hash_style::sysv_only;
			}
			else if (val == "both")
			{
				cfg.hash_style = elf_hash_style::both;
			}
			continue;
		}

		if (arg == "-z" && i + 1u < args.size())
		{
			val = args[++i];
		}
		else if (arg.starts_with("-z") && arg.size() > 2u)
		{
			val = arg.substr(2u);
		}
		else
		{
			val = {};
		}
		if (!val.empty())
		{
			if (val == "relro")
			{
				cfg.z_relro = true;
			}
			else if (val == "norelro")
			{
				cfg.z_relro = false;
			}
			else if (val == "now")
			{
				cfg.z_now = true;
			}
			else if (val == "lazy")
			{
				cfg.z_now = false;
			}
			else if (val == "execstack")
			{
				cfg.z_execstack = true;
			}
			else if (val == "noexecstack")
			{
				cfg.z_execstack = false;
			}
			else if (val == "nodelete")
			{
				cfg.z_nodelete = true;
			}
			else if (val == "interpose")
			{
				cfg.z_interpose = true;
			}
			else if (val == "muldefs")
			{
				cfg.allow_multiple_definition = true;
			}
			else if (val == "defs" || val == "undefs")
			{
				// Handled via symbol check
			}
			else if (val.starts_with("max-page-size="))
			{
				(void)cmdline_detail::parse_u64_arg(val.substr(14u), cfg.max_page_size_override);
			}
			else if (val.starts_with("stack-size="))
			{
				(void)cmdline_detail::parse_u64_arg(val.substr(11u), cfg.stack_size);
			}
			continue;
		}

		if (arg == "--perf" || arg == "--stats")
		{
			cfg.print_perf = true;
			continue;
		}
		// Thread count flags (`--threads=N`, `--thread-count=N`, `--no-threads`)
		if (arg == "--no-threads")
		{
			cfg.thread_count = 1u;
			continue;
		}
		if (arg == "--threads")
		{
			if (i + 1u < args.size())
			{
				::std::uint64_t n{};
				if (cmdline_detail::parse_u64_arg(args[i + 1u], n))
				{
					cfg.thread_count = static_cast<::std::size_t>(n);
					++i;
				}
			}
			continue;
		}
		if (consume_val(i, arg, "--threads", val) || consume_val(i, arg, "--thread-count", val))
		{
			::std::uint64_t n{};
			if (cmdline_detail::parse_u64_arg(val, n))
			{
				cfg.thread_count = static_cast<::std::size_t>(n);
			}
			continue;
		}

		// LTO / ThinLTO / Plugin flags (Full union of `lld` + GNU `ld` + `fld`)
		if (consume_val(i, arg, "-plugin", val) || consume_val(i, arg, "--plugin", val))
		{
			cfg.lto.plugin_path = val;
			continue;
		}
		if (consume_val(i, arg, "-plugin-opt", val) || consume_val(i, arg, "--plugin-opt", val))
		{
			cmdline_detail::apply_plugin_opt(val, cfg);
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
			if (cmdline_detail::parse_u64_arg(val, j))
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
		if (consume_val(i, arg, "--thinlto-prefix-replace", val))
		{
			cmdline_detail::apply_plugin_opt(
				arena.intern_string(::fast_io::concat_fast_io("thinlto-prefix-replace=", val)), cfg);
			continue;
		}
		if (consume_val(i, arg, "--thinlto-object-suffix-replace", val))
		{
			cmdline_detail::apply_plugin_opt(
				arena.intern_string(::fast_io::concat_fast_io("thinlto-object-suffix-replace=", val)), cfg);
			continue;
		}
		if (consume_val(i, arg, "-mllvm", val) || consume_val(i, arg, "--mllvm", val))
		{
			cfg.lto.mllvm_opts.push_back(val);
			continue;
		}

		// Common compatibility / ignored driver flags (`-EL`, `-EB`, `--eh-frame-hdr`, `-O*`, `--demangle`, `-plugin-opt=...`, `--push-state`/`--pop-state`)
		if (arg == "--push-state" || arg == "--pop-state" || arg == "-EL" || arg == "-EB" ||
			arg == "-Qy" || arg == "--demangle" || arg == "--no-demangle" ||
			arg.starts_with("-O") || arg.starts_with("--color-diagnostics") ||
			arg.starts_with("--compress-debug-sections") || arg.starts_with("--orphan-handling") ||
			arg.starts_with("--dependency-file") || arg.starts_with("-zbti") ||
			arg == "--gdb-index" || arg == "--no-undefined" || arg == "--eh-frame-hdr")
		{
			continue;
		}
		if ((arg == "-Y" || arg == "-assert" || arg == "--exclude-libs" || arg == "-rpath-link" ||
			 arg == "--rpath-link") &&
			i + 1u < args.size())
		{
			++i;
			continue;
		}
		if (arg.starts_with("--exclude-libs=") || arg.starts_with("--rpath-link=") ||
			arg.starts_with("-rpath-link="))
		{
			continue;
		}

		// Unknown `-...` flag: tolerate silently unless obviously malformed, matching driver compatibility
		if (arg[0] == '-')
		{
			continue;
		}

		cfg.inputs.push_back(elf_cli_input{arg, false, cur_as_needed, cur_whole_archive, cur_bstatic, cur_start_lib});
	}

	cfg.lto.pic = (cfg.output_kind == elf_output_kind::pde_exec)
					  ? ::fast_ld::lto::pic_mode::static_non_pic
					  : ::fast_ld::lto::pic_mode::pic_pie_or_shared;
	return true;
}

} // namespace fast_ld::elf
