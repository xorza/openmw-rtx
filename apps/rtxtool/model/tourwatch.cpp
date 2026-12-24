#include "tourwatch.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <components/misc/constants.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/worldlack.hpp>
#include <components/rtx/scene/refusals.hpp>
#include <components/rtx/scene/scenedesc.hpp>

namespace RtxTool
{
    namespace
    {
        /// How much longer than the frame before a slow frame takes to be a hitch: Unreal's
        /// `t.HitchVersusNonHitchRatio`, so a slow stretch is one hitch and not a hundred.
        constexpr double sHitchRatio = 1.5;

        constexpr std::array<std::string_view, Rtx::sRefusedKinds> sRefusedNames{ "a mesh", "a model", "a texture",
            "a sky layer", "a moon", "a lamp", "an emitter", "an emitter's sprites", "a surface's state" };
    }

    TourWatch::TourWatch(const float stepSeconds, const bool paced, Expectations expected)
        : mBudgetMs(static_cast<double>(stepSeconds) * 1000.0)
        , mPaced(paced)
        , mTable(std::move(expected))
    {
        // The active grid's cells, which the game keeps active at once, with room for a frame that holds an old grid
        // beside a new one.
        constexpr std::size_t sActiveMost
            = 2 * (2 * Constants::CellGridRadius + 1) * (2 * Constants::CellGridRadius + 1);
        mActive.reserve(sActiveMost);
        mLastActive.reserve(sActiveMost);
    }

    void TourWatch::begin(const Stop& stop, const WorldStands stands)
    {
        mLeg = stop.mPlace.mName;
        mFrame = 0;
        mLastMs = 0.0;
        mLastActive.clear();
        mColumns.clear();
        for (const osg::Vec2i& cell : stop.mActions.mCovers)
            if (std::ranges::find(mColumns, cell.x(), &ColumnSeen::mColumn) == mColumns.end())
                mColumns.push_back(ColumnSeen{ .mColumn = cell.x() });
        mSlow = 0;
        mMeasured = 0;
        mStandInFrames = 0;
        mStandInsMost = 0;
        mStandInFirst.reset();
        mBelowWantRun = 0;
        mBelowWantLongest = 0;
        mBelowWantAt.reset();
        mStoodWhole = stands == WorldStands::Already;
        mPops.reset();
        mLateStands.reset();
        mLevelSteps.reset();
        mHeld.reset();
        mSlowWorstMs = 0.0;
        mSlowWorst.reset();
    }

    void TourWatch::note(std::optional<Met>& met, const std::uint32_t count, FindingPlaces& places)
    {
        if (!met.has_value())
            met = Met{ .mFirst = places.read(mLeg, mFrame, mAir), .mCount = 0 };
        met->mCount += count;
    }

    void TourWatch::add(
        const FindingKind kind, const std::string_view detail, FindingPlaces& places, const FindingMet& met)
    {
        if (mTable.takesPlace(kind, detail, met.mMs))
            mTable.add(kind, detail, places.read(mLeg, mFrame, mAir), met);
        else
            mTable.count(kind, detail, met.mMs);
    }

    void TourWatch::addHitch(const HitchMet& hitch, FindingPlaces& places)
    {
        const double frameMs = hitch.mSpan.mSpend.at(Rtx::Timing::Frame);
        describeHitchKey(mHitch, mLeg, hitch.mSpan.mSpend);
        if (!mTable.takesPlace(FindingKind::Hitch, mHitch, frameMs))
        {
            mTable.count(FindingKind::Hitch, mHitch, frameMs);
            return;
        }
        mTable.add(FindingKind::Hitch, mHitch, places.read(mLeg, mFrame, mAir),
            FindingMet{ .mMs = frameMs, .mNote = describeHitch(hitch) });
    }

