#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_HASH_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_HASH_GLSL

// The hashed counters every draw that is not the blue tile's comes from, and the seeds that keep
// their sequences apart: what a pass that binds none of the trace's tables draws with too, the
// wavelet's tap offsets among them. `random.glsl` reads them with the frame the trace holds.

#include "gbuffer.h"
#include "scene.h"

/// Which sequence a lamp reservoir draws on.
///
/// **Each one is the one before it and one more, and none is a number written out**: two literals spelled
/// alike compile, and the two reservoirs would then draw one sequence and keep the same lamps.
const uint SEED_LAMPS_EYE = 0x51u;
const uint SEED_LAMPS_BOUNCE = SEED_LAMPS_EYE + 1u;

/// And a third for the pane the eye is looking through, which shades beside the surface behind it
/// and would choose the same lamp at both if it stepped the same sequence. `SEED_LAMPS_PANE_DEEPER`
/// is where the layers under it draw from.
const uint SEED_LAMPS_PANE = SEED_LAMPS_BOUNCE + 1u;

/// And one more for the direction a path's end asks the sky about, which is not a lamp at all.
///
/// **A sequence of its own, because it is drawn beside a reservoir and not out of one**: stepping the lamps'
/// would move which lamp a hit chose every time the hemisphere was asked a question.
const uint SEED_AMBIENT_REACHING = SEED_LAMPS_PANE + 1u;

/// And one for the lamp a froxel of the air holds out of every lamp reaching it.
const uint SEED_LAMPS_FOG = SEED_AMBIENT_REACHING + 1u;

/// And one for which way a froxel's ambient ray goes. Apart from the lamp's above, which is drawn
/// in the same breath: seeded alike, where the lamp is and where the sky is would move together.
const uint SEED_AMBIENT_FOG = SEED_LAMPS_FOG + 1u;

/// And one for which face of a sheet the eye's bounce leaves by.
///
/// **Beside the bounce's own pair and not out of it.** The direction is drawn from `STREAM_BOUNCE`, which has
/// two channels and no third; a side taken from one would tie which face is asked to where in the hemisphere.
const uint SEED_SHEET_SIDE = SEED_AMBIENT_FOG + 1u;

/// And one for whether an indirect hit is lit at all this frame.
///
/// **An entry of the pixel's own chain, not a step of the reservoir's sequence**: the draw is made before the
/// reservoir opens, and as a step of it would move every lamp the bounce hit weighed (see `GatherRun`).
const uint SEED_INDIRECT_LIGHT = SEED_SHEET_SIDE + 1u;

/// And one for each layer of the peel under the first, so a cuirass, a skirt and a leg shade beside each
/// other and not from the same lamp.
///
/// **At the end of the chain rather than beside `SEED_LAMPS_PANE`**, because this block is `PEEL_LAYERS - 1`
/// wide: written there, every later seed would move each time the peel's budget did.
const uint SEED_LAMPS_PANE_DEEPER = SEED_INDIRECT_LIGHT + 1u;

/// Which of them the `layer`th peeled surface draws its lamps from, counting the nearest as nought.
///
/// **A layer past `PEEL_LAYERS` draws the last one's**, so the block stays as wide as the layers whose rays are
/// traced: what a deeper layer draws its rays would ask the froxel it stands in instead (`seenInAirOf`), and the
/// draws it shares with a nearer layer are made at another surface.
uint paneSeed(uint layer)
{
    const uint drawn = min(layer, PEEL_LAYERS - 1u);
    return drawn == 0u ? SEED_LAMPS_PANE : SEED_LAMPS_PANE_DEEPER + drawn - 1u;
}

/// And one for what each layer of the peel sees of the ambient, a block `PEEL_LAYERS` wide after
/// the lamps' own, for the reason that block is where it is.
const uint SEED_AMBIENT_PANE = SEED_LAMPS_PANE_DEEPER + (PEEL_LAYERS - 1u);

uint paneAmbientSeed(uint layer)
{
    return SEED_AMBIENT_PANE + min(layer, PEEL_LAYERS - 1u);
}

/// And one for which half of a glossy surface the eye's bounce samples, its lobe or its diffuse.
///
/// **Beside the bounce's pair and not out of it**, for the reason `SEED_SHEET_SIDE` gives.
const uint SEED_BOUNCE_LOBE = SEED_AMBIENT_PANE + PEEL_LAYERS;

/// And one for where in the sun's disc a water shaft's shadow rays aim.
///
/// **Beside the march's own offset and not out of it**: a pair carried from the one-number offset lies on one
/// line of the square, so every step's ray would aim along one spiral of the disc.
const uint SEED_WATER_SHAFT = SEED_BOUNCE_LOBE + 1u;

/// Which texels under the cut of a soft edge the eye meets (`cutAt`): one draw a candidate, keyed on
/// its triangle as well, so two soft layers on one pixel are met apart.
const uint SEED_SOFT_EDGE = SEED_WATER_SHAFT + 1u;

/// And one for whether a ray that commits meets a see-through surface (`MEET_BY_CHANCE`), drawn off
/// the ray's own key and not a pixel's.
const uint SEED_SEE_THROUGH = SEED_SOFT_EDGE + 1u;

/// And one for where the wavelet's taps stand at its widest step (`ATROUS_JITTER_STEP`), drawn off the
/// pixel and the frame the wavelet is handed: its own, so where a level's taps stand says nothing
/// about the draws that lit the pixel.
const uint SEED_WAVELET_TAPS = SEED_SEE_THROUGH + 1u;

/// And one for whether the eye's split hit keeps its bits open through the translucent surfaces each
/// ray crossed, the sky's draw and then the lamps' (`GatherRun`): a hash and not a channel of the tile,
/// so no other draw moves.
const uint SEED_SHADOW_THROUGH = SEED_WAVELET_TAPS + 1u;

