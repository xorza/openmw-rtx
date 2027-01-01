#pragma once

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>

#include "istreamptr.hpp"

namespace Files {
/// A stream read through a window of its bytes: a read inside it is a copy, and a seek inside it is free.
///
/// Neither a read nor a seek past the end fails. There is nothing there to read.
class WindowedStream {
public:
    static constexpr std::size_t sWindowSize = std::size_t{ 64 } * 1024;

    explicit WindowedStream(IStreamPtr stream, std::size_t windowSize = sWindowSize);

    std::size_t getSize() const { return mSize; }

    std::size_t tell() const { return mWindowStart + mAt; }

    void seek(std::size_t position);

    /// Answers how many of the `size` bytes there were.
    std::size_t read(void* const to, const std::size_t size) {
        if (size <= mHeld - mAt) {
            // Not `memcpy`, which may be given no null even for no bytes, as an empty vector has for its data.
            std::copy_n(mWindow.get() + mAt, size, static_cast<char*>(to));
            mAt += size;
            return size;
        }
        return readPastWindow(static_cast<char*>(to), size);
    }

    /// The next byte, left to be read.
    std::optional<char> peek();

private:
    std::size_t readPastWindow(char* to, std::size_t size);
    void moveWindow();
    std::size_t readAt(std::size_t position, char* to, std::size_t size);

    IStreamPtr mStream;
    std::size_t mSize = 0;
    std::size_t mWindowSize;
    std::unique_ptr<char[]> mWindow;
    std::size_t mWindowStart = 0; // where in the stream the window begins
    std::size_t mHeld = 0; // the window's bytes that are read
    std::size_t mAt = 0; // the next of them, at most `mHeld`
};
} // namespace Files
