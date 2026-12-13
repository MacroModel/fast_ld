#pragma once

/**
 * @file freestanding_impl/async/positioned_region.h
 * @brief Quadrant (1, 0) Asynchronous Positioned (P), Bounded Region (R),
 *        and Unified 9-Way Transmit operations (`mnp::async`, without `mnp::parallel*`).
 *
 * Guarantees:
 *  - Zero-allocation batchable awaiters for contiguous regions, `basic_file_*region`
 *    windows, and `native_positioned_{input,output}` rings (`io_uring` / `IoRing` / `IOCP`).
 *  - Nested-safe `wait_all`: bypasses root `scheduler loop{}` batching whenever
 *    `details::current_loop != nullptr` so nested coroutine `wait_all` stays isolated.
 *  - Strict Region [0, region_size) bounds enforced before submitting SQEs or writing
 *    a single byte, even across issue-time `mnp::strvw` freezing, `async_print_producer`,
 *    `async_scan_consumer`, and stateful transcoder chains (`rprint` / `rscan` / `rtranscode`).
 *  - Herbceptions-first error delivery (`FAST_IO_ASYNC_THROWS` + `raise_region_*`).
 */

namespace fast_io::async
{

namespace details
{

enum class async_region_error_kind : unsigned char
{
	none = 0,
	overflow = 1,
	eof = 2,
	invalid = 3
};

[[noreturn]]
#if __has_cpp_attribute(__gnu__::__cold__)
[[__gnu__::__cold__]]
#endif
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif defined(_MSC_VER) && !defined(__clang__) && __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline void raise_async_region_error(async_region_error_kind kind) FAST_IO_ASYNC_THROWS
{
	switch (kind)
	{
	case async_region_error_kind::overflow:
		::fast_io::details::raise_region_overflow();
	case async_region_error_kind::eof:
		::fast_io::details::raise_region_eof();
	case async_region_error_kind::invalid:
	default:
		::fast_io::details::raise_region_invalid();
	}
}

template <typename T>
[[nodiscard]] inline constexpr decltype(auto) unwrap_async_operand(T &&value) noexcept
{
	if constexpr (annotated_operand<T>)
	{
		return unwrap_async_operand(value_operand(static_cast<T &&>(value)));
	}
	else
	{
		return static_cast<T &&>(value);
	}
}

template <typename T>
using unwrapped_async_t = ::std::remove_cvref_t<decltype(unwrap_async_operand(::std::declval<T>()))>;

template <typename Raw>
concept has_native_region_file_handle = requires(Raw &r) {
	r.native_observer();
	{ r.file_offset() } -> ::std::convertible_to<::std::uint_least64_t>;
	{ region_size_define(r) } -> ::std::convertible_to<::std::size_t>;
};

template <typename Awaiter>
inline auto join_positioned_region_awaiter(Awaiter &op) FAST_IO_ASYNC_THROWS -> task<decltype(op.await_resume())>
{
	co_return co_await op;
}

template <typename Fn>
struct immediate_positioned_region_awaiter
{
	Fn fn;

	static constexpr bool is_batchable_positioned_region_awaiter{true};

	constexpr void prepare_batch_scheduler() const noexcept
	{
	}

	constexpr bool start_in_batch() noexcept
	{
		return false;
	}

	constexpr bool await_ready() const noexcept
	{
		return true;
	}

	constexpr void await_suspend(::std::coroutine_handle<>) const noexcept
	{
	}

	constexpr decltype(auto) await_resume() FAST_IO_ASYNC_THROWS
	{
		return fn();
	}

	constexpr decltype(auto) get() FAST_IO_ASYNC_THROWS
	{
		return await_resume();
	}
};

template <typename Owner, typename InnerFactory>
struct owning_positioned_region_awaiter
{
	Owner owned_ep;
	using inner_type = decltype(::std::declval<InnerFactory &>()(owned_ep));
	inner_type inner;

	static constexpr bool is_batchable_positioned_region_awaiter{true};

	constexpr owning_positioned_region_awaiter(Owner &&own, InnerFactory fn) noexcept
		: owned_ep(static_cast<Owner &&>(own)),
		  inner(fn(owned_ep))
	{
	}

	void prepare_batch_scheduler() const noexcept
	{
		if constexpr (requires { inner.prepare_batch_scheduler(); })
		{
			inner.prepare_batch_scheduler();
		}
	}

	bool start_in_batch() noexcept
	{
		if constexpr (requires { inner.start_in_batch(); })
		{
			return inner.start_in_batch();
		}
		else
		{
			return false;
		}
	}

	constexpr bool await_ready() noexcept(noexcept(inner.await_ready()))
	{
		return inner.await_ready();
	}

	template <typename Promise>
	auto await_suspend(::std::coroutine_handle<Promise> handle) noexcept(noexcept(inner.await_suspend(handle)))
	{
		return inner.await_suspend(handle);
	}

	decltype(auto) await_resume() FAST_IO_ASYNC_THROWS
	{
		return inner.await_resume();
	}

	decltype(auto) get() FAST_IO_ASYNC_THROWS
	{
		return join_positioned_region_awaiter(*this).get();
	}
};

template <typename Dev, typename Mk>
[[nodiscard]] inline constexpr auto wrap_async_endpoint_awaiter(Dev &&dev, Mk &&mk) noexcept
{
	decltype(auto) raw{unwrap_async_operand(static_cast<Dev &&>(dev))};
	if constexpr (::std::is_lvalue_reference_v<decltype(raw)>)
	{
		return mk(raw);
	}
	else
	{
		return owning_positioned_region_awaiter<::std::remove_cvref_t<decltype(raw)>, ::std::decay_t<Mk>>{
			static_cast<decltype(raw)>(raw), static_cast<Mk &&>(mk)};
	}
}

[[nodiscard]] inline constexpr async_region_error_kind
validate_positioned_some_coord(::fast_io::intfpos_t off, async_region_error_kind err,
							   ::fast_io::seekdir sd) noexcept
{
	if (err != async_region_error_kind::none)
	{
		return err;
	}
	if (sd == ::fast_io::seekdir::beg)
	{
		return off < 0 ? async_region_error_kind::invalid : async_region_error_kind::none;
	}
	if (sd == ::fast_io::seekdir::cur || sd == ::fast_io::seekdir::end)
	{
		return async_region_error_kind::none;
	}
	return async_region_error_kind::invalid;
}

[[nodiscard]] inline constexpr async_region_error_kind
validate_positioned_all_span(::fast_io::intfpos_t off, ::std::size_t n, async_region_error_kind err,
							 ::fast_io::seekdir sd) noexcept
{
	if (err != async_region_error_kind::none)
	{
		return err;
	}
	constexpr ::std::uint_least64_t max_pos{static_cast<::std::uint_least64_t>((~::std::uint_least64_t{}) >> 1u)};
	if (sd == ::fast_io::seekdir::beg)
	{
		if (off < 0)
		{
			return async_region_error_kind::invalid;
		}
		auto const uoff{static_cast<::std::uint_least64_t>(off)};
		if (uoff > max_pos || n > max_pos - uoff)
		{
			return async_region_error_kind::overflow;
		}
		return async_region_error_kind::none;
	}
	if (sd == ::fast_io::seekdir::cur || sd == ::fast_io::seekdir::end)
	{
		if (off >= 0)
		{
			auto const uoff{static_cast<::std::uint_least64_t>(off)};
			if (uoff > max_pos || n > max_pos - uoff)
			{
				return async_region_error_kind::overflow;
			}
		}
		else
		{
			auto const mag{static_cast<::std::uint_least64_t>(0u) - static_cast<::std::uint_least64_t>(off)};
			if (n > mag && (n - mag) > max_pos)
			{
				return async_region_error_kind::overflow;
			}
		}
		return async_region_error_kind::none;
	}
	return async_region_error_kind::invalid;
}

template <typename Obs, bool IsWrite, bool All>
struct native_positioned_io_awaiter
{
	using ptr_type = ::std::conditional_t<IsWrite, ::std::byte const *, ::std::byte *>;

	static constexpr auto start(Obs &o, ptr_type p, ::std::size_t n, ::fast_io::intfpos_t off,
								::fast_io::seekdir sd) noexcept
	{
		if constexpr (IsWrite)
		{
			return async_pwrite_some_define(o, p, n, off, sd);
		}
		else
		{
			return async_pread_some_define(o, p, n, off, sd);
		}
	}

	using inner_base = decltype(start(::std::declval<Obs &>(), ptr_type{}, ::std::size_t{}, ::fast_io::intfpos_t{},
									  ::fast_io::seekdir::beg));
	using error_type = ::std::remove_cvref_t<decltype(::std::declval<inner_base &>().await_resume().error)>;
	static constexpr bool can_intercept_link{All && ::std::derived_from<inner_base, request_link>};

	struct inner_slot : inner_base
	{
		native_positioned_io_awaiter *owner{};

		constexpr inner_slot(inner_base &&b, native_positioned_io_awaiter *o = nullptr) noexcept
			: inner_base(static_cast<inner_base &&>(b)), owner(o)
		{
		}
	};

	using inner_type = ::std::conditional_t<can_intercept_link, inner_slot, inner_base>;

	static constexpr bool is_batchable_positioned_region_awaiter{true};

	Obs obs;
	ptr_type ptr{};
	::std::size_t count{};
	::fast_io::intfpos_t offset{};
	::fast_io::seekdir sdir{::fast_io::seekdir::beg};
	async_region_error_kind pre_err{async_region_error_kind::none};
	error_type post_err{};
	inner_type inner;

	constexpr native_positioned_io_awaiter(Obs o, ptr_type p, ::std::size_t n, ::fast_io::intfpos_t off,
										   async_region_error_kind err,
										   ::fast_io::seekdir sd) noexcept
		: obs(o),
		  ptr(p),
		  count(n),
		  offset(off),
		  sdir(sd),
		  pre_err(All ? validate_positioned_all_span(off, n, err, sd) : validate_positioned_some_coord(off, err, sd)),
		  inner(start(obs, p, (pre_err == async_region_error_kind::none ? n : 0u),
					  (pre_err == async_region_error_kind::none ? off : 0),
					  (pre_err == async_region_error_kind::none ? sd : ::fast_io::seekdir::beg)))
	{
	}

	bool step_after_completion(::std::coroutine_handle<> cont) noexcept
		requires(can_intercept_link)
	{
		for (;;)
		{
			auto const done{inner.await_resume()};
			if (done.error.raise != nullptr) [[unlikely]]
			{
				post_err = done.error;
				count = 0u;
				return false;
			}
			if (done.transferred >= count) [[likely]]
			{
				count = 0u;
				return false;
			}
			if (done.transferred == 0u) [[unlikely]]
			{
				pre_err = IsWrite ? async_region_error_kind::overflow : async_region_error_kind::eof;
				count = 0u;
				return false;
			}
			::fast_io::intfpos_t next_off{};
			if (done.transferred >
					static_cast<::std::uint_least64_t>(::std::numeric_limits<::fast_io::intfpos_t>::max()) ||
				__builtin_add_overflow(offset, static_cast<::fast_io::intfpos_t>(done.transferred),
									   __builtin_addressof(next_off)) ||
				(sdir == ::fast_io::seekdir::beg && next_off < 0)) [[unlikely]]
			{
				pre_err = async_region_error_kind::overflow;
				count = 0u;
				return false;
			}
			ptr += done.transferred;
			count -= done.transferred;
			offset = next_off;
			inner.~inner_slot();
			::new (static_cast<void *>(::fast_io::freestanding::addressof(inner)))
				inner_slot{start(obs, ptr, count, offset, sdir), this};
			inner.intercept = &on_intercept;
			if (inner.await_suspend(cont))
			{
				return true;
			}
		}
	}

	static bool on_intercept(request_link &link) noexcept
		requires(can_intercept_link)
	{
		auto &slot{static_cast<inner_slot &>(static_cast<inner_base &>(link))};
		return slot.owner->step_after_completion(slot.continuation);
	}

	void prepare_batch_scheduler() const noexcept
	{
		if (pre_err == async_region_error_kind::none && count != 0u)
		{
			activate_scheduler<Obs>();
		}
	}

	bool start_in_batch() noexcept
	{
		if (await_ready())
		{
			return false;
		}
		if constexpr (can_intercept_link)
		{
			inner.owner = this;
			inner.intercept = &on_intercept;
			if (inner.await_suspend(::std::noop_coroutine()))
			{
				return true;
			}
			return step_after_completion(::std::noop_coroutine());
		}
		else
		{
			return inner.await_suspend(::std::noop_coroutine());
		}
	}

	constexpr bool await_ready() noexcept
	{
		return pre_err != async_region_error_kind::none || count == 0u || inner.await_ready();
	}

	template <typename Promise>
	bool await_suspend(::std::coroutine_handle<Promise> handle) noexcept
	{
		if (pre_err != async_region_error_kind::none || count == 0u)
		{
			return false;
		}
		activate_scheduler<Obs>();
		if constexpr (can_intercept_link)
		{
			inner.owner = this;
			inner.intercept = &on_intercept;
			if (inner.await_suspend(handle))
			{
				return true;
			}
			return step_after_completion(handle);
		}
		else
		{
			return inner.await_suspend(handle);
		}
	}

	auto await_resume() FAST_IO_ASYNC_THROWS
	{
		if constexpr (can_intercept_link)
		{
			if (count != 0u && pre_err == async_region_error_kind::none) [[unlikely]]
			{
				(void)step_after_completion(::std::noop_coroutine());
			}
			if (post_err.raise != nullptr) [[unlikely]]
			{
				post_err.raise(post_err.code);
			}
			if (pre_err != async_region_error_kind::none) [[unlikely]]
			{
				raise_async_region_error(pre_err);
			}
			return;
		}
		else
		{
			if (pre_err != async_region_error_kind::none) [[unlikely]]
			{
				raise_async_region_error(pre_err);
			}
			if (count == 0u)
			{
				if constexpr (All)
				{
					return;
				}
				else
				{
					return ::std::size_t{};
				}
			}
			auto const done{inner.await_resume()};
			if (done.error.raise != nullptr) [[unlikely]]
			{
				done.error.raise(done.error.code);
			}
			if constexpr (All)
			{
				if (done.transferred == 0u) [[unlikely]]
				{
					if constexpr (IsWrite)
					{
						::fast_io::details::raise_region_overflow();
					}
					else
					{
						::fast_io::details::raise_region_eof();
					}
				}
				if (done.transferred < count) [[unlikely]]
				{
					auto const next_off{::fast_io::details::positioned_offset_step_add(offset, sdir, done.transferred)};
					if constexpr (IsWrite)
					{
						::fast_io::details::p_write_all_bytes_norm(obs, ptr + done.transferred, ptr + count, next_off, sdir);
					}
					else
					{
						::fast_io::details::p_read_all_bytes_norm(obs, ptr + done.transferred, ptr + count, next_off, sdir);
					}
				}
				return;
			}
			else
			{
				return static_cast<::std::size_t>(done.transferred);
			}
		}
	}

	auto get() FAST_IO_ASYNC_THROWS
	{
		return join_positioned_region_awaiter(*this).get();
	}
};

template <typename Obs, bool IsWrite, bool All>
struct native_scatter_positioned_io_awaiter
{
	static constexpr auto start(Obs &o, ::fast_io::io_scatter_t const *scs, unsigned cnt,
								::fast_io::intfpos_t off, ::fast_io::seekdir sd) noexcept
	{
		if constexpr (IsWrite)
		{
			return async_scatter_pwrite_some_define(o, scs, cnt, off, sd);
		}
		else
		{
			return async_scatter_pread_some_define(o, scs, cnt, off, sd);
		}
	}

	using inner_base = decltype(start(::std::declval<Obs &>(), static_cast<::fast_io::io_scatter_t const *>(nullptr),
									  0u, ::fast_io::intfpos_t{}, ::fast_io::seekdir::beg));
	using error_type = ::std::remove_cvref_t<decltype(::std::declval<inner_base &>().await_resume().error)>;
	static constexpr bool can_intercept_link{All && ::std::derived_from<inner_base, request_link>};

	struct inner_slot : inner_base
	{
		native_scatter_positioned_io_awaiter *owner{};

		constexpr inner_slot(inner_base &&b, native_scatter_positioned_io_awaiter *o = nullptr) noexcept
			: inner_base(static_cast<inner_base &&>(b)), owner(o)
		{
		}
	};

	using inner_type = ::std::conditional_t<can_intercept_link, inner_slot, inner_base>;

	static constexpr bool is_batchable_positioned_region_awaiter{true};

	static constexpr ::std::size_t skip_empty_scatters(::fast_io::io_scatter_t const *scs, ::std::size_t n,
													   ::std::size_t idx, async_region_error_kind err) noexcept
	{
		if (err != async_region_error_kind::none || scs == nullptr)
		{
			return idx;
		}
		while (idx < n && scs[idx].len == 0u)
		{
			++idx;
		}
		return idx;
	}

	static constexpr unsigned compute_batch_n(::std::size_t n, ::std::size_t idx, ::std::size_t tot,
											  async_region_error_kind err) noexcept
	{
		if (err != async_region_error_kind::none || tot == 0u || idx >= n)
		{
			return 0u;
		}
		::std::size_t const rem_sc{n - idx};
		return static_cast<unsigned>(rem_sc > 1024u ? 1024u : rem_sc);
	}

	Obs obs;
	::fast_io::io_scatter_t const *scatters{};
	::std::size_t count{};
	::std::size_t cur_idx{};
	::std::size_t rem_bytes{};
	::fast_io::io_scatter_t partial_iov{};
	bool using_partial{};
	unsigned batch_n{};
	::fast_io::intfpos_t offset{};
	::fast_io::seekdir sdir{::fast_io::seekdir::beg};
	async_region_error_kind pre_err{async_region_error_kind::none};
	error_type post_err{};
	inner_type inner;

	constexpr native_scatter_positioned_io_awaiter(
		Obs o, ::fast_io::io_scatter_t const *scs, ::std::size_t n, ::std::size_t tot, ::fast_io::intfpos_t off,
		async_region_error_kind err,
		::fast_io::seekdir sd) noexcept
		: obs(o),
		  scatters(scs),
		  count(n),
		  cur_idx(All ? skip_empty_scatters(scs, n, 0u, validate_positioned_all_span(off, tot, err, sd)) : 0u),
		  rem_bytes(tot),
		  batch_n(compute_batch_n(
			  n, cur_idx, tot,
			  All ? validate_positioned_all_span(off, tot, err, sd) : validate_positioned_some_coord(off, err, sd))),
		  offset(off),
		  sdir(sd),
		  pre_err(All ? validate_positioned_all_span(off, tot, err, sd) : validate_positioned_some_coord(off, err, sd)),
		  inner(start(obs, (scs != nullptr ? scs + cur_idx : scs), batch_n,
					  (pre_err == async_region_error_kind::none ? off : 0),
					  (pre_err == async_region_error_kind::none ? sd : ::fast_io::seekdir::beg)))
	{
	}

	bool step_after_completion(::std::coroutine_handle<> cont) noexcept
		requires(can_intercept_link)
	{
		for (;;)
		{
			auto const done{inner.await_resume()};
			if (done.error.raise != nullptr) [[unlikely]]
			{
				post_err = done.error;
				batch_n = 0u;
				rem_bytes = 0u;
				return false;
			}
			if (done.transferred >= rem_bytes) [[likely]]
			{
				batch_n = 0u;
				rem_bytes = 0u;
				return false;
			}
			if (done.transferred == 0u) [[unlikely]]
			{
				pre_err = IsWrite ? async_region_error_kind::overflow : async_region_error_kind::eof;
				batch_n = 0u;
				rem_bytes = 0u;
				return false;
			}
			::fast_io::intfpos_t next_off{};
			if (done.transferred >
					static_cast<::std::uint_least64_t>(::std::numeric_limits<::fast_io::intfpos_t>::max()) ||
				__builtin_add_overflow(offset, static_cast<::fast_io::intfpos_t>(done.transferred),
									   __builtin_addressof(next_off)) ||
				(sdir == ::fast_io::seekdir::beg && next_off < 0)) [[unlikely]]
			{
				pre_err = async_region_error_kind::overflow;
				batch_n = 0u;
				rem_bytes = 0u;
				return false;
			}
			rem_bytes -= done.transferred;
			offset = next_off;
			::fast_io::io_scatter_t const *next_scs{};
			if (using_partial)
			{
				if (done.transferred < partial_iov.len)
				{
					partial_iov.base = static_cast<::std::byte const *>(partial_iov.base) + done.transferred;
					partial_iov.len -= done.transferred;
					next_scs = __builtin_addressof(partial_iov);
					batch_n = 1u;
				}
				else
				{
					using_partial = false;
					++cur_idx;
				}
			}
			else
			{
				auto const st{::fast_io::scatter_size_to_status(done.transferred, scatters + cur_idx, batch_n)};
				cur_idx += st.position;
				if (st.position_in_scatter != 0u)
				{
					partial_iov.base = static_cast<::std::byte const *>(scatters[cur_idx].base) + st.position_in_scatter;
					partial_iov.len = scatters[cur_idx].len - st.position_in_scatter;
					using_partial = true;
					next_scs = __builtin_addressof(partial_iov);
					batch_n = 1u;
				}
			}
			if (!using_partial)
			{
				cur_idx = skip_empty_scatters(scatters, count, cur_idx, pre_err);
				::std::size_t const rem_sc{count - cur_idx};
				batch_n = static_cast<unsigned>(rem_sc > 1024u ? 1024u : rem_sc);
				next_scs = scatters + cur_idx;
			}
			inner.~inner_slot();
			::new (static_cast<void *>(::fast_io::freestanding::addressof(inner)))
				inner_slot{start(obs, next_scs, batch_n, offset, sdir), this};
			inner.intercept = &on_intercept;
			if (inner.await_suspend(cont))
			{
				return true;
			}
		}
	}

	static bool on_intercept(request_link &link) noexcept
		requires(can_intercept_link)
	{
		auto &slot{static_cast<inner_slot &>(static_cast<inner_base &>(link))};
		return slot.owner->step_after_completion(slot.continuation);
	}

	void prepare_batch_scheduler() const noexcept
	{
		if (batch_n != 0u)
		{
			activate_scheduler<Obs>();
		}
	}

	bool start_in_batch() noexcept
	{
		if (await_ready())
		{
			return false;
		}
		if constexpr (can_intercept_link)
		{
			inner.owner = this;
			inner.intercept = &on_intercept;
			if (inner.await_suspend(::std::noop_coroutine()))
			{
				return true;
			}
			return step_after_completion(::std::noop_coroutine());
		}
		else
		{
			return inner.await_suspend(::std::noop_coroutine());
		}
	}

	constexpr bool await_ready() noexcept
	{
		return pre_err != async_region_error_kind::none || batch_n == 0u || inner.await_ready();
	}

	template <typename Promise>
	bool await_suspend(::std::coroutine_handle<Promise> handle) noexcept
	{
		if (pre_err != async_region_error_kind::none || batch_n == 0u)
		{
			return false;
		}
		activate_scheduler<Obs>();
		if constexpr (can_intercept_link)
		{
			inner.owner = this;
			inner.intercept = &on_intercept;
			if (inner.await_suspend(handle))
			{
				return true;
			}
			return step_after_completion(handle);
		}
		else
		{
			return inner.await_suspend(handle);
		}
	}

	auto await_resume() FAST_IO_ASYNC_THROWS
	{
		if constexpr (can_intercept_link)
		{
			if (batch_n != 0u && pre_err == async_region_error_kind::none) [[unlikely]]
			{
				(void)step_after_completion(::std::noop_coroutine());
			}
			if (post_err.raise != nullptr) [[unlikely]]
			{
				post_err.raise(post_err.code);
			}
			if (pre_err != async_region_error_kind::none) [[unlikely]]
			{
				raise_async_region_error(pre_err);
			}
			return;
		}
		else
		{
			if (pre_err != async_region_error_kind::none) [[unlikely]]
			{
				raise_async_region_error(pre_err);
			}
			if (batch_n == 0u)
			{
				if constexpr (All)
				{
					return;
				}
				else
				{
					return ::fast_io::io_scatter_status_t{count, 0u};
				}
			}
			auto const done{inner.await_resume()};
			if (done.error.raise != nullptr) [[unlikely]]
			{
				done.error.raise(done.error.code);
			}
			if constexpr (!All)
			{
				return ::fast_io::scatter_size_to_status(done.transferred, scatters, batch_n);
			}
			else
			{
				if (done.transferred == rem_bytes) [[likely]]
				{
					return;
				}
				if (done.transferred == 0u) [[unlikely]]
				{
					if constexpr (IsWrite)
					{
						::fast_io::details::raise_region_overflow();
					}
					else
					{
						::fast_io::details::raise_region_eof();
					}
				}
				auto const st{::fast_io::scatter_size_to_status(done.transferred, scatters, batch_n)};
				::fast_io::intfpos_t next_off{::fast_io::details::positioned_offset_step_add(offset, sdir, done.transferred)};
				::std::size_t idx{st.position};
				if (st.position_in_scatter != 0u)
				{
					::std::size_t const tail_len{scatters[idx].len - st.position_in_scatter};
					if constexpr (IsWrite)
					{
						auto const *tp{static_cast<::std::byte const *>(scatters[idx].base) + st.position_in_scatter};
						::fast_io::details::p_write_all_bytes_norm(obs, tp, tp + tail_len, next_off, sdir);
					}
					else
					{
						auto *tp{static_cast<::std::byte *>(const_cast<void *>(scatters[idx].base)) + st.position_in_scatter};
						::fast_io::details::p_read_all_bytes_norm(obs, tp, tp + tail_len, next_off, sdir);
					}
					next_off = ::fast_io::details::positioned_offset_step_add(next_off, sdir, tail_len);
					++idx;
				}
				if (idx < count)
				{
					if constexpr (IsWrite)
					{
						::fast_io::operations::scatter_pwrite_all_bytes(
							obs, ::fast_io::fpos(next_off, sdir), scatters + idx, count - idx);
					}
					else
					{
						::fast_io::operations::scatter_pread_all_bytes(
							obs, ::fast_io::fpos(next_off, sdir), scatters + idx, count - idx);
					}
				}
			}
		}
	}

	auto get() FAST_IO_ASYNC_THROWS
	{
		return join_positioned_region_awaiter(*this).get();
	}
};

template <typename Obs, bool IsWrite, typename Elem, bool PtrMode = true>
struct native_positioned_ptr_io_awaiter
{
	static constexpr bool is_batchable_positioned_region_awaiter{true};

	native_positioned_io_awaiter<Obs, IsWrite, false> base;
	using elem_ptr_t = ::std::conditional_t<IsWrite, Elem const *, Elem *>;
	elem_ptr_t base_ptr{};

	constexpr native_positioned_ptr_io_awaiter(Obs o, elem_ptr_t bp, ::std::size_t byte_count, ::fast_io::intfpos_t off,
											   async_region_error_kind err,
											   ::fast_io::seekdir sd) noexcept
		: base(o, reinterpret_cast<::std::conditional_t<IsWrite, ::std::byte const *, ::std::byte *>>(bp),
			   byte_count, off, err, sd),
		  base_ptr(bp)
	{
	}

	void prepare_batch_scheduler() const noexcept
	{
		base.prepare_batch_scheduler();
	}

	bool start_in_batch() noexcept
	{
		return base.start_in_batch();
	}

	constexpr bool await_ready() noexcept
	{
		return base.await_ready();
	}

	template <typename Promise>
	bool await_suspend(::std::coroutine_handle<Promise> handle) noexcept
	{
		return base.await_suspend(handle);
	}

	auto await_resume() FAST_IO_ASYNC_THROWS
	{
		::std::size_t const bytes_done{base.await_resume()};
		::std::size_t const elems_done{bytes_done / sizeof(Elem)};
		if constexpr (PtrMode)
		{
			return base_ptr + elems_done;
		}
		else
		{
			return elems_done;
		}
	}

