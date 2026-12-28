#include <cstddef>
#include <cstdint>
#include <semaphore>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Geometry>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/Texture2D>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/bound.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <apps/components_tests/rtx/support/worldwalk.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/nifosg/controller.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/mirror/cells/cellstreamer.hpp>
#include <components/rtx/mirror/cells/materialsahead.hpp>
#include <components/rtx/mirror/cells/worldaround.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/walk/sceneextractor.hpp>
#include <components/rtx/scene/materialtable.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/textureasks.hpp>
#include <components/rtx/scene/texturetable.hpp>

namespace Rtx::Testing
{
    namespace
    {
        using Counts = MaterialsAhead::Counts;

        /// A scene, the walk that stands it and the ring that walk collects, with no world to read: what the ring
        /// holds ahead is all that stands.
        class RtxMaterialsAheadTest : public ::testing::Test
        {
        protected:
            RtxMaterialsAheadTest() { mRoot->getOrCreateStateSet(); }

            /// As a world detached: everything held ahead given back, and the scene then empty.
            void TearDown() override
            {
                detachWorld(mExtractor, mRing);
                EXPECT_TRUE(mScene.isEmpty()) << "a world detached and still standing rows";
            }

            /// A world of no cells whose references stand under `mAbove`: nothing for the ring to read, and what the
            /// models told are read under.
            WorldAround around() const
            {
                WorldAround around;
                around.mWorld.mAbove = mAbove;
                return around;
            }

            /// Tells the ring of the world under `root`'s state set, as every walk from here on does.
            void follow(const osg::Group& root)
            {
                mAbove = root.getStateSet();
                mRing.follow(around());
            }

            MaterialsAhead& ahead() { return mRing.getAhead(); }

            ExtractionStats walk()
            {
                mScene.clearPlacement();
                mRing.follow(around());
                const ExtractionStats stats = walkWorld(mExtractor, *mRoot, WalkTold{ .mFrame = mFrame++ }, mRing);
                // As a frame sweeps what its walk did not reach.
                mExtractor.retire();
                mScene.placements().advance();
                return stats;
            }

            /// A model of one quad wearing the texture `file`.
            static osg::ref_ptr<osg::Group> modelOf(const std::string& file)
            {
                osg::ref_ptr<osg::Group> model = new osg::Group;
                paint(*model->getOrCreateStateSet(), file);
                model->addChild(makeQuad());
                return model;
            }

            /// The one live texture row's tier, the table holding one.
            HoldTier textureTier() const
            {
                const TextureTable& textures = mScene.textures();
                HoldTier tier = HoldTier::Unheld;
                std::uint32_t live = 0;
                for (std::uint32_t at = 0; at < textures.getRows().size(); ++at)
                    if (textures.isLive(TextureIndex(at)))
                    {
                        tier = textures.getTier(TextureIndex(at));
                        ++live;
                    }
                EXPECT_EQ(live, 1u);
                return tier;
            }

            static constexpr SceneRoom sRoom{ .mPlacements = 1u << 8,
                .mMeshes = 1u << 8,
                .mDeformers = 1u << 6,
                .mMaterials = 1u << 11,
                .mTextures = 1u << 11,
                .mLayers = 1u << 11,
                .mMasks = 1u << 12,
                .mRigRuns = 1u << 8,
                .mInfluences = 1u << 8,
                .mOffsets = 1u << 8,
                .mPoseWords = 1u << 8,
                .mBindVertices = 1u << 8 };

            osg::ref_ptr<osg::Group> mRoot = new osg::Group;
            const osg::StateSet* mAbove = nullptr;
            WalkContext mContext{};
            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities, sRoom };
            SceneExtractor mExtractor{ mScene, mContext, sWorldExtractorRoom, HoldTier::Shown };
            CellStreamer mRing{ mExtractor };
            std::size_t mFrame = 1;
        };

