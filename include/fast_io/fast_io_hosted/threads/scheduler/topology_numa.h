#pragma once

#if !defined(__AVR__) && !defined(__MSDOS__) && !defined(__DJGPP__) && !defined(__pdp11__) && \
	!(defined(__wasi__) && !defined(_REENTRANT)) &&                                           \
	!(defined(__NEWLIB__) && !defined(__CYGWIN__)) &&                                         \
	!defined(__SINGLE_THREAD__) && !defined(FAST_IO_SINGLE_THREAD) &&                         \
	(!defined(__STDCPP_THREADS__) || __STDCPP_THREADS__ != 0) && __has_include(<atomic>)
#include <atomic>
#define FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER 1
#endif

#if defined(FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER) && (!defined(_WIN32) || defined(__CYGWIN__) || defined(__WINE__)) && \
	!defined(__wasi__) && __has_include(<pthread.h>)
#include <pthread.h>
#include <unistd.h>
#if (defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__)) && \
	__has_include(<sys/sysctl.h>)
#include <sys/types.h>
#include <sys/sysctl.h>
#endif
#endif

namespace fast_io
{

namespace details::scheduler_os
{

inline void set_p_core_bit(cache_numa_topology_info &info, ::std::size_t cpu_id) noexcept
{
	if (cpu_id < 128u)
	{
		info.p_core_mask[cpu_id >> 6u] |= (static_cast<::std::uint_least64_t>(1u) << (cpu_id & 63u));
	}
}

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
inline void x86_cpuid_leaf(::std::uint_least32_t leaf, ::std::uint_least32_t subleaf, ::std::uint_least32_t regs[4]) noexcept
{
#if defined(_MSC_VER) && !defined(__clang__)
	int tmp[4]{};
	__cpuidex(tmp, static_cast<int>(leaf), static_cast<int>(subleaf));
	for (int i{}; i != 4; ++i)
	{
		regs[i] = static_cast<::std::uint_least32_t>(tmp[i]);
	}
#elif defined(__i386__) && defined(__PIC__)
	__asm__ __volatile__(
		"xchgl %%ebx, %k1\n\t"
		"cpuid\n\t"
		"xchgl %%ebx, %k1"
		: "=a"(regs[0]), "=&r"(regs[1]), "=c"(regs[2]), "=d"(regs[3])
		: "0"(leaf), "2"(subleaf));
#else
	__asm__ __volatile__(
		"cpuid"
		: "=a"(regs[0]), "=b"(regs[1]), "=c"(regs[2]), "=d"(regs[3])
		: "0"(leaf), "2"(subleaf));
#endif
}

inline ::std::uint_least64_t x86_read_xcr0() noexcept
{
#if defined(_MSC_VER) && !defined(__clang__)
	return static_cast<::std::uint_least64_t>(_xgetbv(0));
#else
	::std::uint_least32_t eax{}, edx{};
	__asm__ __volatile__(".byte 0x0f, 0x01, 0xd0" : "=a"(eax), "=d"(edx) : "c"(0));
	return (static_cast<::std::uint_least64_t>(edx) << 32u) | static_cast<::std::uint_least64_t>(eax);
#endif
}

inline void probe_x86_isa_and_cpuid_fallback(cache_numa_topology_info &info, bool need_cache_fallback) noexcept
{
	::std::uint_least32_t r0[4]{};
	x86_cpuid_leaf(0u, 0u, r0);
	::std::uint_least32_t const max_leaf{r0[0]};
	if (max_leaf >= 7u)
	{
		::std::uint_least32_t r1[4]{};
		x86_cpuid_leaf(1u, 0u, r1);
		bool const has_osxsave{((r1[2] >> 27u) & 1u) != 0u};
		::std::uint_least64_t const xcr0{has_osxsave ? x86_read_xcr0() : 0u};
		::std::uint_least32_t r7[4]{};
		x86_cpuid_leaf(7u, 0u, r7);
		if ((xcr0 & 0x6u) == 0x6u && ((r7[1] >> 5u) & 1u) != 0u)
		{
			info.has_avx2 = true;
		}
		constexpr ::std::uint_least32_t avx512_need{(1u << 16u) | (1u << 17u) | (1u << 30u) | (1u << 31u)};
		if ((xcr0 & 0xE6u) == 0xE6u && (r7[1] & avx512_need) == avx512_need)
		{
			info.has_avx512 = true;
		}
		// Hardware CPUID.(07h,0):EDX[15] Hybrid flag fallback when OS topology table is unavailable
		if (!info.has_asymmetric_cores && ((r7[3] >> 15u) & 1u) != 0u && max_leaf >= 0x1Au)
		{
			info.has_asymmetric_cores = true;
		}
	}
	if (need_cache_fallback && max_leaf >= 4u)
	{
		for (::std::uint_least32_t sub{}; sub < 8u; ++sub)
		{
			::std::uint_least32_t rc[4]{};
			x86_cpuid_leaf(4u, sub, rc);
			::std::uint_least32_t const ctype{rc[0] & 0x1Fu};
			if (ctype == 0u)
			{
				break;
			}
			::std::uint_least32_t const level{(rc[0] >> 5u) & 0x7u};
			::std::size_t const line_sz{static_cast<::std::size_t>((rc[1] & 0xFFFu) + 1u)};
			::std::size_t const part{static_cast<::std::size_t>(((rc[1] >> 12u) & 0x3FFu) + 1u)};
			::std::size_t const ways{static_cast<::std::size_t>(((rc[1] >> 22u) & 0x3FFu) + 1u)};
			::std::size_t const sets{static_cast<::std::size_t>(rc[2] + 1u)};
			::std::size_t const bytes{line_sz * part * ways * sets};
			if (line_sz >= 32u && line_sz <= 256u)
			{
				info.cacheline_bytes = line_sz;
			}
			if (level == 1u && (ctype == 1u || ctype == 3u) && bytes != 0u)
			{
				info.l1d_bytes = bytes;
			}
			else if (level == 2u && bytes > info.l2_bytes)
			{
				info.l2_bytes = bytes;
			}
			else if (level == 3u && bytes > info.l3_bytes)
			{
				info.l3_bytes = bytes;
			}
		}
	}
}
#endif

#if defined(__aarch64__) && !defined(_MSC_VER)
inline void probe_aarch64_cache_registers(cache_numa_topology_info &info) noexcept
{
	info.has_neon = true;
	::std::uint_least64_t dczid{};
#if !defined(__APPLE__)
	::std::uint_least64_t ctr{};
	__asm__ __volatile__("mrs %0, ctr_el0" : "=r"(ctr));
	::std::size_t const dline{4u << static_cast<unsigned>((ctr >> 16u) & 0xFu)};
	if (dline >= 64u && dline <= 256u)
	{
		info.cacheline_bytes = dline;
		if (info.destructive_interference_bytes < dline)
		{
			info.destructive_interference_bytes = dline;
		}
	}
#endif
	__asm__ __volatile__("mrs %0, dczid_el0" : "=r"(dczid));
	if ((dczid & 0x10u) == 0u)
	{
		::std::size_t const zva_bytes{4u << static_cast<unsigned>(dczid & 0xFu)};
		if (zva_bytes >= 32u && zva_bytes <= 256u)
		{
			info.aarch64_dczva_bytes = zva_bytes;
		}
	}
}
#endif

#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
inline void parse_win_logical_processor_info_ex(
	::std::byte const *buf, ::std::size_t total_bytes, cache_numa_topology_info &info) noexcept
{
	struct win_group_affinity
	{
		::std::size_t mask;
		::std::uint_least16_t group;
		::std::uint_least16_t reserved[3];
	};
	struct core_entry
	{
		::std::size_t mask;
		::std::uint_least16_t group;
		unsigned char eff_class;
	};
	core_entry cores[256]{};
	::std::size_t core_cnt{};
	unsigned char min_eff{0xFFu};
	unsigned char max_eff{0u};
	::std::size_t total_logical{};
	::std::size_t max_smt{1u};
	::std::size_t numa_cnt{};
	::std::size_t l3_cnt{};
	::std::size_t max_l2{};
	::std::size_t max_l3{};
	::std::size_t max_l1d{};

	::std::size_t off{};
	while (off + 8u <= total_bytes)
	{
		::std::uint_least32_t rel{};
		::std::uint_least32_t rec_sz{};
		__builtin_memcpy(__builtin_addressof(rel), buf + off, 4u);
		__builtin_memcpy(__builtin_addressof(rec_sz), buf + off + 4u, 4u);
		if (rec_sz < 8u || off + rec_sz > total_bytes)
		{
			break;
		}
		if (rel == 0u && rec_sz >= 32u + sizeof(win_group_affinity)) // RelationProcessorCore
		{
			unsigned char const eff{static_cast<unsigned char>(buf[off + 9u])};
			::std::uint_least16_t grp_cnt{};
			__builtin_memcpy(__builtin_addressof(grp_cnt), buf + off + 30u, 2u);
			if (grp_cnt == 0u)
			{
				grp_cnt = 1u;
			}
			win_group_affinity ga{};
			__builtin_memcpy(__builtin_addressof(ga), buf + off + 32u, sizeof(ga));
			::std::size_t const threads_in_core{
				static_cast<::std::size_t>(::std::popcount(static_cast<::std::size_t>(ga.mask)))};
			if (threads_in_core > max_smt)
			{
				max_smt = threads_in_core;
			}
			total_logical += (threads_in_core != 0u ? threads_in_core : 1u);
			if (eff < min_eff)
			{
				min_eff = eff;
			}
			if (eff > max_eff)
			{
				max_eff = eff;
			}
			if (core_cnt < 256u)
			{
				cores[core_cnt++] = {ga.mask, ga.group, eff};
			}
		}
		else if (rel == 1u || rel == 6u) // RelationNumaNode / RelationNumaNodeEx
		{
			++numa_cnt;
		}
		else if (rel == 2u && rec_sz >= 20u) // RelationCache
		{
			unsigned char const level{static_cast<unsigned char>(buf[off + 8u])};
			::std::uint_least16_t line_sz{};
			::std::uint_least32_t cache_sz{};
			::std::uint_least32_t cache_type{};
			__builtin_memcpy(__builtin_addressof(line_sz), buf + off + 10u, 2u);
			__builtin_memcpy(__builtin_addressof(cache_sz), buf + off + 12u, 4u);
			__builtin_memcpy(__builtin_addressof(cache_type), buf + off + 16u, 4u);
			if (line_sz >= 32u && line_sz <= 512u)
			{
				info.cacheline_bytes = static_cast<::std::size_t>(line_sz);
			}
			if (level == 1u && (cache_type == 0u || cache_type == 2u) && cache_sz > max_l1d)
			{
				max_l1d = static_cast<::std::size_t>(cache_sz);
			}
			else if (level == 2u && (cache_type == 0u || cache_type == 2u) && cache_sz > max_l2)
			{
				max_l2 = static_cast<::std::size_t>(cache_sz);
			}
			else if (level == 3u)
			{
				++l3_cnt;
				if (cache_sz > max_l3)
				{
					max_l3 = static_cast<::std::size_t>(cache_sz);
				}
			}
		}
		off += rec_sz;
	}

	if (core_cnt != 0u)
	{
		info.physical_cores = core_cnt;
		if (total_logical != 0u)
		{
			info.logical_cpus = total_logical;
		}
		info.smt_degree = max_smt;
		if (max_eff > min_eff)
		{
			info.has_asymmetric_cores = true;
			::std::size_t p_thr{};
			::std::size_t e_thr{};
			for (::std::size_t i{}; i != core_cnt; ++i)
			{
				::std::size_t const cnt{static_cast<::std::size_t>(::std::popcount(cores[i].mask))};
				if (cores[i].eff_class == max_eff)
				{
					p_thr += cnt;
					if (cores[i].group == 0u)
					{
						info.p_core_mask[0] |= static_cast<::std::uint_least64_t>(cores[i].mask);
					}
					else if (cores[i].group == 1u)
					{
						info.p_core_mask[1] |= static_cast<::std::uint_least64_t>(cores[i].mask);
					}
				}
				else
				{
					e_thr += cnt;
				}
			}
			info.p_core_threads = p_thr;
			info.e_core_threads = e_thr;
		}
		else
		{
			info.p_core_threads = info.logical_cpus;
			for (::std::size_t c{}; c < info.logical_cpus && c < 128u; ++c)
			{
				set_p_core_bit(info, c);
			}
		}
	}
	if (numa_cnt >= 1u && numa_cnt <= 128u)
	{
		info.numa_nodes = numa_cnt;
	}
	if (max_l1d != 0u)
	{
		info.l1d_bytes = max_l1d;
	}
	if (max_l2 != 0u)
	{
		info.l2_bytes = max_l2;
	}
	if (max_l3 != 0u)
	{
		info.l3_bytes = max_l3;
	}
	if (l3_cnt >= 1u)
	{
		info.l3_clusters = l3_cnt;
	}
}

inline bool query_win_topology_nt_or_win32(cache_numa_topology_info &info) noexcept
{
	alignas(16)::std::byte stack_buf[16384];
#if !defined(_WIN32_WINDOWS)
	// 1. NTAPI Priority: `NtQuerySystemInformation(SystemLogicalProcessorInformationEx = 107)`!
	constexpr auto info_class{static_cast<::fast_io::win32::nt::system_information_class>(107u)};
	::std::uint_least32_t ret_len{static_cast<::std::uint_least32_t>(sizeof(stack_buf))};
	::std::uint_least32_t st{::fast_io::win32::nt::nt_query_system_information<false>(
		info_class, stack_buf, ret_len, __builtin_addressof(ret_len))};
	if (st == 0u && ret_len >= 8u)
	{
		parse_win_logical_processor_info_ex(stack_buf, static_cast<::std::size_t>(ret_len), info);
		return true;
	}
	if (ret_len > sizeof(stack_buf) && ret_len <= (1024u * 1024u))
	{
		auto *dyn{static_cast<::std::byte *>(__builtin_malloc(ret_len))};
		if (dyn != nullptr)
		{
			::std::uint_least32_t dyn_ret{ret_len};
			st = ::fast_io::win32::nt::nt_query_system_information<false>(
				info_class, dyn, dyn_ret, __builtin_addressof(dyn_ret));
			if (st == 0u && dyn_ret >= 8u)
			{
				parse_win_logical_processor_info_ex(dyn, static_cast<::std::size_t>(dyn_ret), info);
				__builtin_free(dyn);
				return true;
			}
			__builtin_free(dyn);
		}
	}
#endif
	// 2. Win32 Subsystem Fallback: `GetLogicalProcessorInformationEx(RelationAll = 0xFFFF)`!
	using get_lpi_ex_fn = int(FAST_IO_WINSTDCALL *)(int, void *, ::std::uint_least32_t *) noexcept;
#if !defined(_WIN32_WINDOWS)
	void *k32{::fast_io::win32::GetModuleHandleW(u"kernel32.dll")};
#else
	void *k32{::fast_io::win32::GetModuleHandleA("kernel32.dll")};
#endif
	if (k32 != nullptr)
	{
		auto const fn{reinterpret_cast<get_lpi_ex_fn>(
			::fast_io::win32::GetProcAddress(k32, "GetLogicalProcessorInformationEx"))};
		if (fn != nullptr)
		{
			::std::uint_least32_t len{static_cast<::std::uint_least32_t>(sizeof(stack_buf))};
			if (fn(0xFFFF, stack_buf, __builtin_addressof(len)) != 0 && len >= 8u)
			{
				parse_win_logical_processor_info_ex(stack_buf, static_cast<::std::size_t>(len), info);
				return true;
			}
			if (len > sizeof(stack_buf) && len <= (1024u * 1024u))
			{
				auto *dyn{static_cast<::std::byte *>(__builtin_malloc(len))};
				if (dyn != nullptr)
				{
					if (fn(0xFFFF, dyn, __builtin_addressof(len)) != 0 && len >= 8u)
					{
						parse_win_logical_processor_info_ex(dyn, static_cast<::std::size_t>(len), info);
						__builtin_free(dyn);
						return true;
					}
					__builtin_free(dyn);
				}
			}
		}
	}
	return false;
}
#endif

#if defined(__linux__)
inline ::std::size_t parse_linux_uint_file(char const *path) noexcept
{
#if defined(__NR_openat) && defined(__NR_read) && defined(__NR_close)
	int const fd{::fast_io::system_call<__NR_openat, int>(-100 /*AT_FDCWD*/, path, 0 /*O_RDONLY*/, 0)};
	if (fd < 0)
	{
		return 0u;
	}
	char buf[32]{};
	auto const n{::fast_io::system_call<__NR_read, ::std::ptrdiff_t>(fd, buf, sizeof(buf) - 1u)};
	::fast_io::system_call<__NR_close, int>(fd);
	if (n <= 0)
	{
		return 0u;
	}
	::std::size_t val{};
	::std::size_t i{};
	while (i < static_cast<::std::size_t>(n) && buf[i] >= '0' && buf[i] <= '9')
	{
		val = val * 10u + static_cast<::std::size_t>(buf[i] - '0');
		++i;
	}
	if (i < static_cast<::std::size_t>(n))
	{
		if (buf[i] == 'K' || buf[i] == 'k')
		{
			val <<= 10u;
		}
		else if (buf[i] == 'M' || buf[i] == 'm')
		{
			val <<= 20u;
		}
	}
	return val;
#else
	(void)path;
	return 0u;
#endif
}

inline ::std::size_t parse_linux_cache_size_file(char const *path) noexcept
{
	return parse_linux_uint_file(path);
}

inline ::std::size_t parse_linux_cpu_list_span_count(
	char const *path, ::std::uint_least64_t *mask_out = nullptr) noexcept
{
#if defined(__NR_openat) && defined(__NR_read) && defined(__NR_close)
	int const fd{::fast_io::system_call<__NR_openat, int>(-100 /*AT_FDCWD*/, path, 0 /*O_RDONLY*/, 0)};
	if (fd < 0)
	{
		return 0u;
	}
	char buf[256]{};
	auto const n{::fast_io::system_call<__NR_read, ::std::ptrdiff_t>(fd, buf, sizeof(buf) - 1u)};
	::fast_io::system_call<__NR_close, int>(fd);
	if (n <= 0)
	{
		return 0u;
	}
	::std::size_t total_cpus{};
	::std::ptrdiff_t i{};
	while (i < n)
	{
		while (i < n && (buf[i] < '0' || buf[i] > '9'))
		{
			++i;
		}
		if (i >= n)
		{
			break;
		}
		::std::size_t lo{};
		while (i < n && buf[i] >= '0' && buf[i] <= '9')
		{
			lo = lo * 10u + static_cast<::std::size_t>(buf[i] - '0');
			++i;
		}
		::std::size_t hi{lo};
		if (i < n && buf[i] == '-')
		{
			++i;
			hi = 0u;
			while (i < n && buf[i] >= '0' && buf[i] <= '9')
			{
				hi = hi * 10u + static_cast<::std::size_t>(buf[i] - '0');
				++i;
			}
		}
		if (hi >= lo)
		{
			total_cpus += (hi - lo + 1u);
			if (mask_out != nullptr)
			{
				for (::std::size_t c{lo}; c <= hi && c < 128u; ++c)
				{
					mask_out[c >> 6u] |= (static_cast<::std::uint_least64_t>(1u) << (c & 63u));
				}
			}
		}
	}
	return total_cpus;
#else
	(void)path;
	(void)mask_out;
	return 0u;
#endif
}

inline ::std::size_t parse_linux_online_max_id(char const *path) noexcept
{
#if defined(__NR_openat) && defined(__NR_read) && defined(__NR_close)
	int const fd{::fast_io::system_call<__NR_openat, int>(-100 /*AT_FDCWD*/, path, 0 /*O_RDONLY*/, 0)};
	if (fd < 0)
	{
		return 1u;
	}
	char buf[64]{};
	auto const n{::fast_io::system_call<__NR_read, ::std::ptrdiff_t>(fd, buf, sizeof(buf) - 1u)};
	::fast_io::system_call<__NR_close, int>(fd);
	if (n <= 0)
	{
		return 1u;
	}
	::std::size_t last_num{};
	bool in_num{};
	::std::size_t cur{};
	for (::std::ptrdiff_t i{}; i < n; ++i)
	{
		char const c{buf[i]};
		if (c >= '0' && c <= '9')
		{
			cur = in_num ? (cur * 10u + static_cast<::std::size_t>(c - '0')) : static_cast<::std::size_t>(c - '0');
			in_num = true;
			last_num = cur;
		}
		else
		{
			in_num = false;
		}
	}
	return last_num + 1u;
#else
	(void)path;
	return 1u;
#endif
}

inline char *append_uint_to_path(char *dst, ::std::size_t v) noexcept
{
	char rev[16]{};
	unsigned len{};
	do
	{
		rev[len++] = static_cast<char>('0' + (v % 10u));
		v /= 10u;
	} while (v != 0u);
	while (len != 0u)
	{
		*dst++ = rev[--len];
	}
	return dst;
}

inline void probe_linux_hybrid_capacity_or_freq(cache_numa_topology_info &info) noexcept
{
	::std::size_t const limit{info.logical_cpus <= 128u ? info.logical_cpus : 128u};
	if (limit <= 1u)
	{
		return;
	}
	::std::size_t metrics[128]{};
	::std::size_t min_m{static_cast<::std::size_t>(-1)};
	::std::size_t max_m{0u};
	::std::size_t valid_cnt{};

	// 1. ARM64 big.LITTLE / DynamIQ / Snapdragon / Apple Asahi `cpu_capacity` (`0..1024`)
	for (::std::size_t c{}; c != limit; ++c)
	{
		char path[64]{"/sys/devices/system/cpu/cpu"};
		char *p{append_uint_to_path(path + 27u, c)};
		__builtin_memcpy(p, "/cpu_capacity", 14u);
		::std::size_t const cap{parse_linux_uint_file(path)};
		if (cap != 0u)
		{
			metrics[c] = cap;
			++valid_cnt;
			if (cap < min_m)
			{
				min_m = cap;
			}
			if (cap > max_m)
			{
				max_m = cap;
			}
		}
	}
	// 2. Fallback: AMD Zen4/Zen4c or Intel/ARM asymmetric `cpufreq/cpuinfo_max_freq` (> 12% spread => hybrid!)
	bool is_freq_metric{false};
	if (valid_cnt < limit || max_m == min_m)
	{
		min_m = static_cast<::std::size_t>(-1);
		max_m = 0u;
		valid_cnt = 0u;
		is_freq_metric = true;
		for (::std::size_t c{}; c != limit; ++c)
		{
			char path[72]{"/sys/devices/system/cpu/cpu"};
			char *p{append_uint_to_path(path + 27u, c)};
			__builtin_memcpy(p, "/cpufreq/cpuinfo_max_freq", 26u);
			::std::size_t const fq{parse_linux_uint_file(path)};
			if (fq != 0u)
			{
				metrics[c] = fq;
				++valid_cnt;
				if (fq < min_m)
				{
					min_m = fq;
				}
				if (fq > max_m)
				{
					max_m = fq;
				}
			}
		}
	}

	::std::size_t const p_cutoff{is_freq_metric ? ((max_m * 88u) / 100u) : max_m};
	if (valid_cnt == limit && max_m > 0u && min_m < p_cutoff)
	{
		info.has_asymmetric_cores = true;
		::std::size_t p_cnt{};
		::std::size_t e_cnt{};
		for (::std::size_t c{}; c != limit; ++c)
		{
			if (metrics[c] >= p_cutoff)
			{
				++p_cnt;
				set_p_core_bit(info, c);
			}
			else
			{
				++e_cnt;
			}
		}
		info.p_core_threads = p_cnt;
		info.e_core_threads = e_cnt;
	}
}

#if defined(__aarch64__)
inline void probe_linux_aarch64_auxv_isa(cache_numa_topology_info &info) noexcept
{
#if defined(__NR_openat) && defined(__NR_read) && defined(__NR_close)
	int const fd{::fast_io::system_call<__NR_openat, int>(-100 /*AT_FDCWD*/, "/proc/self/auxv", 0 /*O_RDONLY*/, 0)};
	if (fd < 0)
	{
		return;
	}
	struct auxv_pair
	{
		::std::uint_least64_t a_type;
		::std::uint_least64_t a_val;
	};
	auxv_pair pairs[64]{};
	auto const n{::fast_io::system_call<__NR_read, ::std::ptrdiff_t>(fd, pairs, sizeof(pairs))};
	::fast_io::system_call<__NR_close, int>(fd);
	if (n <= 0)
	{
		return;
	}
	::std::size_t const cnt{static_cast<::std::size_t>(n) / sizeof(auxv_pair)};
	for (::std::size_t i{}; i != cnt; ++i)
	{
		if (pairs[i].a_type == 0u)
		{
			break;
		}
		if (pairs[i].a_type == 16u) // AT_HWCAP
		{
			if ((pairs[i].a_val & (static_cast<::std::uint_least64_t>(1u) << 22u)) != 0u)
			{
				info.has_sve = true;
			}
		}
		else if (pairs[i].a_type == 26u) // AT_HWCAP2
		{
			if ((pairs[i].a_val & (static_cast<::std::uint_least64_t>(1u) << 1u)) != 0u)
			{
				info.has_sve2 = true;
			}
			if ((pairs[i].a_val & (static_cast<::std::uint_least64_t>(1u) << 23u)) != 0u)
			{
				info.has_sme = true;
			}
			if ((pairs[i].a_val & (static_cast<::std::uint_least64_t>(1u) << 37u)) != 0u)
			{
				info.has_sme2 = true;
			}
		}
	}
#endif
}
#endif
#endif

inline cache_numa_topology_info detect_hardware_topology_uncached() noexcept
{
	cache_numa_topology_info info{};
#if defined(__aarch64__) && !defined(_MSC_VER)
	probe_aarch64_cache_registers(info);
#endif
#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
	::fast_io::win32::system_info si{};
	::fast_io::win32::GetSystemInfo(__builtin_addressof(si));
	info.logical_cpus = si.dwNumberOfProcessors != 0u ? static_cast<::std::size_t>(si.dwNumberOfProcessors) : 1u;
	if (si.dwPageSize >= 4096u)
	{
		info.os_page_bytes = static_cast<::std::size_t>(si.dwPageSize);
	}
	info.numa_nodes = 1u;
	bool const got_win_ex{query_win_topology_nt_or_win32(info)};
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
	probe_x86_isa_and_cpuid_fallback(info, !got_win_ex);
#else
	(void)got_win_ex;
#endif
#elif defined(FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER) && !defined(__wasi__)
#if defined(_SC_NPROCESSORS_ONLN)
	long const ncpu{::sysconf(_SC_NPROCESSORS_ONLN)};
	if (ncpu > 0)
	{
		info.logical_cpus = static_cast<::std::size_t>(ncpu);
	}
#endif
#if defined(_SC_PAGESIZE)
	long const pg{::sysconf(_SC_PAGESIZE)};
	if (pg >= 4096)
	{
		info.os_page_bytes = static_cast<::std::size_t>(pg);
	}
#endif
#if defined(__linux__)
	// Respect Linux `sched_getaffinity` / cgroup cpuset restrictions so containers never oversubscribe workers!
	::std::uint_least64_t aff_mask[16]{};
	::std::size_t aff_cpus{};
	::std::size_t first_allowed_cpu{0u};
	bool has_aff_mask{false};
#if defined(__NR_sched_getaffinity)
	long const aff_bytes{::fast_io::system_call<__NR_sched_getaffinity, long>(0, sizeof(aff_mask), aff_mask)};
	if (aff_bytes > 0)
	{
		::std::size_t const words{static_cast<::std::size_t>(aff_bytes) / sizeof(::std::uint_least64_t)};
		::std::size_t const lim_w{words < 16u ? words : 16u};
		bool found_first{false};
		for (::std::size_t w{}; w != lim_w; ++w)
		{
			::std::uint_least64_t bits{aff_mask[w]};
			while (bits != 0u)
			{
				if (!found_first)
				{
#if FAST_IO_HAS_BUILTIN(__builtin_ctzll)
					unsigned const b{static_cast<unsigned>(__builtin_ctzll(bits))};
#else
					unsigned b{};
					while (((bits >> b) & 1u) == 0u)
					{
						++b;
					}
#endif
					first_allowed_cpu = (w << 6u) + b;
					found_first = true;
				}
				bits &= (bits - 1u);
				++aff_cpus;
			}
		}
		if (aff_cpus != 0u)
		{
			has_aff_mask = true;
			if (aff_cpus < info.logical_cpus)
			{
				info.logical_cpus = aff_cpus;
			}
		}
	}
#endif
	auto build_cpu_sysfs_path = [](char *dst, ::std::size_t cpu_id, char const *suffix, ::std::size_t suffix_len) noexcept {
		__builtin_memcpy(dst, "/sys/devices/system/cpu/cpu", 27u);
		char *p{append_uint_to_path(dst + 27u, cpu_id)};
		__builtin_memcpy(p, suffix, suffix_len);
	};
	::std::size_t const nodes{parse_linux_online_max_id("/sys/devices/system/node/online")};
	if (nodes >= 1u && nodes <= 64u)
	{
		info.numa_nodes = nodes;
	}
	char cpu_sysfs[96];
	build_cpu_sysfs_path(cpu_sysfs, first_allowed_cpu, "/cache/index0/coherency_line_size", 34u);
	::std::size_t const line_sz{parse_linux_cache_size_file(cpu_sysfs)};
	if (line_sz >= 32u && line_sz <= 512u)
	{
		info.cacheline_bytes = line_sz;
	}
	build_cpu_sysfs_path(cpu_sysfs, first_allowed_cpu, "/topology/thread_siblings_list", 31u);
	::std::size_t const smt_siblings{parse_linux_cpu_list_span_count(cpu_sysfs)};
	if (smt_siblings >= 1u && smt_siblings <= 16u)
	{
		info.smt_degree = smt_siblings;
	}
	build_cpu_sysfs_path(cpu_sysfs, first_allowed_cpu, "/cache/index3/shared_cpu_list", 30u);
	::std::size_t const l3_shared{parse_linux_cpu_list_span_count(cpu_sysfs)};
	if (l3_shared != 0u && l3_shared < info.logical_cpus)
	{
		info.l3_clusters = (info.logical_cpus + l3_shared - 1u) / l3_shared;
	}
	build_cpu_sysfs_path(cpu_sysfs, first_allowed_cpu, "/cache/index0/size", 19u);
	::std::size_t const l1{parse_linux_cache_size_file(cpu_sysfs)};
	build_cpu_sysfs_path(cpu_sysfs, first_allowed_cpu, "/cache/index2/size", 19u);
	::std::size_t const l2{parse_linux_cache_size_file(cpu_sysfs)};
	build_cpu_sysfs_path(cpu_sysfs, first_allowed_cpu, "/cache/index3/size", 19u);
	::std::size_t const l3{parse_linux_cache_size_file(cpu_sysfs)};
	if (l1 != 0u)
	{
		info.l1d_bytes = l1;
	}
	if (l2 != 0u)
	{
		info.l2_bytes = l2;
	}
	if (l3 != 0u)
	{
		info.l3_bytes = l3;
	}
	// 1. Intel Hybrid PMU (`/sys/devices/cpu_core/cpus` & `/sys/devices/cpu_atom/cpus`) intersected with cgroup/affinity mask!
	::std::uint_least64_t raw_p_mask[2]{};
	::std::uint_least64_t raw_e_mask[2]{};
	::std::size_t const raw_p_threads{parse_linux_cpu_list_span_count("/sys/devices/cpu_core/cpus", raw_p_mask)};
	::std::size_t const raw_e_threads{parse_linux_cpu_list_span_count("/sys/devices/cpu_atom/cpus", raw_e_mask)};
	if (raw_p_threads != 0u || raw_e_threads != 0u)
	{
		if (has_aff_mask)
		{
			auto popcnt64 = [](::std::uint_least64_t x) noexcept -> ::std::size_t {
				::std::size_t c{};
				while (x != 0u)
				{
					x &= (x - 1u);
					++c;
				}
				return c;
			};
			info.p_core_mask[0] = raw_p_mask[0] & aff_mask[0];
			info.p_core_mask[1] = raw_p_mask[1] & aff_mask[1];
			::std::size_t const p_eff{popcnt64(info.p_core_mask[0]) + popcnt64(info.p_core_mask[1])};
			::std::size_t const e_eff{
				popcnt64(raw_e_mask[0] & aff_mask[0]) + popcnt64(raw_e_mask[1] & aff_mask[1])};
			info.p_core_threads = p_eff;
			info.e_core_threads = e_eff;
			info.has_asymmetric_cores = (p_eff != 0u && e_eff != 0u);
			if (p_eff != 0u || e_eff != 0u)
			{
				::std::size_t const p_smt{info.smt_degree >= 1u ? info.smt_degree : 1u};
				info.physical_cores = ((p_eff + p_smt - 1u) / p_smt) + e_eff;
			}
		}
		else if (raw_p_threads != 0u && raw_e_threads != 0u)
		{
			info.p_core_mask[0] = raw_p_mask[0];
			info.p_core_mask[1] = raw_p_mask[1];
			info.has_asymmetric_cores = true;
			info.p_core_threads = raw_p_threads;
			info.e_core_threads = raw_e_threads;
			info.physical_cores = ((raw_p_threads + info.smt_degree - 1u) / info.smt_degree) + raw_e_threads;
		}
	}
	else
	{
		// 2. ARM64 big.LITTLE / DynamIQ `cpu_capacity` & AMD Zen4+Zen4c asymmetric `cpuinfo_max_freq`!
		probe_linux_hybrid_capacity_or_freq(info);
	}
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
	probe_x86_isa_and_cpuid_fallback(info, l1 == 0u && l2 == 0u);
#elif defined(__aarch64__)
	probe_linux_aarch64_auxv_isa(info);
#endif
#elif defined(__APPLE__) && __has_include(<sys/sysctl.h>)
	int phys_cpu{};
	::std::size_t sz{sizeof(phys_cpu)};
	if (::sysctlbyname("hw.physicalcpu", __builtin_addressof(phys_cpu), __builtin_addressof(sz), nullptr, 0u) == 0 && phys_cpu > 0)
	{
		info.physical_cores = static_cast<::std::size_t>(phys_cpu);
		if (info.logical_cpus > info.physical_cores)
		{
			info.smt_degree = (info.logical_cpus + info.physical_cores - 1u) / info.physical_cores;
		}
	}
	::std::size_t line_sz{};
	sz = sizeof(line_sz);
	if (::sysctlbyname("hw.cachelinesize", __builtin_addressof(line_sz), __builtin_addressof(sz), nullptr, 0u) == 0 && line_sz >= 64u)
	{
		info.cacheline_bytes = line_sz;
	}
	::std::size_t l1{};
	sz = sizeof(l1);
	if (::sysctlbyname("hw.l1dcachesize", __builtin_addressof(l1), __builtin_addressof(sz), nullptr, 0u) == 0 && l1 != 0u)
	{
		info.l1d_bytes = l1;
	}
	::std::size_t l2{};
	sz = sizeof(l2);
	if (::sysctlbyname("hw.l2cachesize", __builtin_addressof(l2), __builtin_addressof(sz), nullptr, 0u) == 0 && l2 != 0u)
	{
		info.l2_bytes = l2;
	}
	::std::size_t l3{};
	sz = sizeof(l3);
	if (::sysctlbyname("hw.l3cachesize", __builtin_addressof(l3), __builtin_addressof(sz), nullptr, 0u) == 0 && l3 != 0u)
	{
		info.l3_bytes = l3;
	}
	int nperf_levels{};
	sz = sizeof(nperf_levels);
	if (::sysctlbyname("hw.nperflevels", __builtin_addressof(nperf_levels), __builtin_addressof(sz), nullptr, 0u) == 0 && nperf_levels > 1)
	{
		info.has_asymmetric_cores = true;
		info.l3_clusters = static_cast<::std::size_t>(nperf_levels);
		int p_cpus{}, e_cpus{};
		sz = sizeof(p_cpus);
		if (::sysctlbyname("hw.perflevel0.logicalcpu", __builtin_addressof(p_cpus), __builtin_addressof(sz), nullptr, 0u) == 0 && p_cpus > 0)
		{
			info.p_core_threads = static_cast<::std::size_t>(p_cpus);
			for (::std::size_t c{}; c < info.p_core_threads && c < 128u; ++c)
			{
				set_p_core_bit(info, c);
			}
		}
		sz = sizeof(e_cpus);
		if (::sysctlbyname("hw.perflevel1.logicalcpu", __builtin_addressof(e_cpus), __builtin_addressof(sz), nullptr, 0u) == 0 && e_cpus > 0)
		{
			info.e_core_threads = static_cast<::std::size_t>(e_cpus);
		}
		::std::size_t pl0_l1{}, pl0_l2{};
		sz = sizeof(pl0_l1);
		if (::sysctlbyname("hw.perflevel0.l1dcachesize", __builtin_addressof(pl0_l1), __builtin_addressof(sz), nullptr, 0u) == 0 && pl0_l1 != 0u)
		{
			info.l1d_bytes = pl0_l1;
		}
		sz = sizeof(pl0_l2);
		if (::sysctlbyname("hw.perflevel0.l2cachesize", __builtin_addressof(pl0_l2), __builtin_addressof(sz), nullptr, 0u) == 0 && pl0_l2 != 0u)
		{
			info.l2_bytes = pl0_l2;
		}
	}
#if defined(__aarch64__) || defined(_M_ARM64)
	int feat_flag{};
	sz = sizeof(feat_flag);
	if (::sysctlbyname("hw.optional.arm.FEAT_SME", __builtin_addressof(feat_flag), __builtin_addressof(sz), nullptr, 0u) == 0 && feat_flag != 0)
	{
		info.has_sme = true;
	}
	feat_flag = 0;
	sz = sizeof(feat_flag);
	if (::sysctlbyname("hw.optional.arm.FEAT_SME2", __builtin_addressof(feat_flag), __builtin_addressof(sz), nullptr, 0u) == 0 && feat_flag != 0)
	{
		info.has_sme2 = true;
	}
#elif defined(__x86_64__) || defined(__i386__)
	probe_x86_isa_and_cpuid_fallback(info, false);
#endif
#elif (defined(__FreeBSD__) || defined(__DragonFly__) || defined(__NetBSD__) || defined(__OpenBSD__)) && __has_include(<sys/sysctl.h>)
#if defined(HW_NCPUONLINE)
	int ncpu_mib[2]{CTL_HW, HW_NCPUONLINE};
#else
	int ncpu_mib[2]{CTL_HW, HW_NCPU};
#endif
	int bsd_ncpu{};
	::std::size_t bsd_sz{sizeof(bsd_ncpu)};
	if (::sysctl(ncpu_mib, 2u, __builtin_addressof(bsd_ncpu), __builtin_addressof(bsd_sz), nullptr, 0u) == 0 && bsd_ncpu > 0)
	{
		info.logical_cpus = static_cast<::std::size_t>(bsd_ncpu);
	}
#if defined(__FreeBSD__)
	int ndomains{};
	bsd_sz = sizeof(ndomains);
	if (::sysctlbyname("vm.ndomains", __builtin_addressof(ndomains), __builtin_addressof(bsd_sz), nullptr, 0u) == 0 && ndomains > 1)
	{
		info.numa_nodes = static_cast<::std::size_t>(ndomains);
	}
	int smp_cores{}, smp_tpc{};
	bsd_sz = sizeof(smp_cores);
	if (::sysctlbyname("kern.smp.cores", __builtin_addressof(smp_cores), __builtin_addressof(bsd_sz), nullptr, 0u) == 0 && smp_cores > 0)
	{
		info.physical_cores = static_cast<::std::size_t>(smp_cores);
	}
	bsd_sz = sizeof(smp_tpc);
	if (::sysctlbyname("kern.smp.threads_per_core", __builtin_addressof(smp_tpc), __builtin_addressof(bsd_sz), nullptr, 0u) == 0 && smp_tpc > 0)
	{
		info.smt_degree = static_cast<::std::size_t>(smp_tpc);
	}
	// Detect FreeBSD hybrid P-core / E-core via per-CPU `dev.cpu.%u.freq_levels` max MHz spread!
	::std::size_t const fbsd_lim{info.logical_cpus <= 128u ? info.logical_cpus : 128u};
	if (fbsd_lim > 1u)
	{
		::std::size_t max_mhz_arr[128]{};
		::std::size_t min_mhz{static_cast<::std::size_t>(-1)};
		::std::size_t max_mhz{0u};
		::std::size_t got_cnt{};
		for (::std::size_t c{}; c != fbsd_lim; ++c)
		{
			char name[36]{"dev.cpu."};
			char rev[16]{};
			::std::size_t tmp{c};
			unsigned rlen{};
			do
			{
				rev[rlen++] = static_cast<char>('0' + (tmp % 10u));
				tmp /= 10u;
			} while (tmp != 0u);
			char *np{name + 8u};
			while (rlen != 0u)
			{
				*np++ = rev[--rlen];
			}
			__builtin_memcpy(np, ".freq_levels", 13u);
			char fbuf[96]{};
			::std::size_t fsz{sizeof(fbuf) - 1u};
			if (::sysctlbyname(name, fbuf, __builtin_addressof(fsz), nullptr, 0u) == 0 && fsz > 0u)
			{
				::std::size_t mhz{};
				for (::std::size_t k{}; k < fsz && fbuf[k] >= '0' && fbuf[k] <= '9'; ++k)
				{
					mhz = mhz * 10u + static_cast<::std::size_t>(fbuf[k] - '0');
				}
				if (mhz != 0u)
				{
					max_mhz_arr[c] = mhz;
					++got_cnt;
					if (mhz < min_mhz)
					{
						min_mhz = mhz;
					}
					if (mhz > max_mhz)
					{
						max_mhz = mhz;
					}
				}
			}
		}
		::std::size_t const cutoff{(max_mhz * 88u) / 100u};
		if (got_cnt == fbsd_lim && max_mhz > 0u && min_mhz < cutoff)
		{
			info.has_asymmetric_cores = true;
			for (::std::size_t c{}; c != fbsd_lim; ++c)
			{
				if (max_mhz_arr[c] >= cutoff)
				{
					++info.p_core_threads;
					set_p_core_bit(info, c);
				}
				else
				{
					++info.e_core_threads;
				}
			}
		}
	}
#endif
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
	probe_x86_isa_and_cpuid_fallback(info, true);
#endif
#endif
#endif
	if (!info.has_asymmetric_cores && info.p_core_threads == 0u)
	{
		info.p_core_threads = info.logical_cpus;
		for (::std::size_t c{}; c < info.logical_cpus && c < 128u; ++c)
		{
			set_p_core_bit(info, c);
		}
	}
	info.recompute_derived_thresholds();
	return info;
}

inline cache_numa_topology_info const &cached_hardware_topology() noexcept
{
	static cache_numa_topology_info const cached{detect_hardware_topology_uncached()};
	return cached;
}

inline ::std::size_t current_numa_node_os() noexcept
{
#if defined(__linux__) && defined(__NR_getcpu)
	unsigned cpu{};
	unsigned node{};
	if (::fast_io::system_call<__NR_getcpu, int>(__builtin_addressof(cpu), __builtin_addressof(node), nullptr) == 0)
	{
		return static_cast<::std::size_t>(node);
	}
#elif defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__) && !defined(_WIN32_WINDOWS)
	auto const &topo{cached_hardware_topology()};
	if (topo.numa_nodes > 1u)
	{
		struct proc_num_t
		{
			::std::uint_least16_t group;
			unsigned char number;
			unsigned char reserved;
		};
		using rtl_get_proc_fn = void(FAST_IO_WINSTDCALL *)(proc_num_t *) noexcept;
		using get_numa_node_ex_fn = int(FAST_IO_WINSTDCALL *)(proc_num_t const *, ::std::uint_least16_t *) noexcept;
		void *ntdll{::fast_io::win32::GetModuleHandleW(u"ntdll.dll")};
		void *k32{::fast_io::win32::GetModuleHandleW(u"kernel32.dll")};
		if (ntdll != nullptr && k32 != nullptr)
		{
			auto const get_proc{reinterpret_cast<rtl_get_proc_fn>(
				::fast_io::win32::GetProcAddress(ntdll, "RtlGetCurrentProcessorNumberEx"))};
			auto const get_node{reinterpret_cast<get_numa_node_ex_fn>(
				::fast_io::win32::GetProcAddress(k32, "GetNumaProcessorNodeEx"))};
			if (get_proc != nullptr && get_node != nullptr)
			{
				proc_num_t pn{};
				::std::uint_least16_t node_id{};
				get_proc(__builtin_addressof(pn));
				if (get_node(__builtin_addressof(pn), __builtin_addressof(node_id)) != 0 && node_id != 0xFFFFu)
				{
					return static_cast<::std::size_t>(node_id);
				}
			}
		}
	}
#endif
	return 0u;
}

inline bool bind_vma_to_numa_node([[maybe_unused]] void *addr, [[maybe_unused]] ::std::size_t bytes, [[maybe_unused]] ::std::size_t node) noexcept
{
#if defined(__linux__) && defined(__NR_mbind)
	auto const &topo{cached_hardware_topology()};
	if (topo.numa_nodes <= 1u || node >= 64u || addr == nullptr || bytes == 0u)
	{
		return true;
	}
	unsigned long nodemask{1UL << static_cast<unsigned>(node)};
	auto const r{::fast_io::system_call<__NR_mbind, long>(
		addr, bytes, 1UL /*MPOL_PREFERRED*/, __builtin_addressof(nodemask), 65UL, 0u)};
	return r == 0;
#else
	return true;
#endif
}

inline void *aligned_heap_fallback_alloc(::std::size_t bytes, ::std::size_t align) noexcept
{
	if (align < sizeof(void *))
	{
		align = sizeof(void *);
	}
	::std::size_t const total{bytes + align + sizeof(void *)};
#if FAST_IO_HAS_BUILTIN(__builtin_malloc)
	void *raw{__builtin_malloc(total)};
#else
	void *raw{::std::malloc(total)};
#endif
	if (raw == nullptr) [[unlikely]]
	{
		return nullptr;
	}
	::std::uintptr_t const start{reinterpret_cast<::std::uintptr_t>(raw) + sizeof(void *)};
	::std::uintptr_t const aligned{(start + (align - 1u)) & ~(static_cast<::std::uintptr_t>(align) - 1u)};
	reinterpret_cast<void **>(aligned)[-1] = raw;
	return reinterpret_cast<void *>(aligned);
}

inline void aligned_heap_fallback_free(void *ptr) noexcept
{
	if (ptr == nullptr)
	{
		return;
	}
	void *raw{reinterpret_cast<void **>(ptr)[-1]};
#if FAST_IO_HAS_BUILTIN(__builtin_free)
	__builtin_free(raw);
#else
	::std::free(raw);
#endif
}

#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
#if !defined(_WIN32_WINDOWS)
/** @brief Pure Windows NT / Zw Virtual Memory Allocator (`NtAllocateVirtualMemory` / `ZwAllocateVirtualMemory`). */
template <bool zw = false>
inline void *nt_aligned_numa_alloc(::std::size_t bytes, ::std::size_t align) noexcept
{
	if (bytes == 0u)
	{
		return nullptr;
	}
	// Windows NT `AllocationGranularity` guarantees 64 KiB alignment on every `NtAllocateVirtualMemory` base!
	if (bytes >= 65536u && align <= 65536u)
	{
		void *base_addr{};
		::std::size_t region_size{bytes};
		if (::fast_io::win32::nt::nt_allocate_virtual_memory<zw>(
				reinterpret_cast<void *>(static_cast<::std::intptr_t>(-1)),
				__builtin_addressof(base_addr), 0u, __builtin_addressof(region_size),
				0x00003000u /*MEM_RESERVE | MEM_COMMIT*/, 0x04u /*PAGE_READWRITE*/) == 0u &&
			base_addr != nullptr) [[likely]]
		{
			return base_addr;
		}
	}
	return aligned_heap_fallback_alloc(bytes, align);
}

template <bool zw = false>
inline void nt_aligned_numa_free(void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
{
	if (ptr == nullptr)
	{
		return;
	}
	if (bytes >= 65536u && align <= 65536u && (reinterpret_cast<::std::uintptr_t>(ptr) & 65535u) == 0u)
	{
		void *base_addr{ptr};
		::std::size_t region_size{0u};
		if (::fast_io::win32::nt::nt_free_virtual_memory<zw>(
				reinterpret_cast<void *>(static_cast<::std::intptr_t>(-1)),
				__builtin_addressof(base_addr), __builtin_addressof(region_size),
				0x00008000u /*MEM_RELEASE*/) == 0u) [[likely]]
		{
			return;
		}
	}
	aligned_heap_fallback_free(ptr);
}
#endif

/** @brief Win32 Subsystem Virtual Memory Allocator (`VirtualAlloc` / `VirtualFree`). */
inline void *win32_aligned_numa_alloc(::std::size_t bytes, ::std::size_t align) noexcept
{
	if (bytes == 0u)
	{
		return nullptr;
	}
	if (bytes >= 65536u && align <= 65536u)
	{
		void *p{::fast_io::win32::VirtualAlloc(nullptr, bytes, 0x00003000u /*MEM_RESERVE|MEM_COMMIT*/, 0x04u /*PAGE_READWRITE*/)};
		if (p != nullptr) [[likely]]
		{
			return p;
		}
	}
	return aligned_heap_fallback_alloc(bytes, align);
}

inline void win32_aligned_numa_free(void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
{
	if (ptr == nullptr)
	{
		return;
	}
	if (bytes >= 65536u && align <= 65536u && (reinterpret_cast<::std::uintptr_t>(ptr) & 65535u) == 0u)
	{
		if (::fast_io::win32::VirtualFree(ptr, 0u, 0x00008000u /*MEM_RELEASE*/) != 0) [[likely]]
		{
			return;
		}
	}
	aligned_heap_fallback_free(ptr);
}
#endif

inline void *aligned_numa_alloc(::std::size_t node, ::std::size_t bytes, ::std::size_t align) noexcept
{
	if (bytes == 0u)
	{
		return nullptr;
	}
#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
	(void)node;
#if !defined(_WIN32_WINDOWS)
	return nt_aligned_numa_alloc<false>(bytes, align); // NTAPI-first on Windows NT!
#else
	return win32_aligned_numa_alloc(bytes, align);
#endif
#elif !defined(__MSDOS__) && !defined(__wasi__) && defined(MAP_PRIVATE) && (defined(MAP_ANONYMOUS) || defined(MAP_ANON))
	::std::size_t const os_page{cached_hardware_topology().os_page_bytes};
	if (bytes >= (256u * 1024u) && align <= (os_page != 0u ? os_page : 4096u))
	{
		int flags{MAP_PRIVATE};
#if defined(MAP_ANONYMOUS)
		flags |= MAP_ANONYMOUS;
#else
		flags |= MAP_ANON;
#endif
#if defined(__FreeBSD__) && defined(MAP_ALIGNED_SUPER)
		if (bytes >= (2u * 1024u * 1024u))
		{
			void *sp{::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, flags | MAP_ALIGNED_SUPER, -1, 0)};
			if (sp != MAP_FAILED)
			{
				return sp;
			}
		}
#endif
		void *p{::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, flags, -1, 0)};
		if (p != MAP_FAILED) [[likely]]
		{
#if defined(MADV_HUGEPAGE)
			if (bytes >= (2u * 1024u * 1024u))
			{
				(void)::madvise(p, bytes, MADV_HUGEPAGE);
			}
#endif
			(void)bind_vma_to_numa_node(p, bytes, node);
			return p;
		}
	}
	return aligned_heap_fallback_alloc(bytes, align);
#else
	(void)node;
	return aligned_heap_fallback_alloc(bytes, align);
#endif
}

inline void aligned_numa_free(void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
{
	if (ptr == nullptr)
	{
		return;
	}
#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
#if !defined(_WIN32_WINDOWS)
	nt_aligned_numa_free<false>(ptr, bytes, align);
#else
	win32_aligned_numa_free(ptr, bytes, align);
#endif
#elif !defined(__MSDOS__) && !defined(__wasi__) && defined(MAP_PRIVATE) && (defined(MAP_ANONYMOUS) || defined(MAP_ANON))
	::std::size_t const os_page{cached_hardware_topology().os_page_bytes};
	if (bytes >= (256u * 1024u) && align <= (os_page != 0u ? os_page : 4096u))
	{
		(void)::munmap(ptr, bytes);
		return;
	}
	aligned_heap_fallback_free(ptr);
#else
	(void)bytes;
	(void)align;
	aligned_heap_fallback_free(ptr);
#endif
}

} // namespace details::scheduler_os

#if defined(_WIN32) && !defined(__WINE__) && !defined(__CYGWIN__)
#if !defined(_WIN32_WINDOWS)
/** @brief Explicit Windows NT / Zw NUMA & Virtual Memory Allocator (`NtAllocateVirtualMemory` / `ZwAllocateVirtualMemory`). */
template <::fast_io::nt_family family>
struct basic_nt_numa_allocator
{
	inline constexpr basic_nt_numa_allocator() noexcept = default;
};

using nt_numa_allocator = basic_nt_numa_allocator<::fast_io::nt_family::nt>;
using zw_numa_allocator = basic_nt_numa_allocator<::fast_io::nt_family::zw>;

template <::fast_io::nt_family family>
inline cache_numa_topology_info cache_numa_topology_define(basic_nt_numa_allocator<family> const &) noexcept
{
	return details::scheduler_os::cached_hardware_topology();
}

template <::fast_io::nt_family family>
inline ::std::size_t numa_node_count_define(basic_nt_numa_allocator<family> &) noexcept
{
	return details::scheduler_os::cached_hardware_topology().numa_nodes;
}

template <::fast_io::nt_family family>
inline ::std::size_t numa_current_node_define(basic_nt_numa_allocator<family> &) noexcept
{
	return 0u;
}

template <::fast_io::nt_family family>
inline void *numa_allocate_define(
	basic_nt_numa_allocator<family> &, ::std::size_t, ::std::size_t bytes, ::std::size_t align) noexcept
{
	return details::scheduler_os::nt_aligned_numa_alloc<family == ::fast_io::nt_family::zw>(bytes, align);
}

template <::fast_io::nt_family family>
inline void numa_deallocate_define(
	basic_nt_numa_allocator<family> &, void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
{
	details::scheduler_os::nt_aligned_numa_free<family == ::fast_io::nt_family::zw>(ptr, bytes, align);
}

template <::fast_io::nt_family family>
inline bool numa_bind_memory_define(basic_nt_numa_allocator<family> &, void *, ::std::size_t, ::std::size_t) noexcept
{
	return true;
}
#endif

/** @brief Explicit Win32 Subsystem NUMA & Virtual Memory Allocator (`VirtualAlloc` / `VirtualFree`). */
struct win32_numa_allocator
{
	inline constexpr win32_numa_allocator() noexcept = default;
};

inline cache_numa_topology_info cache_numa_topology_define(win32_numa_allocator const &) noexcept
{
	return details::scheduler_os::cached_hardware_topology();
}

inline ::std::size_t numa_node_count_define(win32_numa_allocator &) noexcept
{
	return details::scheduler_os::cached_hardware_topology().numa_nodes;
}

inline ::std::size_t numa_current_node_define(win32_numa_allocator &) noexcept
{
	return 0u;
}

inline void *numa_allocate_define(win32_numa_allocator &, ::std::size_t, ::std::size_t bytes, ::std::size_t align) noexcept
{
	return details::scheduler_os::win32_aligned_numa_alloc(bytes, align);
}

inline void numa_deallocate_define(win32_numa_allocator &, void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
{
	details::scheduler_os::win32_aligned_numa_free(ptr, bytes, align);
}

inline bool numa_bind_memory_define(win32_numa_allocator &, void *, ::std::size_t, ::std::size_t) noexcept
{
	return true;
}

#if !defined(_WIN32_WINDOWS)
using native_numa_allocator = nt_numa_allocator;
#else
using native_numa_allocator = win32_numa_allocator;
#endif

#else

/** @brief POSIX / Generic hardware cache & NUMA allocator device satisfying `numa_allocator_device`. */
struct posix_numa_allocator
{
	inline constexpr posix_numa_allocator() noexcept = default;
};

inline cache_numa_topology_info cache_numa_topology_define(posix_numa_allocator const &) noexcept
{
	return details::scheduler_os::cached_hardware_topology();
}

inline ::std::size_t numa_node_count_define(posix_numa_allocator &) noexcept
{
	return details::scheduler_os::cached_hardware_topology().numa_nodes;
}

inline ::std::size_t numa_current_node_define(posix_numa_allocator &) noexcept
{
	return details::scheduler_os::current_numa_node_os();
}

inline void *numa_allocate_define(posix_numa_allocator &, ::std::size_t node, ::std::size_t bytes, ::std::size_t align) noexcept
{
	return details::scheduler_os::aligned_numa_alloc(node, bytes, align);
}

inline void numa_deallocate_define(posix_numa_allocator &, void *ptr, ::std::size_t bytes, ::std::size_t align) noexcept
{
	details::scheduler_os::aligned_numa_free(ptr, bytes, align);
}

inline bool numa_bind_memory_define(posix_numa_allocator &, void *ptr, ::std::size_t bytes, ::std::size_t node) noexcept
{
	return details::scheduler_os::bind_vma_to_numa_node(ptr, bytes, node);
}

using native_numa_allocator = posix_numa_allocator;

#endif

/**
 * @brief RAII ISA-cacheline / 2 MiB-THP / NT-64K aligned NUMA buffer satisfying `contiguous_io_region` & `cache_temporal_output_region`.
 */
class cache_aligned_numa_buffer
{
	::std::byte *ptr{};
	::std::size_t len{};
	::std::size_t alignment{hardware_destructive_interference_align};

public:
	inline constexpr cache_aligned_numa_buffer() noexcept = default;

	inline explicit cache_aligned_numa_buffer(
		::std::size_t bytes, ::std::size_t node = 0u,
		::std::size_t align = hardware_destructive_interference_align)
		: len(bytes), alignment(align < 64u ? 64u : align)
	{
		if (bytes != 0u)
		{
			ptr = static_cast<::std::byte *>(details::scheduler_os::aligned_numa_alloc(node, bytes, alignment));
			if (ptr == nullptr) [[unlikely]]
			{
				::fast_io::fast_terminate();
			}
		}
	}

	inline cache_aligned_numa_buffer(cache_aligned_numa_buffer const &)
		FAST_IO_DELETED_REASON("cache_aligned_numa_buffer owns unique NUMA memory; move or slice via subview instead");
	inline cache_aligned_numa_buffer &operator=(cache_aligned_numa_buffer const &)
		FAST_IO_DELETED_REASON("cache_aligned_numa_buffer owns unique NUMA memory; move or slice via subview instead");

	inline constexpr cache_aligned_numa_buffer(cache_aligned_numa_buffer &&other) noexcept
		: ptr(other.ptr), len(other.len), alignment(other.alignment)
	{
		other.ptr = nullptr;
		other.len = 0u;
	}

	inline cache_aligned_numa_buffer &operator=(cache_aligned_numa_buffer &&other) noexcept
	{
		if (__builtin_addressof(other) == this) [[unlikely]]
		{
			return *this;
		}
		details::scheduler_os::aligned_numa_free(ptr, len, alignment);
		ptr = other.ptr;
		len = other.len;
		alignment = other.alignment;
		other.ptr = nullptr;
		other.len = 0u;
		return *this;
	}

	inline void resize_uninitialized(::std::size_t new_bytes, ::std::size_t node = 0u)
	{
		if (new_bytes <= len)
		{
			return;
		}
		details::scheduler_os::aligned_numa_free(ptr, len, alignment);
		ptr = static_cast<::std::byte *>(details::scheduler_os::aligned_numa_alloc(node, new_bytes, alignment));
		if (ptr == nullptr) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		len = new_bytes;
	}

	[[nodiscard]] inline constexpr ::std::byte *data() const noexcept
	{
		return ptr;
	}
	[[nodiscard]] inline constexpr ::std::size_t size() const noexcept
	{
		return len;
	}
	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return len == 0u;
	}
	[[nodiscard]] inline constexpr ::std::byte &operator[](::std::size_t idx) const noexcept
	{
		if (idx >= len) [[unlikely]]
		{
			::fast_io::fast_terminate();
		}
		return ptr[idx];
	}
#if (__cplusplus >= 202302L) && defined(__cpp_multidimensional_subscript) && __cpp_multidimensional_subscript >= 202110L
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_ioregion_view operator[](Pos pos, ::std::size_t cnt) FAST_IO_HERBCEPTIONS_THROWS
	{
		return subregion(pos, cnt);
	}
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_iregion_view operator[](Pos pos, ::std::size_t cnt) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return subregion(pos, cnt);
	}
#endif
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_ioregion_view subregion(Pos pos, ::std::size_t cnt) FAST_IO_HERBCEPTIONS_THROWS
	{
		return byte_ioregion_view{ptr, len}.subregion(pos, cnt);
	}
	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_ioregion_view subregion(Off, Anchor, ::std::size_t)
		FAST_IO_DELETED_REASON("cache_aligned_numa_buffer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");
	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_ioregion_view subregion(Off, ::std::size_t, Anchor)
		FAST_IO_DELETED_REASON("cache_aligned_numa_buffer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");
	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr byte_iregion_view subregion(Pos pos, ::std::size_t cnt) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return byte_iregion_view{ptr, len}.subregion(pos, cnt);
	}
	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_iregion_view subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("cache_aligned_numa_buffer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");
	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr byte_iregion_view subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("cache_aligned_numa_buffer::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");
	template <typename BadPos>
		requires(!::fast_io::region_coordinate<BadPos>)
	inline constexpr void subregion(BadPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("cache_aligned_numa_buffer::subregion() requires a single-argument region_coordinate (fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir)).");

	inline ~cache_aligned_numa_buffer()
	{
		details::scheduler_os::aligned_numa_free(ptr, len, alignment);
	}
};

namespace details::scheduler_os
{

struct persistent_slab_pool
{
	static inline constexpr ::std::size_t max_cached_slots{128u};
	static inline constexpr ::std::size_t max_retained_per_slot{8u * 1024u * 1024u};
#if defined(FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER)
	::std::atomic<bool> in_use{false};
#else
	bool in_use{false};
#endif
	cache_aligned_numa_buffer slots[max_cached_slots]{};

