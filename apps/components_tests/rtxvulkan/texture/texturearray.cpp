#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/heldsubmit.hpp>
#include <apps/components_tests/rtxvulkan/support/device/hostwritten.hpp>
#include <apps/components_tests/rtxvulkan/support/device/scenestander.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/residency/residencyop.hpp>
#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/memory.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/device/queue/imageread.hpp>
#include <components/rtxvulkan/device/queue/stagingring.hpp>
#include <components/rtxvulkan/texture/groundcompositepass.hpp>
#include <components/rtxvulkan/texture/texture.hpp>
#include <components/rtxvulkan/texture/texturearrival.hpp>
#include <components/rtxvulkan/texture/texturecost.hpp>
#include <components/rtxvulkan/texture/texturepasses.hpp>

namespace Rtx
{
    namespace
    {
        class RtxTextureArrayTest : public Testing::DeviceTest
        {
        protected:
            /// What every array of a test is made over, made before it and gone after it.
            struct Ground
            {
                explicit Ground(Device& device)
                    : mLayout(TextureArray::describeLayout(device))
                    , mPasses(device)
                    , mRooms(device)
                    , mArena(device)
                    , mStander(mArena)
                {
                }

                Ground(const Ground&) = delete;
                Ground& operator=(const Ground&) = delete;
                ~Ground() = default;

                SetLayout mLayout;
                TexturePasses mPasses;
                TextureArrival mRooms;
                Testing::ArenaDevice mArena;
                Testing::SceneStander mStander;
            };

            void SetUp() override
            {
                Testing::DeviceTest::SetUp();
                mGround.emplace(getDevice());
            }

            void TearDown() override
            {
                mGround.reset();
                Testing::DeviceTest::TearDown();
            }

            /// An array of `count` slots, its first writes run.
            std::unique_ptr<TextureArray> makeArray(const std::uint32_t count, const std::uint32_t anisotropy = 1)
            {
                Batch setup(getPool());
                auto made = std::make_unique<TextureArray>(
                    getDevice(), setup, mGround->mLayout, mGround->mPasses, mGround->mRooms, count, anisotropy);
                setup.flush();
                return made;
            }

            /// The operations that stand `arrived` in the world's scene, valid until the next call.
            std::span<const ResidencyOp> operationsFor(const std::span<const TextureData> arrived)
            {
                return mGround->mStander.operationsFor(mGround->mArena, SceneSlot::world(), arrived);
            }

            /// Records `ops` on `textures` into `batch`, which rides the next submit.
            void execute(TextureArray& textures, Batch& batch, const std::span<const ResidencyOp> ops)
            {
                textures.execute(TextureArray::Executing{ .mBatch = batch,
                                     .mPasses = mGround->mPasses,
                                     .mArrival = mGround->mRooms,
                                     .mArena = getDevice().getContent() },
                    ops);
                mGround->mStander.handedOver(DeviceEpoch{ .mValue = getDevice().getTimeline().getNext() });
            }

            std::optional<Ground> mGround;
        };

        /// Pays what `slot`'s set owes, its texel words through a batch flushed here.
        void syncSet(TextureArray& textures, CommandPool& pool, const FrameSlot slot)
        {
            Testing::flushWriting(pool, [&](Uploads& uploads) { textures.sync(slot, uploads); });
        }

