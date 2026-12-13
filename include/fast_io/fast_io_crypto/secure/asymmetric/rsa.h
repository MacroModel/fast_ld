#pragma once

#include "../entropy.h"
#include "../hash/key_material.h"
#include "number_theory.h"
#include "../../../fast_io_dsal/impl/misc/push_macros.h"

namespace fast_io::secure
{

namespace details
{

inline constexpr ::std::uint32_t rsa_public_exponent{65537u};
inline constexpr ::std::size_t rsa_hash_bytes{::fast_io::sha256_context::digest_size};

/** @brief Checks the supported fixed-width RSA security profiles. */
template <::std::size_t Bits>
concept rsa_modulus_size = Bits == 2048 || Bits == 3072 || Bits == 4096;

/** @brief Computes SHA-256 over the supplied byte ranges in order. */
template <typename... Parts>
inline void rsa_hash(::std::byte *digest, Parts const &...parts) noexcept
{
	::fast_io::sha256_context hash;
	::fast_io::secure_clear_guard erase{&hash, 1};
	(hash_part(hash, parts), ...);
	hash.do_final();
	hash.digest_to_byte_ptr(digest);
}

/** @brief Applies RFC 8017 MGF1 with SHA-256 to a fixed-size destination. */
inline void rsa_mask(bytes_view seed, ::std::span<::std::byte> destination) noexcept
{
	private_bytes<rsa_hash_bytes> digest;
	for (::std::uint32_t counter{}; !destination.empty(); ++counter)
	{
		::std::byte const encoded[]{
			static_cast<::std::byte>(counter >> 24u), static_cast<::std::byte>(counter >> 16u),
			static_cast<::std::byte>(counter >> 8u), static_cast<::std::byte>(counter)};
		rsa_hash(digest.value.data(), seed, bytes_view{encoded});
		auto const count{destination.size() < rsa_hash_bytes ? destination.size() : rsa_hash_bytes};
		for (::std::size_t i{}; i != count; ++i) { destination[i] ^= digest.value[i]; }
		destination = destination.subspan(count);
	}
}

/** @brief Folds all byte differences into one opaque value before making an authentication decision. */
[[nodiscard]] FAST_IO_GNU_ALWAYS_INLINE inline crypto_limb rsa_difference(bytes_view a, bytes_view b) noexcept
{
	crypto_limb difference{};
	for (::std::size_t i{}; i != a.size(); ++i) { difference |= ::std::to_integer<crypto_limb>(a[i] ^ b[i]); }
	return opaque_crypto_mask(difference);
}

/** @brief Composes the hash used by the RSA-PSS encoding with a digest-sized salt. */
inline void rsa_pss_hash(::std::byte *out, bytes_view message, bytes_view salt) noexcept
{
	private_bytes<rsa_hash_bytes> digest;
	rsa_hash(digest.value.data(), message);
	constexpr ::std::byte prefix[8]{};
	rsa_hash(out, bytes_view{prefix}, digest.value, salt);
}

/** @brief Reduces a fixed-capacity integer by a small setup-time divisor. */
template <::std::size_t N>
inline ::std::uint32_t rsa_small_remainder(fixed_nat<N> const &value, ::std::uint32_t divisor) noexcept
{
	::std::uint64_t remainder{};
	for (::std::size_t i{value.capacity}; i != 0;)
	{
		i -= 16u;
		auto const digit{(value.limb[i / crypto_limb_bits] >> (i % crypto_limb_bits)) & 0xffffu};
		remainder = ((remainder << 16u) | digit) % divisor;
	}
	return static_cast<::std::uint32_t>(remainder);
}

/**
 * @brief Derives the CRT exponent d modulo a prime minus one.
 * @details For e = 65,537, solve k(p - 1) = -1 modulo e, then divide
 * 1 + k(p - 1) by e exactly. This avoids a wide, variable-length inverse.
 * It runs during trusted key setup.
 */
template <::std::size_t N>
inline fixed_nat<N> rsa_factor_exponent(fixed_nat<N> const &minus_one) noexcept
{
	constexpr auto e{rsa_public_exponent};
	::std::uint64_t const remainder{rsa_small_remainder(minus_one, e)};
	::std::uint64_t inverse{remainder};
	for (unsigned i{1}; i < 16; ++i)
	{
		inverse = (inverse * inverse) % e;
		inverse = (inverse * remainder) % e;
	}
	fixed_nat<1> multiplier;
	::fast_io::secure_clear_guard erase_multiplier{&multiplier, 1};
	multiplier.limb[0] = static_cast<crypto_limb>(e - inverse);
	auto wide{nat_product(minus_one, multiplier)};
	::fast_io::secure_clear_guard erase_wide{&wide, 1};
	fixed_nat<N + 1u> one;
	one.limb[0] = 1;
	nat_add(wide, one, wide);

	fixed_nat<N> quotient;
	::std::uint64_t carry{wide.limb[N]};
	for (::std::size_t i{quotient.capacity}; i != 0;)
	{
		i -= 16u;
		auto const digit{(wide.limb[i / crypto_limb_bits] >> (i % crypto_limb_bits)) & 0xffffu};
		auto const joined{(carry << 16u) | digit};
		quotient.limb[i / crypto_limb_bits] |= static_cast<crypto_limb>(joined / e) << (i % crypto_limb_bits);
		carry = joined % e;
	}
	return quotient;
}

/** @brief Subtracts one from a nonzero fixed-capacity integer. */
template <::std::size_t N>
inline constexpr fixed_nat<N> rsa_minus_one(fixed_nat<N> const &value) noexcept
{
	fixed_nat<N> one, result;
	one.limb[0] = 1;
	nat_sub(value, one, result);
	return result;
}

/**
 * @brief Reduces an integer below R squared into a full-width Montgomery modulus.
 * @details Write the source as high * R + low, with R the limb radix to the
 * factor width. Both halves are below twice the modulus. Encoding the reduced
 * high half and adding the reduced low half therefore gives the normal residue.
 */
template <::std::size_t N>
inline fixed_nat<N> rsa_reduce_product(montgomery_modulus<N> const &mod, fixed_nat<2u * N> const &input) noexcept
{
	fixed_nat<N> high, low;
	::fast_io::secure_clear_guard erase_high{&high, 1};
	::fast_io::secure_clear_guard erase_low{&low, 1};
	for (::std::size_t i{}; i != N; ++i)
	{
		low.limb[i] = input.limb[i];
		high.limb[i] = input.limb[i + N];
	}
	return mod.add(mod.encode(mod.reduce_once(high)), mod.reduce_once(low));
}

/**
 * @brief Performs strong randomized primality checks during trusted key setup.
 * @details Rejection sampling chooses uniform bases in [2, p - 2]. For a
 * composite candidate each of the 64 independent Miller-Rabin tests accepts
 * with probability at most a quarter. Setup uses variable-time rejection and
 * must take place outside services that process untrusted ciphertexts.
 */
template <::std::size_t N>
inline bool rsa_probable_prime(fixed_nat<N> const &prime) FAST_IO_HERBCEPTIONS_THROWS
{
	if ((prime.limb[0] & 1u) == 0 || (prime.limb[N - 1u] >> (crypto_limb_bits - 1u)) == 0)
	{
		return false;
	}
	auto minus_one{rsa_minus_one(prime)};
	::fast_io::secure_clear_guard erase_minus_one{&minus_one, 1};
	if (rsa_small_remainder(minus_one, rsa_public_exponent) == 0)
	{
		return false;
	}
	// Sieve candidates before allocating any Montgomery temporaries.
	constexpr ::std::uint32_t small_primes[]{3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 59,
		61, 67, 71, 73, 79, 83, 89, 97, 101, 103, 107, 109, 113, 127, 131, 137, 139, 149, 151, 157,
		163, 167, 173, 179, 181, 191, 193, 197, 199, 211, 223, 227, 229, 233, 239, 241, 251, 257};
	for (auto divisor : small_primes)
	{
		if (rsa_small_remainder(prime, divisor) == 0) { return false; }
	}

	auto odd{minus_one};
	::fast_io::secure_clear_guard erase_odd{&odd, 1};
	unsigned powers{};
	while ((odd.limb[0] & 1u) == 0)
	{
		for (::std::size_t i{}; i + 1u != N; ++i)
		{
			odd.limb[i] = (odd.limb[i] >> 1u) | (odd.limb[i + 1u] << (crypto_limb_bits - 1u));
		}
		odd.limb[N - 1u] >>= 1u;
		++powers;
	}
	montgomery_modulus<N> mod{prime};
	::fast_io::secure_clear_guard erase_mod{&mod, 1};
	auto negative_one{mod.encode(minus_one)};
	::fast_io::secure_clear_guard erase_negative_one{&negative_one, 1};
	private_bytes<N * crypto_limb_bytes> random;
	fixed_nat<N> two, base;
	two.limb[0] = 2;
	::fast_io::secure_clear_guard erase_base{&base, 1};
	for (unsigned round{}; round != 64u; ++round)
	{
		do
		{
			public_key_random(random.value.data(), random.value.size());
			base = nat_from_be<N>(random.value.data(), random.value.size());
		}
		while (nat_less(base, two) || !nat_less(base, minus_one));
		auto power{mod.template exponent<false>(mod.encode(base), odd)};
		::fast_io::secure_clear_guard erase_power{&power, 1};
		if (nat_equal(power, mod.one) || nat_equal(power, negative_one)) { continue; }
		for (unsigned k{1}; k < powers; ++k)
		{
			power = mod.mul(power, power);
			if (nat_equal(power, negative_one)) { break; }
		}
		if (!nat_equal(power, negative_one)) { return false; }
	}
	return true;
}

/** @brief Checks that factors differ by more than the fixed-width FIPS 186-5 minimum. */
template <::std::size_t N>
inline bool rsa_separated(fixed_nat<N> const &p, fixed_nat<N> const &q) noexcept
{
	fixed_nat<N> diff, reversed, minimum;
	::fast_io::secure_clear_guard erase_diff{&diff, 1};
	::fast_io::secure_clear_guard erase_reverse{&reversed, 1};
	auto const borrow{nat_sub(p, q, diff)};
	nat_sub(q, p, reversed);
	nat_select(diff, reversed, crypto_limb{} - borrow);
	constexpr auto bit{fixed_nat<N>::capacity - 100u};
	minimum.limb[bit / crypto_limb_bits] = crypto_limb{1} << (bit % crypto_limb_bits);
	return nat_less(minimum, diff) != 0;
}

/** @brief Generates a probable prime in the upper quarter of the factor width. */
template <::std::size_t N>
inline void rsa_generate_factor(fixed_nat<N> &factor) FAST_IO_HERBCEPTIONS_THROWS
{
	private_bytes<N * crypto_limb_bytes> candidate;
	do
	{
		public_key_random(candidate.value.data(), candidate.value.size());
		// This interval guarantees that the product has the advertised bit width.
		candidate.value.front() |= ::std::byte{0xc0};
		candidate.value.back() |= ::std::byte{1};
		factor = nat_from_be<N>(candidate.value.data(), candidate.value.size());
	}
	while (!rsa_probable_prime(factor));
}

} // namespace details

template <::std::size_t Bits> requires details::rsa_modulus_size<Bits>
class rsa_private_key;

/**
 * @brief RSA public key with exponent 65,537 and fixed 2,048-, 3,072- or 4,096-bit modulus.
 * @details Supports RFC 8017 OAEP encryption and PSS verification. Both use
 * SHA-256 and MGF1-SHA256. PSS uses a 32-byte salt. The public API always
 * applies the corresponding encoding before exponentiation.
 */
template <::std::size_t Bits> requires details::rsa_modulus_size<Bits>
class rsa_public_key
{
public:
	static inline constexpr ::std::size_t modulus_bytes{Bits / 8u};
	static inline constexpr ::std::size_t max_message_size{modulus_bytes - 2u * details::rsa_hash_bytes - 2u};
	using block = ::std::array<::std::byte, modulus_bytes>;

private:
	using integer = details::crypto_uint<Bits>;
	details::montgomery_modulus<Bits / details::crypto_limb_bits> mod;
	friend class rsa_private_key<Bits>;

