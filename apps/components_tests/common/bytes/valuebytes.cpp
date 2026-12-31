#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/common/bytes/valuebytes.hpp>

namespace Common {
namespace {
std::vector<std::byte> bytesOf(const std::vector<std::uint8_t>& values) {
    std::vector<std::byte> bytes;
    Common::putValues(bytes, std::span<const std::uint8_t>(values));
    return bytes;
}

/// A number, values with no count, and a run behind its count, little-endian, into either kind of buffer.
TEST(ValueBytesTest, valuesAreLaidLittleEndianOneAfterAnother) {
    const std::array<std::uint16_t, 2> pair{ 0x0102, 0x0304 };
    const auto lay = [&](auto& into) {
        Common::putValue(into, std::uint32_t{ 0x01020304 });
        Common::putValue(into, 1.0f);
        Common::putValues(into, std::span<const std::uint16_t>(pair));
        Common::putRun(into, std::span<const std::uint16_t>(pair));
        Common::putRun(into, std::span<const std::uint16_t>());
    };
    const std::vector<std::byte> expected = bytesOf(
        { 4, 3, 2, 1, // the number
            0, 0, 0x80, 0x3f, // 1.0f is 0x3f800000
            2, 1, 4, 3, // the values
            2, 0, 0, 0, 2, 1, 4, 3, // the run
            0, 0, 0, 0 }
    ); // the empty run
    std::vector<std::byte> plain;
    lay(plain);
    EXPECT_EQ(plain, expected);
    ByteBuffer buffer;
    lay(buffer);
    EXPECT_EQ(std::vector<std::byte>(buffer.begin(), buffer.end()), expected);
}

TEST(ValueBytesTest, whatWasPutIsTakenBackInOrder) {
    const std::vector<std::byte> bytes = bytesOf({ 7, 0, 0, 0, 1, 0, 2, 0, 1, 0, 0, 0, 3, 0, 0, 0, 0, 0, 9, 8 });
    std::span<const std::byte> from = bytes;
    std::uint32_t number = 0;
    ASSERT_TRUE(Common::takeValue(from, number));
    EXPECT_EQ(number, 7u);
    std::vector<std::uint16_t> values;
    ASSERT_TRUE(Common::takeValues(from, 2, values));
    EXPECT_EQ(values, (std::vector<std::uint16_t>{ 1, 2 }));
    ASSERT_TRUE(Common::takeRun(from, values));
    EXPECT_EQ(values, (std::vector<std::uint16_t>{ 3 }));
    ASSERT_TRUE(Common::takeRun(from, values));
    EXPECT_TRUE(values.empty());
    std::span<const std::byte> rest;
    ASSERT_TRUE(Common::takeBytes(from, 2, rest));
    EXPECT_EQ(rest.data(), bytes.data() + 18);
    EXPECT_EQ(rest.size(), 2u);
    EXPECT_TRUE(from.empty());
    EXPECT_TRUE(Common::takeBytes(from, 0, rest));
    EXPECT_TRUE(Common::takeValues(from, 0, values));
}

/// **What is not there whole is refused and nothing is taken**, a count whose bytes would wrap 64 bits among them.
TEST(ValueBytesTest, whatIsNotThereWholeLeavesTheBytesAsTheyWere) {
    // A run of two that holds one and a half.
    const std::vector<std::byte> bytes = bytesOf({ 2, 0, 0, 0, 1, 0, 2 });
    std::span<const std::byte> from = bytes;
    std::vector<std::uint16_t> values{ 5 };
    EXPECT_FALSE(Common::takeRun(from, values));
    std::uint64_t number = 5;
    EXPECT_FALSE(Common::takeValue(from, number)) << "seven bytes of eight";
    EXPECT_FALSE(Common::takeValues(from, 4, values)) << "seven bytes of eight";
    EXPECT_FALSE(Common::takeValues(from, (std::uint64_t{ 1 } << 63) + 1, values)) << "twice this is 2";
    std::span<const std::byte> taken;
    EXPECT_FALSE(Common::takeBytes(from, 8, taken));
    EXPECT_EQ(from.data(), bytes.data());
    EXPECT_EQ(from.size(), 7u);
    EXPECT_EQ(number, 5u);
    EXPECT_EQ(values, std::vector<std::uint16_t>{ 5 });
    EXPECT_TRUE(taken.empty());

    std::span<const std::byte> cut = std::span<const std::byte>(bytes).first(3);
    EXPECT_FALSE(Common::takeRun(cut, values)) << "no whole count";
    EXPECT_EQ(cut.size(), 3u);
}
} // namespace
} // namespace Common
