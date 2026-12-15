#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../core/endian_simd.h"
#include "../core/input_engine.h"
#include "../lto/lto_engine.h"
#include "../version.h"

namespace fast_ld::macho
{

enum class macho_arch_kind : ::std::uint_least8_t
{
	auto_detect = 0,
	x86_64 = 1,
	arm64 = 2
};

enum class macho_output_kind : ::std::uint32_t
{
	mh_object = 1u,
	mh_execute = 2u,
	mh_dylib = 6u,
	mh_bundle = 8u
};

// Mach-O 64-bit Constants
inline constexpr ::std::uint32_t MH_MAGIC_64_V{0xFEEDFACFu};
inline constexpr ::std::uint32_t FAT_MAGIC_BE_V{0xCAFEBABEu};
inline constexpr ::std::uint32_t FAT_MAGIC_64_BE_V{0xCAFEBABFu};

inline constexpr ::std::uint32_t CPU_TYPE_X86_64_V{0x01000007u};
inline constexpr ::std::uint32_t CPU_SUBTYPE_X86_64_ALL_V{3u};
inline constexpr ::std::uint32_t CPU_TYPE_ARM64_V{0x0100000Cu};
inline constexpr ::std::uint32_t CPU_SUBTYPE_ARM64_ALL_V{0u};

inline constexpr ::std::uint32_t MH_OBJECT_V{1u};
inline constexpr ::std::uint32_t MH_EXECUTE_V{2u};
inline constexpr ::std::uint32_t MH_DYLIB_V{6u};
inline constexpr ::std::uint32_t MH_BUNDLE_V{8u};

inline constexpr ::std::uint32_t MH_NOUNDEFS_V{0x00000001u};
inline constexpr ::std::uint32_t MH_DYLDLINK_V{0x00000004u};
inline constexpr ::std::uint32_t MH_TWOLEVEL_V{0x00000080u};
inline constexpr ::std::uint32_t MH_PIE_V{0x00200000u};

inline constexpr ::std::uint32_t LC_SYMTAB_V{0x02u};
inline constexpr ::std::uint32_t LC_DYSYMTAB_V{0x0Bu};
inline constexpr ::std::uint32_t LC_LOAD_DYLIB_V{0x0Cu};
inline constexpr ::std::uint32_t LC_ID_DYLIB_V{0x0Du};
inline constexpr ::std::uint32_t LC_LOAD_DYLINKER_V{0x0Eu};
inline constexpr ::std::uint32_t LC_SEGMENT_64_V{0x19u};
inline constexpr ::std::uint32_t LC_UUID_V{0x1Bu};
inline constexpr ::std::uint32_t LC_CODE_SIGNATURE_V{0x1Du};
inline constexpr ::std::uint32_t LC_RPATH_V{0x8000001Cu};
inline constexpr ::std::uint32_t LC_DYLD_INFO_ONLY_V{0x80000022u};
inline constexpr ::std::uint32_t LC_MAIN_V{0x80000028u};
inline constexpr ::std::uint32_t LC_BUILD_VERSION_V{0x32u};

inline constexpr ::std::uint32_t S_REGULAR_V{0x00u};
inline constexpr ::std::uint32_t S_ZEROFILL_V{0x01u};
inline constexpr ::std::uint32_t S_CSTRING_LITERALS_V{0x02u};
inline constexpr ::std::uint32_t S_NON_LAZY_SYMBOL_POINTERS_V{0x06u};
inline constexpr ::std::uint32_t S_SYMBOL_STUBS_V{0x08u};
inline constexpr ::std::uint32_t S_MOD_INIT_FUNC_POINTERS_V{0x09u};
inline constexpr ::std::uint32_t S_ATTR_PURE_INSTRUCTIONS_V{0x80000000u};
inline constexpr ::std::uint32_t S_ATTR_SOME_INSTRUCTIONS_V{0x00000400u};

inline constexpr ::std::uint8_t N_EXT_V{0x01u};
inline constexpr ::std::uint8_t N_TYPE_MASK_V{0x0Eu};
inline constexpr ::std::uint8_t N_UNDF_V{0x00u};
inline constexpr ::std::uint8_t N_ABS_V{0x02u};
inline constexpr ::std::uint8_t N_SECT_V{0x0Eu};
inline constexpr ::std::uint8_t N_PEXT_V{0x10u};
inline constexpr ::std::uint16_t N_WEAK_REF_V{0x0040u};
inline constexpr ::std::uint16_t N_WEAK_DEF_V{0x0080u};

// Packed Mach-O 64-bit Wire Structs
struct MachHeader64
{
	::fast_ld::core::ul32 magic{};
	::fast_ld::core::ul32 cputype{};
	::fast_ld::core::ul32 cpusubtype{};
	::fast_ld::core::ul32 filetype{};
	::fast_ld::core::ul32 ncmds{};
	::fast_ld::core::ul32 sizeofcmds{};
	::fast_ld::core::ul32 flags{};
	::fast_ld::core::ul32 reserved{};
};
static_assert(sizeof(MachHeader64) == 32u);

struct LoadCommandHdr
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
};

