#include "localmap.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <MyGUI_Types.h>
#include <osg/BoundingBox>
#include <osg/BoundingSphere>
#include <osg/ComputeBoundsVisitor>
#include <osg/Image>
#include <osg/Math>
#include <osg/Matrixd>
#include <osg/Quat>
#include <osg/Vec2f>
#include <osg/Vec3d>
#include <osg/ref_ptr>
#include <osgDB/ReaderWriter>
#include <osgDB/Registry>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm3/fogstate.hpp>
#include <components/files/memorystream.hpp>
#include <components/misc/constants.hpp>
#include <components/myguiplatform/guirendermanager.hpp>
#include <components/sceneutil/imageregion.hpp>
#include <components/sceneutil/offscreenframing.hpp>
#include <components/sceneutil/paintedtexture.hpp>
#include <components/settings/values.hpp>
#include <components/terrain/storage.hpp>

#include "offscreenview.hpp"
#include "pixels.hpp"
#include "renderer.hpp"
#include "vismask.hpp"

namespace
{
    float square(float val)
    {
        return val * val;
    }

    std::pair<std::int32_t, std::int32_t> divideIntoSegments(const osg::BoundingBox& bounds, std::int32_t mapSize)
    {
        osg::Vec2f min(bounds.xMin(), bounds.yMin());
        osg::Vec2f max(bounds.xMax(), bounds.yMax());
        osg::Vec2f length = max - min;
        const auto segsX = static_cast<std::int32_t>(std::ceil(length.x() / static_cast<float>(mapSize)));
        const auto segsY = static_cast<std::int32_t>(std::ceil(length.y() / static_cast<float>(mapSize)));
        return { segsX, segsY };
    }
}

namespace MWRender
{
    DepthRange mapDepthRange(const osg::BoundingSphere& scene, const std::optional<DepthRange>& land)
    {
        // Upstream's numbers, whatever the sphere is: a scene with nothing in it has no better answer.
        DepthRange range{ scene.center().z() - scene.radius(), scene.center().z() + scene.radius() };

        if (!land.has_value())
            return range;

        if (!scene.valid())
            return *land;

        range.mMin = std::min(range.mMin, land->mMin);
        range.mMax = std::max(range.mMax, land->mMax);
        return range;
    }

    LocalMap::LocalMap(Renderer& renderer, osg::Node& sceneRoot, Terrain::Storage& storage)
        : mRenderer(renderer)
        , mSceneRoot(&sceneRoot)
        , mStorage(storage)
        , mMapWorldSize(Constants::CellSizeInUnits)
        , mCellDistance(Constants::CellGridRadius)
        , mAngle(0.f)
        , mInterior(false)
    {
    }

    std::int32_t LocalMap::mapResolution() const
    {
        return static_cast<std::int32_t>(static_cast<float>(Settings::map().mLocalMapResolution)
            * MWBase::Environment::get().getWindowManager()->getRasterScale());
    }

    LocalMap::~LocalMap() = default;

    osg::Vec2f LocalMap::rotatePoint(const osg::Vec2f& point, const osg::Vec2f& center, const float angle) const
    {
        return osg::Vec2f(
            std::cos(angle) * (point.x() - center.x()) - std::sin(angle) * (point.y() - center.y()) + center.x(),
            std::sin(angle) * (point.x() - center.x()) + std::cos(angle) * (point.y() - center.y()) + center.y());
    }

    void LocalMap::clear()
    {
        mExteriorSegments.clear();
        mInteriorSegments.clear();
    }

