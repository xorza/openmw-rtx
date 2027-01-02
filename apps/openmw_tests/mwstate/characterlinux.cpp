#include <filesystem>
#include <string>

#include <gtest/gtest.h>

#include <apps/openmw/mwstate/character.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

namespace MWState {
namespace {
/// **A character's folder goes once it is empty, and not before, also where it is a link**: a save whose header would
/// not parse is no slot, and stays within reach.
TEST(CharacterLinuxTest, aFolderThatHoldsSomethingIsKept) {
    Disk::FileSystem disk;
    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
    const std::filesystem::path elsewhere = folder / "elsewhere";
    const std::filesystem::path linked = folder / "linked";
    ASSERT_TRUE(disk.makeFolders(elsewhere).isOk());
    std::filesystem::create_directory_symlink(elsewhere, linked);
    ASSERT_TRUE(disk.writeWhole(elsewhere / "broken.omwsave", "no save", Platform::Durability::Whole).isOk());

    Character character(disk, linked, "Morrowind.esm");
    ASSERT_TRUE(character.begin() == character.end());
    character.cleanup();
    EXPECT_TRUE(disk.exists(linked / "broken.omwsave"));

    ASSERT_TRUE(disk.remove(elsewhere / "broken.omwsave").isOk());
    character.cleanup();
    EXPECT_FALSE(disk.entryAt(linked).mIsLink);
}
} // namespace
} // namespace MWState
