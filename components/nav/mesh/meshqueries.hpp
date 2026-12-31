#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include <glm/vec3.hpp>
#include <osg/Vec3f>

#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/graph/polygonref.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/reach.hpp>

#include "pathrequest.hpp"

namespace Nav {
struct DetourSettings;
class Islands;
class TileGraph;

/// What a mesh is asked, in the game's units, and the memory it is asked in, kept from one question to the next.
///
/// A question starts where the mesh is nearest to its start, within the reach it is given.
class MeshQueries {
public:
    /// Of `graph`, whose islands are `islands`. Both outlive this.
    MeshQueries(
        const TileGraph& graph,
        Islands& islands,
        const DetourSettings& settings,
        const BuildSettings& buildSettings
    );
    ~MeshQueries() = default;

    MeshQueries(const MeshQueries&) = delete;
    MeshQueries& operator=(const MeshQueries&) = delete;

    /// Fills `path` with the way `request` asks for, for a walker of `halfExtents`: with nothing where it has no
    /// answer.
    FoundPath findPath(const osg::Vec3f& halfExtents, const PathRequest& request, std::vector<osg::Vec3f>& path);

    /// The last place a straight line from `start` to `end` gets to.
    std::optional<osg::Vec3f> raycast(
        const osg::Vec3f& halfExtents,
        const osg::Vec3f& start,
        const osg::Vec3f& end,
        Flags include
    ) const;

    /// The place nearest to `place`, no further off than `reach`.
    std::optional<osg::Vec3f> findNearest(const osg::Vec3f& place, const osg::Vec3f& reach, Flags include) const;

    /// A place that can be got to within `radius` of `start`, any as likely as another. `random` answers from nought
    /// to one.
    std::optional<osg::Vec3f> findRandomNear(
        const osg::Vec3f& halfExtents,
        const osg::Vec3f& start,
        float radius,
        Flags include,
        float (*random)()
    );

    /// Whether one that may use `include` gets from polygon `from` to polygon `to`, which are both open to it.
    bool areJoined(PolygonRef from, PolygonRef to, Flags include);

    /// How many polygons the last search looked at that was for a goal in reach, or for the nearest place to one out of
    /// it.
    std::size_t countNodes(Reach reach) const;

    const TileGraph& getGraph() const { return mGraph; }

private:
    const TileGraph& mGraph;
    Islands& mIslands;
    const BuildSettings mBuildSettings;

    /// The search for a goal that can be got to.
    GraphSearch mWhole;

    /// The search for the nearest place to one that cannot, which visits all it may: a shorter one.
    GraphSearch mNearest;

    std::vector<PolygonRef> mPolygons;
    std::vector<glm::vec3> mCorners;

    /// `findPath`, with what it found until it failed left in `path`.
    FoundPath search(const osg::Vec3f& halfExtents, const PathRequest& request, std::vector<osg::Vec3f>& path);

    /// Adds the corners of the way over `polygons` to `path`, but for the first where that is the last way's end.
    bool addCorners(
        const glm::vec3& from,
        const glm::vec3& to,
        std::span<const PolygonRef> polygons,
        std::vector<osg::Vec3f>& path
    );

    bool isOverPathgrid(std::span<const PolygonRef> polygons) const;
};
} // namespace Nav
