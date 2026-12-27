#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <osg/Image>
#include <osg/Node>
#include <osg/ref_ptr>

#include <components/contentstore/key.hpp>
#include <components/platform/thread.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>
#include <components/rtx/preprocess/passkit/stampedrecords.hpp>
#include <components/rtx/preprocess/texture/chainadmission.hpp>
#include <components/rtx/preprocess/texture/chainpass.hpp>
#include <components/rtx/preprocess/texture/conversionpass.hpp>
#include <components/shader/automaps.hpp>

#include "filestamps.hpp"
#include "preparationdispatcher.hpp"
#include "preparationmanifest.hpp"

namespace ContentStore
{
    class Store;
}

namespace Resource
{
    class MemoryArbiter;
}

namespace Rtx
{
    class ContentSource;

    /// What a preparation reads and where it keeps what it computes.
    struct PreparationSetup
    {
        /// The models' templates and their images, as the cell reader reads them.
        ContentSource& mContent;

        /// The files' stamps, which the manifest is kept by.
        FileStamps& mStamps;

        /// Where the passes and chains are kept, and the manifest beside them (`ContentPreparation::manifestOf`).
        ContentStore::Store& mStore;

        /// Which nodes a model's walk descends into: the frame walk's own, so the walk reads what
        /// the game's reads.
        osg::Node::NodeMask mMask = ~0u;

        /// The companion maps the loader adds beside a diffuse, whose files a model's walk then
        /// depends on whether or not they stand: a map a mod adds is a model walked again.
        Shader::AutoMapRules mAutoMaps{};

        /// How many threads walk the models and make the chains.
        std::size_t mHands = 1;

        /// The bytes the jobs may hold together (`PreparationDispatcher`), or nothing for no bound, where
        /// the system states no memory (`Resource::MemoryArbiter::getAvailable`).
        std::optional<std::uint64_t> mBudget{};

        /// The one sampler of the system's memory, which a chain's making is admitted against (`ChainAdmission`), or
        /// null for none.
        const Resource::MemoryArbiter* mMemory = nullptr;

        /// Today, in days since the epoch in UTC: the day the manifest notes a model was named on, so
        /// a content list no run named for a month leaves it (`sRecordUnnamedDaysMost`).
        std::uint32_t mDay = 0;

        /// How long after one write of the manifest the next waits (`RecordWrites`).
        std::chrono::steady_clock::duration mManifestEvery = RecordWrites::sEvery;
    };

    /// One ground layer's files, as the ground reader finds them (`ESMTerrain::Storage::getLayerInfo`),
    /// each a normalised path.
    struct PreparationLayer
    {
        /// The diffuse, or the specular map that stands for it.
        std::string mDiffuse;

        /// The normal map, or empty for none.
        std::string mNormal{};
    };

    /// What a preparation reads of the content: every file whose derivations play asks.
    struct PreparationContent
    {
        /// The models, each a normalised path, walked as the cell reader walks them.
        std::vector<std::string> mModels{};

        /// The ground's layers.
        std::vector<PreparationLayer> mLayers{};

        /// The textures the game hangs on a model at run time, each a normalised path, read as a colour: an effect's
        /// particle texture, the enchanted glow's sheets. No template states one, so no walk meets it.
        std::vector<std::string> mTextures{};
    };

    /// What a preparation took, once `finish` returned.
    struct PreparationTimes
    {
        /// From the start to the last job done.
        std::chrono::nanoseconds mWall{};

        /// What its threads ran on a CPU, every one summed (`Platform::cpuTimeOfThisThread`).
        std::chrono::nanoseconds mThreadsCpu{};

        std::size_t mThreads = 0;

        /// The budget the jobs were dispatched within, if any, and the most they held of it, as counted.
        std::optional<std::uint64_t> mBudget{};
        std::uint64_t mHeldMost = 0;
    };

    /// The game's import step, run on its loading screen (`docs/architecture.md`, "The store is
    /// filled on the loading screen, in the game's own process"): every model the content names walked
    /// as the cell reader walks it, every ground layer's maps read as the ground reader reads them, and every
    /// texture the game hangs on a model at run time read as a colour, on threads of their own, so the store
    /// holds every pass and chain before play. A model, layer or texture whose files stand as the last
    /// preparation found them is not read again (`PreparationManifest`).
    /// **A walk is filed in the manifest as its last chain ends, and the manifest written as the run goes**
    /// (`RecordWrites`), so a run that was killed, or stopped by a quit under its screen, is taken up where it
    /// stood and not from its start.
    /// **A walk queues a chain job for each map it claims**; a dispatcher hands out walks and chains
    /// within a memory budget (`docs/architecture.md`, "The preparation's memory is dispatched"),
    /// and the loader's caches let go of each file as the last job reading it ends.
    class ContentPreparation
    {
    public:
        /// Starts walking `content`'s models and reading its layers and textures, on `setup.mHands` threads.
        ContentPreparation(const PreparationSetup& setup, PreparationContent content);

