#pragma once

#include <algorithm>
#include <cstdint>

#include <components/rtx/renderer/residency.hpp>

namespace RtxTool
{
    /// **The most a place's frames' residency came to** (`Rtx::ResidencyReport`), frame by frame, where a sample at the
    /// place's end misses what a frame between did: the work a frame issued, the residents short of what they want, and
    /// the arena's slots and bytes, each its own most, with what of the most bytes stood in no slot; the cap its
    /// least; and the frames' work in all.
    struct ResidencyMost
    {
        std::uint32_t mOpsIssued = 0;
        std::uint64_t mBytesUploaded = 0;
        std::uint64_t mBytesCopied = 0;
        std::uint32_t mBelowWant = 0;

        /// Shown textures drawing the stand-in, and shown meshes placing nothing.
        std::uint32_t mStandIns = 0;
        std::uint32_t mMeshesMissing = 0;
        std::uint32_t mStarvedTextures = 0;
        std::uint32_t mStarvedStructures = 0;
        std::uint32_t mSlotsLive = 0;
        std::uint32_t mSlotsRetiring = 0;
        std::uint64_t mBytesHeld = 0;

        /// The blocks the device refused over the place's frames.
        std::uint32_t mBlocksRefused = 0;

        /// The drains given up over the place's frames, and the frames a drain waited on another scene's hand-over.
        std::uint32_t mDrainsAbandoned = 0;
        std::uint32_t mDrainWaitFrames = 0;

        /// The least cap any frame stood under, nought for none taken.
        std::uint64_t mCapBytesLeast = 0;

        /// What of `mBytesHeld` stood in no slot on the frame that held it (`Rtx::SlotCounts::mBytesInSlots`), the
        /// least where several frames held as much: the slack of an arena at its fullest, which is what a rule for
        /// cutting slabs is priced by.
        std::uint64_t mBytesUnusedAtMost = 0;

        /// **What the place's frames issued, uploaded and copied in all**, where the three at the top are one frame's
        /// most: the traffic a place asks of the bus to the device and of the device's own memory. And what of the
        /// uploads brought back a level that had stood (`Rtx::ResidencyReport::mBytesUploadedAgain`).
        std::uint64_t mOpsIssuedInAll = 0;
        std::uint64_t mBytesUploadedInAll = 0;
        std::uint64_t mBytesUploadedAgainInAll = 0;
        std::uint64_t mBytesCopiedInAll = 0;

        /// How many frames it took.
        std::uint32_t mFrames = 0;

        void take(const Rtx::ResidencyReport& report)
        {
            mOpsIssued = std::max(mOpsIssued, report.mOpsIssued);
            mBytesUploaded = std::max(mBytesUploaded, report.mBytesUploaded);
            mBytesCopied = std::max(mBytesCopied, report.mBytesCopied);
            mBelowWant = std::max(mBelowWant, report.mBelowWant);
            const Rtx::MissingResidents& missing = report.mMissingShown;
            mStandIns = std::max(mStandIns, missing.textures());
            mMeshesMissing = std::max(mMeshesMissing, missing.mMeshes);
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
            mBlocksRefused += report.mBlocksRefused;
            mDrainsAbandoned += report.mDrainsAbandoned;
            mDrainWaitFrames += report.mDrainWaitsOnScene ? 1u : 0u;
            mCapBytesLeast = mFrames == 0 ? report.mCapBytes : std::min(mCapBytesLeast, report.mCapBytes);
            mOpsIssuedInAll += report.mOpsIssued;
            mBytesUploadedInAll += report.mBytesUploaded;
            mBytesUploadedAgainInAll += report.mBytesUploadedAgain;
            mBytesCopiedInAll += report.mBytesCopied;
            ++mFrames;
        }
    };
}
