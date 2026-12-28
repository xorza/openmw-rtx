#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/Drawable>
#include <osg/FrontFace>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/LOD>
#include <osg/Material>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Matrixf>
#include <osg/Node>
#include <osg/PolygonMode>
#include <osg/PrimitiveSet>
#include <osg/Quat>
#include <osg/Sequence>
#include <osg/StateSet>
#include <osg/Switch>
#include <osg/Texture2D>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <components/contentstore/store.hpp>
#include <components/misc/constants.hpp>
#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/nifosg/autotransform.hpp>
#include <components/nifosg/controller.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/mirror/reading/flipbook.hpp>
#include <components/rtx/mirror/reading/materialreading.hpp>
#include <components/rtx/mirror/reading/meshreader.hpp>
#include <components/rtx/mirror/reading/surfacedescription.hpp>
#include <components/rtx/mirror/templates/modelmaterials.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/mirror/templates/templatewalk.hpp>
#include <components/rtx/mirror/walk/materialresolver.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/meshtable.hpp>
#include <components/sceneutil/extradata.hpp>
#include <components/shader/automaps.hpp>
#include <components/testing/util.hpp>

namespace Rtx::Testing
{
    namespace
    {
        /// The walk reaches what the frame's walk reaches of a model that stands still, and hands
        /// each drawable the chain and the transform the frame would have composed for it.
        TEST(RtxTemplateWalkTest, aTemplateIsWalkedByTheFrameWalksRulesForWhatStandsStill)
        {
            osg::ref_ptr<osg::Group> root = new osg::Group;
            osg::StateSet* rootState = root->getOrCreateStateSet();

            // A colour on the root, so a part read under it shows the root's state set was in
            // force at the drawable.
            osg::ref_ptr<osg::Material> tint = new osg::Material;
            tint->setDiffuse(osg::Material::FRONT_AND_BACK, osg::Vec4f(0.25f, 0.5f, 0.75f, 1.0f));
            rootState->setAttribute(tint);

            // Ten units along x, over everything below.
            osg::ref_ptr<osg::MatrixTransform> moved
                = new osg::MatrixTransform(osg::Matrix::translate(10.0f, 0.0f, 0.0f));
            root->addChild(moved);

            // A clockwise front over everything moved, as a content file's `NiStencilProperty` states one, which the
            // frame's walk puts on the placement (`MeshInstance::mClockwise`).
            moved->getOrCreateStateSet()->setAttribute(new osg::FrontFace(osg::FrontFace::CLOCKWISE));

            // A switch with its first branch off: the harvested plant, the night lamp at noon.
            osg::ref_ptr<osg::Switch> branches = new osg::Switch;
            osg::ref_ptr<osg::Geometry> off = makeQuad();
            osg::ref_ptr<osg::Geometry> on = makeQuad();
            on->getOrCreateStateSet();
            branches->addChild(off, false);
            branches->addChild(on, true);
            moved->addChild(branches);

            // A flipbook standing on its second frame.
            osg::ref_ptr<osg::Sequence> frames = new osg::Sequence;
            osg::ref_ptr<osg::Geometry> first = makeQuad();
            osg::ref_ptr<osg::Geometry> second = makeQuad();
            frames->addChild(first);
            frames->addChild(second);
            frames->setValue(1);
            moved->addChild(frames);

            // An LOD stands its nearest level, the far one first so that the answer is not the
            // first child: a ray is owed the finest, as the frame walk takes it.
            osg::ref_ptr<osg::LOD> levels = new osg::LOD;
            osg::ref_ptr<osg::Geometry> near = makeQuad();
            osg::ref_ptr<osg::Geometry> far = makeQuad();
            levels->addChild(far, 100.0f, 1000.0f);
            levels->addChild(near, 0.0f, 100.0f);
            moved->addChild(levels);

            // The near level carries tangents, and the only ones: its part's run of them starts the
            // model's.
            osg::ref_ptr<osg::Vec4Array> tangents = new osg::Vec4Array;
            for (const float handedness : { 1.0f, -1.0f, 1.0f, -1.0f })
                tangents->push_back(osg::Vec4f(1.0f, 0.0f, 0.0f, handedness));
            near->setTexCoordArray(Shader::sTangentUnit, tangents, osg::Array::BIND_PER_VERTEX);

            // What the loader hid, under a mask the walk is told to keep out of.
            constexpr osg::Node::NodeMask hidden = 0x1;
            osg::ref_ptr<osg::Geometry> collision = makeQuad();
            collision->setNodeMask(hidden);
            root->addChild(collision);

            // A heat haze, which draws into the rasterizer's distortion buffer alone.
            osg::ref_ptr<osg::Group> haze = new osg::Group;
            SceneUtil::setupDistortion(*haze, SceneUtil::DistortionConfig{});
            osg::ref_ptr<osg::Geometry> hazed = makeQuad();
            haze->addChild(hazed);
            root->addChild(haze);

            PreparedModel model;
            ThreadContent content;
            TemplateWalk walk(nullptr);
            walk.read(*root, ~hidden, model, content);

            ASSERT_EQ(model.mParts.size(), 3u) << "the branch that is on, the frame shown, and the near level";
            EXPECT_EQ(model.mParts[2].mRuns.mVertices.getEnd(), 12u) << "three quads' corners, appended in turn";

            EXPECT_EQ(model.mParts[0].mDrawable, on.get());
            ASSERT_EQ(model.chainOf(model.mParts[0]).size(), 1u);
            EXPECT_EQ(model.chainOf(model.mParts[0])[0], rootState)
                << "the drawable's own state set states nothing, and the root's is the chain's one link: a front is "
                   "the placement's and keys no material";
            for (const PreparedPart& part : model.mParts)
                EXPECT_TRUE(part.mClockwise) << "every part stands under the clockwise front";
            ASSERT_TRUE(model.mParts[0].mMaterial.mDescribed.has_value());
            EXPECT_EQ(model.mParts[0].mMaterial.mDescribed->mDiffuseColour, (EncodedColour{ 0.25f, 0.5f, 0.75f }))
                << "and the root's state set was in force at it";
            EXPECT_EQ(osg::Vec3f() * model.mParts[0].mLocal, osg::Vec3f(10.0f, 0.0f, 0.0f))
                << "moved by the transform above it";
            EXPECT_EQ(model.mParts[0].mRuns.mVertices, (Rtx::Run{ .mOffset = 0, .mCount = 4 }));

            EXPECT_EQ(model.mParts[1].mDrawable, second.get()) << "the frame the sequence stands on, unstepped";
            ASSERT_EQ(model.chainOf(model.mParts[1]).size(), 1u);
            EXPECT_EQ(model.chainOf(model.mParts[1])[0], rootState) << "nearest last, and the root is all there is";
            EXPECT_EQ(model.mParts[1].mRuns.mVertices, (Rtx::Run{ .mOffset = 4, .mCount = 4 }));

            EXPECT_EQ(model.mParts[2].mDrawable, near.get());
            EXPECT_EQ(model.mParts[0].mRuns.mTangents.mCount, 0u);
            EXPECT_EQ(model.mParts[1].mRuns.mTangents.mCount, 0u);
            EXPECT_EQ(model.mParts[2].mRuns.mTangents, (Rtx::Run{ .mOffset = 0, .mCount = 4 }));
            const PackedMesh nearReading = model.readingOf(model.mParts[2]);
            ASSERT_EQ(nearReading.mTangents.size(), 4u);
            for (std::size_t vertex = 0; vertex < 4; ++vertex)
            {
                const osg::Vec4f& tangent = (*tangents)[vertex];
                EXPECT_EQ(nearReading.mTangents[vertex],
                    Shaders::packTangent(osg::Vec3f(tangent.x(), tangent.y(), tangent.z()), tangent.w() < 0.0f))
                    << vertex;
            }

            for (const PreparedPart& part : model.mParts)
            {
                EXPECT_NE(part.mDrawable, off.get()) << "a branch that is off is not in the world";
                EXPECT_NE(part.mDrawable, first.get()) << "a frame the flipbook is not on is not shown";
                EXPECT_NE(part.mDrawable, far.get()) << "a level for a farther eye is not the finest";
                EXPECT_NE(part.mDrawable, collision.get()) << "what the loader hid is not walked";
                EXPECT_NE(part.mDrawable, hazed.get()) << "a heat haze is traced";
            }

            // **Nothing was stepped.** A frame's walk moves a flipbook's clock; this one may not,
            // because the template is every clone's and every thread's.
            EXPECT_EQ(frames->getValue(), 1);
        }

