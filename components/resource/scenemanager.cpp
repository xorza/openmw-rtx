#include "scenemanager.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <istream>
#include <iterator>
#include <mutex>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <osg/AlphaFunc>
#include <osg/Array>
#include <osg/BoundingBox>
#include <osg/BoundingSphere>
#include <osg/Callback>
#include <osg/Capability>
#include <osg/ColorMaski>
#include <osg/Depth>
#include <osg/Drawable>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Material>
#include <osg/MatrixTransform>
#include <osg/Matrixf>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/PrimitiveSet>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Texture>
#include <osg/Transform>
#include <osg/Uniform>
#include <osg/UserDataContainer>
#include <osg/ref_ptr>
#include <osgAnimation/Animation>
#include <osgAnimation/AnimationUpdateCallback>
#include <osgAnimation/BasicAnimationManager>
#include <osgAnimation/Channel>
#include <osgAnimation/RigGeometry>
#include <osgAnimation/Skeleton>
#include <osgAnimation/VertexInfluence>
#include <osgDB/Callbacks>
#include <osgDB/FileUtils>
#include <osgDB/ReaderWriter>
#include <osgDB/Registry>
#include <osgDB/SharedStateManager>
#include <osgParticle/ParticleSystem>
#include <osgUtil/IncrementalCompileOperation>

#include <components/crashcatcher/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/files/conversion.hpp>
#include <components/files/hash.hpp>
#include <components/files/memorystream.hpp>
#include <components/misc/algorithm.hpp>
#include <components/misc/osguservalues.hpp>
#include <components/misc/pathhelpers.hpp>
#include <components/misc/strings/algorithm.hpp>
#include <components/misc/strings/conversion.hpp>
#include <components/nif/niffile.hpp>
#include <components/nifosg/controller.hpp>
#include <components/nifosg/nifloader.hpp>
#include <components/sceneutil/clone.hpp>
#include <components/sceneutil/controller.hpp>
#include <components/sceneutil/depth.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/nodecallback.hpp>
#include <components/sceneutil/optimizer.hpp>
#include <components/sceneutil/riggeometry.hpp>
#include <components/sceneutil/riggeometryosgaextension.hpp>
#include <components/sceneutil/serialize.hpp>
#include <components/sceneutil/templateref.hpp>
#include <components/sceneutil/util.hpp>
#include <components/sceneutil/visitor.hpp>
#include <components/shader/automaps.hpp>
#include <components/shader/shadermanager.hpp>
#include <components/shader/shadervisitor.hpp>
#include <components/sptosg/sptloader.hpp>
#include <components/vfs/manager.hpp>

#include "bgsmfilemanager.hpp"
#include "cachestats.hpp"
#include "errormarker.hpp"
#include "imagemanager.hpp"
#include "niffilemanager.hpp"
#include "objectcache.hpp"
#include "resourcemanager.hpp"
#include "sptfilemanager.hpp"

namespace
{
    class InitWorldSpaceParticlesCallback
        : public SceneUtil::NodeCallback<InitWorldSpaceParticlesCallback, osgParticle::ParticleSystem*>
    {
    public:
        void operator()(osgParticle::ParticleSystem* node, osg::NodeVisitor* nv)
        {
            // HACK: Ignore the InverseWorldMatrix transform the particle system is attached to
            if (node->getNumParents() && node->getParent(0)->getNumParents())
                transformInitialParticles(node, node->getParent(0)->getParent(0));

            node->removeUpdateCallback(this);
        }

        void transformInitialParticles(osgParticle::ParticleSystem* partsys, osg::Node* node)
        {
            osg::NodePathList nodepaths = node->getParentalNodePaths();
            if (nodepaths.empty())
                return;
            osg::Matrixf worldMat = osg::computeLocalToWorld(nodepaths[0]);
            worldMat.orthoNormalize(worldMat); // scale is already applied on the particle node
            for (std::int32_t i = 0; i < partsys->numParticles(); ++i)
            {
                partsys->getParticle(i)->transformPositionVelocity(worldMat);
            }

            // transform initial bounds to worldspace
            osg::BoundingSphere sphere(partsys->getInitialBound());
            SceneUtil::transformBoundingSphere(worldMat, sphere);
            osg::BoundingBox box;
            box.expandBy(sphere);
            partsys->setInitialBound(box);
        }
    };

    class InitParticlesVisitor : public osg::NodeVisitor
    {
    public:
        /// @param mask The node mask to set on ParticleSystem nodes.
        explicit InitParticlesVisitor(std::uint32_t mask)
            : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
            , mMask(mask)
        {
        }

        bool isWorldSpaceParticleSystem(osgParticle::ParticleSystem* partsys)
        {
            // HACK: ParticleSystem has no getReferenceFrame()
            return (partsys->getUserDataContainer() && partsys->getUserDataContainer()->getNumDescriptions() > 0
                && partsys->getUserDataContainer()->getDescriptions()[0] == "worldspace");
        }

        void apply(osg::Drawable& drw) override
        {
            if (auto* partsys = dynamic_cast<osgParticle::ParticleSystem*>(&drw))
            {
                if (isWorldSpaceParticleSystem(partsys))
                {
                    partsys->addUpdateCallback(new InitWorldSpaceParticlesCallback);
                }
                partsys->setNodeMask(mMask);
            }
        }

    private:
        std::uint32_t mMask;
    };

    class ReplaceMaterialVisitor : public osg::NodeVisitor
    {
    public:
        ReplaceMaterialVisitor()
            : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
        {
        }

        void apply(osg::Node& node) override
        {
            osg::StateSet* stateSet = node.getStateSet();

            if (stateSet)
            {
                if (auto* material
                    = dynamic_cast<osg::Material*>(stateSet->getAttribute(osg::StateAttribute::MATERIAL)))
                    stateSet->setAttribute(new SceneUtil::Material({
                        .mDiffuse = material->getDiffuse(osg::Material::FRONT_AND_BACK),
                        .mAmbient = material->getAmbient(osg::Material::FRONT_AND_BACK),
                        .mSpecular = material->getSpecular(osg::Material::FRONT_AND_BACK),
                        .mEmission = material->getEmission(osg::Material::FRONT_AND_BACK),
                        .mShininess = material->getShininess(osg::Material::FRONT_AND_BACK),
                        .mVertexColorMode = fromOSGColorMode(material->getColorMode()),
                    }));
            };

            traverse(node);
        }

