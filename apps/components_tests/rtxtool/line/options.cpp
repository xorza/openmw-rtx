#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <boost/program_options/errors.hpp>
#include <boost/program_options/options_description.hpp>
#include <boost/program_options/parsers.hpp>
#include <boost/program_options/variables_map.hpp>

#include <apps/components_tests/rtx/support/refusal.hpp>
#include <apps/openmw/mwrender/rtx/run/rtxbackend.hpp>
#include <apps/rtxtool/line/framed.hpp>
#include <apps/rtxtool/line/options.hpp>
#include <apps/rtxtool/line/plans.hpp>
#include <apps/rtxtool/line/runfolder.hpp>
#include <apps/rtxtool/line/toolline.hpp>
#include <apps/rtxtool/line/verbs.hpp>
#include <apps/rtxtool/model/film.hpp>
#include <apps/rtxtool/model/frameuse.hpp>
#include <apps/rtxtool/model/linerefused.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/measures/worldposition.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/base/frameextents.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/frame/upscaledframe.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/sky/weather.hpp>
#include <components/testing/death.hpp>
#include <components/testing/util.hpp>
#include <components/upscaling/upscaling.hpp>

namespace RtxTool {
namespace {
namespace bpo = boost::program_options;

constexpr Vitals::Flag sSlow{ .mName = "slow", .mWeight = Vitals::Weight::Cost };
constexpr std::array sFlags{ &sSlow };

/// What a command line comes to, parsed against the harness's own description.
bpo::parsed_options parse(const ToolOptions& options, const std::vector<std::string>& line) {
    return bpo::command_line_parser(line).options(options.mDescription).run();
}

/// What `arguments` come to for `verb`, read as the harness reads a line: parsed against its own
/// description, with no configuration file.
ToolLine lineOf(const ToolOptions& options, const std::vector<std::string>& arguments, const Verb verb) {
    Disk::FileSystem disk;
    bpo::variables_map variables;
    bpo::store(parse(options, arguments), variables);
    bpo::notify(variables);
    return options.read(disk, variables, verb);
}

/// What refuses a line read for `verb`, or that nothing did.
std::string refusalOf(const ToolOptions& options, const std::vector<std::string>& arguments, const Verb verb) {
    return Rtx::Testing::refusalOf([&] { lineOf(options, arguments, verb); });
}

/// What `--validation` comes to when nobody names it, which is what `makeOptions` is told.
std::string_view defaultValidation(const Rtx::ValidationLevel byDefault) {
    const ToolLine line = lineOf(makeOptions(byDefault, sFlags), {}, Verb::Shot);
    EXPECT_FALSE(line.mValidation.mDemanded) << "a level nobody named is demanded";
    return Rtx::sValidationNames.name(line.mValidation.mLevel);
}

/// **The other side of `noise --versus` changes the one switch it names**, read as the line would
/// read it, and keeps every other where the line put it.
/// A switch named alone takes its implicit value; naming the line's own value is the same side
/// again. Each switch `--versus` may name is one the reader reads: at a value other than the
/// default, it moves the request. A name no reconstruction reads, and a value its switch
/// refuses, are refused.
TEST(RtxToolOptionsTest, theOtherSideChangesTheOneSwitchItNames) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    const std::vector<std::string> playedLine{ "--antilag=false", "--lamp-candidates=4", "--antifirefly=false" };
    const Rtx::ReconstructionRequest played = lineOf(options, playedLine, Verb::Noise).mFrame.mReconstruction;
    ASSERT_FALSE(played.mFilters.mAntilag);
    ASSERT_EQ(played.mSampling.mLampCandidates, 4u);

    Rtx::ReconstructionRequest ringed = played;
    ringed.mFilters.mAntiFirefly = true;
    EXPECT_EQ(options.versus(played, "antifirefly=true"), ringed);
    EXPECT_EQ(options.versus(played, "antifirefly"), ringed) << "the implicit value";
    std::vector<std::string> versusLine = playedLine;
    versusLine.emplace_back("--versus=antifirefly");
    const ToolLine::Noise noise = lineOf(options, versusLine, Verb::Noise).mNoise;
    EXPECT_EQ(noise.mAsked, "antifirefly");
    EXPECT_EQ(noise.mVersus, ringed) << "the line's own other side is over the line's own switches";
    EXPECT_EQ(lineOf(options, {}, Verb::Noise).mNoise.mVersus, std::nullopt);
    Rtx::ReconstructionRequest every = played;
    every.mSampling.mLampCandidates = 0;
    EXPECT_EQ(options.versus(played, "lamp-candidates=0"), every);
    EXPECT_EQ(options.versus(played, "antilag=false"), played) << "the same side again";

