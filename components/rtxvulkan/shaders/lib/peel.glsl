#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_PEEL_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_PEEL_GLSL

// The eye's walk through what it looks through: the layers it peels, the surface behind them, and the
// media in front of each, for the trace (`visibility.comp`) and the layers' stage (`panes.comp`).

#include "shared/traceconstants.h"
#include "camera.h"
#include "scene.h"
#include "visibility.h"

#include "bindings.glsl"
#include "census.glsl"
#include "counts.glsl"
#include "fog.glsl"
#include "frame.glsl"
#include "halfround.glsl"
#include "pixels.glsl"
#include "records.glsl"
#include "reproject.glsl"
#include "sky.glsl"
#include "stage.glsl"
#include "traversal.glsl"
#include "underwater.glsl"
#include "variants.glsl"

/// What the media in front of a point along the ray scattered in, and what they let through.
struct MediumAhead
{
    vec3 mScattered;
    vec3 mThrough;
};

/// The media in front of a point `air` along the eye's `ray`, which stands under the water for the first
/// `under` of it (`waterAlong`) and crosses `column` there: the column's light, and past the plane, where
/// the ray rose through it short of `water`, the air charged as a leg's is — the eye's own froxels hold no
/// air in front of a submerged eye (`fogAlong`).
MediumAhead mediumOverColumn(WorldRay ray, float under, float water, float air, WaterColumn column)
{
    const vec4 above = under < water
        ? fogAlongLeg(ray.mFrom + ray.mAlong * under, ray.mAlong, max(air - under, 0.0), under)
        : vec4(0.0, 0.0, 0.0, 1.0);
    return MediumAhead(column.mScattered + column.mTransmittance * above.xyz, column.mTransmittance * above.w);
}

/// **The medium in front of a point `air` along the eye's `ray`**, in its closed forms: the air, where the ray starts
/// above the water, or the column of water it crosses, as far as `water` (`waterAlong`), and the air past where it
/// rose through it. The column's beam is scaled by `shafts`, what the media stage's march found them make of the
/// eye's column (`storeStageShafts`), one where that stage did not run; and `marches` says whether the column is
/// one that stage marches. One composition for the whole path and for every layer peeled off it.
MediumAhead mediumAheadOf(uvec2 pixel, WorldRay ray, float air, float water, vec3 shafts, out bool marches)
{
    marches = false;
    if (!(waterOver(ray.mFrom) > 0.0))
    {
        const vec4 fog = fogAlong(pixel, ray, air);
        return MediumAhead(fog.xyz, vec3(fog.w));
    }

    const float under = waterAlong(ray.mFrom, ray.mAlong, water);
    const ColumnStart start = columnStartOf(ray.mFrom, ray.mAlong, under);
    marches = start.mMarches;
    return mediumOverColumn(ray, under, water, air, columnOf(start, shafts));
}

/// The see-through layers peeled off a pixel's rays, the arms' and then the world's, composited as they are
/// met: what they sent, what they let through, and what the medium in front of the last of them scattered.
///
/// **One stack for both eyes**, since the arms' layers are all met ahead of the world's and `over` is
/// associative: the world's path stands in the arms' stack as the rest of its own ray would. A stack an eye
/// held nineteen more values through every layer's resolve and rays, a tier of the stage's registers on both
/// AMD drivers.
struct PaneStack
{
    vec3 mRadiance;
    float mThrough;
    vec3 mScattered;

    /// What was drawn for the layers, `SeenPane`'s drawn light, and their albedos, each by what reaches the
    /// eye of that layer: `CHANNEL_PANE` before it is divided, and `CHANNEL_PANE_ALBEDO` before the floor.
    ///
    /// **Their lobes' light is in `mRadiance`, composed unfiltered**: the pane filter keeps a layer's history
    /// whole over every turn of the view, which a reflection does not survive.
    vec3 mDrawn;
    vec3 mAlbedo;

    /// What they glow with and their lobes send, by the same weights: with `mDrawn`, the light that
    /// moves as the layers do, where `mRadiance` has the air between them in it as well.
    vec3 mGlow;

    /// What Night-Eye's lift adds to them by the same weights: `CHANNEL_LIFT`'s layers.
    vec3 mLift;
};

PaneStack noPanes()
{
    return PaneStack(vec3(0.0), 1.0, vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0));
}

/// One see-through layer as the stack takes it (`stackLayer`): how much of it there is; what it glows with
/// and its lobe's light, which the kernel composes as they stand; what its path end drew for it, whole
/// (`SeenPane::mDrawn`), which the pane filter takes; what Night-Eye's lift adds to it, per unit of lift; and the
/// albedo that puts the drawn light back.
struct PaneLayer
{
    float mOpacity;
    vec3 mRadiance;
    vec3 mSpecular;
    vec3 mBounced;
    vec3 mLift;
    vec3 mAlbedo;
};

