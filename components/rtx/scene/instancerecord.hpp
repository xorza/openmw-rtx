#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include <osg/Matrixf>

#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/rowvector.hpp>
#include <components/rtx/shaders/skinning.h>

#include "material.hpp"
#include "scenedesc.hpp"

namespace Rtx
{
    /// An affine transform as three rows of four, translation in the last column — the shape an
    /// instance descriptor wants, where OSG's translation is the last *row*. Getting that wrong
    /// mirrors the world about its diagonal, so the conversion happens once, here.
    struct Transform3x4
    {
        std::array<std::array<float, 4>, 3> mRows;

        bool operator==(const Transform3x4& other) const = default;
    };

    Transform3x4 toTransform3x4(const osg::Matrixf& matrix);

    /// A bone's pose as the skinning kernel reads it: the same three rows, packed once here so a bone
    /// and an instance's motion cannot disagree about which way round a matrix goes.
    Shaders::GpuBone toGpuBone(const osg::Matrixf& matrix);

    /// One row of the top-level acceleration structure, with every decision already taken: which
    /// rays may see a surface and whether traversal has to stop are answers about Morrowind's
    /// content and not about an API.
    struct InstanceRecord
    {
        /// The corner the row is laid about: the one nearest where the placement stands (`SceneOrigin::nearest`).
        ///
        /// **Its own and not the scene's** (`docs/architecture.md`, "A row is laid about the corner nearest its
        /// own place"): a row is then what its placement is, whatever corner the eye stands by, and a frame that
        /// takes another origin writes no row. The device takes the scene's corner off this one where it reads
        /// the row (`GpuInstance::mTile`).
        SceneOrigin mAbout;

        /// The mesh's own space to the row's: the placement about `mAbout` (`SceneOrigin::about`).
        Transform3x4 mTransform{};

        /// The row's space to the mesh's own: `mTransform`'s inverse, taken in double and rounded once,
        /// which every hit on the instance is resolved through (`GpuInstance::mToObject`). Nought for
        /// a placement shrunk to a scale of nought, which has no inverse and no area a ray can meet.
        Transform3x4 mInverse{};

        /// The row's space to where in it the surface this instance shows stood on the previous frame:
        /// `inverse(current) * previous`, both about `mAbout`, so the shader multiplies once. The identity
        /// outright where the surface did not move, so a static world produces motion that is bit-exactly
        /// zero.
        ///
        /// **Water's is its plane's alone** — its height and its turn. A water surface is shaded off
        /// its world position, so a placement stepping along its own plane moves nothing a pixel
        /// shows; the sea does that a cell at a time as the player's cell changes.
        Transform3x4 mMotion{};

        /// The mesh whose bottom-level structure this places.
        MeshIndex mMesh = sNoRow;

        /// The material it wears, `sNoRow` for none, and how much of it the game shows — the
        /// placement's own, carried here so a row a backend writes has one source for all of it.
        MaterialIndex mMaterial = sNoRow;
        float mOpacity = 1.0f;

        /// What shading a hit on this instance takes — the material's own kind, carried on the
        /// placement so that traversal hands it back with the hit instead of the shading reading a
        /// material row.
        MaterialKind mKind = MaterialKind::Surface;

        /// What the placement is to a camera's cull mask: the class bit `InstanceClass` gives it,
        /// `MASK_WATER` for water, or `MASK_ADDITIVE` for a surface that adds.
        std::uint32_t mClass = 0;

        /// `MeshInstance::mKey`, which `GpuInstance::mClass` carries its half of (`INSTANCE_KEY_BITS`).
        std::uint32_t mKey = 0;

        /// Which rays meet it in traversal: `mClass`, or `MASK_MEDIUM` alone for a medium.
        ///
        /// **Water's own bit** is what lets a shadow ray pass straight through it, or every shallow in
        /// the game goes black. **An additive surface's** is met by no shading ray. **A medium's** is
        /// met only by the rays that sum it, `passageAsk` and `mediumAlong`: every other ray would
        /// walk past it after a cutout test and a row load apiece, and the sum's own rays ask
        /// `GpuInstance::mClass` for the class the structure's mask no longer carries.
        std::uint32_t mMask = 0;

        /// Whether traversal must stop and ask the shader whether a hit is a hole. Without it the
        /// geometry's own opaque flag stands, traversal commits the first triangle it meets, and a
        /// canopy stays the rectangle it was painted on. `PlacedTraversal::mCutout`: false for a
        /// translucent placement, which is stopped for anyway.
        bool mCutout = false;

        /// Whether traversal must stop and ask the shader how much of a hit there is — separate
        /// from `mCutout`, which asks whether there is anything at the hit at all.
        /// `PlacedTraversal::mTranslucent`.
        bool mTranslucent = false;

        /// Whether this adds to the frame and covers nothing, which is built non-opaque so the
        /// one query that casts for it walks every crossing, and counted for that query to know
        /// whether to run.
        bool mAdditive = false;

        /// Whether both faces of this placement are drawn, so that a ray that draws may not cull
        /// it — `facingFor`. Morrowind states it two ways and either is enough: the content turns
        /// `GL_CULL_FACE` off, which is `Material::mTwoSided`, or it models the shape's back, which
        /// the fold took away — a twin, `FoldedShape::mFolded`, or a pocket's wall,
        /// `FoldedShape::mPocketed`.
        bool mTwoSided = false;

        /// Whether traversal shows the face its winding calls the back: `MeshInstance::mClockwise`
        /// unless the placement mirrors, which turns it round again.
        ///
        /// **The rasterizer reads the winding on the screen and traversal in the mesh's own space**,
        /// so a placement of a negative determinant turns the rasterizer's front round and leaves
        /// traversal's alone. One rule covers both: flipped = clockwise XOR mirrored. A skinned
        /// mesh, whose mirror is in the skin and not in the placement, is flipped too.
        bool mFlipFacing = false;

        /// Whether the placement is the model of a light that gives light
        /// (`MeshInstance::mLampBody`), which `GpuInstance::mClass` carries as
        /// `INSTANCE_LAMP_BODY` and `mMask` never does.
        bool mLampBody = false;

        /// Whether the slot this record sits in holds a placement. Records are addressed by slot
        /// and slots have gaps, because a slot index is what a hit reads back.
        bool mPlaced = false;

        bool operator==(const InstanceRecord& other) const = default;
    };

    /// Fills `records` with one row per slot the scene holds, in slot order — a record with
    /// `mPlaced` false is a gap to be skipped and never renumbered away. An out-parameter refilled
    /// in place.
    void makeInstanceRecords(const SceneDesc& scene, RowVector<InstanceRecord, PlacementIndex>& records);

    /// Rewrites the rows of the slots the scene says changed — `getMoved` and `getSettled` — leaves
    /// every other row as the last call left it, and names in `changed` every slot it wrote. A
    /// nine-by-nine exterior is fifty thousand matrix inverses, and a frame changes a hundred. The
    /// one place the scene's change lists are read, so every table a frame writes derives from one
    /// answer. `records` must be what `makeInstanceRecords` filled, grown here where the scene
    /// grew; `changed` is cleared and refilled.
    void updateInstanceRecords(const SceneDesc& scene, RowVector<InstanceRecord, PlacementIndex>& records,
        std::vector<PlacementIndex>& changed);
}