    const std::array<std::pair<std::string_view, std::string_view>, sReconstructionSwitches.size()> moved{ {
        { "filter", "false" },
        { "jitter", "true" },
        { "noise", "white-hash" },
        { "level-epsilon", "0.5" },
        { "shadow-floor", "0.25" },
        { "lamp-candidates", "0" },
        { "indirect", "false" },
        { "bounce-rays", "4" },
        { "relief", "false" },
        { "soft-edge-dither", "false" },
        { "water-interleave", "false" },
        { "antilag", "false" },
        { "history-fix", "false" },
        { "dual-motion", "false" },
        { "antifirefly", "false" },
        { "lamp-motion", "false" },
        { "history-seconds", "0.5" },
        { "layer-history-seconds", "0.1" },
    } };
    const Rtx::ReconstructionRequest plain = lineOf(options, {}, Verb::Noise).mFrame.mReconstruction;
    EXPECT_EQ(plain, Rtx::ReconstructionRequest{});
    for (std::size_t at = 0; at < moved.size(); ++at) {
        EXPECT_EQ(moved[at].first, sReconstructionSwitches[at]);
        EXPECT_NE(options.versus(plain, std::format("{}={}", moved[at].first, moved[at].second)), plain)
            << moved[at].first << " is not read";
    }

    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { options.versus(played, "gamma=2.2"); }),
        "--versus=gamma=2.2 names no switch of the reconstruction, which are filter, jitter, noise, "
        "level-epsilon, shadow-floor, lamp-candidates, indirect, bounce-rays, relief, soft-edge-dither, "
        "water-interleave, antilag, history-fix, dual-motion, antifirefly, lamp-motion, history-seconds, "
        "layer-history-seconds"
    );
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { options.versus(played, "noise=sideways"); }),
        "--noise is \"sideways\", and takes blue-noise or white-hash"
    );
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { options.versus(played, "antifirefly=maybe"); }),
        "--versus=antifirefly=maybe: the argument ('maybe') for option '--antifirefly' is invalid. Valid "
        "choices are 'on|off', 'yes|no', '1|0' and 'true|false'"
    );
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { options.versus(played, "bounce-rays=0"); }),
        "--versus=bounce-rays=0: the argument ('0') for option '--bounce-rays' is not a number 1..4"
    ) << "no bounce is `indirect`'s";
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { options.versus(played, "bounce-rays=9"); }),
        "--versus=bounce-rays=9: the argument ('9') for option '--bounce-rays' is not a number 1..4"
    ) << "past the landing's heads";
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { options.versus(played, "shadow-floor=0.5"); }),
        "--versus=shadow-floor=0.5: the argument ('0.5') for option '--shadow-floor' is not a number 0..0.25"
    ) << "a floor over a quarter, which can leave a pixel nothing to draw";
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { options.versus(played, "history-seconds=0"); }),
        "--versus=history-seconds=0: the argument ('0') for option '--history-seconds' is not a number >0"
    ) << "a history of no time";
}

/// **A stop runs `--frames` where it is named and `--seconds` otherwise**, and never both:
/// each says how long a stop runs. The seconds nobody named are twenty.
TEST(RtxToolOptionsTest, aStopRunsItsFramesOrItsSecondsAndNeverBoth) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    const auto span
        = [&](const std::vector<std::string>& line) { return lineOf(options, line, Verb::Bench).mBench.getSpan(); };

    EXPECT_EQ(span({}), BenchSpan::seconds(20.0f));
    EXPECT_EQ(span({ "--frames=300" }), BenchSpan::frames(300));
    EXPECT_EQ(span({ "--seconds=5" }), BenchSpan::seconds(5.0f));
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { span({ "--frames=300", "--seconds=5" }); }),
        "--frames and --seconds each say how long a stop runs, so only one can be named"
    );

    // A line the tool cannot mean is a usage error, told apart from a run that failed.
    EXPECT_THROW(span({ "--frames=300", "--seconds=5" }), LineRefused);
    EXPECT_THROW(span({ "--upscale=sideways" }), LineRefused);

    // A picture's count is one answer too, and the repeat nobody named is no answer.
    const auto shot = [&](const std::vector<std::string>& line) { return lineOf(options, line, Verb::Shot).mShot; };
    EXPECT_EQ(shot({ "--accumulate=64" }).mAccumulate, 64u);
    EXPECT_EQ(shot({ "--repeat=3" }).mRepeat, 3u);
    EXPECT_EQ(
        refusalOf(options, { "--accumulate=64", "--repeat=3" }, Verb::Shot),
        "--accumulate and --repeat each say how many frames a picture takes, so only one can be named"
    );
}

/// `nav` asks the pathgrids' edges unless told to do one other thing, and takes every tile unless told one in how many,
/// where a tour has its own sample.
TEST(RtxToolOptionsTest, navDoesOneThing) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    const auto nav = [&](const std::vector<std::string>& line) { return lineOf(options, line, Verb::Nav).mNav; };
    EXPECT_EQ(nav({}).mMode, NavMode::Edges);
    EXPECT_EQ(nav({ "--walkers" }).mMode, NavMode::Walkers);
    EXPECT_EQ(nav({ "--tiles=out/tiles.bin" }).mMode, NavMode::Tiles);
    EXPECT_EQ(nav({ "--tiles=out/tiles.bin" }).mTiles, std::filesystem::path("out/tiles.bin"));
    EXPECT_EQ(nav({ "--tiles=out/tiles.bin" }).mEvery, 1u);
    EXPECT_EQ(nav({ "--tiles=out/tiles.bin", "--every=400" }).mEvery, 400u);
    EXPECT_EQ(nav({ "--build" }).mMode, NavMode::Build);
    EXPECT_EQ(nav({ "--build" }).mEvery, 1u);
    EXPECT_EQ(nav({ "--build", "--every=8" }).mEvery, 8u);

    EXPECT_EQ(nav({ "--join=a", "--join=b c" }).mMode, NavMode::Join);
    EXPECT_EQ(nav({ "--join=a", "--join=b c" }).mJoined, (std::vector<std::filesystem::path>{ "a", "b c" }));

    const std::string two = "--walkers, --tiles, --build and --join each say what nav does, so only one can be named";
    EXPECT_EQ(refusalOf(options, { "--join=a", "--build" }, Verb::Nav), two);
    EXPECT_EQ(
        refusalOf(options, { "--join=a", "--cell=Balmora" }, Verb::Nav),
        "--join reports what the parts asked, and reads no --cell"
    );
    EXPECT_EQ(refusalOf(options, { "--walkers", "--tiles=out/tiles.bin" }, Verb::Nav), two);
    EXPECT_EQ(refusalOf(options, { "--walkers", "--build" }, Verb::Nav), two);
    EXPECT_EQ(refusalOf(options, { "--build", "--tiles=out/tiles.bin" }, Verb::Nav), two);
    for (const std::vector<std::string>& line :
        { std::vector<std::string>{ "--every=8" }, { "--walkers", "--every=8" } }) {
        EXPECT_EQ(
            refusalOf(options, line, Verb::Nav),
            "nav reads --every with --tiles or --build, and asks every edge and walks every leg"
        );
    }
    EXPECT_EQ(
        refusalOf(options, { "--tiles=out/tiles.bin", "--against=out/nav" }, Verb::Nav),
        "nav --tiles takes tiles for a bench, and has nothing to hold --against an earlier run's"
    );
}

