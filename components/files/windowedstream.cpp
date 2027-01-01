#include "windowedstream.hpp"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <ios>
#include <istream>
#include <utility>

namespace Files {
WindowedStream::WindowedStream(IStreamPtr stream, const std::size_t windowSize)
    : mStream(std::move(stream))
    , mWindowSize(windowSize)
    , mWindow(std::make_unique_for_overwrite<char[]>(windowSize)) {
    assert(windowSize > 0);
    // A read the system refused is thrown to the reader, which would else take it for the end.
    mStream->exceptions(std::ios::badbit);
    mStream->seekg(0, std::ios::end);
    mSize = static_cast<std::size_t>(mStream->tellg());
}

void WindowedStream::seek(const std::size_t position) {
    if (position >= mWindowStart && position - mWindowStart <= mHeld) {
        mAt = position - mWindowStart;
        return;
    }
    mWindowStart = position;
    mHeld = 0;
    mAt = 0;
}

std::optional<char> WindowedStream::peek() {
    if (mAt == mHeld) {
        moveWindow();
    }
    if (mAt == mHeld) {
        return std::nullopt;
    }
    return mWindow[mAt];
}

std::size_t WindowedStream::readPastWindow(char* const to, const std::size_t size) {
    std::size_t done = mHeld - mAt;
    std::memcpy(to, mWindow.get() + mAt, done);
    mAt = mHeld;
    if (size - done >= mWindowSize) {
        const std::size_t direct = readAt(tell(), to + done, size - done);
        seek(tell() + direct);
        return done + direct;
    }
    moveWindow();
    const std::size_t rest = std::min(size - done, mHeld);
    std::memcpy(to + done, mWindow.get(), rest);
    mAt = rest;
    return done + rest;
}

void WindowedStream::moveWindow() {
    mWindowStart = tell();
    mAt = 0;
    mHeld = readAt(mWindowStart, mWindow.get(), mWindowSize);
}

std::size_t WindowedStream::readAt(const std::size_t position, char* const to, const std::size_t size) {
    if (position >= mSize) {
        return 0;
    }
    // A read that met the end left the stream failed, and one that failed neither seeks nor reads.
    mStream->clear();
    mStream->seekg(static_cast<std::streamoff>(position));
    mStream->read(to, static_cast<std::streamsize>(std::min(size, mSize - position)));
    return static_cast<std::size_t>(mStream->gcount());
}
} // namespace Files
