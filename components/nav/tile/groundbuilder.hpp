#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <span>
#include <vector>

#include <glm/vec3.hpp>

#include <components/nav/types/areatype.hpp>

namespace Nav {
struct TileGeometry;

struct GroundTriangle {
    AreaType mArea = AreaType_null;
    std::array<glm::vec3, 3> mVertices;
};

/// Gives equal ground the same vertices and triangle order however its parts were gathered.
class GroundBuilder {
public:
    void setGround(
        TileGeometry& geometry,
        std::span<const GroundTriangle> land,
        std::span<const GroundTriangle> objects
    );

private:
    struct Corner {
        glm::vec3 mVertex;
        std::uint32_t mIndex;
    };

    struct Triangle {
        AreaType mArea;
        std::array<std::int32_t, 3> mIndices;

        auto operator<=>(const Triangle&) const = default;
    };

    std::vector<Corner> mCorners;
    std::vector<Triangle> mTriangles;
    std::vector<std::uint32_t> mSlots;

    void addTriangles(std::span<const GroundTriangle> triangles);
};
} // namespace Nav