	auto get() FAST_IO_ASYNC_THROWS
	{
		return join_positioned_region_awaiter(*this).get();
	}
};

template <typename T>
concept batchable_positioned_region_awaiter = requires(T &op) {
	requires T::is_batchable_positioned_region_awaiter;
	{ op.prepare_batch_scheduler() } noexcept;
	{ op.start_in_batch() } noexcept -> ::std::same_as<bool>;
	op.await_resume();
};

template <typename Job>
inline decltype(auto) batch_root(Job &job) FAST_IO_ASYNC_THROWS
{
	if constexpr (batchable_positioned_region_awaiter<Job>)
	{
		return join_positioned_region_awaiter(job);
	}
	else
	{
		return (job);
	}
}

template <::std::integral DefaultChar, typename CleanEp>
consteval auto select_async_char_domain() noexcept
{
	if constexpr (::fast_io::details::is_tx_endpoint_v<CleanEp>)
	{
		return select_async_char_domain<DefaultChar, typename CleanEp::tx_inner_endpoint_type>();
	}
	else if constexpr (::fast_io::details::any_otranscoder_wrapper<CleanEp>)
	{
		if constexpr (requires { typename CleanEp::output_char_type; })
		{
			return ::fast_io::io_type<typename CleanEp::output_char_type>;
		}
		else if constexpr (requires { typename CleanEp::input_char_type; })
		{
			return ::fast_io::io_type<typename CleanEp::input_char_type>;
		}
		else
		{
			return ::fast_io::io_type<DefaultChar>;
		}
	}
	else if constexpr (::fast_io::details::any_itranscoder_wrapper<CleanEp>)
	{
		if constexpr (requires { typename CleanEp::input_char_type; })
		{
			return ::fast_io::io_type<typename CleanEp::input_char_type>;
		}
		else
		{
			return ::fast_io::io_type<DefaultChar>;
		}
	}
	else
	{
		return ::fast_io::io_type<DefaultChar>;
	}
}

template <typename CleanEp>
consteval bool is_async_positioned_print_target() noexcept
{
	if constexpr (::fast_io::details::is_tx_endpoint_v<CleanEp>)
	{
		return is_async_positioned_print_target<typename CleanEp::tx_inner_endpoint_type>();
	}
	else if constexpr (::fast_io::positioned_output_device<CleanEp>)
	{
		return true;
	}
	else if constexpr (::fast_io::details::any_otranscoder_wrapper<CleanEp>)
	{
		return ::fast_io::positioned_output_device<
			decltype(::fast_io::details::region_otranscoder_root(::std::declval<CleanEp &>()))>;
	}
	else
	{
		return false;
	}
}

template <typename CleanEp>
consteval bool is_async_region_print_target() noexcept
{
	if constexpr (::fast_io::details::is_tx_endpoint_v<CleanEp>)
	{
		return is_async_region_print_target<typename CleanEp::tx_inner_endpoint_type>();
	}
	else if constexpr (::fast_io::region_output_device<CleanEp>)
	{
		return true;
	}
	else if constexpr (::fast_io::details::any_otranscoder_wrapper<CleanEp>)
	{
		return ::fast_io::region_output_device<
			decltype(::fast_io::details::region_otranscoder_root(::std::declval<CleanEp &>()))>;
	}
	else
	{
		return false;
	}
}

// =========================================================================
// Async Positioned Read / Write Builders (`P`) & `noexcept` Anchor Resolvers
// =========================================================================

template <::fast_io::region_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr async_region_error_kind
try_resolve_async_region_offset(::std::size_t rsize, Pos const &pos, ::std::size_t &out_off) noexcept
{
	auto const raw_off{::fast_io::details::extract_coordinate_offset(pos)};
	using raw_off_t = ::std::remove_cvref_t<decltype(raw_off)>;
	::fast_io::seekdir const sdir{::fast_io::details::extract_coordinate_seekdir(pos)};
	if (sdir == ::fast_io::seekdir::beg)
	{
		if constexpr (::std::signed_integral<raw_off_t>)
		{
			if (raw_off < 0) [[unlikely]]
			{
				out_off = 0u;
				return async_region_error_kind::invalid;
			}
		}
		if (static_cast<::fast_io::uintfpos_t>(raw_off) > static_cast<::fast_io::uintfpos_t>(rsize)) [[unlikely]]
		{
			out_off = 0u;
			return async_region_error_kind::overflow;
		}
		out_off = static_cast<::std::size_t>(raw_off);
		return async_region_error_kind::none;
	}
	if (sdir == ::fast_io::seekdir::end)
	{
		if constexpr (::std::unsigned_integral<raw_off_t>)
		{
			if (raw_off != 0u) [[unlikely]]
			{
				out_off = 0u;
				return async_region_error_kind::overflow;
			}
			out_off = rsize;
			return async_region_error_kind::none;
		}
		else
		{
			::fast_io::uintfpos_t const neg_mag{
				static_cast<::fast_io::uintfpos_t>(0u) - static_cast<::fast_io::uintfpos_t>(raw_off)};
			if (raw_off > 0 || neg_mag > static_cast<::fast_io::uintfpos_t>(rsize)) [[unlikely]]
			{
				out_off = 0u;
				return async_region_error_kind::overflow;
			}
			out_off = rsize - static_cast<::std::size_t>(neg_mag);
			return async_region_error_kind::none;
		}
	}
	out_off = 0u;
	return async_region_error_kind::invalid;
}

template <bool IsWrite, typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline async_region_error_kind
try_resolve_async_positioned_pair(Dev &raw, Pos const &pos, ::fast_io::intfpos_t &out_off,
								  ::fast_io::seekdir &out_sdir) noexcept
{
	auto const raw_off{::fast_io::details::extract_coordinate_offset(pos)};
	using raw_off_t = ::std::remove_cvref_t<decltype(raw_off)>;
	::fast_io::seekdir const sdir{::fast_io::details::extract_coordinate_seekdir(pos)};
	if (sdir == ::fast_io::seekdir::beg)
	{
		if constexpr (::std::signed_integral<raw_off_t>)
		{
			if (raw_off < 0) [[unlikely]]
			{
				out_off = 0;
				out_sdir = ::fast_io::seekdir::beg;
				return async_region_error_kind::invalid;
			}
		}
		constexpr ::fast_io::uintfpos_t max_pos{
			static_cast<::fast_io::uintfpos_t>(::std::numeric_limits<::fast_io::intfpos_t>::max())};
		if (static_cast<::fast_io::uintfpos_t>(raw_off) > max_pos) [[unlikely]]
		{
			out_off = 0;
			out_sdir = ::fast_io::seekdir::beg;
			return async_region_error_kind::overflow;
		}
		out_off = static_cast<::fast_io::intfpos_t>(raw_off);
		out_sdir = ::fast_io::seekdir::beg;
		return async_region_error_kind::none;
	}
	if (sdir != ::fast_io::seekdir::cur && sdir != ::fast_io::seekdir::end) [[unlikely]]
	{
		out_off = 0;
		out_sdir = ::fast_io::seekdir::beg;
		return async_region_error_kind::invalid;
	}
#if defined(__HERBCEPTIONS__)
	try
	{
		auto const pair{::fast_io::details::pin_positioned_device_pair<IsWrite>(raw, pos)};
		out_off = pair.off;
		out_sdir = pair.sdir;
		return async_region_error_kind::none;
	}
	catch throws(::std::error err_v)
	{
		out_off = 0;
		out_sdir = ::fast_io::seekdir::beg;
		return err_v == ::std::parse_errc::overflow ? async_region_error_kind::overflow : async_region_error_kind::invalid;
	}
#elif defined(__cpp_exceptions) || defined(_CPPUNWIND)
	try
	{
		auto const pair{::fast_io::details::pin_positioned_device_pair<IsWrite>(raw, pos)};
		out_off = pair.off;
		out_sdir = pair.sdir;
		return async_region_error_kind::none;
	}
	catch (::fast_io::error err_v)
	{
		out_off = 0;
		out_sdir = ::fast_io::seekdir::beg;
		return (err_v.domain == ::fast_io::parse_domain_value &&
				err_v.code == static_cast<::std::uintptr_t>(::fast_io::parse_code::overflow))
				   ? async_region_error_kind::overflow
				   : async_region_error_kind::invalid;
	}
#else
	auto const pair{::fast_io::details::pin_positioned_device_pair<IsWrite>(raw, pos)};
	out_off = pair.off;
	out_sdir = pair.sdir;
	return async_region_error_kind::none;
#endif
}

template <bool IsWrite, typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline async_region_error_kind
try_resolve_async_positioned_offset(Dev &raw, Pos const &pos, ::fast_io::intfpos_t &out_off) noexcept
{
	::fast_io::seekdir sd{::fast_io::seekdir::beg};
	auto const err{try_resolve_async_positioned_pair<IsWrite>(raw, pos, out_off, sd)};
	if (err != async_region_error_kind::none)
	{
		return err;
	}
	if (sd != ::fast_io::seekdir::beg) [[unlikely]]
	{
		out_off = 0;
		return async_region_error_kind::invalid;
	}
	return async_region_error_kind::none;
}

template <typename Obs, bool IsWrite, bool All, bool PtrMode, ::fast_io::details::region_value_type Elem>
[[nodiscard]] inline auto make_native_or_immediate_pos_elem_op(
	Obs obs, ::std::conditional_t<IsWrite, Elem const *, Elem *> ptr,
	::std::size_t count, ::fast_io::intfpos_t offset, bool check_ptr_range,
	async_region_error_kind pre_pos_err,
	::fast_io::seekdir sdir) noexcept
{
	::std::size_t req_bytes{};
	bool const ok_off{
		(sdir == ::fast_io::seekdir::beg ? (offset >= 0)
										 : (sdir == ::fast_io::seekdir::cur || sdir == ::fast_io::seekdir::end)) &&
		(!(!PtrMode && count != 0u) || ptr != nullptr)};
	bool const ok_mul{::fast_io::details::region_checked_mul(count, sizeof(Elem), req_bytes) &&
					  (!check_ptr_range || ::fast_io::details::region_pointer_add_valid(ptr, count))};
	async_region_error_kind const base_err{
		pre_pos_err != async_region_error_kind::none
			? pre_pos_err
			: (!ok_off ? async_region_error_kind::invalid
					   : (!ok_mul ? async_region_error_kind::overflow
								  : async_region_error_kind::none))};
	async_region_error_kind const err{
		All ? validate_positioned_all_span(offset, req_bytes, base_err, sdir)
			: validate_positioned_some_coord(offset, base_err, sdir)};
	if constexpr ((IsWrite ? native_positioned_output<Obs> : native_positioned_input<Obs>))
	{
		auto *bp{reinterpret_cast<::std::conditional_t<IsWrite, ::std::byte const *, ::std::byte *>>(ptr)};
		if constexpr (All)
		{
			return native_positioned_io_awaiter<Obs, IsWrite, true>{
				obs, bp, (err == async_region_error_kind::none ? req_bytes : 0u),
				(err == async_region_error_kind::none ? offset : 0), err, sdir};
		}
		else if constexpr (::std::same_as<Elem, ::std::byte> && !PtrMode)
		{
			return native_positioned_io_awaiter<Obs, IsWrite, false>{
				obs, bp, (err == async_region_error_kind::none ? req_bytes : 0u),
				(err == async_region_error_kind::none ? offset : 0), err, sdir};
		}
		else
		{
			return native_positioned_ptr_io_awaiter<Obs, IsWrite, Elem, PtrMode>{
				obs, ptr, (err == async_region_error_kind::none ? req_bytes : 0u),
				(err == async_region_error_kind::none ? offset : 0), err, sdir};
		}
	}
	else
	{
		auto fn = [obs, ptr, offset, sdir, err, req_bytes]() mutable FAST_IO_ASYNC_THROWS {
			if (err != async_region_error_kind::none) [[unlikely]]
			{
				raise_async_region_error(err);
			}
			if constexpr (IsWrite)
			{
				auto const *bp{reinterpret_cast<::std::byte const *>(ptr)};
				if constexpr (All)
				{
					::fast_io::details::p_write_all_bytes_n_norm(obs, bp, req_bytes, offset, sdir);
				}
				else
				{
					::std::size_t const done_b{::fast_io::details::p_write_some_bytes_n_norm(obs, bp, req_bytes, offset, sdir)};
					if constexpr (PtrMode)
					{
						return ptr + (done_b / sizeof(Elem));
					}
					else
					{
						return done_b / sizeof(Elem);
					}
				}
			}
			else
			{
				auto *bp{reinterpret_cast<::std::byte *>(ptr)};
				if constexpr (All)
				{
					::fast_io::details::p_read_all_bytes_n_norm(obs, bp, req_bytes, offset, sdir);
				}
				else
				{
					::std::size_t const done_b{::fast_io::details::p_read_some_bytes_n_norm(obs, bp, req_bytes, offset, sdir)};
					if constexpr (PtrMode)
					{
						return ptr + (done_b / sizeof(Elem));
					}
					else
					{
						return done_b / sizeof(Elem);
					}
				}
			}
		};
		return immediate_positioned_region_awaiter<decltype(fn)>{fn};
	}
}

template <bool IsRegion, typename Raw>
[[nodiscard]] inline async_region_error_kind
validate_region_access_bounds(Raw const &raw, ::std::size_t offset, ::std::size_t req_bytes,
							  bool is_write, bool is_all, ::std::size_t &effective_bytes) noexcept
{
	if constexpr (!IsRegion)
	{
		effective_bytes = req_bytes;
		return async_region_error_kind::none;
	}
	else
	{
		::std::size_t const rsize{region_size_define(raw)};
		if (offset > rsize) [[unlikely]]
		{
			effective_bytes = 0u;
			return async_region_error_kind::overflow;
		}
		::std::size_t const avail{rsize - offset};
		if (is_all)
		{
			if (req_bytes > avail) [[unlikely]]
			{
				effective_bytes = 0u;
				return is_write ? async_region_error_kind::overflow : async_region_error_kind::eof;
			}
			effective_bytes = req_bytes;
		}
		else
		{
			effective_bytes = req_bytes < avail ? req_bytes : avail;
		}
		return async_region_error_kind::none;
	}
}

template <bool IsWrite, bool All, bool PtrMode, typename Elem, typename RawReg>
	requires(::std::integral<Elem> || ::std::same_as<::std::remove_cv_t<Elem>, ::std::byte>)
[[nodiscard]] inline auto make_async_region_op(
	RawReg &raw, ::std::size_t offset,
	::std::conditional_t<IsWrite, Elem const *, Elem *> ptr, ::std::size_t count,
	async_region_error_kind pre_pos_err = async_region_error_kind::none) noexcept
{
	::std::size_t req_bytes{};
	bool const mul_ok{::fast_io::details::region_checked_mul(count, sizeof(Elem), req_bytes) &&
					  (PtrMode || (!All && ::std::same_as<Elem, ::std::byte>) ||
					   ::fast_io::details::region_pointer_add_valid(ptr, count))};
	bool const null_bad{count != 0u && ptr == nullptr};
	::std::size_t eff_bytes{};
	async_region_error_kind err{async_region_error_kind::none};
	if (pre_pos_err != async_region_error_kind::none) [[unlikely]]
	{
		err = pre_pos_err;
	}
	else if (null_bad) [[unlikely]]
	{
		err = async_region_error_kind::invalid;
	}
	else if (!mul_ok) [[unlikely]]
	{
		err = async_region_error_kind::overflow;
	}
	else
	{
		err = validate_region_access_bounds<true>(raw, offset, req_bytes, IsWrite, All, eff_bytes);
		if (err == async_region_error_kind::none && sizeof(Elem) > 1u && !All)
		{
			eff_bytes = (eff_bytes / sizeof(Elem)) * sizeof(Elem);
		}
	}

	if constexpr ((IsWrite ? contiguous_output_region<RawReg> : contiguous_input_region<RawReg>))
	{
		using stored_t = ::std::conditional_t<::std::copy_constructible<RawReg>, RawReg, RawReg *>;
		auto get_raw = [](stored_t &s) noexcept -> RawReg & {
			if constexpr (::std::copy_constructible<RawReg>)
			{
				return s;
			}
			else
			{
				return *s;
			}
		};
		stored_t stored{[&]() noexcept -> stored_t {
			if constexpr (::std::copy_constructible<RawReg>)
			{
				return raw;
			}
			else
			{
				return __builtin_addressof(raw);
			}
		}()};
		auto fn = [stored, get_raw, offset, ptr, eff_bytes, err]() mutable FAST_IO_ASYNC_THROWS {
			RawReg &r{get_raw(stored)};
			if (err != async_region_error_kind::none) [[unlikely]]
			{
				raise_async_region_error(err);
			}
			if (eff_bytes != 0u)
			{
				if constexpr (IsWrite)
				{
					::std::byte *dst{::fast_io::details::region_as_byte_ptr(region_output_data_define(r)) + offset};
					::fast_io::details::region_copy_bytes_checked(
						reinterpret_cast<::std::byte const *>(ptr), eff_bytes, dst);
				}
				else
				{
					::std::byte const *src{::fast_io::details::region_as_byte_cptr(region_input_data_define(r)) + offset};
					::fast_io::details::region_copy_bytes_checked(
						src, eff_bytes, reinterpret_cast<::std::byte *>(ptr));
				}
			}
			if constexpr (All)
			{
				return;
			}
			else if constexpr (!PtrMode)
			{
				return eff_bytes / sizeof(Elem);
			}
			else
			{
				return ptr + (eff_bytes / sizeof(Elem));
			}
		};
		return immediate_positioned_region_awaiter<decltype(fn)>{fn};
	}
	else if constexpr (has_native_region_file_handle<RawReg>)
	{
		auto obs{raw.native_observer()};
		using obs_t = decltype(obs);
		::std::uint_least64_t abs_u64{};
		if (!::fast_io::details::region_checked_add_u64(raw.file_offset(), offset, abs_u64) ||
			!::fast_io::details::region_fits_intfpos(abs_u64))
		{
			err = async_region_error_kind::overflow;
		}
		::fast_io::intfpos_t const abs_off{static_cast<::fast_io::intfpos_t>(abs_u64)};
		if constexpr ((IsWrite ? native_positioned_output<obs_t> : native_positioned_input<obs_t>))
		{
			if constexpr (All)
			{
				return native_positioned_io_awaiter<obs_t, IsWrite, true>{
					obs, reinterpret_cast<::std::conditional_t<IsWrite, ::std::byte const *, ::std::byte *>>(ptr),
					eff_bytes, abs_off, err, ::fast_io::seekdir::beg};
			}
			else if constexpr (::std::same_as<Elem, ::std::byte> && !PtrMode)
			{
				return native_positioned_io_awaiter<obs_t, IsWrite, false>{
					obs, reinterpret_cast<::std::conditional_t<IsWrite, ::std::byte const *, ::std::byte *>>(ptr),
					eff_bytes, abs_off, err, ::fast_io::seekdir::beg};
			}
			else
			{
				return native_positioned_ptr_io_awaiter<obs_t, IsWrite, Elem, PtrMode>{
					obs, ptr, eff_bytes, abs_off, err, ::fast_io::seekdir::beg};
			}
		}
		else
		{
			auto fn = [obs, abs_off, ptr, eff_bytes, err]() mutable FAST_IO_ASYNC_THROWS {
				if (err != async_region_error_kind::none) [[unlikely]]
				{
					raise_async_region_error(err);
				}
				if constexpr (All)
				{
					if constexpr (IsWrite)
					{
						::fast_io::details::p_write_all_bytes_n_norm(
							obs, reinterpret_cast<::std::byte const *>(ptr), eff_bytes, abs_off, ::fast_io::seekdir::beg);
					}
					else
					{
						::fast_io::details::p_read_all_bytes_n_norm(
							obs, reinterpret_cast<::std::byte *>(ptr), eff_bytes, abs_off, ::fast_io::seekdir::beg);
					}
					return;
				}
				else
				{
					::std::size_t done_b{};
					if (eff_bytes != 0u)
					{
						if constexpr (IsWrite)
						{
							done_b = ::fast_io::details::p_write_some_bytes_n_norm(
								obs, reinterpret_cast<::std::byte const *>(ptr), eff_bytes, abs_off, ::fast_io::seekdir::beg);
						}
						else
						{
							done_b = ::fast_io::details::p_read_some_bytes_n_norm(
								obs, reinterpret_cast<::std::byte *>(ptr), eff_bytes, abs_off, ::fast_io::seekdir::beg);
						}
					}
					if constexpr (!PtrMode)
					{
						return done_b / sizeof(Elem);
					}
					else
					{
						return ptr + (done_b / sizeof(Elem));
					}
				}
			};
			return immediate_positioned_region_awaiter<decltype(fn)>{fn};
		}
	}
	else
	{
		auto fn = [raw_p = __builtin_addressof(raw), offset, ptr, eff_bytes, err]() FAST_IO_ASYNC_THROWS {
			if (err != async_region_error_kind::none) [[unlikely]]
			{
				raise_async_region_error(err);
			}
			if constexpr (All)
			{
				if constexpr (IsWrite)
				{
					::fast_io::details::r_write_all_bytes_impl(
						*raw_p, offset, reinterpret_cast<::std::byte const *>(ptr),
						reinterpret_cast<::std::byte const *>(ptr) + eff_bytes);
				}
				else
				{
					::fast_io::details::r_read_all_bytes_impl(
						*raw_p, offset, reinterpret_cast<::std::byte *>(ptr),
						reinterpret_cast<::std::byte *>(ptr) + eff_bytes);
				}
				return;
			}
			else
			{
				::std::size_t done_b{};
				if (eff_bytes != 0u)
				{
					if constexpr (IsWrite)
					{
						auto const *bp{reinterpret_cast<::std::byte const *>(ptr)};
						done_b = static_cast<::std::size_t>(
							::fast_io::details::r_write_some_bytes_impl(*raw_p, offset, bp, bp + eff_bytes) - bp);
					}
					else
					{
						auto *bp{reinterpret_cast<::std::byte *>(ptr)};
						done_b = static_cast<::std::size_t>(
							::fast_io::details::r_read_some_bytes_impl(*raw_p, offset, bp, bp + eff_bytes) - bp);
					}
				}
				if constexpr (!PtrMode)
				{
					return done_b / sizeof(Elem);
				}
				else
				{
					return ptr + (done_b / sizeof(Elem));
				}
			}
		};
		return immediate_positioned_region_awaiter<decltype(fn)>{fn};
	}
}

// Helper for `(reg, pos, void *, bytes)` returning `::std::size_t` cleanly without `if constexpr` return-type divergence.
template <bool IsWrite, typename RawReg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline auto make_async_region_byte_count_some_op(
	RawReg &raw, Pos pos,
	::std::conditional_t<IsWrite, void const *, void *> buf, ::std::size_t bytes) noexcept
{
	::std::size_t offset{};
	auto const pre_err{try_resolve_async_region_offset(region_size_define(raw), pos, offset)};
	auto *bp{static_cast<::std::conditional_t<IsWrite, ::std::byte const *, ::std::byte *>>(buf)};
	return make_async_region_op<IsWrite, false, false, ::std::byte>(raw, offset, bp, bytes, pre_err);
}

// =========================================================================
// Low-level Async Raw Chunk Helpers (`co_await` able inside tasks!)
// =========================================================================

template <bool IsAsync, bool IsRegion, typename Ep>
inline task<::std::size_t> async_read_chunk_ep(Ep &ep, ::std::uint_least64_t pos,
											   ::std::byte *dst, ::std::size_t want,
											   ::fast_io::seekdir pos_sdir) FAST_IO_ASYNC_THROWS
{
	if (want == 0u)
	{
		co_return 0u;
	}
	if constexpr (IsAsync)
	{
		if constexpr (IsRegion)
		{
			if constexpr (contiguous_input_region<Ep>)
			{
				::std::size_t const rsize{region_size_define(ep)};
				if (pos >= rsize)
				{
					co_return 0u;
				}
				::std::size_t const take{want < (rsize - static_cast<::std::size_t>(pos)) ? want : (rsize - static_cast<::std::size_t>(pos))};
				::fast_io::details::region_copy_bytes_checked(
					::fast_io::details::region_as_byte_cptr(region_input_data_define(ep)) + static_cast<::std::size_t>(pos),
					take, dst);
				co_return take;
			}
			else if constexpr (has_native_region_file_handle<Ep>)
			{
				::std::size_t const rsize{region_size_define(ep)};
				if (pos >= rsize)
				{
					co_return 0u;
				}
				::std::size_t const avail{rsize - static_cast<::std::size_t>(pos)};
				::std::size_t const take{want < avail ? want : avail};
				auto obs{ep.native_observer()};
				using obs_t = decltype(obs);
				::std::uint_least64_t abs_u64{};
				if (!::fast_io::details::region_checked_add_u64(ep.file_offset(), pos, abs_u64) ||
					!::fast_io::details::region_fits_intfpos(abs_u64)) [[unlikely]]
				{
					::fast_io::details::raise_region_overflow();
				}
				if constexpr (native_positioned_input<obs_t>)
				{
					co_return co_await native_positioned_io_awaiter<obs_t, false, false>{
						obs, dst, take, static_cast<::fast_io::intfpos_t>(abs_u64),
						async_region_error_kind::none, ::fast_io::seekdir::beg};
				}
				else
				{
					co_return co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
						return static_cast<::std::size_t>(
							::fast_io::details::r_read_some_bytes_impl(ep, static_cast<::std::size_t>(pos), dst, dst + take) - dst);
					});
				}
			}
			else
			{
				co_return static_cast<::std::size_t>(
					::fast_io::details::r_read_some_bytes_impl(ep, static_cast<::std::size_t>(pos), dst, dst + want) - dst);
			}
		}
		else if constexpr (positioned_byte_input_device<Ep>)
		{
			decltype(auto) obs{::fast_io::details::positioned_in_normalize(ep)};
			using obs_t = ::std::remove_cvref_t<decltype(obs)>;
			if constexpr (native_positioned_input<obs_t>)
			{
				co_return co_await native_positioned_io_awaiter<obs_t, false, false>{
					obs, dst, want, static_cast<::fast_io::intfpos_t>(pos), async_region_error_kind::none, pos_sdir};
			}
			else
			{
				co_return co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					return static_cast<::std::size_t>(
						::fast_io::details::p_read_some_bytes_norm(
							ep, dst, dst + want, static_cast<::fast_io::intfpos_t>(pos), pos_sdir) -
						dst);
				});
			}
		}
		else
		{
			decltype(auto) inref{::fast_io::operations::input_stream_ref(ep)};
			using inref_t = ::std::remove_cvref_t<decltype(inref)>;
			if constexpr (::fast_io::buffered_stream_input_device<Ep>)
			{
				auto *curr{reinterpret_cast<::std::byte const *>(ibuffer_curr(inref))};
				auto *end{reinterpret_cast<::std::byte const *>(ibuffer_end(inref))};
				::std::size_t const buf_avail{static_cast<::std::size_t>(end - curr)};
				if (buf_avail != 0u)
				{
					::std::size_t const take{want < buf_avail ? want : buf_avail};
					::fast_io::details::region_copy_bytes_checked(curr, take, dst);
					using in_ch = typename inref_t::input_char_type;
					ibuffer_set_curr(inref, reinterpret_cast<in_ch const *>(curr + take));
					co_return take;
				}
			}
			if constexpr (awaitable_input<inref_t>)
			{
				auto res{co_await async_read_some_define(inref, dst, want)};
				if (res.error.raise != nullptr) [[unlikely]]
				{
					res.error.raise(res.error.code);
				}
				co_return static_cast<::std::size_t>(res.transferred);
			}
			else if constexpr (immediate_input<inref_t>)
			{
				co_return static_cast<::std::size_t>(::fast_io::operations::read_some_bytes(inref, dst, dst + want) - dst);
			}
			else
			{
				co_return co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					return static_cast<::std::size_t>(::fast_io::operations::read_some_bytes(inref, dst, dst + want) - dst);
				});
			}
		}
	}
	else
	{
		if constexpr (IsRegion)
		{
			if constexpr (region_byte_input_device<Ep>)
			{
				co_return static_cast<::std::size_t>(
					::fast_io::details::r_read_some_bytes_impl(ep, static_cast<::std::size_t>(pos), dst, dst + want) - dst);
			}
			else
			{
				co_return 0u;
			}
		}
		else if constexpr (positioned_byte_input_device<Ep>)
		{
			co_return static_cast<::std::size_t>(
				::fast_io::details::p_read_some_bytes_norm(
					ep, dst, dst + want, static_cast<::fast_io::intfpos_t>(pos), pos_sdir) -
				dst);
		}
		else if constexpr (stream_input_device<Ep>)
		{
			co_return static_cast<::std::size_t>(
				::fast_io::operations::read_some_bytes(ep, dst, dst + want) - dst);
		}
		else
		{
			co_return 0u;
		}
	}
}

template <bool IsAsync, bool IsRegion, typename Ep>
inline task<void> async_write_all_chunk_ep(Ep &ep, ::std::uint_least64_t pos,
										   ::std::byte const *src, ::std::size_t bytes,
										   ::fast_io::seekdir pos_sdir) FAST_IO_ASYNC_THROWS
{
	if (bytes == 0u)
	{
		co_return;
	}
	if constexpr (IsAsync)
	{
		if constexpr (IsRegion)
		{
			if constexpr (contiguous_output_region<Ep>)
			{
				::std::size_t const rsize{region_size_define(ep)};
				if (!::fast_io::details::region_range_valid(rsize, static_cast<::std::size_t>(pos), bytes)) [[unlikely]]
				{
					::fast_io::details::raise_region_overflow();
				}
				::fast_io::details::region_copy_bytes_checked(
					src, bytes,
					::fast_io::details::region_as_byte_ptr(region_output_data_define(ep)) + static_cast<::std::size_t>(pos));
				co_return;
			}
			else if constexpr (has_native_region_file_handle<Ep>)
			{
				::std::size_t const rsize{region_size_define(ep)};
				if (!::fast_io::details::region_range_valid(rsize, static_cast<::std::size_t>(pos), bytes)) [[unlikely]]
				{
					::fast_io::details::raise_region_overflow();
				}
				auto obs{ep.native_observer()};
				using obs_t = decltype(obs);
				::std::uint_least64_t abs_u64{};
				if (!::fast_io::details::region_checked_add_u64(ep.file_offset(), pos, abs_u64) ||
					!::fast_io::details::region_fits_intfpos(abs_u64)) [[unlikely]]
				{
					::fast_io::details::raise_region_overflow();
				}
				if constexpr (native_positioned_output<obs_t>)
				{
					co_await native_positioned_io_awaiter<obs_t, true, true>{
						obs, src, bytes, static_cast<::fast_io::intfpos_t>(abs_u64),
						async_region_error_kind::none, ::fast_io::seekdir::beg};
					co_return;
				}
				else
				{
					co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
						::fast_io::details::r_write_all_bytes_impl(ep, static_cast<::std::size_t>(pos), src, src + bytes);
					});
					co_return;
				}
			}
			else
			{
				::fast_io::details::r_write_all_bytes_impl(ep, static_cast<::std::size_t>(pos), src, src + bytes);
				co_return;
			}
		}
		else if constexpr (positioned_byte_output_device<Ep>)
		{
			decltype(auto) obs{::fast_io::details::positioned_out_normalize(ep)};
			using obs_t = ::std::remove_cvref_t<decltype(obs)>;
			if constexpr (native_positioned_output<obs_t>)
			{
				co_await native_positioned_io_awaiter<obs_t, true, true>{
					obs, src, bytes, static_cast<::fast_io::intfpos_t>(pos), async_region_error_kind::none, pos_sdir};
				co_return;
			}
			else
			{
				co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					::fast_io::details::p_write_all_bytes_norm(
						ep, src, src + bytes, static_cast<::fast_io::intfpos_t>(pos), pos_sdir);
				});
				co_return;
			}
		}
		else
		{
			decltype(auto) outref{::fast_io::operations::output_stream_ref(ep)};
			using outref_t = ::std::remove_cvref_t<decltype(outref)>;
			if constexpr (awaitable_output<outref_t>)
			{
				::std::size_t rem{bytes};
				::std::byte const *cur_p{src};
				while (rem != 0u)
				{
					auto res{co_await async_write_some_define(outref, cur_p, rem)};
					if (res.error.raise != nullptr) [[unlikely]]
					{
						res.error.raise(res.error.code);
					}
					if (res.transferred == 0u || res.transferred > rem) [[unlikely]]
					{
						raise_invalid_progress(0);
					}
					cur_p += res.transferred;
					rem -= res.transferred;
				}
				co_return;
			}
			else if constexpr (immediate_output<outref_t>)
			{
				::fast_io::operations::write_all_bytes(outref, src, src + bytes);
				co_return;
			}
			else
			{
				co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					::fast_io::operations::write_all_bytes(outref, src, src + bytes);
				});
				co_return;
			}
		}
	}
	else
	{
		if constexpr (IsRegion)
		{
			if constexpr (region_byte_output_device<Ep>)
			{
				::fast_io::details::r_write_all_bytes_impl(ep, static_cast<::std::size_t>(pos), src, src + bytes);
			}
		}
		else if constexpr (positioned_byte_output_device<Ep>)
		{
			::fast_io::details::p_write_all_bytes_norm(
				ep, src, src + bytes, static_cast<::fast_io::intfpos_t>(pos), pos_sdir);
		}
		else if constexpr (stream_output_device<Ep>)
		{
			::fast_io::operations::write_all_bytes(ep, src, src + bytes);
		}
		co_return;
	}
}

// =========================================================================
// Async Scatter Operations (`scatter_p*` / `scatter_r*`)
// =========================================================================

template <bool IsWrite, typename Obs>
inline auto native_scatter_pos_step(Obs &obs, ::fast_io::io_scatter_t const *scs, unsigned cnt,
									::fast_io::intfpos_t off) noexcept
{
	if constexpr (IsWrite)
	{
		return async_scatter_pwrite_some_define(obs, scs, cnt, off, ::fast_io::seekdir::beg);
	}
	else
	{
		return async_scatter_pread_some_define(obs, scs, cnt, off, ::fast_io::seekdir::beg);
	}
}

template <bool IsWrite, bool All, bool IsRegion, typename Raw>
inline auto async_scatter_bytes_impl(capture<Raw> ep_cap, ::std::uint_least64_t offset,
									 ::fast_io::io_scatter_t const *scatters, ::std::size_t n,
									 ::fast_io::seekdir pos_sdir) FAST_IO_ASYNC_THROWS
{
	auto run_scatter_coro = [](capture<Raw> ep, ::std::uint_least64_t off, ::fast_io::io_scatter_t const *scs,
							   ::std::size_t cnt,
							   ::fast_io::seekdir sd) FAST_IO_ASYNC_THROWS -> task<::std::conditional_t<All, void, ::fast_io::io_scatter_status_t>> {
		auto &target{ep.get()};
		using raw_t = ::std::remove_cvref_t<decltype(target)>;
		if constexpr (!IsRegion)
		{
			::fast_io::details::validate_positioned_request_coord(static_cast<::fast_io::intfpos_t>(off), sd);
		}
		else
		{
			::std::size_t const rsize{region_size_define(target)};
			if (off > rsize) [[unlikely]]
			{
				::fast_io::details::raise_region_overflow();
			}
			if constexpr (All)
			{
				::std::size_t total{};
				if (!::fast_io::details::region_checked_scatter_total(scs, cnt, 1u, total) ||
					!::fast_io::details::region_range_valid(rsize, static_cast<::std::size_t>(off), total)) [[unlikely]]
				{
					if (off <= rsize && !IsWrite &&
						::fast_io::details::region_checked_scatter_total(scs, cnt, 1u, total))
					{
						::fast_io::details::raise_region_eof();
					}
					::fast_io::details::raise_region_overflow();
				}
			}
		}
		if (cnt == 0u)
		{
			if constexpr (All)
			{
				co_return;
			}
			else
			{
				co_return ::fast_io::io_scatter_status_t{};
			}
		}
		if (scs == nullptr) [[unlikely]]
		{
			::fast_io::details::raise_region_invalid();
		}

		// Fast path A: Contiguous memory Region (`0` suspensions, direct `region_copy_bytes_checked`)
		if constexpr (IsRegion && (IsWrite ? ::fast_io::contiguous_output_region<raw_t>
										   : ::fast_io::contiguous_input_region<raw_t>))
		{
			if constexpr (All)
			{
				if constexpr (IsWrite)
				{
					::fast_io::operations::scatter_rwrite_all_bytes(
						target, ::fast_io::mnp::beg(static_cast<::std::size_t>(off)), scs, cnt);
				}
				else
				{
					::fast_io::operations::scatter_rread_all_bytes(
						target, ::fast_io::mnp::beg(static_cast<::std::size_t>(off)), scs, cnt);
				}
				co_return;
			}
			else
			{
				if constexpr (IsWrite)
				{
					co_return ::fast_io::operations::scatter_rwrite_some_bytes(
						target, ::fast_io::mnp::beg(static_cast<::std::size_t>(off)), scs, cnt);
				}
				else
				{
					co_return ::fast_io::operations::scatter_rread_some_bytes(
						target, ::fast_io::mnp::beg(static_cast<::std::size_t>(off)), scs, cnt);
				}
			}
		}

		// Fast path B: Bounded `scatter_r{read,write}_some_bytes` on file region via native `READV` / `WRITEV`!
		if constexpr (IsRegion && !All && has_native_region_file_handle<raw_t>)
		{
			auto obs{target.native_observer()};
			using obs_t = ::std::remove_cvref_t<decltype(obs)>;
			if constexpr (IsWrite ? native_scatter_positioned_output<obs_t> : native_scatter_positioned_input<obs_t>)
			{
				::std::uint_least64_t abs_u64{};
				if (!::fast_io::details::region_checked_add_u64(target.file_offset(), off, abs_u64) ||
					!::fast_io::details::region_fits_intfpos(abs_u64)) [[unlikely]]
				{
					::fast_io::details::raise_region_overflow();
				}
				auto const cur_off{static_cast<::fast_io::intfpos_t>(abs_u64)};
				activate_scheduler<obs_t>();
				::std::size_t const avail{region_size_define(target) - static_cast<::std::size_t>(off)};
				::std::size_t idx{};
				while (idx != cnt && scs[idx].len == 0u)
				{
					++idx;
				}
				if (idx == cnt)
				{
					co_return ::fast_io::io_scatter_status_t{cnt, 0u};
				}
				if (avail == 0u)
				{
					co_return ::fast_io::io_scatter_status_t{idx, 0u};
				}
				if (scs[idx].len <= avail)
				{
					::std::size_t full_cnt{1u};
					::std::size_t rem_avail{avail - scs[idx].len};
					while (idx + full_cnt != cnt && full_cnt < 1024u && scs[idx + full_cnt].len <= rem_avail)
					{
						rem_avail -= scs[idx + full_cnt].len;
						++full_cnt;
					}
					::std::uint_least64_t end_u64{};
					if (!::fast_io::details::region_checked_add_u64(
							static_cast<::std::uint_least64_t>(cur_off), avail - rem_avail, end_u64) ||
						!::fast_io::details::region_fits_intfpos(end_u64)) [[unlikely]]
					{
						::fast_io::details::raise_region_overflow();
					}
					auto const res{co_await native_scatter_pos_step<IsWrite>(
						obs, scs + idx, static_cast<unsigned>(full_cnt), cur_off)};
					if (res.error.raise != nullptr) [[unlikely]]
					{
						res.error.raise(res.error.code);
					}
					auto st{::fast_io::scatter_size_to_status(res.transferred, scs + idx, static_cast<unsigned>(full_cnt))};
					st.position += idx;
					co_return st;
				}
				else
				{
					auto *bp{[&]() noexcept {
						if constexpr (IsWrite)
						{
							return static_cast<::std::byte const *>(scs[idx].base);
						}
						else
						{
							return static_cast<::std::byte *>(const_cast<void *>(scs[idx].base));
						}
					}()};
					::std::size_t const got{co_await native_positioned_io_awaiter<obs_t, IsWrite, false>{
						obs, bp, avail, cur_off, async_region_error_kind::none, ::fast_io::seekdir::beg}};
					co_return ::fast_io::io_scatter_status_t{idx, got};
				}
			}
		}

		::std::uint_least64_t cur{off};
		::std::size_t rsize{};
		if constexpr (IsRegion)
		{
			rsize = region_size_define(target);
		}
		::std::size_t i{};
		for (; i != cnt; ++i)
		{
			::std::size_t const len{scs[i].len};
			if (len == 0u)
			{
				continue;
			}
			::std::size_t want{len};
			if constexpr (IsRegion && !All)
			{
				::std::size_t const avail{rsize - static_cast<::std::size_t>(cur)};
				if (avail == 0u)
				{
					co_return ::fast_io::io_scatter_status_t{i, 0u};
				}
				if (want > avail)
				{
					want = avail;
				}
			}
			if constexpr (IsWrite)
			{
				auto const *p{static_cast<::std::byte const *>(scs[i].base)};
				co_await async_write_all_chunk_ep<true, IsRegion>(target, cur, p, want, sd);
				cur += want;
				if constexpr (!All)
				{
					if (want < len)
					{
						co_return ::fast_io::io_scatter_status_t{i, want};
					}
				}
			}
			else
			{
				auto *p{static_cast<::std::byte *>(const_cast<void *>(scs[i].base))};
				::std::size_t done_item{};
				while (done_item < want)
				{
					::std::size_t const got{co_await async_read_chunk_ep<true, IsRegion>(
						target, cur + done_item, p + done_item, want - done_item, sd)};
					done_item += got;
					if (got == 0u)
					{
						if constexpr (All)
						{
							::fast_io::details::raise_region_eof();
						}
						else
						{
							co_return ::fast_io::io_scatter_status_t{i, done_item};
						}
					}
				}
				cur += done_item;
				if constexpr (!All)
				{
					if (want < len)
					{
						co_return ::fast_io::io_scatter_status_t{i, done_item};
					}
				}
			}
		}
		if constexpr (!All)
		{
			co_return ::fast_io::io_scatter_status_t{i, 0u};
		}
	};
	return run_scatter_coro(static_cast<capture<Raw> &&>(ep_cap), offset, scatters, n, pos_sdir);
}

// =========================================================================
// Async Stateful Transcoder Output Stage Chain + Print (`pprint` / `rprint`)
// =========================================================================

template <typename Out>
constexpr ::std::size_t transcoder_chain_depth() noexcept
{
	if constexpr (::fast_io::details::any_otranscoder_wrapper<Out>)
	{
		return 1u + transcoder_chain_depth<::std::remove_cvref_t<decltype(::fast_io::details::transcoder_child_handle(::std::declval<Out &>()))>>();
	}
	else
	{
		return 0u;
	}
}

template <typename Eng>
struct async_otranscoder_stage_slot
{
	using storage_type = ::std::conditional_t<::std::copy_constructible<Eng>, Eng, Eng *>;
	storage_type storage;

	static inline constexpr storage_type init(Eng &e) noexcept
	{
		if constexpr (::std::copy_constructible<Eng>)
		{
			return e;
		}
		else
		{
			return __builtin_addressof(e);
		}
	}

	inline constexpr explicit async_otranscoder_stage_slot(Eng &e) noexcept
		: storage(init(e))
	{}

	[[nodiscard]] inline constexpr Eng &get() noexcept
	{
		if constexpr (::std::copy_constructible<Eng>)
		{
			return storage;
		}
		else
		{
			return *storage;
		}
	}
};

template <typename... Elems>
inline constexpr ::fast_io::containers::tuple<::std::remove_cvref_t<Elems>...>
make_async_stage_tuple(Elems &&...elems) noexcept
{
	if constexpr (sizeof...(Elems) == 0u)
	{
		return {};
	}
	else
	{
		return {{{::fast_io::freestanding::forward<Elems>(elems)}...}};
	}
}

template <typename TupleA, typename TupleB, ::std::size_t... Is, ::std::size_t... Js>
inline auto tuple_cat_two_impl(
	TupleA &&a, TupleB &&b, ::std::index_sequence<Is...>, ::std::index_sequence<Js...>) noexcept
{
	return make_async_stage_tuple(
		get<Is>(::fast_io::freestanding::forward<TupleA>(a))...,
		get<Js>(::fast_io::freestanding::forward<TupleB>(b))...);
}

template <typename TupleA, typename TupleB>
inline auto tuple_cat_two(TupleA &&a, TupleB &&b) noexcept
{
	constexpr ::std::size_t na{::std::tuple_size_v<::std::remove_cvref_t<TupleA>>};
	constexpr ::std::size_t nb{::std::tuple_size_v<::std::remove_cvref_t<TupleB>>};
	return tuple_cat_two_impl(
		::fast_io::freestanding::forward<TupleA>(a),
		::fast_io::freestanding::forward<TupleB>(b),
		::std::make_index_sequence<na>{},
		::std::make_index_sequence<nb>{});
}

template <::std::size_t Depth, typename Out>
inline auto extract_otranscoder_engines(Out &out) noexcept
{
	if constexpr (::fast_io::details::any_otranscoder_wrapper<Out>)
	{
		auto &eng_ref{::fast_io::details::otranscoder_engine_member(out)};
		using eng_t = ::std::remove_cvref_t<decltype(eng_ref)>;
		auto head{make_async_stage_tuple(async_otranscoder_stage_slot<eng_t>{eng_ref})};
		auto tail{extract_otranscoder_engines<Depth - 1u>(::fast_io::details::transcoder_child_handle(out))};
		return tuple_cat_two(::fast_io::freestanding::move(head), ::fast_io::freestanding::move(tail));
	}
	else
	{
		return ::fast_io::containers::tuple<>{};
	}
}

template <::std::size_t StageIdx, ::std::size_t TotalStages, typename EnginesTuple, typename LeafAsyncEmit>
inline void feed_async_otranscoder_stages(
	EnginesTuple &engines, ::std::byte const *f, ::std::byte const *l,
	LeafAsyncEmit &leaf_sink, bool is_finish) FAST_IO_ASYNC_THROWS
{
	if constexpr (StageIdx == TotalStages)
	{
		if (f != l)
		{
			leaf_sink(f, l);
		}
	}
	else
	{
		auto &eng{::fast_io::containers::get<StageIdx>(engines).get()};
		auto next_emit = [&](::std::byte const *ef, ::std::byte const *el) FAST_IO_ASYNC_THROWS {
			feed_async_otranscoder_stages<StageIdx + 1u, TotalStages>(engines, ef, el, leaf_sink, false);
		};
		if (f != l)
		{
			::fast_io::details::drive_region_transcode_bytes<char>(eng, f, l, next_emit, false);
		}
		if (is_finish)
		{
			::fast_io::details::drive_region_transcode_bytes<char>(eng, nullptr, nullptr, next_emit, true);
			auto empty_fin = [&](::std::byte const *, ::std::byte const *) FAST_IO_ASYNC_THROWS {};
			(void)empty_fin;
			feed_async_otranscoder_stages<StageIdx + 1u, TotalStages>(engines, nullptr, nullptr, leaf_sink, true);
		}
	}
}

