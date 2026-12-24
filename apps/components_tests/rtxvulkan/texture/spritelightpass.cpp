#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtx/support/spritelightbake.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/rtx/image/alphaimage.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/memory.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/imageread.hpp>
#include <components/rtxvulkan/texture/spritelightpass.hpp>
#include <components/rtxvulkan/texture/texture.hpp>
#include <components/rtxvulkan/texture/texturearrival.hpp>
#include <components/rtxvulkan/texture/texturepasses.hpp>

namespace Rtx
{
    namespace
    {
        struct RtxSpriteLightPassTest : Testing::DeviceTest
        {
            /// Uploads `sprite` as the array does, bakes it on the device into a chain of the
            /// test's own, and hands every level of the bake back as bytes, level by level and row
            /// by row, four a texel. The test's own chain and not `Texture`'s, because a bake the
            /// trace samples is never copied back and carries no usage for it.
            std::vector<std::vector<std::uint8_t>> bakeOf(const TextureData& sprite)
            {
                Device& device = getDevice();
                const TexturePasses passes(device);

                const auto levels = static_cast<std::uint32_t>(sprite.mLevels.size());
                const Image bake(MemoryUse::Essential, device,
                    ImageDescription{ .mWidth = sprite.mWidth,
                        .mHeight = sprite.mHeight,
                        .mFormat = VK_FORMAT_R8G8B8A8_UNORM,
                        .mUsage
                        = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                        .mMipLevels = levels },
                    "sprite light test bake");

                Batch upload(getPool());
                TextureArrival arrival(device);
                std::vector<VkBufferImageCopy> regions;
                Texture source;
                source.standFile(device, upload, arrival, sprite, 0, "sprite", regions, TexturePlace{});
                arrival.bake(source.getImage(), bake);
                arrival.record(upload, passes, nullptr);
                upload.flush();

                std::vector<std::vector<std::uint8_t>> read(levels);
                for (std::uint32_t level = 0; level < levels; ++level)
                    readImage(getDevice(), bake, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, read[level], level);
                return read;
            }
        };

        /// The device's bake is the host's, texel for texel and level for level, to a byte.
        ///
        /// `RtxSpriteLightBakeTest` says what the host's bake is; this says the device makes the same one, over a
        /// sprite of two levels whose alphas are stated outright: a four-by-four with a dense middle and a two-by-two
        /// below it. Compared within a byte, because `pow` on the device and `std::pow` on the host differ in the last
        /// place and a product of a few of them can cross a rounding boundary. **And a sprite six by three**, so its
        /// rows and its columns, which the device walks in stages of their own, are lines of two lengths.
        TEST_F(RtxSpriteLightPassTest, theDeviceBakeIsTheHostsToAByte)
        {
            const auto compare = [&](const Testing::TestTexture& sprite, std::size_t levels) {
                const AlphaImage alpha(sprite.mData);
                const Testing::SpriteLightBake host(alpha);
                ASSERT_EQ(host.describe().mLevels.size(), levels);

                const std::vector<std::vector<std::uint8_t>> device = bakeOf(sprite.mData);
                ASSERT_EQ(device.size(), levels);

                for (std::uint32_t level = 0; level < levels; ++level)
                {
                    const MipLevel& shape = sprite.mLevels[level];
                    ASSERT_EQ(device[level].size(), std::size_t{ shape.mWidth } * shape.mHeight * 4)
                        << "level " << level;

                    for (std::uint32_t y = 0; y < shape.mHeight; ++y)
                        for (std::uint32_t x = 0; x < shape.mWidth; ++x)
                            for (std::uint32_t channel = 0; channel < 4; ++channel)
                            {
                                const std::size_t at = (std::size_t{ y } * shape.mWidth + x) * 4 + channel;
                                EXPECT_NEAR(
                                    std::int32_t{ device[level][at] }, std::int32_t{ host.at(level, x, y, channel) }, 1)
                                    << "level " << level << " at " << x << ", " << y << " channel " << channel;
                            }
                }
            };

            Testing::TestTexture sprite;
            Testing::addAlphaLevel(sprite, 4, 4, { 0, 64, 64, 0, 32, 255, 255, 32, 32, 255, 200, 32, 0, 64, 64, 0 });
            Testing::addAlphaLevel(sprite, 2, 2, { 96, 160, 128, 64 });
            compare(sprite, 2);

            Testing::TestTexture wide;
            Testing::addAlphaLevel(
                wide, 6, 3, { 10, 200, 40, 90, 255, 0, 120, 30, 180, 60, 220, 15, 5, 75, 140, 250, 35, 100 });
            compare(wide, 1);

            const std::vector<std::vector<std::uint8_t>> device = bakeOf(sprite.mData);

            // And a value the doc of the host's test derives by hand, so the comparison is known to
            // be of a bake with shadows in it: the finest level's first row is `0, 64, 64, 0`, and
            // light from the high edge reaching its first texel crossed two of `(1 - 64/255)^(1/4)`
            // = 0.93030, which is 0.86546 and byte 221.
            EXPECT_NEAR(std::int32_t{ device[0][0] }, 221, 1);
        }
    }
}
