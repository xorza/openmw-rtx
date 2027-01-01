#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/filemap.hpp>
#include <components/vfs/filesystemarchive.hpp>

namespace VFS {
namespace {
/// **A folder is read through each link to it, and a link back to a folder it stands in is refused by its name**,
/// which would else be walked without an end.
TEST(VFSFileSystemArchiveLinksTest, aLinkIsWalkedAndALoopIsRefused) {
    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
    std::filesystem::create_directories(folder / "data" / "meshes");
    std::filesystem::create_directories(folder / "elsewhere");
    std::ofstream(folder / "elsewhere" / "chair.nif") << "chair";
    std::filesystem::create_directory_symlink(folder / "elsewhere", folder / "data" / "first");
    std::filesystem::create_directory_symlink(folder / "elsewhere", folder / "data" / "meshes" / "second");

    Disk::FileSystem disk;
    FileMap files;
    FileSystemArchive archive(disk, folder / "data", {});
    archive.listResources(files);
    std::vector<std::string> names;
    for (const auto& [path, file] : files) {
        names.emplace_back(path.value());
    }
    EXPECT_EQ(names, (std::vector<std::string>{ "first/chair.nif", "meshes/second/chair.nif" }));

    std::filesystem::create_directory_symlink(folder / "data", folder / "data" / "meshes" / "back");
    try {
        const FileSystemArchive looped(disk, folder / "data", {});
        ADD_FAILURE() << "a folder that holds itself was read";
    } catch (const std::runtime_error& refused) {
        const std::string named = Files::pathToUnicodeString(folder / "data" / "meshes" / "back");
        EXPECT_EQ(std::string(refused.what()), "\"" + named + "\" links back to a folder it stands in");
    }
    EXPECT_NO_THROW(FileSystemArchive(disk, folder / "data", { "back/" })) << "an ignored link is not followed";
}
} // namespace
} // namespace VFS
