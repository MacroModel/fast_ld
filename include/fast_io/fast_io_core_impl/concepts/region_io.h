#pragma once

/**
 * @file region_io.h
 * @brief Formal separation of Stream (S), Positioned (P), and Region (R) I/O
 *        access models, single-source normalization, and orthogonal device concepts.
 */

#ifndef FAST_IO_DELETED_REASON
#if (__cplusplus > 202302L) && defined(__cpp_deleted_function) && __cpp_deleted_function >= 202403L
#define FAST_IO_DELETED_REASON(msg) = delete (msg)
#else
#define FAST_IO_DELETED_REASON(msg) = delete
#endif
#endif

#ifndef FAST_IO_STATIC_CALL_OPERATOR
#if (__cplusplus >= 202302L) && defined(__cpp_static_call_operator) && __cpp_static_call_operator >= 202207L
#define FAST_IO_STATIC_CALL_OPERATOR static
#define FAST_IO_STATIC_CALL_CONST
#else
#define FAST_IO_STATIC_CALL_OPERATOR
#define FAST_IO_STATIC_CALL_CONST const
#endif
#endif

namespace fast_io
{

namespace operations::decay::defines
{

/// @brief Coherent input-cursor protocol (`ibuffer_begin`/`curr`/`end`/`set_curr`/`underflow`).
template <typename T>
concept has_ibuffer_basic_operations = requires(::std::remove_reference_t<T> &instm) {
	requires ::std::is_pointer_v<decltype(ibuffer_curr(instm))>;
	requires ::std::same_as<decltype(ibuffer_begin(instm)), decltype(ibuffer_curr(instm))>;
	requires ::std::same_as<decltype(ibuffer_curr(instm)), decltype(ibuffer_end(instm))>;
	requires ::std::same_as<
		::std::remove_cv_t<::std::remove_pointer_t<decltype(ibuffer_curr(instm))>>,
		typename ::std::remove_cvref_t<T>::input_char_type>;
	requires(!::std::is_volatile_v<::std::remove_pointer_t<decltype(ibuffer_curr(instm))>>);
	{ ibuffer_set_curr(instm, ibuffer_curr(instm)) } -> ::std::same_as<void>;
	{ ibuffer_underflow(instm) } -> ::std::same_as<bool>;
};

/// @brief Coherent mutable output-cursor protocol (`obuffer_begin`/`curr`/`end`/`set_curr`).
template <typename T>
concept has_obuffer_basic_operations = requires(::std::remove_reference_t<T> &instm) {
	{ obuffer_begin(instm) } -> ::std::same_as<typename ::std::remove_cvref_t<T>::output_char_type *>;
	{ obuffer_curr(instm) } -> ::std::same_as<typename ::std::remove_cvref_t<T>::output_char_type *>;
	{ obuffer_end(instm) } -> ::std::same_as<typename ::std::remove_cvref_t<T>::output_char_type *>;
	{ obuffer_set_curr(instm, obuffer_curr(instm)) } -> ::std::same_as<void>;
};

/// Buffer-flush customizations are commands, not queries; exact `void` prevents accidental query matches.
template <typename T>
concept has_input_stream_buffer_flush_define = requires(::std::remove_reference_t<T> &t) {
	{ input_stream_buffer_flush_define(t) } -> ::std::same_as<void>;
};

template <typename T>
concept has_output_stream_buffer_flush_define = requires(::std::remove_reference_t<T> &t) {
	{ output_stream_buffer_flush_define(t) } -> ::std::same_as<void>;
};

template <typename T>
concept has_io_stream_buffer_flush_define = requires(::std::remove_reference_t<T> &t) {
	{ io_stream_buffer_flush_define(t) } -> ::std::same_as<void>;
};

template <typename T>
concept has_input_or_io_stream_buffer_flush_define =
	::fast_io::operations::decay::defines::has_io_stream_buffer_flush_define<T> ||
	::fast_io::operations::decay::defines::has_input_stream_buffer_flush_define<T>;

template <typename T>
concept has_output_or_io_stream_buffer_flush_define =
	::fast_io::operations::decay::defines::has_io_stream_buffer_flush_define<T> ||
	::fast_io::operations::decay::defines::has_output_stream_buffer_flush_define<T>;

template <typename T>
concept has_input_stream_seek_define =
	requires(::std::remove_reference_t<T> &instm, ::fast_io::intfpos_t pos, ::fast_io::seekdir sdir) {
		{ input_stream_seek_define(instm, pos, sdir) } -> ::std::same_as<::fast_io::intfpos_t>;
	};

template <typename T>
concept has_input_stream_seek_bytes_define =
	requires(::std::remove_reference_t<T> &instm, ::fast_io::intfpos_t pos, ::fast_io::seekdir sdir) {
		{ input_stream_seek_bytes_define(instm, pos, sdir) } -> ::std::same_as<::fast_io::intfpos_t>;
	};

template <typename T>
concept has_output_stream_seek_define =
	requires(::std::remove_reference_t<T> &outstm, ::fast_io::intfpos_t pos, ::fast_io::seekdir sdir) {
		{ output_stream_seek_define(outstm, pos, sdir) } -> ::std::same_as<::fast_io::intfpos_t>;
	};

template <typename T>
concept has_output_stream_seek_bytes_define =
	requires(::std::remove_reference_t<T> &outstm, ::fast_io::intfpos_t pos, ::fast_io::seekdir sdir) {
		{ output_stream_seek_bytes_define(outstm, pos, sdir) } -> ::std::same_as<::fast_io::intfpos_t>;
	};

template <typename T>
concept has_io_stream_seek_define =
	requires(::std::remove_reference_t<T> &iostm, ::fast_io::intfpos_t pos, ::fast_io::seekdir sdir) {
		{ io_stream_seek_define(iostm, pos, sdir) } -> ::std::same_as<::fast_io::intfpos_t>;
	};

template <typename T>
concept has_io_stream_seek_bytes_define =
	requires(::std::remove_reference_t<T> &iostm, ::fast_io::intfpos_t pos, ::fast_io::seekdir sdir) {
		{ io_stream_seek_bytes_define(iostm, pos, sdir) } -> ::std::same_as<::fast_io::intfpos_t>;
	};

template <typename T>
concept has_input_or_io_stream_seek_define =
	::fast_io::operations::decay::defines::has_io_stream_seek_define<T> ||
	::fast_io::operations::decay::defines::has_input_stream_seek_define<T>;

template <typename T>
concept has_output_or_io_stream_seek_define =
	::fast_io::operations::decay::defines::has_io_stream_seek_define<T> ||
	::fast_io::operations::decay::defines::has_output_stream_seek_define<T>;

template <typename T>
concept has_input_or_io_stream_seek_bytes_define =
	::fast_io::operations::decay::defines::has_io_stream_seek_bytes_define<T> ||
	::fast_io::operations::decay::defines::has_input_stream_seek_bytes_define<T>;

template <typename T>
concept has_output_or_io_stream_seek_bytes_define =
	::fast_io::operations::decay::defines::has_io_stream_seek_bytes_define<T> ||
	::fast_io::operations::decay::defines::has_output_stream_seek_bytes_define<T>;

template <typename T>
concept has_read_some_underflow_define =
	requires(::std::remove_reference_t<T> &instm, typename ::std::remove_reference_t<T>::input_char_type *ptr) {
		requires ::std::integral<typename ::std::remove_reference_t<T>::input_char_type>;
		{ read_some_underflow_define(instm, ptr, ptr) }
		-> ::std::same_as<typename ::std::remove_reference_t<T>::input_char_type *>;
	};

template <typename T>
concept has_read_all_underflow_define =
	requires(::std::remove_reference_t<T> &instm, typename ::std::remove_reference_t<T>::input_char_type *ptr) {
		requires ::std::integral<typename ::std::remove_reference_t<T>::input_char_type>;
		{ read_all_underflow_define(instm, ptr, ptr) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_read_some_bytes_underflow_define =
	requires(::std::remove_reference_t<T> &instm, ::std::byte *ptr) {
		{ read_some_bytes_underflow_define(instm, ptr, ptr) } -> ::std::same_as<::std::byte *>;
	};

template <typename T>
concept has_read_all_bytes_underflow_define =
	requires(::std::remove_reference_t<T> &instm, ::std::byte *ptr) {
		{ read_all_bytes_underflow_define(instm, ptr, ptr) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_scatter_read_some_bytes_underflow_define =
	requires(::std::remove_reference_t<T> &instm, ::fast_io::io_scatter_t const *scatter, ::std::size_t len) {
		{ scatter_read_some_bytes_underflow_define(instm, scatter, len) }
		-> ::std::same_as<::fast_io::io_scatter_status_t>;
	};

template <typename T>
concept has_scatter_read_all_bytes_underflow_define =
	requires(::std::remove_reference_t<T> &instm, ::fast_io::io_scatter_t const *scatter, ::std::size_t len) {
		{ scatter_read_all_bytes_underflow_define(instm, scatter, len) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_write_some_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, typename ::std::remove_reference_t<T>::output_char_type const *ptr) {
		requires ::std::integral<typename ::std::remove_reference_t<T>::output_char_type>;
		{ write_some_overflow_define(outstm, ptr, ptr) }
		-> ::std::same_as<typename ::std::remove_reference_t<T>::output_char_type const *>;
	};

template <typename T>
concept has_write_all_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, typename ::std::remove_reference_t<T>::output_char_type const *ptr) {
		requires ::std::integral<typename ::std::remove_reference_t<T>::output_char_type>;
		{ write_all_overflow_define(outstm, ptr, ptr) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_write_some_bytes_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, ::std::byte const *ptr) {
		{ write_some_bytes_overflow_define(outstm, ptr, ptr) } -> ::std::same_as<::std::byte const *>;
	};

template <typename T>
concept has_write_all_bytes_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, ::std::byte const *ptr) {
		{ write_all_bytes_overflow_define(outstm, ptr, ptr) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_scatter_write_some_bytes_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, ::fast_io::io_scatter_t const *scatter, ::std::size_t len) {
		{ scatter_write_some_bytes_overflow_define(outstm, scatter, len) }
		-> ::std::same_as<::fast_io::io_scatter_status_t>;
	};

template <typename T>
concept has_scatter_write_all_bytes_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, ::fast_io::io_scatter_t const *scatter, ::std::size_t len) {
		{ scatter_write_all_bytes_overflow_define(outstm, scatter, len) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_output_stream_char_put_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, typename ::std::remove_reference_t<T>::output_char_type ch) {
		requires ::std::integral<typename ::std::remove_reference_t<T>::output_char_type>;
		{ output_stream_char_put_overflow_define(outstm, ch) } -> ::std::same_as<void>;
	};

template <typename stmtype>
concept has_any_of_read_bytes_operations =
	::fast_io::operations::decay::defines::has_read_some_bytes_underflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_read_all_bytes_underflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_scatter_read_some_bytes_underflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_scatter_read_all_bytes_underflow_define<stmtype>;

template <typename stmtype>
concept has_any_of_read_operations =
	::fast_io::operations::decay::defines::has_read_some_underflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_read_all_underflow_define<stmtype>;

template <typename stmtype>
concept has_any_of_write_bytes_operations =
	::fast_io::operations::decay::defines::has_write_some_bytes_overflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_write_all_bytes_overflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_scatter_write_some_bytes_overflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_scatter_write_all_bytes_overflow_define<stmtype>;

template <typename stmtype>
concept has_any_of_write_operations =
	::fast_io::operations::decay::defines::has_write_some_overflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_write_all_overflow_define<stmtype>;

template <typename T>
concept has_pread_some_bytes_underflow_define =
	requires(::std::remove_reference_t<T> &instm, ::std::byte *ptr, ::fast_io::intfpos_t off,
			 ::fast_io::seekdir sdir) {
		{ pread_some_bytes_underflow_define(instm, ptr, ptr, off, sdir) } -> ::std::same_as<::std::byte *>;
	};

template <typename T>
concept has_pread_all_bytes_underflow_define =
	requires(::std::remove_reference_t<T> &instm, ::std::byte *ptr, ::fast_io::intfpos_t off,
			 ::fast_io::seekdir sdir) {
		{ pread_all_bytes_underflow_define(instm, ptr, ptr, off, sdir) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_scatter_pread_some_bytes_underflow_define =
	requires(::std::remove_reference_t<T> &instm, ::fast_io::io_scatter_t const *scatter, ::std::size_t len,
			 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
		{ scatter_pread_some_bytes_underflow_define(instm, scatter, len, off, sdir) }
		-> ::std::same_as<::fast_io::io_scatter_status_t>;
	};

template <typename T>
concept has_scatter_pread_all_bytes_underflow_define =
	requires(::std::remove_reference_t<T> &instm, ::fast_io::io_scatter_t const *scatter, ::std::size_t len,
			 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
		{ scatter_pread_all_bytes_underflow_define(instm, scatter, len, off, sdir) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_pread_some_underflow_define = requires(
	::std::remove_reference_t<T> &instm, typename ::std::remove_reference_t<T>::input_char_type *ptr,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
	requires ::std::integral<typename ::std::remove_reference_t<T>::input_char_type>;
	{ pread_some_underflow_define(instm, ptr, ptr, off, sdir) }
	-> ::std::same_as<typename ::std::remove_reference_t<T>::input_char_type *>;
};

template <typename T>
concept has_pread_all_underflow_define = requires(
	::std::remove_reference_t<T> &instm, typename ::std::remove_reference_t<T>::input_char_type *ptr,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
	requires ::std::integral<typename ::std::remove_reference_t<T>::input_char_type>;
	{ pread_all_underflow_define(instm, ptr, ptr, off, sdir) } -> ::std::same_as<void>;
};

template <typename T>
concept has_pwrite_some_bytes_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, ::std::byte const *ptr, ::fast_io::intfpos_t off,
			 ::fast_io::seekdir sdir) {
		{ pwrite_some_bytes_overflow_define(outstm, ptr, ptr, off, sdir) } -> ::std::same_as<::std::byte const *>;
	};

template <typename T>
concept has_pwrite_all_bytes_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, ::std::byte const *ptr, ::fast_io::intfpos_t off,
			 ::fast_io::seekdir sdir) {
		{ pwrite_all_bytes_overflow_define(outstm, ptr, ptr, off, sdir) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_scatter_pwrite_some_bytes_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, ::fast_io::io_scatter_t const *scatter, ::std::size_t len,
			 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
		{ scatter_pwrite_some_bytes_overflow_define(outstm, scatter, len, off, sdir) }
		-> ::std::same_as<::fast_io::io_scatter_status_t>;
	};

template <typename T>
concept has_scatter_pwrite_all_bytes_overflow_define =
	requires(::std::remove_reference_t<T> &outstm, ::fast_io::io_scatter_t const *scatter, ::std::size_t len,
			 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
		{ scatter_pwrite_all_bytes_overflow_define(outstm, scatter, len, off, sdir) } -> ::std::same_as<void>;
	};

template <typename T>
concept has_pwrite_some_overflow_define = requires(
	::std::remove_reference_t<T> &outstm, typename ::std::remove_reference_t<T>::output_char_type const *ptr,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
	requires ::std::integral<typename ::std::remove_reference_t<T>::output_char_type>;
	{ pwrite_some_overflow_define(outstm, ptr, ptr, off, sdir) }
	-> ::std::same_as<typename ::std::remove_reference_t<T>::output_char_type const *>;
};

template <typename T>
concept has_pwrite_all_overflow_define = requires(
	::std::remove_reference_t<T> &outstm, typename ::std::remove_reference_t<T>::output_char_type const *ptr,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
	requires ::std::integral<typename ::std::remove_reference_t<T>::output_char_type>;
	{ pwrite_all_overflow_define(outstm, ptr, ptr, off, sdir) } -> ::std::same_as<void>;
};

template <typename stmtype>
concept has_any_of_pread_bytes_operations =
	::fast_io::operations::decay::defines::has_pread_some_bytes_underflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_pread_all_bytes_underflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<stmtype>;

template <typename stmtype>
concept has_any_of_pread_operations =
	::fast_io::operations::decay::defines::has_pread_some_underflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_pread_all_underflow_define<stmtype>;

template <typename stmtype>
concept has_any_of_pwrite_bytes_operations =
	::fast_io::operations::decay::defines::has_pwrite_some_bytes_overflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_pwrite_all_bytes_overflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_scatter_pwrite_some_bytes_overflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_scatter_pwrite_all_bytes_overflow_define<stmtype>;

template <typename stmtype>
concept has_any_of_pwrite_operations =
	::fast_io::operations::decay::defines::has_pwrite_some_overflow_define<stmtype> ||
	::fast_io::operations::decay::defines::has_pwrite_all_overflow_define<stmtype>;

} // namespace operations::decay::defines

struct region_cache_policy
{
	/** @brief Minimum contiguous write size (bytes) at which non-temporal streaming stores beat RFO. */
	::std::size_t non_temporal_store_threshold{16u * 1024u * 1024u};
	/** @brief Preferred parallel shard alignment (bytes) to avoid false sharing across page tables. */
	::std::size_t parallel_grain_alignment{2u * 1024u * 1024u};
	/** @brief Whether the underlying mapping is backed by shared page-cache pages (`MAP_SHARED` vs anonymous). */
	bool shared_file_mapping{};
};

namespace details
{

inline constexpr ::std::size_t region_max_size_v{~::std::size_t{}};

[[nodiscard]] inline constexpr bool region_checked_add(::std::size_t a, ::std::size_t b,
													   ::std::size_t &out) noexcept
{
	if (b > region_max_size_v - a)
	{
		return false;
	}
	out = a + b;
	return true;
}

[[nodiscard]] inline constexpr bool region_checked_mul(::std::size_t a, ::std::size_t b,
													   ::std::size_t &out) noexcept
{
	if (a != 0u && b > region_max_size_v / a)
	{
		return false;
	}
	out = a * b;
	return true;
}

[[nodiscard]] inline constexpr bool region_checked_add_u64(::std::uint_least64_t a, ::std::uint_least64_t b,
														   ::std::uint_least64_t &out) noexcept
{
	constexpr ::std::uint_least64_t max_u64{~::std::uint_least64_t{}};
	if (b > max_u64 - a)
	{
		return false;
	}
	out = a + b;
	return true;
}

[[nodiscard]] inline constexpr bool region_fits_intfpos(::std::uint_least64_t abs_pos) noexcept
{
	using ufpos_t = ::std::make_unsigned_t<::fast_io::intfpos_t>;
	constexpr ufpos_t max_pos{static_cast<ufpos_t>(::std::numeric_limits<::fast_io::intfpos_t>::max())};
	if constexpr (sizeof(::std::uint_least64_t) <= sizeof(ufpos_t))
	{
		return static_cast<ufpos_t>(abs_pos) <= max_pos;
	}
	else
	{
		return abs_pos <= static_cast<::std::uint_least64_t>(max_pos);
	}
}

[[nodiscard]] inline constexpr bool region_range_valid(::std::size_t region_size, ::std::size_t offset,
													   ::std::size_t length) noexcept
{
	return offset <= region_size && length <= region_size - offset;
}

template <typename Ptr>
[[nodiscard]] inline constexpr bool region_pointer_add_valid(Ptr ptr, ::std::size_t elem_count) noexcept
{
	::std::size_t byte_span{};
	if (!region_checked_mul(elem_count, sizeof(*ptr), byte_span))
	{
		return false;
	}
	if (byte_span == 0u)
	{
		return true;
	}
	if (ptr == nullptr)
	{
		return false;
	}
	FAST_IO_IF_NOT_CONSTEVAL
	{
		::std::uintptr_t const addr{reinterpret_cast<::std::uintptr_t>(ptr)};
		constexpr ::std::uintptr_t max_addr{~::std::uintptr_t{}};
		if (byte_span > max_addr - addr)
		{
			return false;
		}
	}
	return true;
}

template <typename Elem>
[[nodiscard]] inline constexpr bool region_checked_scatter_total(basic_io_scatter_t<Elem> const *scatters,
																 ::std::size_t count,
																 ::std::size_t elem_size,
																 ::std::size_t &total_bytes) noexcept
{
	total_bytes = 0u;
	if (count == 0u)
	{
		return true;
	}
	if (scatters == nullptr)
	{
		return false;
	}
	for (::std::size_t i{}; i != count; ++i)
	{
		::std::size_t item_bytes{};
		if (!region_checked_mul(scatters[i].len, elem_size, item_bytes) ||
			!region_checked_add(total_bytes, item_bytes, total_bytes))
		{
			return false;
		}
	}
	return true;
}

template <typename Val>
concept region_value_type =
	::std::same_as<::std::remove_cv_t<Val>, ::std::byte> ||
	(::std::integral<::std::remove_cv_t<Val>> && !::std::same_as<::std::remove_cv_t<Val>, bool>);

template <typename Ptr>
concept region_pointer_like = ::std::is_pointer_v<::std::remove_cvref_t<Ptr>>;

template <typename Ptr>
using region_pointee_t = ::std::remove_pointer_t<::std::remove_cvref_t<Ptr>>;

template <typename Ptr>
concept region_input_pointer = region_pointer_like<Ptr> && region_value_type<region_pointee_t<Ptr>>;

template <typename Ptr>
concept region_output_pointer =
	region_pointer_like<Ptr> && !::std::is_const_v<region_pointee_t<Ptr>> && region_value_type<region_pointee_t<Ptr>>;

template <typename Ptr, bool IsConst>
concept region_ctor_pointer =
	::std::is_pointer_v<Ptr> &&
	(IsConst || !::std::is_const_v<::std::remove_pointer_t<Ptr>>) &&
	region_value_type<::std::remove_pointer_t<Ptr>>;

// ---- Canonical Stream & Positioned Observer Classification & Normalization ----

template <typename Obs>
concept has_adl_stream_byte_read_ops =
	requires { typename ::std::remove_reference_t<Obs>::input_char_type; } &&
	::fast_io::operations::decay::defines::has_any_of_read_bytes_operations<::std::remove_reference_t<Obs>>;

template <typename Obs>
concept has_adl_stream_char_read_ops =
	::fast_io::operations::decay::defines::has_any_of_read_operations<::std::remove_reference_t<Obs>>;

template <typename Obs>
concept has_adl_stream_byte_write_ops =
	requires { typename ::std::remove_reference_t<Obs>::output_char_type; } &&
	::fast_io::operations::decay::defines::has_any_of_write_bytes_operations<::std::remove_reference_t<Obs>>;

template <typename Obs>
concept has_adl_stream_char_write_ops =
	::fast_io::operations::decay::defines::has_any_of_write_operations<::std::remove_reference_t<Obs>> ||
	::fast_io::operations::decay::defines::has_output_stream_char_put_overflow_define<::std::remove_reference_t<Obs>>;

template <typename Obs>
concept has_adl_stream_seek_pread_ops =
	requires { typename ::std::remove_reference_t<Obs>::input_char_type; } &&
	::std::integral<typename ::std::remove_reference_t<Obs>::input_char_type> &&
	((::fast_io::operations::decay::defines::has_input_or_io_stream_seek_define<::std::remove_reference_t<Obs>> &&
	  ::fast_io::operations::decay::defines::has_any_of_pread_operations<::std::remove_reference_t<Obs>>) ||
	 (::fast_io::operations::decay::defines::has_input_or_io_stream_seek_bytes_define<::std::remove_reference_t<Obs>> &&
	  ::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<::std::remove_reference_t<Obs>>));

template <typename Obs>
concept has_adl_stream_seek_pwrite_ops =
	requires { typename ::std::remove_reference_t<Obs>::output_char_type; } &&
	::std::integral<typename ::std::remove_reference_t<Obs>::output_char_type> &&
	((::fast_io::operations::decay::defines::has_output_or_io_stream_seek_define<::std::remove_reference_t<Obs>> &&
	  ::fast_io::operations::decay::defines::has_any_of_pwrite_operations<::std::remove_reference_t<Obs>>) ||
	 (::fast_io::operations::decay::defines::has_output_or_io_stream_seek_bytes_define<::std::remove_reference_t<Obs>> &&
	  ::fast_io::operations::decay::defines::has_any_of_pwrite_bytes_operations<::std::remove_reference_t<Obs>>));

template <typename Obs>
concept adl_stream_input_observer =
	!::std::is_void_v<Obs> &&
	(::fast_io::operations::decay::defines::has_ibuffer_basic_operations<Obs> || has_adl_stream_byte_read_ops<Obs> ||
	 has_adl_stream_char_read_ops<Obs> || has_adl_stream_seek_pread_ops<Obs>);

template <typename Obs>
concept adl_stream_output_observer =
	!::std::is_void_v<Obs> &&
	(has_adl_stream_byte_write_ops<Obs> || has_adl_stream_char_write_ops<Obs> || has_adl_stream_seek_pwrite_ops<Obs>);

// Cycle-free mutex-unwrapping observer traits (mirrors `has_complete_{input,output}_stream_mutex_protocol`).
template <typename Res>
inline consteval bool adl_valid_mutex_proxy_result() noexcept
{
	using val_t = ::std::remove_cvref_t<Res>;
	if constexpr (!::std::is_object_v<::std::remove_reference_t<Res>> || !requires { sizeof(val_t); })
	{
		return false;
	}
	else
	{
		return ::std::constructible_from<val_t, Res> && ::std::constructible_from<val_t, val_t &&> &&
				   requires(val_t & m)
		{
			{m.lock()}->::std::same_as<void>;
			{m.unlock()}->::std::same_as<void>;
		};
	}
}

template <typename T>
concept has_adl_in_mutex_marker =
	requires(T &t) { input_stream_mutex_ref_define(t); } || requires(T &t) { io_stream_mutex_ref_define(t); };

template <typename T>
concept has_adl_out_mutex_marker =
	requires(T &t) { output_stream_mutex_ref_define(t); } || requires(T &t) { io_stream_mutex_ref_define(t); };

template <typename T>
inline constexpr decltype(auto) adl_in_mutex_ref(T &t)
{
	if constexpr (requires { input_stream_mutex_ref_define(t); })
	{
		return input_stream_mutex_ref_define(t);
	}
	else
	{
		return io_stream_mutex_ref_define(t);
	}
}

template <typename T>
inline constexpr decltype(auto) adl_out_mutex_ref(T &t)
{
	if constexpr (requires { output_stream_mutex_ref_define(t); })
	{
		return output_stream_mutex_ref_define(t);
	}
	else
	{
		return io_stream_mutex_ref_define(t);
	}
}

template <typename T>
inline constexpr decltype(auto) adl_in_unlocked_ref(T &t)
{
	if constexpr (requires { input_stream_unlocked_ref_define(t); })
	{
		return input_stream_unlocked_ref_define(t);
	}
	else
	{
		return io_stream_unlocked_ref_define(t);
	}
}

template <typename T>
inline constexpr decltype(auto) adl_out_unlocked_ref(T &t)
{
	if constexpr (requires { output_stream_unlocked_ref_define(t); })
	{
		return output_stream_unlocked_ref_define(t);
	}
	else
	{
		return io_stream_unlocked_ref_define(t);
	}
}

template <typename Obs, typename... Visited>
struct terminal_in_observer_Helper
{
	using clean_obs = ::std::remove_cvref_t<Obs>;
	static consteval auto resolve() noexcept
	{
		if constexpr (::std::is_void_v<clean_obs> || (::std::same_as<clean_obs, Visited> || ...) ||
					  sizeof...(Visited) >= 16u)
		{
			return ::fast_io::io_type<void>;
		}
		else if constexpr (!has_adl_in_mutex_marker<clean_obs>)
		{
			return ::fast_io::io_type<clean_obs>;
		}
		else if constexpr (!(requires(clean_obs &o) { input_stream_unlocked_ref_define(o); } || requires(clean_obs &o) { io_stream_unlocked_ref_define(o); }))
		{
			return ::fast_io::io_type<void>;
		}
		else if constexpr (!adl_valid_mutex_proxy_result<decltype(adl_in_mutex_ref(::std::declval<clean_obs &>()))>())
		{
			return ::fast_io::io_type<void>;
		}
		else
		{
			using unl_res_t = decltype(adl_in_unlocked_ref(::std::declval<clean_obs &>()));
			using unl_t = ::std::remove_cvref_t<unl_res_t>;
			if constexpr (!::std::is_object_v<::std::remove_reference_t<unl_res_t>> ||
						  !requires {
							  sizeof(unl_t);
							  typename clean_obs::input_char_type;
							  typename unl_t::input_char_type;
						  })
			{
				return ::fast_io::io_type<void>;
			}
			else if constexpr (!::std::same_as<typename clean_obs::input_char_type, typename unl_t::input_char_type> ||
							   ::std::same_as<clean_obs, unl_t>)
			{
				return ::fast_io::io_type<void>;
			}
			else
			{
				return terminal_in_observer_Helper<unl_t, Visited..., clean_obs>::resolve();
			}
		}
	}
	using type = typename decltype(resolve())::type;
};

template <typename Obs, typename... Visited>
struct terminal_out_observer_Helper
{
	using clean_obs = ::std::remove_cvref_t<Obs>;
	static consteval auto resolve() noexcept
	{
		if constexpr (::std::is_void_v<clean_obs> || (::std::same_as<clean_obs, Visited> || ...) ||
					  sizeof...(Visited) >= 16u)
		{
			return ::fast_io::io_type<void>;
		}
		else if constexpr (!has_adl_out_mutex_marker<clean_obs>)
		{
			return ::fast_io::io_type<clean_obs>;
		}
		else if constexpr (!(requires(clean_obs &o) { output_stream_unlocked_ref_define(o); } || requires(clean_obs &o) { io_stream_unlocked_ref_define(o); }))
		{
			return ::fast_io::io_type<void>;
		}
		else if constexpr (!adl_valid_mutex_proxy_result<decltype(adl_out_mutex_ref(::std::declval<clean_obs &>()))>())
		{
			return ::fast_io::io_type<void>;
		}
		else
		{
			using unl_res_t = decltype(adl_out_unlocked_ref(::std::declval<clean_obs &>()));
			using unl_t = ::std::remove_cvref_t<unl_res_t>;
			if constexpr (!::std::is_object_v<::std::remove_reference_t<unl_res_t>> ||
						  !requires {
							  sizeof(unl_t);
							  typename clean_obs::output_char_type;
							  typename unl_t::output_char_type;
						  })
			{
				return ::fast_io::io_type<void>;
			}
			else if constexpr (!::std::same_as<typename clean_obs::output_char_type, typename unl_t::output_char_type> ||
							   ::std::same_as<clean_obs, unl_t>)
			{
				return ::fast_io::io_type<void>;
			}
			else
			{
				return terminal_out_observer_Helper<unl_t, Visited..., clean_obs>::resolve();
			}
		}
	}
	using type = typename decltype(resolve())::type;
};

template <typename Obs>
using terminal_in_obs_t = typename terminal_in_observer_Helper<Obs>::type;

template <typename Obs>
using terminal_out_obs_t = typename terminal_out_observer_Helper<Obs>::type;

template <typename T>
concept has_adl_input_stream_ref = requires(T &v) { input_stream_ref_define(v); };

template <typename T>
concept has_adl_io_stream_ref = requires(T &v) { io_stream_ref_define(v); };

template <typename T>
concept has_adl_output_stream_ref = requires(T &v) { output_stream_ref_define(v); };

template <typename T>
concept has_adl_positioned_input_ref = requires(T &v) { positioned_input_ref_define(v); };

template <typename T>
concept has_adl_positioned_output_ref = requires(T &v) { positioned_output_ref_define(v); };

template <typename T>
concept has_adl_positioned_io_ref = requires(T &v) { positioned_io_ref_define(v); };

/** @brief Single canonical Stream Input normalization (`input_stream_ref` -> `io_stream_ref`). */
template <typename T>
inline constexpr decltype(auto) stream_in_normalize(T &dev) noexcept
{
	if constexpr (has_adl_input_stream_ref<T>)
	{
		return input_stream_ref_define(dev);
	}
	else
	{
		return io_stream_ref_define(dev);
	}
}

/** @brief Single canonical Stream Output normalization (`output_stream_ref` -> `io_stream_ref`). */
template <typename T>
inline constexpr decltype(auto) stream_out_normalize(T &dev) noexcept
{
	if constexpr (has_adl_output_stream_ref<T>)
	{
		return output_stream_ref_define(dev);
	}
	else
	{
		return io_stream_ref_define(dev);
	}
}

/** @brief Single canonical Positioned Input normalization cascade (`positioned_input_ref` -> `io` -> `stream` -> `dev`). */
template <typename T>
inline constexpr decltype(auto) positioned_in_normalize(T &dev) noexcept
{
	if constexpr (has_adl_positioned_input_ref<T>)
	{
		return positioned_input_ref_define(dev);
	}
	else if constexpr (has_adl_positioned_io_ref<T>)
	{
		return positioned_io_ref_define(dev);
	}
	else if constexpr (has_adl_input_stream_ref<T>)
	{
		return input_stream_ref_define(dev);
	}
	else if constexpr (has_adl_io_stream_ref<T>)
	{
		return io_stream_ref_define(dev);
	}
	else
	{
		return (dev);
	}
}

/** @brief Single canonical Positioned Output normalization cascade (`positioned_output_ref` -> `io` -> `stream` -> `dev`). */
template <typename T>
inline constexpr decltype(auto) positioned_out_normalize(T &dev) noexcept
{
	if constexpr (has_adl_positioned_output_ref<T>)
	{
		return positioned_output_ref_define(dev);
	}
	else if constexpr (has_adl_positioned_io_ref<T>)
	{
		return positioned_io_ref_define(dev);
	}
	else if constexpr (has_adl_output_stream_ref<T>)
	{
		return output_stream_ref_define(dev);
	}
	else if constexpr (has_adl_io_stream_ref<T>)
	{
		return io_stream_ref_define(dev);
	}
	else
	{
		return (dev);
	}
}

template <typename T>
concept adl_resolved_stream_input =
	!::std::is_void_v<T> && !::std::is_function_v<::std::remove_reference_t<T>> &&
	(has_adl_input_stream_ref<::std::remove_reference_t<T>> || has_adl_io_stream_ref<::std::remove_reference_t<T>>) &&
	requires(::std::remove_reference_t<T> &v) {
		requires adl_stream_input_observer<terminal_in_obs_t<decltype(stream_in_normalize(v))>>;
	};

template <typename T>
concept adl_resolved_stream_output =
	!::std::is_void_v<T> && !::std::is_function_v<::std::remove_reference_t<T>> &&
	(has_adl_output_stream_ref<::std::remove_reference_t<T>> || has_adl_io_stream_ref<::std::remove_reference_t<T>>) &&
	requires(::std::remove_reference_t<T> &v) {
		requires adl_stream_output_observer<terminal_out_obs_t<decltype(stream_out_normalize(v))>>;
	};

template <typename T>
concept adl_resolved_positioned_byte_input =
	!::std::is_void_v<T> && !::std::is_function_v<::std::remove_reference_t<T>> &&
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_in_obs_t<decltype(positioned_in_normalize(v))>>;
		requires ::fast_io::operations::decay::defines::has_any_of_pread_bytes_operations<
			terminal_in_obs_t<decltype(positioned_in_normalize(v))>>;
	};

template <typename T>
concept adl_resolved_positioned_byte_output =
	!::std::is_void_v<T> && !::std::is_function_v<::std::remove_reference_t<T>> &&
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_out_obs_t<decltype(positioned_out_normalize(v))>>;
		requires ::fast_io::operations::decay::defines::has_any_of_pwrite_bytes_operations<
			terminal_out_obs_t<decltype(positioned_out_normalize(v))>>;
	};

template <typename T>
concept adl_resolved_positioned_char_input =
	!::std::is_void_v<T> && !::std::is_function_v<::std::remove_reference_t<T>> &&
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_in_obs_t<decltype(positioned_in_normalize(v))>>;
		requires ::fast_io::operations::decay::defines::has_any_of_pread_operations<
			terminal_in_obs_t<decltype(positioned_in_normalize(v))>>;
	};

template <typename T>
concept adl_resolved_positioned_char_output =
	!::std::is_void_v<T> && !::std::is_function_v<::std::remove_reference_t<T>> &&
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_out_obs_t<decltype(positioned_out_normalize(v))>>;
		requires ::fast_io::operations::decay::defines::has_any_of_pwrite_operations<
			terminal_out_obs_t<decltype(positioned_out_normalize(v))>>;
	};

template <typename T>
concept adl_byte_seekable_stream_input_atom =
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_in_obs_t<decltype(stream_in_normalize(v))>>;
		requires ::fast_io::operations::decay::defines::has_input_or_io_stream_seek_bytes_define<
			terminal_in_obs_t<decltype(stream_in_normalize(v))>>;
	};

template <typename T>
concept adl_element_seekable_stream_input_atom =
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_in_obs_t<decltype(stream_in_normalize(v))>>;
		requires ::fast_io::operations::decay::defines::has_input_or_io_stream_seek_define<
			terminal_in_obs_t<decltype(stream_in_normalize(v))>>;
	};

template <typename T>
concept adl_byte_seekable_stream_output_atom =
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_out_obs_t<decltype(stream_out_normalize(v))>>;
		requires ::fast_io::operations::decay::defines::has_output_or_io_stream_seek_bytes_define<
			terminal_out_obs_t<decltype(stream_out_normalize(v))>>;
	};

template <typename T>
concept adl_element_seekable_stream_output_atom =
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_out_obs_t<decltype(stream_out_normalize(v))>>;
		requires ::fast_io::operations::decay::defines::has_output_or_io_stream_seek_define<
			terminal_out_obs_t<decltype(stream_out_normalize(v))>>;
	};

template <typename T>
concept adl_vectored_stream_input_atom =
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_in_obs_t<decltype(stream_in_normalize(v))>>;
		requires(::fast_io::operations::decay::defines::has_scatter_read_some_bytes_underflow_define<
					 terminal_in_obs_t<decltype(stream_in_normalize(v))>> ||
				 ::fast_io::operations::decay::defines::has_scatter_read_all_bytes_underflow_define<
					 terminal_in_obs_t<decltype(stream_in_normalize(v))>>);
	};

template <typename T>
concept adl_vectored_stream_output_atom =
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_out_obs_t<decltype(stream_out_normalize(v))>>;
		requires(::fast_io::operations::decay::defines::has_scatter_write_some_bytes_overflow_define<
					 terminal_out_obs_t<decltype(stream_out_normalize(v))>> ||
				 ::fast_io::operations::decay::defines::has_scatter_write_all_bytes_overflow_define<
					 terminal_out_obs_t<decltype(stream_out_normalize(v))>>);
	};

