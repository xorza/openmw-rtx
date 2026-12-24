#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>

#include <components/sdlutil/events.hpp>
#include <components/sdlutil/graphicslistener.hpp>
#include <components/sdlutil/sdlinputwrapper.hpp>

namespace SDLUtil
{
    namespace
    {
        struct NoGraphics final : GraphicsListener
        {
        };

        /// What the window listener was told, in order.
        struct Told final : WindowListener
        {
            void windowVisibilityChange(bool visible) override { mTold.push_back(visible); }
            void windowSized(std::int32_t width, std::int32_t height) override { mSized.emplace_back(width, height); }
            void windowResized(std::int32_t x, std::int32_t y) override { mResized.emplace_back(x, y); }

            std::vector<bool> mTold;
            std::vector<std::pair<std::int32_t, std::int32_t>> mSized;
            std::vector<std::pair<std::int32_t, std::int32_t>> mResized;
        };

        /// SDL's video on its offscreen driver, which needs no display.
        struct OffscreenVideo
        {
            OffscreenVideo()
            {
                SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
                mStarted = SDL_InitSubSystem(SDL_INIT_VIDEO);
            }

            ~OffscreenVideo()
            {
                if (mWindow != nullptr)
                    SDL_DestroyWindow(mWindow);
                if (mStarted)
                    SDL_QuitSubSystem(SDL_INIT_VIDEO);
            }

            OffscreenVideo(const OffscreenVideo&) = delete;
            OffscreenVideo& operator=(const OffscreenVideo&) = delete;

            bool mStarted = false;
            SDL_Window* mWindow = nullptr;
        };

        /// **The listener hears the window's state, not its events**: once when the window shows or
        /// hides, and nothing for an event that leaves the state as it was. An exposure while hidden
        /// is not a window shown, and an occlusion SDL never flagged is not one hidden: each is pushed
        /// by hand, as a system that sends edges out of order would. The window starts hidden, as a
        /// headless run's stays, and an exposure then is not news either.
        TEST(SDLUtilInputWrapperTest, theListenerHearsTheWindowsStateOncePerChange)
        {
            OffscreenVideo video;
            ASSERT_TRUE(video.mStarted) << SDL_GetError();
            video.mWindow = SDL_CreateWindow("input", 64, 32, SDL_WINDOW_HIDDEN);
            ASSERT_NE(video.mWindow, nullptr) << SDL_GetError();

            NoGraphics graphics;
            Told listener;
            InputWrapper input(video.mWindow, graphics, false);
            input.setWindowEventCallback(&listener);

            const auto push = [&](SDL_EventType type) {
                SDL_Event event{};
                event.window.type = type;
                event.window.windowID = SDL_GetWindowID(video.mWindow);
                ASSERT_TRUE(SDL_PushEvent(&event)) << SDL_GetError();
            };

            push(SDL_EVENT_WINDOW_EXPOSED);
            input.capture(true);
            EXPECT_EQ(listener.mTold, std::vector<bool>{}) << "a window never shown told it hides";

            ASSERT_TRUE(SDL_ShowWindow(video.mWindow)) << SDL_GetError();
            input.capture(true);
            EXPECT_EQ(listener.mTold, std::vector<bool>{ true });

            push(SDL_EVENT_WINDOW_OCCLUDED);
            input.capture(true);
            EXPECT_EQ(listener.mTold, std::vector<bool>{ true }) << "an occlusion the flags do not hold";

            ASSERT_TRUE(SDL_HideWindow(video.mWindow)) << SDL_GetError();
            input.capture(true);
            EXPECT_EQ(listener.mTold, (std::vector<bool>{ true, false }));

            push(SDL_EVENT_WINDOW_EXPOSED);
            push(SDL_EVENT_WINDOW_RESTORED);
            input.capture(true);
            EXPECT_EQ(listener.mTold, (std::vector<bool>{ true, false })) << "a hidden window told it shows";

            ASSERT_TRUE(SDL_ShowWindow(video.mWindow)) << SDL_GetError();
            input.capture(true);
            EXPECT_EQ(listener.mTold, (std::vector<bool>{ true, false, true }));
        }

        /// **A resize is told twice, once in each unit**: the window's size in the desktop's unit,
        /// which a windowed game keeps, and its drawable in pixels, which the layout follows. On the
        /// offscreen driver a point is a pixel, so both are the size asked for.
        TEST(SDLUtilInputWrapperTest, aResizeIsToldInTheDesktopsUnitAndInPixels)
        {
            OffscreenVideo video;
            ASSERT_TRUE(video.mStarted) << SDL_GetError();
            video.mWindow = SDL_CreateWindow("input", 64, 32, 0);
            ASSERT_NE(video.mWindow, nullptr) << SDL_GetError();

            NoGraphics graphics;
            Told listener;
            InputWrapper input(video.mWindow, graphics, false);
            input.setWindowEventCallback(&listener);
            input.capture(true);
            listener.mSized.clear();
            listener.mResized.clear();

            ASSERT_TRUE(SDL_SetWindowSize(video.mWindow, 100, 50)) << SDL_GetError();
            input.capture(true);
            EXPECT_EQ(listener.mSized, (std::vector<std::pair<std::int32_t, std::int32_t>>{ { 100, 50 } }));
            EXPECT_EQ(listener.mResized, (std::vector<std::pair<std::int32_t, std::int32_t>>{ { 100, 50 } }));
        }

        /// **The mouse turns the camera as far at every density**: the pointer's place is scaled into the window's
        /// pixels, 10 × 1.5 = 15 and 20 × 1.5 = 30, and its relative motion is not.
        TEST(SDLUtilInputWrapperTest, aDensityScalesThePointersPlaceAndNotItsMotion)
        {
            SDL_MouseMotionEvent motion{};
            motion.x = 10.f;
            motion.y = 20.f;
            motion.xrel = 3.f;
            motion.yrel = -5.f;
            for (const auto& [density, x, y] : { std::array{ 1.f, 10.f, 20.f }, std::array{ 1.5f, 15.f, 30.f } })
            {
                SCOPED_TRACE(density);
                const MouseMotionEvent packed = packagePointerMotion(motion, density);
                EXPECT_EQ(packed.x, x);
                EXPECT_EQ(packed.y, y);
                EXPECT_EQ(packed.xrel, 3.f);
                EXPECT_EQ(packed.yrel, -5.f);
            }
        }
    }
}