	/** @brief Rejects a modulus that does not have the advertised width or parity. */
	static integer checked(integer const &n) FAST_IO_HERBCEPTIONS_THROWS
	{
		details::public_key_check((n.limb[0] & 1u) && (n.limb[Bits / details::crypto_limb_bits - 1u] >>
			(details::crypto_limb_bits - 1u)), errc::configuration);
		return n;
	}

	/** @brief Applies the public exponent to a reduced representative. */
	inline integer apply(integer const &input) const noexcept
	{
		return mod.decode(mod.exponent65537(mod.encode(input)));
	}

	/** @brief Constructs a public descriptor from an already parsed modulus. */
	explicit rsa_public_key(integer const &n) FAST_IO_HERBCEPTIONS_THROWS : mod(checked(n)) {}

public:
	/** @brief Imports a canonical big-endian modulus with its most significant bit set. */
	explicit rsa_public_key(::std::span<::std::byte const, modulus_bytes> n) FAST_IO_HERBCEPTIONS_THROWS
		: rsa_public_key(details::nat_from_be<Bits / details::crypto_limb_bits>(n.data(), n.size())) {}

	/** @brief Exports the public modulus as exactly modulus_bytes big-endian bytes. */
	inline block modulus() const noexcept
	{
		block result;
		details::nat_to_be(mod.modulus, result.data(), result.size());
		return result;
	}

