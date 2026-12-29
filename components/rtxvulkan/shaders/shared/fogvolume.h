#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_FOGVOLUME_H
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_FOGVOLUME_H

#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/portable.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/storageformat.h>

// What the fog volume's images are made of and where each one is bound, said once for both sides
// that have to agree. `gbuffer.h` says what a channel costs when its format and its image's drift.
//
// **Four formats and not one.** Two of these images hold a single channel: the sun's transport is a product
// of transmittances and carries no colour, so its accumulated and per-slice copies are one-wide half
// floats. The column depth is a world distance and is the one thing here a half float cannot hold.
//
// **The column's moon terms are the fourth, and they stay full width for what a half would move rather than
// for what it could not hold.** `fogPhase` peaks at 345 at exact forward scatter and the brightest pixel this
// game reaches is under nine, so a half has room to spare, but rounding the term every froxel of a night
// reads would move the night's air for a megabyte at 1080p.
//
// **The scatter pass's answers are a history, in halves rounded at random**: the next frame's scatter
// pass reads them back into its own blend (`FOG_VOLUME_HISTORY`), and a half store rounds toward nought on
// this card (`RtxHalfStoreTest`), so as computed the blend fell a little at every store and settled about
// 0.3% under the air it averages. `roundedToHalf` rounds each value up or down by a draw before the store,
// which is unbiased, as the denoiser's histories are kept; `Shaders::mayRoundTowardNought` is the rule, which
// `FogVolume` checks as `DenoiseHistory` checks the denoiser's. Full floats cost sixteen bytes a froxel in
// four volumes, some 236 MB at a 3840×2160 traced frame.

#define FOG_VOLUME_FORMAT STORAGE_RGBA16F
#define FOG_HISTORY_FORMAT STORAGE_RGBA16F
#define FOG_EYE_SEEING_FORMAT STORAGE_R16F
#define FOG_SUNWARD_FORMAT STORAGE_R16F
#define FOG_DEPTH_FORMAT STORAGE_RG32F
#define FOG_MOONS_FORMAT STORAGE_RGBA32F

// Which binding of `SET_VOLUME` each image is, for the shaders that declare them and the owner that
// writes them.
//
// **Twenty-three bindings, nine images among them named twice**, because Vulkan has no descriptor a
// shader may both sample and store through, and every one but a pair's history is written by one pass and
// read by the next. The column depth is named once: both passes reach it through the one storage binding.
//
// **Sampled first and storage after**, so `FOG_SAMPLED_COUNT` is a bound rather than a table, and
// the layout and the writes cannot disagree about which kind a binding is.

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// Whether `fogscatter.comp` rounds each history value at random into its half before it stores
    /// it, which `FogVolume` holds `FOG_HISTORY_FORMAT` to: the one statement both sides read.
    const bool FOG_HISTORY_ROUNDED_AT_RANDOM = true;

    /// What the air scatters at a point and the three answers a ray each gave there, as the
    /// previous frame left them. These are the quantities that reproject, so these are the ones a
    /// frame averages against.
    const uint BIND_FOG_WAS_SCATTER = 0;
    const uint BIND_FOG_WAS_SUNWARD = 1;
    const uint BIND_FOG_WAS_EYE_SEEING = 2;

    /// The same three as this frame's scatter pass wrote them, which its integrate pass reads.
    const uint BIND_FOG_SCATTER = 3;
    const uint BIND_FOG_SUNWARD = 4;
    const uint BIND_FOG_EYE_SEEING = 5;

    /// What every lamp puts into a froxel, per steradian and with nothing standing in the way.
    const uint BIND_FOG_LAMPS = 6;

    /// Both accumulated front to back, which is what a pixel reads.
    const uint BIND_FOG_AIR = 7;
    const uint BIND_FOG_AIR_SUNWARD = 8;

    /// What each slice holds once everything that lights it is applied, which a pixel steps through
    /// from the last edge it passed to where its surface stands.
    const uint BIND_FOG_SLICE = 9;
    const uint BIND_FOG_SLICE_SUNWARD = 10;

    /// The three answers of `BIND_FOG_SUNWARD` as the integrate pass took them for the air: what a
    /// puff of smoke is lit by at a point.
    const uint BIND_FOG_SEEING = 11;

    /// The same nine, as the pass that fills each one writes it.
    const uint BIND_FOG_SCATTER_TARGET = 12;
    const uint BIND_FOG_SUNWARD_TARGET = 13;
    const uint BIND_FOG_EYE_SEEING_TARGET = 14;
    const uint BIND_FOG_LAMPS_TARGET = 15;
    const uint BIND_FOG_AIR_TARGET = 16;
    const uint BIND_FOG_AIR_SUNWARD_TARGET = 17;
    const uint BIND_FOG_SLICE_TARGET = 18;
    const uint BIND_FOG_SLICE_SUNWARD_TARGET = 19;
    const uint BIND_FOG_SEEING_TARGET = 20;

    /// How far each column's ray runs before it meets a surface, which every reader reaches through
    /// this one storage binding because none of them samples it.
    const uint BIND_FOG_COLUMN_DEPTH = 21;

    /// What each moon puts into the air along each column's ray, before its slant through the fog:
    /// one layer a moon, in `MoonDisc` order. `fogdepth.comp` writes it once a column and the
    /// scatter pass reads it once a froxel, which is the phase function evaluated once where it was
    /// evaluated sixty-four times.
    ///
    /// **The sun is not one of them.** Its irradiance and its phase are functions of the direction alone, and
    /// `fogscatter.comp` says why the trace puts both back at the pixel's own angle rather than the column's.
    const uint BIND_FOG_COLUMN_MOONS = 22;

    /// Where the sampled bindings end and the storage ones begin, and how many the set declares.
    const uint FOG_SAMPLED_COUNT = BIND_FOG_SCATTER_TARGET;
    const uint FOG_BINDING_COUNT = BIND_FOG_COLUMN_MOONS + 1;

    /// How many columns one workgroup of the integrate pass covers, on each axis.
    ///
    /// **A thread to a column there, and that is not a shape to be improved.** Front to back is the only order
    /// transmittance can be carried in, so the sixty-four slices of a column are a scan and not a fan-out, of
    /// reads and multiply-adds with no ray and no walk in it.

    const uint FOG_COLUMN_WORKGROUP = 8u;

    /// The froxels one workgroup of the scatter pass covers: two slices of a square of columns, one subgroup of 32
    /// lanes. Nearer a cube than one slice's 8 by 4, whose rays stand further apart
    /// (`docs/research/2026-12-29-gpu-pipeline.md`).
    const uint FOG_BLOCK_COLUMNS = 4u;
    const uint FOG_BLOCK_SLICES = 2u;
    const uint FOG_BLOCK_LANES = FOG_BLOCK_COLUMNS * FOG_BLOCK_COLUMNS * FOG_BLOCK_SLICES;

#ifdef RTX_HOST
    static_assert(FOG_BLOCK_LANES == 32u, "a fog block that is not one subgroup of 32 lanes");
#endif

#ifdef RTX_HOST
}
#endif

#endif
