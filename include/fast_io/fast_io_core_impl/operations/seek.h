#pragma once

/*
 * Public seek and flush operations (primitive IO level).
 *
 * These algorithms normalize a stream once, traverse complete mutex/unlocked
 * projections, flush the appropriate buffer when required, and dispatch to
 * element- or byte-based seek CPOs with checked conversions. The capability
 * shapes are declared in `refs/seek.h`; this file gives them operation
 * semantics and synchronization.
 */

namespace fast_io::operations
{

namespace decay
{

/*
 * Seek primitives expose the same two transport contracts as read and write.
 * The historical unsuffixed `*_decay` entry is a value owner and therefore
 * retains the platform aggregate ABI visible to address-taking callers.  The
 * `_borrowed` entry is the sole recursive graph: it preserves mutable observer
 * identity across buffer publication and every mutex/unlocked edge.  A named
 * normalized observer reaches the value owner only through the mandatory-
 * inline `_dispatch` bridge and only when the stream author has supplied the
 * `stream_ref_value_transport_safe_define` substitution proof and the target
 * ABI policy admits that representation.  Thus size or triviality alone never
 * turns an inline cursor into a discarded copy, while proven descriptor-like
 * proxies may still arrive in argument registers.
 */

namespace defines
{

template <typename T>
concept has_any_stream_mutex_ref_define =
	::fast_io::operations::decay::defines::has_input_stream_mutex_ref_define<::std::remove_cvref_t<T>> ||
	::fast_io::operations::decay::defines::has_output_stream_mutex_ref_define<::std::remove_cvref_t<T>> ||
	::fast_io::operations::decay::defines::has_io_stream_mutex_ref_define<::std::remove_cvref_t<T>>;

enum class seek_dispatch_operation
{
	buffer_flush,
	seek_bytes,
	seek
};

namespace seek_dispatch_details
{

/// @brief Tests the terminal input capability selected after every mutex layer has been removed.
/// @details A complete mutex protocol proves storage, character-domain preservation, and finite type progress, but it
///          does not prove that the final unlocked observer implements this particular operation. Recursing in the
///          constraint mirrors the executable dispatch exactly. Consequently a well-formed lock wrapper around a
///          non-seekable terminal is rejected during substitution instead of failing in the selected function body.
///          The public helper proves the whole chain once; this `_after_complete_chain` walk deliberately does not
///          re-prove every suffix. Thus an N-layer wrapper costs O(N), rather than the O(N^2) instantiations caused by
///          nesting a full finite-chain proof at each edge.
template <seek_dispatch_operation operation, typename T>
inline consteval bool input_stream_operation_after_complete_chain_impl() noexcept
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<observer_type>)
	{
		using unlocked_type = ::std::remove_cvref_t<decltype(::fast_io::operations::decay::input_stream_unlocked_ref_decay(::std::declval<observer_type &>()))>;
		return input_stream_operation_after_complete_chain_impl<operation, unlocked_type>();
	}
	else if constexpr (operation == seek_dispatch_operation::buffer_flush)
	{
		return ::fast_io::operations::decay::defines::has_input_or_io_stream_buffer_flush_define<observer_type>;
	}
	else if constexpr (operation == seek_dispatch_operation::seek_bytes)
	{
		return ::fast_io::operations::decay::defines::has_input_or_io_stream_seek_bytes_define<observer_type>;
	}
	else
	{
		return ::fast_io::operations::decay::defines::has_input_or_io_stream_seek_define<observer_type>;
	}
}

template <seek_dispatch_operation operation, typename T>
inline consteval bool input_stream_operation_dispatchable_impl() noexcept
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<observer_type> &&
				  !::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<observer_type>)
	{
		return false;
	}
	else
	{
		return input_stream_operation_after_complete_chain_impl<operation, observer_type>();
	}
}

/// @brief Output-direction counterpart of `input_stream_operation_dispatchable_impl`.
template <seek_dispatch_operation operation, typename T>
inline consteval bool output_stream_operation_after_complete_chain_impl() noexcept
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_mutex_ref_define<observer_type>)
	{
		using unlocked_type = ::std::remove_cvref_t<decltype(::fast_io::operations::decay::output_stream_unlocked_ref_decay(::std::declval<observer_type &>()))>;
		return output_stream_operation_after_complete_chain_impl<operation, unlocked_type>();
	}
	else if constexpr (operation == seek_dispatch_operation::buffer_flush)
	{
		return ::fast_io::operations::decay::defines::has_output_or_io_stream_buffer_flush_define<observer_type>;
	}
	else if constexpr (operation == seek_dispatch_operation::seek_bytes)
	{
		return ::fast_io::operations::decay::defines::has_output_or_io_stream_seek_bytes_define<observer_type>;
	}
	else
	{
		return ::fast_io::operations::decay::defines::has_output_or_io_stream_seek_define<observer_type>;
	}
}

template <seek_dispatch_operation operation, typename T>
inline consteval bool output_stream_operation_dispatchable_impl() noexcept
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_mutex_ref_define<observer_type> &&
				  !::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<observer_type>)
	{
		return false;
	}
	else
	{
		return output_stream_operation_after_complete_chain_impl<operation, observer_type>();
	}
}

