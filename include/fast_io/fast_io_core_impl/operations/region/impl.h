#pragma once

/**
 * @file operations/region/impl.h
 * @brief Positioned (`p*`) and Bounded Region (`r*`) I/O operations plus
 *        bounded sinks, sliding-window positioned scanners, and Region/Positioned
 *        transcoder adapters.
 *
 * Semantic guarantees:
 *  - Positioned (P): Explicit caller byte offset (`::fast_io::intfpos_t`); does
 *    not read or advance the underlying device's shared stream cursor. Outputs
 *    may grow the device when supported. `pscan` advances solely by scanner-
 *    consumed bytes (never by pre-read buffer chunk size).
 *  - Region (R): Strictly bounded `[0, region_size)` byte extent. Every offset,
 *    length, element multiplication (`count * sizeof(Char)`), and scatter total
 *    is overflow-checked before accessing memory or invoking syscalls. Never
 *    writes past `end`, never grows implicitly, and raises catchable overflow/EOF
 *    errors prioritizing `__HERBCEPTIONS__`.
 */

#include "../parallel/isa_kernels.h"

namespace fast_io
{

struct region_transcode_result
{
	::std::size_t in_consumed{};
	::std::size_t out_written{};
	::std::size_t new_in_offset{};
	::std::size_t new_out_offset{};
};

struct positioned_transcode_result
{
	::std::size_t in_consumed{};
	::std::size_t out_written{};
	::fast_io::intfpos_t new_in_offset{};
	::fast_io::intfpos_t new_out_offset{};
};

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct basic_region_otranscoder;

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct basic_region_itranscoder;

template <::std::integral InChar, ::std::integral OutChar, typename HandleStorage, typename InEngine,
		  typename OutEngine>
struct basic_region_iotranscoder;

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct basic_positioned_otranscoder;

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct basic_positioned_itranscoder;

namespace details
{

// =========================================================================
// 1. Transcoder detection & region/positioned pointer helpers
// =========================================================================

template <typename T>
inline constexpr bool is_region_otranscoder_v = false;
template <::std::integral P, typename S, typename E>
inline constexpr bool is_region_otranscoder_v<::fast_io::basic_region_otranscoder<P, S, E>> = true;

template <typename T>
inline constexpr bool is_region_itranscoder_v = false;
template <::std::integral P, typename S, typename E>
inline constexpr bool is_region_itranscoder_v<::fast_io::basic_region_itranscoder<P, S, E>> = true;

template <typename T>
inline constexpr bool is_region_iotranscoder_v = false;
template <::std::integral IP, ::std::integral OP, typename S, typename IE, typename OE>
inline constexpr bool is_region_iotranscoder_v<::fast_io::basic_region_iotranscoder<IP, OP, S, IE, OE>> = true;

template <typename T>
inline constexpr bool is_positioned_otranscoder_v = false;
template <::std::integral P, typename S, typename E>
inline constexpr bool is_positioned_otranscoder_v<::fast_io::basic_positioned_otranscoder<P, S, E>> = true;

template <typename T>
inline constexpr bool is_positioned_itranscoder_v = false;
template <::std::integral P, typename S, typename E>
inline constexpr bool is_positioned_itranscoder_v<::fast_io::basic_positioned_itranscoder<P, S, E>> = true;

template <typename T>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr decltype(auto) unwrap_nonstream_endpoint(T &&x) noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::async::annotated_operand<clean_t>)
	{
		return unwrap_nonstream_endpoint(::fast_io::async::details::value_operand(static_cast<T &&>(x)));
	}
	else if constexpr (::fast_io::details::is_parallel_hint_v<clean_t>)
	{
		return unwrap_nonstream_endpoint(static_cast<T &&>(x).get());
	}
	else
	{
		return static_cast<T &&>(x);
	}
}

template <typename T>
inline constexpr decltype(auto) transcoder_child_handle(T &t) noexcept
{
	if constexpr (requires { t.handle_storage; })
	{
		return unwrap_nonstream_endpoint(t.handle_storage.get());
	}
	else if constexpr (requires { t.handle; })
	{
		return unwrap_nonstream_endpoint(t.handle.get());
	}
	else
	{
		return unwrap_nonstream_endpoint(t);
	}
}

template <typename T>
inline constexpr decltype(auto) otranscoder_engine_member(T &t) noexcept
{
	if constexpr (requires { t.out_engine; })
	{
		return (t.out_engine);
	}
	else
	{
		return (t.transcode_engine);
	}
}

template <typename T>
inline constexpr decltype(auto) itranscoder_engine_member(T &t) noexcept
{
	if constexpr (requires { t.in_engine; })
	{
		return (t.in_engine);
	}
	else
	{
		return (t.transcode_engine);
	}
}

template <typename T>
concept any_stream_otranscoder =
	requires(::std::remove_cvref_t<T> &t) {
		typename ::std::remove_cvref_t<T>::handle_storage_type;
		typename ::std::remove_cvref_t<T>::output_char_type;
		t.handle;
		t.transcode_engine;
	} && !is_region_otranscoder_v<::std::remove_cvref_t<T>> &&
	!is_positioned_otranscoder_v<::std::remove_cvref_t<T>> &&
	!is_region_itranscoder_v<::std::remove_cvref_t<T>> &&
	!is_positioned_itranscoder_v<::std::remove_cvref_t<T>>;

template <typename T>
concept any_stream_itranscoder =
	requires(::std::remove_cvref_t<T> &t) {
		typename ::std::remove_cvref_t<T>::handle_storage_type;
		typename ::std::remove_cvref_t<T>::input_char_type;
		t.handle;
		t.transcode_engine;
	} && !is_region_otranscoder_v<::std::remove_cvref_t<T>> &&
	!is_positioned_otranscoder_v<::std::remove_cvref_t<T>> &&
	!is_region_itranscoder_v<::std::remove_cvref_t<T>> &&
	!is_positioned_itranscoder_v<::std::remove_cvref_t<T>>;

template <typename T>
concept any_otranscoder_wrapper =
	is_region_otranscoder_v<::std::remove_cvref_t<T>> ||
	is_positioned_otranscoder_v<::std::remove_cvref_t<T>> ||
	is_region_iotranscoder_v<::std::remove_cvref_t<T>> ||
	any_stream_otranscoder<T>;

template <typename T>
concept any_itranscoder_wrapper =
	is_region_itranscoder_v<::std::remove_cvref_t<T>> ||
	is_positioned_itranscoder_v<::std::remove_cvref_t<T>> ||
	is_region_iotranscoder_v<::std::remove_cvref_t<T>> ||
	any_stream_itranscoder<T>;

template <typename Ptr>
[[nodiscard]] inline constexpr ::std::byte const *region_as_byte_cptr(Ptr p) noexcept
{
	if constexpr (::std::same_as<::std::remove_const_t<::std::remove_pointer_t<Ptr>>, ::std::byte>)
	{
		return p;
	}
	else
	{
		return reinterpret_cast<::std::byte const *>(p);
	}
}

template <typename Ptr>
[[nodiscard]] inline constexpr ::std::byte *region_as_byte_ptr(Ptr p) noexcept
{
	if constexpr (::std::same_as<::std::remove_pointer_t<Ptr>, ::std::byte>)
	{
		return p;
	}
	else
	{
		return reinterpret_cast<::std::byte *>(p);
	}
}

[[nodiscard]] inline constexpr ::std::size_t region_round_up_align(::std::size_t n, ::std::size_t a) noexcept
{
	return (n + (a - 1u)) & ~(a - 1u);
}

inline void non_temporal_copy_bytes_leaf(::std::byte *__restrict dst, ::std::byte const *__restrict src,
										 ::std::size_t count) noexcept
{
	::fast_io::operations::isa_non_temporal_copy(dst, src, count);
}

inline void non_temporal_fill_bytes_leaf(::std::byte *dst, ::std::byte byte_val, ::std::size_t count) noexcept
{
	::fast_io::operations::isa_non_temporal_fill(dst, byte_val, count);
}

#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 12
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Warray-bounds"
#pragma GCC diagnostic ignored "-Wstringop-overflow"
#endif
inline constexpr void region_copy_bytes_checked(::std::byte const *src, ::std::size_t n, ::std::byte *dst) noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != n; ++i)
		{
			dst[i] = src[i];
		}
	}
	else
	{
		if (n != 0u)
		{
			__builtin_memmove(dst, src, n);
		}
	}
}

template <::std::size_t N, ::std::integral Char>
inline constexpr void region_copy_chars_checked(Char const *src, Char *dst) noexcept
{
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != N; ++i)
		{
			dst[i] = src[i];
		}
	}
	else
	{
		if constexpr (N != 0u)
		{
			__builtin_memcpy(dst, src, N * sizeof(Char));
		}
	}
}
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 12
#pragma GCC diagnostic pop
#endif

// =========================================================================
// 2. Positioned offset validation & direct byte/char primitives
// =========================================================================

[[nodiscard]] inline constexpr bool positioned_offset_valid(::fast_io::intfpos_t off) noexcept
{
	return off >= 0;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
positioned_offset_add(::fast_io::intfpos_t off, ::std::size_t delta) FAST_IO_HERBCEPTIONS_THROWS
{
	if (off < 0) [[unlikely]]
	{
		raise_region_invalid();
	}
	using ufpos_t = ::std::make_unsigned_t<::fast_io::intfpos_t>;
	if constexpr (sizeof(::std::size_t) >= sizeof(ufpos_t))
	{
		constexpr ufpos_t max_pos{
			static_cast<ufpos_t>(::std::numeric_limits<::fast_io::intfpos_t>::max())};
		if (delta > max_pos) [[unlikely]]
		{
			raise_region_overflow();
		}
	}
	::fast_io::intfpos_t res{};
	if (__builtin_add_overflow(off, static_cast<::fast_io::intfpos_t>(delta), __builtin_addressof(res))) [[unlikely]]
	{
		raise_region_overflow();
	}
	return res;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
positioned_offset_step_add(::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
						   ::std::size_t delta) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	using ufpos_t = ::std::make_unsigned_t<::fast_io::intfpos_t>;
	if constexpr (sizeof(::std::size_t) < sizeof(ufpos_t))
	{
		::fast_io::intfpos_t res{};
		if (__builtin_add_overflow(off, static_cast<::fast_io::intfpos_t>(delta), __builtin_addressof(res))) [[unlikely]]
		{
			raise_region_overflow();
		}
		return res;
	}
	else
	{
		constexpr ufpos_t max_pos{static_cast<ufpos_t>(::std::numeric_limits<::fast_io::intfpos_t>::max())};
		if (delta <= max_pos) [[likely]]
		{
			::fast_io::intfpos_t res{};
			if (__builtin_add_overflow(off, static_cast<::fast_io::intfpos_t>(delta), __builtin_addressof(res))) [[unlikely]]
			{
				raise_region_overflow();
			}
			return res;
		}
		if (off >= 0) [[unlikely]]
		{
			raise_region_overflow();
		}
		ufpos_t const neg_mag{static_cast<ufpos_t>(0u) - static_cast<ufpos_t>(off)};
		if constexpr (sizeof(::std::size_t) > sizeof(ufpos_t))
		{
			if (delta < static_cast<::std::size_t>(neg_mag))
			{
				return -static_cast<::fast_io::intfpos_t>(neg_mag - static_cast<ufpos_t>(delta));
			}
			::std::size_t const rem_pos{delta - static_cast<::std::size_t>(neg_mag)};
			if (rem_pos > static_cast<::std::size_t>(max_pos)) [[unlikely]]
			{
				raise_region_overflow();
			}
			return static_cast<::fast_io::intfpos_t>(rem_pos);
		}
		else
		{
			ufpos_t const udelta{static_cast<ufpos_t>(delta)};
			ufpos_t const rem_pos{udelta - neg_mag};
			if (rem_pos > max_pos) [[unlikely]]
			{
				raise_region_overflow();
			}
			return static_cast<::fast_io::intfpos_t>(rem_pos);
		}
	}
}

template <typename Dev>
[[nodiscard]] inline constexpr ::std::byte *
p_read_some_bytes_norm(Dev &dev, ::std::byte *first, ::std::byte *last,
					   ::fast_io::intfpos_t off,
					   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if constexpr ((has_adl_input_stream_ref<Dev> || has_adl_io_stream_ref<Dev>) &&
				  !has_adl_positioned_input_ref<Dev> && !has_adl_positioned_io_ref<Dev>)
	{
		return ::fast_io::operations::pread_some_bytes(dev, ::fast_io::fpos(off, sdir), first, last);
	}
	else
	{
		decltype(auto) obs{positioned_in_normalize(dev)};
		using obs_t = ::std::remove_reference_t<decltype(obs)>;
		if constexpr (requires { pread_some_bytes_underflow_define(obs, first, last, off, sdir); })
		{
			return pread_some_bytes_underflow_define(obs, first, last, off, sdir);
		}
		else if constexpr (requires { pread_all_bytes_underflow_define(obs, first, last, off, sdir); })
		{
			pread_all_bytes_underflow_define(obs, first, last, off, sdir);
			return last;
		}
		else if constexpr (requires {
							   scatter_pread_some_bytes_underflow_define(
								   obs, static_cast<io_scatter_t const *>(nullptr), ::std::size_t{}, off, sdir);
						   })
		{
			if (first == last)
			{
				return first;
			}
			io_scatter_t sc{first, static_cast<::std::size_t>(last - first)};
			auto const st{scatter_pread_some_bytes_underflow_define(obs, __builtin_addressof(sc), 1u, off, sdir)};
			return st.position == 1u ? last : first + st.position_in_scatter;
		}
		else if constexpr (requires(typename obs_t::input_char_type *cf) {
							   pread_some_underflow_define(obs, cf, cf, off, sdir);
						   })
		{
			using ch_t = typename obs_t::input_char_type;
			static_assert(sizeof(ch_t) == 1u, "byte read over wide char positioned device without byte CPO requires char-width 1");
			auto *cf{reinterpret_cast<ch_t *>(first)};
			auto *cl{reinterpret_cast<ch_t *>(last)};
			auto *ce{pread_some_underflow_define(obs, cf, cl, off, sdir)};
			return reinterpret_cast<::std::byte *>(ce);
		}
		else
		{
			return ::fast_io::operations::pread_some_bytes(obs, ::fast_io::fpos(off, sdir), first, last);
		}
	}
}

template <typename Dev>
inline constexpr void
p_read_all_bytes_norm(Dev &dev, ::std::byte *first, ::std::byte *last,
					  ::fast_io::intfpos_t off,
					  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if constexpr ((has_adl_input_stream_ref<Dev> || has_adl_io_stream_ref<Dev>) &&
				  !has_adl_positioned_input_ref<Dev> && !has_adl_positioned_io_ref<Dev>)
	{
		::fast_io::operations::pread_all_bytes(dev, ::fast_io::fpos(off, sdir), first, last);
	}
	else
	{
		decltype(auto) obs{positioned_in_normalize(dev)};
		if constexpr (requires { pread_all_bytes_underflow_define(obs, first, last, off, sdir); })
		{
			pread_all_bytes_underflow_define(obs, first, last, off, sdir);
		}
		else
		{
			pin_positioned_offset_for_multistep<false>(obs, off, sdir);
			while (first != last)
			{
				::std::byte *next{p_read_some_bytes_norm(obs, first, last, off, sdir)};
				if (next == first) [[unlikely]]
				{
					raise_region_eof();
				}
				off = positioned_offset_step_add(off, sdir, static_cast<::std::size_t>(next - first));
				first = next;
			}
		}
	}
}

template <typename Dev>
[[nodiscard]] inline constexpr ::std::byte const *
p_write_some_bytes_norm(Dev &dev, ::std::byte const *first, ::std::byte const *last,
						::fast_io::intfpos_t off,
						::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if constexpr ((has_adl_output_stream_ref<Dev> || has_adl_io_stream_ref<Dev>) &&
				  !has_adl_positioned_output_ref<Dev> && !has_adl_positioned_io_ref<Dev>)
	{
		return ::fast_io::operations::pwrite_some_bytes(dev, ::fast_io::fpos(off, sdir), first, last);
	}
	else
	{
		decltype(auto) obs{positioned_out_normalize(dev)};
		using obs_t = ::std::remove_reference_t<decltype(obs)>;
		if constexpr (requires { pwrite_some_bytes_overflow_define(obs, first, last, off, sdir); })
		{
			return pwrite_some_bytes_overflow_define(obs, first, last, off, sdir);
		}
		else if constexpr (requires { pwrite_all_bytes_overflow_define(obs, first, last, off, sdir); })
		{
			pwrite_all_bytes_overflow_define(obs, first, last, off, sdir);
			return last;
		}
		else if constexpr (requires {
							   scatter_pwrite_some_bytes_overflow_define(
								   obs, static_cast<io_scatter_t const *>(nullptr), ::std::size_t{}, off, sdir);
						   })
		{
			if (first == last)
			{
				return first;
			}
			io_scatter_t sc{first, static_cast<::std::size_t>(last - first)};
			auto const st{scatter_pwrite_some_bytes_overflow_define(obs, __builtin_addressof(sc), 1u, off, sdir)};
			return st.position == 1u ? last : first + st.position_in_scatter;
		}
		else if constexpr (requires(typename obs_t::output_char_type const *cf) {
							   pwrite_some_overflow_define(obs, cf, cf, off, sdir);
						   })
		{
			using ch_t = typename obs_t::output_char_type;
			static_assert(sizeof(ch_t) == 1u, "byte write over wide char positioned device without byte CPO requires char-width 1");
			auto const *cf{reinterpret_cast<ch_t const *>(first)};
			auto const *cl{reinterpret_cast<ch_t const *>(last)};
			auto const *ce{pwrite_some_overflow_define(obs, cf, cl, off, sdir)};
			return reinterpret_cast<::std::byte const *>(ce);
		}
		else
		{
			return ::fast_io::operations::pwrite_some_bytes(obs, ::fast_io::fpos(off, sdir), first, last);
		}
	}
}

template <typename Dev>
inline constexpr void
p_write_all_bytes_norm(Dev &dev, ::std::byte const *first, ::std::byte const *last,
					   ::fast_io::intfpos_t off,
					   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if constexpr ((has_adl_output_stream_ref<Dev> || has_adl_io_stream_ref<Dev>) &&
				  !has_adl_positioned_output_ref<Dev> && !has_adl_positioned_io_ref<Dev>)
	{
		::fast_io::operations::pwrite_all_bytes(dev, ::fast_io::fpos(off, sdir), first, last);
	}
	else
	{
		decltype(auto) obs{positioned_out_normalize(dev)};
		if constexpr (requires { pwrite_all_bytes_overflow_define(obs, first, last, off, sdir); })
		{
			pwrite_all_bytes_overflow_define(obs, first, last, off, sdir);
		}
		else
		{
			pin_positioned_offset_for_multistep<true>(obs, off, sdir);
			while (first != last)
			{
				::std::byte const *next{p_write_some_bytes_norm(obs, first, last, off, sdir)};
				if (next == first) [[unlikely]]
				{
					raise_region_overflow();
				}
				off = positioned_offset_step_add(off, sdir, static_cast<::std::size_t>(next - first));
				first = next;
			}
		}
	}
}

template <typename Dev>
[[nodiscard]] inline constexpr ::std::size_t
p_read_some_bytes_n_norm(Dev &dev, ::std::byte *first, ::std::size_t bytes,
						 ::fast_io::intfpos_t off,
						 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if (bytes != 0u && first == nullptr) [[unlikely]]
	{
		raise_region_invalid();
	}
	if (!region_pointer_add_valid(first, bytes)) [[unlikely]]
	{
		raise_region_overflow();
	}
	return static_cast<::std::size_t>(p_read_some_bytes_norm(dev, first, first + bytes, off, sdir) - first);
}

template <typename Dev>
inline constexpr void
p_read_all_bytes_n_norm(Dev &dev, ::std::byte *first, ::std::size_t bytes,
						::fast_io::intfpos_t off,
						::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if (bytes != 0u && first == nullptr) [[unlikely]]
	{
		raise_region_invalid();
	}
	(void)positioned_offset_step_add(off, sdir, bytes);
	if (!region_pointer_add_valid(first, bytes)) [[unlikely]]
	{
		raise_region_overflow();
	}
	p_read_all_bytes_norm(dev, first, first + bytes, off, sdir);
}

template <typename Dev>
[[nodiscard]] inline constexpr ::std::size_t
p_write_some_bytes_n_norm(Dev &dev, ::std::byte const *first, ::std::size_t bytes,
						  ::fast_io::intfpos_t off,
						  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if (bytes != 0u && first == nullptr) [[unlikely]]
	{
		raise_region_invalid();
	}
	if (!region_pointer_add_valid(first, bytes)) [[unlikely]]
	{
		raise_region_overflow();
	}
	return static_cast<::std::size_t>(p_write_some_bytes_norm(dev, first, first + bytes, off, sdir) - first);
}

template <typename Dev>
inline constexpr void
p_write_all_bytes_n_norm(Dev &dev, ::std::byte const *first, ::std::size_t bytes,
						 ::fast_io::intfpos_t off,
						 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if (bytes != 0u && first == nullptr) [[unlikely]]
	{
		raise_region_invalid();
	}
	(void)positioned_offset_step_add(off, sdir, bytes);
	if (!region_pointer_add_valid(first, bytes)) [[unlikely]]
	{
		raise_region_overflow();
	}
	p_write_all_bytes_norm(dev, first, first + bytes, off, sdir);
}

// =========================================================================
// 3. Positioned buffered sink (`pprint`/`pprintln`) & sliding scan window (`pscan`)
// =========================================================================

struct herb_sink_error_latch
{
#if defined(__HERBCEPTIONS__)
	::std::cxx_std_error failure{};

	inline constexpr herb_sink_error_latch() noexcept = default;
	herb_sink_error_latch(herb_sink_error_latch const &) = delete;
	herb_sink_error_latch &operator=(herb_sink_error_latch const &) = delete;

	inline ~herb_sink_error_latch() noexcept
	{
		auto const *domain{static_cast<::std::error_domain_singleton const *>(failure.domain)};
		if (domain != nullptr && domain->do_cleanup != nullptr)
		{
			domain->do_cleanup(failure.code);
		}
	}

	[[nodiscard]] inline bool has_error() const noexcept
	{
		return failure.domain != nullptr;
	}

	inline void capture(::std::error &err) noexcept
	{
		if (failure.domain == nullptr)
		{
			failure = err.release();
		}
	}

	inline void deliver() FAST_IO_HERBCEPTIONS_THROWS
	{
		if (failure.domain != nullptr) [[unlikely]]
		{
			auto err{failure};
			failure = {};
			throw throws err;
		}
	}
#else
	[[nodiscard]] inline constexpr bool has_error() const noexcept
	{
		return false;
	}

	inline constexpr void deliver() const noexcept
	{
	}
#endif
};

template <::std::integral Char, typename Dev>
struct positioned_output_sink
{
	using char_type = Char;
	using output_char_type = Char;

	static inline constexpr ::std::size_t cap_elems{
		(8192u / sizeof(Char)) > 64u ? (8192u / sizeof(Char)) : 64u};

	Dev *dev{};
	::fast_io::intfpos_t cur_offset{};
	::fast_io::intfpos_t bytes_written{};
	::fast_io::seekdir sdir{::fast_io::seekdir::beg};
	Char *curr_ptr{};
	Char buf[cap_elems];
#if __has_cpp_attribute(no_unique_address)
	[[no_unique_address]]
#endif
	herb_sink_error_latch herb_err{};

	inline constexpr explicit positioned_output_sink(
		Dev &d, ::fast_io::intfpos_t start_off,
		::fast_io::seekdir start_sdir) noexcept
		: dev(__builtin_addressof(d)), cur_offset(start_off), sdir(start_sdir), curr_ptr(buf)
	{
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != cap_elems; ++i)
			{
				buf[i] = Char{};
			}
		}
	}

#if __has_cpp_attribute(__gnu__::__noinline__)
	[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
	[[msvc::noinline]]
#endif
	inline void flush_range(Char const *first, Char const *last) FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const elems{static_cast<::std::size_t>(last - first)};
		if (elems == 0u)
		{
			return;
		}
		::std::size_t bytes{};
		if (!region_checked_mul(elems, sizeof(Char), bytes)) [[unlikely]]
		{
			raise_region_overflow();
		}
		::fast_io::intfpos_t const next_off{positioned_offset_step_add(cur_offset, sdir, bytes)};
		::fast_io::intfpos_t const next_total{positioned_offset_add(bytes_written, bytes)};
		p_write_all_bytes_norm(*dev, reinterpret_cast<::std::byte const *>(first),
							   reinterpret_cast<::std::byte const *>(first) + bytes, cur_offset, sdir);
		cur_offset = next_off;
		bytes_written = next_total;
	}

	inline void flush() FAST_IO_HERBCEPTIONS_THROWS
	{
		if (curr_ptr != buf)
		{
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
			flush_range(buf, curr_ptr);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
			curr_ptr = buf;
		}
	}
};

template <::std::integral Char, typename Dev>
struct positioned_output_sink_ref
{
	using char_type = Char;
	using output_char_type = Char;
	using native_handle_type = positioned_output_sink<Char, Dev> *;
	native_handle_type ptr{};
};

template <::std::integral Char, typename Dev>
inline constexpr ::std::true_type
	output_stream_immediate_define(::fast_io::io_type_t<positioned_output_sink_ref<Char, Dev>>) noexcept
{
	return {};
}

template <::std::integral Char, typename Dev>
inline constexpr Char *output_stream_try_reserve_define(positioned_output_sink_ref<Char, Dev> ref,
														::std::size_t count) noexcept
{
	auto *s{ref.ptr};
	if (s->herb_err.has_error()) [[unlikely]]
	{
		return nullptr;
	}
	auto *first{s->curr_ptr};
	auto *end_p{s->buf + positioned_output_sink<Char, Dev>::cap_elems};
	return static_cast<::std::size_t>(end_p - first) >= count ? first : nullptr;
}

template <::std::integral Char, typename Dev>
inline constexpr void output_stream_commit_reserved_define(positioned_output_sink_ref<Char, Dev> ref,
														   Char *last) noexcept
{
	ref.ptr->curr_ptr = last;
}

template <::std::integral Char, typename Dev>
inline constexpr bool output_stream_try_write_define(positioned_output_sink_ref<Char, Dev> ref,
													 Char const *first, Char const *last) noexcept
{
	if (first == last)
	{
		return true;
	}
	auto *s{ref.ptr};
	if (s->herb_err.has_error()) [[unlikely]]
	{
		return false;
	}
	::std::size_t const count{static_cast<::std::size_t>(last - first)};
	auto *curr{s->curr_ptr};
	auto *end_p{s->buf + positioned_output_sink<Char, Dev>::cap_elems};
	if (static_cast<::std::size_t>(end_p - curr) < count)
	{
		return false;
	}
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			curr[i] = first[i];
		}
	}
	else
	{
		__builtin_memcpy(curr, first, count * sizeof(Char));
	}
	s->curr_ptr = curr + count;
	return true;
}

template <::std::integral Char, typename Dev>
inline constexpr ::std::true_type print_deferred_obuffer_commit_safe(
	::fast_io::io_reserve_type_t<Char, positioned_output_sink_ref<Char, Dev>>) noexcept
{
	return {};
}

template <::std::integral Char, typename Dev>
inline constexpr ::std::true_type print_single_pass_bounded_obuffer_materialization_safe(
	::fast_io::io_reserve_type_t<Char, positioned_output_sink_ref<Char, Dev>>) noexcept
{
	return {};
}

template <::std::integral Char, typename Dev>
inline constexpr ::std::true_type print_compiler_constant_obuffer_materialization_safe(
	::fast_io::io_reserve_type_t<Char, positioned_output_sink_ref<Char, Dev>>) noexcept
{
	return {};
}

template <::std::integral Char, typename Dev>
inline constexpr ::std::true_type obuffer_address_distance_safe_define(
	::fast_io::io_reserve_type_t<Char, positioned_output_sink_ref<Char, Dev>>) noexcept
{
	return {};
}

template <::std::integral Char, typename Dev>
inline constexpr positioned_output_sink_ref<Char, Dev>
output_stream_ref_define(positioned_output_sink_ref<Char, Dev> ref) noexcept
{
	return ref;
}

template <::std::integral Char, typename Dev>
inline constexpr positioned_output_sink_ref<Char, Dev>
output_stream_ref_define(positioned_output_sink<Char, Dev> &s) noexcept
{
	return {__builtin_addressof(s)};
}

template <::std::integral Char, typename Dev>
inline constexpr positioned_output_sink_ref<Char, Dev>
output_stream_ref_define(positioned_output_sink<Char, Dev> &&s) noexcept
{
	return {__builtin_addressof(s)};
}

template <::std::integral Char, typename Dev>
inline constexpr Char *obuffer_begin(positioned_output_sink_ref<Char, Dev> ref) noexcept
{
	return ref.ptr->buf;
}

template <::std::integral Char, typename Dev>
inline constexpr Char *obuffer_curr(positioned_output_sink_ref<Char, Dev> ref) noexcept
{
	return ref.ptr->curr_ptr;
}

template <::std::integral Char, typename Dev>
inline constexpr Char *obuffer_end(positioned_output_sink_ref<Char, Dev> ref) noexcept
{
	return ref.ptr->buf + positioned_output_sink<Char, Dev>::cap_elems;
}

template <::std::integral Char, typename Dev>
inline constexpr void obuffer_set_curr(positioned_output_sink_ref<Char, Dev> ref, Char *ptr) noexcept
{
	ref.ptr->curr_ptr = ptr;
}

template <::std::integral Char, typename Dev>
inline void output_stream_char_put_overflow_define(positioned_output_sink_ref<Char, Dev> ref, Char ch)
{
	auto &s{*ref.ptr};
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		s.flush();
		*s.curr_ptr++ = ch;
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	s.flush();
	*s.curr_ptr++ = ch;
#endif
}

template <::std::integral Char, typename Dev>
inline void write_all_overflow_define(positioned_output_sink_ref<Char, Dev> ref, Char const *first,
									  Char const *last)
{
	auto &s{*ref.ptr};
	auto do_write = [&]() FAST_IO_HERBCEPTIONS_THROWS {
		s.flush();
		::std::size_t const n{static_cast<::std::size_t>(last - first)};
		if (n >= positioned_output_sink<Char, Dev>::cap_elems)
		{
			s.flush_range(first, last);
			return;
		}
		if (n != 0u)
		{
			__builtin_memcpy(s.curr_ptr, first, n * sizeof(Char));
			s.curr_ptr += n;
		}
	};
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		do_write();
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	do_write();
#endif
}

template <::std::integral Char, typename Dev>
inline void write_all_bytes_overflow_define(positioned_output_sink_ref<Char, Dev> ref, ::std::byte const *first,
											::std::byte const *last)
{
	auto &s{*ref.ptr};
	auto do_write = [&]() FAST_IO_HERBCEPTIONS_THROWS {
		s.flush();
		::std::size_t const n{static_cast<::std::size_t>(last - first)};
		if (n == 0u)
		{
			return;
		}
		::fast_io::intfpos_t const next_off{positioned_offset_step_add(s.cur_offset, s.sdir, n)};
		::fast_io::intfpos_t const next_total{positioned_offset_add(s.bytes_written, n)};
		p_write_all_bytes_norm(*s.dev, first, last, s.cur_offset, s.sdir);
		s.cur_offset = next_off;
		s.bytes_written = next_total;
	};
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		do_write();
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	do_write();
#endif
}

template <::std::integral Char, typename Dev>
inline void scatter_write_all_bytes_overflow_define(positioned_output_sink_ref<Char, Dev> ref,
													::fast_io::io_scatter_t const *scatters,
													::std::size_t count)
{
	for (::std::size_t i{}; i != count; ++i)
	{
		::std::size_t const len{scatters[i].len};
		if (len == 0u)
		{
			continue;
		}
		auto *s{ref.ptr};
		if constexpr (sizeof(Char) == 1u)
		{
			auto *curr{s->curr_ptr};
			auto *end_p{s->buf + positioned_output_sink<Char, Dev>::cap_elems};
			if (!s->herb_err.has_error() && static_cast<::std::size_t>(end_p - curr) >= len) [[likely]]
			{
				__builtin_memcpy(curr, scatters[i].base, len);
				s->curr_ptr = curr + len;
				continue;
			}
		}
		auto const *p{static_cast<::std::byte const *>(scatters[i].base)};
		write_all_bytes_overflow_define(ref, p, p + len);
	}
}

template <::std::integral Char, typename Dev>
struct positioned_scan_stream
{
	using char_type = Char;
	using input_char_type = Char;

	static inline constexpr ::std::size_t cap_elems{
		(8192u / sizeof(Char)) > 64u ? (8192u / sizeof(Char)) : 64u};

	Dev *dev{};
	::fast_io::intfpos_t base_file_off{};
	::fast_io::intfpos_t next_read_off{};
	::fast_io::seekdir sdir{::fast_io::seekdir::beg};
	Char *curr_ptr{};
	Char *end_ptr{};
	::std::size_t pending_subchar_bytes{};
	::std::byte subchar_buf[sizeof(Char)];
	Char buf[cap_elems];

