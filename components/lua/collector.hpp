#pragma once

#include <cstdint>

struct lua_State;

namespace LuaUtil {
/// **Collects a state's garbage in steps, at a moment its owner picks**, so that the scripts, for which a frame waits,
/// seldom do it themselves: left alone, Lua collects as it allocates, and most of a long update was that.
///
/// A cycle begins once the heap grew by a quarter since the last one ended. Where the steps do not keep up and the heap
/// has doubled, Lua collects as it allocates again, and so it does where one stretch of scripts doubles it: the heap
/// has its bound either way.
class Collector {
public:
    explicit Collector(lua_State& state)
        : mState(state) {}

    /// About `kilobytes` of the work.
    ///
    /// @return whether there is no more for now.
    bool step(std::int32_t kilobytes);

    /// Everything nothing holds any more, what only garbage held among it, however long it takes.
    void collectAll();

private:
    std::int32_t heldKilobytes() const;

    lua_State& mState;

    /// What was held as the last cycle ended.
    std::int32_t mKeptKilobytes = 0;
    bool mIsInCycle = false;
};
} // namespace LuaUtil
