#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <osg/GL>
#include <osg/Image>
#include <osg/ref_ptr>

namespace Rtx::Testing
{
    /// An image of `width` by `height` texels in `format` and `type`, one deep, every byte nought, under the name
    /// `file` a loader would give it: what a test of a reader hands it where a file would arrive.
    inline osg::ref_ptr<osg::Image> makeImage(std::string_view file, std::int32_t width, std::int32_t height,
        GLenum format = GL_RGBA, GLenum type = GL_UNSIGNED_BYTE)
    {
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->setFileName(std::string(file));
        image->allocateImage(width, height, 1, format, type);
        std::fill_n(image->data(), image->getTotalSizeInBytes(), static_cast<std::uint8_t>(0));
        return image;
    }

    /// An image of `width` by `height` in `format` holding `bytes`, as a file's loader hands one over: one level, and
    /// one more at each of `offsets`, where it begins.
    inline osg::ref_ptr<osg::Image> makeImageOf(std::string_view file, std::uint32_t width, std::uint32_t height,
        GLenum format, std::span<const std::uint8_t> bytes, const osg::Image::MipmapDataType& offsets = {})
    {
        const bool loose = format == GL_RGBA || format == GL_BGRA;
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->setFileName(std::string(file));
        auto* const data = new std::uint8_t[bytes.size()];
        std::ranges::copy(bytes, data);
        image->setImage(static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), 1,
            static_cast<GLint>(loose ? GL_RGBA8 : format), format, GL_UNSIGNED_BYTE, data, osg::Image::USE_NEW_DELETE);
        image->setMipmapLevels(offsets);
        return image;
    }

    /// `makeImageOf` of `width` by `height` RGBA8 texels with no chain, every byte `value`.
    inline osg::ref_ptr<osg::Image> makeFlatImage(
        std::string_view file, std::uint32_t width, std::uint32_t height, std::uint8_t value)
    {
        return makeImageOf(
            file, width, height, GL_RGBA, std::vector<std::uint8_t>(std::size_t{ width } * height * 4, value));
    }

    /// `makeImageOf` of `levels` levels of a block format, every block of every level `block`.
    inline osg::ref_ptr<osg::Image> makeBlockChain(std::string_view file, std::uint32_t width, std::uint32_t height,
        std::uint32_t levels, GLenum format, std::span<const std::uint8_t> block)
    {
        osg::Image::MipmapDataType offsets;
        std::vector<std::uint8_t> bytes;
        for (std::uint32_t level = 0; level < levels; ++level)
        {
            if (level > 0)
                offsets.push_back(static_cast<std::uint32_t>(bytes.size()));
            const std::uint32_t across = (std::max(width >> level, 1u) + 3) / 4;
            const std::uint32_t down = (std::max(height >> level, 1u) + 3) / 4;
            for (std::uint32_t at = 0; at < across * down; ++at)
                bytes.insert(bytes.end(), block.begin(), block.end());
        }
        return makeImageOf(file, width, height, format, bytes, offsets);
    }

    /// A block's bytes as a file's image holds them.
    template <std::size_t Size>
    std::array<std::uint8_t, Size> fileBytesOf(const std::array<std::byte, Size>& block)
    {
        return std::bit_cast<std::array<std::uint8_t, Size>>(block);
    }
}
