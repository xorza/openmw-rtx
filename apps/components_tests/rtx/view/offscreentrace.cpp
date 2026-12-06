#include <algorithm>
#include <cstdint>
#include <cstring>
#include <numbers>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/BoundingSphere>
#include <osg/FrameStamp>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/StateSet>
#include <osg/Vec3d>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/countingrenderer.hpp>
#include <apps/components_tests/rtx/support/firsttexel.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/nullfeed.hpp>
#include <components/rtx/mirror/released.hpp>
#include <components/rtx/mirror/walkcontext.hpp>
#include <components/rtx/preprocess/contentpass.hpp>
#include <components/rtx/preprocess/texturehands.hpp>
#include <components/rtx/renderer/residency.hpp>
#include <components/rtx/renderer/slot.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/view/offscreentrace.hpp>
#include <components/rtx/view/viewscene.hpp>
#include <components/sceneutil/offscreenframing.hpp>
#include <components/sceneutil/riggeometry.hpp>
#include <components/sceneutil/skeleton.hpp>
#include <components/sceneutil/statesetupdater.hpp>

namespace Rtx
{
    namespace
    {
        /// The walk mask that keeps every node: a node mask's default is all ones.
        constexpr osg::Node::NodeMask sEveryNode = ~0u;

        /// The clock a redraw runs on, which has to read differently every time: everything skinned
        /// refuses to move for a traversal number it has already seen.
        osg::ref_ptr<osg::FrameStamp> stampAt(std::uint32_t frame)
        {
            osg::ref_ptr<osg::FrameStamp> stamp = new osg::FrameStamp;
            stamp->setFrameNumber(frame);
            stamp->setSimulationTime(frame);
            stamp->setReferenceTime(frame);
            return stamp;
        }

        /// **Two kinds, and the constructor is which.** A picture of the world owns no scene, so its
        /// traversal mask does nothing: the rasterizer's camera cull mask is the only reader of that
        /// number, which is why `MWRender::LocalMap`'s inclusion mask is not the weather bug again. Either
        /// kind reserves room for its picture as it is made (`PictureRenderer::reservePicture`).
        TEST(RtxOffscreenTraceTest, aPictureOfTheWorldOwnsNoSceneAndOneOfASubjectDoes)
        {
            SceneIdentities identities;
            Testing::CountingRenderer renderer;
            Testing::NullFeed feed;
            Residency residency(renderer, SlotLayout{});
            WalkContext context;
            const PictureHost host{ .mRenderer = renderer,
                .mResidency = residency,
                .mFeed = feed,
                .mIdentities = identities,
                .mWalks = context };
            osg::ref_ptr<osg::Group> subject = new osg::Group;
            subject->addChild(Testing::makeQuad());

            const OffscreenTrace world(
                host, ViewRequest{ .mWidth = 64, .mHeight = 64, .mRayMask = Shaders::MASK_EVERY_CLASS });
            EXPECT_TRUE(world.isOfWorld());
            EXPECT_EQ(world.getScene(), nullptr);
            EXPECT_EQ(renderer.mViewScenes, 0u);
            EXPECT_EQ(renderer.mPictureWidth, 64u);
            EXPECT_EQ(renderer.mPictureHeight, 64u);

            {
                const OffscreenTrace doll(host,
                    ViewRequest{ .mWidth = 32,
                        .mHeight = 128,
                        .mRayMask = Shaders::MASK_EVERY_CLASS,
                        .mSubject = subject.get(),
                        .mSubjectMask = sEveryNode });
                EXPECT_FALSE(doll.isOfWorld());
                ASSERT_NE(doll.getScene(), nullptr);
                EXPECT_EQ(renderer.mPictureWidth, 64u) << "a narrower view shrank the room";
                EXPECT_EQ(renderer.mPictureHeight, 128u) << "a taller view did not grow it";
                EXPECT_EQ(renderer.mViewScenes, 1u);
                EXPECT_TRUE(renderer.mViewDropped.empty());
            }

            // The scene goes with the picture, once.
            EXPECT_EQ(renderer.mViewDropped, (std::vector<std::uint32_t>{ 0 }));
        }

