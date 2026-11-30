#include "alphaimage.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <osg/Image>

#include <components/crashcatcher/crash.hpp>
#include <components/misc/result.hpp>

#include "blockdecode.hpp"
#include "colourblock.hpp"
#include "imagedescription.hpp"
#include "textureformat.hpp"

namespace Rtx
{
    namespace
    {
        /// The sixteen alphas of one block, counting along rows from the top left, which is the
        /// order every one of these formats indexes by.
        using BlockAlpha = std::array<std::uint8_t, 16>;

        /// BC2's alpha: four bits a texel, sixteen of them in the block's first eight bytes.
        /// Widened by seventeen rather than by shifting four places, so that fifteen lands on 255
        /// and not on 240 — the difference is whether a fully opaque texel reads as fully opaque.
        void bc2Alpha(std::span<const std::byte, 8> bytes, BlockAlpha& into)
        {
            for (std::size_t texel = 0; texel < into.size(); ++texel)
            {
                const auto packed = static_cast<std::uint8_t>(bytes[texel / 2]);
                const std::uint8_t nibble = texel % 2 == 0 ? packed & 0x0Fu : packed >> 4;
                into[texel] = static_cast<std::uint8_t>(nibble * 17);
            }
        }

        /// BC3's alpha: two endpoints and sixteen three-bit indices into a palette built from them.
        /// Which palette depends on the order the endpoints are stored in, exactly as BC1's
        /// colour does: descending gives eight interpolated values, ascending gives six and spends
        /// the last two entries on nought and full. A decoder that assumed one of them reads every
        /// texel of half the blocks wrong.
        ///
        /// **Each interpolated entry rounded to the nearest byte**, as a device samples it: the
        /// format states the mean in exact arithmetic, and `widenChannel` rounds the same way.
        void bc3Alpha(std::span<const std::byte, 8> bytes, BlockAlpha& into)
        {
            const auto first = static_cast<std::uint8_t>(bytes[0]);
            const auto second = static_cast<std::uint8_t>(bytes[1]);

            std::array<std::uint8_t, 8> palette{ first, second };
            if (first > second)
                for (std::size_t i = 1; i < 7; ++i)
                    palette[i + 1] = static_cast<std::uint8_t>(((7 - i) * first + i * second + 3) / 7);
            else
            {
                for (std::size_t i = 1; i < 5; ++i)
                    palette[i + 1] = static_cast<std::uint8_t>(((5 - i) * first + i * second + 2) / 5);

                palette[6] = 0;
                palette[7] = 255;
            }

            // Forty-eight bits, little-endian across the six bytes that follow the endpoints.
            std::uint64_t indices = 0;
            for (std::size_t i = 0; i < 6; ++i)
                indices |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(bytes[2 + i])) << (i * 8);

            for (std::size_t texel = 0; texel < into.size(); ++texel)
                into[texel] = palette[(indices >> (texel * 3)) & 0x7u];
        }

