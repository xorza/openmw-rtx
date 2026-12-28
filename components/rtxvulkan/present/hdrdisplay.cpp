#include "hdrdisplay.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_video.h>

#include <components/rtx/shaders/colour.h>

namespace Rtx
{
    namespace
    {
        /// What scRGB's one is, by its definition (IEC 61966-2-2): the unit SDL gives the desktop's white in.
        constexpr float sScRgbWhiteNits = 80.0f;

        /// The reference white of ITU-R BT.2408, which `wp_color_manager_v1` gives a PQ image that names none, and
        /// Vulkan has no way to name one. **Not the desktop's own white, which SDL reports here too**: the compositor
        /// takes this one there itself, so a picture written at the desktop's would be raised twice.
        constexpr float sReferenceWhiteNits = 203.0f;

        /// Asked of the window system in use and not of the build: one Linux binary runs on Wayland and on X11.
        NitScale scaleInUse()
        {
            const char* const driver = SDL_GetCurrentVideoDriver();
            return driver != nullptr && std::string_view(driver) == "wayland" ? NitScale::Relative : NitScale::Absolute;
        }
    }

    std::optional<HdrDisplay> hdrDisplayOf(const HdrReport& report, const NitScale scale)
    {
        if (!report.mEnabled)
            return std::nullopt;

        const float white = scale == NitScale::Relative ? sReferenceWhiteNits : report.mWhiteLevel * sScRgbWhiteNits;
        if (!std::isfinite(white) || !std::isfinite(report.mHeadroom) || !(white > 0.0f))
            return std::nullopt;

        // Past what PQ can say there is nothing to encode.
        const float headroom = std::min(report.mHeadroom, Shaders::PQ_PEAK_NITS / white);
        if (!(headroom > 1.0f))
            return std::nullopt;

        return HdrDisplay{ .mWhiteNits = white, .mHeadroom = headroom };
    }

    std::optional<HdrDisplay> readHdrDisplay(SDL_Window* const window)
    {
        const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
        return hdrDisplayOf(
            HdrReport{
                .mEnabled = SDL_GetBooleanProperty(properties, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false),
                .mWhiteLevel = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 0.0f),
                .mHeadroom = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 0.0f),
            },
            scaleInUse());
    }
}