/// A part is counted from one on the line and from nought after it, and judges nothing by itself.
TEST(RtxToolOptionsTest, navAsksThePartItIsTold) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    EXPECT_EQ(lineOf(options, {}, Verb::Nav).mNav.mPart, std::nullopt);
    EXPECT_EQ(lineOf(options, { "--part=1/1" }, Verb::Nav).mNav.mPart, (NavPart{ .mIndex = 0, .mOf = 1 }));
    EXPECT_EQ(lineOf(options, { "--part=4/4" }, Verb::Nav).mNav.mPart, (NavPart{ .mIndex = 3, .mOf = 4 }));
    for (const std::string wrong : { "0/4", "5/4", "2", "2/", "/4", "1/0", "a/b" }) {
        EXPECT_EQ(
            refusalOf(options, { "--part=" + wrong }, Verb::Nav),
            "--part=" + wrong + " is no part of a whole, as 2/4 is the second of four"
        );
    }
    for (const std::string beside : { "--build", "--against=out/nav", "--cell=Balmora" }) {
        EXPECT_EQ(
            refusalOf(options, { "--part=1/2", beside }, Verb::Nav),
            "--part asks a share of every place's edges and judges nothing: no --against and no --cell"
        );
    }
}

/// The performance cores' unless told a number, and all is more than any machine has.
TEST(RtxToolOptionsTest, navKeepsToTheCpusItIsTold) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    EXPECT_EQ(lineOf(options, {}, Verb::Nav).mCpus, std::nullopt);
    EXPECT_EQ(lineOf(options, { "--cpus=2" }, Verb::Nav).mCpus, 2u);
    EXPECT_EQ(lineOf(options, { "--cpus=all" }, Verb::Nav).mCpus, std::numeric_limits<std::size_t>::max());
    for (const std::string wrong : { "0", "-1", "two", "1.5" }) {
        EXPECT_EQ(
            refusalOf(options, { "--cpus=" + wrong }, Verb::Nav),
            "--cpus=" + wrong + " is neither all nor a number over nought"
        );
    }
}

/// A relief left unmarched is a tuple's kernels' own, so the full tuple's alone cannot leave it out: the two
/// named together are refused, on the line and as the side `--versus` names, and each alone is read.
TEST(RtxToolOptionsTest, aReliefLeftOutOfTheFullTuplesKernelsIsRefused) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    const std::string refusal
        = "--relief=false takes the march out of a tuple's kernels, and "
          "--variants=false runs the full tuple's alone, which march it: name one";
    EXPECT_EQ(refusalOf(options, { "--relief=false", "--variants=false" }, Verb::Bench), refusal);
    EXPECT_EQ(refusalOf(options, { "--versus=relief=false", "--variants=false" }, Verb::Noise), refusal);
    EXPECT_FALSE(lineOf(options, { "--relief=false" }, Verb::Bench).mFrame.mReconstruction.mSampling.mRelief);
    EXPECT_FALSE(lineOf(options, { "--variants=false" }, Verb::Bench).mFrame.mVariants);
    const std::optional<Rtx::ReconstructionRequest> other
        = lineOf(options, { "--versus=relief=false" }, Verb::Noise).mNoise.mVersus;
    ASSERT_TRUE(other.has_value());
    EXPECT_FALSE(other->mSampling.mRelief);
}

TEST(RtxToolOptionsTest, anUpscalerCanBeSelectedWithoutChangingTheQualityMode) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    const Named<Upscaling::UpscalerChoice> unnamed = lineOf(options, {}, Verb::Bench).mFrame.mUpscaler;
    EXPECT_EQ(unnamed.mValue, Upscaling::UpscalerChoice::Fsr);
    EXPECT_FALSE(unnamed.mNamed);
    for (const auto& [kind, name] : Upscaling::sUpscalerNames.mNames) {
        const ToolLine line = lineOf(options, { std::format("--upscaler={}", name), "--upscale=quality" }, Verb::Bench);
        EXPECT_EQ(line.mFrame.mUpscaler.mValue, kind);
        EXPECT_TRUE(line.mFrame.mUpscaler.mNamed);
        EXPECT_EQ(line.mFrame.mUpscale.mValue, Upscaling::Upscale::Quality);
    }
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { lineOf(options, { "--upscaler=unknown" }, Verb::Bench); }),
        "--upscaler is \"unknown\", and takes off, fsr or dlss"
    );
    EXPECT_EQ(
        Rtx::Testing::refusalOf([&] { lineOf(options, { "--upscale=off" }, Verb::Bench); }),
        "--upscale is \"off\", and takes ultraperformance, performance, balanced, quality or native"
    ) << "no upscaler is --upscaler's to say";
}

