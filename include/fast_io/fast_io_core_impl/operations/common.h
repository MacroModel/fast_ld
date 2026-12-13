#pragma once

/*
 * Shared primitive-operation progress helpers.
 *
 * Scatter prefix decomposition and device-specific scatter-count clamping are
 * centralized here so read, write, and transmit algorithms use identical
 * coordinate and limit rules. These helpers interpret already-valid primitive
 * descriptors; they neither create printable scatters nor perform IO.
 */

namespace fast_io
{

template <typename T>
inline constexpr io_scatter_status_t scatter_size_to_status(::std::size_t sz, basic_io_scatter_t<T> const *base,
															::std::size_t len) noexcept
{
	// Given the backend invariant sz <= sum(base[0..len).len), a scatter "some" result is a prefix decomposition:
	// position counts descriptors consumed in full, and position_in_scatter counts elements consumed from the first
	// incomplete descriptor. Subtracting complete lengths proves that the returned pair denotes exactly sz elements,
	// without changing the descriptor-relative coordinate system expected by retrying all-operations.
	::std::size_t total{sz};
	for (::std::size_t i{}; i != len; ++i)
	{
		::std::size_t blen{base[i].len};
		if (total < blen) [[unlikely]]
		{
			return {i, total};
		}
		total -= blen;
	}
	return {len, 0};
}

namespace details
{

template <::std::integral char_type, typename stream_type>
inline constexpr ::std::size_t scatter_read_maximum_count_clamp(::std::size_t count) noexcept
{
	// The optional limit is normalized to SIZE_MAX, so one min operation covers both bounded and unbounded streams.
	// A recognized policy is nonzero by concept; therefore every nonempty request still admits a nonempty descriptor
	// prefix, including a prefix whose descriptors all happen to have zero payload length.
	constexpr ::std::size_t maximum{
		::fast_io::details::scatter_read_maximum_count_or_unlimited<char_type, stream_type>()};
	return count < maximum ? count : maximum;
}

template <::std::integral char_type, typename stream_type>
inline constexpr ::std::size_t scatter_write_maximum_count_clamp(::std::size_t count) noexcept
{
	// Absence of a stream limit is represented by SIZE_MAX. Therefore min(count, maximum) is valid even for the
	// sentinel itself and needs no separate unlimited branch. A declared limit is concept-checked as nonzero, which
	// also supplies the progress invariant used by the batching loops in the scatter all-operations.
	constexpr ::std::size_t maximum{
		::fast_io::details::scatter_write_maximum_count_or_unlimited<char_type, stream_type>()};
	return count < maximum ? count : maximum;
}

} // namespace details

namespace details
{
template <typename T>
struct basic_scatter_total_size_overflow_result
{
	T total_size{};
	::std::size_t position{};
};
} // namespace details
using scatter_total_size_overflow_result = ::fast_io::details::basic_scatter_total_size_overflow_result<::std::size_t>;

namespace details
{

template <::std::unsigned_integral U, typename T>
inline constexpr ::fast_io::details::basic_scatter_total_size_overflow_result<U>
find_scatter_total_size_overflow_impl(basic_io_scatter_t<T> const *base, ::std::size_t len) noexcept
{
	// Descriptor count is an address-space quantity and must remain size_t even when the accumulated payload/offset is
	// intentionally narrower. Coupling len to U would truncate the iteration bound before any overflow check and could
	// falsely certify an unvisited suffix as irrelevant to positional advancement.
	constexpr U mx{::std::numeric_limits<U>::max()};
	U total{};
	auto i{base}, e{base + len};
	for (; i != e; ++i)
	{
		// Descriptor lengths are size_t, while positional accumulation may deliberately use a narrower unsigned type.
		// Prove representability before conversion; otherwise truncating the descriptor would make an oversized element
		// look small. Once converted, total <= mx is the loop invariant, so comparing length with mx - total cannot
		// underflow and is equivalent to testing whether total + length is representable.
		if constexpr (::std::numeric_limits<U>::digits < ::std::numeric_limits<::std::size_t>::digits)
		{
			if (i->len > static_cast<::std::size_t>(mx)) [[unlikely]]
			{
				break;
			}
		}
		U const element_length{static_cast<U>(i->len)};
		if (mx - total < element_length) [[unlikely]]
		{
			break;
		}
		total += element_length;
	}
	return {total, static_cast<::std::size_t>(i - base)};
}

} // namespace details

template <typename T>
inline constexpr scatter_total_size_overflow_result find_scatter_total_size_overflow(basic_io_scatter_t<T> const *base,
																					 ::std::size_t len) noexcept
{
	// The implementation is type-generic and observes only `len`; retaining T therefore has identical arithmetic while
	// preserving the descriptor array's effective type. A runtime reinterpretation to basic_io_scatter_t<void> was not
	// justified by layout equality and became undefined on implementations without GNU may_alias, notably MSVC.
	return ::fast_io::details::find_scatter_total_size_overflow_impl<::std::size_t>(base, len);
}

namespace details
{
inline constexpr ::std::size_t scatter_status_one_size_impl(::std::size_t position, ::std::size_t position_in_scatter,
															::std::size_t n) noexcept
{
	if (position)
	{
		return n;
	}
	return position_in_scatter;
}
} // namespace details

inline constexpr ::std::size_t scatter_status_one_size(io_scatter_status_t status, ::std::size_t n) noexcept
{
	return ::fast_io::details::scatter_status_one_size_impl(status.position, status.position_in_scatter, n);
}

template <::std::integral dftype>
inline constexpr ::fast_io::intfpos_t fposoffadd_nonegative(::fast_io::intfpos_t off, dftype df) noexcept
{
	FAST_IO_ASSUME(0 <= df);

	constexpr ::fast_io::intfpos_t mxv{::std::numeric_limits<::fast_io::intfpos_t>::max()};
	constexpr ::fast_io::uintfpos_t umxv{static_cast<::fast_io::uintfpos_t>(mxv)};
	if constexpr (mxv < ::std::numeric_limits<dftype>::max())
	{
		if (mxv < df)
		{
			return mxv;
		}
	}
	::fast_io::intfpos_t mx{static_cast<::fast_io::intfpos_t>(umxv - static_cast<::fast_io::uintfpos_t>(df))};
	if (mx < off)
	{
		return mxv;
	}
	else
	{
		return off + static_cast<::fast_io::intfpos_t>(df);
	}
}

template <::std::integral dftype>
inline constexpr ::fast_io::intfpos_t fposoffadd(::fast_io::intfpos_t off, dftype df) noexcept
{
	constexpr ::fast_io::intfpos_t mxv{::std::numeric_limits<::fast_io::intfpos_t>::max()};
	constexpr ::fast_io::uintfpos_t umxv{static_cast<::fast_io::uintfpos_t>(mxv)};
	if constexpr (mxv < ::std::numeric_limits<dftype>::max())
	{
		if (mxv < df)
		{
			return mxv;
		}
	}
	if constexpr (::std::signed_integral<dftype>)
	{
		if (df < 0)
		{
			constexpr ::fast_io::intfpos_t mnv{::std::numeric_limits<::fast_io::intfpos_t>::min()};
			// A wider signed delta may be below the positional domain before conversion. Comparing with the minimum (not
			// the maximum) is the necessary representability proof; the old maximum comparison saturated every negative
			// delta, including fposoffadd(10,-3), to INTFPOS_MIN.
			if constexpr (::std::numeric_limits<dftype>::min() < mnv)
			{
				if (df < mnv)
				{
					return mnv;
				}
			}
			::fast_io::intfpos_t const positional_delta{static_cast<::fast_io::intfpos_t>(df)};
			::fast_io::intfpos_t const minimum_origin{mnv - positional_delta};
			if (off < minimum_origin)
			{
				return mnv;
			}
			else
			{
				// Both operands are now intfpos_t and the preceding inequality proves their sum is representable.
				return off + positional_delta;
			}
		}
	}
	::fast_io::intfpos_t mx{static_cast<::fast_io::intfpos_t>(umxv - static_cast<::fast_io::uintfpos_t>(df))};
	if (mx < off)
	{
		return mxv;
	}
	else
	{
		// The upper-bound proof also proves df is representable as intfpos_t. Converting before addition avoids the usual
		// arithmetic conversions turning a negative origin into an unsigned value when dftype is unsigned.
		return off + static_cast<::fast_io::intfpos_t>(df);
	}
}

namespace details
{

template <typename T>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr ::fast_io::intfpos_t
fposoffadd_scatters_impl(::fast_io::intfpos_t off, basic_io_scatter_t<T> const *base, ::std::size_t position,
						 ::std::size_t position_in_scatter) noexcept
{
	auto res{::fast_io::details::find_scatter_total_size_overflow_impl<::fast_io::uintfpos_t>(base, position)};
	constexpr ::fast_io::intfpos_t mxv{::std::numeric_limits<::fast_io::intfpos_t>::max()};
	if (res.position != position)
	{
		return mxv;
	}
	return fposoffadd_nonegative(fposoffadd_nonegative(off, res.total_size), position_in_scatter);
}
} // namespace details

template <typename T>
inline constexpr ::fast_io::intfpos_t fposoffadd_scatters(::fast_io::intfpos_t off, basic_io_scatter_t<T> const *base,
														  io_scatter_status_t status) noexcept
{
	// Status and length arithmetic is independent of the descriptor payload type. Passing the original typed array
	// proves every member access names a live object of its declared type in both constant and runtime evaluation.
	return ::fast_io::details::fposoffadd_scatters_impl(off, base, status.position, status.position_in_scatter);
}

namespace details
{

template <::std::integral char_type>
inline constexpr ::fast_io::intfpos_t scatter_fpos_mul(::fast_io::intfpos_t ofd) noexcept
{
	constexpr ::fast_io::intfpos_t maximum{::std::numeric_limits<::fast_io::intfpos_t>::max()};
	constexpr ::fast_io::intfpos_t minimum{::std::numeric_limits<::fast_io::intfpos_t>::min()};
	static_assert(sizeof(char_type) <= static_cast<::fast_io::uintfpos_t>(maximum));
	constexpr ::fast_io::intfpos_t multiplier{static_cast<::fast_io::intfpos_t>(sizeof(char_type))};
	static_assert(multiplier > 0);
	// The static assertion proves the unsigned sizeof result is representable before conversion to the positional type.
	// This positive byte-per-element unit then defines, by division, the exact closed interval in which multiplication is
	// representable. Both ends are required because positional APIs do not prove nonnegativity; only after these checks
	// is the signed multiplication valid, with no further unsigned conversion involved.
	if (ofd > maximum / multiplier)
	{
		return maximum;
	}
	else if (ofd < minimum / multiplier)
	{
		return minimum;
	}
	else
	{
		return ofd * multiplier;
	}
}

inline constexpr ::fast_io::intfpos_t adjust_instm_offset(::std::ptrdiff_t remainspace,
														  ::fast_io::intfpos_t requested) noexcept
{
	FAST_IO_ASSUME(remainspace >= 0);
	constexpr auto ptrdfmn{::std::numeric_limits<::fast_io::intfpos_t>::min()};
	if (requested < ptrdfmn + remainspace)
	{
		return ptrdfmn;
	}
	return requested - remainspace;
}

[[noreturn]]
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline void raise_region_overflow() FAST_IO_HERBCEPTIONS_THROWS
{
#if defined(__HERBCEPTIONS__)
	throw throws ::std::parse_errc::overflow;
#elif defined(__cpp_exceptions) || defined(_CPPUNWIND)
	::fast_io::throw_parse_code(::fast_io::parse_code::overflow);
#else
	::fast_io::fast_terminate();
#endif
}

[[noreturn]]
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline void raise_region_eof() FAST_IO_HERBCEPTIONS_THROWS
{
#if defined(__HERBCEPTIONS__)
	throw throws ::std::parse_errc::end_of_file;
#elif defined(__cpp_exceptions) || defined(_CPPUNWIND)
	::fast_io::throw_parse_code(::fast_io::parse_code::end_of_file);
#else
	::fast_io::fast_terminate();
#endif
}

[[noreturn]]
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline void raise_region_invalid() FAST_IO_HERBCEPTIONS_THROWS
{
#if defined(__HERBCEPTIONS__)
	throw throws ::std::parse_errc::invalid;
#elif defined(__cpp_exceptions) || defined(_CPPUNWIND)
	::fast_io::throw_parse_code(::fast_io::parse_code::invalid);
#else
	::fast_io::fast_terminate();
#endif
}

template <typename Fn>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr decltype(auto)
bridge_herb_to_sequential_stream(Fn &&fn)
{
#if defined(__HERBCEPTIONS__)
	try
	{
		return fn();
	}
	catch throws(::std::error err)
	{
#if defined(__cpp_exceptions)
		err.throw_legacy_exception();
#else
		(void)err;
		::fast_io::fast_terminate();
#endif
	}
#else
	return fn();
#endif
}

// =========================================================================
// Unified 3-Tier (`static_arg` / `__builtin_constant_p` / Runtime) Coordinate Algebra
// =========================================================================

template <typename Pos>
inline consteval bool coordinate_has_static_seekdir() noexcept
{
	using clean_t = ::std::remove_cvref_t<Pos>;
	if constexpr (::fast_io::details::basic_io_fpos_constant_carrier<clean_t>)
	{
		return true;
	}
	else if constexpr (::fast_io::details::is_basic_io_fpos_v<clean_t>)
	{
		return ::fast_io::seekdir_constant_carrier<typename clean_t::anchor_type>;
	}
	else
	{
		return false;
	}
}

template <typename Pos>
inline consteval ::fast_io::seekdir coordinate_static_seekdir() noexcept
{
	using clean_t = ::std::remove_cvref_t<Pos>;
	if constexpr (::fast_io::details::basic_io_fpos_constant_carrier<clean_t>)
	{
		constexpr auto fv{::fast_io::details::static_carrier_value_v<clean_t>};
		if constexpr (::fast_io::seekdir_constant_carrier<typename decltype(fv)::anchor_type>)
		{
			return ::fast_io::details::static_carrier_value_v<typename decltype(fv)::anchor_type>;
		}
		else
		{
			return static_cast<::fast_io::seekdir>(fv.sdir);
		}
	}
	else if constexpr (::fast_io::details::is_basic_io_fpos_v<clean_t>)
	{
		if constexpr (::fast_io::seekdir_constant_carrier<typename clean_t::anchor_type>)
		{
			return ::fast_io::details::static_carrier_value_v<typename clean_t::anchor_type>;
		}
		else
		{
			return ::fast_io::seekdir::beg;
		}
	}
	else
	{
		return ::fast_io::seekdir::beg;
	}
}

template <typename Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr auto extract_coordinate_offset(Pos const &pos) noexcept
{
	using clean_t = ::std::remove_cvref_t<Pos>;
	if constexpr (::fast_io::integral_offset_constant_carrier<clean_t>)
	{
		return ::fast_io::details::static_carrier_value_v<clean_t>;
	}
	else if constexpr (::fast_io::io_offset_value<clean_t>)
	{
		return pos;
	}
	else if constexpr (::fast_io::details::basic_io_fpos_constant_carrier<clean_t> ||
					   ::fast_io::details::basic_task_cur_fpos_constant_carrier<clean_t>)
	{
		return extract_coordinate_offset(::fast_io::details::static_carrier_value_v<clean_t>.off);
	}
	else
	{
		return extract_coordinate_offset(pos.off);
	}
}

template <typename Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::seekdir extract_coordinate_seekdir(Pos const &pos) noexcept
{
	if constexpr (coordinate_has_static_seekdir<Pos>())
	{
		return coordinate_static_seekdir<Pos>();
	}
	else
	{
		return static_cast<::fast_io::seekdir>(pos.sdir);
	}
}

template <::std::integral RawOff>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
resolve_region_offset_beg(::std::size_t rsize, RawOff raw_off) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::std::signed_integral<RawOff>)
	{
		if (raw_off < 0) [[unlikely]]
		{
			raise_region_invalid();
		}
	}
	if (static_cast<::fast_io::uintfpos_t>(raw_off) > static_cast<::fast_io::uintfpos_t>(rsize)) [[unlikely]]
	{
		raise_region_overflow();
	}
	return static_cast<::std::size_t>(raw_off);
}