    private:
        SceneUtil::VertexColorModes fromOSGColorMode(osg::Material::ColorMode mode)
        {
            switch (mode)
            {
                case osg::Material::AMBIENT:
                    return SceneUtil::VertexColorModes::Ambient;
                case osg::Material::DIFFUSE:
                    return SceneUtil::VertexColorModes::Diffuse;
                case osg::Material::SPECULAR:
                    return SceneUtil::VertexColorModes::Specular;
                case osg::Material::EMISSION:
                    return SceneUtil::VertexColorModes::Emission;
                case osg::Material::AMBIENT_AND_DIFFUSE:
                    return SceneUtil::VertexColorModes::AmbientAndDiffuse;
                default:
                    return SceneUtil::VertexColorModes::None;
            }
        }
    };
}

namespace Resource
{
    class SharedStateManager : public osgDB::SharedStateManager
    {
    public:
        std::size_t getNumSharedTextures() const { return _sharedTextureList.size(); }

        std::size_t getNumSharedStateSets() const { return _sharedStateSetList.size(); }

        void clearCache()
        {
            std::scoped_lock lock(_listMutex);
            _sharedTextureList.clear();
            _sharedStateSetList.clear();
        }
    };

    namespace
    {
        /// `geometryBytes`'s walk.
        class ArrayBytesVisitor final : public osg::NodeVisitor
        {
        public:
            ArrayBytesVisitor()
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
            {
                setNodeMaskOverride(~0u);
            }

            void apply(osg::Drawable& drawable) override
            {
                if (const osg::Geometry* const geometry = drawable.asGeometry())
                    add(*geometry);
                else if (const auto* const rig = dynamic_cast<const SceneUtil::RigGeometry*>(&drawable))
                    addSource(rig->getSourceGeometry());
                else if (const auto* const morph = dynamic_cast<const SceneUtil::MorphGeometry*>(&drawable))
                {
                    addSource(morph->getSourceGeometry());
                    for (const SceneUtil::MorphGeometry::MorphTarget& target : morph->getMorphTargetList())
                        addArray(target.getOffsets());
                }
            }

            std::uint64_t mBytes = 0;

        private:
            void addSource(const osg::ref_ptr<osg::Geometry>& source)
            {
                if (source != nullptr)
                    add(*source);
            }

            void addArray(const osg::Array* array)
            {
                if (array != nullptr)
                    mBytes += array->getTotalDataSize();
            }

            void add(const osg::Geometry& geometry)
            {
                addArray(geometry.getVertexArray());
                addArray(geometry.getNormalArray());
                addArray(geometry.getColorArray());
                addArray(geometry.getSecondaryColorArray());
                addArray(geometry.getFogCoordArray());
                for (const osg::ref_ptr<osg::Array>& array : geometry.getTexCoordArrayList())
                    addArray(array.get());
                for (const osg::ref_ptr<osg::Array>& array : geometry.getVertexAttribArrayList())
                    addArray(array.get());
                for (const osg::ref_ptr<osg::PrimitiveSet>& primitives : geometry.getPrimitiveSetList())
                    if (const osg::DrawElements* const elements = primitives->getDrawElements())
                        mBytes += elements->getTotalDataSize();
                if (const osg::UserDataContainer* const user = geometry.getUserDataContainer())
                    for (std::uint32_t at = 0; at < user->getNumUserObjects(); ++at)
                        if (const auto* const derived = dynamic_cast<const DerivedBytes*>(user->getUserObject(at)))
                            mBytes += derived->getBytes();
            }
        };

        /// Set texture filtering settings on textures contained in a FlipController.
        class SetFilterSettingsControllerVisitor : public SceneUtil::ControllerVisitor
        {
        public:
            SetFilterSettingsControllerVisitor(
                osg::Texture::FilterMode minFilter, osg::Texture::FilterMode magFilter, float maxAnisotropy)
                : mMinFilter(minFilter)
                , mMagFilter(magFilter)
                , mMaxAnisotropy(maxAnisotropy)
            {
            }

            void visit(osg::Node& node, SceneUtil::Controller& ctrl) override
            {
                if (auto* flipctrl = dynamic_cast<NifOsg::FlipController*>(&ctrl))
                {
                    for (const osg::ref_ptr<osg::Texture2D>& tex : flipctrl->getTextures())
                    {
                        tex->setFilter(osg::Texture::MIN_FILTER, mMinFilter);
                        tex->setFilter(osg::Texture::MAG_FILTER, mMagFilter);
                        tex->setMaxAnisotropy(mMaxAnisotropy);
                    }
                }
            }

        private:
            osg::Texture::FilterMode mMinFilter;
            osg::Texture::FilterMode mMagFilter;
            float mMaxAnisotropy;
        };

        /// Set texture filtering settings on textures contained in StateSets.
        class SetFilterSettingsVisitor : public osg::NodeVisitor
        {
        public:
            SetFilterSettingsVisitor(
                osg::Texture::FilterMode minFilter, osg::Texture::FilterMode magFilter, float maxAnisotropy)
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
                , mMinFilter(minFilter)
                , mMagFilter(magFilter)
                , mMaxAnisotropy(maxAnisotropy)
            {
            }

            void apply(osg::Node& node) override
            {
                osg::StateSet* stateset = node.getStateSet();
                if (stateset)
                    applyStateSet(stateset);

                traverse(node);
            }

            void applyStateSet(osg::StateSet* stateset)
            {
                const osg::StateSet::TextureAttributeList& texAttributes = stateset->getTextureAttributeList();
                for (std::uint32_t unit = 0; unit < texAttributes.size(); ++unit)
                {
                    osg::StateAttribute* texture = stateset->getTextureAttribute(unit, osg::StateAttribute::TEXTURE);
                    if (texture)
                        applyStateAttribute(texture);
                }
            }

            void applyStateAttribute(osg::StateAttribute* attr)
            {
                osg::Texture* tex = attr->asTexture();
                if (tex)
                {
                    tex->setFilter(osg::Texture::MIN_FILTER, mMinFilter);
                    tex->setFilter(osg::Texture::MAG_FILTER, mMagFilter);
                    tex->setMaxAnisotropy(mMaxAnisotropy);
                }
            }

        private:
            osg::Texture::FilterMode mMinFilter;
            osg::Texture::FilterMode mMagFilter;
            float mMaxAnisotropy;
        };

        // Check Collada extra descriptions
        class ColladaDescriptionVisitor : public osg::NodeVisitor
        {
        public:
            ColladaDescriptionVisitor()
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
                , mSkeleton(nullptr)
            {
            }

