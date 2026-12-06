#pragma once

#include <vulkan/vulkan_core.h>

namespace Rtx
{
    /// What the content arena's cap is made of, each in the driver's unit, bytes of the video heap.
    struct CapTerms
    {
        /// What the heap's budget allows this process, held to a run's limit and the system's bound.
        VkDeviceSize mBudgetBytes = 0;

        /// What the driver says the process holds of the heap, and what of that the process has let go of and the
        /// driver still counts: the buried blocks of their own, which go back as their frames are done.
        VkDeviceSize mUsedBytes = 0;
        VkDeviceSize mLetGoBytes = 0;

        /// What the arena's own blocks hold.
        VkDeviceSize mContentBytes = 0;

        /// What the frame's targets hold with what stands for them outside this allocator, and the reserve the
        /// running mode's take.
        VkDeviceSize mFrameHeldBytes = 0;
        VkDeviceSize mFrameReserveBytes = 0;

        /// The largest next growth one essential table owes.
        VkDeviceSize mLargestOwedBytes = 0;

        /// The chunk kept for what moves.
        VkDeviceSize mTransitBytes = 0;
    };

    /// What the frame's reserve has beyond what stands for it, and the largest growth an essential table owes: the
    /// `gap` and the `owed` of the arena's cap.
    constexpr VkDeviceSize owedOutsideOf(const CapTerms& terms)
    {
        const VkDeviceSize gap
            = terms.mFrameReserveBytes > terms.mFrameHeldBytes ? terms.mFrameReserveBytes - terms.mFrameHeldBytes : 0;
        return gap + terms.mLargestOwedBytes;
    }

    /// **The content arena's cap** (`docs/architecture.md`, "The arena's cap"): what the budget leaves of everything
    /// the process holds outside the arena, as it stands, less what that owes and the chunk kept for what moves.
    /// Nought where they come to more than the budget. The formula alone, numbers in and a number out, so it is
    /// held on any machine.
    constexpr VkDeviceSize contentCapOf(const CapTerms& terms)
    {
        const VkDeviceSize held = terms.mUsedBytes > terms.mLetGoBytes ? terms.mUsedBytes - terms.mLetGoBytes : 0;
        const VkDeviceSize outside = held > terms.mContentBytes ? held - terms.mContentBytes : 0;
        const VkDeviceSize spoken = outside + owedOutsideOf(terms) + terms.mTransitBytes;
        return terms.mBudgetBytes > spoken ? terms.mBudgetBytes - spoken : 0;
    }
}