template <::std::integral RawOff>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
resolve_region_offset_end(::std::size_t rsize, RawOff raw_off) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::std::unsigned_integral<RawOff>)
	{
		if (raw_off != 0u) [[unlikely]]
		{
			raise_region_overflow();
		}
		return rsize;
	}
	else
	{
		::fast_io::uintfpos_t const neg_mag{
			static_cast<::fast_io::uintfpos_t>(0u) - static_cast<::fast_io::uintfpos_t>(raw_off)};
		if (raw_off > 0 || neg_mag > static_cast<::fast_io::uintfpos_t>(rsize)) [[unlikely]]
		{
			raise_region_overflow();
		}
		return rsize - static_cast<::std::size_t>(neg_mag);
	}
}

template <::fast_io::region_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
resolve_region_offset(::std::size_t rsize, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const raw_off{extract_coordinate_offset(pos)};
	if constexpr (coordinate_has_static_seekdir<Pos>())
	{
		constexpr ::fast_io::seekdir sdir{coordinate_static_seekdir<Pos>()};
		if constexpr (sdir == ::fast_io::seekdir::beg)
		{
			return resolve_region_offset_beg(rsize, raw_off);
		}
		else
		{
			static_assert(sdir == ::fast_io::seekdir::end, "Bounded Region (R) supports only seekdir::beg and seekdir::end.");
			return resolve_region_offset_end(rsize, raw_off);
		}
	}
	else
	{
		::fast_io::seekdir const sdir{extract_coordinate_seekdir(pos)};
#if FAST_IO_HAS_BUILTIN(__builtin_constant_p)
		if (!__builtin_is_constant_evaluated() && __builtin_constant_p(static_cast<::std::uint_least8_t>(sdir)))
		{
			if (sdir == ::fast_io::seekdir::beg)
			{
				return resolve_region_offset_beg(rsize, raw_off);
			}
			if (sdir == ::fast_io::seekdir::end)
			{
				return resolve_region_offset_end(rsize, raw_off);
			}
			raise_region_invalid();
		}
#endif
		switch (sdir)
		{
		case ::fast_io::seekdir::beg:
			return resolve_region_offset_beg(rsize, raw_off);
		case ::fast_io::seekdir::end:
			return resolve_region_offset_end(rsize, raw_off);
		default:
			raise_region_invalid();
		}
	}
}

