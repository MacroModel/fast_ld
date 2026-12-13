#pragma once

#include "../details/target.h"

namespace fast_io
{

namespace details
{

inline constexpr void crc32_to_byte_ptr_common_impl(::std::uint_least32_t crc_raw, ::std::byte *ptr) noexcept
{
	::fast_io::details::store_be<::std::uint_least32_t>(ptr, ~crc_raw);
}

template <crc32_option opt>
inline constexpr ::std::uint_least32_t calculate_crc32(::std::uint_least32_t crc, ::std::byte const *i,
													   ::std::byte const *ed) noexcept
{
	return ::fast_io::details::crc32_kernels::crc32_update_raw<opt>(
		crc, i, static_cast<::std::size_t>(ed - i));
}

template <crc32_option opt>
class basic_crc32_scalar_context
{
	::std::uint_least32_t crcv{0xffffffffu};

public:
	static inline constexpr ::std::size_t digest_size{sizeof(::std::uint_least32_t)};

	inline constexpr void update(::std::byte const *first, ::std::byte const *last) noexcept
	{
		crcv = calculate_crc32<opt>(crcv, first, last);
	}
	inline constexpr void reset() noexcept
	{
		crcv = 0xffffffffu;
	}
	inline constexpr ::std::uint_least32_t digest_value() const noexcept
	{
		return ~crcv;
	}
	inline constexpr void do_final() const noexcept
	{}
	inline constexpr void digest_to_byte_ptr(::std::byte *ptr) const noexcept
	{
		::fast_io::details::crc32_to_byte_ptr_common_impl(crcv, ptr);
	}
};

} // namespace details

using crc32_context = ::fast_io::details::basic_crc32_scalar_context<::fast_io::details::crc32_option::crc32>;
using crc32c_context = ::fast_io::details::basic_crc32_scalar_context<::fast_io::details::crc32_option::crc32c>;

} // namespace fast_io
