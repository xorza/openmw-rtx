#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <BulletCollision/BroadphaseCollision/btDbvt.h>
#include <BulletCollision/BroadphaseCollision/btQuantizedBvh.h>
#include <BulletCollision/CollisionShapes/btBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btCompoundShape.h>
#include <BulletCollision/CollisionShapes/btScaledBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btTriangleMesh.h>
#include <LinearMath/btTransform.h>
#include <LinearMath/btVector3.h>
#include <osg/Array>
#include <osg/Callback>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/PrimitiveSet>
#include <osg/Texture2D>
#include <osg/ref_ptr>

#include <components/nif/controller.hpp>
#include <components/nif/data.hpp>
#include <components/nif/niffile.hpp>
#include <components/nif/nifkey.hpp>
#include <components/nif/node.hpp>
#include <components/nif/record.hpp>
#include <components/nifosg/controller.hpp>
#include <components/platform/heap.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/entrybytes.hpp>
#include <components/sceneutil/keyframe.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/riggeometry.hpp>
#include <components/vfs/pathutil.hpp>

namespace Resource
{
    namespace
    {
        /// The block of an object a plain `new` made, as the allocator states it.
        template <class Object>
        std::uint64_t blockOf(const Object* const object)
        {
            return Platform::blockBytes(dynamic_cast<const void*>(object));
        }

        /// **A template is kept by its geometry's bytes and by the blocks of what holds them, and not by its
        /// images'**, which the image cache counts once however many templates share one. The geometry: three
        /// vertices (36 bytes), their normals (36) and one set of coordinates (24), three 16-bit indices (6), and a
        /// range of indices (none) come to 102; a skinned drawable adds its source's four vertices (48), 150; the 16
        /// bytes of its texture's image add nothing; its skin adds two bones, the name of one past what a string
        /// holds in itself, and two influences, of one weight on two vertices and of two weights on one, a vertex
        /// with no weight in neither; a morphed drawable adds its source's two vertices (24) and a target's two
        /// offsets (24). The objects: each node and drawable, each array and primitive set, a buffer object once
        /// for the arrays that share it, each callback of a chain of each kind and each user object, and no state
        /// set.
        TEST(ResourceEntryBytesTest, aTemplateIsKeptByItsGeometryAndTheObjectsThatHoldIt)
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->allocateImage(2, 2, 1, GL_RGBA, GL_UNSIGNED_BYTE);
            ASSERT_EQ(image->getTotalSizeInBytesIncludingMipmaps(), 16u);

            osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
            osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array(3);
            osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array(3);
            osg::ref_ptr<osg::Vec2Array> coordinates = new osg::Vec2Array(3);
            geometry->setVertexArray(vertices);
            geometry->setNormalArray(normals, osg::Array::BIND_PER_VERTEX);
            geometry->setTexCoordArray(0, coordinates);
            osg::ref_ptr<osg::DrawElementsUShort> triangle = new osg::DrawElementsUShort(GL_TRIANGLES);
            for (const std::uint16_t index : std::array<std::uint16_t, 3>{ 0, 1, 2 })
                triangle->push_back(index);
            geometry->addPrimitiveSet(triangle);
            osg::ref_ptr<osg::DrawArrays> range = new osg::DrawArrays(GL_TRIANGLES, 0, 3);
            geometry->addPrimitiveSet(range);
            geometry->getOrCreateStateSet()->setTextureAttributeAndModes(0, new osg::Texture2D(image));

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(geometry);
            ASSERT_EQ(vertices->getBufferObject(), normals->getBufferObject()) << "a buffer object an array";
            ASSERT_EQ(vertices->getBufferObject(), coordinates->getBufferObject());
            std::uint64_t objects = blockOf(root.get()) + blockOf(geometry.get()) + blockOf(vertices.get())
                + blockOf(normals.get()) + blockOf(coordinates.get()) + blockOf(triangle.get()) + blockOf(range.get())
                + blockOf(vertices->getBufferObject()) + blockOf(triangle->getBufferObject());
            EXPECT_EQ(templateBytes(*root).mGeometry, 102u);
            EXPECT_EQ(templateBytes(*root).mObjects, objects);
            EXPECT_EQ(templateBytes(*root).total(), 102u + objects);