template <::fast_io::task_cur_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
resolve_region_task_cur_offset(::std::size_t rsize, ::std::size_t active_off,
							   Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if (active_off > rsize) [[unlikely]]
	{
		raise_region_overflow();
	}
	auto const raw_delta{extract_coordinate_offset(pos)};
	using raw_t = ::std::remove_cvref_t<decltype(raw_delta)>;
	if constexpr (::std::signed_integral<raw_t>)
	{
		if (raw_delta < 0)
		{
			::fast_io::uintfpos_t const mag{
				static_cast<::fast_io::uintfpos_t>(0u) - static_cast<::fast_io::uintfpos_t>(raw_delta)};
			if (mag > static_cast<::fast_io::uintfpos_t>(active_off)) [[unlikely]]
			{
				raise_region_invalid();
			}
			return active_off - static_cast<::std::size_t>(mag);
		}
	}
	::fast_io::uintfpos_t const udelta{static_cast<::fast_io::uintfpos_t>(raw_delta)};
	if (udelta > static_cast<::fast_io::uintfpos_t>(rsize - active_off)) [[unlikely]]
	{
		raise_region_overflow();
	}
	return active_off + static_cast<::std::size_t>(udelta);
}

template <::fast_io::region_mid_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
resolve_region_mid_offset(::std::size_t rsize, ::std::size_t active_off,
						  Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::task_cur_coordinate<Pos>)
	{
		return resolve_region_task_cur_offset(rsize, active_off, pos);
	}
	else
	{
		return resolve_region_offset(rsize, pos);
	}
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
resolve_region_raw_offset(::std::size_t rsize, ::fast_io::intfpos_t raw_off,
						  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
#if FAST_IO_HAS_BUILTIN(__builtin_constant_p)
	if (!__builtin_is_constant_evaluated() && __builtin_constant_p(static_cast<::std::uint_least8_t>(sdir)))
	{
		if (sdir == ::fast_io::seekdir::beg)
		{
			return resolve_region_offset_beg(rsize, raw_off);
		}
		if (sdir == ::fast_io::seekdir::end)
		{
			return resolve_region_offset_end(rsize, raw_off);
		}
		raise_region_invalid();
	}
#endif
	switch (sdir)
	{
	case ::fast_io::seekdir::beg:
		return resolve_region_offset_beg(rsize, raw_off);
	case ::fast_io::seekdir::end:
		return resolve_region_offset_end(rsize, raw_off);
	default:
		raise_region_invalid();
	}
}

