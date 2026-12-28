#pragma once

#include <cassert>
#include <cstdint>
#include <optional>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/shaders/shared/tone.h>

#include "sdrreadpass.hpp"

namespace Rtx
{
    class Buffer;
    class CommandPool;
    class Device;

    /// What a picture can hold.
    enum class PictureRange : std::uint8_t
    {
        /// Bytes, up to white.
        Sdr,

        /// The same display values in halves, with what stands over white held past one.
        Hdr,
    };

    /// The frame at the output extent, as two images: the picture, which the curve writes and
    /// only the next trace rewrites, and what is shown, which the interface draws over a copy of
    /// the picture and a present blits from. Two, because blending the interface into the picture
    /// would leave no picture without it: a frame with no trace would blend the interface over the
    /// last interface, and a save's thumbnail would hold the menu it was saved from.
    ///
    /// A present's blit reads what is shown long after the call returned, and the next draw writes
    /// it: every command buffer opens with a full barrier on the one queue (`CommandPool::begin`)
    /// whose first scope includes the blit, so the host waits for nothing.
    class PresentTarget
    {
    public:
        /// What a picture of `range` is made in, and so what the curve writes and every pass drawn over
        /// it — the lines, the interface — is compiled against. Not display-encoded by the hardware,
        /// because the curve encoded it already.
        static constexpr VkFormat formatOf(const PictureRange range)
        {
            return range == PictureRange::Hdr ? toVulkanFormat(TONE_HDR_FORMAT) : toVulkanFormat(TONE_TARGET_FORMAT);
        }

        /// What a summed frame's picture is written in beside it, `TONE_DEEP_FORMAT`.
        static constexpr VkFormat sDeepFormat = toVulkanFormat(TONE_DEEP_FORMAT);

        /// Where both images rest between their users: the curve leaves the picture here, and the
        /// interface, a present's blit and a read back take them from here and leave them here. The
        /// general layout and any access, because a user meets what the last one left behind.
        static constexpr const ImageUse& sResting = Use::sAnyGeneral;

        /// Makes both, black and in `VK_IMAGE_LAYOUT_GENERAL`, because the interface is drawn over
        /// the picture whether or not a frame was traced into it. An extent and a range this already
        /// has (`isAt`) keep its images, its deep picture and what they hold.
        void resize(const Device& device, VkExtent2D extent, PictureRange range);

        /// Lets every image go, until the next `resize`.
        void release();

        /// What the target at this extent takes of the device's memory, the deep picture apart.
        static VkDeviceSize bytesAt(const Device& device, VkExtent2D extent, PictureRange range);

        /// What the deep picture at this extent takes, which only a frame that sums makes.
        static VkDeviceSize deepBytesAt(const Device& device, VkExtent2D extent);

        bool isOpen() const { return !mShown.isEmpty(); }

        /// **The one owner of "is this a new target"**, which `resize` makes again and a caller drains for.
        bool isAt(VkExtent2D extent, PictureRange range) const;

        PictureRange getRange() const { return mRange; }

        /// What every frame is presented at — the one statement of the output extent, because
        /// these are the images that carry it. Zero before the first `resize`, which is what an
        /// asked extent is compared against.
        VkExtent2D getExtent() const { return VkExtent2D{ mShown.getWidth(), mShown.getHeight() }; }

        /// The picture without the interface: what the curve writes, a read back reads and the
        /// interface is drawn over.
        Image& getPicture() { return mPicture; }
        const Image& getPicture() const { return mPicture; }

        /// The picture with the interface over it: what a present blits from.
        Image& getShown() { return mShown; }
        const Image& getShown() const { return mShown; }

        /// A new picture is about to be traced into `getPicture`: what is shown no longer holds it,
        /// and the deep picture holds it only where `deep`. Answers the deep picture to write, or
        /// null.
        ///
        /// The deep picture is the picture again at sixteen bits a channel, which the curve writes
        /// beside it for a summed frame alone, without the debug lines: made at the output extent
        /// the first time one asks, in `PresentTarget::sDeepFormat`, and dropped by a new extent. Made
        /// on demand, because only a harness sums and it costs 133 megabytes at 7680 by 2160.
        ///
        /// @param curve what the picture is made with: a headroom of one for `PictureRange::Sdr`, of more for `Hdr`.
        Image* beginPicture(const Device& device, bool deep, const PictureCurve& curve);

        /// What `recordRead` writes: four bytes a pixel, whatever the range.
        VkDeviceSize getReadBytes() const;

        /// Records the picture into `into`, `getReadBytes` of host memory made with `sReadUsage`, as display
        /// bytes and ordered for the host: a copy of an SDR one, and an HDR one brought under white as SDR's
        /// curve brings it, since a file and a texture of the interface hold bytes. The sun's glare alone, added
        /// over the curve by an amount this is not told, comes down with it.
        void recordRead(CommandPool& pool, VkCommandBuffer commands, const Buffer& into) const;

        /// What a buffer `recordRead` writes is made for.
        static constexpr VkBufferUsageFlags sReadUsage = VK_BUFFER_USAGE_TRANSFER_DST_BIT
            | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

        /// The interface was drawn over the picture into what is shown.
        void showInterface() { mShownCurrent = true; }

        /// Whether what is shown holds the picture as it stands now, with this frame's interface
        /// over it: spent by a new picture and by a present. A present of a frame nothing drew the
        /// interface on draws the picture alone.
        bool isShownCurrent() const { return mShownCurrent; }

        /// A present took what is shown.
        void spendShown() { mShownCurrent = false; }

        /// The last picture at sixteen bits a channel, where it was summed.
        const Image& getDeep() const
        {
            assert(mDeepCurrent && "a sixteen-bit picture asked of a frame that did not sum");
            return mDeep;
        }

    private:
        Image mPicture;
        Image mShown;
        Image mDeep;

        PictureRange mRange = PictureRange::Sdr;

        /// What reads an HDR picture back, made at the first and kept: a pipeline of no size.
        std::optional<SdrReadPass> mSdrRead;

        /// What the picture was made with.
        PictureCurve mCurve{ .mHeadroom = 1.0f, .mInverseGamma = 1.0f };

        bool mShownCurrent = false;

        /// Whether the last picture was summed, and so wrote `mDeep`: a picture after it that was
        /// not left the image a picture behind.
        bool mDeepCurrent = false;
    };
}
