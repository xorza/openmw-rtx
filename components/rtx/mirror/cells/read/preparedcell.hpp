#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <osg/Matrixf>
#include <osg/Vec2i>
#include <osg/Vec3f>

#include <components/esm3/refnum.hpp>
#include <components/misc/convert.hpp>
#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/sceneutil/lightcommon.hpp>
#include <components/terrain/pagedcellref.hpp>

#include "preparedground.hpp"

namespace Rtx
{
    struct PreparedModel;

    /// Where a reference stands, as the content places it or the game holds it now: what a clone's
    /// transform is composed of (`transformOf`).
    struct ReferencePlace
    {
        osg::Vec3f mPosition;

        /// About x, y and z, in radians, as `ESM::Position::rot` holds it.
        osg::Vec3f mRotation;

        float mScale = 1.0f;
    };

    /// The reference's own space to the world's, composed as the game composes the transform it
    /// stands a clone under: translated, rotated, then scaled.
    inline osg::Matrixf transformOf(const ReferencePlace& place)
    {
        const float rotation[3] = { place.mRotation.x(), place.mRotation.y(), place.mRotation.z() };

        osg::Matrixf transform;
        transform.preMultTranslate(place.mPosition);
        transform.preMultRotate(Misc::Convert::makeOsgQuat(rotation));
        transform.preMultScale(osg::Vec3f(place.mScale, place.mScale, place.mScale));
        return transform;
    }

    /// One reference a prepared cell stands: which of the cell's models, where, and how big.
    struct PreparedRef
    {
        /// Into `PreparedCell::mModels`.
        std::uint32_t mModel = 0;

        ESM::RefNum mRefNum;

        /// The reference's own space to the world's — position, rotation and scale, composed as
        /// the game composes them for the transform it stands a clone under.
        osg::Matrixf mTransform;

        /// The model's radius at the reference's scale, which the size rule reads, and infinite
        /// for a model that emits and for a lamp whose light is carried: a lit window is a point of light
        /// long after it is a pixel, and the size rule measures a surface by what it covers of the
        /// screen.
        float mRadius = 0.0f;

        /// The gate the game decides its standing by — `Terrain::PagedCellRef::mGate`.
        std::uint32_t mGate = Terrain::sNoGate;

        /// Whether the reference is a lamp that gives light, so its model is a lamp body
        /// (`MeshInstance::mLampBody`).
        bool mLampBody = false;
    };

    /// One `LIGH` reference a cell stands: where it stands and what its record says. The record
    /// and not a light, because a light is a function of the hour — a flame flickers — and the
    /// frame builds one from this every walk (`Rtx::makeLight`).
    struct PreparedLight
    {
        /// The model's `AttachLight` node in the model's own space, which is where the game attaches
        /// the light (`SceneUtil::addLight`), and the origin for a model with none; and the
        /// reference's transform, which stands it in the world.
        osg::Vec3f mAnchor;
        osg::Matrixf mTransform;

        ESM::RefNum mRefNum;

        /// The gate the game decides its standing by — `Terrain::PagedCellRef::mGate`.
        std::uint32_t mGate = Terrain::sNoGate;

        SceneUtil::LightCommon mRecord;

        /// Whether the lamp's model holds nothing drawn, as the game marks the light it hangs on one
        /// (`SceneUtil::isEmptyOfBody`): a lamp with no body (`Shaders::LIGHT_BODILESS`).
        bool mBodiless = false;

        /// How wide what glows in the model is, in the model's own space (`SceneUtil::glowRadiusOf`), where it says:
        /// as it stands in the world, the widest source the lamp's shadows open to.
        std::optional<float> mGlowRadius = std::nullopt;
    };

    /// What a thread hands the frame for one cell: its ground, the references that page, reduced
    /// the way the content files stack, the models they name, and the lights the paging never
    /// draws. Owned by the reader and lent to the frame, as a model is.
    struct PreparedCell : Lent
    {
        osg::Vec2i mCell;

        PreparedGround mGround;

        /// Every model the references name, once each.
        std::vector<PreparedModel*> mModels;

        std::vector<PreparedRef> mRefs;

        /// The `LIGH` references whose record casts where it is placed, whether or not the statics
        /// were read — `CellStreamer` says why the ring stands lamps at all.
        std::vector<PreparedLight> mLights;

        /// The models and the lamps of the cell this renderer cannot take, which only the frame's
        /// thread reports.
        std::vector<Refusal> mRefusals;

        /// What reading the cell computed from the content on the reader's thread: the models it
        /// read the first time, which a model named again does not cost.
        ContentStats mPreprocessed;

        void reuse()
        {
            reuseKeeping(*this, &PreparedCell::mGround, &PreparedCell::mModels, &PreparedCell::mRefs,
                &PreparedCell::mLights, &PreparedCell::mRefusals);
        }
    };
}