/// @brief Joint-direction counterpart for io seek and flush operations.
/// @details Any directional marker blocks the direct io CPO because bypassing it would violate its synchronization
///          policy. Only a complete io-specific protocol proves that one guard protects both directions; after that
///          proof, recursion follows the exact io-unlocked CPO until the terminal capability is reached.
template <seek_dispatch_operation operation, typename T>
inline consteval bool io_stream_operation_after_complete_chain_impl() noexcept
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_io_stream_mutex_ref_define<observer_type>)
	{
		using unlocked_type = ::std::remove_cvref_t<decltype(::fast_io::operations::decay::io_stream_unlocked_ref_decay(::std::declval<observer_type &>()))>;
		return io_stream_operation_after_complete_chain_impl<operation, unlocked_type>();
	}
	else if constexpr (::fast_io::operations::decay::defines::has_any_stream_mutex_ref_define<observer_type>)
	{
		// A directional marker cannot be consumed by joint io dispatch. It still owns synchronization policy, so the
		// direct io operation must not bypass it even after an outer io layer has been removed.
		return false;
	}
	else if constexpr (operation == seek_dispatch_operation::buffer_flush)
	{
		return ::fast_io::operations::decay::defines::has_io_stream_buffer_flush_define<observer_type>;
	}
	else if constexpr (operation == seek_dispatch_operation::seek_bytes)
	{
		return ::fast_io::operations::decay::defines::has_io_stream_seek_bytes_define<observer_type>;
	}
	else
	{
		return ::fast_io::operations::decay::defines::has_io_stream_seek_define<observer_type>;
	}
}

template <seek_dispatch_operation operation, typename T>
inline consteval bool io_stream_operation_dispatchable_impl() noexcept
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_any_stream_mutex_ref_define<observer_type> &&
				  !::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<observer_type>)
	{
		return false;
	}
	else
	{
		return io_stream_operation_after_complete_chain_impl<operation, observer_type>();
	}
}

} // namespace seek_dispatch_details

/// A mutex marker owns dispatch policy for its direction. A direct CPO must not bypass a malformed lock wrapper.
/// Operation admission therefore follows the finite unlocked chain and verifies the selected terminal CPO.
template <typename T>
concept input_stream_buffer_flush_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::input_stream_operation_dispatchable_impl<
		seek_dispatch_operation::buffer_flush, T>();

template <typename T>
concept output_stream_buffer_flush_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::output_stream_operation_dispatchable_impl<
		seek_dispatch_operation::buffer_flush, T>();

template <typename T>
concept io_stream_buffer_flush_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::io_stream_operation_dispatchable_impl<
		seek_dispatch_operation::buffer_flush, T>();

template <typename T>
concept input_stream_seek_bytes_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::input_stream_operation_dispatchable_impl<
		seek_dispatch_operation::seek_bytes, T>();

template <typename T>
concept output_stream_seek_bytes_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::output_stream_operation_dispatchable_impl<
		seek_dispatch_operation::seek_bytes, T>();

template <typename T>
concept io_stream_seek_bytes_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::io_stream_operation_dispatchable_impl<
		seek_dispatch_operation::seek_bytes, T>();

template <typename T>
concept input_stream_seek_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::input_stream_operation_dispatchable_impl<
		seek_dispatch_operation::seek, T>();

template <typename T>
concept output_stream_seek_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::output_stream_operation_dispatchable_impl<
		seek_dispatch_operation::seek, T>();

template <typename T>
concept io_stream_seek_dispatchable =
	::fast_io::operations::decay::defines::seek_dispatch_details::io_stream_operation_dispatchable_impl<
		seek_dispatch_operation::seek, T>();

} // namespace defines

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_buffer_flush_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void input_stream_buffer_flush_decay_borrowed(T &t)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<observer_type>)
	{
		// The complete protocol proves that the guard is storable, preserves the input character domain, and unwraps
		// to a different type. Holding the guard across recursive dispatch makes buffer-state publication atomic.
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::input_stream_mutex_ref_decay(t)};
		// `decltype(auto)` owns a prvalue unlocked proxy but preserves a stable reference result. Passing the named
		// local then borrows either representation; recursive synchronization never copies an observer.
		decltype(auto) unlocked{::fast_io::operations::decay::input_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::input_stream_buffer_flush_decay_borrowed(unlocked);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_input_stream_buffer_flush_define<observer_type>)
	{
		return input_stream_buffer_flush_define(t);
	}
	else
	{
		return io_stream_buffer_flush_define(t);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_buffer_flush_dispatchable<T>)
