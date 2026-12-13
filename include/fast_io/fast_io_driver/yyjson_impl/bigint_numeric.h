#pragma once

namespace fast_io::yyjson
{

/// @brief Arbitrary-precision signed decimal big integer (`base = 10^9` limbs), overcoming upstream `yyjson`'s 64-bit
///        number ceiling and natively supporting `fast_io` `print` / `scan` / `parse_by_scan` / `constexpr`.
template <typename Allocator = ::fast_io::native_global_allocator>
class basic_bigint
{
public:
	using allocator_type = Allocator;
	using limb_type = ::std::uint_least32_t;
	inline static constexpr limb_type radix{1000000000u};

private:
	::fast_io::containers::vector<limb_type, Allocator> limbs_{}; // little-endian base 10^9 limbs; empty == 0
	bool negative_{false};

	inline constexpr void normalize() noexcept
	{
		while (!limbs_.empty() && limbs_.back() == 0u)
		{
			limbs_.pop_back();
		}
		if (limbs_.empty())
		{
			negative_ = false;
		}
	}

	static inline constexpr int compare_abs(basic_bigint const &a, basic_bigint const &b) noexcept
	{
		if (a.limbs_.size() != b.limbs_.size())
		{
			return a.limbs_.size() < b.limbs_.size() ? -1 : 1;
		}
		for (::std::size_t i{a.limbs_.size()}; i != 0u; --i)
		{
			limb_type const la{a.limbs_[i - 1u]};
			limb_type const lb{b.limbs_[i - 1u]};
			if (la != lb)
			{
				return la < lb ? -1 : 1;
			}
		}
		return 0;
	}

	static inline constexpr void add_abs_into(basic_bigint &out, basic_bigint const &a, basic_bigint const &b)
	{
		::std::size_t const n{a.limbs_.size() > b.limbs_.size() ? a.limbs_.size() : b.limbs_.size()};
		out.limbs_.clear();
		out.limbs_.reserve(n + 1u);
		::std::uint_least64_t carry{};
		for (::std::size_t i{}; i != n || carry != 0u; ++i)
		{
			::std::uint_least64_t sum{carry};
			if (i < a.limbs_.size())
			{
				sum += a.limbs_[i];
			}
			if (i < b.limbs_.size())
			{
				sum += b.limbs_[i];
			}
			if (sum >= radix)
			{
				out.limbs_.push_back(static_cast<limb_type>(sum - radix));
				carry = 1u;
			}
			else
			{
				out.limbs_.push_back(static_cast<limb_type>(sum));
				carry = 0u;
			}
		}
	}

	// Requires |a| >= |b|
	static inline constexpr void sub_abs_into(basic_bigint &out, basic_bigint const &a, basic_bigint const &b)
	{
		out.limbs_.clear();
		out.limbs_.reserve(a.limbs_.size());
		::std::int_least64_t borrow{};
		for (::std::size_t i{}; i != a.limbs_.size(); ++i)
		{
			::std::int_least64_t diff{static_cast<::std::int_least64_t>(a.limbs_[i]) - borrow};
			if (i < b.limbs_.size())
			{
				diff -= static_cast<::std::int_least64_t>(b.limbs_[i]);
			}
			if (diff < 0)
			{
				diff += static_cast<::std::int_least64_t>(radix);
				borrow = 1;
			}
			else
			{
				borrow = 0;
			}
			out.limbs_.push_back(static_cast<limb_type>(diff));
		}
		out.normalize();
	}

public:
	constexpr basic_bigint() noexcept = default;

	template <typename Int>
		requires(::fast_io::details::my_integral<Int> && !::std::same_as<::std::remove_cvref_t<Int>, bool>)
	explicit constexpr basic_bigint(Int v)
	{
		assign_integral(v);
	}

	template <typename Int>
		requires(::fast_io::details::my_integral<Int> && !::std::same_as<::std::remove_cvref_t<Int>, bool>)
	inline constexpr void assign_integral(Int v)
	{
		limbs_.clear();
		negative_ = false;
		using clean_t = ::std::remove_cvref_t<Int>;
		if constexpr (::fast_io::details::my_signed_integral<clean_t>)
		{
			using uint_t = ::fast_io::details::my_make_unsigned_t<clean_t>;
			uint_t mag{};
			if (v < 0)
			{
				negative_ = true;
				mag = static_cast<uint_t>(0u) - static_cast<uint_t>(v);
			}
			else
			{
				mag = static_cast<uint_t>(v);
			}
			while (mag != 0u)
			{
				limbs_.push_back(static_cast<limb_type>(mag % radix));
				mag /= radix;
			}
		}
		else
		{
			clean_t mag{v};
			while (mag != 0u)
			{
				limbs_.push_back(static_cast<limb_type>(mag % radix));
				mag /= radix;
			}
		}
	}

	[[nodiscard]] inline constexpr bool is_zero() const noexcept
	{
		return limbs_.empty();
	}

	[[nodiscard]] inline constexpr bool is_negative() const noexcept
	{
		return negative_;
	}

	[[nodiscard]] inline constexpr ::std::size_t limb_count() const noexcept
	{
		return limbs_.size();
	}

	[[nodiscard]] inline constexpr limb_type const *limbs_data() const noexcept
	{
		return limbs_.data();
	}

	inline constexpr void clear() noexcept
	{
		limbs_.clear();
		negative_ = false;
	}

	/// @brief Parses an exact JSON/decimal integer `[first, last)` (optional leading `-`, digits `0..9`, strict RFC 8259 leading-zero check when `strict_json`).
	template <::std::integral char_type>
	[[nodiscard]] inline constexpr ::fast_io::parse_result<char_type const *>
	parse_decimal(char_type const *first, char_type const *last, bool strict_json = true)
	{
		clear();
		char_type const *p{first};
		if (p == last) [[unlikely]]
		{
			return {first, ::fast_io::parse_code::end_of_file};
		}
		bool neg{false};
		if (*p == static_cast<char_type>(u8'-'))
		{
			neg = true;
			++p;
			if (p == last) [[unlikely]]
			{
				return {p, ::fast_io::parse_code::invalid};
			}
		}
		else if (!strict_json && *p == static_cast<char_type>(u8'+'))
		{
			++p;
			if (p == last) [[unlikely]]
			{
				return {p, ::fast_io::parse_code::invalid};
			}
		}

		auto is_dec_digit = [](char_type ch) constexpr noexcept -> bool {
			auto const u{static_cast<unsigned>(static_cast<::std::make_unsigned_t<char_type>>(ch)) - static_cast<unsigned>(u8'0')};
			return u < 10u;
		};
		if (!is_dec_digit(*p)) [[unlikely]]
		{
			return {p, ::fast_io::parse_code::invalid};
		}
		char_type const *const digits_begin{p};
		if (strict_json && *p == static_cast<char_type>(u8'0'))
		{
			++p;
			if (p != last && is_dec_digit(*p)) [[unlikely]]
			{
				return {p, ::fast_io::parse_code::invalid};
			}
			return {p, ::fast_io::parse_code::ok};
		}
		while (p != last && *p == static_cast<char_type>(u8'0'))
		{
			++p;
		}
		char_type const *const sig_begin{p};
		while (p != last && is_dec_digit(*p))
		{
			++p;
		}
		char_type const *const digits_end{p};
		if (sig_begin == digits_end)
		{
			(void)digits_begin;
			return {digits_end, ::fast_io::parse_code::ok};
		}
		::std::size_t const num_digits{static_cast<::std::size_t>(digits_end - sig_begin)};
		limbs_.reserve((num_digits + 8u) / 9u);
		char_type const *cur{digits_end};
		while (static_cast<::std::size_t>(cur - sig_begin) >= 9u)
		{
			cur -= 9u;
			limb_type chunk{};
			for (unsigned i{}; i != 9u; ++i)
			{
				chunk = chunk * 10u + static_cast<limb_type>(static_cast<unsigned>(cur[i]) - static_cast<unsigned>(u8'0'));
			}
			limbs_.push_back(chunk);
		}
		if (cur != sig_begin)
		{
			limb_type chunk{};
			for (char_type const *q{sig_begin}; q != cur; ++q)
			{
				chunk = chunk * 10u + static_cast<limb_type>(static_cast<unsigned>(*q) - static_cast<unsigned>(u8'0'));
			}
			limbs_.push_back(chunk);
		}
		negative_ = neg;
		normalize();
		return {digits_end, ::fast_io::parse_code::ok};
	}

