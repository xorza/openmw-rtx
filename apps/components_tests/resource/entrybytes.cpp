#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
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
#include <osg/Node>
#include <osg/PrimitiveSet>
#include <osg/Texture2D>
#include <osg/Vec3>
#include <osg/ref_ptr>
#include <osgAnimation/Animation>
#include <osgAnimation/BasicAnimationManager>
#include <osgAnimation/Channel>
#include <osgAnimation/Keyframe>
#include <osgAnimation/Sampler>
#include <osgParticle/ConstantRateCounter>
#include <osgParticle/Counter>
#include <osgParticle/ModularProgram>
#include <osgParticle/Particle>
#include <osgParticle/ParticleSystem>
#include <osgParticle/Placer>
#include <osgParticle/Shooter>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <components/nif/controller.hpp>
#include <components/nif/data.hpp>
#include <components/nif/niffile.hpp>
#include <components/nif/nifkey.hpp>
#include <components/nif/node.hpp>
#include <components/nif/record.hpp>
#include <components/nifosg/controller.hpp>
#include <components/nifosg/particle.hpp>
#include <components/platform/heap.hpp>
#include <components/resource/animation.hpp>
#include <components/resource/bulletshape.hpp>
#include <components/resource/entrybytes.hpp>
#include <components/resource/heldbytes.hpp>
#include <components/resource/treenodebytes.hpp>
#include <components/sceneutil/keyframe.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/osgacontroller.hpp>
#include <components/sceneutil/riggeometry.hpp>
#include <components/sceneutil/statesetupdater.hpp>
#include <components/sceneutil/textkeymap.hpp>
#include <components/sceneutil/userdata.hpp>
#include <components/vfs/pathutil.hpp>

namespace Resource
{
    namespace
    {
        using TextKeys = std::multimap<float, std::string>;
        using TextGroups = std::set<std::string, std::less<>>;
        using Controllers = SceneUtil::KeyframeHolder::KeyframeControllerMap;

        /// A text of more characters than a string holds in itself.
        constexpr const char* sLongText = "SoundGen: a text past what a string holds in itself";

        /// The controller a loader makes of a keyframe record, sharing the record's lists.
        osg::ref_ptr<NifOsg::KeyframeController> keyframeControllerOf(Nif::NiKeyframeData& data)
        {
            Nif::NiKeyframeController record;
            record.mInterpolator = Nif::NiInterpolatorPtr(nullptr);
            record.mData = Nif::NiKeyframeDataPtr(&data);
            return new NifOsg::KeyframeController(&record);
        }

        /// **A block is met once, and null never**, in whatever order blocks come.
        TEST(ResourceHeldBytesTest, aBlockIsMetOnceAndNullNever)
        {
            const std::array<std::int32_t, 3> blocks{};
            SeenBlocks seen;
            EXPECT_TRUE(seen.meets(&blocks[1]));
            EXPECT_TRUE(seen.meets(blocks.data()));
            EXPECT_TRUE(seen.meets(&blocks[2]));
            for (const std::int32_t& block : blocks)
                EXPECT_FALSE(seen.meets(&block)) << &block - blocks.data();
            EXPECT_FALSE(seen.meets(nullptr));
            EXPECT_FALSE(seen.meets(nullptr));
        }

        /// **A string states its text past what it holds in itself**: nothing of fifteen characters, and of sixteen
        /// its room and the terminator.
        TEST(ResourceHeldBytesTest, aStringStatesItsTextPastWhatItHoldsInItself)
        {
            EXPECT_EQ(textBytes(std::string()), 0u);
            ASSERT_EQ(std::string().capacity(), 15u) << "what a string holds in itself";
            EXPECT_EQ(textBytes(std::string(15, 'a')), 0u);
            const std::string past(16, 'a');
            ASSERT_GE(past.capacity(), 16u);
            EXPECT_EQ(textBytes(past), past.capacity() + 1);

            const osg::ref_ptr<osg::Node> node = new osg::Node;
            const std::uint64_t block = Platform::blockBytes(dynamic_cast<const void*>(node.get()));
            EXPECT_EQ(objectBytes(node.get()), block);
            node->setName(past);
            EXPECT_EQ(objectBytes(node.get()), block + node->getName().capacity() + 1);
            EXPECT_EQ(objectBytes(nullptr), 0u);
        }

