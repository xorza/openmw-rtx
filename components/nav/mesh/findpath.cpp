#include "findpath.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <optional>
#include <span>

#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/polygonref.hpp>
#include <components/nav/graph/searchfilter.hpp>
#include <components/nav/tile/settingsutils.hpp>

#include "meshqueries.hpp"

namespace Nav {
namespace {
/// How many of its own sizes a walker is looked for a floor within.
constexpr float sFloorReach = 4;

/// Adds the corners of the way over `polygons` to `path`, but for the first where that is the last way's end.
bool addCorners(
    MeshQueries& queries,
    const BuildSettings& settings,
    const osg::Vec3f& from,
    const osg::Vec3f& to,
    const std::span<const PolygonRef> polygons,
    std::vector<osg::Vec3f>& path
) {
    const std::size_t count = queries.mWhole.findCorners(from, to, polygons, queries.mCorners);
    for (std::size_t i = path.empty() ? 0 : 1; i < count; ++i) {
        path.push_back(fromNavMeshCoordinates(settings, queries.mCorners[i]));
    }
    return count > 0;
}

bool isOverPathgrid(const GraphSearch& search, const std::span<const PolygonRef> polygons) {
    return std::ranges::any_of(polygons, [&](const PolygonRef polygon) {
        return search.getArea(polygon) == AreaType_pathgrid;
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
    const SearchFilter filter(request.mInclude, request.mCosts);
    const osg::Vec3f reach = toNavMeshCoordinates(settings, halfExtents) * sFloorReach;
    const std::optional<GraphPlace> start
        = queries.mWhole.findNearest(toNavMeshCoordinates(settings, request.mStart), reach, filter);
    if (!start.has_value()) {
        return { .mStatus = Status::StartPolygonNotFound };
    }
    const float tolerance = toNavMeshCoordinates(settings, request.mEndTolerance);
    const osg::Vec3f goal = toNavMeshCoordinates(settings, request.mEnd);
    const std::optional<GraphPlace> end
        = queries.mWhole.findNearest(goal, reach + osg::Vec3f(tolerance, tolerance, tolerance), filter);
    if (!end.has_value()) {
        return { .mStatus = Status::EndPolygonNotFound };
    }

    const auto isInReach = [&](const GraphPlace& stop) {
        return queries.mIslands.areJoined(queries.mGraph, start->mPolygon, stop.mPolygon, request.mInclude);
    };
    const bool isEndInReach = isInReach(*end);
    if (!isEndInReach && request.mReach == Reach::Goal) {
        return { .mStatus = Status::PartialPath };
    }
    GraphPlace at = *start;
    bool overPathgrid = false;
    for (const osg::Vec3f& checkpoint : request.mCheckpoints) {
        const std::optional<GraphPlace> next
            = queries.mWhole.findNearest(toNavMeshCoordinates(settings, checkpoint), reach, filter);
        if (!next.has_value() || !isInReach(*next)) {
            continue;
        }
        const std::span<const PolygonRef> polygons = queries.mWhole.findPath(at, *next, filter, queries.mPolygons);
        if (polygons.empty() || polygons.back() != next->mPolygon) {
            continue;
        }
        if (!addCorners(queries, settings, at.mPlace, next->mPlace, polygons, path)) {
            return { .mStatus = Status::FindStraightPathFailed };
        }
        overPathgrid |= isOverPathgrid(queries.mWhole, polygons);
        at = *next;
    }

    const std::span<const PolygonRef> polygons
        = (isEndInReach ? queries.mWhole : queries.mNearest).findPath(at, *end, filter, queries.mPolygons);
    if (polygons.empty()) {
        return { .mStatus = Status::FindPathOverPolygonsFailed };
    }
    const bool isReached = polygons.back() == end->mPolygon;
    if (!isReached && request.mReach == Reach::Goal) {
        return { .mStatus = Status::PartialPath };
    }

    const osg::Vec3f target = queries.mWhole.getNearestOn(polygons.back(), goal);
    if (!addCorners(queries, settings, at.mPlace, target, polygons, path)) {
        return { .mStatus = Status::FindStraightPathFailed };
    }
    return { .mStatus = isReached ? Status::Success : Status::PartialPath,
        .mOverPathgrid = overPathgrid || isOverPathgrid(queries.mWhole, polygons) };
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
