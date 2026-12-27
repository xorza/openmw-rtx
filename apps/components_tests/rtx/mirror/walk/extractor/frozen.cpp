#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Callback>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/LOD>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Node>
#include <osg/PolygonMode>
#include <osg/StateSet>
#include <osg/Switch>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/worldwalk.hpp>
#include <components/rtx/containers/steadymap.hpp>
#include <components/rtx/mirror/cells/cellstreamer.hpp>
#include <components/rtx/mirror/cells/worldaround.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/walk/sceneextractor.hpp>
#include <components/rtx/scene/placementtable.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/refusals.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// The world's shape as the game builds it (root, cell group, a transform per reference), walked
        /// through `SceneExtractor::WorldWalk`, the one walk that freezes, at the stamp depth production states.
        class RtxFrozenSubtreeTest : public RtxSceneExtractorTest
        {
        protected:
            RtxFrozenSubtreeTest()
            {
                mExtractor.setStampDepth(2);
                mRoot->addChild(mCell);
            }

            ~RtxFrozenSubtreeTest() override { detachWorld(mExtractor, mRing); }

            /// A reference at `place`, holding one quad of its own.
            osg::ref_ptr<osg::MatrixTransform> addReference(const osg::Vec3f& place)
            {
                osg::ref_ptr<osg::MatrixTransform> reference = new osg::MatrixTransform(osg::Matrix::translate(place));
                reference->addChild(makeQuad());
                mCell->addChild(reference);
                return reference;
            }

            /// One frame: the walk, and the sweep that follows it.
            ExtractionStats frame()
            {
                mScene.clearPlacement();
                mRing.follow(WorldAround{});
                const ExtractionStats stats = walkWorld(mExtractor, *mRoot, WalkTold{ .mFrame = mFrame++ }, mRing);
                mExtractor.retire();
                return stats;
            }

            /// Where the one placement standing stands.
            osg::Vec3f standing() const
            {
                osg::Vec3f found(-1.0f, -1.0f, -1.0f);
                mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                    found = row.mInstance.mTransform.getTrans().narrowed();
                });
                return found;
            }

            osg::ref_ptr<osg::Group> mRoot = new osg::Group;
            osg::ref_ptr<osg::Group> mCell = new osg::Group;
            std::size_t mFrame = 1;
            CellStreamer mRing{ mExtractor };
        };

        /// **A reference nothing changes is walked once and passed after**, its rows kept through
        /// every sweep it is not walked in; **moved, it is walked and placed where it went**, walked
        /// again on the frame it first stands still there, and frozen then; **taken off the graph,
        /// it is swept.**
        ///
        /// `mMeshesReused` counts what a walk resolved, so a passed reference adds none; `mInstances`
        /// counts the placement either way, and `mPassedFrozen` the quad a pass stood.
        TEST_F(RtxFrozenSubtreeTest, aStillReferenceIsPassedAndKeptAndAMovedOneIsWalkedAgain)
        {
            const osg::ref_ptr<osg::MatrixTransform> reference = addReference(osg::Vec3f(10.0f, 0.0f, 0.0f));

            const ExtractionStats first = frame();
            EXPECT_EQ(first.mMeshesAdded, 1u);
            EXPECT_EQ(first.mInstances, 1u);

            for (std::int32_t again = 0; again < 3; ++again)
            {
                const ExtractionStats passed = frame();
                EXPECT_EQ(passed.mMeshesReused, 0u) << "a frozen reference was walked";
                EXPECT_EQ(passed.mInstances, 1u) << "a passed reference was not counted";
                EXPECT_EQ(passed.mPassedFrozen, 1u) << "what a pass stood was not counted";
                EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u) << "a sweep dropped what a hold keeps";
                EXPECT_EQ(standing(), osg::Vec3f(10.0f, 0.0f, 0.0f));
            }

            reference->setMatrix(osg::Matrix::translate(0.0f, 20.0f, 0.0f));
            const ExtractionStats moved = frame();
            EXPECT_EQ(moved.mMeshesReused, 1u) << "a moved reference was passed";
            EXPECT_EQ(moved.mPassedFrozen, 0u);
            EXPECT_EQ(standing(), osg::Vec3f(0.0f, 20.0f, 0.0f));

            EXPECT_EQ(frame().mMeshesReused, 1u) << "it froze on the frame it moved";
            const ExtractionStats refrozen = frame();
            EXPECT_EQ(refrozen.mMeshesReused, 0u) << "it did not freeze where it went";
            EXPECT_EQ(standing(), osg::Vec3f(0.0f, 20.0f, 0.0f));

            mCell->removeChild(reference);
            frame();
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 0u) << "a frozen reference outlived its node";
        }

        /// **A reference that stands something at a place that is not finite freezes all the same**,
        /// with nothing of that drawable held: it stood nothing and no resolver met it. The quad
        /// beside it stands, the reference is passed from the second frame on, and the one refusal
        /// stays.
        TEST_F(RtxFrozenSubtreeTest, aReferenceWithAPlaceThatIsNotFiniteFreezesHoldingNothingOfIt)
        {
            const osg::ref_ptr<osg::MatrixTransform> reference = addReference(osg::Vec3f(10.0f, 0.0f, 0.0f));
            osg::Matrix broken;
            broken(3, 0) = std::numeric_limits<double>::quiet_NaN();
            osg::ref_ptr<osg::MatrixTransform> nowhere = new osg::MatrixTransform(broken);
            nowhere->addChild(makeQuad());
            reference->addChild(nowhere);

            EXPECT_EQ(frame().mInstances, 1u);
            for (std::int32_t again = 0; again < 3; ++again)
            {
                const ExtractionStats passed = frame();
                EXPECT_EQ(passed.mPassedFrozen, 1u) << "the reference did not freeze";
                EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u);
                EXPECT_EQ(standing(), osg::Vec3f(10.0f, 0.0f, 0.0f));
                EXPECT_EQ(mScene.refusals().count(Refused::Mesh), 1u);
            }

            mCell->removeChild(reference);
            frame();
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 0u);
        }

        /// **A reference whose quad a wireframe draws as lines freezes, the quad refused once by the mesh reader**,
        /// its two keys passed from the second frame on — the quad beside it, which stands, and the refused drawable,
        /// whose refusal the resolver keeps and the frozen root holds, where a T_Test_PC cube under the repack refused
        /// past the resolver left the root holding a mesh nothing had resolved.
        TEST_F(RtxFrozenSubtreeTest, aReferenceWithAWireframeQuadFreezesWithTheQuadRefusedOnce)
        {
            const osg::ref_ptr<osg::MatrixTransform> reference = addReference(osg::Vec3f(10.0f, 0.0f, 0.0f));
            osg::ref_ptr<osg::Geometry> wire = makeQuad();
            wire->getOrCreateStateSet()->setAttribute(
                new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK, osg::PolygonMode::LINE));
            reference->addChild(wire);

            EXPECT_EQ(frame().mInstances, 1u);
            for (std::int32_t again = 0; again < 3; ++again)
            {
                const ExtractionStats passed = frame();
                EXPECT_EQ(passed.mPassedFrozen, 2u) << "the reference did not freeze";
                EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u);
                EXPECT_EQ(mScene.refusals().count(Refused::Mesh), 1u);
            }

            mCell->removeChild(reference);
            frame();
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 0u);
        }

        /// **A reference that changes on its own is walked on every frame**: a controller on its
        /// root, a state set a controller writes, a switch anywhere under it. And **what the game
        /// hangs on a frozen root thaws it**: a state set, which an enchantment's glow is, or a child.
        /// **A level of detail does not change**: the walk takes the nearest level, which the ranges
        /// choose and not the eye, so its reference freezes standing that level alone.
        TEST_F(RtxFrozenSubtreeTest, aReferenceThatChangesIsWalkedEveryFrameAndOneTheGameChangesThaws)
        {
            const std::vector<std::pair<const char*, std::function<void(osg::MatrixTransform&)>>> changing{
                { "a controller", [](osg::MatrixTransform& root) { root.setUpdateCallback(new osg::Callback); } },
                { "an animated state set",
                    [](osg::MatrixTransform& root) {
                        root.getOrCreateStateSet()->setUpdateCallback(new osg::StateSet::Callback);
                    } },
                { "a switch",
                    [](osg::MatrixTransform& root) {
                        osg::ref_ptr<osg::Switch> branches = new osg::Switch;
                        branches->addChild(makeQuad(), true);
                        root.addChild(branches);
                    } },
            };

            for (const auto& [what, make] : changing)
            {
                const osg::ref_ptr<osg::MatrixTransform> reference = addReference(osg::Vec3f());
                make(*reference);

                frame();
                for (std::int32_t again = 0; again < 2; ++again)
                    EXPECT_GT(frame().mMeshesReused, 0u) << what << " froze";

                mCell->removeChild(reference);
                frame();
            }

            {
                const osg::ref_ptr<osg::MatrixTransform> leveled = addReference(osg::Vec3f());
                osg::ref_ptr<osg::LOD> levels = new osg::LOD;
                levels->addChild(makeQuad(), 100.0f, 1000.0f);
                levels->addChild(makeQuad(), 0.0f, 100.0f);
                leveled->addChild(levels);

                frame();
                const ExtractionStats passed = frame();
                EXPECT_EQ(passed.mMeshesReused, 0u) << "a level of detail kept its reference walked";
                // Its own quad and the nearer level, and not the farther one.
                EXPECT_EQ(passed.mPassedFrozen, 2u);

                mCell->removeChild(leveled);
                frame();
            }

            const osg::ref_ptr<osg::MatrixTransform> reference = addReference(osg::Vec3f());
            frame();
            ASSERT_EQ(frame().mMeshesReused, 0u);

            reference->getOrCreateStateSet();
            EXPECT_EQ(frame().mMeshesReused, 1u) << "a state set hung on the root left it frozen";
            EXPECT_EQ(frame().mMeshesReused, 1u) << "it froze on the frame the state set was hung";
            EXPECT_EQ(frame().mMeshesReused, 0u);

            reference->addChild(makeQuad());
            const ExtractionStats grown = frame();
            EXPECT_EQ(grown.mMeshesReused, 1u) << "a child given to the root left it frozen";
            EXPECT_EQ(grown.mMeshesAdded, 1u) << "the child it was given";
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 2u);
            mCell->removeChild(reference);
            frame();

            // **A controller the game hangs deep inside a frozen root thaws it**, as a `PlayGroup`
            // hangs one on a bone of an activator that had no idle group: the root's face does not
            // change, and OpenSceneGraph counts the callback up to it.
            const osg::ref_ptr<osg::MatrixTransform> still = addReference(osg::Vec3f());
            osg::ref_ptr<osg::MatrixTransform> part = new osg::MatrixTransform;
            part->addChild(makeQuad());
            osg::ref_ptr<osg::Group> holder = new osg::Group;
            holder->addChild(part);
            still->addChild(holder);
            frame();
            ASSERT_EQ(frame().mMeshesReused, 0u);

            part->setUpdateCallback(new osg::Callback);
            part->setMatrix(osg::Matrix::translate(0.0f, 0.0f, 5.0f));
            EXPECT_GT(frame().mMeshesReused, 0u) << "a controller hung deep inside a frozen root left it frozen";
            EXPECT_GT(frame().mMeshesReused, 0u) << "a root with a controller under it froze";
        }

        /// **A reference the game moves on every frame — a door turning — is walked on every frame
        /// and freezes on none**, placed where each frame put it; the first frame it stands still is
        /// walked once more, and the one after passes it. Freezing it on each frame it moved held
        /// and gave back every entry it stands on, and allocated and freed its run, on every frame.
        TEST_F(RtxFrozenSubtreeTest, aReferenceMovedOnEveryFrameIsWalkedAndFreezesOnceItStandsStill)
        {
            const osg::ref_ptr<osg::MatrixTransform> reference = addReference(osg::Vec3f());
            frame();
            ASSERT_EQ(frame().mMeshesReused, 0u) << "a still reference froze";

            for (std::int32_t step = 1; step <= 4; ++step)
            {
                reference->setMatrix(osg::Matrix::translate(static_cast<float>(step), 0.0f, 0.0f));
                EXPECT_EQ(frame().mMeshesReused, 1u) << "step " << step << " passed a moving reference";
                EXPECT_EQ(standing(), osg::Vec3f(static_cast<float>(step), 0.0f, 0.0f)) << "step " << step;
                EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u) << "step " << step;
            }

            EXPECT_EQ(frame().mMeshesReused, 1u) << "it froze on a frame it moved";
            EXPECT_EQ(frame().mMeshesReused, 0u) << "standing still, it did not freeze";
            EXPECT_EQ(standing(), osg::Vec3f(4.0f, 0.0f, 0.0f));
        }

        /// **A controller under a node the walk does not see keeps its reference walked**, and what
        /// it shows stands on the frame it shows it: a `VisController` hides its node from the walk
        /// with a mask and keeps running under it. Frozen, the root would have kept the part hidden
        /// for good, since nothing its face reads changes when the mask does.
        TEST_F(RtxFrozenSubtreeTest, aControllerUnderAHiddenNodeKeepsItsReferenceWalked)
        {
            const osg::ref_ptr<osg::MatrixTransform> reference = addReference(osg::Vec3f());
            osg::ref_ptr<osg::Group> hidden = new osg::Group;
            hidden->setNodeMask(0);
            hidden->setUpdateCallback(new osg::Callback);
            hidden->addChild(makeQuad());
            reference->addChild(hidden);

            frame();
            for (std::int32_t again = 0; again < 2; ++again)
            {
                EXPECT_EQ(frame().mMeshesReused, 1u) << "a root with a hidden controller under it froze";
                EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u) << "the hidden part stood";
            }

            hidden->setNodeMask(~0u);
            EXPECT_EQ(frame().mInstances, 2u) << "the part its controller showed did not stand";
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 2u);
        }

        /// **A frozen root that an unstamped sibling's going moves to another place is walked again
        /// there**, and the root that moves into its old place stands beside it. An unstamped root's
        /// identity is its place among its siblings, so the root after it, walked, would key its
        /// drawable as the frozen root's held one, and the two would stand as one placement.
        TEST_F(RtxFrozenSubtreeTest, aFrozenRootWhosePlaceMovesIsWalkedAgain)
        {
            const osg::ref_ptr<osg::MatrixTransform> before = addReference(osg::Vec3f(0.0f, 0.0f, 0.0f));
            addReference(osg::Vec3f(10.0f, 0.0f, 0.0f));
            const osg::ref_ptr<osg::MatrixTransform> after = addReference(osg::Vec3f(20.0f, 0.0f, 0.0f));
            after->setUpdateCallback(new osg::Callback);

            frame();
            EXPECT_EQ(frame().mPassedFrozen, 2u) << "the two still references did not freeze";

            mCell->removeChild(before);
            frame();
            std::vector<float> standingAt;
            mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                standingAt.push_back((row.mInstance.mTransform.getTrans().narrowed()).x());
            });
            std::sort(standingAt.begin(), standingAt.end());
            EXPECT_EQ(standingAt, (std::vector<float>{ 10.0f, 20.0f })) << "the two that stayed did not both stand";
        }

        /// **A walk that threw in the middle of a reference's record leaves no record open**: the
        /// walk after it records its own references as any walk does, where a record left open
        /// was a reference root recorded inside another.
        TEST_F(RtxFrozenSubtreeTest, aWalkThatThrowsInsideAReferenceLeavesNoRecordOpen)
        {
            const osg::ref_ptr<osg::MatrixTransform> broken = addReference(osg::Vec3f());
            broken->addChild(new Throwing);
            EXPECT_THROW(frame(), std::runtime_error);

            mCell->removeChild(broken);
            addReference(osg::Vec3f(10.0f, 0.0f, 0.0f));
            EXPECT_EQ(frame().mInstances, 1u);
            EXPECT_EQ(frame().mPassedFrozen, 1u) << "the walk after the throw recorded nothing";
        }

        /// **A walk that throws while it stands open closes all the same**, as the ring's collect may between the
        /// descent and the close: the throw arrives, the extractor walks again and finds nothing added, and the scene
        /// is still marked, so what the walk stood is swept by the retire after it once the reference is gone.
        TEST_F(RtxFrozenSubtreeTest, aWalkThatThrowsWhileItStandsOpenClosesItsPass)
        {
            const osg::ref_ptr<osg::MatrixTransform> reference = addReference(osg::Vec3f());
            const auto throwInside = [&] {
                const SceneExtractor::WorldWalk open(mExtractor, *mRoot, 0, WalkTold{ .mFrame = mFrame++ });
                throw std::runtime_error("what stands beside the graph");
            };
            EXPECT_THROW(throwInside(), std::runtime_error);
            expectAssertDies([&] { mScene.orderLights(); }, "a call out of its turn");

            const ExtractionStats after = frame();
            EXPECT_EQ(after.mMeshesAdded, 0u) << "the open walk stood nothing";
            EXPECT_EQ(after.mInstances, 1u);

            mCell->removeChild(reference);
            frame();
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 0u);
        }

        /// **A world's walk is closed once and never left open**, and a detach is closed where it was opened.
        TEST_F(RtxFrozenSubtreeTest, aWalkLeftOpenOrADetachOutOfItsTurnDies)
        {
            expectAssertDies(
                [&] { const SceneExtractor::WorldWalk open(mExtractor, *mRoot, 0, WalkTold{ .mFrame = mFrame }); },
                "a world's walk left open");
            expectAssertDies([&] { mExtractor.closeDetach(); }, "a call out of its turn");
            expectAssertDies(
                [&] {
                    mExtractor.openDetach();
                    mExtractor.retire();
                },
                "a call out of its turn");
        }

        /// **A reference a walk froze before it threw is filed once, and lets go of all it held**: the walk after
        /// meets it again, and the two freezes of it file as one; taken off the graph, nothing of it stays.
        TEST_F(RtxFrozenSubtreeTest, aReferenceFrozenBeforeAThrowFilesOnceAndLetsGoOfEverything)
        {
            const osg::ref_ptr<osg::MatrixTransform> kept = addReference(osg::Vec3f(10.0f, 0.0f, 0.0f));
            const osg::ref_ptr<osg::MatrixTransform> broken = addReference(osg::Vec3f());
            broken->addChild(new Throwing);
            EXPECT_THROW(frame(), std::runtime_error);

            mCell->removeChild(broken);
            EXPECT_EQ(frame().mMeshesReused, 1u) << "frozen before the throw, and walked again";
            const ExtractionStats passed = frame();
            EXPECT_EQ(passed.mPassedFrozen, 1u) << "filed once and frozen";
            EXPECT_EQ(passed.mMeshesReused, 0u);
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u);

            mCell->removeChild(kept);
            frame();
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 0u) << "a hold of the throw's freeze outlived it";
            EXPECT_EQ(mExtractor.countPastRoom(), PastRoom{});
        }

        /// A world whose frozen roots have room for sixteen, which the table rounds up to what a table reserved alike
        /// holds.
        class RtxFrozenRootsRoomTest : public testing::Test
        {
        protected:
            static constexpr std::size_t sRoom = 16;

            RtxFrozenRootsRoomTest()
            {
                mExtractor.setStampDepth(2);
                mRoot->addChild(mCell);
            }

            ~RtxFrozenRootsRoomTest() override { detachWorld(mExtractor, mRing); }

            static ExtractorRoom room()
            {
                ExtractorRoom world = sWorldExtractorRoom;
                world.mFrozen = sRoom;
                return world;
            }

            /// How many roots the table holds before a new one moves every entry.
            static std::size_t tableRoom()
            {
                SteadyMap<std::int32_t, std::int32_t> alike;
                alike.reserve(sRoom);
                return alike.max_load();
            }

            ExtractionStats walk()
            {
                mScene.clearPlacement();
                mRing.follow(WorldAround{});
                const ExtractionStats stats = walkWorld(mExtractor, *mRoot, WalkTold{ .mFrame = mFrame++ }, mRing);
                mExtractor.retire();
                return stats;
            }

            /// One more reference, apart from every other, holding one quad of its own.
            osg::ref_ptr<osg::MatrixTransform> addReference(float x)
            {
                osg::ref_ptr<osg::MatrixTransform> reference = new osg::MatrixTransform(
                    osg::Matrix::translate(x, static_cast<float>(mCell->getNumChildren()), 0.0f));
                reference->addChild(makeQuad());
                mCell->addChild(reference);
                return reference;
            }

            WalkContext mContext{};
            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities };
            SceneExtractor mExtractor{ mScene, mContext, room(), HoldTier::Shown };
            CellStreamer mRing{ mExtractor };
            osg::ref_ptr<osg::Group> mRoot = new osg::Group;
            osg::ref_ptr<osg::Group> mCell = new osg::Group;
            std::size_t mFrame = 1;
        };

        /// **A walk that replaces every reference keeps the frozen roots in their room**: the roots it left are
        /// thawed before the ones it met are filed, so the map holds one grid and never two. Sixteen references in
        /// a room of sixteen; sixteen others in their place on one walk, 32 with the grid they replaced, arrive past
        /// none of it, and freeze.
        TEST_F(RtxFrozenRootsRoomTest, aWalkThatReplacesEveryReferenceKeepsTheFrozenRootsInTheirRoom)
        {
            ASSERT_LT(tableRoom(), 2 * sRoom) << "two grids fit the table, and the walk proves nothing";
            const auto fill = [&](float x) {
                mCell->removeChildren(0, mCell->getNumChildren());
                for (std::size_t at = 0; at < sRoom; ++at)
                    addReference(x);
            };

            fill(0.0f);
            walk();
            EXPECT_EQ(walk().mPassedFrozen, sRoom) << "the first grid froze";
            fill(100.0f);
            walk();
            EXPECT_EQ(mExtractor.countPastRoom(), PastRoom{}) << "the grid left and the grid met were held at once";
            EXPECT_EQ(walk().mPassedFrozen, sRoom) << "the second grid froze";
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, sRoom);
        }

        /// **A root filed twice takes no room the second time**: frozen by a walk that threw and again by the walk
        /// after, it files once, and its second filing adds no key, so it moves nothing even where the table
        /// stands full once the first is in.
        TEST_F(RtxFrozenRootsRoomTest, aRootFiledTwiceIntoATableItFillsIsNotPastItsRoom)
        {
            // One root short of full, no more than the room's worth arriving a walk.
            const std::size_t full = tableRoom();
            while (mCell->getNumChildren() + 1 < full)
            {
                const std::size_t arriving = std::min(sRoom, full - 1 - mCell->getNumChildren());
                for (std::size_t at = 0; at < arriving; ++at)
                    addReference(0.0f);
                walk();
            }

            addReference(0.0f);
            const osg::ref_ptr<osg::MatrixTransform> broken = addReference(0.0f);
            broken->addChild(new Throwing);
            EXPECT_THROW(walk(), std::runtime_error);

            mCell->removeChild(broken);
            walk();
            EXPECT_EQ(mExtractor.countPastRoom(), PastRoom{})
                << "the second filing of one root was counted as a new key";
            EXPECT_EQ(walk().mPassedFrozen, full) << "every root filed, the last of them once";
        }

        /// **A view that sees another part of the world walks every reference again**: a mask
        /// that changes thaws what froze under the old one.
        TEST_F(RtxFrozenSubtreeTest, aMaskThatChangesThawsEveryReference)
        {
            addReference(osg::Vec3f());
            addReference(osg::Vec3f(5.0f, 0.0f, 0.0f));
            frame();
            ASSERT_EQ(frame().mMeshesReused, 0u);

            mExtractor.setTraversalMask(~1u);
            EXPECT_EQ(frame().mMeshesReused, 2u);
            EXPECT_EQ(frame().mMeshesReused, 0u) << "they did not freeze under the new mask";
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 2u);
        }
    }
}
