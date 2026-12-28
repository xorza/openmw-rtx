#include "filechain.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <osg/Image>

#include <components/rtx/image/chainbuild.hpp>
#include <components/rtx/image/imagedescription.hpp>
#include <components/rtx/image/madelayout.hpp>
#include <components/rtx/image/textureformat.hpp>

#include "chainpass.hpp"
#include "conversionpass.hpp"

namespace Rtx
{
    namespace
    {
        TextureCompanion companionOf(const TextureEncoding encoding)
        {
            return encoding == TextureEncoding::Normal ? TextureCompanion::Spread : TextureCompanion::Neutral;
        }

        ImageShape shapeOfLayout(const MadeLayout& layout, const TextureEncoding encoding)
        {
            return ImageShape{ .mSource = TextureSource::File,
                .mFormat = layout.mFormat,
                .mWidth = layout.mWidth,
                .mHeight = layout.mHeight,
                .mLevels = static_cast<std::uint8_t>(layout.mCount),
                .mCompanion = companionOf(encoding) };
        }
    }

    bool isChainMade(const osg::Image& file, const TextureEncoding encoding)
    {
        const TextureFormat format = readFormat(file, encoding);
        if (!isUploadable(format) && !isWidened(format))
            return false;
        // A side no build lays makes no chain, as the run finds of its texels (`ChainBuild::rebuilds`): planned
        // otherwise, the request reserved a chain's room for a file that stands as it is.
        if (!ChainBuild::buildsAt(static_cast<std::uint32_t>(file.s()), static_cast<std::uint32_t>(file.t())))
            return false;
        return encoding != TextureEncoding::Colour
            || (file.getNumMipmapLevels() <= 1
                && static_cast<std::size_t>(file.s()) * static_cast<std::size_t>(file.t()) > 1)
            || !layoutOf(format).isBlocked();
    }

    ImageShape shapeOfFile(const osg::Image& file, const osg::Image* const partner, const TextureEncoding encoding)
    {
        const TextureFormat own = readFormat(file, encoding);
        const ImageShape stands{ .mSource = TextureSource::File,
            .mFormat = own,
            .mWidth = static_cast<std::uint32_t>(std::max(file.s(), 1)),
            .mHeight = static_cast<std::uint32_t>(std::max(file.t(), 1)),
            .mLevels = static_cast<std::uint8_t>(std::max(levelCountOf(file), 1u)),
            .mCompanion = companionOf(encoding) };
        if (!isChainMade(file, encoding))
            return stands;

        std::optional<MadeLayout> made;
        if (partner != nullptr)
            made = ConversionPass::madeLayout(
                ConversionPass::Input{ .mImage = file, .mPartner = *partner, .mEncoding = encoding }, ChainForm::Bc7);
        else
        {
            const ChainPass::Input input{ .mImage = file, .mEncoding = encoding };
            made = ChainPass::madeLayout(input, ChainPass::formOfHeader(input));
        }
        return made.has_value() ? shapeOfLayout(*made, encoding) : stands;
    }
}
