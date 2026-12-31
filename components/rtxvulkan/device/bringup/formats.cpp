#include "formats.hpp"

#include <components/crashcatcher/crash.hpp>

namespace RtxVulkan {
FormatInfo formatInfoOf(const VkFormat format) {
    for (const StorageFormatRow& row : sStorageFormats) {
        if (row.mVulkan == format) {
            return row.mInfo;
        }
    }

    // The formats a picture is presented or uploaded in, which no shader stores.
    switch (format) {
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_SRGB:
            return FormatInfo{ .mTexelBytes = 4, .mDecode = TexelDecode::Bytes };
        default:
            break;
    }

    Crash::fatal("no read-back is recorded for this image format");
}

VkFormat toVulkanFormat(Pixels::TextureFormat format) {
    switch (format) {
        case Pixels::TextureFormat::Bc1RgbaSrgb:
            return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
        case Pixels::TextureFormat::Bc2Srgb:
            return VK_FORMAT_BC2_SRGB_BLOCK;
        case Pixels::TextureFormat::Bc3Srgb:
            return VK_FORMAT_BC3_SRGB_BLOCK;
        case Pixels::TextureFormat::Rgba8Unorm:
            return VK_FORMAT_R8G8B8A8_UNORM;
        case Pixels::TextureFormat::Rgba8Srgb:
            return VK_FORMAT_R8G8B8A8_SRGB;
        case Pixels::TextureFormat::Bgra8Srgb:
            return VK_FORMAT_B8G8R8A8_SRGB;
        case Pixels::TextureFormat::Bc1RgbaUnorm:
            return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case Pixels::TextureFormat::Bc2Unorm:
            return VK_FORMAT_BC2_UNORM_BLOCK;
        case Pixels::TextureFormat::Bc3Unorm:
            return VK_FORMAT_BC3_UNORM_BLOCK;
        case Pixels::TextureFormat::Bgra8Unorm:
            return VK_FORMAT_B8G8R8A8_UNORM;
        case Pixels::TextureFormat::Bc5Unorm:
            return VK_FORMAT_BC5_UNORM_BLOCK;
        case Pixels::TextureFormat::Bc4Unorm:
            return VK_FORMAT_BC4_UNORM_BLOCK;
        case Pixels::TextureFormat::Bc7Srgb:
            return VK_FORMAT_BC7_SRGB_BLOCK;
        case Pixels::TextureFormat::Bc7Unorm:
            return VK_FORMAT_BC7_UNORM_BLOCK;

        // Never uploaded: `describeImage` widens these to RGBA8 and refuses the rest, so one
        // arriving here is a contract broken and not a file.
        case Pixels::TextureFormat::Rgb565:
        case Pixels::TextureFormat::Argb1555:
        case Pixels::TextureFormat::Xrgb1555:
        case Pixels::TextureFormat::Argb4444:
        case Pixels::TextureFormat::Xrgb4444:
        case Pixels::TextureFormat::Rgb8:
        case Pixels::TextureFormat::Bgr8:
        case Pixels::TextureFormat::Xbgr8:
        case Pixels::TextureFormat::Xrgb8:
        case Pixels::TextureFormat::Luminance:
        case Pixels::TextureFormat::LuminanceAlpha:
        case Pixels::TextureFormat::Alpha8:
        case Pixels::TextureFormat::Red8:
        case Pixels::TextureFormat::Rg8:
        case Pixels::TextureFormat::Rgba16:
        case Pixels::TextureFormat::Luminance16:
        case Pixels::TextureFormat::LuminanceAlpha16:
        case Pixels::TextureFormat::Red16:
        case Pixels::TextureFormat::Rg16:
        case Pixels::TextureFormat::Red16f:
        case Pixels::TextureFormat::Rg16f:
        case Pixels::TextureFormat::Rgb16f:
        case Pixels::TextureFormat::Rgba16f:
        case Pixels::TextureFormat::Red32f:
        case Pixels::TextureFormat::Rg32f:
        case Pixels::TextureFormat::Rgb32f:
        case Pixels::TextureFormat::Rgba32f:
        case Pixels::TextureFormat::Unnamed:
            break;
    }

    // A format nothing above named: a new one that forgets a case lands here rather than
    // creating an image with a format nobody chose.
    Crash::fatal("a texture format this renderer does not upload");
}
} // namespace RtxVulkan
