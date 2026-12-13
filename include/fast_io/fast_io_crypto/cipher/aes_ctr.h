#pragma once

namespace fast_io::transcoders
{
/**
 * @brief Applies AES in big-endian counter mode to a bounded byte stream.
 * @details The caller supplies an AES key and a unique initial 128-bit counter for the message.
 * Encryption and decryption use the same transformation. Each partial block retains its unused
 * keystream across calls. The caller must prevent counter reuse across messages. A request
 * exceeding the remaining counter space fails before publishing output. CTR requires separate integrity protection.
 * Counter generation may branch on the public counter and message length. The AES key and
 * the payload do not determine the addresses or the control flow of the cipher rounds.
 * Partial overlap is outside the input contract. Exact in-place transformation is supported.
 */
template <::std::size_t KeyBytes>
class aes_ctr
{
	/** @brief Permits the serial async driver to suspend between bounded steps while this engine retains its state. */
	template <bool Input>
	friend constexpr ::std::true_type async_transcode_step_define(::fast_io::transcode_reserve_t<aes_ctr>, ::std::bool_constant<Input>) noexcept
	{
		return {};
	}

	::fast_io::aes_ctx<KeyBytes> cipher;
	::std::byte counter[16]{}, tail[16]{};
	::std::size_t offset{16};
	bool exhausted{};

	constexpr void clear_stream() noexcept
	{
		::fast_io::secure_clear_array(counter);
		::fast_io::secure_clear_array(tail);
		offset = 16;
		exhausted = true;
	}

	/** @brief Includes buffered tail bytes and permits use of the final all-ones counter exactly once. */
	constexpr void check_capacity(::std::size_t size) const
	{
		auto left{16u - offset};
		if (size <= left)
		{
			return;
		}
		if (!exhausted)
		{
			if constexpr (sizeof(::std::size_t) < 16)
			{
				if (counter[0] != ::std::byte{255})
				{
					return;
				}
			}
			// The highest counter used is current + ceil((size - left) / 16) - 1.
			auto add{(size - left - 1u) / 16u};
			for (unsigned i{16}; i && add; --i)
			{
				auto sum{::std::to_integer<unsigned>(counter[i - 1u]) + (add & 255u)};
				add = (add >> 8u) + (sum >> 8u);
			}
			if (!add)
			{
				return;
			}
		}
		::fast_io::throw_parse_code(::fast_io::parse_code::overflow);
	}

	/** @brief Advances the complete 128-bit counter, including carries across byte boundaries. */
	constexpr void advance() noexcept
	{
		for (::std::size_t i{16}; i != 0; --i)
		{
			auto &digit{counter[i - 1]};
			digit = static_cast<::std::byte>((::std::to_integer<unsigned>(digit) + 1u) & 255u);
			if (digit != ::std::byte{})
			{
				return;
			}
		}
		exhausted = true;
	}

	/** @brief Constructs a run of counters, paying for multi-byte carry only at the boundary of a low byte. */
	template <::std::size_t Blocks>
	constexpr void bulk(::std::byte const *src, ::std::byte *dest) noexcept
	{
		::std::byte stream[16 * Blocks];
		auto const low{::std::to_integer<unsigned>(counter[15])};
		if (low < 256u - Blocks)
		{
			for (::std::size_t n{}; n != Blocks; ++n)
			{
				for (::std::size_t i{}; i != 15; ++i)
				{
					stream[16 * n + i] = counter[i];
				}
				stream[16 * n + 15] = static_cast<::std::byte>(low + n);
			}
			counter[15] = static_cast<::std::byte>(low + Blocks);
		}
		else
		{
			for (::std::size_t n{}; n != Blocks; ++n)
			{
				for (::std::size_t i{}; i != 16; ++i)
				{
					stream[16 * n + i] = counter[i];
				}
				advance();
			}
		}
		cipher.encrypt(stream, Blocks, stream);
		for (::std::size_t i{}; i != 16 * Blocks; ++i)
		{
			dest[i] = src[i] ^ stream[i];
		}
		::fast_io::secure_clear_array(stream);
	}

public:
	using from_value_type = ::std::byte;
	using to_value_type = ::std::byte;

