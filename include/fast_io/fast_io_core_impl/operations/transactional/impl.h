#pragma once

/**
 * @file operations/transactional/impl.h
 * @brief Core & Freestanding Transactional Storage Engine:
 *        - Built-in `rollbackable_output_device` & `persistent_memory_region` providers
 *        - `basic_tx_endpoint` Stream (`S`), Positioned (`P`), and Region (`R`) adapters
 *        - Zero-Copy Compile-Time-Proven L1 `atomic_record` engine (`0` staging copy when bounded!)
 *        - Hardware-CRC32C Framed `tx::basic_write_batch` / `tx::write_batch` (Layer 4)
 *        - Low-level storage primitive operations in `fast_io::operations::tx` (`fast_io::tx::operations`)
 */

#include "isa_persist_crc32c.h"

namespace fast_io
{

// ============================================================================
// 1. Built-in Rollbackable Output & Persistent Memory Region Providers
// ============================================================================

template <::std::integral ch_type>
[[nodiscard]] inline constexpr ch_type *output_checkpoint_define(basic_obuffer_view<ch_type> &v) noexcept
{
	return v.curr_ptr;
}

template <::std::integral ch_type>
inline constexpr void output_rollback_define(basic_obuffer_view<ch_type> &v, ch_type *saved) noexcept
{
	v.curr_ptr = saved;
}

template <::std::integral ch_type>
[[nodiscard]] inline constexpr ch_type *output_checkpoint_define(basic_obuffer_view_ref<ch_type> v) noexcept
{
	return v.ptr->curr_ptr;
}

template <::std::integral ch_type>
inline constexpr void output_rollback_define(basic_obuffer_view_ref<ch_type> v, ch_type *saved) noexcept
{
	v.ptr->curr_ptr = saved;
}

template <::std::integral ch_type, ::std::size_t N, typename Alloc>
[[nodiscard]] inline constexpr ::std::size_t
output_checkpoint_define(basic_generic_dynamic_output_buffer<ch_type, N, Alloc> &b) noexcept
{
	return static_cast<::std::size_t>(b.curr_ptr - b.begin_ptr);
}

template <::std::integral ch_type, ::std::size_t N, typename Alloc>
inline constexpr void
output_rollback_define(basic_generic_dynamic_output_buffer<ch_type, N, Alloc> &b, ::std::size_t saved_off) noexcept
{
	if (b.begin_ptr != nullptr && saved_off <= static_cast<::std::size_t>(b.curr_ptr - b.begin_ptr))
	{
		b.curr_ptr = b.begin_ptr + saved_off;
	}
}

template <typename RegView>
	requires(::std::same_as<RegView, basic_oregion_view<typename RegView::value_type>> ||
			 ::std::same_as<RegView, basic_ioregion_view<typename RegView::value_type>>)
inline constexpr void region_persist_define(
	RegView &r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t len) noexcept
{
	if (r.begin_ptr == nullptr)
	{
		return;
	}
	::std::size_t const rsize{region_size_define(r)};
	::std::size_t resolved_off{};
	if (sdir == ::fast_io::seekdir::beg)
	{
		if (off < 0 || static_cast<::std::uintmax_t>(off) > static_cast<::std::uintmax_t>(rsize))
		{
			return;
		}
		resolved_off = static_cast<::std::size_t>(off);
	}
	else if (sdir == ::fast_io::seekdir::end)
	{
		if (off > 0)
		{
			return;
		}
		auto const neg_mag{static_cast<::std::uintmax_t>(0u) - static_cast<::std::uintmax_t>(off)};
		if (neg_mag > static_cast<::std::uintmax_t>(rsize))
		{
			return;
		}
		resolved_off = rsize - static_cast<::std::size_t>(neg_mag);
	}
	else
	{
		return;
	}
	if (len <= rsize - resolved_off)
	{
		FAST_IO_IF_NOT_CONSTEVAL
		{
			auto const *const p{reinterpret_cast<::std::byte const *>(r.begin_ptr) + resolved_off};
			::fast_io::details::tx_isa::isa_persist_memory(p, len);
		}
	}
}

namespace transactional
{

/** @brief RAII cursor rollback guard for any `rollbackable_output_device`. */
template <rollbackable_output_device Dev>
class rollback_guard
{
public:
	using checkpoint_type = ::std::remove_cvref_t<decltype(output_checkpoint_define(::std::declval<Dev &>()))>;

private:
	Dev *dev_ptr{};
	checkpoint_type saved{};
	bool committed{};

public:
	inline explicit constexpr rollback_guard(Dev &d) noexcept
		: dev_ptr(::fast_io::freestanding::addressof(d)), saved(output_checkpoint_define(d))
	{
	}

	rollback_guard(rollback_guard const &) = delete;
	rollback_guard &operator=(rollback_guard const &) = delete;

	inline constexpr void commit() noexcept
	{
		committed = true;
	}

	inline constexpr void rollback() noexcept
	{
		if (dev_ptr != nullptr && !committed)
		{
			output_rollback_define(*dev_ptr, saved);
			committed = true;
		}
	}

	inline constexpr ~rollback_guard() noexcept
	{
		if (dev_ptr != nullptr && !committed)
		{
			output_rollback_define(*dev_ptr, saved);
		}
	}
};

// ============================================================================
// 2. Layer 4: Hardware-CRC32C Framed `basic_write_batch` (`write_batch`)
// ============================================================================
// Wire Frame Layout (12-byte Little-Endian Header + Contiguous Payload):
//   Bytes [0..4)  : Masked CRC32C (`tx_isa::mask_crc32c(crc32c(bytes[8..end]))`)
//   Bytes [4..8)  : Payload byte length (`total_bytes - 12`, uint32 LE)
//   Bytes [8..12) : Logical record count (`uint32 LE`, included in CRC32C!)
//   Bytes [12..N) : Appended formatted or binary records

namespace details
{

[[nodiscard]] inline constexpr bool verify_write_batch_frame_impl(::std::byte const *first, ::std::size_t len) noexcept
{
	constexpr ::std::size_t hdr_bytes{12u};
	if (first == nullptr || len < hdr_bytes)
	{
		return false;
	}
	::std::uint_least32_t const expected_masked{::fast_io::details::load_le<::std::uint_least32_t>(first)};
	::std::uint_least32_t const psize{::fast_io::details::load_le<::std::uint_least32_t>(first + 4u)};
	if (static_cast<::std::size_t>(psize) != len - hdr_bytes)
	{
		return false;
	}
	::std::uint_least32_t const actual_crc{::fast_io::details::tx_isa::crc32c_compute(first + 8u, 4u + psize)};
	return ::fast_io::details::tx_isa::unmask_crc32c(expected_masked) == actual_crc;
}

} // namespace details

template <typename Allocator = ::fast_io::native_global_allocator>
class basic_write_batch
{
public:
	using char_type = char;
	using output_char_type = char;
	using allocator_type = Allocator;
	static inline constexpr ::std::size_t header_bytes{12u};
	static inline constexpr ::std::size_t inline_capacity{512u};

private:
	::fast_io::basic_generic_dynamic_output_buffer<char, inline_capacity, Allocator> buf{};
	::std::uint_least32_t rec_count{};
	bool sealed{};

	inline constexpr void ensure_header_reserved() noexcept
	{
		if (static_cast<::std::size_t>(buf.curr_ptr - buf.begin_ptr) < header_bytes)
		{
			for (::std::size_t i{static_cast<::std::size_t>(buf.curr_ptr - buf.begin_ptr)}; i < header_bytes; ++i)
			{
				*buf.curr_ptr++ = '\0';
			}
		}
	}

public:
	inline constexpr basic_write_batch() noexcept
	{
		ensure_header_reserved();
	}

	basic_write_batch(basic_write_batch const &) = delete;
	basic_write_batch &operator=(basic_write_batch const &) = delete;
	basic_write_batch(basic_write_batch &&) noexcept = default;
	basic_write_batch &operator=(basic_write_batch &&) noexcept = default;

	/** @brief Resets the batch to an empty 12-byte header in O(1) while reusing allocated capacity. */
	inline constexpr void clear() noexcept
	{
		buf.curr_ptr = buf.begin_ptr;
		rec_count = 0u;
		sealed = false;
		ensure_header_reserved();
	}

	inline constexpr void rollback() noexcept
	{
		clear();
	}

	[[nodiscard]] inline constexpr write_batch_savepoint savepoint() const noexcept
	{
		::std::size_t const off{static_cast<::std::size_t>(buf.curr_ptr - buf.begin_ptr)};
		return {off < header_bytes ? header_bytes : off, rec_count};
	}

	inline constexpr void rollback_to(write_batch_savepoint sp) noexcept
	{
		::std::size_t const cur_off{static_cast<::std::size_t>(buf.curr_ptr - buf.begin_ptr)};
		::std::size_t const target{sp.byte_offset < header_bytes ? header_bytes : sp.byte_offset};
		if (target <= cur_off)
		{
			buf.curr_ptr = buf.begin_ptr + target;
			rec_count = sp.record_count;
			sealed = false;
		}
	}

	inline constexpr void mark_dirty() noexcept
	{
		sealed = false;
	}

	inline constexpr void add_record(::std::uint_least32_t n = 1u) noexcept
	{
		rec_count += n;
		sealed = false;
	}

	/** @brief Appends a binary LevelDB-style Put record (`[tag=1][klen:le32][vlen:le32][key][val]`). */
	inline constexpr void put_raw(char const *key_ptr, ::std::size_t key_len,
								  char const *val_ptr, ::std::size_t val_len) noexcept
	{
		ensure_header_reserved();
		sealed = false;
		::std::size_t const avail{static_cast<::std::size_t>(buf.end_ptr - buf.curr_ptr)};
		if (key_len <= avail && val_len <= avail - key_len && 9u <= avail - key_len - val_len) [[likely]]
		{
			char *dst{buf.curr_ptr};
			dst[0] = static_cast<char>(1);
			::fast_io::details::store_le<::std::uint_least32_t>(dst + 1, static_cast<::std::uint_least32_t>(key_len));
			::fast_io::details::store_le<::std::uint_least32_t>(dst + 5, static_cast<::std::uint_least32_t>(val_len));
			dst += 9u;
			if (key_len != 0u)
			{
				::fast_io::details::non_overlapped_copy_n(key_ptr, key_len, dst);
				dst += key_len;
			}
			if (val_len != 0u)
			{
				::fast_io::details::non_overlapped_copy_n(val_ptr, val_len, dst);
				dst += val_len;
			}
			buf.curr_ptr = dst;
			++rec_count;
			return;
		}
		char rec_hdr[9];
		rec_hdr[0] = static_cast<char>(1);
		::fast_io::details::store_le<::std::uint_least32_t>(rec_hdr + 1, static_cast<::std::uint_least32_t>(key_len));
		::fast_io::details::store_le<::std::uint_least32_t>(rec_hdr + 5, static_cast<::std::uint_least32_t>(val_len));
		auto b_ref{output_stream_ref_define(buf)};
		::fast_io::operations::decay::write_all_decay(b_ref, rec_hdr, rec_hdr + 9);
		if (key_len != 0u)
		{
			::fast_io::operations::decay::write_all_decay(b_ref, key_ptr, key_ptr + key_len);
		}
		if (val_len != 0u)
		{
			::fast_io::operations::decay::write_all_decay(b_ref, val_ptr, val_ptr + val_len);
		}
		++rec_count;
	}

