#pragma once

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC system_header
#endif

// Clang recognizes the __bf16 spelling on every target, but referencing it is a hard error when the selected ISA
// lacks a BFloat16 type. Clang does not provide a target-aware __has_feature query for this extension, so keep every
// reference behind the target and feature combinations verified by the compiler driver. Before Clang 17, the targets
// that exposed __bf16 only provided its storage-only form, which cannot perform the float conversions fast_io needs.
// ARM64EC uses its own target macro instead of __aarch64__. RISC-V, LoongArch, and SPIR/SPIR-V gain the usable type in
// Clang 18, 21, and 22 respectively. Arm soft-float drivers may still advertise CPU capability in __ARM_FP.
// __SOFTFP__ distinguishes that configuration from hard-float and softfp with hardware instructions.
// SPIR and SPIR-V expose LLVM's native `bfloat` scalar directly, including by-value scalar/aggregate transport, even
// though they do not define a CPU feature macro.
#if defined(__clang__) && !defined(__STDCPP_BFLOAT16_T__) &&                                      \
	(((defined(__aarch64__) || defined(__arm64ec__) || defined(__AMDGCN__) ||                     \
	   defined(__NVPTX__)) &&                                                                     \
	  __clang_major__ >= 17) ||                                                                   \
	 (defined(__riscv) && __clang_major__ >= 18) ||                                               \
	 ((defined(__SPIR__) || defined(__SPIRV__)) && __clang_major__ >= 22) ||                      \
	 ((defined(__x86_64__) || defined(__i386__)) && defined(__SSE2__) && __clang_major__ >= 17 && \
	  !(defined(__arm64ec__) || defined(_M_ARM64EC))) ||                                          \
	 (defined(__arm__) && defined(__ARM_FP) && !defined(__SOFTFP__) && __clang_major__ >= 17) ||  \
	 (defined(__loongarch__) && __clang_major__ >= 21))
#define FAST_IO_CLANG_HAS_BFLOAT16_TYPE 1
#endif

// C++23 standardizes the `_Float64` spelling through `__STDCPP_FLOAT64_T__`.
// GCC 13 and later also expose the same distinct IEC 60559 type in C++20, but
// do not set that language-version feature macro.  GCC 11 and 12 publish the
// FLT64 numeric macros while their C++ frontends do not provide the type; glibc
// may then macro-map `_Float64` to double, which would duplicate specializations.
// Admit the GNU extension only from the first frontend with a distinct type.
// Clang deliberately stays behind the standard macro because it rejects the
// spelling on current targets while publishing the generic numeric macros.
#if defined(__STDCPP_FLOAT64_T__) ||                               \
	(defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13 && \
	 defined(__FLT64_MANT_DIG__) && __FLT64_MANT_DIG__ == 53 &&    \
	 defined(__FLT64_MAX_EXP__) && __FLT64_MAX_EXP__ == 1024)
#define FAST_IO_HAS_FLOAT64_TYPE 1
#endif

// The optional IEEE binary32/64 conversion tables assume IEEE exponent encodings.
// DEC F/D has a different exponent bias, a 56-bit double significand and no infinities.
#if defined(__FLT_MANT_DIG__) && defined(__FLT_MAX_EXP__) && defined(__DBL_MANT_DIG__) && defined(__DBL_MAX_EXP__) && \
	__FLT_MANT_DIG__ == 24 && __FLT_MAX_EXP__ == 127 && __DBL_MANT_DIG__ == 56 && __DBL_MAX_EXP__ == 127
#define FAST_IO_DETAIL_DEC_F_D_FLOAT
#endif

namespace fast_io::details
{
/** @brief Aligns hot static tables and entry points within the target object format's alignment limit.
 * @details A 64-byte placement is a layout optimization. DJGPP COFF represents alignments up to 16 bytes;
 * PDP-11 a.out uses its natural data alignment. The stored values and formatter concepts are identical.
 */
inline constexpr ::std::size_t hot_table_alignment{
#if defined(__DJGPP__)
	16u
#elif defined(__pdp11__) || defined(pdp11)
	alignof(::std::max_align_t)
#else
	64u
#endif
};
} // namespace fast_io::details

namespace fast_io
{

// All compilers have supported bit_cast but most people are stick with GCC 10. We provide emulation currently.
template <typename To, typename From>
	requires(sizeof(To) == sizeof(From) && ::std::is_trivially_copyable_v<To> && ::std::is_trivial_v<From>)
inline
#if __cpp_lib_bit_cast >= 201806L
	constexpr
#endif
	To
	bit_cast(From const &src) noexcept
{
#if __cpp_lib_bit_cast >= 201806L
	return ::std::bit_cast<To>(src);
#else
	To dst;
#if FAST_IO_HAS_BUILTIN(__builtin_memcpy)
	__builtin_memcpy
#else
	::std::memcpy
#endif
		(__builtin_addressof(dst), __builtin_addressof(src), sizeof(To));
	return dst;
#endif
}

/*
Since many toolchains do not provide lock_guard. Let's implement it by ourselves based on libstdc++'s lock_guard
https://github.com/gcc-mirror/gcc/blob/53046f072c6e92aa4ba4594c992fe31d89e223ed/libstdc%2B%2B-v3/include/bits/std_mutex.h#L152
*/

template <typename mutx_type>
struct io_lock_guard
{
	using mutex_type = mutx_type;
	mutex_type &device;
	inline explicit constexpr io_lock_guard(mutex_type &m) noexcept
		: device(m)
	{
		device.lock();
	}

	inline
#if __cpp_constexpr >= 201907L
		constexpr
#endif
		~io_lock_guard() noexcept
	{
		device.unlock();
	}

