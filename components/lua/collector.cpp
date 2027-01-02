#include "collector.hpp"

#include <cstdint>

#include <lua.hpp>

namespace LuaUtil {
std::int32_t Collector::heldKilobytes() const {
    return lua_gc(&mState, LUA_GCCOUNT, 0);
}

bool Collector::step(const std::int32_t kilobytes) {
    if (!mIsInCycle && heldKilobytes() < mKeptKilobytes + mKeptKilobytes / 4) {
        return true;
    }

    const bool isDone = lua_gc(&mState, LUA_GCSTEP, kilobytes) == 1;
    mIsInCycle = !isDone;
    const std::int32_t held = heldKilobytes();
    if (isDone) {
        mKeptKilobytes = held;
    }

    // A step leaves Lua to go on at the next allocation. LuaJIT takes -1 as "once the heap has grown by its pause",
    // which is twice what is held; the other Lua goes on at once, as it did.
    if (held < 2 * mKeptKilobytes) {
        lua_gc(&mState, LUA_GCRESTART, -1);
    }
    return isDone;
}

void Collector::collectAll() {
    // What a finalizer let go of is garbage only to the cycle after it.
    for (std::int32_t cycle = 0; cycle < 5; ++cycle) {
        lua_gc(&mState, LUA_GCCOLLECT, 0);
    }
    mKeptKilobytes = heldKilobytes();
    mIsInCycle = false;
}
} // namespace LuaUtil