template <typename T>
concept adl_vectored_positioned_input_atom =
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_in_obs_t<decltype(positioned_in_normalize(v))>>;
		requires(::fast_io::operations::decay::defines::has_scatter_pread_some_bytes_underflow_define<
					 terminal_in_obs_t<decltype(positioned_in_normalize(v))>> ||
				 ::fast_io::operations::decay::defines::has_scatter_pread_all_bytes_underflow_define<
					 terminal_in_obs_t<decltype(positioned_in_normalize(v))>>);
	};

template <typename T>
concept adl_vectored_positioned_output_atom =
	requires(::std::remove_reference_t<T> &v) {
		requires !::std::is_void_v<terminal_out_obs_t<decltype(positioned_out_normalize(v))>>;
		requires(::fast_io::operations::decay::defines::has_scatter_pwrite_some_bytes_overflow_define<
					 terminal_out_obs_t<decltype(positioned_out_normalize(v))>> ||
				 ::fast_io::operations::decay::defines::has_scatter_pwrite_all_bytes_overflow_define<
					 terminal_out_obs_t<decltype(positioned_out_normalize(v))>>);
	};

// ---- Region operation probes (explicit (off, seekdir) anchor required) ----

template <typename R>
concept has_adl_region_vectored_read_ops =
	requires(R &r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::io_scatter_t const *sc,
			 ::std::size_t n) {
		{ region_scatter_read_some_bytes_define(r, off, sdir, sc, n) } -> ::std::same_as<::fast_io::io_scatter_status_t>;
	};