        /// Stops every thread, the models not yet walked left as they are, and hands the store the manifest of those
        /// that were.
        ~ContentPreparation();

        ContentPreparation(const ContentPreparation&) = delete;
        ContentPreparation& operator=(const ContentPreparation&) = delete;

        /// How many of the models, layers and textures are done, read or found as they were, once they are all
        /// done or `patience` passed: a waiter that sleeps between the workers' reports, as
        /// `Renderer::awaitKernels` waits.
        JobProgress awaitProgress(std::chrono::milliseconds patience);

        /// Once every model is done: the threads joined, and the manifest handed to the store's thread where
        /// anything moved, less what no run named for a month.
        void finish();

        /// What the threads computed and found, once `finish` returned.
        ContentStats getStats() const { return mStats; }

        /// How many models, layers and textures were read, the rest found as they were, once `finish` returned.
        std::size_t getWalked() const { return mWalkedCount; }

        /// What it took, once `finish` returned.
        PreparationTimes getTimes() const { return mTimes; }

        /// The version of what a preparation asks of what a walk read (`walk`, `read`): moved, every model is walked
        /// again, as with the walk's own (`TemplateWalk::sVersion`). Two since a flipbook's frames are each asked as
        /// the map they turn.
        static constexpr std::uint32_t sVersion = 2;

        /// What the preparation computes and how, which a manifest is kept under: its version or a pass's
        /// moved, another mask or another layout is every model walked again.
        static std::uint64_t signatureOf(const PreparationSetup& setup);

        /// The manifest's file's name beside `store`'s entries, and where that is.
        static constexpr std::string_view sManifestName = "prepared.manifest";
        static std::filesystem::path manifestOf(const ContentStore::Store& store);

    private:
        struct Hand;

        /// A chain a walk claimed and queued, holding its images until it is made: a conversion's partner
        /// beside its file, and the walk it is filed under (`mWalked`).
        struct QueuedChain
        {
            osg::ref_ptr<const osg::Image> mImage;
            osg::ref_ptr<const osg::Image> mPartner;
            TextureEncoding mEncoding;
            std::size_t mWalk;
        };

        /// `serveJobs`, its CPU time taken around it.
        void serve(Hand& hand, const std::stop_token& stop);

        /// Takes what the dispatcher hands this thread and does it, until every job is done or a stop.
        void serveJobs(Hand& hand, const std::stop_token& stop);

        /// Which job the dispatcher's `next`th walk is: the ground layers first.
        std::size_t jobOf(std::size_t next) const;

        /// Walks job `at`, unless it stands as the last preparation found it, and claims its chains.
        void walkJob(Hand& hand, std::size_t at);

        /// Files in the manifest each walked job that ended on `hand` (`Hand::mWalksEnded`), and lays the manifest for
        /// the store's thread where a write is due. Outside the lock.
        void fileWalks(Hand& hand);

        /// Names in the manifest every job that stood, once the threads are gone. **Not as each is found**: on a start
        /// where every job stands, the threads that ask the manifest waited on whoever was naming one, five seconds
        /// between them over a list of 46,000 jobs.
        void nameStood();

        /// Makes `queued`, which the caller took out of `mChains` under the lock, and leaves its key in `hand.mKeys`
        /// whatever the making came to.
        /// @param alone what admits its run: `mAdmission` for a chain dispatched alone, null for one the dispatcher's
        ///        budget holds room for.
        void makeChain(Hand& hand, const QueuedChain& queued, ChainAdmission* alone);

        void walk(Hand& hand, std::size_t at);
        void read(Hand& hand, const PreparationLayer& layer);

        /// A job's name in the manifest: a model's path, or a layer's files (`mLayerNames`).
        const std::string& nameOf(std::size_t at) const;

        /// `input`'s chain claimed for the walk where it is made at all and this run is the first to ask.
        void chain(Hand& hand, const ChainPass::Input& input);

        /// `input`'s converted chain claimed for the walk where this run is the first to ask.
        void convert(Hand& hand, const ConversionPass::Input& input);

