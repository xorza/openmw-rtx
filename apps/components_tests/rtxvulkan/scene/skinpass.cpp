#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include <gtest/gtest.h>

#include <osg/BoundingBox>
#include <osg/Matrixf>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/sceneholds.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/heldsubmit.hpp>
#include <apps/components_tests/rtxvulkan/support/device/hostwritten.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/rowspan.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/scene/deformertable.hpp>
#include <components/rtx/scene/instancerecord.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sceneroom.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/skinning.h>
#include <components/rtx/shaders/tangent.h>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/blockrun.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/device/queue/slottable.hpp>
#include <components/rtxvulkan/scene/skinpass.hpp>
#include <components/rtxvulkan/scene/skintables.hpp>

namespace Rtx
{
    namespace
    {
        /// The element at `vertex` of a block copied back whole.
        template <class T>
        T readAt(const Buffer& copied, std::uint32_t vertex)
        {
            T value;
            std::memcpy(&value, static_cast<const std::byte*>(copied.map()) + vertex * sizeof(T), sizeof(T));
            return value;
        }

        struct RtxSkinPassTest : Testing::DeviceTest
        {
        };

        /// What the two kernels write, read back and compared against arithmetic done by hand.
        ///
        /// **Five meshes in one scene, because the offsets are half of what is being tested.** A mesh posed into a
        /// neighbour's run would look right on its own and wrong beside it, so every vertex of every posed run is
        /// asserted, and the static quad stands between two of them: it holds a run among the normals and none among
        /// the poses. Every expected value is exact in float: translations, a quarter-and-three-quarters blend, a
        /// rotation of nought-and-one entries, and a half of a unit offset. The tangents are exact as well, because a
        /// quarter turn moves a packed tangent from one octahedron step to another and the host's packing of it is the
        /// device's to the bit.
        TEST_F(RtxSkinPassTest, theKernelsPoseEachMeshIntoItsOwnRunAndLeaveTheRestAlone)
        {
            SceneIdentities identities;
            Device& device = getDevice();
            CommandPool& pool = getPool();

            SceneDesc scene(identities);

            // One bone over the whole quad, every weight one.
            const std::array oneRuns{ Shaders::runWord(0, 1), Shaders::runWord(0, 1), Shaders::runWord(0, 1),
                Shaders::runWord(0, 1) };
            const std::array oneInfluence{ Shaders::GpuInfluence{ .mBone = 0, .mWeight = 1.0f } };
            const RigSpec oneBone{ .mRuns = oneRuns, .mInfluences = oneInfluence, .mBones = 1 };

            // Two bones, and the third vertex a blend of them: a quarter of the first and three
            // quarters of the second.
            const std::array twoRuns{ Shaders::runWord(0, 1), Shaders::runWord(0, 1), Shaders::runWord(1, 2),
                Shaders::runWord(0, 1) };
            const std::array twoInfluences{
                Shaders::GpuInfluence{ .mBone = 0, .mWeight = 1.0f },
                Shaders::GpuInfluence{ .mBone = 0, .mWeight = 0.25f },
                Shaders::GpuInfluence{ .mBone = 1, .mWeight = 0.75f },
            };
            const RigSpec twoBones{ .mRuns = twoRuns, .mInfluences = twoInfluences, .mBones = 2 };

            // Two targets over the quad: the base's zeroes and a unit lift.
            std::array<osg::Vec3f, 8> offsets{};
            for (std::size_t at = 4; at < 8; ++at)
                offsets[at] = osg::Vec3f(0.0f, 0.0f, 1.0f);
            const MorphSpec lift{ .mOffsets = offsets, .mTargets = 2 };

            const std::array sideways{
                osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 0.0f, 0.0f),
            };
            const std::array upward{
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
            };

            // Along x either way round, one off every axis and below the octahedron's equator, and
            // none: what the generator leaves where a triangle's texture coordinates are degenerate.
            const std::array alongX{
                osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f),
                osg::Vec4f(1.0f, 0.0f, 0.0f, -1.0f),
                osg::Vec4f(1.0f, 2.0f, -4.0f, -1.0f),
                osg::Vec4f(),
            };

