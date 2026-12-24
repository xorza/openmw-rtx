#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_SHADOW_H
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_SHADOW_H

#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/portable.h>
#include <components/rtx/shaders/storageformat.h>

// What the shadow denoiser needs: a port of AMD's FidelityFX Shadow Denoiser (SDK v1.1.4), over the
// one bit a field's channel holds per pixel, `CHANNEL_SHADOWED`'s or `CHANNEL_LAMPED`'s. Included verbatim by both
// sides, for the reason `visibility.h` is. `shadowtiles.comp` and `shadowfilter.comp` each say what their half of the
// port keeps and what it changes.

// What the passes keep, said once for both sides that have to agree.
//
// **A mean and its variance in one word, which the shader rounds** (`lib/shadowword.glsl`). The temporal
// pass's answer and the filter's levels are a mean and a variance, which the SDK stores in two halves: here
// the mean is a sixteen-bit unorm and the variance a half. The first level's answer is the history the next
// frame's temporal pass blends into, and the temporal pass's own is what the first level filters, so both
// are in the history's loop and their means are rounded at random: a mean rounded to the nearest step stalls
// (`RtxShadowWordTest`), and one the store rounds falls, as halves do, which round toward nought on this card
// (`RtxHalfStoreTest`) and stood a penumbra 0.68% dark after 256 frames (`RtxPenumbraDenoiseTest`). The
// second level writes the scratch again once the first has read it, and only the third reads that, so it
// rounds to the nearest. The SDK keeps its moments (a mean, a running sum of squared deviations and a count)
// in `R11G11B10_FLOAT`, whose count stops climbing near 128 where its six bits of mantissa no longer take a
// step of one; here the mean is a unorm, the sum and the count halves, all rounded at random since the next
// frame's update reads them back, and the count stops at `SHADOW_MOMENT_FRAMES` by rule
// (`updatedShadowMoments`).
//
// **The rays' bits, packed**: two words an 8×4 tile of pixels, bit `(y % 4) * 8 + x % 8` of each
// for that pixel — the SDK's layout. The first is one where the pixel receives and its rays got
// through, and the second one where it receives at all (`receivesShadowed`). The classification
// reads the eighteen texels around its tile rather than the 576 pixels they stand for.
//
// **The second word is not the SDK's**, which has the first alone: a pixel the shadowed sources do not light
// keeps a bit of one, since nothing was split off it, and the classification's local mean counted it as lit,
// so a receiver in a hard shadow beside a face turned from the lamp was held up to that mean and showed a
// seam of lamp light (at the mages' guild's planter one such pixel stood at 76 of 255 where 256 raw frames
// hold 3).
//
// **A third where all of a receiver's light got through**: the first again for a field of bits, and where the
// lamps' share is one for theirs (`CHANNEL_LAMPED_SHARE`), so a tile every receiver of which is whole is cleared
// off the words, and only a tile the filter runs over reads its pixels' shares.
//
// **Two halves a tile for the classification**: one where the tile was cleared — every receiver in
// it and around it lit alike, so its value is exact and nothing filters it — and nought where the
// filter runs; and the tile's reach, the widest penumbra in pixels in it and the tiles around it,
// which a filter level's step must not pass (`shadowfilter.comp`). The value a cleared tile stands
// at is the temporal pass's own answer, which it wrote as exactly nought or one.
//
// **And a half a tile for the penumbra**: the widest the mask pass found in the tile
// (`shadowPenumbra`), which the temporal pass widens to the tiles around it.
//
// **The last level's answer is its mean alone**, which is all the composite reads: one full float,
// as its bits in a word, where the variance beside it has no reader. The levels write through one
// declaration of words with no format, so the one pipeline stores either.

