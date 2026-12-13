#pragma once

/*
 * ============================================================================
 * COROUTINE TASK SCHEDULING (`fast_io::parallel`) & QUADRANT (1, 1) ASYNC × PARALLEL `fast_io::io`
 * ============================================================================
 *
 * Orthogonality of Execution Dimensions:
 *   - `mnp::async(x)` governs caller non-occupation (returns coroutine/awaitable without blocking the
 *     `SINGLE_ISSUER` I/O ring or caller coroutine).
 *   - `mnp::parallel*(x)` governs multi-threaded work-stealing / static / affinity / NUMA partitioning.
 *   - When BOTH `mnp::async` and `mnp::parallel*` intents are present (`has_async_intent && has_parallel_intent`),
 *     `fast_io::io` dispatches here (`Quadrant (1, 1)`), offloading multi-threaded execution via
 *     the issuer work queue and coupling seamlessly with `io_uring` / `IoRing` / `IOCP` / `kqueue`!
 */

namespace fast_io::details::scheduler_impl
{

inline void resume_coroutine_task_leaf(void *raw_addr, ::std::size_t) noexcept
{
	::std::coroutine_handle<>::from_address(raw_addr).resume();
}

template <::fast_io::parallel::work_stealing_scheduler S>
struct schedule_on_awaiter
{
	S *sched{};
	::std::size_t target_node{static_cast<::std::size_t>(-1)};

	constexpr bool await_ready() const noexcept
	{
		return sched == nullptr || ::fast_io::operations::scheduler_is_single_threaded(*sched);
	}

	void await_suspend(::std::coroutine_handle<> handle) noexcept
	{
		if (target_node == static_cast<::std::size_t>(-1))
		{
			::fast_io::operations::schedule_task(*sched, resume_coroutine_task_leaf, handle.address());
		}
		else
		{
			::fast_io::operations::schedule_task_on_node(*sched, target_node, resume_coroutine_task_leaf, handle.address());
		}
	}

	constexpr void await_resume() const noexcept
	{
	}
};

} // namespace fast_io::details::scheduler_impl

namespace fast_io::async::details
{

template <typename ComputeFn>
struct issuer_safe_parallel_awaiter : work_request
{
	ComputeFn compute;
	bool skip_suspend{};

	explicit issuer_safe_parallel_awaiter(ComputeFn &&fn, bool run_inline_immediately = false) noexcept
		: compute(::std::move(fn)), skip_suspend(run_inline_immediately)
	{
		this->execute = [](work_request &req) noexcept {
			static_cast<issuer_safe_parallel_awaiter &>(req).compute();
		};
	}

	constexpr bool await_ready() const noexcept
	{
		return skip_suspend;
	}

	bool await_suspend(::std::coroutine_handle<> handle) noexcept
	{
#if defined(FAST_IO_ASYNC_POSIX) || defined(FAST_IO_ASYNC_NT) || defined(FAST_IO_ASYNC_WIN9X)
		enable_platform();
#endif
		this->continuation = handle;
		if (current_loop != nullptr &&
			current_loop->standalone_root != handle &&
			current_loop->submit_work != nullptr)
		{
			if (current_loop->submit_work(current_loop->context, *this))
			{
				return true;
			}
		}
		compute();
		return false;
	}

	void await_resume() noexcept
	{
		if (skip_suspend)
		{
			compute();
		}
	}
};

// Dispatch one callable through the active issuer. The parallel I/O driver chooses
// when to execute inline and the callable chooses the scheduler for its shards.
template <typename ComputeFn>
[[nodiscard]] inline auto submit_compute(ComputeFn &&fn, bool run_inline) noexcept
{
	return issuer_safe_parallel_awaiter<::std::remove_cvref_t<ComputeFn>>{::std::forward<ComputeFn>(fn), run_inline};
}
} // namespace fast_io::async::details

namespace fast_io::parallel
{

/**
 * @brief Transfers execution of the current C++20 coroutine onto a `work_stealing_scheduler` Chase-Lev deque.
 */
template <work_stealing_scheduler S>
[[nodiscard]] inline constexpr ::fast_io::details::scheduler_impl::schedule_on_awaiter<S> schedule_on(S &sched) noexcept
{
	return {__builtin_addressof(sched), static_cast<::std::size_t>(-1)};
}

[[nodiscard]] inline ::fast_io::details::scheduler_impl::schedule_on_awaiter<work_stealing_pool>
schedule_on() noexcept
{
	return schedule_on(global_scheduler());
}

/**
 * @brief Transfers execution of the current C++20 coroutine onto a worker bound to `numa_node`.
 */
template <work_stealing_scheduler S>
[[nodiscard]] inline constexpr ::fast_io::details::scheduler_impl::schedule_on_awaiter<S>
schedule_on_node(S &sched, ::std::size_t numa_node) noexcept
{
	return {__builtin_addressof(sched), numa_node};
}

/**
 * @brief Bulk-resumes `count` suspended `std::coroutine_handle<>` continuations across `sched`!
 */
template <work_stealing_scheduler S>
inline void schedule_coroutines_batch(S &sched, ::std::coroutine_handle<> const *handles, ::std::size_t count) noexcept
{
	if (count == 0u)
	{
		return;
	}
	static constexpr ::std::size_t stack_batch{512u};
	void *addrs[stack_batch];
	for (::std::size_t base{}; base < count; base += stack_batch)
	{
		::std::size_t const chunk{(count - base < stack_batch) ? (count - base) : stack_batch};
		for (::std::size_t i{}; i != chunk; ++i)
		{
			addrs[i] = handles[base + i].address();
		}
		::fast_io::operations::schedule_coroutine_batch(
			sched, ::fast_io::details::scheduler_impl::resume_coroutine_task_leaf, addrs, chunk);
	}
}

} // namespace fast_io::parallel

namespace fast_io
{

namespace details::parallel_async_io_kernels
{

template <typename Ret, ::fast_io::parallel::scheduler S, typename Fn>
inline ::fast_io::async::task<Ret>
run_offloaded_parallel(S sched, Fn fn, bool force_inline = false) FAST_IO_ASYNC_THROWS
{
	bool const inline_fast{force_inline || ::fast_io::operations::scheduler_is_single_threaded(sched)};
	if (inline_fast)
	{
		if constexpr (::std::is_void_v<Ret>)
		{
			fn();
			co_return;
		}
		else
		{
			co_return fn();
		}
	}
	::fast_io::details::parallel_error_latch err_latch{};
	if constexpr (::std::is_void_v<Ret>)
	{
		co_await ::fast_io::async::details::submit_compute(
			[&]() noexcept {
				err_latch.invoke_guarded([&]() FAST_IO_HERBCEPTIONS_THROWS { fn(); });
			},
			false);
		err_latch.rethrow_if_failed();
		co_return;
	}
	else
	{
		Ret result{};
		co_await ::fast_io::async::details::submit_compute(
			[&]() noexcept {
				err_latch.invoke_guarded([&]() FAST_IO_HERBCEPTIONS_THROWS { result = fn(); });
			},
			false);
		err_latch.rethrow_if_failed();
		co_return result;
	}
}

template <typename T>
[[nodiscard]] inline constexpr auto capture_endpoint(T &&v) noexcept(
	noexcept(::fast_io::async::details::make_capture(static_cast<T &&>(v))))
{
	return ::fast_io::async::details::make_capture(static_cast<T &&>(v));
}

template <typename T>
[[nodiscard]] inline constexpr decltype(auto) uncapture_endpoint(T &v) noexcept
{
	return v.forward();
}

template <typename T>
[[nodiscard]] inline constexpr decltype(auto) uncapture_lvalue(T &v) noexcept
{
	return v.get();
}

template <typename RawDev, typename S>
[[nodiscard]] inline constexpr auto make_parallel_hint_ref(S &sched, ::fast_io::parallel::io_options const &opts,
														   RawDev &dev) noexcept
{
	return ::fast_io::manipulators::basic_parallel_hint<S *, RawDev &>{__builtin_addressof(sched), dev, opts};
}

// =========================================================================
// Issue-Time Print Argument Freezing & Producer Capture (with Descriptor Passthrough)
// =========================================================================

template <typename T, bool TriviallyRelocatable = ::std::is_trivially_copyable_v<T>>
struct coro_relocatable_box
{
	T val;

	template <typename... U>
		requires ::std::constructible_from<T, U...>
	inline explicit constexpr coro_relocatable_box(U &&...u) noexcept(::std::is_nothrow_constructible_v<T, U...>)
		: val(static_cast<U &&>(u)...)
	{}

	[[nodiscard]] inline constexpr T &get() noexcept
	{
		return val;
	}
	[[nodiscard]] inline constexpr T const &get() const noexcept
	{
		return val;
	}
};

template <typename T>
struct coro_relocatable_box<T, false>
{
	using alloc_t = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, T>;
	T *ptr{};

	coro_relocatable_box() noexcept = default;

	template <typename U>
		requires(!::std::same_as<::std::remove_cvref_t<U>, coro_relocatable_box> &&
				 ::std::constructible_from<T, U>)
	inline explicit coro_relocatable_box(U &&u)
	{
		ptr = alloc_t::allocate(1u);
		::new (static_cast<void *>(ptr)) T(static_cast<U &&>(u));
	}

	coro_relocatable_box(coro_relocatable_box const &) = delete;
	coro_relocatable_box &operator=(coro_relocatable_box const &) = delete;

	inline constexpr coro_relocatable_box(coro_relocatable_box &&other) noexcept : ptr(other.ptr)
	{
		other.ptr = nullptr;
	}

	inline constexpr coro_relocatable_box &operator=(coro_relocatable_box &&other) noexcept
	{
		if (this != __builtin_addressof(other))
		{
			if (ptr != nullptr)
			{
				ptr->~T();
				if constexpr (alloc_t::has_deallocate)
				{
					alloc_t::deallocate(ptr);
				}
				else
				{
					alloc_t::deallocate_n(ptr, 1u);
				}
			}
			ptr = other.ptr;
			other.ptr = nullptr;
		}
		return *this;
	}

	inline ~coro_relocatable_box() noexcept
	{
		if (ptr != nullptr)
		{
			ptr->~T();
			if constexpr (alloc_t::has_deallocate)
			{
				alloc_t::deallocate(ptr);
			}
			else
			{
				alloc_t::deallocate_n(ptr, 1u);
			}
		}
	}

	[[nodiscard]] inline constexpr T &get() noexcept
	{
		return *ptr;
	}
	[[nodiscard]] inline constexpr T const &get() const noexcept
	{
		return *ptr;
	}
};

template <::std::integral Char>
struct frozen_print_arg
{
	::fast_io::async::details::print_record<Char> record{};
};

template <::std::integral Char, typename Capture>
struct captured_async_producer_arg
{
	coro_relocatable_box<Capture> capture;
	::fast_io::async::details::print_record<Char> scratch{};
};

template <typename SchedBind, typename Inner>
struct preserved_parallel_print_arg
{
	[[no_unique_address]] SchedBind sched_bind{};
	Inner inner;
	::fast_io::parallel::io_options options{};
};

template <typename... Caps>
struct preserved_pack_print_arg
{
	static inline constexpr ::std::size_t size{sizeof...(Caps)};
	::fast_io::containers::tuple<Caps...> items;
};

template <typename Cap1, typename Cap2>
struct preserved_cond_print_arg
{
	bool pred{};
	Cap1 t1;
	Cap2 t2;
};

template <typename T>
consteval bool is_direct_parallel_print_payload() noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::details::is_parallel_descriptor_v<clean_t> ||
				  ::fast_io::region_sequence_source<clean_t> ||
				  ::fast_io::details::parallel_io_kernels::is_raw_bytes_span_v<clean_t> ||
				  ::fast_io::contiguous_input_region<clean_t>)
	{
		return true;
	}
#ifndef FAST_IO_DISABLE_CODECVT
	else if constexpr (::fast_io::details::parallel_io_kernels::is_code_cvt_manip_v<clean_t>)
	{
		return true;
	}
#endif
	else
	{
		return false;
	}
}

template <::std::integral DefaultChar, typename T>
[[nodiscard]] inline auto capture_coro_print_arg(T &&arg) FAST_IO_ASYNC_THROWS
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::details::is_parallel_hint_v<clean_t>)
	{
		auto captured_inner{capture_coro_print_arg<DefaultChar>(static_cast<T &&>(arg).get())};
		using sched_bind_t = typename clean_t::scheduler_binding_type;
		using inner_cap_t = decltype(captured_inner);
		return preserved_parallel_print_arg<sched_bind_t, inner_cap_t>{
			arg.sched_bind, ::std::move(captured_inner), arg.options};
	}
	else if constexpr (::fast_io::async::annotated_operand<clean_t>)
	{
		using val_t = ::fast_io::async::details::unannotated_t<T>;
		if constexpr (::fast_io::async::async_print_producer<DefaultChar, val_t>)
		{
			auto cap{async_print_capture_define(
				::fast_io::io_reserve_type<DefaultChar, ::std::remove_cvref_t<val_t>>,
				::fast_io::async::details::value_operand(static_cast<T &&>(arg)))};
			using cap_t = decltype(cap);
			return captured_async_producer_arg<DefaultChar, cap_t>{coro_relocatable_box<cap_t>{::std::move(cap)}, {}};
		}
		else
		{
			return capture_coro_print_arg<DefaultChar>(
				::fast_io::async::details::value_operand(static_cast<T &&>(arg)));
		}
	}
	else if constexpr (is_direct_parallel_print_payload<clean_t>())
	{
		return capture_endpoint(static_cast<T &&>(arg));
	}
	else if constexpr (::fast_io::details::parallel_io_kernels::is_pack_t_v<clean_t> &&
					   (::fast_io::details::contains_parallel_intent<clean_t>() ||
						::fast_io::async::details::contains_annotation<clean_t>()))
	{
		return [&]<::std::size_t... I>(::std::index_sequence<I...>) FAST_IO_ASYNC_THROWS {
			return preserved_pack_print_arg<decltype(capture_coro_print_arg<DefaultChar>(
				::fast_io::containers::get<I>(static_cast<T &&>(arg).storage)))...>{
				{capture_coro_print_arg<DefaultChar>(
					::fast_io::containers::get<I>(static_cast<T &&>(arg).storage))...}};
		}(::std::make_index_sequence<clean_t::size>{});
	}
	else if constexpr (::fast_io::details::parallel_io_kernels::is_condition_t_v<clean_t> &&
					   (::fast_io::details::contains_parallel_intent<clean_t>() ||
						::fast_io::async::details::contains_annotation<clean_t>()))
	{
		auto c1{capture_coro_print_arg<DefaultChar>(static_cast<T &&>(arg).t1)};
		auto c2{capture_coro_print_arg<DefaultChar>(static_cast<T &&>(arg).t2)};
		return preserved_cond_print_arg<decltype(c1), decltype(c2)>{arg.pred, ::std::move(c1), ::std::move(c2)};
	}
	else if constexpr (::fast_io::io_coordinate<clean_t> ||
					   ::fast_io::details::is_parallel_enter_marker_v<clean_t>)
	{
		return ::fast_io::async::details::make_capture(clean_t(static_cast<T &&>(arg)));
	}
	else
	{
		frozen_print_arg<DefaultChar> out{};
		::fast_io::async::details::freeze_print_record<DefaultChar>(out.record, static_cast<T &&>(arg));
		return out;
	}
}

