#include "sdlmappings.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>

#include <MyGUI_MouseButton.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_stdinc.h>

namespace SDLUtil
{
    SDL_GamepadButtonLabel gamepadButtonLabel(SDL_Gamepad* gamepad, std::int32_t button)
    {
        const auto gamepadButton = static_cast<SDL_GamepadButton>(button);
        return gamepad != nullptr ? SDL_GetGamepadButtonLabel(gamepad, gamepadButton)
                                  : SDL_GetGamepadButtonLabelForType(SDL_GAMEPAD_TYPE_STANDARD, gamepadButton);
    }

    std::string sdlControllerButtonToString(SDL_Gamepad* gamepad, std::int32_t button)
    {
        switch (gamepadButtonLabel(gamepad, button))
        {
            case SDL_GAMEPAD_BUTTON_LABEL_A:
                return "A Button";
            case SDL_GAMEPAD_BUTTON_LABEL_B:
                return "B Button";
            case SDL_GAMEPAD_BUTTON_LABEL_X:
                return "X Button";
            case SDL_GAMEPAD_BUTTON_LABEL_Y:
                return "Y Button";
            case SDL_GAMEPAD_BUTTON_LABEL_CROSS:
                return "Cross Button";
            case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE:
                return "Circle Button";
            case SDL_GAMEPAD_BUTTON_LABEL_SQUARE:
                return "Square Button";
            case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE:
                return "Triangle Button";
            case SDL_GAMEPAD_BUTTON_LABEL_UNKNOWN:
                break;
        }

        switch (button)
        {
            case SDL_GAMEPAD_BUTTON_BACK:
                return "Back Button";
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
                return "DPad Down";
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
                return "DPad Left";
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
                return "DPad Right";
            case SDL_GAMEPAD_BUTTON_DPAD_UP:
                return "DPad Up";
            case SDL_GAMEPAD_BUTTON_GUIDE:
                return "Guide Button";
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
                return "Left Shoulder";
            case SDL_GAMEPAD_BUTTON_LEFT_STICK:
                return "Left Stick Button";
            case SDL_GAMEPAD_BUTTON_MISC1:
                return "Misc 1";
            case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1:
                return "Paddle 1";
            case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1:
                return "Paddle 2";
            case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2:
                return "Paddle 3";
            case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2:
                return "Paddle 4";
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
                return "Right Shoulder";
            case SDL_GAMEPAD_BUTTON_RIGHT_STICK:
                return "Right Stick Button";
            case SDL_GAMEPAD_BUTTON_START:
                return "Start Button";
            case SDL_GAMEPAD_BUTTON_TOUCHPAD:
                return "Touchpad";
            default:
                return "Button " + std::to_string(button);
        }
    }

    std::string sdlControllerAxisToString(std::int32_t axis)
    {
        switch (axis)
        {
            case SDL_GAMEPAD_AXIS_LEFTX:
                return "Left Stick X";
            case SDL_GAMEPAD_AXIS_LEFTY:
                return "Left Stick Y";
            case SDL_GAMEPAD_AXIS_RIGHTX:
                return "Right Stick X";
            case SDL_GAMEPAD_AXIS_RIGHTY:
                return "Right Stick Y";
            case SDL_GAMEPAD_AXIS_LEFT_TRIGGER:
                return "Left Trigger";
            case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER:
                return "Right Trigger";
            default:
                return "Axis " + std::to_string(axis);
        }
    }

    MyGUI::MouseButton sdlMouseButtonToMyGui(Uint8 button)
    {
        // The right button is the second button, according to MyGUI
        if (button == SDL_BUTTON_RIGHT)
            button = SDL_BUTTON_MIDDLE;
        else if (button == SDL_BUTTON_MIDDLE)
            button = SDL_BUTTON_RIGHT;

        // MyGUI's buttons are 0 indexed
        return MyGUI::MouseButton::Enum(button - 1);
    }

