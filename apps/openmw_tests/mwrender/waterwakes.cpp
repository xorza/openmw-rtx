#include <cstdint>
#include <optional>
#include <span>

#include <gtest/gtest.h>

#include <osg/Vec2d>

#include <apps/openmw/mwclass/npc.hpp>
#include <apps/openmw/mwrender/sceneframe.hpp>
#include <apps/openmw/mwrender/waterwakes.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/misc/worldposition.hpp>

namespace MWRender
{
    namespace
    {
        constexpr WaterState sWater{ .mHeight = 100.0f, .mEnabled = true, .mToggled = true };

        const auto sNobodyWades = [](const MWWorld::ConstPtr&) { return false; };
        const auto sEveryoneWades = [](const MWWorld::ConstPtr&) { return true; };

        /// Two cells and the actors that stand in them: references of one record, each a handle with its cell.
        struct Shore
        {
            Shore()
            {
                MWClass::Npc::registerSelf();
                mNpc.blank();
                mNpc.mId = ESM::RefId::stringRefId("wader");
                mPlaced.blank();
                mPlaced.mRefID = mNpc.mId;
                ESM::Cell cell;
                cell.blank();
                mNear.emplace(MWWorld::Cell(cell), mStore, mReaders);
                mFar.emplace(MWWorld::Cell(cell), mStore, mReaders);
            }

            /// A reference standing at `at`, which no float holds where its figures are not one.
            MWWorld::LiveCellRef<ESM::NPC> standing(const Misc::WorldPosition& at) const
            {
                MWWorld::LiveCellRef<ESM::NPC> reference(mPlaced, &mNpc);
                reference.mData.setWorldPosition(at);
                return reference;
            }

            ESM::NPC mNpc;
            ESM::CellRef mPlaced;
            MWWorld::ESMStore mStore;
            ESM::ReadersCache mReaders;
            std::optional<MWWorld::CellStore> mNear;
            std::optional<MWWorld::CellStore> mFar;
        };

        /// **A strike rings the water where it landed, near enough the surface**: within twenty units
        /// of it, above or below, a ring of twelve at its place on the water; 19 under it rings and 20
        /// over it does not. Pressed once, on the frame after it. **Where it landed whole**: a hundred cells
        /// out, at a 256th short of a float along x and a 512th past one along y, the ring stands on no float.
        TEST(WaterWakesTest, aStrikeNearTheSurfaceRingsWhereItLandedOnce)
        {
            WaterWakes wakes;
            wakes.strike(Misc::WorldPosition(10.0, -5.0, 81.0));
            wakes.strike(Misc::WorldPosition(30.0, 40.0, 120.0));

            const std::span<const WaterRing> rings = wakes.decide(sWater, true, sNobodyWades);
            ASSERT_EQ(rings.size(), 1u);
            EXPECT_EQ(rings[0], (WaterRing{ .mAt = osg::Vec2d(10.0, -5.0), .mSize = 12.0f }));

            EXPECT_TRUE(wakes.decide(sWater, true, sNobodyWades).empty()) << "a strike rang twice";

            wakes.strike(Misc::WorldPosition(-966934.37109375, 94475.689453125, 100.0));
            const std::span<const WaterRing> far = wakes.decide(sWater, true, sNobodyWades);
            ASSERT_EQ(far.size(), 1u);
            EXPECT_EQ(far[0].mAt, osg::Vec2d(-966934.37109375, 94475.689453125));
        }

        /// **A frame the simulation stood still on presses nothing and keeps its strikes** for the
        /// frame it runs again; hidden water drops them, as a world not drawn does (`dropStrikes`).
        TEST(WaterWakesTest, aStillFrameKeepsItsStrikesAndHiddenWaterDropsThem)
        {
            WaterWakes wakes;
            wakes.strike(Misc::WorldPosition(1.0, 2.0, 100.0));
            EXPECT_TRUE(wakes.decide(sWater, false, sEveryoneWades).empty());
            EXPECT_EQ(wakes.decide(sWater, true, sNobodyWades).size(), 1u) << "the still frame lost its strike";

            wakes.strike(Misc::WorldPosition(1.0, 2.0, 100.0));
            const WaterState hidden{ .mHeight = 100.0f, .mEnabled = true, .mToggled = false };
            EXPECT_TRUE(wakes.decide(hidden, true, sEveryoneWades).empty());
            EXPECT_TRUE(wakes.decide(sWater, true, sNobodyWades).empty()) << "hidden water kept a strike";

            wakes.strike(Misc::WorldPosition(1.0, 2.0, 100.0));
            wakes.dropStrikes();
            EXPECT_TRUE(wakes.decide(sWater, true, sNobodyWades).empty()) << "a dropped strike rang";
        }

