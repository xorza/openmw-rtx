#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <osg/Camera>
#include <osg/FrameBufferObject>
#include <osg/Group>
#include <osg/Texture2D>
#include <osgViewer/Viewer>

#include <components/debug/debuglog.hpp>
#include <components/fx/stateupdater.hpp>
#include <components/fx/technique.hpp>
#include <components/misc/strings/algorithm.hpp>

#include "opaqueblit.hpp"
#include "pingpongcanvas.hpp"
#include "transparentpass.hpp"

namespace osgViewer
{
    class Viewer;
}

namespace Stereo
{
    class MultiviewFramebuffer;
}

namespace VFS
{
    class Manager;
}

namespace SceneUtil
{
    class LightManager;
}

namespace Shader
{
    class ShaderManager;
}

namespace MWRender
{
    class RenderingManager;
    class SkyManager;
    class Water;
    class PingPongCull;
    class PingPongCanvas;
    class TransparentDepthBinCallback;
    class DistortionCallback;

    class PostProcessor : public osg::Group
    {
    public:
        using FBOArray = std::array<osg::ref_ptr<osg::FrameBufferObject>, 6>;
        using TextureArray = std::array<osg::ref_ptr<osg::Texture>, 7>;
        using TechniqueList = std::vector<std::shared_ptr<Fx::Technique>>;

        enum TextureIndex
        {
            Tex_Scene,
            Tex_Scene_LDR,
            Tex_Depth,
            Tex_OpaqueDepth,
            Tex_Normal,
            Tex_Distortion,
            Tex_OpaqueColor,
        };

        enum FBOIndex
        {
            FBO_Primary,
            FBO_Multisample,
            FBO_FirstPerson,
            FBO_OpaqueDepth,
            FBO_Intercept,
            FBO_Distortion,
        };

        enum TextureUnits
        {
            Unit_LastShader = 0,
            Unit_LastPass,
            Unit_Depth,
            Unit_EyeAdaptation,
            Unit_Normals,
            Unit_Distortion,
            Unit_NextFree
        };

        enum Status
        {
            Status_Error,
            Status_Toggled,
            Status_Unchanged
        };

        PostProcessor(RenderingManager& rendering, osgViewer::Viewer* viewer, osg::Group* rootNode,
            const VFS::Manager* vfs, SceneUtil::LightManager& lights, SkyManager& sky);

        ~PostProcessor() override;
        PostProcessor(const PostProcessor&) = delete;
        PostProcessor& operator=(const PostProcessor&) = delete;

        void setupTransparentBin(const Water* water);

        void traverse(osg::NodeVisitor& nv) override;

        void releaseGLObjects(osg::State* state) const override;

        osg::ref_ptr<osg::FrameBufferObject> getFbo(FBOIndex index, std::uint32_t frameId)
        {
            return mFbos[frameId][index];
        }

        osg::ref_ptr<osg::Texture> getTexture(TextureIndex index, std::uint32_t frameId)
        {
            return mTextures[frameId][index];
        }

        osg::ref_ptr<osg::FrameBufferObject> getPrimaryFbo(std::uint32_t frameId)
        {
            return mFbos[frameId][FBO_Multisample] ? mFbos[frameId][FBO_Multisample] : mFbos[frameId][FBO_Primary];
        }

        osg::ref_ptr<osg::Camera> getHUDCamera() { return mHUDCamera; }

        osg::ref_ptr<Fx::StateUpdater> getStateUpdater() { return mStateUpdater; }

        const TechniqueList& getTechniques() { return mTechniques; }

        const TechniqueList& getTemplates() const { return mTemplates; }

        const auto& getTechniqueFiles() const { return mTechniqueFiles; }

        void resize();

        Status enableTechnique(
            const std::shared_ptr<Fx::Technique>& technique, std::optional<std::int32_t> location = std::nullopt);

        Status disableTechnique(const std::shared_ptr<Fx::Technique>& technique, bool dirty = true);

        bool getSupportsNormalsRT() const { return mNormalsSupported; }

        template <class T>
        void setUniform(const std::shared_ptr<Fx::Technique>& technique, const std::string& name, const T& value)
        {
            if (!isEnabled())
                return;

            auto it = technique->findUniform(name);

            if (it == technique->getUniformMap().end())
                return;

            if ((*it)->mStatic)
            {
                Log(Debug::Warning) << "Attempting to set a configration variable [" << name << "] as a uniform";
                return;
            }

            (*it)->setValue(value);
        }