template <::std::integral RawOff>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
resolve_positioned_beg_raw(RawOff raw_off) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::std::signed_integral<RawOff>)
	{
		if (raw_off < 0) [[unlikely]]
		{
			raise_region_invalid();
		}
	}
	constexpr ::fast_io::uintfpos_t max_pos{
		static_cast<::fast_io::uintfpos_t>(::std::numeric_limits<::fast_io::intfpos_t>::max())};
	if (static_cast<::fast_io::uintfpos_t>(raw_off) > max_pos) [[unlikely]]
	{
		raise_region_overflow();
	}
	return static_cast<::fast_io::intfpos_t>(raw_off);
}

template <::std::integral RawOff>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
checked_positioned_add_delta(::fast_io::intfpos_t base_nonneg, RawOff delta) FAST_IO_HERBCEPTIONS_THROWS
{
	if (base_nonneg < 0) [[unlikely]]
	{
		raise_region_invalid();
	}
	::fast_io::uintfpos_t const ubase{static_cast<::fast_io::uintfpos_t>(base_nonneg)};
	if constexpr (::std::signed_integral<RawOff>)
	{
		if (delta < 0)
		{
			::fast_io::uintfpos_t const mag{
				static_cast<::fast_io::uintfpos_t>(0u) - static_cast<::fast_io::uintfpos_t>(delta)};
			if (mag > ubase) [[unlikely]]
			{
				raise_region_invalid();
			}
			return static_cast<::fast_io::intfpos_t>(ubase - mag);
		}
	}
	constexpr ::fast_io::uintfpos_t max_pos{
		static_cast<::fast_io::uintfpos_t>(::std::numeric_limits<::fast_io::intfpos_t>::max())};
	::fast_io::uintfpos_t const udelta{static_cast<::fast_io::uintfpos_t>(delta)};
	if (udelta > max_pos - ubase) [[unlikely]]
	{
		raise_region_overflow();
	}
	return static_cast<::fast_io::intfpos_t>(ubase + udelta);
}

