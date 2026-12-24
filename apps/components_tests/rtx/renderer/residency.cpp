#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC formats, which Windows's gl.h lacks
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/layers.hpp>
#include <apps/components_tests/rtx/support/nullfeed.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/slotledger.hpp>
#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/renderer/missingresidents.hpp>
#include <components/rtx/renderer/nulldevice.hpp>
#include <components/rtx/renderer/residency.hpp>
#include <components/rtx/renderer/residencyblocks.hpp>
#include <components/rtx/renderer/residencyop.hpp>
#include <components/rtx/renderer/residencyplan.hpp>
#include <components/rtx/renderer/slot.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::uint64_t sMiB = std::uint64_t{ 1 } << 20;
        constexpr std::uint64_t sChunk = 64 * sMiB;

        /// A BC3 square of `side` with its whole chain, under `name`: a colour file whose own chain stands, at a byte a
        /// texel and sixteen a block, so it is priced as an RGBA8 one of half its side.
        osg::ref_ptr<osg::Image> chainOf(const std::string& name, const std::uint32_t side)
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->setFileName(name);
            osg::Image::MipmapDataType offsets;
            std::uint64_t bytes = 0;
            for (std::uint32_t level = 0; (side >> level) > 0; ++level)
            {
                if (level > 0)
                    offsets.push_back(static_cast<std::uint32_t>(bytes));
                const std::uint64_t blocks = std::max<std::uint64_t>((side >> level) / 4, 1);
                bytes += blocks * blocks * 16;
            }
            auto* data = new std::uint8_t[bytes]{};
            image->setImage(static_cast<std::int32_t>(side), static_cast<std::int32_t>(side), 1,
                GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, GL_UNSIGNED_BYTE, data,
                osg::Image::USE_NEW_DELETE);
            image->setMipmapLevels(offsets);
            return image;
        }

        /// A scene residency plans for over a device with no card, and the holds a test takes on it.
        struct World
        {
            explicit World(const std::uint64_t cap, const std::size_t arenas = 1)
                : mDevice(cap, arenas)
                , mResidency(mDevice, SlotLayout{})
            {
                mResidency.addScene(SceneSlot::world());
            }

            ~World()
            {
                for (TextureHold& hold : mTextures)
                    mScene.drop(std::move(hold));
                for (TextureHold& hold : mExtra)
                    mScene.drop(std::move(hold));
                for (MeshHold& hold : mMeshes)
                    mScene.drop(std::move(hold));
            }

            World(const World&) = delete;
            World& operator=(const World&) = delete;

            /// One frame of `mStep`: what the device and the feed answered, the scene's hand-over, the blocks.
            void frame(const Residency::Shares& shares = Residency::Shares{})
            {
                mResidency.openFrame(mDevice, mFeed, mStep);
                mLack = mResidency.handOver(handing(shares)).mLack;
                mResidency.closeFrame(mDevice);
                mFeed.nextFrame();
            }

            Residency::HandOver handing(const Residency::Shares& shares = Residency::Shares{})
            {
                return Residency::HandOver{
                    .mDevice = mDevice, .mSlot = SceneSlot::world(), .mScene = mScene, .mFeed = mFeed, .mShares = shares
                };
            }

            void frames(const std::uint32_t count, const Residency::Shares& shares = Residency::Shares{})
            {
                for (std::uint32_t at = 0; at < count; ++at)
                    frame(shares);
            }

            TextureIndex texture(const std::string& name, const std::uint32_t side, const HoldTier tier)
            {
                osg::ref_ptr<osg::Image> image = chainOf(name, side);
                mImages.push_back(image);
                mTextures.push_back(mScene.takeTexture(tier, VFS::Path::NormalizedView(name.c_str()), *image));
                return mTextures.back().get();
            }

            const TextureResident& residentOf(const TextureIndex texture) const
            {
                return mResidency.getTexture(SceneSlot::world(), texture);
            }

            const TexturePlanRow& planOf(const TextureIndex texture) const
            {
                return mResidency.getTexturePlan(SceneSlot::world(), texture);
            }

            std::optional<std::uint8_t> standingOf(const TextureIndex texture) const
            {
                if (const auto* stands = std::get_if<TextureStands>(&residentOf(texture).mStanding))
                    return stands->mLevel;
                return std::nullopt;
            }

            NullDevice mDevice;
            Testing::NullFeed mFeed;
            Residency mResidency;

            /// A sixty-fourth of a second, which sums with no rounding.
            std::chrono::duration<double> mStep{ 1.0 / 64.0 };
            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities };
            std::vector<osg::ref_ptr<osg::Image>> mImages;
            std::vector<TextureHold> mTextures;

            /// What the scene lacked at its last `frame`.
            SceneLack mLack;

            /// Holds beside each texture's own, which a test takes and gives back.
            std::vector<TextureHold> mExtra;
            std::vector<MeshHold> mMeshes;
        };

        /// A null device that reads the ledger's counts as each hand-over reaches it, before it returns.
        class CountingDevice final : public ResidencyDevice
        {
        public:
            explicit CountingDevice(NullDevice& device)
                : mDevice(device)
            {
            }

            ArenaIndex arenaOf(const SlotKind kind) const override { return mDevice.arenaOf(kind); }
            std::optional<ContentPrice> priceImage(const ImageShape& shape) const override
            {
                return mDevice.priceImage(shape);
            }
            ContentPrice priceStructure(const StructureShape& shape) const override
            {
                return mDevice.priceStructure(shape);
            }
            ContentBudget openFrame(DeviceEvents& events) override { return mDevice.openFrame(events); }
            DeviceEpoch handOver(
                const SceneSlot slot, const SceneDesc& scene, const std::span<const ResidencyOp> ops) override
            {
                mAtHandOver = mResidency->getLedger().count();
                return mDevice.handOver(slot, scene, ops);
            }
            DeviceEpoch retireEpoch() const override { return mRetireAt.value_or(mDevice.retireEpoch()); }
            void awaitBlocks() override { mDevice.awaitBlocks(); }
            void acquireBlock(const BlockIndex block, const ArenaIndex arena, const std::uint64_t bytes) override
            {
                mDevice.acquireBlock(block, arena, bytes);
            }
            void releaseBlock(const BlockIndex block) override { mDevice.releaseBlock(block); }

            const Residency* mResidency = nullptr;
            SlotCounts mAtHandOver;

            /// The retire epoch it answers, where a test names one past the null device's own.
            std::optional<DeviceEpoch> mRetireAt;

        private:
            NullDevice& mDevice;
        };

        template <class Op>
        std::size_t countOps(const std::span<const ResidencyOp> ops)
        {
            return static_cast<std::size_t>(
                std::ranges::count_if(ops, [](const ResidencyOp& op) { return std::holds_alternative<Op>(op); }));
        }

        /// **A request refused for room closes the room to those behind it in the hand-over, and what takes none goes
        /// on**: a near texture and a shown one that take room, and a shown one between them that takes none. With no
        /// room the near one is refused, the shown one behind it that takes room is not weighed, and the one that takes
        /// none is asked: one asked, two not asked yet. With room, the two refused are asked in their order.
        TEST(RtxResidencyTest, aRequestRefusedForRoomClosesTheRoomToThoseBehindIt)
        {
            World world(1024 * sMiB);
            const TextureIndex near = world.texture("textures/a.dds", 512, HoldTier::Near);
            const TextureIndex free = world.texture("textures/b.dds", 512, HoldTier::Shown);
            const TextureIndex shown = world.texture("textures/c.dds", 512, HoldTier::Shown);
            world.mFeed.takesRoom(near);
            world.mFeed.takesRoom(shown);
            world.mFeed.setRoom(false);

            world.frame();
            ASSERT_EQ(world.mFeed.getAsked().size(), 1u);
            EXPECT_EQ(world.mFeed.getAsked()[0].mTexture, free);
            EXPECT_EQ(world.mLack.mShown, (MissingResidents{ .mAsked = 1, .mUnaskedFiles = 2 }));

            world.mFeed.setRoom(true);
            world.frame();
            ASSERT_EQ(world.mFeed.getAsked().size(), 3u);
            EXPECT_EQ(world.mFeed.getAsked()[1].mTexture, near);
            EXPECT_EQ(world.mFeed.getAsked()[2].mTexture, shown);
        }

        /// **A plan that fits gives every want**: four 512² textures, one near, two shown and one hidden, under a cap
        /// of a gigabyte. The first hand-over asks the feed for each whole chain and a chunk of the device, and counts
        /// the three shown standing nothing, of them the near one, **and not the hidden one, which stands nothing in
        /// nobody's sight**; the second, all arrived, stands each in a slot at its want, level 0, uploading its ten
        /// levels. Nothing is starved or below its want, and the shown tier is settled.
        TEST(RtxResidencyTest, aPlanThatFitsGivesEveryWant)
        {
            World world(1024 * sMiB);
            const std::vector<TextureIndex> textures{ world.texture("textures/a.dds", 512, HoldTier::Near),
                world.texture("textures/b.dds", 512, HoldTier::Shown),
                world.texture("textures/c.dds", 512, HoldTier::Shown) };
            const TextureIndex hidden = world.texture("textures/d.dds", 512, HoldTier::Hidden);

            world.frame();
            ASSERT_EQ(world.mFeed.getAsked().size(), 4u);
            EXPECT_EQ(world.mFeed.getAsked()[0].mLevel, 0u);
            EXPECT_EQ(world.mFeed.getAsked()[3].mTexture, hidden);
            EXPECT_EQ(world.mDevice.getBlocksHeld(), 1u) << "a chunk asked one ahead";
            EXPECT_EQ(world.mLack.mShown, (MissingResidents{ .mAsked = 3 }))
                << "three textures shown, asked of the feed, and standing nothing";
            EXPECT_EQ(world.mLack.mNear, (MissingResidents{ .mAsked = 1 })) << "of them the near one";
            EXPECT_FALSE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            EXPECT_TRUE(world.mResidency.owes(SceneSlot::world()));

            world.frame();
            const std::span<const ResidencyOp> ops = world.mDevice.getLastOps();
            ASSERT_EQ(countOps<StandImage>(ops), 4u);
            const auto& first = std::get<StandImage>(ops[0]);
            EXPECT_EQ(first.mLevel, 0u);
            EXPECT_NE(first.mTexels, nullptr);
            EXPECT_EQ(first.mBytes,
                world.mResidency.getLedger().getStrideBytes(
                    world.mResidency.getClasses(SceneSlot::world(), textures[0])[0]))
                << "the room its slot gives";
            EXPECT_FALSE(first.mFrom.has_value());
            for (const TextureIndex texture : textures)
                EXPECT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.mResidency.getReport().mStarvedTextures, 0u);
            EXPECT_EQ(world.mResidency.getReport().mBelowWant, 0u);
            EXPECT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            EXPECT_EQ(world.mLack.mShown, MissingResidents{});
            EXPECT_EQ(world.mLack.mNear, MissingResidents{});
            EXPECT_FALSE(world.mResidency.owes(SceneSlot::world()));
            EXPECT_TRUE(world.mResidency.getLedger().isConsistent());
        }

        /// **A hand-over's destinations are reserved until it returned**: three textures' texels arrive, and while the
        /// device is handed their three stands the ledger holds three slots reserved and none live, which no drain
        /// chosen in that hand-over would empty a slab of and no move would read (`SlotLedger::drainFor`,
        /// `nextToMove`); returned, the three are live.
        TEST(RtxResidencyTest, aHandOversDestinationsAreReservedUntilItReturned)
        {
            World world(1024 * sMiB);
            CountingDevice counting(world.mDevice);
            counting.mResidency = &world.mResidency;
            for (const char* const name : { "textures/a.dds", "textures/b.dds", "textures/c.dds" })
                world.texture(name, 512, HoldTier::Shown);
            world.frame();
            world.mResidency.openFrame(counting, world.mFeed, world.mStep);
            std::ignore = world.mResidency.handOver(Residency::HandOver{
                .mDevice = counting, .mSlot = SceneSlot::world(), .mScene = world.mScene, .mFeed = world.mFeed });
            EXPECT_EQ(counting.mAtHandOver.mSlotsReserved, 3u);
            EXPECT_EQ(counting.mAtHandOver.mSlotsLive, 0u);
            EXPECT_EQ(world.mResidency.getLedger().count().mSlotsReserved, 0u);
            EXPECT_EQ(world.mResidency.getLedger().count().mSlotsLive, 3u);
            world.mResidency.closeFrame(world.mDevice);
        }

        /// **A plan over the cap lowers the least protected first, the most bytes first, to floors and no further**:
        /// under a cap of one chunk, a shown 2048² texture and a hidden one stand in a slab a chunk long, and a
        /// hidden 512² in 4 MiB of another. The hidden 2048² is lowered first, as the most bytes of the lowest
        /// tier, down to its floor, level 5, 64 texels a side; then the hidden 512² to its floor, level 3; and only
        /// then the shown one, a level, whose 1024² chain of 1.4 MiB stands in a slab of 16 MiB: all three in
        /// one chunk.
        TEST(RtxResidencyTest, aPlanOverTheCapLowersTheLeastProtectedMostBytesFirstToFloors)
        {
            World world(sChunk);
            const TextureIndex shown = world.texture("textures/shown.dds", 2048, HoldTier::Shown);
            const TextureIndex hidden = world.texture("textures/hidden.dds", 2048, HoldTier::Hidden);
            const TextureIndex small = world.texture("textures/small.dds", 512, HoldTier::Hidden);
            world.frames(3);

            EXPECT_EQ(world.planOf(shown).mPlanned, std::optional<std::uint8_t>(1));
            EXPECT_EQ(world.planOf(hidden).mPlanned, std::optional<std::uint8_t>(5));
            EXPECT_EQ(world.planOf(hidden).mFloor, 5u);
            EXPECT_EQ(world.planOf(small).mPlanned, std::optional<std::uint8_t>(3));
            EXPECT_EQ(world.mResidency.getReport().mBelowWant, 1u) << "the shown one, and neither hidden";
            EXPECT_EQ(world.mResidency.getReport().mStarvedTextures, 0u);
            EXPECT_LE(world.mResidency.getReport().mPlannedBytes, sChunk);
            EXPECT_EQ(world.standingOf(shown), std::optional<std::uint8_t>(1));
            EXPECT_EQ(world.standingOf(hidden), std::optional<std::uint8_t>(5));
            EXPECT_EQ(world.standingOf(small), std::optional<std::uint8_t>(3));
        }

        /// **What nothing demands is kept while it fits nine tenths of what the demand leaves, the most lately held
        /// first, else a level coarser, else dropped**: textures stood shown under a large cap, then let go of to kept
        /// under a cap of ten chunks with one shown texture's chunk demanded. Each kept 4096² stands in a block of its
        /// own; as many stay as fit the share, and the rest are dropped, their slots given back.
        TEST(RtxResidencyTest, theCacheKeepsNineTenthsOfWhatTheDemandLeaves)
        {
            World world(4096 * sMiB);
            const TextureIndex shown = world.texture("textures/shown.dds", 512, HoldTier::Shown);
            std::vector<TextureIndex> kept;
            kept.reserve(30);
            for (std::uint32_t at = 0; at < 30; ++at)
                kept.push_back(world.texture("textures/kept" + std::to_string(at) + ".dds", 4096, HoldTier::Kept));
            // Shown first, so they stand: what nothing demands is kept only where it stands. Under a share that takes
            // them all in a frame.
            for (const TextureIndex texture : kept)
                world.mExtra.push_back(world.mScene.holdTexture(texture, HoldTier::Shown));
            const Residency::Shares wide{ .mUploadBytes = 4096 * sMiB };
            world.frames(4, wide);
            for (const TextureIndex texture : kept)
                ASSERT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(0));

            for (TextureHold& hold : world.mExtra)
                world.mScene.drop(std::move(hold));
            world.mExtra.clear();
            constexpr std::uint64_t sCap = 10 * sChunk;
            world.mDevice.setCap(sCap);
            world.frames(2, wide);

            const std::uint64_t demanded = world.mResidency.getReport().mDemandedBytes;
            EXPECT_EQ(demanded, sChunk) << "the shown texture's chunk";
            const std::uint64_t limit = demanded + (sCap - demanded) * 9 / 10;
            const std::uint64_t stride = world.mResidency.getLedger().getStrideBytes(
                world.mResidency.getClasses(SceneSlot::world(), kept[0])[0]);
            const auto fitting = static_cast<std::size_t>((limit - demanded) / stride);
            const auto standing = static_cast<std::size_t>(std::ranges::count_if(
                kept, [&](const TextureIndex texture) { return world.standingOf(texture).has_value(); }));
            EXPECT_EQ(standing, fitting);
            EXPECT_LE(world.mResidency.getReport().mPlannedBytes, limit);
            EXPECT_EQ(world.standingOf(shown), std::optional<std::uint8_t>(0));
        }

        /// **What rests is kept by the frame a hold last stood on it, one count for every scene**: the world's 4096²
        /// stands over ten frames and comes to rest; a picture's then stands over three of its own and comes to rest
        /// after it. Under a cap that keeps one of the two blocks, the picture's is kept, the more lately held, and the
        /// world's dropped. Counted by each scene's own hand-overs, the world's ten outranked the picture's three, so a
        /// picture's resting content always went first.
        TEST(RtxResidencyTest, whatRestsIsKeptByTheFrameItWasLastHeldOnAcrossScenes)
        {
            World world(1024 * sMiB);
            const Residency::Shares whole = Residency::Shares::whole();
            const TextureIndex worlds = world.texture("textures/world.dds", 4096, HoldTier::Shown);
            world.frames(10, whole);
            ASSERT_EQ(world.standingOf(worlds), std::optional<std::uint8_t>(0));
            world.mScene.standTexture(worlds, true);
            world.mScene.drop(std::move(world.mTextures.back()));
            world.mTextures.pop_back();
            world.mScene.compact();

            const SceneSlot viewSlot = SceneSlot::view(0);
            world.mResidency.addScene(viewSlot);
            SceneIdentities viewIdentities;
            SceneDesc view{ viewIdentities };
            const osg::ref_ptr<osg::Image> image = chainOf("textures/picture.dds", 4096);
            TextureHold hold
                = view.takeTexture(HoldTier::Shown, VFS::Path::NormalizedView("textures/picture.dds"), *image);
            const TextureIndex pictures = hold.get();
            const auto frame = [&] {
                world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
                std::ignore = world.mResidency.handOver(world.handing(whole));
                std::ignore = world.mResidency.handOver(Residency::HandOver{ .mDevice = world.mDevice,
                    .mSlot = viewSlot,
                    .mScene = view,
                    .mFeed = world.mFeed,
                    .mShares = whole });
                world.mResidency.closeFrame(world.mDevice);
                world.mFeed.nextFrame();
            };
            for (std::uint32_t at = 0; at < 3; ++at)
                frame();
            ASSERT_TRUE(world.mResidency.standsFrom(viewSlot, pictures, 0));
            view.standTexture(pictures, true);
            view.drop(std::move(hold));
            view.compact();
            frame();
            ASSERT_EQ(world.planOf(worlds).mTier, HoldTier::Unheld);
            ASSERT_EQ(world.mResidency.getTexturePlan(viewSlot, pictures).mTier, HoldTier::Unheld);

            // Nine tenths of thirty mebibytes hold one block of twenty-two.
            world.mDevice.setCap(30 * sMiB);
            frame();
            frame();
            EXPECT_TRUE(world.mResidency.standsFrom(viewSlot, pictures, 0)) << "the more lately held dropped";
            EXPECT_EQ(world.standingOf(worlds), std::nullopt);

            world.mResidency.forgetScene(viewSlot, world.mFeed, world.mDevice);
        }

        /// **A want that falls is held half a second of the host's time before the plan takes it, whatever the frame
        /// rate, and one that rises is taken at once**: a 2048² read at a footprint step of 21 asks level 0
        /// (21 − 32 + log2 2048 = 0); asked at 24 instead it asks level 3. At a step of a sixty-fourth the fall is seen
        /// on one frame and taken on the thirty-second after it, half a second on; at a thirty-second, on the
        /// sixteenth; and under frames of no step, a stop's, never. The plan keeps the level that stands, under a cap
        /// with room for it. Asked at 21 again, level 0 at once.
        TEST(RtxResidencyTest, aWantThatFallsIsHeldHalfASecondAndOneThatRisesIsTakenAtOnce)
        {
            for (const std::uint32_t perSecond : { 64u, 32u })
            {
                SCOPED_TRACE(perSecond);
                World world(1024 * sMiB);
                world.mStep = std::chrono::duration<double>(1.0 / perSecond);
                const TextureIndex texture = world.texture("textures/wall.dds", 2048, HoldTier::Shown);
                const MaterialIndex material = world.mScene.addMaterial(Material{ .mDiffuse = texture });
                MaterialHold held = world.mScene.holdMaterial(material, HoldTier::Shown);
                MaterialAsk asked = world.mScene.askMaterial(material, 21);
                world.frames(3);
                ASSERT_EQ(world.planOf(texture).mWanted, 0u);

                world.mScene.unask(std::move(asked));
                asked = world.mScene.askMaterial(material, 24);
                world.frame();
                const std::chrono::duration<double> step = std::exchange(world.mStep, {});
                world.frames(100);
                EXPECT_EQ(world.planOf(texture).mWanted, 0u) << "a fallen want taken while the clock was held";
                world.mStep = step;
                world.frames(perSecond / 2 - 1);
                EXPECT_EQ(world.planOf(texture).mWanted, 0u) << "a fallen want taken before half a second";
                world.frame();
                EXPECT_EQ(world.planOf(texture).mWanted, 3u);
                EXPECT_EQ(world.planOf(texture).mPlanned, std::optional<std::uint8_t>(0))
                    << "a want that fell lowered with room to spare";

                world.mScene.unask(std::move(asked));
                asked = world.mScene.askMaterial(material, 21);
                world.frame();
                EXPECT_EQ(world.planOf(texture).mWanted, 0u);
                world.mScene.unask(std::move(asked));
                world.mScene.drop(std::move(held));
            }
        }

        /// **A want that falls where nothing finer stands or is on its way is taken at once**: the hold keeps a level
        /// from being lowered and raised again, and here there is none to lower. A 2048² first asked at a step of 24
        /// asks level 3, and the feed is asked for level 3 and never for level 0: a row has no want before its first.
        /// Kept once nothing asks or demands it, it stands on at level 3 with no want, as a texture nobody asks has;
        /// asked at 23 it wants level 2 on that frame, finer than what stands, and the feed is asked for level 2. Kept
        /// again and asked at 23 again, it wants the level it stands at on that frame, and the feed is asked nothing
        /// more. Kept a third time and asked at 24, coarser than it stands, it wants level 3 on that frame and stands
        /// on at level 2 with room to spare, the feed asked nothing: a want that follows none is no fall.
        /// **A level on its way counts as one that stands**: a second 2048² asked at 21, its level 0 asked of the feed,
        /// and at 24 before the texels came keeps its want of 0 and stands level 0.
        /// **A want that goes while the texture is shown is taken at once, and the texture stands whole**: the first,
        /// its ask given back and its hold kept, has no want on that frame and its level 0 is asked of the feed.
        TEST(RtxResidencyTest, aWantThatFallsWhereNothingFinerStandsIsTakenAtOnce)
        {
            World world(1024 * sMiB);
            const TextureIndex texture = world.texture("textures/far.dds", 2048, HoldTier::Kept);
            MaterialIndex material = world.mScene.addMaterial(Material{ .mDiffuse = texture });
            MaterialHold held = world.mScene.holdMaterial(material, HoldTier::Shown);
            MaterialAsk asked = world.mScene.askMaterial(material, 24);
            world.frame();
            EXPECT_EQ(world.planOf(texture).mWanted, 3u) << "a first want held as a fall from level 0";
            ASSERT_EQ(world.mFeed.getAsked().size(), 1u);
            EXPECT_EQ(world.mFeed.getAsked()[0].mLevel, 3u);
            world.frames(2);
            ASSERT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(3));

            world.mScene.unask(std::move(asked));
            world.mScene.drop(std::move(held));
            world.frames(3);
            ASSERT_EQ(world.planOf(texture).mTier, HoldTier::Kept);
            ASSERT_EQ(world.planOf(texture).mWanted, std::nullopt);
            ASSERT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(3));

            material = world.mScene.addMaterial(Material{ .mDiffuse = texture });
            held = world.mScene.holdMaterial(material, HoldTier::Shown);
            asked = world.mScene.askMaterial(material, 23);
            world.frame();
            EXPECT_EQ(world.planOf(texture).mWanted, 2u) << "a want after nobody asked held as a fall from level 0";
            ASSERT_EQ(world.mFeed.getAsked().size(), 2u);
            EXPECT_EQ(world.mFeed.getAsked()[1].mLevel, 2u);
            world.frames(2);
            ASSERT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(2));

            world.mScene.unask(std::move(asked));
            world.mScene.drop(std::move(held));
            world.frames(3);
            ASSERT_EQ(world.planOf(texture).mWanted, std::nullopt);
            material = world.mScene.addMaterial(Material{ .mDiffuse = texture });
            held = world.mScene.holdMaterial(material, HoldTier::Shown);
            asked = world.mScene.askMaterial(material, 23);
            world.frame();
            EXPECT_EQ(world.planOf(texture).mWanted, 2u) << "a want of the level that stands held as a fall";
            EXPECT_EQ(world.planOf(texture).mPlanned, std::optional<std::uint8_t>(2));
            world.frames(2);
            EXPECT_EQ(world.mFeed.getAsked().size(), 2u) << "texels asked for a level finer than any reader's";
            EXPECT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(2));

            world.mScene.unask(std::move(asked));
            world.mScene.drop(std::move(held));
            world.frames(3);
            ASSERT_EQ(world.planOf(texture).mWanted, std::nullopt);
            material = world.mScene.addMaterial(Material{ .mDiffuse = texture });
            held = world.mScene.holdMaterial(material, HoldTier::Shown);
            asked = world.mScene.askMaterial(material, 24);
            world.frame();
            EXPECT_EQ(world.planOf(texture).mWanted, 3u) << "a want coarser than what stands held as a fall";
            EXPECT_EQ(world.planOf(texture).mPlanned, std::optional<std::uint8_t>(2));
            world.frames(2);
            EXPECT_EQ(world.mFeed.getAsked().size(), 2u) << "a texture asked coarser than it stands stood whole";
            EXPECT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(2));

            const TextureIndex near = world.texture("textures/near.dds", 2048, HoldTier::Shown);
            const MaterialIndex nearMaterial = world.mScene.addMaterial(Material{ .mDiffuse = near });
            MaterialHold nearHeld = world.mScene.holdMaterial(nearMaterial, HoldTier::Shown);
            MaterialAsk nearAsked = world.mScene.askMaterial(nearMaterial, 21);
            world.frame();
            const auto* arriving = std::get_if<TextureArriving>(&world.residentOf(near).mStanding);
            ASSERT_NE(arriving, nullptr);
            ASSERT_EQ(arriving->mToLevel, 0u);
            world.mScene.unask(std::move(nearAsked));
            nearAsked = world.mScene.askMaterial(nearMaterial, 24);
            world.frame();
            EXPECT_EQ(world.planOf(near).mWanted, 0u) << "a fall taken under texels on their way to a finer level";
            EXPECT_EQ(world.standingOf(near), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.mFeed.getAsked().size(), 3u);

            world.mScene.unask(std::move(asked));
            world.frame();
            EXPECT_EQ(world.planOf(texture).mWanted, std::nullopt) << "a want kept once its last ask went";
            EXPECT_EQ(world.planOf(texture).mPlanned, std::optional<std::uint8_t>(0));
            ASSERT_EQ(world.mFeed.getAsked().size(), 4u) << "a shown texture nothing asks left short of whole";
            EXPECT_EQ(world.mFeed.getAsked()[3].mLevel, 0u);

            world.mScene.unask(std::move(nearAsked));
            world.mScene.drop(std::move(nearHeld));
            world.mScene.drop(std::move(held));
        }

        /// **A want that fell lowers nothing while there is room, and its rise then uploads nothing**: a shown 2048²
        /// asked at its level 0 stands whole beside a 512², under a cap of a gigabyte. Asked at level 3, its want is 3
        /// half a second on and it stands whole still, nothing copied; from the frame the want was taken it is held
        /// no longer as it stands (`TexturePlanRow::mLastHeld`), which the 512² is on every frame. Asked at level 0
        /// again it is held as it stands on that frame, the feed is asked nothing and nothing is uploaded.
        ///
        /// **With no room it comes down to the finest level that fits**: asked at level 3 under a cap of one chunk,
        /// the 512²'s slab of 4 MiB in it, its slab a chunk long has no room and its second level's, 16 MiB, has. It
        /// stands a level down, and asked at level 0 under three chunks every byte of the raise is uploaded again.
        TEST(RtxResidencyTest, aWantThatFellLowersNothingWhileThereIsRoom)
        {
            World world(1024 * sMiB);
            const TextureIndex wall = world.texture("textures/wall.dds", 2048, HoldTier::Shown);
            const TextureIndex other = world.texture("textures/other.dds", 512, HoldTier::Shown);
            const MaterialIndex material = world.mScene.addMaterial(Material{ .mDiffuse = wall });
            MaterialHold held = world.mScene.holdMaterial(material, HoldTier::Shown);
            MaterialAsk asked = world.mScene.askMaterial(material, 21);
            world.frames(3);
            ASSERT_EQ(world.standingOf(wall), std::optional<std::uint8_t>(0));
            ASSERT_EQ(world.mFeed.getAsked().size(), 2u);
            EXPECT_EQ(world.planOf(wall).mLastHeld, world.planOf(other).mLastHeld);

            struct Work
            {
                std::uint64_t mUploaded = 0;
                std::uint64_t mAgain = 0;
                std::uint64_t mCopied = 0;
            };
            const auto workOver = [&](const std::uint32_t frames) {
                Work work;
                for (std::uint32_t frame = 0; frame < frames; ++frame)
                {
                    world.frame();
                    work.mUploaded += world.mResidency.getReport().mBytesUploaded;
                    work.mAgain += world.mResidency.getReport().mBytesUploadedAgain;
                    work.mCopied += world.mResidency.getReport().mBytesCopied;
                }
                return work;
            };

            // Seen on the first frame and taken on the thirty-second after it, at a sixty-fourth a frame.
            world.mScene.unask(std::move(asked));
            asked = world.mScene.askMaterial(material, 24);
            const Work fallen = workOver(33);
            ASSERT_EQ(world.planOf(wall).mWanted, 3u);
            EXPECT_EQ(world.planOf(wall).mPlanned, std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.planOf(wall).mLastHeld + 1, world.planOf(other).mLastHeld);
            const Work kept = workOver(10);
            EXPECT_EQ(world.standingOf(wall), std::optional<std::uint8_t>(0));
            EXPECT_EQ(fallen.mCopied + kept.mCopied, 0u) << "a level lowered with room to spare";
            EXPECT_EQ(world.planOf(wall).mLastHeld + 11, world.planOf(other).mLastHeld);

            world.mScene.unask(std::move(asked));
            asked = world.mScene.askMaterial(material, 21);
            const Work risen = workOver(3);
            EXPECT_EQ(world.planOf(wall).mWanted, 0u);
            EXPECT_EQ(world.planOf(wall).mLastHeld, world.planOf(other).mLastHeld);
            EXPECT_EQ(risen.mUploaded, 0u) << "texels uploaded for a level that stood";
            EXPECT_EQ(world.mFeed.getAsked().size(), 2u);

            world.mScene.unask(std::move(asked));
            asked = world.mScene.askMaterial(material, 24);
            world.frames(33);
            ASSERT_EQ(world.planOf(wall).mWanted, 3u);
            world.mDevice.setCap(sChunk);
            const Work lowered = workOver(100);
            ASSERT_EQ(world.standingOf(wall), std::optional<std::uint8_t>(1));
            EXPECT_EQ(lowered.mCopied,
                world.mResidency.getLedger().getStrideBytes(world.mResidency.getClasses(SceneSlot::world(), wall)[1]));
            EXPECT_EQ(lowered.mUploaded, 0u);

            world.mDevice.setCap(3 * sChunk);
            world.mScene.unask(std::move(asked));
            asked = world.mScene.askMaterial(material, 21);
            const Work raised = workOver(4);
            ASSERT_EQ(world.standingOf(wall), std::optional<std::uint8_t>(0));
            EXPECT_EQ(raised.mUploaded,
                world.mResidency.getLedger().getStrideBytes(world.mResidency.getClasses(SceneSlot::world(), wall)[0]));
            EXPECT_EQ(raised.mAgain, raised.mUploaded);

            world.mScene.unask(std::move(asked));
            world.mScene.drop(std::move(held));
        }

        /// **A texture between its watermarks stays where it stands, however long it waited, and what stood stays
        /// until the raise rides**: stood a level down, out of a slab a chunk long, under a cap of one, it stays there
        /// for a hundred hand-overs under a cap of two, which holds it at its want with nothing to spare: the plan a
        /// chunk under stands it where it is (`ResidencyPlan`). Under three, the raise asks every level from the one it
        /// rises to while the old slot stands on; the arrival stands the whole chain, and gives the old slot back only
        /// then.
        TEST(RtxResidencyTest, aRaiseWaitsForAChunkUnderTheCapAndKeepsWhatStoodUntilItRides)
        {
            World world(sChunk);
            const TextureIndex shown = world.texture("textures/shown.dds", 2048, HoldTier::Shown);
            const TextureIndex other = world.texture("textures/other.dds", 512, HoldTier::Shown);
            world.frames(3);
            ASSERT_EQ(world.standingOf(shown), std::optional<std::uint8_t>(1));
            const Slot stood = std::get<TextureStands>(world.residentOf(shown).mStanding).mSlot;

            world.mDevice.setCap(2 * sChunk);
            world.frames(100);
            EXPECT_EQ(world.standingOf(shown), std::optional<std::uint8_t>(1)) << "raised with no chunk to spare";

            world.mDevice.setCap(3 * sChunk);
            world.frame();
            const auto* arriving = std::get_if<TextureArriving>(&world.residentOf(shown).mStanding);
            ASSERT_NE(arriving, nullptr);
            EXPECT_EQ(arriving->mToLevel, 0u);
            EXPECT_EQ(world.mLack.mShown, MissingResidents{}) << "a raise on its way stands what is below it";
            EXPECT_FALSE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            ASSERT_TRUE(arriving->mNow.has_value());
            EXPECT_EQ(arriving->mNow->mSlot, stood);
            EXPECT_EQ(arriving->mNow->mLevel, 1u);
            EXPECT_EQ(world.mFeed.getAsked().back().mLevel, 0u);
            EXPECT_EQ(countOps<DropImage>(world.mDevice.getLastOps()), 0u) << "what stood dropped before the raise";

            // **The raise is one level step in view**, counted on the hand-over it stood on: `other` stood at its want
            // all along. **A frame's count, which another scene's hand-over behind the world's adds to and does not
            // take**: a picture's empty scene is handed over after it on every frame, and the count stands.
            const SceneSlot viewSlot = SceneSlot::view(0);
            world.mResidency.addScene(viewSlot);
            SceneIdentities viewIdentities;
            SceneDesc view{ viewIdentities };
            std::uint32_t steps = world.mResidency.getReport().mLevelSteps;
            std::uint64_t uploaded = world.mResidency.getReport().mBytesUploaded;
            std::uint64_t again = world.mResidency.getReport().mBytesUploadedAgain;
            for (std::uint32_t frame = 0; frame < 3; ++frame)
            {
                world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
                std::ignore = world.mResidency.handOver(world.handing());
                const std::uint32_t worlds = world.mResidency.getReport().mLevelSteps;
                std::ignore = world.mResidency.handOver(Residency::HandOver{
                    .mDevice = world.mDevice, .mSlot = viewSlot, .mScene = view, .mFeed = world.mFeed, .mShares = {} });
                EXPECT_EQ(world.mResidency.getReport().mLevelSteps, worlds) << "the picture's hand-over took the count";
                world.mResidency.closeFrame(world.mDevice);
                world.mFeed.nextFrame();
                steps += world.mResidency.getReport().mLevelSteps;
                uploaded += world.mResidency.getReport().mBytesUploaded;
                again += world.mResidency.getReport().mBytesUploadedAgain;
            }
            EXPECT_EQ(steps, 1u);
            EXPECT_EQ(world.standingOf(shown), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.standingOf(other), std::optional<std::uint8_t>(0));
            EXPECT_TRUE(world.mResidency.getLedger().isConsistent());

            // **Lowered for the cap and raised once more, the raise uploads a level that had stood**: the first
            // raise's bytes over, every one of them counted again, where the first raise counted none.
            EXPECT_GT(uploaded, 0u);
            EXPECT_EQ(again, 0u);
            world.mDevice.setCap(sChunk);
            world.frames(100);
            ASSERT_EQ(world.standingOf(shown), std::optional<std::uint8_t>(1));
            world.mDevice.setCap(3 * sChunk);
            const ResidencyTotals before = world.mResidency.getTotals();
            std::uint64_t uploadedOnceMore = 0;
            std::uint64_t againOnceMore = 0;
            for (std::uint32_t frame = 0; frame < 4; ++frame)
            {
                world.frame();
                uploadedOnceMore += world.mResidency.getReport().mBytesUploaded;
                againOnceMore += world.mResidency.getReport().mBytesUploadedAgain;
            }
            ASSERT_EQ(world.standingOf(shown), std::optional<std::uint8_t>(0));
            EXPECT_EQ(uploadedOnceMore, uploaded);
            EXPECT_EQ(againOnceMore, uploaded);

            // **The totals grew by those four frames' work, each added as it closed.**
            const ResidencyTotals spent = world.mResidency.getTotals().since(before);
            EXPECT_EQ(spent.mFrames, 4u);
            EXPECT_EQ(spent.mBytesUploaded, uploaded);
            EXPECT_EQ(spent.mBytesUploadedAgain, uploaded);
            EXPECT_GT(spent.mOpsIssued, 0u);
        }

        /// **An upload comes again for a level its tenant had, a coarser one too, and never for a tenant that came**:
        /// a kept 4096² stands whole in a chunk of its own while it is shown, and is dropped once nothing demands it
        /// under a cap of the one chunk the shown 512² stands in. Shown again under that cap it arrives two levels
        /// down, as a 2048² stands one down there, coarser than what it had: every byte of it again. Its row freed
        /// and taken by the same file, the same arrival is the first of a new tenant: none of it again.
        TEST(RtxResidencyTest, anUploadComesAgainForALevelItsTenantHad)
        {
            World world(3 * sChunk);
            world.texture("textures/other.dds", 512, HoldTier::Shown);
            const TextureIndex kept = world.texture("textures/kept.dds", 4096, HoldTier::Kept);
            world.mExtra.push_back(world.mScene.holdTexture(kept, HoldTier::Shown));
            const Residency::Shares wide{ .mUploadBytes = 4096 * sMiB };
            world.frames(4, wide);
            ASSERT_EQ(world.standingOf(kept), std::optional<std::uint8_t>(0));

            world.mScene.drop(std::move(world.mExtra.back()));
            world.mExtra.clear();
            world.mDevice.setCap(sChunk);
            world.frames(4, wide);
            ASSERT_EQ(world.standingOf(kept), std::nullopt);

            struct Uploads
            {
                std::uint64_t mBytes = 0;
                std::uint64_t mAgain = 0;
            };
            const auto uploadsOver = [&](const std::uint32_t frames) {
                Uploads uploads;
                for (std::uint32_t frame = 0; frame < frames; ++frame)
                {
                    world.frame(wide);
                    uploads.mBytes += world.mResidency.getReport().mBytesUploaded;
                    uploads.mAgain += world.mResidency.getReport().mBytesUploadedAgain;
                }
                return uploads;
            };
            world.mExtra.push_back(world.mScene.holdTexture(kept, HoldTier::Shown));
            const Uploads back = uploadsOver(4);
            ASSERT_EQ(world.standingOf(kept), std::optional<std::uint8_t>(2));
            EXPECT_GT(back.mBytes, 0u);
            EXPECT_EQ(back.mAgain, back.mBytes);

            world.mScene.drop(std::move(world.mExtra.back()));
            world.mExtra.clear();
            world.mScene.drop(std::move(world.mTextures.back()));
            world.mTextures.pop_back();
            ASSERT_EQ(world.texture("textures/kept.dds", 4096, HoldTier::Shown), kept) << "the row freed, taken again";
            const Uploads anew = uploadsOver(4);
            ASSERT_EQ(world.standingOf(kept), std::optional<std::uint8_t>(2));
            EXPECT_EQ(anew.mBytes, back.mBytes);
            EXPECT_EQ(anew.mAgain, 0u);
        }

        /// **At a full arena a bake stands once a lowering's slot retires, the bake planned as one with its source**: a
        /// shown BC3 2048² stands in the cap's one chunk, a slab a chunk long. Its sprite's light bake, RGBA8 at the
        /// source's level, and a BC3 512² are taken beside it. At level 1 the source's 1024² chain takes a slab of
        /// 16 MiB (1 MiB × 4/3 a slot) but the bake's, four times the bytes, one a chunk long, two chunks; at
        /// level 2 the bake's takes the 16 MiB and the source's 4, one chunk with the 512²'s at its want. The
        /// arena holds that chunk's worth already, of the wrong slab, so the lowering stands in the transit chunk; the
        /// first chunk goes back once its slot retires, and the bake and the 512² stand: nothing is refused for good,
        /// and the cap is passed by the transit chunk alone.
        TEST(RtxResidencyTest, aBakeAtAFullArenaStandsOnceALoweringsSlotRetires)
        {
            World world(sChunk);
            const TextureIndex file = world.texture("textures/tx_fire.dds", 2048, HoldTier::Shown);
            world.frames(3);
            ASSERT_EQ(world.standingOf(file), std::optional<std::uint8_t>(0));

            const TextureIndex bake = world.mScene.textures().addSpriteLight(file);
            ASSERT_NE(bake, sNoRow);
            world.mExtra.push_back(world.mScene.holdTexture(bake, HoldTier::Shown));
            const TextureIndex other = world.texture("textures/other.dds", 512, HoldTier::Shown);
            for (std::uint32_t at = 0; at < 16; ++at)
            {
                world.frame();
                EXPECT_LE(world.mDevice.getBlocksHeld(), 2u) << "past the transit chunk at frame " << at;
            }

            EXPECT_EQ(world.standingOf(file), std::optional<std::uint8_t>(2));
            EXPECT_EQ(world.standingOf(bake), std::optional<std::uint8_t>(2));
            EXPECT_EQ(world.standingOf(other), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.mResidency.getReport().mStarvedTextures, 0u);
            EXPECT_EQ(world.mDevice.getBlocksHeld(), 1u);
            EXPECT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            EXPECT_TRUE(world.mResidency.getLedger().isConsistent());
        }

        /// **A block of a texture's own goes back once the plan gives its class no slot and the arena holds past the
        /// cap**: a hidden 4096² stands whole in a block of its own, 22 MiB, beside a shown 512² in a chunk, under a
        /// wide cap. Under a cap of the chunk and six mebibytes the 4096² is lowered two levels, the first whose slab
        /// shares the chunk the plan already stands in, and its block, emptied, is given back though no chunk is
        /// spare: it waited for one, which a plan at its cap never has.
        TEST(RtxResidencyTest, aBlockOfATexturesOwnGoesBackPastTheCap)
        {
            World world(1024 * sMiB);
            const TextureIndex wide = world.texture("textures/wide.dds", 4096, HoldTier::Hidden);
            world.texture("textures/other.dds", 512, HoldTier::Shown);
            world.frames(3, Residency::Shares::whole());
            ASSERT_EQ(world.standingOf(wide), std::optional<std::uint8_t>(0));
            ASSERT_TRUE(world.mResidency.getLedger().isLarge(world.mResidency.getClasses(SceneSlot::world(), wide)[0]));
            ASSERT_EQ(world.mDevice.getBlocksHeld(), 2u);

            world.mDevice.setCap(sChunk + 6 * sMiB);
            world.frames(6, Residency::Shares::whole());
            EXPECT_EQ(world.standingOf(wide), std::optional<std::uint8_t>(2));
            EXPECT_EQ(world.mDevice.getBlocksHeld(), 1u) << "the emptied block held beside the chunk";
            EXPECT_EQ(world.mResidency.getLedger().count().mBytesHeld, sChunk);
        }

        /// **A refused block holds the plan to what the arena held, and the device is asked again after a wait that
        /// doubles, one block a wait**: a 512² stands in the arena's one chunk under a cap of four, and a 2048² is
        /// taken, whose slab is a chunk long, a second chunk. That chunk is refused: the frame after, the plan runs
        /// under the chunk the arena holds and gives the 2048² a level down, a slab of 16 MiB, and the close asks
        /// nothing. The frame after that the cap is the device's again and one chunk is asked; refused again, the wait
        /// is two frames, in which the 2048² stands a level down and nothing is asked. Then one is asked, arrives, and
        /// the 2048² stands whole.
        TEST(RtxResidencyTest, aRefusedBlockHoldsThePlanToWhatTheArenaHeld)
        {
            World world(4 * sChunk);
            world.texture("textures/first.dds", 512, HoldTier::Shown);
            world.frames(3);
            ASSERT_EQ(world.mDevice.getBlocksAsked(), 1u);
            const TextureIndex wide = world.texture("textures/wide.dds", 2048, HoldTier::Shown);
            const auto cap = [&] { return world.mResidency.getReport().mCapBytes; };

            world.mDevice.refuseNextBlock();
            world.frame();
            EXPECT_EQ(world.mDevice.getBlocksAsked(), 2u);
            EXPECT_EQ(world.planOf(wide).mPlanned, std::optional<std::uint8_t>(0));

            world.frame();
            EXPECT_EQ(world.mResidency.getReport().mBlocksRefused, 1u);
            EXPECT_EQ(cap(), sChunk) << "the plan ran under more than the arena held at the refusal";
            EXPECT_EQ(world.planOf(wide).mPlanned, std::optional<std::uint8_t>(1));
            EXPECT_EQ(world.mDevice.getBlocksAsked(), 2u) << "a block asked while the refusal waits";

            world.mDevice.refuseNextBlock();
            world.frame();
            EXPECT_EQ(cap(), 4 * sChunk) << "the wait over, the device's cap again";
            EXPECT_EQ(world.mDevice.getBlocksAsked(), 3u) << "one block asked once the wait is over";

            for (std::uint32_t frame = 0; frame < 2; ++frame)
            {
                world.frame();
                EXPECT_EQ(cap(), sChunk) << "refused again, frame " << frame;
                EXPECT_EQ(world.mDevice.getBlocksAsked(), 3u) << "a wait of two frames, frame " << frame;
            }
            EXPECT_EQ(world.standingOf(wide), std::optional<std::uint8_t>(1));

            world.frame();
            EXPECT_EQ(cap(), 4 * sChunk);
            EXPECT_EQ(world.mDevice.getBlocksAsked(), 4u);
            world.frames(2);
            EXPECT_EQ(world.standingOf(wide), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.mDevice.getBlocksHeld(), 2u);
            EXPECT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
        }

        /// **A block that arrives frames late is asked once and waited for**: a card's thread answers when it has
        /// made the block. Asked at the first close and answered at the fourth opening, the texture's texels wait
        /// arrived for two frames, counted as waiting for room, with no second block asked; it stands on the fourth.
        TEST(RtxResidencyTest, aBlockThatArrivesFramesLateIsAskedOnce)
        {
            World world(4 * sChunk);
            world.mDevice.answerBlocksAfter(3);
            const TextureIndex texture = world.texture("textures/late.dds", 512, HoldTier::Near);
            world.frame();
            for (std::uint32_t frame = 0; frame < 2; ++frame)
            {
                world.frame();
                EXPECT_EQ(world.standingOf(texture), std::nullopt) << "frame " << frame;
                EXPECT_EQ(world.mLack.mShown, (MissingResidents{ .mArrived = 1 }));
                EXPECT_EQ(world.mDevice.getBlocksAsked(), 1u) << "a block asked again while one is on its way";
            }
            world.frame();
            EXPECT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.mDevice.getBlocksAsked(), 1u);
        }

        /// **Texels made in another shape than planned stand as they are, and a shape the device holds none of fails
        /// the texture**: a 512² BC3 chain the feed answers widened to RGBA8, four times the bytes, a class of
        /// sixteen pieces a slab where the file's own took four. The resident takes the shape made, its levels are
        /// priced again, and it stands in a slot of the class that holds what arrived. Another answered in a format the
        /// device takes none of is failed, standing nothing.
        TEST(RtxResidencyTest, texelsMadeInAnotherShapeStandAsTheyAre)
        {
            World world(8 * sChunk);
            const TextureIndex widened = world.texture("textures/widened.dds", 512, HoldTier::Shown);
            const TextureIndex strange = world.texture("textures/strange.dds", 512, HoldTier::Shown);
            world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
            std::ignore = world.mResidency.handOver(world.handing());
            world.mResidency.closeFrame(world.mDevice);
            const SlotLedger& ledger = world.mResidency.getLedger();
            const ClassIndex asked = world.mResidency.getClasses(SceneSlot::world(), widened)[0];
            ASSERT_EQ(ledger.getSlabPieces(asked), 4u);

            ImageShape wider = world.residentOf(widened).mShape;
            wider.mFormat = TextureFormat::Rgba8Unorm;
            world.mFeed.answerShape(widened, wider);
            ImageShape unnamed = world.residentOf(strange).mShape;
            unnamed.mFormat = TextureFormat::Unnamed;
            world.mFeed.answerShape(strange, unnamed);
            world.mFeed.nextFrame();
            world.frames(3);

            EXPECT_EQ(world.residentOf(widened).mShape, wider);
            const auto* stands = std::get_if<TextureStands>(&world.residentOf(widened).mStanding);
            ASSERT_NE(stands, nullptr);
            EXPECT_EQ(stands->mLevel, 0u);
            const ClassIndex stood = ledger.getClassOf(stands->mSlot);
            EXPECT_EQ(stood, world.mResidency.getClasses(SceneSlot::world(), widened)[0]);
            EXPECT_EQ(ledger.getSlabPieces(stood), 16u) << "the slot of the shape asked, a quarter of what arrived";

            EXPECT_TRUE(std::holds_alternative<StandingFailed>(world.residentOf(strange).mStanding));
            EXPECT_EQ(world.planOf(strange).mKind, PlanRowKind::Failed);
            EXPECT_EQ(world.planOf(strange).mPlanned, std::nullopt);
        }

        /// **A bake holds its source at its own tier**: a file the walk only remembers, at the cache's tier, and a
        /// light bake of it held shown. The source is planned as shown and both stand, where a source nothing demanded
        /// was left out of the plan and its bake with it, standing nothing and counted nowhere.
        TEST(RtxResidencyTest, aBakeHoldsItsSourceAtItsOwnTier)
        {
            World world(3 * sChunk);
            const TextureIndex file = world.texture("textures/tx_fire.dds", 256, HoldTier::Kept);
            const TextureIndex bake = world.mScene.textures().addSpriteLight(file);
            ASSERT_NE(bake, sNoRow);
            world.mExtra.push_back(world.mScene.holdTexture(bake, HoldTier::Shown));
            world.frames(4);

            EXPECT_EQ(world.planOf(file).mTier, HoldTier::Shown);
            EXPECT_EQ(world.standingOf(file), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.standingOf(bake), std::optional<std::uint8_t>(0));
        }

        /// **A composite stands once its layers stand, and holds them at its own tier while it waits**: a chunk of two
        /// layers, held hidden, and its composite held shown. While it waits its layers are shown, asked of the feed,
        /// the composite not yet asked; the hand-over their texels land on stands them first and the composite after
        /// them, reading both layers' slots; made, its layers go back to hidden.
        TEST(RtxResidencyTest, aCompositeStandsOnceItsLayersStand)
        {
            World world(1024 * sMiB);
            const TextureIndex under = world.texture("textures/under.dds", 256, HoldTier::Hidden);
            const TextureIndex over = world.texture("textures/over.dds", 256, HoldTier::Hidden);
            constexpr std::array<float, 4> sWeights{ 1.0f, 0.0f, 0.0f, 1.0f };
            const std::array layers{ Testing::layerOf(under),
                Testing::layerOf(over, world.mScene.materials().addMask(sWeights), 2, 2) };
            Material chunk;
            chunk.mKind = MaterialKind::Terrain;
            chunk.mFlatten = GroundFlattening::Every;
            chunk.mLayers = world.mScene.materials().addLayers(layers);
            const MaterialIndex material = world.mScene.addMaterial(chunk);
            const TextureIndex ground = world.mScene.textures().addGround(material, GroundMap::Albedo);
            ASSERT_NE(ground, sNoRow);
            world.mExtra.push_back(world.mScene.holdTexture(ground, HoldTier::Shown));

            world.frame();
            EXPECT_EQ(countOps<StandImage>(world.mDevice.getLastOps()), 0u) << "the layers' texels asked";
            EXPECT_EQ(world.planOf(under).mTier, HoldTier::Shown) << "a waiting composite's layer at its tier";
            EXPECT_EQ(world.planOf(over).mTier, HoldTier::Shown);
            EXPECT_EQ(world.mLack.mShown, (MissingResidents{ .mAsked = 2, .mUnaskedComposites = 1 }))
                << "the layers on their way, the composite not yet asked";

            world.frame();
            EXPECT_EQ(world.standingOf(under), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.standingOf(over), std::optional<std::uint8_t>(0));
            ASSERT_EQ(world.standingOf(ground), std::optional<std::uint8_t>(0)) << "made in the layers' hand-over";
            const std::span<const ResidencyOp> ops = world.mDevice.getLastOps();
            ASSERT_EQ(countOps<StandImage>(ops), 3u);
            const auto& baked = std::get<StandImage>(ops[2]);
            EXPECT_EQ(baked.mTexture, ground) << "after the layers it is made of";
            ASSERT_NE(baked.mTexels, nullptr);
            EXPECT_EQ(baked.mTexels->mSource, TextureSource::GroundComposite);
            EXPECT_EQ(std::vector<TextureIndex>(baked.mTexels->mReads.begin(), baked.mTexels->mReads.end()),
                (std::vector<TextureIndex>{ under, over }));

            world.frame();
            EXPECT_EQ(world.planOf(under).mTier, HoldTier::Hidden) << "a made composite's layer back at its own";
        }

        /// **What fits nowhere is starved and named**: under a cap of nought every shown texture's floor is starved,
        /// the report counts both, and nothing stands.
        TEST(RtxResidencyTest, aFloorThatFitsNowhereIsStarvedAndNamed)
        {
            World world(0);
            const TextureIndex one = world.texture("textures/one.dds", 512, HoldTier::Shown);
            const TextureIndex two = world.texture("textures/two.dds", 128, HoldTier::Shown);
            world.frames(2);
            EXPECT_EQ(world.mResidency.getReport().mStarvedTextures, 2u);
            EXPECT_EQ(world.planOf(one).mPlanned, std::nullopt);
            EXPECT_EQ(world.standingOf(two), std::nullopt);
            EXPECT_EQ(world.mDevice.getBlocksHeld(), 0u);
        }

        /// **A completion for a tenant that left is dropped**: a texture's texels asked, its slot given back and taken
        /// by another file before they arrive. The arrival names the old generation and stands nothing; the new tenant
        /// asks for its own and stands from them.
        TEST(RtxResidencyTest, aCompletionForAnotherTenantIsDropped)
        {
            World world(1024 * sMiB);
            const TextureIndex first = world.texture("textures/first.dds", 512, HoldTier::Shown);
            world.frame();
            ASSERT_EQ(world.mFeed.getAsked().size(), 1u);
            const std::uint32_t generation = world.residentOf(first).mGeneration;

            world.mScene.drop(std::move(world.mTextures.back()));
            world.mTextures.pop_back();
            const TextureIndex second = world.texture("textures/second.dds", 256, HoldTier::Shown);
            ASSERT_EQ(second, first) << "the slot taken again";
            world.frame();
            EXPECT_EQ(world.residentOf(second).mGeneration, generation + 1);
            EXPECT_EQ(countOps<StandImage>(world.mDevice.getLastOps()), 0u) << "the old tenant's texels stood";
            ASSERT_EQ(world.mFeed.getAsked().size(), 2u);
            EXPECT_EQ(world.mFeed.getAsked()[1].mGeneration, generation + 1);

            world.frame();
            EXPECT_EQ(world.standingOf(second), std::optional<std::uint8_t>(0));
            const auto& stood = std::get<StandImage>(world.mDevice.getLastOps()[0]);
            EXPECT_EQ(stood.mGeneration, generation + 1) << "the tenant that came";
        }

        /// **What is hidden is no part of what a frame shows the world without, nor of what sharpens in view**: a
        /// hidden quad's mesh with no room until its chunk comes is no mesh missing, of none for room, and is built the
        /// frame after all the same. And a 2048² lowered a level under a cap of one chunk, beside a shown 512², rises
        /// under three: one level step where it is shown, and none where it is hidden.
        TEST(RtxResidencyTest, whatIsHiddenIsNeitherMissingNorSharpenedInView)
        {
            World meshes(1024 * sMiB);
            const MeshIndex mesh = Testing::addQuadMesh(meshes.mScene);
            meshes.mMeshes.push_back(meshes.mScene.holdMesh(mesh, HoldTier::Hidden));
            meshes.frame();
            EXPECT_EQ(meshes.mLack.mShown, MissingResidents{});
            meshes.frame();
            EXPECT_EQ(countOps<BuildStructure>(meshes.mDevice.getLastOps()), 1u);

            for (const HoldTier tier : { HoldTier::Shown, HoldTier::Hidden })
            {
                SCOPED_TRACE(static_cast<std::uint32_t>(tier));
                World world(sChunk);
                const TextureIndex wide = world.texture("textures/wide.dds", 2048, tier);
                world.texture("textures/other.dds", 512, HoldTier::Shown);
                world.frames(3);
                ASSERT_EQ(world.standingOf(wide), std::optional<std::uint8_t>(1));

                world.mDevice.setCap(3 * sChunk);
                std::uint32_t steps = 0;
                for (std::uint32_t frame = 0; frame < 4; ++frame)
                {
                    world.frame();
                    steps += world.mResidency.getReport().mLevelSteps;
                }
                ASSERT_EQ(world.standingOf(wide), std::optional<std::uint8_t>(0));
                EXPECT_EQ(steps, tier == HoldTier::Shown ? 1u : 0u);
            }
        }

        /// **A structure is built loose, then copied tight once the device answers its size**; one that refits is kept
        /// as built. A near quad's mesh: its build on the second frame, the chunk asked on the first, where it is a
        /// near mesh missing; the device's answer the frame after, and its tight copy then, the loose slot given back.
        TEST(RtxResidencyTest, aStructureIsBuiltLooseThenCopiedTight)
        {
            World world(1024 * sMiB);
            const MeshIndex mesh = Testing::addQuadMesh(world.mScene);
            world.mMeshes.push_back(world.mScene.holdMesh(mesh, HoldTier::Near));
            world.frame();
            EXPECT_EQ(world.mLack.mShown, (MissingResidents{ .mMeshes = 1, .mMeshesForRoom = 1 }))
                << "no room for it until the chunk asked comes";
            EXPECT_EQ(world.mLack.mNear, (MissingResidents{ .mMeshes = 1 })) << "the room's count the whole's alone";
            world.frame();
            EXPECT_EQ(world.mLack.mNear, MissingResidents{}) << "built on its second frame";
            ASSERT_EQ(countOps<BuildStructure>(world.mDevice.getLastOps()), 1u);
            const auto& build = std::get<BuildStructure>(world.mDevice.getLastOps()[0]);
            EXPECT_EQ(build.mMesh, mesh);
            EXPECT_EQ(build.mBytes, 512u) << "two triangles at 64 bytes and a unit, rounded";
            EXPECT_TRUE(std::holds_alternative<StructureLoose>(
                world.mResidency.getStructure(SceneSlot::world(), mesh).mStanding));

            world.frame();
            const StructureResident& structure = world.mResidency.getStructure(SceneSlot::world(), mesh);
            EXPECT_TRUE(std::holds_alternative<StructureTight>(structure.mStanding));
            EXPECT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
        }

        /// **A structure a drain moves is copied tight a hand-over later, never in the one that moves it**: no
        /// operation of a hand-over gives back a slot the hand-over reserved (`Residency::ensureRoom`), where the tight
        /// copy read the clone's slot and left it before it was live.
        ///
        /// Nine meshes of 2000 triangles, each built loose at 128512 bytes, a stride of 128 KiB and eight to a slab
        /// of one piece: eight in one slab and the ninth in a second. With tight copies withheld but for seven, the
        /// first seven leave for a slab of their tight class, 64 KiB, and the eighth and the ninth stand loose, each
        /// alone in its slab, their tight sizes answered. The chunk's other sixty-one pieces are filled: three slabs
        /// of 1024² chains at sixteen pieces, eleven to a slab, three of 512² chains at four, and one 256² chain's.
        /// A 128² chain then wants a piece where none is free, and the drain takes one of the two loose slabs, the
        /// fewest bytes that fit elsewhere. The next hand-over, tight copies allowed, clones that slab's structure
        /// into the other's and copies the other tight; the one after copies the moved one tight, from the slot its
        /// clone was given.
        TEST(RtxResidencyTest, aStructureADrainMovesIsCopiedTightAHandOverLater)
        {
            World world(sChunk);
            const SlotLedger& ledger = world.mResidency.getLedger();
            std::vector<osg::Vec3f> positions(2002);
            std::vector<std::uint32_t> indices;
            for (std::uint32_t at = 0; at < 2000; ++at)
                indices.insert(indices.end(), { at, at + 1, at + 2 });
            std::vector<MeshIndex> meshes;
            for (std::uint32_t mesh = 0; mesh < 9; ++mesh)
            {
                // One geometry is one mesh, so each stands at a height of its own.
                for (std::size_t at = 0; at < positions.size(); ++at)
                    positions[at]
                        = osg::Vec3f(static_cast<float>(at), static_cast<float>(at % 2), static_cast<float>(mesh));
                meshes.push_back(
                    Testing::addMesh(world.mScene, MeshArrays{ .mPositions = positions, .mIndices = indices }));
                world.mMeshes.push_back(world.mScene.holdMesh(meshes.back(), HoldTier::Near));
            }
            const auto looseOf = [&](const MeshIndex mesh) {
                return std::get_if<StructureLoose>(&world.mResidency.getStructure(SceneSlot::world(), mesh).mStanding);
            };

            Residency::Shares withheld;
            withheld.mTightCopies = 0;
            world.frames(3, withheld);
            for (const MeshIndex mesh : meshes)
            {
                ASSERT_NE(looseOf(mesh), nullptr);
                ASSERT_EQ(looseOf(mesh)->mTightBytes, std::optional<std::uint64_t>(64256));
            }
            Residency::Shares seven;
            seven.mTightCopies = 7;
            world.frame(seven);
            world.frames(3, withheld);
            ASSERT_NE(looseOf(meshes[7]), nullptr);
            ASSERT_NE(looseOf(meshes[8]), nullptr);
            ASSERT_NE(looseOf(meshes[7])->mSlot.mSlab, looseOf(meshes[8])->mSlot.mSlab);
            ASSERT_EQ(ledger.count().mPiecesFree, 61u) << "the two loose slabs and the tight one";

            for (std::uint32_t at = 0; at < 23; ++at)
                world.texture("textures/large" + std::to_string(at) + ".dds", 1024, HoldTier::Shown);
            for (std::uint32_t at = 0; at < 23; ++at)
                world.texture("textures/middling" + std::to_string(at) + ".dds", 512, HoldTier::Shown);
            world.texture("textures/small.dds", 256, HoldTier::Shown);
            world.frames(12, withheld);
            ASSERT_EQ(ledger.count().mPiecesFree, 0u);
            ASSERT_EQ(ledger.count().mSlabsDraining, 0u);

            const TextureIndex wanted = world.texture("textures/smaller.dds", 128, HoldTier::Shown);
            world.frames(2, withheld);
            ASSERT_EQ(ledger.count().mSlabsDraining, 1u);
            const std::optional<Slot> moving = ledger.nextToMove();
            ASSERT_TRUE(moving.has_value());
            const MeshIndex moved = *moving == looseOf(meshes[7])->mSlot ? meshes[7] : meshes[8];
            const MeshIndex stayed = moved == meshes[7] ? meshes[8] : meshes[7];
            ASSERT_EQ(*moving, looseOf(moved)->mSlot) << "the drain took a slab of neither loose structure";
            const Slot stood = looseOf(stayed)->mSlot;

            const auto copied = [&] {
                std::vector<CopyStructure> copies;
                for (const ResidencyOp& op : world.mDevice.getLastOps())
                    if (const auto* copy = std::get_if<CopyStructure>(&op))
                        copies.push_back(*copy);
                return copies;
            };
            world.frame();
            const std::vector<CopyStructure> first = copied();
            ASSERT_EQ(first.size(), 2u) << "the clone, and the tight copy of the one that stayed";
            EXPECT_EQ(first[0].mMesh, moved);
            EXPECT_EQ(first[0].mKind, StructureCopy::Clone);
            EXPECT_EQ(first[0].mFrom, *moving);
            EXPECT_EQ(first[0].mTo.mSlot.mSlab, stood.mSlab) << "into the other loose slab's free slots";
            EXPECT_EQ(first[1].mMesh, stayed);
            EXPECT_EQ(first[1].mKind, StructureCopy::Compact);
            EXPECT_EQ(first[1].mFrom, stood);
            ASSERT_NE(looseOf(moved), nullptr) << "made tight in the hand-over that moved it";
            EXPECT_EQ(looseOf(moved)->mSlot, first[0].mTo.mSlot);
            EXPECT_EQ(looseOf(moved)->mTightBytes, std::optional<std::uint64_t>(64256));
            EXPECT_TRUE(ledger.isConsistent());

            world.frame();
            const std::vector<CopyStructure> second = copied();
            ASSERT_EQ(second.size(), 1u);
            EXPECT_EQ(second[0].mMesh, moved);
            EXPECT_EQ(second[0].mKind, StructureCopy::Compact);
            EXPECT_EQ(second[0].mFrom, first[0].mTo.mSlot);
            for (const MeshIndex mesh : { moved, stayed })
                EXPECT_TRUE(std::holds_alternative<StructureTight>(
                    world.mResidency.getStructure(SceneSlot::world(), mesh).mStanding));
            EXPECT_TRUE(ledger.isConsistent());

            // The drained piece comes free at its collect, and what wanted it stands in it.
            world.frames(6);
            EXPECT_EQ(world.standingOf(wanted), std::optional<std::uint8_t>(0));
            EXPECT_EQ(ledger.count().mSlabsDraining, 0u);
            EXPECT_TRUE(ledger.isConsistent());
        }

        /// **A drain moves each of its slots once, and no slab drains beside one that waits for its collect**: a chunk
        /// filled with 512² chains, all but two of each slab's dropped, and 300 256² chains taken, eleven to a slab of
        /// one piece, twenty-eight pieces' worth where none is free: seven of the 512²s' slabs of four drain, each
        /// moving its two in one hand-over into another's free slots, each slot once, and every 256² stands.
        TEST(RtxResidencyTest, aDrainMovesEachOfItsSlotsOnce)
        {
            World world(sChunk);
            for (std::uint32_t at = 0; at < 176; ++at)
                world.texture("textures/fill" + std::to_string(at) + ".dds", 512, HoldTier::Shown);
            world.frames(12);
            const SlotLedger& ledger = world.mResidency.getLedger();

            std::vector<std::uint32_t> keptIn;
            for (std::size_t at = world.mTextures.size(); at-- > 0;)
            {
                const auto* stands = std::get_if<TextureStands>(&world.residentOf(world.mTextures[at].get()).mStanding);
                ASSERT_NE(stands, nullptr);
                const auto slab = static_cast<std::size_t>(stands->mSlot.mSlab.at());
                keptIn.resize(std::max(keptIn.size(), slab + 1), 0);
                if (keptIn[slab] < 2)
                {
                    ++keptIn[slab];
                    continue;
                }
                world.mScene.drop(std::move(world.mTextures[at]));
                world.mTextures.erase(world.mTextures.begin() + static_cast<std::ptrdiff_t>(at));
            }
            world.frames(4);
            ASSERT_EQ(world.mTextures.size(), 32u) << "two in each of the chunk's sixteen slabs";
            ASSERT_EQ(ledger.count().mPiecesFree, 0u);

            for (std::uint32_t at = 0; at < 300; ++at)
                world.texture("textures/small" + std::to_string(at) + ".dds", 256, HoldTier::Shown);
            std::uint32_t frames = 0;
            std::uint32_t moved = 0;
            std::uint32_t mostInOne = 0;
            do
            {
                ASSERT_LT(++frames, 200u) << "what is planned never stood";
                world.frame();
                std::uint32_t moves = 0;
                for (const ResidencyOp& op : world.mDevice.getLastOps())
                    if (const auto* stand = std::get_if<StandImage>(&op);
                        stand != nullptr && stand->mFrom.has_value() && stand->mTexels == nullptr)
                        ++moves;
                moved += moves;
                mostInOne = std::max(mostInOne, moves);
                ASSERT_TRUE(ledger.isConsistent()) << "frame " << frames;
            } while (!world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            // Seven slabs drained, two slots each, and a drain's two moved in one hand-over: the second move was once
            // issued again from the slot the first had left, a slot the device was handed back twice. Nine drained
            // where a slab whose two had moved named nothing to move, and the hand-over before its collect marked
            // another.
            EXPECT_EQ(moved, 14u);
            EXPECT_EQ(mostInOne, 2u);
            EXPECT_EQ(world.mResidency.getReport().mStarvedTextures, 0u);
            for (std::size_t at = 32; at < world.mTextures.size(); ++at)
                EXPECT_EQ(world.standingOf(world.mTextures[at].get()), std::optional<std::uint8_t>(0));
        }

        /// **A drain takes a slab whoever owns its slots, and a scene is handed over while it holds room up**: a view's
        /// scene fills a chunk's sixteen slabs with 512² chains and gives back all but two of each slab's; the world
        /// then takes three hundred 256² chains, whose class has no slab, under a cap of a chunk and a half. The view's
        /// thirty-two fit three slabs of four pieces, and the world's three hundred fit twenty-eight slabs of one,
        /// eleven a slab: one chunk holds both.
        /// A drain picks a slab of the view's and the view holds room up; handed over in the frames it does, as
        /// whoever holds it owes, its slots move in the frame the drain began, and everything stands
        /// in the one chunk with no other asked. **Handed over by nobody, the wait ends at its bound**: the view's
        /// slot is left unmoved for `sSceneWaitsMost` frames past the first and one more, the drain is given up and
        /// no other takes a slab of the view's, and the world's chains stand in a chunk past the plan's.
        TEST(RtxResidencyTest, aDrainTakesAnotherScenesSlabAndTheSceneIsHandedOverWhileItHoldsRoom)
        {
            for (const bool handed : { true, false })
            {
                SCOPED_TRACE(handed ? "the view handed over" : "the view handed over by nobody");
                World world(2 * sChunk);
                const SceneSlot viewSlot = SceneSlot::view(0);
                world.mResidency.addScene(viewSlot);
                SceneIdentities viewIdentities;
                SceneDesc view{ viewIdentities };
                std::vector<osg::ref_ptr<osg::Image>> images;
                std::vector<TextureHold> holds;
                const auto handView = [&] {
                    std::ignore = world.mResidency.handOver(Residency::HandOver{
                        .mDevice = world.mDevice, .mSlot = viewSlot, .mScene = view, .mFeed = world.mFeed });
                };
                const auto viewFrame = [&] {
                    world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
                    handView();
                    world.mResidency.closeFrame(world.mDevice);
                    world.mFeed.nextFrame();
                };
                images.reserve(176);
                holds.reserve(176);
                for (std::uint32_t at = 0; at < 176; ++at)
                {
                    const std::string name = "textures/view" + std::to_string(at) + ".dds";
                    images.push_back(chainOf(name, 512));
                    holds.push_back(
                        view.takeTexture(HoldTier::Shown, VFS::Path::NormalizedView(name.c_str()), *images.back()));
                }
                for (std::uint32_t frame = 0; frame < 16; ++frame)
                    viewFrame();
                std::vector<std::uint32_t> keptIn;
                for (std::size_t at = holds.size(); at-- > 0;)
                {
                    const auto* stands
                        = std::get_if<TextureStands>(&world.mResidency.getTexture(viewSlot, holds[at].get()).mStanding);
                    if (stands == nullptr)
                        continue;
                    const auto slab = static_cast<std::size_t>(stands->mSlot.mSlab.at());
                    keptIn.resize(std::max(keptIn.size(), slab + 1), 0);
                    if (keptIn[slab] < 2)
                    {
                        ++keptIn[slab];
                        continue;
                    }
                    view.drop(std::move(holds[at]));
                    holds.erase(holds.begin() + static_cast<std::ptrdiff_t>(at));
                }
                for (std::uint32_t frame = 0; frame < 4; ++frame)
                    viewFrame();
                ASSERT_EQ(holds.size(), 32u);
                ASSERT_EQ(world.mDevice.getBlocksHeld(), 1u);
                ASSERT_FALSE(world.mResidency.holdsRoom(viewSlot));
                world.mDevice.setCap(sChunk + sChunk / 2);

                for (std::uint32_t at = 0; at < 300; ++at)
                    world.texture("textures/small" + std::to_string(at) + ".dds", 256, HoldTier::Shown);
                std::uint32_t frames = 0;
                std::uint32_t waited = 0;
                std::uint32_t viewHanded = 0;
                do
                {
                    ASSERT_LT(++frames, 200u) << "the world's chains never stood";
                    world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
                    std::ignore = world.mResidency.handOver(world.handing());
                    waited += world.mResidency.getReport().mDrainWaitsOnScene ? 1u : 0u;
                    if (handed && world.mResidency.holdsRoom(viewSlot))
                    {
                        handView();
                        ++viewHanded;
                    }
                    world.mResidency.closeFrame(world.mDevice);
                    world.mFeed.nextFrame();
                } while (!world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));

                for (const TextureHold& small : world.mTextures)
                    EXPECT_TRUE(world.standingOf(small.get()).has_value());
                if (handed)
                {
                    EXPECT_GT(viewHanded, 0u) << "no drain took a slab of the view's";
                    EXPECT_EQ(waited, 0u) << "the world's hand-over met a slot the view had a frame to move";
                    EXPECT_FALSE(world.mResidency.holdsRoom(viewSlot));
                    EXPECT_EQ(world.mDevice.getBlocksAsked(), 1u) << "a chunk asked beside a drain on its way";
                    EXPECT_EQ(world.mDevice.getBlocksHeld(), 1u);
                }
                else
                {
                    // The frame the wait began on and one for each of the bound's eight after it, then the one past.
                    EXPECT_EQ(waited, Residency::sSceneWaitsMost + 2) << "a drain took the view's slab again";
                    EXPECT_EQ(world.mDevice.getBlocksHeld(), 2u) << "the chunk past the plan's";
                }
                EXPECT_TRUE(world.mResidency.getLedger().isConsistent());

                for (TextureHold& hold : holds)
                    view.drop(std::move(hold));
                world.mResidency.forgetScene(viewSlot, world.mFeed, world.mDevice);
            }
        }

        /// **A scene holds room up while it stands what the plan lowers**: a view's hidden BC3 2048² stands in a chunk
        /// of its class beside the world's shown 1024² in a chunk of its own, two chunks under a wide cap. Under a cap
        /// of one the plan stands the view's a level down, 1024², in the world's chunk. The world's hand-overs lower
        /// nothing of the view's, which holds room up for as long; handed over, it is lowered, holds none, and its
        /// chunk goes back.
        TEST(RtxResidencyTest, aSceneHoldsRoomWhileItStandsWhatThePlanLowers)
        {
            World world(64 * sChunk);
            const SceneSlot viewSlot = SceneSlot::view(0);
            world.mResidency.addScene(viewSlot);
            SceneIdentities viewIdentities;
            SceneDesc view{ viewIdentities };
            const osg::ref_ptr<osg::Image> image = chainOf("textures/view.dds", 2048);
            TextureHold hold
                = view.takeTexture(HoldTier::Hidden, VFS::Path::NormalizedView("textures/view.dds"), *image);
            const auto frame = [&](const bool handView) {
                world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
                std::ignore = world.mResidency.handOver(world.handing(Residency::Shares::whole()));
                if (handView)
                    std::ignore = world.mResidency.handOver(Residency::HandOver{ .mDevice = world.mDevice,
                        .mSlot = viewSlot,
                        .mScene = view,
                        .mFeed = world.mFeed,
                        .mShares = Residency::Shares::whole() });
                world.mResidency.closeFrame(world.mDevice);
                world.mFeed.nextFrame();
            };
            world.texture("textures/world.dds", 1024, HoldTier::Shown);
            for (std::uint32_t at = 0; at < 4; ++at)
                frame(true);
            const auto standing = [&] { return world.mResidency.getTexturePlan(viewSlot, hold.get()).mStanding; };
            ASSERT_EQ(standing(), std::optional<std::uint8_t>(0));
            ASSERT_EQ(world.mDevice.getBlocksHeld(), 2u);
            ASSERT_FALSE(world.mResidency.holdsRoom(viewSlot));

            world.mDevice.setCap(sChunk);
            for (std::uint32_t at = 0; at < 8; ++at)
            {
                frame(false);
                EXPECT_TRUE(world.mResidency.holdsRoom(viewSlot)) << "frame " << at;
                EXPECT_EQ(standing(), std::optional<std::uint8_t>(0)) << "lowered by a hand-over of another scene";
            }
            for (std::uint32_t at = 0; at < 4; ++at)
                frame(world.mResidency.holdsRoom(viewSlot));
            EXPECT_EQ(standing(), std::optional<std::uint8_t>(1));
            EXPECT_FALSE(world.mResidency.holdsRoom(viewSlot));
            EXPECT_EQ(world.mDevice.getBlocksHeld(), 1u);
            EXPECT_TRUE(world.mResidency.getLedger().isConsistent());

            view.drop(std::move(hold));
            world.mResidency.forgetScene(viewSlot, world.mFeed, world.mDevice);
        }

        /// **A lack and a settled scene are one scene's**: the world and a view of one shown texture each, both asked
        /// of the feed on the first frame, each hand-over lacking its own. On the second, both have come and the world
        /// alone is handed over: its texture stands, it lacks nothing and is settled, though the view's texture has
        /// come and stands nothing. Handed over, the view stands it and is settled too.
        TEST(RtxResidencyTest, aLackIsOfTheSceneHandedOver)
        {
            World world(1024 * sMiB);
            const SceneSlot viewSlot = SceneSlot::view(0);
            world.mResidency.addScene(viewSlot);
            SceneIdentities viewIdentities;
            SceneDesc view{ viewIdentities };
            const osg::ref_ptr<osg::Image> image = chainOf("textures/view.dds", 512);
            TextureHold hold
                = view.takeTexture(HoldTier::Shown, VFS::Path::NormalizedView("textures/view.dds"), *image);
            world.texture("textures/world.dds", 512, HoldTier::Near);
            const auto handView = [&] {
                return world.mResidency
                    .handOver(Residency::HandOver{
                        .mDevice = world.mDevice, .mSlot = viewSlot, .mScene = view, .mFeed = world.mFeed })
                    .mLack;
            };

            world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
            EXPECT_EQ(world.mResidency.handOver(world.handing()).mLack,
                (SceneLack{ .mShown = { .mAsked = 1 }, .mNear = { .mAsked = 1 } }));
            EXPECT_EQ(handView(), (SceneLack{ .mShown = { .mAsked = 1 } }));
            world.mResidency.closeFrame(world.mDevice);
            world.mFeed.nextFrame();

            world.frame();
            EXPECT_EQ(world.mLack, SceneLack{}) << "the view's texture was counted against the world";
            EXPECT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            EXPECT_FALSE(world.mResidency.isSettled(viewSlot, HoldTier::Shown));
            EXPECT_TRUE(world.mResidency.isSettled(viewSlot, HoldTier::Near)) << "the view holds nothing near";

            world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
            EXPECT_EQ(handView(), SceneLack{});
            world.mResidency.closeFrame(world.mDevice);
            EXPECT_TRUE(world.mResidency.isSettled(viewSlot, HoldTier::Shown));

            view.drop(std::move(hold));
            world.mResidency.forgetScene(viewSlot, world.mFeed, world.mDevice);
        }

        /// **Texels that fail make the texture failed, and what stood of it is given back**: stood a level down
        /// beside a 512² under a cap of a chunk, its raise under three asks the feed, which fails it. The texture is
        /// failed, planned at nothing, and the next hand-over drops its old slot; it is asked of the feed no more.
        TEST(RtxResidencyTest, texelsThatFailGiveBackWhatStood)
        {
            World world(sChunk);
            const TextureIndex texture = world.texture("textures/broken.dds", 2048, HoldTier::Shown);
            world.texture("textures/other.dds", 512, HoldTier::Shown);
            world.frames(3);
            ASSERT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(1));
            const Slot stood = std::get<TextureStands>(world.residentOf(texture).mStanding).mSlot;

            EXPECT_FALSE(world.mResidency.hasFailed(SceneSlot::world(), texture));
            world.mFeed.fail(texture);
            world.mDevice.setCap(3 * sChunk);
            world.frame();
            const std::size_t asked = world.mFeed.getAsked().size();
            world.frame();
            EXPECT_TRUE(std::holds_alternative<StandingFailed>(world.residentOf(texture).mStanding));
            EXPECT_TRUE(world.mResidency.hasFailed(SceneSlot::world(), texture)) << "what a composite stops waiting on";
            EXPECT_FALSE(world.mResidency.standsFrom(SceneSlot::world(), texture, 255));
            EXPECT_EQ(world.planOf(texture).mPlanned, std::nullopt);
            ASSERT_EQ(world.mDevice.getLastOps().size(), 1u);
            EXPECT_EQ(world.mDevice.getLastOps()[0], ResidencyOp(DropImage{ .mTexture = texture, .mFrom = stood }));
            world.frames(3);
            EXPECT_EQ(world.mFeed.getAsked().size(), asked);
            EXPECT_FALSE(world.mResidency.owes(SceneSlot::world()));
        }

        /// **Texels the feed defers are asked again once a wait ends, and what stood is kept meanwhile**: stood a level
        /// down as `texelsThatFailGiveBackWhatStood` stands it, its raise is deferred once. The row stands at level 1
        /// as it did, with no drop and no failure; it is passed on the hand-over of the tick it was deferred on, a
        /// wait of one, asked on the next, and stands at level 0 once that asking is made. Standing something, it
        /// is among neither the missing nor the deferred, and it keeps residency from settled until the raise stands.
        TEST(RtxResidencyTest, texelsDeferredAreAskedAgainAndWhatStoodIsKept)
        {
            World world(sChunk);
            const TextureIndex texture = world.texture("textures/large.dds", 2048, HoldTier::Shown);
            world.texture("textures/other.dds", 512, HoldTier::Shown);
            world.frames(3);
            ASSERT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(1));
            const Slot stood = std::get<TextureStands>(world.residentOf(texture).mStanding).mSlot;

            world.mFeed.defer(texture, 1);
            world.mDevice.setCap(3 * sChunk);
            world.frame();
            const std::size_t asked = world.mFeed.getAsked().size();
            ASSERT_TRUE(std::holds_alternative<TextureArriving>(world.residentOf(texture).mStanding));

            world.frame();
            const auto* const kept = std::get_if<TextureStands>(&world.residentOf(texture).mStanding);
            ASSERT_NE(kept, nullptr);
            EXPECT_EQ(*kept, (TextureStands{ .mLevel = 1, .mSlot = stood }));
            ASSERT_TRUE(world.residentOf(texture).mDeferred.has_value());
            EXPECT_EQ(world.residentOf(texture).mDeferred->mPeriod, 1u);
            EXPECT_FALSE(world.mResidency.hasFailed(SceneSlot::world(), texture));
            EXPECT_TRUE(world.mDevice.getLastOps().empty()) << "nothing dropped";
            EXPECT_EQ(world.mFeed.getAsked().size(), asked) << "passed on the tick it was deferred on";
            EXPECT_EQ(world.mLack.mShown, MissingResidents{});
            EXPECT_EQ(world.mLack.mDeferredTextures, 0u) << "it stands a level";
            EXPECT_FALSE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));

            world.frame();
            EXPECT_EQ(world.mFeed.getAsked().size(), asked + 1) << "asked on the tick the wait ended";
            world.frame();
            EXPECT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(0));
            EXPECT_EQ(world.residentOf(texture).mDeferred, std::nullopt);
            EXPECT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
        }

        /// **A deferral waits twice the last, `ArenaBlocks::sAskAgainMost` at the most, and a row it leaves standing
        /// nothing is deferred and not missing**: a texture deferred ten times. An asking arrives a tick later and the
        /// wait runs from there, so the askings stand 1 + 1, 1 + 2, 1 + 4 ... 1 + 256 ticks apart and the tenth
        /// 1 + 256 again, 256 and not 512. While it waits it is the one deferred texture, in no count of the missing,
        /// never failed, and residency is not settled; the eleventh asking is made and it stands. A wait is counted
        /// by the ticks left, so the tick's wrap ends none early and holds none for ever. And a deferral lapses once
        /// the plan gives its row nothing.
        TEST(RtxResidencyTest, aDeferralWaitsTwiceTheLastAtTheMostAndIsNotMissing)
        {
            static_assert(Deferral::after(std::nullopt, 7) == Deferral{ .mPeriod = 1, .mAskAt = 8 });
            static_assert(
                Deferral::after(Deferral{ .mPeriod = 4, .mAskAt = 0 }, 7) == Deferral{ .mPeriod = 8, .mAskAt = 15 });
            static_assert(Deferral::after(Deferral{ .mPeriod = 128, .mAskAt = 0 }, 0).mPeriod == 256);
            static_assert(Deferral::after(Deferral{ .mPeriod = 256, .mAskAt = 0 }, 0).mPeriod == 256);
            static_assert(ArenaBlocks::sAskAgainMost == 256);
            constexpr std::uint32_t last = std::numeric_limits<std::uint32_t>::max();
            constexpr Deferral wrapped = Deferral::after(Deferral{ .mPeriod = 1, .mAskAt = 0 }, last);
            static_assert(wrapped == Deferral{ .mPeriod = 2, .mAskAt = 1 });
            static_assert(wrapped.waitsAt(last));
            static_assert(wrapped.waitsAt(0));
            static_assert(!wrapped.waitsAt(1));
            static_assert(!wrapped.waitsAt(2));
            static_assert(!wrapped.waitsAt(last - 1), "the tick before it was deferred is 2^32 - 1 ticks after");

            World world(3 * sChunk);
            const TextureIndex texture = world.texture("textures/deferred.dds", 512, HoldTier::Shown);
            world.mFeed.defer(texture, 10);
            std::vector<std::uint32_t> askedAt;
            for (std::uint32_t frame = 0;; ++frame)
            {
                ASSERT_LT(frame, 1000u);
                const std::size_t before = world.mFeed.getAsked().size();
                world.frame();
                if (world.mFeed.getAsked().size() != before)
                    askedAt.push_back(frame);
                if (world.standingOf(texture).has_value())
                    break;
                const bool deferred = world.residentOf(texture).mDeferred.has_value();
                EXPECT_EQ(world.mLack.mDeferredTextures, deferred ? 1u : 0u) << frame;
                EXPECT_EQ(world.mLack.mShown, deferred ? MissingResidents{} : MissingResidents{ .mAsked = 1 }) << frame;
                EXPECT_FALSE(world.mResidency.hasFailed(SceneSlot::world(), texture)) << frame;
                EXPECT_FALSE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown)) << frame;
            }
            std::vector<std::uint32_t> apart;
            for (std::size_t at = 1; at < askedAt.size(); ++at)
                apart.push_back(askedAt[at] - askedAt[at - 1]);
            EXPECT_EQ(apart, (std::vector<std::uint32_t>{ 2, 3, 5, 9, 17, 33, 65, 129, 257, 257 }));
            EXPECT_EQ(world.residentOf(texture).mDeferred, std::nullopt);
            EXPECT_EQ(world.mLack.mDeferredTextures, 0u);
            EXPECT_EQ(world.mLack.mShown, MissingResidents{});
            EXPECT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));

            // **A deferral lapses with the plan's want of the row**: deferred three times over seven frames, a wait
            // of four that ends at the eleventh tick. Under a cap of nothing the plan gives the row nothing and the
            // wait is gone; wanted again on the ninth it is asked there, and deferred once more waits one tick and
            // not eight.
            World lapsed(3 * sChunk);
            const TextureIndex row = lapsed.texture("textures/lapsed.dds", 512, HoldTier::Shown);
            lapsed.mFeed.defer(row, 4);
            lapsed.frames(7);
            ASSERT_TRUE(lapsed.residentOf(row).mDeferred.has_value());
            EXPECT_EQ(lapsed.residentOf(row).mDeferred->mPeriod, 4u);
            lapsed.mDevice.setCap(0);
            lapsed.frame();
            EXPECT_EQ(lapsed.planOf(row).mPlanned, std::nullopt);
            EXPECT_EQ(lapsed.residentOf(row).mDeferred, std::nullopt);
            lapsed.mDevice.setCap(3 * sChunk);
            const std::size_t asked = lapsed.mFeed.getAsked().size();
            lapsed.frame();
            EXPECT_EQ(lapsed.mFeed.getAsked().size(), asked + 1) << "two ticks before the wait would have ended";
            lapsed.frame();
            ASSERT_TRUE(lapsed.residentOf(row).mDeferred.has_value());
            EXPECT_EQ(lapsed.residentOf(row).mDeferred->mPeriod, 1u);
        }

        /// **A failure is the tenant's that failed**: a texture's texels fail as a frame opens, the walk frees its row
        /// and another file takes it, and the hand-over names no refusal of the file that came.
        TEST(RtxResidencyTest, aFailureIsNotNamedAfterTheRowsNextTenant)
        {
            World world(3 * sChunk);
            const TextureIndex broken = world.texture("textures/broken.dds", 512, HoldTier::Shown);
            world.mFeed.fail(broken);
            world.frame();
            world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);

            world.mScene.drop(std::move(world.mTextures.back()));
            world.mTextures.pop_back();
            ASSERT_EQ(world.texture("textures/other.dds", 512, HoldTier::Shown), broken)
                << "the row freed, taken again";
            EXPECT_TRUE(world.mResidency.handOver(world.handing()).mRefused.empty());
            world.mResidency.closeFrame(world.mDevice);
        }

        /// **A forgotten scene's slots retire with the device's scene, at the epoch its burials take**, and a scene
        /// that takes its place stands its content again in slots the device saw retire: two textures and a structure
        /// stand; the scene is forgotten as the device lets its slot go, and the scene added again stands all three
        /// anew with no slot stood twice or before its epoch.
        TEST(RtxResidencyTest, aForgottenSceneGivesBackItsSlots)
        {
            World world(1024 * sMiB);
            world.texture("textures/a.dds", 512, HoldTier::Shown);
            world.texture("textures/b.dds", 128, HoldTier::Shown);
            world.mMeshes.push_back(world.mScene.holdMesh(Testing::addQuadMesh(world.mScene), HoldTier::Shown));
            world.frames(3);
            ASSERT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            // Two textures and the structure's tight copy, its loose slot retiring behind the copy.
            const SlotCounts stood = world.mResidency.getLedger().count();
            EXPECT_EQ(stood.mSlotsLive, 3u);
            EXPECT_EQ(stood.mSlotsRetiring, 1u);

            world.mResidency.forgetScene(SceneSlot::world(), world.mFeed, world.mDevice);
            world.mDevice.forgetScene(SceneSlot::world());
            EXPECT_FALSE(world.mResidency.holds(SceneSlot::world()));
            EXPECT_EQ(world.mResidency.getLedger().count().mSlotsLive, 0u);
            EXPECT_EQ(world.mResidency.getLedger().count().mSlotsRetiring, 4u);

            world.mResidency.addScene(SceneSlot::world());
            world.frames(4);
            EXPECT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            EXPECT_EQ(world.mResidency.getLedger().count().mSlotsLive, 3u);
            EXPECT_TRUE(world.mResidency.getLedger().isConsistent());
        }

        /// **What a forgotten scene stood is free once the device finished the epoch its burials take, and no
        /// sooner**: a texture stands, and its scene is forgotten on a device that buries two epochs past the last
        /// hand-over, as a card stamps a burial past a trace submitted since. A second scene's empty hand-overs ride
        /// the epochs after: the slot is still retiring once the device finished the last hand-over's epoch, at which
        /// it was once given back, and free at the opening that says the burial's own finished.
        TEST(RtxResidencyTest, aForgottenScenesSlotsRetireAtTheDevicesBurialEpoch)
        {
            World world(1024 * sMiB);
            world.texture("textures/a.dds", 512, HoldTier::Shown);
            world.frames(3);
            ASSERT_EQ(world.mResidency.getLedger().count().mSlotsLive, 1u);

            CountingDevice burying(world.mDevice);
            burying.mResidency = &world.mResidency;
            const DeviceEpoch last = world.mDevice.getLastEpoch();
            burying.mRetireAt = DeviceEpoch{ .mValue = last.mValue + 2 };
            world.mResidency.forgetScene(SceneSlot::world(), world.mFeed, burying);

            const SceneSlot other = SceneSlot::view(0);
            world.mResidency.addScene(other);
            SceneIdentities identities;
            SceneDesc empty{ identities };
            DeviceEvents events;
            std::vector<std::uint32_t> retiring;
            for (std::uint32_t frame = 0; frame < 4; ++frame)
            {
                world.mResidency.openFrame(world.mDevice, world.mFeed, world.mStep);
                retiring.push_back(world.mResidency.getLedger().count().mSlotsRetiring);
                std::ignore = world.mResidency.handOver(Residency::HandOver{
                    .mDevice = world.mDevice, .mSlot = other, .mScene = empty, .mFeed = world.mFeed });
                world.mResidency.closeFrame(world.mDevice);
            }
            // Each opening says the hand-over before the last finished: `last` at the second, the burial's own, two
            // on, at the fourth.
            EXPECT_EQ(retiring, (std::vector<std::uint32_t>{ 1, 1, 1, 0 }));
            world.mResidency.forgetScene(other, world.mFeed, world.mDevice);
            world.mResidency.addScene(SceneSlot::world());
        }

        /// **A cap that falls on a full arena lowers through a chunk in transit, and what is left past the cap drains
        /// into one chunk**: eleven BC3 2048² fill a slab a chunk long, 5.5 MiB a slot, and forty-four 1024² four
        /// slabs of 16 MiB, 1.375 MiB a slot; both chunks full, under a wide cap. Under a cap of one chunk the
        /// plan stands the eleven at 512², then the first eleven 1024² too, twenty-two in two slabs of 4 MiB, and
        /// leaves thirty-three 1024² their three slabs: 56 MiB. The arena holds two chunks, of slabs no lowering
        /// has a slot in, nothing to drain and a chunk more than the plan. The first lowering is asked its chunk past
        /// the cap and the twenty-two stand in it; the first chunk, emptied, goes back. **Held to the cap, what gives
        /// memory back waited on the memory it would give**: nothing was lowered and two chunks stood under a cap of
        /// one for good. **And two chunks stand past a plan of one with neither free**: the transit chunk's two
        /// slabs drain into the other's free 16 MiB, and one chunk stands with eight pieces free, where the two
        /// stood for good with nothing wanting room.
        TEST(RtxResidencyTest, aCapThatFallsOnAFullArenaLowersThroughAChunkInTransit)
        {
            World world(64 * sChunk);
            std::vector<TextureIndex> wide;
            wide.reserve(11);
            std::vector<TextureIndex> narrow;
            narrow.reserve(44);
            for (std::uint32_t at = 0; at < 11; ++at)
                wide.push_back(world.texture("textures/wide" + std::to_string(at) + ".dds", 2048, HoldTier::Shown));
            for (std::uint32_t at = 0; at < 44; ++at)
                narrow.push_back(world.texture("textures/narrow" + std::to_string(at) + ".dds", 1024, HoldTier::Shown));
            world.frames(8, Residency::Shares::whole());
            ASSERT_TRUE(world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown));
            ASSERT_EQ(world.mDevice.getBlocksHeld(), 2u);
            ASSERT_EQ(world.mResidency.getLedger().count().mSlotsFree, 0u) << "a chunk not full";

            world.mDevice.setCap(sChunk);
            std::uint32_t frames = 0;
            std::size_t blocksMost = 0;
            do
            {
                ASSERT_LT(++frames, 100u) << "the lowerings never stood";
                world.frame(Residency::Shares::whole());
                blocksMost = std::max(blocksMost, world.mDevice.getBlocksHeld());
            } while (
                !world.mResidency.isSettled(SceneSlot::world(), HoldTier::Shown) || world.mDevice.getBlocksHeld() > 1);

            EXPECT_EQ(blocksMost, 3u) << "the two chunks and the one in transit";
            for (const TextureIndex texture : wide)
                EXPECT_EQ(world.standingOf(texture), std::optional<std::uint8_t>(2));
            for (std::size_t at = 0; at < narrow.size(); ++at)
                EXPECT_EQ(world.standingOf(narrow[at]), std::optional<std::uint8_t>(at < 11 ? 1 : 0)) << "1024² " << at;
            EXPECT_EQ(world.mResidency.getLedger().count().mSlotsLive, 55u);
            EXPECT_EQ(world.mResidency.getLedger().count().mPiecesFree, 8u);
            EXPECT_EQ(world.mResidency.getReport().mStarvedTextures, 0u);
            EXPECT_EQ(world.mResidency.getLedger().count().mBytesHeld, sChunk);
            EXPECT_TRUE(world.mResidency.getLedger().isConsistent());
        }

        /// **The transit chunk is asked for what gives memory back whatever the cap, and for what takes it only
        /// under the cap**: an arena of one chunk, 64 MiB, a chunk past a plan of nothing. Wanted for an arrival
        /// under a cap of one chunk, none is asked, 128 MiB past 64; under a cap of two, one is, 128 within 128.
        /// Wanted for a lowering under the cap of one, one is asked; and for both in one frame, in either order,
        /// the lowering's want stands. Nothing wanted, nothing is asked.
        TEST(RtxArenaBlocksTest, theTransitChunkIsHeldToTheCapForWhatTakesMemoryAlone)
        {
            using Use = ArenaBlocks::RoomUse;
            struct Case
            {
                std::vector<Use> mWanted;
                std::uint64_t mCapBytes;
                std::uint32_t mAsked;
            };
            const std::array<Case, 6> cases{ {
                { .mWanted = { Use::Takes }, .mCapBytes = sChunk, .mAsked = 0 },
                { .mWanted = { Use::Takes }, .mCapBytes = 2 * sChunk, .mAsked = 1 },
                { .mWanted = { Use::Gives }, .mCapBytes = sChunk, .mAsked = 1 },
                { .mWanted = { Use::Takes, Use::Gives }, .mCapBytes = sChunk, .mAsked = 1 },
                { .mWanted = { Use::Gives, Use::Takes }, .mCapBytes = sChunk, .mAsked = 1 },
                { .mWanted = {}, .mCapBytes = 2 * sChunk, .mAsked = 0 },
            } };
            for (std::size_t at = 0; at < cases.size(); ++at)
            {
                SCOPED_TRACE(at);
                NullDevice device(cases[at].mCapBytes);
                SlotLayout layout;
                layout.mArenaOf = { device.arenaOf(SlotKind::Image), device.arenaOf(SlotKind::Buffer) };
                SlotLedger ledger(layout);
                const ArenaIndex arena = device.arenaOf(SlotKind::Image);
                ledger.blockArrived(ledger.askChunk(arena));
                // A slot in it, so the chunk is no free one to give back.
                ledger.commit(ledger.reserve(ledger.classOf(SlotKind::Image, sMiB, 1), SlotOwner{ 0 }));
                const PlanCounts counts(layout);
                ArenaBlocks blocks;
                for (const Use use : cases[at].mWanted)
                    blocks.wantTransit(layout.placeOf(arena), use);
                blocks.close(ArenaBlocks::Closing{
                    .mDevice = device, .mLedger = ledger, .mCounts = counts, .mCapBytes = cases[at].mCapBytes });
                EXPECT_EQ(device.getBlocksAsked(), cases[at].mAsked);
                EXPECT_EQ(ledger.count().mBlocksAsked, cases[at].mAsked);
            }
        }

        /// **Residency's contract holds over random plans**: two scenes' textures and meshes taken, held at random
        /// tiers, asked and let go of, under a cap that moves, for four hundred frames. The device asserts no slot
        /// stood twice or before its epoch, the ledger stays consistent, the frame's shares are never passed, and once
        /// the content stops moving under a cap that holds it all, everything planned stands within a bounded number
        /// of frames.
        TEST(RtxResidencyTest, theContractHoldsOverRandomPlans)
        {
            World world(8 * sChunk);
            // NOLINTNEXTLINE(bugprone-random-generator-seed): one sequence, so a failure is the same failure each run.
            std::mt19937 random(20261120);
            std::vector<TextureHold>& extra = world.mExtra;
            const Residency::Shares shares{
                .mUploadBytes = 4 * sMiB, .mCopyBytes = 2 * sMiB, .mBuildTriangles = 64, .mTightCopies = 4
            };
            for (std::uint32_t frame = 0; frame < 400; ++frame)
            {
                switch (random() % 6)
                {
                    case 0:
                    {
                        const auto side = std::uint32_t{ 64 } << (random() % 7);
                        const auto tier = static_cast<HoldTier>(random() % 4);
                        world.texture("textures/t" + std::to_string(frame) + ".dds", side, tier);
                        break;
                    }
                    case 1:
                        if (!world.mTextures.empty())
                        {
                            const std::size_t at = random() % world.mTextures.size();
                            world.mScene.drop(std::move(world.mTextures[at]));
                            world.mTextures.erase(world.mTextures.begin() + static_cast<std::ptrdiff_t>(at));
                        }
                        break;
                    case 2:
                        if (!world.mTextures.empty())
                            extra.push_back(world.mScene.holdTexture(
                                world.mTextures[random() % world.mTextures.size()].get(), HoldTier::Shown));
                        break;
                    case 3:
                        if (!extra.empty())
                        {
                            world.mScene.drop(std::move(extra.back()));
                            extra.pop_back();
                        }
                        break;
                    case 4:
                        world.mMeshes.push_back(world.mScene.holdMesh(
                            Testing::addQuadMesh(world.mScene), static_cast<HoldTier>(random() % 3)));
                        break;
                    default:
                        world.mDevice.setCap((2 + random() % 12) * sChunk);
                        break;
                }
                world.frame(shares);
                const ResidencyReport& report = world.mResidency.getReport();
                ASSERT_TRUE(world.mResidency.getLedger().isConsistent()) << "frame " << frame;
                ASSERT_LE(report.mTightCopies, shares.mTightCopies) << "frame " << frame;
                // An upload is issued while any of the share is left, so all but the frame's last stand under it.
                std::uint64_t lastUpload = 0;
                for (const ResidencyOp& op : world.mDevice.getLastOps())
                    if (const auto* stand = std::get_if<StandImage>(&op);
                        stand != nullptr && stand->mTexels != nullptr && stand->mTexels->mSource == TextureSource::File)
                        lastUpload = world.mResidency.getLedger().getStrideBytes(
                            world.mResidency.getLedger().getClassOf(stand->mTo.mSlot));
                if (report.mBytesUploaded > 0)
                    ASSERT_LT(report.mBytesUploaded - lastUpload, shares.mUploadBytes) << "frame " << frame;
            }

            for (TextureHold& hold : extra)
                world.mScene.drop(std::move(hold));
            extra.clear();
            world.mDevice.setCap(64 * sChunk);
            std::uint32_t frames = 0;
            while (!world.mResidency.isSettled(SceneSlot::world(), HoldTier::Hidden))
            {
                ASSERT_LT(++frames, 200u) << "what is planned never stood";
                world.frame(shares);
            }
            EXPECT_EQ(world.mResidency.getReport().mStarvedTextures, 0u);
            EXPECT_TRUE(world.mResidency.getLedger().isConsistent());
        }
    }
}
