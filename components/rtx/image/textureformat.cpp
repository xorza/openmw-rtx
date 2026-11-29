#include "textureformat.hpp"

#include <array>
#include <string_view>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC, RGTC and BPTC formats, which Windows's gl.h lacks

#include <components/sceneutil/util.hpp>

namespace Rtx
{
    namespace
    {
        /// A pixel format and a data type a loaded image names, and the format each encoding reads it as. **A loose
        /// format is the two together**: the pixel format says which channels and the data type how many bits they
        /// take, so `GL_BGRA` is four bytes a texel under `GL_UNSIGNED_BYTE` and two under
        /// `GL_UNSIGNED_SHORT_1_5_5_5_REV`. A block states its own size, and its data type means nothing (`sAnyType`).
        /// A pair not listed is `Unnamed`.
        struct GlFormat
        {
            GLenum mPixelFormat;
            GLenum mType;
            TextureFormat mColour;
            TextureFormat mData;
        };

        constexpr GLenum sAnyType = 0;

        constexpr GlFormat both(GLenum pixelFormat, GLenum type, TextureFormat format)
        {
            return GlFormat{ pixelFormat, type, format, format };
        }

        constexpr std::array sGlFormats{
            // One format for both spellings: whether the file's header claimed alpha decides
            // nothing, since a BC1 block carries its punch-through bit either way — every mask in
            // the game is a punch-through BC1 block, and almost none of Morrowind's files set
            // `DDPF_ALPHAPIXELS`, so believing the header would leave every canopy a solid card.
            GlFormat{
                GL_COMPRESSED_RGB_S3TC_DXT1_EXT, sAnyType, TextureFormat::Bc1RgbaSrgb, TextureFormat::Bc1RgbaUnorm },
            GlFormat{
                GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, sAnyType, TextureFormat::Bc1RgbaSrgb, TextureFormat::Bc1RgbaUnorm },
            GlFormat{ GL_COMPRESSED_RGBA_S3TC_DXT3_EXT, sAnyType, TextureFormat::Bc2Srgb, TextureFormat::Bc2Unorm },
            GlFormat{ GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, sAnyType, TextureFormat::Bc3Srgb, TextureFormat::Bc3Unorm },
            // BC7 as OpenSceneGraph names a DX10 file of `DXGI_FORMAT_BC7_UNORM` and of its `_SRGB` twin, one format
            // for both spellings again (`docs/architecture.md`, "A BC7 file is read as it is").
            GlFormat{ GL_COMPRESSED_RGBA_BPTC_UNORM, sAnyType, TextureFormat::Bc7Srgb, TextureFormat::Bc7Unorm },
            GlFormat{ GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, sAnyType, TextureFormat::Bc7Srgb, TextureFormat::Bc7Unorm },
            // One and two channels are no colour: MVR PBR ships three neck diffuse maps as BC5, with
            // their blue gone, and a colour slot refuses them by name rather than drawing them yellow.
            GlFormat{ GL_COMPRESSED_RED_GREEN_RGTC2_EXT, sAnyType, TextureFormat::Unnamed, TextureFormat::Bc5Unorm },
            GlFormat{ GL_COMPRESSED_RED_RGTC1_EXT, sAnyType, TextureFormat::Unnamed, TextureFormat::Bc4Unorm },
            // Not every file the game ships is a block. The sky's cloud decks are plain 32-bit
            // `DDPF_RGB`, which is what a texture painted for a full-screen dome would be, and
            // taking only the compressed formats would draw every weather's clouds grey.
            GlFormat{ GL_RGBA, GL_UNSIGNED_BYTE, TextureFormat::Rgba8Srgb, TextureFormat::Rgba8Unorm },
            GlFormat{ GL_BGRA, GL_UNSIGNED_BYTE, TextureFormat::Bgra8Srgb, TextureFormat::Bgra8Unorm },
            both(GL_RGB, GL_UNSIGNED_BYTE, TextureFormat::Rgb8),
            both(GL_RGB, GL_UNSIGNED_SHORT_5_6_5, TextureFormat::Rgb565),
            both(GL_BGR, GL_UNSIGNED_BYTE, TextureFormat::Bgr8),
            both(GL_LUMINANCE, GL_UNSIGNED_BYTE, TextureFormat::Luminance),
            both(GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, TextureFormat::LuminanceAlpha),
            both(GL_ALPHA, GL_UNSIGNED_BYTE, TextureFormat::Alpha8),
            both(GL_RED, GL_UNSIGNED_BYTE, TextureFormat::Red8),
            both(GL_RG, GL_UNSIGNED_BYTE, TextureFormat::Rg8),
            both(GL_RGBA, GL_UNSIGNED_SHORT, TextureFormat::Rgba16),
            both(GL_LUMINANCE, GL_UNSIGNED_SHORT, TextureFormat::Luminance16),
            both(GL_LUMINANCE_ALPHA, GL_UNSIGNED_SHORT, TextureFormat::LuminanceAlpha16),
            both(GL_RED, GL_UNSIGNED_SHORT, TextureFormat::Red16),
            both(GL_RG, GL_UNSIGNED_SHORT, TextureFormat::Rg16),
            both(GL_RED, GL_HALF_FLOAT, TextureFormat::Red16f),
            both(GL_RG, GL_HALF_FLOAT, TextureFormat::Rg16f),
            both(GL_RGB, GL_HALF_FLOAT, TextureFormat::Rgb16f),
            both(GL_RGBA, GL_HALF_FLOAT, TextureFormat::Rgba16f),
            both(GL_RED, GL_FLOAT, TextureFormat::Red32f),
            both(GL_RG, GL_FLOAT, TextureFormat::Rg32f),
            both(GL_RGB, GL_FLOAT, TextureFormat::Rgb32f),
            both(GL_RGBA, GL_FLOAT, TextureFormat::Rgba32f),
        };
    }