template <typename R>
concept has_adl_region_vectored_write_ops =
	requires(R &r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::fast_io::io_scatter_t const *sc,
			 ::std::size_t n) {
		{ region_scatter_write_some_bytes_define(r, off, sdir, sc, n) } -> ::std::same_as<::fast_io::io_scatter_status_t>;
	};

template <typename R>
concept has_adl_region_read_bytes_ops =
	requires(R &r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::byte *bp) {
		requires requires { { region_read_some_bytes_define(r, off, sdir, bp, bp) } -> ::std::same_as<::std::byte *>; } ||
					 requires { { region_read_all_bytes_define(r, off, sdir, bp, bp) } -> ::std::same_as<void>; };
	} ||
	has_adl_region_vectored_read_ops<R>;

template <typename R>
concept has_adl_region_write_bytes_ops =
	requires(R &r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::byte const *bp) {
		requires requires {
			{ region_write_some_bytes_define(r, off, sdir, bp, bp) } -> ::std::same_as<::std::byte const *>;
		} || requires { { region_write_all_bytes_define(r, off, sdir, bp, bp) } -> ::std::same_as<void>; };
	} ||
	has_adl_region_vectored_write_ops<R>;

} // namespace details

inline namespace io
{

/*
 * ============================================================================
 * STRUCTURED FORMAL PROOF: THREE-MODEL DEVICE LATTICE (L_device, <=) & G_CPO
 * ============================================================================
 *
 * 1. Three Orthogonal Access Models & Cursor Invariants:
 *    - Stream (`S`, stateful persistent cursor `dev_cur`):
 *        Every `S` transfer mutates `dev_cur` monotonically (`dev_cur' = dev_cur + n`);
 *        seekable `S` endpoints additionally expose `seek(off, sdir)` mutating `dev_cur`.
 *    - Positioned (`P`, stateless w.r.t. `dev_cur`):
 *        Every `P` transfer takes an explicit `(off, sdir)` (`sdir in {beg, cur, end}`)
 *        and satisfies the Non-Cursor-Mutation Law: `dev_cur' == dev_cur` across all
 *        normal and exceptional executions.
 *    - Region (`R`, bounded extent `[0, N)`, cursor-free):
 *        Every `R` device has a deterministic `N = region_size_define(r)` (`noexcept`
 *        and `FAST_IO_HERBCEPTIONS_NOTHROWS`), accepts only `{beg >= 0, end <= 0}`
 *        anchors, and checks `0 <= resolved_off <= resolved_off + len <= N` prior to I/O.
 *
 * 2. Acyclic CPO Synthesis DAG (`G_CPO`) & Termination Proof:
 *    - Inter-model edge: `S` may synthesize from `(seek + P)` (`seek(0, cur)` ->
 *      `P(..., pos, beg)` -> `seek(delta, cur)`). `P` NEVER synthesizes from `(seek + S)`.
 *      Therefore the inter-model dependency graph `(S) -> (P)` has topological rank
 *      `rank(S) = 1 > rank(P) = 0 = rank(R)` and is strictly acyclic.
 *    - Intra-model mutex unwrapping (`terminal_{in,out}_obs_t`): maintains a visited
 *      type set `Visited...` bounded by `|Visited| <= 16` with strict type non-repetition,
 *      guaranteeing termination in <= 16 steps even on cyclic user definitions.
 *
 * 3. Pure Positive-Atom Subsumption Hasse Diagrams (`C1 < C2` under ISO C++20):
 *    (a) Stream Family (`S`):
 *                                io::device
 *                              /            \
 *                  io::input_device      io::output_device
 *                         |                      |
 *                stream_input_device    stream_output_device
 *                /        |        \    /        |         \
 *        buffered_in  vectored_in  seekable_in  seekable_out  vectored_out  buffered_out
 *          \              |         /    \       |    \          |              /
 *           \             |  byte_seek  elem_seek ...  \         |             /
 *            `-- buffered_stream_io   seekable_stream_io  vectored_stream_io -'
 *                         \                   |                   /
 *                          `---------> stream_io_device <--------'
 *
 *    (b) Positioned Family (`P`):
 *              positioned_input_device          positioned_output_device
 *               /              \      \        /      /                \
 *     pos_char_in        pos_byte_in   positioned_io_device   pos_byte_out   pos_char_out
 *                             |                  |                 |
 *                  vectored_pos_in <---- vectored_pos_io ----> vectored_pos_out
 *
 *    (c) Region Family (`R`, zero negative atoms — `vectored_region_*` is pure positive!):
 *                                region_size_measurable
 *                                  /                \
 *                    region_input_device        region_output_device
 *                    /       |        \          /       |        \
 *        sliceable_in  vectored_reg_in  contig_in  contig_out  vectored_reg_out  sliceable_out
 *             |              |          /      \     /   |          |                 |
 *             |              |   padded_in   contig_io  cache_temp  |                 |
 *             |              `---- vectored_region_io ---|----------'                 |
 *             `------------------- sliceable_io_region --|----------------------------'
 *                                                        `--> commit_capable_region
 */

// =========================================================================
// 1. Access-model concepts: Stream (S), Positioned (P), Region (R)
// =========================================================================

template <typename T>
concept stream_input_device = ::fast_io::io::input_device<T> && details::adl_resolved_stream_input<T>;

template <typename T>
concept stream_output_device = ::fast_io::io::output_device<T> && details::adl_resolved_stream_output<T>;

template <typename T>
concept stream_io_device = stream_input_device<T> && stream_output_device<T>;

template <typename T>
concept positioned_byte_input_device = details::adl_resolved_positioned_byte_input<T>;

template <typename T>
concept positioned_byte_output_device = details::adl_resolved_positioned_byte_output<T>;

template <typename T>
concept positioned_char_input_device = details::adl_resolved_positioned_char_input<T>;

template <typename T>
concept positioned_char_output_device = details::adl_resolved_positioned_char_output<T>;

template <typename T>
concept positioned_input_device = positioned_byte_input_device<T> || positioned_char_input_device<T>;

template <typename T>
concept positioned_output_device = positioned_byte_output_device<T> || positioned_char_output_device<T>;

template <typename T>
concept positioned_io_device = positioned_input_device<T> && positioned_output_device<T>;

template <typename R>
concept region_size_measurable = requires(R const &r) {
	{ region_size_define(r) } noexcept -> ::std::same_as<::std::size_t>;
	requires FAST_IO_HERBCEPTIONS_NOTHROWS(region_size_define(r));
};

template <typename R>
concept contiguous_input_region =
	region_size_measurable<R> && requires(R const &r) {
		{ region_input_data_define(r) } noexcept -> details::region_input_pointer;
		requires FAST_IO_HERBCEPTIONS_NOTHROWS(region_input_data_define(r));
	};

template <typename R>
concept contiguous_output_region =
	region_size_measurable<R> && requires(R &r) {
		{ region_output_data_define(r) } noexcept -> details::region_output_pointer;
		requires FAST_IO_HERBCEPTIONS_NOTHROWS(region_output_data_define(r));
	};

template <typename R>
concept contiguous_io_region = contiguous_input_region<R> && contiguous_output_region<R>;

template <typename R>
concept region_input_device =
	region_size_measurable<R> && (contiguous_input_region<R> || details::has_adl_region_read_bytes_ops<R>);

template <typename R>
concept region_output_device =
	region_size_measurable<R> && (contiguous_output_region<R> || details::has_adl_region_write_bytes_ops<R>);

template <typename R>
concept region_io_device = region_input_device<R> && region_output_device<R>;

// =========================================================================
// 2. Orthogonal Device Capability Refinements (Pure Positive Subsumption)
// =========================================================================

template <typename R>
concept padded_input_region =
	contiguous_input_region<R> &&
	(requires(R const &r) {
		{ region_input_padding_define(r) } noexcept -> ::std::same_as<::std::size_t>;
		requires FAST_IO_HERBCEPTIONS_NOTHROWS(region_input_padding_define(r)); } || requires(R const &r) {
		{ contiguous_range_padding_size(r) } noexcept -> ::std::same_as<::std::size_t>;
		requires FAST_IO_HERBCEPTIONS_NOTHROWS(contiguous_range_padding_size(r)); });

template <typename R>
concept cache_temporal_output_region =
	contiguous_output_region<R> &&
	(requires(R const &r) {
		{ region_cache_policy_define(r) } noexcept -> ::std::same_as<region_cache_policy>; } || requires {
		{
			region_cache_policy_define(::fast_io::io_reserve_type<char, ::std::remove_cvref_t<R>>)
		} noexcept -> ::std::same_as<region_cache_policy>; });

template <typename R>
concept commit_capable_region =
	region_output_device<R> && requires(R &r, ::std::size_t committed_bytes) {
		region_commit_define(r, committed_bytes);
	};

template <typename R>
concept sliceable_input_region =
	region_input_device<R> &&
	requires(R const &r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t len) {
		{ region_subregion_define(r, off, sdir, len) } -> region_input_device;
	};

template <typename R>
concept sliceable_output_region =
	region_output_device<R> &&
	requires(R &r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t len) {
		{ region_subregion_define(r, off, sdir, len) } -> region_output_device;
	};

template <typename R>
concept sliceable_io_region = sliceable_input_region<R> && sliceable_output_region<R>;

template <typename T>
concept buffered_stream_input_device =
	stream_input_device<T> &&
	requires(::std::remove_reference_t<T> &v) {
		requires ::fast_io::operations::decay::defines::has_ibuffer_basic_operations<
			decltype(details::stream_in_normalize(v))>;
	};

template <typename T>
concept buffered_stream_output_device =
	stream_output_device<T> &&
	requires(::std::remove_reference_t<T> &v) {
		requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<
			decltype(details::stream_out_normalize(v))>;
	};

template <typename T>
concept buffered_stream_io_device = buffered_stream_input_device<T> && buffered_stream_output_device<T>;

template <typename T>
concept byte_seekable_stream_input_device =
	stream_input_device<T> && details::adl_byte_seekable_stream_input_atom<T>;

template <typename T>
concept element_seekable_stream_input_device =
	stream_input_device<T> && details::adl_element_seekable_stream_input_atom<T>;

template <typename T>
concept seekable_stream_input_device =
	byte_seekable_stream_input_device<T> || element_seekable_stream_input_device<T>;

template <typename T>
concept byte_seekable_stream_output_device =
	stream_output_device<T> && details::adl_byte_seekable_stream_output_atom<T>;

template <typename T>
concept element_seekable_stream_output_device =
	stream_output_device<T> && details::adl_element_seekable_stream_output_atom<T>;

template <typename T>
concept seekable_stream_output_device =
	byte_seekable_stream_output_device<T> || element_seekable_stream_output_device<T>;

template <typename T>
concept seekable_stream_io_device = seekable_stream_input_device<T> && seekable_stream_output_device<T>;

template <typename T>
concept vectored_stream_input_device =
	stream_input_device<T> && details::adl_vectored_stream_input_atom<T>;

template <typename T>
concept vectored_stream_output_device =
	stream_output_device<T> && details::adl_vectored_stream_output_atom<T>;

template <typename T>
concept vectored_stream_io_device = vectored_stream_input_device<T> && vectored_stream_output_device<T>;

template <typename R>
concept region_byte_input_device = region_input_device<R>;

template <typename R>
concept region_byte_output_device = region_output_device<R>;

template <typename T>
concept vectored_positioned_input_device =
	positioned_byte_input_device<T> && details::adl_vectored_positioned_input_atom<T>;

template <typename T>
concept vectored_positioned_output_device =
	positioned_byte_output_device<T> && details::adl_vectored_positioned_output_atom<T>;

template <typename T>
concept vectored_positioned_io_device =
	vectored_positioned_input_device<T> && vectored_positioned_output_device<T>;

template <typename R>
concept vectored_region_input_device =
	region_byte_input_device<R> && details::has_adl_region_vectored_read_ops<R>;

template <typename R>
concept vectored_region_output_device =
	region_byte_output_device<R> && details::has_adl_region_vectored_write_ops<R>;

template <typename R>
concept vectored_region_io_device =
	vectored_region_input_device<R> && vectored_region_output_device<R>;

template <typename InReg, typename OutReg, typename Engine>
concept direct_transcodable_region_pair =
	contiguous_input_region<InReg> && contiguous_output_region<OutReg> &&
	requires {
		typename ::std::remove_cvref_t<Engine>::from_value_type;
		typename ::std::remove_cvref_t<Engine>::to_value_type;
	};

template <typename Obs>
concept zero_copy_file_range_transmit_observer =
	requires(::std::remove_cvref_t<Obs> obs, ::std::int_least64_t *off_ptr, int out_fd, ::std::size_t len, bool &unsupported) {
		{ zero_copy_file_range_define(obs, off_ptr, out_fd, off_ptr, len, unsupported) } -> ::std::same_as<::std::ptrdiff_t>;
	};

} // namespace io

