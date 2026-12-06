#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <latch>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Texture2D>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/bound.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <components/contentstore/store.hpp>
#include <components/nifosg/controller.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/memoryarbiter.hpp>
#include <components/resource/systemsampler.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/mirror/surfacedescription.hpp>
#include <components/rtx/mirror/templates/contentsource.hpp>
#include <components/rtx/prepare/contentpreparation.hpp>
#include <components/rtx/prepare/filestamps.hpp>
#include <components/rtx/prepare/preparationmanifest.hpp>
#include <components/rtx/preprocess/contentpass.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/stampedrecords.hpp>
#include <components/testing/util.hpp>

namespace Rtx
{
    namespace
    {
        /// Two models, any a test adds, and the stamps of their files, which a test moves.
        class TwoModels final : public ContentSource, public FileStamps
        {
        public:
            TwoModels()
            {
                // A normal map both models wear, carrying a chain whose second level is black, so
                // its chain is made again.
                mNormals = new osg::Image;
                const std::uint8_t bytes[]
                    = { 128, 128, 255, 0, 128, 136, 255, 0, 120, 128, 247, 100, 112, 128, 251, 200, 0, 0, 0, 0 };
                auto* data = new std::uint8_t[sizeof(bytes)];
                std::memcpy(data, bytes, sizeof(bytes));
                mNormals->setImage(2, 2, 1, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, data, osg::Image::USE_NEW_DELETE);
                mNormals->setMipmapLevels(osg::Image::MipmapDataType{ 16 });
                mNormals->setFileName("textures/tx_rock_n.dds");

                // A ground diffuse of one level, whose chain is made whole.
                mGround = new osg::Image;
                mGround->allocateImage(2, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE);
                std::memset(mGround->data(), 200, mGround->getTotalSizeInBytes());
                mGround->setFileName("textures/tx_ground.dds");

                mA = modelOf(Testing::makeQuad(), "textures/tx_a.dds");
                osg::ref_ptr<osg::Geometry> raised = Testing::makeQuad();
                raised->setVertexArray(Testing::makePositions({ osg::Vec3f(0.0f, 0.0f, 1.0f),
                    osg::Vec3f(2.0f, 0.0f, 1.0f), osg::Vec3f(2.0f, 2.0f, 1.0f), osg::Vec3f(0.0f, 2.0f, 1.0f) }));
                mB = modelOf(raised, "textures/tx_b.dds");
            }

            osg::ref_ptr<const osg::Node> getTemplate(VFS::Path::NormalizedView path) override
            {
                if (path.value() == "meshes/a.nif")
                    return mA;
                if (path.value() == "meshes/b.nif")
                    return mB;
                const auto added = mAdded.find(std::string(path.value()));
                return added != mAdded.end() ? added->second : nullptr;
            }

            Result<osg::ref_ptr<const osg::Image>, std::string> getImage(VFS::Path::NormalizedView path) override
            {
                if (path.value() == "textures/tx_ground.dds")
                    return osg::ref_ptr<const osg::Image>(mGround);
                if (path.value() == "textures/tx_rock_n.dds")
                    return osg::ref_ptr<const osg::Image>(mNormals);
                return Err{ std::string("no image here") };
            }

            void letGo(std::span<const std::string> paths) override
            {
                const std::scoped_lock lock(mLetGoMutex);
                mLetGo.insert(paths.begin(), paths.end());
            }

            std::set<std::string> takeLetGo()
            {
                const std::scoped_lock lock(mLetGoMutex);
                return std::exchange(mLetGo, {});
            }

            FileStamp stampOf(VFS::Path::NormalizedView path) override
            {
                const auto found = mStamps.find(std::string(path.value()));
                return FileStamp{ .mStamp = found != mStamps.end() ? found->second : 1 };
            }

            std::map<std::string, std::uint64_t> mStamps;

            /// A test's own models, by their paths: added before a preparation reads them.
            std::map<std::string, osg::ref_ptr<const osg::Node>> mAdded;

        private:
            std::mutex mLetGoMutex;
            std::set<std::string> mLetGo;

