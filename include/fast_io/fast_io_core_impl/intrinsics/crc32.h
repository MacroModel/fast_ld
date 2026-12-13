#pragma once

/**
 * @file crc32.h
 * @brief Unified Freestanding & Multi-ISA Hardware-Accelerated IEEE CRC32 & Castagnoli CRC32C Engine.
 * @details Shared by `fast_io_crypto` (`crc32_context`, `crc32c_context`) and `fast_io::operations::tx`
 *          (`crc32c`, `basic_write_batch`), eliminating duplicate tables and combining:
 *           - `consteval` / portable byte-exact table evaluation across any 1-byte element type,
 *           - x86/x86_64 256-bit `VPCLMULQDQ` (128B 4-lane) & 128-bit `PCLMULQDQ` (64B 4-lane) carryless folding
 *             + `CRC32Q` hardware tail + runtime CPUID (`SSE4.2` / `PCLMULQDQ` / `AVX2+VPCLMULQDQ`) dispatch,
 *           - AArch64 3-way ILP `CRC32X` / `CRC32CX` parallel stripes + big-endian-safe `load_le` + runtime `AT_HWCAP`.
 */

#if defined(__linux__) && defined(__aarch64__) && (__STDC_HOSTED__ == 1) && __has_include(<sys/auxv.h>)
#include <sys/auxv.h>
#if defined(AT_HWCAP)
#define FAST_IO_INTRINSICS_CRC32_LINUX_AUXV 1
#endif
#endif