	template <typename K, typename V>
		requires(requires(K const &k) { k.data(); k.size(); } && requires(V const &v) { v.data(); v.size(); })
	inline constexpr void put(K const &key, V const &val) noexcept
	{
		put_raw(reinterpret_cast<char const *>(key.data()), static_cast<::std::size_t>(key.size()),
				reinterpret_cast<char const *>(val.data()), static_cast<::std::size_t>(val.size()));
	}

	template <::std::size_t NK, ::std::size_t NV>
	inline constexpr void put(char const (&key)[NK], char const (&val)[NV]) noexcept
	{
		put_raw(key, NK > 0u && key[NK - 1u] == '\0' ? (NK - 1u) : NK,
				val, NV > 0u && val[NV - 1u] == '\0' ? (NV - 1u) : NV);
	}

	/** @brief Appends a binary LevelDB-style Delete tombstone (`[tag=0][klen:le32][key]`). */
	inline constexpr void erase_raw(char const *key_ptr, ::std::size_t key_len) noexcept
	{
		ensure_header_reserved();
		sealed = false;
		::std::size_t const avail{static_cast<::std::size_t>(buf.end_ptr - buf.curr_ptr)};
		if (key_len <= avail && 5u <= avail - key_len) [[likely]]
		{
			char *dst{buf.curr_ptr};
			dst[0] = static_cast<char>(0);
			::fast_io::details::store_le<::std::uint_least32_t>(dst + 1, static_cast<::std::uint_least32_t>(key_len));
			dst += 5u;
			if (key_len != 0u)
			{
				::fast_io::details::non_overlapped_copy_n(key_ptr, key_len, dst);
				dst += key_len;
			}
			buf.curr_ptr = dst;
			++rec_count;
			return;
		}
		char rec_hdr[5];
		rec_hdr[0] = static_cast<char>(0);
		::fast_io::details::store_le<::std::uint_least32_t>(rec_hdr + 1, static_cast<::std::uint_least32_t>(key_len));
		auto b_ref{output_stream_ref_define(buf)};
		::fast_io::operations::decay::write_all_decay(b_ref, rec_hdr, rec_hdr + 5);
		if (key_len != 0u)
		{
			::fast_io::operations::decay::write_all_decay(b_ref, key_ptr, key_ptr + key_len);
		}
		++rec_count;
	}

	template <typename K>
		requires requires(K const &k) { k.data(); k.size(); }
	inline constexpr void erase(K const &key) noexcept
	{
		erase_raw(reinterpret_cast<char const *>(key.data()), static_cast<::std::size_t>(key.size()));
	}

	template <::std::size_t NK>
	inline constexpr void erase(char const (&key)[NK]) noexcept
	{
		erase_raw(key, NK > 0u && key[NK - 1u] == '\0' ? (NK - 1u) : NK);
	}

	[[nodiscard]] inline constexpr ::std::uint_least32_t record_count() const noexcept
	{
		return rec_count;
	}

	[[nodiscard]] inline constexpr ::std::size_t payload_size() const noexcept
	{
		::std::size_t const total{static_cast<::std::size_t>(buf.curr_ptr - buf.begin_ptr)};
		return total > header_bytes ? (total - header_bytes) : 0u;
	}

	[[nodiscard]] inline constexpr ::std::size_t frame_size() const noexcept
	{
		::std::size_t const total{static_cast<::std::size_t>(buf.curr_ptr - buf.begin_ptr)};
		return total < header_bytes ? header_bytes : total;
	}

	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return payload_size() == 0u && rec_count == 0u;
	}

	/** @brief Seals the 12-byte header with payload length, record count, and masked hardware CRC32C. */
	inline constexpr ::std::uint_least32_t seal() noexcept
	{
		ensure_header_reserved();
		::std::size_t const psize{payload_size()};
		::fast_io::details::store_le<::std::uint_least32_t>(buf.begin_ptr + 4u, static_cast<::std::uint_least32_t>(psize));
		::fast_io::details::store_le<::std::uint_least32_t>(buf.begin_ptr + 8u, rec_count);
		::std::uint_least32_t const crc{::fast_io::details::tx_isa::crc32c_compute(buf.begin_ptr + 8u, 4u + psize)};
		::std::uint_least32_t const masked{::fast_io::details::tx_isa::mask_crc32c(crc)};
		::fast_io::details::store_le<::std::uint_least32_t>(buf.begin_ptr, masked);
		sealed = true;
		return masked;
	}

	[[nodiscard]] inline constexpr char const *frame_data() noexcept
	{
		if (!sealed)
		{
			(void)seal();
		}
		return buf.begin_ptr;
	}

	[[nodiscard]] inline ::std::byte const *frame_bytes() noexcept
	{
		if (!sealed)
		{
			(void)seal();
		}
		return reinterpret_cast<::std::byte const *>(buf.begin_ptr);
	}

	/** @brief Verifies a serialized `write_batch` frame's length and masked CRC32C integrity. */
	[[nodiscard]] static inline constexpr bool verify_frame(::std::byte const *first, ::std::size_t len) noexcept
	{
		return details::verify_write_batch_frame_impl(first, len);
	}

	auto &underlying_buffer() noexcept
	{
		return buf;
	}
	auto const &underlying_buffer() const noexcept
	{
		return buf;
	}
};

using write_batch = basic_write_batch<::fast_io::native_global_allocator>;

template <typename Alloc>
struct basic_write_batch_ref
{
	using char_type = char;
	using output_char_type = char;
	basic_write_batch<Alloc> *ptr{};
};

template <typename Alloc>
inline constexpr basic_write_batch_ref<Alloc> output_stream_ref_define(basic_write_batch<Alloc> &b) noexcept
{
	return {__builtin_addressof(b)};
}

template <typename Alloc>
inline constexpr basic_write_batch_ref<Alloc> output_stream_ref_define(basic_write_batch_ref<Alloc> r) noexcept
{
	return r;
}

template <typename Alloc>
inline constexpr char *obuffer_begin(basic_write_batch_ref<Alloc> r) noexcept
{
	return r.ptr->underlying_buffer().begin_ptr + basic_write_batch<Alloc>::header_bytes;
}

template <typename Alloc>
inline constexpr char *obuffer_curr(basic_write_batch_ref<Alloc> r) noexcept
{
	r.ptr->mark_dirty();
	return r.ptr->underlying_buffer().curr_ptr;
}

template <typename Alloc>
inline constexpr char *obuffer_end(basic_write_batch_ref<Alloc> r) noexcept
{
	return r.ptr->underlying_buffer().end_ptr;
}

template <typename Alloc>
inline constexpr void obuffer_set_curr(basic_write_batch_ref<Alloc> r, char *p) noexcept
{
	r.ptr->mark_dirty();
	r.ptr->underlying_buffer().curr_ptr = p;
}

template <typename Alloc>
inline constexpr void output_stream_char_put_overflow_define(basic_write_batch_ref<Alloc> r, char ch) noexcept
{
	r.ptr->mark_dirty();
	::fast_io::operations::decay::char_put_decay(output_stream_ref_define(r.ptr->underlying_buffer()), ch);
}

template <typename Alloc>
inline constexpr void write_all_overflow_define(basic_write_batch_ref<Alloc> r, char const *f, char const *l) noexcept
{
	r.ptr->mark_dirty();
	write_all_overflow_define(output_stream_ref_define(r.ptr->underlying_buffer()), f, l);
}

template <typename Alloc>
inline void write_all_bytes_overflow_define(basic_write_batch_ref<Alloc> r, ::std::byte const *f, ::std::byte const *l) noexcept
{
	r.ptr->mark_dirty();
	write_all_overflow_define(
		output_stream_ref_define(r.ptr->underlying_buffer()), reinterpret_cast<char const *>(f), reinterpret_cast<char const *>(l));
}

template <typename Alloc>
[[nodiscard]] inline constexpr write_batch_savepoint output_checkpoint_define(basic_write_batch<Alloc> &b) noexcept
{
	return b.savepoint();
}

template <typename Alloc>
inline constexpr void output_rollback_define(basic_write_batch<Alloc> &b, write_batch_savepoint sp) noexcept
{
	b.rollback_to(sp);
}

template <typename Alloc>
[[nodiscard]] inline constexpr write_batch_savepoint output_checkpoint_define(basic_write_batch_ref<Alloc> r) noexcept
{
	return r.ptr->savepoint();
}

template <typename Alloc>
inline constexpr void output_rollback_define(basic_write_batch_ref<Alloc> r, write_batch_savepoint sp) noexcept
{
	r.ptr->rollback_to(sp);
}

} // namespace transactional

// ============================================================================
// 3. Low-Level Transactional Storage Operations (`fast_io::operations::tx`)
// ============================================================================

namespace operations::transactional
{

[[nodiscard]] inline ::fast_io::tx::persist_isa_kind active_persist_isa() noexcept
{
	return ::fast_io::details::tx_isa::active_persist_isa();
}

inline constexpr void persist_memory(void const *ptr, ::std::size_t bytes) noexcept
{
	::fast_io::details::tx_isa::isa_persist_memory(ptr, bytes);
}

inline constexpr void flush_cachelines_nofence(void const *ptr, ::std::size_t bytes) noexcept
{
	::fast_io::details::tx_isa::isa_flush_cachelines_nofence(ptr, bytes);
}

inline constexpr void memory_persist_fence() noexcept
{
	::fast_io::details::tx_isa::isa_memory_persist_fence();
}

template <typename T>
	requires(sizeof(T) == 1u && (::std::integral<T> || ::std::same_as<::std::remove_cv_t<T>, ::std::byte>))
[[nodiscard]] inline constexpr ::std::uint_least32_t crc32c(T const *data, ::std::size_t len) noexcept
{
	return ::fast_io::details::tx_isa::crc32c_compute(data, len);
}

[[nodiscard]] inline constexpr ::std::uint_least32_t mask_crc32c(::std::uint_least32_t crc) noexcept
{
	return ::fast_io::details::tx_isa::mask_crc32c(crc);
}

[[nodiscard]] inline constexpr ::std::uint_least32_t unmask_crc32c(::std::uint_least32_t masked) noexcept
{
	return ::fast_io::details::tx_isa::unmask_crc32c(masked);
}

template <typename Dev>
	requires ::fast_io::tx::rollbackable_output_device<::std::remove_cvref_t<Dev>>
[[nodiscard]] inline constexpr auto checkpoint(Dev &dev) noexcept
{
	return output_checkpoint_define(dev);
}

template <typename Dev, typename Cp>
	requires ::fast_io::tx::rollbackable_output_device<::std::remove_cvref_t<Dev>>
inline constexpr void rollback(Dev &dev, Cp cp) noexcept
{
	output_rollback_define(dev, cp);
}

template <typename Reg, ::fast_io::region_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::tx::persistent_memory_region<::std::remove_cvref_t<Reg>>)
inline constexpr void persist_region(Reg &&reg, Pos pos, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	auto &r{reg};
	::std::size_t const rsize{region_size_define(r)};
	::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
	if (!::fast_io::details::region_range_valid(rsize, offset, bytes)) [[unlikely]]
	{
		::fast_io::details::raise_region_overflow();
	}
	region_persist_define(r, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, bytes);
}

template <typename Reg, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::tx::persistent_memory_region<::std::remove_cvref_t<Reg>> &&
			 !::fast_io::region_coordinate<BadPos>)
inline constexpr void persist_region(Reg &&, BadPos &&, ::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::persist_region requires a mandatory single-argument region_coordinate (mnp::beg(off), mnp::end(off), or fpos); bare integers, mnp::dev_cur, and mnp::task_cur are forbidden.");

template <typename Reg, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<Reg>)
inline constexpr void persist_region(Reg &&, Off &&, Anchor &&, ::std::size_t)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::persist_region error: two-argument (offset, seekdir) positioning is removed; pass a single-argument region_coordinate (mnp::beg(off), mnp::end(off), or fpos).");

