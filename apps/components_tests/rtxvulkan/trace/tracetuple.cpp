#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtxvulkan/trace/stage.hpp>
#include <components/rtxvulkan/trace/stagesteps.hpp>
#include <components/rtxvulkan/trace/tracetuple.hpp>

namespace Rtx
{
    namespace
    {
        /// **A tuple is one of six, dense**: a sea or none by the three classes, each its own index and the index
        /// its own tuple, the whole tuple the last. A relief without the maps has no spelling, so no table over
        /// tuples holds a place nothing fills.
        TEST(RtxTraceTupleTest, aTupleIsOneOfSixByItsSeaAndItsClass)
        {
            ASSERT_EQ(TraceTuple::sCount, 6u);
            for (std::uint32_t at = 0; at < TraceTuple::sCount; ++at)
                EXPECT_EQ(TraceTuple::at(at).index(), at);

            EXPECT_EQ((TraceTuple{ .mSea = false, .mClass = StageClass::Plain }).index(), 0u);
            EXPECT_EQ((TraceTuple{ .mSea = false, .mClass = StageClass::Maps }).index(), 1u);
            EXPECT_EQ((TraceTuple{ .mSea = false, .mClass = StageClass::Relief }).index(), 2u);
            EXPECT_EQ((TraceTuple{ .mSea = true, .mClass = StageClass::Plain }).index(), 3u);
            EXPECT_EQ((TraceTuple{ .mSea = true, .mClass = StageClass::Maps }).index(), 4u);
            EXPECT_EQ(TraceTuple{}.index(), 5u) << "the whole tuple: a sea, and a relief beside the maps";

            EXPECT_FALSE((TraceTuple{ .mClass = StageClass::Plain }).hasMaps());
            EXPECT_TRUE((TraceTuple{ .mClass = StageClass::Maps }).hasMaps());
            EXPECT_FALSE((TraceTuple{ .mClass = StageClass::Maps }).hasRelief());
            EXPECT_TRUE(TraceTuple{}.hasMaps());
            EXPECT_TRUE(TraceTuple{}.hasRelief());

            EXPECT_EQ((TraceTuple{ .mSea = false, .mClass = StageClass::Plain }).describe("direct"), "direct");
            EXPECT_EQ((TraceTuple{ .mSea = false, .mClass = StageClass::Maps }).describe("direct"), "direct maps");
            EXPECT_EQ((TraceTuple{ .mSea = true, .mClass = StageClass::Plain }).describe("direct"), "direct sea");
            EXPECT_EQ(TraceTuple{}.describe("direct"), "direct sea maps relief");
        }

        /// **A tile's kernel is the lesser of its class and the frame's**, with the frame's sea: a plain tile of a
        /// frame with a relief runs the plain kernel, and a class the frame's scene has none of is no kernel the
        /// frame runs.
        TEST(RtxTraceTupleTest, aTilesTupleIsTheLesserOfItsClassAndTheFrames)
        {
            const TraceTuple whole{};
            EXPECT_EQ(whole.forClass(StageClass::Plain), (TraceTuple{ .mSea = true, .mClass = StageClass::Plain }));
            EXPECT_EQ(whole.forClass(StageClass::Maps), (TraceTuple{ .mSea = true, .mClass = StageClass::Maps }));
            EXPECT_EQ(whole.forClass(StageClass::Relief), whole);

            const TraceTuple dryMaps{ .mSea = false, .mClass = StageClass::Maps };
            EXPECT_EQ(dryMaps.forClass(StageClass::Relief), dryMaps) << "a class past the frame's";
            EXPECT_EQ(dryMaps.forClass(StageClass::Plain), (TraceTuple{ .mSea = false, .mClass = StageClass::Plain }));
        }

