#include <array>
#include <cstddef>
#include <filesystem>
#include <string_view>
#include <system_error>

#include <gtest/gtest.h>

#include <components/common/language/result.hpp>
#include <components/platform/file.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

namespace {
/// **A read the system fails is answered with the system's error, and nothing is thrown**: a folder opens for
/// reading on Linux and reads as `EISDIR`.
TEST(PlatformFileLinuxTest, aPositionedReadTheSystemFailsAnswersItsError) {
    const Platform::File::ScopedHandle folder(Platform::File::open(TestingOpenMW::currentTestDirPath()).value());
    std::array<char, 8> into{};
    const Result<std::size_t, std::error_code> read = Platform::File::readAt(folder, 0, into.data(), into.size());
    ASSERT_FALSE(read.isOk());
    EXPECT_EQ(read.error(), std::errc::is_a_directory);
}

/// **What stands in memory is read without a wait, and the end of a file is the end of it**: a file just written, where
/// its file system says so at all.
TEST(PlatformFileLinuxTest, aReadOfWhatIsInMemoryAnswersWithoutAWait) {
    const std::filesystem::path path = TestingOpenMW::currentTestDirPath() / "ten";
    ASSERT_TRUE(Platform::writeWhole(path, std::string_view("0123456789"), Platform::Durability::Whole).isOk());
    const Platform::File::ScopedHandle file(Platform::File::open(path).value());
    std::array<char, 8> into{};
    const Platform::File::CachedRead read = Platform::File::readCachedAt(file, 4, into.data(), into.size());
    if (!read.mIsTold) {
        GTEST_SKIP() << "a file system that does not say";
    }
    EXPECT_EQ(read.mBytes, 6u);
    EXPECT_EQ(std::string_view(into.data(), 6), "456789");
}
} // namespace
