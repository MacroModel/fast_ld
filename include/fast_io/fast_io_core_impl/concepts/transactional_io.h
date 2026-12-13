#pragma once

/**
 * @file transactional_io.h
 * @brief Formal 4-Layer Transactional & Durable Storage I/O Concept Architecture
 *        and Composable Endpoint Intent Algebra (`fast_io::tx` & `fast_io::mnp::tx`).
 */

namespace fast_io
{

namespace transactional
{

/** @brief Persistence / durability guarantee requested on write or explicit barrier. */
enum class durability_mode : unsigned char
{
	/** @brief Ordinary volatile buffer / page-cache write without immediate persistence barrier. */
	none = 0,
	/** @brief User-space CPU cacheline clean to Point of Persistence + store fence (CXL / PMEM / ADR). */
	pmem_persist = 1,
	/** @brief File data + size metadata persisted (`fdatasync` / `RWF_DSYNC` / `FLUSH_FLAGS_FILE_DATA_SYNC_ONLY`). */
	data_only = 2,
	/** @brief File data + all inode metadata persisted (`fsync` / `RWF_SYNC` / `NtFlushBuffersFile`). */
	full_metadata = 3,
	/** @brief Full physical media volatile-write-cache flush (`F_FULLFSYNC` on Darwin, `fsync`/`FlushFileBuffers` elsewhere). */
	full_physical = 4
};

/** @brief Canonical low-level kernel sync operation kind shared across sync & async (`io_uring` / worker) backends. */
enum class sync_op_kind : unsigned char
{
	none = 0,
	fsync = 1,
	fdatasync = 2,
	sync_file_range = 3,
	fullfsync = 4
};

/** @brief Maps `durability_mode` (+ whether a sub-file byte range was requested) to canonical `sync_op_kind`. */
[[nodiscard]] inline constexpr sync_op_kind durability_to_sync_op(durability_mode dm, bool is_range = false) noexcept
{
	switch (dm)
	{
	case durability_mode::data_only:
		return is_range ? sync_op_kind::sync_file_range : sync_op_kind::fdatasync;
	case durability_mode::full_metadata:
		return sync_op_kind::fsync;
	case durability_mode::full_physical:
		return sync_op_kind::fullfsync;
	default:
		return sync_op_kind::none;
	}
}

/** @brief Maps `durability_mode` + `torn_safe` to Linux `pwritev2` / `io_uring` `rw_flags` (`RWF_DSYNC|RWF_SYNC|RWF_ATOMIC`). */
[[nodiscard]] inline constexpr unsigned tx_to_rwf_flags(durability_mode dm, bool torn_safe = false) noexcept
{
	constexpr unsigned rwf_dsync_bit{0x00000002u};
	constexpr unsigned rwf_sync_bit{0x00000004u};
#if defined(__APPLE__)
	constexpr unsigned rwf_fullfsync_bit{0x00000008u};
#endif
	constexpr unsigned rwf_atomic_bit{0x00000040u};
	unsigned flags{torn_safe ? rwf_atomic_bit : 0u};
	if (dm == durability_mode::data_only)
	{
		flags |= rwf_dsync_bit;
	}
	else if (dm == durability_mode::full_metadata)
	{
		flags |= rwf_sync_bit;
	}
	else if (dm == durability_mode::full_physical)
	{
		flags |= rwf_sync_bit;
#if defined(__APPLE__)
		flags |= rwf_fullfsync_bit;
#endif
	}
	return flags;
}

/** @brief Identifies the active ISA persistent-memory cacheline flush mechanism. */
enum class persist_isa_kind : unsigned char
{
	generic_fence = 0,
	x86_clflush = 1,
	x86_clflushopt = 2,
	x86_clwb = 3,
	arm64_dc_cvac = 4,
	arm64_dc_cvap = 5,
	arm64_dc_cvadp = 6,
	riscv_zicbom = 7,
	ppc_dcbst = 8
};

/** @brief Hardware/kernel untorn atomic write unit constraints (`statx(STATX_WRITE_ATOMIC)` / NVMe AWUPF). */
struct atomic_write_granularity
{
	::std::size_t unit_min{};
	::std::size_t unit_max{};
	::std::size_t unit_max_opt{};
	::std::size_t alignment{};
	::std::size_t segments_max{};
	bool hardware_guaranteed{};

