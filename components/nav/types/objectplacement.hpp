#pragma once

#include <cstdint>

namespace Nav {
/// Whether an object stands where the content placed it as the navigator is handed it. One the content did not
/// make, or a script, a door's swing or a save left elsewhere, is `Moved`, and no tile that holds it is kept
/// (`TileGeometry::mHoldsMoved`).
enum class ObjectPlacement : std::uint8_t {
    Placed,
    Moved,
};
} // namespace Nav
