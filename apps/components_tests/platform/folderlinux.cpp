#include <filesystem>
#include <fstream>

#include <gtest/gtest.h>

#include <components/platform/folder.hpp>
#include <components/testing/util.hpp>

namespace
{
    /// **A link is removed and never followed**: a folder holding a link to a folder outside it and a link to a
    /// file outside it goes in three removals, the two links and itself, and what they pointed at stands whole.
    TEST(PlatformFolderLinuxTest, aLinkIsRemovedAndNeverFollowed)
    {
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
    }
}
