#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

#include <LinearMath/btTransform.h>
#include <boost/geometry/geometries/box.hpp>
#include <boost/geometry/geometries/point.hpp>
#include <boost/geometry/index/rtree.hpp>
#include <osg/Vec2i>

#include <components/common/locking/mutex.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/groundbuilder.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/tile/tilerange.hpp>
#include <components/nav/types/heightfieldshape.hpp>
#include <components/nav/types/link.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/nav/types/objectplacement.hpp>

#include "collecttriangles.hpp"
#include "scenestats.hpp"
#include "shapeparts.hpp"

class btCollisionShape;

namespace Nav {
/// What of an object actors stand on and walk round, and what of it they keep out of, null for nothing. Each keeps
/// alive all it is made of.
struct ObjectShape {
    std::shared_ptr<const btCollisionShape> mGround = nullptr;
    std::shared_ptr<const btCollisionShape> mAvoid = nullptr;
};

class SceneEdit;

/// All that stands where actors walk: objects, land, water and links. Any thread may gather a tile of it while one
/// edits it.
class Scene {
public:
    struct GatherBuffers;

    /// @param restTime how long of the world's time an object goes untold before it rests.
    Scene(const BuildSettings& settings, std::chrono::nanoseconds restTime);
    ~Scene() = default;

    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;

    /// One thread edits, and an edit it opens inside another is part of that one.
    SceneEdit edit();

    /// Asked by the thread that edits.
    bool isBeingEdited() const { return mEdits != 0; }

    /// Makes `geometry` all that stands in `tile`, or answers false where nothing does. Water without bounds alone is
    /// nothing.
    bool gather(const TilePosition& tile, GatherBuffers& buffers, TileGeometry& geometry) const;

    /// The box of tiles that something stands in.
    TileRange getRange() const;

    /// A number that another comes in place of once what stands in `tile` changes, but for its links.
    std::uint64_t getStamp(const TilePosition& tile) const;

    SceneStats getStats() const;

private:
    friend class SceneEdit;

    struct Object {
        ObjectShape mShape;

        /// As it last rested.
        std::vector<ShapePart> mParts;

        /// The tiles `mParts` reach.
        TileRange mTiles;
        ObjectPlacement mPlacement = ObjectPlacement::Placed;

        /// As it was last told, empty while that is as it rests.
        std::vector<ShapePart> mTold;

        /// The world's time at the first `settle` after that telling, none until one comes.
        std::optional<std::chrono::nanoseconds> mSeenAt;
        std::uint64_t mStamp = 0;
    };

    struct Land {
        CellLand mLand;
        TileRange mTiles;
        std::uint64_t mStamp = 0;
    };

    struct Water {
        osg::Vec2i mCell;
        std::int32_t mCellSize = 0;
        float mLevel = 0.0f;

        /// None for water without bounds.
        std::optional<TileRange> mTiles;

        /// The level it was last told, none while that is where it rests, and when, as an object's.
        std::optional<float> mTold = {};
        std::optional<std::chrono::nanoseconds> mSeenAt = {};
        std::uint64_t mStamp = 0;
    };

    struct PlacedLink {
        /// The tiles round its start and round its end.
        TileRange mStart;
        TileRange mEnd;
        Link mLink;
    };

    using IndexPoint = boost::geometry::model::point<std::int32_t, 2, boost::geometry::cs::cartesian>;
    using IndexBox = boost::geometry::model::box<IndexPoint>;
    using IndexValue = std::pair<IndexBox, const Object*>;

    const BuildSettings mSettings;
    const std::chrono::nanoseconds mRestTime;

    /// One that nests, as an edit does: the game places an object while it is placing another.
    mutable RecursiveMutex mMutex{ "navigator scene" };

    /// How many edits are open, one inside the other. The editing thread's alone.
    std::uint32_t mEdits = 0;
    std::unordered_map<ObjectId, Object> mObjects;
    boost::geometry::index::rtree<IndexValue, boost::geometry::index::quadratic<16>> mIndex;

    /// The objects with an `mTold`: what `settle` walks.
    std::vector<Object*> mStirring;

    /// A few cells' at the most.
    std::vector<Land> mLands;
    std::vector<Water> mWaters;

