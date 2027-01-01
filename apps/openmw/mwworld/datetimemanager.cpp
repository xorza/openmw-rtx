#include "datetimemanager.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/soundmanager.hpp>
#include <apps/openmw/mwbase/statemanager.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <components/esm/defs.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/l10n/manager.hpp>

#include "duration.hpp"
#include "globals.hpp"
#include "timestamp.hpp"

namespace {
// The largest game time whose days fit TimeStamp.
constexpr double maxGameHours = std::numeric_limits<std::int32_t>::max() * 24.0;

const ESM::Variant& getStartValue(const MWWorld::TimeVariable& variable) {
    return variable.mValue != nullptr ? *variable.mValue : variable.mDefault;
}

void updateVariable(const MWWorld::TimeVariable& variable, std::int32_t value) {
    if (variable.mValue != nullptr) {
        variable.mValue->setInteger(value);
    }
}

void updateVariable(const MWWorld::TimeVariable& variable, float value) {
    if (variable.mValue != nullptr) {
        variable.mValue->setFloat(value);
    }
}
} // namespace

namespace MWWorld {
TimeStamp toTimeStamp(double gameHours) {
    const double days = std::floor(gameHours / 24);
    // The hour must stay below 24 after it is rounded to float.
    return TimeStamp(
        static_cast<float>(std::min(gameHours - days * 24, maxFloatHour)), static_cast<std::int32_t>(days)
    );
}

double writeHour(double gameHours, float hour) {
    // Unlike std::max, this keeps NaN, which setGameHours then rejects.
    return std::floor(gameHours / 24) * 24 + (hour < 0 ? 0.f : hour);
}

void DateTimeManager::clear() {
    setSimulationTimeScale(1.0);
    mPaused = false;
    mPausedTags.clear();
}

void DateTimeManager::setup(Globals& globalVariables) {
    if (mDaysPerMonth.empty()) {
        throw std::runtime_error("calendar.yaml has not been read, see the errors of scripts/omw/calendardata.lua");
    }

    for (TimeVariable& variable : mVariables) {
        variable.mValue = variable.mName.empty() ? nullptr : globalVariables.search(variable.mName);
    }

    mGameHours = getStartValue(mVariables[DayCounter]).getInteger() * 24.0;
    mDayCounterShift = 0;
    mDay = getStartValue(mVariables[Day]).getInteger();
    mMonth = getStartValue(mVariables[Month]).getInteger();
    mYear = getStartValue(mVariables[Year]).getInteger();
    mGameTimeScale = getStartValue(mVariables[TimeScale]).getFloat();
    // GameHour in the variables may be 24 or more.
    setGameHours(writeHour(mGameHours, getStartValue(mVariables[Hour]).getFloat()));
    mRecordLoaded = false;
    updateVariables();
}

void DateTimeManager::setCalendar(
    std::vector<std::int32_t> daysPerMonth,
    std::array<TimeVariable, TimePartCount> variables
) {
    if (daysPerMonth.empty() || std::ranges::any_of(daysPerMonth, [](std::int32_t days) { return days < 1; })) {
        throw std::runtime_error("calendar.yaml must have at least one month, and every month at least one day");
    }

    mDaysPerMonth = std::move(daysPerMonth);
    mVariables = std::move(variables);
}

void DateTimeManager::setGameHours(double gameHours) {
    // A value that is not a number, or too large for TimeStamp, would stay in the game time for good.
    if (!std::isfinite(gameHours) || std::abs(gameHours) > maxGameHours) {
        return;
    }

    const std::int32_t days = toTimeStamp(gameHours).getDay() - getTimeStamp().getDay();
    mGameHours = gameHours;
    if (days != 0) {
        setDay(days + mDay);
    }
}

void DateTimeManager::setGameTime(double seconds) {
    assert(seconds >= 0.0);
    assert(seconds / 3600.0 <= maxGameHours);
    setGameHours(seconds / 3600.0);
    updateVariables();
}

void DateTimeManager::setDay(std::int32_t day) {
    std::int32_t month = mMonth;
    while (day < 1) {
        if (month > 0) {
            --month;
        } else {
            month = static_cast<std::int32_t>(mDaysPerMonth.size()) - 1;
            mYear--;
        }

        day += getDaysPerMonth(month);
    }

    while (true) {
        std::int32_t days = getDaysPerMonth(month);
        if (day <= days) {
            break;
        }

        if (month + 1 < static_cast<std::int32_t>(mDaysPerMonth.size())) {
            ++month;
        } else {
            month = 0;
            mYear++;
        }

        day -= days;
    }

    mDay = day;
    mMonth = month;
}

TimeStamp DateTimeManager::getTimeStamp() const {
    return toTimeStamp(mGameHours);
}

std::int32_t DateTimeManager::getDayCounter() const {
    return getTimeStamp().getDay() + mDayCounterShift;
}

void DateTimeManager::setGameTimeScale(float scale) {
    mGameTimeScale = scale;
    updateVariables();
}

ESM::EpochTimeStamp DateTimeManager::getEpochTimeStamp() const {
    ESM::EpochTimeStamp timeStamp{};
    timeStamp.mGameHour = getTimeStamp().getHour();
    timeStamp.mDay = mDay;
    timeStamp.mMonth = mMonth;
    timeStamp.mYear = mYear;
    return timeStamp;
}

void DateTimeManager::setMonth(std::int32_t month) {
    month = std::max(month, 0);

    const auto monthCount = static_cast<std::int32_t>(mDaysPerMonth.size());
    std::int32_t years = month / monthCount;
    month = month % monthCount;

    std::int32_t days = getDaysPerMonth(month);
    mDay = std::min(mDay, days);

    mMonth = month;

    if (years > 0) {
        mYear += years;
    }
}

std::int32_t DateTimeManager::getDaysPerMonth(std::int32_t month) const {
    if (month < 0 || std::cmp_greater_equal(month, mDaysPerMonth.size())) {
        throw std::runtime_error("month out of range");
    }
    return mDaysPerMonth[static_cast<std::size_t>(month)];
}

void DateTimeManager::advanceTime(double hours) {
    // A negative time scale stops at the start of the day, like a write of a negative hour.
    setGameHours(std::max(mGameHours + hours, std::floor(mGameHours / 24) * 24));
    updateVariables();
}

void DateTimeManager::updateVariables() {
    updateVariable(mVariables[Hour], getTimeStamp().getHour());
    updateVariable(mVariables[DayCounter], getDayCounter());
    updateVariable(mVariables[Day], mDay);
    updateVariable(mVariables[Month], mMonth);
    updateVariable(mVariables[Year], mYear);
    updateVariable(mVariables[TimeScale], mGameTimeScale);
}

std::string_view DateTimeManager::getMonthName(std::int32_t month) const {
    if (month == -1) {
        month = mMonth;
    }
    if (month < 0 || std::cmp_greater_equal(month, mDaysPerMonth.size())) {
        return {};
    }

    if (mMonthNames.empty()) {
        auto calendarL10n = MWBase::Environment::get().getL10nManager()->getContext("Calendar");
        mMonthNames.reserve(mDaysPerMonth.size());
        for (std::size_t i = 1; i <= mDaysPerMonth.size(); ++i) {
            mMonthNames.push_back(calendarL10n->formatMessage("month" + std::to_string(i), {}, {}));
        }
    }
    return mMonthNames[static_cast<std::size_t>(month)];
}

std::string DateTimeManager::formatTimeOfDay(float hour) const {
    const auto minutes = static_cast<std::int32_t>(hour * 60);
    const std::int32_t hour24 = minutes / 60;
    auto calendarL10n = MWBase::Environment::get().getL10nManager()->getContext("Calendar");
    const std::string period = calendarL10n->formatMessage(hour24 < 12 ? "am" : "pm", {}, {});
    return calendarL10n->formatMessage(
        "timeFormat", { "hour", "hour12", "minute", "period" },
        { hour24, (hour24 + 11) % 12 + 1, minutes % 60, L10n::toUnicode(period) }
    );
}

bool HourWatch::jumped(const double gameHours, const double step) {
    const bool jumped = mSeen.has_value() && std::abs(gameHours - *mSeen) > step + sStepPastHours;
    mSeen = gameHours;
    return jumped;
}

void DateTimeManager::variableWritten(const ESM::Variant& variable) {
    const auto written = std::ranges::find(mVariables, &variable, &TimeVariable::mValue);
    if (written == mVariables.end()) {
        return;
    }

    switch (static_cast<TimePart>(written - mVariables.begin())) {
        case Hour:
            setGameHours(writeHour(mGameHours, variable.getFloat()));
            break;
        case DayCounter:
            mDayCounterShift = variable.getInteger() - getTimeStamp().getDay();
            break;
        case Day:
            setDay(std::max(variable.getInteger(), 1));
            break;
        case Month:
            setMonth(variable.getInteger());
            break;
        case Year:
            mYear = variable.getInteger();
            break;
        case TimeScale:
            mGameTimeScale = variable.getFloat();
            break;
        case TimePartCount:
            break;
    }

    updateVariables();
}

void DateTimeManager::saveLoaded(Globals& globalVariables) {
    if (std::exchange(mRecordLoaded, false)) {
        updateVariables();
    } else {
        setup(globalVariables);
    }
}

void DateTimeManager::write(ESM::ESMWriter& writer) const {
    writer.startRecord(ESM::REC_TIME);
    writer.startSubRecord("DATA");
    writer.writeT(mGameHours);
    writer.writeT(mDayCounterShift);
    writer.writeT(mDay);
    writer.writeT(mMonth);
    writer.writeT(mYear);
    writer.writeT(mGameTimeScale);
    writer.endRecord("DATA");
    writer.endRecord(ESM::REC_TIME);
}

void DateTimeManager::readRecord(ESM::ESMReader& reader) {
    reader.getHNT("DATA", mGameHours, mDayCounterShift, mDay, mMonth, mYear, mGameTimeScale);
    mRecordLoaded = true;
}

void DateTimeManager::setSimulationTimeScale(float scale) {
    mSimulationTimeScale = std::max(0.f, scale);
    MWBase::Environment::get().getSoundManager()->setSimulationTimeScale(mSimulationTimeScale);
}

void DateTimeManager::unpause(std::string_view tag) {
    auto it = mPausedTags.find(tag);
    if (it != mPausedTags.end()) {
        mPausedTags.erase(it);
    }
}

void DateTimeManager::updateIsPaused() {
    auto stateManager = MWBase::Environment::get().getStateManager();
    auto wm = MWBase::Environment::get().getWindowManager();
    mPaused = !mPausedTags.empty() || wm->isConsoleMode() || wm->isPostProcessorHudVisible()
        || wm->isInteractiveMessageBoxActive() || stateManager->getState() == MWBase::StateManager::State_NoGame;
}
} // namespace MWWorld
