#include "contentpreprocessor.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <optional>
#include <utility>

#include <components/contentstore/key.hpp>
#include <components/crashcatcher/crashnote.hpp>
#include <components/rtx/common/clock.hpp>
#include <components/rtx/common/letgo.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/preprocess/texture/chainadmission.hpp>
#include <components/sceneutil/embeddedimage.hpp>

namespace Rtx
{
    namespace
    {
        /// Whether an entry's segments are a chain's levels as `layout` lays them and then its form's byte, or the
        /// byte alone where nothing is laid: an entry is untrusted, its total can hold where its table does not, and
        /// what is read by the table is handed on as the layout's levels.
        bool laysLevels(const ContentStore::Opened& opened, const std::optional<MadeLayout>& layout)
        {
            if (!layout.has_value())
                return opened.getSegmentCount() == 1;
            if (opened.getSegmentCount() != layout->mCount + 1)
                return false;
            for (std::uint32_t level = 0; level < layout->mCount; ++level)
                if (opened.startOf(level) != layout->offsetOf(level))
                    return false;
            return true;
        }
    }

    template <ContentPass Pass>
    std::optional<ChainAdmission::Ticket> ContentPreprocessor::admits(
        const Pass& /*pass*/, const typename Pass::Input& input, ChainAdmission* const admission)
    {
        if constexpr (requires { Pass::scratchOf(input); })
            if (admission != nullptr)
                return admission->admit(Pass::scratchOf(input), input.mImage);
        return ChainAdmission::Ticket{};
    }

    template <ContentPass Pass, class Found, class Make>
    Making ContentPreprocessor::runCached(
        Pass& pass, const typename Pass::Input& input, ChainAdmission* const admission, Found&& found, Make&& make)
    {
        PassStats& stats = mStats.at(Pass::sPass);
        ++stats.mAsked;

        const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
        std::optional<ContentStore::Key> key;
        std::chrono::steady_clock::time_point keyed = started;
        if (mCache.holds())
        {
            ContentStore::Digest digest(sContentPasses.name(Pass::sPass), entryVersionOf<Pass>(input));
            pass.digest(input, digest);
            key = digest.getKey();
            keyed = std::chrono::steady_clock::now();
            stats.mKeyMs += since(started, keyed);
            stats.mKeyBytes += digest.getBytes();
            if (mKeysInto != nullptr)
                mKeysInto->push_back(StoredKey{ .mKey = *key, .mPass = Pass::sPass });

            if (found(*key))
            {
                ++stats.mHits;
                stats.mFoundMs += since(keyed, std::chrono::steady_clock::now());
                return Making::Made;
            }
        }

        const std::optional<ChainAdmission::Ticket> admitted = admits(pass, input, admission);
        if (!admitted.has_value())
            return Making::NotAdmitted;
        const bool made = make(key);
        stats.mRunMs += since(keyed, std::chrono::steady_clock::now());
        return made ? Making::Made : Making::NotMade;
    }

    template <ContentPass Pass>
    void ContentPreprocessor::run(Pass& pass, const typename Pass::Input& input, typename Pass::Output& output)
    {
        [[maybe_unused]] const Making made = runCached(
            pass, input, nullptr, [&](const ContentStore::Key& key) { return mCache.find<Pass>(key, input, output); },
            [&](const std::optional<ContentStore::Key>& key) {
                pass.run(input, output);
                if (key.has_value())
                    mCache.keep<Pass>(*key, input, output);
                return true;
            });
        assert(made == Making::Made && "a fact or a shape that was not made");
    }

    template <ContentPass Pass>
    Making ContentPreprocessor::runStored(Pass& pass, const typename Pass::Input& input, ChainAdmission* const alone)
    {
        // What the run made moves into the store's payload, as nothing reads it here.
        return runCached(
            pass, input, alone, [&](const ContentStore::Key& key) { return mCache.stands<Pass>(key); },
            [&](const std::optional<ContentStore::Key>& key) {
                pass.run(input, mMade);
                // A file whose texels were not its header's made no chain of the file: nothing is filed under its key.
                if (mMade.mUnread.has_value())
                    return false;
                if (key.has_value())
                    mCache.keep<Pass>(*key, input, std::move(mMade));
                return true;
            });
    }

