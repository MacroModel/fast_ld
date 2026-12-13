#pragma once

#include <span>
#include "word_io.h"
#include "blake_round.h"
#include "blake_vector.h"
#include "../../fast_io_dsal/impl/misc/push_warnings.h"
#include "../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::details
{

enum class blake3_mode : ::std::uint32_t
{
	hash = 0,
	keyed = 16,
	derive_context = 32,
	derive_material = 64
};

inline constexpr ::std::uint32_t blake3_chunk_start{1}, blake3_chunk_end{2}, blake3_parent{4}, blake3_root{8};
inline constexpr ::std::size_t blake3_block_bytes{64}, blake3_chunk_bytes{1024};

inline constexpr auto blake3_schedule = [] {
	constexpr unsigned char permutation[]{2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8};
	::fast_io::freestanding::array<::fast_io::freestanding::array<unsigned char, 16>, 7> rounds{};
	for (unsigned char i{}; i != 16; ++i)
	{
		rounds[0][i] = i;
	}
	for (unsigned r{1}; r != 7; ++r)
	{
		for (unsigned i{}; i != 16; ++i)
		{
			rounds[r][i] = rounds[r - 1][permutation[i]];
		}
	}
	return rounds;
}();

struct blake3_cv
{
	::std::uint32_t lane[8];
};

inline constexpr blake3_cv blake3_default_key{
	{blake_iv32[0], blake_iv32[1], blake_iv32[2], blake_iv32[3], blake_iv32[4], blake_iv32[5], blake_iv32[6], blake_iv32[7]}};

/** @brief Applies all seven rounds in the fixed BLAKE3 message schedule. */
template <::std::size_t... R>
inline constexpr void blake3_rounds(::std::uint32_t (&v)[16], ::std::uint32_t const (&m)[16],
									::std::index_sequence<R...>) noexcept
{
	(blake_round<16, 12, 8, 7>(v, m, blake3_schedule[R]), ...);
}

#ifdef FAST_IO_BLAKE_VECTOR
#if defined(__SSSE3__)
#include "blake3_x86_rows.h"
#endif

/** @brief Maps a single BLAKE3 block to four lanes through its seven fixed rounds. */
template <bool Extended, bool Secret, ::std::size_t... R>
#if defined(__AVX2__) && defined(__GNUC__) && !defined(__clang__) && \
	defined(__OPTIMIZE__) && !defined(__OPTIMIZE_SIZE__)
[[gnu::flatten]]
#endif
inline void blake3_compress_rows(blake3_cv const &cv, ::std::uint32_t const (&m)[16],
								 ::std::uint64_t counter, ::std::uint32_t used, ::std::uint32_t flags, ::std::uint32_t *out,
								 ::std::index_sequence<R...>) noexcept
{
	using V = blake_u32x4;
	V a{cv.lane[0], cv.lane[1], cv.lane[2], cv.lane[3]}, b{cv.lane[4], cv.lane[5], cv.lane[6], cv.lane[7]};
	V c{blake_iv32[0], blake_iv32[1], blake_iv32[2], blake_iv32[3]};
	V d{static_cast<::std::uint32_t>(counter), static_cast<::std::uint32_t>(counter >> 32u), used, flags};
#if defined(__SSSE3__)
	if constexpr (!Secret)
	{
		V packs[4];
		for (unsigned i{}; i != 4u; ++i)
		{
			::fast_io::details::my_memcpy(::std::addressof(packs[i]), m + 4u * i, sizeof(V));
		}
		(blake3_packed_round<R>(a, b, c, d, packs), ...);
	}
	else
#endif
	{
		(blake_vector_row_round<32, 16, 12, 8, 7>(a, b, c, d, m, blake3_schedule[R]), ...);
	}
	if constexpr (Extended)
	{
		for (unsigned i{}; i != 4; ++i)
		{
			out[i + 8] = c[i] ^ cv.lane[i];
			out[i + 12] = d[i] ^ cv.lane[i + 4];
		}
	}
	for (unsigned i{}; i != 4; ++i)
	{
		out[i] = a[i] ^ c[i];
		out[i + 4] = b[i] ^ d[i];
	}
	if constexpr (Secret)
	{
		::fast_io::secure_clear(&a, sizeof(a));
		::fast_io::secure_clear(&b, sizeof(b));
		::fast_io::secure_clear(&c, sizeof(c));
		::fast_io::secure_clear(&d, sizeof(d));
	}
}
#endif

/** @brief Computes either a chaining value or all 64 bytes of BLAKE3 compressor output. */
template <bool Extended, bool Secret>
inline constexpr void blake3_compress(blake3_cv const &cv, ::std::uint32_t const (&m)[16],
									  ::std::uint64_t counter, ::std::uint32_t used, ::std::uint32_t flags, ::std::uint32_t *out) noexcept
{
#ifdef FAST_IO_BLAKE_VECTOR
	if (!::std::is_constant_evaluated())
	{
		blake3_compress_rows<Extended, Secret>(cv, m, counter, used, flags, out, ::std::make_index_sequence<7>{});
		return;
	}
#endif
	::std::uint32_t v[16]{
		cv.lane[0], cv.lane[1], cv.lane[2], cv.lane[3], cv.lane[4], cv.lane[5], cv.lane[6], cv.lane[7],
		blake_iv32[0], blake_iv32[1], blake_iv32[2], blake_iv32[3],
		static_cast<::std::uint32_t>(counter), static_cast<::std::uint32_t>(counter >> 32u), used, flags};
	blake3_rounds(v, m, ::std::make_index_sequence<7>{});
	if constexpr (Extended)
	{
		for (unsigned i{}; i != 8; ++i)
		{
			out[i + 8] = v[i + 8] ^ cv.lane[i];
		}
	}
	for (unsigned i{}; i != 8; ++i)
	{
		out[i] = v[i] ^ v[i + 8];
	}
	if constexpr (Secret)
	{
		::fast_io::secure_clear_array(v);
	}
}

/** @brief Loads the 16 words in a complete BLAKE3 message block. */
inline constexpr void blake3_load_block(::std::uint32_t (&m)[16], ::std::byte const *in) noexcept
{
	for (unsigned i{}; i != 16; ++i)
	{
		m[i] = crypto_load_le<::std::uint32_t>(in + 4u * i);
	}
}

/** @brief Retains the precompression data needed for the root domain and seekable XOF output. */
struct blake3_node
{
	blake3_cv cv;
	::std::uint32_t words[16];
	::std::uint64_t counter;
	::std::uint32_t used;
	::std::uint32_t flags;

	/** @brief Returns the chaining value for this node before attaching it to its parent. */
	template <bool Secret>
	inline constexpr blake3_cv chaining_value() const noexcept
	{
		blake3_cv out;
		blake3_compress<false, Secret>(cv, words, counter, used, flags, out.lane);
		return out;
	}

	/**
	 * @brief Emits a bounded subrange of one root-output block at the supplied index.
	 * @details The first eight output words are identical for both compression
	 * widths. The fixed-size digest uses those eight words. The seekable XOF
	 * retains the full output so it can read across the 32-byte boundary.
	 */
	template <bool Secret, bool Extended = true>
	inline constexpr void read(::std::uint64_t block, ::std::size_t offset,
							   ::std::byte *out, ::std::size_t size) const noexcept
	{
		::std::uint32_t words_out[Extended ? 16u : 8u];
		blake3_compress<Extended, Secret>(cv, words, block, used, flags | blake3_root, words_out);
		crypto_extract_le(words_out, offset, out, size);
		if constexpr (Secret)
		{
			::fast_io::secure_clear_array(words_out);
		}
	}
};

/** @brief Forms a parent whose block consists of the left and right chaining values in that order. */
inline constexpr blake3_node blake3_parent_node(blake3_cv const &key, blake3_cv const &left,
												blake3_cv const &right, ::std::uint32_t flags) noexcept
{
	blake3_node out{key, {}, 0, 64, flags | blake3_parent};
	for (unsigned i{}; i != 8; ++i)
	{
		out.words[i] = left.lane[i];
		out.words[i + 8] = right.lane[i];
	}
	return out;
}

} // namespace fast_io::details