        /// **What makes a chain one chain**, as the store keys it: its image's name, its partner's for a
        /// converted one, and its encoding. Fields and not one string, where the name and the encoding's digit ran into
        /// one another and a name that ended in a digit met another chain's.
        struct ChainIdentity
        {
            std::string mImage;
            std::string mPartner;
            TextureEncoding mEncoding = TextureEncoding::Colour;

            bool operator==(const ChainIdentity&) const = default;
        };

        struct ChainIdentityHash
        {
            std::size_t operator()(const ChainIdentity& identity) const;
        };

        /// Whether this run is the first to ask for `identity`'s chain: a map many models wear is made
        /// once a run.
        bool claim(ChainIdentity identity);

        /// Counts a job's use of `path`, a model or an image, which the loader's caches let go of once its
        /// last use ends (`letGoOf`). Under the lock.
        void use(const std::string& path);

        /// Ends a use of `path`, and lists it in `letGo` where it was the last. Under the lock.
        void endUse(const std::string& path, std::vector<std::string>& letGo);

        /// Has the loader let go of every path in `paths`. Outside the lock.
        void letGoOf(std::vector<std::string>& paths);

        /// Seconds since the start, the dispatcher's clock.
        double secondsNow() const;

        /// Counts `image` among those the hand's walk met, once.
        static void meet(Hand& hand, const osg::Image& image);

        ContentSource& mContent;

        /// The setup's stamps, each file's asked once a run.
        KeptStamps mStamps;
        ContentStore::Store& mStore;
        const osg::Node::NodeMask mMask;
        const Shader::AutoMapRules mAutoMaps;
        const std::uint64_t mSignature;

        const std::vector<std::string> mModels;

        /// The ground's layers, and after them each run-time texture as the layer of its diffuse alone.
        const std::vector<PreparationLayer> mLayers;

        /// Each layer's name in the manifest: its diffuse and its normal map, so a normal map a mod
        /// adds beside a diffuse is a layer read again though the diffuse stands as it was.
        const std::vector<std::string> mLayerNames;

        /// What the preparations read, this one as its jobs end: asked by every thread at once for a job that
        /// stands (`PreparationManifest::standingDigest`, which stats a model's files, so not under `mMutex`), and
        /// filed into by one alone. Taken after `mMutex` where both are held.
        std::shared_mutex mManifestMutex;
        PreparationManifest mManifest;
        RecordWrites mManifestWrites;

        /// The day this run names its models on (`PreparationSetup::mDay`).
        const std::uint32_t mDay;

        /// `PreparationSetup::mBudget`.
        const std::optional<std::uint64_t> mBudget;

        /// What admits a chain the dispatcher hands a thread alone, past the whole budget, against the system's memory.
        ChainAdmission mAdmission;

        /// Each job's entry where this run read it and until it is filed, the models first and the layers after
        /// them: written by the one thread that read it, then given each of its chains' keys under the lock, then
        /// filed by the thread its last chain ended on.
        std::vector<std::optional<PreparationManifest::Entry>> mWalked;

        /// How many chains each walked job still waits on before it is filed. Under the lock.
        std::vector<std::uint32_t> mChainsLeft;

        /// Each job's entry's digest where it stood as it was walked, written by the one thread that found it.
        std::vector<std::optional<std::uint64_t>> mStood;

        const std::chrono::steady_clock::time_point mStarted = std::chrono::steady_clock::now();

        /// What the threads share under it: which job each takes, the chains queued and claimed, the paths
        /// in use, how many walks are done and when the last job was, which a waiter is woken by.
        std::mutex mMutex;
        std::condition_variable mToHands;
        std::condition_variable mToWaiter;
        PreparationDispatcher mDispatcher;

        /// In a deque, whose elements stand where they are as it grows: a thread makes a chain out of the
        /// lock, through a reference it took under the lock, while a walk queues more. Only the elements
        /// stand: indexing reads the block map a `push_back` moves, so it happens under the lock alone.
        std::deque<QueuedChain> mChains;
        std::unordered_set<ChainIdentity, ChainIdentityHash> mClaimed;
        std::unordered_map<std::string, std::uint32_t> mUses;

        std::uint32_t mMade = 0;
        bool mFinished = false;
        std::chrono::steady_clock::time_point mDone = mStarted;

        ContentStats mStats;

        /// How many jobs were filed as walked. Under `mManifestMutex`.
        std::size_t mWalkedCount = 0;
        PreparationTimes mTimes;

        /// Each thread's walk and its thread, last, so the threads are joined before the members they read go.
        std::vector<std::unique_ptr<Hand>> mHands;
    };
}
