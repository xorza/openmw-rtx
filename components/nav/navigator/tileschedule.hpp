#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <components/nav/tile/tilearea.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/tile/tilewindow.hpp>

namespace Nav {
/// A bit a walker's size: 32 at once.
using SizeMask = std::uint32_t;

using TimePoint = std::chrono::steady_clock::time_point;

/// A tile to build for each of `mSizes`, one at a time a tile.
struct TileJob {
    std::uint64_t mId = 0;
    TilePosition mTile;
    SizeMask mSizes = 0;

    /// Since when it could have been built: asked for, and due.
    TimePoint mAsked{};
};

struct TileScheduleSettings {
    TileReach mReach;

    /// A wait stands on the tiles nearer the player than this by the sum of the two axes (`wait until min distance to
    /// player`).
    std::int32_t mRequiredDistance = 0;

    /// How long after a tile was built again it may be again (`min update interval ms`).
    std::chrono::milliseconds mUpdateInterval{};
};

struct TileScheduleStats {
    std::size_t mWaiting = 0;

    /// Of those waiting, how many are held back by the update interval.
    std::size_t mDelayed = 0;
    std::size_t mAtWork = 0;

    /// How many were ever taken.
    std::uint64_t mTaken = 0;
};

/// Which tiles are to be built, and in what order: values alone, with no thread, no lock and no clock.
///
/// **No tile is at work twice, and none posted is forgotten.** One posted while it is at work waits for that job to
/// end, and one job then does all that was posted meanwhile.
class TileSchedule {
public:
    explicit TileSchedule(const TileScheduleSettings& settings);

    /// The tiles wanted from now on. What waits outside them is dropped.
    void setArea(const TileArea& area);

    /// `tile`, one of the area's, has changed for `sizes`. The mesh of each of `absent`, some of them, has no ground
    /// there.
    void post(const TilePosition& tile, SizeMask sizes, SizeMask absent, TimePoint now);

    /// The next to build, where one is due: those a wait stands on first, then the nearest.
    std::optional<TileJob> take(TimePoint now);

    /// `job` has ended, and `lacking` are the sizes whose mesh has no ground there now. Nothing for a job taken before
    /// `clear`.
    void finish(const TileJob& job, SizeMask lacking);

    /// How many tiles a wait stands on: the near ones that a mesh has no ground on, waiting or at work.
    std::size_t countRequired() const;

    /// When the next tile is due, where one waits that is not at work.
    std::optional<TimePoint> getNextDue() const;

    bool isIdle() const { return mWaiting == 0 && mAtWork.empty(); }

    /// `sizes` are gone, and with them what was to be built for them.
    void forget(SizeMask sizes);

    /// Forgets every tile, those at work among them.
    void clear();

    TileScheduleStats getStats(TimePoint now) const;

private:
    struct Slot {
        TilePosition mTile;

        /// What is to be built, nought where nothing waits.
        SizeMask mSizes = 0;
        SizeMask mAbsent = 0;

        /// When the first of it was posted.
        TimePoint mPosted{};

        /// When the tile was last built again, or the clock's start.
        TimePoint mUpdated{};
    };

    struct AtWork {
        TileJob mJob;
        SizeMask mAbsent = 0;
    };

    TileScheduleSettings mSettings;
    TileArea mArea;
    TileWindow<Slot> mSlots;

    /// As many as there are workers, at the most.
    std::vector<AtWork> mAtWork;
    std::size_t mWaiting = 0;
    std::uint64_t mTaken = 0;

    bool isAtWork(const TilePosition& tile) const;

    /// When the tile is to be built: an interval after it last was built again, and at once where a mesh lacks it, as
    /// the interval bounds how often a tile that is there is built again.
    TimePoint getDue(const Slot& slot) const;

    bool isRequired(const TilePosition& tile, SizeMask absent) const;

    void drop(Slot& slot);
};
} // namespace Nav
