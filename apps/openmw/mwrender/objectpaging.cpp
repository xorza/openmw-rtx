#include "objectpaging.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <osg/LOD>
#include <osg/MatrixTransform>
#include <osg/Sequence>
#include <osg/Switch>
#include <osgAnimation/BasicAnimationManager>
#include <osgParticle/ParticleProcessor>
#include <osgParticle/ParticleSystemUpdater>
#include <osgUtil/IncrementalCompileOperation>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/scriptmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwclass/esm4base.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <components/esm/gameformat.hpp>
#include <components/esm/path.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/esm4/loadacti.hpp>
#include <components/esm4/loadcont.hpp>
#include <components/esm4/loaddoor.hpp>
#include <components/esm4/loadfurn.hpp>
#include <components/esm4/loadstat.hpp>
#include <components/esm4/loadtree.hpp>
#include <components/esm4/loadwrld.hpp>
#include <components/misc/pathhelpers.hpp>
#include <components/misc/resourcehelpers.hpp>
#include <components/misc/rng.hpp>
#include <components/nifosg/autotransform.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/sceneutil/billboardgeometry.hpp>
#include <components/sceneutil/lightmanager.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/optimizer.hpp>
#include <components/sceneutil/positionattitudetransform.hpp>
#include <components/sceneutil/riggeometry.hpp>
#include <components/sceneutil/riggeometryosgaextension.hpp>
#include <components/sceneutil/templateref.hpp>
#include <components/sceneutil/userdata.hpp>
#include <components/sceneutil/util.hpp>
#include <components/settings/values.hpp>
#include <components/vfs/manager.hpp>

#include "objectstorage.hpp"
#include "vismask.hpp"

namespace MWRender
{

    namespace
    {
        constexpr float sLargeRefLODGridDistance = 5.5f;

        // The paging's own kinds unless a caller names others: what a chunk stands, and never a light
        bool typeFilter(std::int32_t type, bool far, Terrain::RefKinds kinds = Terrain::RefKinds::Paged)
        {
            if (type == ESM::REC_LIGH)
                return Terrain::holds(kinds, Terrain::RefKinds::Lit);
            if (!Terrain::holds(kinds, Terrain::RefKinds::Paged))
                return false;

            switch (type)
            {
                case ESM::REC_STAT:
                case ESM::REC_ACTI:
                case ESM::REC_DOOR:
                case ESM::REC_STAT4:
                case ESM::REC_DOOR4:
                case ESM::REC_TREE4:
                    return true;
                case ESM::REC_CONT:
                case ESM::REC_ACTI4:
                case ESM::REC_CONT4:
                case ESM::REC_FURN4:
                    return !far;

                default:
                    return false;
            }
        }

        VFS::Path::Normalized getDistantModel(std::int32_t type, ESM::RefId id, const ESM::GameFormat gameFormat,
            const MWWorld::ESMStore& store, const VFS::Path::Normalized& model, std::uint8_t lod,
            const VFS::Manager& vfs)
        {
            // Use name patterns to guess the LOD mesh's name
            if (gameFormat < ESM::GameFormat::TES5) // TODO: better TES4-FNV handling
                return Misc::ResourceHelpers::getLODMeshName(gameFormat, model, vfs, lod);

            if (type == ESM::REC_TREE4 && gameFormat == ESM::GameFormat::TES5)
            {
                // TODO: Replace with LODs from .btt files
                std::string path(model.value());
                if (const std::size_t pos = Misc::findExtension(path); pos != std::string::npos)
                {
                    path.insert(pos, "_lod_flat");
                    VFS::Path::Normalized flat(std::move(path));
                    if (vfs.exists(flat))
                        return flat;
                }
                return model;
            }

            // Use mesh paths and flags directly from the record
            if (type == ESM::REC_STAT4)
            {
                const ESM4::Static* record = store.get<ESM4::Static>().searchStatic(id);
                if (record != nullptr && record->isFlaggedHasDistantLOD())
                {
                    // mLOD starts at 4 cells, so subtracting 2 from the lod level maps it to the correct indexes
                    const std::int32_t last = static_cast<std::int32_t>(record->mLOD.size()) - 1;
                    const std::int32_t target = std::min(static_cast<std::int32_t>(lod) - 2, last);

                    // Find the first LOD level more or as-detailed as the target
                    for (std::int32_t level = target; level >= 0; --level)
                    {
                        const std::string& levelModel = record->mLOD[static_cast<std::size_t>(level)];
                        if (levelModel.empty())
                            continue;
                        VFS::Path::Normalized path
                            = Misc::ResourceHelpers::correctMeshPath(VFS::Path::Normalized(levelModel));
                        if (vfs.exists(path))
                            return path;
                    }
                    return model;
                }
            }
            return {};
        }

        template <typename Record>
        VFS::Path::Normalized getEsm4Model(const Record& record)
        {
            if (record == nullptr)
                return {};
            if (MWClass::ESM4Impl::isFlaggedMarker(*record) && !MWClass::ESM4Impl::isFlaggedHasDistantLOD(*record))
                return {};
            // TODO: There should be a better way to hide unflagged markers
            if (MWClass::ESM4Impl::isMarkerModel(record->mModel.getOriginal()))
                return {};
            return record->mModel.getNormalized();
        }

        VFS::Path::Normalized getModel(std::int32_t type, ESM::RefId id, const MWWorld::ESMStore& store)
        {
            switch (type)
            {
                case ESM::REC_STAT:
                    return store.get<ESM::Static>().searchStatic(id)->mModel.getNormalized();
                case ESM::REC_ACTI:
                    return store.get<ESM::Activator>().searchStatic(id)->mModel.getNormalized();
                case ESM::REC_DOOR:
                    return store.get<ESM::Door>().searchStatic(id)->mModel.getNormalized();
                case ESM::REC_CONT:
                    return store.get<ESM::Container>().searchStatic(id)->mModel.getNormalized();
                case ESM::REC_STAT4:
                    return getEsm4Model(store.get<ESM4::Static>().searchStatic(id));
                case ESM::REC_DOOR4:
                    return getEsm4Model(store.get<ESM4::Door>().searchStatic(id));
                case ESM::REC_TREE4:
                    return getEsm4Model(store.get<ESM4::Tree>().searchStatic(id));
                case ESM::REC_ACTI4:
                    return getEsm4Model(store.get<ESM4::Activator>().searchStatic(id));
                case ESM::REC_CONT4:
                    return getEsm4Model(store.get<ESM4::Container>().searchStatic(id));
                case ESM::REC_FURN4:
                    return getEsm4Model(store.get<ESM4::Furniture>().searchStatic(id));
                default:
                    return {};
            }
        }
    }

