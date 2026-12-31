#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/bc7block.hpp>
#include <components/rtx/blockcodec/bc7.hpp>
#include <components/rtx/blockcodec/blockalpha.hpp>
#include <components/rtx/image/blockdecode.hpp>

namespace Rtx {
namespace {
std::vector<std::byte> bytesOf(std::initializer_list<std::int32_t> values) {
    std::vector<std::byte> bytes;
    for (const std::int32_t value : values) {
        bytes.push_back(static_cast<std::byte>(value));
    }
    return bytes;
}

/// **Each kind of block a file carries reads as the texels it holds**, worked by hand: a BC1
/// of red over blue in four colours; a BC2 whose endpoints come in BC1's three-colour order
/// and still read in four, its alpha a nibble a texel; a BC4 read as grey; a BC5 as red and
/// green. BC7: the mode 6 block the image tests share (`sharedBc7Block` works its texels); a mode 5 block, its
/// alpha on indices of its own and traded with red once both are interpolated; and a block of the reserved
/// mode, transparent black. A level of 6 by 5 takes four blocks and keeps the texels inside it, and a format
/// this does not decode, or blocks short of the level, writes nothing.
TEST(RtxBlockDecodeTest, eachBlockReadsAsTheTexelsItHolds) {
    // Red 0xF800 over blue 0x001F; indices 0 for the first row, 1 for the second, 2 (two
    // thirds red) for the third, 3 for the fourth.
    const std::vector<std::byte> bc1 = bytesOf({ 0x00, 0xF8, 0x1F, 0x00, 0x00, 0x55, 0xAA, 0xFF });
    std::vector<std::uint8_t> texels(16 * 4);
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc1RgbaSrgb, bc1, 4, 4, texels));
    EXPECT_EQ(
        (std::array{ texels[0], texels[1], texels[2], texels[3] }), (std::array<std::uint8_t, 4>{ 255, 0, 0, 255 })
    );
    EXPECT_EQ(
        (std::array{ texels[16], texels[17], texels[18], texels[19] }), (std::array<std::uint8_t, 4>{ 0, 0, 255, 255 })
    );
    EXPECT_EQ(texels[32], 170) << "two thirds of 255";
    EXPECT_EQ(texels[34], 85);

