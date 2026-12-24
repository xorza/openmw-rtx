#include "benchrun.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <components/rtx/common/namedenum.hpp>
#include <components/rtx/frame/frameextents.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/renderer/framereport.hpp>

#include "blockfile.hpp"
#include "placereport.hpp"

namespace RtxTool
{
    namespace
    {
        /// One check: the word it is asked for by, and whether a stop is shaped to answer it.
        struct CheckRow
        {
            Check mCheck;
            std::string_view mName;

            /// A claim a stop is not shaped for answers something else, so it is left out rather
            /// than counted as a failure: a crossing count needs a route to cross anything with,
            /// and only the view says whether there is one.
            bool (*mCanAsk)(const Stop& stop, const Rtx::RenderProfile& profile);
        };

        constexpr bool always(const Stop&, const Rtx::RenderProfile&)
        {
            return true;
        }

        constexpr bool routed(const Stop& stop, const Rtx::RenderProfile&)
        {
            return stop.mSchedule.getRoute() != nullptr;
        }

        /// A route or a track arrives at cells, and an arrival that rebuilds the scene, or places it twice in one
        /// frame, drains the ring.
        constexpr bool unrouted(const Stop& stop, const Rtx::RenderProfile&)
        {
            return std::holds_alternative<Stands>(stop.mSchedule.mMotion);
        }

        /// **Asked of a stop that stands still.** A route or a track leaves the camera wherever it flew to and
        /// `Stand` names only where it set off from, so the two legitimately differ by the whole flight.
        constexpr bool standingStill(const Stop& stop, const Rtx::RenderProfile& profile)
        {
            return stop.mPlace.mStand.mEye.has_value() && !stop.mSchedule.mFreeCamera && unrouted(stop, profile);
        }

        /// A stop that names its weather and turns none: one that turns stands under each weather of
        /// the turn in its time.
        constexpr bool namesItsSky(const Stop& stop, const Rtx::RenderProfile&)
        {
            return stop.mPlace.mSky.mWeather.has_value() && stop.mSchedule.mTurnThrough.empty();
        }

        /// A hold a run did not ask for cannot come out short.
        constexpr bool held(const Stop&, const Rtx::RenderProfile& profile)
        {
            return profile.mStressOverlapMs > 0.0;
        }

        /// Every check, the word it is asked for by, and when it may be asked.
        ///
        /// The one list, so a check renamed here is renamed on the command line and in the report at once, and a
        /// check added here reaches the runner and says what it may be asked of. What a check answers is
        /// `StopWriter::checkHolds`, which needs the game and so stays in the harness.
        constexpr std::array sChecks{
            CheckRow{ Check::WalkTwice, "walk-twice", always },
            CheckRow{ Check::SurfacesDescribed, "surfaces-described", always },
            CheckRow{ Check::LightsPlaced, "lights-placed", always },
            CheckRow{ Check::GroundReaches, "ground-reaches", always },
            CheckRow{ Check::GroundStands, "ground-stands", always },
            CheckRow{ Check::LightsNotDoubled, "lights-not-doubled", always },
            CheckRow{ Check::StaticsNotDoubled, "statics-not-doubled", always },
            CheckRow{ Check::GatesAgree, "gates-agree", always },
            CheckRow{ Check::TexturesReadable, "textures-readable", always },
            CheckRow{ Check::RoomsHeld, "rooms-held", always },
            CheckRow{ Check::CameraStands, "camera-stands", standingStill },
            CheckRow{ Check::SkyNamed, "sky-named", namesItsSky },
            CheckRow{ Check::CrossingsAppend, "crossings-append", routed },
            CheckRow{ Check::FramesOverlap, "frames-overlap", unrouted },
            CheckRow{ Check::QueueHeld, "queue-held", held },
            CheckRow{ Check::Finite, "finite", always },
        };

        constexpr std::array<Check, sChecks.size()> sEvery = [] {
            std::array<Check, sChecks.size()> every{};
            for (std::size_t at = 0; at < sChecks.size(); ++at)
                every[at] = sChecks[at].mCheck;
            return every;
        }();

        // With `StopWriter::checkHolds`'s switch, which names every enumerator and no default, a
        // check added to the enum stops the build until it has a row here and an answer there.
        static_assert(
            Rtx::coversFromNought(sEvery), "every Check has one row in sChecks, and the rows are the enumerators");

