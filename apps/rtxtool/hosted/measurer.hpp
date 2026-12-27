#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include <apps/rtxtool/instruments/cardwatch.hpp>
#include <apps/rtxtool/instruments/frametimes.hpp>
#include <apps/rtxtool/instruments/perfcontrol.hpp>
#include <apps/rtxtool/instruments/scenedigest.hpp>
#include <apps/rtxtool/instruments/threadcounters.hpp>
#include <apps/rtxtool/model/measurewindow.hpp>
#include <apps/rtxtool/model/placefigures.hpp>
#include <components/rtx/common/cardaddress.hpp>
#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/options/frameextents.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/renderer/renderer.hpp>

namespace MWRender
{
    struct FrameContext;
    struct FrameReport;
}

namespace RtxTool
{
    class RunRecord;
    class StopWriter;
    struct SessionRequest;
    struct Stop;

    /// Counts a stop's frames and measures them, straight into the place the stop comes to: the
    /// frame series, what the device answered for each frame, the crossings and the arrivals, the
    /// card's clock and who else held it, the hashes and the film's pictures.
    ///
    /// **Holds the run's instruments**, the card watch, perf's fifo and the scene digester, because
    /// each is a thread or a history that outlives a stop.
    class Measurer
    {
    public:
        /// What one frame came to for the stop.
        enum class Verdict
        {
            Going,
            Ended,

            /// The stop cannot go on, `getFailure` says why: a film missing a frame is a film cut
            /// short.
            Failed,
        };

        /// Measures the stops of `request` into `record`.
        Measurer(const SessionRequest& request, RunRecord& record);

        /// Reserves every series at the longest of `stops`, so no measured frame grows one: once their lengths
        /// are settled (`settleStops`).
        void reserve(std::span<const Stop> stops);

        /// Starts watching `card`, the renderer's, once the renderer stands: before the content
        /// loads, so the window before the first stop holds the load, at the card's idle clock,
        /// where a desktop that is drawing shows plainest.
        void watchCard(const Rtx::CardAddress& card) { mCardWatch.watch(card); }

        /// Starts counting `stop`, with the player where the stager put them.
        /// @param stands whether the stop's world is waited for (`Session::standsAt`).
        void begin(const Stop& stop, WorldStands stands);

        /// Frames traced since the stop began, those ahead of the measurement included: what the
        /// trace's sampler and the upscaler's jitter are walked by and what the hashes number their
        /// rows by.
        std::uint32_t getSeen() const { return mProgress.mWindow.getSeen(); }

        /// Which of the stop's measured frames the frame about to be drawn is, counted from nought,
        /// or nothing while it is a frame ahead of them — until a frame drew the whole world, and
        /// the world has run, unpaused, through the warm-up the stop asked for after it. What a
        /// route flies over, a take's track is posed by and a reference is averaged over.
        std::optional<std::uint32_t> getMeasuredIndex() const { return mProgress.mWindow.getMeasuredIndex(); }

        /// `MeasureWindow::getWarmup` of the stop under way: the frames it runs after its world stood whole.
        std::uint32_t getWarmup() const { return mProgress.mWindow.getWarmup(); }

        /// `MeasureWindow::getStands` of the stop under way.
        WorldStands getStands() const { return mProgress.mWindow.getStands(); }

        /// `MeasureWindow::getSinceWhole` of the stop under way.
        std::optional<std::uint32_t> getSinceWhole() const { return mProgress.mWindow.getSinceWhole(); }

        /// Takes one traced frame of `stop`, and with it whatever the device answered for an earlier
        /// one. `Ended` once the stop has measured its length or its route has `arrived`.
        Verdict frame(
            const Stop& stop, const MWRender::FrameContext& context, const MWRender::FrameReport& report, bool arrived);

        /// Closes `stop` on the frame `report` is of, its last measured one: waits out the frames
        /// still on the queue, writes what the stop asked through `writer`, and gives back the place
        /// it came to, `travelled` of its route flown.
        BenchPlace finish(const Stop& stop, const MWRender::FrameContext& context, const MWRender::FrameReport& report,
            float travelled, StopWriter& writer);

        /// Closes a stop that began and measured no place, one that failed while its world arrived or in its
        /// measured frames: what its window started stops, and its refused textures are counted as its own, so the
        /// stop after begins as after a stop that finished.
        void leave(const MWRender::FrameContext& context);

        /// The sample a still's probe is traced with — its first measured frame's — or nothing where
        /// `stop` takes no probe: a hashed still the camera does not fly, whose ray does not jitter,
        /// since a jitter's step moves the motion of a frame against the one before it.
        std::optional<std::uint32_t> probeSample(const Stop& stop) const;

        /// Takes the probe of `stop`, the frame `submitted`, once `finish` has drained the ring: waits
        /// for it, and fails the run where its surface or motion differs from the first measured
        /// frame's (`FrameHashes::probeMoved`). Nothing of it is measured or written.
        void probe(const Stop& stop, Rtx::Renderer& renderer, std::uint64_t submitted);

