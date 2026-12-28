#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/residencyconformance.hpp>
#include <components/rtx/containers/slotledger.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/renderer/nulldevice.hpp>
#include <components/rtx/residency/residencyop.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/slot.hpp>

namespace Rtx
{
    namespace
    {
        struct NullDeviceFactory
        {
            static constexpr std::uint32_t sFramesMost = 4;

            /// A block arrives so many openings after it is asked (`NullDevice::answerBlocksAfter`), one unless a test
            /// says otherwise.
            static constexpr std::uint32_t sBlockFramesMost = 1;

            using Device = NullDevice;

            static std::unique_ptr<NullDevice> make() { return std::make_unique<NullDevice>(std::uint64_t{ 1 } << 30); }
        };

        const Slot sSlot{ .mSlab = SlabIndex(3), .mAt = 7 };
        const SlotPlace sPlace{ .mSlot = sSlot, .mBlock = BlockIndex(0), .mOffset = 0 };

        /// The block `sPlace` stands in, asked and arrived: an operation lands in none that has not.
        void standBlock(NullDevice& device)
        {
            DeviceEvents events;
            device.acquireBlock(sPlace.mBlock, ArenaIndex{ 0 }, 1024);
            std::ignore = device.openFrame(events);
        }

        /// What a hand-over places: nothing, since the null device reads only the operations.
        struct EmptyScene
        {
            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities };
        };