	inline constexpr explicit positioned_scan_stream(
		Dev &d, ::fast_io::intfpos_t start_off,
		::fast_io::seekdir start_sdir) noexcept
		: dev(__builtin_addressof(d)), base_file_off(start_off), next_read_off(start_off), sdir(start_sdir),
		  curr_ptr(buf), end_ptr(buf)
	{
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != sizeof(Char); ++i)
			{
				subchar_buf[i] = ::std::byte{};
			}
			for (::std::size_t i{}; i != cap_elems; ++i)
			{
				buf[i] = Char{};
			}
		}
	}

	[[nodiscard]] inline ::fast_io::intfpos_t exact_cursor_offset() const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const elems{static_cast<::std::size_t>(curr_ptr - buf)};
		::std::size_t bytes{};
		if (!region_checked_mul(elems, sizeof(Char), bytes)) [[unlikely]]
		{
			raise_region_overflow();
		}
		return positioned_offset_step_add(base_file_off, sdir, bytes);
	}

	[[nodiscard]] inline bool refill() FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const consumed{static_cast<::std::size_t>(curr_ptr - buf)};
		::std::size_t const unconsumed{static_cast<::std::size_t>(end_ptr - curr_ptr)};
		if (consumed != 0u)
		{
			base_file_off = positioned_offset_step_add(base_file_off, sdir, consumed * sizeof(Char));
		}
		if (unconsumed != 0u)
		{
			__builtin_memmove(buf, curr_ptr, unconsumed * sizeof(Char));
		}
		curr_ptr = buf;
		end_ptr = buf + unconsumed;

		::std::size_t const free_elems{cap_elems - unconsumed};
		if (free_elems == 0u)
		{
			return true;
		}
		::std::byte *write_pos{reinterpret_cast<::std::byte *>(end_ptr)};
		if constexpr (sizeof(Char) > 1u)
		{
			if (pending_subchar_bytes != 0u)
			{
				__builtin_memcpy(write_pos, subchar_buf, pending_subchar_bytes);
				write_pos += pending_subchar_bytes;
			}
		}
		::std::size_t total_new_bytes{pending_subchar_bytes};
		pending_subchar_bytes = 0u;

		while (total_new_bytes < sizeof(Char))
		{
			::std::size_t const rem_cap{free_elems * sizeof(Char) - total_new_bytes};
			if (rem_cap == 0u)
			{
				break;
			}
			::std::byte *got_end{p_read_some_bytes_norm(*dev, write_pos, write_pos + rem_cap, next_read_off, sdir)};
			::std::size_t const got{static_cast<::std::size_t>(got_end - write_pos)};
			if (got == 0u)
			{
				break;
			}
			next_read_off = positioned_offset_step_add(next_read_off, sdir, got);
			write_pos += got;
			total_new_bytes += got;
			if constexpr (sizeof(Char) == 1u)
			{
				break;
			}
		}
		::std::size_t const whole_elems{total_new_bytes / sizeof(Char)};
		::std::size_t const rem_bytes{total_new_bytes % sizeof(Char)};
		if constexpr (sizeof(Char) > 1u)
		{
			if (rem_bytes != 0u)
			{
				__builtin_memcpy(subchar_buf, reinterpret_cast<::std::byte const *>(end_ptr) + whole_elems * sizeof(Char), rem_bytes);
				pending_subchar_bytes = rem_bytes;
			}
		}
		end_ptr += whole_elems;
		return whole_elems != 0u || unconsumed != 0u;
	}
};

template <::std::integral Char, typename Dev>
inline constexpr positioned_scan_stream<Char, Dev> &
input_stream_ref_define(positioned_scan_stream<Char, Dev> &s) noexcept
{
	return s;
}

template <::std::integral Char, typename Dev>
inline constexpr Char const *ibuffer_begin(positioned_scan_stream<Char, Dev> &s) noexcept
{
	return s.buf;
}

template <::std::integral Char, typename Dev>
inline constexpr Char const *ibuffer_curr(positioned_scan_stream<Char, Dev> &s) noexcept
{
	return s.curr_ptr;
}

template <::std::integral Char, typename Dev>
inline constexpr Char const *ibuffer_end(positioned_scan_stream<Char, Dev> &s) noexcept
{
	return s.end_ptr;
}

template <::std::integral Char, typename Dev>
inline constexpr void ibuffer_set_curr(positioned_scan_stream<Char, Dev> &s, Char const *ptr) noexcept
{
	s.curr_ptr = const_cast<Char *>(ptr);
}

template <::std::integral Char, typename Dev>
[[nodiscard]] inline bool ibuffer_underflow(positioned_scan_stream<Char, Dev> &s) FAST_IO_HERBCEPTIONS_THROWS
{
	return s.refill();
}

// =========================================================================
// 4. Region bounded output sinks (`rprint`/`rprintln`) & Region scan windows
// =========================================================================

/**
 * @brief Non-growing, non-overflowing contiguous Region output sink.
 * @details Clamps every write strictly within `[begin_ptr, end_ptr)`. Any overflow
 *          (scalar put, bulk write, scatter write, dynamic reserve, or context print)
 *          leaves memory past `end_ptr` completely untouched and latches sticky
 *          `overflowed = true` so `rprint`/`rprintln` can report error after formatting.
 */
template <::std::integral Char>
struct bounded_region_output_sink
{
	using char_type = Char;
	using output_char_type = Char;

	Char *begin_ptr{};
	Char *curr_ptr{};
	Char *end_ptr{};
	bool overflowed{};

	inline constexpr bounded_region_output_sink(Char *first, Char *last) noexcept
		: begin_ptr(first), curr_ptr(first), end_ptr(last)
	{
	}

	inline constexpr void append_clamped(Char const *first, Char const *last) noexcept
	{
		::std::size_t const req{static_cast<::std::size_t>(last - first)};
		if (req == 0u)
		{
			return;
		}
		::std::size_t const avail{static_cast<::std::size_t>(end_ptr - curr_ptr)};
		::std::size_t const take{req < avail ? req : avail};
		if (take != 0u)
		{
			FAST_IO_IF_CONSTEVAL
			{
				for (::std::size_t i{}; i != take; ++i)
				{
					curr_ptr[i] = first[i];
				}
			}
			else
			{
				__builtin_memcpy(curr_ptr, first, take * sizeof(Char));
			}
			curr_ptr += take;
		}
		if (req > avail) [[unlikely]]
		{
			overflowed = true;
		}
	}

	[[nodiscard]] inline constexpr ::std::size_t bytes_written() const noexcept
	{
		return static_cast<::std::size_t>(curr_ptr - begin_ptr) * sizeof(Char);
	}
};

template <::std::integral Char>
struct bounded_region_output_sink_ref
{
	using char_type = Char;
	using output_char_type = Char;
	using native_handle_type = bounded_region_output_sink<Char> *;
	native_handle_type ptr{};
};

template <::std::integral Char>
inline constexpr ::std::true_type
	output_stream_immediate_define(::fast_io::io_type_t<bounded_region_output_sink_ref<Char>>) noexcept
{
	return {};
}

template <::std::integral Char>
inline constexpr Char *output_stream_try_reserve_define(bounded_region_output_sink_ref<Char> ref,
														::std::size_t count) noexcept
{
	if (ref.ptr->overflowed) [[unlikely]]
	{
		return nullptr;
	}
	auto *first{ref.ptr->curr_ptr};
	if (first == nullptr || static_cast<::std::size_t>(ref.ptr->end_ptr - first) < count)
	{
		return nullptr;
	}
	return first;
}

template <::std::integral Char>
inline constexpr void output_stream_commit_reserved_define(bounded_region_output_sink_ref<Char> ref,
														   Char *last) noexcept
{
	ref.ptr->curr_ptr = last;
}

template <::std::integral Char>
inline constexpr bool output_stream_try_write_define(bounded_region_output_sink_ref<Char> ref,
													 Char const *first, Char const *last) noexcept
{
	if (first == last)
	{
		return true;
	}
	auto *s{ref.ptr};
	if (s->overflowed) [[unlikely]]
	{
		return false;
	}
	auto *curr{s->curr_ptr};
	::std::size_t const count{static_cast<::std::size_t>(last - first)};
	if (curr == nullptr || static_cast<::std::size_t>(s->end_ptr - curr) < count)
	{
		return false;
	}
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			curr[i] = first[i];
		}
	}
	else
	{
		__builtin_memcpy(curr, first, count * sizeof(Char));
	}
	s->curr_ptr = curr + count;
	return true;
}

template <::std::integral Char>
inline constexpr ::std::true_type print_deferred_obuffer_commit_safe(
	::fast_io::io_reserve_type_t<Char, bounded_region_output_sink_ref<Char>>) noexcept
{
	return {};
}

template <::std::integral Char>
inline constexpr ::std::true_type print_single_pass_bounded_obuffer_materialization_safe(
	::fast_io::io_reserve_type_t<Char, bounded_region_output_sink_ref<Char>>) noexcept
{
	return {};
}

template <::std::integral Char>
inline constexpr ::std::true_type print_compiler_constant_obuffer_materialization_safe(
	::fast_io::io_reserve_type_t<Char, bounded_region_output_sink_ref<Char>>) noexcept
{
	return {};
}

template <::std::integral Char>
inline constexpr ::std::true_type obuffer_address_distance_safe_define(
	::fast_io::io_reserve_type_t<Char, bounded_region_output_sink_ref<Char>>) noexcept
{
	return {};
}

template <::std::integral Char>
inline constexpr bounded_region_output_sink_ref<Char>
output_stream_ref_define(bounded_region_output_sink_ref<Char> ref) noexcept
{
	return ref;
}

template <::std::integral Char>
inline constexpr bounded_region_output_sink_ref<Char>
output_stream_ref_define(bounded_region_output_sink<Char> &s) noexcept
{
	return {__builtin_addressof(s)};
}

template <::std::integral Char>
inline constexpr bounded_region_output_sink_ref<Char>
output_stream_ref_define(bounded_region_output_sink<Char> &&s) noexcept
{
	return {__builtin_addressof(s)};
}

template <::std::integral Char>
inline constexpr Char *obuffer_begin(bounded_region_output_sink_ref<Char> s) noexcept
{
	return s.ptr->begin_ptr;
}

template <::std::integral Char>
inline constexpr Char *obuffer_curr(bounded_region_output_sink_ref<Char> s) noexcept
{
	return s.ptr->curr_ptr;
}

template <::std::integral Char>
inline constexpr Char *obuffer_end(bounded_region_output_sink_ref<Char> s) noexcept
{
	return s.ptr->end_ptr;
}

template <::std::integral Char>
inline constexpr void obuffer_set_curr(bounded_region_output_sink_ref<Char> s, Char *ptr) noexcept
{
	s.ptr->curr_ptr = ptr;
}

template <::std::integral Char>
inline constexpr void output_stream_char_put_overflow_define(bounded_region_output_sink_ref<Char> s, Char ch) noexcept
{
	if (s.ptr->curr_ptr < s.ptr->end_ptr)
	{
		*s.ptr->curr_ptr++ = ch;
		return;
	}
	s.ptr->overflowed = true;
}

template <::std::integral Char>
inline constexpr void write_all_overflow_define(bounded_region_output_sink_ref<Char> s, Char const *first,
												Char const *last) noexcept
{
	s.ptr->append_clamped(first, last);
}

template <::std::integral Char>
inline void write_all_bytes_overflow_define(bounded_region_output_sink_ref<Char> ref, ::std::byte const *first,
											::std::byte const *last) noexcept
{
	auto &s{*ref.ptr};
	::std::size_t const req_bytes{static_cast<::std::size_t>(last - first)};
	if (req_bytes == 0u)
	{
		return;
	}
	::std::size_t const avail_bytes{static_cast<::std::size_t>(s.end_ptr - s.curr_ptr) * sizeof(Char)};
	::std::size_t const take_bytes{req_bytes < avail_bytes ? req_bytes : avail_bytes};
	::std::size_t const whole_elems{take_bytes / sizeof(Char)};
	if (whole_elems != 0u)
	{
		__builtin_memcpy(s.curr_ptr, first, whole_elems * sizeof(Char));
		s.curr_ptr += whole_elems;
	}
	if (req_bytes > avail_bytes || (take_bytes % sizeof(Char)) != 0u) [[unlikely]]
	{
		s.overflowed = true;
	}
}

template <::std::integral Char>
inline void scatter_write_all_bytes_overflow_define(bounded_region_output_sink_ref<Char> ref,
													::fast_io::io_scatter_t const *scatters,
													::std::size_t count) noexcept
{
	for (::std::size_t i{}; i != count; ++i)
	{
		auto const *p{static_cast<::std::byte const *>(scatters[i].base)};
		write_all_bytes_overflow_define(ref, p, p + scatters[i].len);
	}
}

template <typename Reg>
[[nodiscard]] inline constexpr ::std::byte *
r_read_some_bytes_impl(Reg &reg, ::std::size_t offset, ::std::byte *first,
					   ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	if (offset > rsize) [[unlikely]]
	{
		raise_region_overflow();
	}
	::std::size_t const req{static_cast<::std::size_t>(last - first)};
	::std::size_t const avail{rsize - offset};
	::std::size_t const n{req < avail ? req : avail};
	if (n == 0u)
	{
		return first;
	}
	if constexpr (::fast_io::contiguous_input_region<Reg>)
	{
		::std::byte const *src{region_as_byte_cptr(region_input_data_define(reg))};
		region_copy_bytes_checked(src + offset, n, first);
		return first + n;
	}
	else if constexpr (requires {
						   region_read_some_bytes_define(
							   reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, first + n);
					   })
	{
		return region_read_some_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, first + n);
	}
	else if constexpr (requires {
						   region_read_all_bytes_define(
							   reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, first + n);
					   })
	{
		region_read_all_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, first + n);
		return first + n;
	}
	else
	{
		io_scatter_t sc{first, n};
		auto const st{region_scatter_read_some_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, __builtin_addressof(sc), 1u)};
		return st.position == 1u ? first + n : first + st.position_in_scatter;
	}
}

template <typename Reg>
inline constexpr void r_read_all_bytes_impl(Reg &reg, ::std::size_t offset, ::std::byte *first,
											::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const req{static_cast<::std::size_t>(last - first)};
	if (!region_range_valid(rsize, offset, req)) [[unlikely]]
	{
		if (offset > rsize)
		{
			raise_region_overflow();
		}
		raise_region_eof();
	}
	if (req == 0u)
	{
		return;
	}
	if constexpr (::fast_io::contiguous_input_region<Reg>)
	{
		::std::byte const *src{region_as_byte_cptr(region_input_data_define(reg))};
		region_copy_bytes_checked(src + offset, req, first);
	}
	else if constexpr (requires {
						   region_read_all_bytes_define(
							   reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, last);
					   })
	{
		region_read_all_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, last);
	}
	else
	{
		::std::byte *cur{first};
		::std::size_t cur_off{offset};
		while (cur != last)
		{
			::std::byte *next{r_read_some_bytes_impl(reg, cur_off, cur, last)};
			if (next == cur) [[unlikely]]
			{
				raise_region_eof();
			}
			cur_off += static_cast<::std::size_t>(next - cur);
			cur = next;
		}
	}
}

template <typename Reg>
[[nodiscard]] inline constexpr ::std::byte const *
r_write_some_bytes_impl(Reg &reg, ::std::size_t offset, ::std::byte const *first,
						::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	if (offset > rsize) [[unlikely]]
	{
		raise_region_overflow();
	}
	::std::size_t const req{static_cast<::std::size_t>(last - first)};
	::std::size_t const avail{rsize - offset};
	::std::size_t const n{req < avail ? req : avail};
	if (n == 0u)
	{
		return first;
	}
	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		::std::byte *dst{region_as_byte_ptr(region_output_data_define(reg))};
		region_copy_bytes_checked(first, n, dst + offset);
		return first + n;
	}
	else if constexpr (requires {
						   region_write_some_bytes_define(
							   reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, first + n);
					   })
	{
		return region_write_some_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, first + n);
	}
	else if constexpr (requires {
						   region_write_all_bytes_define(
							   reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, first + n);
					   })
	{
		region_write_all_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, first + n);
		return first + n;
	}
	else
	{
		io_scatter_t sc{first, n};
		auto const st{region_scatter_write_some_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, __builtin_addressof(sc), 1u)};
		return st.position == 1u ? first + n : first + st.position_in_scatter;
	}
}

template <typename Reg>
inline constexpr void r_write_all_bytes_impl(Reg &reg, ::std::size_t offset, ::std::byte const *first,
											 ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const req{static_cast<::std::size_t>(last - first)};
	if (!region_range_valid(rsize, offset, req)) [[unlikely]]
	{
		raise_region_overflow();
	}
	if (req == 0u)
	{
		return;
	}
	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		::std::byte *dst{region_as_byte_ptr(region_output_data_define(reg))};
		region_copy_bytes_checked(first, req, dst + offset);
	}
	else if constexpr (requires {
						   region_write_all_bytes_define(
							   reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, last);
					   })
	{
		region_write_all_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, last);
	}
	else
	{
		::std::byte const *cur{first};
		::std::size_t cur_off{offset};
		while (cur != last)
		{
			::std::byte const *next{r_write_some_bytes_impl(reg, cur_off, cur, last)};
			if (next == cur) [[unlikely]]
			{
				raise_region_overflow();
			}
			cur_off += static_cast<::std::size_t>(next - cur);
			cur = next;
		}
	}
}

template <typename Reg>
[[nodiscard]] inline constexpr ::std::size_t
r_read_some_bytes_n_impl(Reg &reg, ::std::size_t offset, ::std::byte *first,
						 ::std::size_t req_bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	if (req_bytes != 0u && first == nullptr) [[unlikely]]
	{
		raise_region_invalid();
	}
	::std::size_t const rsize{region_size_define(reg)};
	if (offset > rsize) [[unlikely]]
	{
		raise_region_overflow();
	}
	::std::size_t const avail{rsize - offset};
	::std::size_t const n{req_bytes < avail ? req_bytes : avail};
	if (n == 0u)
	{
		return 0u;
	}
	if (!region_pointer_add_valid(first, n)) [[unlikely]]
	{
		raise_region_overflow();
	}
	return static_cast<::std::size_t>(r_read_some_bytes_impl(reg, offset, first, first + n) - first);
}

template <typename Reg>
inline constexpr void r_read_all_bytes_n_impl(Reg &reg, ::std::size_t offset, ::std::byte *first,
											  ::std::size_t req_bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	if (req_bytes != 0u && first == nullptr) [[unlikely]]
	{
		raise_region_invalid();
	}
	::std::size_t const rsize{region_size_define(reg)};
	if (!region_range_valid(rsize, offset, req_bytes)) [[unlikely]]
	{
		if (offset > rsize)
		{
			raise_region_overflow();
		}
		raise_region_eof();
	}
	if (req_bytes == 0u)
	{
		return;
	}
	if (!region_pointer_add_valid(first, req_bytes)) [[unlikely]]
	{
		raise_region_overflow();
	}
	r_read_all_bytes_impl(reg, offset, first, first + req_bytes);
}

template <typename Reg>
[[nodiscard]] inline constexpr ::std::size_t
r_write_some_bytes_n_impl(Reg &reg, ::std::size_t offset, ::std::byte const *first,
						  ::std::size_t req_bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	if (req_bytes != 0u && first == nullptr) [[unlikely]]
	{
		raise_region_invalid();
	}
	::std::size_t const rsize{region_size_define(reg)};
	if (offset > rsize) [[unlikely]]
	{
		raise_region_overflow();
	}
	::std::size_t const avail{rsize - offset};
	::std::size_t const n{req_bytes < avail ? req_bytes : avail};
	if (n == 0u)
	{
		return 0u;
	}
	if (!region_pointer_add_valid(first, n)) [[unlikely]]
	{
		raise_region_overflow();
	}
	return static_cast<::std::size_t>(r_write_some_bytes_impl(reg, offset, first, first + n) - first);
}

template <typename Reg>
inline constexpr void r_write_all_bytes_n_impl(Reg &reg, ::std::size_t offset, ::std::byte const *first,
											   ::std::size_t req_bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	if (req_bytes != 0u && first == nullptr) [[unlikely]]
	{
		raise_region_invalid();
	}
	::std::size_t const rsize{region_size_define(reg)};
	if (!region_range_valid(rsize, offset, req_bytes)) [[unlikely]]
	{
		raise_region_overflow();
	}
	if (req_bytes == 0u)
	{
		return;
	}
	if (!region_pointer_add_valid(first, req_bytes)) [[unlikely]]
	{
		raise_region_overflow();
	}
	r_write_all_bytes_impl(reg, offset, first, first + req_bytes);
}

/**
 * @brief Strictly bounded staging sink for non-contiguous or unaligned Region outputs.
 * @details Clamps staged writes to `remaining_bytes = region_size - offset`, NEVER calls
 *          `r_write_all_bytes_impl` beyond `remaining_bytes`, and sets `overflowed = true`
 *          if formatting attempts to emit more than `remaining_bytes`.
 */
template <::std::integral Char, typename Reg>
struct bounded_device_region_output_sink
{
	using char_type = Char;
	using output_char_type = Char;

	static inline constexpr ::std::size_t cap_elems{
		(8192u / sizeof(Char)) > 64u ? (8192u / sizeof(Char)) : 64u};

	Reg *reg{};
	::std::size_t cur_offset{};
	::std::size_t remaining_bytes{};
	::std::size_t total_written_bytes{};
	Char *curr_ptr{};
	Char buf[cap_elems];
	bool overflowed{};
#if __has_cpp_attribute(no_unique_address)
	[[no_unique_address]]
#endif
	herb_sink_error_latch herb_err{};

	inline constexpr explicit bounded_device_region_output_sink(Reg &r, ::std::size_t start_off,
																::std::size_t region_total) noexcept
		: reg(__builtin_addressof(r)),
		  cur_offset(start_off),
		  remaining_bytes(region_total - start_off),
		  curr_ptr(buf)
	{
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != cap_elems; ++i)
			{
				buf[i] = Char{};
			}
		}
	}

	inline void write_bounded_bytes(::std::byte const *first, ::std::size_t req_bytes) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (req_bytes == 0u)
		{
			return;
		}
		::std::size_t const take{req_bytes < remaining_bytes ? req_bytes : remaining_bytes};
		if (take != 0u)
		{
			r_write_all_bytes_impl(*reg, cur_offset, first, first + take);
			cur_offset += take;
			remaining_bytes -= take;
			total_written_bytes += take;
		}
		if (req_bytes > take) [[unlikely]]
		{
			overflowed = true;
		}
	}

	inline void flush() FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const elems{static_cast<::std::size_t>(curr_ptr - buf)};
		curr_ptr = buf;
		if (elems != 0u)
		{
			write_bounded_bytes(reinterpret_cast<::std::byte const *>(buf), elems * sizeof(Char));
		}
	}
};

template <::std::integral Char, typename Reg>
inline constexpr bounded_device_region_output_sink<Char, Reg> &
output_stream_ref_define(bounded_device_region_output_sink<Char, Reg> &s) noexcept
{
	return s;
}

template <::std::integral Char, typename Reg>
inline constexpr Char *obuffer_begin(bounded_device_region_output_sink<Char, Reg> &s) noexcept
{
	return s.buf;
}

template <::std::integral Char, typename Reg>
inline constexpr Char *obuffer_curr(bounded_device_region_output_sink<Char, Reg> &s) noexcept
{
	return s.curr_ptr;
}

template <::std::integral Char, typename Reg>
inline constexpr Char *obuffer_end(bounded_device_region_output_sink<Char, Reg> &s) noexcept
{
	return s.buf + bounded_device_region_output_sink<Char, Reg>::cap_elems;
}

template <::std::integral Char, typename Reg>
inline constexpr void obuffer_set_curr(bounded_device_region_output_sink<Char, Reg> &s, Char *ptr) noexcept
{
	s.curr_ptr = ptr;
}

template <::std::integral Char, typename Reg>
inline void output_stream_char_put_overflow_define(bounded_device_region_output_sink<Char, Reg> &s, Char ch)
{
	auto do_put = [&]() FAST_IO_HERBCEPTIONS_THROWS {
		s.flush();
		if (s.remaining_bytes < sizeof(Char)) [[unlikely]]
		{
			s.overflowed = true;
			return;
		}
		*s.curr_ptr++ = ch;
	};
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		do_put();
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	do_put();
#endif
}

template <::std::integral Char, typename Reg>
inline void write_all_overflow_define(bounded_device_region_output_sink<Char, Reg> &s, Char const *first,
									  Char const *last)
{
	auto do_write = [&]() FAST_IO_HERBCEPTIONS_THROWS {
		s.flush();
		::std::size_t const elems{static_cast<::std::size_t>(last - first)};
		if (elems == 0u)
		{
			return;
		}
		::std::size_t req_bytes{};
		if (!region_checked_mul(elems, sizeof(Char), req_bytes)) [[unlikely]]
		{
			s.overflowed = true;
			return;
		}
		if (elems >= bounded_device_region_output_sink<Char, Reg>::cap_elems || req_bytes > s.remaining_bytes)
		{
			s.write_bounded_bytes(reinterpret_cast<::std::byte const *>(first), req_bytes);
			return;
		}
		__builtin_memcpy(s.curr_ptr, first, req_bytes);
		s.curr_ptr += elems;
	};
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		do_write();
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	do_write();
#endif
}

template <::std::integral Char, typename Reg>
inline void write_all_bytes_overflow_define(bounded_device_region_output_sink<Char, Reg> &s, ::std::byte const *first,
											::std::byte const *last)
{
	auto do_write = [&]() FAST_IO_HERBCEPTIONS_THROWS {
		s.flush();
		s.write_bounded_bytes(first, static_cast<::std::size_t>(last - first));
	};
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		do_write();
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	do_write();
#endif
}

template <::std::integral Char, typename Reg>
inline void scatter_write_all_bytes_overflow_define(bounded_device_region_output_sink<Char, Reg> &s,
													::fast_io::io_scatter_t const *scatters,
													::std::size_t count)
{
	auto do_write = [&]() FAST_IO_HERBCEPTIONS_THROWS {
		s.flush();
		for (::std::size_t i{}; i != count; ++i)
		{
			auto const *p{static_cast<::std::byte const *>(scatters[i].base)};
			s.write_bounded_bytes(p, scatters[i].len);
		}
	};
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		do_write();
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	do_write();
#endif
}

template <::std::integral Char, typename Reg>
struct bounded_region_scan_stream
{
	using char_type = Char;
	using input_char_type = Char;

	static inline constexpr ::std::size_t cap_elems{
		(8192u / sizeof(Char)) > 64u ? (8192u / sizeof(Char)) : 64u};

	Reg *reg{};
	::std::size_t base_off{};
	::std::size_t next_read_off{};
	::std::size_t end_limit{};
	Char *curr_ptr{};
	Char *end_ptr{};
	::std::size_t pending_subchar_bytes{};
	::std::byte subchar_buf[sizeof(Char)];
	Char buf[cap_elems];

	inline constexpr explicit bounded_region_scan_stream(Reg &r, ::std::size_t start_off,
														 ::std::size_t region_total) noexcept
		: reg(__builtin_addressof(r)),
		  base_off(start_off),
		  next_read_off(start_off),
		  end_limit(region_total),
		  curr_ptr(buf),
		  end_ptr(buf)
	{
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != sizeof(Char); ++i)
			{
				subchar_buf[i] = ::std::byte{};
			}
			for (::std::size_t i{}; i != cap_elems; ++i)
			{
				buf[i] = Char{};
			}
		}
	}

	[[nodiscard]] inline constexpr ::std::size_t exact_cursor_offset() const noexcept
	{
		return base_off + static_cast<::std::size_t>(curr_ptr - buf) * sizeof(Char);
	}

	[[nodiscard]] inline bool refill() FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const consumed{static_cast<::std::size_t>(curr_ptr - buf)};
		::std::size_t const unconsumed{static_cast<::std::size_t>(end_ptr - curr_ptr)};
		base_off += consumed * sizeof(Char);
		if (unconsumed != 0u)
		{
			__builtin_memmove(buf, curr_ptr, unconsumed * sizeof(Char));
		}
		curr_ptr = buf;
		end_ptr = buf + unconsumed;

		::std::size_t const free_elems{cap_elems - unconsumed};
		if (free_elems == 0u || next_read_off >= end_limit)
		{
			return unconsumed != 0u;
		}
		::std::byte *write_pos{reinterpret_cast<::std::byte *>(end_ptr)};
		if constexpr (sizeof(Char) > 1u)
		{
			if (pending_subchar_bytes != 0u)
			{
				__builtin_memcpy(write_pos, subchar_buf, pending_subchar_bytes);
				write_pos += pending_subchar_bytes;
			}
		}
		::std::size_t const avail_region{end_limit - next_read_off};
		::std::size_t const max_bytes{free_elems * sizeof(Char) - pending_subchar_bytes};
		::std::size_t to_read{avail_region < max_bytes ? avail_region : max_bytes};
		::std::size_t total_new{pending_subchar_bytes};
		pending_subchar_bytes = 0u;

		while (to_read != 0u)
		{
			::std::byte *got_end{r_read_some_bytes_impl(*reg, next_read_off, write_pos, write_pos + to_read)};
			::std::size_t const got{static_cast<::std::size_t>(got_end - write_pos)};
			if (got == 0u)
			{
				break;
			}
			next_read_off += got;
			write_pos += got;
			total_new += got;
			to_read -= got;
			if constexpr (sizeof(Char) == 1u)
			{
				break;
			}
		}
		::std::size_t const whole_elems{total_new / sizeof(Char)};
		::std::size_t const rem_bytes{total_new % sizeof(Char)};
		if constexpr (sizeof(Char) > 1u)
		{
			if (rem_bytes != 0u)
			{
				__builtin_memcpy(subchar_buf, reinterpret_cast<::std::byte const *>(end_ptr) + whole_elems * sizeof(Char),
								 rem_bytes);
				pending_subchar_bytes = rem_bytes;
			}
		}
		end_ptr += whole_elems;
		return whole_elems != 0u || unconsumed != 0u;
	}
};

template <::std::integral Char, typename Reg>
inline constexpr bounded_region_scan_stream<Char, Reg> &
input_stream_ref_define(bounded_region_scan_stream<Char, Reg> &s) noexcept
{
	return s;
}

template <::std::integral Char, typename Reg>
inline constexpr Char const *ibuffer_begin(bounded_region_scan_stream<Char, Reg> &s) noexcept
{
	return s.buf;
}

template <::std::integral Char, typename Reg>
inline constexpr Char const *ibuffer_curr(bounded_region_scan_stream<Char, Reg> &s) noexcept
{
	return s.curr_ptr;
}

template <::std::integral Char, typename Reg>
inline constexpr Char const *ibuffer_end(bounded_region_scan_stream<Char, Reg> &s) noexcept
{
	return s.end_ptr;
}

template <::std::integral Char, typename Reg>
inline constexpr void ibuffer_set_curr(bounded_region_scan_stream<Char, Reg> &s, Char const *ptr) noexcept
{
	s.curr_ptr = const_cast<Char *>(ptr);
}

template <::std::integral Char, typename Reg>
[[nodiscard]] inline bool ibuffer_underflow(bounded_region_scan_stream<Char, Reg> &s) FAST_IO_HERBCEPTIONS_THROWS
{
	return s.refill();
}

// =========================================================================
// 5. Bounded transcoder feed & drain chains (Body + `.finish()` bounds-safe!)
// =========================================================================

template <::std::integral Char, typename DownstreamFn>
inline void drive_region_transcode_bytes(auto &eng, ::std::byte const *in_first, ::std::byte const *in_last,
										 DownstreamFn &&emit, bool is_finish) FAST_IO_HERBCEPTIONS_THROWS
{
	using eng_t = ::std::remove_cvref_t<decltype(eng)>;
	using from_u = typename eng_t::from_value_type;
	using to_u = typename eng_t::to_value_type;

	constexpr ::std::size_t stage_cap{4096u};
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 16
	to_u stage_buf[stage_cap / sizeof(to_u)]{};
#else
	to_u stage_buf[stage_cap / sizeof(to_u)];
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != (stage_cap / sizeof(to_u)); ++i)
		{
			stage_buf[i] = to_u{};
		}
	}
#endif

	if (!is_finish)
	{
		if constexpr (::std::same_as<from_u, ::std::byte>)
		{
			::std::byte const *cur{in_first};
			while (cur != in_last)
			{
				auto const res{::fast_io::operations::transcode_process(
					eng, cur, in_last, stage_buf, stage_buf + (stage_cap / sizeof(to_u)))};
				if (res.to_next != stage_buf)
				{
					emit(reinterpret_cast<::std::byte const *>(stage_buf),
						 reinterpret_cast<::std::byte const *>(res.to_next));
				}
				if (res.from_next == cur && res.to_next == stage_buf) [[unlikely]]
				{
					raise_region_invalid();
				}
				cur = res.from_next;
			}
		}
		else
		{
			auto const *cur{reinterpret_cast<from_u const *>(in_first)};
			auto const *end_u{reinterpret_cast<from_u const *>(in_last)};
			while (cur != end_u)
			{
				auto const res{::fast_io::operations::transcode_process(
					eng, cur, end_u, stage_buf, stage_buf + (stage_cap / sizeof(to_u)))};
				if (res.to_next != stage_buf)
				{
					emit(reinterpret_cast<::std::byte const *>(stage_buf),
						 reinterpret_cast<::std::byte const *>(res.to_next));
				}
				if (res.from_next == cur && res.to_next == stage_buf) [[unlikely]]
				{
					raise_region_invalid();
				}
				cur = res.from_next;
			}
		}
	}
	else
	{
		for (;;)
		{
			auto const res{::fast_io::operations::transcode_finish(
				eng, stage_buf, stage_buf + (stage_cap / sizeof(to_u)))};
			if (res.to_next != stage_buf)
			{
				emit(reinterpret_cast<::std::byte const *>(stage_buf),
					 reinterpret_cast<::std::byte const *>(res.to_next));
			}
			if (res.status == transcode_drain_status::complete)
			{
				break;
			}
			if (res.to_next == stage_buf) [[unlikely]]
			{
				raise_region_invalid();
			}
		}
	}
}

template <::std::integral InChar, typename Emitter>
struct transcoder_raw_collector_sink
{
	using char_type = InChar;
	using output_char_type = InChar;
	static inline constexpr ::std::size_t cap_elems{
		(4096u / sizeof(InChar)) > 64u ? (4096u / sizeof(InChar)) : 64u};

	Emitter *emit_ptr{};
	InChar *curr_ptr{};
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ < 16
	InChar buf[cap_elems]{};
#else
	InChar buf[cap_elems];
#endif
#if __has_cpp_attribute(no_unique_address)
	[[no_unique_address]]
#endif
	herb_sink_error_latch herb_err{};