        std::optional<std::size_t> getUniformSize(
            const std::shared_ptr<Fx::Technique>& technique, const std::string& name)
        {
            auto it = technique->findUniform(name);

            if (it == technique->getUniformMap().end())
                return std::nullopt;

            return (*it)->getNumElements();
        }

        bool isTechniqueEnabled(const std::shared_ptr<Fx::Technique>& technique) const;

        void setExteriorFlag(bool exterior) { mExteriorFlag = exterior; }

        void setUnderwaterFlag(bool underwater) { mUnderwater = underwater; }

        void toggleMode();

        std::shared_ptr<Fx::Technique> loadTechnique(VFS::Path::NormalizedView path, bool loadNextFrame = false);
        std::shared_ptr<Fx::Technique> loadTechnique(std::string_view name, bool loadNextFrame = false);

        TechniqueList getChain();

        bool isEnabled() const { return mUsePostProcessing; }

        void disable();

        void enable();

        void setRenderTargetSize(std::int32_t width, std::int32_t height)
        {
            mWidth = width;
            mHeight = height;
        }

        /// Where the last pass draws: the frame the renderer presents scaled, or the window where null.
        void setOutput(osg::ref_ptr<osg::FrameBufferObject> output) { mOutput = std::move(output); }

        /// `[Video] gamma`, which the canvas's last draw into the output applies.
        void setGamma(float gamma) { mInverseGamma = 1.0f / gamma; }

        void disableDynamicShaders();

        std::int32_t renderWidth() const;
        std::int32_t renderHeight() const;

        void triggerShaderReload();

        bool mEnableLiveReload = false;

        void loadChain();
        void saveChain();

    private:
        void populateTechniqueFiles();

        std::size_t frame() const { return mViewer->getFrameStamp()->getFrameNumber(); }

        void createObjectsForFrame(std::size_t frameId);

        void dirtyTechniques(bool dirtyAttachments = false);

        void update(std::size_t frameId);

        void reloadIfRequired();

        void updateLiveReload();

        void cull(std::uint32_t frameId, osgUtil::CullVisitor* cv);

        osg::ref_ptr<osg::Group> mRootNode;
        osg::ref_ptr<osg::Camera> mHUDCamera;

        std::array<TextureArray, 2> mTextures;
        std::array<FBOArray, 2> mFbos;

        TechniqueList mTechniques;
        TechniqueList mTemplates;
        TechniqueList mQueuedTemplates;
        TechniqueList mInternalTechniques;

        std::unordered_set<VFS::Path::Normalized, VFS::Path::Hash, std::equal_to<>> mTechniqueFiles;

        RenderingManager& mRendering;
        SceneUtil::LightManager& mLights;
        SkyManager& mSky;
        osgViewer::Viewer* mViewer;
        const VFS::Manager* mVFS;

        std::size_t mDirtyFrameId = 0;
        std::size_t mLastFrameNumber = 0;
        double mLastSimulationTime = 0.0;

        bool mDirty = false;
        bool mReload = true;
        bool mTriggerShaderReload = false;
        bool mUsePostProcessing = false;
        osg::ref_ptr<osg::FrameBufferObject> mOutput;
        float mInverseGamma = 1.0f;

        bool mUBO = false;
        bool mHDR = false;
        bool mNormals = false;
        bool mUnderwater = false;
        bool mPassLights = false;
        bool mPrevNormals = false;
        bool mExteriorFlag = false;
        bool mNormalsSupported = false;
        bool mPrevPassLights = false;

        std::int32_t mGLSLVersion;
        std::int32_t mWidth;
        std::int32_t mHeight;
        std::int32_t mSamples;

        osg::ref_ptr<Fx::StateUpdater> mStateUpdater;
        osg::ref_ptr<PingPongCull> mPingPongCull;
        std::array<osg::ref_ptr<PingPongCanvas>, 2> mCanvases;
        osg::ref_ptr<TransparentDepthBinCallback> mTransparentDepthPostPass;
        osg::ref_ptr<OpaqueColorBinCallback> mOpaqueColorResolve;
        osg::ref_ptr<DistortionCallback> mDistortionCallback;

        Fx::DispatchArray mTemplateData;
    };
}