// =========================================================================
// 2B. Strongly-Typed `mnp` Transmit Controls (Single-Parameter & Scripted)
// =========================================================================

template <::fast_io::io_coordinate Coord>
struct transmit_src_pos_t
{
	using coordinate_type = ::std::remove_cvref_t<Coord>;
	coordinate_type coord;
};

template <::fast_io::io_coordinate Coord>
struct transmit_dst_pos_t
{
	using coordinate_type = ::std::remove_cvref_t<Coord>;
	coordinate_type coord;
};

struct transmit_transfer_bytes_t
{
	::std::uint_least64_t bytes{};
};

struct transmit_transfer_eof_t
{
	explicit constexpr transmit_transfer_eof_t() noexcept = default;
};

inline constexpr transmit_transfer_eof_t transmit_transfer_eof{};

template <::fast_io::io_coordinate InCoord, ::fast_io::io_coordinate OutCoord>
struct transmit_segment_desc_t
{
	using in_coordinate_type = ::std::remove_cvref_t<InCoord>;
	using out_coordinate_type = ::std::remove_cvref_t<OutCoord>;
	in_coordinate_type in_coord;
	out_coordinate_type out_coord;
	::std::uint_least64_t bytes{};
	bool until_eof{};
};

template <typename Engine>
struct transmit_transcode_via_t
{
	using engine_type = Engine;
	Engine engine;
};

