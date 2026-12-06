#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Camera>
#include <osg/FrameStamp>
#include <osg/Group>
#include <osg/Matrixf>
#include <osg/Vec2d>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/fakeland.hpp>
#include <apps/openmw/mwrender/fogmanager.hpp>
#include <apps/openmw/mwrender/framedescriber.hpp>
#include <apps/openmw/mwrender/objectstorage.hpp>
#include <apps/openmw/mwrender/rtx/tracedterrain.hpp>
#include <apps/openmw/mwrender/sceneframe.hpp>
#include <apps/openmw/mwrender/simulationfacts.hpp>
#include <apps/openmw/mwrender/sky.hpp>
#include <apps/openmw/mwrender/skystate.hpp>
#include <apps/openmw/mwrender/vismask.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/misc/worldposition.hpp>
#include <components/resource/bgsmfilemanager.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/resource/niffilemanager.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/resource/sptfilemanager.hpp>
#include <components/rtx/mirror/cells/predictedbands.hpp>
#include <components/sceneutil/lightmanager.hpp>
#include <components/sceneutil/stableidentity.hpp>
#include <components/vfs/manager.hpp>

#include "shore.hpp"

namespace MWRender
{
    namespace
    {
        /// **A cell's place, as a frame and a wait under the loading screen describe it alike**: outdoors with no room,
        /// a room under a sky with none either, and a room with its record's light and fog. A wait describes the cell
        /// its change arrived in by this, so it stands that cell's world whatever cell the scene still names (a first
        /// load went outdoors described as the room of no cell at all, and stood its cells a frame at a time).
        TEST(FrameDescriberTest, aCellsPlaceIsItsKindWithARoomsFactsOffItsRecord)
        {
            const ESM::Cell::AMBIstruct mood{
                .mAmbient = 0x102030, .mSunlight = 0x405060, .mFog = 0x708090, .mFogDensity = 0.75f
            };
            struct Case
            {
                std::string_view mName;
                std::int32_t mFlags;
                Location mLocation;
                bool mRoom;
            };
            constexpr std::array cases{
                Case{ "exterior", 0, Location::Exterior, false },
                Case{ "quasi-exterior", ESM::Cell::Interior | ESM::Cell::QuasiEx, Location::QuasiExterior, false },
                Case{ "interior", ESM::Cell::Interior, Location::Interior, true },
            };
            for (const Case& expected : cases)
            {
                SCOPED_TRACE(expected.mName);
                ESM::Cell record;
                record.mData.mFlags = expected.mFlags;
                record.mAmbi = mood;
                const FramePlace place = placeOf(MWWorld::Cell(record));
                EXPECT_EQ(place.mLocation, expected.mLocation);
                ASSERT_EQ(place.mRoom.has_value(), expected.mRoom);
                if (!expected.mRoom)
                    continue;
                EXPECT_EQ(place.mRoom->mAmbient, mood.mAmbient);
                EXPECT_EQ(place.mRoom->mSunlight, mood.mSunlight);
                EXPECT_EQ(place.mRoom->mFog, mood.mFog);
                EXPECT_EQ(place.mRoom->mFogDensity, mood.mFogDensity);
            }
        }

        /// A ring that stands no ground past the loaded cells.
        struct NoDistance final : StandingGround
        {
            bool standsGround(const osg::Vec2i&) const override { return false; }
            const Rtx::HeldCell* heldCellAt(const osg::Vec2i&) const override { return nullptr; }
            Rtx::PredictedBands& getPredictedBands() const override { return mBands; }

            mutable Rtx::PredictedBands mBands;
        };

        /// What `RenderingManager` owns of a frame's sources, with no world stood and no environment: a describer
        /// that reached for either would end the test.
        struct Owned
        {
            VFS::Manager mVfs;
            Resource::CacheBudget mBudget{ Resource::CacheBudget::sUnbounded };
            Resource::ImageManager mImages{ &mVfs, mBudget };
            Resource::NifFileManager mNifs{ &mVfs, mBudget, nullptr };
            Resource::BgsmFileManager mMaterials{ &mVfs, 0 };
            Resource::SptFileManager mTrees{ &mVfs, 0 };
            Resource::SceneManager mScenes{ &mVfs, &mImages, &mNifs, &mMaterials, &mTrees, mBudget };

            osg::ref_ptr<osg::Group> mScene = new osg::Group;
            osg::FrameStamp mWhen;
            SceneUtil::Light mSun;
            FogManager mFog;
            osg::ref_ptr<osg::Group> mSkyRoot = new osg::Group;
            osg::ref_ptr<osg::Camera> mCamera = new osg::Camera;
            Precipitation mPrecipitation{ mSkyRoot, mCamera, &mScenes };
            Rtx::Testing::FakeLand mLand;
            NoDistance mNoDistance;
            osg::ref_ptr<osg::Group> mGroundRoot = new osg::Group;
            TracedTerrain mTerrain{ *mGroundRoot, *mGroundRoot, mLand, mScenes, mNoDistance, Mask_Terrain,
                ESM::Cell::sDefaultWorldspaceId };
            ObjectStorage mObjects;
            SkyState mSky;
            SkyState mOtherSky;
            EyeState mEye;

