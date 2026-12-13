#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "../core/endian_simd.h"
#include "elf_types.h"

namespace fast_ld::elf
{

enum class reloc_action : ::std::uint_least8_t
{
	none = 0,
	abs_or_dyn = 1,       // Absolute address (`S + A`); emits `RELATIVE` or `DYN_ABS` in PIE/DSO if writable
	pcrel = 2,            // PC-relative (`S + A - P`); creates PLT or copy-reloc if referencing DSO
	plt_pcrel = 3,        // Explicit PLT/CALL relocation (`PLT + A - P` if DSO/IFUNC, else `S + A - P`)
	got_rel = 4,          // Needs GOT entry for `sym` (offset from GOT base or PC-relative to GOT slot)
	got_pcrelx = 5,       // `x86_64` `GOTPCRELX` / `REX_GOTPCRELX` (relaxable to `lea` if local!)
	got_base_pcrel = 6,   // Offset to `_GLOBAL_OFFSET_TABLE_` itself (`GOT_BASE + A - P`)
	gotoff = 7,           // Offset from `_GLOBAL_OFFSET_TABLE_` (`S + A - GOT_BASE`)
	tls_le = 8,           // Static TLS Local-Exec TP offset
	tls_ie = 9,           // TLS Initial-Exec GOT slot holding TP offset
	tls_gd = 10,          // TLS General-Dynamic 2-slot GOT (`DTPMOD`, `DTPOFF`) (relaxable to LE/IE in exec!)
	tls_ld = 11,          // TLS Local-Dynamic module GOT slot + `DTPOFF`
	tls_ldo = 12,         // TLS `DTPOFF` (`sym_tls_offset + A`)
	riscv_pcrel_lo12 = 13 // RISC-V `%pcrel_lo` paired with an earlier `auipc` `%pcrel_hi` / `%got_pcrel_hi`
};

struct reloc_apply_env
{
	::std::byte *loc{};
	::std::byte *sec_base{};
	::std::size_t off_in_sec{};
	::std::uint32_t r_type{};
	::std::uint64_t P{};            // Virtual address of relocation site
	::std::uint64_t S{};            // Resolved symbol virtual address (or PLT address if redirected to PLT)
	::std::int64_t A{};             // Explicit (RELA) or implicit (REL) addend
	::std::uint64_t got_slot_va{};  // Virtual address of symbol's GOT entry
	::std::uint64_t got_base_va{};  // `_GLOBAL_OFFSET_TABLE_` (`.got.plt` on x86, `.got` elsewhere, `.got+0x8000` TOC on PPC64)
	::std::uint64_t plt_slot_va{};  // Virtual address of symbol's PLT stub (or `S` if local)
	::std::int64_t tls_tpoff{};     // Static TLS TP-relative offset of symbol
	::std::int64_t tls_dtpoff{};    // Module-relative TLS offset (`st_value`)
	::std::int64_t pair_hi_delta{}; // Pre-resolved `(target_va - auipc_pc)` for RISC-V `PCREL_LO12`
	bool sym_is_local_fixed{};      // True when `sym` is non-preemptible and defined in this module
	bool is_executable{};           // True for PDE or PIE executable (enables TLS GD/IE -> LE relaxation!)
};

template <elf_machine_target Target>
struct elf_arch_traits;

namespace arch_detail
{

template <bool IsBigEndian>
inline void add_rel32(::std::byte *loc, ::std::uint32_t v) noexcept
{
	::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(loc, v);
}

[[nodiscard]] inline constexpr ::std::uint32_t aarch64_page_diff(::std::uint64_t target, ::std::uint64_t pc, ::std::int64_t addend) noexcept
{
	::std::uint64_t const dest{static_cast<::std::uint64_t>(static_cast<::std::int64_t>(target) + addend)};
	::std::int64_t const pg{static_cast<::std::int64_t>((dest & ~0xFFFULL) - (pc & ~0xFFFULL)) >> 12};
	auto const u{static_cast<::std::uint32_t>(pg)};
	return ((u & 0x3u) << 29u) | (((u >> 2u) & 0x7FFFFu) << 5u);
}

inline void patch_aarch64_adrp(::std::byte *loc, ::std::uint64_t target, ::std::uint64_t pc, ::std::int64_t addend) noexcept
{
	::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
	insn &= ~((0x3u << 29u) | (0x7FFFFu << 5u));
	insn |= aarch64_page_diff(target, pc, addend);
	::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
}

inline void patch_aarch64_imm12(::std::byte *loc, ::std::uint64_t val, unsigned shift) noexcept
{
	::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
	insn &= ~(0xFFFu << 10u);
	insn |= ((static_cast<::std::uint32_t>(val >> shift) & 0xFFFu) << 10u);
	::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
}

inline void patch_riscv_utype(::std::byte *loc, ::std::uint32_t hi20_shifted) noexcept
{
	::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
	insn = (insn & 0xFFFu) | (hi20_shifted & 0xFFFFF000u);
	::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
}

inline void patch_riscv_itype(::std::byte *loc, ::std::uint32_t lo12) noexcept
{
	::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
	insn = (insn & 0x000FFFFFu) | ((lo12 & 0xFFFu) << 20u);
	::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
}

inline void patch_riscv_stype(::std::byte *loc, ::std::uint32_t lo12) noexcept
{
	::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
	insn &= ~((0x7Fu << 25u) | (0x1Fu << 7u));
	insn |= (((lo12 >> 5u) & 0x7Fu) << 25u) | ((lo12 & 0x1Fu) << 7u);
	::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
}

inline void patch_riscv_btype(::std::byte *loc, ::std::int64_t d) noexcept
{
	auto const u{static_cast<::std::uint32_t>(d)};
	::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
	insn &= 0x01FFF07Fu;
	insn |= (((u >> 12u) & 1u) << 31u) | (((u >> 5u) & 0x3Fu) << 25u) |
			(((u >> 1u) & 0xFu) << 8u) | (((u >> 11u) & 1u) << 7u);
	::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
}

inline void patch_riscv_jtype(::std::byte *loc, ::std::int64_t d) noexcept
{
	auto const u{static_cast<::std::uint32_t>(d)};
	::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
	insn &= 0x00000FFFu;
	insn |= (((u >> 20u) & 1u) << 31u) | (((u >> 1u) & 0x3FFu) << 21u) |
			(((u >> 11u) & 1u) << 20u) | (((u >> 12u) & 0xFFu) << 12u);
	::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
}

} // namespace arch_detail

// ============================================================================
// 1. x86_64 (EM_X86_64)
// ============================================================================
template <>
struct elf_arch_traits<elf_machine_target::x86_64>
{
	static constexpr bool is_64{true};
	static constexpr bool is_be{false};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{false}; // Negative offsets from %fs:0
	static constexpr bool got_base_is_gotplt{true};
	static constexpr ::std::uint16_t e_machine{EM_X86_64_V};
	static constexpr ::std::uint32_t default_eflags{0u};
	static constexpr ::std::uint64_t page_size{0x1000ULL};
	static constexpr ::std::uint64_t default_image_base{0x400000ULL};
	static constexpr ::std::string_view default_interp_linux{"/lib64/ld-linux-x86-64.so.2"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{1u}; // R_X86_64_64
	static constexpr ::std::uint32_t r_relative{8u};
	static constexpr ::std::uint32_t r_glob_dat{6u};
	static constexpr ::std::uint32_t r_jump_slot{7u};
	static constexpr ::std::uint32_t r_copy{5u};
	static constexpr ::std::uint32_t r_dtpmod{16u};
	static constexpr ::std::uint32_t r_dtpoff{17u};
	static constexpr ::std::uint32_t r_tpoff{18u};
	static constexpr ::std::uint32_t r_irelative{37u};

	static constexpr ::std::size_t plt_header_size{16u};
	static constexpr ::std::size_t plt_entry_size{16u};
	static constexpr ::std::size_t gotplt_header_entries{3u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
			return reloc_action::none;
		case 1u:  // R_X86_64_64
		case 10u: // R_X86_64_32
		case 11u: // R_X86_64_32S
		case 12u: // R_X86_64_16
		case 14u: // R_X86_64_8
			return reloc_action::abs_or_dyn;
		case 2u:  // R_X86_64_PC32
		case 13u: // R_X86_64_PC16
		case 15u: // R_X86_64_PC8
		case 24u: // R_X86_64_PC64
			return reloc_action::pcrel;
		case 4u: // R_X86_64_PLT32
			return reloc_action::plt_pcrel;
		case 3u: // R_X86_64_GOT32
		case 9u: // R_X86_64_GOTPCREL
			return reloc_action::got_rel;
		case 41u: // R_X86_64_GOTPCRELX
		case 42u: // R_X86_64_REX_GOTPCRELX
			return reloc_action::got_pcrelx;
		case 25u: // R_X86_64_GOTOFF64
			return reloc_action::gotoff;
		case 26u: // R_X86_64_GOTPC32
			return reloc_action::got_base_pcrel;
		case 18u: // R_X86_64_TPOFF64
		case 23u: // R_X86_64_TPOFF32
			return reloc_action::tls_le;
		case 22u: // R_X86_64_GOTTPOFF
			return reloc_action::tls_ie;
		case 19u: // R_X86_64_TLSGD
			return reloc_action::tls_gd;
		case 20u: // R_X86_64_TLSLD
			return reloc_action::tls_ld;
		case 17u: // R_X86_64_DTPOFF64
		case 21u: // R_X86_64_DTPOFF32
			return reloc_action::tls_ldo;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t plt_va, ::std::uint64_t gotplt_va) noexcept
	{
		auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
		// pushq GOTPLT+8(%rip); jmp *GOTPLT+16(%rip); nopl 0(%rax)
		u[0] = 0xFFu;
		u[1] = 0x35u;
		::fast_ld::core::write_le<::std::int32_t>(u + 2u, static_cast<::std::int32_t>((gotplt_va + 8ULL) - (plt_va + 6ULL)));
		u[6] = 0xFFu;
		u[7] = 0x25u;
		::fast_ld::core::write_le<::std::int32_t>(u + 8u, static_cast<::std::int32_t>((gotplt_va + 16ULL) - (plt_va + 12ULL)));
		u[12] = 0x0Fu;
		u[13] = 0x1Fu;
		u[14] = 0x40u;
		u[15] = 0x00u;
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t plt0_va,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t reloc_idx, ::std::byte *gotplt_slot_ptr) noexcept
	{
		auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
		// jmp *slot(%rip); pushq $reloc_idx; jmp plt0
		u[0] = 0xFFu;
		u[1] = 0x25u;
		::fast_ld::core::write_le<::std::int32_t>(u + 2u, static_cast<::std::int32_t>(gotplt_slot_va - (entry_va + 6ULL)));
		u[6] = 0x68u;
		::fast_ld::core::write_le<::std::uint32_t>(u + 7u, reloc_idx);
		u[11] = 0xE9u;
		::fast_ld::core::write_le<::std::int32_t>(u + 12u, static_cast<::std::int32_t>(plt0_va - (entry_va + 16ULL)));
		if (gotplt_slot_ptr != nullptr)
		{
			::fast_ld::core::write_le<::std::uint64_t>(gotplt_slot_ptr, entry_va + 6ULL);
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		auto *u{reinterpret_cast<::std::uint8_t *>(e.loc)};
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		switch (e.r_type)
		{
		case 0u:
			return true;
		case 1u: // R_X86_64_64
			::fast_ld::core::write_le<::std::uint64_t>(u, static_cast<::std::uint64_t>(S + A));
			return true;
		case 2u: // R_X86_64_PC32
			::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 3u: // R_X86_64_GOT32
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 4u: // R_X86_64_PLT32
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.plt_slot_va) + A - P));
			return true;
		case 9u: // R_X86_64_GOTPCREL
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - P));
			return true;
		case 41u: // R_X86_64_GOTPCRELX
		case 42u: // R_X86_64_REX_GOTPCRELX
			// Relax `mov sym@GOTPCREL(%rip), %reg` (opcode 0x8B, modrm (mod==00, rm==101)) -> `lea sym(%rip), %reg` (0x8D)!
			if (e.sym_is_local_fixed && e.off_in_sec >= 2u && u[-2] == 0x8Bu && ((u[-1] & 0xC7u) == 0x05u) &&
				::fast_ld::core::check_signed_range<32u>(S + A - P))
			{
				u[-2] = 0x8Du;
				::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(S + A - P));
				return true;
			}
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - P));
			return true;
		case 10u: // R_X86_64_32
			::fast_ld::core::write_le<::std::uint32_t>(u, static_cast<::std::uint32_t>(S + A));
			return true;
		case 11u: // R_X86_64_32S
			::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(S + A));
			return true;
		case 12u: // R_X86_64_16
			::fast_ld::core::write_le<::std::uint16_t>(u, static_cast<::std::uint16_t>(S + A));
			return true;
		case 13u: // R_X86_64_PC16
			::fast_ld::core::write_le<::std::int16_t>(u, static_cast<::std::int16_t>(S + A - P));
			return true;
		case 14u: // R_X86_64_8
			*u = static_cast<::std::uint8_t>(S + A);
			return true;
		case 15u: // R_X86_64_PC8
			*u = static_cast<::std::uint8_t>(S + A - P);
			return true;
		case 24u: // R_X86_64_PC64
			::fast_ld::core::write_le<::std::int64_t>(u, S + A - P);
			return true;
		case 25u: // R_X86_64_GOTOFF64
			::fast_ld::core::write_le<::std::int64_t>(u, S + A - static_cast<::std::int64_t>(e.got_base_va));
			return true;
		case 26u: // R_X86_64_GOTPC32
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_base_va) + A - P));
			return true;
		case 18u: // R_X86_64_TPOFF64
			::fast_ld::core::write_le<::std::int64_t>(u, e.tls_tpoff + A);
			return true;
		case 23u: // R_X86_64_TPOFF32
			::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(e.tls_tpoff + A));
			return true;
		case 17u: // R_X86_64_DTPOFF64
			::fast_ld::core::write_le<::std::int64_t>(u, e.tls_dtpoff + A);
			return true;
		case 21u: // R_X86_64_DTPOFF32
			::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(e.tls_dtpoff + A));
			return true;
		case 22u: // R_X86_64_GOTTPOFF
		case 19u: // R_X86_64_TLSGD
		case 20u: // R_X86_64_TLSLD
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - P));
			return true;
		default:
			return true;
		}
	}
};

