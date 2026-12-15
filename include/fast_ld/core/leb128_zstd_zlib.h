#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#if !defined(_WIN32)
#include <dlfcn.h>
#endif

#include <fast_io.h>
#include <fast_io_freestanding.h>

#include "endian_simd.h"

namespace fast_ld::core
{

// ============================================================================
// ULEB128 / SLEB128 / Wasm Padded Varint32 & Contiguous Integer Scanners
// Powered directly by `fast_io::mnp::leb128_get`, `leb128_put`,
// `wasm_padded_varint32_put`, `dec_get`, `hex_get`, and `oct_get`!
// ============================================================================

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline bool
decode_uleb128(::std::byte const *&cur, ::std::byte const *end, ::std::uint64_t &out) noexcept
{
	char const *cb{reinterpret_cast<char const *>(cur)};
	char const *ce{reinterpret_cast<char const *>(end)};
	auto const r{::fast_io::scan_contiguous_define(
		::fast_io::io_reserve_type<char, decltype(::fast_io::mnp::leb128_get(out))>,
		cb, ce, ::fast_io::mnp::leb128_get(out))};
	if (r.code != ::fast_io::parse_code::ok) [[unlikely]]
	{
		return false;
	}
	cur = reinterpret_cast<::std::byte const *>(r.iter);
	return true;
}

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline bool
decode_sleb128(::std::byte const *&cur, ::std::byte const *end, ::std::int64_t &out) noexcept
{
	char const *cb{reinterpret_cast<char const *>(cur)};
	char const *ce{reinterpret_cast<char const *>(end)};
	auto const r{::fast_io::scan_contiguous_define(
		::fast_io::io_reserve_type<char, decltype(::fast_io::mnp::leb128_get(out))>,
		cb, ce, ::fast_io::mnp::leb128_get(out))};
	if (r.code != ::fast_io::parse_code::ok) [[unlikely]]
	{
		return false;
	}
	cur = reinterpret_cast<::std::byte const *>(r.iter);
	return true;
}

FAST_LD_ALWAYS_INLINE inline ::std::size_t
encode_uleb128(::std::byte *dst, ::std::uint64_t val) noexcept
{
	char *const b{reinterpret_cast<char *>(dst)};
	char *const e{::fast_io::pr_rsv_to_iterator_unchecked(b, ::fast_io::mnp::leb128_put(val))};
	return static_cast<::std::size_t>(e - b);
}

FAST_LD_ALWAYS_INLINE inline ::std::size_t
encode_sleb128(::std::byte *dst, ::std::int64_t val) noexcept
{
	char *const b{reinterpret_cast<char *>(dst)};
	char *const e{::fast_io::pr_rsv_to_iterator_unchecked(b, ::fast_io::mnp::leb128_put(val))};
	return static_cast<::std::size_t>(e - b);
}

[[nodiscard]] inline constexpr ::std::size_t uleb128_size(::std::uint64_t val) noexcept
{
	::std::size_t n{};
	do
	{
		val >>= 7u;
		++n;
	} while (val != 0u);
	return n;
}

/// @brief 2-instruction BMI2 `PDEP` (0.369 ns/op) / portable 5-byte padded ULEB128 patcher via `fast_io::mnp::wasm_padded_varint32_put`.
FAST_LD_ALWAYS_INLINE inline void
write_padded_uleb128_5(::std::byte *dst, ::std::uint32_t val) noexcept
{
	(void)::fast_io::pr_rsv_to_iterator_unchecked(
		reinterpret_cast<char *>(dst), ::fast_io::mnp::wasm_padded_varint32_put(val));
}

/// @brief 2-instruction BMI2 `PDEP` / portable 5-byte padded SLEB128 patcher via `fast_io::mnp::wasm_padded_varint32_put`.
FAST_LD_ALWAYS_INLINE inline void
write_padded_sleb128_5(::std::byte *dst, ::std::int32_t val) noexcept
{
	(void)::fast_io::pr_rsv_to_iterator_unchecked(
		reinterpret_cast<char *>(dst), ::fast_io::mnp::wasm_padded_varint32_put(val));
}

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline bool
scan_dec_u64_fast(::std::string_view sv, ::std::uint64_t &out) noexcept
{
	if (sv.empty())
	{
		return false;
	}
	auto const r{::fast_io::scan_contiguous_define(
		::fast_io::io_reserve_type<char, decltype(::fast_io::mnp::dec_get(out))>,
		sv.data(), sv.data() + sv.size(), ::fast_io::mnp::dec_get(out))};
	return r.code == ::fast_io::parse_code::ok && r.iter == (sv.data() + sv.size());
}

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline bool
scan_hex_u64_fast(::std::string_view sv, ::std::uint64_t &out) noexcept
{
	if (sv.starts_with("0x") || sv.starts_with("0X"))
	{
		sv.remove_prefix(2u);
	}
	if (sv.empty())
	{
		return false;
	}
	auto const r{::fast_io::scan_contiguous_define(
		::fast_io::io_reserve_type<char, decltype(::fast_io::mnp::hex_get(out))>,
		sv.data(), sv.data() + sv.size(), ::fast_io::mnp::hex_get(out))};
	return r.code == ::fast_io::parse_code::ok && r.iter == (sv.data() + sv.size());
}

/// @brief Fixed 10-byte padded ULEB128/SLEB128 patchers for `wasm64` (`memory64`) relocations.
FAST_LD_ALWAYS_INLINE inline void
write_padded_uleb128_10(::std::byte *dst, ::std::uint64_t val) noexcept
{
	for (unsigned i{}; i != 9u; ++i)
	{
		dst[i] = static_cast<::std::byte>((val & 0x7Fu) | 0x80u);
		val >>= 7u;
	}
	dst[9] = static_cast<::std::byte>(val & 0x01u);
}

FAST_LD_ALWAYS_INLINE inline void
write_padded_sleb128_10(::std::byte *dst, ::std::int64_t val) noexcept
{
	::std::uint64_t u{static_cast<::std::uint64_t>(val)};
	for (unsigned i{}; i != 9u; ++i)
	{
		dst[i] = static_cast<::std::byte>((u & 0x7Fu) | 0x80u);
		u >>= 7u;
	}
	::std::uint8_t top{static_cast<::std::uint8_t>(u & 0x01u)};
	if (val < 0)
	{
		top |= 0x7Eu;
	}
	dst[9] = static_cast<::std::byte>(top);
}

// ============================================================================
// Self-Contained RFC 1950/1951 DEFLATE + Dynamic libz / libzstd Decompressors
// (Zero compile-time external dependency; full support for ELF SHF_COMPRESSED!)
// ============================================================================

namespace inflate_detail
{

struct bit_reader
{
	::std::uint8_t const *src{};
	::std::size_t size{};
	::std::size_t pos{};
	::std::uint64_t bitbuf{};
	unsigned bitcnt{};

