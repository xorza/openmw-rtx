#include "recastmesh.hpp"

#include <algorithm>
#include <cstdint>
#include <map>

#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/openmw/mwbase/environment.hpp>
#include <components/nav/debugdraw/detourdebugdraw.hpp>
#include <components/nav/debugdraw/recastmeshgroup.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilerange.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/resource/scenemanager.hpp>

#include "vismask.hpp"

namespace MWRender {
RecastMesh::RecastMesh(const osg::ref_ptr<osg::Group>& root, bool enabled)
    : mRootNode(root)
    , mEnabled(enabled)
    , mGroupStateSet(Nav::makeDetourGroupStateSet())
    , mDebugDrawStateSet(new osg::StateSet) {}

RecastMesh::~RecastMesh() {
    if (mEnabled) {
        disable();
    }
}

bool RecastMesh::toggle() {
    if (mEnabled) {
        disable();
    } else {
        enable();
    }

    return mEnabled;
}

void RecastMesh::update(const Nav::Scene& scene, const Nav::TileRange& tiles, const Nav::BuildSettings& settings) {
    if (!mEnabled) {
        return;
    }

    std::erase_if(mGroups, [&](const auto& drawn) {
        if (tiles.contains(drawn.first)) {
            return false;
        }
        mRootNode->removeChild(drawn.second.mValue);
        return true;
    });

    for (std::int32_t x = tiles.mBegin.x(); x < tiles.mEnd.x(); ++x) {
        for (std::int32_t y = tiles.mBegin.y(); y < tiles.mEnd.y(); ++y) {
            const Nav::TilePosition tile(x, y);
            const std::uint64_t stamp = scene.getStamp(tile);
            Group& group = mGroups[tile];
            if (group.mStamp != stamp) {
                draw(scene, tile, settings, group);
                group.mStamp = stamp;
            }
        }
    }
}

void RecastMesh::draw(
    const Nav::Scene& scene,
    const Nav::TilePosition& tile,
    const Nav::BuildSettings& settings,
    Group& group
) {
    if (group.mValue != nullptr) {
        mRootNode->removeChild(group.mValue);
        group.mValue = nullptr;
    }
    if (!scene.gather(tile, mGathering, mGeometry)) {
        return;
    }
    const float side = Nav::getRealTileSize(settings);
    const osg::Vec3f corner(static_cast<float>(tile.x()) * side, static_cast<float>(tile.y()) * side, 0);
    group.mValue = Nav::createRecastMeshGroup(mGeometry, corner, settings, mDebugDrawStateSet);
    group.mValue->setNodeMask(Mask_Debug);
    group.mValue->setStateSet(mGroupStateSet);
    MWBase::Environment::get().getResourceSystem()->getSceneManager()->recreateShaders(group.mValue, "debug");
    mRootNode->addChild(group.mValue);
}

void RecastMesh::reset() {
    std::ranges::for_each(mGroups, [&](const auto& v) { mRootNode->removeChild(v.second.mValue); });
    mGroups.clear();
}

void RecastMesh::enable() {
    std::ranges::for_each(mGroups, [&](const auto& v) {
        if (v.second.mValue != nullptr) {
            mRootNode->addChild(v.second.mValue);
        }
    });
    mEnabled = true;
}

void RecastMesh::disable() {
    std::ranges::for_each(mGroups, [&](const auto& v) { mRootNode->removeChild(v.second.mValue); });
    mEnabled = false;
}
} // namespace MWRender