struct SegmentCommand64
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
	char segname[16]{};
	::fast_ld::core::ul64 vmaddr{};
	::fast_ld::core::ul64 vmsize{};
	::fast_ld::core::ul64 fileoff{};
	::fast_ld::core::ul64 filesize{};
	::fast_ld::core::ul32 maxprot{};
	::fast_ld::core::ul32 initprot{};
	::fast_ld::core::ul32 nsects{};
	::fast_ld::core::ul32 flags{};
};
static_assert(sizeof(SegmentCommand64) == 72u);

struct Section64
{
	char sectname[16]{};
	char segname[16]{};
	::fast_ld::core::ul64 addr{};
	::fast_ld::core::ul64 size{};
	::fast_ld::core::ul32 offset{};
	::fast_ld::core::ul32 align{};
	::fast_ld::core::ul32 reloff{};
	::fast_ld::core::ul32 nreloc{};
	::fast_ld::core::ul32 flags{};
	::fast_ld::core::ul32 reserved1{};
	::fast_ld::core::ul32 reserved2{};
	::fast_ld::core::ul32 reserved3{};
};
static_assert(sizeof(Section64) == 80u);

struct SymtabCommand
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
	::fast_ld::core::ul32 symoff{};
	::fast_ld::core::ul32 nsyms{};
	::fast_ld::core::ul32 stroff{};
	::fast_ld::core::ul32 strsize{};
};

struct DysymtabCommand
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
	::fast_ld::core::ul32 ilocalsym{};
	::fast_ld::core::ul32 nlocalsym{};
	::fast_ld::core::ul32 iextdefsym{};
	::fast_ld::core::ul32 nextdefsym{};
	::fast_ld::core::ul32 iundefsym{};
	::fast_ld::core::ul32 nundefsym{};
	::fast_ld::core::ul32 tocoff{};
	::fast_ld::core::ul32 ntoc{};
	::fast_ld::core::ul32 modtaboff{};
	::fast_ld::core::ul32 nmodtab{};
	::fast_ld::core::ul32 extrefsymoff{};
	::fast_ld::core::ul32 nextrefsyms{};
	::fast_ld::core::ul32 indirectsymoff{};
	::fast_ld::core::ul32 nindirectsyms{};
	::fast_ld::core::ul32 extreloff{};
	::fast_ld::core::ul32 nextrel{};
	::fast_ld::core::ul32 locreloff{};
	::fast_ld::core::ul32 nlocrel{};
};
static_assert(sizeof(DysymtabCommand) == 80u);

struct DyldInfoCommand
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
	::fast_ld::core::ul32 rebase_off{};
	::fast_ld::core::ul32 rebase_size{};
	::fast_ld::core::ul32 bind_off{};
	::fast_ld::core::ul32 bind_size{};
	::fast_ld::core::ul32 weak_bind_off{};
	::fast_ld::core::ul32 weak_bind_size{};
	::fast_ld::core::ul32 lazy_bind_off{};
	::fast_ld::core::ul32 lazy_bind_size{};
	::fast_ld::core::ul32 export_off{};
	::fast_ld::core::ul32 export_size{};
};
static_assert(sizeof(DyldInfoCommand) == 48u);

