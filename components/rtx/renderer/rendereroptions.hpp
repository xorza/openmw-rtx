#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include <components/rtx/common/namedenum.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/frame/upscale.hpp>

#include "shaderset.hpp"
#include "verticalsync.hpp"

struct SDL_Window;

namespace Rtx
{
    /// How much of the graphics API's own checking a run loads. One level and not three switches,
    /// because each finer check needs the one under it and the two finer ones are never loaded
    /// together: what each costs and why is the backend's to say.
    enum class ValidationLevel
    {
        Off,

        /// The API's core checks.
        On,

        /// The core checks and the checks of how the device's work is ordered.
        Sync,

        /// The core checks and the checks of what the shaders do on the device.
        Gpu,
    };

    /// How a level is spelled on a command line and in a report. The one list of the names, for
    /// the reason `sUpscaleNames` gives.
    inline constexpr NamedEnum sValidationNames{ std::array{
        std::pair{ ValidationLevel::Off, std::string_view("off") },
        std::pair{ ValidationLevel::On, std::string_view("on") },
        std::pair{ ValidationLevel::Sync, std::string_view("sync") },
        std::pair{ ValidationLevel::Gpu, std::string_view("gpu") },
    } };

    /// Whether the graphics API's validation runs without anyone asking: on outside a Release build,
    /// off there because it costs half the frame rate and allocates on the frame path. The build decides
    /// and no setting does, because a setting would put a developer's diagnostic in a player's
    /// configuration file.
    inline constexpr bool sValidationByDefault = OPENMW_RTX_VALIDATION_BY_DEFAULT;

    /// Whether the validation holds each pipeline against its shaders as the pipeline is made: the code itself, and
    /// what it reads against what the pipeline hands it. A check of the shaders and of how a pipeline is described,
    /// so the same for every process that makes the same pipelines, and one of them is enough to run it.
    enum class ShaderValidation
    {
        Checked,

        /// Left to another run that makes the same pipelines, which whoever asks for this names.
        Skipped,
    };

    /// Developer instrumentation. Nobody enables any of this in a run they care about the frame rate
    /// of, and a backend reads whichever of it its API offers.
    struct ValidationOptions
    {
        ValidationLevel mLevel = ValidationLevel::Off;

        /// Checked wherever validation runs, unless a caller says which other run checks its shaders.
        ShaderValidation mShaders = ShaderValidation::Checked;

        /// Stop the process on the first error. Off for a test suite, which provokes errors
        /// deliberately.
        bool mAbortOnError = true;

        /// Whether somebody asked for this by name rather than a build turning it on. A run that
        /// demanded the validation and cannot have it fails naming what is missing, because an empty
        /// log reads as a clean pass; a build that switched it on by default only warns.
        bool mDemanded = false;

        /// Whether every queue submit is logged as it is made, with what the submitting thread was
        /// doing (`Crash::NoteScope`), and watched to its end before the next: a diagnostic for a
        /// device that stops answering, or a machine that stops with it, whose log then ends on the
        /// submit that never finished. Each costs the overlap of the CPU with the GPU.
        bool mWatchSubmits = false;

        /// Whether the queue writes a buffer marker at each zone it passes, so a lost device names
        /// the last zone each stage reached (AMD's markers, which RADV has too): two writes a zone,
        /// which cost nothing a bench can see, so on in every build.
        bool mMarkers = true;

        /// The same through NVIDIA's checkpoints, which the driver keeps for every command buffer
        /// that sets one: on where the build validates, and asked for by name in any other
        /// (`OPENMW_RTX_BREADCRUMBS`), so a shipped build can report where its device was lost.
        bool mCheckpoints = sValidationByDefault;
    };

    /// What a run decides once of how the renderer works: the knobs the frames are traced under,
    /// which layers watch, and how much video memory it may take. One record, held whole by the
    /// backend's options and by each host's run and assigned whole, so a knob of the run is declared
    /// once.
    struct RunProfile
    {
        /// Everything the run decided once about how the picture is made. The upscaling mode is
        /// fixed for the renderer's lifetime bar `Renderer::setUpscale`, and a build that has no
        /// upscaler refuses anything but `Off` at construction.
        RenderProfile mProfile{};