	/** @brief Copies the initial counter and expands a key of exactly KeyBytes bytes. */
	constexpr aes_ctr(::std::byte const (&key)[KeyBytes], ::std::byte const (&initial)[16]) noexcept : cipher(key)
	{
		for (::std::size_t i{}; i != 16; ++i)
		{
			counter[i] = initial[i];
		}
	}

	aes_ctr(aes_ctr const &) = delete;
	aes_ctr &operator=(aes_ctr const &) = delete;

	constexpr aes_ctr(aes_ctr &&other) noexcept
		: cipher(::std::move(other.cipher)), offset(other.offset), exhausted(other.exhausted)
	{
		for (unsigned i{}; i != 16; ++i)
		{
			counter[i] = other.counter[i];
			tail[i] = other.tail[i];
		}
		other.clear_stream();
	}

	constexpr aes_ctr &operator=(aes_ctr &&other) noexcept
	{
		if (this != __builtin_addressof(other))
		{
			::std::destroy_at(this);
			::std::construct_at(this, ::std::move(other));
		}
		return *this;
	}

	constexpr ~aes_ctr()
	{
		clear_stream();
	}

	friend constexpr ::std::true_type transcode_sensitive_define(io_type_t<aes_ctr>) noexcept
	{
		return {};
	}

	friend constexpr transcode_buffer_sizes transcode_preferred_buffer_sizes_define(transcode_reserve_t<aes_ctr>) noexcept
	{
		constexpr ::std::size_t bytes{SIZE_MAX <= UINT_LEAST16_MAX ? 128u : 4096u};
		return {bytes, bytes};
	}

	/**
	 * @brief XORs source bytes with successive counter blocks, accepting identical input and output.
	 * @details Independent counters are encrypted together to expose independent AES round chains. A short
	 * final block and a subsequent call consume exactly the same keystream as a single contiguous call.
	 */
	constexpr void transform(::std::byte const *src, ::std::size_t size, ::std::byte *dest)
	{
		check_capacity(size);
		while (offset != 16 && size)
		{
			*dest++ = *src++ ^ tail[offset++];
			--size;
		}
		if (size >= 256)
		{
			auto copied{cipher.transform_ctr_bulk(counter, src, dest, size)};
			src += copied;
			dest += copied;
			size -= copied;
		}
		while (size >= 256)
		{
			bulk<16>(src, dest);
			src += 256;
			dest += 256;
			size -= 256;
		}
		while (size >= 64)
		{
			bulk<4>(src, dest);
			src += 64;
			dest += 64;
			size -= 64;
		}
		while (size)
		{
			// Each residual block starts at the current counter, including an exact 16-byte tail.
			cipher.encrypt(counter, 1, tail);
			advance();
			auto const n{size < 16 ? size : 16};
			for (::std::size_t i{}; i != n; ++i)
			{
				dest[i] = src[i] ^ tail[i];
			}
			offset = n;
			src += n;
			dest += n;
			size -= n;
		}
	}

	/** @brief Stateless random-access CTR block transform/keystream generator at `initial_counter + block_idx` (`0` shared state!). */
	constexpr bool is_block_aligned() const noexcept
	{
		return offset == 16u && !exhausted;
	}

	constexpr void advance_blocks_after_parallel(::std::uint_least64_t n_blocks)
	{
		if (n_blocks == 0u)
		{
			return;
		}
		check_capacity(static_cast<::std::size_t>(n_blocks * 16u));
		::std::uint_least64_t carry{n_blocks};
		for (unsigned i{16u}; i != 0u && carry != 0u; --i)
		{
			unsigned const sum{::std::to_integer<unsigned>(counter[i - 1u]) + static_cast<unsigned>(carry & 0xFFu)};
			counter[i - 1u] = static_cast<::std::byte>(sum & 0xFFu);
			carry = (carry >> 8u) + (sum >> 8u);
		}
		if (carry != 0u)
		{
			exhausted = true;
		}
	}

