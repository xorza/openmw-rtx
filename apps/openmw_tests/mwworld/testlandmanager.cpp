#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

#include <gtest/gtest.h>

#include <apps/openmw/mwworld/landmanager.hpp>
#include <components/esm/exteriorcelllocation.hpp>
#include <components/esm3/landrecorddata.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esmterrain/storage.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/testing/contentfile.hpp>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vfs/manager.hpp>
#include <components/vitals/board.hpp>

#include "testcontent.hpp"

namespace MWWorld {
namespace {
ESM::Land makeFlatLand(const std::int32_t x, const float height) {
    ESM::Land land;
    land.blank();
    land.mX = x;
    land.mY = 0;
    land.mFlags = ESM::Land::Flag_HeightsNormals;
    land.mLandData->mHeights.fill(height);
    return land;
}

/// Lands at (0, 0) and (1, 0), nothing at (2, 0), under a budget.
class LandManagerTest : public testing::Test {
protected:
    static constexpr std::uint64_t sLandBytes = sizeof(ESMTerrain::LandObject) + sizeof(ESM::LandRecordData);

    LandManagerTest() {
        const std::filesystem::path path = TestingOpenMW::outputFilePath("lands.esm");
        {
            TestingOpenMW::ContentFile file(path);
            file.add(makeFlatLand(0, 80));
            file.add(makeFlatLand(1, 160));
        }
        mContent.read(path);
        mContent.finish();
    }

    std::shared_ptr<const ESMTerrain::LandObject> land(const std::int32_t x) {
        return mLands.getLand(ESM::ExteriorCellLocation(x, 0, ESM::Cell::sDefaultWorldspaceId));
    }

    Testing::TestContent mContent;
    Threads::ThreadSystem mThreads{ 1 };
    Vitals::Board mBoard{ std::span<std::byte>() };
    std::unique_ptr<VFS::Manager> mVfs = TestingOpenMW::createTestVFS({});
    Resource::ResourceSystem mResources{ mThreads, mBoard, mVfs.get(), 1.0, nullptr };
    Resource::CacheBudget& mBudget = mResources.getCacheBudget();
    LandManager mLands{ mContent.mStore, mResources };
};

/// **A land nobody holds is not read from its file again while the budget has room**, however long ago it was asked
/// for, and neither is the answer that there is none.
TEST_F(LandManagerTest, aLandIsReadOnceWhileTheBudgetHasRoom) {
    EXPECT_EQ(land(0)->getData(ESM::Land::DATA_VHGT)->getHeights()[0], 80.0f);
    EXPECT_EQ(land(1)->getData(ESM::Land::DATA_VHGT)->getHeights()[0], 160.0f);
    EXPECT_EQ(land(2), nullptr);
    EXPECT_EQ(Testing::countLoads(mLands), 3);
    EXPECT_EQ(mBudget.getHeld(), 2 * sLandBytes);

    mLands.updateCache(1000);
    mLands.updateCache(2000);
    EXPECT_NE(land(0), nullptr);
    EXPECT_NE(land(1), nullptr);
    EXPECT_EQ(land(2), nullptr);
    EXPECT_EQ(Testing::countLoads(mLands), 3);
}

/// Past the budget the one used longest ago goes, and a held one stays.
TEST_F(LandManagerTest, aLandGoesOnceTheBudgetIsFull) {
    mBudget.setBytes(sLandBytes);
    const std::shared_ptr<const ESMTerrain::LandObject> held = land(0);
    EXPECT_NE(land(1), nullptr);
    mBudget.makeRoom();
    EXPECT_EQ(mBudget.getHeld(), sLandBytes);
    EXPECT_EQ(land(0), held);
    EXPECT_EQ(Testing::countLoads(mLands), 2);
    EXPECT_NE(land(1), nullptr);
    EXPECT_EQ(Testing::countLoads(mLands), 3);
}
} // namespace
} // namespace MWWorld