        /// The modes named, one bit each.
        NightDayModes modesOf(std::initializer_list<NightDayMode> shown)
        {
            NightDayModes modes{ .mBits = 0 };
            for (const NightDayMode mode : shown)
                modes = modes | NightDayModes::only(mode);
            return modes;
        }

        /// **Every branch of a `NightDaySwitch` is read**, under the modes that show it, and a quad
        /// outside the switch under every mode. The game's mode `m` shows child `m` of a switch of
        /// more than `m` children and child 0 of any other (`DayNightCallback`), and `Authored` the
        /// child the file opens on:
        /// - two children, opening on 1: child 0 in `Default` and `InteriorDay` (two is not more
        ///   than two), child 1 in `ExteriorNight` and `Authored`;
        /// - four, opening on 0: each of the first three in the mode of its index, child 0 in
        ///   `Authored` too, and child 3 in none, so it is not read;
        /// - two opening on 0, inside child 1 of two opening on 0, which shows in `ExteriorNight`
        ///   alone: the inner child 0 would show in `Default`, `InteriorDay` and `Authored`, and
        ///   meets the outer's in none, so it is not read; the inner child 1 in `ExteriorNight`.
        TEST(RtxTemplateWalkTest, everyBranchOfADayNightSwitchIsReadUnderTheModesThatShowIt)
        {
            using enum NightDayMode;

            // **Every mode is the four of them, counted from the enum**: a mode added and left out
            // of a hand-written mask would read every unswitched part as switched.
            EXPECT_EQ(modesOf({ Default, ExteriorNight, InteriorDay, Authored }).mBits, NightDayModes::sEvery);
            EXPECT_TRUE(modesOf({ Default, ExteriorNight, InteriorDay, Authored }).isEvery());
            EXPECT_FALSE(modesOf({ Default, ExteriorNight, InteriorDay }).isEvery());

            const auto dayNight = [](std::initializer_list<osg::Node*> children, std::uint32_t opensOn) {
                osg::ref_ptr<osg::Switch> branches = new osg::Switch;
                branches->setName(Constants::NightDayLabel);
                for (osg::Node* child : children)
                    branches->addChild(child, false);
                branches->setSingleChildOn(opensOn);
                return branches;
            };

            struct Read
            {
                const osg::Drawable* mDrawable = nullptr;
                NightDayModes mModes;
            };

            const osg::ref_ptr<osg::Geometry> quads[] = { makeQuad(), makeQuad(), makeQuad(), makeQuad() };
            const osg::ref_ptr<osg::Group> outerNight = new osg::Group;
            outerNight->addChild(dayNight({ quads[2], quads[3] }, 0));

            const std::pair<osg::ref_ptr<osg::Switch>, std::vector<Read>> cases[] = {
                { dayNight({ quads[0], quads[1] }, 1),
                    { { quads[0], modesOf({ Default, InteriorDay }) },
                        { quads[1], modesOf({ ExteriorNight, Authored }) } } },
                { dayNight({ quads[0], quads[1], quads[2], quads[3] }, 0),
                    { { quads[0], modesOf({ Default, Authored }) }, { quads[1], modesOf({ ExteriorNight }) },
                        { quads[2], modesOf({ InteriorDay }) } } },
                { dayNight({ quads[0], outerNight }, 0),
                    { { quads[0], modesOf({ Default, InteriorDay, Authored }) },
                        { quads[3], modesOf({ ExteriorNight }) } } },
            };

            ThreadContent content;
            TemplateWalk walk(nullptr);
            for (std::size_t at = 0; at < std::size(cases); ++at)
            {
                const auto& [branches, read] = cases[at];
                const osg::ref_ptr<osg::Geometry> plain = makeQuad();
                osg::ref_ptr<osg::Group> root = new osg::Group;
                root->addChild(plain);
                root->addChild(branches);

                PreparedModel model;
                walk.read(*root, ~0u, model, content);
                ASSERT_EQ(model.mParts.size(), 1 + read.size()) << at;
                EXPECT_EQ(model.mParts[0].mDrawable, plain.get()) << at;
                EXPECT_TRUE(model.mParts[0].mModes.isEvery()) << at << ": outside the switch";
                for (std::size_t part = 0; part < read.size(); ++part)
                {
                    EXPECT_EQ(model.mParts[1 + part].mDrawable, read[part].mDrawable) << at << ", " << part;
                    EXPECT_EQ(model.mParts[1 + part].mModes, read[part].mModes) << at << ", " << part;
                }
            }
        }

