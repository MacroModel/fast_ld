#pragma once

/**
 * @file region_view.h
 * @brief Bounded memory Region views (`basic_iregion_view`, `basic_padded_iregion_view`,
 *        `basic_oregion_view`, `basic_ioregion_view`) and explicit Region factories.
 *
 * Unlike `basic_*buffer_view` (`{begin_ptr, curr_ptr, end_ptr}` Stream cursors),
 * Region views carry NO `curr_ptr`. Every access requires an explicit caller-supplied
 * byte offset validated against `[0, region_size)`.
 */

namespace fast_io
{

namespace details
{

template <typename Range, bool MutableRequired>
concept explicit_contiguous_region_source =
	!region_input_device<::std::remove_cvref_t<Range>> &&
	!region_output_device<::std::remove_cvref_t<Range>> &&
	requires(Range &&r) {
		{ r.data() };
		{ r.size() } -> ::std::convertible_to<::std::size_t>;
		requires region_ctor_pointer<decltype(r.data()), !MutableRequired>;
	};

template <typename Val>
inline constexpr void validate_subregion_byte_slice(::std::size_t total_bytes, ::std::size_t byte_offset,
													::std::size_t byte_length) FAST_IO_HERBCEPTIONS_THROWS
{
	if (!region_range_valid(total_bytes, byte_offset, byte_length)) [[unlikely]]
	{
		raise_region_overflow();
	}
	if constexpr (sizeof(Val) != 1u)
	{
		if ((byte_offset % sizeof(Val)) != 0u || (byte_length % sizeof(Val)) != 0u) [[unlikely]]
		{
			raise_region_invalid();
		}
	}
}

} // namespace details

template <details::region_value_type Val = ::std::byte>
struct basic_iregion_view
{
	using value_type = Val;
	using const_iterator = Val const *;

	Val const *begin_ptr{};
	Val const *end_ptr{};

	inline constexpr basic_iregion_view() noexcept = default;

	inline constexpr basic_iregion_view(Val const *first, Val const *last) noexcept
		: begin_ptr(first), end_ptr(first == nullptr ? nullptr : (last < first ? first : last))
	{
	}

	inline constexpr basic_iregion_view(Val const *first, ::std::size_t count) noexcept
		: begin_ptr(count != 0u && first == nullptr ? nullptr : first),
		  end_ptr(count != 0u && first == nullptr ? nullptr : (count == 0u ? first : first + count))
	{
	}

	template <::std::size_t N>
	inline constexpr basic_iregion_view(Val const (&arr)[N]) noexcept
		: begin_ptr(arr), end_ptr(arr + N)
	{
	}

	[[nodiscard]] inline constexpr Val const *data() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val const *begin() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val const *end() const noexcept
	{
		return end_ptr;
	}

