#include <cstdint>
#include <memory>

#include <gtest/gtest.h>

#include <lua.hpp>

#include <components/lua/collector.hpp>

namespace LuaUtil {
namespace {
struct LuaCollectorTest : testing::Test {
    std::unique_ptr<lua_State, decltype(&lua_close)> mOwned{ luaL_newstate(), &lua_close };
    lua_State& mState = *mOwned;
    Collector mCollector{ mState };

    std::int32_t held() { return lua_gc(&mState, LUA_GCCOUNT, 0); }

    /// Strings of a kilobyte, which nothing holds.
    void litter(const std::int32_t kilobytes) { fill(kilobytes, false); }

    /// Strings of a kilobyte, which the registry holds.
    void keep(const std::int32_t kilobytes) { fill(kilobytes, true); }

    void finishCycle() {
        while (!mCollector.step(10)) {
        }
    }

private:
    void fill(const std::int32_t kilobytes, const bool kept) {
        for (std::int32_t at = 0; at < kilobytes; ++at) {
            lua_newuserdata(&mState, 1024);
            if (kept) {
                luaL_ref(&mState, LUA_REGISTRYINDEX);
            } else {
                lua_pop(&mState, 1);
            }
        }
    }
};

/// **Scripts allocate up to half as much again and Lua collects none of it**, where a step left it to go on at the next
/// allocation: 4 MB kept, 2 MB of litter, 6 MB held. The next steps collect it.
TEST_F(LuaCollectorTest, whatScriptsDropIsCollectedByTheStepsAlone) {
    keep(4096);
    finishCycle();
    const std::int32_t before = held();

    litter(2048);
    EXPECT_GE(held(), before + 2048);

    finishCycle();
    EXPECT_LT(held(), before + 64);
}

/// **A cycle begins once the heap grew by a quarter**: after 4 MB kept, 512 KB more are left lying, and 1.5 MB are not.
TEST_F(LuaCollectorTest, aCycleBeginsOnceTheHeapGrewByAQuarter) {
    keep(4096);
    finishCycle();
    const std::int32_t before = held();

    litter(512);
    EXPECT_TRUE(mCollector.step(1000000)) << "nothing to do";
    EXPECT_GE(held(), before + 512);

    litter(1024);
    EXPECT_FALSE(mCollector.step(1)) << "a cycle begun";
    finishCycle();
    EXPECT_LT(held(), before + 64);
}

/// **Litter that no step comes to has its bound**: 40 MB of it on 4 MB kept, and Lua collects by itself.
TEST_F(LuaCollectorTest, theHeapHasItsBoundWithNoStep) {
    keep(4096);
    finishCycle();
    const std::int32_t before = held();

    litter(40960);
    EXPECT_LT(held(), 4 * before);
}

/// Where everything was collected, the next cycle is held to what was left and not to what was there before.
TEST_F(LuaCollectorTest, collectingAllStartsAnew) {
    litter(4096);
    mCollector.collectAll();
    const std::int32_t left = held();
    EXPECT_LT(left, 256);

    litter(left);
    EXPECT_FALSE(mCollector.step(1));
}
} // namespace
} // namespace LuaUtil
