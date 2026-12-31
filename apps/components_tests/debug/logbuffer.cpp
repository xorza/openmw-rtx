#include <array>
#include <cstddef>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <components/debug/debuglog.hpp>
#include <components/debug/logbuffer.hpp>

namespace Debug {
namespace {
using Message = std::pair<Level, std::string>;

class Kept : public LogBuffer {
public:
    std::vector<Message> mMessages;

private:
    void write(const Level level, const std::string_view text) override { mMessages.emplace_back(level, text); }
};

/// `count` characters, no two neighbours the same, so one lost or doubled moves the rest.
std::string makeText(const std::size_t count) {
    std::string text;
    for (std::size_t i = 0; i < count; ++i) {
        text += static_cast<char>('a' + i % 26);
    }
    return text;
}

/// **A message comes out whole, however long**: 4,094 and 4,095 characters are what a buffer of 4,096 bytes held beside
/// the level, with and without the line's end.
TEST(LogBufferTest, aMessageIsHandedOnWholeAtItsFlush) {
    for (const std::size_t count : std::array<std::size_t, 5>{ 0, 1, 4'094, 4'095, 10'000 }) {
        SCOPED_TRACE(count);
        const std::string text = makeText(count);
        Kept kept;
        std::ostream stream(&kept);
        stream << static_cast<char>(Warning) << text;
        EXPECT_TRUE(kept.mMessages.empty()) << "before its flush";
        stream << std::endl;
        EXPECT_EQ(kept.mMessages, (std::vector<Message>{ { Warning, text + '\n' } }));
    }
}

TEST(LogBufferTest, theLevelIsReadOnceAMessageAndOnlyFromAByteThatIsOne) {
    Kept kept;
    std::ostream stream(&kept);
    stream << "no level" << std::endl;
    stream << static_cast<char>(Debug) << "a level" << static_cast<char>(Error) << std::endl;
    stream << "none again" << std::flush << std::flush;
    // Six is `All`, which `Log` never writes, and 0xc3 the first byte of a letter in UTF-8.
    stream << '\6' << std::flush << "\xc3\xa9" << std::flush;
    EXPECT_EQ(
        kept.mMessages,
        (std::vector<Message>{ { All, "no level\n" }, { Debug, "a level\1\n" }, { All, "none again" }, { All, "\6" },
            { All, "\xc3\xa9" } })
    );
}

/// A stream nobody flushes is handed on a piece at a time, and the pieces are the message.
TEST(LogBufferTest, aMessagePastTheBoundLosesNothingAndKeepsItsLevel) {
    const std::string text = makeText(LogBuffer::sMessageMost * 2 + 5);
    Kept whole;
    std::ostream(&whole) << static_cast<char>(Info) << text << std::flush;
    Kept pieces;
    std::ostream stream(&pieces);
    stream << static_cast<char>(Info);
    for (const char character : text) {
        stream << character;
    }
    ASSERT_EQ(pieces.mMessages.size(), 2u) << "unflushed, and bounded";
    stream << std::flush << "next" << std::flush;

    const std::vector<Message> expected{ { Info, text.substr(0, LogBuffer::sMessageMost) },
        { Info, text.substr(LogBuffer::sMessageMost, LogBuffer::sMessageMost) },
        { Info, text.substr(LogBuffer::sMessageMost * 2) } };
    // Not `EXPECT_EQ`, which would print the megabytes.
    EXPECT_TRUE(whole.mMessages == expected);
    ASSERT_EQ(pieces.mMessages.size(), 4u);
    EXPECT_EQ(pieces.mMessages.back(), Message(All, "next"));
    pieces.mMessages.pop_back();
    EXPECT_TRUE(pieces.mMessages == expected);
}
} // namespace
} // namespace Debug
