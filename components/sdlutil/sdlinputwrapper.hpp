#pragma once

#include <cstdint>

#include <SDL3/SDL_events.h>

#include "events.hpp"

namespace SDLUtil
{
    class GraphicsListener;

    /// The pointer's motion in a window of `density` pixels a point: its place in the window's pixels, and its relative
    /// motion as SDL reports it, so that the mouse turns the camera as far at every density.
    MouseMotionEvent packagePointerMotion(const SDL_MouseMotionEvent& motion, float density);

    /// \brief A wrapper around SDL's event queue, mostly used for handling input-related events.
    class InputWrapper
    {
    public:
        /// @param graphics whoever draws into the window, told the moments that are its own
        InputWrapper(SDL_Window* window, GraphicsListener& graphics, bool grab);
        ~InputWrapper() = default;

        void setMouseEventCallback(MouseListener* listen) { mMouseListener = listen; }
        void setSensorEventCallback(SensorListener* listen) { mSensorListener = listen; }
        void setKeyboardEventCallback(KeyListener* listen) { mKeyboardListener = listen; }
        void setWindowEventCallback(WindowListener* listen) { mWindowListener = listen; }
        void setControllerEventCallback(ControllerListener* listen) { mConListener = listen; }

        void capture(bool windowEventsOnly);
        bool isModifierHeld(std::int32_t mod);
        bool isKeyDown(SDL_Scancode key);

        void setMouseVisible(bool visible);
        void setMouseRelative(bool relative);
        bool getMouseRelative() { return mMouseRelative; }
        void setGrabPointer(bool grab);

        /// Moves the pointer to a point in the window's pixels, the space the motion events report.
        void warpMouse(float x, float y);

        void updateMouseSettings();

    private:
        void handleWindowEvent(const SDL_Event& evt);
        void warpInWindow(float x, float y);

        bool _handleWarpMotion(const SDL_MouseMotionEvent& evt);
        void _wrapMousePointer(const SDL_MouseMotionEvent& evt);
        MouseMotionEvent _packageMouseMotion(const SDL_Event& evt);
        void _setWindowScale();

        SDL_Window* mSDLWindow;
        GraphicsListener& mGraphics;

        MouseListener* mMouseListener;
        SensorListener* mSensorListener;
        KeyListener* mKeyboardListener;
        WindowListener* mWindowListener;
        ControllerListener* mConListener;

        float mWarpX;
        float mWarpY;
        bool mWarpCompensate;
        bool mWrapPointer;

        /// Whether a warp moves the system's pointer, which wrapping it stands on. False on Wayland,
        /// where only a compositor with `wp_pointer_warp_v1` lets SDL move it and SDL does not say
        /// which one this is: elsewhere SDL moves its own idea of the pointer alone, and the next
        /// real motion is the way back from there, a turn of hundreds of pixels in one event.
        bool mWarpMovesPointer;

        bool mAllowGrab;
        bool mWantMouseVisible;
        bool mWantGrab;
        bool mWantRelative;
        bool mGrabPointer;
        bool mMouseRelative;

        bool mFirstMouseMove;

        Sint32 mMouseZ;
        double mPendingWheelY;

        bool mWindowHasFocus;
        bool mMouseInWindow;

        /// Whether the window showed when its flags were last read. From the flags at the start and
        /// not from the listener, which assumes a window shown: a window a headless run never shows
        /// stays one that shows nothing, whatever event reaches it.
        bool mWindowShown;

        float mPixelDensity;
    };

}
