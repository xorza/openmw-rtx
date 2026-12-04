#include "entrybytes.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>

#include <BulletCollision/BroadphaseCollision/btBroadphaseProxy.h>
#include <BulletCollision/BroadphaseCollision/btDbvt.h>
#include <BulletCollision/CollisionShapes/btBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btCollisionShape.h>
#include <BulletCollision/CollisionShapes/btCompoundShape.h>
#include <BulletCollision/CollisionShapes/btOptimizedBvh.h>
#include <BulletCollision/CollisionShapes/btScaledBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btStridingMeshInterface.h>
#include <BulletCollision/CollisionShapes/btTriangleMesh.h>
#include <osg/Array>
#include <osg/BufferObject>
#include <osg/Callback>
#include <osg/Drawable>
#include <osg/Geometry>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/Object>
#include <osg/PrimitiveSet>
#include <osg/UserDataContainer>
#include <osg/ref_ptr>

#include <components/nif/data.hpp>
#include <components/nif/niffile.hpp>
#include <components/nif/record.hpp>
#include <components/platform/heap.hpp>
#include <components/sceneutil/keyframe.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/riggeometry.hpp>

#include "bulletshape.hpp"

namespace Resource
{
    namespace
    {
        /// The block of `object`, made by a plain `new` as every reference-counted object of the graph and every NIF
        /// record is: the cast finds where the whole object begins, whichever base it is held by.
        template <class Object>
            requires std::is_polymorphic_v<Object>
        std::uint64_t blockOf(const Object* const object)
        {
            return object == nullptr ? 0 : std::uint64_t{ Platform::blockBytes(dynamic_cast<const void*>(object)) };
        }

        /// The heap a string holds, none while its text fits the string itself.
        std::uint64_t textBytes(const std::string& text)
        {
            return text.capacity() > std::string().capacity() ? std::uint64_t{ text.capacity() } + 1 : 0;
        }

        std::uint64_t skinBytes(const SceneUtil::RigGeometry::InfluenceData& skin)
        {
            using Influence = decltype(skin.mInfluences)::value_type;
            std::uint64_t bytes = sizeof(skin) + textBytes(skin.mRootBone)
                + std::uint64_t{ skin.mBones.capacity() } * sizeof(SceneUtil::RigGeometry::BoneInfo)
                + std::uint64_t{ skin.mInfluences.capacity() } * sizeof(Influence);
            for (const SceneUtil::RigGeometry::BoneInfo& bone : skin.mBones)
                bytes += textBytes(bone.mName);
            for (const auto& [weights, vertices] : skin.mInfluences)
                bytes += std::uint64_t{ weights.capacity() } * sizeof(SceneUtil::RigGeometry::BoneWeight)
                    + std::uint64_t{ vertices.capacity() } * sizeof(SceneUtil::RigGeometry::VertexList::value_type);
            return bytes;
        }

        /// `templateBytes`'s walk.
        class TemplateBytesVisitor final : public osg::NodeVisitor
        {
        public:
            TemplateBytesVisitor()
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
            {
                setNodeMaskOverride(~0u);
            }

            void apply(osg::Node& node) override
            {
                addObject(node);
                traverse(node);
            }

            void apply(osg::Drawable& drawable) override
            {
                addObject(drawable);
                if (const osg::Geometry* const geometry = drawable.asGeometry())
                    add(*geometry);
                else if (const auto* const rig = dynamic_cast<const SceneUtil::RigGeometry*>(&drawable))
                {
                    addSource(rig->getSourceGeometry());
                    if (const SceneUtil::RigGeometry::InfluenceData* const skin = rig->getInfluenceData())
                        mBytes.mGeometry += skinBytes(*skin);
                }
                else if (const auto* const morph = dynamic_cast<const SceneUtil::MorphGeometry*>(&drawable))
                {
                    addSource(morph->getSourceGeometry());
                    for (const SceneUtil::MorphGeometry::MorphTarget& target : morph->getMorphTargetList())
                        addArray(target.getOffsets());
                }
            }

            TemplateBytes mBytes;

        private:
            void addCallbacks(const osg::Callback* callback)
            {
                for (; callback != nullptr; callback = callback->getNestedCallback())
                    mBytes.mObjects += blockOf(callback);
            }

            void addObject(const osg::Node& node)
            {
                mBytes.mObjects += blockOf(&node);
                addCallbacks(node.getUpdateCallback());
                addCallbacks(node.getCullCallback());
                addCallbacks(node.getEventCallback());
                if (const osg::UserDataContainer* const user = node.getUserDataContainer())
                {
                    mBytes.mObjects += blockOf(user);
                    for (std::uint32_t at = 0; at < user->getNumUserObjects(); ++at)
                        mBytes.mObjects += blockOf(user->getUserObject(at));
                }
            }

            void addSource(const osg::ref_ptr<osg::Geometry>& source)
            {
                if (source == nullptr)
                    return;
                addObject(*source);
                add(*source);
            }

            /// A buffer object stands under every array and index list that names it, and is counted where the
            /// first of them is met.
            void addBuffer(const osg::BufferData& data)
            {
                const osg::BufferObject* const buffer = data.getBufferObject();
                if (buffer != nullptr && buffer->getBufferData(0) == &data)
                    mBytes.mObjects += blockOf(buffer);
            }

