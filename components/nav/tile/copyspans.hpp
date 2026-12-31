#pragma once

#include <algorithm>
#include <cstdint>

#include <Recast.h>

namespace Nav {
/// How high the voxels of a field are counted to.
inline std::uint16_t clampToField(const std::int32_t voxel) {
    return static_cast<std::uint16_t>(std::clamp(voxel, 0, RC_SPAN_MAX_HEIGHT));
}

/// Puts the spans of `from` into `to`, an empty field with the same columns, `raised` voxels further up, and leaves out
/// what is then over its top. As `rcAddSpan` would one by one, but without its walk up each column: a field's spans are
/// in order and apart already. False where memory ran out.
bool copySpans(const rcHeightfield& from, std::int32_t raised, rcHeightfield& to);
} // namespace Nav
