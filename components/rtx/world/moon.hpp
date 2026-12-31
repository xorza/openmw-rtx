#pragma once

#include <array>
#include <cstddef>
#include <string_view>
#include <utility>

#include <glm/vec3.hpp>

#include <components/common/containers/rowindex.hpp>
#include <components/rtx/base/index.hpp>
#include <components/rtx/shaders/sky.h>
#include <components/sky/moon.hpp>
#include <components/sky/moonstate.hpp>

namespace Rtx {
/// Where a moon stands, how big it is, and how much of it the sun has — a disc rather than a
/// body, found by a ray that reaches nothing: a direction, an angular size, and the two axes
/// its face is painted along.
struct MoonPlacement {
    /// Unit vector toward the moon.
    glm::vec3 mDirection;

    /// The face's own axes, unit and perpendicular to `mDirection` and to each other: `mRight`
    /// runs along the portrait's `u` and `mUp` against its `v`. A moon is not a billboard: the
    /// portrait turns against the horizon as the moon crosses, as `Moon::setState` builds it.
    glm::vec3 mRight;
    glm::vec3 mUp;

    /// Half the angle the disc subtends, in radians.
    float mAngularRadius = 0.0f;

    /// How far round its cycle the moon is, in radians: zero is full and pi is new. The lit
    /// share of the face is `(1 + cos) / 2`, and the sign of the sine says which limb keeps it.
    float mPhaseAngle = 0.0f;

    /// What the game fades the moon out by near the horizon and around the ends of its arc, from
    /// zero to one. Zero is a moon that is not there to be drawn.
    float mAlpha = 0.0f;

    /// The painted face in the scene's texture table, or `sNoRow` for none.
    TextureIndex mFace = sNoRow;

    /// What this moon delivers to a surface facing it, linear, before `mPaint`: what lights anything
    /// is `getPaintedIrradiance`. Zero exactly where the fade is, the one test a shader makes before
    /// it spends a shadow ray.
    glm::vec3 mIrradiance{};

    /// What the air leaves of it, per channel: `Rtx::airTransmittance` at its own elevation, which
    /// lets a moon rise where the engine draws none under `Moons_<name>_Fade_End_Angle`. The light is
    /// dimmed by it too, on the host.
    glm::vec3 mThroughAir{ 1.0f, 1.0f, 1.0f };

    /// The mean opaque texel of this moon's portrait, linear and unscaled — what the disc falls
    /// back to where no portrait is loaded. `Shaders::MOON_RADIANCE` takes either moon to
    /// radiance, so the two keep their relationship.
    glm::vec3 mColour{};

    /// What a script painted the face, linear: `Moons_Script_Color` while the game says Secunda is
    /// red, and white otherwise. Over the face and over what the moon delivers alike, because a moon
    /// drawn red lights red (the rasterizer's `moonBlend` paints the disc alone).
    glm::vec3 mPaint{ 1.0f, 1.0f, 1.0f };

    /// What the moon lights anything with: `mIrradiance` under `mPaint`. The one spelling, so
    /// the ground and the cloud deck are lit by the same moon.
    glm::vec3 getPaintedIrradiance() const { return mIrradiance * mPaint; }
};

/// The mean opaque texel of `tx_masser_full.dds` and `tx_secunda_full.dds`, linear
/// (`MeanTexel::opaque`): what a moon whose face does not open is lit as; a face that opens is
/// measured instead, so a replaced portrait lights as it is painted. Masser's luminance is the level
/// both moons' light is measured on, whichever portraits opened.
inline const glm::vec3 sShippedMasserFace(0.03282f, 0.00981f, 0.01213f);
inline const glm::vec3 sShippedSecundaFace(0.04356f, 0.03686f, 0.02912f);

/// One painted face, in a scene's texture table, held through the list `addMoonFaces` fills rather
/// than named by a material (the disc is drawn by a ray that reached nothing, and a slot nothing
/// holds is freed), with how wide it is drawn and what it averages, fixed for the run.
struct MoonFace {
    TextureIndex mSlot = sNoRow;

    /// `moonAngularRadius` of the moon's `Moons_<name>_Size`, in radians.
    float mRadius = 0.0f;

    /// The face's mean opaque texel, linear: the moon's colour, and the ratio between the two
    /// that tells them apart at a glance.
    glm::vec3 mMean;
};

/// Both moons' faces, indexed by `Sky::Moon`.
struct MoonFaces {
    std::array<MoonFace, Sky::sMoonCount> mFaces{ MoonFace{ .mMean = sShippedMasserFace },
        MoonFace{ .mMean = sShippedSecundaFace } };

    const MoonFace& of(Sky::Moon moon) const { return mFaces[indexOf(moon)]; }

    MoonFace& of(Sky::Moon moon) { return mFaces[indexOf(moon)]; }
};

/// Each moon's `Moons_<name>_Size`, as the configuration states it, which the host passes in,
/// indexed by `Sky::Moon`.
using MoonSizes = std::array<float, Sky::sMoonCount>;

/// A moon placed from angles `MWWorld::MoonModel` worked out. What a moon *is* once those
/// angles are known — where its face points, how wide it is, which way its terminator falls —
/// is one answer and lives here.
///
/// @param faces which portrait the moon wears and how wide it is. A moon of no width is not
///        drawn.
/// @param alongArc degrees travelled from the horizon it rose at, zero to 180.
/// @param axisOffset degrees the whole arc is swung about the zenith.
/// @param phaseEighths how far round its cycle the moon is, in eighths from full —
///        `Sky::MoonState::mPhaseEighths`, continuous, so the terminator never steps.
/// @param alpha the daylight fade, with the weather's `Glare_View` on it —
///        `Sky::MoonState::mDaylightFade`. Whether the moon is up at all is `alongArc`.
MoonPlacement placeMoon(
    const MoonFaces& faces,
    Sky::Moon moon,
    float alongArc,
    float axisOffset,
    float phaseEighths,
    float alpha
);

/// A placement as the shader takes it — one conversion, so a moon read off the weather system
/// and one worked out from a date reach the shader the same way. What the phase and the sun
/// make of the face's shading is worked out here, once for the frame.
///
/// @param towardSun unit, toward the frame's sun, which the lit limb is turned toward — below
///        the horizon as well, where a moon still shows which side the sun is on.
Shaders::MoonDisc describeMoon(const MoonPlacement& placement, const glm::vec3& towardSun);

/// The angular radius of a moon of `Moons_<name>_Size` `size`, in radians, as the renderer the game
/// already has draws it: the size is scaled by 450/115 onto a quad of half-extent 0.5 a thousand
/// units off (`apps/openmw/mwrender/sky.cpp`, `skyutil.cpp`), so the disc is `atan(45 * size / 23000)`.
/// Nought for a size that is not a finite number above nought.
float moonAngularRadius(float size);
} // namespace Rtx