        /// **The sun is the frame's and not the tuple's, and so are its bounce rays**: the water's walk is recorded
        /// where the tuple has a sea, sun or none; the shafts through it (`media`) where it has a sea and the sun
        /// is up, and nowhere else; the bounce and its landing once a bounce ray, and the ambient's stage in their
        /// place where there is none; every other stage whatever the frame. A tuple has a kernel of every stage
        /// some frame of it records.
        TEST(RtxTraceStagesTest, theFrameDecidesWhichStagesItRecords)
        {
            const TraceTuple sea{ .mSea = true };
            const TraceTuple dry{ .mSea = false };
            const auto records
                = [](const Stage stage, const StageFrame& frame) { return recordsIn(rowOf(stage).mWhen, frame); };
            for (const bool sun : { false, true })
                for (const std::uint32_t rays : { 0u, 1u, 3u })
                {
                    SCOPED_TRACE(std::string(sun ? "sun up, " : "sun down, ") + std::to_string(rays) + " rays");
                    const StageFrame wet{ .mTuple = sea, .mSunUp = sun, .mBounceRays = rays };
                    const StageFrame arid{ .mTuple = dry, .mSunUp = sun, .mBounceRays = rays };
                    EXPECT_TRUE(records(Stage::Water, wet));
                    EXPECT_FALSE(records(Stage::Water, arid));
                    EXPECT_EQ(records(Stage::Media, wet), sun);
                    EXPECT_FALSE(records(Stage::Media, arid));
                    for (const StageFrame& frame : { wet, arid })
                    {
                        for (const Stage always :
                            { Stage::Visibility, Stage::Paint, Stage::Direct, Stage::LampLists, Stage::Panes })
                            EXPECT_TRUE(records(always, frame));
                        EXPECT_EQ(records(Stage::Bounce, frame), rays > 0);
                        EXPECT_EQ(records(Stage::Landing, frame), rays > 0);
                        EXPECT_EQ(records(Stage::Unbounced, frame), rays == 0);
                    }
                }

            for (std::size_t row = 0; row < sStages.size(); ++row)
            {
                const bool walksWater
                    = static_cast<Stage>(row) == Stage::Water || static_cast<Stage>(row) == Stage::Media;
                EXPECT_TRUE(madeFor(sStages[row].mWhen, sea)) << sStages[row].mName;
                EXPECT_EQ(madeFor(sStages[row].mWhen, dry), !walksWater) << sStages[row].mName;
            }
        }

        /// **Every row names a module the build ships and a name of its own**, and the rows a bounce ray runs
        /// stand together, which is what lets the record walk them ray by ray.
        TEST(RtxTraceStagesTest, everyRowNamesAShippedModuleAndTheRaysRowsStandTogether)
        {
            std::size_t runs = 0;
            for (std::size_t row = 0; row < sStages.size(); ++row)
            {
                const StageRow& stage = sStages[row];
                EXPECT_TRUE(std::filesystem::exists(std::filesystem::path(OPENMW_RTX_SHADER_DIR) / stage.mModule))
                    << stage.mModule << " is no module of " << OPENMW_RTX_SHADER_DIR;
                EXPECT_EQ(std::ranges::count(sStages, stage.mName, &StageRow::mName), 1) << stage.mName;
                if (stage.mWhen == StageWhen::EachBounceRay
                    && (row == 0 || sStages[row - 1].mWhen != StageWhen::EachBounceRay))
                    ++runs;
            }
            EXPECT_EQ(runs, 1u) << "the rows a bounce ray records, in more than one run";
            EXPECT_EQ(rowOf(Stage::Bounce).mWhen, StageWhen::EachBounceRay);
            EXPECT_EQ(rowOf(Stage::Landing).mWhen, StageWhen::EachBounceRay);
            EXPECT_EQ(rowOf(Stage::Landing).mRuns, StageRuns::RayLandings);
            EXPECT_EQ(rowOf(Stage::LampLists).mRuns, StageRuns::LampTiles);
        }

