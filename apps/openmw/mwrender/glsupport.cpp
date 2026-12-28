#include "glsupport.hpp"

#include <array>

namespace MWRender
{
    namespace
    {
        constexpr auto sSettings = std::to_array<SettingSupport>({
            { "RTX", "distant land cells",
                "The ray tracer's reach. The rasterizer's distance follows the viewing distance." },
            { "RTX", "hdr", "The ray tracer's HDR picture. The rasterizer draws in SDR." },
            { "RTX", "upscale", "The ray tracer's upscaler. The rasterizer draws at the resolution." },
        });

        constexpr RenderSupport sSupport(sSettings, {});
    }

    const RenderSupport& glSupport()
    {
        return sSupport;
    }
}