inline constexpr void input_stream_buffer_flush_decay(T t)
{
	return ::fast_io::operations::decay::input_stream_buffer_flush_decay_borrowed(t);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_buffer_flush_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void input_stream_buffer_flush_decay_dispatch(T &t)
{
	if constexpr (::fast_io::operations::defines::abi_value_input_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::input_stream_buffer_flush_decay(t);
	}
	else
	{
		return ::fast_io::operations::decay::input_stream_buffer_flush_decay_borrowed(t);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_buffer_flush_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void output_stream_buffer_flush_decay_borrowed(T &t)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<observer_type>)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::output_stream_mutex_ref_decay(t)};
		decltype(auto) unlocked{::fast_io::operations::decay::output_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::output_stream_buffer_flush_decay_borrowed(unlocked);
	}
	else if constexpr (::fast_io::operations::decay::defines::has_output_stream_buffer_flush_define<observer_type>)
	{
		return output_stream_buffer_flush_define(t);
	}
	else
	{
		return io_stream_buffer_flush_define(t);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_buffer_flush_dispatchable<T>)
inline constexpr void output_stream_buffer_flush_decay(T t)
{
	return ::fast_io::operations::decay::output_stream_buffer_flush_decay_borrowed(t);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_buffer_flush_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void output_stream_buffer_flush_decay_dispatch(T &t)
{
	if constexpr (::fast_io::operations::defines::abi_value_output_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::output_stream_buffer_flush_decay(t);
	}
	else
	{
		return ::fast_io::operations::decay::output_stream_buffer_flush_decay_borrowed(t);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_buffer_flush_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void io_stream_buffer_flush_decay_borrowed(T &t)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<observer_type>)
	{
		// An io flush consumes both directions' pending state, so only the io-specific mutex/unlocked pair can prove
		// that one critical section protects the whole state transition.
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(t)};
		decltype(auto) unlocked{::fast_io::operations::decay::io_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::io_stream_buffer_flush_decay_borrowed(unlocked);
	}
	else
	{
		return io_stream_buffer_flush_define(t);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_buffer_flush_dispatchable<T>)
inline constexpr void io_stream_buffer_flush_decay(T t)
{
	return ::fast_io::operations::decay::io_stream_buffer_flush_decay_borrowed(t);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_buffer_flush_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void io_stream_buffer_flush_decay_dispatch(T &t)
{
	if constexpr (::fast_io::operations::defines::abi_value_io_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::io_stream_buffer_flush_decay(t);
	}
	else
	{
		return ::fast_io::operations::decay::io_stream_buffer_flush_decay_borrowed(t);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t input_stream_seek_bytes_decay_borrowed(T &t, ::fast_io::intfpos_t off,
																			 ::fast_io::seekdir skd)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<observer_type>)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::input_stream_mutex_ref_decay(t)};
		decltype(auto) unlocked{::fast_io::operations::decay::input_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::input_stream_seek_bytes_decay_borrowed(unlocked, off, skd);
	}
	else
	{
		if constexpr (::fast_io::operations::decay::defines::has_ibuffer_basic_operations<observer_type>)
		{
			if (skd == ::fast_io::seekdir::cur)
			{
				off = ::fast_io::details::adjust_instm_offset(
					(ibuffer_end(t) - ibuffer_curr(t)) *
						static_cast<::std::ptrdiff_t>(sizeof(typename observer_type::input_char_type)),
					off);
			}
		}
		if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_buffer_flush_define<observer_type>)
		{
			::fast_io::operations::decay::input_stream_buffer_flush_decay_borrowed(t);
		}
		if constexpr (::fast_io::operations::decay::defines::has_input_stream_seek_bytes_define<observer_type>)
		{
			return input_stream_seek_bytes_define(t, off, skd);
		}
		else
		{
			return io_stream_seek_bytes_define(t, off, skd);
		}
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<T>)
inline constexpr ::fast_io::intfpos_t input_stream_seek_bytes_decay(T t, ::fast_io::intfpos_t off,
																	::fast_io::seekdir skd)
{
	return ::fast_io::operations::decay::input_stream_seek_bytes_decay_borrowed(t, off, skd);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
input_stream_seek_bytes_decay_dispatch(T &t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	if constexpr (::fast_io::operations::defines::abi_value_input_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::input_stream_seek_bytes_decay(t, off, skd);
	}
	else
	{
		return ::fast_io::operations::decay::input_stream_seek_bytes_decay_borrowed(t, off, skd);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void input_stream_rewind_bytes_decay(T t)
{
	::fast_io::operations::decay::input_stream_seek_bytes_decay_borrowed(t, 0, ::fast_io::seekdir::beg);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t output_stream_seek_bytes_decay_borrowed(T &t, ::fast_io::intfpos_t off,
																			  ::fast_io::seekdir skd)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<observer_type>)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::output_stream_mutex_ref_decay(t)};
		decltype(auto) unlocked{::fast_io::operations::decay::output_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::output_stream_seek_bytes_decay_borrowed(unlocked, off, skd);
	}
	else
	{
		if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_buffer_flush_define<observer_type>)
		{
			::fast_io::operations::decay::output_stream_buffer_flush_decay_borrowed(t);
		}
		if constexpr (::fast_io::operations::decay::defines::has_output_stream_seek_bytes_define<observer_type>)
		{
			return output_stream_seek_bytes_define(t, off, skd);
		}
		else
		{
			return io_stream_seek_bytes_define(t, off, skd);
		}
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<T>)
inline constexpr ::fast_io::intfpos_t output_stream_seek_bytes_decay(T t, ::fast_io::intfpos_t off,
																	 ::fast_io::seekdir skd)
{
	return ::fast_io::operations::decay::output_stream_seek_bytes_decay_borrowed(t, off, skd);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
output_stream_seek_bytes_decay_dispatch(T &t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	if constexpr (::fast_io::operations::defines::abi_value_output_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::output_stream_seek_bytes_decay(t, off, skd);
	}
	else
	{
		return ::fast_io::operations::decay::output_stream_seek_bytes_decay_borrowed(t, off, skd);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void output_stream_rewind_bytes_decay(T t)
{
	::fast_io::operations::decay::output_stream_seek_bytes_decay_borrowed(t, 0, ::fast_io::seekdir::beg);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t io_stream_seek_bytes_decay_borrowed(T &t, ::fast_io::intfpos_t off,
																		  ::fast_io::seekdir skd)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<observer_type>)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(t)};
		decltype(auto) unlocked{::fast_io::operations::decay::io_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::io_stream_seek_bytes_decay_borrowed(unlocked, off, skd);
	}
	else
	{
		if constexpr (::fast_io::operations::decay::defines::has_ibuffer_basic_operations<observer_type>)
		{
			if (skd == ::fast_io::seekdir::cur)
			{
				off = ::fast_io::details::adjust_instm_offset(
					(ibuffer_end(t) - ibuffer_curr(t)) *
						static_cast<::std::ptrdiff_t>(sizeof(typename observer_type::input_char_type)),
					off);
			}
		}
		if constexpr (::fast_io::operations::decay::defines::has_io_stream_buffer_flush_define<observer_type>)
		{
			::fast_io::operations::decay::io_stream_buffer_flush_decay_borrowed(t);
		}
		return io_stream_seek_bytes_define(t, off, skd);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<T>)
inline constexpr ::fast_io::intfpos_t io_stream_seek_bytes_decay(T t, ::fast_io::intfpos_t off,
																 ::fast_io::seekdir skd)
{
	return ::fast_io::operations::decay::io_stream_seek_bytes_decay_borrowed(t, off, skd);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
io_stream_seek_bytes_decay_dispatch(T &t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	if constexpr (::fast_io::operations::defines::abi_value_io_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::io_stream_seek_bytes_decay(t, off, skd);
	}
	else
	{
		return ::fast_io::operations::decay::io_stream_seek_bytes_decay_borrowed(t, off, skd);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void io_stream_rewind_bytes_decay(T t)
{
	::fast_io::operations::decay::io_stream_seek_bytes_decay_borrowed(t, 0, ::fast_io::seekdir::beg);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_seek_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t input_stream_seek_decay_borrowed(T &t, ::fast_io::intfpos_t off,
																	   ::fast_io::seekdir skd)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<observer_type>)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::input_stream_mutex_ref_decay(t)};
		decltype(auto) unlocked{::fast_io::operations::decay::input_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::input_stream_seek_decay_borrowed(unlocked, off, skd);
	}
	else
	{
		if constexpr (::fast_io::operations::decay::defines::has_ibuffer_basic_operations<observer_type>)
		{
			if (skd == ::fast_io::seekdir::cur)
			{
				off = ::fast_io::details::adjust_instm_offset(ibuffer_end(t) - ibuffer_curr(t), off);
			}
		}
		if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_buffer_flush_define<observer_type>)
		{
			::fast_io::operations::decay::input_stream_buffer_flush_decay_borrowed(t);
		}
		if constexpr (::fast_io::operations::decay::defines::has_input_stream_seek_define<observer_type>)
		{
			return input_stream_seek_define(t, off, skd);
		}
		else
		{
			return io_stream_seek_define(t, off, skd);
		}
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_seek_dispatchable<T>)
inline constexpr ::fast_io::intfpos_t input_stream_seek_decay(T t, ::fast_io::intfpos_t off,
															  ::fast_io::seekdir skd)
{
	return ::fast_io::operations::decay::input_stream_seek_decay_borrowed(t, off, skd);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_seek_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
input_stream_seek_decay_dispatch(T &t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	if constexpr (::fast_io::operations::defines::abi_value_input_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::input_stream_seek_decay(t, off, skd);
	}
	else
	{
		return ::fast_io::operations::decay::input_stream_seek_decay_borrowed(t, off, skd);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::input_stream_seek_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void input_stream_rewind_decay(T t)
{
	::fast_io::operations::decay::input_stream_seek_decay_borrowed(t, 0, ::fast_io::seekdir::beg);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_seek_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t output_stream_seek_decay_borrowed(T &t, ::fast_io::intfpos_t off,
																		::fast_io::seekdir skd)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<observer_type>)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::output_stream_mutex_ref_decay(t)};
		decltype(auto) unlocked{::fast_io::operations::decay::output_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::output_stream_seek_decay_borrowed(unlocked, off, skd);
	}
	else
	{
		if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_buffer_flush_define<observer_type>)
		{
			::fast_io::operations::decay::output_stream_buffer_flush_decay_borrowed(t);
		}
		if constexpr (::fast_io::operations::decay::defines::has_output_stream_seek_define<observer_type>)
		{
			return output_stream_seek_define(t, off, skd);
		}
		else
		{
			return io_stream_seek_define(t, off, skd);
		}
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_seek_dispatchable<T>)
inline constexpr ::fast_io::intfpos_t output_stream_seek_decay(T t, ::fast_io::intfpos_t off,
															   ::fast_io::seekdir skd)
{
	return ::fast_io::operations::decay::output_stream_seek_decay_borrowed(t, off, skd);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_seek_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
output_stream_seek_decay_dispatch(T &t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	if constexpr (::fast_io::operations::defines::abi_value_output_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::output_stream_seek_decay(t, off, skd);
	}
	else
	{
		return ::fast_io::operations::decay::output_stream_seek_decay_borrowed(t, off, skd);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::output_stream_seek_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void output_stream_rewind_decay(T t)
{
	::fast_io::operations::decay::output_stream_seek_decay_borrowed(t, 0, ::fast_io::seekdir::beg);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_seek_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t io_stream_seek_decay_borrowed(T &t, ::fast_io::intfpos_t off,
																	::fast_io::seekdir skd)
{
	using observer_type = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<observer_type>)
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::io_stream_mutex_ref_decay(t)};
		decltype(auto) unlocked{::fast_io::operations::decay::io_stream_unlocked_ref_decay(t)};
		return ::fast_io::operations::decay::io_stream_seek_decay_borrowed(unlocked, off, skd);
	}
	else
	{
		if constexpr (::fast_io::operations::decay::defines::has_ibuffer_basic_operations<observer_type>)
		{
			if (skd == ::fast_io::seekdir::cur)
			{
				off = ::fast_io::details::adjust_instm_offset(ibuffer_end(t) - ibuffer_curr(t), off);
			}
		}
		if constexpr (::fast_io::operations::decay::defines::has_io_stream_buffer_flush_define<observer_type>)
		{
			::fast_io::operations::decay::io_stream_buffer_flush_decay_borrowed(t);
		}
		return io_stream_seek_define(t, off, skd);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_seek_dispatchable<T>)
inline constexpr ::fast_io::intfpos_t io_stream_seek_decay(T t, ::fast_io::intfpos_t off,
														   ::fast_io::seekdir skd)
{
	return ::fast_io::operations::decay::io_stream_seek_decay_borrowed(t, off, skd);
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_seek_dispatchable<T>)
FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
io_stream_seek_decay_dispatch(T &t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	if constexpr (::fast_io::operations::defines::abi_value_io_stream_ref_result<T &>)
	{
		return ::fast_io::operations::decay::io_stream_seek_decay(t, off, skd);
	}
	else
	{
		return ::fast_io::operations::decay::io_stream_seek_decay_borrowed(t, off, skd);
	}
}

template <typename T>
	requires(::fast_io::operations::decay::defines::io_stream_seek_dispatchable<T>)
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void io_stream_rewind_decay(T t)
{
	::fast_io::operations::decay::io_stream_seek_decay_borrowed(t, 0, ::fast_io::seekdir::beg);
}

} // namespace decay

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t input_stream_seek_bytes(T &&t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	// The normalized expression is the only owner when the stream-ref CPO returns a prvalue. `decltype(auto)` also
	// preserves the reference selected by ABI-aware normalization for a large or noncopyable lvalue observer.
	decltype(auto) observer{::fast_io::operations::input_stream_ref(t)};
	return ::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(observer, off, skd);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t output_stream_seek_bytes(T &&t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	decltype(auto) observer{::fast_io::operations::output_stream_ref(t)};
	return ::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(observer, off, skd);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t io_stream_seek_bytes(T &&t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	decltype(auto) observer{::fast_io::operations::io_stream_ref(t)};
	return ::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(observer, off, skd);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t input_stream_seek(T &&t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	decltype(auto) observer{::fast_io::operations::input_stream_ref(t)};
	return ::fast_io::operations::decay::input_stream_seek_decay_dispatch(observer, off, skd);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t output_stream_seek(T &&t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	decltype(auto) observer{::fast_io::operations::output_stream_ref(t)};
	return ::fast_io::operations::decay::output_stream_seek_decay_dispatch(observer, off, skd);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr ::fast_io::intfpos_t io_stream_seek(T &&t, ::fast_io::intfpos_t off, ::fast_io::seekdir skd)
{
	decltype(auto) observer{::fast_io::operations::io_stream_ref(t)};
	return ::fast_io::operations::decay::io_stream_seek_decay_dispatch(observer, off, skd);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void input_stream_rewind_bytes(T &&t)
{
	decltype(auto) observer{::fast_io::operations::input_stream_ref(t)};
	::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(observer, 0, ::fast_io::seekdir::beg);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void output_stream_rewind_bytes(T &&t)
{
	decltype(auto) observer{::fast_io::operations::output_stream_ref(t)};
	::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(observer, 0, ::fast_io::seekdir::beg);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void io_stream_rewind_bytes(T &&t)
{
	decltype(auto) observer{::fast_io::operations::io_stream_ref(t)};
	::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(observer, 0, ::fast_io::seekdir::beg);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void input_stream_rewind(T &&t)
{
	decltype(auto) observer{::fast_io::operations::input_stream_ref(t)};
	::fast_io::operations::decay::input_stream_seek_decay_dispatch(observer, 0, ::fast_io::seekdir::beg);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void output_stream_rewind(T &&t)
{
	decltype(auto) observer{::fast_io::operations::output_stream_ref(t)};
	::fast_io::operations::decay::output_stream_seek_decay_dispatch(observer, 0, ::fast_io::seekdir::beg);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void io_stream_rewind(T &&t)
{
	decltype(auto) observer{::fast_io::operations::io_stream_ref(t)};
	::fast_io::operations::decay::io_stream_seek_decay_dispatch(observer, 0, ::fast_io::seekdir::beg);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void input_stream_buffer_flush(T &&t)
{
	decltype(auto) observer{::fast_io::operations::input_stream_ref(t)};
	::fast_io::operations::decay::input_stream_buffer_flush_decay_dispatch(observer);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void output_stream_buffer_flush(T &&t)
{
	decltype(auto) observer{::fast_io::operations::output_stream_ref(t)};
	::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(observer);
}

template <typename T>
#if __has_cpp_attribute(__gnu__::__always_inline__)
[[__gnu__::__always_inline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::forceinline)
[[msvc::forceinline]]
#endif
inline constexpr void io_stream_buffer_flush(T &&t)
{
	decltype(auto) observer{::fast_io::operations::io_stream_ref(t)};
	::fast_io::operations::decay::io_stream_buffer_flush_decay_dispatch(observer);
}

} // namespace fast_io::operations

namespace fast_io::details
{

/**
 * @brief Internal trait (not a public ADL CPO) providing non-mutating current/EOF
 *        byte-offset inspection for OS handles and buffered wrappers.
 * @details Specializations query the logical byte offset or file size without
 *          discarding unread user-space input buffers or issuing mutating cursor-set
 *          system calls.
 */
template <typename Obs>
struct nonmutating_stream_offset_traits
{
	static inline constexpr bool available = false;
};

template <bool IsWrite, typename Obs>
[[nodiscard]] inline constexpr bool
try_query_nonmutating_cur_bytes(Obs &obs, ::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
{
	using obs_t = ::std::remove_cvref_t<Obs>;
	if constexpr (nonmutating_stream_offset_traits<obs_t>::available)
	{
		return nonmutating_stream_offset_traits<obs_t>::try_query_cur_bytes(obs, out);
	}
	else if constexpr (requires {
						   { positioned_cur_offset_bytes_define(obs) } -> ::std::convertible_to<::fast_io::intfpos_t>;
					   })
	{
		out = static_cast<::fast_io::intfpos_t>(positioned_cur_offset_bytes_define(obs));
		return true;
	}
	else if constexpr (!IsWrite &&
					   (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<obs_t> ||
						::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<obs_t>))
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::input_stream_mutex_ref_decay(obs)};
		decltype(auto) uobs{::fast_io::operations::decay::input_stream_unlocked_ref_decay(obs)};
		return try_query_nonmutating_cur_bytes<false>(uobs, out);
	}
	else if constexpr (IsWrite &&
					   (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<obs_t> ||
						::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<obs_t>))
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::output_stream_mutex_ref_decay(obs)};
		decltype(auto) uobs{::fast_io::operations::decay::output_stream_unlocked_ref_decay(obs)};
		return try_query_nonmutating_cur_bytes<true>(uobs, out);
	}
	else if constexpr (!::fast_io::operations::decay::defines::has_ibuffer_basic_operations<obs_t>)
	{
		if constexpr (!IsWrite && ::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<obs_t>)
		{
			out = ::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur);
			return true;
		}
		else if constexpr (IsWrite && ::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<obs_t>)
		{
			out = ::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur);
			return true;
		}
		else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t>)
		{
			out = ::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur);
			return true;
		}
		else if constexpr (!IsWrite && ::fast_io::operations::decay::defines::input_stream_seek_dispatchable<obs_t>)
		{
			out = checked_positioned_scale_unit<typename obs_t::input_char_type>(
				::fast_io::operations::decay::input_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::cur));
			return true;
		}
		else if constexpr (IsWrite && ::fast_io::operations::decay::defines::output_stream_seek_dispatchable<obs_t>)
		{
			out = checked_positioned_scale_unit<typename obs_t::output_char_type>(
				::fast_io::operations::decay::output_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::cur));
			return true;
		}
		else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_dispatchable<obs_t>)
		{
			out = checked_positioned_scale_unit<typename obs_t::input_char_type>(
				::fast_io::operations::decay::io_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::cur));
			return true;
		}
		else
		{
			return false;
		}
	}
	else
	{
		return false;
	}
}

template <bool IsWrite, typename Obs>
[[nodiscard]] inline constexpr bool
try_query_nonmutating_end_bytes(Obs &obs, ::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
{
	using obs_t = ::std::remove_cvref_t<Obs>;
	if constexpr (nonmutating_stream_offset_traits<obs_t>::available)
	{
		return nonmutating_stream_offset_traits<obs_t>::try_query_end_bytes(obs, out);
	}
	else if constexpr (requires {
						   { positioned_end_offset_bytes_define(obs) } -> ::std::convertible_to<::fast_io::intfpos_t>;
					   })
	{
		out = static_cast<::fast_io::intfpos_t>(positioned_end_offset_bytes_define(obs));
		return true;
	}
	else if constexpr (!IsWrite &&
					   (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<obs_t> ||
						::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<obs_t>))
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::input_stream_mutex_ref_decay(obs)};
		decltype(auto) uobs{::fast_io::operations::decay::input_stream_unlocked_ref_decay(obs)};
		return try_query_nonmutating_end_bytes<false>(uobs, out);
	}
	else if constexpr (IsWrite &&
					   (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<obs_t> ||
						::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<obs_t>))
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::output_stream_mutex_ref_decay(obs)};
		decltype(auto) uobs{::fast_io::operations::decay::output_stream_unlocked_ref_decay(obs)};
		return try_query_nonmutating_end_bytes<true>(uobs, out);
	}
	else if constexpr (requires {
						   { region_size_define(obs) } noexcept -> ::std::same_as<::std::size_t>;
					   })
	{
		out = resolve_positioned_beg_raw(region_size_define(obs));
		return true;
	}
	else if constexpr (requires { status(obs).size; })
	{
		if constexpr (::fast_io::operations::decay::defines::has_obuffer_basic_operations<obs_t> &&
					  ::fast_io::operations::decay::defines::output_stream_buffer_flush_dispatchable<obs_t>)
		{
			if (obuffer_begin(obs) != obuffer_curr(obs))
			{
				::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(obs);
			}
		}
		else if constexpr (IsWrite &&
						   ::fast_io::operations::decay::defines::output_stream_buffer_flush_dispatchable<obs_t>)
		{
			::fast_io::operations::decay::output_stream_buffer_flush_decay_dispatch(obs);
		}
		out = resolve_positioned_beg_raw(status(obs).size);
		return true;
	}
	else
	{
		return false;
	}
}

/**
 * @brief Validates `(off, sdir)` and pins `cur`/`end` to an absolute `beg` offset once
 *        before a multi-step positioned transfer whenever non-mutating inspection is supported.
 * @details Pinning `end` before the first write chunk prevents growing-EOF drift across chunks,
 *          and pinning `cur` amortizes `N` offset queries into 1 while keeping pure-`P` minimal
 *          devices (which have no `seek` or `status`) working via direct `(off, sdir)` forwarding.
 */
template <bool IsWrite, typename Obs>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void
pin_positioned_offset_for_multistep(Obs &obs, ::fast_io::intfpos_t &off,
									::fast_io::seekdir &sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	validate_positioned_request_coord(off, sdir);
	if (sdir == ::fast_io::seekdir::beg)
	{
		return;
	}
	::fast_io::intfpos_t base{};
	if (sdir == ::fast_io::seekdir::cur)
	{
		if (try_query_nonmutating_cur_bytes<IsWrite>(obs, base))
		{
			off = checked_positioned_add_delta(base, off);
			sdir = ::fast_io::seekdir::beg;
		}
	}
	else
	{
		if (try_query_nonmutating_end_bytes<IsWrite>(obs, base))
		{
			off = checked_positioned_add_delta(base, off);
			sdir = ::fast_io::seekdir::beg;
		}
	}
}

template <bool IsWrite, typename Obs>
[[nodiscard]] inline constexpr ::fast_io::intfpos_t
query_positioned_cur_bytes(Obs &obs) FAST_IO_HERBCEPTIONS_THROWS
{
	using obs_t = ::std::remove_cvref_t<Obs>;
	::fast_io::intfpos_t nonmut_out{};
	if (try_query_nonmutating_cur_bytes<IsWrite>(obs, nonmut_out))
	{
		return nonmut_out;
	}
	if constexpr (!IsWrite &&
				  (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<obs_t> ||
				   ::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<obs_t>))
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::input_stream_mutex_ref_decay(obs)};
		decltype(auto) uobs{::fast_io::operations::decay::input_stream_unlocked_ref_decay(obs)};
		return query_positioned_cur_bytes<false>(uobs);
	}
	else if constexpr (IsWrite &&
					   (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<obs_t> ||
						::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<obs_t>))
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::output_stream_mutex_ref_decay(obs)};
		decltype(auto) uobs{::fast_io::operations::decay::output_stream_unlocked_ref_decay(obs)};
		return query_positioned_cur_bytes<true>(uobs);
	}
	else if constexpr (!IsWrite && ::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<obs_t>)
	{
		return ::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur);
	}
	else if constexpr (IsWrite && ::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<obs_t>)
	{
		return ::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur);
	}
	else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t>)
	{
		return ::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur);
	}
	else if constexpr (!IsWrite && ::fast_io::operations::decay::defines::input_stream_seek_dispatchable<obs_t>)
	{
		return checked_positioned_scale_unit<typename obs_t::input_char_type>(
			::fast_io::operations::decay::input_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::cur));
	}
	else if constexpr (IsWrite && ::fast_io::operations::decay::defines::output_stream_seek_dispatchable<obs_t>)
	{
		return checked_positioned_scale_unit<typename obs_t::output_char_type>(
			::fast_io::operations::decay::output_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::cur));
	}
	else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_dispatchable<obs_t>)
	{
		return checked_positioned_scale_unit<typename obs_t::input_char_type>(
			::fast_io::operations::decay::io_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::cur));
	}
	else
	{
		raise_region_invalid();
	}
}

