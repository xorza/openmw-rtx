#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/rtx/containers/bufferpool.hpp>
#include <components/rtx/image/alpharange.hpp>
#include <components/rtx/image/chainbuild.hpp>
#include <components/rtx/image/texels.hpp>
#include <components/rtx/preprocess/passkit/contentcache.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>
#include <components/rtx/preprocess/passkit/filekeys.hpp>
#include <components/rtx/preprocess/passkit/headerderived.hpp>
#include <components/rtx/preprocess/shape/shapepass.hpp>
#include <components/rtx/preprocess/texture/chainadmission.hpp>
#include <components/rtx/preprocess/texture/chainpass.hpp>
#include <components/rtx/preprocess/texture/chainscratch.hpp>
#include <components/rtx/preprocess/texture/conversionpass.hpp>
#include <components/rtx/preprocess/texture/filefactspass.hpp>

namespace osg
{
    class Image;
}

namespace Rtx
{
    /// The versions of `Pass`, every pass there is, stated once for whatever needs all of them: a pass left out does
    /// not compile, where a list written out at its reader left one out.
    template <ContentPass... Pass>
    struct ContentPassVersions
    {
        static_assert(((std::ranges::max(entryVersionsOf<Pass>()) == Pass::sVersion) && ...),
            "a pass's version is the highest of its classes', the folder its kind's entries stand in");

        /// Each pass's version at its id.
        static constexpr std::array<std::uint32_t, sContentPassCount> sOfPasses = [] {
            std::array<std::uint32_t, sContentPassCount> versions{};
            ((versions[static_cast<std::size_t>(Pass::sPass)] = Pass::sVersion), ...);
            return versions;
        }();

        /// Every version an output is made under, pass after pass as they are listed, a pass's classes in its order.
        static constexpr std::array<std::uint32_t, (entryVersionsOf<Pass>().size() + ...)> sOfEntries = [] {
            std::array<std::uint32_t, (entryVersionsOf<Pass>().size() + ...)> versions{};
            std::size_t at = 0;
            const auto add = [&](const auto& ofPass) {
                for (const std::uint32_t version : ofPass)
                    versions[at++] = version;
            };
            (add(entryVersionsOf<Pass>()), ...);
            return versions;
        }();
    };

    using AllContentPassVersions = ContentPassVersions<ShapePass, FileFactsPass, ChainPass, ConversionPass>;

    static_assert(std::ranges::none_of(
                      AllContentPassVersions::sOfPasses, [](const std::uint32_t version) { return version == 0; }),
        "a pass whose version nothing states: every `ContentPassId` is in `AllContentPassVersions`");

    /// **Every version an output is made under**: what stands for the passes as a whole wherever all of them decide
    /// an answer, as a preparation's signature does (`ContentPreparation::signatureOf`).
    inline constexpr auto sContentEntryVersions = AllContentPassVersions::sOfEntries;

    /// Each store kind's version (`ContentStore::Policy::mVersions`): its pass's, and nought for a kind retired,
    /// which no entry is written at.
    inline constexpr std::array<std::uint32_t, sStoreKindCount> sStoreKindVersions = [] {
        std::array<std::uint32_t, sStoreKindCount> versions{};
        for (std::size_t pass = 0; pass < sContentPassCount; ++pass)
            versions[sStoreKinds[pass]] = AllContentPassVersions::sOfPasses[pass];
        return versions;
    }();

    /// The ray tracer's store: a kind a pass, each at its version, and nothing held in memory: a geometry carries its
    /// fold (`ModelFold`) and a header its facts, so the frame asks the store for nothing.
    inline constexpr ContentStore::Policy sContentStorePolicy{ .mVersions = sStoreKindVersions };

    /// A made chain as the device is handed it: its form, and its bytes in a buffer of a `BufferPool`, empty where it
    /// stands.
    struct PooledChain
    {
        ChainForm mForm = ChainForm::Stands;
        PooledBuffer mBytes;

        /// The first level `mBytes` holds, the finer ones left out (`MadeLayout::mFirst`).
        std::uint8_t mFirst = 0;
    };