template <::std::integral DefaultChar, typename Cap>
[[nodiscard]] inline decltype(auto) uncapture_coro_print_arg(Cap &cap) FAST_IO_HERBCEPTIONS_THROWS
{
	using clean_cap = ::std::remove_cvref_t<Cap>;
	if constexpr (::std::same_as<clean_cap, frozen_print_arg<DefaultChar>>)
	{
		return ::fast_io::containers::basic_string_view<DefaultChar>{
			cap.record.begin(), static_cast<::std::size_t>(cap.record.end() - cap.record.begin())};
	}
	else if constexpr (requires { cap.capture; cap.scratch; })
	{
		using cap_obj_t = ::std::remove_cvref_t<decltype(cap.capture.get())>;
		::fast_io::async::details::print_cursor_type<DefaultChar, cap_obj_t> cursor{};
		typename ::fast_io::async::details::print_record<DefaultChar>::base tmp_buf;
		for (;;)
		{
			DefaultChar chunk[256];
			auto step{async_print_step_define(
				::fast_io::io_reserve_type<DefaultChar, cap_obj_t>, cursor, cap.capture.get(), chunk, chunk + 256u)};
			if (step.iter != chunk)
			{
				auto ref{::fast_io::operations::output_stream_ref(tmp_buf)};
				::fast_io::operations::decay::write_all_decay(ref, chunk, step.iter);
			}
			if (step.done)
			{
				break;
			}
		}
		cap.scratch.adopt(tmp_buf);
		return ::fast_io::containers::basic_string_view<DefaultChar>{
			cap.scratch.begin(), static_cast<::std::size_t>(cap.scratch.end() - cap.scratch.begin())};
	}
	else if constexpr (requires { cap.sched_bind; cap.inner; cap.options; })
	{
		decltype(auto) inner_val{uncapture_coro_print_arg<DefaultChar>(cap.inner)};
		using sched_bind_t = ::std::remove_cvref_t<decltype(cap.sched_bind)>;
		using val_t = decltype(inner_val);
		return ::fast_io::manipulators::basic_parallel_hint<sched_bind_t, val_t>{
			cap.sched_bind, static_cast<val_t>(inner_val), cap.options};
	}
	else if constexpr (requires { cap.items; })
	{
		return [&]<::std::size_t... I>(::std::index_sequence<I...>) FAST_IO_HERBCEPTIONS_THROWS {
			return ::fast_io::manipulators::pack(
				uncapture_coro_print_arg<DefaultChar>(::fast_io::containers::get<I>(cap.items))...);
		}(::std::make_index_sequence<clean_cap::size>{});
	}
	else if constexpr (requires { cap.pred; cap.t1; cap.t2; })
	{
		decltype(auto) u1{uncapture_coro_print_arg<DefaultChar>(cap.t1)};
		decltype(auto) u2{uncapture_coro_print_arg<DefaultChar>(cap.t2)};
		return ::fast_io::manipulators::cond(
			cap.pred, static_cast<decltype(u1)>(u1), static_cast<decltype(u2)>(u2));
	}
	else
	{
		return uncapture_endpoint(cap);
	}
}

// =========================================================================
// Issue-Time Scan Target Binding & Consumer Support
// =========================================================================

template <::std::integral Char, typename Binding>
struct captured_async_consumer_arg
{
	coro_relocatable_box<Binding> binding;
};

template <typename SchedBind, typename Inner>
struct preserved_parallel_scan_arg
{
	[[no_unique_address]] SchedBind sched_bind{};
	Inner inner;
	::fast_io::parallel::io_options options{};
};

template <::std::integral DefaultChar, typename Cap>
consteval bool is_captured_async_consumer_v() noexcept
{
	using clean_cap = ::std::remove_cvref_t<Cap>;
	if constexpr (requires { typename clean_cap::binding_tag; })
	{
		return true;
	}
	else if constexpr (requires(clean_cap &c) { c.inner; c.sched_bind; c.options; })
	{
		return is_captured_async_consumer_v<DefaultChar, decltype(::std::declval<clean_cap &>().inner)>();
	}
	else
	{
		return false;
	}
}

template <::std::integral DefaultChar, typename Binding>
struct tagged_captured_async_consumer_arg : captured_async_consumer_arg<DefaultChar, Binding>
{
	using binding_tag = void;
	using char_type = DefaultChar;
};

template <::std::integral DefaultChar, typename T>
[[nodiscard]] inline auto capture_coro_scan_arg(T &&arg) FAST_IO_ASYNC_THROWS
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (::fast_io::details::is_parallel_hint_v<clean_t>)
	{
		auto captured_inner{capture_coro_scan_arg<DefaultChar>(static_cast<T &&>(arg).get())};
		using sched_bind_t = typename clean_t::scheduler_binding_type;
		using inner_cap_t = decltype(captured_inner);
		return preserved_parallel_scan_arg<sched_bind_t, inner_cap_t>{
			arg.sched_bind, ::std::move(captured_inner), arg.options};
	}
	else if constexpr (::fast_io::async::annotated_operand<clean_t>)
	{
		using val_t = ::fast_io::async::details::unannotated_t<T>;
		if constexpr (::fast_io::async::async_scan_consumer<DefaultChar, val_t>)
		{
			auto binding{async_scan_bind_define(
				::fast_io::io_reserve_type<DefaultChar, ::std::remove_cvref_t<val_t>>,
				::fast_io::async::details::value_operand(static_cast<T &&>(arg)))};
			using bind_t = decltype(binding);
			return tagged_captured_async_consumer_arg<DefaultChar, bind_t>{{coro_relocatable_box<bind_t>{::std::move(binding)}}};
		}
		else
		{
			return capture_coro_scan_arg<DefaultChar>(
				::fast_io::async::details::value_operand(static_cast<T &&>(arg)));
		}
	}
	else if constexpr (::fast_io::io_coordinate<clean_t> ||
					   ::fast_io::details::is_parallel_enter_marker_v<clean_t>)
	{
		return ::fast_io::async::details::make_capture(clean_t(static_cast<T &&>(arg)));
	}
	else
	{
		return capture_endpoint(static_cast<T &&>(arg));
	}
}

template <typename Cap>
[[nodiscard]] inline decltype(auto) uncapture_coro_scan_arg(Cap &cap) noexcept
{
	if constexpr (requires { cap.sched_bind; cap.inner; cap.options; })
	{
		decltype(auto) inner_val{uncapture_coro_scan_arg(cap.inner)};
		using sched_bind_t = ::std::remove_cvref_t<decltype(cap.sched_bind)>;
		using val_t = decltype(inner_val);
		return ::fast_io::manipulators::basic_parallel_hint<sched_bind_t, val_t>{
			cap.sched_bind, static_cast<val_t>(inner_val), cap.options};
	}
	else
	{
		return uncapture_endpoint(cap);
	}
}

template <::fast_io::details::transmit_endpoint_model EndpointM, ::std::integral DefaultChar,
		  typename RawIn, typename OffsetState, typename ConsumerCap>
inline void consume_bound_async_scan_item_state(
	RawIn &in, OffsetState &cur_state, ConsumerCap &cap) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (requires { cap.inner; cap.sched_bind; cap.options; })
	{
		consume_bound_async_scan_item_state<EndpointM, DefaultChar>(in, cur_state, cap.inner);
	}
	else
	{
		using model_t = ::fast_io::details::transmit_endpoint_model;
		auto &bound{cap.binding.get()};
		using bind_t = ::std::remove_cvref_t<decltype(bound)>;
		::fast_io::async::details::scan_cursor_type<DefaultChar, bind_t> state{};
		if constexpr (EndpointM == model_t::stream)
		{
			decltype(auto) inref{::fast_io::operations::input_stream_ref(in)};
			using inref_t = ::std::remove_cvref_t<decltype(inref)>;
			if constexpr (requires(inref_t &r) {
							  ibuffer_curr(r);
							  ibuffer_end(r);
							  ibuffer_underflow(r);
							  ibuffer_set_curr(r, ibuffer_curr(r));
						  })
			{
				for (;;)
				{
					auto *first{ibuffer_curr(inref)};
					auto *last{ibuffer_end(inref)};
					bool eof{false};
					if (first == last)
					{
						eof = !ibuffer_underflow(inref);
						first = ibuffer_curr(inref);
						last = ibuffer_end(inref);
					}
					if constexpr (sizeof(*first) == sizeof(DefaultChar))
					{
						auto const *cf{reinterpret_cast<DefaultChar const *>(first)};
						auto const *cl{reinterpret_cast<DefaultChar const *>(last)};
						auto res{::fast_io::async::details::advance_bound_scan<DefaultChar>(
							state, bound, cf, cl, eof)};
						::std::size_t const used_units{static_cast<::std::size_t>(res.iter - cf)};
						ibuffer_set_curr(inref, first + used_units);
						if (res.code == ::fast_io::parse_code::ok)
						{
							async_scan_commit_define(
								::fast_io::io_reserve_type<DefaultChar, bind_t>, state, bound);
							return;
						}
						if (res.code != ::fast_io::parse_code::partial)
						{
							::fast_io::details::raise_scan_error(res.code);
						}
						if (eof)
						{
							::fast_io::details::raise_scan_error(::fast_io::parse_code::end_of_file);
						}
					}
					else
					{
						::fast_io::details::raise_region_invalid();
					}
				}
			}
			else
			{
				constexpr ::std::size_t cap_chars{4096u / sizeof(DefaultChar) ? (4096u / sizeof(DefaultChar)) : 1u};
				DefaultChar buf[cap_chars];
				::std::size_t fill_n{};
				bool eof{false};
				for (;;)
				{
					if (!eof && fill_n < cap_chars)
					{
						::std::byte unit_buf[sizeof(DefaultChar)]{};
						::std::byte *const got_end{::fast_io::operations::decay::read_some_bytes_decay(
							inref, unit_buf, unit_buf + sizeof(DefaultChar))};
						if (static_cast<::std::size_t>(got_end - unit_buf) == sizeof(DefaultChar))
						{
							__builtin_memcpy(buf + fill_n, unit_buf, sizeof(DefaultChar));
							++fill_n;
						}
						else if (got_end == unit_buf)
						{
							eof = true;
						}
						else
						{
							::fast_io::details::raise_scan_error(::fast_io::parse_code::invalid);
						}
					}
					auto res{::fast_io::async::details::advance_bound_scan<DefaultChar>(
						state, bound, buf, buf + fill_n, eof)};
					::std::size_t const used{static_cast<::std::size_t>(res.iter - buf)};
					if (used != 0u)
					{
						::std::size_t const rem{fill_n - used};
						if (rem != 0u)
						{
							__builtin_memmove(buf, buf + used, rem * sizeof(DefaultChar));
						}
						fill_n = rem;
					}
					if (res.code == ::fast_io::parse_code::ok)
					{
						async_scan_commit_define(
							::fast_io::io_reserve_type<DefaultChar, bind_t>, state, bound);
						return;
					}
					if (res.code != ::fast_io::parse_code::partial)
					{
						::fast_io::details::raise_scan_error(res.code);
					}
					if (eof || fill_n == cap_chars)
					{
						::fast_io::details::raise_scan_error(
							eof ? ::fast_io::parse_code::end_of_file : ::fast_io::parse_code::invalid);
					}
				}
			}
		}
		else if constexpr (EndpointM == model_t::region)
		{
			constexpr ::std::size_t win_bytes{4096u};
			::std::byte buf[win_bytes];
			::std::size_t buf_curr{};
			::std::size_t buf_end{};
			::std::size_t next_fetch_off{cur_state};
			::std::size_t const rsize{region_size_define(in)};
			if (cur_state > rsize) [[unlikely]]
			{
				::fast_io::details::raise_region_overflow();
			}
			bool eof{false};
			auto refill = [&]() FAST_IO_HERBCEPTIONS_THROWS -> bool {
				if (buf_curr < buf_end)
				{
					return true;
				}
				if (eof)
				{
					return false;
				}
				buf_curr = 0u;
				buf_end = 0u;
				::std::size_t const avail{next_fetch_off < rsize ? (rsize - next_fetch_off) : 0u};
				if (avail == 0u)
				{
					eof = true;
					return false;
				}
				::std::size_t const want{win_bytes < avail ? win_bytes : avail};
				::std::byte *const end_p{::fast_io::operations::rread_some_bytes(
					in, ::fast_io::mnp::beg(next_fetch_off), buf, buf + want)};
				::std::size_t const got{static_cast<::std::size_t>(end_p - buf)};
				next_fetch_off += got;
				buf_end = got;
				eof = (got == 0u);
				return !eof;
			};
			for (;;)
			{
				if (!eof && buf_curr == buf_end)
				{
					(void)refill();
				}
				::std::size_t const avail_bytes{buf_end - buf_curr};
				::std::size_t const avail_units{avail_bytes / sizeof(DefaultChar)};
				auto const *const first{reinterpret_cast<DefaultChar const *>(buf + buf_curr)};
				auto const *const last{first + avail_units};
				auto res{::fast_io::async::details::advance_bound_scan<DefaultChar>(
					state, bound, first, last, eof && avail_units == 0u)};
				::std::size_t const used_b{static_cast<::std::size_t>(res.iter - first) * sizeof(DefaultChar)};
				buf_curr += used_b;
				cur_state += used_b;
				if (res.code == ::fast_io::parse_code::ok)
				{
					async_scan_commit_define(
						::fast_io::io_reserve_type<DefaultChar, bind_t>, state, bound);
					return;
				}
				if (res.code == ::fast_io::parse_code::partial && !(eof && avail_units == 0u))
				{
					::std::size_t const rem{buf_end - buf_curr};
					if (rem != 0u && buf_curr != 0u)
					{
						__builtin_memmove(buf, buf + buf_curr, rem);
					}
					buf_curr = 0u;
					buf_end = rem;
					if (rem < win_bytes && !eof)
					{
						::std::size_t want{win_bytes - rem};
						::std::size_t const avail{next_fetch_off < rsize ? (rsize - next_fetch_off) : 0u};
						if (want > avail)
						{
							want = avail;
						}
						if (want == 0u)
						{
							eof = true;
							continue;
						}
						::std::byte *const end_p{::fast_io::operations::rread_some_bytes(
							in, ::fast_io::mnp::beg(next_fetch_off), buf + rem, buf + rem + want)};
						::std::size_t const got{static_cast<::std::size_t>(end_p - (buf + rem))};
						next_fetch_off += got;
						buf_end = rem + got;
						if (got == 0u)
						{
							eof = true;
						}
					}
					continue;
				}
				::fast_io::details::raise_scan_error(
					res.code == ::fast_io::parse_code::partial ? ::fast_io::parse_code::invalid : res.code);
			}
		}
		else
		{
			constexpr ::std::size_t win_bytes{4096u};
			::std::byte buf[win_bytes];
			::std::size_t buf_curr{};
			::std::size_t buf_end{};
			::fast_io::intfpos_t next_fetch_off{cur_state.off};
			::fast_io::seekdir const sdir{cur_state.sdir};
			bool eof{false};
			auto refill = [&]() FAST_IO_HERBCEPTIONS_THROWS -> bool {
				if (buf_curr < buf_end)
				{
					return true;
				}
				if (eof)
				{
					return false;
				}
				buf_curr = 0u;
				buf_end = 0u;
				::std::byte *const end_p{::fast_io::operations::pread_some_bytes(
					in, ::fast_io::fpos(next_fetch_off, sdir), buf, buf + win_bytes)};
				::std::size_t const got{static_cast<::std::size_t>(end_p - buf)};
				next_fetch_off = ::fast_io::details::positioned_offset_step_add(next_fetch_off, sdir, got);
				buf_end = got;
				eof = (got == 0u);
				return !eof;
			};
			for (;;)
			{
				if (!eof && buf_curr == buf_end)
				{
					(void)refill();
				}
				::std::size_t const avail_bytes{buf_end - buf_curr};
				::std::size_t const avail_units{avail_bytes / sizeof(DefaultChar)};
				auto const *const first{reinterpret_cast<DefaultChar const *>(buf + buf_curr)};
				auto const *const last{first + avail_units};
				auto res{::fast_io::async::details::advance_bound_scan<DefaultChar>(
					state, bound, first, last, eof && avail_units == 0u)};
				::std::size_t const used_b{static_cast<::std::size_t>(res.iter - first) * sizeof(DefaultChar)};
				buf_curr += used_b;
				cur_state.off = ::fast_io::details::positioned_offset_step_add(cur_state.off, sdir, used_b);
				if (res.code == ::fast_io::parse_code::ok)
				{
					async_scan_commit_define(
						::fast_io::io_reserve_type<DefaultChar, bind_t>, state, bound);
					return;
				}
				if (res.code == ::fast_io::parse_code::partial && !(eof && avail_units == 0u))
				{
					::std::size_t const rem{buf_end - buf_curr};
					if (rem != 0u && buf_curr != 0u)
					{
						__builtin_memmove(buf, buf + buf_curr, rem);
					}
					buf_curr = 0u;
					buf_end = rem;
					if (rem < win_bytes && !eof)
					{
						::std::size_t const want{win_bytes - rem};
						::std::byte *const end_p{::fast_io::operations::pread_some_bytes(
							in, ::fast_io::fpos(next_fetch_off, sdir), buf + rem, buf + rem + want)};
						::std::size_t const got{static_cast<::std::size_t>(end_p - (buf + rem))};
						next_fetch_off = ::fast_io::details::positioned_offset_step_add(next_fetch_off, sdir, got);
						buf_end = rem + got;
						if (got == 0u)
						{
							eof = true;
						}
					}
					continue;
				}
				::fast_io::details::raise_scan_error(
					res.code == ::fast_io::parse_code::partial ? ::fast_io::parse_code::invalid : res.code);
			}
		}
	}
}

