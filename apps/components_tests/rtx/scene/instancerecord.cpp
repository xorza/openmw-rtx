#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <osg/BoundingBox>
#include <osg/Math>
#include <osg/Matrixd>
#include <osg/Matrixf>
#include <osg/Vec2i>
#include <osg/Vec3d>
#include <osg/Vec3f>
#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtx/support/geometry.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/rowspan.hpp>
#include <components/rtx/containers/rowvector.hpp>
#include <components/rtx/scene/foldedshape.hpp>
#include <components/rtx/scene/instancerecord.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/placementtable.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/scene/worldtransform.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/scene/sceneacceleration.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        using Records = RowVector<InstanceRecord, PlacementIndex>;

        /// The rows built from nothing, which is the answer the rows kept across frames must match.
        Records whole(const SceneDesc& scene)
        {
            Records records;
            makeInstanceRecords(scene, records);
            return records;
        }

        void expectSame(const Records& kept, const SceneDesc& scene, const char* when)
        {
            const Records fresh = whole(scene);
            ASSERT_EQ(kept.size(), fresh.size()) << when;
            for (const PlacementIndex slot : everyRow<PlacementIndex>(kept.size()))
                EXPECT_TRUE(kept[slot] == fresh[slot]) << when << ": slot " << slot.at();

            // **The counts that gate the trace are what the records tell traversal**, both being
            // `PlacedTraversal`'s: a cutout counted that no record stops for is a walk the trace
            // pays for nothing, and one a record stops for that is not counted is a hole never
            // asked.
            InstanceCounts told;
            for (const InstanceRecord& record : kept)
            {
                if (!record.mPlaced)
                    continue;
                ++told.mPlaced;
                told.mCutout += record.mCutout ? 1u : 0u;
                told.mSeenThrough += record.mTranslucent && (record.mMask & Shaders::MASK_MEDIUM) == 0 ? 1u : 0u;
                told.mMedium += (record.mMask & Shaders::MASK_MEDIUM) != 0 ? 1u : 0u;
                told.mAdditive += record.mAdditive ? 1u : 0u;
            }
            const InstanceCounts& counted = scene.placements().getCounts();
            EXPECT_EQ(counted.mPlaced, told.mPlaced) << when;
            EXPECT_EQ(counted.mCutout, told.mCutout) << when;
            EXPECT_EQ(counted.mSeenThrough, told.mSeenThrough) << when;
            EXPECT_EQ(counted.mMedium, told.mMedium) << when;
            EXPECT_EQ(counted.mAdditive, told.mAdditive) << when;

            // **And the present set is exactly the rows a walk looks for, each once**, whatever
            // counted a row out and back in on the way — a fade does both. Each sphere carries the
            // record's kinds and holds every corner of its box as placed.
            std::vector<PlacementIndex> present;
            for (const PlacementIndex slot : everyRow<PlacementIndex>(kept.size()))
                if (kept[slot].mPlaced && (kept[slot].mAdditive || (kept[slot].mMask & Shaders::MASK_MEDIUM) != 0))
                    present.push_back(slot);

            std::vector<PlacementIndex> listed(
                scene.placements().getPresent().begin(), scene.placements().getPresent().end());
            std::sort(listed.begin(), listed.end());
            EXPECT_EQ(listed, present) << when;

            std::vector<Shaders::GpuPresence> spheres;
            scene.placements().describePresences(scene.meshes().getRows(), scene.getOrigin(), spheres);
            ASSERT_EQ(spheres.size(), scene.placements().getPresent().size()) << when;
            for (std::size_t at = 0; at < spheres.size(); ++at)
            {
                const PlacementIndex slot = scene.placements().getPresent()[at];
                const InstanceRecord& record = kept[slot];
                const std::uint32_t kinds = (record.mAdditive ? Shaders::PRESENCE_ADDITIVE : 0u)
                    | ((record.mMask & Shaders::MASK_MEDIUM) != 0 ? Shaders::PRESENCE_MEDIUM : 0u);
                EXPECT_EQ(spheres[at].mKinds, kinds) << when << ": slot " << slot.at();

                const MeshInstance& placed = scene.placements().getRows()[slot].mInstance;
                const osg::BoundingBoxf& box = scene.meshes().getRows()[placed.mMesh].mBounds;
                for (std::uint32_t corner = 0; corner < 8; ++corner)
                    EXPECT_LE((box.corner(corner) * scene.getOrigin().about(placed.mTransform) - spheres[at].mCentre)
                                  .length(),
                        spheres[at].mRadius * (1.0f + 1e-6f))
                        << when << ": slot " << slot.at() << " corner " << corner;
            }
        }

        /// The rows a frame rewrites are the rows a rebuild would produce, through every kind of
        /// change a placement can go through.
        ///
        /// **The cross-check the incremental path rests on.** `makeInstanceRecords` is the plain
        /// answer — every slot, every frame — and `updateInstanceRecords` is what the frame calls;
        /// the second is only right where it agrees with the first after a placement moved, faded,
        /// was re-classed by its material, was dropped, and was taken over. Each step is checked
        /// on the frame it happens and on the frame after, which is where a motion goes back to
        /// nothing and where a row written only on the frame of the move would keep it for ever.
        TEST(RtxInstanceRecordTest, rowsKeptAcrossFramesAreTheRowsBuiltFromNothing)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);

            const MaterialIndex cutout = scene.addMaterial(Material{
                .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("textures/leaf.dds")),
                .mAlphaTest = { .mReference = 0.5f },
                .mAlphaMode = AlphaMode::Cutout,
            });
            const MaterialIndex glass = scene.addMaterial(Material{
                .mOpacity = 0.5f,
                .mAlphaMode = AlphaMode::Blend,
            });
            const MaterialIndex sea = scene.addMaterial(Material{ .mKind = MaterialKind::Water });
            const MaterialIndex ground = scene.addMaterial(Material{ .mKind = MaterialKind::Terrain });

            const PlacementIndex leaf = scene.addInstance(
                MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::translate(1.0f, 0.0f, 0.0f)),
                    .mMesh = mesh,
                    .mMaterial = cutout,
                    .mKey = 7u });
            const PlacementIndex pane = scene.addInstance(
                MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::translate(2.0f, 0.0f, 0.0f)),
                    .mMesh = mesh,
                    .mMaterial = glass });
            const PlacementIndex water = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = sea });
            const PlacementIndex chunk = scene.addInstance(
                MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::translate(3.0f, 0.0f, 0.0f)),
                    .mMesh = mesh,
                    .mMaterial = ground });

            // And the two a walk along the eye's ray looks for, scaled and turned so a sphere about
            // the box is not the box's own: a cloud's shell and a magic effect's sheet.
            Material shell{ .mOpacity = 0.5f, .mAlphaMode = AlphaMode::Blend };
            shell.mDiffuseAlpha = DiffuseAlpha::NeverSolid;
            Material sheet{ .mAlphaMode = AlphaMode::Blend };
            sheet.mBlend = BlendKind::Add;
            const PlacementIndex cloud = scene.addInstance(MeshInstance{
                .mTransform = WorldTransform(osg::Matrixf::scale(4.0f, 1.0f, 2.0f)
                    * osg::Matrixf::rotate(0.7f, osg::Vec3f(0, 0, 1)) * osg::Matrixf::translate(0.0f, 9.0f, 1.0f)),
                .mMesh = mesh,
                .mMaterial = scene.addMaterial(shell) });
            const PlacementIndex glow = scene.addInstance(
                MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::translate(-4.0f, 0.0f, 2.0f)),
                    .mMesh = mesh,
                    .mMaterial = scene.addMaterial(sheet) });

            Records kept;
            std::vector<PlacementIndex> changed;
            makeInstanceRecords(scene, kept);
            expectSame(kept, scene, "built");
            EXPECT_TRUE(kept[leaf].mCutout);
            EXPECT_TRUE(kept[pane].mTranslucent);
            EXPECT_EQ(kept[water].mMask, Shaders::MASK_WATER);
            ASSERT_EQ(scene.placements().getPresent().size(), 2u) << "the cloud and the sheet";

            // **A medium is met by the medium bit alone, and an additive sheet by its own**, so no
            // ray that ignores either is handed it, and the class rides in `mClass` for the walks that
            // gather them, which test it against the camera's. Every other placement's mask is its
            // class. The instances here state no class, which is a static.
            EXPECT_EQ(kept[cloud].mMask, Shaders::MASK_MEDIUM);
            EXPECT_EQ(kept[cloud].mClass, Shaders::MASK_STATIC);
            EXPECT_EQ(kept[glow].mMask, Shaders::MASK_ADDITIVE);
            EXPECT_EQ(kept[glow].mClass, Shaders::MASK_STATIC);
            EXPECT_EQ(kept[pane].mMask, kept[pane].mClass);
            EXPECT_EQ(kept[water].mClass, Shaders::MASK_WATER);

            // **The placement's key rides to the row**, which the trace draws by in place of the slot.
            EXPECT_EQ(kept[leaf].mKey, 7u);
            EXPECT_EQ(kept[pane].mKey, 0u);

            // **The kind, which the backend writes as the shader-table record offset.** The shading reads it back off
            // the hit, so a placement carrying the wrong one is shaded the wrong way (ground as a plain surface, water
            // as ground) with nothing in the build or the layers saying so. The three are asserted apart rather than
            // each against a constant, because a record offset has to be distinct.
            EXPECT_EQ(kept[leaf].mKind, MaterialKind::Surface);
            EXPECT_EQ(kept[pane].mKind, MaterialKind::Surface);
            EXPECT_EQ(kept[water].mKind, MaterialKind::Water);
            EXPECT_EQ(kept[chunk].mKind, MaterialKind::Terrain);
            EXPECT_NE(kept[water].mKind, kept[chunk].mKind);
            EXPECT_NE(kept[chunk].mKind, kept[leaf].mKind);

            const Transform3x4 still = toTransform3x4(osg::Matrixf::identity());

            // A move: the motion appears on the frame of the move and goes on the frame after. The
            // sea is stood a cell over, as a change of the player's cell stands it, and its surface
            // is where it was: water is shaded off its world position, so a step along itself is no
            // motion at all.
            scene.placements().advance();
            scene.placements().move(leaf, WorldTransform(osg::Matrixf::translate(1.0f, 0.0f, 5.0f)), Stander::Walk);
            scene.placements().move(water, WorldTransform(osg::Matrixf::translate(8192.0f, 0.0f, 0.0f)), Stander::Walk);
            updateInstanceRecords(scene, kept, changed);
            expectSame(kept, scene, "moved");
            EXPECT_FALSE(kept[leaf].mMotion == still) << "a mover carried no motion";
            EXPECT_TRUE(kept[water].mMotion == still) << "the sea stood a cell over moved its surface";
            // The two that moved: the build placed every slot where it stands, which settles nothing.
            EXPECT_EQ(changed, (std::vector<PlacementIndex>{ leaf, water })) << "the slots written, in order";

            scene.placements().advance();
            updateInstanceRecords(scene, kept, changed);
            expectSame(kept, scene, "settled");
            EXPECT_TRUE(kept[leaf].mMotion == still) << "the frame after a move carried the motion on";
            EXPECT_EQ(changed, (std::vector<PlacementIndex>{ leaf, water }))
                << "a settling slot is a row a backend rewrites";

            // **A placement shrunk to nothing has no motion to report**: a scale of nought has no
            // inverse, and the one OpenSceneGraph gives it is NaN.
            scene.placements().move(chunk,
                WorldTransform(osg::Matrixf::scale(0.0f, 0.0f, 0.0f) * osg::Matrixf::translate(3.0f, 0.0f, 0.0f)),
                Stander::Walk);
            updateInstanceRecords(scene, kept, changed);
            expectSame(kept, scene, "shrunk to nothing");
            EXPECT_TRUE(kept[chunk].mMotion == still) << "a vanished placement carried a motion";
            scene.placements().advance();

            // A fade re-classes the row and moves nothing. The cloud's is counted out and back in,
            // and stays in the present set once; the sheet moves, and its sphere with it.
            const std::uint32_t seenThroughBefore = scene.placements().getCounts().mSeenThrough;
            scene.placements().fade(leaf, 0.5f);
            scene.placements().fade(cloud, 0.25f);
            scene.placements().move(glow, WorldTransform(osg::Matrixf::translate(-40.0f, 7.0f, 2.0f)), Stander::Walk);
            scene.placements().move(
                water, WorldTransform(osg::Matrixf::translate(8192.0f, 0.0f, 50.0f)), Stander::Walk);
            updateInstanceRecords(scene, kept, changed);
            expectSame(kept, scene, "faded");

            // The motion maps where a point stands now to where it stood: the sheet's step sideways
            // is the whole of it, `(-4, 0, 2) - (-40, 7, 2)`, and the water's rise is the whole of
            // its own, fifty units back down.
            EXPECT_TRUE(kept[glow].mMotion == toTransform3x4(osg::Matrixf::translate(36.0f, -7.0f, 0.0f)))
                << "a surface that is not water moves along itself";
            EXPECT_TRUE(kept[water].mMotion == toTransform3x4(osg::Matrixf::translate(0.0f, 0.0f, -50.0f)))
                << "water rising is motion";
            EXPECT_TRUE(kept[leaf].mTranslucent);
            EXPECT_FALSE(kept[leaf].mCutout)
                << "a faded leaf is asked how much of it there is, not whether it is a hole";
            EXPECT_EQ(scene.placements().getCounts().mCutout, 0u);
            EXPECT_EQ(scene.placements().getCounts().mSeenThrough, seenThroughBefore + 1u)
                << "a faded leaf is a layer the eye sees through, and a faded cloud the medium it was";
            EXPECT_TRUE(kept[leaf].mMotion == still);
            scene.placements().advance();

            // A material crossing opaque re-classes the placement wearing it.
            Material solid = scene.materials().getRows()[glass];
            solid.mOpacity = 1.0f;
            scene.setMaterial(glass, solid);
            updateInstanceRecords(scene, kept, changed);
            expectSame(kept, scene, "re-classed");
            EXPECT_FALSE(kept[pane].mTranslucent) << "a pane gone opaque still stops traversal to ask";
            scene.placements().advance();

            // A drop empties the row; the slot taken over is a new row, and the table grows past it.
            // The sheet goes too, and out of the present set once the hand-over settles the lists.
            scene.dropInstance(pane, Stander::Walk);
            scene.dropInstance(glow, Stander::Walk);
            scene.compact();
            updateInstanceRecords(scene, kept, changed);
            expectSame(kept, scene, "dropped");
            EXPECT_FALSE(kept[pane].mPlaced);
            EXPECT_EQ(scene.placements().getPresent().size(), 1u) << "the cloud alone";
            scene.placements().advance();

            ASSERT_EQ(
                scene.addInstance(MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::translate(0.0f, 3.0f, 0.0f)),
                    .mMesh = mesh,
                    .mMaterial = cutout }),
                pane);
            const PlacementIndex more = scene.addInstance(MeshInstance{ .mMesh = mesh });
            updateInstanceRecords(scene, kept, changed);
            expectSame(kept, scene, "taken over and grown");
            EXPECT_TRUE(kept[pane].mPlaced);
            EXPECT_TRUE(kept[pane].mCutout) << "the slot's new tenant, not its last";
            EXPECT_TRUE(kept[pane].mMotion == still) << "a placement made this frame arrived from nowhere";
            EXPECT_EQ(kept.size(), std::size_t{ more.at() } + 1);
        }

        /// **A turned placement six figures out moves by its step and nothing else.** Turned by a
        /// 3-4-5 rotation at x = 150000 and moved a quarter of a unit along x, the motion is that
        /// quarter back, `inverse(now) * then = translate(then - now)`: the turn cancels exactly in
        /// double, and its rounding to a float is the step's own. A float inverse puts the turned
        /// translation `-t R⁻¹` at an ulp of 90000, 0.0078 a component, and the step lost a hundredth.
        TEST(RtxInstanceRecordTest, aTurnedPlacementFarOutMovesByItsStepAlone)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            osg::Matrixf turn;
            turn.set(0.6f, 0.8f, 0.0f, 0.0f, -0.8f, 0.6f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f);
            const PlacementIndex far = scene.addInstance(MeshInstance{
                .mTransform = WorldTransform(turn * osg::Matrixf::translate(150000.0f, -120000.0f, 30.0f)),
                .mMesh = mesh });

            Records kept;
            std::vector<PlacementIndex> changed;
            makeInstanceRecords(scene, kept);
            scene.placements().advance();
            scene.placements().move(
                far, WorldTransform(turn * osg::Matrixf::translate(150000.25f, -120000.0f, 30.0f)), Stander::Walk);
            updateInstanceRecords(scene, kept, changed);

            const Transform3x4 expected = toTransform3x4(osg::Matrixf::translate(-0.25f, 0.0f, 0.0f));
            for (std::size_t row = 0; row < 3; ++row)
                for (std::size_t column = 0; column < 4; ++column)
                    EXPECT_NEAR(kept[far].mMotion.mRows[row][column], expected.mRows[row][column], 1e-6f)
                        << "row " << row << " column " << column;
        }

        /// **A row is laid about the corner nearest its own place, whichever corner the scene's origin is**, and
        /// a placement a whole number of tiles away has the row of the same placement by the world's own corner,
        /// to the bit: its place, its inverse and its motion, about another corner. A 3-4-5 turn at
        /// (1234.56640625, -2345.6875, 321.5), 256ths so that 118 tiles west and 12 north of it is a double to
        /// the bit, moved a quarter of a unit along x. In the world's own coordinates the far one's place is
        /// -965,421.43359375, which a float steps past in sixteenths and rounds to -965,421.4375.
        ///
        /// **And a scene that takes another origin writes no row**: the frame's corner is the device's to take
        /// off a row's own. A placement 5,000.25 along x is nearest the corner a tile out, 3,191.75 short of it.
        TEST(RtxInstanceRecordTest, aRowIsLaidAboutTheCornerNearestItsOwnPlace)
        {
            osg::Matrixf turn;
            turn.set(0.6f, 0.8f, 0.0f, 0.0f, -0.8f, 0.6f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f);
            const osg::Vec3d place(1234.56640625, -2345.6875, 321.5);
            const osg::Vec3d away(-118.0 * SceneOrigin::sTile, 12.0 * SceneOrigin::sTile, 0.0);

            struct Rows
            {
                InstanceRecord mMade;
                InstanceRecord mMoved;
            };
            const auto rowsAt = [&](const osg::Vec3d& shift) {
                SceneIdentities identities;
                SceneDesc scene(identities);

                const auto standing = [&](const osg::Vec3d& at) {
                    return WorldTransform(osg::Matrixd(turn) * osg::Matrixd::translate(at + shift));
                };
                const MeshIndex mesh = Testing::addQuadMesh(scene);
                const PlacementIndex placed
                    = scene.addInstance(MeshInstance{ .mTransform = standing(place), .mMesh = mesh });

                Records kept;
                std::vector<PlacementIndex> changed;
                makeInstanceRecords(scene, kept);
                Rows rows{ .mMade = kept[placed], .mMoved = {} };
                scene.placements().advance();
                scene.placements().move(placed, standing(place + osg::Vec3d(0.25, 0.0, 0.0)), Stander::Walk);
                updateInstanceRecords(scene, kept, changed);
                rows.mMoved = kept[placed];
                return rows;
            };

            const Rows near = rowsAt(osg::Vec3d());
            Rows far = rowsAt(away);
            EXPECT_EQ(near.mMade.mAbout, SceneOrigin());
            EXPECT_EQ(near.mMoved.mAbout, SceneOrigin());
            EXPECT_EQ(far.mMade.mAbout.getTile(), osg::Vec2i(-118, 12));
            EXPECT_EQ(far.mMoved.mAbout.getTile(), osg::Vec2i(-118, 12));
            far.mMade.mAbout = SceneOrigin();
            far.mMoved.mAbout = SceneOrigin();
            EXPECT_TRUE(far.mMade == near.mMade);
            EXPECT_TRUE(far.mMoved == near.mMoved);

            EXPECT_EQ(near.mMade.mTransform.mRows[0][3], 1234.56640625f);
            EXPECT_EQ(near.mMade.mTransform.mRows[1][3], -2345.6875f);
            EXPECT_EQ(near.mMoved.mTransform.mRows[0][3], 1234.81640625f);
            EXPECT_TRUE(near.mMade.mMotion == toTransform3x4(osg::Matrixf::identity()));
            EXPECT_FALSE(near.mMoved.mMotion == near.mMade.mMotion);
            EXPECT_EQ(static_cast<float>(place.x() + away.x()), -965421.4375f)
                << "what the world's own coordinates kept";

            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const PlacementIndex placed = scene.addInstance(MeshInstance{
                .mTransform = WorldTransform(osg::Matrixd(turn) * osg::Matrixd::translate(place)), .mMesh = mesh });
            const PlacementIndex out = scene.addInstance(MeshInstance{
                .mTransform = WorldTransform(osg::Matrixd::translate(5000.25, 100.0, 0.0)), .mMesh = mesh });
            Records kept;
            std::vector<PlacementIndex> changed;
            makeInstanceRecords(scene, kept);
            EXPECT_EQ(kept[out].mAbout.getTile(), osg::Vec2i(1, 0));
            EXPECT_EQ(kept[out].mTransform.mRows[0][3], -3191.75f);
            EXPECT_EQ(kept[out].mTransform.mRows[1][3], 100.0f);
            EXPECT_EQ(kept[out].mInverse.mRows[0][3], 3191.75f);
            scene.placements().advance();

            const Records before = kept;
            scene.setOrigin(SceneOrigin::nearest(Misc::WorldPosition(SceneOrigin::sTile, 0.0, 0.0)));
            updateInstanceRecords(scene, kept, changed);
            EXPECT_TRUE(changed.empty()) << "a row written again for the frame's origin";
            EXPECT_TRUE(kept[placed] == before[placed]);
            EXPECT_TRUE(kept[out] == before[out]);
            expectSame(kept, scene, "about another origin");
        }

        /// **A row's motion is taken about the row's own corner, as the point a shader carries through it is.**
        /// A placement standing 800 and 100 from the corner at -118 and 12 tiles turns a quarter where it
        /// stands: a point `x` stood at `(x - t) R⁻¹ + t`, which is `R⁻¹` beside `t - t R⁻¹`. The quarter turn
        /// takes (1, 0, 0) to (0, 1, 0), so `t R⁻¹` is (100, -800, 0) and the motion's place (700, 900, 0), all of
        /// it exact. Taken in the world's own coordinates the place would be `t - t R⁻¹` of (-965,856, 98,404),
        /// a million units out.
        TEST(RtxInstanceRecordTest, aTurnWhereItStandsIsMotionAboutTheRowsCorner)
        {
            const osg::Vec3d corner(-118.0 * SceneOrigin::sTile, 12.0 * SceneOrigin::sTile, 0.0);
            const osg::Vec3d stands = corner + osg::Vec3d(800.0, 100.0, 0.0);
            const osg::Matrixd quarter(0.0, 1.0, 0.0, 0.0, -1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0);

            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const PlacementIndex placed = scene.addInstance(
                MeshInstance{ .mTransform = WorldTransform(osg::Matrixd::translate(stands)), .mMesh = mesh });

            Records kept;
            std::vector<PlacementIndex> changed;
            makeInstanceRecords(scene, kept);
            ASSERT_EQ(kept[placed].mAbout.getWorld(), Misc::WorldPosition(corner));
            scene.placements().advance();
            scene.placements().move(placed, WorldTransform(quarter * osg::Matrixd::translate(stands)), Stander::Walk);
            updateInstanceRecords(scene, kept, changed);

            const osg::Matrixf expected(
                0.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 700.0f, 900.0f, 0.0f, 1.0f);
            EXPECT_TRUE(kept[placed].mMotion == toTransform3x4(expected));
            expectSame(kept, scene, "turned where it stands");
        }

        /// Which faces a row is drawn from.
        ///
        /// **Morrowind states both faces two ways.** The content turns `GL_CULL_FACE` off, which is
        /// `Material::mTwoSided`, or it doubles the shape with a reversed twin — which `ShapeFold`
        /// folds back into one triangle and records as `FoldedShape::mFolded`, whether it doubled
        /// the whole shape or a hem of it. A leaf culled after that fold would be gone from one
        /// side, so either says both faces.
        ///
        /// **And a row is flipped where clockwise and mirrored disagree**, `InstanceRecord::mFlipFacing`:
        /// a scale of minus one along x is a determinant of minus one, and a turn of a half about z is
        /// a determinant of one, which mirrors nothing.
        TEST(RtxInstanceRecordTest, aRowSaysWhichFacesItIsDrawnFrom)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex plain = Testing::addQuadMesh(scene);
            const MeshIndex doubled = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices },
                FoldedShape{ .mSheet = true, .mFolded = true });
            const MeshIndex hemmed = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices },
                FoldedShape{ .mFolded = true });

            const MaterialIndex opaque = scene.addMaterial(Material{});
            const MaterialIndex bothFaces = scene.addMaterial(Material{ .mTwoSided = true });

            const PlacementIndex solid = scene.addInstance(MeshInstance{ .mMesh = plain, .mMaterial = opaque });
            const PlacementIndex stated = scene.addInstance(MeshInstance{ .mMesh = plain, .mMaterial = bothFaces });
            const PlacementIndex leaf = scene.addInstance(MeshInstance{ .mMesh = doubled, .mMaterial = opaque });
            const PlacementIndex awning = scene.addInstance(MeshInstance{ .mMesh = hemmed, .mMaterial = opaque });

            const Records records = whole(scene);

            EXPECT_FALSE(records[solid].mTwoSided) << "the scene root culls everything the content does not spare";
            EXPECT_TRUE(records[stated].mTwoSided) << "a material the content turned culling off for";
            EXPECT_TRUE(records[leaf].mTwoSided) << "a shape the content doubled and the fold halved";
            EXPECT_TRUE(records[awning].mTwoSided) << "and one the fold took a twin from anywhere at all";

            const osg::Matrixf mirror = osg::Matrixf::scale(-1.0f, 1.0f, 1.0f);
            const osg::Matrixf halfTurn = osg::Matrixf::rotate(osg::PIf, osg::Vec3f(0.0f, 0.0f, 1.0f));
            const auto place = [&](const osg::Matrixf& transform, bool clockwise) {
                return scene.addInstance(MeshInstance{ .mTransform = WorldTransform(transform),
                    .mMesh = plain,
                    .mMaterial = opaque,
                    .mClockwise = clockwise });
            };
            const PlacementIndex mirrored = place(mirror, false);
            const PlacementIndex stencilled = place(osg::Matrixf::identity(), true);
            const PlacementIndex leftArm = place(mirror, true);
            const PlacementIndex turned = place(halfTurn, true);

            const Records placed = whole(scene);
            EXPECT_FALSE(placed[solid].mFlipFacing) << "neither clockwise nor mirrored";
            EXPECT_TRUE(placed[mirrored].mFlipFacing) << "a mirror turns the rasterizer's front round";
            EXPECT_TRUE(placed[stencilled].mFlipFacing) << "a content file's clockwise front";
            EXPECT_FALSE(placed[leftArm].mFlipFacing) << "a rigid left part, clockwise over its mirror";
            EXPECT_TRUE(placed[turned].mFlipFacing) << "a half turn mirrors nothing";
        }

        /// OpenSceneGraph's transform and an instance descriptor's must move a point to the same
        /// place.
        ///
        /// OSG multiplies a row vector on the left and a descriptor a column vector on the right, so
        /// the conversion is a transpose with the translation moved from the last row to the last
        /// column. Getting it wrong mirrors the world about its diagonal, which symmetrical
        /// architecture hides well enough to survive being looked at.
        ///
        /// Asserted on `Transform3x4`, which is where that transposition happens for every backend.
        TEST(RtxTransformTest, theNeutralTransformMovesAPointWhereOpenSceneGraphWould)
        {
            osg::Matrixf matrix = osg::Matrixf::scale(2.0f, 2.0f, 2.0f)
                * osg::Matrixf::rotate(osg::DegreesToRadians(37.0f), osg::Vec3f(0.3f, -0.5f, 0.8f))
                * osg::Matrixf::translate(11.0f, -23.0f, 5.0f);

            const osg::Vec3f point(3.0f, -5.0f, 7.0f);
            const osg::Vec3f expected = point * matrix;

            const Transform3x4 transform = toTransform3x4(matrix);
            for (std::size_t row = 0; row < 3; ++row)
            {
                const float actual = transform.mRows[row][0] * point.x() + transform.mRows[row][1] * point.y()
                    + transform.mRows[row][2] * point.z() + transform.mRows[row][3];
                EXPECT_NEAR(actual, expected[static_cast<std::int32_t>(row)], 1e-3f) << "row " << row;
            }
        }

        /// Vulkan stores the same three rows of four, so its conversion must not reorder anything.
        ///
        /// Cheap, and it is the assertion a second backend copies: whatever `MTLPackedFloat4x3` or
        /// anything else stores, it has to come back to these twelve numbers in this order.
        TEST(RtxTransformTest, theVulkanTransformRestatesTheNeutralRowsUnchanged)
        {
            const Transform3x4 transform{
                { { { 1.0f, 2.0f, 3.0f, 4.0f }, { 5.0f, 6.0f, 7.0f, 8.0f }, { 9.0f, 10.0f, 11.0f, 12.0f } } }
            };

            const VkTransformMatrixKHR converted = toVulkanTransform(transform);
            for (std::size_t row = 0; row < 3; ++row)
                for (std::size_t column = 0; column < 4; ++column)
                    EXPECT_EQ(converted.matrix[row][column], transform.mRows[row][column])
                        << "row " << row << " column " << column;
        }
    }
}
