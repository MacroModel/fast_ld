#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../core/endian_simd.h"

namespace fast_ld::elf
{

enum class elf_machine_target : ::std::uint_least8_t
{
	auto_detect = 0,
	x86_64 = 1,
	i386 = 2,
	arm64 = 3,
	arm64be = 4,
	arm32 = 5,
	arm32be = 6,
	riscv64 = 7,
	riscv64be = 8,
	riscv32 = 9,
	riscv32be = 10,
	loongarch64 = 11,
	loongarch32 = 12,
	ppc64v2 = 13,
	ppc64v1 = 14,
	ppc32 = 15,
	s390x = 16,
	sparc64 = 17,
	m68k = 18,
	sh4 = 19,
	sh4be = 20,
	alpha = 21
};

enum class elf_osabi_kind : ::std::uint_least8_t
{
	sysv_or_linux = 0,
	freebsd = 9
};

// ============================================================================
// Standard ELF Format Constants
// ============================================================================

inline constexpr ::std::uint8_t ELFCLASS32_V{1u};
inline constexpr ::std::uint8_t ELFCLASS64_V{2u};
inline constexpr ::std::uint8_t ELFDATA2LSB_V{1u};
inline constexpr ::std::uint8_t ELFDATA2MSB_V{2u};
inline constexpr ::std::uint8_t EV_CURRENT_V{1u};

inline constexpr ::std::uint8_t ELFOSABI_NONE_V{0u};
inline constexpr ::std::uint8_t ELFOSABI_GNU_V{3u};
inline constexpr ::std::uint8_t ELFOSABI_FREEBSD_V{9u};

inline constexpr ::std::uint16_t ET_NONE_V{0u};
inline constexpr ::std::uint16_t ET_REL_V{1u};
inline constexpr ::std::uint16_t ET_EXEC_V{2u};
inline constexpr ::std::uint16_t ET_DYN_V{3u};

inline constexpr ::std::uint16_t EM_386_V{3u};
inline constexpr ::std::uint16_t EM_68K_V{4u};
inline constexpr ::std::uint16_t EM_PPC_V{20u};
inline constexpr ::std::uint16_t EM_PPC64_V{21u};
inline constexpr ::std::uint16_t EM_S390_V{22u};
inline constexpr ::std::uint16_t EM_ARM_V{40u};
inline constexpr ::std::uint16_t EM_SH_V{42u};
inline constexpr ::std::uint16_t EM_SPARCV9_V{43u};
inline constexpr ::std::uint16_t EM_X86_64_V{62u};
inline constexpr ::std::uint16_t EM_AARCH64_V{183u};
inline constexpr ::std::uint16_t EM_RISCV_V{243u};
inline constexpr ::std::uint16_t EM_LOONGARCH_V{258u};
inline constexpr ::std::uint16_t EM_ALPHA_V{0x9026u};
inline constexpr ::std::uint16_t EM_ALPHA_STD_V{41u};

// Program header types & flags
inline constexpr ::std::uint32_t PT_NULL_V{0u};
inline constexpr ::std::uint32_t PT_LOAD_V{1u};
inline constexpr ::std::uint32_t PT_DYNAMIC_V{2u};
inline constexpr ::std::uint32_t PT_INTERP_V{3u};
inline constexpr ::std::uint32_t PT_NOTE_V{4u};
inline constexpr ::std::uint32_t PT_PHDR_V{6u};
inline constexpr ::std::uint32_t PT_TLS_V{7u};
inline constexpr ::std::uint32_t PT_GNU_EH_FRAME_V{0x6474E550u};
inline constexpr ::std::uint32_t PT_GNU_STACK_V{0x6474E551u};
inline constexpr ::std::uint32_t PT_GNU_RELRO_V{0x6474E552u};
inline constexpr ::std::uint32_t PT_GNU_PROPERTY_V{0x6474E553u};
inline constexpr ::std::uint32_t PT_RISCV_ATTRIBUTES_V{0x70000003u};
inline constexpr ::std::uint32_t PT_ARM_EXIDX_V{0x70000001u};

inline constexpr ::std::uint32_t PF_X_V{0x1u};
inline constexpr ::std::uint32_t PF_W_V{0x2u};
inline constexpr ::std::uint32_t PF_R_V{0x4u};

// Section header types & flags
inline constexpr ::std::uint32_t SHT_NULL_V{0u};
inline constexpr ::std::uint32_t SHT_PROGBITS_V{1u};
inline constexpr ::std::uint32_t SHT_SYMTAB_V{2u};
inline constexpr ::std::uint32_t SHT_STRTAB_V{3u};
inline constexpr ::std::uint32_t SHT_RELA_V{4u};
inline constexpr ::std::uint32_t SHT_HASH_V{5u};
inline constexpr ::std::uint32_t SHT_DYNAMIC_V{6u};
inline constexpr ::std::uint32_t SHT_NOTE_V{7u};
inline constexpr ::std::uint32_t SHT_NOBITS_V{8u};
inline constexpr ::std::uint32_t SHT_REL_V{9u};
inline constexpr ::std::uint32_t SHT_DYNSYM_V{11u};
inline constexpr ::std::uint32_t SHT_INIT_ARRAY_V{14u};
inline constexpr ::std::uint32_t SHT_FINI_ARRAY_V{15u};
inline constexpr ::std::uint32_t SHT_PREINIT_ARRAY_V{16u};
inline constexpr ::std::uint32_t SHT_GROUP_V{17u};
inline constexpr ::std::uint32_t SHT_SYMTAB_SHNDX_V{18u};
inline constexpr ::std::uint32_t SHT_RELR_V{19u};
inline constexpr ::std::uint32_t SHT_CREL_V{0x40000014u};
inline constexpr ::std::uint32_t SHT_GNU_ATTRIBUTES_V{0x6FFFFFF5u};
inline constexpr ::std::uint32_t SHT_GNU_HASH_V{0x6FFFFFF6u};
inline constexpr ::std::uint32_t SHT_GNU_VERDEF_V{0x6FFFFFFDu};
inline constexpr ::std::uint32_t SHT_GNU_VERNEED_V{0x6FFFFFFEu};
inline constexpr ::std::uint32_t SHT_GNU_VERSYM_V{0x6FFFFFFFu};
inline constexpr ::std::uint32_t SHT_X86_64_UNWIND_V{0x70000001u};
inline constexpr ::std::uint32_t SHT_ARM_EXIDX_V{0x70000001u};
inline constexpr ::std::uint32_t SHT_ARM_ATTRIBUTES_V{0x70000003u};
inline constexpr ::std::uint32_t SHT_RISCV_ATTRIBUTES_V{0x70000003u};

inline constexpr ::std::uint64_t SHF_WRITE_V{0x1u};
inline constexpr ::std::uint64_t SHF_ALLOC_V{0x2u};
inline constexpr ::std::uint64_t SHF_EXECINSTR_V{0x4u};
inline constexpr ::std::uint64_t SHF_MERGE_V{0x10u};
inline constexpr ::std::uint64_t SHF_STRINGS_V{0x20u};
inline constexpr ::std::uint64_t SHF_INFO_LINK_V{0x40u};
inline constexpr ::std::uint64_t SHF_LINK_ORDER_V{0x80u};
inline constexpr ::std::uint64_t SHF_GROUP_V{0x200u};
inline constexpr ::std::uint64_t SHF_TLS_V{0x400u};
inline constexpr ::std::uint64_t SHF_COMPRESSED_V{0x800u};
inline constexpr ::std::uint64_t SHF_GNU_RETAIN_V{0x200000u};
inline constexpr ::std::uint64_t SHF_EXCLUDE_V{0x80000000u};

inline constexpr ::std::uint32_t GRP_COMDAT_V{0x1u};

inline constexpr ::std::uint32_t ELFCOMPRESS_ZLIB_V{1u};
inline constexpr ::std::uint32_t ELFCOMPRESS_ZSTD_V{2u};

// Special section indices
inline constexpr ::std::uint16_t SHN_UNDEF_V{0u};
inline constexpr ::std::uint16_t SHN_LORESERVE_V{0xFF00u};
inline constexpr ::std::uint16_t SHN_ABS_V{0xFFF1u};
inline constexpr ::std::uint16_t SHN_COMMON_V{0xFFF2u};
inline constexpr ::std::uint16_t SHN_XINDEX_V{0xFFFFu};

// Symbol bindings, types, visibilities
inline constexpr ::std::uint8_t STB_LOCAL_V{0u};
inline constexpr ::std::uint8_t STB_GLOBAL_V{1u};
inline constexpr ::std::uint8_t STB_WEAK_V{2u};
inline constexpr ::std::uint8_t STB_GNU_UNIQUE_V{10u};

inline constexpr ::std::uint8_t STT_NOTYPE_V{0u};
inline constexpr ::std::uint8_t STT_OBJECT_V{1u};
inline constexpr ::std::uint8_t STT_FUNC_V{2u};
inline constexpr ::std::uint8_t STT_SECTION_V{3u};
inline constexpr ::std::uint8_t STT_FILE_V{4u};
inline constexpr ::std::uint8_t STT_COMMON_V{5u};
inline constexpr ::std::uint8_t STT_TLS_V{6u};
inline constexpr ::std::uint8_t STT_GNU_IFUNC_V{10u};

inline constexpr ::std::uint8_t STV_DEFAULT_V{0u};
inline constexpr ::std::uint8_t STV_INTERNAL_V{1u};
inline constexpr ::std::uint8_t STV_HIDDEN_V{2u};
inline constexpr ::std::uint8_t STV_PROTECTED_V{3u};

// Dynamic tags
inline constexpr ::std::uint64_t DT_NULL_V{0u};
inline constexpr ::std::uint64_t DT_NEEDED_V{1u};
inline constexpr ::std::uint64_t DT_PLTRELSZ_V{2u};
inline constexpr ::std::uint64_t DT_PLTGOT_V{3u};
inline constexpr ::std::uint64_t DT_HASH_V{4u};
inline constexpr ::std::uint64_t DT_STRTAB_V{5u};
inline constexpr ::std::uint64_t DT_SYMTAB_V{6u};
inline constexpr ::std::uint64_t DT_RELA_V{7u};
inline constexpr ::std::uint64_t DT_RELASZ_V{8u};
inline constexpr ::std::uint64_t DT_RELAENT_V{9u};
inline constexpr ::std::uint64_t DT_STRSZ_V{10u};
inline constexpr ::std::uint64_t DT_SYMENT_V{11u};
inline constexpr ::std::uint64_t DT_INIT_V{12u};
inline constexpr ::std::uint64_t DT_FINI_V{13u};
inline constexpr ::std::uint64_t DT_SONAME_V{14u};
inline constexpr ::std::uint64_t DT_RPATH_V{15u};
inline constexpr ::std::uint64_t DT_SYMBOLIC_V{16u};
inline constexpr ::std::uint64_t DT_REL_V{17u};
inline constexpr ::std::uint64_t DT_RELSZ_V{18u};
inline constexpr ::std::uint64_t DT_RELENT_V{19u};
inline constexpr ::std::uint64_t DT_PLTREL_V{20u};
inline constexpr ::std::uint64_t DT_DEBUG_V{21u};
inline constexpr ::std::uint64_t DT_TEXTREL_V{22u};
inline constexpr ::std::uint64_t DT_JMPREL_V{23u};
inline constexpr ::std::uint64_t DT_BIND_NOW_V{24u};
inline constexpr ::std::uint64_t DT_INIT_ARRAY_V{25u};
inline constexpr ::std::uint64_t DT_FINI_ARRAY_V{26u};
inline constexpr ::std::uint64_t DT_INIT_ARRAYSZ_V{27u};
inline constexpr ::std::uint64_t DT_FINI_ARRAYSZ_V{28u};
inline constexpr ::std::uint64_t DT_RUNPATH_V{29u};
inline constexpr ::std::uint64_t DT_FLAGS_V{30u};
inline constexpr ::std::uint64_t DT_PREINIT_ARRAY_V{32u};
inline constexpr ::std::uint64_t DT_PREINIT_ARRAYSZ_V{33u};
inline constexpr ::std::uint64_t DT_RELRSZ_V{35u};
inline constexpr ::std::uint64_t DT_RELR_V{36u};
inline constexpr ::std::uint64_t DT_RELRENT_V{37u};
inline constexpr ::std::uint64_t DT_GNU_HASH_V{0x6FFFFEF5u};
inline constexpr ::std::uint64_t DT_VERSYM_V{0x6FFFFFF0u};
inline constexpr ::std::uint64_t DT_RELACOUNT_V{0x6FFFFFF9u};
inline constexpr ::std::uint64_t DT_RELCOUNT_V{0x6FFFFFFAu};
inline constexpr ::std::uint64_t DT_FLAGS_1_V{0x6FFFFFFBu};
inline constexpr ::std::uint64_t DT_VERDEF_V{0x6FFFFFFCu};
inline constexpr ::std::uint64_t DT_VERDEFNUM_V{0x6FFFFFFDu};
inline constexpr ::std::uint64_t DT_VERNEED_V{0x6FFFFFFEu};
inline constexpr ::std::uint64_t DT_VERNEEDNUM_V{0x6FFFFFFFu};
inline constexpr ::std::uint64_t DT_PPC64_GLINK_V{0x70000000u};
inline constexpr ::std::uint64_t DT_PPC64_OPT_V{0x70000003u};

inline constexpr ::std::uint64_t DF_ORIGIN_V{0x1u};
inline constexpr ::std::uint64_t DF_SYMBOLIC_V{0x2u};
inline constexpr ::std::uint64_t DF_TEXTREL_V{0x4u};
inline constexpr ::std::uint64_t DF_BIND_NOW_V{0x8u};
inline constexpr ::std::uint64_t DF_STATIC_TLS_V{0x10u};

inline constexpr ::std::uint64_t DF_1_NOW_V{0x00000001u};
inline constexpr ::std::uint64_t DF_1_NODELETE_V{0x00000008u};
inline constexpr ::std::uint64_t DF_1_ORIGIN_V{0x00000080u};
inline constexpr ::std::uint64_t DF_1_INTERPOSE_V{0x00000400u};
inline constexpr ::std::uint64_t DF_1_PIE_V{0x08000000u};

inline constexpr ::std::uint32_t NT_GNU_BUILD_ID_V{3u};
inline constexpr ::std::uint32_t NT_FREEBSD_ABI_TAG_V{1u};

inline constexpr ::std::uint16_t VER_NDX_LOCAL_V{0u};
inline constexpr ::std::uint16_t VER_NDX_GLOBAL_V{1u};
inline constexpr ::std::uint16_t VERSYM_HIDDEN_V{0x8000u};

// ============================================================================
// Cross-Endian Packed ELF Binary Structures
// ============================================================================

template <bool Is64, bool IsBigEndian>
struct elf_wire_types
{
	static constexpr ::std::endian E{IsBigEndian ? ::std::endian::big : ::std::endian::little};
	using u16 = ::fast_ld::core::unaligned_int<::std::uint16_t, E>;
	using u32 = ::fast_ld::core::unaligned_int<::std::uint32_t, E>;
	using i32 = ::fast_ld::core::unaligned_int<::std::int32_t, E>;
	using u64 = ::fast_ld::core::unaligned_int<::std::uint64_t, E>;
	using i64 = ::fast_ld::core::unaligned_int<::std::int64_t, E>;
	using addr_t = ::std::conditional_t<Is64, u64, u32>;
	using off_t = ::std::conditional_t<Is64, u64, u32>;
	using xword_t = ::std::conditional_t<Is64, u64, u32>;
	using sxword_t = ::std::conditional_t<Is64, i64, i32>;
	using uint_word = ::std::conditional_t<Is64, ::std::uint64_t, ::std::uint32_t>;
	using sint_word = ::std::conditional_t<Is64, ::std::int64_t, ::std::int32_t>;
};

template <bool Is64, bool IsBigEndian>
struct ElfEhdr
{
	using W = elf_wire_types<Is64, IsBigEndian>;
	::std::uint8_t e_ident[16]{};
	typename W::u16 e_type{};
	typename W::u16 e_machine{};
	typename W::u32 e_version{};
	typename W::addr_t e_entry{};
	typename W::off_t e_phoff{};
	typename W::off_t e_shoff{};
	typename W::u32 e_flags{};
	typename W::u16 e_ehsize{};
	typename W::u16 e_phentsize{};
	typename W::u16 e_phnum{};
	typename W::u16 e_shentsize{};
	typename W::u16 e_shnum{};
	typename W::u16 e_shstrndx{};
};

template <bool Is64, bool IsBigEndian>
struct ElfPhdr;

template <bool IsBigEndian>
struct ElfPhdr<true, IsBigEndian>
{
	using W = elf_wire_types<true, IsBigEndian>;
	typename W::u32 p_type{};
	typename W::u32 p_flags{};
	typename W::u64 p_offset{};
	typename W::u64 p_vaddr{};
	typename W::u64 p_paddr{};
	typename W::u64 p_filesz{};
	typename W::u64 p_memsz{};
	typename W::u64 p_align{};
};

template <bool IsBigEndian>
struct ElfPhdr<false, IsBigEndian>
{
	using W = elf_wire_types<false, IsBigEndian>;
	typename W::u32 p_type{};
	typename W::u32 p_offset{};
	typename W::u32 p_vaddr{};
	typename W::u32 p_paddr{};
	typename W::u32 p_filesz{};
	typename W::u32 p_memsz{};
	typename W::u32 p_flags{};
	typename W::u32 p_align{};
};

template <bool Is64, bool IsBigEndian>
struct ElfShdr
{
	using W = elf_wire_types<Is64, IsBigEndian>;
	typename W::u32 sh_name{};
	typename W::u32 sh_type{};
	typename W::xword_t sh_flags{};
	typename W::addr_t sh_addr{};
	typename W::off_t sh_offset{};
	typename W::xword_t sh_size{};
	typename W::u32 sh_link{};
	typename W::u32 sh_info{};
	typename W::xword_t sh_addralign{};
	typename W::xword_t sh_entsize{};
};

template <bool Is64, bool IsBigEndian>
struct ElfSym;

template <bool IsBigEndian>
struct ElfSym<true, IsBigEndian>
{
	using W = elf_wire_types<true, IsBigEndian>;
	typename W::u32 st_name{};
	::std::uint8_t st_info{};
	::std::uint8_t st_other{};
	typename W::u16 st_shndx{};
	typename W::u64 st_value{};
	typename W::u64 st_size{};

