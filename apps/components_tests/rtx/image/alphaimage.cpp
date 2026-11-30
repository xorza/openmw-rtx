#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC, RGTC and BPTC formats, which Windows's gl.h lacks
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/bc7block.hpp>
#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/rtx/image/alphaimage.hpp>
#include <components/rtx/image/alpharange.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>

namespace Rtx
{
    namespace
    {
        /// One block of `format`, described the way a file's texture arrives (`TextureData`).
        Testing::TestTexture oneBlock(const TextureFormat format, std::initializer_list<std::uint8_t> bytes)
        {
            Testing::TestTexture texture;
            texture.mBytes.assign(bytes);
            texture.mLevels.assign(1, MipLevel{ 0, 4, 4 });
            texture.describe(4, 4, "one block", format);
            return texture;
        }

        /// The same, of a block already in bytes.
        Testing::TestTexture oneBlock(const TextureFormat format, std::span<const std::byte> bytes)
        {
            Testing::TestTexture texture;
            for (const std::byte byte : bytes)
                texture.mBytes.push_back(std::to_integer<std::uint8_t>(byte));
            texture.mLevels.assign(1, MipLevel{ 0, 4, 4 });
            texture.describe(4, 4, "one block", format);
            return texture;
        }

        /// BC2 states alpha outright: four bits a texel, widened so that fifteen is opaque.
        ///
        /// The nibbles below run 0, 1, 2 … 15 across the block in texel order, so every one of the
        /// sixteen values is asserted at once and a decoder that swapped the two halves of a byte or
        /// walked the texels in column order fails on the second texel.
        TEST(RtxAlphaImageTest, bc2StatesFourBitsATexelWidenedSoFifteenIsOpaque)
        {
            // Texel 0 in the low nibble of the first byte, texel 1 in its high nibble.
            const Testing::TestTexture block = oneBlock(
                TextureFormat::Bc2Srgb, { 0x10, 0x32, 0x54, 0x76, 0x98, 0xBA, 0xDC, 0xFE, 0, 0, 0, 0, 0, 0, 0, 0 });

            const AlphaImage alpha(block.mData);
            ASSERT_EQ(alpha.getWidth(), 4u);

            for (std::uint32_t texel = 0; texel < 16; ++texel)
            {
                // Seventeen and not sixteen: fifteen has to land on 255, or nothing is ever opaque.
                const auto expected = static_cast<std::uint8_t>(texel * 17);
                EXPECT_EQ(alpha.at(0, texel % 4, texel / 4), expected) << "texel " << texel;
            }

            EXPECT_EQ(alpha.at(0, 3, 3), 255) << "the last nibble is fifteen and must be fully opaque";
        }

