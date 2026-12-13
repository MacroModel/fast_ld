#pragma once

namespace fast_io
{

struct linux_statx_timestamp
{
	::std::int_least64_t tv_sec{};   // Seconds since the Epoch (UNIX time)
	::std::uint_least32_t tv_nsec{}; // Nanoseconds since tv_sec
	::std::int_least32_t reserved{}; // Explicit UAPI __s32 __reserved padding
};

static_assert(sizeof(linux_statx_timestamp) == 16u);

} // namespace fast_io
