#pragma once

/**
 * @file operations/transmitimpl/models.h
 * @brief Unified 9-way `transmit` engine covering all Stream (S), Positioned (P),
 *        and bounded Region (R) endpoint combinations (`S/P/R -> S/P/R`),
 *        completion contracts (`until_eof`, `some`, `all`), non-truncation probes,
 *        and memory/file overlap safety.
 *
 * Parameter convention (Input first, Output second):
 *   - `transmit` / `transmit_some` / `transmit_all`       (S -> S)
 *   - `sptransmit*` (S -> P),   `srtransmit*` (S -> R)
 *   - `pstransmit*` (P -> S),   `pptransmit*` (P -> P),   `prtransmit*` (P -> R)
 *   - `rstransmit*` (R -> S),   `rptransmit*` (R -> P),   `rrtransmit*` (R -> R)
 */

namespace fast_io
{

namespace details
{

enum class transmit_endpoint_model : unsigned char
{
	stream = 0,
	positioned = 1,
	region = 2
};

struct kernel_file_transmit_slot
{
	int fd{-1};
	bool explicit_off{};
	::std::int_least64_t off{};
};

template <transmit_endpoint_model Model, bool IsOutput, typename Endpoint>
[[nodiscard]] inline auto extract_kernel_file_observer(Endpoint &ep) noexcept
{
	if constexpr (Model == transmit_endpoint_model::region)
	{
		if constexpr (!contiguous_input_region<Endpoint> && !contiguous_output_region<Endpoint> &&
					  requires { ep.native_observer(); ep.file_offset(); })
		{
			return ep.native_observer();
		}
		else
		{
			return 0;
		}
	}
	else if constexpr (Model == transmit_endpoint_model::positioned)
	{
		constexpr bool is_buf{IsOutput ? buffered_stream_output_device<Endpoint> : buffered_stream_input_device<Endpoint>};
		if constexpr (!is_buf)
		{
			if constexpr (IsOutput)
			{
				return positioned_out_normalize(ep);
			}
			else
			{
				return positioned_in_normalize(ep);
			}
		}
		else
		{
			return 0;
		}
	}
	else
	{
		constexpr bool is_buf{IsOutput ? buffered_stream_output_device<Endpoint> : buffered_stream_input_device<Endpoint>};
		if constexpr (!is_buf)
		{
			if constexpr (IsOutput && stream_output_device<Endpoint>)
			{
				return ::fast_io::operations::output_stream_ref(ep);
			}
			else if constexpr (!IsOutput && stream_input_device<Endpoint>)
			{
				return ::fast_io::operations::input_stream_ref(ep);
			}
			else
			{
				return 0;
			}
		}
		else
		{
			return 0;
		}
	}
}

template <transmit_endpoint_model Model, bool IsOutput, typename Endpoint>
[[nodiscard]] inline kernel_file_transmit_slot
probe_kernel_file_slot_pair(Endpoint &ep, ::fast_io::intfpos_t rel_off, ::fast_io::seekdir rel_sdir) noexcept
{
#if (!defined(_WIN32) || defined(__WINE__)) && !defined(__MSDOS__) && !defined(__wasi__)
	if (rel_sdir != ::fast_io::seekdir::beg || rel_off < 0)
	{
		return {};
	}
	::std::uint_least64_t const rel_pos{static_cast<::std::uint_least64_t>(rel_off)};
	decltype(auto) obs{extract_kernel_file_observer<Model, IsOutput>(ep)};
	if constexpr (requires { obs.native_handle(); })
	{
		auto nh{obs.native_handle()};
		if constexpr (::std::same_as<decltype(nh), int>)
		{
			if (nh >= 0)
			{
				if constexpr (Model == transmit_endpoint_model::region)
				{
					::std::uint_least64_t abs_u{};
					if (region_checked_add_u64(ep.file_offset(), rel_pos, abs_u) &&
						abs_u <= static_cast<::std::uint_least64_t>((~::std::uint_least64_t{}) >> 1u))
					{
						return {nh, true, static_cast<::std::int_least64_t>(abs_u)};
					}
				}
				else if constexpr (Model == transmit_endpoint_model::positioned)
				{
					if (rel_pos <= static_cast<::std::uint_least64_t>((~::std::uint_least64_t{}) >> 1u))
					{
						return {nh, true, static_cast<::std::int_least64_t>(rel_pos)};
					}
				}
				else
				{
					return {nh, false, 0};
				}
			}
		}
	}
#else
	static_cast<void>(ep);
	static_cast<void>(rel_off);
	static_cast<void>(rel_sdir);
#endif
	return {};
}

template <transmit_endpoint_model Model, bool IsOutput, typename Endpoint>
[[nodiscard]] inline kernel_file_transmit_slot
probe_kernel_file_slot(Endpoint &ep, ::std::uint_least64_t rel_pos) noexcept
{
	if (!region_fits_intfpos(rel_pos))
	{
		return {};
	}
	return probe_kernel_file_slot_pair<Model, IsOutput>(
		ep, static_cast<::fast_io::intfpos_t>(rel_pos), ::fast_io::seekdir::beg);
}

enum class transmit_completion_mode : unsigned char
{
	until_eof = 0,
	some = 1,
	all = 2
};

struct transmit_endpoint_identity
{
	bool has_dev_ino{};
	::std::uintmax_t dev{};
	::std::uintmax_t ino{};
	::std::uintptr_t native_token{};
	bool has_abs_offset{};
	::std::uint_least64_t abs_offset{};
	::std::uint_least64_t file_size_hint{};
	bool has_file_size{};
};

template <typename Obs>
[[nodiscard]] inline transmit_endpoint_identity
probe_observer_identity(Obs const &obs, ::std::uint_least64_t abs_off, bool have_abs) noexcept
{
	transmit_endpoint_identity id{};
	id.has_abs_offset = have_abs;
	id.abs_offset = abs_off;
	if constexpr (requires { obs.native_handle(); })
	{
		auto nh{obs.native_handle()};
		if constexpr (::std::is_pointer_v<decltype(nh)>)
		{
			id.native_token = reinterpret_cast<::std::uintptr_t>(nh);
		}
		else if constexpr (::std::integral<decltype(nh)>)
		{
			if (static_cast<::std::intptr_t>(nh) >= 0)
			{
				id.native_token = static_cast<::std::uintptr_t>(static_cast<::std::size_t>(nh) + 1u);
			}
		}
	}
	if constexpr (requires { status(obs); })
	{
#if defined(__HERBCEPTIONS__)
		try
		{
			auto const st{status(obs)};
			id.has_dev_ino = true;
			id.dev = st.dev;
			id.ino = st.ino;
			id.has_file_size = true;
			id.file_size_hint = static_cast<::std::uint_least64_t>(st.size);
		}
		catch throws(::std::error)
		{
		}
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
		catch (...)
		{
		}
#endif
#elif defined(__cpp_exceptions) || defined(_CPPUNWIND)
		try
		{
			auto const st{status(obs)};
			id.has_dev_ino = true;
			id.dev = st.dev;
			id.ino = st.ino;
			id.has_file_size = true;
			id.file_size_hint = static_cast<::std::uint_least64_t>(st.size);
		}
		catch (...)
		{
		}
#else
		// No-exception builds rely on native handle token identity without throwing `status(obs)`.
		static_cast<void>(obs);
#endif
	}
	return id;
}

template <transmit_endpoint_model Model, bool IsOutput, typename Endpoint>
[[nodiscard]] inline transmit_endpoint_identity
probe_endpoint_identity_pair(Endpoint &ep, ::fast_io::intfpos_t rel_off, ::fast_io::seekdir rel_sdir) noexcept
{
	if constexpr (Model == transmit_endpoint_model::region)
	{
		if constexpr (requires { ep.native_observer(); ep.file_offset(); })
		{
			if (rel_sdir != ::fast_io::seekdir::beg || rel_off < 0)
			{
				return {};
			}
			return probe_observer_identity(
				ep.native_observer(), ep.file_offset() + static_cast<::std::uint_least64_t>(rel_off), true);
		}
		else
		{
			return {};
		}
	}
	else if constexpr (Model == transmit_endpoint_model::positioned)
	{
		bool const have_abs{rel_sdir == ::fast_io::seekdir::beg && rel_off >= 0};
		::std::uint_least64_t const abs_u{have_abs ? static_cast<::std::uint_least64_t>(rel_off) : 0u};
		if constexpr (IsOutput)
		{
			decltype(auto) obs{positioned_out_normalize(ep)};
			return probe_observer_identity(obs, abs_u, have_abs);
		}
		else
		{
			decltype(auto) obs{positioned_in_normalize(ep)};
			return probe_observer_identity(obs, abs_u, have_abs);
		}
	}
	else
	{
		return {};
	}
}

[[nodiscard]] inline constexpr bool
identities_refer_same_file(transmit_endpoint_identity const &a, transmit_endpoint_identity const &b) noexcept
{
	if (a.has_dev_ino && b.has_dev_ino)
	{
		return a.dev == b.dev && a.ino == b.ino;
	}
	if (a.native_token != 0u && b.native_token != 0u)
	{
		return a.native_token == b.native_token;
	}
	return false;
}

template <transmit_endpoint_model Model, typename Endpoint>
struct transmit_source_adapter
{
	Endpoint *ep{};
	::fast_io::intfpos_t pos{};
	::fast_io::seekdir sdir{::fast_io::seekdir::beg};
	::std::size_t reg_size{};

