#pragma once

#include <cstdint>
#include <optional>

#include <osg/Vec3f>

#include <components/esm3/loadcell.hpp>

#include "sceneframe.hpp"

namespace MWWorld
{
    class Cell;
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

    /// What the simulation says of a frame, each as `WorldState` carries it.
    struct SimulationFacts
    {
        /// Where the player stands, which `FrameDescriber::describe` stands the frame in: a room with no facts where
        /// the player stands in no cell, as in the main menu. `describeStill` takes its destination's instead.
        FramePlace mPlayerPlace;
        osg::Vec3f mPlayerPosition;
        float mGameHour = 0.0f;

        /// Nothing where `[Game] day night switches` is off.
        std::optional<std::uint32_t> mNightDayMode;
        double mGameTime = 0.0;
        float mTimeScale = 0.0f;
        std::int32_t mWeatherId = 0;

        /// Nothing where no weather is coming, which the simulation says as -1.
        std::optional<std::int32_t> mNextWeatherId;
        float mWeatherTransition = 0.0f;
        float mWindSpeed = 0.0f;

        /// What the weather settled, which is the weather manager's and outlives the frame.
        const SkyState& mSky;
    };

    /// Reads them off the game's environment, on the main thread: the one place a frame's description reaches for
    /// it, so `FrameDescriber` describes what it is handed and its tests stand no world.
    SimulationFacts readSimulation();
}
