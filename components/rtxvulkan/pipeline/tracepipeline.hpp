#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <volk.h>

#include <components/rtxvulkan/device/lifetime/owned.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>

#include "pipeline.hpp"

namespace Rtx
{
    class Device;
    class ShaderCode;

    /// What a launch's pipeline is made of. Nothing outlives the call but the layout, which the pipeline
    /// borrows for its own length.
    struct TracePipelineSpec
    {
        /// Whose own set declares every binding in the ray generation stage.
        const PipelineLayout& mLayout;

        /// The ray generation stage's compiled SPIR-V, by its name among the device's shaders.
        std::string_view mRaygen;

        /// What a capture calls the pipeline.
        std::string_view mName;

        /// One word per specialization constant, as `ComputePipelineSpec` takes them.
        std::span<const std::uint32_t> mSpecialization = {};
    };

    /// A ray tracing pipeline's handle: the part of `TracePipeline` its constants do not decide.
    ///
    /// @param code where the stage's file was read, which holds `spec`'s module.
    Owned<VkPipeline, vkDestroyPipeline> makeTracePipeline(
        const Device& device, const ShaderCode& code, const TracePipelineSpec& spec);

    /// The layout of a launch's pipeline pushed a `Constants`: `bindings` its own set, `shared` every other it
    /// reads.
    template <class Constants>
    PipelineLayout traceLayout(const Device& device, const std::span<const VkDescriptorSetLayoutBinding> bindings,
        const SharedSetLayouts& shared = {})
    {
        return layoutAt<Constants>(device, VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR, bindings, shared);
    }

    /// The one record a launch reads its shader out of: the ray generation group's handle, in video
    /// memory the first launch uploads it into, and the regions a launch is handed, the three beside
    /// it empty.
    class ShaderBindingTable
    {
    public:
        ShaderBindingTable(const Device& device, VkPipeline pipeline, std::string_view name);

        /// Launches `width` by `height` by `depth` invocations of the ray generation stage.
        void traceRays(
            VkCommandBuffer commands, std::uint32_t width, std::uint32_t height, std::uint32_t depth = 1) const;

        // Read by the tests and by nothing else.
        const Buffer& getBuffer() const { return mTable; }

    private:
        const Device& mDevice;
        Buffer mTable;

        /// What `mTable` holds once the first launch uploaded it: the handle, and noughts to the
        /// stride.
        std::vector<std::byte> mRecord;
        mutable bool mUploaded = false;

        VkStridedDeviceAddressRegionKHR mRaygen{};

        /// No miss, hit or callable stage, so these regions are empty and the launch is handed them
        /// anyway.
        VkStridedDeviceAddressRegionKHR mNone{};
    };

    /// A ray tracing pipeline of a ray generation stage alone, which traces with ray queries, and
    /// the shader binding table a launch reads it out of, pushed a `Constants`.
    ///
    /// A launch and not a compute dispatch, though nothing but ray queries traces in it: a ray
    /// query answers repeatably only inside a launch, which the card does not preempt
    /// mid-traversal (`fogscatter.rgen`). And no hit, miss or any-hit stage: AMD's Windows driver
    /// answers no ray query in a pipeline that also calls `traceRayEXT`
    /// (`docs/research/2026-10-19-amd-windows-driver-faults.md`).
    template <class Constants>
    class TracePipeline : public TypedPipeline<Constants>
    {
    public:
        /// @param code where the stage's file was read, shared by the pipelines a pass makes of one
        ///        set of modules.
        TracePipeline(const Device& device, const ShaderCode& code, const TracePipelineSpec& spec)
            : TypedPipeline<Constants>(
                  spec.mLayout, makeTracePipeline(device, code, spec), VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR)
            , mTable(device, this->getHandle(), spec.mName)
        {
        }

        void traceRays(
            VkCommandBuffer commands, std::uint32_t width, std::uint32_t height, std::uint32_t depth = 1) const
        {
            mTable.traceRays(commands, width, height, depth);
        }

        // Read by the tests and by nothing else.
        const Buffer& getTable() const { return mTable.getBuffer(); }

    private:
        ShaderBindingTable mTable;
    };
}