	inline constexpr transmit_source_adapter(
		Endpoint &e, ::fast_io::intfpos_t start_off,
		::fast_io::seekdir start_sdir) FAST_IO_HERBCEPTIONS_THROWS
		: ep(__builtin_addressof(e)),
		  pos(start_off),
		  sdir(start_sdir)
	{
		if constexpr (Model == transmit_endpoint_model::region)
		{
			reg_size = region_size_define(e);
			if (start_sdir != ::fast_io::seekdir::beg || start_off < 0 ||
				static_cast<::fast_io::uintfpos_t>(start_off) > reg_size) [[unlikely]]
			{
				raise_region_overflow();
			}
		}
		else if constexpr (Model == transmit_endpoint_model::positioned)
		{
			validate_positioned_request_coord(start_off, start_sdir);
		}
	}

	[[nodiscard]] inline constexpr bool has_fixed_limit() const noexcept
	{
		return Model == transmit_endpoint_model::region;
	}

	[[nodiscard]] inline constexpr ::std::size_t remaining_limit() const noexcept
	{
		return Model == transmit_endpoint_model::region ? (reg_size - static_cast<::std::size_t>(pos)) : 0u;
	}

	inline constexpr void advance_by(::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
	{
		if constexpr (Model == transmit_endpoint_model::region)
		{
			pos += static_cast<::fast_io::intfpos_t>(n);
		}
		else if constexpr (Model == transmit_endpoint_model::positioned)
		{
			pos = positioned_offset_step_add(pos, sdir, n);
		}
	}

	[[nodiscard]] inline constexpr ::std::byte *read_some(::std::byte *first, ::std::byte *last) FAST_IO_HERBCEPTIONS_THROWS
	{
		if constexpr (Model == transmit_endpoint_model::region)
		{
			::std::byte *end_p{r_read_some_bytes_impl(*ep, static_cast<::std::size_t>(pos), first, last)};
			pos += static_cast<::fast_io::intfpos_t>(static_cast<::std::size_t>(end_p - first));
			return end_p;
		}
		else if constexpr (Model == transmit_endpoint_model::positioned)
		{
			::std::byte *end_p{p_read_some_bytes_norm(*ep, first, last, pos, sdir)};
			::std::size_t const got{static_cast<::std::size_t>(end_p - first)};
			pos = positioned_offset_step_add(pos, sdir, got);
			return end_p;
		}
		else
		{
			return ::fast_io::operations::read_some_bytes(*ep, first, last);
		}
	}

	[[nodiscard]] inline constexpr bool has_unconsumed_data() FAST_IO_HERBCEPTIONS_THROWS
	{
		if constexpr (Model == transmit_endpoint_model::region)
		{
			return static_cast<::std::size_t>(pos) < reg_size;
		}
		else if constexpr (Model == transmit_endpoint_model::positioned)
		{
			::std::byte probe{};
			::std::byte *end_p{p_read_some_bytes_norm(*ep, &probe, &probe + 1u, pos, sdir)};
			return end_p != &probe;
		}
		else
		{
			if constexpr (buffered_stream_input_device<Endpoint>)
			{
				decltype(auto) inref{::fast_io::operations::input_stream_ref(*ep)};
				if (ibuffer_curr(inref) != ibuffer_end(inref))
				{
					return true;
				}
				return ibuffer_underflow(inref);
			}
			else
			{
				::std::byte probe{};
				::std::byte *end_p{::fast_io::operations::read_some_bytes(*ep, &probe, &probe + 1u)};
				return end_p != &probe;
			}
		}
	}
};

template <transmit_endpoint_model Model, typename Endpoint>
struct transmit_sink_adapter
{
	Endpoint *ep{};
	::fast_io::intfpos_t pos{};
	::fast_io::seekdir sdir{::fast_io::seekdir::beg};
	::std::size_t reg_size{};

