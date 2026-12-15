#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#include "elf_objects.h"

namespace fast_ld::elf
{

// A relocation can point into a string, not just at its first byte. Start
// the search at the string covering the preceding 128-byte boundary.
struct debug_string_map
{
	struct piece
	{
		::std::uint32_t input;
		::std::uint32_t output;
	};

	piece *pieces;
	::std::uint32_t *index;
	::std::uint32_t count;

	[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint64_t translate(::std::uint64_t offset) const noexcept
	{
		if (offset >= pieces[count].input) [[unlikely]]
		{
			auto const &last{pieces[count - 1u]};
			return last.output + (offset - last.input);
		}
		auto i{index[offset >> 7u]};
		while (pieces[i + 1u].input <= offset)
		{
			++i;
		}
		return pieces[i].output + (offset - pieces[i].input);
	}
};

namespace linker_impl
{

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline bool debug_memeq(
	::std::byte const *a, ::std::byte const *b, ::std::uint32_t len) noexcept
{
	if (len >= 32u)
	{
#if defined(__AVX512BW__) && (defined(__GNUC__) || defined(__clang__))
		if (len >= 64u)
		{
			using v64 [[gnu::vector_size(64)]] = char;
			auto eq64 = [](::std::byte const *x, ::std::byte const *y) noexcept -> bool {
				v64 vx, vy;
				__builtin_memcpy(&vx, x, 64u);
				__builtin_memcpy(&vy, y, 64u);
				return __builtin_ia32_ucmpb512_mask(vx, vy, 4, ~0ULL) == 0ULL;
			};
			if (!eq64(a, b))
			{
				return false;
			}
			if (len <= 128u)
			{
				return eq64(a + len - 64u, b + len - 64u);
			}
			::std::uint32_t off{64u};
			for (; len - off > 64u; off += 64u)
			{
				if (!eq64(a + off, b + off))
				{
					return false;
				}
			}
			return eq64(a + len - 64u, b + len - 64u);
		}
#endif
#if defined(__AVX2__) && (defined(__GNUC__) || defined(__clang__))
		using v32 [[gnu::vector_size(32)]] = char;
		auto eq32 = [](::std::byte const *x, ::std::byte const *y) noexcept -> bool {
			v32 vx, vy;
			__builtin_memcpy(&vx, x, 32u);
			__builtin_memcpy(&vy, y, 32u);
			return static_cast<::std::uint32_t>(__builtin_ia32_pmovmskb256(reinterpret_cast<v32>(vx == vy))) == 0xFFFFFFFFu;
		};
		if (!eq32(a, b))
		{
			return false;
		}
		if (len <= 64u)
		{
			return eq32(a + len - 32u, b + len - 32u);
		}
		::std::uint32_t off{32u};
		for (; len - off > 32u; off += 32u)
		{
			if (!eq32(a + off, b + off))
			{
				return false;
			}
		}
		return eq32(a + len - 32u, b + len - 32u);
#elif defined(__aarch64__) && defined(__ARM_NEON) && !defined(__AARCH64EB__) && (defined(__GNUC__) || defined(__clang__))
		auto eq32 = [](::std::byte const *x, ::std::byte const *y) noexcept -> bool {
			auto const *px{reinterpret_cast<::std::uint8_t const *>(x)};
			auto const *py{reinterpret_cast<::std::uint8_t const *>(y)};
			uint8x16_t const d0{veorq_u8(vld1q_u8(px), vld1q_u8(py))};
			uint8x16_t const d1{veorq_u8(vld1q_u8(px + 16u), vld1q_u8(py + 16u))};
			return vmaxvq_u32(vreinterpretq_u32_u8(vorrq_u8(d0, d1))) == 0u;
		};
		if (!eq32(a, b))
		{
			return false;
		}
		if (len <= 64u)
		{
			return eq32(a + len - 32u, b + len - 32u);
		}
		::std::uint32_t off{32u};
		for (; len - off > 32u; off += 32u)
		{
			if (!eq32(a + off, b + off))
			{
				return false;
			}
		}
		return eq32(a + len - 32u, b + len - 32u);
#elif (defined(__SSE2__) || defined(__aarch64__)) && (defined(__GNUC__) || defined(__clang__))
		::std::uint32_t off{};
		for (; len - off > 16u; off += 16u)
		{
			::std::uint64_t a0, a1, b0, b1;
			__builtin_memcpy(&a0, a + off, 8u);
			__builtin_memcpy(&b0, b + off, 8u);
			__builtin_memcpy(&a1, a + off + 8u, 8u);
			__builtin_memcpy(&b1, b + off + 8u, 8u);
			if (((a0 ^ b0) | (a1 ^ b1)) != 0ULL)
			{
				return false;
			}
		}
		::std::uint64_t a0, a1, b0, b1;
		__builtin_memcpy(&a0, a + len - 16u, 8u);
		__builtin_memcpy(&b0, b + len - 16u, 8u);
		__builtin_memcpy(&a1, a + len - 8u, 8u);
		__builtin_memcpy(&b1, b + len - 8u, 8u);
		return ((a0 ^ b0) | (a1 ^ b1)) == 0ULL;
#else
		return __builtin_memcmp(a, b, len) == 0;
#endif
	}
	if (len >= 16u)
	{
		::std::uint64_t a0, a1, b0, b1;
		__builtin_memcpy(&a0, a, 8u);
		__builtin_memcpy(&b0, b, 8u);
		__builtin_memcpy(&a1, a + 8u, 8u);
		__builtin_memcpy(&b1, b + 8u, 8u);
		if (((a0 ^ b0) | (a1 ^ b1)) != 0ULL)
		{
			return false;
		}
		__builtin_memcpy(&a0, a + len - 16u, 8u);
		__builtin_memcpy(&b0, b + len - 16u, 8u);
		__builtin_memcpy(&a1, a + len - 8u, 8u);
		__builtin_memcpy(&b1, b + len - 8u, 8u);
		return ((a0 ^ b0) | (a1 ^ b1)) == 0ULL;
	}
	if (len >= 8u)
	{
		::std::uint64_t a0, b0, a1, b1;
		__builtin_memcpy(&a0, a, 8u);
		__builtin_memcpy(&b0, b, 8u);
		__builtin_memcpy(&a1, a + len - 8u, 8u);
		__builtin_memcpy(&b1, b + len - 8u, 8u);
		return ((a0 ^ b0) | (a1 ^ b1)) == 0ULL;
	}
	if (len >= 4u)
	{
		::std::uint32_t a0, b0, a1, b1;
		__builtin_memcpy(&a0, a, 4u);
		__builtin_memcpy(&b0, b, 4u);
		__builtin_memcpy(&a1, a + len - 4u, 4u);
		__builtin_memcpy(&b1, b + len - 4u, 4u);
		return ((a0 ^ b0) | (a1 ^ b1)) == 0u;
	}
	for (::std::uint32_t i{}; i != len; ++i)
	{
		if (a[i] != b[i])
		{
			return false;
		}
	}
	return true;
}

FAST_LD_ALWAYS_INLINE inline void debug_memcpy_fast(
	::std::byte *dst, ::std::byte const *src, ::std::size_t n) noexcept
{
#if (defined(__AVX2__) || (defined(__aarch64__) && defined(__ARM_NEON))) && (defined(__GNUC__) || defined(__clang__))
	// Keep medium-sized strings inline. End the last copy exactly at n,
	// overlapping only bytes already written by this call.
	if (n > 128u && n <= 512u)
	{
		::std::size_t i{};
		do
		{
			__builtin_memcpy(dst + i, src + i, 128u);
			i += 128u;
		} while (n - i > 128u);
		if (n - i > 64u)
		{
			__builtin_memcpy(dst + n - 128u, src + n - 128u, 128u);
		}
		else
		{
			__builtin_memcpy(dst + n - 64u, src + n - 64u, 64u);
		}
		return;
	}
	if (n <= 128u)
	{
		if (n >= 64u)
		{
			using v32 [[gnu::vector_size(32)]] = char;
			v32 a0, a1, b0, b1;
			__builtin_memcpy(&a0, src, 32u);
			__builtin_memcpy(&a1, src + 32u, 32u);
			__builtin_memcpy(&b0, src + n - 64u, 32u);
			__builtin_memcpy(&b1, src + n - 32u, 32u);
			__builtin_memcpy(dst, &a0, 32u);
			__builtin_memcpy(dst + 32u, &a1, 32u);
			__builtin_memcpy(dst + n - 64u, &b0, 32u);
			__builtin_memcpy(dst + n - 32u, &b1, 32u);
			return;
		}
		if (n >= 32u)
		{
			using v32 [[gnu::vector_size(32)]] = char;
			v32 a0, a1;
			__builtin_memcpy(&a0, src, 32u);
			__builtin_memcpy(&a1, src + n - 32u, 32u);
			__builtin_memcpy(dst, &a0, 32u);
			__builtin_memcpy(dst + n - 32u, &a1, 32u);
			return;
		}
		if (n >= 16u)
		{
			using v16 [[gnu::vector_size(16)]] = char;
			v16 a0, a1;
			__builtin_memcpy(&a0, src, 16u);
			__builtin_memcpy(&a1, src + n - 16u, 16u);
			__builtin_memcpy(dst, &a0, 16u);
			__builtin_memcpy(dst + n - 16u, &a1, 16u);
			return;
		}
		if (n >= 8u)
		{
			::std::uint64_t a0, a1;
			__builtin_memcpy(&a0, src, 8u);
			__builtin_memcpy(&a1, src + n - 8u, 8u);
			__builtin_memcpy(dst, &a0, 8u);
			__builtin_memcpy(dst + n - 8u, &a1, 8u);
			return;
		}
		if (n >= 4u)
		{
			::std::uint32_t a0, a1;
			__builtin_memcpy(&a0, src, 4u);
			__builtin_memcpy(&a1, src + n - 4u, 4u);
			__builtin_memcpy(dst, &a0, 4u);
			__builtin_memcpy(dst + n - 4u, &a1, 4u);
			return;
		}
		for (::std::size_t i{}; i != n; ++i)
		{
			dst[i] = src[i];
		}
		return;
	}
#endif
	__builtin_memcpy(dst, src, n);
}

// Compare the bytes while both mappings are still local to this worker.
// A failure must survive all later, successful tiles until the caller joins.
struct debug_string_verifier
{
	bool enabled;
	::std::atomic<bool> failed{};

