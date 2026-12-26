#include "renderingmanager.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include <osg/Camera>
#include <osg/ComputeBoundsVisitor>
#include <osg/FrameStamp>
#include <osg/Group>
#include <osg/Image>
#include <osg/Matrix>
#include <osg/Stats>
#include <osgDB/Registry>
#include <osgUtil/LineSegmentIntersector>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/actorutil.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <apps/openmw/mwworld/groundcoverstore.hpp>
#include <apps/openmw/mwworld/scene.hpp>
#include <apps/openmw/mwworld/weather.hpp>
#include <components/debug/debugdraw.hpp>
#include <components/debug/debuglog.hpp>
#include <components/detournavigator/navigator.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadland.hpp>
#include <components/misc/resourcehelpers.hpp>
#include <components/nifosg/nifloader.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/resource/keyframemanager.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/sceneutil/cullsafeboundsvisitor.hpp>
#include <components/sceneutil/depth.hpp>
#include <components/sceneutil/lightmanager.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/positionattitudetransform.hpp>
#include <components/sceneutil/shadow.hpp>
#include <components/sceneutil/stableidentity.hpp>
#include <components/sceneutil/stateupdater.hpp>
#include <components/sceneutil/texmat.hpp>
#include <components/sceneutil/userdata.hpp>
#include <components/sceneutil/workqueue.hpp>
#include <components/sceneutil/writescene.hpp>
#include <components/settings/values.hpp>
#include <components/sky/sundisc.hpp>
#include <components/sptosg/sptloader.hpp>
#include <components/terrain/quadtreeworld.hpp>
#include <components/terrain/terraingrid.hpp>

#include "actorspaths.hpp"
#include "camera.hpp"
#include "characterpreview.hpp"
#include "effectmanager.hpp"
#include "fogmanager.hpp"
#include "groundcover.hpp"
#include "localmap.hpp"
#include "navmesh.hpp"
#include "npcanimation.hpp"
#include "objectpaging.hpp"
#include "pathgrid.hpp"
#include "postprocessor.hpp"
#include "recastmesh.hpp"
#include "renderer.hpp"
#include "ripplerules.hpp"
#include "sky.hpp"
#include "skystate.hpp"
#include "terrainsettings.hpp"
#include "terrainstorage.hpp"
#include "util.hpp"
#include "vismask.hpp"
#include "water.hpp"

namespace MWRender
{
    namespace
    {
        class PreloadCommonAssetsWorkItem : public SceneUtil::WorkItem
        {
        public:
            explicit PreloadCommonAssetsWorkItem(Resource::ResourceSystem* resourceSystem)
                : mResourceSystem(resourceSystem)
            {
            }

            void doWork() override
            {
                try
                {
                    for (const VFS::Path::Normalized& v : mModels)
                        mResourceSystem->getSceneManager()->getTemplate(v);
                    for (const VFS::Path::Normalized& v : mTextures)
                        mResourceSystem->getImageManager()->getImage(v);
                    for (const VFS::Path::Normalized& v : mKeyframes)
                        mResourceSystem->getKeyframeManager()->get(v);
                }
                catch (const std::exception& e)
                {
                    Log(Debug::Warning) << "Failed to preload common assets: " << e.what();
                }
            }

            std::vector<VFS::Path::Normalized> mModels;
            std::vector<VFS::Path::Normalized> mTextures;
            std::vector<VFS::Path::Normalized> mKeyframes;

        private:
            Resource::ResourceSystem* mResourceSystem;
        };
    }

    RenderingManager::RenderingManager(Renderer& renderer, osg::ref_ptr<osg::Group> rootNode,
        Resource::ResourceSystem* resourceSystem, const std::shared_ptr<SceneUtil::WorkQueue>& workQueue,
        DetourNavigator::Navigator& navigator, const MWWorld::GroundcoverStore& groundcoverStore,
        SceneUtil::UnrefQueue& unrefQueue)
        : mRenderer(renderer)
        , mRootNode(std::move(std::move(rootNode)))
        , mResourceSystem(resourceSystem)
        , mWorkQueue(workQueue)
        , mNavigator(navigator)
        , mNightEyeFactor(0.f)
        // TODO: Near clip should not need to be bounded like this, but too small values break OSG shadow calculations
        // CPU-side. See issue: #6072
        , mNearClip(Settings::camera().mNearClip)
        , mViewDistance(Settings::camera().mViewingDistance)
        , mFieldOfViewOverridden(false)
        , mFieldOfViewOverride(0.f)
        , mFieldOfView(Settings::camera().mFieldOfView)
        , mFirstPersonFieldOfView(Settings::camera().mFirstPersonFieldOfView)
        , mGroundCoverStore(groundcoverStore)
    {
        resourceSystem->getSceneManager()->setParticleSystemMask(MWRender::Mask_ParticleSystem);

        osg::ref_ptr<osg::Group> sceneRoot = mRenderer.createSceneRoot();
        mSceneRoot = sceneRoot;
        sceneRoot->setNodeMask(Mask_Scene);
        sceneRoot->setName("Scene Root");

        mNavMesh = std::make_unique<NavMesh>(mRootNode, mWorkQueue, Settings::navigator().mEnableNavMeshRender,
            Settings::navigator().mNavMeshRenderMode);
        mActorsPaths = std::make_unique<ActorsPaths>(mRootNode, Settings::navigator().mEnableAgentsPathsRender);
        mRecastMesh = std::make_unique<RecastMesh>(mRootNode, Settings::navigator().mEnableRecastMeshRender);
        mPathgrid = std::make_unique<Pathgrid>(mRootNode);

        mObjects = std::make_unique<Objects>(mResourceSystem, sceneRoot, unrefQueue);

        mResourceSystem->getSceneManager()->setIncrementalCompileOperation(mRenderer.getCompileOperation());

        mEffectManager = std::make_unique<EffectManager>(sceneRoot, mResourceSystem);

        mTerrainStorage = makeTerrainStorage(*mResourceSystem);

        mGround = &getGround(ESM::Cell::sDefaultWorldspaceId);
        mTerrain = &mGround->getTerrain();

        mSunLight = std::make_shared<SceneUtil::Light>();
        mSunLight->setDiffuse(osg::Vec4f(0, 0, 0, 1));
        mSunLight->setAmbient(osg::Vec4f(0, 0, 0, 1));
        mSunLight->setSpecular(osg::Vec4f(0, 0, 0, 0));
        mSunLight->setConstantAttenuation(1.f);

        mPrecipitation
            = std::make_unique<Precipitation>(sceneRoot, &mRenderer.getCamera(), resourceSystem->getSceneManager());

        mAttachment = mRenderer.attachWorld(*this, *mRootNode, unrefQueue);

        mCamera = std::make_unique<Camera>(&mRenderer.getCamera());

        osg::ref_ptr<SceneUtil::Material> defaultMat(new SceneUtil::Material);
        defaultMat->updateStateSet(sceneRoot->getOrCreateStateSet());
        sceneRoot->getOrCreateStateSet()->setAttribute(defaultMat);

        mFog = std::make_unique<FogManager>();

        auto mask = ~(Mask_UpdateVisitor | Mask_SimpleWater);
        mRenderer.setViewMask(mask);
        NifOsg::Loader::setHiddenNodeMask(Mask_UpdateVisitor);
        NifOsg::Loader::setIntersectionDisabledNodeMask(Mask_Effect);
        NifOsg::Loader::setSoftEffectEnabled(Settings::shaders().mSoftParticles);
        SptOsg::Loader::setBillboardNodeMask(Mask_Billboard);

        updateProjectionMatrix();
    }

