#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC, RGTC and BPTC formats, which Windows's gl.h lacks
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/ddsfile.hpp>
#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/derivedheaders.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <components/contentstore/key.hpp>
#include <components/misc/result.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/imageheader.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/rtx/image/imagedescription.hpp>
#include <components/rtx/image/texels.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>
#include <components/rtx/preprocess/passkit/filekeys.hpp>
#include <components/rtx/preprocess/passkit/texelreads.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        /// One image of four texels, in the plain spelling the sky's own decks are stored in.
        osg::ref_ptr<osg::Image> makeSheetImage(const std::array<std::uint8_t, 16>& bytes)
        {
            return Testing::makeImageOf("sheet.dds", 2, 2, GL_RGBA, bytes);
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
}
