#pragma once

#include <algorithm>
#include <cassert>
#include <concepts>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <apps/openmw/mwworld/ptr.hpp>
#include <components/misc/worldposition.hpp>
#include <components/sceneutil/stableidentity.hpp>

#include "sceneframe.hpp"
#include "simulationfacts.hpp"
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

namespace MWRender
{
    class FogManager;
    class Precipitation;

    /// What a frame's description reads off the objects upstream's `RenderingManager` owns and off the
    /// simulation, handed over at the moment the frame is described rather than kept: the objects are made in
    /// that class's constructor body and the terrain changes with the worldspace.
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

        SimulationFacts mSimulation;
    };

    /// What the game decides about a frame beyond what upstream's objects already hold, and the
    /// frame itself. Every fact this fork added beside `RenderingManager` lives here, so that class
    /// keeps one member for them and `renderingmanager.cpp` reads as upstream's with the seam edits.
    /// **It reads the simulation through what it is handed alone** (`SimulationFacts`), never the game's
    /// environment, so a frame is described with no world stood.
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

        /// Describes this frame off `sources` and the facts kept here, where the player stands, and keeps it until
        /// the next. `wades` answers whether an actor the wakes keep wades: asked here, on the main thread and before
        /// any renderer draws, so none asks the world who wades while the scripts' worker runs.
        template <std::predicate<const MWWorld::ConstPtr&> Wades>
        const SceneFrame& describe(const FrameSources& sources, Wades wades)
        {
            return describeWith(sources, mWakes.decide(mWater, !mPaused, wades));
        }

        /// The world as it stands in `destination`, still and carrying no jump, for a wait under the loading screen
        /// (`Renderer::standWhole`): the place is the cell's the change arrived in and never the player's, so the
        /// wait stands the cells of where it goes however its caller has moved the scene. The step and the jumps
        /// stay for the next `describe`, whose frame is drawn.
        const SceneFrame& describeStill(const FrameSources& sources, const FramePlace& destination);

        /// The frame `describe` last made. Asserts that it has.
        const SceneFrame& get() const;

        /// What rings the water: the game's own list, told of every actor that may wade and every strike, and
        /// decided into the frame `describe` makes.
        WaterWakes& getWakes() { return mWakes; }

    private:
        /// `describe`, with the rings its wakes decided.
        const SceneFrame& describeWith(const FrameSources& sources, std::span<const WaterRing> rings);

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
