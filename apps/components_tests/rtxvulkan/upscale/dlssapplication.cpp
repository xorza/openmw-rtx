#include <array>
#include <string_view>

#include <gtest/gtest.h>

#include <components/debug/debuglog.hpp>
#include <components/rtxvulkan/upscale/dlssapplication.hpp>

namespace Rtx
{
    namespace
    {
        struct NgxLine
        {
            std::string_view mMessage;
            Debug::Level mLevel;
        };

        /// **NGX's lines that say which feature library serves and how reach a player's log, and the rest stay at the
        /// debug level**: each line as NGX and its 310.9.16 snippet wrote it on Linux — where it found the driver's
        /// snippet and which one it loaded at which version, the snippet's build and model, and the preset a mode runs,
        /// against the configuration files it looked for, a folder's listing, its own start and a creation's check.
        TEST(RtxDlssApplicationTest, ngxsLinesOfTheLibraryAndThePresetAreInfoAndTheRestDebug)
        {
            constexpr std::array sLines{
                NgxLine{ "[NGXSecureLoadFeature:1527] Found dlssd driver builtin snippet at /usr/lib", Debug::Info },
                NgxLine{ "[NGXSecureLoadFeature:1617] app E658702 feature dlssd snippet: "
                         "/game/libnvidia-ngx-dlssd.so version: 310.9.16",
                    Debug::Info },
                NgxLine{ "[tid:139964113508288][NGXInitLog:214] Build v310.9.16 CL 39061540", Debug::Info },
                NgxLine{
                    "[tid:139964113508288][NGXInitLog:216] Built with APP_NAME = app_transformer_dlssd", Debug::Info },
                NgxLine{ "[tid:139964113508288][operator():1807] Info: (Balanced) Using Default Overriden Preset "
                         "Preset_F",
                    Debug::Info },
                NgxLine{ "[NGXReadConfigFile:716] error: Invalid configuration file '(null)'", Debug::Debug },
                NgxLine{ "[NGXLoadFromPath:1741]         libnvidia-ngx-dlssd.so.310.9.16", Debug::Debug },
                NgxLine{ "[NGXSafeInitializeLog:139] App logging hooks successfully initialized", Debug::Debug },
                NgxLine{ "[NVSDK_NGX_CreateFeature_Validate:762] app id is 241534722 ", Debug::Debug },
                NgxLine{ "", Debug::Debug },
            };
            for (const NgxLine& line : sLines)
            {
                SCOPED_TRACE(line.mMessage);
                EXPECT_EQ(Dlss::ngxLevelOf(line.mMessage), line.mLevel);
            }
        }
    }
}
