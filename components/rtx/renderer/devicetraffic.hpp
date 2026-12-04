#pragma once

#include <cstdint>

namespace Rtx
{
    /// **What crossed between the host and the device since the renderer was made**, in bytes: what the host staged
    /// for the device's buffers (geometry and every table a frame writes) and for its images (texels, a picture of the
    /// interface's), each counted where it is staged, the one way the host writes either (`docs/architecture.md`,
    /// "Host writes are staged on every card"); and the images read back, a frame's picture and a texture of the
    /// interface's alike, counted where the read is recorded. The few words a pass reports through a buffer of its
    /// own are no traffic and are left out. Where residency counts the slots its plan filled (`ResidencyTotals`),
    /// this counts what was sent. Counts that only grow, so two readings' difference (`since`) is what the span
    /// between them moved.
    struct DeviceTraffic
    {
        std::uint64_t mBufferBytes = 0;
        std::uint64_t mImageBytes = 0;
        std::uint64_t mReadBackBytes = 0;

        bool operator==(const DeviceTraffic&) const = default;

        constexpr DeviceTraffic since(const DeviceTraffic& earlier) const
        {
            return DeviceTraffic{ .mBufferBytes = mBufferBytes - earlier.mBufferBytes,
                .mImageBytes = mImageBytes - earlier.mImageBytes,
                .mReadBackBytes = mReadBackBytes - earlier.mReadBackBytes };
        }
    };
}