	[[nodiscard]] inline ::std::byte *acquire_slot_buffer(
		bool owns_pool, ::std::size_t slot_idx, ::std::size_t needed_bytes, ::std::size_t numa_node,
		cache_aligned_numa_buffer &overflow_fallback)
	{
		if (owns_pool && slot_idx < max_cached_slots && needed_bytes <= max_retained_per_slot)
		{
			::std::size_t const cur{slots[slot_idx].size()};
			if (cur < needed_bytes)
			{
				::std::size_t const base_slab{cached_hardware_topology().optimal_slab_bytes};
				::std::size_t grow{cur == 0u ? (base_slab != 0u ? base_slab : 262144u) : cur * 2u};
				while (grow < needed_bytes)
				{
					grow *= 2u;
				}
				if (grow > max_retained_per_slot)
				{
					grow = needed_bytes;
				}
				slots[slot_idx].resize_uninitialized(grow, numa_node);
			}
			return slots[slot_idx].data();
		}
		overflow_fallback.resize_uninitialized(needed_bytes, numa_node);
		return overflow_fallback.data();
	}
};

inline persistent_slab_pool &global_persistent_slab_pool() noexcept
{
	static persistent_slab_pool pool{};
	return pool;
}

struct persistent_slab_lease
{
	persistent_slab_pool &pool;
	bool owned{};
	inline explicit persistent_slab_lease(persistent_slab_pool &p) noexcept
		: pool(p),
#if defined(FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER)
		  owned(!p.in_use.exchange(true, ::std::memory_order_acquire))
#else
		  owned(!p.in_use ? (p.in_use = true, true) : false)
#endif
	{
	}
	inline persistent_slab_lease(persistent_slab_lease const &) = delete;
	inline persistent_slab_lease &operator=(persistent_slab_lease const &) = delete;
	inline ~persistent_slab_lease()
	{
		if (owned)
		{
#if defined(FAST_IO_HAS_HOSTED_PARALLEL_SCHEDULER)
			pool.in_use.store(false, ::std::memory_order_release);
#else
			pool.in_use = false;
#endif
		}
	}
};

} // namespace details::scheduler_os

inline constexpr ::std::byte *region_output_data_define(cache_aligned_numa_buffer &b) noexcept
{
	return b.data();
}

inline constexpr ::std::byte const *region_input_data_define(cache_aligned_numa_buffer const &b) noexcept
{
	return b.data();
}

inline constexpr ::std::size_t region_size_define(cache_aligned_numa_buffer const &b) noexcept
{
	return b.size();
}

inline constexpr region_cache_policy region_cache_policy_define(io_reserve_type_t<char, cache_aligned_numa_buffer>) noexcept
{
	return {8u * 1024u * 1024u, 2u * 1024u * 1024u, false};
}

inline constexpr byte_ioregion_view
region_subregion_define(cache_aligned_numa_buffer &b, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
						::std::size_t cnt) FAST_IO_HERBCEPTIONS_THROWS
{
	return b.subregion(::fast_io::fpos(off, sdir), cnt);
}

inline constexpr byte_iregion_view
region_subregion_define(cache_aligned_numa_buffer const &b, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
						::std::size_t cnt) FAST_IO_HERBCEPTIONS_THROWS
{
	return b.subregion(::fast_io::fpos(off, sdir), cnt);
}

} // namespace fast_io
