#include "nullfeed.hpp"

#include <algorithm>
#include <optional>
#include <utility>

#include <components/rtx/scene/refusal.hpp>

namespace Rtx::Testing
{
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
