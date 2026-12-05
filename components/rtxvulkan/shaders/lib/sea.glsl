#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SEA_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_SEA_GLSL

// The sea's tiles and everything read out of them: the surface's normal, what a cone could not resolve of
// its slope, and the caustics its curvature focuses.
//
// **One height field, differentiated twice**: the normal is its gradient and the caustics its curvature, and
// if either sampled a field of its own the light would land where the surface is not. `WavePass` transforms
// all three out of one spectrum for that reason.

#extension GL_EXT_control_flow_attributes : require

#include "look.h"
#include "scene.h"
#include "shared/ripple.h"
#include "wave.h"
#include "bindings.glsl"
#include "hash.glsl"
#include "turns.glsl"

/// How much of something `wavelength` long a sampler `footprint` wide can still tell apart, from none of it to
/// all: a field finer than the sampler looking at it is not detail, it is noise dressed as detail.
///
/// **Only for a field with no mip chain to climb**, `rainSlope`'s rings: `waveLevel` and `fogFieldAt` make this
/// argument in the sampler by picking the level whose texels are as wide as the cone (`coneAt`).
float resolved(float wavelength, float footprint)
{
    return 1.0 - smoothstep(0.25 * wavelength, 0.75 * wavelength, footprint);
}

/// How far refraction deflects a ray, per unit of surface slope.
const float WATER_REFRACTION_BEND = 1.0 - 1.0 / WATER_IOR;

/// What the rain adds to the water it lands on, as a slope beside the wave field's.
///
/// **Rings from a lattice of impacts, the same trick the drops themselves use**: each cell of the water plane
/// holds one impact at a hashed place on its own phase, leaving a ring expanding at `RAIN_RING_SPEED` and
/// dying at `RAIN_RING_LIFE`; the slope points away from the impact.
///
/// **Beside the spectrum and not in it**: the caustic differentiates the swell a second time and an
/// eleven-centimetre ring carries none of that. What the cone could not resolve of a ring is lost slope like
/// any other and joins `WaterSurface::mLostSlope`, so rain on far water is a duller sheet, not a mirror.
///
/// @param lost receives the mean square slope the cone averaged away.
vec2 rainSlope(vec2 at, float footprint, out float lost)
{
    lost = 0.0;
    if (!(frame.mRainOnWater > 0.0))
        return vec2(0.0);

    const float detail = resolved(RAIN_RING_LENGTH, footprint);

    // Squared, because `detail` scales a slope and what `lost` accumulates is a mean square of one.
    const float dropped = 1.0 - detail * detail;
    const float wavenumber = TAU / RAIN_RING_LENGTH;

    // **In cells of the world's lattice**: `at` is in the scene's space, and the origin's part of a cell
    // puts it on the lattice the cells are keyed by.
    const vec2 inCells = at / RAIN_RING_CELL + frame.mRainRingPart;

    vec2 slope = vec2(0.0);
    const ivec2 base = ivec2(floor(inCells));
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
        {
            const ivec2 cell = base + ivec2(x, y);

            // Keyed on the cell alone, so an impact stays where it fell from one frame to the next.
            // `randomSeed` mixes the frame in and is exactly what this must not use.
            uint state = steppedKey(pixelKey(uvec2(cell) + frame.mRainRingCells));

            const vec2 jitter = vec2(randomNext(state), randomNext(state));
            const float offset = randomNext(state);

            // Where this impact is in its own life, which each cell keeps its own phase of so the
            // whole surface does not ring at once.
            const float age = fract(turnsAt(1.0 / RAIN_RING_LIFE, frame.mWaterTime) + offset) * RAIN_RING_LIFE;

            const vec2 away = (inCells - (vec2(cell) + jitter)) * RAIN_RING_CELL;
            const float distance = length(away);
            const float front = RAIN_RING_SPEED * age;
            if (distance > front || !(front > 0.0))
                continue;

            // Fading as it spreads — its energy over a circumference that grows — and as its life
            // runs out.
            const float faded = (1.0 - age / RAIN_RING_LIFE) * front / max(distance, 0.15 * front);
            const float steepness = RAIN_RING_STEEPNESS * frame.mRainOnWater * min(faded, 1.0);

            // A sinusoid of steepness `s` has mean square slope `s^2 / 2`, which is the argument the
            // sea's own chain makes for the swell and holds here unchanged.
            lost += dropped * 0.5 * steepness * steepness;
            if (!(detail > 0.0))
                continue;

            slope += away / max(distance, 1.0e-4) * (detail * steepness * cos(wavenumber * (distance - front)));
        }

    return slope;
}