template <bool Line, bool IsRegion, typename Char, typename RetOffset, typename Ep, typename... Saved,
		  ::std::size_t... I>
inline task<RetOffset> drive_positioned_or_region_print(
	capture<Ep> out_cap, ::std::uint_least64_t start_off,
	::fast_io::containers::tuple<Saved...> saved, ::std::index_sequence<I...>,
	::fast_io::seekdir start_sdir) FAST_IO_ASYNC_THROWS
{
	auto &ep{out_cap.get()};
	using ep_clean_t = ::std::remove_cvref_t<decltype(ep)>;
	constexpr bool is_tx{::fast_io::details::is_tx_endpoint_v<ep_clean_t>};
	decltype(auto) raw_ep{[&]() noexcept -> decltype(auto) {
		if constexpr (is_tx)
		{
			return (ep.get());
		}
		else
		{
			return (ep);
		}
	}()};
	using raw_ep_t = ::std::remove_cvref_t<decltype(raw_ep)>;
	auto &root{::fast_io::details::region_otranscoder_root(raw_ep)};
	constexpr ::std::size_t n_stages{transcoder_chain_depth<raw_ep_t>()};
	auto engines{extract_otranscoder_engines<n_stages>(raw_ep)};

	::std::size_t rsize{};
	if constexpr (IsRegion)
	{
		rsize = region_size_define(root);
		if (start_off > rsize) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
	}
	else
	{
		::fast_io::details::validate_positioned_request_coord(
			static_cast<::fast_io::intfpos_t>(start_off), start_sdir);
	}

	::std::uint_least64_t cur_off{start_off};
	using leaf_char_t = ::std::conditional_t<(n_stages == 0u), Char, char>;
	typename print_record<leaf_char_t>::base leaf_stage_buf;
	auto stage_sink = [&](::std::byte const *ef, ::std::byte const *el) FAST_IO_ASYNC_THROWS {
		::std::size_t const n{static_cast<::std::size_t>(el - ef)};
		if (n == 0u)
		{
			return;
		}
		auto ref{::fast_io::operations::output_stream_ref(leaf_stage_buf)};
		::fast_io::operations::decay::write_all_bytes_decay(ref, ef, el);
	};

	auto flush_staged_leaf = [&]() FAST_IO_ASYNC_THROWS -> task<void> {
		if constexpr (is_tx)
		{
			// Defer physical commit until all async_print_producer fields complete without error!
			co_return;
		}
		else
		{
			auto const *const bptr{reinterpret_cast<::std::byte const *>(leaf_stage_buf.begin_ptr)};
			::std::size_t const n{
				static_cast<::std::size_t>(leaf_stage_buf.curr_ptr - leaf_stage_buf.begin_ptr) * sizeof(leaf_char_t)};
			if (n != 0u)
			{
				if constexpr (IsRegion)
				{
					::std::size_t const avail{rsize - static_cast<::std::size_t>(cur_off)};
					if (n > avail) [[unlikely]]
					{
						if (avail != 0u)
						{
							co_await async_write_all_chunk_ep<true, true>(
								root, cur_off, bptr, avail, ::fast_io::seekdir::beg);
						}
						::fast_io::details::raise_region_overflow();
					}
				}
				else
				{
					(void)::fast_io::details::positioned_offset_step_add(
						static_cast<::fast_io::intfpos_t>(cur_off), start_sdir, n);
				}
				co_await async_write_all_chunk_ep<true, IsRegion>(root, cur_off, bptr, n, start_sdir);
				cur_off += n;
				leaf_stage_buf.curr_ptr = leaf_stage_buf.begin_ptr;
			}
			co_return;
		}
	};

	::fast_io::containers::tuple<typename print_field_cursor<Char, Saved>::type...> cursors{};
	constexpr ::std::size_t capacity{(sizeof(::std::size_t) <= 2u ? 128u : 4096u) / sizeof(Char)};
	Char local[capacity + (Line ? 1u : 0u)];

	for (::std::size_t field{}; field < sizeof...(Saved);)
	{
		::std::size_t used{};
		for (;;)
		{
			context_print_result<Char *> step{};
			auto advance = [&]<::std::size_t N>() FAST_IO_ASYNC_THROWS {
				auto &val{::fast_io::containers::get<N>(saved)};
				auto next{generate_field(::fast_io::containers::get<N>(cursors), val, local + used, local + capacity)};
				step = {next.iter, next.done};
			};
			(void)((field == I && (advance.template operator()<I>(), true)) || ...);
			used = static_cast<::std::size_t>(step.iter - local);
			if (step.done)
			{
				++field;
				if (field == sizeof...(Saved))
				{
					if constexpr (Line)
					{
						local[used++] = ::fast_io::char_literal_v<u8'\n', Char>;
					}
					break;
				}
				if (used >= capacity)
				{
					break;
				}
			}
			else if (used > 0u)
			{
				break;
			}
		}
		if (used != 0u)
		{
			auto const *bf{reinterpret_cast<::std::byte const *>(local)};
			auto const *bl{bf + used * sizeof(Char)};
			if constexpr (n_stages == 0u)
			{
				if constexpr (is_tx)
				{
					stage_sink(bf, bl);
				}
				else
				{
					if constexpr (IsRegion)
					{
						::std::size_t const n{static_cast<::std::size_t>(bl - bf)};
						::std::size_t const avail{rsize - static_cast<::std::size_t>(cur_off)};
						if (n > avail) [[unlikely]]
						{
							if (avail != 0u)
							{
								co_await async_write_all_chunk_ep<true, true>(
									root, cur_off, bf, avail, ::fast_io::seekdir::beg);
							}
							::fast_io::details::raise_region_overflow();
						}
					}
					else
					{
						(void)::fast_io::details::positioned_offset_step_add(
							static_cast<::fast_io::intfpos_t>(cur_off), start_sdir, static_cast<::std::size_t>(bl - bf));
					}
					co_await async_write_all_chunk_ep<true, IsRegion>(
						root, cur_off, bf, static_cast<::std::size_t>(bl - bf), start_sdir);
					cur_off += static_cast<::std::size_t>(bl - bf);
				}
			}
			else
			{
				feed_async_otranscoder_stages<0u, n_stages>(engines, bf, bl, stage_sink, false);
				co_await flush_staged_leaf();
			}
		}
	}
	if constexpr (n_stages != 0u)
	{
		feed_async_otranscoder_stages<0u, n_stages>(engines, nullptr, nullptr, stage_sink, true);
		co_await flush_staged_leaf();
	}
	if constexpr (is_tx)
	{
		print_record<leaf_char_t> final_rec;
		final_rec.adopt(leaf_stage_buf);
		co_return co_await emit_positioned_or_region_record<IsRegion, leaf_char_t, RetOffset>(
			capture<ep_clean_t &>{ep}, start_off, static_cast<print_record<leaf_char_t> &&>(final_rec), start_sdir);
	}
	co_return static_cast<RetOffset>(cur_off);
}

template <typename RetOffset>
inline task<RetOffset> make_ready_offset_task(RetOffset val) noexcept
{
	co_return val;
}

template <bool IsRegion, typename PayloadChar, typename RetOffset, typename EpCap>
inline task<RetOffset> emit_positioned_or_region_record(
	EpCap out_cap, ::std::uint_least64_t start_off, print_record<PayloadChar> record,
	::fast_io::seekdir start_sdir) FAST_IO_ASYNC_THROWS
{
	auto &ep{out_cap.get()};
	using ep_clean_t = ::std::remove_cvref_t<decltype(ep)>;
	constexpr bool is_tx{::fast_io::details::is_tx_endpoint_v<ep_clean_t>};
	decltype(auto) raw_ep{[&]() noexcept -> decltype(auto) {
		if constexpr (is_tx)
		{
			return (ep.get());
		}
		else
		{
			return (ep);
		}
	}()};
	auto &root{::fast_io::details::region_otranscoder_root(raw_ep)};
	::std::size_t rsize{};
	if constexpr (IsRegion)
	{
		rsize = region_size_define(root);
		if (start_off > rsize) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
	}
	else
	{
		::fast_io::details::validate_positioned_request_coord(
			static_cast<::fast_io::intfpos_t>(start_off), start_sdir);
	}

	auto const *const bptr{reinterpret_cast<::std::byte const *>(record.begin())};
	::std::size_t const n{static_cast<::std::size_t>(record.end() - record.begin()) * sizeof(PayloadChar)};
	if (n == 0u)
	{
		if constexpr (is_tx)
		{
			constexpr auto spec{ep_clean_t::spec};
			if constexpr (spec.torn_safe)
			{
				::fast_io::details::raise_region_invalid();
			}
			if constexpr (spec.durability == ::fast_io::tx::durability_mode::pmem_persist)
			{
				::fast_io::details::tx_isa::isa_memory_persist_fence();
			}
			else if constexpr (spec.durability != ::fast_io::tx::durability_mode::none)
			{
				co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					::fast_io::operations::tx::sync(root, spec.durability);
				});
			}
		}
		co_return static_cast<RetOffset>(start_off);
	}
	if constexpr (IsRegion)
	{
		::std::size_t const avail{rsize - static_cast<::std::size_t>(start_off)};
		if (n > avail) [[unlikely]]
		{
			constexpr auto tx_sp{::fast_io::details::extract_tx_spec<ep_clean_t>()};
			if constexpr (is_tx && (tx_sp.atomic_record || tx_sp.torn_safe))
			{
				// L1/L2 Transactional Region Invariant: 0 target bytes dirtied when record exceeds capacity!
				::fast_io::details::raise_region_overflow();
			}
			else
			{
				if (avail != 0u)
				{
					co_await async_write_all_chunk_ep<true, true>(
						root, start_off, bptr, avail, ::fast_io::seekdir::beg);
				}
				::fast_io::details::raise_region_overflow();
			}
		}
		using root_t = ::std::remove_cvref_t<decltype(root)>;
		if constexpr (is_tx)
		{
			constexpr auto spec{ep_clean_t::spec};
			if constexpr (has_native_region_file_handle<root_t>)
			{
				auto nat_obs{root.native_observer()};
				::fast_io::details::basic_tx_endpoint<spec, decltype(nat_obs)> tx_nat{nat_obs};
				auto tx_obs{positioned_output_ref_define(tx_nat)};
				using tx_obs_t = ::std::remove_cvref_t<decltype(tx_obs)>;
				if constexpr (native_positioned_output<tx_obs_t>)
				{
					::std::uint_least64_t abs_u64{};
					if (!::fast_io::details::region_checked_add_u64(root.file_offset(), start_off, abs_u64) ||
						!::fast_io::details::region_fits_intfpos(abs_u64)) [[unlikely]]
					{
						::fast_io::details::raise_region_overflow();
					}
					co_await native_positioned_io_awaiter<tx_obs_t, true, true>{
						tx_obs, bptr, n, static_cast<::fast_io::intfpos_t>(abs_u64),
						async_region_error_kind::none, ::fast_io::seekdir::beg};
					co_return static_cast<RetOffset>(start_off + n);
				}
			}
			co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
				::fast_io::details::basic_tx_endpoint<spec, decltype(root)> root_tx{root};
				::fast_io::operations::rwrite_all_bytes(
					root_tx, ::fast_io::mnp::beg(static_cast<::std::size_t>(start_off)), bptr, bptr + n);
			});
			co_return static_cast<RetOffset>(start_off + n);
		}
		else if constexpr (has_native_region_file_handle<root_t>)
		{
			auto obs{root.native_observer()};
			using obs_t = decltype(obs);
			if constexpr (native_positioned_output<obs_t>)
			{
				::std::uint_least64_t abs_u64{};
				if (!::fast_io::details::region_checked_add_u64(root.file_offset(), start_off, abs_u64) ||
					!::fast_io::details::region_fits_intfpos(abs_u64)) [[unlikely]]
				{
					::fast_io::details::raise_region_overflow();
				}
				co_await native_positioned_io_awaiter<obs_t, true, true>{
					obs, bptr, n, static_cast<::fast_io::intfpos_t>(abs_u64),
					async_region_error_kind::none, ::fast_io::seekdir::beg};
				co_return static_cast<RetOffset>(start_off + n);
			}
		}
	}
	else
	{
		(void)::fast_io::details::positioned_offset_step_add(
			static_cast<::fast_io::intfpos_t>(start_off), start_sdir, n);
		if constexpr (is_tx)
		{
			constexpr auto spec{ep_clean_t::spec};
			::fast_io::details::basic_tx_endpoint<spec, decltype(root)> root_tx{root};
			decltype(auto) obs{::fast_io::details::positioned_out_normalize(root_tx)};
			using obs_t = ::std::remove_cvref_t<decltype(obs)>;
			if constexpr (native_positioned_output<obs_t>)
			{
				co_await native_positioned_io_awaiter<obs_t, true, true>{
					obs, bptr, n, static_cast<::fast_io::intfpos_t>(start_off), async_region_error_kind::none, start_sdir};
				co_return static_cast<RetOffset>(start_off + n);
			}
			co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
				pwrite_all_bytes_overflow_define(
					obs, bptr, bptr + n, static_cast<::fast_io::intfpos_t>(start_off), start_sdir);
			});
			co_return static_cast<RetOffset>(start_off + n);
		}
		else
		{
			decltype(auto) obs{::fast_io::details::positioned_out_normalize(root)};
			using obs_t = ::std::remove_cvref_t<decltype(obs)>;
			if constexpr (native_positioned_output<obs_t>)
			{
				co_await native_positioned_io_awaiter<obs_t, true, true>{
					obs, bptr, n, static_cast<::fast_io::intfpos_t>(start_off), async_region_error_kind::none, start_sdir};
				co_return static_cast<RetOffset>(start_off + n);
			}
		}
	}
	co_await async_write_all_chunk_ep<true, IsRegion>(root, start_off, bptr, n, start_sdir);
	co_return static_cast<RetOffset>(start_off + n);
}

template <bool Line, bool IsRegion, typename DefaultChar, typename Ep, typename Pos, typename... Args>
[[nodiscard]] inline auto issue_positioned_or_region_print(
	Ep &&out, Pos pos, Args &&...args)
{
	using clean_ep = unwrapped_async_t<Ep>;
	using Char = typename decltype(select_async_char_domain<DefaultChar, clean_ep>())::type;
	using ret_t = ::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t>;
	if constexpr (!(annotated_operand<Args> || ...))
	{
		return task_materialize_access::call<task<ret_t>>([&]() FAST_IO_ASYNC_THROWS -> task<ret_t> {
			decltype(auto) clean_fwd{unwrap_async_operand(static_cast<Ep &&>(out))};
			auto &clean_ref{clean_fwd};
			::std::uint_least64_t start_off{};
			::fast_io::seekdir start_sdir{::fast_io::seekdir::beg};
			if constexpr (IsRegion)
			{
				start_off = ::fast_io::details::resolve_rprint_endpoint_offset(clean_ref, pos);
			}
			else
			{
				auto const pair{::fast_io::details::pin_pprint_endpoint_pair(clean_ref, pos)};
				start_off = static_cast<::std::uint_least64_t>(pair.off);
				start_sdir = pair.sdir;
			}
			constexpr bool is_tx{::fast_io::details::is_tx_endpoint_v<clean_ep>};
			decltype(auto) raw_ref{[&]() noexcept -> decltype(auto) {
				if constexpr (is_tx)
				{
					return (clean_ref.get());
				}
				else
				{
					return (clean_ref);
				}
			}()};
			using raw_ep_t = ::std::remove_cvref_t<decltype(raw_ref)>;
			if constexpr (IsRegion)
			{
				auto &root_chk{::fast_io::details::region_otranscoder_root(raw_ref)};
				using root_chk_t = ::std::remove_cvref_t<decltype(root_chk)>;
				if constexpr (contiguous_output_region<raw_ep_t> ||
							  (::fast_io::details::any_otranscoder_wrapper<raw_ep_t> &&
							   contiguous_output_region<root_chk_t>))
				{
					::std::size_t const end_off{::fast_io::details::rprint_region_impl<Line, Char>(
						clean_ref, static_cast<::std::size_t>(start_off), static_cast<Args &&>(args)...)};
					return make_ready_offset_task<ret_t>(static_cast<ret_t>(end_off));
				}
			}

			print_record<Char> record;
			format_fused_print_record<Line, Char>(
				record, text_operand<Char>(value_operand(static_cast<Args &&>(args)))...);

			constexpr ::std::size_t n_stages{transcoder_chain_depth<raw_ep_t>()};
			if constexpr (n_stages == 0u)
			{
				return emit_positioned_or_region_record<IsRegion, Char, ret_t>(
					capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
					start_off, static_cast<print_record<Char> &&>(record), start_sdir);
			}
			else
			{
				typename print_record<char>::base enc_stage;
				auto push_enc = [&](::std::byte const *ef, ::std::byte const *el) FAST_IO_ASYNC_THROWS {
					if (ef != el)
					{
						auto ref{::fast_io::operations::output_stream_ref(enc_stage)};
						::fast_io::operations::decay::write_all_bytes_decay(ref, ef, el);
					}
				};
				auto const *const rf{reinterpret_cast<::std::byte const *>(record.begin())};
				auto const *const rl{reinterpret_cast<::std::byte const *>(record.end())};
				::fast_io::details::region_otranscoder_run_with_stages(
					raw_ref, push_enc, [&](auto &top_sink) FAST_IO_ASYNC_THROWS {
						if (rf != rl)
						{
							top_sink(rf, rl);
						}
					});
				print_record<char> enc_record;
				enc_record.adopt(enc_stage);
				return emit_positioned_or_region_record<IsRegion, char, ret_t>(
					capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
					start_off, static_cast<print_record<char> &&>(enc_record), start_sdir);
			}
		});
	}
	else
	{
		decltype(auto) clean_fwd{unwrap_async_operand(static_cast<Ep &&>(out))};
		return task_materialize_access::call<task<ret_t>>([&]() FAST_IO_ASYNC_THROWS {
			::std::uint_least64_t start_off{};
			::fast_io::seekdir start_sdir{::fast_io::seekdir::beg};
			if constexpr (IsRegion)
			{
				start_off = ::fast_io::details::resolve_rprint_endpoint_offset(clean_fwd, pos);
			}
			else
			{
				auto const pair{::fast_io::details::pin_pprint_endpoint_pair(clean_fwd, pos)};
				start_off = static_cast<::std::uint_least64_t>(pair.off);
				start_sdir = pair.sdir;
			}
			return with_captured_fields<Char>(
				[&](auto &&values) FAST_IO_ASYNC_THROWS {
					return drive_positioned_or_region_print<Line, IsRegion, Char, ret_t>(
						capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
						start_off, static_cast<decltype(values)>(values), ::std::index_sequence_for<Args...>{}, start_sdir);
				},
				static_cast<Args &&>(args)...);
		});
	}
}

// =========================================================================
// Async Scan (`pscan` / `rscan`) — Exact Cursor + `async_scan_consumer`
// =========================================================================

template <typename Char, typename Issue, typename... Args>
inline auto with_bound_scan_fields(Issue issue, Args &&...args) FAST_IO_ASYNC_THROWS
{
	return [&]<::std::size_t... N>(::std::index_sequence<N...>) FAST_IO_ASYNC_THROWS {
		[[maybe_unused]] ::fast_io::containers::tuple<issue_slot<typename bind_field_type<Char, Args>::type>...> slots{};
		(bind_field<Char>(::fast_io::containers::get<N>(slots), static_cast<Args &&>(args)), ...);
		using values = ::fast_io::containers::tuple<typename bind_field_type<Char, Args>::type...>;
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-braces"
#endif
		return issue(values{static_cast<typename bind_field_type<Char, Args>::type &&>(
			::fast_io::containers::get<N>(slots).value)...});
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
	}(::std::index_sequence_for<Args...>{});
}

template <typename T>
struct stageable_scalar_scan_manip_traits
{
	static inline constexpr bool available{false};
};

template <::fast_io::manipulators::scalar_flags Flags, typename Val>
	requires(::std::default_initializable<Val> && ::std::copyable<Val> && !::std::is_const_v<Val>)
struct stageable_scalar_scan_manip_traits<::fast_io::manipulators::scalar_manip_t<Flags, Val &>>
{
	static inline constexpr bool available{true};
	using value_type = Val;
	using manip_type = ::fast_io::manipulators::scalar_manip_t<Flags, Val &>;
};

template <typename T>
struct stageable_param_scan_traits
{
	static inline constexpr bool available{false};
};

template <typename Val>
	requires(::std::default_initializable<Val> && ::std::movable<Val> && !::std::is_const_v<Val>)
struct stageable_param_scan_traits<::fast_io::parameter<Val &>>
{
	static inline constexpr bool available{true};
	using value_type = Val;
	using param_type = ::fast_io::parameter<Val &>;
};

template <typename Binding>
struct sync_scan_stage_slot
{
	using target_ref = decltype(::std::declval<Binding &>().get());
	using raw_target = ::std::remove_cvref_t<target_ref>;
	static inline constexpr bool is_scalar_manip{stageable_scalar_scan_manip_traits<raw_target>::available};
	static inline constexpr bool is_param_wrap{stageable_param_scan_traits<raw_target>::available};
	static inline constexpr bool is_plain_lval{
		!is_scalar_manip && !is_param_wrap &&
		::std::is_lvalue_reference_v<target_ref> &&
		!::std::is_const_v<::std::remove_reference_t<target_ref>> &&
		::std::default_initializable<raw_target> &&
		::std::movable<raw_target>};
	static inline constexpr bool available{is_scalar_manip || is_param_wrap || is_plain_lval};
};

template <typename Binding>
concept stageable_sync_scan_binding = sync_scan_stage_slot<Binding>::available;

template <stageable_sync_scan_binding Binding>
struct sync_scan_staged_value
{
	using traits = sync_scan_stage_slot<Binding>;
	using raw_target = typename traits::raw_target;

	static consteval auto deduce_storage() noexcept
	{
		if constexpr (traits::is_scalar_manip)
		{
			return ::fast_io::io_type<typename stageable_scalar_scan_manip_traits<raw_target>::value_type>;
		}
		else if constexpr (traits::is_param_wrap)
		{
			return ::fast_io::io_type<typename stageable_param_scan_traits<raw_target>::value_type>;
		}
		else
		{
			return ::fast_io::io_type<raw_target>;
		}
	}

	using storage_type = typename decltype(deduce_storage())::type;
	storage_type temp{};

	[[nodiscard]] inline constexpr decltype(auto) staged_arg() noexcept
	{
		if constexpr (traits::is_scalar_manip)
		{
			return typename stageable_scalar_scan_manip_traits<raw_target>::manip_type{temp};
		}
		else if constexpr (traits::is_param_wrap)
		{
			return typename stageable_param_scan_traits<raw_target>::param_type{temp};
		}
		else
		{
			return (temp);
		}
	}

	inline constexpr void commit(Binding &b) noexcept(::std::is_nothrow_move_assignable_v<storage_type>)
	{
		if constexpr (traits::is_scalar_manip || traits::is_param_wrap)
		{
			b.get().reference = ::fast_io::freestanding::move(temp);
		}
		else
		{
			b.get() = ::fast_io::freestanding::move(temp);
		}
	}
};

template <bool IsRegion, typename Char, typename RetOffset, typename Ep, typename... Bindings, ::std::size_t... K>
inline task<RetOffset> drive_unmarked_positioned_or_region_scan(
	capture<Ep> in_cap, ::std::uint_least64_t start_off,
	::fast_io::containers::tuple<Bindings...> bindings, ::std::index_sequence<K...>,
	::fast_io::seekdir start_sdir) FAST_IO_ASYNC_THROWS
{
	auto &ep{in_cap.get()};
	constexpr bool is_transcoded{::fast_io::details::any_itranscoder_wrapper<Ep>};

	if constexpr (IsRegion)
	{
		::std::size_t const rsize{region_size_define(ep)};
		if (start_off > rsize) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
		if constexpr (contiguous_input_region<Ep> && !is_transcoded)
		{
			co_return static_cast<RetOffset>(
				::fast_io::io::rscan<Char>(ep, ::fast_io::mnp::beg(static_cast<::std::size_t>(start_off)),
										   ::fast_io::containers::get<K>(bindings).get()...));
		}
		else if constexpr (!is_transcoded && has_native_region_file_handle<Ep>)
		{
			using obs_t = ::std::remove_cvref_t<decltype(ep.native_observer())>;
			if constexpr (native_positioned_input<obs_t>)
			{
				::std::size_t const avail{rsize - static_cast<::std::size_t>(start_off)};
				constexpr ::std::size_t probe_cap{256u};
				::std::size_t const want{avail < probe_cap ? avail : probe_cap};
				::std::uint_least64_t abs_u64{};
				if (!::fast_io::details::region_checked_add_u64(ep.file_offset(), start_off, abs_u64) ||
					!::fast_io::details::region_fits_intfpos(abs_u64)) [[unlikely]]
				{
					::fast_io::details::raise_region_invalid();
				}
				::std::byte probe_buf[probe_cap];
				::std::size_t const got{
					want == 0u
						? 0u
						: co_await native_positioned_io_awaiter<obs_t, false, false>{
							  ep.native_observer(), probe_buf, want, static_cast<::fast_io::intfpos_t>(abs_u64),
							  async_region_error_kind::none, ::fast_io::seekdir::beg}};
				[[maybe_unused]] ::std::size_t const elems{got / sizeof(Char)};
				auto const *const cptr{reinterpret_cast<Char const *>(probe_buf)};
				if (got == avail || got == 0u)
				{
					::fast_io::basic_ibuffer_view<Char> view{cptr, cptr + elems};
					::fast_io::operations::scan_explicit(view, ::fast_io::containers::get<K>(bindings).get()...);
					::std::size_t const consumed_bytes{
						static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr) * sizeof(Char)};
					co_return static_cast<RetOffset>(start_off + consumed_bytes);
				}
#if defined(__HERBCEPTIONS__) || defined(__cpp_exceptions)
				if constexpr ((stageable_sync_scan_binding<Bindings> && ...))
				{
					::fast_io::containers::tuple<sync_scan_staged_value<Bindings>...> staged{};
					::fast_io::basic_ibuffer_view<Char> view{cptr, cptr + elems};
					bool ok{};
#if defined(__HERBCEPTIONS__)
					try
					{
						::fast_io::operations::scan_explicit(view, ::fast_io::containers::get<K>(staged).staged_arg()...);
						ok = (view.curr_ptr < view.end_ptr);
					}
					catch throws(::std::error)
					{
						ok = false;
					}
#else
					try
					{
						::fast_io::operations::scan_explicit(view, ::fast_io::containers::get<K>(staged).staged_arg()...);
						ok = (view.curr_ptr < view.end_ptr);
					}
					catch (::fast_io::error)
					{
						ok = false;
					}
#endif
					if (ok) [[likely]]
					{
						(::fast_io::containers::get<K>(staged).commit(::fast_io::containers::get<K>(bindings)), ...);
						::std::size_t const consumed_bytes{
							static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr) * sizeof(Char)};
						co_return static_cast<RetOffset>(start_off + consumed_bytes);
					}
				}
#endif
			}
		}
		co_return co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS -> RetOffset {
			return static_cast<RetOffset>(
				::fast_io::io::rscan<Char>(ep, ::fast_io::mnp::beg(static_cast<::std::size_t>(start_off)),
										   ::fast_io::containers::get<K>(bindings).get()...));
		});
	}
	else
	{
		::fast_io::details::validate_positioned_request_coord(
			static_cast<::fast_io::intfpos_t>(start_off), start_sdir);
		if constexpr (!is_transcoded)
		{
			decltype(auto) obs{::fast_io::details::positioned_in_normalize(ep)};
			using obs_t = ::std::remove_cvref_t<decltype(obs)>;
			if constexpr (native_positioned_input<obs_t>)
			{
				constexpr ::std::size_t probe_cap{256u};
				::std::byte probe_buf[probe_cap];
				::std::size_t const got{co_await native_positioned_io_awaiter<obs_t, false, false>{
					obs, probe_buf, probe_cap, static_cast<::fast_io::intfpos_t>(start_off),
					async_region_error_kind::none, start_sdir}};
				[[maybe_unused]] ::std::size_t const elems{got / sizeof(Char)};
				auto const *const cptr{reinterpret_cast<Char const *>(probe_buf)};
				if (got == 0u) [[unlikely]]
				{
					::fast_io::basic_ibuffer_view<Char> view{cptr, cptr};
					::fast_io::operations::scan_explicit(view, ::fast_io::containers::get<K>(bindings).get()...);
					co_return static_cast<RetOffset>(start_off);
				}
#if defined(__HERBCEPTIONS__) || defined(__cpp_exceptions)
				if constexpr ((stageable_sync_scan_binding<Bindings> && ...))
				{
					::fast_io::containers::tuple<sync_scan_staged_value<Bindings>...> staged{};
					::fast_io::basic_ibuffer_view<Char> view{cptr, cptr + elems};
					bool ok{};
#if defined(__HERBCEPTIONS__)
					try
					{
						::fast_io::operations::scan_explicit(view, ::fast_io::containers::get<K>(staged).staged_arg()...);
						ok = (view.curr_ptr < view.end_ptr);
					}
					catch throws(::std::error)
					{
						ok = false;
					}
#else
					try
					{
						::fast_io::operations::scan_explicit(view, ::fast_io::containers::get<K>(staged).staged_arg()...);
						ok = (view.curr_ptr < view.end_ptr);
					}
					catch (::fast_io::error)
					{
						ok = false;
					}
#endif
					if (ok) [[likely]]
					{
						(::fast_io::containers::get<K>(staged).commit(::fast_io::containers::get<K>(bindings)), ...);
						::std::size_t const consumed_bytes{
							static_cast<::std::size_t>(view.curr_ptr - view.begin_ptr) * sizeof(Char)};
						co_return static_cast<RetOffset>(::fast_io::details::positioned_offset_step_add(
							static_cast<::fast_io::intfpos_t>(start_off), start_sdir, consumed_bytes));
					}
				}
#endif
			}
		}
		co_return co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS -> RetOffset {
			return static_cast<RetOffset>(
				::fast_io::io::pscan<Char>(ep, ::fast_io::fpos(static_cast<::fast_io::intfpos_t>(start_off), start_sdir),
										   ::fast_io::containers::get<K>(bindings).get()...));
		});
	}
}

template <bool IsRegion, typename Char, typename RetOffset, typename Ep, typename... Bindings,
		  ::std::size_t... K, bool... Marked>
inline task<RetOffset> drive_positioned_or_region_scan(
	capture<Ep> in_cap, ::std::uint_least64_t start_off,
	::fast_io::containers::tuple<Bindings...> bindings, ::std::index_sequence<K...>,
	::std::integer_sequence<bool, Marked...>,
	::fast_io::seekdir start_sdir) FAST_IO_ASYNC_THROWS
{
	auto &ep{in_cap.get()};
	constexpr bool is_transcoded{::fast_io::details::any_itranscoder_wrapper<Ep>};
	static constexpr bool adapted[]{Marked..., false};

	if constexpr (IsRegion)
	{
		::std::size_t const rsize{region_size_define(ep)};
		if (start_off > rsize) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
	}
	else
	{
		::fast_io::details::validate_positioned_request_coord(
			static_cast<::fast_io::intfpos_t>(start_off), start_sdir);
	}

	// Sliding async input window supporting both `async_scan_consumer` and exact-cursor synchronous scan fields.
	::fast_io::containers::tuple<typename field_cursor<Char, Bindings>::type...> cursors{};
	constexpr ::std::size_t win_bytes{4096u};
	::std::byte buf[win_bytes];
	::std::size_t buf_curr{};
	::std::size_t buf_end{};
	::std::uint_least64_t next_fetch_off{start_off};
	::std::uint_least64_t consumed_total{};
	::std::size_t rsize{};
	if constexpr (IsRegion)
	{
		rsize = region_size_define(ep);
	}
	bool eof{false};

	auto async_refill_buf = [&]() FAST_IO_ASYNC_THROWS -> task<bool> {
		if (buf_curr < buf_end)
		{
			co_return true;
		}
		if (eof)
		{
			co_return false;
		}
		buf_curr = 0u;
		buf_end = 0u;
		if constexpr (is_transcoded)
		{
			auto &child{::fast_io::details::transcoder_child_handle(ep)};
			auto &eng{::fast_io::details::itranscoder_engine_member(ep)};
			::std::size_t got{co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
				auto pull_src{::fast_io::details::make_itranscoder_pull_source<IsRegion>(
					child, static_cast<::fast_io::intfpos_t>(next_fetch_off), rsize,
					IsRegion ? ::fast_io::seekdir::beg : start_sdir)};
				::fast_io::details::itranscoder_window_reader<::std::byte, IsRegion, decltype(pull_src), ::std::remove_cvref_t<decltype(eng)>> rdr{
					::fast_io::freestanding::move(pull_src), eng, next_fetch_off, rsize};
				::std::size_t const n{rdr.pull_bytes(buf, win_bytes)};
				next_fetch_off = static_cast<::std::uint_least64_t>(rdr.next_raw_off);
				return n;
			})};
			buf_end = got;
			eof = (got == 0u);
			co_return !eof;
		}
		else
		{
			::std::size_t want{win_bytes};
			if constexpr (IsRegion)
			{
				::std::size_t const avail{
					next_fetch_off < rsize ? static_cast<::std::size_t>(rsize - static_cast<::std::size_t>(next_fetch_off)) : 0u};
				if (avail == 0u)
				{
					eof = true;
					co_return false;
				}
				if (want > avail)
				{
					want = avail;
				}
			}
			::std::size_t const got{co_await async_read_chunk_ep<true, IsRegion>(ep, next_fetch_off, buf, want, start_sdir)};
			next_fetch_off += got;
			buf_end = got;
			eof = (got == 0u);
			co_return !eof;
		}
	};

	for (::std::size_t field{}; field < sizeof...(Bindings); ++field)
	{
		if (adapted[field])
		{
			for (;;)
			{
				if (!eof && buf_curr == buf_end)
				{
					(void)(co_await async_refill_buf());
				}
				auto const *first{reinterpret_cast<Char const *>(buf + buf_curr)};
				auto const *last{reinterpret_cast<Char const *>(buf + buf_end)};
				::fast_io::parse_code code{};
				auto step_fn = [&]<::std::size_t N>() FAST_IO_ASYNC_THROWS {
					if constexpr (adapted[N])
					{
						auto &b{::fast_io::containers::get<N>(bindings)};
						auto &st{::fast_io::containers::get<N>(cursors)};
						auto res{advance_bound_scan<Char>(st, b, first, last, eof && first == last)};
						code = res.code;
						::std::size_t const used_b{static_cast<::std::size_t>(res.iter - first) * sizeof(Char)};
						buf_curr += used_b;
						consumed_total += used_b;
					}
				};
				(void)((field == K && (step_fn.template operator()<K>(), true)) || ...);
				if (code == ::fast_io::parse_code::partial && !(eof && buf_curr == buf_end))
				{
					// Shift unread tail to front to gather remaining bytes for split tokens.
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
						if constexpr (IsRegion)
						{
							::std::size_t const avail{next_fetch_off < rsize ? (rsize - static_cast<::std::size_t>(next_fetch_off)) : 0u};
							if (want > avail)
							{
								want = avail;
							}
						}
						if (want != 0u && !is_transcoded)
						{
							::std::size_t const got{
								co_await async_read_chunk_ep<true, IsRegion>(ep, next_fetch_off, buf + rem, want, start_sdir)};
							next_fetch_off += got;
							buf_end = rem + got;
							if (got == 0u)
							{
								eof = true;
							}
						}
						else if (want == 0u)
						{
							eof = true;
						}
					}
					continue;
				}
				if (code == ::fast_io::parse_code::ok)
				{
					auto commit_fn = [&]<::std::size_t N>() FAST_IO_ASYNC_THROWS {
						if constexpr (adapted[N])
						{
							auto &b{::fast_io::containers::get<N>(bindings)};
							async_scan_commit_define(::fast_io::io_reserve_type<Char, ::std::remove_cvref_t<decltype(b)>>,
													 ::fast_io::containers::get<N>(cursors), b);
						}
					};
					(void)((field == K && (commit_fn.template operator()<K>(), true)) || ...);
					break;
				}
				::fast_io::details::raise_scan_error(
					code == ::fast_io::parse_code::partial ? ::fast_io::parse_code::invalid : code);
			}
		}
		else
		{
			// Exact-cursor synchronous scan at exact logical byte `start_off + consumed_total`.
			::std::uint_least64_t const cur_logical{start_off + consumed_total};
			::std::uint_least64_t next_logical{cur_logical};
			auto sync_one = [&]<::std::size_t N>() FAST_IO_ASYNC_THROWS {
				if constexpr (!adapted[N])
				{
					auto &tgt{::fast_io::containers::get<N>(bindings).get()};
					if constexpr (IsRegion)
					{
						next_logical = ::fast_io::io::rscan<Char>(ep, ::fast_io::mnp::beg(static_cast<::std::size_t>(cur_logical)), tgt);
					}
					else
					{
						next_logical = static_cast<::std::uint_least64_t>(
							::fast_io::io::pscan<Char>(
								ep, ::fast_io::fpos(static_cast<::fast_io::intfpos_t>(cur_logical), start_sdir), tgt));
					}
				}
			};
			if constexpr (IsRegion && contiguous_input_region<Ep> && !is_transcoded)
			{
				(void)((field == K && (sync_one.template operator()<K>(), true)) || ...);
			}
			else
			{
				co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					(void)((field == K && (sync_one.template operator()<K>(), true)) || ...);
				});
			}
			consumed_total = next_logical - start_off;
			buf_curr = 0u;
			buf_end = 0u;
			next_fetch_off = next_logical;
			eof = false;
		}
	}
	co_return static_cast<RetOffset>(start_off + consumed_total);
}

