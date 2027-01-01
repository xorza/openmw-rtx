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
    const std::int32_t width = displayPixels(desktop.w, desktop.pixel_density);
    const std::int32_t height = displayPixels(desktop.h, desktop.pixel_density);
    // The points are the pixels rounded to less than one off, and the density is the width's alone. So the width comes
    // back exact, and the height off by its own rounding and by the width's over the display's shape: 3840 by 2160 at
    // 1.7 is 2259 by 1271 points, and 2161 pixels high.
    const float shape = static_cast<float>(desktop.h) / static_cast<float>(desktop.w);
    const auto rounding = static_cast<std::int32_t>(std::ceil(desktop.pixel_density * (1.0f + shape)));

    const auto rank = [&](const SDL_DisplayMode* const mode) {
        const std::int32_t off = std::max(
            std::abs(displayPixels(mode->w, mode->pixel_density) - width),
            std::abs(displayPixels(mode->h, mode->pixel_density) - height)
        );
        const std::int32_t past = off > rounding ? off : 0;
        return std::tuple(past, mode->pixel_density, off, std::abs(mode->refresh_rate - desktop.refresh_rate));
    };
    const auto best = std::ranges::min_element(modes, std::ranges::less{}, rank);
    return best != modes.end() ? std::optional(**best) : std::nullopt;
}

std::vector<DisplayResolution> displayResolutions(SDL_DisplayID display) {
    std::vector<DisplayResolution> resolutions;
    std::int32_t count = 0;
    SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display, &count);
    resolutions.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count; ++i) {
        const SDL_DisplayMode& mode = *modes[i];
        resolutions.push_back(
            { .mWidth = displayPixels(mode.w, mode.pixel_density),
                .mHeight = displayPixels(mode.h, mode.pixel_density) }
        );
    }
    SDL_free(static_cast<void*>(modes));

    const auto key = [](const DisplayResolution& r) { return std::pair(r.mWidth, r.mHeight); };
    std::ranges::sort(resolutions, std::ranges::greater{}, key);
    const auto [first, last] = std::ranges::unique(resolutions, std::ranges::equal_to{}, key);
    resolutions.erase(first, last);
    return resolutions;
}
} // namespace SDLUtil