        /// **A picture hands its own light, what it draws and its backdrop**, which no world
        /// describes: the renderer lays them over the viewpoint (`VulkanRenderer::traceGuiTexture`).
        /// The light's direction unit, and its colours as irradiance, `decodeColour(c) * pi`: a
        /// white diffuse is pi, and a black ambient nought.
        TEST(RtxOffscreenTraceTest, aPictureHandsItsLightWhatItDrawsAndItsBackdrop)
        {
            SceneIdentities identities;
            Testing::CountingRenderer renderer;
            Testing::NullFeed feed;
            Residency residency(renderer, SlotLayout{});
            WalkContext context;
            const PictureHost host{ .mRenderer = renderer,
                .mResidency = residency,
                .mFeed = feed,
                .mIdentities = identities,
                .mWalks = context };
            OffscreenTrace world(host,
                ViewRequest{ .mWidth = 64,
                    .mHeight = 64,
                    .mRayMask = Shaders::MASK_STATIC,
                    .mLamps = false,
                    .mFraming = { .mProjection = SceneUtil::Perspective{ .mFieldOfView = 60.f } },
                    .mLight = { .mDirection = osg::Vec3f(0.f, 0.f, 2.f),
                        .mDiffuse = osg::Vec4f(1.f, 1.f, 1.f, 1.f),
                        .mAmbient = osg::Vec4f(0.f, 0.f, 0.f, 1.f) },
                    .mClear = osg::Vec4f(0.f, 0.f, 0.f, 0.5f) });
            EXPECT_TRUE(world.traceInto(GuiSlot(0), OffscreenTrace::Copy::None))
                << "a picture traced said it recorded nothing";

            ASSERT_TRUE(renderer.mTraced.has_value());
            EXPECT_EQ(renderer.mTraced->mScene, SceneSlot::world()) << "a picture of the world traced another scene";
            const GuiTraceOptions& options = renderer.mTraced->mOptions;
            EXPECT_EQ(options.mRayMask, Shaders::MASK_STATIC);
            EXPECT_FALSE(options.mLamps);
            EXPECT_EQ(options.mClear[3], 0.5f);
            EXPECT_EQ(options.mLight.mDirection, osg::Vec3f(0.f, 0.f, 1.f));
            const float pi = std::numbers::pi_v<float>;
            EXPECT_EQ(options.mLight.mIrradiance, osg::Vec3f(pi, pi, pi));
            EXPECT_EQ(options.mLight.mAmbient, osg::Vec3f());
            EXPECT_EQ(renderer.mTraced->mView.mEyes.mWorld.mWidth, 64u);

            // A field of view of nought is no camera, and nothing is traced or said to be.
            renderer.mTraced.reset();
            OffscreenTrace blind(host,
                ViewRequest{ .mWidth = 64,
                    .mHeight = 64,
                    .mRayMask = Shaders::MASK_STATIC,
                    .mFraming = { .mProjection = SceneUtil::Perspective{ .mFieldOfView = 0.f } } });
            EXPECT_FALSE(blind.traceInto(GuiSlot(0), OffscreenTrace::Copy::Kept))
                << "a camera refused said it recorded";
            EXPECT_FALSE(renderer.mTraced.has_value());
        }

        /// **The slot is the handle's, and one handle gives it back.** Moved, the slot goes with the move
        /// and the emptied handle drops nothing; the one that holds it at the end drops it once.
        TEST(RtxOffscreenTraceTest, aViewSceneGivesItsSlotBackOnceHoweverItIsMoved)
        {
            Testing::CountingRenderer renderer;
            Testing::NullFeed feed;
            Residency residency(renderer, SlotLayout{});
            {
                ViewScene taken(renderer, residency, feed);
                EXPECT_TRUE(taken.holds());
                EXPECT_EQ(taken.get(), SceneSlot::view(0));
                EXPECT_EQ(renderer.mViewScenes, 1u);

                ViewScene moved(std::move(taken));
                // The test reads the moved-from object, whose state is what it checks.
                // NOLINTNEXTLINE(bugprone-use-after-move)
                EXPECT_FALSE(taken.holds()) << "a moved-from handle still holds the slot";
                EXPECT_EQ(moved.get(), SceneSlot::view(0));

                ViewScene assigned;
                EXPECT_FALSE(assigned.holds());
                assigned = std::move(moved);
                // The test reads the moved-from object, whose state is what it checks.
                // NOLINTNEXTLINE(bugprone-use-after-move)
                EXPECT_FALSE(moved.holds());
                EXPECT_EQ(assigned.get(), SceneSlot::view(0));
                EXPECT_TRUE(renderer.mViewDropped.empty()) << "a move dropped the slot";

                // Assigned over, the slot a handle held goes back before it takes the next.
                assigned = ViewScene(renderer, residency, feed);
                EXPECT_EQ(renderer.mViewDropped, (std::vector<std::uint32_t>{ 0 }));
                EXPECT_EQ(assigned.get(), SceneSlot::view(1));
            }
            EXPECT_EQ(renderer.mViewDropped, (std::vector<std::uint32_t>{ 0, 1 }));
        }

