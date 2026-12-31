#include "logbuffer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace Debug {
namespace {
/// Whether a message's first byte says its level: `Log` writes one below `All`, which no text begins with.
bool isLevel(const char byte) {
    const auto value = static_cast<std::uint8_t>(byte);
    return value >= Error && value < All;
}
} // namespace

std::streamsize LogBuffer::xsputn(const char* from, const std::streamsize count) {
    std::string_view left(from, static_cast<std::size_t>(count));
    if (!mBegan && !left.empty()) {
        mBegan = true;
        if (isLevel(left.front())) {
            mLevel = static_cast<Level>(left.front());
            left.remove_prefix(1);
        }
    }
    while (!left.empty()) {
        const std::string_view taken = left.substr(0, std::min(left.size(), sMessageMost - mText.size()));
        mText += taken;
        left.remove_prefix(taken.size());
        if (mText.size() == sMessageMost) {
            handOn();
        }
    }
    return count;
}

LogBuffer::int_type LogBuffer::overflow(const int_type character) {
    if (!traits_type::eq_int_type(character, traits_type::eof())) {
        const char byte = traits_type::to_char_type(character);
        xsputn(&byte, 1);
    }
    return traits_type::not_eof(character);
}

std::int32_t LogBuffer::sync() {
    handOn();
    mLevel = All;
    mBegan = false;
    return 0;
}

void LogBuffer::handOn() {
    if (!mText.empty()) {
        write(mLevel, mText);
        mText.clear();
    }
}
} // namespace Debug