	/** @brief Encrypts one short message with randomized OAEP and an optional label. */
	inline block encrypt_oaep(details::bytes_view message, details::bytes_view label = {}) const FAST_IO_HERBCEPTIONS_THROWS
	{
		details::public_key_check(message.size() <= max_message_size, errc::invalid_message);
		constexpr auto h{details::rsa_hash_bytes};
		details::private_bytes<modulus_bytes> encoded;
		::std::span<::std::byte> seed{encoded.value.data() + 1u, h};
		::std::span<::std::byte> db{encoded.value.data() + 1u + h, modulus_bytes - 1u - h};
		details::rsa_hash(db.data(), label);
		auto const message_start{db.size() - message.size()};
		db[message_start - 1u] = ::std::byte{1};
		if (!message.empty()) { ::fast_io::freestanding::my_memcpy(db.data() + message_start, message.data(), message.size()); }
		details::public_key_random(seed.data(), seed.size());
		details::rsa_mask(seed, db);
		details::rsa_mask(db, seed);
		auto input{details::nat_from_be<Bits / details::crypto_limb_bits>(encoded.value.data(), modulus_bytes)};
		::fast_io::secure_clear_guard erase_input{&input, 1};
		block result;
		details::nat_to_be(apply(input), result.data(), result.size());
		return result;
	}

