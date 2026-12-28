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
#include <apps/rtxtool/model/measurewindow.hpp>
#include <apps/rtxtool/model/place.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/world/weather.hpp>

namespace RtxTool
{
    namespace
    {
        FindingPlace placeAt(const std::string& leg, const std::uint32_t frame)
        {
            FindingPlace place{ .mLeg = leg, .mFrame = frame };
            place.mStood.mName = leg;
            return place;
        }

        /// **Each kind has one name, a fault fails on its own and a cost does not.**
        TEST(RtxFindingTest, eachKindHasOneNameAndAVerdict)
        {
            for (std::size_t at = 0; at < static_cast<std::size_t>(FindingKind::Count); ++at)
            {
                const auto kind = static_cast<FindingKind>(at);
                EXPECT_EQ(findingNamed(findingName(kind)), kind) << findingName(kind);
            }
            EXPECT_EQ(findingNamed("nonesuch"), std::nullopt);
            EXPECT_EQ(verdictOf(FindingKind::Pop), FindingVerdict::Fault);
            EXPECT_EQ(verdictOf(FindingKind::Hitch), FindingVerdict::Cost);
            EXPECT_EQ(verdictOf(FindingKind::Mark), FindingVerdict::Mark);

            // **Every kind is listed once, under its own verdict**, by the name `--fail-on` reads.
            std::size_t listed = 0;
            for (const FindingVerdict verdict : { FindingVerdict::Fault, FindingVerdict::Cost, FindingVerdict::Mark })
            {
                const std::string list = listFindingKinds(verdict);
                for (std::size_t at = 0; at <= list.size();)
                {
                    const std::size_t end = std::min(list.find(", ", at), list.size());
                    const std::optional<FindingKind> kind = findingNamed(list.substr(at, end - at));
                    ASSERT_TRUE(kind.has_value()) << list;
                    EXPECT_EQ(verdictOf(*kind), verdict) << findingName(*kind);
                    ++listed;
                    at = end + 2;
                }
            }
            EXPECT_EQ(listed, static_cast<std::size_t>(FindingKind::Count));
            EXPECT_EQ(listFindingKinds(FindingVerdict::Mark), "mark");
        }

        /// **The same kind and detail is counted once, with its first place and its worst figure**, and two details
        /// of one kind are two findings.
        TEST(RtxFindingTest, aFindingIsCountedOnceWithItsFirstPlace)
        {
            FindingTable table;
            EXPECT_TRUE(table.takesPlace(FindingKind::NotFinite, "bounce"));
            table.add(FindingKind::NotFinite, "bounce", placeAt("leg-1", 10));
            EXPECT_FALSE(table.takesPlace(FindingKind::NotFinite, "bounce", 9.0)) << "placed at its first";
            EXPECT_TRUE(table.takesPlace(FindingKind::NotFinite, "visibility"));
            EXPECT_TRUE(table.takesPlace(FindingKind::Refused, "bounce")) << "a kind apart";
            table.add(FindingKind::NotFinite, "bounce", placeAt("leg-3", 20), FindingMet{ .mMs = 4.0 });
            table.count(FindingKind::NotFinite, "bounce", 2.0);
            table.add(FindingKind::NotFinite, "visibility", placeAt("leg-2", 5));

            ASSERT_EQ(table.getFindings().size(), 2u);
            const Finding& bounce = table.getFindings()[0];
            EXPECT_EQ(bounce.mCount, 3u);
            EXPECT_EQ(bounce.mPlace.mLeg, "leg-1");
            EXPECT_EQ(bounce.mPlace.mFrame, 10u);
            EXPECT_EQ(bounce.mWorstMs, 4.0);
            EXPECT_EQ(table.getDropped(FindingKind::NotFinite), 0u);
        }

