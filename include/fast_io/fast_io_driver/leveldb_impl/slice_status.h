#pragma once

namespace fast_io::leveldb
{

inline constexpr int kMajorVersion{1};
inline constexpr int kMinorVersion{23};

[[nodiscard]] inline constexpr int major_version() noexcept
{
	return kMajorVersion;
}

[[nodiscard]] inline constexpr int minor_version() noexcept
{
	return kMinorVersion;
}

namespace details
{

[[nodiscard]] inline constexpr ::std::size_t cstr_len(char const *s) noexcept
{
	if (s == nullptr) [[unlikely]]
	{
		return 0u;
	}
#if FAST_IO_HAS_BUILTIN(__builtin_strlen)
	return __builtin_strlen(s);
#else
	::std::size_t n{};
	while (s[n] != '\0')
	{
		++n;
	}
	return n;
#endif
}

[[nodiscard]] inline constexpr int fast_bytewise_compare(
	char const *a, ::std::size_t alen, char const *b, ::std::size_t blen) noexcept
{
	::std::size_t const min_len{alen < blen ? alen : blen};
	if (min_len != 0u)
	{
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != min_len; ++i)
			{
				auto const ua{static_cast<unsigned char>(a[i])};
				auto const ub{static_cast<unsigned char>(b[i])};
				if (ua != ub)
				{
					return ua < ub ? -1 : 1;
				}
			}
		}
		else
		{
			::std::size_t i{};
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
			while (min_len - i >= 8u)
			{
				::std::uint_least64_t wa{};
				::std::uint_least64_t wb{};
				__builtin_memcpy(&wa, a + i, 8u);
				__builtin_memcpy(&wb, b + i, 8u);
				if (wa != wb)
				{
					auto const ba{__builtin_bswap64(wa)};
					auto const bb{__builtin_bswap64(wb)};
					return ba < bb ? -1 : 1;
				}
				i += 8u;
			}
#endif
			if (i < min_len)
			{
				int const r{__builtin_memcmp(a + i, b + i, min_len - i)};
				if (r != 0)
				{
					return r;
				}
			}
		}
	}
	if (alen < blen)
	{
		return -1;
	}
	if (alen > blen)
	{
		return 1;
	}
	return 0;
}

[[nodiscard]] inline ::std::size_t shared_prefix_length(
	char const *a, ::std::size_t alen, char const *b, ::std::size_t blen) noexcept
{
	::std::size_t const min_len{alen < blen ? alen : blen};
	::std::size_t shared{};
#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && (__BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__)
	while (min_len - shared >= 8u)
	{
		::std::uint_least64_t wa{};
		::std::uint_least64_t wb{};
		__builtin_memcpy(&wa, a + shared, 8u);
		__builtin_memcpy(&wb, b + shared, 8u);
		::std::uint_least64_t const diff{wa ^ wb};
		if (diff != 0u)
		{
			return shared + static_cast<::std::size_t>(::std::countr_zero(diff) >> 3u);
		}
		shared += 8u;
	}
#endif
	while (shared < min_len && a[shared] == b[shared])
	{
		++shared;
	}
	return shared;
}

} // namespace details

/** @brief Zero-overhead non-owning byte range fully compatible with `leveldb::Slice` and `fast_io` printing. */
class Slice
{
public:
	constexpr Slice() noexcept : data_(""), size_(0u)
	{
	}

	constexpr Slice(char const *d, ::std::size_t n) noexcept : data_(d != nullptr ? d : ""), size_(n)
	{
	}

	constexpr Slice(char const *s) noexcept : data_(s != nullptr ? s : ""), size_(details::cstr_len(s))
	{
	}

	constexpr Slice(::std::string_view sv) noexcept : data_(sv.data() != nullptr ? sv.data() : ""), size_(sv.size())
	{
	}

	Slice(::std::string const &s) noexcept : data_(s.data()), size_(s.size())
	{
	}

