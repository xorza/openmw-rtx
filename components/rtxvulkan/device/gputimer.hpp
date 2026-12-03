#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/renderer/framezone.hpp>

#include "device.hpp"
#include "faultreport.hpp"
#include "handles.hpp"

namespace Rtx
{
    class GpuZone;
    class GpuZones;
    class ZoneCounters;

    /// Timestamps written into the command stream, so a frame can say where its device time went, where a
    /// wall clock around a submit measures one number for eight pieces of work. Both ends wait for every
    /// stage, so a zone cannot overlap its neighbours, which would distort a renderer whose passes overlap.
    /// A frame's zones may stand in several command buffers, because each writes only the pair of queries
    /// it reserved. Where the device reads its counters (`Device::getZoneCounters`), each zone is also one
    /// query of them, begun and ended in the command buffer that opens and closes it. A frame opens each
    /// zone as often as the zone states and no more (`frameOpensMax`): a second piece of work filed under
    /// a zone's name is a second query, and the zone's counters are then neither's.
    class GpuTimer
    {
    public:
        /// @param timing whether the zones write timestamps at all — `RendererOptions::mReporting`.
        ///        Without it a zone is still filed, labelled and checkpointed, and a frame resolves
        ///        to no spans, as on a queue that cannot write timestamps.
        GpuTimer(const Device& device, bool timing);

        /// Forgets the last frame's zones. Whatever is opened after this is one report, and
        /// `frame` is what a checkpoint the zones set names it as.
        void beginFrame(std::uint64_t frame = 0);

        /// What the zones measured, in the order they were opened, into `into`. The caller waited
        /// for every submit the zones were recorded into.
        void resolve(GpuZones& into);

        // Read by the tests and by nothing else.
        /// The queries the zones write, two a zone in the order they were opened.
        VkQueryPool getQueryPool() const { return mHandle.get(); }

    private:
        /// A zone is opened and closed by a `GpuZone` alone, which cannot leave one open.
        friend class GpuZone;

        /// Opens a zone. Also names the region for a capture, where the build and the instance
        /// carry the labels.
        void open(VkCommandBuffer commands, FrameZone zone);

        /// Closes the zone `open` started. Every open is closed before the next is opened.
        void close(VkCommandBuffer commands);

        const Device& mDevice;
        QueryPool mHandle;

        /// The counters each zone reads, one query a zone in the order they were opened, what they
        /// read and its values, made room for at the start: null and empty where the zones read
        /// none. The values are what `GpuZones::counters` hands out, which only `resolve` writes.
        const ZoneCounters* mCounters = nullptr;
        QueryPool mCounterQueries;
        std::vector<VkPerformanceCounterResultKHR> mCounterResults;
        std::vector<double> mCounterValues;

        /// How many of the bits of the device's clock count.
        std::uint64_t mMask = ~std::uint64_t{ 0 };

        /// Whether the zones write timestamps: asked to, on a queue that can.
        bool mTimes = false;

        /// The first of the two queries bracketing a zone, and the checkpoint the queue was set
        /// at its open. The checkpoint is in here rather than beside it because the queue keeps a
        /// pointer to it: `mZones` is reserved to `sMaxGpuZones` and never grows past that, so an
        /// element stays where it is until the slot's next `beginFrame`.
        struct Zone
        {
            Checkpoint mCheckpoint;
            FrameZone mZone = FrameZone::Count;
            std::uint32_t mFirstQuery = 0;
        };

        std::vector<Zone> mZones;
        std::uint64_t mFrame = 0;

        /// How often this frame opened each zone, which `open` holds to `frameOpensMax`.
        std::array<std::uint8_t, sFrameZoneCount> mOpens{};

        /// Which of `mZones` is open, or `mZones.size()` for none.
        std::size_t mOpen = 0;
    };

    /// Brackets a piece of work where there is a timer to bracket it with, so no path out of the work, a
    /// return or a throw, leaves the zone open. Nothing for a null timer: a scene arriving is not a
    /// frame, so zones opened there with the frame's timer would land in whichever report came next; a
    /// picture inside the interface has an untimed timer of its own. A zone that must end before the work
    /// after it is made in a block of its own.
    class [[nodiscard]] GpuZone
    {
    public:
        GpuZone(GpuTimer* timer, VkCommandBuffer commands, FrameZone zone)
            : mTimer(timer)
            , mCommands(commands)
        {
            if (mTimer != nullptr)
                mTimer->open(commands, zone);
        }

        ~GpuZone()
        {
            if (mTimer != nullptr)
                mTimer->close(mCommands);
        }

        GpuZone(const GpuZone&) = delete;
        GpuZone& operator=(const GpuZone&) = delete;

    private:
        GpuTimer* const mTimer;
        const VkCommandBuffer mCommands;
    };
}