    void LocalMap::saveFogOfWar(MWWorld::CellStore* cell) const
    {
        if (!mInterior)
        {
            const auto it
                = mExteriorSegments.find(std::make_pair(cell->getCell()->getGridX(), cell->getCell()->getGridY()));
            if (it == mExteriorSegments.end())
                return;
            const MapSegment& segment = it->second;

            if (segment.mFogOfWarImage && segment.mHasFogState)
            {
                auto fog = std::make_unique<ESM::FogState>();
                fog->mFogTextures.emplace_back();

                segment.saveFogOfWar(fog->mFogTextures.back());

                cell->setFog(std::move(fog));
            }
        }
        else
        {
            auto segments = divideIntoSegments(mBounds, mMapWorldSize);

            auto fog = std::make_unique<ESM::FogState>();

            fog->mBounds.mMinX = mBounds.xMin();
            fog->mBounds.mMaxX = mBounds.xMax();
            fog->mBounds.mMinY = mBounds.yMin();
            fog->mBounds.mMaxY = mBounds.yMax();
            fog->mNorthMarkerAngle = mAngle;
            fog->mCenterX = mCenter.x();
            fog->mCenterY = mCenter.y();

            fog->mFogTextures.reserve(
                static_cast<std::size_t>(segments.first) * static_cast<std::size_t>(segments.second));

            for (std::int32_t x = 0; x < segments.first; ++x)
            {
                for (std::int32_t y = 0; y < segments.second; ++y)
                {
                    const auto it = mInteriorSegments.find(std::make_pair(x, y));
                    if (it == mInteriorSegments.end())
                        continue;
                    const MapSegment& segment = it->second;
                    if (!segment.mHasFogState)
                        continue;
                    ESM::FogTexture& texture = fog->mFogTextures.emplace_back();
                    segment.saveFogOfWar(texture);
                    texture.mX = x;
                    texture.mY = y;
                }
            }

            cell->setFog(std::move(fog));
        }
    }

    void LocalMap::draw(std::int32_t segmentX, std::int32_t segmentY, float left, float top, const osg::Vec3d& upVector,
        const DepthRange& range)
    {
        MapSegment& segment = mInterior ? mInteriorSegments[std::make_pair(segmentX, segmentY)]
                                        : mExteriorSegments[std::make_pair(segmentX, segmentY)];

        // Rebuilt where the depth range or the resolution moved, because both are in the view's
        // description and a view is described once
        const std::int32_t resolution = mapResolution();
        if (segment.mView && (segment.mRange != range || segment.mResolution != resolution))
            segment.mView.reset();

        if (!segment.mView)
        {
            OffscreenViewSpec spec{ *mSceneRoot };
            spec.mWidth = resolution;
            spec.mHeight = resolution;
            // An inclusion mask: the ground and the buildings, not the people or the smoke over them
            spec.mMask = Mask_Scene | Mask_SimpleWater | Mask_Terrain | Mask_Object | Mask_Static | Mask_Billboard;
            spec.mFraming.mProjection = SceneUtil::Orthographic{ .mWidth = static_cast<float>(mMapWorldSize),
                .mHeight = static_cast<float>(mMapWorldSize) };
            spec.mFraming.mNear = 5.f;
            spec.mFraming.mFar = (range.mMax - range.mMin) + 10.f;
            spec.mClearColour = osg::Vec4f(0.f, 0.f, 0.f, 1.f);
            spec.mSun.mDirection = osg::Vec3f(-0.3f, -0.3f, 0.7f);
            spec.mSun.mDiffuse = osg::Vec4f(0.7f, 0.7f, 0.7f, 1.f);
            spec.mSun.mAmbient = osg::Vec4f(0.3f, 0.3f, 0.3f, 1.f);

            segment.mView = mRenderer.createWorldView(spec);
            segment.mRange = range;
            segment.mResolution = resolution;
        }

        segment.mView->setView(osg::Matrixd::lookAt(
            osg::Vec3d(left, top, range.mMax + 5), osg::Vec3d(left, top, range.mMin), osg::Vec3d(upVector)));
        segment.mView->redraw();
    }

    void LocalMap::requestMap(const MWWorld::CellStore* cell)
    {
        if (!cell->isExterior())
        {
            requestInteriorMap(cell);
            return;
        }

        std::int32_t cellX = cell->getCell()->getGridX();
        std::int32_t cellY = cell->getCell()->getGridY();

        MapSegment& segment = mExteriorSegments[std::make_pair(cellX, cellY)];
        const std::uint8_t neighbourFlags = getExteriorNeighbourFlags(cellX, cellY);
        // Drawn again where the renderer gave up the last draw, the scene it showed left before it
        // could be drawn (`OffscreenView::isAbandoned`), and where it was drawn at another raster
        // than the interface's now (`mapResolution`), however many neighbours it was asked with.
        const bool abandoned = segment.mView != nullptr && segment.mView->isAbandoned();
        const bool rastered = segment.mView == nullptr || segment.mResolution == mapResolution();
        if (!abandoned && rastered && segment.mLastRenderNeighbourFlags != 0
            && (segment.mLastRenderNeighbourFlags & neighbourFlags) == neighbourFlags)
            return;
        requestExteriorMap(cell, segment);
        segment.mLastRenderNeighbourFlags = neighbourFlags;
    }

