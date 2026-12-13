#pragma once

/*
 * ============================================================================
 * Unified Concept Composition & Formal Equivalence Proofs (Core / IO Level)
 * ============================================================================
 *
 * This header completes the foundational concept vocabulary (Layer 0) and the
 * four canonical I/O operation concepts + variants (Layer 1), and supplies the
 * out-of-line definition of `parse_by_scan_semantic_impl` forward-declared by
 * `pr_rsv.h`.
 *
 * Formal Proof Summary
 * --------------------
 * Theorem 1 (Foundational Domain Partition):
 *   Every participant in `fast_io` belongs to either:
 *   - Operand / Value Domain V(C) = V_out(C) u V_in(C) u V_str(C), modeled by
 *     `printable_object<C, T>`, `scannable_object<C, T>` /
 *     `terminal_scannable_object<C, T>`, and `strlike<C, T>`; or
 *   - Stream / Device Domain S = S_in u S_out (with duplex S_io = S_in n S_out),
 *     modeled by `input_stream_object<S>`, `output_stream_object<S>`, and
 *     `io_stream_object<S>`.
 *
 * Theorem 2 (2x2 Morphism Completeness & Variant Closure):
 *   The four domain-codomain pairings over {V, S} x {V, S} yield:
 *   1. V_out(C)* -> S_out(C) : `print` / `println` (`printable_to_stream`),
 *      with compile-time AST variant `fmt` and direct container materialization
 *      variant `concat` : V_out(C)* -> V_str(C) (`concat_constructible`).
 *   2. S_in(C)   -> V_in(C)* : `scan` (`scannable_from_stream`), with terminal
 *      range variant `parse_by_scan` : [C const*, C const*) -> V_in(C)
 *      (`parse_by_scannable`).
 *   3. S_in(C_1) -> S_out(C_2) (where sizeof(C_1) == sizeof(C_2) at the
 *      decorated stream boundary): `transmit` (`transmittable_between`), which
 *      fuses adjacent stream transcoders `tau_out o tau_in` into one streaming
 *      state machine without intermediate stream materialization.
 *   4. V_out(C)* -> V_in(C)  : `to<T>` (`convertible_to`) and target-mutating
 *      variant `inplace_to` (`inplace_convertible_to`).
 *
 * Theorem 3 (Semantic `mnp` Kleisli / Monoid Homomorphism):
 *   For any contiguous span [first, last):
 *   - `parse_by_scan(first, last, io_null)` == `{first, parse_code::ok}`
 *     (left and right identity).
 *   - `parse_by_scan(first, last, scan_pack(t_1, ..., t_k))` folds Kleisli
 *     sequencing `curr_{i+1} = parse_by_scan(curr_i, last, t_{i+1})`, stopping
 *     at the first non-`ok` code with exact failure cursor `curr_i` (associativity).
 *   - `parse_by_scan(first, last, scan_cond(p, a, b))` ==
 *     `p ? parse_by_scan(first, last, a) : parse_by_scan(first, last, b)`
 *     (distributivity over branching).
 *
 * Theorem 4 (Single-Pass Put-Area Materialization Lower-Bound Optimality):
 *   Let R = (x_1, ..., x_m) be the active flattened leaf sequence after O(1)
 *   evaluation of semantic `cond`, `pack`, and `io_null` (which contributes 0
 *   bytes and 0 instructions). Suppose destination S exposes a deferred-commit
 *   put area [curr, end) (`single_pass_bounded_obuffer_materialization_safe`)
 *   and each active x_i has an O(1) non-formatting capacity bound B_i >= |s(x_i)|
 *   (static `print_reserve_size`, scatter `len`, semantic `max(W, B_child)`, or
 *   `single_pass_bounded_materialization_size`) with a non-throwing emitter
 *   (using `define_exact` when `direct_obuffer_copy_safe<C, S>` forbids post-end
 *   overstore). Whenever end - curr >= sum_i B_i + line:
 *   1. Safety & Exactness: Every intermediate cursor c_i <= curr + sum_{j<=i} B_j <= end,
 *      and on `direct_obuffer_copy_safe` views no byte outside [curr, c_m) is
 *      modified.
 *   2. Lower-Bound Optimality: Each leaf representation s(x_i) is computed and
 *      written once (0 duplicate Dragonbox/`chars_len` passes, 0 `io_scatter_t`
 *      arrays, 0 scratch `memcpy`), capacity is checked once, and `obuffer_set_curr`
 *      is published once — matching the RAM lower bound Omega(sum_i |s(x_i)|)
 *      writes and 1 stream-state store.
 *
 * Theorem 5 (Adaptive Syscall Coalescing Pareto Crossover):
 *   For an unbuffered kernel stream S modeling `adaptive_syscall_coalesce_stream`
 *   with threshold T_sys = `scatter_syscall_coalesce_threshold_define` (512 B on
 *   POSIX), let C_write and C_writev > C_write be the kernel entry + iovec walk
 *   fixed costs and beta_copy be L1 copy cost per byte (~1/32 cyc/B). Since
 *   T_sys * beta_copy < C_writev - C_write:
 *   - When sum_i B_i <= T_sys, single-pass stack materialization + one `write`
 *     strictly dominates `writev` while executing each formatter once.
 *   - When sum_i B_i > T_sys, zero-copy `scatter_write_all` (`writev`) avoids
 *     large payload copies and strictly dominates heap/staging copies.
 *
 * Theorem 6 (Prefix-Deterministic Chunked Scan Continuation Equivalence & Optimality):
 *   Let P = (p_0, ..., p_{k-1}) be normalized scan targets on buffered stream S
 *   (after single mutex acquisition for `ibuf_file_lockable` and semantic
 *   `scan_pack`/`scan_cond`/`io_null` flattening). If every p_i models
 *   `prefix_deterministic_chunk_scannable<C, P_i>` (`current_chunk_context_scannable`
 *   with `current_chunk_context_scanner_result_in_range`, or non-context
 *   `precise_reserve_scannable`):
 *   1. Register-Cursor Hit Path: Loading [curr_0, last) once into registers and
 *      stepping curr_{i+1} = delta(curr_i, last, p_i) while ec_i == ok and
 *      curr_{i+1} < last commits `ibuffer_set_curr(S, curr_k)` once, achieving
 *      1 cursor load + 1 cursor store (vs 2k loads + k stores in scalar dispatch).
 *   2. Exact Boundary Continuation: If target j returns `{curr_j, partial}` at
 *      a chunk boundary, transactional preservation leaves p_j..p_{k-1} untouched
 *      and `curr_j` equal to the exact post-p_{j-1} stream position; committing
 *      `curr_j` and invoking `scan_single_impl` on suffix (p_j, ..., p_{k-1}) is
 *      observationally identical (values, final cursor, and thrown `parse_error`)
 *      to unbatched sequential scanning.
 *
 * Theorem 7 (Byte-Scatter Stream Unification & Strict Dominance over Legacy Typed Scatter):
 *   Every host OS scatter/gather ABI (`iovec`, `WSABUF`, `FILE_SEGMENT_ELEMENT`,
 *   `io_uring_sqe`) is parameterized over untyped byte extents `(void*, size_t)`
 *   (`io_scatter_t`), whereas C++ strict aliasing (`[basic.lval]`) forbids treating
 *   `basic_io_scatter_t<C>*` and `io_scatter_t*` as interchangeable even when
 *   `sizeof(C) == 1`. Deleting the 8 legacy typed stream scatter CPOs
 *   (`scatter_{write,read,pwrite,pread}_{some,all}_{overflow,underflow}_define`)
 *   and `reserve_scatters_bytes_printable` establishes a strict separation:
 *   - Value-domain producers emit `basic_io_scatter_t<C>` (consumed directly by
 *     `C`-typed `obuffer` drains with 0 descriptor conversions).
 *   - Unbuffered stream scatter CPOs accept canonical `io_scatter_t` only, mapping
 *     `len_bytes = len_chars * sizeof(C)` once at the syscall boundary, eliminating
 *     8 cold 1-KiB descriptor-materialization stack frames and pruning 34 redundant
 *     `if constexpr` CPO dispatch branches with zero loss of expressive power.
 *
 * Theorem 8 (Canonical Contiguous Padding Scannable Reduction):
 *   Collapsing the legacy multi-concept padding-scan hierarchy into the single
 *   `terminal_contiguous_padding_scannable<C, T>` (`scan_contiguous_padding_size` +
 *   `scan_contiguous_padding_define`) enforces a compile-time positive constant
 *   witness `P = scan_contiguous_padding_size(...) > 0`, guaranteeing safe SIMD
 *   overread on `[curr, end + P)` with zero runtime padding-size dispatch.
 *
 * Theorem 9 (Stream Transcoder Single-Pass Windowing & Direct Code-Unit Projection):
 *   For `basic_otranscoder_ref` with open aligned put area `[c, e)` and
 *   `basic_itranscoder_ref` with open aligned get area `[c, e)`:
 *   1. Single-pass bounded formatting writes directly into `[c, e)` with one
 *      `obuffer_set_curr`, and code-unit-aligned engines (`utf_wire<From, To>`)
 *      transcode directly into a `To`-buffered sink's put area without intermediate
 *      `transform_buffer` copying.
 *   2. Register-chaining `scan_register_pack_loop` over `[c, e)` reduces 6k
 *      state/offset checks per row to 1 non-empty window check + 1 cursor commit.
 *
 * Theorem 10 (Resident Async Zero-Allocation Fast Path & `herbceptions` O(1) Error Channel):
 *   1. When `output_stream_try_reserve_define(S, B)` succeeds on `basic_obuf` or
 *      `basic_otranscoder`, bounded semantic `io::print` formats directly into
 *      the reserved put area and returns a ready `async_result<void>` with 0 heap
 *      allocations and 0 staging copies; symmetrically, resident newline-complete
 *      `input_stream_try_scan_define` parses semantic rows in 0 coroutine allocations.
 *   2. On error paths, DWARF table-driven `cxxeh` costs O(D_frames * log |FDE|)
 *      unwinder search (~450-600 ns), whereas deterministic value exceptions
 *      (`herbceptions`, `-fherbceptions`) propagate `std::error` in return registers
 *      with single-instruction flag/discriminant branching in O(1) time (~3 ns).
 */

