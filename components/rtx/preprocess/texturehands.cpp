#include "texturehands.hpp"

#include <algorithm>
#include <cassert>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include <components/contentstore/store.hpp>
#include <components/platform/thread.hpp>
#include <components/resource/imageheader.hpp>
#include <components/rtx/image/chainbuild.hpp>
#include <components/rtx/image/imagedescription.hpp>
#include <components/rtx/image/madelayout.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/preprocess/texture/chainpass.hpp>
#include <components/rtx/preprocess/texture/conversionpass.hpp>
#include <components/sceneutil/embeddedimage.hpp>

#include "contentpreprocessor.hpp"
#include "texelreads.hpp"

namespace Rtx
{
    /// One thread that reads and makes texels: its own preprocessor, whose asks reach the store's files, the chain it
    /// makes, and the thread, last.
    struct TextureHands::Hand
    {
        Hand(ContentStore::Store* store, ChainAdmission& admission)
            : mContent(store, &admission)
        {
        }

        ContentPreprocessor mContent;
        PooledChain mChain;

        /// What this hand took of the completions given back, destroyed outside the lock.
        std::vector<FeedMade> mLetGo;
        std::jthread mWorker;
    };

    namespace
    {
        TextureCompanion companionOf(const TextureEncoding encoding)
        {
            return encoding == TextureEncoding::Normal ? TextureCompanion::Spread : TextureCompanion::Neutral;
        }

        ImageShape shapeOfLayout(const MadeLayout& layout, const TextureEncoding encoding)
        {
            return ImageShape{ .mSource = TextureSource::File,
                .mFormat = layout.mFormat,
                .mWidth = layout.mWidth,
                .mHeight = layout.mHeight,
                .mLevels = static_cast<std::uint8_t>(layout.mCount),
                .mCompanion = companionOf(encoding) };
        }

        /// What a hand answers a request whose texels are more than the pool's largest class holds.
        constexpr std::string_view sPastTheLargestBuffer = "its texels are more than a buffer of the pool holds";

        /// **Lets go of a file's texels as a hand's turn on it ends, whatever it came to**: a turn that failed left
        /// them in their manager's cache, where the system is short of memory for as long as they stood there.
        class TexelsTurn
        {
        public:
            explicit TexelsTurn(const osg::Image& file)
                : mFile(file)
            {
            }

            TexelsTurn(const TexelsTurn&) = delete;
            TexelsTurn& operator=(const TexelsTurn&) = delete;
            ~TexelsTurn() { Resource::releaseTexels(mFile); }

        private:
            const osg::Image& mFile;
        };

        /// What a file's own texels are handed over as, from its header alone.
        struct FilePlan
        {
            TextureFormat mFormat{};
            std::uint32_t mLevels = 0;

            /// What they are laid in, or nought where they are uploaded as the file holds them.
            std::size_t mLaidBytes = 0;
        };

        /// `file`'s own texels read as `encoding`, or why the scene refuses them.
        Result<FilePlan, std::string> planFile(const osg::Image& file, const TextureEncoding encoding)
        {
            if (Result<void, std::string> uploadable = checkUploadable(file, encoding); !uploadable.isOk())
                return Err{ std::move(uploadable).error() };
            const TextureFormat format = readFormat(file, encoding);
            return FilePlan{
                .mFormat = format, .mLevels = std::max(levelCountOf(file), 1u), .mLaidBytes = laidBytes(file, format)
            };
        }

        ImageShape shapeOfTexels(const TextureData& texels)
        {
            return ImageShape{ .mSource = TextureSource::File,
                .mFormat = texels.mFormat,
                .mWidth = texels.mWidth,
                .mHeight = texels.mHeight,
                .mLevels = static_cast<std::uint8_t>(texels.mLevels.size()),
                .mCompanion = texels.getCompanion() };
        }
    }