template <::std::integral DefaultChar, ::fast_io::parallel::scheduler S, typename RawIn, typename CapArg>
inline void dispatch_single_coro_scan_item_stream(
	S &sched, RawIn &in, CapArg &cap, ::fast_io::parallel::io_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using model_t = ::fast_io::details::transmit_endpoint_model;
	::std::size_t dummy{};
	if constexpr (is_captured_async_consumer_v<DefaultChar, CapArg>())
	{
		consume_bound_async_scan_item_state<model_t::stream, DefaultChar>(in, dummy, cap);
	}
	else
	{
		(void)::fast_io::details::parallel_io_kernels::dispatch_single_parallel_scan_item<model_t::stream, DefaultChar>(
			sched, in, dummy, uncapture_coro_scan_arg(cap), opts);
	}
}

template <::std::integral DefaultChar, ::fast_io::parallel::scheduler S, typename RawIn, typename CapArg>
inline void dispatch_single_coro_scan_item_pos(
	S &sched, RawIn &in, ::fast_io::details::positioned_intfpos_pair &active, CapArg &cap,
	::fast_io::parallel::io_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using model_t = ::fast_io::details::transmit_endpoint_model;
	if constexpr (is_captured_async_consumer_v<DefaultChar, CapArg>())
	{
		consume_bound_async_scan_item_state<model_t::positioned, DefaultChar>(in, active, cap);
	}
	else if (active.sdir == ::fast_io::seekdir::beg)
	{
		active.off = static_cast<::fast_io::intfpos_t>(
			::fast_io::details::parallel_io_kernels::dispatch_single_parallel_scan_item<model_t::positioned, DefaultChar>(
				sched, in, static_cast<::fast_io::uintfpos_t>(active.off), uncapture_coro_scan_arg(cap), opts));
	}
	else
	{
		active.off = ::fast_io::io::pscan<DefaultChar>(
			in, ::fast_io::fpos(active.off, active.sdir),
			::fast_io::details::parallel_io_kernels::strip_hints(uncapture_coro_scan_arg(cap)));
	}
}

template <::std::integral DefaultChar, ::fast_io::parallel::scheduler S, typename RawIn, typename CapArg>
inline ::std::size_t dispatch_single_coro_scan_item_reg(
	S &sched, RawIn &in, ::std::size_t cur_off, CapArg &cap,
	::fast_io::parallel::io_options const &opts) FAST_IO_HERBCEPTIONS_THROWS
{
	using model_t = ::fast_io::details::transmit_endpoint_model;
	if constexpr (is_captured_async_consumer_v<DefaultChar, CapArg>())
	{
		::std::size_t next_off{cur_off};
		consume_bound_async_scan_item_state<model_t::region, DefaultChar>(in, next_off, cap);
		return next_off;
	}
	else
	{
		return ::fast_io::details::parallel_io_kernels::dispatch_single_parallel_scan_item<model_t::region, DefaultChar>(
			sched, in, cur_off, uncapture_coro_scan_arg(cap), opts);
	}
}

template <::std::integral DefaultChar, ::fast_io::parallel::scheduler S, typename RawIn, typename... SliceCaps>
inline void execute_coro_scan_slice_stream(
	S &sched, RawIn &raw_in, ::fast_io::parallel::io_options const &opts,
	SliceCaps &...slice_caps) FAST_IO_HERBCEPTIONS_THROWS
{
	using model_t = ::fast_io::details::transmit_endpoint_model;
	if constexpr (!(is_captured_async_consumer_v<DefaultChar, SliceCaps>() || ...))
	{
		::fast_io::details::parallel_io_kernels::execute_parallel_scan<model_t::stream, DefaultChar>(
			sched, raw_in, 0u, opts, uncapture_coro_scan_arg(slice_caps)...);
	}
	else
	{
		(dispatch_single_coro_scan_item_stream<DefaultChar>(sched, raw_in, slice_caps, opts), ...);
	}
}

template <::std::integral DefaultChar, ::fast_io::parallel::scheduler S, typename RawIn, typename... SliceCaps>
inline void execute_coro_scan_slice_pos(
	S &sched, RawIn &raw_in, ::fast_io::details::positioned_intfpos_pair &active,
	::fast_io::parallel::io_options const &opts, SliceCaps &...slice_caps) FAST_IO_HERBCEPTIONS_THROWS
{
	using model_t = ::fast_io::details::transmit_endpoint_model;
	if constexpr (!(is_captured_async_consumer_v<DefaultChar, SliceCaps>() || ...))
	{
		if (active.sdir == ::fast_io::seekdir::beg)
		{
			active.off = ::fast_io::details::parallel_io_kernels::execute_parallel_scan<model_t::positioned, DefaultChar>(
				sched, raw_in, static_cast<::fast_io::uintfpos_t>(active.off), opts,
				uncapture_coro_scan_arg(slice_caps)...);
		}
		else
		{
			active.off = ::fast_io::io::pscan<DefaultChar>(
				raw_in, ::fast_io::fpos(active.off, active.sdir),
				::fast_io::details::parallel_io_kernels::strip_hints(uncapture_coro_scan_arg(slice_caps))...);
		}
	}
	else
	{
		if (active.sdir == ::fast_io::seekdir::beg && !::fast_io::details::positioned_offset_valid(active.off)) [[unlikely]]
		{
			::fast_io::details::raise_region_invalid();
		}
		(dispatch_single_coro_scan_item_pos<DefaultChar>(sched, raw_in, active, slice_caps, opts), ...);
	}
}

template <::std::integral DefaultChar, ::fast_io::parallel::scheduler S, typename RawIn, typename... SliceCaps>
inline ::std::size_t execute_coro_scan_slice_reg(
	S &sched, RawIn &raw_in, ::std::size_t cur_off, ::fast_io::parallel::io_options const &opts,
	SliceCaps &...slice_caps) FAST_IO_HERBCEPTIONS_THROWS
{
	using model_t = ::fast_io::details::transmit_endpoint_model;
	if constexpr (!(is_captured_async_consumer_v<DefaultChar, SliceCaps>() || ...))
	{
		return ::fast_io::details::parallel_io_kernels::execute_parallel_scan<model_t::region, DefaultChar>(
			sched, raw_in, cur_off, opts, uncapture_coro_scan_arg(slice_caps)...);
	}
	else
	{
		if (cur_off > ::fast_io::details::parallel_io_kernels::region_any_byte_size(raw_in)) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
		((cur_off = dispatch_single_coro_scan_item_reg<DefaultChar>(sched, raw_in, cur_off, slice_caps, opts)), ...);
		return cur_off;
	}
}

template <::std::size_t Begin, ::std::size_t Len, typename Fn, typename Tup>
inline decltype(auto) invoke_coro_cap_slice(Fn &&fn, Tup &tup) FAST_IO_HERBCEPTIONS_THROWS
{
	return [&]<::std::size_t... I>(::std::index_sequence<I...>) FAST_IO_HERBCEPTIONS_THROWS -> decltype(auto) {
		return fn(::fast_io::containers::get<Begin + I>(tup)...);
	}(::std::make_index_sequence<Len>{});
}

template <::fast_io::parallel::scheduler S, typename CapIn, typename CapOut>
inline ::fast_io::async::task<::std::uintmax_t> launch_coro_transmit(
	S sched, ::fast_io::parallel::io_options opts, CapIn cap_in, CapOut cap_out) FAST_IO_ASYNC_THROWS
{
	return run_offloaded_parallel<::std::uintmax_t>(
		sched,
		[sched, opts, cap_in = ::std::move(cap_in),
		 cap_out = ::std::move(cap_out)]() mutable FAST_IO_HERBCEPTIONS_THROWS -> ::std::uintmax_t {
			return ::fast_io::details::parallel_io_kernels::transmit_parallel(
				sched, uncapture_endpoint(cap_in), uncapture_endpoint(cap_out), opts);
		});
}

template <::fast_io::details::transmit_completion_mode Mode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  ::fast_io::parallel::scheduler S, typename CapIn, typename CapOut>
inline ::fast_io::async::task<::fast_io::transmit_result> launch_coro_transmit_9way(
	S sched, ::fast_io::parallel::io_options opts,
	CapIn cap_in, ::fast_io::details::positioned_intfpos_pair in_pair,
	CapOut cap_out, ::fast_io::details::positioned_intfpos_pair out_pair,
	::std::uint_least64_t requested) FAST_IO_ASYNC_THROWS
{
	return run_offloaded_parallel<::fast_io::transmit_result>(
		sched,
		[sched, opts, cap_in = ::std::move(cap_in), in_pair,
		 cap_out = ::std::move(cap_out), out_pair,
		 requested]() mutable FAST_IO_HERBCEPTIONS_THROWS -> ::fast_io::transmit_result {
			using model_t = ::fast_io::details::transmit_endpoint_model;
			bool const can_par{
				(InM != model_t::positioned || in_pair.sdir == ::fast_io::seekdir::beg) &&
				(OutM != model_t::positioned || out_pair.sdir == ::fast_io::seekdir::beg)};
			if (can_par)
			{
				return ::fast_io::details::parallel_io_kernels::transmit_parallel_9way<Mode, InM, OutM>(
					sched, uncapture_endpoint(cap_in),
					InM == model_t::stream ? 0u : static_cast<::std::uint_least64_t>(in_pair.off),
					uncapture_endpoint(cap_out),
					OutM == model_t::stream ? 0u : static_cast<::std::uint_least64_t>(out_pair.off),
					requested, opts);
			}
			int const dummy_eng{};
			auto const step{::fast_io::details::transmit_mnp::run_one_transmit_segment<Mode, InM, OutM, false>(
				uncapture_lvalue(cap_in), in_pair, uncapture_lvalue(cap_out), out_pair, requested, dummy_eng)};
			return {step.transmitted};
		});
}

template <typename Ret, typename Ep, typename Fn>
[[nodiscard]] inline ::fast_io::async::task<Ret>
offload_single_endpoint(Ep &&ep, Fn fn) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(ep)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Ep>(ep))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<Ret>>([&]() FAST_IO_ASYNC_THROWS {
		return run_offloaded_parallel<Ret>(
			exec,
			[cap = capture_endpoint(static_cast<decltype(raw)>(raw)),
			 fn = ::std::move(fn)]() mutable FAST_IO_HERBCEPTIONS_THROWS -> Ret {
				return fn(uncapture_lvalue(cap));
			});
	});
}

template <typename Ep, typename Fn>
[[nodiscard]] inline ::fast_io::async::task<void>
offload_single_endpoint_hinted(Ep &&ep, Fn fn) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(ep)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(ep)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Ep>(ep))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		return run_offloaded_parallel<void>(
			exec,
			[exec, opts, cap = capture_endpoint(static_cast<decltype(raw)>(raw)),
			 fn = ::std::move(fn)]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				fn(make_parallel_hint_ref(exec, opts, uncapture_lvalue(cap)));
			});
	});
}

template <bool IsWrite, typename Ret, typename Ep, ::fast_io::positioned_coordinate Pos, typename Fn>
[[nodiscard]] inline ::fast_io::async::task<Ret>
offload_pos_endpoint(Ep &&ep, Pos pos, Fn fn) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(ep)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Ep>(ep))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<Ret>>([&]() FAST_IO_ASYNC_THROWS {
		auto const pinned{::fast_io::details::pin_positioned_device_pair<IsWrite>(raw, pos)};
		return run_offloaded_parallel<Ret>(
			exec,
			[cap = capture_endpoint(static_cast<decltype(raw)>(raw)),
			 pinned, fn = ::std::move(fn)]() mutable FAST_IO_HERBCEPTIONS_THROWS -> Ret {
				return fn(uncapture_lvalue(cap), ::fast_io::fpos(pinned.off, pinned.sdir));
			});
	});
}

template <bool IsWrite, typename Ep, ::fast_io::positioned_coordinate Pos, typename Fn>
[[nodiscard]] inline ::fast_io::async::task<void>
offload_pos_endpoint_hinted(Ep &&ep, Pos pos, Fn fn) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(ep)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(ep)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Ep>(ep))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		auto const pinned{::fast_io::details::pin_positioned_device_pair<IsWrite>(raw, pos)};
		return run_offloaded_parallel<void>(
			exec,
			[exec, opts, cap = capture_endpoint(static_cast<decltype(raw)>(raw)),
			 pinned, fn = ::std::move(fn)]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				fn(make_parallel_hint_ref(exec, opts, uncapture_lvalue(cap)), ::fast_io::fpos(pinned.off, pinned.sdir));
			});
	});
}

template <bool IsWrite, typename Ret, typename Ep, ::fast_io::region_coordinate Pos, typename Fn>
[[nodiscard]] inline ::fast_io::async::task<Ret>
offload_reg_endpoint(Ep &&ep, Pos pos, Fn fn) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(ep)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Ep>(ep))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<Ret>>([&]() FAST_IO_ASYNC_THROWS {
		::std::size_t const eff_off{::fast_io::details::resolve_region_offset(region_size_define(raw), pos)};
		return run_offloaded_parallel<Ret>(
			exec,
			[cap = capture_endpoint(static_cast<decltype(raw)>(raw)),
			 eff_off, fn = ::std::move(fn)]() mutable FAST_IO_HERBCEPTIONS_THROWS -> Ret {
				return fn(uncapture_lvalue(cap), ::fast_io::mnp::beg(eff_off));
			});
	});
}