#if defined(__AVX2__) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256) && defined(__OPTIMIZE__) && \
	!defined(__OPTIMIZE_SIZE__)
#define FAST_IO_DETAIL_BLAKE3_AVX2_PAIR
#endif

#include "blake3_chunks.h"
#include "blake3_arm.h"

namespace fast_io::details
{

/**
 * @brief Streams BLAKE3-256 and its seekable XOF in the selected BLAKE3 domain.
 * @details A chunk retains its last block until CHUNK_END is known. The stack holds one subtree
 * per set bit of the number of completed chunks with the largest subtree first. The root node
 * retains its compression input so ROOT is applied to the correct block. Keyed and derivation
 * state is noncopyable, and secret working storage is erased when its lifetime ends.
 */
template <blake3_mode Mode>
class basic_blake3_context
{
	static inline constexpr bool secret{Mode == blake3_mode::keyed || Mode == blake3_mode::derive_material};
	static inline constexpr auto mode_flags{static_cast<::std::uint32_t>(Mode)};
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_PAIR
	// Values above a complete chunk describe an aligned subtree stored in root.
	static inline constexpr ::std::size_t retained_four_chunks{17u}, retained_eight_chunks{18u};
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
	static inline constexpr ::std::size_t retained_sixty_four_chunks{21u};
#endif
#endif
	blake3_cv key{blake3_default_key};
	blake3_cv chunk{blake3_default_key};
	blake3_cv stack[54];
	blake3_node root;
	::std::byte buffer[blake3_block_bytes];
	::std::uint64_t completed{}, input_size{}, output_position{};
	::std::size_t used{}, depth{}, blocks{};
	bool finalized{};

	/** @brief Sets the chunk-start flag only on the first block of each 1,024-byte chunk. */
	inline constexpr ::std::uint32_t chunk_flags() const noexcept
	{
		return mode_flags | (blocks == 0 ? blake3_chunk_start : 0u);
	}

	/** @brief Compresses a nonfinal block directly from the byte range. */
	inline constexpr void append_block(::std::byte const *input) noexcept
	{
		::std::uint32_t m[16];
		blake3_load_block(m, input);
		blake3_compress<false, secret>(chunk, m, completed, 64, chunk_flags(), chunk.lane);
		if constexpr (secret)
		{
			::fast_io::secure_clear_array(m);
		}
		++blocks;
	}

