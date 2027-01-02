#include <cstddef>
#include <filesystem>

#include <gtest/gtest.h>

#include <apps/openmw/mwgui/consolehistory.hpp>
#include <components/disk/filesystem.hpp>
#include <components/testing/util.hpp>

namespace MWGui {
namespace {
/// **A history that stands and cannot be read is not written over.** A link that leads to itself is a file nobody can
/// open, the superuser included.
TEST(ConsoleHistoryLinuxTest, aFileThatCannotBeReadIsKept) {
    const std::filesystem::path file = TestingOpenMW::currentTestDirPath() / "console_history.txt";
    std::filesystem::remove(file);
    std::filesystem::create_symlink(file, file);

    Disk::FileSystem disk;
    for (const std::size_t most : { 2u, 0u }) {
        EXPECT_TRUE(openConsoleHistory(disk, file, most).mCommands.empty());
        EXPECT_TRUE(std::filesystem::is_symlink(file)) << "the file was written over, " << most << " asked for";
    }
}
} // namespace
} // namespace MWGui
