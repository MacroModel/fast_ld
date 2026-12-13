#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>

#if !defined(_WIN32)
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <fast_io.h>
#include <fast_io_device.h>

#include "../version.h"
#include "arena_pool.h"
#include "endian_simd.h"
#include "hash_buildid.h"

namespace fast_ld::core
{

template <typename T>
using fld_vec = ::fast_io::containers::vector<T, ::fast_io::native_global_allocator>;

using fld_string = ::fast_io::containers::basic_string<char, ::fast_io::native_global_allocator>;

/// @brief Zero-copy input file buffer backed either by `fast_io::native_file_loader` (`mmap` / NT section)
///        or by an external slice (e.g., archive member or LTO codegen buffer).
class mapped_input_file
{
	::fast_io::native_file_loader loader_{};
	::std::byte const *slice_data_{};
	::std::size_t slice_size_{};
	fld_string display_path_{};
	fld_string member_name_{};

public:
	constexpr mapped_input_file() noexcept = default;
	mapped_input_file(mapped_input_file const &) = delete;
	mapped_input_file &operator=(mapped_input_file const &) = delete;
	mapped_input_file(mapped_input_file &&) noexcept = default;
	mapped_input_file &operator=(mapped_input_file &&) noexcept = default;

	explicit mapped_input_file(::std::string_view path)
		: loader_{
#if !defined(_WIN32)
			  ::fast_io::posix_mmap_options{PROT_READ, MAP_PRIVATE},
#endif
			  path,
			  ::fast_io::open_mode::in | ::fast_io::open_mode::follow},
		  slice_data_{reinterpret_cast<::std::byte const *>(loader_.data())},
		  slice_size_{loader_.size()},
		  display_path_{path.data(), path.data() + path.size()}
	{
#if (defined(__linux__) || defined(__APPLE__)) && defined(MADV_SEQUENTIAL)
		if (slice_size_ >= (4ULL * 1024ULL * 1024ULL))
		{
			(void)::madvise(const_cast<::std::byte *>(slice_data_), slice_size_, MADV_SEQUENTIAL);
		}
#endif
	}

	mapped_input_file(::fast_io::native_at_entry dir_ent, ::std::string_view filename, ::std::string_view full_display)
		: loader_{
#if !defined(_WIN32)
			  ::fast_io::posix_mmap_options{PROT_READ, MAP_PRIVATE},
#endif
			  dir_ent,
			  filename,
			  ::fast_io::open_mode::in | ::fast_io::open_mode::follow},
		  slice_data_{reinterpret_cast<::std::byte const *>(loader_.data())},
		  slice_size_{loader_.size()},
		  display_path_{full_display.data(), full_display.data() + full_display.size()}
	{
#if (defined(__linux__) || defined(__APPLE__)) && defined(MADV_SEQUENTIAL)
		if (slice_size_ >= (4ULL * 1024ULL * 1024ULL))
		{
			(void)::madvise(const_cast<::std::byte *>(slice_data_), slice_size_, MADV_SEQUENTIAL);
		}
#endif
	}

	mapped_input_file(::std::byte const *raw_data, ::std::size_t raw_size,
					  ::std::string_view archive_path, ::std::string_view member = {})
		: slice_data_{raw_data},
		  slice_size_{raw_size},
		  display_path_{archive_path.data(), archive_path.data() + archive_path.size()},
		  member_name_{member.data(), member.data() + member.size()}
	{
	}

