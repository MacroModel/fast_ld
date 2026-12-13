#pragma once

/*
 * Ordered semantic record node (`pack`) for the CPO/semantic level.
 *
 * A pack groups zero or more print objects so the IO planner can flatten them
 * into one logical operation, preserving order and one mutex/status boundary.
 * Construction applies print aliasing and selects lifetime-safe owned or
 * borrowed storage for every child. The pack itself performs no formatting;
 * active children are later interpreted by print or concat.
 */

#include "traits.h"

namespace fast_io
{

namespace details
{

/** @brief Detects pure I/O stream/device objects (even when wrapped in `mnp::parallel*`/`mnp::async`) that are NOT printable/scannable values.
 * @details Preserves completeness safety for incomplete types (`requires { sizeof(clean_t); }`).
 */
template <typename T>
consteval bool is_pure_io_device_not_printable_impl() noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (!requires { sizeof(clean_t); })
	{
		return false;
	}
	else if constexpr (!::std::is_void_v<typename ::fast_io::details::annotation_inner_type<clean_t>::type>)
	{
		return is_pure_io_device_not_printable_impl<typename ::fast_io::details::annotation_inner_type<clean_t>::type>();
	}
	else
	{
		constexpr bool is_stream{
			::fast_io::operations::defines::has_input_or_io_stream_ref_define<clean_t &> ||
			::fast_io::operations::defines::has_output_or_io_stream_ref_define<clean_t &> ||
			::fast_io::region_output_device<clean_t> ||
			::fast_io::region_input_device<clean_t> ||
			::fast_io::positioned_output_device<clean_t> ||
			::fast_io::positioned_input_device<clean_t>};
		if constexpr (!is_stream)
		{
			return false;
		}
		else
		{
			return !::fast_io::alias_printable<T> &&
				   !::fast_io::reserve_printable<char, clean_t> &&
				   !::fast_io::dynamic_reserve_printable<char, clean_t> &&
				   !::fast_io::scatter_printable<char, clean_t> &&
				   !::fast_io::context_printable<char, clean_t>;
		}
	}
}

template <typename T>
inline constexpr bool is_pure_io_device_not_printable_v = is_pure_io_device_not_printable_impl<T>();

template <typename T>
consteval bool is_pure_io_device_not_scannable_impl() noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (::std::same_as<clean_t, ::fast_io::io_null_t> || !requires { sizeof(clean_t); })
	{
		return false;
	}
	else if constexpr (!::std::is_void_v<typename ::fast_io::details::annotation_inner_type<clean_t>::type>)
	{
		return is_pure_io_device_not_scannable_impl<typename ::fast_io::details::annotation_inner_type<clean_t>::type>();
	}
	else
	{
		constexpr bool is_stream{
			::fast_io::operations::defines::has_input_or_io_stream_ref_define<clean_t &> ||
			::fast_io::operations::defines::has_output_or_io_stream_ref_define<clean_t &> ||
			::fast_io::region_output_device<clean_t> ||
			::fast_io::region_input_device<clean_t> ||
			::fast_io::positioned_output_device<clean_t> ||
			::fast_io::positioned_input_device<clean_t>};
		if constexpr (!is_stream)
		{
			return false;
		}
		else
		{
			return !::fast_io::alias_scannable<T> &&
				   !::fast_io::context_scannable<char, clean_t> &&
				   !::fast_io::contiguous_scannable<char, clean_t>;
		}
	}
}

template <typename T>
inline constexpr bool is_pure_io_device_not_scannable_v = is_pure_io_device_not_scannable_impl<T>();

template <typename T>
concept pack_value_transferable =
	::fast_io::details::io_print_forward_transport_by_value<T>;

// A pack reuses the normalized print transport policy, so it must not maintain a second architecture table. The shared
// admission first rejects incomplete objects without instantiating completeness-sensitive traits, then applies the
// target's conservative direct-value envelope and the C++ non-trivial-for-calls rules. This prevents semantic nesting
// from changing an lvalue from reference to value merely because the old two-word shortcut happened to accept its size.

template <typename T>
using pack_alias_result = decltype(::fast_io::io_print_alias(::std::declval<T>()));

/// @brief Selects lifetime-safe storage for one pack argument after print aliasing.
/// @details A custom alias returned from an lvalue may be a noncopyable lvalue proxy, so the pack preserves that exact
///          reference. When this branch is selected, that element is borrowed; any `pack_t` containing such an element
///          must not outlive the referenced source. A pack whose selected elements are all stored by value owns those
///          elements instead. The type system preserves the reference category but cannot prove run-time lifetime. A
///          result derived from an rvalue is always stored by value, even if a questionable customization returns an
///          lvalue reference, because retaining a subobject reference past the full-expression would dangle. Ordinary
///          small lvalues keep the historical value-copy optimization, while larger ordinary lvalues preserve their
///          actual cv-qualified reference instead of inventing constness.
template <typename T>
using pack_alias_type = ::std::conditional_t<
	::std::is_lvalue_reference_v<T &&> && ::fast_io::alias_printable<T> && ::std::is_lvalue_reference_v<::fast_io::details::pack_alias_result<T>>,
	::fast_io::details::pack_alias_result<T>,
	::std::conditional_t<
		::std::is_lvalue_reference_v<T &&> && !::fast_io::alias_printable<T>,
		::std::conditional_t<::fast_io::details::pack_value_transferable<T>, ::std::remove_cvref_t<T>, T>,
		::std::remove_cvref_t<::fast_io::details::pack_alias_result<T>>>>;