        /// A subject taken apart and put back together places what is there now and lets the rest go.
        ///
        /// **The property `NpcAnimation::updateParts` needs.** Between redraws the game frees the body
        /// parts that changed and builds their replacements, so a mirror that kept what it met last time
        /// draws clothes the character took off, and one that swept by renumbering would rebuild every
        /// acceleration structure in the doll on every frame of a slider drag.
        TEST(RtxOffscreenTraceTest, aRebuiltSubjectPlacesWhatArrivedAndHandsTheRoomToWhatComesNext)
        {
            SceneIdentities identities;
            Testing::CountingRenderer renderer;
            Testing::NullFeed feed;
            Residency residency(renderer, SlotLayout{});
            WalkContext context;
            const PictureHost host{ .mRenderer = renderer,
                .mResidency = residency,
                .mFeed = feed,
                .mIdentities = identities,
                .mWalks = context };
            Released releasing;

            osg::ref_ptr<osg::Geometry> body = Testing::makeQuad();
            osg::ref_ptr<osg::Geometry> shirt = Testing::makeQuad(1.0f);

            osg::ref_ptr<osg::Group> subject = new osg::Group;
            subject->addChild(body);
            subject->addChild(shirt);

            OffscreenTrace trace(host,
                ViewRequest{ .mWidth = 64,
                    .mHeight = 64,
                    .mRayMask = Shaders::MASK_EVERY_CLASS,
                    .mSubject = subject.get(),
                    .mSubjectMask = sEveryNode });
            const SceneDesc& scene = *trace.getScene();

            ASSERT_TRUE(trace.rebuildSubject(*stampAt(1), releasing));

            // Two quads of two triangles each: what a scene holding both looks like.
            EXPECT_EQ(scene.placements().getCounts().mPlaced, 2u);
            EXPECT_EQ(scene.meshes().getTriangleCount(), 4u);
            const std::uint32_t twoQuads = scene.meshes().getVertexRuns().getEnd();

            // The shirt comes off and a hat goes on — one part replaced, not moved.
            subject->removeChild(shirt);
            osg::ref_ptr<osg::Geometry> hat = Testing::makeQuad(2.0f);
            subject->addChild(hat);

            ASSERT_TRUE(trace.rebuildSubject(*stampAt(2), releasing));

            // **The shirt goes to the caller's sink and not where the sweep stands**, so its last
            // reference is dropped on the queue the world's go to: the picture's own sink is empty,
            // and the caller's holds the shirt the sweep let go of.
            const auto holds = [&](const osg::Referenced* object) {
                return std::ranges::any_of(releasing.get(),
                    [&](const osg::ref_ptr<const osg::Referenced>& kept) { return kept.get() == object; });
            };
            EXPECT_TRUE(holds(shirt.get()));
            EXPECT_FALSE(holds(body.get())) << "a part still worn was let go of";
            releasing.clear();

            // **Still two placements and not three**, which is half the assertion: the hat was
            // placed and the shirt was swept. A mirror that kept what it no longer meets reads
            // three here.
            EXPECT_EQ(scene.placements().getCounts().mPlaced, 2u);

            // **And three quads' room for two quads' triangles**, which is the other half: a swept
            // mesh is *freed* rather than compacted away, so the shirt keeps its room in the
            // buffers while its triangles are no longer counted. Two quads' room here would mean
            // the sweep closed the gap and renumbered every mesh above it.
            EXPECT_EQ(scene.meshes().getTriangleCount(), 4u);
            EXPECT_EQ(2 * scene.meshes().getVertexRuns().getEnd(), 3 * twoQuads);

            // The hat comes off in turn, and what replaces it takes the room the sweep is holding.
            subject->removeChild(hat);
            osg::ref_ptr<osg::Geometry> boots = Testing::makeQuad(3.0f);
            subject->addChild(boots);

            ASSERT_TRUE(trace.rebuildSubject(*stampAt(3), releasing));

            EXPECT_EQ(scene.placements().getCounts().mPlaced, 2u);

            // **Two quads' room again and not four**, which is what a freed slot is for: the boots fit
            // the hole the shirt left, and the hat's room at the end goes back as it goes. Four would be
            // a doll that leaks a mesh per change of clothes.
            EXPECT_EQ(scene.meshes().getTriangleCount(), 4u);
            EXPECT_EQ(scene.meshes().getVertexRuns().getEnd(), twoQuads);

            // **Built from nothing exactly once**, across three redraws that each replaced a part: the
            // sweep frees rather than compacts, so a slider drag redrawing the same subject sixty times a
            // second appends to what is already on the device.
            EXPECT_EQ(renderer.mRebuilt, 1u);

            // **And every redraw ends its placement**, so the change lists hold nothing after a hand-over
            // however often the subject changes.
            for (std::uint32_t redraw = 4; redraw < 104; ++redraw)
            {
                subject->removeChild(boots);
                boots = Testing::makeQuad();
                subject->addChild(boots);

                ASSERT_TRUE(trace.rebuildSubject(*stampAt(redraw), releasing));
                ASSERT_TRUE(scene.placements().getMoved().empty()) << "redraw " << redraw;
            }
        }

