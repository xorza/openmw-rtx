#include "tileschedule.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <tuple>

namespace Nav {
TileSchedule::TileSchedule(const TileScheduleSettings& settings)
    : mSettings(settings)
    , mSlots(settings.mReach) {}

void TileSchedule::setArea(const TileArea& area) {
    assert(area.mReach == mSettings.mReach);
    mArea = area;
    for (Slot& slot : mSlots.getSlots()) {
        if (!mArea.contains(slot.mTile)) {
            drop(slot);
            slot.mUpdated = {};
        }
    }
}

void TileSchedule::post(const TilePosition& tile, const SizeMask sizes, const SizeMask absent, const TimePoint now) {
    assert(mArea.contains(tile));
    assert(sizes != 0);
    assert((absent & ~sizes) == 0);
    Slot& slot = mSlots.at(tile);
    if (slot.mTile != tile) {
        assert(slot.mSizes == 0 && "a tile of the area shares its slot with another");
        slot = Slot{ .mTile = tile };
    }

    // The interval bounds how often a tile that is there is built again; one that is not is built at once.
    const TimePoint due = absent != 0 || slot.mUpdated == TimePoint() ? now : slot.mUpdated + mSettings.mUpdateInterval;
    if (slot.mSizes == 0) {
        ++mWaiting;
        slot.mDue = due;
    }
    slot.mDue = std::min(slot.mDue, due);
    slot.mSizes |= sizes;
    slot.mAbsent |= absent;
}

std::optional<TileJob> TileSchedule::take(const TimePoint now) {
    if (mWaiting == 0) {
        return std::nullopt;
    }
    Slot* next = nullptr;
    std::tuple<bool, std::int64_t> nextRank;
    for (Slot& slot : mSlots.getSlots()) {
        if (slot.mSizes == 0 || slot.mDue > now) {
            continue;
        }
        const std::tuple rank(!isRequired(slot.mTile, slot.mAbsent), getSquaredDistance(mArea.mCentre, slot.mTile));
        if ((next == nullptr || rank < nextRank) && !isAtWork(slot.mTile)) {
            next = &slot;
            nextRank = rank;
        }
    }
    if (next == nullptr) {
        return std::nullopt;
    }

    const TileJob job{ .mId = ++mTaken, .mTile = next->mTile, .mSizes = next->mSizes };
    mAtWork.push_back({ .mJob = job, .mAbsent = next->mAbsent });
    if (next->mAbsent == 0) {
        next->mUpdated = now;
    }
    drop(*next);
    return job;
}

void TileSchedule::finish(const TileJob& job, const SizeMask lacking) {
    const auto ended = std::ranges::find(mAtWork, job.mId, [](const AtWork& work) { return work.mJob.mId; });
    if (ended == mAtWork.end()) {
        return;
    }
    mAtWork.erase(ended);

    // What was posted meanwhile was told what the meshes lacked before this job's tiles came into them.
    Slot& slot = mSlots.at(job.mTile);
    if (slot.mTile == job.mTile) {
        slot.mAbsent = slot.mSizes & lacking;
    }
}

std::size_t TileSchedule::expedite() {
    std::size_t left = 0;
    if (mWaiting != 0) {
        for (Slot& slot : mSlots.getSlots()) {
            if (isRequired(slot.mTile, slot.mAbsent)) {
                slot.mDue = {};
                ++left;
            }
        }
    }
    return left + static_cast<std::size_t>(std::ranges::count_if(mAtWork, [&](const AtWork& work) {
        const Slot& slot = mSlots.at(work.mJob.mTile);
        // Counted once where the same tile waits as well.
        const bool waits = slot.mTile == work.mJob.mTile && slot.mAbsent != 0;
        return !waits && isRequired(work.mJob.mTile, work.mAbsent);
    }));
}

std::optional<TimePoint> TileSchedule::getNextDue() const {
    std::optional<TimePoint> next;
    if (mWaiting == 0) {
        return next;
    }
    for (const Slot& slot : mSlots.getSlots()) {
        if (slot.mSizes != 0 && (!next.has_value() || slot.mDue < *next) && !isAtWork(slot.mTile)) {
            next = slot.mDue;
        }
    }
    return next;
}

void TileSchedule::forget(const SizeMask sizes) {
    for (Slot& slot : mSlots.getSlots()) {
        if (slot.mSizes == 0) {
            continue;
        }
        slot.mAbsent &= ~sizes;
        if ((slot.mSizes & ~sizes) == 0) {
            drop(slot);
        } else {
            slot.mSizes &= ~sizes;
        }
    }
    for (AtWork& work : mAtWork) {
        work.mAbsent &= ~sizes;
    }
}

void TileSchedule::clear() {
    std::ranges::fill(mSlots.getSlots(), Slot{});
    mAtWork.clear();
    mWaiting = 0;
}

TileScheduleStats TileSchedule::getStats(const TimePoint now) const {
    return TileScheduleStats{
        .mWaiting = mWaiting,
        .mDelayed = mWaiting == 0
            ? 0
            : static_cast<std::size_t>(std::ranges::count_if(
                  mSlots.getSlots(), [&](const Slot& slot) { return slot.mSizes != 0 && slot.mDue > now; }
              )),
        .mAtWork = mAtWork.size(),
        .mTaken = mTaken,
    };
}

bool TileSchedule::isAtWork(const TilePosition& tile) const {
    return std::ranges::any_of(mAtWork, [&](const AtWork& work) { return work.mJob.mTile == tile; });
}

bool TileSchedule::isRequired(const TilePosition& tile, const SizeMask absent) const {
    // A job's tile may have left the area since it was taken.
    return absent != 0 && mArea.contains(tile)
        && std::abs(tile.x() - mArea.mCentre.x()) + std::abs(tile.y() - mArea.mCentre.y())
        < mSettings.mRequiredDistance;
}

void TileSchedule::drop(Slot& slot) {
    if (slot.mSizes != 0) {
        --mWaiting;
    }
    slot.mSizes = 0;
    slot.mAbsent = 0;
}
} // namespace Nav