template <bool IsWrite, typename Obs>
[[nodiscard]] inline constexpr ::fast_io::intfpos_t
query_positioned_end_bytes(Obs &obs) FAST_IO_HERBCEPTIONS_THROWS
{
	using obs_t = ::std::remove_cvref_t<Obs>;
	::fast_io::intfpos_t nonmut_out{};
	if (try_query_nonmutating_end_bytes<IsWrite>(obs, nonmut_out))
	{
		return nonmut_out;
	}
	if constexpr (!IsWrite &&
				  (::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<obs_t> ||
				   ::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<obs_t>))
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::input_stream_mutex_ref_decay(obs)};
		decltype(auto) uobs{::fast_io::operations::decay::input_stream_unlocked_ref_decay(obs)};
		return query_positioned_end_bytes<false>(uobs);
	}
	else if constexpr (IsWrite &&
					   (::fast_io::operations::decay::defines::has_complete_output_stream_mutex_protocol<obs_t> ||
						::fast_io::operations::decay::defines::has_complete_io_stream_mutex_protocol<obs_t>))
	{
		::fast_io::operations::decay::stream_ref_decay_lock_guard lg{
			::fast_io::operations::decay::output_stream_mutex_ref_decay(obs)};
		decltype(auto) uobs{::fast_io::operations::decay::output_stream_unlocked_ref_decay(obs)};
		return query_positioned_end_bytes<true>(uobs);
	}
	else if constexpr (::fast_io::operations::decay::defines::io_stream_seek_bytes_dispatchable<obs_t>)
	{
		auto const saved{::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur)};
		auto const end_b{::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::end)};
		(void)::fast_io::operations::decay::io_stream_seek_bytes_decay_dispatch(obs, saved, ::fast_io::seekdir::beg);
		return end_b;
	}
	else if constexpr (!IsWrite && ::fast_io::operations::decay::defines::input_stream_seek_bytes_dispatchable<obs_t>)
	{
		auto const saved{::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur)};
		auto const end_b{::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::end)};
		(void)::fast_io::operations::decay::input_stream_seek_bytes_decay_dispatch(obs, saved, ::fast_io::seekdir::beg);
		return end_b;
	}
	else if constexpr (IsWrite && ::fast_io::operations::decay::defines::output_stream_seek_bytes_dispatchable<obs_t>)
	{
		auto const saved{::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::cur)};
		auto const end_b{::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(obs, 0, ::fast_io::seekdir::end)};
		(void)::fast_io::operations::decay::output_stream_seek_bytes_decay_dispatch(obs, saved, ::fast_io::seekdir::beg);
		return end_b;
	}
	else if constexpr (!IsWrite && ::fast_io::operations::decay::defines::input_stream_seek_dispatchable<obs_t>)
	{
		auto const saved{::fast_io::operations::decay::input_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::cur)};
		auto const end_u{::fast_io::operations::decay::input_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::end)};
		(void)::fast_io::operations::decay::input_stream_seek_decay_dispatch(obs, saved, ::fast_io::seekdir::beg);
		return checked_positioned_scale_unit<typename obs_t::input_char_type>(end_u);
	}
	else if constexpr (IsWrite && ::fast_io::operations::decay::defines::output_stream_seek_dispatchable<obs_t>)
	{
		auto const saved{::fast_io::operations::decay::output_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::cur)};
		auto const end_u{::fast_io::operations::decay::output_stream_seek_decay_dispatch(obs, 0, ::fast_io::seekdir::end)};
		(void)::fast_io::operations::decay::output_stream_seek_decay_dispatch(obs, saved, ::fast_io::seekdir::beg);
		return checked_positioned_scale_unit<typename obs_t::output_char_type>(end_u);
	}
	else
	{
		raise_region_invalid();
	}
}

