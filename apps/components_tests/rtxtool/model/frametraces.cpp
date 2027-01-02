#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <apps/rtxtool/model/frametraces.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/deedlog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/renderer/framespend.hpp>
#include <components/testing/util.hpp>

namespace RtxTool {
namespace {
using Common::Deed;
using Common::Doing;
using std::chrono::milliseconds;

constexpr std::chrono::steady_clock::time_point at(const std::int64_t ms) {
    return std::chrono::steady_clock::time_point(milliseconds(ms));
}

struct FrameTracesTest : testing::Test {
    const std::filesystem::path mFolder = TestingOpenMW::currentTestDirPath();
    Disk::FileSystem mGame;
    Disk::FileSystem mOwn;
    Common::DeedLog mLog{ 64 };
    FrameTraces mTraces{ mLog };

    void frame(const std::string_view stop, const double ms, const std::int64_t ended) {
        Rtx::FrameSpend spend;
        spend.at(Rtx::Timing::Frame) = ms;
        spend.at(Rtx::Timing::Walk) = ms;
        mTraces.frame(stop, spend, at(ended));
    }

    std::string read(const std::string_view name) {
        std::string text;
        EXPECT_TRUE(mOwn.readWhole(mFolder / name, text, Platform::sUnbounded).isOk()) << name;
        return text;
    }

    static std::size_t count(const std::string& text, const std::string_view what) {
        std::size_t found = 0;
        for (std::size_t from = text.find(what); from != std::string::npos; from = text.find(what, from + 1)) {
            ++found;
        }
        return found;
    }
};

/// **Each of the longest frames brings what every thread did over the two seconds before it**, and the start what was
/// done before the first. Of a stop, the frames are numbered from one.
TEST_F(FrameTracesTest, aTraceHoldsTheTwoSecondsBeforeItsFrame) {
    mLog.add(7, "loader", { .mDoing = Doing::Turn, .mLabel = "booted", .mBegan = at(1000), .mTook = milliseconds(5) });
    mLog.add(7, "loader", { .mDoing = Doing::Turn, .mLabel = "older", .mBegan = at(2500), .mTook = milliseconds(5) });
    mLog.add(7, "loader", { .mDoing = Doing::Turn, .mLabel = "within", .mBegan = at(3000), .mTook = milliseconds(5) });
    mLog.add(7, "loader", { .mDoing = Doing::Turn, .mLabel = "past", .mBegan = at(5001), .mTook = milliseconds(5) });
    frame("the walk", 10.0, 2010);
    frame("the walk", 20.0, 2900);
    frame("the walk", 50.0, 5000);
    mTraces.endStop();
    frame("the flight", 30.0, 9000);
    mTraces.endStop();
    ASSERT_TRUE(mTraces.write(mOwn, mFolder, mGame).isOk());

    const std::string start = read("start.json");
    EXPECT_TRUE(start.starts_with(
        "{\"displayTimeUnit\":\"ms\",\"otherData\":{\"stop\":\"the start\",\"cut\":false},\"traceEvents\":["
    )) << start;
    EXPECT_EQ(count(start, R"("name":"booted")"), 1u);
    EXPECT_EQ(count(start, R"("name":"older")"), 0u) << "past the first frame's begin";

    // From 2950, two seconds before the frame that began at 4950, to its end at 5000.
    const std::string longest = read("frame-1.json");
    EXPECT_TRUE(longest.find(R"({"stop":"the walk","frame":3,"ms":50.000,"cut":false})") != std::string::npos);
    EXPECT_EQ(count(longest, R"("name":"older")"), 0u);
    EXPECT_EQ(count(longest, R"("name":"within")"), 1u);
    EXPECT_EQ(count(longest, R"("name":"past")"), 0u);
    EXPECT_EQ(count(longest, R"("name":"frame )"), 1u) << "the second ended before it";
    EXPECT_NE(
        longest.find(R"({"ph":"X","name":"frame 3","pid":1,"tid":0,"ts":4950000.000,"dur":50000.000,"args":{)"),
        std::string::npos
    ) << longest;

    EXPECT_NE(read("frame-2.json").find(R"({"stop":"the flight","frame":1,"ms":30.000)"), std::string::npos);
    EXPECT_NE(read("frame-4.json").find(R"("frame":1,"ms":10.000)"), std::string::npos);
    EXPECT_FALSE(std::filesystem::exists(mFolder / "frame-5.json"));
}

/// **A deed is an event of its own kind**: a slice, a mark where a queue was full, and a stretch beside the thread
/// where a piece lay in one; a batch once and not once a hand; and a file by its name without its folder.
TEST_F(FrameTracesTest, eachDeedIsAnEventOfItsKind) {
    const std::filesystem::path file = mFolder / "morrowind.esm";
    ASSERT_TRUE(mGame.writeWhole(file, "x", Platform::Durability::Whole).isOk());
    Deed deed{ .mDoing = Doing::Call, .mLabel = "read", .mBegan = at(10), .mTook = milliseconds(2), .mBytes = 9 };
    deed.mSubject = 0;
    deed.mAt = 4096;
    mLog.add(7, "loader", deed);
    for (std::size_t hand = 0; hand < 3; ++hand) {
        mLog.add(7, "loader", { .mDoing = Doing::Batch, .mLabel = "hands", .mBegan = at(1), .mTook = milliseconds(1) });
    }
    Deed lock{ .mDoing = Doing::Lock, .mLabel = "cache", .mBegan = at(20), .mTook = milliseconds(3) };
    lock.mBy = Common::Label("loader");
    lock.mByInCalls = milliseconds(1);
    mLog.add(8, "main", lock);
    lock.mDoing = Doing::BehindCall;
    mLog.add(8, "main", lock);
    mLog.add(8, "main", { .mDoing = Doing::Full, .mLabel = "jobs", .mBegan = at(30) });
    mLog.add(8, "main", { .mDoing = Doing::Queued, .mLabel = "cells", .mBegan = at(5), .mTook = milliseconds(35) });
    frame("the walk", 1.0, 101);
    mTraces.endStop();
    ASSERT_TRUE(mTraces.write(mOwn, mFolder, mGame).isOk());

    const std::string text = read("start.json");
    for (const std::string_view event :
        { R"({"ph":"X","name":"read","pid":1,"tid":7,"ts":10000.000,"cat":"call","args":{"what":"call","bytes":9,"file":"morrowind.esm","row":0,"at":4096},"dur":2000.000})",
            R"({"ph":"X","name":"cache","pid":1,"tid":8,"ts":20000.000,"cat":"lock","args":{"what":"lock","by":"loader","by at a file, ms":1.000},"dur":3000.000})",
            R"({"ph":"i","name":"jobs","pid":1,"tid":8,"ts":30000.000,"cat":"full","args":{"what":"full"},"s":"t"})",
            R"({"ph":"b","name":"cells","pid":1,"tid":8,"ts":5000.000,"cat":"queued","args":{"what":"queued"},"id":7})",
            R"({"ph":"e","name":"cells","pid":1,"tid":8,"ts":40000.000,"cat":"queued","id":7})",
            R"({"ph":"M","name":"thread_name","pid":1,"tid":7,"ts":0.000,"args":{"name":"loader"}})" }) {
        EXPECT_EQ(count(text, event), 1u) << event << '\n' << text;
    }
    EXPECT_EQ(count(text, R"("name":"hands")"), 1u);
    EXPECT_EQ(count(text, R"("name":"cache")"), 1u);
}
} // namespace
} // namespace RtxTool
