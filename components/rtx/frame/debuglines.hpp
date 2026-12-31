#pragma once

#include <cstdint>
#include <span>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace Rtx {
/// One vertex of a debug line or triangle: where, about the frame's origin (`SceneOrigin::about`) as the
/// frame's own eye is, and what colour — with its alpha, display-referred, as the game's own debug drawers
/// paint them.
struct DebugVertex {
    glm::vec3 mPosition;
    glm::vec4 mColour;

    /// The part of the alpha left where the world stands in front: nought for what a wall hides whole.
    float mHidden = 0.0f;
};

/// Debug geometry that holds still, which the renderer keeps from the first frame that shows it to the first that does
/// not: a frame that took a town's navmesh whole spent 7 ms on it.
struct DebugMesh {
    /// Which it is: the same number is the same vertices for as long as it is shown, and geometry that changed or
    /// moved is another one.
    std::uint64_t mId = 0;

    /// Where the space its vertices are laid in begins, about the frame's origin.
    glm::vec3 mAt;

    /// The lines' vertices, `mLineCount` of them, and the triangles' after them.
    std::span<const DebugVertex> mVertices;
    std::uint32_t mLineCount = 0;
};

/// What the game's debug modes drew this frame — the navmesh, the pathgrid, the actors' paths,
/// the recast mesh, the collision shapes — as the lines and triangles a ray cannot meet, for a
/// pass to draw over the picture. Spans the caller's own lists for the length of the call, and
/// empty on every frame no mode is on, which is nearly every frame.
struct DebugLines {
    std::span<const DebugVertex> mLines{};
    std::span<const DebugVertex> mTriangles{};
    std::span<const DebugMesh> mMeshes{};

    bool empty() const { return mLines.empty() && mTriangles.empty() && mMeshes.empty(); }
};
} // namespace Rtx
