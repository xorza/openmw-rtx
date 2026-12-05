#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

#include <LinearMath/btTransform.h>
#include <boost/geometry/geometries/box.hpp>
#include <boost/geometry/geometries/point.hpp>
#include <boost/geometry/index/rtree.hpp>
#include <osg/Vec2i>

#include "areatype.hpp"
#include "changetype.hpp"
#include "gettilespositions.hpp"
#include "heightfieldshape.hpp"
#include "objectid.hpp"
#include "objectplacement.hpp"
#include "recastmesh.hpp"
#include "recastmeshobject.hpp"
#include "tileposition.hpp"
#include "updateguard.hpp"
#include "version.hpp"

namespace DetourNavigator
{
    class RecastMesh;
    struct TileCachedRecastMeshManagerStats;

    class TileCachedRecastMeshManager
    {
    public:
        explicit TileCachedRecastMeshManager(const RecastSettings& settings);

        ScopedUpdateGuard makeUpdateGuard()
        {
            mMutex.lock();
            return ScopedUpdateGuard(&mUpdateGuard);
        }

        void setRange(const TilesPositionsRange& range, const UpdateGuard* guard);

        TilesPositionsRange getLimitedObjectsRange() const;

        void setWorldspace(ESM::RefId worldspace, const UpdateGuard* guard);

        bool addObject(ObjectId id, const CollisionShape& shape, const btTransform& transform, AreaType areaType,
            ObjectPlacement placement, const UpdateGuard* guard);

        /// Tells where the object stands now, which is not yet where it rests: its tiles stand as they were built
        /// until `settle` finds it at rest. False when it is told where it rests, or where it was told last.
        bool updateObject(ObjectId id, const btTransform& transform, AreaType areaType, const UpdateGuard* guard);

        /// **The mesh holds an object where it last rested** (`docs/architecture.md`): an object told elsewhere
        /// that has gone `restTime` of the world's time over the calls to this without another telling rests where
        /// it was told, and its tiles change once. Called once a step of the world, after the step's tellings, with
        /// the time the world has run, which stands still while it is paused.
        void settle(std::chrono::nanoseconds worldTime, std::chrono::nanoseconds restTime, const UpdateGuard* guard);

        void removeObject(ObjectId id, const UpdateGuard* guard);

        void addWater(const osg::Vec2i& cellPosition, std::int32_t cellSize, float level, const UpdateGuard* guard);

        void removeWater(const osg::Vec2i& cellPosition, const UpdateGuard* guard);

        void addHeightfield(const osg::Vec2i& cellPosition, std::int32_t cellSize, const HeightfieldShape& shape,
            const UpdateGuard* guard);

        void removeHeightfield(const osg::Vec2i& cellPosition, const UpdateGuard* guard);

        std::shared_ptr<RecastMesh> getMesh(ESM::RefId worldspace, const TilePosition& tilePosition);

        std::shared_ptr<RecastMesh> getCachedMesh(ESM::RefId worldspace, const TilePosition& tilePosition) const;

        std::shared_ptr<RecastMesh> getNewMesh(ESM::RefId worldspace, const TilePosition& tilePosition) const;

        std::size_t getRevision() const { return mRevision; }

        void addChangedTile(const TilePosition& tilePosition);

        std::map<osg::Vec2i, ChangeType> takeChangedTiles(const UpdateGuard* guard);

        TileCachedRecastMeshManagerStats getStats() const;

    private:
        struct Stir
        {
            /// Where it was last told to stand, which is not where it rests.
            RecastMeshObject mTold;
            /// The world's time at the first `settle` after that telling, none until one comes.
            std::optional<std::chrono::nanoseconds> mSeenAt;
        };

        struct ObjectData
        {
            /// Where it last rested, which every mesh is built from.
            RecastMeshObject mObject;
            TilesPositionsRange mRange;
            /// `Moved` when added so, and once it has rested anywhere else (`RecastMesh::holdsMoved`).
            ObjectPlacement mPlacement = ObjectPlacement::Placed;
            std::optional<Stir> mStir;
        };

        struct WaterData
        {
            Water mWater{};
            std::optional<TilesPositionsRange> mRange;
            std::size_t mRevision{};
        };

        struct HeightfieldData
        {
            std::int32_t mCellSize{};
            HeightfieldShape mShape;
            std::optional<TilesPositionsRange> mRange;
            std::size_t mRevision{};
        };

        struct CachedTile
        {
            Version mVersion;
            std::shared_ptr<RecastMesh> mRecastMesh;
        };

        using IndexPoint = boost::geometry::model::point<std::int32_t, 2, boost::geometry::cs::cartesian>;
        using IndexBox = boost::geometry::model::box<IndexPoint>;
        using ObjectIndexValue = std::pair<IndexBox, ObjectData*>;
        using WaterIndexValue = std::pair<IndexBox, std::map<osg::Vec2i, WaterData>::const_iterator>;
        using HeightfieldIndexValue = std::pair<IndexBox, std::map<osg::Vec2i, HeightfieldData>::const_iterator>;

        const RecastSettings& mSettings;
        TilesPositionsRange mRange;
        ESM::RefId mWorldspace;
        std::unordered_map<ObjectId, std::unique_ptr<ObjectData>> mObjects;
        /// The objects with an `mStir`, at most every object: what `settle` walks.
        std::vector<ObjectData*> mStirring;
        boost::geometry::index::rtree<ObjectIndexValue, boost::geometry::index::quadratic<16>> mObjectIndex;
        std::map<osg::Vec2i, WaterData> mWater;
        std::map<osg::Vec2i, WaterData>::const_iterator mInfiniteWater = mWater.end();
        boost::geometry::index::rtree<WaterIndexValue, boost::geometry::index::linear<4>> mWaterIndex;
        std::map<osg::Vec2i, HeightfieldData> mHeightfields;
        std::map<osg::Vec2i, HeightfieldData>::const_iterator mInfiniteHeightfield = mHeightfields.end();
        boost::geometry::index::rtree<HeightfieldIndexValue, boost::geometry::index::linear<4>> mHeightfieldIndex;
        std::vector<TilePosition> mChangedTiles;
        std::vector<TilePosition> mReportedTiles;
        std::vector<TilePosition> mReportedTilesBuffer;
        std::map<TilePosition, CachedTile> mCache;
        std::size_t mGeneration = 0;
        std::size_t mRevision = 0;
        mutable std::mutex mMutex;
        UpdateGuard mUpdateGuard{ mMutex };

        inline static IndexPoint makeIndexPoint(const TilePosition& tilePosition);

        inline static IndexBox makeIndexBox(const TilesPositionsRange& range);

        inline static ObjectIndexValue makeObjectIndexValue(const TilesPositionsRange& range, ObjectData* id);

        inline static WaterIndexValue makeWaterIndexValue(
            const TilesPositionsRange& range, std::map<osg::Vec2i, WaterData>::const_iterator it);

        inline static HeightfieldIndexValue makeHeightfieldIndexValue(
            const TilesPositionsRange& range, std::map<osg::Vec2i, HeightfieldData>::const_iterator it);

        inline static auto makeIndexQuery(const TilePosition& tilePosition)
            -> decltype(boost::geometry::index::intersects(IndexBox()));

        inline std::shared_ptr<RecastMesh> makeMesh(const TilePosition& tilePosition) const;

        inline void addChangedTiles(const std::optional<TilesPositionsRange>& range);
    };
}
