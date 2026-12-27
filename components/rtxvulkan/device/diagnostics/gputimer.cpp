#include "gputimer.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <format>
#include <span>
#include <string_view>

#include <volk.h>

#include <components/crashcatcher/crash.hpp>
#include <components/rtx/common/asserts.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>

#include "faultreport.hpp"
#include "zonecounters.hpp"

namespace Rtx
{
    GpuTimer::GpuTimer(Graveyard& graveyard, const ZoneCounters* const counters, FaultReport& faults, const bool timing)
        : mDevice(graveyard.getDevice())
        , mFaults(faults)
    {
        const VkPhysicalDeviceLimits& limits
            = mDevice.getPhysicalDevice().getProperties().mProperties2.properties.limits;

        // How many of the queue's timestamp bits are meaningful, which is zero where the queue
        // cannot timestamp at all — asked of the device once, when it was chosen.
        const std::uint32_t bits = mDevice.getPhysicalDevice().getTimestampBits();

        // Before anything can return: `open` files a zone whether or not the queue times it, and a
        // frame's zones are to grow nothing, so the room is the pool's own bound, which `open` asserts.
        mZones.reserve(sMaxGpuZones);

        // A period of zero is the driver saying its clock does not advance, which no amount of
        // arithmetic recovers from.
        mTimes = timing && bits > 0 && limits.timestampPeriod > 0.0f;
        if (!mTimes)
            return;

        mMask = bits >= 64 ? ~std::uint64_t{ 0 } : (std::uint64_t{ 1 } << bits) - 1;

        const VkQueryPoolCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .queryType = VK_QUERY_TYPE_TIMESTAMP,
            .queryCount = sMaxGpuZones * 2,
            .pipelineStatistics = 0,
        };

        mHandle = QueryPool::make(graveyard, vkCreateQueryPool, info, "vkCreateQueryPool");
        mDevice.setName(mHandle.get(), "frame timestamps");

        if (counters == nullptr || counters->getIndices().empty())
            return;

