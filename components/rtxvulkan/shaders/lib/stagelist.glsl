#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_STAGELIST_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_STAGELIST_GLSL

// Which tile a workgroup of a dispatch over a stage's list runs, and which pixel an invocation of it stands
// for: for the trace's stages, which ask both by the frame they were pushed (`stage.glsl`), and for the split
// blend. A compute module's, which has a workgroup; the lists are bound where its includer said
// (`stagetiles.glsl`).

#include "shared/fields.h"
#include "shared/traceconstants.h"
#include "gbuffer.h"

#include "pixels.glsl"
#include "stagetiles.glsl"

/// The pixel this invocation of a stage stands for in the workgroup `tile` of the stored layout of a frame
/// `width` by `height`, numbered `number`, or false where it stands for none.
///
/// **Over the stored image, a workgroup inside one field** (`fieldGroupsAcross`): the first half of the
/// groups across covers the first field's half and the rest the second's, each in whole groups, so the last
/// column and row of them run past it, and a frame of an odd width leaves a slot a row that holds no pixel.
bool stagePixelIn(uvec2 tile, uint width, uint height, uint number, out uvec2 pixel)
{
    const uint halfColumns = fieldColumns(width);
    const uint halfGroups = fieldGroupsAcross(width, TRACE_WORKGROUP_WIDTH);
    const uint side = tile.x >= halfGroups ? 1u : 0u;
    const uvec2 local
        = uvec2(gl_LocalInvocationIndex % TRACE_WORKGROUP_WIDTH, gl_LocalInvocationIndex / TRACE_WORKGROUP_WIDTH);
    const uint across = (tile.x - side * halfGroups) * TRACE_WORKGROUP_WIDTH + local.x;
    const uint down = tile.y * TRACE_WORKGROUP_HEIGHT + local.y;
    pixel = pixelOf(uvec2(side * halfColumns + across, down), fieldSwapOf(number), width);
    return across < halfColumns && down < height && pixel.x < width;
}

/// Which workgroup of a dispatch over a list this is, counted along its rows (`growDispatch`).
uint listedGroup()
{
    return gl_WorkGroupID.y * STAGE_DISPATCH_ROW + gl_WorkGroupID.x;
}

/// The tile of `list` (`STAGE_LIST_*`) this workgroup of a stage dispatched over the list runs, each list
/// `capacity` tiles long (`stageTileCount`), or false past the list's end, where the last row runs out.
bool listedTileOf(uint list, uint capacity, out uvec2 tile)
{
    const uint slot = listedGroup();
    const bool listed = slot < stageTiles.mDispatches[list].w;
    const uint word = listed ? stageTiles.mTiles[list * capacity + slot] : 0u;
    tile = uvec2(word & 0xffffu, word >> 16u);
    return listed;
}

#endif