    /// What asking for a chain or a conversion came to. `NotAdmitted` is a state of the machine, which the next
    /// asking may find otherwise; `NotMade` is the file's, and no asking changes it.
    enum class Making : std::uint8_t
    {
        /// What was asked stands: found in the store, or made.
        Made,

        /// The store held none and the run was not admitted (`ChainAdmission`): nothing was made.
        NotAdmitted,

        /// The run read texels that were not its header's (`MadeChain::mUnread`), of which nothing is filed.
        NotMade,
    };

    /// The one way the renderer computes anything from what the content files hold. Every pass is
    /// asked through here: where there is a store, its key is made of everything it reads, the cache
    /// is asked for the output under that key, and the pass runs only where the cache has none — and
    /// then the cache is offered what it computed. With no store every pass runs. What each cost is
    /// counted.
    ///
    /// **One a thread**, as the passes' scratch is: the frame's walk has one and the cell ring's
    /// reader another. Pinned: the texture passes describe into the one scratch it holds for them, and
    /// the chain and conversion passes make their chains in its one build.
    class ContentPreprocessor
    {
    public:
        /// @param store the process's store, or null for none (`ContentCache`): a test's, which
        ///        computes every ask.
        /// @param admission what admits each chain and conversion it makes where the store holds none, shared by every
        ///        hand that makes them at once, or null to make every one.
        explicit ContentPreprocessor(ContentStore::Store* store = nullptr, ChainAdmission* admission = nullptr);

        ContentPreprocessor(const ContentPreprocessor&) = delete;
        ContentPreprocessor& operator=(const ContentPreprocessor&) = delete;
        ~ContentPreprocessor() = default;

        /// `ShapePass`: what a drawable's triangles come to, and its normals where they split.
        void shape(const ShapePass::Input& input, ShapePass::Output& output);

        /// `FileFactsPass`: every fact a material asks of `image`, which holds its own texels (`FileKeys::of`).
        ImageFacts facts(const osg::Image& image);

        /// **What is derived of a file where its texels are first read**: its key (`hashFile`), hashed once, and its
        /// facts keyed from it, so a header carries what any later ask would read its file again for
        /// (`ImageDerivation`).
        FileFacts derive(const osg::Image& texels);

        /// **`ChainPass`, held by the store and read by nothing**: a preparation's ask, which reads no entry the store
        /// holds and hands the store what a run made. **Its key is noted before the store is asked** (`collectKeys`),
        /// so a run not admitted and a run not made each leave a key the store does not hold, which is how a
        /// preparation's manifest knows the chain is still owed (`PreparationManifest::standingDigest`).
        /// @param alone what admits the run where the store holds none: the preparation's admission for a chain it
        ///        dispatched alone, null for one its dispatcher's budget holds room for already.
        Making prepareChain(const ChainPass::Input& input, ChainAdmission* alone);

        /// `ConversionPass`, as `prepareChain` answers: a classic pair's base colour or metal-roughness map.
        Making prepareConversion(const ConversionPass::Input& input, ChainAdmission* alone);

        /// **A chain as the device is handed it, from level `first` down, into a buffer `credit` is spent on**: read
        /// from the store's entry a segment a level, from the first asked, where it holds one that fits `input`, every
        /// level's digest checked, and made and copied in otherwise, so a hand-over allocates nothing once the pool is
        /// warm and reads none of a level finer than its plan (`docs/architecture.md`, "A made chain is handed over in
        /// a buffer of a bounded pool, read a segment at a time"). Its run is admitted by the admission it was made
        /// with. `credit` holds room for what any form of `input` makes from `first` (`pooledBytesOf`), so nothing
        /// here waits for a buffer: spent where a chain's bytes are handed back, and left whole with the caller where
        /// none are, the file standing as it is or its run not made, for the file's own texels to be held with.
        Making chain(const ChainPass::Input& input, std::uint8_t first, PoolCredit& credit, PooledChain& made);

