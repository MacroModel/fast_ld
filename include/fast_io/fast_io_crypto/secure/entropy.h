#pragma once

#include "../../fast_io_hosted.h"
#include "error.h"

#include "../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure::details
{

/** @brief Propagates key setup and provider failures through the active exception ABI. */
[[noreturn]] FAST_IO_GNU_COLD_NOINLINE inline void public_key_failure(errc code)
#if defined(__HERBCEPTIONS__)
	FAST_IO_HERBCEPTIONS_THROWS
#elif !defined(FAST_IO_CPP_EXCEPTIONS)
	noexcept
#endif
{
#if defined(__HERBCEPTIONS__)
	throw throws code;
#else
	fail(code);
#endif
}

/** @brief Enforces a public-key operation's precondition before performing the operation. */
FAST_IO_GNU_ALWAYS_INLINE inline void public_key_check(bool condition, errc code)
#if defined(__HERBCEPTIONS__)
	FAST_IO_HERBCEPTIONS_THROWS
#elif !defined(FAST_IO_CPP_EXCEPTIONS)
	noexcept
#endif
{
	if (!condition) [[unlikely]] { public_key_failure(code); }
}

/**
 * @brief Reads a complete range from the platform's cryptographic random device.
 * @details Linux getrandom waits for the kernel generator to initialize. Older
 * Linux kernels use the blocking random device. Interruptions are retried and
 * an unavailable or failing generator is a provider error.
 */
inline void public_key_random(::std::byte *out, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
#if defined(__linux__)
#if defined(__NR_getrandom)
	while (count != 0)
	{
		auto const read{::fast_io::system_call<__NR_getrandom, ::std::ptrdiff_t>(out, count, 0u)};
		if (read == -EINTR) { continue; }
		if (read == -ENOSYS) { break; }
		public_key_check(read > 0, errc::provider);
		out += read;
		count -= static_cast<::std::size_t>(read);
	}
	if (count == 0) { return; }
#endif
	::fast_io::posix_file source{u8"/dev/random", ::fast_io::open_mode::in};
#else
	::fast_io::native_white_hole source;
#endif
	::fast_io::operations::read_all_bytes(source, out, out + count);
}

} // namespace fast_io::secure::details

#include "../../fast_io_dsal/impl/misc/pop_macros.h"