/// **The line is read once into what each option means, and a condition nobody named is none**:
/// no hour, weather, air, places of the file's or folder, and the day, the hold and the upscaler
/// unnamed at their defaults. `--views` with nothing in it is every view, not none. A place named
/// beside `--views`, a weather that is none of the ten, a point that is not three numbers, and a
/// size or exposure that is none are refused with the option that named them.
TEST(RtxToolOptionsTest, aLineIsReadOnceAndWhatNobodyNamedIsNone) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);

    const ToolLine plain = lineOf(options, {}, Verb::Shot);
    EXPECT_FALSE(plain.mSession.mSpellHands);
    EXPECT_TRUE(lineOf(options, { "--spell-hands" }, Verb::Shot).mSession.mSpellHands);
    EXPECT_EQ(plain.mSky.mHour, std::nullopt);
    EXPECT_EQ(plain.mSky.mWeather, std::nullopt);
    EXPECT_FALSE(plain.mSky.mAir.has_value());
    EXPECT_TRUE(plain.mSky.mTurn.empty());
    EXPECT_EQ(plain.mPlaces.mViews, std::nullopt);
    EXPECT_EQ(plain.mPlaces.mSuite, std::nullopt);
    EXPECT_TRUE(plain.mPlaces.mCell.empty());
    EXPECT_EQ(plain.mPlaces.mPos, std::nullopt);
    EXPECT_EQ(plain.mOut, std::nullopt);
    EXPECT_EQ(plain.mFrame.mDay.mValue, 0);
    EXPECT_FALSE(plain.mFrame.mDay.mNamed);
    EXPECT_FALSE(plain.mFrame.mHold.mNamed);
    EXPECT_EQ(plain.mFrame.mUpscale.mValue, sUpscaleByDefault);
    EXPECT_FALSE(plain.mFrame.mUpscale.mNamed);
    EXPECT_FALSE(plain.mFrame.mBouncesNamed.mIndirect);
    EXPECT_FALSE(plain.mFrame.mBouncesNamed.mBounceRays);
    EXPECT_EQ(plain.mFrame.mCacheBudget, std::nullopt);
    EXPECT_EQ(
        lineOf(options, { "--cache-budget=64" }, Verb::Bench).mFrame.mCacheBudget,
        std::optional<std::uint64_t>(std::uint64_t{ 64 } << 20)
    );
    EXPECT_EQ(plain.mFrame.mTransparentHugePages, TransparentHugePages::System);
    EXPECT_EQ(
        lineOf(options, { "--transparent-huge-pages=off" }, Verb::Tour).mFrame.mTransparentHugePages,
        TransparentHugePages::Off
    );
    EXPECT_THROW(lineOf(options, { "--transparent-huge-pages=never" }, Verb::Tour), std::runtime_error);
    EXPECT_EQ(plain.mFrame.mHangLimit, std::nullopt);
    EXPECT_EQ(
        lineOf(options, { "--hang-seconds=0" }, Verb::Tour).mFrame.mHangLimit, std::optional(std::chrono::seconds(0))
    );
    EXPECT_EQ(
        lineOf(options, { "--hang-seconds=86400" }, Verb::Bench).mFrame.mHangLimit,
        std::optional(std::chrono::seconds(86400))
    );
    EXPECT_THROW(lineOf(options, { "--hang-seconds=86401" }, Verb::Tour), boost::program_options::error);
    EXPECT_THROW(lineOf(options, { "--hang-seconds=-1" }, Verb::Tour), boost::program_options::error);

    // Each named apart, so a window takes the other from the player's settings.
    const ToolLine rays = lineOf(options, { "--bounce-rays=3" }, Verb::View);
    EXPECT_EQ(rays.mFrame.mReconstruction.mSampling.mBounceRays, 3u);
    EXPECT_TRUE(rays.mFrame.mBouncesNamed.mBounceRays);
    EXPECT_FALSE(rays.mFrame.mBouncesNamed.mIndirect);
    EXPECT_TRUE(lineOf(options, { "--indirect=false" }, Verb::View).mFrame.mBouncesNamed.mIndirect);
    EXPECT_EQ(plain.mFrame.mSize.mWidth, 1920u);
    EXPECT_EQ(plain.mFrame.mSize.mHeight, 1080u);

    const ToolLine named = lineOf(
        options,
        { "--hour=6.5", "--weather=Rain", "--turn-weather=Clear,Ashstorm", "--day=3", "--hold=false", "--upscaler=off",
            "--cell=-2,-9", "--pos=1,2,3", "--out=pictures", "--size=640x360" },
        Verb::Shot
    );
    EXPECT_EQ(named.mSky.mHour, 6.5f);
    EXPECT_EQ(named.mSky.mWeather, Sky::Weather::Rain);
    EXPECT_EQ(named.mSky.mTurn, (std::vector{ Sky::Weather::Clear, Sky::Weather::Ashstorm }));
    EXPECT_EQ(named.mFrame.mDay.mValue, 3);
    EXPECT_TRUE(named.mFrame.mDay.mNamed);
    EXPECT_FALSE(named.mFrame.mHold.mValue);
    EXPECT_TRUE(named.mFrame.mHold.mNamed) << "a hold named off is named";
    EXPECT_EQ(named.mFrame.mUpscaler.mValue, Upscaling::UpscalerChoice::Off);
    EXPECT_TRUE(named.mFrame.mUpscaler.mNamed);
    EXPECT_TRUE(named.mPlaces.mCell.isExterior());
    EXPECT_EQ(named.mPlaces.mPos, Measures::WorldPosition(1.0, 2.0, 3.0));
    EXPECT_EQ(named.mOut, std::filesystem::path("pictures"));
    EXPECT_EQ(named.mFrame.mSize.mWidth, 640u);
    EXPECT_EQ(named.mFrame.mSize.mHeight, 360u);

    EXPECT_EQ(lineOf(options, { "--views=a,b" }, Verb::Shot).mPlaces.mViews, (std::vector<std::string>{ "a", "b" }));
    EXPECT_EQ(lineOf(options, { "--views=," }, Verb::Shot).mPlaces.mViews, std::vector<std::string>{})
        << "named with nothing in it, which is every view";

    EXPECT_EQ(
        refusalOf(options, { "--views=a", "--pos=1,2,3" }, Verb::Shot),
        "--views takes its places from the file, and --pos names one beside them"
    );
    EXPECT_EQ(
        refusalOf(options, { "--pos=1,2" }, Verb::Shot), R"(--pos is not three numbers separated by commas: "1,2")"
    );
    EXPECT_EQ(refusalOf(options, { "--size=640" }, Verb::Shot), "--size=640 is not WIDTHxHEIGHT");
    EXPECT_EQ(
        refusalOf(options, { "--exposure=0" }, Verb::Shot), "--exposure=0 is neither auto nor a number over nought"
    );
    EXPECT_NE(refusalOf(options, { "--weather=Sunny" }, Verb::Shot).find(R"(--weather: "Sunny")"), std::string::npos);
}

