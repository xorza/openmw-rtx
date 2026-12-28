#include "presenttarget.hpp"

#include <cassert>

#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/imageread.hpp>

namespace Rtx
{
    namespace
    {
        /// The curve writes the picture as a storage image, the debug lines are drawn over it, the
        /// interface samples it, and a read back copies it.
        ImageDescription pictureDescription(const VkExtent2D extent, const PictureRange range)
        {
            return ImageDescription{ .mWidth = extent.width,
                .mHeight = extent.height,
                .mFormat = PresentTarget::formatOf(range),
                .mUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                    | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT };
        }

        /// The interface draws what is shown whole, a present and a read back copy it, and an HDR display's
        /// is rewritten in place before its present (`HdrEncodePass`).
        ImageDescription shownDescription(const VkExtent2D extent, const PictureRange range)
        {
            const VkImageUsageFlags rewritten
                = range == PictureRange::Hdr ? VkImageUsageFlags{ VK_IMAGE_USAGE_STORAGE_BIT } : VkImageUsageFlags{ 0 };
            return ImageDescription{ .mWidth = extent.width,
                .mHeight = extent.height,
                .mFormat = PresentTarget::formatOf(range),
                .mUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                    | VK_IMAGE_USAGE_TRANSFER_DST_BIT | rewritten };
        }

        /// The curve writes it as a storage image, and a read back copies it.
        ImageDescription deepDescription(const VkExtent2D extent)
        {
            return ImageDescription{ .mWidth = extent.width,
                .mHeight = extent.height,
                .mFormat = PresentTarget::sDeepFormat,
                .mUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT };
        }
    }

    bool PresentTarget::isAt(const VkExtent2D extent, const PictureRange range) const
    {
        return isOpen() && range == mRange && extent.width == mShown.getWidth() && extent.height == mShown.getHeight();
    }

    void PresentTarget::resize(const Device& device, const VkExtent2D extent, const PictureRange range)
    {
        if (isAt(extent, range))
            return;

        mPicture = Image(MemoryUse::Frame, device.getMakers(), pictureDescription(extent, range), "picture");
        mShown = Image(MemoryUse::Frame, device.getMakers(), shownDescription(extent, range), "shown");
        mRange = range;
        // Any headroom the range holds: black, which both are cleared to, stands under every curve's start.
        mCurve = PictureCurve{ .mHeadroom = range == PictureRange::Hdr ? 2.0f : 1.0f, .mInverseGamma = 1.0f };
        if (range == PictureRange::Hdr && !mSdrRead.has_value())
            mSdrRead.emplace(device);

        device.getPool().submitAndWait([&](VkCommandBuffer commands) {
            const VkClearColorValue black{ .float32 = { 0.0f, 0.0f, 0.0f, 1.0f } };
            mPicture.clear(commands, Use::sUndefined, black, sResting);
            mShown.clear(commands, Use::sUndefined, black, sResting);
        });

        mDeep = Image();
        mShownCurrent = false;
        mDeepCurrent = false;
    }

    void PresentTarget::release()
    {
        mPicture = Image();
        mShown = Image();
        mDeep = Image();
        mShownCurrent = false;
        mDeepCurrent = false;
    }

    VkDeviceSize PresentTarget::bytesAt(const Device& device, const VkExtent2D extent, const PictureRange range)
    {
        return Image::bytesFor(device.getLogical(), pictureDescription(extent, range))
            + Image::bytesFor(device.getLogical(), shownDescription(extent, range));
    }

    VkDeviceSize PresentTarget::deepBytesAt(const Device& device, const VkExtent2D extent)
    {
        return Image::bytesFor(device.getLogical(), deepDescription(extent));
    }

    Image* PresentTarget::beginPicture(const Device& device, const bool deep, const PictureCurve& curve)
    {
        assert(isOpen());
        assert(
            (curve.mHeadroom > 1.0f) == (mRange == PictureRange::Hdr) && "a headroom the picture's range cannot hold");

        mCurve = curve;
        mShownCurrent = false;
        mDeepCurrent = deep;
        if (!deep)
            return nullptr;

        // Left undefined: the curve writes it whole before anything reads it.
        if (mDeep.isEmpty())
            mDeep = Image(MemoryUse::Frame, device.getMakers(), deepDescription(getExtent()), "deep picture");

        return &mDeep;
    }

    VkDeviceSize PresentTarget::getReadBytes() const
    {
        return VkDeviceSize{ 4 } * mPicture.getWidth() * mPicture.getHeight();
    }

    void PresentTarget::recordRead(CommandPool& pool, const VkCommandBuffer commands, const Buffer& into) const
    {
        assert(isOpen());
        if (mRange == PictureRange::Sdr)
        {
            recordImageRead(pool, commands, mPicture, sResting, sResting, into);
            return;
        }

        mPicture.transition(commands, sResting, Use::sComputeRead);
        mSdrRead->record(commands, mPicture, mCurve, into);
        mPicture.transition(commands, Use::sComputeRead, sResting);
        pool.getTraffic().mReadBackBytes += getReadBytes();
    }
}