	[[nodiscard]] constexpr ::std::uint8_t bind() const noexcept
	{
		return static_cast<::std::uint8_t>(st_info >> 4u);
	}
	[[nodiscard]] constexpr ::std::uint8_t type() const noexcept
	{
		return static_cast<::std::uint8_t>(st_info & 0x0Fu);
	}
	[[nodiscard]] constexpr ::std::uint8_t visibility() const noexcept
	{
		return static_cast<::std::uint8_t>(st_other & 0x03u);
	}
};

template <bool IsBigEndian>
struct ElfSym<false, IsBigEndian>
{
	using W = elf_wire_types<false, IsBigEndian>;
	typename W::u32 st_name{};
	typename W::u32 st_value{};
	typename W::u32 st_size{};
	::std::uint8_t st_info{};
	::std::uint8_t st_other{};
	typename W::u16 st_shndx{};

	[[nodiscard]] constexpr ::std::uint8_t bind() const noexcept
	{
		return static_cast<::std::uint8_t>(st_info >> 4u);
	}
	[[nodiscard]] constexpr ::std::uint8_t type() const noexcept
	{
		return static_cast<::std::uint8_t>(st_info & 0x0Fu);
	}
	[[nodiscard]] constexpr ::std::uint8_t visibility() const noexcept
	{
		return static_cast<::std::uint8_t>(st_other & 0x03u);
	}
};

template <bool Is64, bool IsBigEndian>
struct ElfRel
{
	using W = elf_wire_types<Is64, IsBigEndian>;
	typename W::addr_t r_offset{};
	typename W::xword_t r_info{};

