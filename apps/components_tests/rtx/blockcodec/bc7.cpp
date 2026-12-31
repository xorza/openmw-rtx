#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/rtx/blockcodec/bc7.hpp>
#include <components/rtx/blockcodec/bc7format.hpp>
#include <components/rtx/blockcodec/bc7tables.hpp>
#include <components/rtx/blockcodec/blocktexels.hpp>

namespace Rtx {
namespace {
template <class T>
Misc::DigestWords digestOf(const std::vector<T>& values) {
    Misc::HashState digest;
    digest.add(std::span<const T>(values));
    return digest.getWords();
}

/// A byte's match for each choice of parity bits, then the next byte's.
template <std::size_t Mode>
Misc::DigestWords digestOfMatches() {
    std::vector<std::uint16_t> values;
    for (std::size_t value = 0; value < 256; ++value) {
        for (const auto& matches : Bc7::sMatches<Mode>) {
            values.insert(values.end(), { matches[value].mError, matches[value].mLow, matches[value].mHigh });
        }
    }
    return digestOf(values);
}

template <std::size_t Mode>
Misc::DigestWords digestOfMidpoints() {
    std::vector<float> values;
    for (const auto& ofParity : Bc7::sMidpoints<Mode>) {
        values.insert(values.end(), ofParity.begin(), ofParity.end());
    }
    return digestOf(values);
}

template <std::uint32_t Bits>
Misc::DigestWords digestOfFitWeights() {
    std::vector<float> values;
    for (const std::array<float, 4>& weights : Bc7::sFitWeights<Bits>) {
        values.insert(values.end(), weights.begin(), weights.end());
    }
    return digestOf(values);
}

/// **The compiler makes the tables bc7enc made as it started**, and the weights it states: each held to the digest of
/// that one, taken before the tables were the compiler's, since a block follows from them to the bit.
TEST(RtxBc7Test, theTablesAreTheOnesTheSearchWasMadeWith) {
    EXPECT_EQ(digestOfMatches<1>(), (Misc::DigestWords{ 0x622816333857bf43, 0x60b090d5e6a7d9a0 }));
    EXPECT_EQ(digestOfMatches<7>(), (Misc::DigestWords{ 0x9008b379fdbffd7c, 0xbd79f2b79b7227df }));

    EXPECT_EQ(digestOfMidpoints<1>(), (Misc::DigestWords{ 0xa90cdf0bcf8cf9cb, 0xc3aae4a178b66e81 }));
    EXPECT_EQ(digestOfMidpoints<5>(), (Misc::DigestWords{ 0x857ef4abf7caaa05, 0xb718c1c79393ee3d }));
    EXPECT_EQ(digestOfMidpoints<7>(), (Misc::DigestWords{ 0xdfed81b89ec5b54a, 0x8be7a6f0115ffc14 }));

    EXPECT_EQ(digestOfFitWeights<2>(), (Misc::DigestWords{ 0xc1c2fd1b434cd29e, 0xfa4b7040e4b10fe5 }));
    EXPECT_EQ(digestOfFitWeights<3>(), (Misc::DigestWords{ 0x66ce97cebf344483, 0x40ed336ec8523f62 }));
    EXPECT_EQ(digestOfFitWeights<4>(), (Misc::DigestWords{ 0x205c66dfddc0469f, 0x32823525344679cc }));
}

/// **A mode asked for alone makes any block**, one with no alpha in it too, which bc7enc's search left unmade in mode
/// 5. A block's mode is the place of its first one. Seven bits spell 129 as 64, whose highest bit comes again below.
TEST(RtxBc7Test, aModeAloneMakesAnOpaqueBlockAndOneWithAnAlpha) {
    for (const std::uint8_t alpha : { std::uint8_t{ 255 }, std::uint8_t{ 77 } }) {
        SCOPED_TRACE(std::int32_t{ alpha });
        BlockTexels texels;
        for (std::size_t at = 0; at < texels.size(); ++at) {
            texels[at] = at % 4 == 3 ? alpha : 129;
        }
        std::array<std::byte, 16> block{};
        encodeBc7(texels, Bc7Modes::Mode5Alone, Bc7Error::EachChannel, block);
        EXPECT_EQ(std::to_integer<std::int32_t>(block[0]) & 0x3F, 0x20);
        BlockTexels read;
        decodeBc7(block, read);
        EXPECT_EQ(read, texels);

        encodeBc7(texels, Bc7Modes::Mode6Alone, Bc7Error::EachChannel, block);
        EXPECT_EQ(std::to_integer<std::int32_t>(block[0]) & 0x7F, 0x40);
    }
}

/// **A block of one colour is weighed as a reader has it.** Mode 7 spells each end in six bits, below which a reader
/// repeats the highest two: weighed without them, as bc7enc does, an exact block was passed over for one a step off.
TEST(RtxBc7Test, aBlockOfOneColourIsWeighedAsItIsRead) {
    for (const std::array<std::uint8_t, 4>& colour :
        { std::array<std::uint8_t, 4>{ 40, 161, 105, 162 }, std::array<std::uint8_t, 4>{ 33, 66, 99, 132 } }) {
        SCOPED_TRACE(std::int32_t{ colour[0] });
        BlockTexels texels;
        for (std::size_t at = 0; at < texels.size(); ++at) {
            texels[at] = colour[at % 4];
        }
        for (const Bc7Error error : { Bc7Error::EachChannel, Bc7Error::LumaAndChroma }) {
            std::array<std::byte, 16> block{};
            encodeBc7(texels, Bc7Modes::Every, error, block);
            EXPECT_EQ(std::to_integer<std::int32_t>(block[0]), 0x80) << "not in mode 7";
            BlockTexels read;
            decodeBc7(block, read);
            EXPECT_EQ(read, texels);
        }
    }
}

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
