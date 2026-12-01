#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_TURNS_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_TURNS_GLSL

#include "scene.h"

/// What `a * b` lost in rounding to `product`, exactly: Dekker's product, each factor split at twelve bits.
float productError(float a, float b, float product)
{
    const float splitA = 4097.0 * a;
    const float highA = splitA - (splitA - a);
    const float lowA = a - highA;
    const float splitB = 4097.0 * b;
    const float highB = splitB - (splitB - b);
    const float lowB = b - highB;
    return ((highA * highB - product) + highA * lowB + lowA * highB) + lowA * lowB;
}

/// How far into its turn something that turns `rate` times a second is, `seconds` after nought: the
/// fraction of `rate * seconds`, from nought up to one.
///
/// **Exact to a float's last place however long the clock has run.** The clock arrives as two floats whose
/// sum is the host's double, `Rtx::splitSeconds`. The product of the larger half is its rounded value plus
/// an error `productError` recovers exactly, and the fraction of a float is exact, so the only rounding
/// left is on numbers under one.
float turnsAt(float rate, vec2 seconds)
{
    const float whole = rate * seconds.x;
    const float lost = productError(rate, seconds.x, whole);
    return fract(fract(whole) + lost + rate * seconds.y);
}

/// `(cos, sin)` of `turns` whole turns, for `turns` from nought up to one.
///
/// **The quarter turns are exact and only the rest goes to `sin` and `cos`**, which Vulkan bounds only
/// inside `[-PI, PI]`, and `TAU` times a phase in `[0, 1)` reaches `2 PI`.
vec2 phasorAt(float turns)
{
    const float quarters = round(4.0 * turns);
    const float angle = TAU * (turns - 0.25 * quarters);
    const vec2 near = vec2(cos(angle), sin(angle));

    const uint power = uint(quarters) & 3u;
    const vec2 turned = (power & 1u) != 0u ? vec2(-near.y, near.x) : near;
    return (power & 2u) != 0u ? -turned : turned;
}

#endif