	[[nodiscard]] ::std::uint32_t sym() const noexcept
	{
		if constexpr (Is64)
		{
			return static_cast<::std::uint32_t>(static_cast<::std::uint64_t>(r_info) >> 32u);
		}
		else
		{
			return static_cast<::std::uint32_t>(static_cast<::std::uint32_t>(r_info) >> 8u);
		}
	}

	[[nodiscard]] ::std::uint32_t type() const noexcept
	{
		if constexpr (Is64)
		{
			return static_cast<::std::uint32_t>(static_cast<::std::uint64_t>(r_info) & 0xFFFFFFFFULL);
		}
		else
		{
			return static_cast<::std::uint32_t>(static_cast<::std::uint32_t>(r_info) & 0xFFu);
		}
	}

	void set_info(::std::uint32_t s, ::std::uint32_t t) noexcept
	{
		if constexpr (Is64)
		{
			r_info = (static_cast<::std::uint64_t>(s) << 32u) | static_cast<::std::uint64_t>(t);
		}
		else
		{
			r_info = (s << 8u) | (t & 0xFFu);
		}
	}
};

template <bool Is64, bool IsBigEndian>
struct ElfRela
{
	using W = elf_wire_types<Is64, IsBigEndian>;
	typename W::addr_t r_offset{};
	typename W::xword_t r_info{};
	typename W::sxword_t r_addend{};