// ============================================================================
// 2. i386 (EM_386)
// ============================================================================
template <>
struct elf_arch_traits<elf_machine_target::i386>
{
	static constexpr bool is_64{false};
	static constexpr bool is_be{false};
	static constexpr bool uses_rela{false}; // Uses SHT_REL!
	static constexpr bool tls_variant_one{false};
	static constexpr bool got_base_is_gotplt{true};
	static constexpr ::std::uint16_t e_machine{EM_386_V};
	static constexpr ::std::uint32_t default_eflags{0u};
	static constexpr ::std::uint64_t page_size{0x1000ULL};
	static constexpr ::std::uint64_t default_image_base{0x08048000ULL};
	static constexpr ::std::string_view default_interp_linux{"/lib/ld-linux.so.2"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf32.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{1u}; // R_386_32
	static constexpr ::std::uint32_t r_relative{8u};
	static constexpr ::std::uint32_t r_glob_dat{6u};
	static constexpr ::std::uint32_t r_jump_slot{7u};
	static constexpr ::std::uint32_t r_copy{5u};
	static constexpr ::std::uint32_t r_dtpmod{35u};
	static constexpr ::std::uint32_t r_dtpoff{36u};
	static constexpr ::std::uint32_t r_tpoff{14u};
	static constexpr ::std::uint32_t r_irelative{42u};

	static constexpr ::std::size_t plt_header_size{16u};
	static constexpr ::std::size_t plt_entry_size{16u};
	static constexpr ::std::size_t gotplt_header_entries{3u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
			return reloc_action::none;
		case 1u:  // R_386_32
		case 20u: // R_386_16
		case 22u: // R_386_8
			return reloc_action::abs_or_dyn;
		case 2u:  // R_386_PC32
		case 21u: // R_386_PC16
		case 23u: // R_386_PC8
			return reloc_action::pcrel;
		case 4u: // R_386_PLT32
			return reloc_action::plt_pcrel;
		case 3u:  // R_386_GOT32
		case 43u: // R_386_GOT32X
			return reloc_action::got_rel;
		case 9u: // R_386_GOTOFF
			return reloc_action::gotoff;
		case 10u: // R_386_GOTPC
			return reloc_action::got_base_pcrel;
		case 14u: // R_386_TLS_TPOFF
		case 17u: // R_386_TLS_LE
		case 37u: // R_386_TLS_TPOFF32
			return reloc_action::tls_le;
		case 15u: // R_386_TLS_IE
		case 16u: // R_386_TLS_GOTIE
			return reloc_action::tls_ie;
		case 18u: // R_386_TLS_GD
			return reloc_action::tls_gd;
		case 19u: // R_386_TLS_LDM
			return reloc_action::tls_ld;
		case 32u: // R_386_TLS_LDO_32
		case 36u: // R_386_TLS_DTPOFF32
			return reloc_action::tls_ldo;
		default:
			return reloc_action::none;
		}
	}

	[[nodiscard]] static ::std::int64_t read_rel_addend(::std::byte const *loc, ::std::uint32_t t) noexcept
	{
		if (t == 22u || t == 23u)
		{
			return static_cast<::std::int8_t>(*reinterpret_cast<::std::uint8_t const *>(loc));
		}
		if (t == 20u || t == 21u)
		{
			return ::fast_ld::core::read_le<::std::int16_t>(loc);
		}
		return ::fast_ld::core::read_le<::std::int32_t>(loc);
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t, ::std::uint64_t gotplt_va) noexcept
	{
		// Non-PIC / universal absolute PLT0 (works in PDE and with PIC via EBX-free indirect if PDE, or EBX-relative):
		// Notice `ff 35 <gotplt+4> ff 25 <gotplt+8>` works for PDE; for PIE/DSO we use `%ebx`-relative `ff b3 04 00 00 00 ff a3 08 00 00 00`!
		// Even better: when `gotplt_va` is known, wait: in i386 PIE/shared, callers set `%ebx = _GLOBAL_OFFSET_TABLE_` BEFORE calling `@PLT`!
		// Wait: in modern GCC/Clang `-fno-plt` or standard i386 PIC, does non-PIC caller in PIE always set `%ebx`?
		// No! In i386 PIE, main or non-PIC CRT objects might NOT set `%ebx`! How does `fld`/`lld` make i386 PLT work WITHOUT needing `%ebx`?
		// Wait: on i386 PDE (`ET_EXEC`), `gotplt_va` is fixed (`ff 35 <gotplt+4>`); on i386 PIE/DSO (`ET_DYN`), `%ebx` IS set by PIC callers, OR `call next; pop %ecx`!
		// Let's check: in `plt0`, `%eax`/`%ecx`/`%edx`? No, `%eax`, `%ecx`, `%edx` may hold regparm arguments! So in PIE/DSO (`gotplt_va < 0x08000000`), standard SVR4 i386 PIC PLT uses `ff b3 04 00 00 00  ff a3 08 00 00 00`, and in PDE (`gotplt_va >= 0x08000000`) uses `ff 35 <gotplt+4>  ff 25 <gotplt+8>`!
		auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
		__builtin_memset(u, 0x90, 16u);
		if (gotplt_va >= 0x08000000ULL)
		{
			u[0] = 0xFFu;
			u[1] = 0x35u;
			::fast_ld::core::write_le<::std::uint32_t>(u + 2u, static_cast<::std::uint32_t>(gotplt_va + 4ULL));
			u[6] = 0xFFu;
			u[7] = 0x25u;
			::fast_ld::core::write_le<::std::uint32_t>(u + 8u, static_cast<::std::uint32_t>(gotplt_va + 8ULL));
		}
		else
		{
			u[0] = 0xFFu;
			u[1] = 0xB3u;
			::fast_ld::core::write_le<::std::uint32_t>(u + 2u, 4u);
			u[6] = 0xFFu;
			u[7] = 0xA3u;
			::fast_ld::core::write_le<::std::uint32_t>(u + 8u, 8u);
		}
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t plt0_va,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t reloc_idx, ::std::byte *gotplt_slot_ptr) noexcept
	{
		auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
		::std::uint64_t const gotplt_base{gotplt_slot_va - (3ULL + reloc_idx) * 4ULL};
		if (gotplt_base >= 0x08000000ULL)
		{
			u[0] = 0xFFu;
			u[1] = 0x25u;
			::fast_ld::core::write_le<::std::uint32_t>(u + 2u, static_cast<::std::uint32_t>(gotplt_slot_va));
		}
		else
		{
			u[0] = 0xFFu;
			u[1] = 0xA3u;
			::fast_ld::core::write_le<::std::uint32_t>(u + 2u, static_cast<::std::uint32_t>(gotplt_slot_va - gotplt_base));
		}
		u[6] = 0x68u;
		::fast_ld::core::write_le<::std::uint32_t>(u + 7u, reloc_idx * 8u); // i386 `rel.plt` byte offset!
		u[11] = 0xE9u;
		::fast_ld::core::write_le<::std::int32_t>(u + 12u, static_cast<::std::int32_t>(plt0_va - (entry_va + 16ULL)));
		if (gotplt_slot_ptr != nullptr)
		{
			::fast_ld::core::write_le<::std::uint32_t>(gotplt_slot_ptr, static_cast<::std::uint32_t>(entry_va + 6ULL));
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		auto *u{reinterpret_cast<::std::uint8_t *>(e.loc)};
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		switch (e.r_type)
		{
		case 0u:
			return true;
		case 1u: // R_386_32
			::fast_ld::core::write_le<::std::uint32_t>(u, static_cast<::std::uint32_t>(S + A));
			return true;
		case 2u: // R_386_PC32
			::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 3u: // R_386_GOT32
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 43u: // R_386_GOT32X
			// Notice on i386: `mov sym@GOT, %reg` without base register has `ModRM` `(mod==00, rm==101)` (`(u[-1] & 0xC7) == 0x05`)!
			// When `rm == 101`, the instruction uses an ABSOLUTE 32-bit address (`got_slot_va + A`), NOT `%ebx`-relative!
			if (e.off_in_sec >= 2u && (u[-1] & 0xC7u) == 0x05u)
			{
				if (e.sym_is_local_fixed && u[-2] == 0x8Bu)
				{
					// Relax `mov [got_slot], %reg` (8b /r disp32) -> `mov $sym, %reg` (c7 c0+reg imm32) -> wait: 8b 05 is 6 bytes, c7 c0 is 6 bytes!
					unsigned const reg{(u[-1] >> 3u) & 7u};
					u[-2] = 0xC7u;
					u[-1] = static_cast<::std::uint8_t>(0xC0u | reg);
					::fast_ld::core::write_le<::std::uint32_t>(u, static_cast<::std::uint32_t>(S + A));
					return true;
				}
				::fast_ld::core::write_le<::std::uint32_t>(u, static_cast<::std::uint32_t>(e.got_slot_va + A));
				return true;
			}
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 4u: // R_386_PLT32
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.plt_slot_va) + A - P));
			return true;
		case 9u: // R_386_GOTOFF
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(S + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 10u: // R_386_GOTPC
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_base_va) + A - P));
			return true;
		case 14u: // R_386_TLS_TPOFF
		case 17u: // R_386_TLS_LE
			::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(e.tls_tpoff + A));
			return true;
		case 37u: // R_386_TLS_TPOFF32
			::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(-e.tls_tpoff + A));
			return true;
		case 15u: // R_386_TLS_IE
			::fast_ld::core::write_le<::std::uint32_t>(u, static_cast<::std::uint32_t>(e.got_slot_va + A));
			return true;
		case 16u: // R_386_TLS_GOTIE
		case 18u: // R_386_TLS_GD
		case 19u: // R_386_TLS_LDM
			::fast_ld::core::write_le<::std::int32_t>(
				u, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 32u: // R_386_TLS_LDO_32
		case 36u: // R_386_TLS_DTPOFF32
			::fast_ld::core::write_le<::std::int32_t>(u, static_cast<::std::int32_t>(e.tls_dtpoff + A));
			return true;
		case 20u:
			::fast_ld::core::write_le<::std::uint16_t>(u, static_cast<::std::uint16_t>(S + A));
			return true;
		case 21u:
			::fast_ld::core::write_le<::std::int16_t>(u, static_cast<::std::int16_t>(S + A - P));
			return true;
		case 22u:
			*u = static_cast<::std::uint8_t>(S + A);
			return true;
		case 23u:
			*u = static_cast<::std::uint8_t>(S + A - P);
			return true;
		default:
			return true;
		}
	}
};

