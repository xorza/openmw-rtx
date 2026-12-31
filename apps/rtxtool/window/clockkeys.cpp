#include "clockkeys.hpp"

#include <cstdint>
#include <utility>

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_scancode.h>

namespace RtxTool {
ClockPress ClockKeys::listen() {
    const bool* const keys = SDL_GetKeyboardState(nullptr);
    const bool faster = mFaster.wentDown(keys[SDL_SCANCODE_PERIOD]);
    const bool slower = mSlower.wentDown(keys[SDL_SCANCODE_COMMA]);
    const bool dayOn = mDayOn.wentDown(keys[SDL_SCANCODE_INSERT]);
    const bool dayBack = mDayBack.wentDown(keys[SDL_SCANCODE_DELETE]);
    const std::int32_t runs = (keys[SDL_SCANCODE_PAGEUP] ? 1 : 0) - (keys[SDL_SCANCODE_PAGEDOWN] ? 1 : 0);
    const std::int32_t ran = std::exchange(mRan, runs);
    return ClockPress{
        .mPause = mPause.wentDown(keys[SDL_SCANCODE_SLASH]),
        .mSpeedSteps = (faster ? 1 : 0) - (slower ? 1 : 0),
        .mDays = (dayOn ? 1 : 0) - (dayBack ? 1 : 0),
        .mRuns = runs,
        .mLetGo = ran != 0 && runs == 0,
    };
}
} // namespace RtxTool