            void addArray(const osg::Array* array)
            {
                if (array == nullptr)
                    return;
                mBytes.mGeometry += array->getTotalDataSize();
                mBytes.mObjects += blockOf(array);
                addBuffer(*array);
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
                {
                    mBytes.mObjects += blockOf(primitives.get());
                    addBuffer(*primitives);
                    if (const osg::DrawElements* const elements = primitives->getDrawElements())
                        mBytes.mGeometry += elements->getTotalDataSize();
                }
                if (const osg::UserDataContainer* const user = geometry.getUserDataContainer())
                    for (std::uint32_t at = 0; at < user->getNumUserObjects(); ++at)
                        if (const auto* const derived = dynamic_cast<const DerivedBytes*>(user->getUserObject(at)))
                            mBytes.mGeometry += derived->getBytes();
            }
        };

        /// A list no controller took dies with its file: its record's is then the one pointer to it, as it is
        /// counted on the loader's thread before anything else sees the file.
        template <class Keys>
            requires requires(const Keys& keys) { keys.mKeys.capacity(); }
        std::uint64_t keyListBytes(const std::shared_ptr<Keys>& keys)
        {
            if (keys == nullptr || keys.use_count() == 1)
                return 0;
            return sizeof(Keys) + std::uint64_t{ keys->mKeys.capacity() } * sizeof(typename Keys::MapType::value_type);
        }

        std::uint64_t collisionBytes(btCollisionShape& shape)
        {
            switch (shape.getShapeType())
            {
                case COMPOUND_SHAPE_PROXYTYPE:
                {
                    auto& compound = static_cast<btCompoundShape&>(shape);
                    const auto children = static_cast<std::uint64_t>(compound.getNumChildShapes());
                    std::uint64_t bytes = sizeof(btCompoundShape) + children * sizeof(btCompoundShapeChild);
                    // The tree over its children holds a leaf a child and a node over every two.
                    if (compound.getDynamicAabbTree() != nullptr && children > 0)
                        bytes += sizeof(btDbvt) + (2 * children - 1) * sizeof(btDbvtNode);
                    for (std::int32_t child = 0; child < compound.getNumChildShapes(); ++child)
                        bytes += collisionBytes(*compound.getChildShape(child));
                    return bytes;
                }
                case SCALED_TRIANGLE_MESH_SHAPE_PROXYTYPE:
                    return sizeof(btScaledBvhTriangleMeshShape)
                        + collisionBytes(*static_cast<btScaledBvhTriangleMeshShape&>(shape).getChildShape());
                case TRIANGLE_MESH_SHAPE_PROXYTYPE:
                {
                    auto& triangles = static_cast<btBvhTriangleMeshShape&>(shape);
                    const btStridingMeshInterface& mesh = *triangles.getMeshInterface();
                    std::uint64_t bytes = sizeof(btBvhTriangleMeshShape) + sizeof(btTriangleMesh);
                    for (std::int32_t part = 0; part < mesh.getNumSubParts(); ++part)
                    {
                        const std::uint8_t* vertices = nullptr;
                        std::int32_t vertexCount = 0;
                        PHY_ScalarType vertexType{};
                        std::int32_t vertexStride = 0;
                        const std::uint8_t* indices = nullptr;
                        std::int32_t indexStride = 0;
                        std::int32_t triangleCount = 0;
                        PHY_ScalarType indexType{};
                        mesh.getLockedReadOnlyVertexIndexBase(&vertices, vertexCount, vertexType, vertexStride,
                            &indices, indexStride, triangleCount, indexType, part);
                        bytes += static_cast<std::uint64_t>(vertexCount) * static_cast<std::uint64_t>(vertexStride)
                            + static_cast<std::uint64_t>(triangleCount) * static_cast<std::uint64_t>(indexStride);
                        mesh.unLockReadOnlyVertexBase(part);
                    }
                    if (const btOptimizedBvh* const tree = triangles.getOptimizedBvh())
                        bytes += tree->calculateSerializeBufferSize();
                    return bytes;
                }
                default:
                    return 0;
            }
        }
    }

    TemplateBytes templateBytes(osg::Node& node)
    {
        TemplateBytesVisitor visitor;
        node.accept(visitor);
        return visitor.mBytes;
    }

    std::uint64_t recordBytes(const Nif::NIFFile& file)
    {
        std::uint64_t bytes = 0;
        for (const std::unique_ptr<Nif::Record>& record : file.mRecords)
            bytes += blockOf(record.get());
        return bytes;
    }

    std::uint64_t keyframeBytes(const Nif::NIFFile& file, const SceneUtil::KeyframeHolder& holder)
    {
        std::uint64_t bytes = 0;
        for (const std::unique_ptr<Nif::Record>& record : file.mRecords)
        {
            if (record == nullptr || record->mRecordType != Nif::RC_NiKeyframeData)
                continue;
            const auto& data = static_cast<const Nif::NiKeyframeData&>(*record);
            bytes += keyListBytes(data.mRotations) + keyListBytes(data.mXRotations) + keyListBytes(data.mYRotations)
                + keyListBytes(data.mZRotations) + keyListBytes(data.mTranslations) + keyListBytes(data.mScales);
        }
        for (const auto& [node, controller] : holder.mKeyframeControllers)
            bytes += blockOf(controller.get());
        return bytes;
    }

    std::uint64_t shapeBytes(BulletShape& shape)
    {
        std::uint64_t bytes = sizeof(BulletShape);
        for (const CollisionShapePtr* part : { &shape.mCollisionShape, &shape.mAvoidCollisionShape })
            if (*part != nullptr)
                bytes += collisionBytes(**part);
        return bytes;
    }
}
