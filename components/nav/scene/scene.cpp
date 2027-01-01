#include "scene.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <tuple>

#include <boost/geometry/geometry.hpp> // IWYU pragma: keep: the strategies the R-tree's queries instantiate
#include <glm/vec2.hpp>

#include <components/convert/convert.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilebounds.hpp>

namespace Nav {
namespace {
constexpr std::int32_t sEverywhere = std::numeric_limits<std::int32_t>::max();

/// A number of `stamp`'s that sums of others are not likely to come to (splitmix64's last step).
std::uint64_t mix(std::uint64_t stamp) {
    stamp = (stamp ^ (stamp >> 30)) * 0xbf58476d1ce4e5b9u;
    stamp = (stamp ^ (stamp >> 27)) * 0x94d049bb133111ebu;
    return stamp ^ (stamp >> 31);
}

bool isBefore(const Link& lhs, const Link& rhs) {
    return std::tie(lhs.mStart, lhs.mEnd, lhs.mArea) < std::tie(rhs.mStart, rhs.mEnd, rhs.mArea);
}
} // namespace

Scene::Scene(const BuildSettings& settings, const std::chrono::nanoseconds restTime)
    : mSettings(settings)
    , mRestTime(restTime) {}

void SceneEdit::add(
    const ObjectId id,
    const ObjectShape& shape,
    const btTransform& transform,
    const ObjectPlacement placement
) {
    // Ahead of the change, as a shape the navigator does not take throws.
    Scene::collectParts(shape, transform, mScene.mScratch);
    remove(id);

    Scene::Object& object = mScene.mObjects[id];
    object.mShape = shape;
    object.mParts = mScene.mScratch;
    object.mTiles = mScene.findTiles(object.mParts);
    object.mPlacement = placement;
    object.mStamp = ++mScene.mStamps;
    if (!object.mTiles.isEmpty()) {
        mScene.mIndex.insert(Scene::makeIndexValue(object));
        mScene.mChanged.push_back(object.mTiles);
    }
}

void SceneEdit::move(const ObjectId id, const btTransform& transform) {
    const auto found = mScene.mObjects.find(id);
    if (found == mScene.mObjects.end()) {
        return;
    }
    Scene::Object& object = found->second;
    std::vector<ShapePart>& told = mScene.mScratch;
    Scene::collectParts(object.mShape, transform, told);

    const bool stirs = !object.mTold.empty();
    if (told == object.mParts) {
        if (stirs) {
            object.mTold.clear();
            std::erase(mScene.mStirring, &object);
        }
    } else if (told != object.mTold) {
        object.mTold = told;
        object.mSeenAt.reset();
        if (!stirs) {
            mScene.mStirring.push_back(&object);
        }
    }
}

void SceneEdit::remove(const ObjectId id) {
    const auto found = mScene.mObjects.find(id);
    if (found == mScene.mObjects.end()) {
        return;
    }
    Scene::Object& object = found->second;
    if (!object.mTiles.isEmpty()) {
        mScene.mIndex.remove(Scene::makeIndexValue(object));
        mScene.mChanged.push_back(object.mTiles);
    }
    if (!object.mTold.empty()) {
        std::erase(mScene.mStirring, &object);
    }
    mScene.mObjects.erase(found);
    setLinks(id, {});
}

void SceneEdit::setLinks(const ObjectId owner, const std::span<const Link> links) {
    const auto noteChange = [&](const Scene::PlacedLink& link) {
        mScene.mChanged.push_back(link.mStart);
        if (!(link.mEnd == link.mStart)) {
            mScene.mChanged.push_back(link.mEnd);
        }
    };
    if (const auto found = mScene.mLinks.find(owner); found != mScene.mLinks.end()) {
        if (std::ranges::equal(found->second, links, {}, &Scene::PlacedLink::mLink)) {
            return;
        }
        std::ranges::for_each(found->second, noteChange);
        mScene.mLinks.erase(found);
    }
    if (links.empty()) {
        return;
    }
    std::vector<Scene::PlacedLink>& placed = mScene.mLinks[owner];
    placed.reserve(links.size());
    for (const Link& link : links) {
        const auto getTiles = [&](const osg::Vec3f& place) {
            return getTilesAround(mScene.mSettings, toNavMeshCoordinates(mScene.mSettings, place));
        };
        placed.push_back({ .mStart = getTiles(link.mStart), .mEnd = getTiles(link.mEnd), .mLink = link });
    }
    std::ranges::for_each(placed, noteChange);
}

void SceneEdit::addHeights(const osg::Vec2i& cell, const std::int32_t cellSize, const HeightfieldShape& heights) {
    assert(cellSize != sEverywhere);
    removeHeights(cell);
    const Scene::Land& land = mScene.mLands.emplace_back(
        Scene::Land{
            .mLand = { .mCell = cell, .mCellSize = cellSize, .mHeights = heights },
            .mTiles = mScene.findTiles(cell, cellSize),
            .mStamp = ++mScene.mStamps,
        }
    );
    mScene.mChanged.push_back(land.mTiles);
}

void SceneEdit::removeHeights(const osg::Vec2i& cell) {
    const auto found = std::ranges::find(mScene.mLands, cell, [](const Scene::Land& land) { return land.mLand.mCell; });
    if (found != mScene.mLands.end()) {
        mScene.mChanged.push_back(found->mTiles);
        mScene.mLands.erase(found);
    }
}

void SceneEdit::addWater(const osg::Vec2i& cell, const std::int32_t cellSize, const float level) {
    removeWater(cell);
    const Scene::Water& water = mScene.mWaters.emplace_back(
        Scene::Water{
            .mCell = cell,
            .mCellSize = cellSize,
            .mLevel = level,
            .mTiles = cellSize == sEverywhere ? std::nullopt : std::optional(mScene.findTiles(cell, cellSize)),
            .mStamp = ++mScene.mStamps,
        }
    );
    mScene.noteChange(water);
}

void SceneEdit::moveWater(const osg::Vec2i& cell, const float level) {
    const auto found = std::ranges::find(mScene.mWaters, cell, &Scene::Water::mCell);
    if (found == mScene.mWaters.end()) {
        return;
    }
    if (level == found->mLevel) {
        found->mTold.reset();
    } else if (level != found->mTold) {
        found->mTold = level;
        found->mSeenAt.reset();
    }
}

void SceneEdit::removeWater(const osg::Vec2i& cell) {
    const auto found = std::ranges::find(mScene.mWaters, cell, &Scene::Water::mCell);
    if (found != mScene.mWaters.end()) {
        mScene.noteChange(*found);
        mScene.mWaters.erase(found);
    }
}

void SceneEdit::settle(const std::chrono::nanoseconds elapsed) {
    assert(elapsed >= std::chrono::nanoseconds::zero());
    mScene.mWorldTime += elapsed;
    std::erase_if(mScene.mStirring, [&](Scene::Object* const object) {
        if (!mScene.hasRested(object->mSeenAt)) {
            return false;
        }

        const TileRange left = object->mTiles;
        if (!left.isEmpty()) {
            mScene.mIndex.remove(Scene::makeIndexValue(*object));
            mScene.mChanged.push_back(left);
        }
        object->mParts.swap(object->mTold);
        object->mTold.clear();
        object->mTiles = mScene.findTiles(object->mParts);
        object->mPlacement = ObjectPlacement::Moved;
        object->mStamp = ++mScene.mStamps;
        if (!object->mTiles.isEmpty()) {
            mScene.mIndex.insert(Scene::makeIndexValue(*object));
            if (object->mTiles != left) {
                mScene.mChanged.push_back(object->mTiles);
            }
        }
        return true;
    });
    for (Scene::Water& water : mScene.mWaters) {
        if (water.mTold.has_value() && mScene.hasRested(water.mSeenAt)) {
            water.mLevel = *water.mTold;
            water.mTold.reset();
            water.mStamp = ++mScene.mStamps;
            mScene.noteChange(water);
        }
    }
}

void SceneEdit::clear() {
    mScene.mObjects.clear();
    mScene.mIndex.clear();
    mScene.mStirring.clear();
    mScene.mLands.clear();
    mScene.mWaters.clear();
    mScene.mLinks.clear();
    mScene.mChanged.clear();
}

void SceneEdit::takeChanged(std::vector<TileRange>& changed) {
    changed.clear();
    changed.swap(mScene.mChanged);
}

bool Scene::gather(const TilePosition& tile, GatherBuffers& buffers, TileGeometry& geometry) const {
    const TileBounds box = makeTileBoxWithBorder(mSettings);
    const glm::dvec2 corner = glm::dvec2(tile.x(), tile.y()) * double{ getRealTileSize(mSettings) };
    buffers.mFound.clear();
    buffers.mParts.clear();
    buffers.mLand.clear();
    buffers.mObjects.clear();
    geometry.clear();
    bool stands = false;
    {
        const std::scoped_lock lock(mMutex);
        // Not `qbegin`, whose iterator keeps its place on the heap.
        const IndexPoint point(tile.x(), tile.y());
        mIndex.query(boost::geometry::index::intersects(point), std::back_inserter(buffers.mFound));
        for (const auto& [tiles, found] : buffers.mFound) {
            const Object& object = *found;
            buffers.mParts.insert(buffers.mParts.end(), object.mParts.begin(), object.mParts.end());
            buffers.mOwners.push_back(object.mShape);
            geometry.mHoldsMoved |= object.mPlacement == ObjectPlacement::Moved;
            stands = true;
        }
        for (const Land& land : mLands) {
            if (land.mTiles.contains(tile)) {
                collectTriangles(land.mLand, box, corner, buffers.mLand);
                stands = true;
            }
        }
        for (const Water& water : mWaters) {
            stands |= water.mTiles.has_value() && water.mTiles->contains(tile);
            const std::optional<TileBounds> met = water.mTiles.has_value()
                ? getIntersection(box, makeCellBounds(water.mCell, water.mCellSize, corner))
                : box;
            if (met.has_value()) {
                geometry.mWater.push_back({ .mMin = met->mMin, .mMax = met->mMax, .mLevel = water.mLevel });
            }
        }
        for (const auto& [owner, links] : mLinks) {
            for (const PlacedLink& link : links) {
                if (link.mStart.contains(tile) || link.mEnd.contains(tile)) {
                    geometry.mLinks.push_back(link.mLink);
                }
            }
        }
    }
    // The parts' own meshes never change, and their owners are held.
    if (stands) {
        for (const ShapePart& part : buffers.mParts) {
            collectTriangles(part, box, corner, buffers.mObjects);
        }
        std::ranges::sort(geometry.mLinks, isBefore);
        buffers.mGround.setGround(geometry, buffers.mLand, buffers.mObjects);
    }
    buffers.mOwners.clear();
    return stands;
}

TileRange Scene::getRange() const {
    const std::scoped_lock lock(mMutex);
    return findRange();
}

std::uint64_t Scene::getStamp(const TilePosition& tile) const {
    const std::scoped_lock lock(mMutex);
    std::uint64_t stamp = 0;
    const IndexPoint point(tile.x(), tile.y());
    for (auto found = mIndex.qbegin(boost::geometry::index::intersects(point)); found != mIndex.qend(); ++found) {
        stamp += mix(found->second->mStamp);
    }
    for (const Land& land : mLands) {
        stamp += land.mTiles.contains(tile) ? mix(land.mStamp) : 0;
    }
    for (const Water& water : mWaters) {
        stamp += !water.mTiles.has_value() || water.mTiles->contains(tile) ? mix(water.mStamp) : 0;
    }
    return stamp;
}

SceneStats Scene::getStats() const {
    const std::scoped_lock lock(mMutex);
    return SceneStats{ .mObjects = mObjects.size(), .mLands = mLands.size(), .mWaters = mWaters.size() };
}

Scene::IndexValue Scene::makeIndexValue(const Object& object) {
    return { IndexBox(
                 IndexPoint(object.mTiles.mBegin.x(), object.mTiles.mBegin.y()),
                 IndexPoint(object.mTiles.mEnd.x() - 1, object.mTiles.mEnd.y() - 1)
             ),
        &object };
}

TileRange Scene::findRange() const {
    TileRange range;
    if (!mIndex.empty()) {
        const IndexBox bounds = mIndex.bounds();
        range = TileRange{ .mBegin = TilePosition(bounds.min_corner().get<0>(), bounds.min_corner().get<1>()),
            .mEnd = TilePosition(bounds.max_corner().get<0>() + 1, bounds.max_corner().get<1>() + 1) };
    }
    for (const Land& land : mLands) {
        range = getUnion(range, land.mTiles);
    }
    for (const Water& water : mWaters) {
        if (water.mTiles.has_value()) {
            range = getUnion(range, *water.mTiles);
        }
    }
    return range;
}

bool Scene::hasRested(std::optional<std::chrono::nanoseconds>& seenAt) const {
    if (!seenAt.has_value()) {
        seenAt = mWorldTime;
        return false;
    }
    return mWorldTime - *seenAt >= mRestTime;
}

TileRange Scene::findTiles(const std::span<const ShapePart> parts) const {
    TileRange tiles;
    for (const ShapePart& part : parts) {
        // One that stands at no number stands nowhere.
        if (part.mLowest.x() <= part.mHighest.x() && part.mLowest.y() <= part.mHighest.y()) {
            const TileBounds bounds{ .mMin = Convert::toGlmXY(part.mLowest), .mMax = Convert::toGlmXY(part.mHighest) };
            tiles = getUnion(tiles, getTilesReaching(mSettings, bounds));
        }
    }
    return tiles;
}

TileRange Scene::findTiles(const osg::Vec2i& cell, const std::int32_t cellSize) const {
    return getTilesReaching(mSettings, makeCellBounds(cell, cellSize, glm::dvec2()));
}

void Scene::collectParts(const ObjectShape& shape, const btTransform& transform, std::vector<ShapePart>& parts) {
    parts.clear();
    appendShapeParts(*shape.mGround, transform, AreaType_ground, parts);
    if (shape.mAvoid != nullptr) {
        appendShapeParts(*shape.mAvoid, transform, AreaType_null, parts);
    }
}

void Scene::noteChange(const Water& water) {
    mChanged.push_back(water.mTiles.has_value() ? *water.mTiles : findRange());
}
} // namespace Nav