    RenderingManager::~RenderingManager()
    {
        mAttachment.reset();

        // let background loading thread finish before we delete anything else
        mWorkQueue = nullptr;
    }

    osgUtil::IncrementalCompileOperation* RenderingManager::getIncrementalCompileOperation()
    {
        return mRenderer.getCompileOperation();
    }

    MWRender::Objects& RenderingManager::getObjects()
    {
        return *mObjects.get();
    }

    Resource::ResourceSystem* RenderingManager::getResourceSystem()
    {
        return mResourceSystem;
    }

    std::unique_ptr<InventoryPreview> RenderingManager::createInventoryPreview(const MWWorld::Ptr& character)
    {
        return std::make_unique<InventoryPreview>(mRenderer, mResourceSystem, character);
    }

    std::unique_ptr<RaceSelectionPreview> RenderingManager::createRaceSelectionPreview()
    {
        return std::make_unique<RaceSelectionPreview>(mRenderer, mResourceSystem);
    }

    std::unique_ptr<LocalMap> RenderingManager::createLocalMap()
    {
        return std::make_unique<LocalMap>(mRenderer, *mSceneRoot, *mTerrainStorage);
    }

    const std::shared_ptr<SceneUtil::WorkQueue>& RenderingManager::getWorkQueue() const
    {
        return mWorkQueue;
    }

    Terrain::World* RenderingManager::getTerrain()
    {
        return mTerrain;
    }

    void RenderingManager::preloadCommonAssets(const MWWorld::WeatherStore& weathers)
    {
        auto workItem = std::make_shared<PreloadCommonAssetsWorkItem>(mResourceSystem);
        for (const MWWorld::Weather* weather : weathers)
        {
            if (!weather->mParticleEffect.empty())
                workItem->mModels.push_back(weather->mParticleEffect);
        }
        mPrecipitation->listAssetsToPreload(workItem->mModels, workItem->mTextures);
        mRenderer.listAssetsToPreload(workItem->mModels, workItem->mTextures);

        workItem->mModels.push_back(Settings::models().mXbaseanim);
        workItem->mModels.push_back(Settings::models().mXbaseanim1st);
        workItem->mModels.push_back(Settings::models().mXbaseanimfemale);
        workItem->mModels.push_back(Settings::models().mXargonianswimkna);

        workItem->mKeyframes.push_back(Settings::models().mXbaseanimkf);
        workItem->mKeyframes.push_back(Settings::models().mXbaseanim1stkf);
        workItem->mKeyframes.push_back(Settings::models().mXbaseanimfemalekf);
        workItem->mKeyframes.push_back(Settings::models().mXargonianswimknakf);

        const VFS::Manager* vfs = mResourceSystem->getVFS();
        const auto defaultLandTexture = Misc::ResourceHelpers::correctTexturePath(ESM::Land::sDefaultTexture, *vfs);
        workItem->mTextures.emplace_back(defaultLandTexture);

        mWorkQueue->addWorkItem(std::move(workItem));
    }

    double RenderingManager::getReferenceTime() const
    {
        return mRenderer.getFrameStamp().getReferenceTime();
    }

    osg::Group* RenderingManager::getSceneRoot()
    {
        return mSceneRoot.get();
    }

    osg::Group& RenderingManager::getPrecipitationRoot()
    {
        return mPrecipitation->getRoot();
    }

    void RenderingManager::setNightEyeFactor(float factor)
    {
        if (factor != mNightEyeFactor)
        {
            mNightEyeFactor = factor;
            updateAmbient();
        }
    }

    void RenderingManager::setAmbientColour(const osg::Vec4f& colour)
    {
        mAmbientColor = colour;
        updateAmbient();
    }

    void RenderingManager::skySetMoonColour(bool red)
    {
        mFrame.setMoonRed(red);
    }

    void RenderingManager::configureAmbient(const MWWorld::Cell& cell)
    {
        bool isInterior = !cell.isExterior() && !cell.isQuasiExterior();
        bool needsAdjusting = false;
        needsAdjusting = isInterior && (!Settings::shaders().mClassicFalloff || Settings::shaders().mClusteredLighting);

        osg::Vec4f ambient = SceneUtil::colourFromRGB(cell.getMood().mAmbiantColor);

        if (needsAdjusting)
        {
            constexpr float pR = 0.2126f;
            constexpr float pG = 0.7152f;
            constexpr float pB = 0.0722f;

            // we already work in linear RGB so no conversions are needed for the luminosity function
            float relativeLuminance = pR * ambient.r() + pG * ambient.g() + pB * ambient.b();
            const float minimumAmbientLuminance = Settings::shaders().mMinimumInteriorBrightness;
            if (relativeLuminance < minimumAmbientLuminance)
            {
                // brighten ambient so it reaches the minimum threshold but no more, we want to mess with content data
                // as least we can
                if (ambient.r() == 0.f && ambient.g() == 0.f && ambient.b() == 0.f)
                    ambient = osg::Vec4(
                        minimumAmbientLuminance, minimumAmbientLuminance, minimumAmbientLuminance, ambient.a());
                else
                    ambient *= minimumAmbientLuminance / relativeLuminance;
            }
        }

        setAmbientColour(ambient);

        osg::Vec4f diffuse = SceneUtil::colourFromRGB(cell.getMood().mDirectionalColor);

        setSunColour(diffuse, diffuse, 0.f);
        // This is total nonsense but it's what Morrowind uses
        static const osg::Vec4f interiorSunPos
            = osg::Vec4f(-1.f, osg::DegreesToRadians(45.f), osg::DegreesToRadians(45.f), 0.f);
        mSunLight->setPosition(interiorSunPos);
    }

