#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

#include <components/rtx/common/deviceepoch.hpp>
#include <components/rtx/common/slotledger.hpp>

#include "residencydevice.hpp"
#include "residencyop.hpp"
#include "slot.hpp"

namespace Rtx
{
    /// **A device with no card that keeps residency's contract** (`ResidencyDevice`): prices by formula, a budget a
    /// test sets, and its events a frame late, as a card's are. It asserts what a card would corrupt silently: a slot
    /// stood twice, a slot reused before the epoch it was given back at finished, a slot read by the hand-over that
    /// writes it, an operation into a block that has not arrived, and a block given back with something in it.
    class NullDevice final : public ResidencyDevice
    {
    public:
        /// The bytes a price is rounded to, an acceleration structure's alignment.
        static constexpr std::uint64_t sAlignment = 256;

        /// The longest side the device takes.
        static constexpr std::uint32_t sSideMost = 16384;

        /// @param arenas one arena for both kinds, or two.
        explicit NullDevice(std::uint64_t capBytes, std::size_t arenas = 1);

        ArenaIndex arenaOf(SlotKind kind) const override;
        std::optional<ContentPrice> priceImage(const ImageShape& shape) const override;
        ContentPrice priceStructure(const StructureShape& shape) const override;
        ContentBudget openFrame(DeviceEvents& events) override;
        DeviceEpoch handOver(SceneSlot slot, const SceneDesc& scene, std::span<const ResidencyOp> ops) override;

        /// The last epoch handed out: nothing reads a slot here but a hand-over.
        DeviceEpoch retireEpoch() const override { return getLastEpoch(); }
        void awaitBlocks() override {}
        void acquireBlock(BlockIndex block, ArenaIndex arena, std::uint64_t bytes) override;
        void releaseBlock(BlockIndex block) override;

        void setCap(std::uint64_t capBytes) { mCapBytes = capBytes; }

        /// A scene's slot let go of or built anew: whatever it stood retires at the last epoch handed out, as a card's
        /// images go with the scene (`SceneHolder::dropViewScene`, `standScene`).
        void forgetScene(SceneSlot scene);

        /// The next block asked is refused.
        void refuseNextBlock() { mRefuseNext = true; }

        /// A block asked from now is answered at the `openings`-th frame opened after it, the next by default: a
        /// card's own thread answers when it has made the block.
        void answerBlocksAfter(std::uint32_t openings);

        /// What a structure built at `built` bytes is answered tight at: a half, as a card's run.
        static std::uint64_t tightOf(std::uint64_t built);

        /// What it was handed, for a test to read.
        std::span<const ResidencyOp> getLastOps() const { return mLastOps; }
        std::size_t getBlocksHeld() const { return mBlocks.size(); }

        /// How many blocks it was ever asked, refused ones among them.
        std::uint32_t getBlocksAsked() const { return mBlocksAsked; }
        DeviceEpoch getLastEpoch() const { return DeviceEpoch{ .mValue = mEpoch }; }

    private:
        enum class SlotUse : std::uint8_t
        {
            Free,
            Live,
            Retiring,
        };

        struct SlotRecord
        {
            SlotUse mUse = SlotUse::Free;
            DeviceEpoch mStoodAt;
            DeviceEpoch mRetiredAt;

            /// The scene it stands for and the block it stands in, while it is live or retiring.
            SceneSlot mScene;
            BlockIndex mBlock = sNoRow;
        };

        struct BlockRecord
        {
            std::uint64_t mBytes = 0;
            bool mArrived = false;
        };

        /// A block asked and not yet answered: how many openings are left, and what the answer is.
        struct BlockAsked
        {
            BlockIndex mBlock = sNoRow;
            std::uint32_t mOpeningsLeft = 1;
            bool mRefused = false;
        };

        using SlotKey = std::tuple<std::uint32_t, std::uint16_t>;

        void stand(const SlotPlace& place, SceneSlot scene);
        void give(Slot slot, DeviceEpoch at);

        std::uint64_t mCapBytes;
        std::size_t mArenas;
        std::uint64_t mEpoch = 0;

        /// What the events last said finished, which nothing may be reused before, and the last epoch handed over when
        /// they said it, which the next events say finished.
        DeviceEpoch mFinished;
        DeviceEpoch mHandedAtOpen;

        std::map<SlotKey, SlotRecord> mSlots;
        std::map<std::uint32_t, BlockRecord> mBlocks;
        std::vector<BlockAsked> mAsked;
        std::uint32_t mBlocksAsked = 0;
        std::uint32_t mAnswerAfter = 1;
        bool mRefuseNext = false;

        /// The structures built a frame ago, answered tight by the next events.
        std::vector<TightSize> mBuilt;
        std::vector<ResidencyOp> mLastOps;
    };

    /// **A feed with no files**: every request made on the frame after it was asked, in the order asked, at most
    /// `sInFlightMost` in flight, a texture a test names failed or deferred, and one a test names taking room, which
    /// it has where the test says so and `FeedRoom` is open.
    class NullFeed final : public TextureFeed
    {
    public:
        static constexpr std::size_t sInFlightMost = 64;

        FeedAdmission ask(FeedRequest request, FeedRoom room) override;
        std::optional<FeedArrival> take() override;
        void forget(FeedTicket ticket) override;

        /// Destroyed where it stands, and counted: the null feed has no thread.
        void giveBack(FeedMade&& made) override;

        /// How many completions it was given back.
        std::uint32_t getGivenBack() const { return mGivenBack; }

        /// What `ask` takes from now on arrives the frame after: what a frame calls before it hands over.
        void nextFrame();

        /// Every request of this texture fails.
        void fail(TextureIndex texture) { mFailing.push_back(texture); }

        /// The next `times` requests of this texture to arrive are deferred, and those after them made.
        void defer(TextureIndex texture, std::uint32_t times) { mDeferring.push_back(Deferring{ texture, times }); }

        /// Every request of this texture is made in `shape`, where it is made in the shape asked: a file a chain was
        /// made of anew, or widened.
        void answerShape(TextureIndex texture, const ImageShape& shape) { mShapes.emplace_back(texture, shape); }

        /// Every request of this texture takes room, which the feed has while `hasRoom` says so.
        void takesRoom(TextureIndex texture) { mRoomy.push_back(texture); }
        void setRoom(bool hasRoom) { mHasRoom = hasRoom; }

        std::span<const FeedRequest> getAsked() const { return mAllAsked; }

    private:
        struct InFlight
        {
            FeedRequest mRequest;
            bool mReady = false;
            bool mForgotten = false;
        };

        struct Deferring
        {
            TextureIndex mTexture;
            std::uint32_t mTimesLeft = 0;
        };

        std::deque<InFlight> mInFlight;
        std::vector<TextureIndex> mFailing;
        std::vector<Deferring> mDeferring;
        std::vector<std::pair<TextureIndex, ImageShape>> mShapes;
        std::vector<TextureIndex> mRoomy;
        bool mHasRoom = true;
        std::uint32_t mGivenBack = 0;
        std::vector<FeedRequest> mAllAsked;
    };
}
