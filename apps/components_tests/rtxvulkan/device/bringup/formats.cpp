#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <gtest/gtest.h>

#include <vulkan/vulkan_core.h>

#include <components/pixels/textureformat.hpp>
#include <components/rtx/shaders/storageformat.h>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/testing/death.hpp>

namespace RtxVulkan {
namespace {
using Rtx::Shaders::StorageFormat;

/// **A layout a shader declares is created as the format the specification pairs it with.** A view in any
/// other format is undefined behaviour the layers only warn about. Copied by hand from the specification's
/// "Compatibility Between SPIR-V Image Formats and Vulkan Formats" table, one row per qualifier
/// `storageformat.h` spells.
TEST(RtxFormatsTest, aStorageFormatIsTheOneTheSpecificationPairsItsQualifierWith) {
    constexpr std::array<std::pair<Rtx::Shaders::StorageFormat, VkFormat>, 15> sTable{ {
        { Rtx::Shaders::StorageFormat::Rgba8, VK_FORMAT_R8G8B8A8_UNORM },
        { Rtx::Shaders::StorageFormat::R8, VK_FORMAT_R8_UNORM },
        { Rtx::Shaders::StorageFormat::Rg8, VK_FORMAT_R8G8_UNORM },
        { Rtx::Shaders::StorageFormat::R16, VK_FORMAT_R16_UNORM },
        { Rtx::Shaders::StorageFormat::R16f, VK_FORMAT_R16_SFLOAT },
        { Rtx::Shaders::StorageFormat::R32f, VK_FORMAT_R32_SFLOAT },
        { Rtx::Shaders::StorageFormat::R32ui, VK_FORMAT_R32_UINT },
        { Rtx::Shaders::StorageFormat::Rg16f, VK_FORMAT_R16G16_SFLOAT },
        { Rtx::Shaders::StorageFormat::Rg32f, VK_FORMAT_R32G32_SFLOAT },
        { Rtx::Shaders::StorageFormat::Rg32ui, VK_FORMAT_R32G32_UINT },
        { Rtx::Shaders::StorageFormat::Rgba16, VK_FORMAT_R16G16B16A16_UNORM },
        { Rtx::Shaders::StorageFormat::Rgba16f, VK_FORMAT_R16G16B16A16_SFLOAT },
        { Rtx::Shaders::StorageFormat::Rgba32f, VK_FORMAT_R32G32B32A32_SFLOAT },
        { Rtx::Shaders::StorageFormat::Rgba32ui, VK_FORMAT_R32G32B32A32_UINT },
        { Rtx::Shaders::StorageFormat::R8ui, VK_FORMAT_R8_UINT },
    } };

    for (const auto& [format, expected] : sTable) {
        EXPECT_EQ(toVulkanFormat(format), expected) << "layout " << static_cast<std::int32_t>(format);

        // A half's store may round toward nought, and no other format's here: the unsigned
        // normalised ones round to nearest by the specification, and the integers store
        // what they are handed.
        const bool half = expected == VK_FORMAT_R16_SFLOAT || expected == VK_FORMAT_R16G16_SFLOAT
            || expected == VK_FORMAT_R16G16B16A16_SFLOAT;
        EXPECT_EQ(Rtx::Shaders::mayRoundTowardNought(format), half) << "layout " << static_cast<std::int32_t>(format);
    }
}

/// **Every format this uploads is the block or order its file holds, with the curve where it
/// is a colour and without it where it is data.** A normal map read through the sRGB curve
/// bends every direction toward one corner, and nothing downstream could tell.
TEST(RtxFormatsTest, anUploadedFormatIsItsFilesBlockWithTheCurveOnlyForAColour) {
    constexpr std::array<std::pair<Pixels::TextureFormat, VkFormat>, 14> sTable{ {
        { Pixels::TextureFormat::Bc1RgbaSrgb, VK_FORMAT_BC1_RGBA_SRGB_BLOCK },
        { Pixels::TextureFormat::Bc2Srgb, VK_FORMAT_BC2_SRGB_BLOCK },
        { Pixels::TextureFormat::Bc3Srgb, VK_FORMAT_BC3_SRGB_BLOCK },
        { Pixels::TextureFormat::Rgba8Unorm, VK_FORMAT_R8G8B8A8_UNORM },
        { Pixels::TextureFormat::Rgba8Srgb, VK_FORMAT_R8G8B8A8_SRGB },
        { Pixels::TextureFormat::Bgra8Srgb, VK_FORMAT_B8G8R8A8_SRGB },
        { Pixels::TextureFormat::Bc1RgbaUnorm, VK_FORMAT_BC1_RGBA_UNORM_BLOCK },
        { Pixels::TextureFormat::Bc2Unorm, VK_FORMAT_BC2_UNORM_BLOCK },
        { Pixels::TextureFormat::Bc3Unorm, VK_FORMAT_BC3_UNORM_BLOCK },
        { Pixels::TextureFormat::Bgra8Unorm, VK_FORMAT_B8G8R8A8_UNORM },
        { Pixels::TextureFormat::Bc5Unorm, VK_FORMAT_BC5_UNORM_BLOCK },
        { Pixels::TextureFormat::Bc4Unorm, VK_FORMAT_BC4_UNORM_BLOCK },
        { Pixels::TextureFormat::Bc7Srgb, VK_FORMAT_BC7_SRGB_BLOCK },
        { Pixels::TextureFormat::Bc7Unorm, VK_FORMAT_BC7_UNORM_BLOCK },
    } };

    std::size_t uploadable = 0;
    for (std::size_t at = 0; at < Pixels::sTextureFormatCount; ++at) {
        uploadable += Pixels::isUploadable(static_cast<Pixels::TextureFormat>(at)) ? 1 : 0;
    }
    EXPECT_EQ(uploadable, sTable.size()) << "an uploadable format no row above names";

    for (const auto& [format, expected] : sTable) {
        EXPECT_EQ(toVulkanFormat(format), expected) << nameOf(format);
    }
}

/// **A read-back knows every format it reads, from one table.** The bytes one texel takes size a read-back
/// buffer and the decode reads floats from them; two tables that disagreed once read the motion channels as
/// pairs of halves. A block format has no texel of its own and is never read back, so it ends the process.
///
/// Each row by hand: the channels times the bytes of one channel — one for 8 bits, two for a half or a 16-bit
/// channel, four for a float.
TEST(RtxFormatsTest, aReadBackFormatIsItsTexelSizeAndItsDecode) {
    struct Row {
        VkFormat mFormat;
        std::uint32_t mBytes;
        TexelDecode mDecode;
    };

    constexpr std::array<Row, 17> sTable{ {
        { VK_FORMAT_R8_UNORM, 1, TexelDecode::Unorm8 },
        { VK_FORMAT_R8_UINT, 1, TexelDecode::Bytes },
        { VK_FORMAT_R8G8_UNORM, 2, TexelDecode::Unorm8 },
        { VK_FORMAT_R16_UNORM, 2, TexelDecode::Unorm16 },
        { VK_FORMAT_R16_SFLOAT, 2, TexelDecode::Half },
        { VK_FORMAT_R8G8B8A8_UNORM, 4, TexelDecode::Unorm8 },
        { VK_FORMAT_R8G8B8A8_SRGB, 4, TexelDecode::Bytes },
        { VK_FORMAT_B8G8R8A8_UNORM, 4, TexelDecode::Bytes },
        { VK_FORMAT_B8G8R8A8_SRGB, 4, TexelDecode::Bytes },
        { VK_FORMAT_R16G16_SFLOAT, 4, TexelDecode::Half },
        { VK_FORMAT_R32_SFLOAT, 4, TexelDecode::Float },
        { VK_FORMAT_R32_UINT, 4, TexelDecode::Bytes },
        { VK_FORMAT_R16G16B16A16_UNORM, 8, TexelDecode::Bytes },
        { VK_FORMAT_R16G16B16A16_SFLOAT, 8, TexelDecode::Half },
        { VK_FORMAT_R32G32_SFLOAT, 8, TexelDecode::Float },
        { VK_FORMAT_R32G32_UINT, 8, TexelDecode::Bytes },
        { VK_FORMAT_R32G32B32A32_SFLOAT, 16, TexelDecode::Float },
    } };

    for (const Row& row : sTable) {
        const FormatInfo info = formatInfoOf(row.mFormat);
        EXPECT_EQ(info.mTexelBytes, row.mBytes) << "format " << row.mFormat;
        EXPECT_EQ(info.mDecode, row.mDecode) << "format " << row.mFormat;
    }

    // **Every storage layout a pass declares can be read back**, since a channel is one, at
    // the size an image of it is priced at: both read one row.
    for (const Rtx::Shaders::StorageFormat format :
        { Rtx::Shaders::StorageFormat::Rgba8, Rtx::Shaders::StorageFormat::R8, Rtx::Shaders::StorageFormat::Rg8,
            Rtx::Shaders::StorageFormat::R16, Rtx::Shaders::StorageFormat::R16f, Rtx::Shaders::StorageFormat::R32f,
            Rtx::Shaders::StorageFormat::R32ui, Rtx::Shaders::StorageFormat::Rg16f, Rtx::Shaders::StorageFormat::Rg32f,
            Rtx::Shaders::StorageFormat::Rg32ui, Rtx::Shaders::StorageFormat::Rgba16,
            Rtx::Shaders::StorageFormat::Rgba16f, Rtx::Shaders::StorageFormat::Rgba32f,
            Rtx::Shaders::StorageFormat::Rgba32ui, Rtx::Shaders::StorageFormat::R8ui }) {
        EXPECT_EQ(formatInfoOf(toVulkanFormat(format)).mTexelBytes, texelBytes(format))
            << static_cast<std::int32_t>(format);
    }

    TestingOpenMW::expectDies(
        [] { formatInfoOf(VK_FORMAT_BC1_RGBA_SRGB_BLOCK); }, "no read-back is recorded for this image format"
    );
}
} // namespace
} // namespace RtxVulkan