        /// **A part under a billboard is a turn**, which the ring makes toward the eye on every walk: its billboards,
        /// outermost first, each with where its parent stands below the one over it, and where the part stands below
        /// the innermost, which together make the part's place at the rotation its file was authored with. A part
        /// under none turns by nothing, and one beside the billboards stands at its whole place as before.
        TEST(RtxTemplateWalkTest, aPartUnderABillboardIsReadAsTheTurnsItStandsUnder)
        {
            const auto billboardAt = [](const osg::Vec3f& at, const osg::Quat& rotation) {
                osg::ref_ptr<NifOsg::AutoTransform> billboard = new NifOsg::AutoTransform;
                billboard->setScale(1.0f);
                billboard->setRotation(rotation);
                billboard->setTranslation(at);
                return billboard;
            };

            // Root, a lift of 40, a billboard 10 along x turned a quarter about z, a step of 5 along y, a second
            // billboard 2 up, and a sheet 3 along x under it; and a sheet beside the billboards.
            osg::ref_ptr<osg::Group> root = new osg::Group;
            osg::ref_ptr<osg::MatrixTransform> lift
                = new osg::MatrixTransform(osg::Matrix::translate(0.0f, 0.0f, 40.0f));
            root->addChild(lift);
            const osg::ref_ptr<NifOsg::AutoTransform> outer
                = billboardAt(osg::Vec3f(10.0f, 0.0f, 0.0f), osg::Quat(osg::PI_2, osg::Vec3f(0.0f, 0.0f, 1.0f)));
            lift->addChild(outer);
            osg::ref_ptr<osg::MatrixTransform> step
                = new osg::MatrixTransform(osg::Matrix::translate(0.0f, 5.0f, 0.0f));
            outer->addChild(step);
            const osg::ref_ptr<NifOsg::AutoTransform> inner = billboardAt(osg::Vec3f(0.0f, 0.0f, 2.0f), osg::Quat());
            step->addChild(inner);
            osg::ref_ptr<osg::MatrixTransform> over
                = new osg::MatrixTransform(osg::Matrix::translate(3.0f, 0.0f, 0.0f));
            inner->addChild(over);
            const osg::ref_ptr<osg::Geometry> turned = makeQuad();
            over->addChild(turned);
            const osg::ref_ptr<osg::Geometry> still = makeQuad();
            lift->addChild(still);

            PreparedModel model;
            ThreadContent content;
            TemplateWalk walk(nullptr);
            walk.read(*root, ~0u, model, content);

            ASSERT_EQ(model.mParts.size(), 2u);
            const PreparedPart& under = model.mParts[0];
            const PreparedPart& beside = model.mParts[1];
            ASSERT_EQ(under.mDrawable, turned.get());
            ASSERT_EQ(beside.mDrawable, still.get());

            ASSERT_TRUE(under.mTurns.has_value());
            const std::span<const PreparedTurn> turns = model.turnsOf(*under.mTurns);
            ASSERT_EQ(turns.size(), 2u);
            EXPECT_EQ(turns[0].mBillboard, outer.get());
            EXPECT_EQ(turns[0].mAbove, osg::Matrixf::translate(0.0f, 0.0f, 40.0f)) << "the lift, in the template";
            EXPECT_EQ(turns[1].mBillboard, inner.get());
            EXPECT_EQ(turns[1].mAbove, osg::Matrixf::translate(0.0f, 5.0f, 0.0f)) << "the step, below the outer";
            EXPECT_EQ(under.mTurns->mBelow, osg::Matrixf::translate(3.0f, 0.0f, 0.0f)) << "the sheet's own step";

            // As authored: the sheet's origin, 3 along x, 2 up and 5 along y, is (3, 5, 2) under the outer billboard,
            // which turns it a quarter about z to (-5, 3, 2) and stands it 10 along x, under the lift's 40 up: (5, 3,
            // 42). To a float's steps, which the quarter turn's sine and cosine round to.
            const osg::Vec3f authored = osg::Vec3f() * under.mLocal;
            EXPECT_NEAR(authored.x(), 5.0f, 1e-5f);
            EXPECT_NEAR(authored.y(), 3.0f, 1e-5f);
            EXPECT_NEAR(authored.z(), 42.0f, 1e-5f);

            EXPECT_FALSE(beside.mTurns.has_value()) << "a part under no billboard turns by nothing";
            EXPECT_EQ(beside.mLocal, osg::Matrixf::translate(0.0f, 0.0f, 40.0f));
            EXPECT_EQ(model.mTurns.size(), 2u) << "the turned part's two, and none for the part beside";
        }