    template <ContentPass Pass>
    bool ContentPreprocessor::readPooled(const ContentStore::Key& key, const typename Pass::Input& input,
        const std::uint8_t first, PoolCredit& credit, PooledChain& made)
    {
        std::optional<ContentStore::Opened> opened = mCache.open<Pass>(key, input);
        if (!opened.has_value())
            return false;

        // **The form's byte, the last segment, first**: it says what the levels are laid as, a segment each before it.
        const std::uint32_t segments = opened->getSegmentCount();
        const std::uint32_t last = segments - 1;
        std::array<std::byte, 1> form{};
        if (opened->endOf(last) - opened->startOf(last) != form.size())
        {
            mCache.discard<Pass>(key);
            return false;
        }
        if (!mCache.readSegments(*opened, last, 1, form))
            return false;

        const auto stored = std::to_integer<std::uint8_t>(form[0]);
        const auto levelBytes = static_cast<std::size_t>(opened->startOf(last));
        if (stored > static_cast<std::uint8_t>(ChainForm::Own))
        {
            mCache.discard<Pass>(key);
            return false;
        }
        const std::optional<MadeLayout> layout = Pass::madeLayout(input, static_cast<ChainForm>(stored));
        if (!fillsLayout(layout, static_cast<ChainForm>(stored), levelBytes) || !laysLevels(*opened, layout))
        {
            mCache.discard<Pass>(key);
            return false;
        }

        made.mForm = static_cast<ChainForm>(stored);
        made.mBytes = PooledBuffer();
        made.mFirst = 0;
        if (levelBytes == 0)
            return true;

        // **A segment a level, read from the first asked**, the finer ones left on the disk: a texture planned coarser
        // than its file reads none of what it leaves out. Its last level at the most.
        const std::uint32_t from = std::min<std::uint32_t>(first, last - 1);
        PooledBuffer buffer
            = std::move(credit).spend(static_cast<std::size_t>(opened->endOf(last - 1) - opened->startOf(from)));
        if (!mCache.readSegments(*opened, from, last - from, buffer.bytes()))
        {
            credit = std::move(buffer).refund();
            return false;
        }
        made.mFirst = static_cast<std::uint8_t>(from);
        made.mBytes = std::move(buffer);
        return true;
    }

    static_assert(BufferPool::sClassMost >= ContentStore::Store::sPayloadMost,
        "a stored payload the pool has no class to read into");

    template <ContentPass Pass>
    Making ContentPreprocessor::runPooled(
        Pass& pass, const typename Pass::Input& input, const std::uint8_t first, PoolCredit& credit, PooledChain& made)
    {
        return runCached(
            pass, input, mAdmission,
            [&](const ContentStore::Key& key) {
                if (!readPooled<Pass>(key, input, first, credit, made))
                    return false;
                ++mStats.mTexelReads.mChainsFoundWhole;
                return true;
            },
            [&](const std::optional<ContentStore::Key>& key) {
                pass.run(input, mMade);
                if (mMade.mUnread.has_value())
                    return false;
                made.mForm = mMade.mForm;
                made.mBytes = PooledBuffer();
                made.mFirst = 0;
                if (!mMade.mBytes.empty())
                {
                    // From the first asked, as a read from the store hands it.
                    const std::optional<MadeLayout> layout = Pass::madeLayout(input, mMade.mForm);
                    assert(layout.has_value() && "a chain made that fills no layout of its file");
                    const std::uint32_t from = std::min<std::uint32_t>(first, layout->mCount - 1);
                    const std::size_t start = layout->offsetOf(from);
                    PooledBuffer buffer = std::move(credit).spend(mMade.mBytes.size() - start);
                    std::ranges::copy(std::span(mMade.mBytes).subspan(start), buffer.bytes().begin());
                    made.mBytes = std::move(buffer);
                    made.mFirst = static_cast<std::uint8_t>(from);
                }
                // **Moved into the store's payload, once what the device is handed is in the pool's buffer**: kept by
                // copy, a miss in play laid its chain out twice.
                if (key.has_value())
                    mCache.keep<Pass>(*key, input, std::move(mMade));
                return true;
            });
    }