struct async_transcode_scratch_buffer
{
	::std::byte *ptr{};
	::std::size_t cap{};

	inline explicit async_transcode_scratch_buffer(::std::size_t total_in) noexcept
		: cap(total_in > 262144u ? 262144u : (total_in > 4096u ? total_in : 4096u))
	{
		ptr = static_cast<::std::byte *>(::fast_io::native_global_allocator::allocate(cap));
	}

	async_transcode_scratch_buffer(async_transcode_scratch_buffer const &) = delete;
	async_transcode_scratch_buffer &operator=(async_transcode_scratch_buffer const &) = delete;

	inline ~async_transcode_scratch_buffer() noexcept
	{
		if (ptr != nullptr)
		{
			::fast_io::native_global_allocator::deallocate_n(ptr, cap);
		}
	}
};

template <bool IsRegion, typename DefaultChar, typename Ep, typename Pos, typename... Args>
[[nodiscard]] inline auto issue_positioned_or_region_scan(
	Ep &&in, Pos pos, Args &&...args)
{
	using clean_ep = unwrapped_async_t<Ep>;
	using Char = typename decltype(select_async_char_domain<DefaultChar, clean_ep>())::type;
	using ret_t = ::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t>;
	decltype(auto) clean_fwd{unwrap_async_operand(static_cast<Ep &&>(in))};
	constexpr bool any_marked{((annotated_operand<Args> && async_scan_consumer<Char, unannotated_t<Args>>) || ...)};
	return task_materialize_access::call<task<ret_t>>([&]() FAST_IO_ASYNC_THROWS {
		::std::uint_least64_t start_off{};
		::fast_io::seekdir start_sdir{::fast_io::seekdir::beg};
		if constexpr (IsRegion)
		{
			if constexpr (::fast_io::details::any_itranscoder_wrapper<clean_ep>)
			{
				start_off = ::fast_io::details::resolve_region_offset(
					region_size_define(::fast_io::details::region_itranscoder_root(clean_fwd)), pos);
			}
			else
			{
				start_off = ::fast_io::details::resolve_region_offset(region_size_define(clean_fwd), pos);
			}
		}
		else
		{
			auto const pair{::fast_io::details::pin_pscan_endpoint_pair(clean_fwd, pos)};
			start_off = static_cast<::std::uint_least64_t>(pair.off);
			start_sdir = pair.sdir;
		}
		return with_bound_scan_fields<Char>(
			[&](auto &&bindings) FAST_IO_ASYNC_THROWS {
				if constexpr (!any_marked)
				{
					return drive_unmarked_positioned_or_region_scan<IsRegion, Char, ret_t>(
						capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
						start_off, static_cast<decltype(bindings)>(bindings),
						::std::index_sequence_for<Args...>{}, start_sdir);
				}
				else
				{
					return drive_positioned_or_region_scan<IsRegion, Char, ret_t>(
						capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
						start_off, static_cast<decltype(bindings)>(bindings),
						::std::index_sequence_for<Args...>{},
						::std::integer_sequence<bool, (annotated_operand<Args> && async_scan_consumer<Char, unannotated_t<Args>>)...>{},
						start_sdir);
				}
			},
			static_cast<Args &&>(args)...);
	});
}

// =========================================================================
// Async 9-Way Unified Transmit Engine
// =========================================================================

template <::fast_io::details::transmit_completion_mode Mode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  bool InAsync, bool OutAsync,
		  typename InEp, typename OutEp>
inline task<::fast_io::transmit_result> async_transmit_unified_engine(
	capture<InEp> in_cap, ::std::uint_least64_t in_off,
	capture<OutEp> out_cap, ::std::uint_least64_t out_off,
	::std::uint_least64_t requested,
	::fast_io::seekdir in_sdir,
	::fast_io::seekdir out_sdir) FAST_IO_ASYNC_THROWS
{
	auto &in_ep{in_cap.get()};
	auto &out_ep{out_cap.get()};

	::std::size_t in_rsize{};
	::std::size_t out_rsize{};
	if constexpr (InM == ::fast_io::details::transmit_endpoint_model::region)
	{
		in_rsize = region_size_define(in_ep);
		if (in_off > in_rsize) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
	}
	else if constexpr (InM == ::fast_io::details::transmit_endpoint_model::positioned)
	{
		::fast_io::details::validate_positioned_request_coord(
			static_cast<::fast_io::intfpos_t>(in_off), in_sdir);
	}
	if constexpr (OutM == ::fast_io::details::transmit_endpoint_model::region)
	{
		out_rsize = region_size_define(out_ep);
		if (out_off > out_rsize) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
	}
	else if constexpr (OutM == ::fast_io::details::transmit_endpoint_model::positioned)
	{
		::fast_io::details::validate_positioned_request_coord(
			static_cast<::fast_io::intfpos_t>(out_off), out_sdir);
	}

	::std::size_t const in_rem_lim{
		InM == ::fast_io::details::transmit_endpoint_model::region ? (in_rsize - static_cast<::std::size_t>(in_off)) : 0u};
	::std::size_t const out_rem_lim{
		OutM == ::fast_io::details::transmit_endpoint_model::region ? (out_rsize - static_cast<::std::size_t>(out_off)) : 0u};

	if constexpr (Mode == ::fast_io::details::transmit_completion_mode::all)
	{
		if constexpr (InM == ::fast_io::details::transmit_endpoint_model::region)
		{
			if (requested > in_rem_lim) [[unlikely]]
			{
				::fast_io::details::raise_region_eof();
			}
		}
		if constexpr (OutM == ::fast_io::details::transmit_endpoint_model::region)
		{
			if (requested > out_rem_lim) [[unlikely]]
			{
				::fast_io::details::raise_region_overflow();
			}
		}
	}

	bool has_cap{Mode != ::fast_io::details::transmit_completion_mode::until_eof};
	::std::uint_least64_t cap{requested};
	if constexpr (InM == ::fast_io::details::transmit_endpoint_model::region)
	{
		if (!has_cap || in_rem_lim < cap)
		{
			cap = in_rem_lim;
			has_cap = true;
		}
	}
	if constexpr (OutM == ::fast_io::details::transmit_endpoint_model::region)
	{
		if (!has_cap || out_rem_lim < cap)
		{
			cap = out_rem_lim;
			has_cap = true;
		}
	}

	constexpr bool is_in_r{InM == ::fast_io::details::transmit_endpoint_model::region};
	constexpr bool is_out_r{OutM == ::fast_io::details::transmit_endpoint_model::region};

	auto probe_in_has_more = [&](::std::uint_least64_t cur_in_pos) FAST_IO_ASYNC_THROWS -> task<bool> {
		if constexpr (InM == ::fast_io::details::transmit_endpoint_model::region)
		{
			co_return cur_in_pos < in_rsize;
		}
		else
		{
			::std::byte probe{};
			::std::size_t const got{co_await async_read_chunk_ep<InAsync, false>(in_ep, cur_in_pos, &probe, 1u, in_sdir)};
			co_return got != 0u;
		}
	};

	// Fast path 1: Contiguous memory R -> R (`memmove` overlap safe)
	if constexpr (is_in_r && is_out_r && contiguous_input_region<InEp> && contiguous_output_region<OutEp>)
	{
		::std::size_t const n{static_cast<::std::size_t>(cap)};
		if (n != 0u)
		{
			::fast_io::details::region_copy_bytes_checked(
				::fast_io::details::region_as_byte_cptr(region_input_data_define(in_ep)) + static_cast<::std::size_t>(in_off),
				n,
				::fast_io::details::region_as_byte_ptr(region_output_data_define(out_ep)) + static_cast<::std::size_t>(out_off));
		}
		if constexpr (Mode == ::fast_io::details::transmit_completion_mode::until_eof)
		{
			if (co_await probe_in_has_more(in_off + n)) [[unlikely]]
			{
				::fast_io::details::raise_region_overflow();
			}
		}
		co_return ::fast_io::transmit_result{static_cast<::fast_io::uintfpos_t>(n)};
	}

	// Same-file P/R backward overlap check
	if constexpr ((InM != ::fast_io::details::transmit_endpoint_model::stream) &&
				  (OutM != ::fast_io::details::transmit_endpoint_model::stream))
	{
		if (in_sdir == ::fast_io::seekdir::beg && out_sdir == ::fast_io::seekdir::beg)
		{
			auto const id_in{::fast_io::details::probe_endpoint_identity_pair<InM, false>(in_ep, in_off, in_sdir)};
			auto const id_out{::fast_io::details::probe_endpoint_identity_pair<OutM, true>(out_ep, out_off, out_sdir)};
			if (::fast_io::details::identities_refer_same_file(id_in, id_out) &&
				id_in.has_abs_offset && id_out.has_abs_offset)
			{
				::std::uint_least64_t plan_len{};
				bool know_len{};
				if (has_cap)
				{
					plan_len = cap;
					if constexpr (InM == ::fast_io::details::transmit_endpoint_model::positioned)
					{
						if (id_in.has_file_size)
						{
							::std::uint_least64_t const f_rem{
								id_in.abs_offset < id_in.file_size_hint ? (id_in.file_size_hint - id_in.abs_offset) : 0u};
							if (f_rem < plan_len)
							{
								if constexpr (Mode == ::fast_io::details::transmit_completion_mode::all)
								{
									::fast_io::details::raise_region_eof();
								}
								plan_len = f_rem;
							}
							know_len = true;
						}
					}
					else
					{
						know_len = true;
					}
				}
				else if (id_in.has_file_size)
				{
					plan_len = id_in.abs_offset < id_in.file_size_hint ? (id_in.file_size_hint - id_in.abs_offset) : 0u;
					know_len = true;
				}
				if (know_len && id_out.abs_offset > id_in.abs_offset &&
					(id_out.abs_offset - id_in.abs_offset) < plan_len)
				{
					constexpr ::std::size_t rev_chunk{65536u};
					::std::byte buf[rev_chunk];
					::std::uint_least64_t rem{plan_len};
					while (rem != 0u)
					{
						::std::size_t const step{rem < rev_chunk ? static_cast<::std::size_t>(rem) : rev_chunk};
						::std::uint_least64_t const rel{rem - step};
						::std::size_t filled{};
						while (filled < step)
						{
							::std::size_t const got{
								co_await async_read_chunk_ep<InAsync, is_in_r>(
									in_ep, in_off + rel + filled, buf + filled, step - filled, in_sdir)};
							if (got == 0u) [[unlikely]]
							{
								::fast_io::details::raise_region_eof();
							}
							filled += got;
						}
						co_await async_write_all_chunk_ep<OutAsync, is_out_r>(out_ep, out_off + rel, buf, step, out_sdir);
						rem -= step;
					}
					if constexpr (Mode == ::fast_io::details::transmit_completion_mode::until_eof && is_out_r)
					{
						if (co_await probe_in_has_more(in_off + plan_len)) [[unlikely]]
						{
							::fast_io::details::raise_region_overflow();
						}
					}
					co_return ::fast_io::transmit_result{static_cast<::fast_io::uintfpos_t>(plan_len)};
				}
			}
		}
	}

	// Fast path 2: Contiguous Region destination (`prtransmit*` / `srtransmit*` / file `rrtransmit*`)
	// Reads directly into `d_base + cur_out` with ZERO 64 KiB user-space staging copies!
	if constexpr (is_out_r && contiguous_output_region<OutEp>)
	{
		::std::byte *const d_base{::fast_io::details::region_as_byte_ptr(region_output_data_define(out_ep))};
		::std::uint_least64_t cur_in{in_off};
		::std::size_t cur_out{static_cast<::std::size_t>(out_off)};
		::std::size_t rem{static_cast<::std::size_t>(cap)};
		::std::size_t total_got{};
		while (rem != 0u)
		{
			::std::size_t const step{rem > 0x4000'0000u ? 0x4000'0000u : rem};
			::std::size_t const got{
				co_await async_read_chunk_ep<InAsync, is_in_r>(in_ep, cur_in, d_base + cur_out, step, in_sdir)};
			if (got == 0u)
			{
				if constexpr (Mode == ::fast_io::details::transmit_completion_mode::all)
				{
					::fast_io::details::raise_region_eof();
				}
				break;
			}
			cur_in += got;
			cur_out += got;
			total_got += got;
			rem -= got;
		}
		if constexpr (Mode == ::fast_io::details::transmit_completion_mode::until_eof)
		{
			if (co_await probe_in_has_more(cur_in)) [[unlikely]]
			{
				::fast_io::details::raise_region_overflow();
			}
		}
		co_return ::fast_io::transmit_result{static_cast<::fast_io::uintfpos_t>(total_got)};
	}

	// Fast path 3: Contiguous Region source (`rptransmit*` / `rstransmit*` / file `rrtransmit*`)
	// Writes directly from `s_base + in_off` with ZERO 64 KiB user-space staging copies!
	if constexpr (is_in_r && contiguous_input_region<InEp>)
	{
		::std::byte const *const s_base{::fast_io::details::region_as_byte_cptr(region_input_data_define(in_ep))};
		::std::size_t const total_put{static_cast<::std::size_t>(cap)};
		if (total_put != 0u)
		{
			co_await async_write_all_chunk_ep<OutAsync, is_out_r>(
				out_ep, out_off, s_base + static_cast<::std::size_t>(in_off), total_put, out_sdir);
		}
		if constexpr (Mode == ::fast_io::details::transmit_completion_mode::until_eof && is_out_r)
		{
			if (co_await probe_in_has_more(in_off + total_put)) [[unlikely]]
			{
				::fast_io::details::raise_region_overflow();
			}
		}
		co_return ::fast_io::transmit_result{static_cast<::fast_io::uintfpos_t>(total_put)};
	}

	constexpr ::std::size_t buf_sz{131072u};
	::std::byte chunk[buf_sz];
	::std::uint_least64_t cur_in{in_off};
	::std::uint_least64_t cur_out{out_off};
	::fast_io::uintfpos_t total{};
	while (!has_cap || total < cap)
	{
		::std::size_t want{buf_sz};
		if (has_cap)
		{
			::std::uint_least64_t const rem{cap - total};
			if (rem < want)
			{
				want = static_cast<::std::size_t>(rem);
			}
		}
		if (want == 0u)
		{
			break;
		}
		::std::size_t const got{co_await async_read_chunk_ep<InAsync, is_in_r>(in_ep, cur_in, chunk, want, in_sdir)};
		if (got == 0u)
		{
			if constexpr (Mode == ::fast_io::details::transmit_completion_mode::all)
			{
				::fast_io::details::raise_region_eof();
			}
			break;
		}
		co_await async_write_all_chunk_ep<OutAsync, is_out_r>(out_ep, cur_out, chunk, got, out_sdir);
		cur_in += got;
		cur_out += got;
		total += got;
	}
	if constexpr (Mode == ::fast_io::details::transmit_completion_mode::until_eof && is_out_r)
	{
		if (co_await probe_in_has_more(cur_in)) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
	}
	co_return ::fast_io::transmit_result{total};
}

inline void pump_batch_scheduler_loop(scheduler &loop, ::std::size_t pending) noexcept
{
	while (pending != 0u)
	{
		loop.min_completions = pending;
		if (loop.step != nullptr) [[likely]]
		{
			loop.step(loop.context, loop.ready);
		}
		while (!loop.ready.empty())
		{
			auto &item{loop.ready.pop()};
			if (item.intercept != nullptr && item.intercept(item)) [[unlikely]]
			{
				continue;
			}
			--pending;
		}
	}
	loop.min_completions = 0u;
}

// =========================================================================
// Memoized Quadrant (1, 0) Concept Predicates & Shared Dispatchers
// =========================================================================

template <typename... Ts>
concept async_only_intent = has_async_intent<Ts...> && !::fast_io::details::has_parallel_intent<Ts...>;

template <typename Dev>
concept async_only_pos_byte_in = async_only_intent<Dev> && ::fast_io::positioned_byte_input_device<unwrapped_async_t<Dev>>;

template <typename Dev>
concept async_only_pos_in = async_only_intent<Dev> && ::fast_io::positioned_input_device<unwrapped_async_t<Dev>>;

template <typename Dev>
concept async_only_pos_byte_out = async_only_intent<Dev> && ::fast_io::positioned_byte_output_device<unwrapped_async_t<Dev>>;

template <typename Dev>
concept async_only_pos_out = async_only_intent<Dev> && ::fast_io::positioned_output_device<unwrapped_async_t<Dev>>;

template <typename Reg>
concept async_only_reg_in = async_only_intent<Reg> && ::fast_io::region_input_device<unwrapped_async_t<Reg>>;

template <typename Reg>
concept async_only_reg_out = async_only_intent<Reg> && ::fast_io::region_output_device<unwrapped_async_t<Reg>>;

template <typename Ep>
concept async_stream_in_participant = ::fast_io::stream_input_device<unwrapped_async_t<Ep>>;

template <typename Ep>
concept async_stream_out_participant = ::fast_io::stream_output_device<unwrapped_async_t<Ep>>;

template <typename Ep>
concept async_pos_byte_in_participant = ::fast_io::positioned_byte_input_device<unwrapped_async_t<Ep>>;

template <typename Ep>
concept async_pos_byte_out_participant = ::fast_io::positioned_byte_output_device<unwrapped_async_t<Ep>>;

template <typename Ep>
concept async_reg_byte_in_participant = ::fast_io::region_byte_input_device<unwrapped_async_t<Ep>>;

template <typename Ep>
concept async_reg_byte_out_participant = ::fast_io::region_byte_output_device<unwrapped_async_t<Ep>>;

template <bool IsWrite, typename T>
inline constexpr decltype(auto) positioned_dir_normalize(T &dev) noexcept
{
	if constexpr (IsWrite)
	{
		return ::fast_io::details::positioned_out_normalize(dev);
	}
	else
	{
		return ::fast_io::details::positioned_in_normalize(dev);
	}
}

template <bool IsWrite, bool All, bool PtrMode, ::fast_io::details::region_value_type Elem, typename Dev,
		  ::fast_io::positioned_coordinate Pos>
[[nodiscard]] inline auto dispatch_async_pos_elem(
	Dev &&dev, Pos pos,
	::std::conditional_t<IsWrite, Elem const *, Elem *> ptr, ::std::size_t count, bool check_ptr) noexcept
{
	return wrap_async_endpoint_awaiter(
		::fast_io::freestanding::forward<Dev>(dev),
		[pos, ptr, count, check_ptr](auto &raw) noexcept {
			::fast_io::intfpos_t offset{};
			::fast_io::seekdir sdir{::fast_io::seekdir::beg};
			auto const pre_err{try_resolve_async_positioned_pair<IsWrite>(raw, pos, offset, sdir)};
			auto obs{positioned_dir_normalize<IsWrite>(raw)};
			return make_native_or_immediate_pos_elem_op<decltype(obs), IsWrite, All, PtrMode, Elem>(
				obs, ptr, count, offset, check_ptr, pre_err, sdir);
		});
}

template <bool IsWrite, bool All, typename Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] inline auto dispatch_async_pos_scatter(
	Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scatters,
	::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_dev_t = unwrapped_async_t<Dev>;
	using obs_t = ::std::remove_cvref_t<decltype(positioned_dir_normalize<IsWrite>(::std::declval<raw_dev_t &>()))>;
	if constexpr (IsWrite ? ::fast_io::async::native_scatter_positioned_output<obs_t>
						  : ::fast_io::async::native_scatter_positioned_input<obs_t>)
	{
		return wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<Dev>(dev),
			[pos, scatters, n](auto &raw) noexcept {
				::fast_io::intfpos_t offset{};
				::fast_io::seekdir sdir{::fast_io::seekdir::beg};
				auto const pre_err{try_resolve_async_positioned_pair<IsWrite>(raw, pos, offset, sdir)};
				auto obs{positioned_dir_normalize<IsWrite>(raw)};
				::std::size_t tot{};
				bool const ok_sc{::fast_io::details::region_checked_scatter_total(scatters, n, 1u, tot)};
				bool const ok_coord{sdir == ::fast_io::seekdir::beg
										? (offset >= 0)
										: (sdir == ::fast_io::seekdir::cur || sdir == ::fast_io::seekdir::end)};
				auto const err{
					pre_err != async_region_error_kind::none
						? pre_err
						: ((!ok_coord || (n != 0u && scatters == nullptr))
							   ? async_region_error_kind::invalid
							   : (!ok_sc ? async_region_error_kind::overflow
										 : async_region_error_kind::none))};
				return native_scatter_positioned_io_awaiter<obs_t, IsWrite, All>{
					obs, scatters, n, tot, offset, err, sdir};
			});
	}
	else
	{
		using ret_t = ::std::conditional_t<All, void, ::fast_io::io_scatter_status_t>;
		decltype(auto) raw{unwrap_async_operand(::fast_io::freestanding::forward<Dev>(dev))};
		return task_materialize_access::call<task<ret_t>>([&]() FAST_IO_ASYNC_THROWS {
			auto const pair{::fast_io::details::pin_positioned_device_pair<IsWrite>(raw, pos)};
			return async_scatter_bytes_impl<IsWrite, All, false>(
				make_capture(static_cast<decltype(raw)>(raw)),
				static_cast<::std::uint_least64_t>(pair.off), scatters, n, pair.sdir);
		});
	}
}

template <bool IsWrite, bool All, bool PtrMode, typename Elem, typename Reg,
		  ::fast_io::region_coordinate Pos>
[[nodiscard]] inline auto dispatch_async_reg_elem(
	Reg &&reg, Pos pos,
	::std::conditional_t<IsWrite, Elem const *, Elem *> ptr, ::std::size_t count) noexcept
{
	return wrap_async_endpoint_awaiter(
		::fast_io::freestanding::forward<Reg>(reg),
		[pos, ptr, count](auto &raw) noexcept {
			::std::size_t offset{};
			auto const pre_err{try_resolve_async_region_offset(region_size_define(raw), pos, offset)};
			return make_async_region_op<IsWrite, All, PtrMode, Elem>(raw, offset, ptr, count, pre_err);
		});
}

template <bool IsWrite, bool All, typename Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline auto dispatch_async_reg_scatter(
	Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters,
	::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_reg_t = unwrapped_async_t<Reg>;
	if constexpr (IsWrite ? ::fast_io::contiguous_output_region<raw_reg_t>
						  : ::fast_io::contiguous_input_region<raw_reg_t>)
	{
		return wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<Reg>(reg),
			[pos, scatters, n](auto &raw) noexcept {
				auto fn = [raw_p = __builtin_addressof(raw), pos, scatters, n]() FAST_IO_ASYNC_THROWS {
					if constexpr (IsWrite)
					{
						if constexpr (All)
						{
							::fast_io::operations::scatter_rwrite_all_bytes(*raw_p, pos, scatters, n);
						}
						else
						{
							return ::fast_io::operations::scatter_rwrite_some_bytes(*raw_p, pos, scatters, n);
						}
					}
					else
					{
						if constexpr (All)
						{
							::fast_io::operations::scatter_rread_all_bytes(*raw_p, pos, scatters, n);
						}
						else
						{
							return ::fast_io::operations::scatter_rread_some_bytes(*raw_p, pos, scatters, n);
						}
					}
				};
				return immediate_positioned_region_awaiter<decltype(fn)>{fn};
			});
	}
	else if constexpr (All && has_native_region_file_handle<raw_reg_t> &&
					   (IsWrite
							? ::fast_io::async::native_scatter_positioned_output<decltype(::std::declval<raw_reg_t &>().native_observer())>
							: ::fast_io::async::native_scatter_positioned_input<decltype(::std::declval<raw_reg_t &>().native_observer())>))
	{
		return wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<Reg>(reg),
			[pos, scatters, n](auto &raw) noexcept {
				auto obs{raw.native_observer()};
				using obs_t = ::std::remove_cvref_t<decltype(obs)>;
				::std::size_t const rsize{region_size_define(raw)};
				::std::size_t offset{};
				auto err{try_resolve_async_region_offset(rsize, pos, offset)};
				::std::size_t tot{};
				bool const ok_sc{::fast_io::details::region_checked_scatter_total(scatters, n, 1u, tot)};
				::std::uint_least64_t abs_u64{};
				bool const ok_abs{err == async_region_error_kind::none &&
								  ::fast_io::details::region_checked_add_u64(raw.file_offset(), offset, abs_u64) &&
								  ::fast_io::details::region_fits_intfpos(abs_u64)};
				if (err != async_region_error_kind::none)
				{
				}
				else if (n != 0u && scatters == nullptr)
				{
					err = async_region_error_kind::invalid;
				}
				else if (offset > rsize || !ok_sc || !ok_abs)
				{
					err = async_region_error_kind::overflow;
				}
				else if (!::fast_io::details::region_range_valid(rsize, offset, tot))
				{
					err = IsWrite ? async_region_error_kind::overflow : async_region_error_kind::eof;
				}
				return native_scatter_positioned_io_awaiter<obs_t, IsWrite, true>{
					obs, scatters, n, tot, static_cast<::fast_io::intfpos_t>(abs_u64), err, ::fast_io::seekdir::beg};
			});
	}
	else
	{
		using ret_t = ::std::conditional_t<All, void, ::fast_io::io_scatter_status_t>;
		decltype(auto) raw{unwrap_async_operand(::fast_io::freestanding::forward<Reg>(reg))};
		return task_materialize_access::call<task<ret_t>>([&]() FAST_IO_ASYNC_THROWS {
			::std::size_t const offset{::fast_io::details::resolve_region_offset(region_size_define(raw), pos)};
			return async_scatter_bytes_impl<IsWrite, All, true>(
				make_capture(static_cast<decltype(raw)>(raw)), offset, scatters, n, ::fast_io::seekdir::beg);
		});
	}
}

template <::fast_io::details::transmit_completion_mode Mode, typename InR, ::fast_io::region_coordinate InPos,
		  typename OutR, ::fast_io::region_coordinate OutPos>
[[nodiscard]] inline auto dispatch_async_rrtransmit(
	InR &&in_r, InPos in_pos, OutR &&out_r, OutPos out_pos,
	::std::size_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) ri{unwrap_async_operand(::fast_io::freestanding::forward<InR>(in_r))};
	decltype(auto) ro{unwrap_async_operand(::fast_io::freestanding::forward<OutR>(out_r))};
	if constexpr (::fast_io::contiguous_input_region<::std::remove_cvref_t<decltype(ri)>> &&
				  ::fast_io::contiguous_output_region<::std::remove_cvref_t<decltype(ro)>>)
	{
		auto fn = [in_c = make_capture(static_cast<decltype(ri)>(ri)),
				   out_c = make_capture(static_cast<decltype(ro)>(ro)),
				   in_pos, out_pos, bytes]() mutable FAST_IO_ASYNC_THROWS {
			if constexpr (Mode == ::fast_io::details::transmit_completion_mode::until_eof)
			{
				(void)bytes;
				return ::fast_io::operations::rrtransmit(in_c.get(), in_pos, out_c.get(), out_pos);
			}
			else if constexpr (Mode == ::fast_io::details::transmit_completion_mode::some)
			{
				return ::fast_io::operations::rrtransmit_some(in_c.get(), in_pos, out_c.get(), out_pos, bytes);
			}
			else
			{
				return ::fast_io::operations::rrtransmit_all(in_c.get(), in_pos, out_c.get(), out_pos, bytes);
			}
		};
		return immediate_positioned_region_awaiter<decltype(fn)>{::fast_io::freestanding::move(fn)};
	}
	else
	{
		return task_materialize_access::call<task<::fast_io::transmit_result>>([&]() FAST_IO_ASYNC_THROWS {
			::std::size_t const in_offset{::fast_io::details::resolve_region_offset(region_size_define(ri), in_pos)};
			::std::size_t const out_offset{::fast_io::details::resolve_region_offset(region_size_define(ro), out_pos)};
			return async_transmit_unified_engine<
				Mode,
				::fast_io::details::transmit_endpoint_model::region,
				::fast_io::details::transmit_endpoint_model::region,
				has_async_intent<InR>,
				has_async_intent<OutR>>(
				make_capture(static_cast<decltype(ri)>(ri)), in_offset,
				make_capture(static_cast<decltype(ro)>(ro)), out_offset, bytes);
		});
	}
}

} // namespace details

/**
 * @brief Schedules a batch of asynchronous operations concurrently on the active ring/issuer and consumes all results.
 * @details When `details::current_loop == nullptr` AND every operand satisfies `batchable_positioned_region_awaiter`,
 * stages requests directly on a stack-local `scheduler loop{}`. Nested calls inside an active loop delegate through `details::run`.
 */
template <typename... Jobs>
inline void wait_all(Jobs &&...jobs) FAST_IO_ASYNC_THROWS
{
	if constexpr (sizeof...(Jobs) == 0u)
	{
		return;
	}
	else
	{
		if constexpr ((details::batchable_positioned_region_awaiter<::std::remove_cvref_t<Jobs>> && ...))
		{
			if (details::current_loop == nullptr) [[likely]]
			{
				auto run_batch = [](auto &...ops) FAST_IO_ASYNC_THROWS {
					details::scheduler loop{};
					loop.root_count = sizeof...(Jobs);
					details::scheduler_scope scope{loop};
					((loop.step == nullptr ? (ops.prepare_batch_scheduler(), 0) : 0), ...);
					::std::size_t pending{};
					((ops.start_in_batch() ? (++pending, 0) : 0), ...);
					details::pump_batch_scheduler_loop(loop, pending);
					(ops.await_resume(), ...);
				};
				run_batch(jobs...);
				return;
			}
		}
		auto run_lvalues = [](auto &&...ljobs) FAST_IO_ASYNC_THROWS {
			details::run(ljobs...);
			(void(ljobs.get()), ...);
		};
		run_lvalues(details::batch_root(jobs)...);
	}
}

/**
 * @brief Schedules a dynamic contiguous/random-access range `[first, last)` of asynchronous operations
 *        concurrently on a single issuer (`io_uring` / `IoRing` / `IOCP`) and consumes all results in order.
 */
template <::std::contiguous_iterator Iter>
inline void wait_all_range(Iter first, Iter last) FAST_IO_ASYNC_THROWS
{
	::std::size_t const count{static_cast<::std::size_t>(last - first)};
	if (count == 0u)
	{
		return;
	}
	using job_t = ::std::remove_cvref_t<decltype(*first)>;
	if constexpr (details::batchable_positioned_region_awaiter<job_t>)
	{
		if (details::current_loop == nullptr) [[likely]]
		{
			details::scheduler loop{};
			loop.root_count = count;
			details::scheduler_scope scope{loop};
			for (::std::size_t i{}; i != count && loop.step == nullptr; ++i)
			{
				first[static_cast<::std::ptrdiff_t>(i)].prepare_batch_scheduler();
			}
			::std::size_t pending{};
			for (::std::size_t i{}; i != count; ++i)
			{
				if (first[static_cast<::std::ptrdiff_t>(i)].start_in_batch())
				{
					++pending;
				}
			}
			details::pump_batch_scheduler_loop(loop, pending);
			for (::std::size_t i{}; i != count; ++i)
			{
				(void)first[static_cast<::std::ptrdiff_t>(i)].await_resume();
			}
			return;
		}
	}
	if constexpr (details::scheduler_root<job_t>)
	{
		details::run(first, last);
		for (::std::size_t i{}; i != count; ++i)
		{
			(void)first[static_cast<::std::ptrdiff_t>(i)].get();
		}
	}
	else
	{
		for (::std::size_t i{}; i != count; ++i)
		{
			(void)details::batch_root(first[static_cast<::std::ptrdiff_t>(i)]).get();
		}
	}
}

} // namespace fast_io::async

