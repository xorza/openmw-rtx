#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <glm/vec3.hpp>

#include <components/measures/worldposition.hpp>
#include <components/sky/weather.hpp>

namespace RtxTool {
/// **What a run records of the game that a script may change at once**: read as the frame's update ends
/// (`MWRender::RtxRun::afterUpdate`) and never while the frame is drawn, when the scripts run on a thread of their
/// own. What was drawn is then what is recorded, whatever a script set meanwhile.
struct GameReading {
    /// Where the game's camera stands and which way it looks, of unit length.
    Measures::WorldPosition mEye;
    glm::dvec3 mForward{};

    float mHour = 0.0f;
    std::int32_t mDay = 0;

    /// The weather, the one crossing in where one is, and how much of it has.
    std::optional<Sky::Weather> mWeather;
    std::optional<Sky::Weather> mArriving;
    float mCrossed = 0.0f;

    /// What holds the world paused beside the stager's own hold (`Staging::describePause`), empty for nothing.
    std::string mPausedBy;

    /// Reads all of it again, into the room it has.
    void read();
};
} // namespace RtxTool
