#include "blockdecode.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <tuple>

#include <rgbcx/bc7decomp.h>
#include <rgbcx/rgbcx.h>

namespace Rtx
{
    void decodeBc7(const std::span<const std::byte, 16> block, const std::span<std::uint8_t, 64> into)
    {
        // `color_rgba` is four bytes, red first, so sixteen of them are the RGBA8 row the caller holds; a block of the
        // reserved mode comes back false and zeroed, which is the transparent black it decodes to.
        std::array<bc7decomp::color_rgba, 16> texels;
        static_assert(sizeof(texels) == 64);
        std::ignore = bc7decomp::unpack_bc7(block.data(), texels.data());
        std::memcpy(into.data(), texels.data(), into.size());
    }

    void decodeBc2Alpha(const std::span<const std::byte, 8> alpha, BlockAlpha& into)
    {
        for (std::size_t texel = 0; texel < into.size(); ++texel)
        {
            const auto packed = std::to_integer<std::uint32_t>(alpha[texel / 2]);
            const std::uint32_t nibble = texel % 2 == 0 ? packed & 0x0Fu : packed >> 4;
            into[texel] = static_cast<std::uint8_t>(nibble * 17);
        }
    }

    void decodeBc3Alpha(const std::span<const std::byte, 8> alpha, BlockAlpha& into)
    {
        const auto first = std::to_integer<std::uint32_t>(alpha[0]);
        const auto second = std::to_integer<std::uint32_t>(alpha[1]);

        std::array<std::uint8_t, 8> palette{ static_cast<std::uint8_t>(first), static_cast<std::uint8_t>(second) };
        if (first > second)
            for (std::uint32_t i = 1; i < 7; ++i)
                palette[i + 1] = static_cast<std::uint8_t>(((7 - i) * first + i * second + 3) / 7);
        else
        {
            for (std::uint32_t i = 1; i < 5; ++i)
                palette[i + 1] = static_cast<std::uint8_t>(((5 - i) * first + i * second + 2) / 5);

            palette[6] = 0;
            palette[7] = 255;
        }

        // Forty-eight bits, little-endian across the six bytes that follow the endpoints.
        std::uint64_t indices = 0;
        for (std::size_t i = 0; i < 6; ++i)
            indices |= std::to_integer<std::uint64_t>(alpha[2 + i]) << (i * 8);

        for (std::size_t texel = 0; texel < into.size(); ++texel)
            into[texel] = palette[(indices >> (texel * 3)) & 0x7u];
    }

    namespace
    {
        using Block = std::array<std::uint8_t, 16 * 4>;

        /// BC2's and BC3's colour, which is BC1's in four colours whatever its endpoints' order: the
        /// three-colour mode is BC1's alone.
        void decodeFourColours(const std::span<const std::byte, 8> colour, Block& into)
        {
            const auto byteAt = [&](const std::size_t at) { return std::to_integer<std::uint32_t>(colour[at]); };
            const auto endpoint = [](const std::uint32_t packed) {
                const std::uint32_t r = (packed >> 11) & 31;
                const std::uint32_t g = (packed >> 5) & 63;
                const std::uint32_t b = packed & 31;
                return std::array<std::uint32_t, 3>{ (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2) };
            };
            const auto c0 = endpoint(byteAt(0) | (byteAt(1) << 8));
            const auto c1 = endpoint(byteAt(2) | (byteAt(3) << 8));
            std::array<std::array<std::uint32_t, 3>, 4> palette{ c0, c1, {}, {} };
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                palette[2][channel] = (2 * c0[channel] + c1[channel]) / 3;
                palette[3][channel] = (c0[channel] + 2 * c1[channel]) / 3;
            }
            const std::uint32_t indices = byteAt(4) | (byteAt(5) << 8) | (byteAt(6) << 16) | (byteAt(7) << 24);
            for (std::size_t texel = 0; texel < 16; ++texel)
                for (std::size_t channel = 0; channel < 3; ++channel)
                    into[texel * 4 + channel]
                        = static_cast<std::uint8_t>(palette[(indices >> (2 * texel)) & 3][channel]);
        }