    bool isChainMade(const osg::Image& file, const TextureEncoding encoding)
    {
        const TextureFormat format = readFormat(file, encoding);
        if (!isUploadable(format) && !isWidened(format))
            return false;
        // A side no build lays makes no chain, as the run finds of its texels (`ChainBuild::rebuilds`): planned
        // otherwise, the request reserved a chain's room for a file that stands as it is.
        if (!ChainBuild::buildsAt(static_cast<std::uint32_t>(file.s()), static_cast<std::uint32_t>(file.t())))
            return false;
        return encoding != TextureEncoding::Colour
            || (file.getNumMipmapLevels() <= 1
                && static_cast<std::size_t>(file.s()) * static_cast<std::size_t>(file.t()) > 1)
            || !layoutOf(format).isBlocked();
    }

    ImageShape shapeOfFile(const osg::Image& file, const osg::Image* const partner, const TextureEncoding encoding)
    {
        const TextureFormat own = readFormat(file, encoding);
        const ImageShape stands{ .mSource = TextureSource::File,
            .mFormat = own,
            .mWidth = static_cast<std::uint32_t>(std::max(file.s(), 1)),
            .mHeight = static_cast<std::uint32_t>(std::max(file.t(), 1)),
            .mLevels = static_cast<std::uint8_t>(std::max(levelCountOf(file), 1u)),
            .mCompanion = companionOf(encoding) };
        if (!isChainMade(file, encoding))
            return stands;

        std::optional<MadeLayout> made;
        if (partner != nullptr)
            made = ConversionPass::madeLayout(
                ConversionPass::Input{ .mImage = file, .mPartner = *partner, .mEncoding = encoding }, ChainForm::Bc7);
        else
        {
            const ChainPass::Input input{ .mImage = file, .mEncoding = encoding };
            made = ChainPass::madeLayout(input, ChainPass::formOfHeader(input));
        }
        return made.has_value() ? shapeOfLayout(*made, encoding) : stands;
    }

    TextureHands::TextureHands(ContentStore::Store* const store, BufferPool& pool, const std::size_t hands,
        const Resource::MemoryArbiter* const memory)
        : mStore(store)
        , mPool(pool)
        , mAdmission(memory)
    {
        assert(hands >= 1 && "no thread to make texels on");
        for (std::size_t at = 0; at < hands; ++at)
        {
            Hand& hand = *mHands.emplace_back(std::make_unique<Hand>(mStore, mAdmission));
            hand.mWorker
                = Platform::startThread("texels", [this, &hand](const std::stop_token& stop) { serve(hand, stop); });
        }
    }

    TextureHands::~TextureHands()
    {
        Platform::stopThenJoin(
            mHands, [](const std::unique_ptr<Hand>& hand) -> std::jthread& { return hand->mWorker; });
    }

    std::size_t pooledBytesOf(const FeedRequest& request)
    {
        assert(request.mFile != nullptr && "a request of no file");
        const osg::Image& file = *request.mFile;
        if (!isChainMade(file, request.mEncoding))
        {
            // The file as it stands: laid where its texels are not uploaded as it holds them, and held otherwise. One
            // the scene refuses is refused by its hand, and takes the least there is.
            const Result<FilePlan, std::string> planned = planFile(file, request.mEncoding);
            if (!planned.isOk())
                return 0;
            const FilePlan& plan = planned.value();
            return plan.mLaidBytes > 0 ? plan.mLaidBytes
                                       : layoutOf(plan.mFormat)
                                             .chainBytes(static_cast<std::uint32_t>(file.s()),
                                                 static_cast<std::uint32_t>(file.t()), plan.mLevels);
        }

        std::size_t most = 0;
        for (const ChainForm form : { ChainForm::Bc7, ChainForm::Own })
        {
            std::optional<MadeLayout> layout = request.mPartner != nullptr
                ? ConversionPass::madeLayout(
                      ConversionPass::Input{
                          .mImage = file, .mPartner = *request.mPartner, .mEncoding = request.mEncoding },
                      form)
                : ChainPass::madeLayout(ChainPass::Input{ .mImage = file, .mEncoding = request.mEncoding }, form);
            if (!layout.has_value())
                continue;
            // From the first level asked, its last at the most, as the hand reads and copies it.
            layout->mFirst = std::min<std::uint32_t>(request.mLevel, layout->mCount - 1);
            most = std::max(most, layout->bytes());
        }
        return most;
    }