	template <typename Alloc>
	constexpr Slice(::fast_io::containers::basic_string<char, Alloc> const &s) noexcept
		: data_(s.data()), size_(s.size())
	{
	}

	constexpr Slice(::fast_io::containers::basic_string_view<char> sv) noexcept
		: data_(sv.data() != nullptr ? sv.data() : ""), size_(sv.size())
	{
	}

	constexpr Slice(Slice const &) noexcept = default;
	constexpr Slice &operator=(Slice const &) noexcept = default;

	[[nodiscard]] constexpr char const *data() const noexcept
	{
		return data_;
	}

	[[nodiscard]] constexpr ::std::size_t size() const noexcept
	{
		return size_;
	}

	[[nodiscard]] constexpr bool empty() const noexcept
	{
		return size_ == 0u;
	}

	[[nodiscard]] constexpr char const *begin() const noexcept
	{
		return data_;
	}

	[[nodiscard]] constexpr char const *end() const noexcept
	{
		return data_ + size_;
	}

	[[nodiscard]] constexpr char operator[](::std::size_t n) const noexcept
	{
		return data_[n];
	}

	constexpr void clear() noexcept
	{
		data_ = "";
		size_ = 0u;
	}

	constexpr void remove_prefix(::std::size_t n) noexcept
	{
		data_ += n;
		size_ -= n;
	}

	[[nodiscard]] ::std::string ToString() const
	{
		return ::std::string(data_, size_);
	}

	[[nodiscard]] constexpr ::std::string_view as_string_view() const noexcept
	{
		return ::std::string_view(data_, size_);
	}

	[[nodiscard]] constexpr operator ::std::string_view() const noexcept
	{
		return ::std::string_view(data_, size_);
	}

	[[nodiscard]] constexpr int compare(Slice const &b) const noexcept
	{
		return details::fast_bytewise_compare(data_, size_, b.data_, b.size_);
	}

	[[nodiscard]] constexpr bool starts_with(Slice const &x) const noexcept
	{
		if (size_ < x.size_)
		{
			return false;
		}
		if (x.size_ == 0u)
		{
			return true;
		}
		FAST_IO_IF_CONSTEVAL
		{
			for (::std::size_t i{}; i != x.size_; ++i)
			{
				if (data_[i] != x.data_[i])
				{
					return false;
				}
			}
			return true;
		}
		else
		{
			return __builtin_memcmp(data_, x.data_, x.size_) == 0;
		}
	}

private:
	char const *data_;
	::std::size_t size_;
};

[[nodiscard]] inline constexpr bool operator==(Slice const &x, Slice const &y) noexcept
{
	if (x.size() != y.size())
	{
		return false;
	}
	if (x.size() == 0u)
	{
		return true;
	}
	FAST_IO_IF_CONSTEVAL
	{
		for (::std::size_t i{}; i != x.size(); ++i)
		{
			if (x[i] != y[i])
			{
				return false;
			}
		}
		return true;
	}
	else
	{
		return __builtin_memcmp(x.data(), y.data(), x.size()) == 0;
	}
}

[[nodiscard]] inline constexpr bool operator!=(Slice const &x, Slice const &y) noexcept
{
	return !(x == y);
}

[[nodiscard]] inline constexpr ::std::strong_ordering operator<=>(Slice const &x, Slice const &y) noexcept
{
	int const r{x.compare(y)};
	return r < 0 ? ::std::strong_ordering::less : (r > 0 ? ::std::strong_ordering::greater : ::std::strong_ordering::equal);
}

[[nodiscard]] inline constexpr ::fast_io::basic_io_scatter_t<char>
status_io_print_forward(::fast_io::io_alias_type_t<char>, Slice const &s) noexcept
{
	return {s.data(), s.size()};
}

[[nodiscard]] inline constexpr Slice print_alias_define(::fast_io::io_alias_t, Slice const &s) noexcept
{
	return s;
}

