#pragma once

#include "aes_context.h"
#include <span>

#if defined(__AES__)
#if !defined(FAST_IO_DETAIL_CRYPTO_HARDWARE)
#if defined(_MSC_VER) && !defined(__clang__)
#include <wmmintrin.h>
#endif

namespace fast_io
{

/** @brief Preserves the legacy round-key format when the portable backend is selected. */
template <::std::size_t keysize, bool decrypt = false>
	requires(keysize == 16 || keysize == 24 || keysize == 32)
struct aes
{
#if defined(_MSC_VER) && !defined(__clang__)
	using block_type = __m128i;
#else
	using block_type [[gnu::vector_size(16)]] = long long;
#endif
	static inline constexpr ::std::size_t block_size{16}, key_size{keysize}, key_schedule_size{keysize / 4u + 7u};
	block_type key_schedule[key_schedule_size];

	/** @brief Expands the key and retains the legacy decryption representation when requested. */
	explicit aes(::std::span<::std::byte const, key_size> key) noexcept
	{
		auto *bytes{reinterpret_cast<::std::uint_least8_t *>(key_schedule)};
		::fast_io::details::aes::key_expansion<keysize / 4u>(key.data(), bytes);
		if constexpr (decrypt)
		{
			for (::std::size_t i{}, j{key_schedule_size - 1u}; i < j; ++i, --j)
			{
				::std::swap(key_schedule[i], key_schedule[j]);
			}
			for (::std::size_t i{1}; i + 1u < key_schedule_size; ++i)
			{
				::fast_io::details::aes::inv_mix_columns(bytes + 16u * i);
			}
		}
	}

	/** @brief Erases the addressable round keys. */
	~aes() { ::fast_io::secure_clear(key_schedule, sizeof(key_schedule)); }

	/** @brief Transforms whole 16-byte blocks using the selected key order. */
	void operator()(::std::byte const *from, ::std::size_t blocks, ::std::byte *to) noexcept
	{
		auto const *bytes{reinterpret_cast<::std::uint_least8_t const *>(key_schedule)};
		if constexpr (decrypt)
		{
			::fast_io::details::aes::decrypt<keysize / 4u, true>(bytes, from, blocks, to);
		}
		else
		{
			::fast_io::details::aes::encrypt<keysize / 4u>(bytes, from, blocks, to);
		}
	}
};

} // namespace fast_io

#elif defined(_MSC_VER) && !defined(__clang__)
#include <wmmintrin.h>

