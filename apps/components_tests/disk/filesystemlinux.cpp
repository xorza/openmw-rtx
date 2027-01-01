#include <filesystem>

#include <gtest/gtest.h>

#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

namespace Disk {
namespace {
/// **A link is what it leads to, and says that it is one**: to a file, to a folder, and to nothing, which a listing
/// still holds. A tree's removal takes the link and leaves what it leads to.
TEST(DiskFileSystemLinuxTest, aLinkIsWhatItLeadsToAndSaysThatItIsOne) {
    FileSystem disk;
    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
    ASSERT_TRUE(disk.makeFolders(folder / "kept").isOk());
    ASSERT_TRUE(disk.makeFolders(folder / "links").isOk());
    ASSERT_TRUE(disk.writeWhole(folder / "kept/file", "1", Platform::Durability::Whole).isOk());
    std::filesystem::create_symlink(folder / "kept/file", folder / "links/file");
    std::filesystem::create_symlink(folder / "kept", folder / "links/folder");
    std::filesystem::create_symlink(folder / "none", folder / "links/nothing");

    struct Row {
        const char* mName;
        Entry::Kind mKind;
    };

    for (const Row& row : { Row{ "file", Entry::Kind::File }, Row{ "folder", Entry::Kind::Folder },
             Row{ "nothing", Entry::Kind::None } }) {
        const Entry entry = disk.entryAt(folder / "links" / row.mName);
        EXPECT_EQ(entry.mKind, row.mKind) << row.mName;
        EXPECT_TRUE(entry.mIsLink) << row.mName;
    }
    EXPECT_EQ(disk.list(folder / "links").value().size(), 3u);

    EXPECT_TRUE(disk.removeTree(folder / "links").isOk());
    EXPECT_TRUE(disk.exists(folder / "kept/file"));
}
} // namespace
} // namespace Disk
