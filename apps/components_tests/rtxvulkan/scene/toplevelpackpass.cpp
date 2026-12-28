#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2i>
#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/hostwritten.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/scene/toplevelpackpass.hpp>
#include <components/rtxvulkan/shaders/shared/toplevelpack.h>

namespace Rtx
{
    namespace
    {
        struct RtxTopLevelPackPassTest : Testing::DeviceTest
        {
        };

        /// **The rows that place an instance, packed in slot order, and no others.** 700 rows by slot, of which slots
        /// 0, 255, 256, 300, 511, 512 and 699 place one: the first and last row of a block, the first of the next and
        /// one inside it, and the last row of the table, whose block ends short of whole. Every row carries its slot
        /// as its custom index and a transform that is not nought, and a placed one a reference naming its slot, slot
        /// 300's in its high word alone, so a test of the low word would lose it. The blocks of 256 place 2, 3 and 2,
        /// so the starts are 0, 2 and 5, and the packing is the seven rows in slot order. What follows them is left as
        /// it was.
        ///
        /// **And each is carried from the corner it is laid about to the frame's**, a whole number of tiles along x
        /// and y: slot `s` stands `s` and a quarter of `s` from the corner `s % 5 - 2` and `3 - s % 7` tiles off
        /// the frame's, which is at -118 and 12, so it is packed `8192 (s % 5 - 2) + s` and
        /// `8192 (3 - s % 7) + s / 4` from the frame's, exactly; about the world's own corner the same rows are
        /// packed 118 tiles further west and 12 further north. Slot 255 stands a float's step short of half a tile from
        /// a corner one tile off, 4,095.999755859375, which is 12,287.999755859375 from the frame's: past what a float
        /// holds there, and rounded once, to 12,288.
        TEST_F(RtxTopLevelPackPassTest, theRowsThatPlaceArePackedInSlotOrderAboutTheFramesCornerAndNoOthers)
        {
            const Device& device = getDevice();
            constexpr std::uint32_t count = 700;
            constexpr std::array<std::uint32_t, 7> placed{ 0, 255, 256, 300, 511, 512, 699 };
            constexpr std::array<std::uint32_t, 3> starts{ 0, 2, 5 };
            static_assert(Shaders::TOP_LEVEL_PACK_WORKGROUP == 256, "the blocks above are counted at 256 rows");

            const auto referenceOf = [](std::uint32_t slot) -> std::uint64_t {
                return slot == 300 ? std::uint64_t{ 1 } << 40 : std::uint64_t{ slot } + 1;
            };

            const SceneOrigin frame = SceneOrigin::nearest(Misc::WorldPosition(-966934.0, 94475.0, 0.0));
            ASSERT_EQ(frame.getTile(), osg::Vec2i(-118, 12));
            const auto tilesOff = [](std::uint32_t slot) {
                return osg::Vec2i(
                    slot == 255 ? 1 : static_cast<std::int32_t>(slot % 5) - 2, 3 - static_cast<std::int32_t>(slot % 7));
            };
            const auto alongX
                = [](std::uint32_t slot) { return slot == 255 ? 4095.999755859375f : static_cast<float>(slot); };

            std::vector<TopLevelPackPass::Row> rows(count);
            for (std::uint32_t slot = 0; slot < count; ++slot)
            {
                rows[slot].mInstance.transform.matrix[0][0] = 1.0f;
                rows[slot].mInstance.transform.matrix[0][3] = alongX(slot);
                rows[slot].mInstance.transform.matrix[1][3] = 0.25f * static_cast<float>(slot);
                rows[slot].mInstance.transform.matrix[2][3] = -7.5f;
                rows[slot].mInstance.instanceCustomIndex = slot;
                rows[slot].mInstance.mask = 0xFF;
                rows[slot].mTile = frame.getTile() + tilesOff(slot);
            }
            for (const std::uint32_t slot : placed)
                rows[slot].mInstance.accelerationStructureReference = referenceOf(slot);

            constexpr VkBufferUsageFlags addressed = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
            constexpr VkDeviceSize rowBytes = sizeof(VkAccelerationStructureInstanceKHR);
            const Buffer rowBuffer
                = Testing::hostWritten(getPool(), std::span<const TopLevelPackPass::Row>(rows), addressed);
            const Buffer startBuffer
                = Testing::hostWritten(getPool(), std::span<const std::uint32_t>(starts), addressed);

            const Buffer packed = Buffer::readBack(device.getMakers(), count * rowBytes, addressed, "test packed");
            std::memset(packed.map(), 0xAB, count * rowBytes);

            const TopLevelPackPass pass(device);
            const auto packAbout = [&](const SceneOrigin& about) {
                getPool().submitAndWait([&](VkCommandBuffer commands) {
                    pass.record(commands,
                        TopLevelPackPass::Packing{ .mRows = rowBuffer.addressFor(),
                            .mPacked = packed.addressFor(),
                            .mStarts = startBuffer.addressFor(),
                            .mCount = count,
                            .mAbout = about });
                    handOver(commands, Use::sBufferComputeWrite, Use::sBufferHostRead);
                });
            };

            const auto* written = static_cast<const std::byte*>(packed.map());
            const auto expectPacked = [&](const float east, const float north, const char* about) {
                for (std::size_t at = 0; at < placed.size(); ++at)
                {
                    const std::uint32_t slot = placed[at];
                    VkAccelerationStructureInstanceKHR expected = rows[slot].mInstance;
                    expected.transform.matrix[0][3] = slot == 255
                        ? 12288.0f + east
                        : 8192.0f * static_cast<float>(tilesOff(slot).x()) + static_cast<float>(slot) + east;
                    expected.transform.matrix[1][3]
                        = 8192.0f * static_cast<float>(tilesOff(slot).y()) + 0.25f * static_cast<float>(slot) + north;

                    VkAccelerationStructureInstanceKHR row;
                    std::memcpy(&row, written + at * rowBytes, sizeof(row));
                    EXPECT_EQ(row.transform.matrix[0][3], expected.transform.matrix[0][3]) << "slot " << slot << about;
                    EXPECT_EQ(row.transform.matrix[1][3], expected.transform.matrix[1][3]) << "slot " << slot << about;
                    // The rows the pass packs, compared byte for byte as the GPU reads them.
                    // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison)
                    EXPECT_EQ(std::memcmp(&row, &expected, sizeof(row)), 0)
                        << "packed row " << at << " is not slot " << slot << "'s" << about;
                }
            };

            packAbout(frame);
            expectPacked(0.0f, 0.0f, " about the frame's corner");

            for (std::size_t byte = placed.size() * rowBytes; byte < count * rowBytes; ++byte)
                ASSERT_EQ(written[byte], std::byte{ 0xAB })
                    << "a row past the placed ones was written, at byte " << byte;

            // 118 tiles west is -966,656 units and 12 north 98,304, where a float steps by a sixteenth and by a
            // 128th and every sum above lands on a step but slot 255's, -954,368.00024 and so -954,368.
            packAbout(SceneOrigin());
            expectPacked(-966656.0f, 98304.0f, " about the world's own corner");
        }
    }
}