    void LocalMap::addCell(MWWorld::CellStore* cell)
    {
        if (cell->isExterior())
            mExteriorSegments.emplace(
                std::make_pair(cell->getCell()->getGridX(), cell->getCell()->getGridY()), MapSegment{});
    }

    void LocalMap::removeExteriorCell(std::int32_t x, std::int32_t y)
    {
        mExteriorSegments.erase({ x, y });
    }

    void LocalMap::removeCell(MWWorld::CellStore* cell)
    {
        saveFogOfWar(cell);

        if (!cell->isExterior())
            mInteriorSegments.clear();
    }

    std::shared_ptr<OffscreenView> LocalMap::getMapView(std::int32_t x, std::int32_t y)
    {
        auto& segments(mInterior ? mInteriorSegments : mExteriorSegments);
        auto found = segments.find(std::make_pair(x, y));
        if (found == segments.end())
            return nullptr;

        return found->second.mView;
    }

    float LocalMap::getGroundReach() const
    {
        return mRenderer.getGroundReach();
    }

    std::unique_ptr<MyGUI::ITexture> LocalMap::makeFogOfWarGuiTexture(std::int32_t x, std::int32_t y)
    {
        auto& segments(mInterior ? mInteriorSegments : mExteriorSegments);
        auto found = segments.find(std::make_pair(x, y));
        if (found == segments.end() || !found->second.mFogOfWarTexture)
            return nullptr;
        return MyGUIPlatform::shareTexture(*found->second.mFogOfWarTexture);
    }

    void LocalMap::requestExteriorMap(const MWWorld::CellStore* cell, MapSegment& segment)
    {
        mInterior = false;

        const std::int32_t x = cell->getCell()->getGridX();
        const std::int32_t y = cell->getCell()->getGridY();

        std::optional<DepthRange> land;
        DepthRange heights;
        if (mStorage.getMinMaxHeights(1.f, osg::Vec2f(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f),
                cell->getCell()->getWorldSpace(), heights.mMin, heights.mMax))
            land = heights;

        const DepthRange range = mapDepthRange(mSceneRoot->getBound(), land);

        draw(x, y, static_cast<float>(x * mMapWorldSize) + static_cast<float>(mMapWorldSize) / 2.f,
            static_cast<float>(y * mMapWorldSize) + static_cast<float>(mMapWorldSize) / 2.f, osg::Vec3d(0, 1, 0),
            range);

        if (segment.mFogOfWarImage != nullptr)
            return;

        if (cell->getFog() && !cell->getFog()->mFogTextures.empty())
            segment.loadFogOfWar(cell->getFog()->mFogTextures.back());
        else
            segment.initFogOfWar();
    }

    namespace
    {
        osg::Vec2f getNorthVector(const MWWorld::CellStore* cell)
        {
            MWWorld::ConstPtr northmarker = cell->searchConst(ESM::RefId::stringRefId("northmarker"));

            if (northmarker.isEmpty())
                return osg::Vec2f(0, 1);

            osg::Quat orient(-northmarker.getRefData().getPosition().rot[2], osg::Vec3f(0, 0, 1));
            osg::Vec3f dir = orient * osg::Vec3f(0, 1, 0);
            osg::Vec2f d(dir.x(), dir.y());
            return d;
        }
    }

