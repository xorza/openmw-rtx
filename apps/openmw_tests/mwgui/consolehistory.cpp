#include <filesystem>
#include <list>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <apps/openmw/mwgui/consolehistory.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>

namespace MWGui {
namespace {
/// **The newest commands are kept and this session's are written behind them**: of three, the two asked for, or none
/// where none is asked for. A file that is not there is an empty history.
TEST(ConsoleHistoryTest, theNewestAreKeptAndThisSessionsFollow) {
    Disk::FileSystem disk;
    const std::filesystem::path file = TestingOpenMW::currentTestDirPath() / "console_history.txt";

    ASSERT_TRUE(disk.writeWhole(file, "first\r\nsecond\nthird\n", Platform::Durability::Whole).isOk());
    {
        const ConsoleHistory history = openConsoleHistory(disk, file, 2);
        EXPECT_EQ(history.mCommands, (std::list<std::string>{ "second", "third" }));
        EXPECT_TRUE(history.mFile.write("fourth\n"));
    }
    EXPECT_EQ(disk.readText(file).value(), "second\nthird\nfourth\n");

    EXPECT_TRUE(openConsoleHistory(disk, file, 0).mCommands.empty());
    EXPECT_EQ(disk.readText(file).value(), "");

    ASSERT_TRUE(disk.remove(file).isOk());
    EXPECT_TRUE(openConsoleHistory(disk, file, 2).mCommands.empty());
}
} // namespace
} // namespace MWGui
