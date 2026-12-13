#pragma once

#include "number_theory.h"
#include "../hash/key_material.h"

namespace fast_io::secure
{
/** @brief Selects a NIST prime-order short-Weierstrass group. */
enum class ecdsa_curve : unsigned char { p256, p384, p521 };

namespace details
{
template <ecdsa_curve Curve> struct ecdsa_parameters;

/** @brief Supplies the published NIST field, order and generator. */
template <>
struct ecdsa_parameters<ecdsa_curve::p256>
{
	static inline constexpr ::std::size_t bits{256}, bytes{32};
	static inline constexpr ::std::size_t hash_block_size{64};
	using hash = ::fast_io::sha256_context;
	static inline constexpr auto prime{nat_hex<bits>(u8"ffffffff00000001000000000000000000000000ffffffffffffffffffffffff")};
	static inline constexpr auto order{nat_hex<bits>(u8"ffffffff00000000ffffffffffffffffbce6faada7179e84f3b9cac2fc632551")};
	static inline constexpr auto coefficient{nat_hex<bits>(u8"5ac635d8aa3a93e7b3ebbd55769886bc651d06b0cc53b0f63bce3c3e27d2604b")};
	static inline constexpr auto gx{nat_hex<bits>(u8"6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296")};
	static inline constexpr auto gy{nat_hex<bits>(u8"4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")};

	// Column generators 2^(j * ceil(bits / 8)) G for j = 1..7 (stride = 32 bits).
	static inline constexpr crypto_uint<bits> comb8_x[7]{
		nat_hex<bits>(u8"7fe36b40af22af8921656b32262c71da1ab919365c65dfb63a5a9e22185a5943"),
		nat_hex<bits>(u8"0fa822bc2811aaa58492592e326e25de29493baaad651f7e90e75cb48e14db63"),
		nat_hex<bits>(u8"4a5b506612a677a657880b3a18a2e902e9a521b074ca0141a84aa9397512218e"),
		nat_hex<bits>(u8"447d739beedb5e67fb982fd588c6766efc35ff7dc297eac357c84fc9d789bd85"),
		nat_hex<bits>(u8"8a535f566ec73617f5622df4373713269e4c35874afdf43aaee9c75df7f82f2a"),
		nat_hex<bits>(u8"a6d39677a78492762736ff8344315fc596439591a3c6b94a6cf20ffb313728be"),
		nat_hex<bits>(u8"68f6b8542783dfeeeb5b06e70ce08ffefd75f3fa01876bd86a703f10e895df07")};
	static inline constexpr crypto_uint<bits> comb8_y[7]{
		nat_hex<bits>(u8"e697d45825b636249f09f40407dca6f174b3d5867b8af212d50d152c699ca101"),
		nat_hex<bits>(u8"bff44ae8f5dba80d6f4ad4bcb3df188b34b1a65050fe82f5e41124545f462ee7"),
		nat_hex<bits>(u8"eb13461ceac089f1c42604fbe1627d40626db15419e26d9d0beada7a4c4f3840"),
		nat_hex<bits>(u8"2d4825ab834131eee12e9d953a4aaff73d349b95a7fae5000c7e33c972e25b32"),
		nat_hex<bits>(u8"0455c08468b08bd737e02819085a92bfcde533864c8c7669c5f9a0ac223094b7"),
		nat_hex<bits>(u8"674f84749b0b881666b8babd2d27ecdf824a920c2284059bf2bab833c357f5f4"),
		nat_hex<bits>(u8"cbe1feba92e40ce6fbc8044dfda45028cf5293d2f310bf7f90c76f8a78712655")};
};

/** @brief Supplies the published NIST field, order and generator. */
template <>
struct ecdsa_parameters<ecdsa_curve::p384>
{
	static inline constexpr ::std::size_t bits{384}, bytes{48};
	static inline constexpr ::std::size_t hash_block_size{128};
	using hash = ::fast_io::sha384_context;
	static inline constexpr auto prime{nat_hex<bits>(u8"fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffe"
		u8"ffffffff0000000000000000ffffffff")};
	static inline constexpr auto order{nat_hex<bits>(u8"ffffffffffffffffffffffffffffffffffffffffffffffffc7634d81f4372ddf"
		u8"581a0db248b0a77aecec196accc52973")};
	static inline constexpr auto coefficient{nat_hex<bits>(u8"b3312fa7e23ee7e4988e056be3f82d19181d9c6efe8141120314088f5013875a"
		u8"c656398d8a2ed19d2a85c8edd3ec2aef")};
	static inline constexpr auto gx{nat_hex<bits>(u8"aa87ca22be8b05378eb1c71ef320ad746e1d3b628ba79b9859f741e082542a38"
		u8"5502f25dbf55296c3a545e3872760ab7")};
	static inline constexpr auto gy{nat_hex<bits>(u8"3617de4a96262c6f5d9e98bf9292dc29f8f41dbd289a147ce9da3113b5f0b8c0"
		u8"0a60b1ce1d7e819d7a431d7c90ea0e5f")};

