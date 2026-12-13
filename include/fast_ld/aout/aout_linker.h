#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../core/endian_simd.h"
#include "../version.h"

namespace fast_ld::aout
{

// Classic BSD / Linux `a.out` magic numbers:
inline constexpr ::std::uint16_t OMAGIC_V{0407u}; // 0x0107: impure executable / relocatable `.o`
inline constexpr ::std::uint16_t NMAGIC_V{0410u}; // 0x0108: pure read-only text executable (`-n`)
inline constexpr ::std::uint16_t ZMAGIC_V{0413u}; // 0x010B: demand-paged executable (default)
inline constexpr ::std::uint16_t QMAGIC_V{0314u}; // 0x00CC: Linux compact page-0-unmapped demand-paged executable

// Machine IDs (`a_midmag` bits `[25:16]`):
inline constexpr ::std::uint16_t MID_ZERO_V{0u};
inline constexpr ::std::uint16_t MID_I386_V{100u};
inline constexpr ::std::uint16_t MID_M68K_V{135u};
inline constexpr ::std::uint16_t MID_SPARC_V{138u};

// `nlist::n_type` masks & segment constants:
inline constexpr ::std::uint8_t N_EXT_V{0x01u};
inline constexpr ::std::uint8_t N_TYPE_MASK_V{0x1Eu};
inline constexpr ::std::uint8_t N_UNDF_V{0x00u};
inline constexpr ::std::uint8_t N_ABS_V{0x02u};
inline constexpr ::std::uint8_t N_TEXT_V{0x04u};
inline constexpr ::std::uint8_t N_DATA_V{0x06u};
inline constexpr ::std::uint8_t N_BSS_V{0x08u};
inline constexpr ::std::uint8_t N_COMM_V{0x12u};
inline constexpr ::std::uint8_t N_FN_V{0x1Eu};

struct aout_exec_hdr
{
	::fast_ld::core::ul32 a_midmag{};
	::fast_ld::core::ul32 a_text{};
	::fast_ld::core::ul32 a_data{};
	::fast_ld::core::ul32 a_bss{};
	::fast_ld::core::ul32 a_syms{};
	::fast_ld::core::ul32 a_entry{};
	::fast_ld::core::ul32 a_trsize{};
	::fast_ld::core::ul32 a_drsize{};
};
static_assert(sizeof(aout_exec_hdr) == 32u);

struct aout_nlist
{
	::fast_ld::core::ul32 n_strx{};
	::std::uint8_t n_type{};
	::std::int8_t n_other{};
	::fast_ld::core::il16 n_desc{};
	::fast_ld::core::ul32 n_value{};
};
static_assert(sizeof(aout_nlist) == 12u);

struct aout_reloc_wire
{
	::fast_ld::core::ul32 r_address{};
	::fast_ld::core::ul32 r_info{};
};
static_assert(sizeof(aout_reloc_wire) == 8u);

[[nodiscard]] inline constexpr bool is_aout_object_magic(::std::byte const *data, ::std::size_t size) noexcept
{
	if (size < sizeof(aout_exec_hdr))
	{
		return false;
	}
	::std::uint32_t const midmag_le{::fast_ld::core::read_le<::std::uint32_t>(data)};
	::std::uint16_t const mag_le{static_cast<::std::uint16_t>(midmag_le & 0xFFFFu)};
	if (mag_le == OMAGIC_V || mag_le == NMAGIC_V || mag_le == ZMAGIC_V || mag_le == QMAGIC_V)
	{
		::std::uint32_t const tx{::fast_ld::core::read_le<::std::uint32_t>(data + 4u)};
		::std::uint32_t const dt{::fast_ld::core::read_le<::std::uint32_t>(data + 8u)};
		::std::uint32_t const sy{::fast_ld::core::read_le<::std::uint32_t>(data + 16u)};
		::std::uint32_t const tr{::fast_ld::core::read_le<::std::uint32_t>(data + 24u)};
		::std::uint32_t const dr{::fast_ld::core::read_le<::std::uint32_t>(data + 28u)};
		return (sizeof(aout_exec_hdr) + static_cast<::std::uint64_t>(tx) + dt + tr + dr + sy) <= size;
	}
	return false;
}

/// @brief Top-level classic UNIX `a.out` (`OMAGIC`/`NMAGIC`/`ZMAGIC`/`QMAGIC`/`-r`/`--oformat=binary`) parallel linker entry point.
[[nodiscard]] errc link_aout_invocation(
	::std::string_view const *raw_args,
	::std::size_t num_raw_args,
	link_diagnostic &diag) noexcept;

} // namespace fast_ld::aout
