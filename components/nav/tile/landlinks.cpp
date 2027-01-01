#include "landlinks.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <components/nav/types/areatype.hpp>
#include <components/nav/types/link.hpp>

#include "agentvoxels.hpp"
#include "buildsettings.hpp"
#include "settingsutils.hpp"
#include "tilegeometry.hpp"

namespace Nav {
namespace {
/// How many times as far as from a wall the mesh ends from a corner of 60 degrees.
constexpr float sCornerReach = 2;

/// An end this near a wall stands on it, and before either side, in voxels.
constexpr float sOnWall = 0.01f;

/// Four cuts of a triangle leave seven corners, and no more than these where rounding bends an almost flat one.
using Outline = std::array<glm::vec3, 13>;

/// Cuts away what of the first `count` corners' polygon lies under `low` along `axis`, or over `-low` where `sign` is
/// negative. Answers how many corners are left.
std::size_t cut(Outline& outline, const std::size_t count, const std::int32_t axis, const float sign, const float low) {
    const Outline from = outline;
    std::size_t left = 0;
    for (std::size_t i = 0; i < count; ++i) {
        const glm::vec3& a = from[i];
        const glm::vec3& b = from[(i + 1) % count];
        const float overA = sign * a[axis] - low;
        const float overB = sign * b[axis] - low;
        if (overA >= 0) {
            outline[left++] = a;
        }
        if ((overA < 0) != (overB < 0)) {
            outline[left++] = a + (b - a) * (overA / (overA - overB));
        }
    }
    return left;
}

/// The upright strip a walker's body sweeps along the line between two places, from over its step to its head.
class Sweep {
public:
    /// What lies within `slack` of `from` is not looked at.
    Sweep(const glm::vec3& from, const glm::vec3& to, const float slack, const float low, const float high)
        : mFrom(from)
        , mLength(glm::length(glm::vec2(to) - glm::vec2(from)))
        , mSlack(slack)
        , mLow(low)
        , mHigh(high) {
        if (mLength > 0) {
            mAlong = (glm::vec2(to) - glm::vec2(from)) / mLength;
            mRise = (to.z - from.z) / mLength;
        }
        mBoxMin = glm::min(from, to) + glm::vec3(0, 0, low);
        mBoxMax = glm::max(from, to) + glm::vec3(0, 0, high);
    }

