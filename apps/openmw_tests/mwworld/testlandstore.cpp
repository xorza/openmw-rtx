#include <cstdint>
#include <filesystem>
#include <memory>

#include <gtest/gtest.h>

#include <apps/openmw/mwworld/store.hpp>
#include <components/esm3/landrecorddata.hpp>
#include <components/esm3/loadland.hpp>
#include <components/files/constrainedfilestreambuf.hpp>
#include <components/testing/contentfile.hpp>
#include <components/testing/util.hpp>

#include "testcontent.hpp"

namespace MWWorld {
namespace {
ESM::Land makeFlatLand(const std::int32_t x, const std::int32_t y, const float height) {
    ESM::Land land;
    land.blank();
    land.mX = x;
    land.mY = y;
    land.mFlags = ESM::Land::Flag_HeightsNormals;
    land.mLandData->mHeights.fill(height);
    return land;
}

/// **A land's file is opened once, as the content is read, and stays open**: each land is read from the file its record
/// came from, one that another file overrides from that file, and a file taken off the disk since is read all the same.
TEST(LandStoreTest, aLandIsReadFromTheFileItCameFrom) {
    const std::filesystem::path folder = TestingOpenMW::currentTestDirPath();
    {
        TestingOpenMW::ContentFile base(folder / "base.esm");
        base.add(makeFlatLand(0, 0, 80));
        base.add(makeFlatLand(1, 0, 160));
        base.add(makeFlatLand(2, 0, 240));
        TestingOpenMW::ContentFile plugin(folder / "plugin.esp");
        plugin.add(makeFlatLand(1, 0, -800));
    }
    Testing::TestContent content;
    content.read(folder / "base.esm");
    content.read(folder / "plugin.esp");
    content.finish();
    content.mReaders.clear();
    ASSERT_TRUE(std::filesystem::remove(folder / "base.esm"));

    const Store<ESM::Land>& lands = content.mStore.get<ESM::Land>();
    const auto heightOf = [&](const std::int32_t x) {
        const ESM::Land& land = *lands.find(x, 0);
        ESM::LandRecordData data;
        land.loadData(ESM::Land::DATA_VHGT, data, lands.fileOf(land));
        EXPECT_EQ(data.mDataLoaded, ESM::Land::DATA_VHGT);
        return data.mHeights.back();
    };
    EXPECT_EQ(heightOf(0), 80.0f);
    EXPECT_EQ(heightOf(1), -800.0f);
    EXPECT_EQ(heightOf(2), 240.0f);

    const Files::SharedFile& base = lands.fileOf(*lands.find(0, 0));
    ASSERT_NE(base, nullptr);
    EXPECT_EQ(lands.fileOf(*lands.find(2, 0)), base);
    EXPECT_NE(lands.fileOf(*lands.find(1, 0)), base);
    EXPECT_EQ(lands.fileOf(makeFlatLand(5, 5, 0)), nullptr) << "a land the game made has no file";
}
} // namespace
} // namespace MWWorld