        /// What the graphics API's validation checks. Carried by the run and never in a settings
        /// file, for the reason `sValidationByDefault` gives.
        ValidationOptions mValidation{};

        /// The video memory the renderer takes its budget to be, in bytes, where the device states
        /// more; nothing to take the device's word. For a run that asks what a smaller card does
        /// with a place: textures are held to a smaller side first, and what still does not fit is
        /// refused. What the frame itself holds is never refused. The harness's, never a played session's.
        std::optional<std::uint64_t> mMemoryBudget{};

        /// The upscaling modes whose frame targets the reserve keeps room for beside the running
        /// mode's, for a run that moves between them (`Renderer::setUpscale`): the reserve stands at
        /// the largest of them from the start, so a move between two leaves the world as it stood.
        /// The harness's, and never a played session's: a player's reserve is the running mode's
        /// alone, which is room the textures stand larger in.
        std::vector<Upscale> mReservedUpscales{};

        /// Where the driver's own code of every pipeline is written as text, a file a pipeline, or
        /// empty for none: what a profiler's instruction view shows, on a device no profiler there
        /// reads. The harness's, and never a played session's.
        std::filesystem::path mPipelineCode{};

        /// Whether each zone of a frame also reads the device's own counters — the instructions it
        /// ran, how busy its units were, how its caches hit (`GpuZones::counters`) — where the device
        /// has them: what a profiler shows of a dispatch, on a device no profiler there reads. The
        /// harness's, and never a played session's: the queries add work to every zone.
        bool mZoneCounters = false;
    };

    /// What a renderer's frames report, chosen once as it is made: the three figures a report reads
    /// and nothing a player does ever reads, made together or not at all.
    enum class Reporting
    {
        /// None of them: the counts' atomics, the zones' timestamps and the digest's pass and buffers
        /// are never made.
        Played,

        /// All of them.
        Measured,
    };

    /// The host's folders a backend may look for a library in.
    struct HostFolders
    {
        std::filesystem::path mUserLocalData;
        std::filesystem::path mGame;
    };

    struct RendererOptions
    {
        /// The compiled shaders of whichever backend this is, which outlive the renderer, and whether
        /// they count their stores that were not finite — `FrameResult::mNotFinite`. The game's
        /// do not, and nor do a measured run's, whose figures are of the game's kernels.
        ShaderSet mShaders;

        /// Where a backend keeps what it compiled, so that a later run need not compile it again.
        /// The user's cache directory (`ConfigurationManager::getCachePath`), because what goes here
        /// is regenerable and worth tens of megabytes. Empty keeps nothing.
        std::filesystem::path mCacheDirectory{};

        /// Where the host keeps its user's local data and its own files, as its configuration names them
        /// (`Files::ConfigurationManager`): what a backend looks for an upscaler's library in, under names of its own.
        /// Empty folders hold none.
        HostFolders mHostFolders{};

        /// The frame's size: what `readPixels` gives back, and what a window shows scaled to fit.
        /// What it is traced at follows from `mRun.mProfile.mUpscale`.
        std::uint32_t mWidth = 1920;
        std::uint32_t mHeight = 1080;

        /// What the run decided once: the profile, the validation and the budget.
        RunProfile mRun{};

        /// Where the frame is shown, or null for a renderer that only reads pixels back. A window
        /// and not a surface, because a surface is a thing an API has.
        SDL_Window* mWindow = nullptr;

        /// How a present paces the frame, where there is a window. Off for a window somebody
        /// steers by hand and for a measured run, which is why off is the default; the game hands
        /// its own setting over, and `Renderer::setVerticalSync` follows a change to it.
        VerticalSync mVerticalSync = VerticalSync::Off;

        /// What the frames report to the host: the hits each frame counts (`FrameResult::mHits`),
        /// the zones it times on the device (`FrameResult::mGpu`), a picture and a digest a frame
        /// may ask back (`FrameOptions::mReadBack`), and what the driver's compiler made of each
        /// pipeline. Measured by default, so a reader who forgets it gets numbers rather than a
        /// silent nought. Not a knob of the run's picture, which is why it is not in the profile. A
        /// played frame still opens its zones, which name the work a lost device was on
        /// (`FaultReport::checkpoint`): what goes is the timestamps and the read of them.
        Reporting mReporting = Reporting::Measured;
    };
}
