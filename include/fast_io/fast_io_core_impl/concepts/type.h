#pragma once

#ifndef FAST_IO_DELETED_REASON
#if (__cplusplus > 202302L) && defined(__cpp_deleted_function) && __cpp_deleted_function >= 202403L
#define FAST_IO_DELETED_REASON(msg) = delete (msg)
#else
#define FAST_IO_DELETED_REASON(msg) = delete
#endif
#endif

/*
 * Common data carriers and tag types for the CPO/protocol level.
 *
 * Scatter descriptors, progress results, reserve/scatter cursors, alias tags,
 * `io_type`/`io_reserve_type` dispatch tags, seek positions, conversion
 * results, and related structural values are declared here. They give unrelated
 * device and object CPOs a stable common language. These carriers contain no
 * orchestration policy and invoking them performs no IO.
 */

namespace fast_io
{

template <typename T>
struct basic_io_scatter_t
{
	using value_type = T;
	T const *base;
	::std::size_t len;
};

/// @brief A character scatter carrying an explicit ordinary-cacheable-read assertion.
/// @details This wrapper deliberately has the same pointer/length field layout as `basic_io_scatter_t`, so entry decay
///          can preserve the provenance proof without enlarging the ABI transport object or retaining the identity of
///          an otherwise copy-stable producer. Layout equality only proves equal calling cost; consumers project a
///          value to the raw descriptor before use and must not type-pun between these distinct C++ types. Constructing
///          the wrapper is a caller assertion: `base[0, len)` must denote ordinary cacheable memory and remain readable
///          for the complete operation which may issue a prefetch. The wrapper does not independently prove lifetime,
///          bounds, non-nullness, or print borrowing.
///
///          A raw scatter intentionally has no implicit conversion to this type. Pointer shape alone cannot distinguish
///          normal allocations from MMIO, transient mappings, or implementation-defined non-cacheable storage. The
///          explicit constructor keeps every proof introduction visible at the audited source boundary.
template <typename T>
struct basic_prfch_cacheable_io_scatter_t
{
	using value_type = T;
	T const *base;
	::std::size_t len;

	inline constexpr basic_prfch_cacheable_io_scatter_t() noexcept = default;

	inline explicit constexpr basic_prfch_cacheable_io_scatter_t(
		T const *scatter_base, ::std::size_t scatter_len) noexcept
		: base(scatter_base), len(scatter_len)
	{}

	inline explicit constexpr basic_prfch_cacheable_io_scatter_t(basic_io_scatter_t<T> scatter) noexcept
		: base(scatter.base), len(scatter.len)
	{}