namespace fast_io
{

namespace operations
{

// =========================================================================
// Quadrant (1, 0): Async Positioned Primitive Operations (`P`)
// Rigid single-argument `positioned_coordinate` — zero 2-arg `(off, sdir)` forms
// =========================================================================

#define FAST_IO_ASYNC_POS_PRIM_OPS(IS_WRITE, BYTE_DEV, TYPED_DEV, OP_PREFIX, PTR_QUAL, VOID_PTR)                                                                                                                                                                    \
	template <::fast_io::async::details::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_some_bytes(                                                                                                                                                                                                               \
		Dev &&dev, Pos pos, ::std::byte PTR_QUAL *first, ::std::byte PTR_QUAL *last) noexcept                                                                                                                                                                       \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_elem<IS_WRITE, false, true, ::std::byte>(                                                                                                                                                              \
			::fast_io::freestanding::forward<Dev>(dev), pos, first, static_cast<::std::size_t>(last - first), false);                                                                                                                                               \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_some_bytes(                                                                                                                                                                                                               \
		Dev &&dev, Pos pos, VOID_PTR buf, ::std::size_t bytes) noexcept                                                                                                                                                                                             \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_elem<IS_WRITE, false, false, ::std::byte>(                                                                                                                                                             \
			::fast_io::freestanding::forward<Dev>(dev), pos, static_cast<::std::byte PTR_QUAL *>(buf), bytes, false);                                                                                                                                               \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::BYTE_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                                           \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_some_bytes(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                               \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_some_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden."); \
	template <::fast_io::async::details::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_all_bytes(                                                                                                                                                                                                                \
		Dev &&dev, Pos pos, ::std::byte PTR_QUAL *first, ::std::byte PTR_QUAL *last) noexcept                                                                                                                                                                       \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_elem<IS_WRITE, true, true, ::std::byte>(                                                                                                                                                               \
			::fast_io::freestanding::forward<Dev>(dev), pos, first, static_cast<::std::size_t>(last - first), false);                                                                                                                                               \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_all_bytes(                                                                                                                                                                                                                \
		Dev &&dev, Pos pos, VOID_PTR buf, ::std::size_t bytes) noexcept                                                                                                                                                                                             \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_elem<IS_WRITE, true, false, ::std::byte>(                                                                                                                                                              \
			::fast_io::freestanding::forward<Dev>(dev), pos, static_cast<::std::byte PTR_QUAL *>(buf), bytes, true);                                                                                                                                                \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::BYTE_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                                           \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_all_bytes(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                                \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");  \
	template <::fast_io::async::details::TYPED_DEV Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>                                                                                                                                                 \
	[[nodiscard]] inline auto OP_PREFIX##_some(                                                                                                                                                                                                                     \
		Dev &&dev, Pos pos, Elem PTR_QUAL *first, Elem PTR_QUAL *last) noexcept                                                                                                                                                                                     \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_elem<IS_WRITE, false, true, Elem>(                                                                                                                                                                     \
			::fast_io::freestanding::forward<Dev>(dev), pos, first, static_cast<::std::size_t>(last - first), false);                                                                                                                                               \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::TYPED_DEV Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>                                                                                                                                                 \
	[[nodiscard]] inline auto OP_PREFIX##_some(                                                                                                                                                                                                                     \
		Dev &&dev, Pos pos, Elem PTR_QUAL *buf, ::std::size_t count) noexcept                                                                                                                                                                                       \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_elem<IS_WRITE, false, false, Elem>(                                                                                                                                                                    \
			::fast_io::freestanding::forward<Dev>(dev), pos, buf, count, true);                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_some(                                                                                                                                                                                                                     \
		Dev &&dev, Pos pos, VOID_PTR buf, ::std::size_t bytes) noexcept                                                                                                                                                                                             \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::operations::OP_PREFIX##_some_bytes(                                                                                                                                                                                                       \
			::fast_io::freestanding::forward<Dev>(dev), pos, buf, bytes);                                                                                                                                                                                           \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::TYPED_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                                          \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_some(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                                     \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_some requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");       \
	template <::fast_io::async::details::TYPED_DEV Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>                                                                                                                                                 \
	[[nodiscard]] inline auto OP_PREFIX##_all(                                                                                                                                                                                                                      \
		Dev &&dev, Pos pos, Elem PTR_QUAL *first, Elem PTR_QUAL *last) noexcept                                                                                                                                                                                     \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_elem<IS_WRITE, true, true, Elem>(                                                                                                                                                                      \
			::fast_io::freestanding::forward<Dev>(dev), pos, first, static_cast<::std::size_t>(last - first), false);                                                                                                                                               \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::TYPED_DEV Dev, ::fast_io::positioned_coordinate Pos, ::std::integral Elem>                                                                                                                                                 \
	[[nodiscard]] inline auto OP_PREFIX##_all(                                                                                                                                                                                                                      \
		Dev &&dev, Pos pos, Elem PTR_QUAL *buf, ::std::size_t count) noexcept                                                                                                                                                                                       \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_elem<IS_WRITE, true, false, Elem>(                                                                                                                                                                     \
			::fast_io::freestanding::forward<Dev>(dev), pos, buf, count, true);                                                                                                                                                                                     \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_all(                                                                                                                                                                                                                      \
		Dev &&dev, Pos pos, VOID_PTR buf, ::std::size_t bytes) noexcept                                                                                                                                                                                             \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::operations::OP_PREFIX##_all_bytes(                                                                                                                                                                                                        \
			::fast_io::freestanding::forward<Dev>(dev), pos, buf, bytes);                                                                                                                                                                                           \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::TYPED_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                                          \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_all(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                                      \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_all requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");        \
	template <::fast_io::async::details::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto scatter_##OP_PREFIX##_some_bytes(                                                                                                                                                                                                     \
		Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                   \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_scatter<IS_WRITE, false>(                                                                                                                                                                              \
			::fast_io::freestanding::forward<Dev>(dev), pos, scatters, n);                                                                                                                                                                                          \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::BYTE_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                                           \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void scatter_##OP_PREFIX##_some_bytes(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                     \
		FAST_IO_DELETED_REASON("fast_io::operations::scatter_" #OP_PREFIX "_some_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos).");                                                                   \
	template <::fast_io::async::details::BYTE_DEV Dev, ::fast_io::positioned_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto scatter_##OP_PREFIX##_all_bytes(                                                                                                                                                                                                      \
		Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                   \
	{                                                                                                                                                                                                                                                               \
		return ::fast_io::async::details::dispatch_async_pos_scatter<IS_WRITE, true>(                                                                                                                                                                               \
			::fast_io::freestanding::forward<Dev>(dev), pos, scatters, n);                                                                                                                                                                                          \
	}                                                                                                                                                                                                                                                               \
	template <::fast_io::async::details::BYTE_DEV Dev, typename BadPos, typename... Rest>                                                                                                                                                                           \
		requires(!::fast_io::positioned_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void scatter_##OP_PREFIX##_all_bytes(Dev &&, BadPos &&, Rest &&...)                                                                                                                                                                                      \
		FAST_IO_DELETED_REASON("fast_io::operations::scatter_" #OP_PREFIX "_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos).")

FAST_IO_ASYNC_POS_PRIM_OPS(false, async_only_pos_byte_in, async_only_pos_in, pread, , void *);
FAST_IO_ASYNC_POS_PRIM_OPS(true, async_only_pos_byte_out, async_only_pos_out, pwrite, const, void const *);

#undef FAST_IO_ASYNC_POS_PRIM_OPS

} // namespace operations

namespace async::details
{

template <typename CleanEp>
consteval bool is_async_positioned_scan_target() noexcept
{
	if constexpr (::fast_io::positioned_byte_input_device<CleanEp>)
	{
		return true;
	}
	else if constexpr (::fast_io::details::any_itranscoder_wrapper<CleanEp>)
	{
		return ::fast_io::positioned_byte_input_device<
			decltype(::fast_io::details::region_itranscoder_root(::std::declval<CleanEp &>()))>;
	}
	else
	{
		return false;
	}
}

template <typename CleanEp>
consteval bool is_async_region_scan_target() noexcept
{
	if constexpr (::fast_io::region_input_device<CleanEp>)
	{
		return true;
	}
	else if constexpr (::fast_io::details::any_itranscoder_wrapper<CleanEp>)
	{
		return ::fast_io::region_input_device<
			decltype(::fast_io::details::region_itranscoder_root(::std::declval<CleanEp &>()))>;
	}
	else
	{
		return false;
	}
}

template <typename Char, typename Arg>
struct seg_print_capture_field_type
{
	using type = typename capture_field_type<Char, Arg>::type;
};

template <typename Char, typename Arg>
	requires(::fast_io::io_coordinate<::std::remove_cvref_t<Arg>>)
struct seg_print_capture_field_type<Char, Arg>
{
	using type = ::std::remove_cvref_t<Arg>;
};

template <typename Char, typename T, typename Saved>
inline void freeze_seg_print_field(issue_slot<Saved> &slot, T &&value) FAST_IO_ASYNC_THROWS
{
	if constexpr (::fast_io::io_coordinate<::std::remove_cvref_t<T>>)
	{
		auto *address{static_cast<void *>(::fast_io::freestanding::addressof(slot.value))};
		::new (address) Saved(static_cast<T &&>(value));
		slot.active = true;
	}
	else
	{
		freeze_field<Char>(slot, static_cast<T &&>(value));
	}
}

template <typename Char, typename Issue, typename... Args>
inline auto with_seg_captured_fields(Issue issue, Args &&...args) FAST_IO_ASYNC_THROWS
{
	return [&]<::std::size_t... N>(::std::index_sequence<N...>) FAST_IO_ASYNC_THROWS {
		[[maybe_unused]] ::fast_io::containers::tuple<issue_slot<typename seg_print_capture_field_type<Char, Args>::type>...> slots{};
		(freeze_seg_print_field<Char>(::fast_io::containers::get<N>(slots), static_cast<Args &&>(args)), ...);
		using values = ::fast_io::containers::tuple<typename seg_print_capture_field_type<Char, Args>::type...>;
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-braces"
#endif
		return issue(values{static_cast<typename seg_print_capture_field_type<Char, Args>::type &&>(
			::fast_io::containers::get<N>(slots).value)...});
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
	}(::std::index_sequence_for<Args...>{});
}

template <typename Char, typename Arg>
struct seg_scan_bind_field_type
{
	using type = typename bind_field_type<Char, Arg>::type;
};

template <typename Char, typename Arg>
	requires(::fast_io::io_coordinate<::std::remove_cvref_t<Arg>>)
struct seg_scan_bind_field_type<Char, Arg>
{
	using type = ::std::remove_cvref_t<Arg>;
};

template <typename Char, typename T, typename Saved>
inline void bind_seg_scan_field(issue_slot<Saved> &slot, T &&value) FAST_IO_ASYNC_THROWS
{
	if constexpr (::fast_io::io_coordinate<::std::remove_cvref_t<T>>)
	{
		auto *address{static_cast<void *>(::fast_io::freestanding::addressof(slot.value))};
		::new (address) Saved(static_cast<T &&>(value));
		slot.active = true;
	}
	else
	{
		bind_field<Char>(slot, static_cast<T &&>(value));
	}
}

template <typename Char, typename Issue, typename... Args>
inline auto with_seg_bound_scan_fields(Issue issue, Args &&...args) FAST_IO_ASYNC_THROWS
{
	return [&]<::std::size_t... N>(::std::index_sequence<N...>) FAST_IO_ASYNC_THROWS {
		[[maybe_unused]] ::fast_io::containers::tuple<issue_slot<typename seg_scan_bind_field_type<Char, Args>::type>...> slots{};
		(bind_seg_scan_field<Char>(::fast_io::containers::get<N>(slots), static_cast<Args &&>(args)), ...);
		using values = ::fast_io::containers::tuple<typename seg_scan_bind_field_type<Char, Args>::type...>;
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-braces"
#endif
		return issue(values{static_cast<typename seg_scan_bind_field_type<Char, Args>::type &&>(
			::fast_io::containers::get<N>(slots).value)...});
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
	}(::std::index_sequence_for<Args...>{});
}

template <::std::size_t Begin, typename ValuesTuple, ::std::size_t... J>
inline auto slice_seg_values_tuple(ValuesTuple &values, ::std::index_sequence<J...>) noexcept
{
	using slice_t = ::fast_io::containers::tuple<
		::std::remove_cvref_t<decltype(::fast_io::containers::get<Begin + J>(values))>...>;
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-braces"
#endif
	return slice_t{static_cast<::std::remove_cvref_t<decltype(::fast_io::containers::get<Begin + J>(values))> &&>(
		::fast_io::containers::get<Begin + J>(values))...};
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
}

template <bool Line, bool IsRegion, typename Char, typename RetOffset, auto Plan, typename Ep, typename ValuesTuple>
inline task<RetOffset> drive_multi_segmented_async_print(
	capture<Ep> out_cap, ValuesTuple values) FAST_IO_ASYNC_THROWS
{
	auto &ep{out_cap.get()};
	using ep_clean_t = ::std::remove_cvref_t<decltype(ep)>;
	if constexpr (IsRegion)
	{
		::std::size_t const rsize{::fast_io::details::query_rprint_endpoint_size(ep)};
		::std::size_t cur_off{};
		auto run_one = [&]<::std::size_t SegI>() FAST_IO_ASYNC_THROWS -> task<void> {
			constexpr auto seg{Plan.segments[SegI]};
			constexpr bool seg_line{Line && (SegI + 1u == Plan.segment_count)};
			static_assert(seg.has_anchor);
			auto const &anc{::fast_io::containers::get<seg.anchor_idx>(values)};
			using anc_t = ::std::remove_cvref_t<decltype(anc)>;
			if constexpr (SegI == 0u)
			{
				cur_off = ::fast_io::details::resolve_region_offset(rsize, anc);
			}
			else if constexpr (::fast_io::task_cur_coordinate<anc_t>)
			{
				cur_off = ::fast_io::details::resolve_region_task_cur_offset(rsize, cur_off, anc);
			}
			else
			{
				cur_off = ::fast_io::details::resolve_region_offset(rsize, anc);
			}
			if constexpr (seg.payload_len != 0u)
			{
				auto seg_vals{slice_seg_values_tuple<seg.payload_begin>(
					values, ::std::make_index_sequence<seg.payload_len>{})};
				cur_off = co_await drive_positioned_or_region_print<seg_line, true, Char, RetOffset>(
					capture<ep_clean_t &>{ep}, cur_off, ::fast_io::freestanding::move(seg_vals),
					::std::make_index_sequence<seg.payload_len>{}, ::fast_io::seekdir::beg);
			}
			else if constexpr (seg_line)
			{
				cur_off = co_await issue_positioned_or_region_print<true, true, Char>(
					::fast_io::manipulators::async(ep), ::fast_io::mnp::beg(cur_off));
			}
		};
		co_await [&]<::std::size_t... S>(::std::index_sequence<S...>) FAST_IO_ASYNC_THROWS -> task<void> {
			(co_await run_one.template operator()<S>(), ...);
		}(::std::make_index_sequence<Plan.segment_count>{});
		co_return static_cast<RetOffset>(cur_off);
	}
	else
	{
		::fast_io::details::positioned_intfpos_pair active{};
		auto run_one = [&]<::std::size_t SegI>() FAST_IO_ASYNC_THROWS -> task<void> {
			constexpr auto seg{Plan.segments[SegI]};
			constexpr bool seg_line{Line && (SegI + 1u == Plan.segment_count)};
			if constexpr (SegI == 0u)
			{
				if constexpr (!seg.has_anchor)
				{
					active = ::fast_io::details::pin_pprint_endpoint_pair(ep, ::fast_io::mnp::dev_cur(0));
				}
				else
				{
					auto const &anc{::fast_io::containers::get<seg.anchor_idx>(values)};
					using anc_t = ::std::remove_cvref_t<decltype(anc)>;
					if constexpr (::fast_io::task_cur_coordinate<anc_t>)
					{
						active = ::fast_io::details::advance_pprint_endpoint_pair(
							ep, ::fast_io::details::pin_pprint_endpoint_pair(ep, ::fast_io::mnp::dev_cur(0)), anc);
					}
					else
					{
						active = ::fast_io::details::pin_pprint_endpoint_pair(ep, anc);
					}
				}
			}
			else
			{
				active = ::fast_io::details::advance_pprint_endpoint_pair(
					ep, active, ::fast_io::containers::get<seg.anchor_idx>(values));
			}
			if constexpr (seg.payload_len != 0u)
			{
				auto seg_vals{slice_seg_values_tuple<seg.payload_begin>(
					values, ::std::make_index_sequence<seg.payload_len>{})};
				active.off = co_await drive_positioned_or_region_print<seg_line, false, Char, RetOffset>(
					capture<ep_clean_t &>{ep}, static_cast<::std::uint_least64_t>(active.off),
					::fast_io::freestanding::move(seg_vals), ::std::make_index_sequence<seg.payload_len>{}, active.sdir);
			}
			else if constexpr (seg_line)
			{
				active.off = co_await issue_positioned_or_region_print<true, false, Char>(
					::fast_io::manipulators::async(ep), ::fast_io::fpos(active.off, active.sdir));
			}
		};
		co_await [&]<::std::size_t... S>(::std::index_sequence<S...>) FAST_IO_ASYNC_THROWS -> task<void> {
			(co_await run_one.template operator()<S>(), ...);
		}(::std::make_index_sequence<Plan.segment_count>{});
		co_return static_cast<RetOffset>(active.off);
	}
}

template <bool Line, bool IsRegion, typename DefaultChar, typename Ep, typename... Args>
[[nodiscard]] inline task<::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t>>
issue_segmented_async_pr_print(Ep &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Args...>};
	if constexpr (!IsRegion && sizeof...(Args) == 0u)
	{
		return issue_positioned_or_region_print<Line, false, DefaultChar>(
			::fast_io::freestanding::forward<Ep>(out), ::fast_io::mnp::dev_cur(0));
	}
	else if constexpr (!IsRegion && plan.segment_count == 1u && !plan.segments[0].has_anchor)
	{
		return issue_positioned_or_region_print<Line, false, DefaultChar>(
			::fast_io::freestanding::forward<Ep>(out), ::fast_io::mnp::dev_cur(0),
			::fast_io::freestanding::forward<Args>(args)...);
	}
	else if constexpr (plan.segment_count == 1u && plan.segments[0].has_anchor)
	{
		auto tup{::fast_io::containers::forward_as_tuple(::fast_io::freestanding::forward<Args>(args)...)};
		auto &&anc{::fast_io::details::segmented_io::forward_tuple_elem<0u>(tup)};
		using anc_t = ::std::remove_cvref_t<decltype(anc)>;
		if constexpr (!::fast_io::task_cur_coordinate<anc_t>)
		{
			return ::fast_io::details::segmented_io::invoke_payload_slice<1u, plan.segments[0].payload_len>(
				[&](auto &&...pargs) FAST_IO_HERBCEPTIONS_THROWS {
					return issue_positioned_or_region_print<Line, IsRegion, DefaultChar>(
						::fast_io::freestanding::forward<Ep>(out), anc,
						::fast_io::freestanding::forward<decltype(pargs)>(pargs)...);
				},
				tup);
		}
	}
	using clean_ep = unwrapped_async_t<Ep>;
	using Char = typename decltype(select_async_char_domain<DefaultChar, clean_ep>())::type;
	using ret_t = ::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t>;
	decltype(auto) clean_fwd{unwrap_async_operand(static_cast<Ep &&>(out))};
	return task_materialize_access::call<task<ret_t>>([&]() FAST_IO_ASYNC_THROWS {
		return with_seg_captured_fields<Char>(
			[&](auto &&values) FAST_IO_ASYNC_THROWS {
				return drive_multi_segmented_async_print<Line, IsRegion, Char, ret_t, plan>(
					capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
					static_cast<decltype(values)>(values));
			},
			static_cast<Args &&>(args)...);
	});
}

template <bool IsRegion, typename Char, typename RetOffset, auto Plan, typename Ep,
		  typename BindingsTuple, bool... AllMarked>
inline task<RetOffset> drive_multi_segmented_async_scan(
	capture<Ep> in_cap, BindingsTuple bindings, ::std::integer_sequence<bool, AllMarked...>) FAST_IO_ASYNC_THROWS
{
	static constexpr bool marked_arr[]{AllMarked..., false};
	auto &ep{in_cap.get()};
	using ep_clean_t = ::std::remove_cvref_t<decltype(ep)>;
	if constexpr (IsRegion)
	{
		::std::size_t const rsize{
			::fast_io::details::any_itranscoder_wrapper<ep_clean_t>
				? region_size_define(::fast_io::details::region_itranscoder_root(ep))
				: region_size_define(ep)};
		::std::size_t cur_off{};
		auto run_one = [&]<::std::size_t SegI>() FAST_IO_ASYNC_THROWS -> task<void> {
			constexpr auto seg{Plan.segments[SegI]};
			static_assert(seg.has_anchor);
			auto const &anc{::fast_io::containers::get<seg.anchor_idx>(bindings)};
			using anc_t = ::std::remove_cvref_t<decltype(anc)>;
			if constexpr (SegI == 0u)
			{
				cur_off = ::fast_io::details::resolve_region_offset(rsize, anc);
			}
			else if constexpr (::fast_io::task_cur_coordinate<anc_t>)
			{
				cur_off = ::fast_io::details::resolve_region_task_cur_offset(rsize, cur_off, anc);
			}
			else
			{
				cur_off = ::fast_io::details::resolve_region_offset(rsize, anc);
			}
			if constexpr (seg.payload_len != 0u)
			{
				auto seg_binds{slice_seg_values_tuple<seg.payload_begin>(
					bindings, ::std::make_index_sequence<seg.payload_len>{})};
				cur_off = co_await [&]<::std::size_t... J>(::std::index_sequence<J...>) FAST_IO_ASYNC_THROWS {
					if constexpr (!(marked_arr[seg.payload_begin + J] || ...))
					{
						return drive_unmarked_positioned_or_region_scan<true, Char, RetOffset>(
							capture<ep_clean_t &>{ep}, cur_off, ::fast_io::freestanding::move(seg_binds),
							::std::index_sequence<J...>{}, ::fast_io::seekdir::beg);
					}
					else
					{
						return drive_positioned_or_region_scan<true, Char, RetOffset>(
							capture<ep_clean_t &>{ep}, cur_off, ::fast_io::freestanding::move(seg_binds),
							::std::index_sequence<J...>{},
							::std::integer_sequence<bool, marked_arr[seg.payload_begin + J]...>{},
							::fast_io::seekdir::beg);
					}
				}(::std::make_index_sequence<seg.payload_len>{});
			}
		};
		co_await [&]<::std::size_t... S>(::std::index_sequence<S...>) FAST_IO_ASYNC_THROWS -> task<void> {
			(co_await run_one.template operator()<S>(), ...);
		}(::std::make_index_sequence<Plan.segment_count>{});
		co_return static_cast<RetOffset>(cur_off);
	}
	else
	{
		::fast_io::details::positioned_intfpos_pair active{};
		auto run_one = [&]<::std::size_t SegI>() FAST_IO_ASYNC_THROWS -> task<void> {
			constexpr auto seg{Plan.segments[SegI]};
			if constexpr (SegI == 0u)
			{
				if constexpr (!seg.has_anchor)
				{
					active = ::fast_io::details::pin_pscan_endpoint_pair(ep, ::fast_io::mnp::dev_cur(0));
				}
				else
				{
					auto const &anc{::fast_io::containers::get<seg.anchor_idx>(bindings)};
					using anc_t = ::std::remove_cvref_t<decltype(anc)>;
					if constexpr (::fast_io::task_cur_coordinate<anc_t>)
					{
						active = ::fast_io::details::advance_pscan_endpoint_pair(
							ep, ::fast_io::details::pin_pscan_endpoint_pair(ep, ::fast_io::mnp::dev_cur(0)), anc);
					}
					else
					{
						active = ::fast_io::details::pin_pscan_endpoint_pair(ep, anc);
					}
				}
			}
			else
			{
				active = ::fast_io::details::advance_pscan_endpoint_pair(
					ep, active, ::fast_io::containers::get<seg.anchor_idx>(bindings));
			}
			if constexpr (seg.payload_len != 0u)
			{
				auto seg_binds{slice_seg_values_tuple<seg.payload_begin>(
					bindings, ::std::make_index_sequence<seg.payload_len>{})};
				active.off = co_await [&]<::std::size_t... J>(::std::index_sequence<J...>) FAST_IO_ASYNC_THROWS {
					if constexpr (!(marked_arr[seg.payload_begin + J] || ...))
					{
						return drive_unmarked_positioned_or_region_scan<false, Char, RetOffset>(
							capture<ep_clean_t &>{ep}, static_cast<::std::uint_least64_t>(active.off),
							::fast_io::freestanding::move(seg_binds), ::std::index_sequence<J...>{}, active.sdir);
					}
					else
					{
						return drive_positioned_or_region_scan<false, Char, RetOffset>(
							capture<ep_clean_t &>{ep}, static_cast<::std::uint_least64_t>(active.off),
							::fast_io::freestanding::move(seg_binds), ::std::index_sequence<J...>{},
							::std::integer_sequence<bool, marked_arr[seg.payload_begin + J]...>{}, active.sdir);
					}
				}(::std::make_index_sequence<seg.payload_len>{});
			}
		};
		co_await [&]<::std::size_t... S>(::std::index_sequence<S...>) FAST_IO_ASYNC_THROWS -> task<void> {
			(co_await run_one.template operator()<S>(), ...);
		}(::std::make_index_sequence<Plan.segment_count>{});
		co_return static_cast<RetOffset>(active.off);
	}
}

template <bool IsRegion, typename DefaultChar, typename Ep, typename... Args>
[[nodiscard]] inline task<::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t>>
issue_segmented_async_pr_scan(Ep &&in, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Args...>};
	if constexpr (!IsRegion && sizeof...(Args) == 0u)
	{
		return issue_positioned_or_region_scan<false, DefaultChar>(
			::fast_io::freestanding::forward<Ep>(in), ::fast_io::mnp::dev_cur(0));
	}
	else if constexpr (!IsRegion && plan.segment_count == 1u && !plan.segments[0].has_anchor)
	{
		return issue_positioned_or_region_scan<false, DefaultChar>(
			::fast_io::freestanding::forward<Ep>(in), ::fast_io::mnp::dev_cur(0),
			::fast_io::freestanding::forward<Args>(args)...);
	}
	else if constexpr (plan.segment_count == 1u && plan.segments[0].has_anchor)
	{
		auto tup{::fast_io::containers::forward_as_tuple(::fast_io::freestanding::forward<Args>(args)...)};
		auto &&anc{::fast_io::details::segmented_io::forward_tuple_elem<0u>(tup)};
		using anc_t = ::std::remove_cvref_t<decltype(anc)>;
		if constexpr (!::fast_io::task_cur_coordinate<anc_t>)
		{
			return ::fast_io::details::segmented_io::invoke_payload_slice<1u, plan.segments[0].payload_len>(
				[&](auto &&...pargs) FAST_IO_HERBCEPTIONS_THROWS {
					return issue_positioned_or_region_scan<IsRegion, DefaultChar>(
						::fast_io::freestanding::forward<Ep>(in), anc,
						::fast_io::freestanding::forward<decltype(pargs)>(pargs)...);
				},
				tup);
		}
	}
	using clean_ep = unwrapped_async_t<Ep>;
	using Char = typename decltype(select_async_char_domain<DefaultChar, clean_ep>())::type;
	using ret_t = ::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t>;
	decltype(auto) clean_fwd{unwrap_async_operand(static_cast<Ep &&>(in))};
	return task_materialize_access::call<task<ret_t>>([&]() FAST_IO_ASYNC_THROWS {
		return with_seg_bound_scan_fields<Char>(
			[&](auto &&bindings) FAST_IO_ASYNC_THROWS {
				return drive_multi_segmented_async_scan<IsRegion, Char, ret_t, plan>(
					capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
					static_cast<decltype(bindings)>(bindings),
					::std::integer_sequence<
						bool,
						(!::fast_io::io_coordinate<::std::remove_cvref_t<Args>> &&
						 annotated_operand<Args> && async_scan_consumer<Char, unannotated_t<Args>>)...>{});
			},
			static_cast<Args &&>(args)...);
	});
}

// Segmented Async Stream (`S`) Helpers (`io::print`, `io::println`, `io::scan` with `io_coordinate`)
template <bool EpMarked, typename Ep, typename SavedTuple, ::std::size_t... J>
inline task<void> emit_async_stream_saved_slice(
	Ep &ep, SavedTuple saved, ::std::index_sequence<J...>) FAST_IO_ASYNC_THROWS
{
	using Char = typename output_ref_type<Ep>::output_char_type;
	decltype(auto) out{::fast_io::operations::output_stream_ref(ep)};
	using out_t = ::std::remove_cvref_t<decltype(out)>;
	auto emit_chunk = [&](Char const *f, Char const *l) FAST_IO_ASYNC_THROWS -> task<void> {
		if (f == l)
		{
			co_return;
		}
		if constexpr (EpMarked && awaitable_output<out_t>)
		{
			auto const *data{reinterpret_cast<::std::byte const *>(f)};
			::std::size_t rem{static_cast<::std::size_t>(l - f) * sizeof(Char)};
			while (rem != 0u)
			{
				auto const [cnt, err]{co_await async_write_some_define(out, data, rem)};
				if (err.raise != nullptr) [[unlikely]]
				{
					err.raise(err.code);
				}
				if (cnt == 0u || cnt > rem) [[unlikely]]
				{
					raise_invalid_progress(0);
				}
				data += cnt;
				rem -= cnt;
			}
		}
		else if constexpr (immediate_output<out_t>)
		{
			write_observed(out, f, l);
		}
		else
		{
			co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS { write_observed(out, f, l); });
		}
	};
	auto emit_one = [&]<::std::size_t K>() FAST_IO_ASYNC_THROWS -> task<void> {
		auto &val{::fast_io::containers::get<K>(saved)};
		using val_t = ::std::remove_cvref_t<decltype(val)>;
		if constexpr (::std::same_as<val_t, print_record<Char>>)
		{
			co_await emit_chunk(val.begin(), val.end());
		}
		else
		{
			typename print_field_cursor<Char, val_t>::type cur{};
			constexpr ::std::size_t cap{(sizeof(::std::size_t) <= 2u ? 128u : 4096u) / sizeof(Char)};
			Char local[cap];
			for (;;)
			{
				auto next{generate_field(cur, val, local, local + cap)};
				if (next.iter != local)
				{
					co_await emit_chunk(local, next.iter);
				}
				if (next.done)
				{
					break;
				}
			}
		}
	};
	(co_await emit_one.template operator()<J>(), ...);
}

template <bool Line, bool EpMarked, auto Plan, typename Ep, typename ValuesTuple>
inline task<void> drive_segmented_async_stream_print(
	capture<Ep> out_cap, ValuesTuple values) FAST_IO_ASYNC_THROWS
{
	auto &ep{out_cap.get()};
	using Char = typename output_ref_type<Ep>::output_char_type;
	decltype(auto) outref{::fast_io::operations::output_stream_ref(ep)};
	using outref_t = ::std::remove_cvref_t<decltype(outref)>;
	auto run_one = [&]<::std::size_t SegI>() FAST_IO_ASYNC_THROWS -> task<void> {
		constexpr auto seg{Plan.segments[SegI]};
		constexpr bool seg_line{Line && (SegI + 1u == Plan.segment_count)};
		if constexpr (seg.has_anchor)
		{
			auto const &anc{::fast_io::containers::get<seg.anchor_idx>(values)};
			if constexpr (immediate_output<outref_t>)
			{
				::fast_io::details::transmit_mnp::seek_stream_output_for_transmit(ep, anc);
			}
			else
			{
				co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					::fast_io::details::transmit_mnp::seek_stream_output_for_transmit(ep, anc);
				});
			}
		}
		if constexpr (seg.payload_len != 0u)
		{
			auto seg_vals{slice_seg_values_tuple<seg.payload_begin>(
				values, ::std::make_index_sequence<seg.payload_len>{})};
			co_await emit_async_stream_saved_slice<EpMarked>(
				ep, ::fast_io::freestanding::move(seg_vals), ::std::make_index_sequence<seg.payload_len>{});
		}
		if constexpr (seg_line)
		{
			Char const nl{::fast_io::char_literal_v<u8'\n', Char>};
			if constexpr (EpMarked && awaitable_output<outref_t>)
			{
				auto const *data{reinterpret_cast<::std::byte const *>(__builtin_addressof(nl))};
				::std::size_t rem{sizeof(Char)};
				while (rem != 0u)
				{
					auto const [cnt, err]{co_await async_write_some_define(outref, data, rem)};
					if (err.raise != nullptr) [[unlikely]]
					{
						err.raise(err.code);
					}
					if (cnt == 0u || cnt > rem) [[unlikely]]
					{
						raise_invalid_progress(0);
					}
					data += cnt;
					rem -= cnt;
				}
			}
			else if constexpr (immediate_output<outref_t>)
			{
				write_observed(outref, __builtin_addressof(nl), __builtin_addressof(nl) + 1);
			}
			else
			{
				co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					write_observed(outref, __builtin_addressof(nl), __builtin_addressof(nl) + 1);
				});
			}
		}
	};
	co_await [&]<::std::size_t... S>(::std::index_sequence<S...>) FAST_IO_ASYNC_THROWS -> task<void> {
		(co_await run_one.template operator()<S>(), ...);
	}(::std::make_index_sequence<Plan.segment_count>{});
	if constexpr (::fast_io::operations::decay::defines::has_output_stream_buffer_flush_define<outref_t>)
	{
		if constexpr (immediate_output<outref_t>)
		{
			::fast_io::operations::decay::output_stream_buffer_flush_decay(outref);
		}
		else
		{
			co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
				::fast_io::operations::decay::output_stream_buffer_flush_decay(outref);
			});
		}
	}
}

template <bool Line, typename O, typename... Args>
consteval bool segmented_async_stream_print_ok() noexcept
{
	using raw_o = unwrapped_async_t<O>;
	if constexpr (!output_device<raw_o>)
	{
		return false;
	}
	else if constexpr (!::fast_io::details::transmit_mnp::is_seekable_out_stream<raw_o>())
	{
		return false;
	}
	else
	{
		using Char = typename output_ref_type<raw_o>::output_char_type;
		auto one_ok = []<typename A>() consteval noexcept -> bool {
			if constexpr (::fast_io::io_coordinate<::std::remove_cvref_t<A>>)
			{
				return true;
			}
			else if constexpr (annotated_operand<A>)
			{
				return async_print_producer<Char, unannotated_t<A>> || marked_printable<Line, raw_o, unannotated_t<A>>;
			}
			else
			{
				return marked_printable<Line, raw_o, A>;
			}
		};
		return (one_ok.template operator()<Args>() && ...);
	}
}

template <typename I, typename... Args>
consteval bool segmented_async_stream_scan_ok() noexcept
{
	using raw_i = unwrapped_async_t<I>;
	if constexpr (!input_device<raw_i>)
	{
		return false;
	}
	else if constexpr (!::fast_io::details::transmit_mnp::is_seekable_in_stream<raw_i>())
	{
		return false;
	}
	else
	{
		auto one_ok = []<typename A>() consteval noexcept -> bool {
			if constexpr (::fast_io::io_coordinate<::std::remove_cvref_t<A>>)
			{
				return true;
			}
			else
			{
				return async_scan_pack<raw_i, A>();
			}
		};
		return (one_ok.template operator()<Args>() && ...);
	}
}

template <auto Plan, typename Ep, typename BindingsTuple>
inline task<void> drive_segmented_async_stream_scan(
	capture<Ep> in_cap, BindingsTuple bindings) FAST_IO_ASYNC_THROWS
{
	auto &ep{in_cap.get()};
	decltype(auto) inref{::fast_io::operations::input_stream_ref(ep)};
	using inref_t = ::std::remove_cvref_t<decltype(inref)>;
	auto run_one = [&]<::std::size_t SegI>() FAST_IO_ASYNC_THROWS -> task<void> {
		constexpr auto seg{Plan.segments[SegI]};
		if constexpr (seg.has_anchor)
		{
			auto const &anc{::fast_io::containers::get<seg.anchor_idx>(bindings)};
			if constexpr (immediate_input<inref_t>)
			{
				::fast_io::details::transmit_mnp::seek_stream_input_for_transmit(ep, anc);
			}
			else
			{
				co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					::fast_io::details::transmit_mnp::seek_stream_input_for_transmit(ep, anc);
				});
			}
		}
		if constexpr (seg.payload_len != 0u)
		{
			co_await [&]<::std::size_t... J>(::std::index_sequence<J...>) FAST_IO_ASYNC_THROWS -> task<void> {
				if constexpr (immediate_input<inref_t>)
				{
					scan_marked_ref(inref, ::fast_io::containers::get<seg.payload_begin + J>(bindings).get()...);
				}
				else
				{
					co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
						scan_marked_ref(inref, ::fast_io::containers::get<seg.payload_begin + J>(bindings).get()...);
					});
				}
			}(::std::make_index_sequence<seg.payload_len>{});
		}
	};
	co_await [&]<::std::size_t... S>(::std::index_sequence<S...>) FAST_IO_ASYNC_THROWS -> task<void> {
		(co_await run_one.template operator()<S>(), ...);
	}(::std::make_index_sequence<Plan.segment_count>{});
}

/*
 * Async Region (`R`) argument classifier:
 *   0 = valid (leading `region_coordinate` + valid `region_mid_coordinate` mid-call)
 *   1 = loose 2-arg `seekdir` tag anywhere
 *   2 = `mnp::dev_cur` passed to `R`
 *   3 = `mnp::task_cur` passed as initial anchor of `R`
 *   4 = missing mandatory leading `region_coordinate`
 */
template <typename... Args>
consteval int classify_async_region_args() noexcept
{
	if constexpr (::fast_io::details::pack_has_loose_seekdir_anchor_v<Args...>)
	{
		return 1;
	}
	else if constexpr (sizeof...(Args) == 0u)
	{
		return 4;
	}
	else
	{
		constexpr bool is_reg[]{::fast_io::region_coordinate<::std::remove_cvref_t<Args>>...};
		constexpr bool is_task[]{::fast_io::task_cur_coordinate<::std::remove_cvref_t<Args>>...};
		constexpr bool is_dev[]{
			(::fast_io::positioned_coordinate<::std::remove_cvref_t<Args>> &&
			 !::fast_io::region_coordinate<::std::remove_cvref_t<Args>>)...};
		for (::std::size_t i{}; i != sizeof...(Args); ++i)
		{
			if (is_dev[i])
			{
				return 2;
			}
		}
		if (is_task[0])
		{
			return 3;
		}
		if (!is_reg[0])
		{
			return 4;
		}
		return 0;
	}
}

template <bool IsRegion, typename DstCap>
inline task<::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t>>
drive_async_fill_chunks(DstCap dst_cap, ::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t> off,
						::std::size_t cnt, ::std::byte val,
						::fast_io::seekdir pos_sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t> fin{};
	if constexpr (IsRegion)
	{
		::std::size_t const rsize{region_size_define(dst_cap.get())};
		if (!::fast_io::details::region_range_valid(rsize, off, cnt)) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
		fin = off + cnt;
	}
	else
	{
		::fast_io::details::validate_positioned_request_coord(off, pos_sdir);
		fin = ::fast_io::details::positioned_offset_step_add(off, pos_sdir, cnt);
	}
	if (cnt == 0u)
	{
		co_return fin;
	}
	constexpr ::std::size_t chunk_sz{4096u};
	::std::byte pat[chunk_sz];
	::fast_io::details::my_memset(pat, static_cast<int>(static_cast<unsigned char>(val)), cnt < chunk_sz ? cnt : chunk_sz);
	::std::uint_least64_t cur{static_cast<::std::uint_least64_t>(off)};
	::std::size_t rem{cnt};
	while (rem != 0u)
	{
		::std::size_t const step{rem < chunk_sz ? rem : chunk_sz};
		co_await async_write_all_chunk_ep<true, IsRegion>(dst_cap.get(), cur, pat, step, pos_sdir);
		cur += step;
		rem -= step;
	}
	co_return fin;
}