/// **A film is twenty seconds unless its length or its speed is named**, and never both: the
/// length sets the speed, so two named would be two answers to one question. The twenty are
/// nobody's, which is what lets them stand aside where they cannot be filled.
TEST(RtxToolOptionsTest, aFilmIsItsLengthUnlessItsSpeedIsNamed) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    const auto length
        = [&](const std::vector<std::string>& line) { return lineOf(options, line, Verb::Film).mFilm.mPacing.mLength; };
    const auto refusal = [&](const std::vector<std::string>& line) { return refusalOf(options, line, Verb::Film); };

    EXPECT_EQ(length({}), (FilmLength{ .mSeconds = 20.0f, .mSource = FilmLengthSource::ByDefault }));
    EXPECT_EQ(FilmPacing::sLengthByDefault, 20.0f);
    EXPECT_EQ(length({ "--length=35" }), (FilmLength{ .mSeconds = 35.0f, .mSource = FilmLengthSource::Named }));
    EXPECT_EQ(length({ "--speed=500" }), std::nullopt);
    EXPECT_EQ(
        refusal({ "--length=35", "--speed=500" }), "--length sets the speed, so --speed cannot be named beside it"
    );
    EXPECT_EQ(refusal({ "--length=0" }), "the argument ('0') for option '--length' is not a number >0");
}

/// The build decides the level nobody named, and the level is spelled the way the table
/// spells it, so a script that names `sync` and a build that defaults to it agree.
TEST(RtxToolOptionsTest, theBuildDecidesTheValidationLevelNobodyNamed) {
    EXPECT_EQ(defaultValidation(Rtx::ValidationLevel::Sync), "sync");
    EXPECT_EQ(defaultValidation(Rtx::ValidationLevel::Off), "off");
}

/// **`check` draws a frame of its own where the line names none, and no other command does.** 957x539, no
/// extent of which is a multiple of the 8 a workgroup is a side, nor of 638x359, what the default upscale
/// traces it at; a size the line names is the line's under `check` as under any.
TEST(RtxToolOptionsTest, checkDrawsItsOwnFrameWhereTheLineNamesNone) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);
    const auto size = [&](const std::vector<std::string>& line, Verb verb) {
        const FrameSize read = lineOf(options, line, verb).mFrame.mSize;
        return std::pair(read.mWidth, read.mHeight);
    };

    EXPECT_EQ(size({}, Verb::Check), std::pair(957u, 539u));
    EXPECT_EQ(size({ "--size=1920x1080" }, Verb::Check), std::pair(1920u, 1080u));
    for (const Verb other : { Verb::Scene, Verb::Shot, Verb::View, Verb::Bench, Verb::Film, Verb::Noise }) {
        EXPECT_EQ(size({}, other), std::pair(1920u, 1080u)) << verbName(other);
    }
    EXPECT_EQ(size({ "--size=957x539" }, Verb::Bench), std::pair(957u, 539u));

    const Rtx::FrameExtents traced = Rtx::extentsFor(sCheckFrame.mWidth, sCheckFrame.mHeight, sUpscaleByDefault);
    EXPECT_EQ(std::pair(traced.mOutputWidth, traced.mOutputHeight), std::pair(957u, 539u));
    EXPECT_EQ(std::pair(traced.mRenderWidth, traced.mRenderHeight), std::pair(638u, 359u));
    for (const std::uint32_t extent :
        { traced.mOutputWidth, traced.mOutputHeight, traced.mRenderWidth, traced.mRenderHeight }) {
        EXPECT_NE(extent % 8u, 0u) << extent;
    }
}

/// **`check` is the run that holds every kernel against its shaders**, which the GPU tests lean on since they
/// leave the layers' shader checks to it (`Testing::describeValidation`): its line asks for them, at the
/// level the build validates at, and it is no measuring command, whose layers `frameFrom` takes away.
TEST(RtxToolOptionsTest, checkKeepsTheLayersAndTheirShaderChecks) {
    const ToolLine line = lineOf(makeOptions(Rtx::ValidationLevel::Sync, sFlags), {}, Verb::Check);
    EXPECT_EQ(line.mValidation.mLevel, Rtx::ValidationLevel::Sync);
    EXPECT_EQ(line.mValidation.mShaders, Rtx::ShaderValidation::Checked);
    EXPECT_EQ(policyOf(Verb::Check).mUse, FrameUse::Looked);
}

/// An option belonging to one command, given to another, is refused: every option is declared on one
/// description and each command reads the ones it knows about, so `shot --views=balmora` would
/// otherwise render the default view without a word.
TEST(RtxToolOptionsTest, aCommandRefusesAnOptionItDoesNotRead) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);

    EXPECT_EQ(
        options.complainAbout(parse(options, { "--views=balmora" }), Verb::View),
        "`view` does not read --views, which belongs to `scene`, `shot`, `bench`, `check` and `noise`.\n"
    );

    EXPECT_EQ(options.complainAbout(parse(options, { "--views=balmora" }), Verb::Bench), "")
        << "the command the option belongs to takes it";
    EXPECT_EQ(options.complainAbout(parse(options, { "--views=balmora" }), Verb::Shot), "");
    EXPECT_EQ(options.complainAbout(parse(options, { "--views=balmora" }), Verb::Check), "");

    // The same mistake the other way round: a run of places takes its cell from `--views`,
    // and `--view` is what a command that stands at one place reads.
    EXPECT_EQ(
        options.complainAbout(parse(options, { "--view=balmora" }), Verb::Bench),
        "`bench` does not read --view, which belongs to `scene`, `shot` and `view`.\n"
    );
    EXPECT_EQ(options.complainAbout(parse(options, { "--view=balmora" }), Verb::Shot), "");

    // A film's keys each name their own sky, and a tour turns through every weather on its own clock, so one
    // sky on the line would be thrown away.
    EXPECT_EQ(
        options.complainAbout(parse(options, { "--hour=6" }), Verb::Film),
        "`film` does not read --hour, which belongs to every command but `info`, `film`, `tour` and `nav`.\n"
    );
    EXPECT_EQ(
        options.complainAbout(parse(options, { "--weather=Rain" }), Verb::Tour),
        "`tour` does not read --weather, which belongs to every command but `info`, `film`, `tour` and `nav`.\n"
    );
    EXPECT_EQ(options.complainAbout(parse(options, { "--keys=tour.keys" }), Verb::View), "")
        << "a window writes the keys a film reads";
    EXPECT_EQ(options.complainAbout(parse(options, { "--keys=tour.keys", "--day=3" }), Verb::Film), "");
}