        /// Why the stop cannot go on, or empty.
        const std::string& getFailure() const { return mFailure; }

        /// The span the last frame taken closed, where that frame was measured: what its figures are taken from,
        /// and what a tour reads a hitch in.
        const std::optional<ClosedSpan>& getMeasuredSpan() const { return mMeasuredSpan; }

    private:
        /// Takes in what the device answered for one frame of `stop`, under the number of the frame
        /// it answers for: the figures a frame has only once the device is done with it, and its
        /// picture. Nothing for a frame ahead of the measurement. Where the run stops on it, what
        /// `renderer` kept of the frame that stored a value not finite is written for the stop to name.
        void answered(const Stop& stop, const Rtx::FrameResult& finished, Rtx::Renderer& renderer);

        /// Writes what `renderer` kept of the frame that stored a value not finite into the run's folder
        /// for them, and says where in the failure; says why where it could not.
        void writeNotFiniteFrame(Rtx::Renderer& renderer);

        /// Hashes a frame's picture into the record, and writes it where the request asked for the
        /// pictures themselves, at `extents`.
        void keepPicture(const Rtx::FrameResult& finished, const Rtx::FrameExtents& extents);

        /// Writes a film's frame as the numbered picture it is, where `finished` is one.
        void writeFilmFrame(const Stop& stop, const Rtx::FrameResult& finished, const Rtx::FrameExtents& extents);

        /// What one stop has come to so far. `restart` rather than an assignment from a default,
        /// because the series are reserved once for the longest stop of the run.
        struct Progress
        {
            /// Which frames are measured, and which span each closes.
            MeasureWindow mWindow;

            /// The backend's number of the first measured frame, so a result that comes back once
            /// the measurement began can say whether the frame it answers for was measured.
            std::uint64_t mFirstMeasured = 0;

            /// How long the measured frames took between them, and what they wrote that was not
            /// finite.
            double mWallMs = 0.0;
            Rtx::NotFinite mNotFinite;

            /// What put the last measured frame back together, off its own result: the frame the
            /// stop's checks and the record's header describe.
            Rtx::Reconstruction mReconstruction{};

            /// Which frame of the film each frame in flight is, by the backend's number: a picture
            /// comes back a frame or two after the frame it was traced as, and is numbered by that.
            /// Room for one on the device in each slot and one finished in each that the ring has
            /// not reported yet.
            struct FilmFrame
            {
                std::uint64_t mFrame = 0;
                std::uint32_t mNumber = 0;
            };
            using FilmFrames = std::array<FilmFrame, std::size_t{ 2 } * Rtx::sFramesInFlight>;
            FilmFrames mFilmFrames{};
            std::size_t mFilmPending = 0;

            /// How many measured frames the world stood paused on, and what paused it: named on the first paused
            /// frame ahead of the measurement and again on the first paused measured frame, so each names its own
            /// cause (`Staging::describePause`). Twice at most and never per frame.
            std::uint32_t mPausedFrames = 0;
            std::string mPausedBy;

            FrameSamples mSamples;

            GpuBreakdown mGpu;
            HoldTimes mHold;

            /// What the stop comes to, as it is measured: the crossings, the arrivals, the overlap and
            /// how much of the last frame hit something go straight in, and the rest at `finish`.
            BenchPlace mPlace;

            /// Empties it for the next stop, keeping the room the frame series and the zones' rows grew. Every field
            /// not named is reset by being unnamed, so a field added is reset whether or not its author remembered.
            void restart() { Rtx::reuseKeeping(*this, &Progress::mSamples, &Progress::mGpu); }
        };

        const SessionRequest& mRequest;
        RunRecord& mRecord;

        /// perf's control fifo, held for the whole run so every stop brackets its own frames.
        PerfControl mProfiling;

        /// Whether the window before the first place was said, which is said once.
        bool mBeforeSaid = false;

        /// The card, watched from the session's start: its clock across each stop's measured
        /// frames, and who held it through every window of the run. Held rather than made per
        /// stop, because what it owns is a thread.
        CardWatch mCardWatch;

        /// The processor's counters of the frame thread, which makes the measurer, over each stop's
        /// measured frames.
        ThreadCounters mCounters;

        /// What a hashed frame's scene columns come from, kept so a frame pays for what moved.
        SceneDigester mDigester;

        Progress mProgress;

        /// How many textures the scene had refused when the last stop ended, measured or not: what the next stop's
        /// `textures-readable` counts its own refusals from (`StopFacts::mTexturesRefusedBefore`).
        std::uint32_t mTexturesRefused = 0;

        /// Whether no stop stands open: `begin` opens one and `finish` or `leave` closes it, which `begin` asserts
        /// of the stop before.
        bool mClosed = true;

        std::string mFailure;
        std::optional<ClosedSpan> mMeasuredSpan;
    };
}
