#include "entrybytes.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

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
#include <osgAnimation/Animation>
#include <osgAnimation/AnimationManagerBase>
#include <osgAnimation/Channel>
#include <osgAnimation/Keyframe>
#include <osgAnimation/Sampler>
#include <osgAnimation/Target>
#include <osgParticle/Emitter>
#include <osgParticle/Interpolator>
#include <osgParticle/ModularProgram>
#include <osgParticle/Operator>
#include <osgParticle/Particle>
#include <osgParticle/ParticleSystem>

#include <components/nif/niffile.hpp>
#include <components/nif/record.hpp>
#include <components/sceneutil/keyframe.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/riggeometry.hpp>
#include <components/sceneutil/statesetupdater.hpp>
#include <components/sceneutil/textkeymap.hpp>
#include <components/sceneutil/userdata.hpp>

#include "animation.hpp"
#include "bulletshape.hpp"
#include "heldbytes.hpp"
#include "treenodebytes.hpp"

namespace Resource
{
    namespace
    {
        /// The heap a string holds, none while its text fits the string itself.
        std::uint64_t textBytes(const std::string& text)
        {
            return text.capacity() > std::string().capacity() ? std::uint64_t{ text.capacity() } + 1 : 0;
        }

        /// A text key map's two trees, a node a key and a node a group, each with its text.
        std::uint64_t textKeyBytes(const SceneUtil::TextKeyMap& keys)
        {
            using Keys = std::multimap<float, std::string>;
            static_assert(std::same_as<SceneUtil::TextKeyMap::ConstIterator, Keys::const_iterator>);
            using Groups = std::remove_cvref_t<decltype(keys.getGroups())>;
            const std::uint64_t keyBytes = treeNodeBytes<Keys>();
            std::uint64_t bytes = std::uint64_t{ keys.getGroups().size() } * treeNodeBytes<Groups>();
            for (const auto& [time, text] : keys)
                bytes += keyBytes + textBytes(text);
            for (const std::string& group : keys.getGroups())
                bytes += textBytes(group);
            return bytes;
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

        /// A channel beside its keyframes: itself, its sampler and its target, and its two names.
        std::uint64_t channelBytes(osgAnimation::Channel& channel)
        {
            return blockOf(&channel) + blockOf(channel.getSampler()) + blockOf(channel.getTarget())
                + textBytes(channel.getName()) + textBytes(channel.getTargetName());
        }

        /// The room `keys` has for its keys where it is one of `Container`, nothing where it is none.
        template <std::derived_from<osgAnimation::KeyframeContainer>... Container>
        std::uint64_t keysInOneOf(const osgAnimation::KeyframeContainer& keys)
        {
            const auto room = []<class Typed>(const Typed* const typed) {
                return typed == nullptr ? 0 : std::uint64_t{ typed->capacity() } * sizeof(typename Typed::value_type);
            };
            return (room(dynamic_cast<const Container*>(&keys)) + ...);
        }

        /// A sampler's keyframes. osgAnimation's base states a container's count and not its keys' size, so each
        /// kind the library declares (`osgAnimation/Keyframe`) is asked in turn; a kind of another's making states
        /// its block alone.
        std::uint64_t containerBytes(const osgAnimation::KeyframeContainer& keys)
        {
            return blockOf(&keys)
                + keysInOneOf<osgAnimation::FloatKeyframeContainer, osgAnimation::DoubleKeyframeContainer,
                    osgAnimation::Vec2KeyframeContainer, osgAnimation::Vec3KeyframeContainer,
                    osgAnimation::Vec3usKeyframeContainer, osgAnimation::Vec4KeyframeContainer,
                    osgAnimation::QuatKeyframeContainer, osgAnimation::MatrixKeyframeContainer,
                    osgAnimation::Vec3PackedKeyframeContainer, osgAnimation::FloatCubicBezierKeyframeContainer,
                    osgAnimation::DoubleCubicBezierKeyframeContainer, osgAnimation::Vec2CubicBezierKeyframeContainer,
                    osgAnimation::Vec3CubicBezierKeyframeContainer, osgAnimation::Vec4CubicBezierKeyframeContainer>(
                    keys);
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

            /// A node that is neither a group nor a drawable, of which a particle program holds its operators and an
            /// emitter a particle of its own.
            void apply(osg::Node& node) override
            {
                addObject(node);
                if (const auto* const program = dynamic_cast<const osgParticle::ModularProgram*>(&node))
                    for (std::int32_t at = 0; at < program->numOperators(); ++at)
                        addOwned(program->getOperator(at));
                else if (const auto* const emitter = dynamic_cast<const osgParticle::Emitter*>(&node))
                    addCurves(emitter->getParticleTemplate());
                traverse(node);
            }

            void apply(osg::Group& group) override
            {
                addObject(group);
                traverse(group);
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
                else if (const auto* const particles = dynamic_cast<const osgParticle::ParticleSystem*>(&drawable))
                    add(*particles);
            }

            TemplateBytes mBytes;

        private:
            void addCallbacks(osg::Callback* callback)
            {
                for (; callback != nullptr; callback = callback->getNestedCallback())
                {
                    addOwned(callback);
                    // The loader gathers a state set's controllers under one updater, which shows them itself.
                    if (auto* const composite = dynamic_cast<SceneUtil::CompositeStateSetUpdater*>(callback))
                        for (std::size_t at = 0; at < composite->getNumControllers(); ++at)
                            addOwned(composite->getController(at));
                    else if (const auto* const manager
                        = dynamic_cast<const osgAnimation::AnimationManagerBase*>(callback))
                        add(*manager);
                }
            }

            /// An object the template holds alone: its block, and what it states it holds past it.
            template <class Object>
                requires std::is_polymorphic_v<Object>
            void addOwned(const Object* const object)
            {
                mBytes.mObjects += blockOf(object);
                mBytes.mHeld += heldBy(object, mSeen);
            }

            void addObject(osg::Node& node)
            {
                addOwned(&node);
                addCallbacks(node.getUpdateCallback());
                addCallbacks(node.getCullCallback());
                addCallbacks(node.getEventCallback());
                if (const osg::UserDataContainer* const user = node.getUserDataContainer())
                {
                    mBytes.mObjects += blockOf(user);
                    for (std::uint32_t at = 0; at < user->getNumUserObjects(); ++at)
                    {
                        const osg::Object* const object = user->getUserObject(at);
                        addOwned(object);
                        // A model's text keys ride its root as a plain value, which states nothing itself.
                        if (const auto* const keys
                            = dynamic_cast<const SceneUtil::UserData<SceneUtil::TextKeyMap>*>(object))
                            mBytes.mHeld += textKeyBytes(keys->mValue);
                    }
                }
            }

            void addSource(const osg::ref_ptr<osg::Geometry>& source)
            {
                if (source == nullptr)
                    return;
                addObject(*source);
                add(*source);
            }

            /// The animations a model read through osgAnimation keeps, each channel with the keyframes its sampler
            /// holds: the template's are the ones read, and a keyframe entry's channels are clones that share them.
            void add(const osgAnimation::AnimationManagerBase& manager)
            {
                const osgAnimation::AnimationList& animations = manager.getAnimationList();
                mBytes.mHeld
                    += std::uint64_t{ animations.capacity() } * sizeof(osgAnimation::AnimationList::value_type);
                for (const osg::ref_ptr<osgAnimation::Animation>& animation : animations)
                {
                    if (animation == nullptr)
                        continue;
                    const osgAnimation::ChannelList& channels = animation->getChannels();
                    mBytes.mHeld += blockOf(animation.get())
                        + std::uint64_t{ channels.capacity() } * sizeof(osgAnimation::ChannelList::value_type);
                    for (const osg::ref_ptr<osgAnimation::Channel>& channel : channels)
                    {
                        mBytes.mHeld += channelBytes(*channel);
                        const osgAnimation::Sampler* const sampler = channel->getSampler();
                        const osgAnimation::KeyframeContainer* const keys
                            = sampler == nullptr ? nullptr : sampler->getKeyframeContainer();
                        if (mSeen.meets(keys))
                            mBytes.mHeld += containerBytes(*keys);
                    }
                }
            }

            /// A particle system's particles, by their count: the list's capacity is the system's own.
            void add(const osgParticle::ParticleSystem& particles)
            {
                mBytes.mGeometry
                    += static_cast<std::uint64_t>(particles.numParticles()) * sizeof(osgParticle::Particle);
                addCurves(particles.getDefaultParticleTemplate());
                for (std::int32_t at = 0; at < particles.numParticles(); ++at)
                    addCurves(*particles.getParticle(at));
            }

            /// A particle shares its three curves with the one it was copied from.
            void addCurves(const osgParticle::Particle& particle)
            {
                for (const osgParticle::Interpolator* const curve : { particle.getSizeInterpolator(),
                         particle.getAlphaInterpolator(), particle.getColorInterpolator() })
                    if (mSeen.meets(curve))
                        mBytes.mObjects += blockOf(curve);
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
            }

            /// One count's: a key list two controllers of the template hold is stated once.
            SeenBlocks mSeen;
        };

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

    std::uint64_t trackBytes(const Animation& track)
    {
        const std::vector<osg::ref_ptr<osgAnimation::Channel>>& channels = track.getChannels();
        std::uint64_t bytes
            = blockOf(&track) + std::uint64_t{ channels.capacity() } * sizeof(osg::ref_ptr<osgAnimation::Channel>);
        for (const osg::ref_ptr<osgAnimation::Channel>& channel : channels)
            bytes += channelBytes(*channel);
        return bytes;
    }

    std::uint64_t keyframeBytes(const SceneUtil::KeyframeHolder& holder)
    {
        using Controllers = SceneUtil::KeyframeHolder::KeyframeControllerMap;
        SeenBlocks seen;
        std::uint64_t bytes = textKeyBytes(holder.mTextKeys)
            + std::uint64_t{ holder.mKeyframeControllers.size() } * treeNodeBytes<Controllers>();
        for (const auto& [node, controller] : holder.mKeyframeControllers)
            bytes += textBytes(node) + wholeBytes(controller.get(), seen);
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
