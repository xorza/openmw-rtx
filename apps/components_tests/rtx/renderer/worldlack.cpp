#include <gtest/gtest.h>

#include <components/rtx/renderer/worldlack.hpp>

namespace Rtx
{
    namespace
    {
        /// **A frame lacks nothing where no cell is left to stand and nothing demanded stands nothing, and is whole
        /// where nothing arrived on it either**: each of the four alone keeps a frame from whole, and content
        /// arriving alone keeps none from lacking nothing. A texture the feed deferred drew its stand-in as one
        /// missing did: 2 + 3 = 5 stand-ins.
        TEST(RtxWorldLackTest, aFrameLacksNothingWhateverArrivedAndIsWholeWhereNothingDid)
        {
            constexpr WorldLack nothing{};
            static_assert(nothing.lacksNothing());
            static_assert(nothing.isWhole());

            constexpr WorldLack arriving{ .mArriving = true };
            static_assert(arriving.lacksNothing());
            static_assert(!arriving.isWhole());

            constexpr WorldLack cells{ .mCellsToStand = 1 };
            static_assert(!cells.lacksNothing());
            static_assert(!cells.isWhole());

            constexpr WorldLack texture{ .mMissing = { .mArrived = 1 } };
            static_assert(!texture.lacksNothing());
            static_assert(!texture.isWhole());

            constexpr WorldLack mesh{ .mMissing = { .mMeshes = 1 } };
            static_assert(!mesh.lacksNothing());
            static_assert(!mesh.isWhole());
            static_assert(mesh.standIns() == 0);

            constexpr WorldLack deferred{ .mDeferred = 1 };
            static_assert(!deferred.lacksNothing());
            static_assert(!deferred.isWhole());
            static_assert(deferred.standIns() == 1);
            static_assert((WorldLack{ .mMissing = { .mAsked = 2, .mMeshes = 4 }, .mDeferred = 3 }.standIns() == 5));
        }

        /// **The most two frames lacked is the most of each count, and arriving where either was**: each kind of
        /// missing content set higher on one side or the other, so a kind left out of the most is a kind this finds;
        /// the two counts of meshes for room, which total nothing, among them.
        TEST(RtxWorldLackTest, theMostOfTwoIsTheMostOfEachCount)
        {
            constexpr WorldLack left{ .mCellsToStand = 3,
                .mMissing = { .mAsked = 1,
                    .mArrived = 20,
                    .mUnaskedFiles = 3,
                    .mUnaskedBakes = 40,
                    .mUnaskedComposites = 5,
                    .mUnaskedForRoom = 60,
                    .mMeshes = 7,
                    .mMeshesForRoom = 80,
                    .mMeshesForRoomLarge = 9 },
                .mDeferred = 11,
                .mArriving = false };
            constexpr WorldLack right{ .mCellsToStand = 2,
                .mMissing = { .mAsked = 10,
                    .mArrived = 2,
                    .mUnaskedFiles = 30,
                    .mUnaskedBakes = 4,
                    .mUnaskedComposites = 50,
                    .mUnaskedForRoom = 6,
                    .mMeshes = 70,
                    .mMeshesForRoom = 8,
                    .mMeshesForRoomLarge = 90 },
                .mDeferred = 4,
                .mArriving = true };
            constexpr WorldLack both{ .mCellsToStand = 3,
                .mMissing = { .mAsked = 10,
                    .mArrived = 20,
                    .mUnaskedFiles = 30,
                    .mUnaskedBakes = 40,
                    .mUnaskedComposites = 50,
                    .mUnaskedForRoom = 60,
                    .mMeshes = 70,
                    .mMeshesForRoom = 80,
                    .mMeshesForRoomLarge = 90 },
                .mDeferred = 11,
                .mArriving = true };
            EXPECT_EQ(most(left, right), both);
            EXPECT_EQ(most(right, left), both);
            EXPECT_EQ(most(left, left), left);
        }
    }
}