namespace fast_io::details
{

enum class crc32_option : unsigned char
{
	crc32 = 0,
	crc32c = 1
};

// clang-format off
inline constexpr ::std::uint_least32_t crc32_tb[256]{
	0x00000000u, 0x77073096u, 0xee0e612cu, 0x990951bau, 0x076dc419u, 0x706af48fu, 0xe963a535u, 0x9e6495a3u,
	0x0edb8832u, 0x79dcb8a4u, 0xe0d5e91eu, 0x97d2d988u, 0x09b64c2bu, 0x7eb17cbdu, 0xe7b82d07u, 0x90bf1d91u,
	0x1db71064u, 0x6ab020f2u, 0xf3b97148u, 0x84be41deu, 0x1adad47du, 0x6ddde4ebu, 0xf4d4b551u, 0x83d385c7u,
	0x136c9856u, 0x646ba8c0u, 0xfd62f97au, 0x8a65c9ecu, 0x14015c4fu, 0x63066cd9u, 0xfa0f3d63u, 0x8d080df5u,
	0x3b6e20c8u, 0x4c69105eu, 0xd56041e4u, 0xa2677172u, 0x3c03e4d1u, 0x4b04d447u, 0xd20d85fdu, 0xa50ab56bu,
	0x35b5a8fau, 0x42b2986cu, 0xdbbbc9d6u, 0xacbcf940u, 0x32d86ce3u, 0x45df5c75u, 0xdcd60dcfu, 0xabd13d59u,
	0x26d930acu, 0x51de003au, 0xc8d75180u, 0xbfd06116u, 0x21b4f4b5u, 0x56b3c423u, 0xcfba9599u, 0xb8bda50fu,
	0x2802b89eu, 0x5f058808u, 0xc60cd9b2u, 0xb10be924u, 0x2f6f7c87u, 0x58684c11u, 0xc1611dabu, 0xb6662d3du,
	0x76dc4190u, 0x01db7106u, 0x98d220bcu, 0xefd5102au, 0x71b18589u, 0x06b6b51fu, 0x9fbfe4a5u, 0xe8b8d433u,
	0x7807c9a2u, 0x0f00f934u, 0x9609a88eu, 0xe10e9818u, 0x7f6a0dbbu, 0x086d3d2du, 0x91646c97u, 0xe6635c01u,
	0x6b6b51f4u, 0x1c6c6162u, 0x856530d8u, 0xf262004eu, 0x6c0695edu, 0x1b01a57bu, 0x8208f4c1u, 0xf50fc457u,
	0x65b0d9c6u, 0x12b7e950u, 0x8bbeb8eau, 0xfcb9887cu, 0x62dd1ddfu, 0x15da2d49u, 0x8cd37cf3u, 0xfbd44c65u,
	0x4db26158u, 0x3ab551ceu, 0xa3bc0074u, 0xd4bb30e2u, 0x4adfa541u, 0x3dd895d7u, 0xa4d1c46du, 0xd3d6f4fbu,
	0x4369e96au, 0x346ed9fcu, 0xad678846u, 0xda60b8d0u, 0x44042d73u, 0x33031de5u, 0xaa0a4c5fu, 0xdd0d7cc9u,
	0x5005713cu, 0x270241aau, 0xbe0b1010u, 0xc90c2086u, 0x5768b525u, 0x206f85b3u, 0xb966d409u, 0xce61e49fu,
	0x5edef90eu, 0x29d9c998u, 0xb0d09822u, 0xc7d7a8b4u, 0x59b33d17u, 0x2eb40d81u, 0xb7bd5c3bu, 0xc0ba6cadu,
	0xedb88320u, 0x9abfb3b6u, 0x03b6e20cu, 0x74b1d29au, 0xead54739u, 0x9dd277afu, 0x04db2615u, 0x73dc1683u,
	0xe3630b12u, 0x94643b84u, 0x0d6d6a3eu, 0x7a6a5aa8u, 0xe40ecf0bu, 0x9309ff9du, 0x0a00ae27u, 0x7d079eb1u,
	0xf00f9344u, 0x8708a3d2u, 0x1e01f268u, 0x6906c2feu, 0xf762575du, 0x806567cbu, 0x196c3671u, 0x6e6b06e7u,
	0xfed41b76u, 0x89d32be0u, 0x10da7a5au, 0x67dd4accu, 0xf9b9df6fu, 0x8ebeeff9u, 0x17b7be43u, 0x60b08ed5u,
	0xd6d6a3e8u, 0xa1d1937eu, 0x38d8c2c4u, 0x4fdff252u, 0xd1bb67f1u, 0xa6bc5767u, 0x3fb506ddu, 0x48b2364bu,
	0xd80d2bdau, 0xaf0a1b4cu, 0x36034af6u, 0x41047a60u, 0xdf60efc3u, 0xa867df55u, 0x316e8eefu, 0x4669be79u,
	0xcb61b38cu, 0xbc66831au, 0x256fd2a0u, 0x5268e236u, 0xcc0c7795u, 0xbb0b4703u, 0x220216b9u, 0x5505262fu,
	0xc5ba3bbeu, 0xb2bd0b28u, 0x2bb45a92u, 0x5cb36a04u, 0xc2d7ffa7u, 0xb5d0cf31u, 0x2cd99e8bu, 0x5bdeae1du,
	0x9b64c2b0u, 0xec63f226u, 0x756aa39cu, 0x026d930au, 0x9c0906a9u, 0xeb0e363fu, 0x72076785u, 0x05005713u,
	0x95bf4a82u, 0xe2b87a14u, 0x7bb12baeu, 0x0cb61b38u, 0x92d28e9bu, 0xe5d5be0du, 0x7cdcefb7u, 0x0bdbdf21u,
	0x86d3d2d4u, 0xf1d4e242u, 0x68ddb3f8u, 0x1fda836eu, 0x81be16cdu, 0xf6b9265bu, 0x6fb077e1u, 0x18b74777u,
	0x88085ae6u, 0xff0f6a70u, 0x66063bcau, 0x11010b5cu, 0x8f659effu, 0xf862ae69u, 0x616bffd3u, 0x166ccf45u,
	0xa00ae278u, 0xd70dd2eeu, 0x4e048354u, 0x3903b3c2u, 0xa7672661u, 0xd06016f7u, 0x4969474du, 0x3e6e77dbu,
	0xaed16a4au, 0xd9d65adcu, 0x40df0b66u, 0x37d83bf0u, 0xa9bcae53u, 0xdebb9ec5u, 0x47b2cf7fu, 0x30b5ffe9u,
	0xbdbdf21cu, 0xcabac28au, 0x53b39330u, 0x24b4a3a6u, 0xbad03605u, 0xcdd70693u, 0x54de5729u, 0x23d967bfu,
	0xb3667a2eu, 0xc4614ab8u, 0x5d681b02u, 0x2a6f2b94u, 0xb40bbe37u, 0xc30c8ea1u, 0x5a05df1bu, 0x2d02ef8du};

inline constexpr ::std::uint_least32_t crc32c_tb[256]{
	0x00000000u, 0xf26b8303u, 0xe13b70f7u, 0x1350f3f4u, 0xc79a971fu, 0x35f1141cu, 0x26a1e7e8u, 0xd4ca64ebu,
	0x8ad958cfu, 0x78b2dbccu, 0x6be22838u, 0x9989ab3bu, 0x4d43cfd0u, 0xbf284cd3u, 0xac78bf27u, 0x5e133c24u,
	0x105ec76fu, 0xe235446cu, 0xf165b798u, 0x030e349bu, 0xd7c45070u, 0x25afd373u, 0x36ff2087u, 0xc494a384u,
	0x9a879fa0u, 0x68ec1ca3u, 0x7bbcef57u, 0x89d76c54u, 0x5d1d08bfu, 0xaf768bbcu, 0xbc267848u, 0x4e4dfb4bu,
	0x20bd8edeu, 0xd2d60dddu, 0xc186fe29u, 0x33ed7d2au, 0xe72719c1u, 0x154c9ac2u, 0x061c6936u, 0xf477ea35u,
	0xaa64d611u, 0x580f5512u, 0x4b5fa6e6u, 0xb93425e5u, 0x6dfe410eu, 0x9f95c20du, 0x8cc531f9u, 0x7eaeb2fau,
	0x30e349b1u, 0xc288cab2u, 0xd1d83946u, 0x23b3ba45u, 0xf779deaeu, 0x05125dadu, 0x1642ae59u, 0xe4292d5au,
	0xba3a117eu, 0x4851927du, 0x5b016189u, 0xa96ae28au, 0x7da08661u, 0x8fcb0562u, 0x9c9bf696u, 0x6ef07595u,
	0x417b1dbcu, 0xb3109ebfu, 0xa0406d4bu, 0x522bee48u, 0x86e18aa3u, 0x748a09a0u, 0x67dafa54u, 0x95b17957u,
	0xcba24573u, 0x39c9c670u, 0x2a993584u, 0xd8f2b687u, 0x0c38d26cu, 0xfe53516fu, 0xed03a29bu, 0x1f682198u,
	0x5125dad3u, 0xa34e59d0u, 0xb01eaa24u, 0x42752927u, 0x96bf4dccu, 0x64d4cecfu, 0x77843d3bu, 0x85efbe38u,
	0xdbfc821cu, 0x2997011fu, 0x3ac7f2ebu, 0xc8ac71e8u, 0x1c661503u, 0xee0d9600u, 0xfd5d65f4u, 0x0f36e6f7u,
	0x61c69362u, 0x93ad1061u, 0x80fde395u, 0x72966096u, 0xa65c047du, 0x5437877eu, 0x4767748au, 0xb50cf789u,
	0xeb1fcbadu, 0x197448aeu, 0x0a24bb5au, 0xf84f3859u, 0x2c855cb2u, 0xdeeedfb1u, 0xcdbe2c45u, 0x3fd5af46u,
	0x7198540du, 0x83f3d70eu, 0x90a324fau, 0x62c8a7f9u, 0xb602c312u, 0x44694011u, 0x5739b3e5u, 0xa55230e6u,
	0xfb410cc2u, 0x092a8fc1u, 0x1a7a7c35u, 0xe811ff36u, 0x3cdb9bddu, 0xceb018deu, 0xdde0eb2au, 0x2f8b6829u,
	0x82f63b78u, 0x709db87bu, 0x63cd4b8fu, 0x91a6c88cu, 0x456cac67u, 0xb7072f64u, 0xa457dc90u, 0x563c5f93u,
	0x082f63b7u, 0xfa44e0b4u, 0xe9141340u, 0x1b7f9043u, 0xcfb5f4a8u, 0x3dde77abu, 0x2e8e845fu, 0xdce5075cu,
	0x92a8fc17u, 0x60c37f14u, 0x73938ce0u, 0x81f80fe3u, 0x55326b08u, 0xa759e80bu, 0xb4091bffu, 0x466298fcu,
	0x1871a4d8u, 0xea1a27dbu, 0xf94ad42fu, 0x0b21572cu, 0xdfeb33c7u, 0x2d80b0c4u, 0x3ed04330u, 0xccbbc033u,
	0xa24bb5a6u, 0x502036a5u, 0x4370c551u, 0xb11b4652u, 0x65d122b9u, 0x97baa1bau, 0x84ea524eu, 0x7681d14du,
	0x2892ed69u, 0xdaf96e6au, 0xc9a99d9eu, 0x3bc21e9du, 0xef087a76u, 0x1d63f975u, 0x0e330a81u, 0xfc588982u,
	0xb21572c9u, 0x407ef1cau, 0x532e023eu, 0xa145813du, 0x758fe5d6u, 0x87e466d5u, 0x94b49521u, 0x66df1622u,
	0x38cc2a06u, 0xcaa7a905u, 0xd9f75af1u, 0x2b9cd9f2u, 0xff56bd19u, 0x0d3d3e1au, 0x1e6dcdeeu, 0xec064eedu,
	0xc38d26c4u, 0x31e6a5c7u, 0x22b65633u, 0xd0ddd530u, 0x0417b1dbu, 0xf67c32d8u, 0xe52cc12cu, 0x1747422fu,
	0x49547e0bu, 0xbb3ffd08u, 0xa86f0efcu, 0x5a048dffu, 0x8ecee914u, 0x7ca56a17u, 0x6ff599e3u, 0x9d9e1ae0u,
	0xd3d3e1abu, 0x21b862a8u, 0x32e8915cu, 0xc083125fu, 0x144976b4u, 0xe622f5b7u, 0xf5720643u, 0x07198540u,
	0x590ab964u, 0xab613a67u, 0xb831c993u, 0x4a5a4a90u, 0x9e902e7bu, 0x6cfbad78u, 0x7fab5e8cu, 0x8dc0dd8fu,
	0xe330a81au, 0x115b2b19u, 0x020bd8edu, 0xf0605beeu, 0x24aa3f05u, 0xd6c1bc06u, 0xc5914ff2u, 0x37faccf1u,
	0x69e9f0d5u, 0x9b8273d6u, 0x88d28022u, 0x7ab90321u, 0xae7367cau, 0x5c18e4c9u, 0x4f48173du, 0xbd23943eu,
	0xf36e6f75u, 0x0105ec76u, 0x12551f82u, 0xe03e9c81u, 0x34f4f86au, 0xc69f7b69u, 0xd5cf889du, 0x27a40b9eu,
	0x79b737bau, 0x8bdcb4b9u, 0x988c474du, 0x6ae7c44eu, 0xbe2da0a5u, 0x4c4623a6u, 0x5f16d052u, 0xad7d5351u};
// clang-format on

namespace crc32_kernels
{

template <crc32_option opt, typename ByteLike>
	requires(sizeof(ByteLike) == 1u &&
			 (::std::integral<::std::remove_cv_t<ByteLike>> ||
			  ::std::same_as<::std::remove_cv_t<ByteLike>, ::std::byte>))
[[nodiscard]] inline constexpr ::std::uint_least32_t
crc32_sw_update(::std::uint_least32_t crc, ByteLike const *first, ::std::size_t len) noexcept
{
	constexpr auto const *tb{opt == crc32_option::crc32 ? crc32_tb : crc32c_tb};
	for (::std::size_t i{}; i != len; ++i)
	{
		::std::uint_least32_t b{};
		if constexpr (::std::same_as<::std::remove_cv_t<ByteLike>, ::std::byte>)
		{
			b = ::std::to_integer<::std::uint_least32_t>(first[i]);
		}
		else
		{
			b = static_cast<unsigned char>(first[i]);
		}
		crc = tb[(crc ^ b) & 0xFFu] ^ (crc >> 8u);
	}
	return crc;
}

template <crc32_option option>
inline constexpr ::std::uint_least32_t crc32_polynomial{
	option == crc32_option::crc32 ? 0x04c11db7u : 0x1edc6f41u};

[[nodiscard]] inline consteval ::std::uint_least32_t crc32_reflect_residue(::std::uint_least32_t normal) noexcept
{
	::std::uint_least32_t reflected{};
	for (unsigned bit{}; bit != 32u; ++bit)
	{
		reflected = (reflected << 1u) | (normal & 1u);
		normal >>= 1u;
	}
	return reflected;
}

template <crc32_option option>
[[nodiscard]] inline consteval ::std::uint_least32_t crc32_reflected_power(unsigned power) noexcept
{
	::std::uint_least32_t remainder{1u};
	while (power-- != 0u)
	{
		auto const high{remainder >> 31u};
		remainder = ((remainder << 1u) & 0xffffffffu) ^ (high * crc32_polynomial<option>);
	}
	return crc32_reflect_residue(remainder);
}

template <crc32_option option>
inline constexpr unsigned long long crc32_reflected_divisor{
	(static_cast<unsigned long long>(crc32_reflect_residue(crc32_polynomial<option>)) << 1u) | 1u};

template <crc32_option option>
[[nodiscard]] inline consteval unsigned long long crc32_reflected_reciprocal() noexcept
{
	auto dividend{crc32_reflected_divisor<option>};
	unsigned long long inverse{1u};
	for (unsigned bit{1u}; bit != 32u; ++bit)
	{
		auto const term{dividend & (1ull << bit)};
		inverse ^= term;
		dividend ^= term * crc32_reflected_divisor<option>;
	}
	return inverse;
}

/** @brief Compact 512-byte (8x16 nibble) GF(2) zero-shift table (replaces 8 KiB byte-tables -> 16x smaller L1D!). */
template <crc32_option opt, ::std::size_t ZeroBytes>
struct crc32_nibble_shift_matrix
{
	::std::uint_least32_t tbl[8][16]{};
};

template <crc32_option opt, ::std::size_t ZeroBytes>
[[nodiscard]] consteval crc32_nibble_shift_matrix<opt, ZeroBytes> make_crc32_nibble_shift_matrix() noexcept
{
	constexpr auto const *tb{opt == crc32_option::crc32 ? crc32_tb : crc32c_tb};
	::std::uint_least32_t basis[32]{};
	for (unsigned b{}; b != 32u; ++b)
	{
		::std::uint_least32_t c{static_cast<::std::uint_least32_t>(1u) << b};
		for (::std::size_t z{}; z != ZeroBytes; ++z)
		{
			c = (c >> 8u) ^ tb[c & 0xFFu];
		}
		basis[b] = c;
	}
	crc32_nibble_shift_matrix<opt, ZeroBytes> out{};
	for (unsigned nib{}; nib != 8u; ++nib)
	{
		for (unsigned v{}; v != 16u; ++v)
		{
			::std::uint_least32_t acc{};
			for (unsigned bit{}; bit != 4u; ++bit)
			{
				if ((v & (1u << bit)) != 0u)
				{
					acc ^= basis[nib * 4u + bit];
				}
			}
			out.tbl[nib][v] = acc;
		}
	}
	return out;
}

template <crc32_option opt, ::std::size_t ZeroBytes>
inline constexpr crc32_nibble_shift_matrix<opt, ZeroBytes> crc32_shift_nibble_tbl{
	make_crc32_nibble_shift_matrix<opt, ZeroBytes>()};

template <crc32_option opt, ::std::size_t ZeroBytes>
[[nodiscard]] inline constexpr ::std::uint_least32_t crc32_shift_zeros(::std::uint_least32_t crc) noexcept
{
	auto const &m{crc32_shift_nibble_tbl<opt, ZeroBytes>};
	return m.tbl[0][crc & 0xFu] ^
		   m.tbl[1][(crc >> 4u) & 0xFu] ^
		   m.tbl[2][(crc >> 8u) & 0xFu] ^
		   m.tbl[3][(crc >> 12u) & 0xFu] ^
		   m.tbl[4][(crc >> 16u) & 0xFu] ^
		   m.tbl[5][(crc >> 20u) & 0xFu] ^
		   m.tbl[6][(crc >> 24u) & 0xFu] ^
		   m.tbl[7][(crc >> 28u) & 0xFu];
}

// ============================================================================
// x86 / x86_64 Hardware Acceleration (`VPCLMULQDQ` + `PCLMULQDQ` + `CRC32Q`)
// ============================================================================

#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__)) && \
	defined(__CHAR_BIT__) && __CHAR_BIT__ == 8

#if !(defined(__GNUC__) && !defined(__clang__) && defined(__cpp_modules)) || (defined(__PCLMUL__) && defined(__SSE2__))
#define FAST_IO_INTRINSICS_HAS_PCLMUL 1
using crc32_x86_block [[gnu::vector_size(16)]] = long long;

template <typename Block>
[[nodiscard]] inline Block crc32_load_x86_block(::std::byte const *input) noexcept
{
	Block block;
	__builtin_memcpy(__builtin_addressof(block), input, sizeof(Block));
	return block;
}

template <crc32_option option, unsigned bytes>
[[nodiscard]]
#if !defined(__PCLMUL__) || !defined(__SSE2__)
__attribute__((__target__("pclmul,sse2")))
#endif
inline crc32_x86_block
crc32_fold_x86_128(crc32_x86_block current) noexcept
{
	constexpr crc32_x86_block powers{
		crc32_reflected_power<option>(8u * bytes + 31u),
		crc32_reflected_power<option>(8u * bytes - 33u)};
	return __builtin_ia32_pclmulqdq128(current, powers, 0) ^
		   __builtin_ia32_pclmulqdq128(current, powers, 0x11);
}

template <crc32_option option>
[[nodiscard]]
#if !defined(__PCLMUL__) || !defined(__SSE2__)
__attribute__((__target__("pclmul,sse2")))
#endif
inline ::std::uint_least32_t
crc32_reduce_x86_128(crc32_x86_block block) noexcept
{
	constexpr crc32_x86_block powers{
		static_cast<long long>(crc32_reflected_power<option>(96u)) << 1,
		static_cast<long long>(crc32_reflected_power<option>(64u)) << 1};
	auto const small{__builtin_ia32_pclmulqdq128(block, powers, 0) ^ crc32_x86_block{block[1], 0}};
	using words [[gnu::vector_size(16)]] = unsigned;
	auto const lanes{__builtin_bit_cast(words, small)};
#if FAST_IO_HAS_BUILTIN(__builtin_shufflevector)
	auto const tail{__builtin_shufflevector(lanes, words{}, 1, 2, 3, 4)};
	auto const leading{__builtin_shufflevector(lanes, words{}, 0, 4, 4, 4)};
#else
	words const tail{lanes[1], lanes[2], lanes[3], 0};
	words const leading{lanes[0], 0, 0, 0};
#endif
	auto const last{__builtin_bit_cast(crc32_x86_block, tail) ^
					__builtin_ia32_pclmulqdq128(__builtin_bit_cast(crc32_x86_block, leading), powers, 0x10)};
	constexpr crc32_x86_block divisor{
		static_cast<long long>(crc32_reflected_reciprocal<option>()),
		static_cast<long long>(crc32_reflected_divisor<option>)};
	auto const quotient{__builtin_ia32_pclmulqdq128(last, divisor, 0)};
	auto const low_quotient{__builtin_bit_cast(words, quotient) & words{0xffffffffu, 0, 0, 0}};
	auto const rem{last ^ __builtin_ia32_pclmulqdq128(
							  __builtin_bit_cast(crc32_x86_block, low_quotient), divisor, 0x10)};
	return __builtin_bit_cast(words, rem)[1];
}

template <crc32_option option>
[[nodiscard]]
#if !defined(__PCLMUL__) || !defined(__SSE2__)
__attribute__((__target__("pclmul,sse2")))
#endif
inline ::std::uint_least32_t
crc32_fold_blocks_pclmul(::std::uint_least32_t crc, ::std::byte const *first, ::std::size_t size) noexcept
{
	crc32_x86_block current;
	if (size >= 64u)
	{
		auto a{crc32_load_x86_block<crc32_x86_block>(first) ^ crc32_x86_block{static_cast<long long>(crc), 0}};
		auto b{crc32_load_x86_block<crc32_x86_block>(first + 16)};
		auto c{crc32_load_x86_block<crc32_x86_block>(first + 32)};
		auto d{crc32_load_x86_block<crc32_x86_block>(first + 48)};
		for (first += 64, size -= 64u; size >= 64u; first += 64, size -= 64u)
		{
			a = crc32_fold_x86_128<option, 64u>(a) ^ crc32_load_x86_block<crc32_x86_block>(first);
			b = crc32_fold_x86_128<option, 64u>(b) ^ crc32_load_x86_block<crc32_x86_block>(first + 16);
			c = crc32_fold_x86_128<option, 64u>(c) ^ crc32_load_x86_block<crc32_x86_block>(first + 32);
			d = crc32_fold_x86_128<option, 64u>(d) ^ crc32_load_x86_block<crc32_x86_block>(first + 48);
		}
		auto const ab{crc32_fold_x86_128<option, 16u>(a) ^ b};
		auto const cd{crc32_fold_x86_128<option, 16u>(c) ^ d};
		current = crc32_fold_x86_128<option, 32u>(ab) ^ cd;
	}
	else
	{
		current = crc32_load_x86_block<crc32_x86_block>(first) ^ crc32_x86_block { static_cast<long long>(crc), 0 };
		first += 16;
		size -= 16u;
	}
	for (; size >= 16u; first += 16, size -= 16u)
	{
		current = crc32_fold_x86_128<option, 16u>(current) ^ crc32_load_x86_block<crc32_x86_block>(first);
	}
	return crc32_reduce_x86_128<option>(current);
}

#if (FAST_IO_HAS_BUILTIN(__builtin_ia32_pclmulqdq256) || FAST_IO_HAS_BUILTIN(__builtin_ia32_vpclmulqdq_v4di)) && \
	(!(defined(__GNUC__) && !defined(__clang__) && defined(__cpp_modules)) || (defined(__AVX2__) && defined(__VPCLMULQDQ__)))
#define FAST_IO_INTRINSICS_HAS_VPCLMUL 1
using crc32_x86_wide_block [[gnu::vector_size(32)]] = long long;

template <crc32_option option, unsigned bytes>
[[nodiscard]]
#if !defined(__AVX2__) || !defined(__VPCLMULQDQ__) || !defined(__PCLMUL__)
__attribute__((__target__("avx2,vpclmulqdq,pclmul")))
#endif
inline crc32_x86_wide_block
crc32_fold_x86_256(crc32_x86_wide_block current) noexcept
{
	constexpr auto lo{crc32_reflected_power<option>(8u * bytes + 31u)};
	constexpr auto hi{crc32_reflected_power<option>(8u * bytes - 33u)};
	constexpr crc32_x86_wide_block powers{lo, hi, lo, hi};
#if defined(__clang__)
	return __builtin_ia32_pclmulqdq256(current, powers, 0) ^
		   __builtin_ia32_pclmulqdq256(current, powers, 0x11);
#else
	return __builtin_ia32_vpclmulqdq_v4di(current, powers, 0) ^
		   __builtin_ia32_vpclmulqdq_v4di(current, powers, 0x11);
#endif
}

template <crc32_option option>
[[nodiscard]]
#if !defined(__AVX2__) || !defined(__VPCLMULQDQ__) || !defined(__PCLMUL__)
__attribute__((__target__("avx2,vpclmulqdq,pclmul")))
#endif
inline ::std::uint_least32_t
crc32_fold_blocks_vpclmul(::std::uint_least32_t crc, ::std::byte const *first, ::std::size_t size) noexcept
{
	if (size < 128u)
	{
		return crc32_fold_blocks_pclmul<option>(crc, first, size);
	}
	using wide = crc32_x86_wide_block;
	auto a{crc32_load_x86_block<wide>(first) ^ wide{static_cast<long long>(crc), 0, 0, 0}};
	auto b{crc32_load_x86_block<wide>(first + 32)};
	auto c{crc32_load_x86_block<wide>(first + 64)};
	auto d{crc32_load_x86_block<wide>(first + 96)};
	for (first += 128, size -= 128u; size >= 128u; first += 128, size -= 128u)
	{
		a = crc32_fold_x86_256<option, 128u>(a) ^ crc32_load_x86_block<wide>(first);
		b = crc32_fold_x86_256<option, 128u>(b) ^ crc32_load_x86_block<wide>(first + 32);
		c = crc32_fold_x86_256<option, 128u>(c) ^ crc32_load_x86_block<wide>(first + 64);
		d = crc32_fold_x86_256<option, 128u>(d) ^ crc32_load_x86_block<wide>(first + 96);
	}
	auto const ab{crc32_fold_x86_256<option, 32u>(a) ^ b};
	auto const cd{crc32_fold_x86_256<option, 32u>(c) ^ d};
	auto const combined{crc32_fold_x86_256<option, 64u>(ab) ^ cd};
#if FAST_IO_HAS_BUILTIN(__builtin_shufflevector)
	crc32_x86_block current{
		crc32_fold_x86_128<option, 16u>(__builtin_shufflevector(combined, combined, 0, 1)) ^
		__builtin_shufflevector(combined, combined, 2, 3)};
#else
	crc32_x86_block current{
		crc32_fold_x86_128<option, 16u>(crc32_x86_block{combined[0], combined[1]}) ^
		crc32_x86_block{combined[2], combined[3]}};
#endif
	for (; size >= 16u; first += 16, size -= 16u)
	{
		current = crc32_fold_x86_128<option, 16u>(current) ^ crc32_load_x86_block<crc32_x86_block>(first);
	}
	return crc32_reduce_x86_128<option>(current);
}
#endif
#endif

#if defined(__x86_64__)
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least64_t
x86_crc32c_u64(::std::uint_least64_t crc, ::std::uint_least64_t val) noexcept
{
#if defined(__SSE4_2__)
	return __builtin_ia32_crc32di(crc, val);
#else
	__asm__("crc32q %1, %0" : "+r"(crc) : "rm"(val));
	return crc;
#endif
}
#endif

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least32_t
x86_crc32c_u32(::std::uint_least32_t crc, ::std::uint_least32_t val) noexcept
{
#if defined(__SSE4_2__)
	return __builtin_ia32_crc32si(crc, val);
#else
	__asm__("crc32l %1, %0" : "+r"(crc) : "rm"(val));
	return crc;
#endif
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least32_t
x86_crc32c_u16(::std::uint_least32_t crc, ::std::uint_least16_t val) noexcept
{
#if defined(__SSE4_2__)
	return __builtin_ia32_crc32hi(crc, val);
#else
	__asm__("crc32w %1, %0" : "+r"(crc) : "rm"(val));
	return crc;
#endif
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline ::std::uint_least32_t
x86_crc32c_u8(::std::uint_least32_t crc, unsigned char val) noexcept
{
#if defined(__SSE4_2__)
	return __builtin_ia32_crc32qi(crc, val);
#else
	__asm__("crc32b %1, %0" : "+r"(crc) : "qm"(val));
	return crc;
#endif
}

[[nodiscard]] inline ::std::uint_least32_t
crc32c_x86_sse42_tail(::std::uint_least32_t crc, ::std::byte const *p, ::std::size_t len) noexcept
{
#if defined(__x86_64__)
	::std::uint_least64_t c64{crc};
	while (len >= 192u)
	{
		::std::uint_least64_t c0{c64}, c1{0u}, c2{0u};
		for (unsigned i{}; i != 8u; ++i)
		{
			::std::uint_least64_t w0{}, w1{}, w2{};
			__builtin_memcpy(&w0, p + i * 8u, 8u);
			__builtin_memcpy(&w1, p + 64u + i * 8u, 8u);
			__builtin_memcpy(&w2, p + 128u + i * 8u, 8u);
			c0 = x86_crc32c_u64(c0, w0);
			c1 = x86_crc32c_u64(c1, w1);
			c2 = x86_crc32c_u64(c2, w2);
		}
		c64 = crc32_shift_zeros<crc32_option::crc32c, 64u>(
				  crc32_shift_zeros<crc32_option::crc32c, 64u>(static_cast<::std::uint_least32_t>(c0)) ^
				  static_cast<::std::uint_least32_t>(c1)) ^
			  static_cast<::std::uint_least32_t>(c2);
		p += 192u;
		len -= 192u;
	}
	while (len >= 8u)
	{
		::std::uint_least64_t w{};
		__builtin_memcpy(&w, p, 8u);
		c64 = x86_crc32c_u64(c64, w);
		p += 8u;
		len -= 8u;
	}
	crc = static_cast<::std::uint_least32_t>(c64);
	if (len >= 4u)
	{
		::std::uint_least32_t w4{};
		__builtin_memcpy(&w4, p, 4u);
		crc = x86_crc32c_u32(crc, w4);
		p += 4u;
		len -= 4u;
	}
#else
	while (len >= 4u)
	{
		::std::uint_least32_t w4{};
		__builtin_memcpy(&w4, p, 4u);
		crc = x86_crc32c_u32(crc, w4);
		p += 4u;
		len -= 4u;
	}
#endif
	if (len >= 2u)
	{
		::std::uint_least16_t w2{};
		__builtin_memcpy(&w2, p, 2u);
		crc = x86_crc32c_u16(crc, w2);
		p += 2u;
		len -= 2u;
	}
	if (len != 0u)
	{
		crc = x86_crc32c_u8(crc, static_cast<unsigned char>(*p));
	}
	return crc;
}

enum class x86_crc_isa_level : unsigned char
{
	scalar = 0,
	sse42 = 1,
	pclmul = 2,
	vpclmul_avx2 = 3
};

[[nodiscard]] inline x86_crc_isa_level detect_x86_crc_isa() noexcept
{
	static x86_crc_isa_level const cached{[]() noexcept -> x86_crc_isa_level {
		unsigned eax{}, ebx{}, ecx{}, edx{};
#if defined(__x86_64__)
		__asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1u), "c"(0u));
#else
		__asm__ __volatile__("xchgl %%ebx, %1\n\tcpuid\n\txchgl %%ebx, %1"
							 : "=a"(eax), "=&r"(ebx), "=c"(ecx), "=d"(edx)
							 : "a"(1u), "c"(0u));
#endif
		bool const has_pclmul{(ecx & (1u << 1u)) != 0u};
		bool const has_sse42{(ecx & (1u << 20u)) != 0u};
		bool const has_osxsave{(ecx & (1u << 27u)) != 0u};
#if defined(FAST_IO_INTRINSICS_HAS_VPCLMUL)
		if (has_pclmul && has_sse42 && has_osxsave)
		{
			unsigned xcr0_lo{}, xcr0_hi{};
			__asm__ __volatile__(".byte 0x0f, 0x01, 0xd0" : "=a"(xcr0_lo), "=d"(xcr0_hi) : "c"(0u));
			if ((xcr0_lo & 0x6u) == 0x6u)
			{
				unsigned max_leaf{};
#if defined(__x86_64__)
				__asm__ __volatile__("cpuid" : "=a"(max_leaf), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0u), "c"(0u));
#else
				__asm__ __volatile__("xchgl %%ebx, %1\n\tcpuid\n\txchgl %%ebx, %1"
									 : "=a"(max_leaf), "=&r"(ebx), "=c"(ecx), "=d"(edx)
									 : "a"(0u), "c"(0u));
#endif
				if (max_leaf >= 7u)
				{
#if defined(__x86_64__)
					__asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(7u), "c"(0u));
#else
					__asm__ __volatile__("xchgl %%ebx, %1\n\tcpuid\n\txchgl %%ebx, %1"
										 : "=a"(eax), "=&r"(ebx), "=c"(ecx), "=d"(edx)
										 : "a"(7u), "c"(0u));
#endif
					if ((ebx & (1u << 5u)) != 0u && (ecx & (1u << 10u)) != 0u)
					{
						return x86_crc_isa_level::vpclmul_avx2;
					}
				}
			}
		}
#else
		(void)has_osxsave;
#endif
		if (has_pclmul && has_sse42)
		{
			return x86_crc_isa_level::pclmul;
		}
		if (has_sse42)
		{
			return x86_crc_isa_level::sse42;
		}
		return x86_crc_isa_level::scalar;
	}()};
	return cached;
}