    bool meets(const std::span<const glm::vec3, 3> triangle) const {
        const glm::vec3 min = glm::min(glm::min(triangle[0], triangle[1]), triangle[2]);
        const glm::vec3 max = glm::max(glm::max(triangle[0], triangle[1]), triangle[2]);
        const bool isBeside = min.x > mBoxMax.x || min.y > mBoxMax.y || min.z > mBoxMax.z || max.x < mBoxMin.x
            || max.y < mBoxMin.y || max.z < mBoxMin.z;
        if (isBeside || mLength <= mSlack) {
            return false;
        }
        // Along the line, across it, and over it.
        Outline outline;
        for (std::size_t i = 0; i < triangle.size(); ++i) {
            const glm::vec3 way = triangle[i] - mFrom;
            const float along = glm::dot(glm::vec2(way), mAlong);
            outline[i] = { along, way.y * mAlong.x - way.x * mAlong.y, way.z - mRise * along };
        }
        std::size_t count = cut(outline, 3, 0, 1, mSlack);
        count = cut(outline, count, 0, -1, -mLength);
        count = cut(outline, count, 2, 1, mLow);
        count = cut(outline, count, 2, -1, -mHigh);
        const auto isLeft = [](const glm::vec3& corner) { return corner.y >= 0; };
        const auto isRight = [](const glm::vec3& corner) { return corner.y <= 0; };
        const auto corners = std::span(outline).first(count);
        return std::ranges::any_of(corners, isLeft) && std::ranges::any_of(corners, isRight);
    }

private:
    glm::vec3 mFrom;
    glm::vec2 mAlong{ 0, 0 };
    float mLength;
    float mRise = 0;
    float mSlack;
    float mLow;
    float mHigh;
    glm::vec3 mBoxMin;
    glm::vec3 mBoxMax;
};

bool isFree(const TileGeometry& geometry, const Sweep& sweep) {
    for (std::size_t i = 0; i < geometry.mIndices.size(); i += 3) {
        const auto getVertex = [&](const std::size_t corner) {
            return geometry.mVertices[static_cast<std::size_t>(geometry.mIndices[i + corner])];
        };
        const std::array triangle{ getVertex(0), getVertex(1), getVertex(2) };
        if (sweep.meets(triangle)) {
            return false;
        }
    }
    return true;
}
} // namespace

float getLandingReach(const GraphTile& tile, const AreaType area) {
    // A door's stays short: a walker that lands far aside crosses the doorway at a slant.
    return area == AreaType_pathgrid ? tile.getLinkReach() * sCornerReach : tile.getLinkReach();
}

std::vector<GraphLanding> landLinks(
    const GraphTile& tile,
    const TileGeometry& geometry,
    const AgentVoxels& size,
    const BuildSettings& settings
) {
    std::vector<GraphLanding> landings;
    for (const Link& link : geometry.mLinks) {
        const glm::vec3 start = toNavMeshCoordinates(settings, link.mStart);
        const glm::vec3 end = toNavMeshCoordinates(settings, link.mEnd);
        for (const auto& [here, other] : { std::pair(start, end), std::pair(end, start) }) {
            if (getTilesAround(settings, here).contains(tile.getPlace())) {
                landings.push_back({ .mEnd = here, .mOther = other, .mArea = link.mArea });
            }
        }
    }
    std::ranges::sort(landings, {}, &GraphLanding::getKey);
    const auto same = std::ranges::unique(landings, {}, &GraphLanding::getKey);
    landings.erase(same.begin(), same.end());

    const float scale = settings.mRecastScaleFactor;
    const glm::vec3& min = tile.getMin();
    const auto toGeometry
        = [&](const glm::vec3& place) { return glm::vec3(place.x - min.x, place.z - min.z, place.y) / scale; };
    const auto getAway = [](const GraphLanding& landing, const NearestPolygon& ground) {
        return glm::length(glm::vec2(ground.mPlace.x - landing.mEnd.x, ground.mPlace.z - landing.mEnd.z));
    };
    const float onWall = sOnWall * settings.mCellSize;
    const float head = static_cast<float>(size.mHeight) * settings.mCellHeight / scale;
    const auto sees = [&](const glm::vec3& end, const NearestPolygon& ground) {
        const Sweep way(toGeometry(end), toGeometry(ground.mPlace), onWall / scale, settings.mMaxClimb, head);
        return isFree(geometry, way);
    };
    std::vector<NearestPolygon> near;
    std::erase_if(landings, [&](GraphLanding& landing) {
        const float reach = getLandingReach(tile, landing.mArea);
        tile.findWithin(landing.mEnd, glm::vec3(reach, tile.getClimb(), reach), near);
        std::erase_if(near, [&](const NearestPolygon& ground) { return getAway(landing, ground) > reach; });
        if (near.empty()) {
            return true;
        }
        std::ranges::sort(near, {}, &NearestPolygon::mDistanceSquared);
        const auto seen = std::ranges::find_if(near, [&](const NearestPolygon& ground) {
            return getAway(landing, ground) <= onWall || sees(landing.mEnd, ground);
        });
        const NearestPolygon& ground = seen != near.end() ? *seen : near.front();
        const bool isTouched = getAway(landing, ground) <= tile.getLinkReach();
        if (seen == near.end()) {
            if (!isTouched) {
                return true;
            }
            landing.mSight = LandingSight::None;
        } else {
            // From ground further off the way along the link may meet a wall the link itself passes by.
            landing.mSight = isTouched || sees(landing.mOther, ground) ? LandingSight::Whole : LandingSight::EndOnly;
        }
        landing.mPolygon = ground.mPolygon;
        landing.mPlace = ground.mPlace;
        landing.mDistanceSquared = ground.mDistanceSquared;
        return false;
    });
    return landings;
}
} // namespace Nav