namespace details
{

template <typename Dev>
[[nodiscard]] inline constexpr decltype(auto) normalize_tx_sync_target(Dev &dev) noexcept
{
	if constexpr (requires { positioned_output_ref_define(dev); })
	{
		return positioned_output_ref_define(dev);
	}
	else if constexpr (requires { ::fast_io::operations::output_stream_ref(dev); })
	{
		return ::fast_io::operations::output_stream_ref(dev);
	}
	else
	{
		return (dev);
	}
}

template <::std::contiguous_iterator BatchIter, ::std::size_t StackCap = 64u>
struct write_batch_scatter_span
{
	using batch_alloc_type = typename ::std::remove_cvref_t<::std::iter_value_t<BatchIter>>::allocator_type;
	using sc_alloc = ::fast_io::typed_generic_allocator_adapter<batch_alloc_type, ::fast_io::io_scatter_t>;

	::fast_io::io_scatter_t stack_iov[StackCap];
	::fast_io::io_scatter_t *iov{};
	::std::size_t count{};
	::std::size_t total_bytes{};
	bool heap{};

	inline explicit write_batch_scatter_span(BatchIter first, ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
		: iov(n <= StackCap ? stack_iov : sc_alloc::allocate(n)),
		  count(n),
		  heap(n > StackCap)
	{
		for (::std::size_t i{}; i != n; ++i)
		{
			auto &b{first[static_cast<::std::ptrdiff_t>(i)]};
			iov[i] = {b.frame_bytes(), b.frame_size()};
			if (!::fast_io::details::region_checked_add(total_bytes, iov[i].len, total_bytes)) [[unlikely]]
			{
				if (heap && iov != nullptr)
				{
					sc_alloc::deallocate_n(iov, count);
					iov = nullptr;
				}
				::fast_io::details::raise_region_overflow();
			}
		}
	}

	write_batch_scatter_span(write_batch_scatter_span const &) = delete;
	write_batch_scatter_span &operator=(write_batch_scatter_span const &) = delete;

	inline ~write_batch_scatter_span() noexcept
	{
		if (heap && iov != nullptr)
		{
			sc_alloc::deallocate_n(iov, count);
		}
	}
};

} // namespace details

template <typename Dev>
[[nodiscard]] inline constexpr ::fast_io::tx::atomic_write_granularity atomic_write_limits(Dev const &dev) noexcept
{
	if constexpr (requires { { atomic_write_granularity_define(dev) } noexcept; })
	{
		return atomic_write_granularity_define(dev);
	}
	else if constexpr (requires { positioned_output_ref_define(const_cast<Dev &>(dev)); })
	{
		auto obs{positioned_output_ref_define(const_cast<Dev &>(dev))};
		if constexpr (requires { { atomic_write_granularity_define(obs) } noexcept; })
		{
			return atomic_write_granularity_define(obs);
		}
	}
	return {};
}

template <typename Dev>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void sync(Dev &&dev, ::fast_io::tx::durability_mode mode) FAST_IO_HERBCEPTIONS_THROWS
{
	if (mode == ::fast_io::tx::durability_mode::none)
	{
		return;
	}
	auto &raw{dev};
	using clean_dev_t = ::std::remove_cvref_t<Dev>;
	if constexpr (::fast_io::details::is_tx_endpoint_v<clean_dev_t>)
	{
		sync(raw.get(), mode);
	}
	else if constexpr (::fast_io::details::any_otranscoder_wrapper<clean_dev_t>)
	{
		if constexpr (::fast_io::details::any_stream_otranscoder<clean_dev_t>)
		{
			decltype(auto) norm{details::normalize_tx_sync_target(raw)};
			using norm_t = ::std::remove_cvref_t<decltype(norm)>;
			if constexpr (::fast_io::operations::decay::defines::output_stream_buffer_flush_dispatchable<norm_t>)
			{
				::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(norm);
			}
		}
		sync(::fast_io::details::transcoder_child_handle(raw), mode);
	}
	else if constexpr (::fast_io::tx::durable_sync_device<clean_dev_t>)
	{
		device_sync_define(raw, mode);
	}
	else
	{
		decltype(auto) norm{details::normalize_tx_sync_target(raw)};
		using norm_t = ::std::remove_cvref_t<decltype(norm)>;
		if constexpr (::fast_io::operations::decay::defines::output_stream_buffer_flush_dispatchable<norm_t> &&
					  !::fast_io::tx::durable_sync_device<norm_t>)
		{
			// Flush user-space buffer before kernel fsync/fdatasync if norm does not flush inside device_sync_define!
			::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(norm);
		}
		if constexpr (::fast_io::tx::durable_sync_device<norm_t>)
		{
			device_sync_define(norm, mode);
		}
		else if constexpr (requires { norm.native_handle(); } && requires { device_sync_define(norm.native_handle(), mode); })
		{
			auto nh{norm.native_handle()};
			device_sync_define(nh, mode);
		}
		else
		{
			if (mode == ::fast_io::tx::durability_mode::pmem_persist ||
				::fast_io::tx::persistent_memory_region<clean_dev_t>)
			{
				::fast_io::details::tx_isa::isa_memory_persist_fence();
			}
		}
	}
}

template <typename Dev>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void sync_data(Dev &&dev) FAST_IO_HERBCEPTIONS_THROWS
{
	sync(static_cast<Dev &&>(dev), ::fast_io::tx::durability_mode::data_only);
}

namespace details
{

template <typename Reg>
inline constexpr void complete_region_durability(
	Reg &r, ::std::size_t offset, ::std::size_t bytes, ::fast_io::tx::durability_mode mode) FAST_IO_HERBCEPTIONS_THROWS
{
	if (mode == ::fast_io::tx::durability_mode::pmem_persist)
	{
		if constexpr (::fast_io::tx::persistent_memory_region<::std::remove_cvref_t<Reg>>)
		{
			region_persist_define(r, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, bytes);
		}
	}
	else if (mode != ::fast_io::tx::durability_mode::none)
	{
		::fast_io::operations::transactional::sync(r, mode);
	}
}

} // namespace details

template <typename Dev>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void sync_all(Dev &&dev) FAST_IO_HERBCEPTIONS_THROWS
{
	sync(static_cast<Dev &&>(dev), ::fast_io::tx::durability_mode::full_metadata);
}

template <typename Dev>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void sync_physical(Dev &&dev) FAST_IO_HERBCEPTIONS_THROWS
{
	sync(static_cast<Dev &&>(dev), ::fast_io::tx::durability_mode::full_physical);
}

template <typename Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void sync_range(Dev &&dev, Pos pos, ::std::size_t bytes,
					   ::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::data_only)
	FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::pin_positioned_device_pair<true>(dev, pos)};
	if (mode == ::fast_io::tx::durability_mode::none || bytes == 0u)
	{
		return;
	}
	auto &raw{dev};
	if constexpr (::fast_io::tx::range_durable_device<::std::remove_cvref_t<Dev>>)
	{
		device_sync_range_define(raw, off, sdir, bytes, mode);
	}
	else
	{
		decltype(auto) obs{::fast_io::details::positioned_out_normalize(raw)};
		using obs_t = ::std::remove_cvref_t<decltype(obs)>;
		if constexpr (::fast_io::tx::range_durable_device<obs_t>)
		{
			device_sync_range_define(obs, off, sdir, bytes, mode);
		}
		else
		{
			sync(raw, mode);
		}
	}
}

template <typename Dev, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<Dev> && !::fast_io::positioned_coordinate<BadPos>)
inline void sync_range(Dev &&, BadPos &&, ::std::size_t,
					   ::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::data_only)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::sync_range requires a mandatory single-argument positioned_coordinate (mnp::beg(off), mnp::dev_cur(off), mnp::end(off), or fpos); bare integers and mnp::task_cur are forbidden.");

template <typename Dev, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void sync_range(Dev &&, Off &&, Anchor &&, ::std::size_t,
					   ::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::data_only)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::sync_range error: two-argument (offset, seekdir) positioning is removed; pass a single-argument positioned_coordinate (mnp::beg(off), mnp::dev_cur(off), mnp::end(off), or fpos).");

template <typename Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Dev>>)
inline void atomic_pwrite_all_bytes(
	Dev &&dev, Pos pos, ::std::byte const *first, ::std::byte const *last,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::pin_positioned_device_pair<true>(dev, pos)};
	decltype(auto) obs{::fast_io::details::positioned_out_normalize(dev)};
	using obs_t = ::std::remove_cvref_t<decltype(obs)>;
	static_assert(::fast_io::tx::atomic_positioned_output_device<obs_t>,
				  "Endpoint does not provide atomic_pwrite_all_bytes_define for untorn positioned writes.");
	atomic_pwrite_all_bytes_define(obs, first, last, off, sdir, mode);
}

template <typename Dev, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Dev>> &&
			 !::fast_io::positioned_coordinate<BadPos>)
inline void atomic_pwrite_all_bytes(
	Dev &&, BadPos &&, ::std::byte const *, ::std::byte const *,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_pwrite_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg(off), mnp::dev_cur(off), mnp::end(off), or fpos); bare integers and mnp::task_cur are forbidden.");

template <typename Dev, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void atomic_pwrite_all_bytes(
	Dev &&, Off &&, Anchor &&, ::std::byte const *, ::std::byte const *,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_pwrite_all_bytes error: two-argument (offset, seekdir) positioning is removed; pass a single-argument positioned_coordinate.");

template <typename Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Dev>>)
inline void atomic_pwrite_all_bytes(
	Dev &&dev, Pos pos, void const *src, ::std::size_t bytes,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *const p{static_cast<::std::byte const *>(src)};
	atomic_pwrite_all_bytes(static_cast<Dev &&>(dev), pos, p, p + bytes, mode);
}

template <typename Dev, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Dev>> &&
			 !::fast_io::positioned_coordinate<BadPos>)
inline void atomic_pwrite_all_bytes(
	Dev &&, BadPos &&, void const *, ::std::size_t,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_pwrite_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg(off), mnp::dev_cur(off), mnp::end(off), or fpos); bare integers and mnp::task_cur are forbidden.");

template <typename Dev, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void atomic_pwrite_all_bytes(
	Dev &&, Off &&, Anchor &&, void const *, ::std::size_t,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_pwrite_all_bytes error: two-argument (offset, seekdir) positioning is removed; pass a single-argument positioned_coordinate.");

template <typename Dev, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Dev>>)
inline void scatter_atomic_pwrite_all_bytes(
	Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [off, sdir]{::fast_io::details::pin_positioned_device_pair<true>(dev, pos)};
	decltype(auto) obs{::fast_io::details::positioned_out_normalize(dev)};
	using obs_t = ::std::remove_cvref_t<decltype(obs)>;
	static_assert(::fast_io::tx::vectored_atomic_positioned_output_device<obs_t>,
				  "Endpoint does not provide scatter_atomic_pwrite_all_bytes_define.");
	scatter_atomic_pwrite_all_bytes_define(obs, scs, n, off, sdir, mode);
}

template <typename Dev, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Dev>> &&
			 !::fast_io::positioned_coordinate<BadPos>)
inline void scatter_atomic_pwrite_all_bytes(
	Dev &&, BadPos &&, ::fast_io::io_scatter_t const *, ::std::size_t,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::scatter_atomic_pwrite_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg(off), mnp::dev_cur(off), mnp::end(off), or fpos); bare integers and mnp::task_cur are forbidden.");