    bool TextureHands::isEveryJobDone()
    {
        for (std::size_t age = 0; age < mCount; ++age)
            if (!std::holds_alternative<Done>(jobAt(age).mState))
                return false;
        return true;
    }

    bool TextureHands::fileGivenBack(FeedMade& made)
    {
        if (mGivenBackCount == mGivenBack.size())
            return false;
        mGivenBack[mGivenBackCount++] = std::move(made);
        return true;
    }

    FeedAdmission TextureHands::ask(FeedRequest request, const FeedRoom room)
    {
        // The ring first and room after, so what is refused is charged nothing. Only the thread that asks adds to the
        // ring, so a ring found with a slot keeps it while the hands only take jobs out of it.
        if (mMonitor.under([&] { return mCount >= sInFlightMost; }))
            return FeedAdmission::NoSlot;
        if (room == FeedRoom::Closed)
            return FeedAdmission::NoRoom;
        // **A request the pool has no class for is admitted with no room and failed by its hand** (`make`), as one
        // the scene refuses is: its size is the content's, read off a file's header, and no assert's.
        const std::size_t bytes = pooledBytesOf(request);
        std::optional<PoolCredit> credit = mPool.reserve(bytes > BufferPool::sClassMost ? 0 : bytes);
        if (!credit.has_value())
            return FeedAdmission::NoRoom;

        mMonitor.give([&] {
            assert(mCount < sInFlightMost && "the ring filled while the frame's thread asked");
            Job& job = jobAt(mCount);
            job = Job{
                .mRequest = std::move(request), .mForgotten = false, .mState = Queued{ .mCredit = std::move(*credit) }
            };
            ++mCount;
            return true;
        });
        return FeedAdmission::Admitted;
    }

    std::optional<FeedArrival> TextureHands::take()
    {
        std::optional<FeedArrival> arrival;
        // What a forgotten job made is a hand's to destroy, as a completion given back is: woken where one was filed.
        mMonitor.give([&] {
            bool filed = false;
            // In the order asked: what a later request made waits for the first.
            while (mCount > 0 && std::holds_alternative<Done>(jobAt(0).mState))
            {
                Job& job = jobAt(0);
                mFront = (mFront + 1) % mJobs.size();
                --mCount;
                FeedOutcome& outcome = std::get<Done>(job.mState).mOutcome;
                if (job.mForgotten)
                {
                    if (auto* const made = std::get_if<FeedMade>(&outcome))
                        filed = fileGivenBack(*made) || filed;
                    job = Job{};
                    continue;
                }
                arrival = FeedArrival{ .mRequest = std::move(job.mRequest), .mOutcome = std::move(outcome) };
                job = Job{};
                break;
            }
            return filed;
        });
        return arrival;
    }

    void TextureHands::forget(const FeedTicket ticket)
    {
        mMonitor.under([&] {
            for (std::size_t age = 0; age < mCount; ++age)
                if (Job& job = jobAt(age); job.mRequest.mTicket == ticket)
                    job.mForgotten = true;
        });
    }

    void TextureHands::giveBack(FeedMade&& made)
    {
        // A ring that is full destroys the completion where it stands, on the caller's thread: a bound, not a wait.
        if (!mMonitor.give([&] { return fileGivenBack(made); }))
        {
            const FeedMade dropped = std::move(made);
        }
    }

    void TextureHands::flush()
    {
        mMonitor.await([&] { return isEveryJobDone(); });
    }

    bool TextureHands::isIdle()
    {
        return mMonitor.under([&] { return isEveryJobDone(); });
    }

    ContentStats TextureHands::takeStats()
    {
        return mMonitor.under([&] { return std::exchange(mStats, ContentStats{}); });
    }

