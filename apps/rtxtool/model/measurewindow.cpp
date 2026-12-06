#include "measurewindow.hpp"

#include <cassert>
#include <format>
#include <string>
#include <string_view>

namespace RtxTool
{
    MeasureWindow::MeasureWindow(
        const std::uint32_t warmup, const std::uint32_t pauseLimit, const bool played, const WorldStands stands)
        : mWarmup(stands == WorldStands::Already ? 1 : warmup)
        , mPauseLimit(pauseLimit)
        , mPlayed(played)
        , mWhole(stands == WorldStands::Already)
    {
        assert((stands == WorldStands::Awaited || warmup == 0) && "a world standing already warmed up before");
    }

    MeasureWindow::Taken MeasureWindow::take(const WindowFrame& frame)
    {
        Taken taken;

        // The world stood whole and the warm-up has run its length since, so this frame opens the
        // measurement.
        if (!mMeasuredFrom.has_value() && mWhole && mWarmedRan == mWarmup)
        {
            mMeasuredFrom = mSeen;
            taken.mOpened = true;
        }

        const bool crossed = mSeen > 0 && frame.mCell != mLastCell;
        mLastCell = frame.mCell;
        ++mSeen;

        taken.mClosed = ClosedSpan{ .mSpend = mPendingSpend.closedBy(frame.mSpend), .mArrived = mPendingArrived };
        taken.mClosedCrossing = mPendingCrossing;
        mPendingSpend = frame.mSpend;
        mPendingArrived = frame.mArrivedMeshes;
        mPendingCrossing = crossed ? std::optional<bool>(frame.mRebuilt) : std::nullopt;

        if (mMeasuredFrom.has_value())
        {
            taken.mOutcome = Outcome::Measured;
            taken.mDrawn = mSeen - *mMeasuredFrom;
            return taken;
        }

        if (frame.mPaused && !mPlayed)
        {
            taken.mFirstPause = mWarmedPaused++ == 0;
            if (mWarmedPaused > mPauseLimit)
                taken.mOutcome = Outcome::PausedTooLong;
            return taken;
        }

        // The frame that stood whole is no frame of the warm-up, which is what a stop asks for after it.
        if (mWhole)
        {
            ++mWarmedRan;
            return taken;
        }

        // **Nearer by either count that a whole frame asks to reach nought**: counted in cells alone, a world whose
        // cells all stood and whose images were still being made, steadily, stalled. A cell nearer brings its own
        // images, so the fewest images are counted from there again.
        const bool cellNearer = mWaited++ == 0 || frame.mLack.mCellsToStand < mUnstood.mCellsToStand;
        const bool imageNearer
            = frame.mLack.mMissing.total() + frame.mLack.mDeferred < mUnstood.mMissing.total() + mUnstood.mDeferred;
        if (cellNearer)
            mUnstood.mCellsToStand = frame.mLack.mCellsToStand;
        if (cellNearer || imageNearer)
        {
            mUnstood.mMissing = frame.mLack.mMissing;
            mUnstood.mDeferred = frame.mLack.mDeferred;
            mStalledMs = 0.0;
        }
        else
            mStalledMs += frame.mSpend.at(Rtx::Timing::Frame);
        mUnstood.mArriving = frame.mLack.mArriving;
        // **A played stop's world stands from its first frame**: the change stood what the game stands for itself
        // (`RunSetup::mStandsAtChange`), and the rest of the reach streams in as the game's does, behind a clock that
        // runs. Held for the whole reach, a window at thirty cells stood still for seconds, its histories reset on
        // every frame of the wait. So it never stalls either.
        mWhole = mPlayed || frame.mLack.isWhole();
        if (mWhole)
            mStoodAt = mSeen;
        else if (mStalledMs > sStallMs)
            taken.mOutcome = Outcome::Stalled;

        return taken;
    }

    std::string describeUnstood(const Rtx::WorldLack& unstood)
    {
        std::string text;
        const auto add = [&](const bool held, const std::string_view part) {
            if (!held)
                return;
            if (!text.empty())
                text += ", ";
            text += part;
        };
        add(unstood.mCellsToStand > 0, std::format("{} cells short", unstood.mCellsToStand));
        const Rtx::MissingResidents& missing = unstood.mMissing;
        add(missing.textures() > 0,
            std::format("{} images still being made ({} on their way, {} come and waiting for room, not yet asked {} "
                        "files, {} bakes and {} composites, and {} made with no room)",
                missing.textures(), missing.mAsked, missing.mArrived, missing.mUnaskedFiles, missing.mUnaskedBakes,
                missing.mUnaskedComposites, missing.mUnaskedForRoom));
        add(missing.mMeshes > 0,
            std::format("{} meshes still being built ({} with no room, {} of them of a large class)", missing.mMeshes,
                missing.mMeshesForRoom, missing.mMeshesForRoomLarge));
        add(unstood.mDeferred > 0,
            std::format("{} images deferred for want of the system's memory", unstood.mDeferred));
        add(unstood.mArriving, "content still arriving");
        return text;
    }

    std::optional<std::uint32_t> MeasureWindow::getMeasuredIndex() const
    {
        if (mMeasuredFrom.has_value())
            return mSeen - *mMeasuredFrom;

        if (mWhole && mWarmedRan == mWarmup)
            return 0u;

        return std::nullopt;
    }
}
