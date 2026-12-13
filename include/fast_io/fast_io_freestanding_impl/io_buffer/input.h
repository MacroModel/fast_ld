#pragma once

namespace fast_io
{

namespace details::io_buffer
{

template <typename allocator_type, ::std::integral char_type, typename instmtype>
inline constexpr bool ibuffer_underflow_rl_size_impl(instmtype &insm, basic_io_buffer_pointers<char_type> &ibuffer,
													 ::std::size_t bfsz)
{
	using typed_allocator_type = ::fast_io::typed_generic_allocator_adapter<allocator_type, char_type>;
	if (ibuffer.buffer_begin == nullptr)
	{
		ibuffer.buffer_end = ibuffer.buffer_curr = ibuffer.buffer_begin = typed_allocator_type::allocate(bfsz);
	}
	auto const previous_end{ibuffer.buffer_end};
	auto const next_end{
		::fast_io::operations::decay::read_some_decay_dispatch(insm, ibuffer.buffer_begin, ibuffer.buffer_begin + bfsz)};
	if (next_end == ibuffer.buffer_begin)
	{
		// A failed refill is an observation of EOF, not a new empty chunk. Preserve the exhausted previous span so a
		// context scanner can apply its documented EOF rewind within that storage. Resetting end to begin first made a
		// subsequent rewind install curr > end. On the initial allocation previous_end equals begin, so the same rule
		// still leaves a canonical empty buffer.
		ibuffer.buffer_curr = ibuffer.buffer_end = previous_end;
		return false;
	}
	ibuffer.buffer_curr = ibuffer.buffer_begin;
	ibuffer.buffer_end = next_end;
	return true;
}

template <::std::size_t bfsz, ::std::integral char_type, typename allocator_type, typename instmtype>
inline constexpr bool ibuffer_underflow_rl_impl(instmtype &insm, basic_io_buffer_pointers<char_type> &ibuffer)
{
	return ::fast_io::details::io_buffer::ibuffer_underflow_rl_size_impl<allocator_type>(insm, ibuffer, bfsz);
}

template <typename allocator_type, ::std::integral char_type, typename instmtype>
inline constexpr void
ibuffer_minimum_size_underflow_all_prepare_rl_size_impl(instmtype &insm, basic_io_buffer_pointers<char_type> &ibuffer,
														::std::size_t bfsz)
{
	using typed_allocator_type = ::fast_io::typed_generic_allocator_adapter<allocator_type, char_type>;
	if (ibuffer.buffer_begin == nullptr)
	{
		ibuffer.buffer_end = ibuffer.buffer_curr = ibuffer.buffer_begin = typed_allocator_type::allocate(bfsz);
	}
	auto bg{ibuffer.buffer_begin};
	auto ed{bg + bfsz};
	::fast_io::operations::decay::read_all_decay_dispatch(insm, bg, ed);
	ibuffer.buffer_curr = bg;
	ibuffer.buffer_end = ed;
}

template <::std::size_t bfsz, ::std::integral char_type, typename allocator_type, typename instmtype>
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
inline constexpr void ibuffer_minimum_size_underflow_all_prepare_impl(instmtype &insm,
																	  basic_io_buffer_pointers<char_type> &ibuffer)
{
	::fast_io::details::io_buffer::ibuffer_minimum_size_underflow_all_prepare_rl_size_impl<allocator_type>(
		insm, ibuffer, bfsz);
}

template <typename allocator_type, ::std::integral char_type, typename instmtype>
inline constexpr char_type *read_some_underflow_size_impl(instmtype &instm,
														  basic_io_buffer_pointers<char_type> &__restrict pointers,
														  char_type *first, char_type *last, ::std::size_t bfsz)
{
	using typed_allocator_type = ::fast_io::typed_generic_allocator_adapter<allocator_type, char_type>;
	if (pointers.buffer_begin == nullptr)
	{
		pointers.buffer_end = pointers.buffer_curr = pointers.buffer_begin = typed_allocator_type::allocate(bfsz);
	}
	if constexpr (::fast_io::operations::decay::defines::has_any_of_read_bytes_operations<instmtype>)
	{
		::fast_io::io_scatter_t scatters[2]{
			{first, static_cast<::std::size_t>(reinterpret_cast<::std::byte const *>(last) -
											   reinterpret_cast<::std::byte const *>(first))},
			{pointers.buffer_begin, bfsz * sizeof(char_type)}};
		auto [pos, scpos]{::fast_io::operations::decay::scatter_read_some_bytes_decay_dispatch(instm, scatters, 2)};
		if (pos == 2)
		{
			pointers.buffer_end = (pointers.buffer_curr = pointers.buffer_begin) + bfsz;
			return last;
		}
		else if (pos == 1)
		{
			pointers.buffer_end = (pointers.buffer_curr = pointers.buffer_begin) + (scpos / sizeof(char_type));
			return last;
		}
		else
		{
			pointers.buffer_end = pointers.buffer_curr = pointers.buffer_begin;
			return first + scpos / sizeof(char_type);
		}
	}
	else
	{
		basic_io_scatter_t<char_type> scatters[2]{{first, static_cast<::std::size_t>(last - first)},
												  {pointers.buffer_begin, bfsz}};
		auto [pos, scpos]{::fast_io::operations::decay::scatter_read_some_decay_dispatch(instm, scatters, 2)};
		if (pos == 2)
		{
			pointers.buffer_end = (pointers.buffer_curr = pointers.buffer_begin) + bfsz;
			return last;
		}
		else if (pos == 1)
		{
			pointers.buffer_end = (pointers.buffer_curr = pointers.buffer_begin) + scpos;
			return last;
		}
		else
		{
			pointers.buffer_end = pointers.buffer_curr = pointers.buffer_begin;
			return first + scpos;
		}
	}
}

template <::std::size_t bfsz, typename allocatortype, ::std::integral char_type, typename instmtype>
inline constexpr char_type *read_some_underflow_impl(instmtype &instm,
													 basic_io_buffer_pointers<char_type> &__restrict pointers,
													 char_type *first, char_type *last)
{
	return ::fast_io::details::io_buffer::read_some_underflow_size_impl<allocatortype>(instm, pointers, first,
																					   last, bfsz);
}

} // namespace details::io_buffer

/**
 * @brief Returns available buffered characters before refilling from the underlying device.
 * @details A duplex peer may wait for a reply once its last record is in the get area.
 * Delivering that prefix satisfies read_some even if the destination has room for more.
 * A subsequent call can flush tied output and refill once the get area is exhausted.
 */
template <typename io_buffer_type, ::std::integral char_type>
inline constexpr char_type *read_some_underflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
													   char_type *first, char_type *last)
{
	if (first == last)
	{
		return first;
	}
	auto &input = iobref.iobptr->input_buffer;
	if (input.buffer_curr != input.buffer_end)
	{
		// A partial buffer hit is already progress. A blocking refill here can deadlock a duplex protocol.
		auto const available{::fast_io::details::ibuffer_remaining_size(input.buffer_curr, input.buffer_end)};
		auto const requested{::fast_io::details::input_pointer_range_size(first, last)};
		auto const count{available < requested ? available : requested};
		::fast_io::details::non_overlapped_copy_n(input.buffer_curr, count, first);
		input.buffer_curr += count;
		return first + count;
	}
	constexpr auto mode{io_buffer_type::traits_type::mode};
	if constexpr ((mode & buffer_mode::out) == buffer_mode::out && (mode & buffer_mode::tie) == buffer_mode::tie)
	{
		output_stream_buffer_flush_define(iobref);
	}
	// The handle projection is normalized once per refill operation. A prvalue obtains this local owner, while a
	// reference-returning CPO preserves the wrapped device cursor; every refill helper below borrows the same object.
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	return ::fast_io::details::io_buffer::read_some_underflow_impl<
		io_buffer_type::traits_type::input_buffer_size, typename io_buffer_type::traits_type::allocator_type>(
		inref, iobref.iobptr->input_buffer, first, last);
}