namespace details
{

template <typename T>
inline constexpr bool is_transmit_src_pos_v = false;
template <typename C>
inline constexpr bool is_transmit_src_pos_v<transmit_src_pos_t<C>> = true;

template <typename T>
inline constexpr bool is_transmit_dst_pos_v = false;
template <typename C>
inline constexpr bool is_transmit_dst_pos_v<transmit_dst_pos_t<C>> = true;

template <typename T>
inline constexpr bool is_transmit_segment_desc_v = false;
template <typename IC, typename OC>
inline constexpr bool is_transmit_segment_desc_v<transmit_segment_desc_t<IC, OC>> = true;

template <typename T>
inline constexpr bool is_transmit_transcode_via_v = false;
template <typename E>
inline constexpr bool is_transmit_transcode_via_v<transmit_transcode_via_t<E>> = true;

} // namespace details

template <typename T>
concept transmit_src_pos_control = details::is_transmit_src_pos_v<::std::remove_cvref_t<T>>;

template <typename T>
concept transmit_dst_pos_control = details::is_transmit_dst_pos_v<::std::remove_cvref_t<T>>;

template <typename T>
concept transmit_transfer_bytes_control = ::std::same_as<::std::remove_cvref_t<T>, transmit_transfer_bytes_t>;

template <typename T>
concept transmit_transfer_eof_control = ::std::same_as<::std::remove_cvref_t<T>, transmit_transfer_eof_t>;

