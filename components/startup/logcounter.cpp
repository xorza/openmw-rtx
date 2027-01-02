#include "logcounter.hpp"

#include <chrono>
#include <cstddef>
#include <functional>
#include <string_view>

#include <components/debug/debuglog.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/limit.hpp>
#include <components/vitals/telling.hpp>

namespace Startup {
LogCounter::LogCounter(Vitals::Board& board)
    : mBoard(board)
    , mLinesFigure(board.addFigure("log lines", Vitals::Unit::Number, Vitals::Kind::Total))
    , mErrorsFigure(board.addFigure("distinct log errors", Vitals::Unit::Number, Vitals::Kind::Level)) {
    board.addLimit(
        {
            .mFigure = mLinesFigure,
            .mSide = Vitals::Limit::Side::Over,
            .mBound = 100.0,
            .mFor = std::chrono::seconds(5),
            .mFlag = &sLogFlood,
        }
    );
    mErrorsFigure.set(0.0);
}

void LogCounter::count(const Debug::Level level, std::string_view line) {
    if (Vitals::TellingScope::isStanding()) {
        return;
    }
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
        line.remove_suffix(1);
    }
    mLinesFigure.set(static_cast<double>(++mLines));

    const std::size_t hash = std::hash<std::string_view>{}(line);
    Said& said = mSaid[hash % mSaid.size()];
    if (said.mHash != hash) {
        said = { .mHash = hash, .mTimes = 0 };
    }
    if (++said.mTimes == sRepeatsMost) {
        mBoard.raise(sLogRepeats, { .mSubject = line });
    }

    if (level == Debug::Error) {
        if (said.mTimes == 1) {
            mErrorsFigure.set(static_cast<double>(++mErrors));
        }
        mBoard.raise(sLogError, { .mSubject = line });
    } else if (level == Debug::Warning) {
        mBoard.raise(sLogWarning, { .mSubject = line });
    }
}
} // namespace Startup
