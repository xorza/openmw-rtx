#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <components/misc/digestwords.hpp>
#include <components/rtx/renderer/denoiserimage.hpp>
#include <components/rtx/renderer/framedigest.hpp>
#include <components/rtx/shaders/digest.h>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/frame/digestimages.hpp>
#include <components/rtxvulkan/frame/digestpass.hpp>
#include <components/rtxvulkan/shaders/shared/fields.h>

namespace Rtx
{
    namespace
    {
        using Lanes = std::array<std::uint32_t, Shaders::DIGEST_LANES>;

        /// One texel as the shader sees it after the load: four words of bits, with the channels
        /// the format lacks filled the way an image load fills them — nought, and one for alpha.
        struct Texel
        {
            std::uint32_t mR = 0;
            std::uint32_t mG = 0;
            std::uint32_t mB = 0;
            std::uint32_t mA = std::bit_cast<std::uint32_t>(1.0f);
        };

        /// The shader's four words, folded on the host in raster order — any order would do, which
        /// is the point of a sum and an exclusive-or.
        Lanes fold(const std::vector<Texel>& texels, const std::uint32_t width)
        {
            Lanes lanes{};
            for (std::size_t at = 0; at < texels.size(); ++at)
            {
                const Texel& texel = texels[at];
                const auto x = static_cast<std::uint32_t>(at % width);
                const auto y = static_cast<std::uint32_t>(at / width);

                const std::uint32_t sum
                    = Shaders::digestTexel(texel.mR, texel.mG, texel.mB, texel.mA, x, y, Shaders::DIGEST_SEED_SUM);
                const std::uint32_t xorSeeded
                    = Shaders::digestTexel(texel.mR, texel.mG, texel.mB, texel.mA, x, y, Shaders::DIGEST_SEED_XOR);

                lanes[0] += sum;
                lanes[1] ^= sum;
                lanes[2] += xorSeeded;
                lanes[3] ^= xorSeeded;
            }

            return lanes;
        }

        /// The four lanes as `DigestPass::unpack` reads them, two words.
        Misc::DigestWords wordsOf(const Lanes& lanes)
        {
            return Misc::DigestWords{ lanes[0] | (std::uint64_t{ lanes[1] } << 32),
                lanes[2] | (std::uint64_t{ lanes[3] } << 32) };
        }

        /// A pattern no two texels share and no row repeats, with signs and a nought in it.
        float valueAt(const std::uint32_t x, const std::uint32_t y, const std::uint32_t channel)
        {
            const float sign = (x + y + channel) % 3 == 0 ? -1.0f : 1.0f;
            if ((x * 7 + y * 3 + channel) % 11 == 0)
                return 0.0f;

            return sign * (static_cast<float>(x) * 0.125f + static_cast<float>(y) * 3.5f + static_cast<float>(channel));
        }

        /// What one record digested: every channel's lanes, the denoiser's words as
        /// `DigestPass::unpack` reads them, and how many lanes past the channels' hold anything.
        struct Digested
        {
            std::vector<Lanes> mChannels;
            FrameDigest mFrame;
            std::size_t mDenoiserLanesHeld = 0;
        };

