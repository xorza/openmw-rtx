#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec3f>
#include <volk.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/hostwritten.hpp>
#include <apps/components_tests/rtxvulkan/support/device/readback.hpp>
#include <components/rtx/frame/bluenoise.hpp>
#include <components/rtx/shaders/colour.h>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>
#include <components/rtxvulkan/display/tonepass.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>
#include <components/rtxvulkan/shaders/shared/tone.h>
#include <components/rtxvulkan/texture/texture.hpp>
#include <components/rtxvulkan/texture/texturearrival.hpp>
#include <components/rtxvulkan/texture/texturepasses.hpp>

namespace Rtx
{
    namespace
    {
        /// Greys from a dark one to a lamp's, and one past any display's peak.
        constexpr std::array sGreys{ 0.05f, 0.3f, 1.0f, 3.0f, 40.0f };

        struct RtxTonePassTest : Testing::DeviceTest
        {
            struct Asked
            {
                float mHeadroom = 1.0f;
                float mGlare = 0.0f;
                float mInverseGamma = 1.0f;
            };

            /// What the pass shows `sGreys` as in an HDR target, red of each: no pyramid, no star sheet and no dither.
            std::vector<float> shown(const Asked& asked)
            {
                const Device& device = getDevice();
                const VkExtent2D extent{ static_cast<std::uint32_t>(sGreys.size()), 1 };

                std::vector<float> pixels;
                for (const float grey : sGreys)
                    pixels.insert(pixels.end(), { grey, grey, grey, 1.0f });
                const VkFormat halves = PresentTarget::formatOf(PictureRange::Hdr);
                const Image colour = Testing::makeTestImage(device, extent, halves, "test radiance");
                Testing::paintHalves(device, colour, pixels);
                const Image target = Testing::makeTestImage(device, extent, halves, "test target");
                const Image backdrop
                    = Testing::makeTestImage(device, extent, toVulkanFormat(GBUFFER_BACKDROP), "test backdrop");
                const Image surface
                    = Testing::makeTestImage(device, extent, toVulkanFormat(GBUFFER_SURFACE), "test surface");

                constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
                const float one = 1.0f;
                const Buffer exposure = Testing::hostWritten(getPool(), std::span<const float>(&one, 1), storage);
                const Buffer sun = Testing::hostWritten(getPool(), std::span<const float>(&one, 1), storage);
                const Buffer noise = Testing::hostWritten(getPool(), std::span<const std::uint32_t>(sBlueNoise),
                    storage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);

                const TexturePasses passes(device);
                TextureArrival arrival(device);
                const SetLayout layout = TextureArray::describeLayout(device);
                const TonePass pass(device, layout);
                Batch batch(getPool());
                TextureArray textures(device, batch, layout, passes, arrival, 1);
                Uploads uploads(batch);
                textures.sync(FrameSlot{}, uploads);
                uploads.order();

                Shaders::ToneConstants constants{};
                constants.mTextureTexels = textures.getTexelsAddress(FrameSlot{});
                constants.mBlueNoise = noise.addressFor();
                constants.mTracedWidth = extent.width;
                constants.mTracedHeight = extent.height;
                constants.mBackdrop = Shaders::BACKDROP_STARS;
                constants.mCamera.mWidth = extent.width;
                constants.mCamera.mHeight = extent.height;
                constants.mStars.mTexture = Shaders::NO_TEXTURE;
                constants.mGlareColour = osg::Vec3f(1.0f, 1.0f, 1.0f);
                constants.mGlareAmount = asked.mGlare;
                constants.mInverseGamma = asked.mInverseGamma;
                constants.mHeadroom = asked.mHeadroom;

                const VkCommandBuffer commands = batch.getCommands();
                target.transition(commands, Use::sUndefined, Use::sComputeWrite);
                backdrop.transition(commands, Use::sUndefined, Use::sComputeRead);
                surface.transition(commands, Use::sUndefined, Use::sComputeRead);
                pass.record(commands,
                    Tone{ .mColour = colour,
                        .mExposure = exposure,
                        .mSunGlare = sun,
                        .mBackdrop = backdrop,
                        .mSurface = surface,
                        .mTextures = textures.getSet(FrameSlot{}),
                        .mTarget = target,
                        .mConstants = constants },
                    nullptr);
                batch.flush();

                std::vector<float> reds;
                const std::vector<float> read = Testing::readHalves(device, target);
                for (std::size_t at = 0; at < read.size(); at += 4)
                    reds.push_back(read[at]);
                return reds;
            }

            /// The display value `grey` owes under `headroom`: the grade, the curve, and the encoding past white.
            static float owed(const float grey, const float headroom)
            {
                const float graded = grey * Shaders::contrastScale(grey, Shaders::TONE_CONTRAST);
                return Shaders::encodeSrgb(Shaders::toneMapGrey(graded, headroom));
            }
        };

        /// **The picture rises over white by the display's headroom and no further**, and what stands under the
        /// compression is one picture at every headroom.
        TEST_F(RtxTonePassTest, lightRisesOverWhiteUnderTheHeadroom)
        {
            for (const float headroom : { 1.0f, 2.0f, 5.0f })
            {
                const std::vector<float> reds = shown({ .mHeadroom = headroom });
                ASSERT_EQ(reds.size(), sGreys.size());
                for (std::size_t at = 0; at < sGreys.size(); ++at)
                {
                    EXPECT_NEAR(reds[at], owed(sGreys[at], headroom), 2.0e-3f) << sGreys[at] << " at " << headroom;
                    EXPECT_LE(reds[at], Shaders::encodeSrgb(headroom));
                }
            }
            EXPECT_EQ(shown({ .mHeadroom = 5.0f })[0], shown({ .mHeadroom = 1.0f })[0]);
            EXPECT_GT(shown({ .mHeadroom = 5.0f })[4], 1.5f);
        }

        /// **The sun's glare lifts a pixel to white at the most, and takes nothing off one past it**; the player's
        /// gamma moves the darks and leaves what stands over white.
        TEST_F(RtxTonePassTest, theGlareAndTheGammaEndAtWhite)
        {
            const std::vector<float> washed = shown({ .mHeadroom = 5.0f, .mGlare = 1.0f });
            EXPECT_EQ(washed[0], 1.0f);
            EXPECT_EQ(washed[1], 1.0f);
            EXPECT_NEAR(washed[4], owed(sGreys[4], 5.0f), 2.0e-3f) << "the glare darkened a light over white";

            const std::vector<float> lifted = shown({ .mHeadroom = 5.0f, .mInverseGamma = 0.5f });
            EXPECT_NEAR(lifted[0], std::sqrt(owed(sGreys[0], 5.0f)), 2.0e-3f);
            EXPECT_NEAR(lifted[4], owed(sGreys[4], 5.0f), 2.0e-3f) << "the gamma moved a light over white";
        }
    }
}
