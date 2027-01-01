#pragma once

#include <cstdint>
#include <filesystem>
#include <iostream>
#include <mutex>

#include <components/common/locking/mutex.hpp>

namespace Debug {
enum Level : std::uint32_t {
    Error = 1,
    Warning = 2,
    Info = 3,
    Verbose = 4,
    Debug = 5,
    All = 6,
};

/// The lock a `Log` line holds while it is written, for what a logging thread reads under it.
[[nodiscard]] std::unique_lock<Mutex> lockLog();
} // namespace Debug

class Log {
public:
    static Debug::Level sMinDebugLevel;
    static bool sWriteLevel;

    explicit Log(Debug::Level level);
    ~Log();
    Log(const Log&) = delete;
    Log& operator=(const Log&) = delete;

    template <typename T>
    Log& operator<<(const T& rhs) {
        if (mShouldLog) {
            std::cout << rhs;
        }

        return *this;
    }

    Log& operator<<(const std::filesystem::path& rhs);

    Log& operator<<(const std::u8string& rhs);

    Log& operator<<(std::u8string_view rhs);

    Log& operator<<(const char8_t* rhs);

private:
    const bool mShouldLog;
};