    void RenderingManager::setSunColour(const osg::Vec4f& diffuse, const osg::Vec4f& specular, float sunVis)
    {
        // need to wrap this in a StateUpdater?
        mSunLight->setDiffuse(diffuse);
        mSunLight->setSpecular(osg::Vec4f(specular.x(), specular.y(), specular.z(), specular.w() * sunVis));

        mFrame.setSunVisibility(sunVis);
    }

    const osg::Vec4f& RenderingManager::getSunLightPosition() const
    {
        return mSunLight->getPosition();
    }

    void RenderingManager::setSunDirection(const osg::Vec3f& direction)
    {
        const osg::Vec3f position = Sky::sunDiscPosition(direction);

        // The sun is not always synchronized with the sunlight because reasons
        const osg::Vec3f sunlightPos = Settings::shaders().mMatchSunlightToSun ? position : -direction;
        // need to wrap this in a StateUpdater?
        mSunLight->setPosition(osg::Vec4f(sunlightPos, 0.f));
    }

    void RenderingManager::addCell(const MWWorld::CellStore* store)
    {
        mPathgrid->addCell(store);

        mRenderer.addCell(store);

        if (store->getCell()->isExterior())
        {
            enableTerrain(true, store->getCell()->getWorldSpace());
            mTerrain->loadCell(store->getCell()->getGridX(), store->getCell()->getGridY());
        }
    }
    void RenderingManager::removeCell(const MWWorld::CellStore* store)
    {
        mPathgrid->removeCell(store);
        mActorsPaths->removeCell(store);
        mObjects->removeCell(store);

        if (store->getCell()->isExterior())
        {
            getGround(store->getCell()->getWorldSpace())
                .getTerrain()
                .unloadCell(store->getCell()->getGridX(), store->getCell()->getGridY());
        }

        mRenderer.removeCell(store);
        mFrame.getWakes().removeCell(*store, MWBase::Environment::get().getWorld()->getPlayerPtr());
    }

    void RenderingManager::enableTerrain(bool enable, ESM::RefId worldspace)
    {
        if (enable)
        {
            Ground& newGround = getGround(worldspace);
            if (&newGround != mGround)
            {
                mTerrain->enable(false);
                mGround = &newGround;
                mTerrain = &mGround->getTerrain();
            }
        }
        mTerrain->enable(enable);
    }

    void RenderingManager::setSkyEnabled(bool enabled)
    {
        mPrecipitation->setEnabled(enabled);
        mFrame.setSkyShown(enabled);
    }

    bool RenderingManager::toggleBorders()
    {
        bool borders = !mTerrain->getBordersVisible();
        mTerrain->setBordersVisible(borders);
        return borders;
    }

    bool RenderingManager::toggleRenderMode(RenderMode mode)
    {
        if (mode == Render_CollisionDebug || mode == Render_Pathgrid)
            return mPathgrid->toggleRenderMode(mode);
        // Each branch states its own case, kept apart to be read and changed as its own.
        // NOLINTBEGIN(bugprone-branch-clone)
        else if (mode == Render_Wireframe)
            return mRenderer.toggleRenderMode(mode);
        else if (mode == Render_Water)
            return mFrame.getWater().mToggled = !mFrame.getWater().mToggled;
        else if (mode == Render_Scene)
        {
            // Asked of the renderer, because a cull mask is only the rasterizer's way of saying it
            return mRenderer.toggleRenderMode(mode);
        }
        // NOLINTEND(bugprone-branch-clone)
        else if (mode == Render_NavMesh)
        {
            return mNavMesh->toggle();
        }
        else if (mode == Render_ActorsPaths)
        {
            return mActorsPaths->toggle();
        }
        else if (mode == Render_RecastMesh)
        {
            return mRecastMesh->toggle();
        }
        return false;
    }

    void RenderingManager::configureFog(const MWWorld::Cell& cell)
    {
        mFog->configure(mViewDistance, cell);
    }

    void RenderingManager::configureFog(
        float fogDepth, float underwaterFog, float dlFactor, float dlOffset, const osg::Vec4f& color)
    {
        mFog->configure(mViewDistance, fogDepth, underwaterFog, dlFactor, dlOffset, color);
    }

    void RenderingManager::update(float dt, bool paused)
    {
        reportStats();

        // Fed the weather where the sky manager was fed it upstream: every update the weather ran,
        // paused or not, and before the particles step.
        const SkyState& sky = MWBase::Environment::get().getWorld()->getSkyState();
        if (sky.mWeatherRan)
            mPrecipitation->setWeather(sky);

        if (!paused)
        {
            mEffectManager->update(dt);
            mPrecipitation->update();
        }

        mFrame.setStep(dt, paused);

        updateNavMesh();
        updateRecastMesh();

        if (mUpdateProjectionMatrix || mRenderer.getPresentation().mFrame != mProjectedFrame)
        {
            mUpdateProjectionMatrix = false;
            updateProjectionMatrix();
        }
        mCamera->update(dt, paused);
    }

    EyeState RenderingManager::describeEye() const
    {
        return EyeState{
            .mNearClip = mNearClip,
            .mViewDistance = mViewDistance,
            .mScriptViewDistance
            = mViewDistance != Settings::camera().mViewingDistance ? std::optional<float>(mViewDistance) : std::nullopt,
            .mFieldOfView = getFieldOfView(),
            .mArmsFieldOfView = mFirstPersonFieldOfView,
        };
    }

    FrameSources RenderingManager::frameSources()
    {
        return FrameSources{
            .mScene = *mSceneRoot,
            .mWhen = mRenderer.getFrameStamp(),
            .mSun = *mSunLight,
            .mAmbientBeforeNightEye = mAmbientColor,
            .mFog = *mFog,
            .mEyePosition = Misc::WorldPosition(mCamera->getPosition()),
            .mPrecipitation = *mPrecipitation,
            .mTerrain = *mTerrain,
            .mObjectStorage = mObjectStorage,
            .mEye = describeEye(),
            .mSimulation = readSimulation(),
        };
    }

    void RenderingManager::describeFrame()
    {
        // A strike on a world nothing shows rings no water once it is shown again.
        if (!mRenderer.isWorldShown())
            mFrame.getWakes().dropStrikes();
        const MWBase::World& world = *MWBase::Environment::get().getWorld();
        mRenderer.describeFrame(
            mFrame.describe(frameSources(), [&](const MWWorld::ConstPtr& actor) { return isWading(world, actor); }));
    }

    void RenderingManager::standWhole(
        const WorldChange change, const MWWorld::CellStore& destination, const Misc::WorldPosition& position)
    {
        assert(MWBase::Environment::get().getWorld()->isCellExterior() == destination.isExterior()
            && "the scene stands in the cell its change arrived in");
        mRenderer.standWhole(mFrame.describeStill(frameSources(), placeOf(*destination.getCell())),
            WorldChanged{ .mChange = change, .mPosition = position },
            *MWBase::Environment::get().getWindowManager()->getLoadingScreen());
    }

