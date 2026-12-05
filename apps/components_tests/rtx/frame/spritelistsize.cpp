#include <cstdint>
#include <limits>
#include <optional>

#include <gtest/gtest.h>

#include <components/rtx/frame/spritelistsize.hpp>

namespace Rtx
{
    namespace
    {
        /// A frame's tiles at 1920x1080, which is 120 by 68 at a sixteen-pixel tile.
        constexpr std::uint32_t sTiles = 120 * 68;

        /// The buffer holds the starts and the capacity, and the pass is told the capacity alone.
        ///
        /// **The two halves of one number, and a test that they stay that.** A buffer sized from one
        /// figure and a capacity taken from another is a dispatch past the end of an allocation.
        TEST(RtxSpriteListSizeTest, theBufferHoldsTheStartsAndTheCapacityTogether)
        {
            SpriteListSize size;
            size.sizeFor(sTiles, 4096, std::nullopt);

            EXPECT_EQ(size.getEntries(), std::uint64_t{ sTiles } + 1 + size.getCapacity());
            EXPECT_EQ(size.getBytes(), size.getEntries() * sizeof(std::uint32_t));
        }

        /// Twice the last report to land and the share of the tiles for every sprite it did not count, and the
        /// mark never gives ground.
        ///
        /// **Hand-computed.** 4,096 sprites over 8,160 tiles is 33,423,360, and one tile in `sUncountedShare`
        /// of that is 522,240 — what a copy nothing has reported to gets. A report of 600,000 that counted
        /// them all then asks for twice that, 1,200,000; a report of one asks for two, and a frame with no
        /// sprites for none, which the mark already holds.
        TEST(RtxSpriteListSizeTest, theMarkFollowsTheShareUntilAReportAndTheReportAfter)
        {
            using Report = SpriteListSize::Report;
            constexpr std::uint32_t sSprites = 4096;
            constexpr auto sShare
                = static_cast<std::uint32_t>(std::uint64_t{ sSprites } * sTiles / SpriteListSize::sUncountedShare);
            static_assert(sShare == 522240, "the share is not what the case says it is");

            SpriteListSize size;
            EXPECT_EQ(size.getCapacity(), 0u) << "a copy nothing has sized";

            size.sizeFor(sTiles, sSprites, std::nullopt);
            EXPECT_EQ(size.getCapacity(), sShare) << "the first frame takes the share";

            size.sizeFor(sTiles, sSprites, Report{ .mEntries = 600000, .mSprites = sSprites });
            EXPECT_EQ(size.getCapacity(), 1200000u) << "a report is doubled";

            size.sizeFor(sTiles, sSprites, Report{ .mEntries = 1, .mSprites = sSprites });
            EXPECT_EQ(size.getCapacity(), 1200000u) << "a quiet frame gave the room back";

            size.sizeFor(sTiles, 0, Report{});
            EXPECT_EQ(size.getCapacity(), 1200000u) << "a frame with no sprites gave the room back";
        }