/// One more layer, behind every one already in `stack`: the stretch of medium since the layer in
/// front of it, and then the layer over everything short of it — both behind whatever the layers in
/// front of it left.
void stackLayer(inout PaneStack stack, MediumAhead ahead, PaneLayer layer)
{
    const vec3 reaching = stack.mThrough * ahead.mThrough * layer.mOpacity;
    stack.mDrawn += reaching * layer.mBounced;
    stack.mAlbedo += reaching * layer.mAlbedo;
    stack.mGlow += reaching * (layer.mRadiance + layer.mSpecular);
    stack.mLift += reaching * layer.mLift;

    stack.mRadiance
        += stack.mThrough
        * (ahead.mScattered - stack.mScattered + ahead.mThrough * ((layer.mRadiance + layer.mSpecular) * layer.mOpacity));
    stack.mThrough *= 1.0 - layer.mOpacity;
    stack.mScattered = ahead.mScattered;
}

/// The nearest see-through layer's own surface and motion, which the pane filter's history is
/// matched and reprojected by: `CHANNEL_PANE_SURFACE` and `CHANNEL_PANE_MOTION`.
struct NearestPane
{
    float mNormal;

    /// With the arms' flag in its sign, `packSurfaceDistance`: the pane filter rebuilds the layer's
    /// ray through the eye that cast it, as every pass does a solid's.
    float mDistance;

    vec3 mMotion;
};

NearestPane noNearestPane()
{
    return NearestPane(SURFACE_NO_NORMAL, 0.0, vec3(0.0));
}

/// @param normal the layer's normal as the surface channel's code (`SurfaceResponse::mNormal`), `distance` how
///        far along the eye's ray it stands, and `motion` its own, where it stood last frame.
NearestPane nearestPaneOf(float normal, float distance, vec3 motion, bool arms)
{
    return NearestPane(normal, packSurfaceDistance(distance, arms), motion);
}

/// Stores what the layers in front of `at` leave in the pane channels: their drawn light per unit of the
/// albedo that puts it back, that albedo, and the nearest layer's surface and motion.
///
/// **Divided by what puts it back**, so the pane filter averages light and not the texture it lands on.
void storePanes(ivec2 at, uint width, uint swap, PaneStack panes, NearestPane nearest)
{
    const vec3 paneModulation
        = truncatedToNormalHalf(clamp(panes.mAlbedo, vec3(PANE_ALBEDO_FLOOR), vec3(HALF_LARGEST)));
    RTX_STORE_COUNTED(pane, channelAt(CHANNEL_PANE, at, width, swap), vec4(panes.mDrawn / paneModulation, 1.0))
    RTX_STORE_COUNTED(paneAlbedo, channelAt(CHANNEL_PANE_ALBEDO, at, width, swap), vec4(paneModulation, 1.0))
    // **Only where the pane filter can read them** (`VisibilityConstants::mPaneTracks`): under an upscaler that
    // filters the light itself the chain holds the two a texel wide.
    if (frame.mPaneTracks != 0u)
    {
        RTX_STORE_COUNTED(paneSurface, channelAt(CHANNEL_PANE_SURFACE, at, width, swap),
            vec4(nearest.mNormal, nearest.mDistance, 0.0, 0.0))
        RTX_STORE_COUNTED(paneMotion, channelAt(CHANNEL_PANE_MOTION, at, width, swap), vec4(nearest.mMotion, 0.0))
    }
}

/// `stack` over `behind`, the whole path it stands part of the way along — the identity the kernel
/// states where it composites the world's stack. The clamp is what a pair quantised apart by a
/// froxel slice can need and a prefix cannot.
vec3 stackOver(PaneStack stack, vec3 behind)
{
    return stack.mRadiance + stack.mThrough * max(behind - stack.mScattered, vec3(0.0));
}

/// What the eye's ray ended in, as the trace composes it with no surface resolved: the sky's light where it met
/// nothing (`missedAlong`), the water's where its path found nothing, and for a solid, which the direct stage
/// lights (`direct.comp`), only where it stands and how it moved.
struct EyeAnswer
{
    /// What arrives along the ray, before the layers, the water column, the air and the sprites the kernel
    /// composites in front of it: the sky's, or a water path's own light. Nought for a solid.
    vec3 mRadiance;

    /// What Night-Eye's lift adds to what was shaded, per unit of lift. Nought for the sky and for a solid,
    /// whose own the direct stage writes.
    vec3 mLift;