            osg::AlphaFunc::ComparisonFunction getTestMode(const std::string& mode)
            {
                if (mode == "ALWAYS")
                    return osg::AlphaFunc::ALWAYS;
                if (mode == "LESS")
                    return osg::AlphaFunc::LESS;
                if (mode == "EQUAL")
                    return osg::AlphaFunc::EQUAL;
                if (mode == "LEQUAL")
                    return osg::AlphaFunc::LEQUAL;
                if (mode == "GREATER")
                    return osg::AlphaFunc::GREATER;
                if (mode == "NOTEQUAL")
                    return osg::AlphaFunc::NOTEQUAL;
                if (mode == "GEQUAL")
                    return osg::AlphaFunc::GEQUAL;
                if (mode == "NEVER")
                    return osg::AlphaFunc::NEVER;

                Log(Debug::Warning) << "Unexpected alpha testing mode: " << mode;
                return osg::AlphaFunc::LEQUAL;
            }

            void apply(osg::Node& node) override
            {
                if (osg::StateSet* stateset = node.getStateSet())
                {
                    if (stateset->getRenderingHint() == osg::StateSet::TRANSPARENT_BIN)
                    {
                        osg::ref_ptr<osg::Depth> depth = new SceneUtil::AutoDepth;
                        depth->setWriteMask(false);

                        stateset->setAttributeAndModes(depth, osg::StateAttribute::ON);
                    }
                    else if (stateset->getRenderingHint() == osg::StateSet::OPAQUE_BIN)
                    {
                        osg::ref_ptr<osg::Depth> depth = new SceneUtil::AutoDepth;
                        depth->setWriteMask(true);

                        stateset->setAttributeAndModes(depth, osg::StateAttribute::ON);
                    }
                }
                /* Check if the <node> has <extra type="Node"> <technique profile="OpenSceneGraph"> <Descriptions>
                   <Description> correct format for OpenMW: <Description>alphatest mode value MaterialName</Description>
                   e.g <Description>alphatest GEQUAL 0.8 MyAlphaTestedMaterial</Description> */
                std::vector<std::string> descriptions = node.getDescriptions();
                for (const auto& description : descriptions)
                {
                    mDescriptions.emplace_back(description);
                }

                // Iterate each description, and see if the current node uses the specified material for alpha testing
                if (node.getStateSet())
                {
                    for (const auto& description : mDescriptions)
                    {
                        std::vector<std::string> descriptionParts;
                        std::istringstream descriptionStringStream(description);
                        for (std::string part; std::getline(descriptionStringStream, part, ' ');)
                        {
                            descriptionParts.emplace_back(part);
                        }

                        if (descriptionParts.size() > (3) && descriptionParts.at(3) == node.getStateSet()->getName())
                        {
                            if (descriptionParts.at(0) == "alphatest")
                            {
                                osg::AlphaFunc::ComparisonFunction mode = getTestMode(descriptionParts.at(1));
                                osg::ref_ptr<osg::AlphaFunc> alphaFunc(new osg::AlphaFunc(
                                    mode, Misc::StringUtils::toNumeric<float>(descriptionParts.at(2), 0.0f)));
                                node.getStateSet()->setAttributeAndModes(alphaFunc, osg::StateAttribute::ON);
                            }
                        }

                        if (descriptionParts.size() > (0) && descriptionParts.at(0) == "bodypart")
                        {
                            SceneUtil::FindByClassVisitor osgaRigFinder("RigGeometryHolder");
                            node.accept(osgaRigFinder);
                            for (osg::Node* foundRigNode : osgaRigFinder.mFoundNodes)
                            {
                                if (auto* rigGeometryHolder = dynamic_cast<SceneUtil::RigGeometryHolder*>(foundRigNode))
                                    mRigGeometryHolders.emplace_back(
                                        osg::ref_ptr<SceneUtil::RigGeometryHolder>(rigGeometryHolder));
                                else
                                    Log(Debug::Error) << "Converted RigGeometryHolder is of a wrong type.";
                            }

                            if (!mRigGeometryHolders.empty())
                            {
                                osgAnimation::RigGeometry::FindNearestParentSkeleton skeletonFinder;
                                mRigGeometryHolders[0]->accept(skeletonFinder);
                                if (skeletonFinder._root.valid())
                                    mSkeleton = skeletonFinder._root;
                            }
                        }
                    }
                }

                traverse(node);
            }

        private:
            std::vector<std::string> mDescriptions;

        public:
            osgAnimation::Skeleton*
                mSkeleton; // pointer is valid only if the model is a bodypart, osg::ref_ptr<Skeleton>
            std::vector<osg::ref_ptr<SceneUtil::RigGeometryHolder>> mRigGeometryHolders;
        };

        class ReplaceAnimationUnderscoresVisitor : public osg::NodeVisitor
        {
        public:
            ReplaceAnimationUnderscoresVisitor()
                : osg::NodeVisitor(osg::NodeVisitor::TRAVERSE_ALL_CHILDREN)
            {
            }

            void apply(osg::Node& node) override
            {
                // NOTE: MUST update the animation manager names first!
                if (auto* animationManager
                    = dynamic_cast<osgAnimation::BasicAnimationManager*>(node.getUpdateCallback()))
                    renameAnimationChannelTargets(*animationManager);

                // Then, any applicable node names
                if (auto* rigGeometry = dynamic_cast<osgAnimation::RigGeometry*>(&node))
                {
                    renameNode(*rigGeometry);
                    updateVertexInfluenceMap(*rigGeometry);
                }
                else if (auto* matrixTransform = dynamic_cast<osg::MatrixTransform*>(&node))
                {
                    renameNode(*matrixTransform);
                    renameUpdateCallbacks(*matrixTransform);
                }

                traverse(node);
            }

        private:
            inline void renameNode(osg::Node& node)
            {
                node.setName(Misc::StringUtils::underscoresToSpaces(node.getName()));
            }

            void renameUpdateCallbacks(osg::MatrixTransform& node)
            {
                osg::Callback* cb = node.getUpdateCallback();
                while (cb)
                {
                    auto* animCb = dynamic_cast<osgAnimation::AnimationUpdateCallback<osg::NodeCallback>*>(cb);
                    if (animCb)
                    {
                        std::string newAnimCbName = Misc::StringUtils::underscoresToSpaces(animCb->getName());
                        animCb->setName(newAnimCbName);
                    }
                    cb = cb->getNestedCallback();
                }
            }

            void updateVertexInfluenceMap(osgAnimation::RigGeometry& rig)
            {
                osgAnimation::VertexInfluenceMap* vertexInfluenceMap = rig.getInfluenceMap();
                if (!vertexInfluenceMap)
                    return;

                std::vector<std::pair<std::string, std::string>> renameList;
                for (const auto& [oldBoneName, _] : *vertexInfluenceMap)
                {
                    const std::string newBoneName = Misc::StringUtils::underscoresToSpaces(oldBoneName);
                    if (newBoneName != oldBoneName)
                        renameList.emplace_back(oldBoneName, newBoneName);
                }

                for (const auto& [oldName, newName] : renameList)
                {
                    if (!vertexInfluenceMap->contains(newName))
                        (*vertexInfluenceMap)[newName] = std::move((*vertexInfluenceMap)[oldName]);
                    vertexInfluenceMap->erase(oldName);
                }
            }