        /// A block of eight bytes of alpha and eight of colour, as BC2 and BC3 both lay it, its alpha read by
        /// `decodeAlpha`.
        void decodeColourUnderAlpha(const std::span<const std::byte, 16> block, Block& into,
            void (*const decodeAlpha)(std::span<const std::byte, 8>, BlockAlpha&))
        {
            decodeFourColours(block.last<8>(), into);
            BlockAlpha alpha;
            decodeAlpha(block.first<8>(), alpha);
            for (std::size_t texel = 0; texel < alpha.size(); ++texel)
                into[texel * 4 + 3] = alpha[texel];
        }

        /// One block of `format` into sixteen texels; false for a format this does not decode. `block` is as long as
        /// the format's blocks are.
        bool decodeBlock(const TextureFormat format, const std::span<const std::byte> block, Block& into)
        {
            switch (format)
            {
                case TextureFormat::Bc1RgbaSrgb:
                case TextureFormat::Bc1RgbaUnorm:
                    rgbcx::unpack_bc1(block.data(), into.data(), true);
                    return true;
                case TextureFormat::Bc2Srgb:
                case TextureFormat::Bc2Unorm:
                    decodeColourUnderAlpha(block.first<16>(), into, decodeBc2Alpha);
                    return true;
                case TextureFormat::Bc3Srgb:
                case TextureFormat::Bc3Unorm:
                    decodeColourUnderAlpha(block.first<16>(), into, decodeBc3Alpha);
                    return true;
                case TextureFormat::Bc4Unorm:
                    rgbcx::unpack_bc4(block.data(), into.data(), 4);
                    for (std::size_t texel = 0; texel < 16; ++texel)
                    {
                        into[texel * 4 + 1] = into[texel * 4];
                        into[texel * 4 + 2] = into[texel * 4];
                        into[texel * 4 + 3] = 255;
                    }
                    return true;
                case TextureFormat::Bc5Unorm:
                    rgbcx::unpack_bc5(block.data(), into.data(), 0, 1, 4);
                    for (std::size_t texel = 0; texel < 16; ++texel)
                    {
                        into[texel * 4 + 2] = 0;
                        into[texel * 4 + 3] = 255;
                    }
                    return true;
                case TextureFormat::Bc7Srgb:
                case TextureFormat::Bc7Unorm:
                    decodeBc7(block.first<16>(), into);
                    return true;
                default:
                    return false;
            }
        }
    }

    bool decodeBlocks(const TextureFormat format, const std::span<const std::byte> blocks, const std::uint32_t width,
        const std::uint32_t height, const std::span<std::uint8_t> into)
    {
        // A level of no texels has no first block to tell the format by.
        if (format == TextureFormat::Unnamed || width == 0 || height == 0)
            return false;
        const std::uint32_t across = (width + 3) / 4;
        const std::uint32_t down = (height + 3) / 4;
        const TexelLayout layout = layoutOf(format);
        const std::size_t blockBytes = layout.mBytes;
        if (layout.mSide != 4 || blocks.size() < layout.levelBytes(width, height)
            || into.size() < std::size_t{ width } * height * 4)
            return false;

        Block texels{};
        for (std::uint32_t by = 0; by < down; ++by)
            for (std::uint32_t bx = 0; bx < across; ++bx)
            {
                // A format this does not decode is refused at the level's first block, before a texel is written.
                if (!decodeBlock(
                        format, blocks.subspan((std::size_t{ by } * across + bx) * blockBytes, blockBytes), texels))
                    return false;
                const std::uint32_t columns = std::min(4u, width - bx * 4);
                for (std::uint32_t row = 0; row < 4 && by * 4 + row < height; ++row)
                    std::memcpy(
                        into.data() + ((std::size_t{ by } * 4 + row) * width + static_cast<std::size_t>(bx) * 4) * 4,
                        texels.data() + std::size_t{ row } * 16, std::size_t{ columns } * 4);
            }
        return true;
    }
}
