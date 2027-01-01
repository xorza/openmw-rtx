#include <optional>

#include <gtest/gtest.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>
#include <glm/vec2.hpp>
#include <osg/Vec2i>

#include <apps/components_tests/sdlutil/offscreenvideo.hpp>
#include <apps/openmw/mwrender/rtx/rtxwindow.hpp>

namespace MWRender {
namespace {
/// **A window on SDL's offscreen driver has no display, and is made with no surface**: what a
/// run on a box with no monitor, and the gate's integration step, make the window on, which
/// the backend is then handed none of. A window made with a backend's flags has a surface
/// whatever they are, as the null backend's are none.
TEST(RtxWindowTest, aWindowOnTheOffscreenDriverHasNoDisplayAndIsMadeWithNoSurface) {
    const SDLUtil::OffscreenVideo video;
    ASSERT_TRUE(video.mStarted) << SDL_GetError();
    EXPECT_FALSE(RtxWindow::hasDisplay());

    const RtxWindow nowhere(std::nullopt, std::nullopt);
    EXPECT_FALSE(nowhere.hasSurface());
    EXPECT_EQ(SDL_GetWindowFlags(nowhere.get()) & SDL_WINDOW_VULKAN, 0u);

    const RtxWindow given(SDL_WindowFlags{ 0 }, std::nullopt);
    EXPECT_TRUE(given.hasSurface());
}

/// **A window is hidden until it is shown**, when there is a picture to put in it, and has a run's pixels either way.
TEST(RtxWindowTest, aWindowIsHiddenUntilItIsShown) {
    const SDLUtil::OffscreenVideo video;
    ASSERT_TRUE(video.mStarted) << SDL_GetError();

    RtxWindow window(std::nullopt, glm::ivec2(640, 360));
    EXPECT_NE(SDL_GetWindowFlags(window.get()) & SDL_WINDOW_HIDDEN, 0u);
    EXPECT_EQ(window.readSize(), osg::Vec2i(640, 360));

    // As a desktop may leave it: another size than the run states.
    SDL_SetWindowSize(window.get(), 800, 600);
    window.show();
    EXPECT_EQ(SDL_GetWindowFlags(window.get()) & SDL_WINDOW_HIDDEN, 0u);
    EXPECT_EQ(window.readSize(), osg::Vec2i(640, 360));

    RtxWindow free(std::nullopt, std::nullopt);
    SDL_SetWindowSize(free.get(), 800, 600);
    free.show();
    EXPECT_EQ(free.readSize(), osg::Vec2i(800, 600)) << "one that states no pixels keeps what it is given";
}
} // namespace
} // namespace MWRender
