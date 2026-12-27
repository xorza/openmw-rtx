#pragma once

#include <cstdint>
#include <set>
#include <type_traits>

#include <osg/MatrixTransform>
#include <osg/Texture2D>
#include <osg/observer_ptr>
#include <osgParticle/ParticleProcessor>

#include <components/nif/controller.hpp>
#include <components/nif/data.hpp>
#include <components/resource/heldbytes.hpp>
#include <components/sceneutil/keyframe.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/nodecallback.hpp>
#include <components/sceneutil/statesetupdater.hpp>

#include "matrixtransform.hpp"
#include "pathinterpolator.hpp"
#include "valueinterpolator.hpp"

namespace SceneUtil
{
    class CopyOp;
    class Material;
}

namespace NifOsg
{
    class ControllerFunction : public SceneUtil::ControllerFunction
    {
    private:
        float mFrequency;
        float mPhase;
        float mStartTime;
        float mStopTime;
        Nif::NiTimeController::ExtrapolationMode mExtrapolationMode;

    public:
        explicit ControllerFunction(const Nif::NiTimeController* ctrl);

        float calculate(float value) const override;

        float getMaximum() const override;
    };

    class GeomMorpherController : public SceneUtil::Controller,
                                  public SceneUtil::NodeCallback<GeomMorpherController, SceneUtil::MorphGeometry*>,
                                  public Resource::HeldBytes
    {
    public:
        explicit GeomMorpherController(const Nif::NiGeomMorpherController* ctrl);
        GeomMorpherController();
        GeomMorpherController(const GeomMorpherController& copy, const osg::CopyOp& copyop);

        META_Object(NifOsg, GeomMorpherController)

        void operator()(SceneUtil::MorphGeometry*, osg::NodeVisitor*);

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;

    private:
        std::vector<FloatInterpolator> mKeyFrames;
        std::vector<float> mWeights;
    };

#ifdef _MSC_VER
#pragma warning(push)
    /*
     * Warning C4250: 'NifOsg::KeyframeController': inherits 'osg::Callback::osg::Callback::asCallback' via dominance,
     * there is no way to solved this if an object must inherit from both osg::Object and osg::Callback
     */
#pragma warning(disable : 4250)
#endif
    class KeyframeController : public SceneUtil::KeyframeController,
                               public SceneUtil::NodeCallback<KeyframeController, NifOsg::MatrixTransform*>,
                               public Resource::HeldBytes
    {
    public:
        KeyframeController();
        KeyframeController(const KeyframeController& copy, const osg::CopyOp& copyop);
        explicit KeyframeController(const Nif::NiKeyframeController* keyctrl);

        META_Object(NifOsg, KeyframeController)

        osg::Vec3f getTranslation(float time) const override;
        osg::Callback* getAsCallback() override { return this; }

        KfTransform getCurrentTransformation(osg::NodeVisitor* nv) override;

        void operator()(NifOsg::MatrixTransform*, osg::NodeVisitor*);

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;

    private:
        QuaternionInterpolator mRotations;

        FloatInterpolator mXRotations;
        FloatInterpolator mYRotations;
        FloatInterpolator mZRotations;

        Vec3Interpolator mTranslations;
        FloatInterpolator mScales;

        PathInterpolator mPath;

        Nif::NiKeyframeData::AxisOrder mAxisOrder{ Nif::NiKeyframeData::AxisOrder::Order_XYZ };

        osg::Quat getXYZRotation(float time) const;
    };
#ifdef _MSC_VER
#pragma warning(pop)
#endif

    class UVController : public SceneUtil::StateSetUpdater, public SceneUtil::Controller, public Resource::HeldBytes
    {
    public:
        UVController() = default;
        UVController(const UVController&, const osg::CopyOp&);
        UVController(const Nif::NiUVData* data, const std::set<std::uint32_t>& textureUnits);

        META_Object(NifOsg, UVController)

        void setDefaults(osg::StateSet* stateset) override;
        void apply(osg::StateSet* stateset, osg::NodeVisitor* nv) override;

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;

    private:
        FloatInterpolator mUTrans;
        FloatInterpolator mVTrans;
        FloatInterpolator mUScale;
        FloatInterpolator mVScale;
        std::set<std::uint32_t> mTextureUnits;
    };

    class VisController : public SceneUtil::NodeCallback<VisController>,
                          public SceneUtil::Controller,
                          public Resource::HeldBytes
    {
    private:
        std::shared_ptr<std::vector<std::pair<float, bool>>> mData;
        BoolInterpolator mInterpolator;
        std::uint32_t mMask{ 0u };

        bool calculate(float time) const;

    public:
        VisController(const Nif::NiVisController* ctrl, std::uint32_t mask);
        VisController();
        VisController(const VisController& copy, const osg::CopyOp& copyop);

        META_Object(NifOsg, VisController)

        void operator()(osg::Node* node, osg::NodeVisitor* nv);

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;
    };