	void check(::std::byte const *dst, ::std::byte const *src, ::std::size_t size) noexcept
	{
		if (enabled)
		{
			// Keep the compiler from forwarding the source in place of a readback.
			::std::atomic_signal_fence(::std::memory_order_seq_cst);
			if (__builtin_memcmp(dst, src, size) != 0) [[unlikely]]
			{
				failed.store(true, ::std::memory_order_relaxed);
			}
		}
	}

	void copy(::std::byte *dst, ::std::byte const *src, ::std::size_t size) noexcept
	{
		debug_memcpy_fast(dst, src, size);
		check(dst, src, size);
	}
};

// Unique strings in output order. The input mappings stay live until all
// output tiles have been written, including partial strings at tile edges.
struct debug_string_runs
{
	struct run
	{
		::std::byte const *source;
		::std::uint32_t begin;
		::std::uint32_t end;
	};

	::fast_ld::core::arena_span<run> spans{};

	void write(::std::byte *dst, ::std::size_t begin, ::std::size_t end, debug_string_verifier &verify) const noexcept
	{
		if (begin >= end || spans.empty())
		{
			return;
		}
		// Clip only the two boundary runs. All interior runs lie in this tile.
		auto const *last{spans.end()};
		auto const *p{::std::lower_bound(spans.begin(), last, begin,
										 [](run const &r, ::std::size_t off) noexcept { return r.end <= off; })};
		if (p != last && p->begin < begin)
		{
			auto const hi{::std::min<::std::size_t>(p->end, end)};
			verify.copy(dst, p->source + (begin - p->begin), hi - begin);
			++p;
		}
		for (; p != last && p->end <= end; ++p)
		{
#if defined(__GNUC__) || defined(__clang__)
			if (last - p > 24)
			{
				auto const &pf{p[24]};
				__builtin_prefetch(pf.source, 0, 1);
				if (pf.end - pf.begin > 64u)
				{
					__builtin_prefetch(pf.source + 64u, 0, 1);
				}
			}
#endif
			verify.copy(dst + (p->begin - begin), p->source, p->end - p->begin);
		}
		if (p != last && p->begin < end)
		{
			verify.copy(dst + (p->begin - begin), p->source, end - p->begin);
		}
	}
};

struct debug_string_pool
{
	::std::byte const *data{};
	::std::size_t size{};
	debug_string_runs runs{};
	debug_string_map *maps{};
	::std::uint64_t simd_bytes{};
};

// Only use exact lane masks. A word-at-a-time "has zero" test can also
// mark a byte of value 1 following a NUL, which would split a valid name.
#if ((defined(__GNUC__) || defined(__clang__)) && (defined(__SSE2__) || defined(__aarch64__))) || defined(_M_X64)
inline constexpr bool has_debug_string_simd{true};
#else
inline constexpr bool has_debug_string_simd{false};
#endif

[[nodiscard]] FAST_LD_ALWAYS_INLINE inline ::std::uint64_t debug_zero_mask(char const *p) noexcept
{
#if defined(__AVX512BW__) && (defined(__GNUC__) || defined(__clang__))
	using block64 [[gnu::vector_size(64)]] = char;
	block64 v;
	__builtin_memcpy(&v, p, sizeof(v));
	return __builtin_ia32_ucmpb512_mask(v, block64{}, 0, ~0ULL);
#elif defined(__AVX2__) && (defined(__GNUC__) || defined(__clang__))
	using block [[gnu::vector_size(32)]] = char;
	auto mask = [](char const *s) noexcept {
		block v;
		__builtin_memcpy(&v, s, sizeof(v));
		return static_cast<::std::uint32_t>(__builtin_ia32_pmovmskb256(reinterpret_cast<block>(v == block{})));
	};
	return mask(p) | (static_cast<::std::uint64_t>(mask(p + 32)) << 32u);
#elif defined(__aarch64__) && defined(__ARM_NEON) && !defined(__AARCH64EB__) && (defined(__GNUC__) || defined(__clang__))
	auto const *s{reinterpret_cast<::std::uint8_t const *>(p)};
	uint8x16_t const w{
		1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u,
		1u, 2u, 4u, 8u, 16u, 32u, 64u, 128u};
	uint8x16_t const m0{vandq_u8(vceqzq_u8(vld1q_u8(s)), w)};
	uint8x16_t const m1{vandq_u8(vceqzq_u8(vld1q_u8(s + 16u)), w)};
	uint8x16_t const m2{vandq_u8(vceqzq_u8(vld1q_u8(s + 32u)), w)};
	uint8x16_t const m3{vandq_u8(vceqzq_u8(vld1q_u8(s + 48u)), w)};
	uint8x16_t const p01{vpaddq_u8(m0, m1)};
	uint8x16_t const p23{vpaddq_u8(m2, m3)};
	uint8x16_t const q{vpaddq_u8(p01, p23)};
	uint8x16_t const r{vpaddq_u8(q, q)};
	return vgetq_lane_u64(vreinterpretq_u64_u8(r), 0);
#else
	auto const *s{reinterpret_cast<::std::uint8_t const *>(p)};
	::std::uint64_t bits{};
	for (unsigned i{}; i != 64u; i += 16u)
	{
		bits |= static_cast<::std::uint64_t>(::fast_ld::core::simd::swiss_match_group16(s + i, 0u)) << i;
	}
	return bits;
#endif
}

// The native allocator supplies zeroed storage for trivial records. Use
// atomic_ref only while workers share the table, so zero-filled pages need
// no serial pass to construct millions of atomic objects.
template <typename T>
[[nodiscard]] inline auto debug_zero_array(::std::size_t count) noexcept
{
	static_assert(::std::is_trivial_v<T>);
	using alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, T>;
	auto release = [count](T *p) noexcept { alloc::deallocate_n(p, count); };
	return ::std::unique_ptr<T[], decltype(release)>{alloc::allocate_zero(count), release};
}

struct debug_string_record
{
	::std::byte const *str;
	::std::uint32_t length;
	::std::uint32_t hash_or_offset;
};

// Keep the same eligibility limit on both paths. Otherwise a dense section
// could change layout depending on which worker fills the table first.
inline constexpr ::std::size_t debug_piece_budget(::std::uint64_t total) noexcept
{
	return static_cast<::std::size_t>((total * 2u + 1048576u) /
									  sizeof(debug_string_record));
}

// Deterministic sharded fallback for small pools (< 256 KiB) or pathological
// high-cardinality inputs that exceed the single-pass table's load budget.
[[nodiscard]] inline debug_string_pool merge_debug_strings_sharded(
	::fast_ld::core::fld_vec<elf_input_section *> const &inputs,
	::fast_ld::core::fld_vec<elf_object_file> const &objects,
	::fast_ld::core::linker_thread_pool &pool,
	::fast_ld::core::concurrent_bump_arena &arena,
	::std::uint64_t total, ::std::uint64_t simd_bytes,
	bool direct, bool vectorize, debug_string_verifier &verify)
{
	auto *maps{arena.allocate_uninit_array<debug_string_map>(inputs.size())};
	::std::atomic<bool> external{};
	pool.parallel_for_index(inputs.size(), [&](::std::size_t i, ::std::size_t) noexcept {
		auto const &sec{*inputs[i]};
		auto const &obj{objects[sec.file_id]};
		for (::std::size_t sym{obj.first_global_sym}; sym < obj.symbols.size(); ++sym)
		{
			if (obj.symbols[sym].st_shndx == sec.sec_idx)
			{
				external.store(true, ::std::memory_order_relaxed);
				return;
			}
		}
		::std::uint32_t count{}, n{};
		auto const len{static_cast<::std::uint32_t>(sec.sh_size)};
		if (vectorize)
		{
			for (; len - n >= 64u; n += 64u)
			{
				count += ::std::popcount(debug_zero_mask(reinterpret_cast<char const *>(sec.data + n)));
			}
		}
		for (; n < len; ++n)
		{
			count += sec.data[n] == ::std::byte{};
		}
		maps[i].count = count;
	});
	if (external.load(::std::memory_order_relaxed))
	{
		return {};
	}

	using record = debug_string_record;
	struct shard
	{
		::std::uint32_t begin{};
		::std::uint32_t end{};
		::std::uint32_t base{};
		::std::uint32_t bytes{};
		::std::uint32_t unique{};
		::std::uint32_t first_run{};
	};
	::std::size_t const shards{total < 65536u ? 1u : (total < 4194304u ? 16u : 128u)};
	::std::size_t const jobs{::std::min(inputs.size(), shards)};
	auto cursors{::std::make_unique<::std::uint32_t[]>(jobs * shards)};
	auto buckets{::std::make_unique<shard[]>(shards)};
	::std::size_t count{}, index_count{};
	for (::std::size_t i{}; i < inputs.size(); ++i)
	{
		count += maps[i].count;
		index_count += ((inputs[i]->sh_size - 1u) >> 7u) + 1u;
	}
	if (count > SIZE_MAX / sizeof(record) || count > debug_piece_budget(total))
	{
		return {};
	}
	auto ranges{::std::make_unique<::std::size_t[]>(jobs + 1u)};
	constexpr ::std::uint64_t record_cost{48u};
	::std::uint64_t const work{total + record_cost * count};
	::std::uint64_t done{};
	::std::size_t file{};
	for (::std::size_t j{1u}; j <= jobs; ++j)
	{
		while (file < inputs.size() && done < work * j / jobs)
		{
			done += inputs[file]->sh_size + record_cost * maps[file].count;
			++file;
		}
		ranges[j] = file;
	}
	auto *pieces{arena.allocate_uninit_array<debug_string_map::piece>(count + inputs.size())};
	auto *index{arena.allocate_uninit_array<::std::uint32_t>(index_count)};
	for (::std::size_t i{}; i < inputs.size(); ++i)
	{
		maps[i].pieces = pieces;
		maps[i].index = index;
		pieces += maps[i].count + 1u;
		index += ((inputs[i]->sh_size - 1u) >> 7u) + 1u;
	}

	pool.parallel_for_index(jobs, [&](::std::size_t j, ::std::size_t) noexcept {
		auto *row{cursors.get() + shards * j};
		for (auto k{ranges[j]}; k < ranges[j + 1u]; ++k)
		{
			auto &map{maps[k]};
			auto const *data{reinterpret_cast<char const *>(inputs[k]->data)};
			auto const size{static_cast<::std::uint32_t>(inputs[k]->sh_size)};
			::std::uint32_t pos{}, cursor{}, i{};
			auto emit = [&](::std::uint32_t end) noexcept {
				auto const len{end - pos};
				auto const h{static_cast<::std::uint32_t>(::fast_ld::core::symbol_hash64({data + pos, len}))};
				map.pieces[i++] = {pos, h};
				++row[(h >> 24u) & (shards - 1u)];
				pos = end + 1u;
			};
			if (vectorize)
			{
				for (; size - cursor >= 64u; cursor += 64u)
				{
					auto mask{debug_zero_mask(data + cursor)};
					while (mask)
					{
						emit(cursor + ::std::countr_zero(mask));
						mask &= mask - 1u;
					}
				}
			}
			while (i < map.count)
			{
				auto const *end{static_cast<char const *>(__builtin_memchr(data + cursor, 0, size - cursor))};
				emit(static_cast<::std::uint32_t>(end - data));
				cursor = pos;
			}
			map.pieces[map.count] = {size, 0u};
		}
	});
	::std::uint32_t next_record{};
	for (::std::size_t b{}; b < shards; ++b)
	{
		buckets[b].begin = next_record;
		for (::std::size_t j{}; j < jobs; ++j)
		{
			auto &cursor{cursors[j * shards + b]};
			auto const n{cursor};
			cursor = next_record;
			next_record += n;
		}
		buckets[b].end = next_record;
	}

	auto records{::std::make_unique_for_overwrite<record[]>(count)};
	pool.parallel_for_index(jobs, [&](::std::size_t j, ::std::size_t) noexcept {
		auto *row{cursors.get() + shards * j};
		for (auto k{ranges[j]}; k < ranges[j + 1u]; ++k)
		{
			auto &map{maps[k]};
			::std::uint32_t next{};
			for (::std::uint32_t i{}; i < map.count; ++i)
			{
				auto &p{map.pieces[i]};
				auto const h{p.output};
				p.output = row[(h >> 24u) & (shards - 1u)]++;
				auto const end{map.pieces[i + 1u].input};
				records[p.output] = {inputs[k]->data + p.input, end - p.input, h};
				while (next <= ((end - 1u) >> 7u))
				{
					map.index[next++] = i;
				}
			}
		}
	});

	pool.parallel_for_index(shards, [&](::std::size_t b, ::std::size_t) {
		auto &bucket{buckets[b]};
		::std::size_t const n{bucket.end - bucket.begin};
		auto const cap{::std::bit_ceil(n + n / 2u + 1u)};
		auto table{::std::make_unique<::std::uint32_t[]>(cap)};
		for (auto i{bucket.begin}; i < bucket.end; ++i)
		{
			auto &r{records[i]};
			::std::size_t slot{r.hash_or_offset & (cap - 1u)};
			while (auto const id{table[slot]})
			{
				auto const &other{records[id - 1u]};
				if (other.length == r.length && debug_memeq(other.str, r.str, r.length))
				{
					break;
				}
				slot = (slot + 1u) & (cap - 1u);
			}
			if (auto const id{table[slot]})
			{
				r.hash_or_offset = records[id - 1u].hash_or_offset;
				r.length = 0u;
			}
			else
			{
				table[slot] = i + 1u;
				r.hash_or_offset = bucket.bytes;
				bucket.bytes += r.length;
				++bucket.unique;
			}
		}
	});
	::std::size_t bytes{}, unique{};
	for (::std::size_t b{}; b < shards; ++b)
	{
		buckets[b].base = static_cast<::std::uint32_t>(bytes);
		buckets[b].first_run = static_cast<::std::uint32_t>(unique);
		bytes += buckets[b].bytes;
		unique += buckets[b].unique;
	}
	debug_string_runs runs{};
	::std::byte *out{};
	if (direct && bytes >= 1024u * 1024u && unique < bytes / sizeof(debug_string_runs::run))
	{
		runs.spans = {arena.allocate_uninit_array<debug_string_runs::run>(unique), unique};
	}
	else
	{
		out = arena.allocate_uninit_array<::std::byte>(bytes);
	}
	pool.parallel_for_index(shards, [&](::std::size_t b, ::std::size_t) noexcept {
		auto next{buckets[b].first_run};
		for (auto i{buckets[b].begin}; i < buckets[b].end; ++i)
		{
			auto &r{records[i]};
			r.hash_or_offset += buckets[b].base;
			if (r.length != 0u)
			{
				if (out)
				{
					verify.copy(out + r.hash_or_offset, r.str, r.length);
				}
				else
				{
					runs.spans[next++] = {r.str, r.hash_or_offset, r.hash_or_offset + r.length};
				}
			}
		}
	});
	pool.parallel_for_index(inputs.size(), [&](::std::size_t k, ::std::size_t) noexcept {
		auto &map{maps[k]};
		for (::std::uint32_t i{}; i < map.count; ++i)
		{
			auto &p{map.pieces[i]};
			p.output = records[p.output].hash_or_offset;
		}
	});
	return {out, bytes, runs, maps, vectorize ? simd_bytes : 0u};
}

// Scan each section in batches of 32 strings. Tags filter candidates, and
// exact comparison decides equality. Sorting each shard by the first input
// occurrence keeps the output independent of worker scheduling.
[[nodiscard]] inline debug_string_pool merge_debug_strings(
	::fast_ld::core::fld_vec<elf_input_section *> const &inputs,
	::fast_ld::core::fld_vec<elf_object_file> const &objects,
	::fast_ld::core::linker_thread_pool &pool,
	::fast_ld::core::concurrent_bump_arena &arena,
	bool direct, bool simd, debug_string_verifier &verify)
{
	constexpr auto required{SHF_MERGE_V | SHF_STRINGS_V};
	bool const vectorize{has_debug_string_simd && simd};
	::std::uint64_t total{}, simd_bytes{};
	::std::size_t index_count{};
	for (auto const *sec : inputs)
	{
		if (sec->sh_type != SHT_PROGBITS_V || (sec->sh_flags & (required | SHF_ALLOC_V)) != required ||
			sec->sh_entsize != 1u || sec->sh_addralign > 1u || !sec->relocs.empty() ||
			sec->sh_size == 0u || sec->data == nullptr || sec->sh_size >= UINT32_MAX - total ||
			sec->data[sec->sh_size - 1u] != ::std::byte{})
		{
			return {};
		}
		total += sec->sh_size;
		simd_bytes += sec->sh_size & ~63ULL;
		index_count += ((sec->sh_size - 1u) >> 7u) + 1u;
	}
	if (inputs.size() < 2u || total > SIZE_MAX / (2u * sizeof(debug_string_map::piece)))
	{
		return {};
	}
	if (total < 262144u)
	{
		return merge_debug_strings_sharded(inputs, objects, pool, arena, total, simd_bytes, direct, vectorize, verify);
	}

	::std::size_t const shards{total < 4194304u ? 16u : 128u};
	::std::size_t const div_est{total >= (256ULL << 20u) ? 144u : 96u};
	::std::size_t const cap{::std::min<::std::size_t>(
		::std::bit_ceil(::std::max<::std::size_t>(static_cast<::std::size_t>(total / div_est), 8192u)),
		1ULL << 27u)};
	::std::size_t const mask{cap - 1u};
	::std::uint32_t const max_unique{static_cast<::std::uint32_t>((cap * 3u) / 4u)};
	constexpr ::std::uint64_t uid_mask{(1ULL << 28u) - 1ULL};

	// Longest-Processing-Time-first (LPT) section claim order eliminates straggler
	// tail latency when a huge `.o` `.debug_str` appears near the end of `inputs`.
	auto sec_order{::std::make_unique_for_overwrite<::std::uint32_t[]>(inputs.size())};
	for (::std::size_t i{}; i < inputs.size(); ++i)
	{
		sec_order[i] = static_cast<::std::uint32_t>(i);
	}
	::std::sort(sec_order.get(), sec_order.get() + inputs.size(), [&](::std::uint32_t a, ::std::uint32_t b) noexcept {
		return inputs[a]->sh_size > inputs[b]->sh_size;
	});

	using atomic_word = ::std::atomic_ref<::std::uint64_t>;
	struct alignas(atomic_word::required_alignment) table_slot
	{
		::std::uint64_t value;
	};
	struct unique_entry
	{
		::std::byte const *str;
		alignas(atomic_word::required_alignment)::std::uint64_t first_key;
		::std::uint32_t length;
		::std::uint32_t hash32;
	};
	static_assert(sizeof(unique_entry) == 24u);

	// 8-byte atomic slots: [63:40] = 24-bit hash tag, [39:28] = 12-bit length tag, [27:0] = 1-based uid.
	auto table{debug_zero_array<table_slot>(cap)};
	auto unique_entries{debug_zero_array<unique_entry>(static_cast<::std::size_t>(max_unique) + 1u)};

	auto *maps{arena.allocate_uninit_array<debug_string_map>(inputs.size())};
	auto *all_index{arena.allocate_uninit_array<::std::uint32_t>(index_count)};
	{
		auto *idx_cur{all_index};
		for (::std::size_t i{}; i < inputs.size(); ++i)
		{
			maps[i].pieces = nullptr;
			maps[i].index = idx_cur;
			maps[i].count = 0u;
			idx_cur += ((inputs[i]->sh_size - 1u) >> 7u) + 1u;
		}
	}

	::std::atomic<bool> external{false};
	::std::atomic<::std::size_t> piece_count{};
	::std::size_t const max_pieces{debug_piece_budget(total)};
	::std::atomic<bool> too_dense{false};
	::std::atomic<bool> overflowed{false};
	::std::atomic<::std::size_t> next_sec{0u};
	::std::atomic<::std::uint32_t> next_uid{1u};

	::std::size_t const num_workers{::std::min<::std::size_t>(::std::max<::std::size_t>(pool.thread_count(), 1u), inputs.size())};

	pool.parallel_for_index(num_workers, [&](::std::size_t, ::std::size_t) noexcept {
		struct pending_str
		{
			::std::uint32_t pos;
			::std::uint32_t len;
			::std::uint64_t h64;
			::std::uint64_t meta;
			::std::size_t slot;
			::std::uint32_t cand_uid;
			::std::byte const *cand_ptr;
		};
		constexpr ::std::uint32_t batch_cap{32u};
		pending_str batch[batch_cap];
		::fast_ld::core::fld_vec<debug_string_map::piece> local_pieces{};
		local_pieces.reserve(16384u);

		::std::uint32_t local_uid_cur{0u};
		::std::uint32_t local_uid_end{0u};
		auto *const tbl{table.get()};
		auto *const ues{unique_entries.get()};

		for (;;)
		{
			if (external.load(::std::memory_order_relaxed) || overflowed.load(::std::memory_order_relaxed) ||
				too_dense.load(::std::memory_order_relaxed))
			{
				return;
			}
			::std::size_t const ord_i{next_sec.fetch_add(1u, ::std::memory_order_relaxed)};
			if (ord_i >= inputs.size())
			{
				return;
			}
			::std::size_t const k{sec_order[ord_i]};
			auto const &sec{*inputs[k]};
			auto const &obj{objects[sec.file_id]};
			for (::std::size_t sym{obj.first_global_sym}; sym < obj.symbols.size(); ++sym)
			{
				if (obj.symbols[sym].st_shndx == sec.sec_idx)
				{
					external.store(true, ::std::memory_order_relaxed);
					return;
				}
			}

			auto &map{maps[k]};
			auto const *raw_bytes{sec.data};
			auto const *data{reinterpret_cast<char const *>(raw_bytes)};
			auto const size{static_cast<::std::uint32_t>(sec.sh_size)};
			local_pieces.clear();
			::std::uint32_t idx_next{};
			::std::uint32_t bn{};

			// Charge full batches periodically, then charge the tail once.
			auto charge_pieces = [&](::std::size_t n) noexcept {
				if (n && piece_count.fetch_add(n, ::std::memory_order_relaxed) + n > max_pieces)
				{
					too_dense.store(true, ::std::memory_order_relaxed);
					return false;
				}
				return true;
			};
			constexpr ::std::size_t charge_size{4096u};
			auto flush_batch = [&]() noexcept -> bool {
				if ((local_pieces.size() + bn) % charge_size == 0u && !charge_pieces(charge_size)) [[unlikely]]
				{
					return false;
				}
				for (::std::uint32_t j{}; j != bn; ++j)
				{
					auto &it{batch[j]};
					::std::size_t s{it.slot};
					::std::uint32_t matched_uid{};
					// Probe up to 4 adjacent slots (usually same 64B cache line). If an empty slot
					// is reached, advance `it.slot` directly so Stage 4 skips redundant probes on insert!
					for (unsigned probe{}; probe != 4u; ++probe)
					{
						::std::uint64_t const sv{atomic_word{tbl[s].value}.load(::std::memory_order_acquire)};
						if (sv == 0ULL)
						{
							it.slot = s;
							break;
						}
						if ((sv & ~uid_mask) == it.meta)
						{
							matched_uid = static_cast<::std::uint32_t>(sv & uid_mask);
#if defined(__GNUC__) || defined(__clang__)
							__builtin_prefetch(ues + matched_uid, 0, 3);
#endif
							break;
						}
						s = (s + 1u) & mask;
					}
					it.cand_uid = matched_uid;
				}
				for (::std::uint32_t j{}; j != bn; ++j)
				{
					auto &it{batch[j]};
					if (it.cand_uid != 0u)
					{
						auto const &ue{ues[it.cand_uid]};
						if (ue.length == it.len)
						{
							it.cand_ptr = ue.str;
#if defined(__GNUC__) || defined(__clang__)
							__builtin_prefetch(ue.str, 0, 1);
							if (it.len > 64u)
							{
								__builtin_prefetch(ue.str + 64u, 0, 1);
							}
#endif
						}
						else
						{
							it.cand_uid = 0u;
						}
					}
				}
				for (::std::uint32_t j{}; j != bn; ++j)
				{
					auto const &it{batch[j]};
					::std::byte const *const sp{raw_bytes + it.pos};
					::std::uint64_t const my_key{(static_cast<::std::uint64_t>(k) << 32u) | it.pos};
					::std::uint32_t uid{};
					if (it.cand_uid != 0u && debug_memeq(it.cand_ptr, sp, it.len)) [[likely]]
					{
						uid = it.cand_uid;
						atomic_word fk{ues[uid].first_key};
						::std::uint64_t cur{fk.load(::std::memory_order_relaxed)};
						while (my_key < cur &&
							   !fk.compare_exchange_weak(cur, my_key, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
						{
						}
					}
					else
					{
						::std::size_t slot{it.slot};
						for (;;)
						{
							::std::uint64_t sv{atomic_word{tbl[slot].value}.load(::std::memory_order_acquire)};
							if (sv == 0ULL)
							{
								if (local_uid_cur == local_uid_end)
								{
									constexpr ::std::uint32_t uid_chunk{512u};
									::std::uint32_t const base{next_uid.fetch_add(uid_chunk, ::std::memory_order_relaxed)};
									if (base >= max_unique)
									{
										overflowed.store(true, ::std::memory_order_relaxed);
										return false;
									}
									local_uid_cur = base;
									local_uid_end = ::std::min<::std::uint32_t>(base + uid_chunk, max_unique);
								}
								auto &ue{ues[local_uid_cur]};
								ue.str = sp;
								ue.first_key = my_key;
								ue.length = it.len;
								ue.hash32 = static_cast<::std::uint32_t>(it.h64);
								::std::uint64_t const desired{it.meta | static_cast<::std::uint64_t>(local_uid_cur)};
								if (atomic_word{tbl[slot].value}.compare_exchange_strong(
										sv, desired, ::std::memory_order_release, ::std::memory_order_acquire))
								{
									uid = local_uid_cur++;
									break;
								}
								// Another worker published first. This private entry may
								// never be reused, so keep it out of the layout pass.
								ue.length = 0u;
							}
							if ((sv & ~uid_mask) == it.meta)
							{
								::std::uint32_t const existing_uid{static_cast<::std::uint32_t>(sv & uid_mask)};
								auto &ue{ues[existing_uid]};
								if (ue.length == it.len && debug_memeq(ue.str, sp, it.len))
								{
									uid = existing_uid;
									atomic_word fk{ue.first_key};
									::std::uint64_t cur{fk.load(::std::memory_order_relaxed)};
									while (my_key < cur &&
										   !fk.compare_exchange_weak(
											   cur, my_key, ::std::memory_order_relaxed, ::std::memory_order_relaxed))
									{
									}
									break;
								}
							}
							slot = (slot + 1u) & mask;
						}
					}
					::std::uint32_t const piece_idx{static_cast<::std::uint32_t>(local_pieces.size())};
					local_pieces.push_back({it.pos, uid});
					::std::uint32_t const last_blk{(it.pos + it.len - 1u) >> 7u};
					while (idx_next <= last_blk)
					{
						map.index[idx_next++] = piece_idx;
					}
				}
				bn = 0u;
				return true;
			};

			::std::uint32_t pos{}, cursor{};
			auto push_str = [&](::std::uint32_t end_nul) noexcept -> bool {
				::std::uint32_t const str_len{end_nul - pos};
				::std::uint32_t const full_len{str_len + 1u};
				::std::uint64_t const h64{::fast_ld::core::symbol_hash64({data + pos, str_len})};
				::std::size_t const slot{static_cast<::std::size_t>(h64) & mask};
				::std::uint64_t const meta{
					(h64 & 0xFFFFFF0000000000ULL) |
					(static_cast<::std::uint64_t>(full_len < 4095u ? full_len : 4095u) << 28u)};
#if defined(__GNUC__) || defined(__clang__)
				__builtin_prefetch(tbl + slot, 0, 3);
#endif
				batch[bn++] = {pos, full_len, h64, meta, slot, 0u, nullptr};
				pos = end_nul + 1u;
				if (bn == batch_cap)
				{
					return flush_batch();
				}
				return true;
			};

			bool ok{true};
			if (vectorize)
			{
				for (; size - cursor >= 64u && ok; cursor += 64u)
				{
					auto zmask{debug_zero_mask(data + cursor)};
					while (zmask)
					{
						if (!push_str(cursor + ::std::countr_zero(zmask)))
						{
							ok = false;
							break;
						}
						zmask &= zmask - 1u;
					}
				}
			}
			while (ok && pos < size)
			{
				auto const *endp{static_cast<char const *>(__builtin_memchr(data + cursor, 0, size - cursor))};
				if (!push_str(static_cast<::std::uint32_t>(endp - data)))
				{
					ok = false;
					break;
				}
				cursor = pos;
			}
			if (ok && bn != 0u)
			{
				ok = flush_batch();
			}
			if (!ok || !charge_pieces(local_pieces.size() % charge_size))
			{
				return;
			}
			::std::uint32_t const sec_count{static_cast<::std::uint32_t>(local_pieces.size())};
			local_pieces.push_back({size, 0u});
			auto *dst_pieces{arena.allocate_uninit_array<debug_string_map::piece>(sec_count + 1u)};
			__builtin_memcpy(dst_pieces, local_pieces.data(), (sec_count + 1u) * sizeof(debug_string_map::piece));
			map.pieces = dst_pieces;
			map.count = sec_count;
		}
	});

	if (external.load(::std::memory_order_relaxed) || too_dense.load(::std::memory_order_relaxed))
	{
		return {};
	}
	if (overflowed.load(::std::memory_order_relaxed))
	{
		table.reset();
		unique_entries.reset();
		return merge_debug_strings_sharded(inputs, objects, pool, arena, total, simd_bytes, direct, vectorize, verify);
	}
	// Release the hash table immediately before allocating post-pass arrays to lower Peak RSS.
	table.reset();

	// Deterministic canonical ordering: bucket unique entries by `(hash32 >> 24) & (shards - 1)`,
	// sort each shard by `first_key` (earliest `(input_idx, byte_offset)`), assign exact output offsets,
	// and remap `map.pieces[i].output` from an L3-resident `uid -> offset` table!
	::std::uint32_t const uid_limit{::std::min<::std::uint32_t>(next_uid.load(::std::memory_order_relaxed), max_unique)};
	if (uid_limit <= 1u)
	{
		return {};
	}

	struct shard_meta
	{
		::std::uint32_t begin{};
		::std::uint32_t end{};
		::std::uint32_t base{};
		::std::uint32_t bytes{};
		::std::uint32_t first_run{};
	};
	struct shard_item
	{
		::std::uint64_t first_key;
		::std::uint32_t uid;
		::std::uint32_t length;
	};

	::std::size_t const part_jobs{::std::min<::std::size_t>(::std::max<::std::size_t>(pool.thread_count(), 1u), 32u)};
	auto part_counts{::std::make_unique<::std::uint32_t[]>(part_jobs * shards)};
	auto buckets{::std::make_unique<shard_meta[]>(shards)};
	auto *const ues{unique_entries.get()};
	::std::uint32_t const span_u{uid_limit - 1u};

	pool.parallel_for_index(part_jobs, [&](::std::size_t j, ::std::size_t) noexcept {
		auto *row{part_counts.get() + j * shards};
		::std::uint32_t const beg{1u + static_cast<::std::uint32_t>((static_cast<::std::uint64_t>(span_u) * j) / part_jobs)};
		::std::uint32_t const end{1u + static_cast<::std::uint32_t>((static_cast<::std::uint64_t>(span_u) * (j + 1u)) / part_jobs)};
		for (::std::uint32_t u{beg}; u < end; ++u)
		{
			if (ues[u].length != 0u)
			{
				++row[(ues[u].hash32 >> 24u) & (shards - 1u)];
			}
		}
	});

	::std::uint32_t total_unique{};
	for (::std::size_t b{}; b < shards; ++b)
	{
		buckets[b].begin = total_unique;
		for (::std::size_t j{}; j < part_jobs; ++j)
		{
			auto &c{part_counts[j * shards + b]};
			auto const n{c};
			c = total_unique;
			total_unique += n;
		}
		buckets[b].end = total_unique;
	}

	auto items{::std::make_unique_for_overwrite<shard_item[]>(total_unique)};
	pool.parallel_for_index(part_jobs, [&](::std::size_t j, ::std::size_t) noexcept {
		auto *row{part_counts.get() + j * shards};
		::std::uint32_t const beg{1u + static_cast<::std::uint32_t>((static_cast<::std::uint64_t>(span_u) * j) / part_jobs)};
		::std::uint32_t const end{1u + static_cast<::std::uint32_t>((static_cast<::std::uint64_t>(span_u) * (j + 1u)) / part_jobs)};
		for (::std::uint32_t u{beg}; u < end; ++u)
		{
			auto const len{ues[u].length};
			if (len != 0u)
			{
				::std::size_t const sh{(ues[u].hash32 >> 24u) & (shards - 1u)};
				items[row[sh]++] = {ues[u].first_key, u, len};
			}
		}
	});

	pool.parallel_for_index(shards, [&](::std::size_t b, ::std::size_t) noexcept {
		auto &bk{buckets[b]};
		auto *it_beg{items.get() + bk.begin};
		auto *it_end{items.get() + bk.end};
		::std::sort(it_beg, it_end, [](shard_item const &a, shard_item const &c) noexcept {
			return a.first_key < c.first_key;
		});
		::std::uint32_t sum_bytes{};
		for (auto *p{it_beg}; p != it_end; ++p)
		{
			sum_bytes += p->length;
		}
		bk.bytes = sum_bytes;
	});

	::std::size_t bytes{};
	for (::std::size_t b{}; b < shards; ++b)
	{
		buckets[b].base = static_cast<::std::uint32_t>(bytes);
		buckets[b].first_run = buckets[b].begin;
		bytes += buckets[b].bytes;
	}

	// The sorted keys now identify the canonical sources without the table.
	unique_entries.reset();
	auto uid_to_offset{::std::make_unique_for_overwrite<::std::uint32_t[]>(uid_limit)};

	debug_string_runs runs{};
	::std::byte *out{};
	if (direct && bytes >= 1024u * 1024u && total_unique < bytes / sizeof(debug_string_runs::run))
	{
		runs.spans = {arena.allocate_uninit_array<debug_string_runs::run>(total_unique), total_unique};
	}
	else
	{
		out = arena.allocate_uninit_array<::std::byte>(bytes);
	}

	pool.parallel_for_index(shards, [&](::std::size_t b, ::std::size_t) noexcept {
		auto const &bk{buckets[b]};
		::std::uint32_t cur_off{bk.base};
		::std::uint32_t next_run{bk.first_run};
		auto *const u2o{uid_to_offset.get()};
		for (::std::uint32_t i{bk.begin}; i < bk.end; ++i)
		{
			auto const &it{items[i]};
			u2o[it.uid] = cur_off;
			// The winner of a concurrent insertion depends on scheduling.
			// Always materialize from the same occurrence used for ordering.
			auto const *src{inputs[it.first_key >> 32u]->data + static_cast<::std::uint32_t>(it.first_key)};
			if (out)
			{
				verify.copy(out + cur_off, src, it.length);
			}
			else
			{
				runs.spans[next_run++] = {src, cur_off, cur_off + it.length};
			}
			cur_off += it.length;
		}
	});

	pool.parallel_for_index(inputs.size(), [&](::std::size_t k, ::std::size_t) noexcept {
		auto &map{maps[k]};
		auto *const ps{map.pieces};
		::std::uint32_t const n{map.count};
		auto const *const u2o{uid_to_offset.get()};
		::std::uint32_t i{};
		for (; i + 48u < n; ++i)
		{
#if defined(__GNUC__) || defined(__clang__)
			__builtin_prefetch(u2o + ps[i + 48u].output, 0, 3);
#endif
			ps[i].output = u2o[ps[i].output];
		}
		for (; i < n; ++i)
		{
			ps[i].output = u2o[ps[i].output];
		}
	});

	return {out, bytes, runs, maps, vectorize ? simd_bytes : 0u};
}

} // namespace linker_impl
} // namespace fast_ld::elf