    TextureFormat readFormat(const osg::Image& image, const TextureEncoding encoding)
    {
        const GLenum pixelFormat = image.getPixelFormat();
        const GLenum type = image.getDataType();

        // A sixteen-bit file whose header gave its spare bit no mask: OpenSceneGraph keeps the
        // four-channel pixel format and says so in the internal one.
        if (pixelFormat == GL_BGRA && (type == GL_UNSIGNED_SHORT_1_5_5_5_REV || type == GL_UNSIGNED_SHORT_4_4_4_4_REV))
        {
            const bool opaque = image.getInternalTextureFormat() == GL_RGB;
            if (type == GL_UNSIGNED_SHORT_1_5_5_5_REV)
                return opaque ? TextureFormat::Xrgb1555 : TextureFormat::Argb1555;
            return opaque ? TextureFormat::Xrgb4444 : TextureFormat::Argb4444;
        }

        // And a thirty-two-bit one whose header gave its spare byte no mask, the same way a byte
        // wide: four bytes a texel in the order the pixel format states, the fourth undefined.
        if ((pixelFormat == GL_BGRA || pixelFormat == GL_RGBA) && type == GL_UNSIGNED_BYTE
            && image.getInternalTextureFormat() == GL_RGB)
            return pixelFormat == GL_BGRA ? TextureFormat::Xrgb8 : TextureFormat::Xbgr8;

        for (const GlFormat& row : sGlFormats)
            if (row.mPixelFormat == pixelFormat && (row.mType == sAnyType || row.mType == type))
                return isColour(encoding) ? row.mColour : row.mData;

        return TextureFormat::Unnamed;
    }

    bool carriesHeight(const osg::Image& normalMap)
    {
        return SceneUtil::computeUnsizedPixelFormat(normalMap.getPixelFormat()) != GL_RG;
    }

    std::string_view nameOf(TextureFormat format)
    {
        return traitsOf(format).mName;
    }
}