            // Each rig with the first mesh on it, and the second mesh on the one-bone rig by its
            // index: the slots come out as they would have with the rigs made first.
            const DeformedMesh onOneBone = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mNormals = upward, .mIndices = Testing::sQuadIndices },
                {}, oneBone);
            const MeshIndex raised = onOneBone.mMesh;
            Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mNormals = upward, .mIndices = Testing::sQuadIndices });
            const DeformedMesh onTwoBones = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mNormals = upward, .mIndices = Testing::sQuadIndices },
                {}, twoBones);
            const MeshIndex blended = onTwoBones.mMesh;

            // Held as a walk's identity holds it, so letting go of it below is what frees it.
            Testing::SceneHolds holds(scene);
            holds.mesh(blended);
            const MeshIndex turned = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad,
                    .mNormals = sideways,
                    .mTangents = alongX,
                    .mIndices = Testing::sQuadIndices },
                {}, onOneBone.mDeformer);
            const MeshIndex lifted = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mNormals = upward, .mIndices = Testing::sQuadIndices },
                {}, lift)
                                         .mMesh;

            const osg::BoundingBoxf anywhere(osg::Vec3f(), osg::Vec3f(1.0f, 1.0f, 1.0f));

            const std::array atFive{ Testing::boneUp(5.0f) };
            Testing::poseRig(scene, raised, atFive, anywhere);

            const std::array fourAndEight{ Testing::boneUp(4.0f), Testing::boneUp(8.0f) };
            Testing::poseRig(scene, blended, fourAndEight, anywhere);

            // A quarter turn about z, in OpenSceneGraph's row-vector convention: `(x, y)` goes to
            // `(-y, x)`, and so does a normal along x.
            const std::array quarterTurn{ toGpuBone(osg::Matrixf(
                0.0f, 1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f)) };
            Testing::poseRig(scene, turned, quarterTurn, anywhere);

            const std::array halfway{ 1.0f, 0.5f };
            Testing::poseMorph(scene, lifted, halfway, anywhere);

            ASSERT_EQ(scene.meshes().getDeformed().size(), 4u);

            // The pass's destination, owned here so it can be copied back: the renderer's own blocks are build input
            // and never a transfer source.
            //
            // **One length, because the pass writes one space**, the bind offsets: the poses, normals and tangents
            // hold the four deforming quads and not the static one between them, whose normals are the scene's one
            // copy and never posed.
            const std::uint32_t vertices = scene.meshes().getVertexRuns().getEnd();
            const std::uint32_t posedVertices = scene.deformers().getBindVertexCount();
            EXPECT_EQ(vertices, 20u) << "five quads of four vertices";
            EXPECT_EQ(posedVertices, 16u) << "the static quad took a run among the posed vertices";

            constexpr VkBufferUsageFlags readable
                = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

            SlotBlocks<MeshIndex> poses(
                device.getMakers(), 2, Shaders::VERTEX_BLOCK, sizeof(osg::Vec3f), readable, "posed positions");
            BlockRun normals(
                device.getMakers(), Shaders::VERTEX_BLOCK, sizeof(std::uint32_t), readable, "posed normals");
            BlockRun tangents(
                device.getMakers(), Shaders::VERTEX_BLOCK, sizeof(std::uint32_t), readable, "posed tangents");
            // Its own scope, because the blocks are device memory: the fills have to reach the
            // queue before the dispatch below reads what they left.
            {
                Batch setup(pool);
                poses.reserve(setup, posedVertices);
                normals.reserve(setup, posedVertices);
                tangents.reserve(setup, posedVertices);
                setup.flush();
            }
            for (std::uint32_t slot = 0; slot < 2; ++slot)
                poses.settle(FrameSlot{ slot });

            Batch tableSetup(pool);
            std::vector<MeshIndex> everyMesh;
            SkinTables tables(
                device, tableSetup, scene, everyRowInto(scene.meshes().getRows().size(), everyMesh), 2, SceneRoom{});
            tableSetup.flush();
            const SkinPass pass(device);

            const VkDeviceSize poseBytes = VkDeviceSize{ posedVertices } * sizeof(osg::Vec3f);
            const VkDeviceSize normalBytes = VkDeviceSize{ posedVertices } * sizeof(std::uint32_t);
            const Buffer readPositions
                = Buffer::readBack(device.getMakers(), poseBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
            const Buffer readNormals
                = Buffer::readBack(device.getMakers(), normalBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
            const VkDeviceSize tangentBytes = VkDeviceSize{ posedVertices } * sizeof(std::uint32_t);
            const Buffer readTangents
                = Buffer::readBack(device.getMakers(), tangentBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");

            /// Poses what `slot` owes and copies its whole first block back.
            const auto poseAndRead = [&](FrameSlot slot) {
                bool recorded = false;
                Testing::submitAndWaitWriting(pool, [&](VkCommandBuffer commands, Uploads& uploads) {
                    recorded = pass.record(commands,
                        Skinning{ .mScene = scene,
                            .mSlot = slot,
                            .mTables = tables,
                            .mPoses = poses,
                            .mNormals = normals,
                            .mTangents = tangents },
                        uploads);

                    handOver(commands, Use::sBufferComputeWrite,
                        BufferUse{ VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT });

                    poses.at(slot).getRun().getBlock(0).copyTo(commands, readPositions, poseBytes);
                    normals.getBlock(0).copyTo(commands, readNormals, normalBytes);
                    tangents.getBlock(0).copyTo(commands, readTangents, tangentBytes);
                });

                return recorded;
            };

            EXPECT_TRUE(poseAndRead(FrameSlot{ 0 })) << "four meshes owed and nothing recorded";

            const auto positionOf = [&](MeshIndex mesh, std::uint32_t vertex) {
                return readAt<osg::Vec3f>(
                    readPositions, scene.meshes().getRows()[mesh].mDeformed.value().mBindOffset + vertex);
            };
            const auto normalOf = [&](MeshIndex mesh, std::uint32_t vertex) {
                return Shaders::unpackNormal(readAt<std::uint32_t>(
                    readNormals, scene.meshes().getRows()[mesh].mDeformed.value().mBindOffset + vertex));
            };
            const auto tangentOf = [&](MeshIndex mesh, std::uint32_t vertex) {
                return readAt<std::uint32_t>(
                    readTangents, scene.meshes().getRows()[mesh].mDeformed.value().mBindOffset + vertex);
            };

            // One bone at five: every corner five up, and an upward normal left as it was.
            for (std::uint32_t vertex = 0; vertex < 4; ++vertex)
            {
                EXPECT_EQ(positionOf(raised, vertex), Testing::sUnitQuad[vertex] + osg::Vec3f(0.0f, 0.0f, 5.0f))
                    << vertex;
                EXPECT_EQ(normalOf(raised, vertex), osg::Vec3f(0.0f, 0.0f, 1.0f)) << vertex;
            }

            // The blend: 0.25 · 4 + 0.75 · 8 = 1 + 6 = 7 on the third corner, and four on the rest.
            EXPECT_EQ(positionOf(blended, 2), osg::Vec3f(1.0f, 1.0f, 7.0f));
            EXPECT_EQ(positionOf(blended, 0), osg::Vec3f(0.0f, 0.0f, 4.0f));
            EXPECT_EQ(positionOf(blended, 1), osg::Vec3f(1.0f, 0.0f, 4.0f));
            EXPECT_EQ(positionOf(blended, 3), osg::Vec3f(0.0f, 1.0f, 4.0f));
            EXPECT_EQ(normalOf(blended, 2), osg::Vec3f(0.0f, 0.0f, 1.0f))
                << "a blend of two translations turns nothing";

            // The quarter turn: `(1, 0)` to `(0, 1)`, `(1, 1)` to `(-1, 1)`, and the normal along x
            // to along y — the linear part alone, and no inverse transpose.
            EXPECT_EQ(positionOf(turned, 0), osg::Vec3f(0.0f, 0.0f, 0.0f));
            EXPECT_EQ(positionOf(turned, 1), osg::Vec3f(0.0f, 1.0f, 0.0f));
            EXPECT_EQ(positionOf(turned, 2), osg::Vec3f(-1.0f, 1.0f, 0.0f));
            EXPECT_EQ(positionOf(turned, 3), osg::Vec3f(-1.0f, 0.0f, 0.0f));
            EXPECT_EQ(normalOf(turned, 0), osg::Vec3f(0.0f, 1.0f, 0.0f));

            // The tangent along x to along y as well, its handedness kept. Along y is the square's
            // `(0, 1)`: steps `0 + 16383 = 0x3FFF` and `16383 + 16383 = 32766 = 0x7FFE`, the second
            // fifteen bits up, which is `0x3FFF0000`, and the present bit over them.
            EXPECT_EQ(tangentOf(turned, 0), 0xBFFF3FFFu);
            EXPECT_EQ(tangentOf(turned, 1), 0xFFFF3FFFu) << "the handedness was lost";

            // Off the axes, below the equator: the device's word is the host's for the same turn of
            // the same stored tangent, `(x, y, z)` to `(-y, x, z)`.
            const osg::Vec4f& along = alongX[2];
            const osg::Vec4f stored = Shaders::unpackTangent(
                Shaders::packTangent(osg::Vec3f(along.x(), along.y(), along.z()), along.w() < 0.0f));
            EXPECT_EQ(tangentOf(turned, 2),
                Shaders::packTangent(osg::Vec3f(-stored.y(), stored.x(), stored.z()), stored.w() < 0.0f));
            EXPECT_EQ(tangentOf(turned, 3), 0u) << "no tangent posed into one";

            // The morph: half of a unit lift on every corner, and a normal a morph never touches
            // still holding whatever the block held — nothing, because the pass wrote no normal.
            for (std::uint32_t vertex = 0; vertex < 4; ++vertex)
                EXPECT_EQ(positionOf(lifted, vertex), Testing::sUnitQuad[vertex] + osg::Vec3f(0.0f, 0.0f, 0.5f))
                    << vertex;
            EXPECT_EQ(normalOf(lifted, 0), osg::Vec3f()) << "a morph moved a normal";
            EXPECT_EQ(tangentOf(lifted, 0), 0u) << "a morph moved a tangent";

            // **And the quad between them has no run here at all**, which the bind count above says,
            // so a kernel that wrote past its mesh lands in a neighbour's, each asserted exactly.
            for (std::uint32_t vertex = 0; vertex < 4; ++vertex)
                EXPECT_EQ(tangentOf(raised, vertex), 0u) << "a mesh with no tangents was posed some at " << vertex;

            // **The account: what one copy was paid the other still owes.** A frame that poses
            // nothing new still has to bring the second copy level, and a copy that is level
            // records nothing.
            scene.clearPlacement();
            EXPECT_TRUE(poseAndRead(FrameSlot{ 1 })) << "the second copy owed four poses and nothing was recorded";
            EXPECT_EQ(positionOf(raised, 2), osg::Vec3f(1.0f, 1.0f, 5.0f)) << "the pose reached the second copy";
            EXPECT_EQ(positionOf(blended, 2), osg::Vec3f(1.0f, 1.0f, 7.0f));

            EXPECT_FALSE(poseAndRead(FrameSlot{ 0 })) << "a copy that owed nothing recorded a dispatch";

            // **A run handed out again reaches the copy through the batch.** `blended` goes and a mesh on a new
            // two-bone rig takes every run it held: the slot, the bind run, the rows and the rig's runs and
            // influences, each asserted because the reuse is what is tested. Its bind is the quad shifted along x, its
            // rig blends the third corner half and half, and its bones stand at one and three: 0.5 · 1 + 0.5 · 3 = 2
            // there and 1 elsewhere, so a stale bind, row or influence would each show as a different number.
            const MeshRange went = scene.meshes().getRows()[blended];
            const Deformer wentRig = scene.deformers().getRows()[onTwoBones.mDeformer];
            scene.clearArrivals();
            holds.dropMesh(blended);
            ASSERT_FALSE(scene.meshes().isLive(blended));

            const std::array halfAndHalf{
                Shaders::GpuInfluence{ .mBone = 0, .mWeight = 1.0f },
                Shaders::GpuInfluence{ .mBone = 0, .mWeight = 0.5f },
                Shaders::GpuInfluence{ .mBone = 1, .mWeight = 0.5f },
            };
            std::array<osg::Vec3f, 4> shifted = Testing::sUnitQuad;
            for (osg::Vec3f& corner : shifted)
                corner += osg::Vec3f(1.0f, 0.0f, 0.0f);
            const DeformedMesh moreArrived = Testing::addMesh(scene,
                MeshArrays{ .mPositions = shifted, .mNormals = upward, .mIndices = Testing::sQuadIndices }, {},
                RigSpec{ .mRuns = twoRuns, .mInfluences = halfAndHalf, .mBones = 2 });
            const DeformerIndex twoMore = moreArrived.mDeformer;
            const MeshIndex arrived = moreArrived.mMesh;
            const MeshRange& taken = scene.meshes().getRows()[arrived];
            ASSERT_EQ(arrived, blended) << "the slot was not handed out again";
            ASSERT_EQ(taken.mDeformed.value().mBindOffset, went.mDeformed.value().mBindOffset)
                << "the bind run was not handed out again";
            ASSERT_EQ(taken.mDeformed.value().mPoseOffset, went.mDeformed.value().mPoseOffset)
                << "the rows were not handed out again";
            ASSERT_EQ(scene.deformers().getRows()[twoMore], wentRig) << "the run words and the influences were not";

            const std::array oneAndThree{ Testing::boneUp(1.0f), Testing::boneUp(3.0f) };
            Testing::poseRig(scene, arrived, oneAndThree, anywhere);

            {
                Batch arrival(pool);
                tables.extend(arrival, scene);
                EXPECT_TRUE(pass.recordArrived(arrival.getCommands(),
                    Skinning{ .mScene = scene,
                        .mSlot = FrameSlot{ 0 },
                        .mTables = tables,
                        .mPoses = poses,
                        .mNormals = normals,
                        .mTangents = tangents },
                    scene.meshes().getArrived()))
                    << "an arrival with nothing to pose";

                handOver(arrival.getCommands(), Use::sBufferComputeWrite,
                    BufferUse{ VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT });
                poses.at(FrameSlot{ 0 }).getRun().getBlock(0).copyTo(arrival.getCommands(), readPositions, poseBytes);
                arrival.flush();
            }

            EXPECT_EQ(positionOf(arrived, 2), osg::Vec3f(2.0f, 1.0f, 2.0f));
            EXPECT_EQ(positionOf(arrived, 0), osg::Vec3f(1.0f, 0.0f, 1.0f));
            EXPECT_EQ(positionOf(arrived, 1), osg::Vec3f(2.0f, 0.0f, 1.0f));
            EXPECT_EQ(positionOf(arrived, 3), osg::Vec3f(1.0f, 1.0f, 1.0f));
            EXPECT_EQ(positionOf(raised, 2), osg::Vec3f(1.0f, 1.0f, 5.0f)) << "an arrival touched a neighbour";
        }

        /// A placement into the first copy waits for the arrival that posed it there, and for nothing longer.
        ///
        /// **The skin's transform is applied once, to the blend, as `RigGeometry::cull` applies it**, and a vertex no
        /// bone moves keeps its bind pose. The transform is ten along x, and the bones stand at four up and nowhere,
        /// the second the rows of nought a bone the skeleton lacks is:
        /// - corner 0, all of the first bone: `(0, 0, 0) + (0, 0, 4)`, then ten along, `(10, 0, 4)`;
        /// - corner 1, half of each: `0.5 · ((1, 0, 0) + (0, 0, 4)) = (0.5, 0, 2)` and ten along, `(10.5, 0, 2)`, its
        ///   normal halved, where the transform composed into each bone scaled the ten by the half the weights come
        ///   to, `(5.5, 0, 2)`;
        /// - corner 2, in no group: its bind pose `(1, 1, 0)`, untouched by the transform.
        TEST_F(RtxSkinPassTest, theSkinTransformIsAppliedOnceToTheBlendAsCullAppliesIt)
        {
            SceneIdentities identities;
            Device& device = getDevice();
            CommandPool& pool = getPool();

            SceneDesc scene(identities);
            const std::array runs{ Shaders::runWord(0, 1), Shaders::runWord(1, 2), Shaders::runWord(0, 0),
                Shaders::runWord(0, 1) };
            const std::array influences{
                Shaders::GpuInfluence{ .mBone = 0, .mWeight = 1.0f },
                Shaders::GpuInfluence{ .mBone = 0, .mWeight = 0.5f },
                Shaders::GpuInfluence{ .mBone = 1, .mWeight = 0.5f },
            };
            const std::array upward{
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
            };
            const MeshIndex mesh = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mNormals = upward, .mIndices = Testing::sQuadIndices },
                {}, RigSpec{ .mRuns = runs, .mInfluences = influences, .mBones = 2 })
                                       .mMesh;

            const std::array bones{ Testing::boneUp(4.0f), Shaders::GpuBone{} };
            Testing::poseRig(scene, mesh, bones, osg::BoundingBoxf(osg::Vec3f(), osg::Vec3f(11.0f, 1.0f, 4.0f)),
                toGpuBone(osg::Matrixf::translate(10.0f, 0.0f, 0.0f)));

            const std::uint32_t posedVertices = scene.deformers().getBindVertexCount();
            constexpr VkBufferUsageFlags readable
                = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            SlotBlocks<MeshIndex> poses(
                device.getMakers(), 1, Shaders::VERTEX_BLOCK, sizeof(osg::Vec3f), readable, "posed positions");
            BlockRun normals(
                device.getMakers(), Shaders::VERTEX_BLOCK, sizeof(std::uint32_t), readable, "posed normals");
            BlockRun tangents(
                device.getMakers(), Shaders::VERTEX_BLOCK, sizeof(std::uint32_t), readable, "posed tangents");
            {
                Batch setup(pool);
                poses.reserve(setup, posedVertices);
                normals.reserve(setup, posedVertices);
                tangents.reserve(setup, posedVertices);
                setup.flush();
            }
            poses.settle(FrameSlot{ 0 });

            Batch tableSetup(pool);
            std::vector<MeshIndex> everyMesh;
            SkinTables tables(
                device, tableSetup, scene, everyRowInto(scene.meshes().getRows().size(), everyMesh), 1, SceneRoom{});
            tableSetup.flush();
            const SkinPass pass(device);

            const VkDeviceSize bytes = VkDeviceSize{ posedVertices } * sizeof(osg::Vec3f);
            const VkDeviceSize normalBytes = VkDeviceSize{ posedVertices } * sizeof(std::uint32_t);
            const Buffer readPositions
                = Buffer::readBack(device.getMakers(), bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
            const Buffer readNormals
                = Buffer::readBack(device.getMakers(), normalBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
            Testing::submitAndWaitWriting(pool, [&](VkCommandBuffer commands, Uploads& uploads) {
                ASSERT_TRUE(pass.record(commands,
                    Skinning{ .mScene = scene,
                        .mSlot = FrameSlot{ 0 },
                        .mTables = tables,
                        .mPoses = poses,
                        .mNormals = normals,
                        .mTangents = tangents },
                    uploads));
                handOver(commands, Use::sBufferComputeWrite,
                    BufferUse{ VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT });
                poses.at(FrameSlot{ 0 }).getRun().getBlock(0).copyTo(commands, readPositions, bytes);
                normals.getBlock(0).copyTo(commands, readNormals, normalBytes);
            });

            const std::uint32_t bind = scene.meshes().getRows()[mesh].mDeformed.value().mBindOffset;
            EXPECT_EQ(readAt<osg::Vec3f>(readPositions, bind + 0), osg::Vec3f(10.0f, 0.0f, 4.0f));
            EXPECT_EQ(readAt<osg::Vec3f>(readPositions, bind + 1), osg::Vec3f(10.5f, 0.0f, 2.0f))
                << "the transform's translation was scaled by the weights";
            // Halved by the blend's scale, and packed as a direction: the length is not kept.
            EXPECT_EQ(
                Shaders::unpackNormal(readAt<std::uint32_t>(readNormals, bind + 1)), osg::Vec3f(0.0f, 0.0f, 1.0f));
            EXPECT_EQ(readAt<osg::Vec3f>(readPositions, bind + 2), osg::Vec3f(1.0f, 1.0f, 0.0f))
                << "a vertex no bone moves left its bind pose";
            EXPECT_EQ(
                Shaders::unpackNormal(readAt<std::uint32_t>(readNormals, bind + 2)), osg::Vec3f(0.0f, 0.0f, 1.0f));
        }

        /// **The reader the frame ring does not count.** An arrival stages its rows into the first copy and dispatches
        /// over them from a batch that rides whatever submit comes next, and no trace stamps that read. The next
        /// placement into that copy waited for the frame that last traced it, submitted ahead of the arrival, and then
        /// wrote the rows from the host under a dispatch still reading them (the assert in `Buffer::writable`).
        /// `SkinTables::finishReads` is the wait, measured off the tables' own stamp rather than the ring's.
        ///
        /// **A held submit, opened while this thread waits.** The wait cannot return before the hold opens, so it
        /// lasts at least the hold's length; without it the placement would run at once, into rows a submit still
        /// reads.
        TEST_F(RtxSkinPassTest, aPlacementWaitsForTheArrivalThatPosedTheFirstCopy)
        {
            SceneIdentities identities;
            Device& device = getDevice();
            CommandPool& pool = getPool();

            SceneDesc scene(identities);

            const std::array oneRuns{ Shaders::runWord(0, 1), Shaders::runWord(0, 1), Shaders::runWord(0, 1),
                Shaders::runWord(0, 1) };
            const std::array oneInfluence{ Shaders::GpuInfluence{ .mBone = 0, .mWeight = 1.0f } };
            const RigSpec oneBone{ .mRuns = oneRuns, .mInfluences = oneInfluence, .mBones = 1 };

            const std::array upward{
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
            };
            const osg::BoundingBoxf anywhere(osg::Vec3f(), osg::Vec3f(1.0f, 1.0f, 1.0f));

            const DeformedMesh body = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mNormals = upward, .mIndices = Testing::sQuadIndices },
                {}, oneBone);
            const MeshIndex first = body.mMesh;
            const std::array atFive{ Testing::boneUp(5.0f) };
            Testing::poseRig(scene, first, atFive, anywhere);

            constexpr VkBufferUsageFlags readable
                = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

            SlotBlocks<MeshIndex> poses(
                device.getMakers(), 2, Shaders::VERTEX_BLOCK, sizeof(osg::Vec3f), readable, "posed positions");
            BlockRun normals(
                device.getMakers(), Shaders::VERTEX_BLOCK, sizeof(std::uint32_t), readable, "posed normals");
            BlockRun tangents(
                device.getMakers(), Shaders::VERTEX_BLOCK, sizeof(std::uint32_t), readable, "posed tangents");

            const SkinPass pass(device);

            // The load: the tables and the room for one quad, into every copy.
            Batch load(pool);
            poses.reserve(load, 4);
            normals.reserve(load, 4);
            tangents.reserve(load, 4);
            std::vector<MeshIndex> everyMesh;
            SkinTables tables(
                device, load, scene, everyRowInto(scene.meshes().getRows().size(), everyMesh), 2, SceneRoom{});
            load.flush();
            for (std::uint32_t slot = 0; slot < 2; ++slot)
                poses.settle(FrameSlot{ slot });

            // The arrival: a second quad on the same rig, its rows staged into the first copy and
            // posed there, in a batch deferred to the next submit — which is held. The tables were
            // made at no room, so the arrival grows the bind tables and stages only its own rows:
            // the first quad's bind pose is the one the growth copied.
            scene.clearArrivals();
            scene.clearPlacement();
            const MeshIndex second = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mNormals = upward, .mIndices = Testing::sQuadIndices },
                {}, body.mDeformer);
            const std::array atTwo{ Testing::boneUp(2.0f) };
            Testing::poseRig(scene, second, atTwo, anywhere);
            ASSERT_EQ(scene.meshes().getArrived().size(), 1u);

            {
                Batch arrival(pool);
                poses.reserve(arrival, 8);
                normals.reserve(arrival, 8);
                tangents.reserve(arrival, 8);
                tables.extend(arrival, scene);
                EXPECT_TRUE(pass.recordArrived(arrival.getCommands(),
                    Skinning{ .mScene = scene,
                        .mSlot = FrameSlot{ 0 },
                        .mTables = tables,
                        .mPoses = poses,
                        .mNormals = normals,
                        .mTangents = tangents },
                    scene.meshes().getArrived()));
                arrival.defer();
            }

            Testing::HeldSubmit hold(device);
            const LentCommands carrier = pool.lend(1);
            hold.submit(pool.begin(carrier[0]));

            // Asked before the hold starts its clock, so the bound below is exact: the hold opens
            // no sooner than `held` after this, and the wait cannot return before it opens.
            constexpr std::chrono::milliseconds held{ 20 };
            const auto asked = std::chrono::steady_clock::now();
            hold.releaseAfter(held);

            tables.finishReads(getPool(), FrameSlot{ 0 });
            EXPECT_GE(std::chrono::steady_clock::now() - asked, held)
                << "the placement did not wait for the arrival's submit";

            // The placement into the first copy, which writes the rows of every mesh it owes —
            // both quads, moved since the load — and reads the whole block back. A wait that
            // returned early records this over a submit the hold still keeps on the queue, which
            // is the write the assert fires on.
            const std::array atOne{ Testing::boneUp(1.0f) };
            Testing::poseRig(scene, first, atOne, anywhere);
            const std::array atThree{ Testing::boneUp(3.0f) };
            Testing::poseRig(scene, second, atThree, anywhere);

            const VkDeviceSize poseBytes = 8 * sizeof(osg::Vec3f);
            const Buffer read
                = Buffer::readBack(device.getMakers(), poseBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
            Testing::submitAndWaitWriting(pool, [&](VkCommandBuffer commands, Uploads& uploads) {
                EXPECT_TRUE(pass.record(commands,
                    Skinning{ .mScene = scene,
                        .mSlot = FrameSlot{ 0 },
                        .mTables = tables,
                        .mPoses = poses,
                        .mNormals = normals,
                        .mTangents = tangents },
                    uploads));

                handOver(commands, Use::sBufferComputeWrite,
                    BufferUse{ VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT });
                poses.at(FrameSlot{ 0 }).getRun().getBlock(0).copyTo(commands, read, poseBytes);
            });

            const auto positionOf = [&](MeshIndex mesh, std::uint32_t vertex) {
                return readAt<osg::Vec3f>(read, scene.meshes().getRows()[mesh].mDeformed.value().mBindOffset + vertex);
            };
            for (std::uint32_t vertex = 0; vertex < 4; ++vertex)
            {
                EXPECT_EQ(positionOf(first, vertex), Testing::sUnitQuad[vertex] + osg::Vec3f(0.0f, 0.0f, 1.0f))
                    << vertex;
                EXPECT_EQ(positionOf(second, vertex), Testing::sUnitQuad[vertex] + osg::Vec3f(0.0f, 0.0f, 3.0f))
                    << vertex;
            }
        }
    }
}
