#include "ringasks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include <components/rtx/containers/rowspan.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/textureasks.hpp>

namespace Rtx
{
    void RingAsks::gather(HeldCell& held) const
    {
        const auto meshes = mScene.meshes().getRows();
        held.mAsks.clear();

        // `0.5 log2(density / scale²)`, the density of the sets the mesh brings at their least: a mesh with no set past
        // the first reads every unit through its first (`MeshArrays::mUnitSets`).
        const auto ask = [&](const Stood& stood) {
            if (stood.mMaterial == sNoRow || stood.mMesh == sNoRow)
                return;
            const MeshRange& mesh = meshes[stood.mMesh];
            const float density = mesh.mExtraTexCoords.mCount > 0
                ? std::min(mesh.mUvDensity.mFirst, mesh.mUvDensity.mExtra)
                : mesh.mUvDensity.mFirst;
            held.mAsks.push_back(RingAsk{ .mMaterial = stood.mMaterial,
                .mFootprint = 0.5f * std::log2(density) - std::log2(placedScale(stood.mTransform)) });
        };
        for (const Placement& placement : held.mPlacements)
            ask(placement.mStood);
        if (held.mGround.mStands)
            ask(held.mGround.mStood);

        // One a material, at its finest.
        std::ranges::sort(held.mAsks, [](const RingAsk& left, const RingAsk& right) {
            return left.mMaterial != right.mMaterial ? left.mMaterial < right.mMaterial
                                                     : left.mFootprint < right.mFootprint;
        });
        held.mAsks.erase(std::ranges::unique(held.mAsks, {}, &RingAsk::mMaterial).begin(), held.mAsks.end());

        // Largest first, so the first is how far any placement reaches past the square.
        held.mReachOut = held.mPlacements.empty() ? 0.0f : held.referenceOf(held.mPlacements.front()).mRadius;
    }

    void RingAsks::askByDistance(
        HeldCell& cell, const WorldAround& around, const std::span<const osg::Vec3f> predicted, const bool sightMoved)
    {
        const CellGrid& grid = around.mWorld.mGrid;
        const float size = grid.getCellSize();
        float nearest = grid.distanceSquaredTo(cell.mCell, around.mEye);
        for (const osg::Vec3f& centre : predicted)
            nearest = std::min(nearest, grid.distanceSquaredTo(cell.mCell, centre));
        const float distance = std::max(0.0f, std::sqrt(nearest) - cell.mReachOut);
        const float asked = distance < size ? 0.0f : size * std::exp2(std::floor(std::log2(distance / size)) - 1.0f);
        if (!sightMoved && cell.mAskedAt == asked)
            return;
        cell.mAskedAt = asked;

        // The cone's width at the distance asked, as a level: minus infinity at no distance or no spread, which asks
        // the finest. A footprint of plus infinity, a mesh of no triangles, against it is not a number, the finest too.
        const float cone = std::log2(asked * around.mSight.mSpreadAngle) + around.mSight.mLevelBias;
        for (RingAsk& ask : cell.mAsks)
        {
            const auto step = static_cast<std::uint8_t>(footprintStep(ask.mFootprint + cone));
            if (ask.mAsk.asksAt(step))
                continue;
            // The new step asked before the old is given back, so no texture passes through no ask at all.
            MaterialAsk moved = mScene.askMaterial(ask.mMaterial, step);
            mScene.unask(std::move(ask.mAsk));
            ask.mAsk = std::move(moved);
        }
    }

    void RingAsks::unaskAll(HeldCell& cell)
    {
        for (RingAsk& ask : cell.mAsks)
            mScene.unask(std::move(ask.mAsk));
        cell.mAskedAt.reset();
    }

    void RingAsks::unaskAll(HeldGrass& grass)
    {
        for (MaterialAsk& ask : grass.mAsked)
            mScene.unask(std::move(ask));
        grass.mAsked.clear();
    }

    void RingAsks::askFinest(HeldGrass& held)
    {
        mWornScratch.clear();
        for (const GrassPlacement& placement : held.mPlacements)
            if (placement.mStood.mMaterial != sNoRow)
                mWornScratch.push_back(placement.mStood.mMaterial);
        std::ranges::sort(mWornScratch);
        mWornScratch.erase(std::ranges::unique(mWornScratch).begin(), mWornScratch.end());
        for (const MaterialIndex material : mWornScratch)
            held.mAsked.push_back(mScene.askMaterial(material, 0));
    }
}