        /// BC3 builds a palette from two endpoints, and which palette depends on their order. **Both spellings,
        /// because a decoder that assumed one reads half the blocks wrong**: with the first endpoint the larger,
        /// all eight entries are interpolated; with it smaller, six are and the last two are nought and full
        /// outright, the spelling a texture with hard cutout edges is compressed into.
        TEST(RtxAlphaImageTest, bc3InterpolatesEightWaysDescendingAndSixWithTheEndsAscending)
        {
            // Indices are three bits each, little-endian over six bytes. All zero picks endpoint one,
            // so the first texel is the first endpoint in both spellings below.
            const Testing::TestTexture descending = oneBlock(
                TextureFormat::Bc3Srgb, { 255, 0, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0, 0, 0, 0, 0, 0, 0, 0 });
            const Testing::TestTexture ascending = oneBlock(
                TextureFormat::Bc3Srgb, { 0, 255, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0, 0, 0, 0, 0, 0, 0, 0 });

            // 0x888888888888 taken three bits at a time from the bottom gives indices 0, 1, 2, 4
            // repeating, which reaches four of the eight entries without hand-packing all sixteen.
            const AlphaImage high(descending.mData);
            const AlphaImage low(ascending.mData);

            EXPECT_EQ(high.at(0, 0, 0), 255) << "index nought is the first endpoint";
            EXPECT_EQ(low.at(0, 0, 0), 0);

            // Entry one is the second endpoint under both spellings.
            EXPECT_EQ(high.at(0, 1, 0), 0);
            EXPECT_EQ(low.at(0, 1, 0), 255);

            // Entry two is where the two palettes part: descending divides the span into sevenths and
            // ascending into fifths, each rounded to the nearest byte, so 6*255/7 = 218.57 is 219
            // against 1*255/5 = 51.
            EXPECT_EQ(high.at(0, 2, 0), 219);
            EXPECT_EQ(low.at(0, 2, 0), 51);

            // And entry four, further along the same two ramps: 4*255/7 = 145.71 is 146, against
            // 3*255/5 = 153.
            EXPECT_EQ(high.at(0, 3, 0), 146);
            EXPECT_EQ(low.at(0, 3, 0), 153);

            // **The last two entries are what the ascending spelling is for**, and the case a cutout
            // texture is compressed into: they are nought and full outright rather than interpolated,
            // so a hard edge survives the block. Indices six and seven, packed into the first two
            // texels: 0b111'110 is 0x3E.
            const Testing::TestTexture ends
                = oneBlock(TextureFormat::Bc3Srgb, { 0, 255, 0x3E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 });
            const Testing::TestTexture ramp
                = oneBlock(TextureFormat::Bc3Srgb, { 255, 0, 0x3E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 });

            const AlphaImage terminal(ends.mData);
            EXPECT_EQ(terminal.at(0, 0, 0), 0) << "entry six is nothing at all, not an interpolated step";
            EXPECT_EQ(terminal.at(0, 1, 0), 255) << "and entry seven is fully opaque";

            // The same indices under the descending spelling are ordinary steps of the ramp, which is
            // what says the two palettes really are different tables and not one with a flag on it.
            // 2*255/7 = 72.86 rounds up to 73, and 1*255/7 = 36.43 down to 36.
            const AlphaImage stepped(ramp.mData);
            EXPECT_EQ(stepped.at(0, 0, 0), 73);
            EXPECT_EQ(stepped.at(0, 1, 0), 36);
        }

        /// BC7 states its alpha in the block it decodes whole: the shared mode 6 block (`Testing::sharedBc7Block`)
        /// holds 254 in every texel but the sixth, 120, and the last, 1. A mode 5 block keeps its alpha on indices of
        /// its own and can trade it with a colour: red 0 and 255 under alpha 10 and 250, rotation 1, so a texel of
        /// colour index nought and alpha index nought has the red's nought as its alpha, and the second texel, colour
        /// index 2 and alpha index 1, the red's `(43 × 255 + 32) >> 6 = 171`.
        TEST(RtxAlphaImageTest, bc7StatesItsAlphaInTheBlockItDecodesWhole)
        {
            const std::array<std::byte, 16> shared = Testing::sharedBc7Block();
            const AlphaImage mode6(oneBlock(TextureFormat::Bc7Srgb, std::span(shared)).mData);
            for (std::uint32_t texel = 0; texel < 16; ++texel)
                EXPECT_EQ(mode6.at(0, texel % 4, texel / 4), texel == 5 ? 120 : (texel == 15 ? 1 : 254))
                    << "texel " << texel;

            std::array<std::uint32_t, 16> colourIndices{};
            std::array<std::uint32_t, 16> alphaIndices{};
            colourIndices[1] = 2;
            alphaIndices[1] = 1;
            const std::array<std::byte, 16> rotated
                = Testing::bc7Mode5(1, { 0, 64, 0 }, { 127, 64, 0 }, 10, 250, colourIndices, alphaIndices);
            const AlphaImage mode5(oneBlock(TextureFormat::Bc7Unorm, std::span(rotated)).mData);
            EXPECT_EQ(mode5.at(0, 0, 0), 0) << "the red's nought, traded";
            EXPECT_EQ(mode5.at(0, 1, 0), 171);
        }

        /// BC1 has no alpha channel at all — it has a fourth palette entry meaning "nothing here", and
        /// only when the endpoints are stored ascending.
        TEST(RtxAlphaImageTest, bc1IsCutoutOrNothingAndOnlyWhenItsEndpointsAscend)
        {
            // Endpoints 0x0000 then 0xFFFF: ascending, so index three is the transparent entry.
            const Testing::TestTexture cutout
                = oneBlock(TextureFormat::Bc1RgbaSrgb, { 0x00, 0x00, 0xFF, 0xFF, 0xE4, 0, 0, 0 });

            // The same block with the endpoints the other way round is opaque throughout, index three
            // included — the bits did not move, only what they mean.
            const Testing::TestTexture opaque
                = oneBlock(TextureFormat::Bc1RgbaSrgb, { 0xFF, 0xFF, 0x00, 0x00, 0xE4, 0, 0, 0 });

            const AlphaImage cut(cutout.mData);
            const AlphaImage solid(opaque.mData);

            // 0xE4 is 11 10 01 00: texels 0..3 take indices 0, 1, 2, 3.
            EXPECT_EQ(cut.at(0, 0, 0), 255);
            EXPECT_EQ(cut.at(0, 1, 0), 255);
            EXPECT_EQ(cut.at(0, 2, 0), 255);
            EXPECT_EQ(cut.at(0, 3, 0), 0) << "index three is the hole, and only in the ascending spelling";

            for (std::uint32_t x = 0; x < 4; ++x)
                EXPECT_EQ(solid.at(0, x, 0), 255) << "descending endpoints spend index three on a colour";
        }