    void LocalMap::requestInteriorMap(const MWWorld::CellStore* cell)
    {
        osg::ComputeBoundsVisitor computeBoundsVisitor;
        computeBoundsVisitor.setTraversalMask(Mask_Scene | Mask_Terrain | Mask_Object | Mask_Static | Mask_Billboard);
        mSceneRoot->accept(computeBoundsVisitor);

        osg::BoundingBox bounds = computeBoundsVisitor.getBoundingBox();

        // If we're in an empty cell, bail out
        // The operations in this function are only valid for finite bounds
        if (!bounds.valid() || bounds.radius2() == 0.0f)
            return;

        mInterior = true;
        mExteriorSegments.clear();

        mBounds = bounds;

        // Get the cell's NorthMarker rotation. This is used to rotate the entire map.
        osg::Vec2f north = getNorthVector(cell);

        mAngle = std::atan2(north.x(), north.y());

        // Rotate the cell and merge the rotated corners to the bounding box
        osg::Vec2f origCenter(bounds.center().x(), bounds.center().y());
        osg::Vec3f origCorners[8];
        for (std::int32_t i = 0; i < 8; ++i)
            origCorners[i] = mBounds.corner(static_cast<std::uint32_t>(i));

        for (auto corner : origCorners)
        {
            osg::Vec2f corner2d(corner.x(), corner.y());
            corner2d = rotatePoint(corner2d, origCenter, mAngle);
            mBounds.expandBy(osg::Vec3f(corner2d.x(), corner2d.y(), 0));
        }

        // Do NOT change padding! This will break older savegames.
        // If the padding really needs to be changed, then it must be saved in the ESM::FogState and
        // assume the old (500) value as default for older savegames.
        const float padding = 500.0f;

        // Apply a little padding
        mBounds.set(mBounds._min - osg::Vec3f(padding, padding, 0.f), mBounds._max + osg::Vec3f(padding, padding, 0.f));

        const DepthRange range{ mBounds.zMin(), mBounds.zMax() };
        mCenter = osg::Vec2f(mBounds.center().x(), mBounds.center().y());

        // If there is fog state in the CellStore (e.g. when it came from a savegame) we need to do some checks
        // to see if this state is still valid.
        // Both the cell bounds and the NorthMarker rotation could be changed by the content files or exchanged models.
        // If they changed by too much then parts of the interior might not be covered by the map anymore.
        // The following code detects this, and discards the CellStore's fog state if it needs to.
        std::int32_t xOffset = 0;
        std::int32_t yOffset = 0;
        if (const ESM::FogState* fog = cell->getFog())
        {
            if (std::abs(mAngle - fog->mNorthMarkerAngle) < osg::DegreesToRadians(5.f))
            {
                // Expand mBounds so the saved textures fit the same grid
                if (fog->mBounds.mMinX < mBounds.xMin())
                {
                    mBounds.xMin() = fog->mBounds.mMinX;
                }
                else if (fog->mBounds.mMinX > mBounds.xMin())
                {
                    float diff = fog->mBounds.mMinX - mBounds.xMin();
                    xOffset = static_cast<std::int32_t>(std::ceil(diff / static_cast<float>(mMapWorldSize)));
                    mBounds.xMin() = fog->mBounds.mMinX - static_cast<float>(xOffset * mMapWorldSize);
                }
                if (fog->mBounds.mMinY < mBounds.yMin())
                {
                    mBounds.yMin() = fog->mBounds.mMinY;
                }
                else if (fog->mBounds.mMinY > mBounds.yMin())
                {
                    float diff = fog->mBounds.mMinY - mBounds.yMin();
                    yOffset = static_cast<std::int32_t>(std::ceil(diff / static_cast<float>(mMapWorldSize)));
                    mBounds.yMin() = fog->mBounds.mMinY - static_cast<float>(yOffset * mMapWorldSize);
                }
                mBounds.xMax() = std::max(fog->mBounds.mMaxX, mBounds.xMax());
                mBounds.yMax() = std::max(fog->mBounds.mMaxY, mBounds.yMax());

                if (xOffset != 0 || yOffset != 0)
                    Log(Debug::Warning) << "Warning: expanding fog by " << xOffset << ", " << yOffset;

                mAngle = fog->mNorthMarkerAngle;
                mCenter.x() = fog->mCenterX;
                mCenter.y() = fog->mCenterY;
            }
        }

        osg::Vec2f min(mBounds.xMin(), mBounds.yMin());

        osg::Quat cameraOrient(mAngle, osg::Vec3d(0, 0, -1));

        auto segments = divideIntoSegments(mBounds, mMapWorldSize);
        for (std::int32_t x = 0; x < segments.first; ++x)
        {
            for (std::int32_t y = 0; y < segments.second; ++y)
            {
                osg::Vec2f start
                    = min + osg::Vec2f(static_cast<float>(mMapWorldSize * x), static_cast<float>(mMapWorldSize * y));
                osg::Vec2f newcenter = start
                    + osg::Vec2f(static_cast<float>(mMapWorldSize) / 2.f, static_cast<float>(mMapWorldSize) / 2.f);

                osg::Vec2f a = newcenter - mCenter;
                osg::Vec3f rotatedCenter = cameraOrient * (osg::Vec3f(a.x(), a.y(), 0));

                osg::Vec2f pos = osg::Vec2f(rotatedCenter.x(), rotatedCenter.y()) + mCenter;

                draw(x, y, pos.x(), pos.y(), osg::Vec3f(north.x(), north.y(), 0.f), range);

                auto coords = std::make_pair(x, y);
                MapSegment& segment = mInteriorSegments[coords];
                if (!segment.mFogOfWarImage)
                {
                    bool loaded = false;
                    if (const ESM::FogState* fog = cell->getFog())
                    {
                        auto match = std::find_if(
                            fog->mFogTextures.begin(), fog->mFogTextures.end(), [&](const ESM::FogTexture& texture) {
                                return texture.mX == x - xOffset && texture.mY == y - yOffset;
                            });
                        if (match != fog->mFogTextures.end())
                        {
                            segment.loadFogOfWar(*match);
                            loaded = true;
                        }
                    }
                    if (!loaded)
                        segment.initFogOfWar();
                }
            }
        }
    }

