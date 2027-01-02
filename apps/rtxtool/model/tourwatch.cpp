#include "tourwatch.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <apps/openmw/mwrender/rtx/run/framejudge.hpp>
#include <components/measures/constants.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/worldlack.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>

namespace RtxTool {
FindingPlace NoPlaces::read(const std::string_view leg, const std::uint32_t frame, const Rtx::AirClock& /*air*/) {
    return { .mLeg = std::string(leg), .mFrame = frame };
}

TourWatch::TourWatch(const bool paced, Expectations expected)
    : mPaced(paced)
    , mTable(std::move(expected)) {
    // The active grid's cells, which the game keeps active at once, with room for a frame that holds an old grid
    // beside a new one.
    constexpr std::size_t sActiveMost = 2 * (2 * Constants::CellGridRadius + 1) * (2 * Constants::CellGridRadius + 1);
    mActive.reserve(sActiveMost);
    mLastActive.reserve(sActiveMost);
}

void TourWatch::begin(const Stop& stop, const WorldStands stands) {
    mLeg = stop.mPlace.mName;
    mFrame = 0;
    mLastActive.clear();
    mColumns.clear();
    for (const glm::ivec2& cell : stop.mActions.mCovers) {
        if (std::ranges::find(mColumns, cell.x, &ColumnSeen::mColumn) == mColumns.end()) {
            mColumns.push_back(ColumnSeen{ .mColumn = cell.x });
        }
    }
    mMeasured = 0;
    mStoodWhole = stands == WorldStands::Already;
    mPops.reset();
    mLateStands.reset();
    mLevelSteps.reset();
    mHeld.reset();
}

void TourWatch::note(std::optional<Met>& met, const std::uint32_t count, FindingPlaces& places) {
    if (!met.has_value()) {
        met = Met{ .mFirst = readPlace(places), .mCount = 0 };
    }
    met->mCount += count;
}

FindingPlace TourWatch::readPlace(FindingPlaces& places) const {
    FindingPlace place = places.read(mLeg, mFrame, mAir);
    place.mCellsLoaded = mCellsLoaded;
    return place;
}

void TourWatch::add(
    const Vitals::Flag& flag,
    const std::string_view detail,
    FindingPlaces& places,
    const FindingMet& met
) {
    mTable.add(flag, detail, mTable.takesPlace(flag, detail, met.mWorst) ? readPlace(places) : FindingPlace{}, met);
}

void TourWatch::take(const std::span<const Vitals::Incident> raised, FindingPlaces& places) {
    for (const Vitals::Incident& incident : raised) {
        if (mPaced && incident.mFlag == &MWRender::sSlowFrames) {
            continue;
        }
        mDetail = incident.mSubject;
        if (mDetail.empty()) {
            mDetail = mLeg;
        } else if (incident.mFlag->mSaid == Vitals::Said::TenSeconds) {
            mDetail += " on ";
            mDetail += mLeg;
        }
        add(*incident.mFlag, mDetail, places,
            { .mWorst = incident.mWorst, .mTimes = incident.mTimes, .mNote = incident.mNote });
    }
}

void TourWatch::frame(const WatchFrame& frame, FindingPlaces& places) {
    ++mFrame;
    mAir = frame.mAir;

    for (const Rtx::NotFiniteStores& stores : frame.mNotFinite) {
        add(sNotFinite, stores.mKernel, places);
    }

    // How many cells the game made active on this frame: its loads, which run on the frame's own thread.
    mActive.assign(frame.mActiveCells.begin(), frame.mActiveCells.end());
    std::ranges::sort(mActive);
    mCellsLoaded = 0;
    if (!mLastActive.empty()) {
        for (const void* cell : mActive) {
            mCellsLoaded += std::ranges::binary_search(mLastActive, cell) ? 0 : 1;
        }
    }
    std::swap(mActive, mLastActive);

    // Covered where a frame lacked nothing of the world while the player stood in the cell's column: the rows of
    // a leg's band stand in the active grid together.
    if (frame.mStandingColumn.has_value()) {
        if (const auto seen = std::ranges::find(mColumns, *frame.mStandingColumn, &ColumnSeen::mColumn);
            seen != mColumns.end()) {
            seen->take(frame.mLack);
        }
    }

    // **A pop is a cell that came in where it could be seen**, once the leg stood whole: the frames a cut opens
    // with are the wait's.
    if (mStoodWhole && frame.mCellsAdoptedInReach > 0) {
        note(mPops, frame.mCellsAdoptedInReach, places);
    }
    mStoodWhole = mStoodWhole || frame.mLack.isWhole();
    if (const std::optional<Rtx::CrossingHold>& hold = frame.mHeldAtCrossing) {
        if (!mHeld.has_value()) {
            mHeld = Held{};
        }
        if (mHeld->mCount == 0 || hold->mMs > mHeld->mWorstHold.mMs) {
            mHeld->mWorst = readPlace(places);
            mHeld->mWorstHold = *hold;
        }
        if (hold->mNearMs > mHeld->mWorstNear.mNearMs) {
            mHeld->mWorstNear = *hold;
        }
        mHeld->mTotalMs += hold->mMs;
        mHeld->mNearMs += hold->mNearMs;
        ++mHeld->mCount;
        mHeld->mNearCount += hold->mNearMs > 0.0 ? 1 : 0;
    }

    const std::optional<ClosedSpan>& measured = frame.mMeasured;
    if (!measured.has_value()) {
        return;
    }

    ++mMeasured;
    if (frame.mLack.mMissing.mMeshes > 0) {
        note(mLateStands, 1, places);
    }
    if (frame.mLevelSteps > 0) {
        note(mLevelSteps, frame.mLevelSteps, places);
    }
    // As it stood on the screen: a window covered for a minute is no frame of a minute.
    mLongest.offer(
        measured->mSpend.seen(), LongestFrames::Seen{ .mLeg = mLeg, .mFrame = mFrame, .mEndNs = frame.mEndNs }
    );
}

void TourWatch::endLeg(
    const Stop& stop,
    const BenchPlace& place,
    const std::span<const Check> failed,
    FindingPlaces& places
) {
    if (stop.mActions.mSoak == Actions::Soak::First) {
        mFirstPass = SoakFigures::of(place);
    }
    if (stop.mActions.mSoak == Actions::Soak::Again && mFirstPass.has_value()) {
        if (const std::optional<std::string> growth = describeGrowth(*mFirstPass, SoakFigures::of(place))) {
            mTable.add(sGrowth, "the closing leg against the first", readPlace(places), FindingMet{ .mNote = *growth });
        }
    }

    for (const Check check : failed) {
        add(sCheckFailed, checkName(check), places);
    }

    if (mPops.has_value()) {
        mTable.add(
            sPop, mLeg, mPops->mFirst,
            FindingMet{ .mNote
                = std::format("{} cells adopted inside the drawn reach after the leg stood whole", mPops->mCount) }
        );
    }
    if (mLateStands.has_value()) {
        mTable.add(
            sLateStand, mLeg, mLateStands->mFirst,
            FindingMet{
                .mNote = std::format(
                    "{} of {} measured frames drew a placement whose mesh stood nothing", mLateStands->mCount, mMeasured
                ) }
        );
    }
    if (mLevelSteps.has_value()) {
        mTable.add(
            sLevelStep, mLeg, mLevelSteps->mFirst,
            FindingMet{ .mNote
                = std::format("{} textures raised a level in view over the measured frames", mLevelSteps->mCount) }
        );
    }
    if (mHeld.has_value()) {
        mTable.add(
            sHeldAtCrossing, mLeg, mHeld->mWorst,
            FindingMet{ .mWorst = mHeld->mWorstHold.mMs,
                .mNote = std::format(
                    "{} crossings held for their band, {:.0f} ms in all; the longest lacked {} over "
                    "{} covered frames; {} of them {:.0f} ms for what is near{}",
                    mHeld->mCount, mHeld->mTotalMs, describeUnstood(mHeld->mWorstHold.mLacked),
                    mHeld->mWorstHold.mCovers, mHeld->mNearCount, mHeld->mNearMs,
                    mHeld->mNearCount == 0 ? std::string()
                                           : std::format(
                                                 ", the longest {:.1f} ms for {}", mHeld->mWorstNear.mNearMs,
                                                 describeUnstood(mHeld->mWorstNear.mNearLacked)
                                             )
                ) }
        );
    }

    for (const glm::ivec2& cell : stop.mActions.mCovers) {
        const auto seen = std::ranges::find(mColumns, cell.x, &ColumnSeen::mColumn);
        assert(seen != mColumns.end() && "a cell the leg covers whose column the leg did not begin with");
        if (seen->mCoveringFrames == 0) {
            add(sOutrun, std::format("cell {},{} never stood whole while the player was in its column", cell.x, cell.y),
                places, FindingMet{ .mNote = seen->describe() });
        }
    }
}

void TourWatch::ColumnSeen::take(const Rtx::WorldLack& lack) {
    ++mFrames;
    mArrivalFrames += lack.mArriving ? 1u : 0u;
    if (lack.lacksNothing()) {
        ++mCoveringFrames;
        return;
    }
    mCellFrames += lack.mCellsToStand > 0 ? 1u : 0u;
    mMissingFrames += lack.mMissing.total() + lack.mDeferred > 0 ? 1u : 0u;
    mMost = most(mMost, lack);
}

std::string TourWatch::ColumnSeen::describe() const {
    if (mFrames == 0) {
        return "no frame stood in its column";
    }
    // What arrived is counted by its frames, and is nothing a frame lacked.
    Rtx::WorldLack lacked = mMost;
    lacked.mArriving = false;
    return std::format(
        "{} frames in its column, each lacking something: cells on {}, content on {}, and content "
        "arriving on {}; at the most {}",
        mFrames, mCellFrames, mMissingFrames, mArrivalFrames, describeUnstood(lacked)
    );
}

void TourWatch::failLeg(const Stop& stop, const std::string_view why, FindingPlaces& places) {
    add(sLegFailed, std::format("{}: {}", stop.mPlace.mName, why), places);
}

void TourWatch::mark(FindingPlaces& places) {
    add(sMark, std::format("marked on frame {} of {}", mFrame, mLeg), places);
}
} // namespace RtxTool
