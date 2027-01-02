#include <array>

#include <gtest/gtest.h>

#include <components/common/vitals/label.hpp>

namespace Common {
namespace {
/// The same text at another address, as two files may each name one lock.
constexpr std::array<char, 5> sApart{ 't', 'i', 'l', 'e', '\0' };

TEST(LabelTest, aLabelIsItsTextAndNotItsAddress) {
    constexpr Label tile("tile");
    constexpr Label apart(sApart.data());

    EXPECT_EQ(tile.getText(), "tile");
    EXPECT_NE(tile.getText().data(), apart.getText().data());
    EXPECT_EQ(tile, apart);
    EXPECT_NE(tile, Label("tiles"));
    EXPECT_NE(tile, Label(""));
}
} // namespace
} // namespace Common
