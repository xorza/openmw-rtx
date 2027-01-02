#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <components/debug/debuglog.hpp>
#include <components/vitals/figure.hpp>
#include <components/vitals/flag.hpp>

namespace Vitals {
class Board;
}

namespace Startup {
/// An error and a warning, by its text.
inline constexpr Vitals::Flag sLogError{ .mName = "log-error",
    .mWeight = Vitals::Weight::Fault,
    .mSaid = Vitals::Said::Already };
inline constexpr Vitals::Flag sLogWarning{ .mName = "log-warning",
    .mWeight = Vitals::Weight::Cost,
    .mSaid = Vitals::Said::Already };

/// One line again and again, by its text, and more lines than anybody reads: each costs a write.
inline constexpr Vitals::Flag sLogRepeats{ .mName = "log-repeats", .mWeight = Vitals::Weight::Cost };
inline constexpr Vitals::Flag sLogFlood{ .mName = "log-flood", .mWeight = Vitals::Weight::Cost };

/// **What a session logged, counted on its board** (`docs/vitals.md`). One thread at a time, under the log's own lock.
class LogCounter {
public:
    explicit LogCounter(Vitals::Board& board);

    /// Leaves out what the board itself has told (`Vitals::TellingScope`).
    void count(Debug::Level level, std::string_view line);

    /// How often one line is said before it is a repeated one.
    static constexpr std::uint32_t sRepeatsMost = 100;

private:
    /// How often a line was said, in the one place its hash gives it. **A line that falls where another stands takes
    /// its place**, so what is said often is counted and the table never grows.
    struct Said {
        std::size_t mHash = 0;
        std::uint32_t mTimes = 0;
    };

    Vitals::Board& mBoard;
    std::array<Said, 1024> mSaid{};
    std::uint64_t mLines = 0;
    std::uint64_t mErrors = 0;
    Vitals::Figure mLinesFigure;
    Vitals::Figure mErrorsFigure;
};
} // namespace Startup