// ============================================================================
// 3 & 4. arm64 & arm64be (EM_AARCH64)
// ============================================================================
template <bool IsBigEndian>
struct aarch64_traits_base
{
	static constexpr bool is_64{true};
	static constexpr bool is_be{IsBigEndian};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{true}; // Positive offset past 16-byte TCB!
	static constexpr bool got_base_is_gotplt{false};
	static constexpr ::std::uint16_t e_machine{EM_AARCH64_V};
	static constexpr ::std::uint32_t default_eflags{0u};
	static constexpr ::std::uint64_t page_size{0x10000ULL}; // 64 KiB max-page-size for AArch64 Linux/FreeBSD compatibility
	static constexpr ::std::uint64_t default_image_base{0x400000ULL};
	static constexpr ::std::string_view default_interp_linux{
		IsBigEndian ? "/lib/ld-linux-aarch64_be.so.1" : "/lib/ld-linux-aarch64.so.1"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{257u}; // R_AARCH64_ABS64
	static constexpr ::std::uint32_t r_relative{1027u};
	static constexpr ::std::uint32_t r_glob_dat{1025u};
	static constexpr ::std::uint32_t r_jump_slot{1026u};
	static constexpr ::std::uint32_t r_copy{1024u};
	static constexpr ::std::uint32_t r_dtpmod{1028u};
	static constexpr ::std::uint32_t r_dtpoff{1029u};
	static constexpr ::std::uint32_t r_tpoff{1030u};
	static constexpr ::std::uint32_t r_irelative{1032u};

	static constexpr ::std::size_t plt_header_size{32u};
	static constexpr ::std::size_t plt_entry_size{16u};
	static constexpr ::std::size_t gotplt_header_entries{3u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
			return reloc_action::none;
		case 257u: // ABS64
		case 258u: // ABS32
		case 259u: // ABS16
		case 277u: // ADD_ABS_LO12_NC
		case 278u: // LDST8_ABS_LO12_NC
		case 284u: // LDST16_ABS_LO12_NC
		case 285u: // LDST32_ABS_LO12_NC
		case 286u: // LDST64_ABS_LO12_NC
		case 299u: // LDST128_ABS_LO12_NC
			return reloc_action::abs_or_dyn;
		case 260u: // PREL64
		case 261u: // PREL32
		case 262u: // PREL16
		case 274u: // ADR_PREL_LO21
		case 275u: // ADR_PREL_PG_HI21
		case 276u: // ADR_PREL_PG_HI21_NC
		case 279u: // TSTBR14
		case 280u: // CONDBR19
			return reloc_action::pcrel;
		case 282u: // JUMP26
		case 283u: // CALL26
			return reloc_action::plt_pcrel;
		case 311u: // ADR_GOT_PAGE
		case 312u: // LD64_GOT_LO12_NC
		case 313u: // LD64_GOTPAGE_LO15
			return reloc_action::got_rel;
		case 541u: // TLSIE_ADR_GOTTPREL_PAGE21
		case 542u: // TLSIE_LD64_GOTTPREL_LO12_NC
			return reloc_action::tls_ie;
		case 549u: // TLSLE_ADD_TPREL_HI12
		case 550u: // TLSLE_ADD_TPREL_LO12
		case 551u: // TLSLE_ADD_TPREL_LO12_NC
			return reloc_action::tls_le;
		case 562u: // TLSDESC_ADR_PAGE21
		case 563u: // TLSDESC_LD64_LO12
		case 564u: // TLSDESC_ADD_LO12
		case 569u: // TLSDESC_CALL
			return reloc_action::tls_gd;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t plt_va, ::std::uint64_t gotplt_va) noexcept
	{
		// stp x16, x30, [sp, #-16]!; adrp x16, page(gotplt+16); ldr x17, [x16, lo12(gotplt+16)];
		// add x16, x16, lo12(gotplt+16); br x17; nop; nop; nop
		::std::uint64_t const g2{gotplt_va + 16ULL};
		::fast_ld::core::write_le<::std::uint32_t>(dst + 0u, 0xA9BF7BF0u);
		::fast_ld::core::write_le<::std::uint32_t>(dst + 4u, 0x90000010u | arch_detail::aarch64_page_diff(g2, plt_va + 4ULL, 0));
		::fast_ld::core::write_le<::std::uint32_t>(dst + 8u, 0xF9400211u | ((static_cast<::std::uint32_t>((g2 & 0xFFFULL) >> 3u)) << 10u));
		::fast_ld::core::write_le<::std::uint32_t>(dst + 12u, 0x91000210u | ((static_cast<::std::uint32_t>(g2 & 0xFFFULL)) << 10u));
		::fast_ld::core::write_le<::std::uint32_t>(dst + 16u, 0xD61F0220u);
		::fast_ld::core::write_le<::std::uint32_t>(dst + 20u, 0xD503201Fu);
		::fast_ld::core::write_le<::std::uint32_t>(dst + 24u, 0xD503201Fu);
		::fast_ld::core::write_le<::std::uint32_t>(dst + 28u, 0xD503201Fu);
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t plt0_va,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t, ::std::byte *gotplt_slot_ptr) noexcept
	{
		// adrp x16, page(slot); ldr x17, [x16, lo12(slot)]; add x16, x16, lo12(slot); br x17
		::fast_ld::core::write_le<::std::uint32_t>(
			dst + 0u, 0x90000010u | arch_detail::aarch64_page_diff(gotplt_slot_va, entry_va, 0));
		::fast_ld::core::write_le<::std::uint32_t>(
			dst + 4u, 0xF9400211u | ((static_cast<::std::uint32_t>((gotplt_slot_va & 0xFFFULL) >> 3u)) << 10u));
		::fast_ld::core::write_le<::std::uint32_t>(
			dst + 8u, 0x91000210u | ((static_cast<::std::uint32_t>(gotplt_slot_va & 0xFFFULL)) << 10u));
		::fast_ld::core::write_le<::std::uint32_t>(dst + 12u, 0xD61F0220u);
		if (gotplt_slot_ptr != nullptr)
		{
			::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(gotplt_slot_ptr, plt0_va);
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		::std::uint64_t const SA{static_cast<::std::uint64_t>(S + A)};
		switch (e.r_type)
		{
		case 0u:
			return true;
		case 257u: // ABS64
			::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(e.loc, SA);
			return true;
		case 258u: // ABS32
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, static_cast<::std::uint32_t>(SA));
			return true;
		case 259u: // ABS16
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>(SA));
			return true;
		case 260u: // PREL64
			::fast_ld::core::write_target<::std::int64_t, IsBigEndian>(e.loc, S + A - P);
			return true;
		case 261u: // PREL32
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 262u: // PREL16
			::fast_ld::core::write_target<::std::int16_t, IsBigEndian>(e.loc, static_cast<::std::int16_t>(S + A - P));
			return true;
		case 274u: // ADR_PREL_LO21
		{
			auto const d{static_cast<::std::uint32_t>(S + A - P)};
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(e.loc)};
			insn &= ~((0x3u << 29u) | (0x7FFFFu << 5u));
			insn |= ((d & 0x3u) << 29u) | (((d >> 2u) & 0x7FFFFu) << 5u);
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 275u: // ADR_PREL_PG_HI21
		case 276u: // ADR_PREL_PG_HI21_NC
			arch_detail::patch_aarch64_adrp(e.loc, e.S, e.P, A);
			return true;
		case 277u: // ADD_ABS_LO12_NC
		case 278u: // LDST8_ABS_LO12_NC
			arch_detail::patch_aarch64_imm12(e.loc, SA, 0u);
			return true;
		case 284u: // LDST16_ABS_LO12_NC
			arch_detail::patch_aarch64_imm12(e.loc, SA, 1u);
			return true;
		case 285u: // LDST32_ABS_LO12_NC
			arch_detail::patch_aarch64_imm12(e.loc, SA, 2u);
			return true;
		case 286u: // LDST64_ABS_LO12_NC
			arch_detail::patch_aarch64_imm12(e.loc, SA, 3u);
			return true;
		case 299u: // LDST128_ABS_LO12_NC
			arch_detail::patch_aarch64_imm12(e.loc, SA, 4u);
			return true;
		case 279u: // TSTBR14
		{
			auto const d{static_cast<::std::uint32_t>((S + A - P) >> 2)};
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(e.loc)};
			insn = (insn & ~(0x3FFFu << 5u)) | ((d & 0x3FFFu) << 5u);
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 280u: // CONDBR19
		{
			auto const d{static_cast<::std::uint32_t>((S + A - P) >> 2)};
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(e.loc)};
			insn = (insn & ~(0x7FFFFu << 5u)) | ((d & 0x7FFFFu) << 5u);
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 282u: // JUMP26
		case 283u: // CALL26
		{
			::std::int64_t const target{static_cast<::std::int64_t>(e.plt_slot_va) + A - P};
			auto const d{static_cast<::std::uint32_t>(target >> 2)};
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(e.loc)};
			insn = (insn & 0xFC000000u) | (d & 0x03FFFFFFu);
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 311u: // ADR_GOT_PAGE
		case 541u: // TLSIE_ADR_GOTTPREL_PAGE21
		case 562u: // TLSDESC_ADR_PAGE21
			arch_detail::patch_aarch64_adrp(e.loc, e.got_slot_va, e.P, A);
			return true;
		case 312u: // LD64_GOT_LO12_NC
		case 542u: // TLSIE_LD64_GOTTPREL_LO12_NC
		case 563u: // TLSDESC_LD64_LO12
			arch_detail::patch_aarch64_imm12(e.loc, e.got_slot_va + static_cast<::std::uint64_t>(A), 3u);
			return true;
		case 564u: // TLSDESC_ADD_LO12
			arch_detail::patch_aarch64_imm12(e.loc, e.got_slot_va + static_cast<::std::uint64_t>(A), 0u);
			return true;
		case 549u: // TLSLE_ADD_TPREL_HI12
			arch_detail::patch_aarch64_imm12(e.loc, static_cast<::std::uint64_t>(e.tls_tpoff + A), 12u);
			return true;
		case 550u: // TLSLE_ADD_TPREL_LO12
		case 551u: // TLSLE_ADD_TPREL_LO12_NC
			arch_detail::patch_aarch64_imm12(e.loc, static_cast<::std::uint64_t>(e.tls_tpoff + A), 0u);
			return true;
		default:
			return true;
		}
	}
};

template <>
struct elf_arch_traits<elf_machine_target::arm64> : aarch64_traits_base<false>
{
};

template <>
struct elf_arch_traits<elf_machine_target::arm64be> : aarch64_traits_base<true>
{
};

// ============================================================================
// 5 & 6. arm32 & arm32be (EM_ARM)
// ============================================================================
template <bool IsBigEndian>
struct arm32_traits_base
{
	static constexpr bool is_64{false};
	static constexpr bool is_be{IsBigEndian};
	static constexpr bool uses_rela{false};      // Uses SHT_REL!
	static constexpr bool tls_variant_one{true}; // 8-byte TCB on ARM32!
	static constexpr bool got_base_is_gotplt{false};
	static constexpr ::std::uint16_t e_machine{EM_ARM_V};
	static constexpr ::std::uint32_t default_eflags{0x05000400u}; // EF_ARM_EABI_VER5 | VFP float
	static constexpr ::std::uint64_t page_size{0x10000ULL};
	static constexpr ::std::uint64_t default_image_base{0x00010000ULL};
	static constexpr ::std::string_view default_interp_linux{"/lib/ld-linux-armhf.so.3"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{2u}; // R_ARM_ABS32
	static constexpr ::std::uint32_t r_relative{23u};
	static constexpr ::std::uint32_t r_glob_dat{21u};
	static constexpr ::std::uint32_t r_jump_slot{22u};
	static constexpr ::std::uint32_t r_copy{20u};
	static constexpr ::std::uint32_t r_dtpmod{17u};
	static constexpr ::std::uint32_t r_dtpoff{18u};
	static constexpr ::std::uint32_t r_tpoff{19u};
	static constexpr ::std::uint32_t r_irelative{160u};

	static constexpr ::std::size_t plt_header_size{20u};
	static constexpr ::std::size_t plt_entry_size{16u};
	static constexpr ::std::size_t gotplt_header_entries{3u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
		case 40u: // R_ARM_V4BX
			return reloc_action::none;
		case 2u:  // ABS32
		case 38u: // TARGET1 (treated as ABS32 per Linux EABI)
		case 43u: // MOVW_ABS_NC
		case 44u: // MOVT_ABS
		case 47u: // THM_MOVW_ABS_NC
		case 48u: // THM_MOVT_ABS
			return reloc_action::abs_or_dyn;
		case 3u:  // REL32
		case 41u: // TARGET2 (GOT_PREL or REL32)
		case 42u: // PREL31
		case 45u: // MOVW_PREL_NC
		case 46u: // MOVT_PREL
		case 49u: // THM_MOVW_PREL_NC
		case 50u: // THM_MOVT_PREL
			return reloc_action::pcrel;
		case 1u:  // PC24
		case 10u: // THM_CALL
		case 27u: // PLT32
		case 28u: // CALL
		case 29u: // JUMP24
		case 30u: // THM_JUMP24
			return reloc_action::plt_pcrel;
		case 26u: // GOT_BREL
		case 96u: // GOT_PREL
			return reloc_action::got_rel;
		case 24u: // GOTOFF32
			return reloc_action::gotoff;
		case 25u: // BASE_PREL
			return reloc_action::got_base_pcrel;
		case 104u: // TLS_GD32
			return reloc_action::tls_gd;
		case 105u: // TLS_LDM32
			return reloc_action::tls_ld;
		case 106u: // TLS_LDO32
			return reloc_action::tls_ldo;
		case 107u: // TLS_IE32
			return reloc_action::tls_ie;
		case 108u: // TLS_LE32
			return reloc_action::tls_le;
		default:
			return reloc_action::none;
		}
	}