template <bool IsWrite, typename Obs, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
resolve_positioned_byte_offset_norm(Obs &obs, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const raw_off{extract_coordinate_offset(pos)};
	if constexpr (coordinate_has_static_seekdir<Pos>())
	{
		constexpr ::fast_io::seekdir sdir{coordinate_static_seekdir<Pos>()};
		if constexpr (sdir == ::fast_io::seekdir::beg)
		{
			return resolve_positioned_beg_raw(raw_off);
		}
		else if constexpr (sdir == ::fast_io::seekdir::cur)
		{
			return checked_positioned_add_delta(query_positioned_cur_bytes<IsWrite>(obs), raw_off);
		}
		else
		{
			return checked_positioned_add_delta(query_positioned_end_bytes<IsWrite>(obs), raw_off);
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
				return resolve_positioned_beg_raw(raw_off);
			}
			if (sdir == ::fast_io::seekdir::cur)
			{
				return checked_positioned_add_delta(query_positioned_cur_bytes<IsWrite>(obs), raw_off);
			}
			if (sdir == ::fast_io::seekdir::end)
			{
				return checked_positioned_add_delta(query_positioned_end_bytes<IsWrite>(obs), raw_off);
			}
			raise_region_invalid();
		}
#endif
		switch (sdir)
		{
		case ::fast_io::seekdir::beg:
			return resolve_positioned_beg_raw(raw_off);
		case ::fast_io::seekdir::cur:
			return checked_positioned_add_delta(query_positioned_cur_bytes<IsWrite>(obs), raw_off);
		case ::fast_io::seekdir::end:
			return checked_positioned_add_delta(query_positioned_end_bytes<IsWrite>(obs), raw_off);
		default:
			raise_region_invalid();
		}
	}
}