            FrameSources sources(const SimulationFacts& simulation, const Misc::WorldPosition& eye)
            {
                return FrameSources{
                    .mScene = *mScene,
                    .mWhen = mWhen,
                    .mSun = mSun,
                    .mAmbientBeforeNightEye = osg::Vec4f(0.125f, 0.25f, 0.5f, 1.0f),
                    .mFog = mFog,
                    .mEyePosition = eye,
                    .mPrecipitation = mPrecipitation,
                    .mTerrain = mTerrain,
                    .mObjectStorage = mObjects,
                    .mEye = mEye,
                    .mSimulation = simulation,
                };
            }

            /// The simulation outdoors at noon, in clear weather with none coming.
            SimulationFacts noon() const
            {
                return SimulationFacts{
                    .mPlayerPlace = FramePlace{ .mLocation = Location::Exterior, .mRoom = std::nullopt },
                    .mPlayerPosition = osg::Vec3f(1.0f, 2.0f, 3.0f),
                    .mGameHour = 12.0f,
                    .mNightDayMode = std::nullopt,
                    .mGameTime = 4096.5,
                    .mTimeScale = 30.0f,
                    .mWeatherId = 0,
                    .mNextWeatherId = std::nullopt,
                    .mWeatherTransition = 0.0f,
                    .mWindSpeed = 0.25f,
                    .mSky = mSky,
                };
            }
        };

        const auto sNobodyWades = [](const MWWorld::ConstPtr&) { return false; };

