#include "benchspec.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <format>
#include <stdexcept>
#include <variant>

namespace RtxTool
{
    bool BenchSpan::empty() const
    {
        if (const Frames* const frames = std::get_if<Frames>(&mAsked))
            return frames->mCount == 0;
        if (const Seconds* const seconds = std::get_if<Seconds>(&mAsked))
            return seconds->mSeconds <= 0.0f;
        return false;
    }

    std::uint32_t BenchSpan::getFrames(const float step) const
    {
        if (const Frames* const frames = std::get_if<Frames>(&mAsked))
            return frames->mCount;
        if (isUntilClosed())
            return sUntilClosed;

        const float seconds = std::get<Seconds>(mAsked).mSeconds;
        if (!(seconds > 0.0f))
            return 0;

        // At least one, so a span that rounds to nothing still measures the frame it asked for. The quotient is in
        // single precision, as a film's keys are timed (`RtxFilmTest.aKeysTimeClosesASpan`), and refused rather than
        // wrapped at `sUntilClosed`.
        assert(step > 0.0f && "a run whose frames stand for no time");
        const double frames = std::round(static_cast<double>(seconds / step));
        if (!(frames < static_cast<double>(sUntilClosed)))
            throw std::range_error(
                std::format("{} seconds at {} seconds a frame is more frames than a run counts", seconds, step));
        return std::max(1u, static_cast<std::uint32_t>(frames));
    }
}
