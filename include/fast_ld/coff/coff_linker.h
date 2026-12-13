#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../core/endian_simd.h"
#include "../core/input_engine.h"
#include "../lto/lto_engine.h"
#include "../version.h"

namespace fast_ld::coff
{

enum class coff_machine_kind : ::std::uint16_t
{
	unknown = 0,
	i386 = 0x014Cu,
	amd64 = 0x8664u,
	arm64 = 0xAA64u
};

enum class pe_subsystem_kind : ::std::uint16_t
{
	windows_gui = 2u,
	windows_cui = 3u,
	efi_application = 10u
};

// COFF Section Characteristics
inline constexpr ::std::uint32_t IMAGE_SCN_CNT_CODE_V{0x00000020u};
inline constexpr ::std::uint32_t IMAGE_SCN_CNT_INITIALIZED_DATA_V{0x00000040u};
inline constexpr ::std::uint32_t IMAGE_SCN_CNT_UNINITIALIZED_DATA_V{0x00000080u};
inline constexpr ::std::uint32_t IMAGE_SCN_LNK_INFO_V{0x00000200u};
inline constexpr ::std::uint32_t IMAGE_SCN_LNK_REMOVE_V{0x00000800u};
inline constexpr ::std::uint32_t IMAGE_SCN_LNK_COMDAT_V{0x00001000u};
inline constexpr ::std::uint32_t IMAGE_SCN_MEM_DISCARDABLE_V{0x02000000u};
inline constexpr ::std::uint32_t IMAGE_SCN_MEM_EXECUTE_V{0x20000000u};
inline constexpr ::std::uint32_t IMAGE_SCN_MEM_READ_V{0x40000000u};
inline constexpr ::std::uint32_t IMAGE_SCN_MEM_WRITE_V{0x80000000u};

// COFF Storage Classes
inline constexpr ::std::uint8_t IMAGE_SYM_CLASS_EXTERNAL_V{2u};
inline constexpr ::std::uint8_t IMAGE_SYM_CLASS_STATIC_V{3u};
inline constexpr ::std::uint8_t IMAGE_SYM_CLASS_WEAK_EXTERNAL_V{105u};

// AMD64 COFF Relocations
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_ABSOLUTE_V{0x0000u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_ADDR64_V{0x0001u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_ADDR32_V{0x0002u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_ADDR32NB_V{0x0003u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_REL32_V{0x0004u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_REL32_1_V{0x0005u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_REL32_2_V{0x0006u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_REL32_3_V{0x0007u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_REL32_4_V{0x0008u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_REL32_5_V{0x0009u};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_SECTION_V{0x000Au};
inline constexpr ::std::uint16_t IMAGE_REL_AMD64_SECREL_V{0x000Bu};

// I386 COFF Relocations
inline constexpr ::std::uint16_t IMAGE_REL_I386_ABSOLUTE_V{0x0000u};
inline constexpr ::std::uint16_t IMAGE_REL_I386_DIR32_V{0x0006u};
inline constexpr ::std::uint16_t IMAGE_REL_I386_DIR32NB_V{0x0007u};
inline constexpr ::std::uint16_t IMAGE_REL_I386_SECTION_V{0x000Au};
inline constexpr ::std::uint16_t IMAGE_REL_I386_SECREL_V{0x000Bu};
inline constexpr ::std::uint16_t IMAGE_REL_I386_REL32_V{0x0014u};

// ARM64 COFF Relocations
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_ABSOLUTE_V{0x0000u};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_ADDR32_V{0x0001u};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_ADDR32NB_V{0x0002u};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_BRANCH26_V{0x0003u};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_PAGEBASE_REL21_V{0x0004u};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_PAGEOFFSET_12A_V{0x0006u};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_PAGEOFFSET_12L_V{0x0007u};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_SECREL_V{0x0008u};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_ADDR64_V{0x000Eu};
inline constexpr ::std::uint16_t IMAGE_REL_ARM64_BRANCH19_V{0x000Fu};

// Packed COFF Wire Structs
struct CoffFileHeader
{
	::fast_ld::core::ul16 Machine{};
	::fast_ld::core::ul16 NumberOfSections{};
	::fast_ld::core::ul32 TimeDateStamp{};
	::fast_ld::core::ul32 PointerToSymbolTable{};
	::fast_ld::core::ul32 NumberOfSymbols{};
	::fast_ld::core::ul16 SizeOfOptionalHeader{};
	::fast_ld::core::ul16 Characteristics{};
};

struct CoffSectionHeader
{
	char Name[8]{};
	::fast_ld::core::ul32 VirtualSize{};
	::fast_ld::core::ul32 VirtualAddress{};
	::fast_ld::core::ul32 SizeOfRawData{};
	::fast_ld::core::ul32 PointerToRawData{};
	::fast_ld::core::ul32 PointerToRelocations{};
	::fast_ld::core::ul32 PointerToLinenumbers{};
	::fast_ld::core::ul16 NumberOfRelocations{};
	::fast_ld::core::ul16 NumberOfLinenumbers{};
	::fast_ld::core::ul32 Characteristics{};
};

struct CoffRelocation
{
	::fast_ld::core::ul32 VirtualAddress{};
	::fast_ld::core::ul32 SymbolTableIndex{};
	::fast_ld::core::ul16 Type{};
};
static_assert(sizeof(CoffRelocation) == 10u);

struct CoffSymbol18
{
	char ShortName[8]{};
	::fast_ld::core::ul32 Value{};
	::fast_ld::core::il16 SectionNumber{};
	::fast_ld::core::ul16 Type{};
	::std::uint8_t StorageClass{};
	::std::uint8_t NumberOfAuxSymbols{};
};
static_assert(sizeof(CoffSymbol18) == 18u);

struct CoffShortImportHeader
{
	::fast_ld::core::ul16 Sig1{}; // 0x0000
	::fast_ld::core::ul16 Sig2{}; // 0xFFFF
	::fast_ld::core::ul16 Version{};
	::fast_ld::core::ul16 Machine{};
	::fast_ld::core::ul32 TimeDateStamp{};
	::fast_ld::core::ul32 SizeOfData{};
	::fast_ld::core::ul16 OrdinalOrHint{};
	::fast_ld::core::ul16 TypeInfo{};
};
static_assert(sizeof(CoffShortImportHeader) == 20u);

struct coff_link_config
{
	coff_machine_kind machine{coff_machine_kind::unknown};
	pe_subsystem_kind subsystem{pe_subsystem_kind::windows_cui};
	bool is_dll{};
	bool opt_ref{true};
	bool opt_icf{false};
	bool dynamic_base{true};
	bool nx_compat{true};
	bool large_address_aware{true};
	bool no_default_lib{};
	bool allow_multiple_def{};
	bool print_version_only{};
	bool print_help_only{};

	::std::string_view output_path{};
	::std::string_view implib_path{};
	::std::string_view entry_symbol{};
	bool no_entry{};
	::std::uint64_t image_base{};
	bool has_image_base{};
	::std::uint64_t stack_reserve{1024ULL * 1024ULL};
	::std::uint64_t stack_commit{4096ULL};
	::std::uint64_t heap_reserve{1024ULL * 1024ULL};
	::std::uint64_t heap_commit{4096ULL};

	::fast_ld::core::fld_vec<::std::string_view> libpaths{};
	::fast_ld::core::fld_vec<::std::string_view> inputs{};
	::fast_ld::core::fld_vec<::std::string_view> defaultlibs{};
	::fast_ld::core::fld_vec<::std::string_view> nodefaultlibs{};
	::fast_ld::core::fld_vec<::std::string_view> exports{};
	::fast_ld::core::fld_vec<::std::string_view> force_includes{};
	::fast_ld::core::fld_vec<::std::pair<::std::string_view, ::std::string_view>> alternates{};

	::std::size_t thread_count{};
	::fast_ld::lto::lto_options lto{};
};

/// @brief Top-level Windows PE/COFF `lld-link` / `fld-link` entry point (`x86_64`, `i386`, `arm64` + ThinLTO).
[[nodiscard]] errc link_coff_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept;

} // namespace fast_ld::coff
