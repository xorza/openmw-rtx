#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <components/rtx/common/index.hpp>
#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/preprocess/texturefeed.hpp>

namespace Rtx::Testing
{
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