	/** @brief Absorbs the final padded block of the current chunk with its actual length. */
	inline constexpr blake3_node chunk_node() noexcept
	{
		::fast_io::none_secure_clear(buffer + used, blake3_block_bytes - used);
		blake3_node node{chunk, {}, completed, static_cast<::std::uint32_t>(used), chunk_flags() | blake3_chunk_end};
		blake3_load_block(node.words, buffer);
		return node;
	}

	/**
	 * @brief Appends an aligned subtree of 2^Level complete chunks.
	 * @details The completed count is a binary decomposition of the stack.
	 * Inserting at bit Level has the same carries as publishing the aligned
	 * leaves individually. Every merged left subtree precedes the new right subtree.
	 */
	template <unsigned Level = 0>
	inline constexpr void push(blake3_cv &subtree) noexcept
	{
		completed += ::std::uint64_t{1} << Level;
		for (auto count{completed >> Level}; (count & 1u) == 0; count >>= 1)
		{
			auto parent{blake3_parent_node(key, stack[--depth], subtree, mode_flags)};
			subtree = parent.template chaining_value<secret>();
			if constexpr (secret)
			{
				::fast_io::secure_clear(&parent, sizeof(parent));
			}
		}
		stack[depth++] = subtree;
	}

#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
	/**
	 * @brief Absorbs complete 64-chunk subtrees at a 64-chunk boundary.
	 * @details Each published parent represents a carry of six levels.
	 * If the update ends at a subtree boundary, keep the uncompressed
	 * last parent so finalization can still apply ROOT there. A later
	 * nonempty update publishes it before processing more input.
	 */
	[[gnu::noinline]] inline void consume_subtrees(::std::byte const *&first, ::std::size_t &size) noexcept
		requires(!secret)
	{
		constexpr auto batch{64u * blake3_chunk_bytes};
		do
		{
			auto const node{blake3_avx2_subtree<6u>(first, key, completed, mode_flags, size)};
			first += batch;
			size -= batch;
			if (size == 0)
			{
				root = node;
				blocks = retained_sixty_four_chunks;
				return;
			}
			auto value{node.template chaining_value<false>()};
			push<6u>(value);
		} while (size >= batch);
	}
#endif

#ifdef FAST_IO_BLAKE_VECTOR
	/**
	 * @brief Publishes a batch or retains its rightmost node for finalization.
	 * @details At a four- or eight-chunk alignment the lower tree levels
	 * are empty, so a whole subtree may be reduced in place. If the update
	 * ends here, keep the parent input for ROOT and leave completed unchanged.
	 * A later update commits that same node in PARENT mode before consuming
	 * its new bytes. The ordinary batch path retains a single rightmost leaf.
	 */
	inline void accept_chunks(blake3_cv *values, ::std::size_t count,
							  ::std::byte const *&first, ::std::size_t &size) noexcept
	{
		auto const bytes{count * blake3_chunk_bytes};
		auto const retained{static_cast<::std::size_t>(bytes == size)};
		auto const published{count - retained};
		::std::size_t i{};
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_PAIR
		if constexpr (!secret)
		{
#ifndef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
			// Retain the inputs of the rightmost parent until the ROOT domain is known.
			if (count == 4u && retained && (completed & 3u) == 0)
			{
				blake3_cv parents[2];
				blake3_hash_parent_pair(values, key, mode_flags, parents);
				root = blake3_parent_node(key, parents[0], parents[1], mode_flags);
				blocks = retained_four_chunks;
				first += bytes;
				size = 0;
				return;
			}
#endif
			if (count == 8u && (completed & 7u) == 0)
			{
				auto const subtree{blake3_reduce_eight(values, key, mode_flags)};
				if (retained)
				{
					root = subtree;
					blocks = retained_eight_chunks;
				}
				else
				{
					auto value{subtree.template chaining_value<false>()};
					push<3>(value);
				}
				first += bytes;
				size -= bytes;
				return;
			}
			if ((completed & 1u) == 0)
			{
				for (; published - i >= 4u; i += 4u)
				{
					blake3_cv parents[2];
					blake3_hash_parent_pair(values + i, key, mode_flags, parents);
					push<1>(parents[0]);
					push<1>(parents[1]);
				}
			}
		}
#endif
		for (; i != published; ++i)
		{
			push(values[i]);
		}
		if (retained)
		{
			chunk = values[count - 1u];
			blocks = 16;
		}
		first += bytes;
		size -= bytes;
	}
#endif

#ifdef FAST_IO_CRYPTO_ARM_SVE
	/**
	 * @brief Commits complete unkeyed SVE groups while keeping narrow-buffer stack use fixed.
	 * @details Keyed and key derivation material use the fixed-width storage with explicit
	 * erasure. A short residual group uses the normal chunk or block processing path.
	 */
	[[gnu::noinline]] inline void accept_sve_chunks(::std::byte const *&first, ::std::size_t &size) noexcept
		requires(!secret)
	{
		auto const lanes{arm_crypto_lanes()};
		auto const batch{lanes * blake3_chunk_bytes};
		if (!arm_crypto_lanes_allowed(lanes) || lanes < blake3_sve_minimum_lanes || size < batch)
		{
			return;
		}
		blake3_cv values[FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS / 32u];
		do
		{
			blake3_hash_chunks_sve(first, key, completed, mode_flags, values, lanes);
			accept_chunks(values, lanes, first, size);
		} while (size >= batch);
	}
#endif

