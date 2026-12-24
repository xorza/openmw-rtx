#pragma once

#include <cstdint>
#include <string>

#include <MyGUI_KeyCode.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keycode.h>

namespace MyGUI
{
    struct MouseButton;
}

namespace SDLUtil
{
    /// The label printed on a face button of `gamepad`, or of a standard gamepad if it is null. The buttons are
    /// positions, so the south one is B on a Nintendo pad.
    SDL_GamepadButtonLabel gamepadButtonLabel(SDL_Gamepad* gamepad, std::int32_t button);

    /// The name of a button of `gamepad`, or of a standard gamepad if it is null.
    std::string sdlControllerButtonToString(SDL_Gamepad* gamepad, std::int32_t button);

    std::string sdlControllerAxisToString(std::int32_t axis);

    MyGUI::MouseButton sdlMouseButtonToMyGui(Uint8 button);
    Uint8 myGuiMouseButtonToSdl(MyGUI::MouseButton button);

    MyGUI::KeyCode sdlKeyToMyGUI(SDL_Keycode code);

    /// **Whether a key with modifiers `mod` types a character**, which a text field takes in place of the game: a
    /// printable key, and the keypad's digits and point with NumLock on, which type them, where with NumLock off they
    /// stand for the arrows and the keys around them (SDL's `hide_numpad`, `SDL_ConvertNumpadKeycode`). The keypad's
    /// operators type whatever NumLock says.
    bool typesText(SDL_Keycode key, SDL_Keymod mod);

    /// The character `key` stands for with no modifier held, in UTF-8, or nothing for a key that stands for none, as an
    /// arrow or a key of the keypad.
    std::string keySymbol(SDL_Keycode key);

    SDL_Keycode myGuiKeyToSdl(MyGUI::KeyCode button);
}