	inline constexpr explicit transcoder_raw_collector_sink(Emitter &e) noexcept
		: emit_ptr(__builtin_addressof(e)), curr_ptr(buf)
	{
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != cap_elems; ++i)
			{
				buf[i] = InChar{};
			}
		}
	}

	inline void flush() FAST_IO_HERBCEPTIONS_THROWS
	{
		if (curr_ptr != buf)
		{
			(*emit_ptr)(reinterpret_cast<::std::byte const *>(buf),
						reinterpret_cast<::std::byte const *>(curr_ptr));
			curr_ptr = buf;
		}
	}
};

template <::std::integral InChar, typename Emitter>
inline constexpr transcoder_raw_collector_sink<InChar, Emitter> &
output_stream_ref_define(transcoder_raw_collector_sink<InChar, Emitter> &s) noexcept
{
	return s;
}
template <::std::integral InChar, typename Emitter>
inline constexpr InChar *obuffer_begin(transcoder_raw_collector_sink<InChar, Emitter> &s) noexcept
{
	return s.buf;
}
template <::std::integral InChar, typename Emitter>
inline constexpr InChar *obuffer_curr(transcoder_raw_collector_sink<InChar, Emitter> &s) noexcept
{
	return s.curr_ptr;
}
template <::std::integral InChar, typename Emitter>
inline constexpr InChar *obuffer_end(transcoder_raw_collector_sink<InChar, Emitter> &s) noexcept
{
	return s.buf + transcoder_raw_collector_sink<InChar, Emitter>::cap_elems;
}
template <::std::integral InChar, typename Emitter>
inline constexpr void obuffer_set_curr(transcoder_raw_collector_sink<InChar, Emitter> &s, InChar *p) noexcept
{
	s.curr_ptr = p;
}
template <::std::integral InChar, typename Emitter>
inline void output_stream_char_put_overflow_define(transcoder_raw_collector_sink<InChar, Emitter> &s, InChar ch)
{
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		s.flush();
		*s.curr_ptr++ = ch;
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	s.flush();
	*s.curr_ptr++ = ch;
#endif
}
template <::std::integral InChar, typename Emitter>
inline void write_all_overflow_define(transcoder_raw_collector_sink<InChar, Emitter> &s, InChar const *f,
									  InChar const *l)
{
	auto do_write = [&]() FAST_IO_HERBCEPTIONS_THROWS {
		s.flush();
		::std::size_t const elems{static_cast<::std::size_t>(l - f)};
		if (elems >= transcoder_raw_collector_sink<InChar, Emitter>::cap_elems)
		{
			(*s.emit_ptr)(reinterpret_cast<::std::byte const *>(f), reinterpret_cast<::std::byte const *>(l));
			return;
		}
		if (elems != 0u)
		{
			__builtin_memcpy(s.curr_ptr, f, elems * sizeof(InChar));
			s.curr_ptr += elems;
		}
	};
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		do_write();
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	do_write();
#endif
}
template <::std::integral InChar, typename Emitter>
inline void write_all_bytes_overflow_define(transcoder_raw_collector_sink<InChar, Emitter> &s, ::std::byte const *f,
											::std::byte const *l)
{
#if defined(__HERBCEPTIONS__)
	if (s.herb_err.has_error()) [[unlikely]]
	{
		return;
	}
	try
	{
		s.flush();
		(*s.emit_ptr)(f, l);
	}
	catch throws(::std::error err)
	{
		s.herb_err.capture(err);
	}
#else
	s.flush();
	(*s.emit_ptr)(f, l);
#endif
}

template <typename Out>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr decltype(auto) region_otranscoder_root(Out &out) noexcept
{
	if constexpr (any_otranscoder_wrapper<Out>)
	{
		return region_otranscoder_root(transcoder_child_handle(out));
	}
	else
	{
		return unwrap_nonstream_endpoint(out);
	}
}

template <typename In>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr decltype(auto) region_itranscoder_root(In &in) noexcept
{
	if constexpr (any_itranscoder_wrapper<In>)
	{
		return region_itranscoder_root(transcoder_child_handle(in));
	}
	else
	{
		return unwrap_nonstream_endpoint(in);
	}
}

template <typename Out, typename OnChunkFn>
inline void region_otranscoder_run_with_stages(Out &out, OnChunkFn &&on_leaf_chunk,
											   auto &&write_top) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (any_otranscoder_wrapper<Out>)
	{
		auto &eng_ref{otranscoder_engine_member(out)};
		using eng_t = ::std::remove_cvref_t<decltype(eng_ref)>;
		using stage_eng_t = ::std::conditional_t<::std::copy_constructible<eng_t>, eng_t, eng_t &>;
		stage_eng_t eng{eng_ref};
		auto &child{transcoder_child_handle(out)};
		if constexpr (any_otranscoder_wrapper<decltype(child)>)
		{
			region_otranscoder_run_with_stages(
				child, on_leaf_chunk,
				[&](auto &grandchild_sink) FAST_IO_HERBCEPTIONS_THROWS {
					auto my_emit = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
						drive_region_transcode_bytes<char>(eng, f, l, grandchild_sink, false);
					};
					write_top(my_emit);
					drive_region_transcode_bytes<char>(eng, nullptr, nullptr, grandchild_sink, true);
				});
		}
		else
		{
			auto top_emit = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
				drive_region_transcode_bytes<char>(eng, f, l, on_leaf_chunk, false);
			};
			write_top(top_emit);
			drive_region_transcode_bytes<char>(eng, nullptr, nullptr, on_leaf_chunk, true);
		}
	}
}

template <typename Eng>
struct direct_contiguous_region_transcode_sink
{
	using eng_t = ::std::remove_cvref_t<Eng>;
	using from_u = typename eng_t::from_value_type;
	using to_u = typename eng_t::to_value_type;
	using stage_eng_t = ::std::conditional_t<::std::copy_constructible<eng_t>, eng_t, eng_t &>;
	static inline constexpr ::std::size_t tail_cap{(64u / sizeof(to_u)) > 8u ? (64u / sizeof(to_u)) : 8u};

	stage_eng_t eng;
	::std::byte *dst_base{};
	to_u *dst_cur{};
	to_u *dst_end{};
	bool overflowed{};

	inline direct_contiguous_region_transcode_sink(Eng &e, ::std::byte *base, ::std::size_t offset, ::std::size_t rsize) noexcept
		: eng(e),
		  dst_base(base),
		  dst_cur(reinterpret_cast<to_u *>(base + offset)),
		  dst_end(reinterpret_cast<to_u *>(base + rsize))
	{
	}

	inline void operator()(::std::byte const *in_first, ::std::byte const *in_last) FAST_IO_HERBCEPTIONS_THROWS
	{
		if (overflowed || in_first == in_last)
		{
			return;
		}
		auto const *cur{reinterpret_cast<from_u const *>(in_first)};
		auto const *const end_u{reinterpret_cast<from_u const *>(in_last)};
		while (cur != end_u)
		{
			if (dst_cur != dst_end) [[likely]]
			{
				auto const res{::fast_io::operations::transcode_process(eng, cur, end_u, dst_cur, dst_end)};
				cur = res.from_next;
				dst_cur = res.to_next;
				if (cur == end_u) [[likely]]
				{
					return;
				}
			}
			to_u tail_buf[tail_cap];
			auto const tres{::fast_io::operations::transcode_process(eng, cur, end_u, tail_buf, tail_buf + tail_cap)};
			if (tres.from_next == cur && tres.to_next == tail_buf) [[unlikely]]
			{
				raise_region_invalid();
			}
			cur = tres.from_next;
			::std::size_t const produced_bytes{static_cast<::std::size_t>(
				reinterpret_cast<::std::byte const *>(tres.to_next) - reinterpret_cast<::std::byte const *>(tail_buf))};
			::std::size_t const avail_bytes{static_cast<::std::size_t>(
				reinterpret_cast<::std::byte const *>(dst_end) - reinterpret_cast<::std::byte const *>(dst_cur))};
			if (produced_bytes > avail_bytes) [[unlikely]]
			{
				if (avail_bytes != 0u)
				{
					__builtin_memcpy(dst_cur, tail_buf, avail_bytes);
					dst_cur = dst_end;
				}
				overflowed = true;
				return;
			}
			if (produced_bytes != 0u)
			{
				__builtin_memcpy(dst_cur, tail_buf, produced_bytes);
				dst_cur = reinterpret_cast<to_u *>(reinterpret_cast<::std::byte *>(dst_cur) + produced_bytes);
			}
		}
	}

	inline ::std::size_t finish() FAST_IO_HERBCEPTIONS_THROWS
	{
		if (!overflowed) [[likely]]
		{
			auto const fres{::fast_io::operations::transcode_finish(eng, dst_cur, dst_end)};
			dst_cur = fres.to_next;
			if (fres.status != transcode_drain_status::complete) [[unlikely]]
			{
				for (;;)
				{
					to_u tail_buf[tail_cap];
					auto const tres{::fast_io::operations::transcode_finish(eng, tail_buf, tail_buf + tail_cap)};
					::std::size_t const produced_bytes{static_cast<::std::size_t>(
						reinterpret_cast<::std::byte const *>(tres.to_next) -
						reinterpret_cast<::std::byte const *>(tail_buf))};
					::std::size_t const avail_bytes{static_cast<::std::size_t>(
						reinterpret_cast<::std::byte const *>(dst_end) -
						reinterpret_cast<::std::byte const *>(dst_cur))};
					if (produced_bytes > avail_bytes)
					{
						if (avail_bytes != 0u)
						{
							__builtin_memcpy(dst_cur, tail_buf, avail_bytes);
							dst_cur = dst_end;
						}
						overflowed = true;
						break;
					}
					if (produced_bytes != 0u)
					{
						__builtin_memcpy(dst_cur, tail_buf, produced_bytes);
						dst_cur = reinterpret_cast<to_u *>(reinterpret_cast<::std::byte *>(dst_cur) + produced_bytes);
					}
					if (tres.status == transcode_drain_status::complete)
					{
						break;
					}
					if (tres.to_next == tail_buf) [[unlikely]]
					{
						raise_region_invalid();
					}
				}
			}
		}
		if (overflowed) [[unlikely]]
		{
			raise_region_overflow();
		}
		return static_cast<::std::size_t>(reinterpret_cast<::std::byte const *>(dst_cur) - dst_base);
	}
};

template <bool Line, ::std::integral DefaultChar, ::fast_io::tx::tx_spec Spec, typename Handle, typename... Args>
inline constexpr ::std::size_t
rprint_tx_endpoint_impl(basic_tx_endpoint<Spec, Handle> &tx_out, ::std::size_t offset,
						Args &&...args) FAST_IO_HERBCEPTIONS_THROWS;

template <bool Line, ::std::integral DefaultChar, ::fast_io::tx::tx_spec Spec, typename Handle, typename... Args>
inline ::fast_io::intfpos_t
pprint_tx_endpoint_impl(basic_tx_endpoint<Spec, Handle> &tx_dev, ::fast_io::intfpos_t offset,
						::fast_io::seekdir sdir, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS;

template <bool Line, ::std::integral Char, typename... Args>
inline consteval bool semantic_direct_region_emit_capable() noexcept
{
	return (::fast_io::operations::decay::print_semantic_zero_cpo_bounded_ok<
				Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>>() &&
			...) &&
		   !(false || ... ||
			 ::fast_io::details::decay::print_fixed_external_semantic_unhandled_overstore<
				 Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>>::value);
}

template <bool Line, ::std::integral Char, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t semantic_bounded_elem_upper_bound(
	::std::size_t max_elems, Args const &...args) noexcept
{
	constexpr ::std::size_t static_bound{
		::fast_io::operations::decay::print_semantic_static_bounded_total_size<
			Line, Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>...>()};
	if constexpr (static_bound != SIZE_MAX)
	{
		return static_bound;
	}
	else
	{
		if (Line && max_elems == 0u) [[unlikely]]
		{
			return SIZE_MAX;
		}
		::std::size_t total_elems{Line ? 1u : 0u};
		(::fast_io::operations::decay::print_semantic_zero_cpo_add_bounded_arg<Char>(
			 total_elems, max_elems, args),
		 ...);
		return total_elems;
	}
}

template <::std::size_t SliceElems, ::std::integral Char, typename Out>
	requires region_output_device<Out>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t emit_rprint_static_rodata_slice(
	Out &out, ::std::size_t offset, ::std::size_t avail_bytes,
	Char const *slice_base) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t nbytes{SliceElems * sizeof(Char)};
	if (nbytes > avail_bytes) [[unlikely]]
	{
		if constexpr (contiguous_output_region<Out>)
		{
			raise_region_overflow();
		}
		else
		{
			if (avail_bytes != 0u)
			{
				auto const *const bf{reinterpret_cast<::std::byte const *>(slice_base)};
				r_write_all_bytes_impl(out, offset, bf, bf + avail_bytes);
			}
			raise_region_overflow();
		}
	}
	if constexpr (nbytes == 0u)
	{
		return offset;
	}
	else
	{
		if constexpr (contiguous_output_region<Out>)
		{
			auto *raw_base{region_output_data_define(out)};
			using val_t = ::std::remove_pointer_t<decltype(raw_base)>;
			if constexpr (::std::same_as<val_t, Char>)
			{
				if (sizeof(Char) == 1u || (offset % sizeof(Char)) == 0u) [[likely]]
				{
					Char *dst{raw_base + (offset / sizeof(Char))};
					region_copy_chars_checked<SliceElems>(slice_base, dst);
					return offset + nbytes;
				}
			}
			FAST_IO_IF_NOT_CONSTEVAL
			{
				auto *dst_b{reinterpret_cast<::std::byte *>(raw_base) + offset};
				region_copy_bytes_checked(reinterpret_cast<::std::byte const *>(slice_base), nbytes, dst_b);
				return offset + nbytes;
			}
		}
		auto const *const bf{reinterpret_cast<::std::byte const *>(slice_base)};
		r_write_all_bytes_impl(out, offset, bf, bf + nbytes);
		return offset + nbytes;
	}
}

template <bool Line, ::std::integral Char, typename Out, typename... Args>
	requires contiguous_output_region<Out>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 17 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr bool try_rprint_direct_contiguous_core(
		Out &out, ::std::size_t offset, ::std::size_t avail_bytes, ::std::size_t &written_bytes,
		Args &&...args) noexcept
{
	if constexpr (semantic_direct_region_emit_capable<Line, Char, Args...>())
	{
		auto *raw_base{region_output_data_define(out)};
		using val_t = ::std::remove_pointer_t<decltype(raw_base)>;
		::std::size_t const max_elems{avail_bytes / sizeof(Char)};
		constexpr bool plain_large_pack{
			sizeof...(Args) > 16u &&
			!(false || ... || ::fast_io::details::decay::print_semantic_input_argument_v<Char, Args &&>)};
		::std::size_t bound_elems{};
		if constexpr (plain_large_pack)
		{
			constexpr ::std::size_t static_bound{
				::fast_io::operations::decay::print_semantic_static_bounded_total_size<
					Line, Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>...>()};
			if constexpr (static_bound != SIZE_MAX)
			{
				bound_elems = static_bound;
			}
			else
			{
				::fast_io::details::pack_indexing::for_each_pack_tile8(
					[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &&...targs) constexpr noexcept {
						::fast_io::operations::decay::size_large_unchecked_tile_carriers<IsLast ? Line : false, Char>(
							bound_elems, max_elems,
							::fast_io::operations::decay::make_large_tile_carrier(
								::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(targs)))...);
					},
					args...);
			}
		}
		else
		{
			bound_elems = semantic_bounded_elem_upper_bound<Line, Char>(max_elems, args...);
		}
		if (bound_elems != SIZE_MAX && bound_elems <= max_elems) [[likely]]
		{
			if constexpr (::std::same_as<val_t, Char>)
			{
				if (sizeof(Char) == 1u || (offset % sizeof(Char)) == 0u) [[likely]]
				{
					Char *start_p{raw_base + (offset / sizeof(Char))};
#if FAST_IO_HAS_BUILTIN(__builtin_object_size)
					FAST_IO_IF_NOT_CONSTEVAL
					{
						::std::size_t const objsz{__builtin_object_size(start_p, 0)};
						if (objsz != ~::std::size_t{} && bound_elems > objsz / sizeof(Char))
						{
							return false;
						}
					}
#endif
					Char *end_p{start_p};
					if constexpr (plain_large_pack)
					{
						::fast_io::details::pack_indexing::for_each_pack_tile8(
							[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &&...targs) constexpr noexcept {
								end_p = ::fast_io::operations::decay::emit_large_unchecked_tile_carriers<
									IsLast ? Line : false, Char, true>(
									end_p,
									::fast_io::operations::decay::make_large_tile_carrier(
										::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(targs)))...);
							},
							args...);
					}
					else
					{
						end_p = ::fast_io::operations::decay::print_semantic_emit_unchecked_run<
							Line, Char, true, true>(start_p, ::fast_io::freestanding::forward<Args>(args)...);
					}
					written_bytes = static_cast<::std::size_t>(end_p - start_p) * sizeof(Char);
					return true;
				}
			}
			else if constexpr (::std::same_as<val_t, ::std::byte>)
			{
				FAST_IO_IF_NOT_CONSTEVAL
				{
					if (sizeof(Char) == 1u ||
						((reinterpret_cast<::std::uintptr_t>(raw_base) + offset) % alignof(Char)) == 0u) [[likely]]
					{
						auto *start_p{reinterpret_cast<Char *>(raw_base + offset)};
#if FAST_IO_HAS_BUILTIN(__builtin_object_size)
						::std::size_t const objsz{__builtin_object_size(start_p, 0)};
						if (objsz != ~::std::size_t{} && bound_elems > objsz / sizeof(Char))
						{
							return false;
						}
#endif
						Char *end_p{start_p};
						if constexpr (plain_large_pack)
						{
							::fast_io::details::pack_indexing::for_each_pack_tile8(
								[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &&...targs) noexcept {
									end_p = ::fast_io::operations::decay::emit_large_unchecked_tile_carriers<
										IsLast ? Line : false, Char, true>(
										end_p,
										::fast_io::operations::decay::make_large_tile_carrier(
											::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(targs)))...);
								},
								args...);
						}
						else
						{
							end_p = ::fast_io::operations::decay::print_semantic_emit_unchecked_run<
								Line, Char, true, true>(start_p, ::fast_io::freestanding::forward<Args>(args)...);
						}
						written_bytes = static_cast<::std::size_t>(end_p - start_p) * sizeof(Char);
						return true;
					}
				}
			}
		}
	}
	return false;
}

template <bool Line, ::std::integral Char, typename... Args>
inline consteval bool pprint_static_stack_fast_path_available() noexcept
{
	if constexpr (!(::fast_io::operations::decay::print_semantic_zero_cpo_bounded_ok<
						Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>>() &&
					...))
	{
		return false;
	}
	else
	{
		constexpr ::std::size_t max_stack_elems{512u / sizeof(Char) == 0u ? 1u : (512u / sizeof(Char))};
		constexpr ::std::size_t static_bound{
			::fast_io::operations::decay::print_semantic_static_bounded_total_size<
				Line, Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>...>()};
		return static_bound != SIZE_MAX && static_bound <= max_stack_elems;
	}
}

template <::std::integral Char, typename Arg>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 17 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr Char *emit_materialized_constant_leaf_inline(Char *cur, Arg &&arg) noexcept
{
	using raw_t = ::std::remove_cvref_t<Arg>;
	if constexpr (::fast_io::reserve_printable<Char, raw_t>)
	{
		return print_reserve_define(::fast_io::io_reserve_type<Char, raw_t>, cur, arg);
	}
	else
	{
		decltype(auto) farg{::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(arg))};
		using f_t = ::std::remove_cvref_t<decltype(farg)>;
		if constexpr (::fast_io::scatter_printable<Char, f_t>)
		{
			auto const sc{print_scatter_define(::fast_io::io_reserve_type<Char, f_t>, farg)};
			FAST_IO_IF_CONSTEVAL
			{
				for (::std::size_t i{}; i != sc.len; ++i)
				{
					cur[i] = sc.base[i];
				}
			}
			else
			{
				if (sc.len != 0u)
				{
					__builtin_memcpy(cur, sc.base, sc.len * sizeof(Char));
				}
			}
			return cur + sc.len;
		}
		else if constexpr (::fast_io::reserve_printable<Char, f_t>)
		{
			return print_reserve_define(::fast_io::io_reserve_type<Char, f_t>, cur, farg);
		}
		else
		{
			return ::fast_io::operations::decay::print_semantic_emit_unchecked<Char, true, false>(
				cur, ::fast_io::freestanding::forward<Arg>(arg));
		}
	}
}

template <::std::integral Char, typename Arg>
inline consteval bool has_exact_materialized_constant_leaf_size() noexcept
{
	using raw_t = ::std::remove_cvref_t<Arg>;
	if constexpr (::fast_io::precise_reserve_printable<Char, raw_t>)
	{
		return true;
	}
	else if constexpr (requires(Arg &a) { ::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(a)); })
	{
		using f_t = ::std::remove_cvref_t<decltype(::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(::std::declval<Arg &>())))>;
		return ::fast_io::scatter_printable<Char, f_t> || ::fast_io::precise_reserve_printable<Char, f_t>;
	}
	else
	{
		return false;
	}
}

template <::std::integral Char, typename Arg>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 17 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr ::std::size_t exact_materialized_constant_leaf_size(Arg &arg) noexcept
{
	using raw_t = ::std::remove_cvref_t<Arg>;
	if constexpr (::fast_io::precise_reserve_printable<Char, raw_t>)
	{
		return print_reserve_precise_size(::fast_io::io_reserve_type<Char, raw_t>, arg);
	}
	else
	{
		decltype(auto) farg{::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(arg))};
		using f_t = ::std::remove_cvref_t<decltype(farg)>;
		if constexpr (::fast_io::scatter_printable<Char, f_t>)
		{
			return print_scatter_define(::fast_io::io_reserve_type<Char, f_t>, farg).len;
		}
		else
		{
			return print_reserve_precise_size(::fast_io::io_reserve_type<Char, f_t>, farg);
		}
	}
}

template <bool Line, ::std::integral Char, typename Out, typename... MArgs>
	requires contiguous_output_region<Out>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 17 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr bool try_rprint_compiler_constant_materialized(
		Out &out, ::std::size_t offset, ::std::size_t avail_bytes, ::std::size_t &written_bytes,
		MArgs &&...margs) noexcept
{
	if constexpr (pprint_static_stack_fast_path_available<Line, Char, MArgs...>())
	{
		auto *raw_base{region_output_data_define(out)};
		using val_t = ::std::remove_pointer_t<decltype(raw_base)>;
		::std::size_t const max_elems{avail_bytes / sizeof(Char)};
		if constexpr (::std::same_as<val_t, Char> &&
					  (has_exact_materialized_constant_leaf_size<Char, MArgs>() && ...))
		{
			::std::size_t const actual_elems{
				(::std::size_t{0u} + ... + exact_materialized_constant_leaf_size<Char>(margs)) +
				(Line ? 1u : 0u)};
			if (actual_elems <= max_elems && (sizeof(Char) == 1u || (offset % sizeof(Char)) == 0u)) [[likely]]
			{
				Char *start_p{raw_base + (offset / sizeof(Char))};
#if FAST_IO_HAS_BUILTIN(__builtin_object_size)
				FAST_IO_IF_NOT_CONSTEVAL
				{
					::std::size_t const objsz{__builtin_object_size(start_p, 0)};
					if (objsz != ~::std::size_t{} && actual_elems > objsz / sizeof(Char))
					{
						return false;
					}
				}
#endif
				Char *end_p{start_p};
				((end_p = emit_materialized_constant_leaf_inline<Char>(
					  end_p, ::fast_io::freestanding::forward<MArgs>(margs))),
				 ...);
				if constexpr (Line)
				{
					*end_p++ = ::fast_io::char_literal_v<u8'\n', Char>;
				}
				written_bytes = static_cast<::std::size_t>(end_p - start_p) * sizeof(Char);
				return true;
			}
			return false;
		}
		constexpr ::std::size_t static_bound{
			::fast_io::operations::decay::print_semantic_static_bounded_total_size<
				Line, Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, MArgs>...>()};
		Char const_buf[static_bound == 0u ? 1u : static_bound];
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != (static_bound == 0u ? 1u : static_bound); ++i)
			{
				const_buf[i] = Char{};
			}
		}
		Char *end_p{const_buf};
		if constexpr (static_bound != 0u)
		{
			((end_p = emit_materialized_constant_leaf_inline<Char>(
				  end_p, ::fast_io::freestanding::forward<MArgs>(margs))),
			 ...);
			if constexpr (Line)
			{
				*end_p++ = ::fast_io::char_literal_v<u8'\n', Char>;
			}
		}
		::std::size_t const actual_elems{static_cast<::std::size_t>(end_p - const_buf)};
		if (actual_elems <= max_elems) [[likely]]
		{
			if constexpr (::std::same_as<val_t, Char>)
			{
				if (sizeof(Char) == 1u || (offset % sizeof(Char)) == 0u) [[likely]]
				{
					Char *start_p{raw_base + (offset / sizeof(Char))};
					FAST_IO_IF_CONSTEVAL
					{
						for (::std::size_t i{}; i != actual_elems; ++i)
						{
							start_p[i] = const_buf[i];
						}
					}
					else
					{
#if FAST_IO_HAS_BUILTIN(__builtin_object_size)
						::std::size_t const objsz{__builtin_object_size(start_p, 0)};
						if (objsz != ~::std::size_t{} && actual_elems > objsz / sizeof(Char))
						{
							return false;
						}
#endif
						if (actual_elems != 0u)
						{
							__builtin_memcpy(start_p, const_buf, actual_elems * sizeof(Char));
						}
					}
					written_bytes = actual_elems * sizeof(Char);
					return true;
				}
			}
			else if constexpr (::std::same_as<val_t, ::std::byte>)
			{
				FAST_IO_IF_NOT_CONSTEVAL
				{
					auto *start_b{raw_base + offset};
#if FAST_IO_HAS_BUILTIN(__builtin_object_size)
					::std::size_t const objsz{__builtin_object_size(start_b, 0)};
					if (objsz != ~::std::size_t{} && actual_elems * sizeof(Char) > objsz)
					{
						return false;
					}
#endif
					if (actual_elems != 0u)
					{
						__builtin_memcpy(start_b, const_buf, actual_elems * sizeof(Char));
					}
					written_bytes = actual_elems * sizeof(Char);
					return true;
				}
			}
		}
		return false;
	}
	return try_rprint_direct_contiguous_core<Line, Char>(
		out, offset, avail_bytes, written_bytes, ::fast_io::freestanding::forward<MArgs>(margs)...);
}

template <bool Line, ::std::integral Char, typename Out, typename... Args>
	requires contiguous_output_region<Out>
#if (defined(__GNUC__) && !defined(__clang__) &&              \
	 (__GNUC__ == 11 || __GNUC__ == 12 || __GNUC__ >= 14)) || \
	(defined(__clang__) && __clang_major__ >= 17)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr bool try_rprint_compiler_constant_static_run(
		Out &out, ::std::size_t offset, ::std::size_t avail_bytes, ::std::size_t &written_bytes,
		Args &&...args) noexcept
{
	constexpr ::std::size_t reserve_size{
		::fast_io::operations::decay::print_compiler_constant_pre_normalization_static_run_size<
			Line, Char, Args &&...>()};
	::fast_io::freestanding::array<Char, reserve_size == 0u ? 1u : reserve_size> buffer;
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != buffer.size(); ++i)
		{
			buffer[i] = Char{};
		}
	}
	Char *iter{buffer.data()};
	((iter = ::fast_io::operations::decay::print_compiler_constant_pre_normalization_static_emit_one<Char>(
		  iter, ::fast_io::freestanding::forward<Args>(args))),
	 ...);
	if constexpr (Line)
	{
		*iter++ = ::fast_io::char_literal_v<u8'\n', Char>;
	}
	::std::size_t const actual_elems{static_cast<::std::size_t>(iter - buffer.data())};
	::std::size_t const max_elems{avail_bytes / sizeof(Char)};
	if (actual_elems <= max_elems) [[likely]]
	{
		auto *raw_base{region_output_data_define(out)};
		using val_t = ::std::remove_pointer_t<decltype(raw_base)>;
		if constexpr (::std::same_as<val_t, Char>)
		{
			if (sizeof(Char) == 1u || (offset % sizeof(Char)) == 0u) [[likely]]
			{
				Char *start_p{raw_base + (offset / sizeof(Char))};
				FAST_IO_IF_CONSTEVAL
				{
					for (::std::size_t i{}; i != actual_elems; ++i)
					{
						start_p[i] = buffer[i];
					}
				}
				else
				{
#if FAST_IO_HAS_BUILTIN(__builtin_object_size)
					::std::size_t const objsz{__builtin_object_size(start_p, 0)};
					if (objsz != ~::std::size_t{} && actual_elems > objsz / sizeof(Char))
					{
						return false;
					}
#endif
					if (actual_elems != 0u)
					{
						__builtin_memcpy(start_p, buffer.data(), actual_elems * sizeof(Char));
					}
				}
				written_bytes = actual_elems * sizeof(Char);
				return true;
			}
		}
		else if constexpr (::std::same_as<val_t, ::std::byte>)
		{
			FAST_IO_IF_NOT_CONSTEVAL
			{
				auto *start_b{raw_base + offset};
#if FAST_IO_HAS_BUILTIN(__builtin_object_size)
				::std::size_t const objsz{__builtin_object_size(start_b, 0)};
				if (objsz != ~::std::size_t{} && actual_elems * sizeof(Char) > objsz)
				{
					return false;
				}
#endif
				if (actual_elems != 0u)
				{
					__builtin_memcpy(start_b, buffer.data(), actual_elems * sizeof(Char));
				}
				written_bytes = actual_elems * sizeof(Char);
				return true;
			}
		}
	}
	return false;
}

template <bool Line, ::std::integral Char, typename Out, typename... Args>
	requires contiguous_output_region<Out>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 17 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr bool try_rprint_direct_contiguous(
		Out &out, ::std::size_t offset, ::std::size_t avail_bytes, ::std::size_t &written_bytes,
		Args &&...args) noexcept
{
	if constexpr (sizeof...(Args) <= 32u)
	{
		if constexpr (::fast_io::operations::decay::print_compiler_constant_direct_pack_available<Char, Args &&...>())
		{
			if (::fast_io::operations::decay::print_compiler_constant_pre_normalization_gate<Char>(args...))
			{
				constexpr ::std::size_t static_run_size{
					::fast_io::operations::decay::print_compiler_constant_pre_normalization_static_run_size<
						Line, Char, Args &&...>()};
				if constexpr (static_run_size != SIZE_MAX &&
							  static_run_size <= ::fast_io::details::compiler_constant_materialization_max_bytes / sizeof(Char))
				{
					return try_rprint_compiler_constant_static_run<Line, Char>(
						out, offset, avail_bytes, written_bytes, ::fast_io::freestanding::forward<Args>(args)...);
				}
				return try_rprint_compiler_constant_materialized<Line, Char>(
					out, offset, avail_bytes, written_bytes,
					::fast_io::operations::decay::print_compiler_constant_pre_normalization_materialize_one<Char>(
						::fast_io::freestanding::forward<Args>(args))...);
			}
		}
	}
	return try_rprint_direct_contiguous_core<Line, Char>(
		out, offset, avail_bytes, written_bytes, ::fast_io::freestanding::forward<Args>(args)...);
}

template <bool Line, ::std::integral Char, typename EmitBytesFn, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t emit_pprint_static_stack_fast_path_core(
	::fast_io::intfpos_t offset, ::fast_io::seekdir sdir, EmitBytesFn &&emit_bytes,
	Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t static_bound{
		::fast_io::operations::decay::print_semantic_static_bounded_total_size<
			Line, Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>...>()};
	Char stack_buf[static_bound == 0u ? 1u : static_bound];
	Char *end_p{
		static_bound == 0u
			? stack_buf
			: ::fast_io::operations::decay::print_semantic_emit_unchecked_run<Line, Char, true, false>(
				  stack_buf, ::fast_io::freestanding::forward<Args>(args)...)};
	::std::size_t const nbytes{static_cast<::std::size_t>(end_p - stack_buf) * sizeof(Char)};
	::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
	auto const *const bf{reinterpret_cast<::std::byte const *>(stack_buf)};
	emit_bytes(bf, bf + nbytes);
	return nxt;
}

template <bool Line, ::std::integral Char, typename EmitBytesFn, typename... Args>
#if (defined(__GNUC__) && !defined(__clang__) &&              \
	 (__GNUC__ == 11 || __GNUC__ == 12 || __GNUC__ >= 14)) || \
	(defined(__clang__) && __clang_major__ >= 17)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline ::fast_io::intfpos_t emit_pprint_compiler_constant_static_run(
		::fast_io::intfpos_t offset, ::fast_io::seekdir sdir, EmitBytesFn &&emit_bytes,
		Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t reserve_size{
		::fast_io::operations::decay::print_compiler_constant_pre_normalization_static_run_size<
			Line, Char, Args &&...>()};
	::fast_io::freestanding::array<Char, reserve_size == 0u ? 1u : reserve_size> buffer;
	Char *iter{buffer.data()};
	((iter = ::fast_io::operations::decay::print_compiler_constant_pre_normalization_static_emit_one<Char>(
		  iter, ::fast_io::freestanding::forward<Args>(args))),
	 ...);
	if constexpr (Line)
	{
		*iter++ = ::fast_io::char_literal_v<u8'\n', Char>;
	}
	::std::size_t const nbytes{static_cast<::std::size_t>(iter - buffer.data()) * sizeof(Char)};
	::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
	auto const *const bf{reinterpret_cast<::std::byte const *>(buffer.data())};
	emit_bytes(bf, bf + nbytes);
	return nxt;
}