    osg::ref_ptr<osg::Node> ObjectPaging::getChunk(float size, const osg::Vec2f& center, std::uint8_t /*lod*/,
        std::uint32_t lodFlags, bool activeGrid, const osg::Vec3f& viewPoint, bool compile)
    {
        if (activeGrid && !mActiveGrid)
            return nullptr;

        const ChunkId id = std::make_tuple(center, size, activeGrid);

        if (const osg::ref_ptr<osg::Object> obj = mCache->getRefFromObjectCache(id))
            return static_cast<osg::Node*>(obj.get());

        const auto lod = static_cast<std::uint8_t>(lodFlags >> (4 * 4));
        osg::ref_ptr<osg::Node> node = createChunk(size, center, activeGrid, viewPoint, compile, lod);
        mCache->addEntryToObjectCache(id, node.get());
        return node;
    }

    namespace
    {
        class CanOptimizeCallback : public SceneUtil::Optimizer::IsOperationPermissibleForObjectCallback
        {
        public:
            bool isOperationPermissibleForObjectImplementation(
                const SceneUtil::Optimizer* optimizer, const osg::Drawable* node, std::uint32_t option) const override
            {
                return true;
            }
            bool isOperationPermissibleForObjectImplementation(
                const SceneUtil::Optimizer* optimizer, const osg::Node* node, std::uint32_t option) const override
            {
                return (node->getDataVariance() != osg::Object::DYNAMIC);
            }
        };

        using LODRange = osg::LOD::MinMaxPair;

        LODRange intersection(const LODRange& left, const LODRange& right)
        {
            return { std::max(left.first, right.first), std::min(left.second, right.second) };
        }

        bool empty(const LODRange& r)
        {
            return r.first >= r.second;
        }

        LODRange operator/(const LODRange& r, float div)
        {
            return { r.first / div, r.second / div };
        }

        class CopyOp : public osg::CopyOp
        {
        public:
            bool mActiveGrid = false;
            LODRange mDistances = { 0.f, 0.f };
            osg::Node::NodeMask mCopyMask = ~0u;

            CopyOp(bool activeGrid, osg::Node::NodeMask copyMask)
                : mActiveGrid(activeGrid)
                , mCopyMask(copyMask)
            {
            }

            void copy(const osg::Node* toCopy, osg::Group* attachTo)
            {
                const osg::Group* groupToCopy = toCopy->asGroup();
                if (toCopy->getStateSet() || toCopy->asTransform() || !groupToCopy)
                    attachTo->addChild(operator()(toCopy));
                else
                {
                    for (std::uint32_t i = 0; i < groupToCopy->getNumChildren(); ++i)
                        attachTo->addChild(operator()(groupToCopy->getChild(i)));
                }
            }

            osg::Node* operator()(const osg::Node* node) const override
            {
                if (!(node->getNodeMask() & mCopyMask))
                    return nullptr;

                if (const osg::Drawable* d = node->asDrawable())
                    return operator()(d);

                if (dynamic_cast<const osgParticle::ParticleProcessor*>(node))
                    return nullptr;
                if (dynamic_cast<const osgParticle::ParticleSystemUpdater*>(node))
                    return nullptr;

                if (const osg::Switch* sw = node->asSwitch())
                {
                    auto* n = new osg::Group;
                    for (std::uint32_t i = 0; i < sw->getNumChildren(); ++i)
                        if (sw->getValue(i))
                            n->addChild(operator()(sw->getChild(i)));
                    n->setDataVariance(osg::Object::STATIC);
                    return n;
                }
                if (const auto* lod = dynamic_cast<const osg::LOD*>(node))
                {
                    std::vector<std::pair<osg::ref_ptr<osg::Node>, LODRange>> children;
                    for (std::uint32_t i = 0; i < lod->getNumChildren(); ++i)
                        if (const auto r = intersection(lod->getRangeList()[i], mDistances); !empty(r))
                            children.emplace_back(operator()(lod->getChild(i)), lod->getRangeList()[i]);
                    if (children.empty())
                        return nullptr;

                    if (children.size() == 1)
                        return children.front().first.release();
                    else
                    {
                        auto* n = new osg::LOD;
                        for (const auto& [child, range] : children)
                            n->addChild(child, range.first, range.second);
                        n->setRangeMode(lod->getRangeMode());
                        n->setCenterMode(lod->getCenterMode());
                        n->setCenter(lod->getCenter());
                        n->setRadius(lod->getRadius());
                        n->setDataVariance(osg::Object::STATIC);
                        return n;
                    }
                }
                if (const auto* sq = dynamic_cast<const osg::Sequence*>(node))
                {
                    auto* n = new osg::Group;
                    n->addChild(operator()(
                        sq->getChild(sq->getValue() != -1 ? static_cast<std::uint32_t>(sq->getValue()) : 0)));
                    n->setDataVariance(osg::Object::STATIC);
                    return n;
                }

                if (!mActiveGrid)
                {
                    if (const auto* autoTransform = dynamic_cast<const NifOsg::AutoTransform*>(node))
                    {
                        auto* n = new osg::MatrixTransform();
                        n->setMatrix(autoTransform->computeMatrix(nullptr));

                        for (std::uint32_t i = 0; i < autoTransform->getNumChildren(); ++i)
                            if (osg::Node* clonedChild = operator()(autoTransform->getChild(i)))
                                n->addChild(clonedChild);

                        n->setDataVariance(osg::Object::STATIC);

                        handleCallbacks(node, n);

                        return n;
                    }
                }

                auto* cloned = static_cast<osg::Node*>(node->clone(*this));
                if (!mActiveGrid)
                    cloned->setDataVariance(osg::Object::STATIC);
                cloned->setUserDataContainer(nullptr);
                cloned->setName("");

                handleCallbacks(node, cloned);

                return cloned;
            }

