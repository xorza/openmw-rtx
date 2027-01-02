#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "figure.hpp"
#include "flag.hpp"

namespace Vitals {
inline constexpr std::size_t sFiguresMost = 256;
inline constexpr std::size_t sFlagsMost = 128;
inline constexpr std::size_t sIncidentsMost = 512;

/// How many rows of history are kept by the second, and how many by the minute.
inline constexpr std::size_t sMomentsKept = 120;

/// How much of each text is kept, its terminating nought included.
inline constexpr std::size_t sFigureNameRoom = 40;
inline constexpr std::size_t sFlagNameRoom = 32;
inline constexpr std::size_t sSubjectRoom = 256;
inline constexpr std::size_t sNoteRoom = 384;

struct FigureRow {
    /// Not a number until it is first set.
    alignas(std::atomic_ref<double>::required_alignment) double mValue;
    char mName[sFigureNameRoom];
    Unit mUnit;
    Kind mKind;

    /// Whether a limit judges it, which the words on the block name first.
    bool mJudged;
};

/// Every figure at one moment, and a `Total` as its rate. A row's times are `steady_clock`'s, in nanoseconds, which
/// every process of the machine reads alike.
struct Moment {
    /// Odd while the row is written, so one stopped halfway is known as one.
    alignas(std::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t mSequence;
    std::uint32_t mFigures;
    std::int64_t mAt;
    float mValues[sFiguresMost];
};

struct FlagRow {
    /// Over every subject, those whose rows gave way among them.
    std::uint64_t mTimes;
    char mName[sFlagNameRoom];
    Weight mWeight;
};

struct IncidentRow {
    /// As `Moment::mSequence`.
    alignas(std::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t mSequence;
    std::uint32_t mFlag;
    std::uint64_t mTimes;
    double mWorst;
    std::int64_t mFirst;
    std::int64_t mLast;
    char mSubject[sSubjectRoom];
    char mNote[sNoteRoom];
};

/// The newest `sMomentsKept` rows, the next one over the oldest.
struct History {
    /// How many were ever kept.
    alignas(std::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t mKept;
    std::array<Moment, sMomentsKept> mMoments;
};

/// **What a board holds, as the crash monitor reads it out of a process that is gone**: names as text and no pointer.
/// That reader is this same executable, so the layout carries no version. Each count is stored after the rows it
/// covers.
struct Block {
    alignas(std::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t mFigureCount;
    alignas(std::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t mFlagCount;
    alignas(std::atomic_ref<std::uint32_t>::required_alignment) std::uint32_t mIncidentCount;
    std::array<FigureRow, sFiguresMost> mFigures;
    std::array<FlagRow, sFlagsMost> mFlags;
    std::array<IncidentRow, sIncidentsMost> mIncidents;
    History mSeconds;
    History mMinutes;
};

static_assert(std::is_trivially_copyable_v<Block>);

/// The row last kept, one with no figure where none was.
const Moment& newestOf(const History& history);

/// `shared` as it stands, while its board may still be written to: a row that changed under the copy is left with an
/// odd sequence, as one its writer stopped in.
void copyBlock(const Block& shared, Block& into);

// Across processes only what never locks is atomic.
static_assert(std::atomic_ref<double>::is_always_lock_free);
static_assert(std::atomic_ref<std::uint32_t>::is_always_lock_free);
} // namespace Vitals
