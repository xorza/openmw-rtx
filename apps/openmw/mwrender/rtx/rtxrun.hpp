#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include <apps/openmw/mwrender/rtx/run/framejudge.hpp>
#include <apps/openmw/mwrender/rtx/run/framereport.hpp>
#include <apps/openmw/mwrender/rtx/run/runsetup.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/upscaling/upscaling.hpp>

namespace Resource {
class ResourceSystem;
}

namespace Vitals {
class Board;
}

namespace Rtx {
class Renderer;
struct ResidencyTotals;
} // namespace Rtx

namespace MWRender {
class RtxRenderer;
class WorldMirror;

/// What a measured stop may reach beyond the frame's own report. Borrowed and valid for one stop:
/// everything here is the renderer's own.
struct FrameContext {
    /// The seam a picture inside the interface is made through, and what draws those pictures
    /// for a stop that wants one before the next frame: its phase machine is the renderer's.
    RtxRenderer& mRenderer;

    /// The world as the last walk left it: the scene it handed over, the reach and the eye it
    /// stood, the grid that disc is counted in, the ring, and what the content holds on the
    /// host. Not const, because the ring's reader is asked under its lock.
    WorldMirror& mMirror;

    /// The backend the frames and the pictures are traced into: the profile, and the reads.
    Rtx::Renderer& mBackend;

    /// What residency's frames issued so far, the frames the game stood covered for among them.
    const Rtx::ResidencyTotals& mResidencyTotals;

    /// The world's, because a frame is reported only while there is a world.
    Resource::ResourceSystem& mResources;
};

/// A run the harness drives through this renderer, as the renderer sees it per frame: what the run asks
/// of the frame ahead and what it is fed once the frame is drawn. What a run decides before anything is
/// built is data beside it in `RtxSetup`, and what it does to the world between frames is the engine
/// host's (`OMW::EngineHost::beforeFrame`). A played session is a run as well, `PlayedRun`, so the
/// renderer never asks which host it is under. An interface because the run reads the world and writes
/// pictures and records nothing a player asks for, so it links into the harness alone.
class RtxRun {
public:
    virtual ~RtxRun() = default;

    /// Which sample the trace should take, or nothing while no stop is running: the stop's own count and
    /// not the game's frame number, which carries a loading screen's frames and would put two runs of one
    /// binary at different points in the Halton sequence.
    virtual std::optional<std::uint32_t> getSampleFrame() const = 0;

    /// How many frames have gone into the running sum, this one included, or nought where the
    /// stop is not averaging. `RtxTool::Schedule::mAccumulate` says what that is for.
    virtual std::uint32_t getAccumulated() const = 0;

    /// What the frame asks of the reconstruction and of the exposure in place of the profile's, or nothing
    /// for the profile's (`Rtx::FrameOptions`). A reference traces unfiltered and jittered, and the frames
    /// compared with it hold the exposure it measured.
    virtual std::optional<Rtx::ReconstructionRequest> getReconstruction() const = 0;
    virtual std::optional<Rtx::ExposureRule> getExposure() const = 0;

    /// What the stop upscales by in place of the settings' or the command line's, or nothing for that: a
    /// reference is traced with no upscaler. A change rebuilds the targets, as a resize does, so a run
    /// changes it at a stop's edge.
    virtual std::optional<Upscaling::Upscale> getUpscale() const = 0;

    /// Whether the stop wants the graph walked a second time, so it can report what that added.
    virtual bool wantsSecondWalk() const = 0;

    /// Whether the frame should leave its picture for its report — `FrameOptions::mReadBack`,
    /// which a run that hashes every frame asks for and nothing a player does ever does.
    virtual bool wantsFrameCopy() const = 0;

    /// Where the air's clocks are to stand this frame in place of where they ran to, or nothing to let them
    /// run: a stop naming a moment holds them there until its first counted frame.
    virtual std::optional<Rtx::AirClock> getHeldAir() const = 0;

    /// The frame's update is done and the game's scripts do not run yet, which they do beside the draw: the one place
    /// a run reads what a script may change at once, as the camera or the hour. For the frames that show the world.
    virtual void afterUpdate() = 0;

    /// Takes one traced frame, and with it whatever the device answered for an earlier one
    /// (`FrameReport::mResult`). Every traced frame and not only the answered ones: an answer comes back
    /// a frame or two later by whether the card had finished, so a run counting answers stood at different
    /// points of its sequence in two runs of one build. The halves meet by frame number
    /// (`FrameReport::mFrame`, `FrameResult::mFrame`).
    virtual void frame(const FrameContext& context, const FrameReport& report) = 0;

    /// What the window's title says after the rate, asked once a second when the title is written; empty
    /// is a title of the rate alone. Into the run's own bytes, so nothing is allocated.
    virtual std::string_view describeTitle() = 0;
};

/// The run a played session is: every answer the played one, and every frame judged. The renderer holds one for a
/// session that installed no run of its own.
class PlayedRun final : public RtxRun {
public:
    PlayedRun(const Threads::ThreadSystem& threads, const Disk::FileSystem& disk, Vitals::Board& board)
        : mJudge(threads, disk, board, FrameJudge::sSlowPlayed) {}

    std::optional<std::uint32_t> getSampleFrame() const override { return std::nullopt; }

    std::uint32_t getAccumulated() const override { return 0; }

    std::optional<Rtx::ReconstructionRequest> getReconstruction() const override { return std::nullopt; }

    std::optional<Rtx::ExposureRule> getExposure() const override { return std::nullopt; }

    std::optional<Upscaling::Upscale> getUpscale() const override { return std::nullopt; }

    bool wantsSecondWalk() const override { return false; }

    bool wantsFrameCopy() const override { return false; }

    std::optional<Rtx::AirClock> getHeldAir() const override { return std::nullopt; }

    void afterUpdate() override {}

    void frame(const FrameContext& context, const FrameReport& report) override {
        mJudge.judge(report, report.mPaused ? Judges::ContentAlone : Judges::Everything);
    }

    std::string_view describeTitle() override { return {}; }

private:
    FrameJudge mJudge;
};

/// What the harness installs before the engine starts, where the harness started this process:
/// everything a run decides once, as data, and the run itself for what it answers per frame.
/// Handed to `RtxRenderer`'s constructor beside the `RendererSpec`, as a pointer the harness keeps. A
/// played session installs none, and `RtxRenderer` makes one from `[RTX]` and the played answers.
struct RtxSetup {
    /// The knobs the run was made with, every one of them stated — the request's own.
    RunSetup mSetup;

    /// The run this process drives. The harness's own, and it outlives the engine.
    RtxRun& mRun;
};
} // namespace MWRender
