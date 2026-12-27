#include "device.hpp"

#include <algorithm>
#include <functional>
#include <utility>

#include <components/crashcatcher/crash.hpp>
#include <components/debug/debuglog.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>

namespace Rtx
{
    namespace
    {
        /// `shaders`, which stand in name order, each name once: `ShaderSet::find` and the census's words both read
        /// them so.
        ShaderSet inNameOrder(ShaderSet shaders)
        {
            Crash::contract(
                std::ranges::adjacent_find(shaders.mModules, std::ranges::greater_equal{}, &ShaderModule::mName)
                    == shaders.mModules.end(),
                "a shader set out of name order, or naming a module twice");
            return shaders;
        }
    }

    Device::Device(const Instance& instance, PhysicalDevice&& physicalDevice, const ShaderSet& shaders,
        const PipelineCacheSpec& cache, const DeviceReport& report)
        : mLogical(instance, std::move(physicalDevice), report)
        , mShaders(inNameOrder(shaders))
        , mPipelineCache(mLogical.getHandle(), mLogical.getPhysicalDevice().getProperties().mProperties2.properties,
              cache, mShaders.mDigest)
        , mTimeline(mLogical)
        , mMemory(mLogical, mTimeline,
              MemoryExtensions{ .mBudget = mLogical.has(DeviceOption::MemoryBudget),
                  .mPriority = mLogical.has(DeviceOption::MemoryPriority),
                  .mDeviceCoherent = mLogical.has(DeviceOption::UncachedMarkers) })
        , mBudget(mMemory)
        , mGraveyard(mLogical, mTimeline)
        , mPool(getMakers(), mTimeline)
        , mPipelineReport(mLogical, report.mCodeFolder)
        , mFaults(getMakers())
        , mContent(getMakers())
        , mReporting(mLogical, *this)
    {
        if (mShaders.mCensus)
            mCensus.emplace(getMakers(), mShaders);

        if (mLogical.has(DeviceOption::PerformanceQuery))
            mZoneCounters.emplace(mLogical);
        else if (report.mCounters)
            Log(Debug::Warning) << "zone counters: the driver offers no VK_KHR_performance_query";
    }

    Device::~Device()
    {
        // Through the wrapper and so through `tearDown`, which is what keeps the fault description
        // a lost device carries: the raw call answered with a number nobody read. The members
        // then go in the order they are declared for.
        tearDown("the device would not finish before it was destroyed", [&] { mPool.waitIdle(); });

        // Whatever the wait answered: a refusal was logged above, and the graveyard's own assert that the queue is
        // idle would otherwise fire as the members go and name itself in its place.
        mPool.markIdle();
    }

    std::string Device::describeLoss() const
    {
        return mFaults.describeFault() + describeInFlight();
    }

    std::string Device::describeStall() const
    {
        return mFaults.describeMarkers() + describeInFlight();
    }

    std::string Device::describeInFlight() const
    {
        return Rtx::describeInFlight(mTimeline.getNext() - 1, mTimeline.getKnownFinished(), mMemory.reportHeaps());
    }
}
