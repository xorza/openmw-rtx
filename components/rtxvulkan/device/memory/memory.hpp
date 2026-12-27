#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include <vulkan/vulkan_core.h>

#include <components/rtx/containers/retiring.hpp>
#include <components/rtx/renderer/memoryreport.hpp>

#include "largestowed.hpp"

struct VmaAllocation_T;
struct VmaAllocator_T;

namespace Rtx
{
    class LogicalDevice;
    class Timeline;

    class MemoryAllocator;

    /// The memory types a request for `required` is placed in, as a mask of type indices: those whose
    /// placement — device-local, host-visible, coherent, cached — is exactly the request's, where the device
    /// has any, and otherwise every one that has what the request asks. Never AMD's device-coherent or
    /// uncached types, nor protected or lazily allocated ones, which no request here asks for.
    ///
    /// **Stated in the request rather than left to the order the driver lists its types in**: the library
    /// takes the first type that has what is asked, so staging would be write-combined system memory only
    /// where a driver lists that type before its window, and one that listed the window first would put
    /// every staging block in a window of 246 MiB. Nought where no type has what is asked.
    std::uint32_t memoryTypesFor(const VkPhysicalDeviceMemoryProperties& memory, VkMemoryPropertyFlags required);

    /// Where content — every structure and every texture — may be placed: the types `memoryTypesFor` names for video
    /// memory alone, and the heap the first stands on, whose budget content's cap is measured against. **Every such
    /// type, and not the first**: RADV lists a second that buffers alone take, so the arena's structures may stand in
    /// another type than its images (`ContentArena`).
    struct ContentTypes
    {
        std::uint32_t mTypes = 0;
        std::uint32_t mHeap = 0;
    };

    /// `ContentTypes` of a device. Throws `Unsupported` where no type is video memory alone.
    ContentTypes contentTypesOf(const VkPhysicalDeviceMemoryProperties& memory);

    /// What a range of memory is for: what a report counts it as, and the priority a driver that runs short evicts it
    /// by.
    enum class MemoryUse : std::uint8_t
    {
        /// The frame's targets, which a change of mode makes again at its new extents. Made again only once the old
        /// are gone (`VulkanRenderer::createTargets`), so what they hold is counted once, and room is kept for the
        /// running mode's (`MemoryBudget::reserveFrame`). Never refused here.
        Frame,

        /// What the frame cannot go without besides its targets: its tables, and the geometry every hit reads.
        /// Nothing stands in for one, so it is never refused here, and a device that refuses it is the end of the
        /// renderer.
        Essential,

        /// The content arena's blocks (`ContentArena`), which residency cuts into slots: what a device that has no
        /// room for one refuses (`MemoryAllocator::takeBlock`).
        Content,
    };

    inline constexpr std::size_t sMemoryUses = static_cast<std::size_t>(MemoryUse::Content) + 1;

    /// **The block the library shares among the ranges it places**, the frame's and the essential tables': sixty-four
    /// megabytes, against the library's quarter of a gigabyte, so the unused tail of a type's last block is a quarter
    /// of the library's. Past half of one, a range is given memory of its own. The content arena's chunks are as
    /// long (`SlotLayout::mChunkBytes`), each an allocation of its own (`takeBlock`), and a structure's buffer of this
    /// size is what the arena asks the driver its memory types by.
    inline constexpr VkDeviceSize sContentBlockBytes = 64 * 1024 * 1024;

    /// What `use` is called in a message: "frame", "essential", "content".
    std::string_view nameOf(MemoryUse use);

    /// **What a refused `take` says**: the library's answer, the bytes, the use and the resource it
    /// was for, then every heap as `describeMemory` reads them. Out of memory names its subject and
    /// how full the card was, where the call alone said nothing of either.
    std::string describeRefusedTake(
        VkResult result, VkDeviceSize bytes, MemoryUse use, std::string_view name, const MemoryReport& report);

    /// What `VK_EXT_memory_priority` is told of the memory a use takes: the order a driver that runs short evicts it
    /// in, lowest first. **The one statement of the priorities.** **Memory nothing stands in for stands at a half**,
    /// the library's priority for every block outside a pool, so a target big enough for an allocation of its own
    /// stands where a table in a shared block stands. **Content stands at a quarter**: what rests is residency's to
    /// let go of, and goes before what the frame cannot go without.
    constexpr float memoryPriorityOf(const MemoryUse use)
    {
        return use == MemoryUse::Content ? 0.25f : 0.5f;
    }