/// A world position in the sea's own frame, which the wind's heading turns.
vec2 seaLocal(vec2 at)
{
    const vec2 heading = frame.mSeaHeading;

    return vec2(heading.x * at.x + heading.y * at.y, heading.x * at.y - heading.y * at.x);
}

/// A slope read in the sea's own frame, turned into the world's.
vec2 seaWorld(vec2 slope)
{
    const vec2 heading = frame.mSeaHeading;

    return vec2(heading.x * slope.x - heading.y * slope.y, heading.y * slope.x + heading.x * slope.y);
}

/// A curvature read in the sea's own frame, `(xx, yy, xy)`, turned into the world's: `R H Rᵀ` for
/// the turn `seaWorld` makes.
vec3 seaWorldHessian(vec3 hessian)
{
    const vec2 heading = frame.mSeaHeading;
    const float cc = heading.x * heading.x;
    const float ss = heading.y * heading.y;
    const float cs = heading.x * heading.y;
    const float twice = 2.0 * cs * hessian.z;

    return vec3(cc * hessian.x + ss * hessian.y - twice, ss * hessian.x + cc * hessian.y + twice,
        cs * (hessian.x - hessian.y) + (cc - ss) * hessian.z);
}

/// Where on a tile a place falls, as the world lays the tiles. Wrapped by the sampler, because a tile repeats.
vec2 waveCoordinate(uint cascade, vec2 at)
{
    return seaLocal(at) / frame.mWaveExtent[cascade] + frame.mWaveAnchor[cascade];
}

/// What share of the sea's whole curvature a tile still carries at this level of its chain.
///
/// **Read from a table rather than differenced out of the chain**: the fold `causticGain` is a mean against
/// must be an ensemble quantity, and a footprint's own mean square is largest where the curvature under it
/// is, making that estimate smallest on the pixels that need the largest divisor. `Rtx::waveCurvature`
/// states it over the amplitudes instead.
///
/// **The two levels' shares are blended where the sampler blends their values**: a stand-in for the variance
/// of the blend, which is not the blend of the variances, but adjacent levels are two boxes a factor of two
/// apart with strongly correlated transfers, so the two agree to a few per cent at worst and exactly at
/// either end.
float resolvedShare(uint cascade, float level)
{
    const float last = float(WAVE_LEVELS - 1u);
    const float held = clamp(level, 0.0, last);
    const uint below = uint(held);
    const uint above = min(below + 1u, WAVE_LEVELS - 1u);

    return mix(frame.mWaveResolved[cascade * WAVE_LEVELS + below],
        frame.mWaveResolved[cascade * WAVE_LEVELS + above], held - float(below));
}

/// Which level of a tile's chain a cone this wide can still tell apart.
///
/// **A mip level is the logarithm of a footprint**: a level is the mean of the four texels above it, so the
/// level whose texels are as wide as the cone carries the mean of what the cone covers. Never above the
/// finest level: a cone narrower than a texel has nothing further to be shown.
float waveLevel(uint cascade, float footprint)
{
    return max(log2(footprint) - frame.mWaveTexelLevel[cascade] + frame.mLevelBias, 0.0);
}

/// Where `at` lands on the ripple field, in its texture's coordinates, or nothing where the field is nought
/// wide: no sea stood one, or the picture is of a subject in no sea.
///
/// **World-anchored where the wave tiles repeat**: a wake stays where it was stamped as the eye walks past,
/// so the field's origin moves by whole texels. Past its edge the sampler would answer still water too;
/// saying so here spares the fetch, which is most of the sea.
bool rippleCoordinate(vec2 at, out vec2 uv)
{
    if (!(frame.mRippleExtent > 0.0))
        return false;

    uv = (at - frame.mRippleOrigin) / frame.mRippleExtent;
    return all(greaterThanEqual(uv, vec2(0.0))) && all(lessThan(uv, vec2(1.0)));
}

/// Which level of the ripple field's chain a cone this wide can still tell apart.
float rippleLevel(float footprint)
{
    return max(log2(footprint) - log2(RIPPLE_TEXEL) + frame.mLevelBias, 0.0);
}