    void RenderingManager::renderFrame()
    {
        // **Where the eye is, told to the precipitation before the draw**, so the underwater
        // switch that freezes the rain reads this frame's eye and not the point a traversal last
        // left. Here and not in `describeFrame`, because `Camera::updateCamera` writes the view
        // matrix from the update traversal, which runs between the two.
        const osg::Camera& camera = mRenderer.getCamera();
        mPrecipitation->setViewPoint(camera.getInverseViewMatrix().getTrans());

        mRenderer.renderFrame(mFrame.get());
        mFrame.frameDrawn();
    }

    void RenderingManager::notifyJumped(const MWWorld::Ptr& ptr)
    {
        if (const osg::Node* node = ptr.getRefData().getBaseNode())
            mFrame.noteJumped(*node);
    }

    void RenderingManager::updatePlayerPtr(const MWWorld::Ptr& ptr)
    {
        if (mPlayerAnimation.get())
        {
            setupPlayer(ptr);
            mPlayerAnimation->updatePtr(ptr);
        }
        mCamera->attachTo(ptr);
    }

    void RenderingManager::removePlayer(const MWWorld::Ptr& player)
    {
        mFrame.getWakes().remove(player);
    }

    void RenderingManager::rotateObject(const MWWorld::Ptr& ptr, const osg::Quat& rot)
    {
        if (ptr == mCamera->getTrackingPtr() && !mCamera->isVanityOrPreviewModeEnabled())
        {
            mCamera->rotateCameraToTrackingPtr();
        }

        ptr.getRefData().getBaseNode()->setAttitude(rot);
    }

    void RenderingManager::moveObject(const MWWorld::Ptr& ptr, const Misc::WorldPosition& pos)
    {
        ptr.getRefData().getBaseNode()->setPosition(pos.fromOrigin());
    }

    void RenderingManager::scaleObject(const MWWorld::Ptr& ptr, const osg::Vec3f& scale)
    {
        ptr.getRefData().getBaseNode()->setScale(scale);

        if (ptr == mCamera->getTrackingPtr()) // update height of camera
            mCamera->processViewChange();
    }

    void RenderingManager::removeObject(const MWWorld::Ptr& ptr)
    {
        mActorsPaths->remove(ptr);
        mObjects->removeObject(ptr);
        mFrame.getWakes().remove(ptr);
    }

    void RenderingManager::setWaterEnabled(bool enabled)
    {
        mFrame.getWater().mEnabled = enabled;
        mPrecipitation->setWaterEnabled(enabled);
    }

    void RenderingManager::setWaterHeight(float height)
    {
        mFrame.getWater().mHeight = height;
        mPrecipitation->setWaterHeight(height);
    }

    std::vector<char> RenderingManager::screenshot(std::int32_t w, std::int32_t h)
    {
        osg::ref_ptr<osg::Image> image(new osg::Image);
        mRenderer.capture(*image, w, h);
        // A renderer with no frame to read hands back the image untouched, which the writer below
        // would meet with no pixels at all.
        if (!image->valid())
            return {};

        osgDB::ReaderWriter* readerwriter = osgDB::Registry::instance()->getReaderWriterForExtension("jpg");
        if (!readerwriter)
        {
            Log(Debug::Error) << "Error: Unable to write screenshot, can't find a jpg ReaderWriter";
            return {};
        }

        std::ostringstream ostream;
        osgDB::ReaderWriter::WriteResult result = readerwriter->writeImage(*image, ostream);
        if (!result.success())
        {
            Log(Debug::Error) << "Error: Unable to write screenshot: " << result.message() << " code "
                              << result.status();
            return {};
        }

        const std::string data = ostream.str();
        return std::vector<char>(data.begin(), data.end());
    }

    osg::BoundingBox RenderingManager::getObjectBounds(const MWWorld::Ptr& ptr, std::uint32_t ignoreMask) const
    {
        SceneUtil::PositionAttitudeTransform* baseNode = ptr.getRefData().getBaseNode();
        if (baseNode == nullptr)
            return {};
        osg::ComputeBoundsVisitor computeBounds;
        computeBounds.setTraversalMask(~ignoreMask);
        baseNode->accept(computeBounds);
        return computeBounds.getBoundingBox();
    }

    osg::Vec2f RenderingManager::getScreenCoords(const osg::BoundingBox& bb)
    {
        if (bb.valid())
        {
            const osg::Matrix viewProj
                = mRenderer.getCamera().getViewMatrix() * mRenderer.getCamera().getProjectionMatrix();
            const osg::Vec3f worldPoint((bb.xMin() + bb.xMax()) * 0.5f, (bb.yMin() + bb.yMax()) * 0.5f, bb.zMax());
            const osg::Vec4f clipPoint = osg::Vec4f(worldPoint, 1.0f) * viewProj;
            if (clipPoint.w() > 0.f)
            {
                const float screenPointX = (clipPoint.x() / clipPoint.w() + 1.f) * 0.5f;
                const float screenPointY = (clipPoint.y() / clipPoint.w() - 1.f) * (-0.5f);
                if (screenPointX >= 0.f && screenPointX <= 1.f && screenPointY >= 0.f && screenPointY <= 1.f)
                    return osg::Vec2f(screenPointX, screenPointY);
            }
        }

        return osg::Vec2f(0.5f, 0.f);
    }