        /// `ConversionPass` as the device is handed it, as `chain` answers.
        Making convert(const ConversionPass::Input& input, std::uint8_t first, PoolCredit& credit, PooledChain& made);

        /// What every pass cost since the last take, and nothing counted from here on.
        ContentStats takeStats();

        /// Where this thread's asks for a header's texels are counted, which the next take carries (`readTexels`).
        TexelReads& texelReads() { return mStats.mTexelReads; }

        /// Appends to `into`, until it is handed null, the key of every entry an ask of a stored pass makes
        /// or finds: what a preparation files a model's walk under, so a later start asks the store for
        /// each (`PreparationManifest`). Null, as made, for none.
        void collectKeys(std::vector<StoredKey>* into) { mKeysInto = into; }

        /// What its chain and conversion buffers keep, the shared build's and the made chain's among them: every buffer
        /// of a `ChainScratch` but the payload, which the store frees.
        ChainScratch chainScratch() const;

        /// Gives back the room its chain and conversion buffers keep, the build's among them.
        void letGoChainScratch();

        /// Gives back the room the texture passes read a file's finest level through.
        void letGoTexelScratch();

    private:
        /// **The one ask of a pass through the cache**: `input` keyed, `found` asked of the key, and where it answers
        /// nothing and `admission` admits the run (`admits`), `make` run with the key, where there is a store, to
        /// make, keep and hand out what was asked; `make` answers whether it could. Each step timed into the pass's
        /// stats.
        template <ContentPass Pass, class Found, class Make>
        Making runCached(
            Pass& pass, const typename Pass::Input& input, ChainAdmission* admission, Found&& found, Make&& make);

        /// A fact's or a shape's ask: `output` from the store's entry, or the pass run and offered to the store.
        template <ContentPass Pass>
        void run(Pass& pass, const typename Pass::Input& input, typename Pass::Output& output);

        /// A chain's or a conversion's ask held by the store and read by nothing (`prepareChain`).
        template <ContentPass Pass>
        Making runStored(Pass& pass, const typename Pass::Input& input, ChainAdmission* alone);

        /// A chain's or a conversion's ask into a buffer `credit` is spent on (`chain`'s pooled form).
        template <ContentPass Pass>
        Making runPooled(
            Pass& pass, const typename Pass::Input& input, std::uint8_t first, PoolCredit& credit, PooledChain& made);

        /// The stored entry under `key` read into a buffer `credit` is spent on, where it stands and fits `input`: its
        /// last segment the form's byte, the rest its levels. False where none stands, a segment does not read, or
        /// what reads does not fit, which is discarded, and `credit` then still holds the room.
        template <ContentPass Pass>
        bool readPooled(const ContentStore::Key& key, const typename Pass::Input& input, std::uint8_t first,
            PoolCredit& credit, PooledChain& made);

        /// The file key of `texels` a fact's ask is keyed by (`FileKeys::of`), timed as the facts' key.
        ContentStore::Key keyOf(const osg::Image& texels);

        /// Whether `pass`'s run of `input` is made, and what it holds while it is: a chain or a conversion as
        /// `admission` admits it, every one where it is null, and every other pass holding nothing.
        template <ContentPass Pass>
        static std::optional<ChainAdmission::Ticket> admits(
            const Pass& pass, const typename Pass::Input& input, ChainAdmission* admission);

        ContentStats mStats;
        ShapePass mShape;
        TexelScratch mTexels;
        FileKeys mKeys{ mTexels, mStats.mFileKeys };
        FileFactsPass mFacts{ mTexels };
        ChainBuild mBuild;
        ChainPass mChain{ mBuild, mKeys, mStats.mTexelReads };
        ConversionPass mConversion{ mBuild, mKeys, mStats.mTexelReads };

        ContentCache mCache;

        /// What admits a chain or a conversion `chain` and `convert` make; null admits every one.
        ChainAdmission* mAdmission = nullptr;

        /// What a chain's run makes before it is copied into its buffer or moved into the store, kept for the next.
        MadeChain mMade;
        std::vector<StoredKey>* mKeysInto = nullptr;
    };
}