template <typename Unit, ::std::integral RawOff>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
checked_positioned_scale_unit(RawOff raw_off) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::fast_io::uintfpos_t mult{sizeof(Unit)};
	constexpr ::fast_io::uintfpos_t max_pos{
		static_cast<::fast_io::uintfpos_t>(::std::numeric_limits<::fast_io::intfpos_t>::max())};
	if constexpr (::std::signed_integral<RawOff>)
	{
		if (raw_off < 0)
		{
			::fast_io::uintfpos_t const mag{
				static_cast<::fast_io::uintfpos_t>(0u) - static_cast<::fast_io::uintfpos_t>(raw_off)};
			constexpr ::fast_io::uintfpos_t max_neg{max_pos + 1u};
			if (mag > max_neg / mult) [[unlikely]]
			{
				raise_region_overflow();
			}
			::fast_io::uintfpos_t const scaled{mag * mult};
			if (scaled == max_neg) [[unlikely]]
			{
				return ::std::numeric_limits<::fast_io::intfpos_t>::min();
			}
			return -static_cast<::fast_io::intfpos_t>(scaled);
		}
	}
	::fast_io::uintfpos_t const umag{static_cast<::fast_io::uintfpos_t>(raw_off)};
	if (umag > max_pos / mult) [[unlikely]]
	{
		raise_region_overflow();
	}
	return static_cast<::fast_io::intfpos_t>(umag * mult);
}

