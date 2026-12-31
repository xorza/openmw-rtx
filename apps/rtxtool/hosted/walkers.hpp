#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

#include <apps/openmw/mwmechanics/pathfinding.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <apps/rtxtool/model/walk.hpp>
#include <apps/rtxtool/window/navigationkeys.hpp>
#include <components/esm3/refnum.hpp>

#include "walker.hpp"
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
    void step();

    /// Appends to `title` who is chosen, its size, how its path was found and how much of it is left; and while every
    /// path shows, how many were found each way. Nothing while the navigator is not shown.
    void describe(std::string& title);

private:
    /// What the middle of the picture looks at: a place, and the actor there if any.
    struct Aimed {
        glm::vec3 mPlace;
        MWWorld::Ptr mActor;
    };

    static std::optional<Aimed> aim();

    /// Stands the walker of `size` at `place` in place of the one before, or none where the content has none.
    void stand(WalkerSize size, const glm::vec3& place);

    void send(WalkerSize size, const glm::vec3& goal, const Place& standing);

    WalkerChoice mChoice;
    std::array<std::optional<Walker>, sWalkerSizeCount> mWalkers;

    /// The simulation's time at the last `step`.
    std::optional<double> mStepped;

    std::vector<MWWorld::Ptr> mActors;
};
} // namespace RtxTool
