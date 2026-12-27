#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>

#include <components/rtx/containers/bufferpool.hpp>
#include <components/rtx/mirror/reading/modelderivation.hpp>
#include <components/rtx/preprocess/imagederivation.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>
#include <components/rtx/preprocess/texturehands.hpp>

namespace ContentStore
{
    class Store;
}

namespace Resource
{
    class ImageManager;
    class ResourceSystem;
    class SceneManager;
}

namespace MWRender
{
    class HeaderSources;
    class KeptSources;

    /// **What turns the content's files into what the renderer asks of them, with what it keeps across sessions**:
    /// the store, the records of the source textures, what is derived of an image and of a model where a loader
    /// first reads it, and the hands that read every texture's texels. One type because their order is the
    /// contract: each is made after what it asks and ended before it, and the managers that call the derivations
    /// from every loader's thread are handed them last and take them back first. Pinned, the managers and the
    /// hands' threads holding its parts by address.
    class ContentPipeline
    {
    public:
        /// @param store where the content store stands (`RunSetup::mContentStore`), or nothing for none.
        /// @param threads how many threads derive and how many read texels at once.
        ContentPipeline(const std::optional<std::filesystem::path>& store, std::size_t threads);

        ContentPipeline(const ContentPipeline&) = delete;
        ContentPipeline& operator=(const ContentPipeline&) = delete;

        /// Out of line, the sources being forward declared here.
        ~ContentPipeline();

        /// Hands `resources`' managers the derivations and makes the hands, whose makings its arbiter admits.
        /// Once: a start that ended before there were resources never calls it, and nothing is then taken back.
        void attach(Resource::ResourceSystem& resources);

        /// The day the session names its records on, in days since the epoch in UTC: read once, so the source index
        /// and the preparation's manifest name theirs on one day though the session crosses midnight between them.
        std::uint32_t getDay() const { return mDay; }

        /// The content store, or null where the run keeps none.
        ContentStore::Store* getStore() { return mStore.get(); }

        /// Where every texture's texels come from, once `attach` has made them.
        Rtx::TextureHands& getHands();

        /// What the hands made and the derivations derived since the last take, added to `session`.
        void takeStats(Rtx::Preprocessed& session);

    private:
        /// Takes a derivation back from the manager it was handed to.
        struct TakesDerivationBack
        {
            void operator()(Resource::ImageManager* images) const noexcept;
            void operator()(Resource::SceneManager* scene) const noexcept;
        };

        /// **What the made chains are read into** (`Rtx::TextureHands::sPoolBytes`): ahead of the hands, which hold
        /// its buffers, as this is ahead of residency, whose arrivals do.
        Rtx::BufferPool mTexelPool{ Rtx::TextureHands::sPoolBytes };

        /// The content's derived data kept across sessions, or null. First of what asks it, so its going finishes
        /// what they handed it to write.
        std::unique_ptr<ContentStore::Store> mStore;

        const std::uint32_t mDay;

        /// The source textures' records, with the store they stand beside or null: handed back to it before it goes.
        std::unique_ptr<KeptSources> mKeptSources;

        /// What is derived of a file where a loader first reads it, called on every loader's thread.
        Rtx::ImageDerivation mImages;

        /// What is derived of a model where a loader first loads it: each geometry's fold, kept on it.
        Rtx::ModelDerivation mModels;

        /// Read and with their chains made again on `threads` threads. Made by `attach`.
        std::optional<Rtx::TextureHands> mHands;

        /// The headers the image manager is handed, over the session's records. Made by `attach`.
        std::unique_ptr<HeaderSources> mHeaderSources;

        /// **The managers while they derive through this**, and so nothing for a start that ended before there were
        /// resources: a missing archive throws ahead of them, and a destructor that reached for a manager never
        /// handed ended the fatal error box's start in a crash. Last, so they are taken back first: the managers
        /// outlive this, and whatever loads a model has ended by then.
        std::unique_ptr<Resource::ImageManager, TakesDerivationBack> mDerivesHeaders;
        std::unique_ptr<Resource::SceneManager, TakesDerivationBack> mDerivesModels;

        std::size_t mThreads;
    };
}