	/** @brief Verifies the canonical fixed-salt SHA-256 RSA-PSS encoding. */
	inline bool verify_pss(details::bytes_view message,
		::std::span<::std::byte const, modulus_bytes> signature) const noexcept
	{
		constexpr auto h{details::rsa_hash_bytes};
		constexpr auto db_bytes{modulus_bytes - h - 1u};
		auto const representative{details::nat_from_be<Bits / details::crypto_limb_bits>(signature.data(), signature.size())};
		if (!details::nat_less(representative, mod.modulus)) { return false; }
		block encoded;
		details::nat_to_be(apply(representative), encoded.data(), encoded.size());
		if ((encoded.front() & ::std::byte{0x80}) != ::std::byte{} || encoded.back() != ::std::byte{0xbc})
		{
			return false;
		}
		::std::span<::std::byte> db{encoded.data(), db_bytes};
		details::bytes_view const hash{encoded.data() + db_bytes, h};
		details::rsa_mask(hash, db);
		db.front() &= ::std::byte{0x7f};
		auto different{::std::to_integer<details::crypto_limb>(db[db_bytes - h - 1u] ^ ::std::byte{1})};
		for (::std::size_t i{}; i < db_bytes - h - 1u; ++i) { different |= ::std::to_integer<details::crypto_limb>(db[i]); }
		::std::array<::std::byte, h> digest;
		details::rsa_pss_hash(digest.data(), message, db.last(h));
		return details::opaque_crypto_mask(details::opaque_crypto_mask(different) | details::rsa_difference(hash, digest)) == 0;
	}
};

/**
 * @brief Owns a validated two-prime RSA key for OAEP decryption and PSS signing.
 * @details Each private operation draws new base and exponent blinding material,
 * verifies the CRT result with the public exponent and then exposes the result.
 * Key generation and factor validation are variable-time local setup operations.
 * Handle imported factors as secret material and validate keys before serving requests.
 */
template <::std::size_t Bits> requires details::rsa_modulus_size<Bits>
class rsa_private_key
{
public:
	using public_key_type = rsa_public_key<Bits>;
	using block = typename public_key_type::block;
	static inline constexpr ::std::size_t modulus_bytes{public_key_type::modulus_bytes};
	static inline constexpr ::std::size_t factor_bytes{modulus_bytes / 2u};
	static inline constexpr ::std::size_t max_message_size{public_key_type::max_message_size};

private:
	static inline constexpr ::std::size_t n{Bits / details::crypto_limb_bits};
	static inline constexpr ::std::size_t half{n / 2u};
	using integer = details::fixed_nat<n>;
	using factor = details::fixed_nat<half>;
	using factor_modulus = details::montgomery_modulus<half>;

