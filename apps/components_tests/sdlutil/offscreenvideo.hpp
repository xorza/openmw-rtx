#pragma once

#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>

namespace SDLUtil
{
    /// SDL's video on its offscreen driver, which needs no display, and the driver hint put back.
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
            SDL_ResetHint(SDL_HINT_VIDEO_DRIVER);
        }

        OffscreenVideo(const OffscreenVideo&) = delete;
        OffscreenVideo& operator=(const OffscreenVideo&) = delete;

        bool mStarted = false;
        SDL_Window* mWindow = nullptr;
    };
}
