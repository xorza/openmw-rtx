#pragma once

#include <optional>
#include <string_view>

#include <apps/openmw/mwrender/framesaside.hpp>
#include <components/misc/cstringview.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/frametimehistogram.hpp>

#include "frameledger.hpp"
#include "frametimer.hpp"

namespace MWRender
{
    /// How the frames ran: this frame's arrival, the stretch since a cut, the session, and the title's rate.
    class SessionTimes
    {
    public:
        /// A frame of the world arrived (`FrameLedger::arrive`). The frame that closes counts towards the stretch and
        /// the session where the game was not `paused` for this one: the span the arrival closes is the frame before's
        /// work with this frame's update, which is where a hitch is read, a cell's placement showing in the frame that
        /// placed it.
        FrameLedger::Arrival arrive(
            FrameLedger::Clock::time_point now, const AsideSpan& aside, FrameLedger::Clock::duration held, bool paused);

        /// `FrameLedger::addInterfacePresent`.
        void addInterfacePresent(FrameLedger::Clock::duration took) { mLedger.addInterfacePresent(took); }

        /// `FrameLedger::leave`.
        void leave(
            FrameLedger::Clock::time_point now, FrameLedger::Clock::duration present, const Rtx::FrameSpend& spend)
        {
            mLedger.leave(now, present, spend);
        }

        /// `FrameTimer::addFrame` and `FrameTimer::writeTitle`.
        bool addToTitle(double frameMs) { return mTimer.addFrame(frameMs); }
        Misc::CStringView writeTitle(std::string_view note) { return mTimer.writeTitle(note); }

        /// Ends the stretch, as a cut or a change of worldspace does, and starts the next.
        ///
        /// @return how it ran, or **nothing for one that tells nothing of itself** (`Summary::tellsOfItself`): a cut
        ///         with no frame since the last, as a rest is told as the clock's skip and again as the hour's jump,
        ///         and a run of cuts a few frames apart, whose lines filled a log with medians. Its frames are the
        ///         session's all the same.
        [[nodiscard]] std::optional<Rtx::FrameTimeHistogram::Summary> closeStretch();

        Rtx::FrameTimeHistogram::Summary summariseSession() const { return mSession.summarise(); }

    private:
        FrameLedger mLedger;
        FrameTimer mTimer;
        Rtx::FrameTimeHistogram mStretch;
        Rtx::FrameTimeHistogram mSession;
    };
}
