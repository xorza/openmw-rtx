#include "datetimemanager.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/soundmanager.hpp>
#include <apps/openmw/mwbase/statemanager.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <components/l10n/manager.hpp>

#include "duration.hpp"
#include "globals.hpp"
#include "timestamp.hpp"

namespace
{
    std::int32_t getDaysPerMonth(std::int32_t month)
    {
        switch (month)
        {
            case 0:
                return 31;
            case 1:
                return 28;
            case 2:
                return 31;
            case 3:
                return 30;
            case 4:
                return 31;
            case 5:
                return 30;
            case 6:
            case 7:
                return 31;
            case 8:
                return 30;
            case 9:
                return 31;
            case 10:
                return 30;
            case 11:
                return 31;
            default:
                break;
        }

        throw std::runtime_error("month out of range");
    }
}

namespace MWWorld
{
    void DateTimeManager::setup(Globals& globalVariables)
    {
        mGameHour = globalVariables[Globals::sGameHour].getFloat();
        mDaysPassed = globalVariables[Globals::sDaysPassed].getInteger();
        mDay = globalVariables[Globals::sDay].getInteger();
        mMonth = globalVariables[Globals::sMonth].getInteger();
        mYear = globalVariables[Globals::sYear].getInteger();
        mGameTimeScale = globalVariables[Globals::sTimeScale].getFloat();
        setSimulationTimeScale(1.0);
        mPaused = false;
        mPausedTags.clear();
    }

    void DateTimeManager::setHour(double hour)
    {
        hour = std::max<double>(hour, 0);

        const Duration duration = Duration::fromHours(hour);

        mGameHour = duration.getHours();

        if (const std::int32_t days = duration.getDays(); days > 0)
            setDay(days + mDay);
    }

    void DateTimeManager::setDay(std::int32_t day)
    {
        day = std::max(day, 1);

        std::int32_t month = mMonth;
        while (true)
        {
            std::int32_t days = getDaysPerMonth(month);
            if (day <= days)
                break;

            if (month < 11)
            {
                ++month;
            }
            else
            {
                month = 0;
                mYear++;
            }

            day -= days;
        }

        mDay = day;
        mMonth = month;
    }

    TimeStamp DateTimeManager::getTimeStamp() const
    {
        return TimeStamp(mGameHour, mDaysPassed);
    }

    void DateTimeManager::setGameTimeScale(float scale)
    {
        MWBase::Environment::get().getWorld()->setGlobalFloat(MWWorld::Globals::sTimeScale, scale);
    }

    ESM::EpochTimeStamp DateTimeManager::getEpochTimeStamp() const
    {
        ESM::EpochTimeStamp timeStamp{};
        timeStamp.mGameHour = mGameHour;
        timeStamp.mDay = mDay;
        timeStamp.mMonth = mMonth;
        timeStamp.mYear = mYear;
        return timeStamp;
    }

    void DateTimeManager::setMonth(std::int32_t month)
    {
        month = std::max(month, 0);

        std::int32_t years = month / 12;
        month = month % 12;

        std::int32_t days = getDaysPerMonth(month);
        mDay = std::min(mDay, days);

        mMonth = month;

        if (years > 0)
            mYear += years;
    }

    void DateTimeManager::advanceTime(double hours, Globals& globalVariables)
    {
        hours += static_cast<double>(mGameHour);
        setHour(hours);

        auto days = static_cast<std::int32_t>(hours / 24);
        if (days > 0)
            mDaysPassed += days;

        globalVariables[Globals::sGameHour].setFloat(mGameHour);
        globalVariables[Globals::sDaysPassed].setInteger(mDaysPassed);
        globalVariables[Globals::sDay].setInteger(mDay);
        globalVariables[Globals::sMonth].setInteger(mMonth);
        globalVariables[Globals::sYear].setInteger(mYear);
    }

    namespace
    {
        std::vector<std::string> getMonthNames()
        {
            auto calendarL10n = MWBase::Environment::get().getL10nManager()->getContext("Calendar");
            std::string prefix = "month";
            std::vector<std::string> months;
            std::int32_t count = 12;
            months.reserve(static_cast<std::size_t>(count));
            for (std::int32_t i = 1; i <= count; ++i)
                months.push_back(calendarL10n->formatMessage(prefix + std::to_string(i), {}, {}));
            return months;
        }
    }