enum class status_code : unsigned char
{
	ok = 0,
	not_found = 1,
	corruption = 2,
	not_supported = 3,
	invalid_argument = 4,
	io_error = 5
};

class Status;

/** @brief Exception thrown by `fast_io::leveldb` throwing APIs (no `std::error_code` / `std::system_error`). */
class leveldb_error
{
public:
	status_code code_{status_code::io_error};
	::std::string message_{};

	explicit leveldb_error(status_code c, ::std::string msg = {}) noexcept
		: code_(c), message_(::std::move(msg))
	{
	}

	[[nodiscard]] status_code code() const noexcept
	{
		return code_;
	}

	[[nodiscard]] ::std::string_view message() const noexcept
	{
		return message_;
	}

	[[nodiscard]] char const *what() const noexcept
	{
		return message_.c_str();
	}
};

/** @brief Compact 8-byte `Status` compatible with `leveldb::Status`, backed by `fast_io::native_global_allocator`. */
class Status
{
	using char_alloc = ::fast_io::typed_generic_allocator_adapter<::fast_io::native_global_allocator, char>;

public:
	constexpr Status() noexcept : state_(nullptr)
	{
	}

	~Status() noexcept
	{
		release_state(state_);
	}

	Status(Status const &rhs) noexcept : state_(rhs.state_ == nullptr ? nullptr : copy_state(rhs.state_))
	{
	}

	Status &operator=(Status const &rhs) noexcept
	{
		if (state_ != rhs.state_)
		{
			release_state(state_);
			state_ = (rhs.state_ == nullptr) ? nullptr : copy_state(rhs.state_);
		}
		return *this;
	}

	constexpr Status(Status &&rhs) noexcept : state_(rhs.state_)
	{
		rhs.state_ = nullptr;
	}

	constexpr Status &operator=(Status &&rhs) noexcept
	{
		if (this != __builtin_addressof(rhs))
		{
			char const *tmp{state_};
			state_ = rhs.state_;
			rhs.state_ = tmp;
		}
		return *this;
	}

	[[nodiscard]] static constexpr Status OK() noexcept
	{
		return Status{};
	}

	[[nodiscard]] static Status NotFound(Slice const &msg, Slice const &msg2 = Slice{}) noexcept
	{
		return Status{status_code::not_found, msg, msg2};
	}

	[[nodiscard]] static Status Corruption(Slice const &msg, Slice const &msg2 = Slice{}) noexcept
	{
		return Status{status_code::corruption, msg, msg2};
	}

	[[nodiscard]] static Status NotSupported(Slice const &msg, Slice const &msg2 = Slice{}) noexcept
	{
		return Status{status_code::not_supported, msg, msg2};
	}

	[[nodiscard]] static Status InvalidArgument(Slice const &msg, Slice const &msg2 = Slice{}) noexcept
	{
		return Status{status_code::invalid_argument, msg, msg2};
	}

	[[nodiscard]] static Status IOError(Slice const &msg, Slice const &msg2 = Slice{}) noexcept
	{
		return Status{status_code::io_error, msg, msg2};
	}

	[[nodiscard]] constexpr bool ok() const noexcept
	{
		return state_ == nullptr;
	}

	[[nodiscard]] constexpr bool IsNotFound() const noexcept
	{
		return code() == status_code::not_found;
	}

	[[nodiscard]] constexpr bool IsCorruption() const noexcept
	{
		return code() == status_code::corruption;
	}

	[[nodiscard]] constexpr bool IsIOError() const noexcept
	{
		return code() == status_code::io_error;
	}

	[[nodiscard]] constexpr bool IsNotSupportedError() const noexcept
	{
		return code() == status_code::not_supported;
	}

	[[nodiscard]] constexpr bool IsInvalidArgument() const noexcept
	{
		return code() == status_code::invalid_argument;
	}