	constexpr ::std::byte *transform_at_block(
		::std::uint_least64_t block_idx, ::std::byte const *src, ::std::size_t size, ::std::byte *dest) const noexcept
	{
		if (size == 0u)
		{
			return dest;
		}
		::std::byte ctr[16];
		for (::std::size_t i{}; i != 16u; ++i)
		{
			ctr[i] = counter[i];
		}
		::std::uint_least64_t carry{block_idx};
		for (unsigned i{16u}; i != 0u && carry != 0u; --i)
		{
			unsigned const sum{::std::to_integer<unsigned>(ctr[i - 1u]) + static_cast<unsigned>(carry & 0xFFu)};
			ctr[i - 1u] = static_cast<::std::byte>(sum & 0xFFu);
			carry = (carry >> 8u) + (sum >> 8u);
		}
		auto step_ctr = [&]() constexpr noexcept {
			for (::std::size_t i{16u}; i != 0u; --i)
			{
				auto &d{ctr[i - 1u]};
				d = static_cast<::std::byte>((::std::to_integer<unsigned>(d) + 1u) & 255u);
				if (d != ::std::byte{})
				{
					return;
				}
			}
		};
		if (src != nullptr && size >= 256u)
		{
			::std::size_t const copied{cipher.transform_ctr_bulk(ctr, src, dest, size)};
			src += copied;
			dest += copied;
			size -= copied;
		}
		while (size >= 64u)
		{
			::std::byte stream[64];
			for (::std::size_t b{}; b != 4u; ++b)
			{
				for (::std::size_t i{}; i != 16u; ++i)
				{
					stream[16u * b + i] = ctr[i];
				}
				step_ctr();
			}
			cipher.encrypt(stream, 4u, stream);
			if (src != nullptr)
			{
				for (::std::size_t i{}; i != 64u; ++i)
				{
					dest[i] = src[i] ^ stream[i];
				}
				src += 64u;
			}
			else
			{
				for (::std::size_t i{}; i != 64u; ++i)
				{
					dest[i] = stream[i];
				}
			}
			dest += 64u;
			size -= 64u;
		}
		while (size != 0u)
		{
			::std::byte blk[16];
			cipher.encrypt(ctr, 1u, blk);
			step_ctr();
			::std::size_t const n{size < 16u ? size : 16u};
			if (src != nullptr)
			{
				for (::std::size_t i{}; i != n; ++i)
				{
					dest[i] = src[i] ^ blk[i];
				}
				src += n;
			}
			else
			{
				for (::std::size_t i{}; i != n; ++i)
				{
					dest[i] = blk[i];
				}
			}
			dest += n;
			size -= n;
		}
		return dest;
	}
};

/** @brief Advertises progress with a single writable byte and no terminal expansion. */
template <::std::size_t N>
inline constexpr ::std::size_t transcode_min_output_size_define(::fast_io::transcode_reserve_t<aes_ctr<N>>,
																::fast_io::transcode_phase) noexcept
{
	return 1;
}

/** @brief Processes the common prefix of two bounded byte ranges and preserves remaining counter state. */
template <::std::size_t N>
inline constexpr ::fast_io::basic_transcode_process_result<::std::byte, ::std::byte>
transcode_process_define(aes_ctr<N> &ctx, ::std::byte const *first, ::std::byte const *last,
						 ::std::byte *out, ::std::byte *end)
{
	auto const available{end - out}, requested{last - first};
	auto const n{available < requested ? available : requested};
	ctx.transform(first, static_cast<::std::size_t>(n), out);
	return {first + n, out + n, n == requested ? ::fast_io::transcode_step_status::need_input : ::fast_io::transcode_step_status::need_output};
}

/** @brief Completes a CTR message immediately. Counter mode emits no padding or trailer. */
template <::std::size_t N>
inline constexpr ::fast_io::basic_transcode_drain_result<::std::byte>
transcode_finish_define(aes_ctr<N> &, ::std::byte *out, ::std::byte *) noexcept
{
	return {out, ::fast_io::transcode_drain_status::complete};
}

template <::std::size_t N>
inline constexpr ::fast_io::transcode_block_ratio
	transcode_region_block_sizes_define(::fast_io::io_reserve_type_t<char, aes_ctr<N>>) noexcept
{
	return {16u, 16u};
}

template <::std::size_t N>
inline constexpr bool transcode_block_aligned_define(aes_ctr<N> const &ctx) noexcept
{
	return ctx.is_block_aligned();
}

template <::std::size_t N>
inline constexpr void transcode_advance_blocks_define(aes_ctr<N> &ctx, ::std::uint_least64_t n_blocks)
{
	ctx.advance_blocks_after_parallel(n_blocks);
}

template <::std::size_t N>
inline constexpr ::std::byte *transcode_at_block_define(
	aes_ctr<N> const &ctx, ::std::uint_least64_t block_idx,
	::std::byte const *from_first, ::std::byte const *from_last,
	::std::byte *to_first, ::std::byte *) noexcept
{
	return ctx.transform_at_block(
		block_idx, from_first, static_cast<::std::size_t>(from_last - from_first), to_first);
}

} // namespace fast_io::transcoders

