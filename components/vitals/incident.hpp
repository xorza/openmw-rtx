#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace Vitals {
struct Flag;

/// What a raised flag met.
struct Met {
    /// What it is about: a lock, a file, a script. Counted once each.
    std::string_view mSubject;

    /// What it came to, kept from the worst.
    std::string_view mNote = {};

    /// How bad it was, more being worse, in a measure of the flag's own: what a limit's figure was past its bound by.
    double mWorst = 0.0;
};

/// One flag about one subject, as the board's reader takes it: what was raised since it was last taken. No more times
/// where one taken before went on and got worse.
struct Incident {
    const Flag* mFlag;
    std::string mSubject;
    std::string mNote;
    std::uint64_t mTimes;
    double mWorst;
    std::chrono::steady_clock::time_point mFirst;
    std::chrono::steady_clock::time_point mLast;
};
} // namespace Vitals