template <bool IsWrite, typename Ep, ::fast_io::region_coordinate Pos, typename Fn>
[[nodiscard]] inline ::fast_io::async::task<void>
offload_reg_endpoint_hinted(Ep &&ep, Pos pos, Fn fn) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(ep)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(ep)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Ep>(ep))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		::std::size_t const eff_off{::fast_io::details::resolve_region_offset(region_size_define(raw), pos)};
		return run_offloaded_parallel<void>(
			exec,
			[exec, opts, cap = capture_endpoint(static_cast<decltype(raw)>(raw)),
			 eff_off, fn = ::std::move(fn)]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				fn(make_parallel_hint_ref(exec, opts, uncapture_lvalue(cap)), ::fast_io::mnp::beg(eff_off));
			});
	});
}

template <typename Ptr, typename Cont>
[[nodiscard]] inline ::fast_io::async::task<void>
offload_checked_ptr_count_all(Ptr *ptr, ::std::size_t count, Cont &&cont) FAST_IO_HERBCEPTIONS_THROWS
{
	if (count != 0u && ptr == nullptr) [[unlikely]]
	{
		return ::fast_io::async::details::task_materialize_access::call_throwing<::fast_io::async::task<void>>([]() FAST_IO_ASYNC_THROWS {
			::fast_io::details::raise_region_invalid();
		});
	}
	if (!::fast_io::details::region_pointer_add_valid(ptr, count)) [[unlikely]]
	{
		return ::fast_io::async::details::task_materialize_access::call_throwing<::fast_io::async::task<void>>([]() FAST_IO_ASYNC_THROWS {
			::fast_io::details::raise_region_overflow();
		});
	}
	return cont(ptr, ptr + count);
}

template <::fast_io::details::transmit_completion_mode Mode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  typename InEp, typename InPos, typename OutEp, typename OutPos>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>
offload_transmit_9way(InEp &&in_ep, InPos in_pos,
					  OutEp &&out_ep, OutPos out_pos,
					  ::std::uint_least64_t requested) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(in_ep, out_ep)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(in_ep, out_ep)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw_in{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<InEp>(in_ep))};
	decltype(auto) raw_out{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<OutEp>(out_ep))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::fast_io::transmit_result>>([&]() FAST_IO_ASYNC_THROWS {
		::fast_io::details::positioned_intfpos_pair in_pair{};
		if constexpr (InM == ::fast_io::details::transmit_endpoint_model::positioned)
		{
			in_pair = ::fast_io::details::pin_pscan_endpoint_pair(raw_in, in_pos);
		}
		else if constexpr (InM == ::fast_io::details::transmit_endpoint_model::region)
		{
			in_pair = {static_cast<::fast_io::intfpos_t>(
						   ::fast_io::details::parallel_io_kernels::resolve_par_reg_offset<false>(raw_in, in_pos)),
					   ::fast_io::seekdir::beg};
		}
		else
		{
			static_cast<void>(in_pos);
		}
		::fast_io::details::positioned_intfpos_pair out_pair{};
		if constexpr (OutM == ::fast_io::details::transmit_endpoint_model::positioned)
		{
			out_pair = ::fast_io::details::pin_pprint_endpoint_pair(raw_out, out_pos);
		}
		else if constexpr (OutM == ::fast_io::details::transmit_endpoint_model::region)
		{
			out_pair = {static_cast<::fast_io::intfpos_t>(
							::fast_io::details::parallel_io_kernels::resolve_par_reg_offset<true>(raw_out, out_pos)),
						::fast_io::seekdir::beg};
		}
		else
		{
			static_cast<void>(out_pos);
		}
		return launch_coro_transmit_9way<Mode, InM, OutM>(
			exec, opts,
			capture_endpoint(static_cast<decltype(raw_in)>(raw_in)), in_pair,
			capture_endpoint(static_cast<decltype(raw_out)>(raw_out)), out_pair,
			requested);
	});
}

template <typename... Ts>
concept async_parallel_intent =
	::fast_io::async::details::has_async_intent<Ts...> && ::fast_io::details::has_parallel_intent<Ts...>;

template <typename Ep>
concept par_stream_in_ep = ::fast_io::stream_input_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_stream_out_ep = ::fast_io::stream_output_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_pos_byte_in_ep = ::fast_io::positioned_byte_input_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_pos_in_ep = ::fast_io::positioned_input_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_pos_byte_out_ep = ::fast_io::positioned_byte_output_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_pos_out_ep = ::fast_io::positioned_output_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_reg_in_ep = ::fast_io::region_input_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_reg_out_ep = ::fast_io::region_output_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_reg_byte_in_ep = ::fast_io::region_byte_input_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Ep>
concept par_reg_byte_out_ep = ::fast_io::region_byte_output_device<::fast_io::details::parallel_io_kernels::stripped_parallel_t<Ep>>;

template <typename Dev>
concept async_par_pos_byte_in = async_parallel_intent<Dev> && par_pos_byte_in_ep<Dev>;

template <typename Dev>
concept async_par_pos_in = async_parallel_intent<Dev> && par_pos_in_ep<Dev>;

template <typename Dev>
concept async_par_pos_byte_out = async_parallel_intent<Dev> && par_pos_byte_out_ep<Dev>;

template <typename Dev>
concept async_par_pos_out = async_parallel_intent<Dev> && par_pos_out_ep<Dev>;

template <typename Reg>
concept async_par_reg_in = async_parallel_intent<Reg> && par_reg_in_ep<Reg>;

template <typename Reg>
concept async_par_reg_out = async_parallel_intent<Reg> && par_reg_out_ep<Reg>;

template <bool Line, typename O, typename... Args>
[[nodiscard]] inline ::fast_io::async::task<void>
offload_coro_stream_print(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	using out_ch = ::fast_io::details::parallel_io_kernels::parallel_stream_output_char_t<O>;
	decltype(auto) base_sched{::fast_io::details::parallel_io_kernels::extract_endpoint_parallel_scheduler(out, args...)};
	decltype(auto) any_sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(out, args...)};
	bool const can_inline{::fast_io::operations::scheduler_is_single_threaded(any_sched)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(out, args...)};
	auto exec{::fast_io::parallel::make_executor_ref(base_sched)};
	decltype(auto) raw_out{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<O>(out))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		return run_offloaded_parallel<void>(
			exec,
			[exec, opts,
			 cap_out = capture_endpoint(static_cast<decltype(raw_out)>(raw_out)),
			 ... cap_args = capture_coro_print_arg<out_ch>(::std::forward<Args>(args))]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				auto &ro{uncapture_lvalue(cap_out)};
				if constexpr (!::fast_io::details::pack_has_io_coordinate_v<Args...>)
				{
					::fast_io::details::parallel_io_kernels::execute_parallel_print<
						Line, out_ch, ::fast_io::details::transmit_endpoint_model::stream>(
						exec, ro, 0u, opts, uncapture_coro_print_arg<out_ch>(cap_args)...);
				}
				else
				{
					constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Args...>};
					auto cap_tup{::fast_io::containers::forward_as_tuple(cap_args...)};
					auto run_one_seg = [&]<::std::size_t SegIdx>(::std::integral_constant<::std::size_t, SegIdx>)
										   FAST_IO_HERBCEPTIONS_THROWS {
											   constexpr auto seg{plan.segments[SegIdx]};
											   constexpr bool seg_line{Line && (SegIdx + 1u == plan.segment_count)};
											   if constexpr (seg.has_anchor)
											   {
												   ::fast_io::details::transmit_mnp::seek_stream_output_for_transmit(
													   ro, uncapture_coro_print_arg<out_ch>(::fast_io::containers::get<seg.anchor_idx>(cap_tup)));
											   }
											   if constexpr (seg.payload_len != 0u || seg_line)
											   {
												   invoke_coro_cap_slice<seg.payload_begin, seg.payload_len>(
													   [&](auto &...scaps) FAST_IO_HERBCEPTIONS_THROWS {
														   ::fast_io::details::parallel_io_kernels::execute_parallel_print<
															   seg_line, out_ch, ::fast_io::details::transmit_endpoint_model::stream>(
															   exec, ro, 0u, opts, uncapture_coro_print_arg<out_ch>(scaps)...);
													   },
													   cap_tup);
											   }
										   };
					[&]<::std::size_t... SegI>(::std::index_sequence<SegI...>) FAST_IO_HERBCEPTIONS_THROWS {
						(run_one_seg(::std::integral_constant<::std::size_t, SegI>{}), ...);
					}(::std::make_index_sequence<plan.segment_count>{});
				}
			},
			can_inline);
	});
}

template <typename I, typename... Args>
[[nodiscard]] inline ::fast_io::async::task<void>
offload_coro_stream_scan(I &&in, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	using in_ch = ::fast_io::details::parallel_io_kernels::parallel_stream_input_char_t<I>;
	decltype(auto) base_sched{::fast_io::details::parallel_io_kernels::extract_endpoint_parallel_scheduler(in, args...)};
	decltype(auto) any_sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(in, args...)};
	bool const can_inline{::fast_io::operations::scheduler_is_single_threaded(any_sched)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(in, args...)};
	auto exec{::fast_io::parallel::make_executor_ref(base_sched)};
	decltype(auto) raw_in{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<I>(in))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		return run_offloaded_parallel<void>(
			exec,
			[exec, opts,
			 cap_in = capture_endpoint(static_cast<decltype(raw_in)>(raw_in)),
			 ... cap_args = capture_coro_scan_arg<in_ch>(::std::forward<Args>(args))]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				auto &ri{uncapture_lvalue(cap_in)};
				if constexpr (!::fast_io::details::pack_has_io_coordinate_v<Args...>)
				{
					execute_coro_scan_slice_stream<in_ch>(exec, ri, opts, cap_args...);
				}
				else
				{
					constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Args...>};
					auto cap_tup{::fast_io::containers::forward_as_tuple(cap_args...)};
					auto run_one_seg = [&]<::std::size_t SegIdx>(::std::integral_constant<::std::size_t, SegIdx>)
										   FAST_IO_HERBCEPTIONS_THROWS {
											   constexpr auto seg{plan.segments[SegIdx]};
											   if constexpr (seg.has_anchor)
											   {
												   ::fast_io::details::transmit_mnp::seek_stream_input_for_transmit(
													   ri, uncapture_coro_scan_arg(::fast_io::containers::get<seg.anchor_idx>(cap_tup)));
											   }
											   if constexpr (seg.payload_len != 0u)
											   {
												   invoke_coro_cap_slice<seg.payload_begin, seg.payload_len>(
													   [&](auto &...scaps) FAST_IO_HERBCEPTIONS_THROWS {
														   execute_coro_scan_slice_stream<in_ch>(exec, ri, opts, scaps...);
													   },
													   cap_tup);
											   }
										   };
					[&]<::std::size_t... SegI>(::std::index_sequence<SegI...>) FAST_IO_HERBCEPTIONS_THROWS {
						(run_one_seg(::std::integral_constant<::std::size_t, SegI>{}), ...);
					}(::std::make_index_sequence<plan.segment_count>{});
				}
			},
			can_inline);
	});
}

template <bool Line, ::std::integral DefaultChar, typename Dst, typename... Args>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
offload_coro_pprint(Dst &&dst, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) base_sched{::fast_io::details::parallel_io_kernels::extract_endpoint_parallel_scheduler(dst, args...)};
	decltype(auto) any_sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(dst, args...)};
	bool const can_inline{::fast_io::operations::scheduler_is_single_threaded(any_sched)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(dst, args...)};
	auto exec{::fast_io::parallel::make_executor_ref(base_sched)};
	decltype(auto) raw_dst{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Dst>(dst))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::fast_io::intfpos_t>>([&]() FAST_IO_ASYNC_THROWS {
		return run_offloaded_parallel<::fast_io::intfpos_t>(
			exec,
			[exec, opts,
			 cap_dst = capture_endpoint(static_cast<decltype(raw_dst)>(raw_dst)),
			 ... cap_args = capture_coro_print_arg<DefaultChar>(::std::forward<Args>(args))]() mutable FAST_IO_HERBCEPTIONS_THROWS -> ::fast_io::intfpos_t {
				return ::fast_io::details::parallel_io_kernels::execute_segmented_parallel_pprint<Line, DefaultChar>(
					make_parallel_hint_ref(exec, opts, uncapture_lvalue(cap_dst)),
					uncapture_coro_print_arg<DefaultChar>(cap_args)...);
			},
			can_inline);
	});
}

template <::std::integral DefaultChar, typename Src, typename... Args>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
offload_coro_pscan(Src &&src, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) base_sched{::fast_io::details::parallel_io_kernels::extract_endpoint_parallel_scheduler(src, args...)};
	decltype(auto) any_sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(src, args...)};
	bool const can_inline{::fast_io::operations::scheduler_is_single_threaded(any_sched)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(src, args...)};
	auto exec{::fast_io::parallel::make_executor_ref(base_sched)};
	decltype(auto) raw_src{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Src>(src))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::fast_io::intfpos_t>>([&]() FAST_IO_ASYNC_THROWS {
		return run_offloaded_parallel<::fast_io::intfpos_t>(
			exec,
			[exec, opts,
			 cap_src = capture_endpoint(static_cast<decltype(raw_src)>(raw_src)),
			 ... cap_args = capture_coro_scan_arg<DefaultChar>(::std::forward<Args>(args))]() mutable FAST_IO_HERBCEPTIONS_THROWS -> ::fast_io::intfpos_t {
				constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Args...>};
				auto &rs{uncapture_lvalue(cap_src)};
				auto cap_tup{::fast_io::containers::forward_as_tuple(cap_args...)};
				::fast_io::details::positioned_intfpos_pair active{};
				if constexpr (!plan.segments[0].has_anchor)
				{
					active = ::fast_io::details::pin_pscan_endpoint_pair(rs, ::fast_io::mnp::dev_cur(0));
				}
				auto run_one_seg = [&]<::std::size_t SegIdx>(::std::integral_constant<::std::size_t, SegIdx>)
									   FAST_IO_HERBCEPTIONS_THROWS {
										   constexpr auto seg{plan.segments[SegIdx]};
										   if constexpr (seg.has_anchor)
										   {
											   decltype(auto) anc{uncapture_coro_scan_arg(::fast_io::containers::get<seg.anchor_idx>(cap_tup))};
											   if constexpr (SegIdx == 0u && ::fast_io::task_cur_coordinate<decltype(anc)>)
											   {
												   auto const base_pair{::fast_io::details::pin_pscan_endpoint_pair(rs, ::fast_io::mnp::dev_cur(0))};
												   active = ::fast_io::details::advance_pscan_endpoint_pair(rs, base_pair, anc);
											   }
											   else
											   {
												   active = ::fast_io::details::advance_pscan_endpoint_pair(rs, active, anc);
											   }
										   }
										   if constexpr (seg.payload_len != 0u)
										   {
											   invoke_coro_cap_slice<seg.payload_begin, seg.payload_len>(
												   [&](auto &...scaps) FAST_IO_HERBCEPTIONS_THROWS {
													   execute_coro_scan_slice_pos<DefaultChar>(exec, rs, active, opts, scaps...);
												   },
												   cap_tup);
										   }
									   };
				[&]<::std::size_t... SegI>(::std::index_sequence<SegI...>) FAST_IO_HERBCEPTIONS_THROWS {
					(run_one_seg(::std::integral_constant<::std::size_t, SegI>{}), ...);
				}(::std::make_index_sequence<plan.segment_count>{});
				return active.off;
			},
			can_inline);
	});
}

