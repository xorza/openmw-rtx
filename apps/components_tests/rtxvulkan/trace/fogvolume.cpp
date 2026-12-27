#include <cstdint>
#include <utility>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/frame/tracepast.hpp>
#include <components/rtxvulkan/trace/fogvolume.hpp>

namespace Rtx
{
    namespace
    {
        using RtxFogVolumeTest = Testing::DeviceTest;

        /// **A trace fills the columns its pixels read and no more**: those its pixels cover, one past them that the
        /// far edge interpolates against, and one past that for the integrate pass's tent, held to the grid. Counted
        /// by hand at twelve pixels a column, in a grid grown to the doll's preview, 516 by 1032: 43 columns by 86
        /// rows. A map tile of 256 covers 22 a side (21 and a third, rounded up) and fills 24, where the whole grid
        /// was 43 by 86. A picture of a whole number of columns, 240, covers 20 and fills 22; a pixel fills 3. The
        /// preview itself and one a column narrower, 504 by 1020, fill the grid and no more.
        TEST_F(RtxFogVolumeTest, aTraceFillsTheColumnsItsPixelsReadHeldToTheGrid)
        {
            static_assert(Shaders::FOG_VOLUME_SCALE == 12u, "the columns below are counted at twelve pixels");

            const SetLayout layout = FogVolume::describeLayout(getDevice());
            const FogVolume volume(getDevice(), layout, 516, 1032, TracePast::Dropped);
            ASSERT_EQ(volume.getColumns(), 43u);
            ASSERT_EQ(volume.getRows(), 86u);

            const auto traced = [&](std::uint32_t width, std::uint32_t height) {
                const VkExtent2D filled = volume.tracedFor(VkExtent2D{ width, height });
                return std::pair(filled.width, filled.height);
            };
            EXPECT_EQ(traced(256, 256), std::pair(24u, 24u)) << "a map tile";
            EXPECT_EQ(traced(240, 240), std::pair(22u, 22u)) << "a whole number of columns";
            EXPECT_EQ(traced(1, 1), std::pair(3u, 3u)) << "one pixel";
            EXPECT_EQ(traced(256, 1032), std::pair(24u, 86u)) << "each axis on its own";
            EXPECT_EQ(traced(504, 1020), std::pair(43u, 86u)) << "two past the cover, held to the grid";
            EXPECT_EQ(traced(516, 1032), std::pair(43u, 86u)) << "the picture the grid was grown to";
        }

        /// **A volume's history stands only behind a trace of its own** (`Shaders::AIR_HISTORY`): not at its first
        /// trace, at every trace after one, and not at the trace after one nothing read the air of (`rest`), which
        /// wrote none. A volume that keeps no past has none at any.
        TEST_F(RtxFogVolumeTest, aVolumesHistoryStandsOnlyBehindATraceOfItsOwn)
        {
            const SetLayout layout = FogVolume::describeLayout(getDevice());
            FogVolume kept(getDevice(), layout, 64, 64, TracePast::Kept);
            EXPECT_FALSE(kept.turn()) << "the first trace";
            EXPECT_TRUE(kept.turn()) << "the second";
            EXPECT_TRUE(kept.turn()) << "the third";
            kept.rest();
            EXPECT_FALSE(kept.turn()) << "the trace after one that rested";
            EXPECT_TRUE(kept.turn()) << "and the one after it";
            kept.rest();
            kept.rest();
            EXPECT_FALSE(kept.turn()) << "after two that rested";

            FogVolume dropped(getDevice(), layout, 64, 64, TracePast::Dropped);
            EXPECT_FALSE(dropped.turn());
            EXPECT_FALSE(dropped.turn()) << "a volume that keeps no past";
        }
    }
}
