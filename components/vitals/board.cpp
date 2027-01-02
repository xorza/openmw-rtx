#include "board.hpp"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <components/common/text/cut.hpp>
#include <components/common/time/clock.hpp>

#include "describe.hpp"

namespace Vitals {
namespace {
using Word = std::atomic_ref<std::uint32_t>;

template <std::size_t room>
void keepText(char (&into)[room], const std::string_view text) {
    const std::string_view kept = Common::cutText(text, room - 1);
    // A reader sets them in lines and columns of its own, which a script's error of many lines would break.
    std::ranges::transform(kept, into, [](const char each) { return each == '\n' || each == '\t' ? ' ' : each; });
    into[kept.size()] = '\0';
}

/// A row's writing, which its reader sees begun and not ended where the process stops inside it.
template <class Row>
class Writing {
public:
    explicit Writing(Row& row)
        : mRow(row) {
        Word(mRow.mSequence).fetch_add(1, std::memory_order_acq_rel);
    }

    ~Writing() { Word(mRow.mSequence).fetch_add(1, std::memory_order_release); }

    Writing(const Writing&) = delete;
    Writing& operator=(const Writing&) = delete;

private:
    Row& mRow;
};

Block* blockIn(const std::span<std::byte> room, Block* const own) {
    if (own != nullptr) {
        return own;
    }
    assert(room.size() >= sizeof(Block) && "a room no board fits in");
    assert(
        // The address as a number, to ask its alignment.
        reinterpret_cast<std::uintptr_t>(room.data()) % alignof(Block) == 0 && "a board's room out of its alignment"
    );
    return new (room.data()) Block{};
}

Moment& nextRow(History& history) {
    return history.mMoments[history.mKept % sMomentsKept];
}

void countRow(History& history) {
    Word(history.mKept).store(history.mKept + 1, std::memory_order_release);
}

std::int64_t nanosecondsOf(const std::chrono::steady_clock::time_point when) {
    return std::chrono::nanoseconds(when.time_since_epoch()).count();
}
} // namespace

Board::Board(const std::span<std::byte> room)
    : mOwn(room.empty() ? std::make_unique<Block>() : nullptr)
    , mBlock(blockIn(room, mOwn.get()))
    , mWithoutRoomFigure(addFigure("vitals without room", Unit::Number, Kind::Level))
    , mSampleTook(addFigure("vitals sample", Unit::Milliseconds, Kind::Level)) {
    addLimit(
        {
            .mFigure = mWithoutRoomFigure,
            .mSide = Limit::Side::Over,
            .mBound = 0.0,
            .mFor = std::chrono::seconds(0),
            .mFlag = &sVitalsFull,
        }
    );
}

Figure Board::addFigure(const Common::Label name, const Unit unit, const Kind kind) {
    assert(name.getText().size() < sFigureNameRoom && "a figure's name longer than its room");
    const std::scoped_lock lock(mMutex);
    const std::uint32_t at = mBlock->mFigureCount;
    assert(std::none_of(mBlock->mFigures.begin(), mBlock->mFigures.begin() + at, [&](const FigureRow& row) {
        return name.getText() == row.mName;
    }) && "two figures of one name");
    if (at == sFiguresMost) {
        ++mWithoutRoom;
        return Figure(mNowhere);
    }

    FigureRow& row = mBlock->mFigures[at];
    row.mValue = kind == Kind::Level ? std::numeric_limits<double>::quiet_NaN() : 0.0;
    keepText(row.mName, name.getText());
    row.mUnit = unit;
    row.mKind = kind;
    row.mJudged = false;
    Word(mBlock->mFigureCount).store(at + 1, std::memory_order_release);
    return Figure(row.mValue);
}

void Board::addLimit(const Limit& limit) {
    assert(limit.mFlag != nullptr && "a limit that raises nothing");
    const std::scoped_lock lock(mMutex);
    const auto row
        = std::ranges::find(mBlock->mFigures, limit.mFigure.mValue, [](FigureRow& each) { return &each.mValue; });
    if (row == mBlock->mFigures.end()) {
        return;
    }
    row->mJudged = true;
    mLimits.emplace_back(limit, static_cast<std::size_t>(row - mBlock->mFigures.begin()));
}

void Board::raise(const Flag& flag, const Met& met) {
    const std::scoped_lock lock(mMutex);
    put(flag, met, Limit::Side::Over, Counts::Once, std::chrono::steady_clock::now());
}

void Board::put(
    const Flag& flag,
    const Met& met,
    const Limit::Side worse,
    const Counts counts,
    const std::chrono::steady_clock::time_point now
) {
    const std::optional<std::uint32_t> flagAt = findFlag(flag);
    if (!flagAt.has_value()) {
        ++mWithoutRoom;
        return;
    }

    const auto isWorse
        = [&](const double than) { return worse == Limit::Side::Over ? met.mWorst > than : met.mWorst < than; };
    const std::uint64_t times = counts == Counts::Once ? 1 : 0;
    mBlock->mFlags[*flagAt].mTimes += times;

    const std::size_t at = findRow(*flagAt, met.mSubject);
    IncidentRow& row = mBlock->mIncidents[at];
    {
        const Writing writing(row);
        if (row.mTimes == 0) {
            row.mFirst = nanosecondsOf(now);
        }
        if (row.mTimes == 0 || isWorse(row.mWorst)) {
            row.mWorst = met.mWorst;
            keepText(row.mNote, met.mNote);
        }
        row.mTimes += times;
        row.mLast = nanosecondsOf(now);
    }

    Untaken& untaken = mUntaken[at];
    if (untaken.mTimes == 0 && times == 0) {
        return;
    }
    if (untaken.mTimes == 0) {
        untaken.mFirst = now;
    }
    if (untaken.mTimes == 0 || isWorse(untaken.mWorst)) {
        untaken.mWorst = met.mWorst;
        keepText(untaken.mNote, met.mNote);
    }
    untaken.mTimes += times;
    untaken.mLast = now;
}

std::optional<std::uint32_t> Board::findFlag(const Flag& flag) {
    const std::uint32_t count = mBlock->mFlagCount;
    for (std::uint32_t at = 0; at < count; ++at) {
        if (mFlags[at] == &flag || mFlags[at]->mName == flag.mName) {
            return at;
        }
    }
    if (count == sFlagsMost) {
        return std::nullopt;
    }

    assert(!flag.mName.getText().empty() && "a flag of no name");
    assert(flag.mName.getText().size() < sFlagNameRoom && "a flag's name longer than its room");
    mFlags[count] = &flag;
    FlagRow& row = mBlock->mFlags[count];
    row.mTimes = 0;
    keepText(row.mName, flag.mName.getText());
    row.mWeight = flag.mWeight;
    Word(mBlock->mFlagCount).store(count + 1, std::memory_order_release);
    return count;
}

std::size_t Board::findRow(const std::uint32_t flag, const std::string_view subject) {
    const std::string_view kept = Common::cutText(subject, sSubjectRoom - 1);
    const std::size_t hash = std::hash<std::string_view>{}(kept);
    const std::uint32_t count = mBlock->mIncidentCount;
    for (std::size_t at = 0; at < count; ++at) {
        const IncidentRow& row = mBlock->mIncidents[at];
        if (mHashes[at] == hash && row.mFlag == flag && row.mSubject == kept) {
            return at;
        }
    }

    std::size_t at = count;
    if (count == sIncidentsMost) {
        at = static_cast<std::size_t>(
            std::ranges::min_element(mBlock->mIncidents, {}, &IncidentRow::mLast) - mBlock->mIncidents.begin()
        );
        ++mWithoutRoom;
    }
    mHashes[at] = hash;
    mUntaken[at] = {};
    IncidentRow& row = mBlock->mIncidents[at];
    {
        const Writing writing(row);
        row.mFlag = flag;
        row.mTimes = 0;
        keepText(row.mSubject, kept);
    }
    if (at == count) {
        Word(mBlock->mIncidentCount).store(count + 1, std::memory_order_release);
    }
    return at;
}

void Board::sample(const std::chrono::steady_clock::time_point now) {
    const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
    const std::scoped_lock lock(mMutex);
    assert((!mSampled.has_value() || now >= *mSampled) && "a sample before the last one");
    const std::chrono::nanoseconds since = mSampled.has_value() ? now - *mSampled : std::chrono::nanoseconds(0);

    mWithoutRoomFigure.set(static_cast<double>(mWithoutRoom));

    Moment& row = nextRow(mBlock->mSeconds);
    {
        const Writing writing(row);
        row.mFigures = mBlock->mFigureCount;
        row.mAt = nanosecondsOf(now);
        for (std::size_t at = 0; at < row.mFigures; ++at) {
            FigureRow& figure = mBlock->mFigures[at];
            double value = std::atomic_ref(figure.mValue).load(std::memory_order_relaxed);
            if (figure.mKind == Kind::Total) {
                const double before = std::exchange(mBefore[at], value);
                value = since.count() > 0 ? (value - before) / std::chrono::duration<double>(since).count() : 0.0;
            }
            row.mValues[at] = static_cast<float>(value);
        }
    }
    countRow(mBlock->mSeconds);
    keepMinute(row);

    if (since > sGapMost) {
        for (Judged& judged : mLimits) {
            judged.mSince.reset();
        }
    } else {
        judge(now, row);
    }

    mSampled = now;
    mSampleTook.set(Common::millisecondsOf(std::chrono::steady_clock::now() - begun));
}

void Board::keepMinute(const Moment& row) {
    for (std::size_t at = 0; at < row.mFigures; ++at) {
        if (!std::isnan(row.mValues[at])) {
            mMinuteSum[at] += static_cast<double>(row.mValues[at]);
            ++mMinuteCount[at];
        }
    }
    if (++mMinuteSamples < 60) {
        return;
    }

    Moment& minute = nextRow(mBlock->mMinutes);
    {
        const Writing writing(minute);
        minute.mFigures = row.mFigures;
        minute.mAt = row.mAt;
        for (std::size_t at = 0; at < row.mFigures; ++at) {
            minute.mValues[at] = mMinuteCount[at] > 0
                ? static_cast<float>(mMinuteSum[at] / static_cast<double>(mMinuteCount[at]))
                : std::numeric_limits<float>::quiet_NaN();
        }
    }
    countRow(mBlock->mMinutes);
    mMinuteSum.fill(0.0);
    mMinuteCount.fill(0);
    mMinuteSamples = 0;
}

void Board::judge(const std::chrono::steady_clock::time_point now, const Moment& row) {
    for (Judged& judged : mLimits) {
        const auto value = static_cast<double>(row.mValues[judged.mFigure]);
        const Limit& limit = judged.mLimit;
        // False for what is not a number, which a figure is until its part has set it.
        const bool past = limit.mSide == Limit::Side::Over ? value > limit.mBound : value < limit.mBound;
        if (!past) {
            judged.mSince.reset();
            judged.mRaised = false;
            continue;
        }
        if (!judged.mSince.has_value()) {
            judged.mSince = now;
        }
        if (now - *judged.mSince < limit.mFor) {
            continue;
        }

        const FigureRow& figure = mBlock->mFigures[judged.mFigure];
        put(*limit.mFlag,
            { .mSubject = figure.mName, .mNote = describeValue(value, figure.mUnit, figure.mKind), .mWorst = value },
            limit.mSide, judged.mRaised ? Counts::Not : Counts::Once, now);
        judged.mRaised = true;
    }
}

void Board::takeRaised(std::vector<Incident>& into) {
    into.clear();
    const std::scoped_lock lock(mMutex);
    for (std::size_t at = 0; at < mBlock->mIncidentCount; ++at) {
        Untaken& untaken = mUntaken[at];
        if (untaken.mTimes == 0) {
            continue;
        }
        const IncidentRow& row = mBlock->mIncidents[at];
        into.push_back(
            {
                .mFlag = mFlags[row.mFlag],
                .mSubject = row.mSubject,
                .mNote = untaken.mNote,
                .mTimes = untaken.mTimes,
                .mWorst = untaken.mWorst,
                .mFirst = untaken.mFirst,
                .mLast = untaken.mLast,
            }
        );
        untaken.mTimes = 0;
    }
    std::ranges::stable_sort(into, {}, &Incident::mFirst);
}

void Board::copy(Block& into) const {
    const std::scoped_lock lock(mMutex);
    copyBlock(*mBlock, into);
}
} // namespace Vitals
