#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include <components/settings/settingvalue.hpp>

namespace Settings
{
    struct HUDCategory : WithIndex
    {
        using WithIndex::WithIndex;

        SettingValue<bool> mCrosshair{ mIndex, "HUD", "crosshair" };
        SettingValue<bool> mMouseEmulationCursor{ mIndex, "HUD", "mouse emulation cursor" };
    };
}