            void handleCallbacks(const osg::Node* node, osg::Node* cloned) const
            {
                for (const osg::Callback* callback = node->getCullCallback(); callback != nullptr;
                    callback = callback->getNestedCallback())
                {
                    if (node->getCullCallback()->getNestedCallback())
                    {
                        osg::Callback* clonedCallback = osg::clone(callback, osg::CopyOp::SHALLOW_COPY);
                        clonedCallback->setNestedCallback(nullptr);
                        cloned->addCullCallback(clonedCallback);
                    }
                    else
                        cloned->addCullCallback(const_cast<osg::Callback*>(callback));
                }
            }
            osg::Drawable* operator()(const osg::Drawable* drawable) const override
            {
                if (!(drawable->getNodeMask() & mCopyMask))
                    return nullptr;

                if (dynamic_cast<const osgParticle::ParticleSystem*>(drawable))
                    return nullptr;

                if (dynamic_cast<const SceneUtil::OsgaRigGeometry*>(drawable))
                    return nullptr;
                if (const auto* rig = dynamic_cast<const SceneUtil::RigGeometry*>(drawable))
                    return operator()(rig->getSourceGeometry());
                if (const auto* morph = dynamic_cast<const SceneUtil::MorphGeometry*>(drawable))
                    return operator()(morph->getSourceGeometry());

                if (getCopyFlags() & DEEP_COPY_DRAWABLES)
                {
                    auto* d = static_cast<osg::Drawable*>(drawable->clone(*this));
                    d->setDataVariance(osg::Object::STATIC);
                    d->setUserDataContainer(nullptr);
                    d->setName("");
                    return d;
                }
                else
                    return const_cast<osg::Drawable*>(drawable);
            }
            osg::Callback* operator()(const osg::Callback* callback) const override { return nullptr; }
        };

        class AnalyzeVisitor : public osg::NodeVisitor
        {
        public:
            explicit AnalyzeVisitor(osg::Node::NodeMask analyzeMask)
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
                , mCurrentStateSet(nullptr)
            {
                setTraversalMask(analyzeMask);
            }

            typedef std::unordered_map<osg::StateSet*, std::uint32_t> StateSetCounter;
            struct Result
            {
                StateSetCounter mStateSetCounter;
                std::uint32_t mNumVerts = 0;
            };

            void apply(osg::Node& node) override
            {
                if (node.getStateSet())
                    mCurrentStateSet = node.getStateSet();

                if (osg::Switch* sw = node.asSwitch())
                {
                    for (std::uint32_t i = 0; i < sw->getNumChildren(); ++i)
                        if (sw->getValue(i))
                            traverse(*sw->getChild(i));
                    return;
                }
                if (auto* lod = dynamic_cast<osg::LOD*>(&node))
                {
                    for (std::uint32_t i = 0; i < lod->getNumChildren(); ++i)
                        if (const auto r = intersection(lod->getRangeList()[i], mDistances); !empty(r))
                            traverse(*lod->getChild(i));
                    return;
                }
                if (auto* sq = dynamic_cast<osg::Sequence*>(&node))
                {
                    traverse(*sq->getChild(sq->getValue() != -1 ? static_cast<std::uint32_t>(sq->getValue()) : 0));
                    return;
                }

                traverse(node);
            }
            void apply(osg::Geometry& geom) override
            {
                if (osg::Array* array = geom.getVertexArray())
                    mResult.mNumVerts += array->getNumElements();

                ++mResult.mStateSetCounter[mCurrentStateSet];
                ++mGlobalStateSetCounter[mCurrentStateSet];
            }
            Result retrieveResult()
            {
                Result result = mResult;
                mResult = Result();
                mCurrentStateSet = nullptr;
                return result;
            }
            void addInstance(const Result& result)
            {
                for (auto pair : result.mStateSetCounter)
                    mGlobalStateSetCounter[pair.first] += pair.second;
            }
            float getMergeBenefit(const Result& result)
            {
                if (result.mStateSetCounter.empty())
                    return 1;
                float mergeBenefit = 0;
                for (auto pair : result.mStateSetCounter)
                {
                    mergeBenefit += static_cast<float>(mGlobalStateSetCounter[pair.first]);
                }
                mergeBenefit /= static_cast<float>(result.mStateSetCounter.size());
                return mergeBenefit;
            }

            Result mResult;
            osg::StateSet* mCurrentStateSet;
            StateSetCounter mGlobalStateSetCounter;
            LODRange mDistances = { 0.f, 0.f };
        };

        class DebugVisitor : public osg::NodeVisitor
        {
        public:
            DebugVisitor()
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
            {
            }
            void apply(osg::Drawable& node) override
            {
                osg::ref_ptr<SceneUtil::Material> m(new SceneUtil::Material);
                osg::Vec4f color(
                    Misc::Rng::rollProbability(), Misc::Rng::rollProbability(), Misc::Rng::rollProbability(), 0.f);
                color.normalize();
                m->setDiffuse(osg::Vec4f(0.1f, 0.1f, 0.1f, 1.f));
                m->setAmbient(osg::Vec4f(0.1f, 0.1f, 0.1f, 1.f));
                m->setEmission(osg::Vec4f(color));
                m->setVertexColorMode(SceneUtil::VertexColorModes::None);
                osg::ref_ptr<osg::StateSet> stateset = node.getStateSet()
                    ? osg::clone(node.getStateSet(), osg::CopyOp::SHALLOW_COPY)
                    : new osg::StateSet;
                stateset->setAttribute(m);
                m->updateStateSet(stateset);
                node.setStateSet(stateset);
            }
        };

        class AddRefnumMarkerVisitor : public osg::NodeVisitor
        {
        public:
            explicit AddRefnumMarkerVisitor(ESM::RefNum refnum)
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
                , mRefnum(refnum)
            {
            }
            ESM::RefNum mRefnum;
            void apply(osg::Geometry& node) override
            {
                RefnumMarker marker;
                marker.mRefnum = mRefnum;
                if (osg::Array* array = node.getVertexArray())
                    marker.mNumVertices = array->getNumElements();
                SceneUtil::addUserData(node, marker);
            }
        };
    }

    ObjectPaging::ObjectPaging(Resource::SceneManager* sceneManager, ESM::RefId worldspace)
        : Resource::NodeResourceManager<ChunkId>(nullptr, Settings::cells().mCacheExpiryDelay)
        , Terrain::QuadTreeWorld::ChunkManager(worldspace)
        , mSceneManager(sceneManager)
        , mActiveGrid(Settings::terrain().mObjectPagingActiveGrid)
        , mDebugBatches(Settings::terrain().mDebugChunks)
        , mMergeFactor(Settings::terrain().mObjectPagingMergeFactor)
        , mMinSize(Settings::terrain().mObjectPagingMinSize)
        , mMinSizeMergeFactor(Settings::terrain().mObjectPagingMinSizeMergeFactor)
        , mMinSizeCostMultiplier(Settings::terrain().mObjectPagingMinSizeCostMultiplier)
        , mRefTrackerLocked(false)
    {
    }

    namespace
    {
        using PagedCellRef = Terrain::PagedCellRef;

        osg::Quat makeAttitude(const osg::Vec3f& rotation)
        {
            return osg::Quat(rotation.z(), osg::Vec3f(0, 0, -1)) * osg::Quat(rotation.y(), osg::Vec3f(0, -1, 0))
                * osg::Quat(rotation.x(), osg::Vec3f(-1, 0, 0));
        }