	inline constexpr basic_io_scatter_t<T> scatter() const noexcept
	{
		return {base, len};
	}
};

static_assert(sizeof(basic_prfch_cacheable_io_scatter_t<void>) == sizeof(basic_io_scatter_t<void>));
static_assert(alignof(basic_prfch_cacheable_io_scatter_t<void>) == alignof(basic_io_scatter_t<void>));
static_assert(offsetof(basic_prfch_cacheable_io_scatter_t<void>, base) ==
			  offsetof(basic_io_scatter_t<void>, base));
static_assert(offsetof(basic_prfch_cacheable_io_scatter_t<void>, len) ==
			  offsetof(basic_io_scatter_t<void>, len));

// should be binary compatible with POSIX's iovec

using io_scatter_t = basic_io_scatter_t<void>;
using io_scatters_t = basic_io_scatter_t<io_scatter_t>;

struct io_scatter_status_t
{
	::std::size_t position;
	::std::size_t position_in_scatter;
};

template <typename T>
struct io_type_t
{
	using type = T;
};
template <typename T>
inline constexpr io_type_t<T> io_type{};

template <::std::integral char_type>
struct cross_code_cvt_t
{
	using value_type = char_type;
	basic_io_scatter_t<value_type> scatter;
};

template <::std::integral char_type, typename T>
struct io_reserve_type_t
{
	inline explicit constexpr io_reserve_type_t() noexcept = default;
};
template <::std::integral char_type, typename T>
inline constexpr io_reserve_type_t<char_type, T> io_reserve_type{};

struct reserve_scatters_size_result
{
	::std::size_t scatters_size;
	::std::size_t reserve_size;
};

template <::std::integral char_type>
struct basic_reserve_scatters_define_result
{
	basic_io_scatter_t<char_type> *scatters_pos_ptr;
	char_type *reserve_pos_ptr;
};

struct io_alias_fallback_t
{
	inline explicit constexpr io_alias_fallback_t() noexcept = default;
};

inline constexpr io_alias_fallback_t io_alias_fallback{};

struct io_alias_t
{
	inline explicit constexpr io_alias_t() noexcept = default;
	inline constexpr operator io_alias_fallback_t() const noexcept
	{
		return io_alias_fallback_t{};
	}
};

inline constexpr io_alias_t io_alias{};

namespace details
{
struct io_alias_exact_probe_t
{
	inline constexpr operator ::fast_io::io_alias_t() const noexcept
	{
		return ::fast_io::io_alias_t{};
	}
};
} // namespace details

template <::std::integral char_type>
struct io_alias_type_t
{
	inline explicit constexpr io_alias_type_t() noexcept = default;
};

template <::std::integral char_type>
inline constexpr io_alias_type_t<char_type> io_alias_type{};

template <::std::integral char_type>
struct try_get_result
{
	char_type ch;
	bool eof;
};

template <typename in_char_type, typename out_char_type>
struct deco_result
{
	in_char_type const *input_result_ptr{};
	out_char_type *output_result_ptr{};
};

enum class seekdir : ::std::uint_least8_t
{
	beg = 0, // SEEK_SET
	cur = 1, // SEEK_CUR (underlying device persistent cursor)
	end = 2, // SEEK_END
	dev_cur = cur
};

using uintfpos_t = ::std::uintmax_t;
using intfpos_t = ::std::intmax_t;

template <seekdir Dir>
struct seekdir_constant
{
	using value_type = seekdir;
	static inline constexpr seekdir value{Dir};

	[[nodiscard]] inline constexpr operator seekdir() const noexcept
	{
		return Dir;
	}
};

using seek_beg_t = seekdir_constant<seekdir::beg>;
using seek_cur_t = seekdir_constant<seekdir::cur>;
using seek_dev_cur_t = seekdir_constant<seekdir::cur>;
using seek_end_t = seekdir_constant<seekdir::end>;

struct seek_task_cur_t
{
	explicit inline constexpr seek_task_cur_t() noexcept = default;
	friend inline constexpr bool operator==(seek_task_cur_t, seek_task_cur_t) noexcept = default;
};

inline constexpr seek_beg_t seek_beg{};
inline constexpr seek_cur_t seek_cur{};
inline constexpr seek_dev_cur_t seek_dev_cur{};
inline constexpr seek_end_t seek_end{};
inline constexpr seek_task_cur_t seek_task_cur{};

namespace details
{

template <typename T>
concept has_static_value_member = requires {
	::std::remove_cvref_t<T>::value;
	requires !::std::is_member_pointer_v<decltype(&::std::remove_cvref_t<T>::value)>;
};

template <typename T>
concept has_static_stored_value_member = requires {
	::std::remove_cvref_t<T>::stored_value;
	requires !::std::is_member_pointer_v<decltype(&::std::remove_cvref_t<T>::stored_value)>;
};

template <typename T>
	requires(has_static_value_member<T> || has_static_stored_value_member<T>)
inline consteval auto extract_static_carrier_value() noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (has_static_value_member<clean_t>)
	{
		return clean_t::value;
	}
	else
	{
		return clean_t::stored_value;
	}
}

template <typename T>
	requires(has_static_value_member<T> || has_static_stored_value_member<T>)
inline constexpr auto static_carrier_value_v{extract_static_carrier_value<T>()};

} // namespace details

template <typename T>
concept seekdir_constant_carrier =
	(details::has_static_value_member<T> || details::has_static_stored_value_member<T>) &&
	requires {
		requires ::std::same_as<::std::remove_cvref_t<decltype(details::static_carrier_value_v<T>)>, ::fast_io::seekdir>;
		typename ::std::integral_constant<::fast_io::seekdir, details::static_carrier_value_v<T>>;
	};

