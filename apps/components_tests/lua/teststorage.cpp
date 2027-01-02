#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <span>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <components/disk/filesystem.hpp>
#include <components/lua/asyncpackage.hpp>
#include <components/lua/storage.hpp>
#include <components/platform/wholefile.hpp>
#include <components/testing/util.hpp>
#include <components/vitals/board.hpp>

namespace {
using namespace testing;

template <typename T>
T get(sol::state_view& lua, const std::string& luaCode) {
    return lua.safe_script("return " + luaCode).get<T>();
}

TEST(LuaUtilStorageTest, Subscribe) {
    // Note: LuaUtil::Callback can be used only if Lua is initialized via LuaUtil::LuaState
    Vitals::Board board{ std::span<std::byte>() };
    LuaUtil::LuaState luaState{ board, nullptr, nullptr };
    luaState.protectedCall([](LuaUtil::LuaView& view) {
        sol::state_view& lua = view.sol();
        LuaUtil::LuaStorage::initLuaBindings(view);
        LuaUtil::LuaStorage storage;
        storage.setActive(true);

        sol::table callbackHiddenData(lua, sol::create);
        callbackHiddenData[LuaUtil::ScriptsContainer::sScriptIdKey] = LuaUtil::ScriptId{};
        LuaUtil::
            getAsyncPackageInitializer(lua.lua_state(), []() { return 0.0; }, []() { return 0.0; })(callbackHiddenData);
        lua["async"]
            = LuaUtil::AsyncPackageId{ .mContainer = nullptr, .mScriptId = 0, .mHiddenData = callbackHiddenData };

        lua["mutable"] = storage.getMutableSection(lua, "test");
        lua["ro"] = storage.getReadOnlySection(lua, "test");

        lua.safe_script(R"(
                callbackCalls = {}
                ro:subscribe(async:callback(function(section, key)
                    table.insert(callbackCalls, section .. '_' .. (key or '*'))
                end))
            )");

        lua.safe_script("mutable:set('x', 5)");
        EXPECT_EQ(get<std::int32_t>(lua, "mutable:get('x')"), 5);
        EXPECT_EQ(get<std::int32_t>(lua, "ro:get('x')"), 5);

        EXPECT_THROW(lua.safe_script("ro:set('y', 3)"), std::exception);

        lua.safe_script("t1 = mutable:asTable()");
        lua.safe_script("t2 = ro:asTable()");
        EXPECT_EQ(get<std::int32_t>(lua, "t1.x"), 5);
        EXPECT_EQ(get<std::int32_t>(lua, "t2.x"), 5);

        lua.safe_script("mutable:reset()");
        EXPECT_TRUE(get<bool>(lua, "ro:get('x') == nil"));

        lua.safe_script("mutable:reset({x=4, y=7})");
        EXPECT_EQ(get<std::int32_t>(lua, "ro:get('x')"), 4);
        EXPECT_EQ(get<std::int32_t>(lua, "ro:get('y')"), 7);

        EXPECT_THAT(get<std::string>(lua, "table.concat(callbackCalls, ', ')"), "test_x, test_*, test_*");
    });
}

TEST(LuaUtilStorageTest, Table) {
    Vitals::Board board{ std::span<std::byte>() };
    LuaUtil::LuaState luaState{ board, nullptr, nullptr };
    luaState.protectedCall([](LuaUtil::LuaView& view) {
        LuaUtil::LuaStorage::initLuaBindings(view);
        LuaUtil::LuaStorage storage;
        auto& lua = view.sol();
        storage.setActive(true);
        lua["mutable"] = storage.getMutableSection(lua, "test");
        lua["ro"] = storage.getReadOnlySection(lua, "test");

        lua.safe_script("mutable:set('x', { y = 'abc', z = 7 })");
        EXPECT_EQ(get<std::int32_t>(lua, "mutable:get('x').z"), 7);
        EXPECT_THROW(lua.safe_script("mutable:get('x').z = 3"), std::exception);
        EXPECT_NO_THROW(lua.safe_script("mutable:getCopy('x').z = 3"));
        EXPECT_EQ(get<std::int32_t>(lua, "mutable:get('x').z"), 7);
        EXPECT_EQ(get<std::int32_t>(lua, "ro:get('x').z"), 7);
        EXPECT_EQ(get<std::string>(lua, "ro:get('x').y"), "abc");
    });
}

TEST(LuaUtilStorageTest, Saving) {
    Vitals::Board board{ std::span<std::byte>() };
    LuaUtil::LuaState luaState{ board, nullptr, nullptr };
    luaState.protectedCall([](LuaUtil::LuaView& view) {
        LuaUtil::LuaStorage::initLuaBindings(view);
        LuaUtil::LuaStorage storage;
        auto& lua = view.sol();
        storage.setActive(true);

        lua["permanent"] = storage.getMutableSection(lua, "permanent");
        lua["temporary"] = storage.getMutableSection(lua, "temporary");
        lua.safe_script("temporary:removeOnExit()");
        lua.safe_script("permanent:set('x', 1)");
        lua.safe_script("temporary:set('y', 2)");

        Disk::FileSystem disk;
        const auto tmpFile = TestingOpenMW::outputFilePath("test_storage.bin");
        storage.save(disk, lua, tmpFile);
        EXPECT_EQ(get<std::int32_t>(lua, "permanent:get('x')"), 1);
        EXPECT_EQ(get<std::int32_t>(lua, "temporary:get('y')"), 2);

        storage.clearTemporaryAndRemoveCallbacks();
        lua["permanent"] = storage.getMutableSection(lua, "permanent");
        lua["temporary"] = storage.getMutableSection(lua, "temporary");
        EXPECT_EQ(get<std::int32_t>(lua, "permanent:get('x')"), 1);
        EXPECT_TRUE(get<bool>(lua, "temporary:get('y') == nil"));

        lua.safe_script("permanent:set('x', 3)");
        lua.safe_script("permanent:set('z', 4)");

        LuaUtil::LuaStorage storage2;
        storage2.setActive(true);
        storage2.load(disk, lua, tmpFile);
        lua["permanent"] = storage2.getMutableSection(lua, "permanent");
        lua["temporary"] = storage2.getMutableSection(lua, "temporary");

        EXPECT_EQ(get<std::int32_t>(lua, "permanent:get('x')"), 1);
        EXPECT_TRUE(get<bool>(lua, "permanent:get('z') == nil"));
        EXPECT_TRUE(get<bool>(lua, "temporary:get('y') == nil"));
    });
}

TEST(LuaUtilStorageTest, InvalidData) {
    Vitals::Board board{ std::span<std::byte>() };
    LuaUtil::LuaState luaState{ board, nullptr, nullptr };
    luaState.protectedCall([](LuaUtil::LuaView& view) {
        LuaUtil::LuaStorage::initLuaBindings(view);
        LuaUtil::LuaStorage storage;
        auto& lua = view.sol();
        storage.setActive(true);

        Disk::FileSystem disk;
        const auto tmpFile = TestingOpenMW::outputFilePath("test_invalid_storage.bin");
        {
            std::ofstream fout(tmpFile, std::ios::binary);
            const std::string serialized = LuaUtil::serialize(sol::make_object(lua.lua_state(), 1.0));
            fout.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
        }

        EXPECT_NO_THROW(storage.load(disk, lua, tmpFile));
        EXPECT_EQ(storage.getAllSections(lua).size(), 0);
        std::filesystem::remove(tmpFile);
    });
}

/// **A storage whose file stands and will not be read is not written over**: the session goes on with none of its
/// sections, and the file keeps them for the next. A folder stands where the file belongs, which no system reads.
TEST(LuaUtilStorageTest, aFileThatWouldNotBeReadIsNotWrittenOver) {
    Vitals::Board board{ std::span<std::byte>() };
    LuaUtil::LuaState luaState{ board, nullptr, nullptr };
    luaState.protectedCall([](LuaUtil::LuaView& view) {
        LuaUtil::LuaStorage::initLuaBindings(view);
        auto& lua = view.sol();
        Disk::FileSystem disk;
        const std::filesystem::path path = TestingOpenMW::outputFilePath("test_refused_storage.bin");
        std::filesystem::remove_all(path);
        std::filesystem::create_directory(path);

        LuaUtil::LuaStorage storage;
        storage.setActive(true);
        EXPECT_NO_THROW(storage.load(disk, lua, path));
        lua["section"] = storage.getMutableSection(lua, "section");
        lua.safe_script("section:set('x', 1)");

        // The folder gives way to a file, as a lock another program held would be let go of.
        std::filesystem::remove(path);
        ASSERT_TRUE(disk.writeWhole(path, "kept", Platform::Durability::Whole).isOk());
        storage.save(disk, lua, path);
        EXPECT_EQ(disk.readText(path).value(), "kept");
        std::filesystem::remove(path);
    });
}

/// **A storage that has no file yet starts empty and writes one.**
TEST(LuaUtilStorageTest, aStorageWithoutAFileStartsEmptyAndWritesOne) {
    Vitals::Board board{ std::span<std::byte>() };
    LuaUtil::LuaState luaState{ board, nullptr, nullptr };
    luaState.protectedCall([](LuaUtil::LuaView& view) {
        LuaUtil::LuaStorage::initLuaBindings(view);
        auto& lua = view.sol();
        Disk::FileSystem disk;
        const std::filesystem::path path = TestingOpenMW::outputFilePath("test_first_storage.bin");
        std::filesystem::remove(path);

        LuaUtil::LuaStorage storage;
        storage.setActive(true);
        storage.load(disk, lua, path);
        EXPECT_FALSE(disk.exists(path));
        EXPECT_EQ(storage.getAllSections(lua).size(), 0);
        storage.save(disk, lua, path);
        EXPECT_TRUE(disk.exists(path));
        std::filesystem::remove(path);
    });
}
} // namespace
