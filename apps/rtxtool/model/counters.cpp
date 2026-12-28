#include "counters.hpp"

namespace RtxTool
{
    Counters Counters::atStart(const std::optional<Platform::Process::MachineStalls>& machine,
        const std::optional<std::uint64_t> compactionStalls)
    {
        using Platform::Process::Usage;
        Counters start;
        start.mProcess = Usage{
            .mCalls = Usage::Calls{}, .mMajorFaults = 0, .mStorage = Usage::Storage{}, .mSwitches = Usage::Switches{}
        };
        start.mMachine = machine;
        start.mCompactionStalls = compactionStalls;
        start.mStore = ContentStore::Stats{};
        return start;
    }

    Counters Counters::since(const Counters& earlier) const
    {
        Counters spent{ .mProcess = std::nullopt,
            .mMachine = std::nullopt,
            .mCompactionStalls = std::nullopt,
            .mTexelReads = mTexelReads.since(earlier.mTexelReads),
            .mResidency = mResidency.since(earlier.mResidency),
            .mDevice = mDevice.since(earlier.mDevice),
            .mStore = std::nullopt,
            .mCaches = mCaches.since(earlier.mCaches) };
        if (mProcess.has_value() && earlier.mProcess.has_value())
            spent.mProcess = mProcess->since(*earlier.mProcess);
        if (mMachine.has_value() && earlier.mMachine.has_value())
            spent.mMachine = mMachine->since(*earlier.mMachine);
        if (mCompactionStalls.has_value() && earlier.mCompactionStalls.has_value())
            spent.mCompactionStalls = *mCompactionStalls - *earlier.mCompactionStalls;
        if (mStore.has_value() && earlier.mStore.has_value())
            spent.mStore = mStore->since(*earlier.mStore);
        return spent;
    }
}
