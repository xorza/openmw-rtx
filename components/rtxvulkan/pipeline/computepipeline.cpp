#include "computepipeline.hpp"

#include <array>
#include <string_view>

#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinereport.hpp>

#include "shadercode.hpp"

namespace Rtx
{
    Owned<VkPipeline, vkDestroyPipeline> makeComputePipeline(const Device& device, const ComputePipelineSpec& spec)
    {
        const std::array<std::string_view, 1> modules{ spec.mModule };
        const ShaderCode code(device, modules);
        return makeComputePipeline(device, code, spec);
    }

    Owned<VkPipeline, vkDestroyPipeline> makeComputePipeline(
        const Device& device, const ShaderCode& code, const ComputePipelineSpec& spec)
    {
        const PipelineLayout& layout = spec.mLayout;
        const std::string_view module = spec.mModule;
        const std::span<const std::uint32_t> specialization = spec.mSpecialization;
        const SubgroupSize lanes = spec.mLanes;

        PipelineCreation creation(device, spec.mName, VK_PIPELINE_BIND_POINT_COMPUTE);
        const Specialization constants(device, module, specialization);

        const void* const moduleChain = code.stage(
            module, VK_SHADER_STAGE_COMPUTE_BIT, layout.getSetTables(), layout.getPushRange(), specialization);
        // Its `pNext` is the one in the stage's chain Vulkan types as writable; nothing writes
        // through it.
        const VkPipelineShaderStageRequiredSubgroupSizeCreateInfo thirtyTwo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO,
            .pNext = const_cast<void*>(moduleChain),
            .requiredSubgroupSize = 32,
        };

        const VkComputePipelineCreateInfo pipeline{
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .pNext = creation.chain(nullptr),
            .flags = device.getPipelineReport().getFlags(),
            .stage = {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = lanes == SubgroupSize::ThirtyTwo ? &thirtyTwo : moduleChain,
                .flags = lanes == SubgroupSize::ThirtyTwo
                    ? VkPipelineShaderStageCreateFlags{ VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT }
                    : 0,
                .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                .module = VK_NULL_HANDLE,
                .pName = "main",
                .pSpecializationInfo = constants.getInfo(),
            },
            .layout = layout.getHandle(),
            .basePipelineHandle = VK_NULL_HANDLE,
            .basePipelineIndex = 0,
        };
        VkPipeline made = VK_NULL_HANDLE;
        checkVk(device,
            vkCreateComputePipelines(device.getHandle(), device.getPipelineCache(), 1, &pipeline, nullptr, &made),
            "vkCreateComputePipelines");
        Owned<VkPipeline, vkDestroyPipeline> handle(device, made);

        creation.finish(handle.get());
        return handle;
    }
}