	struct factor_key
	{
		factor_modulus modulus;
		factor minus_one;
		factor exponent;

		/** @brief Precomputes one CRT factor's Montgomery constants and reduced private exponent. */
		explicit factor_key(factor const &prime) noexcept
			: modulus(prime), minus_one(details::rsa_minus_one(prime)), exponent(details::rsa_factor_exponent(minus_one)) {}
	};

	struct private_components
	{
		factor_key p;
		factor_key q;
		factor q_inverse;

		/** @brief Prepares the private CRT components and the encoded inverse of q modulo p. */
		explicit private_components(factor const &p_value, factor const &q_value) noexcept
			: p(p_value), q(q_value),
			  q_inverse(p.modulus.invert_odd(p.modulus.reduce_once(q_value))) {}
	};

	struct validated {};
	public_key_type public_part;
	private_components private_part;

	/** @brief Imports factors that have already passed the setup checks. */
	explicit rsa_private_key(factor const &p, factor const &q, validated) FAST_IO_HERBCEPTIONS_THROWS
		: public_part(details::nat_product(p, q)), private_part(p, q) {}

	/** @brief Performs a blinded CRT exponentiation modulo one private factor. */
	FAST_IO_GNU_HOT static inline factor private_power(factor_key const &key, integer const &input,
		details::bytes_view random, ::std::byte const *exponent_random) noexcept
	{
		auto const &mod{key.modulus};
		using blind_integer = details::crypto_uint<Bits / 2u + 256u>;
		constexpr auto blind_limbs{blind_integer::capacity / details::crypto_limb_bits};
		auto material{details::nat_from_be<blind_limbs>(random.data(), random.size())};
		::fast_io::secure_clear_guard erase_material{&material, 1};
		// A full-width random source with 256 extra bits is statistically close
		// to uniform modulo the secret factor. Reduce (high * R + low) mod p in one
		// Montgomery multiplication instead of thousands of bit-by-bit modular doublings.
		factor low_part{}, high_part{};
		::fast_io::secure_clear_guard erase_low{&low_part, 1};
		::fast_io::secure_clear_guard erase_high{&high_part, 1};
		for (::std::size_t i{}; i != half; ++i) { low_part.limb[i] = material.limb[i]; }
		for (::std::size_t i{}; i != blind_limbs - half; ++i) { high_part.limb[i] = material.limb[half + i]; }
		auto r{mod.add(mod.encode(high_part), mod.reduce_once(low_part))};
		::fast_io::secure_clear_guard erase_r{&r, 1};
		factor one;
		one.limb[0] = 1;
		details::nat_select(r, one, details::nat_zero(r));
		auto r_mont{mod.encode(r)};
		::fast_io::secure_clear_guard erase_encoded{&r_mont, 1};
		auto k{details::nat_from_be<128u / details::crypto_limb_bits>(exponent_random, 16)};
		::fast_io::secure_clear_guard erase_k{&k, 1};
		auto power{details::nat_product(key.minus_one, k)};
		::fast_io::secure_clear_guard erase_power{&power, 1};
		decltype(power) extended;
		::fast_io::secure_clear_guard erase_extended{&extended, 1};
		for (::std::size_t i{}; i != half; ++i) { extended.limb[i] = key.exponent.limb[i]; }
		details::nat_add(power, extended, power);

		auto r_pow_e{mod.exponent65537(r_mont)};
		::fast_io::secure_clear_guard erase_r_pow_e{&r_pow_e, 1};
		auto reduced_in{details::rsa_reduce_product(mod, input)};
		::fast_io::secure_clear_guard erase_reduced_in{&reduced_in, 1};
		auto masked{mod.mul(mod.encode(reduced_in), r_pow_e)};
		::fast_io::secure_clear_guard erase_masked{&masked, 1};
		auto powered{mod.template exponent<false>(masked, power)};
		::fast_io::secure_clear_guard erase_powered{&powered, 1};
		auto inverse{mod.invert_odd(r)};
		::fast_io::secure_clear_guard erase_inverse{&inverse, 1};
		auto unblinded{mod.mul(powered, inverse)};
		::fast_io::secure_clear_guard erase_unblinded{&unblinded, 1};
		return mod.decode(unblinded);
	}

