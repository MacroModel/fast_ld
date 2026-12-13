#pragma once
// Included inside fast_io::fmt with the ordinary grammar facades in scope.

namespace details
{

/** @brief Retains the original argument owners for a destination-specific formatting protocol. */
template <basic_fixed_string Literal, typename Grammar, typename O, typename... Values>
inline auto defer_format(O &&output, Values &&...values)
#if defined(__HERBCEPTIONS__)
	throws
#endif
{
	namespace op = ::fast_io::async::details;
	// The format group is indivisible on this endpoint. Consume its original values before mutable aliases escape.
	auto &&out{op::operand(static_cast<O &&>(output))};
	lower_format_program_dispatch<Literal, Grammar>(print_lowered_components<decltype(out)>{static_cast<decltype(out)>(out)}, values...);
	return op::printed_during_issue();
}

/**
 * @brief Lowers a structural format literal for a marked output while retaining the lifetime of every operand.
 * @details A completion-based stream stages eligible components at the call site, before format temporaries expire.
 * A destination-specific operation owns or borrows the original arguments and lowers them inside its task, so a
 * scanner, direct printer or status provider never observes a reference to a destroyed lowering temporary.
 */
template <basic_fixed_string Literal, bool AsyncDevice, typename Grammar, typename O, typename... Values>
FAST_IO_FMT_GCC_RULE_INLINE inline auto print_async_task(Grammar, O &&output, Values &&...values)
#if defined(__HERBCEPTIONS__)
	throws
#endif
{
	namespace op = ::fast_io::async::details;
	using ref = op::output_ref_type<O>;
	static_assert(::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, typename ref::output_char_type>);
	if constexpr (!AsyncDevice || ::fast_io::async::awaitable_output<ref> || ::fast_io::async::immediate_output_range<ref> || ::fast_io::async::immediate_output_reserve<ref>)
	{
		using char_type = typename ref::output_char_type;
		using record_type = op::print_record<char_type>;
		using fallback_type = ::fast_io::async::task<void> (*)(O &&, Values &&...)
#if defined(__HERBCEPTIONS__)
			throws
#endif
			;
		record_type record;
		auto fallback{lower_format_program_dispatch<Literal, Grammar>([&]<typename... Components>(Components &&...components) -> fallback_type {
			if constexpr (op::staged_print<false, O, Components...>)
			{
				typename record_type::base buffer;
				::fast_io::operations::print_freestanding<false>(buffer, static_cast<Components &&>(components)...);
				record.adopt(buffer);
				return nullptr;
			}
			else
			{
				return &defer_format<Literal, Grammar, O, Values...>;
			}
		},
																	  values...)};
		if (fallback != nullptr)
		{
			return fallback(static_cast<O &&>(output), static_cast<Values &&>(values)...);
		}
		return op::emit_record<AsyncDevice>(
			op::capture<O>(static_cast<O &&>(output)), static_cast<record_type &&>(record));
	}
	else
	{
		return defer_format<Literal, Grammar>(static_cast<O &&>(output), static_cast<Values &&>(values)...);
	}
}

/**
 * @brief Retains the exact lowered operand types for resident formatting without running the grammar twice.
 * @details A snapshot copies every temporary before its lowering callback returns. An error before that
 * callback can still be stored in the same public result. Trivial default construction allows the failure
 * representation to leave harmless, unused operands behind without calling user code.
 */
template <typename O, typename... Components>
struct buffered_format_plan
{
	static constexpr bool value{::fast_io::async::details::staged_print<false, O, Components...>};
	static constexpr bool reserved{value && ::fast_io::async::details::reservable_record<false, O, Components...> &&
								   (::std::is_trivially_default_constructible_v<::std::remove_cvref_t<Components>> && ...)};

#if defined(__HERBCEPTIONS__) || defined(__cpp_exceptions) || defined(_CPPUNWIND)
	/** @brief Constructs a failed result when lowering stopped before its transient fields existed. */
	template <typename SaveError>
	static auto failure(O &&device, SaveError save_error)
		requires reserved
	{
		namespace op = ::fast_io::async::details;
		return [&device, &save_error, ... empty = op::record_argument<::std::remove_cvref_t<Components>>{}]() mutable {
			auto result{op::make_reserved_print<false, O, Components...>(
				static_cast<O &&>(device), static_cast<Components &&>(empty.value)...)};
			save_error(result);
			return result;
		}();
	}
#endif
};

/** @brief Classifies the grammar's lowered public arguments without formatting or reading any value. */
template <typename O>
struct buffered_format_probe
{
	template <typename... Components>
	constexpr auto operator()(Components &&...) const noexcept
	{
		return buffered_format_plan<O, Components...>{};
	}
};

/** @brief Binds formatting and early lowering errors to the lifetime of the public I/O result. */
template <basic_fixed_string Literal, typename Grammar, typename O, typename... Values>
FAST_IO_FMT_GCC_RULE_INLINE inline auto make_format_work(Grammar grammar, O &&output, Values &&...values)
{
	namespace op = ::fast_io::async::details;
	using output_char_type = typename op::output_ref_type<O>::output_char_type;
	static_assert(::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, output_char_type>);
	if constexpr (!op::layered_device<O> && op::buffered_record_output<O>)
	{
		using eligible = decltype(lower_format_program_dispatch<Literal, Grammar>(buffered_format_probe<O>{}, values...));
		if constexpr (eligible::reserved)
		{
#if defined(__HERBCEPTIONS__) || defined(__cpp_exceptions) || defined(_CPPUNWIND)
			try
#endif
			{
				// The callback owns every component before its transient grammar carrier is destroyed.
				return lower_format_program_dispatch<Literal, Grammar>([&]<typename... C>(C &&...components) {
					return op::make_reserved_print<false, O, C...>(
						static_cast<O &&>(output), static_cast<C &&>(components)...);
				},
																	   values...);
			}
#if defined(__HERBCEPTIONS__)
			catch throws(::std::error failure)
			{
				return eligible::failure(static_cast<O &&>(output), [&](auto &result) { result.creation_error(failure); });
			}
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
			catch (...)
			{
				return eligible::failure(static_cast<O &&>(output), [](auto &result) { result.creation_exception(); });
			}
#endif
		}
		else if constexpr (eligible::value)
		{
			using ref = op::normalized_output<O>;
			using work = op::buffered_record<ref, false, op::native_buffer_path_t<false, O, op::output_ref_type<O>>>;
			op::resident_operation<void, work> result{::std::in_place,
													  ::fast_io::operations::output_stream_ref(op::operand(static_cast<O &&>(output)))};
			auto &record{result.staging().record};
#if defined(__HERBCEPTIONS__) || defined(__cpp_exceptions) || defined(_CPPUNWIND)
			try
#endif
			{
				typename op::print_record<output_char_type>::base buffer;
				lower_format_program_dispatch<Literal, Grammar>([&]<typename... Components>(Components &&...components) {
					::fast_io::operations::print_freestanding<false>(buffer, static_cast<Components &&>(components)...);
				},
																values...);
				record.adopt(buffer);
			}
#if defined(__HERBCEPTIONS__)
			catch throws(::std::error failure)
			{
				result.creation_error(failure);
			}
#endif
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
			catch (...)
			{
				result.creation_exception();
			}
#endif
			return result;
		}
		else
		{
			return op::make_io_operation(print_async_task<Literal, true, Grammar, O, Values...>, grammar,
										 static_cast<O &&>(output), static_cast<Values &&>(values)...);
		}
	}
	else
	{
		return op::make_io_operation(print_async_task<Literal, true, Grammar, O, Values...>, grammar,
									 static_cast<O &&>(output), static_cast<Values &&>(values)...);
	}
}

/** @brief Checks the grammar and the file protocol selected by the binding in the actual character domain. */
template <basic_fixed_string Literal, typename Grammar, typename P, typename O, typename... Args>
consteval bool format_values_supported() noexcept
{
	using C = typename ::std::remove_cvref_t<decltype(Literal)>::value_type;
	using R = ::fast_io::async::details::output_ref_type<O>;
	using binding = ::fast_io::async::details::bound_points<P, ::fast_io::async::details::format_graph<O, Args...>>;
	if constexpr (!binding::async_output && ::fast_io::async::awaitable_output<R> &&
				  !::fast_io::operations::decay::defines::writable<R> && !::fast_io::operations::decay::defines::bytes_writable<R>)
	{
		return false;
	}
	else if constexpr (!::std::same_as<C, typename R::output_char_type>)
	{
		return false;
	}
	else if constexpr ((::fast_io::async::annotated_operand<Args> || ...))
	{
		return async_literals<Literal, Grammar, sizeof...(Args)>.valid && ::fast_io::async::details::async_print_pack<false, O, Args...>();
	}
	else
	{
		return true;
	}
}

/** @brief Applies the grammar to the file's bound observable points and preserves transient lowering lifetimes. */
template <basic_fixed_string Literal, typename Grammar, typename P, typename O, typename... Args>
inline auto print_async(Grammar grammar, P, O &&out, Args &&...args)
{
	namespace op = ::fast_io::async::details;
	using L = op::format_graph<O, Args...>;
	using B = op::bound_points<P, L>;
	auto factory = [&] {
		if constexpr ((::fast_io::async::annotated_operand<Args> || ...))
		{
			auto values = ::fast_io::containers::forward_as_tuple(static_cast<Args &&>(args)...);
			return [&]<::std::size_t... N>(::std::index_sequence<N...>) {
				return op::issue_mapped_print_values<false, B, op::kernel_only_output<B>>(::std::index_sequence<(N / 2u)...>{},
																						  op::select_endpoint<B::async_output, typename B::output>(static_cast<O &&>(out)), format_field<N, async_literals<Literal, Grammar, sizeof...(Args)>, true>(values)...);
			}(::std::make_index_sequence<2u * sizeof...(Args) + 1u>{});
		}
		else if constexpr (!B::async_output)
		{
			return op::make_io_operation(print_async_task<Literal, false, Grammar, O, Args...>, grammar,
										 static_cast<O &&>(out), static_cast<Args &&>(args)...);
		}
		else
		{
			return make_format_work<Literal>(grammar, op::select_endpoint<true, typename B::output>(static_cast<O &&>(out)), static_cast<Args &&>(args)...);
		}
	};
	return ::fast_io::async::async_operation<::fast_io::async::details::observed_graph<L, B>, decltype(factory())>{io_type<B>, factory};
}
/** @brief Resolves operand selections in the source grammar before lowering inserts literal fragments. */
template <basic_fixed_string Literal, typename Grammar, typename O, typename... Args>
concept annotated_format = !::fast_io::details::has_parallel_intent<O, Args...> &&
						   ::fast_io::async::details::has_annotation<O, Args...> &&
						   ::fast_io::io::output_device<::fast_io::async::details::unannotated_t<O>> &&
						   ::fast_io::async::details::binds_points<::fast_io::async::details::output_request<O, Args...>,
																   ::fast_io::async::details::format_graph<::fast_io::async::details::unannotated_t<O>, Args...>> &&
						   format_values_supported<Literal, Grammar, ::fast_io::async::details::output_request<O, Args...>,
												   ::fast_io::async::details::unannotated_t<O>, Args...>();

/** @brief Keeps the original argument indices while transferring owned arguments to the formatter. */
template <basic_fixed_string Literal, typename Grammar, typename O, typename... Args>
inline auto print_annotated(Grammar grammar, O &&out, Args &&...args)
{
	using request = ::fast_io::async::details::output_request<O, Args...>;
	return print_async<Literal>(grammar, request{}, ::fast_io::async::details::value_operand(static_cast<O &&>(out)),
								static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename Grammar, typename... Args>
consteval bool format_async_operands_valid() noexcept
{
	if constexpr ((::fast_io::async::annotated_operand<Args> || ...))
	{
		return async_literals<Literal, Grammar, sizeof...(Args)>.valid;
	}
	else
	{
		return true;
	}
}

template <typename O, typename Char>
consteval bool format_parallel_stream_char_matches() noexcept
{
	using clean_o = unwrapped_fmt_endpoint_t<O>;
	if constexpr (format_output<clean_o>)
	{
		return format_output_for<clean_o, Char>;
	}
	else
	{
		return sizeof(Char) == 1u;
	}
}

template <basic_fixed_string Literal, typename Grammar, typename O, typename... Args>
concept annotated_parallel_stream_format =
	::fast_io::async::details::has_async_intent<O, Args...> &&
	::fast_io::details::has_parallel_intent<O, Args...> &&
	format_parallel_stream_char_matches<O, typename ::std::remove_cvref_t<decltype(Literal)>::value_type>() &&
	format_async_operands_valid<Literal, Grammar, Args...>() &&
	requires(O &&out) { ::fast_io::io::print(::std::forward<O>(out)); };

template <basic_fixed_string Literal, typename Grammar, typename Dev, typename... Args>
concept annotated_positioned_format =
	::fast_io::async::details::has_async_intent<Dev, Args...> &&
	format_positioned_output_for<Dev, typename ::std::remove_cvref_t<decltype(Literal)>::value_type> &&
	format_async_operands_valid<Literal, Grammar, Args...>() &&
	requires(Dev &&dev) {
		::fast_io::io::pprint<typename ::std::remove_cvref_t<decltype(Literal)>::value_type>(::std::forward<Dev>(dev), ::fast_io::mnp::beg(0));
	};

template <basic_fixed_string Literal, typename Grammar, typename Reg, typename... Args>
concept annotated_region_format =
	::fast_io::async::details::has_async_intent<Reg, Args...> &&
	format_region_output_for<Reg, typename ::std::remove_cvref_t<decltype(Literal)>::value_type> &&
	format_async_operands_valid<Literal, Grammar, Args...>() &&
	requires(Reg &&reg) {
		::fast_io::io::rprint<typename ::std::remove_cvref_t<decltype(Literal)>::value_type>(::std::forward<Reg>(reg), ::fast_io::mnp::beg(0));
	};

template <unsigned Model, basic_fixed_string Literal, typename Grammar, bool HasAsyncValueArgs,
		  typename EpCap, typename OffT, typename... ArgCaps>
inline auto format_model_async_coro(
	EpCap ep_cap, OffT offset, ArgCaps... arg_caps) FAST_IO_HERBCEPTIONS_THROWS
	-> ::fast_io::async::task<
		::std::conditional_t<Model == 0u, void,
							 ::std::conditional_t<Model == 1u, ::fast_io::intfpos_t, ::std::size_t>>>
{
	using char_type = typename ::std::remove_cvref_t<decltype(Literal)>::value_type;
	auto invoke_io = [&]<typename... Components>(Components &&...components) FAST_IO_HERBCEPTIONS_THROWS {
		if constexpr (Model == 0u)
		{
			(void)offset;
			return ::fast_io::io::print(ep_cap.forward(), static_cast<Components &&>(components)...);
		}
		else if constexpr (Model == 1u)
		{
			return ::fast_io::io::pprint<char_type>(
				ep_cap.forward(), offset, static_cast<Components &&>(components)...);
		}
		else
		{
			return ::fast_io::io::rprint<char_type>(
				ep_cap.forward(), offset, static_cast<Components &&>(components)...);
		}
	};
	if constexpr (HasAsyncValueArgs)
	{
		auto values{::fast_io::containers::forward_as_tuple(arg_caps.forward()...)};
		if constexpr (Model == 0u)
		{
			co_await [&]<::std::size_t... N>(::std::index_sequence<N...>) FAST_IO_HERBCEPTIONS_THROWS {
				return invoke_io(
					format_field<N, async_literals<Literal, Grammar, sizeof...(ArgCaps)>, true>(values)...);
			}(::std::make_index_sequence<2u * sizeof...(ArgCaps) + 1u>{});
		}
		else
		{
			co_return co_await [&]<::std::size_t... N>(::std::index_sequence<N...>) FAST_IO_HERBCEPTIONS_THROWS {
				return invoke_io(
					format_field<N, async_literals<Literal, Grammar, sizeof...(ArgCaps)>, true>(values)...);
			}(::std::make_index_sequence<2u * sizeof...(ArgCaps) + 1u>{});
		}
	}
	else
	{
		if constexpr (Model == 0u)
		{
			co_await ::fast_io::fmt::details::lower_format_program_dispatch<Literal, Grammar>(
				invoke_io, arg_caps.get()...);
		}
		else
		{
			co_return co_await ::fast_io::fmt::details::lower_format_program_dispatch<Literal, Grammar>(
				invoke_io, arg_caps.get()...);
		}
	}
}

template <basic_fixed_string Literal, typename Grammar, typename O, typename... Args>
[[nodiscard]] inline ::fast_io::async::task<void> print_parallel_annotated(
	Grammar, O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr bool has_async_vals{(::fast_io::async::annotated_operand<Args> || ...)};
	return format_model_async_coro<0u, Literal, Grammar, has_async_vals>(
		::fast_io::async::details::make_capture(static_cast<O &&>(out)), 0u,
		::fast_io::async::details::make_capture(static_cast<Args &&>(args))...);
}

template <basic_fixed_string Literal, typename Grammar, typename Dev, ::fast_io::io_coordinate Pos,
		  typename... Args>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t> pprint_annotated(
	Grammar, Dev &&dev, Pos pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr bool has_async_vals{(::fast_io::async::annotated_operand<Args> || ...)};
	if constexpr (!has_async_vals && !::fast_io::details::has_parallel_intent<Dev, Args...>)
	{
		using char_type = typename ::std::remove_cvref_t<decltype(Literal)>::value_type;
		return ::fast_io::fmt::details::lower_format_program_dispatch<Literal, Grammar>(
			[&]<typename... Components>(Components &&...components) FAST_IO_HERBCEPTIONS_THROWS {
				return ::fast_io::io::pprint<char_type>(
					static_cast<Dev &&>(dev), pos, static_cast<Components &&>(components)...);
			},
			args...);
	}
	else
	{
		return format_model_async_coro<1u, Literal, Grammar, has_async_vals>(
			::fast_io::async::details::make_capture(static_cast<Dev &&>(dev)), pos,
			::fast_io::async::details::make_capture(static_cast<Args &&>(args))...);
	}
}

template <basic_fixed_string Literal, typename Grammar, typename Reg, ::fast_io::region_coordinate Pos,
		  typename... Args>
[[nodiscard]] inline ::fast_io::async::task<::std::size_t> rprint_annotated(
	Grammar, Reg &&reg, Pos pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr bool has_async_vals{(::fast_io::async::annotated_operand<Args> || ...)};
	if constexpr (!has_async_vals && !::fast_io::details::has_parallel_intent<Reg, Args...>)
	{
		using char_type = typename ::std::remove_cvref_t<decltype(Literal)>::value_type;
		return ::fast_io::fmt::details::lower_format_program_dispatch<Literal, Grammar>(
			[&]<typename... Components>(Components &&...components) FAST_IO_HERBCEPTIONS_THROWS {
				return ::fast_io::io::rprint<char_type>(
					static_cast<Reg &&>(reg), pos, static_cast<Components &&>(components)...);
			},
			args...);
	}
	else
	{
		return format_model_async_coro<2u, Literal, Grammar, has_async_vals>(
			::fast_io::async::details::make_capture(static_cast<Reg &&>(reg)), pos,
			::fast_io::async::details::make_capture(static_cast<Args &&>(args))...);
	}
}
} // namespace details

/** @brief Formats an annotated record using the brace grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, brace_fmt_t, O, Args...>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto print(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the brace grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, brace_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, wchar_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto wprint(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the brace grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, brace_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char8_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto u8print(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the brace grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, brace_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char16_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto u16print(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the brace grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, brace_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char32_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto u32print(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the percent grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, printf_fmt_t, O, Args...>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto printf(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the percent grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, printf_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, wchar_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto wprintf(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the percent grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, printf_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char8_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto u8printf(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the percent grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, printf_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char16_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto u16printf(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

/** @brief Formats an annotated record using the percent grammar. */
template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_format<Literal, printf_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char32_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE inline auto u32printf(O &&out, Args &&...args)
{
	return details::print_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

// ---- Stream (`S`) Quadrant (1, 1): Async × Parallel formatted output ----

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, brace_fmt_t, O, Args...>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
print(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, brace_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, wchar_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
wprint(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, brace_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char8_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
u8print(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, brace_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char16_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
u16print(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, brace_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char32_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
u32print(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(brace_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, printf_fmt_t, O, Args...>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
printf(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, printf_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, wchar_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
wprintf(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, printf_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char8_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
u8printf(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, printf_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char16_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
u16printf(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

template <basic_fixed_string Literal, typename O, typename... Args>
	requires details::annotated_parallel_stream_format<Literal, printf_fmt_t, O, Args...> &&
			 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, char32_t>
FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<void>
u32printf(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return details::print_parallel_annotated<Literal>(printf_fmt_t{}, static_cast<O &&>(out), static_cast<Args &&>(args)...);
}

// ---- Positioned (`P`) Quadrants (1, 0) & (1, 1): Async & Async×Parallel `pprint`/`pprintf` ----

#define FAST_IO_FMT_ASYNC_DEFINE_PPRINT_PRIMARY(fn_name, grammar_tag)                                            \
	template <basic_fixed_string Literal, typename Dev, ::fast_io::io_coordinate Pos, typename... Args>          \
		requires(details::annotated_positioned_format<Literal, grammar_tag, Dev, Args...> &&                     \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Pos, Args...>)                        \
	FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>      \
	fn_name(Dev &&dev, Pos pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS                                      \
	{                                                                                                            \
		return details::pprint_annotated<Literal>(                                                               \
			grammar_tag{}, static_cast<Dev &&>(dev), pos, static_cast<Args &&>(args)...);                        \
	}                                                                                                            \
	template <basic_fixed_string Literal, typename Dev, typename... Args>                                        \
		requires(details::annotated_positioned_format<Literal, grammar_tag, Dev, Args...> &&                     \
				 !::fast_io::details::pack_starts_with_io_coordinate_v<Args...> &&                               \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)                             \
	FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>      \
	fn_name(Dev &&dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS                                               \
	{                                                                                                            \
		return details::pprint_annotated<Literal>(                                                               \
			grammar_tag{}, static_cast<Dev &&>(dev), ::fast_io::mnp::dev_cur(0), static_cast<Args &&>(args)...); \
	}                                                                                                            \
	template <basic_fixed_string Literal, typename Dev, typename... Args>                                        \
		requires(::fast_io::async::details::has_async_intent<Dev, Args...> &&                                    \
				 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)                              \
	inline ::fast_io::async::task<::fast_io::intfpos_t> fn_name(Dev &&, Args &&...)                              \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: two-argument (offset, seekdir) positioning is removed; pass a single-argument anchor or omit it to default to mnp::dev_cur(0).");

#define FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(fn_name, ch_t, grammar_tag)                                        \
	template <basic_fixed_string Literal, typename Dev, ::fast_io::io_coordinate Pos, typename... Args>          \
		requires(details::annotated_positioned_format<Literal, grammar_tag, Dev, Args...> &&                     \
				 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, ch_t> &&          \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Pos, Args...>)                        \
	FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>      \
	fn_name(Dev &&dev, Pos pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS                                      \
	{                                                                                                            \
		return details::pprint_annotated<Literal>(                                                               \
			grammar_tag{}, static_cast<Dev &&>(dev), pos, static_cast<Args &&>(args)...);                        \
	}                                                                                                            \
	template <basic_fixed_string Literal, typename Dev, typename... Args>                                        \
		requires(details::annotated_positioned_format<Literal, grammar_tag, Dev, Args...> &&                     \
				 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, ch_t> &&          \
				 !::fast_io::details::pack_starts_with_io_coordinate_v<Args...> &&                               \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)                             \
	FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>      \
	fn_name(Dev &&dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS                                               \
	{                                                                                                            \
		return details::pprint_annotated<Literal>(                                                               \
			grammar_tag{}, static_cast<Dev &&>(dev), ::fast_io::mnp::dev_cur(0), static_cast<Args &&>(args)...); \
	}                                                                                                            \
	template <basic_fixed_string Literal, typename Dev, typename... Args>                                        \
		requires(::fast_io::async::details::has_async_intent<Dev, Args...> &&                                    \
				 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, ch_t> &&          \
				 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)                              \
	inline ::fast_io::async::task<::fast_io::intfpos_t> fn_name(Dev &&, Args &&...)                              \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: two-argument (offset, seekdir) positioning is removed; pass a single-argument anchor or omit it to default to mnp::dev_cur(0).");

FAST_IO_FMT_ASYNC_DEFINE_PPRINT_PRIMARY(pprint, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(wpprint, wchar_t, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(u8pprint, char8_t, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(u16pprint, char16_t, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(u32pprint, char32_t, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_PRIMARY(pprintf, printf_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(wpprintf, wchar_t, printf_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(u8pprintf, char8_t, printf_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(u16pprintf, char16_t, printf_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED(u32pprintf, char32_t, printf_fmt_t)

#undef FAST_IO_FMT_ASYNC_DEFINE_PPRINT_TYPED
#undef FAST_IO_FMT_ASYNC_DEFINE_PPRINT_PRIMARY

// ---- Bounded Region (`R`) Quadrants (1, 0) & (1, 1): Async & Async×Parallel `rprint`/`rprintf` ----

#define FAST_IO_FMT_ASYNC_DEFINE_RPRINT_PRIMARY(fn_name, grammar_tag)                                                                                                                                         \
	template <basic_fixed_string Literal, typename Reg, ::fast_io::region_coordinate Pos, typename... Args>                                                                                                   \
		requires(details::annotated_region_format<Literal, grammar_tag, Reg, Args...> &&                                                                                                                      \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Pos, Args...>)                                                                                                                     \
	FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                          \
	fn_name(Reg &&reg, Pos pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                   \
	{                                                                                                                                                                                                         \
		return details::rprint_annotated<Literal>(                                                                                                                                                            \
			grammar_tag{}, static_cast<Reg &&>(reg), pos, static_cast<Args &&>(args)...);                                                                                                                     \
	}                                                                                                                                                                                                         \
	template <basic_fixed_string Literal, typename Reg, typename... Args>                                                                                                                                     \
		requires(::fast_io::async::details::has_async_intent<Reg, Args...> &&                                                                                                                                 \
				 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Args...>)                                                                                                                           \
	inline ::fast_io::async::task<::std::size_t> fn_name(Reg &&, Args &&...)                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: two-argument (offset, seekdir) positioning is removed; pass a single-argument region_coordinate (mnp::beg(off), mnp::end(off), or fpos)."); \
	template <basic_fixed_string Literal, typename Reg, typename Pos, typename... Args>                                                                                                                       \
		requires(::fast_io::async::details::has_async_intent<Reg, Pos, Args...> &&                                                                                                                            \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Pos, Args...> &&                                                                                                                   \
				 ::fast_io::positioned_coordinate<Pos> && !::fast_io::region_coordinate<Pos>)                                                                                                                 \
	inline ::fast_io::async::task<::std::size_t> fn_name(Reg &&, Pos &&, Args &&...)                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: mnp::dev_cur (and runtime-cur/out-of-range region coordinates) are forbidden on bounded regions (R); use mnp::beg(off) or mnp::end(off)."); \
	template <basic_fixed_string Literal, typename Reg, ::fast_io::task_cur_coordinate Pos, typename... Args>                                                                                                 \
		requires(::fast_io::async::details::has_async_intent<Reg, Pos, Args...> &&                                                                                                                            \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Pos, Args...>)                                                                                                                     \
	inline ::fast_io::async::task<::std::size_t> fn_name(Reg &&, Pos &&, Args &&...)                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: mnp::task_cur cannot be the initial anchor on a bounded region (R); start with mnp::beg(off) or mnp::end(off).");                           \
	template <basic_fixed_string Literal, typename Reg, typename... Args>                                                                                                                                     \
		requires(::fast_io::async::details::has_async_intent<Reg, Args...> &&                                                                                                                                 \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Args...> &&                                                                                                                        \
				 !::fast_io::details::pack_starts_with_io_coordinate_v<Args...>)                                                                                                                              \
	inline ::fast_io::async::task<::std::size_t> fn_name(Reg &&, Args &&...)                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: bounded region formatted output requires a mandatory leading region_coordinate (mnp::beg(off), mnp::end(off), or fpos) immediately after the region.");

#define FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(fn_name, ch_t, grammar_tag)                                                                                                                                     \
	template <basic_fixed_string Literal, typename Reg, ::fast_io::region_coordinate Pos, typename... Args>                                                                                                   \
		requires(details::annotated_region_format<Literal, grammar_tag, Reg, Args...> &&                                                                                                                      \
				 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, ch_t> &&                                                                                                       \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Pos, Args...>)                                                                                                                     \
	FAST_IO_FMT_GCC_PRIMARY_FACADE_INLINE [[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                          \
	fn_name(Reg &&reg, Pos pos, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                   \
	{                                                                                                                                                                                                         \
		return details::rprint_annotated<Literal>(                                                                                                                                                            \
			grammar_tag{}, static_cast<Reg &&>(reg), pos, static_cast<Args &&>(args)...);                                                                                                                     \
	}                                                                                                                                                                                                         \
	template <basic_fixed_string Literal, typename Reg, typename... Args>                                                                                                                                     \
		requires(::fast_io::async::details::has_async_intent<Reg, Args...> &&                                                                                                                                 \
				 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, ch_t> &&                                                                                                       \
				 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Args...>)                                                                                                                           \
	inline ::fast_io::async::task<::std::size_t> fn_name(Reg &&, Args &&...)                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: two-argument (offset, seekdir) positioning is removed; pass a single-argument region_coordinate (mnp::beg(off), mnp::end(off), or fpos)."); \
	template <basic_fixed_string Literal, typename Reg, typename Pos, typename... Args>                                                                                                                       \
		requires(::fast_io::async::details::has_async_intent<Reg, Pos, Args...> &&                                                                                                                            \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Pos, Args...> &&                                                                                                                   \
				 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, ch_t> &&                                                                                                       \
				 ::fast_io::positioned_coordinate<Pos> && !::fast_io::region_coordinate<Pos>)                                                                                                                 \
	inline ::fast_io::async::task<::std::size_t> fn_name(Reg &&, Pos &&, Args &&...)                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: mnp::dev_cur (and runtime-cur/out-of-range region coordinates) are forbidden on bounded regions (R); use mnp::beg(off) or mnp::end(off)."); \
	template <basic_fixed_string Literal, typename Reg, ::fast_io::task_cur_coordinate Pos, typename... Args>                                                                                                 \
		requires(::fast_io::async::details::has_async_intent<Reg, Pos, Args...> &&                                                                                                                            \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Pos, Args...> &&                                                                                                                   \
				 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, ch_t>)                                                                                                         \
	inline ::fast_io::async::task<::std::size_t> fn_name(Reg &&, Pos &&, Args &&...)                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: mnp::task_cur cannot be the initial anchor on a bounded region (R); start with mnp::beg(off) or mnp::end(off).");                           \
	template <basic_fixed_string Literal, typename Reg, typename... Args>                                                                                                                                     \
		requires(::fast_io::async::details::has_async_intent<Reg, Args...> &&                                                                                                                                 \
				 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Reg, Args...> &&                                                                                                                        \
				 ::std::same_as<typename ::std::remove_cvref_t<decltype(Literal)>::value_type, ch_t> &&                                                                                                       \
				 !::fast_io::details::pack_starts_with_io_coordinate_v<Args...>)                                                                                                                              \
	inline ::fast_io::async::task<::std::size_t> fn_name(Reg &&, Args &&...)                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::fmt::" #fn_name " error: bounded region formatted output requires a mandatory leading region_coordinate (mnp::beg(off), mnp::end(off), or fpos) immediately after the region.");

FAST_IO_FMT_ASYNC_DEFINE_RPRINT_PRIMARY(rprint, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(wrprint, wchar_t, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(u8rprint, char8_t, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(u16rprint, char16_t, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(u32rprint, char32_t, brace_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_PRIMARY(rprintf, printf_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(wrprintf, wchar_t, printf_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(u8rprintf, char8_t, printf_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(u16rprintf, char16_t, printf_fmt_t)
FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED(u32rprintf, char32_t, printf_fmt_t)

#undef FAST_IO_FMT_ASYNC_DEFINE_RPRINT_TYPED
#undef FAST_IO_FMT_ASYNC_DEFINE_RPRINT_PRIMARY