	[[nodiscard]] ::std::byte const *data() const noexcept
	{
		return slice_data_;
	}
	[[nodiscard]] ::std::size_t size() const noexcept
	{
		return slice_size_;
	}
	[[nodiscard]] bool empty() const noexcept
	{
		return slice_size_ == 0u;
	}
	[[nodiscard]] ::std::string_view path() const noexcept
	{
		return {display_path_.data(), display_path_.size()};
	}
	[[nodiscard]] ::std::string_view member() const noexcept
	{
		return {member_name_.data(), member_name_.size()};
	}
};

/// @brief Binary magic inspector classifying input files in `O(1)` without string heuristics.
enum class input_magic_kind : ::std::uint_least8_t
{
	unknown = 0,
	elf_object_or_dso = 1,
	archive = 2,
	thin_archive = 3,
	llvm_bitcode = 4,
	wasm_object = 5,
	coff_object = 6,
	coff_import_short = 7,
	macho_64_le = 8,
	macho_fat = 9,
	macho_tbd = 10,
	text_linker_script = 11,
	aout_object = 12
};

[[nodiscard]] inline input_magic_kind classify_input_bytes(::std::byte const *p, ::std::size_t n) noexcept
{
	if (n >= 4u)
	{
		auto const *u{reinterpret_cast<::std::uint8_t const *>(p)};
		// ELF: \x7FELF
		if (u[0] == 0x7Fu && u[1] == 'E' && u[2] == 'L' && u[3] == 'F')
		{
			return input_magic_kind::elf_object_or_dso;
		}
		// LLVM raw bitcode ('BC\xC0\xDE') or Darwin/LLVM bitcode wrapper (0x0B17C0DE LE)
		if ((u[0] == 'B' && u[1] == 'C' && u[2] == 0xC0u && u[3] == 0xDEu) ||
			(u[0] == 0xDEu && u[1] == 0xC0u && u[2] == 0x17u && u[3] == 0x0Bu))
		{
			return input_magic_kind::llvm_bitcode;
		}
		// WebAssembly binary module: \0asm
		if (u[0] == 0x00u && u[1] == 'a' && u[2] == 's' && u[3] == 'm')
		{
			return input_magic_kind::wasm_object;
		}
		// Archive: "!<arch>\n" or "!<thin>\n"
		if (n >= 8u && __builtin_memcmp(u, "!<arch>\n", 8u) == 0)
		{
			return input_magic_kind::archive;
		}
		if (n >= 8u && __builtin_memcmp(u, "!<thin>\n", 8u) == 0)
		{
			return input_magic_kind::thin_archive;
		}
		// Mach-O 64-bit LE (0xFEEDFACF) or Fat Universal (0xCAFEBABE / 0xCAFEBABF)
		::std::uint32_t const m32{read_le<::std::uint32_t>(u)};
		if (m32 == 0xFEEDFACFu)
		{
			return input_magic_kind::macho_64_le;
		}
		::std::uint32_t const m32_be{read_be<::std::uint32_t>(u)};
		if (m32_be == 0xCAFEBABEu || m32_be == 0xCAFEBABFu)
		{
			return input_magic_kind::macho_fat;
		}
		// Apple YAML .tbd stub: "--- !tapi-tbd"
		if (n >= 12u && (__builtin_memcmp(u, "--- !tapi", 9u) == 0 || __builtin_memcmp(u, "---\narchs:", 10u) == 0))
		{
			return input_magic_kind::macho_tbd;
		}
		// COFF short import header: Sig1 == 0x0000, Sig2 == 0xFFFF
		if (read_le<::std::uint16_t>(u) == 0x0000u && read_le<::std::uint16_t>(u + 2u) == 0xFFFFu)
		{
			return input_magic_kind::coff_import_short;
		}
		// COFF .obj machine types: AMD64 (0x8664), I386 (0x014C), ARM64 (0xAA64), ARMNT (0x01C4)
		::std::uint16_t const mach{read_le<::std::uint16_t>(u)};
		if (n >= 20u && (mach == 0x8664u || mach == 0x014Cu || mach == 0xAA64u || mach == 0x01C4u))
		{
			return input_magic_kind::coff_object;
		}
		// Classic BSD / Linux `a.out` (`OMAGIC` 0407, `NMAGIC` 0410, `ZMAGIC` 0413, `QMAGIC` 0314)
		if (n >= 32u && (mach == 0407u || mach == 0410u || mach == 0413u || mach == 0314u))
		{
			::std::uint32_t const tx{read_le<::std::uint32_t>(u + 4u)};
			::std::uint32_t const dt{read_le<::std::uint32_t>(u + 8u)};
			::std::uint32_t const sy{read_le<::std::uint32_t>(u + 16u)};
			::std::uint32_t const tr{read_le<::std::uint32_t>(u + 24u)};
			::std::uint32_t const dr{read_le<::std::uint32_t>(u + 28u)};
			if (32ULL + tx + dt + tr + dr + sy <= n)
			{
				return input_magic_kind::aout_object;
			}
		}
	}
	// Check if printable ASCII text (e.g. GNU ld script `/* GNU ld script */`, `INPUT(...)`, `GROUP(...)`, `SECTIONS`)
	if (n > 0u)
	{
		auto const *u{reinterpret_cast<::std::uint8_t const *>(p)};
		::std::size_t const probe_n{n < 64u ? n : 64u};
		bool printable{true};
		for (::std::size_t i{}; i != probe_n; ++i)
		{
			::std::uint8_t const c{u[i]};
			if (c == 0u)
			{
				printable = false;
				break;
			}
		}
		if (printable)
		{
			return input_magic_kind::text_linker_script;
		}
	}
	return input_magic_kind::unknown;
}

// ============================================================================
// Directory-Indexed `-L` Search Cache via `fast_io::dir_file` + `at(dir)`
// Eliminates O(|L| * |l|) failed `ENOENT` stat/open syscall storms!
// ============================================================================

class library_search_cache
{
	struct indexed_dir
	{
		fld_string dir_path{};
		::fast_io::dir_file handle{};
		::std::uint64_t dev{};
		::std::uint64_t ino{};
		bool has_ino{};
		bool valid{};
	};

