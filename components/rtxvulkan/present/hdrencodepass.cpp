#include "hdrencodepass.hpp"

#include <array>
#include <span>

#include <volk.h>

#include <components/rtx/frame/bluenoise.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>

#include "hdrdisplay.hpp"

namespace Rtx
{
    namespace
    {
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::HDR_ENCODE_BINDINGS> sBindings{
            computeBinding(Shaders::HDR_ENCODE_BIND_SHOWN, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
        };
    }

    HdrEncodePass::HdrEncodePass(const Device& device)
        : mBlueNoise(uploadTable(device.getPool(), std::as_bytes(std::span(sBlueNoise)), "hdr dither"))
        , mLayout(computeLayout<Shaders::HdrEncodeConstants>(device, sBindings))
        , mPipeline(device, { .mLayout = mLayout, .mModule = "hdrencode.comp.spv", .mName = "hdr encode" })
    {
    }

    void HdrEncodePass::record(const VkCommandBuffer commands, const Image& shown, const HdrDisplay& display,
        const std::uint32_t present) const
    {
        DescriptorWrites writes(mPipeline);
        writes.image(Shaders::HDR_ENCODE_BIND_SHOWN, shown.describeStorage());

        dispatch(commands, mPipeline, writes,
            Shaders::HdrEncodeConstants{
                .mBlueNoise = mBlueNoise.addressFor(),
                .mWidth = shown.getWidth(),
                .mHeight = shown.getHeight(),
                .mWhite = display.mWhiteNits / Shaders::PQ_PEAK_NITS,
                .mHeadroom = display.mHeadroom,
                .mFrame = present,
            },
            Groups::covering(shown.getWidth(), shown.getHeight(), Shaders::HDR_WORKGROUP));
    }
}