            void renameAnimationChannelTargets(osgAnimation::BasicAnimationManager& animManager)
            {
                for (const osgAnimation::Animation* animation : animManager.getAnimationList())
                {
                    if (animation)
                    {
                        const osgAnimation::ChannelList& channels = animation->getChannels();
                        for (osgAnimation::Channel* channel : channels)
                            channel->setTargetName(Misc::StringUtils::underscoresToSpaces(channel->getTargetName()));
                    }
                }
            }
        };
    }

    std::uint64_t geometryBytes(osg::Node& node)
    {
        ArrayBytesVisitor visitor;
        node.accept(visitor);
        return visitor.mBytes;
    }

    SceneManager::SceneManager(const VFS::Manager* vfs, Resource::ImageManager* imageManager,
        Resource::NifFileManager* nifFileManager, Resource::BgsmFileManager* bgsmFileManager,
        Resource::SptFileManager* sptFileManager, CacheBudget& budget)
        : BudgetedNodeResourceManager<std::string>(vfs, budget)
        , mShaderManager(new Shader::ShaderManager)
        , mSharedStateManager(new SharedStateManager)
        , mImageManager(imageManager)
        , mNifFileManager(nifFileManager)
        , mBgsmFileManager(bgsmFileManager)
        , mSptFileManager(sptFileManager)
        , mMinFilter(osg::Texture::LINEAR_MIPMAP_LINEAR)
        , mMagFilter(osg::Texture::LINEAR)
        , mMaxAnisotropy(1.f)
        , mParticleSystemMask(~0u)
    {
        // Before any model is read: an .osgt model, the error marker among them, names OpenMW's own classes.
        SceneUtil::registerSerializers();
    }

    void SceneManager::recreateShaders(
        const osg::ref_ptr<osg::Node>& node, const std::string& shaderPrefix, const osg::Program* programTemplate)
    {
        if (mPrograms == ModelPrograms::Omitted)
            return;

        osg::ref_ptr<Shader::ShaderVisitor> shaderVisitor(createShaderVisitor(shaderPrefix));
        shaderVisitor->setAllowedToModifyStateSets(false);
        shaderVisitor->setProgramTemplate(programTemplate);
        node->accept(*shaderVisitor);
    }

    void SceneManager::reinstateRemovedState(const osg::ref_ptr<osg::Node>& node)
    {
        osg::ref_ptr<Shader::ReinstateRemovedStateVisitor> reinstateRemovedStateVisitor
            = new Shader::ReinstateRemovedStateVisitor(false);
        node->accept(*reinstateRemovedStateVisitor);
    }

    void SceneManager::setSupportsClusteredLighting(bool supported)
    {
        mSupportsClusteredLighting = supported;
    }

    bool SceneManager::isClusteredLightingSupported() const
    {
        return mSupportsClusteredLighting;
    }

    void SceneManager::setConvertAlphaTestToAlphaToCoverage(bool convert)
    {
        mConvertAlphaTestToAlphaToCoverage = convert;
    }

    void SceneManager::setAdjustCoverageForAlphaTest(bool adjustCoverage)
    {
        mAdjustCoverageForAlphaTest = adjustCoverage;
    }

    void SceneManager::setOpaqueDepthTex(osg::ref_ptr<osg::Texture> texturePing, osg::ref_ptr<osg::Texture> texturePong)
    {
        mOpaqueDepthTex = { std::move(texturePing), std::move(texturePong) };
    }

    osg::ref_ptr<osg::Texture> SceneManager::getOpaqueDepthTex(std::size_t frame)
    {
        return mOpaqueDepthTex[frame % 2];
    }

    void SceneManager::setOpaqueColorTex(osg::ref_ptr<osg::Texture> texturePing, osg::ref_ptr<osg::Texture> texturePong)
    {
        mOpaqueColorTex = { std::move(texturePing), std::move(texturePong) };
    }

    osg::ref_ptr<osg::Texture> SceneManager::getOpaqueColorTex(std::size_t frame)
    {
        return mOpaqueColorTex[frame % 2];
    }

    SceneManager::~SceneManager()
    {
        // this has to be defined in the .cpp file as we can't delete incomplete types
    }

    Shader::ShaderManager& SceneManager::getShaderManager()
    {
        return *mShaderManager.get();
    }

    void SceneManager::setShaderPath(const std::filesystem::path& path)
    {
        mShaderManager->setShaderPath(path);
    }

    bool SceneManager::checkLoaded(VFS::Path::NormalizedView name, double timeStamp)
    {
        return mCache->checkIn(name);
    }

    void SceneManager::setUpNormalsRTForStateSet(osg::StateSet* stateset, bool enabled)
    {
        if (!getSupportsNormalsRT())
            return;
        stateset->setAttributeAndModes(new osg::ColorMaski(1, enabled, enabled, enabled, enabled));

        if (enabled)
            stateset->setAttributeAndModes(new osg::Disablei(GL_BLEND, 1));
    }

    namespace
    {
        /// @brief Callback to read image files from the VFS.
        class ImageReadCallback : public osgDB::ReadFileCallback
        {
        public:
            explicit ImageReadCallback(Resource::ImageManager* imageMgr)
                : mImageManager(imageMgr)
            {
            }

            osgDB::ReaderWriter::ReadResult readImage(
                const std::string& filename, const osgDB::Options* options) override
            {
                auto filePath = Files::pathFromUnicodeString(filename);
                if (filePath.is_absolute())
                    // It is a hack. Needed because either OSG or libcollada-dom tries to make an absolute path from
                    // our relative VFS path by adding current working directory.
                    filePath = std::filesystem::relative(filename, osgDB::getCurrentWorkingDirectory());
                try
                {
                    return osgDB::ReaderWriter::ReadResult(
                        mImageManager->getModelImage(VFS::Path::toNormalized(Files::pathToUnicodeString(filePath))),
                        osgDB::ReaderWriter::ReadResult::FILE_LOADED);
                }
                catch (std::exception& e)
                {
                    return osgDB::ReaderWriter::ReadResult(e.what());
                }
            }

        private:
            Resource::ImageManager* mImageManager;
        };

