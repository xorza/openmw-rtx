#include "image.hpp"

#include <array>
#include <cassert>
#include <cstdint>

#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/bringup/logicaldevice.hpp>

#include "barriers.hpp"
#include "buffer.hpp"

namespace Rtx
{
    namespace
    {
        /// The create info of an image of a description, and the list of formats it may point to: pinned,
        /// since the one points into the other. **A second format is a second view of the same bits**, which
        /// the image has to be created able to give: the list lets the driver keep the image's own layout
        /// for both. **Extended usage, because the storage usage is the other format's**: an `SRGB` format
        /// has no storage feature, so an image of it asking for storage is refused outright; the
        /// extended-usage flag has the usage checked against every format of the list instead, and the view
        /// in the image's own format then has to say it carries no storage.
        class ImageCreate
        {
        public:
            explicit ImageCreate(const ImageDescription& description)
                : mFormats{ description.mFormat, description.mStorageFormat }
                , mList{
                    .sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO,
                    .pNext = nullptr,
                    .viewFormatCount = 2,
                    .pViewFormats = mFormats.data(),
                }
            {
                assert(description.mMipLevels >= 1 && "an image holds its own full level at least");
                assert(description.mDepth >= 1 && "an image holds one slice at least");

                const bool twoFormats = description.mStorageFormat != VK_FORMAT_UNDEFINED
                    && description.mStorageFormat != description.mFormat;
                mCreate = VkImageCreateInfo{
                    .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                    .pNext = twoFormats ? &mList : nullptr,
                    .flags = twoFormats
                        ? VkImageCreateFlags{ VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT | VK_IMAGE_CREATE_EXTENDED_USAGE_BIT }
                        : VkImageCreateFlags{},
                    .imageType = description.mDepth > 1 ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D,
                    .format = description.mFormat,
                    .extent = { description.mWidth, description.mHeight, description.mDepth },
                    .mipLevels = description.mMipLevels,
                    .arrayLayers = 1,
                    .samples = VK_SAMPLE_COUNT_1_BIT,
                    .tiling = VK_IMAGE_TILING_OPTIMAL,
                    .usage = description.mUsage,
                    .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                    .queueFamilyIndexCount = 0,
                    .pQueueFamilyIndices = nullptr,
                    .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                };
            }

            ImageCreate(const ImageCreate&) = delete;
            ImageCreate& operator=(const ImageCreate&) = delete;
            ~ImageCreate() = default;

            const VkImageCreateInfo& get() const { return mCreate; }

        private:
            std::array<VkFormat, 2> mFormats;
            VkImageFormatListCreateInfo mList;
            // Zeroed, as the API means its structures and flag sets to start.
            // NOLINTNEXTLINE(bugprone-invalid-enum-default-initialization)
            VkImageCreateInfo mCreate{};
        };
    }

    Image::Image(const MemoryUse use, const DeviceMakers makers, const ImageDescription& description,
        const std::string_view name)
        : Image(Unbound{}, makers.getGraveyard(), description, name)
    {
        mMemory = makers.getMemory().take(mHandle.get(), VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, use, name);
        bind(makers.getGraveyard(), mMemory.getHandle(), mMemory.getOffset(), name);
    }

    Image::Image(Graveyard& graveyard, const ImageDescription& description, const DeviceMemory& memory,
        const VkDeviceSize offset, const std::string_view name)
        : Image(Unbound{}, graveyard, description, name)
    {
        bind(graveyard, memory.getHandle(), memory.getOffset() + offset, name);
    }

    VkDeviceSize Image::bytesFor(const LogicalDevice& device, const ImageDescription& description)
    {
        return requirementsFor(device, description).size;
    }

    VkMemoryRequirements Image::requirementsFor(const LogicalDevice& device, const ImageDescription& description)
    {
        const ImageCreate create(description);
        const VkDeviceImageMemoryRequirements asked{
            .sType = VK_STRUCTURE_TYPE_DEVICE_IMAGE_MEMORY_REQUIREMENTS,
            .pNext = nullptr,
            .pCreateInfo = &create.get(),
            .planeAspect = VkImageAspectFlagBits{},
        };
        VkMemoryRequirements2 requirements{
            .sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, .pNext = nullptr, .memoryRequirements = {}
        };
        vkGetDeviceImageMemoryRequirements(device.getHandle(), &asked, &requirements);
        return requirements.memoryRequirements;
    }

    Image::Image(Unbound, Graveyard& graveyard, const ImageDescription& description, std::string_view name)
        : mDescription(description)
    {
        const ImageCreate create(description);
        mHandle = Owned<VkImage, vkDestroyImage>::make(graveyard, vkCreateImage, create.get(), "vkCreateImage");
        graveyard.getDevice().setName(mHandle.get(), name);
    }

    void Image::bind(
        Graveyard& graveyard, const VkDeviceMemory memory, const VkDeviceSize offset, std::string_view name)
    {
        const LogicalDevice& device = graveyard.getDevice();
        const bool volume = mDescription->mDepth > 1;
        const bool twoFormats = mDescription->mStorageFormat != VK_FORMAT_UNDEFINED
            && mDescription->mStorageFormat != mDescription->mFormat;

        checkVk(device, vkBindImageMemory(device.getHandle(), mHandle.get(), memory, offset), "vkBindImageMemory");

        const VkImageViewUsageCreateInfo sampledOnly{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO,
            .pNext = nullptr,
            .usage = mDescription->mUsage & ~VkImageUsageFlags{ VK_IMAGE_USAGE_STORAGE_BIT },
        };
        const VkImageViewCreateInfo view{
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .pNext = twoFormats ? &sampledOnly : nullptr,
            .flags = 0,
            .image = mHandle.get(),
            .viewType = volume ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D,
            .format = mDescription->mFormat,
            .components = {},
            .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, mDescription->mMipLevels, 0, 1 },
        };
        mView = Owned<VkImageView, vkDestroyImageView>::make(graveyard, vkCreateImageView, view, "vkCreateImageView");

