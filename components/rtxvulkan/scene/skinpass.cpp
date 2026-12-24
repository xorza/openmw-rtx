#include "skinpass.hpp"

#include <cassert>
#include <variant>
#include <vector>

#include <volk.h>

#include <components/rtx/common/index.hpp>
#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/scene/deformertable.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/shaders/skinning.h>
#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/blockedbuffer.hpp>
#include <components/rtxvulkan/device/queue/blockrun.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>

#include "skintables.hpp"

namespace Rtx
{
    namespace
    {
        /// Whether a mesh has a pose to compute. A slot owed from before it went, or one taken over
        /// by a mesh that stands, has nothing: its run in the poses holds what the arrival wrote.
        bool posable(const MeshRange& mesh)
        {
            return mesh.mDeformed.has_value() && !mesh.mVertices.empty();
        }

        /// Orders the dispatches just recorded against everything that reads what they wrote: the
        /// refit, which reads the positions as build input, and the trace, which reads the normals.
        /// **And against the next pose's writes**, which write the same normals and tangents again:
        /// a scene built from nothing poses every copy, a record a copy, back to back.
        void posed(VkCommandBuffer commands)
        {
            handOver(commands, Use::sBufferComputeWrite,
                BufferUse{ VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR
                        | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR,
                    VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_READ_BIT
                        | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT });
        }
    }

    SkinPass::SkinPass(const Device& device)
        : mSkinLayout(computeLayout<Shaders::SkinConstants>(device, {}))
        , mSkin(device, { .mLayout = mSkinLayout, .mModule = "skin.comp.spv", .mName = "skin" })
        , mMorphLayout(computeLayout<Shaders::MorphConstants>(device, {}))
        , mMorph(device, { .mLayout = mMorphLayout, .mModule = "morph.comp.spv", .mName = "morph" })
    {
    }

    void SkinPass::pose(VkCommandBuffer commands, const Skinning& what, const MeshIndex index, const BlockRun& into,
        const BlockRun& normalsInto, const BlockRun& tangentsInto, const Pipeline*& bound) const
    {
        const SceneDesc& scene = what.mScene;
        SkinTables& tables = what.mTables;

        const MeshRange& mesh = scene.meshes().getRows()[index];
        assert(posable(mesh) && "a pose of a mesh with nothing to pose");

        const DeformedBy& deformed = *mesh.mDeformed;

        const VkDeviceAddress posed = into.addressOf(deformed.mBindOffset);
        const VkDeviceAddress shaded = normalsInto.addressOf(deformed.mBindOffset);
        const VkDeviceAddress turned = tangentsInto.addressOf(deformed.mBindOffset);

        // The pose, whichever kind: the bones as rows or the weights four to a word, as
        // `Rtx::PoseWord` lays them, at the one address either kernel reads from nought.
        const VkDeviceAddress pose = tables.getPose(deformed, what.mSlot);

        const Deformer& deformer = scene.deformers().getRows()[deformed.mDeformer];
        if (const Rig* const rig = std::get_if<Rig>(&deformer.mBy))
        {
            const Shaders::SkinConstants push{
                .mBindPositions = tables.getBindPositions(deformed),
                .mBindNormals = tables.getBindNormals(deformed),
                .mBindTangents = tables.getBindTangents(deformed),
                .mRuns = tables.getRuns(*rig),
                .mInfluences = tables.getInfluences(*rig),
                .mBones = pose,
                .mPositions = posed,
                .mNormals = shaded,
                .mTangents = turned,
                .mCount = mesh.mVertices.mCount,
            };

            if (bound != &mSkin)
            {
                bind(commands, mSkin);
                pushCensus(commands, mSkin);
                bound = &mSkin;
            }

            mSkin.push(commands, push);
        }
        else
        {
            const auto& morph = std::get<Morph>(deformer.mBy);
            const Shaders::MorphConstants push{
                .mBase = tables.getBindPositions(deformed),
                .mOffsets = tables.getMorphOffsets(morph),
                .mWeights = pose,
                .mPositions = posed,
                .mCount = mesh.mVertices.mCount,
                .mTargets = morph.mTargets,
            };

            if (bound != &mMorph)
            {
                bind(commands, mMorph);
                pushCensus(commands, mMorph);
                bound = &mMorph;
            }

            mMorph.push(commands, push);
        }

        vkCmdDispatch(commands, groupsFor(mesh.mVertices.mCount, Shaders::SKIN_WORKGROUP), 1, 1);
    }

    bool SkinPass::record(VkCommandBuffer commands, const Skinning& what, Uploads& uploads) const
    {
        // Owed to every copy, and paid to this one: a mesh that moved last frame and stands still
        // now is still owed here, or this copy would carry a pose two frames old.
        what.mPoses.write(what.mScene.meshes().getDeformed());

        // Every pose is written before one order, and the dispatches after it: staged into the batch
        // the dispatches record into, as a scene built from nothing poses, since a write and a
        // dispatch apiece would be a barrier a body.
        std::vector<MeshIndex>& posing = what.mTables.getPosing();
        posing.clear();
        what.mPoses.sync(what.mSlot, [&](const MeshIndex index, BlockedBuffer&) {
            if (posable(what.mScene.meshes().getRows()[index]))
                posing.push_back(index);
        });
        if (posing.empty())
            return false;

        what.mTables.writePoses(what.mScene, what.mSlot, posing, uploads);
        uploads.order();

        const GpuZone timed(what.mTimer, commands, FrameZone::Skin);

        // One pipeline bound at a time, and a bind only where the kind changes: a crowd is one
        // kind for most of its length.
        const Pipeline* bound = nullptr;
        const BlockRun& into = what.mPoses.at(what.mSlot).getRun();
        for (const MeshIndex index : posing)
            pose(commands, what, index, into, what.mNormals, what.mTangents, bound);

        posed(commands);
        return true;
    }

    bool SkinPass::recordArrived(
        VkCommandBuffer commands, const Skinning& what, const std::span<const MeshIndex> arrived) const
    {
        const Pipeline* bound = nullptr;
        bool recorded = false;

        for (std::uint32_t copy = 0; copy < what.mPoses.count(); ++copy)
        {
            // Every copy's dispatch writes the one copy of the normals and tangents, the same values
            // each time: a write after a write, which the copy before is ordered ahead of.
            if (recorded)
                handOver(commands, Use::sBufferComputeWrite, Use::sBufferComputeWrite);

            const BlockRun& into = what.mPoses.at(FrameSlot{ copy }).getRun();
            for (const MeshIndex index : arrived)
            {
                if (!posable(what.mScene.meshes().getRows()[index]))
                    continue;

                pose(commands, what, index, into, what.mNormals, what.mTangents, bound);
                recorded = true;
            }
        }

        if (!recorded)
            return false;

        posed(commands);
        return true;
    }
}
