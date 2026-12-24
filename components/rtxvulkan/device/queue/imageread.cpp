#include "imageread.hpp"

#include <cassert>
#include <cstring>

#include <components/crashcatcher/crash.hpp>
#include <components/rtx/common/halffloat.hpp>
#include <components/rtxvulkan/device/commands.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/formats.hpp>
#include <components/rtxvulkan/device/memory/growablebuffer.hpp>

namespace Rtx
{
    void recordImageRead(const Device& device, const VkCommandBuffer commands, const Image& image,
        const ImageUse& before, const ImageUse& after, const Buffer& into, const std::uint32_t level)
    {
        assert(!image.isEmpty() && "a read of an image nobody made");
        const VkDeviceSize bytes = image.getReadBytes(level);
        assert(into.getSize() >= bytes && "a read into a buffer too short for the level");

        image.transition(commands, before, Use::sCopyRead);
        into.nameForNext();

        const VkBufferImageCopy region
            = wholeLevel(0, level, VkExtent3D{ image.getWidthAt(level), image.getHeightAt(level), 1 });
        vkCmdCopyImageToBuffer(
            commands, image.getHandle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, into.getHandle(), 1, &region);

        into.orderForHostRead(commands);
        image.transition(commands, Use::sCopyRead, after);
        device.getPool().getTraffic().mReadBackBytes += bytes;
    }

    void readImage(const Device& device, const Image& image, const VkImageLayout layout, GrowableBuffer& landing,
        const std::span<std::byte> pixels, const std::uint32_t level)
    {
        const VkDeviceSize bytes = image.getReadBytes(level);
        assert(pixels.size() == bytes && "a read into room of another size than the level");
        landing.ensure(bytes);

        // Back where it was found. Reading an image is not a change to it, and a caller that
        // has to know a read moved it is one that will forget: the GUI's own table is sampled
        // straight after the global map takes a copy of a tile out of it.
        device.getPool().submitAndWait([&](VkCommandBuffer commands) {
            recordImageRead(device, commands, image,
                ImageUse{ layout, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT },
                ImageUse{ layout, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                    VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT },
                landing.get(), level);
        });

        std::memcpy(pixels.data(), landing.get().map(), pixels.size());
    }

    void readImage(const Device& device, const Image& image, const VkImageLayout layout,
        std::vector<std::uint8_t>& pixels, const std::uint32_t level)
    {
        GrowableBuffer landing(
            device, BufferKind::ReadBack, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "read back", GrowableBuffer::Exact{});
        pixels.resize(image.getReadBytes(level));
        readImage(device, image, layout, landing, std::as_writable_bytes(std::span(pixels)), level);
    }

    void readImageFloats(
        const Device& device, const Image& image, const VkImageLayout layout, std::vector<float>& values)
    {
        std::vector<std::uint8_t> bytes;
        readImage(device, image, layout, bytes);

        // Every format read back this way is named in `formatInfoOf`, and one decoded as bytes is an end
        // rather than a `memcpy`, which would return motion channels as pairs of halves.
        switch (formatInfoOf(image.getFormat()).mDecode)
        {
            case TexelDecode::Half:
                values.resize(bytes.size() / sizeof(std::uint16_t));
                for (std::size_t at = 0; at < values.size(); ++at)
                {
                    std::uint16_t half = 0;
                    std::memcpy(&half, bytes.data() + at * sizeof(half), sizeof(half));
                    values[at] = fromHalf(half);
                }

                return;

            case TexelDecode::Unorm8:
                values.resize(bytes.size());
                for (std::size_t at = 0; at < values.size(); ++at)
                    values[at] = static_cast<float>(bytes[at]) / 255.0f;

                return;

            case TexelDecode::Unorm16:
                values.resize(bytes.size() / sizeof(std::uint16_t));
                for (std::size_t at = 0; at < values.size(); ++at)
                {
                    std::uint16_t unorm = 0;
                    std::memcpy(&unorm, bytes.data() + at * sizeof(unorm), sizeof(unorm));
                    values[at] = static_cast<float>(unorm) / 65535.0f;
                }

                return;

            case TexelDecode::Float:
                values.resize(bytes.size() / sizeof(float));
                std::memcpy(values.data(), bytes.data(), bytes.size());

                return;

            case TexelDecode::Bytes:
                break;
        }

        Crash::fatal("no float decode is recorded for this image format");
    }

    Image makeStandIn(
        const Device& device, const VkFormat format, const VkImageUsageFlags usage, const std::string_view name)
    {
        assert((usage == VK_IMAGE_USAGE_STORAGE_BIT || usage == VK_IMAGE_USAGE_SAMPLED_BIT)
            && "a stand-in is read one way or the other, never both");

        Image made(MemoryUse::Essential, device,
            ImageDescription{ .mWidth = 1, .mHeight = 1, .mFormat = format, .mUsage = usage }, name);

        const VkAccessFlags2 read = usage == VK_IMAGE_USAGE_STORAGE_BIT ? VK_ACCESS_2_SHADER_STORAGE_READ_BIT
                                                                        : VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        device.getPool().submitAndWait([&](VkCommandBuffer commands) {
            made.transition(commands, Use::sUndefined,
                ImageUse{ VK_IMAGE_LAYOUT_GENERAL, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, read });
        });

        return made;
    }
}