template <crc32_option opt>
[[nodiscard]] inline ::std::uint_least32_t
crc32_x86_runtime(::std::uint_least32_t crc, ::std::byte const *p, ::std::size_t len) noexcept
{
	constexpr ::std::size_t fold_min{opt == crc32_option::crc32 ? 16u : 256u};
#if defined(__AVX2__) && defined(__VPCLMULQDQ__) && defined(FAST_IO_INTRINSICS_HAS_VPCLMUL)
	if (len >= fold_min)
	{
		::std::size_t const full{len & ~::std::size_t{15u}};
		crc = crc32_fold_blocks_vpclmul<opt>(crc, p, full);
		p += full;
		len -= full;
	}
	if constexpr (opt == crc32_option::crc32c)
	{
		return crc32c_x86_sse42_tail(crc, p, len);
	}
	else
	{
		return crc32_sw_update<opt>(crc, p, len);
	}
#elif defined(__PCLMUL__) && defined(__SSE4_2__)
	if (len >= fold_min)
	{
		::std::size_t const full{len & ~::std::size_t{15u}};
#if defined(FAST_IO_INTRINSICS_HAS_VPCLMUL)
		if (len >= 256u && detect_x86_crc_isa() == x86_crc_isa_level::vpclmul_avx2)
		{
			crc = crc32_fold_blocks_vpclmul<opt>(crc, p, full);
		}
		else
#endif
		{
			crc = crc32_fold_blocks_pclmul<opt>(crc, p, full);
		}
		p += full;
		len -= full;
	}
	if constexpr (opt == crc32_option::crc32c)
	{
		return crc32c_x86_sse42_tail(crc, p, len);
	}
	else
	{
		return crc32_sw_update<opt>(crc, p, len);
	}
#else
	auto const lvl{detect_x86_crc_isa()};
#if defined(FAST_IO_INTRINSICS_HAS_VPCLMUL)
	if (lvl == x86_crc_isa_level::vpclmul_avx2)
	{
		if (len >= fold_min)
		{
			::std::size_t const full{len & ~::std::size_t{15u}};
			crc = crc32_fold_blocks_vpclmul<opt>(crc, p, full);
			p += full;
			len -= full;
		}
		if constexpr (opt == crc32_option::crc32c)
		{
			return crc32c_x86_sse42_tail(crc, p, len);
		}
		else
		{
			return crc32_sw_update<opt>(crc, p, len);
		}
	}
#endif
#if defined(FAST_IO_INTRINSICS_HAS_PCLMUL)
	if (lvl == x86_crc_isa_level::pclmul)
	{
		if (len >= fold_min)
		{
			::std::size_t const full{len & ~::std::size_t{15u}};
			crc = crc32_fold_blocks_pclmul<opt>(crc, p, full);
			p += full;
			len -= full;
		}
		if constexpr (opt == crc32_option::crc32c)
		{
			return crc32c_x86_sse42_tail(crc, p, len);
		}
		else
		{
			return crc32_sw_update<opt>(crc, p, len);
		}
	}
#endif
	if constexpr (opt == crc32_option::crc32c)
	{
		if (lvl >= x86_crc_isa_level::sse42)
		{
			return crc32c_x86_sse42_tail(crc, p, len);
		}
	}
	return crc32_sw_update<opt>(crc, p, len);
#endif
}