	[[nodiscard]] constexpr status_code code() const noexcept
	{
		return state_ == nullptr ? status_code::ok : static_cast<status_code>(static_cast<unsigned char>(state_[4]));
	}

	[[nodiscard]] Slice message_slice() const noexcept
	{
		if (state_ == nullptr)
		{
			return Slice{};
		}
		::std::uint_least32_t const len{::fast_io::details::load_le<::std::uint_least32_t>(state_)};
		return Slice{state_ + 5u, static_cast<::std::size_t>(len)};
	}

	[[nodiscard]] ::std::string ToString() const
	{
		if (state_ == nullptr)
		{
			return "OK";
		}
		char const *prefix{};
		switch (code())
		{
		case status_code::ok:
			return "OK";
		case status_code::not_found:
			prefix = "NotFound: ";
			break;
		case status_code::corruption:
			prefix = "Corruption: ";
			break;
		case status_code::not_supported:
			prefix = "Not implemented: ";
			break;
		case status_code::invalid_argument:
			prefix = "Invalid argument: ";
			break;
		case status_code::io_error:
		default:
			prefix = "IO error: ";
			break;
		}
		Slice const msg{message_slice()};
		::std::string res{prefix};
		res.append(msg.data(), msg.size());
		return res;
	}

	void throw_if_error() const
	{
		if (!ok()) [[unlikely]]
		{
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
			throw leveldb_error{code(), ToString()};
#else
			::fast_io::fast_terminate();
#endif
		}
	}

private:
	Status(status_code c, Slice const &msg, Slice const &msg2) noexcept
	{
		::std::size_t const len1{msg.size()};
		::std::size_t const len2{msg2.size()};
		::std::size_t const size{len1 + (len2 != 0u ? (2u + len2) : 0u)};
		auto const u32_size{static_cast<::std::uint_least32_t>(size)};
		char *result{char_alloc::allocate(static_cast<::std::size_t>(u32_size) + 5u)};
		::fast_io::details::store_le<::std::uint_least32_t>(result, u32_size);
		result[4] = static_cast<char>(static_cast<unsigned char>(c));
		if (len1 != 0u)
		{
			__builtin_memcpy(result + 5u, msg.data(), len1);
		}
		if (len2 != 0u)
		{
			result[5u + len1] = ':';
			result[6u + len1] = ' ';
			__builtin_memcpy(result + 7u + len1, msg2.data(), len2);
		}
		state_ = result;
	}

	[[nodiscard]] static char const *copy_state(char const *s) noexcept
	{
		::std::uint_least32_t const size{::fast_io::details::load_le<::std::uint_least32_t>(s)};
		::std::size_t const total{static_cast<::std::size_t>(size) + 5u};
		char *result{char_alloc::allocate(total)};
		__builtin_memcpy(result, s, total);
		return result;
	}

	static constexpr void release_state(char const *s) noexcept
	{
		if (s != nullptr)
		{
			::std::uint_least32_t const size{::fast_io::details::load_le<::std::uint_least32_t>(s)};
			char_alloc::deallocate_n(const_cast<char *>(s), static_cast<::std::size_t>(size) + 5u);
		}
	}

	char const *state_;
};

template <::fast_io::output_stream output>
	requires(::std::same_as<typename output::char_type, char>)
inline void print_define(::fast_io::io_reserve_type_t<char, Status>, output out, Status const &st)
{
	auto const s{st.ToString()};
	::fast_io::operations::decay::write_all_decay(out, s.data(), s.data() + s.size());
}

} // namespace fast_io::leveldb

namespace fast_io
{

template <>
inline constexpr ::fast_io::basic_io_scatter_t<char>
print_scatter_define(::fast_io::io_reserve_type_t<char, ::fast_io::leveldb::Slice>, ::fast_io::leveldb::Slice s) noexcept
{
	return {s.data(), s.size()};
}

} // namespace fast_io
