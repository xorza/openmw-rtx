#include "storepreparation.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <utility>

#include <apps/openmw/mwrender/rtx/world/classmasks.hpp>
#include <components/debug/debuglog.hpp>
#include <components/resource/memoryarbiter.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/common/mebibytes.hpp>
#include <components/rtx/prepare/contentpreparation.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>

namespace MWRender
{
    namespace
    {
        /// What the loading screen keeps beside the preparation, out of what the system leaves the process: the
        /// store's queue of writes (64 MiB at most), the screen's own growth (51 MB on the Fullrest Repack),
        /// and the rest for a compile still running (`docs/research/2026-11-09-content-preparation-cost.md`,
        /// "The reserve"). Nothing after the preparation is reserved: it lets go of everything before the
        /// world loads.
        constexpr std::uint64_t sPreparationReserve = std::uint64_t{ 1 } << 30;

        /// The bytes the preparation's jobs may hold together, read once at its start off the arbiter's last
        /// figure, or nothing where the system states no memory.
        std::optional<std::uint64_t> preparationBudget(const Resource::MemoryArbiter& memory)
        {
            const std::optional<std::uint64_t> available = memory.getAvailable();
            if (!available.has_value())
                return std::nullopt;
            return *available - std::min(*available, sPreparationReserve);
        }
    }

    StorePreparation::StorePreparation(const Setup& setup, Rtx::PreparationContent content)
        : mContent(*setup.mResources.getSceneManager())
        , mStamps(*setup.mResources.getVFS())
        // With the world's own mask and with no state set above them: the scene's root is the
        // rendering manager's, which stands after the loading screen, and what stands above a
        // part keys its material, not a pass.
        , mRun(Rtx::PreparationSetup{ .mContent = mContent,
                   .mStamps = mStamps,
                   .mStore = setup.mStore,
                   .mMask = sWorldTraversal,
                   .mAutoMaps = setup.mResources.getSceneManager()->getAutoMaps(),
                   .mHands = setup.mHands,
                   .mBudget = preparationBudget(setup.mResources.getMemoryArbiter()),
                   .mMemory = &setup.mResources.getMemoryArbiter(),
                   .mDay = setup.mDay },
              std::move(content))
    {
    }

    Rtx::JobProgress StorePreparation::await(const std::chrono::milliseconds patience)
    {
        return mRun.awaitProgress(patience);
    }

    Rtx::ContentStats StorePreparation::finish()
    {
        mRun.finish();

        const Rtx::ContentStats stats = mRun.getStats();

        // The wall against the threads' CPU says whether they waited, and the passes say on what the CPU went.
        const Rtx::PreparationTimes times = mRun.getTimes();
        using Seconds = std::chrono::duration<double>;
        Log(Debug::Info) << std::format(
            "Prepared {} of {} models, ground layers and textures in {:.2f} s, {:.1f} s of CPU on {} threads; the rest "
            "stood as the last preparation found them",
            mRun.getWalked(), mRun.awaitProgress(std::chrono::milliseconds::zero()).mCount,
            Seconds(times.mWall).count(), Seconds(times.mThreadsCpu).count(), times.mThreads);
        if (times.mBudget.has_value())
            Log(Debug::Info) << std::format("  its jobs held at most {:.0f} MiB of a budget of {:.0f} MiB",
                Rtx::mebibytes(times.mHeldMost), Rtx::mebibytes(*times.mBudget));
        else
            Log(Debug::Info) << std::format("  its jobs held at most {:.0f} MiB, with no budget the system states",
                Rtx::mebibytes(times.mHeldMost));
        for (const auto& [pass, name] : Rtx::sContentPasses.mNames)
        {
            const Rtx::PassStats& counted = stats.at(pass);
            if (counted.mAsked > 0)
                Log(Debug::Info) << std::format(
                    "  {:<12} {:>7} asked, {:>7} found, {:>10.1f} ms keying, {:>10.1f} ms reading found, "
                    "{:>10.1f} ms running",
                    name, counted.mAsked, counted.mHits, counted.mKeyMs, counted.mFoundMs, counted.mRunMs);
        }
        if (stats.mFileKeys.mAsked > 0)
            Log(Debug::Info) << std::format("  {:<12} {:>7} keyed by their texels, {:.1f} MiB read", "files",
                stats.mFileKeys.mAsked, Rtx::mebibytes(stats.mFileKeys.mKeyBytes));
        return stats;
    }
}