        /// Writing a set's descriptors waits for the submit that bound the set, and for nothing else.
        ///
        /// **The one per-copy resource that is not a buffer.** A set is bound by handle, so no address names it, and
        /// its bindings allow an update after a bind, but not of a descriptor a pending trace samples, and a trace
        /// samples whichever slots its materials name. `getSet` stamps the set the way `Buffer::addressFor` stamps a
        /// buffer; `finishReads` waits for that stamp. Held on the queue while this thread waits, so the wait cannot
        /// return before the hold opens.
        TEST_F(RtxTextureArrayTest, syncingASetWaitsForTheSubmitThatBoundIt)
        {
            Device& device = getDevice();
            CommandPool& pool = getPool();

            const std::unique_ptr<TextureArray> held = makeArray(2);
            TextureArray& textures = *held;

            // An arrival, owed to every set and paid before either is bound: a set is handed out
            // only once `sync` has written what it owes. Ahead of the hold, because a flush behind
            // a held submit waits for the hold.
            const std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            const TextureData arrived = Testing::describeTexel(white, TextureIndex(0));
            Batch arrival(pool);
            execute(textures, arrival, operationsFor(std::span(&arrived, 1)));
            arrival.flush();
            Testing::expectAssertDies([&] { static_cast<void>(textures.getSet(FrameSlot{ 0 })); },
                "a texture set sampled before `sync` paid what it owes");
            syncSet(textures, pool, FrameSlot{ 0 });
            syncSet(textures, pool, FrameSlot{ 1 });

            Testing::HeldSubmit hold(device);
            const LentCommands binder = pool.lend(1);
            Recording binding = pool.begin(binder[0]);
            EXPECT_NE(textures.getSet(FrameSlot{ 0 }), VK_NULL_HANDLE);

            // A second arrival, owed to both again once the first set is bound: what `sync` has to
            // write once that set is free. Deferred, so it rides ahead of the held submit.
            const TextureData second = Testing::describeTexel(white, TextureIndex(1));
            Batch secondArrival(pool);
            execute(textures, secondArrival, operationsFor(std::span(&second, 1)));
            secondArrival.defer();
            const std::uint64_t bound = hold.submit(std::move(binding));

            // The other set, which nothing bound, waits for nothing: it returns with the binder still held.
            const Timeline& timeline = device.getTimeline();
            textures.finishReads(getPool(), FrameSlot{ 1 });
            EXPECT_FALSE(timeline.hasFinished(bound)) << "the set nothing bound waited for the other's binder";

            // A wait that returned at once is told from one that waited by the submit having run when it returns.
            hold.releaseAfter(std::chrono::milliseconds(20));
            textures.finishReads(getPool(), FrameSlot{ 0 });
            EXPECT_TRUE(timeline.hasFinished(bound)) << "the sync did not wait for the set's binder";

            // A wait that returned early writes this into a set a submit the hold still keeps on
            // the queue has bound, which is the write the assert fires on.
            syncSet(textures, pool, FrameSlot{ 0 });
            syncSet(textures, pool, FrameSlot{ 1 });
        }

        /// **A change of anisotropy is in every set when it returns**, on a queue that binds none of them: a set left
        /// owing its samplers until its next placement was a picture's scene traced unplaced through samplers the
        /// graveyard had destroyed. A set bound by a submit still on the queue is a contract the renderer's drain
        /// keeps, and the write dies under it.
        TEST_F(RtxTextureArrayTest, aChangeOfAnisotropyIsInEverySetWhenItReturns)
        {
            Device& device = getDevice();
            CommandPool& pool = getPool();

            const std::unique_ptr<TextureArray> held = makeArray(1);
            TextureArray& textures = *held;
            syncSet(textures, pool, FrameSlot{ 0 });
            syncSet(textures, pool, FrameSlot{ 1 });

            // Handed out with no sync between: the sets owe nothing.
            textures.setAnisotropy(16);
            const LentCommands binder = pool.lend(1);
            Recording binding = pool.begin(binder[0]);
            EXPECT_NE(textures.getSet(FrameSlot{ 0 }), VK_NULL_HANDLE);
            EXPECT_NE(textures.getSet(FrameSlot{ 1 }), VK_NULL_HANDLE);

            Testing::HeldSubmit hold(device);
            const std::uint64_t bound = hold.submit(std::move(binding));
            Testing::expectAssertDies(
                [&] { textures.setAnisotropy(8); }, "samplers written under a submit still bound to their set");
            hold.release();
            device.getPool().waitFor(bound, "the binder");
            textures.setAnisotropy(8);
        }

