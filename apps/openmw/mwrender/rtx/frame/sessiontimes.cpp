#include "sessiontimes.hpp"

#include <optional>

#include <apps/openmw/mwrender/framesaside.hpp>
#include <components/common/vitals/frameshare.hpp>
#include <components/rtx/renderer/frametimehistogram.hpp>

#include "frameledger.hpp"

namespace MWRender {
FrameLedger::Arrival SessionTimes::arrive(
    const FrameLedger::Clock::time_point now,
    const AsideSpan& aside,
    const FrameLedger::Clock::duration held,
    const Common::FrameShare& share,
    const bool paused
) {
    const FrameLedger::Arrival arrival = mLedger.arrive(now, aside, held, share);
    if (arrival.mClosed.has_value() && !paused) {
        mStretch.add(*arrival.mClosed);
        mSession.add(*arrival.mClosed);
    }
    return arrival;
}

std::optional<Rtx::FrameTimeHistogram::Summary> SessionTimes::closeStretch() {
    const Rtx::FrameTimeHistogram::Summary stretch = mStretch.summarise();
    mStretch.clear();
    return stretch.tellsOfItself() ? std::optional(stretch) : std::nullopt;
}
} // namespace MWRender