/// Every option on the line is answered for, and each of them once.
TEST(RtxToolOptionsTest, aLineIsAnsweredForOptionByOption) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);

    // Two the command does not read, around one it does and one nobody restricted.
    const bpo::parsed_options line
        = parse(options, { "--suite=default", "--upscale=quality", "--find=barrel", "--seconds=4" });

    EXPECT_EQ(options.complainAbout(line, Verb::Bench), "`bench` does not read --find, which belongs to `scene`.\n");
    EXPECT_EQ(
        options.complainAbout(line, Verb::Scene),
        "`scene` does not read --suite, which belongs to `bench`, `check` and `noise`.\n"
        "`scene` does not read --seconds, which belongs to `bench` and `check`.\n"
    );

    // An option written twice is worth one complaint.
    const bpo::parsed_options twice = parse(options, { "--out=a", "--out=b" });
    EXPECT_EQ(
        options.complainAbout(twice, Verb::Scene),
        "`scene` does not read --out, which belongs to every command but `info` and `scene`.\n"
    );
}

/// Every option says which commands read it, and the ones that say "all of them" say it.
///
/// What this holds shut: a knob with no owner would answer `VerbSet::every()`, so `info --size=800x600
/// --exposure=1` would be taken and thrown away.
TEST(RtxToolOptionsTest, everyOptionSaysWhichCommandsReadIt) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);

    // Upstream's own — `--config` and its three siblings — reach the same description
    // through `Files::ConfigurationManager` and are every command's by nature. They are the
    // only names `readsOption` is allowed to answer by falling through.
    bpo::options_description upstream("");
    Files::ConfigurationManager::addCommonOptions(upstream);

    std::set<std::string> owned;
    for (const OptionOwner& owner : options.mOwners) {
        owned.insert(std::string(owner.mName));
    }

    for (const auto& declared : options.mDescription.options()) {
        const std::string& name = declared->long_name();
        const bool theirs = upstream.find_nothrow(name, false) != nullptr;

        EXPECT_TRUE(theirs || owned.contains(name)) << name << " reached the description with no owner";
    }

    EXPECT_EQ(options.readsOption("validation"), VerbSet::every());
    EXPECT_EQ(options.readsOption("data"), VerbSet::every()) << "the engine's own, read by every command";
    EXPECT_EQ(options.readsOption("load-savegame"), VerbSet{ Verb::Info }.complement()) << "info starts no game";
    EXPECT_EQ(options.readsOption("random-seed"), VerbSet{ Verb::Info }.complement());
    EXPECT_EQ(
        options.readsOption("views"), (VerbSet{ Verb::Scene, Verb::Shot, Verb::Bench, Verb::Check, Verb::Noise })
    );
    EXPECT_EQ(options.readsOption("suite"), (VerbSet{ Verb::Bench, Verb::Check, Verb::Noise }));

    // Every command but `info` builds a frame, and `info` reports on a device. A film is
    // always made under one mode, and names none.
    EXPECT_EQ(options.readsOption("upscale"), (VerbSet{ Verb::Info, Verb::Film }.complement()));
    EXPECT_EQ(options.readsOption("size"), VerbSet{ Verb::Info }.complement());
    EXPECT_EQ(
        options.complainAbout(parse(options, { "--size=8x8" }), Verb::Info),
        "`info` does not read --size, which belongs to every command but `info`.\n"
    );
    EXPECT_EQ(options.complainAbout(parse(options, { "--size=8x8" }), Verb::Check), "")
        << "`check` frames a camera through the same request every other command does";

    for (const std::string_view name : { "info", "scene", "shot", "view", "bench", "check", "film" }) {
        EXPECT_EQ(options.complainAbout(parse(options, { "--validation=off" }), verbNamed(name).value()), "") << name;
    }
}

/// The help line and the check are one statement, so a reader is told what the tool
/// enforces.
TEST(RtxToolOptionsTest, anOwnedOptionSaysSoInItsHelpLine) {
    const ToolOptions options = makeOptions(Rtx::ValidationLevel::Off, sFlags);

    const auto lineFor = [&](const std::string& name) { return options.mDescription.find(name, false).description(); };

    EXPECT_TRUE(lineFor("views").starts_with("with `scene`, `shot`, `bench`, `check` and `noise`, "))
        << lineFor("views");
    EXPECT_TRUE(lineFor("find").starts_with("with `scene`, ")) << lineFor("find");
    EXPECT_TRUE(lineFor("warmup").starts_with("with `bench`, ")) << "the clock is a bench's to wait for";

    // Every command but one reads a camera, so the line names the one that does not.
    EXPECT_TRUE(lineFor("fov").starts_with("with every command but `info`, ")) << lineFor("fov");

    EXPECT_FALSE(lineFor("validation").starts_with("with ")) << "nothing to say where every command reads it";

    // **A number a line states is the number the code reads**, formatted from it: eight
    // milliseconds, four seconds, sixty frames a second for
    // twenty seconds, 800 units at 69.99 a metre, a film of twenty seconds, 16384 units of
    // 8192-unit cells, and the encoder's own three settings.
    EXPECT_NE(lineFor("hold").find("`check` holds 8 milliseconds unless"), std::string::npos) << lineFor("hold");
    EXPECT_NE(lineFor("turn-weather").find("each crossing takes 4 seconds"), std::string::npos);
    EXPECT_NE(lineFor("clock").find("the timescale the session starts at"), std::string::npos)
        << "the game's own speed stated as the session's, which no help line can know";
    EXPECT_NE(lineFor("seconds").find("steps 1/60 of a second"), std::string::npos) << lineFor("seconds");
    EXPECT_NE(lineFor("seconds").find("the 20 seconds nobody named are 1200 frames"), std::string::npos);
    EXPECT_NE(lineFor("speed").find("11 metres a second is a drone"), std::string::npos) << lineFor("speed");
    EXPECT_NE(lineFor("length").find("taken out. 20 where neither this nor --speed is named"), std::string::npos)
        << lineFor("length");
    EXPECT_NE(lineFor("cut-distance").find(": 2 exterior cells by default"), std::string::npos);
    EXPECT_NE(lineFor("encode").find("with libx264 at CRF 18 in yuv420p"), std::string::npos);
    EXPECT_EQ(lineFor("warmup").find("forty-five"), std::string::npos) << "the settle it described is gone";
}