template <typename T>
concept transmit_segment_control = details::is_transmit_segment_desc_v<::std::remove_cvref_t<T>>;

template <typename T>
concept transmit_transcode_control = details::is_transmit_transcode_via_v<::std::remove_cvref_t<T>>;

template <typename T>
concept transmit_mnp_control =
	transmit_src_pos_control<T> ||
	transmit_dst_pos_control<T> ||
	transmit_transfer_bytes_control<T> ||
	transmit_transfer_eof_control<T> ||
	transmit_segment_control<T> ||
	transmit_transcode_control<T>;

namespace manipulators
{

using ::fast_io::transmit_transfer_eof;
inline constexpr ::fast_io::transmit_transfer_eof_t transfer_eof{};

template <::fast_io::io_coordinate Coord>
[[nodiscard]] inline constexpr ::fast_io::transmit_src_pos_t<::std::remove_cvref_t<Coord>>
src_pos(Coord const &coord) noexcept
{
	return {coord};
}

template <::fast_io::io_coordinate Coord>
[[nodiscard]] inline constexpr ::fast_io::transmit_dst_pos_t<::std::remove_cvref_t<Coord>>
dst_pos(Coord const &coord) noexcept
{
	return {coord};
}

[[nodiscard]] inline constexpr ::fast_io::transmit_transfer_bytes_t
transfer_bytes(::std::uint_least64_t n) noexcept
{
	return {n};
}

template <::fast_io::io_coordinate InCoord, ::fast_io::io_coordinate OutCoord>
[[nodiscard]] inline constexpr ::fast_io::transmit_segment_desc_t<
	::std::remove_cvref_t<InCoord>, ::std::remove_cvref_t<OutCoord>>
transmit_seg(InCoord const &in_c, OutCoord const &out_c, ::std::uint_least64_t n) noexcept
{
	return {in_c, out_c, n, false};
}

template <::fast_io::io_coordinate InCoord, ::fast_io::io_coordinate OutCoord>
[[nodiscard]] inline constexpr ::fast_io::transmit_segment_desc_t<
	::std::remove_cvref_t<InCoord>, ::std::remove_cvref_t<OutCoord>>
transmit_eof_seg(InCoord const &in_c, OutCoord const &out_c) noexcept
{
	return {in_c, out_c, 0u, true};
}

template <typename Engine>
[[nodiscard]] inline constexpr ::fast_io::transmit_transcode_via_t<::std::remove_cvref_t<Engine>>
transcode_via(Engine &&eng) noexcept(::std::is_nothrow_constructible_v<::std::remove_cvref_t<Engine>, Engine &&>)
{
	return {::fast_io::freestanding::forward<Engine>(eng)};
}

} // namespace manipulators