        const SceneUtil::BillboardGeometry* findBillboard(const osg::Node& node)
        {
            const osg::Group* group = node.asGroup();
            if (group == nullptr || group->getNumChildren() != 1)
                return nullptr;
            return dynamic_cast<const SceneUtil::BillboardGeometry*>(group->getChild(0));
        }

        // One instanced draw for every copy of a billboard in the chunk, the objects shader turns each to face the
        // camera
        osg::ref_ptr<osg::Node> createBillboardInstances(const SceneUtil::BillboardGeometry& billboard,
            const std::vector<const PagedCellRef*>& refs, const osg::Vec3f& worldCenter)
        {
            std::vector<SceneUtil::BillboardGeometry::Instance> instances;
            instances.reserve(refs.size());
            for (const PagedCellRef* ref : refs)
            {
                instances.push_back({
                    .mOrigin = ref->mPosition - worldCenter,
                    .mWidth = ref->mScale.x(),
                    .mUp = makeAttitude(ref->mRotation) * osg::Vec3f(0, 0, ref->mScale.z()),
                });
            }
            return billboard.createInstances(instances);
        }

        PagedCellRef makePagedCellRef(const ESM::CellRef& value)
        {
            return PagedCellRef{
                .mRefId = value.mRefID,
                .mRefNum = value.mRefNum,
                .mPosition = value.mPos.asVec3(),
                .mRotation = value.mPos.asRotationVec3(),
                .mScale = osg::Vec3f(value.mScale, value.mScale, value.mScale),
            };
        }

        PagedCellRef makePagedCellRef(const ESM4::Reference& value)
        {
            return PagedCellRef{
                .mRefId = value.mBaseObj,
                .mRefNum = value.mId,
                .mPosition = value.mPos.asVec3(),
                .mRotation = value.mPos.asRotationVec3(),
                .mScale = osg::Vec3f(value.mScale, value.mScale, value.mScale),
                .mHasFullLOD = value.isFlaggedHasFullLOD(),
            };
        }

        // The walks tell a sink what each reference comes to, `assign` or `erase`, in the order the
        // content files stack; the paging reduces into a map and the ray tracer's collector into a
        // buffer it keeps.
        struct RefMap
        {
            std::map<ESM::RefNum, PagedCellRef> mRefs;

            void assign(const ESM::RefNum& refNum, const PagedCellRef& ref) { mRefs.insert_or_assign(refNum, ref); }
            void erase(const ESM::RefNum& refNum) { mRefs.erase(refNum); }
        };

        template <class Sink>
        void visitESM3References(float size, const osg::Vec2i& startCell, const StaticRecords& records,
            Terrain::RefKinds kinds, ESM::ReadersCache& readers, Sink& refs)
        {
            for (std::int32_t cellX = startCell.x();
                static_cast<float>(cellX) < static_cast<float>(startCell.x()) + size; ++cellX)
            {
                for (std::int32_t cellY = startCell.y();
                    static_cast<float>(cellY) < static_cast<float>(startCell.y()) + size; ++cellY)
                {
                    const ESM::Cell* cell = records.searchExterior(cellX, cellY);
                    if (!cell)
                        continue;
                    for (std::size_t i = 0; i < cell->mContextList.size(); ++i)
                    {
                        try
                        {
                            const auto index = static_cast<std::size_t>(cell->mContextList[i].index);
                            const ESM::ReadersCache::BusyItem reader = readers.get(index);
                            cell->restore(*reader, i);
                            ESM::CellRef ref;
                            ESM::MovedCellRef cMRef;
                            bool deleted = false;
                            bool moved = false;
                            while (ESM::Cell::getNextRef(
                                *reader, ref, deleted, cMRef, moved, ESM::Cell::GetNextRefMode::LoadOnlyNotMoved))
                            {
                                if (moved)
                                    continue;

                                if (std::find(cell->mMovedRefs.begin(), cell->mMovedRefs.end(), ref.mRefNum)
                                    != cell->mMovedRefs.end())
                                    continue;

                                std::int32_t type = records.findType(ref.mRefID);
                                if (!typeFilter(type, size >= 2, kinds))
                                    continue;
                                if (deleted)
                                {
                                    refs.erase(ref.mRefNum);
                                    continue;
                                }
                                refs.assign(ref.mRefNum, makePagedCellRef(ref));
                            }
                        }
                        catch (const std::exception& e)
                        {
                            Log(Debug::Warning) << "Failed to collect references from cell \"" << cell->getDescription()
                                                << "\": " << e.what();
                            continue;
                        }
                    }
                    for (const auto& [ref, deleted] : cell->mLeasedRefs)
                    {
                        if (deleted)
                        {
                            refs.erase(ref.mRefNum);
                            continue;
                        }
                        std::int32_t type = records.findType(ref.mRefID);
                        if (!typeFilter(type, size >= 2, kinds))
                            continue;
                        refs.assign(ref.mRefNum, makePagedCellRef(ref));
                    }
                }
            }
        }

        std::map<ESM::RefNum, PagedCellRef> collectESM3References(float size, const osg::Vec2i& startCell,
            const MWWorld::ESMStore& store, Terrain::RefKinds kinds = Terrain::RefKinds::Paged)
        {
            RefMap refs;
            ESM::ReadersCache readers;
            visitESM3References(size, startCell, StaticRecords(store), kinds, readers, refs);
            return std::move(refs.mRefs);
        }