namespace fast_io
{

/** @brief Seekable Region & Positioned AES-CTR keystream source (`mnp::aes_ctr_stream`) understood by `fast_io::io`! */
template <::std::size_t KeyBytes>
struct basic_aes_ctr_stream_source
{
	::fast_io::aes_ctx<KeyBytes> const *cipher_ptr{};
	::std::byte nonce[16]{};
	::std::size_t total_bytes{};
	::std::uint_least64_t base_offset{};

	template <::fast_io::region_coordinate Pos>
	[[nodiscard]] inline constexpr basic_aes_ctr_stream_source
	subregion(Pos pos, ::std::size_t len) const FAST_IO_HERBCEPTIONS_THROWS
	{
		::std::size_t const off{::fast_io::details::resolve_region_offset(total_bytes, pos)};
		if (!::fast_io::details::region_range_valid(total_bytes, off, len)) [[unlikely]]
		{
			::fast_io::details::raise_region_overflow();
		}
		auto res{*this};
		res.total_bytes = len;
		res.base_offset += static_cast<::std::uint_least64_t>(off);
		return res;
	}

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_aes_ctr_stream_source subregion(Off, Anchor, ::std::size_t) const
		FAST_IO_DELETED_REASON("basic_aes_ctr_stream_source::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <::fast_io::io_offset_value Off, ::fast_io::loose_seekdir_anchor_arg Anchor>
	inline constexpr basic_aes_ctr_stream_source subregion(Off, ::std::size_t, Anchor) const
		FAST_IO_DELETED_REASON("basic_aes_ctr_stream_source::subregion() forbids two-argument (offset, seekdir) positioning; pass fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir).");

	template <typename BadPos>
		requires(!::fast_io::region_coordinate<BadPos>)
	inline constexpr basic_aes_ctr_stream_source subregion(BadPos, ::std::size_t) const
		FAST_IO_DELETED_REASON("basic_aes_ctr_stream_source::subregion() requires a single-argument region_coordinate (fast_io::mnp::beg(off), fast_io::mnp::end(-off), or fast_io::fpos(off, sdir)).");
};

namespace details
{

template <::std::size_t KeyBytes>
struct nonmutating_stream_offset_traits<::fast_io::basic_aes_ctr_stream_source<KeyBytes>>
{
	static inline constexpr bool available = true;

	[[nodiscard]] static inline constexpr bool
	try_query_cur_bytes(::fast_io::basic_aes_ctr_stream_source<KeyBytes> const &, ::fast_io::intfpos_t &) noexcept
	{
		return false;
	}

