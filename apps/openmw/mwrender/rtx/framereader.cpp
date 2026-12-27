#include "framereader.hpp"

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <MyGUI_ITexture.h>
#include <MyGUI_RenderFormat.h>

#include <components/myguirtx/rendermanager.hpp>
#include <components/myguirtx/texture.hpp>
#include <components/rtx/options/frameextents.hpp>
#include <components/rtx/renderer/renderer.hpp>

namespace MWRender
{
    osg::ref_ptr<osg::Image> FrameReader::read(
        Rtx::Renderer& renderer, const std::int32_t width, const std::int32_t height, const Rtx::Channels channels)
    {
        const Rtx::FrameExtents extents = renderer.getExtents();
        if (extents.mOutputWidth == 0 || extents.mOutputHeight == 0)
            return nullptr;

        std::vector<std::uint8_t> pixels;
        renderer.readPixels(pixels);

        const Rtx::TracedFrame frame{
            .mWidth = extents.mOutputWidth,
            .mHeight = extents.mOutputHeight,
            .mPixels = pixels,
        };

        return Rtx::frameImage(frame, width > 0 ? width : static_cast<std::int32_t>(frame.mWidth),
            height > 0 ? height : static_cast<std::int32_t>(frame.mHeight), Rtx::RowOrder::BottomFirst, channels);
    }

    namespace
    {
        /// What the interface files the frozen frame under.
        constexpr std::string_view sFrozenName = "rtx frozen frame";

        /// `texture` at `width` by `height`, locked whole for `fill` to write and sent.
        template <std::invocable<std::span<std::uint8_t>> Fill>
        void write(MyGUIRtx::Texture& texture, const std::uint32_t width, const std::uint32_t height, Fill fill)
        {
            const auto wide = static_cast<std::int32_t>(width);
            const auto tall = static_cast<std::int32_t>(height);
            if (texture.getWidth() != wide || texture.getHeight() != tall)
                texture.createManual(wide, tall, MyGUI::TextureUsage::Write, MyGUI::PixelFormat::R8G8B8A8);

            auto* const bytes = static_cast<std::uint8_t*>(texture.lock(MyGUI::TextureUsage::Write));
            fill(std::span(bytes, std::size_t{ width } * height * 4));
            texture.unlock();
        }
    }

    MyGUI::ITexture& FrameReader::freeze(Rtx::Renderer& renderer, MyGUIRtx::RenderManager& gui)
    {
        if (mFrozen == nullptr)
            mFrozen = &gui.makeTexture(std::string(sFrozenName));

        const Rtx::FrameExtents extents = renderer.getExtents();
        const std::size_t bytes = std::size_t{ extents.mOutputWidth } * extents.mOutputHeight * 4;

        // Read into a buffer that goes with the read, as `read`'s does.
        std::vector<std::uint8_t> pixels;
        if (bytes > 0)
            renderer.readPixels(pixels);

        // A frame shorter than it claims to be is no frame, as `Rtx::frameImage` holds: what was frozen before
        // stays, and black stands where nothing was.
        if (bytes > 0 && pixels.size() >= bytes)
        {
            const Rtx::TracedFrame frame{
                .mWidth = extents.mOutputWidth, .mHeight = extents.mOutputHeight, .mPixels = pixels
            };
            write(*mFrozen, frame.mWidth, frame.mHeight,
                [&](const std::span<std::uint8_t> into) { Rtx::copyFrame(frame, Rtx::RowOrder::BottomFirst, into); });
        }
        else if (mFrozen->getWidth() == 0)
            write(*mFrozen, 1, 1, [](const std::span<std::uint8_t> into) {
                constexpr std::array<std::uint8_t, 4> black{ 0, 0, 0, 255 };
                std::ranges::copy(black, into.begin());
            });

        return *mFrozen;
    }
}