        const CheckRow& rowOf(const Check check)
        {
            const auto found = std::find_if(
                sChecks.begin(), sChecks.end(), [check](const CheckRow& row) { return row.mCheck == check; });
            assert(found != sChecks.end() && "a check with no row: sEvery's assertion holds this shut");
            return *found;
        }
    }

    std::string_view checkName(const Check check)
    {
        return rowOf(check).mName;
    }

    std::span<const Check> everyCheck()
    {
        return sEvery;
    }

    bool canAsk(const Check check, const Stop& stop, const Rtx::RenderProfile& profile)
    {
        return rowOf(check).mCanAsk(stop, profile);
    }

    std::uint32_t HeldFrames::under(const Rtx::FrameExtents& traced) const
    {
        const std::uint64_t tracedPixels = std::uint64_t{ traced.mRenderWidth } * traced.mRenderHeight;
        const std::uint64_t shownPixels = std::uint64_t{ traced.mOutputWidth } * traced.mOutputHeight;
        assert(shownPixels > 0 && "extents no renderer made");
        const std::uint64_t held = mAfter * tracedPixels / shownPixels;
        return static_cast<std::uint32_t>(std::clamp<std::uint64_t>(held, 1, mMost));
    }

    void measureFrames(Stop& stop, const std::uint32_t frames)
    {
        stop.mSchedule.mSpec
            = BenchSpec{ .mRun = BenchSpan::frames(frames), .mWarm = BenchSpan::frames(sHistoryFrames) };
    }

    bool Actions::walksTwice() const
    {
        return mWalkTwice || std::ranges::find(mChecks, Check::WalkTwice) != mChecks.end();
    }

    std::optional<std::string> SessionRequest::stopAt(const Rtx::FrameResult& finished) const
    {
        if (!mPlayed || finished.mNotFinite.total() == 0)
            return std::nullopt;

        return std::format("frame {}: {}", finished.mFrame, describeNotFinite(finished.mNotFinite));
    }

    namespace
    {
        /// Why `who` cannot be traced at `upscale` with `asked` under an upscaler that takes `input`, or nothing.
        std::optional<std::string> refusalAt(const std::string_view who, const Rtx::Upscale upscale,
            const Rtx::ReconstructionRequest& asked, const Rtx::UpscalerInput input)
        {
            if (asked.mDenoise || Rtx::rendererFilters(upscale, input))
                return std::nullopt;
            return std::format(
                "{} asks for the light unfiltered at the {} mode, and the upscaler filters the "
                "light itself there: name --filter=true or another --upscaler",
                who, Rtx::sUpscaleNames.name(upscale));
        }
    }

    std::optional<std::string> refusalOf(const Rtx::RenderProfile& profile, const Rtx::UpscalerInput input)
    {
        return refusalAt("the run", profile.mUpscale, profile.mReconstruction, input);
    }

    Result<std::vector<Stop>, std::string> settleStops(
        std::vector<Stop> stops, const Rtx::RenderProfile& profile, const TracedUnder& under)
    {
        for (const Stop& stop : stops)
            if (std::optional<std::string> refused
                = refusalAt(stop.mPlace.mName, stop.mSchedule.mUpscale.value_or(profile.mUpscale),
                    stop.mSchedule.mReconstruction.value_or(profile.mReconstruction), under.mInput);
                refused.has_value())
                return Err{ std::move(*refused) };

        for (Stop& stop : stops)
        {
            Schedule& schedule = stop.mSchedule;
            if (!schedule.mHeld.has_value())
                continue;

            const std::uint32_t frames = schedule.mHeld->under(under.mExtents);
            schedule.mSpec.mRun = BenchSpan::frames(frames);
            schedule.mAccumulate = frames;
            schedule.mHeld.reset();
        }
        return stops;
    }

    MWRender::RunSetup SessionRequest::rendererSetup() const
    {
        MWRender::RunSetup setup = mSetup;
        std::vector<Rtx::Upscale>& reserved = setup.mRun.mReservedUpscales;
        reserved.assign(1, setup.mRun.mProfile.mUpscale);
        for (const Stop& stop : mStops)
            if (stop.mSchedule.mUpscale.has_value())
                reserved.push_back(*stop.mSchedule.mUpscale);

        std::ranges::sort(reserved);
        reserved.erase(std::ranges::unique(reserved).begin(), reserved.end());
        return setup;
    }
}