namespace fast_io
{

namespace details::aes
{
inline __m128i aes_128_key_exp_common(__m128i key) noexcept
{
	key = _mm_xor_si128(key, _mm_slli_si128(key, 4));
	key = _mm_xor_si128(key, _mm_slli_si128(key, 4));
	key = _mm_xor_si128(key, _mm_slli_si128(key, 4));
	return key;
}

inline __m128i aes_128_key_expansion(__m128i key, __m128i keygened) noexcept
{
	keygened = _mm_shuffle_epi32(keygened, _MM_SHUFFLE(3, 3, 3, 3));
	key = aes_128_key_exp_common(key);
	return _mm_xor_si128(key, keygened);
}

template <int round_constant>
inline __m128i aes_128_key_exp(__m128i k) noexcept
{
	return aes_128_key_expansion(k, _mm_aeskeygenassist_si128(k, round_constant));
}

inline __m128i aes_192_key_exp_2(__m128i key, __m128i key2) noexcept
{
	key = _mm_shuffle_epi32(key, 0xff);
	key2 = _mm_xor_si128(key2, _mm_slli_si128(key2, 4));
	return _mm_xor_si128(key, key2);
}
template <int round_constant>
inline __m128i aes_192_key_exp(__m128i key, __m128i key2) noexcept
{
	return _mm_xor_si128(aes_128_key_exp_common(key), _mm_shuffle_epi32(_mm_aeskeygenassist_si128(key2, round_constant), 0x55));
}

template <int round_constant>
inline __m128i aes_256_key_exp(__m128i key, __m128i key2) noexcept
{
	return _mm_xor_si128(aes_128_key_exp_common(key), _mm_shuffle_epi32(_mm_aeskeygenassist_si128(key2, round_constant), 0xff));
}

inline __m128i aes_256_key_exp_2(__m128i key, __m128i key2) noexcept
{
	return _mm_xor_si128(aes_128_key_exp_common(key), _mm_shuffle_epi32(_mm_aeskeygenassist_si128(key2, 0x00), 0xaa));
}

} // namespace details::aes

template <::std::size_t keysize, bool decrypt = false>
	requires(keysize == 16 || keysize == 24 || keysize == 32)
struct aes
{
	inline static constexpr ::std::size_t block_size = 16;
	inline static constexpr ::std::size_t key_size = keysize;
	inline static constexpr ::std::size_t key_schedule_size = keysize == 16 ? 11 : (keysize == 24 ? 13 : 15);
	__m128i key_schedule[key_schedule_size];
	inline explicit aes(::std::span<::std::byte const, key_size> key_span) noexcept
	{
		using namespace details::aes;
		::std::byte const *key{key_span.data()};
		if constexpr (keysize == 16)
		{
			key_schedule[0] = _mm_loadu_si128(reinterpret_cast<__m128i const *>(key));
			key_schedule[1] = aes_128_key_exp<0x01>(key_schedule[0]);
			key_schedule[2] = aes_128_key_exp<0x02>(key_schedule[1]);
			key_schedule[3] = aes_128_key_exp<0x04>(key_schedule[2]);
			key_schedule[4] = aes_128_key_exp<0x08>(key_schedule[3]);
			key_schedule[5] = aes_128_key_exp<0x10>(key_schedule[4]);
			key_schedule[6] = aes_128_key_exp<0x20>(key_schedule[5]);
			key_schedule[7] = aes_128_key_exp<0x40>(key_schedule[6]);
			key_schedule[8] = aes_128_key_exp<0x80>(key_schedule[7]);
			key_schedule[9] = aes_128_key_exp<0x1B>(key_schedule[8]);
			key_schedule[10] = aes_128_key_exp<0x36>(key_schedule[9]);
		}
		else if constexpr (keysize == 24)
		{
			key_schedule[0] = _mm_loadu_si128(reinterpret_cast<__m128i const *>(key));     // load 16 bytes
			key_schedule[1] = _mm_loadu_si128(reinterpret_cast<__m128i const *>(key + 8)); // load 8 bytes
			key_schedule[1] = _mm_srli_si128(key_schedule[1], 8);                          // right shift 64 bits
			__m128i temp[2];
			temp[0] = aes_192_key_exp<0x01>(key_schedule[0], key_schedule[1]);
			temp[1] = aes_192_key_exp_2(temp[0], key_schedule[1]);
			key_schedule[1] = reinterpret_cast<__m128i>(
				_mm_shuffle_pd(reinterpret_cast<__m128d>(key_schedule[1]), reinterpret_cast<__m128d>(temp[0]), 0));
			key_schedule[2] = reinterpret_cast<__m128i>(
				_mm_shuffle_pd(reinterpret_cast<__m128d>(temp[0]), reinterpret_cast<__m128d>(temp[1]), 1));
			key_schedule[3] = aes_192_key_exp<0x02>(temp[0], temp[1]);
			key_schedule[4] = aes_192_key_exp_2(key_schedule[3], temp[1]);
			temp[0] = aes_192_key_exp<0x04>(key_schedule[3], key_schedule[4]);
			temp[1] = aes_192_key_exp_2(temp[0], key_schedule[4]);
			key_schedule[4] = reinterpret_cast<__m128i>(
				_mm_shuffle_pd(reinterpret_cast<__m128d>(key_schedule[4]), reinterpret_cast<__m128d>(temp[0]), 0));
			key_schedule[5] = reinterpret_cast<__m128i>(
				_mm_shuffle_pd(reinterpret_cast<__m128d>(temp[0]), reinterpret_cast<__m128d>(temp[1]), 1));
			key_schedule[6] = aes_192_key_exp<0x08>(temp[0], temp[1]);
			key_schedule[7] = aes_192_key_exp_2(key_schedule[6], temp[1]);
			temp[0] = aes_192_key_exp<0x10>(key_schedule[6], key_schedule[7]);
			temp[1] = aes_192_key_exp_2(temp[0], key_schedule[7]);
			key_schedule[7] = reinterpret_cast<__m128i>(
				_mm_shuffle_pd(reinterpret_cast<__m128d>(key_schedule[7]), reinterpret_cast<__m128d>(temp[0]), 0));
			key_schedule[8] = reinterpret_cast<__m128i>(
				_mm_shuffle_pd(reinterpret_cast<__m128d>(temp[0]), reinterpret_cast<__m128d>(temp[1]), 1));
			key_schedule[9] = aes_192_key_exp<0x20>(temp[0], temp[1]);
			key_schedule[10] = aes_192_key_exp_2(key_schedule[9], temp[1]);
			temp[0] = aes_192_key_exp<0x40>(key_schedule[9], key_schedule[10]);
			temp[1] = aes_192_key_exp_2(temp[0], key_schedule[10]);
			key_schedule[10] = reinterpret_cast<__m128i>(
				_mm_shuffle_pd(reinterpret_cast<__m128d>(key_schedule[10]), reinterpret_cast<__m128d>(temp[0]), 0));
			key_schedule[11] = reinterpret_cast<__m128i>(
				_mm_shuffle_pd(reinterpret_cast<__m128d>(temp[0]), reinterpret_cast<__m128d>(temp[1]), 1));
			key_schedule[12] = aes_192_key_exp<0x80>(temp[0], temp[1]);
			secure_clear(temp, sizeof(temp));
		}
		else
		{
			key_schedule[0] = _mm_loadu_si128(reinterpret_cast<__m128i const *>(key));
			key_schedule[1] = _mm_loadu_si128(reinterpret_cast<__m128i const *>(key + 16));
			key_schedule[2] = aes_256_key_exp<0x01>(key_schedule[0], key_schedule[1]);
			key_schedule[3] = aes_256_key_exp_2(key_schedule[1], key_schedule[2]);
			key_schedule[4] = aes_256_key_exp<0x02>(key_schedule[2], key_schedule[3]);
			key_schedule[5] = aes_256_key_exp_2(key_schedule[3], key_schedule[4]);
			key_schedule[6] = aes_256_key_exp<0x04>(key_schedule[4], key_schedule[5]);
			key_schedule[7] = aes_256_key_exp_2(key_schedule[5], key_schedule[6]);
			key_schedule[8] = aes_256_key_exp<0x08>(key_schedule[6], key_schedule[7]);
			key_schedule[9] = aes_256_key_exp_2(key_schedule[7], key_schedule[8]);
			key_schedule[10] = aes_256_key_exp<0x10>(key_schedule[8], key_schedule[9]);
			key_schedule[11] = aes_256_key_exp_2(key_schedule[9], key_schedule[10]);
			key_schedule[12] = aes_256_key_exp<0x20>(key_schedule[10], key_schedule[11]);
			key_schedule[13] = aes_256_key_exp_2(key_schedule[11], key_schedule[12]);
			key_schedule[14] = aes_256_key_exp<0x40>(key_schedule[12], key_schedule[13]);
		}
		if constexpr (decrypt)
		{
			// Prepare decryption key schedule: reverse order and apply InvMixColumns
			for (::std::size_t i{}, j{key_schedule_size - 1}; i < j; ++i, --j)
			{
				__m128i tmp = key_schedule[i];
				key_schedule[i] = key_schedule[j];
				key_schedule[j] = tmp;
			}
			for (::std::size_t i{1}; i < key_schedule_size - 1; ++i)
			{
				key_schedule[i] = _mm_aesimc_si128(key_schedule[i]);
			}
		}
	}
	~aes() { ::fast_io::secure_clear(key_schedule, sizeof(key_schedule)); }

