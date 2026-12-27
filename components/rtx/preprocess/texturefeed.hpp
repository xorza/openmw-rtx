#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>

#include <osg/Image>
#include <osg/ref_ptr>

#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/bufferpool.hpp>
#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/scene/refusal.hpp>

namespace Rtx
{
    /// Which request of the feed a completion answers, never issued twice by one asker.
    enum class FeedTicket : std::uint32_t
    {
    };

    /// **Whether the feed's room is still open to an ask that takes some**: closed once an ask before it in the same
    /// hand-over was refused for room, so the one refused is never passed by those behind it, while an ask that takes
    /// no room still goes.
    enum class FeedRoom : std::uint8_t
    {
        Open,
        Closed,
    };

    /// What the feed answers an ask.
    enum class FeedAdmission : std::uint8_t
    {
        /// In flight, every room its making takes reserved with it.
        Admitted,

        /// Refused for the room its making takes: none left, or `FeedRoom::Closed`. The rest may still go.
        NoRoom,

        /// Refused because every request the feed keeps in flight is: nothing more goes.
        NoSlot,
    };

    /// **One ask of the feed**: a file's texels as a slot reads them, every level from `mLevel` down, for the tenant
    /// `mGeneration` names of the asker's row. What the asker names its scene and row by is handed back whole in the
    /// completion, so the asker keeps no table of what it asked.
    struct FeedRequest
    {
        FeedTicket mTicket{};

        /// The asker's own name for the scene the row is of.
        std::uint8_t mScene = 0;
        TextureIndex mTexture = sNoRow;
        std::uint32_t mGeneration = 0;

        /// The file, its partner where the slot is a converted pair's, and how the slot reads them.
        osg::ref_ptr<const osg::Image> mFile{};
        osg::ref_ptr<const osg::Image> mPartner{};
        TextureEncoding mEncoding = TextureEncoding::Colour;

        /// The shape the asker planned the texels at (`shapeOfFile`), which the completion answers with what they are.
        ImageShape mShape{};

        /// The first level asked, level 0 the finest: a raise asks from the level it rises to, as an arrival does.
        std::uint8_t mLevel = 0;
    };

    /// A file whose own texels stand, held with the room its bytes were admitted with: charged to the pool while the
    /// completion lives, and spent on no buffer.
    struct HeldFile
    {
        osg::ref_ptr<const osg::Image> mImage;
        PoolCredit mCharge;
    };

    /// **The texels made or read**, described as a backend uploads them and holding what the description spans: a
    /// buffer of the feed's pool, the chain made of the file or its texels laid where they could not be uploaded as
    /// they stand, or the file itself, charged to the same pool, so one bound holds every completion in flight. Its
    /// levels are its own table, which a move carries with it. Moved, never copied.
    struct FeedMade
    {
        FeedMade() = default;

        FeedMade(FeedMade&& other) noexcept
            : mHolds(std::move(other.mHolds))
            , mTexels(other.mTexels)
            , mShape(other.mShape)
            , mLevels(other.mLevels)
        {
            repoint(other);
        }

        FeedMade& operator=(FeedMade&& other) noexcept
        {
            if (this != &other)
            {
                mHolds = std::move(other.mHolds);
                mTexels = other.mTexels;
                mShape = other.mShape;
                mLevels = other.mLevels;
                repoint(other);
            }
            return *this;
        }

        FeedMade(const FeedMade&) = delete;
        FeedMade& operator=(const FeedMade&) = delete;
        ~FeedMade() = default;

        /// The table `mTexels`'s levels are laid in, `count` of them: what the maker fills and then describes.
        std::span<MipLevel> layLevels(const std::size_t count)
        {
            assert(count <= mLevels.size() && "more levels than a chain holds");
            const std::span<MipLevel> levels = std::span(mLevels).first(count);
            mTexels.mLevels = levels;
            return levels;
        }

        std::variant<PooledBuffer, HeldFile> mHolds;
        TextureData mTexels{};

        /// What the texels are, which a file whose chain was made in another form than planned answers differently.
        ImageShape mShape{};

    private:
        /// Points the description at this one's own table, as it pointed at `other`'s.
        void repoint(FeedMade& other)
        {
            mTexels.mLevels = std::span<const MipLevel>(mLevels).first(other.mTexels.mLevels.size());
            other.mTexels = TextureData{};
        }

        std::array<MipLevel, sChainLevelsMost> mLevels{};
    };

    /// Content the renderer cannot use, and why: terminal for the tenant.
    struct FeedFailed
    {
        Refused mCause = Refused::Texture;
        std::string mWhy{};
    };

    /// A request the feed could not start and that is worth asking again: nothing was made and nothing is wrong with
    /// the file, the system's memory holding no room for its making now (`ChainAdmission`).
    struct FeedDeferred
    {
    };

    /// What a request came to.
    using FeedOutcome = std::variant<FeedMade, FeedFailed, FeedDeferred>;

    /// A request answered, with the request whole.
    struct FeedArrival
    {
        FeedRequest mRequest;
        FeedOutcome mOutcome;
    };

    /// **Where a texture's texels come from**: requests issued by residency, completions taken in the order asked, so
    /// two processes stand one image on one frame whatever their threads' timing. Only what is in flight is past
    /// recall, and the credit bounds it.
    class TextureFeed
    {
    public:
        /// **Admits `request` where the feed has credit for it**, every room its making takes reserved with it, and
        /// answers whether it did and why not: what is admitted is made without waiting on anything a later request
        /// holds, and what is refused is charged nothing and asked again later. One that takes room is refused where
        /// `room` is closed.
        [[nodiscard]] virtual FeedAdmission ask(FeedRequest request, FeedRoom room) = 0;

        /// The next completion in the order asked, or nothing where it has not come; never blocks.
        virtual std::optional<FeedArrival> take() = 0;

        /// Its completion is dropped as it lands.
        virtual void forget(FeedTicket ticket) = 0;

        /// **A completion its taker is done with**, the device having its copy or its tenant gone: destroyed by
        /// whoever made it and off the taker's thread where the feed has one, since what it holds may be a file's last
        /// hold, megabytes freed.
        virtual void giveBack(FeedMade&& made) = 0;

        TextureFeed(const TextureFeed&) = delete;
        TextureFeed& operator=(const TextureFeed&) = delete;

    protected:
        TextureFeed() = default;
        ~TextureFeed() = default;
    };
}
