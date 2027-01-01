#include <cstddef>
#include <filesystem>
#include <fstream>
#include <ios>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <apps/openmw/mwrender/rtx/content/vfsstamps.hpp>
#include <components/contentstore/key.hpp>
#include <components/contentstore/vfsstamp.hpp>
#include <components/disk/filesystem.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/filesystemarchive.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender {
namespace {
void write(const std::filesystem::path& path, const std::string_view text) {
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
}

/// **A stamp moves with the file and with nothing else**: a loose file asked twice answers one stamp and the
/// time it was written, which a record of it is held against; replaced by a file as long with that time put
/// back, as an extraction restores it, it answers another, where the folder's name and the time alone
/// answered the same and the store its old chain. No file under the name is no stamp.
TEST(RtxVfsStampsTest, aFileReplacedWithItsTimeKeptIsAnotherStamp) {
    Disk::FileSystem disk;
    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath() / "data";
    std::filesystem::create_directories(folder / "textures");
    const std::filesystem::path file = folder / "textures" / "wall.dds";
    write(file, "one");
    VFS::Manager vfs;
    vfs.addArchive(std::make_unique<VFS::FileSystemArchive>(disk, folder, std::vector<std::string>()));
    vfs.buildIndex();
    VfsStamps stamps(vfs);
    constexpr VFS::Path::NormalizedView path("textures/wall.dds");

    const ContentStore::VfsStamp first = stamps.stampOf(path).value();
    EXPECT_NE(first.mKey, ContentStore::Key{});
    EXPECT_EQ(first.mModified, std::filesystem::last_write_time(file));
    EXPECT_EQ(stamps.stampOf(path).value().mKey, first.mKey);

    // Made again while the system's clock gives the change the reading it gave the file before
    // (`PlatformFileStatTest`).
    constexpr std::size_t writesMost = 1'000'000;
    ContentStore::VfsStamp second;
    std::size_t writes = 0;
    do {
        write(file, "two");
        std::filesystem::last_write_time(file, first.mModified);
        second = stamps.stampOf(path).value();
        ++writes;
    } while (second.mKey == first.mKey && writes < writesMost);
    EXPECT_EQ(second.mModified, first.mModified);
    EXPECT_NE(second.mKey, first.mKey);

    EXPECT_FALSE(stamps.stampOf(VFS::Path::NormalizedView("textures/none.dds")).has_value());
}
} // namespace
} // namespace MWRender
