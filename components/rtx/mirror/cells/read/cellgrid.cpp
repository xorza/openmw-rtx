#include "cellgrid.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <components/common/math/math.hpp>

namespace Rtx {
glm::vec2 CellGrid::gapsTo(const glm::ivec2& cell, const glm::vec3& eye) const {
    const float low = static_cast<float>(cell.x) * mCellSize;
    const float lowY = static_cast<float>(cell.y) * mCellSize;
    return glm::vec2(
        std::max({ low - eye.x, eye.x - (low + mCellSize), 0.0f }),
        std::max({ lowY - eye.y, eye.y - (lowY + mCellSize), 0.0f })
    );
}

glm::ivec2 CellGrid::cellOf(const glm::vec3& position) const {
    return glm::ivec2(
        static_cast<std::int32_t>(std::floor(position.x / mCellSize)),
        static_cast<std::int32_t>(std::floor(position.y / mCellSize))
    );
}

bool CellGrid::withinReach(const glm::ivec2& cell, const glm::vec3& eye, const float radius) const {
    return distanceSquaredTo(cell, eye) < radius * radius;
}

float CellGrid::distanceSquaredTo(const glm::ivec2& cell, const glm::vec3& eye) const {
    return Common::length2(gapsTo(cell, eye));
}

float CellGrid::chebyshevDistanceTo(const glm::ivec2& cell, const glm::vec3& eye) const {
    const glm::vec2 gap = gapsTo(cell, eye);
    return std::max(gap.x, gap.y);
}

float CellGrid::reachOf(const LandReach& reach) const {
    // Nought hands the reach to `viewing distance`, which the settings bound only below; both
    // sources stop at the same bound, which the trace's far plane stands over.
    const float asked = reach.mCells > 0.0f ? reach.mCells * mCellSize : reach.mViewingDistance;
    return std::min(asked, LandReach::sMostCells * mCellSize);
}

bool inActiveGrid(const glm::ivec2& cell, const glm::ivec4& activeGrid) {
    return cell.x >= activeGrid.x && cell.y >= activeGrid.y && cell.x < activeGrid.z && cell.y < activeGrid.w;
}
} // namespace Rtx
