#include "meshqueries.hpp"

#include <algorithm>

#include <components/nav/graph/searchfilter.hpp>
#include <components/nav/graph/tilegraph.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/status.hpp>

#include "detoursettings.hpp"
#include "islands.hpp"

namespace Nav {
namespace {
constexpr std::size_t sNearestNodes = 1024;

/// How many of its own sizes a walker is looked for a floor within.
constexpr float sFloorReach = 4;
} // namespace

MeshQueries::MeshQueries(
    const TileGraph& graph,
    Islands& islands,
    const DetourSettings& settings,
    const BuildSettings& buildSettings
)
    : mGraph(graph)
    , mIslands(islands)
    , mBuildSettings(buildSettings)
    , mWhole(graph, static_cast<std::size_t>(settings.mMaxNavMeshQueryNodes))
    , mNearest(graph, sNearestNodes)
    , mPolygons(settings.mMaxPolygonPathSize)
    , mCorners(settings.mMaxSmoothPathSize) {}

FoundPath MeshQueries::findPath(
    const osg::Vec3f& halfExtents,
    const PathRequest& request,
    std::vector<osg::Vec3f>& path
) {
    path.clear();
    const FoundPath found = search(halfExtents, request, path);
    const bool isAnswer = found.mStatus == Status::Success
        || (found.mStatus == Status::PartialPath && request.mReach == Reach::Nearest);
    if (!isAnswer) {
        path.clear();
    }
    return found;
}

std::optional<osg::Vec3f> MeshQueries::raycast(
    const osg::Vec3f& halfExtents,
    const osg::Vec3f& start,
    const osg::Vec3f& end,
    const Flags include
) const {
    const SearchFilter filter(include);
    const osg::Vec3f from = toNavMeshCoordinates(mBuildSettings, start);
    const std::optional<GraphPlace> on
        = mWhole.findNearest(from, toNavMeshCoordinates(mBuildSettings, halfExtents), filter);
    if (!on.has_value()) {
        return std::nullopt;
    }
    const std::optional<osg::Vec3f> last = mWhole.raycast(
        { .mPolygon = on->mPolygon, .mPlace = from }, toNavMeshCoordinates(mBuildSettings, end), filter
    );
    return last.has_value() ? std::optional(fromNavMeshCoordinates(mBuildSettings, *last)) : std::nullopt;
}

std::optional<osg::Vec3f> MeshQueries::findNearest(
    const osg::Vec3f& place,
    const osg::Vec3f& reach,
    const Flags include
) const {
    const std::optional<GraphPlace> nearest = mWhole.findNearest(
        toNavMeshCoordinates(mBuildSettings, place), toNavMeshCoordinates(mBuildSettings, reach), SearchFilter(include)
    );
    return nearest.has_value() ? std::optional(fromNavMeshCoordinates(mBuildSettings, nearest->mPlace)) : std::nullopt;
}

std::optional<osg::Vec3f> MeshQueries::findRandomNear(
    const osg::Vec3f& halfExtents,
    const osg::Vec3f& start,
    const float radius,
    const Flags include,
    float (*const random)()
) {
    const SearchFilter filter(include);
    const osg::Vec3f from = toNavMeshCoordinates(mBuildSettings, start);
    const std::optional<GraphPlace> on
        = mWhole.findNearest(from, toNavMeshCoordinates(mBuildSettings, halfExtents), filter);
    if (!on.has_value()) {
        return std::nullopt;
    }
    const std::optional<osg::Vec3f> found = mWhole.findRandomNear(
        { .mPolygon = on->mPolygon, .mPlace = from }, toNavMeshCoordinates(mBuildSettings, radius), filter, random
    );
    return found.has_value() ? std::optional(fromNavMeshCoordinates(mBuildSettings, *found)) : std::nullopt;
}

bool MeshQueries::areJoined(const PolygonRef from, const PolygonRef to, const Flags include) {
    return mIslands.areJoined(mGraph, from, to, include);
}

std::size_t MeshQueries::countNodes(const Reach reach) const {
    return (reach == Reach::Goal ? mWhole : mNearest).countNodes();
}

FoundPath MeshQueries::search(
    const osg::Vec3f& halfExtents,
    const PathRequest& request,
    std::vector<osg::Vec3f>& path
) {
    const SearchFilter filter(request.mInclude, request.mCosts);
    const osg::Vec3f reach = toNavMeshCoordinates(mBuildSettings, halfExtents) * sFloorReach;
    const std::optional<GraphPlace> start
        = mWhole.findNearest(toNavMeshCoordinates(mBuildSettings, request.mStart), reach, filter);
    if (!start.has_value()) {
        return { .mStatus = Status::StartPolygonNotFound };
    }
    const float tolerance = toNavMeshCoordinates(mBuildSettings, request.mEndTolerance);
    const osg::Vec3f goal = toNavMeshCoordinates(mBuildSettings, request.mEnd);
    const std::optional<GraphPlace> end
        = mWhole.findNearest(goal, reach + osg::Vec3f(tolerance, tolerance, tolerance), filter);
    if (!end.has_value()) {
        return { .mStatus = Status::EndPolygonNotFound };
    }

    const auto isInReach
        = [&](const GraphPlace& stop) { return areJoined(start->mPolygon, stop.mPolygon, request.mInclude); };
    const bool isEndInReach = isInReach(*end);
    if (!isEndInReach && request.mReach == Reach::Goal) {
        return { .mStatus = Status::PartialPath };
    }
    GraphPlace at = *start;
    bool overPathgrid = false;
    for (const osg::Vec3f& checkpoint : request.mCheckpoints) {
        const std::optional<GraphPlace> next
            = mWhole.findNearest(toNavMeshCoordinates(mBuildSettings, checkpoint), reach, filter);
        if (!next.has_value() || !isInReach(*next)) {
            continue;
        }
        const std::span<const PolygonRef> polygons = mWhole.findPath(at, *next, filter, mPolygons);
        if (polygons.empty() || polygons.back() != next->mPolygon) {
            continue;
        }
        if (!addCorners(at.mPlace, next->mPlace, polygons, path)) {
            return { .mStatus = Status::FindStraightPathFailed };
        }
        overPathgrid |= isOverPathgrid(polygons);
        at = *next;
    }

    const std::span<const PolygonRef> polygons
        = (isEndInReach ? mWhole : mNearest).findPath(at, *end, filter, mPolygons);
    if (polygons.empty()) {
        return { .mStatus = Status::FindPathOverPolygonsFailed };
    }
    const bool isReached = polygons.back() == end->mPolygon;
    if (!isReached && request.mReach == Reach::Goal) {
        return { .mStatus = Status::PartialPath };
    }

    const osg::Vec3f target = mWhole.getNearestOn(polygons.back(), goal);
    if (!addCorners(at.mPlace, target, polygons, path)) {
        return { .mStatus = Status::FindStraightPathFailed };
    }
    return { .mStatus = isReached ? Status::Success : Status::PartialPath,
        .mOverPathgrid = overPathgrid || isOverPathgrid(polygons) };
}

bool MeshQueries::addCorners(
    const osg::Vec3f& from,
    const osg::Vec3f& to,
    const std::span<const PolygonRef> polygons,
    std::vector<osg::Vec3f>& path
) {
    const std::size_t count = mWhole.findCorners(from, to, polygons, mCorners);
    for (std::size_t i = path.empty() ? 0 : 1; i < count; ++i) {
        path.push_back(fromNavMeshCoordinates(mBuildSettings, mCorners[i]));
    }
    return count > 0;
}

bool MeshQueries::isOverPathgrid(const std::span<const PolygonRef> polygons) const {
    return std::ranges::any_of(polygons, [&](const PolygonRef polygon) {
        return mWhole.getArea(polygon) == AreaType_pathgrid;
    });
}
} // namespace Nav
