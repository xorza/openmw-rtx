#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/deedlog.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/lockorder.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/threadvitals.hpp>

namespace Common {
namespace {
using std::chrono::milliseconds;

constexpr std::chrono::steady_clock::time_point at(const std::int64_t ms) {
    return std::chrono::steady_clock::time_point(milliseconds(ms));
}

Deed deedOf(const Label label, const std::int64_t began, const std::int64_t took) {
    return { .mDoing = Doing::Turn, .mLabel = label, .mBegan = at(began), .mTook = milliseconds(took) };
}

std::vector<std::string_view> labelsOf(const std::vector<LoggedDeed>& deeds) {
    std::vector<std::string_view> labels;
    labels.reserve(deeds.size());
    for (const LoggedDeed& logged : deeds) {
        labels.push_back(logged.mDeed.mLabel.getText());
    }
    return labels;
}

/// **A reading holds what touched its time, in the order noted**, and each whole.
TEST(DeedLogTest, aReadingHoldsWhatTouchedItsTime) {
    DeedLog log(8);
    log.add(7, "loader", deedOf("before", 0, 9));
    log.add(7, "loader", deedOf("into", 0, 10));
    log.add(7, "loader", deedOf("across", 5, 50));
    log.add(7, "loader", deedOf("out of", 20, 90));
    log.add(7, "loader", deedOf("after", 21, 1));
    Deed whole{ .mDoing = Doing::Call, .mLabel = "read", .mBegan = at(12), .mTook = milliseconds(3), .mBytes = 4096 };
    whole.mSubject = 3;
    whole.mAt = 0;
    whole.mBy = Label("main");
    whole.mByInCalls = milliseconds(2);
    log.add(9, "sound", whole);

    std::vector<LoggedDeed> read;
    log.read(at(10), at(20), read);
    EXPECT_EQ(labelsOf(read), (std::vector<std::string_view>{ "into", "across", "out of", "read" }));
    const LoggedDeed& last = read.back();
    EXPECT_EQ(last.mThread, 9u);
    EXPECT_EQ(last.mRole, Label("sound"));
    EXPECT_EQ(last.mDeed.mDoing, Doing::Call);
    EXPECT_EQ(last.mDeed.mBegan, at(12));
    EXPECT_EQ(last.mDeed.mTook, milliseconds(3));
    EXPECT_EQ(last.mDeed.mBytes, 4096u);
    EXPECT_EQ(last.mDeed.mSubject, std::optional<std::uint64_t>(3));
    EXPECT_EQ(last.mDeed.mAt, std::optional<std::uint64_t>(0)) << "nought is a place";
    EXPECT_EQ(last.mDeed.mBy, Label("main"));
    EXPECT_EQ(last.mDeed.mByInCalls, milliseconds(2));
    EXPECT_FALSE(read.front().mDeed.mSubject.has_value());
    EXPECT_FALSE(read.front().mDeed.mAt.has_value());
    EXPECT_FALSE(read.front().mDeed.mBy.has_value());
    EXPECT_EQ(log.countLost(), 0u);
}

/// **The oldest are written over**, and how many is said.
TEST(DeedLogTest, theOldestAreWrittenOver) {
    DeedLog log(3);
    for (const Label label : { Label("a"), Label("b"), Label("c"), Label("d"), Label("e") }) {
        log.add(1, "main", deedOf(label, 0, 1));
    }
    std::vector<LoggedDeed> read;
    log.read(at(0), at(1), read);
    EXPECT_EQ(labelsOf(read), (std::vector<std::string_view>{ "c", "d", "e" }));
    EXPECT_EQ(log.countLost(), 2u);
}

/// **No deed is read half written**, with writers that come round the ring under the reader: each of theirs takes as
/// long as its bytes say.
TEST(DeedLogTest, aDeedIsReadWholeOrNotAtAll) {
    DeedLog log(64);
    std::vector<std::jthread> writers;
    writers.reserve(3);
    for (std::uint64_t writer = 1; writer <= 3; ++writer) {
        writers.emplace_back([&log, writer](const std::stop_token& stop) {
            for (std::uint64_t turn = 0; !stop.stop_requested(); ++turn) {
                const std::uint64_t value = turn * 4 + writer;
                log.add(
                    value, "writer",
                    { .mDoing = Doing::Turn,
                        .mLabel = "turn",
                        .mBegan = at(0),
                        .mTook = std::chrono::nanoseconds(value),
                        .mBytes = value }
                );
            }
        });
    }
    std::vector<LoggedDeed> read;
    std::size_t seen = 0;
    for (std::size_t round = 0; round < 2000 || seen < 1000; ++round) {
        log.read(at(0), at(0), read);
        for (const LoggedDeed& logged : read) {
            ASSERT_EQ(logged.mDeed.mBytes, logged.mThread);
            ASSERT_EQ(static_cast<std::uint64_t>(logged.mDeed.mTook.count()), logged.mThread);
        }
        seen += read.size();
    }
}

/// **A thread's vitals put what they are told into the log they were handed**, under the thread's own id and name.
TEST(DeedLogTest, aThreadsDeedsGoIntoTheLogItWasHanded) {
    DeedLog log(4);
    RoleTallies tallies;
    LockOrder order;
    {
        const ThreadVitals own("loader", 42, tallies, { .mOrder = order, .mLog = &log });
        const WorkScope worked(Doing::Turn, "cell");
    }
    std::vector<LoggedDeed> read;
    log.read(std::chrono::steady_clock::time_point::min(), std::chrono::steady_clock::time_point::max(), read);
    ASSERT_EQ(read.size(), 1u);
    EXPECT_EQ(read[0].mThread, 42u);
    EXPECT_EQ(read[0].mRole, Label("loader"));
    EXPECT_EQ(read[0].mDeed.mLabel, Label("cell"));
}
} // namespace
} // namespace Common
