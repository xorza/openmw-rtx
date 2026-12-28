#pragma once

#include <cstdint>

#include <osg/Image>
#include <osg/ref_ptr>

#include <components/rtx/renderer/frameimage.hpp>

namespace MyGUI
{
    class ITexture;
}

namespace MyGUIRtx
{
    class RenderManager;
    class Texture;
}

namespace Rtx
{
    class Renderer;
}

namespace MWRender
{
    /// What the ray tracer reads back of the frame it last traced: a picture at a size — a screenshot, a save's
    /// thumbnail — and the frame a loading screen holds up. A read drains the queue, which a stop or a loading
    /// screen may pay and a frame may not, and reads into a buffer of its own that goes with the read: a frame
    /// is read rarely, and a buffer kept for it held 33 MB at 4K for the whole session.
    class FrameReader
    {
    public:
        /// The frame as `renderer` last traced it, as an image `width` by `height` — the frame's own size at
        /// nought — or null before anything was traced. Bottom row first, because every reader here takes
        /// OpenGL's order: `LoadingScreen` inverts V for it, and `osgDB`'s writers expect it.
        static osg::ref_ptr<osg::Image> read(
            Rtx::Renderer& renderer, std::int32_t width, std::int32_t height, Rtx::Channels channels);

        /// The frame frozen into the texture `gui` shows a loading screen through: the texture made on the first
        /// freeze and written again on every one after, black where nothing was traced yet, which is what a fade
        /// from nothing looks like. Bottom row first, as `read` gives a frame.
        ///
        /// **Written through the texture's own lock, and no picture kept**: the bytes a lock lends are the
        /// renderer's, the ones its copy to the device reads, where an image held under a shared texture stood in
        /// main memory for the session, 8.3 MB at 1920 by 1080 and 33 MB at 3840 by 2160.
        MyGUI::ITexture& freeze(Rtx::Renderer& renderer, MyGUIRtx::RenderManager& gui);

    private:
        /// Null before the first freeze. **The interface's, which files it under its name and ends it with itself**:
        /// the window manager that owns the interface goes before the renderer does, so a handle held here would
        /// end the texture through an interface already gone. No frame is frozen after it.
        MyGUIRtx::Texture* mFrozen = nullptr;
    };
}
