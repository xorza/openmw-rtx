#pragma once

#include <span>

#include <osg/Vec3f>

#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/reach.hpp>
#include <components/nav/types/status.hpp>

namespace Nav {
/// A path asked for, in the game's units.
struct PathRequest {
    osg::Vec3f mStart;
    osg::Vec3f mEnd;
    Reach mReach = Reach::Goal;

    /// What its walker may use.
    Flags mInclude = Flag_none;
    AreaCosts mCosts = {};

    /// How much further from `mEnd` than its walker's own size reaches the path may end.
    float mEndTolerance = 0.0f;

    /// What to go by on the way, in order. One there is no way to is passed over.
    std::span<const osg::Vec3f> mCheckpoints = {};
};

/// What a search over the mesh came to.
struct FoundPath {
    /// `PartialPath` where there is no way to the goal: the path is as near as it gets for `Reach::Nearest`, and
    /// empty for `Reach::Goal`.
    Status mStatus = Status::NavMeshNotFound;

    /// Whether the way goes over a link of the content's pathgrid, which the ground alone does not join.
    bool mOverPathgrid = false;
};
} // namespace Nav
