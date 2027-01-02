#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/rtx/run/framejudge.hpp>
#include <apps/openmw/mwrender/rtx/run/framereport.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/frameshare.hpp>
#include <components/common/vitals/label.hpp>
#include <components/debug/longeststage.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/testing/figureof.hpp>
#include <components/testing/util.hpp>
#include <components/threads/thread.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>

namespace MWRender {
namespace {
using std::chrono::microseconds;
using std::chrono::milliseconds;

struct FrameJudgeTest : testing::Test {
    Threads::ThreadSystem mThreads{ 2 };
    Disk::FileSystem mDisk;
    Vitals::Board mBoard{ std::span<std::byte>() };
    FrameJudge mJudge{ mThreads, mDisk, mBoard, milliseconds(20) };
    std::vector<Vitals::Incident> mRaised;

    /// What was raised for `report`.
    const std::vector<Vitals::Incident>& judge(const FrameReport& report, const Judges judges = Judges::Everything) {
        mJudge.judge(report, judges);
        mBoard.takeRaised(mRaised);
        return mRaised;
    }

    /// What `flag` was last raised with, and nothing where it was not.
    const Vitals::Incident* find(const Vitals::Flag& flag) const {
        const auto met = std::ranges::find(mRaised, &flag, &Vitals::Incident::mFlag);
        return met != mRaised.end() ? &*met : nullptr;
    }

