#pragma once

/**
 * @file isa_persist_crc32c.h
 * @brief Freestanding Multi-ISA Persistent-Memory Cacheline Clean + Store Persistence Fence
 *        and LevelDB/RocksDB CRC32C Masking (backed by unified `intrinsics/crc32.h`).
 */

#if defined(__linux__) && defined(__aarch64__) && (!defined(__STDC_HOSTED__) || __STDC_HOSTED__ == 1) && \
	__has_include(<sys/auxv.h>)
#include <sys/auxv.h>
#define FAST_IO_TX_HAS_LINUX_AARCH64_AUXV 1
#endif

namespace fast_io::details::tx_isa
{

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))

inline void x86_cpuid_leaf7(::std::uint_least32_t &ebx_out, ::std::uint_least32_t &ecx_out) noexcept
{
	::std::uint_least32_t eax{}, ebx{}, ecx{}, edx{};
#if defined(__x86_64__)
	__asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0u), "c"(0u));
	if (eax < 7u)
	{
		ebx_out = 0u;
		ecx_out = 0u;
		return;
	}
	__asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(7u), "c"(0u));
#else
	__asm__ __volatile__("xchgl %%ebx, %1\n\tcpuid\n\txchgl %%ebx, %1"
						 : "=a"(eax), "=&r"(ebx), "=c"(ecx), "=d"(edx)
						 : "a"(0u), "c"(0u));
	if (eax < 7u)
	{
		ebx_out = 0u;
		ecx_out = 0u;
		return;
	}
	__asm__ __volatile__("xchgl %%ebx, %1\n\tcpuid\n\txchgl %%ebx, %1"
						 : "=a"(eax), "=&r"(ebx), "=c"(ecx), "=d"(edx)
						 : "a"(7u), "c"(0u));
#endif
	ebx_out = ebx;
	ecx_out = ecx;
}

inline void x86_flush_range_clwb(::std::byte const *p, ::std::size_t n) noexcept
{
	constexpr ::std::size_t line_sz{64u};
	auto const start{reinterpret_cast<::std::uintptr_t>(p) & ~(line_sz - 1u)};
	auto const end{reinterpret_cast<::std::uintptr_t>(p) + n};
	for (::std::uintptr_t cur{start}; cur < end; cur += line_sz)
	{
		__asm__ __volatile__("clwb (%0)" : : "r"(reinterpret_cast<void const *>(cur)) : "memory");
	}
}

inline void x86_flush_range_clflushopt(::std::byte const *p,
									   ::std::size_t n) noexcept
{
	constexpr ::std::size_t line_sz{64u};
	auto const start{reinterpret_cast<::std::uintptr_t>(p) & ~(line_sz - 1u)};
	auto const end{reinterpret_cast<::std::uintptr_t>(p) + n};
	for (::std::uintptr_t cur{start}; cur < end; cur += line_sz)
	{
		__asm__ __volatile__("clflushopt (%0)" : : "r"(reinterpret_cast<void const *>(cur)) : "memory");
	}
}

inline void x86_flush_range_clflush(::std::byte const *p, ::std::size_t n) noexcept
{
	constexpr ::std::size_t line_sz{64u};
	auto const start{reinterpret_cast<::std::uintptr_t>(p) & ~(line_sz - 1u)};
	auto const end{reinterpret_cast<::std::uintptr_t>(p) + n};
	for (::std::uintptr_t cur{start}; cur < end; cur += line_sz)
	{
		__asm__ __volatile__("clflush (%0)" : : "r"(reinterpret_cast<void const *>(cur)) : "memory");
	}
}

inline void x86_sfence() noexcept
{
	__asm__ __volatile__("sfence" : : : "memory");
}

[[nodiscard]] inline ::fast_io::tx::persist_isa_kind detect_x86_persist_isa() noexcept
{
#if defined(__CLWB__)
	return ::fast_io::tx::persist_isa_kind::x86_clwb;
#else
	static ::fast_io::tx::persist_isa_kind const cached{[]() noexcept {
		::std::uint_least32_t ebx{}, ecx{};
		x86_cpuid_leaf7(ebx, ecx);
		if ((ebx & (1u << 24u)) != 0u)
		{
			return ::fast_io::tx::persist_isa_kind::x86_clwb;
		}
		if ((ebx & (1u << 23u)) != 0u)
		{
			return ::fast_io::tx::persist_isa_kind::x86_clflushopt;
		}
		return ::fast_io::tx::persist_isa_kind::x86_clflush;
	}()};
	return cached;
#endif
}