        template <class Sink>
        void visitESM4References(
            float size, const osg::Vec2i& startCell, ESM::RefId worldspace, Terrain::RefKinds kinds, Sink& refs)
        {
            const auto& store = MWBase::Environment::get().getWorld()->getStore();
            const ESM4::World* world = store.get<ESM4::World>().search(worldspace);
            for (std::int32_t cellX = startCell.x();
                static_cast<float>(cellX) < static_cast<float>(startCell.x()) + size; ++cellX)
            {
                for (std::int32_t cellY = startCell.y();
                    static_cast<float>(cellY) < static_cast<float>(startCell.y()) + size; ++cellY)
                {
                    const ESM4::Cell* cell
                        = store.get<ESM4::Cell>().searchExterior(ESM::ExteriorCellLocation(cellX, cellY, worldspace));
                    if (!cell)
                        continue;
                    for (const ESM4::Reference* ref4 : store.get<ESM4::Reference>().getByCell(cell->mId))
                    {
                        if (ref4->mFlags & (ESM4::Rec_Disabled | ESM4::Rec_Deleted) || ref4->mIsImposter)
                            continue;
                        std::int32_t type = store.findStatic(ref4->mBaseObj);
                        if (!typeFilter(type, size >= 2, kinds))
                            continue;
                        if (!ref4->mEsp.parent.isZeroOrUnset())
                        {
                            const ESM4::Reference* parentRef
                                = store.get<ESM4::Reference>().searchStatic(ref4->mEsp.parent);
                            if (parentRef)
                            {
                                bool parentDisabled = parentRef->mFlags & ESM4::Rec_Disabled;
                                bool inversed = ref4->mEsp.flags & ESM4::EnableParent::Flag_Inversed;
                                if (parentDisabled != inversed)
                                    continue;
                            }
                        }
                        PagedCellRef pagedRef = makePagedCellRef(*ref4);
                        if (type == ESM::REC_TREE4)
                        {
                            pagedRef.mScale = osg::componentMultiply(pagedRef.mScale,
                                MWClass::ESM4Impl::getTreeModelScale(*store.get<ESM4::Tree>().find(ref4->mBaseObj)));
                        }
                        pagedRef.mIsLargeRef = world != nullptr
                            && std::binary_search(
                                world->mLargeReferences.begin(), world->mLargeReferences.end(), ref4->mId);
                        refs.assign(ref4->mId, pagedRef);
                    }
                }
            }
        }

        std::map<ESM::RefNum, PagedCellRef> collectESM4References(float size, const osg::Vec2i& startCell,
            ESM::RefId worldspace, Terrain::RefKinds kinds = Terrain::RefKinds::Paged)
        {
            RefMap refs;
            visitESM4References(size, startCell, worldspace, kinds, refs);
            return std::move(refs.mRefs);
        }

        /// `ObjectStorage`'s collector: the readers the walk opens, kept open for the next cell,
        /// and what the walk said of each reference.
        class RefBuffer final : public Terrain::RefCollector
        {
        public:
            ESM::ReadersCache mReaders;
            Terrain::RefStack mStack;
        };
    }