	fld_vec<indexed_dir> dirs_{};

public:
	library_search_cache() = default;

	void add_directory(::std::string_view dir_sv) noexcept
	{
		if (dir_sv.empty())
		{
			return;
		}
		for (auto const &existing : dirs_)
		{
			if (::std::string_view{existing.dir_path.data(), existing.dir_path.size()} == dir_sv)
			{
				return;
			}
		}

		indexed_dir entry{};
		entry.dir_path.assign(::fast_io::containers::basic_string_view<char>{dir_sv.data(), dir_sv.size()});
#if defined(__cpp_exceptions)
		try
#endif
		{
			entry.handle = ::fast_io::dir_file{dir_sv, ::fast_io::open_mode::follow};
#if !defined(_WIN32)
			struct ::stat st{};
			if (::fstat(entry.handle.native_handle(), __builtin_addressof(st)) == 0)
			{
				entry.dev = static_cast<::std::uint64_t>(st.st_dev);
				entry.ino = static_cast<::std::uint64_t>(st.st_ino);
				entry.has_ino = true;
				for (auto const &existing : dirs_)
				{
					if (existing.has_ino && existing.dev == entry.dev && existing.ino == entry.ino)
					{
						return;
					}
				}
			}
#endif
			entry.valid = true;
			dirs_.push_back(::std::move(entry));
		}
#if defined(__cpp_exceptions)
		catch (::fast_io::error)
		{
			// Non-existent `-L` directories are silently ignored per GNU ld / lld / fld semantics.
		}
#endif
	}