/// The names the two tables share: an option's owner and the dispatch's row are the same
/// word for the same command.
TEST(RtxVerbsTest, everyCommandHasOneName) {
    EXPECT_EQ(verbName(Verb::Shot), "shot");
    EXPECT_EQ(verbNamed("shot"), Verb::Shot);
    EXPECT_EQ(verbName(Verb::Check), "check");
    EXPECT_EQ(verbNamed("check"), Verb::Check);
    EXPECT_EQ(verbName(Verb::Film), "film");
    EXPECT_EQ(verbNamed("film"), Verb::Film);
    EXPECT_EQ(verbName(Verb::Noise), "noise");
    EXPECT_EQ(verbNamed("noise"), Verb::Noise);
    EXPECT_EQ(verbName(Verb::Tour), "tour");
    EXPECT_EQ(verbNamed("tour"), Verb::Tour);
    EXPECT_EQ(verbName(Verb::Nav), "nav");
    EXPECT_EQ(verbNamed("nav"), Verb::Nav);
    EXPECT_EQ(verbNamed("nonesuch"), std::nullopt);
    EXPECT_EQ(verbNamed(""), std::nullopt);

    // Ten commands, each its own bit: a set holds exactly what it was given, and its complement the
    // rest.
    EXPECT_EQ(VerbSet::every().size(), 10u) << "the ten `--help` prints";
    EXPECT_EQ(VerbSet{}.size(), 0u);
    EXPECT_EQ(VerbSet::every().complement(), VerbSet{});
    EXPECT_EQ(VerbSet{}.complement(), VerbSet::every());
    EXPECT_EQ(VerbSet{ Verb::Shot }.complement().size(), 9u);
    EXPECT_FALSE(VerbSet{ Verb::Shot }.complement().contains(Verb::Shot));
    EXPECT_TRUE(VerbSet{ Verb::Shot }.complement().contains(Verb::Noise));
    EXPECT_TRUE((VerbSet{ Verb::Bench, Verb::Check }.contains(Verb::Check)));
    EXPECT_FALSE((VerbSet{ Verb::Bench, Verb::Check }.contains(Verb::Shot)));
    EXPECT_EQ((VerbSet{ Verb::Check, Verb::Check }), VerbSet{ Verb::Check }) << "a command named twice is one";

    EXPECT_EQ(describeVerbs({ Verb::Shot }), "`shot`");
    EXPECT_EQ(describeVerbs({ Verb::Bench, Verb::Check }), "`bench` and `check`");
    EXPECT_EQ(describeVerbs({ Verb::Check, Verb::Shot, Verb::Scene }), "`scene`, `shot` and `check`")
        << "in the order --help prints them, whatever order they were written in";
    EXPECT_EQ(describeVerbs({}), "");
}

/// What each command does with a place is one row: which freeze the world, which fly a
/// route, which follow a track, whose frames are a player's and
/// run without the layers, which hash every frame, which
/// somebody plays and which run the counting shaders. **Every command has one**, which the table's declaration
/// holds: a command added to the enum and forgotten there does not compile.
TEST(RtxVerbsTest, everyCommandHasOneRowOfPolicy) {
    const auto row = [](Verb verb) {
        const VerbPolicy& policy = policyOf(verb);
        return std::array{ policy.mFreezes, policy.mFliesRoutes, policy.mFollowsTracks, policy.mUse != FrameUse::Looked,
            policy.mHashes, policy.mPlayed, policy.mShaders == VerbShaders::Counting };
    };

    //                                     freezes routes tracks shown    hashes played counts
    EXPECT_EQ(row(Verb::Info), (std::array{ false, false, false, false, false, false, true }));
    EXPECT_EQ(row(Verb::Scene), (std::array{ true, false, false, false, false, false, true }));
    EXPECT_EQ(row(Verb::Shot), (std::array{ true, true, false, false, true, false, true }));
    EXPECT_EQ(row(Verb::View), (std::array{ false, false, false, false, false, true, true }))
        << "a window takes no route and keeps the game's interface: somebody is flying it";
    EXPECT_EQ(row(Verb::Bench), (std::array{ false, true, false, true, false, false, false }));
    EXPECT_EQ(row(Verb::Check), (std::array{ true, true, false, false, false, false, true }));
    EXPECT_EQ(row(Verb::Film), (std::array{ false, false, true, true, false, false, false }));
    EXPECT_EQ(row(Verb::Noise), (std::array{ true, false, false, false, false, false, true }))
        << "a reference is many frames of one frame, and a route would make them many";
    EXPECT_EQ(row(Verb::Tour), (std::array{ false, false, true, true, false, false, true }))
        << "the game's frames as a player sees them, without the layers, under the census";

    // **Only a bench and a tour time their frames**: a film's are read back and written.
    for (const Verb verb : { Verb::Bench, Verb::Tour }) {
        EXPECT_EQ(policyOf(verb).mUse, FrameUse::Timed) << verbName(verb);
    }
    EXPECT_EQ(policyOf(Verb::Film).mUse, FrameUse::Filmed);

    // Traced at the game's width where a player sees the frames — a window, a bench, a film —
    // and at the reference's wherever a picture may be summed.
    for (const Verb verb : { Verb::Info, Verb::Scene, Verb::Shot, Verb::View, Verb::Bench, Verb::Check, Verb::Film,
             Verb::Noise, Verb::Tour }) {
        const bool shown = verb == Verb::View || verb == Verb::Bench || verb == Verb::Film || verb == Verb::Tour;
        EXPECT_EQ(policyOf(verb).radianceWidth(), shown ? Rtx::RadianceWidth::Shown : Rtx::RadianceWidth::Summed)
            << verbName(verb);
    }
}