        osg::ref_ptr<osg::Node> loadNonNif(
            VFS::Path::NormalizedView normalizedFilename, std::istream& model, Resource::ImageManager* imageManager)
        {
            const std::string_view ext = Misc::getFileExtension(normalizedFilename.value());
            const bool isColladaFile = ext == "dae";
            osgDB::ReaderWriter* reader = osgDB::Registry::instance()->getReaderWriterForExtension(std::string(ext));
            if (!reader)
                throw std::runtime_error(
                    std::format("Error loading {}: no readerwriter for '{}' found", normalizedFilename.value(), ext));

            osg::ref_ptr<osgDB::Options> options(new osgDB::Options);
            // Set a ReadFileCallback so that image files referenced in the model are read from our virtual file system
            // instead of the osgDB. Note, for some formats (.obj/.mtl) that reference other (non-image) files a
            // findFileCallback would be necessary. but findFileCallback does not support virtual files, so we can't
            // implement it.
            options->setReadFileCallback(new ImageReadCallback(imageManager));
            if (isColladaFile)
                options->setOptionString("daeUseSequencedTextureUnits");

            const std::array<std::uint64_t, 2> fileHash = Files::getHash(normalizedFilename.value(), model);

            // OSG's COLLADA reader copies a stream into a buffer of its length alone and hands that to
            // collada-dom as a C string, which reads on to the first nought byte: whatever the heap held
            // past the buffer decided whether a document parsed ("Extra content at the end of the
            // document"), so which models loaded followed the order the game read them in. A nought at
            // the end of the bytes ends the read where the file does.
            std::istringstream terminated;
            std::istream* source = &model;
            if (isColladaFile)
            {
                std::string bytes{ std::istreambuf_iterator<char>(model), std::istreambuf_iterator<char>() };
                bytes.push_back('\0');
                terminated.str(std::move(bytes));
                source = &terminated;
            }

            osgDB::ReaderWriter::ReadResult result = reader->readNode(*source, options);
            if (!result.success())
                throw std::runtime_error(std::format("Error loading {}: {} code {}", normalizedFilename.value(),
                    result.message(), static_cast<std::int32_t>(result.status())));

            // Recognize and hide collision node
            std::uint32_t hiddenNodeMask = 0;
            SceneUtil::FindByNameVisitor nameFinder("Collision");

            auto node = result.getNode();
            node->accept(nameFinder);
            if (nameFinder.mFoundNode)
                nameFinder.mFoundNode->setNodeMask(hiddenNodeMask);

            // Recognize and convert osgAnimation::RigGeometry to OpenMW-optimized type
            SceneUtil::FindByClassVisitor rigFinder("RigGeometry");
            node->accept(rigFinder);

            // If a collada file with rigs, we should replace underscores with spaces
            if (isColladaFile && !rigFinder.mFoundNodes.empty())
            {
                ReplaceAnimationUnderscoresVisitor renamingVisitor;
                node->accept(renamingVisitor);
            }

            // Replace osg::Depth with reverse-Z-compatible SceneUtil::AutoDepth
            SceneUtil::ReplaceDepthVisitor replaceDepthVisitor;
            node->accept(replaceDepthVisitor);

            ReplaceMaterialVisitor replaceMaterialVisitor;
            node->accept(replaceMaterialVisitor);

            for (osg::Node* foundRigNode : rigFinder.mFoundNodes)
            {
                if (foundRigNode->libraryName() == std::string_view("osgAnimation"))
                {
                    auto* foundRigGeometry = static_cast<osgAnimation::RigGeometry*>(foundRigNode);

                    // The state set shared and not copied, as the holder takes the source's below. A copy
                    // copies its textures' images by OpenSceneGraph's own count, which the Windows build
                    // makes four bytes a pixel for a block format with no chain: 4 MiB read from a 1024 by
                    // 1024 DXT5's one.
                    osg::ref_ptr<SceneUtil::RigGeometryHolder> newRig = new SceneUtil::RigGeometryHolder(
                        *foundRigGeometry, osg::CopyOp::DEEP_COPY_ALL & ~osg::CopyOp::DEEP_COPY_STATESETS);

                    if (foundRigGeometry->getStateSet())
                        newRig->setStateSet(foundRigGeometry->getStateSet());

                    if (auto* parent = dynamic_cast<osg::Group*>(foundRigGeometry->getParent(0)))
                    {
                        parent->removeChild(foundRigGeometry);
                        parent->addChild(newRig);
                    }
                }
            }

            if (isColladaFile)
            {
                Resource::ColladaDescriptionVisitor colladaDescriptionVisitor;
                node->accept(colladaDescriptionVisitor);

                if (colladaDescriptionVisitor.mSkeleton)
                {
                    if (auto* group = dynamic_cast<osg::Group*>(node))
                    {
                        group->removeChildren(0, group->getNumChildren());
                        for (const osg::ref_ptr<SceneUtil::RigGeometryHolder>& newRiggeometryHolder :
                            colladaDescriptionVisitor.mRigGeometryHolders)
                        {
                            osg::ref_ptr<osg::MatrixTransform> backToOriginTrans = new osg::MatrixTransform();

                            newRiggeometryHolder->getOrCreateUserDataContainer()->addUserObject(
                                newRiggeometryHolder->getGeometry(0));
                            backToOriginTrans->getOrCreateUserDataContainer()->addUserObject(
                                newRiggeometryHolder->getGeometry(0));

                            newRiggeometryHolder->setBodyPart(true);

                            for (std::int32_t i = 0; i < 2; ++i)
                            {
                                if (newRiggeometryHolder->getGeometry(i))
                                    newRiggeometryHolder->getGeometry(i)->setSkeleton(nullptr);
                            }

                            backToOriginTrans->addChild(newRiggeometryHolder);
                            group->addChild(backToOriginTrans);

                            node->getOrCreateUserDataContainer()->addUserObject(newRiggeometryHolder->getGeometry(0));
                        }
                    }
                }

                node->getOrCreateStateSet()->addUniform(new osg::Uniform("envMapColor", osg::Vec4f(1, 1, 1, 1)));
                node->getOrCreateStateSet()->addUniform(new osg::Uniform("useFalloff", false));
                node->getOrCreateStateSet()->addUniform(new osg::Uniform("distortionStrength", 0.f));
            }

            node->setUserValue(Misc::OsgUserValues::sFileHash,
                std::string(reinterpret_cast<const char*>(fileHash.data()), fileHash.size() * sizeof(std::uint64_t)));

            return node;
        }

