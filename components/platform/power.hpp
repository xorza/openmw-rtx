#pragma once

#include <optional>

namespace Platform {
/// What holds the whole machine's speed down, as its owner set it or its battery made it.
struct Power {
    /// Nothing where the system does not say, or the machine has no battery.
    std::optional<bool> mOnBattery;

    /// Whether the system keeps its processors under what they can do, to save power or to stay quiet: Linux's
    /// `platform_profile`, Windows' battery saver. Nothing where the system does not say.
    std::optional<bool> mHeldBack;
};

/// Asked of firmware on some machines, which takes up to milliseconds: never on a frame.
Power power();
} // namespace Platform