#if defined(FAST_IO_INTRINSICS_HAS_VPCLMUL)
#undef FAST_IO_INTRINSICS_HAS_VPCLMUL
#endif
#if defined(FAST_IO_INTRINSICS_HAS_PCLMUL)
#undef FAST_IO_INTRINSICS_HAS_PCLMUL
#endif

// ============================================================================
// AArch64 Hardware Acceleration (3-Way ILP `CRC32X` / `CRC32CX` + `AT_HWCAP`)
// ============================================================================

#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))

template <crc32_option opt>
[[nodiscard]] __attribute__((__target__("+crc"))) inline ::std::uint_least32_t
aarch64_crc32_u64(::std::uint_least32_t crc, ::std::uint_least64_t val) noexcept
{
	if constexpr (opt == crc32_option::crc32)
	{
#if FAST_IO_HAS_BUILTIN(__builtin_arm_crc32d)
		return __builtin_arm_crc32d(crc, val);
#elif FAST_IO_HAS_BUILTIN(__builtin_aarch64_crc32x)
		return __builtin_aarch64_crc32x(crc, val);
#else
		__asm__("crc32x %w0, %w0, %x1" : "+r"(crc) : "r"(val));
		return crc;
#endif
	}
	else
	{
#if FAST_IO_HAS_BUILTIN(__builtin_arm_crc32cd)
		return __builtin_arm_crc32cd(crc, val);
#elif FAST_IO_HAS_BUILTIN(__builtin_aarch64_crc32cx)
		return __builtin_aarch64_crc32cx(crc, val);
#else
		__asm__("crc32cx %w0, %w0, %x1" : "+r"(crc) : "r"(val));
		return crc;
#endif
	}
}