    osg::ref_ptr<osg::Node> ObjectPaging::createChunk(float size, const osg::Vec2f& center, bool activeGrid,
        const osg::Vec3f& viewPoint, bool compile, std::uint8_t lod)
    {
        const osg::Vec2i startCell(static_cast<std::int32_t>(std::floor(center.x() - size / 2.f)),
            static_cast<std::int32_t>(std::floor(center.y() - size / 2.f)));
        const MWBase::World& world = *MWBase::Environment::get().getWorld();
        const MWWorld::ESMStore& store = world.getStore();

        std::map<ESM::RefNum, PagedCellRef> refs;

        if (mWorldspace == ESM::Cell::sDefaultWorldspaceId)
        {
            refs = collectESM3References(size, startCell, store);
        }
        else
        {
            refs = collectESM4References(size, startCell, mWorldspace);
        }

        if (activeGrid && !refs.empty())
        {
            std::scoped_lock lock(mRefTrackerMutex);
            const std::set<ESM::RefNum>& blacklist = getRefTracker().mBlacklist;
            if (blacklist.size() < refs.size())
            {
                for (ESM::RefNum ref : blacklist)
                    refs.erase(ref);
            }
            else
            {
                std::erase_if(refs, [&](const auto& ref) { return blacklist.contains(ref.first); });
            }
        }

        const osg::Vec2f minBound = (center - osg::Vec2f(size / 2.f, size / 2.f));
        const osg::Vec2f maxBound = (center + osg::Vec2f(size / 2.f, size / 2.f));
        const osg::Vec2i floorMinBound(
            static_cast<std::int32_t>(std::floor(minBound.x())), static_cast<std::int32_t>(std::floor(minBound.y())));
        const osg::Vec2i ceilMaxBound(
            static_cast<std::int32_t>(std::ceil(maxBound.x())), static_cast<std::int32_t>(std::ceil(maxBound.y())));
        struct InstanceList
        {
            std::vector<const PagedCellRef*> mInstances;
            AnalyzeVisitor::Result mAnalyzeResult;
            bool mNeedCompile = false;
        };
        typedef std::map<osg::ref_ptr<const osg::Node>, InstanceList> NodeMap;
        NodeMap nodes;
        std::vector<ESM::RefNum> refnums;

        // Mask_UpdateVisitor is used in such cases in NIF loader:
        // 1. For collision nodes, which is not supposed to be rendered.
        // 2. For nodes masked via Flag_Hidden (VisController can change this flag value at runtime).
        // Since ObjectPaging does not handle VisController, we can just ignore both types of nodes.
        constexpr auto copyMask = ~Mask_UpdateVisitor;

        const std::int32_t cellSize = getCellSize(mWorldspace);
        const float smallestDistanceToChunk = (size > 1 / 8.f) ? (size * static_cast<float>(cellSize)) : 0.f;
        const float higherDistanceToChunk
            = activeGrid ? static_cast<float>(((size < 1) ? 5 : 3) * cellSize) * size + 1 : smallestDistanceToChunk + 1;
        const LODRange lodDistances = activeGrid ? LODRange{ 0.f, std::numeric_limits<float>::max() }
                                                 : LODRange{ smallestDistanceToChunk, higherDistanceToChunk };

        AnalyzeVisitor analyzeVisitor(copyMask);
        const float minSize = static_cast<bool>(mMinSizeMergeFactor) ? mMinSize * mMinSizeMergeFactor : mMinSize;
        for (const auto& [refNum, ref] : refs)
        {
            if (size < 1.f)
            {
                const osg::Vec3f cellPos = ref.mPosition / static_cast<float>(cellSize);
                if ((minBound.x() > static_cast<float>(floorMinBound.x()) && cellPos.x() < minBound.x())
                    || (minBound.y() > static_cast<float>(floorMinBound.y()) && cellPos.y() < minBound.y())
                    || (maxBound.x() < static_cast<float>(ceilMaxBound.x()) && cellPos.x() >= maxBound.x())
                    || (maxBound.y() < static_cast<float>(ceilMaxBound.y()) && cellPos.y() >= maxBound.y()))
                    continue;
            }

            const float dSqr = (viewPoint - ref.mPosition).length2();
            if (!activeGrid)
            {
                std::scoped_lock lock(mSizeCacheMutex);
                auto found = mSizeCache.find(refNum);
                if (found != mSizeCache.end() && found->second < dSqr * minSize * minSize)
                    continue;
            }

            if (Misc::ResourceHelpers::isHiddenMarker(ref.mRefId))
                continue;

            const std::int32_t type = store.findStatic(ref.mRefId);
            VFS::Path::Normalized model = getModel(type, ref.mRefId, store);
            if (model.empty())
                continue;

            bool isLODMarker = false;
            if (type == ESM::REC_STAT4)
            {
                // FIXME: LOD markers should be hidden again when we start reading .bto files
                const ESM4::Static* stat = store.get<ESM4::Static>().searchStatic(ref.mRefId);
                isLODMarker = stat->isFlaggedMarker() && stat->isFlaggedHasDistantLOD();
            }
            if (activeGrid && isLODMarker)
                continue;

            model = Misc::ResourceHelpers::correctMeshPath(model);

            if (activeGrid && type != ESM::REC_STAT && type != ESM::REC_STAT4)
            {
                model = Misc::ResourceHelpers::correctActorModelPath(model, mSceneManager->getVFS());
                constexpr VFS::Path::ExtensionView nif("nif");
                if (model.extension() == nif)
                {
                    VFS::Path::Normalized kfname = model;
                    constexpr VFS::Path::ExtensionView kf("kf");
                    kfname.changeExtension(kf);
                    if (mSceneManager->getVFS()->exists(kfname))
                        continue;
                }
            }

            if (!activeGrid)
            {
                const VFS::Manager& vfs = *mSceneManager->getVFS();
                const ESM::GameFormat gameFormat
                    = world.getGameFormats()[static_cast<std::size_t>(refNum.mContentFile)];
                const bool useRecordLOD = gameFormat >= ESM::GameFormat::TES5;

                const bool isNearLargeRef = ref.mIsLargeRef
                    && smallestDistanceToChunk <= sLargeRefLODGridDistance * static_cast<float>(cellSize);
                const bool useFullModel = useRecordLOD && !isLODMarker && (ref.mHasFullLOD || isNearLargeRef);

                if (!useFullModel)
                {
                    std::scoped_lock lock(mLODNameCacheMutex);
                    LODNameCacheKey key;
                    if (useRecordLOD)
                        key = { ref.mRefId.toString(), lod }; // two records can share a model, with different LODs
                    else
                        key = { model, lod };

                    auto found = mLODNameCache.lower_bound(key);
                    if (found != mLODNameCache.end() && found->first == key)
                        model = found->second;
                    else
                        model = mLODNameCache
                                    .emplace_hint(found, std::move(key),
                                        getDistantModel(type, ref.mRefId, gameFormat, store, model, lod, vfs))
                                    ->second;
                    if (model.empty())
                        continue;
                }
            }

            osg::ref_ptr<const osg::Node> cnode = mSceneManager->getTemplate(model, false);

            if (activeGrid)
            {
                if (cnode->getNumChildrenRequiringUpdateTraversal() > 0
                    || SceneUtil::hasUserDescription(cnode, Constants::NightDayLabel)
                    || SceneUtil::hasUserDescription(cnode, Constants::HerbalismLabel)
                    || (cnode->getName() == "Collada visual scene group"
                        && dynamic_cast<const osgAnimation::BasicAnimationManager*>(cnode->getUpdateCallback())))
                    continue;
                else
                    refnums.push_back(refNum);
            }

            {
                std::scoped_lock lock(mRefTrackerMutex);
                if (getRefTracker().mDisabled.contains(refNum))
                    continue;
            }

            const float radius2 = cnode->getBound().radius2() * ref.getMaxScale() * ref.getMaxScale();
            if (radius2 < dSqr * minSize * minSize && !activeGrid)
            {
                std::scoped_lock lock(mSizeCacheMutex);
                mSizeCache[refNum] = radius2;
                continue;
            }

            const auto emplaced = nodes.emplace(std::move(cnode), InstanceList());
            if (emplaced.second)
            {
                analyzeVisitor.mDistances = lodDistances / ref.getMaxScale();
                const osg::Node* const nodePtr = emplaced.first->first.get();
                // const-trickery required because there is no const version of NodeVisitor
                const_cast<osg::Node*>(nodePtr)->accept(analyzeVisitor);
                emplaced.first->second.mAnalyzeResult = analyzeVisitor.retrieveResult();
                emplaced.first->second.mNeedCompile = compile && nodePtr->referenceCount() <= 2;
            }
            else
                analyzeVisitor.addInstance(emplaced.first->second.mAnalyzeResult);
            emplaced.first->second.mInstances.push_back(&ref);
        }

        const osg::Vec3f worldCenter
            = osg::Vec3f(center.x(), center.y(), 0) * static_cast<float>(getCellSize(mWorldspace));
        osg::ref_ptr<osg::Group> group = new osg::Group;
        osg::ref_ptr<osg::Group> mergeGroup = new osg::Group;
        std::vector<osg::ref_ptr<const osg::Node>> templateRefs;
        osgUtil::StateToCompile stateToCompile(0, nullptr);
        CopyOp copyop(activeGrid, copyMask);
        for (const auto& pair : nodes)
        {
            const osg::Node* cnode = pair.first;

            if (const SceneUtil::BillboardGeometry* billboard = findBillboard(*cnode))
            {
                group->addChild(createBillboardInstances(*billboard, pair.second.mInstances, worldCenter));
                templateRefs.emplace_back(cnode);
                continue;
            }

            const AnalyzeVisitor::Result& analyzeResult = pair.second.mAnalyzeResult;

            const float mergeCost = static_cast<float>(analyzeResult.mNumVerts) * size;
            const float mergeBenefit = analyzeVisitor.getMergeBenefit(analyzeResult) * mMergeFactor;
            const bool merge = mergeBenefit > mergeCost;

            const float factor2
                = mergeBenefit > 0 ? std::min(1.f, mergeCost * mMinSizeCostMultiplier / mergeBenefit) : 1;
            const float minSizeMergeFactor2 = (1 - factor2) * mMinSizeMergeFactor + factor2;
            const float minSizeMerged = minSizeMergeFactor2 > 0 ? mMinSize * minSizeMergeFactor2 : mMinSize;

            std::uint32_t numinstances = 0;
            for (const PagedCellRef* refPtr : pair.second.mInstances)
            {
                const PagedCellRef& ref = *refPtr;

                if (!activeGrid && minSizeMerged != minSize
                    && cnode->getBound().radius2() * ref.getMaxScale() * ref.getMaxScale()
                        < (viewPoint - ref.mPosition).length2() * minSizeMerged * minSizeMerged)
                    continue;

                const osg::Vec3f nodePos = ref.mPosition - worldCenter;
                const osg::Quat nodeAttitude = makeAttitude(ref.mRotation);
                const osg::Vec3f& nodeScale = ref.mScale;

                osg::ref_ptr<osg::Group> trans;
                if (merge)
                {
                    // Optimizer currently supports only MatrixTransforms.
                    osg::Matrixf matrix;
                    matrix.preMultTranslate(nodePos);
                    matrix.preMultRotate(nodeAttitude);
                    matrix.preMultScale(nodeScale);
                    trans = new osg::MatrixTransform(matrix);
                    trans->setDataVariance(osg::Object::STATIC);
                }
                else
                {
                    trans = new SceneUtil::PositionAttitudeTransform;
                    auto* pat = static_cast<SceneUtil::PositionAttitudeTransform*>(trans.get());
                    pat->setPosition(nodePos);
                    pat->setScale(nodeScale);
                    pat->setAttitude(nodeAttitude);
                }

                // DO NOT COPY AND PASTE THIS CODE. Cloning osg::Geometry without also cloning its contained Arrays is
                // generally unsafe. In this specific case the operation is safe under the following two assumptions:
                // - When Arrays are removed or replaced in the cloned geometry, the original Arrays in their place must
                // outlive the cloned geometry regardless. (ensured by the templateRefs vector below)
                // - Arrays that we add or replace in the cloned geometry must be explicitely forbidden from reusing
                // BufferObjects of the original geometry. (ensured by needvbo() in optimizer.cpp)
                copyop.setCopyFlags(merge ? osg::CopyOp::DEEP_COPY_NODES | osg::CopyOp::DEEP_COPY_DRAWABLES
                                          : osg::CopyOp::DEEP_COPY_NODES);
                copyop.mDistances = lodDistances / ref.getMaxScale();
                copyop.copy(cnode, trans);

                if (activeGrid)
                {
                    if (merge)
                    {
                        AddRefnumMarkerVisitor visitor(ref.mRefNum);
                        trans->accept(visitor);
                    }
                    else
                    {
                        RefnumMarker marker;
                        marker.mRefnum = ref.mRefNum;
                        SceneUtil::addUserData(*trans, marker);
                    }
                }

                osg::Group* const attachTo = merge ? mergeGroup : group;
                attachTo->addChild(trans);
                ++numinstances;
            }
            if (numinstances > 0)
            {
                // add a ref to the original template to help verify the safety of shallow cloning operations
                // in addition, we hint to the cache that it's still being used and should be kept in cache
                templateRefs.emplace_back(cnode);

                if (pair.second.mNeedCompile)
                {
                    std::int32_t mode = osgUtil::GLObjectsVisitor::COMPILE_STATE_ATTRIBUTES;
                    if (!merge)
                        mode |= osgUtil::GLObjectsVisitor::COMPILE_DISPLAY_LISTS;
                    stateToCompile._mode = static_cast<osgUtil::GLObjectsVisitor::Mode>(mode);
                    const_cast<osg::Node*>(cnode)->accept(stateToCompile);
                }
            }
        }

        const osg::Vec3f relativeViewPoint = viewPoint - worldCenter;

        if (mergeGroup->getNumChildren())
        {
            SceneUtil::Optimizer optimizer;
            if (size > 1 / 8.f)
            {
                optimizer.setViewPoint(relativeViewPoint);
                optimizer.setMergeAlphaBlending(true);
            }
            optimizer.setIsOperationPermissibleForObjectCallback(new CanOptimizeCallback);
            const std::uint32_t options = SceneUtil::Optimizer::FLATTEN_STATIC_TRANSFORMS
                | SceneUtil::Optimizer::REMOVE_REDUNDANT_NODES | SceneUtil::Optimizer::MERGE_GEOMETRY;

            optimizer.optimize(mergeGroup, options);

            group->addChild(mergeGroup);

            if (mDebugBatches)
            {
                DebugVisitor dv;
                mergeGroup->accept(dv);
            }
            if (compile)
            {
                stateToCompile._mode = osgUtil::GLObjectsVisitor::COMPILE_DISPLAY_LISTS;
                mergeGroup->accept(stateToCompile);
            }
        }

        osgUtil::IncrementalCompileOperation* const ico = mSceneManager->getIncrementalCompileOperation();
        if (!stateToCompile.empty() && ico)
        {
            auto compileSet = new osgUtil::IncrementalCompileOperation::CompileSet(group);
            compileSet->buildCompileMap(ico->getContextSet(), stateToCompile);
            ico->add(compileSet, false);
        }

        group->getBound();
        group->setNodeMask(Mask_Static);
        if (activeGrid)
        {
            std::sort(refnums.begin(), refnums.end());
            refnums.erase(std::unique(refnums.begin(), refnums.end()), refnums.end());
            SceneUtil::addUserData(*group, std::move(refnums));
            group->addCullCallback(new SceneUtil::LightListCallback);
        }
        for (const auto& ref : templateRefs)
            SceneUtil::addTemplateRef(*group, ref.get());

        return group;
    }