        /// Uncompressed textures state alpha as the fourth byte whichever order the three colours are in.
        TEST(RtxAlphaImageTest, theUncompressedSpellingsTakeAlphaFromTheFourthByte)
        {
            for (const TextureFormat format :
                { TextureFormat::Rgba8Unorm, TextureFormat::Rgba8Srgb, TextureFormat::Bgra8Srgb })
            {
                std::vector<std::byte> bytes(4 * 4 * 4, std::byte{ 0 });
                for (std::uint32_t texel = 0; texel < 16; ++texel)
                    bytes[texel * 4 + 3] = std::byte{ static_cast<std::uint8_t>(texel * 16) };

                const MipLevel level{ 0, 4, 4 };
                const TextureData texture{
                    .mFormat = format,
                    .mWidth = 4,
                    .mHeight = 4,
                    .mBytes = bytes,
                    .mLevels = std::span(&level, 1),
                };

                const AlphaImage alpha(texture);
                for (std::uint32_t texel = 0; texel < 16; ++texel)
                    EXPECT_EQ(alpha.at(0, texel % 4, texel / 4), static_cast<std::uint8_t>(texel * 16))
                        << "texel " << texel << " of format " << static_cast<std::int32_t>(format);
            }
        }

        /// The whole mip chain is decoded, because the whole mip chain is what the shader can read:
        /// `candidateStops` samples the mask at the level the ray's cone resolves to. The two levels below
        /// disagree outright, so a level read from the wrong offset, or skipped, comes back with the other's values.
        TEST(RtxAlphaImageTest, everyLevelTheFileCarriesIsDecodedAndNotOnlyTheLargest)
        {
            // Four by four at 40, then two by two at 200. A real chain averages; these do not, so that
            // reading the wrong level is a failure rather than a rounding difference.
            std::vector<std::byte> bytes(4 * 4 * 4 + 2 * 2 * 4, std::byte{ 0 });
            for (std::size_t texel = 0; texel < 16; ++texel)
                bytes[texel * 4 + 3] = std::byte{ 40 };
            for (std::size_t texel = 0; texel < 4; ++texel)
                bytes[4 * 4 * 4 + texel * 4 + 3] = std::byte{ 200 };

            const std::array<MipLevel, 2> levels{ MipLevel{ 0, 4, 4 }, MipLevel{ 4 * 4 * 4, 2, 2 } };
            const TextureData texture{
                .mFormat = TextureFormat::Rgba8Unorm,
                .mWidth = 4,
                .mHeight = 4,
                .mBytes = bytes,
                .mLevels = levels,
            };

            const AlphaImage alpha(texture);

            ASSERT_EQ(alpha.getLevelCount(), 2u);
            EXPECT_EQ(alpha.getWidth(), 4u);
            EXPECT_EQ(alpha.getHeight(), 4u);
            EXPECT_EQ(alpha.getLevel(1).mWidth, 2u);
            EXPECT_EQ(alpha.getLevel(1).mHeight, 2u);

            for (std::uint32_t texel = 0; texel < 16; ++texel)
                EXPECT_EQ(alpha.at(0, texel % 4, texel / 4), 40) << "texel " << texel << " of the largest level";
            for (std::uint32_t texel = 0; texel < 4; ++texel)
                EXPECT_EQ(alpha.at(1, texel % 2, texel / 2), 200) << "texel " << texel << " of the level below it";

            // The levels take 4 × 4 × 4 + 2 × 2 × 4 = 80 bytes, every one there is: a byte fewer leaves
            // the second level 15 of its 16, and a reader asserts rather than reading it as opaque.
            EXPECT_TRUE(texture.levelsFit());
            TextureData shortOfOne = texture;
            shortOfOne.mBytes = std::span(bytes).first(bytes.size() - 1);
            EXPECT_FALSE(shortOfOne.levelsFit());
            TextureData pastTheEnd = texture;
            pastTheEnd.mBytes = std::span(bytes).first(4 * 4 * 4 - 1);
            EXPECT_FALSE(pastTheEnd.levelsFit()) << "the second level begins past the last byte";
            Testing::expectAssertDies(
                [&] { AlphaImage{ shortOfOne }; }, "an alpha read of a description short of its bytes");
        }