template <crc32_option opt>
[[nodiscard]] __attribute__((__target__("+crc"))) inline ::std::uint_least32_t
aarch64_crc32_u32(::std::uint_least32_t crc, ::std::uint_least32_t val) noexcept
{
	if constexpr (opt == crc32_option::crc32)
	{
#if FAST_IO_HAS_BUILTIN(__builtin_arm_crc32w)
		return __builtin_arm_crc32w(crc, val);
#elif FAST_IO_HAS_BUILTIN(__builtin_aarch64_crc32w)
		return __builtin_aarch64_crc32w(crc, val);
#else
		__asm__("crc32w %w0, %w0, %w1" : "+r"(crc) : "r"(val));
		return crc;
#endif
	}
	else
	{
#if FAST_IO_HAS_BUILTIN(__builtin_arm_crc32cw)
		return __builtin_arm_crc32cw(crc, val);
#elif FAST_IO_HAS_BUILTIN(__builtin_aarch64_crc32cw)
		return __builtin_aarch64_crc32cw(crc, val);
#else
		__asm__("crc32cw %w0, %w0, %w1" : "+r"(crc) : "r"(val));
		return crc;
#endif
	}
}

template <crc32_option opt>
[[nodiscard]] __attribute__((__target__("+crc"))) inline ::std::uint_least32_t
aarch64_crc32_u8(::std::uint_least32_t crc, unsigned char val) noexcept
{
	if constexpr (opt == crc32_option::crc32)
	{
#if FAST_IO_HAS_BUILTIN(__builtin_arm_crc32b)
		return __builtin_arm_crc32b(crc, val);
#elif FAST_IO_HAS_BUILTIN(__builtin_aarch64_crc32b)
		return __builtin_aarch64_crc32b(crc, val);
#else
		::std::uint_least32_t v32{val};
		__asm__("crc32b %w0, %w0, %w1" : "+r"(crc) : "r"(v32));
		return crc;
#endif
	}
	else
	{
#if FAST_IO_HAS_BUILTIN(__builtin_arm_crc32cb)
		return __builtin_arm_crc32cb(crc, val);
#elif FAST_IO_HAS_BUILTIN(__builtin_aarch64_crc32cb)
		return __builtin_aarch64_crc32cb(crc, val);
#else
		::std::uint_least32_t v32{val};
		__asm__("crc32cb %w0, %w0, %w1" : "+r"(crc) : "r"(v32));
		return crc;
#endif
	}
}