template <bool IsRegion, bool InAsync, bool OutAsync, typename InCap, typename OutCap, typename Engine>
inline task<::std::conditional_t<IsRegion, ::fast_io::region_transcode_result, ::fast_io::positioned_transcode_result>>
drive_async_chunked_transcode(
	InCap ic, ::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t> in_off, ::std::size_t in_len,
	OutCap oc, ::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t> out_off,
	Engine eng,
	::fast_io::seekdir in_sdir,
	::fast_io::seekdir out_sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t rem_out{};
	::std::conditional_t<IsRegion, ::std::size_t, ::fast_io::intfpos_t> end_in{};
	if constexpr (IsRegion)
	{
		::std::size_t const in_size{region_size_define(ic.get())};
		::std::size_t const out_size{region_size_define(oc.get())};
		if (!::fast_io::details::region_range_valid(in_size, in_off, in_len)) [[unlikely]]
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
		rem_out = out_size - out_off;
		end_in = in_off + in_len;
	}
	else
	{
		::fast_io::details::validate_positioned_request_coord(in_off, in_sdir);
		::fast_io::details::validate_positioned_request_coord(out_off, out_sdir);
		end_in = ::fast_io::details::positioned_offset_step_add(in_off, in_sdir, in_len);
	}
	::std::uint_least64_t cur_in{static_cast<::std::uint_least64_t>(in_off)};
	::std::uint_least64_t cur_out{static_cast<::std::uint_least64_t>(out_off)};
	::std::size_t rem_in{in_len};
	::std::size_t written{};
	typename print_record<char>::base stage;
	auto stage_emit = [&](::std::byte const *ef, ::std::byte const *el) FAST_IO_HERBCEPTIONS_THROWS {
		if (ef != el)
		{
			auto ref{::fast_io::operations::output_stream_ref(stage)};
			::fast_io::operations::decay::write_all_bytes_decay(ref, ef, el);
		}
	};
	auto flush_stage = [&]() FAST_IO_HERBCEPTIONS_THROWS -> task<void> {
		auto const *const p{reinterpret_cast<::std::byte const *>(stage.begin_ptr)};
		::std::size_t const n{static_cast<::std::size_t>(stage.curr_ptr - stage.begin_ptr)};
		if constexpr (IsRegion)
		{
			if (n > rem_out) [[unlikely]]
			{
				if (rem_out != 0u)
				{
					co_await async_write_all_chunk_ep<OutAsync, true>(
						oc.get(), cur_out, p, rem_out, ::fast_io::seekdir::beg);
				}
				::fast_io::details::raise_region_overflow();
			}
		}
		if (n != 0u)
		{
			if constexpr (!IsRegion)
			{
				(void)::fast_io::details::positioned_offset_step_add(
					static_cast<::fast_io::intfpos_t>(cur_out), out_sdir, n);
			}
			co_await async_write_all_chunk_ep<OutAsync, IsRegion>(oc.get(), cur_out, p, n, out_sdir);
			cur_out += n;
			if constexpr (IsRegion)
			{
				rem_out -= n;
			}
			written += n;
			stage.curr_ptr = stage.begin_ptr;
		}
	};
	async_transcode_scratch_buffer scratch_in{in_len};
	::std::byte *const in_buf{scratch_in.ptr};
	::std::size_t const chunk_sz{scratch_in.cap};
	using from_u = typename Engine::from_value_type;
	::std::size_t carry{};
	while (rem_in != 0u)
	{
		::std::size_t const want{(chunk_sz - carry) < rem_in ? (chunk_sz - carry) : rem_in};
		::std::size_t const got{
			co_await async_read_chunk_ep<InAsync, IsRegion>(ic.get(), cur_in, in_buf + carry, want, in_sdir)};
		if (got == 0u) [[unlikely]]
		{
			::fast_io::details::raise_region_eof();
		}
		cur_in += got;
		rem_in -= got;
		::std::size_t const total{carry + got};
		::std::size_t const aligned{(total / sizeof(from_u)) * sizeof(from_u)};
		if (aligned != 0u)
		{
			::fast_io::details::drive_region_transcode_bytes<char>(eng, in_buf, in_buf + aligned, stage_emit, false);
			co_await flush_stage();
		}
		carry = total - aligned;
		if (carry != 0u)
		{
			__builtin_memmove(in_buf, in_buf + aligned, carry);
		}
	}
	if (carry != 0u) [[unlikely]]
	{
		::fast_io::details::raise_region_invalid();
	}
	::fast_io::details::drive_region_transcode_bytes<char>(eng, nullptr, nullptr, stage_emit, true);
	co_await flush_stage();
	if constexpr (IsRegion)
	{
		co_return ::fast_io::region_transcode_result{in_len, written, end_in, static_cast<::std::size_t>(cur_out)};
	}
	else
	{
		co_return ::fast_io::positioned_transcode_result{
			in_len, written, end_in, static_cast<::fast_io::intfpos_t>(cur_out)};
	}
}

template <::fast_io::details::transmit_completion_mode Mode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  typename InEp, typename InPos, typename OutEp, typename OutPos>
[[nodiscard]] inline task<::fast_io::transmit_result>
launch_async_transmit(InEp &&in_ep, InPos in_pos,
					  OutEp &&out_ep, OutPos out_pos,
					  ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) ri{unwrap_async_operand(::fast_io::freestanding::forward<InEp>(in_ep))};
	decltype(auto) ro{unwrap_async_operand(::fast_io::freestanding::forward<OutEp>(out_ep))};
	return task_materialize_access::call<task<::fast_io::transmit_result>>([&]() FAST_IO_ASYNC_THROWS {
		::std::uint_least64_t in_off{};
		::fast_io::seekdir in_sdir{::fast_io::seekdir::beg};
		if constexpr (InM == ::fast_io::details::transmit_endpoint_model::positioned)
		{
			auto const pair{::fast_io::details::pin_positioned_device_pair<false>(ri, in_pos)};
			in_off = static_cast<::std::uint_least64_t>(pair.off);
			in_sdir = pair.sdir;
		}
		else if constexpr (InM == ::fast_io::details::transmit_endpoint_model::region)
		{
			in_off = ::fast_io::details::resolve_region_offset(region_size_define(ri), in_pos);
		}
		else
		{
			static_cast<void>(in_pos);
		}
		::std::uint_least64_t out_off{};
		::fast_io::seekdir out_sdir{::fast_io::seekdir::beg};
		if constexpr (OutM == ::fast_io::details::transmit_endpoint_model::positioned)
		{
			auto const pair{::fast_io::details::pin_positioned_device_pair<true>(ro, out_pos)};
			out_off = static_cast<::std::uint_least64_t>(pair.off);
			out_sdir = pair.sdir;
		}
		else if constexpr (OutM == ::fast_io::details::transmit_endpoint_model::region)
		{
			out_off = ::fast_io::details::resolve_region_offset(region_size_define(ro), out_pos);
		}
		else
		{
			static_cast<void>(out_pos);
		}
		return async_transmit_unified_engine<
			Mode, InM, OutM, has_async_intent<InEp>, has_async_intent<OutEp>>(
			make_capture(static_cast<decltype(ri)>(ri)), in_off,
			make_capture(static_cast<decltype(ro)>(ro)), out_off, bytes, in_sdir, out_sdir);
	});
}

template <::fast_io::details::transmit_completion_mode DefaultMode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  typename InEp, typename... Tail>
inline constexpr auto async_transmit_plan_v{
	::fast_io::details::transmit_mnp::transmit_plan_v<
		DefaultMode, InM, OutM, unwrapped_async_t<InEp>, unwrapped_async_t<Tail>...>};

template <typename RawIn, typename TailCapsTuple>
struct async_io_transmit_coro_state
{
	RawIn *raw_in;
	typename ::std::remove_reference_t<
		decltype(::fast_io::containers::get<0u>(::std::declval<TailCapsTuple &>()).get())> *unused_pad{};
};

template <::fast_io::details::transmit_endpoint_model EpM, bool IsOut, typename RawEp, typename Coord>
inline task<void> async_io_transmit_apply_anchor_coro(
	RawEp &raw_ep,
	::fast_io::details::positioned_intfpos_pair &active,
	bool &est,
	Coord const &coord) FAST_IO_ASYNC_THROWS
{
	namespace tmnp = ::fast_io::details::transmit_mnp;
	using ::fast_io::details::transmit_endpoint_model;
	if constexpr (EpM == transmit_endpoint_model::stream)
	{
		if constexpr (!IsOut)
		{
			decltype(auto) inref{::fast_io::operations::input_stream_ref(raw_ep)};
			if constexpr (immediate_input<::std::remove_cvref_t<decltype(inref)>>)
			{
				tmnp::apply_transmit_anchor<false, EpM>(raw_ep, active, est, coord);
			}
			else
			{
				auto blk{invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					tmnp::apply_transmit_anchor<false, EpM>(raw_ep, active, est, coord);
				})};
				co_await blk;
			}
		}
		else
		{
			decltype(auto) outref{::fast_io::operations::output_stream_ref(raw_ep)};
			if constexpr (immediate_output<::std::remove_cvref_t<decltype(outref)>>)
			{
				tmnp::apply_transmit_anchor<true, EpM>(raw_ep, active, est, coord);
			}
			else
			{
				auto blk{invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					tmnp::apply_transmit_anchor<true, EpM>(raw_ep, active, est, coord);
				})};
				co_await blk;
			}
		}
	}
	else
	{
		tmnp::apply_transmit_anchor<IsOut, EpM>(raw_ep, active, est, coord);
	}
	co_return;
}

template <::fast_io::details::transmit_completion_mode SegMode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  bool InAsync,
		  bool HasTranscode,
		  typename RawIn,
		  typename RawOut,
		  typename Eng>
inline task<void> async_io_transmit_run_seg_coro(
	RawIn &raw_in,
	::fast_io::details::positioned_intfpos_pair &in_active,
	RawOut &raw_out,
	::fast_io::details::positioned_intfpos_pair &out_active,
	::std::uint_least64_t seg_bytes,
	Eng &eng,
	::fast_io::uintfpos_t &total_tx) FAST_IO_ASYNC_THROWS
{
	namespace tmnp = ::fast_io::details::transmit_mnp;
	using ::fast_io::details::transmit_endpoint_model;
	using raw_in_t = ::std::remove_cvref_t<RawIn>;
	using raw_out_t = ::std::remove_cvref_t<RawOut>;
	if constexpr (!HasTranscode)
	{
		(void)eng;
		auto sub_op{async_transmit_unified_engine<SegMode, InM, OutM, InAsync, true>(
			capture<raw_in_t &>{raw_in},
			InM == transmit_endpoint_model::stream ? 0u : static_cast<::std::uint_least64_t>(in_active.off),
			capture<raw_out_t &>{raw_out},
			OutM == transmit_endpoint_model::stream ? 0u : static_cast<::std::uint_least64_t>(out_active.off),
			seg_bytes, in_active.sdir, out_active.sdir)};
		auto const r{co_await sub_op};
		if constexpr (InM == transmit_endpoint_model::positioned)
		{
			in_active.off = ::fast_io::details::positioned_offset_step_add(
				in_active.off, in_active.sdir, static_cast<::std::size_t>(r.transmitted));
		}
		else if constexpr (InM == transmit_endpoint_model::region)
		{
			in_active.off += static_cast<::fast_io::intfpos_t>(r.transmitted);
		}
		if constexpr (OutM == transmit_endpoint_model::positioned)
		{
			out_active.off = ::fast_io::details::positioned_offset_step_add(
				out_active.off, out_active.sdir, static_cast<::std::size_t>(r.transmitted));
		}
		else if constexpr (OutM == transmit_endpoint_model::region)
		{
			out_active.off += static_cast<::fast_io::intfpos_t>(r.transmitted);
		}
		total_tx += r.transmitted;
	}
	else
	{
		constexpr bool both_contig_reg{
			InM == transmit_endpoint_model::region && OutM == transmit_endpoint_model::region &&
			::fast_io::contiguous_input_region<raw_in_t> && ::fast_io::contiguous_output_region<raw_out_t>};
		if constexpr (both_contig_reg)
		{
			auto const step{tmnp::run_one_transmit_segment<SegMode, InM, OutM, true>(
				raw_in, in_active, raw_out, out_active, seg_bytes, eng)};
			in_active = step.next_in;
			out_active = step.next_out;
			total_tx += step.transmitted;
		}
		else
		{
			auto blk{invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
				return tmnp::run_one_transmit_segment<SegMode, InM, OutM, true>(
					raw_in, in_active, raw_out, out_active, seg_bytes, eng);
			})};
			auto const step{co_await blk};
			in_active = step.next_in;
			out_active = step.next_out;
			total_tx += step.transmitted;
		}
	}
	co_return;
}

template <::std::size_t S,
		  ::fast_io::details::transmit_completion_mode DefaultMode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  bool InAsync,
		  auto Plan,
		  typename RawIn,
		  typename RawOut,
		  typename TailCapsTuple,
		  typename Eng>
inline task<void> async_io_transmit_exec_segments_coro(
	RawIn &raw_in,
	RawOut &raw_out,
	TailCapsTuple &tail_caps,
	Eng &eng,
	::fast_io::details::positioned_intfpos_pair &in_active,
	::fast_io::details::positioned_intfpos_pair &out_active,
	bool &in_est,
	bool &out_est,
	::fast_io::uintfpos_t &total_tx) FAST_IO_ASYNC_THROWS
{
	namespace tmnp = ::fast_io::details::transmit_mnp;
	using ::fast_io::details::transmit_completion_mode;
	using ::fast_io::details::transmit_endpoint_model;
	if constexpr (S < Plan.num_segments)
	{
		constexpr auto seg{Plan.segments[S]};
		if constexpr (seg.in_mode == tmnp::anchor_src_mode::direct_coord)
		{
			auto op{async_io_transmit_apply_anchor_coro<InM, false>(
				raw_in, in_active, in_est, ::fast_io::containers::get<seg.in_idx>(tail_caps).get())};
			co_await op;
		}
		else if constexpr (seg.in_mode == tmnp::anchor_src_mode::wrapped_ctrl)
		{
			auto op{async_io_transmit_apply_anchor_coro<InM, false>(
				raw_in, in_active, in_est, ::fast_io::containers::get<seg.in_idx>(tail_caps).get().coord)};
			co_await op;
		}
		else if constexpr (seg.in_mode == tmnp::anchor_src_mode::seg_desc)
		{
			auto op{async_io_transmit_apply_anchor_coro<InM, false>(
				raw_in, in_active, in_est, ::fast_io::containers::get<seg.in_idx>(tail_caps).get().in_coord)};
			co_await op;
		}
		else if constexpr (InM == transmit_endpoint_model::positioned)
		{
			if (!in_est)
			{
				in_active = ::fast_io::details::pin_positioned_device_pair<false>(raw_in, ::fast_io::mnp::dev_cur(0));
				in_est = true;
			}
		}

		if constexpr (seg.out_mode == tmnp::anchor_src_mode::direct_coord)
		{
			auto op{async_io_transmit_apply_anchor_coro<OutM, true>(
				raw_out, out_active, out_est, ::fast_io::containers::get<seg.out_idx>(tail_caps).get())};
			co_await op;
		}
		else if constexpr (seg.out_mode == tmnp::anchor_src_mode::wrapped_ctrl)
		{
			auto op{async_io_transmit_apply_anchor_coro<OutM, true>(
				raw_out, out_active, out_est, ::fast_io::containers::get<seg.out_idx>(tail_caps).get().coord)};
			co_await op;
		}
		else if constexpr (seg.out_mode == tmnp::anchor_src_mode::seg_desc)
		{
			auto op{async_io_transmit_apply_anchor_coro<OutM, true>(
				raw_out, out_active, out_est, ::fast_io::containers::get<seg.out_idx>(tail_caps).get().out_coord)};
			co_await op;
		}
		else if constexpr (OutM == transmit_endpoint_model::positioned)
		{
			if (!out_est)
			{
				out_active = ::fast_io::details::pin_positioned_device_pair<true>(raw_out, ::fast_io::mnp::dev_cur(0));
				out_est = true;
			}
		}

		if constexpr (seg.cnt_mode == tmnp::count_src_mode::until_eof_mode)
		{
			auto op{async_io_transmit_run_seg_coro<transmit_completion_mode::until_eof, InM, OutM, InAsync, Plan.has_transcode>(
				raw_in, in_active, raw_out, out_active, 0u, eng, total_tx)};
			co_await op;
		}
		else if constexpr (seg.cnt_mode == tmnp::count_src_mode::direct_int)
		{
			auto const raw_n{::fast_io::containers::get<seg.cnt_idx>(tail_caps).get()};
			if constexpr (::std::signed_integral<::std::remove_cvref_t<decltype(raw_n)>>)
			{
				if (raw_n < 0) [[unlikely]]
				{
					::fast_io::details::raise_region_invalid();
				}
			}
			auto op{async_io_transmit_run_seg_coro<DefaultMode, InM, OutM, InAsync, Plan.has_transcode>(
				raw_in, in_active, raw_out, out_active, static_cast<::std::uint_least64_t>(raw_n), eng, total_tx)};
			co_await op;
		}
		else if constexpr (seg.cnt_mode == tmnp::count_src_mode::wrapped_ctrl_bytes)
		{
			constexpr transmit_completion_mode eff_mode{
				DefaultMode == transmit_completion_mode::some
					? transmit_completion_mode::some
					: transmit_completion_mode::all};
			auto op{async_io_transmit_run_seg_coro<eff_mode, InM, OutM, InAsync, Plan.has_transcode>(
				raw_in, in_active, raw_out, out_active,
				::fast_io::containers::get<seg.cnt_idx>(tail_caps).get().bytes, eng, total_tx)};
			co_await op;
		}
		else
		{
			auto const &sd{::fast_io::containers::get<seg.cnt_idx>(tail_caps).get()};
			if (sd.until_eof)
			{
				auto op{async_io_transmit_run_seg_coro<transmit_completion_mode::until_eof, InM, OutM, InAsync, Plan.has_transcode>(
					raw_in, in_active, raw_out, out_active, 0u, eng, total_tx)};
				co_await op;
			}
			else
			{
				constexpr transmit_completion_mode eff_mode{
					DefaultMode == transmit_completion_mode::some
						? transmit_completion_mode::some
						: transmit_completion_mode::all};
				auto op{async_io_transmit_run_seg_coro<eff_mode, InM, OutM, InAsync, Plan.has_transcode>(
					raw_in, in_active, raw_out, out_active, sd.bytes, eng, total_tx)};
				co_await op;
			}
		}

		if constexpr (S + 1u < Plan.num_segments)
		{
			auto next_op{async_io_transmit_exec_segments_coro<S + 1u, DefaultMode, InM, OutM, InAsync, Plan>(
				raw_in, raw_out, tail_caps, eng, in_active, out_active, in_est, out_est, total_tx)};
			co_await next_op;
		}
	}
	co_return;
}

template <::fast_io::details::transmit_completion_mode DefaultMode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  bool InAsync, auto Plan, typename InCap, typename TailCapsTuple>
inline task<::fast_io::transmit_result> drive_async_io_transmit_coro(
	InCap in_cap, TailCapsTuple tail_caps, bool out_async) FAST_IO_ASYNC_THROWS
{
	static_assert(Plan.error_code == 0);
	(void)out_async;
	auto &raw_in{in_cap.get()};
	auto &raw_out{::fast_io::containers::get<Plan.out_ep_idx>(tail_caps).get()};

	[[maybe_unused]] int dummy_eng{};
	auto get_eng = [&]() constexpr noexcept -> decltype(auto) {
		if constexpr (Plan.has_transcode)
		{
			return (::fast_io::containers::get<Plan.transcode_idx>(tail_caps).get().engine);
		}
		else
		{
			return (dummy_eng);
		}
	};

	::fast_io::details::positioned_intfpos_pair in_active{};
	::fast_io::details::positioned_intfpos_pair out_active{};
	bool in_est{false};
	bool out_est{false};
	::fast_io::uintfpos_t total_tx{};

	auto segs_op{async_io_transmit_exec_segments_coro<0u, DefaultMode, InM, OutM, InAsync, Plan>(
		raw_in, raw_out, tail_caps, get_eng(), in_active, out_active, in_est, out_est, total_tx)};
	co_await segs_op;

	co_return ::fast_io::transmit_result{total_tx};
}

template <::fast_io::details::transmit_completion_mode DefaultMode,
		  ::fast_io::details::transmit_endpoint_model InM,
		  ::fast_io::details::transmit_endpoint_model OutM,
		  typename InEp, typename... Tail>
[[nodiscard]] inline auto execute_async_io_transmit(InEp &&in_ep, Tail &&...tail) FAST_IO_HERBCEPTIONS_THROWS
{
	namespace tmnp = ::fast_io::details::transmit_mnp;
	using ::fast_io::details::transmit_completion_mode;
	using ::fast_io::details::transmit_endpoint_model;
	constexpr auto plan{async_transmit_plan_v<DefaultMode, InM, OutM, InEp, Tail...>};
	static_assert(plan.error_code == 0);
	if constexpr (InM == transmit_endpoint_model::region && OutM == transmit_endpoint_model::region &&
				  !plan.has_transcode && plan.num_segments == 1u &&
				  plan.segments[0].in_mode == tmnp::anchor_src_mode::direct_coord &&
				  plan.segments[0].out_mode == tmnp::anchor_src_mode::direct_coord &&
				  (plan.segments[0].cnt_mode == tmnp::count_src_mode::until_eof_mode ||
				   plan.segments[0].cnt_mode == tmnp::count_src_mode::direct_int))
	{
		auto tup{::fast_io::containers::forward_as_tuple(::fast_io::freestanding::forward<Tail>(tail)...)};
		constexpr auto seg0{plan.segments[0]};
		if constexpr (seg0.cnt_mode == tmnp::count_src_mode::until_eof_mode)
		{
			return dispatch_async_rrtransmit<transmit_completion_mode::until_eof>(
				::fast_io::freestanding::forward<InEp>(in_ep),
				::fast_io::containers::get<seg0.in_idx>(tup),
				::fast_io::details::segmented_io::forward_tuple_elem<plan.out_ep_idx>(tup),
				::fast_io::containers::get<seg0.out_idx>(tup), 0u);
		}
		else
		{
			return dispatch_async_rrtransmit<DefaultMode>(
				::fast_io::freestanding::forward<InEp>(in_ep),
				::fast_io::containers::get<seg0.in_idx>(tup),
				::fast_io::details::segmented_io::forward_tuple_elem<plan.out_ep_idx>(tup),
				::fast_io::containers::get<seg0.out_idx>(tup),
				static_cast<::std::size_t>(::fast_io::containers::get<seg0.cnt_idx>(tup)));
		}
	}
	else
	{
		decltype(auto) ri{unwrap_async_operand(::fast_io::freestanding::forward<InEp>(in_ep))};
		using tail_caps_t = ::fast_io::containers::tuple<
			decltype(make_capture(unwrap_async_operand(::std::declval<Tail>())))...>;
		return task_materialize_access::call<task<::fast_io::transmit_result>>([&]() FAST_IO_ASYNC_THROWS {
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wmissing-braces"
#endif
			tail_caps_t tcaps{make_capture(unwrap_async_operand(::fast_io::freestanding::forward<Tail>(tail)))...};
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
			return drive_async_io_transmit_coro<DefaultMode, InM, OutM, has_async_intent<InEp>, plan>(
				make_capture(static_cast<decltype(ri)>(ri)), ::fast_io::freestanding::move(tcaps), true);
		});
	}
}

} // namespace async::details

namespace operations
{

template <::fast_io::async::details::async_only_pos_byte_out Dev, ::fast_io::positioned_coordinate Pos>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
pfill(Dev &&dev, Pos pos, ::std::size_t byte_count,
	  ::std::byte value = ::std::byte{}) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<Dev>(dev))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::fast_io::intfpos_t>>([&]() FAST_IO_ASYNC_THROWS {
		auto const pair{::fast_io::details::pin_positioned_device_pair<true>(raw, pos)};
		return ::fast_io::async::details::drive_async_fill_chunks<false>(
			::fast_io::async::details::make_capture(static_cast<decltype(raw)>(raw)),
			pair.off, byte_count, value, pair.sdir);
	});
}

template <::fast_io::async::details::async_only_pos_byte_out Dev, typename BadPos, typename... Rest>
	requires(!::fast_io::positioned_coordinate<BadPos>)
inline void pfill(Dev &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::pfill requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <::fast_io::async::details::async_pos_byte_in_participant InDev,
		  ::fast_io::positioned_coordinate InPos,
		  ::fast_io::async::details::async_pos_byte_out_participant OutDev,
		  ::fast_io::positioned_coordinate OutPos,
		  typename Engine>
	requires(::fast_io::async::details::async_only_intent<InDev, OutDev> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Engine>>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::positioned_transcode_result>
ptranscode(InDev &&in, InPos in_pos, ::std::size_t in_bytes,
		   OutDev &&out, OutPos out_pos, Engine &&engine) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) raw_in{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<InDev>(in))};
	decltype(auto) raw_out{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<OutDev>(out))};
	return ::fast_io::async::details::task_materialize_access::call<
		::fast_io::async::task<::fast_io::positioned_transcode_result>>([&]() FAST_IO_ASYNC_THROWS {
		auto const in_pair{::fast_io::details::pin_positioned_device_pair<false>(raw_in, in_pos)};
		auto const out_pair{::fast_io::details::pin_positioned_device_pair<true>(raw_out, out_pos)};
		return ::fast_io::async::details::drive_async_chunked_transcode<
			false, ::fast_io::async::details::has_async_intent<InDev>, ::fast_io::async::details::has_async_intent<OutDev>>(
			::fast_io::async::details::make_capture(static_cast<decltype(raw_in)>(raw_in)), in_pair.off, in_bytes,
			::fast_io::async::details::make_capture(static_cast<decltype(raw_out)>(raw_out)), out_pair.off,
			::std::remove_cvref_t<Engine>{::fast_io::freestanding::forward<Engine>(engine)},
			in_pair.sdir, out_pair.sdir);
	});
}

template <::fast_io::async::details::async_pos_byte_in_participant InDev, typename A0, typename A1,
		  typename A2, typename A3, typename... Rest>
	requires(::fast_io::async::details::async_only_intent<InDev, A0, A1, A2, A3, Rest...> &&
			 !(sizeof...(Rest) == 1u &&
			   ::fast_io::positioned_coordinate<A0> &&
			   ::fast_io::details::ops_tx_count_arg<A1> &&
			   ::fast_io::async::details::async_pos_byte_out_participant<A2> &&
			   ::fast_io::positioned_coordinate<A3> &&
			   (::fast_io::bounded_transcoder<::std::remove_cvref_t<Rest>> && ...)))
inline void ptranscode(InDev &&, A0 &&, A1 &&, A2 &&, A3 &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::ptranscode requires mandatory single-argument positioned_coordinate anchors for both endpoints: operations::ptranscode(in, in_pos, in_bytes, out, out_pos, engine); two-argument (off, sdir) and bare integers are forbidden.");

// =========================================================================
// Quadrant (1, 0): Async Bounded Region Operations (`R`)
// Rigid single-argument `region_coordinate` — zero 2-arg `(off, sdir)` forms
// =========================================================================

#define FAST_IO_ASYNC_REG_PRIM_OPS(IS_WRITE, BYTE_REG, TYPED_REG, OP_PREFIX, PTR_QUAL, VOID_PTR)                                                                                                                                                                \
	template <::fast_io::async::details::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_some_bytes(                                                                                                                                                                                                           \
		Reg &&reg, Pos pos, ::std::byte PTR_QUAL *first, ::std::byte PTR_QUAL *last) noexcept                                                                                                                                                                   \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_elem<IS_WRITE, false, true, ::std::byte>(                                                                                                                                                          \
			::fast_io::freestanding::forward<Reg>(reg), pos, first, static_cast<::std::size_t>(last - first));                                                                                                                                                  \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_some_bytes(                                                                                                                                                                                                           \
		Reg &&reg, Pos pos, VOID_PTR buf, ::std::size_t bytes) noexcept                                                                                                                                                                                         \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(                                                                                                                                                                                          \
			::fast_io::freestanding::forward<Reg>(reg),                                                                                                                                                                                                         \
			[pos, buf, bytes](auto &raw) noexcept {                                                                                                                                                                                                             \
				return ::fast_io::async::details::make_async_region_byte_count_some_op<IS_WRITE>(raw, pos, buf, bytes);                                                                                                                                         \
			});                                                                                                                                                                                                                                                 \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::BYTE_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                                       \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_some_bytes(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                           \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_some_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden."); \
	template <::fast_io::async::details::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_all_bytes(                                                                                                                                                                                                            \
		Reg &&reg, Pos pos, ::std::byte PTR_QUAL *first, ::std::byte PTR_QUAL *last) noexcept                                                                                                                                                                   \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_elem<IS_WRITE, true, true, ::std::byte>(                                                                                                                                                           \
			::fast_io::freestanding::forward<Reg>(reg), pos, first, static_cast<::std::size_t>(last - first));                                                                                                                                                  \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_all_bytes(                                                                                                                                                                                                            \
		Reg &&reg, Pos pos, VOID_PTR buf, ::std::size_t bytes) noexcept                                                                                                                                                                                         \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_elem<IS_WRITE, true, false, ::std::byte>(                                                                                                                                                          \
			::fast_io::freestanding::forward<Reg>(reg), pos, static_cast<::std::byte PTR_QUAL *>(buf), bytes);                                                                                                                                                  \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::BYTE_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                                       \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_all_bytes(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                            \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_all_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");  \
	template <::fast_io::async::details::TYPED_REG Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>                                                                                                                                                 \
	[[nodiscard]] inline auto OP_PREFIX##_some(                                                                                                                                                                                                                 \
		Reg &&reg, Pos pos, Elem PTR_QUAL *first, Elem PTR_QUAL *last) noexcept                                                                                                                                                                                 \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_elem<IS_WRITE, false, true, Elem>(                                                                                                                                                                 \
			::fast_io::freestanding::forward<Reg>(reg), pos, first, static_cast<::std::size_t>(last - first));                                                                                                                                                  \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::TYPED_REG Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>                                                                                                                                                 \
	[[nodiscard]] inline auto OP_PREFIX##_some(                                                                                                                                                                                                                 \
		Reg &&reg, Pos pos, Elem PTR_QUAL *buf, ::std::size_t count) noexcept                                                                                                                                                                                   \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_elem<IS_WRITE, false, false, Elem>(                                                                                                                                                                \
			::fast_io::freestanding::forward<Reg>(reg), pos, buf, count);                                                                                                                                                                                       \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_some(                                                                                                                                                                                                                 \
		Reg &&reg, Pos pos, VOID_PTR buf, ::std::size_t bytes) noexcept                                                                                                                                                                                         \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::operations::OP_PREFIX##_some_bytes(                                                                                                                                                                                                   \
			::fast_io::freestanding::forward<Reg>(reg), pos, buf, bytes);                                                                                                                                                                                       \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::TYPED_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                                      \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_some(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                                 \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_some requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");       \
	template <::fast_io::async::details::TYPED_REG Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>                                                                                                                                                 \
	[[nodiscard]] inline auto OP_PREFIX##_all(                                                                                                                                                                                                                  \
		Reg &&reg, Pos pos, Elem PTR_QUAL *first, Elem PTR_QUAL *last) noexcept                                                                                                                                                                                 \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_elem<IS_WRITE, true, true, Elem>(                                                                                                                                                                  \
			::fast_io::freestanding::forward<Reg>(reg), pos, first, static_cast<::std::size_t>(last - first));                                                                                                                                                  \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::TYPED_REG Reg, ::fast_io::region_coordinate Pos, ::std::integral Elem>                                                                                                                                                 \
	[[nodiscard]] inline auto OP_PREFIX##_all(                                                                                                                                                                                                                  \
		Reg &&reg, Pos pos, Elem PTR_QUAL *buf, ::std::size_t count) noexcept                                                                                                                                                                                   \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_elem<IS_WRITE, true, false, Elem>(                                                                                                                                                                 \
			::fast_io::freestanding::forward<Reg>(reg), pos, buf, count);                                                                                                                                                                                       \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto OP_PREFIX##_all(                                                                                                                                                                                                                  \
		Reg &&reg, Pos pos, VOID_PTR buf, ::std::size_t bytes) noexcept                                                                                                                                                                                         \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::operations::OP_PREFIX##_all_bytes(                                                                                                                                                                                                    \
			::fast_io::freestanding::forward<Reg>(reg), pos, buf, bytes);                                                                                                                                                                                       \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::TYPED_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                                      \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void OP_PREFIX##_all(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::operations::" #OP_PREFIX "_all requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");        \
	template <::fast_io::async::details::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto scatter_##OP_PREFIX##_some_bytes(                                                                                                                                                                                                 \
		Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                               \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_scatter<IS_WRITE, false>(                                                                                                                                                                          \
			::fast_io::freestanding::forward<Reg>(reg), pos, scatters, n);                                                                                                                                                                                      \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::BYTE_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                                       \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void scatter_##OP_PREFIX##_some_bytes(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                 \
		FAST_IO_DELETED_REASON("fast_io::operations::scatter_" #OP_PREFIX "_some_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos).");                                                                                 \
	template <::fast_io::async::details::BYTE_REG Reg, ::fast_io::region_coordinate Pos>                                                                                                                                                                        \
	[[nodiscard]] inline auto scatter_##OP_PREFIX##_all_bytes(                                                                                                                                                                                                  \
		Reg &&reg, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                               \
	{                                                                                                                                                                                                                                                           \
		return ::fast_io::async::details::dispatch_async_reg_scatter<IS_WRITE, true>(                                                                                                                                                                           \
			::fast_io::freestanding::forward<Reg>(reg), pos, scatters, n);                                                                                                                                                                                      \
	}                                                                                                                                                                                                                                                           \
	template <::fast_io::async::details::BYTE_REG Reg, typename BadPos, typename... Rest>                                                                                                                                                                       \
		requires(!::fast_io::region_coordinate<BadPos>)                                                                                                                                                                                                         \
	inline void scatter_##OP_PREFIX##_all_bytes(Reg &&, BadPos &&, Rest &&...)                                                                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::operations::scatter_" #OP_PREFIX "_all_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos).")

FAST_IO_ASYNC_REG_PRIM_OPS(false, async_only_reg_in, async_only_reg_in, rread, , void *);
FAST_IO_ASYNC_REG_PRIM_OPS(true, async_only_reg_out, async_only_reg_out, rwrite, const, void const *);

#undef FAST_IO_ASYNC_REG_PRIM_OPS

template <::fast_io::async::details::async_only_reg_out Reg, ::fast_io::region_coordinate Pos>
[[nodiscard]] inline auto
rfill(Reg &&reg, Pos pos, ::std::size_t byte_count,
	  ::std::byte value = ::std::byte{}) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (::fast_io::contiguous_output_region<::fast_io::async::details::unwrapped_async_t<Reg>>)
	{
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<Reg>(reg),
			[pos, byte_count, value](auto &raw) noexcept {
				auto fn = [raw_p = __builtin_addressof(raw), pos, byte_count, value]() FAST_IO_ASYNC_THROWS {
					return ::fast_io::operations::rfill(*raw_p, pos, byte_count, value);
				};
				return ::fast_io::async::details::immediate_positioned_region_awaiter<decltype(fn)>{fn};
			});
	}
	else
	{
		decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<Reg>(reg))};
		return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<::std::size_t>>([&]() FAST_IO_ASYNC_THROWS {
			::std::size_t const offset{::fast_io::details::resolve_region_offset(region_size_define(raw), pos)};
			return ::fast_io::async::details::drive_async_fill_chunks<true>(
				::fast_io::async::details::make_capture(static_cast<decltype(raw)>(raw)), offset, byte_count, value);
		});
	}
}

template <::fast_io::async::details::async_only_reg_out Reg, typename BadPos, typename... Rest>
	requires(!::fast_io::region_coordinate<BadPos>)
inline void rfill(Reg &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rfill requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <::fast_io::async::details::async_reg_byte_in_participant InReg,
		  ::fast_io::region_coordinate InPos,
		  ::fast_io::async::details::async_reg_byte_out_participant OutReg,
		  ::fast_io::region_coordinate OutPos,
		  typename Engine>
	requires(::fast_io::async::details::async_only_intent<InReg, OutReg> &&
			 ::fast_io::bounded_transcoder<::std::remove_cvref_t<Engine>>)
[[nodiscard]] inline auto
rtranscode(InReg &&in_reg, InPos in_pos, ::std::size_t in_bytes,
		   OutReg &&out_reg, OutPos out_pos, Engine &&engine) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) raw_in{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<InReg>(in_reg))};
	decltype(auto) raw_out{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<OutReg>(out_reg))};
	if constexpr (::fast_io::contiguous_input_region<::std::remove_cvref_t<decltype(raw_in)>> &&
				  ::fast_io::contiguous_output_region<::std::remove_cvref_t<decltype(raw_out)>>)
	{
		auto fn = [in_c = ::fast_io::async::details::make_capture(static_cast<decltype(raw_in)>(raw_in)),
				   out_c = ::fast_io::async::details::make_capture(static_cast<decltype(raw_out)>(raw_out)),
				   in_pos, in_bytes, out_pos,
				   eng = ::std::remove_cvref_t<Engine>{::fast_io::freestanding::forward<Engine>(engine)}]() mutable FAST_IO_ASYNC_THROWS {
			return ::fast_io::operations::rtranscode(
				in_c.get(), in_pos, in_bytes, out_c.get(), out_pos, ::fast_io::freestanding::move(eng));
		};
		return ::fast_io::async::details::immediate_positioned_region_awaiter<decltype(fn)>{::fast_io::freestanding::move(fn)};
	}
	else
	{
		return ::fast_io::async::details::task_materialize_access::call<
			::fast_io::async::task<::fast_io::region_transcode_result>>([&]() FAST_IO_ASYNC_THROWS {
			::std::size_t const in_off{::fast_io::details::resolve_region_offset(region_size_define(raw_in), in_pos)};
			::std::size_t const out_off{::fast_io::details::resolve_region_offset(region_size_define(raw_out), out_pos)};
			return ::fast_io::async::details::drive_async_chunked_transcode<
				true, ::fast_io::async::details::has_async_intent<InReg>, ::fast_io::async::details::has_async_intent<OutReg>>(
				::fast_io::async::details::make_capture(static_cast<decltype(raw_in)>(raw_in)), in_off, in_bytes,
				::fast_io::async::details::make_capture(static_cast<decltype(raw_out)>(raw_out)), out_off,
				::std::remove_cvref_t<Engine>{::fast_io::freestanding::forward<Engine>(engine)});
		});
	}
}

template <::fast_io::async::details::async_reg_byte_in_participant InReg, typename A0, typename A1,
		  typename A2, typename A3, typename... Rest>
	requires(::fast_io::async::details::async_only_intent<InReg, A0, A1, A2, A3, Rest...> &&
			 !(sizeof...(Rest) == 1u &&
			   ::fast_io::region_coordinate<A0> &&
			   ::fast_io::details::ops_tx_count_arg<A1> &&
			   ::fast_io::async::details::async_reg_byte_out_participant<A2> &&
			   ::fast_io::region_coordinate<A3> &&
			   (::fast_io::bounded_transcoder<::std::remove_cvref_t<Rest>> && ...)))