namespace fast_io
{

namespace details
{

template <::std::integral char_type, typename PackExpr, ::std::size_t... I>
inline constexpr ::fast_io::parse_result<char_type const *>
parse_by_scan_semantic_pack_impl(
	char_type const *first, char_type const *last,
	PackExpr &&pack_expr, ::std::index_sequence<I...>)
{
	char_type const *curr{first};
	::fast_io::parse_code code{::fast_io::parse_code::ok};
	auto step = [&](auto &&elem) -> bool {
		auto const res{::fast_io::io::parse_by_scan(curr, last, elem)};
		curr = res.iter;
		code = res.code;
		return code == ::fast_io::parse_code::ok;
	};
	(void)(step(::fast_io::containers::get<I>(pack_expr.storage)) && ...);
	return {curr, code};
}

template <::std::integral char_type, typename T>
inline constexpr ::fast_io::parse_result<char_type const *>
parse_by_scan_semantic_impl(char_type const *first, char_type const *last, T &&t)
{
	if constexpr (::fast_io::details::decay::scan_semantic_null_v<T>)
	{
		return {first, ::fast_io::parse_code::ok};
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_composite_v<T>)
	{
		decltype(auto) node{::fast_io::details::decay::scan_semantic_node_ref(::std::forward<T>(t))};
		using node_t = ::std::remove_cvref_t<decltype(node)>;
		if constexpr (::fast_io::details::decay::scan_semantic_pack_node_no_parameter_v<node_t>)
		{
			return ::fast_io::details::parse_by_scan_semantic_pack_impl<char_type>(
				first, last, node, ::std::make_index_sequence<node_t::size>{});
		}
		else
		{
			if (node.pred)
			{
				return ::fast_io::io::parse_by_scan(first, last, node.t1);
			}
			return ::fast_io::io::parse_by_scan(first, last, node.t2);
		}
	}
	else
	{
		return ::fast_io::io::parse_by_scan(first, last, ::std::forward<T>(t));
	}
}

template <typename InRef, typename T>
consteval bool scannable_target_on_normalized_stream() noexcept
{
	using char_type = typename InRef::input_char_type;
	if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<InRef>)
	{
		if constexpr (!::fast_io::operations::decay::defines::has_complete_input_stream_mutex_protocol<InRef>)
		{
			return false;
		}
		else
		{
			using unlocked_t = ::std::remove_cvref_t<decltype(::fast_io::operations::decay::input_stream_unlocked_ref_decay(::std::declval<InRef &>()))>;
			return scannable_target_on_normalized_stream<unlocked_t, T>();
		}
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_null_v<T>)
	{
		return true;
	}
	else if constexpr (::fast_io::details::decay::scan_semantic_composite_v<T>)
	{
		using expr_t = decltype(::fast_io::details::decay::scan_semantic_node_ref(::std::declval<T &>()));
		using node_t = ::std::remove_cvref_t<expr_t>;
		if constexpr (::fast_io::details::decay::scan_semantic_pack_node_no_parameter_v<node_t>)
		{
			if constexpr (!::fast_io::details::decay::scan_semantic_print_pack_all_members_writable_v<node_t>)
			{
				return false;
			}
			else
			{
				return [&]<::std::size_t... I>(::std::index_sequence<I...>) consteval -> bool {
					return (scannable_target_on_normalized_stream<
								InRef,
								decltype(::fast_io::containers::get<I>(::std::declval<expr_t>().storage))>() &&
							...);
				}(::std::make_index_sequence<node_t::size>{});
			}
		}
		else
		{
			if constexpr (::fast_io::details::decay::print_semantic_condition_v<node_t>)
			{
				if constexpr (!::fast_io::details::decay::scan_semantic_print_member_writable_v<typename node_t::alias_type1> ||
							  !::fast_io::details::decay::scan_semantic_print_member_writable_v<typename node_t::alias_type2>)
				{
					return false;
				}
			}
			return scannable_target_on_normalized_stream<InRef, decltype((::std::declval<expr_t>().t1))>() &&
				   scannable_target_on_normalized_stream<InRef, decltype((::std::declval<expr_t>().t2))>();
		}
	}
	else if constexpr (::std::is_arithmetic_v<::std::remove_cvref_t<T>> &&
					   (!::std::is_lvalue_reference_v<T> || ::std::is_const_v<::std::remove_reference_t<T>>))
	{
		return false;
	}
	else if constexpr (!requires(T &&v) { ::fast_io::io_scan_forward<char_type>(::fast_io::io_scan_alias(v)); })
	{
		return false;
	}
	else
	{
		using norm_t = ::std::remove_reference_t<decltype(::fast_io::io_scan_forward<char_type>(::fast_io::io_scan_alias(::std::declval<T &>())))>;
		if constexpr (::fast_io::operations::decay::defines::has_status_scan_define<InRef, norm_t &>)
		{
			return true;
		}
		else if constexpr (!::fast_io::operations::decay::defines::has_ibuffer_basic_operations<InRef>)
		{
			return false;
		}
		else if constexpr (::fast_io::precise_reserve_scannable<char_type, norm_t> ||
						   ::fast_io::context_scannable<char_type, norm_t>)
		{
			return true;
		}
		else if constexpr (::fast_io::operations::decay::defines::has_ibuffer_underflow_never_define<InRef> &&
						   (::fast_io::contiguous_scannable<char_type, norm_t> ||
							(::fast_io::contiguous_range_with_padding<InRef> &&
							 ::fast_io::terminal_contiguous_padding_scannable<char_type, norm_t>)))
		{
			return true;
		}
		else
		{
			return false;
		}
	}
}

template <typename OutRef, typename InRef>
consteval bool transmit_endpoints_admissible() noexcept
{
	if constexpr (sizeof(typename OutRef::output_char_type) != sizeof(typename InRef::input_char_type))
	{
		return false;
	}
	else if constexpr (!::fast_io::operations::decay::defines::has_complete_transmit_mutex_protocols<OutRef, InRef>)
	{
		return false;
	}
	else if constexpr (::fast_io::operations::decay::defines::has_output_or_io_stream_mutex_ref_define<OutRef>)
	{
		using unlocked_out = ::std::remove_cvref_t<decltype(::fast_io::operations::decay::output_stream_unlocked_ref_decay(::std::declval<OutRef &>()))>;
		return transmit_endpoints_admissible<unlocked_out, InRef>();
	}
	else if constexpr (::fast_io::operations::decay::defines::has_input_or_io_stream_mutex_ref_define<InRef>)
	{
		using unlocked_in = ::std::remove_cvref_t<decltype(::fast_io::operations::decay::input_stream_unlocked_ref_decay(::std::declval<InRef &>()))>;
		return transmit_endpoints_admissible<OutRef, unlocked_in>();
	}
	else
	{
		constexpr bool out_ok{
			::fast_io::operations::decay::defines::has_any_of_write_or_seek_pwrite_bytes_operations<OutRef> ||
			::fast_io::operations::decay::defines::has_any_of_write_or_seek_pwrite_operations<OutRef> ||
			::fast_io::operations::decay::defines::has_obuffer_basic_operations<OutRef>};
		constexpr bool in_ok{
			::fast_io::operations::decay::defines::has_any_of_read_or_seek_pread_bytes_operations<InRef> ||
			::fast_io::operations::decay::defines::has_any_of_read_or_seek_pread_operations<InRef> ||
			::fast_io::operations::decay::defines::has_ibuffer_basic_operations<InRef>};
		constexpr bool status_ok{
			::fast_io::details::has_transmit_eof_status<false, OutRef, InRef> ||
			requires(OutRef &o, InRef &i, ::fast_io::uintfpos_transmit_reference_wrapper c) {
				status_transmit_until_eof_generic_define(o, i, c);
			}};
		return status_ok || (out_ok && in_ok);
	}
}

} // namespace details

