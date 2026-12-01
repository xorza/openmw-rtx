#include <cstdint>

#include <gtest/gtest.h>

#include <components/rtx/frame/historylength.hpp>

namespace Rtx
{
    namespace
    {
        /// **A history is a span of time over a smoothed frame time**, NRD's low pass. With no clock a frame is a
        /// sixtieth, so a quarter of a second is 15 frames and half of one 30. One frame of a thirtieth moves the
        /// smoothed time by a thirteenth of the step, the previous rate's sixty times 0.2 spreading it over twelve
        /// frames more: `1/60 + (1/30 - 1/60) / 13` = 0.017949, so a quarter of a second is 13.93 frames, rounded
        /// to 14. Held at a thirtieth it settles to 7.5, rounded up to 8; a frame no clock measured moves nothing,
        /// and a span shorter than a frame keeps one.
        TEST(RtxHistoryLengthTest, aHistoryIsASpanOfTimeOverASmoothedFrameTime)
        {
            HistoryLength length;
            EXPECT_EQ(length.framesIn(0.25f), 15.0f);
            EXPECT_EQ(length.framesIn(0.5f), 30.0f) << "the span matters";

            length.advance(1.0f / 30.0f);
            EXPECT_EQ(length.framesIn(0.25f), 14.0f) << "one slow frame moves it by a thirteenth";
            length.advance(0.0f);
            EXPECT_EQ(length.framesIn(0.25f), 14.0f) << "a frame no clock measured moves nothing";

            for (std::uint32_t frame = 0; frame < 200; ++frame)
                length.advance(1.0f / 30.0f);
            EXPECT_EQ(length.framesIn(0.25f), 8.0f) << "a quarter of a second at thirty frames";

            EXPECT_EQ(length.framesIn(0.001f), 1.0f) << "a span shorter than a frame keeps one";
        }

        /// **A layer's history is its span in frames and thirty-two at the most** (`LAYER_HISTORY_SECONDS`,
        /// `ACCUMULATE_FRAMES`): 32/60 of a second is 32 frames with no clock, a sixtieth a frame, as the layers
        /// kept at any rate; settled at thirty frames a second 16, and at twelve 6.4, rounded to 6. At a hundred
        /// and twenty the span is 64 frames, which the cap holds to 32, where the bounce's span, with no cap, keeps
        /// its 30.
        TEST(RtxHistoryLengthTest, aLayersHistoryIsItsSpanAndThirtyTwoFramesAtTheMost)
        {
            const auto settledAt = [](const float rate) {
                HistoryLength length;
                for (std::uint32_t frame = 0; frame < 400; ++frame)
                    length.advance(1.0f / rate);
                return length;
            };

            EXPECT_EQ(HistoryLength{}.layerFramesIn(Shaders::LAYER_HISTORY_SECONDS), 32.0f) << "no clock";
            EXPECT_EQ(settledAt(60.0f).layerFramesIn(Shaders::LAYER_HISTORY_SECONDS), 32.0f);
            EXPECT_EQ(settledAt(30.0f).layerFramesIn(Shaders::LAYER_HISTORY_SECONDS), 16.0f);
            EXPECT_EQ(settledAt(12.0f).layerFramesIn(Shaders::LAYER_HISTORY_SECONDS), 6.0f);
            EXPECT_EQ(settledAt(120.0f).framesIn(Shaders::LAYER_HISTORY_SECONDS), 64.0f) << "the span alone";
            EXPECT_EQ(settledAt(120.0f).layerFramesIn(Shaders::LAYER_HISTORY_SECONDS), 32.0f) << "and the cap";
            EXPECT_EQ(settledAt(120.0f).framesIn(Shaders::ACCUMULATE_SECONDS), 30.0f) << "the bounce's has none";
        }
    }
}