        /// One block's alpha, whichever format it is in, `bytes` the whole block. The palette is built once for the
        /// block and not once for each of its sixteen texels, which is what a decode of every level of every sprite
        /// pays for otherwise.
        void decodeBlock(TextureFormat format, std::span<const std::byte> bytes, BlockAlpha& into)
        {
            switch (format)
            {
                case TextureFormat::Bc1RgbaSrgb:
                case TextureFormat::Bc1RgbaUnorm:
                {
                    // BC1 has no alpha channel — it has a fourth palette entry that means
                    // "nothing here", and only when the endpoints are stored ascending.
                    const ColourBlock read = ColourBlock::read(bytes.first<8>(), true);
                    for (std::size_t texel = 0; texel < into.size(); ++texel)
                        into[texel] = read.isTransparent(texel) ? 0 : 255;
                    return;
                }
                // BC2 and BC3 put their eight bytes of alpha first.
                case TextureFormat::Bc2Srgb:
                case TextureFormat::Bc2Unorm:
                    bc2Alpha(bytes.first<8>(), into);
                    return;
                case TextureFormat::Bc3Srgb:
                case TextureFormat::Bc3Unorm:
                    bc3Alpha(bytes.first<8>(), into);
                    return;
                case TextureFormat::Bc7Srgb:
                case TextureFormat::Bc7Unorm:
                {
                    std::array<std::uint8_t, 64> texels{};
                    decodeBc7(bytes.first<16>(), texels);
                    for (std::size_t texel = 0; texel < into.size(); ++texel)
                        into[texel] = texels[texel * 4 + 3];
                    return;
                }

                // One and two channels of data, whose alpha a sampler hands as one.
                case TextureFormat::Bc4Unorm:
                case TextureFormat::Bc5Unorm:
                    into.fill(255);
                    return;

                // Never a block: `forEachAlpha` reads a loose level itself, and `describeImage` widens or refuses the
                // rest, so one arriving here is a contract broken and not a file.
                case TextureFormat::Rgba8Unorm:
                case TextureFormat::Rgba8Srgb:
                case TextureFormat::Bgra8Srgb:
                case TextureFormat::Bgra8Unorm:
                case TextureFormat::Rgb565:
                case TextureFormat::Argb1555:
                case TextureFormat::Xrgb1555:
                case TextureFormat::Argb4444:
                case TextureFormat::Xrgb4444:
                case TextureFormat::Rgb8:
                case TextureFormat::Bgr8:
                case TextureFormat::Xbgr8:
                case TextureFormat::Xrgb8:
                case TextureFormat::Luminance:
                case TextureFormat::LuminanceAlpha:
                case TextureFormat::Alpha8:
                case TextureFormat::Red8:
                case TextureFormat::Rg8:
                case TextureFormat::Rgba16:
                case TextureFormat::Luminance16:
                case TextureFormat::LuminanceAlpha16:
                case TextureFormat::Red16:
                case TextureFormat::Rg16:
                case TextureFormat::Red16f:
                case TextureFormat::Rg16f:
                case TextureFormat::Rgb16f:
                case TextureFormat::Rgba16f:
                case TextureFormat::Red32f:
                case TextureFormat::Rg32f:
                case TextureFormat::Rgb32f:
                case TextureFormat::Rgba32f:
                case TextureFormat::Unnamed:
                    break;
            }

            // A format nothing above named: a new one that forgets a case lands here rather than reading as opaque.
            Crash::fatal("an alpha read of a format no block reader decodes");
        }

        /// Hands `visit` every texel of one level with its alpha, in row order — a block at a time
        /// for a block format, so a palette is built once a block — until `visit` answers true.
        /// `bytes` begins at the level and holds it whole (`TextureData::levelsFit`). Answers
        /// whether `visit` stopped it.
        template <class Visit>
        bool forEachAlpha(TextureFormat format, std::span<const std::byte> bytes, std::uint32_t width,
            std::uint32_t height, Visit visit)
        {
            const TexelLayout layout = layoutOf(format);
            const MipLevel level{ .mOffset = 0, .mWidth = width, .mHeight = height };

            if (!layout.isBlocked())
            {
                // Alpha is the last byte of a loose texel whichever order the three colours are
                // stated in, and every loose format a description carries is four bytes a texel.
                assert(layout.mBytes == 4 && "a loose texel read as four bytes that is not");
                for (std::uint32_t y = 0; y < height; ++y)
                    for (std::uint32_t x = 0; x < width; ++x)
                    {
                        const std::size_t at = level.texelOffset(x, y, layout.mBytes) + 3;
                        if (visit(x, y, static_cast<std::uint8_t>(bytes[at])))
                            return true;
                    }

                return false;
            }

            const std::uint32_t blocksAcross = (width + 3) / 4;
            const std::uint32_t blocksDown = (height + 3) / 4;
            BlockAlpha alphas;

            for (std::uint32_t row = 0; row < blocksDown; ++row)
                for (std::uint32_t column = 0; column < blocksAcross; ++column)
                {
                    const std::size_t block = level.blockOffset(column, row, layout.mBytes);
                    decodeBlock(format, bytes.subspan(block, layout.mBytes), alphas);

                    // The texels inside the image alone: a block past its edge pads with texels
                    // nothing draws, and one of those must not answer for the texture.
                    const std::uint32_t rows = std::min(4u, height - row * 4);
                    const std::uint32_t columns = std::min(4u, width - column * 4);
                    for (std::uint32_t dy = 0; dy < rows; ++dy)
                        for (std::uint32_t dx = 0; dx < columns; ++dx)
                            if (visit(column * 4 + dx, row * 4 + dy, alphas[dy * 4 + dx]))
                                return true;
                }

            return false;
        }

