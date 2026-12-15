#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

#include <fast_io.h>

#include "arena_pool.h"
#include "endian_simd.h"
#include "hash_buildid.h"

namespace fast_ld::core
{

namespace details
{

inline void cpu_relax_spin() noexcept
{
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
	__builtin_ia32_pause();
#elif defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
	_mm_pause();
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__)
	__asm__ __volatile__("yield" ::: "memory");
#else
	::std::atomic_signal_fence(::std::memory_order_seq_cst);
#endif
}

} // namespace details

/// @brief Cache-aligned lock-free 16-way SIMD SwissTable concurrent symbol table.
///        - 16 control bytes per group (`0x00` = empty, `0x01` = claiming, `0x80 | h2` = published).
///        - Wait-free SIMD read probes with inline 8-byte `prefix8` register rejection (zero pointer chase on mismatch).
///        - Linearizable zero-duplicate concurrent insertion across all worker threads without mutexes.
template <typename Payload>
class concurrent_symbol_table
{
public:
	struct slot_type
	{
		::std::uint64_t prefix8{};
		char const *name_ptr{};
		::std::uint32_t name_len{};
		::std::uint32_t order_hash{};
		Payload payload{};

		[[nodiscard]] inline ::std::string_view name() const noexcept
		{
			return {name_ptr, name_len};
		}
	};

private:
	using ctrl_atom = ::std::atomic<::std::uint8_t>;
	static_assert(sizeof(ctrl_atom) == 1u);

	using ctrl_alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, ctrl_atom>;
	using slot_alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, slot_type>;

	ctrl_atom *ctrl_{nullptr};
	slot_type *slots_{nullptr};
	::std::size_t capacity_{};
	::std::size_t group_mask_{};

	// A linker stores raw pointers to published slots. Never move them on growth.
	// Slots never become empty, so every future lookup takes the same spill path.
	::std::atomic<concurrent_symbol_table *> overflow_{};

	concurrent_symbol_table *grow() noexcept
	{
		auto *next{overflow_.load(::std::memory_order_acquire)};
		if (next == nullptr)
		{
			auto *candidate{new concurrent_symbol_table{capacity_}};
			if (overflow_.compare_exchange_strong(next, candidate, ::std::memory_order_acq_rel))
			{
				return candidate;
			}
			delete candidate;
		}
		return next;
	}

	[[nodiscard]] bool probe_limit(::std::size_t step) const noexcept
	{
		return step > group_mask_ || step >= 32u;
	}

	[[nodiscard]] static constexpr ::std::size_t round_up_pow2_min64(::std::size_t n) noexcept
	{
		::std::size_t cap{64u};
		while (cap < n)
		{
			cap <<= 1u;
		}
		return cap;
	}

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE ::std::uint8_t make_h2(::std::uint64_t hash) noexcept
	{
		::std::uint8_t const tag{static_cast<::std::uint8_t>(0x80u | static_cast<::std::uint8_t>(hash >> 57u))};
		return tag;
	}

