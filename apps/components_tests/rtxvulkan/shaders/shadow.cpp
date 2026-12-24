#include <bit>
#include <cmath>
#include <cstdint>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/shadowalpha.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtxvulkan/shaders/shared/shadow.h>

namespace Rtx
{
    namespace
    {
        /// **Every count from one to the whole word, against the masks written out.** The full word is
        /// the case a left shift leaves undefined, and the classification's row reaches it where
        /// `SHADOW_WORKGROUP + 2 * SHADOW_REACH` is 32.
        TEST(RtxShadowTest, lowBitsSetsTheCountsLowBitsUpToTheWholeWord)
        {
            EXPECT_EQ(Shaders::lowBits(1), 0x1u);
            EXPECT_EQ(Shaders::lowBits(8), 0xFFu);
            EXPECT_EQ(Shaders::lowBits(24), 0xFFFFFFu);
            EXPECT_EQ(Shaders::lowBits(31), 0x7FFFFFFFu);
            EXPECT_EQ(Shaders::lowBits(32), 0xFFFFFFFFu);
        }

        /// **The penumbra's two marks against the reach they gate.** A drawn bit takes every level of the spatial
        /// filter, whose widest step is `1 << (SHADOW_FILTER_LEVELS - 1)`, four pixels, and passes the one pixel under
        /// which a bit counts as hard; a clear ray stands past both, and is a half, the channel's width, exactly.
        ///
        /// Each weight is `exp(-3 d² / 81) = exp(-d² / 27)` rounded to the nearest float, which a double's exponential
        /// decides on every compiler: it is within an ulp of a double, a part in 2^29 of a float's, and the nine
        /// values lie at least 0.03 of a float's ulp from a midpoint between two floats, the nearest at four pixels.
        /// e^(-1/3) at three pixels is 0.716531311, whose nearest float is 0x3f376e99 where the driver had folded
        /// 0x3f376e98. One past the reach is outside the kernel.
        TEST(RtxShadowTest, theLocalKernelIsTheGaussianCorrectlyRounded)
        {
            const double width = Shaders::SHADOW_REACH + 1;
            for (std::uint32_t away = 0; away <= Shaders::SHADOW_REACH; ++away)
            {
                const double squared = static_cast<double>(away) * away;
                const auto expected = static_cast<float>(std::exp(-3.0 * squared / (width * width)));
                EXPECT_EQ(Shaders::shadowLocalWeight(away), expected) << away;
            }

            EXPECT_EQ(std::bit_cast<std::uint32_t>(Shaders::shadowLocalWeight(3)), 0x3f376e99u);
            EXPECT_EQ(Shaders::shadowLocalWeight(0), 1.0f);
            EXPECT_EQ(Shaders::shadowLocalWeight(Shaders::SHADOW_REACH + 1), 0.0f);
        }

        TEST(RtxShadowTest, theDrawnAndTheClearPenumbraStandPastEveryReach)
        {
            EXPECT_GT(Shaders::SHADOW_PENUMBRA_DRAWN, static_cast<float>(1u << (Shaders::SHADOW_FILTER_LEVELS - 1u)));
            EXPECT_GT(Shaders::SHADOW_PENUMBRA_DRAWN, 1.0f);
            EXPECT_GT(Shaders::SHADOW_PENUMBRA_CLEAR, Shaders::SHADOW_PENUMBRA_DRAWN);
            EXPECT_EQ(Shaders::SHADOW_PENUMBRA_CLEAR, 65504.0f) << "the largest finite half";
        }

        /// **The alpha carries the bit in its sign and the penumbra whole**, both marks and a radius
        /// of nought among them: closed at nought is `-0.0`, which reads closed, where `+0.0` would
        /// have read open.
        TEST(RtxShadowTest, aShadowAlphaCarriesTheBitInItsSignAndThePenumbraWhole)
        {
            for (const float penumbra :
                { 0.0f, 0.375f, Shaders::SHADOW_PENUMBRA_DRAWN, Shaders::SHADOW_PENUMBRA_CLEAR })
                for (const bool open : { false, true })
                {
                    const float alpha = Shaders::packShadowAlpha(open, penumbra);
                    EXPECT_EQ(Testing::shadowOpen(alpha), open) << penumbra;
                    EXPECT_EQ(Shaders::shadowPenumbra(alpha), penumbra) << penumbra << (open ? " open" : " closed");
                }
            EXPECT_TRUE(std::signbit(Shaders::packShadowAlpha(false, 0.0f))) << "a closed ray at nought";
        }

        /// **The lamps' share through the sixteen-bit unorm that holds it.** Where no surface has a lobe it is held as
        /// it is. Where one can, over a span of fifteen from minus fourteen to one: nought at `14 / 15`, which is step
        /// 61166 of 65535, and one at step 65535, so the shadow's black and the open light are the unorm's own; and a
        /// share a highlight's draw put at minus fourteen, the least it holds, at step nought.
        TEST(RtxShadowTest, theLampsShareIsHeldWholeAtNoughtAndOneAndBelowNoughtWhereASurfaceHasALobe)
        {
            const auto stepOf = [](const float held) { return std::lround(held * 65535.0f); };
            const auto throughTheUnorm = [&](const float share, const bool lobed) {
                return Shaders::unpackLampedShare(
                    static_cast<float>(stepOf(Shaders::packLampedShare(share, lobed))) / 65535.0f, lobed);
            };

            for (const float share : { 0.0f, 0.25f, 1.0f })
                EXPECT_EQ(Shaders::packLampedShare(share, false), share);

            EXPECT_EQ(stepOf(Shaders::packLampedShare(0.0f, true)), 61166);
            EXPECT_EQ(stepOf(Shaders::packLampedShare(1.0f, true)), 65535);
            EXPECT_EQ(stepOf(Shaders::packLampedShare(-14.0f, true)), 0);
            EXPECT_EQ(Shaders::packLampedShare(1.0f, true), 1.0f) << "which the mask pass asks an open pixel by";

            EXPECT_EQ(throughTheUnorm(1.0f, true), 1.0f);
            EXPECT_NEAR(throughTheUnorm(0.0f, true), 0.0f, 0x1p-19f) << "an ulp of 14/15, times the span";
            EXPECT_NEAR(throughTheUnorm(-3.0f, true), -3.0f, 0.5f * 15.0f / 65535.0f + 0x1p-19f) << "half a step";
        }
    }
}
