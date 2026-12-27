#pragma once

#include <variant>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/devicemakers.hpp>
#include <components/rtxvulkan/device/memory/owedgrowth.hpp>

namespace Rtx
{
    class Batch;

    /// **What a buffer that grows with its batch is made at for a batch that needs `needed`**, where it holds `held`
    /// (`docs/architecture.md`, "Device memory is made off the frame where it can be kept"): `held` where that holds
    /// the batch; else twice `held`, held to `room`, or the batch where it is larger. Doubling within the room, so a
    /// session's batches make it again a few times, each a device allocation the kernel clears, rather than once each
    /// time a batch outgrows the last (`docs/research/2026-11-17-longest-frames.md`).
    constexpr VkDeviceSize grownWithin(const VkDeviceSize held, const VkDeviceSize needed, const VkDeviceSize room)
    {
        if (held >= needed)
            return held;
        const VkDeviceSize doubled = 2 * held < room ? 2 * held : room;
        return needed > doubled ? needed : doubled;
    }

    /// A buffer made again, larger, as what it holds grows. What memory it is, what the device does
    /// with it and its debug name are said once, where it is declared, and not at every growth: a
    /// table does not change memory as it grows. What a growth displaced buries itself, as every
    /// buffer does, so a frame in flight still reading it reads it to the end.
    class GrowableBuffer
    {
    public:
        /// **How it grows, said once where it is declared**, so every growth of one buffer follows one rule and what it
        /// owes the ceiling follows the same one: made again at twice what it holds as it outgrows its room, the
        /// doubling table every scene's rows are, whose next size it owes (`OwedGrowth`); to what its owner asks and
        /// no further, a storage or a read-back sized by what it holds; or doubling within a room, a scratch that
        /// grows with its batch (`grownWithin`). The last two owe nothing past what they hold.
        struct Doubling
        {
        };
        struct Exact
        {
        };
        struct Within
        {
            VkDeviceSize mRoom = 0;
        };
        using Growth = std::variant<Doubling, Exact, Within>;

        /// @param name kept, and named again on every buffer a growth makes, so it lives as long as
        ///        this does: a literal, which is what every caller passes.
        GrowableBuffer(DeviceMakers makers, BufferKind kind, VkBufferUsageFlags usage, const char* name,
            Growth growth = Doubling{});

        /// **Makes room for `bytes`, by its own growth**, and never leaves the buffer holding nothing: an empty one
        /// is made whatever `bytes` is, at `bytes`. Keeps what it has where that is big enough. True where it was
        /// made again, which is a table holding nothing that the caller has to fill whole.
        bool ensure(VkDeviceSize bytes);

        /// `ensure`, keeping what the table holds: a growth copies the old buffer into the new on
        /// the queue, through `batch`, and orders the copy ahead of the writes recorded after it, so
        /// a caller stages only what arrived. Needs `TRANSFER_SRC` and `TRANSFER_DST` in the usage
        /// (`sTableKeptUsage`).
        void ensureKeeping(Batch& batch, VkDeviceSize bytes);

        /// Lets go of the buffer, which `batch` buries under the submit it rides, and owes nothing until it grows
        /// again: for a buffer grown past its room for one load, which the next would not need.
        void letGo(Batch& batch);

        const Buffer& get() const { return mBuffer; }
        Buffer& get() { return mBuffer; }

    private:
        DeviceMakers mMakers;
        BufferKind mKind;
        VkBufferUsageFlags mUsage;
        const char* mName;
        Growth mGrowth;

        Buffer mBuffer;

        /// Twice what a doubling table holds, its next growth's, where it stands in video memory (`OwedGrowth`).
        OwedGrowth mOwed;
    };
}
