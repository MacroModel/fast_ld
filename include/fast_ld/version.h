#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <fast_io.h>
#include <fast_io_device.h>
#include <fast_io_dsal/string.h>
#include <fast_io_dsal/vector.h>

namespace fast_ld
{

/// @brief Atomic wrapper permitting `noexcept` move/copy during single-threaded `fast_io::containers::vector` growth
///        before parallel phases access the elements concurrently.
template <typename T>
struct movable_atomic : ::std::atomic<T>
{
	using ::std::atomic<T>::atomic;
	constexpr movable_atomic() noexcept : ::std::atomic<T>{T{}}
	{
	}
	constexpr movable_atomic(T v) noexcept : ::std::atomic<T>{v}
	{
	}
	movable_atomic(movable_atomic const &o) noexcept
		: ::std::atomic<T>{o.load(::std::memory_order_relaxed)}
	{
	}
	movable_atomic(movable_atomic &&o) noexcept
		: ::std::atomic<T>{o.load(::std::memory_order_relaxed)}
	{
	}
	movable_atomic &operator=(movable_atomic const &o) noexcept
	{
		this->store(o.load(::std::memory_order_relaxed), ::std::memory_order_relaxed);
		return *this;
	}
	movable_atomic &operator=(movable_atomic &&o) noexcept
	{
		this->store(o.load(::std::memory_order_relaxed), ::std::memory_order_relaxed);
		return *this;
	}
};

inline constexpr unsigned major_version{1u};
inline constexpr unsigned minor_version{0u};
inline constexpr unsigned patch_version{0u};

inline constexpr ::std::string_view version_banner{
	"fld 1.0.0 (fast_ld 1.0.0; fast_io native parallel linker; compatible with GNU ld)"};

inline constexpr ::std::string_view lld_compat_version_banner{
	"LLD 23.0.0 (fast_ld 1.0.0; fast_io native parallel linker; compatible with GNU linkers)"};

/// @brief Tracks whether the current driver invocation was entered via an `lld` persona (`ld.lld`, `lld`, `ld64.lld`, `lld-link`, `wasm-ld`).
[[nodiscard]] inline bool &driver_is_lld_persona() noexcept
{
	static bool v{false};
	return v;
}

[[nodiscard]] inline ::std::string_view active_version_banner() noexcept
{
	return driver_is_lld_persona() ? lld_compat_version_banner : version_banner;
}

enum class flavor : ::std::uint_least8_t
{
	auto_detect = 0,
	elf = 1,
	macho = 2,
	coff = 3,
	wasm = 4,
	aout = 5
};

enum class errc : ::std::uint_least8_t
{
	ok = 0,
	invalid_argument = 1,
	file_not_found = 2,
	corrupted_object = 3,
	unsupported_target = 4,
	duplicate_symbol = 5,
	undefined_symbol = 6,
	relocation_overflow = 7,
	unsupported_relocation = 8,
	linker_script_error = 9,
	lto_error = 10,
	io_failure = 11,
	internal_error = 12
};

[[nodiscard]] inline constexpr ::std::string_view errc_name(errc e) noexcept
{
	switch (e)
	{
	case errc::ok:
		return "ok";
	case errc::invalid_argument:
		return "invalid_argument";
	case errc::file_not_found:
		return "file_not_found";
	case errc::corrupted_object:
		return "corrupted_object";
	case errc::unsupported_target:
		return "unsupported_target";
	case errc::duplicate_symbol:
		return "duplicate_symbol";
	case errc::undefined_symbol:
		return "undefined_symbol";
	case errc::relocation_overflow:
		return "relocation_overflow";
	case errc::unsupported_relocation:
		return "unsupported_relocation";
	case errc::linker_script_error:
		return "linker_script_error";
	case errc::lto_error:
		return "lto_error";
	case errc::io_failure:
		return "io_failure";
	case errc::internal_error:
	default:
		return "internal_error";
	}
}

struct link_diagnostic
{
	errc code{errc::ok};
	::fast_io::containers::basic_string<char, ::fast_io::native_global_allocator> message{};
};

inline constexpr ::std::uintptr_t fast_ld_error_domain_value{0x464153544C444552ULL};

[[noreturn]] inline void throw_fld_error(errc code)
{
#if defined(__cpp_exceptions)
	throw ::fast_io::error{fast_ld_error_domain_value, static_cast<::std::uintptr_t>(code)};
#else
	::fast_io::fast_terminate();
#endif
}

} // namespace fast_ld

namespace fld = ::fast_ld;
