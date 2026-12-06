#pragma once

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <components/misc/worldposition.hpp>
#include <components/sceneutil/stableidentity.hpp>

#include "sceneframe.hpp"
#include "waterwakes.hpp"

namespace osg
{
    class FrameStamp;
    class Node;
}

namespace SceneUtil
{
    class Light;
}

namespace Terrain
{
    class ObjectStorage;
    class World;
}

namespace MWWorld
{
    class Cell;
    class CellStore;
}

namespace MWRender
{
    /// Where a frame stands: outdoors, a room under a sky or a room, with a room's facts off its record.
    struct FramePlace
    {
        Location mLocation = Location::Interior;
        std::optional<ESM::Cell::AMBIstruct> mRoom;
    };

    /// A cell's place: outdoors, a room under a sky, or a room, with a room's facts off its record. The ray tracer
    /// lights a room from the record alone.
    FramePlace placeOf(const MWWorld::Cell& cell);

    class FogManager;
    class Precipitation;

    /// What a frame's description reads off the objects upstream's `RenderingManager` owns, handed
    /// over at the moment the frame is described rather than kept: they are made in that class's
    /// constructor body and the terrain changes with the worldspace.
    struct FrameSources
    {
        osg::Node& mScene;
        const osg::FrameStamp& mWhen;

        /// The sun light as the four setters left it: the one copy of what they wrote.
        const SceneUtil::Light& mSun;

        /// The ambient before `updateAmbient` added the Night-Eye lift, which the frame carries
        /// whole (`WorldState::mAmbientBeforeNightEye`) and says how much the lift added by.
        osg::Vec4f mAmbientBeforeNightEye;

        const FogManager& mFog;

        /// Where the eye stands, for the water's answer.
        Misc::WorldPosition mEyePosition;

        const Precipitation& mPrecipitation;
        Terrain::World& mTerrain;
        const Terrain::ObjectStorage& mObjectStorage;

        /// Everything of the eye but its projection, which is the describer's own (`setProjection`).
        EyeState mEye;
    };

    /// What the game decides about a frame beyond what upstream's objects already hold, and the
    /// frame itself. Every fact this fork added beside `RenderingManager` lives here, so that class
    /// keeps one member for them and `renderingmanager.cpp` reads as upstream's with the seam edits.
    class FrameDescriber
    {
    public:
        /// Pinned: the frame kept holds references into this describer's own records.
        FrameDescriber() = default;
        FrameDescriber(const FrameDescriber&) = delete;
        FrameDescriber& operator=(const FrameDescriber&) = delete;
        ~FrameDescriber() = default;

        WaterState& getWater() { return mWater; }
        const WaterState& getWater() const { return mWater; }

        /// `RenderingManager::setSunColour`'s third argument: the one number the light does not hold.
        void setSunVisibility(float visibility) { mSunVisibility = visibility; }

        /// What `RenderingManager::setSkyEnabled` was last told.
        void setSkyShown(bool shown) { mSkyShown = shown; }

        /// `RenderingManager::skySetMoonColour`, and off again for a new game.
        void setMoonRed(bool red) { mMoonRed = red; }

        /// What `updateProjectionMatrix` settled on: the reversed-depth form where the depth buffer
        /// is reversed, which is what a shader reads, and the script's offset it translated it by.
        void setProjection(const osg::Matrixf& projection, const osg::Vec2f& shift)
        {
            mProjection = projection;
            mProjectionShift = shift;
        }

        /// What `RenderingManager::update` was handed, for the frame that follows it and no other:
        /// `describe` takes it.
        void setStep(float deltaTime, bool paused)
        {
            mDeltaTime = deltaTime;
            mPaused = paused;
        }

        /// Says `node`, a reference's base node, was put somewhere else in one step, for the next
        /// frame described: `SceneFrame::mJumped`, by the identity the game stamped on it. Never
        /// between `describe` and `frameDrawn`, where the described frame spans the list and a
        /// growth would leave it dangling.
        void noteJumped(const osg::Node& node)
        {
            assert(!mDescribed && "a jump noted while a described frame spans the list");
            const SceneUtil::StableIdentity* const stamped = SceneUtil::StableIdentity::find(node);
            assert(stamped != nullptr && "a jump of a node the game stamped no identity on");
            const std::uint64_t id = stamped->getId();
            const auto at = std::ranges::lower_bound(mJumped, id);
            if (at == mJumped.end() || *at != id)
                mJumped.insert(at, id);
        }

        /// The described frame was drawn: lets go of the jumps it carried.
        void frameDrawn()
        {
            mJumped.clear();
            mDescribed = false;
        }

        /// Describes this frame off `sources` and the facts kept here, and keeps it until the next.
        const SceneFrame& describe(const FrameSources& sources);

        /// The world as it stands in `destination`, still and carrying no jump, for a wait under the loading screen
        /// (`Renderer::standWhole`): the place is the cell the change arrived in and never the scene's, so the wait
        /// stands the cells of where it goes however its caller has moved the scene. The step and the jumps stay for
        /// the next `describe`, whose frame is drawn.
        const SceneFrame& describeStill(const FrameSources& sources, const MWWorld::CellStore& destination);

        /// The frame `describe` last made. Asserts that it has.
        const SceneFrame& get() const;

        /// What rings the water: the game's own list, told of every actor that may wade and every strike, and
        /// decided into the frame `describe` makes.
        WaterWakes& getWakes() { return mWakes; }

    private:
        /// See `WorldState` in sceneframe.hpp.
        WorldState describeWorld(const FrameSources& sources, const FramePlace& place) const;

        /// What a frame steps by and carries: nothing for a still one.
        struct Stepped
        {
            float mDeltaTime = 0.0f;
            bool mPaused = true;
            std::span<const std::uint64_t> mJumped{};
            std::span<const WaterRing> mRings{};
        };

        /// The one statement of a frame, drawn or still: the world at `place`, the eye under this frame's
        /// projection, and what it steps by.
        const SceneFrame& make(const FrameSources& sources, const FramePlace& place, const Stepped& stepped);

        WaterState mWater;
        WaterWakes mWakes;
        float mSunVisibility = 0.f;
        bool mSkyShown = false;
        bool mMoonRed = false;
        osg::Matrixf mProjection;
        osg::Vec2f mProjectionShift;
        float mDeltaTime = 0.f;
        bool mPaused = true;

        /// Kept across frames and cleared, so a frame allocates none of it once the most jumps any
        /// frame held have been held. Ascending, each once, which the walk searches.
        std::vector<std::uint64_t> mJumped;

        /// Whether a frame `describe` made is not drawn yet, so its span of `mJumped` stands.
        bool mDescribed = false;

        /// This frame, from `describe` to the next, and the three records it refers to, declared
        /// before it; empty before the first.
        WorldState mWorld;
        EyeState mEye;
        std::optional<SceneFrame> mFrame;
    };
}