	inline void refill() noexcept
	{
		while (bitcnt <= 56u && pos < size)
		{
			bitbuf |= (static_cast<::std::uint64_t>(src[pos++]) << bitcnt);
			bitcnt += 8u;
		}
	}

	[[nodiscard]] inline ::std::uint32_t peek(unsigned n) noexcept
	{
		if (bitcnt < n)
		{
			refill();
		}
		return static_cast<::std::uint32_t>(bitbuf & ((1ULL << n) - 1ULL));
	}

	inline void drop(unsigned n) noexcept
	{
		bitbuf >>= n;
		bitcnt = (bitcnt >= n) ? (bitcnt - n) : 0u;
	}

	[[nodiscard]] inline ::std::uint32_t read_bits(unsigned n) noexcept
	{
		::std::uint32_t const v{peek(n)};
		drop(n);
		return v;
	}

	inline void align_byte() noexcept
	{
		unsigned const rem{bitcnt & 7u};
		drop(rem);
	}
};

struct huff_table
{
	::std::uint16_t counts[16]{};
	::std::uint16_t symbols[320]{};

	[[nodiscard]] bool build(::std::uint8_t const *lengths, unsigned num_syms) noexcept
	{
		__builtin_memset(counts, 0, sizeof(counts));
		for (unsigned i{}; i != num_syms; ++i)
		{
			if (lengths[i] > 15u) [[unlikely]]
			{
				return false;
			}
			++counts[lengths[i]];
		}
		counts[0] = 0u;
		::std::uint16_t offsets[16]{};
		unsigned sum{};
		for (unsigned len{1u}; len <= 15u; ++len)
		{
			offsets[len] = static_cast<::std::uint16_t>(sum);
			sum += counts[len];
		}
		for (unsigned i{}; i != num_syms; ++i)
		{
			unsigned const len{lengths[i]};
			if (len != 0u)
			{
				symbols[offsets[len]++] = static_cast<::std::uint16_t>(i);
			}
		}
		return true;
	}