template <bool Line, ::std::integral Char, typename EmitBytesFn, typename... MArgs>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 17 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline ::fast_io::intfpos_t emit_pprint_materialized_stack_fast_path_core(
		::fast_io::intfpos_t offset, ::fast_io::seekdir sdir, EmitBytesFn &&emit_bytes,
		MArgs &&...margs) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t static_bound{
		::fast_io::operations::decay::print_semantic_static_bounded_total_size<
			Line, Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, MArgs>...>()};
	Char stack_buf[static_bound == 0u ? 1u : static_bound];
	Char *end_p{stack_buf};
	if constexpr (static_bound != 0u)
	{
		((end_p = emit_materialized_constant_leaf_inline<Char>(
			  end_p, ::fast_io::freestanding::forward<MArgs>(margs))),
		 ...);
		if constexpr (Line)
		{
			*end_p++ = ::fast_io::char_literal_v<u8'\n', Char>;
		}
	}
	::std::size_t const nbytes{static_cast<::std::size_t>(end_p - stack_buf) * sizeof(Char)};
	::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
	auto const *const bf{reinterpret_cast<::std::byte const *>(stack_buf)};
	emit_bytes(bf, bf + nbytes);
	return nxt;
}

template <bool Line, ::std::integral Char, typename EmitBytesFn, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t emit_pprint_static_stack_fast_path(
	::fast_io::intfpos_t offset, ::fast_io::seekdir sdir, EmitBytesFn &&emit_bytes,
	Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (sizeof...(Args) <= 32u)
	{
		if constexpr (::fast_io::operations::decay::print_compiler_constant_direct_pack_available<Char, Args &&...>())
		{
			if (::fast_io::operations::decay::print_compiler_constant_pre_normalization_gate<Char>(args...))
			{
				constexpr ::std::size_t static_run_size{
					::fast_io::operations::decay::print_compiler_constant_pre_normalization_static_run_size<
						Line, Char, Args &&...>()};
				if constexpr (static_run_size != SIZE_MAX &&
							  static_run_size <= ::fast_io::details::compiler_constant_materialization_max_bytes / sizeof(Char))
				{
					return emit_pprint_compiler_constant_static_run<Line, Char>(
						offset, sdir, ::fast_io::freestanding::forward<EmitBytesFn>(emit_bytes),
						::fast_io::freestanding::forward<Args>(args)...);
				}
				if constexpr (pprint_static_stack_fast_path_available<
								  Line, Char,
								  decltype(::fast_io::operations::decay::print_compiler_constant_pre_normalization_materialize_one<Char>(
									  ::std::declval<Args &&>()))...>())
				{
					return emit_pprint_materialized_stack_fast_path_core<Line, Char>(
						offset, sdir, ::fast_io::freestanding::forward<EmitBytesFn>(emit_bytes),
						::fast_io::operations::decay::print_compiler_constant_pre_normalization_materialize_one<Char>(
							::fast_io::freestanding::forward<Args>(args))...);
				}
			}
		}
	}
	return emit_pprint_static_stack_fast_path_core<Line, Char>(
		offset, sdir, ::fast_io::freestanding::forward<EmitBytesFn>(emit_bytes),
		::fast_io::freestanding::forward<Args>(args)...);
}

template <bool Line, ::std::integral Char, typename EmitBytesFn, typename... Args>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 21 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline bool try_pprint_stack_fast_path(
		::fast_io::intfpos_t offset, ::fast_io::seekdir sdir, ::fast_io::intfpos_t &out_next_offset,
		EmitBytesFn &&emit_bytes, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (pprint_static_stack_fast_path_available<Line, Char, Args...>())
	{
		out_next_offset = emit_pprint_static_stack_fast_path<Line, Char>(
			offset, sdir, ::fast_io::freestanding::forward<EmitBytesFn>(emit_bytes),
			::fast_io::freestanding::forward<Args>(args)...);
		return true;
	}
	else if constexpr (sizeof...(Args) <= 32u)
	{
		if constexpr ((::fast_io::operations::decay::print_semantic_zero_cpo_bounded_ok<
						   Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>>() &&
					   ...))
		{
			if constexpr (::fast_io::operations::decay::print_compiler_constant_direct_pack_available<Char, Args &&...>())
			{
				if (::fast_io::operations::decay::print_compiler_constant_pre_normalization_gate<Char>(args...))
				{
					constexpr ::std::size_t static_run_size{
						::fast_io::operations::decay::print_compiler_constant_pre_normalization_static_run_size<
							Line, Char, Args &&...>()};
					if constexpr (static_run_size != SIZE_MAX &&
								  static_run_size <= ::fast_io::details::compiler_constant_materialization_max_bytes / sizeof(Char))
					{
						out_next_offset = emit_pprint_compiler_constant_static_run<Line, Char>(
							offset, sdir, ::fast_io::freestanding::forward<EmitBytesFn>(emit_bytes),
							::fast_io::freestanding::forward<Args>(args)...);
						return true;
					}
					if constexpr (pprint_static_stack_fast_path_available<
									  Line, Char,
									  decltype(::fast_io::operations::decay::print_compiler_constant_pre_normalization_materialize_one<Char>(
										  ::std::declval<Args &&>()))...>())
					{
						out_next_offset = emit_pprint_materialized_stack_fast_path_core<Line, Char>(
							offset, sdir, ::fast_io::freestanding::forward<EmitBytesFn>(emit_bytes),
							::fast_io::operations::decay::print_compiler_constant_pre_normalization_materialize_one<Char>(
								::fast_io::freestanding::forward<Args>(args))...);
						return true;
					}
				}
			}
			constexpr ::std::size_t max_stack_elems{512u / sizeof(Char) == 0u ? 1u : (512u / sizeof(Char))};
			::std::size_t const bound_elems{semantic_bounded_elem_upper_bound<Line, Char>(max_stack_elems, args...)};
			if (bound_elems != SIZE_MAX && bound_elems <= max_stack_elems) [[likely]]
			{
				Char stack_buf[max_stack_elems];
				Char *end_p{::fast_io::operations::decay::print_semantic_emit_unchecked_run<Line, Char, true, false>(
					stack_buf, ::fast_io::freestanding::forward<Args>(args)...)};
				::std::size_t const nbytes{static_cast<::std::size_t>(end_p - stack_buf) * sizeof(Char)};
				::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
				auto const *const bf{reinterpret_cast<::std::byte const *>(stack_buf)};
				emit_bytes(bf, bf + nbytes);
				out_next_offset = nxt;
				return true;
			}
		}
	}
	return false;
}

template <bool Line, ::std::integral Char, typename EmitBytesFn, typename... Args>
inline ::fast_io::intfpos_t emit_pprint_large_tiled_bounded(
	::fast_io::intfpos_t offset, ::fast_io::seekdir sdir, EmitBytesFn &&emit_bytes,
	Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t max_stack_elems{4096u / sizeof(Char) == 0u ? 1u : (4096u / sizeof(Char))};
	constexpr ::std::size_t static_bound{
		::fast_io::operations::decay::print_semantic_static_bounded_total_size<
			Line, Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>...>()};
	if constexpr (static_bound != SIZE_MAX && static_bound <= max_stack_elems)
	{
		Char stack_buf[static_bound == 0u ? 1u : static_bound];
		Char *end_p{stack_buf};
		if constexpr (static_bound != 0u)
		{
			::fast_io::details::pack_indexing::for_each_pack_tile8(
				[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &&...targs) noexcept {
					end_p = ::fast_io::operations::decay::emit_large_unchecked_tile_carriers<
						IsLast ? Line : false, Char, false>(
						end_p,
						::fast_io::operations::decay::make_large_tile_carrier(
							::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(targs)))...);
				},
				args...);
		}
		::std::size_t const nbytes{static_cast<::std::size_t>(end_p - stack_buf) * sizeof(Char)};
		::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
		auto const *const bf{reinterpret_cast<::std::byte const *>(stack_buf)};
		emit_bytes(bf, bf + nbytes);
		return nxt;
	}
	else
	{
		constexpr ::std::size_t max_possible_elems{static_cast<::std::size_t>(PTRDIFF_MAX) / sizeof(Char)};
		::std::size_t bound_elems{};
		::fast_io::details::pack_indexing::for_each_pack_tile8(
			[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &&...targs) noexcept {
				::fast_io::operations::decay::size_large_unchecked_tile_carriers<IsLast ? Line : false, Char>(
					bound_elems, max_possible_elems,
					::fast_io::operations::decay::make_large_tile_carrier(
						::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(targs)))...);
			},
			args...);
		if (bound_elems == SIZE_MAX) [[unlikely]]
		{
			raise_region_overflow();
		}
		if (bound_elems <= max_stack_elems) [[likely]]
		{
			Char stack_buf[max_stack_elems];
			Char *end_p{stack_buf};
			if (bound_elems != 0u)
			{
				::fast_io::details::pack_indexing::for_each_pack_tile8(
					[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &&...targs) noexcept {
						end_p = ::fast_io::operations::decay::emit_large_unchecked_tile_carriers<
							IsLast ? Line : false, Char, false>(
							end_p,
							::fast_io::operations::decay::make_large_tile_carrier(
								::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(targs)))...);
					},
					args...);
			}
			::std::size_t const nbytes{static_cast<::std::size_t>(end_p - stack_buf) * sizeof(Char)};
			::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
			auto const *const bf{reinterpret_cast<::std::byte const *>(stack_buf)};
			emit_bytes(bf, bf + nbytes);
			return nxt;
		}
		::fast_io::details::local_operator_new_array_ptr<Char> dyn_buf{bound_elems};
		Char *end_p{dyn_buf.ptr};
		::fast_io::details::pack_indexing::for_each_pack_tile8(
			[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &&...targs) noexcept {
				end_p = ::fast_io::operations::decay::emit_large_unchecked_tile_carriers<
					IsLast ? Line : false, Char, false>(
					end_p,
					::fast_io::operations::decay::make_large_tile_carrier(
						::fast_io::io_print_forward<Char>(::fast_io::io_print_alias(targs)))...);
			},
			args...);
		::std::size_t const nbytes{static_cast<::std::size_t>(end_p - dyn_buf.ptr) * sizeof(Char)};
		::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
		auto const *const bf{reinterpret_cast<::std::byte const *>(dyn_buf.ptr)};
		emit_bytes(bf, bf + nbytes);
		return nxt;
	}
}

template <bool Line, ::std::integral Char, typename... Args>
inline consteval bool pprint_large_tiled_bounded_available() noexcept
{
	return sizeof...(Args) > 16u &&
		   !(false || ... || ::fast_io::details::decay::print_semantic_input_argument_v<Char, Args &&>) &&
		   (::fast_io::operations::decay::print_semantic_zero_cpo_bounded_ok<
				Char, ::fast_io::details::decay::print_semantic_forwarded_arg_t<Char, Args>>() &&
			...);
}

template <bool Line, ::std::integral DefaultChar, typename Dev, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t pprint_sink_inline_impl(
	Dev &dev, ::fast_io::intfpos_t offset, ::fast_io::seekdir sdir,
	Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	positioned_output_sink<DefaultChar, Dev> sink{dev, offset, sdir};
	::fast_io::details::print_snapshot_fields<Line>(sink, ::fast_io::freestanding::forward<Args>(args)...);
	sink.herb_err.deliver();
	sink.flush();
	return sink.cur_offset;
}

template <bool Line, ::std::integral DefaultChar, typename Dev, typename... Args>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline ::fast_io::intfpos_t pprint_sink_cold_impl(
	Dev &dev, ::fast_io::intfpos_t offset, ::fast_io::seekdir sdir,
	Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return pprint_sink_inline_impl<Line, DefaultChar>(
		dev, offset, sdir, ::fast_io::freestanding::forward<Args>(args)...);
}

template <bool Line, ::std::integral Char, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t rprint_bounded_contiguous_inline_impl(
	Char *start_p, ::std::size_t offset, ::std::size_t avail_elems, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	bounded_region_output_sink<Char> sink{start_p, start_p + avail_elems};
	::fast_io::details::print_snapshot_fields<Line>(sink, ::fast_io::freestanding::forward<Args>(args)...);
	if (sink.overflowed) [[unlikely]]
	{
		raise_region_overflow();
	}
	return offset + sink.bytes_written();
}

template <bool Line, ::std::integral Char, typename... Args>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr ::std::size_t rprint_bounded_contiguous_cold_impl(
	Char *start_p, ::std::size_t offset, ::std::size_t avail_elems, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return rprint_bounded_contiguous_inline_impl<Line, Char>(
		start_p, offset, avail_elems, ::fast_io::freestanding::forward<Args>(args)...);
}

template <bool Line, ::std::integral Char, typename... Args>
inline consteval bool rprint_has_direct_contiguous_fast_path() noexcept
{
	if constexpr (semantic_direct_region_emit_capable<Line, Char, Args...>())
	{
		return true;
	}
	else if constexpr (sizeof...(Args) <= 32u)
	{
		return ::fast_io::operations::decay::print_compiler_constant_direct_pack_available<Char, Args &&...>();
	}
	else
	{
		return false;
	}
}

template <bool Line, typename pub_char, typename Out, typename Root, typename... Args>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr ::std::size_t rprint_otranscoder_general_impl(
	Out &out, Root &root, ::std::size_t offset, ::std::size_t rsize, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	bounded_device_region_output_sink<pub_char, Root> bounded_root{root, offset, rsize};
	auto push_root_bytes = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
		bounded_root.write_bounded_bytes(f, static_cast<::std::size_t>(l - f));
	};
	region_otranscoder_run_with_stages(
		out, push_root_bytes, [&](auto &top_sink) FAST_IO_HERBCEPTIONS_THROWS {
			if constexpr (pprint_static_stack_fast_path_available<Line, pub_char, Args &&...>())
			{
				(void)emit_pprint_static_stack_fast_path<Line, pub_char>(
					0, ::fast_io::seekdir::beg, top_sink, ::fast_io::freestanding::forward<Args>(args)...);
			}
			else
			{
				transcoder_raw_collector_sink<pub_char, ::std::remove_reference_t<decltype(top_sink)>> collector{
					top_sink};
				::fast_io::details::print_snapshot_fields<Line>(collector, ::fast_io::freestanding::forward<Args>(args)...);
				collector.herb_err.deliver();
				collector.flush();
			}
		});
	if (bounded_root.overflowed) [[unlikely]]
	{
		raise_region_overflow();
	}
	return bounded_root.cur_offset;
}

template <bool Line, typename Dev, typename... Args>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline ::fast_io::intfpos_t pprint_otranscoder_cold_impl(
	Dev &dev, ::fast_io::intfpos_t offset, ::fast_io::seekdir sdir, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	using pub_char = typename ::std::remove_cvref_t<Dev>::output_char_type;
	auto &root{region_otranscoder_root(dev)};
	::fast_io::intfpos_t cur_off{offset};
	pin_positioned_offset_for_multistep<true>(root, cur_off, sdir);
	auto push_pos = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
		::std::size_t const n{static_cast<::std::size_t>(l - f)};
		if (n != 0u)
		{
			::fast_io::intfpos_t const nxt{positioned_offset_step_add(cur_off, sdir, n)};
			p_write_all_bytes_norm(root, f, l, cur_off, sdir);
			cur_off = nxt;
		}
	};
	region_otranscoder_run_with_stages(
		dev, push_pos, [&](auto &top_sink) FAST_IO_HERBCEPTIONS_THROWS {
			if constexpr (pprint_static_stack_fast_path_available<Line, pub_char, Args &&...>())
			{
				(void)emit_pprint_static_stack_fast_path<Line, pub_char>(
					0, ::fast_io::seekdir::beg, top_sink, ::fast_io::freestanding::forward<Args>(args)...);
			}
			else
			{
				transcoder_raw_collector_sink<pub_char, ::std::remove_reference_t<decltype(top_sink)>> collector{
					top_sink};
				::fast_io::details::print_snapshot_fields<Line>(collector, ::fast_io::freestanding::forward<Args>(args)...);
				collector.herb_err.deliver();
				collector.flush();
			}
		});
	return cur_off;
}

template <bool Line, ::std::integral DefaultChar, typename Out, typename... Args>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 21 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr ::std::size_t rprint_region_impl(Out &out, ::std::size_t offset,
													  Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (is_tx_endpoint_v<Out>)
	{
		return rprint_tx_endpoint_impl<Line, DefaultChar>(
			out, offset, ::fast_io::freestanding::forward<Args>(args)...);
	}
	else
	{
		::std::size_t const rsize{region_size_define(out)};
		if (offset > rsize) [[unlikely]]
		{
			raise_region_overflow();
		}
		if constexpr (any_otranscoder_wrapper<Out>)
		{
			using pub_char = typename ::std::remove_cvref_t<Out>::output_char_type;
			auto &root{region_otranscoder_root(out)};
			using root_t = ::std::remove_reference_t<decltype(root)>;
			auto &child{transcoder_child_handle(out)};
			using eng_t = ::std::remove_cvref_t<decltype(otranscoder_engine_member(out))>;
			if constexpr (!any_otranscoder_wrapper<decltype(child)> && contiguous_output_region<root_t> &&
						  alignof(typename eng_t::to_value_type) == 1u &&
						  (sizeof(pub_char) % sizeof(typename eng_t::from_value_type)) == 0u)
			{
				FAST_IO_IF_NOT_CONSTEVAL
				{
					auto *raw_base{reinterpret_cast<::std::byte *>(region_output_data_define(root))};
					direct_contiguous_region_transcode_sink<eng_t> direct_sink{
						otranscoder_engine_member(out), raw_base, offset, rsize};
					if constexpr (pprint_static_stack_fast_path_available<Line, pub_char, Args &&...>())
					{
						(void)emit_pprint_static_stack_fast_path<Line, pub_char>(
							0, ::fast_io::seekdir::beg, direct_sink, ::fast_io::freestanding::forward<Args>(args)...);
					}
					else
					{
						transcoder_raw_collector_sink<pub_char, direct_contiguous_region_transcode_sink<eng_t>> collector{
							direct_sink};
						::fast_io::details::print_snapshot_fields<Line>(collector, ::fast_io::freestanding::forward<Args>(args)...);
						collector.herb_err.deliver();
						collector.flush();
					}
					return direct_sink.finish();
				}
				else
				{
					return rprint_otranscoder_general_impl<Line, pub_char>(
						out, root, offset, rsize, ::fast_io::freestanding::forward<Args>(args)...);
				}
			}
			else
			{
				return rprint_otranscoder_general_impl<Line, pub_char>(
					out, root, offset, rsize, ::fast_io::freestanding::forward<Args>(args)...);
			}
		}
		else
		{
			using char_type = DefaultChar;
			if constexpr (::fast_io::operations::decay::print_static_provider_slice_available<Line, char_type, Args &&...>() &&
						  (contiguous_output_region<Out> || region_byte_output_device<Out>))
			{
				constexpr auto slice{
					::fast_io::operations::decay::print_static_provider_slice<Line, char_type, Args &&...>()};
				return emit_rprint_static_rodata_slice<slice.len, char_type>(out, offset, rsize - offset, slice.base);
			}
			if constexpr (contiguous_output_region<Out>)
			{
				::std::size_t const avail_bytes{rsize - offset};
				constexpr bool has_direct_fast_path{
					rprint_has_direct_contiguous_fast_path<Line, char_type, Args...>()};
				if constexpr (has_direct_fast_path)
				{
					::std::size_t direct_written{};
					if (try_rprint_direct_contiguous<Line, char_type>(
							out, offset, avail_bytes, direct_written, ::fast_io::freestanding::forward<Args>(args)...)) [[likely]]
					{
						return offset + direct_written;
					}
				}
				auto *raw_base{region_output_data_define(out)};
				using val_t = ::std::remove_pointer_t<decltype(raw_base)>;
				if constexpr (::std::same_as<val_t, char_type> && sizeof(char_type) == 1u)
				{
					if constexpr (has_direct_fast_path)
					{
						return rprint_bounded_contiguous_cold_impl<Line, char_type>(
							raw_base + offset, offset, avail_bytes, ::fast_io::freestanding::forward<Args>(args)...);
					}
					else
					{
						return rprint_bounded_contiguous_inline_impl<Line, char_type>(
							raw_base + offset, offset, avail_bytes, ::fast_io::freestanding::forward<Args>(args)...);
					}
				}
				else
				{
					if constexpr (::std::same_as<val_t, char_type>)
					{
						if ((offset % sizeof(char_type)) == 0u)
						{
							if constexpr (has_direct_fast_path)
							{
								return rprint_bounded_contiguous_cold_impl<Line, char_type>(
									raw_base + (offset / sizeof(char_type)), offset, avail_bytes / sizeof(char_type),
									::fast_io::freestanding::forward<Args>(args)...);
							}
							else
							{
								return rprint_bounded_contiguous_inline_impl<Line, char_type>(
									raw_base + (offset / sizeof(char_type)), offset, avail_bytes / sizeof(char_type),
									::fast_io::freestanding::forward<Args>(args)...);
							}
						}
					}
					else if constexpr (::std::same_as<val_t, ::std::byte>)
					{
						FAST_IO_IF_NOT_CONSTEVAL
						{
							if (sizeof(char_type) == 1u ||
								((reinterpret_cast<::std::uintptr_t>(raw_base) + offset) % alignof(char_type)) == 0u)
							{
								if constexpr (has_direct_fast_path)
								{
									return rprint_bounded_contiguous_cold_impl<Line, char_type>(
										reinterpret_cast<char_type *>(raw_base + offset), offset, avail_bytes / sizeof(char_type),
										::fast_io::freestanding::forward<Args>(args)...);
								}
								else
								{
									return rprint_bounded_contiguous_inline_impl<Line, char_type>(
										reinterpret_cast<char_type *>(raw_base + offset), offset, avail_bytes / sizeof(char_type),
										::fast_io::freestanding::forward<Args>(args)...);
								}
							}
						}
					}
					bounded_device_region_output_sink<char_type, Out> sink{out, offset, rsize};
					::fast_io::details::print_snapshot_fields<Line>(sink, ::fast_io::freestanding::forward<Args>(args)...);
					sink.herb_err.deliver();
					sink.flush();
					if (sink.overflowed) [[unlikely]]
					{
						raise_region_overflow();
					}
					return sink.cur_offset;
				}
			}
			else
			{
				bounded_device_region_output_sink<char_type, Out> sink{out, offset, rsize};
				::fast_io::details::print_snapshot_fields<Line>(sink, ::fast_io::freestanding::forward<Args>(args)...);
				sink.herb_err.deliver();
				sink.flush();
				if (sink.overflowed) [[unlikely]]
				{
					raise_region_overflow();
				}
				return sink.cur_offset;
			}
		}
	}
}

template <bool Line, ::std::integral DefaultChar, typename Dev, typename... Args>
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 21 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline ::fast_io::intfpos_t pprint_impl(Dev &dev, ::fast_io::intfpos_t offset,
											::fast_io::seekdir sdir,
											Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (is_tx_endpoint_v<Dev>)
	{
		return pprint_tx_endpoint_impl<Line, DefaultChar>(
			dev, offset, sdir, ::fast_io::freestanding::forward<Args>(args)...);
	}
	else
	{
		validate_positioned_request_coord(offset, sdir);
		if constexpr (any_otranscoder_wrapper<Dev>)
		{
			return pprint_otranscoder_cold_impl<Line>(
				dev, offset, sdir, ::fast_io::freestanding::forward<Args>(args)...);
		}
		else
		{
			if constexpr (positioned_byte_output_device<Dev>)
			{
				if constexpr (::fast_io::operations::decay::print_static_provider_slice_available<
								  Line, DefaultChar, Args &&...>())
				{
					constexpr auto slice{
						::fast_io::operations::decay::print_static_provider_slice<Line, DefaultChar, Args &&...>()};
					constexpr ::std::size_t nbytes{slice.len * sizeof(DefaultChar)};
					::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
					if constexpr (nbytes != 0u)
					{
						auto const *const bf{reinterpret_cast<::std::byte const *>(slice.base)};
						p_write_all_bytes_norm(dev, bf, bf + nbytes, offset, sdir);
					}
					return nxt;
				}
				else if constexpr (pprint_large_tiled_bounded_available<Line, DefaultChar, Args...>())
				{
					return emit_pprint_large_tiled_bounded<Line, DefaultChar>(
						offset, sdir,
						[&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
							if (f != l)
							{
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
								p_write_all_bytes_norm(dev, f, l, offset, sdir);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
							}
						},
						::fast_io::freestanding::forward<Args>(args)...);
				}
				else if constexpr (pprint_static_stack_fast_path_available<Line, DefaultChar, Args &&...>())
				{
					return emit_pprint_static_stack_fast_path<Line, DefaultChar>(
						offset, sdir,
						[&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
							if (f != l)
							{
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
								p_write_all_bytes_norm(dev, f, l, offset, sdir);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
							}
						},
						::fast_io::freestanding::forward<Args>(args)...);
				}
				else if constexpr (sizeof...(Args) <= 32u)
				{
					::fast_io::intfpos_t next_off{};
					if (try_pprint_stack_fast_path<Line, DefaultChar>(
							offset, sdir, next_off,
							[&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
								if (f != l)
								{
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
									p_write_all_bytes_norm(dev, f, l, offset, sdir);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
								}
							},
							::fast_io::freestanding::forward<Args>(args)...)) [[likely]]
					{
						return next_off;
					}
					return pprint_sink_cold_impl<Line, DefaultChar>(dev, offset, sdir, ::fast_io::freestanding::forward<Args>(args)...);
				}
			}
			return pprint_sink_inline_impl<Line, DefaultChar>(dev, offset, sdir, ::fast_io::freestanding::forward<Args>(args)...);
		}
	}
}

} // namespace details

// =========================================================================
// 6. Explicit Region & Positioned Transcoder Adapters
// =========================================================================

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct basic_region_otranscoder
{
	using handle_storage_type = HandleStorage;
	using decorated_stream_type = ::std::remove_reference_t<decltype(::std::declval<HandleStorage &>().get())>;
	using transcode_engine_type = Engine;
	using output_char_type = PublicChar;
	using char_type = PublicChar;

	HandleStorage handle_storage;
	Engine transcode_engine;

	friend inline constexpr ::std::size_t region_size_define(basic_region_otranscoder const &w) noexcept
	{
		return ::fast_io::region_byte_size(details::unwrap_nonstream_endpoint(w.handle_storage.get()));
	}

	friend inline ::std::byte const *
	region_write_some_bytes_define(basic_region_otranscoder &w, ::fast_io::intfpos_t raw_off,
								   ::fast_io::seekdir sdir, ::std::byte const *first,
								   ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto &root{details::region_otranscoder_root(w)};
		::std::size_t const rsize{::fast_io::region_byte_size(root)};
		::std::size_t const offset{details::resolve_region_raw_offset(rsize, raw_off, sdir)};
		using root_t = ::std::remove_reference_t<decltype(root)>;
		if constexpr (!details::any_otranscoder_wrapper<decorated_stream_type> &&
					  contiguous_output_region<root_t> &&
					  alignof(typename Engine::to_value_type) == 1u &&
					  ((static_cast<::std::size_t>(1u) % sizeof(typename Engine::from_value_type)) == 0u ||
					   sizeof(PublicChar) % sizeof(typename Engine::from_value_type) == 0u))
		{
			if ((static_cast<::std::size_t>(last - first) % sizeof(typename Engine::from_value_type)) == 0u) [[likely]]
			{
				auto *raw_base{reinterpret_cast<::std::byte *>(region_output_data_define(root))};
				details::direct_contiguous_region_transcode_sink<Engine> direct_sink{
					w.transcode_engine, raw_base, offset, rsize};
				direct_sink(first, last);
				(void)direct_sink.finish();
				return last;
			}
		}
		details::bounded_device_region_output_sink<char, root_t> bounded_root{
			root, offset, rsize};
		auto emit = [&](::std::byte const *ef, ::std::byte const *el) FAST_IO_HERBCEPTIONS_THROWS {
			bounded_root.write_bounded_bytes(ef, static_cast<::std::size_t>(el - ef));
		};
		details::region_otranscoder_run_with_stages(
			w, emit, [&](auto &top_sink) FAST_IO_HERBCEPTIONS_THROWS { top_sink(first, last); });
		if (bounded_root.overflowed) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		return last;
	}
};

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct basic_region_itranscoder
{
	using handle_storage_type = HandleStorage;
	using decorated_stream_type = ::std::remove_reference_t<decltype(::std::declval<HandleStorage &>().get())>;
	using transcode_engine_type = Engine;
	using input_char_type = PublicChar;
	using char_type = PublicChar;

	HandleStorage handle_storage;
	Engine transcode_engine;

	friend inline constexpr ::std::size_t region_size_define(basic_region_itranscoder const &r) noexcept
	{
		return ::fast_io::region_byte_size(details::unwrap_nonstream_endpoint(r.handle_storage.get()));
	}
};

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct basic_positioned_otranscoder
{
	using handle_storage_type = HandleStorage;
	using decorated_stream_type = ::std::remove_reference_t<decltype(::std::declval<HandleStorage &>().get())>;
	using transcode_engine_type = Engine;
	using output_char_type = PublicChar;
	using char_type = PublicChar;

	HandleStorage handle_storage;
	Engine transcode_engine;

	friend inline constexpr basic_positioned_otranscoder &
	positioned_output_ref_define(basic_positioned_otranscoder &w) noexcept
	{
		return w;
	}

	friend inline ::std::byte const *
	pwrite_some_bytes_overflow_define(basic_positioned_otranscoder &w, ::std::byte const *first,
									  ::std::byte const *last, ::fast_io::intfpos_t off,
									  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto &root{details::region_otranscoder_root(w)};
		details::pin_positioned_offset_for_multistep<true>(root, off, sdir);
		::fast_io::intfpos_t cur_off{off};
		auto emit = [&](::std::byte const *ef, ::std::byte const *el) FAST_IO_HERBCEPTIONS_THROWS {
			::std::size_t const n{static_cast<::std::size_t>(el - ef)};
			if (n != 0u)
			{
				::fast_io::intfpos_t const nxt{details::positioned_offset_step_add(cur_off, sdir, n)};
				details::p_write_all_bytes_norm(root, ef, el, cur_off, sdir);
				cur_off = nxt;
			}
		};
		details::region_otranscoder_run_with_stages(
			w, emit, [&](auto &top_sink) FAST_IO_HERBCEPTIONS_THROWS { top_sink(first, last); });
		return last;
	}
};

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct basic_positioned_itranscoder
{
	using handle_storage_type = HandleStorage;
	using decorated_stream_type = ::std::remove_reference_t<decltype(::std::declval<HandleStorage &>().get())>;
	using transcode_engine_type = Engine;
	using input_char_type = PublicChar;
	using char_type = PublicChar;

	HandleStorage handle_storage;
	Engine transcode_engine;

	friend inline constexpr basic_positioned_itranscoder &
	positioned_input_ref_define(basic_positioned_itranscoder &r) noexcept
	{
		return r;
	}
};

namespace details
{

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct nonmutating_stream_offset_traits<::fast_io::basic_positioned_otranscoder<PublicChar, HandleStorage, Engine>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline constexpr bool
	try_query_cur_bytes(::fast_io::basic_positioned_otranscoder<PublicChar, HandleStorage, Engine> &w,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto &root{region_otranscoder_root(w)};
		decltype(auto) obs{positioned_out_normalize(root)};
		return try_query_nonmutating_cur_bytes<true>(obs, out);
	}

	[[nodiscard]] static inline constexpr bool
	try_query_end_bytes(::fast_io::basic_positioned_otranscoder<PublicChar, HandleStorage, Engine> &w,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto &root{region_otranscoder_root(w)};
		decltype(auto) obs{positioned_out_normalize(root)};
		return try_query_nonmutating_end_bytes<true>(obs, out);
	}
};

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
struct nonmutating_stream_offset_traits<::fast_io::basic_positioned_itranscoder<PublicChar, HandleStorage, Engine>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline constexpr bool
	try_query_cur_bytes(::fast_io::basic_positioned_itranscoder<PublicChar, HandleStorage, Engine> &r,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto &root{region_itranscoder_root(r)};
		decltype(auto) obs{positioned_in_normalize(root)};
		return try_query_nonmutating_cur_bytes<false>(obs, out);
	}

	[[nodiscard]] static inline constexpr bool
	try_query_end_bytes(::fast_io::basic_positioned_itranscoder<PublicChar, HandleStorage, Engine> &r,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto &root{region_itranscoder_root(r)};
		decltype(auto) obs{positioned_in_normalize(root)};
		return try_query_nonmutating_end_bytes<false>(obs, out);
	}
};

template <typename Req, typename FromUnit, typename Handle>
consteval auto select_nonstream_transcoder_char() noexcept
{
	using clean_h = ::std::remove_cvref_t<Handle>;
	if constexpr (!::std::same_as<Req, void>)
	{
		return io_type<Req>;
	}
	else if constexpr (::std::integral<FromUnit> && !::std::same_as<FromUnit, bool>)
	{
		return io_type<FromUnit>;
	}
	else if constexpr (requires { typename clean_h::output_char_type; })
	{
		return io_type<typename clean_h::output_char_type>;
	}
	else if constexpr (requires { typename clean_h::input_char_type; })
	{
		return io_type<typename clean_h::input_char_type>;
	}
	else if constexpr (requires { typename clean_h::value_type; } &&
					   ::std::integral<typename clean_h::value_type> &&
					   !::std::same_as<typename clean_h::value_type, bool>)
	{
		return io_type<typename clean_h::value_type>;
	}
	else
	{
		return io_type<char>;
	}
}

template <typename T>
inline constexpr ::std::size_t itranscoder_depth_v = 0u;
template <::std::integral P, typename S, typename E>
inline constexpr ::std::size_t itranscoder_depth_v<::fast_io::basic_region_itranscoder<P, S, E>> =
	1u + itranscoder_depth_v<::std::remove_cvref_t<typename S::handle_type>>;
template <::std::integral P, typename S, typename E>
inline constexpr ::std::size_t itranscoder_depth_v<::fast_io::basic_positioned_itranscoder<P, S, E>> =
	1u + itranscoder_depth_v<::std::remove_cvref_t<typename S::handle_type>>;

template <typename T>
concept itranscoder_window_unit = ::std::integral<T> || ::std::same_as<T, ::std::byte>;

template <itranscoder_window_unit PublicChar, bool IsRegion, typename PullSource, typename Engine>
struct itranscoder_window_reader;