    void TourWatch::frame(const WatchFrame& frame, FindingPlaces& places)
    {
        ++mFrame;
        mAir = frame.mAir;
        mLog.at(mLeg, mFrame);

        for (const Rtx::NotFiniteStores& stores : frame.mNotFinite)
            add(FindingKind::NotFinite, stores.mKernel, places);

        // **Each new refusal by its kind and its name**, as the log names it, so an expected one is told apart from
        // another of its kind (`Expectations`). A scene made again begins its record from nothing.
        const std::span<const Rtx::Refusal> met = frame.mScene.refusals().getMet();
        if (met.size() < mRefusalsRead)
            mRefusalsRead = 0;
        for (const Rtx::Refusal& refusal : met.subspan(mRefusalsRead))
        {
            const std::string_view kind = sRefusedNames[static_cast<std::size_t>(refusal.mKind)];
            add(FindingKind::Refused,
                refusal.mName.empty() ? std::format("{}: {}", kind, refusal.mWhy)
                                      : std::format("{} \"{}\": {}", kind, refusal.mName, refusal.mWhy),
                places);
        }
        mRefusalsRead = met.size();

        // How many cells the game made active on this frame: its loads, which run on the frame's own thread.
        mActive.assign(frame.mActiveCells.begin(), frame.mActiveCells.end());
        std::ranges::sort(mActive);
        std::size_t loaded = 0;
        if (!mLastActive.empty())
            for (const void* cell : mActive)
                loaded += std::ranges::binary_search(mLastActive, cell) ? 0 : 1;
        std::swap(mActive, mLastActive);

        // Covered where a frame lacked nothing of the world while the player stood in the cell's column: the rows of
        // a leg's band stand in the active grid together.
        if (frame.mStandingColumn.has_value())
            if (const auto seen = std::ranges::find(mColumns, *frame.mStandingColumn, &ColumnSeen::mColumn);
                seen != mColumns.end())
                seen->take(frame.mLack);

        // **A pop is a cell that came in where it could be seen**, once the leg stood whole: the frames a cut opens
        // with are the wait's.
        if (mStoodWhole && frame.mCellsAdoptedInReach > 0)
            note(mPops, frame.mCellsAdoptedInReach, places);
        mStoodWhole = mStoodWhole || frame.mLack.isWhole();
        if (const std::optional<Rtx::CrossingHold>& hold = frame.mHeldAtCrossing)
        {
            if (!mHeld.has_value())
                mHeld = Held{};
            if (mHeld->mCount == 0 || hold->mMs > mHeld->mWorstHold.mMs)
            {
                mHeld->mWorst = places.read(mLeg, mFrame, mAir);
                mHeld->mWorstHold = *hold;
            }
            if (hold->mNearMs > mHeld->mWorstNear.mNearMs)
                mHeld->mWorstNear = *hold;
            mHeld->mTotalMs += hold->mMs;
            mHeld->mNearMs += hold->mNearMs;
            ++mHeld->mCount;
            mHeld->mNearCount += hold->mNearMs > 0.0 ? 1 : 0;
        }

        const std::optional<ClosedSpan>& measured = frame.mMeasured;
        if (!measured.has_value())
            return;

        ++mMeasured;
        if (const std::uint32_t standIns = frame.mLack.standIns(); standIns > 0)
        {
            if (mStandInFrames++ == 0)
                mStandInFirst = places.read(mLeg, mFrame, mAir);
            mStandInsMost = std::max(mStandInsMost, standIns);
        }
        if (frame.mLack.mMissing.mMeshes > 0)
            note(mLateStands, 1, places);
        if (frame.mLevelSteps > 0)
            note(mLevelSteps, frame.mLevelSteps, places);
        mBelowWantRun = frame.mBelowWant > 0 ? mBelowWantRun + 1 : 0;
        if (mBelowWantRun > mBelowWantLongest)
        {
            mBelowWantLongest = mBelowWantRun;
            if (mBelowWantRun == sBelowWantFramesMost + 1)
                mBelowWantAt = places.read(mLeg, mFrame, mAir);
        }

        // As it stood on the screen: a window covered for a minute is no frame of a minute.
        const ClosedSpan seen{ .mSpend = measured->mSpend.seen(), .mArrived = measured->mArrived };
        const double frameMs = seen.mSpend.at(Rtx::Timing::Frame);
        mLongest.offer(seen.mSpend, LongestFrames::Seen{ .mLeg = mLeg, .mFrame = mFrame, .mEndNs = frame.mEndNs });
        if (frameMs > mBudgetMs)
        {
            ++mSlow;
            // Where the worst stood, taken only where a slow frame is a finding: a paced run's are the limiter's.
            if (!mPaced && frameMs > mSlowWorstMs)
            {
                mSlowWorstMs = frameMs;
                mSlowWorst = places.read(mLeg, mFrame, mAir);
            }
            // **Whose it was, said**: `update` is the game's own work between two frames, and a frame the game made
            // cells active on is one it loaded them on.
            if (mLastMs > 0.0 && frameMs > sHitchRatio * mLastMs)
                addHitch(
                    HitchMet{ .mSpan = seen,
                        .mLastMs = mLastMs,
                        .mLoaded = loaded,
                        .mHeldMs = frame.mHeldAtCrossing.has_value() ? std::optional<double>(frame.mHeldAtCrossing->mMs)
                                                                     : std::nullopt },
                    places);
        }
        mLastMs = frameMs;
    }

