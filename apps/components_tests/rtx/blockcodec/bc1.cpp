#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/rtx/blockcodec/bc1orderings.hpp>
#include <components/rtx/blockcodec/bc1tables.hpp>

namespace Rtx {
namespace {
template <class T>
Misc::DigestWords digestOf(const std::span<const T> values) {
    Misc::HashState digest;
    digest.add(values);
    return digest.getWords();
}

Misc::DigestWords digestOf(const std::array<Bc1::ChannelMatch, 256>& matches) {
    std::vector<std::uint8_t> bytes;
    for (const Bc1::ChannelMatch& match : matches) {
        bytes.insert(bytes.end(), { match.mLow, match.mHigh, match.mError });
    }
    return digestOf(std::span<const std::uint8_t>(bytes));
}

/// Each ordering's counts, and its factors with every nought positive.
template <std::uint32_t Steps>
struct OrderingDigests {
    Misc::DigestWords mCounts{};
    Misc::DigestWords mFactors{};

    OrderingDigests() {
        std::vector<std::uint8_t> counts;
        std::vector<float> factors;
        for (const auto& ordering : Bc1::sOrderings<Steps>.mOrderings) {
            std::uint32_t counted = 0;
            for (const std::uint8_t start : ordering.mStarts) {
                counts.push_back(static_cast<std::uint8_t>(start - counted));
                counted = start;
            }
            counts.push_back(static_cast<std::uint8_t>(16 - counted));
            for (const float factor : { ordering.mHigh, ordering.mAcross, ordering.mLow }) {
                factors.push_back(factor + 0.0f);
            }
        }
        mCounts = digestOf(std::span<const std::uint8_t>(counts));
        mFactors = digestOf(std::span<const float>(factors));
    }
};

/// **The compiler makes the tables rgbcx made as it started**: each held to the digest of that one, taken before the
/// tables were the compiler's, since a block follows from them to the bit.
TEST(RtxBc1Test, theTablesAreTheOnesTheSearchWasMadeWith) {
    EXPECT_EQ(digestOf(Bc1::sMatches5<3>), (Misc::DigestWords{ 0x9d83870a278a0193, 0x909df96b75e59498 }));
    EXPECT_EQ(digestOf(Bc1::sMatches6<3>), (Misc::DigestWords{ 0xf0fa9e80d2643000, 0x30e3fa100d8367c3 }));
    EXPECT_EQ(digestOf(Bc1::sMatches5<2>), (Misc::DigestWords{ 0xd77ff61d4751896b, 0x3b32e8adfba54aa2 }));
    EXPECT_EQ(digestOf(Bc1::sMatches6<2>), (Misc::DigestWords{ 0x40df0890d2a9c391, 0x7bd8d4f26c8bfe5a }));

    EXPECT_EQ(
        digestOf(std::span<const float>(Bc1::sMidpoints5)),
        (Misc::DigestWords{ 0x3e5384f31ceb196d, 0xaa2b68bc20baf23a })
    );
    EXPECT_EQ(
        digestOf(std::span<const float>(Bc1::sMidpoints6)),
        (Misc::DigestWords{ 0xe8a8a950cde4b997, 0x281b075f38e02508 })
    );

    const OrderingDigests<3> ofFour;
    EXPECT_EQ(ofFour.mCounts, (Misc::DigestWords{ 0x353fc9beae6901a2, 0xa4985b1cd5af4cbe }));
    EXPECT_EQ(ofFour.mFactors, (Misc::DigestWords{ 0xb51997863eca7ed3, 0x83ef582e9da2c4c3 }));
    const OrderingDigests<2> ofThree;
    EXPECT_EQ(ofThree.mCounts, (Misc::DigestWords{ 0x8497e9c0eb3c579d, 0x9012fb1b51871e44 }));
    EXPECT_EQ(ofThree.mFactors, (Misc::DigestWords{ 0x21e5b9f4720320e1, 0xd15b0f490efeb0ce }));

    std::vector<std::uint16_t> likely;
    for (const auto& orderings : Bc1::sLikelyOf4) {
        likely.insert(likely.end(), orderings.begin(), orderings.end());
    }
    EXPECT_EQ(
        digestOf(std::span<const std::uint16_t>(likely)), (Misc::DigestWords{ 0x8c69b8fd3b06f065, 0x504d0f51b2031557 })
    );
    likely.clear();
    for (const auto& orderings : Bc1::sLikelyOf3) {
        likely.insert(likely.end(), orderings.begin(), orderings.end());
    }
    EXPECT_EQ(
        digestOf(std::span<const std::uint16_t>(likely)), (Misc::DigestWords{ 0xbcd414693e34856c, 0xa91cdea19d968fa6 })
    );
}

/// **An ordering is found by its counts**: eight texels at the low end, four and four at the first two steps and none
/// at the high end start their colours at texels 8, 12 and 16.
TEST(RtxBc1Test, anOrderingIsFoundByItsCounts) {
    const Bc1::Orderings<3>& ofFour = Bc1::sOrderings<3>;
    const auto& halves = ofFour.mOrderings[ofFour.mByCounts[8 + 4 * 17 + 4 * 17 * 17]];
    EXPECT_EQ(halves.mStarts, (std::array<std::uint8_t, 3>{ 8, 12, 16 }));

    // Eight at each end of three colours: the normal equations are 32 and 32 with nothing across, so each end's
    // factor is (2 / 255) / (32 x 32) x 32.
    const Bc1::Orderings<2>& ofThree = Bc1::sOrderings<2>;
    const auto& ends = ofThree.mOrderings[ofThree.mByCounts[8]];
    EXPECT_EQ(ends.mStarts, (std::array<std::uint8_t, 2>{ 8, 8 }));
    EXPECT_FLOAT_EQ(ends.mHigh, 2.0f / 255.0f / 32.0f);
    EXPECT_FLOAT_EQ(ends.mLow, 2.0f / 255.0f / 32.0f);
    EXPECT_EQ(ends.mAcross, 0.0f);

    // All sixteen a step from the low end, which fits no line.
    EXPECT_EQ(ofThree.mOrderings[ofThree.mByCounts[16 * 17]].mHigh, 0.0f);
}
} // namespace
} // namespace Rtx
