#include "memorybudget.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>

namespace Rtx
{
    void MemoryBudget::reserveFrame(const VkDeviceSize bytes)
    {
        mThread.check();
        mFrameReserve = bytes;
    }

    VkDeviceSize MemoryBudget::getFrameReserve() const
    {
        mThread.check();
        return mFrameReserve;
    }

    void MemoryBudget::holdOutside(const VkDeviceSize bytes)
    {
        mThread.check();
        mHeldOutside = bytes;
    }

    void MemoryBudget::limit(const std::optional<VkDeviceSize> bytes)
    {
        mThread.check();
        mLimit = bytes;
        mAllocator.setBlockLimit(bytes.value_or(std::numeric_limits<VkDeviceSize>::max()));
    }

    void MemoryBudget::setSystemBound(const std::optional<VkDeviceSize> bound)
    {
        mThread.check();
        mSystemBound = bound;
    }

    std::optional<VkDeviceSize> MemoryBudget::getSystemHeld() const
    {
        mThread.check();
        if (!mAllocator.isUnified())
            return std::nullopt;
        return mAllocator.readVideoHeap().mUsedBytes;
    }

    VkDeviceSize MemoryBudget::heldTo(const VkDeviceSize budget) const
    {
        return std::min({ budget, mLimit.value_or(budget), mSystemBound.value_or(budget) });
    }

    CapTerms MemoryBudget::terms(const VkDeviceSize transitBytes) const
    {
        // The arena's blocks first and the driver's usage after: a block the arena's thread makes between the two is
        // counted outside the arena for a frame, which lowers the cap, where the other order raised it.
        const std::uint32_t heap = mAllocator.getVideoHeap();
        const VkDeviceSize content = mAllocator.getHeld(heap, MemoryUse::Content);
        const MemoryAllocator::VideoHeap video = mAllocator.readVideoHeap();
        return CapTerms{
            .mBudgetBytes = heldTo(video.mBudgetBytes),
            .mUsedBytes = video.mUsedBytes,
            .mLetGoBytes = video.mLetGoBytes,
            .mContentBytes = content,
            .mFrameHeldBytes = mAllocator.getHeld(heap, MemoryUse::Frame) + mHeldOutside,
            .mFrameReserveBytes = mFrameReserve,
            .mLargestOwedBytes = mAllocator.getLargestOwed(),
            .mTransitBytes = transitBytes,
        };
    }

    VideoBudget MemoryBudget::getVideoBudget() const
    {
        mThread.check();

        // **What the process has let go of is not held**: the driver counts a block buried until its frames are done,
        // which goes back once they are. Counted, a table made again would hold the arena's cap down by its last size
        // for the frames in flight.
        const CapTerms now = terms(0);
        return VideoBudget{ .mBudget = now.mBudgetBytes,
            .mHeld = now.mUsedBytes > now.mLetGoBytes ? now.mUsedBytes - now.mLetGoBytes : 0 };
    }

    VkDeviceSize MemoryBudget::getOwedOutside() const
    {
        mThread.check();
        return owedOutsideOf(terms(0));
    }

    VkDeviceSize MemoryBudget::contentCap(const VkDeviceSize transitBytes) const
    {
        mThread.check();
        return contentCapOf(terms(transitBytes));
    }

    MemoryReport MemoryBudget::report() const
    {
        mThread.check();
        MemoryReport out = mAllocator.reportHeaps();

        // The limit and the system's bound laid over what the driver states, the bound over the video heap alone.
        if (mAllocator.hasBudget())
            for (std::uint32_t heap = 0; heap < out.mHeapCount; ++heap)
            {
                HeapUse& use = out.mHeaps[heap];
                use.mBudget = heap == mAllocator.getVideoHeap() ? heldTo(use.mBudget)
                                                                : std::min(use.mBudget, mLimit.value_or(use.mBudget));
            }

        const std::uint32_t video = mAllocator.getVideoHeap();
        out.mUses = MemoryUses{ .mFrame = mAllocator.getHeld(video, MemoryUse::Frame) + mHeldOutside,
            .mFrameReserve = mFrameReserve,
            .mEssential = mAllocator.getHeld(video, MemoryUse::Essential),
            .mEssentialGrowth = mAllocator.getLargestOwed(),
            .mContent = mAllocator.getHeld(video, MemoryUse::Content) };
        return out;
    }
}