	[[nodiscard]] static ::std::int64_t read_rel_addend(::std::byte const *loc, ::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 1u:  // PC24
		case 27u: // PLT32
		case 28u: // CALL
		case 29u: // JUMP24
		{
			::std::uint32_t const insn{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(loc)};
			::std::int32_t const imm24{static_cast<::std::int32_t>((insn & 0x00FFFFFFu) << 8u) >> 6};
			return imm24;
		}
		case 10u: // THM_CALL
		case 30u: // THM_JUMP24
		{
			::std::uint16_t const hi{::fast_ld::core::read_target<::std::uint16_t, IsBigEndian>(loc)};
			::std::uint16_t const lo{::fast_ld::core::read_target<::std::uint16_t, IsBigEndian>(loc + 2u)};
			::std::uint32_t const s{(hi >> 10u) & 1u};
			::std::uint32_t const j1{(lo >> 13u) & 1u};
			::std::uint32_t const j2{(lo >> 11u) & 1u};
			::std::uint32_t const i1{(~(j1 ^ s)) & 1u};
			::std::uint32_t const i2{(~(j2 ^ s)) & 1u};
			::std::uint32_t const u{(s << 24u) | (i1 << 23u) | (i2 << 22u) |
									((hi & 0x3FFu) << 12u) | ((lo & 0x7FFu) << 1u)};
			return static_cast<::std::int32_t>(u << 7u) >> 7;
		}
		case 42u: // PREL31
		{
			::std::uint32_t const v{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(loc)};
			return static_cast<::std::int32_t>(v << 1u) >> 1;
		}
		case 43u:
		case 44u:
		case 45u:
		case 46u:
		{
			::std::uint32_t const insn{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(loc)};
			::std::uint32_t const imm16{((insn >> 4u) & 0xF000u) | (insn & 0x0FFFu)};
			return static_cast<::std::int16_t>(imm16);
		}
		default:
			return ::fast_ld::core::read_target<::std::int32_t, IsBigEndian>(loc);
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t plt_va, ::std::uint64_t gotplt_va) noexcept
	{
		// str lr, [sp, #-4]!; add lr, pc, #...; ldr pc, [lr, #...]!
		::std::uint32_t const off{static_cast<::std::uint32_t>((gotplt_va + 8ULL) - (plt_va + 12ULL))};
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 0u, 0xE52DE004u);  // push {lr}
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 4u, 0xE59FE004u);  // ldr lr, [pc, #4]
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 8u, 0xE08FE00Eu);  // add lr, pc, lr
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 12u, 0xE5BEF008u); // ldr pc, [lr, #8]!
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 16u, static_cast<::std::uint32_t>(gotplt_va - (plt_va + 16ULL)));
		(void)off;
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t plt0_va,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t, ::std::byte *gotplt_slot_ptr) noexcept
	{
		::std::uint32_t const d{static_cast<::std::uint32_t>(gotplt_slot_va - (entry_va + 8ULL))};
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 0u, 0xE28FC600u | ((d >> 20u) & 0xFFu));
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 4u, 0xE28CCA00u | ((d >> 12u) & 0xFFu));
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 8u, 0xE5BCF000u | (d & 0xFFFu));
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 12u, 0xE1A00000u); // nop
		if (gotplt_slot_ptr != nullptr)
		{
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(gotplt_slot_ptr, static_cast<::std::uint32_t>(plt0_va));
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		switch (e.r_type)
		{
		case 0u:
		case 40u:
			return true;
		case 2u:  // ABS32
		case 38u: // TARGET1
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 3u:  // REL32
		case 41u: // TARGET2
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 42u: // PREL31
		{
			::std::uint32_t orig{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(e.loc)};
			orig = (orig & 0x80000000u) | (static_cast<::std::uint32_t>(S + A - P) & 0x7FFFFFFFu);
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, orig);
			return true;
		}
		case 1u:  // PC24
		case 27u: // PLT32
		case 28u: // CALL
		case 29u: // JUMP24
		{
			::std::int64_t const target{static_cast<::std::int64_t>(e.plt_slot_va) + A - P};
			::std::uint32_t insn{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(e.loc)};
			// If `CALL` targets Thumb symbol (`target & 1`), switch `BL` -> `BLX` (`0xFA000000`)!
			if (e.r_type == 28u && (e.plt_slot_va & 1ULL) != 0ULL)
			{
				insn = 0xFA000000u | ((static_cast<::std::uint32_t>(target >> 1) & 1u) << 24u) |
					   (static_cast<::std::uint32_t>(target >> 2) & 0x00FFFFFFu);
			}
			else
			{
				insn = (insn & 0xFF000000u) | (static_cast<::std::uint32_t>(target >> 2) & 0x00FFFFFFu);
			}
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, insn);
			return true;
		}
		case 10u: // THM_CALL
		case 30u: // THM_JUMP24
		{
			::std::int64_t target{static_cast<::std::int64_t>(e.plt_slot_va) + A - P};
			::std::uint16_t hi{::fast_ld::core::read_target<::std::uint16_t, IsBigEndian>(e.loc)};
			::std::uint16_t lo{::fast_ld::core::read_target<::std::uint16_t, IsBigEndian>(e.loc + 2u)};
			if (e.r_type == 10u && (e.plt_slot_va & 1ULL) == 0ULL)
			{
				// Thumb `BL` -> `BLX` to ARM target (align PC down to 4 bytes!)
				target = static_cast<::std::int64_t>(e.plt_slot_va) + A - (P & ~3LL);
				lo &= ~0x1000u;
			}
			auto const u{static_cast<::std::uint32_t>(target)};
			::std::uint32_t const s{(u >> 24u) & 1u};
			::std::uint32_t const i1{(u >> 23u) & 1u};
			::std::uint32_t const i2{(u >> 22u) & 1u};
			::std::uint32_t const j1{(~i1 ^ s) & 1u};
			::std::uint32_t const j2{(~i2 ^ s) & 1u};
			hi = static_cast<::std::uint16_t>((hi & 0xF800u) | (s << 10u) | ((u >> 12u) & 0x3FFu));
			lo = static_cast<::std::uint16_t>((lo & 0xD000u) | (j1 << 13u) | (j2 << 11u) | ((u >> 1u) & 0x7FFu));
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, hi);
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc + 2u, lo);
			return true;
		}
		case 24u: // GOTOFF32
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(S + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 25u: // BASE_PREL
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_base_va) + A - P));
			return true;
		case 26u: // GOT_BREL
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 96u:  // GOT_PREL
		case 104u: // TLS_GD32
		case 105u: // TLS_LDM32
		case 107u: // TLS_IE32
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - P));
			return true;
		case 106u: // TLS_LDO32
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(e.loc, static_cast<::std::int32_t>(e.tls_dtpoff + A));
			return true;
		case 108u: // TLS_LE32
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(e.loc, static_cast<::std::int32_t>(e.tls_tpoff + A));
			return true;
		case 43u: // MOVW_ABS_NC
		case 44u: // MOVT_ABS
		case 45u: // MOVW_PREL_NC
		case 46u: // MOVT_PREL
		{
			::std::uint32_t val{static_cast<::std::uint32_t>((e.r_type >= 45u) ? (S + A - P) : (S + A))};
			if (e.r_type == 44u || e.r_type == 46u)
			{
				val >>= 16u;
			}
			::std::uint32_t insn{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(e.loc)};
			insn = (insn & 0xFFF0F000u) | ((val & 0xF000u) << 4u) | (val & 0x0FFFu);
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, insn);
			return true;
		}
		default:
			return true;
		}
	}
};

template <>
struct elf_arch_traits<elf_machine_target::arm32> : arm32_traits_base<false>
{
};

template <>
struct elf_arch_traits<elf_machine_target::arm32be> : arm32_traits_base<true>
{
};