template <crc32_option opt>
[[nodiscard]] __attribute__((__target__("+crc"))) inline ::std::uint_least32_t
crc32_arm64_hw(::std::uint_least32_t c32, ::std::byte const *p, ::std::size_t len) noexcept
{
	while (len >= 768u)
	{
		::std::uint_least32_t c0{c32}, c1{0u}, c2{0u};
		for (unsigned i{}; i != 32u; ++i)
		{
			auto const w0{::fast_io::details::load_le<::std::uint_least64_t>(p + i * 8u)};
			auto const w1{::fast_io::details::load_le<::std::uint_least64_t>(p + 256u + i * 8u)};
			auto const w2{::fast_io::details::load_le<::std::uint_least64_t>(p + 512u + i * 8u)};
			c0 = aarch64_crc32_u64<opt>(c0, w0);
			c1 = aarch64_crc32_u64<opt>(c1, w1);
			c2 = aarch64_crc32_u64<opt>(c2, w2);
		}
		c32 = crc32_shift_zeros<opt, 256u>(crc32_shift_zeros<opt, 256u>(c0) ^ c1) ^ c2;
		p += 768u;
		len -= 768u;
	}
	while (len >= 192u)
	{
		::std::uint_least32_t c0{c32}, c1{0u}, c2{0u};
		for (unsigned i{}; i != 8u; ++i)
		{
			auto const w0{::fast_io::details::load_le<::std::uint_least64_t>(p + i * 8u)};
			auto const w1{::fast_io::details::load_le<::std::uint_least64_t>(p + 64u + i * 8u)};
			auto const w2{::fast_io::details::load_le<::std::uint_least64_t>(p + 128u + i * 8u)};
			c0 = aarch64_crc32_u64<opt>(c0, w0);
			c1 = aarch64_crc32_u64<opt>(c1, w1);
			c2 = aarch64_crc32_u64<opt>(c2, w2);
		}
		c32 = crc32_shift_zeros<opt, 64u>(crc32_shift_zeros<opt, 64u>(c0) ^ c1) ^ c2;
		p += 192u;
		len -= 192u;
	}
	while (len >= 8u)
	{
		c32 = aarch64_crc32_u64<opt>(c32, ::fast_io::details::load_le<::std::uint_least64_t>(p));
		p += 8u;
		len -= 8u;
	}
	if (len >= 4u)
	{
		c32 = aarch64_crc32_u32<opt>(c32, ::fast_io::details::load_le<::std::uint_least32_t>(p));
		p += 4u;
		len -= 4u;
	}
	while (len != 0u)
	{
		c32 = aarch64_crc32_u8<opt>(c32, ::std::to_integer<unsigned char>(*p));
		++p;
		--len;
	}
	return c32;
}