    namespace
    {
        RenderingManager::RayResult getIntersectionResult(osgUtil::LineSegmentIntersector* intersector,
            const osg::ref_ptr<osgUtil::IntersectionVisitor>& visitor, std::span<const MWWorld::Ptr> ignoreList = {})
        {
            constexpr auto nonObjectWorldMask = Mask_Terrain | Mask_Water;
            RenderingManager::RayResult result;
            result.mHit = false;
            result.mRatio = 0;

            if (!intersector->containsIntersections())
                return result;

            auto test = [&](const osgUtil::LineSegmentIntersector::Intersection& intersection) {
                const MWWorld::Ptr* hitPtr = nullptr;
                std::vector<const RefnumMarker*> refnumMarkers;
                bool hitNonObjectWorld = false;
                for (osg::Node* node : intersection.nodePath)
                {
                    const auto& nodeMask = node->getNodeMask();
                    if (!hitNonObjectWorld)
                        hitNonObjectWorld = nodeMask & nonObjectWorldMask;

                    SceneUtil::forEachUserData<MWWorld::Ptr>(*node, [&](const MWWorld::Ptr& ptr) {
                        if (std::find(ignoreList.begin(), ignoreList.end(), ptr) == ignoreList.end())
                            hitPtr = &ptr;
                    });
                    SceneUtil::forEachUserData<RefnumMarker>(
                        *node, [&](const RefnumMarker& marker) { refnumMarkers.push_back(&marker); });
                }

                if (hitPtr)
                    result.mHitObject = *hitPtr;

                std::uint32_t vertexCounter = 0;
                for (auto& refnumMarker : refnumMarkers)
                {
                    std::uint32_t intersectionIndex = intersection.indexList.empty() ? 0 : intersection.indexList[0];
                    if (!refnumMarker->mNumVertices
                        || (intersectionIndex >= vertexCounter
                            && intersectionIndex < vertexCounter + refnumMarker->mNumVertices))
                    {
                        auto it = std::find_if(
                            ignoreList.begin(), ignoreList.end(), [target = refnumMarker->mRefnum](const auto& ptr) {
                                return target == ptr.getCellRef().getRefNum();
                            });

                        if (it == ignoreList.end())
                        {
                            result.mHitRefnum = refnumMarker->mRefnum;
                        }

                        break;
                    }
                    vertexCounter += refnumMarker->mNumVertices;
                }

                if (!result.mHitObject.isEmpty() || result.mHitRefnum.isSet() || hitNonObjectWorld)
                {
                    result.mHit = true;
                    result.mHitPointWorld = intersection.getWorldIntersectPoint();
                    result.mHitNormalWorld = intersection.getWorldIntersectNormal();
                    result.mRatio = static_cast<float>(intersection.ratio);
                }
            };

            if (ignoreList.empty() || intersector->getIntersectionLimit() != osgUtil::LineSegmentIntersector::NO_LIMIT)
            {
                test(intersector->getFirstIntersection());
            }
            else
            {
                for (const auto& intersection : intersector->getIntersections())
                {
                    test(intersection);

                    if (result.mHit)
                    {
                        break;
                    }
                }
            }

            return result;
        }
    }

    class IntersectionVisitorWithIgnoreList : public osgUtil::IntersectionVisitor
    {
    public:
        explicit IntersectionVisitorWithIgnoreList(Renderer& renderer)
            : mRenderer(renderer)
        {
        }

        bool skipTransform(osg::Transform& transform)
        {
            if (mContainsPagedRefs)
                return false;

            if (const MWWorld::Ptr* p = SceneUtil::findUserData<MWWorld::Ptr>(transform))
                return std::find(mIgnoreList.begin(), mIgnoreList.end(), *p) != mIgnoreList.end();

            return false;
        }

        void apply(osg::Transform& transform) override
        {
            if (skipTransform(transform))
            {
                return;
            }
            osgUtil::IntersectionVisitor::apply(transform);
        }

        // A skinned or morphed drawable answers with the copy its last cull posed, and a renderer
        // that does not cull the world poses it here.
        void apply(osg::Drawable& drawable) override
        {
            mRenderer.poseForIntersection(drawable);
            osgUtil::IntersectionVisitor::apply(drawable);
        }

        void setIgnoreList(std::span<const MWWorld::Ptr> ignoreList) { mIgnoreList = ignoreList; }
        void setContainsPagedRefs(bool contains) { mContainsPagedRefs = contains; }

    private:
        Renderer& mRenderer;
        std::span<const MWWorld::Ptr> mIgnoreList;
        bool mContainsPagedRefs = false;
    };

    osg::ref_ptr<osgUtil::IntersectionVisitor> RenderingManager::getIntersectionVisitor(
        osgUtil::Intersector* intersector, bool ignorePlayer, bool ignoreActors, bool ignoreTerrain,
        std::span<const MWWorld::Ptr> ignoreList)
    {
        if (!mIntersectionVisitor)
            mIntersectionVisitor = new IntersectionVisitorWithIgnoreList(mRenderer);

        mIntersectionVisitor->setIgnoreList(ignoreList);
        mIntersectionVisitor->setContainsPagedRefs(false);

        MWWorld::Scene* worldScene = MWBase::Environment::get().getWorldScene();
        for (const auto& ptr : ignoreList)
        {
            if (worldScene->isPagedRef(ptr))
            {
                mIntersectionVisitor->setContainsPagedRefs(true);
                intersector->setIntersectionLimit(osgUtil::LineSegmentIntersector::NO_LIMIT);
                break;
            }
        }

        mIntersectionVisitor->setTraversalNumber(mRenderer.getFrameStamp().getFrameNumber());
        mIntersectionVisitor->setFrameStamp(&mRenderer.getFrameStamp());
        mIntersectionVisitor->setIntersector(intersector);
        // Terrain picks its LOD from the eye point.
        mIntersectionVisitor->setReferenceEyePoint(osg::Vec3f());
        mIntersectionVisitor->setReferenceEyePointCoordinateFrame(osgUtil::Intersector::VIEW);

        // `Mask_GUI` is drawn over the world, not in it: the present pass's quad stands across the
        // whole view and would be the nearest hit of every ray through it.
        std::uint32_t mask = ~0u;
        mask &= ~(Mask_GUI | Mask_RenderToTexture | Mask_Sky | Mask_Debug | Mask_Effect | Mask_Water | Mask_SimpleWater
            | Mask_Groundcover);
        if (ignorePlayer)
            mask &= ~(Mask_Player);
        if (ignoreActors)
            mask &= ~(Mask_Actor | Mask_Player);
        if (ignoreTerrain)
            mask &= ~(Mask_Terrain);

        mIntersectionVisitor->setTraversalMask(mask);
        return mIntersectionVisitor;
    }

    RenderingManager::RayResult RenderingManager::castRay(const osg::Vec3f& origin, const osg::Vec3f& dest,
        bool ignorePlayer, bool ignoreActors, bool ignoreTerrain, std::span<const MWWorld::Ptr> ignoreList)
    {
        osg::ref_ptr<osgUtil::LineSegmentIntersector> intersector(
            new osgUtil::LineSegmentIntersector(osgUtil::LineSegmentIntersector::MODEL, origin, dest));
        intersector->setIntersectionLimit(osgUtil::LineSegmentIntersector::LIMIT_NEAREST);

        osg::ref_ptr<osgUtil::IntersectionVisitor> visitor
            = getIntersectionVisitor(intersector, ignorePlayer, ignoreActors, ignoreTerrain, ignoreList);
        visitor->setReferenceEyePoint(origin);
        visitor->setReferenceEyePointCoordinateFrame(osgUtil::Intersector::MODEL);
        mRootNode->accept(*visitor);

        return getIntersectionResult(intersector, mIntersectionVisitor, ignoreList);
    }