template <typename Dev, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<Dev>)
inline void scatter_atomic_pwrite_all_bytes(
	Dev &&, Off &&, Anchor &&, ::fast_io::io_scatter_t const *, ::std::size_t,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::scatter_atomic_pwrite_all_bytes error: two-argument (offset, seekdir) positioning is removed; pass a single-argument positioned_coordinate.");

template <typename Reg, ::fast_io::region_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::region_byte_output_device<::std::remove_cvref_t<Reg>>)
inline void atomic_rwrite_all_bytes(
	Reg &&reg, Pos pos, ::std::byte const *first, ::std::byte const *last,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	auto &r{reg};
	::std::size_t const rsize{region_size_define(r)};
	::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
	::std::size_t const len{static_cast<::std::size_t>(last - first)};
	if (!::fast_io::details::region_range_valid(rsize, offset, len)) [[unlikely]]
	{
		::fast_io::details::raise_region_overflow();
	}
	if constexpr (::fast_io::tx::atomic_region_output_device<::std::remove_cvref_t<Reg>>)
	{
		atomic_rwrite_all_bytes_define(r, static_cast<::fast_io::intfpos_t>(offset), ::fast_io::seekdir::beg, first, last, mode);
	}
	else if constexpr (::fast_io::contiguous_output_region<::std::remove_cvref_t<Reg>>)
	{
		// Contiguous memory / PMEM region: validate natural power-of-two alignment for untorn cacheline/page write!
		if (len == 0u || (len & (len - 1u)) != 0u || (offset & (len - 1u)) != 0u) [[unlikely]]
		{
			::fast_io::details::raise_region_invalid();
		}
		::fast_io::operations::rwrite_all_bytes(r, ::fast_io::mnp::beg(offset), first, last);
		details::complete_region_durability(r, offset, len, mode);
	}
	else
	{
		::fast_io::details::raise_region_invalid();
	}
}

template <typename Reg, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::region_byte_output_device<::std::remove_cvref_t<Reg>> &&
			 !::fast_io::region_coordinate<BadPos>)
inline void atomic_rwrite_all_bytes(
	Reg &&, BadPos &&, ::std::byte const *, ::std::byte const *,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_rwrite_all_bytes requires a mandatory single-argument region_coordinate (mnp::beg(off), mnp::end(off), or fpos); bare integers, mnp::dev_cur, and mnp::task_cur are forbidden.");

template <typename Reg, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<Reg>)
inline void atomic_rwrite_all_bytes(
	Reg &&, Off &&, Anchor &&, ::std::byte const *, ::std::byte const *,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_rwrite_all_bytes error: two-argument (offset, seekdir) positioning is removed; pass a single-argument region_coordinate.");

template <typename Reg, ::fast_io::region_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::region_byte_output_device<::std::remove_cvref_t<Reg>>)
inline void atomic_rwrite_all_bytes(
	Reg &&reg, Pos pos, void const *src, ::std::size_t bytes,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *const p{static_cast<::std::byte const *>(src)};
	atomic_rwrite_all_bytes(static_cast<Reg &&>(reg), pos, p, p + bytes, mode);
}

template <typename Reg, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::region_byte_output_device<::std::remove_cvref_t<Reg>> &&
			 !::fast_io::region_coordinate<BadPos>)
inline void atomic_rwrite_all_bytes(
	Reg &&, BadPos &&, void const *, ::std::size_t,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_rwrite_all_bytes requires a mandatory single-argument region_coordinate (mnp::beg(off), mnp::end(off), or fpos); bare integers, mnp::dev_cur, and mnp::task_cur are forbidden.");

template <typename Reg, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<Reg>)
inline void atomic_rwrite_all_bytes(
	Reg &&, Off &&, Anchor &&, void const *, ::std::size_t,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_rwrite_all_bytes error: two-argument (offset, seekdir) positioning is removed; pass a single-argument region_coordinate.");

/** @brief Seals `batch` (CRC32C + header) and commits it to a Stream output device in a single write. */
template <typename Alloc, typename OutS>
	requires(!::fast_io::async::details::has_async_intent<OutS> &&
			 ::fast_io::stream_output_device<::std::remove_cvref_t<OutS>>)
inline ::std::size_t commit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &batch, OutS &&out_s,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *const p{batch.frame_bytes()};
	::std::size_t const n{batch.frame_size()};
	::fast_io::operations::write_all_bytes(out_s, p, p + n);
	if (mode != ::fast_io::tx::durability_mode::none)
	{
		sync(out_s, mode);
	}
	return n;
}

/** @brief Seals `batch` and commits it to a Positioned output device (fusing `RWF_DSYNC`/`RWF_ATOMIC` into 1 syscall!). */
template <typename Alloc, typename OutP, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<OutP> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<OutP>>)
inline ::fast_io::intfpos_t pcommit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &batch, OutP &&out_p, Pos pos,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none,
	bool require_torn_safe = false) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const [offset, sdir]{::fast_io::details::pin_positioned_device_pair<true>(out_p, pos)};
	auto const *const p{batch.frame_bytes()};
	::std::size_t const n{batch.frame_size()};
	::fast_io::intfpos_t const next_off{::fast_io::details::positioned_offset_step_add(offset, sdir, n)};
	decltype(auto) obs{::fast_io::details::positioned_out_normalize(out_p)};
	using obs_t = ::std::remove_cvref_t<decltype(obs)>;
	if (require_torn_safe)
	{
		if constexpr (::fast_io::tx::atomic_positioned_output_device<obs_t>)
		{
			::fast_io::intfpos_t const abs_off{
				sdir == ::fast_io::seekdir::beg
					? offset
					: ::fast_io::details::resolve_positioned_byte_offset_norm<true>(obs, ::fast_io::fpos(offset, sdir))};
			atomic_pwrite_all_bytes_define(obs, p, p + n, abs_off, ::fast_io::seekdir::beg, mode);
			return ::fast_io::details::positioned_offset_add(abs_off, n);
		}
		else
		{
			::fast_io::details::raise_region_invalid();
		}
	}
	if (mode != ::fast_io::tx::durability_mode::none)
	{
		if constexpr (::fast_io::tx::fused_durable_positioned_output_device<obs_t>)
		{
			::fast_io::intfpos_t const abs_off{
				sdir == ::fast_io::seekdir::beg
					? offset
					: ::fast_io::details::resolve_positioned_byte_offset_norm<true>(obs, ::fast_io::fpos(offset, sdir))};
			durable_pwrite_all_bytes_define(obs, p, p + n, abs_off, ::fast_io::seekdir::beg, mode);
			return ::fast_io::details::positioned_offset_add(abs_off, n);
		}
	}
	::fast_io::details::p_write_all_bytes_norm(obs, p, p + n, offset, sdir);
	if (mode != ::fast_io::tx::durability_mode::none)
	{
		sync(obs, mode);
	}
	return next_off;
}

template <typename Alloc, typename OutP, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<OutP> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<OutP>> &&
			 !::fast_io::positioned_coordinate<BadPos>)
inline ::fast_io::intfpos_t pcommit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &, OutP &&, BadPos &&,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none,
	bool = false)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::pcommit_batch requires a mandatory single-argument positioned_coordinate (mnp::beg(off), mnp::dev_cur(off), mnp::end(off), or fpos); bare integers and mnp::task_cur are forbidden.");

template <typename Alloc, typename OutP, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<OutP>)
inline ::fast_io::intfpos_t pcommit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &, OutP &&, Off &&, Anchor &&,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none,
	bool = false)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::pcommit_batch error: two-argument (offset, seekdir) positioning is removed; pass a single-argument positioned_coordinate.");

/** @brief Seals `batch` and commits it into a bounded Region (`0` target bytes mutated if `frame_size() > avail`!). */
template <typename Alloc, typename OutR, ::fast_io::region_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<OutR> &&
			 ::fast_io::region_byte_output_device<::std::remove_cvref_t<OutR>>)
inline ::std::size_t rcommit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &batch, OutR &&out_r, Pos pos,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none,
	bool require_torn_safe = false) FAST_IO_HERBCEPTIONS_THROWS
{
	auto &r{out_r};
	::std::size_t const rsize{region_size_define(r)};
	::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
	::std::size_t const n{batch.frame_size()};
	if (!::fast_io::details::region_range_valid(rsize, offset, n)) [[unlikely]]
	{
		::fast_io::details::raise_region_overflow();
	}
	auto const *const p{batch.frame_bytes()};
	if (require_torn_safe)
	{
		atomic_rwrite_all_bytes(r, ::fast_io::mnp::beg(offset), p, p + n, mode);
		return offset + n;
	}
	::fast_io::operations::rwrite_all_bytes(r, ::fast_io::mnp::beg(offset), p, p + n);
	details::complete_region_durability(r, offset, n, mode);
	return offset + n;
}

template <typename Alloc, typename OutR, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<OutR> &&
			 ::fast_io::region_byte_output_device<::std::remove_cvref_t<OutR>> &&
			 !::fast_io::region_coordinate<BadPos>)
inline ::std::size_t rcommit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &, OutR &&, BadPos &&,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none,
	bool = false)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::rcommit_batch requires a mandatory single-argument region_coordinate (mnp::beg(off), mnp::end(off), or fpos); bare integers, mnp::dev_cur, and mnp::task_cur are forbidden.");

template <typename Alloc, typename OutR, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<OutR>)
inline ::std::size_t rcommit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &, OutR &&, Off &&, Anchor &&,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none,
	bool = false)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::rcommit_batch error: two-argument (offset, seekdir) positioning is removed; pass a single-argument region_coordinate.");

/** @brief Zero-copy Vectored Group-Commit: seals `[first, last)` batches and commits all frames in ONE `pwritev2(..., RWF_DSYNC)`! */
template <::std::contiguous_iterator BatchIter, typename OutP, ::fast_io::positioned_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<OutP> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<OutP>>)
inline ::fast_io::intfpos_t pcommit_batches(
	BatchIter first, BatchIter last, OutP &&out_p, Pos pos,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::data_only,
	bool require_torn_safe = false) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::intfpos_t const offset{::fast_io::details::resolve_positioned_byte_offset<true>(out_p, pos)};
	::std::size_t const count{static_cast<::std::size_t>(last - first)};
	if (count == 0u)
	{
		if (mode != ::fast_io::tx::durability_mode::none)
		{
			sync(out_p, mode);
		}
		return offset;
	}
	if (count == 1u)
	{
		return pcommit_batch(*first, ::fast_io::freestanding::forward<OutP>(out_p), ::fast_io::mnp::beg(offset), mode, require_torn_safe);
	}
	details::write_batch_scatter_span<BatchIter, 64u> span{first, count};
	::fast_io::intfpos_t const next_off{::fast_io::details::positioned_offset_add(offset, span.total_bytes)};
	decltype(auto) obs{::fast_io::details::positioned_out_normalize(out_p)};
	using obs_t = ::std::remove_cvref_t<decltype(obs)>;
	if (require_torn_safe)
	{
		if constexpr (::fast_io::tx::vectored_atomic_positioned_output_device<obs_t>)
		{
			scatter_atomic_pwrite_all_bytes_define(obs, span.iov, count, offset, ::fast_io::seekdir::beg, mode);
			return next_off;
		}
		else
		{
			::fast_io::details::raise_region_invalid();
		}
	}
	if (mode != ::fast_io::tx::durability_mode::none)
	{
		if constexpr (::fast_io::tx::vectored_fused_durable_positioned_output_device<obs_t>)
		{
			durable_scatter_pwrite_all_bytes_define(obs, span.iov, count, offset, ::fast_io::seekdir::beg, mode);
			return next_off;
		}
	}
	::fast_io::operations::scatter_pwrite_all_bytes(out_p, ::fast_io::mnp::beg(offset), span.iov, count);
	if (mode != ::fast_io::tx::durability_mode::none)
	{
		sync(obs, mode);
	}
	return next_off;
}