	// Column generators 2^(j * ceil(bits / 8)) G for j = 1..7 (stride = 48 bits).
	static inline constexpr crypto_uint<bits> comb8_x[7]{
		nat_hex<bits>(u8"f19c3f9b433eb6a3804100caa7f6297ecbd8aa258512e48ab6971da1cc7fdedf"
			u8"3917d3a0900807059112e340f47168ac"),
		nat_hex<bits>(u8"f532389a060cbd1bd6e98b0d37ca7abc4360390918141b1a4b58808b3f8686a9"
			u8"2c3e0c91558717db39c1b328d8ee21c9"),
		nat_hex<bits>(u8"4e5a9dfe6ac2c3ef049f9294aaf0c000d214b583badc49fb712e1253ee0d124b"
			u8"89bba01d262810506f5e0f5d2805e596"),
		nat_hex<bits>(u8"c19e0b4c800119c440f7f9e706421279b42a31af8a3e297ddb2987894d10ddea"
			u8"ba065458a4f52d78a628b09aaa03bd53"),
		nat_hex<bits>(u8"c6b405288edffa7fdbc082aba71bfebcf03811a5455c1c820f54907fa76f70c9"
			u8"464a92d055db2392b3de52c7a213e83b"),
		nat_hex<bits>(u8"b2d1055817cbaa12211905035f4972d7097da395a23096863d8b29dbd08848c2"
			u8"f33a450ad156f761e4bfc2c04905ca71"),
		nat_hex<bits>(u8"f23c10b4637ee9430231423bc46da385aee309abd12c0f3a8a1646fe51a3599f"
			u8"6e668ac4932b516d35b2e4383f385d2b")};
	static inline constexpr crypto_uint<bits> comb8_y[7]{
		nat_hex<bits>(u8"ae61a171f610090c4a1e9b515d38904565d24d485a620149af40b68bee4928be"
			u8"1b7078cb39d2cf6c45e0b1762d8b523f"),
		nat_hex<bits>(u8"b9d2852cc3b38e696f04caa2de3a82babd22cfb2a2124163bc40ce5abe643603"
			u8"31ea31b1085a4e9a7a7e183923d86ecd"),
		nat_hex<bits>(u8"526f1b07f6acf1717bdd7fa6306b571281a2b6587a5e5a25b5a0603d0051e057"
			u8"4b8f321bced6e714965622c691013e25"),
		nat_hex<bits>(u8"16f3fdbf0356b301e5a0191d1f5b77f6577a30eae3567af9c1c7cad135f6ebf2"
			u8"af68aa6de639d858822d0fc5e6c88c41"),
		nat_hex<bits>(u8"5c88fb72c6c4eafbb78ca0ff03519fa164acc0d1640707c9888e190753eec121"
			u8"12b29e9a4c00333ac07bb07de3636016"),
		nat_hex<bits>(u8"354cd872c3c6cbd2237c0dba3cfd056bf82be8f52e6236c09b475d744ecf1a68"
			u8"e87ab07c6924666fddcebb55753ee324"),
		nat_hex<bits>(u8"c425de168de7ac781e8c72ad267bb3fdee94bf701f2d8179af084771daad7d1d"
			u8"9ed447e3d45f6553c0bc215d22248e00")};
};

/** @brief Supplies the published NIST field, order and generator. */
template <>
struct ecdsa_parameters<ecdsa_curve::p521>
{
	static inline constexpr ::std::size_t bits{521}, bytes{66};
	static inline constexpr ::std::size_t hash_block_size{128};
	using hash = ::fast_io::sha512_context;
	static inline constexpr auto prime{nat_hex<bits>(u8"01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
		u8"ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
		u8"ffff")};
	static inline constexpr auto order{nat_hex<bits>(u8"01ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff"
		u8"fffa51868783bf2f966b7fcc0148f709a5d03bb5c9b8899c47aebb6fb71e9138"
		u8"6409")};
	static inline constexpr auto coefficient{nat_hex<bits>(u8"51953eb9618e1c9a1f929a21a0b68540eea2da725b99b315f3b8b489918ef109"
		u8"e156193951ec7e937b1652c0bd3bb1bf073573df883d2c34f1ef451fd46b503f"
		u8"00")};
	static inline constexpr auto gx{nat_hex<bits>(u8"00c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d"
		u8"3dbaa14b5e77efe75928fe1dc127a2ffa8de3348b3c1856a429bf97e7e31c2e5"
		u8"bd66")};
	static inline constexpr auto gy{nat_hex<bits>(u8"011839296a789a3bc0045c8a5fb42c7d1bd998f54449579b446817afbd17273e"
		u8"662c97ee72995ef42640c550b9013fad0761353c7086a272c24088be94769fd1"
		u8"6650")};