template <bool IsRegion, typename RawDev>
inline decltype(auto) make_itranscoder_pull_source(
	RawDev &raw_dev, ::fast_io::intfpos_t off, ::std::uint_least64_t limit,
	::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	auto &dev{unwrap_nonstream_endpoint(raw_dev)};
	using clean_d = ::std::remove_cvref_t<decltype(dev)>;
	if constexpr (is_region_itranscoder_v<clean_d> ||
				  is_positioned_itranscoder_v<clean_d> ||
				  is_region_iotranscoder_v<clean_d> ||
				  any_stream_itranscoder<clean_d>)
	{
		auto &grand{transcoder_child_handle(dev)};
		auto child_src{make_itranscoder_pull_source<IsRegion>(grand, off, limit, sdir)};
		using child_src_t = decltype(child_src);
		auto &eng{itranscoder_engine_member(dev)};
		using eng_t = ::std::remove_cvref_t<decltype(eng)>;
		return itranscoder_window_reader<::std::byte, IsRegion, child_src_t, eng_t>{
			::fast_io::freestanding::move(child_src), eng,
			off >= 0 ? static_cast<::std::uint_least64_t>(off) : 0u, limit};
	}
	else
	{
		using dev_t = clean_d;
		struct raw_pull_source
		{
			dev_t *dev_ptr{};
			::fast_io::intfpos_t cur_off{};
			::fast_io::seekdir sdir_val{::fast_io::seekdir::beg};
			::std::uint_least64_t end_limit{};

			inline ::std::size_t pull_bytes(::std::byte *dst, ::std::size_t want) FAST_IO_HERBCEPTIONS_THROWS
			{
				if (want == 0u)
				{
					return 0u;
				}
				::std::byte *got_end{};
				if constexpr (IsRegion)
				{
					::std::uint_least64_t const ucur{static_cast<::std::uint_least64_t>(cur_off)};
					::std::size_t const avail{ucur < end_limit ? static_cast<::std::size_t>(end_limit - ucur) : 0u};
					::std::size_t const take{want < avail ? want : avail};
					if (take == 0u)
					{
						return 0u;
					}
					got_end = r_read_some_bytes_impl(*dev_ptr, static_cast<::std::size_t>(ucur), dst, dst + take);
				}
				else
				{
					got_end = p_read_some_bytes_norm(*dev_ptr, dst, dst + want, cur_off, sdir_val);
				}
				::std::size_t const got{static_cast<::std::size_t>(got_end - dst)};
				cur_off = positioned_offset_step_add(cur_off, sdir_val, got);
				return got;
			}
		};
		return raw_pull_source{__builtin_addressof(dev), off, sdir, limit};
	}
}

/** @brief Input transcoder sliding reader usable over both Region (`[off, size)`) and Positioned (`[off, EOF)`) sources, supporting arbitrary stacking depth! */
template <itranscoder_window_unit PublicChar, bool IsRegion, typename PullSource, typename Engine>
struct itranscoder_window_reader
{
	using char_type = PublicChar;
	using input_char_type = PublicChar;
	using engine_storage_type = ::std::conditional_t<::std::copy_constructible<Engine>, Engine, Engine *>;

	static inline constexpr ::std::size_t raw_cap{4096u};
	static inline constexpr ::std::size_t out_cap{
		(4096u / sizeof(PublicChar)) > 64u ? (4096u / sizeof(PublicChar)) : 64u};

	PullSource source;
	engine_storage_type eng_storage;
	::std::uint_least64_t next_raw_off{};
	::std::uint_least64_t raw_end_limit{};
	::std::uint_least64_t decoded_base_bytes{};
	::std::byte raw_buf[raw_cap];
	::std::size_t raw_len{};
	bool finished{};
	PublicChar *curr_ptr{};
	PublicChar *end_ptr{};
	PublicChar out_buf[out_cap];

	static inline constexpr engine_storage_type init_engine_storage(Engine &e) noexcept
	{
		if constexpr (::std::copy_constructible<Engine>)
		{
			return e;
		}
		else
		{
			return __builtin_addressof(e);
		}
	}

	[[nodiscard]] inline constexpr Engine &engine_ref() noexcept
	{
		if constexpr (::std::copy_constructible<Engine>)
		{
			return eng_storage;
		}
		else
		{
			return *eng_storage;
		}
	}

	inline constexpr explicit itranscoder_window_reader(PullSource src, Engine &e, ::std::uint_least64_t off,
														::std::uint_least64_t limit) noexcept
		: source(::fast_io::freestanding::move(src)),
		  eng_storage(init_engine_storage(e)),
		  next_raw_off(off),
		  raw_end_limit(limit),
		  curr_ptr(out_buf),
		  end_ptr(out_buf)
	{
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != raw_cap; ++i)
			{
				raw_buf[i] = ::std::byte{};
			}
			for (::std::size_t i{}; i != out_cap; ++i)
			{
				out_buf[i] = PublicChar{};
			}
		}
	}

	[[nodiscard]] inline constexpr ::std::uint_least64_t decoded_consumed_bytes() const noexcept
	{
		return decoded_base_bytes + static_cast<::std::size_t>(curr_ptr - out_buf) * sizeof(PublicChar);
	}

	inline ::std::size_t pull_bytes(::std::byte *dst, ::std::size_t want) FAST_IO_HERBCEPTIONS_THROWS
		requires ::std::same_as<PublicChar, ::std::byte> || (sizeof(PublicChar) == 1u)
	{
		if (curr_ptr == end_ptr && !finished)
		{
			(void)refill();
		}
		::std::size_t const avail{static_cast<::std::size_t>(end_ptr - curr_ptr)};
		::std::size_t const take{want < avail ? want : avail};
		if (take != 0u)
		{
			__builtin_memcpy(dst, curr_ptr, take);
			curr_ptr += take;
		}
		return take;
	}

	[[nodiscard]] inline bool refill() FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const consumed{static_cast<::std::size_t>(curr_ptr - out_buf)};
		::std::size_t const unconsumed{static_cast<::std::size_t>(end_ptr - curr_ptr)};
		decoded_base_bytes += consumed * sizeof(PublicChar);
		if (unconsumed != 0u)
		{
			__builtin_memmove(out_buf, curr_ptr, unconsumed * sizeof(PublicChar));
		}
		curr_ptr = out_buf;
		end_ptr = out_buf + unconsumed;

		using eng_t = ::std::remove_cvref_t<Engine>;
		using from_u = typename eng_t::from_value_type;
		using to_u = typename eng_t::to_value_type;

		while (!finished && static_cast<::std::size_t>(end_ptr - out_buf) < out_cap)
		{
			if (raw_len < raw_cap)
			{
				::std::size_t const want{raw_cap - raw_len};
				::std::size_t const got{source.pull_bytes(raw_buf + raw_len, want)};
				next_raw_off += got;
				raw_len += got;
			}
			::std::size_t const out_free_bytes{(out_cap - static_cast<::std::size_t>(end_ptr - out_buf)) * sizeof(PublicChar)};
			::std::size_t const to_units_cap{out_free_bytes / sizeof(to_u)};
			if (to_units_cap == 0u)
			{
				break;
			}
			auto *to_begin{reinterpret_cast<to_u *>(end_ptr)};
			auto *to_end{to_begin + to_units_cap};
			::std::size_t const from_units_avail{raw_len / sizeof(from_u)};
			if (from_units_avail != 0u)
			{
				auto const *from_begin{reinterpret_cast<from_u const *>(raw_buf)};
				auto const *from_end{from_begin + from_units_avail};
				auto const res{::fast_io::operations::transcode_process(this->engine_ref(), from_begin, from_end, to_begin, to_end)};
				::std::size_t const used_bytes{static_cast<::std::size_t>(res.from_next - from_begin) * sizeof(from_u)};
				::std::size_t const produced_bytes{static_cast<::std::size_t>(res.to_next - to_begin) * sizeof(to_u)};
				if (used_bytes != 0u && used_bytes < raw_len)
				{
					__builtin_memmove(raw_buf, raw_buf + used_bytes, raw_len - used_bytes);
				}
				raw_len -= used_bytes;
				end_ptr = reinterpret_cast<PublicChar *>(reinterpret_cast<::std::byte *>(end_ptr) + produced_bytes);
				if (produced_bytes != 0u || used_bytes != 0u)
				{
					continue;
				}
			}
			auto const fin{::fast_io::operations::transcode_finish(this->engine_ref(), to_begin, to_end)};
			::std::size_t const fin_bytes{static_cast<::std::size_t>(fin.to_next - to_begin) * sizeof(to_u)};
			end_ptr = reinterpret_cast<PublicChar *>(reinterpret_cast<::std::byte *>(end_ptr) + fin_bytes);
			if (fin.status == transcode_drain_status::complete)
			{
				if (raw_len != 0u) [[unlikely]]
				{
					raise_region_invalid();
				}
				finished = true;
			}
			else if (fin_bytes == 0u)
			{
				break;
			}
		}
		return end_ptr != curr_ptr;
	}
};

template <::std::integral P, bool R, typename In, typename E>
inline constexpr itranscoder_window_reader<P, R, In, E> &
input_stream_ref_define(itranscoder_window_reader<P, R, In, E> &s) noexcept
{
	return s;
}
template <::std::integral P, bool R, typename In, typename E>
inline constexpr P const *ibuffer_begin(itranscoder_window_reader<P, R, In, E> &s) noexcept
{
	return s.out_buf;
}
template <::std::integral P, bool R, typename In, typename E>
inline constexpr P const *ibuffer_curr(itranscoder_window_reader<P, R, In, E> &s) noexcept
{
	return s.curr_ptr;
}
template <::std::integral P, bool R, typename In, typename E>
inline constexpr P const *ibuffer_end(itranscoder_window_reader<P, R, In, E> &s) noexcept
{
	return s.end_ptr;
}
template <::std::integral P, bool R, typename In, typename E>
inline constexpr void ibuffer_set_curr(itranscoder_window_reader<P, R, In, E> &s, P const *p) noexcept
{
	s.curr_ptr = const_cast<P *>(p);
}
template <::std::integral P, bool R, typename In, typename E>
[[nodiscard]] inline bool ibuffer_underflow(itranscoder_window_reader<P, R, In, E> &s) FAST_IO_HERBCEPTIONS_THROWS
{
	return s.refill();
}

} // namespace details

template <::std::integral InChar, ::std::integral OutChar, typename HandleStorage, typename InEngine,
		  typename OutEngine>
struct basic_region_iotranscoder
{
	using handle_storage_type = HandleStorage;
	using decorated_stream_type = ::std::remove_reference_t<decltype(::std::declval<HandleStorage &>().get())>;
	using input_char_type = InChar;
	using output_char_type = OutChar;

	HandleStorage handle_storage;
	InEngine in_engine;
	OutEngine out_engine;

	friend inline constexpr ::std::size_t region_size_define(basic_region_iotranscoder const &r) noexcept
	{
		return ::fast_io::region_byte_size(details::unwrap_nonstream_endpoint(r.handle_storage.get()));
	}

	friend inline ::std::byte *
	region_read_some_bytes_define(basic_region_iotranscoder &r, ::fast_io::intfpos_t raw_off,
								  ::fast_io::seekdir sdir, ::std::byte *first,
								  ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto &raw_child{details::unwrap_nonstream_endpoint(r.handle_storage.get())};
		::std::size_t const rsize{::fast_io::region_byte_size(raw_child)};
		::std::size_t const offset{details::resolve_region_raw_offset(rsize, raw_off, sdir)};
		auto pull_src{details::make_itranscoder_pull_source<true>(
			raw_child, static_cast<::fast_io::intfpos_t>(offset), rsize, ::fast_io::seekdir::beg)};
		details::itranscoder_window_reader<::std::byte, true, decltype(pull_src), InEngine> reader{
			::fast_io::freestanding::move(pull_src), r.in_engine, offset, rsize};
		::std::size_t const got{reader.pull_bytes(first, static_cast<::std::size_t>(last - first))};
		return first + got;
	}

	friend inline ::std::byte const *
	region_write_some_bytes_define(basic_region_iotranscoder &r, ::fast_io::intfpos_t raw_off,
								   ::fast_io::seekdir sdir, ::std::byte const *first,
								   ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto &root{details::region_otranscoder_root(r)};
		::std::size_t const rsize{::fast_io::region_byte_size(root)};
		::std::size_t const offset{details::resolve_region_raw_offset(rsize, raw_off, sdir)};
		details::bounded_device_region_output_sink<char, ::std::remove_reference_t<decltype(root)>> bounded_root{
			root, offset, rsize};
		auto emit = [&](::std::byte const *ef, ::std::byte const *el) FAST_IO_HERBCEPTIONS_THROWS {
			bounded_root.write_bounded_bytes(ef, static_cast<::std::size_t>(el - ef));
		};
		details::region_otranscoder_run_with_stages(
			r, emit, [&](auto &top_sink) FAST_IO_HERBCEPTIONS_THROWS { top_sink(first, last); });
		if (bounded_root.overflowed) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		return last;
	}
};

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
[[nodiscard]] inline ::std::byte *
region_read_some_bytes_define(basic_region_itranscoder<PublicChar, HandleStorage, Engine> &r,
							  ::fast_io::intfpos_t raw_off, ::fast_io::seekdir sdir, ::std::byte *first,
							  ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto &raw_child{details::unwrap_nonstream_endpoint(r.handle_storage.get())};
	::std::size_t const rsize{::fast_io::region_byte_size(raw_child)};
	::std::size_t const offset{details::resolve_region_raw_offset(rsize, raw_off, sdir)};
	auto pull_src{details::make_itranscoder_pull_source<true>(
		raw_child, static_cast<::fast_io::intfpos_t>(offset), rsize, ::fast_io::seekdir::beg)};
	details::itranscoder_window_reader<::std::byte, true, decltype(pull_src), Engine> reader{
		::fast_io::freestanding::move(pull_src), r.transcode_engine, offset, rsize};
	::std::size_t const got{reader.pull_bytes(first, static_cast<::std::size_t>(last - first))};
	return first + got;
}

template <::std::integral PublicChar, typename HandleStorage, typename Engine>
[[nodiscard]] inline ::std::byte *
pread_some_bytes_underflow_define(basic_positioned_itranscoder<PublicChar, HandleStorage, Engine> &r,
								  ::std::byte *first, ::std::byte *last,
								  ::fast_io::intfpos_t off,
								  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	details::validate_positioned_request_coord(off, sdir);
	auto &raw_child{details::unwrap_nonstream_endpoint(r.handle_storage.get())};
	details::pin_positioned_offset_for_multistep<false>(raw_child, off, sdir);
	auto pull_src{details::make_itranscoder_pull_source<false>(raw_child, off, 0u, sdir)};
	details::itranscoder_window_reader<::std::byte, false, decltype(pull_src), Engine> reader{
		::fast_io::freestanding::move(pull_src), r.transcode_engine,
		off >= 0 ? static_cast<::std::uint_least64_t>(off) : 0u, 0u};
	::std::size_t const got{reader.pull_bytes(first, static_cast<::std::size_t>(last - first))};
	return first + got;
}

template <typename requested_public_char = void, typename Handle, typename Engine,
		  typename Capacity = transcode_buffer_capacity<>>
	requires(!::fast_io::details::transcoder_output_handle<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> &&
			 (::fast_io::region_output_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> ||
			  ::fast_io::positioned_output_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))>) &&
			 (::std::same_as<requested_public_char, void> || ::std::integral<requested_public_char>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Engine>> &&
			 ::std::constructible_from<::std::remove_cvref_t<Engine>, Engine &&> &&
			 details::is_transcode_buffer_capacity<Capacity>)
[[nodiscard]] inline auto make_otranscoder(Handle &&out, Engine &&eng, Capacity = {})
{
	using unwrapped_t = decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()));
	auto storage{::fast_io::details::make_otranscoder_handle_storage(::fast_io::freestanding::forward<Handle>(out))};
	using storage_t = decltype(storage);
	using engine_t = ::std::remove_cvref_t<Engine>;
	using pub_tag = decltype(details::select_nonstream_transcoder_char<
							 requested_public_char, typename engine_t::from_value_type, unwrapped_t>());
	using pub_char = typename pub_tag::type;
	if constexpr (::fast_io::region_output_device<unwrapped_t>)
	{
		return basic_region_otranscoder<pub_char, storage_t, engine_t>{
			::fast_io::freestanding::move(storage), ::fast_io::freestanding::forward<Engine>(eng)};
	}
	else
	{
		return basic_positioned_otranscoder<pub_char, storage_t, engine_t>{
			::fast_io::freestanding::move(storage), ::fast_io::freestanding::forward<Engine>(eng)};
	}
}

template <typename requested_public_char = void, typename Handle, typename Engine,
		  typename Capacity = transcode_buffer_capacity<>>
	requires(!::fast_io::details::transcoder_input_handle<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> &&
			 (::fast_io::region_input_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> ||
			  ::fast_io::positioned_input_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))>) &&
			 (::std::same_as<requested_public_char, void> || ::std::integral<requested_public_char>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Engine>> &&
			 ::std::constructible_from<::std::remove_cvref_t<Engine>, Engine &&> &&
			 details::is_transcode_buffer_capacity<Capacity>)
[[nodiscard]] inline auto make_itranscoder(Handle &&in, Engine &&eng, Capacity = {})
{
	using unwrapped_t = decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()));
	auto storage{::fast_io::details::make_itranscoder_handle_storage(::fast_io::freestanding::forward<Handle>(in))};
	using storage_t = decltype(storage);
	using engine_t = ::std::remove_cvref_t<Engine>;
	using pub_tag = decltype(details::select_nonstream_transcoder_char<
							 requested_public_char, typename engine_t::to_value_type, unwrapped_t>());
	using pub_char = typename pub_tag::type;
	if constexpr (::fast_io::region_input_device<unwrapped_t>)
	{
		return basic_region_itranscoder<pub_char, storage_t, engine_t>{
			::fast_io::freestanding::move(storage), ::fast_io::freestanding::forward<Engine>(eng)};
	}
	else
	{
		return basic_positioned_itranscoder<pub_char, storage_t, engine_t>{
			::fast_io::freestanding::move(storage), ::fast_io::freestanding::forward<Engine>(eng)};
	}
}

template <typename req_in_char = void, typename req_out_char = void, typename Handle, typename InEng, typename OutEng,
		  typename Capacity = transcode_buffer_capacity<>>
	requires(!::fast_io::details::transcoder_io_handle<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> &&
			 ::fast_io::region_io_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<InEng>> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<OutEng>> &&
			 details::is_transcode_buffer_capacity<Capacity>)
[[nodiscard]] inline auto make_iotranscoder(Handle &&io_dev, InEng &&in_eng, OutEng &&out_eng, Capacity = {})
{
	using unwrapped_t = decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()));
	auto storage{::fast_io::details::make_otranscoder_handle_storage(::fast_io::freestanding::forward<Handle>(io_dev))};
	using storage_t = decltype(storage);
	using in_eng_t = ::std::remove_cvref_t<InEng>;
	using out_eng_t = ::std::remove_cvref_t<OutEng>;
	using in_c = typename decltype(details::select_nonstream_transcoder_char<
								   req_in_char, typename in_eng_t::to_value_type, unwrapped_t>())::type;
	using out_c = typename decltype(details::select_nonstream_transcoder_char<
									req_out_char, typename out_eng_t::from_value_type, unwrapped_t>())::type;
	return basic_region_iotranscoder<in_c, out_c, storage_t, in_eng_t, out_eng_t>{
		::fast_io::freestanding::move(storage),
		::fast_io::freestanding::forward<InEng>(in_eng),
		::fast_io::freestanding::forward<OutEng>(out_eng)};
}

template <typename PublicChar = void, typename Handle, typename Inner, typename Outer, typename... More>
	requires(!::fast_io::details::transcoder_output_handle<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> &&
			 (::fast_io::region_output_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> ||
			  ::fast_io::positioned_output_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Inner>> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Outer>> &&
			 (::fast_io::bounded_transcoder<::std::remove_cvref_t<More>> && ...))
[[nodiscard]] inline auto make_otranscoder(Handle &&sink, Inner &&inner, Outer &&outer, More &&...more)
{
	return ::fast_io::make_otranscoder<PublicChar>(
		::fast_io::make_otranscoder(::fast_io::freestanding::forward<Handle>(sink),
									::fast_io::freestanding::forward<Inner>(inner)),
		::fast_io::freestanding::forward<Outer>(outer),
		::fast_io::freestanding::forward<More>(more)...);
}

template <typename PublicChar = void, typename Handle, typename Inner, typename Outer, typename... More>
	requires(!::fast_io::details::transcoder_input_handle<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> &&
			 (::fast_io::region_input_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))> ||
			  ::fast_io::positioned_input_device<decltype(details::unwrap_nonstream_endpoint(::std::declval<Handle &>()))>) &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Inner>> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Outer>> &&
			 (::fast_io::bounded_transcoder<::std::remove_cvref_t<More>> && ...))
[[nodiscard]] inline auto make_itranscoder(Handle &&source, Inner &&inner, Outer &&outer, More &&...more)
{
	return ::fast_io::make_itranscoder<PublicChar>(
		::fast_io::make_itranscoder(::fast_io::freestanding::forward<Handle>(source),
									::fast_io::freestanding::forward<Inner>(inner)),
		::fast_io::freestanding::forward<Outer>(outer),
		::fast_io::freestanding::forward<More>(more)...);
}

// =========================================================================
// 7. Public Positioned (P) & Region (R) Operations in `operations` & `io`
// =========================================================================

namespace details
{

template <typename... Ts>
concept sync_only_intent =
	!::fast_io::async::details::has_async_intent<Ts...> &&
	!::fast_io::details::has_parallel_intent<Ts...>;

template <typename Dev>
concept sync_only_pos_byte_in = sync_only_intent<Dev> && positioned_byte_input_device<Dev>;

template <typename Dev>
concept sync_only_pos_in = sync_only_intent<Dev> && positioned_input_device<Dev>;

template <typename Dev>
concept sync_only_pos_byte_out = sync_only_intent<Dev> && positioned_byte_output_device<Dev>;

template <typename Dev>
concept sync_only_pos_out = sync_only_intent<Dev> && positioned_output_device<Dev>;

template <typename Reg>
concept sync_only_reg_in = sync_only_intent<Reg> && region_input_device<Reg>;

template <typename Reg>
concept sync_only_reg_out = sync_only_intent<Reg> && region_output_device<Reg>;

template <typename Dev>
concept sync_pprint_endpoint =
	positioned_output_device<Dev> ||
	(any_otranscoder_wrapper<Dev> &&
	 positioned_output_device<decltype(region_otranscoder_root(::std::declval<Dev &>()))>) ||
	(is_tx_endpoint_v<Dev> &&
	 any_otranscoder_wrapper<typename ::std::remove_cvref_t<Dev>::tx_inner_endpoint_type> &&
	 positioned_output_device<decltype(region_otranscoder_root(
		 ::std::declval<typename ::std::remove_cvref_t<Dev>::tx_inner_endpoint_type &>()))>);

template <typename Dev>
concept sync_pscan_endpoint =
	positioned_byte_input_device<Dev> ||
	(any_itranscoder_wrapper<Dev> &&
	 positioned_byte_input_device<decltype(region_itranscoder_root(::std::declval<Dev &>()))>);

template <typename Reg>
concept sync_rprint_endpoint =
	region_output_device<Reg> ||
	(is_tx_endpoint_v<Reg> &&
	 (region_output_device<typename ::std::remove_cvref_t<Reg>::tx_inner_endpoint_type> ||
	  (any_otranscoder_wrapper<typename ::std::remove_cvref_t<Reg>::tx_inner_endpoint_type> &&
	   region_output_device<decltype(region_otranscoder_root(
		   ::std::declval<typename ::std::remove_cvref_t<Reg>::tx_inner_endpoint_type &>()))>)));

template <typename T>
inline constexpr bool is_loose_seekdir_anchor_v =
	::fast_io::loose_seekdir_anchor_arg<T>;

template <typename... Args>
inline constexpr bool pack_has_loose_seekdir_anchor_v =
	(is_loose_seekdir_anchor_v<Args> || ...);

template <typename... Args>
inline constexpr bool pack_has_io_coordinate_v =
	(::fast_io::io_coordinate<::std::remove_cvref_t<Args>> || ...);

template <typename T>
inline constexpr bool is_static_dev_cur_coordinate_v =
	::fast_io::positioned_coordinate<::std::remove_cvref_t<T>> &&
	!::fast_io::region_coordinate<::std::remove_cvref_t<T>>;

template <typename... Args>
inline constexpr bool pack_has_dev_cur_coordinate_v =
	(is_static_dev_cur_coordinate_v<Args> || ...);

template <typename... Args>
inline constexpr bool pack_starts_with_io_coordinate_v = false;

template <typename First, typename... Rest>
inline constexpr bool pack_starts_with_io_coordinate_v<First, Rest...> =
	::fast_io::io_coordinate<::std::remove_cvref_t<First>>;

template <typename... Args>
inline constexpr bool pack_has_mid_io_coordinate_v = false;

template <typename First, typename... Rest>
inline constexpr bool pack_has_mid_io_coordinate_v<First, Rest...> =
	pack_has_io_coordinate_v<Rest...>;

template <typename T>
concept pre_position_execution_directive =
	::fast_io::parallel::scheduler<::std::remove_cvref_t<T>> ||
	::std::same_as<::std::remove_cvref_t<T>, ::fast_io::parallel::io_options> ||
	::fast_io::details::is_parallel_enter_marker_v<::std::remove_cvref_t<T>> ||
	::std::same_as<::std::remove_cvref_t<T>, ::fast_io::tx::durability_mode> ||
	::std::same_as<::std::remove_cvref_t<T>, ::fast_io::tx::tx_spec>;

template <typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr positioned_intfpos_pair
pin_pprint_endpoint_pair(Dev &dev, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (is_tx_endpoint_v<Dev>)
	{
		return pin_pprint_endpoint_pair(dev.get(), pos);
	}
	else if constexpr (any_otranscoder_wrapper<Dev>)
	{
		auto &root{region_otranscoder_root(dev)};
		return pin_positioned_device_pair<true>(root, pos);
	}
	else
	{
		return pin_positioned_device_pair<true>(dev, pos);
	}
}

template <typename Dev, ::fast_io::io_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr positioned_intfpos_pair
advance_pprint_endpoint_pair(Dev &dev, positioned_intfpos_pair active,
							 Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::task_cur_coordinate<Pos>)
	{
		return {resolve_positioned_task_cur_offset(active.off, active.sdir, pos), active.sdir};
	}
	else
	{
		return pin_pprint_endpoint_pair(dev, pos);
	}
}

template <typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr positioned_intfpos_pair
pin_pscan_endpoint_pair(Dev &dev, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (any_itranscoder_wrapper<Dev>)
	{
		auto &root{region_itranscoder_root(dev)};
		return pin_positioned_device_pair<false>(root, pos);
	}
	else
	{
		return pin_positioned_device_pair<false>(dev, pos);
	}
}

template <typename Dev, ::fast_io::io_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr positioned_intfpos_pair
advance_pscan_endpoint_pair(Dev &dev, positioned_intfpos_pair active,
							Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::task_cur_coordinate<Pos>)
	{
		return {resolve_positioned_task_cur_offset(active.off, active.sdir, pos), active.sdir};
	}
	else
	{
		return pin_pscan_endpoint_pair(dev, pos);
	}
}

template <typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
resolve_pprint_endpoint_offset(Dev &dev, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (is_tx_endpoint_v<Dev>)
	{
		return resolve_pprint_endpoint_offset(dev.get(), pos);
	}
	else if constexpr (any_otranscoder_wrapper<Dev>)
	{
		auto &root{region_otranscoder_root(dev)};
		return resolve_positioned_byte_offset<true>(root, pos);
	}
	else
	{
		return resolve_positioned_byte_offset<true>(dev, pos);
	}
}

template <typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
resolve_pscan_endpoint_offset(Dev &dev, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (any_itranscoder_wrapper<Dev>)
	{
		auto &root{region_itranscoder_root(dev)};
		return resolve_positioned_byte_offset<false>(root, pos);
	}
	else
	{
		return resolve_positioned_byte_offset<false>(dev, pos);
	}
}

template <typename Reg>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
query_rprint_endpoint_size(Reg &reg) noexcept
{
	if constexpr (is_tx_endpoint_v<Reg>)
	{
		return query_rprint_endpoint_size(reg.get());
	}
	else if constexpr (any_otranscoder_wrapper<Reg>)
	{
		return region_size_define(region_otranscoder_root(reg));
	}
	else
	{
		return region_size_define(reg);
	}
}

template <typename Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
resolve_rprint_endpoint_offset(Reg &reg, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	return resolve_region_offset(query_rprint_endpoint_size(reg), pos);
}

template <typename Reg, ::fast_io::region_mid_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
resolve_rprint_endpoint_mid_offset(Reg &reg, ::std::size_t active_off,
								   Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	return resolve_region_mid_offset(query_rprint_endpoint_size(reg), active_off, pos);
}

} // namespace details

namespace operations
{

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
[[nodiscard]] inline ::std::byte *
pread_some_bytes(Dev &&dev, Pos pos, ::std::byte *first,
				 ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	return details::p_read_some_bytes_norm(dev, first, last, offset, sdir);
}

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] inline ::std::size_t
pread_some_bytes(Dev &&dev, Pos pos, void *dst,
				 ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	return details::p_read_some_bytes_n_norm(dev, static_cast<::std::byte *>(dst), bytes, offset, sdir);
}