inline void rtranscode(InReg &&, A0 &&, A1 &&, A2 &&, A3 &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::rtranscode requires mandatory single-argument region_coordinate anchors for both endpoints: operations::rtranscode(in_reg, in_pos, in_bytes, out_reg, out_pos, engine); two-argument (off, sdir) and bare integers are forbidden.");

// ---- Rigid Single-Segment `operations::*transmit*` Primitives Quadrant (1, 0) ----

#define FAST_IO_ASYNC_OPS_TRANSMIT_1POS(NAME, IN_CON, OUT_CON, IN_MOD, OUT_MOD, POS_CON, IS_OUT_POS)                                                          \
	template <::fast_io::async::details::IN_CON InEp,                                                                                                         \
			  ::fast_io::async::details::OUT_CON OutEp, ::fast_io::POS_CON Pos>                                                                               \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp> && (IS_OUT_POS))                                                                   \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME(InEp &&in_ep, OutEp &&out_ep, Pos pos) FAST_IO_HERBCEPTIONS_THROWS                                                                                   \
	{                                                                                                                                                         \
		return ::fast_io::async::details::launch_async_transmit<                                                                                              \
			::fast_io::details::transmit_completion_mode::until_eof,                                                                                          \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::fast_io::freestanding::forward<InEp>(in_ep), 0u,                                                                                                \
			::fast_io::freestanding::forward<OutEp>(out_ep), pos, 0u);                                                                                        \
	}                                                                                                                                                         \
	template <::fast_io::async::details::IN_CON InEp,                                                                                                         \
			  ::fast_io::async::details::OUT_CON OutEp, typename... Bad>                                                                                      \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp, Bad...> && (IS_OUT_POS) &&                                                         \
				 !(sizeof...(Bad) == 1u && (::fast_io::POS_CON<::std::remove_cvref_t<Bad>> && ...)))                                                          \
	inline void NAME(InEp &&, OutEp &&, Bad &&...)                                                                                                            \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME " requires a mandatory single-argument " #POS_CON " anchor for the destination.");               \
	template <::fast_io::async::details::IN_CON InEp,                                                                                                         \
			  ::fast_io::async::details::OUT_CON OutEp, ::fast_io::POS_CON Pos>                                                                               \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp> && (IS_OUT_POS))                                                                   \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME##_some(InEp &&in_ep, OutEp &&out_ep, Pos pos, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                               \
	{                                                                                                                                                         \
		return ::fast_io::async::details::launch_async_transmit<                                                                                              \
			::fast_io::details::transmit_completion_mode::some,                                                                                               \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::fast_io::freestanding::forward<InEp>(in_ep), 0u,                                                                                                \
			::fast_io::freestanding::forward<OutEp>(out_ep), pos, bytes);                                                                                     \
	}                                                                                                                                                         \
	template <::fast_io::async::details::IN_CON InEp,                                                                                                         \
			  ::fast_io::async::details::OUT_CON OutEp, typename BadPos, typename... Rest>                                                                    \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp, BadPos, Rest...> &&                                                                \
				 (IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                 \
	inline void NAME##_some(InEp &&, OutEp &&, BadPos &&, Rest &&...)                                                                                         \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_some requires a mandatory single-argument " #POS_CON " anchor before the byte count.");        \
	template <::fast_io::async::details::IN_CON InEp,                                                                                                         \
			  ::fast_io::async::details::OUT_CON OutEp, ::fast_io::POS_CON Pos>                                                                               \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp> && (IS_OUT_POS))                                                                   \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME##_all(InEp &&in_ep, OutEp &&out_ep, Pos pos, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                \
	{                                                                                                                                                         \
		return ::fast_io::async::details::launch_async_transmit<                                                                                              \
			::fast_io::details::transmit_completion_mode::all,                                                                                                \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::fast_io::freestanding::forward<InEp>(in_ep), 0u,                                                                                                \
			::fast_io::freestanding::forward<OutEp>(out_ep), pos, bytes);                                                                                     \
	}                                                                                                                                                         \
	template <::fast_io::async::details::IN_CON InEp,                                                                                                         \
			  ::fast_io::async::details::OUT_CON OutEp, typename BadPos, typename... Rest>                                                                    \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp, BadPos, Rest...> &&                                                                \
				 (IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                 \
	inline void NAME##_all(InEp &&, OutEp &&, BadPos &&, Rest &&...)                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_all requires a mandatory single-argument " #POS_CON " anchor before the byte count.");         \
	template <::fast_io::async::details::IN_CON InEp, ::fast_io::POS_CON Pos,                                                                                 \
			  ::fast_io::async::details::OUT_CON OutEp>                                                                                                       \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp> && !(IS_OUT_POS))                                                                  \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME(InEp &&in_ep, Pos pos, OutEp &&out_ep) FAST_IO_HERBCEPTIONS_THROWS                                                                                   \
	{                                                                                                                                                         \
		return ::fast_io::async::details::launch_async_transmit<                                                                                              \
			::fast_io::details::transmit_completion_mode::until_eof,                                                                                          \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::fast_io::freestanding::forward<InEp>(in_ep), pos,                                                                                               \
			::fast_io::freestanding::forward<OutEp>(out_ep), 0u, 0u);                                                                                         \
	}                                                                                                                                                         \
	template <::fast_io::async::details::IN_CON InEp, typename BadPos, typename... Rest>                                                                      \
		requires(::fast_io::async::details::async_only_intent<InEp, BadPos, Rest...> &&                                                                       \
				 !(IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                \
	inline void NAME(InEp &&, BadPos &&, Rest &&...)                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME " requires a mandatory single-argument " #POS_CON " anchor immediately after the source.");      \
	template <::fast_io::async::details::IN_CON InEp, ::fast_io::POS_CON Pos,                                                                                 \
			  ::fast_io::async::details::OUT_CON OutEp>                                                                                                       \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp> && !(IS_OUT_POS))                                                                  \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME##_some(InEp &&in_ep, Pos pos, OutEp &&out_ep, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                               \
	{                                                                                                                                                         \
		return ::fast_io::async::details::launch_async_transmit<                                                                                              \
			::fast_io::details::transmit_completion_mode::some,                                                                                               \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::fast_io::freestanding::forward<InEp>(in_ep), pos,                                                                                               \
			::fast_io::freestanding::forward<OutEp>(out_ep), 0u, bytes);                                                                                      \
	}                                                                                                                                                         \
	template <::fast_io::async::details::IN_CON InEp, typename BadPos, typename... Rest>                                                                      \
		requires(::fast_io::async::details::async_only_intent<InEp, BadPos, Rest...> &&                                                                       \
				 !(IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                \
	inline void NAME##_some(InEp &&, BadPos &&, Rest &&...)                                                                                                   \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_some requires a mandatory single-argument " #POS_CON " anchor immediately after the source."); \
	template <::fast_io::async::details::IN_CON InEp, ::fast_io::POS_CON Pos,                                                                                 \
			  ::fast_io::async::details::OUT_CON OutEp>                                                                                                       \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp> && !(IS_OUT_POS))                                                                  \
	[[nodiscard]] inline ::fast_io::async::task<::fast_io::transmit_result>                                                                                   \
	NAME##_all(InEp &&in_ep, Pos pos, OutEp &&out_ep, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                \
	{                                                                                                                                                         \
		return ::fast_io::async::details::launch_async_transmit<                                                                                              \
			::fast_io::details::transmit_completion_mode::all,                                                                                                \
			::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                              \
			::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                            \
			::fast_io::freestanding::forward<InEp>(in_ep), pos,                                                                                               \
			::fast_io::freestanding::forward<OutEp>(out_ep), 0u, bytes);                                                                                      \
	}                                                                                                                                                         \
	template <::fast_io::async::details::IN_CON InEp, typename BadPos, typename... Rest>                                                                      \
		requires(::fast_io::async::details::async_only_intent<InEp, BadPos, Rest...> &&                                                                       \
				 !(IS_OUT_POS) && !::fast_io::POS_CON<BadPos>)                                                                                                \
	inline void NAME##_all(InEp &&, BadPos &&, Rest &&...)                                                                                                    \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_all requires a mandatory single-argument " #POS_CON " anchor immediately after the source.")

FAST_IO_ASYNC_OPS_TRANSMIT_1POS(sptransmit, async_stream_in_participant, async_pos_byte_out_participant, stream, positioned, positioned_coordinate, true);
FAST_IO_ASYNC_OPS_TRANSMIT_1POS(srtransmit, async_stream_in_participant, async_reg_byte_out_participant, stream, region, region_coordinate, true);
FAST_IO_ASYNC_OPS_TRANSMIT_1POS(pstransmit, async_pos_byte_in_participant, async_stream_out_participant, positioned, stream, positioned_coordinate, false);
FAST_IO_ASYNC_OPS_TRANSMIT_1POS(rstransmit, async_reg_byte_in_participant, async_stream_out_participant, region, stream, region_coordinate, false);

#undef FAST_IO_ASYNC_OPS_TRANSMIT_1POS

#define FAST_IO_ASYNC_OPS_TRANSMIT_2POS(NAME, IN_CON, OUT_CON, IN_MOD, OUT_MOD, IN_POS_CON, OUT_POS_CON, IN_IS_REG, OUT_IS_REG, IS_RR)                                                                          \
	template <::fast_io::async::details::IN_CON InEp, ::fast_io::IN_POS_CON InPos,                                                                                                                              \
			  ::fast_io::async::details::OUT_CON OutEp, ::fast_io::OUT_POS_CON OutPos>                                                                                                                          \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp>)                                                                                                                                     \
	[[nodiscard]] inline auto NAME(                                                                                                                                                                             \
		InEp &&in_ep, InPos in_pos, OutEp &&out_ep, OutPos out_pos) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                 \
	{                                                                                                                                                                                                           \
		if constexpr (IS_RR)                                                                                                                                                                                    \
		{                                                                                                                                                                                                       \
			return ::fast_io::async::details::dispatch_async_rrtransmit<                                                                                                                                        \
				::fast_io::details::transmit_completion_mode::until_eof>(                                                                                                                                       \
				::fast_io::freestanding::forward<InEp>(in_ep), in_pos,                                                                                                                                          \
				::fast_io::freestanding::forward<OutEp>(out_ep), out_pos, 0u);                                                                                                                                  \
		}                                                                                                                                                                                                       \
		else                                                                                                                                                                                                    \
		{                                                                                                                                                                                                       \
			return ::fast_io::async::details::launch_async_transmit<                                                                                                                                            \
				::fast_io::details::transmit_completion_mode::until_eof,                                                                                                                                        \
				::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                                                                            \
				::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                                                                          \
				::fast_io::freestanding::forward<InEp>(in_ep), in_pos,                                                                                                                                          \
				::fast_io::freestanding::forward<OutEp>(out_ep), out_pos, 0u);                                                                                                                                  \
		}                                                                                                                                                                                                       \
	}                                                                                                                                                                                                           \
	template <::fast_io::async::details::IN_CON InEp, typename... Bad>                                                                                                                                          \
		requires(::fast_io::async::details::async_only_intent<InEp, Bad...> &&                                                                                                                                  \
				 !::fast_io::details::valid_ops_2pos_pack_v<                                                                                                                                                    \
					 IN_IS_REG, OUT_IS_REG, false, ::fast_io::async::details::unwrapped_async_t<Bad>...>)                                                                                                       \
	inline void NAME(InEp &&, Bad &&...)                                                                                                                                                                        \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME " requires mandatory single-argument anchors for both source and destination: operations::" #NAME "(in, in_pos, out, out_pos).");                  \
	template <::fast_io::async::details::IN_CON InEp, ::fast_io::IN_POS_CON InPos,                                                                                                                              \
			  ::fast_io::async::details::OUT_CON OutEp, ::fast_io::OUT_POS_CON OutPos>                                                                                                                          \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp>)                                                                                                                                     \
	[[nodiscard]] inline auto NAME##_some(                                                                                                                                                                      \
		InEp &&in_ep, InPos in_pos, OutEp &&out_ep, OutPos out_pos, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                    \
	{                                                                                                                                                                                                           \
		if constexpr (IS_RR)                                                                                                                                                                                    \
		{                                                                                                                                                                                                       \
			return ::fast_io::async::details::dispatch_async_rrtransmit<                                                                                                                                        \
				::fast_io::details::transmit_completion_mode::some>(                                                                                                                                            \
				::fast_io::freestanding::forward<InEp>(in_ep), in_pos,                                                                                                                                          \
				::fast_io::freestanding::forward<OutEp>(out_ep), out_pos, static_cast<::std::size_t>(bytes));                                                                                                   \
		}                                                                                                                                                                                                       \
		else                                                                                                                                                                                                    \
		{                                                                                                                                                                                                       \
			return ::fast_io::async::details::launch_async_transmit<                                                                                                                                            \
				::fast_io::details::transmit_completion_mode::some,                                                                                                                                             \
				::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                                                                            \
				::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                                                                          \
				::fast_io::freestanding::forward<InEp>(in_ep), in_pos,                                                                                                                                          \
				::fast_io::freestanding::forward<OutEp>(out_ep), out_pos, bytes);                                                                                                                               \
		}                                                                                                                                                                                                       \
	}                                                                                                                                                                                                           \
	template <::fast_io::async::details::IN_CON InEp, typename... Bad>                                                                                                                                          \
		requires(::fast_io::async::details::async_only_intent<InEp, Bad...> &&                                                                                                                                  \
				 !::fast_io::details::valid_ops_2pos_pack_v<                                                                                                                                                    \
					 IN_IS_REG, OUT_IS_REG, true, ::fast_io::async::details::unwrapped_async_t<Bad>...>)                                                                                                        \
	inline void NAME##_some(InEp &&, Bad &&...)                                                                                                                                                                 \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_some requires mandatory single-argument anchors for both source and destination: operations::" #NAME "_some(in, in_pos, out, out_pos, bytes)."); \
	template <::fast_io::async::details::IN_CON InEp, ::fast_io::IN_POS_CON InPos,                                                                                                                              \
			  ::fast_io::async::details::OUT_CON OutEp, ::fast_io::OUT_POS_CON OutPos>                                                                                                                          \
		requires(::fast_io::async::details::async_only_intent<InEp, OutEp>)                                                                                                                                     \
	[[nodiscard]] inline auto NAME##_all(                                                                                                                                                                       \
		InEp &&in_ep, InPos in_pos, OutEp &&out_ep, OutPos out_pos, ::std::uint_least64_t bytes) FAST_IO_HERBCEPTIONS_THROWS                                                                                    \
	{                                                                                                                                                                                                           \
		if constexpr (IS_RR)                                                                                                                                                                                    \
		{                                                                                                                                                                                                       \
			return ::fast_io::async::details::dispatch_async_rrtransmit<                                                                                                                                        \
				::fast_io::details::transmit_completion_mode::all>(                                                                                                                                             \
				::fast_io::freestanding::forward<InEp>(in_ep), in_pos,                                                                                                                                          \
				::fast_io::freestanding::forward<OutEp>(out_ep), out_pos, static_cast<::std::size_t>(bytes));                                                                                                   \
		}                                                                                                                                                                                                       \
		else                                                                                                                                                                                                    \
		{                                                                                                                                                                                                       \
			return ::fast_io::async::details::launch_async_transmit<                                                                                                                                            \
				::fast_io::details::transmit_completion_mode::all,                                                                                                                                              \
				::fast_io::details::transmit_endpoint_model::IN_MOD,                                                                                                                                            \
				::fast_io::details::transmit_endpoint_model::OUT_MOD>(                                                                                                                                          \
				::fast_io::freestanding::forward<InEp>(in_ep), in_pos,                                                                                                                                          \
				::fast_io::freestanding::forward<OutEp>(out_ep), out_pos, bytes);                                                                                                                               \
		}                                                                                                                                                                                                       \
	}                                                                                                                                                                                                           \
	template <::fast_io::async::details::IN_CON InEp, typename... Bad>                                                                                                                                          \
		requires(::fast_io::async::details::async_only_intent<InEp, Bad...> &&                                                                                                                                  \
				 !::fast_io::details::valid_ops_2pos_pack_v<                                                                                                                                                    \
					 IN_IS_REG, OUT_IS_REG, true, ::fast_io::async::details::unwrapped_async_t<Bad>...>)                                                                                                        \
	inline void NAME##_all(InEp &&, Bad &&...)                                                                                                                                                                  \
		FAST_IO_DELETED_REASON("fast_io::operations::" #NAME "_all requires mandatory single-argument anchors for both source and destination: operations::" #NAME "_all(in, in_pos, out, out_pos, bytes).")

FAST_IO_ASYNC_OPS_TRANSMIT_2POS(pptransmit, async_pos_byte_in_participant, async_pos_byte_out_participant, positioned, positioned, positioned_coordinate, positioned_coordinate, false, false, false);
FAST_IO_ASYNC_OPS_TRANSMIT_2POS(prtransmit, async_pos_byte_in_participant, async_reg_byte_out_participant, positioned, region, positioned_coordinate, region_coordinate, false, true, false);
FAST_IO_ASYNC_OPS_TRANSMIT_2POS(rptransmit, async_reg_byte_in_participant, async_pos_byte_out_participant, region, positioned, region_coordinate, positioned_coordinate, true, false, false);
FAST_IO_ASYNC_OPS_TRANSMIT_2POS(rrtransmit, async_reg_byte_in_participant, async_reg_byte_out_participant, region, region, region_coordinate, region_coordinate, true, true, true);

#undef FAST_IO_ASYNC_OPS_TRANSMIT_2POS

} // namespace operations

inline namespace io
{

// =========================================================================
// Quadrant (1, 0): Unified `mnp`-Driven Async `S`, `P`, `R` & `*transmit*`
// =========================================================================

// ---- 0. Segmented Async Stream (`S`) (`io::print`, `io::println`, `io::scan` with `io_coordinate`) ----

template <typename O, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 ::fast_io::async::details::has_annotation<O, Args...> &&
			 !::fast_io::details::has_parallel_intent<O, Args...> &&
			 ::fast_io::io::output_device<::fast_io::async::details::unwrapped_async_t<O>> &&
			 ::fast_io::async::details::segmented_async_stream_print_ok<false, O, Args...>())
[[nodiscard]] inline ::fast_io::async::task<void> print(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_o = ::fast_io::async::details::unwrapped_async_t<O>;
	using Char = typename ::fast_io::async::details::output_ref_type<raw_o>::output_char_type;
	constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Args...>};
	constexpr bool ep_marked{::fast_io::async::annotated_operand<O>};
	decltype(auto) clean_fwd{::fast_io::async::details::unwrap_async_operand(static_cast<O &&>(out))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		return ::fast_io::async::details::with_seg_captured_fields<Char>(
			[&](auto &&values) FAST_IO_ASYNC_THROWS {
				return ::fast_io::async::details::drive_segmented_async_stream_print<false, ep_marked, plan>(
					::fast_io::async::details::capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
					static_cast<decltype(values)>(values));
			},
			static_cast<Args &&>(args)...);
	});
}

template <typename O, typename... Args>
	requires(::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 ::fast_io::async::details::has_annotation<O, Args...> &&
			 !::fast_io::details::has_parallel_intent<O, Args...> &&
			 ::fast_io::io::output_device<::fast_io::async::details::unwrapped_async_t<O>>)
inline void print(O &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::print error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, or fpos).");

template <typename O, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 ::fast_io::async::details::has_annotation<O, Args...> &&
			 !::fast_io::details::has_parallel_intent<O, Args...> &&
			 ::fast_io::io::output_device<::fast_io::async::details::unwrapped_async_t<O>> &&
			 !::fast_io::details::transmit_mnp::is_seekable_out_stream<::fast_io::async::details::unwrapped_async_t<O>>())
inline void print(O &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::print error: position anchors on a stream (S) require a seekable output stream.");

template <typename O, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 ::fast_io::async::details::has_annotation<O, Args...> &&
			 !::fast_io::details::has_parallel_intent<O, Args...> &&
			 ::fast_io::io::output_device<::fast_io::async::details::unwrapped_async_t<O>> &&
			 ::fast_io::async::details::segmented_async_stream_print_ok<true, O, Args...>())
[[nodiscard]] inline ::fast_io::async::task<void> println(O &&out, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_o = ::fast_io::async::details::unwrapped_async_t<O>;
	using Char = typename ::fast_io::async::details::output_ref_type<raw_o>::output_char_type;
	constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Args...>};
	constexpr bool ep_marked{::fast_io::async::annotated_operand<O>};
	decltype(auto) clean_fwd{::fast_io::async::details::unwrap_async_operand(static_cast<O &&>(out))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		return ::fast_io::async::details::with_seg_captured_fields<Char>(
			[&](auto &&values) FAST_IO_ASYNC_THROWS {
				return ::fast_io::async::details::drive_segmented_async_stream_print<true, ep_marked, plan>(
					::fast_io::async::details::capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
					static_cast<decltype(values)>(values));
			},
			static_cast<Args &&>(args)...);
	});
}

template <typename O, typename... Args>
	requires(::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 ::fast_io::async::details::has_annotation<O, Args...> &&
			 !::fast_io::details::has_parallel_intent<O, Args...> &&
			 ::fast_io::io::output_device<::fast_io::async::details::unwrapped_async_t<O>>)
inline void println(O &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::println error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, or fpos).");

template <typename O, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<O, Args...> &&
			 ::fast_io::async::details::has_annotation<O, Args...> &&
			 !::fast_io::details::has_parallel_intent<O, Args...> &&
			 ::fast_io::io::output_device<::fast_io::async::details::unwrapped_async_t<O>> &&
			 !::fast_io::details::transmit_mnp::is_seekable_out_stream<::fast_io::async::details::unwrapped_async_t<O>>())
inline void println(O &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::println error: position anchors on a stream (S) require a seekable output stream.");

template <typename I, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<I, Args...> &&
			 ::fast_io::async::details::has_annotation<I, Args...> &&
			 !::fast_io::details::has_parallel_intent<I, Args...> &&
			 ::fast_io::io::input_device<::fast_io::async::details::unwrapped_async_t<I>> &&
			 ::fast_io::async::details::segmented_async_stream_scan_ok<I, Args...>())
[[nodiscard]] inline ::fast_io::async::task<void> scan(I &&in, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_i = ::fast_io::async::details::unwrapped_async_t<I>;
	using Char = typename ::fast_io::async::details::input_ref_type<raw_i>::input_char_type;
	constexpr auto plan{::fast_io::details::segmented_io::io_segment_plan_v<Args...>};
	decltype(auto) clean_fwd{::fast_io::async::details::unwrap_async_operand(static_cast<I &&>(in))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		return ::fast_io::async::details::with_seg_bound_scan_fields<Char>(
			[&](auto &&bindings) FAST_IO_ASYNC_THROWS {
				return ::fast_io::async::details::drive_segmented_async_stream_scan<plan>(
					::fast_io::async::details::capture<decltype(clean_fwd)>{static_cast<decltype(clean_fwd)>(clean_fwd)},
					static_cast<decltype(bindings)>(bindings));
			},
			static_cast<Args &&>(args)...);
	});
}

template <typename I, typename... Args>
	requires(::fast_io::details::pack_has_loose_seekdir_anchor_v<I, Args...> &&
			 ::fast_io::async::details::has_annotation<I, Args...> &&
			 !::fast_io::details::has_parallel_intent<I, Args...> &&
			 ::fast_io::io::input_device<::fast_io::async::details::unwrapped_async_t<I>>)
inline void scan(I &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::scan error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg, mnp::dev_cur, mnp::task_cur, mnp::end, or fpos).");

template <typename I, typename... Args>
	requires(::fast_io::details::pack_has_io_coordinate_v<Args...> &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<I, Args...> &&
			 ::fast_io::async::details::has_annotation<I, Args...> &&
			 !::fast_io::details::has_parallel_intent<I, Args...> &&
			 ::fast_io::io::input_device<::fast_io::async::details::unwrapped_async_t<I>> &&
			 !::fast_io::details::transmit_mnp::is_seekable_in_stream<::fast_io::async::details::unwrapped_async_t<I>>())
