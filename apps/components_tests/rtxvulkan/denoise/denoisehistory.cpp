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

namespace RtxVulkan {
namespace {
using RtxDenoiseHistoryTest = Testing::RendererTest;

/// **A frame answers for the images it wrote and no other**: a filter that did not run wrote none of its own,
/// and the cascade's two narrow images are its later levels', which a frame with no bounce does not run. Left
/// in, each is hashed as whatever its memory held.
TEST_F(RtxDenoiseHistoryTest, aFrameAnswersForTheImagesItsFiltersWrote) {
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

    struct Case {
        const char* mName;
        TemporalFlags mRuns;

        /// In the enum's order.
        std::vector<Rtx::DenoiserImage> mUnwritten;
    };

    const std::array cases{
        Case{ "every filter", every, {} },
        Case{ "no bounce", without(Temporal::Fill),
            { Rtx::DenoiserImage::WaveletNarrow, Rtx::DenoiserImage::WaveletFillNarrow } },
        Case{ "no sky", without(Temporal::SkyShadow),
            { Rtx::DenoiserImage::SkyShadowMoments, Rtx::DenoiserImage::SkyShadowLevel0,
                Rtx::DenoiserImage::SkyShadowLevel1, Rtx::DenoiserImage::SkyShadowLevel2 } },
        Case{ "no lamps", without(Temporal::LampShadow),
            { Rtx::DenoiserImage::LampShadowMoments, Rtx::DenoiserImage::LampShadowLevel0,
                Rtx::DenoiserImage::LampShadowLevel1, Rtx::DenoiserImage::LampShadowLevel2 } },
        Case{ "no lobe", without(Temporal::Specular),
            { Rtx::DenoiserImage::SpecularMean, Rtx::DenoiserImage::SpecularFast } },
        Case{ "no pane", without(Temporal::Pane), { Rtx::DenoiserImage::PaneMean, Rtx::DenoiserImage::PaneFast } },
        Case{ "a bounce again", every, {} },
    };

    std::uint32_t frame = 0;
    for (const Case& ran : cases) {
        history.turn(ran.mRuns, frame++);
        std::array<const Image*, Rtx::sDenoiserImageCount> written{};
        history.written(written);

        std::vector<Rtx::DenoiserImage> unwritten;
        for (std::size_t at = 0; at < written.size(); ++at) {
            if (written[at] == nullptr) {
                unwritten.push_back(static_cast<Rtx::DenoiserImage>(at));
            }
        }

        EXPECT_EQ(unwritten, ran.mUnwritten) << ran.mName;
    }

    history.turn(TemporalFlags{}, frame);
    std::array<const Image*, Rtx::sDenoiserImageCount> written{};
    history.written(written);
    for (const Image* image : written) {
        EXPECT_EQ(image, nullptr) << "a frame nothing filtered";
    }
}
} // namespace
} // namespace RtxVulkan
