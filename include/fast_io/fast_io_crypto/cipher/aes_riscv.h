#pragma once

#include "../hash/word_io.h"
#include "../details/target.h"

namespace fast_io::details::aes
{

struct riscv_aes_block
{
	::std::uint64_t low, high;
};

/** @brief Loads both column pairs of an unaligned AES block in canonical byte order. */
inline riscv_aes_block riscv_aes_load(void const *source) noexcept
{
	auto bytes{static_cast<::std::byte const *>(source)};
	return {crypto_load_le<::std::uint64_t>(bytes), crypto_load_le<::std::uint64_t>(bytes + 8u)};
}

#if defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_ENCRYPT)
/** @brief Computes SubWord using Zkne with four identical AES columns. */
inline ::std::uint_least32_t riscv_aes_sub_word(::std::uint_least32_t word) noexcept
{
	auto const repeated{(static_cast<::std::uint64_t>(word) << 32u) | word};
	::std::uint64_t substituted;
	// Identical columns leave every row unchanged by ShiftRows.
	__asm__("aes64es %0, %1, %1" : "=r"(substituted) : "r"(repeated));
	return static_cast<::std::uint_least32_t>(substituted);
}
#elif defined(FAST_IO_DETAIL_CRYPTO_RISCV_ZVKNED)
/** @brief Computes SubWord using Zvkned `vaesef.vs` with four identical columns and a zero key. */
inline ::std::uint_least32_t riscv_aes_sub_word(::std::uint_least32_t word) noexcept
{
	alignas(16) ::std::uint_least32_t buf[4]{word, word, word, word};
	__asm__ volatile(
		"vsetivli zero, 4, e32, m1, ta, ma\n\t"
		"vle32.v v8, (%0)\n\t"
		"vmv.v.i v4, 0\n\t"
		"vaesef.vs v8, v4\n\t"
		"vse32.v v8, (%0)"
		:
		: "r"(buf)
		: "v4", "v8", "memory");
	return buf[0];
}
#endif

#ifdef FAST_IO_DETAIL_CRYPTO_RISCV_RVV
/** @brief Vectorized unaligned byte-stream XOR using RVV 1.0 (`e8, m4`). */
inline void riscv_rvv_xor_bytes(::std::byte const *a, ::std::byte const *b, ::std::byte *out, ::std::size_t n) noexcept
{
	while (n != 0)
	{
		::std::size_t vl;
		__asm__ volatile(
			"vsetvli %0, %4, e8, m4, ta, ma\n\t"
			"vle8.v v8, (%1)\n\t"
			"vle8.v v12, (%2)\n\t"
			"vxor.vv v8, v8, v12\n\t"
			"vse8.v v8, (%3)"
			: "=&r"(vl)
			: "r"(a), "r"(b), "r"(out), "r"(n)
			: "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "memory");
		a += vl;
		b += vl;
		out += vl;
		n -= vl;
	}
}
#endif

#ifdef FAST_IO_DETAIL_CRYPTO_RISCV_ZVKNED
/**
 * @brief Scalable RISC-V Vector Crypto (`Zvkned`) ECB block transform (`vaesz.vs`/`vaesem.vs`/`vaesef.vs` & `vaesdm.vs`/`vaesdf.vs`).
 * @details Uses `vle8.v` / `vse8.v` for all memory accesses so unaligned schedules and buffers never trap.
 */
template <::std::size_t Rounds, bool Inverse>
inline void riscv_zvkned_blocks(::std::uint_least8_t const *schedule, ::std::byte const *first,
	::std::size_t count, ::std::byte *out) noexcept
{
	while (count != 0)
	{
		::std::size_t vl32;
		__asm__("vsetvli %0, %1, e32, m4, ta, ma" : "=r"(vl32) : "r"(count * 4u));
		auto const blocks{vl32 / 4u};
		auto const bytes{blocks * 16u};
		auto const *rk_init{schedule + (Inverse ? 16u * Rounds : 0u)};
		__asm__ volatile(
			"vsetvli zero, %2, e8, m4, ta, ma\n\t"
			"vle8.v v8, (%0)\n\t"
			"vsetivli zero, 16, e8, m1, ta, ma\n\t"
			"vle8.v v4, (%1)\n\t"
			"vsetvli zero, %3, e32, m4, ta, ma\n\t"
			"vaesz.vs v8, v4"
			:
			: "r"(first), "r"(rk_init), "r"(bytes), "r"(vl32)
			: "v4", "v8", "v9", "v10", "v11", "memory");
		for (::std::size_t round{1u}; round != Rounds; ++round)
		{
			auto const *rk{schedule + 16u * (Inverse ? (Rounds - round) : round)};
			if constexpr (Inverse)
			{
				__asm__ volatile(
					"vsetivli zero, 16, e8, m1, ta, ma\n\t"
					"vle8.v v4, (%0)\n\t"
					"vsetvli zero, %1, e32, m4, ta, ma\n\t"
					"vaesdm.vs v8, v4"
					:
					: "r"(rk), "r"(vl32)
					: "v4", "v8", "v9", "v10", "v11", "memory");
			}
			else
			{
				__asm__ volatile(
					"vsetivli zero, 16, e8, m1, ta, ma\n\t"
					"vle8.v v4, (%0)\n\t"
					"vsetvli zero, %1, e32, m4, ta, ma\n\t"
					"vaesem.vs v8, v4"
					:
					: "r"(rk), "r"(vl32)
					: "v4", "v8", "v9", "v10", "v11", "memory");
			}
		}
		auto const *rk_final{schedule + (Inverse ? 0u : 16u * Rounds)};
		if constexpr (Inverse)
		{
			__asm__ volatile(
				"vsetivli zero, 16, e8, m1, ta, ma\n\t"
				"vle8.v v4, (%0)\n\t"
				"vsetvli zero, %2, e32, m4, ta, ma\n\t"
				"vaesdf.vs v8, v4\n\t"
				"vsetvli zero, %3, e8, m4, ta, ma\n\t"
				"vse8.v v8, (%1)"
				:
				: "r"(rk_final), "r"(out), "r"(vl32), "r"(bytes)
				: "v4", "v8", "v9", "v10", "v11", "memory");
		}
		else
		{
			__asm__ volatile(
				"vsetivli zero, 16, e8, m1, ta, ma\n\t"
				"vle8.v v4, (%0)\n\t"
				"vsetvli zero, %2, e32, m4, ta, ma\n\t"
				"vaesef.vs v8, v4\n\t"
				"vsetvli zero, %3, e8, m4, ta, ma\n\t"
				"vse8.v v8, (%1)"
				:
				: "r"(rk_final), "r"(out), "r"(vl32), "r"(bytes)
				: "v4", "v8", "v9", "v10", "v11", "memory");
		}
		first += bytes;
		out += bytes;
		count -= blocks;
	}
}

/** @brief Scalable RISC-V Vector Crypto (`Zvkned`) bulk CTR encryption/decryption (`LMUL = m4`). */
template <::std::size_t Rounds>
inline ::std::size_t riscv_zvkned_ctr_bulk(::std::uint_least8_t const *schedule, ::std::byte *counter,
	::std::byte const *source, ::std::byte *destination, ::std::size_t size) noexcept
{
	auto const bytes{size & ~::std::size_t{63}};
	if (bytes == 0) { return 0; }
	::std::size_t max_vl32;
	__asm__("vsetvli %0, %1, e32, m4, ta, ma" : "=r"(max_vl32) : "r"(256u));
	auto const vlen_bits{(max_vl32 / 4u) * 32u};
	if constexpr (FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS < 2048)
	{
		if (vlen_bits > FAST_IO_DETAIL_CRYPTO_MAX_SIMD_BITS) { return 0; }
	}
	auto const high_le{crypto_load_le<::std::uint64_t>(counter)};
	auto low{::fast_io::big_endian(crypto_load_le<::std::uint64_t>(counter + 8u))};
	auto blocks{bytes / 16u};
	if (blocks > (::std::numeric_limits<::std::uint64_t>::max)() - low) { return 0; }

	alignas(16) ::std::uint64_t ctr_buf[128];
	while (blocks != 0)
	{
		auto const req_blocks{blocks < 64u ? blocks : 64u};
		::std::size_t vl32;
		__asm__("vsetvli %0, %1, e32, m4, ta, ma" : "=r"(vl32) : "r"(req_blocks * 4u));
		auto const batch_blocks{vl32 / 4u};
		auto const batch_bytes{batch_blocks * 16u};
		for (::std::size_t i{}; i != batch_blocks; ++i)
		{
			ctr_buf[2u * i] = high_le;
			ctr_buf[2u * i + 1u] = ::fast_io::big_endian(low + i);
		}
		__asm__ volatile(
			"vsetvli zero, %2, e8, m4, ta, ma\n\t"
			"vle8.v v8, (%0)\n\t"
			"vsetivli zero, 16, e8, m1, ta, ma\n\t"
			"vle8.v v4, (%1)\n\t"
			"vsetvli zero, %3, e32, m4, ta, ma\n\t"
			"vaesz.vs v8, v4"
			:
			: "r"(ctr_buf), "r"(schedule), "r"(batch_bytes), "r"(vl32)
			: "v4", "v8", "v9", "v10", "v11", "memory");
		for (::std::size_t round{1u}; round != Rounds; ++round)
		{
			__asm__ volatile(
				"vsetivli zero, 16, e8, m1, ta, ma\n\t"
				"vle8.v v4, (%0)\n\t"
				"vsetvli zero, %1, e32, m4, ta, ma\n\t"
				"vaesem.vs v8, v4"
				:
				: "r"(schedule + 16u * round), "r"(vl32)
				: "v4", "v8", "v9", "v10", "v11", "memory");
		}
		__asm__ volatile(
			"vsetivli zero, 16, e8, m1, ta, ma\n\t"
			"vle8.v v4, (%0)\n\t"
			"vsetvli zero, %3, e32, m4, ta, ma\n\t"
			"vaesef.vs v8, v4\n\t"
			"vsetvli zero, %4, e8, m4, ta, ma\n\t"
			"vle8.v v12, (%1)\n\t"
			"vxor.vv v8, v8, v12\n\t"
			"vse8.v v8, (%2)"
			:
			: "r"(schedule + 16u * Rounds), "r"(source), "r"(destination), "r"(vl32), "r"(batch_bytes)
			: "v4", "v8", "v9", "v10", "v11", "v12", "v13", "v14", "v15", "memory");
		low += batch_blocks;
		source += batch_bytes;
		destination += batch_bytes;
		blocks -= batch_blocks;
	}
	::fast_io::secure_clear(ctr_buf, sizeof(ctr_buf));
	auto const wired{::fast_io::big_endian(low)};
	__builtin_memcpy(counter + 8u, &wired, 8u);
	return bytes;
}
#endif

#if defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_ENCRYPT) || defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_DECRYPT)
/**
 * @brief Transforms both halves of one AES state with the selected scalar Zkne/Zknd round instructions.
 */
template <bool Inverse, bool Last>
[[gnu::always_inline]] inline void riscv_aes_round(riscv_aes_block &state, riscv_aes_block key) noexcept
{
	riscv_aes_block value;
	if constexpr (Inverse && Last)
	{
		__asm__("aes64ds %0, %2, %3\n\taes64ds %1, %3, %2"
			: "=&r"(value.low), "=r"(value.high) : "r"(state.low), "r"(state.high));
	}
	else if constexpr (Inverse)
	{
		__asm__("aes64dsm %0, %2, %3\n\taes64dsm %1, %3, %2"
			: "=&r"(value.low), "=r"(value.high) : "r"(state.low), "r"(state.high));
	}
	else if constexpr (Last)
	{
		__asm__("aes64es %0, %2, %3\n\taes64es %1, %3, %2"
			: "=&r"(value.low), "=r"(value.high) : "r"(state.low), "r"(state.high));
	}
	else
	{
		__asm__("aes64esm %0, %2, %3\n\taes64esm %1, %3, %2"
			: "=&r"(value.low), "=r"(value.high) : "r"(state.low), "r"(state.high));
	}
	state = {value.low ^ key.low, value.high ^ key.high};
}

/**
 * @brief Processes 1, 2, or 4 independent AES blocks in RV64 GPRs with a single canonical key schedule.
 */
template <::std::size_t Rounds, bool Inverse, ::std::size_t Blocks>
inline void riscv_aes_group(::std::uint_least8_t const *schedule, ::std::byte const *first, ::std::byte *out) noexcept
{
	riscv_aes_block states[Blocks];
	auto const initial{riscv_aes_load(schedule + (Inverse ? 16u * Rounds : 0u))};
	for (::std::size_t i{}; i != Blocks; ++i)
	{
		auto const source{riscv_aes_load(first + 16u * i)};
		states[i] = {source.low ^ initial.low, source.high ^ initial.high};
	}
	for (::std::size_t round{1u}; round != Rounds; ++round)
	{
		auto key{riscv_aes_load(schedule + 16u * (Inverse ? Rounds - round : round))};
		if constexpr (Inverse)
		{
			__asm__("aes64im %0, %0" : "+r"(key.low));
			__asm__("aes64im %0, %0" : "+r"(key.high));
		}
		for (auto &state : states) { riscv_aes_round<Inverse, false>(state, key); }
	}
	auto const final{riscv_aes_load(schedule + (Inverse ? 0u : 16u * Rounds))};
	for (::std::size_t i{}; i != Blocks; ++i)
	{
		auto &state{states[i]};
		riscv_aes_round<Inverse, true>(state, final);
		crypto_store_le(out + 16u * i, state.low);
		crypto_store_le(out + 16u * i + 8u, state.high);
	}
}
#endif

#if defined(FAST_IO_DETAIL_CRYPTO_RISCV_ZVKNED) || defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_ENCRYPT) || \
	defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_DECRYPT)
/** @brief Transforms consecutive complete AES blocks using Zvkned vector crypto or 4-block pipelined Zkne/Zknd. */
template <::std::size_t Rounds, bool Inverse>
inline void riscv_aes_blocks(::std::uint_least8_t const *schedule, ::std::byte const *first, ::std::size_t count,
	::std::byte *out) noexcept
{
#ifdef FAST_IO_DETAIL_CRYPTO_RISCV_ZVKNED
	riscv_zvkned_blocks<Rounds, Inverse>(schedule, first, count, out);
#elif defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_ENCRYPT) || defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_DECRYPT)
	for (; count >= 4u; count -= 4u, first += 64u, out += 64u)
	{
		riscv_aes_group<Rounds, Inverse, 4u>(schedule, first, out);
	}
	for (; count >= 2u; count -= 2u, first += 32u, out += 32u)
	{
		riscv_aes_group<Rounds, Inverse, 2u>(schedule, first, out);
	}
	if (count != 0) { riscv_aes_group<Rounds, Inverse, 1u>(schedule, first, out); }
#endif
}
#endif

#if defined(FAST_IO_DETAIL_CRYPTO_RISCV_ZVKNED) || defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_ENCRYPT)
/** @brief Bulk CTR transform for RISC-V (`Zvkned` scalable vector AES or 4-block GPR `Zkne` + optional RVV XOR). */
template <::std::size_t Rounds>
inline ::std::size_t riscv_aes_ctr_bulk(::std::uint_least8_t const *schedule, ::std::byte *counter,
	::std::byte const *source, ::std::byte *destination, ::std::size_t size) noexcept
{
#ifdef FAST_IO_DETAIL_CRYPTO_RISCV_ZVKNED
	return riscv_zvkned_ctr_bulk<Rounds>(schedule, counter, source, destination, size);
#elif defined(FAST_IO_DETAIL_CRYPTO_RISCV_AES_ENCRYPT)
	auto const bytes{size & ~::std::size_t{63}};
	if (bytes == 0) { return 0; }
	auto const high_le{crypto_load_le<::std::uint64_t>(counter)};
	auto low{::fast_io::big_endian(crypto_load_le<::std::uint64_t>(counter + 8u))};
	auto const blocks{bytes / 16u};
	if (blocks > (::std::numeric_limits<::std::uint64_t>::max)() - low) { return 0; }

	auto const initial{riscv_aes_load(schedule)};
	auto const final_k{riscv_aes_load(schedule + 16u * Rounds)};
	for (auto const end{low + blocks}; low != end; low += 4u, source += 64u, destination += 64u)
	{
		riscv_aes_block states[4]{
			{high_le ^ initial.low, ::fast_io::big_endian(low + 0u) ^ initial.high},
			{high_le ^ initial.low, ::fast_io::big_endian(low + 1u) ^ initial.high},
			{high_le ^ initial.low, ::fast_io::big_endian(low + 2u) ^ initial.high},
			{high_le ^ initial.low, ::fast_io::big_endian(low + 3u) ^ initial.high}};
		for (::std::size_t round{1u}; round != Rounds; ++round)
		{
			auto const key{riscv_aes_load(schedule + 16u * round)};
			for (auto &st : states) { riscv_aes_round<false, false>(st, key); }
		}
#ifdef FAST_IO_DETAIL_CRYPTO_RISCV_RVV
		alignas(16) ::std::byte ks[64];
		for (unsigned i{}; i != 4u; ++i)
		{
			riscv_aes_round<false, true>(states[i], final_k);
			crypto_store_le(ks + 16u * i, states[i].low);
			crypto_store_le(ks + 16u * i + 8u, states[i].high);
		}
		riscv_rvv_xor_bytes(ks, source, destination, 64u);
		::fast_io::secure_clear_array(ks);
#else
		for (unsigned i{}; i != 4u; ++i)
		{
			riscv_aes_round<false, true>(states[i], final_k);
			auto const m{riscv_aes_load(source + 16u * i)};
			crypto_store_le(destination + 16u * i, states[i].low ^ m.low);
			crypto_store_le(destination + 16u * i + 8u, states[i].high ^ m.high);
		}
#endif
	}
	auto const wired{::fast_io::big_endian(low)};
	__builtin_memcpy(counter + 8u, &wired, 8u);
	return bytes;
#endif
}
#endif

} // namespace fast_io::details::aes