            osg::ref_ptr<osg::Geometry> source = new osg::Geometry;
            osg::ref_ptr<osg::Vec3Array> sourceVertices = new osg::Vec3Array(4);
            source->setVertexArray(sourceVertices);
            osg::ref_ptr<SceneUtil::RigGeometry> skinned = new SceneUtil::RigGeometry;
            skinned->setSourceGeometry(source);
            root->addChild(skinned);
            objects += blockOf(skinned.get()) + blockOf(source.get()) + blockOf(sourceVertices.get())
                + blockOf(sourceVertices->getBufferObject());
            EXPECT_EQ(templateBytes(*root).mGeometry, 150u);
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            using Rig = SceneUtil::RigGeometry;
            std::vector<Rig::BoneInfo> bones;
            bones.reserve(2);
            bones.push_back(Rig::BoneInfo{ .mName = "Bip01", .mBoundSphere = {}, .mInvBindMatrix = {} });
            bones.push_back(
                Rig::BoneInfo{ .mName = "Bip01 L UpperArm Twist", .mBoundSphere = {}, .mInvBindMatrix = {} });
            skinned->setBoneInfo(std::move(bones));
            skinned->setInfluences({ Rig::BoneWeights{ { 0, 1.f } }, Rig::BoneWeights{ { 0, 1.f } },
                Rig::BoneWeights{ { 0, 0.5f }, { 1, 0.5f } }, Rig::BoneWeights{} });
            const Rig::InfluenceData* const skin = skinned->getInfluenceData();
            ASSERT_NE(skin, nullptr);
            ASSERT_EQ(skin->mInfluences.size(), 2u);
            ASSERT_GE(skin->mBones[1].mName.capacity(), 22u);
            const std::uint64_t skinBytes = sizeof(Rig::InfluenceData) + 2 * sizeof(Rig::BoneInfo)
                + skin->mBones[1].mName.capacity() + 1 + 2 * sizeof(std::pair<Rig::BoneWeights, Rig::VertexList>)
                + 3 * sizeof(Rig::BoneWeight) + 3 * sizeof(std::uint16_t);
            EXPECT_EQ(templateBytes(*root).mGeometry, 150u + skinBytes);
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            osg::ref_ptr<osg::Geometry> morphSource = new osg::Geometry;
            osg::ref_ptr<osg::Vec3Array> morphVertices = new osg::Vec3Array(2);
            morphSource->setVertexArray(morphVertices);
            osg::ref_ptr<osg::Vec3Array> offsets = new osg::Vec3Array(2);
            osg::ref_ptr<SceneUtil::MorphGeometry> morphed = new SceneUtil::MorphGeometry;
            morphed->setSourceGeometry(morphSource);
            morphed->addMorphTarget(offsets);
            root->addChild(morphed);
            ASSERT_EQ(offsets->getBufferObject(), nullptr);
            objects += blockOf(morphed.get()) + blockOf(morphSource.get()) + blockOf(morphVertices.get())
                + blockOf(morphVertices->getBufferObject()) + blockOf(offsets.get());
            EXPECT_EQ(templateBytes(*root).mGeometry, 198u + skinBytes);
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            // A chain of two update callbacks on the root, an event callback and a cull callback of one each, and a
            // value among the geometry's user objects.
            osg::ref_ptr<osg::Callback> first = new osg::Callback;
            osg::ref_ptr<osg::Callback> nested = new osg::Callback;
            first->setNestedCallback(nested);
            root->setUpdateCallback(first);
            osg::ref_ptr<osg::Callback> onEvent = new osg::Callback;
            root->setEventCallback(onEvent);
            osg::ref_ptr<osg::Callback> onCull = new osg::Callback;
            geometry->setCullCallback(onCull);
            geometry->setUserValue("held", 1);
            ASSERT_NE(geometry->getUserDataContainer(), nullptr);
            ASSERT_EQ(geometry->getUserDataContainer()->getNumUserObjects(), 1u);
            objects += blockOf(first.get()) + blockOf(nested.get()) + blockOf(onEvent.get()) + blockOf(onCull.get())
                + blockOf(geometry->getUserDataContainer())
                + blockOf(geometry->getUserDataContainer()->getUserObject(0));
            EXPECT_EQ(templateBytes(*root).mGeometry, 198u + skinBytes);
            EXPECT_EQ(templateBytes(*root).mObjects, objects);
        }