/** @brief Anchor concept for Positioned (`P`) operations (`beg`, `cur`, `end`). */
template <typename T>
concept positioned_seekdir_anchor =
	::std::same_as<::std::remove_cvref_t<T>, ::fast_io::seekdir> ||
	(seekdir_constant_carrier<T> &&
	 (details::static_carrier_value_v<T> == ::fast_io::seekdir::beg ||
	  details::static_carrier_value_v<T> == ::fast_io::seekdir::cur ||
	  details::static_carrier_value_v<T> == ::fast_io::seekdir::end));

namespace details
{
template <typename T>
inline constexpr bool is_region_compatible_seekdir_anchor_v = []() constexpr noexcept -> bool {
	if constexpr (::fast_io::seekdir_constant_carrier<T>)
	{
		return static_carrier_value_v<T> == ::fast_io::seekdir::beg ||
			   static_carrier_value_v<T> == ::fast_io::seekdir::end;
	}
	else
	{
		return ::std::same_as<::std::remove_cvref_t<T>, ::fast_io::seekdir>;
	}
}();

template <typename T>
inline constexpr bool is_non_bool_integral_offset_v =
	::std::integral<::std::remove_cvref_t<T>> && !::std::same_as<::std::remove_cvref_t<T>, bool>;
} // namespace details

/** @brief Anchor concept for Bounded Region (`R`) operations (`beg` and `end` only; `cur` rejected at compile time for static anchors). */
template <typename T>
concept region_seekdir_anchor =
	positioned_seekdir_anchor<T> &&
	details::is_region_compatible_seekdir_anchor_v<T>;

template <typename T>
concept integral_offset_constant_carrier =
	(details::has_static_value_member<T> || details::has_static_stored_value_member<T>) &&
	requires {
		requires ::std::integral<::std::remove_cvref_t<decltype(details::static_carrier_value_v<T>)>>;
		requires !::std::same_as<::std::remove_cvref_t<decltype(details::static_carrier_value_v<T>)>, bool>;
		typename ::std::integral_constant<
			::std::remove_cvref_t<decltype(details::static_carrier_value_v<T>)>,
			details::static_carrier_value_v<T>>;
	};

template <typename T>
concept io_offset_value =
	details::is_non_bool_integral_offset_v<T> ||
	integral_offset_constant_carrier<T>;

template <io_offset_value OffsetType = ::fast_io::intfpos_t, positioned_seekdir_anchor AnchorType = ::fast_io::seekdir>
struct basic_io_fpos
{
	using offset_type = OffsetType;
	using anchor_type = AnchorType;

	OffsetType off{};
#if __has_cpp_attribute(msvc::no_unique_address)
	[[msvc::no_unique_address]]
#elif __has_cpp_attribute(no_unique_address)
	[[no_unique_address]]
#endif
	AnchorType sdir{};

	friend inline constexpr bool operator==(basic_io_fpos const &, basic_io_fpos const &) noexcept = default;
};

template <typename OffsetType, typename AnchorType>
basic_io_fpos(OffsetType, AnchorType) -> basic_io_fpos<OffsetType, AnchorType>;

/** @brief Strongly-typed relative coordinate anchored to the current I/O task's active end-of-previous-segment offset (`mnp::task_cur(off)`). */
template <io_offset_value OffsetType = ::fast_io::intfpos_t>
struct basic_task_cur_fpos
{
	using offset_type = OffsetType;
	using anchor_type = seek_task_cur_t;

	OffsetType off{};

	friend inline constexpr bool operator==(basic_task_cur_fpos const &, basic_task_cur_fpos const &) noexcept = default;
};

template <typename OffsetType>
basic_task_cur_fpos(OffsetType) -> basic_task_cur_fpos<OffsetType>;