            osg::ref_ptr<osg::Node> modelOf(const osg::ref_ptr<osg::Geometry>& quad, const char* diffuse)
            {
                Testing::paint(*quad->getOrCreateStateSet(), diffuse);
                Testing::paint(*quad->getOrCreateStateSet(), *mNormals, TextureRole::Normal);
                osg::ref_ptr<osg::Geode> geode = new osg::Geode;
                geode->addDrawable(quad);
                return geode;
            }

            osg::ref_ptr<osg::Image> mNormals;
            osg::ref_ptr<osg::Image> mGround;
            osg::ref_ptr<osg::Node> mA;
            osg::ref_ptr<osg::Node> mB;
        };

        struct Prepared
        {
            std::size_t mWalked = 0;
            std::uint32_t mShapes = 0;
            std::uint32_t mChains = 0;

            /// How many of the chains asked the store held.
            std::uint32_t mChainsFound = 0;
            PreparationTimes mTimes;

            /// From before the preparation was made to after `finish` returned, which its times lie within.
            std::chrono::nanoseconds mAround{};
        };

        void awaitDone(ContentPreparation& preparation)
        {
            const Testing::WaitBound bound(Testing::sColdPatience);
            for (JobProgress progress = preparation.awaitProgress(std::chrono::milliseconds(100)); !progress.isDone();
                progress = preparation.awaitProgress(std::chrono::milliseconds(100)))
                if (bound.passed())
                {
                    ADD_FAILURE() << "the preparation was " << progress.mMade << " of " << progress.mCount
                                  << " jobs done after five minutes";
                    break;
                }
        }

        Prepared prepareContent(const PreparationSetup& setup, PreparationContent content)
        {
            const auto began = std::chrono::steady_clock::now();
            ContentPreparation preparation(setup, std::move(content));
            awaitDone(preparation);
            preparation.finish();
            const std::chrono::nanoseconds around = std::chrono::steady_clock::now() - began;
            // The store's writes waited out, as a start waits them out under its screen
            // (`RtxRenderer::prepareContent`): the next preparation finds standing only what landed.
            setup.mStore.flush();
            return Prepared{ .mWalked = preparation.getWalked(),
                .mShapes = preparation.getStats().at(ContentPassId::Shape).mAsked,
                .mChains = preparation.getStats().at(ContentPassId::Chain).mAsked,
                .mChainsFound = preparation.getStats().at(ContentPassId::Chain).mHits,
                .mTimes = preparation.getTimes(),
                .mAround = around };
        }

        Prepared prepare(
            const PreparationSetup& setup, std::vector<std::string> models, std::vector<PreparationLayer> layers = {})
        {
            return prepareContent(
                setup, PreparationContent{ .mModels = std::move(models), .mLayers = std::move(layers) });
        }

        /// **A model is walked once, and again only once a file it read moved.** Two quads, each with a diffuse of its
        /// own and one normal map they share: the first start walks both, folds two shapes and makes the shared
        /// map's chain once; a start where nothing moved walks neither and writes no manifest; one where the second
        /// model's diffuse moved walks it alone; a content list that no longer names a model leaves it in the
        /// manifest, so a switch back walks nothing, until no run named it for 31 days. A model no file stands for is
        /// walked again once its stamp moves. Each run says what it took (its two threads, and a time to its last job
        /// inside the call, nought with no job), and the loader has let go of every file a job read.
        TEST(RtxContentPreparationTest, aModelIsWalkedOnceAndAgainOnlyOnceAFileItReadMoved)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            ContentStore::Store store(folder, sContentStorePolicy);
            TwoModels content;
            const PreparationSetup setup{ .mContent = content, .mStamps = content, .mStore = store, .mHands = 2 };
            const std::filesystem::path manifest = ContentPreparation::manifestOf(store);
            const std::vector<std::string> both{ "meshes/a.nif", "meshes/b.nif" };
            const std::vector<std::string> withMissing{ "meshes/a.nif", "meshes/missing.nif" };

