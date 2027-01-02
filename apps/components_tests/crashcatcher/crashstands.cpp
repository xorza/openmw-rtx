#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/threadslot.hpp>
#include <components/common/vitals/threadstand.hpp>
#include <components/crashcatcher/crashstands.hpp>

namespace Crash {
namespace {
using Common::Doing;
using std::chrono::milliseconds;

constexpr std::chrono::steady_clock::time_point sNow{ std::chrono::seconds(100) };

struct CrashStandsTest : testing::Test {
    std::array<Common::ThreadStand, Common::ThreadSlot::sMost> mTable{};
    std::size_t mCount = 0;

    Common::ThreadStand& add(const std::uint64_t thread, const Common::Label role) {
        Common::ThreadStand& stand = mTable[mCount++];
        stand.mThread = thread;
        role.getText().copy(stand.mRole, Common::ThreadStand::sRoleRoom - 1);
        return stand;
    }

    void addStanding(
        const std::uint64_t thread,
        const Common::Label role,
        const Doing doing,
        const Common::Label what,
        const milliseconds ago
    ) {
        Common::ThreadStand& stand = add(thread, role);
        stand.mDoing = doing;
        stand.mSince = (sNow - ago).time_since_epoch().count();
        what.getText().copy(stand.mWhat, Common::ThreadStand::sWhatRoom - 1);
    }

    std::vector<std::string> describe(const std::uint64_t drawing) const {
        return describeStands(std::as_bytes(std::span(mTable)), drawing, sNow);
    }
};

/// **The thread that draws first, then the locks, the calls, the waits, and those that say nothing**, and threads that
/// stand in the same are one line, told by the one that stood the longest.
TEST_F(CrashStandsTest, aHangSaysWhatEachThreadStandsIn) {
    addStanding(5, "hands", Doing::Wait, "jobs", milliseconds(1500));
    addStanding(6, "hands", Doing::Wait, "jobs", milliseconds(3500));
    addStanding(7, "loader", Doing::Call, "read", milliseconds(12'000));
    add(8, "warmer").mIsIdle = true;
    addStanding(9, "sound", Doing::Lock, "buffers", milliseconds(200));
    addStanding(10, "main", Doing::Lock, "object cache", milliseconds(12'340));
    Common::ThreadStand& main = mTable[mCount - 1];
    main.mByThread = 7;
    std::string("loader").copy(main.mBy, 6);
    addStanding(11, "lua", Doing::Wait, "the update", milliseconds(100));
    std::string("main").copy(mTable[mCount - 1].mBy, 4);

    EXPECT_EQ(
        describe(10),
        (std::vector<std::string>{
            R"(thread 10 "main", which draws, waited 12.3 s for the lock "object cache", held by thread 7 "loader")",
            R"(thread 9 "sound" waited 0.2 s for the lock "buffers")",
            R"(thread 7 "loader" stood 12.0 s in the call "read")",
            R"(2 threads "hands" waited 3.5 s for "jobs")",
            R"(thread 11 "lua" waited 0.1 s for "the update" of "main")",
            R"(thread 8 "warmer", at idle priority, ran, or stood in nothing that is noted)",
        })
    );
}

/// **The bytes come out of another process**: a table of another size says nothing, a name with no end is cut, and a
/// thing no thread stands in is nothing.
TEST_F(CrashStandsTest, aTableThatIsNoneSaysNothing) {
    EXPECT_TRUE(describe(1).empty()) << "no thread";

    Common::ThreadStand& stand = add(3, "main");
    stand.mSince = 1;
    stand.mDoing = static_cast<Doing>(200);
    EXPECT_EQ(describe(0), (std::vector<std::string>{ R"(thread 3 "main" ran, or stood in nothing that is noted)" }));

    std::ranges::fill(stand.mRole, 'x');
    EXPECT_EQ(
        describe(0),
        (std::vector<std::string>{ R"(thread 3 "xxxxxxxxxxxxxxxxxxxxxxx" ran, or stood in nothing that is noted)" })
    );
    EXPECT_TRUE(describeStands(std::as_bytes(std::span(mTable).first(3)), 0, sNow).empty());
}
} // namespace
} // namespace Crash