using io_fpos = basic_io_fpos<::fast_io::intfpos_t, ::fast_io::seekdir>;
using positioned_io_fpos = basic_io_fpos<::fast_io::intfpos_t, seek_beg_t>;
using region_io_fpos = basic_io_fpos<::std::size_t, seek_beg_t>;
using task_cur_io_fpos = basic_task_cur_fpos<::fast_io::intfpos_t>;

namespace details
{

template <typename T>
struct is_basic_io_fpos_impl : ::std::false_type
{};

template <typename OffsetType, typename AnchorType>
struct is_basic_io_fpos_impl<basic_io_fpos<OffsetType, AnchorType>> : ::std::true_type
{};

template <typename T>
inline constexpr bool is_basic_io_fpos_v = is_basic_io_fpos_impl<::std::remove_cvref_t<T>>::value;

template <typename T>
struct is_basic_task_cur_fpos_impl : ::std::false_type
{};

template <typename OffsetType>
struct is_basic_task_cur_fpos_impl<basic_task_cur_fpos<OffsetType>> : ::std::true_type
{};

template <typename T>
inline constexpr bool is_basic_task_cur_fpos_v = is_basic_task_cur_fpos_impl<::std::remove_cvref_t<T>>::value;

template <typename T>
concept basic_io_fpos_constant_carrier =
	(has_static_value_member<T> || has_static_stored_value_member<T>) &&
	requires {
		requires is_basic_io_fpos_v<decltype(static_carrier_value_v<T>)>;
		typename ::std::bool_constant<(static_carrier_value_v<T>.sdir, true)>;
	};

template <typename T>
concept basic_task_cur_fpos_constant_carrier =
	(has_static_value_member<T> || has_static_stored_value_member<T>) &&
	requires {
		requires is_basic_task_cur_fpos_v<decltype(static_carrier_value_v<T>)>;
		typename ::std::bool_constant<(static_carrier_value_v<T>.off, true)>;
	};

template <typename T>
inline constexpr bool is_task_cur_coordinate_v =
	is_basic_task_cur_fpos_v<T> || basic_task_cur_fpos_constant_carrier<T>;

template <typename OffT>
inline consteval bool static_offset_is_negative() noexcept
{
	using clean_t = ::std::remove_cvref_t<OffT>;
	if constexpr (integral_offset_constant_carrier<clean_t>)
	{
		using val_t = ::std::remove_cvref_t<decltype(static_carrier_value_v<clean_t>)>;
		if constexpr (::std::signed_integral<val_t>)
		{
			return static_carrier_value_v<clean_t> < 0;
		}
	}
	return false;
}

template <typename OffT>
inline consteval bool static_offset_is_positive() noexcept
{
	using clean_t = ::std::remove_cvref_t<OffT>;
	if constexpr (integral_offset_constant_carrier<clean_t>)
	{
		return static_carrier_value_v<clean_t> > 0;
	}
	return false;
}

template <typename FposT>
inline consteval bool check_positioned_fpos_type() noexcept
{
	using clean_t = ::std::remove_cvref_t<FposT>;
	using off_t = typename clean_t::offset_type;
	using anc_t = typename clean_t::anchor_type;
	if constexpr (!positioned_seekdir_anchor<anc_t> || !io_offset_value<off_t>)
	{
		return false;
	}
	else if constexpr (seekdir_constant_carrier<anc_t>)
	{
		if constexpr (static_carrier_value_v<anc_t> == ::fast_io::seekdir::beg)
		{
			return !static_offset_is_negative<off_t>();
		}
		else
		{
			return true;
		}
	}
	else
	{
		return true;
	}
}

template <typename FposT>
inline consteval bool check_region_fpos_type() noexcept
{
	using clean_t = ::std::remove_cvref_t<FposT>;
	using off_t = typename clean_t::offset_type;
	using anc_t = typename clean_t::anchor_type;
	if constexpr (!region_seekdir_anchor<anc_t> || !io_offset_value<off_t>)
	{
		return false;
	}
	else if constexpr (seekdir_constant_carrier<anc_t>)
	{
		if constexpr (static_carrier_value_v<anc_t> == ::fast_io::seekdir::beg)
		{
			return !static_offset_is_negative<off_t>();
		}
		else
		{
			return !static_offset_is_positive<off_t>();
		}
	}
	else
	{
		return true;
	}
}

template <typename T>
inline consteval bool check_positioned_fpos_carrier() noexcept
{
	constexpr auto fv{static_carrier_value_v<T>};
	if constexpr (!check_positioned_fpos_type<decltype(fv)>())
	{
		return false;
	}
	else if constexpr (seekdir_constant_carrier<typename decltype(fv)::anchor_type>)
	{
		return true;
	}
	else
	{
		return (fv.sdir != ::fast_io::seekdir::beg) || !(fv.off < 0);
	}
}

template <typename T>
inline consteval bool check_region_fpos_carrier() noexcept
{
	constexpr auto fv{static_carrier_value_v<T>};
	if constexpr (!check_region_fpos_type<decltype(fv)>())
	{
		return false;
	}
	else if constexpr (seekdir_constant_carrier<typename decltype(fv)::anchor_type>)
	{
		return true;
	}
	else
	{
		return fv.sdir == ::fast_io::seekdir::beg
				   ? !(fv.off < 0)
				   : (fv.sdir == ::fast_io::seekdir::end && !(fv.off > 0));
	}
}

template <typename T>
inline consteval bool check_device_anchored_coordinate() noexcept
{
	if constexpr (is_basic_io_fpos_v<T>)
	{
		return check_positioned_fpos_type<T>();
	}
	else if constexpr (basic_io_fpos_constant_carrier<T>)
	{
		return check_positioned_fpos_carrier<T>();
	}
	else
	{
		return false;
	}
}

template <typename T>
inline consteval bool check_region_coordinate_refinement() noexcept
{
	if constexpr (is_basic_io_fpos_v<T>)
	{
		return check_region_fpos_type<T>();
	}
	else if constexpr (basic_io_fpos_constant_carrier<T>)
	{
		return check_region_fpos_carrier<T>();
	}
	else
	{
		return false;
	}
}

template <::fast_io::seekdir TargetAnchor, typename T>
inline consteval bool check_static_seekdir_anchor_coordinate() noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (is_basic_io_fpos_v<clean_t>)
	{
		using anc_t = typename clean_t::anchor_type;
		if constexpr (seekdir_constant_carrier<anc_t>)
		{
			return static_carrier_value_v<anc_t> == TargetAnchor;
		}
		else
		{
			return false;
		}
	}
	else if constexpr (basic_io_fpos_constant_carrier<clean_t>)
	{
		return static_carrier_value_v<clean_t>.sdir == TargetAnchor;
	}
	else
	{
		return false;
	}
}

