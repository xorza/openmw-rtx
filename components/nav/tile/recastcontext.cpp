#include "recastcontext.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>

#include <components/debug/debuglog.hpp>

namespace Nav {
namespace {
Debug::Level getLogLevel(const rcLogCategory category) {
    switch (category) {
        case RC_LOG_PROGRESS:
            return Debug::Verbose;
        case RC_LOG_WARNING:
            return Debug::Warning;
        case RC_LOG_ERROR:
            return Debug::Error;
    }
    return Debug::Debug;
}
} // namespace

void RecastContext::doLog(const rcLogCategory category, const char* const message, const std::int32_t length) {
    const Debug::Level level = getLogLevel(category);
    if (message == nullptr || length <= 0 || level > mMaxLogLevel) {
        return;
    }
    Log(level) << "Recast: " << std::string_view(message, static_cast<std::size_t>(length));
}
} // namespace Nav
