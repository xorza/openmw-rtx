#include <cstdint>
#include <filesystem>

#include <gtest/gtest.h>

#include <components/common/text/conversion.hpp>
#include <components/disk/filesystem.hpp>
#include <components/settings/parser.hpp>
#include <components/settings/values.hpp>
#include <components/startup/logging.hpp>
#include <components/testing/util.hpp>

// An exception here ends the process, which is what this function means.
// NOLINTNEXTLINE(bugprone-exception-escape)
int main(std::int32_t argc, char* argv[]) {
    Disk::FileSystem disk;
    Log::sMinDebugLevel = Startup::getDebugLevel();

    const std::filesystem::path settingsDefaultPath = std::filesystem::path{ OPENMW_PROJECT_SOURCE_DIR } / "files"
        / Common::stringToU8String("settings-default.cfg");

    Settings::SettingsFileParser parser;
    parser.loadSettingsFile(disk, settingsDefaultPath, Settings::Manager::mDefaultSettings);

    Settings::StaticValues::initDefaults();

    Settings::Manager::mUserSettings = Settings::Manager::mDefaultSettings;

    Settings::StaticValues::init();

    testing::InitGoogleTest(&argc, argv);

    const std::int32_t result = RUN_ALL_TESTS();
    if (result == 0) {
        std::filesystem::remove_all(TestingOpenMW::outputDir());
    }
    return result;
}