	/** @brief Commits a full chunk after observing that more input follows it. */
	inline constexpr void next_chunk() noexcept
	{
		auto node{chunk_node()};
		auto value{node.template chaining_value<secret>()};
		push(value);
		chunk = key;
		used = blocks = 0;
		if constexpr (secret)
		{
			::fast_io::secure_clear(&node, sizeof(node));
			::fast_io::secure_clear(&value, sizeof(value));
		}
	}

	/** @brief Loads exactly eight words from the supplied key. */
	inline constexpr void set_key(::std::byte const *data) noexcept
	{
		for (unsigned i{}; i != 8; ++i)
		{
			key.lane[i] = crypto_load_le<::std::uint32_t>(data + 4u * i);
		}
		chunk = key;
	}

public:
	static inline constexpr ::std::size_t digest_size{32};

	/** @brief Initializes BLAKE3 using the domain's unkeyed initial state. */
	explicit constexpr basic_blake3_context() noexcept
		requires(Mode == blake3_mode::hash || Mode == blake3_mode::derive_context)
	= default;

	/** @brief Initializes the keyed hash with exactly 32 secret key bytes. */
	explicit constexpr basic_blake3_context(::std::span<::std::byte const, 32> key_data) noexcept
		requires(Mode == blake3_mode::keyed)
	{
		set_key(key_data.data());
	}

	/**
	 * @brief Initializes BLAKE3 derive_key with a protocol-specific public context string.
	 * @details The first stage hashes the context in DERIVE_KEY_CONTEXT. The second stage absorbs
	 * secret input material under the derived subkey in DERIVE_KEY_MATERIAL.
	 */
	explicit constexpr basic_blake3_context(::std::span<::std::byte const> context) noexcept
		requires(Mode == blake3_mode::derive_material)
	{
		basic_blake3_context<blake3_mode::derive_context> derive;
		if (!context.empty())
		{
			derive.update(context.data(), context.data() + context.size());
		}
		derive.do_final();
		::std::byte key_data[32];
		derive.digest_to_byte_ptr(key_data);
		set_key(key_data);
		::fast_io::secure_clear_array(key_data);
	}

	basic_blake3_context(basic_blake3_context const &) noexcept
		requires(!secret)
	= default;
	basic_blake3_context &operator=(basic_blake3_context const &) noexcept
		requires(!secret)
	= default;
	~basic_blake3_context()
		requires(!secret)
	= default;

	/** @brief Erases the secret-derived state, including the root input and subtree stack. */
	~basic_blake3_context()
		requires(secret)
	{
		::fast_io::secure_clear(this, sizeof(*this));
	}

	/** @brief Reuses the selected key and domain with a fresh empty message. */
	inline constexpr void reset() noexcept
	{
		if constexpr (secret)
		{
			::fast_io::secure_clear(&root, sizeof(root));
			::fast_io::secure_clear(stack, sizeof(stack));
			::fast_io::secure_clear_array(buffer);
		}
		chunk = key;
		completed = input_size = output_position = 0;
		used = depth = blocks = 0;
		finalized = false;
	}

