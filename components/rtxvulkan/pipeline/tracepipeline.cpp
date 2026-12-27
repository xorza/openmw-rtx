#include "tracepipeline.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>

#include <components/rtx/common/align.hpp>
#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/bringup/handles.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinereport.hpp>
#include <components/rtxvulkan/device/memory/memory.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>

#include "pipeline.hpp"
#include "shadercode.hpp"

namespace Rtx
{
    Owned<VkPipeline, vkDestroyPipeline> makeTracePipeline(
        const Device& device, const ShaderCode& code, const TracePipelineSpec& spec)
    {
        const PipelineLayout& layout = spec.mLayout;
        const std::string_view raygen = spec.mRaygen;
        const std::span<const std::uint32_t> specialization = spec.mSpecialization;

        PipelineCreation creation(device, spec.mName, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR);

        // Kept until the pipeline is made, because the stage's info points into it: the module names
        // its word of the census.
        const Specialization constants(device, raygen, specialization);
        const VkPipelineShaderStageCreateInfo stage{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = code.stage(
                raygen, VK_SHADER_STAGE_RAYGEN_BIT_KHR, layout.getSetTables(), layout.getPushRange(), specialization),
            .flags = 0,
            .stage = VK_SHADER_STAGE_RAYGEN_BIT_KHR,
            .module = VK_NULL_HANDLE,
            .pName = "main",
            .pSpecializationInfo = constants.getInfo(),
        };
        const VkRayTracingShaderGroupCreateInfoKHR group{
            .sType = VK_STRUCTURE_TYPE_RAY_TRACING_SHADER_GROUP_CREATE_INFO_KHR,
            .pNext = nullptr,
            .type = VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR,
            .generalShader = 0,
            .closestHitShader = VK_SHADER_UNUSED_KHR,
            .anyHitShader = VK_SHADER_UNUSED_KHR,
            .intersectionShader = VK_SHADER_UNUSED_KHR,
            .pShaderGroupCaptureReplayHandle = nullptr,
        };

        const VkRayTracingPipelineCreateInfoKHR pipeline{
            .sType = VK_STRUCTURE_TYPE_RAY_TRACING_PIPELINE_CREATE_INFO_KHR,
            .pNext = creation.chain(nullptr),
            // The statistics are asked for though NVIDIA reports none for a ray tracing pipeline
            // (`PipelineReport::report`): it costs the frame nothing and the report appears the day a
            // driver answers. No procedural geometry, so no AABB is ever traversed, which NVIDIA's
            // best-practice list asks to promise.
            .flags = device.getPipelineReport().getFlags() | VK_PIPELINE_CREATE_RAY_TRACING_SKIP_AABBS_BIT_KHR,
            .stageCount = 1,
            .pStages = &stage,
            .groupCount = 1,
            .pGroups = &group,
            // Nought: the stage calls no `traceRayEXT`, and a ray query is not recursion.
            .maxPipelineRayRecursionDepth = 0,
            .pLibraryInfo = nullptr,
            .pLibraryInterface = nullptr,
            .pDynamicState = nullptr,
            .layout = layout.getHandle(),
            .basePipelineHandle = VK_NULL_HANDLE,
            .basePipelineIndex = 0,
        };
        VkPipeline made = VK_NULL_HANDLE;
        checkVk(device,
            vkCreateRayTracingPipelinesKHR(
                device.getHandle(), VK_NULL_HANDLE, device.getPipelineCache(), 1, &pipeline, nullptr, &made),
            "vkCreateRayTracingPipelinesKHR");
        Owned<VkPipeline, vkDestroyPipeline> handle(device, made);

        creation.finish(handle.get());
        return handle;
    }

    ShaderBindingTable::ShaderBindingTable(const Device& device, const VkPipeline pipeline, const std::string_view name)
        : mDevice(device)
    {
        const VkPhysicalDeviceRayTracingPipelinePropertiesKHR& limits
            = device.getPhysicalDevice().getProperties().mRayTracingPipeline;

        // The ray generation region's size is its stride, and both are aligned to the base
        // alignment rather than the handle's.
        const VkDeviceSize stride = alignUp(
            alignUp(limits.shaderGroupHandleSize, limits.shaderGroupHandleAlignment), limits.shaderGroupBaseAlignment);

        // The record is kept here and uploaded by the first launch (`traceRays`): this runs on a
        // compile thread while the main thread submits, and a compile thread records nothing.
        mTable = Buffer::deviceLocal(device, stride,
            VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT
                | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            name);
        mRecord.assign(stride, std::byte{ 0 });
        checkVk(device,
            vkGetRayTracingShaderGroupHandlesKHR(
                device.getHandle(), pipeline, 0, 1, limits.shaderGroupHandleSize, mRecord.data()),
            "vkGetRayTracingShaderGroupHandlesKHR");

        // A shader binding table's buffer is placed at the base alignment by the allocator —
        // `alignmentOwedBy` asks for it — so its address is aligned without offsetting into it.
        // Asserted rather than worked around, because a table that has to be offset into is a
        // table this renderer does not have.
        const VkDeviceAddress base = mTable.getDeviceAddress();
        assert(base % limits.shaderGroupBaseAlignment == 0
            && "a shader binding table the device would not read from where it was put");

        mRaygen = VkStridedDeviceAddressRegionKHR{ .deviceAddress = base, .stride = stride, .size = stride };
    }

    void ShaderBindingTable::traceRays(
        VkCommandBuffer commands, std::uint32_t width, std::uint32_t height, std::uint32_t depth) const
    {
        // **Uploaded by the first launch, through a batch deferred ahead of it**, which the pool
        // submits first: written once, the record belongs in video memory, and a deferred batch
        // runs whatever becomes of the recording this launch is in — an update recorded into it
        // would leave a table marked written and empty behind a recording nobody submitted.
        if (!mUploaded)
        {
            Batch upload(mDevice.getPool());
            Uploads staged(upload);
            staged.write(mTable, 0, std::span<const std::byte>(mRecord));
            staged.order();
            upload.defer();
            mUploaded = true;
        }

        // The region carries the table by address, taken once at the fill, so the launch is the
        // hand-out that names it: the table then outlives every trace that reads it.
        mTable.nameForNext();
        vkCmdTraceRaysKHR(commands, &mRaygen, &mNone, &mNone, &mNone, width, height, depth);
    }
}