    RenderingManager::RayResult RenderingManager::castCameraToViewportRay(
        const float nX, const float nY, float maxDistance, bool ignorePlayer, bool ignoreActors, bool ignoreTerrain)
    {
        osg::ref_ptr<osgUtil::LineSegmentIntersector> intersector(new osgUtil::LineSegmentIntersector(
            osgUtil::LineSegmentIntersector::PROJECTION, nX * 2.f - 1.f, nY * (-2.f) + 1.f));

        osg::Vec3d dist(0.f, 0.f, -maxDistance);

        dist = dist * mRenderer.getCamera().getProjectionMatrix();

        osg::Vec3d end = intersector->getEnd();
        end.z() = dist.z();
        intersector->setEnd(end);
        intersector->setIntersectionLimit(osgUtil::LineSegmentIntersector::LIMIT_NEAREST);

        mRenderer.getCamera().accept(*getIntersectionVisitor(intersector, ignorePlayer, ignoreActors, ignoreTerrain));

        return getIntersectionResult(intersector, mIntersectionVisitor);
    }

    void RenderingManager::updatePtr(const MWWorld::Ptr& old, const MWWorld::Ptr& updated)
    {
        mObjects->updatePtr(old, updated);
        mActorsPaths->updatePtr(old, updated);
        mFrame.getWakes().updatePtr(old, updated);
    }

    void RenderingManager::spawnEffect(VFS::Path::NormalizedView model, std::string_view texture,
        const osg::Vec3f& worldPosition, float scale, bool isMagicVFX, bool useAmbientLight, std::string_view effectId,
        bool loop)
    {
        mEffectManager->addEffect(model, texture, worldPosition, scale, isMagicVFX, useAmbientLight, effectId, loop);
    }

    void RenderingManager::removeEffect(std::string_view effectId)
    {
        mEffectManager->removeEffect(effectId);
    }

    void RenderingManager::notifyWorldSpaceChanged()
    {
        mEffectManager->clear();
        mFrame.getWakes().dropStrikes();
        mRenderer.notifyWorldspaceChanged();
    }

    void RenderingManager::notifyTimeJumped()
    {
        mEffectManager->clear();
        mRenderer.notifyCut();
    }

    void RenderingManager::notifyCut()
    {
        mRenderer.notifyCut();
    }

    void RenderingManager::clear()
    {
        mFrame.setMoonRed(false);

        notifyWorldSpaceChanged();
        // Every worldspace's ground and not the current one's: what a script said in another
        // worldspace holds no more than what it said in this one.
        for (const auto& [worldspace, ground] : mGrounds)
            ground->clear();
    }

    MWRender::Animation* RenderingManager::getAnimation(const MWWorld::Ptr& ptr)
    {
        if (mPlayerAnimation.get() && ptr == mPlayerAnimation->getPtr())
            return mPlayerAnimation.get();

        return mObjects->getAnimation(ptr);
    }

    const MWRender::Animation* RenderingManager::getAnimation(const MWWorld::ConstPtr& ptr) const
    {
        if (mPlayerAnimation.get() && ptr == mPlayerAnimation->getPtr())
            return mPlayerAnimation.get();

        return mObjects->getAnimation(ptr);
    }

    PostProcessor* RenderingManager::getPostProcessor()
    {
        return mRenderer.getPostProcessor();
    }

    void RenderingManager::setupPlayer(const MWWorld::Ptr& player)
    {
        if (!mPlayerNode)
        {
            mPlayerNode = new SceneUtil::PositionAttitudeTransform;
            mPlayerNode->setNodeMask(Mask_Player);
            mPlayerNode->setName("Player Root");
            mSceneRoot->addChild(mPlayerNode);

            // Once, with the node: the stamp is what a mirror knows the body by across every cell
            // it enters, and a fresh one per cell was a new body on every crossing.
            SceneUtil::StableIdentity::stamp(*mPlayerNode, mObjects->takeIdentity());
        }

        // The container is kept and the Ptr written in place, because the node's user data slot is
        // the SceneUtil::StableIdentity a mirror knows the body by, and a container made afresh took
        // the stamp with it.
        if (auto* held = SceneUtil::findUserData<MWWorld::Ptr>(*mPlayerNode))
            *held = player;
        else
            SceneUtil::addUserData(*mPlayerNode, player);

        player.getRefData().setBaseNode(mPlayerNode);

        mFrame.getWakes().remove(player);
        mFrame.getWakes().add(player);
    }

    void RenderingManager::renderPlayer(const MWWorld::Ptr& player)
    {
        mPlayerAnimation = std::make_unique<NpcAnimation>(player, player.getRefData().getBaseNode(), mResourceSystem, 0,
            NpcAnimation::VM_Normal, mFirstPersonFieldOfView);

        mCamera->setAnimation(mPlayerAnimation.get());
        mCamera->attachTo(player);
    }

    void RenderingManager::rebuildPtr(const MWWorld::Ptr& ptr)
    {
        NpcAnimation* anim = nullptr;
        if (ptr == mPlayerAnimation->getPtr())
            anim = mPlayerAnimation.get();
        else
            anim = dynamic_cast<NpcAnimation*>(mObjects->getAnimation(ptr));
        if (anim)
        {
            anim->rebuild();
            if (mCamera->getTrackingPtr() == ptr)
            {
                mCamera->attachTo(ptr);
                mCamera->setAnimation(anim);
            }
        }
    }

    void RenderingManager::addWaterRippleEmitter(const MWWorld::Ptr& ptr)
    {
        mFrame.getWakes().add(ptr);
    }

    void RenderingManager::removeWaterRippleEmitter(const MWWorld::Ptr& ptr)
    {
        mFrame.getWakes().remove(ptr);
    }

    void RenderingManager::emitWaterRipple(const Misc::WorldPosition& pos)
    {
        mFrame.getWakes().strike(pos);
    }

