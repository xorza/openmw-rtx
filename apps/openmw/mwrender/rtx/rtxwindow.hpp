#pragma once

#include <limits>
#include <memory>
#include <optional>

#include <SDL3/SDL_video.h>
#include <glm/vec2.hpp>
#include <osg/Vec2i>

#include <components/common/language/cstringview.hpp>
#include <components/framing/presentation.hpp>

namespace osg {
class Camera;
}

namespace Rtx {
class Renderer;
}

namespace MWRender {
/// The SDL window the ray tracer draws into. No GL context is ever made on it. Before the backend in
/// whatever owns both, because the backend's surface is on it.
class RtxWindow {
public:
    /// Makes the window, hidden, from the video settings, or at `pixels` where a run states them,
    /// with `surface`, what the backend presents to (`surfaceFlagsOf`), or none for a window no frame
    /// is shown in. Throws where SDL refuses.
    RtxWindow(std::optional<SDL_WindowFlags> surface, std::optional<glm::ivec2> pixels);

    /// Shows the window and waits for the size the desktop gives it, which is made the run's pixels
    /// again where it states them.
    void show();

    /// Whether SDL's video driver has a display a frame can be shown on: every driver but `offscreen`.
    /// Where it has none the window takes no surface and the backend makes no presenter but traces every
    /// frame all the same, as NVIDIA's driver presents nothing to the headless surface it offers.
    static bool hasDisplay();

    SDL_Window* get() const { return mWindow.get(); }

    /// Whether the backend presents to this window, which is whether it was made with a surface.
    bool hasSurface() const { return mHasSurface; }

    /// The size SDL reports now, in pixels.
    osg::Vec2i readSize() const;

    /// Sizes the trace, the surface and the viewport to `presentation`, `now` being the host's
    /// clock (`MWRender::LoopClock::getNow`): at once where the frame alone moved, and once the
    /// window has kept one size for `sSettleSeconds` where the window moved. Asked every frame,
    /// because a surface that stopped matching the window is remade by the call it makes.
    void fit(Rtx::Renderer& renderer, osg::Camera& camera, const Framing::Presentation& presentation, double now);

    /// Sizes the trace, the surface and the viewport to `presentation`, now: what `fit` does
    /// once the window settles, and what a renderer just made does before any frame has a
    /// clock.
    void apply(Rtx::Renderer& renderer, osg::Camera& camera, const Framing::Presentation& presentation);

    /// Writes the title, where somebody can see it: a hidden window keeps whatever it had.
    void setTitle(CStringView title);

private:
    std::unique_ptr<SDL_Window, void (*)(SDL_Window*)> mWindow{ nullptr, SDL_DestroyWindow };
    bool mHasSurface = false;
    std::optional<glm::ivec2> mPixels;

    /// The window size last applied or asked for, and since when. Never is further back than any moment,
    /// so a size applied stands settled.
    osg::Vec2i mAskedDrawable;
    double mAskedSince = -std::numeric_limits<double>::infinity();
};
} // namespace MWRender