inline void scan(I &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::scan error: position anchors on a stream (S) require a seekable input stream.");

// ---- 1. Segmented Async Positioned (`P`) (`io::pprint`, `io::pprintln`, `io::pscan`) ----

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(::fast_io::async::details::async_only_intent<Dev, Args...> &&
			 ::fast_io::async::details::is_async_positioned_print_target<::fast_io::async::details::unwrapped_async_t<Dev>>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
pprint(Dev &&dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::async::details::issue_segmented_async_pr_print<false, false, DefaultChar>(
		::fast_io::freestanding::forward<Dev>(dev), ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(::fast_io::async::details::async_only_intent<Dev, Args...> &&
			 ::fast_io::async::details::is_async_positioned_print_target<::fast_io::async::details::unwrapped_async_t<Dev>>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)
inline void pprint(Dev &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pprint error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos) or omit it to default to mnp::dev_cur(0).");

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(::fast_io::async::details::async_only_intent<Dev, Args...> &&
			 ::fast_io::async::details::is_async_positioned_print_target<::fast_io::async::details::unwrapped_async_t<Dev>>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
pprintln(Dev &&dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::async::details::issue_segmented_async_pr_print<true, false, DefaultChar>(
		::fast_io::freestanding::forward<Dev>(dev), ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(::fast_io::async::details::async_only_intent<Dev, Args...> &&
			 ::fast_io::async::details::is_async_positioned_print_target<::fast_io::async::details::unwrapped_async_t<Dev>>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)
inline void pprintln(Dev &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pprintln error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos) or omit it to default to mnp::dev_cur(0).");

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(::fast_io::async::details::async_only_intent<Dev, Args...> &&
			 ::fast_io::async::details::is_async_positioned_scan_target<::fast_io::async::details::unwrapped_async_t<Dev>>() &&
			 !::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t>
pscan(Dev &&dev, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS
{
	return ::fast_io::async::details::issue_segmented_async_pr_scan<false, DefaultChar>(
		::fast_io::freestanding::forward<Dev>(dev), ::fast_io::freestanding::forward<Args>(args)...);
}

template <::std::integral DefaultChar = char, typename Dev, typename... Args>
	requires(::fast_io::async::details::async_only_intent<Dev, Args...> &&
			 ::fast_io::async::details::is_async_positioned_scan_target<::fast_io::async::details::unwrapped_async_t<Dev>>() &&
			 ::fast_io::details::pack_has_loose_seekdir_anchor_v<Dev, Args...>)
inline void pscan(Dev &&, Args &&...)
	FAST_IO_DELETED_REASON("fast_io::io::pscan error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor (mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos) or omit it to default to mnp::dev_cur(0).");

// ---- 2. Segmented Async Bounded Region (`R`) (`io::rprint`, `io::rprintln`, `io::rscan`) ----

#define FAST_IO_ASYNC_REGION_IO_FACADE(FN_NAME, EP_PRED, CALL_EXPR)                                                                                                                                                                                                       \
	template <::std::integral DefaultChar = char, typename Reg, typename... Args>                                                                                                                                                                                         \
		requires(::fast_io::async::details::async_only_intent<Reg, Args...> &&                                                                                                                                                                                            \
				 ::fast_io::async::details::EP_PRED<::fast_io::async::details::unwrapped_async_t<Reg>>() &&                                                                                                                                                               \
				 ::fast_io::async::details::classify_async_region_args<Args...>() == 0)                                                                                                                                                                                   \
	[[nodiscard]] inline ::fast_io::async::task<::std::size_t>                                                                                                                                                                                                            \
	FN_NAME(Reg &&reg, Args &&...args) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                        \
	{                                                                                                                                                                                                                                                                     \
		return CALL_EXPR(::fast_io::freestanding::forward<Reg>(reg), ::fast_io::freestanding::forward<Args>(args)...);                                                                                                                                                    \
	}                                                                                                                                                                                                                                                                     \
	template <::std::integral DefaultChar = char, typename Reg, typename... Args>                                                                                                                                                                                         \
		requires(::fast_io::async::details::async_only_intent<Reg, Args...> &&                                                                                                                                                                                            \
				 ::fast_io::async::details::EP_PRED<::fast_io::async::details::unwrapped_async_t<Reg>>() &&                                                                                                                                                               \
				 ::fast_io::async::details::classify_async_region_args<Args...>() == 1)                                                                                                                                                                                   \
	inline void FN_NAME(Reg &&, Args &&...)                                                                                                                                                                                                                               \
		FAST_IO_DELETED_REASON("fast_io::io::" #FN_NAME " error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::end(off), mnp::task_cur(off) (mid-call), or fpos(off, sdir).");         \
	template <::std::integral DefaultChar = char, typename Reg, typename... Args>                                                                                                                                                                                         \
		requires(::fast_io::async::details::async_only_intent<Reg, Args...> &&                                                                                                                                                                                            \
				 ::fast_io::async::details::EP_PRED<::fast_io::async::details::unwrapped_async_t<Reg>>() &&                                                                                                                                                               \
				 ::fast_io::async::details::classify_async_region_args<Args...>() == 2)                                                                                                                                                                                   \
	inline void FN_NAME(Reg &&, Args &&...)                                                                                                                                                                                                                               \
		FAST_IO_DELETED_REASON("fast_io::io::" #FN_NAME " error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) for mid-call task-relative offsets.");             \
	template <::std::integral DefaultChar = char, typename Reg, typename... Args>                                                                                                                                                                                         \
		requires(::fast_io::async::details::async_only_intent<Reg, Args...> &&                                                                                                                                                                                            \
				 ::fast_io::async::details::EP_PRED<::fast_io::async::details::unwrapped_async_t<Reg>>() &&                                                                                                                                                               \
				 ::fast_io::async::details::classify_async_region_args<Args...>() == 3)                                                                                                                                                                                   \
	inline void FN_NAME(Reg &&, Args &&...)                                                                                                                                                                                                                               \
		FAST_IO_DELETED_REASON("fast_io::io::" #FN_NAME " error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid mid-call after an initial position is established."); \
	template <::std::integral DefaultChar = char, typename Reg, typename... Args>                                                                                                                                                                                         \
		requires(::fast_io::async::details::async_only_intent<Reg, Args...> &&                                                                                                                                                                                            \
				 ::fast_io::async::details::EP_PRED<::fast_io::async::details::unwrapped_async_t<Reg>>() &&                                                                                                                                                               \
				 ::fast_io::async::details::classify_async_region_args<Args...>() == 4)                                                                                                                                                                                   \
	inline void FN_NAME(Reg &&, Args &&...)                                                                                                                                                                                                                               \
		FAST_IO_DELETED_REASON("fast_io::io::" #FN_NAME " error: bounded region I/O (R) requires a mandatory leading single-argument position anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)) before any payload.")

FAST_IO_ASYNC_REGION_IO_FACADE(rprint, is_async_region_print_target, (::fast_io::async::details::issue_segmented_async_pr_print<false, true, DefaultChar>));
FAST_IO_ASYNC_REGION_IO_FACADE(rprintln, is_async_region_print_target, (::fast_io::async::details::issue_segmented_async_pr_print<true, true, DefaultChar>));
FAST_IO_ASYNC_REGION_IO_FACADE(rscan, is_async_region_scan_target, (::fast_io::async::details::issue_segmented_async_pr_scan<true, DefaultChar>));

#undef FAST_IO_ASYNC_REGION_IO_FACADE

// ---- 3. Unified `mnp`-Driven 9-Way Async `io::*transmit*` (`S/P/R -> S/P/R`) ----

#define FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(FUNC_NAME, DEF_MODE, IN_CON, IN_MODEL, OUT_MODEL, EXCLUDE_2ARG_SS)                                                                                                                                                                                                                                          \
	template <::fast_io::async::details::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                                                 \
		requires(::fast_io::async::details::async_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                         \
				 !(EXCLUDE_2ARG_SS && sizeof...(Tail) == 1u &&                                                                                                                                                                                                                                                                                          \
				   (::fast_io::async::details::async_stream_out_participant<Tail> && ...)) &&                                                                                                                                                                                                                                                           \
				 ::fast_io::async::details::async_transmit_plan_v<                                                                                                                                                                                                                                                                                      \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 0)                                                                                                                                                                                                                                                                                                              \
	[[nodiscard]] inline auto FUNC_NAME(InEp &&in_ep, Tail &&...tail) FAST_IO_HERBCEPTIONS_THROWS                                                                                                                                                                                                                                                       \
	{                                                                                                                                                                                                                                                                                                                                                   \
		return ::fast_io::async::details::execute_async_io_transmit<                                                                                                                                                                                                                                                                                    \
			::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                                     \
			::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                                      \
			::fast_io::details::transmit_endpoint_model::OUT_MODEL>(                                                                                                                                                                                                                                                                                    \
			::fast_io::freestanding::forward<InEp>(in_ep), ::fast_io::freestanding::forward<Tail>(tail)...);                                                                                                                                                                                                                                            \
	}                                                                                                                                                                                                                                                                                                                                                   \
	template <::fast_io::async::details::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                                                 \
		requires(::fast_io::async::details::async_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                         \
				 ::fast_io::async::details::async_transmit_plan_v<                                                                                                                                                                                                                                                                                      \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 1)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: two-argument (offset, seekdir) positioning is removed to eliminate ambiguity; pass a single-argument anchor: mnp::beg(off), mnp::dev_cur(off), mnp::task_cur(off), mnp::end(off), or fpos(off, sdir).");                                                                             \
	template <::fast_io::async::details::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                                                 \
		requires(::fast_io::async::details::async_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                         \
				 ::fast_io::async::details::async_transmit_plan_v<                                                                                                                                                                                                                                                                                      \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 3)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: bounded region I/O (R) has no underlying device cursor and forbids mnp::dev_cur; use mnp::beg(off) or mnp::end(off) initially, and mnp::task_cur(off) from segment 2 onward.");                                                                                                      \
	template <::fast_io::async::details::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                                                 \
		requires(::fast_io::async::details::async_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                         \
				 ::fast_io::async::details::async_transmit_plan_v<                                                                                                                                                                                                                                                                                      \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 4)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: stateless bounded region I/O (R) requires mnp::beg(off), mnp::end(off), or fpos(off, sdir) as its initial anchor; mnp::task_cur(off) is only valid from segment 2 onward.");                                                                                                         \
	template <::fast_io::async::details::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                                                 \
		requires(::fast_io::async::details::async_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                         \
				 ::fast_io::async::details::async_transmit_plan_v<                                                                                                                                                                                                                                                                                      \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 5)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: bounded region I/O (R) endpoints require a mandatory single-argument region_coordinate anchor (mnp::beg(off), mnp::end(off), or fpos(off, sdir)).");                                                                                                                                 \
	template <::fast_io::async::details::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                                                 \
		requires(::fast_io::async::details::async_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                         \
				 ::fast_io::async::details::async_transmit_plan_v<                                                                                                                                                                                                                                                                                      \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 6)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: malformed transmit arguments (bare integer offsets are forbidden — wrap offsets in mnp::beg/dev_cur/task_cur/end/fpos; mid-call single anchors on 2-positioned pairs must use mnp::src_pos/mnp::dst_pos or paired (in_pos, out_pos); *_some/*_all segments require a byte count)."); \
	template <::fast_io::async::details::IN_CON InEp, typename... Tail>                                                                                                                                                                                                                                                                                 \
		requires(::fast_io::async::details::async_only_intent<InEp, Tail...> &&                                                                                                                                                                                                                                                                         \
				 ::fast_io::async::details::async_transmit_plan_v<                                                                                                                                                                                                                                                                                      \
					 ::fast_io::details::transmit_completion_mode::DEF_MODE,                                                                                                                                                                                                                                                                            \
					 ::fast_io::details::transmit_endpoint_model::IN_MODEL,                                                                                                                                                                                                                                                                             \
					 ::fast_io::details::transmit_endpoint_model::OUT_MODEL, InEp, Tail...>                                                                                                                                                                                                                                                             \
						 .error_code == 7)                                                                                                                                                                                                                                                                                                              \
	inline void FUNC_NAME(InEp &&, Tail &&...)                                                                                                                                                                                                                                                                                                          \
		FAST_IO_DELETED_REASON("fast_io::io::" #FUNC_NAME " error: position anchors on a stream (S) endpoint require a seekable stream.")

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(transmit, until_eof, async_stream_in_participant, stream, stream, true);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(transmit_some, some, async_stream_in_participant, stream, stream, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(transmit_all, all, async_stream_in_participant, stream, stream, false);

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(sptransmit, until_eof, async_stream_in_participant, stream, positioned, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(sptransmit_some, some, async_stream_in_participant, stream, positioned, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(sptransmit_all, all, async_stream_in_participant, stream, positioned, false);

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(srtransmit, until_eof, async_stream_in_participant, stream, region, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(srtransmit_some, some, async_stream_in_participant, stream, region, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(srtransmit_all, all, async_stream_in_participant, stream, region, false);

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(pstransmit, until_eof, async_pos_byte_in_participant, positioned, stream, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(pstransmit_some, some, async_pos_byte_in_participant, positioned, stream, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(pstransmit_all, all, async_pos_byte_in_participant, positioned, stream, false);

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(pptransmit, until_eof, async_pos_byte_in_participant, positioned, positioned, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(pptransmit_some, some, async_pos_byte_in_participant, positioned, positioned, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(pptransmit_all, all, async_pos_byte_in_participant, positioned, positioned, false);

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(prtransmit, until_eof, async_pos_byte_in_participant, positioned, region, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(prtransmit_some, some, async_pos_byte_in_participant, positioned, region, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(prtransmit_all, all, async_pos_byte_in_participant, positioned, region, false);

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rstransmit, until_eof, async_reg_byte_in_participant, region, stream, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rstransmit_some, some, async_reg_byte_in_participant, region, stream, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rstransmit_all, all, async_reg_byte_in_participant, region, stream, false);

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rptransmit, until_eof, async_reg_byte_in_participant, region, positioned, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rptransmit_some, some, async_reg_byte_in_participant, region, positioned, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rptransmit_all, all, async_reg_byte_in_participant, region, positioned, false);

FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rrtransmit, until_eof, async_reg_byte_in_participant, region, region, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rrtransmit_some, some, async_reg_byte_in_participant, region, region, false);
FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY(rrtransmit_all, all, async_reg_byte_in_participant, region, region, false);

#undef FAST_IO_ASYNC_IO_MNP_TRANSMIT_ENTRY

} // namespace io

// =========================================================================
// Asynchronous Transactional Storage Primitives (`fast_io::operations::tx`)
// =========================================================================

namespace async::details
{

template <typename Inner, typename RetOffset>
struct positioned_offset_return_awaiter
{
	Inner inner;
	RetOffset ret_val{};

	static constexpr bool is_batchable_positioned_region_awaiter{true};

	void prepare_batch_scheduler() const noexcept
	{
		inner.prepare_batch_scheduler();
	}

	bool start_in_batch() noexcept
	{
		return inner.start_in_batch();
	}

	constexpr bool await_ready() noexcept
	{
		return inner.await_ready();
	}

	template <typename Promise>
	bool await_suspend(::std::coroutine_handle<Promise> handle) noexcept
	{
		return inner.await_suspend(handle);
	}

	RetOffset await_resume() FAST_IO_ASYNC_THROWS
	{
		inner.await_resume();
		return ret_val;
	}

	RetOffset get() FAST_IO_ASYNC_THROWS
	{
		return join_positioned_region_awaiter(*this).get();
	}
};

template <typename Obs>
struct dynamic_pwrite_flags_observer
{
	Obs inner;
	unsigned flags{};
};

template <typename Obs>
	requires requires(Obs o, ::std::byte const *d, ::std::size_t sz, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir) {
		async_pwrite_flags_some_define(o, d, sz, off, sdir, 0u);
	}
inline constexpr auto async_pwrite_some_define(
	dynamic_pwrite_flags_observer<Obs> o, ::std::byte const *d, ::std::size_t sz, ::fast_io::intfpos_t off,
	::fast_io::seekdir sdir) noexcept
{
	return async_pwrite_flags_some_define(o.inner, d, sz, off, sdir, o.flags);
}

template <typename Obs>
inline ::std::byte const *pwrite_some_bytes_overflow_define(
	dynamic_pwrite_flags_observer<Obs> o, ::std::byte const *first, ::std::byte const *last, ::fast_io::intfpos_t off,
	::fast_io::seekdir sdir)
{
	return ::fast_io::details::p_write_some_bytes_norm(o.inner, first, last, off, sdir);
}

template <typename Obs>
concept has_native_posix_sync = requires(Obs o) {
	async_posix_sync_define(o, ::fast_io::tx::sync_op_kind::fsync, ::fast_io::intfpos_t{0}, ::std::size_t{0u});
};

template <typename Obs>
struct native_posix_sync_awaiter
{
	using inner_type = decltype(async_posix_sync_define(
		::std::declval<Obs &>(), ::fast_io::tx::sync_op_kind::fsync, ::fast_io::intfpos_t{0}, ::std::size_t{0u}));

	static constexpr bool is_batchable_positioned_region_awaiter{true};

	Obs obs;
	::fast_io::tx::sync_op_kind sync_kind{::fast_io::tx::sync_op_kind::none};
	async_region_error_kind pre_err{async_region_error_kind::none};
	inner_type inner;

	constexpr native_posix_sync_awaiter(Obs o, ::fast_io::tx::sync_op_kind kind, ::fast_io::intfpos_t off = 0,
										::std::size_t bytes = 0u,
										async_region_error_kind err = async_region_error_kind::none) noexcept
		: obs(o),
		  sync_kind(kind),
		  pre_err(err),
		  inner(async_posix_sync_define(
			  obs, (err == async_region_error_kind::none ? kind : ::fast_io::tx::sync_op_kind::none),
			  (off < 0 ? 0 : off), bytes))
	{
	}

	void prepare_batch_scheduler() const noexcept
	{
		if (pre_err == async_region_error_kind::none && sync_kind != ::fast_io::tx::sync_op_kind::none)
		{
			activate_scheduler<Obs>();
		}
	}

	bool start_in_batch() noexcept
	{
		if (await_ready())
		{
			return false;
		}
		return inner.await_suspend(::std::noop_coroutine());
	}

	constexpr bool await_ready() noexcept
	{
		return pre_err != async_region_error_kind::none || sync_kind == ::fast_io::tx::sync_op_kind::none || inner.await_ready();
	}

	template <typename Promise>
	bool await_suspend(::std::coroutine_handle<Promise> handle) noexcept
	{
		if (pre_err != async_region_error_kind::none || sync_kind == ::fast_io::tx::sync_op_kind::none)
		{
			return false;
		}
		activate_scheduler<Obs>();
		return inner.await_suspend(handle);
	}

	void await_resume() FAST_IO_ASYNC_THROWS
	{
		if (pre_err != async_region_error_kind::none) [[unlikely]]
		{
			raise_async_region_error(pre_err);
		}
		if (sync_kind == ::fast_io::tx::sync_op_kind::none)
		{
			return;
		}
		auto const done{inner.await_resume()};
		if (done.error.raise != nullptr) [[unlikely]]
		{
			done.error.raise(done.error.code);
		}
	}

	void get() FAST_IO_ASYNC_THROWS
	{
		join_positioned_region_awaiter(*this).get();
	}
};

template <typename CapDev>
inline task<void> async_blocking_sync_coro(CapDev dev_cap, ::fast_io::tx::durability_mode mode) FAST_IO_ASYNC_THROWS
{
	if (mode == ::fast_io::tx::durability_mode::none)
	{
		co_return;
	}
	if (mode == ::fast_io::tx::durability_mode::pmem_persist)
	{
		::fast_io::details::tx_isa::isa_memory_persist_fence();
		co_return;
	}
	co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
		::fast_io::operations::tx::sync(dev_cap.get(), mode);
	});
}

template <typename CapDev>
inline task<void> async_blocking_sync_range_coro(
	CapDev dev_cap, ::fast_io::intfpos_t offset, ::std::size_t bytes,
	::fast_io::tx::durability_mode mode) FAST_IO_ASYNC_THROWS
{
	if (offset < 0) [[unlikely]]
	{
		::fast_io::details::raise_region_invalid();
	}
	if (mode == ::fast_io::tx::durability_mode::none || bytes == 0u)
	{
		co_return;
	}
	co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
		::fast_io::operations::tx::sync_range(dev_cap.get(), ::fast_io::mnp::beg(offset), bytes, mode);
	});
}

template <typename Alloc, typename CapOutS>
inline task<::std::size_t> async_commit_batch_stream_coro(
	::fast_io::tx::basic_write_batch<Alloc> *batch_p, CapOutS out_cap,
	::fast_io::tx::durability_mode mode) FAST_IO_ASYNC_THROWS
{
	auto const *const p{batch_p->frame_bytes()};
	::std::size_t const n{batch_p->frame_size()};
	co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
		::fast_io::operations::write_all_bytes(out_cap.get(), p, p + n);
		if (mode != ::fast_io::tx::durability_mode::none)
		{
			::fast_io::operations::tx::sync(out_cap.get(), mode);
		}
	});
	co_return n;
}

template <typename CapOutP>
inline task<::fast_io::intfpos_t> async_pcommit_batch_blocking_coro(
	::std::byte const *p, ::std::size_t n, CapOutP out_cap, ::fast_io::intfpos_t offset,
	::fast_io::tx::durability_mode mode, bool require_torn_safe) FAST_IO_ASYNC_THROWS
{
	if (offset < 0) [[unlikely]]
	{
		::fast_io::details::raise_region_invalid();
	}
	::fast_io::intfpos_t const next_off{::fast_io::details::positioned_offset_add(offset, n)};
	co_await invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
		decltype(auto) obs{::fast_io::details::positioned_out_normalize(out_cap.get())};
		using obs_t = ::std::remove_cvref_t<decltype(obs)>;
		if (require_torn_safe)
		{
			if constexpr (::fast_io::tx::atomic_positioned_output_device<obs_t>)
			{
				atomic_pwrite_all_bytes_define(obs, p, p + n, offset, ::fast_io::seekdir::beg, mode);
				return;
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
				durable_pwrite_all_bytes_define(obs, p, p + n, offset, ::fast_io::seekdir::beg, mode);
				return;
			}
		}
		::fast_io::details::p_write_all_bytes_norm(obs, p, p + n, offset, ::fast_io::seekdir::beg);
		if (mode != ::fast_io::tx::durability_mode::none)
		{
			::fast_io::operations::tx::sync(obs, mode);
		}
	});
	co_return next_off;
}

} // namespace async::details

namespace operations::transactional
{

template <typename Reg, ::fast_io::region_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::tx::persistent_memory_region<::fast_io::async::details::unwrapped_async_t<Reg>>)
[[nodiscard]] inline auto persist_region(Reg &&reg, Pos pos, ::std::size_t bytes) noexcept
{
	return ::fast_io::async::details::wrap_async_endpoint_awaiter(
		::fast_io::freestanding::forward<Reg>(reg),
		[pos, bytes](auto &raw) noexcept {
			auto fn = [raw_p = __builtin_addressof(raw), pos, bytes]() FAST_IO_ASYNC_THROWS {
				::fast_io::operations::tx::persist_region(*raw_p, pos, bytes);
			};
			return ::fast_io::async::details::immediate_positioned_region_awaiter<decltype(fn)>{fn};
		});
}

template <typename Reg, typename BadPos, typename... Rest>
	requires(::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::tx::persistent_memory_region<::fast_io::async::details::unwrapped_async_t<Reg>> &&
			 !::fast_io::region_coordinate<BadPos>)
inline void persist_region(Reg &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::persist_region requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <typename Dev>
	requires(::fast_io::async::details::has_async_intent<Dev>)
[[nodiscard]] inline auto sync(Dev &&dev, ::fast_io::tx::durability_mode mode) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_t = ::fast_io::async::details::unwrapped_async_t<Dev>;
	if constexpr (requires(raw_t &r) { ::fast_io::details::positioned_out_normalize(r); } &&
				  ::fast_io::async::details::has_native_posix_sync<
					  ::std::remove_cvref_t<decltype(::fast_io::details::positioned_out_normalize(::std::declval<raw_t &>()))>>)
	{
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<Dev>(dev),
			[mode](auto &raw) noexcept {
				auto obs{::fast_io::details::positioned_out_normalize(raw)};
				using obs_t = ::std::remove_cvref_t<decltype(obs)>;
				if (mode == ::fast_io::tx::durability_mode::pmem_persist)
				{
					::fast_io::details::tx_isa::isa_memory_persist_fence();
					return ::fast_io::async::details::native_posix_sync_awaiter<obs_t>{
						obs, ::fast_io::tx::sync_op_kind::none};
				}
				return ::fast_io::async::details::native_posix_sync_awaiter<obs_t>{
					obs, ::fast_io::tx::durability_to_sync_op(mode, false)};
			});
	}
	else
	{
		decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<Dev>(dev))};
		return ::fast_io::async::details::async_blocking_sync_coro(
			::fast_io::async::details::capture<decltype(raw)>{static_cast<decltype(raw)>(raw)}, mode);
	}
}

template <typename Dev>
	requires(::fast_io::async::details::has_async_intent<Dev>)
[[nodiscard]] inline auto sync_data(Dev &&dev) FAST_IO_HERBCEPTIONS_THROWS
{
	return sync(::fast_io::freestanding::forward<Dev>(dev), ::fast_io::tx::durability_mode::data_only);
}

template <typename Dev>
	requires(::fast_io::async::details::has_async_intent<Dev>)
[[nodiscard]] inline auto sync_all(Dev &&dev) FAST_IO_HERBCEPTIONS_THROWS
{
	return sync(::fast_io::freestanding::forward<Dev>(dev), ::fast_io::tx::durability_mode::full_metadata);
}

template <typename Dev>
	requires(::fast_io::async::details::has_async_intent<Dev>)
[[nodiscard]] inline auto sync_physical(Dev &&dev) FAST_IO_HERBCEPTIONS_THROWS
{
	return sync(::fast_io::freestanding::forward<Dev>(dev), ::fast_io::tx::durability_mode::full_physical);
}

template <typename Dev, ::fast_io::positioned_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<Dev>)
[[nodiscard]] inline auto sync_range(
	Dev &&dev, Pos pos, ::std::size_t bytes,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::data_only) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_t = ::fast_io::async::details::unwrapped_async_t<Dev>;
	if constexpr (requires(raw_t &r) { ::fast_io::details::positioned_out_normalize(r); } &&
				  ::fast_io::async::details::has_native_posix_sync<
					  ::std::remove_cvref_t<decltype(::fast_io::details::positioned_out_normalize(::std::declval<raw_t &>()))>>)
	{
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<Dev>(dev),
			[pos, bytes, mode](auto &raw) noexcept {
				::fast_io::intfpos_t offset{};
				auto const pre_err{::fast_io::async::details::try_resolve_async_positioned_offset<true>(raw, pos, offset)};
				auto obs{::fast_io::details::positioned_out_normalize(raw)};
				using obs_t = ::std::remove_cvref_t<decltype(obs)>;
				auto const err{
					pre_err != ::fast_io::async::details::async_region_error_kind::none
						? pre_err
						: (offset < 0 ? ::fast_io::async::details::async_region_error_kind::invalid
									  : ::fast_io::async::details::async_region_error_kind::none)};
				auto const kind{bytes != 0u ? ::fast_io::tx::durability_to_sync_op(mode, true)
											: ::fast_io::tx::sync_op_kind::none};
				return ::fast_io::async::details::native_posix_sync_awaiter<obs_t>{obs, kind, offset, bytes, err};
			});
	}
	else
	{
		decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<Dev>(dev))};
		return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
			::fast_io::intfpos_t const offset{::fast_io::details::resolve_positioned_byte_offset<true>(raw, pos)};
			return ::fast_io::async::details::async_blocking_sync_range_coro(
				::fast_io::async::details::capture<decltype(raw)>{static_cast<decltype(raw)>(raw)}, offset, bytes, mode);
		});
	}
}

template <typename Dev, typename BadPos, typename... Rest>
	requires(::fast_io::async::details::has_async_intent<Dev> && !::fast_io::positioned_coordinate<BadPos>)
inline void sync_range(Dev &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::sync_range requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <typename Dev, ::fast_io::positioned_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<Dev>>)
[[nodiscard]] inline auto atomic_pwrite_all_bytes(
	Dev &&dev, Pos pos, ::std::byte const *first, ::std::byte const *last,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_t = ::fast_io::async::details::unwrapped_async_t<Dev>;
	if constexpr (requires(raw_t &r) {
					  async_pwrite_flags_some_define(
						  ::fast_io::details::positioned_out_normalize(r), first, ::std::size_t{}, ::fast_io::intfpos_t{}, ::fast_io::seekdir::beg, 0u);
				  })
	{
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<Dev>(dev),
			[pos, first, last, mode](auto &raw) noexcept {
				::fast_io::intfpos_t offset{};
				auto err{::fast_io::async::details::try_resolve_async_positioned_offset<true>(raw, pos, offset)};
				auto obs{::fast_io::details::positioned_out_normalize(raw)};
				using obs_t = ::std::remove_cvref_t<decltype(obs)>;
				::std::size_t const n{static_cast<::std::size_t>(last - first)};
				unsigned const rwf{::fast_io::tx::tx_to_rwf_flags(mode, true)};
				if (err == ::fast_io::async::details::async_region_error_kind::none && (offset < 0 || n == 0u))
				{
					err = ::fast_io::async::details::async_region_error_kind::invalid;
				}
				using dyn_obs_t = ::fast_io::async::details::dynamic_pwrite_flags_observer<obs_t>;
				return ::fast_io::async::details::native_positioned_io_awaiter<dyn_obs_t, true, true>{
					dyn_obs_t{obs, rwf}, first, n, offset, err, ::fast_io::seekdir::beg};
			});
	}
	else
	{
		decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<Dev>(dev))};
		return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
			::fast_io::intfpos_t const offset{::fast_io::details::resolve_positioned_byte_offset<true>(raw, pos)};
			return [cap = ::fast_io::async::details::capture<decltype(raw)>{static_cast<decltype(raw)>(raw)},
					offset, first, last, mode]() mutable FAST_IO_ASYNC_THROWS -> ::fast_io::async::task<void> {
				co_await ::fast_io::async::details::invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					::fast_io::operations::tx::atomic_pwrite_all_bytes(cap.get(), ::fast_io::mnp::beg(offset), first, last, mode);
				});
			}();
		});
	}
}

template <typename Dev, ::fast_io::positioned_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<Dev>>)
[[nodiscard]] inline auto atomic_pwrite_all_bytes(
	Dev &&dev, Pos pos, void const *src, ::std::size_t bytes,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *const p{static_cast<::std::byte const *>(src)};
	return ::fast_io::operations::tx::atomic_pwrite_all_bytes(
		::fast_io::freestanding::forward<Dev>(dev), pos, p, p + bytes, mode);
}

template <typename Dev, typename BadPos, typename... Rest>
	requires(::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<Dev>> &&
			 !::fast_io::positioned_coordinate<BadPos>)
inline void atomic_pwrite_all_bytes(Dev &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_pwrite_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <typename Dev, ::fast_io::positioned_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<Dev>>)
[[nodiscard]] inline ::fast_io::async::task<void> scatter_atomic_pwrite_all_bytes(
	Dev &&dev, Pos pos, ::fast_io::io_scatter_t const *scatters, ::std::size_t n,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<Dev>(dev))};
	return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
		::fast_io::intfpos_t const offset{::fast_io::details::resolve_positioned_byte_offset<true>(raw, pos)};
		return [cap = ::fast_io::async::details::capture<decltype(raw)>{static_cast<decltype(raw)>(raw)},
				offset, scatters, n, mode]() mutable FAST_IO_ASYNC_THROWS -> ::fast_io::async::task<void> {
			co_await ::fast_io::async::details::invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
				::fast_io::operations::tx::scatter_atomic_pwrite_all_bytes(cap.get(), ::fast_io::mnp::beg(offset), scatters, n, mode);
			});
		}();
	});
}

template <typename Dev, typename BadPos, typename... Rest>
	requires(::fast_io::async::details::has_async_intent<Dev> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<Dev>> &&
			 !::fast_io::positioned_coordinate<BadPos>)
inline void scatter_atomic_pwrite_all_bytes(Dev &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::scatter_atomic_pwrite_all_bytes requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <typename Reg, ::fast_io::region_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::region_byte_output_device<::fast_io::async::details::unwrapped_async_t<Reg>>)
[[nodiscard]] inline auto atomic_rwrite_all_bytes(
	Reg &&reg, Pos pos, ::std::byte const *first, ::std::byte const *last,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_t = ::fast_io::async::details::unwrapped_async_t<Reg>;
	if constexpr (::fast_io::contiguous_output_region<raw_t>)
	{
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<Reg>(reg),
			[pos, first, last, mode](auto &raw) noexcept {
				auto fn = [raw_p = __builtin_addressof(raw), pos, first, last, mode]() FAST_IO_ASYNC_THROWS {
					::fast_io::operations::tx::atomic_rwrite_all_bytes(*raw_p, pos, first, last, mode);
				};
				return ::fast_io::async::details::immediate_positioned_region_awaiter<decltype(fn)>{fn};
			});
	}
	else
	{
		decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<Reg>(reg))};
		return ::fast_io::async::details::task_materialize_access::call<::fast_io::async::task<void>>([&]() FAST_IO_ASYNC_THROWS {
			::std::size_t const offset{::fast_io::details::resolve_region_offset(region_size_define(raw), pos)};
			return [cap = ::fast_io::async::details::capture<decltype(raw)>{static_cast<decltype(raw)>(raw)},
					offset, first, last, mode]() mutable FAST_IO_ASYNC_THROWS -> ::fast_io::async::task<void> {
				co_await ::fast_io::async::details::invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					::fast_io::operations::tx::atomic_rwrite_all_bytes(cap.get(), ::fast_io::mnp::beg(offset), first, last, mode);
				});
			}();
		});
	}
}

template <typename Reg, ::fast_io::region_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::region_byte_output_device<::fast_io::async::details::unwrapped_async_t<Reg>>)
[[nodiscard]] inline auto atomic_rwrite_all_bytes(
	Reg &&reg, Pos pos, void const *src, ::std::size_t bytes,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *const p{static_cast<::std::byte const *>(src)};
	return ::fast_io::operations::tx::atomic_rwrite_all_bytes(
		::fast_io::freestanding::forward<Reg>(reg), pos, p, p + bytes, mode);
}

template <typename Reg, typename BadPos, typename... Rest>
	requires(::fast_io::async::details::has_async_intent<Reg> &&
			 ::fast_io::region_byte_output_device<::fast_io::async::details::unwrapped_async_t<Reg>> &&
			 !::fast_io::region_coordinate<BadPos>)
inline void atomic_rwrite_all_bytes(Reg &&, BadPos &&, Rest &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::atomic_rwrite_all_bytes requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <typename Alloc, typename OutS>
	requires(::fast_io::async::details::has_async_intent<OutS> &&
			 ::fast_io::stream_output_device<::fast_io::async::details::unwrapped_async_t<OutS>>)
[[nodiscard]] inline ::fast_io::async::task<::std::size_t> commit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &batch, OutS &&out_s,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<OutS>(out_s))};
	return ::fast_io::async::details::async_commit_batch_stream_coro(
		__builtin_addressof(batch),
		::fast_io::async::details::capture<decltype(raw)>{static_cast<decltype(raw)>(raw)},
		mode);
}

/** @brief Batchable `io_uring` `WriteBatch` WAL commit: seals CRC32C and submits 1 `IORING_OP_WRITE(RWF_DSYNC|RWF_ATOMIC)` SQE! */
template <typename Alloc, typename OutP, ::fast_io::positioned_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<OutP> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<OutP>>)
[[nodiscard]] inline auto pcommit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &batch, OutP &&out_p, Pos pos,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none,
	bool require_torn_safe = false) FAST_IO_HERBCEPTIONS_THROWS
{
	auto const *const p{batch.frame_bytes()};
	::std::size_t const n{batch.frame_size()};
	using raw_t = ::fast_io::async::details::unwrapped_async_t<OutP>;
	if constexpr (requires(raw_t &r) {
					  async_pwrite_flags_some_define(
						  ::fast_io::details::positioned_out_normalize(r), p, n, ::fast_io::intfpos_t{}, ::fast_io::seekdir::beg, 0u);
				  })
	{
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<OutP>(out_p),
			[p, n, pos, mode, require_torn_safe](auto &raw) noexcept {
				::fast_io::intfpos_t offset{};
				auto const pre_err{::fast_io::async::details::try_resolve_async_positioned_offset<true>(raw, pos, offset)};
				auto obs{::fast_io::details::positioned_out_normalize(raw)};
				using obs_t = ::std::remove_cvref_t<decltype(obs)>;
				unsigned const rwf{::fast_io::tx::tx_to_rwf_flags(mode, require_torn_safe)};
				constexpr ::std::uint_least64_t max_pos{
					static_cast<::std::uint_least64_t>((~::std::uint_least64_t{}) >> 1u)};
				bool const ok_off{pre_err == ::fast_io::async::details::async_region_error_kind::none &&
								  offset >= 0 && static_cast<::std::uint_least64_t>(offset) <= max_pos &&
								  n <= max_pos - static_cast<::std::uint_least64_t>(offset)};
				auto const err{
					pre_err != ::fast_io::async::details::async_region_error_kind::none
						? pre_err
						: (offset < 0 ? ::fast_io::async::details::async_region_error_kind::invalid
									  : (!ok_off ? ::fast_io::async::details::async_region_error_kind::overflow
												 : ::fast_io::async::details::async_region_error_kind::none))};
				::fast_io::intfpos_t const nxt{
					ok_off ? static_cast<::fast_io::intfpos_t>(static_cast<::std::uint_least64_t>(offset) + n) : 0};
				using dyn_obs_t = ::fast_io::async::details::dynamic_pwrite_flags_observer<obs_t>;
				using inner_awaiter_t = ::fast_io::async::details::native_positioned_io_awaiter<dyn_obs_t, true, true>;
				return ::fast_io::async::details::positioned_offset_return_awaiter<inner_awaiter_t, ::fast_io::intfpos_t>{
					inner_awaiter_t{dyn_obs_t{obs, rwf}, p, n, offset, err, ::fast_io::seekdir::beg}, nxt};
			});
	}
	else
	{
		decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<OutP>(out_p))};
		return ::fast_io::async::details::task_materialize_access::call<
			::fast_io::async::task<::fast_io::intfpos_t>>([&]() FAST_IO_ASYNC_THROWS {
			::fast_io::intfpos_t const offset{::fast_io::details::resolve_positioned_byte_offset<true>(raw, pos)};
			return ::fast_io::async::details::async_pcommit_batch_blocking_coro(
				p, n, ::fast_io::async::details::make_capture(static_cast<decltype(raw)>(raw)),
				offset, mode, require_torn_safe);
		});
	}
}

template <typename Alloc, typename OutP, typename... Bad>
	requires(::fast_io::async::details::has_async_intent<OutP> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<OutP>> &&
			 !(sizeof...(Bad) >= 1u &&
			   ::fast_io::positioned_coordinate<::std::tuple_element_t<0, ::std::tuple<Bad..., int>>>))
inline void pcommit_batch(::fast_io::tx::basic_write_batch<Alloc> &, OutP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::pcommit_batch requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <typename Alloc, typename OutR, ::fast_io::region_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<OutR> &&
			 ::fast_io::region_byte_output_device<::fast_io::async::details::unwrapped_async_t<OutR>>)
[[nodiscard]] inline auto rcommit_batch(
	::fast_io::tx::basic_write_batch<Alloc> &batch, OutR &&out_r, Pos pos,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::none,
	bool require_torn_safe = false) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_t = ::fast_io::async::details::unwrapped_async_t<OutR>;
	if constexpr (::fast_io::contiguous_output_region<raw_t>)
	{
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<OutR>(out_r),
			[b_p = __builtin_addressof(batch), pos, mode, require_torn_safe](auto &raw) noexcept {
				auto fn = [b_p, raw_p = __builtin_addressof(raw), pos, mode, require_torn_safe]() FAST_IO_ASYNC_THROWS {
					return ::fast_io::operations::tx::rcommit_batch(*b_p, *raw_p, pos, mode, require_torn_safe);
				};
				return ::fast_io::async::details::immediate_positioned_region_awaiter<decltype(fn)>{fn};
			});
	}
	else
	{
		auto const *const p{batch.frame_bytes()};
		::std::size_t const n{batch.frame_size()};
		decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<OutR>(out_r))};
		return ::fast_io::async::details::task_materialize_access::call<
			::fast_io::async::task<::std::size_t>>([&]() FAST_IO_ASYNC_THROWS {
			::std::size_t const offset{::fast_io::details::resolve_region_offset(region_size_define(raw), pos)};
			return [cap = ::fast_io::async::details::make_capture(static_cast<decltype(raw)>(raw)),
					p, n, offset, mode, require_torn_safe]() mutable FAST_IO_ASYNC_THROWS -> ::fast_io::async::task<::std::size_t> {
				auto &r{cap.get()};
				::std::size_t const rsize{region_size_define(r)};
				if (!::fast_io::details::region_range_valid(rsize, offset, n)) [[unlikely]]
				{
					::fast_io::details::raise_region_overflow();
				}
				co_await ::fast_io::async::details::invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					if (require_torn_safe)
					{
						::fast_io::operations::tx::atomic_rwrite_all_bytes(r, ::fast_io::mnp::beg(offset), p, p + n, mode);
					}
					else
					{
						::fast_io::operations::rwrite_all_bytes(r, ::fast_io::mnp::beg(offset), p, p + n);
						if (mode != ::fast_io::tx::durability_mode::none)
						{
							::fast_io::operations::tx::sync(r, mode);
						}
					}
				});
				co_return offset + n;
			}();
		});
	}
}

template <typename Alloc, typename OutR, typename... Bad>
	requires(::fast_io::async::details::has_async_intent<OutR> &&
			 ::fast_io::region_byte_output_device<::fast_io::async::details::unwrapped_async_t<OutR>> &&
			 !(sizeof...(Bad) >= 1u &&
			   ::fast_io::region_coordinate<::std::tuple_element_t<0, ::std::tuple<Bad..., int>>>))
inline void rcommit_batch(::fast_io::tx::basic_write_batch<Alloc> &, OutR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::rcommit_batch requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

namespace details
{
template <::std::contiguous_iterator BatchIter, typename OutCap>
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t> pcommit_batches_resolved(
	BatchIter first, BatchIter last, OutCap out_cap, ::fast_io::intfpos_t offset,
	::fast_io::tx::durability_mode mode, bool require_torn_safe) FAST_IO_ASYNC_THROWS
{
	if (offset < 0) [[unlikely]]
	{
		::fast_io::details::raise_region_invalid();
	}
	::std::size_t const count{static_cast<::std::size_t>(last - first)};
	if (count == 0u)
	{
		if (mode != ::fast_io::tx::durability_mode::none)
		{
			co_await ::fast_io::operations::tx::sync(::fast_io::manipulators::async(out_cap.get()), mode);
		}
		co_return offset;
	}
	::fast_io::operations::tx::details::write_batch_scatter_span<BatchIter, 64u> span{first, count};
	::fast_io::io_scatter_t *const iov{span.iov};
	::std::size_t const total_bytes{span.total_bytes};
	::fast_io::intfpos_t const next_off{::fast_io::details::positioned_offset_add(offset, total_bytes)};
	decltype(auto) obs{::fast_io::details::positioned_out_normalize(out_cap.get())};
	using obs_t = ::std::remove_cvref_t<decltype(obs)>;
	if constexpr (requires {
					  async_scatter_pwrite_flags_some_define(obs, iov, static_cast<unsigned>(count), offset, ::fast_io::seekdir::beg, 0u);
				  })
	{
		if (count <= 1024u) [[likely]]
		{
			unsigned const rwf{::fast_io::tx::tx_to_rwf_flags(mode, require_torn_safe)};
			::fast_io::async::details::activate_scheduler<obs_t>();
			auto req{async_scatter_pwrite_flags_some_define(obs, iov, static_cast<unsigned>(count), offset, ::fast_io::seekdir::beg, rwf)};
			auto const done{co_await req};
			if (done.error.raise != nullptr) [[unlikely]]
			{
				done.error.raise(done.error.code);
			}
			if (done.transferred == total_bytes) [[likely]]
			{
				co_return next_off;
			}
			::std::size_t skip{done.transferred};
			::fast_io::intfpos_t cur_off{offset + static_cast<::fast_io::intfpos_t>(skip)};
			for (::std::size_t i{}; i != count; ++i)
			{
				if (skip >= iov[i].len)
				{
					skip -= iov[i].len;
					continue;
				}
				auto const *f{static_cast<::std::byte const *>(iov[i].base) + skip};
				::std::size_t const rem{iov[i].len - skip};
				skip = 0u;
				co_await ::fast_io::operations::pwrite_all_bytes(
					::fast_io::manipulators::async(out_cap.get()), ::fast_io::mnp::beg(cur_off), f, f + rem);
				cur_off += static_cast<::fast_io::intfpos_t>(rem);
			}
			if (mode != ::fast_io::tx::durability_mode::none)
			{
				co_await ::fast_io::operations::tx::sync(::fast_io::manipulators::async(out_cap.get()), mode);
			}
			co_return next_off;
		}
	}
	co_await ::fast_io::async::details::invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
		(void)::fast_io::operations::tx::pcommit_batches(
			first, last, out_cap.get(), ::fast_io::mnp::beg(offset), mode, require_torn_safe);
	});
	co_return next_off;
}
} // namespace details

/** @brief Async Zero-Copy Vectored Group-Commit (`IORING_OP_WRITEV(RWF_DSYNC|RWF_ATOMIC)` in 1 single SQE + 1 NVMe flush!). */
template <::std::contiguous_iterator BatchIter, typename OutP, ::fast_io::positioned_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<OutP> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<OutP>>)
[[nodiscard]] inline ::fast_io::async::task<::fast_io::intfpos_t> pcommit_batches(
	BatchIter first, BatchIter last, OutP &&out_p, Pos pos,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::data_only,
	bool require_torn_safe = false) FAST_IO_HERBCEPTIONS_THROWS
{
	decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<OutP>(out_p))};
	return ::fast_io::async::details::task_materialize_access::call<
		::fast_io::async::task<::fast_io::intfpos_t>>([&]() FAST_IO_ASYNC_THROWS {
		::fast_io::intfpos_t const offset{::fast_io::details::resolve_positioned_byte_offset<true>(raw, pos)};
		return details::pcommit_batches_resolved(
			first, last, ::fast_io::async::details::make_capture(static_cast<decltype(raw)>(raw)),
			offset, mode, require_torn_safe);
	});
}

template <::std::contiguous_iterator BatchIter, typename OutP, typename... Bad>
	requires(::fast_io::async::details::has_async_intent<OutP> &&
			 ::fast_io::positioned_byte_output_device<::fast_io::async::details::unwrapped_async_t<OutP>> &&
			 !(sizeof...(Bad) >= 1u &&
			   ::fast_io::positioned_coordinate<::std::tuple_element_t<0, ::std::tuple<Bad..., int>>>))
inline void pcommit_batches(BatchIter, BatchIter, OutP &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::pcommit_batches requires a mandatory single-argument positioned_coordinate (mnp::beg, mnp::dev_cur, mnp::end, or fpos); bare integers, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

template <::std::contiguous_iterator BatchIter, typename OutR, ::fast_io::region_coordinate Pos>
	requires(::fast_io::async::details::has_async_intent<OutR> &&
			 ::fast_io::region_byte_output_device<::fast_io::async::details::unwrapped_async_t<OutR>>)
[[nodiscard]] inline auto rcommit_batches(
	BatchIter first, BatchIter last, OutR &&out_r, Pos pos,
	::fast_io::tx::durability_mode mode = ::fast_io::tx::durability_mode::data_only,
	bool require_torn_safe = false) FAST_IO_HERBCEPTIONS_THROWS
{
	using raw_t = ::fast_io::async::details::unwrapped_async_t<OutR>;
	if constexpr (::fast_io::contiguous_output_region<raw_t>)
	{
		return ::fast_io::async::details::wrap_async_endpoint_awaiter(
			::fast_io::freestanding::forward<OutR>(out_r),
			[first, last, pos, mode, require_torn_safe](auto &raw) noexcept {
				auto fn = [first, last, raw_p = __builtin_addressof(raw), pos, mode, require_torn_safe]() FAST_IO_ASYNC_THROWS {
					return ::fast_io::operations::tx::rcommit_batches(first, last, *raw_p, pos, mode, require_torn_safe);
				};
				return ::fast_io::async::details::immediate_positioned_region_awaiter<decltype(fn)>{fn};
			});
	}
	else
	{
		decltype(auto) raw{::fast_io::async::details::unwrap_async_operand(::fast_io::freestanding::forward<OutR>(out_r))};
		return ::fast_io::async::details::task_materialize_access::call<
			::fast_io::async::task<::std::size_t>>([&]() FAST_IO_ASYNC_THROWS {
			::std::size_t const offset{::fast_io::details::resolve_region_offset(region_size_define(raw), pos)};
			return [cap = ::fast_io::async::details::make_capture(static_cast<decltype(raw)>(raw)),
					first, last, offset, mode, require_torn_safe]() mutable FAST_IO_ASYNC_THROWS -> ::fast_io::async::task<::std::size_t> {
				::std::size_t next_off{};
				co_await ::fast_io::async::details::invoke_blocking([&]() FAST_IO_ASYNC_THROWS {
					next_off = ::fast_io::operations::tx::rcommit_batches(
						first, last, cap.get(), ::fast_io::mnp::beg(offset), mode, require_torn_safe);
				});
				co_return next_off;
			}();
		});
	}
}

template <::std::contiguous_iterator BatchIter, typename OutR, typename... Bad>
	requires(::fast_io::async::details::has_async_intent<OutR> &&
			 ::fast_io::region_byte_output_device<::fast_io::async::details::unwrapped_async_t<OutR>> &&
			 !(sizeof...(Bad) >= 1u &&
			   ::fast_io::region_coordinate<::std::tuple_element_t<0, ::std::tuple<Bad..., int>>>))
inline void rcommit_batches(BatchIter, BatchIter, OutR &&, Bad &&...)
	FAST_IO_DELETED_REASON("fast_io::operations::tx::rcommit_batches requires a mandatory single-argument region_coordinate (mnp::beg, mnp::end, or fpos); bare integers, mnp::dev_cur, mnp::task_cur, and two-argument (off, sdir) are forbidden.");

} // namespace operations::transactional

} // namespace fast_io
