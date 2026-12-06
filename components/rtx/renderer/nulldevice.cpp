#include "nulldevice.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <optional>
#include <variant>

#include <components/rtx/image/textureformat.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::uint64_t roundUp(const std::uint64_t value, const std::uint64_t to)
        {
            return (value + to - 1) / to * to;
        }
    }

    NullDevice::NullDevice(const std::uint64_t capBytes, const std::size_t arenas)
        : mCapBytes(capBytes)
        , mArenas(arenas)
    {
        assert((arenas == 1 || arenas == 2) && "a null device of one arena or two");
    }

    ArenaIndex NullDevice::arenaOf(const SlotKind kind) const
    {
        return mArenas == 2 && kind == SlotKind::Buffer ? ArenaIndex{ 1 } : ArenaIndex{ 0 };
    }

    std::optional<ContentPrice> NullDevice::priceImage(const ImageShape& shape) const
    {
        if (shape.mFormat == TextureFormat::Unnamed || shape.mWidth > sSideMost || shape.mHeight > sSideMost
            || shape.mLevels == 0)
            return std::nullopt;
        // The texels of every level, as a card charges them before its own granule.
        const TexelLayout layout = layoutOf(shape.mFormat);
        std::uint64_t bytes = 0;
        for (std::uint8_t level = 0; level < shape.mLevels; ++level)
            bytes += layout.levelBytes(std::max(shape.mWidth >> level, 1u), std::max(shape.mHeight >> level, 1u));
        return ContentPrice{ .mBytes = roundUp(bytes, sAlignment), .mAlignment = sAlignment };
    }

    ContentPrice NullDevice::priceStructure(const StructureShape& shape) const
    {
        // A loose build at 64 bytes a triangle, a refitted one half again.
        const std::uint64_t perTriangle = shape.mRefits ? 96 : 64;
        return ContentPrice{ .mBytes = roundUp(perTriangle * shape.mTriangles + sAlignment, sAlignment),
            .mAlignment = sAlignment };
    }

    std::uint64_t NullDevice::tightOf(const std::uint64_t built)
    {
        return std::max(roundUp(built / 2, sAlignment), sAlignment);
    }

    ContentBudget NullDevice::openFrame(DeviceEvents& events)
    {
        events.clear();
        // **A frame late**: what was handed over before the last opening is done, as a card two frames in flight
        // finishes it, and what was handed over since by the next.
        mFinished = mHandedAtOpen;
        mHandedAtOpen = DeviceEpoch{ .mValue = mEpoch };
        events.mFinished = mFinished;
        for (BlockAsked& asked : mAsked)
        {
            if (--asked.mOpeningsLeft > 0)
                continue;
            (asked.mRefused ? events.mBlocksRefused : events.mBlocksArrived).push_back(asked.mBlock);
            if (asked.mRefused)
                mBlocks.erase(asked.mBlock.at());
            else
                mBlocks[asked.mBlock.at()].mArrived = true;
        }
        std::erase_if(mAsked, [](const BlockAsked& asked) { return asked.mOpeningsLeft == 0; });
        events.mTightSizes = std::move(mBuilt);
        mBuilt.clear();
        for (auto& [key, record] : mSlots)
            if (record.mUse == SlotUse::Retiring && record.mRetiredAt <= mFinished)
                record.mUse = SlotUse::Free;
        return ContentBudget{ .mCapBytes = mCapBytes };
    }

    void NullDevice::stand(const SlotPlace& place, const SceneSlot scene)
    {
        const Slot slot = place.mSlot;
        assert(!slot.mSlab.isNone() && "an operation into no slot");
        assert(!place.mBlock.isNone() && "an operation into no block");
        [[maybe_unused]] const auto block = mBlocks.find(place.mBlock.at());
        assert(block != mBlocks.end() && "an operation into a block the device was never asked");
        assert(block->second.mArrived && "an operation into a block that has not arrived");
        assert(place.mOffset < block->second.mBytes && "an operation past its block");
        SlotRecord& record = mSlots[SlotKey(slot.mSlab.at(), slot.mAt)];
        assert(record.mUse != SlotUse::Live && "a slot stood twice");
        assert(record.mUse != SlotUse::Retiring && "a slot stood before the epoch it was given back at finished");
        record.mUse = SlotUse::Live;
        record.mStoodAt = DeviceEpoch{ .mValue = mEpoch };
        record.mScene = scene;
        record.mBlock = place.mBlock;
    }

    void NullDevice::forgetScene(const SceneSlot scene)
    {
        for (auto& [key, record] : mSlots)
            if (record.mUse == SlotUse::Live && record.mScene == scene)
            {
                record.mUse = SlotUse::Retiring;
                record.mRetiredAt = retireEpoch();
            }
    }

    void NullDevice::give(const Slot slot, const DeviceEpoch at)
    {
        SlotRecord& record = mSlots[SlotKey(slot.mSlab.at(), slot.mAt)];
        assert(record.mUse == SlotUse::Live && "a slot given back that stood nothing");
        assert(record.mStoodAt != at && "a slot read by the hand-over that writes it");
        record.mUse = SlotUse::Retiring;
        record.mRetiredAt = at;
    }

    DeviceEpoch NullDevice::handOver(
        const SceneSlot slot, const SceneDesc& /*scene*/, const std::span<const ResidencyOp> ops)
    {
        const DeviceEpoch epoch{ .mValue = ++mEpoch };
        mLastOps.assign(ops.begin(), ops.end());
        for (const ResidencyOp& op : ops)
            std::visit(
                [&]<class Op>(const Op& doing) {
                    if constexpr (std::is_same_v<Op, StandImage>)
                    {
                        stand(doing.mTo, slot);
                        if (doing.mFrom.has_value())
                            give(*doing.mFrom, epoch);
                    }
                    else if constexpr (std::is_same_v<Op, DropImage> || std::is_same_v<Op, DropStructure>)
                        give(doing.mFrom, epoch);
                    else if constexpr (std::is_same_v<Op, BuildStructure>)
                    {
                        stand(doing.mLoose, slot);
                        // A refitted structure is never made tight, and answers nothing.
                        if (doing.mBytes > 0)
                            mBuilt.push_back(TightSize{ .mScene = slot,
                                .mMesh = doing.mMesh,
                                .mGeneration = doing.mGeneration,
                                .mBytes = tightOf(doing.mBytes) });
                    }
                    else if constexpr (std::is_same_v<Op, CopyStructure>)
                    {
                        stand(doing.mTo, slot);
                        give(doing.mFrom, epoch);
                    }
                },
                op);
        return epoch;
    }

    void NullDevice::answerBlocksAfter(const std::uint32_t openings)
    {
        assert(openings > 0 && "a block answered before a frame opened");
        mAnswerAfter = openings;
    }

    void NullDevice::acquireBlock(const BlockIndex block, const ArenaIndex arena, const std::uint64_t bytes)
    {
        assert(static_cast<std::size_t>(arena) < mArenas && "a block of an arena the device has not");
        assert(!mBlocks.contains(block.at()) && "a block asked twice");
        mBlocks.emplace(block.at(), BlockRecord{ .mBytes = bytes });
        mAsked.push_back(BlockAsked{
            .mBlock = block, .mOpeningsLeft = mAnswerAfter, .mRefused = std::exchange(mRefuseNext, false) });
        ++mBlocksAsked;
    }

    void NullDevice::releaseBlock(const BlockIndex block)
    {
        const auto held = mBlocks.find(block.at());
        assert(held != mBlocks.end() && "a block given back that was never held");
        assert(held->second.mArrived && "a block given back before it arrived");
        assert(std::ranges::none_of(mSlots, [&](const auto& slot) {
            return slot.second.mUse != SlotUse::Free && slot.second.mBlock == block;
        }) && "a block given back with something in it");
        mBlocks.erase(held);
    }

    FeedAdmission NullFeed::ask(FeedRequest request, const FeedRoom room)
    {
        if (mInFlight.size() >= sInFlightMost)
            return FeedAdmission::NoSlot;
        if (std::ranges::find(mRoomy, request.mTexture) != mRoomy.end() && (room == FeedRoom::Closed || !mHasRoom))
            return FeedAdmission::NoRoom;
        mAllAsked.push_back(request);
        mInFlight.push_back(InFlight{ .mRequest = std::move(request) });
        return FeedAdmission::Admitted;
    }

    void NullFeed::nextFrame()
    {
        for (InFlight& flight : mInFlight)
            flight.mReady = true;
    }

    std::optional<FeedArrival> NullFeed::take()
    {
        while (!mInFlight.empty() && mInFlight.front().mReady)
        {
            const InFlight flight = mInFlight.front();
            mInFlight.pop_front();
            if (flight.mForgotten)
                continue;
            const bool fails = std::ranges::find(mFailing, flight.mRequest.mTexture) != mFailing.end();
            // Made in the shape asked unless a test names another, with no texels: the null device uploads nothing.
            const auto shaped
                = std::ranges::find(mShapes, flight.mRequest.mTexture, &decltype(mShapes)::value_type::first);
            if (fails)
                return FeedArrival{ .mRequest = flight.mRequest,
                    .mOutcome = FeedFailed{ .mCause = Refused::Texture, .mWhy = "failed" } };
            if (const auto deferring = std::ranges::find(mDeferring, flight.mRequest.mTexture, &Deferring::mTexture);
                deferring != mDeferring.end() && deferring->mTimesLeft > 0)
            {
                --deferring->mTimesLeft;
                return FeedArrival{ .mRequest = flight.mRequest, .mOutcome = FeedDeferred{} };
            }
            FeedMade made;
            made.mShape = shaped != mShapes.end() ? shaped->second : flight.mRequest.mShape;
            return FeedArrival{ .mRequest = flight.mRequest, .mOutcome = std::move(made) };
        }
        return std::nullopt;
    }

    void NullFeed::giveBack(FeedMade&& made)
    {
        const FeedMade gone = std::move(made);
        ++mGivenBack;
    }

    void NullFeed::forget(const FeedTicket ticket)
    {
        for (InFlight& flight : mInFlight)
            if (flight.mRequest.mTicket == ticket)
                flight.mForgotten = true;
    }
}
