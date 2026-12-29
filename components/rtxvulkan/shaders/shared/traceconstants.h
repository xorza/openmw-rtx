#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_TRACECONSTANTS_H
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_TRACECONSTANTS_H

#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/portable.h>

#include "fields.h"

// What the trace's kernels are built from beside their shaders: the specialization constants, the
// workgroup and its tile lists, the bound on a walk, and what an instance's shader-table offset
// says. Included verbatim by both sides, for the reason `visibility.h` is.

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// The trace's specialization constants, by `constant_id`: the frame's tuple, which every kernel
    /// of the trace is handed, and which of the trace module's two stages a kernel is
    /// (`SPEC_WATER_STAGE`). `lib/variants.glsl` declares the tuple's by these names and
    /// `visibility.comp` the stage's, and the host fills one table indexed by them, so no table's
    /// order has to agree with a declaration's.
    const uint SPEC_COUNTING = 0u;
    const uint SPEC_HAS_SEA = 1u;
    const uint SPEC_HAS_MAPS = 2u;
    const uint SPEC_WATER_STAGE = 3u;
    const uint SPEC_HAS_RELIEF = 4u;
    const uint SPEC_UPSCALE_MASKS = 5u;
    const uint SPEC_COUNT = 6u;

    /// What a trace stage is pushed beside the frame block: which of the frame's bounce rays the
    /// bounce's and the landing's stages trace and light (`bounce.comp`, `landing.comp`), counting the
    /// first as nought, which the two are run once for each ray with; and the list of tiles a stage that runs a
    /// kernel a class runs over. A stage that reads neither declares no block.
    struct StageConstants
    {
        uint mRay;

        /// Which list a stage that runs a kernel a class runs over (`STAGE_LIST_SOLID`, `STAGE_LIST_PANES` and the
        /// classes after each), the class's list.
        uint mList;
    };

    /// The columns and rows of a field one workgroup of a trace stage covers (`stagePixelIn`): 32
    /// lanes, one subgroup (`SubgroupSize::ThirtyTwo`), in AMD's eight by four for ray queries on
    /// RDNA, which keeps a wave's rays near each other. **Declared as one row of `TRACE_WORKGROUP_LANES`
    /// and laid out as the tile by the lane's index**, because a pipeline asks for full subgroups only
    /// of a workgroup whose first side is a multiple of the subgroup's
    /// (`VUID-VkPipelineShaderStageCreateInfo-flags-02757`), and only full subgroups make the
    /// workgroup the one subgroup its ballots count (`bounce.comp`, `visibility.comp`).
    const uint TRACE_WORKGROUP_WIDTH = 8u;
    const uint TRACE_WORKGROUP_HEIGHT = 4u;
    const uint TRACE_WORKGROUP_LANES = TRACE_WORKGROUP_WIDTH * TRACE_WORKGROUP_HEIGHT;

#ifdef RTX_HOST
    static_assert(TRACE_WORKGROUP_LANES == 32u, "a trace workgroup that is not one subgroup of 32 lanes");
    static_assert(sizeof(StageConstants) == 8, "StageConstants must be scalar-packed on every side");
#endif

    /// How many tiles each of the stages' lists holds for a frame `width` by `height`: every
    /// workgroup a stage's dispatch over the stored layout runs (`stagePixelIn`). One statement for
    /// the host, which sizes the lists, and the shaders, which index them.
    RTX_SHADER uint stageTileCount(uint width, uint height)
    {
        return 2u * fieldGroupsAcross(width, TRACE_WORKGROUP_WIDTH)
            * ((height + TRACE_WORKGROUP_HEIGHT - 1u) / TRACE_WORKGROUP_HEIGHT);
    }

    // The landing list retains the two 16-bit coordinates of a tile list. The top two bits
    // of the row are free even at the largest frame size (checked by GBuffer).
    const uint LANDING_ROW_MASK = 0x3fffu;
    const uint LANDING_DIFFUSE = 0u;
    const uint LANDING_SHEET = 1u;
    const uint LANDING_WEIGHTED_DIFFUSE = 2u;
    const uint LANDING_SPECULAR = 3u;

    RTX_SHADER uint packLanding(uvec2 pixel, uint kind)
    {
        return pixel[0] | (pixel[1] << 16u) | (kind << 30u);
    }

    RTX_SHADER uvec2 landingPixel(uint word)
    {
        return uvec2(word & 0xffffu, (word >> 16u) & LANDING_ROW_MASK);
    }

    RTX_SHADER uint landingKind(uint word)
    {
        return word >> 30u;
    }

    RTX_SHADER bool usesBounceWeight(uint kind)
    {
        return kind >= LANDING_WEIGHTED_DIFFUSE;
    }

    /// The most turns of a trace stage's loops a pixel's walk takes before it is cut short
    /// (`FrameCounts::mWalksCut`): four times the deepest walk counted by hand — water seen through
    /// a full peel, each layer's column marched and both of the water's legs under it — which
    /// came to about five hundred while the peel stopped at `PEEL_LAYERS`. Peeling to `PEEL_DEPTH` adds
    /// 28 turns, which leaves it some 3.9 times the walk.
    const uint WALK_TURNS = 2048u;
#ifdef RTX_HOST
    static_assert(WALK_TURNS <= 0x1fffu,
        "a pending water pixel's record holds its layer in 13 bits and its turns in 16 (`STAGE_WATER_PENDING`)");
#endif

    /// What an instance's shader-table offset holds: its material's kind, `Rtx::MaterialKind`, which
    /// `SceneAcceleration::placeRow` writes and the trace reads back off a committed hit
    /// (`SceneAnswer::mKind`). **No shader table stands behind it**: the visibility trace is ray
    /// queries alone (`visibility.comp`), and the offset is the field of an instance traversal hands
    /// back that nothing else takes.
    const uint KIND_SURFACE = 0u;
    const uint KIND_TERRAIN = 1u;
    const uint KIND_WATER = 2u;

#ifdef RTX_HOST
}
#endif

#endif