        /// **A frame is what the describer is handed and what it was told, with nothing reached for**: the
        /// simulation's ten facts as `SimulationFacts` states them, the sky's own record by address, the place the
        /// player stands in, the sun's light and the ambient with the Night-Eye's lift as their difference
        /// (0.5 − 0.125, 0.5 − 0.25, 0.5 − 0.5), the three toggles, the eye under the projection told, and the water
        /// with whether the eye is under it: at 90 under water at 100, and at 110 over it. **Each fact is the
        /// frame's own**: a second frame handed every one changed carries every one changed.
        TEST(FrameDescriberTest, aFrameIsWhatItIsHandedAndWhatItWasTold)
        {
            Owned owned;
            owned.mSun.setPosition(osg::Vec4f(0.0f, 0.6f, 0.8f, 0.0f));
            owned.mSun.setDiffuse(osg::Vec4f(1.0f, 0.75f, 0.5f, 1.0f));
            owned.mSun.setAmbient(osg::Vec4f(0.5f, 0.5f, 0.5f, 1.0f));
            owned.mFog.configure(7000.0f, 0.5f, 0.25f, 1.0f, 0.0f, osg::Vec4f(0.25f, 0.5f, 0.75f, 1.0f));

            FrameDescriber describer;
            describer.getWater() = WaterState{ .mHeight = 100.0f, .mEnabled = true, .mToggled = true };
            describer.setSunVisibility(0.75f);
            describer.setSkyShown(true);
            describer.setMoonRed(true);
            const osg::Matrixf projection = osg::Matrixf::perspective(60.0, 2.0, 2.0, 7000.0);
            describer.setProjection(projection, osg::Vec2f(0.125f, -0.25f));

            owned.mEye.mNearClip = 2.0f;
            owned.mEye.mViewDistance = 7000.0f;
            const SceneFrame& noon
                = describer.describe(owned.sources(owned.noon(), Misc::WorldPosition(0.0, 0.0, 90.0)), sNobodyWades);
            EXPECT_EQ(&noon.mScene, owned.mScene.get());
            EXPECT_EQ(&noon.mWhen, &owned.mWhen);
            EXPECT_EQ(&noon.mSky, &owned.mSky);
            EXPECT_EQ(&noon.mPrecipitation, &owned.mPrecipitation);
            EXPECT_EQ(&noon.mTerrain, &owned.mTerrain);
            EXPECT_EQ(&noon.mObjectStorage, &owned.mObjects);

            const WorldState& world = noon.mWorld;
            EXPECT_EQ(world.mSunLightPosition, osg::Vec4f(0.0f, 0.6f, 0.8f, 0.0f));
            EXPECT_EQ(world.mSunColour, osg::Vec4f(1.0f, 0.75f, 0.5f, 1.0f));
            EXPECT_EQ(world.mAmbientColour, osg::Vec4f(0.5f, 0.5f, 0.5f, 1.0f));
            EXPECT_EQ(world.mAmbientBeforeNightEye, osg::Vec4f(0.125f, 0.25f, 0.5f, 1.0f));
            EXPECT_EQ(world.mNightEye, osg::Vec4f(0.375f, 0.25f, 0.0f, 0.0f));
            EXPECT_EQ(world.mSunVisibility, 0.75f);
            EXPECT_TRUE(world.mSkyShown);
            EXPECT_TRUE(world.mMoonRed);
            EXPECT_EQ(world.mLocation, Location::Exterior);
            EXPECT_FALSE(world.mRoom.has_value());
            EXPECT_EQ(world.mWater.mHeight, 100.0f);
            EXPECT_TRUE(world.mUnderwater);
            EXPECT_EQ(world.mAir.mColour, owned.mFog.getFogColor(false));
            EXPECT_EQ(world.mAir.mStart, owned.mFog.getFogStart(false));
            EXPECT_EQ(world.mAir.mEnd, owned.mFog.getFogEnd(false));
            EXPECT_EQ(world.mWaterFog.mColour, owned.mFog.getFogColor(true));
            EXPECT_EQ(world.mWaterFog.mStart, owned.mFog.getFogStart(true));
            EXPECT_EQ(world.mWaterFog.mEnd, owned.mFog.getFogEnd(true));
            EXPECT_NE(world.mAir.mStart, world.mWaterFog.mStart) << "the two bands are one";
            EXPECT_EQ(world.mPlayerPosition, osg::Vec3f(1.0f, 2.0f, 3.0f));
            EXPECT_EQ(world.mGameHour, 12.0f);
            EXPECT_FALSE(world.mNightDayMode.has_value());
            EXPECT_EQ(world.mGameTime, 4096.5);
            EXPECT_EQ(world.mTimeScale, 30.0f);
            EXPECT_EQ(world.mWeatherId, 0);
            EXPECT_FALSE(world.mNextWeatherId.has_value());
            EXPECT_EQ(world.mWeatherTransition, 0.0f);
            EXPECT_EQ(world.mWindSpeed, 0.25f);

            EXPECT_EQ(noon.mEye.mNearClip, 2.0f);
            EXPECT_EQ(noon.mEye.mViewDistance, 7000.0f);
            EXPECT_EQ(noon.mEye.mProjectionMatrix, projection);
            EXPECT_EQ(noon.mEye.mProjectionShift, osg::Vec2f(0.125f, -0.25f));
            EXPECT_EQ(&describer.get(), &noon);
            describer.frameDrawn();

            const ESM::Cell::AMBIstruct mood{
                .mAmbient = 0x102030, .mSunlight = 0x405060, .mFog = 0x708090, .mFogDensity = 0.75f
            };
            const SimulationFacts dusk{
                .mPlayerPlace = FramePlace{ .mLocation = Location::Interior, .mRoom = mood },
                .mPlayerPosition = osg::Vec3f(-4.0f, 5.0f, 6.0f),
                .mGameHour = 19.5f,
                .mNightDayMode = 2u,
                .mGameTime = 8192.25,
                .mTimeScale = 10.0f,
                .mWeatherId = 4,
                .mNextWeatherId = 7,
                .mWeatherTransition = 0.375f,
                .mWindSpeed = 0.5f,
                .mSky = owned.mOtherSky,
            };
            const SceneFrame& indoors
                = describer.describe(owned.sources(dusk, Misc::WorldPosition(0.0, 0.0, 110.0)), sNobodyWades);
            EXPECT_EQ(&indoors.mSky, &owned.mOtherSky);
            EXPECT_EQ(indoors.mWorld.mLocation, Location::Interior);
            ASSERT_TRUE(indoors.mWorld.mRoom.has_value());
            EXPECT_EQ(indoors.mWorld.mRoom->mAmbient, mood.mAmbient);
            EXPECT_FALSE(indoors.mWorld.mUnderwater);
            EXPECT_EQ(indoors.mWorld.mPlayerPosition, osg::Vec3f(-4.0f, 5.0f, 6.0f));
            EXPECT_EQ(indoors.mWorld.mGameHour, 19.5f);
            EXPECT_EQ(indoors.mWorld.mNightDayMode, std::optional<std::uint32_t>(2u));
            EXPECT_EQ(indoors.mWorld.mGameTime, 8192.25);
            EXPECT_EQ(indoors.mWorld.mTimeScale, 10.0f);
            EXPECT_EQ(indoors.mWorld.mWeatherId, 4);
            EXPECT_EQ(indoors.mWorld.mNextWeatherId, std::optional<std::int32_t>(7));
            EXPECT_EQ(indoors.mWorld.mWeatherTransition, 0.375f);
            EXPECT_EQ(indoors.mWorld.mWindSpeed, 0.5f);
        }

