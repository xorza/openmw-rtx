#include "bloompass.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <format>
#include <optional>
#include <span>

#include <osg/Vec2f>

#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/shaders/shared/bloom.h>

namespace Rtx
{
    namespace
    {
        /// What is being read, what is being written, and — for a halving — the exposure the Karis
        /// average weighs by. The first is sampled rather than loaded, because both kernels are
        /// counted in bilinear fetches.
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::BLOOM_HALVE_BINDINGS> sBindings{
            computeBinding(Shaders::BLOOM_BIND_SOURCE, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER),
            computeBinding(Shaders::BLOOM_BIND_LEVEL, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
            computeBinding(Shaders::BLOOM_BIND_EXPOSURE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
        };

        ComputePipeline<Shaders::BloomConstants> makeHalving(
            const Device& device, const PipelineLayout& layout, const bool karis)
        {
            std::array<std::uint32_t, Shaders::BLOOM_SPEC_COUNT> specialization{};
            specialization[Shaders::BLOOM_SPEC_KARIS] = karis ? VK_TRUE : VK_FALSE;
            return ComputePipeline<Shaders::BloomConstants>(device,
                { .mLayout = layout,
                    .mModule = "bloomdown.comp.spv",
                    .mName = karis ? "bloom halve frame" : "bloom halve",
                    .mSpecialization = specialization });
        }
    }

    BloomPass::BloomPass(const Device& device)
        : mDevice(device)
        , mHalveLayout(computeLayout<Shaders::BloomConstants>(device, sBindings))
        , mSpreadLayout(computeLayout<Shaders::BloomConstants>(
              device, std::span(sBindings).first<Shaders::BLOOM_SPREAD_BINDINGS>()))
        , mFramePipeline(makeHalving(device, mHalveLayout, true))
        , mHalvePipeline(makeHalving(device, mHalveLayout, false))
        , mSpreadPipeline(device, { .mLayout = mSpreadLayout, .mModule = "bloomup.comp.spv", .mName = "bloom spread" })
        , mSampler(makeTargetSampler(device.getGraveyard(), "bloom"))
    {
    }

    namespace
    {
        /// Level `level` of the pyramid over a frame `width` by `height`, each half the one before
        /// it, or nothing past the narrowest. `TRANSFER_SRC` because the levels are the whole of
        /// what this pass produces and so the only thing a reader can check it by —
        /// the G-buffer's readable channels carry the bit for the same reason, and it costs no memory either.
        std::optional<ImageDescription> levelDescription(
            const std::uint32_t level, const std::uint32_t width, const std::uint32_t height)
        {
            const std::uint32_t columns = width >> (level + 1);
            const std::uint32_t rows = height >> (level + 1);
            if (level >= Shaders::BLOOM_LEVELS || columns < Shaders::BLOOM_NARROWEST || rows < Shaders::BLOOM_NARROWEST)
                return std::nullopt;

            return ImageDescription{ .mWidth = columns,
                .mHeight = rows,
                .mFormat = toVulkanFormat(BLOOM_LEVEL),
                .mUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT };
        }
    }

    void BloomPass::resize(std::uint32_t width, std::uint32_t height)
    {
        if (!mLevels.empty() && mLevels.front().getWidth() == width / 2 && mLevels.front().getHeight() == height / 2)
            return;

        mLevels.clear();
        for (std::uint32_t level = 0;; ++level)
        {
            const std::optional<ImageDescription> description = levelDescription(level, width, height);
            if (!description.has_value())
                break;
            mLevels.emplace_back(
                MemoryUse::Frame, mDevice.getMakers(), *description, std::format("bloom level {}", level));
        }
    }

    VkDeviceSize BloomPass::bytesAt(const Device& device, const std::uint32_t width, const std::uint32_t height)
    {
        VkDeviceSize bytes = 0;
        for (std::uint32_t level = 0;; ++level)
        {
            const std::optional<ImageDescription> description = levelDescription(level, width, height);
            if (!description.has_value())
                return bytes;
            bytes += Image::bytesFor(device.getLogical(), *description);
        }
    }

    void BloomPass::handOver(VkCommandBuffer commands, const Image& level) const
    {
        level.transition(commands, Use::sComputeWrite, Use::sComputeSample);
    }

    void BloomPass::run(VkCommandBuffer commands, const ComputePipeline<Shaders::BloomConstants>& pipeline,
        const Image& source, const Image& target, const Buffer* exposure, float mix) const
    {
        // Sampled from `GENERAL` rather than moved to a read-only layout. A level is written as
        // a storage image and read as a sampled one within a few dispatches of each other, and the
        // layout this renderer keeps everything in is one both accesses are legal from.
        DescriptorWrites writes(pipeline);
        writes.image(Shaders::BLOOM_BIND_SOURCE, source.describeSampled(mSampler.get()));
        writes.image(Shaders::BLOOM_BIND_LEVEL, target.describeStorage());
        if (exposure != nullptr)
            writes.buffer(Shaders::BLOOM_BIND_EXPOSURE, exposure->describe());

        const Shaders::BloomConstants constants{
            .mWidth = target.getWidth(),
            .mHeight = target.getHeight(),
            .mTexel
            = osg::Vec2f(1.0f / static_cast<float>(source.getWidth()), 1.0f / static_cast<float>(source.getHeight())),
            .mMix = mix,
        };

        dispatch(commands, pipeline, writes, constants,
            Groups::covering(target.getWidth(), target.getHeight(), Shaders::BLOOM_WORKGROUP));
    }

    void BloomPass::record(VkCommandBuffer commands, const Image& frame, const Buffer& exposure, GpuTimer* timer) const
    {
        const GpuZone timed(timer, commands, FrameZone::Bloom);

        assert((frame.getUsage() & VK_IMAGE_USAGE_SAMPLED_BIT) != 0 && "the pyramid samples the frame");

        // A frame too small for even one level has no pyramid, which `getPyramid` says and the
        // display pass reads as no lens at all. Every dispatch below would be over no pixels.
        if (mLevels.empty())
            return;

        assert(mLevels.front().getWidth() == frame.getWidth() / 2 && "record before resize");

        // Nothing has written the levels yet this frame, so the halvings may discard whatever the
        // last one left; the curve that sampled it is behind the head barrier `CommandPool::begin`
        // recorded.
        Barriers opened(commands);
        for (const Image& level : mLevels)
            level.addTransition(opened, Use::sUndefined, Use::sComputeWrite);

        opened.flush();

        const Image* source = &frame;
        for (const Image& level : mLevels)
        {
            run(commands, source == &frame ? mFramePipeline : mHalvePipeline, *source, level, &exposure, 0.0f);
            handOver(commands, level);
            source = &level;
        }

        // The coarsest level has nothing coarser to take, so this starts one below the end. The finer
        // level is read as well as written after its halving above (write, read, write in one
        // stage); the level the last spread wrote is handed over in the same barrier, so the queue
        // drains once between two spreads.
        const Image* written = nullptr;
        for (std::size_t level = mLevels.size() - 1; level > 0; --level)
        {
            const Image& finer = mLevels[level - 1];

            Barriers between(commands);
            finer.addTransition(between, Use::sComputeWrite, Use::sComputeReadWrite);
            if (written != nullptr)
                written->addTransition(between, Use::sComputeWrite, Use::sComputeSample);
            between.flush();

            run(commands, mSpreadPipeline, mLevels[level], finer, nullptr, Shaders::BLOOM_SCATTER);
            written = &finer;
        }

        // What the curve samples: the finest level, which a pyramid of one level handed over above.
        if (written != nullptr)
            handOver(commands, *written);
    }
}