	[[nodiscard]] inline constexpr Val const *cbegin() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val const *cend() const noexcept
	{
		return end_ptr;
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t size() const noexcept
	{
		return static_cast<::std::size_t>(end_ptr - begin_ptr);
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t size_bytes() const noexcept
	{
		return static_cast<::std::size_t>(end_ptr - begin_ptr) * sizeof(Val);
	}

	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return begin_ptr == end_ptr;
	}

	[[nodiscard]] inline constexpr Val const &operator[](::std::size_t index) const noexcept
	{
		return begin_ptr[index];
	}

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr basic_iregion_view subregion(Pos byte_pos,
																::std::size_t byte_length) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const total{size_bytes()};
		::std::size_t const byte_offset{details::resolve_region_offset(total, byte_pos)};
		if (!details::region_range_valid(total, byte_offset, byte_length)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		if constexpr (sizeof(Val) != 1u)
		{
			if ((byte_offset % sizeof(Val)) != 0u || (byte_length % sizeof(Val)) != 0u) [[unlikely]]
			{
				details::raise_region_invalid();
			}
		}
		return basic_iregion_view{begin_ptr + (byte_offset / sizeof(Val)), byte_length / sizeof(Val)};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_iregion_view subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_iregion_view subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value BadOff>
	inline constexpr basic_iregion_view subregion(BadOff, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() requires an explicit single-argument region_coordinate: pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename CurPos>
		requires(::fast_io::io_coordinate<CurPos> && !::fast_io::region_coordinate<CurPos>)
	inline constexpr basic_iregion_view subregion(CurPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() is stateless and forbids mnp::dev_cur and mnp::task_cur; use fast_io::mnp::beg(off) or fast_io::mnp::end(-off).");

	[[nodiscard]] inline constexpr basic_iregion_view subregion_unchecked(::std::size_t byte_offset,
																		  ::std::size_t byte_length) const noexcept
	{
		return basic_iregion_view{begin_ptr + (byte_offset / sizeof(Val)), byte_length / sizeof(Val)};
	}

	[[nodiscard]] inline basic_iregion_view<::std::byte> as_bytes() const noexcept
	{
		return {reinterpret_cast<::std::byte const *>(begin_ptr), size_bytes()};
	}
};

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, true>
basic_iregion_view(Ptr, Ptr)
	-> basic_iregion_view<::std::remove_const_t<::std::remove_pointer_t<Ptr>>>;

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, true>
basic_iregion_view(Ptr, ::std::size_t)
	-> basic_iregion_view<::std::remove_const_t<::std::remove_pointer_t<Ptr>>>;

template <details::region_value_type Val, ::std::size_t N>
basic_iregion_view(Val const (&)[N]) -> basic_iregion_view<Val>;

template <details::region_value_type Val>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t region_size_define(basic_iregion_view<Val> v) noexcept
{
	return v.size_bytes();
}

template <details::region_value_type Val>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr Val const *region_input_data_define(basic_iregion_view<Val> v) noexcept
{
	return v.begin_ptr;
}

template <details::region_value_type Val>
[[nodiscard]] inline constexpr basic_iregion_view<Val>
region_subregion_define(basic_iregion_view<Val> v, ::fast_io::intfpos_t byte_off, ::fast_io::seekdir sdir,
						::std::size_t byte_length) FAST_IO_HERBCEPTIONS_THROWS
{
	return v.subregion(::fast_io::fpos(byte_off, sdir), byte_length);
}

template <details::region_value_type Val = ::std::byte>
struct basic_padded_iregion_view
{
	using value_type = Val;
	using const_iterator = Val const *;

	Val const *begin_ptr{};
	Val const *end_ptr{};
	::std::size_t padding_elems{};

	inline constexpr basic_padded_iregion_view() noexcept = default;

	inline constexpr basic_padded_iregion_view(Val const *first, Val const *last,
											   ::std::size_t tail_padding_elems = 0u) noexcept
		: begin_ptr(first),
		  end_ptr(first == nullptr ? nullptr : (last < first ? first : last)),
		  padding_elems(first == nullptr ? 0u : tail_padding_elems)
	{
	}

	inline constexpr basic_padded_iregion_view(Val const *first, ::std::size_t count,
											   ::std::size_t tail_padding_elems = 0u) noexcept
		: begin_ptr(count != 0u && first == nullptr ? nullptr : first),
		  end_ptr(count != 0u && first == nullptr ? nullptr : (count == 0u ? first : first + count)),
		  padding_elems(count != 0u && first == nullptr ? 0u : tail_padding_elems)
	{
	}

	inline constexpr operator basic_iregion_view<Val>() const noexcept
	{
		return {begin_ptr, end_ptr};
	}

	[[nodiscard]] inline constexpr Val const *data() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val const *begin() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val const *end() const noexcept
	{
		return end_ptr;
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t size() const noexcept
	{
		return static_cast<::std::size_t>(end_ptr - begin_ptr);
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t size_bytes() const noexcept
	{
		return static_cast<::std::size_t>(end_ptr - begin_ptr) * sizeof(Val);
	}

	[[nodiscard]] inline constexpr ::std::size_t padding() const noexcept
	{
		return padding_elems;
	}

	[[nodiscard]] inline constexpr ::std::size_t padding_bytes() const noexcept
	{
		return padding_elems * sizeof(Val);
	}

	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return begin_ptr == end_ptr;
	}

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr basic_padded_iregion_view
	subregion(Pos byte_pos, ::std::size_t byte_length) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const total{size_bytes()};
		::std::size_t const byte_offset{details::resolve_region_offset(total, byte_pos)};
		if (!details::region_range_valid(total, byte_offset, byte_length)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		if constexpr (sizeof(Val) != 1u)
		{
			if ((byte_offset % sizeof(Val)) != 0u || (byte_length % sizeof(Val)) != 0u) [[unlikely]]
			{
				details::raise_region_invalid();
			}
		}
		::std::size_t const elem_off{byte_offset / sizeof(Val)};
		::std::size_t const elem_len{byte_length / sizeof(Val)};
		::std::size_t const remaining_elems{size() - (elem_off + elem_len)};
		::std::size_t sub_pad{};
		if (!details::region_checked_add(remaining_elems, padding_elems, sub_pad))
		{
			sub_pad = padding_elems;
		}
		return basic_padded_iregion_view{begin_ptr + elem_off, elem_len, sub_pad};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_padded_iregion_view subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_padded_iregion_view subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value BadOff>
	inline constexpr basic_padded_iregion_view subregion(BadOff, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() requires an explicit single-argument region_coordinate: pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename CurPos>
		requires(::fast_io::io_coordinate<CurPos> && !::fast_io::region_coordinate<CurPos>)
	inline constexpr basic_padded_iregion_view subregion(CurPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() is stateless and forbids mnp::dev_cur and mnp::task_cur; use fast_io::mnp::beg(off) or fast_io::mnp::end(-off).");

	[[nodiscard]] inline basic_padded_iregion_view<::std::byte> as_bytes() const noexcept
	{
		return {reinterpret_cast<::std::byte const *>(begin_ptr), size_bytes(), padding_bytes()};
	}
};

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, true>
basic_padded_iregion_view(Ptr, Ptr, ::std::size_t)
	-> basic_padded_iregion_view<::std::remove_const_t<::std::remove_pointer_t<Ptr>>>;

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, true>
basic_padded_iregion_view(Ptr, ::std::size_t, ::std::size_t)
	-> basic_padded_iregion_view<::std::remove_const_t<::std::remove_pointer_t<Ptr>>>;

template <details::region_value_type Val>
[[nodiscard]] inline constexpr ::std::size_t region_size_define(basic_padded_iregion_view<Val> v) noexcept
{
	return v.size_bytes();
}

template <details::region_value_type Val>
[[nodiscard]] inline constexpr Val const *region_input_data_define(basic_padded_iregion_view<Val> v) noexcept
{
	return v.begin_ptr;
}

template <details::region_value_type Val>
[[nodiscard]] inline constexpr ::std::size_t region_input_padding_define(basic_padded_iregion_view<Val> v) noexcept
{
	return v.padding_bytes();
}

template <details::region_value_type Val>
[[nodiscard]] inline constexpr basic_padded_iregion_view<Val>
region_subregion_define(basic_padded_iregion_view<Val> v, ::fast_io::intfpos_t byte_off, ::fast_io::seekdir sdir,
						::std::size_t byte_length) FAST_IO_HERBCEPTIONS_THROWS
{
	return v.subregion(::fast_io::fpos(byte_off, sdir), byte_length);
}

template <details::region_value_type Val = ::std::byte>
struct basic_oregion_view
{
	using value_type = Val;
	using iterator = Val *;

	Val *begin_ptr{};
	Val *end_ptr{};

	inline constexpr basic_oregion_view() noexcept = default;

	inline constexpr basic_oregion_view(Val *first, Val *last) noexcept
		: begin_ptr(first), end_ptr(first == nullptr ? nullptr : (last < first ? first : last))
	{
	}

	inline constexpr basic_oregion_view(Val *first, ::std::size_t count) noexcept
		: begin_ptr(count != 0u && first == nullptr ? nullptr : first),
		  end_ptr(count != 0u && first == nullptr ? nullptr : (count == 0u ? first : first + count))
	{
	}

	template <::std::size_t N>
	inline constexpr basic_oregion_view(Val (&arr)[N]) noexcept
		: begin_ptr(arr), end_ptr(arr + N)
	{
	}

	[[nodiscard]] inline constexpr Val *data() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val *begin() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val *end() const noexcept
	{
		return end_ptr;
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t size() const noexcept
	{
		return static_cast<::std::size_t>(end_ptr - begin_ptr);
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t size_bytes() const noexcept
	{
		return static_cast<::std::size_t>(end_ptr - begin_ptr) * sizeof(Val);
	}

	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return begin_ptr == end_ptr;
	}

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr basic_oregion_view subregion(Pos byte_pos,
																::std::size_t byte_length) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const total{size_bytes()};
		::std::size_t const byte_offset{details::resolve_region_offset(total, byte_pos)};
		if (!details::region_range_valid(total, byte_offset, byte_length)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		if constexpr (sizeof(Val) != 1u)
		{
			if ((byte_offset % sizeof(Val)) != 0u || (byte_length % sizeof(Val)) != 0u) [[unlikely]]
			{
				details::raise_region_invalid();
			}
		}
		return basic_oregion_view{begin_ptr + (byte_offset / sizeof(Val)), byte_length / sizeof(Val)};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_oregion_view subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_oregion_view subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value BadOff>
	inline constexpr basic_oregion_view subregion(BadOff, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() requires an explicit single-argument region_coordinate: pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename CurPos>
		requires(::fast_io::io_coordinate<CurPos> && !::fast_io::region_coordinate<CurPos>)
	inline constexpr basic_oregion_view subregion(CurPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() is stateless and forbids mnp::dev_cur and mnp::task_cur; use fast_io::mnp::beg(off) or fast_io::mnp::end(-off).");

	[[nodiscard]] inline constexpr basic_oregion_view subregion_unchecked(::std::size_t byte_offset,
																		  ::std::size_t byte_length) const noexcept
	{
		return basic_oregion_view{begin_ptr + (byte_offset / sizeof(Val)), byte_length / sizeof(Val)};
	}

	[[nodiscard]] inline basic_oregion_view<::std::byte> as_bytes() const noexcept
	{
		return {reinterpret_cast<::std::byte *>(begin_ptr), size_bytes()};
	}
};

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, false>
basic_oregion_view(Ptr, Ptr) -> basic_oregion_view<::std::remove_pointer_t<Ptr>>;

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, false>
basic_oregion_view(Ptr, ::std::size_t) -> basic_oregion_view<::std::remove_pointer_t<Ptr>>;

template <details::region_value_type Val, ::std::size_t N>
basic_oregion_view(Val (&)[N]) -> basic_oregion_view<Val>;

template <details::region_value_type Val>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t region_size_define(basic_oregion_view<Val> v) noexcept
{
	return v.size_bytes();
}

template <details::region_value_type Val>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr Val *region_output_data_define(basic_oregion_view<Val> v) noexcept
{
	return v.begin_ptr;
}

template <details::region_value_type Val>
[[nodiscard]] inline constexpr basic_oregion_view<Val>
region_subregion_define(basic_oregion_view<Val> v, ::fast_io::intfpos_t byte_off, ::fast_io::seekdir sdir,
						::std::size_t byte_length) FAST_IO_HERBCEPTIONS_THROWS
{
	return v.subregion(::fast_io::fpos(byte_off, sdir), byte_length);
}

template <details::region_value_type Val = ::std::byte>
struct basic_ioregion_view
{
	using value_type = Val;
	using iterator = Val *;
	using const_iterator = Val const *;

	Val *begin_ptr{};
	Val *end_ptr{};

	inline constexpr basic_ioregion_view() noexcept = default;

	inline constexpr basic_ioregion_view(Val *first, Val *last) noexcept
		: begin_ptr(first), end_ptr(first == nullptr ? nullptr : (last < first ? first : last))
	{
	}

	inline constexpr basic_ioregion_view(Val *first, ::std::size_t count) noexcept
		: begin_ptr(count != 0u && first == nullptr ? nullptr : first),
		  end_ptr(count != 0u && first == nullptr ? nullptr : (count == 0u ? first : first + count))
	{
	}

	template <::std::size_t N>
	inline constexpr basic_ioregion_view(Val (&arr)[N]) noexcept
		: begin_ptr(arr), end_ptr(arr + N)
	{
	}

	inline constexpr operator basic_iregion_view<Val>() const noexcept
	{
		return {begin_ptr, end_ptr};
	}

	inline constexpr operator basic_oregion_view<Val>() const noexcept
	{
		return {begin_ptr, end_ptr};
	}

	[[nodiscard]] inline constexpr Val *data() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val *begin() const noexcept
	{
		return begin_ptr;
	}

	[[nodiscard]] inline constexpr Val *end() const noexcept
	{
		return end_ptr;
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t size() const noexcept
	{
		return static_cast<::std::size_t>(end_ptr - begin_ptr);
	}

	[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t size_bytes() const noexcept
	{
		return static_cast<::std::size_t>(end_ptr - begin_ptr) * sizeof(Val);
	}

	[[nodiscard]] inline constexpr bool empty() const noexcept
	{
		return begin_ptr == end_ptr;
	}

	[[nodiscard]] inline constexpr Val &operator[](::std::size_t index) const noexcept
	{
		return begin_ptr[index];
	}

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr basic_ioregion_view subregion(Pos byte_pos,
																 ::std::size_t byte_length) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const total{size_bytes()};
		::std::size_t const byte_offset{details::resolve_region_offset(total, byte_pos)};
		if (!details::region_range_valid(total, byte_offset, byte_length)) [[unlikely]]
		{
			details::raise_region_overflow();
		}
		if constexpr (sizeof(Val) != 1u)
		{
			if ((byte_offset % sizeof(Val)) != 0u || (byte_length % sizeof(Val)) != 0u) [[unlikely]]
			{
				details::raise_region_invalid();
			}
		}
		return basic_ioregion_view{begin_ptr + (byte_offset / sizeof(Val)), byte_length / sizeof(Val)};
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_ioregion_view subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_ioregion_view subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value BadOff>
	inline constexpr basic_ioregion_view subregion(BadOff, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() requires an explicit single-argument region_coordinate: pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename CurPos>
		requires(::fast_io::io_coordinate<CurPos> && !::fast_io::region_coordinate<CurPos>)
	inline constexpr basic_ioregion_view subregion(CurPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("Bounded Region subregion() is stateless and forbids mnp::dev_cur and mnp::task_cur; use fast_io::mnp::beg(off) or fast_io::mnp::end(-off).");

	[[nodiscard]] inline constexpr basic_ioregion_view subregion_unchecked(::std::size_t byte_offset,
																		   ::std::size_t byte_length) const noexcept
	{
		return basic_ioregion_view{begin_ptr + (byte_offset / sizeof(Val)), byte_length / sizeof(Val)};
	}

	[[nodiscard]] inline basic_ioregion_view<::std::byte> as_bytes() const noexcept
	{
		return {reinterpret_cast<::std::byte *>(begin_ptr), size_bytes()};
	}
};

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, false>
basic_ioregion_view(Ptr, Ptr) -> basic_ioregion_view<::std::remove_pointer_t<Ptr>>;

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, false>
basic_ioregion_view(Ptr, ::std::size_t) -> basic_ioregion_view<::std::remove_pointer_t<Ptr>>;

template <details::region_value_type Val, ::std::size_t N>
basic_ioregion_view(Val (&)[N]) -> basic_ioregion_view<Val>;

template <details::region_value_type Val>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::std::size_t region_size_define(basic_ioregion_view<Val> v) noexcept
{
	return v.size_bytes();
}

template <details::region_value_type Val>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr Val const *region_input_data_define(basic_ioregion_view<Val> v) noexcept
{
	return v.begin_ptr;
}

template <details::region_value_type Val>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr Val *region_output_data_define(basic_ioregion_view<Val> v) noexcept
{
	return v.begin_ptr;
}

template <details::region_value_type Val>
[[nodiscard]] inline constexpr basic_ioregion_view<Val>
region_subregion_define(basic_ioregion_view<Val> v, ::fast_io::intfpos_t byte_off, ::fast_io::seekdir sdir,
						::std::size_t byte_length) FAST_IO_HERBCEPTIONS_THROWS
{
	return v.subregion(::fast_io::fpos(byte_off, sdir), byte_length);
}

using iregion_view = basic_iregion_view<char>;
using oregion_view = basic_oregion_view<char>;
using ioregion_view = basic_ioregion_view<char>;
using padded_iregion_view = basic_padded_iregion_view<char>;

using wiregion_view = basic_iregion_view<wchar_t>;
using woregion_view = basic_oregion_view<wchar_t>;
using wioregion_view = basic_ioregion_view<wchar_t>;
using wpadded_iregion_view = basic_padded_iregion_view<wchar_t>;

using u8iregion_view = basic_iregion_view<char8_t>;
using u8oregion_view = basic_oregion_view<char8_t>;
using u8ioregion_view = basic_ioregion_view<char8_t>;
using u8padded_iregion_view = basic_padded_iregion_view<char8_t>;

using u16iregion_view = basic_iregion_view<char16_t>;
using u16oregion_view = basic_oregion_view<char16_t>;
using u16ioregion_view = basic_ioregion_view<char16_t>;
using u16padded_iregion_view = basic_padded_iregion_view<char16_t>;

using u32iregion_view = basic_iregion_view<char32_t>;
using u32oregion_view = basic_oregion_view<char32_t>;
using u32ioregion_view = basic_ioregion_view<char32_t>;
using u32padded_iregion_view = basic_padded_iregion_view<char32_t>;

using byte_iregion_view = basic_iregion_view<::std::byte>;
using byte_oregion_view = basic_oregion_view<::std::byte>;
using byte_ioregion_view = basic_ioregion_view<::std::byte>;
using byte_padded_iregion_view = basic_padded_iregion_view<::std::byte>;

namespace operations
{

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, true>
[[nodiscard]] inline constexpr auto iregion(Ptr first, Ptr last) FAST_IO_HERBCEPTIONS_THROWS
{
	using val_t = ::std::remove_const_t<::std::remove_pointer_t<Ptr>>;
	if (last < first) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_iregion_view<val_t>{first, last};
}

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, true>
[[nodiscard]] inline constexpr auto iregion(Ptr data, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	using val_t = ::std::remove_const_t<::std::remove_pointer_t<Ptr>>;
	if (data == nullptr && count != 0u) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_iregion_view<val_t>{data, count};
}

template <details::explicit_contiguous_region_source<false> Range>
[[nodiscard]] inline constexpr auto iregion(Range const &range) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *p{range.data()};
	auto const n{static_cast<::std::size_t>(range.size())};
	using val_t = ::std::remove_const_t<::std::remove_pointer_t<decltype(p)>>;
	if (p == nullptr && n != 0u) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_iregion_view<val_t>{p, n};
}

template <details::region_value_type Val, ::std::size_t N>
[[nodiscard]] inline constexpr auto iregion(Val const (&arr)[N]) noexcept
{
	return basic_iregion_view<Val>{arr, N};
}

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, true>
[[nodiscard]] inline constexpr auto padded_iregion(Ptr data, ::std::size_t count,
												   ::std::size_t tail_padding_elems) FAST_IO_HERBCEPTIONS_THROWS
{
	using val_t = ::std::remove_const_t<::std::remove_pointer_t<Ptr>>;
	if (data == nullptr && (count != 0u || tail_padding_elems != 0u)) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_padded_iregion_view<val_t>{data, count, tail_padding_elems};
}

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, false>
[[nodiscard]] inline constexpr auto oregion(Ptr first, Ptr last) FAST_IO_HERBCEPTIONS_THROWS
{
	using val_t = ::std::remove_pointer_t<Ptr>;
	if (last < first) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_oregion_view<val_t>{first, last};
}

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, false>
[[nodiscard]] inline constexpr auto oregion(Ptr data, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	using val_t = ::std::remove_pointer_t<Ptr>;
	if (data == nullptr && count != 0u) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_oregion_view<val_t>{data, count};
}

template <details::explicit_contiguous_region_source<true> Range>
[[nodiscard]] inline constexpr auto oregion(Range &range) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *p{range.data()};
	auto const n{static_cast<::std::size_t>(range.size())};
	using val_t = ::std::remove_pointer_t<decltype(p)>;
	if (p == nullptr && n != 0u) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_oregion_view<val_t>{p, n};
}

template <details::region_value_type Val, ::std::size_t N>
[[nodiscard]] inline constexpr auto oregion(Val (&arr)[N]) noexcept
{
	return basic_oregion_view<Val>{arr, N};
}

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, false>
[[nodiscard]] inline constexpr auto ioregion(Ptr first, Ptr last) FAST_IO_HERBCEPTIONS_THROWS
{
	using val_t = ::std::remove_pointer_t<Ptr>;
	if (last < first) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_ioregion_view<val_t>{first, last};
}

template <typename Ptr>
	requires details::region_ctor_pointer<Ptr, false>
[[nodiscard]] inline constexpr auto ioregion(Ptr data, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS
{
	using val_t = ::std::remove_pointer_t<Ptr>;
	if (data == nullptr && count != 0u) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_ioregion_view<val_t>{data, count};
}

template <details::explicit_contiguous_region_source<true> Range>
[[nodiscard]] inline constexpr auto ioregion(Range &range) FAST_IO_HERBCEPTIONS_THROWS
{
	auto *p{range.data()};
	auto const n{static_cast<::std::size_t>(range.size())};
	using val_t = ::std::remove_pointer_t<decltype(p)>;
	if (p == nullptr && n != 0u) [[unlikely]]
	{
		details::raise_region_invalid();
	}
	return basic_ioregion_view<val_t>{p, n};
}

template <details::region_value_type Val, ::std::size_t N>
[[nodiscard]] inline constexpr auto ioregion(Val (&arr)[N]) noexcept
{
	return basic_ioregion_view<Val>{arr, N};
}

template <typename Reg, ::fast_io::region_coordinate Pos>
	requires(region_input_device<Reg> || region_output_device<Reg>) &&
			(requires(Reg &&r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t len) {
				region_subregion_define(::fast_io::freestanding::forward<Reg>(r), off, sdir, len);
			} || contiguous_output_region<Reg> || contiguous_input_region<Reg>)
[[nodiscard]] inline constexpr decltype(auto)
subregion(Reg &&reg, Pos byte_pos, ::std::size_t byte_length) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (requires(Reg &&r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t len) {
					  region_subregion_define(::fast_io::freestanding::forward<Reg>(r), off, sdir, len);
				  })
	{
		auto const [raw_off, sdir]{details::extract_positioned_intfpos_pair(byte_pos)};
		return region_subregion_define(::fast_io::freestanding::forward<Reg>(reg), raw_off, sdir, byte_length);
	}
	else if constexpr (contiguous_io_region<Reg>)
	{
		::std::size_t const total{region_byte_size(reg)};
		::std::size_t const byte_offset{details::resolve_region_offset(total, byte_pos)};
		auto *ptr{region_output_data_define(reg)};
		using val_t = ::std::remove_pointer_t<decltype(ptr)>;
		details::validate_subregion_byte_slice<val_t>(total, byte_offset, byte_length);
		return basic_ioregion_view<val_t>{ptr + (byte_offset / sizeof(val_t)), byte_length / sizeof(val_t)};
	}
	else if constexpr (contiguous_output_region<Reg>)
	{
		::std::size_t const total{region_byte_size(reg)};
		::std::size_t const byte_offset{details::resolve_region_offset(total, byte_pos)};
		auto *ptr{region_output_data_define(reg)};
		using val_t = ::std::remove_pointer_t<decltype(ptr)>;
		details::validate_subregion_byte_slice<val_t>(total, byte_offset, byte_length);
		return basic_oregion_view<val_t>{ptr + (byte_offset / sizeof(val_t)), byte_length / sizeof(val_t)};
	}
	else
	{
		::std::size_t const total{region_byte_size(reg)};
		::std::size_t const byte_offset{details::resolve_region_offset(total, byte_pos)};
		auto const *ptr{region_input_data_define(reg)};
		using val_t = ::std::remove_const_t<::std::remove_pointer_t<decltype(ptr)>>;
		details::validate_subregion_byte_slice<val_t>(total, byte_offset, byte_length);
		return basic_iregion_view<val_t>{ptr + (byte_offset / sizeof(val_t)), byte_length / sizeof(val_t)};
	}
}

template <typename Reg, ::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(region_input_device<Reg> || region_output_device<Reg>)
inline constexpr void subregion(Reg &&, Off, Anchor, ::std::size_t)
	FAST_IO_DELETED_REASON("Bounded Region operations::subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

template <typename Reg, ::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	requires(region_input_device<Reg> || region_output_device<Reg>)
inline constexpr void subregion(Reg &&, Off, ::std::size_t, Anchor)
	FAST_IO_DELETED_REASON("Bounded Region operations::subregion() forbids two-argument (offset, seekdir) positioning; pass a single-argument region_coordinate: fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

template <typename Reg, ::fast_io::io_offset_value BadOff>
	requires(region_input_device<Reg> || region_output_device<Reg>)
inline constexpr void subregion(Reg &&, BadOff, ::std::size_t)
	FAST_IO_DELETED_REASON("Bounded Region operations::subregion() requires an explicit single-argument region_coordinate: pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

template <typename Reg, typename CurPos>
	requires(region_input_device<Reg> || region_output_device<Reg>) &&
			(::fast_io::io_coordinate<CurPos> && !::fast_io::region_coordinate<CurPos>)
inline constexpr void subregion(Reg &&, CurPos, ::std::size_t)
	FAST_IO_DELETED_REASON("Bounded Region operations::subregion() is stateless and forbids mnp::dev_cur and mnp::task_cur; use fast_io::mnp::beg(off) or fast_io::mnp::end(-off).");

} // namespace operations

} // namespace fast_io