        /// **A load's staging stays at the kept size**: six files of 16 MiB each, 96 MiB past the kept 64, are
        /// recorded and flushed once four have staged, so the last two reuse the four's blocks and the ring makes four
        /// and not six. Every file stands.
        TEST_F(RtxTextureArrayTest, aLoadsStagingStaysAtTheKeptSize)
        {
            Device& device = getDevice();
            CommandPool& pool = getPool();
            constexpr std::uint32_t sFiles = 6;
            const std::unique_ptr<TextureArray> held = makeArray(sFiles);
            TextureArray& textures = *held;
            device.getPool().waitIdle();
            const std::uint64_t finished = device.getTimeline().getKnownFinished();
            pool.getStaging().releaseThrough(finished, finished);

            Testing::TestTexture large;
            Testing::paintLevels(large, 2048, 2048, 1, "large");
            ASSERT_EQ(large.mBytes.size(), std::size_t{ 16 } << 20);
            ASSERT_EQ(sStagingKept, VkDeviceSize{ 64 } << 20) << "the arithmetic above is written against this";
            std::vector<TextureData> arrived(sFiles, large.mData);
            for (std::uint32_t slot = 0; slot < sFiles; ++slot)
                arrived[slot].mSlot = TextureIndex(slot);

            const std::span<const ResidencyOp> ops = operationsFor(arrived);
            const std::size_t blocks = pool.getStaging().getBlockCount();
            Batch arrival(pool);
            execute(textures, arrival, ops);
            arrival.flush();
            EXPECT_EQ(textures.getHeld().mCount, sFiles);
            EXPECT_LE(pool.getStaging().getBlockCount() - blocks, 4u) << "the load's staging grew past the kept size";
        }

