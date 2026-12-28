#include "pipeline.hpp"

#include <cassert>
#include <cstddef>

#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/notfinitecensus.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinereport.hpp>
#include <components/rtxvulkan/device/diagnostics/pipelinetally.hpp>
#include <components/rtxvulkan/shaders/shared/counts.h>

namespace Rtx
{
    Specialization::Specialization(
        const Device& device, const std::string_view module, const std::span<const std::uint32_t> words)
        : mWords(words.begin(), words.end())
    {
        assert(words.size() < Shaders::SPEC_CENSUS_KERNEL && "a stage's words reach the census's own constant");
        const auto entry = [](const std::uint32_t id, const std::size_t word) {
            return VkSpecializationMapEntry{ id, static_cast<std::uint32_t>(word * sizeof(std::uint32_t)),
                sizeof(std::uint32_t) };
        };

        const NotFiniteCensus* const census = device.getCensus();
        mEntries.reserve(words.size() + (census != nullptr ? 1 : 0));
        for (std::uint32_t at = 0; at < words.size(); ++at)
            mEntries.push_back(entry(at, at));
        if (census != nullptr)
        {
            mEntries.push_back(entry(Shaders::SPEC_CENSUS_KERNEL, mWords.size()));
            mWords.push_back(census->kernelOf(module));
        }

        mInfo = VkSpecializationInfo{
            .mapEntryCount = static_cast<std::uint32_t>(mEntries.size()),
            .pMapEntries = mEntries.data(),
            .dataSize = mWords.size() * sizeof(std::uint32_t),
            .pData = mWords.data(),
        };
    }

    PipelineCreation::PipelineCreation(
        const Device& device, const std::string_view name, const VkPipelineBindPoint point)
        : mDevice(device)
        , mName(name)
        , mPoint(point)
        , mNoted("compiling the pipeline \"{}\"", name)
    {
    }

    const void* PipelineCreation::chain(const void* next)
    {
        mTimed = VkPipelineCreationFeedbackCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO,
            .pNext = next,
            .pPipelineCreationFeedback = &mFeedback,
            .pipelineStageCreationFeedbackCount = 0,
            .pPipelineStageCreationFeedbacks = nullptr,
        };
        return &mTimed;
    }

    void PipelineCreation::finish(const VkPipeline pipeline) const
    {
        PipelineFeedback feedback;
        if ((mFeedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) != 0)
            feedback = PipelineFeedback{
                .mSource = (mFeedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) != 0
                    ? PipelineSource::Cached
                    : PipelineSource::Compiled,
                .mDurationMs = static_cast<double>(mFeedback.duration) / 1e6,
            };

        mDevice.getLogical().setName(pipeline, mName);
        mDevice.getPipelineReport().report(pipeline, mName, mPoint, feedback);
    }
}