    std::string_view DateTimeManager::getMonthName(std::int32_t month) const
    {
        static std::vector<std::string> months = getMonthNames();

        if (month == -1)
            month = mMonth;
        if (month < 0 || std::cmp_greater_equal(month, months.size()))
            return {};
        else
            return months[static_cast<std::size_t>(month)];
    }

    std::string DateTimeManager::formatTimeOfDay(float hour) const
    {
        const auto minutes = static_cast<std::int32_t>(hour * 60);
        const std::int32_t hour24 = minutes / 60;
        auto calendarL10n = MWBase::Environment::get().getL10nManager()->getContext("Calendar");
        const std::string period = calendarL10n->formatMessage(hour24 < 12 ? "am" : "pm", {}, {});
        return calendarL10n->formatMessage("timeFormat", { "hour", "hour12", "minute", "period" },
            { hour24, (hour24 + 11) % 12 + 1, minutes % 60, L10n::toUnicode(period) });
    }

    bool DateTimeManager::jumps(float before, float after, double step)
    {
        // The frame's step reaches the hour through a float, whose spacing below 24 is at most
        // 2^-19 of an hour: a held hour's step back is the step as that rounding left it.
        constexpr double hourSpacing = 0x1p-19;

        const double apart = std::fmod(std::abs(static_cast<double>(after) - static_cast<double>(before)), 24.0);
        return std::min(apart, 24.0 - apart) > step + hourSpacing;
    }

    bool HourWatch::jumped(const float hour, const double step)
    {
        const bool jumped = mSeen.has_value() && DateTimeManager::jumps(*mSeen, hour, step + sStepPastHours);
        mSeen = hour;
        return jumped;
    }

    void DateTimeManager::updateGlobalFloat(GlobalVariableName name, float value)
    {
        if (name == Globals::sGameHour)
        {
            setHour(value);
        }
        else if (name == Globals::sDay)
        {
            setDay(static_cast<std::int32_t>(value));
        }
        else if (name == Globals::sMonth)
        {
            setMonth(static_cast<std::int32_t>(value));
        }
        else if (name == Globals::sYear)
        {
            mYear = static_cast<std::int32_t>(value);
        }
        else if (name == Globals::sTimeScale)
        {
            mGameTimeScale = value;
        }
        else if (name == Globals::sDaysPassed)
        {
            mDaysPassed = static_cast<std::int32_t>(value);
        }
    }

    void DateTimeManager::updateGlobalInt(GlobalVariableName name, std::int32_t value)
    {
        if (name == Globals::sGameHour)
        {
            setHour(static_cast<float>(value));
        }
        else if (name == Globals::sDay)
        {
            setDay(value);
        }
        else if (name == Globals::sMonth)
        {
            setMonth(value);
        }
        else if (name == Globals::sYear)
        {
            mYear = value;
        }
        else if (name == Globals::sTimeScale)
        {
            mGameTimeScale = static_cast<float>(value);
        }
        else if (name == Globals::sDaysPassed)
        {
            mDaysPassed = value;
        }
    }

    void DateTimeManager::setSimulationTimeScale(float scale)
    {
        mSimulationTimeScale = std::max(0.f, scale);
        MWBase::Environment::get().getSoundManager()->setSimulationTimeScale(mSimulationTimeScale);
    }

    void DateTimeManager::unpause(std::string_view tag)
    {
        auto it = mPausedTags.find(tag);
        if (it != mPausedTags.end())
            mPausedTags.erase(it);
    }

    void DateTimeManager::updateIsPaused()
    {
        auto stateManager = MWBase::Environment::get().getStateManager();
        auto wm = MWBase::Environment::get().getWindowManager();
        mPaused = !mPausedTags.empty() || wm->isConsoleMode() || wm->isPostProcessorHudVisible()
            || wm->isInteractiveMessageBoxActive() || stateManager->getState() == MWBase::StateManager::State_NoGame;
    }
}
