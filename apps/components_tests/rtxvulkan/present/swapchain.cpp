#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <components/rtx/common/error.hpp>
#include <components/rtxvulkan/present/hdrdisplay.hpp>
#include <components/rtxvulkan/present/swapchain.hpp>

namespace Rtx
{
    namespace
    {
        bool operator==(const VkSurfaceFormatKHR& left, const VkSurfaceFormatKHR& right)
        {
            return left.format == right.format && left.colorSpace == right.colorSpace;
        }

        constexpr VkColorSpaceKHR sSrgb = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        constexpr VkColorSpaceKHR sHdr10 = VK_COLOR_SPACE_HDR10_ST2084_EXT;

        /// **A format is chosen with its colour space**: an unsigned-normalised one in sRGB, wherever
        /// the surface lists it, past the same format offered in HDR10 first, which would show the
        /// curve's image as something else; the first format where no such pair is; and a surface
        /// with none is refused.
        TEST(RtxSwapchainTest, aFormatIsChosenWithItsColourSpace)
        {
            const std::vector<VkSurfaceFormatKHR> hdrFirst{ { VK_FORMAT_B8G8R8A8_UNORM, sHdr10 },
                { VK_FORMAT_B8G8R8A8_SRGB, sSrgb }, { VK_FORMAT_R8G8B8A8_UNORM, sSrgb } };
            EXPECT_TRUE(chooseSurfaceFormat(hdrFirst) == (VkSurfaceFormatKHR{ VK_FORMAT_R8G8B8A8_UNORM, sSrgb }));

            const std::vector<VkSurfaceFormatKHR> both{ { VK_FORMAT_B8G8R8A8_UNORM, sSrgb },
                { VK_FORMAT_R8G8B8A8_UNORM, sSrgb } };
            EXPECT_TRUE(chooseSurfaceFormat(both) == both.front()) << "the surface's order decides between two";

            const std::vector<VkSurfaceFormatKHR> none{ { VK_FORMAT_A2B10G10R10_UNORM_PACK32, sHdr10 },
                { VK_FORMAT_B8G8R8A8_SRGB, sSrgb } };
            EXPECT_TRUE(chooseSurfaceFormat(none) == none.front());

            EXPECT_THROW(chooseSurfaceFormat({}), Unsupported);
        }

        /// **HDR10 is one format in one colour space**: ten bits in the order every device blits into, under PQ. The
        /// same bits in sRGB, eight in HDR10's space, and the order a device may not blit into are none of it.
        TEST(RtxSwapchainTest, hdr10IsTenBitsUnderPq)
        {
            constexpr VkFormat tenBits = VK_FORMAT_A2B10G10R10_UNORM_PACK32;
            const std::vector<VkSurfaceFormatKHR> without{ { tenBits, sSrgb }, { VK_FORMAT_B8G8R8A8_UNORM, sHdr10 },
                { VK_FORMAT_A2R10G10B10_UNORM_PACK32, sHdr10 }, { VK_FORMAT_B8G8R8A8_UNORM, sSrgb } };
            EXPECT_FALSE(offersHdr10(without));
            EXPECT_FALSE(offersHdr10({}));

            std::vector<VkSurfaceFormatKHR> with = without;
            with.push_back({ tenBits, sHdr10 });
            EXPECT_TRUE(offersHdr10(with));
        }

        /// The metadata is the display's own: 203 nits of white at a headroom of 4 is a peak of 812, which no pixel
        /// passes, and a whole frame is white at the most.
        TEST(RtxSwapchainTest, theMetadataSaysTheDisplaysOwnPeak)
        {
            const VkHdrMetadataEXT told = hdrMetadataOf(HdrDisplay{ .mWhiteNits = 203.0f, .mHeadroom = 4.0f });
            EXPECT_EQ(told.maxLuminance, 812.0f);
            EXPECT_EQ(told.maxContentLightLevel, 812.0f);
            EXPECT_EQ(told.maxFrameAverageLightLevel, 203.0f);
            EXPECT_EQ(told.minLuminance, 0.0f);
        }

        /// **Each setting asks for its mode and falls back to FIFO**, which every surface has: off is
        /// mailbox, then immediate; adaptive is FIFO relaxed; on is FIFO whatever else is offered.
        TEST(RtxSwapchainTest, eachVerticalSyncAsksForItsModeAndFallsBackToFifo)
        {
            const struct
            {
                std::vector<VkPresentModeKHR> mOffered;
                VerticalSync mAsked;
                VkPresentModeKHR mChosen;
            } table[] = {
                { { VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_MAILBOX_KHR },
                    VerticalSync::Off, VK_PRESENT_MODE_MAILBOX_KHR },
                { { VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR }, VerticalSync::Off,
                    VK_PRESENT_MODE_IMMEDIATE_KHR },
                { { VK_PRESENT_MODE_FIFO_KHR }, VerticalSync::Off, VK_PRESENT_MODE_FIFO_KHR },
                { { VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_FIFO_RELAXED_KHR }, VerticalSync::Adaptive,
                    VK_PRESENT_MODE_FIFO_RELAXED_KHR },
                { { VK_PRESENT_MODE_FIFO_KHR, VK_PRESENT_MODE_MAILBOX_KHR }, VerticalSync::Adaptive,
                    VK_PRESENT_MODE_FIFO_KHR },
                { { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_FIFO_RELAXED_KHR, VK_PRESENT_MODE_FIFO_KHR },
                    VerticalSync::On, VK_PRESENT_MODE_FIFO_KHR },
            };
            for (const auto& row : table)
                EXPECT_EQ(presentModeFor(row.mOffered, row.mAsked), row.mChosen)
                    << static_cast<std::int32_t>(row.mAsked) << " of " << row.mOffered.size();
        }
    }
}