// =========================================================================
// 3. Direct Region Property Helpers
// =========================================================================

template <region_size_measurable R>
[[nodiscard]] inline constexpr ::std::size_t region_byte_size(R const &r) noexcept
{
	return region_size_define(r);
}

template <contiguous_input_region R>
[[nodiscard]] inline constexpr auto region_input_data(R const &r) noexcept
{
	return region_input_data_define(r);
}

template <contiguous_output_region R>
[[nodiscard]] inline constexpr auto region_output_data(R &r) noexcept
{
	return region_output_data_define(r);
}

template <contiguous_input_region R>
[[nodiscard]] inline constexpr ::std::size_t region_input_padding(R const &r) noexcept
{
	if constexpr (requires {
					  { region_input_padding_define(r) } noexcept -> ::std::same_as<::std::size_t>;
				  })
	{
		return region_input_padding_define(r);
	}
	else if constexpr (requires {
						   { contiguous_range_padding_size(r) } noexcept -> ::std::same_as<::std::size_t>;
					   })
	{
		return contiguous_range_padding_size(r) * sizeof(*region_input_data_define(r));
	}
	else
	{
		return 0u;
	}
}

template <typename R>
[[nodiscard]] inline constexpr region_cache_policy region_policy() noexcept
{
	using clean_t = ::std::remove_cvref_t<R>;
	if constexpr (requires {
					  { region_cache_policy_define(::fast_io::io_reserve_type<char, clean_t>) } noexcept
						  -> ::std::same_as<region_cache_policy>;
				  })
	{
		return region_cache_policy_define(::fast_io::io_reserve_type<char, clean_t>);
	}
	else
	{
		return region_cache_policy{};
	}
}

template <typename R>
[[nodiscard]] inline constexpr region_cache_policy region_policy(R const &r) noexcept
{
	if constexpr (requires {
					  { region_cache_policy_define(r) } noexcept -> ::std::same_as<region_cache_policy>;
				  })
	{
		return region_cache_policy_define(r);
	}
	else
	{
		return region_policy<R>();
	}
}

} // namespace fast_io
