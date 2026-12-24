#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <apps/openmw/mwrender/rtx/rtxrun.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/frame/frameextents.hpp>
#include <components/rtx/frame/reconstruction.hpp>

namespace RtxTool
{
    /// What every place of a run stood under: the premises every figure rests on, so two records
    /// that are not one run twice cannot be read as an A/B. The report opens with it, and the record
    /// writes it whole.
    struct BenchHeader
    {
        /// Which suite this came from. Empty where the places were named on the command line, and
        /// where the run is the game measuring itself.
        std::string mSuite;

        /// Whether the build keeps its asserts: a debug build's figure is not one to quote.
        bool mAsserts = false;

        /// Whether the command measures at all: `bench` and `film` do; `shot`, `check`, `scene`
        /// and `noise` draw their frames to look at them, and their tables say so.
        bool mMeasures = false;

        /// Whether a frame is hashed or kept as a picture, which a frame time then carries.
        bool mHashed = false;

        /// Whether a stop turns the weather through its frames.
        bool mTurnsWeather = false;

        /// Whether somebody played the session, whose companion maps are the player's —
        /// `SessionRequest::mPlayed`.
        bool mPlayed = false;

        /// The step every frame stood for, or nothing for the wall — `SessionRequest::mStep`.
        std::optional<float> mStep{};

        /// Everything the renderer was made with, as the command stated it: the profile, the mirror's reach, the
        /// step, whether the walks settle, and the budget.
        MWRender::RunSetup mSetup{};

        Rtx::FrameExtents mExtents{};

        /// What put the run's frames back together, as a frame resolved it: whether the denoisers
        /// ran, what upscaled, whether the ray jittered, where the trace drew from and what its
        /// levels were offset by. **Read off a frame and not off the request**, which an upscaler
        /// overrules: under one the ray always jitters.
        Rtx::Reconstruction mReconstruction{};

        std::uint32_t mMeasured = 0;
        std::uint32_t mWarmup = 0;

        /// Whether the layers were running, which is what says a figure is not one to quote.
        bool mValidating = false;

        /// How much of the process's anonymous memory stood on huge pages once the first place had loaded
        /// (`Platform::Process::hugePageShare`), or nothing where the system does not say. On small pages the host's
        /// rows move as a whole run to run (`Platform::Process::restartOnHugePages`), so two records that differ
        /// here are not one run twice.
        std::optional<float> mHugePageShare{};

        /// Who carried the run's picture (`Platform::Process::desktopSession`), or nothing where the system does
        /// not say. A remote session's frame times are not ones to quote: six flights of an AMD iGPU flown in one
        /// read 20 to 43% over the last in rooms, and their record did not say which session had carried them.
        std::optional<Platform::Process::DesktopSession> mSession{};
    };

    /// The header as the lines the report opens with.
    std::string describeHeader(const BenchHeader& header);

    /// **The record a run writes for comparing against the same run on another commit, a line each** (JSON lines):
    /// `{"header": …}` first, then `{"place": …}` as each place was measured, so a long run adds a line a stop and
    /// one that dies has said how far it came (`RunRecord::save`). Each ends in its line break and holds no other.
    ///
    /// Hand-written rather than through a library: this is numbers and the names of places, and the
    /// alternative is a dependency for the sake of a page.
    std::string recordHeaderLine(const BenchHeader& header);

    /// **The record's version**, in its header: raised when a key changes its name, its place or its meaning, so a
    /// reader holds two records of different versions apart and no tool reads an old one as a new.
    inline constexpr std::uint32_t sRecordVersion = 2;
}