    /// What the shading model made of the surface, for the filter and the composite: the water's, where its
    /// path found nothing. `noResponse` otherwise.
    SurfaceResponse mResponse;

    /// What `CHANNEL_MOTION` holds for what the pixel shows: `motionOf` for a surface, and `skyMotionOf` for
    /// the sky, whose distance does not change.
    vec3 mMotion;

    /// The miss only: how much of the backdrop the pixel shows through what the sky drew — the star
    /// field behind a sky, and the interface, whole, behind a picture that has none.
    float mBackdropShown;

    /// The water only: what share of what was shaded moves apart from `mMotion`, each share times how
    /// far apart, the images its two rays show, which the waves bend. What `CHANNEL_UPSCALE_MASKS` takes, in `g`.
    float mMisMoved;

    /// Whether what the ray met is water, which the glare's query counts as nothing that writes depth.
    bool mWater;

    /// Whether the ray met a surface, and how far along it: the hit's distance, or the ray's own
    /// end where it met nothing.
    bool mHit;
    float mDistance;
};

/// Everything the kernel reads, at what a ray that answered nothing leaves it: the kernel reads every field
/// whichever path answered, and one a path skipped would otherwise carry whatever the last pixel through
/// that lane put there.
EyeAnswer noEyeAnswer()
{
    return EyeAnswer(vec3(0.0), vec3(0.0), noResponse(), vec3(0.0), 0.0, 0.0, false, false, 0.0);
}

/// What a ray that met nothing answers: the sky, for the world's eye.
///
/// **Nothing, for the arms' eye. The sky is seen through the world's eye alone**: the arms' eye traces only
/// the arms, and a ray of it that finds none is not shaded; the world's own ray is traced there instead, so a
/// pixel beside the arms shades the sky once and not twice.
///
/// **What the backdrop shows through is the sky's to say.** `mBackdropShown` is how much of the star field
/// the sky's layers left, which the display pass cannot work out (`backdrop` in `bindings.glsl` says why).
///
/// **Packed and unpacked as every answer is**, so a miss keeps the rounding the channels' halves give a hit.
EyeAnswer missedAlong(uvec2 pixel, vec3 origin, vec3 direction, bool shaded)
{
    EyeAnswer answer = noEyeAnswer();
    if (shaded)
    {
        // Whatever the answer below: a ray that found water from under it, or a picture's
        // background, reached nothing all the same.
        countMiss();

        // **The sky moves too, and only its turn moves it** — `skyMotionOf` says why storing nothing
        // here is a smear across every camera rotation. Whatever the answer below: the water a ray
        // finds under the surface and a picture's background turn with the eye as the sky does.
        answer.mMotion = vec3(skyMotionOf(pixel, direction), 0.0);

        // **A ray that goes down from under the surface and finds nothing found water, and water is
        // not the sky.** `waterUnbounded` is the whole argument. A picture's background is nothing
        // as well.
        const bool picture = frame.mTransparentBackground != 0u;
        if (!waterUnbounded(false, origin, direction) && !picture)
            answer.mRadiance
                = skyRadiance(origin, direction, pixelBlur(frame.mEyes.mWorld), true, answer.mBackdropShown);

        // **And the interface behind a picture is its backdrop, shown whole**: no sky stands in front
        // of it, so whatever the kernel put in front of this miss is all that covers it.
        answer.mBackdropShown = picture ? 1.0 : answer.mBackdropShown;
    }

    answer.mDistance = frame.mFar;
    return answer;
}

/// The eye's rays a pixel peels its layers along — the arms' first, then the world's, and every layer of
/// the peel behind them — which the trace (`tracePixel`) and the layers' stage (`panes.comp`) both walk
/// with these steps, so the two meet the same layers: the trace shades the surface behind them and weighs
/// them by their opacity alone, and the layers' stage lights the layers and stops at that surface.
struct Peel
{
    /// The eye the next ray is cast through, its ray, and where along it the next one starts.
    ///
    /// **The arms first, through their own eye, and the world only where they are not.** The rasterizer draws
    /// the player's arms under a projection of their own and clears the depth under them, so they stand in
    /// front of everything; `worldMask` keeps them out of the world's ray. A miss of the arms' ray is not
    /// shaded, so a pixel beside the arms pays one traversal and no second shading of the sky.
    bool mArms;
    vec3 mOrigin;
    vec3 mDirection;
    float mTmin;

    /// Which layer of the peel the next trace is for — one budget for the pixel, whichever eye
    /// spends it. `PEEL_DEPTH` is the one past the last pane the kernel peels, and a surface found
    /// there is drawn as the solid it stands in for whatever its own opacity says (`peeled`).
    uint mLayer;