        /// **A frame's steps are its rows in the table's order, a bounce ray's again a ray, and the steps that
        /// follow one another in one zone are one opening of it**: the paint, the direct light and the lamp lists
        /// are `direct`'s one run, where a zone a row read the lamp lists' counters as the zone's, and a ray's
        /// bounce and landing open theirs once a ray.
        TEST(RtxTraceStagesTest, aFramesStepsOpenAZoneOnceARunOfThem)
        {
            struct Run
            {
                FrameZone mZone;
                std::vector<StageStep> mSteps;
            };
            const auto runsOf = [](const StageFrame& frame) {
                std::vector<Run> runs;
                const StageSteps recorded = stepsOf(frame);
                const std::span<const StageStep> steps = recorded.get();
                for (std::size_t at = 0; at < steps.size();)
                {
                    const std::size_t end = zoneRunEnd(steps, at);
                    const std::span<const StageStep> run = steps.subspan(at, end - at);
                    runs.push_back(Run{ rowOf(run.front().mStage).mZone, { run.begin(), run.end() } });
                    at = end;
                }
                return runs;
            };
            const auto expectRuns = [&](const StageFrame& frame, const std::vector<Run>& expected) {
                const std::vector<Run> runs = runsOf(frame);
                ASSERT_EQ(runs.size(), expected.size());
                for (std::size_t run = 0; run < runs.size(); ++run)
                {
                    SCOPED_TRACE("run " + std::to_string(run));
                    EXPECT_EQ(runs[run].mZone, expected[run].mZone);
                    ASSERT_EQ(runs[run].mSteps.size(), expected[run].mSteps.size());
                    for (std::size_t step = 0; step < runs[run].mSteps.size(); ++step)
                    {
                        EXPECT_EQ(runs[run].mSteps[step].mStage, expected[run].mSteps[step].mStage);
                        EXPECT_EQ(runs[run].mSteps[step].mRay, expected[run].mSteps[step].mRay);
                    }
                }
                EXPECT_TRUE(opensZonesAsStated(frame));
            };

            const std::vector<StageStep> lit{ { Stage::Paint, 0 }, { Stage::Direct, 0 }, { Stage::LampLists, 0 } };
            {
                SCOPED_TRACE("a sea under the sun, two bounce rays");
                expectRuns(StageFrame{ .mTuple = { .mSea = true }, .mSunUp = true, .mBounceRays = 2 },
                    {
                        { FrameZone::Trace, { { Stage::Visibility, 0 } } },
                        { FrameZone::Water, { { Stage::Water, 0 } } },
                        { FrameZone::Direct, lit },
                        { FrameZone::Media, { { Stage::Media, 0 } } },
                        { FrameZone::Panes, { { Stage::Panes, 0 } } },
                        { FrameZone::Bounce, { { Stage::Bounce, 0 } } },
                        { FrameZone::Landing, { { Stage::Landing, 0 } } },
                        { FrameZone::Bounce, { { Stage::Bounce, 1 } } },
                        { FrameZone::Landing, { { Stage::Landing, 1 } } },
                    });
            }
            {
                SCOPED_TRACE("dry, no bounce ray");
                expectRuns(StageFrame{ .mTuple = { .mSea = false }, .mSunUp = true, .mBounceRays = 0 },
                    {
                        { FrameZone::Trace, { { Stage::Visibility, 0 } } },
                        { FrameZone::Direct, lit },
                        { FrameZone::Panes, { { Stage::Panes, 0 } } },
                        { FrameZone::Bounce, { { Stage::Unbounced, 0 } } },
                    });
            }

            EXPECT_EQ(StageSteps::sMax, 8u + 2u * Shaders::MAX_BOUNCE_RAYS)
                << "eight rows a frame records once and two it records a bounce ray";
            EXPECT_EQ(stepsOf(StageFrame{ .mTuple = {}, .mSunUp = true, .mBounceRays = Shaders::MAX_BOUNCE_RAYS })
                          .get()
                          .size(),
                7u + 2u * Shaders::MAX_BOUNCE_RAYS)
                << "the fullest frame: every row but the ambient's";
        }
    }
}
