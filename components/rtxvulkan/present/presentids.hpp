#pragma once

#include <array>
#include <cassert>
#include <cstdint>
#include <optional>

namespace Rtx
{
    /// The ids the presents of one swapchain handle carry, and which of them a frame waits for
    /// (`Swapchain::awaitLatency`). A handle's own, so a new handle starts a new one.
    class PresentIds
    {
    public:
        /// The id the next present carries. **Spent whether or not the queue takes it**: an id passed once is never
        /// passed again on the handle (`VUID-VkPresentIdKHR-presentIds-04999`), and a present the surface refused
        /// as out of date may be followed by another before the presenter rebuilds.
        constexpr std::uint64_t pass() { return ++mPassed; }

        /// The queue took the present the last id was passed with.
        constexpr void queued()
        {
            assert(mPassed != 0 && "a present queued that passed no id");
            assert(mQueued[0] != mPassed && "one present queued twice");
            mQueued = { mPassed, mQueued[0] };
        }

        /// The present a frame waits for before its input: the one before the last the queue took, which the next
        /// present makes two behind the screen. Nothing until the queue took two, and nothing for a present a frame
        /// waited for already, so one the screen never shows is waited for once.
        constexpr std::optional<std::uint64_t> takeAwaited()
        {
            const std::uint64_t awaited = mQueued[1];
            assert(awaited >= mAwaited && "the ids the queue took went backwards");
            if (awaited == mAwaited)
                return std::nullopt;
            mAwaited = awaited;
            return awaited;
        }

    private:
        std::uint64_t mPassed = 0;

        /// Of the last two presents the queue took, the latest first; nought where it took none.
        std::array<std::uint64_t, 2> mQueued{};

        /// What `takeAwaited` answered last; nought where it answered none.
        std::uint64_t mAwaited = 0;
    };
}