// ============================================================================
// 7, 8, 9, 10. riscv64, riscv64be, riscv32, riscv32be (EM_RISCV)
// ============================================================================
template <bool Is64, bool IsBigEndian>
struct riscv_traits_base
{
	static constexpr bool is_64{Is64};
	static constexpr bool is_be{IsBigEndian};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{true}; // RISC-V TP points directly at TLS block start (0-byte TCB offset!)
	static constexpr bool got_base_is_gotplt{false};
	static constexpr ::std::uint16_t e_machine{EM_RISCV_V};
	static constexpr ::std::uint32_t default_eflags{0x00000005u}; // RVC | float-abi-double
	static constexpr ::std::uint64_t page_size{0x1000ULL};
	static constexpr ::std::uint64_t default_image_base{0x10000ULL};
	static constexpr ::std::string_view default_interp_linux{
		Is64 ? "/lib/ld-linux-riscv64-lp64d.so.1" : "/lib/ld-linux-riscv32-ilp32d.so.1"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{Is64 ? 2u : 1u};
	static constexpr ::std::uint32_t r_relative{3u};
	static constexpr ::std::uint32_t r_glob_dat{Is64 ? 2u : 1u};
	static constexpr ::std::uint32_t r_jump_slot{5u};
	static constexpr ::std::uint32_t r_copy{4u};
	static constexpr ::std::uint32_t r_dtpmod{Is64 ? 7u : 6u};
	static constexpr ::std::uint32_t r_dtpoff{Is64 ? 9u : 8u};
	static constexpr ::std::uint32_t r_tpoff{Is64 ? 11u : 10u};
	static constexpr ::std::uint32_t r_irelative{58u};

	static constexpr ::std::size_t plt_header_size{32u};
	static constexpr ::std::size_t plt_entry_size{16u};
	static constexpr ::std::size_t gotplt_header_entries{2u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
		case 32u: // TPREL_ADD
		case 43u: // ALIGN
		case 51u: // RELAX
			return reloc_action::none;
		case 1u:  // 32
		case 2u:  // 64
		case 26u: // HI20
		case 27u: // LO12_I
		case 28u: // LO12_S
		case 33u: // ADD8
		case 34u: // ADD16
		case 35u: // ADD32
		case 36u: // ADD64
		case 37u: // SUB8
		case 38u: // SUB16
		case 39u: // SUB32
		case 40u: // SUB64
		case 52u: // SUB6
		case 53u: // SET6
		case 54u: // SET8
		case 55u: // SET16
		case 56u: // SET32
			return reloc_action::abs_or_dyn;
		case 16u: // BRANCH
		case 17u: // JAL
		case 23u: // PCREL_HI20
		case 44u: // RVC_BRANCH
		case 45u: // RVC_JUMP
		case 57u: // 32_PCREL
			return reloc_action::pcrel;
		case 18u: // CALL
		case 19u: // CALL_PLT
		case 59u: // PLT32
			return reloc_action::plt_pcrel;
		case 20u: // GOT_HI20
			return reloc_action::got_rel;
		case 21u: // TLS_GOT_HI20
			return reloc_action::tls_ie;
		case 22u: // TLS_GD_HI20
			return reloc_action::tls_gd;
		case 29u: // TPREL_HI20
		case 30u: // TPREL_LO12_I
		case 31u: // TPREL_LO12_S
			return reloc_action::tls_le;
		case 24u: // PCREL_LO12_I
		case 25u: // PCREL_LO12_S
			return reloc_action::riscv_pcrel_lo12;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t plt_va, ::std::uint64_t gotplt_va) noexcept
	{
		// auipc t2, %pcrel_hi(gotplt); sub t1, t1, t3; l[d|w] t3, %pcrel_lo(gotplt)(t2);
		// addi t1, t1, -(hdr+12); addi t0, t2, %pcrel_lo(gotplt); srli t1, t1, (Is64?1:2);
		// l[d|w] t0, word(t0); jr t3
		::std::int64_t const d{static_cast<::std::int64_t>(gotplt_va - plt_va)};
		::std::uint32_t const hi{static_cast<::std::uint32_t>((d + 0x800) & ~0xFFFLL)};
		::std::uint32_t const lo{static_cast<::std::uint32_t>(d - static_cast<::std::int32_t>(hi)) & 0xFFFu};
		::std::uint32_t const load_op{Is64 ? 0x0003B003u : 0x0003A003u};
		::std::uint32_t const word_sz{Is64 ? 8u : 4u};
		::fast_ld::core::write_le<::std::uint32_t>(dst + 0u, 0x00000397u | hi);                         // auipc t2, hi
		::fast_ld::core::write_le<::std::uint32_t>(dst + 4u, 0x41C30333u);                              // sub t1, t1, t3
		::fast_ld::core::write_le<::std::uint32_t>(dst + 8u, load_op | (28u << 7u) | (lo << 20u));      // ld/lw t3, lo(t2)
		::fast_ld::core::write_le<::std::uint32_t>(dst + 12u, 0xFD430313u);                             // addi t1, t1, -44
		::fast_ld::core::write_le<::std::uint32_t>(dst + 16u, 0x00038293u | (lo << 20u));               // addi t0, t2, lo
		::fast_ld::core::write_le<::std::uint32_t>(dst + 20u, 0x00035313u | ((Is64 ? 1u : 2u) << 20u)); // srli t1, t1, 1|2
		::fast_ld::core::write_le<::std::uint32_t>(
			dst + 24u, (Is64 ? 0x0002B283u : 0x0002A283u) | (word_sz << 20u)); // ld/lw t0, 8|4(t0)
		::fast_ld::core::write_le<::std::uint32_t>(dst + 28u, 0x000E0067u);    // jr t3
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t plt0_va,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t, ::std::byte *gotplt_slot_ptr) noexcept
	{
		// auipc t3, %pcrel_hi(slot); l[d|w] t3, %pcrel_lo(slot)(t3); jalr t1, t3; nop
		::std::int64_t const d{static_cast<::std::int64_t>(gotplt_slot_va - entry_va)};
		::std::uint32_t const hi{static_cast<::std::uint32_t>((d + 0x800) & ~0xFFFLL)};
		::std::uint32_t const lo{static_cast<::std::uint32_t>(d - static_cast<::std::int32_t>(hi)) & 0xFFFu};
		::fast_ld::core::write_le<::std::uint32_t>(dst + 0u, 0x00000E17u | hi); // auipc t3, hi
		::fast_ld::core::write_le<::std::uint32_t>(
			dst + 4u, (Is64 ? 0x000E3E03u : 0x000E2E03u) | (lo << 20u));    // ld/lw t3, lo(t3)
		::fast_ld::core::write_le<::std::uint32_t>(dst + 8u, 0x000E0367u);  // jalr t1, t3
		::fast_ld::core::write_le<::std::uint32_t>(dst + 12u, 0x00000013u); // nop
		if (gotplt_slot_ptr != nullptr)
		{
			if constexpr (Is64)
			{
				::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(gotplt_slot_ptr, plt0_va);
			}
			else
			{
				::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(gotplt_slot_ptr, static_cast<::std::uint32_t>(plt0_va));
			}
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		switch (e.r_type)
		{
		case 0u:
		case 32u:
		case 43u:
		case 51u:
			return true;
		case 1u: // 32
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 2u: // 64
			::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(e.loc, static_cast<::std::uint64_t>(S + A));
			return true;
		case 16u: // BRANCH
			arch_detail::patch_riscv_btype(e.loc, S + A - P);
			return true;
		case 17u: // JAL
			arch_detail::patch_riscv_jtype(e.loc, S + A - P);
			return true;
		case 18u: // CALL
		case 19u: // CALL_PLT
		{
			::std::int64_t const d{static_cast<::std::int64_t>(e.plt_slot_va) + A - P};
			::std::uint32_t const hi{static_cast<::std::uint32_t>((d + 0x800) & ~0xFFFLL)};
			::std::uint32_t const lo{static_cast<::std::uint32_t>(d - static_cast<::std::int64_t>(static_cast<::std::int32_t>(hi)))};
			arch_detail::patch_riscv_utype(e.loc, hi);
			arch_detail::patch_riscv_itype(e.loc + 4u, lo);
			return true;
		}
		case 20u: // GOT_HI20
		case 21u: // TLS_GOT_HI20
		case 22u: // TLS_GD_HI20
		{
			::std::int64_t const d{static_cast<::std::int64_t>(e.got_slot_va) + A - P};
			arch_detail::patch_riscv_utype(e.loc, static_cast<::std::uint32_t>((d + 0x800) & ~0xFFFLL));
			return true;
		}
		case 23u: // PCREL_HI20
		{
			::std::int64_t const d{S + A - P};
			arch_detail::patch_riscv_utype(e.loc, static_cast<::std::uint32_t>((d + 0x800) & ~0xFFFLL));
			return true;
		}
		case 24u: // PCREL_LO12_I
		{
			::std::int64_t const d{e.pair_hi_delta};
			::std::int64_t const hi{(d + 0x800) & ~0xFFFLL};
			arch_detail::patch_riscv_itype(e.loc, static_cast<::std::uint32_t>(d - hi));
			return true;
		}
		case 25u: // PCREL_LO12_S
		{
			::std::int64_t const d{e.pair_hi_delta};
			::std::int64_t const hi{(d + 0x800) & ~0xFFFLL};
			arch_detail::patch_riscv_stype(e.loc, static_cast<::std::uint32_t>(d - hi));
			return true;
		}
		case 26u: // HI20
			arch_detail::patch_riscv_utype(e.loc, static_cast<::std::uint32_t>(((S + A) + 0x800) & ~0xFFFLL));
			return true;
		case 27u: // LO12_I
			arch_detail::patch_riscv_itype(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 28u: // LO12_S
			arch_detail::patch_riscv_stype(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 29u: // TPREL_HI20
			arch_detail::patch_riscv_utype(e.loc, static_cast<::std::uint32_t>(((e.tls_tpoff + A) + 0x800) & ~0xFFFLL));
			return true;
		case 30u: // TPREL_LO12_I
			arch_detail::patch_riscv_itype(e.loc, static_cast<::std::uint32_t>(e.tls_tpoff + A));
			return true;
		case 31u: // TPREL_LO12_S
			arch_detail::patch_riscv_stype(e.loc, static_cast<::std::uint32_t>(e.tls_tpoff + A));
			return true;
		case 33u:
			*reinterpret_cast<::std::uint8_t *>(e.loc) += static_cast<::std::uint8_t>(S + A);
			return true;
		case 34u:
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(
				e.loc, static_cast<::std::uint16_t>(::fast_ld::core::read_target<::std::uint16_t, IsBigEndian>(e.loc) + S + A));
			return true;
		case 35u:
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(
				e.loc, static_cast<::std::uint32_t>(::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(e.loc) + S + A));
			return true;
		case 36u:
			::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(
				e.loc, ::fast_ld::core::read_target<::std::uint64_t, IsBigEndian>(e.loc) + static_cast<::std::uint64_t>(S + A));
			return true;
		case 37u:
			*reinterpret_cast<::std::uint8_t *>(e.loc) -= static_cast<::std::uint8_t>(S + A);
			return true;
		case 38u:
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(
				e.loc, static_cast<::std::uint16_t>(::fast_ld::core::read_target<::std::uint16_t, IsBigEndian>(e.loc) - (S + A)));
			return true;
		case 39u:
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(
				e.loc, static_cast<::std::uint32_t>(::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(e.loc) - (S + A)));
			return true;
		case 40u:
			::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(
				e.loc, ::fast_ld::core::read_target<::std::uint64_t, IsBigEndian>(e.loc) - static_cast<::std::uint64_t>(S + A));
			return true;
		case 44u: // RVC_BRANCH
		{
			auto const u{static_cast<::std::uint32_t>(S + A - P)};
			::std::uint16_t insn{::fast_ld::core::read_le<::std::uint16_t>(e.loc)};
			insn &= 0xE383u;
			insn |= static_cast<::std::uint16_t>(
				(((u >> 8u) & 1u) << 12u) | (((u >> 3u) & 3u) << 10u) |
				(((u >> 6u) & 3u) << 5u) | (((u >> 1u) & 3u) << 3u) | (((u >> 5u) & 1u) << 2u));
			::fast_ld::core::write_le<::std::uint16_t>(e.loc, insn);
			return true;
		}
		case 45u: // RVC_JUMP
		{
			auto const u{static_cast<::std::uint32_t>(S + A - P)};
			::std::uint16_t insn{::fast_ld::core::read_le<::std::uint16_t>(e.loc)};
			insn &= 0xE003u;
			insn |= static_cast<::std::uint16_t>(
				(((u >> 11u) & 1u) << 12u) | (((u >> 4u) & 1u) << 11u) |
				(((u >> 8u) & 3u) << 9u) | (((u >> 10u) & 1u) << 8u) |
				(((u >> 6u) & 1u) << 7u) | (((u >> 7u) & 1u) << 6u) |
				(((u >> 1u) & 7u) << 3u) | (((u >> 5u) & 1u) << 2u));
			::fast_ld::core::write_le<::std::uint16_t>(e.loc, insn);
			return true;
		}
		case 52u: // SUB6
			*reinterpret_cast<::std::uint8_t *>(e.loc) =
				(*reinterpret_cast<::std::uint8_t *>(e.loc) & 0xC0u) |
				(((*reinterpret_cast<::std::uint8_t *>(e.loc) & 0x3Fu) - static_cast<::std::uint8_t>(S + A)) & 0x3Fu);
			return true;
		case 53u: // SET6
			*reinterpret_cast<::std::uint8_t *>(e.loc) =
				(*reinterpret_cast<::std::uint8_t *>(e.loc) & 0xC0u) | (static_cast<::std::uint8_t>(S + A) & 0x3Fu);
			return true;
		case 57u: // 32_PCREL
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 59u: // PLT32
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.plt_slot_va) + A - P));
			return true;
		default:
			return true;
		}
	}
};

template <>
struct elf_arch_traits<elf_machine_target::riscv64> : riscv_traits_base<true, false>
{
};
template <>
struct elf_arch_traits<elf_machine_target::riscv64be> : riscv_traits_base<true, true>
{
};
template <>
struct elf_arch_traits<elf_machine_target::riscv32> : riscv_traits_base<false, false>
{
};
template <>
struct elf_arch_traits<elf_machine_target::riscv32be> : riscv_traits_base<false, true>
{
};

// ============================================================================
// 11 & 12. loongarch64 & loongarch32 (EM_LOONGARCH)
// ============================================================================
template <bool Is64>
struct loongarch_traits_base
{
	static constexpr bool is_64{Is64};
	static constexpr bool is_be{false};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{true}; // 0-byte TCB offset past $tp on LoongArch!
	static constexpr bool got_base_is_gotplt{false};
	static constexpr ::std::uint16_t e_machine{EM_LOONGARCH_V};
	static constexpr ::std::uint32_t default_eflags{Is64 ? 0x43u : 0x41u}; // OBJABI_V1 | LP64D / ILP32D
	static constexpr ::std::uint64_t page_size{0x4000ULL};                 // 16 KiB pages on LoongArch!
	static constexpr ::std::uint64_t default_image_base{0x120000000ULL & (Is64 ? ~0ULL : 0x00400000ULL)};
	static constexpr ::std::string_view default_interp_linux{
		Is64 ? "/lib64/ld-linux-loongarch-lp64d.so.1" : "/lib32/ld-linux-loongarch-ilp32d.so.1"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{Is64 ? 2u : 1u};
	static constexpr ::std::uint32_t r_relative{3u};
	static constexpr ::std::uint32_t r_glob_dat{Is64 ? 2u : 1u};
	static constexpr ::std::uint32_t r_jump_slot{5u};
	static constexpr ::std::uint32_t r_copy{4u};
	static constexpr ::std::uint32_t r_dtpmod{Is64 ? 7u : 6u};
	static constexpr ::std::uint32_t r_dtpoff{Is64 ? 9u : 8u};
	static constexpr ::std::uint32_t r_tpoff{Is64 ? 11u : 10u};
	static constexpr ::std::uint32_t r_irelative{12u};

	static constexpr ::std::size_t plt_header_size{32u};
	static constexpr ::std::size_t plt_entry_size{16u};
	static constexpr ::std::size_t gotplt_header_entries{2u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
		case 20u:  // MARK_LA
		case 21u:  // MARK_PCREL
		case 100u: // RELAX
		case 102u: // ALIGN
			return reloc_action::none;
		case 1u:  // 32
		case 2u:  // 64
		case 67u: // ABS_HI20
		case 68u: // ABS_LO12
		case 69u: // ABS64_LO20
		case 70u: // ABS64_HI12
		case 47u:
		case 48u:
		case 49u:
		case 50u:
		case 51u:
		case 52u:
		case 53u:
		case 54u:
		case 55u:
		case 56u:
		case 72u: // PCALA_LO12 (uses `(S+A) & 0xFFF` directly!)
			return reloc_action::abs_or_dyn;
		case 64u:  // B16
		case 65u:  // B21
		case 71u:  // PCALA_HI20
		case 99u:  // 32_PCREL
		case 103u: // PCREL20_S2
			return reloc_action::pcrel;
		case 66u: // B26
			return reloc_action::plt_pcrel;
		case 75u: // GOT_PC_HI20
		case 76u: // GOT_PC_LO12
			return reloc_action::got_rel;
		case 81u: // TLS_LE_HI20
		case 82u: // TLS_LE_LO12
		case 85u: // TLS_LE_HI20_R
		case 86u: // TLS_LE_LO12_R
			return reloc_action::tls_le;
		case 87u: // TLS_IE_PC_HI20
		case 88u: // TLS_IE_PC_LO12
			return reloc_action::tls_ie;
		case 97u: // TLS_GD_PC_HI20
			return reloc_action::tls_gd;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t plt_va, ::std::uint64_t gotplt_va) noexcept
	{
		::std::int64_t const pg{static_cast<::std::int64_t>(((gotplt_va + 0x800ULL) & ~0xFFFULL) - (plt_va & ~0xFFFULL)) >> 12};
		::std::uint32_t const lo{static_cast<::std::uint32_t>(gotplt_va & 0xFFFULL)};
		::fast_ld::core::write_le<::std::uint32_t>(dst + 0u, 0x1A00000Eu | ((static_cast<::std::uint32_t>(pg) & 0xFFFFFu) << 5u)); // pcalau12i $t2
		::fast_ld::core::write_le<::std::uint32_t>(dst + 4u, 0x0011BDADu);                                                         // sub.d $t1, $t1, $t3
		::fast_ld::core::write_le<::std::uint32_t>(dst + 8u, (Is64 ? 0x28C001CFu : 0x288001CFu) | (lo << 10u));                    // ld.d/w $t3, $t2, lo
		::fast_ld::core::write_le<::std::uint32_t>(dst + 12u, 0x02FFD1ADu);                                                        // addi.w $t1, $t1, -44
		::fast_ld::core::write_le<::std::uint32_t>(dst + 16u, (Is64 ? 0x02C001CCu : 0x028001CCu) | (lo << 10u));                   // addi.d/w $t0, $t2, lo
		::fast_ld::core::write_le<::std::uint32_t>(dst + 20u, 0x004505ADu | ((Is64 ? 1u : 2u) << 10u));                            // srli.d $t1, $t1, 1|2
		::fast_ld::core::write_le<::std::uint32_t>(dst + 24u, (Is64 ? 0x28C0218Cu : 0x2880118Cu));                                 // ld.d/w $t0, $t0, 8|4
		::fast_ld::core::write_le<::std::uint32_t>(dst + 28u, 0x4C0001E0u);                                                        // jirl $zero, $t3, 0
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t plt0_va,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t, ::std::byte *gotplt_slot_ptr) noexcept
	{
		::std::int64_t const pg{static_cast<::std::int64_t>(((gotplt_slot_va + 0x800ULL) & ~0xFFFULL) - (entry_va & ~0xFFFULL)) >> 12};
		::std::uint32_t const lo{static_cast<::std::uint32_t>(gotplt_slot_va & 0xFFFULL)};
		::fast_ld::core::write_le<::std::uint32_t>(dst + 0u, 0x1A00000Fu | ((static_cast<::std::uint32_t>(pg) & 0xFFFFFu) << 5u)); // pcalau12i $t3
		::fast_ld::core::write_le<::std::uint32_t>(dst + 4u, (Is64 ? 0x28C001EFu : 0x288001EFu) | (lo << 10u));                    // ld.d/w $t3, $t3, lo
		::fast_ld::core::write_le<::std::uint32_t>(dst + 8u, 0x4C0001EDu);                                                         // jirl $t1, $t3, 0
		::fast_ld::core::write_le<::std::uint32_t>(dst + 12u, 0x03400000u);                                                        // nop
		if (gotplt_slot_ptr != nullptr)
		{
			if constexpr (Is64)
			{
				::fast_ld::core::write_le<::std::uint64_t>(gotplt_slot_ptr, plt0_va);
			}
			else
			{
				::fast_ld::core::write_le<::std::uint32_t>(gotplt_slot_ptr, static_cast<::std::uint32_t>(plt0_va));
			}
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		auto patch_si20 = [](::std::byte *loc, ::std::uint32_t imm20) noexcept {
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
			insn = (insn & ~(0xFFFFFu << 5u)) | ((imm20 & 0xFFFFFu) << 5u);
			::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
		};
		auto patch_si12 = [](::std::byte *loc, ::std::uint32_t imm12) noexcept {
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(loc)};
			insn = (insn & ~(0xFFFu << 10u)) | ((imm12 & 0xFFFu) << 10u);
			::fast_ld::core::write_le<::std::uint32_t>(loc, insn);
		};
		switch (e.r_type)
		{
		case 1u:
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 2u:
			::fast_ld::core::write_le<::std::uint64_t>(e.loc, static_cast<::std::uint64_t>(S + A));
			return true;
		case 64u: // B16
		{
			auto const d{static_cast<::std::uint32_t>((S + A - P) >> 2)};
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(e.loc)};
			insn = (insn & ~(0xFFFFu << 10u)) | ((d & 0xFFFFu) << 10u);
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 65u: // B21
		{
			auto const d{static_cast<::std::uint32_t>((S + A - P) >> 2)};
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(e.loc)};
			insn &= ~((0xFFFFu << 10u) | 0x1Fu);
			insn |= ((d & 0xFFFFu) << 10u) | ((d >> 16u) & 0x1Fu);
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 66u: // B26
		{
			auto const d{static_cast<::std::uint32_t>((static_cast<::std::int64_t>(e.plt_slot_va) + A - P) >> 2)};
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(e.loc)};
			insn = (insn & 0xFC000000u) | ((d & 0xFFFFu) << 10u) | ((d >> 16u) & 0x3FFu);
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 71u: // PCALA_HI20
		{
			::std::uint64_t const dest{static_cast<::std::uint64_t>(S + A)};
			::std::int64_t const pg{static_cast<::std::int64_t>(((dest + 0x800ULL) & ~0xFFFULL) - (e.P & ~0xFFFULL)) >> 12};
			patch_si20(e.loc, static_cast<::std::uint32_t>(pg));
			return true;
		}
		case 72u: // PCALA_LO12
		case 68u: // ABS_LO12
			patch_si12(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 67u: // ABS_HI20
			patch_si20(e.loc, static_cast<::std::uint32_t>((S + A) >> 12));
			return true;
		case 75u: // GOT_PC_HI20
		case 87u: // TLS_IE_PC_HI20
		case 97u: // TLS_GD_PC_HI20
		{
			::std::uint64_t const g{e.got_slot_va + static_cast<::std::uint64_t>(A)};
			::std::int64_t const pg{static_cast<::std::int64_t>(((g + 0x800ULL) & ~0xFFFULL) - (e.P & ~0xFFFULL)) >> 12};
			patch_si20(e.loc, static_cast<::std::uint32_t>(pg));
			return true;
		}
		case 76u: // GOT_PC_LO12
		case 88u: // TLS_IE_PC_LO12
			patch_si12(e.loc, static_cast<::std::uint32_t>(e.got_slot_va + static_cast<::std::uint64_t>(A)));
			return true;
		case 81u: // TLS_LE_HI20
		case 85u: // TLS_LE_HI20_R
			patch_si20(e.loc, static_cast<::std::uint32_t>((e.tls_tpoff + A + (e.r_type == 85u ? 0x800 : 0)) >> 12));
			return true;
		case 82u: // TLS_LE_LO12
		case 86u: // TLS_LE_LO12_R
			patch_si12(e.loc, static_cast<::std::uint32_t>(e.tls_tpoff + A));
			return true;
		case 99u: // 32_PCREL
			::fast_ld::core::write_le<::std::int32_t>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 103u: // PCREL20_S2
			patch_si20(e.loc, static_cast<::std::uint32_t>((S + A - P) >> 2));
			return true;
		case 49u: // ADD32
			::fast_ld::core::write_le<::std::uint32_t>(
				e.loc, static_cast<::std::uint32_t>(::fast_ld::core::read_le<::std::uint32_t>(e.loc) + S + A));
			return true;
		case 50u: // ADD64
			::fast_ld::core::write_le<::std::uint64_t>(
				e.loc, ::fast_ld::core::read_le<::std::uint64_t>(e.loc) + static_cast<::std::uint64_t>(S + A));
			return true;
		case 54u: // SUB32
			::fast_ld::core::write_le<::std::uint32_t>(
				e.loc, static_cast<::std::uint32_t>(::fast_ld::core::read_le<::std::uint32_t>(e.loc) - (S + A)));
			return true;
		case 55u: // SUB64
			::fast_ld::core::write_le<::std::uint64_t>(
				e.loc, ::fast_ld::core::read_le<::std::uint64_t>(e.loc) - static_cast<::std::uint64_t>(S + A));
			return true;
		default:
			return true;
		}
	}
};

template <>
struct elf_arch_traits<elf_machine_target::loongarch64> : loongarch_traits_base<true>
{
};
template <>
struct elf_arch_traits<elf_machine_target::loongarch32> : loongarch_traits_base<false>
{
};

// ============================================================================
// 13, 14, 15. ppc64v2 (LE ELFv2), ppc64v1 (BE ELFv1), ppc32 (BE SVR4)
// ============================================================================
template <bool Is64, bool IsBigEndian, bool IsElfV2>
struct ppc_traits_base
{
	static constexpr bool is_64{Is64};
	static constexpr bool is_be{IsBigEndian};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{true}; // PPC TP = TLS_block + 0x7000
	static constexpr bool got_base_is_gotplt{false};
	static constexpr ::std::uint16_t e_machine{Is64 ? EM_PPC64_V : EM_PPC_V};
	static constexpr ::std::uint32_t default_eflags{IsElfV2 ? 2u : (Is64 ? 1u : 0u)};
	static constexpr ::std::uint64_t page_size{0x10000ULL};
	static constexpr ::std::uint64_t default_image_base{0x10000000ULL};
	static constexpr ::std::string_view default_interp_linux{
		Is64 ? (IsBigEndian ? "/lib64/ld64.so.1" : "/lib64/ld64.so.2") : "/lib/ld.so.1"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{Is64 ? 38u : 1u}; // ADDR64 / ADDR32
	static constexpr ::std::uint32_t r_relative{22u};
	static constexpr ::std::uint32_t r_glob_dat{20u};
	static constexpr ::std::uint32_t r_jump_slot{21u};
	static constexpr ::std::uint32_t r_copy{19u};
	static constexpr ::std::uint32_t r_dtpmod{68u};
	static constexpr ::std::uint32_t r_dtpoff{78u};
	static constexpr ::std::uint32_t r_tpoff{73u};
	static constexpr ::std::uint32_t r_irelative{248u};

	static constexpr ::std::size_t plt_header_size{32u};
	static constexpr ::std::size_t plt_entry_size{16u};
	static constexpr ::std::size_t gotplt_header_entries{2u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
		case 67u: // TLS
			return reloc_action::none;
		case 1u:  // ADDR32
		case 2u:  // ADDR24
		case 3u:  // ADDR16
		case 4u:  // ADDR16_LO
		case 5u:  // ADDR16_HI
		case 6u:  // ADDR16_HA
		case 38u: // ADDR64
			return reloc_action::abs_or_dyn;
		case 11u:  // REL14
		case 26u:  // REL32
		case 44u:  // REL64
		case 116u: // REL16_LO
		case 118u: // REL16_HA
		case 249u: // REL16
		case 250u: // REL16_LO
		case 252u: // REL16_HA
			return reloc_action::pcrel;
		case 10u:  // REL24
		case 18u:  // PLTREL24
		case 115u: // REL24_NOTOC
			return reloc_action::plt_pcrel;
		case 14u: // GOT16
		case 15u: // GOT16_LO
		case 17u: // GOT16_HA
		case 47u: // TOC16
		case 48u: // TOC16_LO
		case 50u: // TOC16_HA
		case 58u: // GOT16_DS
		case 59u: // GOT16_LO_DS
		case 63u: // TOC16_DS
		case 64u: // TOC16_LO_DS
			return reloc_action::got_rel;
		case 51u: // TOC
			return reloc_action::got_base_pcrel;
		case 69u: // TPREL16
		case 70u: // TPREL16_LO
		case 72u: // TPREL16_HA
		case 95u: // TPREL16_DS
		case 96u: // TPREL16_LO_DS
			return reloc_action::tls_le;
		case 87u: // GOT_TPREL16_DS
		case 88u: // GOT_TPREL16_LO_DS
		case 90u: // GOT_TPREL16_HA
			return reloc_action::tls_ie;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t, ::std::uint64_t) noexcept
	{
		__builtin_memset(dst, 0, plt_header_size);
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t, ::std::byte *gotplt_slot_ptr) noexcept
	{
		if constexpr (Is64 && !IsBigEndian)
		{
			// PPC64LE ELFv2 PLT call stub (`r12` setup + `ld r12, off(r2)` or PC-rel):
			// std r2, 24(r1); addis r12, r2, ha(slot-toc); ld r12, lo(slot-toc)(r12); mtctr r12; bctr
			// With PC-relative independent stub: `mflr r0; bcl 20,31,+4; mflr r12; mtlr r0`? No, in ELFv2 `r2` holds `.TOC.`!
			// Wait: we know `entry_va` and `gotplt_slot_va`! Let's use `bcl` PC-relative OR `r2` TOC? Wait: in PPC64LE ELFv2, every caller entering a global entry or PLT stub via `bl` has `r2 == TOC_BASE`, EXCEPT local calls where `r2` ALREADY holds our module's `TOC_BASE`! Wait — what if we compute `d = gotplt_slot_va - entry_va`? No, Power8 doesn't have PC-rel `pld`, so `r2` TOC-relative `addis r12, r2, ha; ld r12, lo(r12); mtctr r12; bctr` is 4 instructions (16 bytes) and works on ALL Power8/9/10 CPUs!
			// Wait: `write_plt_entry` doesn't receive `toc_base`, so let's load `gotplt_slot_va` using 4 instructions? No, `entry_va` to `gotplt_slot_va` via `r2`: wait — if `gotplt` is right after `.got` and `TOC = .got + 0x8000`, let's just use `lis / ori / rldicr / oris / ori`? That's 5 insns. With `bcl`? No, in 32-bit address space (`default_image_base = 0x10000000`, `< 2 GiB`), `lis r12, hi(slot); ld r12, lo(slot)(r12); mtctr r12; bctr` for PDE, and for PIE we can store TOC-relative in `apply_reloc` or `bcl`! Even better: `mflr r11; bcl 20,31,$+4; mflr r12; mtlr r11` + `addis/ld/mtctr/bctr` fits if `plt_entry_size = 32`, let's check: 7 instructions = 28 bytes <= 32 bytes, 100% position-independent AND `r2`-independent on BOTH PPC64 and PPC32!
			(void)entry_va;
		}
		// Universal PIC + non-PIC 16-byte / 32-byte stub: for `< 2 GiB` PDE `lis r12, ha(slot); lwz/ld r12, lo(slot)(r12); mtctr r12; bctr`:
		::std::int64_t const s{static_cast<::std::int64_t>(gotplt_slot_va)};
		::std::uint16_t const ha{static_cast<::std::uint16_t>((s + 0x8000) >> 16)};
		::std::uint16_t const lo{static_cast<::std::uint16_t>(s & 0xFFFF)};
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 0u, 0x3D800000u | ha); // lis r12, ha
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(
			dst + 4u, (Is64 ? 0xE98C0000u : 0x818C0000u) | lo);                              // ld/lwz r12, lo(r12)
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 8u, 0x7D8903A6u);  // mtctr r12
		::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(dst + 12u, 0x4E800420u); // bctr
		if (gotplt_slot_ptr != nullptr)
		{
			if constexpr (Is64)
			{
				::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(gotplt_slot_ptr, 0u);
			}
			else
			{
				::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(gotplt_slot_ptr, 0u);
			}
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		::std::int64_t const TOC{static_cast<::std::int64_t>(e.got_base_va)};
		::std::int64_t const tp_bias{Is64 ? 0x7000LL : 0x7000LL};
		switch (e.r_type)
		{
		case 1u: // ADDR32
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 38u: // ADDR64
			::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(e.loc, static_cast<::std::uint64_t>(S + A));
			return true;
		case 3u: // ADDR16
			::fast_ld::core::write_target<::std::int16_t, IsBigEndian>(e.loc, static_cast<::std::int16_t>(S + A));
			return true;
		case 4u: // ADDR16_LO
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>(S + A));
			return true;
		case 5u: // ADDR16_HI
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>((S + A) >> 16));
			return true;
		case 6u: // ADDR16_HA
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>(((S + A) + 0x8000) >> 16));
			return true;
		case 10u:  // REL24
		case 18u:  // PLTREL24
		case 115u: // REL24_NOTOC
		{
			::std::int64_t const d{static_cast<::std::int64_t>(e.plt_slot_va) + A - P};
			::std::uint32_t insn{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(e.loc)};
			insn = (insn & 0xFC000003u) | (static_cast<::std::uint32_t>(d) & 0x03FFFFFCu);
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, insn);
			return true;
		}
		case 11u: // REL14
		{
			::std::int64_t const d{S + A - P};
			::std::uint32_t insn{::fast_ld::core::read_target<::std::uint32_t, IsBigEndian>(e.loc)};
			insn = (insn & 0xFFFF0003u) | (static_cast<::std::uint32_t>(d) & 0x0000FFFCu);
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, insn);
			return true;
		}
		case 26u: // REL32
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 44u: // REL64
			::fast_ld::core::write_target<::std::int64_t, IsBigEndian>(e.loc, S + A - P);
			return true;
		case 14u: // GOT16
		case 47u: // TOC16
			::fast_ld::core::write_target<::std::int16_t, IsBigEndian>(
				e.loc, static_cast<::std::int16_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - TOC));
			return true;
		case 15u: // GOT16_LO
		case 48u: // TOC16_LO
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(
				e.loc, static_cast<::std::uint16_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - TOC));
			return true;
		case 17u: // GOT16_HA
		case 50u: // TOC16_HA
		case 90u: // GOT_TPREL16_HA
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(
				e.loc, static_cast<::std::uint16_t>(((static_cast<::std::int64_t>(e.got_slot_va) + A - TOC) + 0x8000) >> 16));
			return true;
		case 58u: // GOT16_DS
		case 59u: // GOT16_LO_DS
		case 63u: // TOC16_DS
		case 64u: // TOC16_LO_DS
		case 87u: // GOT_TPREL16_DS
		case 88u: // GOT_TPREL16_LO_DS
		{
			::std::uint16_t orig{::fast_ld::core::read_target<::std::uint16_t, IsBigEndian>(e.loc)};
			auto const v{static_cast<::std::uint16_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - TOC)};
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>((orig & 3u) | (v & ~3u)));
			return true;
		}
		case 51u: // R_PPC64_TOC
			::fast_ld::core::write_target<::std::uint64_t, IsBigEndian>(e.loc, static_cast<::std::uint64_t>(TOC));
			return true;
		case 116u:
		case 250u: // REL16_LO
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>(S + A - P));
			return true;
		case 118u:
		case 252u: // REL16_HA
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>(((S + A - P) + 0x8000) >> 16));
			return true;
		case 69u:
		case 70u:
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>(e.tls_tpoff + A - tp_bias));
			return true;
		case 72u:
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(
				e.loc, static_cast<::std::uint16_t>(((e.tls_tpoff + A - tp_bias) + 0x8000) >> 16));
			return true;
		case 95u:
		case 96u:
		{
			::std::uint16_t orig{::fast_ld::core::read_target<::std::uint16_t, IsBigEndian>(e.loc)};
			auto const v{static_cast<::std::uint16_t>(e.tls_tpoff + A - tp_bias)};
			::fast_ld::core::write_target<::std::uint16_t, IsBigEndian>(e.loc, static_cast<::std::uint16_t>((orig & 3u) | (v & ~3u)));
			return true;
		}
		default:
			return true;
		}
	}
};