    void ContentPreprocessor::shape(const ShapePass::Input& input, ShapePass::Output& output)
    {
        run(mShape, input, output);
    }

    ImageFacts ContentPreprocessor::facts(const osg::Image& image)
    {
        // Keyed only where there is a store to find the facts in, as every pass is keyed (`runCached`).
        ImageFacts facts;
        run(mFacts,
            FileFactsPass::Input{ .mTexels = image, .mFile = mCache.holds() ? keyOf(image) : ContentStore::Key{} },
            facts);
        return facts;
    }

    FileFacts ContentPreprocessor::derive(const osg::Image& texels)
    {
        FileFacts derived{ .mFile = keyOf(texels), .mFacts = {} };
        run(mFacts, FileFactsPass::Input{ .mTexels = texels, .mFile = derived.mFile }, derived.mFacts);
        return derived;
    }

    ContentStore::Key ContentPreprocessor::keyOf(const osg::Image& texels)
    {
        // Timed into the facts' key figure, as a pass whose digest keys its file counts it in its own.
        const auto started = std::chrono::steady_clock::now();
        const ContentStore::Key key = mKeys.of(texels);
        mStats.at(ContentPassId::FileFacts).mKeyMs
            += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        return key;
    }

    Making ContentPreprocessor::prepareChain(const ChainPass::Input& input, ChainAdmission* const alone)
    {
        // A chain takes milliseconds to seconds of a thread, all of it inside the file's decode and the
        // encoders, so a crash there names the file and how it is read.
        const Crash::NoteScope noted("making the chain of \"{}\" as {}", SceneUtil::EmbeddedImage::nameOf(input.mImage),
            sTextureEncodings.name(input.mEncoding));
        return runStored(mChain, input, alone);
    }

    Making ContentPreprocessor::prepareConversion(const ConversionPass::Input& input, ChainAdmission* const alone)
    {
        const Crash::NoteScope noted("converting \"{}\" with \"{}\" as {}",
            SceneUtil::EmbeddedImage::nameOf(input.mImage), SceneUtil::EmbeddedImage::nameOf(input.mPartner),
            sTextureEncodings.name(input.mEncoding));
        return runStored(mConversion, input, alone);
    }

    Making ContentPreprocessor::chain(
        const ChainPass::Input& input, const std::uint8_t first, PoolCredit& credit, PooledChain& made)
    {
        const Crash::NoteScope noted("making the chain of \"{}\" as {}", SceneUtil::EmbeddedImage::nameOf(input.mImage),
            sTextureEncodings.name(input.mEncoding));
        return runPooled(mChain, input, first, credit, made);
    }

    Making ContentPreprocessor::convert(
        const ConversionPass::Input& input, const std::uint8_t first, PoolCredit& credit, PooledChain& made)
    {
        const Crash::NoteScope noted("converting \"{}\" with \"{}\" as {}",
            SceneUtil::EmbeddedImage::nameOf(input.mImage), SceneUtil::EmbeddedImage::nameOf(input.mPartner),
            sTextureEncodings.name(input.mEncoding));
        return runPooled(mConversion, input, first, credit, made);
    }

    ContentPreprocessor::ContentPreprocessor(ContentStore::Store* const store, ChainAdmission* const admission)
        : mCache(store)
        , mAdmission(admission)
    {
    }

    ChainScratch ContentPreprocessor::chainScratch() const
    {
        ChainScratch scratch = mConversion.capacity();
        scratch[ChainBuffer::File] = mChain.capacity();
        scratch[ChainBuffer::Made] = mMade.mBytes.capacity();
        scratch.setBuild(mBuild.capacity());
        return scratch;
    }

    void ContentPreprocessor::letGoChainScratch()
    {
        letGoOf(mMade.mBytes);
        mChain.letGo();
        mConversion.letGo();
        mBuild.letGo();
    }

    void ContentPreprocessor::letGoTexelScratch()
    {
        letGoOf(mTexels);
    }

    ContentStats ContentPreprocessor::takeStats()
    {
        return std::exchange(mStats, ContentStats{});
    }
}