        /// **A NIF file's records are counted by their blocks**, a record of each type its own, and a record the
        /// file left empty by none.
        TEST(ResourceEntryBytesTest, aNifFilesRecordsAreTheirBlocks)
        {
            constexpr VFS::Path::NormalizedView path("meshes/held.nif");
            Nif::NIFFile file(path);
            EXPECT_EQ(recordBytes(file), 0u);
            file.mRecords.push_back(std::make_unique<Nif::NiNode>());
            file.mRecords.push_back(nullptr);
            file.mRecords.push_back(std::make_unique<Nif::NiKeyframeData>());
            EXPECT_EQ(recordBytes(file), blockOf(file.mRecords[0].get()) + blockOf(file.mRecords[2].get()));
        }

        /// **A keyframe file is kept by the keys its controllers took, as they stand in memory, and by its
        /// controllers**: a rotation key is a time and three quaternions of doubles, 104 bytes, a translation key a
        /// time and three vectors, 40, a scale's 16, each list at its capacity beside the list itself. A list no
        /// controller took goes with the file and adds nothing, nor do keys of another kind of record or a list a
        /// record has none of.
        TEST(ResourceEntryBytesTest, aKeyframeFileIsKeptByItsKeysAndItsControllers)
        {
            using Rotation = Nif::QuaternionKeyMap::MapType::value_type;
            using Translation = Nif::Vector3KeyMap::MapType::value_type;
            using Scale = Nif::FloatKeyMap::MapType::value_type;
            ASSERT_EQ(sizeof(Rotation), 104u) << "4 of time, 4 of padding, 3 x 32";
            ASSERT_EQ(sizeof(Translation), 40u) << "4 of time, 3 x 12";
            ASSERT_EQ(sizeof(Scale), 16u) << "4 of time, 3 x 4";

            constexpr VFS::Path::NormalizedView path("meshes/held.kf");
            Nif::NIFFile file(path);
            SceneUtil::KeyframeHolder holder;
            EXPECT_EQ(keyframeBytes(file, holder), 0u);

            // The controller a loader makes of a keyframe record, sharing the record's lists.
            const auto controllerOf = [](Nif::NiKeyframeData& data) {
                Nif::NiKeyframeController record;
                record.mInterpolator = Nif::NiInterpolatorPtr(nullptr);
                record.mData = Nif::NiKeyframeDataPtr(&data);
                return osg::ref_ptr<NifOsg::KeyframeController>(new NifOsg::KeyframeController(&record));
            };

            auto data = std::make_unique<Nif::NiKeyframeData>();
            data->mRecordType = Nif::RC_NiKeyframeData;
            data->mRotations = std::make_shared<Nif::QuaternionKeyMap>();
            data->mRotations->mKeys.reserve(3);
            data->mTranslations = std::make_shared<Nif::Vector3KeyMap>();
            data->mTranslations->mKeys.reserve(2);
            Nif::NiKeyframeData& moved = *data;
            file.mRecords.push_back(std::move(data));
            EXPECT_EQ(keyframeBytes(file, holder), 0u) << "lists no controller took, which go with the file";

            const osg::ref_ptr<NifOsg::KeyframeController> first = controllerOf(moved);
            holder.mKeyframeControllers.emplace("Bip01", first);
            const std::uint64_t keys = sizeof(Nif::QuaternionKeyMap) + 3 * 104 + sizeof(Nif::Vector3KeyMap) + 2 * 40;
            EXPECT_EQ(keyframeBytes(file, holder), keys + blockOf(first.get()));

            auto floats = std::make_unique<Nif::NiFloatData>();
            floats->mRecordType = Nif::RC_NiFloatData;
            floats->mKeyList = std::make_shared<Nif::FloatKeyMap>();
            floats->mKeyList->mKeys.reserve(100);
            const Nif::FloatKeyMapPtr shared = floats->mKeyList;
            file.mRecords.push_back(std::move(floats));
            file.mRecords.push_back(nullptr);
            ASSERT_EQ(shared.use_count(), 2);
            EXPECT_EQ(keyframeBytes(file, holder), keys + blockOf(first.get()))
                << "a float controller's keys counted as a keyframe's";

            auto scaled = std::make_unique<Nif::NiKeyframeData>();
            scaled->mRecordType = Nif::RC_NiKeyframeData;
            scaled->mScales = std::make_shared<Nif::FloatKeyMap>();
            scaled->mScales->mKeys.reserve(5);
            Nif::NiKeyframeData& grown = *scaled;
            file.mRecords.push_back(std::move(scaled));
            const osg::ref_ptr<NifOsg::KeyframeController> second = controllerOf(grown);
            holder.mKeyframeControllers.emplace("Bip01 Head", second);
            const std::uint64_t scales = sizeof(Nif::FloatKeyMap) + 5 * 16;
            EXPECT_EQ(keyframeBytes(file, holder), keys + scales + blockOf(first.get()) + blockOf(second.get()));
        }

