#pragma once

#include <string_view>

namespace Common {
/// What a report calls a thing, a lock or a thread: one name for all of a kind, equal to another of the same text. Made
/// of a literal alone, and kept as its address, so a name costs its holder one pointer and no work.
class Label {
public:
    // Implicit, so a lock is named as `mMutex{ "buffer pool" }`.
    // NOLINTNEXTLINE(google-explicit-constructor)
    consteval Label(const char* const text)
        : mText(text) {}

    constexpr std::string_view getText() const { return mText; }

    /// By the text: two files may name one thing, and nothing merges their literals.
    friend constexpr bool operator==(const Label left, const Label right) { return left.getText() == right.getText(); }

private:
    const char* mText;
};
} // namespace Common