        /// A texture with no levels is one whose cutout could not be read, and nothing is invented for
        /// it: a caller that cannot answer for a mask has to leave its geometry asking.
        TEST(RtxAlphaImageTest, aTextureWithNothingInItDecodesToNothingAtAll)
        {
            const TextureData nothing{};
            const AlphaImage alpha(nothing);

            EXPECT_TRUE(alpha.isEmpty());
            EXPECT_EQ(alpha.getLevelCount(), 0u);
            EXPECT_EQ(alpha.getWidth(), 0u);
            EXPECT_TRUE(nothing.levelsFit()) << "no level is a level that fits";
        }

        /// An image read again is the texture it was handed and nothing of the one before, and it costs the heap
        /// nothing to say so. `ChainBuild` and `TextureHands` keep one of these through a cell's worth of
        /// textures: one that carried the last texture's levels through would weigh one texture's colours by
        /// another's alpha, and one that gave its room back would go to the heap once a texture.
        TEST(RtxAlphaImageTest, anImageReadAgainIsTheNewTextureAndKeepsTheRoomOfTheLast)
        {
            std::vector<std::byte> bytes(2 * 2 * 4, std::byte{ 0 });
            for (std::size_t texel = 0; texel < 4; ++texel)
                bytes[texel * 4 + 3] = std::byte{ 77 };

            const std::array<MipLevel, 1> levels{ MipLevel{ 0, 2, 2 } };
            const TextureData texture{
                .mFormat = TextureFormat::Rgba8Unorm,
                .mWidth = 2,
                .mHeight = 2,
                .mBytes = bytes,
                .mLevels = levels,
            };

            AlphaImage alpha;
            alpha.build(texture);
            ASSERT_EQ(alpha.getLevelCount(), 1u);
            ASSERT_EQ(alpha.at(0, 0, 0), 77);

            alpha.build(TextureData{});
            EXPECT_TRUE(alpha.isEmpty()) << "the last texture's levels came through";

            const std::size_t spent = Testing::allocationsIn([&] { alpha.build(texture); });

            EXPECT_EQ(spent, 0u) << "a rebuild reached the heap " << spent << " times";
            EXPECT_EQ(alpha.at(0, 1, 1), 77);
        }

        /// Two texels by two, in the plain spelling `describeImage` reads.
        osg::ref_ptr<osg::Image> makeAlphaImage(std::array<std::uint8_t, 4> alphas)
        {
            osg::ref_ptr<osg::Image> image = Testing::makeImage("paint.dds", 2, 2);

            for (std::size_t texel = 0; texel < alphas.size(); ++texel)
            {
                for (std::size_t channel = 0; channel < 3; ++channel)
                    image->data()[texel * 4 + channel] = 255;
                image->data()[texel * 4 + 3] = alphas[texel];
            }

            return image;
        }

