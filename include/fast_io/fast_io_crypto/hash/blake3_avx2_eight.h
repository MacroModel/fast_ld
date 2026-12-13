#pragma once

/** @brief Holds the fixed control vectors and the two byte rotations. */
struct alignas(32) blake3_eight_constant_table
{
	::std::uint32_t rows[5][8]{};
	unsigned char rotate[2][16]{};
};

inline constexpr auto blake3_eight_constants = [] {
	blake3_eight_constant_table result{};
	for (unsigned i{}; i != 8u; ++i)
	{
		for (unsigned k{}; k != 4u; ++k) { result.rows[k][i] = blake_iv32[k]; }
		result.rows[4][i] = 64u;
	}
	for (unsigned i{}; i != 16u; ++i)
	{
		result.rotate[0][i] = static_cast<unsigned char>((i & 12u) | ((i + 2u) & 3u));
		result.rotate[1][i] = static_cast<unsigned char>((i & 12u) | ((i + 1u) & 3u));
	}
	return result;
}();

/**
 * @brief Holds the inputs and destination of one eight-lane compression.
 * @details Every vector starts on an aligned boundary. The compressor
 * takes the address of the spill word and uses compile-time relative
 * offsets for the other fields. The initial key stays in scalar form
 * until broadcast into the eight chaining registers. Each message base covers
 * eight words with signed one-byte displacements.
 */
struct alignas(32) blake3_avx2_workspace
{
	blake3_cv key;
	blake_u32x8 *destination;
	blake_u32x8 counter_low, counter_high;
	blake_u32x8 message[16];
	blake_u32x8 spill;
	::std::uint64_t first_flags, middle_flags, last_flags, last_block;
};

/**
 * @brief Initializes the chaining words and public control words of a lane group.
 * @details The leaf lanes receive consecutive chunk counters and the two
 * boundary flags. The destination holds eight aligned word vectors.
 * All parent lanes have zero counters and use the same
 * PARENT flag for their single complete block.
 */
template <bool Parent>
inline void blake3_avx2_init(blake3_avx2_workspace &work, blake3_cv const &key,
	::std::uint64_t counter, ::std::uint32_t flags, blake_u32x8 (&destination)[8]) noexcept
{
	work.key = key;
	work.destination = destination;
	if constexpr (Parent)
	{
		work.counter_low = work.counter_high = blake_u32x8{};
		work.first_flags = work.middle_flags = work.last_flags = flags | blake3_parent;
		work.last_block = 0;
	}
	else
	{
		for (unsigned i{}; i != 8u; ++i)
		{
			auto const index{counter + i};
			work.counter_low[i] = static_cast<::std::uint32_t>(index);
			work.counter_high[i] = static_cast<::std::uint32_t>(index >> 32u);
		}
		work.first_flags = flags | blake3_chunk_start;
		work.middle_flags = flags;
		work.last_flags = flags | blake3_chunk_end;
		work.last_block = blake3_chunk_bytes - blake3_block_bytes;
	}
}

/**
 * @brief Compresses eight independent chains, leaving the results by word.
 * @details Input pointers select a sixteen-block leaf chain. Passing a
 * null pointer uses sixteen already transposed parent words from work.
 * The lane order remains unchanged through all seven rounds. One aligned
 * slot holds C0 while its register supplies shuffle masks and temporary
 * values. The first eight vectors retain the chain across blocks and
 * write it directly to the aligned destination at the end. The
 * prefetch stays inside each complete input chain. The fixed schedule,
 * lane permutations and scratch addresses depend only on public sizes
 * and indices. Keyed modes use the existing paths with explicit erasure.
 */
