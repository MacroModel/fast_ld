#pragma once

#if defined(__HERBCEPTIONS__)
namespace fast_io::details
{

/** @brief Classifies the formatter selected for a normalized field on an ordinary endpoint.
 *  @details Only the ADL call expressions are inspected. A traditional unwind specification
 *  and a deterministic error specification describe independent properties of those calls.
 */
template <typename Ref, typename Arg>
inline consteval bool print_field_has_hc()
{
	using Char = typename Ref::output_char_type;
	constexpr auto tag{io_reserve_type<Char, ::std::remove_cvref_t<Arg>>};
	if constexpr (checked_print_control<Arg>)
	{
		auto child = []<typename Child>() consteval {
			using Field = decltype(decay::print_semantic_input_forward<Char>(::std::declval<Child &>()));
			return decay::print_semantic_input_forward_herbceptions_throws<Char, Child &> ||
				   print_field_has_hc<Ref, decltype(decay::print_runtime_scatter_plan_unwrap(::std::declval<Field &>()))>();
		};
		if constexpr (decay::print_semantic_top_level_condition_v<Arg>)
		{
			using Node = decltype(decay::print_semantic_node_ref(::std::declval<Arg &>()));
			return child.template operator()<decltype((::std::declval<Node &>().t1))>() ||
				   child.template operator()<decltype((::std::declval<Node &>().t2))>();
		}
		else if constexpr (::fast_io::details::print_pack<Arg>)
		{
			return [&]<::std::size_t... I>(::std::index_sequence<I...>) {
				return (child.template operator()<decltype(::fast_io::containers::get<I>(::std::declval<Arg &>().storage))>() || ...);
			}(::std::make_index_sequence<::std::remove_cvref_t<Arg>::size>{});
		}
		else
		{
			return false;
		}
	}
	else if constexpr (scatter_printable_for<Char, Arg &>)
	{
		return throws((print_scatter_define(tag, ::std::declval<Arg &>())));
	}
	else if constexpr (reserve_printable<Char, Arg &>)
	{
		return throws((print_reserve_define(tag, ::std::declval<Char *>(), ::std::declval<Arg &>())));
	}
	else if constexpr (direct_printable_to<Char, Ref, Arg &> &&
					   put_area_printable_preferred<Char, ::std::remove_cvref_t<Arg>> &&
					   ::fast_io::operations::decay::defines::has_obuffer_basic_operations<::std::remove_cvref_t<Ref>>)
	{
		return throws((print_define(tag, ::std::declval<Ref &>(), ::std::declval<Arg &>())));
	}
	else if constexpr (dynamic_reserve_printable<Char, Arg &>)
	{
		return throws((print_reserve_define(tag, ::std::declval<Char *>(), ::std::declval<Arg &>()))) ||
			   throws((print_reserve_size(tag, ::std::declval<Arg &>())));
	}
	else if constexpr (direct_printable_to<Char, Ref, Arg &>)
	{
		return throws((print_define(tag, ::std::declval<Ref &>(), ::std::declval<Arg &>())));
	}
	else if constexpr (::fast_io::context_printable<Char, ::std::remove_cvref_t<Arg>>)
	{
		using Ctx = typename decltype(print_context_type(tag))::type;
		return throws((::std::declval<Ctx &>().print_context_define(
			::std::declval<Arg &>(), ::std::declval<Char *>(), ::std::declval<Char *>())));
	}
	else
	{
		return false;
	}
}

template <typename Leaf>
inline consteval bool output_leaf_write_has_hc()
{
	using CleanLeaf = ::std::remove_cvref_t<Leaf>;
	using Char = typename CleanLeaf::output_char_type;
	namespace defs = ::fast_io::operations::decay::defines;
	bool hc{false};
	if constexpr (::fast_io::operations::decay::has_checked_write_all<CleanLeaf, Char>)
	{
		hc = hc || ::fast_io::operations::decay::checked_write_all_throws<CleanLeaf, Char>;
	}
	if constexpr (defs::has_output_stream_char_put_overflow_define<CleanLeaf>)
	{
		hc = hc || throws((output_stream_char_put_overflow_define(::std::declval<CleanLeaf &>(), ::std::declval<Char>())));
	}
	if constexpr (defs::has_write_all_overflow_define<CleanLeaf>)
	{
		hc = hc || throws((write_all_overflow_define(
					   ::std::declval<CleanLeaf &>(), ::std::declval<Char const *>(), ::std::declval<Char const *>())));
	}
	if constexpr (defs::has_write_all_bytes_overflow_define<CleanLeaf>)
	{
		hc = hc || throws((write_all_bytes_overflow_define(
					   ::std::declval<CleanLeaf &>(), ::std::declval<::std::byte const *>(), ::std::declval<::std::byte const *>())));
	}
	if constexpr (defs::has_scatter_write_all_bytes_overflow_define<CleanLeaf>)
	{
		hc = hc || throws((scatter_write_all_bytes_overflow_define(
					   ::std::declval<CleanLeaf &>(), ::std::declval<::fast_io::io_scatter_t const *>(), ::std::size_t{})));
	}
	if constexpr (defs::has_write_some_overflow_define<CleanLeaf>)
	{
		hc = hc || throws((write_some_overflow_define(
					   ::std::declval<CleanLeaf &>(), ::std::declval<Char const *>(), ::std::declval<Char const *>())));
	}
	if constexpr (defs::has_write_some_bytes_overflow_define<CleanLeaf>)
	{
		hc = hc || throws((write_some_bytes_overflow_define(
					   ::std::declval<CleanLeaf &>(), ::std::declval<::std::byte const *>(), ::std::declval<::std::byte const *>())));
	}
	return hc;
}

template <typename Output>
inline consteval bool output_guard_has_hc()
{
	using Guard = ::fast_io::operations::basic_output_operation_guard<Output &&>;
	return throws((::fast_io::operations::output_stream_ref(::std::declval<::std::remove_reference_t<Output> &>()))) ||
		   throws((::std::declval<Guard &>().commit()));
}

template <typename Ref>
inline constexpr void checked_leaf_write_all(
	Ref &out, typename ::std::remove_cvref_t<Ref>::output_char_type const *first,
	typename ::std::remove_cvref_t<Ref>::output_char_type const *last) throws
{
	using CleanRef = ::std::remove_cvref_t<Ref>;
	using Char = typename CleanRef::output_char_type;
	namespace defs = ::fast_io::operations::decay::defines;
	if constexpr (!output_leaf_write_has_hc<CleanRef>())
	{
		::fast_io::operations::decay::write_all_decay_dispatch(out, first, last);
	}
	else
	{
		if (first == last)
		{
			return;
		}
		if constexpr (defs::has_obuffer_basic_operations<CleanRef>)
		{
			Char *curr{obuffer_curr(out)};
			Char *ed{obuffer_end(out)};
			::std::size_t const rem{static_cast<::std::size_t>(ed - curr)};
			::std::size_t const req{static_cast<::std::size_t>(last - first)};
			if (req <= rem) [[likely]]
			{
				obuffer_set_curr(out, ::fast_io::details::non_overlapped_copy_n(first, req, curr));
				return;
			}
		}
		if constexpr (::fast_io::operations::decay::has_checked_write_all<CleanRef, Char>)
		{
			write_all_checked_define(out, first, last);
		}
		else if constexpr (defs::has_write_all_overflow_define<CleanRef>)
		{
			write_all_overflow_define(out, first, last);
		}
		else if constexpr (defs::has_write_all_bytes_overflow_define<CleanRef>)
		{
			write_all_bytes_overflow_define(
				out, reinterpret_cast<::std::byte const *>(first), reinterpret_cast<::std::byte const *>(last));
		}
		else if constexpr (defs::has_scatter_write_all_bytes_overflow_define<CleanRef>)
		{
			::fast_io::io_scatter_t const sc{first, static_cast<::std::size_t>(last - first) * sizeof(Char)};
			scatter_write_all_bytes_overflow_define(out, __builtin_addressof(sc), 1u);
		}
		else if constexpr (defs::has_output_stream_char_put_overflow_define<CleanRef>)
		{
			for (auto it{first}; it != last; ++it)
			{
				if constexpr (defs::has_obuffer_basic_operations<CleanRef>)
				{
					Char *curr{obuffer_curr(out)};
					if (curr != obuffer_end(out)) [[likely]]
					{
						*curr = *it;
						obuffer_set_curr(out, curr + 1);
						continue;
					}
				}
				output_stream_char_put_overflow_define(out, *it);
			}
		}
		else
		{
			::fast_io::operations::decay::write_all_decay_dispatch(out, first, last);
		}
	}
}

template <typename Ref>
inline constexpr void checked_leaf_put_char(
	Ref &out, typename ::std::remove_cvref_t<Ref>::output_char_type ch) throws
{
	using CleanRef = ::std::remove_cvref_t<Ref>;
	namespace defs = ::fast_io::operations::decay::defines;
	if constexpr (!output_leaf_write_has_hc<CleanRef>())
	{
		::fast_io::operations::decay::char_put_decay_dispatch(out, ch);
	}
	else if constexpr (defs::has_obuffer_basic_operations<CleanRef> &&
					   defs::has_output_stream_char_put_overflow_define<CleanRef>)
	{
		auto *curr{obuffer_curr(out)};
		if (curr != obuffer_end(out)) [[likely]]
		{
			*curr = ch;
			obuffer_set_curr(out, curr + 1);
		}
		else
		{
			output_stream_char_put_overflow_define(out, ch);
		}
	}
	else
	{
		checked_leaf_write_all(out, __builtin_addressof(ch), __builtin_addressof(ch) + 1);
	}
}

/** @brief Tests the whole-record customization before inspecting individual normalized fields. */
template <bool Line, typename Ref, typename... Fields>
inline consteval bool print_record_has_hc()
{
	using namespace ::fast_io::operations::decay;
	if constexpr (defines::has_status_print_define<Line, Ref, Fields...>)
	{
		return throws((status_print_define<Line>(::std::declval<Ref &>(), ::std::declval<Fields &>()...)));
	}
	else
	{
		return output_leaf_write_has_hc<Ref>() || (print_field_has_hc<Ref, decltype(decay::print_runtime_scatter_plan_unwrap(
																			   ::std::declval<Fields &>()))>() ||
												   ...);
	}
}

/** @brief Selects the checked facade only if the actual output and field declarations require it. */
template <bool Line, typename Output, typename... Args>
inline constexpr bool checked_print_record = [] {
	using LvalOut = ::std::remove_reference_t<Output> &;
	if constexpr (requires { ::fast_io::operations::output_stream_ref(::std::declval<LvalOut>()); })
	{
		using Ref = ::std::remove_cvref_t<decltype(::fast_io::operations::output_stream_ref(::std::declval<LvalOut>()))>;
		using Leaf = transcode_endpoint_ref_t<false, Ref>;
		using Char = typename Leaf::output_char_type;
		if constexpr (requires { (decay::print_semantic_input_forward<Char>(::std::declval<Args &>()), ...); })
		{
			return output_guard_has_hc<Output>() ||
				   (decay::print_semantic_input_forward_herbceptions_throws<Char, Args &> || ...) ||
				   print_record_has_hc<Line, Leaf, decltype(decay::print_semantic_input_forward<Char>(::std::declval<Args &>()))...>();
		}
	}
	return false;
}();

/** @brief Executes one deterministic field's declared representation on the real normalized observer. */
template <typename Ref, typename Arg>
inline constexpr void print_checked_field(Ref &out, Arg &value) throws
{
	using Char = typename Ref::output_char_type;
	constexpr auto tag{io_reserve_type<Char, ::std::remove_cvref_t<Arg>>};
	if constexpr (checked_print_control<Arg>)
	{
		visit_checked_print_control<Char>(value, [&](auto &field) throws { print_checked_field(out, field); });
	}
	else if constexpr (!print_field_has_hc<Ref, Arg>() && !output_leaf_write_has_hc<Ref>())
	{
		::fast_io::operations::decay::print_freestanding_decay_borrowed_output_and_arguments<false>(out, value);
	}
	else if constexpr (scatter_printable_for<Char, Arg &>)
	{
		auto span{print_scatter_define(tag, value)};
		if (span.len)
		{
			checked_leaf_write_all(out, span.base, span.base + span.len);
		}
	}
	else if constexpr (!output_leaf_write_has_hc<Ref>() &&
					   !reserve_printable<Char, Arg &> &&
					   direct_printable_to<Char, Ref, Arg &> &&
					   put_area_printable_preferred<Char, ::std::remove_cvref_t<Arg>> &&
					   ::fast_io::operations::decay::defines::has_obuffer_basic_operations<::std::remove_cvref_t<Ref>>)
	{
		print_define(tag, out, value);
	}
	else if constexpr (reserve_printable<Char, Arg &> || dynamic_reserve_printable<Char, Arg &>)
	{
		auto emit = [&](Char *first) throws {
			auto last{print_reserve_define(tag, first, value)};
			checked_leaf_write_all(out, first, last);
		};
		if constexpr (reserve_printable<Char, Arg &>)
		{
			constexpr auto size{print_reserve_size(tag)};
			if constexpr (decay::print_stack_buffer_size_within_limit<size, Char>)
			{
				Char buffer[size ? size : 1u]{};
				emit(buffer);
			}
			else
			{
				local_operator_new_array_ptr<Char> buffer(size);
				emit(buffer.ptr);
			}
		}
		else
		{
			auto const size{print_reserve_size(tag, value)};
			constexpr ::std::size_t stack_cap{
				decay::dynamic_print_reserve_static_stack_size<false, Char, ::std::remove_cvref_t<Arg>>()};
			if constexpr (stack_cap != 0u)
			{
				if (size <= stack_cap) [[likely]]
				{
					Char buffer[stack_cap]{};
					emit(buffer);
					return;
				}
			}
			local_operator_new_array_ptr<Char> buffer(size ? size : 1u);
			emit(buffer.ptr);
		}
	}
	else if constexpr (::fast_io::context_printable<Char, ::std::remove_cvref_t<Arg>>)
	{
		using Ctx = typename decltype(print_context_type(tag))::type;
		Ctx st{};
		constexpr ::std::size_t win_cap{64u};
		Char buf[win_cap]{};
		for (;;)
		{
			auto [resit, done]{st.print_context_define(value, buf, buf + win_cap)};
			::fast_io::details::decay::validate_context_print_result(buf, buf + win_cap, resit, done);
			if (resit != buf)
			{
				checked_leaf_write_all(out, buf, resit);
			}
			if (done)
			{
				break;
			}
		}
	}
	else
	{
		print_define(tag, out, value);
	}
}

/** @brief Preserves the endpoint lock, whole-record customization and caller-owned finish boundary.
 *  @details A following field or newline is entered only after the preceding callback succeeds.
 */
template <bool Line, typename Output, typename... Args>
inline constexpr void print_checked_record(Output &&out, Args &&...args) throws
{
	::fast_io::operations::basic_output_operation_guard<Output &&> guard{out};
	decltype(auto) ref{guard.ref()};
	using Char = typename ::std::remove_cvref_t<decltype(ref)>::output_char_type;
	auto body = [&](auto &leaf) throws {
		auto emit = [&](auto &&...fields) throws {
			using Ref = ::std::remove_cvref_t<decltype(leaf)>;
			if constexpr (::fast_io::operations::decay::defines::has_status_print_define<Line, Ref,
																						 ::std::remove_reference_t<decltype(fields)>...>)
			{
				status_print_define<Line>(leaf, fields...);
			}
			else
			{
				(print_checked_field(leaf, decay::print_runtime_scatter_plan_unwrap(fields)), ...);
				if constexpr (Line)
				{
					checked_leaf_put_char(leaf, char_literal_v<u8'\n', Char>);
				}
			}
		};
		emit(decay::print_semantic_input_forward<Char>(args)...);
	};
	with_transcode_output_checked(ref, body);
	guard.commit();
}
} // namespace fast_io::details
#endif

namespace fast_io::details
{
/** @brief Selects the formatting ABI used by issue-time snapshots and opaque async endpoints.
 *  @details Only the device operation is marked. Unmarked fields are evaluated with the same
 *  declared effects as a synchronous print before borrowed input can go out of scope.
 */
#if defined(__HERBCEPTIONS__)
template <bool Line, typename Output, typename... Args>
	requires checked_print_record<Line, Output, Args...>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void print_snapshot_fields(Output &&out, Args &&...args) throws
{
	print_checked_record<Line>(::std::forward<Output>(out), ::std::forward<Args>(args)...);
}
#endif

template <bool Line, typename Output, typename... Args>
#if defined(__HERBCEPTIONS__)
	requires(!checked_print_record<Line, Output, Args...>)
#endif
FAST_IO_GNU_ALWAYS_INLINE inline constexpr void print_snapshot_fields(Output &&out, Args &&...args)
{
	::fast_io::operations::print_freestanding<Line>(::std::forward<Output>(out), ::std::forward<Args>(args)...);
}
} // namespace fast_io::details