    void RenderingManager::updateProjectionMatrix()
    {
        if (mNearClip < 0.0f)
            throw std::runtime_error("Near clip is less than zero");
        if (mViewDistance < mNearClip)
            throw std::runtime_error("Viewing distance is less than near clip");

        const osg::Vec2i frame = mRenderer.getPresentation().mFrame;
        mProjectedFrame = frame;
        const double width = frame.x();
        const double height = frame.y();

        const double aspect = width / height;
        const float fov = mFieldOfViewOverridden ? mFieldOfViewOverride : mFieldOfView;

        osg::Matrix unreversedProjectionMatrix = osg::Matrix::perspective(fov, aspect, mNearClip, mViewDistance);

        osg::Matrix projectionMatrix = SceneUtil::AutoDepth::isReversed()
            ? SceneUtil::getReversedZProjectionMatrixAsPerspective(fov, aspect, mNearClip, mViewDistance)
            : unreversedProjectionMatrix;

        const double offsetX = (static_cast<double>(mProjectionOffset.x()) / width) * 2.0;
        const double offsetY = (static_cast<double>(mProjectionOffset.y()) / height) * 2.0;

        const osg::Matrix translation = osg::Matrix::translate(offsetX, offsetY, 0.0);

        projectionMatrix.postMult(translation);
        unreversedProjectionMatrix.postMult(translation);

        // We always set the cameras projection matrix to the un-reversed variant for correct frustum culling.
        mRenderer.getCamera().setProjectionMatrix(unreversedProjectionMatrix);

        mFrame.setProjection(projectionMatrix, osg::Vec2f(static_cast<float>(offsetX), static_cast<float>(offsetY)));

        // Since our fog is not radial yet, we should take FOV in account, otherwise terrain near viewing distance may
        // disappear. Limit FOV here just for sure, otherwise viewing distance can be too high.
        float distanceMult = std::cos(osg::DegreesToRadians(std::min(fov, 140.f)) / 2.f);
        mTerrain->setViewDistance(mViewDistance * (static_cast<bool>(distanceMult) ? 1.f / distanceMult : 1.f));
    }

    void RenderingManager::updateTextureFiltering()
    {
        mRenderer.suspendDraw();

        mResourceSystem->getSceneManager()->setFilterSettings(Settings::general().mTextureMagFilter,
            Settings::general().mTextureMinFilter, Settings::general().mTextureMipmap,
            static_cast<float>(Settings::general().mAnisotropy));

        mTerrain->updateTextureFiltering();

        mRenderer.resumeDraw();
    }

    void RenderingManager::updateAmbient()
    {
        osg::Vec4f color = mAmbientColor;

        if (mNightEyeFactor > 0.f)
            color += osg::Vec4f(0.7f, 0.7f, 0.7f, 0.0f) * mNightEyeFactor;

        mSunLight->setAmbient(color);
    }

    Ground& RenderingManager::getGround(ESM::RefId worldspace)
    {
        auto existingGround = mGrounds.find(worldspace);
        if (existingGround != mGrounds.end())
            return *existingGround->second;
        std::unique_ptr<Ground> newGround = mRenderer.createGround(GroundSpec{
            .mSceneRoot = *mSceneRoot,
            .mWorldRoot = *mRootNode,
            .mStorage = *mTerrainStorage,
            .mGroundcoverStore = mGroundCoverStore,
            .mWorldspace = worldspace,
        });

        float distanceMult = std::cos(osg::DegreesToRadians(std::min(mFieldOfView, 140.f)) / 2.f);
        newGround->getTerrain().setViewDistance(
            mViewDistance * (static_cast<bool>(distanceMult) ? 1.f / distanceMult : 1.f));

        return *mGrounds.emplace(worldspace, std::move(newGround)).first->second;
    }

    void RenderingManager::reportStats() const
    {
        osg::Stats* stats = &mRenderer.getStats();
        std::uint32_t frameNumber = mRenderer.getFrameStamp().getFrameNumber();
        if (stats->collectStats("resource"))
        {
            mTerrain->reportStats(frameNumber, stats);
        }
    }

    void RenderingManager::processChangedSettings(const Settings::CategorySettingVector& changed)
    {
        // Only perform a projection matrix update once if a relevant setting is changed.
        bool updateProjection = false;

        for (const auto& entry : changed)
        {
            if (entry.first == "Camera" && entry.second == "field of view")
            {
                mFieldOfView = Settings::camera().mFieldOfView;
                updateProjection = true;
            }
            else if (entry.first == "Video" && (entry.second == "resolution x" || entry.second == "resolution y"))
            {
                updateProjection = true;
            }
            else if (entry.first == "Camera" && entry.second == "viewing distance")
            {
                setViewDistance(Settings::camera().mViewingDistance);
            }
            else if (entry.first == "General"
                && (entry.second == "texture filter" || entry.second == "texture mipmap"
                    || entry.second == "anisotropy"))
            {
                updateTextureFiltering();
            }
            // Each branch states its own case, kept apart to be read and changed as its own.
            // NOLINTBEGIN(bugprone-branch-clone)
            else if (entry.first == "Shaders" && entry.second == "minimum interior brightness")
            {
                if (MWMechanics::getPlayer().isInCell())
                    configureAmbient(*MWMechanics::getPlayer().getCell()->getCell());
            }
            else if (entry.first == "Shaders"
                && (entry.second == "classic falloff" || entry.second == "light radius multiplier"
                    || entry.second == "maximum light distance" || entry.second == "light fade start"
                    || entry.second == "max lights" || entry.second == "clustered lighting"
                    || entry.second == "particle point lighting"))
            {
                if (MWMechanics::getPlayer().isInCell())
                    configureAmbient(*MWMechanics::getPlayer().getCell()->getCell());
            }
            // NOLINTEND(bugprone-branch-clone)
        }

        mRenderer.processChangedSettings(changed);

        if (updateProjection)
        {
            updateProjectionMatrix();
        }
    }

    void RenderingManager::setViewDistance(float distance, bool delay)
    {
        mViewDistance = distance;

        if (delay)
        {
            mUpdateProjectionMatrix = true;
            return;
        }

        updateProjectionMatrix();
    }

    float RenderingManager::getTerrainHeightAt(const osg::Vec3f& pos, ESM::RefId worldspace)
    {
        return getGround(worldspace).getTerrain().getHeightAt(pos);
    }

    void RenderingManager::overrideFieldOfView(float val)
    {
        if (mFieldOfViewOverridden != true || mFieldOfViewOverride != val)
        {
            mFieldOfViewOverridden = true;
            mFieldOfViewOverride = val;
            updateProjectionMatrix();
        }
    }

    void RenderingManager::setFieldOfView(float val)
    {
        mFieldOfView = val;
        mUpdateProjectionMatrix = true;
    }

    float RenderingManager::getFieldOfView() const
    {
        return mFieldOfViewOverridden ? mFieldOfViewOverride : mFieldOfView;
    }

    osg::Vec3f RenderingManager::getHalfExtents(const MWWorld::ConstPtr& object) const
    {
        osg::Vec3f halfExtents(0, 0, 0);
        VFS::Path::Normalized modelName(object.getClass().getCorrectedModel(object));
        if (modelName.empty())
            return halfExtents;

        osg::ref_ptr<const osg::Node> node = mResourceSystem->getSceneManager()->getTemplate(modelName);
        osg::ComputeBoundsVisitor computeBoundsVisitor;
        computeBoundsVisitor.setTraversalMask(~(MWRender::Mask_ParticleSystem | MWRender::Mask_Effect));
        const_cast<osg::Node*>(node.get())->accept(computeBoundsVisitor);
        osg::BoundingBox bounds = computeBoundsVisitor.getBoundingBox();

        if (bounds.valid())
        {
            halfExtents[0] = std::abs(bounds.xMax() - bounds.xMin()) / 2.f;
            halfExtents[1] = std::abs(bounds.yMax() - bounds.yMin()) / 2.f;
            halfExtents[2] = std::abs(bounds.zMax() - bounds.zMin()) / 2.f;
        }

        return halfExtents;
    }