	inline io_lock_guard(io_lock_guard const &) = delete;
	inline io_lock_guard &operator=(io_lock_guard const &) = delete;
};

template <typename stream_type>
struct io_flush_guard
{
	using handle_type = stream_type;
	handle_type &device;
	inline explicit constexpr io_flush_guard(handle_type &m) noexcept
		: device(m)
	{}

	inline
#if __cpp_constexpr >= 201907L
		constexpr
#endif
		~io_flush_guard() noexcept
	{
#if (defined(_MSC_VER) && _HAS_EXCEPTIONS != 0) || (!defined(_MSC_VER) && __cpp_exceptions)
#if __cpp_exceptions
		try
		{
#endif
#endif
			flush(device);
#if (defined(_MSC_VER) && _HAS_EXCEPTIONS != 0) || (!defined(_MSC_VER) && __cpp_exceptions)
#if __cpp_exceptions
		}
		catch (...)
		{
		}
#endif
#endif
	}
	inline io_flush_guard(io_flush_guard const &) = delete;
	inline io_flush_guard &operator=(io_flush_guard const &) = delete;
};

namespace details
{

template <typename T>
using my_make_signed_t =
#ifdef __SIZEOF_INT128__
	::std::conditional_t<
		::std::same_as<::std::remove_cv_t<T>, __int128_t> || ::std::same_as<::std::remove_cv_t<T>, __uint128_t>,
		::std::conditional_t<
			::std::same_as<::std::remove_cv_t<T>, __int128_t>, T,
			::std::conditional_t<::std::same_as<T, __uint128_t const volatile>, __int128_t const volatile,
								 ::std::conditional_t<::std::same_as<T, __uint128_t const>, __int128_t const,
													  ::std::conditional_t<::std::same_as<T, __uint128_t volatile>,
																		   __int128_t volatile, __int128_t>>>>,
		::std::make_signed_t<::std::conditional_t<::std::same_as<::std::remove_cv_t<T>, __int128_t> ||
													  ::std::same_as<::std::remove_cv_t<T>, __uint128_t>,
												  int, T>>>;
#else
	::std::make_signed_t<T>;
#endif
template <typename T>
using my_make_unsigned_t =
#ifdef __SIZEOF_INT128__
	::std::conditional_t<
		::std::same_as<::std::remove_cv_t<T>, __int128_t> || ::std::same_as<::std::remove_cv_t<T>, __uint128_t>,
		::std::conditional_t<
			::std::same_as<::std::remove_cv_t<T>, __uint128_t>, T,
			::std::conditional_t<::std::same_as<T, __int128_t const volatile>, __uint128_t const volatile,
								 ::std::conditional_t<::std::same_as<T, __int128_t const>, __uint128_t const,
													  ::std::conditional_t<::std::same_as<T, __int128_t volatile>,
																		   __uint128_t volatile, __uint128_t>>>>,
		::std::make_unsigned_t<::std::conditional_t<::std::same_as<::std::remove_cv_t<T>, __int128_t> ||
														::std::same_as<::std::remove_cv_t<T>, __uint128_t>,
													int, T>>>;
#else
	::std::make_unsigned_t<T>;
#endif

template <typename T>
concept my_integral =
	::std::integral<T>
#ifdef __SIZEOF_INT128__
	|| ::std::same_as<::std::remove_cv_t<T>, __uint128_t> || ::std::same_as<::std::remove_cv_t<T>, __int128_t>
#endif
	;

// Character code-unit types are a special case: they satisfy ::std::integral,
// but fast_io also treats them as characters. Keep them split from ordinary
// numeric integrals so default printing does not accidentally format 'x' as 120.
template <typename T>
concept character_integral =
	::std::same_as<::std::remove_cvref_t<T>, char> || ::std::same_as<::std::remove_cvref_t<T>, wchar_t> ||
	::std::same_as<::std::remove_cvref_t<T>, char8_t> || ::std::same_as<::std::remove_cvref_t<T>, char16_t> ||
	::std::same_as<::std::remove_cvref_t<T>, char32_t>;

template <typename T>
concept non_character_integral = my_integral<T> && !character_integral<T>;

template <typename T>
concept my_signed_integral = ::std::signed_integral<T>
#ifdef __SIZEOF_INT128__
							 || ::std::same_as<::std::remove_cv_t<T>, __int128_t>
#endif
	;
template <typename T>
concept my_unsigned_integral = my_integral<T> && !my_signed_integral<T>;

template <typename T>
concept my_floating_point = ::std::floating_point<T>
#ifdef __SIZEOF_FLOAT16__
							|| ::std::same_as<::std::remove_cv_t<T>, __float16>
#endif
#ifdef __SIZEOF_FLOAT80__
							|| ::std::same_as<::std::remove_cv_t<T>, __float80>
#endif
#ifdef __SIZEOF_FLOAT128__
							|| ::std::same_as<::std::remove_cv_t<T>, __float128>
#endif
#if defined(FAST_IO_CLANG_HAS_BFLOAT16_TYPE)
							|| ::std::same_as<::std::remove_cv_t<T>, __bf16>
#endif
// The standard bf16 literal suffix belongs to C++23.  GCC exposes the
// underlying __bf16 type in C++20 as a vendor extension, but diagnosing the
// suffix under -Wpedantic would make the type concept unusable in that mode.
// Keep the standardized literal spelling only in its feature-macro domain;
// the following GCC branch names the identical vendor type directly.
#if defined(__STDCPP_BFLOAT16_T__)
							|| ::std::same_as<::std::remove_cv_t<T>, decltype(0.0bf16)>
#endif
#if defined(__GNUC__) && !defined(__clang__) && defined(__BFLT16_MANT_DIG__) && \
	!defined(__STDCPP_BFLOAT16_T__)
							|| ::std::same_as<::std::remove_cv_t<T>, __bf16>
#endif
#if defined(__STDCPP_FLOAT16_T__) || defined(__FLT16_MANT_DIG__)
							|| ::std::same_as<::std::remove_cv_t<T>, _Float16>
#endif
#ifdef __STDCPP_FLOAT32_T__
							|| ::std::same_as<::std::remove_cv_t<T>, _Float32>
#endif
#if defined(FAST_IO_HAS_FLOAT64_TYPE)
							|| ::std::same_as<::std::remove_cv_t<T>, _Float64>
#endif
#ifdef __STDCPP_FLOAT128_T__
							|| ::std::same_as<::std::remove_cv_t<T>, _Float128>
#endif
	;

/**
 * Opt-in floating interchange formats provide their own I/O algorithms. Format
 * frontends need only classify the sign, finiteness and adjusted decimal exponent.
 * The binary arithmetic and IEC 60559 field algorithms keep their narrower concept.
 */
template <typename T>
struct interchange_floating_traits
{};

template <typename T>
concept interchange_floating = requires(::std::remove_cvref_t<T> value) {
	{ interchange_floating_traits<::std::remove_cvref_t<T>>::negative(value) } -> ::std::same_as<bool>;
	{ interchange_floating_traits<::std::remove_cvref_t<T>>::finite(value) } -> ::std::same_as<bool>;
	{ interchange_floating_traits<::std::remove_cvref_t<T>>::adjusted_exponent(value) } -> ::std::convertible_to<int>;
};

template <typename T>
concept floating_io_value = my_floating_point<T> || interchange_floating<T>;

/// @brief Selects floating I/O values that opt into a hexadecimal significand with a binary exponent.
template <typename T>
concept binary_floating_io_value = my_floating_point<T> ||
								   (interchange_floating<T> && requires {
									   requires interchange_floating_traits<::std::remove_cvref_t<T>>::radix == 2;
								   });

#ifdef __SIZEOF_INT128__
inline constexpr __uint128_t calculate_byteswap_ff(::std::size_t v) noexcept
{
	return static_cast<__uint128_t>(0xff) << (v * 8);
}
template <::std::size_t v>
inline constexpr __uint128_t uint128_t_bsv{calculate_byteswap_ff(v)};
#endif

template <typename U>
	requires(sizeof(U) == 1 || sizeof(U) == 2 || sizeof(U) == 4 || sizeof(U) == 8
#ifdef __SIZEOF_INT128__
			 || sizeof(U) == 16
#endif
			 )
inline constexpr U byte_swap_naive_impl(U a) noexcept
{
#ifdef __SIZEOF_INT128__
	if constexpr (sizeof(U) == 16)
	{
		return ((a & uint128_t_bsv<15>) >> 120) | ((a & uint128_t_bsv<14>) >> 104) | ((a & uint128_t_bsv<13>) >> 88) |
			   ((a & uint128_t_bsv<12>) >> 72) | ((a & uint128_t_bsv<11>) >> 56) | ((a & uint128_t_bsv<10>) >> 40) |
			   ((a & uint128_t_bsv<9>) >> 24) | ((a & uint128_t_bsv<8>) >> 8) | ((a & uint128_t_bsv<7>) << 8) |
			   ((a & uint128_t_bsv<6>) << 24) | ((a & uint128_t_bsv<5>) << 40) | ((a & uint128_t_bsv<4>) << 56) |
			   ((a & uint128_t_bsv<3>) << 72) | ((a & uint128_t_bsv<2>) << 88) | ((a & uint128_t_bsv<1>) << 104) |
			   ((a & uint128_t_bsv<0>) << 120);
	}
	else
#endif
		if constexpr (sizeof(U) == 8)
	{
		return ((a & 0xff00000000000000ULL) >> 56) | ((a & 0x00ff000000000000ULL) >> 40) |
			   ((a & 0x0000ff0000000000ULL) >> 24) | ((a & 0x000000ff00000000ULL) >> 8) |
			   ((a & 0x00000000ff000000ULL) << 8) | ((a & 0x0000000000ff0000ULL) << 24) |
			   ((a & 0x000000000000ff00ULL) << 40) | ((a & 0x00000000000000ffULL) << 56);
	}
	else if constexpr (sizeof(U) == 4)
	{
		return ((a & 0xff000000U) >> 24) | ((a & 0x00ff0000U) >> 8) | ((a & 0x0000ff00U) << 8) |
			   ((a & 0x000000ffU) << 24);
	}
	else if constexpr (sizeof(U) == 2)
	{
		return static_cast<U>(static_cast<unsigned>(((a & 0xff00) >> 8) | ((a & 0x00ff) << 8)));
	}
	else
	{
		return a;
	}
}

} // namespace details

template <details::my_unsigned_integral U>
inline constexpr U byte_swap(U a) noexcept
{
	if constexpr (sizeof(U) == 1)
	{
		return a;
	}
	else
	{
#if (defined(__GNUC__) || defined(__clang__))
#ifdef __SIZEOF_INT128__
		if constexpr (sizeof(U) == 16)
#if FAST_IO_HAS_BUILTIN(__builtin_bswap128)
			return __builtin_bswap128(a);
#else
		{
			::std::uint_least64_t high(__builtin_bswap64(static_cast<::std::uint_least64_t>(a >> 64)));
			::std::uint_least64_t low(__builtin_bswap64(static_cast<::std::uint_least64_t>(a)));
			return (static_cast<__uint128_t>(low) << 64) | static_cast<__uint128_t>(high);
		}
#endif
		else
#endif
			if constexpr (sizeof(U) == 8)
		{
			return __builtin_bswap64(a);
		}
		else if constexpr (sizeof(U) == 4)
		{
			return __builtin_bswap32(a);
		}
		else
		{
			return __builtin_bswap16(a);
		}
#else

#if __cpp_lib_is_constant_evaluated >= 201811L
		if (__builtin_is_constant_evaluated())
		{
			return details::byte_swap_naive_impl(a);
		}
		else
#endif
		{
#if defined(_MSC_VER)
			if constexpr (sizeof(U) == 8)
			{
				return _byteswap_uint64(a);
			}
			else if constexpr (sizeof(U) == 4)
			{
				return _byteswap_ulong(a);
			}
			else
			{
				return _byteswap_ushort(a);
			}
#else
			return details::byte_swap_naive_impl(a);
#endif
		}
#endif
	}
}

namespace details
{
/**
 * @brief Places an unsigned value into native storage with each byte in the requested wire order.
 * @details Uniform-endian machines need at most a byte-swap instruction. On a mixed-endian machine
 * an explicit representation also handles two-byte units whose byte order differs from the word order.
 * On PDP-11 both wire permutations are involutions, so the same operation also decodes a loaded word.
 */
template <::std::endian Order, my_unsigned_integral U>
inline constexpr U ordered_integer(U value) noexcept
{
	if constexpr (sizeof(U) == 1 || Order == ::std::endian::native)
	{
		return value;
	}
	else if constexpr (::std::endian::native == ::std::endian::little || ::std::endian::native == ::std::endian::big)
	{
		return ::fast_io::byte_swap(value);
	}
	else
	{
		::fast_io::freestanding::array<unsigned char, sizeof(U)> bytes{};
		for (::std::size_t i{}; i != sizeof(U); ++i)
		{
			bytes[Order == ::std::endian::little ? i : sizeof(U) - 1 - i] = static_cast<unsigned char>(value);
			value >>= ::std::numeric_limits<unsigned char>::digits;
		}
		return ::std::bit_cast<U>(bytes);
	}
}
} // namespace details

/** @brief Converts between native unsigned representation and most-significant-byte-first wire order. */
template <details::my_unsigned_integral U>
inline constexpr U big_endian(U u) noexcept
{
	return details::ordered_integer<::std::endian::big>(u);
}

/** @brief Converts between native unsigned representation and least-significant-byte-first wire order. */
template <details::my_unsigned_integral U>
inline constexpr U little_endian(U u) noexcept
{
	return details::ordered_integer<::std::endian::little>(u);
}

namespace details
{

template <::std::endian Order, my_unsigned_integral U, typename ByteLike>
	requires(sizeof(ByteLike) == 1u &&
			 (::std::integral<::std::remove_cv_t<ByteLike>> ||
			  ::std::same_as<::std::remove_cv_t<ByteLike>, ::std::byte>))
[[nodiscard]] inline constexpr U load_ordered_word(ByteLike const *src) noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		U v{};
		for (::std::size_t i{}; i != sizeof(U); ++i)
		{
			::std::size_t const idx{Order == ::std::endian::little ? i : (sizeof(U) - 1u - i)};
			unsigned char b{};
			if constexpr (::std::same_as<::std::remove_cv_t<ByteLike>, ::std::byte>)
			{
				b = ::std::to_integer<unsigned char>(src[idx]);
			}
			else
			{
				b = static_cast<unsigned char>(src[idx]);
			}
			v |= static_cast<U>(b) << (i * 8u);
		}
		return v;
	}
	U raw{};
#if FAST_IO_HAS_BUILTIN(__builtin_memcpy)
	__builtin_memcpy(__builtin_addressof(raw), src, sizeof(U));
#else
	::std::memcpy(__builtin_addressof(raw), src, sizeof(U));
#endif
	return ordered_integer<Order>(raw);
}