        /// **A mesh this cannot build is left out on the reader's thread, and its model stands
        /// without it**, as the frame's walk stands a model without a drawable it refuses: the quad
        /// beside it is the model's one part, and the model says why the other went. A mesh past one
        /// block is one, a triangle naming a vertex its drawable does not have is another, and lines
        /// are a third. The walk after it is the next model's, with no reason carried into it.
        TEST(RtxTemplateWalkTest, aMeshThisCannotBuildIsLeftOutAndItsModelStands)
        {
            const std::string pastABlock = "its " + std::to_string(MeshTable::sVertexBlock + 1)
                + " vertices and 3 indices are past the " + std::to_string(MeshTable::sVertexBlock) + " and "
                + std::to_string(MeshTable::sIndexBlock) + " one block of the shared buffers holds";

            // **And lines, which the reader refuses for both walks**, where this one dropped them in
            // silence and the frame's said why.
            osg::ref_ptr<osg::Geometry> rope = new osg::Geometry;
            rope->setVertexArray(makePositions({ osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f) }));
            rope->addPrimitiveSet(new osg::DrawArrays(GL_LINES, 0, 2));

            // **And faces a wireframe draws as lines**, the repack's test room's helper cubes, which the frame's walk
            // leaves out for the same reason.
            osg::ref_ptr<osg::Geometry> wire = makeQuad();
            wire->getOrCreateStateSet()->setAttribute(
                new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK, osg::PolygonMode::LINE));
            // **And a part whose place in the model is not a number**, which the frame's walk refuses
            // at the top level and this one let through into every placement of it.
            osg::ref_ptr<osg::MatrixTransform> nowhere = new osg::MatrixTransform(
                osg::Matrixd::translate(osg::Vec3d(std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0)));
            nowhere->addChild(makeQuad());