	static inline constexpr ::std::size_t blind_material_bytes{2u * (factor_bytes + 32u + 16u)};

	/** @brief Blinds and recombines the two residues without exception unwinding across private factors. */
	[[nodiscard]] FAST_IO_GNU_HOT inline details::crypto_limb private_apply_blinded(
		integer const &input, integer &result, ::std::byte const *random) const noexcept
	{
		constexpr auto blind_size{factor_bytes + 32u};
		auto a{private_power(private_part.p, input, {random, blind_size}, random + 2u * blind_size)};
		::fast_io::secure_clear_guard erase_a{&a, 1};
		auto b{private_power(private_part.q, input, {random + blind_size, blind_size}, random + 2u * blind_size + 16u)};
		::fast_io::secure_clear_guard erase_b{&b, 1};
		auto const &p{private_part.p.modulus};
		auto difference{p.sub(a, p.reduce_once(b))};
		::fast_io::secure_clear_guard erase_diff{&difference, 1};
		auto multiplier{p.mul(difference, private_part.q_inverse)};
		::fast_io::secure_clear_guard erase_mul{&multiplier, 1};
		result = details::nat_product(multiplier, private_part.q.modulus.modulus);
		integer extended;
		::fast_io::secure_clear_guard erase_extended{&extended, 1};
		for (::std::size_t i{}; i != half; ++i) { extended.limb[i] = b.limb[i]; }
		details::nat_add(result, extended, result);

		// Verify even for an out-of-range ciphertext. No faulty plaintext is published.
		auto const &mod{public_part.mod};
		auto const expected{public_part.apply(mod.reduce_once(result))};
		return details::nat_less(result, mod.modulus) & details::nat_equal(expected, mod.reduce_once(input));
	}