    void TourWatch::endLeg(
        const Stop& stop, const BenchPlace& place, const std::span<const Check> failed, FindingPlaces& places)
    {
        drainLog();
        if (stop.mActions.mSoak == Actions::Soak::First)
            mFirstPass = SoakFigures::of(place);
        if (stop.mActions.mSoak == Actions::Soak::Again && mFirstPass.has_value())
            if (const std::optional<std::string> growth = describeGrowth(*mFirstPass, SoakFigures::of(place)))
                mTable.add(FindingKind::Growth, "the closing leg against the first", places.read(mLeg, mFrame, mAir),
                    FindingMet{ .mNote = *growth });

        for (const Check check : failed)
            add(FindingKind::CheckFailed, checkName(check), places);

        const ResidencyMost& residency = place.mPeak.mResidency;
        if (residency.mStarvedTextures + residency.mStarvedStructures > 0)
            add(FindingKind::Starved,
                std::format("{}: {} textures and {} meshes fitted nowhere at their floors, at the most", mLeg,
                    residency.mStarvedTextures, residency.mStarvedStructures),
                places);
        if (mStandInFrames > 0 && mStandInFirst.has_value())
            mTable.add(FindingKind::StandInDrawn, mLeg, *mStandInFirst,
                FindingMet{ .mNote = std::format("{} of {} measured frames drew a stand-in, {} textures at the most",
                                mStandInFrames, mMeasured, mStandInsMost) });
        if (mBelowWantLongest > sBelowWantFramesMost && mBelowWantAt.has_value())
            mTable.add(FindingKind::BelowWant, mLeg, *mBelowWantAt,
                FindingMet{ .mNote
                    = std::format("a shown texture below its want for {} measured frames on end", mBelowWantLongest) });

        if (mPops.has_value())
            mTable.add(FindingKind::Pop, mLeg, mPops->mFirst,
                FindingMet{ .mNote = std::format(
                                "{} cells adopted inside the drawn reach after the leg stood whole", mPops->mCount) });
        if (mLateStands.has_value())
            mTable.add(FindingKind::LateStand, mLeg, mLateStands->mFirst,
                FindingMet{ .mNote = std::format("{} of {} measured frames drew a placement whose mesh stood nothing",
                                mLateStands->mCount, mMeasured) });
        if (mLevelSteps.has_value())
            mTable.add(FindingKind::LevelStep, mLeg, mLevelSteps->mFirst,
                FindingMet{ .mNote = std::format(
                                "{} textures raised a level in view over the measured frames", mLevelSteps->mCount) });
        if (mHeld.has_value())
            mTable.add(FindingKind::HeldAtCrossing, mLeg, mHeld->mWorst,
                FindingMet{ .mMs = mHeld->mWorstHold.mMs,
                    .mNote
                    = std::format("{} crossings held for their band, {:.0f} ms in all; the longest lacked {} over "
                                  "{} covered frames; {} of them {:.0f} ms for what is near{}",
                        mHeld->mCount, mHeld->mTotalMs, describeUnstood(mHeld->mWorstHold.mLacked),
                        mHeld->mWorstHold.mCovers, mHeld->mNearCount, mHeld->mNearMs,
                        mHeld->mNearCount == 0
                            ? std::string()
                            : std::format(", the longest {:.1f} ms for {}", mHeld->mWorstNear.mNearMs,
                                  describeUnstood(mHeld->mWorstNear.mNearLacked))) });

        if (!mPaced && mSlow > 0 && mSlowWorst.has_value())
        {
            const std::string figures
                = std::format("{} of {} frames over the {:.1f} ms budget", mSlow, mMeasured, mBudgetMs);
            mTable.add(FindingKind::SlowFrames, mLeg, *mSlowWorst, FindingMet{ .mMs = mSlowWorstMs, .mNote = figures });
        }

        for (const osg::Vec2i& cell : stop.mActions.mCovers)
        {
            const auto seen = std::ranges::find(mColumns, cell.x(), &ColumnSeen::mColumn);
            assert(seen != mColumns.end() && "a cell the leg covers whose column the leg did not begin with");
            if (seen->mCoveringFrames == 0)
                add(FindingKind::Outrun,
                    std::format("cell {},{} never stood whole while the player was in its column", cell.x(), cell.y()),
                    places, FindingMet{ .mNote = seen->describe() });
        }
    }

    void TourWatch::ColumnSeen::take(const Rtx::WorldLack& lack)
    {
        ++mFrames;
        mArrivalFrames += lack.mArriving ? 1u : 0u;
        if (lack.lacksNothing())
        {
            ++mCoveringFrames;
            return;
        }
        mCellFrames += lack.mCellsToStand > 0 ? 1u : 0u;
        mMissingFrames += lack.mMissing.total() + lack.mDeferred > 0 ? 1u : 0u;
        mMost = most(mMost, lack);
    }

    std::string TourWatch::ColumnSeen::describe() const
    {
        if (mFrames == 0)
            return "no frame stood in its column";
        // What arrived is counted by its frames, and is nothing a frame lacked.
        Rtx::WorldLack lacked = mMost;
        lacked.mArriving = false;
        return std::format(
            "{} frames in its column, each lacking something: cells on {}, content on {}, and content "
            "arriving on {}; at the most {}",
            mFrames, mCellFrames, mMissingFrames, mArrivalFrames, describeUnstood(lacked));
    }

    void TourWatch::failLeg(const Stop& stop, const std::string_view why, FindingPlaces& places)
    {
        drainLog();
        add(FindingKind::LegFailed, std::format("{}: {}", stop.mPlace.mName, why), places);
    }

    void TourWatch::mark(FindingPlaces& places)
    {
        add(FindingKind::Mark, std::format("marked on frame {} of {}", mFrame, mLeg), places);
    }
}