template <::std::endian Order, my_unsigned_integral U, typename ByteLike>
	requires(sizeof(ByteLike) == 1u && !::std::is_const_v<ByteLike> &&
			 (::std::integral<ByteLike> || ::std::same_as<ByteLike, ::std::byte>))
inline constexpr void store_ordered_word(ByteLike *dst, U value) noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != sizeof(U); ++i)
		{
			::std::size_t const idx{Order == ::std::endian::little ? i : (sizeof(U) - 1u - i)};
			unsigned char const b{static_cast<unsigned char>((value >> (i * 8u)) & 0xFFu)};
			if constexpr (::std::same_as<ByteLike, ::std::byte>)
			{
				dst[idx] = static_cast<::std::byte>(b);
			}
			else
			{
				dst[idx] = static_cast<ByteLike>(b);
			}
		}
		return;
	}
	U const wire{ordered_integer<Order>(value)};
#if FAST_IO_HAS_BUILTIN(__builtin_memcpy)
	__builtin_memcpy(dst, __builtin_addressof(wire), sizeof(U));
#else
	::std::memcpy(dst, __builtin_addressof(wire), sizeof(U));
#endif
}

template <my_unsigned_integral U, typename ByteLike>
[[nodiscard]] inline constexpr U load_le(ByteLike const *src) noexcept
{
	return load_ordered_word<::std::endian::little, U>(src);
}

