#pragma once

#include <optional>
#include <vector>

#include <apps/rtxtool/line/plans.hpp>
#include <apps/rtxtool/model/navbuild.hpp>
#include <apps/rtxtool/model/navquestions.hpp>
#include <apps/rtxtool/model/navrecord.hpp>
#include <components/nav/corpus/tilecorpus.hpp>

namespace RtxTool {
/// Runs `run` against a real game, presented as its window asks, and gives back what it came to.
/// A real game and not a world of this tool's own, which would never pay for the whole-graph walk, the
/// sweep or a cell arriving. The engine is built as `apps/openmw/main.cpp` builds one, after the window
/// is written into the settings it reads. A played run prints where the eye was left as a `views.cfg`
/// block.
SessionResult runHosted(const Command& command, HostedRun run);

/// What a run of `nav` came to.
struct NavResult {
    /// Whether it came to its end: a game that quit or threw before says nothing of what it did not reach.
    bool mDone = false;
    std::vector<EdgesAsked> mEdges;

    /// The edges a larger walker has a way over and a smaller has none, from the same two places.
    std::vector<EdgeWorse> mCrossed;
    std::vector<WalkMet> mWalks;

    /// Those taken for a bench.
    std::vector<Nav::CorpusTile> mTiles;

    /// How long each path took that the edges were asked by.
    NavQuestions mQuestions;

    /// Under `NavMode::Build`.
    std::optional<NavBuild> mBuild;
};

/// Tries the navigator as `plan` asks, in a game hosted as `runHosted` hosts one.
NavResult runNav(const Command& command, NavPlan plan);
} // namespace RtxTool