	[[nodiscard]] ::std::uint32_t sym() const noexcept
	{
		if constexpr (Is64)
		{
			return static_cast<::std::uint32_t>(static_cast<::std::uint64_t>(r_info) >> 32u);
		}
		else
		{
			return static_cast<::std::uint32_t>(static_cast<::std::uint32_t>(r_info) >> 8u);
		}
	}

	[[nodiscard]] ::std::uint32_t type() const noexcept
	{
		if constexpr (Is64)
		{
			return static_cast<::std::uint32_t>(static_cast<::std::uint64_t>(r_info) & 0xFFFFFFFFULL);
		}
		else
		{
			return static_cast<::std::uint32_t>(static_cast<::std::uint32_t>(r_info) & 0xFFu);
		}
	}

	void set_info(::std::uint32_t s, ::std::uint32_t t) noexcept
	{
		if constexpr (Is64)
		{
			r_info = (static_cast<::std::uint64_t>(s) << 32u) | static_cast<::std::uint64_t>(t);
		}
		else
		{
			r_info = (s << 8u) | (t & 0xFFu);
		}
	}
};

template <bool Is64, bool IsBigEndian>
struct ElfDyn
{
	using W = elf_wire_types<Is64, IsBigEndian>;
	typename W::xword_t d_tag{};
	typename W::addr_t d_val{};
};

template <bool Is64, bool IsBigEndian>
struct ElfChdr;

template <bool IsBigEndian>
struct ElfChdr<true, IsBigEndian>
{
	using W = elf_wire_types<true, IsBigEndian>;
	typename W::u32 ch_type{};
	typename W::u32 ch_reserved{};
	typename W::u64 ch_size{};
	typename W::u64 ch_addralign{};
};

template <bool IsBigEndian>
struct ElfChdr<false, IsBigEndian>
{
	using W = elf_wire_types<false, IsBigEndian>;
	typename W::u32 ch_type{};
	typename W::u32 ch_size{};
	typename W::u32 ch_addralign{};
};

template <bool IsBigEndian>
struct ElfVerdef
{
	using W = elf_wire_types<true, IsBigEndian>;
	typename W::u16 vd_version{};
	typename W::u16 vd_flags{};
	typename W::u16 vd_ndx{};
	typename W::u16 vd_cnt{};
	typename W::u32 vd_hash{};
	typename W::u32 vd_aux{};
	typename W::u32 vd_next{};
};

template <bool IsBigEndian>
struct ElfVerdaux
{
	using W = elf_wire_types<true, IsBigEndian>;
	typename W::u32 vda_name{};
	typename W::u32 vda_next{};
};

template <bool IsBigEndian>
struct ElfVerneed
{
	using W = elf_wire_types<true, IsBigEndian>;
	typename W::u16 vn_version{};
	typename W::u16 vn_cnt{};
	typename W::u32 vn_file{};
	typename W::u32 vn_aux{};
	typename W::u32 vn_next{};
};

template <bool IsBigEndian>
struct ElfVernaux
{
	using W = elf_wire_types<true, IsBigEndian>;
	typename W::u32 vna_hash{};
	typename W::u16 vna_flags{};
	typename W::u16 vna_other{};
	typename W::u32 vna_name{};
	typename W::u32 vna_next{};
};

[[nodiscard]] inline constexpr ::std::pair<elf_machine_target, elf_osabi_kind>
parse_emulation_name(::std::string_view m) noexcept
{
	if (m == "elf_x86_64")
	{
		return {elf_machine_target::x86_64, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf_x86_64_fbsd")
	{
		return {elf_machine_target::x86_64, elf_osabi_kind::freebsd};
	}
	if (m == "elf_i386")
	{
		return {elf_machine_target::i386, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf_i386_fbsd")
	{
		return {elf_machine_target::i386, elf_osabi_kind::freebsd};
	}
	if (m == "aarch64linux" || m == "aarch64elf" || m == "aarch64_elf64_le_vec")
	{
		return {elf_machine_target::arm64, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "aarch64_fbsd" || m == "aarch64fbsd")
	{
		return {elf_machine_target::arm64, elf_osabi_kind::freebsd};
	}
	if (m == "aarch64linuxb" || m == "aarch64elfb")
	{
		return {elf_machine_target::arm64be, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "armelf_linux_eabi" || m == "armelf")
	{
		return {elf_machine_target::arm32, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "armelfb_linux_eabi" || m == "armelfb")
	{
		return {elf_machine_target::arm32be, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf64lriscv")
	{
		return {elf_machine_target::riscv64, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf64lriscv_fbsd")
	{
		return {elf_machine_target::riscv64, elf_osabi_kind::freebsd};
	}
	if (m == "elf64briscv")
	{
		return {elf_machine_target::riscv64be, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf32lriscv")
	{
		return {elf_machine_target::riscv32, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf32briscv")
	{
		return {elf_machine_target::riscv32be, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf64loongarch")
	{
		return {elf_machine_target::loongarch64, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf32loongarch")
	{
		return {elf_machine_target::loongarch32, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf64lppc")
	{
		return {elf_machine_target::ppc64v2, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf64ppc")
	{
		return {elf_machine_target::ppc64v1, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf32ppc" || m == "elf32ppclinux")
	{
		return {elf_machine_target::ppc32, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf64_s390")
	{
		return {elf_machine_target::s390x, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf64_sparc")
	{
		return {elf_machine_target::sparc64, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "m68kelf")
	{
		return {elf_machine_target::m68k, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "shlelf_linux" || m == "shlelf")
	{
		return {elf_machine_target::sh4, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "shelf_linux" || m == "shelf")
	{
		return {elf_machine_target::sh4be, elf_osabi_kind::sysv_or_linux};
	}
	if (m == "elf64alpha")
	{
		return {elf_machine_target::alpha, elf_osabi_kind::sysv_or_linux};
	}
	return {elf_machine_target::auto_detect, elf_osabi_kind::sysv_or_linux};
}

/// @brief Auto-detects the 21-arch ELF target + OSABI directly from the first ELF object's 20-byte header!
[[nodiscard]] inline ::std::pair<elf_machine_target, elf_osabi_kind>
detect_elf_target_from_bytes(::std::byte const *p, ::std::size_t n) noexcept
{
	if (n < 52u)
	{
		return {elf_machine_target::auto_detect, elf_osabi_kind::sysv_or_linux};
	}
	auto const *u{reinterpret_cast<::std::uint8_t const *>(p)};
	if (u[0] != 0x7Fu || u[1] != 'E' || u[2] != 'L' || u[3] != 'F')
	{
		return {elf_machine_target::auto_detect, elf_osabi_kind::sysv_or_linux};
	}
	bool const is64{u[4] == ELFCLASS64_V};
	bool const isbe{u[5] == ELFDATA2MSB_V};
	elf_osabi_kind const osabi{u[7] == ELFOSABI_FREEBSD_V ? elf_osabi_kind::freebsd : elf_osabi_kind::sysv_or_linux};
	::std::uint16_t const em{isbe ? ::fast_ld::core::read_be<::std::uint16_t>(u + 18u)
								  : ::fast_ld::core::read_le<::std::uint16_t>(u + 18u)};
	::std::uint32_t const eflags{is64 ? (isbe ? ::fast_ld::core::read_be<::std::uint32_t>(u + 48u)
											  : ::fast_ld::core::read_le<::std::uint32_t>(u + 48u))
									  : (isbe ? ::fast_ld::core::read_be<::std::uint32_t>(u + 36u)
											  : ::fast_ld::core::read_le<::std::uint32_t>(u + 36u))};

	switch (em)
	{
	case EM_X86_64_V:
		return {elf_machine_target::x86_64, osabi};
	case EM_386_V:
		return {elf_machine_target::i386, osabi};
	case EM_AARCH64_V:
		return {isbe ? elf_machine_target::arm64be : elf_machine_target::arm64, osabi};
	case EM_ARM_V:
		return {isbe ? elf_machine_target::arm32be : elf_machine_target::arm32, osabi};
	case EM_RISCV_V:
		if (is64)
		{
			return {isbe ? elf_machine_target::riscv64be : elf_machine_target::riscv64, osabi};
		}
		return {isbe ? elf_machine_target::riscv32be : elf_machine_target::riscv32, osabi};
	case EM_LOONGARCH_V:
		return {is64 ? elf_machine_target::loongarch64 : elf_machine_target::loongarch32, osabi};
	case EM_PPC64_V:
		if (!isbe || (eflags & 0x3u) == 2u)
		{
			return {elf_machine_target::ppc64v2, osabi};
		}
		return {elf_machine_target::ppc64v1, osabi};
	case EM_PPC_V:
		return {elf_machine_target::ppc32, osabi};
	case EM_S390_V:
		return {elf_machine_target::s390x, osabi};
	case EM_SPARCV9_V:
		return {elf_machine_target::sparc64, osabi};
	case EM_68K_V:
		return {elf_machine_target::m68k, osabi};
	case EM_SH_V:
		return {isbe ? elf_machine_target::sh4be : elf_machine_target::sh4, osabi};
	case EM_ALPHA_V:
	case EM_ALPHA_STD_V:
		return {elf_machine_target::alpha, osabi};
	default:
		return {elf_machine_target::auto_detect, osabi};
	}
}

} // namespace fast_ld::elf