/// What walked through the water: the ripple field's slope at `at`, and what the cone averaged
/// away of it — `WaterSurface::mLostSlope`'s share.
vec2 rippleSlope(vec2 at, float footprint, out float lost)
{
    lost = 0.0;

    vec2 uv;
    if (!rippleCoordinate(at, uv))
        return vec2(0.0);

    const vec3 field = textureLod(rippleSurface, uv, rippleLevel(footprint)).xyz;
    lost = max(field.z - dot(field.xy, field.xy), 0.0);

    return field.xy;
}

/// The same field's curvature, which a wake focuses light on the bed with the way a swell does.
vec3 rippleHessian(vec2 at, float footprint)
{
    vec2 uv;
    if (!rippleCoordinate(at, uv))
        return vec3(0.0);

    return textureLod(rippleCurvature, uv, rippleLevel(footprint)).xyz;
}

/// The water's surface where a ray met it: one read of each tile, and everything taken from it.
///
/// **The normal and what the cone could not resolve of it, out of one fetch a tile**: a derivative and a
/// moment of one height field, which must not be computed apart.
struct WaterSurface
{
    /// Unit, from the gradient of the height field.
    vec3 mNormal;

    /// Mean square slope the cone averaged away. **Not gone, rough.** A surface that lost its slope
    /// reflects like polished plastic; keeping the variance of what was dropped is what lets it come
    /// back as a widened specular lobe instead, which is LEAN mapping's argument in one dimension.
    float mLostSlope;
};

/// Reads the surface at a point.
///
/// **Both come out of one fetch**, which is what the moments were composed into that texture for: `E[f^2] -
/// E[f]^2` off one level of one chain is the variance that level averaged away, where a filter applied here
/// would be a second opinion about the same field.
WaterSurface waterSurfaceAt(vec2 at, float footprint)
{
    WaterSurface surface;
    surface.mLostSlope = 0.0;

    vec2 slope = vec2(0.0);

    // **The tiles add rather than one of them being chosen.** Each carries the whole spectrum at
    // half its variance, so the sum is one sea of the roughness asked for — and their widths are not
    // multiples of one another, so the sum repeats only at a distance no frame contains.
    [[unroll]] for (uint cascade = 0u; cascade < WAVE_CASCADES; ++cascade)
    {
        const vec2 uv = waveCoordinate(cascade, at);
        const float level = waveLevel(cascade, footprint);

        const vec3 field = textureLod(waveSurface[cascade], uv, level).xyz;

        slope += field.xy;

        // The floor is the chain's own rounding and nothing else: both means are half floats, and
        // the difference of two nearly equal ones can land a hair under nought.
        surface.mLostSlope += max(field.z - dot(field.xy, field.xy), 0.0);
    }

    // The tiles were read in the sea's frame and the rings are laid in the world's, so the one is
    // turned before the other joins it. The lost slope is a variance and turns with nothing.
    slope = seaWorld(slope);

    // What the rain adds on top, which is not part of the spectrum and must not be. Its lost share
    // joins the spectrum's, because a cone that cannot resolve a ring lost real slope either way.
    float rainLost;
    slope += rainSlope(at, footprint, rainLost);

    surface.mLostSlope += rainLost;

    // And what walked through it, for the same reason and in the same terms.
    float rippleLost;
    slope += rippleSlope(at, footprint, rippleLost);

    surface.mLostSlope += rippleLost;

    surface.mNormal = normalize(vec3(-slope, 1.0));
    return surface;
}

