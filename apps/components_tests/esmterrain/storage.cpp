#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <utility>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/Vec2f>
#include <osg/Vec3f>

#include <components/esm/exteriorcelllocation.hpp>
#include <components/esm/refid.hpp>
#include <components/esm4/loadland.hpp>
#include <components/esmterrain/storage.hpp>
#include <components/vfs/pathutil.hpp>

namespace ESMTerrain {
namespace {
using Cell = std::pair<std::int32_t, std::int32_t>;

/// A land whose every cell stands at a height of its own, which notes the cells it is asked for.
class NotingStorage final : public Storage {
public:
    NotingStorage()
        : Storage(nullptr) {}

    std::shared_ptr<const LandObject> getLand(const ESM::ExteriorCellLocation cell) override {
        mAsked.emplace(cell.mX, cell.mY);
        const auto found = mLands.find(Cell(cell.mX, cell.mY));
        return found != mLands.end() ? found->second : nullptr;
    }

    void addLand(const Cell cell, const float height) {
        ESM4::Land& land = mRecords[cell];
        land.mDataTypes = ESM4::Land::LAND_VNML | ESM4::Land::LAND_VHGT | ESM4::Land::LAND_VCLR;
        land.mHeightMap.heightOffset = height / ESM4::Land::sHeightScale;
        for (std::size_t normal = 0; normal < std::size(land.mVertNorm); normal += 3) {
            land.mVertNorm[normal + 2] = 127;
        }
        mLands[cell] = std::make_shared<const LandObject>(land, 0);
    }

    const VFS::Path::Normalized* getLandTexture(std::uint16_t, std::int32_t) override { return nullptr; }

    const ESM4::LandTexture* getEsm4LandTexture(ESM::RefId) const override { return nullptr; }

    const ESM4::TextureSet* getEsm4TextureSet(ESM::RefId) const override { return nullptr; }

    Bgsm::MaterialFilePtr getEsm4Material(VFS::Path::NormalizedView) const override { return nullptr; }

    void getBounds(float&, float&, float&, float&, ESM::RefId) override {}

    std::set<Cell> mAsked;

private:
    /// What the lands point into, as they do into the store's own records.
    std::map<Cell, ESM4::Land> mRecords;
    std::map<Cell, std::shared_ptr<const LandObject>> mLands;
};

/// **The positions read the cells a chunk covers and no neighbour's**, and are the ones the whole fill gives, which
/// reads every neighbour its border's normals and corners are averaged over.
TEST(EsmTerrainStorageTest, thePositionsReadTheChunksOwnCellsAlone) {
    const ESM::RefId worldspace = ESM::RefId::formIdRefId(ESM::FormId{ .mIndex = 1, .mContentFile = 0 });
    NotingStorage storage;
    storage.addLand(Cell(2, 3), 800.0f);
    storage.addLand(Cell(3, 3), 1600.0f);
    constexpr std::size_t side = ESM4::Land::sVertsPerSide;

    const osg::ref_ptr<osg::Vec3Array> alone = new osg::Vec3Array;
    storage.fillPositions(0, 1.0f, osg::Vec2f(2.5f, 3.5f), worldspace, *alone);
    EXPECT_EQ(storage.mAsked, (std::set<Cell>{ Cell(2, 3) }));
    ASSERT_EQ(alone->size(), side * side);
    EXPECT_EQ(alone->front(), osg::Vec3f(-2048.0f, -2048.0f, 800.0f));
    EXPECT_EQ(alone->back(), osg::Vec3f(2048.0f, 2048.0f, 800.0f));

    storage.mAsked.clear();
    const osg::ref_ptr<osg::Vec3Array> positions = new osg::Vec3Array;
    const osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
    const osg::ref_ptr<osg::Vec4ubArray> colours = new osg::Vec4ubArray;
    storage.fillVertexBuffers(0, 1.0f, osg::Vec2f(2.5f, 3.5f), worldspace, *positions, *normals, *colours);
    EXPECT_GT(storage.mAsked.size(), 1u);
    EXPECT_EQ(positions->asVector(), alone->asVector());
    EXPECT_EQ(normals->size(), alone->size());
    EXPECT_EQ(colours->size(), alone->size());

    // Two cells square at every second vertex: the first and the second cell's heights, and the default of the two with
    // no record.
    storage.mAsked.clear();
    storage.fillPositions(1, 2.0f, osg::Vec2f(3.0f, 4.0f), worldspace, *alone);
    EXPECT_EQ(storage.mAsked, (std::set<Cell>{ Cell(2, 3), Cell(3, 3), Cell(2, 4), Cell(3, 4) }));
    ASSERT_EQ(alone->size(), side * side);
    EXPECT_EQ(alone->front(), osg::Vec3f(-4096.0f, -4096.0f, 800.0f));
    EXPECT_EQ((*alone)[(side - 1) * side], osg::Vec3f(4096.0f, -4096.0f, 1600.0f));
    EXPECT_EQ(alone->back(), osg::Vec3f(4096.0f, 4096.0f, -2048.0f));

    // Of a worldspace of the later games, a chunk with no record at all is a point.
    storage.fillPositions(0, 1.0f, osg::Vec2f(9.5f, 9.5f), worldspace, *alone);
    EXPECT_EQ(alone->back(), osg::Vec3f());
}
} // namespace
} // namespace ESMTerrain