template <bool Line, ::std::integral DefaultChar, typename Reg, ::fast_io::region_coordinate Pos, typename... Rest>
[[nodiscard]] inline ::fast_io::async::task<::std::size_t>
offload_coro_anchored_rprint(Reg &&reg, Pos &&pos, Rest &&...rest) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) base_sched{::fast_io::details::parallel_io_kernels::extract_endpoint_parallel_scheduler(reg, rest...)};
	decltype(auto) any_sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(reg, rest...)};
	bool const can_inline{::fast_io::operations::scheduler_is_single_threaded(any_sched)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(reg, rest...)};
	auto exec{::fast_io::parallel::make_executor_ref(base_sched)};
	decltype(auto) raw_reg{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Reg>(reg))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::std::size_t>>([&]() FAST_IO_ASYNC_THROWS {
		(void)::fast_io::details::resolve_rprint_endpoint_offset(raw_reg, pos);
		return run_offloaded_parallel<::std::size_t>(
			exec,
			[exec, opts,
			 cap_reg = capture_endpoint(static_cast<decltype(raw_reg)>(raw_reg)),
			 cap_pos = capture_coro_print_arg<DefaultChar>(::std::forward<Pos>(pos)),
			 ... cap_rest = capture_coro_print_arg<DefaultChar>(::std::forward<Rest>(rest))]() mutable FAST_IO_HERBCEPTIONS_THROWS -> ::std::size_t {
				return ::fast_io::details::parallel_io_kernels::execute_anchored_parallel_rprint<Line, DefaultChar>(
					make_parallel_hint_ref(exec, opts, uncapture_lvalue(cap_reg)),
					uncapture_coro_print_arg<DefaultChar>(cap_pos),
					uncapture_coro_print_arg<DefaultChar>(cap_rest)...);
			},
			can_inline);
	});
}

template <bool Line, ::std::integral DefaultChar, typename Reg, typename First, typename... Rest>
[[nodiscard]] inline ::fast_io::async::task<::std::size_t>
offload_coro_rprint_entry(Reg &&reg, First &&first, Rest &&...rest) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::details::is_parallel_enter_marker_v<::std::remove_cvref_t<First>>)
	{
		::fast_io::details::parallel_io_kernels::apply_leading_parallel_enter_marker(first);
		auto exec{::fast_io::parallel::make_executor_ref(*first.backend_ptr)};
		auto const prev_opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(reg)};
		decltype(auto) raw_reg{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Reg>(reg))};
		::fast_io::manipulators::basic_parallel_hint<decltype(exec) *, decltype(raw_reg)> bound_reg{
			__builtin_addressof(exec), static_cast<decltype(raw_reg)>(raw_reg), prev_opts};
		return offload_coro_rprint_entry<Line, DefaultChar>(bound_reg, ::std::forward<Rest>(rest)...);
	}
	else
	{
		return offload_coro_anchored_rprint<Line, DefaultChar>(
			::std::forward<Reg>(reg), ::std::forward<First>(first), ::std::forward<Rest>(rest)...);
	}
}

template <::std::integral DefaultChar, typename Reg, ::fast_io::region_coordinate Pos, typename... Rest>
[[nodiscard]] inline ::fast_io::async::task<::std::size_t>
offload_coro_anchored_rscan(Reg &&reg, Pos &&pos, Rest &&...rest) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) base_sched{::fast_io::details::parallel_io_kernels::extract_endpoint_parallel_scheduler(reg, rest...)};
	decltype(auto) any_sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(reg, rest...)};
	bool const can_inline{::fast_io::operations::scheduler_is_single_threaded(any_sched)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(reg, rest...)};
	auto exec{::fast_io::parallel::make_executor_ref(base_sched)};
	decltype(auto) raw_reg{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Reg>(reg))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::std::size_t>>([&]() FAST_IO_ASYNC_THROWS {
		(void)::fast_io::details::parallel_io_kernels::resolve_par_reg_offset<false>(raw_reg, pos);
		return run_offloaded_parallel<::std::size_t>(
			exec,
			[exec, opts,
			 cap_reg = capture_endpoint(static_cast<decltype(raw_reg)>(raw_reg)),
			 cap_pos = capture_coro_scan_arg<DefaultChar>(::std::forward<Pos>(pos)),
			 ... cap_rest = capture_coro_scan_arg<DefaultChar>(::std::forward<Rest>(rest))]() mutable FAST_IO_HERBCEPTIONS_THROWS -> ::std::size_t {
				constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Pos, Rest...>};
				auto &rr{uncapture_lvalue(cap_reg)};
				auto const query_in_rsize = [&]() noexcept -> ::std::size_t {
					if constexpr (::fast_io::details::any_itranscoder_wrapper<::std::remove_cvref_t<decltype(rr)>>)
					{
						return region_size_define(::fast_io::details::region_itranscoder_root(rr));
					}
					else
					{
						return region_size_define(rr);
					}
				};
				::std::size_t const rsize{query_in_rsize()};
				auto cap_tup{::fast_io::containers::forward_as_tuple(cap_pos, cap_rest...)};
				::std::size_t cur_off{};
				auto run_one_seg = [&]<::std::size_t SegIdx>(::std::integral_constant<::std::size_t, SegIdx>)
									   FAST_IO_HERBCEPTIONS_THROWS {
										   constexpr auto seg{plan.segments[SegIdx]};
										   if constexpr (SegIdx == 0u)
										   {
											   cur_off = ::fast_io::details::resolve_region_offset(
												   rsize, uncapture_coro_scan_arg(::fast_io::containers::get<seg.anchor_idx>(cap_tup)));
										   }
										   else
										   {
											   cur_off = ::fast_io::details::resolve_region_mid_offset(
												   rsize, cur_off, uncapture_coro_scan_arg(::fast_io::containers::get<seg.anchor_idx>(cap_tup)));
										   }
										   if constexpr (seg.payload_len != 0u)
										   {
											   invoke_coro_cap_slice<seg.payload_begin, seg.payload_len>(
												   [&](auto &...scaps) FAST_IO_HERBCEPTIONS_THROWS {
													   cur_off = execute_coro_scan_slice_reg<DefaultChar>(exec, rr, cur_off, opts, scaps...);
												   },
												   cap_tup);
										   }
									   };
				[&]<::std::size_t... SegI>(::std::index_sequence<SegI...>) FAST_IO_HERBCEPTIONS_THROWS {
					(run_one_seg(::std::integral_constant<::std::size_t, SegI>{}), ...);
				}(::std::make_index_sequence<plan.segment_count>{});
				return cur_off;
			},
			can_inline);
	});
}

template <::std::integral DefaultChar, typename Reg, typename First, typename... Rest>
[[nodiscard]] inline ::fast_io::async::task<::std::size_t>
offload_coro_rscan_entry(Reg &&reg, First &&first, Rest &&...rest) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::details::is_parallel_enter_marker_v<::std::remove_cvref_t<First>>)
	{
		::fast_io::details::parallel_io_kernels::apply_leading_parallel_enter_marker(first);
		auto exec{::fast_io::parallel::make_executor_ref(*first.backend_ptr)};
		auto const prev_opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(reg)};
		decltype(auto) raw_reg{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Reg>(reg))};
		::fast_io::manipulators::basic_parallel_hint<decltype(exec) *, decltype(raw_reg)> bound_reg{
			__builtin_addressof(exec), static_cast<decltype(raw_reg)>(raw_reg), prev_opts};
		return offload_coro_rscan_entry<DefaultChar>(bound_reg, ::std::forward<Rest>(rest)...);
	}
	else
	{
		return offload_coro_anchored_rscan<DefaultChar>(
			::std::forward<Reg>(reg), ::std::forward<First>(first), ::std::forward<Rest>(rest)...);
	}
}

template <bool IsOutEp, typename T>
[[nodiscard]] inline auto capture_coro_transmit_tail_elem(T &&arg) noexcept(
	noexcept(capture_endpoint(::fast_io::details::parallel_io_kernels::strip_hints(static_cast<T &&>(arg)))))
{
	if constexpr (IsOutEp)
	{
		decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(static_cast<T &&>(arg))};
		return capture_endpoint(static_cast<decltype(raw)>(raw));
	}
	else
	{
		decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(static_cast<T &&>(arg))};
		using clean_t = ::std::remove_cvref_t<decltype(raw)>;
		if constexpr (::fast_io::details::is_transmit_transcode_via_v<clean_t>)
		{
			return capture_endpoint(static_cast<decltype(raw)>(raw));
		}
		else
		{
			return ::fast_io::async::details::capture<clean_t>{static_cast<decltype(raw)>(raw)};
		}
	}
}

template <::fast_io::details::transmit_completion_mode DefaultMode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  ::std::size_t OutEpIdx,
		  typename Exec, typename RawIn, typename Tup, ::std::size_t... I>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>
offload_coro_mnp_transmit_indexed(
	Exec exec, ::fast_io::parallel::io_options const &opts,
	RawIn &&raw_in, Tup &tup, ::std::index_sequence<I...>) FAST_IO_ASYNC_THROWS
{
	auto cap_tail_tup{::fast_io::containers::tuple{
		capture_coro_transmit_tail_elem<(I == OutEpIdx)>(
			::fast_io::details::segmented_io::forward_tuple_elem<I>(tup))...}};
	return run_offloaded_parallel<::fast_io::transmit_result>(
		exec,
		[exec, opts,
		 cap_in = capture_endpoint(static_cast<RawIn &&>(raw_in)),
		 cap_tail_tup = ::fast_io::freestanding::move(cap_tail_tup)]() mutable FAST_IO_HERBCEPTIONS_THROWS -> ::fast_io::transmit_result {
			return ::fast_io::details::parallel_io_kernels::execute_parallel_io_transmit<DefaultMode, InM, OutM>(
				make_parallel_hint_ref(exec, opts, uncapture_lvalue(cap_in)),
				uncapture_endpoint(::fast_io::containers::get<I>(cap_tail_tup))...);
		});
}

template <::fast_io::details::transmit_completion_mode DefaultMode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  typename InEp, typename... Tail>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>
offload_coro_mnp_transmit(InEp &&in_ep, Tail &&...tail) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr auto plan{::fast_io::details::parallel_io_kernels::parallel_transmit_plan_v<
		DefaultMode, InM, OutM, InEp, Tail...>};
	static_assert(plan.error_code == 0);
	constexpr ::std::size_t out_ep_idx{plan.out_ep_idx};
	auto tup{::fast_io::containers::forward_as_tuple(::std::forward<Tail>(tail)...)};
	auto &wrapped_out{::fast_io::containers::get<out_ep_idx>(tup)};
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(in_ep, wrapped_out)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(in_ep, wrapped_out)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw_in{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<InEp>(in_ep))};
	return ::fast_io::async::details::task_materialize_access::call<
		::fast_io::async::task<::fast_io::transmit_result>>([&]() FAST_IO_ASYNC_THROWS {
		return offload_coro_mnp_transmit_indexed<DefaultMode, InM, OutM, out_ep_idx>(
			exec, opts, static_cast<decltype(raw_in)>(raw_in), tup,
			::std::make_index_sequence<sizeof...(Tail)>{});
	});
}

} // namespace details::parallel_async_io_kernels

/*
 * ============================================================================
 * UNIFIED `fast_io::operations` & `fast_io::io` QUADRANT (1, 1): ASYNC × PARALLEL I/O OVERLOADS
 * ============================================================================
 */
