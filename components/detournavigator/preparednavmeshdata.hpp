#pragma once

#include <cstddef>
#include <cstdint>

#include <Recast.h>

#include "recast.hpp"

namespace DetourNavigator
{
    struct PreparedNavMeshData
    {
        std::uint32_t mUserId = 0;
        float mCellSize = 0;
        float mCellHeight = 0;
        rcPolyMesh mPolyMesh;
        rcPolyMeshDetail mPolyMeshDetail;

        PreparedNavMeshData() noexcept;
        PreparedNavMeshData(const PreparedNavMeshData& other);

        ~PreparedNavMeshData() noexcept;

        PreparedNavMeshData& operator=(const PreparedNavMeshData& other) = delete;

        friend bool operator==(const PreparedNavMeshData& lhs, const PreparedNavMeshData& rhs) noexcept;
    };

    /// Whether the tile has no mesh: Recast found nothing to walk on in it, and Detour makes no tile of it.
    inline bool isEmpty(const PreparedNavMeshData& value) noexcept
    {
        return value.mPolyMesh.npolys == 0;
    }

    inline constexpr std::size_t getSize(const rcPolyMesh& value) noexcept
    {
        return getVertsLength(value) * sizeof(*value.verts) + getPolysLength(value) * sizeof(*value.polys)
            + getRegsLength(value) * sizeof(*value.regs) + getFlagsLength(value) * sizeof(*value.flags)
            + getAreasLength(value) * sizeof(*value.areas);
    }

    inline constexpr std::size_t getSize(const rcPolyMeshDetail& value) noexcept
    {
        return getMeshesLength(value) * sizeof(*value.meshes) + getVertsLength(value) * sizeof(*value.verts)
            + getTrisLength(value) * sizeof(*value.tris);
    }

    inline constexpr std::size_t getSize(const PreparedNavMeshData& value) noexcept
    {
        return getSize(value.mPolyMesh) + getSize(value.mPolyMeshDetail);
    }
}
