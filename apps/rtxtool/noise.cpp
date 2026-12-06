#include "noise.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <osg/Vec3f>

#include <apps/rtxtool/instruments/jsontext.hpp>
#include <apps/rtxtool/instruments/png.hpp>
#include <apps/rtxtool/instruments/reportfile.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/pictureshelf.hpp>
#include <components/debug/debugging.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/result.hpp>
#include <components/rtx/frame/exposurerule.hpp>

namespace RtxTool
{
    namespace
    {
        /// Where the stop called `name` writes the picture `suffix` names, which is where the judge
        /// finds it on the shelf.
        std::filesystem::path noisePicture(
            const std::filesystem::path& folder, const std::string_view name, const std::string_view suffix)
        {
            return folder / std::format("{}{}.png", name, suffix);
        }
    }

    Result<NoiseFrame, std::string> noiseFrameFor(const std::uint32_t cut, const bool flies)
    {
        const auto barAfter
            = [](const std::uint32_t frames) { return HeldFrames{ .mAfter = frames, .mMost = sNoiseBarFrames }; };
        if (cut > 0 && flies)
            return Err{ std::string(
                "--cut takes the frame standing after a cut, and --strafe and --walk fly it in: name one") };

        if (flies)
            return NoiseFrame{ .mWarmup = std::nullopt, .mBar = barAfter(sNoiseFlightFrames) };
        if (cut > 0)
            return NoiseFrame{ .mWarmup = cut - 1, .mBar = barAfter(cut + 1) };
        return NoiseFrame{ .mWarmup = std::nullopt, .mBar = barAfter(sHistoryFrames + 2) };
    }

    ExitStatus judgeNoise(const PictureShelf& drawn, const std::filesystem::path& wrote,
        const std::span<const NoiseSide> places, const std::uint32_t barFrames, std::vector<NoiseFigures>& measured)
    {
        // A run that measured nothing has not shown that anything is as clean as its bar.
        if (places.empty())
        {
            Debug::getRawStdout() << "  no place was measured\n";
            return ExitStatus::Failed;
        }

        std::uint32_t noisier = 0;
        std::uint32_t missing = 0;
        for (const NoiseSide& side : places)
        {
            const std::string& place = side.mPlace;
            const std::array<std::filesystem::path, 5> files{ noisePicture(wrote, side.mFrame, ""),
                noisePicture(wrote, side.mFrame, sNoiseMeanSuffix), noisePicture(wrote, side.mBar, sNoiseBarSuffix),
                noisePicture(wrote, side.mBar, sNoiseBarLimitSuffix),
                noisePicture(wrote, side.mReference, sNoiseReferenceSuffix) };
            std::array<const PngImage*, 5> pictures{};
            std::ranges::transform(files, pictures.begin(), [&](const auto& file) { return drawn.find(file); });
            const auto unwritten = std::ranges::find(pictures, nullptr);
            if (unwritten != pictures.end())
            {
                Debug::getRawStdout() << std::format("  {:<28} {} was not written\n", place,
                    Files::pathToUnicodeString(files[static_cast<std::size_t>(unwritten - pictures.begin())]));
                ++missing;
                continue;
            }

            const PngImage& single = *pictures[0];
            const PngImage& frameMean = *pictures[1];
            const PngImage& barMean = *pictures[2];
            const PngImage& barLimit = *pictures[3];
            const PngImage& reference = *pictures[4];
            const PictureError frame = measureError(single, frameMean);
            const PictureError bar = measureError(barMean, barLimit);
            const std::optional<double> frameBias = blurredDifference(frameMean, reference, sNoiseBiasBlur);
            const std::optional<double> barBias = blurredDifference(barLimit, reference, sNoiseBiasBlur);
            const std::optional<double> fireflies = fireflyShare(single, reference);
            const std::optional<TileNoise> tile = worstTile(single, frameMean, barMean, barLimit);
            if (frame.mMismatched || bar.mMismatched || !frameBias.has_value() || !barBias.has_value()
                || !fireflies.has_value() || !tile.has_value())
            {
                Debug::getRawStdout() << std::format("  {:<28} a picture is of another size than the others\n", place);
                ++missing;
                continue;
            }

            const NoiseFigures& figures = measured.emplace_back(NoiseFigures{ .mPlace = place,
                .mNoise = frame,
                .mBarNoise = bar,
                .mBias = *frameBias,
                .mBarBias = *barBias,
                .mFireflies = *fireflies,
                .mWorstTile = *tile });
            if (!figures.clean())
                ++noisier;

            Debug::getRawStdout() << std::format(
                "  {:<28} noise: frame mean {:.2f} p99 {:.2f}, {} averaged mean {:.2f} p99 {:.2f} — {}; "
                "bias: frame {:.2f}, {} averaged {:.2f}; fireflies {:.2f} in a thousand; worst tile at {},{}: "
                "frame mean {:.2f}, averaged {:.2f}\n",
                place, frame.mMean, frame.mP99, barFrames, bar.mMean, bar.mP99,
                figures.clean() ? "as clean" : "noisier", figures.mBias, barFrames, figures.mBarBias,
                figures.mFireflies, tile->mX, tile->mY, tile->mNoise, tile->mBarNoise);
        }

        if (noisier == 0 && missing == 0)
        {
            Debug::getRawStdout() << std::format("  every frame is as clean as {} frames averaged\n", barFrames);
            return ExitStatus::Passed;
        }

        Debug::getRawStdout() << std::format(
            "  {} of {} frames noisier than {} frames averaged, {} could not be measured\n", noisier, places.size(),
            barFrames, missing);
        return missing > 0 ? ExitStatus::Failed : ExitStatus::Differed;
    }