struct positioned_intfpos_pair
{
	::fast_io::intfpos_t off{};
	::fast_io::seekdir sdir{::fast_io::seekdir::beg};
};

FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
validate_positioned_request_coord(::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
#if FAST_IO_HAS_BUILTIN(__builtin_constant_p)
	if (!__builtin_is_constant_evaluated() && __builtin_constant_p(static_cast<::std::uint_least8_t>(sdir)))
	{
		if (sdir == ::fast_io::seekdir::beg)
		{
			if (off < 0) [[unlikely]]
			{
				raise_region_invalid();
			}
			return;
		}
		if (sdir == ::fast_io::seekdir::cur || sdir == ::fast_io::seekdir::end)
		{
			return;
		}
		raise_region_invalid();
	}
#endif
	switch (sdir)
	{
	case ::fast_io::seekdir::beg:
		if (off < 0) [[unlikely]]
		{
			raise_region_invalid();
		}
		return;
	case ::fast_io::seekdir::cur:
	case ::fast_io::seekdir::end:
		return;
	default:
		raise_region_invalid();
	}
}

template <::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr positioned_intfpos_pair
extract_positioned_intfpos_pair(Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const raw_off{extract_coordinate_offset(pos)};
	if constexpr (coordinate_has_static_seekdir<Pos>())
	{
		constexpr ::fast_io::seekdir sdir{coordinate_static_seekdir<Pos>()};
		if constexpr (sdir == ::fast_io::seekdir::beg)
		{
			return {resolve_positioned_beg_raw(raw_off), ::fast_io::seekdir::beg};
		}
		else
		{
			static_assert(sdir == ::fast_io::seekdir::cur || sdir == ::fast_io::seekdir::end);
			return {checked_positioned_scale_unit<char>(raw_off), sdir};
		}
	}
	else
	{
		::fast_io::seekdir const sdir{extract_coordinate_seekdir(pos)};
		if (sdir == ::fast_io::seekdir::beg)
		{
			return {resolve_positioned_beg_raw(raw_off), ::fast_io::seekdir::beg};
		}
		if (sdir == ::fast_io::seekdir::cur || sdir == ::fast_io::seekdir::end)
		{
			return {checked_positioned_scale_unit<char>(raw_off), sdir};
		}
		raise_region_invalid();
	}
}

