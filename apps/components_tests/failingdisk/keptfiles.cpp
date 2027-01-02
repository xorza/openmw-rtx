#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include <gtest/gtest.h>

#include <components/disk/filesystem.hpp>
#include <components/lua/luastate.hpp>
#include <components/lua/storage.hpp>
#include <components/platform/wholefile.hpp>
#include <components/settings/parser.hpp>
#include <components/vitals/board.hpp>

#include "sweep.hpp"

namespace FailingDisk {
namespace {
using Values = std::map<std::pair<std::string, std::string>, std::string>;

Values settingsOf(const std::filesystem::path& path) {
    Disk::FileSystem disk;
    Settings::CategorySettingValueMap values;
    Settings::SettingsFileParser parser;
    parser.loadSettingsFile(disk, path, values);
    Values read;
    for (const auto& [name, value] : values) {
        read.emplace(name, value);
    }
    return read;
}

/// **The player's settings are the old ones or the new ones, whatever call of a save fails**, and a save that failed
/// says so in the log. So is a save of a file that could not be read first.
TEST(FailingDiskSettingsTest, aFailedSaveLeavesTheOldSettings) {
    const Values old{ { { "Video", "width" }, "800" }, { { "Video", "height" }, "600" } };
    Values changed = old;
    changed[{ "Video", "width" }] = "1920";

    const std::uint64_t calls = sweep(
        Work{ .mBefore =
                  [](const std::filesystem::path& folder) {
                      Disk::FileSystem disk;
                      ASSERT_TRUE(disk
                              .writeWhole(
                                  folder / "settings.cfg", "# kept\n[Video]\nwidth = 800\nheight = 600\n",
                                  Platform::Durability::Whole
                              )
                              .isOk());
                  },
            .mDo =
                [&](const std::filesystem::path& folder) {
                    Disk::FileSystem disk;
                    Settings::CategorySettingValueMap values;
                    for (const auto& [name, value] : changed) {
                        values.emplace(name, value);
                    }
                    Settings::SettingsFileParser parser;
                    parser.saveSettingsFile(disk, folder / "settings.cfg", values);
                },
            .mAfter =
                [&](const std::filesystem::path& folder, const bool failed, const std::string& reported) {
                    const Values now = settingsOf(folder / "settings.cfg");
                    EXPECT_TRUE(now == changed || (failed && now == old));
                    EXPECT_EQ(reported.find("settings file") != std::string::npos && failed, failed) << reported;
                    if (failed) {
                        EXPECT_TRUE(
                            reported.find("Failed") != std::string::npos
                            || reported.find("could not") != std::string::npos
                        ) << reported;
                    }
                } }
    );
    EXPECT_GT(calls, 7u) << "the old file is read before the new one is written";
}

struct LuaStorageTest : testing::Test {
    Vitals::Board mBoard{ std::span<std::byte>() };
    LuaUtil::LuaState mLua{ mBoard, nullptr, nullptr };

    LuaStorageTest() {
        mLua.protectedCall([](LuaUtil::LuaView& view) { LuaUtil::LuaStorage::initLuaBindings(view); });
    }

    /// Reads what is kept and answers it, nought for nothing; and writes it again with `value` where one is named, as a
    /// session does.
    std::int32_t play(const std::filesystem::path& path, const std::optional<std::int32_t> value) {
        std::int32_t kept = 0;
        mLua.protectedCall([&](LuaUtil::LuaView& view) {
            Disk::FileSystem disk;
            LuaUtil::LuaStorage storage;
            storage.setActive(true);
            storage.load(disk, view.sol(), path);
            view.sol()["section"] = storage.getMutableSection(view.sol(), "test");
            kept = view.sol().safe_script("return section:get('x') or 0").get<std::int32_t>();
            if (value.has_value()) {
                view.sol().safe_script("section:set('x', " + std::to_string(*value) + ")");
                storage.save(disk, view.sol(), path);
            }
        });
        return kept;
    }
};

/// **What scripts keep is the old or the new, whatever call of a session fails**, its read among them: one that could
/// not be read is not written over.
TEST_F(LuaStorageTest, aFailedSessionLeavesWhatWasKept) {
    sweep(
        Work{ .mBefore = [&](const std::filesystem::path& folder) { play(folder / "storage.bin", 5); },
            .mDo = [&](const std::filesystem::path& folder) { play(folder / "storage.bin", 7); },
            .mAfter =
                [&](const std::filesystem::path& folder, const bool failed, const std::string& reported) {
                    const std::int32_t kept = play(folder / "storage.bin", std::nullopt);
                    EXPECT_TRUE(kept == 7 || (failed && kept == 5)) << kept;
                    const bool isRefused = reported.find("Failed to save") != std::string::npos
                        || reported.find("Cannot read") != std::string::npos;
                    EXPECT_EQ(isRefused, kept == 5) << reported;
                    EXPECT_EQ(reported.find("could not confirm") != std::string::npos, failed && kept == 7) << reported;
                } }
    );
}
} // namespace
} // namespace FailingDisk
