#include "skintables.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <span>
#include <type_traits>
#include <variant>
#include <vector>

#include <osg/Vec3f>

#include <components/rtx/containers/rowspan.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/scene/deformertable.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/shaders/skinning.h>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/bufferusage.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>

namespace Rtx
{
    SkinTables::SkinTables(const Device& device, Batch& batch, const SceneDesc& scene,
        const std::span<const MeshIndex> everyMesh, const std::uint32_t slots, const SceneRoom& room)
        : mBindPositions(device.getMakers(), BufferKind::DeviceLocal, sTableKeptUsage, "bind positions")
        , mBindNormals(device.getMakers(), BufferKind::DeviceLocal, sTableKeptUsage, "bind normals")
        , mBindTangents(device.getMakers(), BufferKind::DeviceLocal, sTableKeptUsage, "bind tangents")
        , mRuns(device.getMakers(), BufferKind::DeviceLocal, sTableKeptUsage, "rig runs")
        , mInfluences(device.getMakers(), BufferKind::DeviceLocal, sTableKeptUsage, "rig influences")
        , mMorphOffsets(device.getMakers(), BufferKind::DeviceLocal, sTableKeptUsage, "morph offsets")
        , mPoses(slots, [&](FrameSlot) {
            return GrowableBuffer(device.getMakers(), BufferKind::HostWritten, sTableFilledUsage, "poses");
        })
    {
        // Every table exists from here, whether or not anything is written to it: a table made
        // empty is a byte, so a scene with no actor in it still has a buffer at every address a
        // dispatch could be handed. At the room or what the scene reaches, so nothing is copied.
        const SceneRoom reach = reachOf(scene.deformers());
        grow(batch,
            SceneRoom{ .mRigRuns = std::max(room.mRigRuns, reach.mRigRuns),
                .mInfluences = std::max(room.mInfluences, reach.mInfluences),
                .mOffsets = std::max(room.mOffsets, reach.mOffsets),
                .mPoseWords = std::max(room.mPoseWords, reach.mPoseWords),
                .mBindVertices = std::max(room.mBindVertices, reach.mBindVertices) });

        // Whole: the arrivals since the last clear are not every row a world made again holds.
        std::vector<DeformerIndex> everyDeformer;
        everyRowInto(scene.deformers().getRows().size(), everyDeformer);
        Uploads uploads(batch);
        write(uploads, scene, everyMesh, everyDeformer, scene.meshes().getArrived());
        uploads.order();
    }

    void SkinTables::extend(Batch& batch, const SceneDesc& scene)
    {
        grow(batch, reachOf(scene.deformers()));
        Uploads uploads(batch);
        write(uploads, scene, scene.meshes().getArrived(), scene.deformers().getArrived(), scene.meshes().getArrived());
        uploads.order();
    }

    SceneRoom SkinTables::reachOf(const DeformerTable& deformers)
    {
        return SceneRoom{ .mRigRuns = static_cast<std::uint32_t>(deformers.getRuns().size()),
            .mInfluences = static_cast<std::uint32_t>(deformers.getInfluences().size()),
            .mOffsets = static_cast<std::uint32_t>(deformers.getMorphOffsets().size()),
            .mPoseWords = static_cast<std::uint32_t>(deformers.getPoses().size()),
            .mBindVertices = deformers.getBindVertexCount() };
    }

    void SkinTables::grow(Batch& batch, const SceneRoom& reach)
    {
        const VkDeviceSize bindVertices = reach.mBindVertices;
        mBindPositions.ensureKeeping(batch, bindVertices * sizeof(osg::Vec3f));
        mBindNormals.ensureKeeping(batch, bindVertices * sizeof(std::uint32_t));
        mBindTangents.ensureKeeping(batch, bindVertices * sizeof(std::uint32_t));
        mRuns.ensureKeeping(batch, VkDeviceSize{ reach.mRigRuns } * sizeof(std::uint32_t));
        mInfluences.ensureKeeping(batch, VkDeviceSize{ reach.mInfluences } * sizeof(Shaders::GpuInfluence));
        mMorphOffsets.ensureKeeping(batch, VkDeviceSize{ reach.mOffsets } * sizeof(osg::Vec3f));

        // Every other pose of a copy reaches it in the placement that dispatches over it, so a pose
        // table is not kept across a growth.
        for (GrowableBuffer& poses : mPoses.live())
            poses.ensure(VkDeviceSize{ reach.mPoseWords } * sizeof(PoseWord));
    }

