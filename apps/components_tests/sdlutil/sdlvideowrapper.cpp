#include <cstdint>

#include <gtest/gtest.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_video.h>

#include <components/sdlutil/sdlvideowrapper.hpp>
#include <components/settings/windowmode.hpp>

#include "offscreenvideo.hpp"

namespace SDLUtil
{
    namespace
    {
        /// **A window is sized so that its pixels are the resolution asked for, at any density.** 3840
        /// by 2160 pixels at one and a half pixels a point is 3840 / 1.5 = 2560 by 2160 / 1.5 = 1440
        /// points; upstream's `3840 / (5760 / 3840)` divided in whole numbers, came to 3840 again,
        /// and left the window at one and a half times the resolution. At two it is 1920 by 1080, at
        /// one the pixels themselves, and at 1.25 a size that does not divide whole is the nearest
        /// point: 1366 / 1.25 = 1092.8, so 1093.
        TEST(SDLUtilVideoWrapperTest, aWindowsPointsGiveThePixelsAskedForAtAnyDensity)
        {
            EXPECT_EQ(windowPoints(3840, 1.5f), 2560);
            EXPECT_EQ(windowPoints(2160, 1.5f), 1440);
            EXPECT_EQ(windowPoints(3840, 2.f), 1920);
            EXPECT_EQ(windowPoints(2160, 2.f), 1080);
            EXPECT_EQ(windowPoints(3840, 1.f), 3840);
            EXPECT_EQ(windowPoints(1366, 1.25f), 1093);

            // **And back to pixels to the nearest**: 3840 pixels on 2567 points is a density of
            // 1.4959096 in a float, and 2567 times it is 3839.9998, which truncated came to 3839 and
            // listed a mode a pixel narrower than the display's.
            const float fractional = 3840.0f / 2567.0f;
            EXPECT_LT(static_cast<std::int32_t>(2567.0f * fractional), 3840)
                << "the float falls short, or this proves nothing";
            EXPECT_EQ(displayPixels(2567, fractional), 3840);
            EXPECT_EQ(displayPixels(2560, 1.5f), 3840);
            EXPECT_EQ(displayPixels(1093, 1.25f), 1366);
        }

        /// **Where SDL cannot say a window's density or scale, it is one**: SDL answers nought for a
        /// window it does not know, and a density of nought sent every mouse position to the corner.
        TEST(SDLUtilVideoWrapperTest, aDensityOrScaleSDLCannotSayIsOne)
        {
            EXPECT_EQ(pixelDensity(nullptr), 1.f);
            EXPECT_EQ(displayScale(nullptr), 1.f);
        }

        /// A window shows nothing while any of the three flags stands, whatever else is set.
        TEST(SDLUtilVideoWrapperTest, aWindowHiddenMinimizedOrOccludedShowsNothing)
        {
            EXPECT_TRUE(isWindowShown(0));
            EXPECT_TRUE(isWindowShown(SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_RESIZABLE));
            EXPECT_FALSE(isWindowShown(SDL_WINDOW_HIDDEN));
            EXPECT_FALSE(isWindowShown(SDL_WINDOW_MINIMIZED));
            EXPECT_FALSE(isWindowShown(SDL_WINDOW_OCCLUDED));
            EXPECT_FALSE(isWindowShown(SDL_WINDOW_OCCLUDED | SDL_WINDOW_INPUT_FOCUS));
            EXPECT_FALSE(isWindowShown(SDL_WINDOW_MINIMIZED | SDL_WINDOW_OCCLUDED));
        }

        /// A size is the player's to keep only from a window standing at it: not maximized, minimized or
        /// fullscreen, whatever else is set.
        TEST(SDLUtilVideoWrapperTest, aMaximizedMinimizedOrFullscreenWindowIsNotAtItsRestoredSize)
        {
            EXPECT_TRUE(isRestoredSize(0));
            EXPECT_TRUE(isRestoredSize(SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_RESIZABLE | SDL_WINDOW_OCCLUDED));
            EXPECT_FALSE(isRestoredSize(SDL_WINDOW_MAXIMIZED));
            EXPECT_FALSE(isRestoredSize(SDL_WINDOW_MINIMIZED));
            EXPECT_FALSE(isRestoredSize(SDL_WINDOW_FULLSCREEN));
            EXPECT_FALSE(isRestoredSize(SDL_WINDOW_MAXIMIZED | SDL_WINDOW_RESIZABLE | SDL_WINDOW_INPUT_FOCUS));
        }

        /// **Exclusive fullscreen on a display that lists no mode is borderless fullscreen**, as SDL's offscreen
        /// display is: the window fills it and holds no mode. From there a window takes the size it is given.
        TEST(SDLUtilVideoWrapperTest, exclusiveFullscreenWithNoModeToTakeIsBorderless)
        {
            OffscreenVideo video;
            ASSERT_TRUE(video.mStarted) << SDL_GetError();
            video.mWindow = SDL_CreateWindow("video", 64, 32, 0);
            ASSERT_NE(video.mWindow, nullptr) << SDL_GetError();

            for (const Settings::WindowMode mode :
                { Settings::WindowMode::Fullscreen, Settings::WindowMode::WindowedFullscreen })
            {
                SCOPED_TRACE(static_cast<std::int32_t>(mode));
                setVideoMode(video.mWindow, 100, 50, mode, true);
                EXPECT_EQ(SDL_GetWindowFullscreenMode(video.mWindow), nullptr);
                EXPECT_NE(SDL_GetWindowFlags(video.mWindow) & SDL_WINDOW_FULLSCREEN, 0u);

                setVideoMode(video.mWindow, 100, 50, Settings::WindowMode::Windowed, true);
                EXPECT_EQ(SDL_GetWindowFlags(video.mWindow) & SDL_WINDOW_FULLSCREEN, 0u);
                std::int32_t width = 0;
                std::int32_t height = 0;
                ASSERT_TRUE(SDL_GetWindowSize(video.mWindow, &width, &height)) << SDL_GetError();
                EXPECT_EQ(width, 100);
                EXPECT_EQ(height, 50);
            }
        }
    }
}