#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))

[[nodiscard]] inline ::std::size_t arm64_dcache_line_bytes() noexcept
{
	::std::uint_least64_t ctr{};
	__asm__ __volatile__("mrs %0, ctr_el0" : "=r"(ctr));
	::std::size_t const shift{static_cast<::std::size_t>((ctr >> 16u) & 0xFu)};
	::std::size_t const bytes{static_cast<::std::size_t>(4u) << shift};
	return (bytes >= 16u && bytes <= 512u) ? bytes : 64u;
}

__attribute__((__target__("arch=armv8.2-a"))) inline void arm64_flush_range_cvap(::std::byte const *p, ::std::size_t n,
																				 ::std::size_t line_sz) noexcept
{
	auto const start{reinterpret_cast<::std::uintptr_t>(p) & ~(line_sz - 1u)};
	auto const end{reinterpret_cast<::std::uintptr_t>(p) + n};
	for (::std::uintptr_t cur{start}; cur < end; cur += line_sz)
	{
		__asm__ __volatile__("dc cvap, %0" : : "r"(cur) : "memory");
	}
}

inline void arm64_flush_range_cvac(::std::byte const *p, ::std::size_t n, ::std::size_t line_sz) noexcept
{
	auto const start{reinterpret_cast<::std::uintptr_t>(p) & ~(line_sz - 1u)};
	auto const end{reinterpret_cast<::std::uintptr_t>(p) + n};
	for (::std::uintptr_t cur{start}; cur < end; cur += line_sz)
	{
		__asm__ __volatile__("dc cvac, %0" : : "r"(cur) : "memory");
	}
}

inline void arm64_dsb_ish() noexcept
{
	__asm__ __volatile__("dsb ish" : : : "memory");
}

[[nodiscard]] inline ::fast_io::tx::persist_isa_kind detect_arm64_persist_isa() noexcept
{
#if defined(__ARM_FEATURE_PAUTH) || defined(__ARM_ARCH_8_2A__) || (defined(__ARM_ARCH) && __ARM_ARCH >= 802)
	return ::fast_io::tx::persist_isa_kind::arm64_dc_cvap;
#elif defined(FAST_IO_TX_HAS_LINUX_AARCH64_AUXV)
	static ::fast_io::tx::persist_isa_kind const cached{[]() noexcept {
		unsigned long const hwcap{::getauxval(AT_HWCAP)};
		if ((hwcap & (1UL << 16u)) != 0UL)
		{
			return ::fast_io::tx::persist_isa_kind::arm64_dc_cvap;
		}
		return ::fast_io::tx::persist_isa_kind::arm64_dc_cvac;
	}()};
	return cached;
#else
	return ::fast_io::tx::persist_isa_kind::arm64_dc_cvac;
#endif
}

#endif

[[nodiscard]] inline ::fast_io::tx::persist_isa_kind active_persist_isa() noexcept
{
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
	return detect_x86_persist_isa();
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_IX86))
	return ::fast_io::tx::persist_isa_kind::x86_clflush;
#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
	return detect_arm64_persist_isa();
#elif defined(__riscv_zicbom)
	return ::fast_io::tx::persist_isa_kind::riscv_zicbom;
#elif defined(__powerpc64__) && (defined(__GNUC__) || defined(__clang__))
	return ::fast_io::tx::persist_isa_kind::ppc_dcbst;
#else
	return ::fast_io::tx::persist_isa_kind::generic_fence;
#endif
}

inline constexpr void isa_memory_persist_fence() noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		return;
	}
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
	x86_sfence();
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_IX86))
	_mm_sfence();
#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
	arm64_dsb_ish();
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_ARM64) || defined(_M_ARM64EC))
	__dmb(0xBu);
#elif defined(__riscv) && (defined(__GNUC__) || defined(__clang__))
	__asm__ __volatile__("fence rw, rw" : : : "memory");
#elif defined(__loongarch__) && (defined(__GNUC__) || defined(__clang__))
	__asm__ __volatile__("dbar 0" : : : "memory");
#elif defined(__powerpc64__) && (defined(__GNUC__) || defined(__clang__))
	__asm__ __volatile__("sync" : : : "memory");
#elif defined(__GNUC__) || defined(__clang__)
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