	/** @brief Absorbs a byte range while keeping the chunk and final-block boundaries independent of update boundaries. */
	inline constexpr void update(::std::byte const *first, ::std::byte const *last) noexcept
	{
		if (first == last)
		{
			return;
		}
		auto size{static_cast<::std::size_t>(last - first)};
		if (finalized || size > (::std::numeric_limits<::std::uint64_t>::max)() - input_size) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		// A fresh context can retain one whole block until its root flags are known.
		if (size <= blake3_block_bytes && input_size == 0u)
		{
			input_size = size;
			crypto_copy_bytes(buffer, first, size);
			used = size;
			return;
		}
		input_size += size;
#ifdef FAST_IO_BLAKE_VECTOR
		if (blocks == 16u)
		{
			push(chunk);
			chunk = key;
			blocks = 0;
		}
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_PAIR
		else if (!secret && blocks > 16u)
		{
			// Further input fixes the retained subtree's domain to PARENT.
			auto value{root.template chaining_value<secret>()};
			if (blocks == retained_four_chunks)
			{
				push<2>(value);
			}
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
			else if (blocks == retained_sixty_four_chunks)
			{
				push<6>(value);
			}
#endif
			else
			{
				push<3>(value);
			}
			chunk = key;
			blocks = 0;
		}
#endif
#endif
		while (size != 0)
		{
			if (used == blake3_block_bytes)
			{
				if (blocks == 15)
				{
					next_chunk();
				}
				else
				{
					append_block(buffer);
					used = 0;
				}
			}
#ifdef FAST_IO_BLAKE_VECTOR
			constexpr auto degree{blake3_parallel_chunks};
			if (!::std::is_constant_evaluated() && used == 0 && blocks == 0 && size >= 2 * blake3_chunk_bytes)
			{
#ifdef FAST_IO_CRYPTO_ARM_SVE
				if constexpr (!secret)
				{
					if (size >= blake3_sve_minimum_lanes * blake3_chunk_bytes)
					{
						accept_sve_chunks(first, size);
						if (size < 2u * blake3_chunk_bytes)
						{
							continue;
						}
					}
				}
#endif
				blake3_cv values[blake3_full_width];
				auto const available{size / blake3_chunk_bytes};
				auto count{available < degree ? available : degree};
#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR512
				if (available >= blake3_full_width)
				{
					count = blake3_full_width;
					blake3_hash_chunks<secret, blake3_full_width>(first, key, completed, mode_flags, values, count);
				}
				else
#endif
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_PAIR
					if constexpr (!secret)
				{
					if (count == 2u)
					{
						blake3_cv pair[2];
						blake3_hash_pair(first, first + blake3_chunk_bytes, key, completed, mode_flags, 16u, pair);
						values[0] = pair[0];
						values[1] = pair[1];
					}
					else if (count <= 4u)
					{
						auto batch{count == 4u ? blake3_four_batch::four_chunks : blake3_four_batch::three_chunks};
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
						if (size == 4u * blake3_chunk_bytes && (completed & 3u) == 0u)
						{
							batch = blake3_four_batch::two_parents;
						}
#endif
						blake3_hash_four_chunks(first, key, completed, mode_flags, values, batch);
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
						if (batch == blake3_four_batch::two_parents)
						{
							root = blake3_parent_node(key, values[0], values[1], mode_flags);
							blocks = retained_four_chunks;
							return;
						}
#endif
					}
					else
					{
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
						if (size >= 64u * blake3_chunk_bytes && (completed & 63u) == 0u)
						{
							consume_subtrees(first, size);
							continue;
						}
#endif
						blake3_hash_chunks<secret>(first, key, completed, mode_flags, values, count);
					}
				}
				else
#endif
				{
					blake3_hash_chunks<secret>(first, key, completed, mode_flags, values, count);
				}
				accept_chunks(values, count, first, size);
				if constexpr (secret)
				{
					::fast_io::secure_clear(values, sizeof(values));
				}
				continue;
			}
#endif
			if (used == 0 && blocks != 15 && size > blake3_block_bytes)
			{
				append_block(first);
				first += blake3_block_bytes;
				size -= blake3_block_bytes;
				// Retain the final block for CHUNK_END without another dispatch.
				if (size > blake3_block_bytes)
				{
					continue;
				}
			}
			auto const room{blake3_block_bytes - used};
			auto const count{size < room ? size : room};
			crypto_copy_bytes(buffer + used, first, count);
			used += count;
			first += count;
			size -= count;
		}
	}

	/** @brief Folds the pending rightmost chunk into the tree and freezes the root compression input. */
	inline constexpr void do_final() noexcept
	{
		if (finalized)
		{
			return;
		}
#ifdef FAST_IO_BLAKE_VECTOR
		if (blocks == 16u)
		{
			// A reserved leaf always has a left sibling because the batch held at least two chunks.
			root = blake3_parent_node(key, stack[--depth], chunk, mode_flags);
		}
		else
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_PAIR
			if (secret || blocks < 16u)
#endif
#endif
		{
			root = chunk_node();
		}
		while (depth != 0)
		{
			auto right{root.template chaining_value<secret>()};
			root = blake3_parent_node(key, stack[--depth], right, mode_flags);
			if constexpr (secret)
			{
				::fast_io::secure_clear(&right, sizeof(right));
			}
		}
		finalized = true;
	}

	/** @brief Copies the first 32 root-output bytes after finalization without advancing the XOF position. */
	inline constexpr void digest_to_byte_ptr(::std::byte *out) const noexcept
	{
		if (!finalized) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		root.template read<secret, false>(0, 0, out, digest_size);
	}

	/** @brief Copies XOF bytes at an explicit byte offset without changing the streaming cursor. */
	inline constexpr void read_at(::std::uint64_t offset, ::std::byte *first, ::std::byte *last) const noexcept
	{
		if (first == last)
		{
			return;
		}
		auto size{static_cast<::std::size_t>(last - first)};
		if (!finalized || size - 1 > (::std::numeric_limits<::std::uint64_t>::max)() - offset) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
#if defined(FAST_IO_BLAKE_VECTOR) && defined(FAST_IO_DETAIL_CRYPTO_VECTOR256)
		if constexpr (::std::endian::native == ::std::endian::little)
		{
			if (!::std::is_constant_evaluated() && size >= 512u)
			{
				auto const head_mod{static_cast<::std::size_t>(offset & 63u)};
				if (head_mod != 0u)
				{
					auto const head_cnt{64u - head_mod};
					root.template read<secret>(offset >> 6u, head_mod, first, head_cnt);
					offset += head_cnt;
					first += head_cnt;
					size -= head_cnt;
				}
				while (size >= 512u)
				{
					blake3_xof_eight_blocks<secret>(root, offset >> 6u, first);
					offset += 512u;
					first += 512u;
					size -= 512u;
				}
			}
		}
#endif
		while (size != 0)
		{
			auto const local{static_cast<::std::size_t>(offset % 64u)};
			auto const room{64u - local};
			auto const count{size < room ? size : room};
			root.template read<secret>(offset / 64u, local, first, count);
			offset += count;
			first += count;
			size -= count;
		}
	}

	/** @brief Streams root-output bytes and can be called repeatedly on disjoint output ranges. */
	inline constexpr void squeeze(::std::byte *first, ::std::byte *last) noexcept
	{
		if (first == last)
		{
			return;
		}
		auto const size{static_cast<::std::size_t>(last - first)};
		if (size > (::std::numeric_limits<::std::uint64_t>::max)() - output_position) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		do_final();
		read_at(output_position, first, last);
		output_position += size;
	}