	/** @brief Blinds and recombines the two residues, then checks the result using the public key. */
	inline details::crypto_limb private_apply(integer const &input, integer &result) const FAST_IO_HERBCEPTIONS_THROWS
	{
		details::private_bytes<blind_material_bytes> material;
		details::public_key_random(material.value.data(), material.value.size());
		return private_apply_blinded(input, result, material.value.data());
	}

	/** @brief Constant-time, non-throwing OAEP decryption core after blinding entropy has been sampled. */
	[[nodiscard]] FAST_IO_GNU_HOT inline bool decrypt_oaep_blinded(
		::std::span<::std::byte const, modulus_bytes> ciphertext,
		details::bytes_view label, ::std::span<::std::byte, max_message_size> output, ::std::size_t &written,
		::std::byte const *blinding) const noexcept
	{
		constexpr auto h{details::rsa_hash_bytes};
		auto const input{details::nat_from_be<n>(ciphertext.data(), ciphertext.size())};
		integer decoded;
		::fast_io::secure_clear_guard erase_decoded{&decoded, 1};
		auto const valid{private_apply_blinded(input, decoded, blinding) & details::nat_less(input, public_part.mod.modulus)};
		details::private_bytes<modulus_bytes> encoded;
		details::nat_to_be(decoded, encoded.value.data(), encoded.value.size());
		::std::span<::std::byte> seed{encoded.value.data() + 1u, h};
		::std::span<::std::byte> db{encoded.value.data() + 1u + h, modulus_bytes - 1u - h};
		details::rsa_mask(db, seed);
		details::rsa_mask(seed, db);
		details::private_bytes<h> label_hash;
		details::rsa_hash(label_hash.value.data(), label);
		auto const y_diff{details::opaque_crypto_mask(::std::to_integer<details::crypto_limb>(encoded.value.front()))};
		auto const lhash_diff{details::rsa_difference(db.first(h), label_hash.value)};
		auto bad{details::opaque_crypto_mask((valid ^ static_cast<details::crypto_limb>(-1)) | y_diff | lhash_diff)};
		auto pending{static_cast<details::crypto_limb>(-1)};
		::std::size_t start{};
		for (::std::size_t i{h}; i != db.size(); ++i)
		{
			auto const byte{::std::to_integer<details::crypto_limb>(db[i])};
			auto const at_one{details::ct_zero_mask(byte ^ 1u)};
			auto const take{static_cast<::std::size_t>(details::opaque_crypto_mask(pending & at_one))};
			start ^= (start ^ (i + 1u)) & take;
			bad |= pending & ~(details::ct_zero_mask(byte) | at_one);
			pending &= ~at_one;
		}
		if (details::opaque_crypto_mask(bad | pending) != 0) { return false; }
		auto const size{db.size() - start};
		if (size != 0) { ::fast_io::freestanding::my_memcpy(output.data(), db.data() + start, size); }
		written = size;
		return true;
	}

	/** @brief Non-throwing PSS signing core after salt and blinding entropy have been sampled. */
	[[nodiscard]] FAST_IO_GNU_HOT inline bool sign_pss_blinded(
		details::bytes_view message, ::std::byte const *salt_bytes, ::std::byte const *blinding, block &result) const noexcept
	{
		constexpr auto h{details::rsa_hash_bytes};
		constexpr auto db_bytes{modulus_bytes - h - 1u};
		details::private_bytes<modulus_bytes> encoded;
		::std::span<::std::byte> db{encoded.value.data(), db_bytes};
		::std::span<::std::byte> hash{encoded.value.data() + db_bytes, h};
		auto const salt{db.last(h)};
		::fast_io::freestanding::my_memcpy(salt.data(), salt_bytes, h);
		details::rsa_pss_hash(hash.data(), message, salt);
		db[db_bytes - h - 1u] = ::std::byte{1};
		details::rsa_mask(hash, db);
		db.front() &= ::std::byte{0x7f};
		encoded.value.back() = ::std::byte{0xbc};
		integer signature;
		::fast_io::secure_clear_guard erase_signature{&signature, 1};
		auto input{details::nat_from_be<n>(encoded.value.data(), modulus_bytes)};
		::fast_io::secure_clear_guard erase_input{&input, 1};
		if (private_apply_blinded(input, signature, blinding) == 0) [[unlikely]] { return false; }
		details::nat_to_be(signature, result.data(), result.size());
		return true;
	}

public:
	rsa_private_key(rsa_private_key const &) = delete;
	rsa_private_key &operator=(rsa_private_key const &) = delete;

