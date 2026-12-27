#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>

#include <vulkan/vulkan_core.h>

#include <components/rtx/containers/retiring.hpp>

namespace Rtx
{
    class LogicalDevice;
    class Timeline;

    /// Ends one handle of `device`'s, given as its 64 bits.
    using EndHandle = void (*)(VkDevice device, std::uint64_t handle);

    /// Where every handle ends: each a submit may still read is held here until the timeline says that submit has
    /// run. `Owned` buries what it holds as it goes, so an assignment that replaces a table and a destructor that lets
    /// a scene go are both safe while a frame in flight reads what they replace. The memory a handle is bound to waits
    /// in its allocator (`MemoryAllocator::collect`), which a wait collects after this.
    ///
    /// **One for the queue, and each burial is stamped with the value of the next submit** — after every
    /// submit already made, and the one a deferred batch rides — so an object cannot be freed before its
    /// last reader, whatever frame was recording. Graveyards keyed by frame slot were the alternative, and
    /// a burial in the wrong one was a device lost with an invalid read.
    ///
    /// **One queue in burial order, and burial order is free order**: the stamps never fall, so a wait lets
    /// go of a prefix, and what an owner's destructor buried first ends first — a view before its image. **Any thread
    /// may bury**, because a pipeline a compiling thread fails to finish ends on that thread; only the device's own
    /// thread collects.
    class Graveyard
    {
    public:
        Graveyard(const LogicalDevice& device, const Timeline& timeline);
        ~Graveyard();

        Graveyard(const Graveyard&) = delete;
        Graveyard& operator=(const Graveyard&) = delete;

        const LogicalDevice& getDevice() const { return mDevice; }
        const Timeline& getTimeline() const { return mTimeline; }

        /// Ends `handle` with `end` once every submit made so far and the next has run.
        void bury(EndHandle end, std::uint64_t handle);

        /// Ends what the timeline has been seen to pass. Asked by the pool after every wait,
        /// which is where what the timeline knows changes, and by nothing else.
        void collect();

        /// Ends everything held, a burial stamped for a submit nobody has made included: for a queue
        /// nothing is on and nothing is recorded for (a drain, the teardown). The timeline idle is asserted
        /// rather than trusted, as the same call one wait too early destroys an object under a submit;
        /// that nothing is recorded is the caller's, through `CommandPool::collectIdle`.
        void collectIdle();

        // Read by the tests and by nothing else.
        std::size_t getHeldCount() const;

    private:
        /// A handle and what ends it.
        struct BuriedHandle
        {
            EndHandle mEnd = nullptr;
            std::uint64_t mHandle = 0;
        };

        /// Ends everything stamped at or below `finished`, in the order it was buried.
        void freeThrough(std::uint64_t finished);

        const LogicalDevice& mDevice;
        const Timeline& mTimeline;

        /// Guards `mHeld`, for the burials a compiling thread makes.
        mutable std::mutex mLock;

        Retiring<BuriedHandle> mHeld;
    };
}