inline constexpr void isa_flush_cachelines_nofence(void const *ptr, ::std::size_t bytes) noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		return;
	}
	if (ptr == nullptr || bytes == 0u)
	{
		return;
	}
	auto const *const bptr{static_cast<::std::byte const *>(ptr)};
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__))
#if defined(__CLWB__)
	x86_flush_range_clwb(bptr, bytes);
#elif defined(__CLFLUSHOPT__)
	if (detect_x86_persist_isa() == ::fast_io::tx::persist_isa_kind::x86_clwb)
	{
		x86_flush_range_clwb(bptr, bytes);
	}
	else
	{
		x86_flush_range_clflushopt(bptr, bytes);
	}
#else
	switch (detect_x86_persist_isa())
	{
	case ::fast_io::tx::persist_isa_kind::x86_clwb:
		x86_flush_range_clwb(bptr, bytes);
		break;
	case ::fast_io::tx::persist_isa_kind::x86_clflushopt:
		x86_flush_range_clflushopt(bptr, bytes);
		break;
	default:
		x86_flush_range_clflush(bptr, bytes);
		break;
	}
#endif
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_IX86))
	constexpr ::std::size_t line_sz{64u};
	auto const start{reinterpret_cast<::std::uintptr_t>(bptr) & ~(line_sz - 1u)};
	auto const end{reinterpret_cast<::std::uintptr_t>(bptr) + bytes};
	for (::std::uintptr_t cur{start}; cur < end; cur += line_sz)
	{
		_mm_clflush(reinterpret_cast<void const *>(cur));
	}
#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
	::std::size_t const line_sz{arm64_dcache_line_bytes()};
	if (detect_arm64_persist_isa() == ::fast_io::tx::persist_isa_kind::arm64_dc_cvap)
	{
		arm64_flush_range_cvap(bptr, bytes, line_sz);
	}
	else
	{
		arm64_flush_range_cvac(bptr, bytes, line_sz);
	}
#elif defined(__riscv_zicbom) && (defined(__GNUC__) || defined(__clang__))
	constexpr ::std::size_t line_sz{64u};
	auto const start{reinterpret_cast<::std::uintptr_t>(bptr) & ~(line_sz - 1u)};
	auto const end{reinterpret_cast<::std::uintptr_t>(bptr) + bytes};
	for (::std::uintptr_t cur{start}; cur < end; cur += line_sz)
	{
		__asm__ __volatile__("cbo.clean 0(%0)" : : "r"(cur) : "memory");
	}
#elif defined(__powerpc64__) && (defined(__GNUC__) || defined(__clang__))
	constexpr ::std::size_t line_sz{128u};
	auto const start{reinterpret_cast<::std::uintptr_t>(bptr) & ~(line_sz - 1u)};
	auto const end{reinterpret_cast<::std::uintptr_t>(bptr) + bytes};
	for (::std::uintptr_t cur{start}; cur < end; cur += line_sz)
	{
		__asm__ __volatile__("dcbst 0, %0" : : "r"(cur) : "memory");
	}
#else
	(void)bptr;
#endif
}

inline constexpr void isa_persist_memory(void const *ptr, ::std::size_t bytes) noexcept
{
	isa_flush_cachelines_nofence(ptr, bytes);
	isa_memory_persist_fence();
}

template <typename ByteLike>
[[nodiscard]] inline constexpr ::std::uint_least32_t
crc32c_extend(::std::uint_least32_t prev_crc, ByteLike const *data, ::std::size_t len) noexcept
{
	return ::fast_io::details::crc32_kernels::crc32_extend<::fast_io::details::crc32_option::crc32c>(
		prev_crc, data, len);
}

template <typename ByteLike>
[[nodiscard]] inline constexpr ::std::uint_least32_t crc32c_compute(ByteLike const *data, ::std::size_t len) noexcept
{
	return ::fast_io::details::crc32_kernels::crc32_compute<::fast_io::details::crc32_option::crc32c>(data, len);
}

[[nodiscard]] inline constexpr ::std::uint_least32_t mask_crc32c(::std::uint_least32_t crc) noexcept
{
	return ((crc >> 15u) | (crc << 17u)) + 0xa282ead8u;
}

[[nodiscard]] inline constexpr ::std::uint_least32_t unmask_crc32c(::std::uint_least32_t masked) noexcept
{
	::std::uint_least32_t const rot{masked - 0xa282ead8u};
	return ((rot >> 17u) | (rot << 15u));
}

} // namespace fast_io::details::tx_isa

#undef FAST_IO_TX_HAS_LINUX_AARCH64_AUXV