/// How much the sunlight reaching `depth` below the surface has been gathered, as a multiplier.
///
/// **Caustics are ray density**, and a change in density is the determinant of the Jacobian of the map from
/// where light met the surface to where it landed.
///
/// **One index of refraction and not three.** Water's runs 1.3326 to 1.3392 across the visible band (Cauchy),
/// so a real caustic has coloured edges; drawing them costs three determinants for a handful of pixels in a
/// hundred thousand that differ by more than one level. It would put prism edges on cusps if the surface got
/// steep enough for the determinant to approach zero, and goes in then.
///
/// @param at **where the light met the surface, and not where it landed.** The Jacobian belongs there, and
///        the caller has it already from the refracted path it charged for absorption. Read at the landing
///        point, the pattern cannot slide as the depth grows and the sun's direction never enters it: a
///        moon drew the sun's caustics, and a bed at two metres and one at thirty drew the same ones.
/// @param depth how far below the surface the light then travelled, in world units.
float caustic(vec2 at, float depth, float footprint)
{
    // Three numbers rather than four, because a Hessian is symmetric: xx, yy, and the shared
    // off-diagonal.
    vec3 hessian = vec3(0.0);
    float resolved = 0.0;

    // **Three limits, and the largest wins.** The pixel's own cone; the blur two angles put on the pattern,
    // which grows with the depth; and the scale of the pattern itself, which grows as the *square root* of the
    // depth once the map has folded (Snyder and Dera's other half, a property of branching and not of blur),
    // which starts the change in the shallows where a linear term is still under one texel.
    const float blurred = depth * (WATER_CAUSTIC_SPREAD + WATER_REFRACTION_BEND * frame.mWaveSlope);
    const float branched = WATER_CAUSTIC_GRAIN * sqrt(depth / WATER_CAUSTIC_FOCUS);
    const float widened = max(footprint, max(blurred, branched));

    [[unroll]] for (uint cascade = 0u; cascade < WAVE_CASCADES; ++cascade)
    {
        const vec2 uv = waveCoordinate(cascade, at);
        const float level = waveLevel(cascade, widened);

        hessian += textureLod(waveCurvature[cascade], uv, level).xyz;
        resolved += resolvedShare(cascade, level);
    }

    // A wake's rings are a Hessian like any swell's, read at the same width, but laid in the world's frame:
    // the tiles' sum is turned into it first, as their slope is.
    hessian = seaWorldHessian(hessian) + rippleHessian(at, widened);

    // One determinant and not a ratio of two, because this surface is not displaced: the quad stays flat
    // and only its normal moves, so the patch of surface the light left is the patch of parameter space it
    // came from.

    // Rising with the depth to the fold and held there: `bend * rms curvature` reaches one at the
    // focus, which is where a lens is at its strongest and where one Jacobian stops describing what
    // is behind it. The fade below carries the depth from there on.
    const float toward = WATER_CAUSTIC_FOLD * min(depth / WATER_CAUSTIC_FOCUS, 1.0);
    const float bend = toward * inversesqrt(max(frame.mWaveCurvature, 1.0e-12));
    const float determinant
        = (1.0 - bend * hessian.x) * (1.0 - bend * hessian.y) - bend * bend * hessian.z * hessian.z;

    // **A reciprocal of something that fluctuates is worth more than the reciprocal of its mean**, and left
    // alone that is a bed lit brighter than the water over it lets through.
    //
    // **How far the map has folded at the level this pixel reads, which is not `toward`.** `bend` is sized
    // against the sea's whole curvature and the Hessian above is only what the cone resolved, so the fold is
    // `toward` scaled by the share still resolved; it goes to nought as the cone reaches the coarse levels,
    // where a surface averaged flat has no gain to remove.
    const float fold = toward * sqrt(resolved);
    const float gathered = 1.0 / (max(abs(determinant), 1.0 / WATER_CAUSTIC_MAX) * causticGain(fold));

    // **Snyder and Dera's law, and the whole of why deep water has none of this.** Past the focus a point on
    // the bed is reached by several patches of surface at once and this draws one, the rest averaging to the
    // mean, so the pattern fades as a power of the depth.
    //
    // **By the depth itself, where the sea was measured at its root.** Snyder and Dera's law is that the
    // amplitude of the fluctuation and its dominant frequency both fall as the inverse square root of the
    // depth, and that is what a measurement of the ocean says. One is twice that exponent, so the pattern is
    // gone by twenty metres where the water still has light in it — chosen for the look and not found in the
    // sea. Measured at two, six and twenty metres: 0.213, 0.064 and 0.014 of contrast, where a half leaves the
    // deep end four times bolder. **A quotient**, which a device rounds where it only bounds a `pow`.
    //
    // **Blending toward one rather than scaling is what keeps the light wherever the fade is set**, so the
    // exponent is free to be turned and the mean does not follow it.
    const float shown = WATER_CAUSTIC_STRENGTH / max(depth / WATER_CAUSTIC_FOCUS, 1.0);

    return 1.0 + (gathered - 1.0) * shown;
}

#endif
