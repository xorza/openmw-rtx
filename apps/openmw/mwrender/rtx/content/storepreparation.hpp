#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>

#include <apps/openmw/mwrender/rtx/world/scenecontent.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/prepare/contentpreparation.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>

#include "vfsstamps.hpp"

namespace ContentStore
{
    class Store;
}

namespace Resource
{
    class ResourceSystem;
}

namespace MWRender
{
    /// **The content's import step, for as long as the loading screen holds it**: every model, ground layer and
    /// run-time texture of the content read on its hands' threads into the store, as play reads them
    /// (`Rtx::ContentPreparation`), with the game's sources it reads through. Once, before the world. Pinned: the
    /// run holds its sources by reference.
    class StorePreparation
    {
    public:
        struct Setup
        {
            /// The game's resources, whose managers the hands load through and which outlive this.
            Resource::ResourceSystem& mResources;

            /// Where what is computed is kept, which outlives this.
            ContentStore::Store& mStore;

            /// How many threads read.
            std::size_t mHands = 1;

            /// The session's day (`ContentPipeline::getDay`).
            std::uint32_t mDay = 0;
        };

        /// Starts the threads on `content`.
        StorePreparation(const Setup& setup, Rtx::PreparationContent content);

        StorePreparation(const StorePreparation&) = delete;
        StorePreparation& operator=(const StorePreparation&) = delete;

        /// Ends the threads where they stand, as for a player who asked to quit under them: what they wrote is kept
        /// in the store, and no manifest is written unless `finish` ran, so the next start walks what this one left.
        ~StorePreparation() = default;

        /// How far the preparation came, once it is done or `patience` passed.
        Rtx::JobProgress await(std::chrono::milliseconds patience);

        /// Once `await` says it is done: the manifest written and the threads ended, and what they computed, which
        /// the log is told. The store is still writing what they handed it.
        Rtx::ContentStats finish();

    private:
        SceneContent mContent;
        VfsStamps mStamps;

        /// After the two it holds by reference.
        Rtx::ContentPreparation mRun;
    };
}
