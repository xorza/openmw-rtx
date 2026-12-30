#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <osg/Vec3f>

#include <apps/openmw/mwmechanics/pathfinding.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/rtxtool/model/walk.hpp>
#include <apps/rtxtool/window/navigationkeys.hpp>
#include <components/esm3/refnum.hpp>

#include "walkerchoice.hpp"

namespace RtxTool {
struct Place;

/// The walkers a window sends about, one of each `WalkerSize`, and whom the crosshair chose: what stands behind the
/// navigator's keys, and what tells the renderer whose paths and mesh to show (`MWRender::NavigationView`).
class Walkers {
public:
    /// Does what the keys asked for, `standing` the note of where the window stands.
    void take(const NavigationPress& press, const Place& standing);

    /// Before each frame's update: chooses the actor under the crosshair, plans each standing walker's way there, and
    /// prints each walk that ended as `walks.cfg` takes one.
    void step(const Place& standing);

    /// Appends to `title` who is chosen, its size, how its path was found and how much of it is left; and while every
    /// path shows, how many were found each way. Nothing while the navigator is not shown.
    void describe(std::string& title);

private:
    /// A walk on its way, and how its path was found when last seen.
    struct Going {
        Walk mWalk;
        WalkWatch mWatch;
        std::optional<MWMechanics::PathOrigin> mOrigin{};
    };

    struct Walker {
        ESM::RefNum mNumber;
        std::optional<Going> mGoing{};
    };

    /// What the middle of the picture looks at: a place, and the actor there if any.
    struct Aimed {
        osg::Vec3f mPlace;
        MWWorld::Ptr mActor;
    };

    static std::optional<Aimed> aim();

    /// Stands the walker of `size` at `place`, in place of the one before, or answers null where the content has none.
    MWWorld::Ptr stand(WalkerSize size, const osg::Vec3f& place);

    void send(WalkerSize size, const osg::Vec3f& goal, const Place& standing);

    /// Moves `going` on, and lets it go where it ended.
    static void follow(Walker& walker, const MWWorld::Ptr& actor, float seconds, const Place& standing);

    WalkerChoice mChoice;
    std::array<std::optional<Walker>, sWalkerSizeCount> mWalkers;

    /// The simulation's time at the last `step`.
    std::optional<double> mStepped;

    std::vector<MWWorld::Ptr> mActors;
};
} // namespace RtxTool