template <::std::contiguous_iterator BatchIter, typename OutP, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<OutP> &&
			 ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<OutP>> &&
			 !::fast_io::positioned_coordinate<BadPos>)
inline ::fast_io::intfpos_t pcommit_batches(
	BatchIter, BatchIter, OutP &&, BadPos &&,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::data_only,
	bool = false)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::pcommit_batches requires a mandatory single-argument positioned_coordinate (mnp::beg(off), mnp::dev_cur(off), mnp::end(off), or fpos); bare integers and mnp::task_cur are forbidden.");

template <::std::contiguous_iterator BatchIter, typename OutP, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<OutP>)
inline ::fast_io::intfpos_t pcommit_batches(
	BatchIter, BatchIter, OutP &&, Off &&, Anchor &&,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::data_only,
	bool = false)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::pcommit_batches error: two-argument (offset, seekdir) positioning is removed; pass a single-argument positioned_coordinate.");

/** @brief Bounded Region Group-Commit: verifies total group size BEFORE writing any byte, then commits `[first, last)` into `out_r`. */
template <::std::contiguous_iterator BatchIter, typename OutR, ::fast_io::region_coordinate Pos>
	requires(!::fast_io::async::details::has_async_intent<OutR> &&
			 ::fast_io::region_byte_output_device<::std::remove_cvref_t<OutR>>)
inline ::std::size_t rcommit_batches(
	BatchIter first, BatchIter last, OutR &&out_r, Pos pos,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none,
	bool require_torn_safe = false) FAST_IO_HERBCEPTIONS_THROWS
{
	auto &r{out_r};
	::std::size_t const rsize{region_size_define(r)};
	::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
	::std::size_t const count{static_cast<::std::size_t>(last - first)};
	if (count == 0u)
	{
		if (offset > rsize) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
		if (mode != ::fast_io::tx::durability_mode::none && mode != ::fast_io::tx::durability_mode::pmem_persist)
		{
			sync(r, mode);
		}
		return offset;
	}
	if (count == 1u)
	{
		return rcommit_batch(*first, ::fast_io::freestanding::forward<OutR>(out_r), ::fast_io::mnp::beg(offset), mode, require_torn_safe);
	}
	details::write_batch_scatter_span<BatchIter, 64u> span{first, count};
	if (!::fast_io::details::region_range_valid(rsize, offset, span.total_bytes)) [[unlikely]]
	{
		::fast_io::details::raise_region_overflow();
	}
	if (require_torn_safe)
	{
		if constexpr (requires {
						  r.native_observer();
						  r.file_offset();
					  })
		{
			auto obs{r.native_observer()};
			if constexpr (::fast_io::tx::vectored_atomic_positioned_output_device<decltype(obs)>)
			{
				::std::uint_least64_t abs_u64{};
				if (!::fast_io::details::region_checked_add_u64(
						static_cast<::std::uint_least64_t>(r.file_offset()),
						static_cast<::std::uint_least64_t>(offset), abs_u64) ||
					!::fast_io::details::region_fits_intfpos(abs_u64)) [[unlikely]]
				{
					::fast_io::details::raise_region_overflow();
				}
				scatter_atomic_pwrite_all_bytes_define(
					obs, span.iov, count, static_cast<::fast_io::intfpos_t>(abs_u64), ::fast_io::seekdir::beg, mode);
				return offset + span.total_bytes;
			}
		}
		::fast_io::details::raise_region_invalid();
	}
	::fast_io::operations::scatter_rwrite_all_bytes(r, ::fast_io::mnp::beg(offset), span.iov, count);
	details::complete_region_durability(r, offset, span.total_bytes, mode);
	return offset + span.total_bytes;
}

template <::std::contiguous_iterator BatchIter, typename OutR, typename BadPos>
	requires(!::fast_io::async::details::has_async_intent<OutR> &&
			 ::fast_io::region_byte_output_device<::std::remove_cvref_t<OutR>> &&
			 !::fast_io::region_coordinate<BadPos>)
inline ::std::size_t rcommit_batches(
	BatchIter, BatchIter, OutR &&, BadPos &&,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none,
	bool = false)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::rcommit_batches requires a mandatory single-argument region_coordinate (mnp::beg(off), mnp::end(off), or fpos); bare integers, mnp::dev_cur, and mnp::task_cur are forbidden.");

template <::std::contiguous_iterator BatchIter, typename OutR, typename Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(!::fast_io::async::details::has_async_intent<OutR>)
inline ::std::size_t rcommit_batches(
	BatchIter, BatchIter, OutR &&, Off &&, Anchor &&,
	::fast_io::tx::durability_mode = ::fast_io::tx::durability_mode::none,
	bool = false)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::rcommit_batches error: two-argument (offset, seekdir) positioning is removed; pass a single-argument region_coordinate.");

[[nodiscard]] inline constexpr bool verify_batch_frame(::std::byte const *first, ::std::size_t len) noexcept
{
	return ::fast_io::tx::details::verify_write_batch_frame_impl(first, len);
}

} // namespace operations::transactional

namespace operations
{
namespace tx = transactional;
} // namespace operations

namespace transactional
{
namespace operations = ::fast_io::operations::transactional;
} // namespace transactional

namespace manipulators::transactional::details
{

/** @brief Canonicalizes `mnp::tx::*(mnp::async(ep))` -> `mnp::async(mnp::tx::*(ep))` at the C++ type level! */
template <::fast_io::tx::tx_spec Spec, typename Selection, typename Inner>
struct tx_endpoint_wrap_traits<Spec, ::fast_io::manipulators::basic_async<Selection, Inner>>
{
	template <typename Ep>
	[[nodiscard]] static inline constexpr auto wrap(Ep &&ep) noexcept
	{
		if constexpr (::std::is_lvalue_reference_v<Ep> || ::std::is_lvalue_reference_v<Inner>)
		{
			auto wrapped{wrap_tx_endpoint<Spec>(ep.get())};
			using wrapped_t = ::std::remove_cvref_t<decltype(wrapped)>;
			return ::fast_io::manipulators::basic_async<Selection, wrapped_t>{static_cast<wrapped_t &&>(wrapped)};
		}
		else
		{
			auto wrapped{wrap_tx_endpoint<Spec>(static_cast<Inner &&>(ep.get()))};
			using wrapped_t = ::std::remove_cvref_t<decltype(wrapped)>;
			return ::fast_io::manipulators::basic_async<Selection, wrapped_t>{static_cast<wrapped_t &&>(wrapped)};
		}
	}
};

/** @brief Canonicalizes `mnp::tx::*(mnp::parallel(pool, ep))` -> `mnp::parallel(pool, mnp::tx::*(ep))` at the C++ type level! */
template <::fast_io::tx::tx_spec Spec, typename SchedBind, typename Inner>
struct tx_endpoint_wrap_traits<Spec, ::fast_io::manipulators::basic_parallel_hint<SchedBind, Inner>>
{
	template <typename Ep>
	[[nodiscard]] static inline constexpr auto wrap(Ep &&ep) noexcept
	{
		if constexpr (::std::is_lvalue_reference_v<Ep> || ::std::is_lvalue_reference_v<Inner>)
		{
			auto wrapped{wrap_tx_endpoint<Spec>(ep.get())};
			using wrapped_t = ::std::remove_cvref_t<decltype(wrapped)>;
			return ::fast_io::manipulators::basic_parallel_hint<SchedBind, wrapped_t>{
				ep.sched_bind, static_cast<wrapped_t &&>(wrapped), ep.options};
		}
		else
		{
			auto wrapped{wrap_tx_endpoint<Spec>(static_cast<Inner &&>(ep.get()))};
			using wrapped_t = ::std::remove_cvref_t<decltype(wrapped)>;
			return ::fast_io::manipulators::basic_parallel_hint<SchedBind, wrapped_t>{
				ep.sched_bind, static_cast<wrapped_t &&>(wrapped), ep.options};
		}
	}
};

} // namespace manipulators::transactional::details

// ============================================================================
// 4. `basic_tx_endpoint<Spec, Handle>` Stream (`S`), Positioned (`P`), & Region (`R`) Protocol
// ============================================================================

