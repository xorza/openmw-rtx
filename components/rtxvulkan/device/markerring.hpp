#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace Rtx
{
    /// What a checkpoint on the queue names: the zone a timer opened and the frame it was opened for, so a device
    /// loss can say "frame 83, `tlas`". A value, which `MarkerRing` keeps a copy of: the queue names it by number
    /// and outlives whatever set it. `mName` is a zone's name, a literal.
    struct Checkpoint
    {
        std::string_view mName;
        std::uint64_t mFrame = 0;

        bool operator==(const Checkpoint&) const = default;
    };

    /// The bit a checkpoint's `mFrame` carries where it counts pictures and not frames: a map tile or
    /// the doll traced inside the interface (`PictureTracer`).
    inline constexpr std::uint64_t sPictureCheckpoint = std::uint64_t{ 1 } << 63;

    /// The checkpoints a queue's markers name, by number: the last `sKept` handed out, each kept by value, so a
    /// number read back after a loss finds what it was set for and never what stands in a timer's storage since.
    /// `VK_AMD_buffer_marker` writes the number; NVIDIA's checkpoints carry it as their marker, which the driver
    /// hands back and never reads through.
    class MarkerRing
    {
    public:
        /// How many numbers name their checkpoint at once: every zone of every frame and picture in flight, many
        /// times over.
        static constexpr std::uint32_t sKept = 256;

        /// The number the next marker writes, which names `checkpoint` until `sKept` more are handed
        /// out. Never nought, which is what a marker nothing wrote reads.
        std::uint32_t mark(const Checkpoint& checkpoint)
        {
            ++mCount;
            if (mCount == 0)
                ++mCount;

            mCheckpoints[mCount % sKept] = checkpoint;
            return mCount;
        }

        /// The checkpoint `marker` names, or null where it names none: nought, and a number handed
        /// out so long ago that its place was taken again. Stands until the next `mark`.
        const Checkpoint* find(std::uint32_t marker) const
        {
            if (marker == 0 || mCount - marker >= sKept)
                return nullptr;

            return &mCheckpoints[marker % sKept];
        }

    private:
        std::array<Checkpoint, sKept> mCheckpoints{};
        std::uint32_t mCount = 0;
    };
}