    void SkinTables::write(Uploads& uploads, const SceneDesc& scene, const std::span<const MeshIndex> meshes,
        const std::span<const DeformerIndex> deformers, const std::span<const MeshIndex> posed)
    {
        const auto ranges = scene.meshes().getRows();
        for (const MeshIndex index : meshes)
        {
            const MeshRange& mesh = ranges[index];
            if (!mesh.mDeformed.has_value() || mesh.mVertices.mCount == 0)
                continue;

            const VkDeviceSize bind = mesh.mDeformed->mBindOffset;
            const MeshGeometry geometry = scene.meshes().getArrival(index);
            uploads.write(mBindPositions.get(), bind * sizeof(osg::Vec3f), std::as_bytes(geometry.mPositions));
            uploads.write(mBindNormals.get(), bind * sizeof(std::uint32_t), std::as_bytes(geometry.mNormals));
            uploads.write(mBindTangents.get(), bind * sizeof(std::uint32_t), std::as_bytes(geometry.mTangents));
        }

        const DeformerTable& table = scene.deformers();
        const auto rows = table.getRows();
        for (const DeformerIndex index : deformers)
            std::visit(
                [&]<class By>(const By& by) {
                    if constexpr (std::is_same_v<By, Rig>)
                    {
                        uploads.write(mRuns.get(), VkDeviceSize{ by.mRuns.mOffset } * sizeof(std::uint32_t),
                            std::as_bytes(by.mRuns.in(table.getRuns())));
                        uploads.write(mInfluences.get(),
                            VkDeviceSize{ by.mInfluences.mOffset } * sizeof(Shaders::GpuInfluence),
                            std::as_bytes(by.mInfluences.in(table.getInfluences())));
                    }
                    else
                        uploads.write(mMorphOffsets.get(), VkDeviceSize{ by.mOffsets.mOffset } * sizeof(osg::Vec3f),
                            std::as_bytes(by.mOffsets.in(table.getMorphOffsets())));
                },
                rows[index].mBy);

        // The arrivals' poses into the first copy alone. Every other pose of a copy reaches it in the
        // placement that dispatches over it, and the other copies owe the arrivals theirs.
        for (const MeshIndex index : posed)
        {
            const MeshRange& mesh = ranges[index];
            if (!mesh.mDeformed.has_value())
                continue;

            uploads.write(mPoses.at(FrameSlot{}).get(), VkDeviceSize{ mesh.mDeformed->mPoseOffset } * sizeof(PoseWord),
                std::as_bytes(scene.deformers().getMeshPose(*mesh.mDeformed)));
        }
    }

    void SkinTables::finishReads(CommandPool& pool, const FrameSlot slot) const
    {
        pool.awaitRead(mPoses.at(slot).get().getReadStamp(), "an arrival's pose over the poses a placement writes");
    }

    void SkinTables::writePoses(
        const SceneDesc& scene, const FrameSlot slot, const std::span<const MeshIndex> meshes, Uploads& uploads)
    {
        const auto rows = scene.meshes().getRows();
        mPoseRuns.clear();
        for (const MeshIndex mesh : meshes)
        {
            const DeformedBy& deformed = rows[mesh].mDeformed.value();
            const VkDeviceSize at = VkDeviceSize{ deformed.mPoseOffset } * sizeof(PoseWord);
            mPoseRuns.push_back(
                CopyRun{ .mFrom = at, .mTo = at, .mSize = scene.deformers().getMeshPose(deformed).size_bytes() });
        }

        // In the order they stand, so neighbours meet: the meshes come in the order they are posed.
        std::ranges::sort(mPoseRuns, {}, &CopyRun::mFrom);
        mJoinedRuns.clear();
        for (const CopyRun& run : mPoseRuns)
        {
            assert((mJoinedRuns.empty() || run.mFrom >= mJoinedRuns.back().mFrom + mJoinedRuns.back().mSize)
                && "two meshes posed into one pose's words, or one mesh named twice");
            appendRun(mJoinedRuns, run);
        }

        uploads.writeRuns(mPoses.at(slot).get(), std::as_bytes(scene.deformers().getPoses()), mJoinedRuns);
    }

    VkDeviceAddress SkinTables::getPose(const DeformedBy& mesh, const FrameSlot slot) const
    {
        const VkDeviceAddress address
            = mPoses.at(slot).get().addressFor() + VkDeviceSize{ mesh.mPoseOffset } * sizeof(PoseWord);
        assert(
            address % Shaders::BONE_ALIGN == 0 && "a run of rows the kernel's reference claims more of than is true");
        return address;
    }

    VkDeviceAddress SkinTables::getBindPositions(const DeformedBy& mesh) const
    {
        return mBindPositions.get().addressFor() + VkDeviceSize{ mesh.mBindOffset } * sizeof(osg::Vec3f);
    }

    VkDeviceAddress SkinTables::getBindNormals(const DeformedBy& mesh) const
    {
        return mBindNormals.get().addressFor() + VkDeviceSize{ mesh.mBindOffset } * sizeof(std::uint32_t);
    }

    VkDeviceAddress SkinTables::getBindTangents(const DeformedBy& mesh) const
    {
        return mBindTangents.get().addressFor() + VkDeviceSize{ mesh.mBindOffset } * sizeof(std::uint32_t);
    }

    VkDeviceAddress SkinTables::getRuns(const Rig& rig) const
    {
        return mRuns.get().addressFor() + VkDeviceSize{ rig.mRuns.mOffset } * sizeof(std::uint32_t);
    }

    VkDeviceAddress SkinTables::getInfluences(const Rig& rig) const
    {
        return mInfluences.get().addressFor() + VkDeviceSize{ rig.mInfluences.mOffset } * sizeof(Shaders::GpuInfluence);
    }

    VkDeviceAddress SkinTables::getMorphOffsets(const Morph& morph) const
    {
        return mMorphOffsets.get().addressFor() + VkDeviceSize{ morph.mOffsets.mOffset } * sizeof(osg::Vec3f);
    }

    VkDeviceSize SkinTables::getBytes() const
    {
        VkDeviceSize total = mBindPositions.get().getSize() + mBindNormals.get().getSize()
            + mBindTangents.get().getSize() + mRuns.get().getSize() + mInfluences.get().getSize()
            + mMorphOffsets.get().getSize();
        for (const GrowableBuffer& poses : mPoses.live())
            total += poses.get().getSize();

        return total;
    }
}
