#pragma once

#include <array>
#include <cassert>
#include <cstdint>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include <volk.h>

#include <components/crashcatcher/crashnote.hpp>
#include <components/rtxvulkan/device/bringup/bindingtable.hpp>
#include <components/rtxvulkan/device/bringup/requirements.hpp>
#include <components/rtxvulkan/device/lifetime/owned.hpp>
#include <components/rtxvulkan/shaders/shared/sets.h>

#include "pipelinelayout.hpp"

namespace Rtx
{
    class Device;

    /// What a pipeline that is pushed nothing is pushed: its constants moved into a buffer, or it
    /// never had any.
    struct NoConstants
    {
    };

    /// The push range `Constants` needs, whole and from nought, read by `stages`: of no size for
    /// `NoConstants`, whose layout then declares no range, because Vulkan takes no empty one.
    template <class Constants>
    constexpr VkPushConstantRange pushRangeOf(const VkShaderStageFlags stages)
    {
        static_assert(sizeof(Constants) <= sPushConstantsFloor, "a push block past what Vulkan 1.4 guarantees");
        return VkPushConstantRange{ .stageFlags = stages,
            .offset = 0,
            .size = std::is_same_v<Constants, NoConstants> ? 0u : static_cast<std::uint32_t>(sizeof(Constants)) };
    }

    /// The stages a pipeline bound at `point` is pushed its constants in: the one stage of a compute pipeline
    /// and of a launch's, and both of a raster one.
    constexpr VkShaderStageFlags pushStagesOf(const VkPipelineBindPoint point)
    {
        return point == VK_PIPELINE_BIND_POINT_COMPUTE ? VkShaderStageFlags{ VK_SHADER_STAGE_COMPUTE_BIT }
            : point == VK_PIPELINE_BIND_POINT_RAY_TRACING_KHR
            ? VkShaderStageFlags{ VK_SHADER_STAGE_RAYGEN_BIT_KHR }
            : VkShaderStageFlags{ VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT };
    }

    /// The layout of a pipeline bound at `point` and pushed a `Constants`: `bindings` its own set, `shared`
    /// every other it reads.
    template <class Constants>
    PipelineLayout layoutAt(const Device& device, const VkPipelineBindPoint point,
        const std::span<const VkDescriptorSetLayoutBinding> bindings, const SharedSetLayouts& shared)
    {
        return PipelineLayout(device, bindings, pushRangeOf<Constants>(pushStagesOf(point)), shared);
    }

    /// The map entries a stage's specialization words need, and the `VkSpecializationInfo` over
    /// them: `constant_id` `i` (named by the shared headers' `SPEC_*`) takes word `i`, at word
    /// `i`'s offset. Words because a `bool` reaches SPIR-V as a 32-bit value like a `uint`. The
    /// words are copied, so nothing outlives the object but what `getInfo` points at.
    ///
    /// And the census's word after them, where the device counts (`counts.h`): the module's own,
    /// which every stage is handed, so no module can be made that counts into another's.
    class Specialization
    {
    public:
        /// @param module the stage's module among the device's shaders, which names its word of
        ///        the census.
        Specialization(const Device& device, std::string_view module, std::span<const std::uint32_t> words);

        Specialization(const Specialization&) = delete;
        Specialization& operator=(const Specialization&) = delete;
        ~Specialization() = default;

        const VkSpecializationInfo* getInfo() const { return mEntries.empty() ? nullptr : &mInfo; }

    private:
        std::vector<std::uint32_t> mWords;
        std::vector<VkSpecializationMapEntry> mEntries;
        VkSpecializationInfo mInfo{};
    };

    /// What making every kind of pipeline shares, for as long as one is being made: the crash
    /// note that names it, the statistics asked for at creation because they cannot be asked for
    /// afterwards, and the creation feedback that says whether the driver compiled it or found it
    /// cached. Afterwards the pipeline is named and reported, with its compile time where there is
    /// one.
    class PipelineCreation
    {
    public:
        PipelineCreation(const Device& device, std::string_view name, VkPipelineBindPoint point);

        PipelineCreation(const PipelineCreation&) = delete;
        PipelineCreation& operator=(const PipelineCreation&) = delete;
        ~PipelineCreation() = default;

        /// What a create info's `pNext` points at: the feedback, and `next` after it.
        const void* chain(const void* next);

        /// Names `pipeline` and reports it with what the driver said of making it: compiled, or found
        /// in the application's cache, and how long either took.
        void finish(VkPipeline pipeline) const;

    private:
        const Device& mDevice;
        std::string_view mName;
        VkPipelineBindPoint mPoint;
        Crash::NoteScope mNoted;
        VkPipelineCreationFeedback mFeedback{};
        VkPipelineCreationFeedbackCreateInfo mTimed{};
    };