        /// **A step is one frame's, the jumps go with the frame that carried them, and a wait takes neither.** The
        /// step told is the next frame's and no other's: the frame after stands still, as a main menu's does, which
        /// no update steps. Jumps noted as 30, 10, 30, 20 are carried ascending and each once, and let go of when
        /// the frame is drawn. A strike rings the stepped frame and an actor that wades rings it too, where `wades`
        /// answers for it. **A wait under the loading screen stands in its destination and not where the player
        /// does**, still, with no jump and no ring, and leaves the step and the jumps for the frame drawn after it.
        TEST(FrameDescriberTest, aStepIsOneFramesAndAWaitTakesNeitherItNorTheJumps)
        {
            Owned owned;
            const SimulationFacts facts = owned.noon();
            const FrameSources sources = owned.sources(facts, Misc::WorldPosition(0.0, 0.0, 200.0));

            FrameDescriber describer;
            describer.getWater() = WaterState{ .mHeight = 100.0f, .mEnabled = true, .mToggled = true };

            const std::array jumpers{ osg::ref_ptr(new osg::Group), osg::ref_ptr(new osg::Group),
                osg::ref_ptr(new osg::Group) };
            constexpr std::array<std::uint64_t, 3> ids{ 30, 10, 20 };
            for (std::size_t jumper = 0; jumper < jumpers.size(); ++jumper)
                SceneUtil::StableIdentity::stamp(*jumpers[jumper], ids[jumper]);
            for (const std::size_t jumper : { 0u, 1u, 0u, 2u })
                describer.noteJumped(*jumpers[jumper]);

            Shore shore;
            MWWorld::LiveCellRef<ESM::NPC> wader = shore.standing(Misc::WorldPosition(8.0, 9.0, 90.0));
            MWWorld::LiveCellRef<ESM::NPC> dry = shore.standing(Misc::WorldPosition(4.0, 5.0, 300.0));
            const MWWorld::Ptr wading(&wader, &*shore.mNear);
            describer.getWakes().add(wading);
            describer.getWakes().add(MWWorld::Ptr(&dry, &*shore.mNear));
            describer.getWakes().strike(Misc::WorldPosition(10.0, -5.0, 100.0));
            const auto wades = [&](const MWWorld::ConstPtr& actor) { return actor == wading; };

            describer.setStep(0.25f, false);

            const ESM::Cell::AMBIstruct mood{
                .mAmbient = 0x102030, .mSunlight = 0x405060, .mFog = 0x708090, .mFogDensity = 0.75f
            };
            const SceneFrame& waited
                = describer.describeStill(sources, FramePlace{ .mLocation = Location::Interior, .mRoom = mood });
            EXPECT_EQ(waited.mWorld.mLocation, Location::Interior) << "a wait stood where the player does";
            ASSERT_TRUE(waited.mWorld.mRoom.has_value());
            EXPECT_EQ(waited.mWorld.mRoom->mFog, mood.mFog);
            EXPECT_EQ(waited.mDeltaTime, 0.0f);
            EXPECT_TRUE(waited.mPaused);
            EXPECT_TRUE(waited.mJumped.empty());
            EXPECT_TRUE(waited.mRings.empty());

            const SceneFrame& stepped = describer.describe(sources, wades);
            EXPECT_EQ(stepped.mWorld.mLocation, Location::Exterior);
            EXPECT_EQ(stepped.mDeltaTime, 0.25f);
            EXPECT_FALSE(stepped.mPaused);
            EXPECT_EQ(std::vector(stepped.mJumped.begin(), stepped.mJumped.end()),
                (std::vector<std::uint64_t>{ 10, 20, 30 }));
            EXPECT_EQ(std::vector(stepped.mRings.begin(), stepped.mRings.end()),
                (std::vector{ WaterRing{ .mAt = osg::Vec2d(8.0, 9.0), .mSize = 12.0f },
                    WaterRing{ .mAt = osg::Vec2d(10.0, -5.0), .mSize = 12.0f } }));

            // A jump noted or a wait described while the frame described spans the list would leave it dangling.
            Rtx::Testing::expectAssertDies(
                [&] { describer.noteJumped(*jumpers[0]); }, "a jump noted while a described frame spans the list");
            Rtx::Testing::expectAssertDies([&] { describer.describeStill(sources, FramePlace{}); },
                "a still frame described while the frame described spans the jumps");
            describer.frameDrawn();

            const SceneFrame& still = describer.describe(sources, wades);
            EXPECT_EQ(still.mDeltaTime, 0.0f) << "a step taken twice";
            EXPECT_TRUE(still.mPaused);
            EXPECT_TRUE(still.mJumped.empty());
            EXPECT_TRUE(still.mRings.empty()) << "a frame the simulation stood still on rang the water";
        }
    }
}