namespace operations
{

// ---- Positioned (`P`) Primitives Quadrant (1, 1): Rigid Single-Argument `positioned_coordinate` ----

#define FAST_IO_ASYNC_PAR_POS_ELEM_OPS(IS_WRITE, BYTE_DEV, TYPED_DEV, OP_PREFIX, PTR_QUAL, VOID_PTR)                                                                                                                                                                \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<::std::byte PTR_QUAL *>                                                                                                                                                                                             \
	OP_PREFIX##_some_bytes(Dev &&dev, Pos pos, ::std::byte PTR_QUAL *first, ::std::byte PTR_QUAL *last)                                                                                                                                                             \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                                 \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_pos_endpoint<IS_WRITE, ::std::byte PTR_QUAL *>(                                                                                                                                               \
			::std::forward<Dev>(dev), pos,                                                                                                                                                                                                                          \
			[first, last](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                     \
				return ::fast_io::operations::OP_PREFIX##_some_bytes(ep, eff_pos, first, last);                                                                                                                                                                     \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                                                                                                                      \
	OP_PREFIX##_some_bytes(Dev &&dev, Pos pos, VOID_PTR buf, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                       \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_pos_endpoint<IS_WRITE, ::std::size_t>(                                                                                                                                                        \
			::std::forward<Dev>(dev), pos,                                                                                                                                                                                                                          \
			[buf, bytes](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                      \
				return ::fast_io::operations::OP_PREFIX##_some_bytes(ep, eff_pos, buf, bytes);                                                                                                                                                                      \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                       \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_some_bytes(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                               \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_some_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden."); \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                               \
	OP_PREFIX##_all_bytes(Dev &&dev, Pos pos, ::std::byte PTR_QUAL *first, ::std::byte PTR_QUAL *last)                                                                                                                                                              \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                                 \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_pos_endpoint_hinted<IS_WRITE>(                                                                                                                                                                \
			::std::forward<Dev>(dev), pos,                                                                                                                                                                                                                          \
			[first, last](auto &&ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                    \
				::fast_io::operations::OP_PREFIX##_all_bytes(ep, eff_pos, first, last);                                                                                                                                                                             \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                               \
	OP_PREFIX##_all_bytes(Dev &&dev, Pos pos, VOID_PTR buf, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                        \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_checked_ptr_count_all(                                                                                                                                                                        \
			static_cast<::std::byte PTR_QUAL *>(buf), bytes,                                                                                                                                                                                                        \
			[&](::std::byte PTR_QUAL *f, ::std::byte PTR_QUAL *l) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                     \
				return ::fast_io::operations::OP_PREFIX##_all_bytes(::std::forward<Dev>(dev), pos, f, l);                                                                                                                                                           \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                       \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_all_bytes(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                                \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");  \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_DEV Dev, ::fast_io::positioned_coordinate Pos,                                                                                                                                                   \
			  ::std::integral Elem>                                                                                                                                                                                                                                 \
	[[nodiscard]] inline ::fast_io::async::task<Elem PTR_QUAL *>                                                                                                                                                                                                    \
	OP_PREFIX##_some(Dev &&dev, Pos pos, Elem PTR_QUAL *first, Elem PTR_QUAL *last) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                     \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_pos_endpoint<IS_WRITE, Elem PTR_QUAL *>(                                                                                                                                                      \
			::std::forward<Dev>(dev), pos,                                                                                                                                                                                                                          \
			[first, last](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                     \
				return ::fast_io::operations::OP_PREFIX##_some(ep, eff_pos, first, last);                                                                                                                                                                           \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_DEV Dev, ::fast_io::positioned_coordinate Pos,                                                                                                                                                   \
			  ::std::integral Elem>                                                                                                                                                                                                                                 \
	[[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                                                                                                                      \
	OP_PREFIX##_some(Dev &&dev, Pos pos, Elem PTR_QUAL *buf, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                       \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_pos_endpoint<IS_WRITE, ::std::size_t>(                                                                                                                                                        \
			::std::forward<Dev>(dev), pos,                                                                                                                                                                                                                          \
			[buf, count](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                      \
				return ::fast_io::operations::OP_PREFIX##_some(ep, eff_pos, buf, count);                                                                                                                                                                            \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                                                                                                                      \
	OP_PREFIX##_some(Dev &&dev, Pos pos, VOID_PTR buf, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                             \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::operations::OP_PREFIX##_some_bytes(::std::forward<Dev>(dev), pos, buf, bytes);                                                                                                                                                            \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                      \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_some(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                                     \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_some requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");       \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_DEV Dev, ::fast_io::positioned_coordinate Pos,                                                                                                                                                   \
			  ::std::integral Elem>                                                                                                                                                                                                                                 \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                               \
	OP_PREFIX##_all(Dev &&dev, Pos pos, Elem PTR_QUAL *first, Elem PTR_QUAL *last) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                      \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_pos_endpoint_hinted<IS_WRITE>(                                                                                                                                                                \
			::std::forward<Dev>(dev), pos,                                                                                                                                                                                                                          \
			[first, last](auto &&ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                    \
				::fast_io::operations::OP_PREFIX##_all(ep, eff_pos, first, last);                                                                                                                                                                                   \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_DEV Dev, ::fast_io::positioned_coordinate Pos,                                                                                                                                                   \
			  ::std::integral Elem>                                                                                                                                                                                                                                 \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                               \
	OP_PREFIX##_all(Dev &&dev, Pos pos, Elem PTR_QUAL *buf, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                        \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_checked_ptr_count_all(                                                                                                                                                                        \
			buf, count,                                                                                                                                                                                                                                             \
			[&](Elem PTR_QUAL *f, Elem PTR_QUAL *l) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                   \
				return ::fast_io::operations::OP_PREFIX##_all(::std::forward<Dev>(dev), pos, f, l);                                                                                                                                                                 \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                               \
	OP_PREFIX##_all(Dev &&dev, Pos pos, VOID_PTR buf, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                              \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::operations::OP_PREFIX##_all_bytes(::std::forward<Dev>(dev), pos, buf, bytes);                                                                                                                                                             \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                      \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_all(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                                      \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_all requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");        \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::io_scatter_status_t>                                                                                                                                                                                     \
	scatter_##OP_PREFIX##_some_bytes(Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n)                                                                                                                                                  \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                                 \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_pos_endpoint<                                                                                                                                                                                 \
			IS_WRITE, ::fast_io::io_scatter_status_t>(                                                                                                                                                                                                              \
			::std::forward<Dev>(dev), pos,                                                                                                                                                                                                                          \
			[scatters, n](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                     \
				return ::fast_io::operations::scatter_##OP_PREFIX##_some_bytes(ep, eff_pos, scatters, n);                                                                                                                                                           \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                       \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void scatter_##OP_PREFIX##_some_bytes(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                     \
		FAST_IO_DELETED_REASON("fast_io::operations::scatter_" #OP_PREFIX "_some_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos).");                                                                   \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                               \
	scatter_##OP_PREFIX##_all_bytes(Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n)                                                                                                                                                   \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                                 \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::details::parallel_async_io_kernels::offload_pos_endpoint<IS_WRITE, void>(                                                                                                                                                                 \
			::std::forward<Dev>(dev), pos,                                                                                                                                                                                                                          \
			[scatters, n](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                     \
				::fast_io::operations::scatter_##OP_PREFIX##_all_bytes(ep, eff_pos, scatters, n);                                                                                                                                                                   \
			});                                                                                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                       \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void scatter_##OP_PREFIX##_all_bytes(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                      \
		FAST_IO_DELETED_REASON("fast_io::operations::scatter_" #OP_PREFIX "_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos).")

FAST_IO_ASYNC_PAR_POS_ELEM_OPS(false, async_par_pos_byte_in, async_par_pos_in, pread, , void *);
FAST_IO_ASYNC_PAR_POS_ELEM_OPS(true, async_par_pos_byte_out, async_par_pos_out, pwrite, const, void const *);

#undef FAST_IO_ASYNC_PAR_POS_ELEM_OPS

} // namespace operations

inline namespace io
{

template <::std::integral DefaultChar = char, typename Dst, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Dst, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_positioned_output_target<Dst>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dst, Args...>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
pprint(Dst &&dst, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_pprint<false, DefaultChar>(
		::std::forward<Dst>(dst), ::std::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Dst, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Dst, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_positioned_output_target<Dst>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Dst, Args...>)
inline void pprint(Dst &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pprint error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos) or omit it to default to mnp::dev_cur(0).");

template <::std::integral DefaultChar = char, typename Dst, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Dst, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_positioned_output_target<Dst>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dst, Args...>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
pprintln(Dst &&dst, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_pprint<true, DefaultChar>(
		::std::forward<Dst>(dst), ::std::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Dst, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Dst, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_positioned_output_target<Dst>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Dst, Args...>)
inline void pprintln(Dst &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pprintln error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos) or omit it to default to mnp::dev_cur(0).");

template <::std::integral DefaultChar = char, typename Src, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Src, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_positioned_input_target<Src>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Src, Args...>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
pscan(Src &&src, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_pscan<DefaultChar>(
		::std::forward<Src>(src), ::std::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Src, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Src, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_positioned_input_target<Src>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Src, Args...>)
inline void pscan(Src &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pscan error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos) or omit it to default to mnp::dev_cur(0).");

} // namespace io

namespace operations
{

template <::fast_io::details::parallel_async_io_kernels::async_par_pos_byte_out Dst,
		  ::fast_io::positioned_coordinate Pos>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
pfill(Dst &&dst, Pos pos, ::std::size_t byte_count,
	  ::std::byte value = ::std::byte{}) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(dst)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(dst)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Dst>(dst))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::fast_io::intfpos_t>>([&]() FAST_IO_ASYNC_THROWS {
		auto const pinned{::fast_io::details::pin_positioned_device_pair<true>(raw, pos)};
		(void)::fast_io::details::positioned_offset_step_add(pinned.off, pinned.sdir, byte_count);
		return ::fast_io::details::parallel_async_io_kernels::run_offloaded_parallel<::fast_io::intfpos_t>(
			exec,
			[exec, opts,
			 cap = ::fast_io::details::parallel_async_io_kernels::capture_endpoint(
				 static_cast<decltype(raw)>(raw)),
			 pinned, byte_count, value]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				auto &r{::fast_io::details::parallel_async_io_kernels::uncapture_lvalue(cap)};
				if (pinned.sdir == ::fast_io::seekdir::beg)
				{
					return ::fast_io::details::parallel_io_kernels::positioned_fill(
						exec, r, pinned.off, byte_count, value, opts);
				}
				return ::fast_io::operations::pfill(
					r, ::fast_io::fpos(pinned.off, pinned.sdir), byte_count, value);
			});
	});
}

template <::fast_io::details::parallel_async_io_kernels::async_par_pos_byte_out Dst, typename BadPos, typename... Rest>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void pfill(Dst &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pfill requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <::fast_io::details::parallel_async_io_kernels::par_pos_byte_in_ep InDev,
		  ::fast_io::positioned_coordinate InPos,
		  ::fast_io::details::parallel_async_io_kernels::par_pos_byte_out_ep OutDev,
		  ::fast_io::positioned_coordinate OutPos,
		  typename Engine>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InDev, OutDev> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Engine>>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::positioned_transcode_result>
ptranscode(InDev &&in, InPos in_pos, ::std::size_t in_bytes,
		   OutDev &&out, OutPos out_pos, Engine &&engine) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(in, out)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(in, out)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw_in{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<InDev>(in))};
	decltype(auto) raw_out{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<OutDev>(out))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::fast_io::positioned_transcode_result>>([&]() FAST_IO_ASYNC_THROWS {
		auto const in_pinned{::fast_io::details::pin_positioned_device_pair<false>(raw_in, in_pos)};
		auto const out_pinned{::fast_io::details::pin_positioned_device_pair<true>(raw_out, out_pos)};
		return ::fast_io::details::parallel_async_io_kernels::run_offloaded_parallel<
			::fast_io::positioned_transcode_result>(
			exec,
			[exec, opts,
			 ci = ::fast_io::details::parallel_async_io_kernels::capture_endpoint(
				 static_cast<decltype(raw_in)>(raw_in)),
			 co = ::fast_io::details::parallel_async_io_kernels::capture_endpoint(
				 static_cast<decltype(raw_out)>(raw_out)),
			 eng = ::fast_io::freestanding::forward<Engine>(engine),
			 in_pinned, in_bytes, out_pinned]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				return ::fast_io::operations::ptranscode(
					::fast_io::details::parallel_async_io_kernels::make_parallel_hint_ref(
						exec, opts, ::fast_io::details::parallel_async_io_kernels::uncapture_lvalue(ci)),
					::fast_io::fpos(in_pinned.off, in_pinned.sdir), in_bytes,
					::fast_io::details::parallel_async_io_kernels::uncapture_lvalue(co),
					::fast_io::fpos(out_pinned.off, out_pinned.sdir), ::std::move(eng));
			});
	});
}

template <::fast_io::details::parallel_async_io_kernels::par_pos_byte_in_ep InDev,
		  typename A0, typename A1, typename A2, typename A3, typename... Rest>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InDev, A0, A1, A2, A3, Rest...> &&
			 !(sizeof...(Rest) == 1u &&
			   ::fast_io::positioned_coordinate<A0> &&
			   ::fast_io::details::ops_tx_count_arg<A1> &&
			   ::fast_io::details::parallel_async_io_kernels::par_pos_byte_out_ep<A2> &&
			   ::fast_io::positioned_coordinate<A3> &&
			   (::fast_io::bounded_transcoder<::std::remove_cvref_t<Rest>> && ...)))
inline void ptranscode(InDev &&, A0 &&, A1 &&, A2 &&, A3 &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::ptranscode requires mandatory single-argument positioned_coordinate anchors for both endpoints: operations::ptranscode(in, in_pos, in_bytes, out, out_pos, engine); two-argument (off, sdir) and bare integers are forbidden.");

// ---- Bounded Region (`R`) Primitives Quadrant (1, 1): Rigid Single-Argument `region_coordinate` ----

#define FAST_IO_ASYNC_PAR_REG_ELEM_OPS(IS_WRITE, BYTE_REG, TYPED_REG, OP_PREFIX, PTR_QUAL, VOID_PTR)                                                                                                                                                            \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<::std::byte PTR_QUAL *>                                                                                                                                                                                         \
	OP_PREFIX##_some_bytes(Reg &&reg, Pos pos, ::std::byte PTR_QUAL *first, ::std::byte PTR_QUAL *last)                                                                                                                                                         \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                             \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_reg_endpoint<IS_WRITE, ::std::byte PTR_QUAL *>(                                                                                                                                           \
			::std::forward<Reg>(reg), pos,                                                                                                                                                                                                                      \
			[first, last](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                 \
				return ::fast_io::operations::OP_PREFIX##_some_bytes(ep, eff_pos, first, last);                                                                                                                                                                 \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                                                                                                                  \
	OP_PREFIX##_some_bytes(Reg &&reg, Pos pos, VOID_PTR buf, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                   \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_reg_endpoint<IS_WRITE, ::std::size_t>(                                                                                                                                                    \
			::std::forward<Reg>(reg), pos,                                                                                                                                                                                                                      \
			[buf, bytes](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                  \
				return ::fast_io::operations::OP_PREFIX##_some_bytes(ep, eff_pos, buf, bytes);                                                                                                                                                                  \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                   \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_some_bytes(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                           \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_some_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden."); \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                           \
	OP_PREFIX##_all_bytes(Reg &&reg, Pos pos, ::std::byte PTR_QUAL *first, ::std::byte PTR_QUAL *last)                                                                                                                                                          \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                             \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_reg_endpoint_hinted<IS_WRITE>(                                                                                                                                                            \
			::std::forward<Reg>(reg), pos,                                                                                                                                                                                                                      \
			[first, last](auto &&ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                \
				::fast_io::operations::OP_PREFIX##_all_bytes(ep, eff_pos, first, last);                                                                                                                                                                         \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                           \
	OP_PREFIX##_all_bytes(Reg &&reg, Pos pos, VOID_PTR buf, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                    \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_checked_ptr_count_all(                                                                                                                                                                    \
			static_cast<::std::byte PTR_QUAL *>(buf), bytes,                                                                                                                                                                                                    \
			[&](::std::byte PTR_QUAL *f, ::std::byte PTR_QUAL *l) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                 \
				return ::fast_io::operations::OP_PREFIX##_all_bytes(::std::forward<Reg>(reg), pos, f, l);                                                                                                                                                       \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                   \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_all_bytes(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                            \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_all_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");  \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_REG Reg, ::fast_io::region_coordinate Pos,                                                                                                                                                   \
			  ::std::integral Elem>                                                                                                                                                                                                                             \
	[[nodiscard]] inline ::fast_io::async::task<Elem PTR_QUAL *>                                                                                                                                                                                                \
	OP_PREFIX##_some(Reg &&reg, Pos pos, Elem PTR_QUAL *first, Elem PTR_QUAL *last) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                 \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_reg_endpoint<IS_WRITE, Elem PTR_QUAL *>(                                                                                                                                                  \
			::std::forward<Reg>(reg), pos,                                                                                                                                                                                                                      \
			[first, last](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                 \
				return ::fast_io::operations::OP_PREFIX##_some(ep, eff_pos, first, last);                                                                                                                                                                       \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_REG Reg, ::fast_io::region_coordinate Pos,                                                                                                                                                   \
			  ::std::integral Elem>                                                                                                                                                                                                                             \
	[[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                                                                                                                  \
	OP_PREFIX##_some(Reg &&reg, Pos pos, Elem PTR_QUAL *buf, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                   \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_reg_endpoint<IS_WRITE, ::std::size_t>(                                                                                                                                                    \
			::std::forward<Reg>(reg), pos,                                                                                                                                                                                                                      \
			[buf, count](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                  \
				return ::fast_io::operations::OP_PREFIX##_some(ep, eff_pos, buf, count);                                                                                                                                                                        \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                                                                                                                  \
	OP_PREFIX##_some(Reg &&reg, Pos pos, VOID_PTR buf, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                         \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::operations::OP_PREFIX##_some_bytes(::std::forward<Reg>(reg), pos, buf, bytes);                                                                                                                                                        \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                  \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_some(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                                 \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_some requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");       \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_REG Reg, ::fast_io::region_coordinate Pos,                                                                                                                                                   \
			  ::std::integral Elem>                                                                                                                                                                                                                             \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                           \
	OP_PREFIX##_all(Reg &&reg, Pos pos, Elem PTR_QUAL *first, Elem PTR_QUAL *last) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                  \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_reg_endpoint_hinted<IS_WRITE>(                                                                                                                                                            \
			::std::forward<Reg>(reg), pos,                                                                                                                                                                                                                      \
			[first, last](auto &&ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                \
				::fast_io::operations::OP_PREFIX##_all(ep, eff_pos, first, last);                                                                                                                                                                               \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_REG Reg, ::fast_io::region_coordinate Pos,                                                                                                                                                   \
			  ::std::integral Elem>                                                                                                                                                                                                                             \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                           \
	OP_PREFIX##_all(Reg &&reg, Pos pos, Elem PTR_QUAL *buf, ::std::size_t count) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                    \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_checked_ptr_count_all(                                                                                                                                                                    \
			buf, count,                                                                                                                                                                                                                                         \
			[&](Elem PTR_QUAL *f, Elem PTR_QUAL *l) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                               \
				return ::fast_io::operations::OP_PREFIX##_all(::std::forward<Reg>(reg), pos, f, l);                                                                                                                                                             \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                           \
	OP_PREFIX##_all(Reg &&reg, Pos pos, VOID_PTR buf, ::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                          \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::operations::OP_PREFIX##_all_bytes(::std::forward<Reg>(reg), pos, buf, bytes);                                                                                                                                                         \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::TYPED_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                  \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_all(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_all requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");        \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::io_scatter_status_t>                                                                                                                                                                                 \
	scatter_##OP_PREFIX##_some_bytes(Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n)                                                                                                                                              \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                             \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_reg_endpoint<                                                                                                                                                                             \
			IS_WRITE, ::fast_io::io_scatter_status_t>(                                                                                                                                                                                                          \
			::std::forward<Reg>(reg), pos,                                                                                                                                                                                                                      \
			[scatters, n](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                 \
				return ::fast_io::operations::scatter_##OP_PREFIX##_some_bytes(ep, eff_pos, scatters, n);                                                                                                                                                       \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                   \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void scatter_##OP_PREFIX##_some_bytes(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                 \
		FAST_IO_DELETED_REASON("fast_io::operations::scatter_" #OP_PREFIX "_some_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos).");                                                                                 \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                    \
	[[nodiscard]] inline ::fast_io::async::task<void>                                                                                                                                                                                                           \
	scatter_##OP_PREFIX##_all_bytes(Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n)                                                                                                                                               \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                             \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_reg_endpoint<IS_WRITE, void>(                                                                                                                                                             \
			::std::forward<Reg>(reg), pos,                                                                                                                                                                                                                      \
			[scatters, n](auto &ep, auto eff_pos) FAST_IO_HERBCEPTIONS_THROWS {                                                                                                                                                                                 \
				::fast_io::operations::scatter_##OP_PREFIX##_all_bytes(ep, eff_pos, scatters, n);                                                                                                                                                               \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::BYTE_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                   \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void scatter_##OP_PREFIX##_all_bytes(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::operations::scatter_" #OP_PREFIX "_all_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos).")

FAST_IO_ASYNC_PAR_REG_ELEM_OPS(false, async_par_reg_in, async_par_reg_in, rread, , void *);
FAST_IO_ASYNC_PAR_REG_ELEM_OPS(true, async_par_reg_out, async_par_reg_out, rwrite, const, void const *);

#undef FAST_IO_ASYNC_PAR_REG_ELEM_OPS

} // namespace operations

inline namespace io
{

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 0)
[[nodiscard]] inline ::fast_io::async::task<::std::size_t>
rprint(Reg &&reg, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_rprint_entry<false, DefaultChar>(
		::std::forward<Reg>(reg), ::std::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 1)
inline void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::end(off), mnp::task_cur(off) (mid-call), or fpos(off, sdir).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 2)
inline void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) for mid-call task-relative offsets.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 3)
inline void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid mid-call after an initial position is established.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 4)
inline void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: I/O payload cannot appear before the initial region position anchor; place mnp::beg(off), mnp::end(off), or fpos(off, sdir) before any payload (only non-I/O execution directives may precede it).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 5)
inline void rprint(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprint error: bounded region I/O (R) requires a mandatory leading single-argument position anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 0)
[[nodiscard]] inline ::fast_io::async::task<::std::size_t>
rprintln(Reg &&reg, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_rprint_entry<true, DefaultChar>(
		::std::forward<Reg>(reg), ::std::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 1)
inline void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::end(off), mnp::task_cur(off) (mid-call), or fpos(off, sdir).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 2)
inline void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) for mid-call task-relative offsets.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 3)
inline void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid mid-call after an initial position is established.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 4)
inline void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: I/O payload cannot appear before the initial region position anchor; place mnp::beg(off), mnp::end(off), or fpos(off, sdir) before any payload (only non-I/O execution directives may precede it).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_output_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 5)
inline void rprintln(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rprintln error: bounded region I/O (R) requires a mandatory leading single-argument position anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_input_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 0)
[[nodiscard]] inline ::fast_io::async::task<::std::size_t>
rscan(Reg &&reg, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_rscan_entry<DefaultChar>(
		::std::forward<Reg>(reg), ::std::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_input_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 1)
inline void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::end(off), mnp::task_cur(off) (mid-call), or fpos(off, sdir).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_input_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 2)
inline void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) for mid-call task-relative offsets.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_input_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 3)
inline void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid mid-call after an initial position is established.");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_input_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 4)
inline void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: I/O payload cannot appear before the initial region position anchor; place mnp::beg(off), mnp::end(off), or fpos(off, sdir) before any payload (only non-I/O execution directives may precede it).");

template <::std::integral DefaultChar = char, typename Reg, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<Reg, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_region_input_target<Reg>() &&
			 ::fast_io::details::parallel_io_kernels::classify_par_region_args<Args...>() == 5)
inline void rscan(Reg &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::rscan error: bounded region I/O (R) requires a mandatory leading single-argument position anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)).");

} // namespace io

namespace operations
{

template <::fast_io::details::parallel_async_io_kernels::async_par_reg_out Reg,
		  ::fast_io::region_coordinate Pos>
[[nodiscard]] inline ::fast_io::async::task<::std::size_t>
rfill(Reg &&reg, Pos pos, ::std::size_t byte_count,
	  ::std::byte value = ::std::byte{}) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(reg)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(reg)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<Reg>(reg))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::std::size_t>>([&]() FAST_IO_ASYNC_THROWS {
		::std::size_t const rsize{region_size_define(raw)};
		::std::size_t const offset{::fast_io::details::resolve_region_offset(rsize, pos)};
		if (!::fast_io::details::region_range_valid(rsize, offset, byte_count)) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
		return ::fast_io::details::parallel_async_io_kernels::run_offloaded_parallel<::std::size_t>(
			exec,
			[exec, opts,
			 cap = ::fast_io::details::parallel_async_io_kernels::capture_endpoint(
				 static_cast<decltype(raw)>(raw)),
			 offset, byte_count, value]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				auto &r{::fast_io::details::parallel_async_io_kernels::uncapture_lvalue(cap)};
				::std::size_t const end_off{::fast_io::details::parallel_io_kernels::region_fill(
					exec, r, offset, byte_count, value, opts)};
				::fast_io::details::parallel_io_kernels::commit_region_if_capable(r, end_off);
				return end_off;
			});
	});
}

template <::fast_io::details::parallel_async_io_kernels::async_par_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline void rfill(Reg &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rfill requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <::fast_io::details::parallel_async_io_kernels::par_reg_in_ep InReg,
		  ::fast_io::region_coordinate InPos,
		  ::fast_io::details::parallel_async_io_kernels::par_reg_out_ep OutReg,
		  ::fast_io::region_coordinate OutPos,
		  typename Engine>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InReg, OutReg> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Engine>>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::region_transcode_result>
rtranscode(InReg &&in_reg, InPos in_pos, ::std::size_t in_bytes,
		   OutReg &&out_reg, OutPos out_pos, Engine &&engine) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(in_reg, out_reg)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(in_reg, out_reg)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw_in{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<InReg>(in_reg))};
	decltype(auto) raw_out{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<OutReg>(out_reg))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::fast_io::region_transcode_result>>([&]() FAST_IO_ASYNC_THROWS {
		::std::size_t const in_size{region_size_define(raw_in)};
		::std::size_t const out_size{region_size_define(raw_out)};
		::std::size_t const in_off{::fast_io::details::resolve_region_offset(in_size, in_pos)};
		::std::size_t const out_off{::fast_io::details::resolve_region_offset(out_size, out_pos)};
		if (!::fast_io::details::region_range_valid(in_size, in_off, in_bytes)) [[unlikely]]
		{
			if (in_off > in_size)
			{
				::fast_io::details::raise_region_overflow();
			}
			::fast_io::details::raise_region_eof();
		}
		if (out_off > out_size) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
		return ::fast_io::details::parallel_async_io_kernels::run_offloaded_parallel<
			::fast_io::region_transcode_result>(
			exec,
			[exec, opts,
			 ci = ::fast_io::details::parallel_async_io_kernels::capture_endpoint(
				 static_cast<decltype(raw_in)>(raw_in)),
			 co = ::fast_io::details::parallel_async_io_kernels::capture_endpoint(
				 static_cast<decltype(raw_out)>(raw_out)),
			 eng = ::fast_io::freestanding::forward<Engine>(engine),
			 in_off, in_bytes, out_off]() mutable FAST_IO_HERBCEPTIONS_THROWS {
				return ::fast_io::operations::rtranscode(
					::fast_io::details::parallel_async_io_kernels::make_parallel_hint_ref(
						exec, opts, ::fast_io::details::parallel_async_io_kernels::uncapture_lvalue(ci)),
					::fast_io::mnp::beg(in_off), in_bytes,
					::fast_io::details::parallel_async_io_kernels::uncapture_lvalue(co),
					::fast_io::mnp::beg(out_off), ::std::move(eng));
			});
	});
}

template <::fast_io::details::parallel_async_io_kernels::par_reg_in_ep InReg,
		  typename A0, typename A1, typename A2, typename A3, typename... Rest>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InReg, A0, A1, A2, A3, Rest...> &&
			 !(sizeof...(Rest) == 1u &&
			   ::fast_io::region_coordinate<A0> &&
			   ::fast_io::details::ops_tx_count_arg<A1> &&
			   ::fast_io::details::parallel_async_io_kernels::par_reg_out_ep<A2> &&
			   ::fast_io::region_coordinate<A3> &&
			   (::fast_io::bounded_transcoder<::std::remove_cvref_t<Rest>> && ...)))
inline void rtranscode(InReg &&, A0 &&, A1 &&, A2 &&, A3 &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rtranscode requires mandatory single-argument region_coordinate anchors for both endpoints: operations::rtranscode(in_reg, in_pos, in_bytes, out_reg, out_pos, engine); two-argument (off, sdir) and bare integers are forbidden.");

// ---- Rigid Single-Segment `operations::*transmit*` Primitives Quadrant (1, 1) ----

#define FAST_IO_ASYNC_PAR_OPS_TRANSMIT_1POS(NAME, IN_CON, OUT_CON, IN_MOD, OUT_MOD, POS_CON, IS_OUT_POS)                                                      \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp,                                                                                     \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, ::fast_io::POS_CON Pos>                                                           \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp> && (IS_OUT_POS))                                           \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME(InEp &&in_ep, OutEp &&out_ep, Pos pos) FAST_IO_HERBCEPTIONS_THROWS                                                                                   \
	{                                                                                                                                                         \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                          \
			::fast_io::details::transmit_completion_mode::until_eof,                                                                                          \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::std::forward<InEp>(in_ep), 0u, ::std::forward<OutEp>(out_ep), pos, 0u);                                                                         \
	}                                                                                                                                                         \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp,                                                                                     \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, typename... Bad>                                                                  \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp, Bad...> &&                                                 \
				 (IS_OUT_POS) &&                                                                                                                              \
				 !(sizeof...(Bad) == 1u && (::fast_io::POS_CON<::std::remove_cvref_t<Bad>> && ...)))                                                          \
	inline void NAME(InEp &&, OutEp &&, Bad &&...)                                                                                                            \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME " requires a mandatory single-argument " #POS_CON " anchor for the destination.");               \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp,                                                                                     \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, ::fast_io::POS_CON Pos>                                                           \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp> && (IS_OUT_POS))                                           \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME##_some(InEp &&in_ep, OutEp &&out_ep, Pos pos, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                               \
	{                                                                                                                                                         \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                          \
			::fast_io::details::transmit_completion_mode::some,                                                                                               \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::std::forward<InEp>(in_ep), 0u, ::std::forward<OutEp>(out_ep), pos, bytes);                                                                      \
	}                                                                                                                                                         \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp,                                                                                     \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, typename BadPos, typename... Rest>                                                \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp, BadPos, Rest...> &&                                        \
				 (IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                 \
	inline void NAME##_some(InEp &&, OutEp &&, BadPos &&, Rest &&...)                                                                                         \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_some requires a mandatory single-argument " #POS_CON " anchor before the byte count.");        \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp,                                                                                     \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, ::fast_io::POS_CON Pos>                                                           \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp> && (IS_OUT_POS))                                           \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME##_all(InEp &&in_ep, OutEp &&out_ep, Pos pos, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                \
	{                                                                                                                                                         \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                          \
			::fast_io::details::transmit_completion_mode::all,                                                                                                \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::std::forward<InEp>(in_ep), 0u, ::std::forward<OutEp>(out_ep), pos, bytes);                                                                      \
	}                                                                                                                                                         \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp,                                                                                     \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, typename BadPos, typename... Rest>                                                \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp, BadPos, Rest...> &&                                        \
				 (IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                 \
	inline void NAME##_all(InEp &&, OutEp &&, BadPos &&, Rest &&...)                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_all requires a mandatory single-argument " #POS_CON " anchor before the byte count.");         \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, ::fast_io::POS_CON Pos,                                                             \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp>                                                                                   \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp> && !(IS_OUT_POS))                                          \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME(InEp &&in_ep, Pos pos, OutEp &&out_ep) FAST_IO_HERBCEPTIONS_THROWS                                                                                   \
	{                                                                                                                                                         \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                          \
			::fast_io::details::transmit_completion_mode::until_eof,                                                                                          \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::std::forward<InEp>(in_ep), pos, ::std::forward<OutEp>(out_ep), 0u, 0u);                                                                         \
	}                                                                                                                                                         \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename BadPos, typename... Rest>                                                  \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, BadPos, Rest...> &&                                               \
				 !(IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                \
	inline void NAME(InEp &&, BadPos &&, Rest &&...)                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME " requires a mandatory single-argument " #POS_CON " anchor immediately after the source.");      \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, ::fast_io::POS_CON Pos,                                                             \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp>                                                                                   \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp> && !(IS_OUT_POS))                                          \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME##_some(InEp &&in_ep, Pos pos, OutEp &&out_ep, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                               \
	{                                                                                                                                                         \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                          \
			::fast_io::details::transmit_completion_mode::some,                                                                                               \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::std::forward<InEp>(in_ep), pos, ::std::forward<OutEp>(out_ep), 0u, bytes);                                                                      \
	}                                                                                                                                                         \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename BadPos, typename... Rest>                                                  \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, BadPos, Rest...> &&                                               \
				 !(IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                \
	inline void NAME##_some(InEp &&, BadPos &&, Rest &&...)                                                                                                   \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_some requires a mandatory single-argument " #POS_CON " anchor immediately after the source."); \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, ::fast_io::POS_CON Pos,                                                             \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp>                                                                                   \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp> && !(IS_OUT_POS))                                          \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME##_all(InEp &&in_ep, Pos pos, OutEp &&out_ep, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                \
	{                                                                                                                                                         \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                          \
			::fast_io::details::transmit_completion_mode::all,                                                                                                \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::std::forward<InEp>(in_ep), pos, ::std::forward<OutEp>(out_ep), 0u, bytes);                                                                      \
	}                                                                                                                                                         \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename BadPos, typename... Rest>                                                  \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, BadPos, Rest...> &&                                               \
				 !(IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                \
	inline void NAME##_all(InEp &&, BadPos &&, Rest &&...)                                                                                                    \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_all requires a mandatory single-argument " #POS_CON " anchor immediately after the source.")

FAST_IO_ASYNC_PAR_OPS_TRANSMIT_1POS(sptransmit, par_stream_in_ep, par_pos_byte_out_ep, stream, positioned, positioned_coordinate, true);
FAST_IO_ASYNC_PAR_OPS_TRANSMIT_1POS(srtransmit, par_stream_in_ep, par_reg_byte_out_ep, stream, region, region_coordinate, true);
FAST_IO_ASYNC_PAR_OPS_TRANSMIT_1POS(pstransmit, par_pos_byte_in_ep, par_stream_out_ep, positioned, stream, positioned_coordinate, false);
FAST_IO_ASYNC_PAR_OPS_TRANSMIT_1POS(rstransmit, par_reg_byte_in_ep, par_stream_out_ep, region, stream, region_coordinate, false);

#undef FAST_IO_ASYNC_PAR_OPS_TRANSMIT_1POS

#define FAST_IO_ASYNC_PAR_OPS_TRANSMIT_2POS(NAME, IN_CON, OUT_CON, IN_MOD, OUT_MOD, IN_POS_CON, OUT_POS_CON, IN_IS_REG, OUT_IS_REG)                                                                             \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, ::fast_io::IN_POS_CON InPos,                                                                                                          \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, ::fast_io::OUT_POS_CON OutPos>                                                                                                      \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp>)                                                                                                             \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                                                                     \
	NAME(InEp &&in_ep, InPos in_pos, OutEp &&out_ep, OutPos out_pos) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                \
	{                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                                                                            \
			::fast_io::details::transmit_completion_mode::until_eof,                                                                                                                                            \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                                                                                \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                                                                              \
			::std::forward<InEp>(in_ep), in_pos, ::std::forward<OutEp>(out_ep), out_pos, 0u);                                                                                                                   \
	}                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Bad>                                                                                                                      \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Bad...> &&                                                                                                          \
				 !::fast_io::details::valid_ops_2pos_pack_v<                                                                                                                                                    \
					 IN_IS_REG, OUT_IS_REG, false, ::fast_io::details::parallel_io_kernels::stripped_parallel_t<Bad>...>)                                                                                       \
	inline void NAME(InEp &&, Bad &&...)                                                                                                                                                                        \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME " requires mandatory single-argument anchors for both source and destination: operations::" #NAME "(in, in_pos, out, out_pos).");                  \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, ::fast_io::IN_POS_CON InPos,                                                                                                          \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, ::fast_io::OUT_POS_CON OutPos>                                                                                                      \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp>)                                                                                                             \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                                                                     \
	NAME##_some(InEp &&in_ep, InPos in_pos, OutEp &&out_ep, OutPos out_pos, ::std::uint_least64_t bytes)                                                                                                        \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                             \
	{                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                                                                            \
			::fast_io::details::transmit_completion_mode::some,                                                                                                                                                 \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                                                                                \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                                                                              \
			::std::forward<InEp>(in_ep), in_pos, ::std::forward<OutEp>(out_ep), out_pos, bytes);                                                                                                                \
	}                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Bad>                                                                                                                      \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Bad...> &&                                                                                                          \
				 !::fast_io::details::valid_ops_2pos_pack_v<                                                                                                                                                    \
					 IN_IS_REG, OUT_IS_REG, true, ::fast_io::details::parallel_io_kernels::stripped_parallel_t<Bad>...>)                                                                                        \
	inline void NAME##_some(InEp &&, Bad &&...)                                                                                                                                                                 \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_some requires mandatory single-argument anchors for both source and destination: operations::" #NAME "_some(in, in_pos, out, out_pos, bytes)."); \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, ::fast_io::IN_POS_CON InPos,                                                                                                          \
			  ::fast_io::details::parallel_async_io_kernels::OUT_CON OutEp, ::fast_io::OUT_POS_CON OutPos>                                                                                                      \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, OutEp>)                                                                                                             \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                                                                     \
	NAME##_all(InEp &&in_ep, InPos in_pos, OutEp &&out_ep, OutPos out_pos, ::std::uint_least64_t bytes)                                                                                                         \
		FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                             \
	{                                                                                                                                                                                                           \
		return ::fast_io::details::parallel_async_io_kernels::offload_transmit_9way<                                                                                                                            \
			::fast_io::details::transmit_completion_mode::all,                                                                                                                                                  \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                                                                                \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                                                                              \
			::std::forward<InEp>(in_ep), in_pos, ::std::forward<OutEp>(out_ep), out_pos, bytes);                                                                                                                \
	}                                                                                                                                                                                                           \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Bad>                                                                                                                      \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Bad...> &&                                                                                                          \
				 !::fast_io::details::valid_ops_2pos_pack_v<                                                                                                                                                    \
					 IN_IS_REG, OUT_IS_REG, true, ::fast_io::details::parallel_io_kernels::stripped_parallel_t<Bad>...>)                                                                                        \
	inline void NAME##_all(InEp &&, Bad &&...)                                                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_all requires mandatory single-argument anchors for both source and destination: operations::" #NAME "_all(in, in_pos, out, out_pos, bytes).")

