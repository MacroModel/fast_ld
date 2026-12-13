#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string_view>

#if !defined(_WIN32)
#include <dlfcn.h>
#endif

#include "../core/input_engine.h"
#include "elf_types.h"

namespace fast_ld::elf
{

// Use the same optional runtime libraries as the ELF input decoders. Only
// resolve the requested codec and keep it loaded across in-process links.
struct debug_encoder
{
	using zlib_fn = int (*)(unsigned char *, unsigned long *, unsigned char const *, unsigned long, int);
	using zstd_fn = ::std::size_t (*)(void *, ::std::size_t, void const *, ::std::size_t, int);
	using bound_fn = ::std::size_t (*)(::std::size_t);
	zlib_fn zlib{};
	zstd_fn zstd{};
	bound_fn bound{};

	static debug_encoder load(::std::uint32_t kind) noexcept
	{
#if !defined(_WIN32)
		if (kind == ELFCOMPRESS_ZLIB_V)
		{
			static auto const fn{[]() -> zlib_fn {
				void *h{::dlopen("libz.so.1", RTLD_LAZY | RTLD_LOCAL)};
				if (!h)
				{
					h = ::dlopen("libz.dylib", RTLD_LAZY | RTLD_LOCAL);
				}
				return h ? reinterpret_cast<zlib_fn>(::dlsym(h, "compress2")) : nullptr;
			}()};
			return {fn};
		}
		static auto const enc{[]() -> debug_encoder {
			void *h{::dlopen("libzstd.so.1", RTLD_LAZY | RTLD_LOCAL)};
			if (!h)
			{
				h = ::dlopen("libzstd.dylib", RTLD_LAZY | RTLD_LOCAL);
			}
			if (h)
			{
				return {nullptr, reinterpret_cast<zstd_fn>(::dlsym(h, "ZSTD_compress")),
						reinterpret_cast<bound_fn>(::dlsym(h, "ZSTD_compressBound"))};
			}
			return {};
		}()};
		return enc;
#else
		(void)kind;
		return {};
#endif
	}
};

// Relocations refer to uncompressed offsets. Compress after all patches, then
// compact in file order and write the new section table before hashing the file.
template <bool Is64, bool IsBE>
[[nodiscard]] inline bool compress_debug_sections(
	::fast_ld::core::linker_thread_pool &pool, ::std::uint32_t kind, int level, ::std::byte *base,
	::fast_ld::core::fld_vec<ElfShdr<Is64, IsBE>> &headers, ::std::byte const *names,
	::std::size_t &file_size, link_diagnostic &diag)
{
	using Chdr = ElfChdr<Is64, IsBE>;
	using Shdr = ElfShdr<Is64, IsBE>;
	using Word = typename elf_wire_types<Is64, IsBE>::uint_word;
	constexpr ::std::size_t align{Is64 ? 8u : 4u};
	auto const enc{debug_encoder::load(kind)};
	if (!enc.zlib && (!enc.zstd || !enc.bound))
	{
		diag.code = errc::invalid_argument;
		diag.message = ::fast_io::concat_fast_io("fast_ld: unavailable debug compression library: ",
			::std::string_view{kind == ELFCOMPRESS_ZLIB_V ? "libz" : "libzstd"});
		return false;
	}
	auto &eh{*reinterpret_cast<ElfEhdr<Is64, IsBE> *>(base)};
	::fast_ld::core::fld_vec<Shdr *> order{};
	::fast_ld::core::fld_vec<Shdr *> debug{};
	::std::size_t first{file_size};
	for (::std::size_t i{1u}; i < headers.size(); ++i)
	{
		auto &sh{headers[i]};
		if (sh.sh_type == SHT_NOBITS_V || !sh.sh_size)
		{
			continue;
		}
		order.push_back(__builtin_addressof(sh));
		if ((sh.sh_flags & SHF_ALLOC_V) == 0u && sh.sh_size > sizeof(Chdr) + align &&
			::std::string_view{reinterpret_cast<char const *>(names) + sh.sh_name}.starts_with(".debug"))
		{
			first = ::std::min(first, static_cast<::std::size_t>(sh.sh_offset));
			debug.push_back(__builtin_addressof(sh));
		}
	}
	if (debug.empty())
	{
		return true;
	}
	::std::atomic<bool> failed{};
	pool.parallel_for_index(debug.size(), [&](::std::size_t i, ::std::size_t) {
		auto &sh{*debug[i]};
		auto const size{static_cast<::std::size_t>(sh.sh_size)};
		auto *src{base + sh.sh_offset};
		::std::size_t const cap{enc.zlib ? size : enc.bound(size)};
		auto tmp{::std::make_unique_for_overwrite<::std::byte[]>(cap)};
		::std::size_t written{};
		if (enc.zlib)
		{
			unsigned long n{static_cast<unsigned long>(cap)};
			int const rc{enc.zlib(reinterpret_cast<unsigned char *>(tmp.get()), &n,
								 reinterpret_cast<unsigned char const *>(src), size, level)};
			if (rc == -5) // Z_BUF_ERROR: incompressible, keep original bytes.
			{
				return;
			}
			if (rc != 0)
			{
				failed.store(true, ::std::memory_order_relaxed);
				return;
			}
			written = n;
		}
		else
		{
			written = enc.zstd(tmp.get(), cap, src, size, level);
			if (written > cap)
			{
				failed.store(true, ::std::memory_order_relaxed);
				return;
			}
		}
		// Leave room for a possibly stricter alignment without growing the file.
		if (written + sizeof(Chdr) + align > size)
		{
			return;
		}
		Chdr ch{};
		ch.ch_type = kind;
		ch.ch_size = static_cast<Word>(size);
		ch.ch_addralign = static_cast<Word>(sh.sh_addralign);
		__builtin_memcpy(src, &ch, sizeof(ch));
		__builtin_memcpy(src + sizeof(ch), tmp.get(), written);
		sh.sh_size = static_cast<Word>(written + sizeof(ch));
		sh.sh_flags = static_cast<Word>(sh.sh_flags | SHF_COMPRESSED_V);
		sh.sh_addralign = align;
	});
	if (failed.load(::std::memory_order_relaxed))
	{
		diag.code = errc::io_failure;
		diag.message = ::fast_io::concat_fast_io("fast_ld: debug compression failed");
		return false;
	}
	::std::sort(order.begin(), order.end(), [](Shdr const *a, Shdr const *b) {
		return a->sh_offset < b->sh_offset;
	});
	::std::size_t cursor{first};
	for (auto *sh : order)
	{
		auto const old{static_cast<::std::size_t>(sh->sh_offset)};
		if (old < first)
		{
			continue;
		}
		// Never change a load segment in a final executable or shared library.
		auto const dest{eh.e_type != ET_REL_V && (sh->sh_flags & SHF_ALLOC_V) != 0u
			? old : ::fast_ld::core::align_up(cursor, ::std::max<::std::size_t>(1u, sh->sh_addralign))};
		__builtin_memmove(base + dest, base + old, sh->sh_size);
		__builtin_memset(base + cursor, 0, dest - cursor);
		sh->sh_offset = static_cast<Word>(dest);
		cursor = dest + sh->sh_size;
	}
	auto const table{::fast_ld::core::align_up(cursor, align)};
	__builtin_memset(base + cursor, 0, table - cursor);
	eh.e_shoff = static_cast<Word>(table);
	__builtin_memcpy(base + table, headers.data(), headers.size() * sizeof(Shdr));
	file_size = table + headers.size() * sizeof(Shdr);
	return true;
}

} // namespace fast_ld::elf
