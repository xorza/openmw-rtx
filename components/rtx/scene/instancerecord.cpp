#include "instancerecord.hpp"

#include <cstddef>
#include <cstdint>

#include <osg/Matrixd>
#include <osg/Vec4f>

#include <components/misc/worldposition.hpp>
#include <components/rtx/common/finite.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/skinning.h>

#include "foldedshape.hpp"
#include "material.hpp"
#include "mesh.hpp"
#include "placementtable.hpp"

namespace Rtx
{
    namespace
    {
        /// The motion of something that has not moved, written out rather than built from a matrix.
        constexpr Transform3x4 sStillTransform{
            { { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f } } }
        };

        Transform3x4 inverseOf(const osg::Matrixf& transform)
        {
            const osg::Matrixf inverse(osg::Matrixd::inverse(osg::Matrixd(transform)));
            return isFinite(inverse) ? toTransform3x4(inverse) : Transform3x4{};
        }

        /// `transform` with its translation taken `drop` units down the world's up axis.
        WorldTransform loweredBy(const WorldTransform& transform, float drop)
        {
            WorldTransform lowered = transform;
            lowered.setTrans(lowered.getTrans() - osg::Vec3d(0.0, 0.0, double{ drop }));
            return lowered;
        }
    }

    Transform3x4 toTransform3x4(const osg::Matrixf& matrix)
    {
        Transform3x4 result{};
        for (std::int32_t row = 0; row < 3; ++row)
        {
            std::array<float, 4>& into = result.mRows[static_cast<std::size_t>(row)];
            for (std::int32_t column = 0; column < 4; ++column)
                into[static_cast<std::size_t>(column)] = matrix(column, row);
        }
        return result;
    }

    Shaders::GpuBone toGpuBone(const osg::Matrixf& matrix)
    {
        const Transform3x4 rows = toTransform3x4(matrix);

        Shaders::GpuBone bone;
        for (std::size_t row = 0; row < 3; ++row)
            bone.mRows[row]
                = osg::Vec4f(rows.mRows[row][0], rows.mRows[row][1], rows.mRows[row][2], rows.mRows[row][3]);

        return bone;
    }

    namespace
    {
        /// Whether `placement` turns space inside out: a negative determinant of its linear part.
        bool mirrors(const osg::Matrixf& placement)
        {
            const auto at = [&](std::int32_t row, std::int32_t column) { return double{ placement(row, column) }; };
            const double determinant = at(0, 0) * (at(1, 1) * at(2, 2) - at(1, 2) * at(2, 1))
                - at(0, 1) * (at(1, 0) * at(2, 2) - at(1, 2) * at(2, 0))
                + at(0, 2) * (at(1, 0) * at(2, 1) - at(1, 1) * at(2, 0));
            return determinant < 0.0;
        }

        /// The row for `slot` as it stands, still: the motion is the frame's question and is asked
        /// afterwards.
        InstanceRecord recordOf(const SceneDesc& scene, const PlacementIndex slot)
        {
            if (!scene.placements().isPlaced(slot))
                return InstanceRecord{};

            const PlacementRow& row = scene.placements().getRows()[slot];
            const MeshInstance& instance = row.mInstance;

            const Material::Traversed& worn = row.mWorn;
            const PlacedTraversal traversed = worn.placedAt(instance.mOpacity);
            const bool water = worn.mKind == MaterialKind::Water;
            const FoldedShape& shape = scene.meshes().getRows()[instance.mMesh].mShape;

            // Here because this is the one funnel every water surface reaches the device through;
            // `WATER_TIE_BREAK` says why the sea is dropped at all. On the placement rather than the
            // mesh, so it holds however the surface was authored. **And about the corner nearest it**, the one
            // place a placement leaves the world's doubles for a row's floats.
            const WorldTransform stands
                = water ? loweredBy(instance.mTransform, Shaders::WATER_TIE_BREAK) : instance.mTransform;
            const SceneOrigin about = SceneOrigin::nearest(stands.getTrans());
            const osg::Matrixf placement = about.about(stands);

            const std::uint32_t kind = water ? Shaders::MASK_WATER : classBit(instance.mClass);

            return InstanceRecord{
                .mAbout = about,
                .mTransform = toTransform3x4(placement),
                .mInverse = inverseOf(placement),
                .mMotion = sStillTransform,
                .mMesh = instance.mMesh,
                .mMaterial = instance.mMaterial,
                .mOpacity = instance.mOpacity,
                .mKind = worn.mKind,
                .mClass = kind,
                .mKey = instance.mKey,
                // **A medium carries the medium bit alone**, so traversal hands it to the two rays
                // that sum it and to none of the rays that walked past it. `InstanceRecord::mMask`
                // says why. **And an additive surface its own bit and no other**: nothing that
                // shades, shadows or bounces casts with it, so such a surface is met by the one
                // query that gathers what adds and by nothing else — which is what the rasterizer's
                // shadow-casting masks say of a magic effect too. Both keep their class in `mClass`,
                // which the walks that gather them test against the camera's.
                .mMask = traversed.mAdditive ? Shaders::MASK_ADDITIVE
                    : traversed.mMedium      ? Shaders::MASK_MEDIUM
                                             : kind,

                .mCutout = traversed.mCutout,
                .mTranslucent = traversed.mTranslucent,
                .mAdditive = traversed.mAdditive,
                .mTwoSided = worn.mTwoSided || shape.mFolded || shape.mPocketed,
                .mFlipFacing = instance.mClockwise != mirrors(placement),
                .mLampBody = instance.mLampBody,
                .mPlaced = true,
            };
        }

        /// Gives `record` the motion of a slot that stood somewhere else last frame, and leaves a
        /// slot that stood where it stands still. The inverse is taken here and never on the
        /// device, which would do it a million times a frame. Built from the placements the scene
        /// gave rather than the dropped ones: `inverse(current) * previous` cancels a translation
        /// applied to both, while the placement carries no rotation, which the sea's does not.
        void moveRecord(const SceneDesc& scene, const PlacementIndex slot, InstanceRecord& record)
        {
            if (!scene.placements().isPlaced(slot))
                return;

            const PlacementRow& row = scene.placements().getRows()[slot];
            const MeshInstance& instance = row.mInstance;

            // A slot can be on the list without having moved — just placed or faded — and keeps the identity
            // outright: `inverse(T) * T` is a few ulps of its coordinates, which is drift under a static surface.
            if (row.mPrevious == instance.mTransform)
                return;

            // Water's step along its own plane is not motion — `InstanceRecord::mMotion` says why.
            // Reported, the sea's cell-long step would send every water pixel's history a cell away
            // for a frame, and the upscaler would blend whatever it found there into the water.
            WorldTransform previous = row.mPrevious;
            if (row.mWorn.mKind == MaterialKind::Water)
            {
                const Misc::WorldPosition& now = instance.mTransform.getTrans();
                previous.setTrans(Misc::WorldPosition(now.x(), now.y(), previous.getTrans().z()));
                if (previous == instance.mTransform)
                    return;
            }

            // A part shrunk to a scale of nought has no inverse, and no motion to report: what OSG's
            // inverse gives it is NaN, which is a history fetched from nowhere. **About the row's corner, as
            // the point a shader carries through it is, and in doubles, rounded once**: where the placement
            // stands cancels there and not against a coordinate six figures long.
            const SceneOrigin& about = record.mAbout;
            const osg::Matrixf motion(
                osg::Matrixd::inverse(about.aboutWide(instance.mTransform)) * about.aboutWide(previous));
            if (isFinite(motion))
                record.mMotion = toTransform3x4(motion);
        }
    }

    void makeInstanceRecords(const SceneDesc& scene, RowVector<InstanceRecord, PlacementIndex>& records)
    {
        // Resized and not cleared: `clear` plus `resize` writes the whole array twice, which at a
        // hundred bytes a slot over fifty thousand slots is five megabytes of pointless stores. The
        // buffer is the caller's and keeps its size between scenes.
        const std::size_t slots = scene.placements().getRows().size();
        records.resize(slots);

        for (const PlacementIndex slot : everyRow<PlacementIndex>(slots))
            records[slot] = recordOf(scene, slot);

        for (const PlacementIndex slot : scene.placements().getMoved())
            moveRecord(scene, slot, records[slot]);
    }

    void updateInstanceRecords(const SceneDesc& scene, RowVector<InstanceRecord, PlacementIndex>& records,
        std::vector<PlacementIndex>& changed)
    {
        records.resize(scene.placements().getRows().size());
        changed.clear();
        changed.reserve(scene.placements().getSettled().size() + scene.placements().getMoved().size());

        // A slot that moved again since it settled is in both lists, and is the moved list's: the
        // pass that gives it its motion is the one that writes it, once.
        for (const PlacementIndex slot : scene.placements().getSettled())
        {
            if (scene.placements().isMoved(slot))
                continue;

            records[slot] = recordOf(scene, slot);
            changed.push_back(slot);
        }

        for (const PlacementIndex slot : scene.placements().getMoved())
        {
            records[slot] = recordOf(scene, slot);
            moveRecord(scene, slot, records[slot]);
            changed.push_back(slot);
        }
    }
}