	template <typename Int>
		requires(::fast_io::details::my_integral<Int> && !::std::same_as<::std::remove_cvref_t<Int>, bool>)
	[[nodiscard]] inline constexpr bool try_to_integral(Int &out) const noexcept
	{
		using clean_t = ::std::remove_cvref_t<Int>;
		if (limbs_.empty())
		{
			out = 0;
			return true;
		}
		if constexpr (::fast_io::details::my_unsigned_integral<clean_t>)
		{
			if (negative_)
			{
				return false;
			}
			constexpr clean_t max_v{::std::numeric_limits<clean_t>::max()};
			clean_t acc{};
			for (::std::size_t i{limbs_.size()}; i != 0u; --i)
			{
				limb_type const limb{limbs_[i - 1u]};
				if (acc > max_v / static_cast<clean_t>(radix))
				{
					return false;
				}
				acc *= static_cast<clean_t>(radix);
				if (acc > max_v - static_cast<clean_t>(limb))
				{
					return false;
				}
				acc += static_cast<clean_t>(limb);
			}
			out = acc;
			return true;
		}
		else
		{
			using uint_t = ::fast_io::details::my_make_unsigned_t<clean_t>;
			constexpr uint_t pos_max{static_cast<uint_t>(::std::numeric_limits<clean_t>::max())};
			constexpr uint_t neg_max{pos_max + 1u};
			uint_t const limit{negative_ ? neg_max : pos_max};
			uint_t acc{};
			for (::std::size_t i{limbs_.size()}; i != 0u; --i)
			{
				limb_type const limb{limbs_[i - 1u]};
				if (acc > limit / static_cast<uint_t>(radix))
				{
					return false;
				}
				acc *= static_cast<uint_t>(radix);
				if (acc > limit - static_cast<uint_t>(limb))
				{
					return false;
				}
				acc += static_cast<uint_t>(limb);
			}
			if (negative_)
			{
				out = (acc == neg_max) ? ::std::numeric_limits<clean_t>::min()
									   : static_cast<clean_t>(0) - static_cast<clean_t>(acc);
			}
			else
			{
				out = static_cast<clean_t>(acc);
			}
			return true;
		}
	}

	[[nodiscard]] inline constexpr ::std::size_t reserve_char_size() const noexcept
	{
		if (limbs_.empty())
		{
			return 2u;
		}
		return limbs_.size() * 9u + 2u;
	}

	template <::std::integral char_type>
	inline constexpr char_type *emit_chars(char_type *iter) const noexcept
	{
		if (limbs_.empty())
		{
			*iter++ = static_cast<char_type>(u8'0');
			return iter;
		}
		if (negative_)
		{
			*iter++ = static_cast<char_type>(u8'-');
		}
		::std::size_t idx{limbs_.size() - 1u};
		iter = print_reserve_define(::fast_io::io_reserve_type<char_type, limb_type>, iter, limbs_[idx]);
		while (idx != 0u)
		{
			--idx;
			limb_type v{limbs_[idx]};
			for (unsigned k{9u}; k != 0u; --k)
			{
				iter[k - 1u] = static_cast<char_type>(static_cast<unsigned>(u8'0') + (v % 10u));
				v /= 10u;
			}
			iter += 9u;
		}
		return iter;
	}

	[[nodiscard]] friend inline constexpr bool operator==(basic_bigint const &a, basic_bigint const &b) noexcept
	{
		if (a.negative_ != b.negative_ || a.limbs_.size() != b.limbs_.size())
		{
			return false;
		}
		for (::std::size_t i{}; i != a.limbs_.size(); ++i)
		{
			if (a.limbs_[i] != b.limbs_[i])
			{
				return false;
			}
		}
		return true;
	}

	[[nodiscard]] friend inline constexpr ::std::strong_ordering operator<=>(basic_bigint const &a, basic_bigint const &b) noexcept
	{
		if (a.negative_ != b.negative_)
		{
			return a.negative_ ? ::std::strong_ordering::less : ::std::strong_ordering::greater;
		}
		int const cmp{compare_abs(a, b)};
		if (cmp == 0)
		{
			return ::std::strong_ordering::equal;
		}
		if (a.negative_)
		{
			return cmp < 0 ? ::std::strong_ordering::greater : ::std::strong_ordering::less;
		}
		return cmp < 0 ? ::std::strong_ordering::less : ::std::strong_ordering::greater;
	}

	[[nodiscard]] friend inline constexpr basic_bigint operator+(basic_bigint const &a, basic_bigint const &b)
	{
		basic_bigint res{};
		if (a.negative_ == b.negative_)
		{
			add_abs_into(res, a, b);
			res.negative_ = a.negative_;
			res.normalize();
			return res;
		}
		int const cmp{compare_abs(a, b)};
		if (cmp == 0)
		{
			return res;
		}
		if (cmp > 0)
		{
			sub_abs_into(res, a, b);
			res.negative_ = a.negative_;
		}
		else
		{
			sub_abs_into(res, b, a);
			res.negative_ = b.negative_;
		}
		res.normalize();
		return res;
	}