template <my_unsigned_integral U, typename ByteLike>
inline constexpr void store_le(ByteLike *dst, U value) noexcept
{
	store_ordered_word<::std::endian::little, U>(dst, value);
}

template <my_unsigned_integral U, typename ByteLike>
[[nodiscard]] inline constexpr U load_be(ByteLike const *src) noexcept
{
	return load_ordered_word<::std::endian::big, U>(src);
}

template <my_unsigned_integral U, typename ByteLike>
inline constexpr void store_be(ByteLike *dst, U value) noexcept
{
	store_ordered_word<::std::endian::big, U>(dst, value);
}

} // namespace details

namespace details
{

template <typename range_type>
inline
#if (__cpp_if_consteval >= 202106L || __cpp_lib_is_constant_evaluated >= 201811L) && __cpp_lib_bit_cast >= 201806L
	constexpr
#endif
	void
	compile_time_type_punning_copy_n(range_type const *first, ::std::size_t bytes, ::std::byte *out)
{
#if __cpp_lib_bit_cast >= 201806L
	if (__builtin_is_constant_evaluated())
	{
		if constexpr (::std::same_as<range_type, ::std::byte>)
		{
			for (auto i{first}, e{first + bytes}; i != e; ++i)
			{
				*out = *i;
				++out;
			}
		}
		else
		{
			auto j{out};
			auto first_end{first + bytes / sizeof(range_type)};
			for (auto i{first}; i != first_end; ++i)
			{
				::fast_io::freestanding::array<::std::byte, sizeof(range_type)> arr{
					::std::bit_cast<::fast_io::freestanding::array<::std::byte, sizeof(range_type)>>(*i)};
				j = non_overlapped_copy_n(arr.data(), arr.size(), j);
			}
		}
	}
	else
#endif
	{
		if (bytes) [[likely]]
		{
			my_memcpy(out, first, bytes);
		}
	}
}

template <::std::input_or_output_iterator output_iter, typename T>
	requires(::std::is_trivially_copyable_v<T> && sizeof(T) <= sizeof(::std::uintmax_t))
inline constexpr output_iter my_fill_n(output_iter first, ::std::size_t count, T value)
{
	if (__builtin_is_constant_evaluated())
	{
		::fast_io::freestanding::fill_n(first, count, value);
	}
	else
	{
		using output_value_type = ::std::iter_value_t<output_iter>;
		if constexpr (::std::contiguous_iterator<output_iter> && ::std::is_trivially_copyable_v<output_value_type> &&
					  ::std::integral<output_value_type> && sizeof(output_value_type) == 1)
		{
			if (count) [[likely]]
			{
				my_memset(::std::to_address(first), static_cast<int>(value), count);
			}
			return first + count;
		}
		else
		{
			::fast_io::freestanding::fill_n(first, count, value);
		}
	}
	return first + count;
}

template <::std::forward_iterator fwd_iter, typename T>
	requires(::std::is_trivially_copyable_v<T> && sizeof(T) <= sizeof(::std::uintmax_t))
inline constexpr void my_fill(fwd_iter first, fwd_iter last, T value)
{
	using fwd_iter_value_type = ::std::iter_value_t<fwd_iter>;
	if constexpr (::std::contiguous_iterator<fwd_iter> && ::std::is_trivially_copyable_v<fwd_iter_value_type> &&
				  ::std::integral<fwd_iter_value_type> && sizeof(fwd_iter_value_type) == 1)
	{
		::fast_io::freestanding::fill_n(first, last - first, value);
	}
	else
	{
		::fast_io::freestanding::fill(first, last, value);
	}
}

template <::std::integral char_type, ::std::size_t n>
	requires(n != 0)
inline constexpr ::std::size_t string_literal_size(char_type const (&)[n])
{
	return n - 1;
}

template <::std::integral char_type, ::std::size_t n, ::std::random_access_iterator output_iter>
	requires(n != 0)
inline constexpr output_iter copy_string_literal(char_type const (&s)[n], output_iter result)
{
	details::non_overlapped_copy_n(s, n - 1, result);
	return result + (n - 1);
}

template <::std::input_or_output_iterator output_iter>
inline constexpr output_iter copy_scatter(basic_io_scatter_t<::std::iter_value_t<output_iter>> scatter,
										  output_iter result)
{
	return details::non_overlapped_copy_n(scatter.base, scatter.len, result);
}

template <my_integral T>
inline constexpr T compile_time_pow(T base, ::std::size_t pow) noexcept
{
	T t = 1;
	for (::std::size_t i{}; i != pow; ++i)
	{
		t *= base;
	}
	return t;
}

template <my_integral T, ::std::size_t base, ::std::size_t pow>
inline constexpr T compile_pow_n{::fast_io::details::compile_time_pow<::std::remove_cvref_t<T>>(static_cast<T>(base), pow)};

template <my_integral T, ::std::size_t pow>
inline constexpr T compile_pow10{::fast_io::details::compile_pow_n<T, 10, pow>};

template <my_integral T, ::std::size_t pow>
inline constexpr T compile_pow5{::fast_io::details::compile_pow_n<T, 5, pow>};

template <my_integral T, ::std::size_t pow>
inline constexpr T compile_pow2{::fast_io::details::compile_pow_n<T, 2, pow>};


inline constexpr bool is_wasi_environment{
#ifdef __wasi__
	true
#endif
};

using optimal_print_unsigned_type =
	::std::conditional_t<is_wasi_environment, ::std::uint_least64_t,
						 ::std::conditional_t<(sizeof(::std::size_t) < sizeof(unsigned)), unsigned, ::std::size_t>>;

template <typename T>
inline constexpr bool need_seperate_print{(sizeof(T) > sizeof(optimal_print_unsigned_type)) &&
										  (sizeof(T) % sizeof(optimal_print_unsigned_type) == 0) &&
										  (sizeof(T) / sizeof(optimal_print_unsigned_type) == 2)};

/*
Formal Proof — O(1) Log2-Guided Radix-b Digit Count (3 <= b <= 36)
==================================================================
Let b in [3, 36] be a non-power-of-two radix and u in [1, 2^64 - 1] have binary
bit-width k = 64 - countl_zero(u) in [1, 64], so 2^(k-1) <= u < 2^k.
Because log_b(2^k / 2^(k-1)) = log_b(2) <= log_3(2) = 0.6309297... < 1, the
half-open binade [2^(k-1), 2^k) can contain AT MOST ONE integer power b^d:
  - Let d(k) = digits_b(2^(k-1)) = floor((k - 1) * log_b(2)) + 1.
  - Every u in [2^(k-1), 2^k) satisfies digits_b(u) in {d(k), d(k) + 1}.
  - If b^(d(k)) < 2^k, define T(k) = b^(d(k)) - 1 in [2^(k-1), 2^k - 1]; then
	u >= b^(d(k)) <=> u > T(k).
  - Otherwise no power of b lies in (2^(k-1), 2^k), so define T(k) = 2^64 - 1;
	then u > T(k) is identically false over all uint64_t u.
For u = 0, u | 1 == 1 gives k = 1, d(1) = 1, and T(1) = b - 1 >= 2, so 0 > T(1)
is false and the formula returns 1.  Hence digits_b(u) = d(k) + [u > T(k)] is
exact for all u in [0, 2^64 - 1] in three branchless operations without loops
or divisions.
*/
template <::std::uint_least32_t base>
	requires(3u <= base && base <= 36u)
struct radix_log2_length_table_t
{
	::std::uint_least8_t min_digits[64]{};
	::std::uint_least64_t threshold_minus_one[64]{};
};

template <::std::uint_least32_t base>
	requires(3u <= base && base <= 36u)
inline constexpr radix_log2_length_table_t<base> radix_log2_length_table{[]() consteval noexcept {
	radix_log2_length_table_t<base> table{};
	constexpr ::std::uint_least64_t u64_max{~static_cast<::std::uint_least64_t>(0u)};
	for (unsigned clz{}; clz != 64u; ++clz)
	{
		unsigned const bit_width{64u - clz};
		::std::uint_least64_t const binade_min{static_cast<::std::uint_least64_t>(1u) << (bit_width - 1u)};
		::std::uint_least8_t d{1u};
		::std::uint_least64_t pow_b{1u};
		bool overflow{};
		while (pow_b <= binade_min / base)
		{
			pow_b *= base;
			++d;
		}
		if (pow_b <= u64_max / base)
		{
			pow_b *= base;
		}
		else
		{
			overflow = true;
		}
		table.min_digits[clz] = d;
		table.threshold_minus_one[clz] = overflow ? u64_max : (pow_b - 1u);
	}
	return table;
}()};

#if defined(__SIZEOF_INT128__)
/*
Theorem Int128-Log10 (Branchless 128-bit Base-10 Digit Count):
For every binade [2^(127 - clz), 2^(128 - clz) - 1] with 0 <= clz < 64, since
10 > 2^3 > 2, at most one power of ten 10^d can lie inside the binade. Storing
min_digits[clz] = floor(log10(2^(127 - clz))) + 1 and threshold_minus_one[clz] = 10^d - 1
determines the exact decimal digit length of any value >= 2^64 in O(1) without
serial branches:
	digits(v) = min_digits[clz] + (threshold_minus_one[clz] < v).

Theorem Int128-Div1e19 (Exact Odd-Factor 128-bit Reciprocal Division by 10^19):
Factor 10^19 = 2^19 * 5^19 where 2^44 < 5^19 = 19073486328125 < 2^45.
For any 0 <= n < 2^128, let n' = floor(n / 2^19) < 2^109 and
M = floor(2^172 / 5^19) + 1 < 2^128. Writing M * 5^19 = 2^172 + r gives
1 <= r < 5^19 < 2^45, whence for every 0 <= n' < 2^109:
	0 <= n' * M / 2^172 - n' / 5^19 < (n' * r) / 2^172 < 2^154 / 2^172 = 2^-18 < 1 / 5^19.
Therefore floor(n / 10^19) == floor(((n >> 19) * M) / 2^172) identically on the
entire [0, 2^128 - 1] domain with zero branches and zero __udivti3 calls.
*/
struct u128_high_base10_length_table_t
{
	__uint128_t threshold_minus_one[64]{};
	::std::uint_least8_t min_digits[64]{};
};

inline constexpr u128_high_base10_length_table_t u128_high_base10_length_table{[]() consteval noexcept {
	u128_high_base10_length_table_t table{};
	constexpr __uint128_t u128_max{~static_cast<__uint128_t>(0u)};
	for (unsigned clz{}; clz != 64u; ++clz)
	{
		unsigned const bit_width{128u - clz};
		__uint128_t const binade_min{static_cast<__uint128_t>(1u) << (bit_width - 1u)};
		::std::uint_least8_t d{1u};
		__uint128_t pow10{1u};
		bool overflow{};
		while (pow10 <= binade_min / 10u)
		{
			pow10 *= 10u;
			++d;
		}
		if (pow10 <= u128_max / 10u)
		{
			pow10 *= 10u;
		}
		else
		{
			overflow = true;
		}
		table.min_digits[clz] = d;
		table.threshold_minus_one[clz] = overflow ? u128_max : (pow10 - 1u);
	}
	return table;
}()};

struct u128_divmod_1e19_result
{
	__uint128_t quotient;
	::std::uint_least64_t remainder;
};

inline constexpr __uint128_t u128_div_1e19_odd_multiplier{[]() consteval noexcept {
	constexpr ::std::uint_least64_t divisor{UINT64_C(10000000000000000000)};
	constexpr ::std::uint_least64_t odd_div{UINT64_C(19073486328125)};
	static_assert((odd_div << 19u) == divisor);
	constexpr __uint128_t hi_num{static_cast<__uint128_t>(1u) << 108u};
	constexpr __uint128_t q_hi{hi_num / odd_div};
	constexpr __uint128_t r_hi{hi_num % odd_div};
	constexpr __uint128_t q_lo{(r_hi << 64u) / odd_div};
	return (q_hi << 64u) + q_lo + 1u;
}()};

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr u128_divmod_1e19_result
divmod_1e19_u128(__uint128_t n) noexcept
{
	constexpr ::std::uint_least64_t divisor{UINT64_C(10000000000000000000)};
	__uint128_t const a{n >> 19u};
	constexpr ::std::uint_least64_t b0{static_cast<::std::uint_least64_t>(u128_div_1e19_odd_multiplier)};
	constexpr ::std::uint_least64_t b1{static_cast<::std::uint_least64_t>(u128_div_1e19_odd_multiplier >> 64u)};
	auto const a0{static_cast<::std::uint_least64_t>(a)};
	auto const a1{static_cast<::std::uint_least64_t>(a >> 64u)};
	__uint128_t high_prod{};
	if (a1 == 0u)
	{
		auto const p00{static_cast<__uint128_t>(a0) * b0};
		auto const p01{static_cast<__uint128_t>(a0) * b1};
		auto const mid{(p00 >> 64u) + static_cast<::std::uint_least64_t>(p01)};
		high_prod = (p01 >> 64u) + (mid >> 64u);
	}
	else
	{
		auto const p00{static_cast<__uint128_t>(a0) * b0};
		auto const p01{static_cast<__uint128_t>(a0) * b1};
		auto const p10{static_cast<__uint128_t>(a1) * b0};
		auto const p11{static_cast<__uint128_t>(a1) * b1};
		auto const mid{(p00 >> 64u) + static_cast<::std::uint_least64_t>(p01) +
					   static_cast<::std::uint_least64_t>(p10)};
		high_prod = p11 + (p01 >> 64u) + (p10 >> 64u) + (mid >> 64u);
	}
	__uint128_t const q{high_prod >> 44u};
	auto const rem{static_cast<::std::uint_least64_t>(n - q * divisor)};
	return {q, rem};
}

static_assert(divmod_1e19_u128(static_cast<__uint128_t>(UINT64_C(10000000000000000000)) - 1u).quotient == 0u);
static_assert(divmod_1e19_u128(static_cast<__uint128_t>(UINT64_C(10000000000000000000))).quotient == 1u);
static_assert(divmod_1e19_u128(~static_cast<__uint128_t>(0u)).quotient ==
			  (~static_cast<__uint128_t>(0u)) / UINT64_C(10000000000000000000));
static_assert(divmod_1e19_u128(~static_cast<__uint128_t>(0u)).remainder ==
			  static_cast<::std::uint_least64_t>((~static_cast<__uint128_t>(0u)) % UINT64_C(10000000000000000000)));
#endif

template <::std::uint_least32_t base, bool ryu_mode = false,
		  ::std::size_t mx_size = ::std::numeric_limits<::std::size_t>::max(), my_unsigned_integral U>
inline constexpr ::std::size_t chars_len(U value) noexcept
{
	if constexpr (base == 10 && sizeof(U) <= 16)
	{
#if defined(__SIZEOF_INT128__)
		if constexpr (sizeof(U) == sizeof(__uint128_t))
		{
			::std::uint_least64_t const hi{static_cast<::std::uint_least64_t>(value >> 64u)};
			::std::size_t d{};
			if (hi == 0u)
			{
				::std::uint_least64_t const v{static_cast<::std::uint_least64_t>(value) | 1u};
				unsigned const clz{static_cast<unsigned>(::std::countl_zero(v))};
				auto const &tbl{radix_log2_length_table<10u>};
				d = static_cast<::std::size_t>(tbl.min_digits[clz]) +
					static_cast<::std::size_t>(tbl.threshold_minus_one[clz] < v);
			}
			else
			{
				unsigned const clz{static_cast<unsigned>(::std::countl_zero(hi))};
				auto const &tbl{u128_high_base10_length_table};
				d = static_cast<::std::size_t>(tbl.min_digits[clz]) +
					static_cast<::std::size_t>(tbl.threshold_minus_one[clz] < static_cast<__uint128_t>(value));
			}
			if constexpr (mx_size < 39u)
			{
				return d > mx_size ? mx_size : d;
			}
			else
			{
				return d;
			}
		}
		else
#endif
			if constexpr (sizeof(U) <= sizeof(::std::uint_least64_t))
		{
			::std::uint_least64_t const v{static_cast<::std::uint_least64_t>(value) | 1u};
			unsigned const clz{static_cast<unsigned>(::std::countl_zero(v))};
			auto const &tbl{radix_log2_length_table<10u>};
			::std::size_t const d{static_cast<::std::size_t>(tbl.min_digits[clz]) +
								  static_cast<::std::size_t>(tbl.threshold_minus_one[clz] < v)};
			if constexpr (mx_size < 20u)
			{
				return d > mx_size ? mx_size : d;
			}
			else
			{
				return d;
			}
		}
		return 1;
	}
	else if constexpr (base == 2u || base == 4u || base == 8u || base == 16u || base == 32u)
	{
		constexpr ::std::size_t bits{sizeof(U) * 8u};
#if defined(__SIZEOF_INT128__)
		if constexpr (sizeof(U) == sizeof(__uint128_t))
		{
			::std::uint_least64_t high{static_cast<::std::uint_least64_t>(value >> 64u)};
			constexpr ::std::uint_least64_t zero{};
			::std::size_t base2len;
			if (high == zero)
			{
				constexpr ::std::uint_least64_t one_constant{1};
				::std::uint_least64_t low{static_cast<::std::uint_least64_t>(value) | one_constant};
				constexpr ::std::size_t bitsdv2{bits >> 1u};
				base2len = bitsdv2 - static_cast<::std::size_t>(::std::countl_zero(low));
			}
			else
			{
				base2len = bits - static_cast<::std::size_t>(::std::countl_zero(high));
			}
			if constexpr (base == 2)
			{
				return base2len;
			}
			else
			{
				constexpr ::std::size_t one{1};
				constexpr ::std::size_t log2base{static_cast<::std::size_t>(::std::countr_zero(base))};
				return (base2len - one) / log2base + one;
			}
		}
		else
#endif
		{
			constexpr U one_constant{1};
			::std::size_t const base2len{
				bits - static_cast<::std::size_t>(::std::countl_zero(static_cast<U>(value | one_constant)))};
			if constexpr (base == 2)
			{
				return base2len;
			}
			else
			{
				constexpr ::std::size_t one{1};
				constexpr ::std::size_t log2base{static_cast<::std::size_t>(::std::countr_zero(base))};
				return (base2len - one) / log2base + one;
			}
		}
	}
	else
	{
		if constexpr (sizeof(U) <= sizeof(::std::uint_least64_t) &&
					  ::std::numeric_limits<::std::uint_least64_t>::digits == 64)
		{
			::std::uint_least64_t const u64{static_cast<::std::uint_least64_t>(value)};
			unsigned const clz{static_cast<unsigned>(::std::countl_zero(u64 | UINT64_C(1)))};
			auto const &tbl{::fast_io::details::radix_log2_length_table<base>};
			return static_cast<::std::size_t>(tbl.min_digits[clz]) +
				   static_cast<::std::size_t>(u64 > tbl.threshold_minus_one[clz]);
		}
		constexpr ::std::uint_least32_t base2(base * base);
		constexpr ::std::uint_least32_t base3(base2 * base);
		constexpr ::std::uint_least32_t base4(base3 * base);
		for (::std::size_t n(1);; n += 4)
		{
			if (value < base)
			{
				return n;
			}
			if (value < base2)
			{
				return n + 1;
			}
			if (value < base3)
			{
				return n + 2;
			}
			if (value < base4)
			{
				return n + 3;
			}
			value /= base4;
		}
	}
}

template <my_integral T>
inline constexpr my_make_unsigned_t<T> cal_int_max() noexcept
{
#if defined(_MSC_VER) && !defined(__clang__)
	return static_cast<my_make_unsigned_t<T>>(::std::numeric_limits<T>::max());
#else
	my_make_unsigned_t<T> n{};
	--n;
	if constexpr (my_signed_integral<T>)
	{
		n >>= 1;
	}
	return n;
#endif
}
template <my_integral T>
inline constexpr T get_int_max() noexcept
{
	constexpr T v{static_cast<T>(cal_int_max<T>())};
	return v;
}
template <my_integral T>
inline constexpr auto get_int_max_unsigned() noexcept
{
	constexpr my_make_unsigned_t<::std::remove_cvref_t<T>> v{
		static_cast<my_make_unsigned_t<::std::remove_cvref_t<T>>>(cal_int_max<::std::remove_cvref_t<T>>())};
	return v;
}
template <my_integral T, char8_t base = 10>
inline constexpr ::std::size_t cal_max_int_size() noexcept
{
	::std::size_t i{};
	auto n(get_int_max_unsigned<T>());
	for (; n; ++i)
	{
		n /= base;
	}
	return i;
}

template <my_integral T, char8_t base>
inline constexpr auto max_int_size_result{cal_max_int_size<T, base>()};

// static_assert(cal_max_int_size<::std::uint_least64_t,10>()==20);
// static_assert(cal_max_int_size<::std::uint_least32_t,10>()==10);
template <typename char_type, ::std::size_t N>
inline constexpr basic_io_scatter_t<char_type> tsc(char_type const (&a)[N]) noexcept
{
	return {a, N - 1};
}

template <typename char_type, ::std::size_t N>
inline constexpr ::std::size_t cal_array_size(char_type const (&)[N]) noexcept
{
	return N - 1;
}

template <::std::integral char_type, bool iobuf = false>
inline constexpr ::std::size_t cal_buffer_size()
{
#ifdef FAST_IO_BUFFER_SIZE
	static_assert(sizeof(char_type) <= FAST_IO_BUFFER_SIZE);
#endif
	if constexpr (iobuf)
	{
		return
#ifdef FAST_IO_BUFFER_SIZE
			FAST_IO_BUFFER_SIZE
#else
			131072u
#endif
			/ sizeof(char_type);
	}
	else
	{
		return
#ifdef FAST_IO_BUFFER_SIZE
			FAST_IO_BUFFER_SIZE // avoid BUFSIZ macro since it is a cancer and often set incorrectly
#else
#ifdef FAST_IO_TRANSMIT_ON_STACK
			4096
#else
			131072u
#endif
#endif
			/ sizeof(char_type);
	}
}
} // namespace details

} // namespace fast_io
