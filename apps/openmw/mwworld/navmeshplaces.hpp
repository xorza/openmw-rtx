#pragma once

#include <variant>
#include <vector>

#include <osg/Vec2i>

#include <components/nav/tile/tilerange.hpp>

namespace ESM {
struct Cell;
}

namespace Nav {
struct BuildSettings;
}

namespace MWWorld {
class ESMStore;

/// Every tile of an interior, at each size it holds.
struct InteriorPlace {
    const ESM::Cell* mCell = nullptr;
};

/// The tiles centred in an outdoor cell (`getTilesCentredIn`), of the ground that it and the eight cells about it hold.
struct ExteriorPlace {
    osg::Vec2i mCell;
};

/// A part of the world whose tiles are built together, ahead of play.
using NavMeshPlace = std::variant<InteriorPlace, ExteriorPlace>;

/// Every interior, then every outdoor cell with a record or land and each cell beside one, the open sea off a shore.
/// Only Morrowind's own kind of cell: loading one of ESM4's registers its objects with the world.
std::vector<NavMeshPlace> collectNavMeshPlaces(const ESMStore& store);

/// The tiles of the place about `cell`, which no other cell's place has.
Nav::TileRange getTilesCentredIn(const osg::Vec2i& cell, const Nav::BuildSettings& settings);
} // namespace MWWorld