        /// One level's alpha, decoded into `into` in row order.
        void decodeLevel(TextureFormat format, std::span<const std::byte> bytes, std::uint32_t width,
            std::uint32_t height, std::span<std::uint8_t> into)
        {
            forEachAlpha(format, bytes, width, height, [&](std::uint32_t x, std::uint32_t y, std::uint8_t alpha) {
                into[std::size_t{ y } * width + x] = alpha;
                return false;
            });
        }
    }

    void AlphaImage::build(const TextureData& texture)
    {
        assert(texture.levelsFit() && "an alpha read of a description short of its bytes");
        mValues.clear();

        const std::size_t texels = mShape.layOutLike(texture.mLevels, TexelLayout{ .mBytes = 1 });
        if (texels == 0)
            return;

        // Reserved first, so the room is the texels on every standard library (`ChainBuild::scratchOf`).
        mValues.reserve(texels);
        mValues.assign(texels, std::uint8_t{ 255 });

        for (std::uint32_t at = 0; at < mShape.getLevelCount(); ++at)
        {
            const MipLevel& into = mShape.getLevel(at);
            const std::size_t count = std::size_t{ into.mWidth } * into.mHeight;
            if (count == 0)
                continue;

            decodeLevel(texture.mFormat, texture.bytesOf(at), into.mWidth, into.mHeight,
                std::span(mValues).subspan(into.mOffset, count));
        }
    }

    std::optional<TextureData> describeFinest(const osg::Image& image, TexelScratch& scratch)
    {
        scratch.mLevels.clear();
        scratch.mTexels.clear();

        const Result<TextureData, std::string> read = describeFinestLevel(image, scratch.mLevels, scratch.mTexels);
        if (!read.isOk())
            return std::nullopt;

        return read.value();
    }

    bool reachesSolid(const TextureData& finest)
    {
        // Only as far as the first solid texel: nearly every map that reaches solid does so in its
        // first block, so the walk that decodes the level whole is paid by the clouds alone, which
        // never do.
        assert(finest.levelsFit() && "an alpha read of a description short of its bytes");
        const MipLevel& level = finest.mLevels.front();
        return forEachAlpha(finest.mFormat, finest.bytesOf(0), level.mWidth, level.mHeight,
            [](std::uint32_t, std::uint32_t, std::uint8_t alpha) { return alpha == 255; });
    }

    float cutMisstates(const TextureData& finest)
    {
        assert(finest.levelsFit() && "an alpha read of a description short of its bytes");
        const MipLevel& level = finest.mLevels.front();

        // In bytes and exactly: the two sums are integers, so the share is one rounding of their quotient.
        std::uint64_t misstated = 0;
        std::uint64_t painted = 0;
        forEachAlpha(finest.mFormat, finest.bytesOf(0), level.mWidth, level.mHeight,
            [&](std::uint32_t, std::uint32_t, std::uint8_t alpha) {
                misstated += std::min<std::uint32_t>(alpha, 255u - alpha);
                painted += alpha;
                return false;
            });
        return painted == 0 ? 0.0f : static_cast<float>(static_cast<double>(misstated) / static_cast<double>(painted));
    }

    AlphaRange alphaRange(const TextureData& finest)
    {
        assert(finest.levelsFit() && "an alpha read of a description short of its bytes");
        const MipLevel& level = finest.mLevels.front();
        AlphaRange range{ .mLow = 255, .mHigh = 0 };
        forEachAlpha(finest.mFormat, finest.bytesOf(0), level.mWidth, level.mHeight,
            [&](std::uint32_t, std::uint32_t, std::uint8_t alpha) {
                range.mLow = std::min(range.mLow, alpha);
                range.mHigh = std::max(range.mHigh, alpha);
                return false;
            });

        // A level of no texels holds no alpha, and bounds nothing tighter than the whole range.
        if (range.mLow > range.mHigh)
            return AlphaRange{};

        return range;
    }
}