	[[nodiscard]] static inline constexpr bool
	try_query_end_bytes(::fast_io::basic_aes_ctr_stream_source<KeyBytes> const &s,
						::fast_io::intfpos_t &out) FAST_IO_HERBCEPTIONS_THROWS
	{
		out = ::fast_io::details::resolve_positioned_beg_raw(s.total_bytes);
		return true;
	}
};

} // namespace details

template <::std::size_t KeyBytes>
[[nodiscard]] inline constexpr ::std::size_t
region_sequence_size_define(basic_aes_ctr_stream_source<KeyBytes> const &s) noexcept
{
	return s.total_bytes;
}

template <::std::size_t KeyBytes>
inline constexpr void region_sequence_read_at_define(
	basic_aes_ctr_stream_source<KeyBytes> const &s, ::std::uint_least64_t byte_offset,
	::std::byte *first, ::std::byte *last) noexcept
{
	if (first == last || s.cipher_ptr == nullptr)
	{
		return;
	}
	::std::size_t rem{static_cast<::std::size_t>(last - first)};
	::std::uint_least64_t blk_idx{(s.base_offset + byte_offset) >> 4u};
	::std::size_t const blk_rem{static_cast<::std::size_t>((s.base_offset + byte_offset) & 15u)};
	auto gen_block = [&](::std::uint_least64_t idx, ::std::byte(&out16)[16]) noexcept {
		for (::std::size_t i{}; i != 16u; ++i)
		{
			out16[i] = s.nonce[i];
		}
		::std::uint_least64_t c{idx};
		for (unsigned i{16u}; i != 0u && c != 0u; --i)
		{
			unsigned const sum{::std::to_integer<unsigned>(out16[i - 1u]) + static_cast<unsigned>(c & 0xFFu)};
			out16[i - 1u] = static_cast<::std::byte>(sum & 0xFFu);
			c = (c >> 8u) + (sum >> 8u);
		}
		s.cipher_ptr->encrypt(out16, 1u, out16);
	};
	if (blk_rem != 0u)
	{
		::std::byte head_blk[16];
		gen_block(blk_idx++, head_blk);
		::std::size_t const take{(16u - blk_rem) < rem ? (16u - blk_rem) : rem};
		for (::std::size_t i{}; i != take; ++i)
		{
			first[i] = head_blk[blk_rem + i];
		}
		first += take;
		rem -= take;
	}
	while (rem >= 64u)
	{
		::std::byte stream64[64];
		for (unsigned b{}; b != 4u; ++b)
		{
			for (::std::size_t i{}; i != 16u; ++i)
			{
				stream64[16u * b + i] = s.nonce[i];
			}
			::std::uint_least64_t c{blk_idx + b};
			for (unsigned i{16u}; i != 0u && c != 0u; --i)
			{
				unsigned const sum{::std::to_integer<unsigned>(stream64[16u * b + i - 1u]) + static_cast<unsigned>(c & 0xFFu)};
				stream64[16u * b + i - 1u] = static_cast<::std::byte>(sum & 0xFFu);
				c = (c >> 8u) + (sum >> 8u);
			}
		}
		s.cipher_ptr->encrypt(stream64, 4u, first);
		blk_idx += 4u;
		first += 64u;
		rem -= 64u;
	}
	while (rem != 0u)
	{
		::std::byte tail_blk[16];
		gen_block(blk_idx++, tail_blk);
		::std::size_t const take{rem < 16u ? rem : 16u};
		for (::std::size_t i{}; i != take; ++i)
		{
			first[i] = tail_blk[i];
		}
		first += take;
		rem -= take;
	}
}

template <::std::size_t KeyBytes>
[[nodiscard]] inline constexpr ::std::size_t
region_size_define(basic_aes_ctr_stream_source<KeyBytes> const &s) noexcept
{
	return s.total_bytes;
}

#if defined(__HERBCEPTIONS__)
#define FAST_IO_DETAIL_AES_CTR_HERB_THROWS throws
#else
#define FAST_IO_DETAIL_AES_CTR_HERB_THROWS
#endif

template <::std::size_t KeyBytes>
[[nodiscard]] inline constexpr basic_aes_ctr_stream_source<KeyBytes>
region_subregion_define(basic_aes_ctr_stream_source<KeyBytes> const &s, ::fast_io::intfpos_t off,
						::fast_io::seekdir sdir, ::std::size_t len) FAST_IO_DETAIL_AES_CTR_HERB_THROWS
{
	::std::size_t const offset{::fast_io::details::resolve_region_raw_offset(s.total_bytes, off, sdir)};
	if (!::fast_io::details::region_range_valid(s.total_bytes, offset, len)) [[unlikely]]
	{
		::fast_io::details::raise_region_overflow();
	}
	auto res{s};
	res.total_bytes = len;
	res.base_offset += static_cast<::std::uint_least64_t>(offset);
	return res;
}

template <::std::size_t KeyBytes>
[[nodiscard]] inline constexpr ::std::byte *
region_read_some_bytes_define(basic_aes_ctr_stream_source<KeyBytes> const &s, ::fast_io::intfpos_t off,
							  ::fast_io::seekdir sdir, ::std::byte *first,
							  ::std::byte *last) FAST_IO_DETAIL_AES_CTR_HERB_THROWS
{
	::std::size_t const offset{::fast_io::details::resolve_region_raw_offset(s.total_bytes, off, sdir)};
	::std::size_t const req{static_cast<::std::size_t>(last - first)};
	::std::size_t const avail{s.total_bytes - offset};
	::std::size_t const n{req < avail ? req : avail};
	if (n != 0u && s.cipher_ptr != nullptr)
	{
		region_sequence_read_at_define(s, static_cast<::std::uint_least64_t>(offset), first, first + n);
	}
	return first + (s.cipher_ptr != nullptr ? n : 0u);
}

#undef FAST_IO_DETAIL_AES_CTR_HERB_THROWS

template <::std::size_t KeyBytes>
[[nodiscard]] inline constexpr ::std::byte *
pread_some_bytes_underflow_define(basic_aes_ctr_stream_source<KeyBytes> const &s, ::std::byte *first,
								  ::std::byte *last, ::fast_io::intfpos_t off,
								  ::fast_io::seekdir sdir) FAST_IO_HERBCEPTIONS_THROWS
{
	if (sdir == ::fast_io::seekdir::end)
	{
		off = ::fast_io::details::checked_positioned_add_delta(
			::fast_io::details::resolve_positioned_beg_raw(s.total_bytes), off);
		if (off < 0) [[unlikely]]
		{
			::fast_io::details::raise_region_invalid();
		}
	}
	else if (sdir == ::fast_io::seekdir::beg)
	{
		if (off < 0) [[unlikely]]
		{
			::fast_io::details::raise_region_invalid();
		}
	}
	else
	{
		::fast_io::details::raise_region_invalid();
	}
	if (s.cipher_ptr == nullptr)
	{
		return first;
	}
	::std::uint_least64_t const uoff{static_cast<::std::uint_least64_t>(off)};
	if (uoff >= s.total_bytes)
	{
		return first;
	}
	::std::size_t const req{static_cast<::std::size_t>(last - first)};
	::std::size_t const avail{s.total_bytes - static_cast<::std::size_t>(uoff)};
	::std::size_t const n{req < avail ? req : avail};
	if (n != 0u)
	{
		region_sequence_read_at_define(s, uoff, first, first + n);
	}
	return first + n;
}

namespace manipulators
{
template <::std::size_t KeyBytes>
[[nodiscard]] inline constexpr basic_aes_ctr_stream_source<KeyBytes>
aes_ctr_stream(::fast_io::aes_ctx<KeyBytes> const &cipher, ::std::byte const (&nonce)[16], ::std::size_t total_bytes) noexcept
{
	basic_aes_ctr_stream_source<KeyBytes> res{__builtin_addressof(cipher), {}, total_bytes};
	for (::std::size_t i{}; i != 16u; ++i)
	{
		res.nonce[i] = nonce[i];
	}
	return res;
}
} // namespace manipulators

} // namespace fast_io
