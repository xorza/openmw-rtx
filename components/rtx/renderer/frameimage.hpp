#pragma once

#include <cstdint>
#include <span>

#include <osg/Image>
#include <osg/ref_ptr>

namespace Rtx
{
    /// A traced frame as a backend hands it over: tightly packed 8-bit RGBA, row zero at the top.
    struct TracedFrame
    {
        std::uint32_t mWidth = 0;
        std::uint32_t mHeight = 0;
        std::span<const std::uint8_t> mPixels;
    };

    /// Which end of the picture row zero of the result holds.
    enum class RowOrder
    {
        /// The trace's own, and what MyGUI takes: the interface draws a texture from the top down.
        TopFirst,

        /// OpenSceneGraph's, and what `osgDB`'s writers and a savegame thumbnail expect.
        BottomFirst,
    };

    /// How many bytes a pixel of the result carries, which is its pixel format.
    enum class Channels : std::int32_t
    {
        /// The frame's own, and what a locked texture and a PNG take.
        Rgba = 4,

        /// A savegame thumbnail's: its writer is JPEG, which has no alpha to carry and refuses a
        /// four-channel image outright — an `ERROR_IN_WRITING_FILE` and a save with no picture in
        /// it, which is what the rasterizer avoids by reading its screenshots back as `GL_RGB`.
        Rgb = 3,
    };

    /// **The frame's own bytes into `into`, a row at a time in the order asked**: what a locked texture takes, and
    /// what `frameImage` writes where nothing is resized. `into` is the frame's size exactly, four bytes a pixel,
    /// and the frame holds every pixel it claims: a contract, since both callers checked.
    void copyFrame(const TracedFrame& frame, RowOrder order, std::span<std::uint8_t> into);

    /// The frame as an `osg::Image` of the size and the format asked for: at another size, the
    /// middle of the frame at the asked aspect, averaged over the area each pixel covers, as the
    /// rasterizer's thumbnail is cut and scaled — here and not through `osg::Image::scaleImage`,
    /// which is `gluScaleImage`, because there is no GL context on this path. Null where either
    /// extent is zero or `frame.mPixels` is shorter than the frame it claims to be, because a
    /// picture of part of a frame is worse than none.
    osg::ref_ptr<osg::Image> frameImage(const TracedFrame& frame, std::int32_t width, std::int32_t height,
        RowOrder order, Channels channels = Channels::Rgba);
}