	FAST_LD_ALWAYS_INLINE void load_group16_relaxed(::std::size_t base, ::std::uint8_t (&out)[16]) const noexcept
	{
#if defined(__SANITIZE_THREAD__)
#define FAST_LD_DETAIL_SYMTAB_TSAN 1
#elif defined(__has_feature)
#if __has_feature(thread_sanitizer)
#define FAST_LD_DETAIL_SYMTAB_TSAN 1
#endif
#endif
#if !defined(FAST_LD_DETAIL_SYMTAB_TSAN) && (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__) && defined(__ARM_NEON)
		using v16u8 [[gnu::vector_size(16)]] = ::std::uint8_t;
		v16u8 v;
		__asm__ volatile("ldr %q0, [%1]" : "=w"(v) : "r"(ctrl_ + base) : "memory");
		__builtin_memcpy(out, &v, 16u);
#elif !defined(FAST_LD_DETAIL_SYMTAB_TSAN) && (defined(__GNUC__) || defined(__clang__)) && defined(__SSE2__)
		using v16u8 [[gnu::vector_size(16)]] = ::std::uint8_t;
		v16u8 v;
		__asm__ volatile("movdqu (%1), %0" : "=x"(v) : "r"(ctrl_ + base) : "memory");
		__builtin_memcpy(out, &v, 16u);
#else
		// Read each published byte atomically in TSan / portable builds.
		for (::std::size_t i{}; i != 16u; ++i)
		{
			out[i] = ctrl_[base + i].load(::std::memory_order_relaxed);
		}
#endif
#undef FAST_LD_DETAIL_SYMTAB_TSAN
	}

#if (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__) && (!defined(__BYTE_ORDER__) || (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__))
	using group_mask_t = ::std::uint64_t;

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE group_mask_t match_byte_mask(::std::uint8_t const (&c16)[16], ::std::uint8_t needle) noexcept
	{
		return simd::swiss_nibble_match_group16(c16, needle);
	}

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE group_mask_t match_highbit_mask(::std::uint8_t const (&c16)[16]) noexcept
	{
		return simd::swiss_nibble_highbit16(c16);
	}

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE unsigned mask_first_lane(group_mask_t m) noexcept
	{
		return static_cast<unsigned>(__builtin_ctzll(m)) >> 2u;
	}

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE unsigned mask_popcount(group_mask_t m) noexcept
	{
		return static_cast<unsigned>(__builtin_popcountll(m));
	}
#else
	using group_mask_t = ::std::uint32_t;

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE group_mask_t match_byte_mask(::std::uint8_t const (&c16)[16], ::std::uint8_t needle) noexcept
	{
		return simd::swiss_match_group16(c16, needle);
	}

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE group_mask_t match_highbit_mask(::std::uint8_t const (&c16)[16]) noexcept
	{
		return simd::swiss_match_highbit16(c16);
	}

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE unsigned mask_first_lane(group_mask_t m) noexcept
	{
		return static_cast<unsigned>(__builtin_ctz(m));
	}

	[[nodiscard]] static FAST_LD_ALWAYS_INLINE unsigned mask_popcount(group_mask_t m) noexcept
	{
		return static_cast<unsigned>(__builtin_popcount(m));
	}
#endif

	[[nodiscard]] FAST_LD_ALWAYS_INLINE bool
	slot_matches(slot_type const &s, ::std::string_view sv, ::std::uint64_t pfx8) const noexcept
	{
		if (s.name_len != sv.size() || s.prefix8 != pfx8)
		{
			return false;
		}
		if (sv.size() <= 8u)
		{
			return true;
		}
		return simd::bytes_equal_fast(s.name_ptr + 8u, sv.data() + 8u, sv.size() - 8u);
	}

public:
	constexpr concurrent_symbol_table() noexcept = default;

	explicit concurrent_symbol_table(::std::size_t expected_symbols) noexcept
	{
		reset(expected_symbols);
	}

	concurrent_symbol_table(concurrent_symbol_table const &) = delete;
	concurrent_symbol_table &operator=(concurrent_symbol_table const &) = delete;

	~concurrent_symbol_table() noexcept
	{
		release_memory();
	}

	void release_memory() noexcept
	{
		delete overflow_.exchange(nullptr, ::std::memory_order_relaxed);
		if (slots_ != nullptr)
		{
			if constexpr (!::std::is_trivially_destructible_v<slot_type>)
			{
				if (ctrl_ != nullptr)
				{
					for (::std::size_t i{}; i != capacity_; ++i)
					{
						if ((ctrl_[i].load(::std::memory_order_relaxed) & 0x80u) != 0u)
						{
							slots_[i].~slot_type();
						}
					}
				}
			}
			slot_alloc::deallocate_n(slots_, capacity_);
			slots_ = nullptr;
		}
		if (ctrl_ != nullptr)
		{
			ctrl_alloc::deallocate_n(ctrl_, capacity_ + 16u);
			ctrl_ = nullptr;
		}
		capacity_ = 0u;
		group_mask_ = 0u;
	}

	void reset(::std::size_t expected_symbols) noexcept
	{
		release_memory();
		// Target <= 70% worst-case load factor (typically ~35-50% with duplicate undefs) so `slots_` fits in L3 cache!
		::std::size_t const wanted{
			expected_symbols < 32u ? 64u : (expected_symbols + (expected_symbols >> 2u) + (expected_symbols >> 3u) + 64u)};
		capacity_ = round_up_pow2_min64(wanted);
		group_mask_ = (capacity_ >> 4u) - 1u;

		ctrl_ = ctrl_alloc::allocate(capacity_ + 16u);
		slots_ = slot_alloc::allocate(capacity_);
		if (ctrl_ == nullptr || slots_ == nullptr) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		// Lazy slot construction: only zero the compact 1-byte/slot `ctrl_` array here; each `slots_[idx]`
		// is placement-constructed by the claiming worker thread in parallel on `0x00 -> 0x01` transition!
		__builtin_memset(static_cast<void *>(ctrl_), 0, capacity_ + 16u);
	}

