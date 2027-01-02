#include <array>
#include <cstddef>
#include <cstdint>
#include <istream>
#include <memory>
#include <optional>
#include <random>
#include <sstream>
#include <string>
#include <system_error>

#include <gtest/gtest.h>

#include <components/files/istreamptr.hpp>
#include <components/files/windowedstream.hpp>

namespace Files {
namespace {
/// Every byte its place, over a length no window here divides.
std::string makeText() {
    std::string text(1003, '\0');
    for (std::size_t i = 0; i < text.size(); ++i) {
        text[i] = static_cast<char>(i * 7);
    }
    return text;
}

/// Counts how often the stream behind the window is asked.
class CountingBuffer : public std::stringbuf {
public:
    CountingBuffer(const std::string& text, std::size_t& reads)
        : std::stringbuf(text, std::ios::in)
        , mReads(reads) {}

protected:
    std::streamsize xsgetn(char* const to, const std::streamsize size) override {
        ++mReads;
        return std::stringbuf::xsgetn(to, size);
    }

private:
    std::size_t& mReads;
};

class CountingStream : public std::istream {
public:
    CountingStream(const std::string& text, std::size_t& reads)
        : std::istream(nullptr)
        , mBuffer(text, reads) {
        rdbuf(&mBuffer);
    }

private:
    CountingBuffer mBuffer;
};

std::string readString(WindowedStream& stream, const std::size_t size) {
    std::string out(size, '?');
    out.resize(stream.read(out.data(), size));
    return out;
}

/// **Whatever the window, the bytes are the file's**: reads, seeks and looks ahead of any size, ending on, before and
/// past a window's edge and the file's end, against the text itself.
TEST(WindowedStreamTest, theWindowIsNeverSeen) {
    const std::string text = makeText();
    for (const std::size_t window : std::array<std::size_t, 8>{ 1, 2, 16, 100, 1002, 1003, 1004, 4096 }) {
        SCOPED_TRACE(window);
        WindowedStream stream(std::make_unique<std::istringstream>(text), window);
        EXPECT_EQ(stream.getSize(), text.size());
        std::mt19937 random(static_cast<std::uint32_t>(window));
        std::size_t at = 0;
        for (std::int32_t step = 0; step < 4000; ++step) {
            const std::size_t size = random() % (2 * window + 3);
            switch (random() % 4) {
                case 0:
                    at = random() % (text.size() + 50);
                    stream.seek(at);
                    break;
                case 1:
                    ASSERT_EQ(stream.peek(), at < text.size() ? std::optional(text[at]) : std::nullopt);
                    break;
                default: {
                    const std::string expected = at < text.size() ? text.substr(at, size) : std::string();
                    ASSERT_EQ(readString(stream, size), expected);
                    at += expected.size();
                    break;
                }
            }
            ASSERT_EQ(stream.tell(), at);
        }
    }
}

/// No bytes may be read into nowhere, as into an empty vector: a save with no picture of its own asks for that.
TEST(WindowedStreamTest, noBytesAreReadIntoNowhere) {
    WindowedStream stream(std::make_unique<std::istringstream>("ab"), 2);
    EXPECT_EQ(stream.read(nullptr, 0), 0U);
    EXPECT_EQ(stream.peek(), 'a');
    EXPECT_EQ(stream.read(nullptr, 0), 0U);
    EXPECT_EQ(stream.tell(), 0U);
}

/// The stream behind is asked once a window, and not for a seek inside it, back to its first byte or on to its end.
TEST(WindowedStreamTest, theStreamIsAskedOnceAWindow) {
    const std::string text = makeText();
    std::size_t reads = 0;
    WindowedStream stream(std::make_unique<CountingStream>(text, reads), 100);
    EXPECT_EQ(reads, 0u);
    for (std::size_t i = 0; i < 25; ++i) {
        EXPECT_EQ(readString(stream, 4), text.substr(i * 4, 4));
    }
    EXPECT_EQ(reads, 1u);
    stream.seek(0);
    EXPECT_EQ(readString(stream, 100), text.substr(0, 100));
    stream.seek(50);
    stream.seek(100);
    EXPECT_EQ(reads, 1u);
    EXPECT_EQ(readString(stream, 1), text.substr(100, 1));
    EXPECT_EQ(reads, 2u);
    // Past what the window holds by a whole one or more, straight to where it is wanted.
    EXPECT_EQ(readString(stream, 500), text.substr(101, 500));
    EXPECT_EQ(reads, 3u);
}

/// A file of a known size that the system serves no byte of.
class RefusingBuffer : public std::stringbuf {
public:
    RefusingBuffer()
        : std::stringbuf("abcd", std::ios::in) {}

protected:
    std::streamsize xsgetn(char*, std::streamsize) override {
        throw std::system_error(std::make_error_code(std::errc::io_error));
    }
};

/// A read the system refused is the reader's to hear of, and never the file's end.
TEST(WindowedStreamTest, aRefusedReadIsThrown) {
    RefusingBuffer buffer;
    WindowedStream stream(std::make_unique<std::istream>(&buffer), 2);
    EXPECT_EQ(stream.getSize(), 4u);
    EXPECT_THROW(readString(stream, 1), std::system_error);
}
} // namespace
} // namespace Files
