#include <array>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_joystick.h>
#include <SDL3/SDL_keycode.h>

#include <components/sdlutil/sdlmappings.hpp>

namespace SDLUtil
{
    namespace
    {
        /// **A key types text where it puts a character in a field, and NumLock decides the keypad's digits**: with it
        /// on, keypad 8 types "8" and a field takes it, so it turns no look action, which a menu took as the wheel and
        /// moved a slider with (upstream #8552); with it off, keypad 8 is the arrow up and types nothing. The keypad's
        /// operators type with NumLock either way, its Enter never; a letter types, a function key and an arrow do
        /// not, and a character of any other alphabet types. A control character does not, nor a key SDL gives a
        /// code of its own.
        TEST(SDLUtilMappingsTest, aKeyTypesTextWhereItPutsACharacterInAField)
        {
            struct Case
            {
                std::string_view mName;
                SDL_Keycode mKey;
                SDL_Keymod mMod;
                bool mTypes;
            };
            constexpr std::array cases{
                Case{ "keypad 8, NumLock on", SDLK_KP_8, SDL_KMOD_NUM, true },
                Case{ "keypad 8, NumLock off", SDLK_KP_8, SDL_KMOD_NONE, false },
                Case{ "keypad 2, NumLock and shift", SDLK_KP_2, SDL_KMOD_NUM | SDL_KMOD_SHIFT, true },
                Case{ "keypad point, NumLock on", SDLK_KP_PERIOD, SDL_KMOD_NUM, true },
                Case{ "keypad point, NumLock off", SDLK_KP_PERIOD, SDL_KMOD_NONE, false },
                Case{ "keypad minus, NumLock off", SDLK_KP_MINUS, SDL_KMOD_NONE, true },
                Case{ "keypad plus, NumLock on", SDLK_KP_PLUS, SDL_KMOD_NUM, true },
                Case{ "keypad Enter, NumLock on", SDLK_KP_ENTER, SDL_KMOD_NUM, false },
                Case{ "8", SDLK_8, SDL_KMOD_NONE, true },
                Case{ "a", SDLK_A, SDL_KMOD_NONE, true },
                Case{ "F1", SDLK_F1, SDL_KMOD_NUM, false },
                Case{ "arrow up", SDLK_UP, SDL_KMOD_NUM, false },
                Case{ "last ASCII character", 0x7e, SDL_KMOD_NONE, true },
                Case{ "first Latin-1 character", 0xa0, SDL_KMOD_NONE, true },
                Case{ "e acute", 0xe9, SDL_KMOD_NONE, true },
                Case{ "last Latin-1 character", 0xff, SDL_KMOD_NONE, true },
                Case{ "Cyrillic a", 0x430, SDL_KMOD_NONE, true },
                Case{ "unknown", SDLK_UNKNOWN, SDL_KMOD_NONE, false },
                Case{ "Return", SDLK_RETURN, SDL_KMOD_NONE, false },
                Case{ "Delete", SDLK_DELETE, SDL_KMOD_NONE, false },
                Case{ "last control character", 0x9f, SDL_KMOD_NONE, false },
                Case{ "left tab", SDLK_LEFT_TAB, SDL_KMOD_NONE, false },
                Case{ "compose", SDLK_MULTI_KEY_COMPOSE, SDL_KMOD_NONE, false },
            };
            for (const Case& expected : cases)
            {
                SCOPED_TRACE(expected.mName);
                EXPECT_EQ(typesText(expected.mKey, expected.mMod), expected.mTypes);
            }
        }

        using FaceButtons = std::array<std::string, 4>;

        FaceButtons faceButtonNames(SDL_Gamepad* gamepad)
        {
            return { sdlControllerButtonToString(gamepad, SDL_GAMEPAD_BUTTON_SOUTH),
                sdlControllerButtonToString(gamepad, SDL_GAMEPAD_BUTTON_EAST),
                sdlControllerButtonToString(gamepad, SDL_GAMEPAD_BUTTON_WEST),
                sdlControllerButtonToString(gamepad, SDL_GAMEPAD_BUTTON_NORTH) };
        }

        /// **A face button is named by what its pad prints on it**, and every other button by its place. Each pad is
        /// SDL's virtual one under the maker's identity.
        TEST(SDLUtilMappingsTest, aFaceButtonIsNamedByItsPadsLabel)
        {
            struct Pad
            {
                std::string_view mName;
                Uint16 mVendor;
                Uint16 mProduct;
                FaceButtons mNames;
            };
            const FaceButtons standard{ "A Button", "B Button", "X Button", "Y Button" };
            const std::array pads{
                Pad{ "Xbox 360", 0x045e, 0x028e, standard },
                Pad{ "Switch Pro", 0x057e, 0x2009, { "B Button", "A Button", "Y Button", "X Button" } },
                Pad{ "DualSense", 0x054c, 0x0ce6,
                    { "Cross Button", "Circle Button", "Square Button", "Triangle Button" } },
            };

            EXPECT_EQ(faceButtonNames(nullptr), standard);

            ASSERT_TRUE(SDL_InitSubSystem(SDL_INIT_GAMEPAD)) << SDL_GetError();
            for (const Pad& pad : pads)
            {
                SCOPED_TRACE(pad.mName);
                SDL_VirtualJoystickDesc description;
                SDL_INIT_INTERFACE(&description);
                description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
                description.vendor_id = pad.mVendor;
                description.product_id = pad.mProduct;
                description.naxes = SDL_GAMEPAD_AXIS_COUNT;
                description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
                const SDL_JoystickID id = SDL_AttachVirtualJoystick(&description);
                EXPECT_NE(id, 0) << SDL_GetError();
                SDL_Gamepad* const gamepad = SDL_OpenGamepad(id);
                EXPECT_NE(gamepad, nullptr) << SDL_GetError();
                EXPECT_EQ(faceButtonNames(gamepad), pad.mNames);
                EXPECT_EQ(sdlControllerButtonToString(gamepad, SDL_GAMEPAD_BUTTON_START), "Start Button");
                EXPECT_EQ(sdlControllerButtonToString(gamepad, SDL_GAMEPAD_BUTTON_MISC2), "Button 21");
                SDL_CloseGamepad(gamepad);
                SDL_DetachVirtualJoystick(id);
            }
            SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
        }
    }
}
