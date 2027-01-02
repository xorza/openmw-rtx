#include "power.hpp"

#include "windows.hpp"

namespace Platform {
Power power() {
    SYSTEM_POWER_STATUS status{};
    if (GetSystemPowerStatus(&status) == 0) {
        return {};
    }

    Power found{ .mOnBattery = {}, .mHeldBack = status.SystemStatusFlag == 1 };
    // 128 in the battery's flag is a machine without one, and 255 a figure the system does not know.
    const bool hasBattery = status.BatteryFlag != 255 && (status.BatteryFlag & 128) == 0;
    if (hasBattery && status.ACLineStatus != 255) {
        found.mOnBattery = status.ACLineStatus == 0;
    }
    return found;
}
} // namespace Platform
