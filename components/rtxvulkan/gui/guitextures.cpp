#include "guitextures.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstring>
#include <exception>
#include <utility>

#include <volk.h>

#include <components/crashcatcher/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/imageread.hpp>

namespace Rtx
{
    GuiTextures::GuiTextures(const Device& device)
        : mDevice(device)
        , mBatch(device.getPool())
    {
    }

    GuiTextures::~GuiTextures()
    {
        assert((std::uncaught_exceptions() > 0 || std::ranges::all_of(mEntries, [](const Entry& entry) {
            return entry.mImage.isEmpty();
        })) && "a renderer taken apart with an interface texture's slot still out");
    }

    GuiSlot GuiTextures::add(std::uint32_t width, std::uint32_t height)
    {
        const Crash::NoteScope noted("making an interface texture of {}x{}", width, height);
        // **A size no image takes fails that one texture**, as the GL backend's does, and not the
        // game: a mod's interface image past the device's side, or a widget made at nought.
        const std::uint32_t side = mDevice.getLogical().getPhysicalDevice().getTextureSide();
        if (width == 0 || height == 0 || width > side || height > side)
        {
            Log(Debug::Warning) << "An interface texture of " << width << "x" << height
                                << " is not made: this device's textures are 1 to " << side << " pixels a side";
            return GuiSlot();
        }

        Image image(MemoryUse::Essential, mDevice.getMakers(),
            ImageDescription{ .mWidth = width,
                .mHeight = height,
                .mFormat = VK_FORMAT_R8G8B8A8_UNORM,
                .mUsage
                = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT },
            "gui texture");

        // Cleared rather than left undefined. A slot is sampleable from the moment anything can
        // observe it, so a batch drawn before the first write shows nothing instead of whatever the
        // memory held — and the pass never has to ask whether a texture is ready.
        image.clear(mBatch.getCommands(), Use::sUndefined, VkClearColorValue{}, Use::sFragmentSample);

        if (const auto taken = mFree.take(); !taken.isNone())
        {
            Entry& entry = mEntries[taken.at()];
            entry.mImage = std::move(image);
            entry.mForm = AlphaForm::Straight;
            return GuiSlot(taken.at());
        }

        mEntries.push_back(Entry{ .mImage = std::move(image),
            .mForm = AlphaForm::Straight,
            .mCopy = Copy{ .mBuffer = GrowableBuffer(mDevice.getMakers(), BufferKind::ReadBack,
                               VK_BUFFER_USAGE_TRANSFER_DST_BIT, "gui read back", GrowableBuffer::Exact{}) } });
        return GuiSlot(static_cast<std::uint32_t>(mEntries.size() - 1));
    }

    std::span<std::uint8_t> GuiTextures::lend(const GuiSlot slot, const GuiRegion& region)
    {
        assert(mLentSlot.isNone() && "a second lend before the first was sent");
        assert(holds(slot) && "a write to a slot nothing holds");
        [[maybe_unused]] const Entry& entry = mEntries[slot.at()];
        assert(entry.mForm == AlphaForm::Straight && "host bytes into a slot a trace fills");
        assert(region.mX + region.mWidth <= entry.mImage.getWidth() && "a region past the texture's right edge");
        assert(region.mY + region.mHeight <= entry.mImage.getHeight() && "a region past the texture's bottom edge");

        const VkDeviceSize bytes = VkDeviceSize{ region.mWidth } * region.mHeight * 4;
        const StagingLend lent = mBatch.reserve(bytes, StagedFor::Image);

        mLentSlot = slot;
        mLentRegion = region;
        mLentRun = lent.mRun;

        return std::span<std::uint8_t>(reinterpret_cast<std::uint8_t*>(lent.mBytes.data()), lent.mBytes.size());
    }

