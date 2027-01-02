#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>

#include <gtest/gtest.h>

#include <sol/state_view.hpp>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwlua/context.hpp>
#include <apps/openmw/mwlua/landbindings.hpp>
#include <apps/openmw/mwworld/contentread.hpp>
#include <apps/openmw/mwworld/esmloader.hpp>
#include <apps/openmw/mwworld/worldimp.hpp>
#include <apps/openmw_tests/mwworld/testcontent.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esm3/loadltex.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/lua/luastate.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/testing/contentfile.hpp>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vfs/manager.hpp>
#include <components/vitals/board.hpp>

namespace MWLua {
namespace {
ESM::Land makeLand(const std::int32_t x, const std::uint16_t texture) {
    ESM::Land land;
    land.blank();
    land.mX = x;
    land.mY = 0;
    land.mFlags = ESM::Land::Flag_HeightsNormals | ESM::Land::Flag_Textures;
    land.add(ESM::Land::DATA_VTEX);
    land.mLandData->mTextures.fill(texture);
    return land;
}

/// **A script's question about the ground goes through the world's lands**, which keep what they read.
TEST(MWLuaLandBindingsTest, theTextureIsTheLandsAndIsReadOnce) {
    const std::filesystem::path path = TestingOpenMW::outputFilePath("textured.esm");
    {
        TestingOpenMW::ContentFile file(path);
        ESM::LandTexture sand;
        sand.blank();
        sand.mId = ESM::RefId::stringRefId("sand");
        sand.mIndex = 2;
        sand.mTexture = "tx_sand.tga";
        file.add(sand);
        file.add(TestingOpenMW::makeOutdoors({ 0, 0 }));
        // A land's texture is the record's index and one, and nought is the ground every land starts from.
        file.add(makeLand(0, 3));
        file.add(makeLand(1, 0));
    }

    MWBase::Environment environment;
    Threads::ThreadSystem threads{ 1 };
    Disk::FileSystem disk;
    MWWorld::LoadedContent content;
    Vitals::Board board{ std::span<std::byte>() };
    const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS({});
    Resource::ResourceSystem resources{ threads, board, vfs.get(), 1.0, nullptr };
    ESM::ReadersCache readers{ disk };
    content.mFormats.emplace_back();
    std::int32_t index = 0;
    MWWorld::EsmLoader(disk, content.mStore, readers, *vfs, nullptr, content.mFormats).load(path, index, nullptr);
    content.mStore.setUp();
    MWWorld::World world{ threads, disk, board, content, resources, -1, {}, {}, {} };
    environment.setWorld(world);
    environment.setESMStore(content.mStore);
    environment.setWorldModel(world.getWorldModel());

    LuaUtil::LuaState luaState{ board, nullptr, nullptr };
    Context context;
    context.mType = Context::Global;
    context.mLua = &luaState;
    sol::state_view lua = luaState.unsafeState();
    lua["land"] = initCoreLandBindings(context);
    lua["cell"] = ESM::RefId::esm3ExteriorCell(0, 0).serializeText();
    const auto textureAt = [&](const glm::vec3& at) {
        lua["at"] = at;
        return lua.script("return land.getTextureAt(at, cell) or 'none'").get<std::string>();
    };

    EXPECT_EQ(textureAt(glm::vec3(4000, 4000, 0)), "tx_sand.tga");
    EXPECT_EQ(textureAt(glm::vec3(8192 + 4000, 4000, 0)), "none");
    EXPECT_EQ(textureAt(glm::vec3(5 * 8192 + 4000, 4000, 0)), "none");
    EXPECT_EQ(MWWorld::Testing::countLoads(world.getLandManager()), 3);
    EXPECT_EQ(textureAt(glm::vec3(200, 8000, 0)), "tx_sand.tga");
    EXPECT_EQ(textureAt(glm::vec3(8192 + 200, 8000, 0)), "none");
    EXPECT_EQ(MWWorld::Testing::countLoads(world.getLandManager()), 3);
}
} // namespace
} // namespace MWLua