        /// **A node is what a tree of the standard library asks of the allocator for one more value**, each kind
        /// against a tree of its own with the library's allocator, whose requests the binary's `operator new` counts:
        /// one request a value, of the bytes stated. A node is its links and its value, so three more 64-bit words
        /// in the value are 24 bytes more in the node.
        TEST(ResourceTreeNodeBytesTest, aNodeIsWhatATreeAsksOfTheAllocatorForOneValue)
        {
            using Rtx::Testing::allocatedBytesIn;
            using Rtx::Testing::allocationsIn;

            std::set<std::uint32_t> units{ 0 };
            EXPECT_EQ(allocationsIn([&] { units.insert(1); }), 1u);
            EXPECT_EQ(allocatedBytesIn([&] { units.insert(2); }), treeNodeBytes<std::set<std::uint32_t>>());

            TextKeys keys{ { 0.f, "start" } };
            EXPECT_EQ(allocationsIn([&] { keys.emplace(1.f, "loop"); }), 1u);
            EXPECT_EQ(allocatedBytesIn([&] { keys.emplace(1.f, "stop"); }), treeNodeBytes<TextKeys>());

            TextGroups groups{ "idle" };
            EXPECT_EQ(allocationsIn([&] { groups.emplace("walk"); }), 1u);
            EXPECT_EQ(allocatedBytesIn([&] { groups.emplace("run"); }), treeNodeBytes<TextGroups>());

            Controllers controllers;
            controllers.emplace("Bip01", nullptr);
            EXPECT_EQ(allocationsIn([&] { controllers.emplace("Bip01 Head", nullptr); }), 1u);
            EXPECT_EQ(
                allocatedBytesIn([&] { controllers.emplace("Bip01 Neck", nullptr); }), treeNodeBytes<Controllers>());

            using Word = std::set<std::uint64_t>;
            using FourWords = std::set<std::array<std::uint64_t, 4>>;
            EXPECT_EQ(treeNodeBytes<FourWords>(), treeNodeBytes<Word>() + 24);
            EXPECT_EQ(
                (treeNodeBytes<std::map<std::uint64_t, std::array<std::uint64_t, 3>>>()), treeNodeBytes<FourWords>());
            EXPECT_EQ(treeNodeBytes<std::multiset<std::uint64_t>>(), treeNodeBytes<Word>());
        }

