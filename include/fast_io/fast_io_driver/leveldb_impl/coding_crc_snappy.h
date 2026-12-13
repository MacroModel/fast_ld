#pragma once

namespace fast_io::leveldb
{

// ============================================================================
// 1. Little-Endian Fixed & Varint Binary Coding
// ============================================================================

inline constexpr void EncodeFixed32(char *dst, ::std::uint_least32_t value) noexcept
{
	::fast_io::details::store_le<::std::uint_least32_t>(dst, value);
}

inline constexpr void EncodeFixed64(char *dst, ::std::uint_least64_t value) noexcept
{
	::fast_io::details::store_le<::std::uint_least64_t>(dst, value);
}

[[nodiscard]] inline constexpr ::std::uint_least32_t DecodeFixed32(char const *ptr) noexcept
{
	return ::fast_io::details::load_le<::std::uint_least32_t>(ptr);
}

[[nodiscard]] inline constexpr ::std::uint_least64_t DecodeFixed64(char const *ptr) noexcept
{
	return ::fast_io::details::load_le<::std::uint_least64_t>(ptr);
}

inline constexpr char *EncodeVarint32(char *dst, ::std::uint_least32_t v) noexcept
{
	auto *ptr{reinterpret_cast<unsigned char *>(dst)};
	static constexpr unsigned b{128u};
	if (v < (1u << 7u))
	{
		*(ptr++) = static_cast<unsigned char>(v);
	}
	else if (v < (1u << 14u))
	{
		*(ptr++) = static_cast<unsigned char>(v | b);
		*(ptr++) = static_cast<unsigned char>(v >> 7u);
	}
	else if (v < (1u << 21u))
	{
		*(ptr++) = static_cast<unsigned char>(v | b);
		*(ptr++) = static_cast<unsigned char>((v >> 7u) | b);
		*(ptr++) = static_cast<unsigned char>(v >> 14u);
	}
	else if (v < (1u << 28u))
	{
		*(ptr++) = static_cast<unsigned char>(v | b);
		*(ptr++) = static_cast<unsigned char>((v >> 7u) | b);
		*(ptr++) = static_cast<unsigned char>((v >> 14u) | b);
		*(ptr++) = static_cast<unsigned char>(v >> 21u);
	}
	else
	{
		*(ptr++) = static_cast<unsigned char>(v | b);
		*(ptr++) = static_cast<unsigned char>((v >> 7u) | b);
		*(ptr++) = static_cast<unsigned char>((v >> 14u) | b);
		*(ptr++) = static_cast<unsigned char>((v >> 21u) | b);
		*(ptr++) = static_cast<unsigned char>(v >> 28u);
	}
	return reinterpret_cast<char *>(ptr);
}

inline constexpr char *EncodeVarint64(char *dst, ::std::uint_least64_t v) noexcept
{
	static constexpr unsigned b{128u};
	auto *ptr{reinterpret_cast<unsigned char *>(dst)};
	while (v >= b)
	{
		*(ptr++) = static_cast<unsigned char>(v | b);
		v >>= 7u;
	}
	*(ptr++) = static_cast<unsigned char>(v);
	return reinterpret_cast<char *>(ptr);
}

[[nodiscard]] inline constexpr int VarintLength(::std::uint_least64_t v) noexcept
{
	int len{1};
	while (v >= 128u)
	{
		v >>= 7u;
		++len;
	}
	return len;
}

template <typename StrLike>
inline void PutFixed32(StrLike *dst, ::std::uint_least32_t value)
{
	char buf[4];
	EncodeFixed32(buf, value);
	dst->append(buf, 4u);
}

template <typename StrLike>
inline void PutFixed64(StrLike *dst, ::std::uint_least64_t value)
{
	char buf[8];
	EncodeFixed64(buf, value);
	dst->append(buf, 8u);
}

template <typename StrLike>
inline void PutVarint32(StrLike *dst, ::std::uint_least32_t v)
{
	char buf[5];
	char *end{EncodeVarint32(buf, v)};
	dst->append(buf, static_cast<::std::size_t>(end - buf));
}

template <typename StrLike>
inline void PutVarint64(StrLike *dst, ::std::uint_least64_t v)
{
	char buf[10];
	char *end{EncodeVarint64(buf, v)};
	dst->append(buf, static_cast<::std::size_t>(end - buf));
}

template <typename StrLike>
inline void PutLengthPrefixedSlice(StrLike *dst, Slice const &value)
{
	PutVarint32(dst, static_cast<::std::uint_least32_t>(value.size()));
	if (!value.empty())
	{
		dst->append(value.data(), value.size());
	}
}

[[nodiscard]] inline constexpr char const *GetVarint32PtrFallback(
	char const *p, char const *limit, ::std::uint_least32_t *value) noexcept
{
	::std::uint_least32_t result{};
	for (unsigned shift{}; shift <= 28u && p < limit; shift += 7u)
	{
		::std::uint_least32_t const byte{static_cast<unsigned char>(*p)};
		++p;
		if ((byte & 128u) != 0u)
		{
			result |= ((byte & 127u) << shift);
		}
		else
		{
			result |= (byte << shift);
			*value = result;
			return p;
		}
	}
	return nullptr;
}

[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline constexpr char const *GetVarint32Ptr(
	char const *p, char const *limit, ::std::uint_least32_t *value) noexcept
{
	if (p < limit) [[likely]]
	{
		::std::uint_least32_t const result{static_cast<unsigned char>(*p)};
		if ((result & 128u) == 0u) [[likely]]
		{
			*value = result;
			return p + 1;
		}
	}
	return GetVarint32PtrFallback(p, limit, value);
}

[[nodiscard]] inline constexpr char const *GetVarint64Ptr(
	char const *p, char const *limit, ::std::uint_least64_t *value) noexcept
{
	::std::uint_least64_t result{};
	for (unsigned shift{}; shift <= 63u && p < limit; shift += 7u)
	{
		::std::uint_least64_t const byte{static_cast<unsigned char>(*p)};
		++p;
		if ((byte & 128u) != 0u)
		{
			result |= ((byte & 127u) << shift);
		}
		else
		{
			result |= (byte << shift);
			*value = result;
			return p;
		}
	}
	return nullptr;
}

[[nodiscard]] inline constexpr bool GetVarint32(Slice *input, ::std::uint_least32_t *value) noexcept
{
	char const *p{input->data()};
	char const *limit{p + input->size()};
	char const *q{GetVarint32Ptr(p, limit, value)};
	if (q == nullptr)
	{
		return false;
	}
	*input = Slice{q, static_cast<::std::size_t>(limit - q)};
	return true;
}

[[nodiscard]] inline constexpr bool GetVarint64(Slice *input, ::std::uint_least64_t *value) noexcept
{
	char const *p{input->data()};
	char const *limit{p + input->size()};
	char const *q{GetVarint64Ptr(p, limit, value)};
	if (q == nullptr)
	{
		return false;
	}
	*input = Slice{q, static_cast<::std::size_t>(limit - q)};
	return true;
}

[[nodiscard]] inline constexpr bool GetLengthPrefixedSlice(Slice *input, Slice *result) noexcept
{
	::std::uint_least32_t len{};
	if (GetVarint32(input, &len) && input->size() >= len)
	{
		*result = Slice{input->data(), static_cast<::std::size_t>(len)};
		input->remove_prefix(static_cast<::std::size_t>(len));
		return true;
	}
	return false;
}

// ============================================================================
// 2. Multi-ISA Hardware CRC32C & LevelDB Murmur-like Hash
// ============================================================================

namespace crc32c
{

inline constexpr ::std::uint_least32_t kMaskDelta{0xa282ead8u};

[[nodiscard]] inline constexpr ::std::uint_least32_t Extend(
	::std::uint_least32_t init_crc, char const *data, ::std::size_t n) noexcept
{
	return ::fast_io::details::crc32_kernels::crc32_extend<::fast_io::details::crc32_option::crc32c>(init_crc, data, n);
}

[[nodiscard]] inline constexpr ::std::uint_least32_t Value(char const *data, ::std::size_t n) noexcept
{
	return Extend(0u, data, n);
}

[[nodiscard]] inline constexpr ::std::uint_least32_t Mask(::std::uint_least32_t crc) noexcept
{
	return ((crc >> 15u) | (crc << 17u)) + kMaskDelta;
}

[[nodiscard]] inline constexpr ::std::uint_least32_t Unmask(::std::uint_least32_t masked_crc) noexcept
{
	::std::uint_least32_t const rot{masked_crc - kMaskDelta};
	return (rot >> 17u) | (rot << 15u);
}

} // namespace crc32c

/** @brief Exact LevelDB Murmur-style hash (`0xc6a4a793`), bit-identical for Bloom filter wire compatibility. */
[[nodiscard]] inline constexpr ::std::uint_least32_t Hash(
	char const *data, ::std::size_t n, ::std::uint_least32_t seed) noexcept
{
	constexpr ::std::uint_least32_t m{0xc6a4a793u};
	constexpr unsigned r{24u};
	char const *limit{data + n};
	::std::uint_least32_t h{seed ^ (static_cast<::std::uint_least32_t>(n) * m)};

	while (static_cast<::std::size_t>(limit - data) >= 4u)
	{
		::std::uint_least32_t const w{DecodeFixed32(data)};
		data += 4;
		h += w;
		h *= m;
		h ^= (h >> 16u);
	}

	switch (limit - data)
	{
	case 3:
		h += static_cast<::std::uint_least32_t>(static_cast<unsigned char>(data[2])) << 16u;
		[[fallthrough]];
	case 2:
		h += static_cast<::std::uint_least32_t>(static_cast<unsigned char>(data[1])) << 8u;
		[[fallthrough]];
	case 1:
		h += static_cast<::std::uint_least32_t>(static_cast<unsigned char>(data[0]));
		h *= m;
		h ^= (h >> r);
		break;
	default:
		break;
	}
	return h;
}

// ============================================================================
// 3. Pure Header-Only Wire-Compatible Snappy Block Compressor & Decompressor
// ============================================================================

namespace snappy_impl
{

[[nodiscard]] inline constexpr ::std::size_t max_compressed_length(::std::size_t source_bytes) noexcept
{
	return 32u + source_bytes + source_bytes / 6u;
}

[[nodiscard]] inline constexpr bool get_uncompressed_length(
	char const *compressed, ::std::size_t n, ::std::size_t *result) noexcept
{
	::std::uint_least32_t v{};
	char const *p{GetVarint32Ptr(compressed, compressed + n, &v)};
	if (p == nullptr)
	{
		return false;
	}
	*result = static_cast<::std::size_t>(v);
	return true;
}

inline char *emit_literal(char *op, char const *literal, ::std::size_t len, bool allow_fast_path) noexcept
{
	::std::size_t const n{len - 1u};
	if (n < 60u)
	{
		*op++ = static_cast<char>(static_cast<unsigned char>(n << 2u));
		if (allow_fast_path && len <= 16u)
		{
			__builtin_memcpy(op, literal, 16u);
			return op + len;
		}
	}
	else
	{
		char *base{op};
		++op;
		unsigned count{};
		::std::size_t tmp{n};
		while (tmp > 0u)
		{
			*op++ = static_cast<char>(static_cast<unsigned char>(tmp & 0xffu));
			tmp >>= 8u;
			++count;
		}
		*base = static_cast<char>(static_cast<unsigned char>((59u + count) << 2u));
	}
	__builtin_memcpy(op, literal, len);
	return op + len;
}

inline char *emit_copy_less_than64(char *op, ::std::size_t offset, ::std::size_t len) noexcept
{
	if (len < 12u && offset < 2048u)
	{
		::std::size_t const len_minus_4{len - 4u};
		*op++ = static_cast<char>(static_cast<unsigned char>(1u | (len_minus_4 << 2u) | ((offset >> 8u) << 5u)));
		*op++ = static_cast<char>(static_cast<unsigned char>(offset & 0xffu));
	}
	else
	{
		*op++ = static_cast<char>(static_cast<unsigned char>(2u | ((len - 1u) << 2u)));
		EncodeFixed32(op, static_cast<::std::uint_least32_t>(offset)); // low 16 bits
		op += 2;
	}
	return op;
}

inline char *emit_copy(char *op, ::std::size_t offset, ::std::size_t len) noexcept
{
	while (len >= 68u)
	{
		op = emit_copy_less_than64(op, offset, 64u);
		len -= 64u;
	}
	if (len > 64u)
	{
		op = emit_copy_less_than64(op, offset, 60u);
		len -= 60u;
	}
	return emit_copy_less_than64(op, offset, len);
}

[[nodiscard]] inline ::std::uint_least32_t hash_bytes(::std::uint_least32_t bytes, unsigned shift) noexcept
{
	constexpr ::std::uint_least32_t kmul{0x1e35a7bdu};
	return (bytes * kmul) >> shift;
}

inline char *compress_fragment(
	char const *base_ip, ::std::size_t input_size, char *op, ::std::uint_least16_t *table, unsigned table_bits) noexcept
{
	constexpr ::std::size_t kInputMarginBytes{15u};
	unsigned const shift{32u - table_bits};
	char const *ip_end{base_ip + input_size};
	char const *ip{base_ip};

	if (input_size >= kInputMarginBytes)
	{
		char const *ip_limit{base_ip + input_size - kInputMarginBytes};
		char const *next_emit{ip};
		++ip;
		::std::uint_least32_t next_hash{hash_bytes(DecodeFixed32(ip), shift)};

		for (;;)
		{
			::std::uint_least32_t skip{32u};
			char const *next_ip{ip};
			char const *candidate{};
			do
			{
				ip = next_ip;
				::std::uint_least32_t const h{next_hash};
				::std::uint_least32_t const bytes_between_hash_lookups{skip >> 5u};
				++skip;
				next_ip = ip + bytes_between_hash_lookups;
				if (next_ip > ip_limit)
				{
					goto emit_remainder;
				}
				next_hash = hash_bytes(DecodeFixed32(next_ip), shift);
				candidate = base_ip + table[h];
				table[h] = static_cast<::std::uint_least16_t>(ip - base_ip);
			} while (DecodeFixed32(ip) != DecodeFixed32(candidate));

			op = emit_literal(op, next_emit, static_cast<::std::size_t>(ip - next_emit), true);

			char const *insert_tail{};
			do
			{
				char const *base{ip};
				::std::size_t const matched{
					4u + details::shared_prefix_length(
							 ip + 4, static_cast<::std::size_t>(ip_end - (ip + 4)),
							 candidate + 4, static_cast<::std::size_t>(ip_end - (ip + 4)))};
				ip += matched;
				::std::size_t const offset{static_cast<::std::size_t>(base - candidate)};
				op = emit_copy(op, offset, matched);
				insert_tail = ip - 1;
				next_emit = ip;
				if (ip >= ip_limit)
				{
					goto emit_remainder;
				}
				::std::uint_least64_t const input_bytes{DecodeFixed64(insert_tail)};
				::std::uint_least32_t const prev_hash{
					hash_bytes(static_cast<::std::uint_least32_t>(input_bytes), shift)};
				table[prev_hash] = static_cast<::std::uint_least16_t>(ip - base_ip - 1);
				::std::uint_least32_t const cur_hash{
					hash_bytes(static_cast<::std::uint_least32_t>(input_bytes >> 8u), shift)};
				candidate = base_ip + table[cur_hash];
				table[cur_hash] = static_cast<::std::uint_least16_t>(ip - base_ip);
			} while (DecodeFixed32(ip) == DecodeFixed32(candidate));

			next_hash = hash_bytes(DecodeFixed32(ip + 1), shift);
			++ip;
		}

	emit_remainder:
		if (next_emit < ip_end)
		{
			op = emit_literal(op, next_emit, static_cast<::std::size_t>(ip_end - next_emit), false);
		}
		return op;
	}

	if (input_size > 0u)
	{
		op = emit_literal(op, base_ip, input_size, false);
	}
	return op;
}

template <typename StrLike>
inline void compress(char const *input, ::std::size_t length, StrLike *compressed)
{
	compressed->resize(max_compressed_length(length));
	char *op{compressed->data()};
	op = EncodeVarint32(op, static_cast<::std::uint_least32_t>(length));

	static constexpr ::std::size_t kBlockLog{16u};
	static constexpr ::std::size_t kBlockBytes{1u << kBlockLog};
	static constexpr unsigned kMaxHashTableBits{14u};
	::std::uint_least16_t table[1u << kMaxHashTableBits];

	while (length > 0u)
	{
		::std::size_t const fragment_size{length < kBlockBytes ? length : kBlockBytes};
		unsigned table_bits{8u};
		while ((1u << table_bits) < fragment_size && table_bits < kMaxHashTableBits)
		{
			++table_bits;
		}
		__builtin_memset(table, 0, (static_cast<::std::size_t>(1u) << table_bits) * sizeof(::std::uint_least16_t));
		op = compress_fragment(input, fragment_size, op, table, table_bits);
		input += fragment_size;
		length -= fragment_size;
	}
	compressed->resize(static_cast<::std::size_t>(op - compressed->data()));
}

[[nodiscard]] inline bool uncompress_to_buffer(
	char const *compressed, ::std::size_t n, char *uncompressed_out, ::std::size_t expected_len) noexcept
{
	::std::uint_least32_t ulen32{};
	char const *ip{GetVarint32Ptr(compressed, compressed + n, &ulen32)};
	if (ip == nullptr || static_cast<::std::size_t>(ulen32) != expected_len)
	{
		return false;
	}
	char const *const ip_end{compressed + n};
	char *op{uncompressed_out};
	char *const op_end{uncompressed_out + expected_len};

	while (ip < ip_end)
	{
		unsigned const tag{static_cast<unsigned char>(*ip++)};
		unsigned const tag_type{tag & 3u};
		if (tag_type == 0u)
		{
			::std::size_t len{(tag >> 2u) + 1u};
			if (len > 60u)
			{
				::std::size_t const extra_bytes{len - 60u};
				if (static_cast<::std::size_t>(ip_end - ip) < extra_bytes)
				{
					return false;
				}
				::std::size_t extra_val{};
				for (::std::size_t b{}; b != extra_bytes; ++b)
				{
					extra_val |= static_cast<::std::size_t>(static_cast<unsigned char>(ip[b])) << (8u * b);
				}
				ip += extra_bytes;
				len = extra_val + 1u;
			}
			if (static_cast<::std::size_t>(ip_end - ip) < len || static_cast<::std::size_t>(op_end - op) < len)
			{
				return false;
			}
			__builtin_memcpy(op, ip, len);
			ip += len;
			op += len;
		}
		else
		{
			::std::size_t len{};
			::std::size_t offset{};
			if (tag_type == 1u)
			{
				if (ip >= ip_end)
				{
					return false;
				}
				len = ((tag >> 2u) & 7u) + 4u;
				offset = ((tag >> 5u) << 8u) | static_cast<::std::size_t>(static_cast<unsigned char>(*ip++));
			}
			else if (tag_type == 2u)
			{
				if (static_cast<::std::size_t>(ip_end - ip) < 2u)
				{
					return false;
				}
				len = (tag >> 2u) + 1u;
				offset = static_cast<::std::size_t>(static_cast<unsigned char>(ip[0])) |
						 (static_cast<::std::size_t>(static_cast<unsigned char>(ip[1])) << 8u);
				ip += 2;
			}
			else
			{
				if (static_cast<::std::size_t>(ip_end - ip) < 4u)
				{
					return false;
				}
				len = (tag >> 2u) + 1u;
				offset = static_cast<::std::size_t>(DecodeFixed32(ip));
				ip += 4;
			}
			::std::size_t const produced{static_cast<::std::size_t>(op - uncompressed_out)};
			if (offset == 0u || offset > produced || static_cast<::std::size_t>(op_end - op) < len)
			{
				return false;
			}
			char const *src{op - offset};
			if (offset >= len)
			{
				__builtin_memcpy(op, src, len);
				op += len;
			}
			else if (offset >= 8u && static_cast<::std::size_t>(op_end - op) >= len + 8u)
			{
				char *const copy_end{op + len};
				while (op < copy_end)
				{
					__builtin_memcpy(op, src, 8u);
					op += 8;
					src += 8;
				}
				op = copy_end;
			}
			else
			{
				for (::std::size_t i{}; i != len; ++i)
				{
					op[i] = src[i];
				}
				op += len;
			}
		}
	}
	return op == op_end;
}

} // namespace snappy_impl

} // namespace fast_io::leveldb