[[gnu::noinline]] inline void blake3_avx2_eight_words(blake3_avx2_workspace &work,
	::std::byte const *const *inputs) noexcept
{
	// The pointer register becomes the block flags after loading the lane pointers.
	auto list{reinterpret_cast<::std::uintptr_t>(inputs)};
	::std::size_t offset;
	constexpr ::std::ptrdiff_t spill{__builtin_offsetof(blake3_avx2_workspace, spill)};
	__asm__ __volatile__(
		".intel_syntax noprefix\n\t"
		".set .Lctrl_%=,%c[control]\n\t"
		".macro fio_store_word_%= src,p,i\n\t"
		".if \\p < 32\n\t"
		"vmovdqa YMMWORD PTR [%V[left]-128+8*\\p+32*\\i], \\src\n\t"
		".else\n\t"
		"vmovdqa YMMWORD PTR [%V[right]-384+8*\\p+32*\\i], \\src\n\t"
		".endif\n\t"
		".endm\n\t"
		".macro fio_add_word_%= dst,i\n\t"
		".if \\i < 8\n\t"
		"vpaddd \\dst, \\dst, YMMWORD PTR [%V[left]-128+32*\\i]\n\t"
		".else\n\t"
		"vpaddd \\dst, \\dst, YMMWORD PTR [%V[right]-384+32*\\i]\n\t"
		".endif\n\t"
		".endm\n\t"
		// Join chunks 0–3 with 4–7, then transpose each half in place.
		".macro fio_load_%= p\n\t"
		"vmovups xmm8, XMMWORD PTR [r8+%V[ofs]+\\p]\n\t"
		"vinserti128 ymm8, ymm8, XMMWORD PTR [r12+%V[ofs]+\\p], 1\n\t"
		"vmovups xmm9, XMMWORD PTR [r9+%V[ofs]+\\p]\n\t"
		"vinserti128 ymm9, ymm9, XMMWORD PTR [r13+%V[ofs]+\\p], 1\n\t"
		"vmovups xmm10, XMMWORD PTR [r10+%V[ofs]+\\p]\n\t"
		"vinserti128 ymm10, ymm10, XMMWORD PTR [r14+%V[ofs]+\\p], 1\n\t"
		"vmovups xmm11, XMMWORD PTR [r11+%V[ofs]+\\p]\n\t"
		"vinserti128 ymm11, ymm11, XMMWORD PTR [r15+%V[ofs]+\\p], 1\n\t"
		"vunpcklpd ymm12, ymm8, ymm9\n\t"
		"vunpckhpd ymm13, ymm8, ymm9\n\t"
		"vunpcklpd ymm14, ymm10, ymm11\n\t"
		"vunpckhpd ymm15, ymm10, ymm11\n\t"
		"vshufps ymm8, ymm12, ymm14, 136\n\t"
		"fio_store_word_%= ymm8, \\p, 0\n\t"
		"vshufps ymm9, ymm12, ymm14, 221\n\t"
		"fio_store_word_%= ymm9, \\p, 1\n\t"
		"vshufps ymm10, ymm13, ymm15, 136\n\t"
		"fio_store_word_%= ymm10, \\p, 2\n\t"
		"vshufps ymm11, ymm13, ymm15, 221\n\t"
		"fio_store_word_%= ymm11, \\p, 3\n\t"
		".endm\n\t"
		// Four concurrent G half-rounds share one aligned spill for state word C0.
		".macro fio_g_%= initial, b0,b1,b2,b3, c0,c1,c2,c3, d0,d1,d2,d3, x0,x1,x2,x3, mask, shift\n\t"
		"fio_add_word_%= ymm0, \\x0\n\t"
		"fio_add_word_%= ymm1, \\x1\n\t"
		"fio_add_word_%= ymm2, \\x2\n\t"
		"fio_add_word_%= ymm3, \\x3\n\t"
		"vpaddd ymm0, ymm0, ymm\\b0\n\t"
		"vpaddd ymm1, ymm1, ymm\\b1\n\t"
		"vpaddd ymm2, ymm2, ymm\\b2\n\t"
		"vpaddd ymm3, ymm3, ymm\\b3\n\t"
		".if \\initial\n\t"
		"vpxor ymm12, ymm0, YMMWORD PTR [%V[work]+%c[counter_low]]\n\t"
		"vpxor ymm13, ymm1, YMMWORD PTR [%V[work]+%c[counter_high]]\n\t"
		"vpxor ymm14, ymm2, YMMWORD PTR [%V[k]+128]\n\t"
		"vpxor ymm15, ymm3, ymm15\n\t"
		".else\n\t"
		"vpxor ymm\\d0, ymm\\d0, ymm0\n\t"
		"vpxor ymm\\d1, ymm\\d1, ymm1\n\t"
		"vpxor ymm\\d2, ymm\\d2, ymm2\n\t"
		"vpxor ymm\\d3, ymm\\d3, ymm3\n\t"
		".endif\n\t"
		"vbroadcasti128 ymm8, XMMWORD PTR [%V[k]+160+16*\\mask]\n\t"
		"vpshufb ymm\\d0, ymm\\d0, ymm8\n\t"
		"vpshufb ymm\\d1, ymm\\d1, ymm8\n\t"
		"vpshufb ymm\\d2, ymm\\d2, ymm8\n\t"
		"vpshufb ymm\\d3, ymm\\d3, ymm8\n\t"
		".if \\initial\n\t"
		"vpaddd ymm\\c0, ymm\\d0, YMMWORD PTR [%V[k]+32*(\\c0-8)]\n\t"
		".elseif \\c0 == 8\n\t"
		"vpaddd ymm8, ymm\\d0, YMMWORD PTR [%V[work]]\n\t"
		".else\n\t"
		"vpaddd ymm\\c0, ymm\\c0, ymm\\d0\n\t"
		".endif\n\t"
		".if \\initial\n\t"
		"vpaddd ymm\\c1, ymm\\d1, YMMWORD PTR [%V[k]+32*(\\c1-8)]\n\t"
		".elseif \\c1 == 8\n\t"
		"vpaddd ymm8, ymm\\d1, YMMWORD PTR [%V[work]]\n\t"
		".else\n\t"
		"vpaddd ymm\\c1, ymm\\c1, ymm\\d1\n\t"
		".endif\n\t"
		".if \\initial\n\t"
		"vpaddd ymm\\c2, ymm\\d2, YMMWORD PTR [%V[k]+32*(\\c2-8)]\n\t"
		".elseif \\c2 == 8\n\t"
		"vpaddd ymm8, ymm\\d2, YMMWORD PTR [%V[work]]\n\t"
		".else\n\t"
		"vpaddd ymm\\c2, ymm\\c2, ymm\\d2\n\t"
		".endif\n\t"
		".if \\initial\n\t"
		"vpaddd ymm\\c3, ymm\\d3, YMMWORD PTR [%V[k]+32*(\\c3-8)]\n\t"
		".elseif \\c3 == 8\n\t"
		"vpaddd ymm8, ymm\\d3, YMMWORD PTR [%V[work]]\n\t"
		".else\n\t"
		"vpaddd ymm\\c3, ymm\\c3, ymm\\d3\n\t"
		".endif\n\t"
		"vpxor ymm\\b0, ymm\\b0, ymm\\c0\n\t"
		"vpxor ymm\\b1, ymm\\b1, ymm\\c1\n\t"
		"vpxor ymm\\b2, ymm\\b2, ymm\\c2\n\t"
		"vpxor ymm\\b3, ymm\\b3, ymm\\c3\n\t"
		"vmovdqa YMMWORD PTR [%V[work]], ymm8\n\t"
		"vpsrld ymm8, ymm\\b0, \\shift\n\t"
		"vpslld ymm\\b0, ymm\\b0, 32-\\shift\n\t"
		"vpor ymm\\b0, ymm\\b0, ymm8\n\t"
		"vpsrld ymm8, ymm\\b1, \\shift\n\t"
		"vpslld ymm\\b1, ymm\\b1, 32-\\shift\n\t"
		"vpor ymm\\b1, ymm\\b1, ymm8\n\t"
		"vpsrld ymm8, ymm\\b2, \\shift\n\t"
		"vpslld ymm\\b2, ymm\\b2, 32-\\shift\n\t"
		"vpor ymm\\b2, ymm\\b2, ymm8\n\t"
		"vpsrld ymm8, ymm\\b3, \\shift\n\t"
		"vpslld ymm\\b3, ymm\\b3, 32-\\shift\n\t"
		"vpor ymm\\b3, ymm\\b3, ymm8\n\t"
		".endm\n\t"
		"vpbroadcastd ymm0, DWORD PTR [%V[work]+%c[key]+4*0]\n\t"
		"vpbroadcastd ymm1, DWORD PTR [%V[work]+%c[key]+4*1]\n\t"
		"vpbroadcastd ymm2, DWORD PTR [%V[work]+%c[key]+4*2]\n\t"
		"vpbroadcastd ymm3, DWORD PTR [%V[work]+%c[key]+4*3]\n\t"
		"vpbroadcastd ymm4, DWORD PTR [%V[work]+%c[key]+4*4]\n\t"
		"vpbroadcastd ymm5, DWORD PTR [%V[work]+%c[key]+4*5]\n\t"
		"vpbroadcastd ymm6, DWORD PTR [%V[work]+%c[key]+4*6]\n\t"
		"vpbroadcastd ymm7, DWORD PTR [%V[work]+%c[key]+4*7]\n\t"
		"test %V[list], %V[list]\n\t"
		"jz .Lpacked_%=\n\t"
		"mov r8, QWORD PTR [%V[list]+8*0]\n\t"
		"mov r9, QWORD PTR [%V[list]+8*1]\n\t"
		"mov r10, QWORD PTR [%V[list]+8*2]\n\t"
		"mov r11, QWORD PTR [%V[list]+8*3]\n\t"
		"mov r12, QWORD PTR [%V[list]+8*4]\n\t"
		"mov r13, QWORD PTR [%V[list]+8*5]\n\t"
		"mov r14, QWORD PTR [%V[list]+8*6]\n\t"
		"mov r15, QWORD PTR [%V[list]+8*7]\n\t"
		"xor %V[ofs], %V[ofs]\n\t"
		"mov %V[list], QWORD PTR [%V[work]+.Lctrl_%=]\n\t"
		".p2align 6\n\t"
		".Lblock_%=:\n\t"
		"cmp %V[ofs], QWORD PTR [%V[work]+.Lctrl_%=+24]\n\t"
		"cmove %V[list], QWORD PTR [%V[work]+.Lctrl_%=+16]\n\t"
		"fio_load_%= 0\n\t"
		"fio_load_%= 16\n\t"
		"fio_load_%= 32\n\t"
		"fio_load_%= 48\n\t"
		".Lmessage_%=:\n\t"
		"vmovq xmm15, %V[list]\n\t"
		"vpbroadcastd ymm15, xmm15\n\t"
		"lea %V[list], [%V[ofs]+128]\n\t"
		"cmp %V[list], QWORD PTR [%V[work]+.Lctrl_%=+24]\n\t"
		"ja .Lready_%=\n\t"
		"prefetcht0 [r8+%V[list]]\n\t"
		"prefetcht0 [r9+%V[list]]\n\t"
		"prefetcht0 [r10+%V[list]]\n\t"
		"prefetcht0 [r11+%V[list]]\n\t"
		"prefetcht0 [r12+%V[list]]\n\t"
		"prefetcht0 [r13+%V[list]]\n\t"
		"prefetcht0 [r14+%V[list]]\n\t"
		"prefetcht0 [r15+%V[list]]\n\t"
		".Lready_%=:\n\t"
#define FAST_IO_B3_WORDS(M) M(0) M(1) M(2) M(3) M(4) M(5) M(6) M(7) M(8) M(9) M(10) M(11) M(12) M(13) M(14) M(15)
#define FAST_IO_B3_WORD_INIT(I) ".set .Lword" #I "_%=," #I "\n\t"
		FAST_IO_B3_WORDS(FAST_IO_B3_WORD_INIT)
#undef FAST_IO_B3_WORD_INIT
		".set .Linitial_%=,1\n\t"
		// Emit two column halves and two diagonal halves per round.
		".rept 7\n\t"
		"fio_g_%= .Linitial_%=,4,5,6,7,8,9,10,11,12,13,14,15,.Lword0_%=,.Lword2_%=,.Lword4_%=,.Lword6_%=,0,12\n\t"
		"fio_g_%= 0,4,5,6,7,8,9,10,11,12,13,14,15,.Lword1_%=,.Lword3_%=,.Lword5_%=,.Lword7_%=,1,7\n\t"
		"fio_g_%= 0,5,6,7,4,10,11,8,9,15,12,13,14,.Lword8_%=,.Lword10_%=,.Lword12_%=,.Lword14_%=,0,12\n\t"
		"fio_g_%= 0,5,6,7,4,10,11,8,9,15,12,13,14,.Lword9_%=,.Lword11_%=,.Lword13_%=,.Lword15_%=,1,7\n\t"
#define FAST_IO_B3_WORD_SAVE(I) ".set .Lprior" #I "_%=,.Lword" #I "_%=\n\t"
		FAST_IO_B3_WORDS(FAST_IO_B3_WORD_SAVE)
#undef FAST_IO_B3_WORD_SAVE
#define FAST_IO_B3_WORD_NEXT(I) ".set .Lword" #I "_%=,.Lprior%c[p" #I "]_%=\n\t"
		FAST_IO_B3_WORDS(FAST_IO_B3_WORD_NEXT)
#undef FAST_IO_B3_WORD_NEXT
		".set .Linitial_%=,0\n\t"
		".endr\n\t"
		"vpxor ymm0, ymm0, YMMWORD PTR [%V[work]]\n\t"
		"vpxor ymm1, ymm1, ymm9\n\t"
		"vpxor ymm2, ymm2, ymm10\n\t"
		"vpxor ymm3, ymm3, ymm11\n\t"
		"vpxor ymm4, ymm4, ymm12\n\t"
		"vpxor ymm5, ymm5, ymm13\n\t"
		"vpxor ymm6, ymm6, ymm14\n\t"
		"vpxor ymm7, ymm7, ymm15\n\t"
		"add %V[ofs], 64\n\t"
		"mov %V[list], QWORD PTR [%V[work]+.Lctrl_%=+8]\n\t"
		"cmp %V[ofs], QWORD PTR [%V[work]+.Lctrl_%=+24]\n\t"
		"jbe .Lblock_%=\n\t"
		"jmp .Lstore_%=\n\t"
		".Lpacked_%=:\n\t"
		"xor %V[ofs], %V[ofs]\n\t"
		"mov %V[list], QWORD PTR [%V[work]+.Lctrl_%=]\n\t"
		"jmp .Lmessage_%=\n\t"
		".Lstore_%=:\n\t"
		"mov %V[list], QWORD PTR [%V[work]+%c[destination]]\n\t"
		"vmovdqa YMMWORD PTR [%V[list]+32*0], ymm0\n\t"
		"vmovdqa YMMWORD PTR [%V[list]+32*1], ymm1\n\t"
		"vmovdqa YMMWORD PTR [%V[list]+32*2], ymm2\n\t"
		"vmovdqa YMMWORD PTR [%V[list]+32*3], ymm3\n\t"
		"vmovdqa YMMWORD PTR [%V[list]+32*4], ymm4\n\t"
		"vmovdqa YMMWORD PTR [%V[list]+32*5], ymm5\n\t"
		"vmovdqa YMMWORD PTR [%V[list]+32*6], ymm6\n\t"
		"vmovdqa YMMWORD PTR [%V[list]+32*7], ymm7\n\t"
		".purgem fio_add_word_%=\n\t"
		".purgem fio_store_word_%=\n\t"
		".purgem fio_load_%=\n\t"
		".purgem fio_g_%=\n\t"
		"{.att_syntax prefix|.intel_syntax noprefix}"
		: [list] "+&r"(list), [ofs] "=&r"(offset)
		: [work] "r"(&work.spill), [k] "r"(&blake3_eight_constants),
		  [left] "r"(work.message + 4u), [right] "r"(work.message + 12u),
		  [key] "i"(static_cast<::std::ptrdiff_t>(__builtin_offsetof(blake3_avx2_workspace, key)) - spill),
		  [destination] "i"(static_cast<::std::ptrdiff_t>(__builtin_offsetof(blake3_avx2_workspace, destination)) - spill),
		  [counter_low] "i"(static_cast<::std::ptrdiff_t>(__builtin_offsetof(blake3_avx2_workspace, counter_low)) - spill),
		  [counter_high] "i"(static_cast<::std::ptrdiff_t>(__builtin_offsetof(blake3_avx2_workspace, counter_high)) - spill),
		  [control] "i"(static_cast<::std::ptrdiff_t>(__builtin_offsetof(blake3_avx2_workspace, first_flags)) - spill)
#define FAST_IO_B3_WORD_OPERAND(I) , [p##I] "i"(blake3_schedule[1][I])
		  FAST_IO_B3_WORDS(FAST_IO_B3_WORD_OPERAND)
#undef FAST_IO_B3_WORD_OPERAND
		: "cc", "memory", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15",
		  "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7",
		  "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
#undef FAST_IO_B3_WORDS
}

/** @brief Returns eight leaf chaining values in chunk order for a streaming tail. */
inline void blake3_avx2_eight(::std::byte const *const (&inputs)[8],
	blake3_cv const &key, ::std::uint64_t counter, ::std::uint32_t flags, blake3_cv *out) noexcept
{
	blake3_avx2_workspace work;
	alignas(32) blake_u32x8 chaining[8];
	blake3_avx2_init<false>(work, key, counter, flags, chaining);
	blake3_avx2_eight_words(work, inputs);
	blake3_transpose(chaining);
	for (unsigned i{}; i != 8u; ++i)
	{
		::fast_io::details::my_memcpy(out[i].lane, chaining + i, sizeof(blake3_cv));
	}
}
