#pragma once

#include <cstdint>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/devicemakers.hpp>

namespace Rtx
{
    /// AMD's breadcrumbs, `VK_AMD_buffer_marker`, where the driver has no NVIDIA checkpoints: as
    /// each zone opens, its number (`MarkerRing::mark`) is written at the top of the pipe, which the queue passes as it
    /// reaches the zone, and at the bottom, which it passes once everything before the zone is done
    /// — the two stages AMD's breadcrumbs read. After a loss the two words say how far the queue got.
    class BufferMarkers
    {
    public:
        /// @param write the device's `vkCmdWriteBufferMarkerAMD`.
        /// @param uncached whether `VK_AMD_device_coherent_memory` was enabled, and so the words go
        ///        in memory no cache of the device's holds (`BufferKind::Markers`).
        BufferMarkers(DeviceMakers makers, PFN_vkCmdWriteBufferMarkerAMD write, bool uncached);

        /// Marks the queue's progress with `marker`, both words.
        void mark(VkCommandBuffer commands, std::uint32_t marker);

        /// The numbers the two words hold, the top of the pipe's and the bottom's: nought where nothing wrote one.
        struct Passed
        {
            std::uint32_t mTop = 0;
            std::uint32_t mBottom = 0;
        };

        /// What the words hold as the device left them. After a loss, which ended every write: the
        /// words are host memory the device writes across the bus coherently, and past its own
        /// caches where they are uncached.
        Passed read() const;

    private:
        PFN_vkCmdWriteBufferMarkerAMD mWrite;
        Buffer mWords;
    };
}
