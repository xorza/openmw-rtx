#pragma once

#include <optional>

struct SDL_Window;

namespace Rtx
{
    /// What a display that takes HDR shows, in the light a picture encoded for it is written in.
    struct HdrDisplay
    {
        /// What the desktop's own white, and so a menu's, is written at, in nits.
        float mWhiteNits = 0.0f;

        /// The brightest the display shows over that white. Always more than one.
        float mHeadroom = 1.0f;

        float getPeakNits() const { return mWhiteNits * mHeadroom; }

        bool operator==(const HdrDisplay&) const = default;
    };

    /// What a window system says of the display a window stands on, in SDL's words.
    struct HdrReport
    {
        bool mEnabled = false;

        /// SDR white in scRGB, where one is 80 nits.
        float mWhiteLevel = 0.0f;

        /// The display's peak over SDR white.
        float mHeadroom = 0.0f;
    };

    /// What the nits a picture is encoded in mean to the window system that shows it.
    enum class NitScale
    {
        /// Light on the screen, as Windows takes them: the desktop's white stands where the user's slider put it, and
        /// a picture has to be written there to match it.
        Absolute,

        /// Light against a reference white of 203 nits, as Wayland's colour management takes them: the compositor
        /// moves the whole picture to where the user's slider put white.
        Relative,
    };

    /// The display `report` describes under a system that reads nits by `scale`, or nothing where it shows nothing
    /// over white: HDR off, no headroom, or a figure that is no number.
    std::optional<HdrDisplay> hdrDisplayOf(const HdrReport& report, NitScale scale);

    /// The display `window` stands on now, or nothing where it takes no HDR. Cheap enough for every frame: the
    /// answers are properties SDL keeps, on Windows not over a move to another display (`docs/architecture.md`, HDR).
    std::optional<HdrDisplay> readHdrDisplay(SDL_Window* window);
}