	inline constexpr transmit_sink_adapter(
		Endpoint &e, ::fast_io::intfpos_t start_off,
		::fast_io::seekdir start_sdir) FAST_IO_HERBCEPTIONS_THROWS
		: ep(__builtin_addressof(e)),
		  pos(start_off),
		  sdir(start_sdir)
	{
		if constexpr (Model == transmit_endpoint_model::region)
		{
			reg_size = region_size_define(e);
			if (start_sdir != ::fast_io::seekdir::beg || start_off < 0 ||
				static_cast<::fast_io::uintfpos_t>(start_off) > reg_size) [[unlikely]]
			{
				raise_region_overflow();
			}
		}
		else if constexpr (Model == transmit_endpoint_model::positioned)
		{
			validate_positioned_request_coord(start_off, start_sdir);
		}
	}

	[[nodiscard]] inline constexpr bool has_fixed_limit() const noexcept
	{
		return Model == transmit_endpoint_model::region;
	}

	[[nodiscard]] inline constexpr ::std::size_t remaining_limit() const noexcept
	{
		return Model == transmit_endpoint_model::region ? (reg_size - static_cast<::std::size_t>(pos)) : 0u;
	}

	inline constexpr void advance_by(::std::size_t n) FAST_IO_HERBCEPTIONS_THROWS
	{
		if constexpr (Model == transmit_endpoint_model::region)
		{
			pos += static_cast<::fast_io::intfpos_t>(n);
		}
		else if constexpr (Model == transmit_endpoint_model::positioned)
		{
			pos = positioned_offset_step_add(pos, sdir, n);
		}
	}

