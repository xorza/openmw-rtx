#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include <gtest/gtest.h>

#include <smhasher/MurmurHash3.h>

#include <components/misc/digestwords.hpp>

namespace Misc {
namespace {
/// Every length up to two blocks and one byte of a third, so that each byte of a last block is met and none of it too.
/// The content keys of every store and the shader tree's digest are made of these.
TEST(MurmurHash3Test, everyLengthHashesToWhatTheContentKeysWereMadeOf) {
    constexpr DigestWords seed{ 0x0123456789abcdef, 0xfedcba9876543210 };
    constexpr std::array expected{
        DigestWords{ 0x03bc00795ad0f097, 0xa2c28ee76a1f820d },
        DigestWords{ 0x646e1229afbab909, 0xe3cf275888ae3829 },
        DigestWords{ 0x086857e096ab9ef9, 0xdade1a736304879e },
        DigestWords{ 0xe840195347af55a6, 0xdb92999bed7e758a },
        DigestWords{ 0x27bc370079399d20, 0x51552997e07ed96d },
        DigestWords{ 0xc38ba444f37f980b, 0x08e835e4b9587734 },
        DigestWords{ 0xc0efdb05ed4a6e32, 0xf6567ba29f0b4cf1 },
        DigestWords{ 0xd826b1d1a523cf4e, 0xc49f3cd672504a5f },
        DigestWords{ 0x14e89cddb0077687, 0xd0204385d03761e0 },
        DigestWords{ 0x8d52ad0f3ecbc7ff, 0x2a27fd7453787206 },
        DigestWords{ 0x24818da5bce7f9b5, 0xb0955cf47bb650a3 },
        DigestWords{ 0x48d4e93dfa664a8b, 0xb1569bb194f558ec },
        DigestWords{ 0x32ba379658597f50, 0x3ad664d80ef91fca },
        DigestWords{ 0x11ba54eddd1a2091, 0x491767593abce9a3 },
        DigestWords{ 0xe97dff304d179993, 0x2dbc814adfc00a24 },
        DigestWords{ 0x8ad6459eaf9dafad, 0xeecbc915cabaae0e },
        DigestWords{ 0x2891e4dae6d60757, 0x6cb9b83edcf2ee7c },
        DigestWords{ 0x1184150107acd2f4, 0xafdb319276a92b07 },
        DigestWords{ 0x4f27ee860b3d7c3b, 0x37c8409157141ef5 },
        DigestWords{ 0xdd87865f50ba5ca8, 0x0c65fea1d357b01d },
        DigestWords{ 0x61a59d68b3477b9c, 0x1b06f7ddabd26366 },
        DigestWords{ 0xab095d17e35770e3, 0x3b83d689eadc27f2 },
        DigestWords{ 0x1ddef949f342d604, 0xd712e17c41c27a00 },
        DigestWords{ 0xdd40679d85240f8b, 0x6824a687896b79ce },
        DigestWords{ 0x739180e343553a6c, 0x6e6468071d94a1d9 },
        DigestWords{ 0x1825533266f1ca59, 0x4e9f1867d15d64fe },
        DigestWords{ 0xebe3325d9be9d86f, 0xe034721ff531aacd },
        DigestWords{ 0x0063af9d0e3ab4ca, 0xaece6fad5ea46eee },
        DigestWords{ 0xbec6d0070e8f460f, 0x18722ae84eaf96fe },
        DigestWords{ 0xb9b5f837776762b1, 0xc89ae24d4e92bcfa },
        DigestWords{ 0x4ba20fbb9127e9b1, 0x1dde70c1c80618a5 },
        DigestWords{ 0x8e805faad9d030f0, 0x8e37cdd9a57c7702 },
        DigestWords{ 0xdb3341d1c0e70e43, 0x4678b84c6025d50e },
        DigestWords{ 0x85fe9c8259c2a05b, 0x89b391ff7f6fc395 },
    };

    std::array<std::byte, expected.size()> bytes{};
    for (std::size_t at = 0; at < bytes.size(); ++at) {
        bytes[at] = static_cast<std::byte>(at * 37 + 129);
    }
    for (std::size_t length = 0; length < expected.size(); ++length) {
        DigestWords hash{};
        MurmurHash3_x64_128(bytes.data(), static_cast<std::int32_t>(length), seed.data(), hash.data());
        EXPECT_EQ(hash, expected[length]) << length << " bytes";
    }
}
} // namespace
} // namespace Misc
