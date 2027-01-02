#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/timespread.hpp>

namespace Common {
namespace {
using std::chrono::microseconds;

// Two arrays, so two addresses, of one text.
constexpr char sOnce[] = "a lock";
constexpr char sAgain[] = "a lock";

/// **A row a deed and a name, and its times add up**: two waits of 2 and 6 µs for one lock whose name two files spelled
/// are one row, and a call of the same name is another.
TEST(RoleTalliesTest, aRowIsADeedAndAName) {
    RoleTallies tallies;
    tallies.add({ .mDoing = Doing::Lock, .mLabel = sOnce, .mTook = microseconds(2) });
    tallies.add({ .mDoing = Doing::Lock, .mLabel = sAgain, .mTook = microseconds(6) });
    tallies.add({ .mDoing = Doing::Call, .mLabel = sOnce, .mTook = microseconds(1), .mBytes = 4096 });

    std::vector<Tallied> rows;
    tallies.read(rows);
    ASSERT_EQ(rows.size(), 2u);
    EXPECT_EQ(rows[0].mDoing, Doing::Lock);
    EXPECT_EQ(rows[0].mLabel, Label("a lock"));
    EXPECT_EQ(rows[0].mTally.mCount, 2u);
    EXPECT_EQ(rows[0].mTally.mSum, microseconds(8));
    EXPECT_EQ(rows[0].mTally.mLongest, microseconds(6));
    EXPECT_EQ(rows[0].mTally.mBytes, 0u);
    EXPECT_EQ(rows[0].mTally.mSpread.mCounts[TimeSpread::stepOf(microseconds(2))], 1u);
    EXPECT_EQ(rows[0].mTally.mSpread.mCounts[TimeSpread::stepOf(microseconds(6))], 1u);
    EXPECT_EQ(rows[1].mDoing, Doing::Call);
    EXPECT_EQ(rows[1].mTally.mCount, 1u);
    EXPECT_EQ(rows[1].mTally.mBytes, 4096u);

    RoleTallies others;
    others.add({ .mDoing = Doing::Lock, .mLabel = sOnce, .mTook = microseconds(7) });
    others.read(rows);
    ASSERT_EQ(rows.size(), 2u) << "another kind of thread's are added";
    EXPECT_EQ(rows[0].mTally.mCount, 3u);
    EXPECT_EQ(rows[0].mTally.mSum, microseconds(15));
    EXPECT_EQ(rows[0].mTally.mLongest, microseconds(7));
}

/// What `RoleTallies::sRowsMost` names and two more are called.
template <std::size_t... at>
constexpr std::array<char[3], sizeof...(at)> spell(std::index_sequence<at...>) {
    return { { { static_cast<char>('a' + at / 10), static_cast<char>('0' + at % 10), '\0' }... } };
}

constexpr auto sNames = spell(std::make_index_sequence<RoleTallies::sRowsMost + 2>());

template <std::size_t... at>
constexpr std::array<Label, sizeof...(at)> label(std::index_sequence<at...>) {
    return { Label(sNames[at])... };
}

/// **Past its last row a deed is counted as one of the others**, by what was done, and one that has a row keeps it.
TEST(RoleTalliesTest, pastTheLastRowADeedIsCountedAmongTheOthers) {
    constexpr auto labels = label(std::make_index_sequence<RoleTallies::sRowsMost + 2>());
    RoleTallies tallies;
    for (const Label& name : labels) {
        tallies.add({ .mDoing = Doing::Wait, .mLabel = name, .mTook = microseconds(3) });
    }
    tallies.add({ .mDoing = Doing::Lock, .mLabel = labels.back(), .mTook = microseconds(5) });
    tallies.add({ .mDoing = Doing::Wait, .mLabel = labels.front(), .mTook = microseconds(3) });

    std::vector<Tallied> rows;
    tallies.read(rows);
    ASSERT_EQ(rows.size(), RoleTallies::sRowsMost + 2);
    EXPECT_EQ(rows.front().mTally.mCount, 2u);
    const Tallied& lock = rows[RoleTallies::sRowsMost];
    EXPECT_EQ(lock.mDoing, Doing::Lock);
    EXPECT_EQ(lock.mLabel, RoleTallies::sOthers);
    EXPECT_EQ(lock.mTally.mCount, 1u);
    const Tallied& wait = rows.back();
    EXPECT_EQ(wait.mDoing, Doing::Wait);
    EXPECT_EQ(wait.mLabel, RoleTallies::sOthers);
    EXPECT_EQ(wait.mTally.mCount, 2u);
    EXPECT_EQ(wait.mTally.mSum, microseconds(6));
}

/// Threads of one kind add at once, and none of it is lost.
TEST(RoleTalliesTest, handsAddAtOnce) {
    RoleTallies tallies;
    constexpr std::int32_t each = 10000;
    {
        std::vector<std::jthread> hands;
        hands.reserve(4);
        for (std::int32_t hand = 0; hand < 4; ++hand) {
            hands.emplace_back([&] {
                for (std::int32_t at = 0; at < each; ++at) {
                    tallies.add({ .mDoing = Doing::Turn, .mLabel = "turn", .mTook = microseconds(1 + at % 2) });
                }
            });
        }
    }
    std::vector<Tallied> rows;
    tallies.read(rows);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows[0].mTally.mCount, 4u * each);
    EXPECT_EQ(rows[0].mTally.mSum, microseconds(6 * each)) << "half of them one and half of them two";
    EXPECT_EQ(rows[0].mTally.mLongest, microseconds(2));
}
} // namespace
} // namespace Common