FAST_IO_ASYNC_PAR_OPS_TRANSMIT_2POS(pptransmit, par_pos_byte_in_ep, par_pos_byte_out_ep, positioned, positioned, positioned_coordinate, positioned_coordinate, false, false);
FAST_IO_ASYNC_PAR_OPS_TRANSMIT_2POS(prtransmit, par_pos_byte_in_ep, par_reg_byte_out_ep, positioned, region, positioned_coordinate, region_coordinate, false, true);
FAST_IO_ASYNC_PAR_OPS_TRANSMIT_2POS(rptransmit, par_reg_byte_in_ep, par_pos_byte_out_ep, region, positioned, region_coordinate, positioned_coordinate, true, false);
FAST_IO_ASYNC_PAR_OPS_TRANSMIT_2POS(rrtransmit, par_reg_byte_in_ep, par_reg_byte_out_ep, region, region, region_coordinate, region_coordinate, true, true);

#undef FAST_IO_ASYNC_PAR_OPS_TRANSMIT_2POS

} // namespace operations

inline namespace io
{

// ---- Stream (`S`) Quadrant (1, 1) ----

template <typename O, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<O, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_output_endpoint<O>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 (!::fast_io::details::pack_has_io_coordinate_v<Args...> ||
			  ::fast_io::details::transmit_mnp::is_seekable_out_stream<
				  ::fast_io::details::parallel_io_kernels::stripped_parallel_t<O>>()))