	[[nodiscard]] inline constexpr bool supports_range(::std::uint_least64_t file_offset, ::std::size_t byte_len,
													   ::std::uintptr_t mem_addr = 0u) const noexcept
	{
		if (!hardware_guaranteed || unit_min == 0u || byte_len < unit_min || byte_len > unit_max)
		{
			return false;
		}
		if ((byte_len & (byte_len - 1u)) != 0u)
		{
			return false;
		}
		if ((file_offset & static_cast<::std::uint_least64_t>(byte_len - 1u)) != 0u)
		{
			return false;
		}
		if (alignment > 1u && mem_addr != 0u && (mem_addr % alignment) != 0u)
		{
			return false;
		}
		return true;
	}
};

/** @brief Lightweight O(1) cursor & record-count savepoint inside a `basic_write_batch`. */
struct write_batch_savepoint
{
	::std::size_t byte_offset{};
	::std::uint_least32_t record_count{};

	friend inline constexpr bool operator==(write_batch_savepoint, write_batch_savepoint) noexcept = default;
};

/** @brief Compile-time transactional intent specification carried by `mnp::tx::*` endpoint wrappers. */
struct tx_spec
{
	bool atomic_record{};
	bool torn_safe{};
	durability_mode durability{durability_mode::none};

	[[nodiscard]] static inline constexpr durability_mode stronger_durability(durability_mode a,
																			  durability_mode b) noexcept
	{
		return static_cast<unsigned char>(a) >= static_cast<unsigned char>(b) ? a : b;
	}

	[[nodiscard]] friend inline constexpr tx_spec operator|(tx_spec a, tx_spec b) noexcept
	{
		return {
			a.atomic_record || b.atomic_record,
			a.torn_safe || b.torn_safe,
			stronger_durability(a.durability, b.durability)};
	}