            const Prepared first = prepare(setup, both);
            EXPECT_TRUE(std::filesystem::exists(manifest));
            EXPECT_EQ(first.mWalked, 2u);
            EXPECT_EQ(first.mShapes, 2u);
            EXPECT_EQ(first.mChains, 1u) << "the shared map made once a run";
            const std::set<std::string> letGo = content.takeLetGo();
            for (const char* file :
                { "meshes/a.nif", "meshes/b.nif", "textures/tx_a.dds", "textures/tx_b.dds", "textures/tx_rock_n.dds" })
                EXPECT_TRUE(letGo.contains(file)) << file << ", every file a job read let go of once it ended";
            EXPECT_EQ(first.mTimes.mThreads, 2u);
            EXPECT_GT(first.mTimes.mWall, std::chrono::nanoseconds::zero());
            EXPECT_LE(first.mTimes.mWall, first.mAround);

            const Prepared none = prepare(setup, {});
            EXPECT_EQ(none.mTimes.mWall, std::chrono::nanoseconds::zero()) << "no job, no time to the last";
            EXPECT_EQ(none.mTimes.mThreads, 2u);

            const auto written = std::filesystem::last_write_time(manifest);
            std::filesystem::last_write_time(manifest, written - std::chrono::hours(1));
            const Prepared again = prepare(setup, both);
            EXPECT_EQ(again.mWalked, 0u);
            EXPECT_EQ(std::filesystem::last_write_time(manifest), written - std::chrono::hours(1))
                << "a manifest written where nothing moved";
            EXPECT_EQ(again.mShapes, 0u);
            EXPECT_EQ(again.mChains, 0u);

            content.mStamps["textures/tx_b.dds"] = 2;
            const Prepared moved = prepare(setup, both);
            EXPECT_EQ(moved.mWalked, 1u) << "the model whose diffuse moved, and no other";
            EXPECT_EQ(moved.mShapes, 1u);

            // **And a model whose entries the store lost is walked again**, and only it: the second model's
            // own entries deleted, as a store refuses a file, under a store opened again, which holds in
            // memory none of what the first wrote. Its walk makes them again. The first store's writes
            // finished first, which run on its own thread: one still queued is an entry no file holds yet.
            {
                store.flush();
                const PreparationManifest filed
                    = PreparationManifest::read(manifest, ContentPreparation::signatureOf(setup));
                // Each model's entry of the stamps as they stand now: the second model keeps the one of its
                // diffuse before it moved beside it.
                const auto standing = [&](std::string_view model) {
                    std::optional<PreparationManifest::Entry> found;
                    for (PreparationManifest::Entry& entry : filed.entriesOf(model))
                        if (entry.mDigest == PreparationManifest::digestOf(entry.mFiles, content))
                            found = std::move(entry);
                    return found;
                };
                ASSERT_EQ(filed.entriesOf("meshes/a.nif").size(), 1u);
                ASSERT_EQ(filed.entriesOf("meshes/b.nif").size(), 2u) << "the second model's entries before and after";
                const std::optional<PreparationManifest::Entry> a = standing("meshes/a.nif");
                const std::optional<PreparationManifest::Entry> b = standing("meshes/b.nif");
                ASSERT_TRUE(a.has_value());
                ASSERT_TRUE(b.has_value());
                std::vector<StoredKey> lost;
                for (const StoredKey& key : b->mKeys)
                    if (std::find(a->mKeys.begin(), a->mKeys.end(), key) == a->mKeys.end())
                        lost.push_back(key);
                ASSERT_FALSE(lost.empty()) << "the second model filed no entry of its own";
                for (const StoredKey& key : lost)
                    ASSERT_TRUE(std::filesystem::remove(store.pathOf(key.mKey, storeKindOf(key.mPass))));

                ContentStore::Store reopened(folder, sContentStorePolicy);
                const PreparationSetup lostSetup{
                    .mContent = content, .mStamps = content, .mStore = reopened, .mHands = 2
                };
                EXPECT_EQ(prepare(lostSetup, both).mWalked, 1u) << "the model whose entry was lost, and no other";
                reopened.flush();
                for (const StoredKey& key : lost)
                    EXPECT_TRUE(std::filesystem::exists(reopened.pathOf(key.mKey, storeKindOf(key.mPass))));
            }

