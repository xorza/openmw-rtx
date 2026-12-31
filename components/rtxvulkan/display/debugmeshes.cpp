#include "debugmeshes.hpp"

#include <cassert>
#include <utility>

#include <components/rtx/frame/debuglines.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>

namespace RtxVulkan {
void DebugMeshes::follow(const std::span<const Rtx::DebugMesh> shown, Batch& batch, std::vector<DebugDraw>& draws) {
    ++mFrame;

    for (const Rtx::DebugMesh& mesh : shown) {
        assert(!mesh.mVertices.empty() && "a mesh of nothing");
        assert(mesh.mLineCount <= mesh.mVertices.size());

        const auto [found, arrived] = mKept.try_emplace(mesh.mId);
        Kept& kept = found->second;
        if (arrived) {
            kept.mVertices = uploadBuffer(batch, mesh.mVertices, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, "debug mesh");
        }
        assert(kept.mShownAt != mFrame && "a mesh shown twice in one frame");
        assert(kept.mVertices.getSize() == mesh.mVertices.size_bytes() && "a mesh that did not hold still");
        kept.mShownAt = mFrame;

        draws.push_back(
            DebugDraw{
                .mVertices = &kept.mVertices,
                .mAt = mesh.mAt,
                .mLineCount = mesh.mLineCount,
                .mTriangleCount = static_cast<std::uint32_t>(mesh.mVertices.size()) - mesh.mLineCount,
            }
        );
    }

    std::erase_if(mKept, [this](const auto& entry) { return entry.second.mShownAt != mFrame; });
}
} // namespace RtxVulkan