        /// A wisp is told from a mask by whether the paint ever closes, and 255 is the whole test.
        ///
        /// **One below solid is a wisp and solid is a mask**: a leaf card is opaque wherever the artist drew leaf,
        /// and `Tx_Dagoth_Cloud` peaks at seven fifteenths of the way up, 119, so a test at anything but the top
        /// would call some leaf a cloud. The solid texel is last, so a walk that answered off the first texel it
        /// read fails.
        TEST(RtxAlphaImageTest, reachesSolidIsTrueOnlyWhereSomeTexelIsFullyOpaque)
        {
            // One preprocessor for all four, which is how a thread holds it: a cell asks this once
            // per translucent diffuse map it arrives with.
            ContentPreprocessor content;

            EXPECT_TRUE(content.facts(*makeAlphaImage({ 0, 119, 254, 255 })).mReachesSolid)
                << "one solid texel is a mask";
            EXPECT_FALSE(content.facts(*makeAlphaImage({ 0, 119, 254, 254 })).mReachesSolid)
                << "one short of solid is a wisp";
            EXPECT_FALSE(content.facts(*makeAlphaImage({ 119, 119, 119, 119 })).mReachesSolid)
                << "the blight cloud's own peak";
            EXPECT_TRUE(content.facts(*makeAlphaImage({ 255, 255, 255, 255 })).mReachesSolid)
                << "an untextured surface's stand-in";

            // **A spare byte is no alpha**: an X8 file, whose fourth byte the header gave no mask,
            // is opaque wherever its byte reads, nought included, as GL samples the `GL_RGB`
            // OpenSceneGraph states it in.
            for (const GLenum order : std::array<GLenum, 2>{ GL_RGBA, GL_BGRA })
            {
                const osg::ref_ptr<osg::Image> spare = makeAlphaImage({ 0, 0, 0, 0 });
                spare->setPixelFormat(order);
                spare->setInternalTextureFormat(GL_RGB);
                EXPECT_TRUE(content.facts(*spare).mReachesSolid) << "a spare byte of nought cut a hole, " << order;
            }
        }

        /// How many bytes OpenSceneGraph counts in one level of `spelling`, which `describeImage` holds
        /// an image's levels to.
        std::size_t countedBytes(GLenum spelling, std::uint32_t width, std::uint32_t height)
        {
            return osg::Image::computeImageSizeInBytes(
                static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), 1, spelling, GL_UNSIGNED_BYTE, 1);
        }