	/** @brief Flushes any deferred non-root boundary chunk/subtree when the caller guarantees more input bytes follow (`rem > 0`). */
	inline constexpr void flush_pending_before_more_input() noexcept
	{
		if (finalized)
		{
			return;
		}
#ifdef FAST_IO_BLAKE_VECTOR
		if (blocks == 16u)
		{
			push(chunk);
			chunk = key;
			blocks = 0;
		}
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_PAIR
		else if (!secret && blocks > 16u)
		{
			auto value{root.template chaining_value<secret>()};
			if (blocks == retained_four_chunks)
			{
				push<2>(value);
			}
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
			else if (blocks == retained_sixty_four_chunks)
			{
				push<6>(value);
			}
#endif
			else
			{
				push<3>(value);
			}
			chunk = key;
			blocks = 0;
		}
#endif
#endif
		if (used == blake3_block_bytes)
		{
			if (blocks == 15u)
			{
				next_chunk();
			}
			else
			{
				append_block(buffer);
				used = 0u;
			}
		}
	}

	/** @brief True when aligned to a `2^Level`-chunk Merkle subtree boundary with empty partial chunk buffer. */
	template <unsigned Level = 4u>
	[[nodiscard]] inline constexpr bool can_parallel_absorb_subtrees() const noexcept
	{
		return !finalized && used == 0u && blocks == 0u && (completed & ((::std::uint64_t{1u} << Level) - 1u)) == 0u;
	}

	/** @brief True when aligned to a 16-chunk (`16 KiB`) Merkle subtree boundary with empty partial chunk buffer. */
	[[nodiscard]] inline constexpr bool can_parallel_absorb_16chunk_subtrees() const noexcept
	{
		return can_parallel_absorb_subtrees<4u>();
	}

	[[nodiscard]] inline constexpr ::std::uint64_t completed_chunks() const noexcept
	{
		return completed;
	}

	/** @brief Reduces 16 sibling chaining values into 1 parent chaining value using AVX2 dual-parent SIMD when available. */
	[[nodiscard]] inline blake3_cv reduce_16_cvs_to_1(blake3_cv *cvs) const noexcept
	{
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_PAIR
		if constexpr (!secret)
		{
			blake3_cv l1[4][2], l2[2][2], l3[2];
			blake3_hash_parent_pair(cvs, key, mode_flags, l1[0]);
			blake3_hash_parent_pair(cvs + 4u, key, mode_flags, l1[1]);
			blake3_hash_parent_pair(cvs + 8u, key, mode_flags, l1[2]);
			blake3_hash_parent_pair(cvs + 12u, key, mode_flags, l1[3]);
			blake3_hash_parent_blocks(
				::std::as_bytes(::std::span{l1[0]}).data(),
				::std::as_bytes(::std::span{l1[1]}).data(), key, mode_flags, l2[0]);
			blake3_hash_parent_blocks(
				::std::as_bytes(::std::span{l1[2]}).data(),
				::std::as_bytes(::std::span{l1[3]}).data(), key, mode_flags, l2[1]);
			blake3_hash_parent_blocks(
				::std::as_bytes(::std::span{l2[0]}).data(),
				::std::as_bytes(::std::span{l2[1]}).data(), key, mode_flags, l3);
			return blake3_parent_node(key, l3[0], l3[1], mode_flags)
				.template chaining_value<false>();
		}
#endif
		for (::std::size_t width{8u}; width != 0u; width >>= 1u)
		{
			for (::std::size_t i{}; i != width; ++i)
			{
				cvs[i] = blake3_parent_node(key, cvs[2u * i], cvs[2u * i + 1u], mode_flags)
							 .template chaining_value<secret>();
			}
		}
		return cvs[0];
	}

	/** @brief Stateless SIMD Merkle evaluation of 16 contiguous 1024-byte chunks (`16 KiB`) starting at `base_chunk`. */
	[[nodiscard]] inline blake3_cv compute_16chunk_subtree_cv(
		::std::byte const *ptr, ::std::uint64_t base_chunk) const noexcept
	{
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
		if constexpr (!secret)
		{
			return blake3_avx2_subtree<4u>(
					   ptr, key, base_chunk, mode_flags, 16u * blake3_chunk_bytes + 1u)
				.template chaining_value<false>();
		}
#endif
		blake3_cv cvs[16];
#ifdef FAST_IO_BLAKE_VECTOR
#ifdef FAST_IO_DETAIL_CRYPTO_VECTOR512
		blake3_hash_chunks<secret, 16u>(ptr, key, base_chunk, mode_flags, cvs, 16u);
#else
		for (::std::size_t g{}; g < 16u; g += blake3_parallel_chunks)
		{
			::std::size_t const rem{16u - g};
			::std::size_t const step{rem < blake3_parallel_chunks ? rem : blake3_parallel_chunks};
			blake3_hash_chunks<secret>(
				ptr + g * blake3_chunk_bytes, key, base_chunk + g, mode_flags, cvs + g, step);
		}
#endif
#else
		for (::std::size_t c{}; c != 16u; ++c)
		{
			::std::byte const *cptr{ptr + c * blake3_chunk_bytes};
			blake3_cv cv_cur{key};
			::std::uint32_t m[16];
			for (unsigned b{}; b != 15u; ++b)
			{
				blake3_load_block(m, cptr + b * blake3_block_bytes);
				blake3_compress<false, secret>(
					cv_cur, m, base_chunk + c, 64u,
					mode_flags | (b == 0u ? blake3_chunk_start : 0u), cv_cur.lane);
			}
			blake3_load_block(m, cptr + 15u * blake3_block_bytes);
			blake3_compress<false, secret>(
				cv_cur, m, base_chunk + c, 64u, mode_flags | blake3_chunk_end, cvs[c].lane);
		}
#endif
		return reduce_16_cvs_to_1(cvs);
	}