    /// A range of one device allocation, and the allocator that hands it back. Not an allocation
    /// of its own: one `vkAllocateMemory` per image was 1554 for the cell the game starts in, most
    /// for a companion of two kilobytes; sub-allocated, that cell takes a couple of dozen.
    ///
    /// **Buried as it goes**, as `Owned` is: a range let go or assigned over waits in its allocator, which gives it
    /// back once every submit made so far and the next has run, so no owner frees memory under a frame in flight by
    /// forgetting to bury it.
    class DeviceMemory
    {
    public:
        DeviceMemory() = default;
        ~DeviceMemory();

        DeviceMemory(const DeviceMemory&) = delete;
        DeviceMemory& operator=(const DeviceMemory&) = delete;

        /// Written out, because a moved-from range must stop naming the allocation. Everything else
        /// here empties itself; a range the source still described would be given back twice.
        DeviceMemory(DeviceMemory&& other) noexcept;
        DeviceMemory& operator=(DeviceMemory&& other) noexcept;

        VkDeviceMemory getHandle() const { return mHandle; }

        VkDeviceSize getOffset() const { return mOffset; }

        /// How long the range is: what letting it go gives back where the library places another.
        VkDeviceSize getSize() const { return mSize; }

        /// This range, mapped, or null where the memory is not host-visible. Mapped for as long as
        /// the range stands, and memory need not be unmapped before it is freed.
        void* map() const { return mMapped; }

    private:
        friend class MemoryAllocator;

        /// Where a range stands and what it is counted as.
        struct Standing
        {
            std::uint32_t mHeap = 0;
            MemoryUse mUse = MemoryUse::Essential;

            /// An allocation of its own, which the driver's usage counts until it is freed, a burial included: a range
            /// of a shared block leaves that figure only as its block goes.
            bool mOwnBlock = false;
        };

        DeviceMemory(MemoryAllocator* owner, VmaAllocation_T* allocation, VkDeviceMemory handle, VkDeviceSize offset,
            void* mapped, VkDeviceSize size, const Standing& standing);

        /// Leaves the range with its allocator until nothing reads it, where it holds one (`MemoryAllocator::retire`).
        void bury();

        /// Gives the range back at once, where it holds one: the allocator's, once nothing reads it.
        void releaseNow();

        MemoryAllocator* mOwner = nullptr;
        VmaAllocation_T* mAllocation = nullptr;
        VkDeviceMemory mHandle = VK_NULL_HANDLE;
        VkDeviceSize mOffset = 0;
        void* mMapped = nullptr;

        /// What the range counts for in `MemoryAllocator::getHeld`, taken off again as it goes.
        VkDeviceSize mSize = 0;
        Standing mStanding;

        /// Whether it waits in its allocator, counted among what the process has let go of where it is a block of its
        /// own (`MemoryBudget::getVideoBudget`).
        bool mBuried = false;
    };

    /// The video heap's budget for this process, which the driver states as what is free and what the process holds
    /// together, and what the process holds of the heap and keeps (`MemoryBudget::getVideoBudget`).
    struct VideoBudget
    {
        VkDeviceSize mBudget = 0;
        VkDeviceSize mHeld = 0;
    };

    /// The extensions of the device's memory that were enabled, which the allocator works with.
    struct MemoryExtensions
    {
        /// `VK_EXT_memory_budget`. Optional, because a driver without it only leaves the arena's cap
        /// on the library's own estimate — four fifths of each heap, less what it holds itself —
        /// and the report without its budget.
        bool mBudget = false;

        /// `VK_EXT_memory_priority`. Content then goes below what the frame holds, so a driver
        /// moving video memory out under pressure moves structures and textures first; without it
        /// every allocation is one priority.
        bool mPriority = false;

        /// `VK_AMD_device_coherent_memory`, which the uncached buffer markers are placed in
        /// (`BufferKind::Markers`); nothing else is.
        bool mDeviceCoherent = false;
    };

    /// Every `vkAllocateMemory` the renderer holds, and the ranges of them nothing is using: Vulkan Memory
    /// Allocator behind a face of this fork's own, so that a buffer and an image ask for room the same way
    /// and a report reads one set of figures. Every allocation carries the device-address flag, because
    /// every buffer here may be addressed; a host-visible range is mapped as it is made. Thread-safe,
    /// because the kernels' compile reaches `take` from a thread per core (`TraceKernels`).
    ///
    /// **And where a range waits for the submits that may still read it**, each stamped as a handle is (`Graveyard`):
    /// a wait ends the handles and then gives the ranges back, so no memory goes from under a handle bound to it.
    class MemoryAllocator
    {
    public:
        /// Throws `Unsupported` for a device with no video memory (`contentTypesOf`).
        ///
        /// @param timeline what a range let go of is stamped with, which outlives this.
        MemoryAllocator(const LogicalDevice& device, const Timeline& timeline, MemoryExtensions extensions);
        ~MemoryAllocator();

