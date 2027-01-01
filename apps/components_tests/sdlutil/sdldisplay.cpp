#include <cstdint>
#include <initializer_list>
#include <optional>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <SDL3/SDL_video.h>

#include <components/sdlutil/sdldisplay.hpp>

namespace SDLUtil {
namespace {
SDL_DisplayMode modeOf(
    const std::int32_t width,
    const std::int32_t height,
    const float density = 1.0f,
    const float refresh = 60.0f
) {
    SDL_DisplayMode mode{};
    mode.w = width;
    mode.h = height;
    mode.pixel_density = density;
    mode.refresh_rate = refresh;
    return mode;
}

/// `modes` in the order given, and the width, height, density and refresh rate of the one picked.
void expectPicked(
    const std::initializer_list<SDL_DisplayMode> modes,
    const SDL_DisplayMode& desktop,
    const SDL_DisplayMode& expected
) {
    std::vector<const SDL_DisplayMode*> listed;
    for (const SDL_DisplayMode& mode : modes) {
        listed.push_back(&mode);
    }
    const std::optional<SDL_DisplayMode> picked = pickDesktopMode(listed, desktop);
    ASSERT_TRUE(picked.has_value());
    EXPECT_EQ(picked->w, expected.w);
    EXPECT_EQ(picked->h, expected.h);
    EXPECT_EQ(picked->pixel_density, expected.pixel_density);
    EXPECT_EQ(picked->refresh_rate, expected.refresh_rate);
}

/// **Exclusive fullscreen has the display's pixels at any scale**, where the list has the desktop in points as well.
TEST(SDLUtilDisplayTest, theDesktopsModeIsTheOneWithItsPixels) {
    // 2560 by 1440 at 1.5: 1707 points at 2560 / 1707 pixels each.
    const SDL_DisplayMode scaled = modeOf(1707, 960, 2560.0f / 1707.0f);
    expectPicked({ modeOf(2560, 1440), modeOf(1920, 1080), scaled, modeOf(1280, 720) }, scaled, modeOf(2560, 1440));

    // 3840 by 2160 at 1.7: 1271 points times 3840 / 2259 is 2160.5, a pixel more than the display has.
    const SDL_DisplayMode over = modeOf(2259, 1271, 3840.0f / 2259.0f);
    expectPicked({ modeOf(3840, 2160), modeOf(3200, 1800), over }, over, modeOf(3840, 2160));

    // 1440 by 5120, a wide display on its end: 3636 points times 1440 / 1022 is 5123.1, as its shape carries the
    // width's rounding into the height 3.6 times over.
    const SDL_DisplayMode upright = modeOf(1022, 3636, 1440.0f / 1022.0f);
    expectPicked({ modeOf(1440, 5120), upright, modeOf(900, 1600) }, upright, modeOf(1440, 5120));

    // 2560 by 1440 at 0.75 is 3413 by 1920 points, more than it has pixels.
    const SDL_DisplayMode shrunk = modeOf(3413, 1920, 2560.0f / 3413.0f);
    expectPicked({ shrunk, modeOf(2560, 1440), modeOf(1920, 1080) }, shrunk, modeOf(2560, 1440));

    // A display that is not scaled, set below its largest mode, keeps the size it is set to, to the pixel.
    expectPicked({ modeOf(1920, 1080), modeOf(1368, 768), modeOf(1366, 768) }, modeOf(1366, 768), modeOf(1366, 768));
}

/// Of the modes of one size, the one at the desktop's refresh rate.
TEST(SDLUtilDisplayTest, theDesktopsModeKeepsItsRefreshRate) {
    const auto at = [](const float refresh) { return modeOf(2560, 1440, 1.0f, refresh); };
    expectPicked({ at(240.0f), at(120.0f), at(60.0f) }, at(120.0f), at(120.0f));
    expectPicked({ at(240.0f), at(120.0f), at(60.0f) }, at(60.0f), at(60.0f));
}

/// A list with the desktop only under its density gives that, and an empty one gives none.
TEST(SDLUtilDisplayTest, aDesktopListedInPointsAloneIsTakenAsItIs) {
    const SDL_DisplayMode dense = modeOf(1512, 982, 2.0f);
    expectPicked({ dense, modeOf(1512, 982), modeOf(1280, 800) }, dense, dense);
    EXPECT_FALSE(pickDesktopMode({}, dense).has_value());
}

/// **Every size offered is one the display has**: 2259 by 1271 points at 3840 / 2259 pixels each come to 3840 by 2161,
/// which is the display's own 3840 by 2160 listed again.
TEST(SDLUtilDisplayTest, aDesktopListedInPointsAddsNoResolutionOfItsOwn) {
    const auto sizesOf = [](const std::initializer_list<SDL_DisplayMode> modes) {
        std::vector<const SDL_DisplayMode*> listed;
        for (const SDL_DisplayMode& mode : modes) {
            listed.push_back(&mode);
        }
        std::vector<std::pair<std::int32_t, std::int32_t>> sizes;
        for (const DisplayResolution& resolution : resolutionsOf(listed)) {
            sizes.emplace_back(resolution.mWidth, resolution.mHeight);
        }
        return sizes;
    };
    using Sizes = std::vector<std::pair<std::int32_t, std::int32_t>>;

    EXPECT_EQ(
        sizesOf({ modeOf(3840, 2160), modeOf(3200, 1800), modeOf(2259, 1271, 3840.0f / 2259.0f) }),
        (Sizes{ { 3840, 2160 }, { 3200, 1800 } })
    );
    // In points alone it is the one there is, and a refresh rate more adds no size.
    EXPECT_EQ(
        sizesOf({ modeOf(1512, 982, 2.0f), modeOf(1280, 800, 1.0f, 120.0f), modeOf(1280, 800) }),
        (Sizes{ { 3024, 1964 }, { 1280, 800 } })
    );
    // Two sizes in pixels stay two, however near.
    EXPECT_EQ(sizesOf({ modeOf(1366, 768), modeOf(1368, 768) }), (Sizes{ { 1368, 768 }, { 1366, 768 } }));
}
} // namespace
} // namespace SDLUtil
