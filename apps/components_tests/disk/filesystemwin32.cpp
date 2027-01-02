#include <filesystem>
#include <format>
#include <vector>

#include <gtest/gtest.h>

#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/process.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

namespace Disk {
namespace {
/// **A junction is a link, as a symbolic link is**: a folder by what it leads to, and told apart from a folder of its
/// own both by its path and in a listing. Its removal leaves what it leads to, asked for itself or for what holds it.
/// One that leads to nothing is a link still.
TEST(DiskFileSystemWin32Test, aJunctionIsALinkToAFolder) {
    FileSystem disk;
    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
    const std::filesystem::path kept = folder / "kept";
    const std::filesystem::path held = folder / "held";
    const std::filesystem::path junction = held / "junction";
    ASSERT_TRUE(disk.makeFolders(kept).isOk());
    ASSERT_TRUE(disk.makeFolders(held).isOk());
    ASSERT_TRUE(disk.writeWhole(kept / "file", "1", Platform::Durability::Whole).isOk());

    const auto join = [&] {
        return Platform::Process::runShell(
                   std::format(
                       "mklink /J \"{}\" \"{}\"", Files::pathToUnicodeString(junction), Files::pathToUnicodeString(kept)
                   )
               )
                   .mExitCode
            == 0u;
    };
    ASSERT_TRUE(join());

    EXPECT_EQ(disk.entryAt(junction).mKind, Entry::Kind::Folder);
    EXPECT_TRUE(disk.entryAt(junction).mIsLink);
    EXPECT_FALSE(disk.entryAt(kept).mIsLink);
    const std::vector<Entry> listed = disk.list(held).value();
    ASSERT_EQ(listed.size(), 1u);
    EXPECT_EQ(listed.front().mKind, Entry::Kind::Folder);
    EXPECT_TRUE(listed.front().mIsLink);

    EXPECT_TRUE(disk.removeSome(junction, 8).mGone);
    EXPECT_TRUE(disk.exists(kept / "file"));

    ASSERT_TRUE(join());
    EXPECT_TRUE(disk.removeTree(held).isOk());
    EXPECT_TRUE(disk.exists(kept / "file"));

    ASSERT_TRUE(disk.makeFolders(held).isOk());
    ASSERT_TRUE(join());
    ASSERT_TRUE(disk.removeTree(kept).isOk());
    EXPECT_EQ(disk.entryAt(junction).mKind, Entry::Kind::None);
    EXPECT_TRUE(disk.entryAt(junction).mIsLink);
    EXPECT_FALSE(disk.entryAt(kept).mIsLink);
}
} // namespace
} // namespace Disk