    std::vector<NoiseSide> sidesStood(
        const std::span<const NoiseSide> sides, const std::span<const std::string> passedOver)
    {
        std::vector<NoiseSide> stood;
        stood.reserve(sides.size());
        std::ranges::copy_if(sides, std::back_inserter(stood),
            [&](const NoiseSide& side) { return std::ranges::find(passedOver, side.mFrame) == passedOver.end(); });
        return stood;
    }

    Result<void, std::string> writeNoiseRecord(
        const std::filesystem::path& path, const std::span<const std::vector<NoiseFigures>> sides)
    {
        std::ostringstream file;
        file << "{\"sides\": [";
        for (std::size_t side = 0; side < sides.size(); ++side)
        {
            file << (side == 0 ? "\n  [" : ",\n  [");
            for (std::size_t at = 0; at < sides[side].size(); ++at)
            {
                const NoiseFigures& place = sides[side][at];
                file << (at == 0 ? "\n    " : ",\n    ")
                     << std::format(R"({{"place": {}, "mean": {}, "p99": {}, "barMean": {}, )"
                                    R"("barP99": {}, "bias": {}, "barBias": {}, "fireflies": {}, )"
                                    R"("tileX": {}, "tileY": {}, "tileMean": {}, "tileBarMean": {}, "clean": {}}})",
                            jsonString(place.mPlace), jsonNumber(place.mNoise.mMean, 4),
                            jsonNumber(place.mNoise.mP99, 4), jsonNumber(place.mBarNoise.mMean, 4),
                            jsonNumber(place.mBarNoise.mP99, 4), jsonNumber(place.mBias, 4),
                            jsonNumber(place.mBarBias, 4), jsonNumber(place.mFireflies, 4), place.mWorstTile.mX,
                            place.mWorstTile.mY, jsonNumber(place.mWorstTile.mNoise, 4),
                            jsonNumber(place.mWorstTile.mBarNoise, 4), place.clean());
            }
            file << "\n  ]";
        }
        file << "\n]}\n";

        return writeReport(path, file.view());
    }

    namespace
    {
        /// The truth a side is held against traces unfiltered, every frame a draw of its own
        /// (`ReconstructionRequest::unfiltered`): a frame that reused the ones before it is not another sample of
        /// the truth. Its indirect light stays the run's, since a traced bounce and none are two integrands.
        Rtx::ReconstructionRequest referenceOf(const Rtx::ReconstructionRequest& side)
        {
            Rtx::ReconstructionRequest truth = side.unfiltered();
            truth.mJitter = true;
            truth.mNoise = Rtx::NoiseSource::WhiteHash;
            // The truth reads every texture at the level its footprint asks, whatever the run's epsilon: a reference
            // that moved with it would take the frame's softness for its own and report no bias at all.
            truth.mLevelEpsilon = 0.0f;
            // **And draws every source for its bit**: a floor rides a minor source's light on
            // another's shadow, which is the bias the A/B of the floor measures.
            truth.mSampling.mShadowFloor = 0.0f;
            // And weighs every lamp, which a fixed count of candidates estimates.
            truth.mSampling.mLampCandidates = 0u;
            return truth;
        }
    }