    osg::BoundingBox RenderingManager::getCullSafeBoundingBox(const MWWorld::Ptr& ptr) const
    {
        if (ptr.isEmpty())
            return {};

        osg::ref_ptr<SceneUtil::PositionAttitudeTransform> rootNode = ptr.getRefData().getBaseNode();

        // Recalculate bounds on the ptr's template when the object is not loaded or is loaded but paged
        MWWorld::Scene* worldScene = MWBase::Environment::get().getWorldScene();
        if (!rootNode || worldScene->isPagedRef(ptr))
        {
            const VFS::Path::Normalized model(ptr.getClass().getCorrectedModel(ptr));

            if (model.empty())
                return {};

            rootNode = new SceneUtil::PositionAttitudeTransform;
            // Hack even used by osg internally, osg's NodeVisitor won't accept const qualified nodes
            rootNode->addChild(const_cast<osg::Node*>(mResourceSystem->getSceneManager()->getTemplate(model).get()));

            const float refScale = ptr.getCellRef().getScale();
            rootNode->setScale({ refScale, refScale, refScale });
            const auto& rotation = ptr.getCellRef().getPosition().rot;
            if (!ptr.getClass().isActor())
                rootNode->setAttitude(osg::Quat(rotation[0], osg::Vec3(-1, 0, 0))
                    * osg::Quat(rotation[1], osg::Vec3(0, -1, 0)) * osg::Quat(rotation[2], osg::Vec3(0, 0, -1)));
            rootNode->setPosition(ptr.getCellRef().getPosition().asVec3());

            std::unique_ptr<Animation> animation;

            if (ptr.getClass().isNpc())
            {
                rootNode->setNodeMask(Mask_Actor);
                animation = std::make_unique<NpcAnimation>(ptr, osg::ref_ptr<osg::Group>(rootNode), mResourceSystem);
            }
        }

        SceneUtil::CullSafeBoundsVisitor computeBounds;
        computeBounds.setTraversalMask(~(MWRender::Mask_ParticleSystem | MWRender::Mask_Effect));
        rootNode->accept(computeBounds);

        return computeBounds.mBoundingBox;
    }

    void RenderingManager::resetFieldOfView()
    {
        if (mFieldOfViewOverridden == true)
        {
            mFieldOfViewOverridden = false;

            updateProjectionMatrix();
        }
    }
    void RenderingManager::exportSceneGraph(
        const MWWorld::Ptr& ptr, const std::filesystem::path& filename, const std::string& format)
    {
        osg::Node* node = &mRenderer.getTraversalRoot();
        if (!ptr.isEmpty())
            node = ptr.getRefData().getBaseNode();

        SceneUtil::writeScene(node, filename, format);
    }

    LandManager* RenderingManager::getLandManager() const
    {
        return mTerrainStorage->getLandManager();
    }

    void RenderingManager::updateActorPath(const MWWorld::ConstPtr& actor, const std::deque<osg::Vec3f>& path,
        const DetourNavigator::AgentBounds& agentBounds, const osg::Vec3f& start, const osg::Vec3f& end) const
    {
        mActorsPaths->update(actor, path, agentBounds, start, end, mNavigator.getSettings());
    }

    void RenderingManager::removeActorPath(const MWWorld::ConstPtr& actor) const
    {
        mActorsPaths->remove(actor);
    }

    void RenderingManager::setNavMeshNumber(const std::size_t value)
    {
        mNavMeshNumber = value;
    }

    void RenderingManager::updateNavMesh()
    {
        if (!mNavMesh->isEnabled())
            return;

        const auto navMeshes = mNavigator.getNavMeshes();

        auto it = navMeshes.begin();
        for (std::size_t i = 0; it != navMeshes.end() && i < mNavMeshNumber; ++i)
            ++it;
        if (it == navMeshes.end())
        {
            mNavMesh->reset();
        }
        else
        {
            try
            {
                mNavMesh->update(it->second, mNavMeshNumber, mNavigator.getSettings());
            }
            catch (const std::exception& e)
            {
                Log(Debug::Error) << "NavMesh render update exception: " << e.what();
            }
        }
    }

    void RenderingManager::updateRecastMesh()
    {
        if (!mRecastMesh->isEnabled())
            return;

        mRecastMesh->update(mNavigator.getRecastMeshTiles(), mNavigator.getSettings());
    }

    void RenderingManager::setActiveGrid(const osg::Vec4i& grid)
    {
        mTerrain->setActiveGrid(grid);
    }
    bool RenderingManager::pagingEnableObject(std::int32_t type, const MWWorld::ConstPtr& ptr, bool enabled)
    {
        if (!ptr.isInCell() || !ptr.getCell()->isExterior())
            return false;
        // The reference's own worldspace's ground, which is not the current one's after a switch of
        // exterior worldspaces.
        return getGround(ptr.getCell()->getCell()->getWorldSpace()).enableReference(type, ptr, enabled);
    }
    void RenderingManager::pagingBlacklistObject(std::int32_t type, const MWWorld::ConstPtr& ptr)
    {
        pagingMovedObject(type, ptr, ptr);
    }
    void RenderingManager::pagingMovedObject(
        std::int32_t type, const MWWorld::ConstPtr& from, const MWWorld::ConstPtr& to)
    {
        if (!from.isInCell() || !from.getCell()->isExterior())
            return;
        if (!from.getCellRef().getRefNum().hasContentFile())
            return;
        // The worldspace the distance found the reference in, as for `pagingEnableObject`.
        getGround(from.getCell()->getCell()->getWorldSpace()).blacklistReference(type, from, to);
    }
    void RenderingManager::setVisibilityGate(std::uint32_t gate, Terrain::GateState state)
    {
        mGround->setGate(gate, state);
    }

    bool RenderingManager::pagingUnlockCache()
    {
        return mGround->unlockCache();
    }
    void RenderingManager::getPagedRefnums(const osg::Vec4i& activeGrid, std::vector<ESM::RefNum>& out)
    {
        mGround->collectPagedRefnums(activeGrid, out);
    }

    void RenderingManager::setNavMeshMode(Settings::NavMeshRenderMode value)
    {
        mNavMesh->setMode(value);
    }
}