	// Column generators 2^(j * ceil(bits / 8)) G for j = 1..7 (stride = 66 bits).
	static inline constexpr crypto_uint<bits> comb8_x[7]{
		nat_hex<bits>(u8"013e96a576dda0043adba4a18c14758a3ef4dd8bf44c96761627f13b35d0e9d0"
			u8"8ffb06c0e9aaa3add3377f58cf21b2b29ed9b87e1d013654974a803986670f0c"
			u8"cb51"),
		nat_hex<bits>(u8"0121f4c192733b78b68630d237734773f03e5f120b9b395007e72d5b3996199d"
			u8"74a880f1c283ec7fe6d279231083582efb03daae850de7a00aac904f2d4bdf93"
			u8"14e0"),
		nat_hex<bits>(u8"00b0c231d360d31186563c500addac54b512095c33e1fada1ce997c67b87390d"
			u8"b0771c0bffa7930644f08379e46ca0ebc3bd0e1f6a1f7692de6961b51bb04bee"
			u8"80d7"),
		nat_hex<bits>(u8"008e818d28f381d8b205edff69613b962e0c77d223ef25cc1c99d9a62e4f2572"
			u8"c1617ad0f5e9a86b7104e89700d4da713cb408f3de4465f86ac4ee31e71a2864"
			u8"92ad"),
		nat_hex<bits>(u8"0180d1c4e8f90afd95f541f35ab7482929c1fa5ac4f7ec117de09728938cfa5d"
			u8"25bb60adde1eddb22c7c4c8aac605742ff2a924e5fec2ec6944a6c6119f6a1c8"
			u8"8f3c"),
		nat_hex<bits>(u8"0050a931d7a7f9e4732b34b77cc5917508fab913b8a8fb70206336afb6eb15c3"
			u8"4237a9888b1ea38c790fc44ca4e248acb39478733fcd7cab446a1bd8ce7b5a53"
			u8"c22b"),
		nat_hex<bits>(u8"004ace7e5938a3fd61c667c498876bc67855ab15945020392cd4110ae5ea0cf5"
			u8"b28df9833321626ef6bc0957bdb5a39e81aece1d19e4f380fd8aadbf4f9faf2e"
			u8"d12f")};
	static inline constexpr crypto_uint<bits> comb8_y[7]{
		nat_hex<bits>(u8"01852aea9dd1ef78ceac0ed46510e8ffd32c9fa5a19d061c235cc598a2de1425"
			u8"8d98dde053f4a962b707aadd863e9bdaba1979f15ef14c5248292bde24f8632d"
			u8"95a3"),
		nat_hex<bits>(u8"01db8c25790694a0a7f13609b0aaa56238218f52196aac8070691057771e4f3a"
			u8"8c01e83501b8cda10d951130380e83254171ae7afb5140e2bdf0f103ff6dfa8b"
			u8"51f0"),
		nat_hex<bits>(u8"014a899c6d9f1e4bff57f3a3fd63db2c0e26e55c8d2d6a5de0fd69be8f2d52e4"
			u8"6eb988e9da731938c3e3062f6084763dc2a0c0c0678064dd220a0628929839bc"
			u8"ab2f"),
		nat_hex<bits>(u8"013efdbc856e8f68bf44d4e19fc7c326fe48a16f7855c80866237196bf8f72ea"
			u8"0dcb422285dc0370689fbe726f8ce045a4038b640f2b6717760f721231cf8cdf"
			u8"1f60"),
		nat_hex<bits>(u8"000e52a42280dd01f8459c1e33f0a60d4e646cae01ef61b597b90babff8b79c2"
			u8"62cde37e24662b6a78e2f6f2f130ad94d28839361a57f2a1c9202fc4e73da7cd"
			u8"8358"),
		nat_hex<bits>(u8"00f5243ce1dbc093cd5c1d3f5a92a68d1db683ff7d05adf7b7094fb2f85a1277"
			u8"02a38a1ade63828cf75cb4684a8b894a6b058266630755b410a1a90a429056d2"
			u8"1d18"),
		nat_hex<bits>(u8"01c0d8691d6b226f96da16cf4d17fb1ba052fe243ed0617ca88903730b7fb5de"
			u8"a95a213b0b0894dd6896034dc2578202769cd02f95ba0a6a718459c5b9ef28c7"
			u8"dea9")};
};

} // namespace details
} // namespace fast_io::secure