/// And one for each store that rounds a history at random (`roundedToHalf`, `roundedToUnorm16`): a hash of
/// the texel and the frame, so `repeat` draws it again, and of nothing a picture draws.
const uint SEED_GLOSSY_ROUNDING = SEED_SHADOW_THROUGH + 1u;
const uint SEED_GLOSSY_CLAMP_ROUNDING = SEED_GLOSSY_ROUNDING + 1u;
const uint SEED_PANE_ROUNDING = SEED_GLOSSY_CLAMP_ROUNDING + 1u;
const uint SEED_PANE_CLAMP_ROUNDING = SEED_PANE_ROUNDING + 1u;
const uint SEED_BOUNCE_ROUNDING = SEED_PANE_CLAMP_ROUNDING + 1u;
const uint SEED_BOUNCE_CLAMP_ROUNDING = SEED_BOUNCE_ROUNDING + 1u;
const uint SEED_BOUNCE_HISTORY_ROUNDING = SEED_BOUNCE_CLAMP_ROUNDING + 1u;
const uint SEED_SKY_SHADOW_ROUNDING = SEED_BOUNCE_HISTORY_ROUNDING + 1u;
const uint SEED_SKY_SHADOW_HISTORY_ROUNDING = SEED_SKY_SHADOW_ROUNDING + 1u;
const uint SEED_LAMP_SHADOW_ROUNDING = SEED_SKY_SHADOW_HISTORY_ROUNDING + 1u;
const uint SEED_LAMP_SHADOW_HISTORY_ROUNDING = SEED_LAMP_SHADOW_ROUNDING + 1u;
const uint SEED_FOG_SCATTER_ROUNDING = SEED_LAMP_SHADOW_HISTORY_ROUNDING + 1u;
const uint SEED_FOG_SUNWARD_ROUNDING = SEED_FOG_SCATTER_ROUNDING + 1u;

/// And a block for each bounce ray of the eye's surface past the first, `MORE_BOUNCE_RAY_SEEDS` wide: its
/// face, glossy half, landing gather, and landing lamps and ambient.
///
/// **A block a ray, because each ray is a sample of its own**, for the reason `SEED_LAMPS_EYE` and
/// `SEED_LAMPS_BOUNCE` are two.
const uint SEED_MORE_BOUNCE_RAYS = SEED_FOG_SUNWARD_ROUNDING + 1u;
const uint MORE_BOUNCE_RAY_SEEDS = 5u;

/// Past the bounce rays' blocks: which of the four tiles nearest a pixel's place on the frame before it reads the
/// lamp list of (`lampListOf`).
const uint SEED_LAMP_LIST_PICK = SEED_MORE_BOUNCE_RAYS + (MAX_BOUNCE_RAYS - 1u) * MORE_BOUNCE_RAY_SEEDS;

/// The eye's own lamp seeing's rounding (`RtxVulkan::FogVolume::mEyeSeeing`), one of the rounding block's but past the
/// lamp list's pick, so no sequence before it moved.
const uint SEED_FOG_EYE_SEEING_ROUNDING = SEED_LAMP_LIST_PICK + 1u;

/// The sequences bounce ray `ray` of the eye's surface draws from, counting the first as nought, and
/// its landing's: the first keeps the seeds the one bounce always had.
struct BounceSeeds
{
    uint mSide;
    uint mLobe;
    uint mIndirect;
    uint mLamps;
    uint mAmbient;
};

BounceSeeds bounceSeedsAt(uint ray)
{
    const uint first = SEED_MORE_BOUNCE_RAYS + (max(ray, 1u) - 1u) * MORE_BOUNCE_RAY_SEEDS;
    return ray == 0u
        ? BounceSeeds(SEED_SHEET_SIDE, SEED_BOUNCE_LOBE, SEED_INDIRECT_LIGHT, SEED_LAMPS_BOUNCE, SEED_AMBIENT_REACHING)
        : BounceSeeds(first, first + 1u, first + 2u, first + 3u, first + 4u);
}

/// A key for one pixel, which a caller offsets by a `SEED_` constant to say which sequence it wants.
uint pixelKey(uvec2 pixel)
{
    return pixel.x * 73856093u ^ pixel.y * 19349663u;
}

/// A key for one froxel of the fog volume, which a caller offsets the same way.
///
/// **A third multiplier and not a shift of the pair above**: a shift would leave the depth's low bits where a
/// column's are.
uint froxelKey(uvec2 column, uint slice)
{
    return pixelKey(column) ^ slice * 83492791u;
}

/// The next twenty-four bits of `state`'s sequence, as an integer: every one a float can hold
/// without rounding two of them together, which `randomNext` scales into `[0, 1)`.
uint randomWord(inout uint state)
{
    state = state * 747796405u + 2891336453u;

    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    word ^= word >> 22u;
    return word >> 8u;
}

float randomNext(inout uint state)
{
    return float(randomWord(state)) * (1.0 / 16777216.0);
}

/// A key stepped by the multiplier every sequence here starts from.
///
/// **The first half of `randomSeed`.** Rain rings are keyed on the cell they fell in and must stay put from
/// frame to frame, so the frame is what they may not mix in; a second spelling of this step is a second idea
/// of what a key is worth.

uint steppedKey(uint key)
{
    return key * 0x9E3779B9u;
}

/// The state a stream of draws starts from, for `key` on frame `frameNumber`: `randomSeed`'s, for a
/// pass that is handed its frame rather than reading the trace's.
uint seededKey(uint key, uint frameNumber)
{
    uint state = steppedKey(key) + frameNumber * 0xC2B2AE35u;
    state ^= state >> 16u;
    state *= 0x7FEB352Du;

    return state;
}

#endif
