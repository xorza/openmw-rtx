#include "debuglog.hpp"

#include <mutex>

#include <components/common/locking/mutex.hpp>
#include <components/common/text/conversion.hpp>

namespace {
Mutex sLock{ "log" };
}

std::unique_lock<Mutex> Debug::lockLog() {
    return std::unique_lock(sLock);
}

Debug::Level Log::sMinDebugLevel = Debug::All;
bool Log::sWriteLevel = false;

Log::Log(Debug::Level level)
    : mShouldLog(level <= sMinDebugLevel) {
    // No need to hold the lock if there will be no logging anyway
    if (!mShouldLog) {
        return;
    }

    // Locks a global lock while the object is alive
    sLock.lock();

    if (!sWriteLevel) {
        return;
    }

    std::cout << static_cast<char>(level);
}

Log::~Log() {
    if (!mShouldLog) {
        return;
    }

    std::cout << std::endl;
    sLock.unlock();
}

Log& Log::operator<<(const std::filesystem::path& rhs) {
    if (mShouldLog) {
        std::cout << Common::u8StringToString(rhs.u8string());
    }

    return *this;
}

Log& Log::operator<<(const std::u8string& rhs) {
    if (mShouldLog) {
        std::cout << Common::u8StringToString(rhs);
    }

    return *this;
}

Log& Log::operator<<(const std::u8string_view rhs) {
    if (mShouldLog) {
        std::cout << Common::u8StringToString(rhs);
    }

    return *this;
}

Log& Log::operator<<(const char8_t* rhs) {
    if (mShouldLog) {
        std::cout << Common::u8StringToString(rhs);
    }

    return *this;
}