        struct RtxDigestPassTest : Testing::DeviceTest
        {
            /// Digests `images` and the bound of `denoiser` in one record, from where `from` left
            /// them, over the first image's extent. The pass takes the frame's count of channels, so
            /// the last one given stands in for the rest; they are in the frame's order, and the
            /// denoiser's in fields (`fielded`) as frame number `frame` lays them. The channels `holes` names, a
            /// bit at each one's index, are left null, as a channel kept a texel wide is.
            Digested digest(const std::span<Image* const> images,
                const std::array<const Image*, sDenoiserImageCount>& denoiser = {},
                const ImageUse& from = Use::sTextureSample, const std::uint32_t frame = 0,
                const std::uint32_t holes = 0)
            {
                Device& device = getDevice();
                const DigestPass pass(device);
                const Buffer lanes = Buffer::readBack(
                    device, DigestPass::sBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "digest test lanes");

                std::array<const Image*, Shaders::DIGEST_IMAGES> digested{};
                for (std::size_t at = 0; at < digested.size(); ++at)
                    digested[at] = (holes & (1u << at)) != 0 ? nullptr : images[std::min(at, images.size() - 1)];

                Digested read;
                Batch batch(getPool());
                for (Image* const image : images)
                    image->transition(batch.getCommands(), from, Use::sComputeRead);
                for (const Image* const image : denoiser)
                    if (image != nullptr && std::ranges::find(images, image) == images.end())
                        image->transition(batch.getCommands(), from, Use::sComputeRead);
                const VkExtent2D extent{ images.front()->getWidth(), images.front()->getHeight() };
                const DigestImages bound(digested, 0, denoiser, extent);
                read.mFrame.mDenoiserTaken = bound.getDenoiserTaken();
                pass.record(batch.getCommands(), bound, frame, lanes, nullptr);
                batch.flush();

                const auto* const words = static_cast<const std::uint32_t*>(lanes.map());
                read.mChannels.resize(Shaders::DIGEST_IMAGES);
                for (std::size_t image = 0; image < read.mChannels.size(); ++image)
                    for (std::size_t lane = 0; lane < Shaders::DIGEST_LANES; ++lane)
                        read.mChannels[image][lane] = words[image * Shaders::DIGEST_LANES + lane];
                for (std::size_t lane = static_cast<std::size_t>(Shaders::DIGEST_IMAGES) * Shaders::DIGEST_LANES;
                    lane < DigestImages::sCount * Shaders::DIGEST_LANES; ++lane)
                    read.mDenoiserLanesHeld += words[lane] != 0 ? 1 : 0;

                DigestPass::unpack(lanes, read.mFrame);
                return read;
            }

            /// `values`, `channels` a texel over a frame `width` wide, each pixel's at its stored
            /// place (`storedOf`) under `swap`, and nought in the slot an odd width leaves: what
            /// `upload` takes for an image the denoiser keeps in fields.
            template <class Value>
            static std::vector<Value> fielded(const std::uint32_t width, const std::uint32_t height,
                const std::uint32_t channels, const std::uint32_t swap, const std::vector<Value>& values)
            {
                std::vector<Value> stored(std::size_t{ Shaders::storedWidth(width) } * height * channels, Value{});
                for (std::uint32_t y = 0; y < height; ++y)
                    for (std::uint32_t x = 0; x < width; ++x)
                    {
                        const Shaders::uvec2 at = Shaders::storedOf(Shaders::uvec2(x, y), swap, width);
                        for (std::uint32_t c = 0; c < channels; ++c)
                            stored[(std::size_t{ at[1] } * Shaders::storedWidth(width) + at[0]) * channels + c]
                                = values[(std::size_t{ y } * width + x) * channels + c];
                    }
                return stored;
            }

            /// An image of `channels` values a texel, uploaded and left where a sampler expects it.
            template <class Value>
            Image upload(const std::uint32_t width, const std::uint32_t height, const std::uint32_t channels,
                const VkFormat format, const std::vector<Value>& values, const std::string_view name)
            {
                EXPECT_EQ(values.size(), std::size_t{ width } * height * channels);

                Image image(MemoryUse::Essential, getDevice(),
                    ImageDescription{ .mWidth = width,
                        .mHeight = height,
                        .mFormat = format,
                        .mUsage
                        = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT },
                    name);

                std::vector<VkBufferImageCopy> regions{ wholeLevel(0, 0, VkExtent3D{ width, height, 1 }) };

                Batch batch(getPool());
                uploadImage(batch, image, std::as_bytes(std::span(values)), regions);
                batch.flush();

                return image;
            }
        };

