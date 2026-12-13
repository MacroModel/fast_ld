#pragma once

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <memory>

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

	[[nodiscard]] ::std::uint64_t translate(::std::uint64_t offset) const noexcept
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

	void write(::std::byte *dst, ::std::size_t begin, ::std::size_t end) const noexcept
	{
		auto const *last{spans.end()};
		auto const *p{::std::lower_bound(spans.begin(), last, begin,
			[](run const &r, ::std::size_t off) noexcept { return r.end <= off; })};
		for (; p != last && p->begin < end; ++p)
		{
#if defined(__GNUC__) || defined(__clang__)
			if (last - p > 20)
			{
				__builtin_prefetch(p[20].source, 0, 1);
			}
#endif
			auto const lo{::std::max<::std::size_t>(p->begin, begin)};
			auto const hi{::std::min<::std::size_t>(p->end, end)};
			__builtin_memcpy(dst + (lo - begin), p->source + (lo - p->begin), hi - lo);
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
#if defined(__AVX2__) && (defined(__GNUC__) || defined(__clang__))
	using block [[gnu::vector_size(32)]] = char;
	auto mask = [](char const *s) noexcept {
		block v;
		__builtin_memcpy(&v, s, sizeof(v));
		return static_cast<::std::uint32_t>(__builtin_ia32_pmovmskb256(reinterpret_cast<block>(v == block{})));
	};
	return mask(p) | (static_cast<::std::uint64_t>(mask(p + 32)) << 32u);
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

// Group equal strings by hash. Producers own contiguous ranges of inputs,
// consumers own disjoint hash shards. Both traverse input order within a
// shard, so scheduling and thread count cannot change the output.
[[nodiscard]] inline debug_string_pool merge_debug_strings(
	::fast_ld::core::fld_vec<elf_input_section *> const &inputs,
	::fast_ld::core::fld_vec<elf_object_file> const &objects,
	::fast_ld::core::linker_thread_pool &pool,
	::fast_ld::core::concurrent_bump_arena &arena,
	bool direct, bool simd)
{
	// Advise only fully owned, aligned ranges. Smaller and unaligned
	// portions keep the platform default page policy.
	auto hint_large_pages = [](void *ptr, ::std::size_t size) noexcept {
#if defined(__linux__) && defined(MADV_HUGEPAGE)
		constexpr ::std::uintptr_t mask{(2u << 20u) - 1u};
		auto const raw{reinterpret_cast<::std::uintptr_t>(ptr)};
		auto const begin{(raw + mask) & ~mask};
		auto const end{(raw + size) & ~mask};
		if (end > begin)
		{
			(void)::madvise(reinterpret_cast<void *>(begin), end - begin, MADV_HUGEPAGE);
		}
#else
		(void)ptr;
		(void)size;
#endif
	};
	constexpr auto required{SHF_MERGE_V | SHF_STRINGS_V};
	bool const vectorize{has_debug_string_simd && simd};
	::std::uint64_t total{}, simd_bytes{};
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
	}
	if (inputs.size() < 2u || total > SIZE_MAX / (2u * sizeof(debug_string_map::piece)))
	{
		return {};
	}

	// Count the strings before partitioning so each worker can scatter
	// records directly into its own part of a contiguous array.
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

	struct record
	{
		::std::byte const *str;
		::std::uint32_t length;
		::std::uint32_t hash_or_offset;
	};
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
	// Keep sparse or unusually NUL-dense inputs on the streaming path
	// when the temporary array alone would exceed twice the input size.
	if (count > SIZE_MAX / sizeof(record) || count * sizeof(record) > total * 2u + 1048576u)
	{
		return {};
	}
	// The cost of a producer includes both bytes scanned and records emitted.
	// Split only between files and preserve the existing order in every shard.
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
	hint_large_pages(pieces, (count + inputs.size()) * sizeof(*pieces));
	hint_large_pages(index, index_count * sizeof(*index));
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
			// pos may precede cursor when the last string spans a block boundary.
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

	// Store the record index temporarily in piece.output. After merging
	// we replace that index with the final section-relative byte offset.
	auto records{::std::make_unique_for_overwrite<record[]>(count)};
	hint_large_pages(records.get(), count * sizeof(record));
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
#if defined(__GNUC__) || defined(__clang__)
			if (bucket.end - i > 16u)
			{
				auto const &upcoming{records[i + 16u]};
				__builtin_prefetch(upcoming.str, 0, 1);
				__builtin_prefetch(&table[upcoming.hash_or_offset & (cap - 1u)], 0, 1);
			}
#endif
			auto &r{records[i]};
			::std::size_t slot{r.hash_or_offset & (cap - 1u)};
			// A hash hit only selects candidates. Check the complete bytes,
			// including the terminator, before sharing an offset.
			while (auto const id{table[slot]})
			{
				auto const &other{records[id - 1u]};
				if (other.length == r.length && __builtin_memcmp(other.str, r.str, r.length) == 0)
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
	// Materializing a small pool, or one dominated by very short strings,
	// costs less than retaining one descriptor for each unique string.
	debug_string_runs runs{};
	::std::byte *out{};
	if (direct && bytes >= 1024u * 1024u && unique < bytes / sizeof(debug_string_runs::run))
	{
		// Each shard initializes its entire range. Let those workers touch
		// the pages first instead of zeroing the run table on the caller.
		runs.spans = {arena.allocate_uninit_array<debug_string_runs::run>(unique), unique};
		hint_large_pages(runs.spans.data(), unique * sizeof(debug_string_runs::run));
	}
	else
	{
		out = arena.allocate_uninit_array<::std::byte>(bytes);
		hint_large_pages(out, bytes);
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
					__builtin_memcpy(out + r.hash_or_offset, r.str, r.length);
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

} // namespace linker_impl
} // namespace fast_ld::elf