#define SHADOW_MASK STORAGE_RGBA32UI
#define SHADOW_REPROJECTED STORAGE_R32UI
#define SHADOW_VISIBILITY STORAGE_R32UI
#define SHADOW_MOMENTS STORAGE_RG32UI
#define SHADOW_TILES STORAGE_RG16F
#define SHADOW_PENUMBRA_TILES STORAGE_R16F

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// The side of the square of pixels one workgroup of either pass covers, and so of a tile of the
    /// classification: the SDK's 8×8.
    const uint SHADOW_WORKGROUP = 8;

    /// The pixels one word of the mask packs: the SDK's 8×4 tile, so a row of the tile is a byte.
    const uint SHADOW_MASK_WIDTH = 8;
    const uint SHADOW_MASK_HEIGHT = 4;

    /// How far either way of a pixel the SDK's local neighbourhood kernel reaches — its radius, and
    /// the apron the classification reads past its tile on every side, so a square of
    /// `SHADOW_WORKGROUP + 2 * SHADOW_REACH` bits: three texels of the mask across and six down.
    /// Held whole in a word a row and started on a tile's corner, which the asserts below say of
    /// it. The three filter levels reach one, two and four pixels, seven in all, inside it.
    const uint SHADOW_REACH = 8;

    /// Where `shadowmask.comp` binds what it reads and writes in set 0, and how many there are.
    const uint SHADOW_MASK_BIND_SHADOWED = 0;
    const uint SHADOW_MASK_BIND_SURFACE = 1;
    const uint SHADOW_MASK_BIND_MASK = 2;
    const uint SHADOW_MASK_BIND_PENUMBRA_TILES = 3;
    const uint SHADOW_MASK_BIND_SHARE = 4;
    const uint SHADOW_MASK_BINDINGS = 5;

    /// The three levels the spatial filter runs at: the level is the filter module's one
    /// specialization constant, and its taps stand `1 << level` pixels apart.
    const uint SHADOW_FILTER_LEVELS = 3;

    /// The filter module's specialization constants, by `constant_id`: its level, and the fields
    /// it filters, a bit a field at `SHADOW_FIELD_*` — the sky's, the lamps' or both, which one
    /// dispatch filters over one read of the surface.
    const uint SHADOW_SPEC_LEVEL = 0u;
    const uint SHADOW_SPEC_FIELDS = 1u;
    const uint SHADOW_SPEC_COUNT = 2u;

    /// Where `shadowtiles.comp` binds what it reads and writes in set 0, and how many there are.
    const uint SHADOW_TILES_BIND_MOTION = 0;
    const uint SHADOW_TILES_BIND_HISTORY = 1;
    const uint SHADOW_TILES_BIND_MOMENTS_BEFORE = 2;
    const uint SHADOW_TILES_BIND_MOMENTS = 3;
    const uint SHADOW_TILES_BIND_REPROJECTED = 4;
    const uint SHADOW_TILES_BIND_TILES = 5;
    const uint SHADOW_TILES_BIND_MASK = 6;
    const uint SHADOW_TILES_BIND_PENUMBRA_TILES = 7;
    const uint SHADOW_TILES_BIND_MATCH = 8;
    const uint SHADOW_TILES_BIND_SHARE = 9;
    const uint SHADOW_TILES_BINDINGS = 10;

    /// The temporal module's specialization constant, by `constant_id`: whether its field's value at a pixel
    /// is a fraction (`CHANNEL_LAMPED_SHARE`, the lamps') and not its rays' bit (the sky's), which the
    /// neighbourhood's moments and the tiles' clearing are then taken of.
    const uint SHADOW_TILES_SPEC_FRACTION = 0u;
    const uint SHADOW_TILES_SPEC_COUNT = 1u;

    /// Where `shadowfilter.comp` binds what it reads and writes in set 0, and how many there are:
    /// the surface, and each field's tiles, source and target, the sky's at the binding named and
    /// the lamps' at the one after it (`SHADOW_FIELD_*`).
    const uint SHADOW_FILTER_BIND_SURFACE = 0;
    const uint SHADOW_FILTER_BIND_TILES = 1;
    const uint SHADOW_FILTER_BIND_SOURCE = 3;
    const uint SHADOW_FILTER_BIND_FILTERED = 5;
    const uint SHADOW_FILTER_BINDINGS = 7;

    /// The variance a pixel that receives nothing is written with, by the temporal pass and by every
    /// level after it: below every variance there is, so the levels know such a pixel from its own
    /// value and read nothing else to ask.
    const float SHADOW_NO_RECEIVER = -1.0f;

    /// The frames a field's moments count to at the most, the mean and the sum over them running
    /// means past it (`updatedShadowMoments`): the SDK's, whose count stops near there in its
    /// format's precision.
    const float SHADOW_MOMENT_FRAMES = 128.0f;

    /// What the mask pass reads that is not an image: the frame's extent, past which a bit is nought,
    /// its number, which says how its fields lie (`fieldSwapOf`), and one where the field's value is a
    /// fraction (`CHANNEL_LAMPED_SHARE`), which says where all of a receiver's light got through.
    struct ShadowMaskConstants
    {
        uint mWidth;
        uint mHeight;
        uint mFrame;
        uint mFraction;
    };

    /// Which field a pass runs over, which its rounding is seeded by: one draw shared by the two
    /// fields would round a pixel's sky and lamps the same way, and their errors would add.
    const uint SHADOW_FIELD_SKY = 0u;
    const uint SHADOW_FIELD_LAMPS = 1u;
    const uint SHADOW_FIELD_COUNT = 2u;

    /// What the temporal pass reads that is not an image: the frame's extent; its number and the number of the
    /// frame the histories were written in, which say how each's fields lie (`HistoryConstants::mFrame`,
    /// `mPreviousFrame`); and one where the field has no history to reuse, the SDK's `IsFirstFrame`. **No eye**:
    /// which of a pixel's history taps are its surface is the accumulator's match (`ACCUMULATE_MATCH`), and this
    /// pass rebuilds no plane to ask it again. **And no field**: the module is the field's
    /// (`SHADOW_TILES_SPEC_FRACTION`), the sky's or the lamps'. And one where a surface of the frame can have a lobe,
    /// which the lamps' share is held by (`packLampedShare`).
    struct ShadowTilesConstants
    {
        uint mWidth;
        uint mHeight;
        uint mFrame;
        uint mPreviousFrame;
        uint mReset;
        uint mLobed;
    };

    /// What a filter level reads that is not an image: the two eyes a pixel's ray can have left, so
    /// its position is rebuilt through the one that cast it, as the wavelet rebuilds it; and the
    /// frame, which the first level's rounding is seeded by.
    struct ShadowFilterConstants
    {
        Eyes mEyes;
        uint mFrame;
    };

    /// Whether a field's source lights a pixel at all: a surface stands there, `normalCode` its
    /// `CHANNEL_SURFACE` code, and the light it would add unshadowed, the field channel's, has a
    /// luminance `unshadowed` over nought. **The one rule for who receives**, which the mask pass
    /// packs and every later pass reads from it.
    RTX_SHADER bool receivesShadowed(float normalCode, float unshadowed)
    {
        return normalCode != SURFACE_NO_NORMAL && unshadowed > 0.0f;
    }

    /// A word with its `count` low bits set, for `count` from one to the whole word.
    ///
    /// **A full word shifted right, and not one shifted left less one**: `(1u << count) - 1u` shifts
    /// by 32 for a full word, which both languages leave undefined, and a classification row as wide
    /// as its word is a row `SHADOW_REACH` allows. Nought is the one count it does not take, and a row
    /// holds at least the workgroup's own pixels.
    RTX_SHADER uint lowBits(uint count)
    {
        return ~0u >> (32u - count);
    }

    /// The SDK's local-neighbourhood kernel at `away` pixels from its centre: a Gaussian of radius
    /// `SHADOW_REACH`, `exp(-3 away² / (SHADOW_REACH + 1)²)`, correctly rounded, and nought past the
    /// reach.
    ///
    /// **Written by the build, and not an `exp` the device evaluates.** Every caller's `away` is a
    /// constant once its loop is unrolled, and the driver folds an `exp` of a constant to a value
    /// that moves with the rest of the module (`spirvpin.hpp`). Selected rather than indexed, since
    /// the shading languages spell an array apart; the unrolled loop folds the selection to the one
    /// literal.
    RTX_SHADER float shadowLocalWeight(uint away)
    {
        return away == 0u ? 1.0f
            : away == 1u  ? 0.963640451f
            : away == 2u  ? 0.862303376f
            : away == 3u  ? 0.716531336f
            : away == 4u  ? 0.552892029f
            : away == 5u  ? 0.396164417f
            : away == 6u  ? 0.263597131f
            : away == 7u  ? 0.162868068f
            : away == 8u  ? 0.0934461132f
                          : 0.0f;
    }