        TEST_F(RtxDigestPassTest, theDeviceDigestIsTheHostsToTheBit)
        {
            // Wider and taller than a workgroup and not a multiple of one, so the overhang folds
            // nothing and the second workgroup's texels land where the host puts them.
            constexpr std::uint32_t width = 37;
            constexpr std::uint32_t height = 21;

            std::vector<float> values;
            std::vector<Texel> texels;
            for (std::uint32_t y = 0; y < height; ++y)
                for (std::uint32_t x = 0; x < width; ++x)
                {
                    Texel texel;
                    texel.mR = std::bit_cast<std::uint32_t>(valueAt(x, y, 0));
                    texel.mG = std::bit_cast<std::uint32_t>(valueAt(x, y, 1));
                    texel.mB = std::bit_cast<std::uint32_t>(valueAt(x, y, 2));
                    texel.mA = std::bit_cast<std::uint32_t>(valueAt(x, y, 3));
                    texels.push_back(texel);
                    for (std::uint32_t channel = 0; channel < 4; ++channel)
                        values.push_back(valueAt(x, y, channel));
                }

            Image image = upload(width, height, 4, VK_FORMAT_R32G32B32A32_SFLOAT, values, "digest test rgba");
            const Lanes expected = fold(texels, width);

            std::array<Image*, 1> once{ &image };
            const Digested digested = digest(once);
            const std::vector<Lanes>& first = digested.mChannels;
            ASSERT_EQ(first.size(), Shaders::DIGEST_IMAGES);
            for (std::size_t slot = 0; slot < first.size(); ++slot)
                for (std::size_t lane = 0; lane < Shaders::DIGEST_LANES; ++lane)
                    EXPECT_EQ(first[slot][lane], expected[lane]) << "image " << slot << " lane " << lane;

            EXPECT_NE(expected[0], 0u) << "a digest of something is not the digest of nothing";
            EXPECT_NE(expected[0], expected[2]) << "the two seeds are two mixes";

            EXPECT_EQ(digest(once, {}, Use::sComputeRead).mChannels, first)
                << "the same image twice is the same digest";

            const std::vector<Lanes> holed = digest(once, {}, Use::sComputeRead, 0, 1u << 3).mChannels;
            EXPECT_EQ(holed[3], Lanes{}) << "a channel the frame has none of digests as nothing";
            EXPECT_EQ(holed[2], expected) << "and moves no other";

            EXPECT_EQ(digested.mFrame.mDenoiserTaken, 0u) << "no denoiser image was handed over";
            EXPECT_EQ(digested.mDenoiserLanesHeld, 0u) << "a stand-in folds nothing";
            for (std::size_t at = 0; at < sDenoiserImageCount; ++at)
                EXPECT_EQ(digested.mFrame.mDenoiser[at], Misc::DigestWords{}) << at;
        }

        TEST_F(RtxDigestPassTest, oneTexelMovesTheDigestAndOnlyItsImage)
        {
            constexpr std::uint32_t width = 20;
            constexpr std::uint32_t height = 18;

            std::vector<float> values(std::size_t{ width } * height * 4);
            for (std::uint32_t at = 0; at < values.size(); ++at)
                values[at] = static_cast<float>(at % 13) * 0.5f;

            Image same = upload(width, height, 4, VK_FORMAT_R32G32B32A32_SFLOAT, values, "digest test same");
            Image other = upload(width, height, 4, VK_FORMAT_R32G32B32A32_SFLOAT, values, "digest test other");

            // The last texel's blue, by one unit in the last place.
            values[values.size() - 2]
                = std::bit_cast<float>(std::bit_cast<std::uint32_t>(values[values.size() - 2]) + 1);
            Image moved = upload(width, height, 4, VK_FORMAT_R32G32B32A32_SFLOAT, values, "digest test moved");

            std::array<Image*, 3> three{ &same, &other, &moved };
            const std::vector<Lanes> lanes = digest(three).mChannels;
            ASSERT_EQ(lanes.size(), Shaders::DIGEST_IMAGES);

            EXPECT_EQ(lanes[0], lanes[1]) << "two images of the same bits digest the same in different lanes";
            EXPECT_NE(lanes[0], lanes[2]) << "one bit of one texel is a different image";
            for (std::size_t lane = 0; lane < Shaders::DIGEST_LANES; ++lane)
                EXPECT_NE(lanes[0][lane], lanes[2][lane]) << "every lane sees the texel, lane " << lane;
        }