struct EntryPointCommand
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
	::fast_ld::core::ul64 entryoff{};
	::fast_ld::core::ul64 stacksize{};
};

struct BuildVersionCommand
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
	::fast_ld::core::ul32 platform{};
	::fast_ld::core::ul32 minos{};
	::fast_ld::core::ul32 sdk{};
	::fast_ld::core::ul32 ntools{};
};

struct UuidCommand
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
	::std::uint8_t uuid[16]{};
};

struct LinkeditDataCommand
{
	::fast_ld::core::ul32 cmd{};
	::fast_ld::core::ul32 cmdsize{};
	::fast_ld::core::ul32 dataoff{};
	::fast_ld::core::ul32 datasize{};
};

struct Nlist64
{
	::fast_ld::core::ul32 n_strx{};
	::std::uint8_t n_type{};
	::std::uint8_t n_sect{};
	::fast_ld::core::ul16 n_desc{};
	::fast_ld::core::ul64 n_value{};
};
static_assert(sizeof(Nlist64) == 16u);

struct MachoRelocInfo
{
	::fast_ld::core::il32 r_address{};
	::fast_ld::core::ul32 r_info{};

	[[nodiscard]] ::std::uint32_t symnum() const noexcept
	{
		return static_cast<::std::uint32_t>(r_info) & 0x00FFFFFFu;
	}
	[[nodiscard]] bool pcrel() const noexcept
	{
		return ((static_cast<::std::uint32_t>(r_info) >> 24u) & 1u) != 0u;
	}
	[[nodiscard]] unsigned length_log2() const noexcept
	{
		return (static_cast<::std::uint32_t>(r_info) >> 25u) & 3u;
	}
	[[nodiscard]] bool is_extern() const noexcept
	{
		return ((static_cast<::std::uint32_t>(r_info) >> 27u) & 1u) != 0u;
	}
	[[nodiscard]] unsigned type() const noexcept
	{
		return (static_cast<::std::uint32_t>(r_info) >> 28u) & 0xFu;
	}
};
static_assert(sizeof(MachoRelocInfo) == 8u);

struct macho_cli_input
{
	::std::string_view value{};
	bool is_lib_flag{};
	bool is_framework{};
	bool force_load{};
};

struct macho_link_config
{
	macho_arch_kind arch{macho_arch_kind::auto_detect};
	macho_output_kind output_kind{macho_output_kind::mh_execute};
	::std::string_view output_path{"a.out"};
	::std::string_view entry_symbol{"_main"};
	::std::string_view install_name{};
	::std::string_view syslibroot{};

	bool dead_strip{};
	bool export_dynamic{};
	bool adhoc_codesign{true};
	bool no_system_dylib{};
	bool allow_undefined_dynamic_lookup{};
	bool print_version_only{};
	bool print_help_only{};

	::std::uint32_t minos_encoded{0x000E0000u}; // macOS 14.0.0 Sonoma default
	::std::uint32_t sdk_encoded{0x000E0000u};
	::std::uint64_t stack_size{};

	::fast_ld::core::fld_vec<::std::string_view> library_paths{};
	::fast_ld::core::fld_vec<::std::string_view> framework_paths{};
	::fast_ld::core::fld_vec<::std::string_view> rpaths{};
	::fast_ld::core::fld_vec<::std::string_view> force_undefined{};
	::fast_ld::core::fld_vec<macho_cli_input> inputs{};

	::std::size_t thread_count{};
	::fast_ld::lto::lto_options lto{};
};

/// @brief Top-level Apple Mach-O `ld64.fld` entry point (`x86_64` & `arm64`, `.tbd` stubs, ThinLTO, ad-hoc SHA-256 signing).
[[nodiscard]] errc link_macho_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept;

} // namespace fast_ld::macho