    NoisePlan planNoise(const NoiseAsk& ask)
    {
        const Rtx::ReconstructionRequest& played = ask.mPlayed;
        const std::optional<Rtx::ReconstructionRequest>& versus = ask.mVersus;
        const std::filesystem::path& folder = ask.mFolder;

        // The bar traces unfiltered too, for the reason `referenceOf` gives: a frame of the bar is a sample of what
        // the frame converges to. So the other side traces its own only where its unfiltered frames trace otherwise.
        const bool ownBar = versus.has_value() && versus->unfiltered() != played.unfiltered();
        // And its own reference only where the truth it traces is another: a switch the truth sets for itself (the
        // jitter, the noise, the level epsilon, the floor, the lamps it weighs) leaves the first side's, which is
        // 256 frames a place not traced twice. Every field the truth keeps is one the unfiltered request keeps, so
        // an own reference comes with an own bar.
        const bool ownReference = versus.has_value() && referenceOf(*versus) != referenceOf(played);
        assert(!ownReference || ownBar);
        const Rtx::ExposureRule held = Rtx::HeldExposure{};

        // One picture of `place` after `frames` frames: their sum where `summed`, and the last of
        // them where not.
        const auto picture
            = [&](const Stop& place, const std::string_view suffix, const std::uint32_t frames, const bool summed,
                  const std::optional<Rtx::ReconstructionRequest>& reconstruction,
                  const std::optional<Rtx::ExposureRule>& exposure, const std::optional<Rtx::Upscale> upscale) {
                  Stop stop = place;
                  stop.mPlace.mName += suffix;
                  measureFrames(stop, frames);
                  stop.mSchedule.mAccumulate = summed ? frames : 0;
                  stop.mSchedule.mReconstruction = reconstruction;
                  stop.mSchedule.mExposure = exposure;
                  stop.mSchedule.mUpscale = upscale;
                  stop.mActions.mCapture = Actions::Capture{ .mFile = noisePicture(folder, stop.mPlace.mName, "") };
                  return stop;
              };

        const float strafe = ask.mStrafe;
        const float walk = ask.mWalk;
        const bool flies = strafe > 0.0f || walk != 0.0f;

        // Each leg's frame is held to the samples a shown pixel its history could hold
        // (`noiseFrameFor`), standing as well.
        const Result<NoiseFrame, std::string> taken = noiseFrameFor(ask.mCut, flies);
        if (!taken.isOk())
            throw std::runtime_error(taken.error());
        const NoiseFrame& leg = taken.value();

        // The frame's own stop, flying in where the line asks: a route that holds the world, so
        // the frame flies through the world the reference stands in (`applyPolicy`).
        const auto frame = [&](const Stop& place, const Rtx::ReconstructionRequest& side) {
            Stop stop = picture(place, "", flies ? sNoiseFlightFrames : 1, false, side, held, std::nullopt);
            if (leg.mWarmup.has_value())
                stop.mSchedule.mSpec.mWarm = BenchSpan::frames(*leg.mWarmup);
            if (!flies)
                return stop;

            if (!place.mPlace.mStand.mEye.has_value())
                throw std::runtime_error(std::format(
                    "--strafe and --walk need a place that names an eye, and {} names none", place.mPlace.mName));

            // An eye that started past the point it faces would fly in facing backwards.
            if (walk < 0.0f
                && -walk >= osg::Vec3f(place.mPlace.mStand.getLook() - *place.mPlace.mStand.mEye)
                        * place.mPlace.mStand.getLevelAhead())
                throw std::runtime_error(
                    std::format("--walk={} starts past the point {} faces", walk, place.mPlace.mName));

            Approach approach = stop.mPlace.mStand.approachFrom(strafe, walk, ask.mStep, sNoiseFlightFrames);
            stop.mPlace.mStand = std::move(approach.mFrom);
            stop.mSchedule.mMotion = approach.mRoute;
            return stop;
        };

        // **The sample offsets are each stop's place in a whole side**, so the other side draws
        // what the first drew, and an A/B compares two reconstructions of one set of draws. A side
        // that asks what the first asked took the frame to the byte at the glow-lit chamber, and
        // the frame's mean to within 50 bytes of 8.3 million, each by one level, which no figure
        // of the report showed: the card's arithmetic under the wavelet
        // (`docs/architecture.md`, the denoiser), which two runs differ by too. The places:
        // the reference, the bar, the bar's limit's draws, the frame, the frame's mean's draws.
        constexpr std::size_t stopsASide = 3 + 2 * sNoiseMeanDraws;
        static_assert(stopsASide * std::uint64_t{ sNoiseSampleStride } <= ~std::uint32_t{ 0 },
            "the sample offsets of one place past what a frame number holds");
        const auto offsetAt = [](const std::size_t at, const std::uint32_t later) {
            return static_cast<std::uint32_t>(at * sNoiseSampleStride) + later;
        };

        // `sNoiseMeanDraws` draws of `drawn`, at the places from `at` on, each adding its last
        // frame to the mean `suffix` names, as shown.
        const auto drawMean = [&](const Stop& place, const Stop& drawn, const std::string_view suffix,
                                  const std::size_t at, const std::uint32_t later, std::vector<Stop>& into) {
            for (std::uint32_t draw = 0; draw < sNoiseMeanDraws; ++draw)
            {
                Stop again = drawn;
                again.mPlace.mName = place.mPlace.mName + std::string(suffix);
                again.mActions.mCapture.reset();
                again.mActions.mMean = Actions::Mean{
                    .mFile = noisePicture(folder, place.mPlace.mName, suffix),
                    .mOf = sNoiseMeanDraws,
                };
                again.mSchedule.mSampleOffset = offsetAt(at + draw, later);
                into.push_back(std::move(again));
            }
        };

        // One side of a place: its reference where `reference` asks, its bar and the bar's limit
        // where `bar` asks, then its frame and the frame's mean.
        //
        // **The bar and its limit start their samples as much later as their warm-up is shorter**
        // than a filtered picture's, so each measured frame draws what it drew when they warmed
        // over `sHistoryFrames`: what moved is the air's tail alone.
        const auto drawSide = [&](const Stop& place, const Rtx::ReconstructionRequest& side, const bool reference,
                                  const bool bar, std::vector<Stop>& into) {
            if (reference)
            {
                Stop truth = picture(place, sNoiseReferenceSuffix, sNoiseReferenceFrames, true, referenceOf(side),
                    std::nullopt, Rtx::Upscale::Off);
                truth.mActions.mCapture->mDepth = Actions::Capture::Depth::Deep;
                truth.mSchedule.mSampleOffset = offsetAt(0, 0);
                into.push_back(std::move(truth));
            }
            if (bar)
            {
                // Unfiltered at a held exposure, so the air's is its one history (`sAirFrames`).
                const std::uint32_t shortened = sHistoryFrames - sAirFrames;
                // No length of its own here: its frames summed, as many as the frame's history holds samples
                // (`NoiseFrame::mBar`), which the session counts once the renderer has made the run's extents.
                Stop averaged = picture(place, sNoiseBarSuffix, 0, false, side.unfiltered(), held, Rtx::Upscale::Off);
                averaged.mSchedule.mHeld = leg.mBar;
                averaged.mSchedule.mSpec.mWarm = BenchSpan::frames(sAirFrames);
                averaged.mSchedule.mSampleOffset = offsetAt(1, shortened);
                into.push_back(averaged);
                drawMean(place, averaged, sNoiseBarLimitSuffix, 2, shortened, into);
            }
            Stop judged = frame(place, side);
            judged.mSchedule.mSampleOffset = offsetAt(2 + sNoiseMeanDraws, 0);
            into.push_back(judged);
            drawMean(place, judged, sNoiseMeanSuffix, 3 + sNoiseMeanDraws, 0, into);
        };

        NoisePlan plan;
        plan.mBar = leg.mBar;
        plan.mOwnBar = ownBar;
        plan.mOwnReference = ownReference;
        plan.mStops.reserve(ask.mPlaces.size() * stopsASide * (versus.has_value() ? 2 : 1));
        plan.mSides.reserve(ask.mPlaces.size());
        plan.mVersusSides.reserve(versus.has_value() ? ask.mPlaces.size() : 0);
        for (const Stop& place : ask.mPlaces)
        {
            plan.mSides.push_back(NoiseSide{ .mPlace = place.mPlace.mName,
                .mFrame = place.mPlace.mName,
                .mBar = place.mPlace.mName,
                .mReference = place.mPlace.mName });
            drawSide(place, played, true, true, plan.mStops);
            if (!versus.has_value())
                continue;

            // After the first side's reference, whose exposure every picture after it holds.
            Stop other = place;
            other.mPlace.mName += sNoiseVersusSuffix;
            plan.mVersusSides.push_back(NoiseSide{ .mPlace = place.mPlace.mName,
                .mFrame = other.mPlace.mName,
                .mBar = ownBar ? other.mPlace.mName : place.mPlace.mName,
                .mReference = ownReference ? other.mPlace.mName : place.mPlace.mName });
            drawSide(other, *versus, ownReference, ownBar, plan.mStops);
        }

        return plan;
    }
}
