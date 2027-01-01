#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <SDL3/SDL_video.h>

namespace SDLUtil {
/// The display `[Video] screen` names: SDL3 names a display by an ID, and the setting keeps the
/// display's place in SDL's list. The primary display where the list has no such place, since a
/// display unplugged since the setting was written is no reason not to start.
SDL_DisplayID displayAt(std::int32_t index);

/// The mode of `modes`, a display's fullscreen modes as SDL lists them, that shows as many pixels as its `desktop` mode
/// does. None where the display lists none.
///
/// Wayland lists the desktop of a scaled display twice: in its pixels, and in its points under a pixel density. A
/// window in exclusive fullscreen there has a density of one whatever its mode says, so the points would be its pixels.
std::optional<SDL_DisplayMode> pickDesktopMode(
    std::span<const SDL_DisplayMode* const> modes,
    const SDL_DisplayMode& desktop
);

struct DisplayResolution {
    std::int32_t mWidth = 0;
    std::int32_t mHeight = 0;
};

/// The sizes in pixels of `modes`, largest first and each once: SDL lists a mode per refresh rate and per pixel
/// density. One in points is left out where the list has the size it stands for in pixels, as its own may be a pixel or
/// two off that.
std::vector<DisplayResolution> resolutionsOf(std::span<const SDL_DisplayMode* const> modes);

/// `resolutionsOf` the fullscreen modes of `display`.
std::vector<DisplayResolution> displayResolutions(SDL_DisplayID display);
} // namespace SDLUtil