        /// A controller that notes the clock it was applied at, as a glow or a flipbook reads it.
        class ClockedController : public SceneUtil::StateSetUpdater
        {
        public:
            void setDefaults(osg::StateSet*) override {}

            void apply(osg::StateSet*, osg::NodeVisitor* visitor) override
            {
                mAt = visitor->getFrameStamp()->getSimulationTime();
            }

            double mAt = -1.0;
        };

        /// **A subject's walk is the frame thread's walk.** What it computes from the content goes into
        /// the thread's content, so the doll's first frame counts into the frame's figures and its shapes
        /// are the world's cache's; what hangs on it runs at the world's clock, the one the posing stamp
        /// carries.
        TEST(RtxOffscreenTraceTest, aSubjectsWalkSharesTheThreadsContentAndRunsAtTheWorldsClock)
        {
            SceneIdentities identities;
            Testing::CountingRenderer renderer;
            Testing::NullFeed feed;
            Residency residency(renderer, SlotLayout{});
            WalkContext context;
            const PictureHost host{ .mRenderer = renderer,
                .mResidency = residency,
                .mFeed = feed,
                .mIdentities = identities,
                .mWalks = context };
            Released releasing;

            const osg::ref_ptr<ClockedController> glow = new ClockedController;
            osg::ref_ptr<osg::Group> subject = new osg::Group;
            subject->setCullCallback(glow);
            subject->addChild(Testing::makeQuad());

            OffscreenTrace trace(host,
                ViewRequest{ .mWidth = 64,
                    .mHeight = 64,
                    .mRayMask = Shaders::MASK_EVERY_CLASS,
                    .mSubject = subject.get(),
                    .mSubjectMask = sEveryNode });
            ASSERT_TRUE(trace.rebuildSubject(*stampAt(7), releasing));

            EXPECT_EQ(context.mContent.mPreprocessor.takeStats().at(ContentPassId::Shape).mAsked, 1u)
                << "the doll's one shape was folded somewhere nobody counts";
            EXPECT_EQ(glow->mAt, 7.0) << "the doll's glow ran at a clock of its own";
        }

