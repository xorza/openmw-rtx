#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <volk.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/readback.hpp>
#include <components/rtx/shaders/colour.h>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>

namespace Rtx
{
    namespace
    {
        struct RtxPresentTargetTest : Testing::DeviceTest
        {
            std::vector<std::uint8_t> read(const PresentTarget& target)
            {
                const Buffer into = Buffer::readBack(
                    getDevice().getMakers(), target.getReadBytes(), PresentTarget::sReadUsage, "test read");
                getPool().submitAndWait(
                    [&](VkCommandBuffer commands) { target.recordRead(getPool(), commands, into); });
                std::vector<std::uint8_t> bytes(target.getReadBytes());
                std::memcpy(bytes.data(), into.map(), bytes.size());
                return bytes;
            }
        };

        /// **An HDR picture reads back as the bytes SDR would have shown**, whatever headroom it was made at: a grey
        /// under the compression at its own value, and a light brought under the display's peak where SDR's curve
        /// brings it, within a byte, under any gamma the player set. The alpha is kept, and a picture nothing was
        /// traced into is black.
        TEST_F(RtxPresentTargetTest, anHdrPictureReadsBackAsSdrsBytes)
        {
            constexpr std::array lights{ 0.0f, 0.18f, 0.5f, 0.75f, 1.0f, 2.0f, 8.0f, 60.0f };
            constexpr VkExtent2D extent{ static_cast<std::uint32_t>(lights.size()), 1 };

            PresentTarget target;
            target.resize(getDevice(), extent, PictureRange::Hdr);
            EXPECT_EQ(target.getReadBytes(), lights.size() * 4);
            for (std::size_t at = 0; const std::uint8_t byte : read(target))
                EXPECT_EQ(byte, at++ % 4 == 3 ? 255 : 0) << "a fresh picture is black";

            for (const auto& [headroom, inverseGamma] :
                { std::pair(1.5f, 1.0f), std::pair(4.0f, 1.0f), std::pair(4.0f, 0.5f), std::pair(4.0f, 1.5f) })
            {
                const PictureCurve curve{ .mHeadroom = headroom, .mInverseGamma = inverseGamma };
                EXPECT_EQ(target.beginPicture(getDevice(), false, curve), nullptr);

                std::vector<float> picture;
                std::vector<float> owed;
                for (const float light : lights)
                {
                    const auto brought = [&](const float under) {
                        return light < Shaders::TONE_COMPRESSION_START ? light : Shaders::toneBrought(light, under);
                    };
                    const float shown
                        = Shaders::displayGamma(Shaders::encodeSrgb(brought(headroom)), curve.mInverseGamma);
                    picture.insert(picture.end(), { shown, shown, shown, 1.0f });
                    owed.push_back(
                        Shaders::displayGamma(Shaders::encodeSrgb(brought(1.0f)), curve.mInverseGamma) * 255.0f);
                }
                Testing::paintHalves(getDevice(), target.getPicture(), picture);

                const std::vector<std::uint8_t> bytes = read(target);
                for (std::size_t at = 0; at < lights.size(); ++at)
                {
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        EXPECT_NEAR(bytes[at * 4 + channel], owed[at], 1.0f)
                            << lights[at] << " at " << headroom << " under " << inverseGamma;
                    EXPECT_EQ(bytes[at * 4 + 3], 255);
                }
            }
        }

        /// **A target is made again for another extent or another range, and kept otherwise**, and a picture is made
        /// under the headroom its range can hold alone.
        TEST_F(RtxPresentTargetTest, aRangeMakesTheTargetAgain)
        {
            constexpr VkExtent2D extent{ 4, 2 };
            PresentTarget target;
            EXPECT_FALSE(target.isAt(extent, PictureRange::Sdr)) << "a target nobody made";

            target.resize(getDevice(), extent, PictureRange::Sdr);
            EXPECT_TRUE(target.isAt(extent, PictureRange::Sdr));
            EXPECT_FALSE(target.isAt(extent, PictureRange::Hdr));
            EXPECT_FALSE(target.isAt(VkExtent2D{ 4, 3 }, PictureRange::Sdr));
            EXPECT_EQ(target.getPicture().getFormat(), VK_FORMAT_R8G8B8A8_UNORM);
            Testing::expectAssertDies([&] { std::ignore = target.beginPicture(getDevice(), false, { 2.0f, 1.0f }); },
                "a headroom the picture's range cannot hold");

            target.resize(getDevice(), extent, PictureRange::Hdr);
            EXPECT_TRUE(target.isAt(extent, PictureRange::Hdr));
            EXPECT_EQ(target.getPicture().getFormat(), VK_FORMAT_R16G16B16A16_SFLOAT);
            EXPECT_EQ(target.getShown().getFormat(), VK_FORMAT_R16G16B16A16_SFLOAT);
            Testing::expectAssertDies([&] { std::ignore = target.beginPicture(getDevice(), false, { 1.0f, 1.0f }); },
                "a headroom the picture's range cannot hold");

            const VkDeviceSize sdr = PresentTarget::bytesAt(getDevice(), VkExtent2D{ 1024, 1024 }, PictureRange::Sdr);
            const VkDeviceSize hdr = PresentTarget::bytesAt(getDevice(), VkExtent2D{ 1024, 1024 }, PictureRange::Hdr);
            EXPECT_GE(hdr - sdr, VkDeviceSize{ 2 * 4 * 1024 * 1024 })
                << "four bytes a pixel more in each of two images";
        }
    }
}
