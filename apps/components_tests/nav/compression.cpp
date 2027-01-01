#include <array>
#include <cstddef>
#include <cstring>
#include <span>
#include <stdexcept>
#include <tuple>

#include <gtest/gtest.h>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/nav/store/compression.hpp>

namespace {
TEST(MiscCompressionTest, compressShouldAddPrefixWithDataSize) {
    const ByteBuffer data(1234, std::byte{ 1 });
    const ByteBuffer compressed = Nav::compress(data);
    std::size_t size = 0;
    ASSERT_GT(compressed.size(), sizeof(size));
    std::memcpy(&size, compressed.data(), sizeof(size));
    EXPECT_EQ(size, data.size());
}

TEST(MiscCompressionTest, decompressIsInverseToCompress) {
    const ByteBuffer data(1024, std::byte{ 7 });
    const ByteBuffer compressed = Nav::compress(data);
    EXPECT_LT(compressed.size(), data.size());
    EXPECT_EQ(Nav::decompress(compressed), data);
    EXPECT_TRUE(Nav::decompress(Nav::compress({})).empty());
}

TEST(MiscCompressionTest, refusesMissingBlocksAndImpossibleSizes) {
    const std::array<std::byte, sizeof(std::size_t) + 1> block{};
    for (std::size_t length = 0; length <= sizeof(std::size_t); ++length) {
        SCOPED_TRACE(length);
        EXPECT_THROW(std::ignore = Nav::decompress(std::span(block).first(length)), std::runtime_error);
    }
    ByteBuffer bytes = Nav::compress({});
    const std::size_t impossible = (bytes.size() - sizeof(std::size_t)) * 255 + 1;
    std::memcpy(bytes.data(), &impossible, sizeof(impossible));
    EXPECT_THROW(std::ignore = Nav::decompress(bytes), std::runtime_error);
    const std::size_t wrong = 1;
    std::memcpy(bytes.data(), &wrong, sizeof(wrong));
    EXPECT_THROW(std::ignore = Nav::decompress(bytes), std::runtime_error);
}
} // namespace
