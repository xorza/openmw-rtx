#include "gameclock.hpp"

#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <string>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwworld/datetimemanager.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/globals.hpp>
#include <apps/openmw/mwworld/timestamp.hpp>
#include <apps/rtxtool/model/clockturn.hpp>
#include <apps/rtxtool/model/hourdescription.hpp>
#include <apps/rtxtool/window/clockkeys.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadglob.hpp>

namespace RtxTool {
namespace {
MWWorld::DateTimeManager& timeOfTheWorld() {
    return *MWBase::Environment::get().getWorld()->getTimeManager();
}
} // namespace

GameClock::GameClock(const float ownScale, const std::int32_t firstDay)
    : mOwnScale(ownScale)
    , mFirstDay(firstDay)
    , mResumed(ownScale) {}

Result<GameClock, std::string> GameClock::ofTheWorld() {
    const float scale = timeOfTheWorld().getGameTimeScale();
    if (!(scale > 0.0f)) {
        return Err{ std::format(
            "the world's timescale is {}, and a stopped clock has no speed of its own to cross a sky or run a film's "
            "clock at",
            scale
        ) };
    }

    const ESM::Global* const daysPassed = MWBase::Environment::get().getESMStore()->get<ESM::Global>().find(
        ESM::RefId::stringRefId(MWWorld::Globals::sDaysPassed.getValue())
    );
    return GameClock(scale, daysPassed->mValue.getInteger());
}

float GameClock::getScale() const {
    return timeOfTheWorld().getGameTimeScale();
}

double GameClock::getHours() const {
    return timeOfTheWorld().getGameTime() / 3600.0;
}

std::int32_t GameClock::getDay() const {
    return timeOfTheWorld().getTimeStamp().getDay() - mFirstDay;
}

void GameClock::stand(const std::optional<std::int32_t> day, const std::optional<float> hour) {
    if (!day.has_value() && !hour.has_value()) {
        return;
    }

    const double stands = getHours();
    const double midnight = std::floor(stands / 24.0) * 24.0;
    const double dayBegins = day.has_value() ? (mFirstDay + *day) * 24.0 : midnight;
    const double hourOfDay = hour.has_value() ? *hour : stands - midnight;
    timeOfTheWorld().setGameTime((dayBegins + hourOfDay) * 3600.0);
}

void GameClock::setScale(const float scale) {
    timeOfTheWorld().setGameTimeScale(scale);
}

std::optional<std::string> GameClock::turn(const ClockPress& press, const float seconds) {
    std::optional<std::string> said;

    const bool runs = getScale() > 0.0f;
    if (runs) {
        mResumed = getScale();
    }
    if (press.mPause) {
        setScale(runs ? 0.0f : mResumed);
        said = runs ? "clock paused" : std::format("clock running, ×{:g}", mResumed / mOwnScale);
    }
    if (press.mSpeedSteps != 0) {
        mResumed = steppedScale(mOwnScale, mResumed, press.mSpeedSteps);
        setScale(mResumed);
        said = std::format("clock ×{:g}", mResumed / mOwnScale);
    }

    if (press.mRuns != 0 || press.mDays != 0) {
        const double began = mFirstDay * 24.0;
        const double on = press.mRuns * sHeldHoursPerSecond * static_cast<double>(seconds);
        timeOfTheWorld().setGameTime((began + turnedHours(getHours() - began, on, press.mDays)) * 3600.0);
    }
    if (press.mLetGo || press.mDays != 0) {
        said = describe();
    }

    return said;
}

std::string GameClock::describe() const {
    const MWWorld::DateTimeManager& time = timeOfTheWorld();
    return std::format(
        "day {}, {} {}, {}", getDay(), time.getEpochTimeStamp().mDay, time.getMonthName(),
        describeHour(time.getTimeStamp().getHour())
    );
}
} // namespace RtxTool