    void LocalMap::worldToInteriorMapPosition(
        osg::Vec2f pos, float& nX, float& nY, std::int32_t& x, std::int32_t& y) const
    {
        pos = rotatePoint(pos, mCenter, mAngle);

        osg::Vec2f min(mBounds.xMin(), mBounds.yMin());

        x = static_cast<std::int32_t>(std::ceil((pos.x() - min.x()) / static_cast<float>(mMapWorldSize)) - 1);
        y = static_cast<std::int32_t>(std::ceil((pos.y() - min.y()) / static_cast<float>(mMapWorldSize)) - 1);

        nX = (pos.x() - min.x() - static_cast<float>(mMapWorldSize * x)) / static_cast<float>(mMapWorldSize);
        nY = 1.0f - (pos.y() - min.y() - static_cast<float>(mMapWorldSize * y)) / static_cast<float>(mMapWorldSize);
    }

    osg::Vec2f LocalMap::interiorMapToWorldPosition(float nX, float nY, std::int32_t x, std::int32_t y) const
    {
        osg::Vec2f min(mBounds.xMin(), mBounds.yMin());
        osg::Vec2f pos(static_cast<float>(mMapWorldSize) * (nX + static_cast<float>(x)) + min.x(),
            static_cast<float>(mMapWorldSize) * (1.0f - nY + static_cast<float>(y)) + min.y());

        pos = rotatePoint(pos, mCenter, -mAngle);
        return pos;
    }

    bool LocalMap::isPositionExplored(float nX, float nY, std::int32_t x, std::int32_t y)
    {
        auto& segments(mInterior ? mInteriorSegments : mExteriorSegments);
        const MapSegment& segment = segments[std::make_pair(x, y)];
        if (!segment.mFogOfWarImage)
            return false;

        nX = std::clamp(nX, 0.f, 1.f);
        nY = std::clamp(nY, 0.f, 1.f);

        auto texU = static_cast<std::int32_t>((sFogOfWarResolution - 1) * nX);
        auto texV = static_cast<std::int32_t>((sFogOfWarResolution - 1) * nY);

        const std::uint32_t clr
            = reinterpret_cast<const std::uint32_t*>(segment.mFogOfWarImage->data())[texV * sFogOfWarResolution + texU];
        std::uint8_t alpha = (clr >> 24);
        return alpha < 200;
    }

