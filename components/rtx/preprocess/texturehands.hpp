#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

#include <osg/Image>

#include <components/misc/monitor.hpp>
#include <components/rtx/common/bufferpool.hpp>
#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/preprocess/texture/chainadmission.hpp>

#include "contentstats.hpp"
#include "texturefeed.hpp"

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
    /// Whether `file` read as `encoding` has its chain made: none in a format the scene refuses (`describeImage`) or
    /// at a side no build lays (`ChainBuild::buildsAt`); a
    /// normal or data map's, whose replacers' chains use wrong filters; any file's that carries none and is more than a
    /// texel; and a loose file's, encoded to BC7 (`ChainPass`). A block colour's own chain stands as the file holds it.
    bool isChainMade(const osg::Image& file, TextureEncoding encoding);

    /// **The shape a file's texels stand as**, from its header alone: its own chain, or the chain made of it in the
    /// form `ChainPass` makes for the file's kind. A BC1 file of one level with a cut is made in BC7 where this says
    /// its own format, which only its texels tell: the completion answers the shape it was made in.
    ImageShape shapeOfFile(const osg::Image& file, const osg::Image* partner, TextureEncoding encoding);

    /// **The most of a `BufferPool` a request's texels take**, from its file's header alone: the larger of the chains
    /// any form of it is made in (`ChainForm::Bc7`, `ChainForm::Own`), from the first level asked, read from the store
    /// or made; and for a file whose own texels stand, what they are laid in where they are not uploaded as the file
    /// holds them, and the file's own bytes where they are, which no buffer is bought for and the pool is charged all
    /// the same.
    std::size_t pooledBytesOf(const FeedRequest& request);

    /// **The feed over threads of their own** (`TextureFeed`), in place of a table of what was read: each request a job
    /// in a ring of `sInFlightMost`, a hand reading the file's texels through its header or making its chain again
    /// from its finest level (`ChainPass`, `ConversionPass`) through the store, and describing what the device uploads.
    /// Completions are taken in the order asked. Pinned: the threads reach every member.
    ///
    /// **A request is admitted with the room its texels take** (`pooledBytesOf`, `BufferPool::reserve`), in the order
    /// asked, and refused where the pool has none or the asker closed it (`FeedRoom`): completions leave in that
    /// order, each holding its room until it is given back, so room taken by a hand as it found it let a request asked
    /// later fill the pool and the first wait for ever on room only the ones behind it held (#77). Admitted, a job
    /// never waits. **Every request, a file whose own texels stand among them**: sixty-four standing files in flight
    /// were 1.4 GiB no pool counted, when the device was shortest of room.
    ///
    /// **A completion given back is destroyed by a hand** (`giveBack`), as one forgotten is: a file's last hold let go
    /// of on the frame's thread was megabytes freed there.
    class TextureHands final : public TextureFeed
    {
    public:
        /// The most requests in flight: a hand-over's arrivals at the busiest cell.
        static constexpr std::size_t sInFlightMost = 64;

        /// **The buffers the made chains are read into, 256 MiB charged and free**: a 4096-square map's whole chain in
        /// BC7 is 21 MiB, in a class of 32, so eight stand between the hands and the uploads before a request waits
        /// to be asked.
        static constexpr std::size_t sPoolBytes = std::size_t{ 256 } << 20;

        /// @param store where the chains are found and kept, or null for none.
        /// @param pool what the made chains are read into, which outlives this and every completion it hands out, and
        ///        which nothing else reserves from: what the frame's thread finds free stays free until it asks.
        /// @param hands how many threads make them.
        /// @param memory the one sampler of the system's memory, which a making is admitted against, or null for none.
        TextureHands(
            ContentStore::Store* store, BufferPool& pool, std::size_t hands, const Resource::MemoryArbiter* memory);

        /// Stops every thread, dropping what is queued.
        ~TextureHands();

        TextureHands(const TextureHands&) = delete;
        TextureHands& operator=(const TextureHands&) = delete;

        FeedAdmission ask(FeedRequest request, FeedRoom room) override;
        std::optional<FeedArrival> take() override;
        void forget(FeedTicket ticket) override;
        void giveBack(FeedMade&& made) override;

        /// Waits until every request asked is made: what a settled run waits on, so two processes stand one image on
        /// one frame.
        void flush();

        /// Whether nothing is queued or being made.
        bool isIdle();

        /// What every thread's preprocessor cost since the last take, its jobs' whole.
        ContentStats takeStats();

        /// What every hand keeps of its chains' scratch once every hand is at rest, which this waits for: nought, as
        /// each lets go of it before it waits with nothing to make.
        std::size_t getScratchBytes();

    private:
        /// **What a job is at**: asked, holding the room it was admitted with; in a hand; or made, holding what it came
        /// to. One of the three, so none is made with nothing to show.
        struct Queued
        {
            PoolCredit mCredit;
        };

        struct InHand
        {
        };

        struct Done
        {
            FeedOutcome mOutcome;
        };

        struct Job
        {
            FeedRequest mRequest;
            bool mForgotten = false;
            std::variant<Queued, InHand, Done> mState;
        };

        struct Hand;

        void serve(Hand& hand, const std::stop_token& stop);

        /// What a hand makes of `request` with the room `credit` reserved. **A chain not admitted is the file as it
        /// stands wherever the trace reads the file so**, and deferred where it does not: a classic `_spec`, a normal
        /// map of two channels, a file whose laid texels pass the room its chain was asked. A request deferred reads
        /// nothing of its file, and whatever it came to, the file's texels are let go of.
        FeedOutcome make(Hand& hand, const FeedRequest& request, PoolCredit credit);

        Job& jobAt(std::size_t age) { return mJobs[(mFront + age) % mJobs.size()]; }

        /// Whether every job asked is made. Under the lock.
        bool isEveryJobDone();

        /// Files `made` for a hand to destroy where the ring has room, and answers whether it did. Under the lock.
        bool fileGivenBack(FeedMade& made);

        ContentStore::Store* const mStore;

        BufferPool& mPool;

        /// What admits a chain any hand makes, against the system's memory less what the others' makings hold.
        ChainAdmission mAdmission;

        Misc::Monitor mMonitor;

        /// The jobs in the order asked, `mCount` of them from `mFront` on: a ring, so a request allocates nothing.
        std::array<Job, sInFlightMost> mJobs;
        std::size_t mFront = 0;
        std::size_t mCount = 0;

        /// The completions given back and the forgotten ones made, for the next hand to destroy: as many as are in
        /// flight at the most, so one given back past them is destroyed where it stands.
        std::array<FeedMade, sInFlightMost> mGivenBack;
        std::size_t mGivenBackCount = 0;
        ContentStats mStats;

        /// Each thread's own preprocessor and its thread, last, so the threads are joined before the members they read
        /// go.
        std::vector<std::unique_ptr<Hand>> mHands;
    };
}