template <bool IsWrite, typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::intfpos_t
resolve_positioned_byte_offset(Dev &dev, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (coordinate_has_static_seekdir<Pos>() &&
				  coordinate_static_seekdir<Pos>() == ::fast_io::seekdir::beg)
	{
		return resolve_positioned_beg_raw(extract_coordinate_offset(pos));
	}
	else
	{
		::fast_io::seekdir const sdir{extract_coordinate_seekdir(pos)};
		if (sdir == ::fast_io::seekdir::beg)
		{
			return resolve_positioned_beg_raw(extract_coordinate_offset(pos));
		}
		if constexpr (nonmutating_stream_offset_traits<::std::remove_cvref_t<Dev>>::available)
		{
			return resolve_positioned_byte_offset_norm<IsWrite>(dev, pos);
		}
		else if constexpr (IsWrite)
		{
			decltype(auto) obs{positioned_out_normalize(dev)};
			return resolve_positioned_byte_offset_norm<true>(obs, pos);
		}
		else
		{
			decltype(auto) obs{positioned_in_normalize(dev)};
			return resolve_positioned_byte_offset_norm<false>(obs, pos);
		}
	}
}

template <bool IsWrite, typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr positioned_intfpos_pair
pin_positioned_device_pair(Dev &dev, Pos const &pos) FAST_IO_HERBCEPTIONS_THROWS
{
	auto pair{extract_positioned_intfpos_pair(pos)};
	if constexpr (coordinate_has_static_seekdir<Pos>() &&
				  coordinate_static_seekdir<Pos>() == ::fast_io::seekdir::beg)
	{
		return pair;
	}
	else
	{
		if (pair.sdir == ::fast_io::seekdir::beg)
		{
			return pair;
		}
		if constexpr (nonmutating_stream_offset_traits<::std::remove_cvref_t<Dev>>::available)
		{
			pin_positioned_offset_for_multistep<IsWrite>(dev, pair.off, pair.sdir);
		}
		else if constexpr (IsWrite)
		{
			decltype(auto) obs{positioned_out_normalize(dev)};
			pin_positioned_offset_for_multistep<true>(obs, pair.off, pair.sdir);
		}
		else
		{
			decltype(auto) obs{positioned_in_normalize(dev)};
			pin_positioned_offset_for_multistep<false>(obs, pair.off, pair.sdir);
		}
		return pair;
	}
}

} // namespace fast_io::details