template <details::sync_only_pos_byte_in Dev, typename BadPos, typename Arg0, typename Arg1>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void pread_some_bytes(Dev &&, BadPos, Arg0, Arg1)
	FAST_IO_DELETED_REASON("fast_io::operations::pread_some_bytes requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
inline void pread_all_bytes(Dev &&dev, Pos pos, ::std::byte *first,
							::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	details::p_read_all_bytes_norm(dev, first, last, offset, sdir);
}

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
inline void pread_all_bytes(Dev &&dev, Pos pos, void *dst,
							::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	details::p_read_all_bytes_n_norm(dev, static_cast<::std::byte *>(dst), bytes, offset, sdir);
}

template <details::sync_only_pos_byte_in Dev, typename BadPos, typename Arg0, typename Arg1>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void pread_all_bytes(Dev &&, BadPos, Arg0, Arg1)
	FAST_IO_DELETED_REASON("fast_io::operations::pread_all_bytes requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_in Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev> ||
			 !::std::same_as<Elem, typename ::std::remove_cvref_t<
									   decltype(::fast_io::operations::input_stream_ref(::std::declval<Dev &>()))>::input_char_type>)
[[nodiscard]] inline Elem *
pread_some(Dev &&dev, Pos pos, Elem *first, Elem *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	::std::size_t const elems{static_cast<::std::size_t>(last - first)};
	::std::size_t bytes{};
	if (!details::region_checked_mul(elems, sizeof(Elem), bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	auto *bfirst{reinterpret_cast<::std::byte *>(first)};
	auto *bend{details::p_read_some_bytes_norm(dev, bfirst, bfirst + bytes, offset, sdir)};
	::std::size_t const got_elems{static_cast<::std::size_t>(bend - bfirst) / sizeof(Elem)};
	return first + got_elems;
}

template <details::sync_only_pos_in Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
[[nodiscard]] inline ::std::size_t
pread_some(Dev &&dev, Pos pos, Elem *dst, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	if (count != 0u && dst == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if (!details::region_pointer_add_valid(dst, count)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	return static_cast<::std::size_t>(::fast_io::operations::pread_some(dev, pos, dst, dst + count) - dst);
}

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] inline ::std::size_t
pread_some(Dev &&dev, Pos pos, void *dst, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::operations::pread_some_bytes(dev, pos, dst, bytes);
}

template <details::sync_only_pos_in Dev, typename BadPos, typename Arg0, typename Arg1>
	requires(!::fast_io::positioned_coordinate<BadPos> &&
			 !::fast_io::io_coordinate<Arg1> && !::fast_io::io_offset_value<Arg1>)
inline void pread_some(Dev &&, BadPos, Arg0, Arg1)
	FAST_IO_DELETED_REASON("fast_io::operations::pread_some requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_in Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev> ||
			 !::std::same_as<Elem, typename ::std::remove_cvref_t<
									   decltype(::fast_io::operations::input_stream_ref(::std::declval<Dev &>()))>::input_char_type>)
inline void pread_all(Dev &&dev, Pos pos, Elem *first, Elem *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	::std::size_t const elems{static_cast<::std::size_t>(last - first)};
	::std::size_t bytes{};
	if (!details::region_checked_mul(elems, sizeof(Elem), bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	auto *bfirst{reinterpret_cast<::std::byte *>(first)};
	details::p_read_all_bytes_norm(dev, bfirst, bfirst + bytes, offset, sdir);
}

template <details::sync_only_pos_in Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
inline void pread_all(Dev &&dev, Pos pos, Elem *dst, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	if (count != 0u && dst == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if (!details::region_pointer_add_valid(dst, count)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	::fast_io::operations::pread_all(dev, pos, dst, dst + count);
}

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
inline void pread_all(Dev &&dev, Pos pos, void *dst, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::pread_all_bytes(dev, pos, dst, bytes);
}

template <details::sync_only_pos_in Dev, typename BadPos, typename Arg0, typename Arg1>
	requires(!::fast_io::positioned_coordinate<BadPos> &&
			 !::fast_io::io_coordinate<Arg1> && !::fast_io::io_offset_value<Arg1>)
inline void pread_all(Dev &&, BadPos, Arg0, Arg1)
	FAST_IO_DELETED_REASON("fast_io::operations::pread_all requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
[[nodiscard]] inline ::std::byte const *
pwrite_some_bytes(Dev &&dev, Pos pos, ::std::byte const *first,
				  ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	return details::p_write_some_bytes_norm(dev, first, last, offset, sdir);
}

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] inline ::std::size_t
pwrite_some_bytes(Dev &&dev, Pos pos, void const *src,
				  ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	return details::p_write_some_bytes_n_norm(dev, static_cast<::std::byte const *>(src), bytes, offset, sdir);
}

template <details::sync_only_pos_byte_out Dev, typename BadPos, typename Arg0, typename Arg1>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void pwrite_some_bytes(Dev &&, BadPos, Arg0, Arg1)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_some_bytes requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
inline void pwrite_all_bytes(Dev &&dev, Pos pos, ::std::byte const *first,
							 ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	details::p_write_all_bytes_norm(dev, first, last, offset, sdir);
}

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
inline void pwrite_all_bytes(Dev &&dev, Pos pos, void const *src,
							 ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	details::p_write_all_bytes_n_norm(dev, static_cast<::std::byte const *>(src), bytes, offset, sdir);
}

template <details::sync_only_pos_byte_out Dev, typename BadPos, typename Arg0, typename Arg1>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void pwrite_all_bytes(Dev &&, BadPos, Arg0, Arg1)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_all_bytes requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_out Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev> ||
			 !::std::same_as<Elem, typename ::std::remove_cvref_t<
									   decltype(::fast_io::operations::output_stream_ref(::std::declval<Dev &>()))>::output_char_type>)
[[nodiscard]] inline Elem const *
pwrite_some(Dev &&dev, Pos pos, Elem const *first, Elem const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	::std::size_t const elems{static_cast<::std::size_t>(last - first)};
	::std::size_t bytes{};
	if (!details::region_checked_mul(elems, sizeof(Elem), bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	auto const *bfirst{reinterpret_cast<::std::byte const *>(first)};
	auto const *bend{details::p_write_some_bytes_norm(dev, bfirst, bfirst + bytes, offset, sdir)};
	return first + static_cast<::std::size_t>(bend - bfirst) / sizeof(Elem);
}

template <details::sync_only_pos_out Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
[[nodiscard]] inline ::std::size_t
pwrite_some(Dev &&dev, Pos pos, Elem const *src, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	if (count != 0u && src == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if (!details::region_pointer_add_valid(src, count)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	return static_cast<::std::size_t>(::fast_io::operations::pwrite_some(dev, pos, src, src + count) - src);
}

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] inline ::std::size_t
pwrite_some(Dev &&dev, Pos pos, void const *src, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::operations::pwrite_some_bytes(dev, pos, src, bytes);
}

template <details::sync_only_pos_out Dev, typename BadPos, typename Arg0, typename Arg1>
	requires(!::fast_io::positioned_coordinate<BadPos> &&
			 !::fast_io::io_coordinate<Arg1> && !::fast_io::io_offset_value<Arg1>)
inline void pwrite_some(Dev &&, BadPos, Arg0, Arg1)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_some requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_out Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev> ||
			 !::std::same_as<Elem, typename ::std::remove_cvref_t<
									   decltype(::fast_io::operations::output_stream_ref(::std::declval<Dev &>()))>::output_char_type>)
inline void pwrite_all(Dev &&dev, Pos pos, Elem const *first, Elem const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	::std::size_t const elems{static_cast<::std::size_t>(last - first)};
	::std::size_t bytes{};
	if (!details::region_checked_mul(elems, sizeof(Elem), bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	auto const *bfirst{reinterpret_cast<::std::byte const *>(first)};
	details::p_write_all_bytes_norm(dev, bfirst, bfirst + bytes, offset, sdir);
}

template <details::sync_only_pos_out Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
inline void pwrite_all(Dev &&dev, Pos pos, Elem const *src, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	if (count != 0u && src == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if (!details::region_pointer_add_valid(src, count)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	::fast_io::operations::pwrite_all(dev, pos, src, src + count);
}

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
inline void pwrite_all(Dev &&dev, Pos pos, void const *src, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::pwrite_all_bytes(dev, pos, src, bytes);
}

template <details::sync_only_pos_out Dev, typename BadPos, typename Arg0, typename Arg1>
	requires(!::fast_io::positioned_coordinate<BadPos> &&
			 !::fast_io::io_coordinate<Arg1> && !::fast_io::io_offset_value<Arg1>)
inline void pwrite_all(Dev &&, BadPos, Arg0, Arg1)
	FAST_IO_DELETED_REASON("fast_io::operations::pwrite_all requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

} // namespace operations

namespace details
{

template <bool IsInput, typename Obs>
consteval ::std::size_t vectored_device_max_iov() noexcept
{
	if constexpr (IsInput && requires { typename ::std::remove_cvref_t<Obs>::input_char_type; })
	{
		constexpr ::std::size_t m{::fast_io::details::scatter_read_maximum_count_or_unlimited<
			char, ::std::remove_cvref_t<Obs>>()};
		return m < 1024u ? m : 1024u;
	}
	else if constexpr (!IsInput && requires { typename ::std::remove_cvref_t<Obs>::output_char_type; })
	{
		constexpr ::std::size_t m{::fast_io::details::scatter_write_maximum_count_or_unlimited<
			char, ::std::remove_cvref_t<Obs>>()};
		return m < 1024u ? m : 1024u;
	}
	else
	{
		return 1024u;
	}
}

template <bool IsInput, ::std::size_t MaxIov, typename OffsetType, typename AddOffFn,
		  typename ScatterSomeFn, typename ScalarAllFn>
inline void advance_vectored_scatter_all_loop(
	::fast_io::io_scatter_t const *scatters, ::std::size_t n, OffsetType cur,
	AddOffFn &&add_off, ScatterSomeFn &&scatter_some, ScalarAllFn &&scalar_all) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t idx{};
	while (idx != n)
	{
		if (scatters[idx].len == 0u)
		{
			++idx;
			continue;
		}
		::std::size_t const rem_cnt{n - idx};
		::std::size_t const batch_cnt{rem_cnt < MaxIov ? rem_cnt : MaxIov};
		auto const st{scatter_some(scatters + idx, batch_cnt, cur)};
		::std::size_t bytes_done{st.position_in_scatter};
		for (::std::size_t k{}; k != st.position; ++k)
		{
			bytes_done += scatters[idx + k].len;
		}
		if (bytes_done == 0u) [[unlikely]]
		{
			if constexpr (IsInput)
			{
				raise_region_eof();
			}
			else
			{
				raise_region_overflow();
			}
		}
		cur = add_off(cur, bytes_done);
		idx += st.position;
		if (st.position_in_scatter != 0u)
		{
			::std::size_t const rem_len{scatters[idx].len - st.position_in_scatter};
			scalar_all(scatters[idx].base, st.position_in_scatter, rem_len, cur);
			cur = add_off(cur, rem_len);
			++idx;
		}
	}
}

template <typename FromUnit, typename Engine, typename ReadChunkFn, typename EmitFn>
inline void drive_sync_chunked_transcode(
	Engine &eng, ::std::size_t in_bytes, ReadChunkFn &&read_chunk, EmitFn &&emit) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t chunk_sz{4096u};
	::std::byte in_buf[chunk_sz];
	::std::size_t rem_in{in_bytes};
	::std::size_t carry{};
	while (rem_in != 0u)
	{
		::std::size_t const want{(chunk_sz - carry) < rem_in ? (chunk_sz - carry) : rem_in};
		::std::size_t const got{read_chunk(in_buf + carry, want)};
		if (got == 0u) [[unlikely]]
		{
			raise_region_eof();
		}
		rem_in -= got;
		::std::size_t const total{carry + got};
		::std::size_t const aligned{(total / sizeof(FromUnit)) * sizeof(FromUnit)};
		if (aligned != 0u)
		{
			drive_region_transcode_bytes<char>(eng, in_buf, in_buf + aligned, emit, false);
		}
		carry = total - aligned;
		if (carry != 0u)
		{
			__builtin_memmove(in_buf, in_buf + aligned, carry);
		}
	}
	if (carry != 0u) [[unlikely]]
	{
		raise_region_invalid();
	}
	drive_region_transcode_bytes<char>(eng, nullptr, nullptr, emit, true);
}

} // namespace details

namespace operations
{

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
[[nodiscard]] inline ::fast_io::io_scatter_status_t
scatter_pread_some_bytes(Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scatters,
						 ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	details::validate_positioned_request_coord(offset, sdir);
	if (n == 0u)
	{
		return {};
	}
	if (scatters == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if constexpr (vectored_positioned_input_device<Dev>)
	{
		decltype(auto) obs{details::positioned_in_normalize(dev)};
		constexpr ::std::size_t max_iov{details::vectored_device_max_iov<true, decltype(obs)>()};
		return scatter_pread_some_bytes_underflow_define(obs, scatters, n < max_iov ? n : max_iov, offset, sdir);
	}
	else
	{
		auto [cur, cur_sdir]{details::pin_positioned_device_pair<false>(dev, pos)};
		::std::size_t i{};
		for (; i != n; ++i)
		{
			if (scatters[i].len == 0u)
			{
				continue;
			}
			auto *dst_p{static_cast<::std::byte *>(const_cast<void *>(scatters[i].base))};
			auto *end_p{details::p_read_some_bytes_norm(dev, dst_p, dst_p + scatters[i].len, cur, cur_sdir)};
			::std::size_t const got{static_cast<::std::size_t>(end_p - dst_p)};
			cur = details::positioned_offset_step_add(cur, cur_sdir, got);
			if (got < scatters[i].len)
			{
				return {i, got};
			}
		}
		return {i, 0u};
	}
}

template <details::sync_only_pos_byte_in Dev, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void scatter_pread_some_bytes(Dev &&, BadPos, ::fast_io::io_scatter_t const *, ::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pread_some_bytes requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
inline void scatter_pread_all_bytes(Dev &&dev, Pos pos,
									::fast_io::io_scatter_t const *scatters,
									::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	auto [offset, sdir]{details::pin_positioned_device_pair<false>(dev, pos)};
	if (n == 0u)
	{
		return;
	}
	if (scatters == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if constexpr (vectored_positioned_input_device<Dev>)
	{
		decltype(auto) obs{details::positioned_in_normalize(dev)};
		constexpr ::std::size_t max_iov{details::vectored_device_max_iov<true, decltype(obs)>()};
		details::advance_vectored_scatter_all_loop<true, max_iov>(
			scatters, n, offset,
			[sdir](::fast_io::intfpos_t c, ::std::size_t d) { return details::positioned_offset_step_add(c, sdir, d); },
			[&](::fast_io::io_scatter_t const *scs, ::std::size_t cnt, ::fast_io::intfpos_t c) {
				return scatter_pread_some_bytes_underflow_define(obs, scs, cnt, c, sdir);
			},
			[&](void const *base, ::std::size_t off_in, ::std::size_t rem_len, ::fast_io::intfpos_t c) {
				auto *rem_p{static_cast<::std::byte *>(const_cast<void *>(base)) + off_in};
				details::p_read_all_bytes_norm(obs, rem_p, rem_p + rem_len, c, sdir);
			});
	}
	else
	{
		::fast_io::intfpos_t cur{offset};
		for (::std::size_t i{}; i != n; ++i)
		{
			if (scatters[i].len != 0u)
			{
				auto *dst_p{static_cast<::std::byte *>(const_cast<void *>(scatters[i].base))};
				details::p_read_all_bytes_norm(dev, dst_p, dst_p + scatters[i].len, cur, sdir);
				cur = details::positioned_offset_step_add(cur, sdir, scatters[i].len);
			}
		}
	}
}

template <details::sync_only_pos_byte_in Dev, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void scatter_pread_all_bytes(Dev &&, BadPos, ::fast_io::io_scatter_t const *, ::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pread_all_bytes requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
[[nodiscard]] inline ::fast_io::io_scatter_status_t
scatter_pwrite_some_bytes(Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scatters,
						  ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::extract_positioned_intfpos_pair(pos)};
	details::validate_positioned_request_coord(offset, sdir);
	if (n == 0u)
	{
		return {};
	}
	if (scatters == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if constexpr (vectored_positioned_output_device<Dev>)
	{
		decltype(auto) obs{details::positioned_out_normalize(dev)};
		using obs_t = ::std::remove_cvref_t<decltype(obs)>;
		constexpr ::std::size_t max_iov{details::vectored_device_max_iov<false, obs_t>()};
		::std::size_t const cnt{n < max_iov ? n : max_iov};
		constexpr ::std::size_t vec_coal{::fast_io::details::scatter_vectored_coalesce_bytes_of<obs_t>()};
		if constexpr (vec_coal != 0u)
		{
			::std::size_t total{};
			if (cnt >= 2u && ::fast_io::details::scatter_try_sum_under_limit(scatters, cnt, vec_coal, total))
			{
				if (total == 0u)
				{
					return {cnt, 0u};
				}
				alignas(64)::std::byte stack_buf[vec_coal];
				::fast_io::details::scatter_copy_nonempty_to_bytes(scatters, cnt, stack_buf);
				auto const *written{details::p_write_some_bytes_norm(obs, stack_buf, stack_buf + total, offset, sdir)};
				return ::fast_io::scatter_size_to_status(
					static_cast<::std::size_t>(written - stack_buf), scatters, cnt);
			}
		}
		return scatter_pwrite_some_bytes_overflow_define(obs, scatters, cnt, offset, sdir);
	}
	else
	{
		auto [cur, cur_sdir]{details::pin_positioned_device_pair<true>(dev, pos)};
		::std::size_t i{};
		for (; i != n; ++i)
		{
			if (scatters[i].len == 0u)
			{
				continue;
			}
			auto const *src_p{static_cast<::std::byte const *>(scatters[i].base)};
			auto const *end_p{details::p_write_some_bytes_norm(dev, src_p, src_p + scatters[i].len, cur, cur_sdir)};
			::std::size_t const put{static_cast<::std::size_t>(end_p - src_p)};
			cur = details::positioned_offset_step_add(cur, cur_sdir, put);
			if (put < scatters[i].len)
			{
				return {i, put};
			}
		}
		return {i, 0u};
	}
}

template <details::sync_only_pos_byte_out Dev, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void scatter_pwrite_some_bytes(Dev &&, BadPos, ::fast_io::io_scatter_t const *, ::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_some_bytes requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
inline void scatter_pwrite_all_bytes(Dev &&dev, Pos pos,
									 ::fast_io::io_scatter_t const *scatters,
									 ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	auto [offset, sdir]{details::pin_positioned_device_pair<true>(dev, pos)};
	if (n == 0u)
	{
		return;
	}
	if (scatters == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if constexpr (vectored_positioned_output_device<Dev>)
	{
		decltype(auto) obs{details::positioned_out_normalize(dev)};
		using obs_t = ::std::remove_cvref_t<decltype(obs)>;
		constexpr ::std::size_t vec_coal{::fast_io::details::scatter_vectored_coalesce_bytes_of<obs_t>()};
		if constexpr (vec_coal != 0u)
		{
			::std::size_t total{};
			if (n >= 2u && ::fast_io::details::scatter_try_sum_under_limit(scatters, n, vec_coal, total))
			{
				if (total != 0u)
				{
					alignas(64)::std::byte stack_buf[vec_coal];
					::fast_io::details::scatter_copy_nonempty_to_bytes(scatters, n, stack_buf);
					details::p_write_all_bytes_norm(obs, stack_buf, stack_buf + total, offset, sdir);
				}
				return;
			}
		}
		constexpr ::std::size_t max_iov{details::vectored_device_max_iov<false, obs_t>()};
		details::advance_vectored_scatter_all_loop<false, max_iov>(
			scatters, n, offset,
			[sdir](::fast_io::intfpos_t c, ::std::size_t d) { return details::positioned_offset_step_add(c, sdir, d); },
			[&](::fast_io::io_scatter_t const *scs, ::std::size_t cnt, ::fast_io::intfpos_t c) {
				return scatter_pwrite_some_bytes_overflow_define(obs, scs, cnt, c, sdir);
			},
			[&](void const *base, ::std::size_t off_in, ::std::size_t rem_len, ::fast_io::intfpos_t c) {
				auto const *rem_p{static_cast<::std::byte const *>(base) + off_in};
				details::p_write_all_bytes_norm(obs, rem_p, rem_p + rem_len, c, sdir);
			});
	}
	else
	{
		::fast_io::intfpos_t cur{offset};
		for (::std::size_t i{}; i != n; ++i)
		{
			if (scatters[i].len != 0u)
			{
				auto const *src_p{static_cast<::std::byte const *>(scatters[i].base)};
				details::p_write_all_bytes_norm(dev, src_p, src_p + scatters[i].len, cur, sdir);
				cur = details::positioned_offset_step_add(cur, sdir, scatters[i].len);
			}
		}
	}
}

template <details::sync_only_pos_byte_out Dev, typename BadPos>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void scatter_pwrite_all_bytes(Dev &&, BadPos, ::fast_io::io_scatter_t const *, ::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_pwrite_all_bytes requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_in Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
[[nodiscard]] inline ::fast_io::containers::span<Elem>
pread_some_span(Dev &&dev, Pos pos, ::fast_io::containers::span<Elem> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *first{sp.data()};
	return ::fast_io::containers::span<Elem>{first, ::fast_io::operations::pread_some(dev, pos, first, first + sp.size())};
}

template <details::sync_only_pos_in Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
inline void pread_all_span(Dev &&dev, Pos pos, ::fast_io::containers::span<Elem> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *first{sp.data()};
	::fast_io::operations::pread_all(dev, pos, first, first + sp.size());
}

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
[[nodiscard]] inline ::fast_io::containers::span<::std::byte>
pread_some_bytes_span(Dev &&dev, Pos pos, ::fast_io::containers::span<::std::byte> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *first{sp.data()};
	return ::fast_io::containers::span<::std::byte>{first, ::fast_io::operations::pread_some_bytes(dev, pos, first, first + sp.size())};
}

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
inline void pread_all_bytes_span(Dev &&dev, Pos pos, ::fast_io::containers::span<::std::byte> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *first{sp.data()};
	::fast_io::operations::pread_all_bytes(dev, pos, first, first + sp.size());
}

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
[[nodiscard]] inline ::fast_io::io_scatter_status_t
scatter_pread_some_bytes_span(Dev &&dev, Pos pos, ::fast_io::containers::span<::fast_io::io_scatter_t const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::operations::scatter_pread_some_bytes(dev, pos, sp.data(), sp.size());
}

template <details::sync_only_pos_byte_in Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_input_stream_ref_target<Dev>)
inline void scatter_pread_all_bytes_span(Dev &&dev, Pos pos, ::fast_io::containers::span<::fast_io::io_scatter_t const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::scatter_pread_all_bytes(dev, pos, sp.data(), sp.size());
}

template <details::sync_only_pos_out Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
[[nodiscard]] inline ::fast_io::containers::span<Elem const>
pwrite_some_span(Dev &&dev, Pos pos, ::fast_io::containers::span<Elem const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *first{sp.data()};
	return ::fast_io::containers::span<Elem const>{first, ::fast_io::operations::pwrite_some(dev, pos, first, first + sp.size())};
}

template <details::sync_only_pos_out Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
inline void pwrite_all_span(Dev &&dev, Pos pos, ::fast_io::containers::span<Elem const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *first{sp.data()};
	::fast_io::operations::pwrite_all(dev, pos, first, first + sp.size());
}

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
[[nodiscard]] inline ::fast_io::containers::span<::std::byte const>
pwrite_some_bytes_span(Dev &&dev, Pos pos, ::fast_io::containers::span<::std::byte const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *first{sp.data()};
	return ::fast_io::containers::span<::std::byte const>{first, ::fast_io::operations::pwrite_some_bytes(dev, pos, first, first + sp.size())};
}

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
inline void pwrite_all_bytes_span(Dev &&dev, Pos pos, ::fast_io::containers::span<::std::byte const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *first{sp.data()};
	::fast_io::operations::pwrite_all_bytes(dev, pos, first, first + sp.size());
}

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
[[nodiscard]] inline ::fast_io::io_scatter_status_t
scatter_pwrite_some_bytes_span(Dev &&dev, Pos pos, ::fast_io::containers::span<::fast_io::io_scatter_t const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::operations::scatter_pwrite_some_bytes(dev, pos, sp.data(), sp.size());
}

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::details::sync_output_stream_ref_target<Dev>)
inline void scatter_pwrite_all_bytes_span(Dev &&dev, Pos pos, ::fast_io::containers::span<::fast_io::io_scatter_t const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::scatter_pwrite_all_bytes(dev, pos, sp.data(), sp.size());
}

} // namespace operations

namespace details::segmented_io
{

struct segment_span_desc
{
	bool has_anchor{};
	::std::size_t anchor_idx{};
	::std::size_t payload_begin{};
	::std::size_t payload_len{};
};

template <typename... Args>
inline consteval ::std::size_t count_io_segments() noexcept
{
	constexpr ::std::size_t m{sizeof...(Args)};
	if constexpr (m == 0u)
	{
		return 1u;
	}
	else
	{
		bool const is_coord[m]{::fast_io::io_coordinate<::std::remove_cvref_t<Args>>...};
		::std::size_t count{is_coord[0] ? 0u : 1u};
		for (::std::size_t i{}; i != m; ++i)
		{
			if (is_coord[i])
			{
				++count;
			}
		}
		return count;
	}
}

template <typename... Args>
struct io_segment_plan
{
	static inline constexpr ::std::size_t arg_count{sizeof...(Args)};
	static inline constexpr ::std::size_t segment_count{count_io_segments<Args...>()};

	segment_span_desc segments[segment_count]{};

	static consteval io_segment_plan make() noexcept
	{
		io_segment_plan plan{};
		if constexpr (arg_count == 0u)
		{
			plan.segments[0] = {false, 0u, 0u, 0u};
		}
		else
		{
			bool const is_coord[arg_count]{::fast_io::io_coordinate<::std::remove_cvref_t<Args>>...};
			::std::size_t seg_idx{};
			::std::size_t i{};
			if (!is_coord[0])
			{
				::std::size_t p_end{0u};
				while (p_end != arg_count && !is_coord[p_end])
				{
					++p_end;
				}
				plan.segments[0] = {false, 0u, 0u, p_end};
				seg_idx = 1u;
				i = p_end;
			}
			while (i != arg_count)
			{
				::std::size_t const anchor_i{i};
				::std::size_t p_end{i + 1u};
				while (p_end != arg_count && !is_coord[p_end])
				{
					++p_end;
				}
				plan.segments[seg_idx] = {true, anchor_i, i + 1u, p_end - (i + 1u)};
				++seg_idx;
				i = p_end;
			}
		}
		return plan;
	}
};

template <typename... Args>
inline constexpr io_segment_plan<Args...> io_segment_plan_v{io_segment_plan<Args...>::make()};

template <::std::size_t I, typename... TupleElems>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr decltype(auto)
forward_tuple_elem(::fast_io::containers::tuple<TupleElems...> &tup) noexcept
{
	using elem_t = ::fast_io::containers::details::pack_indexing_t_<I, TupleElems...>;
	return ::fast_io::freestanding::forward<elem_t>(::fast_io::containers::get<I>(tup));
}

template <::std::size_t Begin, typename Fn, typename Tuple, ::std::size_t... Offs>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr decltype(auto)
invoke_payload_slice_impl(::std::index_sequence<Offs...>, Fn &&fn, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::freestanding::forward<Fn>(fn)(forward_tuple_elem<Begin + Offs>(tup)...);
}

template <::std::size_t Begin, ::std::size_t Len, typename Fn, typename... TupleElems>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr decltype(auto)
invoke_payload_slice(Fn &&fn, ::fast_io::containers::tuple<TupleElems...> &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	return invoke_payload_slice_impl<Begin>(
		::std::make_index_sequence<Len>{}, ::fast_io::freestanding::forward<Fn>(fn), tup);
}

} // namespace details::segmented_io

namespace details
{

template <::std::integral DefaultChar, typename Dev, typename... SegArgs>
inline ::fast_io::intfpos_t
pscan_segment_impl(Dev &dev, ::fast_io::intfpos_t offset, ::fast_io::seekdir sdir,
				   SegArgs &&...sargs) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(offset, sdir);
	if constexpr (sizeof...(SegArgs) == 0u)
	{
		return offset;
	}
	else if constexpr (any_itranscoder_wrapper<Dev>)
	{
		using clean_d = ::std::remove_cvref_t<Dev>;
		using pub_c = typename clean_d::input_char_type;
		auto &child{transcoder_child_handle(dev)};
		auto &eng{itranscoder_engine_member(dev)};
		auto pull_src{make_itranscoder_pull_source<false>(child, offset, 0u, sdir)};
		itranscoder_window_reader<pub_c, false, decltype(pull_src), ::std::remove_cvref_t<decltype(eng)>> reader{
			::fast_io::freestanding::move(pull_src), eng,
			offset >= 0 ? static_cast<::std::uint_least64_t>(offset) : 0u, 0u};
		::fast_io::operations::scan_explicit(reader, ::fast_io::freestanding::forward<SegArgs>(sargs)...);
		return positioned_offset_step_add(offset, sdir, static_cast<::std::size_t>(reader.decoded_consumed_bytes()));
	}
	else
	{
		using dev_t = ::std::remove_reference_t<decltype(dev)>;
		positioned_scan_stream<DefaultChar, dev_t> stream{dev, offset, sdir};
		::fast_io::operations::scan_explicit(stream, ::fast_io::freestanding::forward<SegArgs>(sargs)...);
		return stream.exact_cursor_offset();
	}
}

template <bool Line, ::std::integral DefaultChar, typename Dev, typename First, typename... Rest>
FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t
pprint_single_anchor_dispatch(Dev &dev, First &&first, Rest &&...rest) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::task_cur_coordinate<First>)
	{
		auto const base_pair{pin_pprint_endpoint_pair(dev, ::fast_io::mnp::dev_cur(0))};
		auto const [offset, sdir]{advance_pprint_endpoint_pair(dev, base_pair, first)};
		return pprint_impl<Line, DefaultChar>(dev, offset, sdir, ::fast_io::freestanding::forward<Rest>(rest)...);
	}
	else
	{
		auto const [offset, sdir]{pin_pprint_endpoint_pair(dev, first)};
		return pprint_impl<Line, DefaultChar>(dev, offset, sdir, ::fast_io::freestanding::forward<Rest>(rest)...);
	}
}

template <bool SegLine, ::std::integral DefaultChar, typename Dev>
struct pprint_payload_slice_invoker
{
	Dev *dev_ptr;
	::fast_io::intfpos_t off;
	::fast_io::seekdir sdir;

	template <typename... PArgs>
	FAST_IO_GNU_ALWAYS_INLINE constexpr ::fast_io::intfpos_t
	operator()(PArgs &&...pargs) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return pprint_impl<SegLine, DefaultChar>(
			*dev_ptr, off, sdir, ::fast_io::freestanding::forward<PArgs>(pargs)...);
	}
};

template <bool Line, ::std::integral DefaultChar, ::std::size_t S, typename... Args, typename Dev, typename Tuple>
FAST_IO_GNU_ALWAYS_INLINE inline void
pprint_run_one_segment(Dev &dev, positioned_intfpos_pair &active, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	using plan_t = segmented_io::io_segment_plan<Args...>;
	constexpr auto seg{segmented_io::io_segment_plan_v<Args...>.segments[S]};
	constexpr bool seg_line{Line && (S + 1u == plan_t::segment_count)};
	if constexpr (seg.has_anchor)
	{
		active = advance_pprint_endpoint_pair(dev, active, segmented_io::forward_tuple_elem<seg.anchor_idx>(tup));
	}
	active.off = segmented_io::invoke_payload_slice<seg.payload_begin, seg.payload_len>(
		pprint_payload_slice_invoker<seg_line, DefaultChar, ::std::remove_reference_t<Dev>>{
			__builtin_addressof(dev), active.off, active.sdir},
		tup);
}

template <bool Line, ::std::integral DefaultChar, typename... Args, typename Dev, typename Tuple, ::std::size_t... S>
FAST_IO_GNU_ALWAYS_INLINE inline void
pprint_run_all_segments(::std::index_sequence<S...>, Dev &dev, positioned_intfpos_pair &active, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	(pprint_run_one_segment<Line, DefaultChar, S, Args...>(dev, active, tup), ...);
}

template <bool Line, ::std::integral DefaultChar, typename Dev, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t
pprint_segmented_dispatch(Dev &dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (!pack_has_io_coordinate_v<Args...>)
	{
		auto const [offset, sdir]{pin_pprint_endpoint_pair(dev, ::fast_io::mnp::dev_cur(0))};
		return pprint_impl<Line, DefaultChar>(dev, offset, sdir, ::fast_io::freestanding::forward<Args>(args)...);
	}
	else if constexpr (pack_starts_with_io_coordinate_v<Args...> && !pack_has_mid_io_coordinate_v<Args...>)
	{
		return pprint_single_anchor_dispatch<Line, DefaultChar>(dev, ::fast_io::freestanding::forward<Args>(args)...);
	}
	else
	{
		using plan_t = segmented_io::io_segment_plan<Args...>;
		auto tup{::fast_io::containers::forward_as_tuple(::fast_io::freestanding::forward<Args>(args)...)};
		positioned_intfpos_pair active{};
		if constexpr (!segmented_io::io_segment_plan_v<Args...>.segments[0].has_anchor)
		{
			active = pin_pprint_endpoint_pair(dev, ::fast_io::mnp::dev_cur(0));
		}
		else
		{
			using first_t = ::fast_io::containers::details::pack_indexing_t_<0u, Args &&...>;
			if constexpr (::fast_io::task_cur_coordinate<::std::remove_cvref_t<first_t>>)
			{
				active = pin_pprint_endpoint_pair(dev, ::fast_io::mnp::dev_cur(0));
			}
		}
		pprint_run_all_segments<Line, DefaultChar, Args...>(
			::std::make_index_sequence<plan_t::segment_count>{}, dev, active, tup);
		return active.off;
	}
}

template <::std::integral DefaultChar, typename Dev, typename First, typename... Rest>
FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t
pscan_single_anchor_dispatch(Dev &dev, First &&first, Rest &&...rest) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::task_cur_coordinate<First>)
	{
		auto const base_pair{pin_pscan_endpoint_pair(dev, ::fast_io::mnp::dev_cur(0))};
		auto const [offset, sdir]{advance_pscan_endpoint_pair(dev, base_pair, first)};
		return pscan_segment_impl<DefaultChar>(dev, offset, sdir, ::fast_io::freestanding::forward<Rest>(rest)...);
	}
	else
	{
		auto const [offset, sdir]{pin_pscan_endpoint_pair(dev, first)};
		return pscan_segment_impl<DefaultChar>(dev, offset, sdir, ::fast_io::freestanding::forward<Rest>(rest)...);
	}
}

template <::std::integral DefaultChar, typename Dev>
struct pscan_payload_slice_invoker
{
	Dev *dev_ptr;
	::fast_io::intfpos_t off;
	::fast_io::seekdir sdir;

	template <typename... PArgs>
	FAST_IO_GNU_ALWAYS_INLINE constexpr ::fast_io::intfpos_t
	operator()(PArgs &&...pargs) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return pscan_segment_impl<DefaultChar>(
			*dev_ptr, off, sdir, ::fast_io::freestanding::forward<PArgs>(pargs)...);
	}
};

template <::std::integral DefaultChar, ::std::size_t S, typename... Args, typename Dev, typename Tuple>
FAST_IO_GNU_ALWAYS_INLINE inline void
pscan_run_one_segment(Dev &dev, positioned_intfpos_pair &active, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr auto seg{segmented_io::io_segment_plan_v<Args...>.segments[S]};
	if constexpr (seg.has_anchor)
	{
		active = advance_pscan_endpoint_pair(dev, active, segmented_io::forward_tuple_elem<seg.anchor_idx>(tup));
	}
	active.off = segmented_io::invoke_payload_slice<seg.payload_begin, seg.payload_len>(
		pscan_payload_slice_invoker<DefaultChar, ::std::remove_reference_t<Dev>>{
			__builtin_addressof(dev), active.off, active.sdir},
		tup);
}

template <::std::integral DefaultChar, typename... Args, typename Dev, typename Tuple, ::std::size_t... S>
FAST_IO_GNU_ALWAYS_INLINE inline void
pscan_run_all_segments(::std::index_sequence<S...>, Dev &dev, positioned_intfpos_pair &active, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	(pscan_run_one_segment<DefaultChar, S, Args...>(dev, active, tup), ...);
}

template <::std::integral DefaultChar, typename Dev, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t
pscan_segmented_dispatch(Dev &dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (!pack_has_io_coordinate_v<Args...>)
	{
		auto const [offset, sdir]{pin_pscan_endpoint_pair(dev, ::fast_io::mnp::dev_cur(0))};
		return pscan_segment_impl<DefaultChar>(dev, offset, sdir, ::fast_io::freestanding::forward<Args>(args)...);
	}
	else if constexpr (pack_starts_with_io_coordinate_v<Args...> && !pack_has_mid_io_coordinate_v<Args...>)
	{
		return pscan_single_anchor_dispatch<DefaultChar>(dev, ::fast_io::freestanding::forward<Args>(args)...);
	}
	else
	{
		using plan_t = segmented_io::io_segment_plan<Args...>;
		auto tup{::fast_io::containers::forward_as_tuple(::fast_io::freestanding::forward<Args>(args)...)};
		positioned_intfpos_pair active{};
		if constexpr (!segmented_io::io_segment_plan_v<Args...>.segments[0].has_anchor)
		{
			active = pin_pscan_endpoint_pair(dev, ::fast_io::mnp::dev_cur(0));
		}
		else
		{
			using first_t = ::fast_io::containers::details::pack_indexing_t_<0u, Args &&...>;
			if constexpr (::fast_io::task_cur_coordinate<::std::remove_cvref_t<first_t>>)
			{
				active = pin_pscan_endpoint_pair(dev, ::fast_io::mnp::dev_cur(0));
			}
		}
		pscan_run_all_segments<DefaultChar, Args...>(
			::std::make_index_sequence<plan_t::segment_count>{}, dev, active, tup);
		return active.off;
	}
}

} // namespace details

inline namespace io
{

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(details::sync_only_intent<Dev, Args...> && details::sync_pprint_endpoint<Dev> &&
			 !details::pack_has_loose_seekdir_anchor_v<Args...>)
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 21 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline ::fast_io::intfpos_t pprint(Dev &&dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::pprint_segmented_dispatch<false, DefaultChar>(
		dev, ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(details::sync_only_intent<Dev, Args...> && details::sync_pprint_endpoint<Dev> &&
			 details::pack_has_loose_seekdir_anchor_v<Args...>)
inline void pprint(Dev &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pprint error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(details::sync_only_intent<Dev, Args...> && details::sync_pprint_endpoint<Dev> &&
			 !details::pack_has_loose_seekdir_anchor_v<Args...>)
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 21 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline ::fast_io::intfpos_t pprintln(Dev &&dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::pprint_segmented_dispatch<true, DefaultChar>(
		dev, ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(details::sync_only_intent<Dev, Args...> && details::sync_pprint_endpoint<Dev> &&
			 details::pack_has_loose_seekdir_anchor_v<Args...>)
inline void pprintln(Dev &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pprintln error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(details::sync_only_intent<Dev, Args...> && details::sync_pscan_endpoint<Dev> &&
			 !details::pack_has_loose_seekdir_anchor_v<Args...>)
inline ::fast_io::intfpos_t pscan(Dev &&dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::pscan_segmented_dispatch<DefaultChar>(
		dev, ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(details::sync_only_intent<Dev, Args...> && details::sync_pscan_endpoint<Dev> &&
			 details::pack_has_loose_seekdir_anchor_v<Args...>)
inline void pscan(Dev &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pscan error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");

} // namespace io

namespace operations
{

template <details::sync_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
inline ::fast_io::intfpos_t pfill(Dev &&dev, Pos pos, ::std::size_t byte_count,
								  ::std::byte value = ::std::byte{}) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{details::pin_positioned_device_pair<true>(dev, pos)};
	::fast_io::intfpos_t const final_off{details::positioned_offset_step_add(offset, sdir, byte_count)};
	if (byte_count == 0u)
	{
		return final_off;
	}
	int const bval{static_cast<int>(::std::to_integer<unsigned char>(value))};
	if (byte_count <= 256u)
	{
		::std::byte small_buf[256u];
		::fast_io::details::my_memset(small_buf, bval, sizeof(small_buf));
		details::p_write_all_bytes_norm(dev, small_buf, small_buf + byte_count, offset, sdir);
		return final_off;
	}
	constexpr ::std::size_t chunk_sz{4096u};
	::std::byte fill_buf[chunk_sz];
	::fast_io::details::my_memset(fill_buf, bval, sizeof(fill_buf));
	::fast_io::intfpos_t cur_off{offset};
	::std::size_t rem{byte_count};
	while (rem != 0u)
	{
		::std::size_t const step{rem < chunk_sz ? rem : chunk_sz};
		details::p_write_all_bytes_norm(dev, fill_buf, fill_buf + step, cur_off, sdir);
		cur_off = details::positioned_offset_step_add(cur_off, sdir, step);
		rem -= step;
	}
	return final_off;
}

template <details::sync_only_pos_byte_out Dev, typename BadPos, typename... Rest>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void pfill(Dev &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pfill requires a single-argument positioned_coordinate anchor (mnp::beg, mnp::dev_cur, mnp::end, or fpos) immediately after the device.");

template <details::sync_only_pos_byte_in InDev, ::fast_io::positioned_coordinate InPos,
		  details::sync_only_pos_byte_out OutDev, ::fast_io::positioned_coordinate OutPos, typename Engine>
	requires(::fast_io::bounded_transcoder<::std::remove_cvref_t<Engine>>)
inline positioned_transcode_result
ptranscode(InDev &&in, InPos in_pos, ::std::size_t in_bytes,
		   OutDev &&out, OutPos out_pos, Engine &&engine) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [in_offset, in_sdir]{details::pin_positioned_device_pair<false>(in, in_pos)};
	::fast_io::intfpos_t const end_in{details::positioned_offset_step_add(in_offset, in_sdir, in_bytes)};
	auto const [out_offset, out_sdir]{details::pin_positioned_device_pair<true>(out, out_pos)};
	auto eng{::fast_io::freestanding::forward<Engine>(engine)};
	::fast_io::intfpos_t cur_in{in_offset};
	::fast_io::intfpos_t cur_out{out_offset};
	::std::size_t written_total{};

	auto emit = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
		::std::size_t const n{static_cast<::std::size_t>(l - f)};
		if (n != 0u)
		{
			::fast_io::intfpos_t const next_out{details::positioned_offset_step_add(cur_out, out_sdir, n)};
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmaybe-uninitialized"
#endif
			details::p_write_all_bytes_norm(out, f, l, cur_out, out_sdir);
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
			cur_out = next_out;
			written_total += n;
		}
	};

	using from_u = typename ::std::remove_cvref_t<decltype(eng)>::from_value_type;
	details::drive_sync_chunked_transcode<from_u>(
		eng, in_bytes,
		[&](::std::byte *dst, ::std::size_t want) FAST_IO_HERBCEPTIONS_THROWS -> ::std::size_t {
			::std::byte *got_end{details::p_read_some_bytes_norm(in, dst, dst + want, cur_in, in_sdir)};
			::std::size_t const got{static_cast<::std::size_t>(got_end - dst)};
			cur_in = details::positioned_offset_step_add(cur_in, in_sdir, got);
			return got;
		},
		emit);
	return {in_bytes, written_total, end_in, cur_out};
}

template <details::sync_only_pos_byte_in InDev, typename BadInPos, typename... Rest>
	requires(!::fast_io::positioned_coordinate<BadInPos>)
inline void ptranscode(InDev &&, BadInPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::ptranscode requires single-argument positioned_coordinate anchors (mnp::beg, mnp::dev_cur, mnp::end, or fpos) for both source and destination.");

template <details::sync_only_pos_byte_in InDev, ::fast_io::positioned_coordinate InPos,
		  details::sync_only_pos_byte_out OutDev, typename BadOutPos, typename... Rest>
	requires(!::fast_io::positioned_coordinate<BadOutPos>)
inline void ptranscode(InDev &&, InPos, ::std::size_t, OutDev &&, BadOutPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::ptranscode requires single-argument positioned_coordinate anchors (mnp::beg, mnp::dev_cur, mnp::end, or fpos) for both source and destination.");

// ---- Bounded Region primitives & operations (`R`) ----

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::std::byte *
rread_some_bytes(Reg &&reg, Pos pos, ::std::byte *first,
				 ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	return details::r_read_some_bytes_impl(reg, offset, first, last);
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::std::size_t
rread_some_bytes(Reg &&reg, Pos pos, void *dst, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	return details::r_read_some_bytes_n_impl(reg, offset, static_cast<::std::byte *>(dst), bytes);
}

template <details::sync_only_reg_in Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rread_some_bytes(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rread_some_bytes requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region; mnp::dev_cur and mnp::task_cur are not valid in operations::r*.");

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
inline constexpr void rread_all_bytes(Reg &&reg, Pos pos, ::std::byte *first,
									  ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	details::r_read_all_bytes_impl(reg, offset, first, last);
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
inline constexpr void rread_all_bytes(Reg &&reg, Pos pos, void *dst, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	details::r_read_all_bytes_n_impl(reg, offset, static_cast<::std::byte *>(dst), bytes);
}

template <details::sync_only_reg_in Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rread_all_bytes(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rread_all_bytes requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region; mnp::dev_cur and mnp::task_cur are not valid in operations::r*.");

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
[[nodiscard]] inline constexpr Elem *
rread_some(Reg &&reg, Pos pos, Elem *first, Elem *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	::std::size_t const req_elems{static_cast<::std::size_t>(last - first)};
	::std::size_t req_bytes{};
	if (!details::region_checked_mul(req_elems, sizeof(Elem), req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	::std::size_t const avail_elems{(rsize - offset) / sizeof(Elem)};
	::std::size_t const clamped_elems{req_elems < avail_elems ? req_elems : avail_elems};
	if (clamped_elems == 0u)
	{
		return first;
	}
	if constexpr (::fast_io::contiguous_input_region<Reg>)
	{
		FAST_IO_IF_CONSTEVAL
		{
			auto const *raw_src{region_input_data_define(reg)};
			using src_elem = ::std::remove_const_t<::std::remove_pointer_t<decltype(raw_src)>>;
			if constexpr (::std::same_as<src_elem, Elem>)
			{
				if ((offset % sizeof(Elem)) == 0u)
				{
					::std::size_t const elem_off{offset / sizeof(Elem)};
					for (::std::size_t i{}; i != clamped_elems; ++i)
					{
						first[i] = raw_src[elem_off + i];
					}
					return first + clamped_elems;
				}
			}
			else if constexpr (sizeof(src_elem) == 1u && sizeof(Elem) == 1u)
			{
				for (::std::size_t i{}; i != clamped_elems; ++i)
				{
					if constexpr (::std::same_as<src_elem, ::std::byte>)
					{
						first[i] = static_cast<Elem>(::std::to_integer<unsigned char>(raw_src[offset + i]));
					}
					else
					{
						first[i] = static_cast<Elem>(raw_src[offset + i]);
					}
				}
				return first + clamped_elems;
			}
		}
	}
	::std::size_t const nbytes{clamped_elems * sizeof(Elem)};
	auto *bfirst{reinterpret_cast<::std::byte *>(first)};
	auto *bend{details::r_read_some_bytes_impl(reg, offset, bfirst, bfirst + nbytes)};
	return first + static_cast<::std::size_t>(bend - bfirst) / sizeof(Elem);
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
[[nodiscard]] inline constexpr ::std::size_t
rread_some(Reg &&reg, Pos pos, Elem *dst, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	if (count != 0u && dst == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	::std::size_t req_bytes{};
	if (!details::region_checked_mul(count, sizeof(Elem), req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	::std::size_t const avail_elems{(rsize - offset) / sizeof(Elem)};
	::std::size_t const clamped_elems{count < avail_elems ? count : avail_elems};
	if (clamped_elems == 0u)
	{
		return 0u;
	}
	if (!details::region_pointer_add_valid(dst, clamped_elems)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if constexpr (::fast_io::contiguous_input_region<Reg>)
	{
		FAST_IO_IF_CONSTEVAL
		{
			return static_cast<::std::size_t>(
				::fast_io::operations::rread_some(reg, ::fast_io::mnp::beg(offset), dst, dst + clamped_elems) - dst);
		}
	}
	return details::r_read_some_bytes_n_impl(reg, offset, reinterpret_cast<::std::byte *>(dst),
											 clamped_elems * sizeof(Elem)) /
		   sizeof(Elem);
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::std::size_t
rread_some(Reg &&reg, Pos pos, void *dst, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::operations::rread_some_bytes(reg, pos, dst, bytes);
}

template <details::sync_only_reg_in Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rread_some(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rread_some requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region; mnp::dev_cur and mnp::task_cur are not valid in operations::r*.");

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
inline constexpr void rread_all(Reg &&reg, Pos pos, Elem *first, Elem *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	::std::size_t const req_elems{static_cast<::std::size_t>(last - first)};
	::std::size_t req_bytes{};
	if (!details::region_checked_mul(req_elems, sizeof(Elem), req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if (!details::region_range_valid(rsize, offset, req_bytes)) [[unlikely]]
	{
		details::raise_region_eof();
	}
	if (req_elems == 0u)
	{
		return;
	}
	if constexpr (::fast_io::contiguous_input_region<Reg>)
	{
		FAST_IO_IF_CONSTEVAL
		{
			auto const *raw_src{region_input_data_define(reg)};
			using src_elem = ::std::remove_const_t<::std::remove_pointer_t<decltype(raw_src)>>;
			if constexpr (::std::same_as<src_elem, Elem>)
			{
				if ((offset % sizeof(Elem)) == 0u)
				{
					::std::size_t const elem_off{offset / sizeof(Elem)};
					for (::std::size_t i{}; i != req_elems; ++i)
					{
						first[i] = raw_src[elem_off + i];
					}
					return;
				}
			}
			else if constexpr (sizeof(src_elem) == 1u && sizeof(Elem) == 1u)
			{
				for (::std::size_t i{}; i != req_elems; ++i)
				{
					if constexpr (::std::same_as<src_elem, ::std::byte>)
					{
						first[i] = static_cast<Elem>(::std::to_integer<unsigned char>(raw_src[offset + i]));
					}
					else
					{
						first[i] = static_cast<Elem>(raw_src[offset + i]);
					}
				}
				return;
			}
		}
	}
	auto *bfirst{reinterpret_cast<::std::byte *>(first)};
	details::r_read_all_bytes_impl(reg, offset, bfirst, bfirst + req_bytes);
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
inline constexpr void rread_all(Reg &&reg, Pos pos, Elem *dst, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	if (count != 0u && dst == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	::std::size_t req_bytes{};
	if (!details::region_checked_mul(count, sizeof(Elem), req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if constexpr (::fast_io::contiguous_input_region<Reg>)
	{
		FAST_IO_IF_CONSTEVAL
		{
			if (!details::region_pointer_add_valid(dst, count)) [[unlikely]]
			{
				details::raise_region_overflow();
			}
			::fast_io::operations::rread_all(reg, ::fast_io::mnp::beg(offset), dst, dst + count);
			return;
		}
	}
	details::r_read_all_bytes_n_impl(reg, offset, reinterpret_cast<::std::byte *>(dst), req_bytes);
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
inline constexpr void rread_all(Reg &&reg, Pos pos, void *dst, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::rread_all_bytes(reg, pos, dst, bytes);
}

template <details::sync_only_reg_in Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rread_all(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rread_all requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region; mnp::dev_cur and mnp::task_cur are not valid in operations::r*.");

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
[[nodiscard]] inline constexpr ::fast_io::containers::span<Elem>
rread_some_span(Reg &&reg, Pos pos, ::fast_io::containers::span<Elem> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *first{sp.data()};
	return ::fast_io::containers::span<Elem>(
		first, ::fast_io::operations::rread_some(::fast_io::freestanding::forward<Reg>(reg), pos, first, first + sp.size()));
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
inline constexpr void rread_all_span(Reg &&reg, Pos pos, ::fast_io::containers::span<Elem> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *first{sp.data()};
	::fast_io::operations::rread_all(::fast_io::freestanding::forward<Reg>(reg), pos, first, first + sp.size());
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::fast_io::containers::span<::std::byte>
rread_some_bytes_span(Reg &&reg, Pos pos, ::fast_io::containers::span<::std::byte> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *first{sp.data()};
	return ::fast_io::containers::span<::std::byte>(
		first, ::fast_io::operations::rread_some_bytes(::fast_io::freestanding::forward<Reg>(reg), pos, first, first + sp.size()));
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
inline constexpr void rread_all_bytes_span(Reg &&reg, Pos pos, ::fast_io::containers::span<::std::byte> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *first{sp.data()};
	::fast_io::operations::rread_all_bytes(::fast_io::freestanding::forward<Reg>(reg), pos, first, first + sp.size());
}

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::fast_io::io_scatter_status_t
scatter_rread_some_bytes(Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters,
						 ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	if (n == 0u)
	{
		return {};
	}
	if (scatters == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if constexpr (!contiguous_input_region<Reg> &&
				  requires { region_scatter_read_some_bytes_define(reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, scatters, n); })
	{
		return region_scatter_read_some_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, scatters, n);
	}
	else
	{
		::std::size_t cur_off{offset};
		::std::size_t i{};
		for (; i != n; ++i)
		{
			::std::size_t const item_len{scatters[i].len};
			if (item_len == 0u)
			{
				continue;
			}
			::std::size_t const avail{rsize - cur_off};
			if (avail == 0u)
			{
				return {i, 0u};
			}
			auto *dst_p{static_cast<::std::byte *>(const_cast<void *>(scatters[i].base))};
			::std::size_t const take{item_len < avail ? item_len : avail};
			auto *end_p{details::r_read_some_bytes_impl(reg, cur_off, dst_p, dst_p + take)};
			::std::size_t const got{static_cast<::std::size_t>(end_p - dst_p)};
			cur_off += got;
			if (got < item_len)
			{
				return {i, got};
			}
		}
		return {i, 0u};
	}
}

template <details::sync_only_reg_in Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void scatter_rread_some_bytes(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_rread_some_bytes requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region.");

template <details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos>
inline constexpr void scatter_rread_all_bytes(Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters,
											  ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	::std::size_t total_bytes{};
	if (!details::region_checked_scatter_total(scatters, n, 1u, total_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if (!details::region_range_valid(rsize, offset, total_bytes)) [[unlikely]]
	{
		details::raise_region_eof();
	}
	if (total_bytes == 0u)
	{
		return;
	}
	if constexpr (contiguous_input_region<Reg>)
	{
		::std::byte const *src_base{details::region_as_byte_cptr(region_input_data_define(reg))};
		::std::size_t cur_off{offset};
		for (::std::size_t i{}; i != n; ++i)
		{
			::std::size_t const len{scatters[i].len};
			if (len != 0u)
			{
				auto *dst_p{static_cast<::std::byte *>(const_cast<void *>(scatters[i].base))};
				details::region_copy_bytes_checked(src_base + cur_off, len, dst_p);
				cur_off += len;
			}
		}
	}
	else if constexpr (vectored_region_input_device<Reg>)
	{
		details::advance_vectored_scatter_all_loop<true, 1024u>(
			scatters, n, offset,
			[](::std::size_t c, ::std::size_t d) noexcept { return c + d; },
			[&](::fast_io::io_scatter_t const *scs, ::std::size_t cnt, ::std::size_t c) {
				return region_scatter_read_some_bytes_define(
					reg, static_cast<::fast_io::intfpos_t>(c), ::fast_io::seekdir::beg, scs, cnt);
			},
			[&](void const *base, ::std::size_t off_in, ::std::size_t rem_len, ::std::size_t c) {
				auto *rem_p{static_cast<::std::byte *>(const_cast<void *>(base)) + off_in};
				details::r_read_all_bytes_impl(reg, c, rem_p, rem_p + rem_len);
			});
	}
	else
	{
		::std::size_t cur_off{offset};
		for (::std::size_t i{}; i != n; ++i)
		{
			if (scatters[i].len != 0u)
			{
				auto *dst_p{static_cast<::std::byte *>(const_cast<void *>(scatters[i].base))};
				details::r_read_all_bytes_impl(reg, cur_off, dst_p, dst_p + scatters[i].len);
				cur_off += scatters[i].len;
			}
		}
	}
}

template <details::sync_only_reg_in Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void scatter_rread_all_bytes(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_rread_all_bytes requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region.");

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::std::byte const *
rwrite_some_bytes(Reg &&reg, Pos pos, ::std::byte const *first,
				  ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	return details::r_write_some_bytes_impl(reg, offset, first, last);
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::std::size_t
rwrite_some_bytes(Reg &&reg, Pos pos, void const *src, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	return details::r_write_some_bytes_n_impl(reg, offset, static_cast<::std::byte const *>(src), bytes);
}

template <details::sync_only_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rwrite_some_bytes(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rwrite_some_bytes requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region; mnp::dev_cur and mnp::task_cur are not valid in operations::r*.");

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
inline constexpr void rwrite_all_bytes(Reg &&reg, Pos pos, ::std::byte const *first,
									   ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	details::r_write_all_bytes_impl(reg, offset, first, last);
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
inline constexpr void rwrite_all_bytes(Reg &&reg, Pos pos, void const *src,
									   ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	details::r_write_all_bytes_n_impl(reg, offset, static_cast<::std::byte const *>(src), bytes);
}

template <details::sync_only_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rwrite_all_bytes(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rwrite_all_bytes requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region; mnp::dev_cur and mnp::task_cur are not valid in operations::r*.");

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
[[nodiscard]] inline constexpr Elem const *
rwrite_some(Reg &&reg, Pos pos, Elem const *first, Elem const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	::std::size_t const req_elems{static_cast<::std::size_t>(last - first)};
	::std::size_t req_bytes{};
	if (!details::region_checked_mul(req_elems, sizeof(Elem), req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	::std::size_t const avail_elems{(rsize - offset) / sizeof(Elem)};
	::std::size_t const clamped_elems{req_elems < avail_elems ? req_elems : avail_elems};
	if (clamped_elems == 0u)
	{
		return first;
	}
	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		FAST_IO_IF_CONSTEVAL
		{
			auto *raw_dst{region_output_data_define(reg)};
			using dst_elem = ::std::remove_pointer_t<decltype(raw_dst)>;
			if constexpr (::std::same_as<dst_elem, Elem>)
			{
				if ((offset % sizeof(Elem)) == 0u)
				{
					::std::size_t const elem_off{offset / sizeof(Elem)};
					for (::std::size_t i{}; i != clamped_elems; ++i)
					{
						raw_dst[elem_off + i] = first[i];
					}
					return first + clamped_elems;
				}
			}
			else if constexpr (sizeof(dst_elem) == 1u && sizeof(Elem) == 1u)
			{
				for (::std::size_t i{}; i != clamped_elems; ++i)
				{
					if constexpr (::std::same_as<dst_elem, ::std::byte>)
					{
						raw_dst[offset + i] = static_cast<::std::byte>(static_cast<unsigned char>(first[i]));
					}
					else
					{
						raw_dst[offset + i] = static_cast<dst_elem>(first[i]);
					}
				}
				return first + clamped_elems;
			}
		}
	}
	::std::size_t const nbytes{clamped_elems * sizeof(Elem)};
	auto const *bfirst{reinterpret_cast<::std::byte const *>(first)};
	auto const *bend{details::r_write_some_bytes_impl(reg, offset, bfirst, bfirst + nbytes)};
	return first + static_cast<::std::size_t>(bend - bfirst) / sizeof(Elem);
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
[[nodiscard]] inline constexpr ::std::size_t
rwrite_some(Reg &&reg, Pos pos, Elem const *src, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	if (count != 0u && src == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	::std::size_t req_bytes{};
	if (!details::region_checked_mul(count, sizeof(Elem), req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	::std::size_t const avail_elems{(rsize - offset) / sizeof(Elem)};
	::std::size_t const clamped_elems{count < avail_elems ? count : avail_elems};
	if (clamped_elems == 0u)
	{
		return 0u;
	}
	if (!details::region_pointer_add_valid(src, clamped_elems)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		FAST_IO_IF_CONSTEVAL
		{
			return static_cast<::std::size_t>(
				::fast_io::operations::rwrite_some(reg, ::fast_io::mnp::beg(offset), src, src + clamped_elems) - src);
		}
	}
	return details::r_write_some_bytes_n_impl(reg, offset, reinterpret_cast<::std::byte const *>(src),
											  clamped_elems * sizeof(Elem)) /
		   sizeof(Elem);
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::std::size_t
rwrite_some(Reg &&reg, Pos pos, void const *src, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::operations::rwrite_some_bytes(reg, pos, src, bytes);
}

template <details::sync_only_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rwrite_some(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rwrite_some requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region; mnp::dev_cur and mnp::task_cur are not valid in operations::r*.");

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
inline constexpr void rwrite_all(Reg &&reg, Pos pos, Elem const *first, Elem const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	::std::size_t const req_elems{static_cast<::std::size_t>(last - first)};
	::std::size_t req_bytes{};
	if (!details::region_checked_mul(req_elems, sizeof(Elem), req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if (!details::region_range_valid(rsize, offset, req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if (req_elems == 0u)
	{
		return;
	}
	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		FAST_IO_IF_CONSTEVAL
		{
			auto *raw_dst{region_output_data_define(reg)};
			using dst_elem = ::std::remove_pointer_t<decltype(raw_dst)>;
			if constexpr (::std::same_as<dst_elem, Elem>)
			{
				if ((offset % sizeof(Elem)) == 0u)
				{
					::std::size_t const elem_off{offset / sizeof(Elem)};
					for (::std::size_t i{}; i != req_elems; ++i)
					{
						raw_dst[elem_off + i] = first[i];
					}
					return;
				}
			}
			else if constexpr (sizeof(dst_elem) == 1u && sizeof(Elem) == 1u)
			{
				for (::std::size_t i{}; i != req_elems; ++i)
				{
					if constexpr (::std::same_as<dst_elem, ::std::byte>)
					{
						raw_dst[offset + i] = static_cast<::std::byte>(static_cast<unsigned char>(first[i]));
					}
					else
					{
						raw_dst[offset + i] = static_cast<dst_elem>(first[i]);
					}
				}
				return;
			}
		}
	}
	auto const *bfirst{reinterpret_cast<::std::byte const *>(first)};
	details::r_write_all_bytes_impl(reg, offset, bfirst, bfirst + req_bytes);
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
inline constexpr void rwrite_all(Reg &&reg, Pos pos, Elem const *src, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const offset{details::resolve_region_offset(region_size_define(reg), pos)};
	if (count != 0u && src == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	::std::size_t req_bytes{};
	if (!details::region_checked_mul(count, sizeof(Elem), req_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if constexpr (::fast_io::contiguous_output_region<Reg>)
	{
		FAST_IO_IF_CONSTEVAL
		{
			if (!details::region_pointer_add_valid(src, count)) [[unlikely]]
			{
				details::raise_region_overflow();
			}
			::fast_io::operations::rwrite_all(reg, ::fast_io::mnp::beg(offset), src, src + count);
			return;
		}
	}
	details::r_write_all_bytes_n_impl(reg, offset, reinterpret_cast<::std::byte const *>(src), req_bytes);
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
inline constexpr void rwrite_all(Reg &&reg, Pos pos, void const *src, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::operations::rwrite_all_bytes(reg, pos, src, bytes);
}

template <details::sync_only_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rwrite_all(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rwrite_all requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region; mnp::dev_cur and mnp::task_cur are not valid in operations::r*.");

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
[[nodiscard]] inline constexpr ::fast_io::containers::span<Elem const>
rwrite_some_span(Reg &&reg, Pos pos, ::fast_io::containers::span<Elem const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *first{sp.data()};
	return ::fast_io::containers::span<Elem const>(
		first, ::fast_io::operations::rwrite_some(::fast_io::freestanding::forward<Reg>(reg), pos, first, first + sp.size()));
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>
inline constexpr void rwrite_all_span(Reg &&reg, Pos pos, ::fast_io::containers::span<Elem const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *first{sp.data()};
	::fast_io::operations::rwrite_all(::fast_io::freestanding::forward<Reg>(reg), pos, first, first + sp.size());
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::fast_io::containers::span<::std::byte const>
rwrite_some_bytes_span(Reg &&reg, Pos pos, ::fast_io::containers::span<::std::byte const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *first{sp.data()};
	return ::fast_io::containers::span<::std::byte const>(
		first, ::fast_io::operations::rwrite_some_bytes(::fast_io::freestanding::forward<Reg>(reg), pos, first, first + sp.size()));
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
inline constexpr void rwrite_all_bytes_span(Reg &&reg, Pos pos, ::fast_io::containers::span<::std::byte const> sp) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *first{sp.data()};
	::fast_io::operations::rwrite_all_bytes(::fast_io::freestanding::forward<Reg>(reg), pos, first, first + sp.size());
}

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline constexpr ::fast_io::io_scatter_status_t
scatter_rwrite_some_bytes(Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters,
						  ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	if (n == 0u)
	{
		return {};
	}
	if (scatters == nullptr) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	if constexpr (!contiguous_output_region<Reg> &&
				  requires { region_scatter_write_some_bytes_define(reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, scatters, n); })
	{
		return region_scatter_write_some_bytes_define(
			reg, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, scatters, n);
	}
	else
	{
		::std::size_t cur_off{offset};
		::std::size_t i{};
		for (; i != n; ++i)
		{
			::std::size_t const item_len{scatters[i].len};
			if (item_len == 0u)
			{
				continue;
			}
			::std::size_t const avail{rsize - cur_off};
			if (avail == 0u)
			{
				return {i, 0u};
			}
			auto const *src_p{static_cast<::std::byte const *>(scatters[i].base)};
			::std::size_t const take{item_len < avail ? item_len : avail};
			auto const *end_p{details::r_write_some_bytes_impl(reg, cur_off, src_p, src_p + take)};
			::std::size_t const written{static_cast<::std::size_t>(end_p - src_p)};
			cur_off += written;
			if (written < item_len)
			{
				return {i, written};
			}
		}
		return {i, 0u};
	}
}

template <details::sync_only_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void scatter_rwrite_some_bytes(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_rwrite_some_bytes requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region.");

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
inline constexpr void scatter_rwrite_all_bytes(Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters,
											   ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	::std::size_t total_bytes{};
	if (!details::region_checked_scatter_total(scatters, n, 1u, total_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if (!details::region_range_valid(rsize, offset, total_bytes)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if (total_bytes == 0u)
	{
		return;
	}
	if constexpr (contiguous_output_region<Reg>)
	{
		::std::byte *dst_base{details::region_as_byte_ptr(region_output_data_define(reg))};
		::std::size_t cur_off{offset};
		for (::std::size_t i{}; i != n; ++i)
		{
			::std::size_t const len{scatters[i].len};
			if (len != 0u)
			{
				auto const *src_p{static_cast<::std::byte const *>(scatters[i].base)};
				details::region_copy_bytes_checked(src_p, len, dst_base + cur_off);
				cur_off += len;
			}
		}
	}
	else if constexpr (vectored_region_output_device<Reg>)
	{
		details::advance_vectored_scatter_all_loop<false, 1024u>(
			scatters, n, offset,
			[](::std::size_t c, ::std::size_t d) noexcept { return c + d; },
			[&](::fast_io::io_scatter_t const *scs, ::std::size_t cnt, ::std::size_t c) {
				return region_scatter_write_some_bytes_define(
					reg, static_cast<::fast_io::intfpos_t>(c), ::fast_io::seekdir::beg, scs, cnt);
			},
			[&](void const *base, ::std::size_t off_in, ::std::size_t rem_len, ::std::size_t c) {
				auto const *rem_p{static_cast<::std::byte const *>(base) + off_in};
				details::r_write_all_bytes_impl(reg, c, rem_p, rem_p + rem_len);
			});
	}
	else
	{
		::std::size_t cur_off{offset};
		for (::std::size_t i{}; i != n; ++i)
		{
			if (scatters[i].len != 0u)
			{
				auto const *src_p{static_cast<::std::byte const *>(scatters[i].base)};
				details::r_write_all_bytes_impl(reg, cur_off, src_p, src_p + scatters[i].len);
				cur_off += scatters[i].len;
			}
		}
	}
}

template <details::sync_only_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void scatter_rwrite_all_bytes(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::scatter_rwrite_all_bytes requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region.");

} // namespace operations

namespace details
{

template <typename... Args>
inline constexpr bool r_err_loose_seekdir_v = pack_has_loose_seekdir_anchor_v<Args...>;

template <typename... Args>
inline constexpr bool r_err_dev_cur_v =
	!r_err_loose_seekdir_v<Args...> && pack_has_dev_cur_coordinate_v<Args...>;

template <typename... Args>
inline constexpr bool r_err_initial_task_cur_v = false;

template <typename First, typename... Rest>
inline constexpr bool r_err_initial_task_cur_v<First, Rest...> =
	!r_err_loose_seekdir_v<First, Rest...> &&
	!r_err_dev_cur_v<First, Rest...> &&
	::fast_io::task_cur_coordinate<::std::remove_cvref_t<First>>;

template <typename... Args>
inline constexpr bool r_err_payload_before_anchor_v = false;

template <typename First, typename... Rest>
inline constexpr bool r_err_payload_before_anchor_v<First, Rest...> =
	!r_err_loose_seekdir_v<First, Rest...> &&
	!r_err_dev_cur_v<First, Rest...> &&
	!::fast_io::io_coordinate<::std::remove_cvref_t<First>> &&
	pack_has_io_coordinate_v<Rest...>;

template <typename... Args>
inline constexpr bool r_err_missing_anchor_v = true;

template <typename First, typename... Rest>
inline constexpr bool r_err_missing_anchor_v<First, Rest...> =
	!r_err_loose_seekdir_v<First, Rest...> &&
	!r_err_dev_cur_v<First, Rest...> &&
	!::fast_io::io_coordinate<::std::remove_cvref_t<First>> &&
	!pack_has_io_coordinate_v<Rest...>;

template <bool SegLine, ::std::integral DefaultChar, typename Reg>
struct rprint_payload_slice_invoker
{
	Reg *reg_ptr;
	::std::size_t off;

	template <typename... PArgs>
	FAST_IO_GNU_ALWAYS_INLINE constexpr ::std::size_t
	operator()(PArgs &&...pargs) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return rprint_region_impl<SegLine, DefaultChar>(
			*reg_ptr, off, ::fast_io::freestanding::forward<PArgs>(pargs)...);
	}
};

template <bool Line, ::std::integral DefaultChar, ::std::size_t S, typename... AllArgs, typename Reg, typename Tuple>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
rprint_run_one_segment(Reg &reg, ::std::size_t &cur_off, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	using plan_t = segmented_io::io_segment_plan<AllArgs...>;
	constexpr auto seg{segmented_io::io_segment_plan_v<AllArgs...>.segments[S]};
	constexpr bool seg_line{Line && (S + 1u == plan_t::segment_count)};
	if constexpr (S == 0u)
	{
		cur_off = resolve_rprint_endpoint_offset(
			reg, segmented_io::forward_tuple_elem<seg.anchor_idx>(tup));
	}
	else
	{
		cur_off = resolve_rprint_endpoint_mid_offset(
			reg, cur_off, segmented_io::forward_tuple_elem<seg.anchor_idx>(tup));
	}
	cur_off = segmented_io::invoke_payload_slice<seg.payload_begin, seg.payload_len>(
		rprint_payload_slice_invoker<seg_line, DefaultChar, ::std::remove_reference_t<Reg>>{
			__builtin_addressof(reg), cur_off},
		tup);
}

template <bool Line, ::std::integral DefaultChar, typename... AllArgs, typename Reg, typename Tuple, ::std::size_t... S>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
rprint_run_all_segments(::std::index_sequence<S...>, Reg &reg, ::std::size_t &cur_off, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	(rprint_run_one_segment<Line, DefaultChar, S, AllArgs...>(reg, cur_off, tup), ...);
}

template <bool Line, ::std::integral DefaultChar, typename Reg, ::fast_io::region_coordinate Pos, typename... Rest>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
rprint_segmented_dispatch(Reg &reg, Pos &&pos, Rest &&...rest) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (!pack_has_io_coordinate_v<Rest...>)
	{
		::std::size_t const offset{resolve_rprint_endpoint_offset(reg, pos)};
		return rprint_region_impl<Line, DefaultChar>(reg, offset, ::fast_io::freestanding::forward<Rest>(rest)...);
	}
	else
	{
		using plan_t = segmented_io::io_segment_plan<Pos, Rest...>;
		auto tup{::fast_io::containers::forward_as_tuple(
			::fast_io::freestanding::forward<Pos>(pos),
			::fast_io::freestanding::forward<Rest>(rest)...)};
		::std::size_t cur_off{};
		rprint_run_all_segments<Line, DefaultChar, Pos, Rest...>(
			::std::make_index_sequence<plan_t::segment_count>{}, reg, cur_off, tup);
		return cur_off;
	}
}

} // namespace details

inline namespace io
{

template <::std::integral DefaultChar = char, typename Reg, ::fast_io::region_coordinate Pos, typename... Args>
	requires(details::sync_only_intent<Reg, Pos, Args...> && details::sync_rprint_endpoint<Reg> &&
			 !details::r_err_loose_seekdir_v<Pos, Args...> && !details::r_err_dev_cur_v<Pos, Args...>)
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 21 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr ::std::size_t rprint(Reg &&reg, Pos &&pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::rprint_segmented_dispatch<false, DefaultChar>(
		reg, ::fast_io::freestanding::forward<Pos>(pos), ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_loose_seekdir_v<Args...>)
inline constexpr void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::end(off), mnp::task_cur(off) (mid-call), or fpos(off, sdir).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_dev_cur_v<Args...>)
inline constexpr void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) for mid-call task-relative offsets.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_initial_task_cur_v<Args...>)
inline constexpr void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid mid-call after an initial position is established.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_payload_before_anchor_v<Args...>)
inline constexpr void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: I/O payload cannot appear before the initial region position anchor; place mnp::beg(off), mnp::end(off), or fpos(off, sdir) immediately after the region.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_missing_anchor_v<Args...>)
inline constexpr void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: bounded region I/O (R) requires a mandatory leading single-argument position anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)) immediately after the region.");

template <::std::integral DefaultChar = char, typename Reg, ::fast_io::region_coordinate Pos, typename... Args>
	requires(details::sync_only_intent<Reg, Pos, Args...> && details::sync_rprint_endpoint<Reg> &&
			 !details::r_err_loose_seekdir_v<Pos, Args...> && !details::r_err_dev_cur_v<Pos, Args...>)
#if (defined(__GNUC__) && !defined(__clang__) && 11 <= __GNUC__) || \
	(defined(__clang__) && 21 <= __clang_major__)
FAST_IO_GNU_ALWAYS_INLINE
#endif
	inline constexpr ::std::size_t rprintln(Reg &&reg, Pos &&pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::rprint_segmented_dispatch<true, DefaultChar>(
		reg, ::fast_io::freestanding::forward<Pos>(pos), ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_loose_seekdir_v<Args...>)
inline constexpr void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::end(off), mnp::task_cur(off) (mid-call), or fpos(off, sdir).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_dev_cur_v<Args...>)
inline constexpr void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) for mid-call task-relative offsets.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_initial_task_cur_v<Args...>)
inline constexpr void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid mid-call after an initial position is established.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_payload_before_anchor_v<Args...>)
inline constexpr void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: I/O payload cannot appear before the initial region position anchor; place mnp::beg(off), mnp::end(off), or fpos(off, sdir) immediately after the region.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(details::sync_only_intent<Reg, Args...> && details::sync_rprint_endpoint<Reg> &&
			 details::r_err_missing_anchor_v<Args...>)
inline constexpr void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: bounded region I/O (R) requires a mandatory leading single-argument position anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)) immediately after the region.");

} // namespace io

namespace details::region_swar_scan
{

[[nodiscard]] inline constexpr ::std::uint_least64_t load_le64_any_endian(char const *p) noexcept
{
	return ::fast_io::details::load_le<::std::uint_least64_t>(p);
}

[[nodiscard]] inline constexpr ::std::uint_least64_t fold_8_digits(::std::uint_least64_t sub) noexcept
{
	::std::uint_least64_t v{
		((sub & 0x00FF00FF00FF00FFULL) * 10ULL) + ((sub >> 8u) & 0x00FF00FF00FF00FFULL)};
	v = ((v & 0x0000FFFF0000FFFFULL) * 100ULL) + ((v >> 16u) & 0x0000FFFF0000FFFFULL);
	return ((v & 0xFFFFFFFFULL) * 10000ULL) + (v >> 32u);
}

inline constexpr ::std::uint_least64_t pow10_u64_tbl[9]{
	1ULL, 10ULL, 100ULL, 1000ULL, 10000ULL, 100000ULL, 1000000ULL, 10000000ULL, 100000000ULL};

template <::std::unsigned_integral U>
[[nodiscard]] inline constexpr ::std::size_t try_scan_one_u10(
	char const *base, ::std::size_t total, ::std::size_t pos, U &out_val) noexcept
{
	if (pos >= total) [[unlikely]]
	{
		return ~::std::size_t{};
	}
	if (static_cast<unsigned char>(static_cast<unsigned char>(base[pos]) - static_cast<unsigned char>('0')) > 9u)
	{
		while (pos < total)
		{
			unsigned char const c{static_cast<unsigned char>(base[pos])};
			if (c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\v' || c == '\f')
			{
				++pos;
			}
			else
			{
				break;
			}
		}
		if (pos >= total ||
			static_cast<unsigned char>(static_cast<unsigned char>(base[pos]) - static_cast<unsigned char>('0')) > 9u)
		{
			return ~::std::size_t{};
		}
	}
	U acc{};
	FAST_IO_IF_NOT_CONSTEVAL
	{
#if FAST_IO_HAS_BUILTIN(__builtin_ctzll) && \
	!(defined(__BIG_ENDIAN__) || (defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__))
		::std::size_t const rem{total - pos};
		if constexpr (sizeof(U) >= 4u)
		{
			if (rem >= 8u) [[likely]]
			{
				::std::uint_least64_t c0{};
				__builtin_memcpy(__builtin_addressof(c0), base + pos, 8u);
				::std::uint_least64_t const u0{c0 ^ 0x3030303030303030ULL};
				::std::uint_least64_t const bad0{
					(u0 | ((u0 & 0x0F0F0F0F0F0F0F0FULL) + 0x0606060606060606ULL)) & 0xF0F0F0F0F0F0F0F0ULL};
				if (bad0 != 0ULL)
				{
					unsigned const k0{static_cast<unsigned>(__builtin_ctzll(bad0)) >> 3u};
					out_val = static_cast<U>(fold_8_digits(u0 << ((8u - k0) * 8u)));
					return pos + k0;
				}
				if constexpr (sizeof(U) >= 8u)
				{
					::std::uint_least64_t const hi8{fold_8_digits(u0)};
					if (rem >= 16u) [[likely]]
					{
						::std::uint_least64_t c1{};
						__builtin_memcpy(__builtin_addressof(c1), base + pos + 8u, 8u);
						::std::uint_least64_t const u1{c1 ^ 0x3030303030303030ULL};
						::std::uint_least64_t const bad1{
							(u1 | ((u1 & 0x0F0F0F0F0F0F0F0FULL) + 0x0606060606060606ULL)) & 0xF0F0F0F0F0F0F0F0ULL};
						if (bad1 != 0ULL) [[likely]]
						{
							unsigned const k1{static_cast<unsigned>(__builtin_ctzll(bad1)) >> 3u};
							out_val = static_cast<U>(
								k1 == 0u ? hi8 : (hi8 * pow10_u64_tbl[k1] + fold_8_digits(u1 << ((8u - k1) * 8u))));
							return pos + 8u + k1;
						}
						acc = static_cast<U>(hi8 * 100000000ULL + fold_8_digits(u1));
						pos += 16u;
						::std::size_t const start_rem{pos};
						while (pos < total)
						{
							unsigned char const d{static_cast<unsigned char>(
								static_cast<unsigned char>(base[pos]) - static_cast<unsigned char>('0'))};
							if (d > 9u)
							{
								break;
							}
							if (pos - start_rem >= 3u) [[unlikely]]
							{
								return ~::std::size_t{};
							}
							acc = static_cast<U>(acc * 10u + d);
							++pos;
						}
						out_val = acc;
						return pos;
					}
					acc = static_cast<U>(hi8);
					pos += 8u;
					while (pos < total)
					{
						unsigned char const d{static_cast<unsigned char>(
							static_cast<unsigned char>(base[pos]) - static_cast<unsigned char>('0'))};
						if (d > 9u)
						{
							break;
						}
						acc = static_cast<U>(acc * 10u + d);
						++pos;
					}
					out_val = acc;
					return pos;
				}
			}
		}
#else
		if constexpr (sizeof(U) >= 8u)
		{
			if (total - pos >= 8u)
			{
				::std::uint_least64_t const chunk{load_le64_any_endian(base + pos)};
				::std::uint_least64_t const sub{chunk - 0x3030303030303030ULL};
				::std::uint_least64_t const hi{0x3939393939393939ULL - chunk};
				if (((sub | hi) & 0x8080808080808080ULL) == 0ULL)
				{
					acc = static_cast<U>(fold_8_digits(sub));
					pos += 8u;
					::std::size_t const start_rem{pos};
					while (pos < total)
					{
						unsigned char const d{static_cast<unsigned char>(
							static_cast<unsigned char>(base[pos]) - static_cast<unsigned char>('0'))};
						if (d > 9u)
						{
							break;
						}
						if (pos - start_rem >= 11u) [[unlikely]]
						{
							return ~::std::size_t{};
						}
						acc = static_cast<U>(acc * 10u + d);
						++pos;
					}
					out_val = acc;
					return pos;
				}
			}
		}
#endif
	}
	::std::size_t digits{};
	while (pos < total)
	{
		unsigned char const d{static_cast<unsigned char>(static_cast<unsigned char>(base[pos]) - static_cast<unsigned char>('0'))};
		if (d > 9u)
		{
			break;
		}
		++digits;
		if (digits > ::std::numeric_limits<U>::digits10) [[unlikely]]
		{
			return ~::std::size_t{};
		}
		acc = static_cast<U>(acc * 10u + d);
		++pos;
	}
	out_val = acc;
	return pos;
}

template <typename... Args>
concept swar_scannable_unsigned_pack =
	(sizeof...(Args) >= 1u) &&
	((::std::is_lvalue_reference_v<Args> && !::std::is_const_v<::std::remove_reference_t<Args>> &&
	  ::std::unsigned_integral<::std::remove_cvref_t<Args>> &&
	  !::std::same_as<::std::remove_cvref_t<Args>, bool>) &&
	 ...);

template <typename T>
[[nodiscard]] inline constexpr bool step_swar_u10(char const *base, ::std::size_t total, ::std::size_t &cur, T &dst) noexcept
{
	::std::size_t const nxt{try_scan_one_u10(base, total, cur, dst)};
	if (nxt == ~::std::size_t{}) [[unlikely]]
	{
		return false;
	}
	cur = nxt;
	return true;
}

template <::std::integral DefaultChar, typename... TileArgs>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void rscan_swar_tile_cold(
	DefaultChar const *base, ::std::size_t rsize, ::std::size_t pad_bytes,
	::std::size_t &cur, TileArgs &...targs) FAST_IO_HERBCEPTIONS_THROWS
{
	DefaultChar const *const start_p{base + cur};
	::std::size_t const avail{rsize - cur};
	if (pad_bytes != 0u)
	{
		::fast_io::basic_padded_ibuffer_view<DefaultChar> view{start_p, start_p + avail, pad_bytes};
		::fast_io::operations::scan_explicit(view, targs...);
		cur += static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr);
		return;
	}
	::fast_io::basic_ibuffer_view<DefaultChar> view{start_p, start_p + avail};
	::fast_io::operations::scan_explicit(view, targs...);
	cur += static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr);
}

template <::std::integral DefaultChar, typename... TileArgs>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr void rscan_swar_tile16(
	DefaultChar const *base, char const *cbase, ::std::size_t rsize, ::std::size_t pad_bytes,
	::std::size_t &cur, TileArgs &...targs) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t try_cur{cur};
	::fast_io::containers::tuple<::std::remove_cvref_t<TileArgs>...> staged{};
	bool const ok{[&]<::std::size_t... I>(::std::index_sequence<I...>) constexpr noexcept -> bool {
		return (step_swar_u10(cbase, rsize, try_cur, ::fast_io::containers::get<I>(staged)) && ...);
	}(::std::make_index_sequence<sizeof...(TileArgs)>{})};
	if (ok) [[likely]]
	{
		[&]<::std::size_t... I>(::std::index_sequence<I...>) constexpr noexcept {
			((targs = ::fast_io::containers::get<I>(staged)), ...);
		}(::std::make_index_sequence<sizeof...(TileArgs)>{});
		cur = try_cur;
		return;
	}
	rscan_swar_tile_cold<DefaultChar>(base, rsize, pad_bytes, cur, targs...);
}

} // namespace details::region_swar_scan

namespace details
{

template <::std::integral DefaultChar, typename Reg, typename... Args>
inline constexpr ::std::size_t
rscan_segment_impl(Reg &reg, ::std::size_t const rsize, ::std::size_t const offset,
				   Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (sizeof...(Args) == 0u)
	{
		return offset;
	}
	else if constexpr (is_region_itranscoder_v<::std::remove_cvref_t<Reg>> ||
					   is_region_iotranscoder_v<::std::remove_cvref_t<Reg>>)
	{
		using clean_r = ::std::remove_cvref_t<Reg>;
		using pub_c = typename clean_r::input_char_type;
		auto &child{unwrap_nonstream_endpoint(reg.handle_storage.get())};
		auto &eng{itranscoder_engine_member(reg)};
		auto pull_src{make_itranscoder_pull_source<true>(
			child, static_cast<::fast_io::intfpos_t>(offset), rsize, ::fast_io::seekdir::beg)};
		itranscoder_window_reader<pub_c, true, decltype(pull_src), ::std::remove_cvref_t<decltype(eng)>> reader{
			::fast_io::freestanding::move(pull_src), eng, offset, rsize};
		::fast_io::operations::scan_explicit(reader, ::fast_io::freestanding::forward<Args>(args)...);
		return offset + static_cast<::std::size_t>(reader.decoded_consumed_bytes());
	}
	else if constexpr (contiguous_input_region<Reg>)
	{
		auto const *raw_base{region_input_data_define(reg)};
		using val_t = ::std::remove_const_t<::std::remove_pointer_t<decltype(raw_base)>>;
		::std::size_t const pad_bytes{::fast_io::region_input_padding(reg)};
		if constexpr (sizeof(DefaultChar) == 1u && ::std::same_as<val_t, char> && ::std::same_as<DefaultChar, char> &&
					  sizeof...(Args) > 16u &&
					  region_swar_scan::swar_scannable_unsigned_pack<Args...>)
		{
			::std::size_t cur{offset};
			::fast_io::details::pack_indexing::for_each_pack_tile16(
				[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &...targs) constexpr {
					region_swar_scan::rscan_swar_tile16<char>(
						raw_base, raw_base, rsize, pad_bytes, cur, targs...);
				},
				args...);
			return cur;
		}
		else
		{
			if constexpr (sizeof(DefaultChar) == 1u && (::std::same_as<val_t, DefaultChar> || ::std::same_as<val_t, ::std::byte>) &&
						  region_swar_scan::swar_scannable_unsigned_pack<Args...>)
			{
				FAST_IO_IF_NOT_CONSTEVAL
				{
					char const *cbase{reinterpret_cast<char const *>(raw_base)};
					::std::size_t cur{offset};
					if constexpr (sizeof...(Args) == 1u)
					{
						if ((region_swar_scan::step_swar_u10(cbase, rsize, cur, args) && ...)) [[likely]]
						{
							return cur;
						}
					}
					else if constexpr (sizeof...(Args) > 16u)
					{
						auto const *dbase{reinterpret_cast<DefaultChar const *>(raw_base)};
						::fast_io::details::pack_indexing::for_each_pack_tile16(
							[&]<bool IsLast, typename... TileArgs>(::std::bool_constant<IsLast>, TileArgs &...targs) {
								region_swar_scan::rscan_swar_tile16<DefaultChar>(
									dbase, cbase, rsize, pad_bytes, cur, targs...);
							},
							args...);
						return cur;
					}
					else
					{
						::fast_io::containers::tuple<::std::remove_cvref_t<Args>...> staged{};
						bool const ok{[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept {
							return (region_swar_scan::step_swar_u10(
										cbase, rsize, cur, ::fast_io::containers::get<I>(staged)) &&
									...);
						}(::std::make_index_sequence<sizeof...(Args)>{})};
						if (ok) [[likely]]
						{
							[&]<::std::size_t... I>(::std::index_sequence<I...>) noexcept {
								((args = ::fast_io::containers::get<I>(staged)), ...);
							}(::std::make_index_sequence<sizeof...(Args)>{});
							return cur;
						}
					}
				}
			}
			::std::size_t const avail_bytes{rsize - offset};
			if constexpr (::std::same_as<val_t, DefaultChar> && sizeof(DefaultChar) == 1u)
			{
				DefaultChar const *start_p{raw_base + offset};
				if (pad_bytes != 0u)
				{
					basic_padded_ibuffer_view<DefaultChar> view{start_p, start_p + avail_bytes, pad_bytes};
					::fast_io::operations::scan_explicit(view, ::fast_io::freestanding::forward<Args>(args)...);
					return offset + static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr);
				}
				basic_ibuffer_view<DefaultChar> view{start_p, start_p + avail_bytes};
				::fast_io::operations::scan_explicit(view, ::fast_io::freestanding::forward<Args>(args)...);
				return offset + static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr);
			}
			else
			{
				if constexpr (::std::same_as<val_t, ::std::byte> && sizeof(DefaultChar) == 1u)
				{
					FAST_IO_IF_NOT_CONSTEVAL
					{
						auto const *start_p{reinterpret_cast<DefaultChar const *>(raw_base + offset)};
						if (pad_bytes != 0u)
						{
							basic_padded_ibuffer_view<DefaultChar> view{start_p, start_p + avail_bytes, pad_bytes};
							::fast_io::operations::scan_explicit(view, ::fast_io::freestanding::forward<Args>(args)...);
							return offset + static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr);
						}
						basic_ibuffer_view<DefaultChar> view{start_p, start_p + avail_bytes};
						::fast_io::operations::scan_explicit(view, ::fast_io::freestanding::forward<Args>(args)...);
						return offset + static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr);
					}
				}
				using reg_t = ::std::remove_reference_t<decltype(reg)>;
				bounded_region_scan_stream<DefaultChar, reg_t> stream{reg, offset, rsize};
				::fast_io::operations::scan_explicit(stream, ::fast_io::freestanding::forward<Args>(args)...);
				return stream.exact_cursor_offset();
			}
		}
	}
	else
	{
		using reg_t = ::std::remove_reference_t<decltype(reg)>;
		bounded_region_scan_stream<DefaultChar, reg_t> stream{reg, offset, rsize};
		::fast_io::operations::scan_explicit(stream, ::fast_io::freestanding::forward<Args>(args)...);
		return stream.exact_cursor_offset();
	}
}

template <::std::integral DefaultChar, typename Reg>
struct rscan_payload_slice_invoker
{
	Reg *reg_ptr;
	::std::size_t rsize;
	::std::size_t off;

	template <typename... PArgs>
	FAST_IO_GNU_ALWAYS_INLINE constexpr ::std::size_t
	operator()(PArgs &&...pargs) const FAST_IO_HERBCEPTIONS_THROWS
	{
		return rscan_segment_impl<DefaultChar>(
			*reg_ptr, rsize, off, ::fast_io::freestanding::forward<PArgs>(pargs)...);
	}
};

template <::std::integral DefaultChar, ::std::size_t S, typename... AllArgs, typename Reg, typename Tuple>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
rscan_run_one_segment(Reg &reg, ::std::size_t rsize, ::std::size_t &cur_off, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr auto seg{segmented_io::io_segment_plan_v<AllArgs...>.segments[S]};
	if constexpr (S == 0u)
	{
		cur_off = resolve_region_offset(
			rsize, segmented_io::forward_tuple_elem<seg.anchor_idx>(tup));
	}
	else
	{
		cur_off = resolve_region_mid_offset(
			rsize, cur_off, segmented_io::forward_tuple_elem<seg.anchor_idx>(tup));
	}
	cur_off = segmented_io::invoke_payload_slice<seg.payload_begin, seg.payload_len>(
		rscan_payload_slice_invoker<DefaultChar, ::std::remove_reference_t<Reg>>{
			__builtin_addressof(reg), rsize, cur_off},
		tup);
}

template <::std::integral DefaultChar, typename... AllArgs, typename Reg, typename Tuple, ::std::size_t... S>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
rscan_run_all_segments(::std::index_sequence<S...>, Reg &reg, ::std::size_t rsize, ::std::size_t &cur_off, Tuple &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	(rscan_run_one_segment<DefaultChar, S, AllArgs...>(reg, rsize, cur_off, tup), ...);
}

template <::std::integral DefaultChar, typename Reg, ::fast_io::region_coordinate Pos, typename... Rest>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
rscan_segmented_dispatch(Reg &reg, Pos &&pos, Rest &&...rest) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	if constexpr (!pack_has_io_coordinate_v<Rest...>)
	{
		::std::size_t const offset{resolve_region_offset(rsize, pos)};
		return rscan_segment_impl<DefaultChar>(reg, rsize, offset, ::fast_io::freestanding::forward<Rest>(rest)...);
	}
	else
	{
		using plan_t = segmented_io::io_segment_plan<Pos, Rest...>;
		auto tup{::fast_io::containers::forward_as_tuple(
			::fast_io::freestanding::forward<Pos>(pos),
			::fast_io::freestanding::forward<Rest>(rest)...)};
		::std::size_t cur_off{};
		rscan_run_all_segments<DefaultChar, Pos, Rest...>(
			::std::make_index_sequence<plan_t::segment_count>{}, reg, rsize, cur_off, tup);
		return cur_off;
	}
}

} // namespace details

inline namespace io
{

template <::std::integral DefaultChar = char, details::sync_only_reg_in Reg, ::fast_io::region_coordinate Pos,
		  typename... Args>
	requires(details::sync_only_intent<Pos, Args...> &&
			 !details::r_err_loose_seekdir_v<Pos, Args...> && !details::r_err_dev_cur_v<Pos, Args...>)
inline constexpr ::std::size_t rscan(Reg &&reg, Pos &&pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::rscan_segmented_dispatch<DefaultChar>(
		reg, ::fast_io::freestanding::forward<Pos>(pos), ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, details::sync_only_reg_in Reg, typename... Args>
	requires(details::sync_only_intent<Args...> && details::r_err_loose_seekdir_v<Args...>)
inline constexpr void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::end(off), mnp::task_cur(off) (mid-call), or fpos(off, sdir).");

template <::std::integral DefaultChar = char, details::sync_only_reg_in Reg, typename... Args>
	requires(details::sync_only_intent<Args...> && details::r_err_dev_cur_v<Args...>)
inline constexpr void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) for mid-call task-relative offsets.");

template <::std::integral DefaultChar = char, details::sync_only_reg_in Reg, typename... Args>
	requires(details::sync_only_intent<Args...> && details::r_err_initial_task_cur_v<Args...>)
inline constexpr void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid mid-call after an initial position is established.");

template <::std::integral DefaultChar = char, details::sync_only_reg_in Reg, typename... Args>
	requires(details::sync_only_intent<Args...> && details::r_err_payload_before_anchor_v<Args...>)
inline constexpr void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: I/O payload cannot appear before the initial region position anchor; place mnp::beg(off), mnp::end(off), or fpos(off, sdir) immediately after the region.");

template <::std::integral DefaultChar = char, details::sync_only_reg_in Reg, typename... Args>
	requires(details::sync_only_intent<Args...> && details::r_err_missing_anchor_v<Args...>)
inline constexpr void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: bounded region I/O (R) requires a mandatory leading single-argument position anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)) immediately after the region.");

} // namespace io

namespace operations
{

template <details::sync_only_reg_out Reg, ::fast_io::region_coordinate Pos>
inline constexpr ::std::size_t rfill(Reg &&reg, Pos pos, ::std::size_t byte_count,
									 ::std::byte value = ::std::byte{}) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const rsize{region_size_define(reg)};
	::std::size_t const offset{details::resolve_region_offset(rsize, pos)};
	if (!details::region_range_valid(rsize, offset, byte_count)) [[unlikely]]
	{
		details::raise_region_overflow();
	}
	if (byte_count == 0u)
	{
		return offset;
	}
	if constexpr (contiguous_output_region<Reg>)
	{
		auto *raw_p{region_output_data_define(reg)};
		using elem_t = ::std::remove_pointer_t<decltype(raw_p)>;
		FAST_IO_IF_CONSTEVAL
		{
			if constexpr (sizeof(elem_t) == 1u)
			{
				unsigned char const bval{::std::to_integer<unsigned char>(value)};
				for (::std::size_t i{}; i != byte_count; ++i)
				{
					if constexpr (::std::same_as<elem_t, ::std::byte>)
					{
						raw_p[offset + i] = value;
					}
					else
					{
						raw_p[offset + i] = static_cast<elem_t>(bval);
					}
				}
				return offset + byte_count;
			}
		}
		::std::byte *dst{details::region_as_byte_ptr(raw_p) + offset};
		auto const pol{::fast_io::region_policy(reg)};
		if (!pol.shared_file_mapping && byte_count >= pol.non_temporal_store_threshold)
		{
			::fast_io::operations::isa_non_temporal_fill(dst, value, byte_count);
		}
		else
		{
			unsigned char const bval{::std::to_integer<unsigned char>(value)};
			::fast_io::details::my_memset(dst, static_cast<int>(bval), byte_count);
		}
	}
	else
	{
		int const bval{static_cast<int>(::std::to_integer<unsigned char>(value))};
		if (byte_count <= 256u)
		{
			::std::byte small_buf[256u]{};
			for (::std::size_t i{}; i != byte_count; ++i)
			{
				small_buf[i] = value;
			}
			details::r_write_all_bytes_impl(reg, offset, small_buf, small_buf + byte_count);
			return offset + byte_count;
		}
		constexpr ::std::size_t chunk_sz{4096u};
		::std::byte fill_buf[chunk_sz]{};
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != chunk_sz; ++i)
			{
				fill_buf[i] = value;
			}
		}
		else
		{
			::fast_io::details::my_memset(fill_buf, bval, sizeof(fill_buf));
		}
		::std::size_t cur_off{offset};
		::std::size_t rem{byte_count};
		while (rem != 0u)
		{
			::std::size_t const step{rem < chunk_sz ? rem : chunk_sz};
			details::r_write_all_bytes_impl(reg, cur_off, fill_buf, fill_buf + step);
			cur_off += step;
			rem -= step;
		}
	}
	return offset + byte_count;
}

template <details::sync_only_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline constexpr void rfill(Reg &&, BadPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rfill requires a single-argument region_coordinate anchor (mnp::beg, mnp::end, or fpos) immediately after the region.");

template <details::sync_only_reg_in InReg, ::fast_io::region_coordinate InPos,
		  details::sync_only_reg_out OutReg, ::fast_io::region_coordinate OutPos, typename Engine>
	requires(::fast_io::bounded_transcoder<::std::remove_cvref_t<Engine>>)
inline region_transcode_result
rtranscode(InReg &&in_reg, InPos in_pos, ::std::size_t in_bytes,
		   OutReg &&out_reg, OutPos out_pos, Engine &&engine) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_size{region_size_define(in_reg)};
	::std::size_t const out_size{region_size_define(out_reg)};
	::std::size_t const in_off{details::resolve_region_offset(in_size, in_pos)};
	::std::size_t const out_off{details::resolve_region_offset(out_size, out_pos)};
	if (!details::region_range_valid(in_size, in_off, in_bytes)) [[unlikely]]
	{
		details::raise_region_eof();
	}
	auto eng{::fast_io::freestanding::forward<Engine>(engine)};
	using eng_t = ::std::remove_cvref_t<decltype(eng)>;
	using from_u = typename eng_t::from_value_type;
	using to_u = typename eng_t::to_value_type;
	if ((in_bytes % sizeof(from_u)) != 0u) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	::std::size_t rem_out{out_size - out_off};

	// Zero-staging direct contiguous fast path (`in_ptr -> out_ptr` with 0 intermediate copies!)
	if constexpr (direct_transcodable_region_pair<InReg, OutReg, eng_t>)
	{
		FAST_IO_IF_NOT_CONSTEVAL
		{
			::std::byte const *in_p{details::region_as_byte_cptr(region_input_data_define(in_reg)) + in_off};
			::std::byte *out_p{details::region_as_byte_ptr(region_output_data_define(out_reg)) + out_off};
			::std::uintptr_t const in_addr{reinterpret_cast<::std::uintptr_t>(in_p)};
			::std::uintptr_t const out_addr{reinterpret_cast<::std::uintptr_t>(out_p)};
			bool const aligned{
				(in_addr % alignof(from_u)) == 0u &&
				(out_addr % alignof(to_u)) == 0u &&
				(sizeof(to_u) == 1u || (rem_out % sizeof(to_u)) == 0u)};
			bool const disjoint{
				in_bytes == 0u || rem_out == 0u ||
				(in_addr + in_bytes <= out_addr) || (out_addr + rem_out <= in_addr)};
			if (aligned && disjoint) [[likely]]
			{
				auto const *from_first{reinterpret_cast<from_u const *>(in_p)};
				auto const *from_last{from_first + (in_bytes / sizeof(from_u))};
				auto *to_first{reinterpret_cast<to_u *>(out_p)};
				auto *to_last{to_first + (rem_out / sizeof(to_u))};
				auto *to_cur{to_first};
				while (from_first != from_last)
				{
					auto const res{::fast_io::operations::transcode_process(eng, from_first, from_last, to_cur, to_last)};
					if (res.from_next == from_first && res.to_next == to_cur) [[unlikely]]
					{
						if (to_cur == to_last)
						{
							details::raise_region_overflow();
						}
						// A multi-unit output sequence may not fit the last few code units: stage just the tail.
						break;
					}
					from_first = res.from_next;
					to_cur = res.to_next;
					if (from_first != from_last && to_cur == to_last) [[unlikely]]
					{
						details::raise_region_overflow();
					}
				}
				if (from_first == from_last) [[likely]]
				{
					auto const fin{::fast_io::operations::transcode_finish(eng, to_cur, to_last)};
					to_cur = fin.to_next;
					if (fin.status == transcode_drain_status::complete) [[likely]]
					{
						::std::size_t const produced{static_cast<::std::size_t>(to_cur - to_first) * sizeof(to_u)};
						return {in_bytes, produced, in_off + in_bytes, out_off + produced};
					}
					if (to_cur == to_last) [[unlikely]]
					{
						details::raise_region_overflow();
					}
				}
				// Tail fallback when a multi-code-unit sequence hits near-capacity boundary:
				::std::size_t cur_out_tail{out_off + static_cast<::std::size_t>(to_cur - to_first) * sizeof(to_u)};
				::std::size_t rem_out_tail{out_size - cur_out_tail};
				::std::size_t written_tail{static_cast<::std::size_t>(to_cur - to_first) * sizeof(to_u)};
				auto tail_emit = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
					::std::size_t const n{static_cast<::std::size_t>(l - f)};
					if (n > rem_out_tail) [[unlikely]]
					{
						if (rem_out_tail != 0u)
						{
							details::region_copy_bytes_checked(f, rem_out_tail, out_p + written_tail);
						}
						details::raise_region_overflow();
					}
					if (n != 0u)
					{
						details::region_copy_bytes_checked(f, n, out_p + written_tail);
						cur_out_tail += n;
						rem_out_tail -= n;
						written_tail += n;
					}
				};
				if (from_first != from_last)
				{
					details::drive_region_transcode_bytes<char>(
						eng, reinterpret_cast<::std::byte const *>(from_first),
						reinterpret_cast<::std::byte const *>(from_last), tail_emit, false);
				}
				details::drive_region_transcode_bytes<char>(eng, nullptr, nullptr, tail_emit, true);
				return {in_bytes, written_tail, in_off + in_bytes, cur_out_tail};
			}
		}
	}

	::std::size_t cur_in{in_off};
	::std::size_t cur_out{out_off};
	::std::size_t written_total{};

	auto emit = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
		::std::size_t const n{static_cast<::std::size_t>(l - f)};
		if (n > rem_out) [[unlikely]]
		{
			if (rem_out != 0u)
			{
				details::r_write_all_bytes_impl(out_reg, cur_out, f, f + rem_out);
			}
			details::raise_region_overflow();
		}
		if (n != 0u)
		{
			details::r_write_all_bytes_impl(out_reg, cur_out, f, l);
			cur_out += n;
			rem_out -= n;
			written_total += n;
		}
	};

	details::drive_sync_chunked_transcode<from_u>(
		eng, in_bytes,
		[&](::std::byte *dst, ::std::size_t want) FAST_IO_HERBCEPTIONS_THROWS -> ::std::size_t {
			::std::byte *got_end{details::r_read_some_bytes_impl(in_reg, cur_in, dst, dst + want)};
			::std::size_t const got{static_cast<::std::size_t>(got_end - dst)};
			cur_in += got;
			return got;
		},
		emit);
	return {in_bytes, written_total, in_off + in_bytes, cur_out};
}

template <details::sync_only_reg_in InReg, typename BadInPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadInPos>)
inline void rtranscode(InReg &&, BadInPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rtranscode requires single-argument region_coordinate anchors (mnp::beg, mnp::end, or fpos) for both source and destination.");

template <details::sync_only_reg_in InReg, ::fast_io::region_coordinate InPos,
		  details::sync_only_reg_out OutReg, typename BadOutPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadOutPos>)
inline void rtranscode(InReg &&, InPos, ::std::size_t, OutReg &&, BadOutPos, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rtranscode requires single-argument region_coordinate anchors (mnp::beg, mnp::end, or fpos) for both source and destination.");

template <commit_capable_region Reg>
inline void commit(Reg &reg, ::std::size_t final_bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	region_commit_define(reg, final_bytes);
}

} // namespace operations

} // namespace fast_io

#include "../transmitimpl/models.h"