#ifdef RTX_HOST
    static_assert(SHADOW_WORKGROUP + 2 * SHADOW_REACH <= 32, "a row of the classification's square past a word");
    static_assert(SHADOW_REACH == SHADOW_WORKGROUP,
        "the temporal pass reads the penumbra of the eight tiles around its own as the apron's");
    static_assert(SHADOW_REACH == 8, "shadowLocalWeight's literals are the kernel of this reach");
    static_assert(SHADOW_MASK_WIDTH == SHADOW_WORKGROUP && 2 * SHADOW_MASK_HEIGHT == SHADOW_WORKGROUP,
        "the mask pass's workgroup is one tile of the classification, whose penumbra it writes");
    static_assert(SHADOW_REACH % SHADOW_MASK_WIDTH == 0 && SHADOW_WORKGROUP % SHADOW_MASK_WIDTH == 0,
        "the classification's square not on whole tiles");
#endif

    // Pinned for the reason `scene.h` gives: the side that writes these bytes and the side that
    // reads them are different compilers.
#ifdef RTX_HOST
    static_assert(sizeof(ShadowMaskConstants) == 16, "ShadowMaskConstants must be scalar-packed on every side");
    static_assert(sizeof(ShadowTilesConstants) == 24, "ShadowTilesConstants must be scalar-packed on every side");
    static_assert(sizeof(ShadowFilterConstants) == 156, "ShadowFilterConstants must be scalar-packed on every side");
#endif

#ifdef RTX_HOST
}
#endif

#endif