        /// **A hitch is placed at its worst, with what it came to there**: a worse figure moves the place and the
        /// note, a better one counts and moves nothing, and one as bad as the worst is not worse.
        TEST(RtxFindingTest, aHitchIsPlacedAtItsWorst)
        {
            FindingTable table;
            const std::string_view detail = "led by update on leg-1";
            table.add(FindingKind::Hitch, detail, placeAt("leg-1", 10), FindingMet{ .mMs = 40.0, .mNote = "40" });
            EXPECT_FALSE(table.takesPlace(FindingKind::Hitch, detail, 30.0));
            EXPECT_FALSE(table.takesPlace(FindingKind::Hitch, detail, 40.0)) << "as bad is not worse";
            EXPECT_TRUE(table.takesPlace(FindingKind::Hitch, detail, 41.0));
            table.count(FindingKind::Hitch, detail, 30.0);
            table.add(FindingKind::Hitch, detail, placeAt("leg-1", 30), FindingMet{ .mMs = 90.0, .mNote = "90" });

            ASSERT_EQ(table.getFindings().size(), 1u);
            const Finding& hitch = table.getFindings()[0];
            EXPECT_EQ(hitch.mCount, 3u);
            EXPECT_EQ(hitch.mPlace.mFrame, 30u);
            EXPECT_EQ(hitch.mNote, "90");
            EXPECT_EQ(hitch.mWorstMs, 90.0);
        }

        /// **A hitch is counted under its leg and the stretch it spent most in, and says what it came to**: the key
        /// refills its buffer, a share of a stretch never leads, and the cells the game loaded are said only where
        /// it loaded some.
        TEST(RtxFindingTest, aHitchIsKeyedByItsLegAndItsLeadingStretch)
        {
            Rtx::FrameSpend spend;
            spend.at(Rtx::Timing::Frame) = 77.4;
            spend.at(Rtx::Timing::Update) = 52.4;
            spend.at(Rtx::Timing::Finish) = 10.3;
            spend.at(Rtx::Timing::Wait) = 10.0;
            spend.at(Rtx::Timing::Walk) = 4.5;
            spend.at(Rtx::Timing::Sleep) = 60.0;
            std::string key = "left over";
            describeHitchKey(key, "leg-93-closing--1,-15", spend);
            EXPECT_EQ(key, "led by update on leg-93-closing--1,-15") << "Sleep is a share of Update, not a stretch";
            spend.at(Rtx::Timing::Walk) = 60.0;
            describeHitchKey(key, "leg-2", spend);
            EXPECT_EQ(key, "led by walk on leg-2");

            const ClosedSpan span{ .mSpend = spend, .mArrived = 3 };
            EXPECT_EQ(describeHitch(HitchMet{ .mSpan = span, .mLastMs = 24.4 }),
                "77.4 ms after 24.4: 3 meshes arrived, walk 60.0 update 52.4 finish 10.3");
            EXPECT_EQ(describeHitch(HitchMet{ .mSpan = span, .mLastMs = 24.4, .mLoaded = 2 }),
                "77.4 ms after 24.4, the game loading 2 cells: 3 meshes arrived, walk 60.0 update 52.4 finish 10.3");
            EXPECT_EQ(describeHitch(HitchMet{ .mSpan = span, .mLastMs = 24.4, .mLoaded = 2, .mHeldMs = 41.25 }),
                "77.4 ms after 24.4, the game loading 2 cells, its crossing held 41.2 ms: 3 meshes arrived, walk 60.0 "
                "update 52.4 finish 10.3");
            EXPECT_EQ(describeHitch(HitchMet{ .mSpan = span, .mLastMs = 24.4, .mHeldMs = 8.0 }),
                "77.4 ms after 24.4, its crossing held 8.0 ms: 3 meshes arrived, walk 60.0 update 52.4 finish 10.3");
        }