        /// **Each controller states every list it holds, at its capacity beside the list itself**, shown by lists of
        /// different lengths a member: a key of a float is 16 bytes, of a vector 40, of a flag 8, and a visibility
        /// record's own list a time and a flag, 8. A list of interpolators or of textures is its room, and a set of
        /// texture units a node a unit.
        TEST(ResourceHeldBytesTest, eachControllerStatesEveryListItHolds)
        {
            const auto floats = [](const std::size_t room) {
                auto keys = std::make_shared<Nif::FloatKeyMap>();
                keys->mKeys.reserve(room);
                return keys;
            };
            const auto vectors = [](const std::size_t room) {
                auto keys = std::make_shared<Nif::Vector3KeyMap>();
                keys->mKeys.reserve(room);
                return keys;
            };
            const auto held = [](const HeldBytes& holder) {
                SeenBlocks seen;
                return holder.getHeldBytes(seen);
            };
            constexpr std::uint64_t floatList = sizeof(Nif::FloatKeyMap);
            constexpr std::uint64_t vectorList = sizeof(Nif::Vector3KeyMap);
            ASSERT_EQ(sizeof(Nif::BoolKeyMap::MapType::value_type), 8u) << "4 of time, 3 x 1, rounded to four";

            Nif::NiUVData scrolling;
            for (std::size_t list = 0; list < scrolling.mKeyList.size(); ++list)
                scrolling.mKeyList[list] = floats(list + 1);
            const osg::ref_ptr<NifOsg::UVController> scrolls = new NifOsg::UVController(&scrolling, {});
            EXPECT_EQ(held(*scrolls), 4 * floatList + (1 + 2 + 3 + 4) * 16);
            const osg::ref_ptr<NifOsg::UVController> scrollsTwo = new NifOsg::UVController(&scrolling, { 0, 3 });
            EXPECT_EQ(
                held(*scrollsTwo), 4 * floatList + (1 + 2 + 3 + 4) * 16 + 2 * treeNodeBytes<std::set<std::uint32_t>>());

            Nif::NiFloatData rolling;
            rolling.mKeyList = floats(2);
            Nif::NiRollController roll;
            roll.mInterpolator = Nif::NiInterpolatorPtr(nullptr);
            roll.mData = Nif::NiFloatDataPtr(&rolling);
            const osg::ref_ptr<NifOsg::RollController> rolls = new NifOsg::RollController(&roll);
            EXPECT_EQ(held(*rolls), floatList + 2 * 16);

            // An object stated whole is its block and what it holds, once: a second of the same list its block alone.
            const osg::ref_ptr<NifOsg::RollController> rollsToo = new NifOsg::RollController(&roll);
            SeenBlocks met;
            EXPECT_EQ(wholeBytes(rolls.get(), met), objectBytes(rolls.get()) + floatList + 2 * 16);
            EXPECT_EQ(wholeBytes(rolls.get(), met), 0u) << "an object met before";
            EXPECT_EQ(wholeBytes(rollsToo.get(), met), objectBytes(rollsToo.get())) << "a list met before";
            EXPECT_EQ(wholeBytes(nullptr, met), 0u);
            const std::uint64_t unnamed = objectBytes(rollsToo.get());
            rollsToo->setName("Bip01 L UpperArm Twist roll");
            SeenBlocks metNothing;
            EXPECT_EQ(wholeBytes(rollsToo.get(), metNothing),
                unnamed + rollsToo->getName().capacity() + 1 + floatList + 2 * 16)
                << "an object's name";

            Nif::NiPosData colouring;
            colouring.mKeyList = vectors(3);
            Nif::NiMaterialColorController colour;
            colour.mInterpolator = Nif::NiInterpolatorPtr(nullptr);
            colour.mData = Nif::NiPosDataPtr(&colouring);
            const osg::ref_ptr<NifOsg::MaterialColorController> colours
                = new NifOsg::MaterialColorController(&colour, nullptr);
            EXPECT_EQ(held(*colours), vectorList + 3 * 40);

            Nif::NiPosData along;
            along.mKeyList = vectors(2);
            Nif::NiFloatData percent;
            percent.mKeyList = floats(5);
            Nif::NiPathController path;
            path.mPathData = Nif::NiPosDataPtr(&along);
            path.mPercentData = Nif::NiFloatDataPtr(&percent);
            const osg::ref_ptr<NifOsg::PathController> follows = new NifOsg::PathController(&path);
            EXPECT_EQ(held(*follows), vectorList + 2 * 40 + floatList + 5 * 16);

            // A path walked at a constant speed holds its travelled length besides: at 32 points a key, and its start.
            along.mKeyList->mKeys = { { 0.f, { osg::Vec3f(), {}, {} } }, { 1.f, { osg::Vec3f(10, 0, 0), {}, {} } } };
            ASSERT_EQ(along.mKeyList->mKeys.capacity(), 2u);
            path.mPathFlags = Nif::NiPathController::Flag_ConstVelocity;
            const osg::ref_ptr<NifOsg::PathController> walks = new NifOsg::PathController(&path);
            EXPECT_EQ(held(*walks),
                vectorList + 2 * 40 + floatList + 5 * 16 + sizeof(std::vector<float>) + (2 * 32 + 1) * sizeof(float));

            // A keyframe controller driven along a path holds the path's lists.
            Nif::NiPathInterpolator pathing;
            pathing.mRecordType = Nif::RC_NiPathInterpolator;
            pathing.mPathData = Nif::NiPosDataPtr(&along);
            pathing.mPercentData = Nif::NiFloatDataPtr(&percent);
            Nif::NiKeyframeController keyed;
            keyed.mInterpolator = Nif::NiInterpolatorPtr(&pathing);
            const osg::ref_ptr<NifOsg::KeyframeController> travels = new NifOsg::KeyframeController(&keyed);
            EXPECT_EQ(held(*travels), vectorList + 2 * 40 + floatList + 5 * 16);

            // A visibility controller holds its record's own list, or its interpolator's keys.
            Nif::NiVisData showing;
            showing.mKeys = std::make_shared<std::vector<std::pair<float, bool>>>();
            showing.mKeys->reserve(3);
            Nif::NiVisController show;
            show.mInterpolator = Nif::NiInterpolatorPtr(nullptr);
            show.mData = Nif::NiVisDataPtr(&showing);
            const osg::ref_ptr<NifOsg::VisController> shows = new NifOsg::VisController(&show, 0);
            EXPECT_EQ(held(*shows), sizeof(std::vector<std::pair<float, bool>>) + 3 * 8);

            Nif::NiBoolData flags;
            flags.mKeyList = std::make_shared<Nif::BoolKeyMap>();
            flags.mKeyList->mKeys.reserve(4);
            Nif::NiBoolInterpolator flagged;
            flagged.mRecordType = Nif::RC_NiBoolInterpolator;
            flagged.mData = Nif::NiBoolDataPtr(&flags);
            Nif::NiVisController blink;
            blink.mInterpolator = Nif::NiInterpolatorPtr(&flagged);
            const osg::ref_ptr<NifOsg::VisController> blinks = new NifOsg::VisController(&blink, 0);
            EXPECT_EQ(held(*blinks), sizeof(Nif::BoolKeyMap) + 4 * 8);

            // Two morphs' lists, and the room for their two interpolators.
            Nif::NiMorphData morphing;
            morphing.mMorphs.resize(2);
            morphing.mMorphs[0].mKeyFrames = floats(2);
            morphing.mMorphs[1].mKeyFrames = floats(1);
            Nif::NiGeomMorpherController morph;
            morph.mData = Nif::NiMorphDataPtr(&morphing);
            const osg::ref_ptr<NifOsg::GeomMorpherController> morphs = new NifOsg::GeomMorpherController(&morph);
            EXPECT_EQ(held(*morphs), 2 * sizeof(NifOsg::FloatInterpolator) + 2 * floatList + (2 + 1) * 16);

            // Three textures to flip through, and the keys of the interpolator that times them.
            Nif::NiFloatData timing;
            timing.mKeyList = floats(6);
            Nif::NiFloatInterpolator timed;
            timed.mRecordType = Nif::RC_NiFloatInterpolator;
            timed.mData = Nif::NiFloatDataPtr(&timing);
            Nif::NiFlipController flip;
            flip.mInterpolator = Nif::NiInterpolatorPtr(&timed);
            const std::vector<osg::ref_ptr<osg::Texture2D>> textures(3);
            const osg::ref_ptr<NifOsg::FlipController> flips = new NifOsg::FlipController(&flip, textures);
            EXPECT_EQ(held(*flips), 3 * sizeof(osg::ref_ptr<osg::Texture2D>) + floatList + 6 * 16);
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
        /// set. What its callbacks and operators hold: the three rotation keys (104 bytes each) of a keyframe record
        /// two controllers share, once; the two alpha keys (16) of a controller under a state set's composite
        /// updater; the two colour keys (52) of a particle program's operator. Two particles, copies of one, are
        /// their two bodies and the three curves they share, beside the three of their system's own template. An
        /// emitter holds room for its three targets (12 bytes), a placer, a shooter and a counter, each its block, and
        /// the three curves of a particle of its own; a second emitter of the same placer and shooter adds its
        /// counter alone. The root's text keys are a node a key and a node a group, two keys of one group, and the
        /// text of the one a string does not hold in itself. A name is its object's where a string does not hold it
        /// in itself: a node's, a drawable's, a callback's and an array's, and not a name of twelve characters.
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
            std::uint64_t objects = objectBytes(root.get()) + objectBytes(geometry.get()) + objectBytes(vertices.get())
                + objectBytes(normals.get()) + objectBytes(coordinates.get()) + objectBytes(triangle.get())
                + objectBytes(range.get()) + objectBytes(vertices->getBufferObject())
                + objectBytes(triangle->getBufferObject());
            EXPECT_EQ(templateBytes(*root).mGeometry, 102u);
            EXPECT_EQ(templateBytes(*root).mObjects, objects);
            EXPECT_EQ(templateBytes(*root).total(), 102u + objects);

            osg::ref_ptr<osg::Geometry> source = new osg::Geometry;
            osg::ref_ptr<osg::Vec3Array> sourceVertices = new osg::Vec3Array(4);
            source->setVertexArray(sourceVertices);
            osg::ref_ptr<SceneUtil::RigGeometry> skinned = new SceneUtil::RigGeometry;
            skinned->setSourceGeometry(source);
            root->addChild(skinned);
            objects += objectBytes(skinned.get()) + objectBytes(source.get()) + objectBytes(sourceVertices.get())
                + objectBytes(sourceVertices->getBufferObject());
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
            objects += objectBytes(morphed.get()) + objectBytes(morphSource.get()) + objectBytes(morphVertices.get())
                + objectBytes(morphVertices->getBufferObject()) + objectBytes(offsets.get());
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
            objects += objectBytes(first.get()) + objectBytes(nested.get()) + objectBytes(onEvent.get())
                + objectBytes(onCull.get()) + objectBytes(geometry->getUserDataContainer())
                + objectBytes(geometry->getUserDataContainer()->getUserObject(0));
            EXPECT_EQ(templateBytes(*root).mGeometry, 198u + skinBytes);
            EXPECT_EQ(templateBytes(*root).mObjects, objects);
            EXPECT_EQ(templateBytes(*root).mHeld, 0u) << "a callback or a value that states nothing";

            Nif::NiKeyframeData turning;
            turning.mRotations = std::make_shared<Nif::QuaternionKeyMap>();
            turning.mRotations->mKeys.reserve(3);
            const osg::ref_ptr<NifOsg::KeyframeController> turns = keyframeControllerOf(turning);
            const osg::ref_ptr<NifOsg::KeyframeController> turnsToo = keyframeControllerOf(turning);
            osg::ref_ptr<osg::Group> arm = new osg::Group;
            osg::ref_ptr<osg::Group> hand = new osg::Group;
            arm->setUpdateCallback(turns.get());
            hand->setUpdateCallback(turnsToo.get());
            arm->addChild(hand);
            root->addChild(arm);
            objects += objectBytes(arm.get()) + objectBytes(hand.get()) + objectBytes(turns.get())
                + objectBytes(turnsToo.get());
            std::uint64_t held = sizeof(Nif::QuaternionKeyMap) + 3 * 104;
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "a list two controllers share";
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            Nif::NiFloatData fading;
            fading.mKeyList = std::make_shared<Nif::FloatKeyMap>();
            fading.mKeyList->mKeys.reserve(2);
            Nif::NiAlphaController fade;
            fade.mInterpolator = Nif::NiInterpolatorPtr(nullptr);
            fade.mData = Nif::NiFloatDataPtr(&fading);
            const osg::ref_ptr<NifOsg::AlphaController> fades = new NifOsg::AlphaController(&fade);
            osg::ref_ptr<SceneUtil::CompositeStateSetUpdater> composite = new SceneUtil::CompositeStateSetUpdater;
            composite->addController(fades);
            geometry->setUpdateCallback(composite.get());
            objects += objectBytes(composite.get()) + objectBytes(fades.get());
            held += sizeof(Nif::FloatKeyMap) + 2 * 16;
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "a controller under a composite";
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            Nif::NiColorData colours;
            colours.mKeyMap = std::make_shared<Nif::Vector4KeyMap>();
            colours.mKeyMap->mKeys.reserve(2);
            ASSERT_EQ(sizeof(Nif::Vector4KeyMap::MapType::value_type), 52u) << "4 of time, 3 x 16";
            osg::ref_ptr<osgParticle::ModularProgram> program = new osgParticle::ModularProgram;
            const osg::ref_ptr<NifOsg::ParticleColorAffector> tint = new NifOsg::ParticleColorAffector(&colours);
            program->addOperator(tint);
            root->addChild(program);
            objects += objectBytes(program.get()) + objectBytes(tint.get());
            held += sizeof(Nif::Vector4KeyMap) + 2 * 52;
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "a particle program's operator";
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            osg::ref_ptr<osgParticle::ParticleSystem> sparks = new osgParticle::ParticleSystem;
            const osgParticle::Particle spark;
            sparks->createParticle(&spark);
            sparks->createParticle(&spark);
            root->addChild(sparks);
            ASSERT_EQ(sparks->numParticles(), 2);
            const osgParticle::Particle& own = sparks->getDefaultParticleTemplate();
            objects += objectBytes(sparks.get()) + objectBytes(spark.getSizeInterpolator())
                + objectBytes(spark.getAlphaInterpolator()) + objectBytes(spark.getColorInterpolator())
                + objectBytes(own.getSizeInterpolator()) + objectBytes(own.getAlphaInterpolator())
                + objectBytes(own.getColorInterpolator());
            EXPECT_EQ(templateBytes(*root).mGeometry, 198u + skinBytes + 2 * sizeof(osgParticle::Particle));
            EXPECT_EQ(templateBytes(*root).mObjects, objects);
            const auto curvesOf = [](const osgParticle::Particle& particle) {
                return objectBytes(particle.getSizeInterpolator()) + objectBytes(particle.getAlphaInterpolator())
                    + objectBytes(particle.getColorInterpolator());
            };
            const osg::ref_ptr<NifOsg::Emitter> emits = new NifOsg::Emitter({ 1, 2, 3 });
            root->addChild(emits);
            objects += objectBytes(emits.get()) + curvesOf(emits->getParticleTemplate());
            held += 3 * 4;
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "an emitter's targets";
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            const osg::ref_ptr<osgParticle::Placer> placer = new NifOsg::BoxPlacer;
            emits->setPlacer(placer);
            held += objectBytes(placer.get());
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "an emitter's placer";
            const osg::ref_ptr<osgParticle::Shooter> shooter = new NifOsg::ParticleShooter;
            emits->setShooter(shooter);
            held += objectBytes(shooter.get());
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "an emitter's shooter";
            const osg::ref_ptr<osgParticle::Counter> rate = new osgParticle::ConstantRateCounter;
            emits->setCounter(rate);
            held += objectBytes(rate.get());
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "an emitter's counter";

            const osg::ref_ptr<NifOsg::Emitter> emitsToo = new NifOsg::Emitter(std::vector<std::int32_t>{});
            const osg::ref_ptr<osgParticle::Counter> rateToo = new osgParticle::ConstantRateCounter;
            emitsToo->setPlacer(placer);
            emitsToo->setShooter(shooter);
            emitsToo->setCounter(rateToo);
            root->addChild(emitsToo);
            objects += objectBytes(emitsToo.get()) + curvesOf(emitsToo->getParticleTemplate());
            held += objectBytes(rateToo.get());
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "a placer and a shooter two emitters share";
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            SceneUtil::TextKeyMap textKeys;
            textKeys.emplace(0.f, "Idle: Start");
            textKeys.emplace(1.f, std::string("Idle: ") + sLongText);
            ASSERT_EQ(root->getUserDataContainer(), nullptr);
            SceneUtil::addUserData(*root, std::move(textKeys));
            const SceneUtil::TextKeyMap* const kept = SceneUtil::findUserData<SceneUtil::TextKeyMap>(*root);
            ASSERT_NE(kept, nullptr);
            ASSERT_EQ(kept->getGroups().size(), 1u);
            ASSERT_GE(kept->rbegin()->second.capacity(), 57u);
            objects += objectBytes(root->getUserDataContainer())
                + objectBytes(root->getUserDataContainer()->getUserObject(0));
            held += 2 * treeNodeBytes<TextKeys>() + treeNodeBytes<TextGroups>() + kept->rbegin()->second.capacity() + 1;
            EXPECT_EQ(templateBytes(*root).mHeld, held) << "a model's text keys";
            EXPECT_EQ(templateBytes(*root).mObjects, objects);

            hand->setName("Bip01 L Hand");
            EXPECT_EQ(templateBytes(*root).mObjects, objects) << "a name a string holds in itself";
            arm->setName("Bip01 L UpperArm Twist");
            ASSERT_GE(arm->getName().capacity(), 22u);
            objects += arm->getName().capacity() + 1;
            EXPECT_EQ(templateBytes(*root).mObjects, objects) << "a node's name";
            geometry->setName("Tri Bip01 L UpperArm Twist");
            objects += geometry->getName().capacity() + 1;
            EXPECT_EQ(templateBytes(*root).mObjects, objects) << "a drawable's name";
            turns->setName("Bip01 L UpperArm Twist keys");
            objects += turns->getName().capacity() + 1;
            EXPECT_EQ(templateBytes(*root).mObjects, objects) << "a callback's name";
            vertices->setName("Tri Bip01 L UpperArm Twist vertices");
            objects += vertices->getName().capacity() + 1;
            EXPECT_EQ(templateBytes(*root).mObjects, objects) << "an array's name";
            EXPECT_EQ(templateBytes(*root).mHeld, held);

            EXPECT_EQ(
                templateBytes(*root).total(), 198u + skinBytes + 2 * sizeof(osgParticle::Particle) + held + objects);
        }

