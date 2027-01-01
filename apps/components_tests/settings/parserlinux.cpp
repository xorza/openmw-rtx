#include <filesystem>
#include <system_error>

#include <gtest/gtest.h>

#include <components/disk/filesystem.hpp>
#include <components/settings/parser.hpp>
#include <components/testing/util.hpp>

namespace Settings {
namespace {
/// **Settings that stand and cannot be read are neither taken for none nor written over.** A link that leads to itself
/// is a file nobody can open, the superuser included.
TEST(SettingsFileParserLinksTest, aFileThatCannotBeReadIsRefusedAndKept) {
    const std::filesystem::path file = TestingOpenMW::currentTestDirPath() / "settings.cfg";
    std::filesystem::remove(file);
    std::filesystem::create_symlink(file, file);

    Disk::FileSystem disk;
    SettingsFileParser parser;
    CategorySettingValueMap settings;
    EXPECT_THROW(parser.loadSettingsFile(disk, file, settings), std::system_error);

    settings[CategorySetting("Section", "key")] = "value";
    parser.saveSettingsFile(disk, file, settings);
    EXPECT_TRUE(std::filesystem::is_symlink(file)) << "the file was written over";
}
} // namespace
} // namespace Settings
