#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <components/common/locking/mutex.hpp>
#include <components/common/vitals/label.hpp>

#include "block.hpp"
#include "figure.hpp"
#include "flag.hpp"
#include "incident.hpp"
#include "limit.hpp"

namespace Vitals {
/// What the board had no room for, or dropped for what came later.
inline constexpr Flag sVitalsFull{ .mName = "vitals-full", .mWeight = Weight::Sign };

/// **The one place that knows how the game is doing** (`docs/vitals.md`): figures each part writes as it has them, two
/// minutes of them by the second and two hours by the minute, and the flags raised. It knows none of its users. Made
/// first by a program's `main`, handed down by constructors, and gone last.
class Board {
public:
    /// In `room`, which another process may map, or in memory of its own where that is empty.
    explicit Board(std::span<std::byte> room);

    ~Board() = default;
    Board(const Board&) = delete;
    Board& operator=(const Board&) = delete;

    /// While the game starts, one of each name. Past `sFiguresMost` it goes nowhere.
    Figure addFigure(Common::Label name, Unit unit, Kind kind);

    void addLimit(const Limit& limit);

    /// Any thread. Allocates nothing and logs nothing. At `sIncidentsMost` the row met longest ago gives way, and its
    /// flag keeps the count.
    void raise(const Flag& flag, const Met& met);

    /// Judges the limits and keeps a row of history. **Samples further apart than `sGapMost` judge nothing and start
    /// every limit's time anew**: the machine slept, or a debugger held the game.
    void sample(std::chrono::steady_clock::time_point now);

    /// What was raised since it was last asked, in the order first met, for the one reader the process has.
    void takeRaised(std::vector<Incident>& into);

    /// The block as it stands between two writes.
    void copy(Block& into) const;

    static constexpr std::chrono::seconds sGapMost{ 5 };

private:
    /// A limit and where its figure stands.
    struct Judged {
        Judged(const Limit& limit, const std::size_t figure)
            : mLimit(limit)
            , mFigure(figure) {}

        Limit mLimit;
        std::size_t mFigure;
        std::optional<std::chrono::steady_clock::time_point> mSince = std::nullopt;
        bool mRaised = false;
    };

    /// What was raised about one incident and not yet taken.
    struct Untaken {
        std::uint64_t mTimes = 0;
        double mWorst = 0.0;
        std::chrono::steady_clock::time_point mFirst;
        std::chrono::steady_clock::time_point mLast;
        char mNote[sNoteRoom]{};
    };

    /// Whether `met` is one more time, or the same one going on.
    enum class Counts : std::uint8_t { Once, Not };

    void put(
        const Flag& flag,
        const Met& met,
        Limit::Side worse,
        Counts counts,
        std::chrono::steady_clock::time_point now
    );
    std::optional<std::uint32_t> findFlag(const Flag& flag);
    std::size_t findRow(std::uint32_t flag, std::string_view subject);
    void judge(std::chrono::steady_clock::time_point now, const Moment& row);
    void keepMinute(const Moment& row);

    mutable Mutex mMutex{ "vitals board" };

    /// Where no room was given.
    std::unique_ptr<Block> mOwn;
    Block* mBlock;

    /// Where a figure past the last writes.
    double mNowhere = 0.0;

    std::vector<Judged> mLimits;
    std::array<const Flag*, sFlagsMost> mFlags{};
    std::array<std::size_t, sIncidentsMost> mHashes{};
    std::array<Untaken, sIncidentsMost> mUntaken{};

    std::optional<std::chrono::steady_clock::time_point> mSampled;

    /// Each `Total` as of the last sample, and what the minute's samples came to so far.
    std::array<double, sFiguresMost> mBefore{};
    std::array<double, sFiguresMost> mMinuteSum{};
    std::array<std::uint32_t, sFiguresMost> mMinuteCount{};
    std::uint32_t mMinuteSamples = 0;

    std::uint64_t mWithoutRoom = 0;
    Figure mWithoutRoomFigure;
    Figure mSampleTook;
};
} // namespace Vitals
