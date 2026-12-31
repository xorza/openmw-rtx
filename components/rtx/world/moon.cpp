#include "moon.hpp"

#include <algorithm>
#include <cmath>

#include <glm/ext/quaternion_float.hpp>
#include <glm/ext/quaternion_trigonometric.hpp>
#include <glm/ext/scalar_constants.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>

#include <components/common/math/math.hpp>
#include <components/rtx/shaders/colour.h>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>

#include "skylight.hpp"

namespace Rtx {
namespace {
/// This moon's colour, on a scale where the shipped Masser's luminance is one, so that
/// `Shaders::MOON_ALBEDO` is the albedo of exactly one moon. Normalised on the shipped portrait
/// and not the one that opened, because a replacement that hides a moon paints it black or clear,
/// and a ratio to its nought is no light.
glm::vec3 tintOf(const MoonFaces& faces, Sky::Moon moon) {
    static const float masser = glm::dot(sShippedMasserFace, Shaders::LUMINANCE_WEIGHTS);
    return faces.of(moon).mMean / masser;
}

/// What a full moon of `angularRadius` delivers to a surface facing it, before its own tint:
/// a disc of geometric albedo `p` and half-angle `t` under irradiance `E` delivers
/// `E * p * sin(t)^2`. Taken from the angle rather than from the `Size` setting behind it.
float deliveredBy(float angularRadius) {
    const float sine = std::sin(angularRadius);

    return Shaders::DAYLIGHT * Shaders::MOON_ALBEDO * sine * sine;
}

/// The angle between the sun and the eye as the moon sees them, from nought at full to pi at new,
/// out of the phase's angle round the whole month. Which limb keeps the light is the side the sun
/// is on (`litFrom`). The fold is a subtraction and not a trip through a cosine, which would round
/// the continuous phase and leave a full moon a hair off nought; wrapped first, so a whole turn
/// stands where it lands.
float foldedPhase(const float phaseAngle) {
    const float wrapped = std::fmod(phaseAngle, 2.0f * glm::pi<float>());

    return wrapped <= glm::pi<float>() ? wrapped : 2.0f * glm::pi<float>() - wrapped;
}

/// How much light a moon at `phaseAngle` sends, against a full one: the measured law, not the
/// geometry, which is off by a factor of five because the surface shadows itself everywhere but at
/// opposition. Allen's fit, `dm = 0.026|a| + 4e-9 a^4` in degrees, puts a half moon at 0.09.
float phaseLaw(float phaseAngle) {
    const float degrees = glm::degrees(foldedPhase(phaseAngle));
    const float dim = 0.026f * degrees + 4.0e-9f * degrees * degrees * degrees * degrees;

    return std::pow(10.0f, -0.4f * dim);
}

/// Which way the light falls on `placement`'s face, in the face's own frame, under a sun
/// toward `towardSun`: tilted out of the eye by the folded phase, and turned about it until
/// the lit limb points at the sun, waxing or waning. A sun along the moon's own line has no
/// side to point at, and the limb stays on `mRight`.
glm::vec3 litFrom(const MoonPlacement& placement, const glm::vec3& towardSun) {
    const glm::vec2 toward(glm::dot(towardSun, placement.mRight), glm::dot(towardSun, placement.mUp));
    const float length = glm::length(toward);
    const glm::vec2 turn = length > 0.0f ? toward / length : glm::vec2(1.0f, 0.0f);
    const float phase = foldedPhase(placement.mPhaseAngle);
    const float lean = std::sin(phase);

    return glm::vec3(lean * turn.x, lean * turn.y, std::cos(phase));
}

/// McEwen's weight of lunar-Lambert against Lambert at `phaseAngle`: his own cubic, in the
/// folded phase in degrees, held between nought and one.
float lunarShare(float phaseAngle) {
    const float phase = glm::degrees(foldedPhase(phaseAngle));

    return std::clamp(1.0f - 0.019f * phase + 0.000242f * phase * phase - 1.46e-6f * phase * phase * phase, 0.0f, 1.0f);
}
} // namespace

Shaders::MoonDisc describeMoon(const MoonPlacement& placement, const glm::vec3& towardSun) {
    return Shaders::MoonDisc{
        .mSource = Shaders::skySource(placement.mDirection, placement.getPaintedIrradiance(), placement.mAngularRadius),
        .mRight = placement.mRight,
        .mUp = placement.mUp,
        .mColour = placement.mColour,
        .mLitFrom = litFrom(placement, towardSun),
        .mLunar = lunarShare(placement.mPhaseAngle),
        .mAlpha = placement.mAlpha,
        .mThroughAir = placement.mThroughAir,
        .mPaint = placement.mPaint,
        .mFace = placement.mFace == sNoRow ? Shaders::NO_TEXTURE : placement.mFace.at(),
    };
}

float moonAngularRadius(float size) {
    if (!(size > 0.0f) || !std::isfinite(size)) {
        return 0.0f;
    }

    const float halfWidth = 0.5f * 450.0f * size / 115.0f;
    return std::atan(halfWidth / 1000.0f);
}

MoonPlacement placeMoon(
    const MoonFaces& faces,
    Sky::Moon moon,
    float alongArcDegrees,
    float axisOffsetDegrees,
    float phaseEighths,
    float alpha
) {
    const float angularRadius = faces.of(moon).mRadius;

    // `Sky::Moon::setState`'s own two rotations (`apps/openmw/mwrender/skyutil.cpp`): the arc
    // tips the moon up from the horizon about +X, and the axis offset swings that whole arc
    // about the zenith so the two moons rise in different places and their paths cross.
    const float alongArc = glm::radians(alongArcDegrees);
    const float aboutZenith = glm::radians(axisOffsetDegrees);

    const glm::quat arc = glm::angleAxis(alongArc, glm::vec3(1.0f, 0.0f, 0.0f));
    const glm::quat swing = glm::angleAxis(aboutZenith, glm::vec3(0.0f, 0.0f, 1.0f));

    // The face's own attitude, not a billboard's: the game's quad starts facing down, so the quarter
    // turn leaves the portrait upright against the moon's arc rather than the horizon.
    const glm::quat attitude = swing * glm::angleAxis(alongArc - 0.5f * glm::pi<float>(), glm::vec3(1.0f, 0.0f, 0.0f));

    MoonPlacement placement{
        .mDirection = swing * arc * glm::vec3(0.0f, 1.0f, 0.0f),
        .mRight = attitude * glm::vec3(1.0f, 0.0f, 0.0f),
        .mUp = attitude * glm::vec3(0.0f, 1.0f, 0.0f),
        .mAngularRadius = angularRadius,

        // Eight painted phases are eight steps of a half turn each way from full, so the count is
        // the angle, and the sign of its sine is the limb the light is on.
        .mPhaseAngle = phaseEighths * 0.25f * glm::pi<float>(),

        // Nought until it is on its arc, which the engine states by leaving the angle there until a
        // moon rises and after it sets; nothing else says a moon that is down is not on the horizon.
        // Nought too for a moon of no size.
        .mAlpha = alongArcDegrees > 0.0f && angularRadius > 0.0f ? alpha : 0.0f,
        .mFace = faces.of(moon).mSlot,

        // The file's own mean, unscaled: `Shaders::MOON_RADIANCE` multiplies this where no portrait is
        // loaded and the portrait where one is, so the level lives in one place.
        .mColour = faces.of(moon).mMean,
    };

    Common::normalizeInPlace(placement.mDirection);
    Common::normalizeInPlace(placement.mRight);
    Common::normalizeInPlace(placement.mUp);

    // The air, over what it shows and what it sends alike, read off the direction and not the arc:
    // the slant path is measured on an elevation, and the two agree only because this arc runs
    // through the zenith.
    placement.mThroughAir = airTransmittance(placement.mDirection.z);

    const glm::vec3 lit
        = tintOf(faces, moon) * (deliveredBy(angularRadius) * phaseLaw(placement.mPhaseAngle) * placement.mAlpha);
    placement.mIrradiance = lit * placement.mThroughAir;

    return placement;
}
} // namespace Rtx
