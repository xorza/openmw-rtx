#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_STAGETILES_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_STAGETILES_GLSL

// The lists a stage runs over, for the trace's modules, which bind them in the channels' set, and for the
// split blend, which runs over the water's list once the cascade has composed the frame.
//
// **The includer says where the lists are bound** (`STAGE_TILES_AT`): the channels' set for the trace's modules
// and a pass's own for a pass after them, which binds none of the trace's stage images.

#include "gbuffer.h"

#ifndef STAGE_TILES_AT
#error "the includer names the lists' set and binding as STAGE_TILES_AT"
#endif

/// The tiles the later stages run over, which the trace appends, and the pixels the landing's stage runs
/// over, which the bounce's appends (`STAGE_TILES`): each tile list's count in its indirect dispatch's `x`,
/// which the frame's `GBuffer::begin` sets to nought, and each tile list `stageTileCount` long; each
/// bounce ray's landings counted in its word beside, and their array a pixel of the frame long.
layout(STAGE_TILES_AT, std430) buffer StageTiles
{
    uvec4 mDispatches[STAGE_DISPATCHES];

    /// For each bounce ray, in `x`, how many landings are listed from the end, and in `y`, how many
    /// workgroups both runs take (`appendLandings`).
    uvec2 mLandedApart[MAX_BOUNCE_RAYS];
    uint mTiles[];
}
stageTiles;

#endif