        /// **A sprite no landed report has counted is given the share, whenever it arrives**: the first report
        /// lands on a frame with no sprite, and a cell arrives with its emitters in one frame, two frames
        /// ahead of the report that counts them.
        ///
        /// **Hand-computed**, a tile in 64 being 127.5 entries a sprite over 8,160 tiles. No sprites and a
        /// report of none is no room. 64 sprites then, none of them counted, are 64 x 8,160 / 64 = 8,160. A
        /// report of 5,000 that counted the 64 is 10,000. 96 sprites over that report, 32 of them new, are
        /// 10,000 + 32 x 8,160 / 64 = 14,080, and over half the tiles 10,000 + 32 x 4,080 / 64 = 12,040. A
        /// frame whose report is in flight is held against the last that landed: the same 96 ask the same, and
        /// 128 ask 10,000 + 64 x 8,160 / 64 = 18,160. A report of 6,000 asks 12,000 where it counted all 96,
        /// 12,000 + 4,080 = 16,080 where it counted 64, and 12,000 of a frame with fewer than it counted.
        TEST(RtxSpriteListSizeTest, aSpriteNoReportHasCountedIsGivenTheShare)
        {
            using Report = SpriteListSize::Report;

            SpriteListSize size;
            size.sizeFor(sTiles, 0, Report{});
            EXPECT_EQ(size.getCapacity(), 0u) << "no sprite, and a report of none";

            size.sizeFor(sTiles, 64, Report{});
            EXPECT_EQ(size.getCapacity(), 8160u) << "the first sprites, after a report had landed";

            const Report counted64{ .mEntries = 5000, .mSprites = 64 };
            size.sizeFor(sTiles, 64, counted64);
            EXPECT_EQ(size.getCapacity(), 10000u) << "counted, they are given nothing over their report";

            SpriteListSize halved = size;
            halved.sizeFor(sTiles / 2, 96, counted64);
            EXPECT_EQ(halved.getCapacity(), 12040u) << "the share is of the tiles";

            size.sizeFor(sTiles, 96, counted64);
            EXPECT_EQ(size.getCapacity(), 14080u) << "32 arrived in one frame";

            SpriteListSize waiting = size;
            waiting.sizeFor(sTiles, 128, std::nullopt);
            EXPECT_EQ(waiting.getCapacity(), 18160u) << "64 uncounted by the last report to land";

            size.sizeFor(sTiles, 96, std::nullopt);
            EXPECT_EQ(size.getCapacity(), 14080u) << "the same 32 are not given room twice";

            SpriteListSize all;
            all.sizeFor(sTiles, 96, Report{ .mEntries = 6000, .mSprites = 96 });
            EXPECT_EQ(all.getCapacity(), 12000u) << "a report that counted every sprite";
            SpriteListSize some;
            some.sizeFor(sTiles, 96, Report{ .mEntries = 6000, .mSprites = 64 });
            EXPECT_EQ(some.getCapacity(), 16080u) << "the same report of 32 fewer";
            SpriteListSize fewer;
            fewer.sizeFor(sTiles, 4, Report{ .mEntries = 6000, .mSprites = 8 });
            EXPECT_EQ(fewer.getCapacity(), 12000u) << "fewer sprites than the report counted ask nothing more";
        }

        /// Neither the share nor the report can carry the mark past the cap or round the top.
        ///
        /// **The whole reason the mark is capped and the arithmetic is sixty-four bits wide.** A share of the
        /// tiles is a product of two counts and twice a report doubles a number the device wrote; in thirty-two
        /// bits each wraps to something smaller, which would size the buffer under a capacity that did not shrink
        /// with it. Past the cap a frame is drawn by walking every sprite, which is slow and right.
        TEST(RtxSpriteListSizeTest, nothingCarriesTheMarkPastTheCapOrRoundTheTop)
        {
            using Report = SpriteListSize::Report;
            constexpr std::uint32_t sMost = std::numeric_limits<std::uint32_t>::max();

            // 4,000,000 sprites over 8,160 tiles is 32,640,000,000, which is past a `uint32` before
            // the share is taken and 510,000,000 after it — itself past the cap.
            SpriteListSize byShare;
            byShare.sizeFor(sTiles, 4000000, std::nullopt);
            EXPECT_EQ(byShare.getCapacity(), SpriteListSize::sMostEntries) << "the share went round";

            // Doubling this wraps to 2,147,483,646 in thirty-two bits, which is smaller than the
            // report itself.
            SpriteListSize byReport;
            byReport.sizeFor(sTiles, 0, Report{ .mEntries = 0x8000'0000u + 1u, .mSprites = 0 });
            EXPECT_EQ(byReport.getCapacity(), SpriteListSize::sMostEntries) << "the doubling went round";

            // And the widest of everything at once, which is what says the sum below cannot wrap.
            SpriteListSize byBoth;
            byBoth.sizeFor(sMost, sMost, Report{ .mEntries = sMost, .mSprites = 0 });
            EXPECT_EQ(byBoth.getCapacity(), SpriteListSize::sMostEntries);
            EXPECT_EQ(byBoth.getEntries(), std::uint64_t{ sMost } + 1 + SpriteListSize::sMostEntries)
                << "the length is the starts and the capacity, in sixty-four bits";
        }
    }
}