	FAST_LD_ALWAYS_INLINE void prefetch_hash(::std::uint64_t hash) const noexcept
	{
#if defined(__GNUC__) || defined(__clang__)
		if (capacity_ != 0u) [[likely]]
		{
			::std::size_t const base{(static_cast<::std::size_t>(hash) & group_mask_) << 4u};
			__builtin_prefetch(static_cast<void const *>(ctrl_ + base), 0, 1);
		}
#else
		(void)hash;
#endif
	}

	[[nodiscard]] ::std::size_t capacity() const noexcept
	{
		return capacity_;
	}

	[[nodiscard]] ::std::size_t approximate_size() const noexcept
	{
		if (capacity_ == 0u)
		{
			return 0u;
		}
		::std::size_t const num_groups{capacity_ >> 4u};
		::std::size_t total{};
		for (::std::size_t g{}; g != num_groups; ++g)
		{
			alignas(16)::std::uint8_t c16[16];
			load_group16_relaxed(g << 4u, c16);
			total += static_cast<::std::size_t>(mask_popcount(match_highbit_mask(c16)));
		}
		if (auto *next{overflow_.load(::std::memory_order_acquire)})
		{
			total += next->approximate_size();
		}
		return total;
	}

	[[nodiscard]] slot_type *slot_at(::std::uint32_t idx) noexcept
	{
		return slots_ + idx;
	}

	[[nodiscard]] slot_type const *slot_at(::std::uint32_t idx) const noexcept
	{
		return slots_ + idx;
	}

	/// @brief Wait-free read-only lookup after symbol resolution completes.
	[[nodiscard]] FAST_LD_ALWAYS_INLINE slot_type *
	find_prehashed(::std::string_view sv, ::std::uint64_t hash, ::std::uint64_t pfx8) noexcept
	{
		if (capacity_ == 0u || sv.size() > 0xFFFFFFFFu) [[unlikely]]
		{
			return nullptr;
		}
		auto *table{this};
		::std::uint8_t const h2{make_h2(hash)};
		::std::size_t group{static_cast<::std::size_t>(hash) & table->group_mask_};
		::std::size_t step{1u};
		for (;;)
		{
			::std::size_t const base{group << 4u};
			alignas(16)::std::uint8_t c16[16];
			table->load_group16_relaxed(base, c16);

			group_mask_t match{match_byte_mask(c16, h2)};
			if (match != 0u)
			{
				::std::atomic_thread_fence(::std::memory_order_acquire);
			}
			while (match != 0u)
			{
				unsigned const bit{mask_first_lane(match)};
				slot_type &s{table->slots_[base + bit]};
				if (slot_matches(s, sv, pfx8))
				{
					return __builtin_addressof(s);
				}
				match &= (match - 1u);
			}

			if (match_byte_mask(c16, 0x00u) != 0u &&
				match_byte_mask(c16, 0x01u) == 0u)
			{
				return nullptr;
			}
			if (table->probe_limit(step)) [[unlikely]]
			{
				table = table->overflow_.load(::std::memory_order_acquire);
				if (table == nullptr)
				{
					return nullptr;
				}
				group = static_cast<::std::size_t>(hash) & table->group_mask_;
				step = 1u;
				continue;
			}
			group = (group + step) & table->group_mask_;
			++step;
		}
	}

	[[nodiscard]] FAST_LD_ALWAYS_INLINE slot_type *find(::std::string_view sv) noexcept
	{
		return find_prehashed(sv, symbol_hash64(sv), symbol_prefix8(sv));
	}

	template <typename InitFn>
	[[nodiscard]] FAST_LD_ALWAYS_INLINE slot_type *
	get_or_insert_prehashed(::std::string_view sv, ::std::uint64_t hash, InitFn &&init_fn) noexcept
	{
		return get_or_insert_prehashed(sv, hash, symbol_prefix8(sv), ::std::forward<InitFn>(init_fn));
	}

