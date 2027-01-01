#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <variant>

#include <gtest/gtest.h>

#include <BulletCollision/CollisionShapes/btBoxShape.h>
#include <LinearMath/btTransform.h>
#include <osg/Vec2i>

#include <apps/openmw/mwclass/static.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <apps/openmw/mwworld/navigatorcontent.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm/esmterrain.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/types/heightfieldshape.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/resource/bulletshape.hpp>

namespace MWWorld {
namespace {
Cell makeCell(const std::int32_t flags, const std::int32_t x, const std::int32_t y) {
    ESM::Cell record;
    record.blank();
    record.mData.mFlags = flags;
    record.mData.mX = x;
    record.mData.mY = y;
    return Cell(record);
}

/// **A room has no land, and its water lies everywhere**, so its place in the grid is the one cell there is. A dry room
/// has nothing at all.
TEST(NavigatorContentTest, aRoomHasWaterAlone) {
    const NavigatorGround flooded
        = makeNavigatorGround(makeCell(ESM::Cell::Interior | ESM::Cell::HasWater, 3, 4), 12.5f, nullptr);
    EXPECT_EQ(flooded.mCell, osg::Vec2i(0, 0));
    EXPECT_EQ(flooded.mCellSize, std::numeric_limits<std::int32_t>::max());
    EXPECT_FALSE(flooded.mHeights.has_value());
    EXPECT_EQ(flooded.mWaterLevel, 12.5f);

    const NavigatorGround dry = makeNavigatorGround(makeCell(ESM::Cell::Interior, 0, 0), 12.5f, nullptr);
    EXPECT_FALSE(dry.mHeights.has_value());
    EXPECT_EQ(dry.mWaterLevel, std::nullopt);
}

/// **An outdoor cell with no land lies at the bottom of the sea**, 2,048 units down, and one with land gives its own
/// heights, not a copy. Water lies over both, whatever the cell's flags say.
TEST(NavigatorContentTest, anOutdoorCellHasItsLandOrTheSeabed) {
    const Cell cell = makeCell(0, -2, 5);

    const NavigatorGround sea = makeNavigatorGround(cell, -1.0f, nullptr);
    EXPECT_EQ(sea.mCell, osg::Vec2i(-2, 5));
    EXPECT_EQ(sea.mCellSize, 8192);
    ASSERT_TRUE(sea.mHeights.has_value());
    ASSERT_TRUE(std::holds_alternative<Nav::HeightfieldPlane>(*sea.mHeights));
    EXPECT_EQ(std::get<Nav::HeightfieldPlane>(*sea.mHeights).mHeight, -2048.0f);
    EXPECT_EQ(sea.mWaterLevel, -1.0f);

    ESM::Land record;
    record.blank();
    const ESM::LandData land(record, ESM::Land::DATA_VHGT, nullptr);
    const NavigatorGround ground = makeNavigatorGround(cell, -1.0f, &land);
    ASSERT_TRUE(ground.mHeights.has_value());
    ASSERT_TRUE(std::holds_alternative<Nav::HeightfieldSurface>(*ground.mHeights));
    const auto& surface = std::get<Nav::HeightfieldSurface>(*ground.mHeights);
    EXPECT_EQ(surface.mHeights, land.getHeights().data());
    EXPECT_EQ(surface.mSize, 65u);
    EXPECT_EQ(ground.mWaterLevel, -1.0f);
}

/// A marker the game hides has no model, and anything else has its record's, in the folder models lie in.
TEST(NavigatorContentTest, aHiddenMarkerHasNoModel) {
    MWClass::Static::registerSelf();
    ESM::Static record;
    record.blank();
    record.mModel = "x\\wall.nif";
    ESM::CellRef cellRef;
    cellRef.blank();
    const auto modelOf = [&](const std::string_view id) {
        cellRef.mRefID = ESM::RefId::stringRefId(id);
        LiveCellRef<ESM::Static> reference(cellRef, &record);
        return getSceneModel(Ptr(&reference));
    };
    EXPECT_EQ(modelOf("wall").value(), "meshes/x/wall.nif");
    EXPECT_TRUE(modelOf("prisonmarker").empty());
}

/// **Actors walk through what only the eye or the camera meets.**
TEST(NavigatorContentTest, onlyWhatAnActorMeetsStandsInTheMesh) {
    MWClass::Static::registerSelf();
    ESM::Static record;
    record.blank();
    ESM::CellRef cellRef;
    cellRef.blank();
    LiveCellRef<ESM::Static> reference(cellRef, &record);
    for (const Resource::VisualCollisionType type : { Resource::VisualCollisionType::None,
             Resource::VisualCollisionType::Default, Resource::VisualCollisionType::Camera }) {
        const bool stands = type == Resource::VisualCollisionType::None;
        SCOPED_TRACE(stands);
        auto shape = std::make_shared<Resource::BulletShape>();
        shape->mCollisionShape = Resource::CollisionShapePtr(new btBoxShape(btVector3(1, 1, 1)));
        shape->mVisualCollisionType = type;
        Nav::BuildSettings settings;
        settings.mCellSize = 0.2f;
        settings.mRecastScaleFactor = 0.03f;
        settings.mTileSize = 64;
        settings.mBorderSize = 16;
        Nav::Scene scene(settings, std::chrono::nanoseconds::zero());
        Nav::SceneEdit edit = scene.edit();
        EXPECT_EQ(
            addNavigatorObject(
                edit, Nav::ObjectId(&reference), Ptr(&reference), Resource::makeInstance(shape),
                btTransform::getIdentity()
            ),
            stands
        );
        EXPECT_EQ(scene.getStats().mObjects, stands ? 1u : 0u);
    }
}
} // namespace
} // namespace MWWorld
