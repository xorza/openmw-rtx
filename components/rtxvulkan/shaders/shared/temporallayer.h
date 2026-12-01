#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_TEMPORALLAYER_H
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_TEMPORALLAYER_H

#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/portable.h>
#include <components/rtx/shaders/storageformat.h>

#include "accumulate.h"

// What a layer's temporal filter needs: the glossy filter's over `CHANNEL_SPECULAR` (`specular.comp`) and the
// pane filter's over `CHANNEL_PANE` (`pane.comp`), each a temporal accumulator its module says the shape of.
// **One binding list, since one pass dispatches both** (`TemporalLayerPass`). Included verbatim by both sides,
// for the reason `visibility.h` is.
//
// **The mean in halves, rounded at random at every store, and its frame count in the fourth
// channel.** A half store rounds toward nought on this device, so a running mean stored as it is
// falls a little at every store: measured on a metal floor, sixteen frames stood 0.13 to 0.2% under
// the average of the same frames. Rounded at random first (`roundedToHalf`), every store is exact and
// the mean's expected value is the average, at the noise of half a step. One texel, so a tap is one
// fetch. The history clamp holds it in place (`historyclamp.comp`).

#define TEMPORAL_LAYER_MEAN STORAGE_RGBA16F

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// Where a layer's filter binds what it reads and writes in set 0, and how many there are: what was
    /// traced for the layer, the surface and the motion it stands on (the solid's for the glossy filter, the
    /// nearest layer's own for the pane's), the frame before's surface, which the history belongs to
    /// (`GBuffer::getHeld`), and the means and the fast means, before and after.
    const uint TEMPORAL_LAYER_BIND_SAMPLED = 0;
    const uint TEMPORAL_LAYER_BIND_SURFACE = 1;
    const uint TEMPORAL_LAYER_BIND_MOTION = 2;
    const uint TEMPORAL_LAYER_BIND_HELD_SURFACE = 3;
    const uint TEMPORAL_LAYER_BIND_MEAN_BEFORE = 4;
    const uint TEMPORAL_LAYER_BIND_MEAN = 5;
    const uint TEMPORAL_LAYER_BIND_FAST_BEFORE = 6;
    const uint TEMPORAL_LAYER_BIND_FAST_BLENDED = 7;
    const uint TEMPORAL_LAYER_BINDINGS = 8;

    /// Threads along each edge of a layer filter's workgroup.
    const uint TEMPORAL_LAYER_WORKGROUP = 8;

    /// What a layer's filter is handed: the history's record, and the longest history it keeps, in frames,
    /// `LAYER_HISTORY_SECONDS` at this frame's rate and `ACCUMULATE_FRAMES` at the most (`Rtx::HistoryLength`),
    /// as the accumulator is handed its own (`AccumulateConstants::mHistoryFrames`).
    struct TemporalLayerConstants
    {
        HistoryConstants mHistory;
        float mHistoryFrames;
    };

#ifdef RTX_HOST
    static_assert(sizeof(TemporalLayerConstants) == 228, "TemporalLayerConstants must be scalar-packed on every side");
#endif

#ifdef RTX_HOST
}
#endif

#endif
