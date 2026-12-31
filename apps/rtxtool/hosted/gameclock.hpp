#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <components/common/language/result.hpp>

namespace RtxTool {
struct ClockPress;

/// The world's clock as a run moves it: the harness's one writer of the game's time and of its pace. Reads both off the
/// world whenever it is asked, so a `timescale` typed in the console or loaded with a save is what the next key turns.
class GameClock {
public:
    /// The clock as the session found it, or why there is none to run by: a world whose timescale is not above nought
    /// has no speed of its own to cross a sky or run a film's clock at.
    static Result<GameClock, std::string> ofTheWorld();

    /// The `timescale` the session began at: the game's own day, which a sky crosses at its own pace under.
    float getOwnScale() const { return mOwnScale; }

    /// The world's `timescale` now, nought while the clock is paused.
    float getScale() const;

    /// The game time, in hours.
    double getHours() const;

    /// The day, counted from a new game's first, as `--day` is.
    std::int32_t getDay() const;

    /// The day of the game time that a new game begins on, the content's own `DaysPassed`: 16 Last Seed in Morrowind.
    std::int32_t getFirstDay() const { return mFirstDay; }

    /// Places the time at `day` and `hour`, and leaves what is not given as it stands.
    void stand(std::optional<std::int32_t> day, std::optional<float> hour);

    void setScale(float scale);

    /// Moves the clock by what `press` asks over a frame of `seconds`, and says what came of it, or nothing where no
    /// key turned anything. A held key speaks once, as it is let go.
    std::optional<std::string> turn(const ClockPress& press, float seconds);

private:
    GameClock(float ownScale, std::int32_t firstDay);

    /// `day 3, 19 Last Seed, 14:32`.
    std::string describe() const;

    float mOwnScale;
    std::int32_t mFirstDay;

    /// What a paused clock runs at again: the last scale above nought a key found.
    float mResumed;
};
} // namespace RtxTool