    void LocalMap::updatePlayer(const osg::Vec3f& position, const osg::Quat& orientation, float& u, float& v,
        std::int32_t& x, std::int32_t& y, osg::Vec3f& direction)
    {
        // retrieve the x,y grid coordinates the player is in
        osg::Vec2f pos(position.x(), position.y());

        if (mInterior)
        {
            worldToInteriorMapPosition(pos, u, v, x, y);

            osg::Quat cameraOrient(mAngle, osg::Vec3(0, 0, -1));
            direction = orientation * cameraOrient.inverse() * osg::Vec3f(0, 1, 0);
        }
        else
        {
            direction = orientation * osg::Vec3f(0, 1, 0);

            x = static_cast<std::int32_t>(std::ceil(pos.x() / static_cast<float>(mMapWorldSize)) - 1);
            y = static_cast<std::int32_t>(std::ceil(pos.y() / static_cast<float>(mMapWorldSize)) - 1);

            // convert from world coordinates to texture UV coordinates
            u = std::abs((pos.x() - static_cast<float>((mMapWorldSize * x))) / static_cast<float>(mMapWorldSize));
            v = 1.0f
                - std::abs((pos.y() - static_cast<float>((mMapWorldSize * y))) / static_cast<float>(mMapWorldSize));
        }

        // explore radius (squared)
        const float exploreRadius = 0.17f * (sFogOfWarResolution - 1); // explore radius from 0 to sFogOfWarResolution-1
        const float sqrExploreRadius = square(exploreRadius);
        const float exploreRadiusUV = exploreRadius / sFogOfWarResolution; // explore radius from 0 to 1 (UV space)

        // change the affected fog of war textures (in a 3x3 grid around the player)
        for (std::int32_t mx = -mCellDistance; mx <= mCellDistance; ++mx)
        {
            for (std::int32_t my = -mCellDistance; my <= mCellDistance; ++my)
            {
                // is this texture affected at all?
                bool affected = false;
                if (mx == 0 && my == 0) // the player is always in the center of the 3x3 grid
                    affected = true;
                else
                {
                    bool affectsX = (mx > 0) ? (u + exploreRadiusUV > 1) : (u - exploreRadiusUV < 0);
                    bool affectsY = (my > 0) ? (v + exploreRadiusUV > 1) : (v - exploreRadiusUV < 0);
                    affected = (affectsX && (my == 0)) || (affectsY && mx == 0) || (affectsX && affectsY);
                }

                if (!affected)
                    continue;

                std::int32_t texX = x + mx;
                std::int32_t texY = y + my * -1;

                auto& segments(mInterior ? mInteriorSegments : mExteriorSegments);
                MapSegment& segment = segments[std::make_pair(texX, texY)];

                if (!segment.mFogOfWarImage || !segment.mView)
                    continue;

                auto* data = reinterpret_cast<std::uint32_t*>(segment.mFogOfWarImage->data());

                // The box round every texel that changed, which is what is sent up
                SceneUtil::ImageRegion changed;
                for (std::int32_t texV = 0; texV < sFogOfWarResolution; ++texV)
                {
                    for (std::int32_t texU = 0; texU < sFogOfWarResolution; ++texU)
                    {
                        float sqrDist = square(static_cast<float>((texU + mx * (sFogOfWarResolution - 1)))
                                            - u * (sFogOfWarResolution - 1))
                            + square(static_cast<float>((texV + my * (sFogOfWarResolution - 1)))
                                - v * (sFogOfWarResolution - 1));

                        const std::uint8_t alpha = std::min<std::uint8_t>(*data >> 24,
                            static_cast<std::uint8_t>(std::clamp(sqrDist / sqrExploreRadius, 0.f, 1.f) * 255));
                        auto val = static_cast<std::uint32_t>(alpha << 24);
                        if (*data != val)
                        {
                            *data = val;
                            changed = changed.joined(SceneUtil::ImageRegion{ texU, texV, 1, 1 });
                        }

                        ++data;
                    }
                }

                if (!changed.empty())
                {
                    segment.mHasFogState = true;
                    segment.mFogOfWarTexture->paint(changed);
                }
            }
        }
    }

