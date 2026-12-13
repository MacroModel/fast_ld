#pragma once

#include <span>
#include "word_io.h"
#include "blake_round.h"
#include "blake_vector.h"

namespace fast_io::details
{

inline constexpr unsigned char blake2_schedule[10][16]{
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
	{14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
	{11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
	{7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
	{9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
	{2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
	{12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
	{13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
	{6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
	{10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0}};

template <typename Word>
inline constexpr auto &blake2_iv = []() constexpr -> auto & {
	if constexpr (sizeof(Word) == 8) { return blake_iv64; }
	else { return blake_iv32; }
}();

/** @brief Expands the fixed BLAKE2 schedule without a data-dependent word lookup. */
template <typename Word, ::std::size_t... R>
inline constexpr void blake2_rounds(Word (&v)[16], Word const (&words)[16], ::std::index_sequence<R...>) noexcept
{
	if constexpr (sizeof(Word) == 8)
	{
		(blake_round<32, 24, 16, 63>(v, words, blake2_schedule[R % 10]), ...);
	}
	else
	{
		(blake_round<16, 12, 8, 7>(v, words, blake2_schedule[R]), ...);
	}
}

#ifdef FAST_IO_BLAKE_VECTOR
/** @brief Uses the fixed schedule with four parallel lanes and register-only lane permutations. */
template <typename Word, typename V, ::std::size_t... R>
inline void blake2_vector_rounds(V &a, V &b, V &c, V &d, Word const (&words)[16],
	::std::index_sequence<R...>) noexcept
{
	if constexpr (sizeof(Word) == 8)
	{
		(blake_vector_row_round<64, 32, 24, 16, 63>(a, b, c, d, words, blake2_schedule[R % 10]), ...);
	}
	else
	{
		(blake_vector_row_round<32, 16, 12, 8, 7>(a, b, c, d, words, blake2_schedule[R]), ...);
	}
}

/** @brief Compresses a BLAKE2 block using a row of independent G calls per vector. */
/**
 * @brief Compresses one BLAKE2 block with the fixed vector round schedule.
 * @details Keep the scheduled permutations visible inside the speed-optimized
 * AVX2 kernel even when other algorithms in the translation unit change the
 * compiler's inlining budget. Size optimization retains its usual heuristics.
 */
template <typename V, typename Word, bool Keyed>
#if defined(__AVX2__) && defined(__OPTIMIZE__) && !defined(__OPTIMIZE_SIZE__)
[[gnu::flatten]]
#endif
inline void blake2_compress_vector(Word *h, ::std::byte const *block, Word low, Word high, bool final, bool last_node) noexcept
{
	auto const &iv{blake2_iv<Word>};
	V a{h[0], h[1], h[2], h[3]}, b{h[4], h[5], h[6], h[7]};
	V c{iv[0], iv[1], iv[2], iv[3]};
	V d{iv[4] ^ low, iv[5] ^ high, iv[6] ^ (Word{} - static_cast<Word>(final)), iv[7] ^ (Word{} - static_cast<Word>(last_node))};
	Word words[16];
	for (::std::size_t i{}; i != 16; ++i) { words[i] = crypto_load_le<Word>(block + sizeof(Word) * i); }
	blake2_vector_rounds(a, b, c, d, words, ::std::make_index_sequence<sizeof(Word) == 8 ? 12 : 10>{});
	for (unsigned i{}; i != 4; ++i)
	{
		h[i] ^= a[i] ^ c[i];
		h[i + 4] ^= b[i] ^ d[i];
	}
	if constexpr (Keyed)
	{
		::fast_io::secure_clear_array(words);
		::fast_io::secure_clear(&a, sizeof(V));
		::fast_io::secure_clear(&b, sizeof(V));
		::fast_io::secure_clear(&c, sizeof(V));
		::fast_io::secure_clear(&d, sizeof(V));
	}
}
/**
 * @brief Executes the 64-bit schedule across pairs of 128-bit rows.
 * @details Two half-rows can issue their additions independently. A diagonal
 * rotation exchanges the halves of c and uses two-lane extracts for b and d.
 */
template <::std::size_t Round, typename V>
inline void blake2b_pair_round(V (&v)[8], ::std::uint64_t const (&m)[16]) noexcept
{
	constexpr auto const &s{blake2_schedule[Round % 10]};
	for (unsigned i{}; i != 2; ++i)
	{
		auto const j{4u * i};
		blake_vector_mix<64, 32, 24, 16, 63>(v[i], v[i + 2], v[i + 4], v[i + 6],
			V{m[s[j]], m[s[j + 2]]}, V{m[s[j + 1]], m[s[j + 3]]});
	}
	auto const b0{v[2]}, d0{v[6]};
	v[2] = __builtin_shufflevector(b0, v[3], 1, 2);
	v[3] = __builtin_shufflevector(v[3], b0, 1, 2);
	::std::swap(v[4], v[5]);
	v[6] = __builtin_shufflevector(v[7], d0, 1, 2);
	v[7] = __builtin_shufflevector(d0, v[7], 1, 2);
	for (unsigned i{}; i != 2; ++i)
	{
		auto const j{8u + 4u * i};
		blake_vector_mix<64, 32, 24, 16, 63>(v[i], v[i + 2], v[i + 4], v[i + 6],
			V{m[s[j]], m[s[j + 2]]}, V{m[s[j + 1]], m[s[j + 3]]});
	}
	auto const b1{v[2]}, d1{v[6]};
	v[2] = __builtin_shufflevector(v[3], b1, 1, 2);
	v[3] = __builtin_shufflevector(b1, v[3], 1, 2);
	::std::swap(v[4], v[5]);
	v[6] = __builtin_shufflevector(d1, v[7], 1, 2);
	v[7] = __builtin_shufflevector(v[7], d1, 1, 2);
}

/** @brief Compresses one BLAKE2b block on a target with 128-bit vector registers. */
template <bool Keyed, ::std::size_t... R>
inline void blake2b_compress_pairs(::std::uint64_t *h, ::std::byte const *block,
	::std::uint64_t low, ::std::uint64_t high, bool final, bool last, ::std::index_sequence<R...>) noexcept
{
	using word = ::std::uint64_t;
	using V [[gnu::vector_size(16)]] = word;
	auto const &iv{blake_iv64};
	V v[8]{V{h[0], h[1]}, V{h[2], h[3]}, V{h[4], h[5]}, V{h[6], h[7]},
		V{iv[0], iv[1]}, V{iv[2], iv[3]}, V{iv[4] ^ low, iv[5] ^ high},
		V{iv[6] ^ (word{} - static_cast<word>(final)), iv[7] ^ (word{} - static_cast<word>(last))}};
	word m[16];
	for (unsigned i{}; i != 16; ++i) { m[i] = crypto_load_le<word>(block + 8u * i); }
	(blake2b_pair_round<R>(v, m), ...);
	for (unsigned i{}; i != 8; ++i) { h[i] ^= v[i / 2u][i % 2u] ^ v[i / 2u + 4u][i % 2u]; }
	if constexpr (Keyed)
	{
		::fast_io::secure_clear_array(m);
		::fast_io::secure_clear(v, sizeof(v));
	}
}
#endif

/** @brief Evaluates RFC 7693's compression with the full byte count and final-block flag. */
template <typename Word, bool Keyed>
inline constexpr void blake2_compress(Word *h, ::std::byte const *block, Word low, Word high, bool final, bool last_node) noexcept
{
#ifdef FAST_IO_BLAKE_VECTOR
	if (!::std::is_constant_evaluated())
	{
		if constexpr (sizeof(Word) == 4)
		{
			blake2_compress_vector<blake_u32x4, Word, Keyed>(h, block, low, high, final, last_node);
			return;
		}
		else
		{
#if defined(FAST_IO_DETAIL_CRYPTO_VECTOR256) && defined(__AVX2__) && defined(__GNUC__) && !defined(__clang__)
			// GCC keeps the four-word round in registers, avoiding the extra XMM moves
			// of its pair implementation. Clang schedules the two half-rows better.
			blake2_compress_vector<blake_u64x4, Word, Keyed>(h, block, low, high, final, last_node);
#else
			blake2b_compress_pairs<Keyed>(h, block, low, high, final, last_node, ::std::make_index_sequence<12>{});
#endif
			return;
		}
	}
#endif
	Word v[16], words[16];
	for (::std::size_t i{}; i != 8; ++i)
	{
		v[i] = h[i];
		v[i + 8] = blake2_iv<Word>[i];
	}
	for (::std::size_t i{}; i != 16; ++i)
	{
		words[i] = crypto_load_le<Word>(block + sizeof(Word) * i);
	}
	v[12] ^= low;
	v[13] ^= high;
	v[14] ^= static_cast<Word>(Word{} - static_cast<Word>(final));
	v[15] ^= static_cast<Word>(Word{} - static_cast<Word>(last_node));
	blake2_rounds(v, words, ::std::make_index_sequence<sizeof(Word) == 8 ? 12 : 10>{});
	for (::std::size_t i{}; i != 8; ++i)
	{
		h[i] ^= v[i] ^ v[i + 8];
	}
	if constexpr (Keyed)
	{
		::fast_io::secure_clear_array(words);
		::fast_io::secure_clear_array(v);
	}
}

template <typename Word, ::std::size_t Digest, ::std::size_t Key>
class basic_blake2_parallel_context;

struct blake2_tree_node_t {};

/**
 * @brief Sequential BLAKE2 hash or keyed MAC with a digest length encoded in the parameter block.
 * @details The keyed form owns its working state and erases its block and chaining state at reset
 * and destruction. Compression has no secret-dependent addressing. A short digest reduces the
 * security bound. Use a digest of at least 16 bytes for authentication and compare tags in constant time.
 */
template <typename Word, ::std::size_t Digest, ::std::size_t Key>
	requires (Digest != 0 && Digest <= sizeof(Word) * 8 && Key <= sizeof(Word) * 8)
class basic_blake2_context
{
	template <typename W, ::std::size_t D, ::std::size_t K>
	friend class basic_blake2_parallel_context;

	static inline constexpr ::std::size_t block_size{16 * sizeof(Word)};
	Word state[8], count_low{}, count_high{};
	::std::byte buffer[block_size];
	::std::size_t used{};
	bool finalized{};

	/** @brief Restores the RFC 7693 sequential parameter block, including the configured key length. */
	inline constexpr void initialize() noexcept
	{
		for (::std::size_t i{}; i != 8; ++i) { state[i] = blake2_iv<Word>[i]; }
		state[0] ^= static_cast<Word>(0x01010000u | (Key << 8u) | Digest);
		count_low = count_high = 0;
		used = 0;
		finalized = false;
	}

	/** @brief Counts only actual message or key bytes, excluding zero padding in the final block. */
	inline constexpr void compress(::std::byte const *message, ::std::size_t bytes, bool final, bool last_node = false) noexcept
	{
		auto const previous{count_low};
		count_low += static_cast<Word>(bytes);
		if (count_low < previous && ++count_high == 0) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		blake2_compress<Word, Key != 0>(state, message, count_low, count_high, final, last_node);
	}

	/** @brief Sets the fixed BLAKE2bp/sp depth, domain and leaf index. */
	template <::std::size_t RootDigest>
	inline constexpr void initialize_tree(::std::span<::std::byte const> key, unsigned index, bool root) noexcept
	{
		if constexpr (Key != 0)
		{
			::fast_io::secure_clear_array(state);
			::fast_io::secure_clear_array(buffer);
		}
		initialize();
		constexpr auto lanes{32u / sizeof(Word)};
		constexpr auto inner{sizeof(Word) * 8u};
		state[0] = blake2_iv<Word>[0] ^ static_cast<Word>(0x02000000u | (lanes << 16u) | (Key << 8u) | RootDigest);
		if constexpr (sizeof(Word) == 8)
		{
			state[1] ^= static_cast<Word>(index);
			state[2] ^= static_cast<Word>((inner << 8u) | root);
		}
		else
		{
			state[2] ^= static_cast<Word>(index);
			state[3] ^= static_cast<Word>((inner << 24u) | (static_cast<unsigned>(root) << 16u));
		}
		if constexpr (Key != 0)
		{
			if (!root)
			{
				// The key block is absorbed at the leaves. The root encodes only its length.
				crypto_copy_bytes(buffer, key.data(), Key);
				used = block_size;
			}
		}
	}

	/** @brief Creates storage for a tree node that is initialized before accepting any bytes. */
	explicit constexpr basic_blake2_context(blake2_tree_node_t) noexcept {}

	/** @brief Applies both the final-block flag and the last-node flag at the tree boundary. */
	inline constexpr void finalize(bool last_node) noexcept
	{
		if (finalized) { return; }
		::fast_io::none_secure_clear(buffer + used, block_size - used);
		compress(buffer, used, true, last_node);
		finalized = true;
	}

public:
	static inline constexpr ::std::size_t digest_size{Digest};

	/** @brief Initializes an unkeyed BLAKE2 hash. */
	explicit constexpr basic_blake2_context() noexcept requires (Key == 0) { initialize(); }

	/** @brief Initializes keyed BLAKE2 from exactly the declared number of secret bytes. */
	explicit constexpr basic_blake2_context(::std::span<::std::byte const, Key> key) noexcept requires (Key != 0)
	{
		reset(key);
	}

	basic_blake2_context(basic_blake2_context const &) noexcept requires (Key == 0) = default;
	basic_blake2_context &operator=(basic_blake2_context const &) noexcept requires (Key == 0) = default;
	~basic_blake2_context() requires (Key == 0) = default;

	/** @brief Erases locally retained key-dependent state and the pending message block. */
	constexpr ~basic_blake2_context() requires (Key != 0)
	{
		::fast_io::secure_clear_array(state);
		::fast_io::secure_clear_array(buffer);
	}

	/** @brief Resets an unkeyed hash to its initial state. */
	inline constexpr void reset() noexcept requires (Key == 0) { initialize(); }

	/** @brief Replaces the secret and schedules its padded key block before the message. */
	inline constexpr void reset(::std::span<::std::byte const, Key> key) noexcept requires (Key != 0)
	{
		::fast_io::secure_clear_array(state);
		::fast_io::secure_clear_array(buffer);
		initialize();
		crypto_copy_bytes(buffer, key.data(), Key);
		used = block_size;
	}

	/** @brief Consumes a byte range while retaining the last block for the final flag. */
	inline constexpr void update(::std::byte const *first, ::std::byte const *last) noexcept
	{
		if (first == last) { return; }
		if (finalized) [[unlikely]] { ::fast_io::fast_terminate(); }
		auto size{static_cast<::std::size_t>(last - first)};
		if (used != 0)
		{
			auto const room{block_size - used};
			if (size <= room)
			{
				crypto_copy_bytes(buffer + used, first, size);
				used += size;
				return;
			}
			crypto_copy_bytes(buffer + used, first, room);
			compress(buffer, block_size, false);
			first += room;
			size -= room;
		}
		while (size > block_size)
		{
			compress(first, block_size, false);
			first += block_size;
			size -= block_size;
		}
		crypto_copy_bytes(buffer, first, size);
		used = size;
	}

	/** @brief Applies the final-block flag once, including for an empty message or an exact-length final block. */
	inline constexpr void do_final() noexcept
	{
		finalize(false);
	}

	/** @brief Copies the finalized digest to a caller-owned range of exactly digest_size bytes. */
	inline constexpr void digest_to_byte_ptr(::std::byte *out) const noexcept
	{
		if (!finalized) [[unlikely]] { ::fast_io::fast_terminate(); }
		crypto_extract_le(state, 0, out, Digest);
	}
};

/** @brief Identifies the memory-only update used by hash-as-output-stream dispatch. */
template <typename Word, ::std::size_t Digest, ::std::size_t Key>
inline constexpr ::std::true_type hash_update_immediate_define(io_type_t<basic_blake2_context<Word, Digest, Key>>) noexcept
{ return {}; }

/**
 * @brief Computes the fixed BLAKE2bp or BLAKE2sp tree over interleaved message blocks.
 * @details Input blocks advance through the leaves in cycle order. The last leaf
 * and the root use the last-node flag. A keyed tree absorbs the padded key once
 * per leaf, and the root's parameter block includes the secret's length.
 */
template <typename Word, ::std::size_t Digest, ::std::size_t Key>
class basic_blake2_parallel_context
{
	static inline constexpr ::std::size_t leaves_count{32u / sizeof(Word)};
	static inline constexpr ::std::size_t inner_size{sizeof(Word) * 8u};
	static inline constexpr ::std::size_t block_size{sizeof(Word) * 16u};
	using leaf = basic_blake2_context<Word, inner_size, Key>;
	using root_type = basic_blake2_context<Word, Digest, Key>;
	leaf leaves[leaves_count];
	::std::byte result[Digest];
	::std::size_t offset{}, lane{};
	bool finalized{};

	/** @brief Constructs the leaf array in place, including noncopyable keyed nodes. */
	template <::std::size_t... I>
	explicit constexpr basic_blake2_parallel_context(::std::span<::std::byte const, Key> key, ::std::index_sequence<I...>) noexcept
		: leaves{(static_cast<void>(I), leaf{blake2_tree_node_t{}})...}
	{
		initialize(key);
	}

	/** @brief Clears the old tree and starts every leaf with its own node offset. */
	inline constexpr void initialize(::std::span<::std::byte const, Key> key) noexcept
	{
		if constexpr (Key != 0) { ::fast_io::secure_clear_array(result); }
		for (unsigned i{}; i != leaves_count; ++i) { leaves[i].template initialize_tree<Digest>(key, i, false); }
		offset = lane = 0;
		finalized = false;
	}

#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR256
	using lanes = ::std::conditional_t<sizeof(Word) == 8, blake_u64x4, blake_u32x8>;
	static inline constexpr ::std::size_t stripe_size{leaves_count * block_size};

	/** @brief Runs one BLAKE2 round schedule on all leaves in parallel. */
	template <::std::size_t... R>
	static inline void stripe_rounds(lanes (&v)[16], lanes const (&m)[16], ::std::index_sequence<R...>) noexcept
	{
		if constexpr (sizeof(Word) == 8)
		{
			(blake_independent_round<64, 32, 24, 16, 63>(v, m, blake2_schedule[R % 10u]), ...);
		}
		else
		{
			(blake_independent_round<32, 16, 12, 8, 7>(v, m, blake2_schedule[R]), ...);
		}
	}

	/** @brief Absorbs a known nonfinal stripe and advances the shared leaf byte count. */
	template <bool Buffered>
	inline void compress_stripe(lanes (&h)[8], Word &low, Word &high, ::std::byte const *input) noexcept
	{
		auto const previous{low};
		low += static_cast<Word>(block_size);
		if (low < previous && ++high == 0) [[unlikely]] { ::fast_io::fast_terminate(); }
		lanes m[16], v[16];
		for (unsigned j{}; j != 16; ++j)
		{
			m[j] = [&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept {
				if constexpr (Buffered)
				{
					return lanes{crypto_load_le<Word>(leaves[I].buffer + j * sizeof(Word))...};
				}
				else
				{
					return lanes{crypto_load_le<Word>(input + I * block_size + j * sizeof(Word))...};
				}
			}(::std::make_index_sequence<leaves_count>{});
		}
		for (unsigned j{}; j != 8; ++j)
		{
			v[j] = h[j];
			v[j + 8] = lanes{} + blake2_iv<Word>[j];
		}
		v[12] ^= lanes{} + low;
		v[13] ^= lanes{} + high;
		stripe_rounds(v, m, ::std::make_index_sequence<sizeof(Word) == 8 ? 12 : 10>{});
		for (unsigned j{}; j != 8; ++j) { h[j] ^= v[j] ^ v[j + 8]; }
		if constexpr (Key != 0)
		{
			::fast_io::secure_clear(m, sizeof(m));
			::fast_io::secure_clear(v, sizeof(v));
		}
	}

	/**
	 * @brief Compresses complete stripes while reserving one full block per leaf.
	 * @details At a stripe boundary all leaves have equal byte counts and
	 * the same pending-block length. A second full stripe establishes that
	 * every lane of the first is nonfinal. Remaining input is handled by
	 * the ordinary leaf buffers, preserving the rightmost-node flags.
	 */
	inline void absorb_stripes(::std::byte const *&first, ::std::size_t &size) noexcept
	{
		lanes h[8];
		for (unsigned j{}; j != 8; ++j)
		{
			h[j] = [this, j]<::std::size_t... I>(::std::index_sequence<I...>) noexcept {
				return lanes{leaves[I].state[j]...};
			}(::std::make_index_sequence<leaves_count>{});
		}
		auto low{leaves[0].count_low}, high{leaves[0].count_high};
		if (leaves[0].used != 0) { compress_stripe<true>(h, low, high, nullptr); }
		do
		{
			compress_stripe<false>(h, low, high, first);
			first += stripe_size;
			size -= stripe_size;
		}
		while (size >= 2u * stripe_size);
		for (unsigned i{}; i != leaves_count; ++i)
		{
			for (unsigned j{}; j != 8; ++j) { leaves[i].state[j] = h[j][i]; }
			leaves[i].count_low = low;
			leaves[i].count_high = high;
			leaves[i].used = 0;
		}
		if constexpr (Key != 0) { ::fast_io::secure_clear(h, sizeof(h)); }
	}
#endif

public:
	static inline constexpr ::std::size_t digest_size{Digest};

	/** @brief Starts an unkeyed fixed-degree tree. */
	explicit constexpr basic_blake2_parallel_context() noexcept requires (Key == 0)
		: basic_blake2_parallel_context({}, ::std::make_index_sequence<leaves_count>{}) {}

	/** @brief Starts the keyed tree with the declared number of bytes. */
	explicit constexpr basic_blake2_parallel_context(::std::span<::std::byte const, Key> key) noexcept requires (Key != 0)
		: basic_blake2_parallel_context(key, ::std::make_index_sequence<leaves_count>{}) {}

	~basic_blake2_parallel_context() requires (Key == 0) = default;

	/** @brief Erases the published digest and all retained keyed leaf state. */
	constexpr ~basic_blake2_parallel_context() requires (Key != 0) { ::fast_io::secure_clear_array(result); }

	/** @brief Restores the unkeyed initial tree. */
	inline constexpr void reset() noexcept requires (Key == 0) { initialize({}); }

	/** @brief Resets all nodes and changes the secret. */
	inline constexpr void reset(::std::span<::std::byte const, Key> key) noexcept requires (Key != 0) { initialize(key); }

	/** @brief Routes whole and partial blocks to their selected leaves without an extra stripe buffer. */
	inline constexpr void update(::std::byte const *first, ::std::byte const *last) noexcept
	{
		if (first == last) { return; }
		if (finalized) [[unlikely]] { ::fast_io::fast_terminate(); }
		auto size{static_cast<::std::size_t>(last - first)};
		while (size != 0)
		{
#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR256
			if (!::std::is_constant_evaluated() && lane == 0 && offset == 0 && size >= 2u * stripe_size)
			{
				absorb_stripes(first, size);
			}
#endif
			auto const room{block_size - offset};
			auto const consumed{size < room ? size : room};
			leaves[lane].update(first, first + consumed);
			first += consumed;
			size -= consumed;
			offset += consumed;
			if (offset == block_size)
			{
				offset = 0;
				lane = (lane + 1u) % leaves_count;
			}
		}
	}

	/** @brief Hashes the ordered leaf digests at the root to produce the final result. */
	inline constexpr void do_final() noexcept
	{
		if (finalized) { return; }
		root_type root{blake2_tree_node_t{}};
		root.template initialize_tree<Digest>({}, 0, true);
		::std::byte digest[inner_size];
		for (::std::size_t i{}; i != leaves_count; ++i)
		{
			leaves[i].finalize(i + 1u == leaves_count);
			leaves[i].digest_to_byte_ptr(digest);
			root.update(digest, digest + inner_size);
		}
		if constexpr (Key != 0) { ::fast_io::secure_clear_array(digest); }
		root.finalize(true);
		root.digest_to_byte_ptr(result);
		finalized = true;
	}

	/** @brief Copies the finalized digest to an output of exactly digest_size bytes. */
	inline constexpr void digest_to_byte_ptr(::std::byte *out) const noexcept
	{
		if (!finalized) [[unlikely]] { ::fast_io::fast_terminate(); }
		crypto_copy_bytes(out, result, Digest);
	}
};

/** @brief Identifies a tree hash as a memory-only output device. */
template <typename Word, ::std::size_t Digest, ::std::size_t Key>
inline constexpr ::std::true_type hash_update_immediate_define(io_type_t<basic_blake2_parallel_context<Word, Digest, Key>>) noexcept
{ return {}; }

} // namespace fast_io::details

namespace fast_io
{

/** @brief Configures a sequential BLAKE2b hash with Digest output bytes. */
template <::std::size_t Digest>
using basic_blake2b_context = details::basic_blake2_context<::std::uint64_t, Digest, 0>;
/** @brief Configures a sequential BLAKE2s hash with Digest output bytes. */
template <::std::size_t Digest>
using basic_blake2s_context = details::basic_blake2_context<::std::uint32_t, Digest, 0>;
/** @brief Configures keyed BLAKE2b with a nonempty compile-time key length. */
template <::std::size_t Digest, ::std::size_t Key>
	requires (Key != 0)
using blake2b_mac_context = details::basic_blake2_context<::std::uint64_t, Digest, Key>;
/** @brief Configures keyed BLAKE2s with a nonempty compile-time key length. */
template <::std::size_t Digest, ::std::size_t Key>
	requires (Key != 0)
using blake2s_mac_context = details::basic_blake2_context<::std::uint32_t, Digest, Key>;

/** @brief Configures the four-leaf BLAKE2bp tree hash. */
template <::std::size_t Digest>
using basic_blake2bp_context = details::basic_blake2_parallel_context<::std::uint64_t, Digest, 0>;
/** @brief Configures the eight-leaf BLAKE2sp tree hash. */
template <::std::size_t Digest>
using basic_blake2sp_context = details::basic_blake2_parallel_context<::std::uint32_t, Digest, 0>;
/** @brief Configures four-leaf keyed BLAKE2bp. */
template <::std::size_t Digest, ::std::size_t Key>
	requires (Key != 0)
using blake2bp_mac_context = details::basic_blake2_parallel_context<::std::uint64_t, Digest, Key>;
/** @brief Configures eight-leaf keyed BLAKE2sp. */
template <::std::size_t Digest, ::std::size_t Key>
	requires (Key != 0)
using blake2sp_mac_context = details::basic_blake2_parallel_context<::std::uint32_t, Digest, Key>;

using blake2bp_context = basic_blake2bp_context<64>;
using blake2sp_context = basic_blake2sp_context<32>;

using blake2b_context = basic_blake2b_context<64>;
using blake2s_context = basic_blake2s_context<32>;

} // namespace fast_io