template <typename T>
inline consteval bool check_static_offset_coordinate() noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (is_basic_io_fpos_v<clean_t>)
	{
		return integral_offset_constant_carrier<typename clean_t::offset_type>;
	}
	else if constexpr (is_basic_task_cur_fpos_v<clean_t>)
	{
		return integral_offset_constant_carrier<typename clean_t::offset_type>;
	}
	else
	{
		return basic_io_fpos_constant_carrier<clean_t> || basic_task_cur_fpos_constant_carrier<clean_t>;
	}
}

// Positive atomic coordinate predicates (C++20 `[temp.constr.atomic]` p2 single-source atoms).
// Wrapping each `consteval` predicate in one dedicated atomic concept guarantees syntactic
// atomic-constraint identity across every concept in the coordinate lattice without negative atoms.

template <typename T>
concept device_anchored_coordinate_atom = check_device_anchored_coordinate<T>();

template <typename T>
concept task_anchored_coordinate_atom = is_task_cur_coordinate_v<T>;

template <typename T>
concept region_extent_coordinate_atom = check_region_coordinate_refinement<T>();

template <typename T>
concept beg_anchored_coordinate_atom = check_static_seekdir_anchor_coordinate<::fast_io::seekdir::beg, T>();

template <typename T>
concept dev_cur_anchored_coordinate_atom = check_static_seekdir_anchor_coordinate<::fast_io::seekdir::cur, T>();

template <typename T>
concept end_anchored_coordinate_atom = check_static_seekdir_anchor_coordinate<::fast_io::seekdir::end, T>();

