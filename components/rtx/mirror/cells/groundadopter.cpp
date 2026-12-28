#include "groundadopter.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

#include <osg/Matrixd>
#include <osg/Vec3d>

#include <components/rtx/containers/runs.hpp>
#include <components/rtx/image/alpharange.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/scene/placementkey.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/worldtransform.hpp>
#include <components/rtx/shaders/scene.h>

namespace Rtx
{
    GroundFlattening GroundAdopter::flatteningOf(
        const osg::Vec2i& cell, const Material& ground, const WorldAround& around)
    {
        if (ground.mLayers.mCount <= 1)
            return GroundFlattening::None;

        return inActiveGrid(cell, around.mActiveGrid) ? GroundFlattening::Undetailed : GroundFlattening::Every;
    }

    void GroundAdopter::adopt(const PreparedGround& ground, const osg::Vec2i& cell, HeldGround& stands,
        const WorldAround& around, ExtractionStats& stats)
    {
        assert(!stands.mStands && "a ground adopted over one still held");
        if (!ground.mStands)
            return;

        stands.mStands = true;
        mLayerScratch.clear();
        bool mapped = false;

        // The heights every layer with one spans together, which bound the march through the stack's summed
        // relief: the material's relief, as a surface's is its normal map's. The material's and not each
        // layer's, since the march reads the stack's sum and nothing reads a layer's alone.
        std::optional<AlphaRange> relief;
        for (const PreparedLayer& layer : ground.mLayers)
        {
            MaterialLayer row = layer.mRow;

            // A table with no room left names the neutral texel: the device reads a layer's slot
            // with no test, as it reads a material's diffuse.
            const TextureIndex slot
                = mScene.textures().add(layer.mPath, layer.mImage.get(), TextureWrap::Repeat, TextureEncoding::Colour);
            row.mDiffuse = slot != sNoRow ? slot.at() : Shaders::TEXTURE_NEUTRAL;

            // A normal map tiles with the diffuse; one the table has no room for is no normal map,
            // and the layer keeps the chunk's normal and its own coordinates.
            const TextureIndex normal = layer.mNormalPath.empty()
                ? sNoRow
                : mScene.textures().add(
                      layer.mNormalPath, layer.mNormalImage.get(), TextureWrap::Repeat, TextureEncoding::Normal);
            if (normal != sNoRow)
            {
                row.mNormal = normal.at();
                if (layer.mRelief.has_value())
                {
                    row.mFlags |= Shaders::LAYER_PARALLAX;
                    relief = relief.has_value() ? AlphaRange{ .mLow = std::min(relief->mLow, layer.mRelief->mLow),
                        .mHigh = std::max(relief->mHigh, layer.mRelief->mHigh) }
                                                : *layer.mRelief;
                }
            }

            // A `_diffusespec` is an authored albedo and its roughness (`Shaders::LAYER_AUTHORED`).
            if (layer.mDiffuseSpec)
                row.mFlags |= Shaders::LAYER_AUTHORED;

            mapped = mapped || row.mNormal != Shaders::NO_TEXTURE || row.mFlags != 0;

            // The row keeps no count: `maskOf` reads the grid's area back, so the run
            // the table hands out has to be exactly that long, which the reader asserts as it reads.
            if (!layer.mWeights.empty())
            {
                const Run mask = mScene.materials().addMask(layer.mWeights.in(std::span<const float>(ground.mWeights)));
                assert(mask.mCount == row.mMaskWidth * row.mMaskHeight && "a mask run that is not its grid's area");
                row.mMaskOffset = mask.mOffset;
            }

            mLayerScratch.push_back(row);
        }
        stands.mStood.mTransform = WorldTransform(osg::Matrixd::translate(osg::Vec3d(ground.mOrigin)));
        stands.mStood.mKey = placementKeyOf(PlacementKeyKind::Ground,
            { std::bit_cast<std::uint32_t>(cell.x()), std::bit_cast<std::uint32_t>(cell.y()) });

        Material material;
        material.mKind = MaterialKind::Terrain;

        // Stated here, because the ground is nobody's node. Every other material reads its
        // mode off a state set `NifOsg` described, and this one is stood off the land records —
        // where `Terrain::ChunkManager` states the same thing for the rasterizer's chunks.
        material.mVertexColour = VertexColour::Tint;
        material.mLayersMapped = mapped;
        material.mRelief = relief;
        if (!mLayerScratch.empty())
            material.mLayers = mScene.materials().addLayers(mLayerScratch);
        material.mFlatten = flatteningOf(cell, material, around);
        stands.mStood.mMaterial = mScene.addMaterial(material);

        // A heightfield is neither a sheet nor closed, and no fold is needed to say so.
        stands.mStood.mMesh = mScene.addMesh(ground.mesh());

        // Held on the scene, because no drawable and no state set will ever name them:
        // `letGo` is what lets go.
        stands.mMeshHold = mScene.holdMesh(stands.mStood.mMesh, HoldTier::Kept);
        stands.mMaterialHold = mScene.holdMaterial(stands.mStood.mMaterial, HoldTier::Kept);

        ++stats.mMeshesAdded;
        ++stats.mMaterialsAdded;
    }

    void GroundAdopter::retier(HeldGround& ground, const HoldTier tier)
    {
        if (!ground.mStands || ground.mMeshHold.getTier() == tier)
            return;
        assert(ground.mMaterialHold.getTier() == ground.mMeshHold.getTier() && "a ground held at two tiers");

        MeshHold mesh = mScene.holdMesh(ground.mStood.mMesh, tier);
        MaterialHold material = mScene.holdMaterial(ground.mStood.mMaterial, tier);
        mScene.drop(std::move(ground.mMeshHold));
        mScene.drop(std::move(ground.mMaterialHold));
        ground.mMeshHold = std::move(mesh);
        ground.mMaterialHold = std::move(material);
    }

    void GroundAdopter::letGo(HeldGround& ground)
    {
        assert(ground.mStands && "a ground let go that stands nothing");
        assert(!ground.mStood.isStanding() && "a ground let go with its placement still standing");

        // The ring's own holds, the last on the ground's rows once its placement went.
        mScene.drop(std::move(ground.mMeshHold));
        mScene.drop(std::move(ground.mMaterialHold));
        ground.reuse();
    }
}