        /// **Past its bound a finding is counted as dropped, by kind**, so the run's memory holds whatever the content
        /// does; a cost never takes a fault's room, and a fault dropped fails the run.
        TEST(RtxFindingTest, pastItsBoundAFindingIsCountedAsDropped)
        {
            FindingTable table;
            for (std::size_t at = 0; at < FindingTable::sMost + 3; ++at)
                table.add(FindingKind::Hitch, std::to_string(at), placeAt("leg-1", 0));
            EXPECT_EQ(table.getFindings().size(), FindingTable::sMost);
            EXPECT_EQ(table.getDropped(FindingKind::Hitch), 3u);
            EXPECT_FALSE(table.takesPlace(FindingKind::Hitch, "a hitch past the bound", 500.0));
            table.count(FindingKind::Hitch, "a hitch past the bound", 500.0);
            EXPECT_EQ(table.getDropped(FindingKind::Hitch), 4u);
            table.add(FindingKind::Hitch, "0", placeAt("leg-2", 0));
            EXPECT_EQ(table.getFindings()[0].mCount, 2u) << "one held is counted however full the table";
            EXPECT_EQ(table.statusUnder({}), ExitStatus::Passed) << "costs alone";

            EXPECT_TRUE(table.takesPlace(FindingKind::Refused, "a texture")) << "the costs took no fault's room";
            table.add(FindingKind::Refused, "a texture", placeAt("leg-9", 0));
            EXPECT_EQ(table.getFindings().size(), FindingTable::sMost + 1);

            FindingTable faults;
            for (std::size_t at = 0; at < FindingTable::sMost + 2; ++at)
                faults.add(FindingKind::Refused, std::to_string(at), placeAt("leg-1", 0));
            faults.add(FindingKind::NotFinite, "bounce", placeAt("leg-2", 0));
            EXPECT_EQ(faults.getDropped(FindingKind::Refused), 2u);
            EXPECT_EQ(faults.getDropped(FindingKind::NotFinite), 1u) << "dropped by its own kind";
            EXPECT_EQ(faults.getDropped(FindingKind::LogError), 0u);
            EXPECT_EQ(faults.getFindings().size(), FindingTable::sMost) << "nothing held for what was dropped";
            EXPECT_TRUE(faults.takesPlace(FindingKind::Mark, "here")) << "the faults took no cost's room";
        }

        /// **A fault fails the run, a cost only where the line names it.**
        TEST(RtxFindingTest, aFaultFailsTheRunAndACostWhereNamed)
        {
            FindingTable costs;
            costs.add(FindingKind::Hitch, "120 ms", placeAt("leg-1", 0), FindingMet{ .mMs = 120.0 });
            costs.add(FindingKind::Mark, "here", placeAt("leg-1", 0));
            EXPECT_EQ(costs.statusUnder({}), ExitStatus::Passed);
            const std::vector<FindingKind> hitches{ FindingKind::Hitch };
            EXPECT_EQ(costs.statusUnder(hitches), ExitStatus::Failed);

            FindingTable fault;
            fault.add(FindingKind::Outrun, "cell 3,1", placeAt("leg-1", 0));
            EXPECT_EQ(fault.statusUnder({}), ExitStatus::Failed);
            EXPECT_EQ(FindingTable{}.statusUnder({}), ExitStatus::Passed);

            // A cost the line names fails where it was only counted past the bound.
            FindingTable full;
            for (std::size_t at = 0; at <= FindingTable::sMost; ++at)
                full.add(FindingKind::Mark, std::to_string(at), placeAt("leg-1", 0));
            full.add(FindingKind::Hitch, "past the bound", placeAt("leg-2", 0), FindingMet{ .mMs = 120.0 });
            EXPECT_EQ(full.getDropped(FindingKind::Hitch), 1u);
            EXPECT_EQ(full.statusUnder({}), ExitStatus::Passed);
            EXPECT_EQ(full.statusUnder(hitches), ExitStatus::Failed);
        }