        mCounters = counters;
        const std::span<const std::uint32_t> indices = counters->getIndices();
        const VkQueryPoolPerformanceCreateInfoKHR read{
            .sType = VK_STRUCTURE_TYPE_QUERY_POOL_PERFORMANCE_CREATE_INFO_KHR,
            .pNext = nullptr,
            .queueFamilyIndex = mDevice.getPhysicalDevice().getQueueFamily(),
            .counterIndexCount = static_cast<std::uint32_t>(indices.size()),
            .pCounterIndices = indices.data(),
        };
        const VkQueryPoolCreateInfo counted{
            .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
            .pNext = &read,
            .flags = 0,
            .queryType = VK_QUERY_TYPE_PERFORMANCE_QUERY_KHR,
            .queryCount = sMaxGpuZones,
            .pipelineStatistics = 0,
        };
        mCounterQueries = QueryPool::make(graveyard, vkCreateQueryPool, counted, "vkCreateQueryPool");
        mDevice.setName(mCounterQueries.get(), "frame zone counters");
        mCounterResults.resize(static_cast<std::size_t>(sMaxGpuZones) * indices.size());
        mCounterValues.resize(mCounterResults.size());
    }

    void GpuTimer::beginFrame(const std::uint64_t frame)
    {
        mZones.clear();
        mOpens.fill(0);
        mOpen = 0;
        mFrame = frame;

        // **Reset from the host, once a frame, and not by a command a zone**: the slot's last frame was waited
        // for before this one began, so no query here is still the device's, and a command buffer that begins a
        // performance query may not also reset it.
        if (mTimes)
            vkResetQueryPool(mDevice.getHandle(), mHandle.get(), 0, 2 * sMaxGpuZones);
        if (mCounters != nullptr)
            vkResetQueryPool(mDevice.getHandle(), mCounterQueries.get(), 0, sMaxGpuZones);
    }

    void GpuTimer::open(VkCommandBuffer commands, const FrameZone zone)
    {
        const std::string_view name = sFrameZoneNames.name(zone);
        assert(name.data()[name.size()] == '\0' && "a zone's name is a literal, so the label reads it whole");
        // A zone's name is a literal, as the assert above holds.
        // NOLINTNEXTLINE(bugprone-suspicious-stringview-data-usage)
        mDevice.beginLabel(commands, name.data());

        assert(mOpen == mZones.size() && "a zone was opened while another was still open");

        // **A zone opened more often than it states is other work filed under its name** (`frameOpensMax`), and
        // each zone held to its count holds the frame to the pool, which is their sum (`sMaxGpuZones`). An assert
        // that names the zone, which `assert` cannot; where asserts are off the zone is left out rather than
        // written past the pool, and the label above still names it for a capture.
        std::uint8_t& opens = mOpens[static_cast<std::size_t>(zone)];
        if (opens >= frameOpensMax(zone))
        {
            if constexpr (sAssertsOn)
                Crash::fatal(
                    std::format("the GPU timer's {} zone was opened more often in a frame than the zone states", name));
            return;
        }
        ++opens;
        assert(mZones.size() < sMaxGpuZones && "the zones' counts come to more than the pool they are summed into");

        const auto first = static_cast<std::uint32_t>(mZones.size()) * 2;
        mZones.push_back(Zone{ .mZone = zone, .mFirstQuery = first });
        mFaults.checkpoint(commands, Checkpoint{ .mName = name, .mFrame = mFrame });

        if (!mTimes)
            return;

        vkCmdWriteTimestamp2(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, mHandle.get(), first);
        if (mCounters != nullptr)
            vkCmdBeginQuery(commands, mCounterQueries.get(), first / 2, 0);
    }

    void GpuTimer::close(VkCommandBuffer commands)
    {
        mDevice.endLabel(commands);

        if (mOpen == mZones.size())
            return;

        if (mCounters != nullptr)
            vkCmdEndQuery(commands, mCounterQueries.get(), mZones[mOpen].mFirstQuery / 2);
        if (mTimes)
            vkCmdWriteTimestamp2(
                commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, mHandle.get(), mZones[mOpen].mFirstQuery + 1);
        ++mOpen;
    }

    void GpuTimer::resolve(GpuZones& into)
    {
        assert(mOpen == mZones.size() && "a zone was left open when the frame was resolved");

        into.clear();
        if (mZones.empty() || !mTimes)
            return;

        // A tick and its availability for each query.
        std::array<std::uint64_t, static_cast<std::size_t>(sMaxGpuZones * 2) * 2> results{};
        const auto count = static_cast<std::uint32_t>(mZones.size()) * 2;

        // **No wait for availability.** Every submit these were written into has been waited for, so every
        // query is there; a wait could only be for a query no submit will ever write (a zone in a discarded
        // batch) and would outlast every patience the device keeps. An unwritten query is this code's
        // broken contract and not a fault of the device's.
        const VkResult read = vkGetQueryPoolResults(mDevice.getHandle(), mHandle.get(), 0, count,
            static_cast<std::size_t>(count) * 2 * sizeof(std::uint64_t), results.data(), 2 * sizeof(std::uint64_t),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (read != VK_NOT_READY)
            checkVk(mDevice, read, "vkGetQueryPoolResults");

        // The same reasoning for the counters, which a performance query cannot be asked the
        // availability of: every zone's query ran, so a result not ready is this code's fault.
        const std::size_t counters = mCounters != nullptr ? mCounters->getIndices().size() : 0;
        if (counters > 0)
        {
            const std::size_t stride = counters * sizeof(VkPerformanceCounterResultKHR);
            const VkResult counted = vkGetQueryPoolResults(mDevice.getHandle(), mCounterQueries.get(), 0,
                static_cast<std::uint32_t>(mZones.size()), mZones.size() * stride, mCounterResults.data(), stride, 0);
            if (counted == VK_NOT_READY)
                Crash::fatal("the GPU timer's zone counters were resolved before a submit wrote them");
            checkVk(mDevice, counted, "vkGetQueryPoolResults");
            for (std::size_t at = 0; at < mZones.size() * counters; ++at)
                mCounterValues[at] = mCounters->valueOf(at % counters, mCounterResults[at]);
        }

        for (const Zone& zone : mZones)
        {
            const std::uint32_t opened = zone.mFirstQuery * 2;
            const std::uint32_t closed = opened + 2;
            if (results[opened + 1] == 0 || results[closed + 1] == 0)
                Crash::fatal(std::format("the GPU timer's {} zone was resolved before a submit wrote its timestamps",
                    sFrameZoneNames.name(zone.mZone)));

            const std::uint64_t began = results[opened] & mMask;
            const std::uint64_t ended = results[closed] & mMask;

            // The masked counter wraps, and a frame is nanoseconds against a counter that is at
            // least thirty-six bits: the difference is the elapsed time whichever side of a wrap the
            // two landed.
            const std::uint64_t elapsed = (ended - began) & mMask;

            into.add(GpuSpan{ .mZone = zone.mZone, .mMs = mDevice.getPhysicalDevice().timestampMs(elapsed) });
        }

        if (counters > 0)
            into.setCounters(
                mCounters->getNames(), std::span<const double>(mCounterValues).first(mZones.size() * counters));
    }
}