    Uint8 myGuiMouseButtonToSdl(MyGUI::MouseButton button)
    {
        auto value = static_cast<Uint8>(button.getValue() + 1);
        if (value == SDL_BUTTON_RIGHT)
            value = SDL_BUTTON_MIDDLE;
        else if (value == SDL_BUTTON_MIDDLE)
            value = SDL_BUTTON_RIGHT;
        return value;
    }

    namespace
    {
        std::map<SDL_Keycode, MyGUI::KeyCode> initKeyMap()
        {
            std::map<SDL_Keycode, MyGUI::KeyCode> keyMap;
            keyMap[SDLK_UNKNOWN] = MyGUI::KeyCode::None;
            keyMap[SDLK_ESCAPE] = MyGUI::KeyCode::Escape;
            keyMap[SDLK_1] = MyGUI::KeyCode::One;
            keyMap[SDLK_2] = MyGUI::KeyCode::Two;
            keyMap[SDLK_3] = MyGUI::KeyCode::Three;
            keyMap[SDLK_4] = MyGUI::KeyCode::Four;
            keyMap[SDLK_5] = MyGUI::KeyCode::Five;
            keyMap[SDLK_6] = MyGUI::KeyCode::Six;
            keyMap[SDLK_7] = MyGUI::KeyCode::Seven;
            keyMap[SDLK_8] = MyGUI::KeyCode::Eight;
            keyMap[SDLK_9] = MyGUI::KeyCode::Nine;
            keyMap[SDLK_0] = MyGUI::KeyCode::Zero;
            keyMap[SDLK_MINUS] = MyGUI::KeyCode::Minus;
            keyMap[SDLK_EQUALS] = MyGUI::KeyCode::Equals;
            keyMap[SDLK_BACKSPACE] = MyGUI::KeyCode::Backspace;
            keyMap[SDLK_TAB] = MyGUI::KeyCode::Tab;
            keyMap[SDLK_Q] = MyGUI::KeyCode::Q;
            keyMap[SDLK_W] = MyGUI::KeyCode::W;
            keyMap[SDLK_E] = MyGUI::KeyCode::E;
            keyMap[SDLK_R] = MyGUI::KeyCode::R;
            keyMap[SDLK_T] = MyGUI::KeyCode::T;
            keyMap[SDLK_Y] = MyGUI::KeyCode::Y;
            keyMap[SDLK_U] = MyGUI::KeyCode::U;
            keyMap[SDLK_I] = MyGUI::KeyCode::I;
            keyMap[SDLK_O] = MyGUI::KeyCode::O;
            keyMap[SDLK_P] = MyGUI::KeyCode::P;
            keyMap[SDLK_RETURN] = MyGUI::KeyCode::Return;
            keyMap[SDLK_A] = MyGUI::KeyCode::A;
            keyMap[SDLK_S] = MyGUI::KeyCode::S;
            keyMap[SDLK_D] = MyGUI::KeyCode::D;
            keyMap[SDLK_F] = MyGUI::KeyCode::F;
            keyMap[SDLK_G] = MyGUI::KeyCode::G;
            keyMap[SDLK_H] = MyGUI::KeyCode::H;
            keyMap[SDLK_J] = MyGUI::KeyCode::J;
            keyMap[SDLK_K] = MyGUI::KeyCode::K;
            keyMap[SDLK_L] = MyGUI::KeyCode::L;
            keyMap[SDLK_SEMICOLON] = MyGUI::KeyCode::Semicolon;
            keyMap[SDLK_APOSTROPHE] = MyGUI::KeyCode::Apostrophe;
            keyMap[SDLK_GRAVE] = MyGUI::KeyCode::Grave;
            keyMap[SDLK_LSHIFT] = MyGUI::KeyCode::LeftShift;
            keyMap[SDLK_BACKSLASH] = MyGUI::KeyCode::Backslash;
            keyMap[SDLK_Z] = MyGUI::KeyCode::Z;
            keyMap[SDLK_X] = MyGUI::KeyCode::X;
            keyMap[SDLK_C] = MyGUI::KeyCode::C;
            keyMap[SDLK_V] = MyGUI::KeyCode::V;
            keyMap[SDLK_B] = MyGUI::KeyCode::B;
            keyMap[SDLK_N] = MyGUI::KeyCode::N;
            keyMap[SDLK_M] = MyGUI::KeyCode::M;
            keyMap[SDLK_COMMA] = MyGUI::KeyCode::Comma;
            keyMap[SDLK_PERIOD] = MyGUI::KeyCode::Period;
            keyMap[SDLK_SLASH] = MyGUI::KeyCode::Slash;
            keyMap[SDLK_RSHIFT] = MyGUI::KeyCode::RightShift;
            keyMap[SDLK_KP_MULTIPLY] = MyGUI::KeyCode::Multiply;
            keyMap[SDLK_LALT] = MyGUI::KeyCode::LeftAlt;
            keyMap[SDLK_SPACE] = MyGUI::KeyCode::Space;
            keyMap[SDLK_CAPSLOCK] = MyGUI::KeyCode::Capital;
            keyMap[SDLK_F1] = MyGUI::KeyCode::F1;
            keyMap[SDLK_F2] = MyGUI::KeyCode::F2;
            keyMap[SDLK_F3] = MyGUI::KeyCode::F3;
            keyMap[SDLK_F4] = MyGUI::KeyCode::F4;
            keyMap[SDLK_F5] = MyGUI::KeyCode::F5;
            keyMap[SDLK_F6] = MyGUI::KeyCode::F6;
            keyMap[SDLK_F7] = MyGUI::KeyCode::F7;
            keyMap[SDLK_F8] = MyGUI::KeyCode::F8;
            keyMap[SDLK_F9] = MyGUI::KeyCode::F9;
            keyMap[SDLK_F10] = MyGUI::KeyCode::F10;
            keyMap[SDLK_NUMLOCKCLEAR] = MyGUI::KeyCode::NumLock;
            keyMap[SDLK_SCROLLLOCK] = MyGUI::KeyCode::ScrollLock;
            keyMap[SDLK_KP_7] = MyGUI::KeyCode::Numpad7;
            keyMap[SDLK_KP_8] = MyGUI::KeyCode::Numpad8;
            keyMap[SDLK_KP_9] = MyGUI::KeyCode::Numpad9;
            keyMap[SDLK_KP_MINUS] = MyGUI::KeyCode::Subtract;
            keyMap[SDLK_KP_4] = MyGUI::KeyCode::Numpad4;
            keyMap[SDLK_KP_5] = MyGUI::KeyCode::Numpad5;
            keyMap[SDLK_KP_6] = MyGUI::KeyCode::Numpad6;
            keyMap[SDLK_KP_PLUS] = MyGUI::KeyCode::Add;
            keyMap[SDLK_KP_1] = MyGUI::KeyCode::Numpad1;
            keyMap[SDLK_KP_2] = MyGUI::KeyCode::Numpad2;
            keyMap[SDLK_KP_3] = MyGUI::KeyCode::Numpad3;
            keyMap[SDLK_KP_0] = MyGUI::KeyCode::Numpad0;
            keyMap[SDLK_KP_PERIOD] = MyGUI::KeyCode::Decimal;
            keyMap[SDLK_F11] = MyGUI::KeyCode::F11;
            keyMap[SDLK_F12] = MyGUI::KeyCode::F12;
            keyMap[SDLK_F13] = MyGUI::KeyCode::F13;
            keyMap[SDLK_F14] = MyGUI::KeyCode::F14;
            keyMap[SDLK_F15] = MyGUI::KeyCode::F15;
            keyMap[SDLK_KP_EQUALS] = MyGUI::KeyCode::NumpadEquals;
            keyMap[SDLK_COLON] = MyGUI::KeyCode::Colon;
            keyMap[SDLK_KP_ENTER] = MyGUI::KeyCode::NumpadEnter;
            keyMap[SDLK_KP_DIVIDE] = MyGUI::KeyCode::Divide;
            keyMap[SDLK_SYSREQ] = MyGUI::KeyCode::SysRq;
            keyMap[SDLK_RALT] = MyGUI::KeyCode::RightAlt;
            keyMap[SDLK_HOME] = MyGUI::KeyCode::Home;
            keyMap[SDLK_UP] = MyGUI::KeyCode::ArrowUp;
            keyMap[SDLK_PAGEUP] = MyGUI::KeyCode::PageUp;
            keyMap[SDLK_LEFT] = MyGUI::KeyCode::ArrowLeft;
            keyMap[SDLK_RIGHT] = MyGUI::KeyCode::ArrowRight;
            keyMap[SDLK_END] = MyGUI::KeyCode::End;
            keyMap[SDLK_DOWN] = MyGUI::KeyCode::ArrowDown;
            keyMap[SDLK_PAGEDOWN] = MyGUI::KeyCode::PageDown;
            keyMap[SDLK_INSERT] = MyGUI::KeyCode::Insert;
            keyMap[SDLK_DELETE] = MyGUI::KeyCode::Delete;
            keyMap[SDLK_APPLICATION] = MyGUI::KeyCode::AppMenu;
            keyMap[SDLK_LGUI] = MyGUI::KeyCode::LeftWindows;
            keyMap[SDLK_RGUI] = MyGUI::KeyCode::RightWindows;
            keyMap[SDLK_LCTRL] = MyGUI::KeyCode::LeftControl;
            keyMap[SDLK_RCTRL] = MyGUI::KeyCode::RightControl;
            return keyMap;
        }

