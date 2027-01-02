#pragma once

#include <string_view>

namespace Common {
/// What a report calls a lock: one name for all the locks of a kind. Made of a literal alone, and kept as its address,
/// so a name costs a lock one pointer and no work.
class LockName {
public:
    // Implicit, so a lock is named as `mMutex{ "buffer pool" }`.
    // NOLINTNEXTLINE(google-explicit-constructor)
    consteval LockName(const char* const text)
        : mText(text) {}

    constexpr std::string_view getText() const { return mText; }

private:
    const char* mText;
};
} // namespace Common

using Common::LockName;