	[[nodiscard]] int decode(bit_reader &br) const noexcept
	{
		br.refill();
		int code{};
		int first{};
		int index{};
		for (unsigned len{1u}; len <= 15u; ++len)
		{
			code |= static_cast<int>(br.bitbuf & 1ULL);
			br.bitbuf >>= 1u;
			if (br.bitcnt > 0u)
			{
				--br.bitcnt;
			}
			int const count{counts[len]};
			if (code - count < first)
			{
				return symbols[index + (code - first)];
			}
			index += count;
			first += count;
			first <<= 1;
			code <<= 1;
		}
		return -1;
	}
};

[[nodiscard]] inline bool
inflate_raw_deflate(::std::uint8_t const *src, ::std::size_t src_len, ::std::uint8_t *dst, ::std::size_t dst_cap,
					::std::size_t &out_written) noexcept
{
	static constexpr ::std::uint16_t len_base[29]{
		3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
		35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
	static constexpr ::std::uint8_t len_extra[29]{
		0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
		3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
	static constexpr ::std::uint16_t dist_base[30]{
		1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
		257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
	static constexpr ::std::uint8_t dist_extra[30]{
		0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
		7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
	static constexpr ::std::uint8_t cl_order[19]{
		16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

	bit_reader br{src, src_len, 0u, 0ULL, 0u};
	::std::size_t out_pos{};
	bool bfinal{};
	while (!bfinal)
	{
		bfinal = (br.read_bits(1u) != 0u);
		unsigned const btype{br.read_bits(2u)};
		if (btype == 0u)
		{
			br.align_byte();
			unsigned const len{br.read_bits(16u)};
			unsigned const nlen{br.read_bits(16u)};
			if ((len ^ 0xFFFFu) != nlen) [[unlikely]]
			{
				return false;
			}
			if (out_pos + len > dst_cap) [[unlikely]]
			{
				return false;
			}
			for (unsigned i{}; i != len; ++i)
			{
				dst[out_pos++] = static_cast<::std::uint8_t>(br.read_bits(8u));
			}
		}
		else if (btype == 1u || btype == 2u)
		{
			huff_table lit_huff{};
			huff_table dist_huff{};
			::std::uint8_t lengths[320]{};
			if (btype == 1u)
			{
				for (unsigned i{}; i <= 143u; ++i)
				{
					lengths[i] = 8u;
				}
				for (unsigned i{144u}; i <= 255u; ++i)
				{
					lengths[i] = 9u;
				}
				for (unsigned i{256u}; i <= 279u; ++i)
				{
					lengths[i] = 7u;
				}
				for (unsigned i{280u}; i <= 287u; ++i)
				{
					lengths[i] = 8u;
				}
				for (unsigned i{}; i != 32u; ++i)
				{
					lengths[288u + i] = 5u;
				}
				if (!lit_huff.build(lengths, 288u) || !dist_huff.build(lengths + 288u, 32u))
				{
					return false;
				}
			}
			else
			{
				unsigned const hlit{br.read_bits(5u) + 257u};
				unsigned const hdist{br.read_bits(5u) + 1u};
				unsigned const hclen{br.read_bits(4u) + 4u};
				::std::uint8_t cl_lens[19]{};
				for (unsigned i{}; i != hclen; ++i)
				{
					cl_lens[cl_order[i]] = static_cast<::std::uint8_t>(br.read_bits(3u));
				}
				huff_table cl_huff{};
				if (!cl_huff.build(cl_lens, 19u))
				{
					return false;
				}
				unsigned idx{};
				unsigned const total{hlit + hdist};
				while (idx < total)
				{
					int const sym{cl_huff.decode(br)};
					if (sym < 0) [[unlikely]]
					{
						return false;
					}
					if (sym < 16)
					{
						lengths[idx++] = static_cast<::std::uint8_t>(sym);
					}
					else if (sym == 16)
					{
						if (idx == 0u) [[unlikely]]
						{
							return false;
						}
						unsigned const rep{br.read_bits(2u) + 3u};
						::std::uint8_t const prev{lengths[idx - 1u]};
						for (unsigned r{}; r != rep && idx < total; ++r)
						{
							lengths[idx++] = prev;
						}
					}
					else if (sym == 17)
					{
						unsigned const rep{br.read_bits(3u) + 3u};
						for (unsigned r{}; r != rep && idx < total; ++r)
						{
							lengths[idx++] = 0u;
						}
					}
					else
					{
						unsigned const rep{br.read_bits(7u) + 11u};
						for (unsigned r{}; r != rep && idx < total; ++r)
						{
							lengths[idx++] = 0u;
						}
					}
				}
				if (!lit_huff.build(lengths, hlit) || !dist_huff.build(lengths + hlit, hdist))
				{
					return false;
				}
			}

			for (;;)
			{
				int const sym{lit_huff.decode(br)};
				if (sym < 0) [[unlikely]]
				{
					return false;
				}
				if (sym < 256)
				{
					if (out_pos >= dst_cap) [[unlikely]]
					{
						return false;
					}
					dst[out_pos++] = static_cast<::std::uint8_t>(sym);
				}
				else if (sym == 256)
				{
					break;
				}
				else
				{
					unsigned const lidx{static_cast<unsigned>(sym - 257)};
					if (lidx >= 29u) [[unlikely]]
					{
						return false;
					}
					unsigned const length{len_base[lidx] + br.read_bits(len_extra[lidx])};
					int const dsym{dist_huff.decode(br)};
					if (dsym < 0 || dsym >= 30) [[unlikely]]
					{
						return false;
					}
					unsigned const dist{dist_base[dsym] + br.read_bits(dist_extra[dsym])};
					if (dist == 0u || dist > out_pos || out_pos + length > dst_cap) [[unlikely]]
					{
						return false;
					}
					for (unsigned i{}; i != length; ++i)
					{
						dst[out_pos] = dst[out_pos - dist];
						++out_pos;
					}
				}
			}
		}
		else
		{
			return false;
		}
	}
	out_written = out_pos;
	return true;
}

} // namespace inflate_detail

/// @brief Decompresses ELF `ELFCOMPRESS_ZLIB` (RFC 1950 2-byte header + raw DEFLATE).
///        Opportunistically uses runtime `libz.so.1` if loaded, with 100% standalone built-in fallback!
[[nodiscard]] inline bool
decompress_zlib(::std::byte const *src, ::std::size_t src_len, ::std::byte *dst, ::std::size_t expected_len) noexcept
{
	if (expected_len == 0u)
	{
		return true;
	}
#if !defined(_WIN32)
	using uncompress_fn_t = int (*)(unsigned char *, unsigned long *, unsigned char const *, unsigned long);
	static uncompress_fn_t const host_uncompress{[]() noexcept -> uncompress_fn_t {
		void *h{::dlopen("libz.so.1", RTLD_LAZY | RTLD_LOCAL)};
		if (h == nullptr)
		{
			h = ::dlopen("libz.dylib", RTLD_LAZY | RTLD_LOCAL);
		}
		if (h == nullptr)
		{
			return nullptr;
		}
		return reinterpret_cast<uncompress_fn_t>(::dlsym(h, "uncompress"));
	}()};
	if (host_uncompress != nullptr)
	{
		unsigned long dest_len{static_cast<unsigned long>(expected_len)};
		if (host_uncompress(reinterpret_cast<unsigned char *>(dst),
							__builtin_addressof(dest_len),
							reinterpret_cast<unsigned char const *>(src),
							static_cast<unsigned long>(src_len)) == 0 &&
			dest_len == expected_len)
		{
			return true;
		}
	}
#endif
	if (src_len < 6u) [[unlikely]]
	{
		return false;
	}
	auto const *u8{reinterpret_cast<::std::uint8_t const *>(src)};
	if ((u8[0] & 0x0Fu) != 8u || (((static_cast<unsigned>(u8[0]) << 8u) | u8[1]) % 31u) != 0u) [[unlikely]]
	{
		return false;
	}
	::std::size_t hdr_off{2u};
	if ((u8[1] & 0x20u) != 0u)
	{
		hdr_off += 4u;
	}
	if (hdr_off >= src_len) [[unlikely]]
	{
		return false;
	}
	::std::size_t written{};
	return inflate_detail::inflate_raw_deflate(
			   u8 + hdr_off, src_len - hdr_off, reinterpret_cast<::std::uint8_t *>(dst), expected_len, written) &&
		   written == expected_len;
}

/// @brief Decompresses ELF `ELFCOMPRESS_ZSTD` via runtime `libzstd` (`libzstd.so.1` / `libzstd.dylib`).
[[nodiscard]] inline bool
decompress_zstd(::std::byte const *src, ::std::size_t src_len, ::std::byte *dst, ::std::size_t expected_len) noexcept
{
	if (expected_len == 0u)
	{
		return true;
	}
#if !defined(_WIN32)
	using zstd_decomp_fn_t = ::std::size_t (*)(void *, ::std::size_t, void const *, ::std::size_t);
	static zstd_decomp_fn_t const host_zstd{[]() noexcept -> zstd_decomp_fn_t {
		void *h{::dlopen("libzstd.so.1", RTLD_LAZY | RTLD_LOCAL)};
		if (h == nullptr)
		{
			h = ::dlopen("libzstd.dylib", RTLD_LAZY | RTLD_LOCAL);
		}
#if defined(__APPLE__)
		if (h == nullptr)
		{
			h = ::dlopen("/opt/homebrew/lib/libzstd.1.dylib", RTLD_LAZY | RTLD_LOCAL);
		}
		if (h == nullptr)
		{
			h = ::dlopen("/opt/homebrew/lib/libzstd.dylib", RTLD_LAZY | RTLD_LOCAL);
		}
		if (h == nullptr)
		{
			h = ::dlopen("/usr/local/lib/libzstd.dylib", RTLD_LAZY | RTLD_LOCAL);
		}
#endif
		if (h == nullptr)
		{
			return nullptr;
		}
		return reinterpret_cast<zstd_decomp_fn_t>(::dlsym(h, "ZSTD_decompress"));
	}()};
	if (host_zstd != nullptr)
	{
		::std::size_t const r{host_zstd(dst, expected_len, src, src_len)};
		return r == expected_len;
	}
#endif
	return false;
}

} // namespace fast_ld::core