/// @brief Tests whether constructing one stored pack element is non-throwing.
template <typename T>
concept pack_alias_storable =
	!::fast_io::details::is_pure_io_device_not_printable_v<T> &&
	requires {
		static_cast<::fast_io::details::pack_alias_type<T>>(
			::fast_io::io_print_alias(::std::declval<T>()));
	} &&
	(::std::is_lvalue_reference_v<::fast_io::details::pack_alias_type<T>> ||
	 ::std::constructible_from<
		 ::std::remove_cvref_t<::fast_io::details::pack_alias_type<T>>,
		 ::std::remove_cvref_t<::fast_io::details::pack_alias_type<T>> &&>);

/// @brief Computes the exception contract of the exact alias-and-storage expression used by `pack`.
/// @details The exact expression first rejects an rvalue alias that exposes only a noncopyable borrowed subobject. The
///          independent move requirement above models the next by-value decay boundary: guaranteed copy elision can
///          construct an immovable member here, but such a pack cannot participate in the normalized print/concat
///          pipeline and would only multiply unusable semantic instantiations.
template <typename T>
inline constexpr bool pack_alias_nothrow_constructible = []() constexpr {
	if constexpr (::fast_io::details::pack_alias_storable<T>)
	{
		return noexcept(static_cast<::fast_io::details::pack_alias_type<T>>(
			::fast_io::io_print_alias(::std::declval<T>())));
	}
	else
	{
		return false;
	}
}();

/// @brief Performs the single alias evaluation and materialization selected by `pack_alias_type`.
template <typename T>
	requires ::fast_io::details::pack_alias_storable<T>
inline constexpr ::fast_io::details::pack_alias_type<T> pack_store(T &&t) noexcept(::fast_io::details::pack_alias_nothrow_constructible<T>)
{
	return static_cast<::fast_io::details::pack_alias_type<T>>(
		::fast_io::io_print_alias(::std::forward<T>(t)));
}

} // namespace details

namespace manipulators
{

/// @brief Identifies a semantic node whose stored children are emitted sequentially.
/// @details This hidden tag lets print/concat planning distinguish pack expansion from an ordinary tuple payload.
struct pack_manip_tag_t
{};

/// @brief Stores a heterogeneous sequence of normalized printable children.
/// @details Children are emitted in source order without separators. Storage types may be values or stable references
///          as selected by `pack`; direct construction must preserve those reference lifetimes.
template <typename... Args>
struct pack_t
{
	using manip_tag = ::fast_io::manip_tag_t;
	using semantic_tag = pack_manip_tag_t;
	using storage_type = ::fast_io::containers::tuple<Args...>;
	inline static constexpr ::std::size_t size = sizeof...(Args);

	storage_type storage;
};

/// @brief Combines zero or more printable arguments into one separator-free semantic sequence.
/// @details Each argument is aliased exactly once and rvalue-derived aliases are materialized when necessary to avoid
///          dangling references. An empty pack emits nothing; no delimiter, whitespace, or terminator is inserted.
template <typename... Args>
	requires(::fast_io::details::pack_alias_storable<Args> && ...)
inline constexpr auto pack(Args &&...args) noexcept((::fast_io::details::pack_alias_nothrow_constructible<Args> && ...))
{
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-braces"
#endif
	return pack_t<::fast_io::details::pack_alias_type<Args>...>{
		::fast_io::containers::tuple<::fast_io::details::pack_alias_type<Args>...>{
			::fast_io::details::pack_store(::std::forward<Args>(args))...}};
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
}

} // namespace manipulators