template <typename T>
concept static_offset_coordinate_atom = check_static_offset_coordinate<T>();

} // namespace details

/*
 * ============================================================================
 * STRUCTURED FORMAL PROOF: COORDINATE SUBSUMPTION PARTIAL ORDER (L_coord, <=)
 * ============================================================================
 *
 * 1. Atomic Basis (7 Positive Atomic Constraints, Zero Negative Atoms):
 *    Let A = { A_dev, A_task, A_reg, A_beg, A_cur, A_end, A_stat } denote the
 *    seven single-source C++20 atomic constraints defined in `details::*_atom`.
 *
 * 2. Disjointness & Soundness Axioms:
 *    - Axiom C1 (Device vs Task Partition):
 *        forall T, !(A_dev(T) && A_task(T)).
 *      Proof: `basic_io_fpos` and `basic_task_cur_fpos` are disjoint class templates,
 *      and constant carriers wrap one `static_carrier_value_v<T>` type exclusively.
 *    - Axiom C2 (Anchor Partition on Statically-Anchored Device Coordinates):
 *        forall T, A_beg(T), A_cur(T), A_end(T) are pairwise mutually exclusive
 *        (`seekdir::beg != seekdir::cur != seekdir::end`).
 *    - Axiom C3 (`beg` Boundedness Inclusion):
 *        forall T, (A_dev(T) && A_beg(T)) ==> A_reg(T).
 *      Proof: `check_positioned_fpos_type` already enforces `!static_offset_is_negative`
 *      when the anchor is `seekdir::beg`, which coincides identically with
 *      `check_region_fpos_type` on `seekdir::beg`.
 *
 * 3. Disjunctive Normal Form (DNF) & Strict Subsumption Hasse Diagram (`C1 < C2`
 *    iff C1 strictly subsumes C2 under ISO C++20 `[temp.constr.order]`):
 *
 *      io_coordinate            = { {A_dev}, {A_task} }
 *      positioned_coordinate    = { {A_dev} }                        < io_coordinate
 *      task_cur_coordinate      = { {A_task} }                       < region_mid_coordinate < io_coordinate
 *      region_mid_coordinate    = { {A_dev, A_reg}, {A_task} }       < io_coordinate
 *      region_coordinate        = { {A_dev, A_reg} }                 < positioned_coordinate, region_mid_coordinate
 *      beg_coordinate           = { {A_dev, A_reg, A_beg} }          < region_coordinate
 *      dev_cur_coordinate       = { {A_dev, A_cur} }                 < positioned_coordinate
 *      end_coordinate           = { {A_dev, A_end} }                 < positioned_coordinate
 *      region_end_coordinate    = { {A_dev, A_reg, A_end} }          < region_coordinate, end_coordinate
 *      static_offset_coordinate = { {A_dev, A_stat}, {A_task, A_stat} } < io_coordinate
 *
 *    Hasse Diagram (every upward edge is a proven C++20 subsumption relation):
 *
 *                               io_coordinate
 *                             /   /       \   \
 *         static_offset_coord    /         \   \
 *              positioned_coordinate      region_mid_coordinate
 *               /       |        \           /          \
 *              /        |         \         /            \
 *      dev_cur_coord  end_coord   region_coordinate   task_cur_coordinate
 *                       \         /        \
 *                        \       /          \
 *                    region_end_coord    beg_coordinate
 *
 * 4. Complexity & Ambiguity Freedom:
 *    - Maximum DNF size across all 10 concepts is 2 clauses x 3 atoms = O(1),
 *      eliminating exponential C++20 constraint-normalization blowup.
 *    - Meet-completeness at intersections (`region_coordinate = positioned /\ region_mid`,
 *      `region_end_coordinate = region /\ end`) guarantees a unique most-specialized
 *      overload whenever constrained overload sets overlap.
 */

/** @brief Root strongly-typed position coordinate concept across `S`, `P`, and `R` (`mnp::beg`, `mnp::dev_cur`, `mnp::end`, `mnp::task_cur`, `fpos(off, sdir)`). */
template <typename T>
concept io_coordinate =
	details::device_anchored_coordinate_atom<T> || details::task_anchored_coordinate_atom<T>;