        std::vector<std::string> makeSortedReservedNames()
        {
            static constexpr std::string_view names[] = {
                "Head",
                "Neck",
                "Chest",
                "Groin",
                "Right Hand",
                "Left Hand",
                "Right Wrist",
                "Left Wrist",
                "Shield Bone",
                "Right Forearm",
                "Left Forearm",
                "Right Upper Arm",
                "Left Upper Arm",
                "Right Foot",
                "Left Foot",
                "Right Ankle",
                "Left Ankle",
                "Right Knee",
                "Left Knee",
                "Right Upper Leg",
                "Left Upper Leg",
                "Right Clavicle",
                "Left Clavicle",
                "Weapon Bone",
                "Tail",
                "Bip01",
                "Root Bone",
                "BoneOffset",
                "AttachLight",
                "Arrow",
                "Camera",
                "Collision",
                "Right_Wrist",
                "Left_Wrist",
                "Shield_Bone",
                "Right_Forearm",
                "Left_Forearm",
                "Right_Upper_Arm",
                "Left_Clavicle",
                "Weapon_Bone",
                "Root_Bone",
            };

            std::vector<std::string> result;
            result.reserve(2 * std::size(names));

            for (std::string_view name : names)
            {
                result.emplace_back(name);
                std::string prefixedName("Tri ");
                prefixedName += name;
                result.push_back(std::move(prefixedName));
            }

            std::sort(result.begin(), result.end(), Misc::StringUtils::ciLess);

            return result;
        }

        osg::ref_ptr<osg::Node> load(VFS::Path::NormalizedView normalizedFilename, const VFS::Manager* vfs,
            Resource::ImageManager* imageManager, Resource::NifFileManager* nifFileManager,
            Resource::BgsmFileManager* materialMgr, Resource::SptFileManager* sptFileManager, std::uint32_t& nifVersion)
        {
            const std::string_view ext = Misc::getFileExtension(normalizedFilename.value());
            if (ext == "nif")
            {
                const Nif::NIFFilePtr file = nifFileManager->get(normalizedFilename);
                nifVersion = file->mVersion;
                return NifOsg::Loader::load(*file, imageManager, materialMgr);
            }
            else if (ext == "spt")
                return SptOsg::Loader::load(*sptFileManager->get(normalizedFilename));
            else
                return loadNonNif(normalizedFilename, *vfs->get(normalizedFilename), imageManager);
        }

        class CanOptimizeCallback : public SceneUtil::Optimizer::IsOperationPermissibleForObjectCallback
        {
        public:
            bool isReservedName(const std::string& name) const
            {
                if (name.empty())
                    return false;

                static const std::vector<std::string> reservedNames = makeSortedReservedNames();

                const auto it = Misc::partialBinarySearch(reservedNames.begin(), reservedNames.end(), name);
                return it != reservedNames.end();
            }

            bool isOperationPermissibleForObjectImplementation(
                const SceneUtil::Optimizer* optimizer, const osg::Drawable* node, std::uint32_t option) const override
            {
                if (option & SceneUtil::Optimizer::FLATTEN_STATIC_TRANSFORMS)
                {
                    if (node->asGeometry() && node->className() == std::string("Geometry"))
                        return true;
                    else
                        // ParticleSystem would have to convert space of all the processors, RigGeometry would have to
                        // convert bones... theoretically possible, but very complicated
                        return false;
                }
                return (option & optimizer->getPermissibleOptimizationsForObject(node)) != 0;
            }

            bool isOperationPermissibleForObjectImplementation(
                const SceneUtil::Optimizer* optimizer, const osg::Node* node, std::uint32_t option) const override
            {
                if (node->getNumDescriptions() > 0)
                    return false;
                if (node->getDataVariance() == osg::Object::DYNAMIC)
                    return false;
                if (isReservedName(node->getName()))
                    return false;

                return (option & optimizer->getPermissibleOptimizationsForObject(node)) != 0;
            }
        };

        bool canOptimize(
            std::string_view filename, std::uint32_t nifVersion, const SceneManager::BlacklistModelSet& blacklist)
        {
            if (blacklist.contains(filename))
                return false;

            const std::string_view::size_type slashpos = filename.find_last_of('/');
            if (slashpos != std::string_view::npos && slashpos + 1 < filename.size())
            {
                const std::string_view basename = filename.substr(slashpos + 1);
                // TES3 only: xmesh.nif can not be optimized because there are keyframes added in post
                if (nifVersion <= Nif::NIFFile::NIFVersion::VER_MW && !basename.empty() && basename[0] == 'x')
                    return false;

                // NPC skeleton files can not be optimized because of keyframes added in post
                // (most of them are usually named like 'xbase_anim.nif' anyway, but not all of them :( )
                if (basename.starts_with("base_anim") || basename.starts_with("skin"))
                    return false;
            }

            // For spell VFX, DummyXX nodes must remain intact. Not adding those to reservedNames to avoid being overly
            // cautious - instead, decide on filename
            if (filename.find("vfx_pattern") != std::string_view::npos)
                return false;
            return true;
        }

        std::uint32_t getOptimizationOptions()
        {
            using namespace SceneUtil;
            const char* env = getenv("OPENMW_OPTIMIZE");
            std::uint32_t options
                = Optimizer::FLATTEN_STATIC_TRANSFORMS | Optimizer::REMOVE_REDUNDANT_NODES | Optimizer::MERGE_GEOMETRY;
            if (env)
            {
                std::string str(env);

                if (str.find("OFF") != std::string::npos || str.find('0') != std::string::npos)
                    options = 0;

                if (str.find("~FLATTEN_STATIC_TRANSFORMS") != std::string::npos)
                    options ^= Optimizer::FLATTEN_STATIC_TRANSFORMS;
                else if (str.find("FLATTEN_STATIC_TRANSFORMS") != std::string::npos)
                    options |= Optimizer::FLATTEN_STATIC_TRANSFORMS;

                if (str.find("~REMOVE_REDUNDANT_NODES") != std::string::npos)
                    options ^= Optimizer::REMOVE_REDUNDANT_NODES;
                else if (str.find("REMOVE_REDUNDANT_NODES") != std::string::npos)
                    options |= Optimizer::REMOVE_REDUNDANT_NODES;

                if (str.find("~MERGE_GEOMETRY") != std::string::npos)
                    options ^= Optimizer::MERGE_GEOMETRY;
                else if (str.find("MERGE_GEOMETRY") != std::string::npos)
                    options |= Optimizer::MERGE_GEOMETRY;
            }
            return options;
        }
    }

    void SceneManager::shareState(const osg::ref_ptr<osg::Node>& node)
    {
        mSharedStateMutex.lock();
        mSharedStateManager->share(node.get());
        mSharedStateMutex.unlock();
    }