        /// **What the content is known to meet fails no run** (`Expectations`): a refusal named by its kind and detail
        /// is known and passes, the same kind with another detail is a fault, and an expectation nothing met is unmet.
        /// The file is refused where a section misses its detail, names a field it has not, a kind no finding has, or
        /// a kind and detail an earlier section named.
        TEST(RtxFindingTest, whatTheContentIsKnownToMeetFailsNoRun)
        {
            const auto read = [](const std::string& text) {
                std::istringstream in(text);
                return Expectations(BlockFile(in, "expected.cfg"));
            };
            const Expectations expected = read(
                "[the neck's colour is a normal map]\n"
                "kind = refused\n"
                "detail = a texture \"textures/tx_neck.dds\"\n"
                "[a blend no trace makes]\n"
                "kind = refused\n"
                "detail = a surface's state \"textures/well.dds\"\n");
            ASSERT_EQ(expected.getEntries().size(), 2u);
            EXPECT_EQ(expected.getEntries()[0].mName, "the neck's colour is a normal map");
            EXPECT_TRUE(expected.expects(FindingKind::Refused, "a texture \"textures/tx_neck.dds\""));
            EXPECT_FALSE(expected.expects(FindingKind::CheckFailed, "a texture \"textures/tx_neck.dds\""));

            FindingTable table(expected);
            table.add(FindingKind::Refused, "a texture \"textures/tx_neck.dds\"", placeAt("leg-1", 3));
            EXPECT_EQ(table.statusUnder({}), ExitStatus::Passed);
            ASSERT_EQ(table.getUnmet().size(), 1u);
            EXPECT_EQ(table.getUnmet()[0]->mName, "a blend no trace makes");

            const std::string known = describeFindings(table);
            EXPECT_EQ(countFindings(table), (FindingCounts{ .mFaults = 0, .mCosts = 0, .mExpected = 1 }));
            EXPECT_NE(known.find("tour findings: 0 faults, 0 costs and marks, 1 expected\n"), std::string::npos)
                << known;
            EXPECT_NE(known.find("UNMET [a blend no trace makes] refused: a surface's state \"textures/well.dds\"\n"),
                std::string::npos)
                << known;
            EXPECT_NE(known.find("known refused: a texture \"textures/tx_neck.dds\"\n"), std::string::npos) << known;

            table.add(FindingKind::Refused, "a texture \"textures/tx_other.dds\"", placeAt("leg-2", 0));
            EXPECT_EQ(table.statusUnder({}), ExitStatus::Failed) << "another texture of the kind";

            for (const std::string& broken : { std::string("[no detail]\nkind = refused\n"),
                     std::string("[a field it has not]\nkind = refused\ndetail = a mesh\nwhy = x\n"),
                     std::string("[no such kind]\nkind = refusal\ndetail = a mesh\n"),
                     std::string("[one]\nkind = refused\ndetail = a mesh\n[two]\nkind = refused\ndetail = a mesh\n") })
                EXPECT_THROW(read(broken), std::runtime_error) << broken;
        }

        /// **The report puts the faults first and the costs worst first**, each once with its count and where it is
        /// placed, under its hour and the sky as it crossed where they are known, what it came to there, the block
        /// to stand there again, and what fell past the bound by kind.
        TEST(RtxFindingTest, theReportPutsTheFaultsFirst)
        {
            FindingTable table;
            FindingPlace hitch = placeAt("leg-2-land-0,1", 40);
            hitch.mStood.mStand.mCell = CellAddress::exterior(0, 1);
            hitch.mStood.mStand.mEye = Misc::WorldPosition(1, 2, 3);
            hitch.mStood.mStand.mLook = Misc::WorldPosition(1, 3, 3);
            hitch.mStood.mSky.mHour = 18.5f;
            hitch.mStood.mSky.mDay = 2;
            hitch.mSky = FindingSky{ .mLeft = Rtx::Weather::Rain, .mArriving = Rtx::Weather::Snow, .mCrossed = 0.25f };
            table.add(FindingKind::Hitch, "led by walk on leg-1", placeAt("leg-1", 1), FindingMet{ .mMs = 30.0 });
            table.add(FindingKind::Hitch, "led by update on leg-2-land-0,1", hitch,
                FindingMet{ .mMs = 90.0, .mNote = "90.0 ms after 20.0: 3 meshes arrived, update 80.0" });
            table.add(FindingKind::LegFailed, "leg-3: stalled", placeAt("leg-3", 0));
            for (std::size_t at = 0; at < FindingTable::sMost; ++at)
                table.add(FindingKind::LogWarning, std::to_string(at), placeAt("leg-1", 0));
            table.add(FindingKind::LogWarning, "past", placeAt("leg-1", 0));

            const std::string text = describeFindings(table);
            const std::size_t fault = text.find("FAULT leg-failed: leg-3: stalled\n  first at leg-3 frame 0\n");
            const std::size_t worse = text.find("cost  hitch: led by update on leg-2-land-0,1, worst 90.0 ms");
            const std::size_t better = text.find("cost  hitch: led by walk on leg-1, worst 30.0 ms");
            ASSERT_NE(fault, std::string::npos) << text;
            ASSERT_NE(worse, std::string::npos) << text;
            ASSERT_NE(better, std::string::npos) << text;
            EXPECT_LT(fault, worse);
            EXPECT_LT(worse, better);
            // **The counts as the record states them**, a line a tour's driver reads in place of the report's
            // wording: what stands in the table, the dropped left to the report.
            EXPECT_EQ(countFindings(table), (FindingCounts{ .mFaults = 1, .mCosts = 2048, .mExpected = 0 }));
            EXPECT_EQ(recordFindingsLine(countFindings(table)),
                "{\"findings\": {\"faults\": 1, \"costs\": 2048, \"expected\": 0}}\n");
            EXPECT_NE(text.find("tour findings: 1 faults, 2048 costs and marks, 0 expected, past the table's bound: 3 "
                                "log-warning\n"),
                std::string::npos)
                << text;
            EXPECT_NE(text.find("  worst at leg-2-land-0,1 frame 40, day 3 18:30 under Rain to Snow 25%\n"
                                "  90.0 ms after 20.0: 3 meshes arrived, update 80.0\n"),
                std::string::npos)
                << text;
            EXPECT_NE(text.find("cell = 0,1"), std::string::npos) << "the block to stand there again\n" << text;
        }