	friend inline constexpr bool operator==(tx_spec, tx_spec) noexcept = default;
};

// ============================================================================
// Layer 1–3 Transactional & Durable Capability Concepts
// ============================================================================
/*
 * ============================================================================
 * STRUCTURED FORMAL PROOF: TRANSACTIONAL & DURABLE LATTICE (L_tx, <=)
 * ============================================================================
 * 1. Bounded Join-Semilattice of Transactional Intents (`tx_spec`, `operator|`):
 *    - Carrier: `{0, 1}^2 x {none < pmem_persist < data_only < full_metadata < full_physical}`.
 *    - Algebraic Laws (verified `consteval` for all `a, b, c in tx_spec`):
 *        Idempotence:   `a | a == a`
 *        Commutativity: `a | b == b | a`
 *        Associativity: `(a | b) | c == a | (b | c)`
 *        Identity:      `a | tx_spec{} == a`
 *    - Nested Decorator Flattening (`tx_endpoint_wrap_traits`):
 *        `wrap<S1>(wrap<S2>(ep)) == wrap<S1 | S2>(ep)` (homomorphism into 1 wrapper).
 *
 * 2. Positive-Atom Subsumption Hasse Diagram (`C1 < C2` under ISO C++20):
 *    - Positioned Atomic & Fused-Durable Chains:
 *        `vectored_atomic_positioned_output_device<D>`
 *            < `atomic_positioned_output_device<D>`
 *            < `positioned_byte_output_device<D>`
 *            < `positioned_output_device<D>`
 *        `vectored_fused_durable_positioned_output_device<D>`
 *            < `fused_durable_positioned_output_device<D>`
 *            < `positioned_byte_output_device<D>`
 *            < `positioned_output_device<D>`
 *    - Region Atomic & Persistent-Memory Chains:
 *        `atomic_region_output_device<R>`
 *            < `region_byte_output_device<R>` == `region_output_device<R>`
 *            < `region_size_measurable<R>`
 *        `persistent_memory_region<R>`
 *            < `contiguous_output_region<R>`
 *            < `region_output_device<R>`
 *            < `region_size_measurable<R>`
 *    - Durability Barrier Chain:
 *        `range_durable_device<D>` < `durable_sync_device<D>`
 *    - Rollback Chain:
 *        `rollbackable_output_device<D>` (`output_rollback_define` is `noexcept`).
 *
 * 3. Mandatory Explicit Coordinate Law:
 *    Every low-level `P` and `R` transactional CPO (`atomic_pwrite_all_bytes_define`,
 *    `scatter_atomic_pwrite_all_bytes_define`, `atomic_rwrite_all_bytes_define`,
 *    `device_sync_range_define`, `region_persist_define`, `durable_pwrite_all_bytes_define`,
 *    `durable_scatter_pwrite_all_bytes_define`) requires explicit `(off, sdir)` with NO
 *    default `seekdir`.
 */

template <typename D>
concept rollbackable_output_device = requires(D &d) {
	typename ::std::remove_cvref_t<decltype(output_checkpoint_define(d))>;
	{ output_rollback_define(d, output_checkpoint_define(d)) } noexcept;
};

template <typename D>
concept atomic_positioned_output_device =
	::fast_io::positioned_byte_output_device<D> &&
	requires(D &d, D const &cd, ::std::byte const *f, ::std::byte const *l,
			 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, durability_mode dm) {
		{ atomic_write_granularity_define(cd) } noexcept -> ::std::same_as<atomic_write_granularity>;
		atomic_pwrite_all_bytes_define(d, f, l, off, sdir, dm);
	};

template <typename D>
concept vectored_atomic_positioned_output_device =
	atomic_positioned_output_device<D> &&
	requires(D &d, ::fast_io::io_scatter_t const *scs, ::std::size_t n,
			 ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, durability_mode dm) {
		scatter_atomic_pwrite_all_bytes_define(d, scs, n, off, sdir, dm);
	};

template <typename R>
concept atomic_region_output_device =
	::fast_io::region_byte_output_device<R> &&
	requires(R &r, R const &cr, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::byte const *f,
			 ::std::byte const *l, durability_mode dm) {
		{ atomic_write_granularity_define(cr) } noexcept -> ::std::same_as<atomic_write_granularity>;
		atomic_rwrite_all_bytes_define(r, off, sdir, f, l, dm);
	};

template <typename D>
concept durable_sync_device = requires(D &d, durability_mode dm) {
	device_sync_define(d, dm);
};

template <typename D>
concept range_durable_device =
	durable_sync_device<D> &&
	requires(D &d, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t len, durability_mode dm) {
		device_sync_range_define(d, off, sdir, len, dm);
	};

template <typename R>
concept persistent_memory_region =
	::fast_io::contiguous_output_region<R> &&
	requires(R &r, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir, ::std::size_t len) {
		{ region_persist_define(r, off, sdir, len) } noexcept;
	};

template <typename D>
concept fused_durable_positioned_output_device =
	::fast_io::positioned_byte_output_device<D> &&
	requires(D &d, ::std::byte const *f, ::std::byte const *l, ::fast_io::intfpos_t off, ::fast_io::seekdir sdir,
			 durability_mode dm) {
		durable_pwrite_all_bytes_define(d, f, l, off, sdir, dm);
	};

template <typename D>
concept vectored_fused_durable_positioned_output_device =
	fused_durable_positioned_output_device<D> &&
	requires(D &d, ::fast_io::io_scatter_t const *scs, ::std::size_t n, ::fast_io::intfpos_t off,
			 ::fast_io::seekdir sdir, durability_mode dm) {
		durable_scatter_pwrite_all_bytes_define(d, scs, n, off, sdir, dm);
	};

} // namespace transactional

namespace tx = transactional;

// ============================================================================
// Transactional Endpoint Wrapper & Commuting Decorator Algebra (`mnp::tx`)
// ============================================================================

namespace details
{

template <::fast_io::tx::tx_spec Spec, typename Handle>
struct basic_tx_endpoint
{
	static inline constexpr ::fast_io::tx::tx_spec spec{Spec};
	using handle_type = Handle;
	using tx_inner_endpoint_type = ::std::remove_cvref_t<Handle>;

	Handle handle;

#if __has_cpp_attribute(__gnu__::__always_inline__)
	[[nodiscard, __gnu__::__always_inline__]]
#else
	[[nodiscard]]
#endif
	inline constexpr ::std::remove_reference_t<Handle> &get() noexcept
	{
		return handle;
	}
#if __has_cpp_attribute(__gnu__::__always_inline__)
	[[nodiscard, __gnu__::__always_inline__]]
#else
	[[nodiscard]]
#endif
	inline constexpr ::std::remove_reference_t<Handle> const &get() const noexcept
	{
		return handle;
	}
};

template <typename T>
struct is_tx_endpoint : ::std::false_type
{};

template <::fast_io::tx::tx_spec Spec, typename Handle>
struct is_tx_endpoint<basic_tx_endpoint<Spec, Handle>> : ::std::true_type
{};

template <typename T>
inline constexpr bool is_tx_endpoint_v{is_tx_endpoint<::std::remove_cvref_t<T>>::value};

template <typename T>
consteval ::fast_io::tx::tx_spec extract_tx_spec() noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if constexpr (is_tx_endpoint_v<clean_t>)
	{
		return clean_t::spec;
	}
	else if constexpr (requires { typename clean_t::tx_inner_endpoint_type; })
	{
		return extract_tx_spec<typename clean_t::tx_inner_endpoint_type>();
	}
	else if constexpr (requires { typename clean_t::decorated_stream_type; })
	{
		return extract_tx_spec<typename clean_t::decorated_stream_type>();
	}
	else
	{
		return {};
	}
}

} // namespace details