	/** @brief Wipes owned private factors, exponents and the CRT inverse. */
	~rsa_private_key() noexcept { ::fast_io::secure_clear(&private_part, sizeof(private_part)); }

	/** @brief Validates two canonical full-width big-endian factors and imports the key. */
	[[nodiscard]] static inline rsa_private_key import_factors(::std::span<::std::byte const, factor_bytes> p,
		::std::span<::std::byte const, factor_bytes> q) FAST_IO_HERBCEPTIONS_THROWS
	{
		auto a{details::nat_from_be<half>(p.data(), p.size())};
		::fast_io::secure_clear_guard erase_a{&a, 1};
		auto b{details::nat_from_be<half>(q.data(), q.size())};
		::fast_io::secure_clear_guard erase_b{&b, 1};
		details::public_key_check(details::rsa_separated(a, b) && details::rsa_probable_prime(a) &&
			details::rsa_probable_prime(b), errc::configuration);
		return rsa_private_key{a, b, validated{}};
	}

	/** @brief Generates both RSA factors from the platform CSPRNG. */
	[[nodiscard]] static inline rsa_private_key generate() FAST_IO_HERBCEPTIONS_THROWS
	{
		factor p, q;
		::fast_io::secure_clear_guard erase_p{&p, 1};
		::fast_io::secure_clear_guard erase_q{&q, 1};
		details::rsa_generate_factor(p);
		do { details::rsa_generate_factor(q); } while (!details::rsa_separated(p, q));
		return rsa_private_key{p, q, validated{}};
	}

	/** @brief Borrows the public key for encryption, verification or export. */
	[[nodiscard]] inline public_key_type const &public_key() const noexcept { return public_part; }

	/**
	 * @brief Decodes an OAEP ciphertext and copies the validated plaintext on success.
	 * @details All ciphertext errors return false and leave both outputs untouched.
	 * The complete padding and label are checked before their validity is released.
	 * Protocol code should handle failures uniformly for untrusted senders.
	 */
	[[nodiscard]] inline bool try_decrypt_oaep(::std::span<::std::byte const, modulus_bytes> ciphertext,
		details::bytes_view label, ::std::span<::std::byte, max_message_size> output, ::std::size_t &written) const FAST_IO_HERBCEPTIONS_THROWS
	{
		details::private_bytes<blind_material_bytes> material;
		details::public_key_random(material.value.data(), material.value.size());
		return decrypt_oaep_blinded(ciphertext, label, output, written, material.value.data());
	}

	/** @brief Creates a randomized 32-byte-salt RSA-PSS signature after verifying the private operation. */
	[[nodiscard]] inline block sign_pss(details::bytes_view message) const FAST_IO_HERBCEPTIONS_THROWS
	{
		constexpr auto h{details::rsa_hash_bytes};
		details::private_bytes<h + blind_material_bytes> entropy;
		details::public_key_random(entropy.value.data(), entropy.value.size());
		block result;
		details::public_key_check(
			sign_pss_blinded(message, entropy.value.data(), entropy.value.data() + h, result),
			errc::provider);
		return result;
	}
};

} // namespace fast_io::secure

#include "../../../fast_io_dsal/impl/misc/pop_macros.h"
