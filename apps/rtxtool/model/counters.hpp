#pragma once

#include <optional>

#include <apps/rtxtool/instruments/resourcecaches.hpp>
#include <components/contentstore/store.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/preprocess/passkit/texelreads.hpp>
#include <components/rtx/renderer/devicetraffic.hpp>
#include <components/rtx/residency/residency.hpp>

namespace RtxTool
{
    /// **Every count of a run that only grows, read at one moment**: what the process took of its machine and what
    /// the machine stalled on, the texels asked of the files' headers, what residency's frames issued, what crossed
    /// to the device and back, what the content store read and wrote, and what the game's caches were asked. One
    /// shape for all of them (`docs/architecture.md`, "A place's figures are what stood, the most and what was
    /// spent"): a reading, and two readings' difference (`since`), which is what a place spent, its loading with its
    /// frames, where a sum over the frames a stop measures left out the frames the game stood covered for.
    struct Counters
    {
        /// Nothing where the system does not say.
        std::optional<Platform::Process::Usage> mProcess;
        std::optional<Platform::Process::MachineStalls> mMachine;

        /// The kernel's compactions that stalled an allocation (`Platform::Process::compactionStalls`), the machine's
        /// as well.
        std::optional<std::uint64_t> mCompactionStalls;

        Rtx::TexelReads mTexelReads;
        Rtx::ResidencyTotals mResidency;
        Rtx::DeviceTraffic mDevice;

        /// Nothing for a renderer with no store.
        std::optional<ContentStore::Stats> mStore;

        CacheAsks mCaches;

        /// **What the first place's counts are taken from**: the program's start for the process's own, every one
        /// nought and each part a system may not say stated, so that a first reading stands whole; and `machine` and
        /// `compactionStalls` for the machine's, read as the run began, since a machine counts from its own start.
        static Counters atStart(const std::optional<Platform::Process::MachineStalls>& machine,
            std::optional<std::uint64_t> compactionStalls);

        /// What was spent between `earlier` and this reading, a later one of the same run: each count's difference,
        /// and nothing for what either reading leaves unsaid.
        Counters since(const Counters& earlier) const;
    };
}
