#include "block.hpp"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace Vitals {
namespace {
/// What another thread or process writes, read without writing to it.
template <class Word>
Word load(const Word& word) {
    // `std::atomic_ref` takes no const until C++26, and a load writes nothing.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-const-cast)
    return std::atomic_ref(const_cast<Word&>(word)).load(std::memory_order_acquire);
}

/// Ends `text` within its room, which another process's memory may not.
template <std::size_t room>
void terminate(char (&text)[room]) {
    text[room - 1] = '\0';
}

/// The value apart from the rest, as its owner stores it at any time.
void copyFigure(const FigureRow& shared, FigureRow& into) {
    into.mValue = load(shared.mValue);
    std::ranges::copy(shared.mName, into.mName);
    terminate(into.mName);
    into.mUnit = shared.mUnit;
    into.mKind = shared.mKind;
    into.mJudged = shared.mJudged;
}

template <class Row>
void copyRow(const Row& shared, Row& into) {
    const std::uint32_t before = load(shared.mSequence);
    std::memcpy(&into, &shared, sizeof(Row));
    std::atomic_thread_fence(std::memory_order_acquire);
    into.mSequence = load(shared.mSequence) == before ? before : 1;
}

void copyHistory(const History& shared, History& into) {
    into.mKept = load(shared.mKept);
    for (std::size_t at = 0; at < std::min<std::size_t>(into.mKept, sMomentsKept); ++at) {
        copyRow(shared.mMoments[at], into.mMoments[at]);
    }
}
} // namespace

const Moment& newestOf(const History& history) {
    return history.mMoments[(history.mKept + sMomentsKept - 1) % sMomentsKept];
}

void copyBlock(const Block& shared, Block& into) {
    // Clamped, as each count is a word another process wrote.
    into.mFigureCount = std::min<std::uint32_t>(load(shared.mFigureCount), sFiguresMost);
    into.mFlagCount = std::min<std::uint32_t>(load(shared.mFlagCount), sFlagsMost);
    into.mIncidentCount = std::min<std::uint32_t>(load(shared.mIncidentCount), sIncidentsMost);
    for (std::size_t at = 0; at < into.mFigureCount; ++at) {
        copyFigure(shared.mFigures[at], into.mFigures[at]);
    }
    for (std::size_t at = 0; at < into.mFlagCount; ++at) {
        into.mFlags[at] = shared.mFlags[at];
        terminate(into.mFlags[at].mName);
    }
    for (std::size_t at = 0; at < into.mIncidentCount; ++at) {
        copyRow(shared.mIncidents[at], into.mIncidents[at]);
        terminate(into.mIncidents[at].mSubject);
        terminate(into.mIncidents[at].mNote);
    }
    copyHistory(shared.mSeconds, into.mSeconds);
    copyHistory(shared.mMinutes, into.mMinutes);
}
} // namespace Vitals