        /// **An animation read through osgAnimation is its template's, keyframes and all, and its keyframe entry's
        /// channels are clones without them**: the template's animation manager holds its list of one animation, the
        /// animation its list of one channel, and the channel itself, its sampler, its target, a name past what a
        /// string holds in itself, and the container with room for four keys of a time and a vector. The entry's
        /// controller, under one node of the entry's map, holds one track of the channel's clone, which shares the
        /// container and states none of it, and two emulated animations. The animation, the track and one emulated
        /// animation have a name of 31 characters each, which a copy keeps in room for 31 in the libraries the tree
        /// builds with.
        TEST(ResourceEntryBytesTest, anOsgAnimationsKeyframesAreItsTemplatesAndItsClonesTheEntrys)
        {
            osg::ref_ptr<osgAnimation::Vec3LinearChannel> channel = new osgAnimation::Vec3LinearChannel;
            channel->setName("translate");
            channel->setTargetName("Bip01 L UpperArm Twist");
            osgAnimation::Vec3KeyframeContainer* const keys
                = channel->getOrCreateSampler()->getOrCreateKeyframeContainer();
            keys->reserve(4);
            keys->push_back(osgAnimation::Vec3Keyframe(0.0, osg::Vec3(1.0f, 2.0f, 3.0f)));
            const std::string longName(31, 'a');
            ASSERT_EQ(std::string(longName).capacity(), 31u);
            osg::ref_ptr<osgAnimation::Animation> animation = new osgAnimation::Animation;
            const std::uint64_t unnamedAnimation = objectBytes(animation.get());
            animation->setName(longName);
            ASSERT_EQ(animation->getName().capacity(), 31u);
            animation->addChannel(channel);
            osg::ref_ptr<osgAnimation::BasicAnimationManager> manager = new osgAnimation::BasicAnimationManager;
            manager->registerAnimation(animation);
            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->setUpdateCallback(manager.get());

            const auto beside = [](osgAnimation::Channel& of) {
                return objectBytes(&of) + blockOf(of.getSampler()) + blockOf(of.getTarget())
                    + of.getTargetName().capacity() + 1;
            };
            ASSERT_GE(channel->getTargetName().capacity(), 22u);
            const std::uint64_t keyframes = blockOf(keys) + 4 * sizeof(osgAnimation::Vec3Keyframe);
            EXPECT_EQ(templateBytes(*root).mHeld,
                manager->getAnimationList().capacity() * sizeof(osg::ref_ptr<osgAnimation::Animation>)
                    + unnamedAnimation + 31 + 1
                    + animation->getChannels().capacity() * sizeof(osg::ref_ptr<osgAnimation::Channel>)
                    + beside(*channel) + keyframes);
            EXPECT_EQ(templateBytes(*root).mObjects, objectBytes(root.get()) + objectBytes(manager.get()));

            const osg::ref_ptr<osgAnimation::Channel> clone = channel->clone();
            ASSERT_EQ(clone->getSampler()->getKeyframeContainer(), keys) << "a clone with keyframes of its own";
            ASSERT_NE(clone->getSampler(), channel->getSampler());
            osg::ref_ptr<Animation> track = new Animation;
            const std::uint64_t unnamedTrack = objectBytes(track.get());
            track->setName(longName);
            ASSERT_EQ(track->getName().capacity(), 31u);
            track->addChannel(clone);
            osg::ref_ptr<SceneUtil::OsgAnimationController> controller = new SceneUtil::OsgAnimationController;
            controller->addMergedAnimationTrack(track);
            controller->setEmulatedAnimations({ SceneUtil::EmulatedAnimation{},
                SceneUtil::EmulatedAnimation{ .mStartTime = 0.f, .mStopTime = 1.f, .mName = longName } });
            SceneUtil::KeyframeHolder holder;
            holder.mKeyframeControllers.emplace("bip01", controller);
            // A list made by one push or copied whole has room for what it holds.
            EXPECT_EQ(keyframeBytes(holder),
                treeNodeBytes<Controllers>() + objectBytes(controller.get()) + 2 * sizeof(SceneUtil::EmulatedAnimation)
                    + 31 + 1 + sizeof(osg::ref_ptr<Animation>) + unnamedTrack + 31 + 1
                    + track->getChannels().capacity() * sizeof(osg::ref_ptr<osgAnimation::Channel>) + beside(*clone));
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

        /// **A keyframe entry is kept by its controllers and by the key lists they hold, as the lists stand in
        /// memory**: a rotation key is a time and three quaternions of doubles, 104 bytes, a translation key a time
        /// and three vectors, 40, a scale's 16, each list at its capacity beside the list itself. A list two
        /// controllers hold is stated once. The map that names the controllers is a node each, with a name a string
        /// does not hold in itself, and a controller under a second name is that node alone; the entry's text keys
        /// are a node a key and a node a group, three keys of two groups, with the text of the one that is long.
        TEST(ResourceEntryBytesTest, aKeyframeEntryIsKeptByItsControllersAndTheKeysTheyHold)
        {
            using Rotation = Nif::QuaternionKeyMap::MapType::value_type;
            using Translation = Nif::Vector3KeyMap::MapType::value_type;
            using Scale = Nif::FloatKeyMap::MapType::value_type;
            ASSERT_EQ(sizeof(Rotation), 104u) << "4 of time, 4 of padding, 3 x 32";
            ASSERT_EQ(sizeof(Translation), 40u) << "4 of time, 3 x 12";
            ASSERT_EQ(sizeof(Scale), 16u) << "4 of time, 3 x 4";

            SceneUtil::KeyframeHolder holder;
            EXPECT_EQ(keyframeBytes(holder), 0u);

            Nif::NiKeyframeData moved;
            moved.mRotations = std::make_shared<Nif::QuaternionKeyMap>();
            moved.mRotations->mKeys.reserve(3);
            moved.mTranslations = std::make_shared<Nif::Vector3KeyMap>();
            moved.mTranslations->mKeys.reserve(2);
            const osg::ref_ptr<NifOsg::KeyframeController> first = keyframeControllerOf(moved);
            holder.mKeyframeControllers.emplace("Bip01", first);
            const std::uint64_t node = treeNodeBytes<Controllers>();
            const std::uint64_t keys = sizeof(Nif::QuaternionKeyMap) + 3 * 104 + sizeof(Nif::Vector3KeyMap) + 2 * 40;
            EXPECT_EQ(keyframeBytes(holder), keys + node + objectBytes(first.get()));

            const osg::ref_ptr<NifOsg::KeyframeController> again = keyframeControllerOf(moved);
            holder.mKeyframeControllers.emplace("Bip01 Spine", again);
            EXPECT_EQ(keyframeBytes(holder), keys + 2 * node + objectBytes(first.get()) + objectBytes(again.get()))
                << "the lists two controllers share";

            Nif::NiKeyframeData grown;
            grown.mScales = std::make_shared<Nif::FloatKeyMap>();
            grown.mScales->mKeys.reserve(5);
            const osg::ref_ptr<NifOsg::KeyframeController> second = keyframeControllerOf(grown);
            const auto named = holder.mKeyframeControllers.emplace("Bip01 L UpperArm Twist", second).first;
            ASSERT_GE(named->first.capacity(), 22u);
            const std::uint64_t scales = sizeof(Nif::FloatKeyMap) + 5 * 16;
            EXPECT_EQ(keyframeBytes(holder),
                keys + scales + 3 * node + named->first.capacity() + 1 + objectBytes(first.get())
                    + objectBytes(again.get()) + objectBytes(second.get()));

            holder.mKeyframeControllers.emplace("Bip01 Head", second);
            const std::uint64_t controllers = keys + scales + 4 * node + named->first.capacity() + 1
                + objectBytes(first.get()) + objectBytes(again.get()) + objectBytes(second.get());
            EXPECT_EQ(keyframeBytes(holder), controllers) << "a controller under a second name";

            holder.mTextKeys.emplace(0.f, "Walk: Start");
            EXPECT_EQ(keyframeBytes(holder), controllers + treeNodeBytes<TextKeys>() + treeNodeBytes<TextGroups>());
            holder.mTextKeys.emplace(1.f, "Walk: Stop");
            EXPECT_EQ(keyframeBytes(holder), controllers + 2 * treeNodeBytes<TextKeys>() + treeNodeBytes<TextGroups>())
                << "a second key of one group";
            holder.mTextKeys.emplace(2.f, sLongText);
            ASSERT_GE(holder.mTextKeys.rbegin()->second.capacity(), 51u);
            EXPECT_EQ(keyframeBytes(holder),
                controllers + 3 * treeNodeBytes<TextKeys>() + 2 * treeNodeBytes<TextGroups>()
                    + holder.mTextKeys.rbegin()->second.capacity() + 1);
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
