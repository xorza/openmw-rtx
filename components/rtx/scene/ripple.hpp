#pragma once

#include <glm/vec2.hpp>

namespace Rtx {
/// One thing that disturbed the water this frame, on the water's plane: where in the world, in its
/// doubles, since the field it is pressed into is laid over the world and not over the scene's space
/// (`SceneOrigin`); and how wide a ring it presses, in units. What `apps/openmw/mwrender/rtx/rippleemitters.cpp`
/// decides for a wading actor or a strike, and what the backend presses into its ripple field.
struct RippleImpulse {
    glm::dvec2 mAt;

    /// The ring's radius, in world units. No default, because the game states the size a
    /// footfall presses (`MWRender::sRippleSize`) and this core must not restate it.
    float mSize = 0.0f;
};
} // namespace Rtx