    osg::ref_ptr<osg::Node> SceneManager::loadErrorMarker()
    {
        constexpr VFS::Path::ExtensionView meshTypes[] = {
            VFS::Path::ExtensionView("nif"),
            VFS::Path::ExtensionView("osg"),
            VFS::Path::ExtensionView("osgt"),
            VFS::Path::ExtensionView("osgb"),
            VFS::Path::ExtensionView("osgx"),
            VFS::Path::ExtensionView("osg2"),
            VFS::Path::ExtensionView("dae"),
        };

        try
        {
            VFS::Path::Normalized path("meshes/marker_error.****");
            for (const VFS::Path::ExtensionView meshType : meshTypes)
            {
                path.changeExtension(meshType);
                if (mVFS->exists(path))
                {
                    std::uint32_t nifVersion = 0;
                    return load(
                        path, mVFS, mImageManager, mNifFileManager, mBgsmFileManager, mSptFileManager, nifVersion);
                }
            }
        }
        catch (const std::exception& e)
        {
            Log(Debug::Warning) << "Failed to load error marker:" << e.what()
                                << ", using embedded marker_error instead";
        }
        Files::IMemStream file(ErrorMarker::sValue.data(), ErrorMarker::sValue.size());
        constexpr VFS::Path::NormalizedView errorMarker("error_marker.osgt");
        return loadNonNif(errorMarker, file, mImageManager);
    }

    void SceneManager::loadSelectionMarker(
        const osg::ref_ptr<osg::Group>& parentNode, const char* markerData, std::size_t markerSize) const
    {
        Files::IMemStream file(markerData, markerSize);
        constexpr VFS::Path::NormalizedView selectionMarker("selectionmarker.osgt");
        parentNode->addChild(loadNonNif(selectionMarker, file, mImageManager));
    }

    osg::ref_ptr<osg::Node> SceneManager::cloneErrorMarker()
    {
        std::call_once(mErrorMarkerFlag, [this] { mErrorMarker = loadErrorMarker(); });

        return static_cast<osg::Node*>(mErrorMarker->clone(osg::CopyOp::DEEP_COPY_ALL));
    }

    osg::ref_ptr<const osg::Node> SceneManager::getTemplate(VFS::Path::NormalizedView path, bool compile)
    {
        return mCache->getOrLoad(path.value(), [&] {
            osg::ref_ptr<osg::Node> loaded = loadTemplate(path, compile);
            const std::uint64_t bytes = geometryBytes(*loaded);
            return Loaded<osg::ref_ptr<osg::Node>>{ .mValue = std::move(loaded), .mBytes = bytes };
        });
    }

    osg::ref_ptr<osg::Node> SceneManager::loadTemplate(VFS::Path::NormalizedView path, bool compile)
    {
        // What a crash while the model is read and readied names, on whichever thread loads it.
        const Crash::NoteScope noted("loading the model \"{}\"", path.value());
        osg::ref_ptr<osg::Node> loaded;
        std::uint32_t nifVersion = 0;
        try
        {
            loaded = load(path, mVFS, mImageManager, mNifFileManager, mBgsmFileManager, mSptFileManager, nifVersion);
        }
        catch (const std::exception& e)
        {
            Log(Debug::Error) << "Failed to load '" << path << "': " << e.what() << ", using marker_error instead";
            loaded = cloneErrorMarker();
        }

        // set filtering settings
        SetFilterSettingsVisitor setFilterSettingsVisitor(mMinFilter, mMagFilter, mMaxAnisotropy);
        loaded->accept(setFilterSettingsVisitor);
        SetFilterSettingsControllerVisitor setFilterSettingsControllerVisitor(mMinFilter, mMagFilter, mMaxAnisotropy);
        loaded->accept(setFilterSettingsControllerVisitor);

        if (mPrograms == ModelPrograms::Rasterized)
        {
            osg::ref_ptr<Shader::ShaderVisitor> shaderVisitor(createShaderVisitor());
            loaded->accept(*shaderVisitor);
        }
        else
        {
            Shader::MapVisitor maps(mAutoMaps, *mImageManager);
            loaded->accept(maps);
        }

        if (canOptimize(path.value(), nifVersion, mOptimizerBlacklist))
        {
            SceneUtil::Optimizer optimizer;
            optimizer.setSharedStateManager(mSharedStateManager, &mSharedStateMutex);
            optimizer.setIsOperationPermissibleForObjectCallback(new CanOptimizeCallback);

            static const std::uint32_t options = getOptimizationOptions() | SceneUtil::Optimizer::SHARE_DUPLICATE_STATE;

            optimizer.optimize(loaded, options);
        }
        else
            shareState(loaded);

        if (compile && mIncrementalCompileOperation)
            mIncrementalCompileOperation->add(loaded);
        else
            loaded->getBound();

        // **The file it was read from, on its root**, which marks the root as a model's and names the model to what
        // reads the scene.
        loaded->setUserValue(Misc::OsgUserValues::sFilePath, std::string(path.value()));
        if (mModelDeriver != nullptr)
            mModelDeriver->derive(*loaded);
        return loaded;
    }

    osg::ref_ptr<osg::Node> SceneManager::getInstance(VFS::Path::NormalizedView path)
    {
        return getInstance(getTemplate(path));
    }

    osg::ref_ptr<osg::Node> SceneManager::cloneNode(const osg::Node* base)
    {
        SceneUtil::CopyOp copyop;
        if (const osg::Drawable* drawable = base->asDrawable())
        {
            if (drawable->asGeometry())
            {
                Log(Debug::Warning) << "SceneManager::cloneNode: attempting to clone osg::Geometry. For safety reasons "
                                       "this will be expensive. Consider avoiding this call.";
                copyop.setCopyFlags(
                    copyop.getCopyFlags() | osg::CopyOp::DEEP_COPY_ARRAYS | osg::CopyOp::DEEP_COPY_PRIMITIVES);
            }
        }
        osg::ref_ptr<osg::Node> cloned = static_cast<osg::Node*>(base->clone(copyop));

        copyop.remapControllerTargets();

        // add a ref to the original template to help verify the safety of shallow cloning operations
        // in addition, if this node is managed by a cache, we hint to the cache that it's still being used and should
        // be kept in cache
        SceneUtil::addTemplateRef(*cloned, base);
        return cloned;
    }

    osg::ref_ptr<osg::Node> SceneManager::getInstance(const osg::Node* base)
    {
        osg::ref_ptr<osg::Node> cloned = cloneNode(base);
        // we can skip any scene graphs without update callbacks since we know that particle emitters will have an
        // update callback set
        if (cloned->getNumChildrenRequiringUpdateTraversal() > 0)
        {
            InitParticlesVisitor visitor(mParticleSystemMask);
            cloned->accept(visitor);
        }

        return cloned;
    }

    osg::ref_ptr<osg::Node> SceneManager::getInstance(VFS::Path::NormalizedView path, osg::Group* parentNode)
    {
        osg::ref_ptr<osg::Node> cloned = getInstance(path);
        attachTo(cloned, parentNode);
        return cloned;
    }

