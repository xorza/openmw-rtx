#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include <osg/Vec2i>
#include <osg/Vec4i>

#include <components/esm/exteriorcelllocation.hpp>
#include <components/measures/constants.hpp>

#include "cellhold.hpp"
#include "lowestpoints.hpp"
#include "positioncellgrid.hpp"
#include "ptr.hpp"

namespace osg {
class Vec3f;
}

namespace Debug {
class FrameStats;
}

namespace ESM {
struct Position;
}

namespace Files {
class Collections;
}

namespace Loading {
class Listener;
}

namespace Nav {
class Navigator;
class SceneEdit;
} // namespace Nav

namespace MWRender {
class SkyManager;
class RenderingManager;
enum class WorldChange : std::uint8_t;
} // namespace MWRender

namespace MWPhysics {
class Object;
class PhysicsSystem;
} // namespace MWPhysics

namespace SceneUtil {
class WorkItem;
}

namespace MWWorld {
class Player;
class CellStore;
class CellPreloader;
class World;

enum class RotationOrder { direct, inverse };

class Scene {
public:
    /// In the order the cells loaded, so every walk over them — the unloads a cell change makes among them — runs
    /// in one order from run to run, where a set of pointers runs in the order of their addresses.
    using CellStoreCollection = std::vector<CellStore*>;

private:
    struct ChangeCellGridRequest {
        osg::Vec3f mPosition;
        ESM::ExteriorCellLocation mCellIndex;
        bool mChangeEvent;
    };

    CellStore* mCurrentCell = nullptr; // the cell the player is in
    CellStoreCollection mActiveCells;
    std::vector<CellHold> mActiveHolds; // one for each active cell, in their order
    bool mCellChanged = false;
    MWWorld::World& mWorld;
    MWPhysics::PhysicsSystem* mPhysics;
    MWRender::RenderingManager& mRendering;
    Nav::Navigator& mNavigator;
    std::unique_ptr<CellPreloader> mPreloader;
    float mCellLoadingThreshold = 1024.f;
    float mPreloadDistance;
    bool mPreloadEnabled;

    bool mPreloadExteriorGrid;
    bool mPreloadDoors;
    bool mPreloadFastTravel;
    float mPredictionTime;
    LowestPoints mLowestPoints;

    std::int32_t mHalfGridSize = Constants::CellGridRadius;

    osg::Vec3f mLastPlayerPos;

    std::vector<ESM::RefNum> mPagedRefs;

    std::vector<std::shared_ptr<SceneUtil::WorkItem>> mWorkItems;

    std::optional<ChangeCellGridRequest> mChangeCellGridRequest;

    void insertCell(CellStore& cell, Loading::Listener* loadingListener, Nav::SceneEdit& navigatorEdit);

    osg::Vec2i mCurrentGridCenter;

    // Load and unload cells as necessary to create a cell grid with "X" and "Y" in the center
    void changeCellGrid(const osg::Vec3f& pos, ESM::ExteriorCellLocation playerCellIndex, bool changeEvent = true);

    /// The last two stages of a cell change's load, once its cells stand: waits for what the renderer shows and what
    /// actors walk on round `position`, so nothing is left to wait for once the screen is gone.
    void awaitChangedWorld(
        Loading::Listener& listener,
        MWRender::WorldChange change,
        const CellStore& cell,
        const osg::Vec3f& position
    );

    void requestChangeCellGrid(const osg::Vec3f& position, const osg::Vec2i& cell, bool changeEvent = true);

    void preloadCells(float dt);
    void preloadTeleportDoorDestinations(const osg::Vec3f& playerPos, const osg::Vec3f& predictedPos);
    void preloadExteriorGrid(const osg::Vec3f& playerPos, const osg::Vec3f& predictedPos);
    void preloadFastTravelDestinations(const osg::Vec3f& playerPos, std::vector<PositionCellGrid>& exteriorPositions);
    void preloadCellWithSurroundings(MWWorld::CellStore& cell);
    void preloadCell(MWWorld::CellStore& cell);
    void preloadTerrain(const osg::Vec3f& pos, ESM::RefId worldspace, bool sync = false);

    osg::Vec4i gridCenterToBounds(const osg::Vec2i& centerCell) const;
    osg::Vec2i getNewGridCenter(const osg::Vec3f& pos, const osg::Vec2i* currentGridCenter = nullptr) const;

    void unloadCell(CellStore* cell, Nav::SceneEdit& navigatorEdit);
    void loadCell(
        CellStore& cell,
        Loading::Listener* loadingListener,
        bool respawn,
        const osg::Vec3f& position,
        Nav::SceneEdit& navigatorEdit
    );

public:
    Scene(
        MWWorld::World& world,
        MWRender::RenderingManager& rendering,
        MWPhysics::PhysicsSystem* physics,
        Nav::Navigator& navigator
    );

    ~Scene();

    void reloadTerrain();

    void playerMoved(const osg::Vec3f& pos);

    void changePlayerCell(CellStore& newCell, const ESM::Position& position, bool adjustPlayerPos);

    CellStore* getCurrentCell();

    const CellStoreCollection& getActiveCells() const;

    bool hasCellChanged() const;
    ///< Has the set of active cells changed, since the last frame?

    void changeToInteriorCell(
        std::string_view cellName,
        const ESM::Position& position,
        bool adjustPlayerPos,
        bool changeEvent = true
    );
    ///< Move to interior cell.
    /// @param changeEvent Set cellChanged flag?

    void changeToExteriorCell(
        const ESM::RefId& extCellId,
        const ESM::Position& position,
        bool adjustPlayerPos,
        bool changeEvent = true
    );
    ///< Move to exterior cell.
    /// @param changeEvent Set cellChanged flag?

    void clear();
    ///< Change into a void

    void markCellAsUnchanged();

    void update(float duration);

    void addObjectToScene(const Ptr& ptr);
    ///< Add an object that already exists in the world model to the scene.

    void removeObjectFromScene(const Ptr& ptr, bool keepActive = false);
    ///< Remove an object from the scene, but not from the world model.

    void updateLowestPoint(const MWPhysics::Object& object);

    void addPostponedPhysicsObjects(Nav::SceneEdit& navigatorEdit);

    /// Tells the navigator what changed, with the player at `position`, and places every door's links by the ground
    /// there is now: a door near a cell's border reaches over the next one's.
    void updateNavigator(Nav::SceneEdit& navigatorEdit, const osg::Vec3f& position);

    void removeFromPagedRefs(const Ptr& ptr);

    bool isPagedRef(const Ptr& ptr) const;

    void updateObjectRotation(const Ptr& ptr, RotationOrder order);
    void updateObjectScale(const Ptr& ptr);

    bool isCellActive(const CellStore& cell);

    void preload(const std::string& mesh, bool useAnim = false);

    void testExteriorCells();
    void testInteriorCells();

    void reportStats(std::uint32_t frameNumber, Debug::FrameStats& stats) const;
};
} // namespace MWWorld