        /// **An image of a side past the device's has no price**, so residency plans from the first level within it,
        /// and one within is priced at least its texels: a 256-square RGBA8 chain, 349 524 bytes of texels, with its
        /// alignment a power of two, and the same past the side refused.
        TEST_F(RtxTextureArrayTest, anImagePastTheDevicesSideHasNoPrice)
        {
            const Device& device = getDevice();
            const std::uint32_t side = std::min(
                device.getLogical().getPhysicalDevice().getTextureSide(), std::uint32_t{ Shaders::TEXTURE_SIDE_MOST });
            const std::optional<ContentPrice> within = Texture::price(device,
                ImageShape{ .mFormat = TextureFormat::Rgba8Unorm, .mWidth = 256, .mHeight = 256, .mLevels = 9 });
            ASSERT_TRUE(within.has_value());
            EXPECT_GE(within->mBytes, 349'524u);
            EXPECT_TRUE(std::has_single_bit(within->mAlignment));
            EXPECT_EQ(
                Texture::price(device,
                    ImageShape{ .mFormat = TextureFormat::Rgba8Unorm, .mWidth = 2 * side, .mHeight = 1, .mLevels = 1 }),
                std::nullopt);
        }

        /// **A normal map moved keeps the spread measured of it, and one lowered has it measured again**: a 64-square
        /// normal map whose texels tilt across it stands, its spread measured through the arrival's means. Moved
        /// whole through an arrival of its own, as out of a draining slab, that arrival measures nothing, its means
        /// never made, and the spread that stands is the first's byte for byte, every level. Lowered a level, the
        /// spread is measured again.
        TEST_F(RtxTextureArrayTest, aNormalMapMovedKeepsItsSpread)
        {
            Device& device = getDevice();
            CommandPool& pool = getPool();
            const TexturePasses& passes = mGround->mPasses;
            Testing::TestTexture file;
            Testing::paintLevels(file, 64, 64, 7, "normal map");
            for (std::size_t at = 0; at < file.mBytes.size(); at += 4)
            {
                file.mBytes[at] = static_cast<std::uint8_t>(96 + (at / 4 * 37) % 64);
                file.mBytes[at + 1] = static_cast<std::uint8_t>(96 + (at / 4 * 11) % 64);
                file.mBytes[at + 2] = 255;
            }
            file.mData.mEncoding = TextureEncoding::Normal;
            std::vector<VkBufferImageCopy> regions;

            const auto record = [&](TextureArrival& arrival) {
                Batch batch(pool);
                arrival.record(batch, passes, nullptr);
                batch.flush();
            };
            const auto spreadOf = [&](const Texture& texture) {
                std::vector<std::vector<std::uint8_t>> levels(texture.getCompanion().getMipLevels());
                for (std::uint32_t level = 0; level < levels.size(); ++level)
                    readImage(device.getPool(), texture.getCompanion(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        levels[level], level);
                return levels;
            };

            TextureArrival arriving(device);
            Texture stood;
            {
                Batch batch(pool);
                stood.standFile(device, batch, arriving, file.mData, 0, "stood", regions, TexturePlace{});
                arriving.record(batch, passes, nullptr);
                batch.flush();
            }
            ASSERT_TRUE(stood.hasCompanion());
            ASSERT_GT(arriving.getMeansBytes(), 0u);
            const std::vector<std::vector<std::uint8_t>> measured = spreadOf(stood);
            ASSERT_EQ(measured.size(), 6u) << "from half the map's side down to a texel";
            ASSERT_TRUE(std::ranges::any_of(measured[0], [](const std::uint8_t byte) { return byte != 0; }))
                << "a tilted map measured as flat";

            TextureArrival moving(device);
            Texture moved;
            moved.standMovedDown(device, moving, stood, 0, "moved", TexturePlace{});
            record(moving);
            EXPECT_EQ(moving.getMeansBytes(), 0u) << "a move measured its spread again";
            EXPECT_EQ(spreadOf(moved), measured);

            TextureArrival lowering(device);
            Texture lowered;
            lowered.standMovedDown(device, lowering, stood, 1, "lowered", TexturePlace{});
            record(lowering);
            EXPECT_GT(lowering.getMeansBytes(), 0u) << "a lowering's spread was not measured";
            EXPECT_EQ(lowered.getCompanion().getMipLevels(), 5u);
            device.getPool().waitIdle();

            // **What a texture was moved out of holds no bytes**: its images went with the move, and a husk that
            // still answered its size was counted beside the texture it became.
            const VkDeviceSize bytes = lowered.getBytes();
            ASSERT_GT(bytes, 0u);
            const Texture kept = std::move(lowered);
            EXPECT_EQ(kept.getBytes(), bytes);
            // NOLINTNEXTLINE(bugprone-use-after-move): the husk is what is asked.
            EXPECT_EQ(lowered.getBytes(), 0u);
        }

        /// **An operation stands what it says, and a slot that stands nothing draws the stand-in from the moment it is
        /// there**: the array's one slot is marked so before anything stands (`TEXTURE_STANDS_IN`), and the two it
        /// grows by as the table does. A 64-square RGBA8 file stood from level 1 is 32 texels a side and no stand-in,
        /// a lowering a level further copies it to 16, and a drop leaves the slot drawing the stand-in again. **A drop
        /// names the slot the texture stands in, and what stands fits the room its slot gives**: one from another slot
        /// dies, and so does a stand into room a byte short.
        TEST_F(RtxTextureArrayTest, anOperationStandsWhatItSays)
        {
            Device& device = getDevice();
            CommandPool& pool = getPool();
            const std::unique_ptr<TextureArray> held = makeArray(1);
            TextureArray& textures = *held;
            const auto run = [&](const std::span<const ResidencyOp> ops) {
                Batch batch(getPool());
                execute(textures, batch, ops);
                batch.flush();
            };

            EXPECT_NE(textures.getTexels(TextureIndex(0)) & Shaders::TEXTURE_STANDS_IN, 0u);
            textures.reserve(3);
            textures.reserve(2);
            ASSERT_EQ(textures.getCount(), 3u) << "an array shrunk under its table";
            EXPECT_NE(textures.getTexels(TextureIndex(2)) & Shaders::TEXTURE_STANDS_IN, 0u);
            EXPECT_EQ(textures.getExtent(TextureIndex(2)), textures.getExtent(TextureIndex(0)));

            Testing::TestTexture file;
            Testing::paintLevels(file, 64, 64, 7, "file");
            file.mData.mSlot = TextureIndex(0);
            file.mData.mWant = 1;
            const std::span<const ResidencyOp> arrived = operationsFor(std::span(&file.mData, 1));
            ASSERT_EQ(arrived.size(), 1u);
            StandImage tight = std::get<StandImage>(arrived[0]);
            tight.mBytes = Texture::price(device, Texture::shapeOf(file.mData, 1))->mBytes - 1;
            Testing::expectAssertDies(
                [&] { run(std::array{ ResidencyOp(tight) }); }, "a texture stood past the room its slot gives");
            run(arrived);
            EXPECT_EQ(textures.getExtent(TextureIndex(0)), Shaders::uvec2(32, 32));
            EXPECT_EQ(textures.getTexels(TextureIndex(0)) & Shaders::TEXTURE_STANDS_IN, 0u);
            EXPECT_EQ(textures.getHeld().mCount, 1u);

            // **What it holds is what stands, at what the device prices it, under what it was made from.**
            const auto bytesFrom = [&](const std::uint32_t level) {
                return Texture::price(device, Texture::shapeOf(file.mData, level))->mBytes;
            };
            EXPECT_EQ(textures.getHeld().mBytes, bytesFrom(1));
            EXPECT_EQ(textures.getHeld().mBySource.mFiles, bytesFrom(1));
            ASSERT_GT(bytesFrom(1), bytesFrom(2));

            // A lowering names the slot it stood in, and copies on the device into another.
            const std::span<const ResidencyOp> stood = operationsFor({});
            ASSERT_TRUE(stood.empty());
            TextureData lowered = file.mData;
            lowered.mWant = 2;
            const std::span<const ResidencyOp> restood = operationsFor(std::span(&lowered, 1));
            ASSERT_EQ(restood.size(), 1u);
            StandImage lowering = std::get<StandImage>(restood[0]);
            lowering.mFromLevel = 1;
            lowering.mLevel = 2;
            lowering.mTexels = nullptr;
            run(std::span<const ResidencyOp>(std::vector<ResidencyOp>{ lowering }));
            EXPECT_EQ(textures.getExtent(TextureIndex(0)), Shaders::uvec2(16, 16));
            EXPECT_EQ(textures.getHeld().mCount, 1u);
            EXPECT_EQ(textures.getHeld().mBytes, bytesFrom(2));
            EXPECT_EQ(textures.getHeld().mBySource.mFiles, bytesFrom(2));

            const std::vector<ResidencyOp> elsewhere{ DropImage{
                .mTexture = TextureIndex(0), .mFrom = *lowering.mFrom } };
            Testing::expectAssertDies([&] { run(elsewhere); }, "a texture dropped from another slot than it stands in");
            const std::vector<ResidencyOp> drop{ DropImage{
                .mTexture = TextureIndex(0), .mFrom = lowering.mTo.mSlot } };
            run(drop);
            EXPECT_NE(textures.getTexels(TextureIndex(0)) & Shaders::TEXTURE_STANDS_IN, 0u);
            EXPECT_EQ(textures.getHeld().mCount, 0u);
            EXPECT_EQ(textures.getHeld().mBytes, 0u);
            EXPECT_EQ(textures.getHeld().mBySource.mFiles, 0u);
            EXPECT_EQ(textures.getHeld().mCanvasBytes, 0u) << "no canvas before the first composite";

            // **A composite that arrives and goes before a placement bakes it is no bake**: its slot holds nothing,
            // and a bake of nothing is nothing to record. While it stands it is counted as a ground's, and the canvas
            // and the blocks a scene's composites are baked through are made with the first and stay.
            constexpr std::uint32_t extent = Shaders::GROUND_COMPOSITE_EXTENT;
            const TextureData composite{
                .mSlot = TextureIndex(1),
                .mSource = TextureSource::GroundComposite,
                .mFrom = MaterialIndex(0),
                .mFormat = TextureFormat::Bc7Srgb,
            };
            const VkDeviceSize compositeBytes = Texture::price(device,
                ImageShape{ .mSource = TextureSource::GroundComposite,
                    .mFormat = TextureFormat::Bc7Srgb,
                    .mWidth = extent,
                    .mHeight = extent,
                    .mLevels = static_cast<std::uint8_t>(levelsTo1x1(extent, extent)) })
                                                    ->mBytes;
            const VkDeviceSize canvas = canvasBytes() + canvasBlockBytes();
            run(operationsFor(std::span(&composite, 1)));
            EXPECT_EQ(textures.getHeld().mCount, 1u);
            EXPECT_EQ(textures.getHeld().mBytes, compositeBytes);
            EXPECT_EQ(textures.getHeld().mBySource.mGroundComposites, compositeBytes);
            EXPECT_EQ(textures.getHeld().mBySource.mGroundGloss, 0u);
            EXPECT_EQ(textures.getHeld().mCanvasBytes, canvas);

            constexpr std::array<TextureIndex, 1> gone{ TextureIndex(1) };
            run(mGround->mStander.operationsFor(mGround->mArena, SceneSlot::world(), {}, gone));
            EXPECT_EQ(textures.getHeld().mCount, 0u);
            EXPECT_EQ(textures.getHeld().mBySource.mGroundComposites, 0u);
            EXPECT_EQ(textures.getHeld().mCanvasBytes, canvas);

            syncSet(textures, pool, FrameSlot{});
            const GroundCompositePass ground(device, mGround->mLayout);
            Batch bake(pool);
            EXPECT_FALSE(
                textures.bakeComposites(bake.getCommands(), ground, FrameSlot{}, Shaders::GpuTables{}, nullptr));
            bake.flush();
        }
    }
}