	/** @brief Stateless SIMD Merkle evaluation of 256 contiguous 1024-byte chunks (`256 KiB`) starting at `base_chunk`. */
	[[nodiscard]] inline blake3_cv compute_256chunk_subtree_cv(
		::std::byte const *ptr, ::std::uint64_t base_chunk) const noexcept
	{
#ifdef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT
		if constexpr (!secret)
		{
			blake3_cv q[4], p0[2], p1[2];
			for (::std::size_t i{}; i != 4u; ++i)
			{
				q[i] = blake3_avx2_subtree<6u>(
						   ptr + i * 64u * blake3_chunk_bytes, key, base_chunk + i * 64u, mode_flags,
						   (4u - i) * 64u * blake3_chunk_bytes + 1u)
						   .template chaining_value<false>();
			}
			blake3_hash_parent_pair(q, key, mode_flags, p0);
			(void)p1;
			return blake3_parent_node(key, p0[0], p0[1], mode_flags)
				.template chaining_value<false>();
		}
#endif
		blake3_cv sub[16];
		for (::std::size_t i{}; i != 16u; ++i)
		{
			sub[i] = compute_16chunk_subtree_cv(
				ptr + i * 16u * blake3_chunk_bytes, base_chunk + i * 16u);
		}
		return reduce_16_cvs_to_1(sub);
	}

	/** @brief Folds a precomputed non-terminal `2^Level`-chunk subtree CV into `stack[]` preserving the exact bit-count invariant. */
	template <unsigned Level = 4u>
	inline constexpr void absorb_precomputed_subtree_cv(blake3_cv subtree_cv) noexcept
	{
		constexpr ::std::uint64_t chunks_in_sub{::std::uint64_t{1u} << Level};
		::std::uint64_t const total_after{completed + chunks_in_sub};
		for (::std::uint64_t m{total_after >> Level}; (m & 1u) == 0u; m >>= 1u)
		{
			subtree_cv = blake3_parent_node(key, stack[--depth], subtree_cv, mode_flags)
							 .template chaining_value<secret>();
		}
		stack[depth++] = subtree_cv;
		completed = total_after;
		input_size += chunks_in_sub * blake3_chunk_bytes;
	}

	/** @brief Folds a precomputed non-terminal 16-chunk subtree CV into `stack[]` preserving the exact bit-count invariant. */
	inline constexpr void absorb_precomputed_16chunk_cv(blake3_cv subtree_cv) noexcept
	{
		absorb_precomputed_subtree_cv<4u>(subtree_cv);
	}
};

/** @brief Certifies memory-only absorption for the library's hash output adapter. */
template <blake3_mode Mode>
inline constexpr ::std::true_type hash_update_immediate_define(io_type_t<basic_blake3_context<Mode>>) noexcept
{
	return {};
}

} // namespace fast_io::details

