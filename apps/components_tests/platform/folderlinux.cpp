#include <filesystem>
#include <fstream>

#include <gtest/gtest.h>

#include <components/platform/folder.hpp>
#include <components/testing/util.hpp>

namespace {
/// **A link is removed and never followed**: a folder holding a link to a folder outside it and a link to a
/// file outside it goes in three removals, the two links and itself, and what they pointed at stands whole. So does
/// what the asked folder leads to where it is a link itself.
TEST(PlatformFolderLinuxTest, aLinkIsRemovedAndNeverFollowed) {
    const std::filesystem::path outside = TestingOpenMW::currentTestDirPath() / "outside";
    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "tree";
    std::filesystem::create_directories(outside);
    std::filesystem::create_directories(folder);
    std::ofstream(outside / "kept") << "1";
    std::filesystem::create_directory_symlink(outside, folder / "to-folder");
    std::filesystem::create_symlink(outside / "kept", folder / "to-file");

    const Platform::RemovedSome removed = Platform::removeSome(folder, 8);
    EXPECT_EQ(removed.mFiles, 2u);
    EXPECT_EQ(removed.mFolders, 1u);
    EXPECT_TRUE(removed.mGone);
    EXPECT_TRUE(std::filesystem::exists(outside / "kept"));

    const std::filesystem::path link = TestingOpenMW::currentTestDirPath() / "link";
    std::filesystem::create_directory_symlink(outside, link);
    const Platform::RemovedSome itself = Platform::removeSome(link, 8);
    EXPECT_EQ(itself.mFiles, 1u);
    EXPECT_EQ(itself.mFolders, 0u);
    EXPECT_TRUE(itself.mGone);
    EXPECT_FALSE(std::filesystem::is_symlink(link));
    EXPECT_TRUE(std::filesystem::exists(outside / "kept"));
}
} // namespace
