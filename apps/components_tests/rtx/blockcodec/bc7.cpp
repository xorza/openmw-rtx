#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>

#include <gtest/gtest.h>

#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/rtx/blockcodec/bc7.hpp>
#include <components/rtx/blockcodec/bc7format.hpp>
#include <components/rtx/blockcodec/blocktexels.hpp>

namespace Rtx {
namespace {
/// **The partitions are the format's**, a byte a texel as its tables print them: the digests of bc7decomp's.
TEST(RtxBc7Test, thePartitionsAreTheFormats) {
    std::array<std::uint8_t, 64 * 16> ofTwo{};
    std::array<std::uint8_t, 64 * 16> ofThree{};
    for (std::size_t partition = 0; partition < 64; ++partition) {
        for (std::size_t texel = 0; texel < 16; ++texel) {
            ofTwo[partition * 16 + texel] = Bc7::sPartitions2[partition] >> texel & 1;
            ofThree[partition * 16 + texel] = Bc7::sPartitions3[partition] >> (texel * 2) & 3;
        }
    }

    Misc::HashState two;
    two.add(std::span<const std::uint8_t>(ofTwo));
    EXPECT_EQ(two.getWords(), (Misc::DigestWords{ 0xc7d93a4a4c553413, 0xe751a4c2e953e3fa }));
    Misc::HashState three;
    three.add(std::span<const std::uint8_t>(ofThree));
    EXPECT_EQ(three.getWords(), (Misc::DigestWords{ 0x681d08b7b5859a59, 0x3fd15d2f8aa979f1 }));
}

/// **Every mode reads as bc7decomp reads it**: 256 blocks of noise a mode, held to the digest of the texels Geldreich's
/// decoder made of them. Noise names each mode's every partition, rotation and index selection.
TEST(RtxBc7Test, everyModeReadsAsItsFirstDecoderReadIt) {
    constexpr std::array sRecorded{
        Misc::DigestWords{ 0x8768fa7791e4714f, 0x53c627b31f0954e8 },
        Misc::DigestWords{ 0x91035edb3b1deb35, 0x3fb1a468185a2e03 },
        Misc::DigestWords{ 0xe501fabae294ab8e, 0xf54642b79ac4d79e },
        Misc::DigestWords{ 0xfa893188145af64e, 0xf1c6ce2dd6ee6509 },
        Misc::DigestWords{ 0x91857828224d7201, 0x242487686d552073 },
        Misc::DigestWords{ 0xee8fc818e2f259ce, 0x5de37594173fb611 },
        Misc::DigestWords{ 0xd576d17525070238, 0xc671c9bdf2454226 },
        Misc::DigestWords{ 0xef9fd543b2f05ba1, 0x2f559f6fc377509a },
    };

    // A twister of a fixed seed, whose sequence the standard states.
    std::mt19937 random(1);
    for (std::uint32_t mode = 0; mode < sRecorded.size(); ++mode) {
        Misc::HashState digest;
        for (std::uint32_t block = 0; block < 256; ++block) {
            std::array<std::uint32_t, 4> words{};
            for (std::uint32_t& word : words) {
                word = static_cast<std::uint32_t>(random());
            }
            words[0] = (words[0] & ~((2u << mode) - 1)) | 1u << mode;

            BlockTexels texels;
            decodeBc7(std::bit_cast<std::array<std::byte, 16>>(words), texels);
            digest.add(std::span<const std::uint8_t>(texels));
        }
        EXPECT_EQ(digest.getWords(), sRecorded[mode]) << "mode " << mode;
    }
}
} // namespace
} // namespace Rtx
