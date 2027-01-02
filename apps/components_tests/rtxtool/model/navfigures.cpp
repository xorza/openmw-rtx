#include <chrono>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <apps/rtxtool/model/navbuild.hpp>
#include <apps/rtxtool/model/navpremises.hpp>
#include <apps/rtxtool/model/navquestions.hpp>
#include <apps/rtxtool/model/navspread.hpp>
#include <apps/rtxtool/model/runidentity.hpp>

namespace RtxTool {
namespace {
/// Of 200 samples the 100th and the 198th, whatever order they came in, and of none all are nought.
TEST(RtxNavFiguresTest, aSpreadIsRanksOfTheSamplesThemselves) {
    std::vector<double> samples;
    for (std::int32_t i = 200; i > 0; --i) {
        samples.push_back(i);
    }
    const NavSpread spread = NavSpread::of(samples);
    EXPECT_EQ(
        spread.toJson(), R"({"count": 200, "sum": 20100.000, "median": 100.000, "p99": 198.000, "most": 200.000})"
    );
    EXPECT_EQ(spread.getMean(), 100.5);

    std::vector<double> none;
    EXPECT_EQ(
        NavSpread::of(none).toJson(), R"({"count": 0, "sum": 0.000, "median": 0.000, "p99": 0.000, "most": 0.000})"
    );
    EXPECT_EQ(NavSpread::of(none).getMean(), 0.0);
}

TEST(RtxNavFiguresTest, aMeshIsOfTheKindsOfGroundInIt) {
    EXPECT_EQ(kindOfMesh(false, false), NavMeshKind::Nothing);
    EXPECT_EQ(kindOfMesh(true, false), NavMeshKind::Ground);
    EXPECT_EQ(kindOfMesh(true, true), NavMeshKind::GroundAndWater);
    EXPECT_EQ(kindOfMesh(false, true), NavMeshKind::Water);
}

/// Two rooms of 10 and 30 ms beside one cell of 160: 40 of 200 ms is a fifth of the time.
TEST(RtxNavFiguresTest, aBuildTellsItsPlacesByTheirTimeAndItsMeshesByTheirNumber) {
    std::vector<double> rooms{ 30, 10 };
    std::vector<double> cells{ 160 };
    std::vector<double> ground{ 11, 7, 3 };
    std::vector<double> water{ 2 };
    NavBuild build{ .mThreads = 15,
        .mSeconds = 1.5,
        .mCpuSeconds = 20.25,
        .mStoredBytes = 3 * 512 * 1024,
        .mDigest = "ab12",
        .mPlaces = { NavSpread::of(rooms), NavSpread::of(cells) },
        .mMeshes = { NavSpread{}, NavSpread::of(ground), NavSpread{}, NavSpread::of(water) },
        .mPlaceMeshes = {} };
    EXPECT_EQ(
        describeBuild(build),
        "3 places in 1.50 s on 15 threads, 20.2 s of the processors'\n"
        "  rooms                  2   20.0% of the time, median    10.0 ms, p99    30.0 ms, longest    30.0 ms\n"
        "  outdoors               1   80.0% of the time, median   160.0 ms, p99   160.0 ms, longest   160.0 ms\n"
        "4 meshes, 1.5 MiB stored\n"
        "  nothing                0    0.0% of them, polygons at the median 0, p99 0, most 0\n"
        "  ground                 3   75.0% of them, polygons at the median 7, p99 11, most 11\n"
        "  ground and water       0    0.0% of them, polygons at the median 0, p99 0, most 0\n"
        "  water                  1   25.0% of them, polygons at the median 2, p99 2, most 2\n"
        "digest ab12\n"
    );

    build.mCpuSeconds.reset();
    const std::string none = R"({"count": 0, "sum": 0.000, "median": 0.000, "p99": 0.000, "most": 0.000})";
    EXPECT_EQ(
        recordBuildLine(build),
        R"({"build": {"threads": 15, "seconds": 1.500, "cpuSeconds": null, "storedBytes": 1572864, "digest": "ab12", )"
        R"("placeMs": {"rooms": {"count": 2, "sum": 40.000, "median": 10.000, "p99": 30.000, "most": 30.000}, )"
        R"("outdoors": {"count": 1, "sum": 160.000, "median": 160.000, "p99": 160.000, "most": 160.000}}, )"
        R"("polygons": {"nothing": )"
            + none
            + R"(, "ground": {"count": 3, "sum": 21.000, "median": 7.000, "p99": 11.000, "most": 11.000}, )"
              R"("ground and water": )"
            + none
            + R"(, "water": {"count": 1, "sum": 2.000, "median": 2.000, "p99": 2.000, "most": 2.000}}}})"
              "\n"
    );
}

TEST(RtxNavFiguresTest, questionsAreTimedByTheWalkerAndByWhatWasAsked) {
    using std::chrono::nanoseconds;
    NavQuestions questions;
    EXPECT_TRUE(questions.isEmpty());
    questions.add("person", NavQuestion::Across, nanoseconds(9000));
    questions.add("person", NavQuestion::Edge, nanoseconds(1000));
    questions.add("person", NavQuestion::Edge, nanoseconds(2500));
    questions.add("largest", NavQuestion::Edge, nanoseconds(500));
    EXPECT_FALSE(questions.isEmpty());
    EXPECT_EQ(
        questions.toRecord(),
        R"({"questions": {"walker": "largest", "asked": "edge", "us": )"
        R"({"count": 1, "sum": 0.500, "median": 0.500, "p99": 0.500, "most": 0.500}}})"
        "\n"
        R"({"questions": {"walker": "person", "asked": "edge", "us": )"
        R"({"count": 2, "sum": 3.500, "median": 1.000, "p99": 2.500, "most": 2.500}}})"
        "\n"
        R"({"questions": {"walker": "person", "asked": "across", "us": )"
        R"({"count": 1, "sum": 9.000, "median": 9.000, "p99": 9.000, "most": 9.000}}})"
        "\n"
    );
    EXPECT_EQ(
        questions.describe(),
        "  largest  edge         1 paths,     0.5 us at the mean, p99     0.5 us, longest      0.5 us\n"
        "  person   edge         2 paths,     1.8 us at the mean, p99     2.5 us, longest      2.5 us\n"
        "  person   across       1 paths,     9.0 us at the mean, p99     9.0 us, longest      9.0 us\n"
    );
}

/// Everything two records are held to agree on is named under `shared`, and the build is not.
TEST(RtxNavFiguresTest, theHeaderNamesWhatTwoRecordsAgreeOn) {
    RunIdentity identity;
    identity.mBuild = "49 \"x\"";
    identity.mContent = { "Morrowind.esm", "Tribunal.esm" };
    const NavPremises premises{
        .mKind = "build", .mIdentity = identity, .mAsserts = true, .mCpus = 16, .mCell = "-2,-9", .mEvery = 8
    };
    EXPECT_EQ(
        recordHeaderLine(premises),
        R"({"header": {"record": 5, "shared": ["kind", "asserts", "cpus", "cell", "every", "content"], )"
        R"("build": "49 \"x\"", "kind": "build", "asserts": true, "cpus": 16, "cell": "-2,-9", "every": 8, )"
        R"("content": ["Morrowind.esm", "Tribunal.esm"]}})"
        "\n"
    );
}
} // namespace
} // namespace RtxTool