	inline void operator()(::std::byte const *from, ::std::size_t blocks, ::std::byte *to) noexcept
	{
		constexpr ::std::size_t rounds = key_schedule_size - 1;
		for (::std::size_t i{}; i != blocks; ++i)
		{
			__m128i block = _mm_loadu_si128(reinterpret_cast<__m128i const *>(from));
			block = _mm_xor_si128(block, key_schedule[0]);
			if constexpr (!decrypt)
			{
				for (::std::size_t j{1}; j != rounds; ++j)
				{
					block = _mm_aesenc_si128(block, key_schedule[j]);
				}
				block = _mm_aesenclast_si128(block, key_schedule[rounds]);
			}
			else
			{
				for (::std::size_t j{1}; j != rounds; ++j)
				{
					block = _mm_aesdec_si128(block, key_schedule[j]);
				}
				block = _mm_aesdeclast_si128(block, key_schedule[rounds]);
			}
			_mm_storeu_si128(reinterpret_cast<__m128i *>(to), block);
			from += block_size;
			to += block_size;
		}
	}
};

} // namespace fast_io

#elif defined(__has_builtin)
#if __has_builtin(__builtin_ia32_aesenc128) && __has_builtin(__builtin_ia32_aesenclast128) && \
	__has_builtin(__builtin_ia32_aesimc128) && __has_builtin(__builtin_ia32_aesdec128) && __has_builtin(__builtin_ia32_aesdeclast128)
