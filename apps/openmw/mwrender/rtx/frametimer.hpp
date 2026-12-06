#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <components/misc/cstringview.hpp>

namespace MWRender
{
    /// What the renderer says of its own speed in the window's title, a second at a time.
    class FrameTimer
    {
    public:
        /// Adds one frame's whole time to the second being counted. @return whether that second has
        /// run out, which is when the title is written again.
        ///
        /// **A second and not a frame**, because a figure that changes sixty times a second cannot be
        /// read. **The mean beside the worst**, because the mean alone is the figure that hides a
        /// stutter. A median would need the second's frames kept and sorted, and a sort landing on
        /// one frame in sixty is the spike a frame path is not allowed to carry.
        bool addFrame(double frameMs);

        /// The longest title, past which a note is cut short: more than a window's bar shows.
        static constexpr std::size_t sTitleLengthMost = 127;

        /// The window title for the second that ran out, as the C string a window takes. Never allocates:
        /// the text is written into this object's own string, made with room for `sTitleLengthMost`.
        ///
        /// @param note what the run says of where it stands, after the rest, or empty for nothing.
        Misc::CStringView writeTitle(std::string_view note);

    private:
        /// The second being counted.
        double mSummedMs = 0.0;
        double mWorstMs = 0.0;
        std::uint32_t mFrames = 0;

        /// The last second that ran out, which the title describes: no frames until one has.
        double mSecondMeanMs = 0.0;
        double mSecondWorstMs = 0.0;

        /// What the window's title is written into, once a second.
        std::string mTitle = [] {
            std::string title;
            title.reserve(sTitleLengthMost);
            return title;
        }();
    };
}