    /// What the last traversal along the ray found past where the next one starts, which the peel answers its turns
    /// out of before it casts again (`nextLayer`).
    Layers mAhead;
};

/// The peel's next ray from the eye it is cast through, from the eye itself.
void peelFromEye(inout Peel peel, uvec2 pixel)
{
    const Ray ray = rayAt(eyeOf(peel.mArms), vec2(pixel));
    peel.mOrigin = frame.mOrigin + ray.mOffset;
    peel.mDirection = ray.mDirection;
    peel.mTmin = 0.0;
    peel.mAhead = noLayers();
}

/// The peel's first ray: the arms' where the frame has arms in it, and the world's where it has none.
Peel peelOf(uvec2 pixel)
{
    Peel peel;
    peel.mArms = frame.mArmsInFrame != 0u;
    peel.mLayer = 0u;
    peelFromEye(peel, pixel);
    return peel;
}

RayAsk peelAsk(Peel peel, uvec2 pixel)
{
    return eyeAsk(peel.mOrigin, peel.mDirection, peel.mTmin, peel.mArms, pixel);
}

/// After a ray that met nothing: whether the peel goes on, as the world's own ray from its own eye
/// where the ray was the arms'. See-through arms are a picture over the world's, never a way into it
/// (`panes.comp`).
bool peelPastArms(inout Peel peel, uvec2 pixel)
{
    if (!peel.mArms)
        return false;
    peel.mArms = false;
    peelFromEye(peel, pixel);
    return true;
}

/// The farthest a layer may stand off the solid behind it, in world units along the solid's normal, and lie on it
/// (`liesOn`): past vanilla's chalk drawings, which stand within a unit and a half of their walls and floors, and
/// past most of Tamriel Rebuilt's wall decals, laid by hand a unit to four off theirs, a few sixteen and more; short
/// of every free-standing layer measured, the moss, the webs and the crystals, which stand sixteen and more off what
/// is behind them but where they touch it (`docs/research/2026-11-30-blend-mask-statistics.md`).
const float DECAL_GAP_MOST = 4.0;

/// The least cosine between a layer's plane and the solid's for the layer to lie on it (`liesOn`): eight degrees
/// apart, where vanilla's chalk drawings stood within two and a half and Tamriel Rebuilt's wall decals within it.
const float DECAL_PLANES_AGREE = 0.99;

/// Whether the layer the eye's ray met `distance` along, on the plane `layerPlane`, lies on the solid it met next,
/// `solid`, along `direction`: the solid's paint, as a decal is, which every stage that resolves the solid lays over it
/// (`storedSolidOf`) and the layers' stage leaves out, as RTX Remix blends a decal's material down onto the surface it
/// sits on and the rasterizer lights a decal with the light of the wall it is drawn over.
///
/// **Near and parallel, and neither alone**: within `DECAL_GAP_MOST` of the solid along its plane, and the two planes
/// within `DECAL_PLANES_AGREE`. A layer within a few units of a wall it leans away from is a crystal where it meets
/// the cave, and one parallel to a wall far behind it is a web across a corner.
bool liesOn(float distance, vec3 layerPlane, SceneAnswer solid, vec3 direction)
{
    const vec3 solidPlane = trianglePlaneOf(solid.mInstance, solid.mPrimitive);
    return (solid.mDistance - distance) * abs(dot(direction, solidPlane)) <= DECAL_GAP_MOST
        && abs(dot(layerPlane, solidPlane)) >= DECAL_PLANES_AGREE;
}

/// Where the peel's next ray starts past a layer met at `distance`: **just past it along the same line**
/// (`alongPast`), so a layer a unit behind it is met and the layer itself is not.
float peelStartPast(float distance)
{
    return min(alongPast(distance), frame.mFar);
}

/// Past a layer met at `distance`, to the next.
void peelPastLayer(inout Peel peel, float distance)
{
    peel.mTmin = peelStartPast(distance);
    ++peel.mLayer;
}

/// Whether the kernel has still to peel what the ray found: a surface whose opacity is under one, on a layer
/// short of the peel's budget.
///
/// Decided here, where the number is, and only here: the opacity is a texture read
/// `layerWeightOf` has just made, at full precision, and the kernel is handed the answer.
///
/// The kernel peels `PEEL_DEPTH` of them and the one after that is a solid. Otherwise a shading would
/// find one more pane and shade it as a pane however deep the stack went, and a kernel out of layers would
/// draw a hole through the world.
bool peeled(float opacity, uint layer)
{
    return isSeenThrough(opacity) && layer < PEEL_DEPTH;
}

#endif