template <>
struct elf_arch_traits<elf_machine_target::ppc64v2> : ppc_traits_base<true, false, true>
{
};
template <>
struct elf_arch_traits<elf_machine_target::ppc64v1> : ppc_traits_base<true, true, false>
{
};
template <>
struct elf_arch_traits<elf_machine_target::ppc32> : ppc_traits_base<false, true, false>
{
};

// ============================================================================
// 16. s390x (EM_S390, 64-bit Big-Endian)
// ============================================================================
template <>
struct elf_arch_traits<elf_machine_target::s390x>
{
	static constexpr bool is_64{true};
	static constexpr bool is_be{true};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{false};
	static constexpr bool got_base_is_gotplt{true};
	static constexpr ::std::uint16_t e_machine{EM_S390_V};
	static constexpr ::std::uint32_t default_eflags{0u};
	static constexpr ::std::uint64_t page_size{0x1000ULL};
	static constexpr ::std::uint64_t default_image_base{0x1000000ULL};
	static constexpr ::std::string_view default_interp_linux{"/lib/ld64.so.1"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{22u}; // R_390_64
	static constexpr ::std::uint32_t r_relative{12u};
	static constexpr ::std::uint32_t r_glob_dat{10u};
	static constexpr ::std::uint32_t r_jump_slot{11u};
	static constexpr ::std::uint32_t r_copy{9u};
	static constexpr ::std::uint32_t r_dtpmod{54u};
	static constexpr ::std::uint32_t r_dtpoff{55u};
	static constexpr ::std::uint32_t r_tpoff{56u};
	static constexpr ::std::uint32_t r_irelative{61u};

	static constexpr ::std::size_t plt_header_size{32u};
	static constexpr ::std::size_t plt_entry_size{32u};
	static constexpr ::std::size_t gotplt_header_entries{3u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
			return reloc_action::none;
		case 1u:  // 8
		case 2u:  // 12
		case 3u:  // 16
		case 4u:  // 32
		case 22u: // 64
			return reloc_action::abs_or_dyn;
		case 5u:  // PC32
		case 16u: // PC16
		case 17u: // PC16DBL
		case 19u: // PC32DBL
		case 23u: // PC64
			return reloc_action::pcrel;
		case 20u: // PLT32DBL
		case 8u:  // PLT32
		case 25u: // PLT64
			return reloc_action::plt_pcrel;
		case 6u:  // GOT12
		case 7u:  // GOT32
		case 15u: // GOT16
		case 24u: // GOT64
		case 26u: // GOTENT
			return reloc_action::got_rel;
		case 13u: // GOTOFF32
		case 27u: // GOTOFF16
		case 28u: // GOTOFF64
			return reloc_action::gotoff;
		case 14u: // GOTPC
		case 21u: // GOTPCDBL
			return reloc_action::got_base_pcrel;
		case 49u: // TLS_LE32
		case 50u: // TLS_LE64
			return reloc_action::tls_le;
		case 47u: // TLS_IEENT
			return reloc_action::tls_ie;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t plt_va, ::std::uint64_t gotplt_va) noexcept
	{
		__builtin_memset(dst, 0x07, 32u);
		// stg %r1,56(%r15); larl %r1, gotplt; mvc 48(8,%r15),8(%r1); lg %r1,16(%r1); br %r1
		auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
		static constexpr ::std::uint8_t hdr[]{
			0xE3, 0x10, 0xF0, 0x38, 0x00, 0x24, // stg %r1, 56(%r15)
			0xC0, 0x10, 0x00, 0x00, 0x00, 0x00, // larl %r1, gotplt
			0xD2, 0x07, 0xF0, 0x30, 0x10, 0x08, // mvc 48(8,%r15), 8(%r1)
			0xE3, 0x10, 0x10, 0x10, 0x00, 0x04, // lg %r1, 16(%r1)
			0x07, 0xF1                          // br %r1
		};
		__builtin_memcpy(u, hdr, sizeof(hdr));
		::fast_ld::core::write_be<::std::int32_t>(
			u + 8u, static_cast<::std::int32_t>((static_cast<::std::int64_t>(gotplt_va) - static_cast<::std::int64_t>(plt_va + 6ULL)) >> 1));
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t plt0_va,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t reloc_idx, ::std::byte *gotplt_slot_ptr) noexcept
	{
		__builtin_memset(dst, 0x07, 32u);
		auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
		// larl %r1, slot; lg %r1, 0(%r1); br %r1; basr %r1,0; lgf %r1, 12(%r1); jg plt0; .long reloc_idx*24
		static constexpr ::std::uint8_t tpl[]{
			0xC0, 0x10, 0x00, 0x00, 0x00, 0x00, // larl %r1, slot (0..5)
			0xE3, 0x10, 0x10, 0x00, 0x00, 0x04, // lg %r1, 0(%r1) (6..11)
			0x07, 0xF1,                         // br %r1 (12..13)
			0x0D, 0x10,                         // basr %r1, 0 (14..15)
			0xE3, 0x10, 0x10, 0x0C, 0x00, 0x14, // lgf %r1, 12(%r1) (16..21)
			0xC0, 0xF4, 0x00, 0x00, 0x00, 0x00, // jg plt0 (22..27)
			0x00, 0x00, 0x00, 0x00              // reloc offset (28..31)
		};
		__builtin_memcpy(u, tpl, 32u);
		::fast_ld::core::write_be<::std::int32_t>(
			u + 2u, static_cast<::std::int32_t>((static_cast<::std::int64_t>(gotplt_slot_va) - static_cast<::std::int64_t>(entry_va)) >> 1));
		::fast_ld::core::write_be<::std::int32_t>(
			u + 24u, static_cast<::std::int32_t>((static_cast<::std::int64_t>(plt0_va) - static_cast<::std::int64_t>(entry_va + 22ULL)) >> 1));
		::fast_ld::core::write_be<::std::uint32_t>(u + 28u, reloc_idx * 24u);
		if (gotplt_slot_ptr != nullptr)
		{
			::fast_ld::core::write_be<::std::uint64_t>(gotplt_slot_ptr, entry_va + 14ULL);
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		switch (e.r_type)
		{
		case 4u:
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 22u:
			::fast_ld::core::write_be<::std::uint64_t>(e.loc, static_cast<::std::uint64_t>(S + A));
			return true;
		case 5u:
			::fast_ld::core::write_be<::std::int32_t>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 23u:
			::fast_ld::core::write_be<::std::int64_t>(e.loc, S + A - P);
			return true;
		case 19u: // PC32DBL
			::fast_ld::core::write_be<::std::int32_t>(e.loc, static_cast<::std::int32_t>((S + A - P) >> 1));
			return true;
		case 20u: // PLT32DBL
			::fast_ld::core::write_be<::std::int32_t>(
				e.loc, static_cast<::std::int32_t>((static_cast<::std::int64_t>(e.plt_slot_va) + A - P) >> 1));
			return true;
		case 26u: // GOTENT
		case 47u: // TLS_IEENT
			::fast_ld::core::write_be<::std::int32_t>(
				e.loc, static_cast<::std::int32_t>((static_cast<::std::int64_t>(e.got_slot_va) + A - P) >> 1));
			return true;
		case 21u: // GOTPCDBL
			::fast_ld::core::write_be<::std::int32_t>(
				e.loc, static_cast<::std::int32_t>((static_cast<::std::int64_t>(e.got_base_va) + A - P) >> 1));
			return true;
		case 49u: // TLS_LE32
			::fast_ld::core::write_be<::std::int32_t>(e.loc, static_cast<::std::int32_t>(e.tls_tpoff + A));
			return true;
		case 50u: // TLS_LE64
			::fast_ld::core::write_be<::std::int64_t>(e.loc, e.tls_tpoff + A);
			return true;
		default:
			return true;
		}
	}
};

// ============================================================================
// 17. sparc64 (EM_SPARCV9, 64-bit Big-Endian)
// ============================================================================
template <>
struct elf_arch_traits<elf_machine_target::sparc64>
{
	static constexpr bool is_64{true};
	static constexpr bool is_be{true};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{false};
	static constexpr bool got_base_is_gotplt{false};
	static constexpr ::std::uint16_t e_machine{EM_SPARCV9_V};
	static constexpr ::std::uint32_t default_eflags{0u};
	static constexpr ::std::uint64_t page_size{0x2000ULL};
	static constexpr ::std::uint64_t default_image_base{0x100000ULL};
	static constexpr ::std::string_view default_interp_linux{"/lib64/ld-linux.so.2"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{32u}; // R_SPARC_64
	static constexpr ::std::uint32_t r_relative{22u};
	static constexpr ::std::uint32_t r_glob_dat{20u};
	static constexpr ::std::uint32_t r_jump_slot{21u};
	static constexpr ::std::uint32_t r_copy{19u};
	static constexpr ::std::uint32_t r_dtpmod{75u};
	static constexpr ::std::uint32_t r_dtpoff{77u};
	static constexpr ::std::uint32_t r_tpoff{79u};
	static constexpr ::std::uint32_t r_irelative{249u};

	static constexpr ::std::size_t plt_header_size{32u};
	static constexpr ::std::size_t plt_entry_size{32u};
	static constexpr ::std::size_t gotplt_header_entries{2u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t_raw) noexcept
	{
		switch (t_raw & 0xFFu)
		{
		case 0u:
		case 53u: // R_SPARC_REGISTER
		case 84u: // R_SPARC_GOTDATA_OP
			return reloc_action::none;
		case 3u:  // R_SPARC_32
		case 9u:  // R_SPARC_HI22
		case 10u: // R_SPARC_22
		case 11u: // R_SPARC_13
		case 12u: // R_SPARC_LO10
		case 23u: // R_SPARC_UA32
		case 32u: // R_SPARC_64
		case 33u: // R_SPARC_OLO10 (secondary addend in t_raw >> 8)
		case 34u: // R_SPARC_HH22
		case 35u: // R_SPARC_HM10
		case 36u: // R_SPARC_LM22
		case 48u: // R_SPARC_HIX22
		case 49u: // R_SPARC_LOX10
		case 50u: // R_SPARC_H44
		case 51u: // R_SPARC_M44
		case 52u: // R_SPARC_L44
		case 54u: // R_SPARC_UA64
			return reloc_action::abs_or_dyn;
		case 6u:  // R_SPARC_DISP32
		case 7u:  // R_SPARC_WDISP30
		case 8u:  // R_SPARC_WDISP22
		case 16u: // R_SPARC_PC10
		case 17u: // R_SPARC_PC22
		case 37u: // R_SPARC_PC_HH22
		case 38u: // R_SPARC_PC_HM10
		case 39u: // R_SPARC_PC_LM22
		case 46u: // R_SPARC_DISP64
			return reloc_action::pcrel;
		case 18u: // R_SPARC_WPLT30
			return reloc_action::plt_pcrel;
		case 13u: // R_SPARC_GOT10
		case 14u: // R_SPARC_GOT13
		case 15u: // R_SPARC_GOT22
		case 80u: // R_SPARC_GOTDATA_HIX22
		case 81u: // R_SPARC_GOTDATA_LOX10
		case 82u: // R_SPARC_GOTDATA_OP_HIX22
		case 83u: // R_SPARC_GOTDATA_OP_LOX10
			return reloc_action::got_rel;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t, ::std::uint64_t) noexcept
	{
		__builtin_memset(dst, 0x01, 32u);
	}
	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t, ::std::uint64_t,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t, ::std::byte *) noexcept
	{
		// sethi %hi(slot), %g1; ld[x] [%g1 + %lo(slot)], %g1; jmpl %g1, %g0; nop
		::fast_ld::core::write_be<::std::uint32_t>(dst + 0u, 0x03000000u | (static_cast<::std::uint32_t>(gotplt_slot_va >> 10u) & 0x3FFFFFu));
		::fast_ld::core::write_be<::std::uint32_t>(dst + 4u, 0xC2586000u | (static_cast<::std::uint32_t>(gotplt_slot_va) & 0x3FFu));
		::fast_ld::core::write_be<::std::uint32_t>(dst + 8u, 0x81C04000u);
		::fast_ld::core::write_be<::std::uint32_t>(dst + 12u, 0x01000000u);
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		::std::uint64_t const SA{static_cast<::std::uint64_t>(S + A)};
		::std::int64_t const G_off{static_cast<::std::int64_t>(e.got_slot_va) - static_cast<::std::int64_t>(e.got_base_va) + A};
		switch (e.r_type & 0xFFu)
		{
		case 3u:
		case 23u:
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, static_cast<::std::uint32_t>(SA));
			return true;
		case 32u:
		case 54u:
			::fast_ld::core::write_be<::std::uint64_t>(e.loc, SA);
			return true;
		case 6u: // R_SPARC_DISP32
			::fast_ld::core::write_be<::std::int32_t>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 7u:  // R_SPARC_WDISP30
		case 18u: // R_SPARC_WPLT30
		{
			::std::int64_t const dst_va{((e.r_type & 0xFFu) == 18u) ? static_cast<::std::int64_t>(e.plt_slot_va) : S};
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & 0xC0000000u) | (static_cast<::std::uint32_t>((dst_va + A - P) >> 2) & 0x3FFFFFFFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 8u: // R_SPARC_WDISP22
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & 0xFFC00000u) | (static_cast<::std::uint32_t>((S + A - P) >> 2) & 0x3FFFFFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 9u:  // R_SPARC_HI22
		case 36u: // R_SPARC_LM22
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & 0xFFC00000u) | (static_cast<::std::uint32_t>(SA >> 10u) & 0x3FFFFFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 34u: // R_SPARC_HH22
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & 0xFFC00000u) | (static_cast<::std::uint32_t>(SA >> 42u) & 0x3FFFFFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 35u: // R_SPARC_HM10
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & ~0x3FFu) | (static_cast<::std::uint32_t>(SA >> 32u) & 0x3FFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 12u: // R_SPARC_LO10
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & ~0x3FFu) | (static_cast<::std::uint32_t>(SA) & 0x3FFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 33u: // R_SPARC_OLO10
		{
			::std::int32_t const sec_add{static_cast<::std::int32_t>(e.r_type) >> 8};
			::std::int64_t const v{static_cast<::std::int64_t>(SA & 0x3FFULL) + sec_add};
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & ~0x1FFFu) | (static_cast<::std::uint32_t>(v) & 0x1FFFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 13u: // R_SPARC_GOT10
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & ~0x3FFu) | (static_cast<::std::uint32_t>(G_off) & 0x3FFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 14u: // R_SPARC_GOT13
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & ~0x1FFFu) | (static_cast<::std::uint32_t>(G_off) & 0x1FFFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 15u: // R_SPARC_GOT22
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & 0xFFC00000u) | (static_cast<::std::uint32_t>(static_cast<::std::uint64_t>(G_off) >> 10u) & 0x3FFFFFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 80u: // R_SPARC_GOTDATA_HIX22
		case 82u: // R_SPARC_GOTDATA_OP_HIX22
		{
			::std::uint32_t const bits{
				static_cast<::std::uint32_t>(((G_off >> 10) ^ (G_off < 0 ? ~::std::int64_t{0} : ::std::int64_t{0}))) & 0x3FFFFFu};
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & 0xFFC00000u) | bits;
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 81u: // R_SPARC_GOTDATA_LOX10
		case 83u: // R_SPARC_GOTDATA_OP_LOX10
		{
			::std::uint32_t const bits{
				static_cast<::std::uint32_t>((G_off & 0x3FF) | (G_off < 0 ? 0x1C00 : 0)) & 0x1FFFu};
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & ~0x1FFFu) | bits;
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 16u: // R_SPARC_PC10
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & ~0x3FFu) | (static_cast<::std::uint32_t>(S + A - P) & 0x3FFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 17u: // R_SPARC_PC22
		{
			::std::uint32_t insn{::fast_ld::core::read_be<::std::uint32_t>(e.loc)};
			insn = (insn & 0xFFC00000u) | (static_cast<::std::uint32_t>((S + A - P) >> 10) & 0x3FFFFFu);
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 46u: // R_SPARC_DISP64
			::fast_ld::core::write_be<::std::int64_t>(e.loc, S + A - P);
			return true;
		default:
			return true;
		}
	}
};

// ============================================================================
// 18. m68k (EM_68K, 32-bit Big-Endian, RELA)
// ============================================================================
template <>
struct elf_arch_traits<elf_machine_target::m68k>
{
	static constexpr bool is_64{false};
	static constexpr bool is_be{true};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{true};
	static constexpr bool got_base_is_gotplt{true};
	static constexpr ::std::uint16_t e_machine{EM_68K_V};
	static constexpr ::std::uint32_t default_eflags{0u};
	static constexpr ::std::uint64_t page_size{0x2000ULL};
	static constexpr ::std::uint64_t default_image_base{0x80000000ULL};
	static constexpr ::std::string_view default_interp_linux{"/lib/ld.so.1"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{1u}; // R_68K_32
	static constexpr ::std::uint32_t r_relative{22u};
	static constexpr ::std::uint32_t r_glob_dat{20u};
	static constexpr ::std::uint32_t r_jump_slot{21u};
	static constexpr ::std::uint32_t r_copy{19u};
	static constexpr ::std::uint32_t r_dtpmod{40u};
	static constexpr ::std::uint32_t r_dtpoff{41u};
	static constexpr ::std::uint32_t r_tpoff{42u};
	static constexpr ::std::uint32_t r_irelative{43u};

	static constexpr ::std::size_t plt_header_size{20u};
	static constexpr ::std::size_t plt_entry_size{20u};
	static constexpr ::std::size_t gotplt_header_entries{3u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
			return reloc_action::none;
		case 1u:
		case 2u:
		case 3u:
			return reloc_action::abs_or_dyn;
		case 4u:
		case 5u:
		case 6u:
			return reloc_action::pcrel;
		case 13u:
		case 14u:
			return reloc_action::plt_pcrel;
		case 7u:
		case 8u:
		case 10u:
		case 11u:
			return reloc_action::got_rel;
		case 16u:
		case 17u:
			return reloc_action::gotoff;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t plt_va, ::std::uint64_t gotplt_va) noexcept
	{
		auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
		__builtin_memset(u, 0x4E, 20u);
		// pea (gotplt+4,%pc); jmp ([gotplt+8,%pc])
		::fast_ld::core::write_be<::std::uint16_t>(u + 0u, 0x487Bu);
		::fast_ld::core::write_be<::std::uint16_t>(u + 2u, 0x0170u);
		::fast_ld::core::write_be<::std::int32_t>(u + 4u, static_cast<::std::int32_t>((gotplt_va + 4ULL) - (plt_va + 2ULL)));
		::fast_ld::core::write_be<::std::uint16_t>(u + 8u, 0x4EFBu);
		::fast_ld::core::write_be<::std::uint16_t>(u + 10u, 0x0171u);
		::fast_ld::core::write_be<::std::int32_t>(u + 12u, static_cast<::std::int32_t>((gotplt_va + 8ULL) - (plt_va + 10ULL)));
	}

	static void write_plt_entry(
		::std::byte *dst, ::std::uint64_t entry_va, ::std::uint64_t plt0_va,
		::std::uint64_t gotplt_slot_va, ::std::uint32_t reloc_idx, ::std::byte *gotplt_slot_ptr) noexcept
	{
		auto *u{reinterpret_cast<::std::uint8_t *>(dst)};
		::fast_ld::core::write_be<::std::uint16_t>(u + 0u, 0x4EFBu);
		::fast_ld::core::write_be<::std::uint16_t>(u + 2u, 0x0171u);
		::fast_ld::core::write_be<::std::int32_t>(u + 4u, static_cast<::std::int32_t>(gotplt_slot_va - (entry_va + 2ULL)));
		::fast_ld::core::write_be<::std::uint16_t>(u + 8u, 0x2F3Cu);
		::fast_ld::core::write_be<::std::uint32_t>(u + 10u, reloc_idx * 12u);
		::fast_ld::core::write_be<::std::uint16_t>(u + 14u, 0x60FFu);
		::fast_ld::core::write_be<::std::int32_t>(u + 16u, static_cast<::std::int32_t>(plt0_va - (entry_va + 16ULL)));
		if (gotplt_slot_ptr != nullptr)
		{
			::fast_ld::core::write_be<::std::uint32_t>(gotplt_slot_ptr, static_cast<::std::uint32_t>(entry_va + 8ULL));
		}
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		switch (e.r_type)
		{
		case 1u:
			::fast_ld::core::write_be<::std::uint32_t>(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 2u:
			::fast_ld::core::write_be<::std::uint16_t>(e.loc, static_cast<::std::uint16_t>(S + A));
			return true;
		case 4u:
			::fast_ld::core::write_be<::std::int32_t>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 5u:
			::fast_ld::core::write_be<::std::int16_t>(e.loc, static_cast<::std::int16_t>(S + A - P));
			return true;
		case 7u:
			::fast_ld::core::write_be<::std::int32_t>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - P));
			return true;
		case 10u:
			::fast_ld::core::write_be<::std::int32_t>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 13u:
			::fast_ld::core::write_be<::std::int32_t>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.plt_slot_va) + A - P));
			return true;
		case 16u:
			::fast_ld::core::write_be<::std::int32_t>(
				e.loc, static_cast<::std::int32_t>(S + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		default:
			return true;
		}
	}
};

// ============================================================================
// 19 & 20. sh4 & sh4be (EM_SH, 32-bit LE/BE, RELA)
// ============================================================================
template <bool IsBigEndian>
struct sh4_traits_base
{
	static constexpr bool is_64{false};
	static constexpr bool is_be{IsBigEndian};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{true};
	static constexpr bool got_base_is_gotplt{true};
	static constexpr ::std::uint16_t e_machine{EM_SH_V};
	static constexpr ::std::uint32_t default_eflags{0x09u}; // EF_SH4
	static constexpr ::std::uint64_t page_size{0x10000ULL};
	static constexpr ::std::uint64_t default_image_base{0x400000ULL};
	static constexpr ::std::string_view default_interp_linux{"/lib/ld-linux.so.2"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{1u}; // R_SH_DIR32
	static constexpr ::std::uint32_t r_relative{165u};
	static constexpr ::std::uint32_t r_glob_dat{163u};
	static constexpr ::std::uint32_t r_jump_slot{164u};
	static constexpr ::std::uint32_t r_copy{162u};
	static constexpr ::std::uint32_t r_dtpmod{149u};
	static constexpr ::std::uint32_t r_dtpoff{150u};
	static constexpr ::std::uint32_t r_tpoff{151u};
	static constexpr ::std::uint32_t r_irelative{0u};

	static constexpr ::std::size_t plt_header_size{28u};
	static constexpr ::std::size_t plt_entry_size{28u};
	static constexpr ::std::size_t gotplt_header_entries{3u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
			return reloc_action::none;
		case 1u: // DIR32
			return reloc_action::abs_or_dyn;
		case 2u: // REL32
			return reloc_action::pcrel;
		case 161u: // PLT32
			return reloc_action::plt_pcrel;
		case 160u: // GOT32
			return reloc_action::got_rel;
		case 166u: // GOTOFF
			return reloc_action::gotoff;
		case 167u: // GOTPC
			return reloc_action::got_base_pcrel;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t, ::std::uint64_t) noexcept
	{
		__builtin_memset(dst, 0x09, 28u);
	}
	static void write_plt_entry(::std::byte *dst, ::std::uint64_t, ::std::uint64_t, ::std::uint64_t, ::std::uint32_t, ::std::byte *) noexcept
	{
		__builtin_memset(dst, 0x09, 28u);
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		switch (e.r_type)
		{
		case 1u:
			::fast_ld::core::write_target<::std::uint32_t, IsBigEndian>(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 2u:
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 160u:
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 161u:
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.plt_slot_va) + A - P));
			return true;
		case 166u:
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(S + A - static_cast<::std::int64_t>(e.got_base_va)));
			return true;
		case 167u:
			::fast_ld::core::write_target<::std::int32_t, IsBigEndian>(
				e.loc, static_cast<::std::int32_t>(static_cast<::std::int64_t>(e.got_base_va) + A - P));
			return true;
		default:
			return true;
		}
	}
};

template <>
struct elf_arch_traits<elf_machine_target::sh4> : sh4_traits_base<false>
{
};
template <>
struct elf_arch_traits<elf_machine_target::sh4be> : sh4_traits_base<true>
{
};

// ============================================================================
// 21. alpha (EM_ALPHA, 64-bit Little-Endian, RELA)
// ============================================================================
template <>
struct elf_arch_traits<elf_machine_target::alpha>
{
	static constexpr bool is_64{true};
	static constexpr bool is_be{false};
	static constexpr bool uses_rela{true};
	static constexpr bool tls_variant_one{true};
	static constexpr bool got_base_is_gotplt{false};
	static constexpr ::std::uint16_t e_machine{EM_ALPHA_V};
	static constexpr ::std::uint32_t default_eflags{0u};
	static constexpr ::std::uint64_t page_size{0x2000ULL};
	static constexpr ::std::uint64_t default_image_base{0x120000000ULL};
	static constexpr ::std::string_view default_interp_linux{"/lib/ld-linux.so.2"};
	static constexpr ::std::string_view default_interp_freebsd{"/libexec/ld-elf.so.1"};

	static constexpr ::std::uint32_t r_none{0u};
	static constexpr ::std::uint32_t r_abs_word{2u}; // R_ALPHA_REFQUAD
	static constexpr ::std::uint32_t r_relative{27u};
	static constexpr ::std::uint32_t r_glob_dat{25u};
	static constexpr ::std::uint32_t r_jump_slot{26u};
	static constexpr ::std::uint32_t r_copy{24u};
	static constexpr ::std::uint32_t r_dtpmod{31u};
	static constexpr ::std::uint32_t r_dtpoff{33u};
	static constexpr ::std::uint32_t r_tpoff{36u};
	static constexpr ::std::uint32_t r_irelative{0u};

	static constexpr ::std::size_t plt_header_size{36u};
	static constexpr ::std::size_t plt_entry_size{12u};
	static constexpr ::std::size_t gotplt_header_entries{2u};

	[[nodiscard]] static constexpr reloc_action classify_reloc(::std::uint32_t t) noexcept
	{
		switch (t)
		{
		case 0u:
		case 5u: // LITUSE
		case 6u: // GPDISP
		case 8u: // HINT
			return reloc_action::none;
		case 1u: // REFLONG
		case 2u: // REFQUAD
			return reloc_action::abs_or_dyn;
		case 9u:  // SREL16
		case 10u: // SREL32
		case 11u: // SREL64
			return reloc_action::pcrel;
		case 7u: // BRADDR
			return reloc_action::plt_pcrel;
		case 3u: // GPREL32
			return reloc_action::gotoff;
		case 4u: // LITERAL
			return reloc_action::got_rel;
		default:
			return reloc_action::none;
		}
	}

	static void write_plt_header(::std::byte *dst, ::std::uint64_t, ::std::uint64_t) noexcept
	{
		__builtin_memset(dst, 0, plt_header_size);
	}
	static void write_plt_entry(::std::byte *dst, ::std::uint64_t, ::std::uint64_t, ::std::uint64_t, ::std::uint32_t, ::std::byte *) noexcept
	{
		__builtin_memset(dst, 0, plt_entry_size);
	}

	[[nodiscard]] static bool apply_reloc(reloc_apply_env const &e) noexcept
	{
		::std::int64_t const S{static_cast<::std::int64_t>(e.S)};
		::std::int64_t const P{static_cast<::std::int64_t>(e.P)};
		::std::int64_t const A{e.A};
		::std::int64_t const GP{static_cast<::std::int64_t>(e.got_base_va + 0x8000ULL)};
		switch (e.r_type)
		{
		case 1u: // REFLONG
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, static_cast<::std::uint32_t>(S + A));
			return true;
		case 2u: // REFQUAD
			::fast_ld::core::write_le<::std::uint64_t>(e.loc, static_cast<::std::uint64_t>(S + A));
			return true;
		case 3u: // GPREL32
			::fast_ld::core::write_le<::std::int32_t>(e.loc, static_cast<::std::int32_t>(S + A - GP));
			return true;
		case 4u: // LITERAL
		{
			::std::uint16_t const off{static_cast<::std::uint16_t>(static_cast<::std::int64_t>(e.got_slot_va) + A - GP)};
			::fast_ld::core::write_le<::std::uint16_t>(e.loc, off);
			return true;
		}
		case 7u: // BRADDR
		{
			::std::uint32_t insn{::fast_ld::core::read_le<::std::uint32_t>(e.loc)};
			auto const d{static_cast<::std::uint32_t>((static_cast<::std::int64_t>(e.plt_slot_va) + A - (P + 4)) >> 2)};
			insn = (insn & 0xFFE00000u) | (d & 0x001FFFFFu);
			::fast_ld::core::write_le<::std::uint32_t>(e.loc, insn);
			return true;
		}
		case 10u: // SREL32
			::fast_ld::core::write_le<::std::int32_t>(e.loc, static_cast<::std::int32_t>(S + A - P));
			return true;
		case 11u: // SREL64
			::fast_ld::core::write_le<::std::int64_t>(e.loc, S + A - P);
			return true;
		default:
			return true;
		}
	}
};

} // namespace fast_ld::elf