        /// **A picture whose texels are on their way awaits them**: a quad of a 2x2 colour of one level, its one solid
        /// texel white beside three holes, is asked of the feed at its first rebuild and awaits; once the feed made its
        /// chain and residency took it, the next rebuild stands the slot with the chain, its second level white under a
        /// quarter's alpha, and awaits nothing.
        TEST(RtxOffscreenTraceTest, aPictureAwaitsTheTexelsOnTheirWay)
        {
            SceneIdentities identities;
            Released releasing;

            const std::uint8_t bytes[] = { 255, 255, 255, 255, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
            osg::ref_ptr<osg::Image> file = new osg::Image;
            auto* data = new std::uint8_t[sizeof(bytes)];
            std::memcpy(data, bytes, sizeof(bytes));
            file->setImage(2, 2, 1, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, data, osg::Image::USE_NEW_DELETE);
            file->setFileName("textures/tx_rain.dds");
            osg::ref_ptr<osg::Geometry> subject = Testing::makeQuad();
            Testing::paint(*subject->getOrCreateStateSet(), *file);

            constexpr Testing::Texel box{ 255, 255, 255, 64 };
            const ViewRequest request{ .mWidth = 64,
                .mHeight = 64,
                .mRayMask = Shaders::MASK_EVERY_CLASS,
                .mSubject = subject.get(),
                .mSubjectMask = sEveryNode };
            const auto holdsChain = [&](const Testing::CountingRenderer& renderer) {
                return std::ranges::any_of(renderer.mDescribedSecondTexels,
                    [&](const Testing::Texel& texel) { return static_cast<bool>(Testing::isNear(texel, box, 2)); });
            };

            Testing::CountingRenderer renderer;
            BufferPool pool(TextureHands::sPoolBytes);
            TextureHands hands(nullptr, pool, 1, nullptr);
            Residency residency(renderer, SlotLayout{});
            WalkContext context;
            const PictureHost host{ .mRenderer = renderer,
                .mResidency = residency,
                .mFeed = hands,
                .mIdentities = identities,
                .mWalks = context };
            OffscreenTrace trace(host, request);
            residency.openFrame(renderer, hands, {});
            ASSERT_TRUE(trace.rebuildSubject(*stampAt(1), releasing));
            residency.closeFrame(renderer);
            EXPECT_FALSE(holdsChain(renderer)) << "stood before its texels came";
            EXPECT_TRUE(trace.awaitsImages());

            hands.flush();
            residency.openFrame(renderer, hands, {});
            ASSERT_TRUE(trace.rebuildSubject(*stampAt(2), releasing));
            residency.closeFrame(renderer);
            EXPECT_TRUE(holdsChain(renderer)) << "the made chain was not stood";
            EXPECT_FALSE(trace.awaitsImages());
        }

        /// A subject with nothing in it is a picture nobody should trace.
        ///
        /// **Because a doll is asked for before it is dressed.** The inventory opens on a subtree the
        /// animation has not filled yet, and tracing that leaves the widget holding a scene with no
        /// acceleration structure in it.
        TEST(RtxOffscreenTraceTest, anEmptySubjectSaysThereIsNothingToTrace)
        {
            SceneIdentities identities;
            Testing::CountingRenderer renderer;
            Testing::NullFeed feed;
            Residency residency(renderer, SlotLayout{});
            WalkContext context;
            const PictureHost host{ .mRenderer = renderer,
                .mResidency = residency,
                .mFeed = feed,
                .mIdentities = identities,
                .mWalks = context };
            Released releasing;

            osg::ref_ptr<osg::Group> subject = new osg::Group;

            OffscreenTrace trace(host,
                ViewRequest{ .mWidth = 64,
                    .mHeight = 64,
                    .mRayMask = Shaders::MASK_EVERY_CLASS,
                    .mSubject = subject.get(),
                    .mSubjectMask = sEveryNode });
            EXPECT_FALSE(trace.rebuildSubject(*stampAt(1), releasing));
            EXPECT_EQ(trace.getScene()->placements().getCounts().mPlaced, 0u);
        }

        /// The mask is an inclusion mask, AND-ed at every node — so a category left out of it is
        /// dropped wherever it appears below.
        TEST(RtxOffscreenTraceTest, theSubjectMaskKeepsTheWalkOutOfWhatItDoesNotName)
        {
            SceneIdentities identities;
            Testing::CountingRenderer renderer;
            Testing::NullFeed feed;
            Residency residency(renderer, SlotLayout{});
            WalkContext context;
            const PictureHost host{ .mRenderer = renderer,
                .mResidency = residency,
                .mFeed = feed,
                .mIdentities = identities,
                .mWalks = context };
            Released releasing;

            constexpr osg::Node::NodeMask wanted = 1u << 3;
            constexpr osg::Node::NodeMask other = 1u << 4;

            osg::ref_ptr<osg::MatrixTransform> kept = new osg::MatrixTransform;
            kept->setNodeMask(wanted);
            kept->addChild(Testing::makeQuad());

            osg::ref_ptr<osg::MatrixTransform> skipped = new osg::MatrixTransform;
            skipped->setNodeMask(other);
            skipped->addChild(Testing::makeQuad());

            osg::ref_ptr<osg::Group> subject = new osg::Group;
            subject->addChild(kept);
            subject->addChild(skipped);

            OffscreenTrace trace(host,
                ViewRequest{ .mWidth = 64,
                    .mHeight = 64,
                    .mRayMask = Shaders::MASK_EVERY_CLASS,
                    .mSubject = subject.get(),
                    .mSubjectMask = wanted });
            ASSERT_TRUE(trace.rebuildSubject(*stampAt(1), releasing));

            // One of the two, and the same fixture with `wanted | other` would take both — which is
            // what says the mask is doing the choosing rather than the fixture.
            EXPECT_EQ(trace.getScene()->placements().getCounts().mPlaced, 1u);

            OffscreenTrace both(host,
                ViewRequest{ .mWidth = 64,
                    .mHeight = 64,
                    .mRayMask = Shaders::MASK_EVERY_CLASS,
                    .mSubject = subject.get(),
                    .mSubjectMask = wanted | other });
            ASSERT_TRUE(both.rebuildSubject(*stampAt(1), releasing));
            EXPECT_EQ(both.getScene()->placements().getCounts().mPlaced, 2u);
        }

        /// A unit quad bound rigidly to the one bone of `skeleton`, as a body part is.
        osg::ref_ptr<SceneUtil::RigGeometry> makePart()
        {
            osg::ref_ptr<SceneUtil::RigGeometry> rig = new SceneUtil::RigGeometry;
            rig->setBoneInfo({ SceneUtil::RigGeometry::BoneInfo{ .mName = "bone",
                .mBoundSphere = osg::BoundingSpheref(osg::Vec3f(0.5f, 0.5f, 0.0f), 1.0f),
                .mInvBindMatrix = osg::Matrixf::identity() } });
            rig->setInfluences(std::vector<SceneUtil::RigGeometry::BoneWeights>(
                4, SceneUtil::RigGeometry::BoneWeights{ { 0, 1.0f } }));
            rig->setSourceGeometry(Testing::makeQuad());
            return rig;
        }

        /// **A pick meets a part the doll put on since its last redraw, and logs nothing.** The inventory's
        /// preview attaches new parts in `NpcAnimation::updateParts` and redraws on the next frame; a click
        /// before then would cull a part no update had bound to its skeleton. Updated first, at the
        /// picture's clock, the part is posed as every other. Before the first redraw there is no picture.
        TEST(RtxOffscreenTraceTest, aPickMeetsAPartPutOnSinceTheLastRedrawAndLogsNothing)
        {
            SceneIdentities identities;
            Testing::CountingRenderer renderer;
            Testing::NullFeed feed;
            Residency residency(renderer, SlotLayout{});
            WalkContext context;
            const PictureHost host{ .mRenderer = renderer,
                .mResidency = residency,
                .mFeed = feed,
                .mIdentities = identities,
                .mWalks = context };
            Released releasing;

            osg::ref_ptr<SceneUtil::Skeleton> skeleton = new SceneUtil::Skeleton;
            osg::ref_ptr<osg::MatrixTransform> bone = new osg::MatrixTransform;
            bone->setName("bone");
            skeleton->addChild(bone);

            // Under a node of its own, as a part stands under its shape's transform: the rig reads
            // its skin's root off the node above it.
            osg::ref_ptr<osg::Group> worn = new osg::Group;
            worn->addChild(makePart());
            skeleton->addChild(worn);

            OffscreenTrace trace(host,
                ViewRequest{ .mWidth = 64,
                    .mHeight = 64,
                    .mRayMask = Shaders::MASK_EVERY_CLASS,
                    .mFraming = SceneUtil::Framing{ .mProjection = SceneUtil::Perspective{ 60.0f },
                        .mNear = 1.0f,
                        .mFar = 100.0f },
                    .mSubject = skeleton.get(),
                    .mSubjectMask = sEveryNode });
            trace.setView(
                osg::Matrixd::lookAt(osg::Vec3d(0.5, 0.5, 10.0), osg::Vec3d(0.5, 0.5, 0.0), osg::Vec3d(0.0, 1.0, 0.0)));

            osg::NodePath hit;
            EXPECT_FALSE(trace.pick(0.0f, 0.0f, hit)) << "picked before there was a picture";
            ASSERT_TRUE(trace.rebuildSubject(*stampAt(1), releasing));
            ASSERT_TRUE(trace.pick(0.0f, 0.0f, hit)) << "the part the redraw drew";

            // Put on in front of the first, so the nearest hit is the new part.
            osg::ref_ptr<osg::MatrixTransform> front = new osg::MatrixTransform(osg::Matrix::translate(0.0, 0.0, 1.0));
            const osg::ref_ptr<SceneUtil::RigGeometry> putOn = makePart();
            front->addChild(putOn);
            skeleton->addChild(front);

            testing::internal::CaptureStdout();
            const bool picked = trace.pick(0.0f, 0.0f, hit);
            EXPECT_EQ(testing::internal::GetCapturedStdout(), "");
            ASSERT_TRUE(picked);
            EXPECT_EQ(hit.back(), putOn.get()) << "the new part, posed where it stands";
        }
    }
}
