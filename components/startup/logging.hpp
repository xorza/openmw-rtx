#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string_view>

#include <components/debug/debuglog.hpp>
#include <components/threads/guarded.hpp>

#include "logcounter.hpp"

namespace Vitals {
class Board;
}

namespace Startup {
// ANSI colors for terminal
enum Color { Reset = 0, DarkGray = 90, Red = 91, Yellow = 93 };

using LogListener = std::function<void(Debug::Level, std::string_view prefix, std::string_view msg)>;
void setLogListener(LogListener);

/// **Every line logged is counted into a board for as long as this stands**, beside what the listener hears. One stands
/// at a time.
class LogCounting {
public:
    explicit LogCounting(Vitals::Board& board);
    ~LogCounting();

    LogCounting(const LogCounting&) = delete;
    LogCounting& operator=(const LogCounting&) = delete;

private:
    LogCounter mCounter;
};

// Can be used to print messages without timestamps
std::ostream& getRawStdout();

std::ostream& getRawStderr();

Threads::Locked<std::ostream&> getLockedRawStderr();

Debug::Level getDebugLevel();

/// Redirects cout and cerr to the log file in `logDir`, and hands the crash catcher that log and `crashes/` in
/// `userData`, where `OPENMW_CRASH_REPORTS` named no folder: the catcher started before any configuration was
/// read, and every program that reads one sends its reports where the configuration says, as its saves and logs.
void setupLogging(const std::filesystem::path& logDir, const std::filesystem::path& userData, std::string_view appName);

std::int32_t wrapApplication(
    std::int32_t (*innerApplication)(std::int32_t argc, char* argv[]),
    std::int32_t argc,
    char* argv[],
    std::string_view appName
);
} // namespace Startup
