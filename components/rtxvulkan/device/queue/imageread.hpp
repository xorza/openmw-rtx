#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <volk.h>

#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>

namespace Rtx
{
    class Buffer;
    class Device;
    class GrowableBuffer;

    /// Records one level of `image` copied into `into`, a host-readable buffer of at least
    /// `Image::getReadBytes(level)`, ordered for the host, with the image met as `before` and left as `after`. For a
    /// copy that rides a batch rather than a wait of its own.
    void recordImageRead(const Device& device, VkCommandBuffer commands, const Image& image, const ImageUse& before,
        const ImageUse& after, const Buffer& into, std::uint32_t level = 0);

    /// Copies one level of `image` to host memory, into `pixels`, which holds `Image::getReadBytes(level)`. Lands in
    /// `landing`, a read-back buffer grown to hold the level and kept by the caller, so a read that repeats makes no
    /// buffer and copies on the host once. Left in the layout it was handed. Submits and waits, so it belongs to a
    /// screenshot rather than to a frame.
    void readImage(const Device& device, const Image& image, VkImageLayout layout, GrowableBuffer& landing,
        std::span<std::byte> pixels, std::uint32_t level = 0);

    /// `readImage` through a landing of its own, into `pixels` sized to the level: for a read made once, as a test
    /// makes it.
    void readImage(const Device& device, const Image& image, VkImageLayout layout, std::vector<std::uint8_t>& pixels,
        std::uint32_t level = 0);

    /// `readImage`, widened to one float a channel whatever the format stores — for a test that reads what a pass
    /// wrote. A format with no decode recorded ends the process.
    void readImageFloats(const Device& device, const Image& image, VkImageLayout layout, std::vector<float>& values);

    /// A one-texel image for a binding a shader declares and a branch never reads, because a
    /// descriptor has to point somewhere and the real thing would be sixteen bytes a pixel of the
    /// frame. Laid out once by `usage` and never moved again. Submits and waits, so it belongs to a
    /// pass's construction rather than to a frame.
    Image makeStandIn(const Device& device, VkFormat format, VkImageUsageFlags usage, std::string_view name);
}