    std::size_t TextureHands::getScratchBytes()
    {
        // Until no hand is in a turn, its letting go among it (`Misc::Monitor::serve`'s `idle`).
        mMonitor.await([] { return false; });
        assert(isIdle() && "a hand's scratch asked while it works");
        std::size_t bytes = 0;
        for (const std::unique_ptr<Hand>& hand : mHands)
            bytes += hand->mContent.chainScratch().total();
        return bytes;
    }

    FeedOutcome TextureHands::make(Hand& hand, const FeedRequest& request, PoolCredit credit)
    {
        // **The header a model holds, keyed by its derivation**: a chain the store holds whole reads nothing of the
        // file, and a run reads its texels through the header.
        const osg::Image& file = *request.mFile;
        const TextureEncoding encoding = request.mEncoding;
        const TexelsTurn turn(file);
        if (pooledBytesOf(request) > BufferPool::sClassMost)
            return FeedFailed{ .mCause = Refused::Texture, .mWhy = std::string(sPastTheLargestBuffer) };

        osg::ref_ptr<const osg::Image> pixels;
        std::optional<MadeLayout> layout;
        // Whether a chain was asked and its run not admitted: what cannot stand as its file then is asked again.
        bool unadmitted = false;
        if (isChainMade(file, encoding))
        {
            if (request.mPartner != nullptr)
            {
                const ConversionPass::Input input{
                    .mImage = file, .mPartner = *request.mPartner, .mEncoding = encoding, .mRead = &pixels
                };
                const Making making = hand.mContent.convert(input, request.mLevel, credit, hand.mChain);
                if (making == Making::Made)
                    layout = ConversionPass::madeLayout(input, hand.mChain.mForm);
                unadmitted = making == Making::NotAdmitted;
            }
            else
            {
                const ChainPass::Input input{ .mImage = file, .mEncoding = encoding, .mRead = &pixels };
                const Making making = hand.mContent.chain(input, request.mLevel, credit, hand.mChain);
                if (making == Making::Made)
                    layout = ChainPass::madeLayout(input, hand.mChain.mForm);
                unadmitted = making == Making::NotAdmitted;
            }
        }

        FeedMade made;
        if (layout.has_value())
        {
            // Held from the first level the request asked, as the hand read it: every level of the chain described,
            // those before the first at nought and held nowhere.
            layout->mFirst = hand.mChain.mFirst;
            PooledBuffer chain = std::exchange(hand.mChain.mBytes, PooledBuffer());
            assert(chain.bytes().size() == layout->bytes() && "a chain of another length than its levels");
            const std::span<MipLevel> levels = made.layLevels(layout->mCount);
            layout->lay(levels);
            made.mTexels = TextureData{ .mFormat = layout->mFormat,
                .mEncoding = encoding,
                .mWidth = levels.front().mWidth,
                .mHeight = levels.front().mHeight,
                .mBytes = chain.bytes(),
                .mLevels = levels,
                .mName = SceneUtil::EmbeddedImage::nameOf(file) };
            made.mHolds = std::move(chain);
        }
        else
        {
            hand.mChain.mBytes = PooledBuffer();
            // **A slot whose texels the trace cannot read as the file holds them stands only as made**: a normal map
            // of two channels (`decodeNormal`) and a classic `_spec`, whose chain was not made.
            if (encoding == TextureEncoding::ConvertedSpecular
                || (encoding == TextureEncoding::Normal && readFormat(file, encoding) == TextureFormat::Bc5Unorm))
            {
                if (unadmitted)
                    return FeedDeferred{};
                return FeedFailed{ .mCause = Refused::Texture, .mWhy = "its chain could not be made" };
            }
            const Result<FilePlan, std::string> planned = planFile(file, encoding);
            if (!planned.isOk())
                return FeedFailed{ .mCause = Refused::Texture, .mWhy = planned.error() };
            const FilePlan& plan = planned.value();
            // A file whose chain was to be made has the chain's room, which its own laid texels may pass. **Said of the
            // header, before a texel is read**: a file read whole to be deferred was read again at every ask, and its
            // texels stood in the cache while the system was short of memory.
            const bool fits = plan.mLaidBytes <= credit.getCharged();
            if (!fits && unadmitted)
                return FeedDeferred{};

            if (pixels == nullptr)
            {
                const Result<osg::ref_ptr<const osg::Image>, Resource::TexelsUnread> read
                    = readTexels(file, TexelRead::File, hand.mContent.texelReads());
                if (!read.isOk())
                    return FeedFailed{ .mCause = Refused::Texture, .mWhy = std::string(describe(read.error())) };
                pixels = read.value();
            }
            if (!fits)
                return FeedFailed{ .mCause = Refused::Texture,
                    .mWhy = "its texels laid out take more room than its chain was asked" };

            // **The file as it stands, in the room its request was admitted with**: laid in a buffer of the pool where
            // its texels are not uploaded as it holds them, and held itself, charged, where they are.
            const auto describeInto = [&](const std::span<std::byte> into) -> std::optional<FeedFailed> {
                Result<TextureData, std::string> described
                    = describeImage(*pixels, plan.mFormat, encoding, made.layLevels(plan.mLevels), into);
                if (!described.isOk())
                    return FeedFailed{ .mCause = Refused::Texture, .mWhy = described.error() };
                made.mTexels = described.value();
                return std::nullopt;
            };
            if (plan.mLaidBytes > 0)
            {
                PooledBuffer buffer = std::move(credit).spend(plan.mLaidBytes);
                if (std::optional<FeedFailed> failed = describeInto(buffer.bytes()))
                    return std::move(*failed);
                made.mHolds = std::move(buffer);
            }
            else
            {
                if (std::optional<FeedFailed> failed = describeInto({}))
                    return std::move(*failed);
                made.mHolds = HeldFile{ .mImage = pixels, .mCharge = std::move(credit) };
            }
        }
        made.mShape = shapeOfTexels(made.mTexels);
        return made;
    }