            prepare(setup, { "meshes/a.nif" });
            EXPECT_EQ(PreparationManifest::read(manifest, ContentPreparation::signatureOf(setup)).size(), 3u)
                << "another list's model stands, by both its entries";
            EXPECT_EQ(prepare(setup, both).mWalked, 0u) << "a switch back walks nothing";
            PreparationSetup monthOn = setup;
            monthOn.mDay = setup.mDay + sRecordUnnamedDaysMost;
            prepare(monthOn, { "meshes/a.nif" });
            EXPECT_EQ(PreparationManifest::read(manifest, ContentPreparation::signatureOf(setup)).size(), 3u)
                << "named 30 days ago";
            monthOn.mDay += 1;
            prepare(monthOn, { "meshes/a.nif" });
            EXPECT_EQ(PreparationManifest::read(manifest, ContentPreparation::signatureOf(setup)).size(), 1u)
                << "named 31 days ago";

            EXPECT_EQ(prepare(setup, withMissing).mWalked, 1u) << "the missing model, the first time";
            EXPECT_EQ(prepare(setup, withMissing).mWalked, 0u);
            content.mStamps["meshes/missing.nif"] = 5;
            EXPECT_EQ(prepare(setup, withMissing).mWalked, 1u) << "a model whose file came";

            // **And a manifest of another signature is none**: another mask walks both again.
            PreparationSetup data = setup;
            data.mMask = setup.mMask ^ 1u;
            EXPECT_EQ(prepare(data, both).mWalked, 2u);
        }

