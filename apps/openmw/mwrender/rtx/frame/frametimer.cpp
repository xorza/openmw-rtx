#include "frametimer.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <iterator>
#include <string>

#include <apps/openmw/mwrender/renderer.hpp>

namespace MWRender
{
    namespace
    {
        /// How much frame time closes a second of the title. A second, so the figure moves as often
        /// as a clock's.
        constexpr double sSecondMs = 1000.0;
    }

    std::string FrameTimer::reserveTitle()
    {
        std::string title;
        title.reserve(sTitleLengthMost);
        return title;
    }

    bool FrameTimer::addFrame(const double frameMs)
    {
        mSummedMs += frameMs;
        mWorstMs = std::max(mWorstMs, frameMs);
        ++mFrames;

        if (mSummedMs < sSecondMs)
            return false;

        mSecondMeanMs = mSummedMs / mFrames;
        mSecondWorstMs = mWorstMs;

        mSummedMs = 0.0;
        mWorstMs = 0.0;
        mFrames = 0;

        return true;
    }

    Misc::CStringView FrameTimer::writeTitle(const std::string_view note)
    {
        // Within the room the string was made with, so a title never allocates.
        const auto room = [&] { return static_cast<std::ptrdiff_t>(sTitleLengthMost - mTitle.size()); };
        mTitle.clear();

        std::format_to_n(std::back_inserter(mTitle), room(), "{}", std::string_view(sWindowTitle));
        if (mSecondMeanMs > 0.0)
            std::format_to_n(std::back_inserter(mTitle), room(), " - {:.0f} fps, {:.1f} ms, worst {:.1f} ms",
                sSecondMs / mSecondMeanMs, mSecondMeanMs, mSecondWorstMs);

        if (!note.empty())
            std::format_to_n(std::back_inserter(mTitle), room(), " - {}", note);

        return mTitle;
    }
}
