#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/ref_ptr>

#include <apps/openmw/mwrender/rtx/headersources.hpp>
#include <apps/openmw/mwrender/rtx/keptsources.hpp>
#include <components/contentstore/store.hpp>
#include <components/resource/imageheader.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/headerderived.hpp>
#include <components/rtx/preprocess/imagederivation.hpp>
#include <components/rtx/preprocess/sourceindex.hpp>
#include <components/rtx/preprocess/stampedrecords.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender
{
    namespace
    {
        /// A file last written when a test says.
        class TimedFile final : public TestingOpenMW::VFSTestFile
        {
        public:
            explicit TimedFile(const std::filesystem::file_time_type modified)
                : VFSTestFile("")
                , mModified(modified)
            {
            }

            std::filesystem::file_time_type getLastModified() const override { return mModified; }

        private:
            std::filesystem::file_time_type mModified;
        };

        const Rtx::FileFacts& factsOf(const osg::ref_ptr<const osg::Referenced>& derived)
        {
            return static_cast<const Rtx::HeaderDerived&>(*derived).getFacts();
        }

        /// **A header comes from its file's record where the file stands as it was read, and its record is on the
        /// disk before the session ends**: a file last written a day ago is unknown at first and stamped; what is
        /// derived of its read is filed, and with an index written at every filing it stands beside the store while
        /// the session that derived it still runs, as a kill would leave it. Another manager's sources over the same
        /// records find it at once, and a session after finds the header with no read, its shape and its derivation
        /// as they were. **A file whose stamp cannot stand for it is filed under
        /// nothing** (`SourceIndex::isSettled`), here one last written an hour after it is stamped, as a share whose
        /// clock runs ahead states it: it is derived, and the index holds one record still. With no store nothing is
        /// known and everything derived.
        TEST(RtxHeaderSourcesTest, aHeaderComesFromItsRecordWhichIsWrittenAsTheSessionGoes)
        {
            using FileClock = std::filesystem::file_time_type::clock;
            TimedFile settled(FileClock::now() - std::chrono::hours(24));
            TimedFile fresh(FileClock::now() + std::chrono::hours(1));
            constexpr VFS::Path::NormalizedView known("textures/known.dds");
            constexpr VFS::Path::NormalizedView written("textures/written.dds");
            const std::unique_ptr<VFS::Manager> vfs
                = TestingOpenMW::createTestVFS({ { known, &settled }, { written, &fresh } });

            osg::ref_ptr<osg::Image> texels = new osg::Image;
            texels->allocateImage(2, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE);
            std::memset(texels->data(), 200, texels->getTotalSizeInBytes());
            const Resource::HeaderShape shape = Resource::shapeOf(*texels);

            ContentStore::Store store(TestingOpenMW::currentTestDirPath() / "store", Rtx::sContentStorePolicy);
            const std::filesystem::path index = store.getDirectory() / KeptSources::sIndexName;
            Rtx::ImageDerivation derivation(&store, 1);
            Rtx::FileFacts derived;
            constexpr std::uint32_t day = 20000;
            {
                KeptSources kept(store, day, std::chrono::seconds::zero());
                HeaderSources sources(*vfs, derivation, &kept);
                const Resource::HeaderLookup unknown = sources.find(known);
                EXPECT_FALSE(unknown.mFound.has_value());
                ASSERT_TRUE(unknown.mStamp.has_value());
                derived = factsOf(sources.derive(Resource::HeaderDeriver::Read{
                    .mPath = known, .mStamp = unknown.mStamp, .mShape = shape, .mTexels = *texels }));
                store.flush();
                EXPECT_EQ(Rtx::SourceIndex(index).size(), 1u) << "written as the session goes";

                HeaderSources handedAgain(*vfs, derivation, &kept);
                const Resource::HeaderLookup again = handedAgain.find(known);
                ASSERT_TRUE(again.mFound.has_value()) << "known to the session that derived it";
                EXPECT_EQ(again.mStamp, unknown.mStamp);

                const Resource::HeaderLookup unsettled = sources.find(written);
                EXPECT_FALSE(unsettled.mFound.has_value());
                EXPECT_FALSE(unsettled.mStamp.has_value());
                EXPECT_EQ(
                    factsOf(sources.derive(Resource::HeaderDeriver::Read{
                                .mPath = written, .mStamp = unsettled.mStamp, .mShape = shape, .mTexels = *texels }))
                        .mFile,
                    derived.mFile)
                    << "derived all the same";
            }
            store.flush();
            EXPECT_EQ(Rtx::SourceIndex(index).size(), 1u) << "the unsettled file filed under nothing";

            {
                KeptSources kept(store, day + Rtx::sRecordUnnamedDaysMost);
                HeaderSources next(*vfs, derivation, &kept);
                const Resource::HeaderLookup found = next.find(known);
                ASSERT_TRUE(found.mFound.has_value());
                EXPECT_EQ(found.mFound->mShape, shape);
                EXPECT_EQ(factsOf(found.mFound->mDerived).mFile, derived.mFile);
                EXPECT_EQ(factsOf(found.mFound->mDerived).mFacts.mAlphaRange, derived.mFacts.mAlphaRange);
            }

            // **The day is the session's, handed over**: the session above named the record on its own day, 30 after
            // the first's, which a session of the day after would else drop as 31 days unnamed. One 30 days after
            // that naming keeps it still, and one 31 days after it drops it as it ends.
            store.flush();
            constexpr std::uint32_t named = day + Rtx::sRecordUnnamedDaysMost;
            for (const auto& [later, records] :
                { std::pair{ named + 1, 1u }, std::pair{ named + Rtx::sRecordUnnamedDaysMost, 1u },
                    std::pair{ named + Rtx::sRecordUnnamedDaysMost + 1, 0u } })
            {
                {
                    const KeptSources kept(store, later);
                }
                store.flush();
                EXPECT_EQ(Rtx::SourceIndex(index).size(), records) << "ended on day " << later;
            }

            HeaderSources none(*vfs, derivation, nullptr);
            const Resource::HeaderLookup unasked = none.find(known);
            EXPECT_FALSE(unasked.mFound.has_value());
            EXPECT_FALSE(unasked.mStamp.has_value());
            EXPECT_EQ(factsOf(none.derive(Resource::HeaderDeriver::Read{
                                  .mPath = known, .mStamp = unasked.mStamp, .mShape = shape, .mTexels = *texels }))
                          .mFile,
                derived.mFile);
        }
    }
}
