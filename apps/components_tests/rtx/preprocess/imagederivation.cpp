#include <cstdint>
#include <cstring>
#include <filesystem>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/ref_ptr>

#include <components/contentstore/store.hpp>
#include <components/rtx/preprocess/contentpass.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/contentstats.hpp>
#include <components/rtx/preprocess/headerderived.hpp>
#include <components/rtx/preprocess/imagederivation.hpp>
#include <components/testing/util.hpp>

namespace Rtx
{
    namespace
    {
        /// A 2 by 2 file of four bytes a texel, every byte `value` but the last texel's alpha, 0.
        osg::ref_ptr<osg::Image> texelsOf(const std::uint8_t value)
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->allocateImage(2, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE);
            std::memset(image->data(), value, image->getTotalSizeInBytes());
            image->data()[15] = 0;
            return image;
        }

        /// **A derivation is the file's key and its facts, as a preprocessor derives them, found through the store
        /// by the next session**: what is derived of a file's texels is what a preprocessor of the same store
        /// derives, its key another file's is not; each derivation asks the facts' pass once, which a take empties;
        /// and a second derivation of the file, by a session on the same store, finds its facts there.
        TEST(RtxImageDerivationTest, aDerivationIsTheFilesKeyAndFactsFoundThroughTheStoreAfter)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            const osg::ref_ptr<osg::Image> texels = texelsOf(200);
            const osg::ref_ptr<osg::Image> other = texelsOf(100);
            FileFacts expected;
            {
                ContentPreprocessor direct(nullptr);
                expected = direct.derive(*texels);
            }
            {
                ContentStore::Store store(folder, sContentStorePolicy);
                ImageDerivation derivation(&store, 1);
                const osg::ref_ptr<const HeaderDerived> derived = derivation.derive(*texels);
                ASSERT_NE(derived, nullptr);
                EXPECT_EQ(derived->getFacts().mFile, expected.mFile);
                EXPECT_EQ(derived->getFacts().mFacts.mAlphaRange, expected.mFacts.mAlphaRange);
                EXPECT_EQ(derived->getFacts().mFacts.mAlphaRange.mLow, 0u);
                EXPECT_EQ(derived->getFacts().mFacts.mAlphaRange.mHigh, 200u);
                EXPECT_EQ(derived->getFacts().mFacts.mReachesSolid, expected.mFacts.mReachesSolid);
                EXPECT_NE(derivation.derive(*other)->getFacts().mFile, expected.mFile);

                const PassStats counted = derivation.takeStats().at(ContentPassId::FileFacts);
                EXPECT_EQ(counted.mAsked, 2u) << "one preprocessor served both, one after the other";
                EXPECT_EQ(counted.mHits, 0u);
                EXPECT_EQ(derivation.takeStats().at(ContentPassId::FileFacts).mAsked, 0u) << "a take empties the count";
                store.flush();
            }

            ContentStore::Store next(folder, sContentStorePolicy);
            ImageDerivation derivation(&next, 2);
            EXPECT_EQ(derivation.derive(*texels)->getFacts().mFile, expected.mFile);
            const PassStats found = derivation.takeStats().at(ContentPassId::FileFacts);
            EXPECT_EQ(found.mAsked, 1u);
            EXPECT_EQ(found.mHits, 1u);
        }
    }
}
