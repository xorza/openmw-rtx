#pragma once

#include <cstdint>
#include <optional>

#include "gpu.hpp"

namespace Platform::Gpu {
/// Where a card stands on the PCI bus: the one name its graphics driver, NVML and sysfs share.
struct PciAddress {
    std::uint32_t mDomain = 0;
    std::uint32_t mBus = 0;
    std::uint32_t mDevice = 0;
    std::uint32_t mFunction = 0;

    bool operator==(const PciAddress&) const = default;
};

/// Which card a renderer runs on.
struct CardAddress {
    Vendor mVendor = Vendor::Other;

    /// Nothing where the driver does not say.
    std::optional<PciAddress> mPci;
};
} // namespace Platform::Gpu