    std::uint32_t ObjectPaging::getNodeMask()
    {
        return Mask_Static;
    }

    namespace
    {
        osg::Vec2f clampToCell(const osg::Vec3f& cellPos, const osg::Vec2i& cell)
        {
            return osg::Vec2f(std::clamp(cellPos.x(), static_cast<float>(cell.x()), static_cast<float>(cell.x()) + 1.f),
                std::clamp(cellPos.y(), static_cast<float>(cell.y()), static_cast<float>(cell.y()) + 1.f));
        }

        class CollectIntersecting
        {
        public:
            explicit CollectIntersecting(
                bool activeGridOnly, const osg::Vec3f& position, const osg::Vec2i& cell, ESM::RefId worldspace)
                : mActiveGridOnly(activeGridOnly)
                , mPosition(clampToCell(position / static_cast<float>(getCellSize(worldspace)), cell))
            {
            }

            void operator()(const ChunkId& id, osg::Object* /*obj*/)
            {
                if (mActiveGridOnly && !std::get<2>(id))
                    return;
                if (intersects(id))
                    mCollected.push_back(id);
            }

            const std::vector<ChunkId>& getCollected() const { return mCollected; }

        private:
            bool intersects(ChunkId id) const
            {
                const osg::Vec2f center = std::get<0>(id);
                const float halfSize = std::get<1>(id) / 2;
                return mPosition.x() >= center.x() - halfSize && mPosition.y() >= center.y() - halfSize
                    && mPosition.x() <= center.x() + halfSize && mPosition.y() <= center.y() + halfSize;
            }

            bool mActiveGridOnly;
            osg::Vec2f mPosition;
            std::vector<ChunkId> mCollected;
        };
    }