        /// **A shape is kept by its triangles and the tree over them**: two triangles of a mesh with a vector a
        /// vertex and three 32-bit indices a triangle hold six vectors and 2 x 12 bytes, and Bullet's tree over two
        /// leaves three nodes under one header; in a compound, a child and the one leaf of the tree over its children,
        /// then a second child scaled, its scaling's own object over the triangles' and the tree two leaves under a
        /// node.
        TEST(ResourceEntryBytesTest, aShapeIsKeptByItsTrianglesAndTheirTree)
        {
            BulletShape shape;
            EXPECT_EQ(shapeBytes(shape), sizeof(BulletShape));

            const auto makeTriangles = [] {
                auto mesh = std::make_unique<btTriangleMesh>();
                mesh->addTriangle(btVector3(0, 0, 0), btVector3(1, 0, 0), btVector3(0, 1, 0));
                mesh->addTriangle(btVector3(0, 0, 1), btVector3(1, 0, 1), btVector3(0, 1, 1));
                return new TriangleMeshShape(mesh.release(), true);
            };
            const std::uint64_t triangles = sizeof(btBvhTriangleMeshShape) + sizeof(btTriangleMesh)
                + 6 * sizeof(btVector3) + 2 * 12 + sizeof(btQuantizedBvh) + sizeof(btBvhSubtreeInfo)
                + 3 * sizeof(btQuantizedBvhNode);
            shape.mAvoidCollisionShape.reset(makeTriangles());
            EXPECT_EQ(shapeBytes(shape), sizeof(BulletShape) + triangles);

            auto compound = std::make_unique<btCompoundShape>();
            compound->addChildShape(btTransform::getIdentity(), makeTriangles());
            btCompoundShape& parts = *compound;
            shape.mCollisionShape.reset(compound.release());
            EXPECT_EQ(shapeBytes(shape),
                sizeof(BulletShape) + 2 * triangles + sizeof(btCompoundShape) + sizeof(btCompoundShapeChild)
                    + sizeof(btDbvt) + sizeof(btDbvtNode));

            parts.addChildShape(
                btTransform::getIdentity(), new ScaledTriangleMeshShape(makeTriangles(), btVector3(2, 2, 2)));
            EXPECT_EQ(shapeBytes(shape),
                sizeof(BulletShape) + 3 * triangles + sizeof(btScaledBvhTriangleMeshShape) + sizeof(btCompoundShape)
                    + 2 * sizeof(btCompoundShapeChild) + sizeof(btDbvt) + 3 * sizeof(btDbvtNode));
        }
    }
}
