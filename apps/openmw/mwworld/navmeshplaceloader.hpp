#pragma once

#include <list>
#include <memory>
#include <mutex>
#include <stop_token>
#include <vector>

#include <components/esm3/loadcell.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/tilerange.hpp>
#include <components/resource/bulletshapemanager.hpp>

#include "cellstore.hpp"
#include "navmeshplaces.hpp"

namespace ESM {
class LandData;
class ReadersCache;
} // namespace ESM

namespace Nav {
struct BuildSettings;
}

namespace Resource {
class ResourceSystem;
}

namespace MWWorld {
class ESMStore;

/// A part of the world as it stands before play, which the game's own cells know nothing of.
struct LoadedPlace {
    struct Cell {
        Cell(const ESM::Cell& record, const ESMStore& store, ESM::ReadersCache& readers);
        ~Cell();

        CellStore mCell;

        /// Null where the cell has no heights.
        std::unique_ptr<const ESM::LandData> mLand;
    };

    explicit LoadedPlace(const Nav::BuildSettings& settings);

    /// The records of cells the content has none for, and the cells: ahead of the scene, whose heights are views of
    /// their lands.
    std::list<ESM::Cell> mUnrecorded;
    std::list<Cell> mCells;
    Nav::Scene mScene;

    /// The tiles that are this place's, and the sizes that walk on them.
    Nav::TileRange mTiles;
    std::vector<Nav::AgentVoxels> mSizes;
};

/// **Loads a place as the game loads it**, so that its tiles are those play asks for. Any thread's.
class NavMeshPlaceLoader {
public:
    /// All of it outlives this. Nothing else reads `readers` meanwhile.
    NavMeshPlaceLoader(
        const ESMStore& store,
        ESM::ReadersCache& readers,
        Resource::ResourceSystem& resources,
        const Nav::BuildSettings& settings
    );

    ~NavMeshPlaceLoader() = default;

    NavMeshPlaceLoader(const NavMeshPlaceLoader&) = delete;
    NavMeshPlaceLoader& operator=(const NavMeshPlaceLoader&) = delete;

    /// Null where `stop` was asked for.
    std::unique_ptr<const LoadedPlace> load(const NavMeshPlace& place, const std::stop_token& stop);

private:
    const ESMStore& mStore;
    ESM::ReadersCache& mReaders;
    Resource::ResourceSystem& mResources;
    const Nav::BuildSettings& mSettings;

    /// Its own, which goes with it: the game's are the physics'.
    Resource::BulletShapeManager mShapes;

    /// The content files have no lock of their own.
    std::mutex mReading;

    std::unique_ptr<const LoadedPlace> load(const InteriorPlace& place, const std::stop_token& stop);
    std::unique_ptr<const LoadedPlace> load(const ExteriorPlace& place, const std::stop_token& stop);

    /// Reads a cell of the content, and its land where it has any, to the end of `cells`.
    const LoadedPlace::Cell& load(const ESM::Cell& record, std::list<LoadedPlace::Cell>& cells);
};
} // namespace MWWorld
