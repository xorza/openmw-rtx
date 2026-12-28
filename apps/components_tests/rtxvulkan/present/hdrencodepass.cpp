#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <volk.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/readback.hpp>
#include <components/rtx/shaders/colour.h>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/present/hdrdisplay.hpp>
#include <components/rtxvulkan/present/hdrencodepass.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>
#include <components/rtxvulkan/shaders/shared/hdr.h>

namespace Rtx
{
    namespace
    {
        /// Two hundred nits of white under a peak of eight hundred.
        constexpr HdrDisplay sDisplay{ .mWhiteNits = 200.0f, .mHeadroom = 4.0f };

        struct RtxHdrEncodePassTest : Testing::DeviceTest
        {
            /// What `pixels` of display values, four floats each in a frame of `extent`, are encoded to.
            std::vector<float> encoded(
                const VkExtent2D extent, const std::vector<float>& pixels, const std::uint32_t present = 0)
            {
                const Device& device = getDevice();
                const HdrEncodePass pass(device);
                const Image shown = Testing::makeTestImage(
                    device, extent, PresentTarget::formatOf(PictureRange::Hdr), "test hdr frame");
                Testing::paintHalves(device, shown, pixels);
                getPool().submitAndWait([&](VkCommandBuffer commands) {
                    shown.transition(commands, Use::sAnyGeneral, Use::sComputeReadWrite);
                    pass.record(commands, shown, sDisplay, present);
                });
                return Testing::readHalves(device, shown);
            }
        };

        /// **Each value at the light it stands for**: white at 200 nits, the display's peak of 800 at the headroom and
        /// for whatever passes it, black for what fell under it, and a red in Rec. 2020's primaries. Within the dither,
        /// a ten-bit step either way, and the step of the halves the frame is held in, a 2048th.
        TEST_F(RtxHdrEncodePassTest, eachValueIsWrittenAtItsOwnLight)
        {
            struct Row
            {
                std::array<float, 3> mShown;
                std::array<float, 3> mNits;
            };
            const float red = sDisplay.mWhiteNits;
            const float half = Shaders::decodeSrgb(0.5f) * sDisplay.mWhiteNits;
            const float over = Shaders::decodeSrgb(1.5f) * sDisplay.mWhiteNits;
            const std::array rows{
                Row{ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f } },
                Row{ { -0.5f, -0.5f, -0.5f }, { 0.0f, 0.0f, 0.0f } },
                Row{ { 0.5f, 0.5f, 0.5f }, { half, half, half } },
                Row{ { 1.0f, 1.0f, 1.0f }, { 200.0f, 200.0f, 200.0f } },
                Row{ { 1.5f, 1.5f, 1.5f }, { over, over, over } },
                Row{ { 10.0f, 10.0f, 10.0f }, { 800.0f, 800.0f, 800.0f } },
                Row{ { 1.0f, 0.0f, 0.0f }, { red * 0.6274039f, red * 0.0690973f, red * 0.0163914f } },
            };
            ASSERT_GT(over, 200.0f);
            ASSERT_LT(over, 800.0f);

            std::vector<float> pixels;
            for (const Row& row : rows)
                pixels.insert(pixels.end(), { row.mShown[0], row.mShown[1], row.mShown[2], 1.0f });
            const std::vector<float> signal = encoded(VkExtent2D{ static_cast<std::uint32_t>(rows.size()), 1 }, pixels);

            const float tolerance = Shaders::HDR_DITHER_STEP + 1.0f / 2048.0f;
            for (std::size_t at = 0; at < rows.size(); ++at)
                for (std::size_t channel = 0; channel < 3; ++channel)
                    EXPECT_NEAR(signal[at * 4 + channel],
                        Shaders::encodePq(rows[at].mNits[channel] / Shaders::PQ_PEAK_NITS), tolerance)
                        << "pixel " << at << ", channel " << channel;
        }

        /// **The dither turns with the present, and moves no picture**: a flat frame's mean is its value to a
        /// twentieth of a ten-bit step, under the eighth a store that truncates takes off here, its pixels stand apart,
        /// and the next present's stand elsewhere.
        TEST_F(RtxHdrEncodePassTest, theDitherTurnsAndKeepsTheMean)
        {
            constexpr VkExtent2D extent{ 256, 256 };
            const std::vector<float> flat(std::size_t{ extent.width } * extent.height * 4, 0.5f);
            const std::vector<float> first = encoded(extent, flat, 0);
            const std::vector<float> second = encoded(extent, flat, 1);

            double sum = 0.0;
            float least = first[0];
            float most = first[0];
            for (std::size_t at = 0; at < first.size(); at += 4)
            {
                sum += first[at];
                least = std::min(least, first[at]);
                most = std::max(most, first[at]);
            }
            const double mean = sum / (static_cast<double>(extent.width) * extent.height);
            const float value
                = Shaders::encodePq(Shaders::decodeSrgb(0.5f) * sDisplay.mWhiteNits / Shaders::PQ_PEAK_NITS);
            EXPECT_NEAR(mean, value, 0.05 * Shaders::HDR_DITHER_STEP);
            EXPECT_GT(most - least, Shaders::HDR_DITHER_STEP) << "a frame of one value was not dithered";
            EXPECT_NE(first, second) << "the dither stood still";
        }
    }
}