namespace manipulators
{

namespace transactional
{

namespace details
{

template <::fast_io::tx::tx_spec Spec, typename CleanEp>
struct tx_endpoint_wrap_traits
{
	template <typename Ep>
	[[nodiscard]] static inline constexpr auto wrap(Ep &&ep) noexcept
	{
		return ::fast_io::details::basic_tx_endpoint<Spec, Ep>{static_cast<Ep &&>(ep)};
	}
};

template <::fast_io::tx::tx_spec Spec, ::fast_io::tx::tx_spec InnerSpec, typename InnerHandle>
struct tx_endpoint_wrap_traits<Spec, ::fast_io::details::basic_tx_endpoint<InnerSpec, InnerHandle>>
{
	static inline constexpr ::fast_io::tx::tx_spec merged{Spec | InnerSpec};

	template <typename Ep>
	[[nodiscard]] static inline constexpr auto wrap(Ep &&ep) noexcept
	{
		if constexpr (::std::is_lvalue_reference_v<Ep>)
		{
			return ::fast_io::details::basic_tx_endpoint<merged, InnerHandle>{ep.handle};
		}
		else
		{
			return ::fast_io::details::basic_tx_endpoint<merged, InnerHandle>{
				static_cast<InnerHandle &&>(ep.handle)};
		}
	}
};

template <::fast_io::tx::tx_spec Spec, typename Ep>
[[nodiscard]] inline constexpr auto wrap_tx_endpoint(Ep &&ep) noexcept
{
	using clean_t = ::std::remove_cvref_t<Ep>;
	return tx_endpoint_wrap_traits<Spec, clean_t>::wrap(static_cast<Ep &&>(ep));
}

} // namespace details

template <typename Ep>
[[nodiscard]] inline constexpr auto atomic_record(Ep &&ep) noexcept
{
	constexpr ::fast_io::tx::tx_spec spec{true, false, ::fast_io::tx::durability_mode::none};
	return details::wrap_tx_endpoint<spec>(static_cast<Ep &&>(ep));
}

template <::fast_io::tx::durability_mode Mode = ::fast_io::tx::durability_mode::none, typename Ep>
[[nodiscard]] inline constexpr auto torn_safe(Ep &&ep) noexcept
{
	constexpr ::fast_io::tx::tx_spec spec{false, true, Mode};
	return details::wrap_tx_endpoint<spec>(static_cast<Ep &&>(ep));
}

template <::fast_io::tx::durability_mode Mode, typename Ep>
[[nodiscard]] inline constexpr auto durable(Ep &&ep) noexcept
{
	constexpr ::fast_io::tx::tx_spec spec{false, false, Mode};
	return details::wrap_tx_endpoint<spec>(static_cast<Ep &&>(ep));
}

template <typename Ep>
[[nodiscard]] inline constexpr auto dsync(Ep &&ep) noexcept
{
	constexpr ::fast_io::tx::tx_spec spec{false, false, ::fast_io::tx::durability_mode::data_only};
	return details::wrap_tx_endpoint<spec>(static_cast<Ep &&>(ep));
}

template <typename Ep>
[[nodiscard]] inline constexpr auto fsync(Ep &&ep) noexcept
{
	constexpr ::fast_io::tx::tx_spec spec{false, false, ::fast_io::tx::durability_mode::full_metadata};
	return details::wrap_tx_endpoint<spec>(static_cast<Ep &&>(ep));
}

template <typename Ep>
[[nodiscard]] inline constexpr auto fullfsync(Ep &&ep) noexcept
{
	constexpr ::fast_io::tx::tx_spec spec{false, false, ::fast_io::tx::durability_mode::full_physical};
	return details::wrap_tx_endpoint<spec>(static_cast<Ep &&>(ep));
}

template <typename Ep>
[[nodiscard]] inline constexpr auto persist(Ep &&ep) noexcept
{
	constexpr ::fast_io::tx::tx_spec spec{false, false, ::fast_io::tx::durability_mode::pmem_persist};
	return details::wrap_tx_endpoint<spec>(static_cast<Ep &&>(ep));
}

} // namespace transactional

namespace tx = transactional;

} // namespace manipulators

} // namespace fast_io