	inline constexpr void write_all(::std::byte const *first, ::std::byte const *last) FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const n{static_cast<::std::size_t>(last - first)};
		if (n == 0u)
		{
			return;
		}
		if constexpr (Model == transmit_endpoint_model::region)
		{
			r_write_all_bytes_impl(*ep, static_cast<::std::size_t>(pos), first, last);
			pos += static_cast<::fast_io::intfpos_t>(n);
		}
		else if constexpr (Model == transmit_endpoint_model::positioned)
		{
			::fast_io::intfpos_t const next{positioned_offset_step_add(pos, sdir, n)};
			p_write_all_bytes_norm(*ep, first, last, pos, sdir);
			pos = next;
		}
		else
		{
			::fast_io::operations::write_all_bytes(*ep, first, last);
		}
	}
};

template <transmit_completion_mode Mode, typename SrcState, typename DstState>
#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline constexpr void transmit_buffered_chunk_loop_cold(
	SrcState &src, DstState &dst, ::fast_io::uintfpos_t &total, ::fast_io::uintfpos_t cap,
	bool has_cap) FAST_IO_HERBCEPTIONS_THROWS
{
	constexpr ::std::size_t buf_sz{65536u};
	::std::byte chunk_buf[buf_sz];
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
		::std::byte *got_end{src.read_some(chunk_buf, chunk_buf + want)};
		::std::size_t const got{static_cast<::std::size_t>(got_end - chunk_buf)};
		if (got == 0u)
		{
			if constexpr (Mode == transmit_completion_mode::all)
			{
				raise_region_eof();
			}
			break;
		}
		dst.write_all(chunk_buf, chunk_buf + got);
		total += got;
	}
}

struct transmit_pair_step_result
{
	::fast_io::uintfpos_t transmitted{};
	positioned_intfpos_pair next_in{};
	positioned_intfpos_pair next_out{};
};

template <transmit_completion_mode Mode, transmit_endpoint_model InM, transmit_endpoint_model OutM,
		  typename InEp, typename OutEp>
