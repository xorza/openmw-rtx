#include <array>
#include <cstdint>
#include <utility>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Matrixd>
#include <osg/Node>
#include <osg/StateSet>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/observer_ptr>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/sceneholds.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/walk/sceneextractor.hpp>
#include <components/rtx/scene/deformertable.hpp>
#include <components/rtx/scene/instancerecord.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/placementtable.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/sceneutil/stableidentity.hpp>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// What the walk stopped finding leaves the scene, and what stayed keeps working.
        ///
        /// **The whole reason this exists is not memory but identity.** The mesh cache is keyed on the
        /// `osg::Drawable*`, so a crate met in a second cell resolves to the one already uploaded, but an address
        /// the engine freed on a cell unload can be handed straight back for something else; sweeping stops the
        /// next thing allocated there inheriting a mesh it has nothing to do with.
        ///
        /// **The torn figure a change of clothes produced.** `NpcAnimation::updateParts` frees changed body parts
        /// and builds replacements, which the allocator may put exactly where a retired one was. The entry owns its
        /// subject, so that address is not available again until the sweep lets go, which makes the identity true
        /// rather than likely.
        TEST_F(RtxSceneExtractorTest, aDrawableTheGraphLetGoKeepsItsAddressUntilTheSweepReleasesIt)
        {

            osg::ref_ptr<osg::Group> root = new osg::Group;
            osg::ref_ptr<osg::Geometry> part = makeQuad();
            root->addChild(part);

            walk(*root);
            ASSERT_EQ(mScene.meshes().getRows().size(), 1u);

            // The epoch this opens is what the walk below is measured against, so the sweep at the
            // end has something to find stale.
            ASSERT_TRUE(mExtractor.retire().empty());

            const osg::Geometry* was = part.get();
            osg::observer_ptr<osg::Geometry> watch = part;

            // The graph lets go, and so does the test. Nothing outside the extractor holds it now.
            root->removeChild(part);
            part = nullptr;
            ASSERT_EQ(was->referenceCount(), 1) << "something other than the identity map is holding it";
            ASSERT_TRUE(watch.valid()) << "the map let it go while its entry still stood";

            // So the replacement cannot land where it was: the address is spoken for.
            osg::ref_ptr<osg::Geometry> replacement = makeQuad();
            static_cast<osg::Vec3Array*>(replacement->getVertexArray())->at(0).z() = 5.0f;
            ASSERT_NE(replacement.get(), was) << "the replacement landed on the retired part's address";

            root->addChild(replacement);
            mScene.clearPlacement();

            const ExtractionStats again = walk(*root, 0, 1);
            EXPECT_EQ(again.mMeshesAdded, 1u) << "the replacement resolved to the retired part's mesh";
            EXPECT_EQ(again.mMeshesReused, 0u);

            // Two slots, and the new one carries its own vertices rather than the retired one's.
            ASSERT_EQ(mScene.meshes().getRows().size(), 2u);
            EXPECT_EQ(mScene.meshes().getArrival(MeshIndex(1)).mPositions[0].z(), 5.0f);

            // **And the sweep is what lets go**, into the extractor's sink and not on the frame thread: the drawable
            // outlives its entry by the sink's one reference, until the owner hands the sink to whatever releases the
            // game's own (here, a clear). A caller that never sweeps holds every drawable it has ever walked.
            const Retirement went = mExtractor.retire();
            EXPECT_EQ(went.mMeshes, 1u);
            ASSERT_TRUE(watch.valid()) << "the sweep dropped the drawable on the frame thread";
            EXPECT_EQ(was->referenceCount(), 1) << "something other than the sink is holding it";
            mExtractor.getReleased().clear();
            EXPECT_FALSE(watch.valid()) << "the sink was cleared and kept the drawable alive";
        }

        /// **The same figure, torn one level up, and the walk holds nothing for it.** A placement is known by where
        /// its drawable stands under the nearest stamped node (which child of which child), never by a node's
        /// address, so a part the engine frees and builds again in the same place (`NpcAnimation::updateParts`) is
        /// the placement it replaces, moved: it keeps its slot and its history. Nothing is held to make that true,
        /// so the freed node goes the moment the graph lets it go.
        TEST_F(RtxSceneExtractorTest, aNodeRebuiltInItsPlaceIsThePlacementItReplaces)
        {
            osg::ref_ptr<osg::Group> root = new osg::Group;
            osg::ref_ptr<osg::Geometry> shared = makeQuad();
            osg::ref_ptr<osg::MatrixTransform> part = new osg::MatrixTransform(osg::Matrix::translate(1.0, 0.0, 0.0));
            part->addChild(shared);
            root->addChild(part);

            walk(*root);
            ASSERT_EQ(mScene.placements().getRows().size(), 1u);
            ASSERT_TRUE(mExtractor.retire().empty());
            mScene.placements().advance();

            osg::observer_ptr<osg::MatrixTransform> watch = part;

            // The graph lets go of the node and keeps the drawable. Nothing holds the node now.
            root->removeChild(part);
            part = nullptr;
            EXPECT_FALSE(watch.valid()) << "the walk held a node the graph let go of";

            osg::ref_ptr<osg::MatrixTransform> replacement
                = new osg::MatrixTransform(osg::Matrix::translate(2.0, 0.0, 0.0));
            replacement->addChild(shared);
            root->addChild(replacement);

            mScene.clearPlacement();
            const ExtractionStats again = walk(*root, 0, 1);

            // The one placement, moved from where the part stood to where its replacement does.
            EXPECT_EQ(again.mMeshesReused, 1u);
            EXPECT_EQ(again.mInstances, 1u);
            EXPECT_EQ(again.mRestood, 0u);
            ASSERT_EQ(mScene.placements().getRows().size(), 1u);
            ASSERT_EQ(mScene.placements().getMoved().size(), 1u);
            EXPECT_EQ(placedAt(mScene, PlacementIndex(0)), osg::Vec3f(2.0f, 0.0f, 0.0f));
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(0)].mPrevious.getTrans(),
                Misc::WorldPosition(1.0, 0.0, 0.0));

            EXPECT_TRUE(mExtractor.retire().empty()) << "nothing went: the placement was carried";
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u);
        }

        /// **A stamped node is known by its stamp, wherever it sits among its siblings.** The engine stamps every
        /// reference root, so a crate is the same placement after the crate before it has gone, which a structural
        /// identity alone would not give.
        TEST_F(RtxSceneExtractorTest, aStampedNodeKeepsItsPlacementWhenTheSiblingBeforeItGoes)
        {
            osg::ref_ptr<osg::Group> root = new osg::Group;
            osg::ref_ptr<osg::Geometry> shared = makeQuad();
            osg::ref_ptr<osg::MatrixTransform> first = new osg::MatrixTransform(osg::Matrix::translate(1.0, 0.0, 0.0));
            osg::ref_ptr<osg::MatrixTransform> second = new osg::MatrixTransform(osg::Matrix::translate(5.0, 0.0, 0.0));
            first->addChild(shared);
            second->addChild(shared);
            SceneUtil::StableIdentity::stamp(*first, 7);
            SceneUtil::StableIdentity::stamp(*second, 8);
            root->addChild(first);
            root->addChild(second);
            mExtractor.setStampDepth(1);

            walk(*root);
            ASSERT_EQ(mScene.placements().getRows().size(), 2u);
            ASSERT_EQ(placedAt(mScene, PlacementIndex(1)), osg::Vec3f(5.0f, 0.0f, 0.0f));
            ASSERT_TRUE(mExtractor.retire().empty());
            mScene.placements().advance();

            // **And keyed by its stamp, whatever slot it stands in**: walked second into another scene, the second
            // crate stands first and keeps its key, which the trace draws by (`MeshInstance::mKey`).
            const std::uint32_t secondKey = mScene.placements().getRows()[PlacementIndex(1)].mInstance.mKey;
            EXPECT_NE(mScene.placements().getRows()[PlacementIndex(0)].mInstance.mKey, secondKey);
            {
                Rtx::SceneDesc otherScene{ mIdentities };
                SceneExtractor other{ otherScene, mContext, sWorldExtractorRoom, HoldTier::Shown };
                other.setStampDepth(1);
                osg::ref_ptr<osg::Group> swapped = new osg::Group;
                swapped->addChild(second);
                other.extract(*swapped, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = 0 });
                ASSERT_EQ(placedAt(otherScene, PlacementIndex(0)), osg::Vec3f(5.0f, 0.0f, 0.0f));
                EXPECT_EQ(otherScene.placements().getRows()[PlacementIndex(0)].mInstance.mKey, secondKey);
            }

            root->removeChild(first);
            mScene.clearPlacement();
            const ExtractionStats again = walk(*root, 0, 1);

            // The second stands where it stood, in its own slot, and did not move: it is not the
            // first's placement carried to a new place.
            EXPECT_EQ(again.mInstances, 1u);
            EXPECT_EQ(again.mRestood, 0u);
            EXPECT_TRUE(mScene.placements().getMoved().empty()) << "a still crate reported a move";
            EXPECT_TRUE(mScene.placements().isPlaced(PlacementIndex(1)));

            mExtractor.retire();
            EXPECT_FALSE(mScene.placements().isPlaced(PlacementIndex(0))) << "the first's slot was kept";
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u);
        }

        /// **A stamp deeper than the walk was told to look is not read**, so two crates under a walk told nought are
        /// known by their places alone: the second is walked as the first, moved. The depth keeps the look off the
        /// fifty thousand nodes under the stamps, and this says it stops there.
        TEST_F(RtxSceneExtractorTest, aStampBelowTheStatedDepthIsNotRead)
        {
            osg::ref_ptr<osg::Group> root = new osg::Group;
            osg::ref_ptr<osg::Geometry> shared = makeQuad();
            osg::ref_ptr<osg::MatrixTransform> first = new osg::MatrixTransform(osg::Matrix::translate(1.0, 0.0, 0.0));
            osg::ref_ptr<osg::MatrixTransform> second = new osg::MatrixTransform(osg::Matrix::translate(5.0, 0.0, 0.0));
            first->addChild(shared);
            second->addChild(shared);
            SceneUtil::StableIdentity::stamp(*first, 7);
            SceneUtil::StableIdentity::stamp(*second, 8);
            root->addChild(first);
            root->addChild(second);

            walk(*root);
            ASSERT_TRUE(mExtractor.retire().empty());
            mScene.placements().advance();

            root->removeChild(first);
            mScene.clearPlacement();
            walk(*root, 0, 1);

            ASSERT_EQ(mScene.placements().getMoved().size(), 1u);
            EXPECT_EQ(mScene.placements().getMoved()[0], PlacementIndex(0));
            EXPECT_EQ(placedAt(mScene, PlacementIndex(0)), osg::Vec3f(5.0f, 0.0f, 0.0f));
        }

        /// **And an unstamped node is known by its place, so a sibling that shifts into another's place takes over
        /// that placement.** The trade the structural identity makes: two like parts under one unstamped node and
        /// the first goes, the second is walked as the first, moved, with one frame of history read from where the
        /// first stood, and no address, hold or allocator in the answer.
        TEST_F(RtxSceneExtractorTest, anUnstampedNodeIsKnownByItsPlaceAmongItsSiblings)
        {
            osg::ref_ptr<osg::Group> root = new osg::Group;
            osg::ref_ptr<osg::Geometry> shared = makeQuad();
            osg::ref_ptr<osg::MatrixTransform> first = new osg::MatrixTransform(osg::Matrix::translate(1.0, 0.0, 0.0));
            osg::ref_ptr<osg::MatrixTransform> second = new osg::MatrixTransform(osg::Matrix::translate(5.0, 0.0, 0.0));
            first->addChild(shared);
            second->addChild(shared);
            root->addChild(first);
            root->addChild(second);

            walk(*root);
            ASSERT_EQ(mScene.placements().getRows().size(), 2u);
            ASSERT_TRUE(mExtractor.retire().empty());
            mScene.placements().advance();

            root->removeChild(first);
            mScene.clearPlacement();
            const ExtractionStats again = walk(*root, 0, 1);

            EXPECT_EQ(again.mInstances, 1u);
            EXPECT_EQ(again.mRestood, 0u);
            ASSERT_EQ(mScene.placements().getMoved().size(), 1u);
            EXPECT_EQ(mScene.placements().getMoved()[0], PlacementIndex(0));
            EXPECT_EQ(placedAt(mScene, PlacementIndex(0)), osg::Vec3f(5.0f, 0.0f, 0.0f));
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(0)].mPrevious.getTrans(),
                Misc::WorldPosition(1.0, 0.0, 0.0));

            mExtractor.retire();
            EXPECT_FALSE(mScene.placements().isPlaced(PlacementIndex(1))) << "the second's old slot was kept";
        }

        /// A mesh and a material of the scene's own, which no drawable names: what the cell ring does for a cell's
        /// ground. The rows are added straight to the scene, held on it, and let go by giving the holds back,
        /// outside any walk, as a detached world lets go of everything.
        class OwnedRows
        {
        public:
            explicit OwnedRows(SceneDesc& scene)
                : mScene(scene)
                , mHolds(scene)
            {
            }

            void stand()
            {
                const std::array<osg::Vec3f, 3> corners{ osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f),
                    osg::Vec3f(0.0f, 1.0f, 0.0f) };
                const std::array<std::uint32_t, 3> triangle{ 0, 1, 2 };

                mMaterial = mScene.addMaterial(Material{ .mKind = MaterialKind::Terrain });
                mMesh = Testing::addMesh(mScene, MeshArrays{ .mPositions = corners, .mIndices = triangle });
                mHolds.mesh(mMesh);
                mHolds.material(mMaterial);
                mSlot = mScene.addInstance(MeshInstance{ .mMesh = mMesh, .mMaterial = mMaterial });
            }

            void letGo()
            {
                mScene.dropInstance(mSlot, Stander::Walk);
                mSlot = sNoRow;
                mHolds.dropMesh(mMesh);
                mHolds.dropMaterial(mMaterial);
            }

            MeshIndex getMesh() const { return mMesh; }

        private:
            SceneDesc& mScene;
            Testing::SceneHolds mHolds;
            MeshIndex mMesh = sNoRow;
            MaterialIndex mMaterial = sNoRow;
            PlacementIndex mSlot = sNoRow;
        };

        /// **A row something holds survives every retire, and goes with the last hold given back, which the next
        /// retire counts.** The identity maps hold nothing for it, so without the hold a row stood outside a walk
        /// (the ground under the player's feet) would have nothing keeping it.
        TEST_F(RtxSceneExtractorTest, aRowAHoldKeepsIsKeptWhileHeldAndReleasedWhenLetGo)
        {
            OwnedRows rows(mScene);
            rows.stand();
            ASSERT_EQ(mScene.meshes().getLiveCount(), 1u);

            osg::ref_ptr<osg::Group> nothing = new osg::Group;
            mExtractor.extract(*nothing, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = 1 });

            EXPECT_TRUE(mExtractor.retire().empty()) << "a held row is a survivor";
            EXPECT_EQ(mScene.meshes().getLiveCount(), 1u);

            // A second walk with nothing else in it: every map stands whole, and the row still
            // stands.
            mExtractor.extract(*nothing, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = 2 });
            EXPECT_TRUE(mExtractor.retire().empty());
            EXPECT_EQ(mScene.meshes().getLiveCount(), 1u);

            // Let go of between walks, as a detached world does, and gone on the spot: the retire
            // after the next walk, whose maps stand whole, counts what went since the last.
            rows.letGo();
            EXPECT_EQ(mScene.meshes().getLiveCount(), 0u) << "the last hold given back is where a row goes";
            mExtractor.extract(*nothing, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = 3 });

            const Retirement went = mExtractor.retire();
            EXPECT_EQ(went.mMeshes, 1u);
            EXPECT_EQ(went.mMaterials, 1u);
            EXPECT_EQ(mScene.meshes().getLiveCount(), 0u) << "the row nothing holds was released";
            EXPECT_EQ(mScene.materials().getLiveCount(), 0u);
            EXPECT_TRUE(mScene.isEmpty()) << "a scene whose last rows were released still stands something";

            // **A live row nothing holds is what no drop can reach**, and the question the retire
            // asks of the scene at its end: a slot taken and not held on the next line would carry
            // its image for the life of the scene, and only this would say so.
            EXPECT_TRUE(mScene.isConsistent());
            const TextureIndex orphan = mScene.textures().add(VFS::Path::NormalizedView("textures/forgotten.dds"));
            EXPECT_FALSE(mScene.isConsistent()) << "a live texture with no hold was not reported";
            TextureHold held = mScene.holdTexture(orphan, HoldTier::Shown);
            EXPECT_TRUE(mScene.isConsistent());

            // **A texture that rests is neither**: standing and let go of, it keeps its slot unheld until a full table
            // wants it or residency lets its image go, and the scene is still consistent and empty.
            mScene.textures().setStanding(orphan, true);
            mScene.drop(std::move(held));
            EXPECT_TRUE(mScene.textures().isLive(orphan));
            EXPECT_TRUE(mScene.isConsistent()) << "a texture that rests was taken for a row nothing can free";
            EXPECT_TRUE(mScene.isEmpty()) << "a texture that rests was taken for a row standing";
            mScene.standTexture(orphan, false);
            EXPECT_FALSE(mScene.textures().isLive(orphan)) << "a rest residency let go of was kept";

            // A mesh and a material the same, which a walk's identity holds from the moment it
            // files them.
            const MeshIndex mesh = Testing::addQuadMesh(mScene);
            EXPECT_FALSE(mScene.isConsistent()) << "a live mesh with no hold was not reported";
            Testing::letGoMesh(mScene, mesh);
            const MaterialIndex material = mScene.addMaterial(Material{});
            EXPECT_FALSE(mScene.isConsistent()) << "a live material with no hold was not reported";
            Testing::letGoMaterial(mScene, material);
            EXPECT_TRUE(mScene.isEmpty());
        }

        TEST_F(RtxSceneExtractorTest, aSweepDropsWhatTheWalkNoLongerFindsAndCarriesTheRest)
        {
            osg::ref_ptr<osg::Geometry> stays = makeQuad();
            osg::ref_ptr<osg::Geometry> goes = makeQuad(1.0f);
            osg::ref_ptr<osg::Geometry> alsoStays = makeQuad(2.0f);

            // Told apart by their vertices, so the survivors can be checked by what came out of them
            // rather than only by how many there are.
            static_cast<osg::Vec3Array*>(alsoStays->getVertexArray())->at(0).z() = 7.0f;

            osg::ref_ptr<osg::Group> whole = new osg::Group;
            whole->addChild(stays);
            whole->addChild(goes);
            whole->addChild(alsoStays);

            walk(*whole);
            ASSERT_EQ(mScene.meshes().getRows().size(), 3u);

            // Nothing has gone yet, so the sweep is a no-op — and the epoch it opens is what the
            // next walk is measured against.
            EXPECT_TRUE(mExtractor.retire().empty());
            EXPECT_EQ(mScene.meshes().getRows().size(), 3u);

            osg::ref_ptr<osg::Group> less = new osg::Group;
            less->addChild(stays);
            less->addChild(alsoStays);

            mScene.clearPlacement();
            walk(*less);

            const Retirement went = mExtractor.retire();
            EXPECT_EQ(went.mMeshes, 1u);
            EXPECT_EQ(went.mMaterials, 0u) << "an untextured quad has no state set and so no material";

            // **The table is the same size and the survivors are where they were.** Freeing a slot in place lets a cell
            // leave without renumbering every mesh in the world.
            ASSERT_EQ(mScene.meshes().getRows().size(), 3u);
            EXPECT_EQ(mScene.meshes().getRows()[MeshIndex(1)].mVertices.mCount, 0u) << "the middle slot should be free";
            EXPECT_EQ(mScene.meshes().getArrival(MeshIndex(2)).mPositions[0].z(), 7.0f) << "a survivor moved";

            mScene.clearPlacement();
            const ExtractionStats after = walk(*less);

            EXPECT_EQ(after.mMeshesAdded, 0u) << "a survivor was re-added rather than recognised";
            EXPECT_EQ(after.mMeshesReused, 2u);

            // **Three slots and two standing in them.** A placement is its place in the structure: the walk under
            // `less` finds the first quad where it was and a different mesh in the second's place, so that placement is
            // stood again in the slot it freed. The third quad's old place is walked no more and the sweep took it; a
            // dropped placement leaves its slot behind rather than closing the gap.
            ASSERT_EQ(mScene.placements().getCounts().mPlaced, 2u);
            ASSERT_EQ(mScene.placements().getRows().size(), 3u);
            EXPECT_FALSE(mScene.placements().isPlaced(PlacementIndex(2))) << "slot 2 should be a gap";

            // And what those placements name is what the walk resolved: the third quad is still
            // mesh two, where it was put.
            ASSERT_TRUE(mScene.placements().isPlaced(PlacementIndex(0)));
            ASSERT_TRUE(mScene.placements().isPlaced(PlacementIndex(1)));
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(0)].mInstance.mMesh, MeshIndex(0));
            EXPECT_EQ(mScene.placements().getRows()[PlacementIndex(1)].mInstance.mMesh, MeshIndex(2));

            // The freed slot goes to the next quad that turns up, which is the same size as the one
            // that left it.
            osg::ref_ptr<osg::Geometry> arrives = makeQuad(3.0f);
            osg::ref_ptr<osg::Group> more = new osg::Group;
            more->addChild(stays);
            more->addChild(alsoStays);
            more->addChild(arrives);

            mScene.clearPlacement();
            walk(*more);

            EXPECT_EQ(mScene.meshes().getRows().size(), 3u) << "the free slot was passed over and the table grew";
            EXPECT_EQ(mScene.meshes().getRows()[MeshIndex(1)].mVertices.mCount, 4u);
        }

        /// A cell that unloads takes its creatures with it, and the cell beside it keeps its own.
        ///
        /// **The shape the game makes, which `aSweepDropsWhatTheWalkNoLongerFindsAndCarriesTheRest` is not.** That
        /// one hands the walk a smaller graph; this one keeps the root and takes a child off it, as
        /// `MWRender::Objects::removeCell` does with the one group a cell's references hang under. The root
        /// never changes, so only the sweep drops the actors that left with the cell.
        ///
        /// **Actors and not crates, because an actor goes on costing after it is out of reach**: a deforming
        /// drawable is a bottom-level structure rebuilt from a pose every frame, so a creature the sweep missed is
        /// the price of one as well as a body in an unloaded town.
        TEST_F(RtxSceneExtractorTest, aCellTakenOffTheRootTakesItsActorsAndLeavesItsNeighboursStanding)
        {
            RiggedQuad leaves;
            RiggedQuad stays;

            // Told apart by their poses, so the survivor is recognised by what came out of it
            // rather than by being the only one left.
            leaves.mBone->setMatrix(osg::Matrix::translate(0.0, 0.0, 3.0));
            stays.mBone->setMatrix(osg::Matrix::translate(0.0, 0.0, 11.0));
            leaves.update(1);
            stays.update(1);

            // Two "Cell Root" groups, as `Objects::insertBegin` makes them: an actor and a crate in
            // the cell being walked away from, an actor in the one still under the player.
            osg::ref_ptr<osg::Group> unloading = new osg::Group;
            unloading->addChild(leaves.mSkeleton);
            unloading->addChild(makeQuad());

            osg::ref_ptr<osg::Group> loaded = new osg::Group;
            loaded->addChild(stays.mSkeleton);

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(unloading);
            root->addChild(loaded);

            // `RtxRenderer::renderFrame`'s own order, because what this guards against lives
            // between one frame and the next: clear, walk the world, close the frame, sweep.
            mScene.clearPlacement();
            const ExtractionStats arrived
                = mExtractor.extract(*root, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = 1 });
            mScene.placements().advance();
            ASSERT_TRUE(mExtractor.retire().empty()) << "the walk that found them is the epoch they survive";

            EXPECT_EQ(arrived.mMeshesAdded, 3u);
            EXPECT_EQ(arrived.mDeformed, 2u);
            ASSERT_EQ(mScene.placements().getCounts().mPlaced, 3u);

            // The whole of what `Objects::removeCell` does to the graph.
            root->removeChild(unloading);

            // **Both, and the departed one first.** The game stops updating an actor whose cell has
            // gone, so posing this one is the harsher case: what decides a creature has left is
            // that the walk did not reach it, never that it stopped moving.
            leaves.update(2);
            stays.update(2);

            mScene.clearPlacement();
            const ExtractionStats after
                = mExtractor.extract(*root, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = 2 });
            mScene.placements().advance();
            const Retirement went = mExtractor.retire();

            EXPECT_EQ(after.mInstances, 1u);
            EXPECT_EQ(after.mMeshesAdded, 0u) << "the cell that stayed was mirrored again rather than recognised";
            EXPECT_EQ(after.mDeformed, 1u) << "an actor out of the walk's reach was still posed for a structure";
            EXPECT_EQ(went.mMeshes, 2u) << "the crate leaves with the creature";
            EXPECT_EQ(went.mMaterials, 0u) << "an untextured quad has no state set and so no material";

            ASSERT_EQ(mScene.placements().getCounts().mPlaced, 1u);

            MeshIndex standing = sNoRow;
            mScene.placements().forEachPlaced(
                [&](PlacementIndex, const PlacementRow& row) { standing = row.mInstance.mMesh; });
            ASSERT_NE(standing, sNoRow);
            EXPECT_EQ(boneAt(mScene.getMeshPose(standing), 0).mRows[2], osg::Vec4f(0.0f, 0.0f, 1.0f, 11.0f))
                << "the sweep kept the actor from the cell that unloaded";
            EXPECT_EQ(mScene.deformers().getRows().size(), 2u) << "a rig is a slot and keeps its index";
            EXPECT_EQ(mScene.deformers().getHolds(mScene.meshes().getRows()[standing].mDeformed.value().mDeformer), 1u)
                << "the rig of the one that left went with it and the survivor's stayed";
        }

        /// A slot the walk stopped naming is freed on the frame it stopped, however whole the map is, and the
        /// placement that stood on it is stood again on the mesh that replaced it.
        ///
        /// **What the sweep's own guard cannot see.** A frame where every entry was reached skips the sweep and the
        /// release, but a deforming drawable whose source geometry was replaced is not stale, it is wrong:
        /// `MeshResolver` lets go of that entry mid-walk and mirrors the drawable afresh. The map ends the frame
        /// the size it started, and the abandoned slot is named by nothing, including the placement found under
        /// the drawable's path, which would otherwise trace whatever is put on the freed row next.
        TEST_F(RtxSceneExtractorTest, aSlotAbandonedInsideAWalkIsFreedByTheSameFrameThatAbandonedIt)
        {
            RiggedQuad actor;
            osg::ref_ptr<osg::Geometry> crate = makeQuad();

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(actor.mSkeleton);
            root->addChild(crate);

            actor.update(1);
            mScene.clearPlacement();
            const ExtractionStats arrived
                = mExtractor.extract(*root, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = 1 });
            mScene.placements().advance();
            ASSERT_TRUE(mExtractor.retire().empty()) << "the walk that found them is the epoch they survive";

            ASSERT_EQ(arrived.mMeshesAdded, 2u);
            ASSERT_EQ(mScene.meshes().getRows().size(), 2u);
            ASSERT_EQ(mScene.meshes().getRows()[MeshIndex(0)].mVertices.mCount, 4u)
                << "the actor is the first drawable under the root";

            // **The rig re-pointed at a longer mesh, which is the same rig.** Posing six vertices into a run of four is
            // not a wrong pose: the run lives in one shared vertex buffer, so the kernel would overwrite the
            // meshes that follow it.
            osg::ref_ptr<osg::Geometry> longer = new osg::Geometry;
            longer->setVertexArray(makePositions({
                osg::Vec3f(0.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 1.0f, 0.0f),
                osg::Vec3f(0.0f, 1.0f, 0.0f),
                osg::Vec3f(2.0f, 0.0f, 0.0f),
                osg::Vec3f(2.0f, 1.0f, 0.0f),
            }));
            longer->addPrimitiveSet(makeTriangles({ 0, 1, 2, 0, 2, 3, 1, 4, 5 }));
            actor.mRig->setSourceGeometry(longer);

            actor.update(2);
            mScene.clearPlacement();
            const ExtractionStats again
                = mExtractor.extract(*root, osg::Matrixd::identity(), 0, WalkTold{ .mFrame = 2 });
            mScene.placements().advance();
            const Retirement went = mExtractor.retire();

            // Both drawables were reached and the map is the size it was, so the sweep erased no
            // entry — and the slot the abandoned entry named still has to go, which is the one row
            // the release reports.
            EXPECT_EQ(again.mMeshesAdded, 1u) << "the longer mesh was posed into the slot it does not fit";
            EXPECT_EQ(again.mMeshesReused, 1u) << "the crate was mirrored again rather than recognised";
            EXPECT_EQ(again.mRestood, 1u) << "the actor's placement, found under its path on another mesh";
            EXPECT_EQ(went.mMeshes, 1u) << "the abandoned slot, and nothing the walk reached";
            EXPECT_EQ(went.mMaterials, 0u);

            ASSERT_EQ(mScene.meshes().getRows().size(), 3u);
            EXPECT_EQ(mScene.meshes().getRows()[MeshIndex(0)].mVertices.mCount, 0u)
                << "the abandoned slot was left standing";
            EXPECT_EQ(mScene.meshes().getRows()[MeshIndex(1)].mVertices.mCount, 4u) << "the crate lost its slot";
            EXPECT_EQ(mScene.meshes().getRows()[MeshIndex(2)].mVertices.mCount, 6u);

            // Two placements stand, and the actor's is on the longer mesh: a walk that met every
            // drawable dropped none, and what it stood again stands where the resolver answered.
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 2u);
            bool actorStands = false;
            mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                actorStands = actorStands || row.mInstance.mMesh == MeshIndex(2);
            });
            EXPECT_TRUE(actorStands) << "the actor's placement kept standing on the abandoned slot";
        }

        /// Everything under a root the caller names a class is placed as that class, and the innermost named root
        /// stands for the path, but under the arms, which keep what is marked inside them.
        ///
        /// The game marks the root of an actor, an effect or the player's arms and not their drawables, so the mark
        /// is carried down: a quad under the arms takes `MASK_FIRST_PERSON`, under the actor `MASK_ACTOR`, under an
        /// effect on that actor `MASK_EFFECT` (which a camera with no `Mask_Effect` leaves out), and one beside them
        /// all with the all-ones mask every drawable is born with stays static, read by the water's rule.
        TEST_F(RtxSceneExtractorTest, whatStandsUnderANamedRootIsPlacedAsItsClass)
        {
            Rtx::SceneIdentities identities;
            constexpr osg::Node::NodeMask sFirstPerson = 1u << 9;
            constexpr osg::Node::NodeMask sActor = 1u << 3;
            constexpr osg::Node::NodeMask sPlayer = 1u << 4;
            constexpr osg::Node::NodeMask sEffect = 1u << 1;

            osg::ref_ptr<osg::Group> cast = new osg::Group;
            cast->setNodeMask(sEffect);
            cast->addChild(makeQuad());

            osg::ref_ptr<osg::Group> arms = new osg::Group;
            arms->setNodeMask(sFirstPerson);
            arms->addChild(makeQuad());
            arms->addChild(cast);

            osg::ref_ptr<osg::Group> effect = new osg::Group;
            effect->setNodeMask(sEffect);
            effect->addChild(makeQuad());

            osg::ref_ptr<osg::Group> actor = new osg::Group;
            actor->setNodeMask(sPlayer);
            actor->addChild(makeQuad());
            actor->addChild(effect);

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(arms);
            root->addChild(actor);
            root->addChild(makeQuad());

            mExtractor.setClassMask(Rtx::InstanceClass::FirstPerson, sFirstPerson);
            mExtractor.setClassMask(Rtx::InstanceClass::Actor, sActor | sPlayer);
            mExtractor.setClassMask(Rtx::InstanceClass::Effect, sEffect);
            walk(*root);

            Rtx::RowVector<Rtx::InstanceRecord, Rtx::PlacementIndex> records;
            Rtx::makeInstanceRecords(mScene, records);

            ASSERT_EQ(records.size(), 5u);
            EXPECT_EQ(records[PlacementIndex(0)].mMask, Rtx::Shaders::MASK_FIRST_PERSON) << "under the arms' root";
            EXPECT_EQ(records[PlacementIndex(1)].mMask, Rtx::Shaders::MASK_FIRST_PERSON)
                << "a cast on the hands is the arms'";
            EXPECT_EQ(records[PlacementIndex(2)].mMask, Rtx::Shaders::MASK_ACTOR) << "under the player's root";
            EXPECT_EQ(records[PlacementIndex(3)].mMask, Rtx::Shaders::MASK_EFFECT)
                << "the effect on the player, innermost";
            EXPECT_EQ(records[PlacementIndex(4)].mMask, Rtx::Shaders::MASK_STATIC) << "beside them";

            // And a caller that names no class — the harness — places the same graph as static
            // five times.
            Rtx::SceneDesc unnamed(identities);
            SceneExtractor silent(unnamed, mContext, sSubjectExtractorRoom, HoldTier::Shown);
            silent.extract(*root, osg::Matrixd::identity(), 0);
            Rtx::makeInstanceRecords(unnamed, records);
            ASSERT_EQ(records.size(), 5u);
            for (const Rtx::InstanceRecord& record : records)
                EXPECT_EQ(record.mMask, Rtx::Shaders::MASK_STATIC);
        }

        /// A material and the texture behind it go when the last thing wearing them does.
        TEST_F(RtxSceneExtractorTest, aSweepTakesTheMaterialsNothingWearsAndTheTexturesTheyNamed)
        {
            osg::ref_ptr<osg::Geometry> stone = makeQuad();
            paint(*stone->getOrCreateStateSet(), "textures/tx_stone_01.dds");

            walk(*stone);

            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            ASSERT_EQ(mScene.textures().getRows().size(), 1u);
            ASSERT_TRUE(mExtractor.retire().empty()) << "the walk that found it is the epoch it survives";

            // A walk that finds nothing at all is still a walk, and it is what an emptied cell is.
            osg::ref_ptr<osg::Group> nothing = new osg::Group;
            mScene.clearPlacement();
            walk(*nothing);

            const Retirement went = mExtractor.retire();
            EXPECT_EQ(went.mMeshes, 1u);
            EXPECT_EQ(went.mMaterials, 1u);

            // **Freed, not removed.** The slots stay where they are so nothing above them is renumbered (the rule a
            // cell boundary depends on), and what they held is gone.
            ASSERT_EQ(mScene.meshes().getRows().size(), 1u);
            EXPECT_EQ(mScene.meshes().getRows()[MeshIndex(0)].mVertices.mCount, 0u);
            EXPECT_EQ(mScene.materials().getRows().size(), 1u);
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, Rtx::sNoRow);

            // **The slot stays, and that is deliberate.** It lives in a bindless array a material indexes by position,
            // so reclaiming one renumbers the rest and rebuilds the array, a fifth of a second to save a texture's
            // bytes. What goes is what was in it.
            EXPECT_EQ(mScene.textures().getRows().size(), 1u);
            EXPECT_TRUE(pathOf(mScene.textures().getRows()[TextureIndex(0)]).empty())
                << "a texture nothing names was kept";
        }

        /// A placement found under its path wears what the walk resolved this frame, or it is dropped and stood
        /// again, and then the sweep frees what it wore before.
        ///
        /// The key is a hash of node addresses nothing keeps alive, so a path whose nodes were freed and allotted
        /// again between two walks finds the entry of what stood there before (a state set the game swaps under a
        /// drawable is the same case in one node). A merely moved placement would carry the old material, and
        /// after the sweep freed its row, whatever material takes the row next.
        TEST_F(RtxSceneExtractorTest, aPlacementFoundUnderItsPathIsStoodAgainWhereItResolvesToAnotherSurface)
        {
            osg::ref_ptr<osg::Geometry> stone = makeQuad();
            paint(*stone->getOrCreateStateSet(), "textures/tx_stone_01.dds");

            const ExtractionStats first = walk(*stone);
            EXPECT_EQ(first.mRestood, 0u);
            ASSERT_EQ(mScene.materials().getRows().size(), 1u);
            ASSERT_EQ(mScene.placements().getCounts().mPlaced, 1u);
            ASSERT_TRUE(mExtractor.retire().empty());

            // The same drawable on the same path, wearing another state set: the material resolver
            // answers a second row, and the placement it stood under the first has to follow.
            osg::ref_ptr<osg::StateSet> wood = new osg::StateSet;
            paint(*wood, "textures/tx_wood_01.dds");
            stone->setStateSet(wood);

            mScene.clearPlacement();
            const ExtractionStats second = walk(*stone, 0, 1);
            EXPECT_EQ(second.mRestood, 1u) << "the placement kept the material it no longer resolves to";
            EXPECT_EQ(second.mInstances, 1u);
            ASSERT_EQ(mScene.materials().getRows().size(), 2u);

            const Retirement went = mExtractor.retire();
            EXPECT_EQ(went.mMeshes, 0u) << "the quad is the quad";
            EXPECT_EQ(went.mMaterials, 1u) << "the stone, which nothing wears";

            ASSERT_EQ(mScene.placements().getCounts().mPlaced, 1u);
            mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                EXPECT_EQ(row.mInstance.mMaterial, MaterialIndex(1))
                    << "the placement stands on a material the sweep freed";
            });
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, Rtx::sNoRow)
                << "the stone's row was kept";
        }

        /// **A walked scene is handed over after its sweep and never before it.** Between the two the scene still
        /// holds every slot the walk stopped finding, and a backend handed that traces it once more (the player's
        /// body, stamped afresh on every cell it entered, drew as a double of itself a frame behind). The mark a
        /// walk leaves outlives a clear of the frame's lists; only the sweep settles it.
        TEST_F(RtxSceneExtractorTest, aWalkedSceneHandedOverBeforeItsSweepDies)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();

            // A scene nothing walked is handed over as it is: what a test builds by hand.
            mScene.orderLights();
            mScene.clearPlacement();

            walk(*quad);
            expectAssertDies([&] { mScene.orderLights(); }, "a call out of its turn");
            mScene.clearPlacement();
            {
                SCOPED_TRACE("a clear settled the sweep");
                expectAssertDies([&] { mScene.orderLights(); }, "a call out of its turn");
            }

            ASSERT_TRUE(mExtractor.retire().empty());
            mScene.orderLights();
            mScene.orderLights();

            // And a walk on the frame after: the same again.
            mScene.clearPlacement();
            walk(*quad, 0, 1);
            expectAssertDies([&] { mScene.orderLights(); }, "a call out of its turn");
            ASSERT_TRUE(mExtractor.retire().empty());
            mScene.orderLights();
        }
    }
}