    void SceneManager::attachTo(osg::Node* instance, osg::Group* parentNode) const
    {
        parentNode->addChild(instance);
    }

    void SceneManager::releaseGLObjects(osg::State* state)
    {
        mCache->releaseGLObjects(state);

        mShaderManager->releaseGLObjects(state);

        std::scoped_lock lock(mSharedStateMutex);
        mSharedStateManager->releaseGLObjects(state);
    }

    void SceneManager::setIncrementalCompileOperation(osgUtil::IncrementalCompileOperation* ico)
    {
        mIncrementalCompileOperation = ico;
    }

    osgUtil::IncrementalCompileOperation* SceneManager::getIncrementalCompileOperation()
    {
        return mIncrementalCompileOperation.get();
    }

    Resource::ImageManager* SceneManager::getImageManager()
    {
        return mImageManager;
    }

    void SceneManager::setParticleSystemMask(std::uint32_t mask)
    {
        mParticleSystemMask = mask;
    }

    void SceneManager::setFilterSettings(
        const std::string& magfilter, const std::string& minfilter, const std::string& mipmap, float maxAnisotropy)
    {
        osg::Texture::FilterMode min = osg::Texture::LINEAR;
        osg::Texture::FilterMode mag = osg::Texture::LINEAR;

        if (magfilter == "nearest")
            mag = osg::Texture::NEAREST;
        else if (magfilter != "linear")
            Log(Debug::Warning) << "Warning: Invalid texture mag filter: " << magfilter;

        if (minfilter == "nearest")
            min = osg::Texture::NEAREST;
        else if (minfilter != "linear")
            Log(Debug::Warning) << "Warning: Invalid texture min filter: " << minfilter;

        if (mipmap == "nearest")
        {
            if (min == osg::Texture::NEAREST)
                min = osg::Texture::NEAREST_MIPMAP_NEAREST;
            else if (min == osg::Texture::LINEAR)
                min = osg::Texture::LINEAR_MIPMAP_NEAREST;
        }
        else if (mipmap != "none")
        {
            if (mipmap != "linear")
                Log(Debug::Warning) << "Warning: Invalid texture mipmap: " << mipmap;
            if (min == osg::Texture::NEAREST)
                min = osg::Texture::NEAREST_MIPMAP_LINEAR;
            else if (min == osg::Texture::LINEAR)
                min = osg::Texture::LINEAR_MIPMAP_LINEAR;
        }

        mMinFilter = min;
        mMagFilter = mag;
        mMaxAnisotropy = std::max(1.f, maxAnisotropy);

        SetFilterSettingsControllerVisitor setFilterSettingsControllerVisitor(mMinFilter, mMagFilter, mMaxAnisotropy);
        SetFilterSettingsVisitor setFilterSettingsVisitor(mMinFilter, mMagFilter, mMaxAnisotropy);

        mCache->accept(setFilterSettingsVisitor);
        mCache->accept(setFilterSettingsControllerVisitor);
    }

    void SceneManager::applyFilterSettings(osg::Texture* tex)
    {
        tex->setFilter(osg::Texture::MIN_FILTER, mMinFilter);
        tex->setFilter(osg::Texture::MAG_FILTER, mMagFilter);
        tex->setMaxAnisotropy(mMaxAnisotropy);
    }

    void SceneManager::setUnRefImageDataAfterApply(bool unref)
    {
        mUnRefImageDataAfterApply = unref;
    }

    void SceneManager::updateCache(double referenceTime)
    {
        BudgetedNodeResourceManager<std::string>::updateCache(referenceTime);

        mSharedStateMutex.lock();
        mSharedStateManager->prune();
        mSharedStateMutex.unlock();

        if (mIncrementalCompileOperation)
        {
            std::scoped_lock lock(*mIncrementalCompileOperation->getToCompiledMutex());
            osgUtil::IncrementalCompileOperation::CompileSets& sets = mIncrementalCompileOperation->getToCompile();
            for (auto it = sets.begin(); it != sets.end();)
            {
                std::int32_t refcount = (*it)->_subgraphToCompile->referenceCount();
                if ((*it)->_subgraphToCompile->asDrawable())
                    refcount -= 1; // ref by CompileList.
                if (refcount <= 2) // ref by ObjectCache + ref by _subgraphToCompile.
                {
                    // no other ref = not needed anymore.
                    it = sets.erase(it);
                }
                else
                    ++it;
            }
        }
    }

    void SceneManager::letGo(std::span<const std::string> paths)
    {
        for (const std::string& path : paths)
        {
            mCache->removeFromObjectCache(path);
            mNifFileManager->removeFromCache(path);
            mSptFileManager->removeFromCache(path);
            mImageManager->removeFromCache(path);
        }

        std::scoped_lock lock(mSharedStateMutex);
        mSharedStateManager->prune();
    }

    void SceneManager::clearCache()
    {
        BudgetedNodeResourceManager<std::string>::clearCache();

        std::scoped_lock lock(mSharedStateMutex);
        mSharedStateManager->clearCache();
    }

    void SceneManager::reportStats(std::uint32_t frameNumber, osg::Stats* stats) const
    {
        if (mIncrementalCompileOperation)
        {
            std::scoped_lock lock(*mIncrementalCompileOperation->getToCompiledMutex());
            stats->setAttribute(
                frameNumber, "Compiling", static_cast<double>(mIncrementalCompileOperation->getToCompile().size()));
        }

        {
            std::scoped_lock lock(mSharedStateMutex);
            stats->setAttribute(
                frameNumber, "Texture", static_cast<double>(mSharedStateManager->getNumSharedTextures()));
            stats->setAttribute(
                frameNumber, "StateSet", static_cast<double>(mSharedStateManager->getNumSharedStateSets()));
        }

        Resource::reportStats("Node", frameNumber, mCache->getStats(), *stats);
    }

    osg::ref_ptr<Shader::ShaderVisitor> SceneManager::createShaderVisitor(const std::string& shaderPrefix)
    {
        osg::ref_ptr<Shader::ShaderVisitor> shaderVisitor(
            new Shader::ShaderVisitor(*mShaderManager.get(), *mImageManager, shaderPrefix));
        shaderVisitor->setAutoMaps(mAutoMaps);
        shaderVisitor->setConvertAlphaTestToAlphaToCoverage(mConvertAlphaTestToAlphaToCoverage);
        shaderVisitor->setAdjustCoverageForAlphaTest(mAdjustCoverageForAlphaTest);
        shaderVisitor->setSupportsNormalsRT(mSupportsNormalsRT);
        shaderVisitor->setWeatherParticleOcclusion(mWeatherParticleOcclusion);
        return shaderVisitor;
    }
}