        MemoryAllocator(const MemoryAllocator&) = delete;
        MemoryAllocator& operator=(const MemoryAllocator&) = delete;

        /// Room for `buffer`, in memory that is `properties`, ready to bind, at the coarser of the
        /// driver's alignment for binding it and `alignment` — what the buffer's use owes beyond the
        /// bind, which `Buffer` reads off its usage — as `use`: the frame's targets or other
        /// essential memory, so never refused here. Throws `DeviceError` where the device has no
        /// room, naming `name`, the bytes, the use and every heap (`describeRefusedTake`), and
        /// `Unsupported` where it offers no memory type that is `properties`, which on hardware
        /// that meets the requirements means the request was wrong.
        DeviceMemory take(VkBuffer buffer, VkMemoryPropertyFlags properties, VkDeviceSize alignment, MemoryUse use,
            std::string_view name);

        /// The same for an image, at the driver's alignment, which the allocator keeps its
        /// granularity away from a buffer's, as `use`: the frame's targets or other essential
        /// memory.
        DeviceMemory take(VkImage image, VkMemoryPropertyFlags properties, MemoryUse use, std::string_view name);

        /// Video memory that `requirements` asks, which the caller binds resources into at offsets of
        /// its own — an arena's (`ImageArena`) — as `use`: the frame's targets or other essential
        /// memory, so never refused here, and throwing as `take` for a buffer does.
        DeviceMemory take(const VkMemoryRequirements& requirements, MemoryUse use, std::string_view name);

        /// **A block of the content arena** (`ContentArena`): `bytes` of memory type `type`, an allocation of its own,
        /// at content's priority, or nothing where the device has no room for it: either of the answers
        /// `vkAllocateMemory` gives for no memory, the device's or the host's, which on a device whose memory is the
        /// system's are one, and a block past what `setBlockLimit` holds the heap to, as a smaller card refuses it. No
        /// ceiling is asked otherwise, since the arena's cap is the one figure content is held to. Called from the
        /// arena's thread (`ChunkSupply`).
        std::optional<DeviceMemory> takeBlock(std::uint32_t type, VkDeviceSize bytes);

        /// Frees `block` at once, which nothing stands in and nothing in flight reads: the arena's, on its thread.
        /// **A block's one way out**: buried, it would be freed by whichever thread collects, the frame's.
        void giveBlock(DeviceMemory&& block);

        /// Gives back the ranges whose submits the timeline has been seen to pass, and every range, for a queue nothing
        /// is on, which is asserted. The pool's, after the graveyard's own (`CommandPool`).
        void collect();
        void collectIdle();

        /// What the driver states of the video heap, unheld by any limit, and what of its usage the process has let go
        /// of: the three figures of the heap the arena's cap is made from (`MemoryBudget::contentCap`).
        struct VideoHeap
        {
            VkDeviceSize mBudgetBytes = 0;
            VkDeviceSize mUsedBytes = 0;

            /// The buried blocks of their own on this heap, which the driver's usage still counts and which go back
            /// once their frames are done. **Those alone**: a range of a shared block leaves the driver's figure only
            /// as its block goes, and a staging block on a heap of its own was never in it.
            VkDeviceSize mLetGoBytes = 0;
        };
        VideoHeap readVideoHeap() const;

        /// What `use` holds on `heap`, the ranges and not the blocks around them.
        VkDeviceSize getHeld(std::uint32_t heap, MemoryUse use) const;

        /// The heap video memory is taken out of, whose budget the arena's cap is read against.
        std::uint32_t getVideoHeap() const { return mContent.mHeap; }

        /// The memory types content stands in (`ContentTypes::mTypes`).
        std::uint32_t getContentTypes() const { return mContent.mTypes; }

        /// Whether the driver states what this process holds and may hold (`VK_EXT_memory_budget`).
        /// Asked, and not read off the report's figures: a heap the process holds nothing on is
        /// stated at nought, and a budget held to nought (`MemoryBudget::limit`) reports nought.
        bool hasBudget() const { return mBudget; }

        /// What the arena's thread refuses a block past (`takeBlock`): what a run holds every heap to
        /// (`MemoryBudget::limit`), every heap's most where it holds none. The one figure of the budget another thread
        /// reads.
        void setBlockLimit(VkDeviceSize bytes) { mBlockLimit = bytes; }

