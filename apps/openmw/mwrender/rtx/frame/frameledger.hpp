#pragma once

#include <chrono>
#include <optional>

#include <apps/openmw/mwrender/framesaside.hpp>
#include <components/common/vitals/frameshare.hpp>
#include <components/rtx/renderer/framespend.hpp>

namespace MWRender {
/// **What a frame of the world spent outside its own work, and the frame behind it closed**: the gap from one
/// frame of the world leaving the renderer to the next arriving is the game's update and what stood aside in it,
/// and only the object that stamps both ends can measure it.
///
/// **A gap, a span and a close exist only with a frame behind**: the first frame of a session arrives through
/// nothing, where a stamp read before any frame left made its update the clock's whole age.
class FrameLedger {
public:
    using Clock = std::chrono::steady_clock;

    /// What a world frame's arrival came to.
    struct Arrival {
        /// `Update`, `Interface`, `Hidden`, `Sleep`, `Frame`, `Present` and the host's states of its spend, each nought
        /// with no frame behind, and every other timing nought for the frame to fill.
        Rtx::FrameSpend mSpend;

        /// The frame behind, closed by this one's arrival (`Rtx::FrameSpend::closedBy`); nothing on the first.
        std::optional<Rtx::FrameSpend> mClosed;
    };

    /// A frame of the world arrived at `now`, through what stood `aside` and after the pacer `held` it: the
    /// whole frame is measured from one arrival to the next, as a player feels it. Takes the presents summed
    /// since the last arrival, the frame behind's own and the interface's, whether or not this frame traces.
    /// @param share what states the thread was in since the last arrival.
    Arrival arrive(
        Clock::time_point now,
        const AsideSpan& aside,
        Clock::duration held,
        const Common::FrameShare& share
    );

    /// One present of the interface's own frame: one of `Present`'s, and inside the interface's span, which a
    /// loading screen presents as often as it likes inside.
    void addInterfacePresent(Clock::duration took);

    /// The world's frame left the renderer at `now` by its one exit, its `present` behind it: what the next
    /// arrival's update is measured from, and the `spend` it closes.
    void leave(Clock::time_point now, Clock::duration present, const Rtx::FrameSpend& spend);

private:
    struct Behind {
        Clock::time_point mArrived;
        Clock::time_point mLeft;
        Rtx::FrameSpend mSpend;
    };

    std::optional<Behind> mBehind;

    /// Engaged from `arrive` to `leave`.
    std::optional<Clock::time_point> mArrived;

    /// Every present since the last arrival, and the interface's among them.
    Clock::duration mPresents{};
    Clock::duration mInterfacePresents{};
};
} // namespace MWRender
