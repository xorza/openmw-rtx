#pragma once

#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include <volk.h>

#include <components/rtxvulkan/device/lifetime/owned.hpp>

#include "pipeline.hpp"

namespace Rtx
{
    class Device;
    class ShaderCode;

    /// How many lanes a compute pipeline's subgroup holds: the driver's choice, or 32 asked for. 32
    /// for a kernel that traces, AMD's advice for ray queries on RDNA, where a driver may choose 64
    /// for compute. The spill gate's register ceiling is a 32-lane figure
    /// (`RtxVisibilityKernelsTest`). Asked in full subgroups, so a workgroup of 32 is one
    /// subgroup, which a ballot relies on; its first side must then be a multiple of 32
    /// (`TRACE_WORKGROUP_LANES`).
    enum class SubgroupSize
    {
        Driver,
        ThirtyTwo,
    };

    /// What a compute pipeline is made of. Nothing outlives the call but the layout, which the pipeline
    /// borrows for its own length.
    struct ComputePipelineSpec
    {
        const PipelineLayout& mLayout;

        /// The compiled SPIR-V the build wrote, by its name among the device's shaders.
        std::string_view mModule;

        /// What a capture calls the pipeline.
        std::string_view mName;

        /// One word per specialization constant, `constant_id` `i` taking word `i`: a `bool` reaches
        /// SPIR-V as a 32-bit value like a `uint`.
        std::span<const std::uint32_t> mSpecialization = {};

        SubgroupSize mLanes = SubgroupSize::Driver;
    };

    /// A compute pipeline's handle: the part of `ComputePipeline` its constants do not decide.
    ///
    /// @param code where `spec`'s module was read, one read for the pipelines a pass makes of one module
    ///        under several constants.
    Owned<VkPipeline, vkDestroyPipeline> makeComputePipeline(
        const Device& device, const ShaderCode& code, const ComputePipelineSpec& spec);

    /// The same, of a module read here: for a pass that makes one pipeline of it.
    Owned<VkPipeline, vkDestroyPipeline> makeComputePipeline(const Device& device, const ComputePipelineSpec& spec);

    /// The layout of a compute pipeline pushed a `Constants`: `bindings` its own set, `shared` every other it
    /// reads.
    template <class Constants>
    PipelineLayout computeLayout(const Device& device, const std::span<const VkDescriptorSetLayoutBinding> bindings,
        const SharedSetLayouts& shared = {})
    {
        return layoutAt<Constants>(device, VK_PIPELINE_BIND_POINT_COMPUTE, bindings, shared);
    }

    /// A compute pipeline, pushed a `Constants`. `TracePipeline` is the same object for a launch.
    template <class Constants>
    class ComputePipeline : public TypedPipeline<Constants>
    {
    public:
        ComputePipeline(const Device& device, const ShaderCode& code, const ComputePipelineSpec& spec)
            : TypedPipeline<Constants>(
                  spec.mLayout, makeComputePipeline(device, code, spec), VK_PIPELINE_BIND_POINT_COMPUTE)
        {
        }

        ComputePipeline(const Device& device, const ComputePipelineSpec& spec)
            : TypedPipeline<Constants>(spec.mLayout, makeComputePipeline(device, spec), VK_PIPELINE_BIND_POINT_COMPUTE)
        {
        }
    };
}
