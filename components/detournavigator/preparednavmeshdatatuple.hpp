#pragma once

#include <cstdint>
#include <tuple>

#include <Recast.h>

#include "preparednavmeshdata.hpp"
#include "recast.hpp"
#include "ref.hpp"

inline bool operator==(const rcPolyMesh& lhs, const rcPolyMesh& rhs) noexcept {
    const auto makeTuple = [](const rcPolyMesh& v) {
        using namespace DetourNavigator;
        return std::tuple(
            Span(v.verts, static_cast<std::int32_t>(getVertsLength(v))),
            Span(v.polys, static_cast<std::int32_t>(getPolysLength(v))),
            Span(v.regs, static_cast<std::int32_t>(getRegsLength(v))),
            Span(v.flags, static_cast<std::int32_t>(getFlagsLength(v))),
            Span(v.areas, static_cast<std::int32_t>(getAreasLength(v))), ArrayRef(v.bmin), ArrayRef(v.bmax), v.cs, v.ch,
            v.borderSize, v.maxEdgeError
        );
    };
    return makeTuple(lhs) == makeTuple(rhs);
}

inline bool operator==(const rcPolyMeshDetail& lhs, const rcPolyMeshDetail& rhs) noexcept {
    const auto makeTuple = [](const rcPolyMeshDetail& v) {
        using namespace DetourNavigator;
        return std::tuple(
            Span(v.meshes, static_cast<std::int32_t>(getMeshesLength(v))),
            Span(v.verts, static_cast<std::int32_t>(getVertsLength(v))),
            Span(v.tris, static_cast<std::int32_t>(getTrisLength(v)))
        );
    };
    return makeTuple(lhs) == makeTuple(rhs);
}

namespace DetourNavigator {
inline auto makeTuple(const PreparedNavMeshData& v) noexcept {
    return std::tuple(v.mUserId, v.mCellHeight, v.mCellSize, Ref(v.mPolyMesh), Ref(v.mPolyMeshDetail));
}
} // namespace DetourNavigator