    std::uint8_t LocalMap::getExteriorNeighbourFlags(std::int32_t cellX, std::int32_t cellY) const
    {
        constexpr std::tuple<NeighbourCellFlag, std::int32_t, std::int32_t> flags[] = {
            { NeighbourCellTopLeft, -1, -1 },
            { NeighbourCellTopCenter, 0, -1 },
            { NeighbourCellTopRight, 1, -1 },
            { NeighbourCellMiddleLeft, -1, 0 },
            { NeighbourCellMiddleRight, 1, 0 },
            { NeighbourCellBottomLeft, -1, 1 },
            { NeighbourCellBottomCenter, 0, 1 },
            { NeighbourCellBottomRight, 1, 1 },
        };
        std::uint8_t result = 0;
        for (const auto& [flag, dx, dy] : flags)
        {
            auto it = mExteriorSegments.find(std::pair(cellX + dx, cellY + dy));
            if (it != mExteriorSegments.end() && it->second.mView)
                result |= flag;
        }
        return result;
    }

    MyGUI::IntRect LocalMap::getInteriorGrid() const
    {
        auto segments = divideIntoSegments(mBounds, mMapWorldSize);
        return { -1, -1, segments.first, segments.second };
    }

    void LocalMap::MapSegment::adoptFogOfWar(osg::ref_ptr<osg::Image> image)
    {
        if (mFogOfWarTexture && mFogOfWarImage->s() == image->s() && mFogOfWarImage->t() == image->t())
        {
            memcpy(mFogOfWarImage->data(), image->data(), mFogOfWarImage->getTotalSizeInBytes());
            mFogOfWarTexture->paintAll();
            return;
        }

        mFogOfWarImage = std::move(image);
        mFogOfWarTexture = new SceneUtil::PaintedTexture(mFogOfWarImage);
    }

    void LocalMap::MapSegment::initFogOfWar()
    {
        osg::ref_ptr<osg::Image> image = new osg::Image;
        image->allocateImage(sFogOfWarResolution, sFogOfWarResolution, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        assert(image->isDataContiguous());
        std::vector<std::uint32_t> data;
        data.resize(sFogOfWarResolution * sFogOfWarResolution, 0xff000000);

        memcpy(image->data(), data.data(), data.size() * 4);

        adoptFogOfWar(std::move(image));
    }

    void LocalMap::MapSegment::loadFogOfWar(const ESM::FogTexture& esm)
    {
        const std::vector<char>& data = esm.mImageData;
        if (data.empty())
        {
            initFogOfWar();
            return;
        }

        // Saves at or below ESM::MaxOldFogOfWarFormatVersion hold TGA here, newer ones PNG.
        // Decoding the legacy format directly is why components/esm3 no longer has to
        // transcode it to PNG on load, which cost a decode and a re-encode per tile.
        const std::string extension = esm.mLegacyTgaImageData ? "tga" : "png";

        osgDB::ReaderWriter* readerwriter = osgDB::Registry::instance()->getReaderWriterForExtension(extension);
        if (!readerwriter)
        {
            Log(Debug::Error) << "Error: Unable to load fog, can't find a " << extension << " ReaderWriter";
            return;
        }

        Files::IMemStream in(data.data(), data.size());

        osgDB::ReaderWriter::ReadResult result = readerwriter->readImage(in);
        if (!result.success())
        {
            Log(Debug::Error) << "Error: Failed to read fog: " << result.message() << " code " << result.status();
            return;
        }

        osg::ref_ptr<osg::Image> image = asRgba(result.getImage());
        image->flipVertical();

        adoptFogOfWar(std::move(image));
        mHasFogState = true;
    }

    void LocalMap::MapSegment::saveFogOfWar(ESM::FogTexture& fog) const
    {
        if (!mFogOfWarImage)
            return;

        std::ostringstream ostream;

        osgDB::ReaderWriter* readerwriter = osgDB::Registry::instance()->getReaderWriterForExtension("png");
        if (!readerwriter)
        {
            Log(Debug::Error) << "Error: Unable to write fog, can't find a png ReaderWriter";
            return;
        }

        // extra flips are unfortunate, but required for compatibility with older versions
        mFogOfWarImage->flipVertical();
        osgDB::ReaderWriter::WriteResult result = readerwriter->writeImage(*mFogOfWarImage, ostream);
        if (!result.success())
        {
            Log(Debug::Error) << "Error: Unable to write fog: " << result.message() << " code " << result.status();
            return;
        }
        mFogOfWarImage->flipVertical();

        std::string data = ostream.str();
        fog.mImageData = std::vector<char>(data.begin(), data.end());
    }

}
