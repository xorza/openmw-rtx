#include "guidrawer.hpp"

#include <array>
#include <cassert>
#include <utility>
#include <vector>

#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>
#include <components/rtxvulkan/pipeline/graphicspipeline.hpp>
#include <components/rtxvulkan/present/presenter.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>

namespace Rtx
{
    GuiDrawer::GuiDrawer(const Device& device)
        : mDevice(device)
        , mTextures(device)
        // Lent once and recorded into again.
        , mSlots([&](FrameSlot) {
            return Slot{ .mCommands = device.getPool().lend(1),
                .mVertices = GrowableBuffer(
                    device.getMakers(), BufferKind::HostWritten, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, "gui vertices") };
        })
    {
    }

    void GuiDrawer::drawInto(const VkFormat format)
    {
        if (format == mFormat)
            return;
        mPass.emplace(mDevice, format);
        mFormat = format;
    }

    void GuiDrawer::prepare(std::span<const GuiVertex> vertices, std::span<const GuiBatch> batches)
    {
        // The interface prepared two prepares ago drew out of this slot, if anything drew it, and the vertices
        // carry the submit that bound them: that passed is what says they may be written over.
        mSlot = FrameSlot{ static_cast<std::uint32_t>(mPrepares++ % sFrameSlots) };
        Slot& slot = mSlots.at(mSlot);
        mDevice.getPool().awaitRead(slot.mVertices.get().getReadStamp(), "the interface prepared two draws ago");

        // The picture first, over the whole of what is shown and replacing it, and the interface's
        // own vertices after it. White, so the draw hands the picture on as it is.
        constexpr std::uint32_t sWhite = 0xFFFFFFFFu;
        const std::array<GuiVertex, 6> backdrop{
            GuiVertex{ -1.0f, 1.0f, 0.0f, sWhite, 0.0f, 0.0f },
            GuiVertex{ -1.0f, -1.0f, 0.0f, sWhite, 0.0f, 1.0f },
            GuiVertex{ 1.0f, -1.0f, 0.0f, sWhite, 1.0f, 1.0f },
            GuiVertex{ -1.0f, 1.0f, 0.0f, sWhite, 0.0f, 0.0f },
            GuiVertex{ 1.0f, -1.0f, 0.0f, sWhite, 1.0f, 1.0f },
            GuiVertex{ 1.0f, 1.0f, 0.0f, sWhite, 1.0f, 0.0f },
        };
        const auto first = static_cast<std::uint32_t>(backdrop.size());

        // Through a batch of their own, deferred ahead of the submit that draws them: the present's,
        // or the interface's own where nothing presents.
        slot.mVertices.ensure(std::span(backdrop).size_bytes() + vertices.size_bytes());
        Batch written(mDevice.getPool());
        Uploads uploads(written);
        uploads.write(slot.mVertices.get(), 0, std::span<const GuiVertex>(backdrop));
        uploads.write(slot.mVertices.get(), std::span(backdrop).size_bytes(), vertices);
        uploads.order();
        written.defer();

        mDraws.clear();
        mDraws.reserve(batches.size() + 1);
        // The picture's view is filled in as the draw is recorded, against the picture it is
        // recorded over: a target remade between the two would leave a view of an image gone.
        mDraws.push_back(GuiDraw{ .mTexture = VK_NULL_HANDLE,
            .mFirstVertex = 0,
            .mVertexCount = first,
            .mBlend = Blend::None,
            .mSource = AlphaForm::Straight,
            .mLayout = VK_IMAGE_LAYOUT_GENERAL });
        // Every upload recorded so far goes ahead of the submit that draws, before a view of what it wrote is read.
        mTextures.handOver();
        for (const GuiBatch& batch : batches)
        {
            // A slot nothing holds would be a null descriptor, which is undefined and not blank.
            assert(mTextures.holds(batch.mTexture) && "a batch names a texture this renderer does not hold");
            mDraws.push_back(GuiDraw{ mTextures.getView(batch.mTexture), first + batch.mFirstVertex, batch.mVertexCount,
                batch.mBlend == GuiBlend::Additive ? Blend::Additive : Blend::Over,
                mTextures.alphaOf(batch.mTexture) });
        }

        mPrepared = true;
    }

    void GuiDrawer::record(
        const VkCommandBuffer commands, const Image& picture, const Image& shown, const ImageUse& shownAfter)
    {
        assert(mPrepared && "an interface recorded that was never prepared");
        assert(mPass.has_value() && "an interface drawn into nobody said what");
        const Slot& slot = mSlots.at(mSlot);

        mDraws.front().mTexture = picture.getView();
        Barriers drawing(commands);
        picture.addTransition(drawing, PresentTarget::sResting, Use::sFragmentGeneralSample);
        shown.addTransition(drawing, Use::sUndefined, Use::sColourAttachment);
        drawing.flush();
        mPass->record(commands, shown, slot.mVertices.get(), mDraws);

        Barriers rested(commands);
        picture.addTransition(rested, Use::sFragmentGeneralSample, PresentTarget::sResting);
        shown.addTransition(rested, Use::sColourAttachment, shownAfter);
        rested.flush();

        mPrepared = false;
    }

    void GuiDrawer::present(Presenter& presenter, const Image& picture, const Image& shown)
    {
        // **Left where the present reads it**, so the draw's last barrier is the one the present needs.
        const ImageUse& read = presenter.getFrameUse();
        const bool presented = presenter.present(
            shown, read, [&](const VkCommandBuffer commands) { record(commands, picture, shown, read); });
        if (!presented)
            submit(picture, shown);
    }

    void GuiDrawer::submit(const Image& picture, const Image& shown)
    {
        Recording recording = mDevice.getPool().begin(mSlots.at(mSlot).mCommands[0]);
        record(recording.get(), picture, shown, PresentTarget::sResting);
        std::move(recording).submit();
    }
}