	/// @brief Lock-free get-or-insert. `sv` must remain valid (e.g., inside mapped `.strtab` or `concurrent_bump_arena`).
	///        `init_fn(slot_type &)` is invoked once before publishing if this call newly created the symbol.
	template <typename InitFn>
	[[nodiscard]] FAST_LD_ALWAYS_INLINE slot_type *
	get_or_insert_prehashed(::std::string_view sv, ::std::uint64_t hash, ::std::uint64_t pfx8, InitFn &&init_fn) noexcept
	{
		auto *table{this};
		::std::uint8_t const h2{make_h2(hash)};
		::std::size_t group{static_cast<::std::size_t>(hash) & table->group_mask_};
		::std::size_t step{1u};

		for (;;)
		{
			::std::size_t const base{group << 4u};
			for (;;)
			{
				alignas(16)::std::uint8_t c16[16];
				table->load_group16_relaxed(base, c16);

				group_mask_t match{match_byte_mask(c16, h2)};
				if (match != 0u)
				{
					// Pair with publisher's `ctrl_[idx].store(h2, memory_order_release)` ONLY when an `h2` tag matched!
					::std::atomic_thread_fence(::std::memory_order_acquire);
					do
					{
						unsigned const bit{mask_first_lane(match)};
						slot_type &s{table->slots_[base + bit]};
						if (slot_matches(s, sv, pfx8))
						{
							return __builtin_addressof(s);
						}
						match &= (match - 1u);
					} while (match != 0u);
				}

				// If any slot in this 16-slot group is mid-claim (0x01), wait ~5 cycles so duplicate inserts serialize cleanly:
				if (match_byte_mask(c16, 0x01u) != 0u)
				{
					details::cpu_relax_spin();
					continue;
				}

				group_mask_t const empty_mask{match_byte_mask(c16, 0x00u)};
				if (empty_mask == 0u)
				{
					break; // Group is 100% published; quadratic-probe next group
				}

				// Deterministic lowest empty index ensures all concurrent contenders target the exact same byte:
				unsigned const first_empty{mask_first_lane(empty_mask)};
				::std::size_t const idx{base + first_empty};
				::std::uint8_t expected{0x00u};
				if (!table->ctrl_[idx].compare_exchange_strong(
						expected, 0x01u, ::std::memory_order_acq_rel, ::std::memory_order_acquire))
				{
					details::cpu_relax_spin();
					continue;
				}

				slot_type *dst_ptr{table->slots_ + idx};
				::new (static_cast<void *>(dst_ptr)) slot_type{};
				slot_type &dst{*dst_ptr};
				dst.prefix8 = pfx8;
				dst.order_hash = static_cast<::std::uint32_t>(hash);
				dst.name_ptr = sv.data();
				dst.name_len = static_cast<::std::uint32_t>(sv.size());
				init_fn(dst);
				table->ctrl_[idx].store(h2, ::std::memory_order_release);
				return dst_ptr;
			}

			if (table->probe_limit(step)) [[unlikely]]
			{
				table = table->grow();
				group = static_cast<::std::size_t>(hash) & table->group_mask_;
				step = 1u;
				continue;
			}
			group = (group + step) & table->group_mask_;
			++step;
		}
	}

	template <typename InitFn>
	[[nodiscard]] FAST_LD_ALWAYS_INLINE slot_type *
	get_or_insert(::std::string_view sv, InitFn &&init_fn) noexcept
	{
		return get_or_insert_prehashed(sv, symbol_hash64(sv), symbol_prefix8(sv), static_cast<InitFn &&>(init_fn));
	}

	/// @brief Parallel iteration over all occupied symbol slots using 16-wide SIMD high-bit masks!
	template <typename Fn>
	void parallel_for_each_occupied(linker_thread_pool &pool, Fn &&fn)
	{
		if (capacity_ == 0u)
		{
			return;
		}
		::std::size_t const num_groups{capacity_ >> 4u};
		pool.parallel_for_chunks(
			num_groups,
			[&](::std::size_t gb, ::std::size_t ge, ::std::size_t worker_id) {
				for (::std::size_t g{gb}; g != ge; ++g)
				{
					::std::size_t const base{g << 4u};
					alignas(16)::std::uint8_t c16[16];
					load_group16_relaxed(base, c16);
					group_mask_t mask{match_highbit_mask(c16)};
					while (mask != 0u)
					{
						unsigned const bit{mask_first_lane(mask)};
						fn(slots_[base + bit], worker_id);
						mask &= (mask - 1u);
					}
				}
			},
			64u);
		if (auto *next{overflow_.load(::std::memory_order_acquire)})
		{
			next->parallel_for_each_occupied(pool, fn);
		}
	}

