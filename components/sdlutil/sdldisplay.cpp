#include "sdldisplay.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <optional>
#include <span>
#include <tuple>
#include <utility>
#include <vector>

#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_video.h>

#include "sdlvideowrapper.hpp"

namespace SDLUtil {
namespace {
DisplayResolution pixelsOf(const SDL_DisplayMode& mode) {
    return { .mWidth = displayPixels(mode.w, mode.pixel_density),
        .mHeight = displayPixels(mode.h, mode.pixel_density) };
}

/// The most pixels `pixelsOf` a mode in points may be off a side of the display it stands for.
///
/// The points are the pixels rounded to less than one off, and the density is the width's alone. So the width comes
/// back exact, and the height off by its own rounding and by the width's over the display's shape: 3840 by 2160 at 1.7
/// is 2259 by 1271 points, and 2161 pixels high.
std::int32_t pointRounding(const SDL_DisplayMode& mode) {
    const float shape = static_cast<float>(mode.h) / static_cast<float>(mode.w);
    return static_cast<std::int32_t>(std::ceil(mode.pixel_density * (1.0f + shape)));
}

std::int32_t apart(const DisplayResolution& a, const DisplayResolution& b) {
    return std::max(std::abs(a.mWidth - b.mWidth), std::abs(a.mHeight - b.mHeight));
}
} // namespace

SDL_DisplayID displayAt(std::int32_t index) {
    std::int32_t count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    const SDL_DisplayID display = index >= 0 && index < count ? displays[index] : SDL_GetPrimaryDisplay();
    SDL_free(displays);
    return display;
}

std::optional<SDL_DisplayMode> pickDesktopMode(
    const std::span<const SDL_DisplayMode* const> modes,
    const SDL_DisplayMode& desktop
) {
    const DisplayResolution wanted = pixelsOf(desktop);
    const std::int32_t rounding = pointRounding(desktop);
    const auto rank = [&](const SDL_DisplayMode* const mode) {
        const std::int32_t off = apart(pixelsOf(*mode), wanted);
        const std::int32_t past = off > rounding ? off : 0;
        return std::tuple(past, mode->pixel_density != 1.0f, off, std::abs(mode->refresh_rate - desktop.refresh_rate));
    };
    const auto best = std::ranges::min_element(modes, std::ranges::less{}, rank);
    return best != modes.end() ? std::optional(**best) : std::nullopt;
}

std::vector<DisplayResolution> resolutionsOf(const std::span<const SDL_DisplayMode* const> modes) {
    std::vector<DisplayResolution> resolutions;
    resolutions.reserve(modes.size());
    for (const SDL_DisplayMode* const mode : modes) {
        const DisplayResolution pixels = pixelsOf(*mode);
        const bool repeated
            = mode->pixel_density != 1.0f && std::ranges::any_of(modes, [&](const SDL_DisplayMode* const other) {
                  return other->pixel_density == 1.0f && apart(pixelsOf(*other), pixels) <= pointRounding(*mode);
              });
        if (!repeated) {
            resolutions.push_back(pixels);
        }
    }

    const auto key = [](const DisplayResolution& r) { return std::pair(r.mWidth, r.mHeight); };
    std::ranges::sort(resolutions, std::ranges::greater{}, key);
    const auto [first, last] = std::ranges::unique(resolutions, std::ranges::equal_to{}, key);
    resolutions.erase(first, last);
    return resolutions;
}

std::vector<DisplayResolution> displayResolutions(SDL_DisplayID display) {
    std::int32_t count = 0;
    SDL_DisplayMode** const modes = SDL_GetFullscreenDisplayModes(display, &count);
    std::vector<DisplayResolution> resolutions
        = resolutionsOf(std::span<const SDL_DisplayMode* const>(modes, static_cast<std::size_t>(count)));
    SDL_free(static_cast<void*>(modes));
    return resolutions;
}
} // namespace SDLUtil