[[nodiscard]] inline ::fast_io::async::task<void> print(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_stream_print<false>(
		::std::forward<O>(out), ::std::forward<Args>(args)...);
}

template <typename O, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<O, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_output_endpoint<O>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...>)
inline void print(O &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::print error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, or fpos).");

template <typename O, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<O, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_output_endpoint<O>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 ::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::transmit_mnp::is_seekable_out_stream<
				 ::fast_io::details::parallel_io_kernels::stripped_parallel_t<O>>())
inline void print(O &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::print error: position anchors on a stream (S) require a seekable output stream.");

template <typename O, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<O, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_output_endpoint<O>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 (!::fast_io::details::pack_has_io_coordinate_v<Args...> ||
			  ::fast_io::details::transmit_mnp::is_seekable_out_stream<
				  ::fast_io::details::parallel_io_kernels::stripped_parallel_t<O>>()))
[[nodiscard]] inline ::fast_io::async::task<void> println(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_stream_print<true>(
		::std::forward<O>(out), ::std::forward<Args>(args)...);
}

template <typename O, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<O, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_output_endpoint<O>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...>)
inline void println(O &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::println error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, or fpos).");

template <typename O, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<O, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_output_endpoint<O>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 ::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::transmit_mnp::is_seekable_out_stream<
				 ::fast_io::details::parallel_io_kernels::stripped_parallel_t<O>>())
inline void println(O &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::println error: position anchors on a stream (S) require a seekable output stream.");

template <typename I, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<I, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_input_endpoint<I>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<I, Args...> &&
			 (!::fast_io::details::pack_has_io_coordinate_v<Args...> ||
			  ::fast_io::details::transmit_mnp::is_seekable_in_stream<
				  ::fast_io::details::parallel_io_kernels::stripped_parallel_t<I>>()))
[[nodiscard]] inline ::fast_io::async::task<void> scan(I &&in, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::details::parallel_async_io_kernels::offload_coro_stream_scan(
		::std::forward<I>(in), ::std::forward<Args>(args)...);
}

template <typename I, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<I, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_input_endpoint<I>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<I, Args...>)
inline void scan(I &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::scan error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, or fpos).");

template <typename I, typename... Args>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<I, Args...> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_input_endpoint<I>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<I, Args...> &&
			 ::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::transmit_mnp::is_seekable_in_stream<
				 ::fast_io::details::parallel_io_kernels::stripped_parallel_t<I>>())
inline void scan(I &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::scan error: position anchors on a stream (S) require a seekable input stream.");

template <typename I, typename O>
	requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<I, O> &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_input_endpoint<I>() &&
			 ::fast_io::details::parallel_io_kernels::is_parallel_stream_output_endpoint<O>())
[[nodiscard]] inline ::fast_io::async::task<::std::uintmax_t> transmit(I &&in, O &&out) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) sched{::fast_io::details::parallel_io_kernels::extract_parallel_scheduler(in, out)};
	auto const opts{::fast_io::details::parallel_io_kernels::extract_parallel_options(in, out)};
	auto exec{::fast_io::parallel::make_executor_ref(sched)};
	decltype(auto) raw_in{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<I>(in))};
	decltype(auto) raw_out{::fast_io::details::parallel_io_kernels::strip_hints(::std::forward<O>(out))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::std::uintmax_t>>([&]() FAST_IO_ASYNC_THROWS {
		return ::fast_io::details::parallel_async_io_kernels::launch_coro_transmit(
			exec, opts,
			::fast_io::details::parallel_async_io_kernels::capture_endpoint(static_cast<decltype(raw_in)>(raw_in)),
			::fast_io::details::parallel_async_io_kernels::capture_endpoint(static_cast<decltype(raw_out)>(raw_out)));
	});
}

// ---- Unified `mnp`-Driven 9-Way `io::*transmit*` Quadrant (1, 1) ----

#define FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(FUNC_NAME, DEF_MODE, IN_CON, IN_MODEL, OUT_MODEL, EXCLUDE_2ARG_SS)                                                                                                                                                                                                                                      \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                             \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                 \
				 !(EXCLUDE_2ARG_SS && sizeof...(Tail) == 1u &&                                                                                                                                                                                                                                                                                          \
				   (::fast_io::details::parallel_io_kernels::is_parallel_stream_output_endpoint<Tail>() && ...)) &&                                                                                                                                                                                                                                     \
				 ::fast_io::details::parallel_io_kernels::parallel_transmit_plan_v<                                                                                                                                                                                                                                                                     \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 0)                                                                                                                                                                                                                                                                                                              \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                                                                                                                                                                                                             \
	FUNC_NAME(InEp &&in_ep, Tail &&...tail) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                                                                                 \
	{                                                                                                                                                                                                                                                                                                                                                   \
		return ::fast_io::details::parallel_async_io_kernels::offload_coro_mnp_transmit<                                                                                                                                                                                                                                                                \
			::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                     \
			::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                      \
			::fast_io::details::transmit_endpoint_model::OUT_MODEL>(                                                                                                                                                                                                                                                                                    \
			::std::forward<InEp>(in_ep), ::std::forward<Tail>(tail)...);                                                                                                                                                                                                                                                                                \
	}                                                                                                                                                                                                                                                                                                                                                   \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                             \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                 \
				 ::fast_io::details::parallel_io_kernels::parallel_transmit_plan_v<                                                                                                                                                                                                                                                                     \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 1)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");                                                                             \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                             \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                 \
				 ::fast_io::details::parallel_io_kernels::parallel_transmit_plan_v<                                                                                                                                                                                                                                                                     \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 3)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) from segment 2 onward.");                                                                                                      \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                             \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                 \
				 ::fast_io::details::parallel_io_kernels::parallel_transmit_plan_v<                                                                                                                                                                                                                                                                     \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 4)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid from segment 2 onward.");                                                                                                         \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                             \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                 \
				 ::fast_io::details::parallel_io_kernels::parallel_transmit_plan_v<                                                                                                                                                                                                                                                                     \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 5)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: bounded region I/O (R) endpoints require a mandatory single-argument region_coordinate anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)).");                                                                                                                                 \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                             \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                 \
				 ::fast_io::details::parallel_io_kernels::parallel_transmit_plan_v<                                                                                                                                                                                                                                                                     \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 6)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: malformed transmit arguments (bare integer offsets are forbidden — wrap offsets in mnp::beg/dev_cur/task_cur/end/fpos; mid-call single anchors on 2-positioned pairs must use mnp::src_pos/mnp::dst_pos or paired (in_pos, out_pos); *_some/*_all segments require a byte count)."); \
	template <::fast_io::details::parallel_async_io_kernels::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                             \
		requires(::fast_io::details::parallel_async_io_kernels::async_parallel_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                 \
				 ::fast_io::details::parallel_io_kernels::parallel_transmit_plan_v<                                                                                                                                                                                                                                                                     \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 7)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: position anchors on a stream (S) endpoint require a seekable stream.")

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(transmit, until_eof, par_stream_in_ep, stream, stream, true);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(transmit_some, some, par_stream_in_ep, stream, stream, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(transmit_all, all, par_stream_in_ep, stream, stream, false);

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(sptransmit, until_eof, par_stream_in_ep, stream, positioned, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(sptransmit_some, some, par_stream_in_ep, stream, positioned, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(sptransmit_all, all, par_stream_in_ep, stream, positioned, false);

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(srtransmit, until_eof, par_stream_in_ep, stream, region, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(srtransmit_some, some, par_stream_in_ep, stream, region, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(srtransmit_all, all, par_stream_in_ep, stream, region, false);

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(pstransmit, until_eof, par_pos_byte_in_ep, positioned, stream, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(pstransmit_some, some, par_pos_byte_in_ep, positioned, stream, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(pstransmit_all, all, par_pos_byte_in_ep, positioned, stream, false);

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(pptransmit, until_eof, par_pos_byte_in_ep, positioned, positioned, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(pptransmit_some, some, par_pos_byte_in_ep, positioned, positioned, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(pptransmit_all, all, par_pos_byte_in_ep, positioned, positioned, false);

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(prtransmit, until_eof, par_pos_byte_in_ep, positioned, region, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(prtransmit_some, some, par_pos_byte_in_ep, positioned, region, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(prtransmit_all, all, par_pos_byte_in_ep, positioned, region, false);

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rstransmit, until_eof, par_reg_byte_in_ep, region, stream, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rstransmit_some, some, par_reg_byte_in_ep, region, stream, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rstransmit_all, all, par_reg_byte_in_ep, region, stream, false);

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rptransmit, until_eof, par_reg_byte_in_ep, region, positioned, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rptransmit_some, some, par_reg_byte_in_ep, region, positioned, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rptransmit_all, all, par_reg_byte_in_ep, region, positioned, false);

FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rrtransmit, until_eof, par_reg_byte_in_ep, region, region, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rrtransmit_some, some, par_reg_byte_in_ep, region, region, false);
FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY(rrtransmit_all, all, par_reg_byte_in_ep, region, region, false);

#undef FAST_IO_ASYNC_PAR_IO_MNP_TRANSMIT_ENTRY

} // namespace io

} // namespace fast_io