    /// Any of the tiles round an end may have the ground it stands on.
    std::unordered_map<ObjectId, std::vector<PlacedLink>> mLinks;

    std::vector<TileRange> mChanged;
    std::vector<ShapePart> mScratch;
    std::chrono::nanoseconds mWorldTime{ 0 };
    std::uint64_t mStamps = 0;

    static IndexValue makeIndexValue(const Object& object);

    TileRange findRange() const;

    /// Whether what was last told of at `seenAt` rests now. The first time it is asked, that is now.
    bool hasRested(std::optional<std::chrono::nanoseconds>& seenAt) const;

    TileRange findTiles(std::span<const ShapePart> parts) const;

    TileRange findTiles(const osg::Vec2i& cell, std::int32_t cellSize) const;

    /// Fills `parts` with those of `shape`, the ground's and then those to keep out of.
    static void collectParts(const ObjectShape& shape, const btTransform& transform, std::vector<ShapePart>& parts);

    /// Every tile the water stands in has changed.
    void noteChange(const Water& water);
};

/// What `Scene::gather` works in, kept from one call to the next so that it asks the heap for nothing.
struct Scene::GatherBuffers {
    std::vector<IndexValue> mFound;
    std::vector<ShapePart> mParts;
    std::vector<ObjectShape> mOwners;
    std::vector<GroundTriangle> mLand;
    std::vector<GroundTriangle> mObjects;
    GroundBuilder mGround;
};

/// The scene's lock, and every change there is as a member of it: one made without the lock does not compile.
class [[nodiscard]] SceneEdit {
public:
    ~SceneEdit() {
        if (mLock.owns_lock()) {
            --mScene.mEdits;
        }
    }

    SceneEdit(SceneEdit&&) noexcept = default;
    SceneEdit& operator=(SceneEdit&&) = delete;
    SceneEdit(const SceneEdit&) = delete;
    SceneEdit& operator=(const SceneEdit&) = delete;

    /// Puts an object at `transform`, in place of the one that stood under `id`.
    void add(ObjectId id, const ObjectShape& shape, const btTransform& transform, ObjectPlacement placement);

    /// Tells where the object stands now, and that its shape is as physics has it now. It goes on standing in the
    /// tiles where it last rested, until `settle` finds it at rest.
    void move(ObjectId id, const btTransform& transform);

    /// Takes the object away, its links with it.
    void remove(ObjectId id);

    /// Gives `owner`, an object or anything else with an address, `links` in place of those it had. The same again
    /// change nothing.
    void setLinks(ObjectId owner, std::span<const Link> links);

    void addHeights(const osg::Vec2i& cell, std::int32_t cellSize, const HeightfieldShape& heights);
    void removeHeights(const osg::Vec2i& cell);

    /// Puts water at `level` over a cell, or over everything where `cellSize` is the largest there is.
    void addWater(const osg::Vec2i& cell, std::int32_t cellSize, float level);

    /// Tells the level of the water over a cell, which stands in the tiles where it last rested, as an object does.
    /// Nothing for a cell without water.
    void moveWater(const osg::Vec2i& cell, float level);
    void removeWater(const osg::Vec2i& cell);

    /// The world has run `elapsed` longer. **What moves rests once it has gone the rest time untold**
    /// (`docs/navigator.md`, "The navigator's mesh holds an object where it last rested"), and its tiles change
    /// once. Called after the step's moves, with nought while the world is paused.
    void settle(std::chrono::nanoseconds elapsed);

    void clear();

    /// Whether `takeChanged` has anything to tell.
    bool hasChanged() const { return !mScene.mChanged.empty(); }

    /// Fills `changed` with the tiles that something came to or left since the last call, in ranges that may
    /// overlap.
    void takeChanged(std::vector<TileRange>& changed);

    TileRange getRange() const { return mScene.findRange(); }

private:
    friend class Scene;

    explicit SceneEdit(Scene& scene)
        : mScene(scene)
        , mLock(scene.mMutex) {
        ++mScene.mEdits;
    }

    Scene& mScene;
    std::unique_lock<RecursiveMutex> mLock;
};

inline SceneEdit Scene::edit() {
    return SceneEdit(*this);
}
} // namespace Nav