template <::fast_io::task_cur_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
resolve_positioned_task_cur_offset(::fast_io::intfpos_t active_off, ::fast_io::seekdir active_sdir,
								   Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(active_off, active_sdir);
	::fast_io::intfpos_t const delta{checked_positioned_scale_unit<char>(extract_coordinate_offset(pos))};
	if (active_sdir == ::fast_io::seekdir::beg)
	{
		return checked_positioned_add_delta(active_off, delta);
	}
	constexpr ::fast_io::intfpos_t max_pos{::std::numeric_limits<::fast_io::intfpos_t>::max()};
	constexpr ::fast_io::intfpos_t min_pos{::std::numeric_limits<::fast_io::intfpos_t>::min()};
	if (delta > 0 && active_off > max_pos - delta) [[unlikely]]
	{
		raise_region_overflow();
	}
	if (delta < 0 && active_off < min_pos - delta) [[unlikely]]
	{
		raise_region_overflow();
	}
	return active_off + delta;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
checked_positioned_sub_relative_delta(::fast_io::intfpos_t rel_off,
									  ::fast_io::intfpos_t nonneg_rem) FAST_IO_HERBCEPTIONS_THROWS
{
	if (nonneg_rem < 0) [[unlikely]]
	{
		raise_region_invalid();
	}
	constexpr ::fast_io::intfpos_t min_pos{::std::numeric_limits<::fast_io::intfpos_t>::min()};
	if (rel_off < min_pos + nonneg_rem) [[unlikely]]
	{
		raise_region_overflow();
	}
	return rel_off - nonneg_rem;
}

template <typename T>
inline constexpr void ensure_herb_sret_relocatable(T &val)
{
#if defined(__HERBCEPTIONS__)
	if constexpr (!::std::is_trivially_copyable_v<T>)
	{
		if constexpr (requires(T &v) {
						  v.reserve(::std::size_t{});
						  v.data();
						  requires sizeof(*v.data()) > 0u;
					  })
		{
			if (!::std::is_constant_evaluated())
			{
				auto const addr{reinterpret_cast<::std::uintptr_t>(static_cast<void const *>(val.data()))};
				auto const self_b{reinterpret_cast<::std::uintptr_t>(static_cast<void const *>(__builtin_addressof(val)))};
				if (addr >= self_b && addr < self_b + sizeof(T))
				{
					constexpr ::std::size_t elem_sz{sizeof(*val.data())};
					val.reserve((sizeof(T) / elem_sz) + 1u);
				}
			}
		}
		else if constexpr (requires(T &v) {
							   v.first;
							   v.second;
						   })
		{
			ensure_herb_sret_relocatable(val.first);
			ensure_herb_sret_relocatable(val.second);
		}
	}
#else
	(void)val;
#endif
}

} // namespace details

} // namespace fast_io
