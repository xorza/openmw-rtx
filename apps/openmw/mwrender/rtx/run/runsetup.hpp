#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

#include <osg/Vec2i>

#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/shaderset.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>

#include "mirrorknobs.hpp"
#include "rtxbackend.hpp"

namespace MWRender
{
    /// What a run with a stated step keeps of what the game builds in its caches kept by time.
    enum class SteppedExpiry
    {
        /// Everything, for as long as the run lasts: an expiry is decided on a loading thread and keeps what is
        /// referenced at that moment, which the other loading threads change, so two runs that must agree frame for
        /// frame would drop different models (`RtxRenderer::setResourceExpiry`).
        Never,

        /// What the game keeps: `[Cells] cache expiry delay`, for a run whose memory is the figure it reports.
        AsTheGame,
    };

    /// Everything a run decides once, before anything is built, that the game's renderer reads: the harness
    /// fills one from its command line and a played session from `[RTX]`, so a knob added here reaches both.
    struct RunSetup
    {
        /// The profile, the layers and the budget, which the renderer hands the backend whole.
        Rtx::RunProfile mRun;

        /// How much world the mirror builds and what of it. Here and not written into the registry by the
        /// harness, because the registry is the player's and a knob of a run travels with the run.
        MirrorKnobs mMirror{};

        /// What draws the frames.
        RtxBackend mBackend = RtxBackend::Vulkan;

        /// Whether the window stays hidden, which saves a present per frame and nothing else.
        bool mHeadless = false;

        /// The window's size in pixels, where the run states one: the harness's shows the frame pixel for
        /// pixel. Nothing for a played session, whose window `[Video] window width/height` sizes in the
        /// desktop's unit.
        std::optional<osg::Vec2i> mWindowPixels{};

        /// Whether the interface is drawn over the frame: the played game's and a watched window's. A run that
        /// writes a picture of the world draws none unless it asks, because whatever a script puts on the
        /// screen, which no HUD switch reaches, lands in the picture.
        bool mInterface = true;

        /// Whether each walk waits for the cell it adopts, or nothing to let the frame clock's stated
        /// step decide (`Misc::LoopClock::getStatedStep`): a stated step waits. Settled is what makes two processes
        /// draw one picture; a run timing the streaming path says no (`Rtx::CellStreamer::setSettled`).
        std::optional<bool> mSettled{};

        /// What a change of cells holds the game until it stands (`RtxRenderer::standWhole`), at a door, a load and a
        /// crossing alike: the cells the game stands for itself and what they show, `HoldTier::Near`, the rest of the
        /// drawn reach streaming in behind, nearest cell first — the game's and every harness command's but one; and
        /// the whole reach, `HoldTier::Shown`, for a tour (`RtxTool::VerbPolicy::mStandsAtChange`).
        Rtx::HoldTier mStandsAtChange = Rtx::HoldTier::Near;

        /// The shaders the renderer reads, where not the ones the game compiles in (`shippedShadersOf`): the
        /// harness's sets, which count non-finite stores into the census and keep their source for a profiler,
        /// and outlive the renderer. Never a played session's: the driver's cache is keyed on the modules, and
        /// the game's carry neither.
        std::optional<Rtx::ShaderSet> mShaders{};

        /// What the game's resource caches may hold at most, where the run states it (`Resource::CacheBudget::limit`):
        /// how a machine short of memory loads, on one that is not. Nothing to let them follow the system's memory.
        std::optional<std::uint64_t> mCacheBudget{};

        /// What a stepped run keeps in the caches kept by time; a run on the wall keeps the setting whatever this says.
        SteppedExpiry mSteppedExpiry = SteppedExpiry::Never;

        /// Where the content store stands (`ContentStore::Store`), or nothing for none: a played session's
        /// under the user's cache directory, the harness's where `--content-cache` says.
        std::optional<std::filesystem::path> mContentStore{};

        /// Which kernels the start waits for (`Rtx::KernelSet`): a played session's are the ones a frame
        /// draws with, a run that measures or compares waits for every tuple's so two runs change kernel at
        /// no frame.
        Rtx::KernelSet mKernels = Rtx::KernelSet::Drawing;
    };

    /// What the run was set up with, for the log; said once, where the renderer is made.
    std::string describe(const RunSetup& setup);

    /// The settings the game follows while it runs, as `describe` names them and as a change to one is said
    /// (`RtxRenderer::applyChangedSettings`): one spelling for both, so a log reads one way from start to end.
    std::string describeIndirectLight(bool indirect, std::uint32_t bounceRays);
    std::string describeReach(const Rtx::LandReach& reach);
    std::string describeAnisotropy(std::uint32_t anisotropy);
    std::string describeGamma(float gamma);
    std::string describeHdr(bool hdr);

    /// `validation` raised to what the environment asks of the layers. The two finer levels are asked for by
    /// name and never on by themselves: each costs far more than the core checks, and the game has no command
    /// line to name one. The GPU-assisted layer takes the process down on its own (over a window
    /// `vkWaitForFences` returns `VK_ERROR_DEVICE_LOST` on three runs of four with nothing wrong in the
    /// frame), so `OPENMW_RTX_SYNC_VALIDATION` is the one to reach for in the game, and
    /// `OPENMW_RTX_GPU_VALIDATION` is for a session willing to tell the losses apart. Either raises the level
    /// whatever the build said, as do `OPENMW_RTX_WATCH_SUBMITS` and `OPENMW_RTX_BREADCRUMBS` for their
    /// diagnostics.
    Rtx::ValidationOptions askedValidation(Rtx::ValidationOptions validation);

    /// The backend `OPENMW_RTX_BACKEND` names, Vulkan where it names none. An environment variable and not a
    /// setting: a game on a machine with no device, as upstream's integration tests on CI, has no command
    /// line, and a setting would put a game that draws nothing one menu away from a player.
    RtxBackend askedBackend();

    /// What a played session is made with, where the harness installed nothing: what `[RTX]` leaves a
    /// player, through the one derivation (`RtxSettings`), and the played answer to everything else. The
    /// knobs a measurement turns are a run's and a settings file cannot reach them: one that could once
    /// turned a played game into a fixed-step run for good. The layers are the build's
    /// (`Rtx::sValidationByDefault`). The clock is the wall: the eye adapts in real time and the upscaler
    /// tunes itself against how fast a motion vector was travelled.
    RunSetup playedRunSetup(const std::filesystem::path& cachePath);
}
