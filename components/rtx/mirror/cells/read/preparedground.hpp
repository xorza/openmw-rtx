#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <osg/BoundingBox>
#include <osg/Image>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <components/rtx/containers/runs.hpp>
#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/image/alpharange.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/packedstreams.hpp>
#include <components/rtx/scene/uvdensity.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    /// One ground texture a cell's land names, and the weights that place it.
    struct PreparedLayer
    {
        /// The tiling ground texture: the path the land names it by, and its image, opened on the reader's thread
        /// or null where the file does not read — a layer the texture table stands in for. **Held by the layer
        /// and no longer than the cell is lent**: the texture table's row holds the image from the adoption on, and
        /// the image manager's cache answers one object a file for as long as either does, where a reading lent a
        /// cell and given back by the frame was a fourth stream of returns for the same hold.
        VFS::Path::Normalized mPath;
        osg::ref_ptr<const osg::Image> mImage;

        /// The same for the layer's normal map as the storage found it beside the diffuse (`_nh`
        /// before `_n`): an empty path and no image where there is none.
        VFS::Path::Normalized mNormalPath;
        osg::ref_ptr<const osg::Image> mNormalImage;

        /// Whether the land asks that map for a height, which it carries only where its format has room for one
        /// (`carriesHeight`).
        bool mParallax = false;

        /// Where that normal map's alpha is a height — an `_nh` the storage found, and `carriesHeight` —
        /// the heights it spans (`alphaRange`), and nothing where it is no height.
        std::optional<AlphaRange> mRelief{};

        /// Whether the storage swapped `_diffusespec` in for the diffuse. What its alpha means is
        /// the layout's to say, and the placer is what knows the layout.
        bool mDiffuseSpec = false;

        /// Into `PreparedGround::mWeights`. An empty run is a layer covering the whole cell.
        Run mWeights;

        /// The scene's row as far as the land record fills it — the grid and the two transforms —
        /// so adopting a layer copies one value and writes the two slots the scene hands out,
        /// `mDiffuse` and `mMaskOffset`. Starts as `wholeLayer`.
        MaterialLayer mRow = wholeLayer();
    };

    /// One cell's ground, read off the land records on a thread that is not the frame's. A cell
    /// and not a chunk: the content's own 65 × 65 grid shares its edge rows with its neighbours, so
    /// two cells meet vertex for vertex whatever the eye does.
    struct PreparedGround
    {
        /// False where the land names no ground at all, which stands nothing.
        bool mStands = false;

        /// The cell's centre in world units, which the positions are relative to.
        osg::Vec3f mOrigin;

        /// Packed as the scene takes them (`PackedMesh`), on the reader's thread.
        std::vector<osg::Vec3f> mPositions;
        std::vector<std::uint32_t> mNormals;

        /// The land's own per-vertex colour, in linear light — `VCLR`, painted over two thirds of
        /// Morrowind's exterior vertices. White for a cell with no land record.
        std::vector<Shaders::GpuVertexColour> mColours;

        /// The reader's own, shared by every cell of one shape: a grid's corners and its
        /// triangulation are the same for every cell.
        std::span<const osg::Vec2f> mTexCoords;
        std::span<const std::uint32_t> mIndices;

        osg::BoundingBoxf mBounds;
        UvDensity mUvDensity{};
        MeshKey mKey;

        /// What `mIndices` are filed under, the reader's own as they are: digested once a shape.
        MeshKey mSharedIndexKey;

        std::vector<PreparedLayer> mLayers;

        /// Every layer's weights end to end, row by row.
        std::vector<float> mWeights;

        /// Makes room for the next cell, keeping what the buffers grew.
        void reuse()
        {
            reuseKeeping(*this, &PreparedGround::mPositions, &PreparedGround::mNormals, &PreparedGround::mColours,
                &PreparedGround::mLayers, &PreparedGround::mWeights);
        }

        /// The ground as the scene takes it, its indices the run every cell of one shape shares; the key as made, or
        /// as `keyOf` makes it of this.
        PackedMesh mesh() const
        {
            return PackedMesh{ .mPositions = mPositions,
                .mNormals = mNormals,
                .mTexCoords = mTexCoords,
                .mColours = mColours,
                .mIndices = mIndices,
                .mSharedIndexKey = mSharedIndexKey,
                .mBounds = mBounds,
                .mUvDensity = mUvDensity,
                .mKey = mKey };
        }
    };
}