/// **A command that needs a picture refuses the backend that draws none**, one that answers of the host's work too runs
/// on whichever is asked for, and `nav` draws nothing at all.
TEST(RtxVerbsTest, aCommandThatNeedsAPictureRefusesTheNullBackend) {
    using MWRender::RtxBackend;
    for (const Verb verb : { Verb::Shot, Verb::View, Verb::Check, Verb::Film, Verb::Noise }) {
        EXPECT_EQ(backendFor(verb, RtxBackend::Vulkan), RtxBackend::Vulkan) << verbName(verb);
        EXPECT_THROW(backendFor(verb, RtxBackend::Null), LineRefused) << verbName(verb);
    }
    for (const Verb verb : { Verb::Info, Verb::Scene, Verb::Bench, Verb::Tour }) {
        EXPECT_EQ(backendFor(verb, RtxBackend::Vulkan), RtxBackend::Vulkan) << verbName(verb);
        EXPECT_EQ(backendFor(verb, RtxBackend::Null), RtxBackend::Null) << verbName(verb);
    }
    EXPECT_EQ(backendFor(Verb::Nav, RtxBackend::Vulkan), RtxBackend::Null);
    EXPECT_EQ(backendFor(Verb::Nav, RtxBackend::Null), RtxBackend::Null);
}
} // namespace

namespace {
namespace bpo = boost::program_options;

bpo::variables_map parse(const std::vector<const char*>& arguments) {
    bpo::options_description description;
    Files::ConfigurationManager::addCommonOptions(description);

    bpo::variables_map variables;
    bpo::store(
        bpo::command_line_parser(static_cast<std::int32_t>(arguments.size()), arguments.data())
            .options(description)
            .run(),
        variables
    );
    bpo::notify(variables);
    return variables;
}

std::vector<std::filesystem::path> configDirectories(const bpo::variables_map& variables) {
    return Files::asPathContainer(variables.at("config").as<Files::MaybeQuotedPathContainer>());
}

/// The directory is created, and it is the last one whatever `--config` named before it —
/// because the last configuration directory is the one the engine writes into.
TEST(RtxOwnConfigTest, theDirectoryIsMadeAndComesLast) {
    Disk::FileSystem disk;
    const std::filesystem::path own = TestingOpenMW::currentTestDirPath() / "own-config-test";

    bpo::variables_map bare = parse({ "openmw-rtxtool" });
    adoptConfigDirectory(disk, bare, own);
    EXPECT_TRUE(std::filesystem::is_directory(own)) << "made, because the engine writes into it";
    EXPECT_EQ(configDirectories(bare), std::vector<std::filesystem::path>{ own });

    bpo::variables_map named = parse({ "openmw-rtxtool", "--config", "/one", "--config", "/two" });
    adoptConfigDirectory(disk, named, own);
    EXPECT_EQ(configDirectories(named), (std::vector<std::filesystem::path>{ "/one", "/two", own }))
        << "after what the command line named, so it is the one the engine saves into";
}

/// **A run's own directory is named for this process**: under `rtxtool`, `<time>-<process id>`, with its
/// saves inside it.
TEST(RtxOwnConfigTest, aRunsDirectoryIsItsOwn) {
    Disk::FileSystem disk;
    const Files::ConfigurationManager config(disk);
    const std::string run = nameThisRun();
    EXPECT_TRUE(run.ends_with(std::format("-{}", Platform::Process::currentId()))) << run;
    const std::string time = run.substr(0, run.find('-'));
    EXPECT_FALSE(time.empty()) << run;
    EXPECT_EQ(time.find_first_not_of("0123456789"), std::string::npos) << run;

    const std::filesystem::path own = ownConfigDirectory(config, run);
    EXPECT_EQ(own, config.getCachePath() / "rtxtool" / run);
    EXPECT_EQ(ownSavesFolder(own), own / "saves") << "a run's saves outside its own directory";
}

/// **Everything but a live run's directory is swept**: process nought, which no system hands
/// out, has ended, and this one has not. A name that is not `<time>-<process id>` whole — the hex
/// an earlier build named its runs in, a letter past the number, no time, no process — is left
/// over, and so is a file whatever its name, as the layout before runs had folders left them.
TEST(RtxOwnConfigTest, everythingButALiveRunsDirectoryIsSwept) {
    Disk::FileSystem disk;
    const std::filesystem::path runs = TestingOpenMW::currentTestDirPath();
    const std::string running = std::format("6-{}", Platform::Process::currentId());
    for (const std::string& name :
        std::vector<std::string>{ "5-0", running, "18e6dd74d457d5e1-1e241e", "7-12x", "-3", "8-", "crashes" }) {
        std::filesystem::create_directories(runs / name / "settings");
    }
    std::ofstream(runs / "settings.cfg") << "a file";
    std::ofstream(runs / std::format("9-{}", Platform::Process::currentId())) << "a file named as a live run";

    sweepAllButLiveRuns(disk, runs);

    EXPECT_TRUE(std::filesystem::exists(runs / running / "settings")) << "the live run was swept";
    std::size_t left = 0;
    for ([[maybe_unused]] const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(runs)) {
        ++left;
    }
    EXPECT_EQ(left, 1u) << "only the live run stays";

    // A relative folder is the working directory's, which is no folder of runs.
    TestingOpenMW::expectDies(
        [&] { sweepAllButLiveRuns(disk, "rtxtool"); }, "the runs' folder is not an absolute path"
    );
}

/// **One choice says where every store of a run is**: the player's cache, a directory of the run's own, or nowhere.
TEST(RtxStoresFolderTest, theChoiceNamesTheFolderOfEveryStore) {
    const std::filesystem::path cache("/cache");
    EXPECT_EQ(findStoresFolder(GameContentCache{}, cache), cache);
    EXPECT_EQ(findStoresFolder(std::filesystem::path("/own"), cache), std::filesystem::path("/own"));
    EXPECT_EQ(findStoresFolder(NoContentCache{}, cache), std::nullopt);
}
} // namespace
} // namespace RtxTool