template <typename io_buffer_type, ::std::integral char_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::in) == buffer_mode::in &&
			 ::std::same_as<char_type, typename io_buffer_type::input_char_type> &&
			 ::fast_io::operations::defines::has_input_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::preadable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr char_type *pread_some_underflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
														char_type *first, char_type *last,
														::fast_io::intfpos_t off,
														::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_elem_offset<char_type>(iobref, off, sdir);
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	return ::fast_io::operations::decay::pread_some_decay_dispatch(inref, first, last, off, sdir);
}

template <typename io_buffer_type, ::std::integral char_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::in) == buffer_mode::in &&
			 ::std::same_as<char_type, typename io_buffer_type::input_char_type> &&
			 ::fast_io::operations::defines::has_input_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::preadable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr void pread_all_underflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
												 char_type *first, char_type *last,
												 ::fast_io::intfpos_t off,
												 ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_elem_offset<char_type>(iobref, off, sdir);
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	::fast_io::operations::decay::pread_all_decay_dispatch(inref, first, last, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::in) == buffer_mode::in &&
			 ::fast_io::operations::defines::has_input_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::bytes_preadable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr ::std::byte *
pread_some_bytes_underflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
								  ::std::byte *first, ::std::byte *last,
								  ::fast_io::intfpos_t off,
								  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	return ::fast_io::operations::decay::pread_some_bytes_decay_dispatch(inref, first, last, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::in) == buffer_mode::in &&
			 ::fast_io::operations::defines::has_input_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::bytes_preadable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr void pread_all_bytes_underflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
													   ::std::byte *first, ::std::byte *last,
													   ::fast_io::intfpos_t off,
													   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	::fast_io::operations::decay::pread_all_bytes_decay_dispatch(inref, first, last, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::in) == buffer_mode::in &&
			 ::fast_io::operations::defines::has_input_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::bytes_preadable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr ::fast_io::io_scatter_status_t
scatter_pread_some_bytes_underflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
										  ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
										  ::fast_io::intfpos_t off,
										  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	return ::fast_io::operations::decay::scatter_pread_some_bytes_decay_dispatch(inref, pscatters, n, off, sdir);
}

template <typename io_buffer_type>
	requires((io_buffer_type::traits_type::mode & buffer_mode::in) == buffer_mode::in &&
			 ::fast_io::operations::defines::has_input_or_io_stream_ref_define<typename io_buffer_type::handle_type> &&
			 ::fast_io::operations::decay::defines::bytes_preadable<
				 ::std::remove_cvref_t<decltype(::fast_io::operations::input_stream_ref(
					 ::std::declval<typename io_buffer_type::handle_type &>()))>>)
inline constexpr void scatter_pread_all_bytes_underflow_define(basic_io_buffer_ref<io_buffer_type> iobref,
															   ::fast_io::io_scatter_t const *pscatters, ::std::size_t n,
															   ::fast_io::intfpos_t off,
															   ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::fast_io::details::io_buffer::io_buffer_flush_dirty_output_before_positioned_io(iobref);
	off = ::fast_io::details::io_buffer::io_buffer_adjust_positioned_cur_byte_offset(iobref, off, sdir);
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	::fast_io::operations::decay::scatter_pread_all_bytes_decay_dispatch(inref, pscatters, n, off, sdir);
}

template <typename io_buffer_type>
inline constexpr bool ibuffer_underflow(basic_io_buffer_ref<io_buffer_type> iobref)
{
	constexpr auto mode{io_buffer_type::traits_type::mode};
	if constexpr ((mode & buffer_mode::out) == buffer_mode::out && (mode & buffer_mode::tie) == buffer_mode::tie)
	{
		output_stream_buffer_flush_define(iobref);
	}
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	return ::fast_io::details::io_buffer::ibuffer_underflow_rl_impl<
		io_buffer_type::traits_type::input_buffer_size, typename io_buffer_type::traits_type::input_char_type,
		typename io_buffer_type::traits_type::allocator_type>(
		inref, iobref.iobptr->input_buffer);
}

