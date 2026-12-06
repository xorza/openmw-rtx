#include "groundreader.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <osg/Array>
#include <osg/GL>
#include <osg/Image>
#include <osg/PrimitiveSet>
#include <osg/Vec3f>
#include <osg/Vec4ub>
#include <osg/ref_ptr>

#include <components/esm/exteriorcelllocation.hpp>
#include <components/esm/util.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/scene/packedstreams.hpp>
#include <components/rtx/scene/uvdensity.hpp>
#include <components/rtx/shaders/tangent.h>

#include "cellworld.hpp"

namespace Rtx
{
    namespace
    {
        /// The weights of one blend map, as floats in row order, appended to `weights`.
        /// `ESMTerrain` builds these as one byte per texel in `GL_ALPHA`, which is read along the
        /// row; any other format is a mod's or a test's and asks `getColor` per texel, which is
        /// also what the fast path is checked against.
        void readMask(const osg::Image& image, std::vector<float>& weights)
        {
            if (image.getPixelFormat() == GL_ALPHA && image.getDataType() == GL_UNSIGNED_BYTE)
            {
                // The reciprocal and not a divide, because that is `getColor`'s own arithmetic.
                // The two disagree in the last place for 126 of the 256 byte values, and a weight is
                // what a cell's ground is blended by and what its composite is baked from — so a
                // divide here would move the picture by a bit and the scene digests with it.
                constexpr float perByte = 1.0f / 255.0f;

                for (std::int32_t row = 0; row < image.t(); ++row)
                {
                    const std::uint8_t* along = image.data(0, static_cast<std::uint32_t>(row));
                    for (std::int32_t column = 0; column < image.s(); ++column)
                        weights.push_back(static_cast<float>(along[column]) * perByte);
                }
                return;
            }

            for (std::int32_t row = 0; row < image.t(); ++row)
                for (std::int32_t column = 0; column < image.s(); ++column)
                    weights.push_back(
                        image.getColor(static_cast<std::uint32_t>(column), static_cast<std::uint32_t>(row)).a());
        }
    }

    GroundReader::GroundReader(Terrain::Storage& storage, const ESM::RefId worldspace)
        : mStorage(storage)
        , mWorldspace(worldspace)
        , mCellSize(storage.getCellWorldSize(worldspace))
        , mVerts(static_cast<std::size_t>(storage.getCellVertices(worldspace)))
        , mTileCount(storage.getTextureTileCount(1.0f, worldspace))
        , mEsm4(ESM::isEsm4Ext(worldspace))
    {
        Terrain::BufferCache buffers;
        copyGrid(buffers, static_cast<std::uint32_t>(mVerts), mGridIndices, mGridCorners);
        copyGrid(buffers, 2, mQuadIndices, mQuadCorners);
        mGridIndexKey = sharedIndexKeyOf(mGridIndices);
        mQuadIndexKey = sharedIndexKeyOf(mQuadIndices);
    }

    osg::Vec4f GroundReader::diffuseTransform(const std::int32_t tileCount)
    {
        const auto tiles = static_cast<float>(tileCount);
        return osg::Vec4f(tiles, tiles, 0.0f, 0.0f);
    }

    osg::Vec4f GroundReader::maskTransform(const std::int32_t tileCount)
    {
        const auto tiles = static_cast<float>(tileCount);
        const float scale = tiles / (tiles + 1.0f);
        const float nudge = 1.0f / tiles / 4.0f;

        // `T(0.5) · S(scale) · T(-0.5) · T(nudge, -nudge)` applied to a row vector, which is the
        // order `preMult` composes them in there: the nudge first, then the scale about the centre.
        return osg::Vec4f(scale, scale, (nudge - 0.5f) * scale + 0.5f, (-nudge - 0.5f) * scale + 0.5f);
    }

    void GroundReader::copyGrid(Terrain::BufferCache& buffers, const std::uint32_t verts,
        std::vector<std::uint32_t>& indices, std::vector<osg::Vec2f>& corners)
    {
        // The rasterizer's own triangles and corners, with no stitching flags: a vertex is
        // `col * verts + row`, which is the order `fillVertexBuffers` writes them in, and the
        // diamond alternates which diagonal a quad is split along — so a slope is cut the way the
        // game cuts it, from the one place that says how.
        const osg::ref_ptr<osg::DrawElements> triangles = buffers.getIndexBuffer(verts, 0);
        indices.clear();
        indices.reserve(triangles->getNumIndices());
        for (std::uint32_t at = 0; at < triangles->getNumIndices(); ++at)
            indices.push_back(triangles->index(at));

        const osg::ref_ptr<osg::Vec2Array> uvs = buffers.getUVBuffer(verts);
        corners.assign(uvs->begin(), uvs->end());
    }