    /// A frame that closed a span of `ms`, a millisecond of it the trace's and the rest the walk's.
    static FrameReport frameOf(const double ms) {
        Rtx::FrameSpend spend;
        spend.at(Rtx::Timing::Frame) = ms;
        spend.at(Rtx::Timing::Trace) = 1.0;
        spend.at(Rtx::Timing::Walk) = ms - 1.0;
        FrameReport report;
        report.mClosed = spend;
        return report;
    }
};

/// **A slow frame is one over what the run calls slow, and a hitch one that took half as long again as the frame
/// before**: of 10, 20, 30, 45, 46 and 70 ms under 20, 30 is no hitch after 20 at half as long again exactly, nor 45
/// after 30, 46 after 45 is slow, and 70 after 46 is a hitch. Each says what led it and what it came to.
TEST_F(FrameJudgeTest, aHitchIsASlowFrameHalfAsLongAgainAsTheFrameBefore) {
    EXPECT_TRUE(judge(frameOf(10.0)).empty());
    EXPECT_TRUE(judge(frameOf(20.0)).empty()) << "at the bound";

    for (const double slow : { 30.0, 45.0, 46.0 }) {
        ASSERT_EQ(judge(frameOf(slow)).size(), 1u) << slow;
        EXPECT_EQ(mRaised[0].mFlag, &sSlowFrames) << slow;
        EXPECT_EQ(mRaised[0].mSubject, "led by walk");
        EXPECT_EQ(mRaised[0].mWorst, slow);
    }

    FrameReport crossed = frameOf(70.0);
    crossed.mHeldAtCrossing = Rtx::CrossingHold{ .mMs = 22.5, .mNearMs = 0.0, .mCovers = 2 };
    ASSERT_EQ(judge(crossed).size(), 1u);
    EXPECT_EQ(mRaised[0].mFlag, &sHitch);
    EXPECT_EQ(
        mRaised[0].mNote,
        "70.0 ms after 46.0, its crossing held 22.5 ms: 0 meshes arrived, walk 69.0 trace 1.0 finish 0.0"
    );
}

/// **What arrived is said of the frame it arrived on**, whose work the next one's span closes, and a screen of the
/// interface takes the frame's time and is no slow frame.
TEST_F(FrameJudgeTest, aHitchSaysWhatTheFrameBeforeBroughtAndAScreenIsNone) {
    FrameReport brought = frameOf(10.0);
    brought.mUpload.mArrivedMeshes = 3;
    judge(brought);
    ASSERT_EQ(judge(frameOf(40.0)).size(), 1u);
    EXPECT_EQ(mRaised[0].mNote, "40.0 ms after 10.0: 3 meshes arrived, walk 39.0 trace 1.0 finish 0.0");

    FrameReport staged = frameOf(70.0);
    staged.mStage = Debug::Stage{ .mName = "world", .mMs = 60.25 };
    ASSERT_EQ(judge(staged).size(), 1u);
    EXPECT_EQ(
        mRaised[0].mNote,
        "70.0 ms after 40.0: 0 meshes arrived, walk 69.0 trace 1.0 finish 0.0; of the update, world 60.2"
    );

    FrameReport still = frameOf(200.0);
    still.mShare = { .mTook = milliseconds(200),
        .mRan = milliseconds(4),
        .mReady = milliseconds(3),
        .mNamed = milliseconds(181),
        .mPagesFetched = 2,
        .mLongestWait = Common::Deed{ .mDoing = Common::Doing::Lock,
            .mLabel = "object cache",
            .mTook = milliseconds(180),
            .mBy = Common::Label("work queue"),
            .mByInCalls = milliseconds(176) } };
    judge(still);
    ASSERT_NE(find(sHitch), nullptr);
    const std::string stretches = "200.0 ms after 70.0: 0 meshes arrived, walk 199.0 trace 1.0 finish 0.0";
    EXPECT_EQ(
        find(sHitch)->mNote,
        stretches + "; waited 180.0 for \"object cache\", held by \"work queue\", 176.0 of it at a file"
            + "; no CPU free for 3.0; stood 12.0 for no known reason; 2 pages came from the disk"
    );

    // A job waits for itself, and under a millisecond explains nothing.
    still.mClosed->at(Rtx::Timing::Frame) = 400.0;
    still.mShare = { .mTook = milliseconds(4),
        .mReady = microseconds(999),
        .mNamed = milliseconds(3),
        .mLongestWait = Common::Deed{ .mDoing = Common::Doing::Wait,
            .mLabel = "kernels",
            .mTook = milliseconds(3),
            .mBy = Common::Label("kernels") } };
    ASSERT_EQ(judge(still).size(), 1u);
    EXPECT_TRUE(mRaised[0].mNote.ends_with("finish 0.0; waited 3.0 for \"kernels\"")) << mRaised[0].mNote;

    FrameReport screen = frameOf(10.0);
    screen.mClosed->at(Rtx::Timing::Frame) = 510.0;
    screen.mClosed->at(Rtx::Timing::Interface) = 500.0;
    EXPECT_TRUE(judge(screen).empty());
}

/// **A frame's thread may stand still for a millisecond of each kind, and no longer**: for another thread, for a CPU,
/// and for no known reason.
TEST_F(FrameJudgeTest, standingStillIsRaisedPastItsMillisecond) {
    judge(frameOf(10.0));

    FrameReport still = frameOf(10.0);
    still.mShare = { .mTook = milliseconds(3),
        .mReady = milliseconds(1),
        .mNamed = milliseconds(1),
        .mLongestForThread = Common::Deed{ .mDoing = Common::Doing::Lock,
            .mLabel = "object cache",
            .mTook = milliseconds(1),
            .mBy = Common::Label("work queue") } };
    EXPECT_TRUE(judge(still).empty()) << "at the limit";

    still.mShare.mLongestForThread->mTook += microseconds(1);
    ASSERT_EQ(judge(still).size(), 1u);
    EXPECT_EQ(mRaised[0].mFlag, &sFrameWaited);
    EXPECT_EQ(mRaised[0].mSubject, "object cache");
    EXPECT_EQ(mRaised[0].mNote, "for \"work queue\"");
    EXPECT_EQ(mRaised[0].mWorst, 1.001);
    still.mShare.mLongestForThread.reset();

    // Ready for 2 ms of 4, and 1 ms is left.
    still.mShare.mTook += milliseconds(1);
    still.mShare.mReady = milliseconds(2);
    ASSERT_EQ(judge(still).size(), 1u);
    EXPECT_EQ(mRaised[0].mFlag, &sFrameCrowded);
    EXPECT_EQ(mRaised[0].mWorst, 2.0);

    still.mShare.mReady = milliseconds(1);
    still.mShare.mPagesFetched = 7;
    ASSERT_EQ(judge(still).size(), 1u);
    EXPECT_EQ(mRaised[0].mFlag, &sFrameUnnamed);
    EXPECT_EQ(mRaised[0].mNote, "7 pages came from the disk");
    EXPECT_EQ(mRaised[0].mWorst, 2.0);
}

/// **Any call of the disk's on a frame is raised**, however short, by what was asked and of which file. What led up to
/// the first frame judged whole is not the game's own, and is not.
TEST_F(FrameJudgeTest, aFrameThatReachesTheDiskIsRaised) {
    FrameReport report = frameOf(10.0);
    report.mShare = { .mTook = milliseconds(1),
        .mRan = milliseconds(1),
        .mInCalls = microseconds(30),
        .mLongestCall = Common::Deed{ .mDoing = Common::Doing::Call, .mLabel = "stat", .mTook = microseconds(20) } };
    EXPECT_TRUE(judge(report).empty()) << "the first";
    ASSERT_EQ(judge(report).size(), 1u);
    EXPECT_EQ(mRaised[0].mFlag, &sFrameDisk);
    EXPECT_EQ(mRaised[0].mSubject, "stat");
    EXPECT_EQ(mRaised[0].mNote, "");
    EXPECT_EQ(mRaised[0].mWorst, 0.03) << "of all its calls";

    const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "morrowind.bsa";
    ASSERT_TRUE(mDisk.writeWhole(path, "x", Platform::Durability::Whole).isOk());
    std::string read;
    ASSERT_TRUE(mDisk.readWhole(path, read, 1).isOk());
    report.mShare.mLongestCall->mSubject = 0;
    ASSERT_EQ(judge(report).size(), 1u);
    EXPECT_EQ(mRaised[0].mNote, "morrowind.bsa");

    judge(report, Judges::ContentAlone);
    EXPECT_EQ(find(sFrameDisk), nullptr);
}

/// **A thread started between two frames that are judged is raised by its name**, and one started behind a loading
/// screen is not.
TEST_F(FrameJudgeTest, aThreadStartedInPlayIsRaised) {
    const auto start = [&](const Common::Label name) {
        const Threads::Thread thread = mThreads.start(name, Threads::Priority::Normal, [] {});
    };
    start("loader");
    judge(frameOf(10.0));
    EXPECT_TRUE(mRaised.empty());

    start("hands");
    start("hands");
    start("loader");
    ASSERT_EQ(judge(frameOf(10.0)).size(), 2u);
    EXPECT_EQ(mRaised[0].mFlag, &sThreadInPlay);
    EXPECT_EQ(mRaised[0].mSubject, "loader");
    EXPECT_EQ(mRaised[0].mWorst, 1.0);
    EXPECT_EQ(mRaised[1].mSubject, "hands");
    EXPECT_EQ(mRaised[1].mWorst, 2.0);
    EXPECT_TRUE(judge(frameOf(10.0)).empty()) << "once each";

    start("loader");
    judge(frameOf(10.0), Judges::ContentAlone);
    EXPECT_TRUE(mRaised.empty());
    EXPECT_TRUE(judge(frameOf(10.0)).empty());
}

/// **A frame whose content alone is judged has neither its time nor its picture judged, and the next follows
/// nothing**: a slow one after it is no hitch, as nothing says what it stands out from.
TEST_F(FrameJudgeTest, aFrameNobodyPlaysIsJudgedForItsContentAlone) {
    FrameReport report = frameOf(500.0);
    report.mUpload.mLack.mDeferredTextures = 4;
    report.mResidency.mStarvedTextures = 1;
    const std::array refused{ Rtx::Refusal{ .mKind = Rtx::Refused::Mesh, .mWhy = "past a block" } };
    report.mRefusals = refused;

    judge(frameOf(10.0));
    ASSERT_EQ(judge(report, Judges::ContentAlone).size(), 1u);
    EXPECT_EQ(mRaised[0].mFlag, &sRefused);

    ASSERT_EQ(judge(report).size(), 3u) << "the refusal is raised once";
    EXPECT_EQ(mRaised[0].mFlag, &sStandIn);
    EXPECT_EQ(mRaised[0].mSubject, "");
    EXPECT_EQ(mRaised[0].mNote, "4 textures");
    EXPECT_EQ(mRaised[1].mFlag, &sStarved);
    EXPECT_EQ(mRaised[1].mNote, "1 textures and 0 meshes fitted nowhere at their floors");
    EXPECT_EQ(mRaised[2].mFlag, &sSlowFrames);
}

/// **A shown texture may stand below its want for `sBelowWantFramesMost` frames on end**, and one that reached it
/// counts anew.
TEST_F(FrameJudgeTest, aTextureBelowItsWantIsRaisedPastItsFrames) {
    FrameReport below = frameOf(10.0);
    below.mResidency.mBelowWant = 2;
    for (std::uint32_t at = 0; at < FrameJudge::sBelowWantFramesMost; ++at) {
        ASSERT_TRUE(judge(below).empty()) << at;
    }
    ASSERT_EQ(judge(below).size(), 1u);
    EXPECT_EQ(mRaised[0].mFlag, &sBelowWant);
    EXPECT_EQ(mRaised[0].mNote, "for 121 frames on end");

    judge(frameOf(10.0));
    EXPECT_TRUE(judge(below).empty());
}

/// **Each refusal is raised once, by its kind, its name and why**, and the same thing refused for another reason is
/// another.
TEST_F(FrameJudgeTest, aRefusalIsRaisedOnceForEachReason) {
    std::vector<Rtx::Refusal> met{
        { .mKind = Rtx::Refused::Texture, .mName = "textures/tx_a.dds", .mWhy = "no file" }
    };
    FrameReport report = frameOf(10.0);
    report.mRefusals = met;
    ASSERT_EQ(judge(report).size(), 1u);
    EXPECT_EQ(mRaised[0].mSubject, "a texture \"textures/tx_a.dds\": no file");
    EXPECT_TRUE(judge(report).empty());

    met.push_back({ .mKind = Rtx::Refused::Mesh, .mWhy = "past a block" });
    met.push_back({ .mKind = Rtx::Refused::Texture, .mName = "textures/tx_a.dds", .mWhy = "its side is past 16384" });
    report.mRefusals = met;
    ASSERT_EQ(judge(report).size(), 2u);
    EXPECT_EQ(mRaised[0].mSubject, "a mesh: past a block");
    EXPECT_EQ(mRaised[1].mSubject, "a texture \"textures/tx_a.dds\": its side is past 16384");
}

/// **The board holds where the frames' seconds went**: two frames of 10 and 20 ms, a millisecond of each the trace's.
TEST_F(FrameJudgeTest, theStretchesAddUpOnTheBoard) {
    judge(FrameReport{});
    judge(frameOf(10.0));
    judge(frameOf(20.0), Judges::ContentAlone);
    EXPECT_EQ(TestingOpenMW::figureOf(mBoard, "frames"), 3.0);
    EXPECT_DOUBLE_EQ(TestingOpenMW::figureOf(mBoard, "frame: walk").value(), 0.028);
    EXPECT_DOUBLE_EQ(TestingOpenMW::figureOf(mBoard, "frame: trace").value(), 0.002);
    EXPECT_EQ(TestingOpenMW::figureOf(mBoard, "frame: present"), 0.0);
}
} // namespace
} // namespace MWRender
