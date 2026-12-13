#pragma once

#include <cstddef>
#include <string_view>

#include "aout/aout_linker.h"
#include "coff/coff_linker.h"
#include "core/arena_pool.h"
#include "core/concurrent_symtab.h"
#include "core/endian_simd.h"
#include "core/hash_buildid.h"
#include "core/input_engine.h"
#include "core/output_engine.h"
#include "elf/elf_linker.h"
#include "lto/lto_engine.h"
#include "macho/macho_linker.h"
#include "version.h"
#include "wasm/wasm_linker.h"

namespace fast_ld
{

/// @brief Infers the linker flavor from `argv[0]` basename (`fld`, `ld.fld`, `ld64.fld`, `wasm-ld`, `lld-link`, `fld-link`),
///        explicit `-flavor gnu|darwin|link|wasm`, or first positional object magic!
[[nodiscard]] inline flavor detect_driver_flavor(
	::std::string_view argv0,
	::std::string_view const *args,
	::std::size_t num_args,
	::std::size_t &out_consumed_prefix) noexcept
{
	out_consumed_prefix = 0u;
	if (num_args >= 2u && (args[0] == "-flavor" || args[0] == "--flavor"))
	{
		out_consumed_prefix = 2u;
		::std::string_view const fl{args[1]};
		if (fl == "gnu" || fl == "elf")
		{
			return flavor::elf;
		}
		if (fl == "darwin" || fl == "macho" || fl == "ld64")
		{
			return flavor::macho;
		}
		if (fl == "link" || fl == "coff" || fl == "pe")
		{
			return flavor::coff;
		}
		if (fl == "wasm")
		{
			return flavor::wasm;
		}
		if (fl == "aout" || fl == "a.out")
		{
			return flavor::aout;
		}
	}

	auto const [_, base_raw]{core::split_parent_and_filename(argv0)};
	::std::string_view base{base_raw};
	if (base.size() > 4u && (base.ends_with(".exe") || base.ends_with(".EXE")))
	{
		base.remove_suffix(4u);
	}

	if (base.find("wasm-ld") != ::std::string_view::npos || base.find("wasm_ld") != ::std::string_view::npos)
	{
		return flavor::wasm;
	}
	if (base.find("ld64") != ::std::string_view::npos || base.find("darwin") != ::std::string_view::npos)
	{
		return flavor::macho;
	}
	if (base.find("lld-link") != ::std::string_view::npos || base.find("fld-link") != ::std::string_view::npos ||
		base == "link")
	{
		return flavor::coff;
	}
	if (base.find("aout") != ::std::string_view::npos || base.find("a.out") != ::std::string_view::npos)
	{
		return flavor::aout;
	}

	// Check CLI flags for unmistakable format-specific options (`/OUT:`, `-arch x86_64|arm64 -platform_version`, `-mwasm32`, `a.out`):
	for (::std::size_t i{}; i != num_args; ++i)
	{
		::std::string_view const a{args[i]};
		if (a.starts_with("/OUT:") || a.starts_with("/out:") || a.starts_with("/SUBSYSTEM:") ||
			a.starts_with("/subsystem:") || a.starts_with("/MACHINE:") || a.starts_with("/machine:"))
		{
			return flavor::coff;
		}
		if (a == "-platform_version" || a == "-macosx_version_min" || a == "-dylib" || a == "-adhoc_codesign")
		{
			return flavor::macho;
		}
		if (a == "-mwasm32" || a == "-mwasm64" || a == "--no-entry" || a == "--export-table")
		{
			return flavor::wasm;
		}
		if (a == "-qmagic" || a == "--qmagic" || a.starts_with("--oformat=a.out") ||
			a == "-mi386linux" || a == "-mi386bsd" || a == "-mm68kaout" || a == "-msparcaout" ||
			(a == "-m" && i + 1u < num_args &&
			 (args[i + 1u] == "i386linux" || args[i + 1u] == "i386bsd" || args[i + 1u] == "m68kaout" || args[i + 1u] == "sparcaout")))
		{
			return flavor::aout;
		}
	}

	return flavor::elf;
}

/// @brief Unified C++23 library entry point dispatching to the parallel ELF, Mach-O, PE/COFF, WebAssembly, or UNIX `a.out` linker!
[[nodiscard]] inline errc link(
	flavor fl,
	::std::string_view const *args,
	::std::size_t num_args,
	link_diagnostic &diag) noexcept
{
	switch (fl)
	{
	case flavor::wasm:
		return wasm::link_wasm_invocation(args, num_args, diag);
	case flavor::coff:
		return coff::link_coff_invocation(args, num_args, diag);
	case flavor::macho:
		return macho::link_macho_invocation(args, num_args, diag);
	case flavor::aout:
		return aout::link_aout_invocation(args, num_args, diag);
	case flavor::elf:
	case flavor::auto_detect:
	default:
		return elf::link_elf_invocation(args, num_args, diag);
	}
}

} // namespace fast_ld