/** @brief Unified device-anchored coordinate concept for Positioned (`P`) operations (`{beg, dev_cur, end}`; strictly subsumes `io_coordinate` and excludes `task_cur_coordinate`). */
template <typename T>
concept positioned_coordinate =
	details::device_anchored_coordinate_atom<T>;

/** @brief Coordinate anchored to the current I/O task's active end-of-previous-segment offset (`mnp::task_cur(off)`; strictly subsumes `region_mid_coordinate` and `io_coordinate`). */
template <typename T>
concept task_cur_coordinate =
	details::task_anchored_coordinate_atom<T>;

/** @brief Unified device/extent-anchored coordinate concept for Bounded Region (`R`) operations (`{beg >= 0, end <= 0}`; strictly subsumes both `positioned_coordinate` and `region_mid_coordinate`). */
template <typename T>
concept region_coordinate =
	positioned_coordinate<T> && details::region_extent_coordinate_atom<T>;

/** @brief Valid mid-call coordinate in Bounded Region (`R`) segmented `io::rprint/rprintln/rscan` (`region_coordinate` `{beg, end}` OR `task_cur_coordinate` `{task_cur}`; strictly subsumes `io_coordinate` and rejects `dev_cur`). */
template <typename T>
concept region_mid_coordinate =
	region_coordinate<T> || task_cur_coordinate<T>;

/** @brief Statically `beg`-anchored non-negative coordinate (`mnp::beg(off)` / `fpos(off, seek_beg)`; strictly subsumes `region_coordinate`, `positioned_coordinate`, `region_mid_coordinate`, and `io_coordinate`). */
template <typename T>
concept beg_coordinate =
	region_coordinate<T> && details::beg_anchored_coordinate_atom<T>;

/** @brief Statically `dev_cur`-anchored coordinate (`mnp::dev_cur(off)` / `fpos(off, seek_dev_cur)`; strictly subsumes `positioned_coordinate` and `io_coordinate`). */
template <typename T>
concept dev_cur_coordinate =
	positioned_coordinate<T> && details::dev_cur_anchored_coordinate_atom<T>;

/** @brief Statically `end`-anchored coordinate (`mnp::end(off)` / `fpos(off, seek_end)`; strictly subsumes `positioned_coordinate` and `io_coordinate`). */
template <typename T>
concept end_coordinate =
	positioned_coordinate<T> && details::end_anchored_coordinate_atom<T>;

/** @brief Statically `end`-anchored non-positive coordinate valid inside Bounded Regions (`mnp::end(off)` with `off <= 0`; strictly subsumes both `region_coordinate` and `end_coordinate`). */
template <typename T>
concept region_end_coordinate =
	region_coordinate<T> && end_coordinate<T>;

/** @brief Coordinate carrying a compile-time constant offset (`mnp::beg(static_arg<N>)`, `mnp::static_arg<mnp::beg(N)>`, etc.; strictly subsumes `io_coordinate`). */
template <typename T>
concept static_offset_coordinate =
	io_coordinate<T> && details::static_offset_coordinate_atom<T>;

/** @brief Diagnostic trap predicate matching any seekdir anchor token (`seekdir`, `seek_beg`, `seek_dev_cur`, `seek_end`, `seek_task_cur`) so removed two-argument `(off, sdir)` calls emit exact compile-time diagnostics. */
template <typename T>
concept loose_seekdir_anchor_arg =
	positioned_seekdir_anchor<::std::remove_cvref_t<T>> ||
	::std::same_as<::std::remove_cvref_t<T>, seek_task_cur_t>;

template <io_offset_value Off, positioned_seekdir_anchor Anchor>
[[nodiscard]] inline constexpr basic_io_fpos<::std::remove_cvref_t<Off>, ::std::remove_cvref_t<Anchor>>
fpos(Off off, Anchor sdir) noexcept
{
	return {off, sdir};
}

