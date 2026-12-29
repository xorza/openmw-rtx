#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/rtx/renderer/denoiserimage.hpp>
#include <components/rtxvulkan/denoise/denoisehistory.hpp>
#include <components/rtxvulkan/denoise/temporalturns.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imagearena.hpp>
#include <components/rtxvulkan/frame/tracepast.hpp>

namespace Rtx
{
    namespace
    {
        using RtxDenoiseHistoryTest = Testing::RendererTest;

        /// **A frame answers for the images it wrote and no other**: a filter that did not run wrote none of its own,
        /// and the cascade's two narrow images are its later levels', which a frame with no bounce does not run. Left
        /// in, each is hashed as whatever its memory held.
        TEST_F(RtxDenoiseHistoryTest, aFrameAnswersForTheImagesItsFiltersWrote)
        {
            const Device& device = mProbe.getDevice();
            std::vector<ArenaImage> declared;
            DenoiseHistory::declareScratch(16, 8, declared);
            const ImageArena arena(device.getMakers(), declared);
            DenoiseHistory history(device, TracePast::Kept);
            history.resize(16, 8);
            history.place(ArenaRun(arena, 0, arena.size()));

            TemporalFlags every;
            every.mFlags.fill(true);
            const auto without = [&](const Temporal filter) {
                TemporalFlags runs = every;
                runs[filter] = false;
                return runs;
            };

            struct Case
            {
                const char* mName;
                TemporalFlags mRuns;

                /// In the enum's order.
                std::vector<DenoiserImage> mUnwritten;
            };
            const std::array cases{
                Case{ "every filter", every, {} },
                Case{ "no bounce", without(Temporal::Fill),
                    { DenoiserImage::WaveletNarrow, DenoiserImage::WaveletFillNarrow } },
                Case{ "no sky", without(Temporal::SkyShadow),
                    { DenoiserImage::SkyShadowMoments, DenoiserImage::SkyShadowLevel0, DenoiserImage::SkyShadowLevel1,
                        DenoiserImage::SkyShadowLevel2 } },
                Case{ "no lamps", without(Temporal::LampShadow),
                    { DenoiserImage::LampShadowMoments, DenoiserImage::LampShadowLevel0,
                        DenoiserImage::LampShadowLevel1, DenoiserImage::LampShadowLevel2 } },
                Case{ "no lobe", without(Temporal::Specular),
                    { DenoiserImage::SpecularMean, DenoiserImage::SpecularFast } },
                Case{ "no pane", without(Temporal::Pane), { DenoiserImage::PaneMean, DenoiserImage::PaneFast } },
                Case{ "a bounce again", every, {} },
            };

            std::uint32_t frame = 0;
            for (const Case& ran : cases)
            {
                history.turn(ran.mRuns, frame++);
                std::array<const Image*, sDenoiserImageCount> written{};
                history.written(written);

                std::vector<DenoiserImage> unwritten;
                for (std::size_t at = 0; at < written.size(); ++at)
                    if (written[at] == nullptr)
                        unwritten.push_back(static_cast<DenoiserImage>(at));

                EXPECT_EQ(unwritten, ran.mUnwritten) << ran.mName;
            }

            history.turn(TemporalFlags{}, frame);
            std::array<const Image*, sDenoiserImageCount> written{};
            history.written(written);
            for (const Image* image : written)
                EXPECT_EQ(image, nullptr) << "a frame nothing filtered";
        }
    }
}