            ThreadContent content;
            TemplateWalk walk(nullptr);
            for (const auto& [broken, why] :
                { std::pair<osg::ref_ptr<osg::Node>, std::string>{ makePastOneBlock(), pastABlock },
                    std::pair<osg::ref_ptr<osg::Node>, std::string>{
                        makeIndexPastItsVertices(), std::string("its triangles name vertex 4 of 4") },
                    std::pair<osg::ref_ptr<osg::Node>, std::string>{
                        rope, std::string("its lines and points have no width a ray can meet") },
                    std::pair<osg::ref_ptr<osg::Node>, std::string>{
                        wire, std::string("its lines and points have no width a ray can meet") },
                    std::pair<osg::ref_ptr<osg::Node>, std::string>{
                        nowhere, std::string("its place is not a finite number") } })
            {
                osg::ref_ptr<osg::Group> root = new osg::Group;
                const osg::ref_ptr<osg::Geometry> kept = makeQuad();
                root->addChild(broken);
                root->addChild(kept);

                PreparedModel model;
                walk.read(*root, ~0u, model, content);
                EXPECT_EQ(model.mRefused, why);
                ASSERT_EQ(model.mParts.size(), 1u) << "the model was refused whole";
                EXPECT_EQ(model.mParts[0].mDrawable, kept.get());
                EXPECT_EQ(model.mParts[0].mRuns.mVertices, (Rtx::Run{ .mOffset = 0, .mCount = 4 }))
                    << "the refused mesh left arrays behind";

                const osg::ref_ptr<osg::Geometry> quad = makeQuad();
                PreparedModel next;
                walk.read(*quad, ~0u, next, content);
                EXPECT_EQ(model.mStreams.getContentBytes(), next.mStreams.getContentBytes())
                    << "the refused mesh left streams behind";
                EXPECT_TRUE(next.mRefused.empty()) << "a refusal carried into the next model";
                EXPECT_EQ(next.mParts.size(), 1u);
            }