namespace fast_io
{

using blake3_context = details::basic_blake3_context<details::blake3_mode::hash>;
using blake3_keyed_context = details::basic_blake3_context<details::blake3_mode::keyed>;
using blake3_derive_key_context = details::basic_blake3_context<details::blake3_mode::derive_material>;

/** @brief Seekable Region & Positioned BLAKE3 XOF / keystream source (`mnp::blake3_xof`) understood by `fast_io::io`! */
template <details::blake3_mode Mode>
struct basic_blake3_xof_source
{
	details::basic_blake3_context<Mode> const *ctx_ptr{};
	::std::size_t total_bytes{};
	::std::uint_least64_t base_offset{};

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr basic_blake3_xof_source
	subregion(Pos pos, ::std::size_t len) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const off{::fast_io::details::resolve_region_offset(total_bytes, pos)};
		if (!::fast_io::details::region_range_valid(total_bytes, off, len)) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
		return {ctx_ptr, len, base_offset + static_cast<::std::uint_least64_t>(off)};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_blake3_xof_source subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("basic_blake3_xof_source::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_blake3_xof_source subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("basic_blake3_xof_source::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename BadPos>
		requires(!::fast_io::region_coordinate<BadPos>)
	inline constexpr basic_blake3_xof_source subregion(BadPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("basic_blake3_xof_source::subregion() requires a single-argument region_coordinate (fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir)).");
};

namespace details
{

template <blake3_mode Mode>
struct nonmutating_stream_offset_traits<::fast_io::basic_blake3_xof_source<Mode>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline constexpr bool
	try_query_cur_bytes(::fast_io::basic_blake3_xof_source<Mode> const &, ::fast_io::intfpos_t &) noexcept
	{
		return false;
	}

	[[nodiscard]] static inline constexpr bool
	try_query_end_bytes(::fast_io::basic_blake3_xof_source<Mode> const &s,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		out = ::fast_io::details::resolve_positioned_beg_raw(s.total_bytes);
		return true;
	}
};

} // namespace details

template <details::blake3_mode Mode>
[[nodiscard]] inline constexpr ::std::size_t
region_sequence_size_define(basic_blake3_xof_source<Mode> const &s) noexcept
{
	return s.total_bytes;
}

template <details::blake3_mode Mode>
inline constexpr void region_sequence_read_at_define(
	basic_blake3_xof_source<Mode> const &s, ::std::uint_least64_t byte_offset,
	::std::byte *first, ::std::byte *last) noexcept
{
	if (first != last && s.ctx_ptr != nullptr)
	{
		s.ctx_ptr->read_at(s.base_offset + byte_offset, first, last);
	}
}

template <details::blake3_mode Mode>
[[nodiscard]] inline constexpr ::std::size_t
region_size_define(basic_blake3_xof_source<Mode> const &s) noexcept
{
	return s.total_bytes;
}

#if defined(__HERBCEPTIONS__)
#define FAST_IO_DETAIL_BLAKE3_HERB_THROWS throws
#else
#define FAST_IO_DETAIL_BLAKE3_HERB_THROWS
#endif

template <details::blake3_mode Mode>
[[nodiscard]] inline constexpr basic_blake3_xof_source<Mode>
region_subregion_define(basic_blake3_xof_source<Mode> const &s, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
						::std::size_t len) FAST_IO_DETAIL_BLAKE3_HERB_THROWS
{
	::std::size_t const offset{::fast_io::details::resolve_region_raw_offset(s.total_bytes, off, sdir)};
	if (!::fast_io::details::region_range_valid(s.total_bytes, offset, len)) [[unlikely]]
	{
		::fast_io::details::raise_region_overflow();
	}
	return {s.ctx_ptr, len, s.base_offset + static_cast<::std::uint_least64_t>(offset)};
}

template <details::blake3_mode Mode>
[[nodiscard]] inline constexpr ::std::byte *
region_read_some_bytes_define(basic_blake3_xof_source<Mode> const &s, ::fast_io::intfpos_t off,
							  ::fast_io::seekdir sdir, ::std::byte *first,
							  ::std::byte *last) FAST_IO_DETAIL_BLAKE3_HERB_THROWS
{
	::std::size_t const offset{::fast_io::details::resolve_region_raw_offset(s.total_bytes, off, sdir)};
	::std::size_t const req{static_cast<::std::size_t>(last - first)};
	::std::size_t const avail{s.total_bytes - offset};
	::std::size_t const n{req < avail ? req : avail};
	if (n != 0u && s.ctx_ptr != nullptr)
	{
		s.ctx_ptr->read_at(s.base_offset + static_cast<::std::uint_least64_t>(offset), first, first + n);
	}
	return first + (s.ctx_ptr != nullptr ? n : 0u);
}

#undef FAST_IO_DETAIL_BLAKE3_HERB_THROWS

template <details::blake3_mode Mode>
[[nodiscard]] inline constexpr ::std::byte *
pread_some_bytes_underflow_define(basic_blake3_xof_source<Mode> const &s, ::std::byte *first,
								  ::std::byte *last, ::fast_io::intfpos_t off,
								  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if (sdir == ::fast_io::seekdir::end)
	{
		off = ::fast_io::details::checked_positioned_add_delta(
			::fast_io::details::resolve_positioned_beg_raw(s.total_bytes), off);
		if (off < 0) [[unlikely]]
		{
			::fast_io::details::raise_region_invalid();
		}
	}
	else if (sdir == ::fast_io::seekdir::beg)
	{
		if (off < 0) [[unlikely]]
		{
			::fast_io::details::raise_region_invalid();
		}
	}
	else
	{
		::fast_io::details::raise_region_invalid();
	}
	if (s.ctx_ptr == nullptr)
	{
		return first;
	}
	::std::uint_least64_t const uoff{static_cast<::std::uint_least64_t>(off)};
	if (uoff >= s.total_bytes)
	{
		return first;
	}
	::std::size_t const req{static_cast<::std::size_t>(last - first)};
	::std::size_t const avail{s.total_bytes - static_cast<::std::size_t>(uoff)};
	::std::size_t const n{req < avail ? req : avail};
	if (n != 0u)
	{
		s.ctx_ptr->read_at(s.base_offset + uoff, first, first + n);
	}
	return first + n;
}

namespace manipulators
{
template <::fast_io::details::blake3_mode Mode>
[[nodiscard]] inline constexpr ::fast_io::basic_blake3_xof_source<Mode>
blake3_xof(::fast_io::details::basic_blake3_context<Mode> const &finalized_ctx,
		   ::std::size_t total_bytes, ::std::uint_least64_t start_offset = 0u) noexcept
{
	return {__builtin_addressof(finalized_ctx), total_bytes, start_offset};
}
} // namespace manipulators

} // namespace fast_io

#undef FAST_IO_DETAIL_BLAKE3_HERB_THROWS

#undef FAST_IO_DETAIL_BLAKE3_AVX2_PAIR

#undef FAST_IO_DETAIL_BLAKE3_AVX2_EIGHT

#include "../../fast_io_dsal/impl/misc/pop_macros.h"
#include "../../fast_io_dsal/impl/misc/pop_warnings.h"