[[nodiscard]] inline constexpr transmit_pair_step_result
transmit_unified_engine_pair(InEp &in_ep, positioned_intfpos_pair in_pair,
							 OutEp &out_ep, positioned_intfpos_pair out_pair,
							 ::std::uint_least64_t requested) FAST_IO_HERBCEPTIONS_THROWS
{
	transmit_source_adapter<InM, InEp> src{in_ep, in_pair.off, in_pair.sdir};
	transmit_sink_adapter<OutM, OutEp> dst{out_ep, out_pair.off, out_pair.sdir};
	auto make_ret = [&](::fast_io::uintfpos_t tx) constexpr noexcept -> transmit_pair_step_result {
		return {tx, {src.pos, src.sdir}, {dst.pos, dst.sdir}};
	};

	// Validate known Region contracts upfront before writing ANY byte.
	if constexpr (Mode == transmit_completion_mode::all)
	{
		if constexpr (InM == transmit_endpoint_model::region)
		{
			if (requested > src.remaining_limit()) [[unlikely]]
			{
				raise_region_eof();
			}
		}
		if constexpr (OutM == transmit_endpoint_model::region)
		{
			if (requested > dst.remaining_limit()) [[unlikely]]
			{
				raise_region_overflow();
			}
		}
	}

	// Compute deterministic byte cap if finite.
	bool has_cap{Mode != transmit_completion_mode::until_eof};
	::std::uint_least64_t cap{requested};
	if constexpr (InM == transmit_endpoint_model::region)
	{
		::std::uint_least64_t const in_lim{src.remaining_limit()};
		if (!has_cap || in_lim < cap)
		{
			cap = in_lim;
			has_cap = true;
		}
	}
	if constexpr (OutM == transmit_endpoint_model::region)
	{
		::std::uint_least64_t const out_lim{dst.remaining_limit()};
		if (Mode == transmit_completion_mode::until_eof)
		{
			// Transfer up to out_lim, then check whether source still has unconsumed bytes!
			if (!has_cap || out_lim < cap)
			{
				cap = out_lim;
				has_cap = true;
			}
		}
		else if (Mode == transmit_completion_mode::some)
		{
			if (out_lim < cap)
			{
				cap = out_lim;
			}
		}
	}

	// Fast path 1: contiguous memory Region -> contiguous memory Region (`memmove` overlap safe + non-temporal bypass!)
	if constexpr (InM == transmit_endpoint_model::region && OutM == transmit_endpoint_model::region &&
				  contiguous_input_region<InEp> && contiguous_output_region<OutEp>)
	{
		::std::size_t const n{static_cast<::std::size_t>(cap)};
		FAST_IO_IF_CONSTEVAL
		{
			auto const *raw_s{region_input_data_define(in_ep)};
			auto *raw_d{region_output_data_define(out_ep)};
			using s_elem = ::std::remove_const_t<::std::remove_pointer_t<decltype(raw_s)>>;
			using d_elem = ::std::remove_pointer_t<decltype(raw_d)>;
			if constexpr (sizeof(s_elem) == 1u && sizeof(d_elem) == 1u)
			{
				if (n != 0u)
				{
					::std::size_t const sp{static_cast<::std::size_t>(src.pos)};
					::std::size_t const dp{static_cast<::std::size_t>(dst.pos)};
					if constexpr (::std::same_as<s_elem, d_elem>)
					{
						if (raw_s == raw_d && dp > sp)
						{
							for (::std::size_t i{n}; i != 0u; --i)
							{
								raw_d[dp + i - 1u] = raw_s[sp + i - 1u];
							}
						}
						else
						{
							for (::std::size_t i{}; i != n; ++i)
							{
								raw_d[dp + i] = raw_s[sp + i];
							}
						}
					}
					else
					{
						for (::std::size_t i{}; i != n; ++i)
						{
							if constexpr (::std::same_as<d_elem, ::std::byte>)
							{
								raw_d[dp + i] = static_cast<::std::byte>(static_cast<unsigned char>(raw_s[sp + i]));
							}
							else if constexpr (::std::same_as<s_elem, ::std::byte>)
							{
								raw_d[dp + i] = static_cast<d_elem>(::std::to_integer<unsigned char>(raw_s[sp + i]));
							}
							else
							{
								raw_d[dp + i] = static_cast<d_elem>(raw_s[sp + i]);
							}
						}
					}
					src.pos += n;
					dst.pos += n;
				}
				if constexpr (Mode == transmit_completion_mode::until_eof)
				{
					if (src.has_unconsumed_data()) [[unlikely]]
					{
						raise_region_overflow();
					}
				}
				return make_ret(n);
			}
		}
		::std::byte const *s_ptr{region_as_byte_cptr(region_input_data_define(in_ep)) + src.pos};
		::std::byte *d_ptr{region_as_byte_ptr(region_output_data_define(out_ep)) + dst.pos};
		if (n != 0u)
		{
			FAST_IO_IF_NOT_CONSTEVAL
			{
				auto const pol{::fast_io::region_policy(out_ep)};
				::std::uintptr_t const s_addr{reinterpret_cast<::std::uintptr_t>(s_ptr)};
				::std::uintptr_t const d_addr{reinterpret_cast<::std::uintptr_t>(d_ptr)};
				bool const non_overlapping{(s_addr + n <= d_addr) || (d_addr + n <= s_addr)};
				if (non_overlapping && !pol.shared_file_mapping && n >= pol.non_temporal_store_threshold)
				{
					::fast_io::operations::isa_non_temporal_copy(d_ptr, s_ptr, n);
				}
				else
				{
					region_copy_bytes_checked(s_ptr, n, d_ptr);
				}
			}
			else
			{
				region_copy_bytes_checked(s_ptr, n, d_ptr);
			}
			src.advance_by(n);
			dst.advance_by(n);
		}
		if constexpr (Mode == transmit_completion_mode::until_eof)
		{
			if (src.has_unconsumed_data()) [[unlikely]]
			{
				raise_region_overflow();
			}
		}
		return make_ret(n);
	}
	else
	{
		// Fast path 2: same-file P/R overlap check (backward chunk copy when `dst_abs > src_abs`)
		if constexpr ((InM == transmit_endpoint_model::positioned || InM == transmit_endpoint_model::region) &&
					  (OutM == transmit_endpoint_model::positioned || OutM == transmit_endpoint_model::region))
		{
			auto const id_in{probe_endpoint_identity_pair<InM, false>(in_ep, src.pos, src.sdir)};
			auto const id_out{probe_endpoint_identity_pair<OutM, true>(out_ep, dst.pos, dst.sdir)};
			if (identities_refer_same_file(id_in, id_out) && id_in.has_abs_offset && id_out.has_abs_offset)
			{
				::std::uint_least64_t plan_len{};
				bool know_len{};
				if (has_cap)
				{
					plan_len = cap;
					if constexpr (InM == transmit_endpoint_model::positioned)
					{
						if (id_in.has_file_size)
						{
							::std::uint_least64_t const f_rem{
								id_in.abs_offset < id_in.file_size_hint ? (id_in.file_size_hint - id_in.abs_offset) : 0u};
							if (f_rem < plan_len)
							{
								if constexpr (Mode == transmit_completion_mode::all)
								{
									raise_region_eof();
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
					// Reverse chunk transfer prevents clobbering uncopied source tail!
					constexpr ::std::size_t rev_chunk{65536u};
					::std::byte buf[rev_chunk];
					::std::uint_least64_t rem{plan_len};
					while (rem != 0u)
					{
						::std::size_t const step{rem < rev_chunk ? static_cast<::std::size_t>(rem) : rev_chunk};
						::std::uint_least64_t const rel{rem - step};
						transmit_source_adapter<InM, InEp> chunk_src{
							in_ep, positioned_offset_step_add(in_pair.off, in_pair.sdir, static_cast<::std::size_t>(rel)), in_pair.sdir};
						transmit_sink_adapter<OutM, OutEp> chunk_dst{
							out_ep, positioned_offset_step_add(out_pair.off, out_pair.sdir, static_cast<::std::size_t>(rel)), out_pair.sdir};
						::std::size_t filled{};
						while (filled < step)
						{
							::std::byte *got_end{chunk_src.read_some(buf + filled, buf + step)};
							::std::size_t const got{static_cast<::std::size_t>(got_end - (buf + filled))};
							if (got == 0u) [[unlikely]]
							{
								raise_region_eof();
							}
							filled += got;
						}
						chunk_dst.write_all(buf, buf + step);
						rem -= step;
					}
					src.advance_by(static_cast<::std::size_t>(plan_len));
					dst.advance_by(static_cast<::std::size_t>(plan_len));
					if constexpr (Mode == transmit_completion_mode::until_eof && OutM == transmit_endpoint_model::region)
					{
						if (src.has_unconsumed_data()) [[unlikely]]
						{
							raise_region_overflow();
						}
					}
					return make_ret(static_cast<::fast_io::uintfpos_t>(plan_len));
				}
			}
		}

		// Fast path 3: Contiguous Region destination receives directly with 0 staging copies
		if constexpr (OutM == transmit_endpoint_model::region && contiguous_output_region<OutEp>)
		{
			::std::byte *d_base{region_as_byte_ptr(region_output_data_define(out_ep))};
			::std::size_t total{};
			::std::size_t rem{static_cast<::std::size_t>(cap)};
			if constexpr (InM == transmit_endpoint_model::stream && buffered_stream_input_device<InEp>)
			{
				decltype(auto) inref{::fast_io::operations::input_stream_ref(in_ep)};
				using in_ch = typename ::std::remove_cvref_t<decltype(inref)>::input_char_type;
				if constexpr (sizeof(in_ch) == 1u)
				{
					auto const *cb{ibuffer_curr(inref)};
					auto const *ce{ibuffer_end(inref)};
					::std::size_t const buf_avail{static_cast<::std::size_t>(ce - cb)};
					if (buf_avail != 0u && rem != 0u)
					{
						::std::size_t const take{rem < buf_avail ? rem : buf_avail};
						region_copy_bytes_checked(
							reinterpret_cast<::std::byte const *>(cb), take, d_base + static_cast<::std::size_t>(dst.pos));
						ibuffer_set_curr(inref, cb + take);
						dst.advance_by(take);
						total += take;
						rem -= take;
					}
				}
			}
			while (rem != 0u)
			{
				::std::byte *cur_d{d_base + static_cast<::std::size_t>(dst.pos)};
				::std::byte *got_end{src.read_some(cur_d, cur_d + rem)};
				::std::size_t const got{static_cast<::std::size_t>(got_end - cur_d)};
				if (got == 0u)
				{
					if constexpr (Mode == transmit_completion_mode::all)
					{
						raise_region_eof();
					}
					break;
				}
				dst.advance_by(got);
				total += got;
				rem -= got;
			}
			if constexpr (Mode == transmit_completion_mode::until_eof)
			{
				if (src.has_unconsumed_data()) [[unlikely]]
				{
					raise_region_overflow();
				}
			}
			return make_ret(static_cast<::fast_io::uintfpos_t>(total));
		}

		// Fast path 4: Contiguous Region source writes directly without intermediate copy
		if constexpr (InM == transmit_endpoint_model::region && contiguous_input_region<InEp>)
		{
			::std::byte const *s_base{region_as_byte_cptr(region_input_data_define(in_ep))};
			::std::size_t const total{static_cast<::std::size_t>(cap)};
			if (total != 0u)
			{
				::std::byte const *cur_s{s_base + static_cast<::std::size_t>(src.pos)};
				if constexpr (OutM == transmit_endpoint_model::stream && buffered_stream_output_device<OutEp>)
				{
					decltype(auto) outref{::fast_io::operations::output_stream_ref(out_ep)};
					using out_ch = typename ::std::remove_cvref_t<decltype(outref)>::output_char_type;
					if constexpr (sizeof(out_ch) == 1u)
					{
						auto *ob{obuffer_curr(outref)};
						auto *oe{obuffer_end(outref)};
						if (static_cast<::std::size_t>(oe - ob) >= total)
						{
							region_copy_bytes_checked(cur_s, total, reinterpret_cast<::std::byte *>(ob));
							obuffer_set_curr(outref, ob + total);
							src.advance_by(total);
							return make_ret(static_cast<::fast_io::uintfpos_t>(total));
						}
					}
				}
				dst.write_all(cur_s, cur_s + total);
				src.advance_by(total);
			}
			if constexpr (Mode == transmit_completion_mode::until_eof && OutM == transmit_endpoint_model::region)
			{
				if (src.has_unconsumed_data()) [[unlikely]]
				{
					raise_region_overflow();
				}
			}
			return make_ret(static_cast<::fast_io::uintfpos_t>(total));
		}

		// Fast path 5: Hosted ADL zero-copy (`copy_file_range` / `sendfile` / `splice`) across `{S, P, R} x {S, P, R}`
		::fast_io::uintfpos_t total{};
		FAST_IO_IF_NOT_CONSTEVAL
		{
			decltype(auto) in_obs_zc{extract_kernel_file_observer<InM, false>(in_ep)};
			using in_obs_zc_t = ::std::remove_cvref_t<decltype(in_obs_zc)>;
			if constexpr (::fast_io::zero_copy_file_range_transmit_observer<in_obs_zc_t>)
			{
				if (!has_cap || cap >= 16384u)
				{
					auto in_slot{probe_kernel_file_slot_pair<InM, false>(in_ep, src.pos, src.sdir)};
					auto out_slot{probe_kernel_file_slot_pair<OutM, true>(out_ep, dst.pos, dst.sdir)};
					if (in_slot.fd >= 0 && out_slot.fd >= 0 &&
						!(in_slot.fd == out_slot.fd && !in_slot.explicit_off && !out_slot.explicit_off))
					{
						bool zc_eof{false};
						while (!has_cap || total < cap)
						{
							::std::size_t want{0x7fff'f000u};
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
							::std::int_least64_t *in_p{in_slot.explicit_off ? __builtin_addressof(in_slot.off) : nullptr};
							::std::int_least64_t *out_p{out_slot.explicit_off ? __builtin_addressof(out_slot.off) : nullptr};
							bool unsupported{false};
							auto const ret{zero_copy_file_range_define(in_obs_zc, in_p, out_slot.fd, out_p, want, unsupported)};
							if (unsupported)
							{
								break;
							}
							if (ret > 0)
							{
								auto const got{static_cast<::std::size_t>(ret)};
								src.advance_by(got);
								dst.advance_by(got);
								total += got;
								continue;
							}
							if (ret == 0)
							{
								zc_eof = true;
								break;
							}
						}
						if (zc_eof || (has_cap && total == cap))
						{
							if constexpr (Mode == transmit_completion_mode::all)
							{
								if (total < cap) [[unlikely]]
								{
									raise_region_eof();
								}
							}
							if constexpr (Mode == transmit_completion_mode::until_eof && OutM == transmit_endpoint_model::region)
							{
								if (src.has_unconsumed_data()) [[unlikely]]
								{
									raise_region_overflow();
								}
							}
							return make_ret(total);
						}
					}
				}
			}
		}

		// Zero-copy resident stream buffer borrow for `S -> P` & `P -> S`
		if constexpr (InM == transmit_endpoint_model::stream && buffered_stream_input_device<InEp>)
		{
			decltype(auto) inref{::fast_io::operations::input_stream_ref(in_ep)};
			using in_ch = typename ::std::remove_cvref_t<decltype(inref)>::input_char_type;
			if constexpr (sizeof(in_ch) == 1u)
			{
				auto const *cb{ibuffer_curr(inref)};
				auto const *ce{ibuffer_end(inref)};
				::std::size_t const buf_avail{static_cast<::std::size_t>(ce - cb)};
				if (buf_avail != 0u && (!has_cap || total < cap))
				{
					::std::size_t take{buf_avail};
					if (has_cap && (cap - total) < take)
					{
						take = static_cast<::std::size_t>(cap - total);
					}
					auto const *bp{reinterpret_cast<::std::byte const *>(cb)};
					dst.write_all(bp, bp + take);
					ibuffer_set_curr(inref, cb + take);
					total += take;
				}
			}
		}
		if constexpr (OutM == transmit_endpoint_model::stream && buffered_stream_output_device<OutEp>)
		{
			decltype(auto) outref{::fast_io::operations::output_stream_ref(out_ep)};
			using out_ch = typename ::std::remove_cvref_t<decltype(outref)>::output_char_type;
			if constexpr (sizeof(out_ch) == 1u)
			{
				while (!has_cap || total < cap)
				{
					auto *ob{obuffer_curr(outref)};
					auto *oe{obuffer_end(outref)};
					::std::size_t avail_ob{static_cast<::std::size_t>(oe - ob)};
					if (avail_ob == 0u)
					{
						break;
					}
					if (has_cap && (cap - total) < avail_ob)
					{
						avail_ob = static_cast<::std::size_t>(cap - total);
					}
					auto *bdst{reinterpret_cast<::std::byte *>(ob)};
					::std::byte *got_end{src.read_some(bdst, bdst + avail_ob)};
					::std::size_t const got{static_cast<::std::size_t>(got_end - bdst)};
					if (got == 0u)
					{
						if constexpr (Mode == transmit_completion_mode::all)
						{
							raise_region_eof();
						}
						return make_ret(total);
					}
					obuffer_set_curr(outref, ob + got);
					total += got;
					if (got < avail_ob)
					{
						break;
					}
				}
			}
		}

		// General buffered chunk loop for all remaining combinations (isolated in cold frame so fast paths have 0B stack buffer)
		transmit_buffered_chunk_loop_cold<Mode>(src, dst, total, cap, has_cap);
		if constexpr (Mode == transmit_completion_mode::until_eof && OutM == transmit_endpoint_model::region)
		{
			if (src.has_unconsumed_data()) [[unlikely]]
			{
				raise_region_overflow();
			}
		}
		return make_ret(total);
	}
}

#if __has_cpp_attribute(__gnu__::__noinline__)
[[__gnu__::__noinline__]]
#elif __has_cpp_attribute(msvc::noinline)
[[msvc::noinline]]
#endif
inline void transmit_non_temporal_copy_cold(::std::byte *d_ptr, ::std::byte const *s_ptr, ::std::size_t n) noexcept
{
	::fast_io::operations::isa_non_temporal_copy(d_ptr, s_ptr, n);
}

template <transmit_completion_mode Mode, typename InEp, typename OutEp>
[[nodiscard]] inline constexpr ::fast_io::transmit_result
transmit_contiguous_rr_fast_impl(InEp &in_ep, ::std::size_t in_off,
								 OutEp &out_ep, ::std::size_t out_off,
								 ::std::uint_least64_t requested) FAST_IO_HERBCEPTIONS_THROWS
{
	::std::size_t const in_sz{region_size_define(in_ep)};
	::std::size_t const out_sz{region_size_define(out_ep)};
	if (in_off > in_sz || out_off > out_sz) [[unlikely]]
	{
		raise_region_overflow();
	}
	::std::size_t const in_rem{in_sz - in_off};
	::std::size_t const out_rem{out_sz - out_off};
	::std::size_t n{};
	if constexpr (Mode == transmit_completion_mode::until_eof)
	{
		(void)requested;
		if (in_rem > out_rem) [[unlikely]]
		{
			// Copy prefix up to out_rem then raise region overflow per until_eof region contract
			n = out_rem;
		}
		else
		{
			n = in_rem;
		}
	}
	else if constexpr (Mode == transmit_completion_mode::all)
	{
		if (requested > in_rem) [[unlikely]]
		{
			raise_region_eof();
		}
		if (requested > out_rem) [[unlikely]]
		{
			raise_region_overflow();
		}
		n = static_cast<::std::size_t>(requested);
	}
	else
	{
		::std::uint_least64_t cap{requested < in_rem ? requested : static_cast<::std::uint_least64_t>(in_rem)};
		if (out_rem < cap)
		{
			cap = out_rem;
		}
		n = static_cast<::std::size_t>(cap);
	}

	FAST_IO_IF_CONSTEVAL
	{
		auto const res{transmit_unified_engine_pair<Mode, transmit_endpoint_model::region, transmit_endpoint_model::region>(
			in_ep, {static_cast<::fast_io::intfpos_t>(in_off), ::fast_io::seekdir::beg},
			out_ep, {static_cast<::fast_io::intfpos_t>(out_off), ::fast_io::seekdir::beg},
			requested)};
		return {res.transmitted};
	}

	::std::byte const *s_ptr{region_as_byte_cptr(region_input_data_define(in_ep)) + in_off};
	::std::byte *d_ptr{region_as_byte_ptr(region_output_data_define(out_ep)) + out_off};
	if (n != 0u)
	{
		auto const pol{::fast_io::region_policy(out_ep)};
		if (!pol.shared_file_mapping && n >= pol.non_temporal_store_threshold) [[unlikely]]
		{
			::std::uintptr_t const s_addr{reinterpret_cast<::std::uintptr_t>(s_ptr)};
			::std::uintptr_t const d_addr{reinterpret_cast<::std::uintptr_t>(d_ptr)};
			if ((s_addr + n <= d_addr) || (d_addr + n <= s_addr))
			{
				transmit_non_temporal_copy_cold(d_ptr, s_ptr, n);
			}
			else
			{
				region_copy_bytes_checked(s_ptr, n, d_ptr);
			}
		}
		else
		{
			region_copy_bytes_checked(s_ptr, n, d_ptr);
		}
	}
	if constexpr (Mode == transmit_completion_mode::until_eof)
	{
		if (in_rem > out_rem) [[unlikely]]
		{
			raise_region_overflow();
		}
	}
	return {n};
}

template <transmit_completion_mode Mode, transmit_endpoint_model InM, transmit_endpoint_model OutM,
		  typename InEp, typename OutEp>
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr ::fast_io::transmit_result
transmit_unified_engine(InEp &in_ep, ::std::uint_least64_t in_off,
						OutEp &out_ep, ::std::uint_least64_t out_off,
						::std::uint_least64_t requested) FAST_IO_HERBCEPTIONS_THROWS
{
	if constexpr (InM == transmit_endpoint_model::region && OutM == transmit_endpoint_model::region &&
				  contiguous_input_region<InEp> && contiguous_output_region<OutEp>)
	{
		return transmit_contiguous_rr_fast_impl<Mode>(
			in_ep, static_cast<::std::size_t>(in_off), out_ep, static_cast<::std::size_t>(out_off), requested);
	}
	else
	{
		if constexpr (InM == transmit_endpoint_model::positioned)
		{
			if (!region_fits_intfpos(in_off)) [[unlikely]]
			{
				raise_region_overflow();
			}
		}
		if constexpr (OutM == transmit_endpoint_model::positioned)
		{
			if (!region_fits_intfpos(out_off)) [[unlikely]]
			{
				raise_region_overflow();
			}
		}
		auto const res{transmit_unified_engine_pair<Mode, InM, OutM>(
			in_ep, {static_cast<::fast_io::intfpos_t>(in_off), ::fast_io::seekdir::beg},
			out_ep, {static_cast<::fast_io::intfpos_t>(out_off), ::fast_io::seekdir::beg},
			requested)};
		return {res.transmitted};
	}
}

} // namespace details

} // namespace fast_io

#include "models_mnp_dispatch.h"