template <typename Alloc>
inline constexpr ::std::true_type output_stream_immediate_define(
	::fast_io::io_type_t<::fast_io::tx::basic_write_batch_ref<Alloc>>) noexcept
{
	return {};
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
inline constexpr bool temporary_output_finish_enabled<::fast_io::details::basic_tx_endpoint<Spec, Handle>> = true;

namespace details
{

/** @brief Stream observer for `mnp::tx::*` wrapping a `rollbackable_output_device` (Zero-Copy + RAII rollback!). */
template <::fast_io::tx::tx_spec Spec, typename InnerRef>
struct tx_rollbackable_stream_observer
{
	using output_char_type = typename ::std::remove_cvref_t<InnerRef>::output_char_type;
	using char_type = output_char_type;
	using checkpoint_type = ::std::remove_cvref_t<decltype(output_checkpoint_define(::std::declval<InnerRef &>()))>;

	InnerRef inner;
	checkpoint_type saved_cp{};
	bool committed{};

	inline explicit constexpr tx_rollbackable_stream_observer(InnerRef ref) noexcept
		: inner(ref), saved_cp(output_checkpoint_define(inner))
	{
	}

	tx_rollbackable_stream_observer(tx_rollbackable_stream_observer const &) = delete;
	tx_rollbackable_stream_observer &operator=(tx_rollbackable_stream_observer const &) = delete;

	inline constexpr tx_rollbackable_stream_observer(tx_rollbackable_stream_observer &&other) noexcept
		: inner(other.inner), saved_cp(other.saved_cp), committed(other.committed)
	{
		other.committed = true;
	}

	inline constexpr ~tx_rollbackable_stream_observer() noexcept
	{
		if (!committed)
		{
			output_rollback_define(inner, saved_cp);
		}
	}
};

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
inline constexpr tx_rollbackable_stream_observer<Spec, InnerRef> &
output_stream_ref_define(tx_rollbackable_stream_observer<Spec, InnerRef> &o) noexcept
{
	return o;
}

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<InnerRef>
inline constexpr auto *obuffer_begin(tx_rollbackable_stream_observer<Spec, InnerRef> &o) noexcept
{
	return obuffer_begin(o.inner);
}

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<InnerRef>
inline constexpr auto *obuffer_curr(tx_rollbackable_stream_observer<Spec, InnerRef> &o) noexcept
{
	return obuffer_curr(o.inner);
}

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<InnerRef>
inline constexpr auto *obuffer_end(tx_rollbackable_stream_observer<Spec, InnerRef> &o) noexcept
{
	return obuffer_end(o.inner);
}

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<InnerRef>
inline constexpr void obuffer_set_curr(tx_rollbackable_stream_observer<Spec, InnerRef> &o,
									   typename tx_rollbackable_stream_observer<Spec, InnerRef>::char_type *p) noexcept
{
	obuffer_set_curr(o.inner, p);
}

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<InnerRef>
inline constexpr void output_stream_char_put_overflow_define(
	tx_rollbackable_stream_observer<Spec, InnerRef> &o,
	typename tx_rollbackable_stream_observer<Spec, InnerRef>::char_type ch)
	FAST_IO_HERBCEPTIONS_THROWS
{
	using ch_t = typename tx_rollbackable_stream_observer<Spec, InnerRef>::char_type;
	if constexpr (::std::same_as<::std::remove_cvref_t<InnerRef>, ::fast_io::basic_obuffer_view_ref<ch_t>>)
	{
		// Fixed-capacity `basic_obuffer_view_ref` overflow under `atomic_record` raises deterministic overflow
		// rather than terminating, so ~tx_rollbackable_stream_observer rolls `curr_ptr` back to `saved_cp`!
		raise_region_overflow();
	}
	else
	{
		::fast_io::operations::decay::char_put_decay(o.inner, ch);
	}
}

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
inline constexpr void write_all_overflow_define(
	tx_rollbackable_stream_observer<Spec, InnerRef> &o,
	typename tx_rollbackable_stream_observer<Spec, InnerRef>::char_type const *f,
	typename tx_rollbackable_stream_observer<Spec, InnerRef>::char_type const *l) FAST_IO_HERBCEPTIONS_THROWS
{
	using ch_t = typename tx_rollbackable_stream_observer<Spec, InnerRef>::char_type;
	if constexpr (::std::same_as<::std::remove_cvref_t<InnerRef>, ::fast_io::basic_obuffer_view_ref<ch_t>>)
	{
		::std::size_t const req{static_cast<::std::size_t>(l - f)};
		::std::size_t const avail{static_cast<::std::size_t>(o.inner.ptr->end_ptr - o.inner.ptr->curr_ptr)};
		if (req > avail) [[unlikely]]
		{
			raise_region_overflow();
		}
		::fast_io::details::non_overlapped_copy_n(f, req, o.inner.ptr->curr_ptr);
		o.inner.ptr->curr_ptr += req;
	}
	else
	{
		::fast_io::operations::decay::write_all_decay(o.inner, f, l);
	}
}

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
	requires((Spec.durability == ::fast_io::tx::durability_mode::none ||
			  Spec.durability == ::fast_io::tx::durability_mode::pmem_persist) &&
			 requires {
				 {
					 output_stream_immediate_define(::fast_io::io_type<::std::remove_cvref_t<InnerRef>>)
				 } noexcept -> ::std::same_as<::std::true_type>;
			 })
inline constexpr ::std::true_type output_stream_immediate_define(
	::fast_io::io_type_t<tx_rollbackable_stream_observer<Spec, InnerRef>>) noexcept
{
	return {};
}

template <::fast_io::tx::tx_spec Spec, typename InnerRef>
inline constexpr void output_stream_finish_define(tx_rollbackable_stream_observer<Spec, InnerRef> &o)
#if defined(__HERBCEPTIONS__)
	throws(Spec.durability != ::fast_io::tx::durability_mode::none &&
		   Spec.durability != ::fast_io::tx::durability_mode::pmem_persist)
#endif
{
	if constexpr (Spec.durability == ::fast_io::tx::durability_mode::pmem_persist)
	{
		FAST_IO_IF_NOT_CONSTEVAL
		{
			if constexpr (requires { obuffer_curr(o.inner); })
			{
				auto const *const s_p{reinterpret_cast<::std::byte const *>(obuffer_begin(o.inner))};
				auto const *const e_p{reinterpret_cast<::std::byte const *>(obuffer_curr(o.inner))};
				if (e_p > s_p)
				{
					::fast_io::details::tx_isa::isa_persist_memory(s_p, static_cast<::std::size_t>(e_p - s_p));
				}
			}
		}
	}
	else if constexpr (Spec.durability != ::fast_io::tx::durability_mode::none)
	{
		::fast_io::operations::tx::sync(o.inner, Spec.durability);
	}
	o.committed = true;
}

/** @brief Stream observer for `mnp::tx::*` wrapping a non-rollbackable stream (64B SSO staging + atomic flush!). */
template <::fast_io::tx::tx_spec Spec, typename RawStream>
struct tx_staged_stream_observer
{
	using inner_ref_t = decltype(::fast_io::operations::output_stream_ref(::std::declval<RawStream &>()));
	using output_char_type = typename ::std::remove_cvref_t<inner_ref_t>::output_char_type;
	using char_type = output_char_type;

	RawStream *raw_ptr{};
	::fast_io::basic_generic_dynamic_output_buffer<char_type, 64u, ::fast_io::native_global_allocator> stage{};

	inline explicit constexpr tx_staged_stream_observer(RawStream &r) noexcept
		: raw_ptr(::fast_io::freestanding::addressof(r))
	{
	}
};

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr tx_staged_stream_observer<Spec, RawStream> &
output_stream_ref_define(tx_staged_stream_observer<Spec, RawStream> &o) noexcept
{
	return o;
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr auto *obuffer_begin(tx_staged_stream_observer<Spec, RawStream> &o) noexcept
{
	return o.stage.begin_ptr;
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr auto *obuffer_curr(tx_staged_stream_observer<Spec, RawStream> &o) noexcept
{
	return o.stage.curr_ptr;
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr auto *obuffer_end(tx_staged_stream_observer<Spec, RawStream> &o) noexcept
{
	return o.stage.end_ptr;
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr void obuffer_set_curr(tx_staged_stream_observer<Spec, RawStream> &o,
									   typename tx_staged_stream_observer<Spec, RawStream>::char_type *p) noexcept
{
	o.stage.curr_ptr = p;
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr void output_stream_char_put_overflow_define(
	tx_staged_stream_observer<Spec, RawStream> &o,
	typename tx_staged_stream_observer<Spec, RawStream>::char_type ch) noexcept
{
	::fast_io::operations::decay::char_put_decay(output_stream_ref_define(o.stage), ch);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr void write_all_overflow_define(
	tx_staged_stream_observer<Spec, RawStream> &o,
	typename tx_staged_stream_observer<Spec, RawStream>::char_type const *f,
	typename tx_staged_stream_observer<Spec, RawStream>::char_type const *l) noexcept
{
	write_all_overflow_define(output_stream_ref_define(o.stage), f, l);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline void output_stream_finish_define(tx_staged_stream_observer<Spec, RawStream> &o) FAST_IO_HERBCEPTIONS_THROWS
{
	auto ref{::fast_io::operations::output_stream_ref(*o.raw_ptr)};
	if (o.stage.curr_ptr != o.stage.begin_ptr)
	{
		::fast_io::operations::decay::write_all_decay(ref, o.stage.begin_ptr, o.stage.curr_ptr);
	}
	if constexpr (Spec.durability != ::fast_io::tx::durability_mode::none)
	{
		::fast_io::operations::tx::sync(*o.raw_ptr, Spec.durability);
	}
}

/** @brief Zero-staging stream observer for durability-only `mnp::tx::*` (`!Spec.atomic_record` & `!Spec.torn_safe`). */
template <::fast_io::tx::tx_spec Spec, typename RawStream>
struct tx_sync_stream_observer
{
	using inner_ref_t = decltype(::fast_io::operations::output_stream_ref(::std::declval<RawStream &>()));
	using output_char_type = typename ::std::remove_cvref_t<inner_ref_t>::output_char_type;
	using char_type = output_char_type;

	RawStream *raw_ptr{};
	inner_ref_t inner;

	inline explicit constexpr tx_sync_stream_observer(RawStream &r) noexcept
		: raw_ptr(::fast_io::freestanding::addressof(r)), inner(::fast_io::operations::output_stream_ref(r))
	{
	}
};

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr tx_sync_stream_observer<Spec, RawStream> &
output_stream_ref_define(tx_sync_stream_observer<Spec, RawStream> &o) noexcept
{
	return o;
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<
		typename tx_sync_stream_observer<Spec, RawStream>::inner_ref_t>
inline constexpr auto *obuffer_begin(tx_sync_stream_observer<Spec, RawStream> &o) noexcept
{
	return obuffer_begin(o.inner);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<
		typename tx_sync_stream_observer<Spec, RawStream>::inner_ref_t>
inline constexpr auto *obuffer_curr(tx_sync_stream_observer<Spec, RawStream> &o) noexcept
{
	return obuffer_curr(o.inner);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<
		typename tx_sync_stream_observer<Spec, RawStream>::inner_ref_t>
inline constexpr auto *obuffer_end(tx_sync_stream_observer<Spec, RawStream> &o) noexcept
{
	return obuffer_end(o.inner);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<
		typename tx_sync_stream_observer<Spec, RawStream>::inner_ref_t>
inline constexpr void obuffer_set_curr(
	tx_sync_stream_observer<Spec, RawStream> &o,
	typename tx_sync_stream_observer<Spec, RawStream>::char_type *p) noexcept
{
	obuffer_set_curr(o.inner, p);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
	requires ::fast_io::operations::decay::defines::has_obuffer_basic_operations<
		typename tx_sync_stream_observer<Spec, RawStream>::inner_ref_t>
inline constexpr void output_stream_char_put_overflow_define(
	tx_sync_stream_observer<Spec, RawStream> &o,
	typename tx_sync_stream_observer<Spec, RawStream>::char_type ch)
#if defined(__HERBCEPTIONS__)
	throws(throws(::fast_io::operations::decay::char_put_decay(o.inner, ch)))
#endif
{
	::fast_io::operations::decay::char_put_decay(o.inner, ch);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline constexpr void write_all_overflow_define(
	tx_sync_stream_observer<Spec, RawStream> &o,
	typename tx_sync_stream_observer<Spec, RawStream>::char_type const *f,
	typename tx_sync_stream_observer<Spec, RawStream>::char_type const *l)
#if defined(__HERBCEPTIONS__)
	throws(throws(::fast_io::operations::decay::write_all_decay(o.inner, f, l)))
#endif
{
	::fast_io::operations::decay::write_all_decay(o.inner, f, l);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline void write_all_bytes_overflow_define(
	tx_sync_stream_observer<Spec, RawStream> &o, ::std::byte const *f, ::std::byte const *l)
#if defined(__HERBCEPTIONS__)
	throws(throws(::fast_io::operations::decay::write_all_bytes_decay(o.inner, f, l)))
#endif
{
	::fast_io::operations::decay::write_all_bytes_decay(o.inner, f, l);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline void scatter_write_all_bytes_overflow_define(
	tx_sync_stream_observer<Spec, RawStream> &o, ::fast_io::io_scatter_t const *scs,
	::std::size_t n)
#if defined(__HERBCEPTIONS__)
	throws(throws(::fast_io::operations::decay::scatter_write_all_bytes_decay(o.inner, scs, n)))
#endif
{
	::fast_io::operations::decay::scatter_write_all_bytes_decay(o.inner, scs, n);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
	requires ::fast_io::operations::decay::defines::output_stream_buffer_flush_dispatchable<
		typename tx_sync_stream_observer<Spec, RawStream>::inner_ref_t>
inline constexpr void output_stream_buffer_flush_define(tx_sync_stream_observer<Spec, RawStream> &o)
#if defined(__HERBCEPTIONS__)
	throws(throws(::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(o.inner)))
#endif
{
	::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(o.inner);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
	requires ::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<
		typename tx_sync_stream_observer<Spec, RawStream>::inner_ref_t>
inline constexpr ::fast_io::intfpos_t output_stream_seek_bytes_define(
	tx_sync_stream_observer<Spec, RawStream> &o, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
#if defined(__HERBCEPTIONS__)
	throws(throws(::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(o.inner, off, sdir)))
#endif
{
	return ::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(o.inner, off, sdir);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
	requires ::fast_io::operations::decay::defines::output_stream_seek_dispatchable<
		typename tx_sync_stream_observer<Spec, RawStream>::inner_ref_t>
inline constexpr ::fast_io::intfpos_t output_stream_seek_define(
	tx_sync_stream_observer<Spec, RawStream> &o, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir)
#if defined(__HERBCEPTIONS__)
	throws(throws(::fast_io::operations::decay::output_stream_seek_decay_dispatch(o.inner, off, sdir)))
#endif
{
	return ::fast_io::operations::decay::output_stream_seek_decay_dispatch(o.inner, off, sdir);
}

template <::fast_io::tx::tx_spec Spec, typename RawStream>
inline void output_stream_finish_define(tx_sync_stream_observer<Spec, RawStream> &o)
#if defined(__HERBCEPTIONS__)
	throws(Spec.durability != ::fast_io::tx::durability_mode::none)
#endif
{
	if constexpr (Spec.durability != ::fast_io::tx::durability_mode::none)
	{
		::fast_io::operations::tx::sync(*o.raw_ptr, Spec.durability);
	}
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::stream_output_device<::std::remove_cvref_t<Handle>>
inline constexpr auto output_stream_ref_define(basic_tx_endpoint<Spec, Handle> &ep) noexcept
{
	auto &raw{ep.get()};
	using inner_ref_t = decltype(::fast_io::operations::output_stream_ref(raw));
	if constexpr (Spec.atomic_record && ::fast_io::tx::rollbackable_output_device<inner_ref_t>)
	{
		return tx_rollbackable_stream_observer<Spec, inner_ref_t>{::fast_io::operations::output_stream_ref(raw)};
	}
	else if constexpr (Spec.atomic_record || Spec.torn_safe)
	{
		return tx_staged_stream_observer<Spec, ::std::remove_reference_t<Handle>>{raw};
	}
	else
	{
		return tx_sync_stream_observer<Spec, ::std::remove_reference_t<Handle>>{raw};
	}
}

// ---- Positioned (`P`) CPOs on `basic_tx_endpoint<Spec, Handle>` ----

template <typename Obs>
consteval auto deduce_tx_positioned_char_tag() noexcept
{
	if constexpr (requires { typename Obs::output_char_type; })
	{
		return ::fast_io::io_type<typename Obs::output_char_type>;
	}
	else if constexpr (requires { typename Obs::char_type; })
	{
		return ::fast_io::io_type<typename Obs::char_type>;
	}
	else
	{
		return ::fast_io::io_type<char>;
	}
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::positioned_output_device<::std::remove_cvref_t<Handle>>
struct tx_positioned_observer
{
	static inline constexpr ::fast_io::tx::tx_spec spec{Spec};
	using inner_obs_type = ::std::remove_cvref_t<decltype(::fast_io::details::positioned_out_normalize(
		::std::declval<::std::remove_reference_t<Handle> &>()))>;
	using output_char_type = typename decltype(deduce_tx_positioned_char_tag<inner_obs_type>())::type;
	using char_type = output_char_type;

	inner_obs_type obs;
};

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::positioned_output_device<::std::remove_cvref_t<Handle>>
inline constexpr tx_positioned_observer<Spec, Handle>
positioned_output_ref_define(basic_tx_endpoint<Spec, Handle> &ep) noexcept
{
	return {::fast_io::details::positioned_out_normalize(ep.get())};
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::positioned_output_device<::std::remove_cvref_t<Handle>>
inline constexpr tx_positioned_observer<Spec, Handle>
positioned_output_ref_define(tx_positioned_observer<Spec, Handle> o) noexcept
{
	return o;
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::positioned_output_device<::std::remove_cvref_t<Handle>>
struct nonmutating_stream_offset_traits<tx_positioned_observer<Spec, Handle>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline constexpr bool
	try_query_cur_bytes(tx_positioned_observer<Spec, Handle> &o, ::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		return ::fast_io::details::try_query_nonmutating_cur_bytes<true>(o.obs, out);
	}

	[[nodiscard]] static inline constexpr bool
	try_query_end_bytes(tx_positioned_observer<Spec, Handle> &o, ::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		return ::fast_io::details::try_query_nonmutating_end_bytes<true>(o.obs, out);
	}
};

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::positioned_output_device<::std::remove_cvref_t<Handle>>
struct nonmutating_stream_offset_traits<basic_tx_endpoint<Spec, Handle>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline constexpr bool
	try_query_cur_bytes(basic_tx_endpoint<Spec, Handle> &ep, ::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		decltype(auto) obs{::fast_io::details::positioned_out_normalize(ep.get())};
		return ::fast_io::details::try_query_nonmutating_cur_bytes<true>(obs, out);
	}

	[[nodiscard]] static inline constexpr bool
	try_query_end_bytes(basic_tx_endpoint<Spec, Handle> &ep, ::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		decltype(auto) obs{::fast_io::details::positioned_out_normalize(ep.get())};
		return ::fast_io::details::try_query_nonmutating_end_bytes<true>(obs, out);
	}
};

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Handle>>
inline void pwrite_all_bytes_overflow_define(
	tx_positioned_observer<Spec, Handle> o, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	using inner_t = typename tx_positioned_observer<Spec, Handle>::inner_obs_type;
	if constexpr (Spec.torn_safe)
	{
		static_assert(::fast_io::tx::atomic_positioned_output_device<inner_t>,
					  "mnp::tx::torn_safe requires an atomic_positioned_output_device endpoint.");
		atomic_pwrite_all_bytes_define(o.obs, first, last, off, sdir, Spec.durability);
	}
	else if constexpr (Spec.durability != ::fast_io::tx::durability_mode::none &&
					   ::fast_io::tx::fused_durable_positioned_output_device<inner_t>)
	{
		durable_pwrite_all_bytes_define(o.obs, first, last, off, sdir, Spec.durability);
	}
	else
	{
		::fast_io::details::p_write_all_bytes_norm(o.obs, first, last, off, sdir);
		if constexpr (Spec.durability != ::fast_io::tx::durability_mode::none)
		{
			::fast_io::operations::tx::sync(o.obs, Spec.durability);
		}
	}
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Handle>>
inline ::std::byte const *pwrite_some_bytes_overflow_define(
	tx_positioned_observer<Spec, Handle> o, ::std::byte const *first, ::std::byte const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	pwrite_all_bytes_overflow_define(o, first, last, off, sdir);
	return last;
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires(::fast_io::positioned_output_device<::std::remove_cvref_t<Handle>> &&
			 !::fast_io::positioned_byte_output_device<::std::remove_cvref_t<Handle>>)
inline void pwrite_all_overflow_define(
	tx_positioned_observer<Spec, Handle> o,
	typename tx_positioned_observer<Spec, Handle>::output_char_type const *first,
	typename tx_positioned_observer<Spec, Handle>::output_char_type const *last,
	::fast_io::intfpos_t off, ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	static_assert(!Spec.torn_safe, "mnp::tx::torn_safe requires byte-addressable positioned output.");
	pwrite_all_overflow_define(o.obs, first, last, off, sdir);
	if constexpr (Spec.durability != ::fast_io::tx::durability_mode::none)
	{
		::fast_io::operations::tx::sync(o.obs, Spec.durability);
	}
}

// ---- Region (`R`) CPOs on `basic_tx_endpoint<Spec, Handle>` ----

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::region_output_device<::std::remove_cvref_t<Handle>>
[[nodiscard]] inline constexpr ::std::size_t region_size_define(basic_tx_endpoint<Spec, Handle> const &ep) noexcept
{
	return region_size_define(ep.get());
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::region_byte_output_device<::std::remove_cvref_t<Handle>>
inline constexpr void region_write_all_bytes_define(
	basic_tx_endpoint<Spec, Handle> &ep, ::fast_io::intfpos_t raw_off, ::fast_io::seekdir sdir,
	::std::byte const *first, ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	auto &raw{ep.get()};
	::std::size_t const rsize{region_size_define(raw)};
	::std::size_t const offset{::fast_io::details::resolve_region_raw_offset(rsize, raw_off, sdir)};
	::std::size_t const len{static_cast<::std::size_t>(last - first)};
	if constexpr (Spec.torn_safe)
	{
		::fast_io::operations::tx::atomic_rwrite_all_bytes(raw, ::fast_io::mnp::beg(offset), first, last, Spec.durability);
	}
	else
	{
		::fast_io::operations::rwrite_all_bytes(raw, ::fast_io::mnp::beg(offset), first, last);
		::fast_io::operations::tx::details::complete_region_durability(raw, offset, len, Spec.durability);
	}
}

template <::fast_io::tx::tx_spec Spec, typename Handle>
	requires ::fast_io::region_byte_output_device<::std::remove_cvref_t<Handle>>
inline constexpr ::std::byte const *region_write_some_bytes_define(
	basic_tx_endpoint<Spec, Handle> &ep, ::fast_io::intfpos_t raw_off, ::fast_io::seekdir sdir,
	::std::byte const *first, ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (Spec.torn_safe || Spec.atomic_record)
	{
		region_write_all_bytes_define(ep, raw_off, sdir, first, last);
		return last;
	}
	else
	{
		auto &raw{ep.get()};
		::std::size_t const rsize{region_size_define(raw)};
		::std::size_t const offset{::fast_io::details::resolve_region_raw_offset(rsize, raw_off, sdir)};
		auto const *const ret{::fast_io::operations::rwrite_some_bytes(raw, ::fast_io::mnp::beg(offset), first, last)};
		::std::size_t const done{static_cast<::std::size_t>(ret - first)};
		::fast_io::operations::tx::details::complete_region_durability(raw, offset, done, Spec.durability);
		return ret;
	}
}

// ============================================================================
// 5. L1 Zero-Copy Compile-Time-Proven `atomic_record` Region & Positioned Print
// ============================================================================

template <bool Line, ::std::integral DefaultChar, ::fast_io::tx::tx_spec Spec, typename Handle, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t
rprint_tx_endpoint_impl(basic_tx_endpoint<Spec, Handle> &tx_out, ::std::size_t offset,
						Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	auto &raw{tx_out.get()};
	using raw_t = ::std::remove_cvref_t<Handle>;
	::std::size_t const rsize{region_size_define(::fast_io::details::region_otranscoder_root(raw))};
	if (offset > rsize) [[unlikely]]
	{
		raise_region_overflow();
	}
	::std::size_t const avail_bytes{rsize - offset};

	if constexpr (!Spec.atomic_record && !Spec.torn_safe)
	{
		::std::size_t const end_off{
			rprint_region_impl<Line, DefaultChar>(raw, offset, ::fast_io::freestanding::forward<Args>(args)...)};
		::fast_io::operations::tx::details::complete_region_durability(raw, offset, end_off - offset, Spec.durability);
		return end_off;
	}

	// ---- TIER-1 CONSTEVAL `.rodata` ZERO-STAGING FAST PATH ----
	if constexpr (!any_otranscoder_wrapper<raw_t> &&
				  ::fast_io::operations::decay::print_static_provider_slice_available<Line, DefaultChar, Args &&...>() &&
				  ::fast_io::region_byte_output_device<raw_t>)
	{
		constexpr auto slice{
			::fast_io::operations::decay::print_static_provider_slice<Line, DefaultChar, Args &&...>()};
		constexpr ::std::size_t req_bytes{slice.len * sizeof(DefaultChar)};
		if (req_bytes > avail_bytes) [[unlikely]]
		{
			raise_region_overflow();
		}
		auto const *const bf{reinterpret_cast<::std::byte const *>(slice.base)};
		if constexpr (Spec.torn_safe)
		{
			::fast_io::operations::tx::atomic_rwrite_all_bytes(raw, ::fast_io::mnp::beg(offset), bf, bf + req_bytes, Spec.durability);
		}
		else
		{
			if constexpr (req_bytes != 0u)
			{
				::fast_io::operations::rwrite_all_bytes(raw, ::fast_io::mnp::beg(offset), bf, bf + req_bytes);
			}
			::fast_io::operations::tx::details::complete_region_durability(raw, offset, req_bytes, Spec.durability);
		}
		return offset + req_bytes;
	}

	// ---- ZERO-COPY NO-DIRTY-PREFIX THEOREM FAST PATH ----
	// When `raw` is a contiguous memory/mapped region (no stateful transcoder) and the semantic upper bound
	// fits in `avail_bytes` without unhandled overstore, emit directly into `raw` with 0 staging copies!
	if constexpr (!Spec.torn_safe && !any_otranscoder_wrapper<raw_t> && contiguous_output_region<raw_t>)
	{
		::std::size_t direct_written{};
		if (try_rprint_direct_contiguous<Line, DefaultChar>(
				raw, offset, avail_bytes, direct_written, ::fast_io::freestanding::forward<Args>(args)...)) [[likely]]
		{
			::fast_io::operations::tx::details::complete_region_durability(raw, offset, direct_written, Spec.durability);
			return offset + direct_written;
		}
	}

	// ---- GENERAL ALL-OR-NOTHING STAGING PATH (Near-EOF tight bounds, Dynamic `context_printable`, Transcoders, or `torn_safe`) ----
	if constexpr (any_otranscoder_wrapper<raw_t>)
	{
		using pub_char = typename raw_t::output_char_type;
		using enc_char_t = ::std::conditional_t<sizeof(raw_t) != 0u, char, char>;
		auto &root{region_otranscoder_root(raw)};
		::fast_io::basic_generic_dynamic_output_buffer<enc_char_t, 128u, ::fast_io::native_global_allocator> enc_stage{};
		auto push_enc = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
			if (f != l)
			{
				write_all_overflow_define(
					output_stream_ref_define(enc_stage), reinterpret_cast<char const *>(f), reinterpret_cast<char const *>(l));
			}
		};
		region_otranscoder_run_with_stages(
			raw, push_enc, [&](auto &top_sink) FAST_IO_HERBCEPTIONS_THROWS {
				transcoder_raw_collector_sink<pub_char, ::std::remove_reference_t<decltype(top_sink)>> collector{
					top_sink};
				::fast_io::details::print_snapshot_fields<Line>(
					collector, ::fast_io::freestanding::forward<Args>(args)...);
				collector.herb_err.deliver();
				collector.flush();
			});
		::std::size_t const enc_bytes{static_cast<::std::size_t>(enc_stage.curr_ptr - enc_stage.begin_ptr)};
		if (enc_bytes > avail_bytes) [[unlikely]]
		{
			raise_region_overflow();
		}
		auto const *const bf{reinterpret_cast<::std::byte const *>(enc_stage.begin_ptr)};
		if constexpr (Spec.torn_safe)
		{
			::fast_io::operations::tx::atomic_rwrite_all_bytes(root, ::fast_io::mnp::beg(offset), bf, bf + enc_bytes, Spec.durability);
		}
		else
		{
			if (enc_bytes != 0u)
			{
				::fast_io::operations::rwrite_all_bytes(root, ::fast_io::mnp::beg(offset), bf, bf + enc_bytes);
			}
			::fast_io::operations::tx::details::complete_region_durability(root, offset, enc_bytes, Spec.durability);
		}
		return offset + enc_bytes;
	}
	else
	{
		using char_type = DefaultChar;
		using stage_char_t = ::std::conditional_t<sizeof(raw_t) != 0u, char_type, char_type>;
		::fast_io::basic_generic_dynamic_output_buffer<stage_char_t, 64u, ::fast_io::native_global_allocator> stage{};
		::fast_io::details::print_snapshot_fields<Line>(stage, ::fast_io::freestanding::forward<Args>(args)...);
		::std::size_t const elems{static_cast<::std::size_t>(stage.curr_ptr - stage.begin_ptr)};
		::std::size_t req_bytes{};
		if (!region_checked_mul(elems, sizeof(char_type), req_bytes) || req_bytes > avail_bytes) [[unlikely]]
		{
			raise_region_overflow();
		}
		if constexpr (::fast_io::region_byte_output_device<raw_t>)
		{
			auto const *const bf{reinterpret_cast<::std::byte const *>(stage.begin_ptr)};
			if constexpr (Spec.torn_safe)
			{
				::fast_io::operations::tx::atomic_rwrite_all_bytes(raw, ::fast_io::mnp::beg(offset), bf, bf + req_bytes, Spec.durability);
			}
			else
			{
				if (req_bytes != 0u)
				{
					::fast_io::operations::rwrite_all_bytes(raw, ::fast_io::mnp::beg(offset), bf, bf + req_bytes);
				}
				::fast_io::operations::tx::details::complete_region_durability(raw, offset, req_bytes, Spec.durability);
			}
		}
		else
		{
			if (elems != 0u)
			{
				::fast_io::operations::rwrite_all(raw, ::fast_io::mnp::beg(offset), stage.begin_ptr, stage.curr_ptr);
			}
			::fast_io::operations::tx::details::complete_region_durability(raw, offset, req_bytes, Spec.durability);
		}
		return offset + req_bytes;
	}
}

template <bool Line, ::std::integral DefaultChar, ::fast_io::tx::tx_spec Spec, typename Handle, typename... Args>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline ::fast_io::intfpos_t
pprint_tx_stage_cold_impl(basic_tx_endpoint<Spec, Handle> &tx_dev, ::fast_io::intfpos_t offset,
						  ::fast_io::seekdir sdir, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_t = ::std::remove_cvref_t<Handle>;
	using stage_char_t = ::std::conditional_t<sizeof(raw_t) != 0u, DefaultChar, DefaultChar>;
	::fast_io::basic_generic_dynamic_output_buffer<stage_char_t, 64u, ::fast_io::native_global_allocator> stage{};
	::fast_io::details::print_snapshot_fields<Line>(stage, ::fast_io::freestanding::forward<Args>(args)...);
	::std::size_t const elems{static_cast<::std::size_t>(stage.curr_ptr - stage.begin_ptr)};
	::std::size_t const n{elems * sizeof(DefaultChar)};
	::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, n)};
	if constexpr (::fast_io::positioned_byte_output_device<raw_t>)
	{
		auto const *const bf{reinterpret_cast<::std::byte const *>(stage.begin_ptr)};
		pwrite_all_bytes_overflow_define(positioned_output_ref_define(tx_dev), bf, bf + n, offset, sdir);
	}
	else
	{
		pwrite_all_overflow_define(positioned_output_ref_define(tx_dev), stage.begin_ptr, stage.curr_ptr, offset, sdir);
	}
	return nxt;
}

template <bool Line, ::std::integral DefaultChar, ::fast_io::tx::tx_spec Spec, typename Handle, typename... Args>
FAST_IO_GNU_ALWAYS_INLINE inline ::fast_io::intfpos_t
pprint_tx_endpoint_impl(basic_tx_endpoint<Spec, Handle> &tx_dev, ::fast_io::intfpos_t offset,
						::fast_io::seekdir sdir, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(offset, sdir);
	auto &raw{tx_dev.get()};
	using raw_t = ::std::remove_cvref_t<Handle>;

	// Single-syscall fused staging: guarantees L1 All-or-Nothing AND submits the entire record
	// in ONE `pwritev2(..., RWF_DSYNC | RWF_SYNC | RWF_ATOMIC)` syscall instead of chunked 4KiB pwrites!
	if constexpr (any_otranscoder_wrapper<raw_t>)
	{
		using pub_char = typename raw_t::output_char_type;
		using enc_char_t = ::std::conditional_t<sizeof(raw_t) != 0u, char, char>;
		auto &root{region_otranscoder_root(raw)};
		::fast_io::basic_generic_dynamic_output_buffer<enc_char_t, 128u, ::fast_io::native_global_allocator> enc_stage{};
		auto push_enc = [&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
			if (f != l)
			{
				write_all_overflow_define(
					output_stream_ref_define(enc_stage), reinterpret_cast<char const *>(f), reinterpret_cast<char const *>(l));
			}
		};
		region_otranscoder_run_with_stages(
			raw, push_enc, [&](auto &top_sink) FAST_IO_HERBCEPTIONS_THROWS {
				transcoder_raw_collector_sink<pub_char, ::std::remove_reference_t<decltype(top_sink)>> collector{
					top_sink};
				::fast_io::details::print_snapshot_fields<Line>(
					collector, ::fast_io::freestanding::forward<Args>(args)...);
				collector.herb_err.deliver();
				collector.flush();
			});
		::std::size_t const n{static_cast<::std::size_t>(enc_stage.curr_ptr - enc_stage.begin_ptr)};
		::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, n)};
		auto const *const bf{reinterpret_cast<::std::byte const *>(enc_stage.begin_ptr)};
		basic_tx_endpoint<Spec, decltype(root)> root_tx{root};
		pwrite_all_bytes_overflow_define(positioned_output_ref_define(root_tx), bf, bf + n, offset, sdir);
		return nxt;
	}
	else
	{
		if constexpr (::fast_io::positioned_byte_output_device<raw_t>)
		{
			if constexpr (::fast_io::operations::decay::print_static_provider_slice_available<
							  Line, DefaultChar, Args &&...>())
			{
				constexpr auto slice{
					::fast_io::operations::decay::print_static_provider_slice<Line, DefaultChar, Args &&...>()};
				constexpr ::std::size_t nbytes{slice.len * sizeof(DefaultChar)};
				::fast_io::intfpos_t const nxt{positioned_offset_step_add(offset, sdir, nbytes)};
				auto const *const bf{reinterpret_cast<::std::byte const *>(slice.base)};
				pwrite_all_bytes_overflow_define(positioned_output_ref_define(tx_dev), bf, bf + nbytes, offset, sdir);
				return nxt;
			}
			else if constexpr (pprint_large_tiled_bounded_available<Line, DefaultChar, Args...>())
			{
				return emit_pprint_large_tiled_bounded<Line, DefaultChar>(
					offset, sdir,
					[&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
						pwrite_all_bytes_overflow_define(positioned_output_ref_define(tx_dev), f, l, offset, sdir);
					},
					::fast_io::freestanding::forward<Args>(args)...);
			}
			else if constexpr (pprint_static_stack_fast_path_available<Line, DefaultChar, Args &&...>())
			{
				return emit_pprint_static_stack_fast_path<Line, DefaultChar>(
					offset, sdir,
					[&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
						pwrite_all_bytes_overflow_define(positioned_output_ref_define(tx_dev), f, l, offset, sdir);
					},
					::fast_io::freestanding::forward<Args>(args)...);
			}
			else if constexpr (sizeof...(Args) <= 32u)
			{
				::fast_io::intfpos_t next_off{};
				if (try_pprint_stack_fast_path<Line, DefaultChar>(
						offset, sdir, next_off,
						[&](::std::byte const *f, ::std::byte const *l) FAST_IO_HERBCEPTIONS_THROWS {
							pwrite_all_bytes_overflow_define(positioned_output_ref_define(tx_dev), f, l, offset, sdir);
						},
						::fast_io::freestanding::forward<Args>(args)...)) [[likely]]
				{
					return next_off;
				}
			}
		}
		return pprint_tx_stage_cold_impl<Line, DefaultChar>(
			tx_dev, offset, sdir, ::fast_io::freestanding::forward<Args>(args)...);
	}
}

} // namespace details

} // namespace fast_io
