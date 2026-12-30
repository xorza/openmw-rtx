#pragma once

#include <array>
#include <optional>

#include <apps/rtxtool/model/walk.hpp>

#include "keyedge.hpp"

namespace RtxTool {
/// What the navigator's keys asked for since the last frame.
struct NavigationPress {
    bool mMesh = false;
    bool mEveryPath = false;

    /// Which walker is sent to the crosshair, or with Shift stood there.
    std::optional<WalkerSize> mWalker{};
    bool mStand = false;

    bool mTakeAway = false;
};

/// What N, Z, X, C, V and Backspace do in a window: N shows the navigator's mesh and with Shift everyone's path, the
/// four send the smallest walker, a person, the largest of the place and the largest of all to the crosshair or with
/// Shift stand one there, and Backspace takes them away.
///
/// **SDL's own key state, as Home is read, and not a script**, because the walkers and the view are the harness's.
/// None of them is bound in the game's defaults.
class NavigationKeys {
public:
    /// Before a frame is stepped: what the keys that went down since the last call ask for.
    NavigationPress listen();

private:
    KeyEdge mMesh;
    std::array<KeyEdge, sWalkerSizeCount> mWalkers;
    KeyEdge mTakeAway;
};
} // namespace RtxTool
