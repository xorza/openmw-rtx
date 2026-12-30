#include "findpath.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

#include <DetourNavMesh.h>
#include <DetourNavMeshQuery.h>

#include <components/misc/convert.hpp>
#include <components/nav/tile/settingsutils.hpp>

#include "meshqueries.hpp"

namespace Nav {
namespace {
/// How many of its own sizes a walker is looked for a floor within.
constexpr float sFloorReach = 4;

/// A place on the mesh, in the mesh's units.
struct Stop {
    dtPolyRef mPolygon = 0;
    osg::Vec3f mPlace;
};

dtQueryFilter makeFilter(const PathRequest& request) {
    dtQueryFilter filter;
    filter.setIncludeFlags(request.mInclude);
    filter.setAreaCost(AreaType_water, request.mCosts.mWater);
    filter.setAreaCost(AreaType_door, request.mCosts.mDoor);
    filter.setAreaCost(AreaType_pathgrid, request.mCosts.mPathgrid);
    filter.setAreaCost(AreaType_ground, request.mCosts.mGround);
    return filter;
}

std::optional<Stop> findStop(
    const dtNavMeshQuery& query,
    const osg::Vec3f& place,
    const osg::Vec3f& halfExtents,
    const dtQueryFilter& filter
) {
    Stop stop;
    const dtStatus status
        = query.findNearestPoly(place.ptr(), halfExtents.ptr(), &filter, &stop.mPolygon, stop.mPlace.ptr());
    if (dtStatusFailed(status) || stop.mPolygon == 0) {
        return std::nullopt;
    }
    return stop;
}

/// The polygons from `from` as near to `to` as the search gets, in `buffer`. None where it fails.
std::span<const dtPolyRef> findPolygons(
    const dtNavMeshQuery& query,
    const Stop& from,
    const Stop& to,
    const dtQueryFilter& filter,
    std::vector<dtPolyRef>& buffer
) {
    std::int32_t count = 0;
    const dtStatus status = query.findPath(
        from.mPolygon, to.mPolygon, from.mPlace.ptr(), to.mPlace.ptr(), &filter, buffer.data(), &count,
        static_cast<std::int32_t>(buffer.size())
    );
    return { buffer.data(), dtStatusSucceed(status) ? static_cast<std::size_t>(count) : 0 };
}

/// Adds the corners of the way over `polygons` to `path`, but for the first where that is the last way's end.
bool addCorners(
    MeshQueries& queries,
    const BuildSettings& settings,
    const osg::Vec3f& from,
    const osg::Vec3f& to,
    const std::span<const dtPolyRef> polygons,
    std::vector<osg::Vec3f>& path
) {
    std::int32_t count = 0;
    const dtStatus status = queries.mWhole.findStraightPath(
        from.ptr(), to.ptr(), polygons.data(), static_cast<std::int32_t>(polygons.size()), queries.mCorners.data(),
        nullptr, nullptr, &count, static_cast<std::int32_t>(queries.mCorners.size() / 3),
        DT_STRAIGHTPATH_AREA_CROSSINGS | DT_STRAIGHTPATH_ALL_CROSSINGS
    );
    if (dtStatusFailed(status)) {
        return false;
    }
    for (std::size_t i = path.empty() ? 0 : 1; std::cmp_less(i, count); ++i) {
        path.push_back(fromNavMeshCoordinates(settings, Misc::Convert::makeOsgVec3f(&queries.mCorners[3 * i])));
    }
    return true;
}

bool isOverPathgrid(const dtNavMesh& mesh, const std::span<const dtPolyRef> polygons) {
    return std::ranges::any_of(polygons, [&](const dtPolyRef polygon) {
        std::uint8_t area = AreaType_null;
        return dtStatusSucceed(mesh.getPolyArea(polygon, &area)) && area == AreaType_pathgrid;
    });
}

/// `findPath`, with what it found until it failed left in `path`.
FoundPath search(
    MeshQueries& queries,
    const BuildSettings& settings,
    const osg::Vec3f& halfExtents,
    const PathRequest& request,
    std::vector<osg::Vec3f>& path
) {
    const dtNavMesh& mesh = *queries.mWhole.getAttachedNavMesh();
    const dtQueryFilter filter = makeFilter(request);
    const osg::Vec3f reach = toNavMeshCoordinates(settings, halfExtents) * sFloorReach;
    const std::optional<Stop> start
        = findStop(queries.mWhole, toNavMeshCoordinates(settings, request.mStart), reach, filter);
    if (!start.has_value()) {
        return { .mStatus = Status::StartPolygonNotFound };
    }
    const float tolerance = toNavMeshCoordinates(settings, request.mEndTolerance);
    const osg::Vec3f goal = toNavMeshCoordinates(settings, request.mEnd);
    const std::optional<Stop> end
        = findStop(queries.mWhole, goal, reach + osg::Vec3f(tolerance, tolerance, tolerance), filter);
    if (!end.has_value()) {
        return { .mStatus = Status::EndPolygonNotFound };
    }

    const auto isInReach = [&](const Stop& stop) {
        return queries.mIslands.areJoined(mesh, start->mPolygon, stop.mPolygon, request.mInclude);
    };
    const bool isEndInReach = isInReach(*end);
    if (!isEndInReach && request.mReach == Reach::Goal) {
        return { .mStatus = Status::PartialPath };
    }
    Stop at = *start;
    bool overPathgrid = false;
    for (const osg::Vec3f& checkpoint : request.mCheckpoints) {
        const std::optional<Stop> next
            = findStop(queries.mWhole, toNavMeshCoordinates(settings, checkpoint), reach, filter);
        if (!next.has_value() || !isInReach(*next)) {
            continue;
        }
        const std::span<const dtPolyRef> polygons = findPolygons(queries.mWhole, at, *next, filter, queries.mPolygons);
        if (polygons.empty() || polygons.back() != next->mPolygon) {
            continue;
        }
        if (!addCorners(queries, settings, at.mPlace, next->mPlace, polygons, path)) {
            return { .mStatus = Status::FindStraightPathFailed };
        }
        overPathgrid |= isOverPathgrid(mesh, polygons);
        at = *next;
    }

    const std::span<const dtPolyRef> polygons
        = findPolygons(isEndInReach ? queries.mWhole : queries.mNearest, at, *end, filter, queries.mPolygons);
    if (polygons.empty()) {
        return { .mStatus = Status::FindPathOverPolygonsFailed };
    }
    const bool isReached = polygons.back() == end->mPolygon;
    if (!isReached && request.mReach == Reach::Goal) {
        return { .mStatus = Status::PartialPath };
    }

    osg::Vec3f target;
    if (dtStatusFailed(queries.mWhole.closestPointOnPoly(polygons.back(), goal.ptr(), target.ptr(), nullptr))) {
        return { .mStatus = Status::TargetPolygonNotFound };
    }
    if (!addCorners(queries, settings, at.mPlace, target, polygons, path)) {
        return { .mStatus = Status::FindStraightPathFailed };
    }
    return { .mStatus = isReached ? Status::Success : Status::PartialPath,
        .mOverPathgrid = overPathgrid || isOverPathgrid(mesh, polygons) };
}
} // namespace

FoundPath findPath(
    MeshQueries& queries,
    const BuildSettings& settings,
    const osg::Vec3f& halfExtents,
    const PathRequest& request,
    std::vector<osg::Vec3f>& path
) {
    path.clear();
    const FoundPath found = search(queries, settings, halfExtents, request, path);
    const bool isAnswer = found.mStatus == Status::Success
        || (found.mStatus == Status::PartialPath && request.mReach == Reach::Nearest);
    if (!isAnswer) {
        path.clear();
    }
    return found;
}
} // namespace Nav
