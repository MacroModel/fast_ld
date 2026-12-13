#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../core/input_engine.h"
#include "../lto/lto_engine.h"
#include "../version.h"

namespace fast_ld::wasm
{

// ============================================================================
// WebAssembly Binary & `linking` v2 Specification Constants
// ============================================================================

inline constexpr ::std::uint8_t WASM_SEC_CUSTOM{0u};
inline constexpr ::std::uint8_t WASM_SEC_TYPE{1u};
inline constexpr ::std::uint8_t WASM_SEC_IMPORT{2u};
inline constexpr ::std::uint8_t WASM_SEC_FUNCTION{3u};
inline constexpr ::std::uint8_t WASM_SEC_TABLE{4u};
inline constexpr ::std::uint8_t WASM_SEC_MEMORY{5u};
inline constexpr ::std::uint8_t WASM_SEC_GLOBAL{6u};
inline constexpr ::std::uint8_t WASM_SEC_EXPORT{7u};
inline constexpr ::std::uint8_t WASM_SEC_START{8u};
inline constexpr ::std::uint8_t WASM_SEC_ELEMENT{9u};
inline constexpr ::std::uint8_t WASM_SEC_CODE{10u};
inline constexpr ::std::uint8_t WASM_SEC_DATA{11u};
inline constexpr ::std::uint8_t WASM_SEC_DATACOUNT{12u};
inline constexpr ::std::uint8_t WASM_SEC_TAG{13u};

inline constexpr ::std::uint8_t WASM_EXT_FUNC{0x00u};
inline constexpr ::std::uint8_t WASM_EXT_TABLE{0x01u};
inline constexpr ::std::uint8_t WASM_EXT_MEMORY{0x02u};
inline constexpr ::std::uint8_t WASM_EXT_GLOBAL{0x03u};
inline constexpr ::std::uint8_t WASM_EXT_TAG{0x04u};

inline constexpr ::std::uint8_t WASM_VAL_I32{0x7Fu};
inline constexpr ::std::uint8_t WASM_VAL_I64{0x7Eu};
inline constexpr ::std::uint8_t WASM_VAL_F32{0x7Du};
inline constexpr ::std::uint8_t WASM_VAL_F64{0x7Cu};
inline constexpr ::std::uint8_t WASM_VAL_V128{0x7Bu};
inline constexpr ::std::uint8_t WASM_VAL_FUNCREF{0x70u};
inline constexpr ::std::uint8_t WASM_VAL_EXTERNREF{0x6Fu};

// `linking` v2 subsection types
inline constexpr ::std::uint8_t WASM_SEGMENT_INFO{5u};
inline constexpr ::std::uint8_t WASM_INIT_FUNCS{6u};
inline constexpr ::std::uint8_t WASM_COMDAT_INFO{7u};
inline constexpr ::std::uint8_t WASM_SYMBOL_TABLE{8u};

// Symbol kinds & flags
inline constexpr ::std::uint8_t WASM_SYMTAB_FUNCTION{0u};
inline constexpr ::std::uint8_t WASM_SYMTAB_DATA{1u};
inline constexpr ::std::uint8_t WASM_SYMTAB_GLOBAL{2u};
inline constexpr ::std::uint8_t WASM_SYMTAB_SECTION{3u};
inline constexpr ::std::uint8_t WASM_SYMTAB_TAG{4u};
inline constexpr ::std::uint8_t WASM_SYMTAB_TABLE{5u};

inline constexpr ::std::uint32_t WASM_SYM_BINDING_WEAK{0x0001u};
inline constexpr ::std::uint32_t WASM_SYM_BINDING_LOCAL{0x0002u};
inline constexpr ::std::uint32_t WASM_SYM_VISIBILITY_HIDDEN{0x0004u};
inline constexpr ::std::uint32_t WASM_SYM_UNDEFINED{0x0010u};
inline constexpr ::std::uint32_t WASM_SYM_EXPORTED{0x0020u};
inline constexpr ::std::uint32_t WASM_SYM_EXPLICIT_NAME{0x0040u};
inline constexpr ::std::uint32_t WASM_SYM_NO_STRIP{0x0080u};
inline constexpr ::std::uint32_t WASM_SYM_TLS{0x0100u};
inline constexpr ::std::uint32_t WASM_SYM_ABSOLUTE{0x0200u};

// Relocation types
inline constexpr ::std::uint8_t R_WASM_FUNCTION_INDEX_LEB{0u};
inline constexpr ::std::uint8_t R_WASM_TABLE_INDEX_SLEB{1u};
inline constexpr ::std::uint8_t R_WASM_TABLE_INDEX_I32{2u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_LEB{3u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_SLEB{4u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_I32{5u};
inline constexpr ::std::uint8_t R_WASM_TYPE_INDEX_LEB{6u};
inline constexpr ::std::uint8_t R_WASM_GLOBAL_INDEX_LEB{7u};
inline constexpr ::std::uint8_t R_WASM_FUNCTION_OFFSET_I32{8u};
inline constexpr ::std::uint8_t R_WASM_SECTION_OFFSET_I32{9u};
inline constexpr ::std::uint8_t R_WASM_TAG_INDEX_LEB{10u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_REL_SLEB{11u};
inline constexpr ::std::uint8_t R_WASM_TABLE_INDEX_REL_SLEB{12u};
inline constexpr ::std::uint8_t R_WASM_GLOBAL_INDEX_I32{13u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_LEB64{14u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_SLEB64{15u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_I64{16u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_REL_SLEB64{17u};
inline constexpr ::std::uint8_t R_WASM_TABLE_INDEX_SLEB64{18u};
inline constexpr ::std::uint8_t R_WASM_TABLE_INDEX_I64{19u};
inline constexpr ::std::uint8_t R_WASM_TABLE_NUMBER_LEB{20u};
inline constexpr ::std::uint8_t R_WASM_FUNCTION_OFFSET_I64{21u};
inline constexpr ::std::uint8_t R_WASM_MEMORY_ADDR_LOCREL_I32{24u};

[[nodiscard]] inline constexpr bool wasm_reloc_has_addend(::std::uint8_t rtype) noexcept
{
	switch (rtype)
	{
	case R_WASM_MEMORY_ADDR_LEB:
	case R_WASM_MEMORY_ADDR_SLEB:
	case R_WASM_MEMORY_ADDR_I32:
	case R_WASM_FUNCTION_OFFSET_I32:
	case R_WASM_SECTION_OFFSET_I32:
	case R_WASM_MEMORY_ADDR_REL_SLEB:
	case R_WASM_MEMORY_ADDR_LEB64:
	case R_WASM_MEMORY_ADDR_SLEB64:
	case R_WASM_MEMORY_ADDR_I64:
	case R_WASM_MEMORY_ADDR_REL_SLEB64:
	case R_WASM_FUNCTION_OFFSET_I64:
	case 22u: // R_WASM_MEMORY_ADDR_TLS_SLEB
	case 23u: // R_WASM_MEMORY_ADDR_TLS_SLEB64
	case R_WASM_MEMORY_ADDR_LOCREL_I32:
		return true;
	default:
		return false;
	}
}

struct wasm_cli_input
{
	::std::string_view value{};
	bool is_lib_flag{};
	bool whole_archive{};
};

struct wasm_link_config
{
	bool is_wasm64{}; // `-mwasm64` or auto-detected from memory64 limits / target triple
	::std::string_view output_path{"a.out.wasm"};
	::std::string_view entry_symbol{"_start"};
	bool no_entry{};
	bool is_reactor{}; // `--reactor` (`_initialize`)
	bool relocatable{};
	bool gc_sections{true}; // `wasm-ld` defaults to `--gc-sections` ON!
	bool strip_all{};
	bool strip_debug{};
	bool export_all{};
	bool export_dynamic{};
	bool export_table{};
	bool growable_table{};
	bool import_memory{};
	bool export_memory{true};
	bool shared_memory{};
	bool import_table{};
	bool allow_undefined{};
	bool stack_first{true};
	bool print_version_only{};
	bool print_help_only{};

	::std::uint64_t stack_size{65536ULL}; // 64 KiB default Wasm stack
	::std::uint64_t global_base{1024ULL};
	::std::uint64_t initial_memory{};
	::std::uint64_t max_memory{};

	::fast_ld::core::fld_vec<::std::string_view> library_paths{};
	::fast_ld::core::fld_vec<wasm_cli_input> inputs{};
	::fast_ld::core::fld_vec<::std::string_view> explicit_exports{};
	::fast_ld::core::fld_vec<::std::string_view> force_undefined{};

	::std::size_t thread_count{};
	::fast_ld::lto::lto_options lto{};
};

/// @brief Top-level WebAssembly `wasm-ld` entry point (`wasm32` & `wasm64` + ThinLTO/Full LTO).
[[nodiscard]] errc link_wasm_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept;

} // namespace fast_ld::wasm
