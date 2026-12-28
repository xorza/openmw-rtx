#include <limits>
#include <optional>

#include <gtest/gtest.h>

#include <components/rtxvulkan/present/hdrdisplay.hpp>

namespace Rtx
{
    namespace
    {
        /// **White is where the system keeps it.** Windows says 2.5 for its SDR white of 200 nits, 2.5 × 80, and a
        /// picture is written there; Wayland scales the picture itself, against 203 whatever it says. The headroom
        /// is the display's over either: 1000 nits over 200 is five.
        TEST(RtxHdrDisplayTest, whiteIsTheSystemsOwn)
        {
            const HdrReport report{ .mEnabled = true, .mWhiteLevel = 2.5f, .mHeadroom = 5.0f };

            const std::optional<HdrDisplay> absolute = hdrDisplayOf(report, NitScale::Absolute);
            ASSERT_TRUE(absolute.has_value());
            EXPECT_EQ(absolute->mWhiteNits, 200.0f);
            EXPECT_EQ(absolute->mHeadroom, 5.0f);
            EXPECT_EQ(absolute->getPeakNits(), 1000.0f);

            const std::optional<HdrDisplay> relative = hdrDisplayOf(report, NitScale::Relative);
            ASSERT_TRUE(relative.has_value());
            EXPECT_EQ(relative->mWhiteNits, 203.0f);
            EXPECT_EQ(relative->mHeadroom, 5.0f);
        }

        /// A headroom past what PQ says, 10000 nits, is held to it: 10000 over a white of 200 is fifty.
        TEST(RtxHdrDisplayTest, theHeadroomEndsWherePqDoes)
        {
            const HdrReport report{ .mEnabled = true, .mWhiteLevel = 2.5f, .mHeadroom = 80.0f };
            const std::optional<HdrDisplay> held = hdrDisplayOf(report, NitScale::Absolute);
            ASSERT_TRUE(held.has_value());
            EXPECT_EQ(held->mHeadroom, 50.0f);
        }

        /// **A display that shows nothing over white is an SDR one**, and so is one whose figures are none.
        TEST(RtxHdrDisplayTest, aDisplayWithNothingOverWhiteIsNone)
        {
            constexpr float nan = std::numeric_limits<float>::quiet_NaN();
            constexpr float infinity = std::numeric_limits<float>::infinity();
            for (const HdrReport& report : {
                     HdrReport{},
                     HdrReport{ .mEnabled = false, .mWhiteLevel = 2.5f, .mHeadroom = 5.0f },
                     HdrReport{ .mEnabled = true, .mWhiteLevel = 2.5f, .mHeadroom = 1.0f },
                     HdrReport{ .mEnabled = true, .mWhiteLevel = 2.5f, .mHeadroom = 0.0f },
                     HdrReport{ .mEnabled = true, .mWhiteLevel = 0.0f, .mHeadroom = 5.0f },
                     HdrReport{ .mEnabled = true, .mWhiteLevel = -1.0f, .mHeadroom = 5.0f },
                     HdrReport{ .mEnabled = true, .mWhiteLevel = nan, .mHeadroom = 5.0f },
                     HdrReport{ .mEnabled = true, .mWhiteLevel = infinity, .mHeadroom = 5.0f },
                     HdrReport{ .mEnabled = true, .mWhiteLevel = 2.5f, .mHeadroom = nan },
                     HdrReport{ .mEnabled = true, .mWhiteLevel = 2.5f, .mHeadroom = infinity },
                     // A white already at PQ's end leaves nothing over it.
                     HdrReport{ .mEnabled = true, .mWhiteLevel = 125.0f, .mHeadroom = 5.0f },
                 })
                EXPECT_FALSE(hdrDisplayOf(report, NitScale::Absolute).has_value())
                    << report.mEnabled << ' ' << report.mWhiteLevel << ' ' << report.mHeadroom;
        }

        /// No window has no properties, and no HDR.
        TEST(RtxHdrDisplayTest, noWindowHasNone)
        {
            EXPECT_FALSE(readHdrDisplay(nullptr).has_value());
        }
    }
}
