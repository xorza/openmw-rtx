#pragma once

#include <algorithm>
#include <cstdint>

#include <components/rtx/residency/missingresidents.hpp>
#include <components/rtx/residency/residency.hpp>

namespace RtxTool
{
    /// **The most a place's frames' residency came to** (`Rtx::ResidencyReport`), frame by frame, where a sample at the
    /// place's end misses what a frame between did: the work a frame issued, the residents short of what they want, and
    /// the arena's slots and bytes, each its own most, with what of the most bytes stood in no slot; and the cap its
    /// least. What the frames issued in all is no most, and is the run's counts' (`Rtx::ResidencyTotals`).
    struct ResidencyMost
    {
        std::uint32_t mOpsIssued = 0;
        std::uint64_t mBytesUploaded = 0;
        std::uint64_t mBytesCopied = 0;
        std::uint32_t mBelowWant = 0;

        /// Shown textures drawing the stand-in, those of them the feed deferred for want of the system's memory, and
        /// shown meshes placing nothing.
        std::uint32_t mStandIns = 0;
        std::uint32_t mDeferredTextures = 0;
        std::uint32_t mMeshesMissing = 0;
        std::uint32_t mStarvedTextures = 0;
        std::uint32_t mStarvedStructures = 0;
        std::uint32_t mSlotsLive = 0;
        std::uint32_t mSlotsRetiring = 0;
        std::uint64_t mBytesHeld = 0;

        /// The least cap any frame stood under, nought for none taken.
        std::uint64_t mCapBytesLeast = 0;

        /// What of `mBytesHeld` stood in no slot on the frame that held it (`Rtx::SlotCounts::mBytesInSlots`), the
        /// least where several frames held as much: the slack of an arena at its fullest, which is what a rule for
        /// cutting slabs is priced by.
        std::uint64_t mBytesUnusedAtMost = 0;

        /// How many frames it took.
        std::uint32_t mFrames = 0;

        /// One frame's report, and what the world lacked at its hand-over.
        void take(const Rtx::ResidencyReport& report, const Rtx::SceneLack& lack)
        {
            mOpsIssued = std::max(mOpsIssued, report.mOpsIssued);
            mBytesUploaded = std::max(mBytesUploaded, report.mBytesUploaded);
            mBytesCopied = std::max(mBytesCopied, report.mBytesCopied);
            mBelowWant = std::max(mBelowWant, report.mBelowWant);
            mStandIns = std::max(mStandIns, lack.mShown.textures() + lack.mDeferredTextures);
            mDeferredTextures = std::max(mDeferredTextures, lack.mDeferredTextures);
            mMeshesMissing = std::max(mMeshesMissing, lack.mShown.mMeshes);
            mStarvedTextures = std::max(mStarvedTextures, report.mStarvedTextures);
            mStarvedStructures = std::max(mStarvedStructures, report.mStarvedStructures);
            mSlotsLive = std::max(mSlotsLive, report.mSlots.mSlotsLive);
            mSlotsRetiring = std::max(mSlotsRetiring, report.mSlots.mSlotsRetiring);
            const std::uint64_t unused = report.mSlots.mBytesHeld - report.mSlots.mBytesInSlots;
            if (mFrames == 0 || report.mSlots.mBytesHeld > mBytesHeld)
                mBytesUnusedAtMost = unused;
            else if (report.mSlots.mBytesHeld == mBytesHeld)
                mBytesUnusedAtMost = std::min(mBytesUnusedAtMost, unused);
            mBytesHeld = std::max(mBytesHeld, report.mSlots.mBytesHeld);
            mCapBytesLeast = mFrames == 0 ? report.mCapBytes : std::min(mCapBytesLeast, report.mCapBytes);
            ++mFrames;
        }
    };
}