namespace fast_io
{
/** @brief Legacy AES-NI interface. Its public decryption schedule stores reversed, inverse-mixed middle keys. */
template <::std::size_t keysize, bool decrypt = false>
	requires(keysize == 16 || keysize == 24 || keysize == 32)
struct aes
{
	using block_type = ::fast_io::details::aes::x86_aes_block;
	static inline constexpr ::std::size_t block_size{16}, key_size{keysize}, key_schedule_size{keysize / 4u + 7u};
	block_type key_schedule[key_schedule_size];

	explicit aes(::std::span<::std::byte const, keysize> key) noexcept
	{
		::fast_io::details::aes::key_expansion<keysize / 4u, ::fast_io::details::aes::x86_aes_sub_word>(
			key.data(), reinterpret_cast<unsigned char *>(key_schedule));
		if constexpr (decrypt)
		{
			for (::std::size_t i{}, j{key_schedule_size - 1u}; i < j; ++i, --j)
			{
				::std::swap(key_schedule[i], key_schedule[j]);
			}
			for (::std::size_t i{1}; i + 1u < key_schedule_size; ++i) { key_schedule[i] = __builtin_ia32_aesimc128(key_schedule[i]); }
		}
	}

	~aes() { ::fast_io::secure_clear(key_schedule, sizeof(key_schedule)); }

	void operator()(::std::byte const *from, ::std::size_t blocks, ::std::byte *to) noexcept
	{
		for (; blocks; --blocks, from += block_size, to += block_size)
		{
			auto state{::fast_io::details::aes::load_x86_aes_block(from) ^ key_schedule[0]};
			for (::std::size_t i{1}; i + 1u < key_schedule_size; ++i)
			{
				if constexpr (decrypt) { state = __builtin_ia32_aesdec128(state, key_schedule[i]); }
				else { state = __builtin_ia32_aesenc128(state, key_schedule[i]); }
			}
			if constexpr (decrypt) { state = __builtin_ia32_aesdeclast128(state, key_schedule[key_schedule_size - 1u]); }
			else { state = __builtin_ia32_aesenclast128(state, key_schedule[key_schedule_size - 1u]); }
			__builtin_memcpy(to, __builtin_addressof(state), block_size);
		}
	}
};
} // namespace fast_io
#endif
#endif

#endif // __AES__: legacy AES-NI interface