    /// What the three kinds of pipeline share: the handle, the layout descriptors are pushed
    /// against and push constants written through, which the pipeline borrows of the pass that made it
    /// (`PipelineLayout`), and the bind point the two are addressed at.
    class Pipeline
    {
    public:
        VkPipeline getHandle() const { return mHandle.get(); }

        /// The layout the pipeline was made against, which the pass that made it owns.
        const PipelineLayout& getPipelineLayout() const { return mLayout; }
        VkPipelineLayout getLayout() const { return mLayout.getHandle(); }
        VkPipelineBindPoint getBindPoint() const { return mBindPoint; }
        const VkPushConstantRange& getPushRange() const { return mLayout.getPushRange(); }
        std::uint32_t getSetCount() const { return mLayout.getSetCount(); }
        const BindingTable& getBindings() const { return mLayout.getBindings(); }
        const NotFiniteCensus* getCensus() const { return mLayout.getCensus(); }

    protected:
        /// @param layout what `handle` was made against, which outlives the pipeline.
        Pipeline(
            const PipelineLayout& layout, Owned<VkPipeline, vkDestroyPipeline>&& handle, VkPipelineBindPoint bindPoint)
            : mLayout(layout)
            , mHandle(std::move(handle))
            , mBindPoint(bindPoint)
        {
        }

    private:
        const PipelineLayout& mLayout;
        Owned<VkPipeline, vkDestroyPipeline> mHandle;
        VkPipelineBindPoint mBindPoint;
    };

    /// A pipeline pushed a `Constants` and nothing else: its layout's push range is the type's, so a
    /// pass cannot push another struct, whatever its size. What the three kinds share once their
    /// constants are known.
    template <class Constants>
    class TypedPipeline : public Pipeline
    {
    public:
        /// Writes the whole range, to the stages the layout declared it for. Copied by Vulkan
        /// before this returns.
        void push(VkCommandBuffer commands, const Constants& constants) const
            requires(!std::is_same_v<Constants, NoConstants>)
        {
            const VkPushConstantRange& range = getPushRange();
            vkCmdPushConstants(commands, getLayout(), range.stageFlags, 0, range.size, &constants);
        }

    protected:
        TypedPipeline(
            const PipelineLayout& layout, Owned<VkPipeline, vkDestroyPipeline>&& handle, VkPipelineBindPoint bindPoint)
            : Pipeline(layout, std::move(handle), bindPoint)
        {
            assert(layout.getPushRange().size == pushRangeOf<Constants>(pushStagesOf(bindPoint)).size
                && "a pipeline made against a layout of another push block");
            if (layout.getPushRange().size > 0)
                assert(layout.getPushRange().stageFlags == pushStagesOf(bindPoint)
                    && "a layout whose push range names other stages");
        }
    };

    inline void bind(VkCommandBuffer commands, const Pipeline& pipeline)
    {
        vkCmdBindPipeline(commands, pipeline.getBindPoint(), pipeline.getHandle());
    }

    /// Where a set is pushed or bound: a bind point, and the layout it is stated against. Every pipeline of that
    /// bind point made against the layout reads what stands bound there.
    struct BindTarget
    {
        VkPipelineBindPoint mPoint;
        const PipelineLayout& mLayout;

        /// Where `pipeline` reads its sets.
        static BindTarget of(const Pipeline& pipeline)
        {
            return BindTarget{ .mPoint = pipeline.getBindPoint(), .mLayout = pipeline.getPipelineLayout() };
        }
    };

    /// Binds every shared set the layout names, each at its own number: a layout is handed exactly
    /// the sets it was made with, and a bind short of one is a validation error at best.
    inline void bindSets(VkCommandBuffer commands, const BindTarget& target, const SharedSetBinds& shared)
    {
        constexpr std::uint32_t first = Shaders::SET_PASS + 1;
        const std::array<VkDescriptorSet, Shaders::SET_COUNT> sets = shared.byNumber();
        const std::uint32_t count = target.mLayout.getSetCount();
        assert(count > first && "a bind for a pipeline that reads no shared set");
        for (std::uint32_t set = first; set < Shaders::SET_COUNT; ++set)
            assert((sets[set] != VK_NULL_HANDLE) == (set < count) && "a bind of other sets than the layout names");

        vkCmdBindDescriptorSets(
            commands, target.mPoint, target.mLayout.getHandle(), first, count - first, sets.data() + first, 0, nullptr);
    }

    /// The same where `pipeline` reads them.
    inline void bindSets(VkCommandBuffer commands, const Pipeline& pipeline, const SharedSetBinds& shared)
    {
        bindSets(commands, BindTarget::of(pipeline), shared);
    }
}
