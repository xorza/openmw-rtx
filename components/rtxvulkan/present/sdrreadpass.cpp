#include "sdrreadpass.hpp"

#include <array>
#include <cassert>

#include <volk.h>

#include <components/rtx/shaders/colour.h>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::array<VkDescriptorSetLayoutBinding, Shaders::SDR_READ_BINDINGS> sBindings{
            computeBinding(Shaders::SDR_READ_BIND_PICTURE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE),
        };
    }

    SdrReadPass::SdrReadPass(const Device& device)
        : mLayout(computeLayout<Shaders::SdrReadConstants>(device, sBindings))
        , mPipeline(device, { .mLayout = mLayout, .mModule = "sdrread.comp.spv", .mName = "sdr read" })
    {
    }

    void SdrReadPass::record(
        const VkCommandBuffer commands, const Image& picture, const PictureCurve& curve, const Buffer& into) const
    {
        assert(into.getSize() >= VkDeviceSize{ 4 } * picture.getWidth() * picture.getHeight()
            && "a read into a buffer too short for the picture");
        assert(curve.mHeadroom > 1.0f && "an SDR picture, which is its bytes already");

        DescriptorWrites writes(mPipeline);
        writes.image(Shaders::SDR_READ_BIND_PICTURE, picture.describeStorage());

        dispatch(commands, mPipeline, writes,
            Shaders::SdrReadConstants{
                .mInto = into.addressFor(),
                .mWidth = picture.getWidth(),
                .mHeight = picture.getHeight(),
                .mHeadroom = Shaders::sdrHeadroomOf(curve.mHeadroom),
                .mInverseGamma = curve.mInverseGamma,
            },
            Groups::covering(picture.getWidth(), picture.getHeight(), Shaders::HDR_WORKGROUP));
        into.orderForHostRead(commands);
    }
}