        // Only where something will write through them. A storage descriptor is what these views
        // exist for, and an image without the usage bit can have none — a chain that is only ever
        // sampled would be paying for views nothing may name.
        if ((mDescription->mMipLevels > 1 || twoFormats) && (mDescription->mUsage & VK_IMAGE_USAGE_STORAGE_BIT) != 0)
        {
            assert(mDescription->mMipLevels <= sMaxLevels && "a chain longer than the largest side a device takes");
            for (std::uint32_t level = 0; level < mDescription->mMipLevels; ++level)
            {
                VkImageViewCreateInfo one = view;
                one.pNext = nullptr;
                one.format = twoFormats ? mDescription->mStorageFormat : mDescription->mFormat;
                one.subresourceRange.baseMipLevel = level;
                one.subresourceRange.levelCount = 1;
                mLevelViews[level] = Owned<VkImageView, vkDestroyImageView>::make(
                    graveyard, vkCreateImageView, one, "vkCreateImageView");
                device.setName(mLevelViews[level].get(), name);
                mLevelViewCount = level + 1;
            }
        }

        device.setName(mView.get(), name);
    }

    void Image::transition(VkCommandBuffer commands, const ImageUse& from, const ImageUse& to) const
    {
        Barriers barriers(commands);
        addTransition(barriers, from, to);
        barriers.flush();
    }

    void Image::addTransition(Barriers& barriers, const ImageUse& from, const ImageUse& to) const
    {
        // Contents nobody keeps, after writes through another resource: the layout's transition
        // from nothing, and the writes ordered over everything, which no image barrier names.
        if (from.mLayout == VK_IMAGE_LAYOUT_UNDEFINED && from.mAccess != 0)
        {
            barriers.add(describeLevels(0, mDescription->mMipLevels, ImageUse{ from.mLayout, from.mStage, 0 }, to));
            barriers.add(memoryBarrier(BufferUse{ from.mStage, from.mAccess }, BufferUse{ to.mStage, to.mAccess }));
            return;
        }

        if (from.mLayout != to.mLayout)
        {
            barriers.add(describeLevels(0, mDescription->mMipLevels, from, to));
            return;
        }

        // Named as `describeLevels` names it, because the barrier is this image's use whatever
        // form it takes.
        barriers.add(memoryBarrier(BufferUse{ from.mStage, from.mAccess }, BufferUse{ to.mStage, to.mAccess }));
    }

    void Image::clear(
        VkCommandBuffer commands, const ImageUse& from, const VkClearColorValue& colour, const ImageUse& to) const
    {
        assert(!isEmpty() && "a clear of an image nobody made");

        assert((mDescription->mUsage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0
            && "a clear of an image not made to be written");

        transition(commands, from, Use::sClearWrite);

        const VkImageSubresourceRange whole{ VK_IMAGE_ASPECT_COLOR_BIT, 0, mDescription->mMipLevels, 0, 1 };
        vkCmdClearColorImage(commands, mHandle.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &colour, 1, &whole);

        transition(commands, Use::sClearWrite, to);
    }

    void Image::clearInGeneral(VkCommandBuffer commands, const VkClearColorValue& colour) const
    {
        assert(!isEmpty() && "a clear of an image nobody made");
        assert((mDescription->mUsage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) != 0
            && "a clear of an image not made to be written");
        const VkImageSubresourceRange whole{ VK_IMAGE_ASPECT_COLOR_BIT, 0, mDescription->mMipLevels, 0, 1 };
        vkCmdClearColorImage(commands, mHandle.get(), VK_IMAGE_LAYOUT_GENERAL, &colour, 1, &whole);
    }

    void Image::copyTo(VkCommandBuffer commands, const VkImageLayout layout, const Image& into,
        const VkImageLayout intoLayout, const VkExtent2D extent) const
    {
        assert(!isEmpty() && "a copy out of an image nobody made");

        assert(extent.width <= mDescription->mWidth && "a copy of more than this image holds");
        assert(extent.height <= mDescription->mHeight && "a copy of more than this image holds");
        assert(extent.width <= into.getWidth() && extent.height <= into.getHeight()
            && "a copy of more than the target holds");

        const VkImageCopy region{
            .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .srcOffset = {},
            .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .dstOffset = {},
            .extent = { extent.width, extent.height, 1 },
        };
        vkCmdCopyImage(commands, mHandle.get(), layout, into.getHandle(), intoLayout, 1, &region);
    }

    VkImageMemoryBarrier2 Image::describeLevels(
        std::uint32_t base, std::uint32_t count, const ImageUse& from, const ImageUse& to) const
    {
        assert(!isEmpty() && "a barrier on an image nobody made");

        // A barrier is the one thing every use in a command buffer records around itself, so
        // a description of one is where a use of the handle names the image.
        return imageBarrier(mHandle.get(), base, count, from, to);
    }

    VkDeviceSize Image::getReadBytes(const std::uint32_t level) const
    {
        assert(level < mDescription->mMipLevels && "a level this image does not hold");
        assert(mDescription->mDepth == 1 && "a read hands back one slice, and a volume has more than one");
        return VkDeviceSize{ getWidthAt(level) } * getHeightAt(level) * formatInfoOf(mDescription->mFormat).mTexelBytes;
    }

    VkBufferImageCopy wholeLevel(const VkDeviceSize offset, const std::uint32_t level, const VkExtent3D& extent)
    {
        return VkBufferImageCopy{
            .bufferOffset = offset,
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1 },
            .imageOffset = {},
            .imageExtent = extent,
        };
    }
}