        std::map<MyGUI::KeyCode, SDL_Keycode> reverseKeyMap(const std::map<SDL_Keycode, MyGUI::KeyCode>& map)
        {
            std::map<MyGUI::KeyCode, SDL_Keycode> result;
            for (auto& [sdl, mygui] : map)
                result[mygui] = sdl;
            return result;
        }
    }

    MyGUI::KeyCode sdlKeyToMyGUI(SDL_Keycode code)
    {
        static std::map<SDL_Keycode, MyGUI::KeyCode> keyMap = initKeyMap();

        MyGUI::KeyCode kc = MyGUI::KeyCode::None;
        auto foundKey = keyMap.find(code);
        if (foundKey != keyMap.end())
            kc = foundKey->second;

        return kc;
    }

    namespace
    {
        /// Whether `key` is the Unicode code point of its character: SDL marks every other key code with one of the two
        /// bits.
        bool isCodePoint(SDL_Keycode key)
        {
            return (key & (SDLK_SCANCODE_MASK | SDLK_EXTENDED_MASK)) == 0;
        }
    }

    bool typesText(SDL_Keycode key, SDL_Keymod mod)
    {
        switch (key)
        {
            case SDLK_KP_0:
            case SDLK_KP_1:
            case SDLK_KP_2:
            case SDLK_KP_3:
            case SDLK_KP_4:
            case SDLK_KP_5:
            case SDLK_KP_6:
            case SDLK_KP_7:
            case SDLK_KP_8:
            case SDLK_KP_9:
            case SDLK_KP_PERIOD:
                return (mod & SDL_KMOD_NUM) != 0;
            case SDLK_KP_DIVIDE:
            case SDLK_KP_MULTIPLY:
            case SDLK_KP_MINUS:
            case SDLK_KP_PLUS:
            case SDLK_KP_EQUALS:
                return true;
            default:
                break;
        }
        if (!isCodePoint(key))
            return false;

        const bool isControlCharacter = key < 0x20 || (key >= 0x7f && key < 0xa0);
        return !isControlCharacter;
    }

    std::string keySymbol(SDL_Keycode key)
    {
        if (key == SDLK_UNKNOWN || !isCodePoint(key))
            return {};

        // The most bytes a code point takes in UTF-8.
        std::array<char, 4> bytes{};
        const char* const end = SDL_UCS4ToUTF8(key, bytes.data());
        return std::string(bytes.data(), static_cast<std::size_t>(end - bytes.data()));
    }

    SDL_Keycode myGuiKeyToSdl(MyGUI::KeyCode button)
    {
        static auto keyMap = reverseKeyMap(initKeyMap());

        SDL_Keycode kc = 0;
        auto foundKey = keyMap.find(button);
        if (foundKey != keyMap.end())
            kc = foundKey->second;

        return kc;
    }
}