        /// Has the library ask the driver its budget again, which it otherwise does only every
        /// few dozen allocations. Before a decision about what content fits, so the decision is
        /// made against what the device says now.
        void refreshBudget(std::uint64_t frame);

        /// Whether the device's memory is the system's: an integrated device, as its type states.
        bool isUnified() const { return mUnified; }

        /// What one essential owner's next growth takes, `bytes`, in place of the `was` it owed before (`OwedGrowth`):
        /// the largest is kept free under the arena's cap (`MemoryBudget::getOwedOutside`).
        void owe(VkDeviceSize was, VkDeviceSize bytes) noexcept;

        /// The largest next growth one essential owner owes on the video heap.
        VkDeviceSize getLargestOwed() const { return mOwed.largest(); }

        /// How many calls to `vkAllocateMemory` stand behind everything handed out.
        std::size_t getBlockCount() const;

        /// How many ranges stand, which is what a device may not be taken apart under.
        std::size_t getLiveCount() const;

        // Read by the tests and by nothing else.
        /// How many ranges wait for the submits that may still read them.
        std::size_t getBuriedCount() const;

        /// Every heap of the device, what this allocator took out of each, and what the driver says is left, as the
        /// library states it: no limit laid over it and no uses, which are the device's thread's
        /// (`MemoryBudget::report`). **From any thread**, which is what a refused take describes itself with.
        MemoryReport reportHeaps() const;

    private:
        friend class DeviceMemory;

        /// Throws what `take` throws where the library answered `result` for `bytes` as `use` for
        /// `name`, and returns where it placed them.
        void checkTaken(VkResult result, VkMemoryPropertyFlags properties, VkDeviceSize bytes, MemoryUse use,
            std::string_view name) const;

        /// What the library placed, as a range counted for `use`.
        DeviceMemory hold(VmaAllocation_T* allocation, VkDeviceMemory handle, VkDeviceSize offset, void* mapped,
            VkDeviceSize size, std::uint32_t type, MemoryUse use);

        /// What the uses hold together on `heap`.
        VkDeviceSize heldOn(std::uint32_t heap) const;

        /// Holds `memory` until every submit made so far and the next has run. From any thread.
        void retire(DeviceMemory&& memory);

        /// Gives back every range stamped at or below `finished`.
        void giveThrough(std::uint64_t finished);

        /// Frees what `memory` holds and takes it off what its use holds.
        void give(DeviceMemory& memory);

        const LogicalDevice& mDevice;
        const Timeline& mTimeline;

        /// The device's heaps and types, read once when it was chosen.
        const VkPhysicalDeviceMemoryProperties& mMemory;

        /// Whether `report` may ask the driver what this process holds, rather than only counting
        /// what it asked for itself.
        bool mBudget = false;

        /// The types content is taken out of, and their heap, which the arena's cap is measured on. Ahead of the
        /// library's allocator, because a device with none is refused before anything is made on it.
        ContentTypes mContent;

        /// The library's allocator, ended last: a member, so whatever throws after it was made leaves nothing behind.
        class Library
        {
        public:
            Library(const LogicalDevice& device, MemoryExtensions extensions);
            ~Library();

            Library(const Library&) = delete;
            Library& operator=(const Library&) = delete;

            VmaAllocator_T* get() const { return mAllocator; }

        private:
            VmaAllocator_T* mAllocator = nullptr;
        };

        Library mLibrary;

        /// What each use holds on each heap. Atomic, for the threads `take` is reached from.
        std::array<std::array<std::atomic<VkDeviceSize>, sMemoryUses>, VK_MAX_MEMORY_HEAPS> mHeld{};

        /// The buried ranges that are blocks of their own, a heap: what the driver's usage counts that the process
        /// has let go of. Atomic, as any thread buries.
        std::array<std::atomic<VkDeviceSize>, VK_MAX_MEMORY_HEAPS> mBuriedOwn{};

        /// `setBlockLimit`.
        std::atomic<VkDeviceSize> mBlockLimit = std::numeric_limits<VkDeviceSize>::max();

        /// The ranges let go of, by the submit each waits for, and the lock any thread's burial takes.
        mutable std::mutex mBuriedLock;
        Retiring<DeviceMemory> mBuried;

        /// What the essential owners owe their next growth on the video heap, by its largest (`OwedGrowth`).
        LargestOwed mOwed;

        /// Whether the device's memory is the system's.
        bool mUnified = false;
    };
}