template <typename io_buffer_type>
inline constexpr auto ibuffer_begin(basic_io_buffer_ref<io_buffer_type> iobref) noexcept
{
	return iobref.iobptr->input_buffer.buffer_begin;
}

template <typename io_buffer_type>
inline constexpr auto ibuffer_curr(basic_io_buffer_ref<io_buffer_type> iobref) noexcept
{
	return iobref.iobptr->input_buffer.buffer_curr;
}

template <typename io_buffer_type>
inline constexpr auto ibuffer_end(basic_io_buffer_ref<io_buffer_type> iobref) noexcept
{
	return iobref.iobptr->input_buffer.buffer_end;
}

template <typename io_buffer_type>
inline constexpr void ibuffer_set_curr(basic_io_buffer_ref<io_buffer_type> iobref,
									   typename basic_io_buffer_ref<io_buffer_type>::input_char_type *ptr) noexcept
{
	iobref.iobptr->input_buffer.buffer_curr = ptr;
}

template <::std::integral char_type, typename io_buffer_type>
	requires(::std::same_as<char_type, typename basic_io_buffer_ref<io_buffer_type>::input_char_type>)
inline constexpr ::std::size_t
	ibuffer_minimum_size_define(::fast_io::io_reserve_type_t<char_type, basic_io_buffer_ref<io_buffer_type>>)
{
	return io_buffer_type::traits_type::input_buffer_size;
}

template <typename io_buffer_type>
inline constexpr void ibuffer_minimum_size_underflow_all_prepare_define(basic_io_buffer_ref<io_buffer_type> iobref)
{
	decltype(auto) inref = ::fast_io::operations::input_stream_ref(iobref.iobptr->handle);
	::fast_io::details::io_buffer::ibuffer_minimum_size_underflow_all_prepare_impl<
		io_buffer_type::traits_type::input_buffer_size, typename io_buffer_type::traits_type::input_char_type,
		typename io_buffer_type::traits_type::allocator_type>(
		inref, iobref.iobptr->input_buffer);
}

namespace details::io_buffer
{
/** @brief Proves a bounded decimal field and its delimiter reside in the current read area, without consuming them. */
template <typename T, typename Char>
inline constexpr bool buffered_decimal_field(Char const *&p, Char const *end) noexcept
{
	auto space = [](Char c) {
		return c == ::fast_io::char_literal_v<u8' ', Char> || c == ::fast_io::char_literal_v<u8'\n', Char> ||
			   c == ::fast_io::char_literal_v<u8'\r', Char> || c == ::fast_io::char_literal_v<u8'\t', Char>;
	};
	// Limit speculation to one short separator run. Whitespace of any length remains supported by the scanner.
	for (unsigned skipped{}; p != end && space(*p); ++p)
	{
		if (++skipped == 8u)
		{
			return false;
		}
	}
	if (p == end)
	{
		return false;
	}
	if constexpr (::std::is_signed_v<T>)
	{
		if (*p == ::fast_io::char_literal_v<u8'-', Char>)
		{
			++p;
		}
	}
	auto begin{p};
	while (p != end && *p >= ::fast_io::char_literal_v<u8'0', Char> && *p <= ::fast_io::char_literal_v<u8'9', Char>)
	{
		if (++p - begin > ::std::numeric_limits<T>::digits10 + 1)
		{
			return false;
		}
	}
	return p != begin && p != end && space(*p);
}

} // namespace details::io_buffer

/**
 * @brief Proves a complete ordinary decimal scan can finish without a refill.
 * @details The lookahead uses a private cursor, never mutates targets and never interprets a buffer boundary as EOF.
 * Every unsupported spelling or incomplete final field goes through the original scanner and its refill protocol.
 */
template <typename Buffer, details::io_buffer::decimal_scan_integer... Targets>
	requires details::io_buffer::plain_integer_window<basic_io_buffer_ref<Buffer>, Targets...>
inline constexpr bool input_stream_scan_ready_define(basic_io_buffer_ref<Buffer> input, io_type_t<Targets>...) noexcept
{
	auto p{ibuffer_curr(input)};
	auto end{ibuffer_end(input)};
	using Char = typename Buffer::input_char_type;
	Char const *candidate{p};
	return (::fast_io::details::io_buffer::buffered_decimal_field<Targets>(candidate, static_cast<Char const *>(end)) && ...);
}

/** @brief Tries the decimal tuple in a buffered device's current area before permitting a refill. */
template <typename Buffer, details::io_buffer::decimal_scan_integer... Targets>
	requires details::io_buffer::plain_integer_window<basic_io_buffer_ref<Buffer>, Targets...>
inline constexpr bool input_stream_try_scan_define(basic_io_buffer_ref<Buffer> input, Targets &...targets) noexcept
{
	return details::io_buffer::try_scan_integer_window(input, targets...);
}

/** @brief Tries a mixed integer / scalar-manipulator (e.g. `hex_get`) tuple transactionally in the resident get area. */
template <typename Buffer, typename... Targets>
	requires(sizeof...(Targets) != 0 &&
			 (details::io_buffer::integer_or_scalar_manip_scan_target<Targets> && ...) &&
			 (details::io_buffer::scalar_manip_integer_window_traits<::std::remove_cvref_t<Targets>>::available || ...) &&
			 details::io_buffer::plain_integer_window<basic_io_buffer_ref<Buffer>, ::std::remove_cvref_t<Targets>...>)
inline constexpr bool input_stream_try_scan_define(basic_io_buffer_ref<Buffer> input, Targets &&...targets) noexcept
{
	return details::io_buffer::try_scan_mixed_integer_window(input, ::std::forward<Targets>(targets)...);
}

/**
 * @brief Commits a resident unsigned field before acquiring a suspending device operation.
 * @details A short logical window may still contain a complete field. The canonical resident
 * probe checks it before the caller can request a refill. Both trials leave an incomplete
 * target untouched and leave the same byte available to the refilling state machine.
 */
