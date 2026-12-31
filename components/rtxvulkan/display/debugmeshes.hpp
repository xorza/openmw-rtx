#pragma once

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include <glm/vec3.hpp>

#include <components/rtxvulkan/device/memory/buffer.hpp>

namespace Rtx {
struct DebugMesh;
} // namespace Rtx

namespace RtxVulkan {
class Batch;

/// Debug vertices in one buffer, the lines' first and the triangles' after them, and where the space they are laid
/// in begins, about the frame's origin.
struct DebugDraw {
    const Buffer* mVertices = nullptr;
    glm::vec3 mAt;
    std::uint32_t mLineCount = 0;
    std::uint32_t mTriangleCount = 0;
};

/// The debug geometry that holds still (`DebugMesh`), each in a buffer of its own from the first frame that shows it
/// to the first that does not: what a frame uploads is what arrived with it.
class DebugMeshes {
public:
    /// Uploads through `batch` the meshes of `shown` it has not, lets go of what `shown` leaves out, and appends to
    /// `draws` what draws the rest. Those point into this until the next call.
    void follow(std::span<const Rtx::DebugMesh> shown, Batch& batch, std::vector<DebugDraw>& draws);

    std::size_t getCount() const { return mKept.size(); }

private:
    struct Kept {
        Buffer mVertices;
        std::uint64_t mShownAt = 0;
    };

    std::unordered_map<std::uint64_t, Kept> mKept;

    /// How many times `follow` was called, which a mesh of the last one is told from an older one by.
    std::uint64_t mFrame = 0;
};
} // namespace RtxVulkan