template <io_offset_value Off>
[[nodiscard]] inline constexpr basic_task_cur_fpos<::std::remove_cvref_t<Off>>
fpos(Off off, seek_task_cur_t) noexcept
{
	return {off};
}

template <io_offset_value Off>
constexpr void fpos(Off) FAST_IO_DELETED_REASON(
	"fpos(off, anchor) requires an explicit anchor (seek_beg, seek_dev_cur, seek_end, seek_task_cur, or seekdir).");

namespace manipulators
{

using ::fast_io::seek_beg;
using ::fast_io::seek_dev_cur;
using ::fast_io::seek_end;
using ::fast_io::seek_task_cur;

template <::fast_io::io_offset_value Off, ::fast_io::positioned_seekdir_anchor Anchor>
[[nodiscard]] inline constexpr ::fast_io::basic_io_fpos<::std::remove_cvref_t<Off>, ::std::remove_cvref_t<Anchor>>
fpos(Off off, Anchor sdir) noexcept
{
	return {off, sdir};
}

template <::fast_io::io_offset_value Off>
[[nodiscard]] inline constexpr ::fast_io::basic_task_cur_fpos<::std::remove_cvref_t<Off>>
fpos(Off off, ::fast_io::seek_task_cur_t) noexcept
{
	return {off};
}

template <::fast_io::io_offset_value Off>
constexpr void fpos(Off) FAST_IO_DELETED_REASON(
	"mnp::fpos(off, anchor) requires an explicit anchor (seek_beg, seek_dev_cur, seek_end, seek_task_cur, or seekdir).");

template <::fast_io::io_offset_value Off>
	requires(!::fast_io::details::static_offset_is_negative<Off>())
[[nodiscard]] inline constexpr ::fast_io::basic_io_fpos<::std::remove_cvref_t<Off>, ::fast_io::seekdir_constant<::fast_io::seekdir::beg>>
beg(Off off) noexcept
{
	return {off, {}};
}

/** @brief Offset relative to the underlying device's persistent cursor (`S`: persistent stream cursor; `P`: unmutated underlying device cursor; `R`: forbidden at compile time). */
template <::fast_io::io_offset_value Off>
[[nodiscard]] inline constexpr ::fast_io::basic_io_fpos<::std::remove_cvref_t<Off>, ::fast_io::seekdir_constant<::fast_io::seekdir::cur>>
dev_cur(Off off) noexcept
{
	return {off, {}};
}

/** @brief Offset relative to this I/O task's active end-of-previous-segment offset (`S`: identical to `dev_cur`; `P` & mid-call `R`: pure byte-counted offset with zero syscalls). */
template <::fast_io::io_offset_value Off>
[[nodiscard]] inline constexpr ::fast_io::basic_task_cur_fpos<::std::remove_cvref_t<Off>>
task_cur(Off off) noexcept
{
	return {off};
}

template <typename... Args>
constexpr void cur(Args &&...) FAST_IO_DELETED_REASON(
	"fast_io::mnp::cur is deleted to prevent ambiguity: use mnp::dev_cur(off) for the underlying device's persistent cursor, or mnp::task_cur(off) for this I/O task's active offset.");

template <::fast_io::io_offset_value Off>
[[nodiscard]] inline constexpr ::fast_io::basic_io_fpos<::std::remove_cvref_t<Off>, ::fast_io::seekdir_constant<::fast_io::seekdir::end>>
end(Off off) noexcept
{
	return {off, {}};
}

} // namespace manipulators

struct io_construct_t
{
	inline explicit constexpr io_construct_t() noexcept = default;
};

inline constexpr io_construct_t io_construct{};

template <typename T>
struct io_cookie_type_t
{
	explicit inline constexpr io_cookie_type_t() noexcept = default;
};

template <typename T>
inline constexpr io_cookie_type_t<T> io_cookie_type{};

struct io_cookie_t
{
	explicit inline constexpr io_cookie_t() noexcept = default;
};

inline constexpr io_cookie_t io_cookie{};

struct io_null_t
{
	explicit inline constexpr io_null_t() noexcept = default;
};

inline constexpr io_null_t io_null{};

} // namespace fast_io
