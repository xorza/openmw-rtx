#pragma once

#include <optional>
#include <string>

#include <volk.h>

#include <components/rtx/common/shaderset.hpp>
#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>
#include <components/rtxvulkan/device/bringup/lossreporter.hpp>
#include <components/rtxvulkan/device/diagnostics/faultreport.hpp>
#include <components/rtxvulkan/device/diagnostics/notfinitecensus.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinecache.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinereport.hpp>
#include <components/rtxvulkan/device/diagnostics/zonecounters.hpp>
#include <components/rtxvulkan/device/lifetime/graveyard.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/contentarena.hpp>
#include <components/rtxvulkan/device/memory/devicemakers.hpp>
#include <components/rtxvulkan/device/memory/memory.hpp>
#include <components/rtxvulkan/device/memory/memorybudget.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>

namespace Rtx
{
    class Instance;

    /// **What the renderer has of a device: the logical one, its queue's clock and pool, its memory, and what it says
    /// of itself**, owned in the order they are made. No part names this: each takes the parts it needs, and the passes
    /// above take this whole.
    ///
    /// Its getters are const and hand out parts that are not, because every pass holds the device by const reference
    /// and asks it to submit, to bury and to allocate.
    class Device final : private LossReporter
    {
    public:
        /// @param instance,physicalDevice,report as `LogicalDevice` takes them.
        /// @param shaders the compiled shaders every pipeline on this device is built from, which must
        ///        outlive it, and what the pipeline cache is keyed on: one set for both, so no pipeline
        ///        loads a module the cache was not keyed on. Where they count, the device holds the
        ///        census they count into (`getCensus`).
        /// @param cache where the pipeline cache is kept. An empty directory keeps none, and every
        ///        pipeline is compiled from source every run.
        Device(const Instance& instance, PhysicalDevice&& physicalDevice, const ShaderSet& shaders,
            const PipelineCacheSpec& cache, const DeviceReport& report);
        ~Device();

        /// Pinned: the parts hold one another by reference, and every resource holds a part.
        Device(const Device&) = delete;
        Device& operator=(const Device&) = delete;

        /// The `VkDevice` and what is asked of it alone: its handles, its options, its names and labels.
        const LogicalDevice& getLogical() const { return mLogical; }

        /// What a resource is made with. A handle bound to no memory takes the graveyard alone.
        DeviceMakers getMakers() const { return DeviceMakers(mGraveyard, mMemory); }
        Graveyard& getGraveyard() const { return mGraveyard; }

        /// Where every buffer's and every image's memory comes from: one suballocator for the
        /// device, where an allocation per resource is a kernel call apiece for a cell's several
        /// hundred images.
        MemoryAllocator& getMemory() const { return mMemory; }

        /// What the device's thread decides of the video heap: the limits, the frame's reserve and the content
        /// arena's cap (`MemoryBudget`). The device's thread's alone.
        MemoryBudget& getBudget() const { return mBudget; }

        /// The memory content stands in, which residency names by block (`ContentArena`).
        ContentArena& getContent() const { return mContent; }

        /// The queue's clock, which every submit signals and every wait reads.
        const Timeline& getTimeline() const { return mTimeline; }

        /// The queue's one command pool, which every submit is made out of and every wait goes through. The queue's
        /// and not the renderer's, so whatever holds the device can submit without being handed it.
        CommandPool& getPool() const { return mPool; }

        /// Handed to every `vkCreate*Pipelines` on this device, so that a shader is compiled once
        /// per change rather than once per pipeline.
        VkPipelineCache getPipelineCache() const { return mPipelineCache.getHandle(); }

        /// Writes the pipeline cache's file where it changed since it was last read or written —
        /// `PipelineCache::save`.
        void savePipelineCache() { mPipelineCache.save(); }

        const ShaderSet& getShaders() const { return mShaders; }

        /// The census every pipeline made on the device counts its stores that were not finite into, or
        /// null where its shaders do not count. The device's, as the pool is: every layout binds it and
        /// every push writes it, where a pipeline is made and pushed.
        const NotFiniteCensus* getCensus() const { return mCensus.has_value() ? &*mCensus : nullptr; }

        /// The counters every zone of a frame reads (`GpuTimer`), or null where the run did not ask
        /// for them or the driver offers none. The device's, because the profiling lock they hold is.
        const ZoneCounters* getZoneCounters() const { return mZoneCounters.has_value() ? &*mZoneCounters : nullptr; }

        /// What the pipelines made on the device say of themselves.
        PipelineReport& getPipelineReport() const { return mPipelineReport; }

        /// What the device says of where its queue was when it was lost, or a wait ran out.
        FaultReport& getFaults() const { return mFaults; }

    private:
        std::string describeLoss() const override;
        std::string describeStall() const override;

        /// The submits the queue had not finished as far as the host knew, and every heap (`describeInFlight`).
        std::string describeInFlight() const;

        // **In the order they are made, so that each goes before what it was made on.** What stands after the
        // graveyard buries into it as it goes, the graveyard ends its handles against the clock, and the allocator,
        // before it, then gives back the memory they were bound to. Mutable where a const device hands one out.
        LogicalDevice mLogical;
        ShaderSet mShaders;
        PipelineCache mPipelineCache;
        Timeline mTimeline;
        mutable MemoryAllocator mMemory;
        mutable MemoryBudget mBudget;
        mutable Graveyard mGraveyard;
        mutable CommandPool mPool;

        /// Logged as the device goes.
        mutable PipelineReport mPipelineReport;
        mutable FaultReport mFaults;

        /// Its blocks are freed through the allocator, so it goes before it, and after every scene: a block may go
        /// while an image the graveyard holds is still bound to it, which Vulkan allows of one nothing uses.
        mutable ContentArena mContent;

        std::optional<NotFiniteCensus> mCensus;

        /// Holds the profiling lock, which goes before the device does.
        std::optional<ZoneCounters> mZoneCounters;

        /// Last, so a call that fails while a part is made or goes asks none of them.
        LogicalDevice::Reporting mReporting;
    };
}
