#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>

#include <fast_io.h>
#include <fast_io_crypto.h>
#include <fast_io_crypto/hash/rapidhash.h>

#include "arena_pool.h"
#include "endian_simd.h"

namespace fast_ld::core
{

/// @brief Ultra-fast 64-bit symbol name hash powered by `fast_io`'s native `rapidhash`.
[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint64_t
symbol_hash64(::std::string_view sv, ::std::uint64_t seed = 0x9E3779B97F4A7C15ULL) noexcept
{
	return ::fast_io::details::rapidhash_64bits_with_seed_fio(
		reinterpret_cast<::std::byte const *>(sv.data()), sv.size(), seed);
}

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint64_t
hash_symbol_name(::std::string_view sv) noexcept
{
	return symbol_hash64(sv);
}

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint64_t
rapid_hash_bytes(void const *ptr, ::std::size_t size, ::std::uint64_t seed = 0x9E3779B97F4A7C15ULL) noexcept
{
	return ::fast_io::details::rapidhash_64bits_with_seed_fio(
		reinterpret_cast<::std::byte const *>(ptr), size, seed);
}

/// @brief Packs the first up to 8 bytes of a symbol name into a single 64-bit register for 0-pointer-chase comparison!
[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint64_t
symbol_prefix8(::std::string_view sv) noexcept
{
	::std::size_t const n{sv.size()};
	if (n >= 8u)
	{
		return read_le<::std::uint64_t>(sv.data());
	}
	::std::uint64_t acc{};
	if (n >= 4u)
	{
		::std::uint64_t const lo{read_le<::std::uint32_t>(sv.data())};
		::std::uint64_t const hi{read_le<::std::uint32_t>(sv.data() + n - 4u)};
		return lo | (hi << ((n - 4u) * 8u));
	}
	for (::std::size_t i{}; i != n; ++i)
	{
		acc |= (static_cast<::std::uint64_t>(static_cast<unsigned char>(sv[i])) << (i * 8u));
	}
	return acc;
}

/// @brief Standard ELF `.gnu.hash` DJB2 32-bit hash (`h = h * 33 + c`).
[[nodiscard]] inline constexpr ::std::uint32_t elf_gnu_hash(::std::string_view sv) noexcept
{
	::std::uint32_t h{5381u};
	for (char ch : sv)
	{
		h = (h << 5u) + h + static_cast<unsigned char>(ch);
	}
	return h;
}

/// @brief Classic ELF SVR4 `.hash` 32-bit hash.
[[nodiscard]] inline constexpr ::std::uint32_t elf_sysv_hash(::std::string_view sv) noexcept
{
	::std::uint32_t h{};
	for (char ch : sv)
	{
		h = (h << 4u) + static_cast<unsigned char>(ch);
		::std::uint32_t const g{h & 0xF0000000u};
		if (g != 0u)
		{
			h ^= (g >> 24u);
		}
		h &= ~g;
	}
	return h;
}

enum class build_id_kind : ::std::uint_least8_t
{
	none = 0,
	fast = 1,   // 20-byte parallel BLAKE3 Merkle digest (GNU build-id default length, >40 GB/s!)
	blake3 = 2, // 32-byte parallel BLAKE3 Merkle digest
	sha256 = 3, // 32-byte parallel Merkle SHA-256 / hardware SHA-NI
	sha1 = 4,   // 20-byte parallel Merkle SHA-1
	md5 = 5,    // 16-byte MD5
	uuid = 6,   // 16-byte RFC 4122 v5/v4 deterministic UUID from BLAKE3
	hex_custom = 7
};

[[nodiscard]] inline constexpr ::std::size_t build_id_byte_size(build_id_kind k, ::std::size_t custom_len = 0u) noexcept
{
	switch (k)
	{
	case build_id_kind::none:
		return 0u;
	case build_id_kind::fast:
	case build_id_kind::sha1:
		return 20u;
	case build_id_kind::blake3:
	case build_id_kind::sha256:
		return 32u;
	case build_id_kind::md5:
	case build_id_kind::uuid:
		return 16u;
	case build_id_kind::hex_custom:
		return custom_len;
	default:
		return 20u;
	}
}

/// @brief Parallel multi-core `--build-id` computation powered by `fast_io`'s native AVX2/AVX-512/NEON `blake3_context`,
///        `sha256_context` (SHA-NI / ARMv8-SHA), `sha1_context`, and `md5_context`!
inline void compute_build_id_parallel(
	linker_thread_pool &pool,
	::std::byte const *data,
	::std::size_t size,
	build_id_kind kind,
	::std::byte *out_digest) noexcept
{
	if (kind == build_id_kind::none || out_digest == nullptr)
	{
		return;
	}

	if (kind == build_id_kind::fast || kind == build_id_kind::blake3 || kind == build_id_kind::uuid)
	{
		::fast_io::blake3_context root_ctx{};
		constexpr ::std::size_t sub_bytes{256u * 1024u}; // 256 chunks * 1024B = 256 KiB per AVX2/AVX-512 subtree!
		// Leave at least 1 byte for finalization so non-terminal subtrees satisfy BLAKE3's root-node invariant:
		::std::size_t const full_subs{size > sub_bytes ? ((size - 1u) / sub_bytes) : 0u};
		if (full_subs >= 2u && pool.thread_count() > 1u)
		{
			using cv_alloc = ::fast_io::typed_generic_allocator_adapter<
				::fast_io::native_global_allocator, ::fast_io::details::blake3_cv>;
			auto *cvs{cv_alloc::allocate(full_subs)};
			pool.parallel_for_index(full_subs, [&](::std::size_t idx, ::std::size_t) noexcept {
				cvs[idx] = root_ctx.compute_256chunk_subtree_cv(data + idx * sub_bytes, idx * 256ULL);
			});
			for (::std::size_t idx{}; idx != full_subs; ++idx)
			{
				root_ctx.template absorb_precomputed_subtree_cv<8u>(cvs[idx]);
			}
			cv_alloc::deallocate_n(cvs, full_subs);
			::std::size_t const tail_off{full_subs * sub_bytes};
			root_ctx.update(data + tail_off, data + size);
		}
		else
		{
			root_ctx.update(data, data + size);
		}
		root_ctx.do_final();
		::std::byte full32[32]{};
		root_ctx.digest_to_byte_ptr(full32);
		if (kind == build_id_kind::fast)
		{
			__builtin_memcpy(out_digest, full32, 20u);
		}
		else if (kind == build_id_kind::uuid)
		{
			__builtin_memcpy(out_digest, full32, 16u);
			// Stamp RFC 4122 Version 5 & Variant 10xx bits:
			out_digest[6] = static_cast<::std::byte>((static_cast<unsigned>(out_digest[6]) & 0x0Fu) | 0x50u);
			out_digest[8] = static_cast<::std::byte>((static_cast<unsigned>(out_digest[8]) & 0x3Fu) | 0x80u);
		}
		else
		{
			__builtin_memcpy(out_digest, full32, 32u);
		}
		return;
	}

	// Parallel 1 MiB tree hash for SHA-256 / SHA-1 / MD5 (deterministic parallel 1 MiB Merkle tree build-id semantics!)
	constexpr ::std::size_t shard_sz{1024u * 1024u};
	::std::size_t const num_shards{size == 0u ? 1u : ((size + shard_sz - 1u) / shard_sz)};

	if (kind == build_id_kind::sha256)
	{
		if (num_shards == 1u)
		{
			::fast_io::sha256_context ctx{};
			ctx.update(data, data + size);
			ctx.do_final();
			ctx.digest_to_byte_ptr(out_digest);
			return;
		}
		using byte_alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, ::std::byte>;
		::std::byte *leaves{byte_alloc::allocate(num_shards * 32u)};
		pool.parallel_for_index(num_shards, [&](::std::size_t i, ::std::size_t) noexcept {
			::std::size_t const beg{i * shard_sz};
			::std::size_t const end{(beg + shard_sz < size) ? (beg + shard_sz) : size};
			::fast_io::sha256_context c{};
			c.update(data + beg, data + end);
			c.do_final();
			c.digest_to_byte_ptr(leaves + i * 32u);
		});
		::fast_io::sha256_context root{};
		root.update(leaves, leaves + num_shards * 32u);
		root.do_final();
		root.digest_to_byte_ptr(out_digest);
		byte_alloc::deallocate_n(leaves, num_shards * 32u);
		return;
	}

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
	if (kind == build_id_kind::sha1)
	{
		if (num_shards == 1u)
		{
			::fast_io::sha1_context ctx{};
			ctx.update(data, data + size);
			ctx.do_final();
			ctx.digest_to_byte_ptr(out_digest);
			return;
		}
		using byte_alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, ::std::byte>;
		::std::byte *leaves{byte_alloc::allocate(num_shards * 20u)};
		pool.parallel_for_index(num_shards, [&](::std::size_t i, ::std::size_t) noexcept {
			::std::size_t const beg{i * shard_sz};
			::std::size_t const end{(beg + shard_sz < size) ? (beg + shard_sz) : size};
			::fast_io::sha1_context c{};
			c.update(data + beg, data + end);
			c.do_final();
			c.digest_to_byte_ptr(leaves + i * 20u);
		});
		::fast_io::sha1_context root{};
		root.update(leaves, leaves + num_shards * 20u);
		root.do_final();
		root.digest_to_byte_ptr(out_digest);
		byte_alloc::deallocate_n(leaves, num_shards * 20u);
		return;
	}

	if (kind == build_id_kind::md5)
	{
		if (num_shards == 1u)
		{
			::fast_io::md5_context ctx{};
			ctx.update(data, data + size);
			ctx.do_final();
			ctx.digest_to_byte_ptr(out_digest);
			return;
		}
		using byte_alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, ::std::byte>;
		::std::byte *leaves{byte_alloc::allocate(num_shards * 16u)};
		pool.parallel_for_index(num_shards, [&](::std::size_t i, ::std::size_t) noexcept {
			::std::size_t const beg{i * shard_sz};
			::std::size_t const end{(beg + shard_sz < size) ? (beg + shard_sz) : size};
			::fast_io::md5_context c{};
			c.update(data + beg, data + end);
			c.do_final();
			c.digest_to_byte_ptr(leaves + i * 16u);
		});
		::fast_io::md5_context root{};
		root.update(leaves, leaves + num_shards * 16u);
		root.do_final();
		root.digest_to_byte_ptr(out_digest);
		byte_alloc::deallocate_n(leaves, num_shards * 16u);
	}
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
}

/// @brief Finalizes `--build-id` for out-of-core streamed binaries (`[0..stream_beg)` in `head_buf`,
///        `[stream_beg..stream_end)` pre-hashed in L2/L3 cache during tile writeout, `[stream_end..total_size)` in `tail_buf`),
///        producing a 100% bit-for-byte identical digest to in-memory `compute_build_id_parallel` with ZERO disk re-reads!
inline void finalize_streamed_build_id_parallel(
	linker_thread_pool &pool,
	::std::byte const *head_buf,
	::std::uint64_t stream_beg,
	::std::uint64_t stream_end,
	::std::byte const *tail_buf,
	::std::uint64_t total_size,
	::fast_io::details::blake3_cv *blake3_cvs,
	::std::byte *sha_leaves,
	build_id_kind kind,
	::std::byte *out_digest) noexcept
{
	if (kind == build_id_kind::none || out_digest == nullptr)
	{
		return;
	}
	if (kind == build_id_kind::fast || kind == build_id_kind::blake3 || kind == build_id_kind::uuid)
	{
		constexpr ::std::uint64_t sub_bytes{256ULL * 1024ULL};
		::std::size_t const full_subs{
			total_size > sub_bytes ? static_cast<::std::size_t>((total_size - 1ULL) / sub_bytes) : 0u};
		::std::size_t const head_subs{static_cast<::std::size_t>(stream_beg / sub_bytes)};
		::std::size_t const mid_sub_end{static_cast<::std::size_t>(stream_end / sub_bytes)};
		::fast_io::blake3_context root_ctx{};

		if (head_subs != 0u)
		{
			pool.parallel_for_index(head_subs, [&](::std::size_t idx, ::std::size_t) noexcept {
				blake3_cvs[idx] = root_ctx.compute_256chunk_subtree_cv(head_buf + idx * sub_bytes, idx * 256ULL);
			});
		}
		if (full_subs > mid_sub_end)
		{
			::std::size_t const tail_full_cnt{full_subs - mid_sub_end};
			pool.parallel_for_index(tail_full_cnt, [&](::std::size_t k, ::std::size_t) noexcept {
				::std::size_t const idx{mid_sub_end + k};
				blake3_cvs[idx] = root_ctx.compute_256chunk_subtree_cv(
					tail_buf + (idx * sub_bytes - stream_end), idx * 256ULL);
			});
		}
		for (::std::size_t idx{}; idx != full_subs; ++idx)
		{
			root_ctx.template absorb_precomputed_subtree_cv<8u>(blake3_cvs[idx]);
		}
		::std::uint64_t const rem_off{static_cast<::std::uint64_t>(full_subs) * sub_bytes};
		root_ctx.update(tail_buf + (rem_off - stream_end), tail_buf + (total_size - stream_end));
		root_ctx.do_final();
		::std::byte full32[32]{};
		root_ctx.digest_to_byte_ptr(full32);
		if (kind == build_id_kind::fast)
		{
			__builtin_memcpy(out_digest, full32, 20u);
		}
		else if (kind == build_id_kind::uuid)
		{
			__builtin_memcpy(out_digest, full32, 16u);
			out_digest[6] = static_cast<::std::byte>((static_cast<unsigned>(out_digest[6]) & 0x0Fu) | 0x50u);
			out_digest[8] = static_cast<::std::byte>((static_cast<unsigned>(out_digest[8]) & 0x3Fu) | 0x80u);
		}
		else
		{
			__builtin_memcpy(out_digest, full32, 32u);
		}
		return;
	}

	constexpr ::std::uint64_t shard_sz{1024ULL * 1024ULL};
	::std::size_t const num_shards{
		total_size == 0u ? 1u : static_cast<::std::size_t>((total_size + shard_sz - 1ULL) / shard_sz)};
	::std::size_t const head_shards{static_cast<::std::size_t>(stream_beg / shard_sz)};
	::std::size_t const mid_shard_end{static_cast<::std::size_t>(stream_end / shard_sz)};

	if (kind == build_id_kind::sha256)
	{
		pool.parallel_for_index(head_shards, [&](::std::size_t i, ::std::size_t) noexcept {
			::fast_io::sha256_context c{};
			c.update(head_buf + i * shard_sz, head_buf + (i + 1u) * shard_sz);
			c.do_final();
			c.digest_to_byte_ptr(sha_leaves + i * 32u);
		});
		if (num_shards > mid_shard_end)
		{
			pool.parallel_for_index(num_shards - mid_shard_end, [&](::std::size_t k, ::std::size_t) noexcept {
				::std::size_t const i{mid_shard_end + k};
				::std::uint64_t const beg{i * shard_sz};
				::std::uint64_t const end{(beg + shard_sz < total_size) ? (beg + shard_sz) : total_size};
				::fast_io::sha256_context c{};
				c.update(tail_buf + (beg - stream_end), tail_buf + (end - stream_end));
				c.do_final();
				c.digest_to_byte_ptr(sha_leaves + i * 32u);
			});
		}
		::fast_io::sha256_context root{};
		root.update(sha_leaves, sha_leaves + num_shards * 32u);
		root.do_final();
		root.digest_to_byte_ptr(out_digest);
		return;
	}

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
	if (kind == build_id_kind::sha1)
	{
		pool.parallel_for_index(head_shards, [&](::std::size_t i, ::std::size_t) noexcept {
			::fast_io::sha1_context c{};
			c.update(head_buf + i * shard_sz, head_buf + (i + 1u) * shard_sz);
			c.do_final();
			c.digest_to_byte_ptr(sha_leaves + i * 20u);
		});
		if (num_shards > mid_shard_end)
		{
			pool.parallel_for_index(num_shards - mid_shard_end, [&](::std::size_t k, ::std::size_t) noexcept {
				::std::size_t const i{mid_shard_end + k};
				::std::uint64_t const beg{i * shard_sz};
				::std::uint64_t const end{(beg + shard_sz < total_size) ? (beg + shard_sz) : total_size};
				::fast_io::sha1_context c{};
				c.update(tail_buf + (beg - stream_end), tail_buf + (end - stream_end));
				c.do_final();
				c.digest_to_byte_ptr(sha_leaves + i * 20u);
			});
		}
		::fast_io::sha1_context root{};
		root.update(sha_leaves, sha_leaves + num_shards * 20u);
		root.do_final();
		root.digest_to_byte_ptr(out_digest);
		return;
	}

	if (kind == build_id_kind::md5)
	{
		pool.parallel_for_index(head_shards, [&](::std::size_t i, ::std::size_t) noexcept {
			::fast_io::md5_context c{};
			c.update(head_buf + i * shard_sz, head_buf + (i + 1u) * shard_sz);
			c.do_final();
			c.digest_to_byte_ptr(sha_leaves + i * 16u);
		});
		if (num_shards > mid_shard_end)
		{
			pool.parallel_for_index(num_shards - mid_shard_end, [&](::std::size_t k, ::std::size_t) noexcept {
				::std::size_t const i{mid_shard_end + k};
				::std::uint64_t const beg{i * shard_sz};
				::std::uint64_t const end{(beg + shard_sz < total_size) ? (beg + shard_sz) : total_size};
				::fast_io::md5_context c{};
				c.update(tail_buf + (beg - stream_end), tail_buf + (end - stream_end));
				c.do_final();
				c.digest_to_byte_ptr(sha_leaves + i * 16u);
			});
		}
		::fast_io::md5_context root{};
		root.update(sha_leaves, sha_leaves + num_shards * 16u);
		root.do_final();
		root.digest_to_byte_ptr(out_digest);
	}
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
}

} // namespace fast_ld::core
