#include "navigationkeys.hpp"

#include <cstddef>

#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_keycode.h>
#include <SDL3/SDL_scancode.h>

namespace RtxTool {
NavigationPress NavigationKeys::listen() {
    // In the order of `WalkerSize`, as they stand on the keyboard.
    constexpr std::array<SDL_Scancode, sWalkerSizeCount> walkers{ SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_C,
        SDL_SCANCODE_V };

    const bool* const keys = SDL_GetKeyboardState(nullptr);
    const bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;

    const bool shows = mMesh.wentDown(keys[SDL_SCANCODE_N]);
    NavigationPress press{
        .mMesh = shows && !shift,
        .mEveryPath = shows && shift,
        .mStand = shift,
        .mTakeAway = mTakeAway.wentDown(keys[SDL_SCANCODE_BACKSPACE]),
    };
    for (std::size_t i = 0; i < walkers.size(); ++i) {
        if (mWalkers[i].wentDown(keys[walkers[i]])) {
            press.mWalker = static_cast<WalkerSize>(i);
        }
    }
    return press;
}
} // namespace RtxTool