        /// A loose image of one level, two texels a side, every byte `value`: one whose chain is made.
        osg::ref_ptr<osg::Image> makeLoose(const char* file, const std::uint8_t value)
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->allocateImage(2, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE);
            std::memset(image->data(), value, image->getTotalSizeInBytes());
            image->setFileName(file);
            return image;
        }

        /// **A flipbook's every frame is prepared as the map it turns.** A model whose diffuse a
        /// `NifOsg::FlipController` turns through two frames and a hole, neither the texture it states at rest, which
        /// was all a walk met: a frame's chain was made where play first asked it, and a frame's file moved walked
        /// nothing. Walked, both frames' chains are made and both files stand among the model's, so the model is
        /// walked again once a frame's stamp moves, and a frame's chain is found there. A second model turns the same
        /// two frames as its normal map: two chains more, the store holding neither, as a colour's chain is not a
        /// normal map's.
        TEST(RtxContentPreparationTest, aFlipbooksEveryFrameIsPreparedAsTheMapItTurns)
        {
            ContentStore::Store store(TestingOpenMW::currentTestDirPath() / "store", sContentStorePolicy);
            TwoModels content;
            const PreparationSetup setup{ .mContent = content, .mStamps = content, .mStore = store, .mHands = 2 };

            const std::vector<osg::ref_ptr<osg::Texture2D>> frames{
                new osg::Texture2D(makeLoose("textures/tx_frame0.dds", 100)),
                nullptr,
                new osg::Texture2D(makeLoose("textures/tx_frame1.dds", 150)),
            };
            osg::ref_ptr<osg::Group> colour = new osg::Group;
            Testing::paint(*colour->getOrCreateStateSet(), "textures/tx_rest.dds");
            colour->addUpdateCallback(new NifOsg::FlipController(0, 1.0f, frames));
            colour->addChild(Testing::makeQuad());
            content.mAdded["meshes/colour.nif"] = colour;

            osg::ref_ptr<osg::Group> normal = new osg::Group;
            Testing::paint(*normal->getOrCreateStateSet(), "textures/tx_rest.dds");
            Testing::paint(*normal->getOrCreateStateSet(), "textures/tx_rest_n.dds", TextureRole::Normal);
            normal->addUpdateCallback(new NifOsg::FlipController(1, 1.0f, frames));
            normal->addChild(Testing::makeQuad());
            content.mAdded["meshes/normal.nif"] = normal;

            const Prepared first = prepare(setup, { "meshes/colour.nif" });
            EXPECT_EQ(first.mWalked, 1u);
            EXPECT_EQ(first.mChains, 2u) << "each frame's, the texture at rest being a name alone";
            EXPECT_EQ(first.mChainsFound, 0u);

            const PreparationManifest filed = PreparationManifest::read(
                ContentPreparation::manifestOf(store), ContentPreparation::signatureOf(setup));
            const std::vector<PreparationManifest::Entry> entries = filed.entriesOf("meshes/colour.nif");
            ASSERT_EQ(entries.size(), 1u);
            EXPECT_EQ(entries[0].mFiles,
                (std::vector<std::string>{
                    "meshes/colour.nif", "textures/tx_frame0.dds", "textures/tx_frame1.dds", "textures/tx_rest.dds" }));
            const std::set<std::string> letGo = content.takeLetGo();
            for (const char* file : { "textures/tx_frame0.dds", "textures/tx_frame1.dds" })
                EXPECT_TRUE(letGo.contains(file)) << file << ", a frame's file let go of with the model's others";

            EXPECT_EQ(prepare(setup, { "meshes/colour.nif" }).mWalked, 0u);
            content.mStamps["textures/tx_frame1.dds"] = 2;
            const Prepared moved = prepare(setup, { "meshes/colour.nif" });
            EXPECT_EQ(moved.mWalked, 1u) << "the model whose flipbook's frame moved";
            EXPECT_EQ(moved.mChains, 2u);
            EXPECT_EQ(moved.mChainsFound, 2u) << "the frames' texels stand as they were, so their chains do";

            const Prepared asNormals = prepare(setup, { "meshes/normal.nif" });
            EXPECT_EQ(asNormals.mWalked, 1u);
            EXPECT_EQ(asNormals.mChains, 2u);
            EXPECT_EQ(asNormals.mChainsFound, 0u) << "a frame asked as a colour where its flipbook turns a normal map";
        }

        /// Another's content, the second model's template held back until a test lets it go.
        class Gated final : public ContentSource
        {
        public:
            explicit Gated(ContentSource& content)
                : mContent(content)
            {
            }

            osg::ref_ptr<const osg::Node> getTemplate(VFS::Path::NormalizedView path) override
            {
                if (path.value() == "meshes/b.nif" && !mMet.exchange(true))
                {
                    mReached.count_down();
                    mLetGo.wait();
                }
                return mContent.getTemplate(path);
            }

            Result<osg::ref_ptr<const osg::Image>, std::string> getImage(VFS::Path::NormalizedView path) override
            {
                return mContent.getImage(path);
            }

            void letGo(std::span<const std::string> paths) override { mContent.letGo(paths); }

            std::latch mReached{ 1 };
            std::latch mLetGo{ 1 };

        private:
            ContentSource& mContent;
            std::atomic<bool> mMet{ false };
        };

        /// **A walk is filed as its last chain ends, and the manifest written as the run goes**: one thread, two
        /// models and a manifest written at every filing. While the second model's walk waits for its template, the
        /// manifest on the disk holds the first, whose one chain was made, as a kill would leave it then: a run
        /// started over it would walk the second alone. A run of a manifest written once an hour, done and never
        /// finished, as a quit under the loading screen leaves it, hands the store both models as it goes.
        TEST(RtxContentPreparationTest, aRunStoppedMidwayLeavesAManifestOfTheWalksThatEnded)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            ContentStore::Store store(folder, sContentStorePolicy);
            const std::filesystem::path manifest = ContentPreparation::manifestOf(store);
            const std::vector<std::string> both{ "meshes/a.nif", "meshes/b.nif" };
            TwoModels content;
            {
                Gated gated(content);
                const PreparationSetup setup{ .mContent = gated,
                    .mStamps = content,
                    .mStore = store,
                    .mHands = 1,
                    .mManifestEvery = std::chrono::seconds::zero() };
                ContentPreparation preparation(setup, PreparationContent{ .mModels = both });
                gated.mReached.wait();
                store.flush();
                const PreparationManifest midway
                    = PreparationManifest::read(manifest, ContentPreparation::signatureOf(setup));
                EXPECT_EQ(midway.size(), 1u);
                ASSERT_EQ(midway.entriesOf("meshes/a.nif").size(), 1u);
                EXPECT_FALSE(midway.entriesOf("meshes/a.nif")[0].mKeys.empty()) << "its chain's key among its own";
                EXPECT_TRUE(midway.entriesOf("meshes/b.nif").empty());
                EXPECT_TRUE(midway.standingDigest("meshes/a.nif", content, store).has_value());
                gated.mLetGo.count_down();
                awaitDone(preparation);
            }
            store.flush();
            std::filesystem::remove(manifest);

            const PreparationSetup hourly{ .mContent = content,
                .mStamps = content,
                .mStore = store,
                .mHands = 1,
                .mManifestEvery = std::chrono::hours(1) };
            {
                ContentPreparation preparation(hourly, PreparationContent{ .mModels = both });
                awaitDone(preparation);
                store.flush();
                EXPECT_FALSE(std::filesystem::exists(manifest)) << "no write is due for an hour";
            }
            store.flush();
            EXPECT_EQ(PreparationManifest::read(manifest, ContentPreparation::signatureOf(hourly)).size(), 2u);
        }

        /// **A ground layer is read as the ground reader reads it**: its diffuse of one level has its
        /// chain made and its normal map's chain is made, the heights its alpha spans being the file's facts,
        /// derived where it is read; read again only once a file of it moves or a normal map comes beside its
        /// diffuse.
        TEST(RtxContentPreparationTest, aGroundLayerIsReadAsTheGroundReaderReadsIt)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            ContentStore::Store store(folder, sContentStorePolicy);
            TwoModels content;
            const PreparationSetup setup{ .mContent = content, .mStamps = content, .mStore = store, .mHands = 1 };
            const std::vector<PreparationLayer> layers{ PreparationLayer{
                .mDiffuse = "textures/tx_ground.dds", .mNormal = "textures/tx_rock_n.dds" } };

            const Prepared first = prepare(setup, {}, layers);
            EXPECT_EQ(first.mWalked, 1u);
            EXPECT_EQ(first.mChains, 2u) << "the diffuse's whole chain and the normal map's";

            EXPECT_EQ(prepare(setup, {}, layers).mWalked, 0u);
            content.mStamps["textures/tx_rock_n.dds"] = 3;
            EXPECT_EQ(prepare(setup, {}, layers).mWalked, 1u) << "a layer whose normal map moved";

            // **A layer is named by its normal map as well**: the diffuse alone is a layer read anew, and
            // the layer with its normal map stood beside it, read no more on a switch back.
            const PreparationLayer bare{ .mDiffuse = "textures/tx_ground.dds" };
            EXPECT_EQ(prepare(setup, {}, { bare }).mWalked, 1u);
            EXPECT_EQ(prepare(setup, {}, { bare }).mWalked, 0u);
            EXPECT_EQ(prepare(setup, {}, layers).mWalked, 0u) << "the layer with its normal map stood";
        }

        /// **A chain made alone that the system has no memory for is owed at the next start, and one the store holds
        /// asks no memory**: a ground layer's two chains under a budget of a byte, each dispatched alone, and an
        /// arbiter that read nothing left. Both are asked and neither made; the next start, with ten gibibytes left,
        /// walks the layer again and makes both, where a job filed owing nothing stood for ever with no chain. With
        /// nothing left again and the normal map's stamp moved, the layer is walked and both chains are found: the
        /// store is asked before the memory is.
        TEST(RtxContentPreparationTest, aChainNotAdmittedIsOwedAtTheNextStart)
        {
            constexpr std::uint64_t gib = std::uint64_t{ 1 } << 30;
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "store";
            ContentStore::Store store(folder, sContentStorePolicy);
            TwoModels content;
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Resource::MemoryArbiter memory(budget, Resource::SystemSampler::Sources{});
            const PreparationSetup setup{
                .mContent = content, .mStamps = content, .mStore = store, .mHands = 1, .mBudget = 1, .mMemory = &memory
            };
            const std::vector<PreparationLayer> layers{ PreparationLayer{
                .mDiffuse = "textures/tx_ground.dds", .mNormal = "textures/tx_rock_n.dds" } };

            memory.take(Resource::SystemReading{ .mAvailable = 0, .mHeapFree = 0, .mAt = {} });
            const Prepared starved = prepare(setup, {}, layers);
            EXPECT_EQ(starved.mWalked, 1u);
            EXPECT_EQ(starved.mChains, 2u);
            EXPECT_EQ(starved.mChainsFound, 0u);

            memory.take(Resource::SystemReading{ .mAvailable = 10 * gib, .mHeapFree = 0, .mAt = {} });
            const Prepared roomy = prepare(setup, {}, layers);
            EXPECT_EQ(roomy.mWalked, 1u) << "the layer whose chains were not made";
            EXPECT_EQ(roomy.mChains, 2u);
            EXPECT_EQ(roomy.mChainsFound, 0u) << "nothing was kept of a chain not admitted";
            EXPECT_EQ(prepare(setup, {}, layers).mWalked, 0u) << "every chain it claimed held";

            memory.take(Resource::SystemReading{ .mAvailable = 0, .mHeapFree = 0, .mAt = {} });
            content.mStamps["textures/tx_rock_n.dds"] = 3;
            const Prepared held = prepare(setup, {}, layers);
            EXPECT_EQ(held.mWalked, 1u);
            EXPECT_EQ(held.mChains, 2u);
            EXPECT_EQ(held.mChainsFound, 2u) << "found with no memory asked";
            EXPECT_EQ(prepare(setup, {}, layers).mWalked, 0u);
        }

        /// **A texture the game hangs on a model at run time is read as a colour**: no template states an effect's
        /// particle texture or a sheet of the enchanted glow, so no walk met one, and each was read and keyed where
        /// play first hung it. Two textures, one of two levels and one no file stands for: both are read, the first's
        /// chain made, and neither again until its file moves. The same file as a ground layer's normal map has
        /// another chain, a normal map's, which the store does not hold. And a texture that is a ground layer of
        /// its diffuse alone as well is one job, filed once.
        TEST(RtxContentPreparationTest, aTextureHungAtRunTimeIsReadAsAColour)
        {
            ContentStore::Store store(TestingOpenMW::currentTestDirPath() / "store", sContentStorePolicy);
            TwoModels content;
            const PreparationSetup setup{ .mContent = content, .mStamps = content, .mStore = store, .mHands = 1 };
            const PreparationContent hung{ .mTextures = { "textures/tx_rock_n.dds", "textures/tx_none.dds" } };

            const Prepared first = prepareContent(setup, hung);
            EXPECT_EQ(first.mWalked, 2u);
            EXPECT_EQ(first.mChains, 1u) << "the one a file stands for";
            EXPECT_EQ(first.mChainsFound, 0u);
            EXPECT_TRUE(content.takeLetGo().contains("textures/tx_rock_n.dds")) << "let go of once its job ended";

            EXPECT_EQ(prepareContent(setup, hung).mWalked, 0u);
            content.mStamps["textures/tx_rock_n.dds"] = 2;
            EXPECT_EQ(prepareContent(setup, hung).mWalked, 1u) << "the texture whose file moved";

            const Prepared asNormals = prepare(setup, {},
                { PreparationLayer{ .mDiffuse = "textures/tx_ground.dds", .mNormal = "textures/tx_rock_n.dds" } });
            EXPECT_EQ(asNormals.mChains, 2u);
            EXPECT_EQ(asNormals.mChainsFound, 0u)
                << "the texture's chain was a normal map's, where it is read a colour";

            const Prepared both = prepareContent(setup,
                PreparationContent{ .mLayers = { PreparationLayer{ .mDiffuse = "textures/tx_ground.dds" } },
                    .mTextures = { "textures/tx_ground.dds", "textures/tx_ground.dds" } });
            EXPECT_EQ(both.mWalked, 1u) << "a layer and a texture of one file, and the texture named twice";
            EXPECT_EQ(both.mChains, 1u);
            EXPECT_EQ(both.mChainsFound, 1u) << "the ground's colour, made with the layer above";
        }
    }
}
