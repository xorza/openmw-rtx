#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <components/rtx/options/frameextents.hpp>
#include <components/rtxvulkan/device/memory/imagearena.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>

namespace Rtx
{
    namespace
    {
        TEST(RtxGBufferStagesTest, aLandingKeepsBothCoordinatesAndItsDrawInOneWord)
        {
            constexpr std::uint32_t last = sLargestFrameSide - 1;
            const std::array pixels{ Shaders::uvec2(0, 0), Shaders::uvec2(last, 0), Shaders::uvec2(0, last),
                Shaders::uvec2(291, 1110), Shaders::uvec2(last, last) };
            struct Draw
            {
                std::uint32_t mKind;
                std::uint32_t mBits;
                bool mStoredWeight;
            };
            for (const Draw draw :
                { Draw{ Shaders::LANDING_DIFFUSE, 0, false }, Draw{ Shaders::LANDING_SHEET, 0x40000000u, false },
                    Draw{ Shaders::LANDING_WEIGHTED_DIFFUSE, 0x80000000u, true },
                    Draw{ Shaders::LANDING_SPECULAR, 0xc0000000u, true } })
            {
                EXPECT_EQ(Shaders::usesBounceWeight(draw.mKind), draw.mStoredWeight);
                for (const Shaders::uvec2& pixel : pixels)
                {
                    const std::uint32_t word = Shaders::packLanding(pixel, draw.mKind);
                    const std::uint32_t coordinates = pixel.x() | (pixel.y() << 16);
                    EXPECT_EQ(word, coordinates | draw.mBits);
                    EXPECT_EQ(Shaders::landingPixel(word), pixel);
                    EXPECT_EQ(Shaders::landingKind(word), draw.mKind);
                }
            }
        }

        TEST(RtxGBufferStagesTest, onlyAFrameOfSeveralBounceRaysHoldsTheLandingsOwnImages)
        {
            constexpr std::size_t solid = Shaders::STAGE_HIT - GBuffer::sFirstStage;
            constexpr std::size_t ray = Shaders::STAGE_RAY - GBuffer::sFirstStage;
            constexpr std::size_t landing = Shaders::STAGE_LANDING_HIT - GBuffer::sFirstStage;
            constexpr std::size_t incident = Shaders::STAGE_LANDING_RAY - GBuffer::sFirstStage;
            std::vector<ArenaImage> stages;
            for (const std::uint32_t rays : { 0u, 1u, 2u, Shaders::MAX_BOUNCE_RAYS })
            {
                SCOPED_TRACE(rays);
                stages.clear();
                GBuffer::declareStages(15, 8, rays, stages);
                ASSERT_EQ(stages.size(), GBuffer::sStageImages);
                EXPECT_EQ(stages[solid].mName, "stage hit");
                EXPECT_EQ(stages[ray].mName, "stage ray");
                EXPECT_EQ(stages[landing].mName, "stage landing hit");
                EXPECT_EQ(stages[incident].mName, "stage landing ray");
                EXPECT_EQ(stages[solid].mDescription.mFormat, VK_FORMAT_R32G32B32A32_UINT);
                EXPECT_EQ(stages[ray].mDescription.mFormat, VK_FORMAT_R32G32B32A32_SFLOAT);
                EXPECT_EQ(stages[landing].mDescription.mFormat, VK_FORMAT_R32G32B32A32_UINT);
                EXPECT_EQ(stages[incident].mDescription.mFormat, VK_FORMAT_R32G32B32A32_SFLOAT);
                for (std::size_t at = 0; at < stages.size(); ++at)
                {
                    const bool separate = at == landing || at == incident;
                    EXPECT_EQ(stages[at].mName.starts_with("stage landing"), separate);
                    const bool unused = rays <= 1 && separate;
                    // Each of the two fields needs eight columns for a 15-pixel row.
                    EXPECT_EQ(stages[at].mDescription.mWidth, unused ? 1u : 16u) << stages[at].mName;
                    EXPECT_EQ(stages[at].mDescription.mHeight, unused ? 1u : 8u) << stages[at].mName;
                }
            }
        }
    }
}