        /// **The closing pass is growth where a figure of use came back past a tenth above the first's**: 1100
        /// vertices against 1000 is a tenth and no growth, 1101 is; and the same for each figure. The room the
        /// renderer holds for the flight's peak is no figure of it, nor the textures that rest.
        TEST(RtxFindingTest, theClosingPassGrowsPastATenth)
        {
            constexpr std::uint64_t mebibyte = 1024 * 1024;
            const SoakFigures first{ .mVerticesUsed = 1000,
                .mIndicesUsed = 3000,
                .mInstances = 100,
                .mStructureLiveBytes = 200 * mebibyte,
                .mTextures = 400,
                .mMedianMs = 6.0 };
            EXPECT_EQ(describeGrowth(first, first), std::nullopt);
            EXPECT_EQ(describeGrowth(first, SoakFigures{ 1100, 3300, 110, 220 * mebibyte, 440, 6.6 }), std::nullopt)
                << "a tenth";

            // Each figure past a tenth alone is growth: 1101 of 1000, 3301 of 3000, 111 of 100, 221 of 200 MiB,
            // 441 of 400 textures, 6.7 of 6.0.
            const auto with = [&]<class Figure>(Figure SoakFigures::* figure, const Figure value) {
                SoakFigures again = first;
                again.*figure = value;
                return describeGrowth(first, again);
            };
            EXPECT_EQ(with(&SoakFigures::mVerticesUsed, 1101u),
                "the first leg again came to 1101 vertices in use against 1000, 3000 indices against 3000, 100 "
                "instances against 100, 200.0 MiB of live structures against 200.0, 400 textures named against 400, "
                "and a 6.00 ms median frame against 6.00");
            EXPECT_NE(with(&SoakFigures::mIndicesUsed, 3301u), std::nullopt);
            EXPECT_NE(with(&SoakFigures::mInstances, 111u), std::nullopt);
            EXPECT_NE(with(&SoakFigures::mStructureLiveBytes, 221 * mebibyte), std::nullopt);
            EXPECT_NE(with(&SoakFigures::mTextures, 441u), std::nullopt);
            EXPECT_NE(with(&SoakFigures::mMedianMs, 6.7), std::nullopt);
            EXPECT_EQ(describeGrowth(first, SoakFigures{ 500, 1500, 50, 100 * mebibyte, 200, 3.0 }), std::nullopt)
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
    }
}