	template <typename Fn>
	void for_each_occupied(Fn &&fn)
	{
		if (capacity_ == 0u)
		{
			return;
		}
		::std::size_t const num_groups{capacity_ >> 4u};
		for (::std::size_t g{}; g != num_groups; ++g)
		{
			::std::size_t const base{g << 4u};
			alignas(16)::std::uint8_t c16[16];
			load_group16_relaxed(base, c16);
			group_mask_t mask{match_highbit_mask(c16)};
			while (mask != 0u)
			{
				unsigned const bit{mask_first_lane(mask)};
				fn(slots_[base + bit]);
				mask &= (mask - 1u);
			}
		}
		if (auto *next{overflow_.load(::std::memory_order_acquire)})
		{
			next->for_each_occupied(fn);
		}
	}

	template <typename Vec>
	void collect_occupied_parallel(linker_thread_pool &pool, Vec &out_vec)
	{
		out_vec.clear();
		if (capacity_ == 0u)
		{
			return;
		}
		::std::size_t const num_groups{capacity_ >> 4u};
		if (pool.thread_count() <= 1u || num_groups < 256u)
		{
			out_vec.reserve(approximate_size());
			for_each_occupied([&](slot_type &s) {
				out_vec.push_back(__builtin_addressof(s));
			});
			return;
		}
		constexpr ::std::size_t groups_per_shard{128u};
		::std::size_t const num_shards{(num_groups + groups_per_shard - 1u) / groups_per_shard};
		::fast_io::containers::vector<::std::uint32_t, ::fast_io::native_global_allocator> counts(num_shards, 0u);
		pool.parallel_for_index(num_shards, [&](::std::size_t sh, ::std::size_t) noexcept {
			::std::size_t const gb{sh * groups_per_shard};
			::std::size_t const ge{(gb + groups_per_shard < num_groups) ? (gb + groups_per_shard) : num_groups};
			::std::uint32_t c{};
			for (::std::size_t g{gb}; g != ge; ++g)
			{
				alignas(16)::std::uint8_t c16[16];
				load_group16_relaxed(g << 4u, c16);
				c += static_cast<::std::uint32_t>(mask_popcount(match_highbit_mask(c16)));
			}
			counts[sh] = c;
		});
		::fast_io::containers::vector<::std::uint32_t, ::fast_io::native_global_allocator> bases(num_shards, 0u);
		::std::uint32_t total{};
		for (::std::size_t sh{}; sh != num_shards; ++sh)
		{
			bases[sh] = total;
			total += counts[sh];
		}
		out_vec.resize(total);
		slot_type **const dst_raw{out_vec.data()};
		pool.parallel_for_index(num_shards, [&](::std::size_t sh, ::std::size_t) noexcept {
			if (counts[sh] == 0u)
			{
				return;
			}
			::std::size_t const gb{sh * groups_per_shard};
			::std::size_t const ge{(gb + groups_per_shard < num_groups) ? (gb + groups_per_shard) : num_groups};
			::std::uint32_t w{bases[sh]};
			for (::std::size_t g{gb}; g != ge; ++g)
			{
				::std::size_t const base{g << 4u};
				alignas(16)::std::uint8_t c16[16];
				load_group16_relaxed(base, c16);
				group_mask_t mask{match_highbit_mask(c16)};
				while (mask != 0u)
				{
					unsigned const bit{mask_first_lane(mask)};
					dst_raw[w++] = __builtin_addressof(slots_[base + bit]);
					mask &= (mask - 1u);
				}
			}
		});
		if (auto *next{overflow_.load(::std::memory_order_acquire)})
		{
			next->for_each_occupied([&](slot_type &s) { out_vec.push_back(__builtin_addressof(s)); });
		}
	}
};

} // namespace fast_ld::core