    void GroundReader::read(const osg::Vec2i& cell, PreparedGround& into)
    {
        // Emptied before anything can return: what the layers report is this cell's, and a cell
        // that stands nothing has none.
        mBlendmaps.clear();
        mLayerInfos.clear();

        const osg::Vec2f centre(static_cast<float>(cell.x()) + 0.5f, static_cast<float>(cell.y()) + 0.5f);
        into.mOrigin = osg::Vec3f(centre.x() * mCellSize, centre.y() * mCellSize, 0.0f);

        const ESM::ExteriorCellLocation location(cell.x(), cell.y(), mWorldspace);
        if (mStorage.hasData(location))
        {
            mStorage.fillVertexBuffers(0, 1.0f, centre, mWorldspace, *mPositions, *mNormals, *mColours);
            assert(mPositions->size() == mVerts * mVerts);

            into.mPositions.assign(mPositions->begin(), mPositions->end());
            into.mNormals.reserve(mNormals->size());
            for (const osg::Vec3f& normal : *mNormals)
                into.mNormals.push_back(Shaders::packNormal(normal));
            into.mTexCoords = mGridCorners;
            into.mIndices = mGridIndices;
            into.mSharedIndexKey = mGridIndexKey;

            // Decoded here, because a hit interpolates between two of these. The land stores a
            // byte a channel and the trace works in light, and the two orders do not agree: a
            // vertex at 116 beside one at 255 meets at 201 in light and at 186 in bytes. The alpha
            // the storage writes is 255 at every vertex, because `VCLR` holds three channels.
            into.mColours.reserve(mColours->size());
            for (const osg::Vec4ub& colour : *mColours)
                into.mColours.push_back(packColour(decodeColour(colour)));
        }
        else
        {
            // A cell with no land record is a plane at the default height, which is four corners
            // and not a grid, so every cell of the reach has a bed under its sea. An ESM4 world has
            // no default height: `fillVertexBuffers` zeroes the positions there.
            if (mEsm4)
                return;

            const float height = mStorage.getHeightAt(into.mOrigin, mWorldspace);
            for (const osg::Vec2f& corner : mQuadCorners)
            {
                into.mPositions.emplace_back((corner.x() - 0.5f) * mCellSize, (corner.y() - 0.5f) * mCellSize, height);
                into.mNormals.push_back(Shaders::packNormal(osg::Vec3f(0.0f, 0.0f, 1.0f)));

                // A cell with no record carries no `VCLR`, and white is what tints nothing.
                into.mColours.push_back(packColour(osg::Vec3f(1.0f, 1.0f, 1.0f)));
            }

            into.mTexCoords = mQuadCorners;
            into.mIndices = mQuadIndices;
            into.mSharedIndexKey = mQuadIndexKey;
        }

        // Bounded and keyed here, on the reader's thread, and not where the frame adopts it.
        for (const osg::Vec3f& position : into.mPositions)
            into.mBounds.expandBy(position);
        into.mUvDensity = uvDensityOf(into.mPositions, into.mTexCoords, {}, into.mIndices);
        into.mKey = keyOf(into.mesh());

        into.mStands = true;

        // The layers as the chunk manager reads them, one blend map per ground type where there
        // is more than one, and none where a single type covers the cell.
        mStorage.getBlendmaps(1.0f, centre, mBlendmaps, mLayerInfos, mWorldspace);
        assert(mBlendmaps.empty() || mBlendmaps.size() == mLayerInfos.size());

        for (std::size_t index = 0; index < mLayerInfos.size(); ++index)
        {
            PreparedLayer& layer = into.mLayers.emplace_back();
            layer.mPath = std::move(mLayerInfos[index].mDiffuseMap);
            layer.mRow.mDiffuseTransform = diffuseTransform(mTileCount);
            layer.mDiffuseSpec = mLayerInfos[index].mSpecular;

            // Found by the storage as the rasterizer's chunks find theirs, under
            // `auto use terrain normal maps`, and read at the diffuse's own coordinates.
            if (!mLayerInfos[index].mNormalMap.empty())
            {
                layer.mNormalPath = std::move(mLayerInfos[index].mNormalMap);
                layer.mParallax = mLayerInfos[index].mParallax;
            }

            if (!mBlendmaps.empty() && mBlendmaps[index] != nullptr)
            {
                const osg::Image& mask = *mBlendmaps[index];
                layer.mWeights.mOffset = static_cast<std::uint32_t>(into.mWeights.size());
                readMask(mask, into.mWeights);
                layer.mWeights.mCount = static_cast<std::uint32_t>(into.mWeights.size()) - layer.mWeights.mOffset;
                layer.mRow.mMaskWidth = static_cast<std::uint32_t>(mask.s());
                layer.mRow.mMaskHeight = static_cast<std::uint32_t>(mask.t());
                assert(layer.mWeights.mCount == layer.mRow.mMaskWidth * layer.mRow.mMaskHeight
                    && "a mask read to a length that is not its grid's area");

                // An ESM4 blend map is sampled as it stands: `createPasses` attaches no matrix
                // for one, and the row keeps the identity it started with.
                if (!mEsm4)
                    layer.mRow.mMaskTransform = maskTransform(mTileCount);
            }
        }
    }
}
