#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/ddsfile.hpp>
#include <apps/components_tests/rtx/support/derivedheaders.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <components/files/istreamptr.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/imageheader.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/resource/memoryarbiter.hpp>
#include <components/resource/systemsampler.hpp>
#include <components/rtx/containers/bufferpool.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/preprocess/texture/filechain.hpp>
#include <components/rtx/preprocess/texturefeed.hpp>
#include <components/rtx/preprocess/texturehands.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/file.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        /// A request for `file` read as colour, from level `first` to its last, under `ticket`.
        FeedRequest requestOf(
            const osg::ref_ptr<const osg::Image>& file, const std::uint32_t ticket, const std::uint8_t first)
        {
            const ImageShape shape = shapeOfFile(*file, nullptr, TextureEncoding::Colour);
            return FeedRequest{ .mTicket = FeedTicket{ ticket },
                .mFile = file,
                .mEncoding = TextureEncoding::Colour,
                .mShape = shape,
                .mLevel = first };
        }

        /// A file a test puts other bytes in after its header was made, as a player replaces one while the game runs.
        class ReplacedFile final : public VFS::File
        {
        public:
            explicit ReplacedFile(std::string content)
                : mContent(std::move(content))
            {
            }

            void replace(std::string content) { mContent = std::move(content); }

            Files::IStreamPtr open() override
            {
                return std::make_unique<std::stringstream>(mContent, std::ios_base::in);
            }

            std::filesystem::file_time_type getLastModified() const override { return {}; }

            std::string getStem() const override { return "TestFile"; }

        private:
            std::string mContent;
        };

        /// A block colour file of `side` with its whole chain, under `name`: one whose own chain stands as it holds it,
        /// a byte a texel and sixteen a block.
        osg::ref_ptr<osg::Image> standingChain(const std::string& name, const std::uint32_t side)
        {
            return Testing::makeBlockChain(name, side, side, static_cast<std::uint32_t>(std::bit_width(side)),
                GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, std::array<std::uint8_t, 16>{});
        }

        /// Says which thread destroyed it: what a file's image carries to tell where its last hold went.
        class DestroyedOn final : public osg::Referenced
        {
        public:
            explicit DestroyedOn(std::thread::id& into)
                : mInto(into)
            {
            }

            DestroyedOn(const DestroyedOn&) = delete;
            DestroyedOn& operator=(const DestroyedOn&) = delete;

        private:
            ~DestroyedOn() override { mInto = std::this_thread::get_id(); }

            std::thread::id& mInto;
        };

        /// Every completion the hands have, in the order taken.
        std::vector<FeedArrival> takeAll(TextureHands& hands)
        {
            std::vector<FeedArrival> taken;
            while (std::optional<FeedArrival> arrival = hands.take())
                taken.push_back(std::move(*arrival));
            return taken;
        }

        /// **A loose file's chain is made in BC7 and handed over from the first level asked, in the order asked**: an 8
        /// by 8 loose colour file is planned as BC7 of four levels, 64 + 16 + 16 + 16 bytes; asked from level 0 its
        /// arrival holds all 112, and from level 2 the 32 of levels 2 and 3, level 2 at offset nought. Asked after it,
        /// a file in a format no reader here decodes fails, saying why, and arrives after the others.
        TEST(RtxTextureHandsTest, aChainIsHandedOverFromTheFirstLevelAskedInTheOrderAsked)
        {
            BufferPool pool(TextureHands::sPoolBytes);
            TextureHands hands(nullptr, pool, 2, nullptr);
            const osg::ref_ptr<const osg::Image> loose = Testing::makeImage("textures/loose.dds", 8, 8);
            const osg::ref_ptr<const osg::Image> odd
                = Testing::makeImage("textures/odd.dds", 2, 2, GL_RGB, GL_UNSIGNED_BYTE_3_3_2);
            ASSERT_EQ(hands.ask(requestOf(loose, 1, 0), FeedRoom::Open), FeedAdmission::Admitted);
            ASSERT_EQ(hands.ask(requestOf(loose, 2, 2), FeedRoom::Open), FeedAdmission::Admitted);
            ASSERT_EQ(hands.ask(requestOf(odd, 3, 0), FeedRoom::Open), FeedAdmission::Admitted);
            hands.flush();

            const std::vector<FeedArrival> taken = takeAll(hands);
            ASSERT_EQ(taken.size(), 3u);
            EXPECT_EQ(taken[0].mRequest.mTicket, FeedTicket{ 1 });
            EXPECT_EQ(taken[1].mRequest.mTicket, FeedTicket{ 2 });
            EXPECT_EQ(taken[2].mRequest.mTicket, FeedTicket{ 3 });

            const auto* whole = std::get_if<FeedMade>(&taken[0].mOutcome);
            ASSERT_NE(whole, nullptr);
            EXPECT_EQ(whole->mShape, taken[0].mRequest.mShape);
            EXPECT_EQ(whole->mTexels.mBytes.size(), 112u);
            ASSERT_EQ(whole->mTexels.mLevels.size(), 4u);
            EXPECT_EQ(whole->mTexels.mLevels[1].mOffset, 64u);
            EXPECT_TRUE(std::holds_alternative<PooledBuffer>(whole->mHolds));

            const auto* coarse = std::get_if<FeedMade>(&taken[1].mOutcome);
            ASSERT_NE(coarse, nullptr);
            EXPECT_EQ(coarse->mTexels.mBytes.size(), 32u) << "levels 2 and 3 alone";
            ASSERT_EQ(coarse->mTexels.mLevels.size(), 4u);
            EXPECT_EQ(coarse->mTexels.mLevels[2].mOffset, 0u);
            EXPECT_EQ(coarse->mTexels.mLevels[3].mOffset, 16u);

            const auto* refused = std::get_if<FeedFailed>(&taken[2].mOutcome);
            ASSERT_NE(refused, nullptr);
            EXPECT_FALSE(refused->mWhy.empty());
            EXPECT_TRUE(hands.isIdle());
        }

        /// **A request is admitted with the room its texels take, and the pool never stands between the request at
        /// the front and its room** (#77). A 256-square loose file is made in BC7 to a texel, 65,536 + 16,384 + 4,096 +
        /// 1,024 + 256 + 64 + 16 + 16 + 16 = 87,408 bytes in a class of 128 KiB, and an 8-square one 112 bytes in one
        /// of 64 KiB (`pooledBytesOf`), from its third level 32. **A file whose own texels stand takes the room they
        /// take**: one of a side no build lays its 131,072 bytes, and one in a format no reader decodes the least
        /// there is, which its hand refuses. In a pool of 128 KiB the large file asked first takes it all, so every
        /// other is refused, charged nothing. As the game takes its texels, a frame at a time, taking what came and
        /// asking what fits, every request arrives in the order asked. Before, the small ones were admitted, made first
        /// and filled the pool, and the first waited for ever on room only the ones behind it held. A closed room
        /// refuses every request though the pool has room, and a full ring refuses before the room is asked.
        TEST(RtxTextureHandsTest, aRequestIsAdmittedWithTheRoomItsTexelsTake)
        {
            BufferPool pool(std::size_t{ 128 } << 10);
            TextureHands hands(nullptr, pool, 2, nullptr);
            const osg::ref_ptr<const osg::Image> large = Testing::makeImage("textures/large.dds", 256, 256);
            const osg::ref_ptr<const osg::Image> small = Testing::makeImage("textures/small.dds", 8, 8);
            const osg::ref_ptr<const osg::Image> odd
                = Testing::makeImage("textures/odd.dds", 2, 2, GL_RGB, GL_UNSIGNED_BYTE_3_3_2);
            EXPECT_EQ(pooledBytesOf(requestOf(large, 1, 0)), 87'408u);
            EXPECT_EQ(pooledBytesOf(requestOf(small, 2, 0)), 112u);
            EXPECT_EQ(pooledBytesOf(requestOf(small, 2, 2)), 32u) << "from the first level asked";
            EXPECT_EQ(pooledBytesOf(requestOf(odd, 3, 0)), 0u);
            EXPECT_EQ(pooledBytesOf(requestOf(Testing::makeImage("textures/long.dds", 32768, 1), 4, 0)), 131'072u)
                << "a side no build lays makes no chain, and stands as the file holds it";

            ASSERT_EQ(hands.ask(requestOf(large, 1, 0), FeedRoom::Open), FeedAdmission::Admitted);
            EXPECT_EQ(pool.getHeld().mCharged, std::size_t{ 128 } << 10);
            EXPECT_EQ(hands.ask(requestOf(small, 2, 0), FeedRoom::Open), FeedAdmission::NoRoom)
                << "past the room the large one holds";
            EXPECT_EQ(hands.ask(requestOf(odd, 3, 0), FeedRoom::Open), FeedAdmission::NoRoom)
                << "a request its hand will refuse took no room";
            EXPECT_EQ(pool.getHeld().mCharged, std::size_t{ 128 } << 10) << "a refused request charged";

            // A frame at a time: every texel asked made, what came taken and let go, and what waits asked while it
            // fits.
            struct Waiting
            {
                osg::ref_ptr<const osg::Image> mFile;
                std::uint32_t mTicket;
            };
            std::vector<Waiting> asked{ { odd, 3 }, { small, 4 }, { small, 5 } };
            std::vector<FeedTicket> taken;
            for (std::uint32_t frame = 0; frame < 8 && taken.size() < 4; ++frame)
            {
                hands.flush();
                while (std::optional<FeedArrival> arrival = hands.take())
                    taken.push_back(arrival->mRequest.mTicket);
                while (!asked.empty()
                    && hands.ask(requestOf(asked.front().mFile, asked.front().mTicket, 0), FeedRoom::Open)
                        == FeedAdmission::Admitted)
                    asked.erase(asked.begin());
            }
            EXPECT_EQ(
                taken, (std::vector<FeedTicket>{ FeedTicket{ 1 }, FeedTicket{ 3 }, FeedTicket{ 4 }, FeedTicket{ 5 } }));
            EXPECT_EQ(pool.getHeld().mCharged, 0u);

            EXPECT_EQ(hands.ask(requestOf(small, 6, 0), FeedRoom::Closed), FeedAdmission::NoRoom);
            EXPECT_EQ(pool.getHeld().mCharged, 0u);

            BufferPool wide(TextureHands::sInFlightMost * BufferPool::sClassLeast);
            TextureHands ring(nullptr, wide, 2, nullptr);
            for (std::uint32_t at = 0; at < TextureHands::sInFlightMost; ++at)
                ASSERT_EQ(ring.ask(requestOf(odd, 10 + at, 0), FeedRoom::Open), FeedAdmission::Admitted);
            EXPECT_EQ(ring.ask(requestOf(odd, 100, 0), FeedRoom::Open), FeedAdmission::NoSlot);
            EXPECT_EQ(ring.ask(requestOf(small, 101, 0), FeedRoom::Closed), FeedAdmission::NoSlot)
                << "a full ring answers before the room";
            ring.flush();
        }

        /// **A file whose own texels stand is held by its completion, charged to the pool, and a completion given back
        /// is destroyed by a hand**: a 256-square block colour file with its chain, 87,408 bytes, stands as it holds
        /// them. In a pool of 128 KiB one is admitted and a second refused, charged nothing: sixty-four of them in
        /// flight were once counted by no pool. Its completion spans the file's own bytes and holds the file, the
        /// pool charged while it lives. Given back as the file's last hold, it is destroyed on a hand's thread and not
        /// this one, and the pool is charged nothing.
        TEST(RtxTextureHandsTest, aStandingFileIsChargedToThePoolAndGivenBackToAHand)
        {
            BufferPool pool(std::size_t{ 128 } << 10);
            TextureHands hands(nullptr, pool, 2, nullptr);
            std::thread::id destroyedOn;
            osg::ref_ptr<osg::Image> file = standingChain("textures/standing.dds", 256);
            file->setUserData(new DestroyedOn(destroyedOn));
            const std::uint8_t* const bytes = file->data();
            ASSERT_FALSE(isChainMade(*file, TextureEncoding::Colour));
            ASSERT_EQ(pooledBytesOf(requestOf(file, 1, 0)), 87'408u);

            ASSERT_EQ(hands.ask(requestOf(file, 1, 0), FeedRoom::Open), FeedAdmission::Admitted);
            EXPECT_EQ(hands.ask(requestOf(standingChain("textures/second.dds", 256), 2, 0), FeedRoom::Open),
                FeedAdmission::NoRoom);
            hands.flush();
            std::optional<FeedArrival> arrival = hands.take();
            ASSERT_TRUE(arrival.has_value());
            FeedMade made = std::move(std::get<FeedMade>(arrival->mOutcome));
            arrival.reset();
            const auto* const held = std::get_if<HeldFile>(&made.mHolds);
            ASSERT_NE(held, nullptr);
            EXPECT_EQ(held->mImage.get(), file.get());
            EXPECT_EQ(made.mTexels.mBytes.data(), reinterpret_cast<const std::byte*>(bytes));
            EXPECT_EQ(made.mTexels.mBytes.size(), 87'408u);
            ASSERT_EQ(made.mTexels.mLevels.size(), 9u);
            EXPECT_EQ(made.mTexels.mLevels[1].mOffset, 65'536u);
            EXPECT_EQ(pool.getHeld().mCharged, std::size_t{ 128 } << 10) << "a standing file in flight charged nothing";

            // Moved, its description follows its own table.
            FeedMade moved = std::move(made);
            EXPECT_EQ(moved.mTexels.mLevels[8].mWidth, 1u);

            file = nullptr;
            ASSERT_EQ(destroyedOn, std::thread::id()) << "the completion held the file no more";
            hands.giveBack(std::move(moved));
            EXPECT_EQ(hands.getScratchBytes(), 0u);
            EXPECT_NE(destroyedOn, std::thread::id()) << "a completion given back was never destroyed";
            EXPECT_NE(destroyedOn, std::this_thread::get_id()) << "destroyed on the thread that gave it back";
            EXPECT_EQ(pool.getHeld().mCharged, 0u);
        }

        /// **Every hand lets go of its chains' scratch before it waits with nothing to make**: two hands, two
        /// 256-square misses asked at once, a megabyte of scratch each, and none kept once both are made and the hands
        /// at rest. The one hand in a turn as it ended was once the only one to let go, so of two that missed together
        /// one kept its scratch for the session.
        TEST(RtxTextureHandsTest, everyHandLetsGoOfItsScratchBeforeItWaits)
        {
            BufferPool pool(TextureHands::sPoolBytes);
            TextureHands hands(nullptr, pool, 2, nullptr);
            for (std::uint32_t round = 0; round < 4; ++round)
            {
                ASSERT_EQ(hands.ask(requestOf(Testing::makeImage("textures/one.dds", 256, 256), 2 * round, 0),
                              FeedRoom::Open),
                    FeedAdmission::Admitted);
                ASSERT_EQ(hands.ask(requestOf(Testing::makeImage("textures/two.dds", 256, 256), 2 * round + 1, 0),
                              FeedRoom::Open),
                    FeedAdmission::Admitted);
                hands.flush();
                EXPECT_EQ(hands.getScratchBytes(), 0u) << "round " << round;
                EXPECT_EQ(takeAll(hands).size(), 2u);
            }
        }

        /// **A chain the store holds is read by a hand and made by none, and a store that cannot write still hands the
        /// chain over**: an 8-square loose file's chain made by hands over a store, which keeps it; hands over a store
        /// on the same folder then find it, its 112 bytes the same, with one hit and no run. Over a store whose folder
        /// is a file, nothing is kept and the write is dropped, counted, while the chain arrives all the same.
        TEST(RtxTextureHandsTest, aStoredChainIsReadByAHandAndAFailedWriteLosesNoChain)
        {
            const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "hands-store";
            std::filesystem::remove_all(folder);
            const osg::ref_ptr<const osg::Image> loose = Testing::makeImage("textures/loose.dds", 8, 8);
            BufferPool pool(TextureHands::sPoolBytes);
            const auto chainOf = [&](ContentStore::Store& store, ContentStats& stats) {
                TextureHands hands(&store, pool, 1, nullptr);
                EXPECT_EQ(hands.ask(requestOf(loose, 1, 0), FeedRoom::Open), FeedAdmission::Admitted);
                hands.flush();
                std::vector<FeedArrival> taken = takeAll(hands);
                stats = hands.takeStats();
                std::vector<std::byte> bytes;
                if (taken.size() == 1)
                    if (const auto* const made = std::get_if<FeedMade>(&taken[0].mOutcome))
                        bytes.assign(made->mTexels.mBytes.begin(), made->mTexels.mBytes.end());
                return bytes;
            };

            ContentStats stats;
            std::vector<std::byte> made;
            {
                ContentStore::Store store(folder, sContentStorePolicy);
                made = chainOf(store, stats);
                ASSERT_EQ(made.size(), 112u);
                EXPECT_EQ(stats.at(ContentPassId::Chain).mHits, 0u);
                EXPECT_EQ(stats.mTexelReads.mChainsFoundWhole, 0u);
                store.flush();
                EXPECT_EQ(store.getStats().mWritten, 1u);
            }
            {
                ContentStore::Store store(folder, sContentStorePolicy);
                EXPECT_EQ(chainOf(store, stats), made);
                EXPECT_EQ(stats.at(ContentPassId::Chain).mHits, 1u);
                EXPECT_EQ(stats.mTexelReads.mChainsFoundWhole, 1u) << "a chain read from the store was not counted";
                store.flush();
                EXPECT_EQ(store.getStats().mWritten, 0u);
            }

            const std::filesystem::path blocked = TestingOpenMW::currentTestDirPath() / "hands-store-blocked";
            std::filesystem::remove_all(blocked);
            {
                std::ofstream file(blocked);
                file << "a file where a folder would stand";
            }
            ContentStore::Store store(blocked / "store", sContentStorePolicy);
            EXPECT_EQ(chainOf(store, stats), made);
            store.flush();
            EXPECT_EQ(store.getStats().mWritten, 0u);
            EXPECT_EQ(store.getStats().mDropped, 1u);
            std::filesystem::remove_all(blocked);
            EXPECT_EQ(pool.getHeld().mCharged, 0u);
        }

        /// **A request forgotten never arrives, and the hands go with requests in flight**: of three asked, the second
        /// forgotten at once arrives never, made or not, and the other two in their order; hands asked a dozen and let
        /// go before any is taken stop and drop them. **A request forgotten before a hand began it is counted
        /// cancelled and asks no chain**: of the three, each was either asked of the chain's pass or cancelled.
        TEST(RtxTextureHandsTest, aForgottenRequestNeverArrivesAndTheHandsGoWithRequestsInFlight)
        {
            BufferPool pool(TextureHands::sPoolBytes);
            const osg::ref_ptr<const osg::Image> loose = Testing::makeImage("textures/loose.dds", 64, 64);
            {
                TextureHands hands(nullptr, pool, 1, nullptr);
                ASSERT_EQ(hands.ask(requestOf(loose, 1, 0), FeedRoom::Open), FeedAdmission::Admitted);
                ASSERT_EQ(hands.ask(requestOf(loose, 2, 0), FeedRoom::Open), FeedAdmission::Admitted);
                hands.forget(FeedTicket{ 2 });
                ASSERT_EQ(hands.ask(requestOf(loose, 3, 0), FeedRoom::Open), FeedAdmission::Admitted);
                hands.flush();
                {
                    const std::vector<FeedArrival> taken = takeAll(hands);
                    ASSERT_EQ(taken.size(), 2u);
                    EXPECT_EQ(taken[0].mRequest.mTicket, FeedTicket{ 1 });
                    EXPECT_EQ(taken[1].mRequest.mTicket, FeedTicket{ 3 });
                }
                // What the forgotten one made went to a hand to destroy, as the take passed it by.
                EXPECT_EQ(hands.getScratchBytes(), 0u);
                const ContentStats stats = hands.takeStats();
                EXPECT_LE(stats.mTexelReads.mCancelled, 1u);
                EXPECT_EQ(stats.at(ContentPassId::Chain).mAsked + stats.mTexelReads.mCancelled, 3u);
                EXPECT_EQ(pool.getHeld().mCharged, 0u) << "a forgotten request's chain held past the hands' rest";
            }
            {
                TextureHands going(nullptr, pool, 2, nullptr);
                for (std::uint32_t at = 0; at < 12; ++at)
                    ASSERT_EQ(going.ask(requestOf(loose, 10 + at, 0), FeedRoom::Open), FeedAdmission::Admitted);
            }
            EXPECT_EQ(pool.getHeld().mCharged, 0u) << "a buffer or a credit a dropped request held";
        }

        /// **A chain the system's memory has no room to make defers its request where the file cannot stand as it is,
        /// and fails none**: an arbiter that read nothing left. A classic pair's `_spec` and a normal map of two
        /// channels stand only as made, and a 256-square file of three bytes a texel lays 262,144 bytes where its
        /// chain was asked 87,408: each is deferred, which is the machine's state and nothing of the file. A block
        /// colour file of one level stands as its 64 bytes. Asked again once the arbiter reads ten gibibytes left,
        /// each of the three is made, so the wait was the memory's and no other cause.
        TEST(RtxTextureHandsTest, aChainNotAdmittedDefersWhatCannotStandAsItsFile)
        {
            constexpr std::uint64_t gib = std::uint64_t{ 1 } << 30;
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Resource::MemoryArbiter memory(budget, Resource::SystemSampler::Sources{});
            memory.take(Resource::SystemReading{ .mAvailable = 0, .mHeapFree = 0, .mAt = {} });
            BufferPool pool(TextureHands::sPoolBytes);
            TextureHands hands(nullptr, pool, 1, &memory);

            const osg::ref_ptr<const osg::Image> diffuse = Testing::makeImage("textures/classic.tga", 8, 8);
            const osg::ref_ptr<const osg::Image> specular = Testing::makeImage("textures/classic_spec.tga", 8, 8);
            const osg::ref_ptr<const osg::Image> normal = Testing::makeBlockChain(
                "textures/two_n.dds", 8, 8, 1, GL_COMPRESSED_RED_GREEN_RGTC2_EXT, std::array<std::uint8_t, 16>{});
            const osg::ref_ptr<const osg::Image> widened
                = Testing::makeImage("textures/widened.tga", 256, 256, GL_RGB, GL_UNSIGNED_BYTE);
            const osg::ref_ptr<const osg::Image> block = Testing::makeBlockChain(
                "textures/block.dds", 8, 8, 1, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, std::array<std::uint8_t, 16>{});
            const auto asking
                = [](const osg::ref_ptr<const osg::Image>& file, const osg::ref_ptr<const osg::Image>& partner,
                      const TextureEncoding encoding, const std::uint32_t ticket) {
                      return FeedRequest{ .mTicket = FeedTicket{ ticket },
                          .mFile = file,
                          .mPartner = partner,
                          .mEncoding = encoding,
                          .mShape = shapeOfFile(*file, partner.get(), encoding),
                          .mLevel = 0 };
                  };
            const auto askAll = [&](const std::uint32_t from) {
                EXPECT_EQ(
                    hands.ask(asking(specular, diffuse, TextureEncoding::ConvertedSpecular, from), FeedRoom::Open),
                    FeedAdmission::Admitted);
                EXPECT_EQ(hands.ask(asking(normal, nullptr, TextureEncoding::Normal, from + 1), FeedRoom::Open),
                    FeedAdmission::Admitted);
                EXPECT_EQ(hands.ask(asking(widened, nullptr, TextureEncoding::Colour, from + 2), FeedRoom::Open),
                    FeedAdmission::Admitted);
                EXPECT_EQ(hands.ask(asking(block, nullptr, TextureEncoding::Colour, from + 3), FeedRoom::Open),
                    FeedAdmission::Admitted);
                hands.flush();
                return takeAll(hands);
            };
            ASSERT_TRUE(isChainMade(*specular, TextureEncoding::ConvertedSpecular));
            ASSERT_TRUE(isChainMade(*normal, TextureEncoding::Normal));
            ASSERT_TRUE(isChainMade(*widened, TextureEncoding::Colour));
            ASSERT_TRUE(isChainMade(*block, TextureEncoding::Colour));
            ASSERT_EQ(pooledBytesOf(asking(widened, nullptr, TextureEncoding::Colour, 0)), 87'408u);

            std::vector<FeedArrival> starved = askAll(1);
            ASSERT_EQ(starved.size(), 4u);
            for (std::size_t at = 0; at < 3; ++at)
                EXPECT_TRUE(std::holds_alternative<FeedDeferred>(starved[at].mOutcome))
                    << starved[at].mRequest.mFile->getFileName();
            const auto* const stands = std::get_if<FeedMade>(&starved[3].mOutcome);
            ASSERT_NE(stands, nullptr);
            EXPECT_EQ(stands->mTexels.mFormat, TextureFormat::Bc3Srgb);
            EXPECT_EQ(stands->mTexels.mBytes.size(), 64u);
            EXPECT_EQ(stands->mTexels.mLevels.size(), 1u);
            EXPECT_TRUE(std::holds_alternative<HeldFile>(stands->mHolds));
            starved.clear();
            EXPECT_EQ(hands.getScratchBytes(), 0u);
            EXPECT_EQ(pool.getHeld().mCharged, 0u) << "a deferred request holds no room";

            memory.take(Resource::SystemReading{ .mAvailable = 10 * gib, .mHeapFree = 0, .mAt = {} });
            const std::vector<FeedArrival> roomy = askAll(5);
            ASSERT_EQ(roomy.size(), 4u);
            for (const FeedArrival& arrival : roomy)
                EXPECT_TRUE(std::holds_alternative<FeedMade>(arrival.mOutcome))
                    << arrival.mRequest.mFile->getFileName();
            EXPECT_EQ(std::get<FeedMade>(roomy[3].mOutcome).mTexels.mLevels.size(), 4u) << "its chain made";
        }

        /// **A request deferred reads nothing of its file, and one that failed leaves its texels in no cache**: a
        /// 256-square file of three bytes a texel, on disk 196,626 bytes with its header of 18, whose chain an arbiter
        /// that read nothing left does not admit. It is deferred with no byte read, where it was read whole at every
        /// ask. Asked with room and its file replaced by one of another size, it fails, and the image manager's cache
        /// holds what it held before the ask.
        TEST(RtxTextureHandsTest, aRequestDeferredReadsNothingAndAFailedOneLeavesNoTexels)
        {
            ReplacedFile file(Testing::tga24(256, 256, 0x55));
            constexpr VFS::Path::NormalizedView path("textures/widened.tga");
            const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS({ { path, &file } });
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Resource::ImageManager images(vfs.get(), budget);
            const Testing::DerivedHeaders derived(images);
            const osg::ref_ptr<const osg::Image> header = images.getModelImage(path);
            ASSERT_TRUE(Resource::isHeader(*header));
            Resource::releaseTexels(*header);
            const std::uint64_t held = budget.getHeld();

            Resource::MemoryArbiter memory(budget, Resource::SystemSampler::Sources{});
            memory.take(Resource::SystemReading{ .mAvailable = 0, .mHeapFree = 0, .mAt = {} });
            BufferPool pool(TextureHands::sPoolBytes);
            TextureHands hands(nullptr, pool, 1, &memory);
            const auto outcomeOf = [&](const std::uint32_t ticket) {
                EXPECT_EQ(hands.ask(requestOf(header, ticket, 0), FeedRoom::Open), FeedAdmission::Admitted);
                hands.flush();
                std::vector<FeedArrival> taken = takeAll(hands);
                return std::move(taken.at(0).mOutcome);
            };

            file.replace("no image");
            EXPECT_TRUE(std::holds_alternative<FeedDeferred>(outcomeOf(1)))
                << "a file read to be deferred, which this one would have failed";
            EXPECT_EQ(budget.getHeld(), held);

            memory.take(Resource::SystemReading{ .mAvailable = std::uint64_t{ 10 } << 30, .mHeapFree = 0, .mAt = {} });
            file.replace(Testing::tga24(128, 128, 0x55));
            EXPECT_TRUE(std::holds_alternative<FeedFailed>(outcomeOf(2)));
            EXPECT_EQ(budget.getHeld(), held) << "the texels of a file that failed left in the cache";
            EXPECT_EQ(pool.getHeld().mCharged, 0u);
        }

        /// **A file whose texels are more than the pool's largest buffer fails its request, with no room taken**: a
        /// header of 32,768 a side in four bytes a texel stands as it is, since no chain is built at that side, and
        /// lays four gibibytes where the largest class is one. The size is the content's, read off the file's
        /// header: the pool's own assert on a size past its classes is no check of it, and without one the class
        /// indexed past the pool's lists.
        TEST(RtxTextureHandsTest, aFilePastThePoolsLargestBufferFailsItsRequest)
        {
            osg::ref_ptr<osg::Image> stated = new osg::Image;
            stated->setFileName("textures/huge.tga");
            stated->setImage(32768, 32768, 1, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, nullptr, osg::Image::NO_DELETE);
            const osg::ref_ptr<const osg::Image> huge = stated;
            ASSERT_GT(pooledBytesOf(requestOf(huge, 1, 0)), BufferPool::sClassMost);

            BufferPool pool(TextureHands::sPoolBytes);
            TextureHands hands(nullptr, pool, 1, nullptr);
            ASSERT_EQ(hands.ask(requestOf(huge, 1, 0), FeedRoom::Open), FeedAdmission::Admitted);
            EXPECT_EQ(pool.getHeld().mCharged, BufferPool::sClassLeast)
                << "the least there is, as a file the scene refuses takes";
            hands.flush();
            const std::vector<FeedArrival> taken = takeAll(hands);
            ASSERT_EQ(taken.size(), 1u);
            const auto* const failed = std::get_if<FeedFailed>(&taken.front().mOutcome);
            ASSERT_NE(failed, nullptr);
            EXPECT_EQ(failed->mWhy, "its texels are more than a buffer of the pool holds");
            EXPECT_EQ(failed->mCause, Refused::Texture);
            EXPECT_EQ(pool.getHeld().mCharged, 0u);
        }

        /// **A file that no longer reads as its header fails its request, and nothing is made of what was read**: an
        /// 8 by 8 block file of one level, whose header plans a BC7 chain of 112 bytes, is replaced by one of 16 by 16
        /// and then by nothing a reader decodes, its texels let go of in between as the device's copy lets them go.
        /// Each request fails saying which, with no buffer left charged: laid out by the header and filled from the
        /// file that came, the chain was another length than its layout.
        TEST(RtxTextureHandsTest, aFileThatIsNoLongerItsHeadersFailsItsRequest)
        {
            ReplacedFile file(Testing::ddsDxt1(8, 8, 1, 0x55));
            constexpr VFS::Path::NormalizedView path("textures/replaced.dds");
            const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS({ { path, &file } });
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Resource::ImageManager images(vfs.get(), budget);
            const Testing::DerivedHeaders derived(images);
            const osg::ref_ptr<const osg::Image> header = images.getModelImage(path);
            ASSERT_TRUE(Resource::isHeader(*header));
            ASSERT_EQ(pooledBytesOf(requestOf(header, 1, 0)), 112u);

            BufferPool pool(TextureHands::sPoolBytes);
            TextureHands hands(nullptr, pool, 1, nullptr);
            const auto failureOf = [&](const std::uint32_t ticket, const std::uint8_t first) {
                Resource::releaseTexels(*header);
                EXPECT_EQ(hands.ask(requestOf(header, ticket, first), FeedRoom::Open), FeedAdmission::Admitted);
                hands.flush();
                std::vector<FeedArrival> taken = takeAll(hands);
                EXPECT_EQ(taken.size(), 1u);
                const auto* const failed = taken.empty() ? nullptr : std::get_if<FeedFailed>(&taken.front().mOutcome);
                return failed != nullptr ? failed->mWhy : std::string("it was made");
            };

            file.replace(Testing::ddsDxt1(16, 16, 1, 0x55));
            EXPECT_EQ(failureOf(1, 0), "its file is no longer the one its header was read from");
            EXPECT_EQ(failureOf(2, 3), "its file is no longer the one its header was read from")
                << "from a level past the chain of the file that came";
            file.replace("no image");
            EXPECT_EQ(failureOf(3, 0), "its file no longer reads");
            EXPECT_EQ(pool.getHeld().mCharged, 0u);
        }
    }
}