        /// **The null device prices by formula**: an RGBA8 256² chain is its 349 524 texel bytes rounded up to 256,
        /// 349 696; a BC1 one, eight bytes a 4×4 block and a block for each level under four texels, 43 704 rounded to
        /// 43 776; two triangles loose 2 · 64 + 256 = 384 bytes, refitted 2 · 96 + 256 = 448, each rounded to 512.
        TEST(RtxNullDeviceTest, pricesByFormula)
        {
            const NullDevice device(0);
            EXPECT_EQ(device.priceImage(ImageShape{
                          .mFormat = TextureFormat::Rgba8Unorm, .mWidth = 256, .mHeight = 256, .mLevels = 9 }),
                (ContentPrice{ .mBytes = 349'696, .mAlignment = 256 }));
            EXPECT_EQ(device.priceImage(ImageShape{
                          .mFormat = TextureFormat::Bc1RgbaUnorm, .mWidth = 256, .mHeight = 256, .mLevels = 9 }),
                (ContentPrice{ .mBytes = 43'776, .mAlignment = 256 }));
            EXPECT_EQ(device.priceImage(ImageShape{
                          .mFormat = TextureFormat::Rgba8Unorm, .mWidth = 32768, .mHeight = 1, .mLevels = 1 }),
                std::nullopt);
            EXPECT_EQ(device.priceStructure(StructureShape{ .mTriangles = 2, .mVertices = 4 }).mBytes, 512u);
            EXPECT_EQ(
                device.priceStructure(StructureShape{ .mTriangles = 2, .mVertices = 4, .mRefits = true }).mBytes, 512u);
            EXPECT_EQ(
                device.priceStructure(StructureShape{ .mTriangles = 100, .mVertices = 4, .mRefits = true }).mBytes,
                9'984u)
                << "100 · 96 + 256 = 9 856, rounded up to 39 · 256";
        }

        /// **Its events come a frame late**: what the first hand-over rode finishes at the second frame's opening, not
        /// the first's; a structure built is answered tight, half its price, at the next opening.
        TEST(RtxNullDeviceTest, answersAFrameLate)
        {
            EmptyScene empty;
            NullDevice device(0);
            DeviceEvents events;
            standBlock(device);
            const std::vector<ResidencyOp> build{ BuildStructure{
                .mMesh = MeshIndex(5), .mGeneration = 2, .mLoose = sPlace, .mBytes = 1024 } };
            const DeviceEpoch first = device.handOver(SceneSlot::world(), empty.mScene, build);
            EXPECT_EQ(first, DeviceEpoch{ .mValue = 1 });

            std::ignore = device.openFrame(events);
            EXPECT_EQ(events.mFinished, DeviceEpoch{ .mValue = 0 });
            ASSERT_EQ(events.mTightSizes.size(), 1u);
            EXPECT_EQ(events.mTightSizes[0].mMesh, MeshIndex(5));
            EXPECT_EQ(events.mTightSizes[0].mGeneration, 2u);
            EXPECT_EQ(events.mTightSizes[0].mBytes, 512u);

            std::ignore = device.handOver(SceneSlot::world(), empty.mScene, {});
            std::ignore = device.openFrame(events);
            EXPECT_EQ(events.mFinished, first);
            EXPECT_TRUE(events.mTightSizes.empty());
        }

        /// **The budget is the test's**, and a block it is told to refuse is answered refused and not held; **and so
        /// is the frame a block is answered on**: one asked to be answered after three openings is silent for two.
        TEST(RtxNullDeviceTest, takesItsBudgetItsRefusalsAndItsBlocksFrameFromTheTest)
        {
            NullDevice device(100);
            DeviceEvents events;
            EXPECT_EQ(device.openFrame(events).mCapBytes, 100u);
            device.setCap(200);
            device.refuseNextBlock();
            device.acquireBlock(BlockIndex(0), ArenaIndex{ 0 }, 64);
            device.acquireBlock(BlockIndex(1), ArenaIndex{ 0 }, 64);
            EXPECT_EQ(device.openFrame(events).mCapBytes, 200u);
            EXPECT_EQ(events.mBlocksRefused, std::vector<BlockIndex>{ BlockIndex(0) });
            EXPECT_EQ(events.mBlocksArrived, std::vector<BlockIndex>{ BlockIndex(1) });
            EXPECT_EQ(device.getBlocksHeld(), 1u);
            EXPECT_EQ(device.getBlocksAsked(), 2u);

            device.answerBlocksAfter(3);
            device.acquireBlock(BlockIndex(2), ArenaIndex{ 0 }, 64);
            for (std::uint32_t opening = 0; opening < 2; ++opening)
            {
                std::ignore = device.openFrame(events);
                EXPECT_TRUE(events.mBlocksArrived.empty()) << "opening " << opening;
            }
            std::ignore = device.openFrame(events);
            EXPECT_EQ(events.mBlocksArrived, std::vector<BlockIndex>{ BlockIndex(2) });
            std::ignore = device.openFrame(events);
            EXPECT_TRUE(events.mBlocksArrived.empty()) << "a block answered twice";
        }

        /// **An operation lands in a block that arrived, and a block goes back empty**: a stand into a block still
        /// asked dies, as one into a block never asked; a block given back with a slot standing in it dies.
        TEST(RtxNullDeviceTest, refusesAnOperationIntoNoBlockAndABlockGivenBackFull)
        {
            EmptyScene empty;
            const std::vector<ResidencyOp> stand{ StandImage{ .mTexture = TextureIndex(0), .mTo = sPlace } };
            Testing::expectAssertDies(
                [&] {
                    NullDevice device(0);
                    std::ignore = device.handOver(SceneSlot::world(), empty.mScene, stand);
                },
                "an operation into a block the device was never asked");
            Testing::expectAssertDies(
                [&] {
                    NullDevice device(0);
                    device.acquireBlock(sPlace.mBlock, ArenaIndex{ 0 }, 1024);
                    std::ignore = device.handOver(SceneSlot::world(), empty.mScene, stand);
                },
                "an operation into a block that has not arrived");
            Testing::expectAssertDies(
                [&] {
                    NullDevice device(0);
                    standBlock(device);
                    std::ignore = device.handOver(SceneSlot::world(), empty.mScene, stand);
                    device.releaseBlock(sPlace.mBlock);
                },
                "a block given back with something in it");
        }

        /// **What a card would corrupt in silence the null device refuses**: a slot stood twice, and one stood again
        /// before the epoch it was given back at finished. Given back at epoch 2, it is free once a frame's events say
        /// 2 finished, at the opening after the third hand-over.
        TEST(RtxNullDeviceTest, refusesASlotStoodTwiceOrBeforeItsEpoch)
        {
            EmptyScene empty;
            const StandImage stand{ .mTexture = TextureIndex(0), .mTo = sPlace };
            Testing::expectAssertDies(
                [&] {
                    NullDevice device(0);
                    standBlock(device);
                    std::ignore
                        = device.handOver(SceneSlot::world(), empty.mScene, std::vector<ResidencyOp>{ stand, stand });
                },
                "a slot stood twice");

            NullDevice device(0);
            DeviceEvents events;
            standBlock(device);
            std::ignore = device.handOver(SceneSlot::world(), empty.mScene, std::vector<ResidencyOp>{ stand });
            const std::vector<ResidencyOp> drop{ DropImage{ .mTexture = TextureIndex(0), .mFrom = sSlot } };
            EXPECT_EQ(device.handOver(SceneSlot::world(), empty.mScene, drop), DeviceEpoch{ .mValue = 2 });
            std::ignore = device.openFrame(events);
            Testing::expectAssertDies(
                [&] {
                    std::ignore = device.handOver(SceneSlot::world(), empty.mScene, std::vector<ResidencyOp>{ stand });
                },
                "a slot stood before the epoch it was given back at finished");
            std::ignore = device.handOver(SceneSlot::world(), empty.mScene, {});
            std::ignore = device.openFrame(events);
            ASSERT_EQ(events.mFinished, DeviceEpoch{ .mValue = 2 });
            std::ignore = device.handOver(SceneSlot::world(), empty.mScene, std::vector<ResidencyOp>{ stand });
        }
    }

    // gtest names the suite in identifiers it builds, so it is instantiated in the suite's own namespace.
    namespace Testing
    {
        INSTANTIATE_TYPED_TEST_SUITE_P(Null, ResidencyDeviceConformance, NullDeviceFactory);
    }
}
