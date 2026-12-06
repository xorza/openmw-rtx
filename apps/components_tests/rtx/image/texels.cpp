#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC, RGTC and BPTC formats, which Windows's gl.h lacks
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/bc7block.hpp>
#include <apps/components_tests/rtx/support/ddsfile.hpp>
#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/derivedheaders.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <components/contentstore/key.hpp>
#include <components/misc/result.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/imageheader.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/image/imagedescription.hpp>
#include <components/rtx/image/texels.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/preprocess/contentpass.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/contentstats.hpp>
#include <components/rtx/preprocess/filekeys.hpp>
#include <components/rtx/preprocess/texelreads.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        /// One image of four texels, in the plain spelling the sky's own decks are stored in.
        osg::ref_ptr<osg::Image> makeSheetImage(std::array<std::uint8_t, 16> bytes)
        {
            osg::ref_ptr<osg::Image> image = Testing::makeImage("sheet.dds", 2, 2);

            for (std::size_t at = 0; at < bytes.size(); ++at)
                image->data()[at] = bytes[at];

            return image;
        }

        /// The block the image tests share (`Testing::sharedBc7Block`) as a four-by-four file of DX10 BC7 in
        /// `spelling`, as OpenSceneGraph hands one over.
        osg::ref_ptr<osg::Image> makeBc7Sheet(GLenum spelling = GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM)
        {
            const std::array<std::byte, 16> block = Testing::sharedBc7Block();
            auto* const data = new std::uint8_t[block.size()];
            std::memcpy(data, block.data(), block.size());
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->setFileName("sheet.dds");
            image->setImage(
                4, 4, 1, static_cast<GLint>(spelling), spelling, GL_UNSIGNED_BYTE, data, osg::Image::USE_NEW_DELETE);
            return image;
        }

        /// A loose texel is read in the order its format states the colours, in either encoding: a
        /// BGRA8 texel of bytes `(10, 20, 30, 255)` is red 30 and blue 10, linear or display-encoded.
        TEST(RtxTexelTest, aLooseTexelIsReadInItsFormatsOrderInEitherEncoding)
        {
            const std::array<std::byte, 4> bytes{ std::byte{ 10 }, std::byte{ 20 }, std::byte{ 30 }, std::byte{ 255 } };
            const std::array levels{ MipLevel{ 0, 1, 1 } };

            for (const TextureFormat format : { TextureFormat::Bgra8Srgb, TextureFormat::Bgra8Unorm })
            {
                const TextureData texture{
                    .mFormat = format, .mWidth = 1, .mHeight = 1, .mBytes = bytes, .mLevels = levels
                };
                EXPECT_EQ(texelAt(texture, levels[0], 0, 0), osg::Vec3f(30 / 255.0f, 20 / 255.0f, 10 / 255.0f))
                    << nameOf(format);
            }

            const TextureData rgba{
                .mFormat = TextureFormat::Rgba8Unorm, .mWidth = 1, .mHeight = 1, .mBytes = bytes, .mLevels = levels
            };
            EXPECT_EQ(texelAt(rgba, levels[0], 0, 0), osg::Vec3f(10 / 255.0f, 20 / 255.0f, 30 / 255.0f));
        }

        /// **A band is `texelAt`'s texels to the bit, a block decoded once for all of them**, and a
        /// band in light is each of them through `toLinear`, a palette turned once for its block. Every
        /// format a whole-level reader meets, at a size that leaves both a partial column and a
        /// partial band of blocks, and at a second level that does not start at nought: random bytes,
        /// because a block's palette and its indices are any bytes at all, and any sixteen bytes a BC7 block of some
        /// mode or of the reserved one. A walk of a band turns once a block of a palette, and once every four loose
        /// texels of a row or every row of a BC7 block, and places every texel once: a level 10 wide is three turns
        /// a band of palette blocks and three a loose row or a row of BC7 blocks, and one 5 wide two, the last group
        /// of a row beside two colours of nought and three.
        TEST(RtxTexelTest, aBandIsEveryTexelTexelAtReadsInRowOrder)
        {
            // The same sequence each run, on purpose.
            // NOLINTNEXTLINE(bugprone-random-generator-seed)
            std::mt19937 random(7);
            for (const TextureFormat format : { TextureFormat::Bc1RgbaSrgb, TextureFormat::Bc1RgbaUnorm,
                     TextureFormat::Bc2Srgb, TextureFormat::Bc3Srgb, TextureFormat::Bc7Srgb, TextureFormat::Bc7Unorm,
                     TextureFormat::Rgba8Unorm, TextureFormat::Bgra8Srgb })
            {
                const TexelLayout layout = layoutOf(format);
                const ColourRead read = colourReadOf(format);
                const std::size_t first = layout.levelBytes(10, 7);
                const std::array levels{ MipLevel{ 0, 10, 7 }, MipLevel{ static_cast<std::uint32_t>(first), 5, 3 } };

                std::vector<std::byte> bytes(first + layout.levelBytes(5, 3));
                for (std::byte& byte : bytes)
                    byte = static_cast<std::byte>(random() & 0xffu);

                const TextureData texture{
                    .mFormat = format, .mWidth = 10, .mHeight = 7, .mBytes = bytes, .mLevels = levels
                };

                std::vector<osg::Vec3f> band;
                std::vector<osg::Vec3f> light;
                for (const MipLevel& level : levels)
                    for (std::uint32_t firstRow = 0; firstRow < level.mHeight; firstRow += 4)
                    {
                        readTexelBand(texture, level, firstRow / 4, band);
                        readLightBand(texture, level, firstRow / 4, light);
                        const std::uint32_t rows = std::min(level.mHeight - firstRow, 4u);
                        ASSERT_EQ(band.size(), std::size_t{ rows } * level.mWidth) << nameOf(format);
                        ASSERT_EQ(light.size(), band.size()) << nameOf(format);

                        std::size_t turns = 0;
                        std::vector<std::uint32_t> placed(band.size(), 0);
                        const std::uint32_t groups = (level.mWidth + 3) / 4;
                        walkBand(
                            texture, level, firstRow / 4,
                            [&](const std::array<osg::Vec3f, 4>& stored) {
                                // A loose row's groups come along the row, and a BC7 block's rows a block at a time.
                                const bool lastGroup = read == ColourRead::Texel ? turns % groups == groups - 1
                                                                                 : turns / rows == groups - 1;
                                if (read != ColourRead::Palette && lastGroup)
                                    for (std::size_t past = level.mWidth % 4; past < 4 && level.mWidth % 4 != 0; ++past)
                                        EXPECT_EQ(stored[past], osg::Vec3f()) << nameOf(format) << " past a row";
                                ++turns;
                                return stored;
                            },
                            [&](std::uint32_t x, std::uint32_t row, const osg::Vec3f&) {
                                ++placed[std::size_t{ row } * level.mWidth + x];
                            });
                        EXPECT_EQ(turns, std::size_t{ read == ColourRead::Palette ? 1u : rows } * groups)
                            << nameOf(format) << ", a level " << level.mWidth << " wide";
                        EXPECT_EQ(std::ranges::count(placed, 1u), std::ssize(placed)) << nameOf(format);
                        for (std::uint32_t row = 0; row < rows; ++row)
                            for (std::uint32_t x = 0; x < level.mWidth; ++x)
                            {
                                const osg::Vec3f texel = texelAt(texture, level, x, firstRow + row);
                                const std::size_t at = std::size_t{ row } * level.mWidth + x;
                                ASSERT_EQ(band[at], texel) << nameOf(format) << " at " << x << ", " << firstRow + row
                                                           << " of a level " << level.mWidth << " wide";
                                ASSERT_EQ(light[at], toLinear(texel))
                                    << nameOf(format) << " in light at " << x << ", " << firstRow + row;
                            }
                    }
            }
        }

        /// A texel's worth of an image is its own colour in light, times how much of it is there. **Both halves
        /// are the point**: the colour is display-encoded in every format the game ships, so a mean taken before
        /// the curve is undone is the mean of the wrong quantity, and a star sheet that is 99% transparent
        /// averages nearly nothing rather than nearly the black it is painted on.
        /// Four texels: red at full, green at half cover, blue at none, and white. Full is 1.0 in light
        /// and nought is nought, so the mean is `(1 + 0 + 0 + 1) / 4` in red, `(0 + 128/255 + 0 + 1) / 4`
        /// in green, and `(0 + 0 + 0 + 1) / 4` in blue. With the alpha unread every channel is
        /// `(1 + 1) / 4`, which is what a sheet that adds whole is worth.
        TEST(RtxMeanTexelTest, aTexelIsWorthItsColourInLightTimesHowMuchOfItIsThere)
        {
            const MeanTexel mean
                = ContentPreprocessor()
                      .facts(*makeSheetImage({ 255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 0, 255, 255, 255, 255 }))
                      .mMean;

            EXPECT_NEAR(mean.mColour.x(), 0.5f, 1e-5f);
            EXPECT_NEAR(mean.mColour.y(), 0.37549f, 1e-5f);
            EXPECT_NEAR(mean.mColour.z(), 0.25f, 1e-5f);

            EXPECT_NEAR(mean.mWhole.x(), 0.5f, 1e-5f);
            EXPECT_NEAR(mean.mWhole.y(), 0.5f, 1e-5f);
            EXPECT_NEAR(mean.mWhole.z(), 0.5f, 1e-5f);

            // And the cover beside it, out of the same four: `(1 + 128/255 + 0 + 1) / 4`.
            EXPECT_NEAR(mean.mAlpha, 0.62549f, 1e-5f);

            // **A BC7 sheet is averaged through its decoded texels**, the shared block's: fourteen of `(32, 200, 0)` at
            // an alpha of 254, one of `(143, 99, 135)` at 120 and one of `(241, 9, 255)` at 1. In light 32 is 0.014444,
            // 143 0.274677 and 241 0.879622, so red is `(14 × 0.014444 × 254 + 0.274677 × 120 + 0.879622) / (255 ×
            // 16) = 0.020883`; green, of 0.577580, 0.124772 and 0.002732, 0.507071; blue, of nought, 0.242281 and one,
            // 0.007371; and the cover `(14 × 254 + 120 + 1) / (255 × 16) = 0.901225`.
            const MeanTexel bc7 = ContentPreprocessor().facts(*makeBc7Sheet()).mMean;
            EXPECT_NEAR(bc7.mColour.x(), 0.020883f, 1e-5f);
            EXPECT_NEAR(bc7.mColour.y(), 0.507071f, 1e-5f);
            EXPECT_NEAR(bc7.mColour.z(), 0.007371f, 1e-5f);
            EXPECT_NEAR(bc7.mAlpha, 0.901225f, 1e-5f);
        }

        /// The curve is undone before the mean and not after it. **Mid grey is where the two answers part**: half
        /// of white and half of black is 128 in bytes and 0.5 in light, and 128 decodes to 0.2159, so a reader
        /// that averaged the stored bytes would say alternating black and white is worth 0.216, not a half.
        TEST(RtxMeanTexelTest, theCurveIsUndoneBeforeTheMeanRatherThanAfterIt)
        {
            const MeanTexel chequer
                = ContentPreprocessor()
                      .facts(*makeSheetImage({ 255, 255, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255, 255 }))
                      .mMean;

            EXPECT_NEAR(chequer.mColour.x(), 0.5f, 1e-5f);

            const MeanTexel flat = ContentPreprocessor()
                                       .facts(*makeSheetImage({ 128, 128, 128, 255, 128, 128, 128, 255, 128, 128, 128,
                                           255, 128, 128, 128, 255 }))
                                       .mMean;

            EXPECT_NEAR(flat.mColour.x(), 0.21586f, 1e-5f);
        }

        /// An image in a format nothing in the game produces is one this cannot answer for.
        ///
        /// Nought rather than a throw, for the reason `readNightSky` gives about the mesh above it: the
        /// files are content, content is what a mod replaces, and a sheet nobody can average is a sheet
        /// that lights nothing rather than a renderer that will not start.
        TEST(RtxMeanTexelTest, anImageInAFormatNobodyShipsIsWorthNothing)
        {
            osg::ref_ptr<osg::Image> odd = Testing::makeImage("odd.dds", 2, 2, GL_RGB, GL_UNSIGNED_BYTE_3_3_2);

            EXPECT_EQ(ContentPreprocessor().facts(*odd).mMean.mColour, osg::Vec3f());
            EXPECT_EQ(ContentPreprocessor().facts(*odd).mMean.mAlpha, 0.0f);
        }

        /// A sheet's paint is what its own alpha calls solid, and not what it adds to the sky behind it, which is
        /// the difference between a few wisps and a grey lid. Two white texels at full cover beside two
        /// transparent ones average a half, as a solid sheet of mid grey does; dividing the cover back out says
        /// which: the wisps come back white. Morrowind's own clear sheet is this shape, a quarter covered by cirrus.
        TEST(RtxMeanTexelTest, aSheetsPaintIsWhatItsOwnAlphaCallsSolid)
        {
            const MeanTexel wisps
                = ContentPreprocessor()
                      .facts(*makeSheetImage({ 255, 255, 255, 255, 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0 }))
                      .mMean;

            EXPECT_NEAR(wisps.mColour.x(), 0.5f, 1e-5f);
            EXPECT_NEAR(wisps.mAlpha, 0.5f, 1e-5f);
            EXPECT_NEAR(wisps.opaque().x(), 1.0f, 1e-5f);

            // And a sheet with nothing painted on it has no paint to average, rather than a division by
            // the nothing that covers it.
            const MeanTexel empty = ContentPreprocessor()
                                        .facts(*makeSheetImage(
                                            { 255, 255, 255, 0, 255, 255, 255, 0, 255, 255, 255, 0, 255, 255, 255, 0 }))
                                        .mMean;

            EXPECT_EQ(empty.mAlpha, 0.0f);
            EXPECT_EQ(empty.opaque(), osg::Vec3f());
        }

        /// **Every fact of a header is derived where its file is first read**, with its key, so no thread asks a pass
        /// or reads a texel for one once the manager let the texels go: a DXT1 file of 8 by 8 in three levels, 48
        /// bytes, answers each fact as its texels do, on two threads, with nothing held after.
        TEST(RtxImageFactCacheTest, everyFactOfAHeaderIsDerivedWhereItsFileIsFirstRead)
        {
            TestingOpenMW::VFSTestFile file(Testing::ddsDxt1(8, 8, 3, 0x55));
            constexpr VFS::Path::NormalizedView path("textures/tx_eight.dds");
            const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS({ { path, &file } });
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Resource::ImageManager images(vfs.get(), budget);
            const Testing::DerivedHeaders derived(images);
            const osg::ref_ptr<osg::Image> header = images.getModelImage(path);

            ContentPreprocessor direct;
            TexelScratch scratch;
            ContentStore::Key key;
            ImageFacts facts;
            {
                const osg::ref_ptr<const osg::Image> texels = Resource::texelsOf(*header).value();
                key = hashFile(*texels, scratch);
                facts = direct.facts(*texels);
            }
            Resource::releaseTexels(*header);
            ASSERT_EQ(budget.getHeld(), 0u);

            PassStats counted;
            FileKeys keys(scratch, counted);
            EXPECT_EQ(keys.of(*header), key);
            EXPECT_EQ(counted.mAsked, 0u) << "a header's key hashed";
            std::array<ThreadContent, 2> threads;
            for (ThreadContent& thread : threads)
            {
                const ImageFacts& found = thread.factsOf(*header);
                EXPECT_EQ(found.mReachesSolid, facts.mReachesSolid);
                EXPECT_EQ(found.mMean.mColour, facts.mMean.mColour);
                EXPECT_EQ(found.mMean.mAlpha, facts.mMean.mAlpha);
                EXPECT_EQ(found.mAlphaRange, facts.mAlphaRange);
                EXPECT_EQ(found.mSpecularLayout, facts.mSpecularLayout);
                const ContentStats stats = thread.mPreprocessor.takeStats();
                EXPECT_EQ(stats.at(ContentPassId::FileFacts).mAsked, 0u);
                EXPECT_EQ(stats.mFileKeys.mAsked, 0u);
                for (const std::uint32_t reads : stats.mTexelReads.mCounts)
                    EXPECT_EQ(reads, 0u) << "a header's texels read for a fact";
                EXPECT_EQ(budget.getHeld(), 0u) << "the texels read again for a fact";
            }
        }

        /// **A DX10 file of BC7 reads as BC7 in the encoding its slot reads**, through OpenSceneGraph's own DDS reader,
        /// in both DXGI spellings, 98 and its `_SRGB` 99: an 8 by 8 file of four levels, each block the shared one
        /// (`Testing::sharedBc7Block`). It is described in the four levels OpenSceneGraph counts, the coarser two a
        /// block each that pads a level smaller than itself, and its texels are the block's at every level.
        TEST(RtxTextureFormatTest, aDx10Bc7FileReadsAsBc7InTheEncodingItsSlotReads)
        {
            const std::array<std::uint8_t, 64> expected = Testing::sharedBc7Texels();
            for (const std::uint32_t dxgi : { 98u, 99u })
            {
                TestingOpenMW::VFSTestFile file(Testing::ddsBc7(8, 8, 4, dxgi, Testing::sharedBc7Block()));
                constexpr VFS::Path::NormalizedView path("textures/tx_bc7.dds");
                const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS({ { path, &file } });
                Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
                Resource::ImageManager images(vfs.get(), budget);
                const osg::ref_ptr<osg::Image> image = images.getImage(path);
                ASSERT_NE(image, nullptr);

                EXPECT_EQ(readFormat(*image, TextureEncoding::Colour), TextureFormat::Bc7Srgb) << "DXGI " << dxgi;
                EXPECT_EQ(readFormat(*image, TextureEncoding::Data), TextureFormat::Bc7Unorm) << "DXGI " << dxgi;
                ASSERT_EQ(levelCountOf(*image), 4u) << "DXGI " << dxgi;

                std::vector<MipLevel> levels;
                std::vector<std::byte> laid;
                const Result<TextureData, std::string> described
                    = describeImage(*image, TextureEncoding::Colour, levels, laid);
                ASSERT_TRUE(described.isOk()) << "DXGI " << dxgi << ": " << described.error();
                const TextureData& texture = described.value();
                ASSERT_EQ(texture.mLevels.size(), 4u) << "DXGI " << dxgi;
                for (const MipLevel& level : texture.mLevels)
                    for (std::uint32_t y = 0; y < level.mHeight; ++y)
                        for (std::uint32_t x = 0; x < level.mWidth; ++x)
                        {
                            const std::size_t texel = std::size_t{ y % 4 } * 4 + x % 4;
                            EXPECT_EQ(texelAt(texture, level, x, y),
                                osg::Vec3f(expected[texel * 4] / 255.0f, expected[texel * 4 + 1] / 255.0f,
                                    expected[texel * 4 + 2] / 255.0f))
                                << "DXGI " << dxgi << ", a level " << level.mWidth << " wide, at " << x << ", " << y;
                        }
            }
        }

        /// **A file that holds its own texels is read once for the process and found by its name after**: two images of
        /// one file, in two spellings of it, are one entry and one reference, every fact read at the first ask, and a
        /// second ask reads nothing and allocates nothing — the entry stands where it stood. Solid red, 2 by 2: its
        /// mean colour one in red, and its alpha reaching solid.
        TEST(RtxImageFactCacheTest, aFileIsReadOnceAndFoundByItsName)
        {
            ThreadContent thread;

            osg::ref_ptr<osg::Image> red
                = makeSheetImage({ 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255 });
            red->setFileName("Textures\\VFX_Fire.dds");
            const ImageFacts& first = thread.factsOf(*red);
            EXPECT_NEAR(first.mMean.mColour.x(), 1.0f, 1e-5f);
            EXPECT_TRUE(first.mReachesSolid);
            EXPECT_EQ(thread.mFacts.size(), 1u);
            const ContentStats stats = thread.mPreprocessor.takeStats();
            EXPECT_EQ(stats.at(ContentPassId::FileFacts).mAsked, 1u);
            EXPECT_EQ(stats.mFileKeys.mAsked, 0u) << "a file keyed with no store to find its facts in";

            // The same file spelt the way the texture table spells it, and painted differently, alpha nought
            // throughout: the cache answers for the name and never reads the second image.
            osg::ref_ptr<osg::Image> again = makeSheetImage({ 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255, 0 });
            again->setFileName("textures/vfx_fire.dds");
            EXPECT_EQ(&thread.factsOf(*again), &first) << "a second spelling of one file made a second entry";
            EXPECT_TRUE(thread.factsOf(*again).mReachesSolid) << "the second image was read";
            EXPECT_EQ(thread.mPreprocessor.takeStats().at(ContentPassId::FileFacts).mAsked, 0u) << "a file read twice";

            // Found without an allocation, because the ring's reader asks for every material it
            // reads.
            EXPECT_EQ(Testing::allocationsIn([&] { std::ignore = thread.factsOf(*again); }), 0u)
                << "a file already met was found through a new string";
            EXPECT_EQ(thread.mFacts.size(), 1u);

            // An image with no name is one the texture table refuses, so nothing asks its facts.
            osg::ref_ptr<osg::Image> unnamed
                = makeSheetImage({ 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255 });
            unnamed->setFileName("");
            Testing::expectAssertDies([&] { std::ignore = thread.factsOf(*unnamed); },
                "the facts of an image the texture table would have refused");
        }
    }

    namespace
    {
        /// One block's worth of image in `spelling` and `type`, stated as `internal` where that is
        /// not nought, which is all the format reader looks at.
        osg::ref_ptr<osg::Image> makeImage(GLenum spelling, GLenum type = GL_UNSIGNED_BYTE, GLint internal = 0)
        {
            osg::ref_ptr<osg::Image> image = Testing::makeImage("", 4, 4, spelling, type);
            if (internal != 0)
                image->setInternalTextureFormat(internal);
            return image;
        }

        struct FormatCase
        {
            GLenum mSpelling;
            TextureEncoding mEncoding;
            TextureFormat mFormat;
            std::string_view mName;
            ColourRead mRead;
            GLenum mType = GL_UNSIGNED_BYTE;
            GLint mInternal = 0;
        };

        /// **An image of more levels than a chain holds is refused where it is described**, by its sides alone: a
        /// header states them whatever its file holds, and every table of a chain's levels is sized by
        /// `sChainLevelsMost`. A side of 32768 is sixteen levels, the most; one of 65536 is seventeen.
        TEST(RtxTextureFormatTest, anImageOfMoreLevelsThanAChainHoldsIsRefused)
        {
            EXPECT_TRUE(checkUploadable(*Testing::makeImage("longest.dds", 32768, 1)).isOk());
            const Result<void, std::string> refused = checkUploadable(*Testing::makeImage("longer.dds", 1, 65536));
            ASSERT_FALSE(refused.isOk());
            EXPECT_EQ(refused.error(), "it is 1 by 65536 texels, a chain of more levels than a slot holds");

            // Sides stated over no texels pass the check, which a header is asked too, and are refused where their
            // bytes would be spanned.
            const osg::ref_ptr<osg::Image> empty = new osg::Image;
            empty->setFileName("empty.dds");
            empty->setImage(4, 4, 1, GL_RGBA, GL_RGBA, GL_UNSIGNED_BYTE, nullptr, osg::Image::NO_DELETE);
            EXPECT_TRUE(checkUploadable(*empty).isOk());
            std::vector<MipLevel> levels;
            std::vector<std::byte> laid;
            const Result<TextureData, std::string> described
                = describeImage(*empty, TextureEncoding::Colour, levels, laid);
            ASSERT_FALSE(described.isOk());
            EXPECT_EQ(described.error(), "it states its sides and holds no texels");
            EXPECT_TRUE(levels.empty());
        }

        /// Every spelling OpenSceneGraph hands over, the format it reads as under each encoding, and
        /// the name a report prints for it.
        ///
        /// **Both DXT1 spellings are one format**, since a BC1 block carries its punch-through bit either way, **and
        /// both BPTC spellings one BC7 in the encoding the slot reads**, and a BC4 or BC5 file bound as a colour is
        /// no format a colour slot takes. **Every loose spelling the DDS
        /// loader makes is named**, signed and integer channels aside, **by its pixel format and data type
        /// together**: an A1R5G5B5 file is `GL_BGRA` of `GL_UNSIGNED_SHORT_1_5_5_5_REV`, two bytes a texel.
        TEST(RtxTextureFormatTest, everySpellingReadsAsItsFormatAndNamesItself)
        {
            using enum TextureEncoding;
            constexpr std::array sCases{ std::to_array<FormatCase>({
                { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, Colour, TextureFormat::Bc1RgbaSrgb, "BC1 (DXT1)",
                    ColourRead::Palette },
                { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, Colour, TextureFormat::Bc1RgbaSrgb, "BC1 (DXT1)",
                    ColourRead::Palette },
                { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, Colour, TextureFormat::Bc2Srgb, "BC2 (DXT3)", ColourRead::Palette },
                { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, Colour, TextureFormat::Bc3Srgb, "BC3 (DXT5)", ColourRead::Palette },
                { GL_COMPRESSED_RGBA_BPTC_UNORM, Colour, TextureFormat::Bc7Srgb, "BC7", ColourRead::Block },
                { GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, Colour, TextureFormat::Bc7Srgb, "BC7", ColourRead::Block },
                { GL_COMPRESSED_RED_GREEN_RGTC2_EXT, Colour, TextureFormat::Unnamed, "an unnamed pixel format",
                    ColourRead::None },
                { GL_COMPRESSED_RED_RGTC1_EXT, Colour, TextureFormat::Unnamed, "an unnamed pixel format",
                    ColourRead::None },
                { GL_RGB, Colour, TextureFormat::Rgb8, "RGB8", ColourRead::None },
                { GL_BGR, Colour, TextureFormat::Bgr8, "BGR8", ColourRead::None },
                { GL_RGBA, Colour, TextureFormat::Rgba8Srgb, "RGBA8", ColourRead::Texel },
                { GL_BGRA, Colour, TextureFormat::Bgra8Srgb, "BGRA8", ColourRead::Texel },
                { GL_LUMINANCE, Colour, TextureFormat::Luminance, "L8", ColourRead::None },
                { GL_LUMINANCE_ALPHA, Colour, TextureFormat::LuminanceAlpha, "LA8", ColourRead::None },
                { GL_ALPHA, Colour, TextureFormat::Alpha8, "A8", ColourRead::None },
                { GL_RED, Colour, TextureFormat::Red8, "R8", ColourRead::None },
                { GL_RG, Data, TextureFormat::Rg8, "R8G8", ColourRead::None },
                { GL_COMPRESSED_RGB_S3TC_DXT1_EXT, Data, TextureFormat::Bc1RgbaUnorm, "BC1 (DXT1, linear)",
                    ColourRead::Palette },
                { GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, Data, TextureFormat::Bc1RgbaUnorm, "BC1 (DXT1, linear)",
                    ColourRead::Palette },
                { GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, Data, TextureFormat::Bc2Unorm, "BC2 (DXT3, linear)",
                    ColourRead::Palette },
                { GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, Data, TextureFormat::Bc3Unorm, "BC3 (DXT5, linear)",
                    ColourRead::Palette },
                { GL_COMPRESSED_RGBA_BPTC_UNORM, Data, TextureFormat::Bc7Unorm, "BC7 (linear)", ColourRead::Block },
                { GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, Data, TextureFormat::Bc7Unorm, "BC7 (linear)",
                    ColourRead::Block },
                { GL_COMPRESSED_RED_GREEN_RGTC2_EXT, Data, TextureFormat::Bc5Unorm, "BC5 (ATI2, linear)",
                    ColourRead::None },
                { GL_COMPRESSED_RED_RGTC1_EXT, Data, TextureFormat::Bc4Unorm, "BC4 (ATI1, linear)", ColourRead::None },
                { GL_RGBA, Data, TextureFormat::Rgba8Unorm, "RGBA8 (linear)", ColourRead::Texel },
                { GL_BGRA, Data, TextureFormat::Bgra8Unorm, "BGRA8 (linear)", ColourRead::Texel },
                { GL_RGB, Data, TextureFormat::Rgb8, "RGB8", ColourRead::None },
                { GL_RGB, Colour, TextureFormat::Rgb565, "R5G6B5", ColourRead::None, GL_UNSIGNED_SHORT_5_6_5 },
                { GL_BGRA, Colour, TextureFormat::Argb1555, "A1R5G5B5", ColourRead::None,
                    GL_UNSIGNED_SHORT_1_5_5_5_REV },
                { GL_BGRA, Colour, TextureFormat::Xrgb1555, "X1R5G5B5", ColourRead::None, GL_UNSIGNED_SHORT_1_5_5_5_REV,
                    GL_RGB },
                { GL_BGRA, Data, TextureFormat::Argb4444, "A4R4G4B4", ColourRead::None, GL_UNSIGNED_SHORT_4_4_4_4_REV },
                { GL_BGRA, Colour, TextureFormat::Xrgb4444, "X4R4G4B4", ColourRead::None, GL_UNSIGNED_SHORT_4_4_4_4_REV,
                    GL_RGB },
                { GL_BGRA, Colour, TextureFormat::Xrgb8, "X8R8G8B8", ColourRead::None, GL_UNSIGNED_BYTE, GL_RGB },
                { GL_RGBA, Data, TextureFormat::Xbgr8, "X8B8G8R8", ColourRead::None, GL_UNSIGNED_BYTE, GL_RGB },
                { GL_RGBA, Data, TextureFormat::Rgba16, "RGBA16", ColourRead::None, GL_UNSIGNED_SHORT },
                { GL_LUMINANCE, Colour, TextureFormat::Luminance16, "L16", ColourRead::None, GL_UNSIGNED_SHORT },
                { GL_LUMINANCE_ALPHA, Colour, TextureFormat::LuminanceAlpha16, "LA16", ColourRead::None,
                    GL_UNSIGNED_SHORT },
                { GL_RED, Data, TextureFormat::Red16, "R16", ColourRead::None, GL_UNSIGNED_SHORT },
                { GL_RG, Data, TextureFormat::Rg16, "R16G16", ColourRead::None, GL_UNSIGNED_SHORT },
                { GL_RED, Colour, TextureFormat::Red16f, "R16F", ColourRead::None, GL_HALF_FLOAT },
                { GL_RG, Data, TextureFormat::Rg16f, "R16G16F", ColourRead::None, GL_HALF_FLOAT },
                { GL_RGB, Colour, TextureFormat::Rgb16f, "RGB16F", ColourRead::None, GL_HALF_FLOAT },
                { GL_RGBA, Colour, TextureFormat::Rgba16f, "RGBA16F", ColourRead::None, GL_HALF_FLOAT },
                { GL_RED, Data, TextureFormat::Red32f, "R32F", ColourRead::None, GL_FLOAT },
                { GL_RG, Data, TextureFormat::Rg32f, "R32G32F", ColourRead::None, GL_FLOAT },
                { GL_RGB, Colour, TextureFormat::Rgb32f, "RGB32F", ColourRead::None, GL_FLOAT },
                { GL_RGBA, Colour, TextureFormat::Rgba32f, "RGBA32F", ColourRead::None, GL_FLOAT },
                { GL_RGBA, Colour, TextureFormat::Unnamed, "an unnamed pixel format", ColourRead::None,
                    GL_UNSIGNED_SHORT_4_4_4_4 },
                { GL_BGRA, Colour, TextureFormat::Unnamed, "an unnamed pixel format", ColourRead::None,
                    GL_UNSIGNED_INT_2_10_10_10_REV },
                { GL_RGBA, Data, TextureFormat::Unnamed, "an unnamed pixel format", ColourRead::None, GL_SHORT },
                { GL_RG, Data, TextureFormat::Unnamed, "an unnamed pixel format", ColourRead::None, GL_UNSIGNED_INT },
                { GL_RGB, Colour, TextureFormat::Unnamed, "an unnamed pixel format", ColourRead::None,
                    GL_UNSIGNED_BYTE_3_3_2 },
            }) };

            std::array<bool, sTextureFormatCount> met{};
            for (const FormatCase& one : sCases)
            {
                EXPECT_EQ(readFormat(*makeImage(one.mSpelling, one.mType, one.mInternal), one.mEncoding), one.mFormat)
                    << one.mName << " of type " << one.mType;
                EXPECT_EQ(nameOf(one.mFormat), one.mName);
                EXPECT_EQ(isUploadable(one.mFormat), one.mFormat < TextureFormat::Rgb565) << one.mName;
                EXPECT_EQ(isWidened(one.mFormat),
                    one.mFormat >= TextureFormat::Rgb565 && one.mFormat != TextureFormat::Unnamed)
                    << one.mName;
                EXPECT_EQ(isSrgb(one.mFormat), one.mEncoding == Colour && isUploadable(one.mFormat)) << one.mName;
                EXPECT_EQ(isBc1(one.mFormat),
                    one.mSpelling == GL_COMPRESSED_RGB_S3TC_DXT1_EXT
                        || one.mSpelling == GL_COMPRESSED_RGBA_S3TC_DXT1_EXT)
                    << one.mName;
                EXPECT_EQ(isBc7(one.mFormat),
                    one.mSpelling == GL_COMPRESSED_RGBA_BPTC_UNORM
                        || one.mSpelling == GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM)
                    << one.mName;
                EXPECT_EQ(colourReadOf(one.mFormat), one.mRead) << one.mName;
                met[static_cast<std::size_t>(one.mFormat)] = true;
            }

            // Read with no encoding named, a file is a colour: every caller but a companion map's.
            EXPECT_EQ(readFormat(*makeImage(GL_COMPRESSED_RGBA_S3TC_DXT5_EXT)), TextureFormat::Bc3Srgb);

            // A format added to the enum and left out of the table above is a failure here rather
            // than a count nothing can name.
            for (std::size_t at = 0; at < met.size(); ++at)
                EXPECT_TRUE(met[at]) << "format " << at << " is in no case above";
        }
    }
}