        /// One BC7 block in its sRGB spelling, `width` by `height` texels of it in the image, as `makeBlockImage` hands
        /// one over.
        osg::ref_ptr<osg::Image> makeBc7Image(
            std::uint32_t width, std::uint32_t height, const std::array<std::byte, 16>& block)
        {
            auto* const data = new std::uint8_t[block.size()];
            for (std::size_t at = 0; at < block.size(); ++at)
                data[at] = std::to_integer<std::uint8_t>(block[at]);

            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->setFileName("block.dds");
            image->setImage(static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), 1,
                static_cast<GLint>(GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM), GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM,
                GL_UNSIGNED_BYTE, data, osg::Image::USE_NEW_DELETE);
            return image;
        }

        /// One block of `spelling`, `width` by `height` texels of it in the image — fewer than four
        /// where the block pads past the picture's edge, which a BC file two texels wide does. The
        /// block is handed over whole, as the DDS loader hands over a file's: `allocateImage` counts
        /// a level under four texels a side by its texels, four bytes of a two-by-two BC3's sixteen.
        osg::ref_ptr<osg::Image> makeBlockImage(
            GLenum spelling, std::uint32_t width, std::uint32_t height, std::initializer_list<std::uint8_t> bytes)
        {
            auto* const data = new std::uint8_t[bytes.size()];
            std::copy(bytes.begin(), bytes.end(), data);

            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->setFileName("block.dds");
            image->setImage(static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), 1,
                static_cast<GLint>(spelling), spelling, GL_UNSIGNED_BYTE, data, osg::Image::USE_NEW_DELETE);
            return image;
        }

        /// A block format answers a block at a time, and stops at the first solid one, so the
        /// answer is read off the block's own spelling: a BC1 block with its endpoints descending
        /// has four opaque colours and no hole; ascending, its fourth index is the hole and any
        /// other index is paint. A BC3 block ascending spends index seven on 255 outright.
        ///
        /// **A texel the block pads past the picture's edge says nothing about the picture.** A
        /// two-by-two BC3 image is one sixteen-texel block, and a 255 in a texel outside the two
        /// by two is one nothing ever draws. The block below puts 200 in the four texels of the
        /// picture and 255 in texel three, which is inside the block and outside a two-by-two, and
        /// inside a four-by-four: indices `1, 1, 0, 7, 1, 1` over texels nought to five are
        /// `1 | 1 << 3 | 7 << 9 | 1 << 12 | 1 << 15 = 0x9E09`, little-endian `09 9E`.
        TEST(RtxAlphaImageTest, aBlockFormatReachesSolidByItsBlocksAndNeverByItsPadding)
        {
            ContentPreprocessor content;

            EXPECT_TRUE(content
                    .facts(*makeBlockImage(
                        GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 4, { 0xFF, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF }))
                    .mReachesSolid)
                << "descending endpoints: four colours and no hole";
            EXPECT_FALSE(content
                    .facts(*makeBlockImage(
                        GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 4, { 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF }))
                    .mReachesSolid)
                << "ascending endpoints and every index three: all hole";
            EXPECT_TRUE(content
                    .facts(*makeBlockImage(
                        GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 4, { 0x00, 0x00, 0xFF, 0xFF, 0xFC, 0xFF, 0xFF, 0xFF }))
                    .mReachesSolid)
                << "ascending endpoints and one index nought: one texel of paint";

            // Where OpenSceneGraph counts the level short of its block, `describeImage` refuses the
            // image, and a refused image answers what changes nothing about how the surface is traced.
            const bool wholeBlock = countedBytes(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 2, 2) == 16;
            EXPECT_EQ(content
                          .facts(*makeBlockImage(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 2, 2,
                              { 0, 200, 0x09, 0x9E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }))
                          .mReachesSolid,
                !wholeBlock)
                << "the 255 is in the padding";
            EXPECT_TRUE(content
                    .facts(*makeBlockImage(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 4, 4,
                        { 0, 200, 0x09, 0x9E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }))
                    .mReachesSolid)
                << "the same block whole: texel three is in the picture";
            EXPECT_FALSE(content
                    .facts(*makeBlockImage(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 4, 4,
                        { 200, 0, 0x09, 0x9E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 }))
                    .mReachesSolid)
                << "descending from 200, index seven is a step of the ramp and nothing reaches 255";

            // BC7, its blocks decoded whole: the shared block's alpha peaks at 254; a mode 6 block whose second
            // endpoint's alpha is 127 and p-bit 1, 255, chosen by texel three alone, the first endpoint's 254 in
            // every other texel.
            EXPECT_FALSE(content.facts(*makeBc7Image(4, 4, Testing::sharedBc7Block())).mReachesSolid)
                << "BC7 whose alpha peaks at 254";
            std::array<std::uint32_t, 16> third{};
            third[3] = 15;
            const std::array<std::byte, 16> solidThird
                = Testing::bc7Mode6({ 0, 0, 0, 127 }, { 0, 0, 0, 127 }, 0, 1, third);
            EXPECT_TRUE(content.facts(*makeBc7Image(4, 4, solidThird)).mReachesSolid) << "BC7 whose texel three is 255";
            const bool wholeBc7 = countedBytes(GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, 2, 2) == 16;
            EXPECT_EQ(content.facts(*makeBc7Image(2, 2, solidThird)).mReachesSolid, !wholeBc7)
                << "BC7's 255 in the padding";
        }

        /// **The heights a relief spans are its lowest and its highest texel, whatever spells them.**
        ///
        /// Loose, the fourth byte of each texel. BC3 descending from 200 to 40, indices 0, 1, 2 and 4
        /// repeating (`0x88` six times): the endpoints, `(6 * 200 + 40 + 3) / 7 = 177` and
        /// `(4 * 200 + 3 * 40 + 3) / 7 = 131`, so 40 to 200. Ascending from 40 to 200, its six-entry
        /// palette with nought and 255 last: index one in texel nought and nought in the rest is 200
        /// and 40; index six in texel nought and one in texel one, `6 | 1 << 3 = 0x0E`, is nought,
        /// 200 and 40. A BC1 block all hole is nought throughout. And a texel the block pads past
        /// the picture's edge bounds nothing: the two-by-two block of
        /// `aBlockFormatReachesSolidByItsBlocksAndNeverByItsPadding` holds 200 in the picture and 255
        /// in its padding.
        TEST(RtxAlphaImageTest, alphaRangeIsTheLowestAndTheHighestTexelOfThePicture)
        {
            ContentPreprocessor content;
            const auto range = [&](const osg::ref_ptr<osg::Image>& image) {
                const AlphaRange read = content.facts(*image).mAlphaRange;
                return std::array<std::int32_t, 2>{ read.mLow, read.mHigh };
            };
            using Range = std::array<std::int32_t, 2>;

            EXPECT_EQ(range(makeAlphaImage({ 30, 90, 200, 120 })), (Range{ 30, 200 })) << "loose";

            // **And what a cut at a half misstates of it**, `Σ min(a, 255 − a) / Σ a`: of `0, 255, 128, 64`, `127 + 64
            // = 191` of 447, 0.427293; nothing of a mask whose texels are nought or solid; nothing where nothing is
            // painted.
            EXPECT_FLOAT_EQ(content.facts(*makeAlphaImage({ 0, 255, 128, 64 })).mCutMisstates, 191.0f / 447.0f);
            EXPECT_EQ(content.facts(*makeAlphaImage({ 0, 255, 255, 0 })).mCutMisstates, 0.0f);
            EXPECT_EQ(content.facts(*makeAlphaImage({ 0, 0, 0, 0 })).mCutMisstates, 0.0f);
            EXPECT_EQ(range(makeBlockImage(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 4, 4,
                          { 200, 40, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0, 0, 0, 0, 0, 0, 0, 0 })),
                (Range{ 40, 200 }))
                << "eight entries";
            EXPECT_EQ(range(makeBlockImage(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 4, 4,
                          { 40, 200, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 })),
                (Range{ 40, 200 }))
                << "six entries, and neither end named";
            EXPECT_EQ(range(makeBlockImage(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 4, 4,
                          { 40, 200, 0x0E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 })),
                (Range{ 0, 200 }))
                << "six entries, and nought named";
            EXPECT_EQ(range(makeBlockImage(
                          GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, 4, 4, { 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF })),
                (Range{ 0, 0 }))
                << "a BC1 block all hole";
            EXPECT_EQ(range(makeBc7Image(4, 4, Testing::sharedBc7Block())), (Range{ 1, 254 }))
                << "BC7, the shared block's last texel and the rest";

            // Refused where OpenSceneGraph counts the level short of its block, and a refused image is
            // bounded by the whole byte range, which bounds whatever it holds.
            const bool wholeBlock = countedBytes(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 2, 2) == 16;
            EXPECT_EQ(range(makeBlockImage(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, 2, 2,
                          { 0, 200, 0x09, 0x9E, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 })),
                wholeBlock ? (Range{ 200, 200 }) : (Range{ 0, 255 }))
                << "the 255 is in the padding";
        }

        /// The second image a preprocessor reads costs the heap nothing, and reads as itself. `MaterialResolver`
        /// asks this of every translucent diffuse map a cell arrives with, so a reading that took its levels
        /// table and decoded alpha from the heap would take them again for each, on the frame the cell lands; and
        /// a scratch that carried the last image's levels through would answer for a texture it was never shown.
        TEST(RtxAlphaImageTest, aScratchTheCallerKeepsAnswersForEachImageAndAllocatesForNone)
        {
            const osg::ref_ptr<osg::Image> mask = makeAlphaImage({ 0, 119, 254, 255 });
            const osg::ref_ptr<osg::Image> wisp = makeAlphaImage({ 0, 119, 254, 254 });

            ContentPreprocessor content;
            ASSERT_TRUE(content.facts(*mask).mReachesSolid) << "the image this one has to stop carrying";

            bool answer{};
            const std::size_t spent = Testing::allocationsIn([&] { answer = content.facts(*wisp).mReachesSolid; });

            EXPECT_FALSE(answer) << "the last image's alpha came through";
            EXPECT_EQ(spent, 0u) << "a second reading reached the heap " << spent << " times";

            // And a BC7 image, its blocks decoded in place, with the room the loose one of sixteen texels grew.
            const osg::ref_ptr<osg::Image> bc7 = makeBc7Image(4, 4, Testing::sharedBc7Block());
            std::ignore = content.facts(*bc7);
            const std::size_t again = Testing::allocationsIn([&] { answer = content.facts(*bc7).mReachesSolid; });
            EXPECT_FALSE(answer) << "the BC7 block's alpha peaks at 254";
            EXPECT_EQ(again, 0u) << "a BC7 reading reached the heap " << again << " times";
        }

        /// An image in a format nothing in the game produces is one this cannot answer for.
        ///
        /// **True and not false**, because false is what turns a surface into a volume: a texture
        /// nobody can read is one to go on tracing exactly as before rather than one to stop
        /// stopping on.
        TEST(RtxAlphaImageTest, aFormatNobodyShipsReachesSolidRatherThanBecomingAMedium)
        {
            osg::ref_ptr<osg::Image> luminance = Testing::makeImage("odd.dds", 2, 2, GL_LUMINANCE, GL_UNSIGNED_BYTE);

            ContentPreprocessor content;
            EXPECT_TRUE(content.facts(*luminance).mReachesSolid);
        }
    }
}