        /// And a denoiser image of either kind, bound at its own slot: a float image short of
        /// channels, and a word image, whose missing alpha the load fills with the integer one.
        TEST_F(RtxDigestPassTest, aFormatShortOfChannelsIsReadAsTheLoadFillsIt)
        {
            constexpr std::uint32_t width = 5;
            constexpr std::uint32_t height = 3;

            std::vector<float> values;
            std::vector<Texel> texels;
            for (std::uint32_t y = 0; y < height; ++y)
                for (std::uint32_t x = 0; x < width; ++x)
                {
                    Texel texel;
                    texel.mR = std::bit_cast<std::uint32_t>(valueAt(x, y, 0));
                    texel.mG = std::bit_cast<std::uint32_t>(valueAt(x, y, 1));
                    texels.push_back(texel);
                    values.push_back(valueAt(x, y, 0));
                    values.push_back(valueAt(x, y, 1));
                }

            Image image = upload(width, height, 2, VK_FORMAT_R32G32_SFLOAT, values, "digest test rg");

            std::vector<std::uint32_t> wordValues;
            std::vector<Texel> wordTexels;
            for (std::uint32_t y = 0; y < height; ++y)
                for (std::uint32_t x = 0; x < width; ++x)
                {
                    const std::uint32_t word = x * 977u + y * 31u + 0x80000005u;
                    wordValues.push_back(word);
                    wordTexels.push_back(Texel{ .mR = word, .mA = 1u });
                }
            // **The denoiser's in fields, as it stores them**, at five wide with the slot the odd width
            // leaves, and as an odd frame swaps them: the digest reads each pixel where its field keeps
            // it in that frame, so it comes to the frame order's. Read as frame nought lays them, each
            // pixel would be its neighbour's.
            constexpr std::uint32_t frame = 1;
            const std::uint32_t swap = Shaders::fieldSwapOf(frame);
            const std::uint32_t stored = Shaders::storedWidth(width);
            const Image paneMean = upload(stored, height, 2, VK_FORMAT_R32G32_SFLOAT,
                fielded(width, height, 2, swap, values), "digest test rg in fields");
            const Image words = upload(stored, height, 1, VK_FORMAT_R32_UINT,
                fielded(width, height, 1, swap, wordValues), "digest test words");

            std::array<const Image*, sDenoiserImageCount> denoiser{};
            denoiser[static_cast<std::size_t>(DenoiserImage::PaneMean)] = &paneMean;
            denoiser[static_cast<std::size_t>(DenoiserImage::SkyShadowLevel0)] = &words;

            std::array<Image*, 1> once{ &image };
            const Digested digested = digest(once, denoiser, Use::sTextureSample, frame);
            const std::vector<Lanes>& lanes = digested.mChannels;
            ASSERT_EQ(lanes.size(), Shaders::DIGEST_IMAGES);
            EXPECT_EQ(lanes[0], fold(texels, width)) << "blue reads as nought and alpha as one";

            EXPECT_EQ(digested.mFrame.mDenoiserTaken,
                (1u << static_cast<std::size_t>(DenoiserImage::PaneMean))
                    | (1u << static_cast<std::size_t>(DenoiserImage::SkyShadowLevel0)));
            EXPECT_EQ(digested.mDenoiserLanesHeld, 2 * Shaders::DIGEST_LANES)
                << "the two bound images' lanes and nothing of the stand-ins";
            for (std::size_t at = 0; at < sDenoiserImageCount; ++at)
            {
                const auto named = static_cast<DenoiserImage>(at);
                const Misc::DigestWords expected = named == DenoiserImage::PaneMean ? wordsOf(fold(texels, width))
                    : named == DenoiserImage::SkyShadowLevel0                       ? wordsOf(fold(wordTexels, width))
                                                                                    : Misc::DigestWords{};
                EXPECT_EQ(digested.mFrame.mDenoiser[at], expected) << sDenoiserImageNames.name(named);
            }
        }
    }
}