    bool ObjectPaging::enableObject(
        std::int32_t type, ESM::RefNum refnum, const osg::Vec3f& pos, const osg::Vec2i& cell, bool enabled)
    {
        if (!typeFilter(type, false))
            return false;

        {
            std::scoped_lock lock(mRefTrackerMutex);
            if (enabled && !getWritableRefTracker().mDisabled.erase(refnum))
                return false;
            if (!enabled && !getWritableRefTracker().mDisabled.insert(refnum).second)
                return false;
            if (mRefTrackerLocked)
                return false;
        }

        CollectIntersecting ccf(false, pos, cell, mWorldspace);
        mCache->call(ccf);
        if (ccf.getCollected().empty())
            return false;
        for (const ChunkId& chunk : ccf.getCollected())
            mCache->removeFromObjectCache(chunk);
        return true;
    }

    bool ObjectPaging::blacklistObject(
        std::int32_t type, ESM::RefNum refnum, const osg::Vec3f& pos, const osg::Vec2i& cell)
    {
        if (!typeFilter(type, false))
            return false;

        {
            std::scoped_lock lock(mRefTrackerMutex);
            if (!getWritableRefTracker().mBlacklist.insert(refnum).second)
                return false;
            if (mRefTrackerLocked)
                return false;
        }

        CollectIntersecting ccf(true, pos, cell, mWorldspace);
        mCache->call(ccf);
        if (ccf.getCollected().empty())
            return false;
        for (const ChunkId& chunk : ccf.getCollected())
            mCache->removeFromObjectCache(chunk);
        return true;
    }

    void ObjectPaging::clear()
    {
        std::scoped_lock lock(mRefTrackerMutex);
        mRefTrackerNew.mDisabled.clear();
        mRefTrackerNew.mBlacklist.clear();
        mRefTrackerLocked = true;
    }

    bool ObjectPaging::unlockCache()
    {
        if (!mRefTrackerLocked)
            return false;
        {
            std::scoped_lock lock(mRefTrackerMutex);
            mRefTrackerLocked = false;
            if (mRefTracker == mRefTrackerNew)
                return false;
            else
                mRefTracker = mRefTrackerNew;
        }
        mCache->clear();
        return true;
    }

    namespace
    {
        struct GetRefnumsFunctor
        {
            explicit GetRefnumsFunctor(std::vector<ESM::RefNum>& output)
                : mOutput(output)
            {
            }
            void operator()(MWRender::ChunkId chunkId, osg::Object* obj)
            {
                if (!std::get<2>(chunkId))
                    return;
                const osg::Vec2f& center = std::get<0>(chunkId);
                const bool activeGrid = (center.x() > static_cast<float>(mActiveGrid.x())
                    || center.y() > static_cast<float>(mActiveGrid.y())
                    || center.x() < static_cast<float>(mActiveGrid.z())
                    || center.y() < static_cast<float>(mActiveGrid.w()));
                if (!activeGrid)
                    return;

                if (const auto* refnums = SceneUtil::findUserData<std::vector<ESM::RefNum>>(*obj))
                    mOutput.insert(mOutput.end(), refnums->begin(), refnums->end());
            }
            osg::Vec4i mActiveGrid;
            std::vector<ESM::RefNum>& mOutput;
        };
    }

    void ObjectPaging::getPagedRefnums(const osg::Vec4i& activeGrid, std::vector<ESM::RefNum>& out)
    {
        GetRefnumsFunctor grf(out);
        grf.mActiveGrid = activeGrid;
        mCache->call(grf);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
    }

    void ObjectPaging::reportStats(std::uint32_t frameNumber, osg::Stats* stats) const
    {
        Resource::reportStats("Object Chunk", frameNumber, mCache->getStats(), *stats);
    }

    // Defined here because the walk it wraps is file-local
    bool ObjectStorage::handsOver(const std::int32_t type)
    {
        return typeFilter(type, false, Terrain::RefKinds::Both);
    }

    void ObjectStorage::collect(float size, const osg::Vec2i& startCell, ESM::RefId worldspace, Terrain::RefKinds kinds,
        Terrain::RefCollector& collector, std::vector<Terrain::PagedCellRef>& into) const
    {
        assert(dynamic_cast<RefBuffer*>(&collector) != nullptr && "a collector another storage made");
        auto& buffer = static_cast<RefBuffer&>(collector);

        into.clear();
        buffer.mStack.clear();

        if (worldspace == ESM::Cell::sDefaultWorldspaceId)
            visitESM3References(size, startCell, records(), kinds, buffer.mReaders, buffer.mStack);
        else
            visitESM4References(size, startCell, worldspace, kinds, buffer.mStack);

        buffer.mStack.reduceInto(into);

        MWBase::Environment::get().getScriptManager()->markVisibilityGates(into);
    }

    std::unique_ptr<Terrain::RefCollector> ObjectStorage::makeCollector() const
    {
        return std::make_unique<RefBuffer>();
    }

    std::optional<SceneUtil::LightCommon> ObjectStorage::getLight(const ESM::RefId& id) const
    {
        return records().getLight(id);
    }

    VFS::Path::Normalized ObjectStorage::getModel(const ESM::RefId& id) const
    {
        const StaticRecords answers = records();
        return answers.getModel(answers.findType(id), id);
    }

    StaticRecords ObjectStorage::records()
    {
        return StaticRecords(MWBase::Environment::get().getWorld()->getStore());
    }

    std::int32_t StaticRecords::findType(const ESM::RefId& id) const
    {
        return mStore.findStatic(id);
    }

    const ESM::Cell* StaticRecords::searchExterior(const std::int32_t x, const std::int32_t y) const
    {
        return mStore.get<ESM::Cell>().searchStatic(x, y);
    }

    std::optional<SceneUtil::LightCommon> StaticRecords::getLight(const ESM::RefId& id) const
    {
        const ESM::Light* found = mStore.get<ESM::Light>().searchStatic(id);
        if (found == nullptr)
            return std::nullopt;

        return SceneUtil::LightCommon(*found);
    }

    VFS::Path::Normalized StaticRecords::getModel(const std::int32_t type, const ESM::RefId& id) const
    {
        // Apart from the paging's own answer, which never meets a lamp: `REC_LIGH` is no paged type.
        if (type == ESM::REC_LIGH)
            return mStore.get<ESM::Light>().searchStatic(id)->mModel.getNormalized();

        // The paging's near answer, which the ray tracer reads its cells by (`Rtx::CellReader`): a marker flagged
        // to stand in the distance alone stands nothing near, as `createChunk` skips it in the active grid's chunks.
        if (type == ESM::REC_STAT4)
        {
            const ESM4::Static* stat = mStore.get<ESM4::Static>().searchStatic(id);
            if (stat->isFlaggedMarker() && stat->isFlaggedHasDistantLOD())
                return {};
        }

        return MWRender::getModel(type, id, mStore);
    }

}
