#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/exitstatus.hpp>
#include <apps/rtxtool/model/expectations.hpp>
#include <apps/rtxtool/model/finding.hpp>
#include <apps/rtxtool/model/flags.hpp>
#include <apps/rtxtool/model/place.hpp>
#include <components/measures/worldposition.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/sky/weather.hpp>
#include <components/vitals/flag.hpp>

namespace RtxTool {
namespace {
FindingPlace placeAt(const std::string& leg, const std::uint32_t frame) {
    FindingPlace place{ .mLeg = leg, .mFrame = frame };
    place.mStood.mName = leg;
    return place;
}

constexpr Vitals::Flag sBroken{ .mName = "broken", .mWeight = Vitals::Weight::Fault };
constexpr Vitals::Flag sLost{ .mName = "lost", .mWeight = Vitals::Weight::Fault };
constexpr Vitals::Flag sSlow{ .mName = "slow", .mWeight = Vitals::Weight::Cost };
constexpr Vitals::Flag sNoted{ .mName = "noted", .mWeight = Vitals::Weight::Sign };
constexpr std::array sFlags{ &sSlow, &sBroken, &sLost, &sNoted };

/// **A list is read by name and listed by weight, in its own order.**
TEST(RtxFindingTest, aFlagIsNamedAndListedByItsWeight) {
    EXPECT_EQ(flagNamed(sFlags, "lost"), &sLost);
    EXPECT_EQ(flagNamed(sFlags, "nonesuch"), nullptr);
    EXPECT_EQ(listFlags(sFlags, Vitals::Weight::Fault), "broken, lost");
    EXPECT_EQ(listFlags(sFlags, Vitals::Weight::Cost), "slow");
    EXPECT_EQ(listFlags(sFlags, Vitals::Weight::Sign), "noted");
}

/// **The same flag and detail is counted once, with its first place where it has no figure**, and two details
/// of one flag are two findings.
TEST(RtxFindingTest, aFindingIsCountedOnceWithItsFirstPlace) {
    FindingTable table;
    EXPECT_TRUE(table.takesPlace(sBroken, "bounce"));
    table.add(sBroken, "bounce", placeAt("leg-1", 10));
    EXPECT_FALSE(table.takesPlace(sBroken, "bounce")) << "placed at its first";
    EXPECT_TRUE(table.takesPlace(sBroken, "visibility"));
    EXPECT_TRUE(table.takesPlace(sLost, "bounce")) << "a flag apart";
    table.add(sBroken, "bounce", placeAt("leg-3", 20));
    table.add(sBroken, "bounce", placeAt("leg-3", 21), FindingMet{ .mTimes = 5 });
    table.add(sBroken, "visibility", placeAt("leg-2", 5));

    ASSERT_EQ(table.getFindings().size(), 2u);
    const Finding& bounce = table.getFindings()[0];
    EXPECT_EQ(bounce.mCount, 7u) << "one, one and five";
    EXPECT_EQ(bounce.mPlace.mLeg, "leg-1");
    EXPECT_EQ(bounce.mPlace.mFrame, 10u);
    EXPECT_EQ(table.getDropped(sBroken), 0u);
}

/// **A hitch is placed at its worst, with what it came to there**: a worse figure moves the place and the
/// note, a better one counts and moves nothing, and one as bad as the worst is not worse.
TEST(RtxFindingTest, aHitchIsPlacedAtItsWorst) {
    FindingTable table;
    const std::string_view detail = "led by update on leg-1";
    table.add(sSlow, detail, placeAt("leg-1", 10), FindingMet{ .mWorst = 40.0, .mNote = "40" });
    EXPECT_FALSE(table.takesPlace(sSlow, detail, 30.0));
    EXPECT_FALSE(table.takesPlace(sSlow, detail, 40.0)) << "as bad is not worse";
    EXPECT_TRUE(table.takesPlace(sSlow, detail, 41.0));
    table.add(sSlow, detail, placeAt("leg-1", 20), FindingMet{ .mWorst = 30.0, .mNote = "30" });
    table.add(sSlow, detail, placeAt("leg-1", 30), FindingMet{ .mWorst = 90.0, .mNote = "90" });

    ASSERT_EQ(table.getFindings().size(), 1u);
    const Finding& hitch = table.getFindings()[0];
    EXPECT_EQ(hitch.mCount, 3u);
    EXPECT_EQ(hitch.mPlace.mFrame, 30u);
    EXPECT_EQ(hitch.mNote, "90");
    EXPECT_EQ(hitch.mWorst, 90.0);
}

/// **Past its bound a finding is counted as dropped, by its flag**, so the run's memory holds whatever the content
/// does; a cost never takes a fault's room, and a fault dropped fails the run.
TEST(RtxFindingTest, pastItsBoundAFindingIsCountedAsDropped) {
    FindingTable table;
    for (std::size_t at = 0; at < FindingTable::sMost + 3; ++at) {
        table.add(sSlow, std::to_string(at), placeAt("leg-1", 0));
    }
    EXPECT_EQ(table.getFindings().size(), FindingTable::sMost);
    EXPECT_EQ(table.getDropped(sSlow), 3u);
    EXPECT_FALSE(table.takesPlace(sSlow, "a hitch past the bound", 500.0));
    table.add(sSlow, "a hitch past the bound", placeAt("leg-1", 0), FindingMet{ .mWorst = 500.0 });
    EXPECT_EQ(table.getDropped(sSlow), 4u);
    table.add(sSlow, "0", placeAt("leg-2", 0));
    EXPECT_EQ(table.getFindings()[0].mCount, 2u) << "one held is counted however full the table";
    EXPECT_EQ(table.statusUnder({}), ExitStatus::Passed) << "costs alone";

    EXPECT_TRUE(table.takesPlace(sBroken, "a texture")) << "the costs took no fault's room";
    table.add(sBroken, "a texture", placeAt("leg-9", 0));
    EXPECT_EQ(table.getFindings().size(), FindingTable::sMost + 1);

    FindingTable faults;
    for (std::size_t at = 0; at < FindingTable::sMost + 2; ++at) {
        faults.add(sBroken, std::to_string(at), placeAt("leg-1", 0));
    }
    faults.add(sLost, "bounce", placeAt("leg-2", 0));
    EXPECT_EQ(faults.getDropped(sBroken), 2u);
    EXPECT_EQ(faults.getDropped(sLost), 1u) << "dropped by its own flag";
    EXPECT_EQ(faults.getDropped(sNoted), 0u);
    EXPECT_EQ(faults.getFindings().size(), FindingTable::sMost) << "nothing held for what was dropped";
    EXPECT_TRUE(faults.takesPlace(sNoted, "here")) << "the faults took no cost's room";
}

/// **A fault fails the run, a cost only where the line names it.**
TEST(RtxFindingTest, aFaultFailsTheRunAndACostWhereNamed) {
    FindingTable costs;
    costs.add(sSlow, "120 ms", placeAt("leg-1", 0), FindingMet{ .mWorst = 120.0 });
    costs.add(sNoted, "here", placeAt("leg-1", 0));
    EXPECT_EQ(costs.statusUnder({}), ExitStatus::Passed);
    const std::array hitches{ &sSlow };
    EXPECT_EQ(costs.statusUnder(hitches), ExitStatus::Failed);

    FindingTable fault;
    fault.add(sBroken, "cell 3,1", placeAt("leg-1", 0));
    EXPECT_EQ(fault.statusUnder({}), ExitStatus::Failed);
    EXPECT_EQ(FindingTable{}.statusUnder({}), ExitStatus::Passed);

    // A cost the line names fails where it was only counted past the bound.
    FindingTable full;
    for (std::size_t at = 0; at <= FindingTable::sMost; ++at) {
        full.add(sNoted, std::to_string(at), placeAt("leg-1", 0));
    }
    full.add(sSlow, "past the bound", placeAt("leg-2", 0), FindingMet{ .mWorst = 120.0 });
    EXPECT_EQ(full.getDropped(sSlow), 1u);
    EXPECT_EQ(full.statusUnder({}), ExitStatus::Passed);
    EXPECT_EQ(full.statusUnder(hitches), ExitStatus::Failed);
}

/// **What the content is known to meet fails no run** (`Expectations`): a refusal named by its kind and detail
/// is known and passes, the same kind with another detail is a fault, and an expectation nothing met is unmet.
/// The file is refused where a section misses its detail, names a field it has not, a kind no flag has, or
/// a kind and detail an earlier section named.
TEST(RtxFindingTest, whatTheContentIsKnownToMeetFailsNoRun) {
    const auto read = [](const std::string& text) {
        std::istringstream in(text);
        return Expectations(BlockFile(in, "expected.cfg"), sFlags);
    };
    const Expectations expected = read(
        "[the neck's colour is a normal map]\n"
        "kind = broken\n"
        "detail = a texture \"textures/tx_neck.dds\"\n"
        "[a blend no trace makes]\n"
        "kind = broken\n"
        "detail = a surface's state \"textures/well.dds\"\n"
    );
    ASSERT_EQ(expected.getEntries().size(), 2u);
    EXPECT_EQ(expected.getEntries()[0].mName, "the neck's colour is a normal map");
    EXPECT_TRUE(expected.expects(sBroken, "a texture \"textures/tx_neck.dds\""));
    EXPECT_FALSE(expected.expects(sLost, "a texture \"textures/tx_neck.dds\""));

    FindingTable table(expected);
    table.add(sBroken, "a texture \"textures/tx_neck.dds\"", placeAt("leg-1", 3));
    EXPECT_EQ(table.statusUnder({}), ExitStatus::Passed);
    ASSERT_EQ(table.getUnmet().size(), 1u);
    EXPECT_EQ(table.getUnmet()[0]->mName, "a blend no trace makes");

    const std::string known = describeFindings(table);
    EXPECT_EQ(countFindings(table), (FindingCounts{ .mFaults = 0, .mCosts = 0, .mSigns = 0, .mExpected = 1 }));
    EXPECT_NE(known.find("tour findings: 0 faults, 0 costs, 0 signs, 1 expected\n"), std::string::npos) << known;
    EXPECT_NE(
        known.find("UNMET [a blend no trace makes] broken: a surface's state \"textures/well.dds\"\n"),
        std::string::npos
    ) << known;
    EXPECT_NE(known.find("known broken: a texture \"textures/tx_neck.dds\"\n"), std::string::npos) << known;

    table.add(sBroken, "a texture \"textures/tx_other.dds\"", placeAt("leg-2", 0));
    EXPECT_EQ(table.statusUnder({}), ExitStatus::Failed) << "another texture of the kind";

    for (const std::string& broken : { std::string("[no detail]\nkind = broken\n"),
             std::string("[a field it has not]\nkind = broken\ndetail = a mesh\nwhy = x\n"),
             std::string("[no such kind]\nkind = nonesuch\ndetail = a mesh\n"),
             std::string("[one]\nkind = broken\ndetail = a mesh\n[two]\nkind = broken\ndetail = a mesh\n") }) {
        EXPECT_THROW(read(broken), std::runtime_error) << broken;
    }
}

/// **The report puts the faults first, then the costs, then the signs, the worst first**, each once with its count and
/// where it is placed, under its hour and the sky as it crossed where they are known, what it came to there, the block
/// to stand there again, and what fell past the bound by flag.
TEST(RtxFindingTest, theReportPutsTheFaultsFirst) {
    FindingTable table;
    FindingPlace hitch = placeAt("leg-2-land-0,1", 40);
    hitch.mStood.mStand.mCell = CellAddress::exterior(0, 1);
    hitch.mStood.mStand.mEye = Measures::WorldPosition(1, 2, 3);
    hitch.mStood.mStand.mLook = Measures::WorldPosition(1, 3, 3);
    hitch.mStood.mSky.mHour = 18.5f;
    hitch.mStood.mSky.mDay = 2;
    hitch.mSky = FindingSky{ .mLeft = Sky::Weather::Rain, .mArriving = Sky::Weather::Snow, .mCrossed = 0.25f };
    table.add(sSlow, "led by walk on leg-1", placeAt("leg-1", 1), FindingMet{ .mWorst = 30.0 });
    table.add(
        sSlow, "led by update on leg-2-land-0,1", hitch,
        FindingMet{ .mWorst = 90.0, .mNote = "90.0 ms after 20.0: 3 meshes arrived, update 80.0" }
    );
    table.add(sBroken, "leg-3: stalled", placeAt("leg-3", 0));
    for (std::size_t at = 0; at < FindingTable::sMost; ++at) {
        table.add(sNoted, std::to_string(at), placeAt("leg-1", 0));
    }
    table.add(sNoted, "past", placeAt("leg-1", 0));

    const std::string text = describeFindings(table);
    const std::size_t fault = text.find("FAULT broken: leg-3: stalled\n  first at leg-3 frame 0\n");
    const std::size_t worse = text.find("cost  slow: led by update on leg-2-land-0,1\n");
    const std::size_t better = text.find("cost  slow: led by walk on leg-1\n");
    ASSERT_NE(fault, std::string::npos) << text;
    ASSERT_NE(worse, std::string::npos) << text;
    ASSERT_NE(better, std::string::npos) << text;
    EXPECT_LT(fault, worse);
    EXPECT_LT(worse, better);
    // **The counts as the record states them**, a line a tour's driver reads in place of the report's
    // wording: what stands in the table, the dropped left to the report.
    EXPECT_EQ(countFindings(table), (FindingCounts{ .mFaults = 1, .mCosts = 2, .mSigns = 2046, .mExpected = 0 }));
    EXPECT_EQ(
        recordFindingsLine(countFindings(table)),
        "{\"findings\": {\"faults\": 1, \"costs\": 2, \"signs\": 2046, \"expected\": 0}}\n"
    );
    EXPECT_NE(
        text.find(
            "tour findings: 1 faults, 2 costs, 2046 signs, 0 expected, past the table's bound: 3 "
            "noted\n"
        ),
        std::string::npos
    ) << text;
    EXPECT_NE(
        text.find(
            "  worst at leg-2-land-0,1 frame 40, day 3 18:30 under Rain to Snow 25%\n"
            "  90.0 ms after 20.0: 3 meshes arrived, update 80.0\n"
        ),
        std::string::npos
    ) << text;
    EXPECT_NE(text.find("cell = 0,1"), std::string::npos) << "the block to stand there again\n" << text;
}

/// **The closing pass is growth where a figure of use came back past a tenth above the first's**: 1100
/// vertices against 1000 is a tenth and no growth, 1101 is; and the same for each figure. The room the
/// renderer holds for the flight's peak is no figure of it, nor the textures that rest.
TEST(RtxFindingTest, theClosingPassGrowsPastATenth) {
    constexpr std::uint64_t mebibyte = 1024 * 1024;
    const SoakFigures first{ .mVerticesUsed = 1000,
        .mIndicesUsed = 3000,
        .mInstances = 100,
        .mStructureLiveBytes = 200 * mebibyte,
        .mTextures = 400,
        .mMedianMs = 6.0,
        .mOpenFiles = 5 };
    EXPECT_EQ(describeGrowth(first, first), std::nullopt);
    EXPECT_EQ(describeGrowth(first, SoakFigures{ 1100, 3300, 110, 220 * mebibyte, 440, 6.6, 21 }), std::nullopt)
        << "a tenth, and sixteen files";

    // Each figure past a tenth alone is growth: 1101 of 1000, 3301 of 3000, 111 of 100, 221 of 200 MiB,
    // 441 of 400 textures, 6.7 of 6.0.
    const auto with = [&]<class Figure>(Figure SoakFigures::* figure, const Figure value) {
        SoakFigures again = first;
        again.*figure = value;
        return describeGrowth(first, again);
    };
    EXPECT_EQ(
        with(&SoakFigures::mVerticesUsed, 1101u),
        "the first leg again came to 1101 vertices in use against 1000, 3000 indices against 3000, 100 "
        "instances against 100, 200.0 MiB of live structures against 200.0, 400 textures named against 400, "
        "a 6.00 ms median frame against 6.00, and 5 open files against 5"
    );
    EXPECT_NE(with(&SoakFigures::mIndicesUsed, 3301u), std::nullopt);
    EXPECT_NE(with(&SoakFigures::mInstances, 111u), std::nullopt);
    EXPECT_NE(with(&SoakFigures::mStructureLiveBytes, 221 * mebibyte), std::nullopt);
    EXPECT_NE(with(&SoakFigures::mTextures, 441u), std::nullopt);
    EXPECT_NE(with(&SoakFigures::mMedianMs, 6.7), std::nullopt);
    EXPECT_NE(with(&SoakFigures::mOpenFiles, std::uint64_t{ 22 }), std::nullopt);
    EXPECT_EQ(describeGrowth(first, SoakFigures{ 500, 1500, 50, 100 * mebibyte, 200, 3.0, 0 }), std::nullopt)
        << "a shrink";

    // What the place has in use, and none of the room held for the flight's peak.
    BenchPlace place;
    place.mHeld.mDevice.mHeapCount = 1;
    place.mHeld.mDevice.mHeaps[0] = Rtx::HeapUse{ .mLive = 7 * mebibyte, .mDeviceLocal = true };
    place.mHeld.mContent.mVerticesUsed = 42;
    place.mHeld.mContent.mVertexEnd = 4200;
    place.mHeld.mContent.mIndicesUsed = 126;
    place.mHeld.mScene.mInstances.mPlaced = 9;
    place.mHeld.mScene.mInstanceSlots = 900;
    place.mHeld.mScene.mStructureLiveBytes = 5;
    place.mHeld.mScene.mStructureBytes = 50;
    place.mHeld.mScene.mTextureCount = 11;
    place.mHeld.mContent.mRestingTextures = 4;
    place.at(Rtx::Timing::Frame).mMedian = 5.5;
    const SoakFigures read = SoakFigures::of(place);
    EXPECT_EQ(read.mVerticesUsed, 42u);
    EXPECT_EQ(read.mIndicesUsed, 126u);
    EXPECT_EQ(read.mInstances, 9u);
    EXPECT_EQ(read.mStructureLiveBytes, 5u);
    EXPECT_EQ(read.mTextures, 7u) << "11 standing, 4 of them resting";
    EXPECT_EQ(read.mMedianMs, 5.5);
}
} // namespace
} // namespace RtxTool
