#pragma once

#include <chrono>

#include <apps/openmw/engine.hpp>
#include <apps/rtxtool/line/plans.hpp>
#include <components/crashcatcher/crashinstall.hpp>

namespace RtxTool {
/// What a run asks of the process and the settings before anything reads them, and of the disk: called once, ahead of
/// the host the run is driven by. Throws where the system would not take the process off huge pages it was asked to run
/// without.
void prepareHost(const Command& command, HostedRun& run);

/// A real game, built as `apps/openmw/main.cpp` builds one, for a host of the harness's own to drive. A real game and
/// not a world of this tool's own, which would never pay for the whole-graph walk, the sweep or a cell arriving.
///
/// The world stands until this goes, so what a run came to can be read off it after `go`.
class HostedGame {
public:
    /// The game `command`'s line names, played or not and seeded as `run` says.
    HostedGame(const Command& command, const SessionRequest& run);

    /// Runs the game until it quits. The host makes the renderer and states the step, and outlives this.
    void go(OMW::EngineHost& host);

private:
    /// Ends the hang watch as it goes, however the engine's loop ended — returned or thrown —
    /// since no frame is due after it.
    struct FramesEnd {
        ~FramesEnd() { Crash::setHangLimit(std::chrono::seconds(0)); }

        FramesEnd() = default;
        FramesEnd(const FramesEnd&) = delete;
        FramesEnd& operator=(const FramesEnd&) = delete;
    };

    OMW::Engine mEngine;

    /// **No frame is due once the engine's loop is over**, as `wrapApplication` says of the
    /// game's end: what a verb does after it — comparing pictures, judging the noise,
    /// encoding a film for minutes — draws nothing, and a 4K film's encoding was reported as
    /// a hang. After the engine, so it ends before the engine's own teardown does.
    FramesEnd mFramesEnd;
};
} // namespace RtxTool
