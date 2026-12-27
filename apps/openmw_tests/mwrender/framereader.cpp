#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <MyGUI_ITexture.h>

#include <apps/components_tests/rtx/support/guiinstance.hpp>
#include <apps/openmw/mwrender/rtx/frame/framereader.hpp>
#include <components/rtx/options/frameextents.hpp>

namespace MWRender
{
    namespace
    {
        /// **A frozen frame is written whole through one texture's lock, bottom row first, and nothing is kept of
        /// it.** Before a frame was traced the texture is one black texel. A frame 2 by 2 whose rows are 1..8 and
        /// 9..16 is lent 2 by 2 and filled 9..16 then 1..8; frozen again at that size it is written into the slot it
        /// has, and at another size into a new one. A read that comes back short leaves what was frozen.
        TEST(RtxFrameReaderTest, aFrozenFrameIsWrittenThroughOneTexturesLockBottomRowFirst)
        {
            Rtx::Testing::GuiInstance gui;
            Rtx::Testing::CountingRenderer& renderer = gui.getRenderer();
            FrameReader reader;

            renderer.mExtents = Rtx::FrameExtents{};
            const std::uint32_t askedBefore = renderer.mGuiAsked;
            const std::uint32_t sentBefore = renderer.mGuiSent;
            MyGUI::ITexture& frozen = reader.freeze(renderer, gui.getRenderManager());
            EXPECT_EQ(frozen.getWidth(), 1);
            EXPECT_EQ(frozen.getHeight(), 1);
            EXPECT_EQ(renderer.mLending, (std::vector<std::uint8_t>{ 0, 0, 0, 255 }));
            EXPECT_EQ(renderer.mGuiAsked, askedBefore + 1);
            EXPECT_EQ(renderer.mGuiSent, sentBefore + 1);

            renderer.mExtents = Rtx::FrameExtents{ .mOutputWidth = 2, .mOutputHeight = 2 };
            renderer.mFrame = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
            EXPECT_EQ(&reader.freeze(renderer, gui.getRenderManager()), &frozen) << "the one texture, written again";
            EXPECT_EQ(frozen.getWidth(), 2);
            EXPECT_EQ(frozen.getHeight(), 2);
            EXPECT_EQ(renderer.mLent.back().mWidth, 2u);
            EXPECT_EQ(renderer.mLent.back().mHeight, 2u);
            EXPECT_EQ(renderer.mLending,
                (std::vector<std::uint8_t>{ 9, 10, 11, 12, 13, 14, 15, 16, 1, 2, 3, 4, 5, 6, 7, 8 }));
            EXPECT_EQ(renderer.mGuiAsked, askedBefore + 2) << "a slot of the frame's size";
            EXPECT_EQ(renderer.mGuiSent, sentBefore + 2);

            renderer.mFrame[0] = 99;
            reader.freeze(renderer, gui.getRenderManager());
            EXPECT_EQ(renderer.mGuiAsked, askedBefore + 2) << "the same size is the same slot";
            EXPECT_EQ(renderer.mGuiSent, sentBefore + 3);
            EXPECT_EQ(renderer.mLending[8], 99) << "the frame's first row is the picture's last";

            // A read that came back short is no frame: what was frozen stays, and nothing is sent.
            renderer.mFrame.resize(15);
            reader.freeze(renderer, gui.getRenderManager());
            EXPECT_EQ(frozen.getWidth(), 2);
            EXPECT_EQ(renderer.mGuiSent, sentBefore + 3);

            renderer.mExtents = Rtx::FrameExtents{ .mOutputWidth = 3, .mOutputHeight = 1 };
            renderer.mFrame = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 };
            reader.freeze(renderer, gui.getRenderManager());
            EXPECT_EQ(frozen.getWidth(), 3);
            EXPECT_EQ(frozen.getHeight(), 1);
            EXPECT_EQ(renderer.mGuiAsked, askedBefore + 3) << "another size is another slot";
            EXPECT_EQ(renderer.mLending, renderer.mFrame) << "one row is its own order";
        }
    }
}
