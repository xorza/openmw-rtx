#include <cstddef>
#include <string_view>

#include <gtest/gtest.h>

#include <components/common/text/cut.hpp>

namespace Common {
namespace {
TEST(CutTextTest, aCutNeverLeavesPartOfACharacter) {
    EXPECT_EQ(cutText("abc", 3), "abc");
    EXPECT_EQ(cutText("abc", 2), "ab");
    EXPECT_EQ(cutText("abc", 0), "");
    EXPECT_EQ(cutText("", 4), "");

    // Of two, three and four bytes, each cut at every place inside it.
    for (const std::string_view wide : { "a\xC3\xA9", "a\xE2\x82\xAC", "a\xF0\x9F\x98\x80" }) {
        EXPECT_EQ(cutText(wide, wide.size()), wide);
        for (std::size_t most = 1; most < wide.size(); ++most) {
            EXPECT_EQ(cutText(wide, most), "a") << most;
        }
    }

    // A half that was handed over goes too.
    EXPECT_EQ(cutText("a\xE2\x82", 8), "a");
}
} // namespace
} // namespace Common