    void GuiTextures::send(const GuiSlot slot)
    {
        assert(mLentSlot == slot && "a send of a slot nothing was lent for");

        const GuiRegion region = mLentRegion;
        mLentSlot = GuiSlot();

        if (region.mWidth == 0 || region.mHeight == 0)
            return;

        // The two transitions are what order this against the write before it: copies into one
        // image are otherwise unordered within a submit, and a picture written twice in a frame
        // would land in whichever order the device chose.
        const Image& image = mEntries[slot.at()].mImage;
        const VkCommandBuffer commands = mBatch.getCommands();

        image.transition(commands, Use::sFragmentSample, Use::sCopyWrite);

        const VkBufferImageCopy copy{
            .bufferOffset = mLentRun.mOffset,
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .imageOffset = { static_cast<std::int32_t>(region.mX), static_cast<std::int32_t>(region.mY), 0 },
            .imageExtent = { region.mWidth, region.mHeight, 1 },
        };
        vkCmdCopyBufferToImage(
            commands, mLentRun.mBuffer, image.getHandle(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

        image.transition(commands, Use::sCopyWrite, Use::sFragmentSample);
    }

    void GuiTextures::handOver()
    {
        assert(mLentSlot.isNone() && "a hand over with a lend outstanding");

        mBatch.defer();
    }

    void GuiTextures::finish()
    {
        assert(mLentSlot.isNone() && "a finish with a lend outstanding");

        // Two calls, because the batch's own submit carries what was handed over before it only
        // when there is something left in the batch to submit.
        mBatch.flush();
        mDevice.getPool().finishDeferred();
    }

    void GuiTextures::drop(const GuiSlot slot)
    {
        assert(holds(slot) && "a slot given back twice");

        // Kept on the batch rather than buried here, because a copy recorded against this image
        // may not have run, and the batch is what knows which submit it rides; and not flushed,
        // because that would put a round trip on every window that closes. The draw two frames
        // back that sampled it is before that submit either way.
        mBatch.keep(std::move(mEntries[slot.at()].mImage));
        mFree.free(RowIndex<struct GuiTextureRows>(slot.at()));

        // **The read-back buffer goes with the texture**, on the batch as the image does, which a copy recorded against
        // it may still ride: a slot nothing takes again held its last picture's bytes for the session.
        Copy& copy = mEntries[slot.at()].mCopy;
        copy.mBuffer.letGo(mBatch);
        copy.mRides = Copy::sNever;
    }

    void GuiTextures::readBackWith(const GuiSlot slot, const VkCommandBuffer commands)
    {
        assert(holds(slot) && "a read back of a slot nothing holds");

        const Image& image = mEntries[slot.at()].mImage;
        const VkDeviceSize bytes = image.getReadBytes();

        // Buried and not destroyed where it has to grow: a batch recorded against it may not have
        // run.
        Copy& copy = mEntries[slot.at()].mCopy;
        copy.mBuffer.ensure(bytes);

        recordImageRead(
            mDevice.getPool(), commands, image, Use::sFragmentSample, Use::sFragmentSample, copy.mBuffer.get());

        copy.mRides = mDevice.getTimeline().getNext();
    }

    bool GuiTextures::takeCopy(const GuiSlot slot, const std::span<std::uint8_t> into)
    {
        assert(holds(slot) && "a copy of a slot nothing holds");

        const Copy& copy = mEntries[slot.at()].mCopy;
        if (copy.mRides == Copy::sNever || !mDevice.getTimeline().hasFinished(copy.mRides))
            return false;

        const std::size_t bytes = std::min<std::size_t>(into.size(), copy.mBuffer.get().getSize());
        std::memcpy(into.data(), copy.mBuffer.get().map(), bytes);
        return true;
    }

    void GuiTextures::read(const GuiSlot slot, std::vector<std::uint8_t>& pixels)
    {
        assert(holds(slot) && "a read of a slot nothing holds");

        // The read back submits and waits for itself, and carries what is handed over here ahead of
        // its own copy — so the bytes it takes off the device are the ones just written.
        handOver();

        readImage(mDevice.getPool(), mEntries[slot.at()].mImage, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, pixels);
    }

    VkImageView GuiTextures::getView(const GuiSlot slot) const
    {
        assert(holds(slot) && "the view of a slot nothing holds");
        return mEntries[slot.at()].mImage.getView();
    }
}