        /// **An actor that wades rings the water where it stands, every frame, and one that does not rings
        /// none.** Two actors kept, one of them added twice; the one `wades` answers for presses a ring of twelve
        /// at its own position, whole, on each frame decided, and none once it is removed. A handle that stands
        /// in no cell is asked nothing.
        TEST(WaterWakesTest, anActorThatWadesRingsWhereItStandsEveryFrame)
        {
            Shore shore;
            MWWorld::LiveCellRef<ESM::NPC> wader = shore.standing(Misc::WorldPosition(-966934.37109375, 8.5, 90.0));
            MWWorld::LiveCellRef<ESM::NPC> dry = shore.standing(Misc::WorldPosition(4.0, 5.0, 300.0));
            MWWorld::LiveCellRef<ESM::NPC> nowhere = shore.standing(Misc::WorldPosition(7.0, 7.0, 100.0));
            const MWWorld::Ptr wading(&wader, &*shore.mNear);
            const MWWorld::Ptr parched(&dry, &*shore.mNear);

            WaterWakes wakes;
            wakes.add(wading);
            wakes.add(wading);
            wakes.add(parched);
            wakes.add(MWWorld::Ptr(&nowhere, nullptr));

            std::uint32_t asked = 0;
            const auto wades = [&](const MWWorld::ConstPtr& actor) {
                ++asked;
                return actor != parched;
            };
            for (std::uint32_t frame = 0; frame < 2; ++frame)
            {
                const std::span<const WaterRing> rings = wakes.decide(sWater, true, wades);
                ASSERT_EQ(rings.size(), 1u) << frame;
                EXPECT_EQ(rings[0], (WaterRing{ .mAt = osg::Vec2d(-966934.37109375, 8.5), .mSize = 12.0f }));
            }
            EXPECT_EQ(asked, 4u) << "two actors in a cell asked on each of two frames, and the third never";

            wakes.remove(wading);
            EXPECT_TRUE(wakes.decide(sWater, true, wades).empty());
        }

        /// **An actor that left a cell for another goes on ringing once the cell it left unloads**, told of by
        /// `updatePtr`; one never told of is forgotten with its cell, and the player is spared whatever cell its
        /// handle names. The moved actor is another reference in the other cell, as `CellStore::moveTo` makes it.
        TEST(WaterWakesTest, anActorMovedToAnotherCellOutlastsTheCellItLeft)
        {
            Shore shore;
            MWWorld::LiveCellRef<ESM::NPC> before = shore.standing(Misc::WorldPosition(1.0, 1.0, 100.0));
            MWWorld::LiveCellRef<ESM::NPC> after = shore.standing(Misc::WorldPosition(9000.0, 1.0, 100.0));
            MWWorld::LiveCellRef<ESM::NPC> stayed = shore.standing(Misc::WorldPosition(2.0, 2.0, 100.0));
            MWWorld::LiveCellRef<ESM::NPC> played = shore.standing(Misc::WorldPosition(3.0, 3.0, 100.0));
            MWWorld::LiveCellRef<ESM::NPC> stranger = shore.standing(Misc::WorldPosition(4.0, 4.0, 100.0));
            const MWWorld::Ptr player(&played, &*shore.mNear);

            WaterWakes wakes;
            wakes.add(MWWorld::Ptr(&before, &*shore.mNear));
            wakes.add(MWWorld::Ptr(&stayed, &*shore.mNear));
            wakes.add(player);
            wakes.updatePtr(MWWorld::Ptr(&before, &*shore.mNear), MWWorld::Ptr(&after, &*shore.mFar));
            // An actor never kept renews nothing: the one that stayed is not moved by another's word.
            wakes.updatePtr(MWWorld::Ptr(&stranger, &*shore.mNear), MWWorld::Ptr(&stayed, &*shore.mFar));

            wakes.removeCell(*shore.mNear, player);
            const std::span<const WaterRing> rings = wakes.decide(sWater, true, sEveryoneWades);
            ASSERT_EQ(rings.size(), 2u);
            EXPECT_EQ(rings[0].mAt, osg::Vec2d(9000.0, 1.0)) << "the moved actor, where it stands now";
            EXPECT_EQ(rings[1].mAt, osg::Vec2d(3.0, 3.0)) << "the player";

            wakes.removeCell(*shore.mFar, player);
            EXPECT_EQ(wakes.decide(sWater, true, sEveryoneWades).size(), 1u) << "the player alone";
        }
    }
}