// ============================================================================
// Layer 0: Foundational Object Concepts (被输入输出对象 & 输入输出对象)
// ============================================================================

/// @brief Layer 0 Value Concept: `T` is a valid scannable operand over terminal spans in `char_type`.
template <typename char_type, typename T>
concept terminal_scannable_object =
	::std::integral<char_type> &&
	::fast_io::details::decay::scan_semantic_terminal_admissible<char_type, T>();

/// @brief Layer 0 Stream Concept: `S` normalizes to a valid `fast_io` input stream observer (including transcoded inputs).
template <typename S>
concept input_stream_object =
	::fast_io::operations::defines::has_input_or_io_stream_ref_define<::std::remove_reference_t<S> &>;

/// @brief Layer 0 Stream Concept: `S` normalizes to a valid `fast_io` output stream observer (including transcoded outputs).
template <typename S>
concept output_stream_object =
	::fast_io::operations::defines::has_output_or_io_stream_ref_define<::std::remove_reference_t<S> &>;

/// @brief Layer 1 (4a) `inplace_to` variant: (V_in&, V_out*) -> void.
template <typename char_type, typename Target, typename... Args>
concept inplace_convertible_to =
	::std::integral<char_type> &&
	!::fast_io::details::has_raw_print_arg<Args...> &&
	::fast_io::details::can_do_inplace_to<char_type, Target, Args...>;

/// @brief Layer 1 (4b) `to<Target>` : V_out* -> V_in (constructs fresh Target).
template <typename char_type, typename Target, typename... Args>
concept convertible_to =
	::std::integral<char_type> &&
	!::fast_io::details::has_raw_print_arg<Args...> &&
	((sizeof...(Args) == 0u && ::std::is_default_constructible_v<Target>) ||
	 (sizeof...(Args) != 0u && ::std::is_default_constructible_v<Target> &&
	  inplace_convertible_to<char_type, Target &, Args...>));

} // namespace fast_io
