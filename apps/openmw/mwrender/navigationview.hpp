#pragma once

#include <cstddef>
#include <optional>
#include <vector>

#include <osg/Vec3f>

#include <apps/openmw/mwmechanics/pathfinding.hpp>
#include <components/esm3/refnum.hpp>

namespace MWRender {
/// A path worked out and walked by nobody.
struct PlannedPath {
    osg::Vec3f mFrom;
    MWMechanics::PathFinder mPath;
};

/// What the overlay shows of the navigator: set by the console and by a harness's keys, and read once a frame. Actors
/// are named by number and not by pointer, so one that is gone is not met.
struct NavigationView {
    /// The mesh of the chosen actor's size, with the paths of the chosen one, of `mWalkers` and `mPlanned`.
    bool mMesh = false;

    /// The path of every active actor.
    bool mEveryPath = false;

    /// Which of the sizes in use the mesh is drawn of where no actor is chosen, in the order the navigator lists them.
    std::size_t mMeshNumber = 0;

    std::optional<ESM::RefNum> mChosen;
    std::vector<ESM::RefNum> mWalkers;
    std::vector<PlannedPath> mPlanned;
};
} // namespace MWRender