    // The same colour behind an alpha of 0xF for the first texel and 0x0 for the second, and
    // its endpoints swapped, which BC1 would read in three colours with a transparent fourth.
    const std::vector<std::byte> bc2
        = bytesOf({ 0x0F, 0, 0, 0, 0, 0, 0, 0, 0x1F, 0x00, 0x00, 0xF8, 0xFF, 0xFF, 0xFF, 0xFF });
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc2Unorm, bc2, 4, 4, texels));
    EXPECT_EQ(
        (std::array{ texels[0], texels[1], texels[2], texels[3] }), (std::array<std::uint8_t, 4>{ 170, 0, 85, 255 })
    ) << "index 3 in four colours: two thirds of the second endpoint, red";
    EXPECT_EQ(texels[7], 0);

    // The same swapped endpoints behind BC3's alpha, 255 and 0 with every index 2: six sevenths of 255,
    // 218.57, is 219. rgbcx read this colour in three colours, its fourth transparent black.
    const std::vector<std::byte> bc3
        = bytesOf({ 255, 0, 0x92, 0x24, 0x49, 0x92, 0x24, 0x49, 0x1F, 0x00, 0x00, 0xF8, 0xFF, 0xFF, 0xFF, 0xFF });
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc3Unorm, bc3, 4, 4, texels));
    for (std::size_t texel = 0; texel < 16; ++texel) {
        EXPECT_EQ(
            (std::array{ texels[texel * 4], texels[texel * 4 + 1], texels[texel * 4 + 2], texels[texel * 4 + 3] }),
            (std::array<std::uint8_t, 4>{ 170, 0, 85, 219 })
        ) << "texel "
          << texel;
    }

    // BC1's thirds to the nearest byte: 1:1:3 in steps, 0x0823, is 8, 4 and 24, over nought.
    const std::vector<std::byte> thirds = bytesOf({ 0x23, 0x08, 0x00, 0x00, 0x00, 0x55, 0xAA, 0xFF });
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc1RgbaUnorm, thirds, 4, 4, texels));
    EXPECT_EQ(
        (std::array{ texels[32], texels[33], texels[34], texels[35] }), (std::array<std::uint8_t, 4>{ 5, 3, 16, 255 })
    ) << "5.33, 2.67 and 16";
    EXPECT_EQ(
        (std::array{ texels[48], texels[49], texels[50], texels[51] }), (std::array<std::uint8_t, 4>{ 3, 1, 8, 255 })
    ) << "2.67, 1.33 and 8";
    // Its half, in ascending order: nought and 2:1:4, 0x1024, which is 16, 4 and 33, whose half is the tie 16.5.
    const std::vector<std::byte> half = bytesOf({ 0x00, 0x00, 0x24, 0x10, 0x00, 0x55, 0xAA, 0xFF });
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc1RgbaUnorm, half, 4, 4, texels));
    EXPECT_EQ(
        (std::array{ texels[32], texels[33], texels[34], texels[35] }), (std::array<std::uint8_t, 4>{ 8, 2, 17, 255 })
    );
    EXPECT_EQ(
        (std::array{ texels[48], texels[49], texels[50], texels[51] }), (std::array<std::uint8_t, 4>{ 0, 0, 0, 0 })
    ) << "the hole";

    // BC4's ramp of eight, 200 down to 100, in red, and its ramp of six, 10 up to 31, in green: the first texel takes
    // index 2 and the second 5, 0b101'010.
    const std::vector<std::byte> ramps = bytesOf({ 200, 100, 0x2A, 0, 0, 0, 0, 0, 10, 31, 0x2A, 0, 0, 0, 0, 0 });
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc5Unorm, ramps, 4, 4, texels));
    EXPECT_EQ((std::array{ texels[0], texels[4] }), (std::array<std::uint8_t, 2>{ 186, 143 }))
        << "(6 x 200 + 100) / 7, 185.71, and (3 x 200 + 4 x 100) / 7, 142.86";
    EXPECT_EQ((std::array{ texels[1], texels[5] }), (std::array<std::uint8_t, 2>{ 14, 27 }))
        << "(4 x 10 + 31) / 5, 14.2, and (10 + 4 x 31) / 5, 26.8";
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc4Unorm, std::span(ramps).first(8), 4, 4, texels));
    EXPECT_EQ((std::array{ texels[0], texels[1], texels[4] }), (std::array<std::uint8_t, 3>{ 186, 186, 143 }));

    const std::vector<std::byte> bc4 = bytesOf({ 200, 100, 0, 0, 0, 0, 0, 0 });
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc4Unorm, bc4, 4, 4, texels));
    EXPECT_EQ(
        (std::array{ texels[0], texels[1], texels[2], texels[3] }), (std::array<std::uint8_t, 4>{ 200, 200, 200, 255 })
    );

    const std::vector<std::byte> bc5 = bytesOf({ 200, 100, 0, 0, 0, 0, 0, 0, 30, 10, 0, 0, 0, 0, 0, 0 });
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc5Unorm, bc5, 4, 4, texels));
    EXPECT_EQ(
        (std::array{ texels[0], texels[1], texels[2], texels[3] }), (std::array<std::uint8_t, 4>{ 200, 30, 0, 255 })
    );

    const std::array<std::byte, 16> mode6 = Testing::sharedBc7Block();
    std::array<std::uint8_t, 64> decoded{};
    decodeBc7(mode6, decoded);
    EXPECT_EQ(decoded, Testing::sharedBc7Texels()) << "endpoints at weights 0 and 64, and 8's 34 between";
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc7Srgb, mode6, 4, 4, texels));
    EXPECT_TRUE(std::equal(texels.begin(), texels.end(), decoded.begin())) << "a level of one block";

    // Mode 5, rotation 1: red 0 and 127, seven bits widened as `(c << 1) | (c >> 6)` to 0 and 255; green 64 to
    // 129 at both ends; blue 0; alpha 10 and 250. The second texel takes colour index 2 (a weight of 43) and
    // alpha index 1 (21): red `(43 × 255 + 32) >> 6 = 10997 >> 6 = 171`, alpha `(43 × 10 + 21 × 250 + 32) >>
    // 6 = 5712 >> 6 = 89`, then the two traded. The first texel, both indices nought, is red 0 and alpha 10
    // traded.
    std::array<std::uint32_t, 16> colourIndices{};
    std::array<std::uint32_t, 16> alphaIndices{};
    colourIndices[1] = 2;
    alphaIndices[1] = 1;
    decodeBc7(Testing::bc7Mode5(1, { 0, 64, 0 }, { 127, 64, 0 }, 10, 250, colourIndices, alphaIndices), decoded);
    EXPECT_EQ(
        (std::array{ decoded[0], decoded[1], decoded[2], decoded[3] }), (std::array<std::uint8_t, 4>{ 10, 129, 0, 0 })
    );
    EXPECT_EQ(
        (std::array{ decoded[4], decoded[5], decoded[6], decoded[7] }), (std::array<std::uint8_t, 4>{ 89, 129, 0, 171 })
    );

    // A first byte of nought names no mode: the reserved mode, which decodes to nothing at all.
    std::array<std::byte, 16> reserved{};
    reserved[1] = std::byte{ 0xFF };
    decoded.fill(7);
    decodeBc7(reserved, decoded);
    EXPECT_EQ(decoded, (std::array<std::uint8_t, 64>{})) << "transparent black";

    // Two blocks across and two down, the second column's red and the second row's blue.
    std::vector<std::byte> four = bc1;
    for (const std::byte* block : { bc1.data(), bc1.data(), bc1.data() }) {
        four.insert(four.end(), block, block + 8);
    }
    std::vector<std::uint8_t> level(6 * 5 * 4, 7);
    ASSERT_TRUE(decodeBlocks(TextureFormat::Bc1RgbaUnorm, four, 6, 5, level));
    EXPECT_EQ(level[(0 * 6 + 5) * 4], 255) << "the sixth texel of the first row, in the second block";
    EXPECT_EQ(level[(4 * 6 + 0) * 4], 255) << "the fifth row, the first of the lower blocks, index 0";
    EXPECT_EQ(level[(1 * 6 + 5) * 4 + 2], 255) << "the second row's last texel, index 1, blue";

    std::vector<std::uint8_t> untouched(16 * 4, 7);
    EXPECT_FALSE(decodeBlocks(TextureFormat::Rgba8Srgb, bc1, 4, 4, untouched));
    EXPECT_FALSE(decodeBlocks(TextureFormat::Unnamed, bc1, 4, 4, untouched));
    EXPECT_FALSE(decodeBlocks(TextureFormat::Bc3Unorm, bc1, 4, 4, untouched)) << "half a BC3 block";
    EXPECT_FALSE(decodeBlocks(TextureFormat::Bc1RgbaSrgb, {}, 0, 4, untouched))
        << "a level of no texels, whose first block is not there to read";
    EXPECT_EQ(untouched, std::vector<std::uint8_t>(16 * 4, 7));
}