    void TextureHands::serve(Hand& hand, const std::stop_token& stop)
    {
        Job* job = nullptr;
        FeedRequest request;
        PoolCredit credit;
        bool forgotten = false;
        hand.mLetGo.reserve(sInFlightMost);
        mMonitor.serve(
            stop,
            [&] {
                if (mGivenBackCount > 0)
                    return true;
                for (std::size_t age = 0; age < mCount; ++age)
                    if (std::holds_alternative<Queued>(jobAt(age).mState))
                        return true;
                return false;
            },
            [&] {
                // What was given back, to destroy outside the lock, and the oldest job asked, where there is one.
                for (std::size_t at = 0; at < mGivenBackCount; ++at)
                    hand.mLetGo.push_back(std::move(mGivenBack[at]));
                mGivenBackCount = 0;
                job = nullptr;
                for (std::size_t age = 0; age < mCount && job == nullptr; ++age)
                    if (Job& queued = jobAt(age); std::holds_alternative<Queued>(queued.mState))
                    {
                        credit = std::move(std::get<Queued>(queued.mState).mCredit);
                        queued.mState = InHand{};
                        request = queued.mRequest;
                        forgotten = queued.mForgotten;
                        job = &queued;
                    }
            },
            [&](const std::stop_token&) {
                hand.mLetGo.clear();
                if (job == nullptr)
                    return;
                // **A job forgotten before it started is cancelled**: nothing waits for what it would read, and the
                // room it was admitted with goes back with its credit.
                FeedOutcome outcome
                    = forgotten ? FeedOutcome(FeedFailed{}) : make(hand, request, std::exchange(credit, PoolCredit()));
                credit = PoolCredit();
                request = FeedRequest{};
                ContentStats stats = hand.mContent.takeStats();
                if (forgotten)
                    ++stats.mTexelReads.mCancelled;
                mMonitor.hand([&] {
                    mStats += stats;
                    job->mState = Done{ .mOutcome = std::move(outcome) };
                    job = nullptr;
                });
            },
            [&] {
                // **A hand lets go of its chains' scratch before it waits with nothing to make**: one miss on a 4096
                // map held some 106 MB on its thread for the session, and of two hands that missed at once neither
                // was the one hand in a turn that let go.
                hand.mContent.letGoChainScratch();
            });
    }
}