namespace details
{

template <typename T>
using scan_pack_alias_result = decltype(::fast_io::io_scan_alias(::std::declval<T>()));

/// @brief Selects lifetime-safe storage for one scan target inside `scan_pack` / `scan_cond`.
/// @details Unlike print `pack`, an ordinary lvalue target MUST retain its exact mutable reference
///          identity (`T`) so scanning writes back to the caller's object and preserves multi-field
///          fast paths (`scan_integer_window`, `find_continuous_precise_scan_n`). `io_null_t` is
///          stored as a compact value, borrowed scan-alias references remain references, and rvalue
///          scan proxies (`mnp::hex_get(x)`, `mnp::line_get(s)`, nested `scan_pack`/`scan_cond`)
///          are owned by value so no temporary proxy dangles.
template <typename T>
using scan_pack_alias_type = ::std::conditional_t<
	::std::same_as<::std::remove_cvref_t<T>, ::fast_io::io_null_t>,
	::fast_io::io_null_t,
	::std::conditional_t<
		::std::is_lvalue_reference_v<T &&>,
		T,
		::std::remove_cvref_t<::fast_io::details::scan_pack_alias_result<T>>>>;

template <typename T>
concept scan_pack_alias_storable =
	!::fast_io::details::is_pure_io_device_not_scannable_v<T> &&
	((::std::same_as<::std::remove_cvref_t<T>, ::fast_io::io_null_t>) ||
	 (::std::is_lvalue_reference_v<T &&> && !::std::is_function_v<::std::remove_reference_t<T>>) ||
	 (requires {
		 static_cast<::fast_io::details::scan_pack_alias_type<T>>(
			 ::fast_io::io_scan_alias(::std::declval<T>()));
	 } &&
	  ::std::constructible_from<
		  ::std::remove_cvref_t<::fast_io::details::scan_pack_alias_type<T>>,
		  ::std::remove_cvref_t<::fast_io::details::scan_pack_alias_type<T>> &&>));

template <typename T>
inline constexpr bool scan_pack_alias_nothrow_constructible = []() constexpr {
	if constexpr (!::fast_io::details::scan_pack_alias_storable<T>)
	{
		return false;
	}
	else if constexpr (::std::same_as<::std::remove_cvref_t<T>, ::fast_io::io_null_t> ||
					   ::std::is_lvalue_reference_v<T &&>)
	{
		return true;
	}
	else
	{
		return noexcept(static_cast<::fast_io::details::scan_pack_alias_type<T>>(
			::fast_io::io_scan_alias(::std::declval<T>())));
	}
}();

template <typename T>
	requires ::fast_io::details::scan_pack_alias_storable<T>
inline constexpr ::fast_io::details::scan_pack_alias_type<T>
scan_pack_store(T &&t) noexcept(::fast_io::details::scan_pack_alias_nothrow_constructible<T>)
{
	if constexpr (::std::same_as<::std::remove_cvref_t<T>, ::fast_io::io_null_t>)
	{
		return ::fast_io::io_null_t{};
	}
	else if constexpr (::std::is_lvalue_reference_v<T &&>)
	{
		return t;
	}
	else
	{
		return static_cast<::fast_io::details::scan_pack_alias_type<T>>(
			::fast_io::io_scan_alias(::std::forward<T>(t)));
	}
}

} // namespace details

namespace manipulators
{

struct scan_pack_manip_tag_t
{};

/// @brief Heterogeneous semantic scan target pack preserving target references and scan proxies.
template <typename... Args>
struct scan_pack_t
{
	using manip_tag = ::fast_io::manip_tag_t;
	using semantic_tag = scan_pack_manip_tag_t;
	using storage_type = ::fast_io::containers::tuple<Args...>;
	inline static constexpr ::std::size_t size = sizeof...(Args);

	storage_type storage;
};

/// @brief Groups zero or more scan targets into one semantic target sequence for `scan`, `parse_by_scan`, and `inplace_to`.
template <typename... Args>
	requires(::fast_io::details::scan_pack_alias_storable<Args> && ...)
inline constexpr auto scan_pack(Args &&...args) noexcept(
	(::fast_io::details::scan_pack_alias_nothrow_constructible<Args> && ...))
{
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-braces"
#endif
	return scan_pack_t<::fast_io::details::scan_pack_alias_type<Args>...>{
		::fast_io::containers::tuple<::fast_io::details::scan_pack_alias_type<Args>...>{
			::fast_io::details::scan_pack_store(::std::forward<Args>(args))...}};
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
}

} // namespace manipulators

/// @brief Propagates read-prefetch provenance through a semantic pack only when every emitted child is safe.
/// @details A pack expands all stored elements at run time, so one unproved non-empty child would invalidate a marker
///          on the composite even when every sibling were safe. `io_null_t` children contribute no range and therefore
///          satisfy the proof vacuously. The empty-pack fold is likewise true because it cannot supply a hint target.
template <typename... Args>
	requires(::fast_io::prfch_cacheable_read_or_no_external_range<Args> && ...)
inline constexpr ::std::true_type prfch_cacheable_read_provenance_define(
	io_type_t<manipulators::pack_t<Args...>>) noexcept
{
	return {};
}

namespace details
{
template <typename... Args>
struct parallel_intent_container_probe<::fast_io::manipulators::pack_t<Args...>>
{
	static inline constexpr bool value = (contains_parallel_intent<Args>() || ...);
};

template <typename... Args>
struct parallel_intent_container_probe<::fast_io::manipulators::scan_pack_t<Args...>>
{
	static inline constexpr bool value = (contains_parallel_intent<Args>() || ...);
};

template <typename... Args>
struct async_intent_container_probe<::fast_io::manipulators::pack_t<Args...>>
{
	static inline constexpr bool value = (::fast_io::async::details::contains_async_intent<Args>() || ...);
};

template <typename... Args>
struct async_intent_container_probe<::fast_io::manipulators::scan_pack_t<Args...>>
{
	static inline constexpr bool value = (::fast_io::async::details::contains_async_intent<Args>() || ...);
};
} // namespace details

} // namespace fast_io