[[nodiscard]] inline bool arm64_has_crc32_hw() noexcept
{
#if defined(__ARM_FEATURE_CRC32)
	return true;
#elif defined(FAST_IO_INTRINSICS_CRC32_LINUX_AUXV)
	static bool const cached{(::getauxval(AT_HWCAP) & (1UL << 7u)) != 0UL};
	return cached;
#else
	return false;
#endif
}

#endif

/** @brief Unified raw (pre-inverted / post-uninverted) CRC32 / CRC32C accumulator across any 1-byte pointer. */
template <crc32_option opt, typename ByteLike>
	requires(sizeof(ByteLike) == 1u &&
			 (::std::integral<::std::remove_cv_t<ByteLike>> ||
			  ::std::same_as<::std::remove_cv_t<ByteLike>, ::std::byte>))
[[nodiscard]] inline constexpr ::std::uint_least32_t
crc32_update_raw(::std::uint_least32_t crc_raw, ByteLike const *data, ::std::size_t len) noexcept
{
	if (data == nullptr || len == 0u)
	{
		return crc_raw;
	}
	FAST_IO_IF_CONSTEVAL
	{
		return crc32_sw_update<opt>(crc_raw, data, len);
	}
	auto const *const bytes{reinterpret_cast<::std::byte const *>(data)};
#if (defined(__x86_64__) || defined(__i386__)) && (defined(__GNUC__) || defined(__clang__)) && \
	defined(__CHAR_BIT__) && __CHAR_BIT__ == 8
	return crc32_x86_runtime<opt>(crc_raw, bytes, len);
#elif defined(_MSC_VER) && !defined(__clang__) && (defined(_M_X64) || defined(_M_IX86))
	if constexpr (opt == crc32_option::crc32c)
	{
#if defined(__SSE4_2__) || defined(__AVX__)
		::std::byte const *p{bytes};
		::std::size_t rem{len};
#if defined(_M_X64)
		unsigned __int64 c64{crc_raw};
		while (rem >= 8u)
		{
			unsigned __int64 w{};
			__builtin_memcpy(&w, p, 8u);
			c64 = _mm_crc32_u64(c64, w);
			p += 8u;
			rem -= 8u;
		}
		crc_raw = static_cast<::std::uint_least32_t>(c64);
#endif
		while (rem != 0u)
		{
			crc_raw = _mm_crc32_u8(crc_raw, ::std::to_integer<unsigned char>(*p));
			++p;
			--rem;
		}
		return crc_raw;
#endif
	}
	return crc32_sw_update<opt>(crc_raw, bytes, len);
#elif defined(__aarch64__) && (defined(__GNUC__) || defined(__clang__))
	if (arm64_has_crc32_hw()) [[likely]]
	{
		return crc32_arm64_hw<opt>(crc_raw, bytes, len);
	}
	return crc32_sw_update<opt>(crc_raw, bytes, len);
#else
	return crc32_sw_update<opt>(crc_raw, bytes, len);
#endif
}

template <crc32_option opt, typename ByteLike>
[[nodiscard]] inline constexpr ::std::uint_least32_t
crc32_extend(::std::uint_least32_t prev_crc, ByteLike const *data, ::std::size_t len) noexcept
{
	return crc32_update_raw<opt>(prev_crc ^ 0xFFFFFFFFu, data, len) ^ 0xFFFFFFFFu;
}

template <crc32_option opt, typename ByteLike>
[[nodiscard]] inline constexpr ::std::uint_least32_t
crc32_compute(ByteLike const *data, ::std::size_t len) noexcept
{
	return crc32_extend<opt>(0u, data, len);
}

} // namespace crc32_kernels

} // namespace fast_io::details

#undef FAST_IO_INTRINSICS_HAS_VPCLMUL
#undef FAST_IO_INTRINSICS_CRC32_LINUX_AUXV