/// **BC3's alpha is each entry's fraction rounded to the nearest byte, through both readers of it**: over all
/// 65,536 pairs of endpoints, a block whose first eight texels take the palette's eight entries in order. The
/// first above the second, sevenths; else fifths, then nought and full outright. `decodeBlocks` writes what
/// `decodeBc3Alpha` reads, so the cover and an image shown as it is cannot part.
TEST(RtxBlockDecodeTest, bc3AlphaIsEachFractionRoundedThroughBothReaders) {
    // Indices 0 to 7 in the first eight texels, three bits each from the bottom: 0o76543210 is 0xFAC688.
    std::array<std::byte, 16> block{};
    block[2] = std::byte{ 0x88 };
    block[3] = std::byte{ 0xC6 };
    block[4] = std::byte{ 0xFA };

    std::uint32_t differing = 0;
    std::array<std::uint8_t, 64> texels{};
    for (std::uint32_t first = 0; first < 256; ++first) {
        for (std::uint32_t second = 0; second < 256; ++second) {
            block[0] = static_cast<std::byte>(first);
            block[1] = static_cast<std::byte>(second);

            std::array<std::uint8_t, 8> expected{ static_cast<std::uint8_t>(first), static_cast<std::uint8_t>(second) };
            const std::uint32_t steps = first > second ? 7 : 5;
            for (std::uint32_t i = 1; i < steps; ++i) {
                expected[i + 1]
                    = static_cast<std::uint8_t>((2 * ((steps - i) * first + i * second) + steps) / (2 * steps));
            }
            if (steps == 5) {
                expected[6] = 0;
                expected[7] = 255;
            }

            BlockAlpha alpha{};
            decodeBc3Alpha(std::span(block).first<8>(), alpha);
            decodeBlocks(TextureFormat::Bc3Unorm, block, 4, 4, texels);
            for (std::size_t entry = 0; entry < 8; ++entry) {
                if (alpha[entry] != expected[entry] || texels[entry * 4 + 3] != expected[entry]) {
                    ++differing;
                }
            }
            for (std::size_t texel = 8; texel < 16; ++texel) {
                if (alpha[texel] != first || texels[texel * 4 + 3] != first) {
                    ++differing;
                }
            }
        }
    }
    EXPECT_EQ(differing, 0u);

    // One pair by hand, so the sweep's own arithmetic is held to something: 255 over 0 in sevenths.
    block[0] = std::byte{ 255 };
    block[1] = std::byte{ 0 };
    BlockAlpha alpha{};
    decodeBc3Alpha(std::span(block).first<8>(), alpha);
    EXPECT_EQ(
        (std::array{ alpha[0], alpha[1], alpha[2], alpha[3], alpha[4], alpha[5], alpha[6], alpha[7] }),
        (std::array<std::uint8_t, 8>{ 255, 0, 219, 182, 146, 109, 73, 36 })
    ) << "218.57, 182.14, 145.71, 109.29, 72.86 and 36.43";

    // BC2's nibbles 0 to 15 in texel order, each times seventeen.
    const std::array<std::byte, 8> nibbles{ std::byte{ 0x10 }, std::byte{ 0x32 }, std::byte{ 0x54 }, std::byte{ 0x76 },
        std::byte{ 0x98 }, std::byte{ 0xBA }, std::byte{ 0xDC }, std::byte{ 0xFE } };
    decodeBc2Alpha(nibbles, alpha);
    for (std::size_t texel = 0; texel < 16; ++texel) {
        EXPECT_EQ(alpha[texel], texel * 17) << "texel " << texel;
    }
}
} // namespace
} // namespace Rtx