    class RollController : public SceneUtil::NodeCallback<RollController, osg::MatrixTransform*>,
                           public SceneUtil::Controller,
                           public Resource::HeldBytes
    {
    private:
        FloatInterpolator mData;
        double mStartingTime{ 0 };

    public:
        explicit RollController(const Nif::NiRollController* ctrl);
        RollController() = default;
        RollController(const RollController& copy, const osg::CopyOp& copyop);

        void operator()(osg::MatrixTransform* node, osg::NodeVisitor* nv);

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;

        META_Object(NifOsg, RollController)
    };

    class AlphaController : public SceneUtil::StateSetUpdater, public SceneUtil::Controller, public Resource::HeldBytes
    {
    private:
        FloatInterpolator mData;

    public:
        explicit AlphaController(const Nif::NiAlphaController* ctrl);
        AlphaController();
        AlphaController(const AlphaController& copy, const osg::CopyOp& copyop);

        void setDefaults(osg::StateSet* stateset) override;

        void apply(osg::StateSet* stateset, osg::NodeVisitor* nv) override;

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;

        META_Object(NifOsg, AlphaController)
    };

    class MaterialColorController : public SceneUtil::StateSetUpdater,
                                    public SceneUtil::Controller,
                                    public Resource::HeldBytes
    {
    public:
        MaterialColorController(const Nif::NiMaterialColorController* ctrl, const SceneUtil::Material* baseMaterial);
        MaterialColorController();
        MaterialColorController(const MaterialColorController& copy, const osg::CopyOp& copyop);

        META_Object(NifOsg, MaterialColorController)

        void setDefaults(osg::StateSet* stateset) override;

        void apply(osg::StateSet* stateset, osg::NodeVisitor* nv) override;

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;

    private:
        Vec3Interpolator mData;
        Nif::NiMaterialColorController::TargetColor mTargetColor{
            Nif::NiMaterialColorController::TargetColor::Ambient
        };
        osg::ref_ptr<const SceneUtil::Material> mBaseMaterial;
    };

    class FlipController : public SceneUtil::StateSetUpdater, public SceneUtil::Controller, public Resource::HeldBytes
    {
    private:
        std::int32_t mTexSlot{ 0 };
        float mDelta{ 0.f };
        std::vector<osg::ref_ptr<osg::Texture2D>> mTextures;
        FloatInterpolator mData;

    public:
        FlipController(const Nif::NiFlipController* ctrl, const std::vector<osg::ref_ptr<osg::Texture2D>>& textures);
        FlipController(std::int32_t texSlot, float delta, const std::vector<osg::ref_ptr<osg::Texture2D>>& textures);
        FlipController() = default;
        FlipController(const FlipController& copy, const osg::CopyOp& copyop);

        META_Object(NifOsg, FlipController)

        std::vector<osg::ref_ptr<osg::Texture2D>>& getTextures() { return mTextures; }
        std::int32_t getTexSlot() const { return mTexSlot; }

        void apply(osg::StateSet* stateset, osg::NodeVisitor* nv) override;

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;
    };

    class ParticleSystemController
        : public SceneUtil::NodeCallback<ParticleSystemController, osgParticle::ParticleProcessor*>,
          public SceneUtil::Controller
    {
    public:
        explicit ParticleSystemController(const Nif::NiParticleSystemController* ctrl);
        ParticleSystemController() = default;
        ParticleSystemController(const ParticleSystemController& copy, const osg::CopyOp& copyop);

        META_Object(NifOsg, ParticleSystemController)

        void operator()(osgParticle::ParticleProcessor* node, osg::NodeVisitor* nv);

    private:
        float mEmitStart{ 0.f };
        float mEmitStop{ 0.f };
    };

    class PathController : public SceneUtil::NodeCallback<PathController, NifOsg::MatrixTransform*>,
                           public SceneUtil::Controller,
                           public Resource::HeldBytes
    {
    public:
        explicit PathController(const Nif::NiPathController* ctrl);
        PathController() = default;
        PathController(const PathController& copy, const osg::CopyOp& copyop);

        META_Object(NifOsg, PathController)

        void operator()(NifOsg::MatrixTransform*, osg::NodeVisitor*);

        std::uint64_t getHeldBytes(Resource::SeenBlocks& seen) const override;

    private:
        PathInterpolator mPath;
    };

    class LookAtController : public SceneUtil::NodeCallback<LookAtController, NifOsg::MatrixTransform*>,
                             public SceneUtil::Controller
    {
    public:
        explicit LookAtController(const Nif::NiLookAtController& ctrl);
        LookAtController() = default;
        LookAtController(const LookAtController& copy, const osg::CopyOp& copyop);

        META_Object(NifOsg, LookAtController)

        void operator()(NifOsg::MatrixTransform*, osg::NodeVisitor*);

        void setTarget(osg::Group* target);

        void remapTargets(const SceneUtil::CopyOp& copyop) override;

    private:
        std::uint16_t mFlags{ 0 };
        osg::observer_ptr<osg::Group> mTarget;
    };

}
