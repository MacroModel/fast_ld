#pragma once

namespace fast_io::details
{

/** @brief Implements one BLAKE mixing function on unsigned words using modular addition. */
template <int R1, int R2, int R3, int R4, typename Word>
inline constexpr void blake_mix(Word &a, Word &b, Word &c, Word &d, Word x, Word y) noexcept
{
	a = a + b + x;
	d = ::std::rotr(static_cast<Word>(d ^ a), R1);
	c += d;
	b = ::std::rotr(static_cast<Word>(b ^ c), R2);
	a = a + b + y;
	d = ::std::rotr(static_cast<Word>(d ^ a), R3);
	c += d;
	b = ::std::rotr(static_cast<Word>(b ^ c), R4);
}

/** @brief Applies column then diagonal mixing for a single BLAKE round. */
template <int R1, int R2, int R3, int R4, typename Word, typename Schedule>
inline constexpr void blake_round(Word (&v)[16], Word const (&m)[16], Schedule const &s) noexcept
{
	blake_mix<R1, R2, R3, R4>(v[0], v[4], v[8], v[12], m[s[0]], m[s[1]]);
	blake_mix<R1, R2, R3, R4>(v[1], v[5], v[9], v[13], m[s[2]], m[s[3]]);
	blake_mix<R1, R2, R3, R4>(v[2], v[6], v[10], v[14], m[s[4]], m[s[5]]);
	blake_mix<R1, R2, R3, R4>(v[3], v[7], v[11], v[15], m[s[6]], m[s[7]]);
	blake_mix<R1, R2, R3, R4>(v[0], v[5], v[10], v[15], m[s[8]], m[s[9]]);
	blake_mix<R1, R2, R3, R4>(v[1], v[6], v[11], v[12], m[s[10]], m[s[11]]);
	blake_mix<R1, R2, R3, R4>(v[2], v[7], v[8], v[13], m[s[12]], m[s[13]]);
	blake_mix<R1, R2, R3, R4>(v[3], v[4], v[9], v[14], m[s[14]], m[s[15]]);
}

inline constexpr ::std::uint32_t blake_iv32[8]{
	0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
inline constexpr ::std::uint64_t blake_iv64[8]{
	0x6a09e667f3bcc908ull, 0xbb67ae8584caa73bull, 0x3c6ef372fe94f82bull, 0xa54ff53a5f1d36f1ull,
	0x510e527fade682d1ull, 0x9b05688c2b3e6c1full, 0x1f83d9abfb41bd6bull, 0x5be0cd19137e2179ull};

} // namespace fast_io::details
