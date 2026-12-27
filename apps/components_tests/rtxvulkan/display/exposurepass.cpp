#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <volk.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/readback.hpp>
#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/look.h>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/display/exposurepass.hpp>
#include <components/rtxvulkan/shaders/shared/fields.h>

namespace Rtx
{
    namespace
    {
        struct RtxExposurePassTest : Testing::DeviceTest
        {
            /// An image of `width` by `height` pixels, every one of them `value` in each channel, left for a
            /// compute pass to read.
            Image filled(std::uint32_t width, std::uint32_t height, float value, const char* name)
            {
                Image image = Testing::makeTestImage(
                    getDevice(), VkExtent2D{ width, height }, VK_FORMAT_R16G16B16A16_SFLOAT, name);
                getPool().submitAndWait([&](VkCommandBuffer commands) {
                    image.transition(commands, Use::sUndefined, Use::sClearWrite);

                    VkClearColorValue colour{};
                    const std::array<float, 4> values{ value, value, value, 1.0f };
                    std::memcpy(colour.float32, values.data(), sizeof(colour.float32));
                    const VkImageSubresourceRange whole{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                    vkCmdClearColorImage(
                        commands, image.getHandle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &colour, 1, &whole);

                    image.transition(commands, Use::sClearWrite, Use::sComputeRead);
                });
                return image;
            }

            /// An image of `extent` holding `pixels`, four floats a pixel, row major, left for a compute pass
            /// to read.
            Image uploaded(VkExtent2D extent, std::span<const float> pixels, const char* name)
            {
                EXPECT_EQ(pixels.size(), std::size_t{ extent.width } * extent.height * 4);
                Image image = Testing::makeTestImage(getDevice(), extent, VK_FORMAT_R32G32B32A32_SFLOAT, name);
                const Buffer staging = Buffer::staging(getDevice().getMakers(), pixels.size_bytes(),
                    VK_BUFFER_USAGE_TRANSFER_SRC_BIT, "test-exposure-staging");
                staging.writeAt(0, pixels);
                getPool().submitAndWait([&](VkCommandBuffer commands) {
                    image.transition(commands, Use::sUndefined, Use::sCopyWrite);
                    const VkBufferImageCopy region = wholeLevel(0, 0, VkExtent3D{ extent.width, extent.height, 1 });
                    vkCmdCopyBufferToImage(commands, staging.getHandle(), image.getHandle(),
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
                    image.transition(commands, Use::sCopyWrite, Use::sComputeRead);
                });
                return image;
            }

            /// What the pass meters `frame` at, with no bias, less `lift`, stored for a trace of `traced` at the
            /// frame numbered `number`: the frame metered twice, from a reset and then over a time long enough that
            /// the eye closes the whole gap (`sSettling`).
            float settle(const Image& frame, const Image& lift, VkExtent2D traced, std::uint32_t number)
            {
                Device& device = getDevice();
                const ExposurePass pass(device);
                const Buffer read = Buffer::readBack(
                    device.getMakers(), sizeof(float), VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test-exposure-read");
                const auto metering = [&](float elapsed, ExposurePass::EyePast past) {
                    return ExposurePass::Metering{ .mFrame = frame,
                        .mLift = lift,
                        .mTracedWidth = traced.width,
                        .mTracedHeight = traced.height,
                        .mFrameNumber = number,
                        .mElapsedSeconds = elapsed,
                        .mPast = past,
                        .mBias = 1.0f };
                };

                getPool().submitAndWait([&](VkCommandBuffer commands) {
                    pass.record(commands, metering(0.0f, ExposurePass::EyePast::Lost), nullptr);
                });

                // A submit of its own, whose head barrier orders its histogram's clear after the
                // reduction above read it.
                getPool().submitAndWait([&](VkCommandBuffer commands) {
                    pass.record(commands, metering(sSettling, ExposurePass::EyePast::Kept), nullptr);

                    pass.getExposure().transition(commands, Use::sBufferComputeWrite, Use::sBufferCopyRead);
                    pass.getExposure().copyTo(commands, read, sizeof(float));
                    read.orderForHostRead(commands);
                });

                return *static_cast<const float*>(read.map());
            }

            /// What the pass meters a frame of `width` by `height` pixels, every one of them `luminance`, at,
            /// where Night-Eye added `lifted` to each (`settle`).
            float meter(std::uint32_t width, std::uint32_t height, float luminance, float lifted = 0.0f)
            {
                const Image frame = filled(width, height, luminance, "test-exposure-frame");
                const Image lift = filled(width, height, lifted, "test-exposure-lift");
                return settle(frame, lift, VkExtent2D{ width, height }, 0);
            }

            /// One frame a sequence meters: every pixel's luminance, and how it follows the frame
            /// before.
            struct Metered
            {
                std::vector<float> mLuminances;
                float mElapsed = 0.0f;
                bool mReset = true;
            };

            /// What the pass holds after metering `frames` in order, each `sSide` square, with no
            /// bias: the exposure the last one left.
            static constexpr std::uint32_t sSide = 50;

            /// A time over which the eye closes the whole gap to what it meters, either way:
            /// `exp(-1000 / EXPOSURE_RISE_SECONDS)` is nought in a float.
            static constexpr float sSettling = 1000.0f;

            /// The frames that settle the eye on `luminances`: a reset, and the same frame again over
            /// `sSettling`.
            static std::array<Metered, 2> settledOn(const std::vector<float>& luminances)
            {
                return { Metered{ .mLuminances = luminances },
                    Metered{ .mLuminances = luminances, .mElapsed = sSettling, .mReset = false } };
            }

            float meterAll(std::span<const Metered> frames)
            {
                Device& device = getDevice();
                const ExposurePass pass(device);
                const Buffer read = Buffer::readBack(
                    device.getMakers(), sizeof(float), VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test-exposure-read");
                const Image lift = filled(sSide, sSide, 0.0f, "test-exposure-lift");

                for (const Metered& metered : frames)
                {
                    EXPECT_EQ(metered.mLuminances.size(), std::size_t{ sSide } * sSide);
                    std::vector<float> pixels;
                    for (const float luminance : metered.mLuminances)
                        pixels.insert(pixels.end(), { luminance, luminance, luminance, 1.0f });
                    const Image frame = uploaded(VkExtent2D{ sSide, sSide }, pixels, "test-exposure-frame");

                    getPool().submitAndWait([&](VkCommandBuffer commands) {
                        pass.record(commands,
                            ExposurePass::Metering{ .mFrame = frame,
                                .mLift = lift,
                                .mTracedWidth = sSide,
                                .mTracedHeight = sSide,
                                .mFrameNumber = 0,
                                .mElapsedSeconds = metered.mElapsed,
                                .mPast = metered.mReset ? ExposurePass::EyePast::Lost : ExposurePass::EyePast::Kept,
                                .mBias = 1.0f },
                            nullptr);

                        pass.getExposure().transition(commands, Use::sBufferComputeWrite, Use::sBufferCopyRead);
                        pass.getExposure().copyTo(commands, read, sizeof(float));
                        read.orderForHostRead(commands);
                    });
                }

                return *static_cast<const float*>(read.map());
            }
        };

        /// A frame of one luminance, `sSide` square.
        std::vector<float> even(float luminance)
        {
            return std::vector<float>(
                std::size_t{ RtxExposurePassTest::sSide } * RtxExposurePassTest::sSide, luminance);
        }

        /// **The meter leaves out the brightest and the darkest tenth of the lit pixels** (`EXPOSURE_LOW_SHARE`). A
        /// frame at 0.18, the key, with eight per cent of its pixels at a hundred, a few flames in a room: every pixel
        /// between the tenth and the ninetieth share is at the key, so the frame meters as the even one does, to the
        /// bit. Over every lit pixel the flames pulled the eye shut by `(100 / 0.18)^(0.08 · 0.75)`, nearly half.
        ///
        /// **And it adapts in stops**: from an eye metered at 0.18 to a target of 0.018, after `ln 2` of the rising
        /// time constant the eye has closed half the gap in stops, to the geometric mean of the two, where half the
        /// gap in the exposure itself overshot it by `(e + t) / (2 sqrt(e t))`. Back the other way, after `ln 2` of
        /// the falling one, the eye is at the same mean: one rate in stops, at two speeds.
        TEST_F(RtxExposurePassTest, theMeterLeavesOutTheBrightestTenthAndAdaptsInStops)
        {
            std::vector<float> flames = even(0.18f);
            for (std::size_t at = 0; at < flames.size() * 8 / 100; ++at)
                flames[at * 12 % flames.size()] = 100.0f;

            const float keyed = meterAll(settledOn(even(0.18f)));
            EXPECT_EQ(meterAll(settledOn(flames)), keyed) << "the brightest tenth moved the meter";

            const float dark = meterAll(settledOn(even(0.018f)));
            ASSERT_GT(dark, 2.0f * keyed) << "a frame ten times darker wants the eye open";
            ASSERT_LT(dark, Shaders::EXPOSURE_MAX);

            const float half = Shaders::EXPOSURE_RISE_SECONDS * std::numbers::ln2_v<float>;
            const std::array<Metered, 2> settled = settledOn(even(0.18f));
            const float adapted = meterAll(std::array{
                settled[0], settled[1], Metered{ .mLuminances = even(0.018f), .mElapsed = half, .mReset = false } });
            EXPECT_NEAR(adapted, std::sqrt(keyed * dark), std::sqrt(keyed * dark) * 1e-5f) << "half the gap in stops";

            const std::array<Metered, 2> opened = settledOn(even(0.018f));
            const float closed = meterAll(std::array{ opened[0], opened[1],
                Metered{ .mLuminances = even(0.18f),
                    .mElapsed = Shaders::EXPOSURE_FALL_SECONDS * std::numbers::ln2_v<float>,
                    .mReset = false } });
            EXPECT_NEAR(closed, std::sqrt(keyed * dark), std::sqrt(keyed * dark) * 1e-5f)
                << "half the gap in stops, closing";
        }

        /// **An eye with no past takes what its frame meters, outright, and a frame with nothing lit leaves the eye
        /// where it stands.**
        ///
        /// A reset frame of a room at 0.018 holds the exposure the eye settles on there over any time, with no
        /// opening from a day's, and the same whatever eye stood before it: after one settled on the key, the room's
        /// to the bit. A reset frame with nothing lit holds a bright day's, `EXPOSURE_DAY`, `(1/10)^0.75 * 2^-0.5` =
        /// 0.1257. A black frame, every pixel under `EXPOSURE_BLACK`, leaves an eye settled on the key where it was,
        /// to the bit, where a target of one opened it by stops on the frames a load begins with.
        TEST_F(RtxExposurePassTest, anEyeWithNoPastTakesWhatItMetersAndABlackFrameHoldsIt)
        {
            EXPECT_NEAR(Shaders::EXPOSURE_DAY,
                std::pow(1.0f / Shaders::DAYLIGHT_GAIN, Shaders::EXPOSURE_ADAPTATION)
                    * std::exp2(Shaders::EXPOSURE_LIT_STOPS),
                1e-7f);

            const std::vector<float> room = even(0.018f);
            const float roomed = meterAll(settledOn(room));
            ASSERT_GT(roomed, 2.0f * Shaders::EXPOSURE_DAY) << "a room wants the eye open past a day";
            const float atOnce = meterAll(std::array{ Metered{ .mLuminances = room } });
            EXPECT_NEAR(atOnce, roomed, roomed * 1e-5f) << "a frame with no past opened from a day";

            const std::array<Metered, 2> keyed = settledOn(even(0.18f));
            const float settled = meterAll(keyed);
            ASSERT_LT(settled, 0.5f * roomed);
            EXPECT_EQ(meterAll(std::array{ keyed[0], keyed[1], Metered{ .mLuminances = room } }), atOnce)
                << "a frame with no past moved from the eye before it";

            EXPECT_EQ(meterAll(std::array{ keyed[0], keyed[1],
                          Metered{ .mLuminances = even(0.0f), .mElapsed = 1.0f, .mReset = false } }),
                settled)
                << "a black frame moved the eye";
            EXPECT_EQ(meterAll(std::array{ Metered{ .mLuminances = even(0.0f) } }), Shaders::EXPOSURE_DAY)
                << "a black frame with no past";
        }

        /// A frame too large to sum its bins in a word meters as bright as it is.
        ///
        /// **The mean bin is each bin's index times its population, summed**: 255 times the pixels where every pixel
        /// is in the top bin, which passes 2^32 at 16,843,009 of them. 4105 squared is 16,851,025, which a word wraps
        /// to 2,044,079: a mean bin of 0.12 and an exposure of 52 for a frame at a thousand. The top bin stands for
        /// `2^MAX_LOG_LUMINANCE` = 640, which meters `(0.18 / 640)^0.75` = 0.0022 and is held at `EXPOSURE_MIN`.
        TEST_F(RtxExposurePassTest, aFrameTooLargeToSumItsBinsInAWordMetersAsBrightAsItIs)
        {
            EXPECT_FLOAT_EQ(meter(4105, 4105, 1000.0f), Shaders::EXPOSURE_MIN);
        }

        /// **The meter takes Night-Eye's lift back off each pixel**, so no exposure adapts it away: a frame at
        /// 0.75 of which the lift added 0.5 meters as a frame at 0.25 does, to the bit, every value exact in a half;
        /// and a frame the lift alone lit is black to it, which holds the eye where it was.
        TEST_F(RtxExposurePassTest, theMeterTakesNightEyesLiftBackOffWhatItMeasures)
        {
            constexpr std::uint32_t side = 16;
            const float unlifted = meter(side, side, 0.25f);
            EXPECT_EQ(meter(side, side, 0.75f, 0.5f), unlifted);
            EXPECT_NE(meter(side, side, 0.75f), unlifted)
                << "the lift must move the frame for its taking back to say anything";
            EXPECT_EQ(meter(side, side, 0.5f, 0.5f), Shaders::EXPOSURE_DAY) << "a frame the lift alone lit";
        }

        /// **The lift is taken back where the trace stored it**: at the traced pixel under each pixel of a frame an
        /// upscaler made twice as wide a side, in the field the frame's number says (`channelAt`). The lift is 0.5 in
        /// the traced pixels of one field and nought in the other's, and the frame is 0.25 everywhere with the lift
        /// laid over it, so taken back it meters as an even 0.25 does, to the bit. Read under the next frame's swap,
        /// each pixel reads its neighbour's lift: 0.75 is left where the lift was, and nothing where it was not.
        TEST_F(RtxExposurePassTest, theMeterTakesTheLiftBackAtTheTracedPixelUnderEachPixelInItsField)
        {
            constexpr std::uint32_t traced = 8;
            constexpr std::uint32_t shown = 2 * traced;
            constexpr std::uint32_t number = 1;
            const std::uint32_t swap = Shaders::fieldSwapOf(number);
            ASSERT_NE(Shaders::fieldSwapOf(number + 1), swap);
            const auto lit
                = [&](std::uint32_t x, std::uint32_t y) { return Shaders::fieldOf(Shaders::uvec2(x, y), swap) == 0u; };

            const std::uint32_t liftWidth = Shaders::storedWidth(traced);
            std::vector<float> lift(std::size_t{ liftWidth } * traced * 4, 0.0f);
            for (std::uint32_t y = 0; y < traced; ++y)
                for (std::uint32_t x = 0; x < traced; ++x)
                {
                    const Shaders::uvec2 stored = Shaders::storedOf(Shaders::uvec2(x, y), swap, traced);
                    const std::size_t at = (std::size_t{ stored[1] } * liftWidth + stored[0]) * 4;
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        lift[at + channel] = lit(x, y) ? 0.5f : 0.0f;
                }

            std::vector<float> frame;
            for (std::uint32_t y = 0; y < shown; ++y)
                for (std::uint32_t x = 0; x < shown; ++x)
                {
                    const float value = 0.25f
                        + (lit(Shaders::tracedPixelUnder(x, shown, traced), Shaders::tracedPixelUnder(y, shown, traced))
                                ? 0.5f
                                : 0.0f);
                    frame.insert(frame.end(), { value, value, value, 1.0f });
                }

            const Image frameImage = uploaded(VkExtent2D{ shown, shown }, frame, "test-exposure-frame");
            const Image liftImage = uploaded(VkExtent2D{ liftWidth, traced }, lift, "test-exposure-lift");
            const float even = meter(shown, shown, 0.25f);
            EXPECT_EQ(settle(frameImage, liftImage, VkExtent2D{ traced, traced }, number), even);
            EXPECT_NE(settle(frameImage, liftImage, VkExtent2D{ traced, traced }, number + 1), even)
                << "the lift read under the other field's swap";
        }
    }
}
