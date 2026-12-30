#pragma once

#include <cstdint>

#include <Recast.h>

#include <components/debug/debuglog.hpp>

namespace Nav {
/// Recast's messages in the game's log, down to a level. Which tile they are of is said by who asked for it.
class RecastContext final : public rcContext {
public:
    explicit RecastContext(Debug::Level maxLogLevel)
        : mMaxLogLevel(maxLogLevel) {}

private:
    const Debug::Level mMaxLogLevel;

    void doLog(rcLogCategory category, const char* message, std::int32_t length) override;
};
} // namespace Nav