	[[nodiscard]] friend inline constexpr basic_bigint operator-(basic_bigint const &a, basic_bigint const &b)
	{
		basic_bigint nb{b};
		if (!nb.is_zero())
		{
			nb.negative_ = !nb.negative_;
		}
		return a + nb;
	}
};

using bigint = basic_bigint<>;

template <::std::integral char_type, typename Allocator>
inline constexpr ::std::size_t print_reserve_size(
	::fast_io::io_reserve_type_t<char_type, basic_bigint<Allocator>>, basic_bigint<Allocator> const &b) noexcept
{
	return b.reserve_char_size();
}

template <::std::integral char_type, typename Allocator>
inline constexpr char_type *print_reserve_define(
	::fast_io::io_reserve_type_t<char_type, basic_bigint<Allocator>>, char_type *iter, basic_bigint<Allocator> const &b) noexcept
{
	return b.emit_chars(iter);
}

template <typename Allocator>
struct bigint_scan_manip_t
{
	using manip_tag = ::fast_io::manip_tag_t;
	basic_bigint<Allocator> *ptr{};
};

template <typename Allocator>
inline constexpr bigint_scan_manip_t<Allocator> scan_alias_define(
	::fast_io::io_alias_t, basic_bigint<Allocator> &b) noexcept
{
	return {__builtin_addressof(b)};
}

template <::std::integral char_type, typename Allocator>
inline constexpr ::fast_io::parse_result<char_type const *> scan_contiguous_define(
	::fast_io::io_reserve_type_t<char_type, bigint_scan_manip_t<Allocator>>,
	char_type const *first, char_type const *last, bigint_scan_manip_t<Allocator> m)
{
	char_type const *p{first};
	while (p != last && (*p == static_cast<char_type>(u8' ') || *p == static_cast<char_type>(u8'\t') ||
						 *p == static_cast<char_type>(u8'\n') || *p == static_cast<char_type>(u8'\r')))
	{
		++p;
	}
	if (p == last)
	{
		return {p, ::fast_io::parse_code::end_of_file};
	}
	return m.ptr->parse_decimal(p, last, false);
}

namespace details
{

/// @brief Classifies all numeric domains supported by `fast_io::yyjson` (`u8..u128`, `i8..i128`, `f8..f128`, `dec32..dec128`, `bigint`).
template <typename T>
concept yyjson_bool = ::std::same_as<::std::remove_cvref_t<T>, bool>;

template <typename T>
concept yyjson_signed_int =
	!yyjson_bool<T> && ::fast_io::details::my_signed_integral<::std::remove_cvref_t<T>> &&
	!(::std::same_as<::std::remove_cvref_t<T>, char> || ::std::same_as<::std::remove_cvref_t<T>, wchar_t> ||
	  ::std::same_as<::std::remove_cvref_t<T>, char8_t> || ::std::same_as<::std::remove_cvref_t<T>, char16_t> ||
	  ::std::same_as<::std::remove_cvref_t<T>, char32_t>);

template <typename T>
concept yyjson_unsigned_int =
	!yyjson_bool<T> && ::fast_io::details::my_unsigned_integral<::std::remove_cvref_t<T>> &&
	!(::std::same_as<::std::remove_cvref_t<T>, char> || ::std::same_as<::std::remove_cvref_t<T>, wchar_t> ||
	  ::std::same_as<::std::remove_cvref_t<T>, char8_t> || ::std::same_as<::std::remove_cvref_t<T>, char16_t> ||
	  ::std::same_as<::std::remove_cvref_t<T>, char32_t>);

template <typename T>
concept yyjson_int = yyjson_signed_int<T> || yyjson_unsigned_int<T>;

template <typename T>
concept yyjson_fp8 =
	::std::same_as<::std::remove_cvref_t<T>, ::fast_io::float8_e4m3fn> ||
	::std::same_as<::std::remove_cvref_t<T>, ::fast_io::float8_e5m2>;

template <typename T>
concept yyjson_decimal = ::fast_io::details::decimal_interchange_value<::std::remove_cvref_t<T>>;

template <typename T>
concept yyjson_software_binary_float = ::fast_io::details::is_software_binary<::std::remove_cvref_t<T>>;

template <typename T>
concept yyjson_native_binary_float =
	!yyjson_decimal<T> &&
	(::std::floating_point<::std::remove_cvref_t<T>> ||
	 ::fast_io::details::scan_decfloat_supported_floating_point<::std::remove_cvref_t<T>> ||
	 ::fast_io::details::native_binary128_interchange<::std::remove_cvref_t<T>>);

template <typename T>
concept yyjson_binary_float = yyjson_fp8<T> || yyjson_software_binary_float<T> || yyjson_native_binary_float<T>;

template <typename T>
concept yyjson_any_float = yyjson_binary_float<T> || yyjson_decimal<T>;

template <typename T>
inline constexpr bool is_basic_bigint_v = false;

template <typename Alloc>
inline constexpr bool is_basic_bigint_v<basic_bigint<Alloc>> = true;

template <typename T>
concept yyjson_bigint = is_basic_bigint_v<::std::remove_cvref_t<T>>;

template <typename T>
concept yyjson_any_number = yyjson_int<T> || yyjson_any_float<T> || yyjson_bigint<T>;

/// @brief Tests whether a floating-point / decimal value is NaN or +/-Infinity across all `f8..f128` + `dec32..dec128`.
template <yyjson_any_float F>
[[nodiscard]] inline constexpr bool is_nonfinite_float(F const &v) noexcept
{
	using clean_t = ::std::remove_cvref_t<F>;
	if constexpr (::std::same_as<clean_t, ::fast_io::float8_e4m3fn>)
	{
		return (static_cast<unsigned>(v.bits) & 0x7Fu) == 0x7Fu;
	}
	else if constexpr (::std::same_as<clean_t, ::fast_io::float8_e5m2>)
	{
		return (static_cast<unsigned>(v.bits) & 0x7Cu) == 0x7Cu;
	}
	else if constexpr (yyjson_software_binary_float<clean_t>)
	{
		using layout = ::fast_io::details::binary_interchange_layout<clean_t::format>;
		auto const words{::fast_io::details::binary_interchange_words(v)};
		if constexpr (layout::bits == 16u)
		{
			constexpr unsigned exp_mask{(1u << layout::ebits) - 1u};
			return ((static_cast<unsigned>(words.low) >> layout::mbits) & exp_mask) == exp_mask;
		}
		else if constexpr (layout::bits == 32u)
		{
			return ((static_cast<::std::uint_least32_t>(words.low) >> 23u) & 0xFFu) == 0xFFu;
		}
		else if constexpr (layout::bits == 64u)
		{
			return ((words.low >> 52u) & 0x7FFu) == 0x7FFu;
		}
		else
		{
			return ((words.high >> 48u) & 0x7FFFu) == 0x7FFFu;
		}
	}
	else if constexpr (yyjson_decimal<clean_t>)
	{
		using binding = ::fast_io::details::decimal_interchange_binding<clean_t>;
		auto const words{::fast_io::details::decimal_bits(v)};
		if constexpr (binding::bits == 32u)
		{
			return ((static_cast<::std::uint_least32_t>(words.low) >> 26u) & 0x1Eu) == 0x1Eu;
		}
		else if constexpr (binding::bits == 64u)
		{
			return ((words.low >> 58u) & 0x1Eu) == 0x1Eu;
		}
		else
		{
			return ((words.high >> 58u) & 0x1Eu) == 0x1Eu;
		}
	}
	else
	{
		// Native binary floating-point (`_Float16`, `__bf16`, `float`, `double`, `long double`, `__float128`):
		// NaN: `v != v`; Inf: `v - v != v - v` (avoids `<cmath>` in freestanding!).
		return (v != v) || ((v - v) != (v - v));
	}
}

template <yyjson_any_float F>
[[nodiscard]] inline constexpr bool is_nan_float(F const &v) noexcept
{
	using clean_t = ::std::remove_cvref_t<F>;
	if constexpr (::std::same_as<clean_t, ::fast_io::float8_e4m3fn>)
	{
		return (static_cast<unsigned>(v.bits) & 0x7Fu) == 0x7Fu;
	}
	else if constexpr (::std::same_as<clean_t, ::fast_io::float8_e5m2>)
	{
		unsigned const mag{static_cast<unsigned>(v.bits) & 0x7Fu};
		return mag > 0x7Cu;
	}
	else if constexpr (yyjson_software_binary_float<clean_t>)
	{
		if (!is_nonfinite_float(v))
		{
			return false;
		}
		using layout = ::fast_io::details::binary_interchange_layout<clean_t::format>;
		auto const words{::fast_io::details::binary_interchange_words(v)};
		if constexpr (layout::bits <= 64u)
		{
			constexpr ::std::uint_least64_t mant_mask{(static_cast<::std::uint_least64_t>(1u) << layout::mbits) - 1u};
			return (words.low & mant_mask) != 0u;
		}
		else
		{
			return (words.low != 0u) || ((words.high & 0x0000FFFFFFFFFFFFULL) != 0u);
		}
	}
	else if constexpr (yyjson_decimal<clean_t>)
	{
		using binding = ::fast_io::details::decimal_interchange_binding<clean_t>;
		auto const words{::fast_io::details::decimal_bits(v)};
		if constexpr (binding::bits == 32u)
		{
			return ((static_cast<::std::uint_least32_t>(words.low) >> 26u) & 0x1Fu) == 0x1Fu;
		}
		else if constexpr (binding::bits == 64u)
		{
			return ((words.low >> 58u) & 0x1Fu) == 0x1Fu;
		}
		else
		{
			return ((words.high >> 58u) & 0x1Fu) == 0x1Fu;
		}
	}
	else
	{
		return v != v;
	}
}

template <yyjson_any_float F>
[[nodiscard]] inline constexpr bool is_negative_float(F const &v) noexcept
{
	using clean_t = ::std::remove_cvref_t<F>;
	if constexpr (yyjson_fp8<clean_t>)
	{
		return (static_cast<unsigned>(v.bits) & 0x80u) != 0u;
	}
	else if constexpr (yyjson_software_binary_float<clean_t>)
	{
		using layout = ::fast_io::details::binary_interchange_layout<clean_t::format>;
		auto const words{::fast_io::details::binary_interchange_words(v)};
		if constexpr (layout::bits == 16u)
		{
			return (words.low & 0x8000u) != 0u;
		}
		else if constexpr (layout::bits == 32u)
		{
			return (words.low & 0x80000000ULL) != 0u;
		}
		else if constexpr (layout::bits == 64u)
		{
			return (words.low >> 63u) != 0u;
		}
		else
		{
			return (words.high >> 63u) != 0u;
		}
	}
	else if constexpr (yyjson_decimal<clean_t>)
	{
		using binding = ::fast_io::details::decimal_interchange_binding<clean_t>;
		auto const words{::fast_io::details::decimal_bits(v)};
		if constexpr (binding::bits == 32u)
		{
			return (words.low & 0x80000000ULL) != 0u;
		}
		else if constexpr (binding::bits == 64u)
		{
			return (words.low >> 63u) != 0u;
		}
		else
		{
			return (words.high >> 63u) != 0u;
		}
	}
	else
	{
		return v < static_cast<clean_t>(0);
	}
}

/// @brief Converts between any two supported `yyjson` numeric types (`u8..u128`, `i8..i128`, `f8..f128`, `dec32..dec128`, `bigint`),
///        checking exact bounds when converting to integral types.
template <yyjson_any_number To, yyjson_any_number From>
[[nodiscard]] inline constexpr bool try_convert_number(From const &src, To &dst) noexcept
{
	using to_t = ::std::remove_cvref_t<To>;
	using from_t = ::std::remove_cvref_t<From>;
	if constexpr (::std::same_as<to_t, from_t>)
	{
		dst = src;
		return true;
	}
	else if constexpr (yyjson_bigint<from_t>)
	{
		if constexpr (yyjson_int<to_t>)
		{
			return src.try_to_integral(dst);
		}
		else if constexpr (yyjson_bigint<to_t>)
		{
			char stack_buf[256];
			if (src.reserve_char_size() <= sizeof(stack_buf))
			{
				char *e{src.emit_chars(stack_buf)};
				return dst.parse_decimal(stack_buf, e, false).code == ::fast_io::parse_code::ok;
			}
			::fast_io::details::local_operator_new_array_ptr<char> dyn(src.reserve_char_size());
			char *e{src.emit_chars(dyn.ptr)};
			return dst.parse_decimal(dyn.ptr, e, false).code == ::fast_io::parse_code::ok;
		}
		else
		{
			// Convert bigint -> any float/decimal via exact decimal text scan (`parse_by_scan`)
			char stack_buf[256];
			if (src.reserve_char_size() <= sizeof(stack_buf))
			{
				char *e{src.emit_chars(stack_buf)};
				auto r{::fast_io::io::parse_by_scan(static_cast<char const *>(stack_buf), static_cast<char const *>(e), dst)};
				return r.code == ::fast_io::parse_code::ok && r.iter == e;
			}
			::fast_io::details::local_operator_new_array_ptr<char> dyn(src.reserve_char_size());
			char *e{src.emit_chars(dyn.ptr)};
			auto r{::fast_io::io::parse_by_scan(static_cast<char const *>(dyn.ptr), static_cast<char const *>(e), dst)};
			return r.code == ::fast_io::parse_code::ok && r.iter == e;
		}
	}
	else if constexpr (yyjson_bigint<to_t>)
	{
		if constexpr (yyjson_int<from_t>)
		{
			dst.assign_integral(src);
			return true;
		}
		else
		{
			return false;
		}
	}
	else if constexpr (yyjson_int<to_t> && yyjson_int<from_t>)
	{
		if constexpr (yyjson_signed_int<from_t> && yyjson_unsigned_int<to_t>)
		{
			if (src < 0)
			{
				return false;
			}
			using ufrom_t = ::fast_io::details::my_make_unsigned_t<from_t>;
			auto const u{static_cast<ufrom_t>(src)};
			if constexpr (sizeof(ufrom_t) > sizeof(to_t))
			{
				if (u > static_cast<ufrom_t>(::std::numeric_limits<to_t>::max()))
				{
					return false;
				}
			}
			dst = static_cast<to_t>(u);
			return true;
		}
		else if constexpr (yyjson_unsigned_int<from_t> && yyjson_signed_int<to_t>)
		{
			using uto_t = ::fast_io::details::my_make_unsigned_t<to_t>;
			if (src > static_cast<from_t>(static_cast<uto_t>(::std::numeric_limits<to_t>::max())))
			{
				return false;
			}
			dst = static_cast<to_t>(src);
			return true;
		}
		else if constexpr (yyjson_unsigned_int<from_t> && yyjson_unsigned_int<to_t>)
		{
			if constexpr (sizeof(from_t) > sizeof(to_t))
			{
				if (src > static_cast<from_t>(::std::numeric_limits<to_t>::max()))
				{
					return false;
				}
			}
			dst = static_cast<to_t>(src);
			return true;
		}
		else
		{
			if constexpr (sizeof(from_t) > sizeof(to_t))
			{
				if (src < static_cast<from_t>(::std::numeric_limits<to_t>::min()) ||
					src > static_cast<from_t>(::std::numeric_limits<to_t>::max()))
				{
					return false;
				}
			}
			dst = static_cast<to_t>(src);
			return true;
		}
	}
	else if constexpr (yyjson_any_float<to_t> && (yyjson_int<from_t> || yyjson_any_float<from_t>))
	{
		if constexpr (yyjson_decimal<to_t> || yyjson_fp8<to_t> || yyjson_software_binary_float<to_t> ||
					  yyjson_decimal<from_t> || yyjson_fp8<from_t> || yyjson_software_binary_float<from_t>)
		{
			dst = ::fast_io::details::interchange_numeric_cast<to_t>(src);
			return true;
		}
		else if constexpr ((sizeof(from_t) == 16u && yyjson_int<from_t>) ||
						   (sizeof(to_t) == 2u && sizeof(from_t) > 8u) ||
						   (sizeof(from_t) == 2u && sizeof(to_t) > 8u))
		{
			// Route `(i128 -> >64b float)` and `(f16/bf16 <-> f80/f128)` through `software_float128` for exact single-step
			// IEEE-754 rounding without `__trunctfbf2` / `__floattitf` libcall ICEs on Clang 17/18 or `-nostdlib`!
			auto const sw{::fast_io::details::interchange_numeric_cast<::fast_io::software_float128>(src)};
			dst = ::fast_io::details::interchange_numeric_cast<to_t>(sw);
			return true;
		}
		else
		{
			dst = static_cast<to_t>(src);
			return true;
		}
	}
	else if constexpr (yyjson_int<to_t> && yyjson_any_float<from_t>)
	{
		if (is_nonfinite_float(src))
		{
			return false;
		}
		if constexpr (yyjson_fp8<from_t>)
		{
			float const exact{::fast_io::details::fp8_expand(src)};
			return try_convert_number(exact, dst);
		}
		else if constexpr (yyjson_decimal<from_t>)
		{
			auto const dec{::fast_io::details::decimal_decode(src)};
			if (dec.category != ::fast_io::details::decimal_class::finite)
			{
				return false;
			}
			// Check zero:
			if (dec.size == 0u || (dec.size == 1u && dec.digits[0] == 0u))
			{
				dst = static_cast<to_t>(0);
				return true;
			}
			if (dec.negative && !yyjson_signed_int<to_t>)
			{
				return false;
			}
			// Any remaining fractional digits after trimming trailing zeros mean non-integer!
			::std::size_t nz_len{dec.size};
			int eff_exp{dec.exponent};
			while (nz_len > 1u && dec.digits[nz_len - 1u] == 0u)
			{
				--nz_len;
				++eff_exp;
			}
			if (eff_exp < 0)
			{
				return false;
			}
			if (nz_len + static_cast<::std::size_t>(eff_exp) > 40u)
			{
				return false;
			}
			using U = ::fast_io::details::my_make_unsigned_t<to_t>;
			constexpr U umax{::std::numeric_limits<U>::max()};
			U limit{umax};
			if constexpr (yyjson_signed_int<to_t>)
			{
				limit = static_cast<U>(::std::numeric_limits<to_t>::max());
				if (dec.negative)
				{
					++limit;
				}
			}
			U acc{};
			for (::std::size_t i{}; i != nz_len; ++i)
			{
				U const d{dec.digits[i]};
				if (acc > (limit - d) / 10u)
				{
					return false;
				}
				acc = static_cast<U>(acc * 10u + d);
			}
			for (int e{}; e != eff_exp; ++e)
			{
				if (acc > limit / 10u)
				{
					return false;
				}
				acc = static_cast<U>(acc * 10u);
			}
			if constexpr (yyjson_signed_int<to_t>)
			{
				dst = (dec.negative && acc == limit)
						  ? ::std::numeric_limits<to_t>::min()
						  : (dec.negative ? static_cast<to_t>(0) - static_cast<to_t>(acc) : static_cast<to_t>(acc));
			}
			else
			{
				dst = static_cast<to_t>(acc);
			}
			return true;
		}
		else
		{
			// Exact bit-level binary float (`f16..f128` + `software_float16..128`) -> integer (`u8..u128` / `i8..i128`)
			// with zero UB and zero compiler soft-fp `(fp128 <-> i128)` libcalls!
			auto const parts{::fast_io::details::cast_source_binary_parts(src)};
			if (parts.category != ::fast_io::details::decimal_class::finite)
			{
				return false;
			}
			int const width{::fast_io::details::binary_words_width(parts.coefficient)};
			if (width == 0)
			{
				dst = static_cast<to_t>(0);
				return true;
			}
			if (parts.exponent < 0)
			{
				int const drop{-parts.exponent};
				if (drop >= width)
				{
					return false;
				}
				if (::fast_io::details::binary_words_nonzero(
						::fast_io::details::decimal_low_bits(parts.coefficient, static_cast<unsigned>(drop))))
				{
					return false;
				}
			}
			if (parts.negative && !yyjson_signed_int<to_t>)
			{
				return false;
			}
			using U = ::fast_io::details::my_make_unsigned_t<to_t>;
			if (width + parts.exponent > ::std::numeric_limits<U>::digits)
			{
				return false;
			}
			U const magnitude{::fast_io::details::decimal_join_words<U>(
				::fast_io::details::binary_words_shift(parts.coefficient, parts.exponent))};
			if constexpr (yyjson_signed_int<to_t>)
			{
				U limit{static_cast<U>(::std::numeric_limits<to_t>::max())};
				if (parts.negative)
				{
					++limit;
				}
				if (magnitude > limit)
				{
					return false;
				}
				dst = (parts.negative && magnitude == limit)
						  ? ::std::numeric_limits<to_t>::min()
						  : (parts.negative ? static_cast<to_t>(0) - static_cast<to_t>(magnitude) : static_cast<to_t>(magnitude));
				return true;
			}
			else
			{
				dst = static_cast<to_t>(magnitude);
				return true;
			}
		}
	}
	else
	{
		return false;
	}
}

template <bool ExactBounds, ::std::integral char_type, typename IntT>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type *
emit_json_int_reserve(char_type *dst, IntT val) noexcept
{
	using clean_t = ::std::remove_cvref_t<IntT>;
	if constexpr (!ExactBounds)
	{
		return print_reserve_define(::fast_io::io_reserve_type<char_type, clean_t>, dst, val);
	}
	else
	{
		constexpr ::std::size_t rsz{print_reserve_size(::fast_io::io_reserve_type<char_type, clean_t>)};
		constexpr ::std::size_t buf_sz{rsz >= 64u ? rsz : 64u};
		char_type scratch[buf_sz];
		char_type *const end{print_reserve_define(::fast_io::io_reserve_type<char_type, clean_t>, scratch, val)};
		::std::size_t const len{static_cast<::std::size_t>(end - scratch)};
		copy_elems(dst, scratch, len);
		return dst + len;
	}
}

template <bool ExactBounds, ::std::integral char_type, typename Manip>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type *
emit_float_manip_reserve(char_type *dst, Manip const &m) noexcept
{
	using m_t = ::std::remove_cvref_t<Manip>;
	if constexpr (!ExactBounds)
	{
		return print_reserve_define(::fast_io::io_reserve_type<char_type, m_t>, dst, m);
	}
	else if constexpr (::fast_io::details::decay::print_fixed_external_exact_reserve<char_type, m_t>)
	{
		return ::fast_io::details::decay::print_fixed_external_overstore_traits<char_type, m_t>::define_exact(dst, m);
	}
	else if constexpr (::fast_io::reserve_printable<char_type, m_t>)
	{
		constexpr ::std::size_t rsz{print_reserve_size(::fast_io::io_reserve_type<char_type, m_t>)};
		constexpr ::std::size_t buf_sz{rsz >= 64u ? rsz : 64u};
		char_type scratch[buf_sz];
		char_type *const end{print_reserve_define(::fast_io::io_reserve_type<char_type, m_t>, scratch, m)};
		::std::size_t const len{static_cast<::std::size_t>(end - scratch)};
		copy_elems(dst, scratch, len);
		return dst + len;
	}
	else
	{
		::std::size_t const rsz{print_reserve_size(::fast_io::io_reserve_type<char_type, m_t>, m)};
		if (rsz <= 512u) [[likely]]
		{
			char_type scratch[512u];
			char_type *const end{print_reserve_define(::fast_io::io_reserve_type<char_type, m_t>, scratch, m)};
			::std::size_t const len{static_cast<::std::size_t>(end - scratch)};
			copy_elems(dst, scratch, len);
			return dst + len;
		}
		::fast_io::details::local_operator_new_array_ptr<char_type> dyn(rsz);
		char_type *const end{print_reserve_define(::fast_io::io_reserve_type<char_type, m_t>, dyn.ptr, m)};
		::std::size_t const len{static_cast<::std::size_t>(end - dyn.ptr)};
		copy_elems(dst, dyn.ptr, len);
		return dst + len;
	}
}

/// @brief Formats any `f8..f128` or `dec32..dec128` value into `dst` according to JSON rules (`1.0` preserves `.0`, Inf/NaN handled per `write_flag`).
template <::std::integral char_type, yyjson_any_float F, bool ExactBounds = false>
inline constexpr char_type *emit_json_float(
	char_type *dst, F const &val, write_flag flg, errc &out_err) noexcept
{
	using clean_t = ::std::remove_cvref_t<F>;
	if (is_nonfinite_float(val)) [[unlikely]]
	{
		if (has_write_flag(flg, write_flag::inf_and_nan_as_null))
		{
			dst[0] = static_cast<char_type>(u8'n');
			dst[1] = static_cast<char_type>(u8'u');
			dst[2] = static_cast<char_type>(u8'l');
			dst[3] = static_cast<char_type>(u8'l');
			return dst + 4u;
		}
		if (!has_write_flag(flg, write_flag::allow_inf_and_nan))
		{
			out_err = errc::nan_or_inf;
			return dst;
		}
		if (is_nan_float(val))
		{
			dst[0] = static_cast<char_type>(u8'N');
			dst[1] = static_cast<char_type>(u8'a');
			dst[2] = static_cast<char_type>(u8'N');
			return dst + 3u;
		}
		if (is_negative_float(val))
		{
			*dst++ = static_cast<char_type>(u8'-');
		}
		char const *inf_lit{"Infinity"};
		for (unsigned i{}; i != 8u; ++i)
		{
			dst[i] = static_cast<char_type>(static_cast<unsigned char>(inf_lit[i]));
		}
		return dst + 8u;
	}

	unsigned const fixed_prec{extract_write_fp_fixed_prec(flg)};
	if (fixed_prec != 0u && ::std::same_as<clean_t, double>)
	{
		auto m{::fast_io::mnp::fixed(val, fixed_prec)};
		using m_t = ::std::remove_cvref_t<decltype(m)>;
		auto trim_fixed = [](char_type *base, char_type *end) constexpr noexcept -> char_type * {
			char_type *dot{base};
			while (dot != end && *dot != static_cast<char_type>(u8'.'))
			{
				++dot;
			}
			if (dot != end)
			{
				while (end != dot + 1u && end[-1] == static_cast<char_type>(u8'0'))
				{
					--end;
				}
				if (end == dot + 1u)
				{
					end = dot;
				}
			}
			return end;
		};
		if constexpr (!ExactBounds)
		{
			char_type *end{print_reserve_define(::fast_io::io_reserve_type<char_type, m_t>, dst, m)};
			return trim_fixed(dst, end);
		}
		else
		{
			::std::size_t const rsz{print_reserve_size(::fast_io::io_reserve_type<char_type, m_t>, m)};
			if (rsz <= 512u) [[likely]]
			{
				char_type scratch[512u];
				char_type *const end{
					trim_fixed(scratch, print_reserve_define(::fast_io::io_reserve_type<char_type, m_t>, scratch, m))};
				::std::size_t const len{static_cast<::std::size_t>(end - scratch)};
				copy_elems(dst, scratch, len);
				return dst + len;
			}
			::fast_io::details::local_operator_new_array_ptr<char_type> dyn(rsz);
			char_type *const end{
				trim_fixed(dyn.ptr, print_reserve_define(::fast_io::io_reserve_type<char_type, m_t>, dyn.ptr, m))};
			::std::size_t const len{static_cast<::std::size_t>(end - dyn.ptr)};
			copy_elems(dst, dyn.ptr, len);
			return dst + len;
		}
	}
	if (has_write_flag(flg, write_flag::fp_to_float) && ::std::same_as<clean_t, double>)
	{
		float const f32{static_cast<float>(val)};
		auto m{::fast_io::mnp::json_float(::fast_io::io_print_alias(f32))};
		return emit_float_manip_reserve<ExactBounds, char_type>(dst, m);
	}

	if constexpr (requires { ::fast_io::mnp::json_float(::fast_io::io_print_alias(val)); })
	{
		auto m{::fast_io::mnp::json_float(::fast_io::io_print_alias(val))};
		return emit_float_manip_reserve<ExactBounds, char_type>(dst, m);
	}
	else
	{
		auto m{::fast_io::io_print_alias(val)};
		return emit_float_manip_reserve<ExactBounds, char_type>(dst, m);
	}
}

template <::fast_io::manipulators::scalar_flags Flags, typename T>
[[nodiscard]] inline consteval ::fast_io::manipulators::scalar_flags
extract_json_float_manip_flags(::fast_io::manipulators::scalar_manip_t<Flags, T> const &) noexcept
{
	return Flags;
}

template <::fast_io::manipulators::scalar_flags Flags, typename T>
[[nodiscard]] inline consteval ::fast_io::manipulators::scalar_flags
extract_json_float_manip_flags(::fast_io::manipulators::floating_scalar_field_manip_t<Flags, T> const &) noexcept
{
	return Flags;
}

/// @brief Zero-flag-overhead RFC 8259 default floating-point emitter (integer bit-mask finite check +
///        fused GPR `+-0.0` / small exact-integer `double` `[-999.0, 999.0]` fast paths + inline Dragonbox).
///        Returns `nullptr` (and sets `out_err`) ONLY on non-finite values, avoiding per-number `out_err` memory reloads!
template <::std::integral char_type, yyjson_any_float F, bool ExactBounds = false>
FAST_IO_GNU_ALWAYS_INLINE inline constexpr char_type *emit_json_real_default_fast(
	char_type *dst, F const &val, errc &out_err) noexcept
{
	using clean_t = ::std::remove_cvref_t<F>;
	if constexpr (::std::same_as<clean_t, double> && sizeof(double) == 8u && ::std::numeric_limits<double>::is_iec559)
	{
		::std::uint_least64_t const bits{__builtin_bit_cast(::std::uint_least64_t, val)};
		unsigned const exp{static_cast<unsigned>((bits >> 52u) & 0x7FFu)};
		if (exp == 0x7FFu) [[unlikely]]
		{
			out_err = errc::nan_or_inf;
			return nullptr;
		}
		if ((bits << 1u) == 0ULL)
		{
			unsigned const neg{static_cast<unsigned>(bits >> 63u)};
			*dst = static_cast<char_type>(u8'-');
			dst += neg;
			dst[0] = static_cast<char_type>(u8'0');
			dst[1] = static_cast<char_type>(u8'.');
			dst[2] = static_cast<char_type>(u8'0');
			return dst + 3;
		}
		unsigned const exp_unbiased{exp - 1023u};
		if (exp_unbiased <= 9u)
		{
			::std::uint_least64_t const mant{bits & 0x000FFFFFFFFFFFFFULL};
			if ((mant << (12u + exp_unbiased)) == 0ULL)
			{
				unsigned const int_val{static_cast<unsigned>((mant | (1ULL << 52u)) >> (52u - exp_unbiased))};
				if (int_val < 1000u) [[likely]]
				{
					unsigned const neg{static_cast<unsigned>(bits >> 63u)};
					if constexpr (!ExactBounds)
					{
						*dst = static_cast<char_type>(u8'-');
						dst += neg;
					}
					else if (neg != 0u)
					{
						*dst++ = static_cast<char_type>(u8'-');
					}
					dst = emit_json_int_reserve<ExactBounds, char_type>(dst, int_val);
					dst[0] = static_cast<char_type>(u8'.');
					dst[1] = static_cast<char_type>(u8'0');
					return dst + 2;
				}
			}
		}
		FAST_IO_IF_NOT_CONSTEVAL
		{
			if constexpr (!ExactBounds && ::std::same_as<char_type, char> && ::fast_io::details::is_ascii<char_type>)
			{
				::std::uint_least64_t const mant{bits & 0x000FFFFFFFFFFFFFULL};
				if (mant != 0ULL && exp != 0u) [[likely]]
				{
					unsigned const neg{static_cast<unsigned>(bits >> 63u)};
					*dst = '-';
					char *const body_dst{dst + neg};
					constexpr auto jf_flags{extract_json_float_manip_flags(
						::fast_io::mnp::json_float(::fast_io::io_print_alias(0.0)))};
					auto const converted{::fast_io::details::da::compute_binary64(
						mant | (::std::uint_least64_t{1u} << 52u), static_cast<::std::uint_least32_t>(exp))};
					char *const fast_end{
						::fast_io::details::da::print_ascii_shortest<double, jf_flags, true>(body_dst, converted)};
					if (fast_end != nullptr) [[likely]]
					{
						return fast_end;
					}
				}
			}
		}
		auto m{::fast_io::mnp::json_float(::fast_io::io_print_alias(val))};
		return emit_float_manip_reserve<ExactBounds, char_type>(dst, m);
	}
	else if constexpr (::std::same_as<clean_t, float> && sizeof(float) == 4u && ::std::numeric_limits<float>::is_iec559)
	{
		::std::uint_least32_t const bits{__builtin_bit_cast(::std::uint_least32_t, val)};
		unsigned const exp{static_cast<unsigned>((bits >> 23u) & 0xFFu)};
		if (exp == 0xFFu) [[unlikely]]
		{
			out_err = errc::nan_or_inf;
			return nullptr;
		}
		if ((bits << 1u) == 0u)
		{
			unsigned const neg{static_cast<unsigned>(bits >> 31u)};
			*dst = static_cast<char_type>(u8'-');
			dst += neg;
			dst[0] = static_cast<char_type>(u8'0');
			dst[1] = static_cast<char_type>(u8'.');
			dst[2] = static_cast<char_type>(u8'0');
			return dst + 3;
		}
		FAST_IO_IF_NOT_CONSTEVAL
		{
			if constexpr (!ExactBounds && ::std::same_as<char_type, char> && ::fast_io::details::is_ascii<char_type>)
			{
				::std::uint_least32_t const mant{bits & 0x007FFFFFu};
				if (mant != 0u && exp != 0u) [[likely]]
				{
					unsigned const neg{static_cast<unsigned>(bits >> 31u)};
					*dst = '-';
					char *const body_dst{dst + neg};
					constexpr auto jf_flags{extract_json_float_manip_flags(
						::fast_io::mnp::json_float(::fast_io::io_print_alias(0.0f)))};
					auto const converted{::fast_io::details::da::compute_binary32_staged(
						mant | (::std::uint_least32_t{1u} << 23u), static_cast<::std::uint_least32_t>(exp))};
					char *const fast_end{
						::fast_io::details::da::print_ascii_shortest<float, jf_flags, true>(body_dst, converted)};
					if (fast_end != nullptr) [[likely]]
					{
						return fast_end;
					}
				}
			}
		}
		auto m{::fast_io::mnp::json_float(::fast_io::io_print_alias(val))};
		return emit_float_manip_reserve<ExactBounds, char_type>(dst, m);
	}
	else
	{
		errc local_err{errc::ok};
		char_type *const res{emit_json_float<char_type, F, ExactBounds>(dst, val, write_flag::noflag, local_err)};
		if (local_err != errc::ok) [[unlikely]]
		{
			out_err = local_err;
			return nullptr;
		}
		return res;
	}
}

template <::std::integral char_type, yyjson_any_float F>
[[nodiscard]] inline constexpr ::std::size_t json_float_reserve_bound() noexcept
{
	using clean_t = ::std::remove_cvref_t<F>;
	if constexpr (requires(clean_t const &v) { ::fast_io::mnp::json_float(::fast_io::io_print_alias(v)); })
	{
		using m_t = ::std::remove_cvref_t<decltype(::fast_io::mnp::json_float(::fast_io::io_print_alias(::std::declval<clean_t const &>())))>;
		constexpr ::std::size_t base_sz{print_reserve_size(::fast_io::io_reserve_type<char_type, m_t>)};
		return base_sz < 32u ? 32u : base_sz + 8u;
	}
	else
	{
		return 64u;
	}
}

/// @brief Determines whether an out-of-range (`parse_code::overflow`) decimal float token `[first, last)`
///        underflowed to `+/-0.0` (e.g. `771e-30888888888` or `0e99999999999`, which are valid `0.0` in RFC 8259)
///        rather than overflowing `max()` (`1e309`).
template <::std::integral char_type>
[[nodiscard]] inline constexpr bool is_decimal_float_token_underflow_to_zero(
	char_type const *first, char_type const *last) noexcept
{
	char_type const *p{first};
	if (p != last && (*p == static_cast<char_type>(u8'-') || *p == static_cast<char_type>(u8'+')))
	{
		++p;
	}
	bool seen_dot{false};
	bool seen_nonzero{false};
	::std::int_least64_t int_digits{};
	::std::int_least64_t frac_zeros_before_nz{};
	while (p != last)
	{
		auto const c{static_cast<unsigned char>(*p)};
		if (c == '.')
		{
			seen_dot = true;
			++p;
			continue;
		}
		if (c == 'e' || c == 'E')
		{
			break;
		}
		if (c >= '0' && c <= '9')
		{
			if (!seen_dot)
			{
				if (c != '0' || seen_nonzero)
				{
					seen_nonzero = true;
					++int_digits;
				}
			}
			else if (!seen_nonzero)
			{
				if (c == '0')
				{
					++frac_zeros_before_nz;
				}
				else
				{
					seen_nonzero = true;
				}
			}
			++p;
			continue;
		}
		break;
	}
	if (!seen_nonzero)
	{
		return true; // Significand is identically zero (`0e+999999999` == `0.0`)!
	}
	::std::int_least64_t const lead_exp10{int_digits > 0 ? (int_digits - 1) : -(frac_zeros_before_nz + 1)};
	::std::int_least64_t exp_val{};
	if (p != last && (*p == static_cast<char_type>(u8'e') || *p == static_cast<char_type>(u8'E')))
	{
		++p;
		bool exp_neg{false};
		if (p != last && (*p == static_cast<char_type>(u8'-') || *p == static_cast<char_type>(u8'+')))
		{
			exp_neg = (*p == static_cast<char_type>(u8'-'));
			++p;
		}
		while (p != last)
		{
			auto const c{static_cast<unsigned char>(*p)};
			if (c < '0' || c > '9')
			{
				break;
			}
			if (exp_val < 200000000LL)
			{
				exp_val = exp_val * 10 + static_cast<::std::int_least64_t>(c - '0');
			}
			++p;
		}
		if (exp_neg)
		{
			exp_val = -exp_val;
		}
	}
	return (lead_exp10 + exp_val) < 0;
}

/// @brief Parses a contiguous raw token `[first, last)` into any supported `yyjson_any_number` `T`.
template <::std::integral char_type, yyjson_any_number T>
[[nodiscard]] inline constexpr bool parse_number_token_exact(
	char_type const *first, char_type const *last, T &out, read_flag flg = read_flag::noflag) noexcept
{
	using clean_t = ::std::remove_cvref_t<T>;
	if (first == last) [[unlikely]]
	{
		return false;
	}
	if constexpr (yyjson_bigint<clean_t>)
	{
		auto r{out.parse_decimal(first, last, !has_read_flag(flg, read_flag::allow_ext_number))};
		return r.code == ::fast_io::parse_code::ok && r.iter == last;
	}
	else if constexpr (yyjson_int<clean_t>)
	{
		if (has_read_flag(flg, read_flag::allow_ext_number))
		{
			char_type const *p{first};
			bool neg{false};
			if (*p == static_cast<char_type>(u8'-'))
			{
				neg = true;
				++p;
			}
			else if (*p == static_cast<char_type>(u8'+'))
			{
				++p;
			}
			if (last - p >= 3 && p[0] == static_cast<char_type>(u8'0') &&
				(p[1] == static_cast<char_type>(u8'x') || p[1] == static_cast<char_type>(u8'X')))
			{
				if (neg && yyjson_unsigned_int<clean_t>)
				{
					return false;
				}
				using mag_t = ::std::conditional_t<yyjson_signed_int<clean_t>,
												   ::fast_io::details::my_make_unsigned_t<clean_t>,
												   clean_t>;
				mag_t mag{};
				auto r{::fast_io::io::parse_by_scan(p + 2, last, ::fast_io::mnp::hex_get(mag))};
				if (r.code != ::fast_io::parse_code::ok || r.iter != last)
				{
					return false;
				}
				if constexpr (yyjson_signed_int<clean_t>)
				{
					constexpr mag_t pos_max{static_cast<mag_t>(::std::numeric_limits<clean_t>::max())};
					constexpr mag_t neg_max{pos_max + 1u};
					if (neg)
					{
						if (mag > neg_max)
						{
							return false;
						}
						out = (mag == neg_max) ? ::std::numeric_limits<clean_t>::min()
											   : static_cast<clean_t>(0) - static_cast<clean_t>(mag);
					}
					else
					{
						if (mag > pos_max)
						{
							return false;
						}
						out = static_cast<clean_t>(mag);
					}
				}
				else
				{
					out = mag;
				}
				return true;
			}
		}
		auto r{::fast_io::io::parse_by_scan(first, last, out)};
		return r.code == ::fast_io::parse_code::ok && r.iter == last;
	}
	else
	{
		// Binary floating-point (`f8..f128`) or IEEE-754 decimal (`dec32..dec128`):
		auto r{::fast_io::io::parse_by_scan(first, last, out)};
		if (r.iter != last)
		{
			return false;
		}
		if (r.code == ::fast_io::parse_code::overflow)
		{
			if (!is_decimal_float_token_underflow_to_zero(first, last))
			{
				return false;
			}
			bool const neg{*first == static_cast<char_type>(u8'-')};
			return try_convert_number(neg ? -0.0 : 0.0, out);
		}
		if (r.code != ::fast_io::parse_code::ok)
		{
			return false;
		}
		if (!has_read_flag(flg, read_flag::allow_inf_and_nan) && is_nonfinite_float(out))
		{
			return false;
		}
		return true;
	}
}

} // namespace details

} // namespace fast_io::yyjson
