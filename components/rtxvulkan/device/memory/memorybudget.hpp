#pragma once

#include <optional>

#include <vulkan/vulkan_core.h>

#include <components/rtx/renderer/memoryreport.hpp>
#include <components/rtx/threads/ownedby.hpp>

#include "contentcap.hpp"
#include "memory.hpp"

namespace Rtx
{
    /// **What the device's thread decides of the video heap**: the limit a run holds it to, the bound the host's
    /// sampler holds it to, what the frame reserves and what stands for it outside the allocator, and from them the
    /// content arena's cap. Apart from the allocator, which every thread takes memory from: these are written once a
    /// frame or a change of mode and read by nothing off the device's thread, which each member asserts. What another
    /// thread needs of them, the arena's refusing a block past the limit, the allocator keeps as one atomic
    /// (`MemoryAllocator::setBlockLimit`).
    class MemoryBudget
    {
    public:
        explicit MemoryBudget(MemoryAllocator& allocator)
            : mAllocator(allocator)
        {
        }

        MemoryBudget(const MemoryBudget&) = delete;
        MemoryBudget& operator=(const MemoryBudget&) = delete;
        ~MemoryBudget() = default;

        /// Keeps room on the video heap for the frame's targets to be made at `bytes`, what the running mode's take:
        /// the arena's cap stands where that, and not only what the targets hold now, still fits (`getOwedOutside`).
        /// Asked by each change of mode.
        void reserveFrame(VkDeviceSize bytes);

        /// What `reserveFrame` was last told.
        VkDeviceSize getFrameReserve() const;

        /// Says the frame holds `bytes` on the video heap that something else allocated on this device
        /// — DLSS's feature, which NGX allocates — and which the driver's usage counts once made: frame
        /// memory held, so a reserve that counts it is not owed it twice. Replaces what was said before.
        void holdOutside(VkDeviceSize bytes);

        /// Holds every heap to `bytes` where the driver states more, or to the driver's word where nothing: for a run
        /// that asks what a smaller card does, and for a test that drives content past the room. The arena's cap moves
        /// with it and essential memory does not, which is never refused.
        void limit(std::optional<VkDeviceSize> bytes);

        /// What the host's sampler holds the device to, on a device whose memory is the system's
        /// (`Resource::SystemShare`); nothing leaves it to its driver's word.
        void setSystemBound(std::optional<VkDeviceSize> bound);

        /// What the device holds of its content's heap where that heap is the system's memory, nothing on a device with
        /// memory of its own: what the host's sampler takes the device's share from (`Resource::MemoryArbiter`).
        std::optional<VkDeviceSize> getSystemHeld() const;

        /// What the video heap's budget allows this process, as the driver states it and `limit` and the system's
        /// bound hold it, and what the process holds of the heap: the driver's usage less what is buried, which goes
        /// back as its frames are done. What the arena's cap is read from.
        VideoBudget getVideoBudget() const;

        /// **What the heap owes beyond what it holds, outside the content arena**: what the frame's reserve has beyond
        /// what its targets and what the upscaler's runtime holds, and the largest growth one essential table owes —
        /// the `gap` and the `owed` of the arena's cap (`docs/architecture.md`, "The arena's cap").
        VkDeviceSize getOwedOutside() const;

        /// **The content arena's cap** (`contentCapOf`), over this allocator's own figures: the arena's blocks are
        /// what `Content` holds, counted as each is made and freed, and what is taken off the driver's usage as let
        /// go is the buried blocks of their own on this heap, which is what that usage still counts. Read once a
        /// frame, after `MemoryAllocator::refreshBudget`.
        VkDeviceSize contentCap(VkDeviceSize transitBytes) const;

        /// Every heap of the device, what the allocator took out of each, and what the driver says is left under
        /// the limit and the system's bound, with the video heap's memory by use.
        MemoryReport report() const;

    private:
        /// The cap's terms as they stand, with `transitBytes` for what moves.
        CapTerms terms(VkDeviceSize transitBytes) const;

        /// `budget` held to the limit and the system's bound, whichever are less.
        VkDeviceSize heldTo(VkDeviceSize budget) const;

        OwnedBy mThread;
        MemoryAllocator& mAllocator;

        std::optional<VkDeviceSize> mLimit;
        std::optional<VkDeviceSize> mSystemBound;
        VkDeviceSize mFrameReserve = 0;

        /// What `holdOutside` was last told.
        VkDeviceSize mHeldOutside = 0;
    };
}