            // **And a part past the most a model stands** (`PreparedModel::sPartsMost`), a count the file states and
            // the placer narrowed to sixteen bits under an assert alone: a model one short of it takes the next
            // drawable, and the one after is left out with nothing of it read into the model.
            static_assert(PreparedModel::sPartsMost == 65535);
            PreparedModel full;
            full.mParts.resize(PreparedModel::sPartsMost - 1);
            osg::ref_ptr<osg::Group> two = new osg::Group;
            two->addChild(makeQuad());
            two->addChild(makeQuad());
            walk.read(*two, ~0u, full, content);
            ASSERT_EQ(full.mParts.size(), PreparedModel::sPartsMost);
            EXPECT_EQ(full.mParts.back().mDrawable.get(), two->getChild(0));
            EXPECT_EQ(full.mRefused, "its parts past the 65535 a model stands are left out");
            PreparedModel one;
            walk.read(*two->getChild(0), ~0u, one, content);
            EXPECT_EQ(full.mStreams.getContentBytes(), one.mStreams.getContentBytes())
                << "the part left out left streams behind";
        }

        /// **A model's materials are read with none of its meshes, each chain of state sets once**: two quads under
        /// the root's chain, one under a chain of its own, and a quad whose faces are drawn as lines. Three drawables
        /// a part is read of, two chains, so two readings, each keyed on the chain its part is: the lines stand
        /// nothing and wear nothing here either. Read whole, the same model's three parts name those two chains. A
        /// quad under no state set at all is keyed by nothing, and no reading is made of it.
        ///
        /// **And each reading carries the maps its model's flipbooks turn**, read and never run: a flip controller on
        /// the lid, writing the unit its map is stated at, turns the lid's diffuse through its own list, no frame of
        /// which is the texture the lid names at rest; one on the root writing unit one, where the root states no
        /// map, turns nothing.
        TEST(RtxTemplateWalkTest, aModelsMaterialsAreReadAChainOnceWithNoMesh)
        {
            const std::vector<osg::ref_ptr<osg::Texture2D>> frames{
                new osg::Texture2D(makeImage("textures/lid0.dds", 2, 2)),
                new osg::Texture2D(makeImage("textures/lid1.dds", 2, 2)),
            };
            osg::ref_ptr<NifOsg::FlipController> turnsLid = new NifOsg::FlipController(0, 1.0f, frames);

            osg::ref_ptr<osg::Group> root = new osg::Group;
            paint(*root->getOrCreateStateSet(), "textures/crate.dds");
            root->addUpdateCallback(new NifOsg::FlipController(1, 1.0f, frames));
            root->addChild(makeQuad(0.0f));
            root->addChild(makeQuad(1.0f));
            osg::ref_ptr<osg::Geometry> lid = makeQuad(2.0f);
            paint(*lid->getOrCreateStateSet(), "textures/lid.dds");
            lid->addUpdateCallback(turnsLid);
            root->addChild(lid);
            osg::ref_ptr<osg::Geometry> wire = makeQuad(3.0f);
            wire->getOrCreateStateSet()->setAttribute(
                new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK, osg::PolygonMode::LINE));
            root->addChild(wire);

            ThreadContent content;
            TemplateWalk walk(nullptr);
            ModelMaterials materials;
            walk.readMaterials(*root, ~0u, materials, content);
            ASSERT_EQ(materials.mReadings.size(), 2u);
            ASSERT_EQ(materials.mChainOf.size(), 2u);
            ASSERT_EQ(materials.chainOf(0).size(), 1u);
            EXPECT_EQ(materials.chainOf(0)[0], root->getStateSet());
            ASSERT_EQ(materials.chainOf(1).size(), 2u);
            EXPECT_EQ(materials.chainOf(1)[0], root->getStateSet());
            EXPECT_EQ(materials.chainOf(1)[1], lid->getStateSet());
            for (const MaterialReading& reading : materials.mReadings)
                EXPECT_TRUE(reading.mDescribed.has_value());
            const FlippedMap lidTurned{ .mFlipbook
                = Flipbook{ .mFrames = turnsLid->getTextures().data(), .mFrameCount = 2, .mUnit = 0 },
                .mMap = SurfaceMap::Diffuse };
            ASSERT_EQ(materials.mFlippedOf.size(), 2u);
            EXPECT_TRUE(materials.flippedOf(0).empty());
            ASSERT_EQ(materials.flippedOf(1).size(), 1u);
            EXPECT_EQ(materials.flippedOf(1)[0], lidTurned);

            PreparedModel model;
            walk.read(*root, ~0u, model, content);
            ASSERT_EQ(model.mParts.size(), 3u);
            EXPECT_TRUE(std::ranges::equal(model.chainOf(model.mParts[0]), materials.chainOf(0)));
            EXPECT_TRUE(std::ranges::equal(model.chainOf(model.mParts[1]), materials.chainOf(0)));
            EXPECT_TRUE(std::ranges::equal(model.chainOf(model.mParts[2]), materials.chainOf(1)));
            EXPECT_TRUE(model.flippedOf(model.mParts[0]).empty());
            EXPECT_TRUE(model.flippedOf(model.mParts[1]).empty());
            ASSERT_EQ(model.flippedOf(model.mParts[2]).size(), 1u);
            EXPECT_EQ(model.flippedOf(model.mParts[2])[0], lidTurned);

            // Read again into the same room, it is the same reading and no second copy.
            materials.reuse();
            walk.readMaterials(*root, ~0u, materials, content);
            EXPECT_EQ(materials.mReadings.size(), 2u);
            EXPECT_EQ(materials.mChains.size(), 3u);
            EXPECT_EQ(materials.mFlipped.size(), 1u);

            osg::ref_ptr<osg::Group> bare = new osg::Group;
            bare->addChild(makeQuad(0.0f));
            materials.reuse();
            walk.readMaterials(*bare, ~0u, materials, content);
            EXPECT_TRUE(materials.mReadings.empty());
            EXPECT_TRUE(materials.mChainOf.empty());
            EXPECT_TRUE(materials.mChains.empty());
            EXPECT_TRUE(materials.mFlippedOf.empty());
        }

        /// **What a walk files is its version's**: a model of two quads, one painted with a diffuse and a normal map
        /// whose chain is made again, walked into a store, files these keys — a shape each — digested in their order
        /// sorted. A walk that reads a model otherwise files other keys, and every manifest a preparation kept under
        /// the version before stands for walks this one would not make: move `TemplateWalk::sVersion` with this digest.
        /// A pass whose own version moved moves it too, and its keys say so.
        TEST(RtxTemplateWalkTest, aWalksKeysAreItsVersions)
        {
            osg::ref_ptr<osg::Image> normals = makeImage("textures/tx_rock_n.dds", 2, 2);
            std::fill_n(normals->data(), normals->getTotalSizeInBytes(), static_cast<std::uint8_t>(128));

            osg::ref_ptr<osg::Group> root = new osg::Group;
            osg::ref_ptr<osg::Geometry> painted = makeQuad();
            paint(*painted->getOrCreateStateSet(), "textures/tx_a.dds");
            paint(*painted->getOrCreateStateSet(), *normals, TextureRole::Normal);
            root->addChild(painted);
            root->addChild(makeQuad());

            ContentStore::Store store(TestingOpenMW::currentTestDirPath() / "store", sContentStorePolicy);
            ThreadContent content(&store);
            TemplateWalk walk(nullptr);
            std::vector<StoredKey> keys;
            content.mPreprocessor.collectKeys(&keys);
            PreparedModel model;
            walk.read(*root, ~0u, model, content);
            content.mPreprocessor.collectKeys(nullptr);
            ASSERT_FALSE(keys.empty()) << "the walk filed nothing, so this holds nothing";

            std::ranges::sort(keys, [](const StoredKey& a, const StoredKey& b) { return a.mKey.mHash < b.mKey.mHash; });
            Misc::HashState digest;
            for (const StoredKey& key : keys)
            {
                digest.add(key.mKey.mHash);
                digest.add(static_cast<std::uint32_t>(key.mPass));
            }
            EXPECT_EQ(TemplateWalk::sVersion, 3u);
            EXPECT_EQ(digest.getWords(), (Misc::DigestWords{ 0xaa8b88f7d9e35441, 0xd180a10ed8f25845 }))
                << keys.size() << " keys: the walk files other keys, so move `TemplateWalk::sVersion` with this digest";
        }
    }
}