	/// @brief Fast `at(dir_fd)` library lookup with `(st_dev, st_ino)` deduplicated `-L` handles (zero `getdents64` scan,
	///        and zero `_Unwind_RaiseException` / `dl_iterate_phdr` mutex contention on `ENOENT` misses!).
	[[nodiscard]] bool try_open_candidates(
		::std::string_view const *candidates,
		::std::size_t num_candidates,
		mapped_input_file &out_file) noexcept
	{
		for (auto &d : dirs_)
		{
			if (!d.valid)
			{
				continue;
			}
			for (::std::size_t ci{}; ci != num_candidates; ++ci)
			{
				::std::string_view const cand{candidates[ci]};
#if !defined(_WIN32)
				if (cand.size() < 256u) [[likely]]
				{
					char cbuf[256];
					__builtin_memcpy(cbuf, cand.data(), cand.size());
					cbuf[cand.size()] = '\0';
					if (::faccessat(d.handle.native_handle(), cbuf, R_OK, 0) != 0)
					{
						continue;
					}
				}
				else
				{
					fld_string cstr{cand.data(), cand.data() + cand.size()};
					cstr.push_back('\0');
					if (::faccessat(d.handle.native_handle(), cstr.data(), R_OK, 0) != 0)
					{
						continue;
					}
				}
#endif
				fld_string full{};
				full.append(d.dir_path.begin(), d.dir_path.end());
				if (!full.empty() && full.back() != '/' && full.back() != '\\')
				{
					full.push_back('/');
				}
				full.append(cand.data(), cand.data() + cand.size());
#if defined(__cpp_exceptions)
				try
#endif
				{
					out_file = mapped_input_file{
						at(d.handle), cand, ::std::string_view{full.data(), full.size()}};
					return true;
				}
#if defined(__cpp_exceptions)
				catch (::fast_io::error)
				{
				}
#endif
			}
		}
		return false;
	}
};

// ============================================================================
// Universal `.a` / `.lib` / Thin Archive Reader
// Supports: GNU `!<arch>\n` (`/` + `/SYM64/` + `//`), Thin `!<thin>\n`,
//           BSD / Apple `#1/<len>`, and Windows COFF `.lib`!
// ============================================================================

struct archive_member_slice
{
	::std::string_view name{};
	::std::byte const *data{};
	::std::size_t size{};
	::std::uint64_t header_offset{};
	bool is_thin_external{};
};

namespace archive_detail
{

[[nodiscard]] inline ::std::uint64_t parse_ascii_dec(char const *p, ::std::size_t max_n) noexcept
{
	::std::uint64_t v{};
	for (::std::size_t i{}; i != max_n; ++i)
	{
		char const c{p[i]};
		if (c >= '0' && c <= '9')
		{
			v = v * 10u + static_cast<::std::uint64_t>(c - '0');
		}
		else if (c == ' ' || c == '\0')
		{
			if (i != 0u)
			{
				break;
			}
		}
		else
		{
			break;
		}
	}
	return v;
}

[[nodiscard]] inline ::std::string_view trim_ar_name(::std::string_view raw) noexcept
{
	while (!raw.empty() && (raw.back() == ' ' || raw.back() == '\0'))
	{
		raw.remove_suffix(1u);
	}
	if (!raw.empty() && raw.back() == '/' && raw != "/" && raw != "//")
	{
		raw.remove_suffix(1u);
	}
	return raw;
}

} // namespace archive_detail

[[nodiscard]] inline bool
parse_archive_members(::std::byte const *ar_data,
					  ::std::size_t ar_size,
					  concurrent_bump_arena &arena,
					  fld_vec<archive_member_slice> &out_members) noexcept
{
	out_members.clear();
	if (ar_size < 8u)
	{
		return false;
	}
	bool const is_thin{__builtin_memcmp(ar_data, "!<thin>\n", 8u) == 0};
	if (!is_thin && __builtin_memcmp(ar_data, "!<arch>\n", 8u) != 0)
	{
		return false;
	}

	::std::string_view ext_strtab{};
	::std::size_t off{8u};
	bool seen_first_linker_member{};

	while (off + 60u <= ar_size)
	{
		if ((off & 1u) != 0u)
		{
			++off;
			if (off + 60u > ar_size)
			{
				break;
			}
		}
		::std::uint64_t const hdr_off{off};
		auto const *hdr{reinterpret_cast<char const *>(ar_data + off)};
		if (hdr[58] != '`' || hdr[59] != '\n')
		{
			return false;
		}
		::std::uint64_t const raw_sz{archive_detail::parse_ascii_dec(hdr + 48u, 10u)};
		off += 60u;

		::std::string_view raw_name{hdr, 16u};
		while (!raw_name.empty() && raw_name.back() == ' ')
		{
			raw_name.remove_suffix(1u);
		}

		// Extended string table `//`
		if (raw_name == "//")
		{
			if (off + raw_sz > ar_size)
			{
				return false;
			}
			ext_strtab = ::std::string_view{reinterpret_cast<char const *>(ar_data + off), static_cast<::std::size_t>(raw_sz)};
			off += static_cast<::std::size_t>(raw_sz);
			continue;
		}

		// Symbol index table: `/`, `/SYM64/`, `__.SYMDEF`, `__.SYMDEF SORTED`, `__.SYMDEF_64`, or COFF 2nd `/` member
		if (raw_name == "/" || raw_name == "/SYM64/" ||
			raw_name.starts_with("__.SYMDEF"))
		{
			if (off + raw_sz > ar_size)
			{
				return false;
			}
			off += static_cast<::std::size_t>(raw_sz);
			seen_first_linker_member = true;
			(void)seen_first_linker_member;
			continue;
		}

		::std::string_view member_name{};
		::std::size_t inline_name_bytes{};

		// BSD / Darwin Mach-O `#1/<len>` inline filename
		if (raw_name.starts_with("#1/"))
		{
			inline_name_bytes = static_cast<::std::size_t>(
				archive_detail::parse_ascii_dec(raw_name.data() + 3u, raw_name.size() - 3u));
			if (off + inline_name_bytes > ar_size || inline_name_bytes > raw_sz)
			{
				return false;
			}
			char const *np{reinterpret_cast<char const *>(ar_data + off)};
			::std::size_t const nul_pos{simd::find_nul_fast(np, inline_name_bytes)};
			member_name = ::std::string_view{np, nul_pos};
			if (member_name.starts_with("__.SYMDEF"))
			{
				off += static_cast<::std::size_t>(raw_sz);
				continue;
			}
		}
		else if (raw_name.size() > 1u && raw_name[0] == '/')
		{
			// GNU / COFF `/<offset>` into `//` extended filename table
			::std::size_t const str_off{static_cast<::std::size_t>(
				archive_detail::parse_ascii_dec(raw_name.data() + 1u, raw_name.size() - 1u))};
			if (str_off < ext_strtab.size())
			{
				char const *sp{ext_strtab.data() + str_off};
				::std::size_t const max_rem{ext_strtab.size() - str_off};
				::std::size_t len{};
				while (len < max_rem && sp[len] != '\n' && sp[len] != '\0')
				{
					++len;
				}
				if (len > 0u && sp[len - 1u] == '/')
				{
					--len;
				}
				member_name = arena.intern_string(::std::string_view{sp, len});
			}
		}
		else
		{
			member_name = archive_detail::trim_ar_name(raw_name);
		}

		if (is_thin)
		{
			out_members.push_back(archive_member_slice{
				member_name, nullptr, static_cast<::std::size_t>(raw_sz), hdr_off, true});
			// Thin archives do NOT embed member payload bytes inline (except `#1/` inline name bytes if any)
			off += inline_name_bytes;
		}
		else
		{
			if (off + raw_sz > ar_size)
			{
				return false;
			}
			::std::byte const *payload{ar_data + off + inline_name_bytes};
			::std::size_t const payload_sz{static_cast<::std::size_t>(raw_sz) - inline_name_bytes};
			out_members.push_back(archive_member_slice{
				member_name, payload, payload_sz, hdr_off, false});
			off += static_cast<::std::size_t>(raw_sz);
		}
	}
	return true;
}

// ============================================================================
// `@response_file` Recursive Command-Line Expander (GNU ld / lld / lld-link)
// ============================================================================

inline void expand_response_arguments(
	::std::string_view const *raw_args,
	::std::size_t num_args,
	concurrent_bump_arena &arena,
	fld_vec<::std::string_view> &out_args,
	unsigned depth = 0u)
{
	for (::std::size_t i{}; i != num_args; ++i)
	{
		::std::string_view const arg{raw_args[i]};
		if (depth < 16u && arg.size() > 1u && arg[0] == '@')
		{
			::std::string_view const rsp_path{arg.substr(1u)};
			bool loaded{};
#if defined(__cpp_exceptions)
			try
#endif
			{
				::fast_io::native_file_loader rsp{
#if !defined(_WIN32)
					::fast_io::posix_mmap_options{PROT_READ, MAP_PRIVATE},
#endif
					rsp_path,
					::fast_io::open_mode::in | ::fast_io::open_mode::follow};
				loaded = true;
				fld_vec<::std::string_view> parsed{};
				char const *p{rsp.data()};
				::std::size_t const n{rsp.size()};
				::std::size_t pos{};
				fld_string tok{};
				while (pos < n)
				{
					while (pos < n && (static_cast<unsigned char>(p[pos]) <= 0x20u))
					{
						++pos;
					}
					if (pos >= n)
					{
						break;
					}
					tok.clear();
					char quote{};
					while (pos < n)
					{
						char const c{p[pos]};
						if (quote == 0)
						{
							if (static_cast<unsigned char>(c) <= 0x20u)
							{
								break;
							}
							if (c == '\'' || c == '"')
							{
								quote = c;
								++pos;
								continue;
							}
							if (c == '\\' && pos + 1u < n)
							{
								tok.push_back(p[pos + 1u]);
								pos += 2u;
								continue;
							}
							tok.push_back(c);
							++pos;
						}
						else
						{
							if (c == quote)
							{
								quote = 0;
								++pos;
								continue;
							}
							if (quote == '"' && c == '\\' && pos + 1u < n)
							{
								tok.push_back(p[pos + 1u]);
								pos += 2u;
								continue;
							}
							tok.push_back(c);
							++pos;
						}
					}
					parsed.push_back(arena.intern_string(::std::string_view{tok.data(), tok.size()}));
				}
				expand_response_arguments(parsed.data(), parsed.size(), arena, out_args, depth + 1u);
			}
#if defined(__cpp_exceptions)
			catch (::fast_io::error)
			{
				loaded = false;
			}
#endif
			if (loaded)
			{
				continue;
			}
		}
		out_args.push_back(arg);
	}
}

} // namespace fast_ld::core