template <typename Buffer>
	requires(::std::numeric_limits<unsigned>::digits == 32 && details::io_buffer::builtin_decimal_window<basic_io_buffer_ref<Buffer>> &&
			 details::io_buffer::plain_integer_window<basic_io_buffer_ref<Buffer>, unsigned>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool input_stream_try_scan_define(basic_io_buffer_ref<Buffer> input,
																			 unsigned &target) noexcept
{
	if (details::io_buffer::try_scan_resident_unsigned(input, target)) [[likely]]
	{
		return true;
	}
	return details::io_buffer::try_scan_integer_window<false>(input, target);
}

/** @brief Finishes a delimited integer locally before a buffered async scan can request a refill. */
template <typename Buffer, details::io_buffer::bounded_decimal_target Target>
	requires(details::io_buffer::builtin_decimal_window<basic_io_buffer_ref<Buffer>> &&
			 details::io_buffer::plain_integer_window<basic_io_buffer_ref<Buffer>, Target>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool input_stream_try_scan_define(basic_io_buffer_ref<Buffer> input,
																			 Target &target) noexcept
{
	if (details::io_buffer::try_scan_resident_integral(input, target))
	{
		return true;
	}
	// The get area can end before the maximum field width yet still contain a delimiter.
	return details::io_buffer::try_scan_integer_window<false>(input, target);
}

/**
 * @brief Parses a complete resident arithmetic field on the awaiting thread.
 * @details A floating scanner with a transactional current-chunk operation can prove its own
 * boundary, including punctuation. Its successful result commits exactly the returned prefix.
 * A miss leaves the destination and cursor unchanged. For other spellings such as infinity,
 * a nonempty field followed by C whitespace has a physical token boundary in the
 * current get area. Extending that area cannot extend a decimal number across the delimiter.
 * The ordinary contiguous scanner must accept the entire spelling. It writes a private scalar
 * so underflow, overflow and an incomplete exponent retain the original target and cursor on
 * a miss. The ordinary refilling scanner then owns the outcome, including its precise error
 * position. Only the built-in unqualified arithmetic aliases participate in this transaction.
 */
template <typename Buffer, typename Target>
	requires(::std::same_as<Target, ::std::remove_cv_t<Target>> &&
			 !details::io_buffer::decimal_scan_integer<Target> &&
			 !(details::io_buffer::builtin_decimal_window<basic_io_buffer_ref<Buffer>> && details::io_buffer::bounded_decimal_target<Target>) &&
			 ((details::non_character_integral<Target> && !::std::same_as<Target, bool>) || details::my_floating_point<Target>) &&
			 details::io_buffer::plain_integer_window<basic_io_buffer_ref<Buffer>, Target> &&
			 requires(Target &v, typename Buffer::input_char_type const *p) {
				 { scan_contiguous_define(io_reserve_type<typename Buffer::input_char_type,
														  decltype(scan_alias_define(io_alias, v))>,
										  p, p, scan_alias_define(io_alias, v)) } noexcept
					 -> ::std::same_as<parse_result<typename Buffer::input_char_type const *>>;
			 })
inline constexpr bool input_stream_try_scan_define(basic_io_buffer_ref<Buffer> input, Target &target) noexcept
{
	using Char = typename Buffer::input_char_type;
	auto *current{ibuffer_curr(input)};
	Char const *first{current};
	Char const *last{ibuffer_end(input)};
	if (first == last)
	{
		return false;
	}
	Target value{};
	auto proxy{scan_alias_define(io_alias, value)};
	auto tag{io_reserve_type<Char, decltype(proxy)>};
	if constexpr (details::my_floating_point<Target> && current_chunk_context_scannable<Char, decltype(proxy)> &&
				  requires { { scan_context_current_chunk_define(tag, first, last, proxy) } noexcept; })
	{
		constexpr auto minimum{scan_context_current_chunk_minimum_size(io_reserve_type<Char, decltype(proxy)>)};
		if (minimum == 1u || static_cast<::std::size_t>(last - first) >= minimum)
		{
			auto const result{scan_context_current_chunk_define(tag, first, last, proxy)};
			if (result.code == parse_code::ok)
			{
				target = value;
				ibuffer_set_curr(input, current + (result.iter - first));
				return true;
			}
		}
	}
	first = details::find_space_common_impl<false, true>(first, last);
	auto const delimiter{details::find_space_common_impl<false, false>(first, last)};
	if (delimiter == last)
	{
		return false;
	}
	auto result{scan_contiguous_define(tag, first, delimiter, proxy)};
	if (result.code != parse_code::ok || result.iter != delimiter)
	{
		return false;
	}
	target = value;
	ibuffer_set_curr(input, current + (delimiter - current));
	return true;
}

/** @brief Uses the refilling integer state machine and returns the exact failure code after committed progress. */
template <typename Buffer, details::io_buffer::decimal_scan_integer... Targets>
	requires details::io_buffer::plain_integer_window<basic_io_buffer_ref<Buffer>, Targets...>
inline constexpr parse_code input_stream_scan_code_define(basic_io_buffer_ref<Buffer> in, Targets &...targets) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::io_buffer::scan_integer_codes(in, targets...);
}

namespace details::io_buffer
{

template <typename T>
concept tx_fast_io_string_lvalue =
	!::std::is_const_v<::std::remove_reference_t<T>> &&
	::std::is_lvalue_reference_v<T> &&
	requires(::std::remove_cvref_t<T> &s) {
		typename ::std::remove_cvref_t<T>::char_type;
		typename ::std::remove_cvref_t<T>::allocator_type;
		s.imp.begin_ptr;
		s.imp.curr_ptr;
		s.imp.end_ptr;
	};

template <typename T>
inline constexpr bool tx_fast_io_str_manip_v = false;

template <typename T>
inline constexpr bool tx_fast_io_str_manip_line_v = false;

template <::fast_io::manipulators::scalar_flags Flags, typename Str>
	requires(!Flags.noskipws && tx_fast_io_string_lvalue<Str &>)
inline constexpr bool tx_fast_io_str_manip_v<::fast_io::manipulators::scalar_manip_t<Flags, Str &>> = true;

template <::fast_io::manipulators::scalar_flags Flags, typename Str>
	requires(!Flags.noskipws && Flags.line && tx_fast_io_string_lvalue<Str &>)
inline constexpr bool tx_fast_io_str_manip_line_v<::fast_io::manipulators::scalar_manip_t<Flags, Str &>> = true;

FAST_IO_GNU_ALWAYS_INLINE inline char const *tx_find_c_space_fast(char const *first, char const *last) noexcept
{
#if (defined(__SSE2__) || defined(_M_AMD64) || defined(_M_X64)) && FAST_IO_HAS_BUILTIN(__builtin_ia32_pmovmskb128) && \
	FAST_IO_HAS_BUILTIN(__builtin_ctz)
	using v16qi [[__gnu__::__vector_size__(16), __gnu__::__may_alias__]] = char;
	v16qi const v_127{127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127, 127};
	v16qi const v_spc{-96, -96, -96, -96, -96, -96, -96, -96, -96, -96, -96, -96, -96, -96, -96, -96};
	v16qi const v_tab{118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118, 118};
	v16qi const v_ctl{-123, -123, -123, -123, -123, -123, -123, -123, -123, -123, -123, -123, -123, -123, -123, -123};
	char const *p{first};
	while (static_cast<::std::size_t>(last - p) >= 16u)
	{
		v16qi chunk;
		__builtin_memcpy(__builtin_addressof(chunk), p, 16u);
		v16qi const m_sp = static_cast<v16qi>((chunk ^ v_spc) + v_127);
		v16qi const m_ct = static_cast<v16qi>((chunk + v_tab) ^ v_ctl);
		unsigned const mask{static_cast<unsigned>(__builtin_ia32_pmovmskb128(static_cast<v16qi>(m_sp | m_ct)))};
		if (mask != 0u)
		{
			return p + static_cast<unsigned>(__builtin_ctz(mask));
		}
		p += 16;
	}
	for (; p != last; ++p)
	{
		if (::fast_io::char_category::is_c_space(*p))
		{
			return p;
		}
	}
	return last;
#else
	return ::fast_io::find_c_space(first, last);
#endif
}

template <::std::integral Char>
	requires(!::std::same_as<Char, char>)
FAST_IO_GNU_ALWAYS_INLINE inline Char const *tx_find_c_space_fast(Char const *first, Char const *last) noexcept
{
	return ::fast_io::find_c_space(first, last);
}

template <typename Char>
struct tx_null_slot
{
};

template <typename Val>
struct tx_val_slot
{
	Val val{};
};

template <typename Char>
struct tx_str_slot
{
	Char const *ptr{};
	::std::size_t len{};
};

template <typename S1, typename S2>
struct tx_cond_slot
{
	bool pred{};
	S1 s1{};
	S2 s2{};
};

template <typename PackSlot>
struct tx_pack_slot
{
	PackSlot children{};
};

template <typename T>
inline constexpr bool tx_is_parameter_v = false;

template <typename U>
inline constexpr bool tx_is_parameter_v<::fast_io::parameter<U>> = true;

template <bool Available, typename Slot>
struct tx_scan_traits_result
{
	static inline constexpr bool available = Available;
	using slot_type = Slot;
};

template <typename Input, typename Arg>
consteval auto tx_scan_select_traits() noexcept
{
	using Char = typename Input::input_char_type;
	using Clean = ::std::remove_cvref_t<Arg>;
	if constexpr (tx_is_parameter_v<Clean>)
	{
		return tx_scan_select_traits<Input, typename Clean::value_type>();
	}
	else if constexpr (::std::same_as<Clean, ::fast_io::io_null_t>)
	{
		return tx_scan_traits_result<true, tx_null_slot<Char>>{};
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_pack_node_no_parameter_v<Clean>)
	{
		return [&]<typename... Ms>(::fast_io::manipulators::scan_pack_t<Ms...> const *) consteval {
			constexpr bool ok{(decltype(tx_scan_select_traits<Input, Ms>())::available && ...)};
			using slot_t = ::std::conditional_t<
				ok,
				tx_pack_slot<::fast_io::containers::tuple<typename decltype(tx_scan_select_traits<Input, Ms>())::slot_type...>>,
				tx_null_slot<Char>>;
			return tx_scan_traits_result<ok, slot_t>{};
		}(static_cast<Clean const *>(nullptr));
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_condition_node_no_parameter_v<Clean>)
	{
		using r1 = decltype(tx_scan_select_traits<Input, typename Clean::alias_type1>());
		using r2 = decltype(tx_scan_select_traits<Input, typename Clean::alias_type2>());
		constexpr bool ok{r1::available && r2::available};
		using slot_t = ::std::conditional_t<ok, tx_cond_slot<typename r1::slot_type, typename r2::slot_type>, tx_null_slot<Char>>;
		return tx_scan_traits_result<ok, slot_t>{};
	}
	else if constexpr (scalar_manip_integer_window_traits<Clean>::available)
	{
		using Val = typename scalar_manip_integer_window_traits<Clean>::value_type;
		using Proxy = typename scalar_manip_integer_window_traits<Clean>::proxy_type;
		constexpr bool ok =
			!::fast_io::operations::decay::defines::has_status_scan_define<Input, Proxy &> &&
			requires(Char const *p, Proxy prx) {
				{ scan_contiguous_define(io_reserve_type<Char, Proxy>, p, p, prx) } noexcept
					-> ::std::same_as<parse_result<Char const *>>;
				requires FAST_IO_HERBCEPTIONS_NOTHROWS(scan_contiguous_define(io_reserve_type<Char, Proxy>, p, p, prx));
			};
		using slot_t = ::std::conditional_t<ok, tx_val_slot<Val>, tx_null_slot<Char>>;
		return tx_scan_traits_result<ok, slot_t>{};
	}
	else if constexpr (::std::is_lvalue_reference_v<Arg> && !::std::is_const_v<::std::remove_reference_t<Arg>> &&
					   ((::fast_io::details::non_character_integral<Clean> && !::std::same_as<Clean, bool>) ||
						::fast_io::details::my_floating_point<Clean>))
	{
		constexpr bool ok = requires(Clean &v, Char const *p) {
			requires !::fast_io::operations::decay::defines::has_status_scan_define<
				Input, ::std::remove_reference_t<decltype(scan_alias_define(io_alias, v))> &>;
			{ scan_contiguous_define(io_reserve_type<Char, decltype(scan_alias_define(io_alias, v))>, p, p,
									 scan_alias_define(io_alias, v)) } noexcept
				-> ::std::same_as<parse_result<Char const *>>;
			requires FAST_IO_HERBCEPTIONS_NOTHROWS(
				scan_contiguous_define(io_reserve_type<Char, decltype(scan_alias_define(io_alias, v))>, p, p,
									   scan_alias_define(io_alias, v)));
		};
		using slot_t = ::std::conditional_t<ok, tx_val_slot<Clean>, tx_null_slot<Char>>;
		return tx_scan_traits_result<ok, slot_t>{};
	}
	else if constexpr (tx_fast_io_string_lvalue<Arg>)
	{
		constexpr bool ok = ::std::same_as<typename Clean::char_type, Char> &&
							(::std::same_as<typename Clean::allocator_type, ::fast_io::native_global_allocator> ||
							 ::std::same_as<typename Clean::allocator_type, ::fast_io::native_thread_local_allocator>);
		return tx_scan_traits_result<ok, tx_str_slot<Char>>{};
	}
	else if constexpr (tx_fast_io_str_manip_v<Clean>)
	{
		using Str = ::std::remove_cvref_t<decltype(::std::declval<Clean &>().reference)>;
		constexpr bool ok = ::std::same_as<typename Str::char_type, Char> &&
							(::std::same_as<typename Str::allocator_type, ::fast_io::native_global_allocator> ||
							 ::std::same_as<typename Str::allocator_type, ::fast_io::native_thread_local_allocator>);
		return tx_scan_traits_result<ok, tx_str_slot<Char>>{};
	}
	else
	{
		return tx_scan_traits_result<false, tx_null_slot<Char>>{};
	}
}

template <typename Input, typename... Targets>
concept tx_scan_row_admissible =
	sizeof...(Targets) != 0u &&
	!::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<Input> &&
	(decltype(tx_scan_select_traits<Input, Targets>())::available && ...);

template <typename Char>
FAST_IO_GNU_ALWAYS_INLINE inline bool tx_ranges_disjoint(
	Char const *buf_begin, Char const *buf_end, void const *obj_begin, void const *obj_end) noexcept
{
	::std::ranges::less less{};
	return !less(static_cast<void const *>(buf_begin), obj_end) ||
		   !less(obj_begin, static_cast<void const *>(buf_end));
}

template <typename Char, typename Arg, typename Slot>
inline bool tx_scan_parse_node(
	Char const *buf_begin, Char const *last, Char const *&cur, Arg &&arg, Slot &slot) noexcept;

template <typename Char, typename PackArg, typename PackSlot, ::std::size_t... I>
FAST_IO_GNU_ALWAYS_INLINE inline bool tx_scan_parse_pack(
	Char const *buf_begin, Char const *last, Char const *&cur, PackArg &&arg, PackSlot &slot,
	::std::index_sequence<I...>) noexcept
{
	return (tx_scan_parse_node<Char>(
				buf_begin, last, cur,
				::fast_io::containers::get<I>(arg.storage),
				::fast_io::containers::get<I>(slot.children)) &&
			...);
}

template <typename Char, typename Str>
FAST_IO_GNU_ALWAYS_INLINE inline bool tx_scan_parse_cspace_string(
	Char const *buf_begin, Char const *last, Char const *&cur, Str &str, tx_str_slot<Char> &slot) noexcept
{
	auto *dst_obj{::fast_io::freestanding::addressof(str)};
	if (!tx_ranges_disjoint(buf_begin, last, dst_obj, dst_obj + 1) ||
		str.imp.begin_ptr == str.imp.end_ptr ||
		!tx_ranges_disjoint(buf_begin, last, str.imp.begin_ptr, str.imp.end_ptr + 1) ||
		cur == last) [[unlikely]]
	{
		return false;
	}
	auto it{cur};
	if (::fast_io::char_category::is_c_space(*it))
	{
		++it;
		if (it != last && ::fast_io::char_category::is_c_space(*it)) [[unlikely]]
		{
			it = ::fast_io::find_none_c_space(it, last);
		}
		if (it == last)
		{
			return false;
		}
	}
	auto const it_sp{tx_find_c_space_fast(it, last)};
	if (it_sp == last)
	{
		return false;
	}
	::std::size_t const len{static_cast<::std::size_t>(it_sp - it)};
	if (static_cast<::std::size_t>(str.imp.end_ptr - str.imp.begin_ptr) < len) [[unlikely]]
	{
		return false;
	}
	slot.ptr = it;
	slot.len = len;
	cur = it_sp;
	return true;
}

template <typename Char, typename Arg, typename Slot>
inline bool tx_scan_parse_node(
	Char const *buf_begin, Char const *last, Char const *&cur, Arg &&arg, Slot &slot) noexcept
{
	using Clean = ::std::remove_cvref_t<Arg>;
	if constexpr (tx_is_parameter_v<Clean>)
	{
		return tx_scan_parse_node<Char>(buf_begin, last, cur, arg.reference, slot);
	}
	else if constexpr (::std::same_as<Clean, ::fast_io::io_null_t>)
	{
		return true;
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_pack_node_no_parameter_v<Clean>)
	{
		return tx_scan_parse_pack<Char>(
			buf_begin, last, cur, arg, slot, ::std::make_index_sequence<Clean::size>{});
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_condition_node_no_parameter_v<Clean>)
	{
		slot.pred = arg.pred;
		return slot.pred ? tx_scan_parse_node<Char>(buf_begin, last, cur, arg.t1, slot.s1)
						 : tx_scan_parse_node<Char>(buf_begin, last, cur, arg.t2, slot.s2);
	}
	else if constexpr (scalar_manip_integer_window_traits<Clean>::available)
	{
		auto *dst_ptr{::fast_io::freestanding::addressof(arg.reference)};
		if (!tx_ranges_disjoint(buf_begin, last, dst_ptr, dst_ptr + 1)) [[unlikely]]
		{
			return false;
		}
		using Proxy = typename scalar_manip_integer_window_traits<Clean>::proxy_type;
		Proxy proxy{slot.val};
		auto const r{scan_contiguous_define(io_reserve_type<Char, Proxy>, cur, last, proxy)};
		if (r.code != ::fast_io::parse_code::ok || r.iter == last)
		{
			return false;
		}
		cur = r.iter;
		return true;
	}
	else if constexpr (::fast_io::details::non_character_integral<Clean> && !::std::same_as<Clean, bool>)
	{
		auto *dst_ptr{::fast_io::freestanding::addressof(arg)};
		if (!tx_ranges_disjoint(buf_begin, last, dst_ptr, dst_ptr + 1)) [[unlikely]]
		{
			return false;
		}
		auto proxy{scan_alias_define(::fast_io::io_alias, slot.val)};
		auto const r{scan_contiguous_define(io_reserve_type<Char, decltype(proxy)>, cur, last, proxy)};
		if (r.code != ::fast_io::parse_code::ok || r.iter == last)
		{
			return false;
		}
		cur = r.iter;
		return true;
	}
	else if constexpr (::fast_io::details::my_floating_point<Clean>)
	{
		auto *dst_ptr{::fast_io::freestanding::addressof(arg)};
		if (!tx_ranges_disjoint(buf_begin, last, dst_ptr, dst_ptr + 1)) [[unlikely]]
		{
			return false;
		}
		if (cur == last)
		{
			return false;
		}
		auto proxy{scan_alias_define(::fast_io::io_alias, slot.val)};
		auto tag{io_reserve_type<Char, decltype(proxy)>};
		if constexpr (::fast_io::current_chunk_context_scannable<Char, decltype(proxy)> &&
					  requires { { scan_context_current_chunk_define(tag, cur, last, proxy) } noexcept; })
		{
			constexpr auto minimum{scan_context_current_chunk_minimum_size(tag)};
			if (minimum == 1u || static_cast<::std::size_t>(last - cur) >= minimum)
			{
				auto const r{scan_context_current_chunk_define(tag, cur, last, proxy)};
				if (r.code == ::fast_io::parse_code::ok && r.iter != last)
				{
					cur = r.iter;
					return true;
				}
				if (r.code != ::fast_io::parse_code::partial)
				{
					return false;
				}
			}
		}
		auto const tok_beg{::fast_io::details::find_space_common_impl<false, true>(cur, last)};
		auto const delim{::fast_io::details::find_space_common_impl<false, false>(tok_beg, last)};
		if (delim == last)
		{
			return false;
		}
		auto const r{scan_contiguous_define(tag, tok_beg, delim, proxy)};
		if (r.code != ::fast_io::parse_code::ok || r.iter != delim)
		{
			return false;
		}
		cur = delim;
		return true;
	}
	else if constexpr (tx_fast_io_string_lvalue<Arg>)
	{
		return tx_scan_parse_cspace_string<Char>(buf_begin, last, cur, arg, slot);
	}
	else if constexpr (tx_fast_io_str_manip_v<Clean>)
	{
		auto &str{arg.reference};
		if constexpr (tx_fast_io_str_manip_line_v<Clean>)
		{
			auto *dst_obj{::fast_io::freestanding::addressof(str)};
			if (!tx_ranges_disjoint(buf_begin, last, dst_obj, dst_obj + 1) ||
				str.imp.begin_ptr == str.imp.end_ptr ||
				!tx_ranges_disjoint(buf_begin, last, str.imp.begin_ptr, str.imp.end_ptr + 1) ||
				cur == last) [[unlikely]]
			{
				return false;
			}
			auto const it_lf{::fast_io::find_lf(cur, last)};
			if (it_lf == last)
			{
				return false;
			}
			::std::size_t const len{static_cast<::std::size_t>(it_lf - cur)};
			if (static_cast<::std::size_t>(str.imp.end_ptr - str.imp.begin_ptr) < len) [[unlikely]]
			{
				return false;
			}
			slot.ptr = cur;
			slot.len = len;
			cur = it_lf + 1;
			return true;
		}
		else
		{
			return tx_scan_parse_cspace_string<Char>(buf_begin, last, cur, str, slot);
		}
	}
	else
	{
		return false;
	}
}

template <typename Char, typename Arg, typename Slot>
inline void tx_scan_commit_node(Arg &&arg, Slot const &slot) noexcept;

template <typename Char, typename PackArg, typename PackSlot, ::std::size_t... I>
FAST_IO_GNU_ALWAYS_INLINE inline void tx_scan_commit_pack(
	PackArg &&arg, PackSlot const &slot, ::std::index_sequence<I...>) noexcept
{
	(tx_scan_commit_node<Char>(
		 ::fast_io::containers::get<I>(arg.storage),
		 ::fast_io::containers::get<I>(slot.children)),
	 ...);
}

template <typename Char, typename Arg, typename Slot>
inline void tx_scan_commit_node(Arg &&arg, Slot const &slot) noexcept
{
	using Clean = ::std::remove_cvref_t<Arg>;
	if constexpr (tx_is_parameter_v<Clean>)
	{
		tx_scan_commit_node<Char>(arg.reference, slot);
	}
	else if constexpr (::std::same_as<Clean, ::fast_io::io_null_t>)
	{
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_pack_node_no_parameter_v<Clean>)
	{
		tx_scan_commit_pack<Char>(arg, slot, ::std::make_index_sequence<Clean::size>{});
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_condition_node_no_parameter_v<Clean>)
	{
		if (slot.pred)
		{
			tx_scan_commit_node<Char>(arg.t1, slot.s1);
		}
		else
		{
			tx_scan_commit_node<Char>(arg.t2, slot.s2);
		}
	}
	else if constexpr (scalar_manip_integer_window_traits<Clean>::available)
	{
		arg.reference = slot.val;
	}
	else if constexpr ((::fast_io::details::non_character_integral<Clean> && !::std::same_as<Clean, bool>) ||
					   ::fast_io::details::my_floating_point<Clean>)
	{
		arg = slot.val;
	}
	else if constexpr (tx_fast_io_string_lvalue<Arg>)
	{
		if (slot.len != 0u)
		{
			::fast_io::details::non_overlapped_copy_n(slot.ptr, slot.len, arg.imp.begin_ptr);
		}
		*(arg.imp.curr_ptr = arg.imp.begin_ptr + slot.len) = 0;
	}
	else if constexpr (tx_fast_io_str_manip_v<Clean>)
	{
		auto &str{arg.reference};
		if (slot.len != 0u)
		{
			::fast_io::details::non_overlapped_copy_n(slot.ptr, slot.len, str.imp.begin_ptr);
		}
		*(str.imp.curr_ptr = str.imp.begin_ptr + slot.len) = 0;
	}
}

template <typename Char, typename Tuple, ::std::size_t... I, typename... Targets>
FAST_IO_GNU_ALWAYS_INLINE inline bool try_scan_transactional_span_impl(
	Char const *first, Char const *last, Char const *&out_next,
	Tuple &slots, ::std::index_sequence<I...>, Targets &&...targets) noexcept
{
	Char const *cur{first};
	if (!(tx_scan_parse_node<Char>(first, last, cur, targets, ::fast_io::containers::get<I>(slots)) && ...))
	{
		return false;
	}
	(tx_scan_commit_node<Char>(targets, ::fast_io::containers::get<I>(slots)), ...);
	out_next = cur;
	return true;
}

template <typename Input, typename Char, typename... Targets>
FAST_IO_GNU_ALWAYS_INLINE inline bool try_scan_transactional_span(
	Char const *first, Char const *last, Char const *&out_next, Targets &&...targets) noexcept
{
	if (first == last)
	{
		return false;
	}
	::fast_io::containers::tuple<typename decltype(tx_scan_select_traits<Input, Targets>())::slot_type...> slots{};
	return try_scan_transactional_span_impl<Char>(
		first, last, out_next, slots, ::std::index_sequence_for<Targets...>{},
		::std::forward<Targets>(targets)...);
}

} // namespace details::io_buffer

/** @brief All-or-nothing transactional resident-get-area scan for mixed/semantic packs on `basic_io_buffer_ref`. */
template <typename Buffer, typename... Targets>
	requires(details::io_buffer::tx_scan_row_admissible<basic_io_buffer_ref<Buffer>, Targets...> &&
			 ((sizeof...(Targets) > 1u &&
			   !((details::io_buffer::decimal_scan_integer<::std::remove_cvref_t<Targets>> && ...) &&
				 (::std::is_lvalue_reference_v<Targets> && ...)) &&
			   !(details::io_buffer::integer_or_scalar_manip_scan_target<Targets> && ...)) ||
			  (sizeof...(Targets) == 1u &&
			   (::fast_io::details::decay::scan_semantic_target_argument_v<Targets> || ...))))
FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool input_stream_try_scan_define(
	basic_io_buffer_ref<Buffer> input, Targets &&...targets) noexcept
{
	if (::std::is_constant_evaluated())
	{
		return false;
	}
	using Char = typename Buffer::input_char_type;
	auto *begin{ibuffer_curr(input)};
	auto *end{ibuffer_end(input)};
	Char const *next{};
	if (!details::io_buffer::try_scan_transactional_span<basic_io_buffer_ref<Buffer>>(
			static_cast<Char const *>(begin), static_cast<Char const *>(end), next,
			::std::forward<Targets>(targets)...))
	{
		return false;
	}
	ibuffer_set_curr(input, begin + (next - static_cast<Char const *>(begin)));
	return true;
}

/** @brief All-or-nothing transactional decoded-window scan for `basic_itranscoder_ref` without coroutine allocation. */
template <typename Owner, typename... Targets>
	requires(!::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<
				 typename Owner::normalized_input_ref_type> &&
			 details::io_buffer::tx_scan_row_admissible<basic_itranscoder_ref<Owner>, Targets...>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr bool input_stream_try_scan_define(
	basic_itranscoder_ref<Owner> input, Targets &&...targets) noexcept
{
	if (::std::is_constant_evaluated())
	{
		return false;
	}
	using Char = typename Owner::input_char_type;
	auto *const p{input.ptr};
	if (p->public_buffer.buffer_begin == nullptr ||
		(p->state != itranscoder_state::open && p->state != itranscoder_state::finished) ||
		p->byte_boundary_offset != 0u) [[unlikely]]
	{
		return false;
	}
	auto *const begin{p->public_buffer.buffer_curr};
	auto *const end{p->public_buffer.buffer_end};
	Char const *next{};
	if (!details::io_buffer::try_scan_transactional_span<basic_itranscoder_ref<Owner>>(
			static_cast<Char const *>(begin), static_cast<Char const *>(end), next,
			::std::forward<Targets>(targets)...))
	{
		return false;
	}
	p->public_buffer.buffer_curr = begin + (next - static_cast<Char const *>(begin));
	return true;
}

} // namespace fast_io