        /// **A model told is held hidden ahead of the walk that meets it, and the walk reads nothing of it again**: a
        /// model of two quads under one chain of state sets and a third under its own, each chain a texture. Told
        /// before a world is followed, nothing is read. Told after, it waits for the frame; the walk adopts it, two
        /// materials for three drawables, each held `Hidden`, and its textures with them. The clone the game then
        /// stands under the root wears those two rows, the walk adding none, and its textures rise to the walk's
        /// tier and fall back as the clone goes. Told again while held, it is read no second time, and a reader made
        /// again for another worldspace, as behind a door, lets go of none of it.
        TEST_F(RtxMaterialsAheadTest, aModelToldIsHeldHiddenAheadOfTheWalkThatMeetsIt)
        {
            // Two 64-square textures: one a coordinate unit, they are read six levels past their footprint's step.
            osg::ref_ptr<osg::Group> model = new osg::Group;
            paint(*model->getOrCreateStateSet(), *makeImage("textures/crate.dds", 64, 64));
            model->addChild(makeQuad(0.0f));
            model->addChild(makeQuad(1.0f));
            osg::ref_ptr<osg::Geometry> lid = makeQuad(2.0f);
            paint(*lid->getOrCreateStateSet(), *makeImage("textures/lid.dds", 64, 64));
            model->addChild(lid);

            ahead().read(*model);
            EXPECT_EQ(ahead().count(), Counts{}) << "read with no world to read it under";

            follow(*mRoot);
            ahead().read(*model);
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsWaiting = 1 }));
            ahead().read(*model);
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsWaiting = 1 })) << "read a second time while it waits";
            EXPECT_TRUE(mScene.isEmpty()) << "adopted outside a walk";

            const ExtractionStats adopted = walk();
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1, .mMaterialsHeld = 2 }));
            EXPECT_EQ(adopted.mMaterialsAdded, 2u);
            EXPECT_EQ(model->referenceCount(), 2) << "held once, and what was read of it given back";
            std::uint32_t hidden = 0;
            for (std::uint32_t at = 0; at < mScene.materials().getRows().size(); ++at)
                if (mScene.materials().isLive(MaterialIndex(at)))
                    hidden += mScene.materials().getTier(MaterialIndex(at)) == HoldTier::Hidden ? 1 : 0;
            EXPECT_EQ(hidden, 2u);
            std::uint32_t textures = 0;
            for (std::uint32_t at = 0; at < mScene.textures().getRows().size(); ++at)
                if (mScene.textures().isLive(TextureIndex(at)))
                {
                    EXPECT_EQ(mScene.textures().getTier(TextureIndex(at)), HoldTier::Hidden);
                    EXPECT_EQ(mScene.textures().getWant(TextureIndex(at)), sTextureLevels - 1)
                        << "asked at the coarsest footprint, which its floor answers";
                    ++textures;
                }
            EXPECT_EQ(textures, 2u);

            ahead().read(*model);
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1, .mMaterialsHeld = 2 })) << "read a second time";

            WorldAround room = around();
            room.mWorld.mWorldspace = ESM::Cell::sDefaultWorldspaceId;
            mRing.follow(room);
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1, .mMaterialsHeld = 2 }))
                << "a reader made again let go of what no reader lent";

            // The game's clone, wearing the template's own state sets.
            osg::ref_ptr<osg::MatrixTransform> clone = new osg::MatrixTransform;
            clone->addChild(model);
            mRoot->addChild(clone);
            const ExtractionStats met = walk();
            EXPECT_EQ(met.mMaterialsAdded, 0u) << "the walk read again a surface held ahead";
            EXPECT_EQ(met.mInstances, 3u);
            for (std::uint32_t at = 0; at < mScene.textures().getRows().size(); ++at)
                if (mScene.textures().isLive(TextureIndex(at)))
                {
                    EXPECT_EQ(mScene.textures().getTier(TextureIndex(at)), HoldTier::Shown);
                    EXPECT_EQ(mScene.textures().getWant(TextureIndex(at)), 0u) << "what the walk places asks the rest";
                }

            mRoot->removeChild(clone);
            walk();
            for (std::uint32_t at = 0; at < mScene.textures().getRows().size(); ++at)
                if (mScene.textures().isLive(TextureIndex(at)))
                    EXPECT_EQ(mScene.textures().getTier(TextureIndex(at)), HoldTier::Hidden);
        }

        /// **A model told holds its flipbook's every frame, though nothing turns it**: a quad whose map a
        /// `NifOsg::FlipController` turns through four frames, none of them the texture the model names at rest,
        /// which was all a model told asked ahead: the frames were read as the cell stood, a walk across a cell's
        /// edge reading a set of them in one frame. Told and adopted, the rest texture is slot 4 behind the frames,
        /// each held `Hidden` and asked at its floor, through the diffuse's unit. The clone the game stands is the
        /// walk's to key, a controller on its chain: a second material, whose frames are those four slots, standing.
        TEST_F(RtxMaterialsAheadTest, aModelToldHoldsItsFlipbooksEveryFrame)
        {
            std::vector<osg::ref_ptr<osg::Texture2D>> frames;
            frames.reserve(4);
            for (std::uint32_t at = 0; at < 4; ++at)
                frames.push_back(new osg::Texture2D(makeImage("textures/water" + std::to_string(at) + ".dds", 64, 64)));

            osg::ref_ptr<osg::Group> model = new osg::Group;
            paint(*model->getOrCreateStateSet(), *makeImage("textures/water_rest.dds", 64, 64));
            model->addUpdateCallback(new NifOsg::FlipController(0, 1.0f, frames));
            model->addChild(makeQuad());

            follow(*mRoot);
            ahead().read(*model);
            const ExtractionStats adopted = walk();
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1, .mMaterialsHeld = 1 }));
            EXPECT_EQ(adopted.mMaterialsAdded, 1u);

            const TextureTable& textures = mScene.textures();
            ASSERT_EQ(textures.getRows().size(), 5u);
            for (std::uint32_t at = 0; at < 5; ++at)
            {
                EXPECT_EQ(textures.getTier(TextureIndex(at)), HoldTier::Hidden) << "slot " << at;
                EXPECT_EQ(textures.getWant(TextureIndex(at)), sTextureLevels - 1) << "slot " << at;
            }
            EXPECT_EQ(mScene.materials().getRows()[MaterialIndex(0)].mDiffuse, TextureIndex(4));
            const std::span<const MaterialFrame> held = mScene.materials().getFrames(MaterialIndex(0));
            ASSERT_EQ(held.size(), 4u);
            for (std::uint32_t at = 0; at < 4; ++at)
                EXPECT_EQ(held[at], (MaterialFrame{ .mTexture = TextureIndex(at), .mUnit = std::uint8_t{ 0 } }))
                    << "frame " << at;

            osg::ref_ptr<osg::MatrixTransform> clone = new osg::MatrixTransform;
            clone->addChild(model);
            mRoot->addChild(clone);
            const ExtractionStats met = walk();
            EXPECT_EQ(met.mMaterialsAdded, 1u);
            EXPECT_EQ(textures.getRows().size(), 5u) << "a frame was read anew by the walk that met its model";
            EXPECT_EQ(textures.getLiveCount(), 5u);
            const std::span<const MaterialFrame> turned = mScene.materials().getFrames(MaterialIndex(1));
            ASSERT_EQ(turned.size(), 4u);
            for (std::uint32_t at = 0; at < 4; ++at)
            {
                EXPECT_EQ(turned[at].mTexture, TextureIndex(at)) << "frame " << at;
                EXPECT_EQ(textures.getTier(TextureIndex(at)), HoldTier::Shown) << "frame " << at;
            }

            mRoot->removeChild(clone);
            walk();
        }

        /// **A walk adopts thirty-two materials, and the models held are a thousand and twenty-four at the most, the
        /// one told longest ago let go of first**: forty models of a material each, told, are thirty-two held after
        /// one walk and all forty after two. With 1024 held, the first told again and three more told, the three let
        /// go are the second, third and fourth told: the first, told again, is known still, and the three are read
        /// anew from the walk that let go of them on, with no walk between.
        TEST_F(RtxMaterialsAheadTest, theModelsHeldAreBoundedAndTheOneToldLongestAgoGoesFirst)
        {
            follow(*mRoot);
            std::vector<osg::ref_ptr<osg::Group>> models;
            models.reserve(MaterialsAhead::sModelsMost + 3);
            for (std::size_t at = 0; at < MaterialsAhead::sModelsMost + 3; ++at)
                models.push_back(modelOf("textures/one.dds"));

            for (std::size_t at = 0; at < 40; ++at)
                ahead().read(*models[at]);
            walk();
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 32, .mMaterialsHeld = 32, .mModelsWaiting = 8 }));
            walk();
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 40, .mMaterialsHeld = 40 }));

            for (std::size_t at = 40; at < MaterialsAhead::sModelsMost; ++at)
            {
                ahead().read(*models[at]);
                if (at % 32 == 31)
                    walk();
            }
            walk();
            ASSERT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1024, .mMaterialsHeld = 1024 }));
            EXPECT_EQ(textureTier(), HoldTier::Hidden);

            ahead().read(*models[0]);
            for (std::size_t at = MaterialsAhead::sModelsMost; at < models.size(); ++at)
                ahead().read(*models[at]);
            walk();
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1024, .mMaterialsHeld = 1024 }));

            ahead().read(*models[0]);
            EXPECT_EQ(ahead().count().mModelsWaiting, 0u) << "the model told again was let go of";
            ahead().read(*models[4]);
            EXPECT_EQ(ahead().count().mModelsWaiting, 0u) << "the fifth told was let go of";
            for (const std::size_t gone : { 1u, 2u, 3u })
                ahead().read(*models[gone]);
            EXPECT_EQ(ahead().count().mModelsWaiting, 3u) << "the three told longest ago, read anew";
            walk();
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1024, .mMaterialsHeld = 1024 }));
        }

        /// **A read in flight holds no walk up, and one the world moved on under holds nothing**: the preload worker is
        /// held inside a model while the frame walks and adopts another told before it. Let go under the same world,
        /// the model waits and the next walk adopts it. Held again inside a second while the world moves to another
        /// state above, what it read is keyed under a state that is gone, and none of it waits.
        TEST_F(RtxMaterialsAheadTest, aReadInFlightHoldsNoWalkUpAndIsDroppedWhereTheWorldMovedOn)
        {
            struct HeldModel final : osg::Group
            {
                void accept(osg::NodeVisitor& visitor) override
                {
                    mEntered.release();
                    EXPECT_TRUE(mLetGo.try_acquire_for(sHandOverPatience)) << "the read was never let go";
                    osg::Group::accept(visitor);
                }
                std::binary_semaphore mEntered{ 0 };
                std::binary_semaphore mLetGo{ 0 };
            };
            const auto heldModel = [] {
                osg::ref_ptr<HeldModel> model = new HeldModel;
                paint(*model->getOrCreateStateSet(), "textures/held.dds");
                model->addChild(makeQuad());
                return model;
            };

            follow(*mRoot);
            const osg::ref_ptr<osg::Group> before = modelOf("textures/one.dds");
            const osg::ref_ptr<HeldModel> stays = heldModel();
            ahead().read(*before);
            {
                const std::jthread worker([&] { ahead().read(*stays); });
                ASSERT_TRUE(stays->mEntered.try_acquire_for(sHandOverPatience)) << "the worker never read";
                walk();
                EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1, .mMaterialsHeld = 1 }));
                stays->mLetGo.release();
            }
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1, .mMaterialsHeld = 1, .mModelsWaiting = 1 }));
            walk();
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsHeld = 2, .mMaterialsHeld = 2 }));

            osg::ref_ptr<osg::Group> other = new osg::Group;
            other->getOrCreateStateSet();
            const osg::ref_ptr<HeldModel> gone = heldModel();
            {
                const std::jthread worker([&] { ahead().read(*gone); });
                ASSERT_TRUE(gone->mEntered.try_acquire_for(sHandOverPatience)) << "the worker never read";
                follow(*other);
                gone->mLetGo.release();
            }
            EXPECT_EQ(ahead().count(), Counts{}) << "read under a world that moved on";
        }

        /// **What is told past what waits is dropped and counted, a world that moves lets go of every model, and one
        /// forgotten reads nothing**: with one model held, 1025 told with no walk between are 1024 waiting and one
        /// dropped. Followed under another state above, none waits and none is held, and the walk after gives the
        /// one held's material back, while every template let go of is held until the next read drops it. A model
        /// of no drawable never waits; and with the ring's holds given back as a world detached gives them, a model
        /// told is not read.
        TEST_F(RtxMaterialsAheadTest, whatIsToldPastItsBoundIsDroppedAndAWorldThatMovesLetsGoOfEveryModel)
        {
            follow(*mRoot);
            const osg::ref_ptr<osg::Group> held = modelOf("textures/one.dds");
            ahead().read(*held);
            walk();
            ASSERT_EQ(ahead().count(), (Counts{ .mModelsHeld = 1, .mMaterialsHeld = 1 }));

            std::vector<osg::ref_ptr<osg::Group>> models;
            models.reserve(MaterialsAhead::sModelsMost + 1);
            for (std::size_t at = 0; at < MaterialsAhead::sModelsMost + 1; ++at)
            {
                models.push_back(modelOf("textures/one.dds"));
                ahead().read(*models.back());
            }
            EXPECT_EQ(ahead().count(),
                (Counts{ .mModelsHeld = 1, .mMaterialsHeld = 1, .mModelsWaiting = 1024, .mModelsDropped = 1 }));

            osg::ref_ptr<osg::Group> other = new osg::Group;
            other->getOrCreateStateSet();
            follow(*other);
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsDropped = 1 }));
            EXPECT_EQ(held->referenceCount(), 2) << "a template let go of is the next read's to drop";
            EXPECT_EQ(models.front()->referenceCount(), 2);
            EXPECT_EQ(models.back()->referenceCount(), 1) << "the one dropped was never held";
            walk();
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsDropped = 1 }));
            EXPECT_TRUE(mScene.isEmpty());
            EXPECT_EQ(held->referenceCount(), 2) << "dropped by a walk";

            osg::ref_ptr<osg::Group> bare = new osg::Group;
            ahead().read(*bare);
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsDropped = 1 })) << "a model of no drawable waits";
            EXPECT_EQ(held->referenceCount(), 1);
            EXPECT_EQ(models.front()->referenceCount(), 1);

            mRing.releaseHolds();
            ahead().read(*held);
            EXPECT_EQ(ahead().count(), (Counts{ .mModelsDropped = 1 })) << "read with its world forgotten";
        }
    }
}
