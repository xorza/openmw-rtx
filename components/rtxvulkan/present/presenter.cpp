#include "presenter.hpp"

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <SDL3/SDL_video.h>
#include <osg/Vec2i>
#include <volk.h>

#include <components/crashcatcher/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/misc/presentation.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>

#include "presenttarget.hpp"

namespace Rtx
{
    namespace
    {
        /// The window's size in pixels, which is not the size it was asked for on a scaled display.
        VkExtent2D drawableSize(SDL_Window* window)
        {
            std::int32_t width = 0;
            std::int32_t height = 0;
            SDL_GetWindowSizeInPixels(window, &width, &height);
            return VkExtent2D{ static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height) };
        }
    }

    Presenter::Presenter(const Device& device, std::unique_ptr<Surface> surface, SDL_Window* window,
        const VerticalSync verticalSync, const bool hdr)
        : mDevice(device)
        , mWindow(window)
        , mDisplay(readHdrDisplay(window))
        , mAsked(drawableSize(window))
        , mSurface(std::move(surface))
        , mSwapchain(device, *mSurface, mAsked, verticalSync, hdr ? mDisplay : std::nullopt)
    {
        try
        {
            makeImageSync();
            readyHdrEncode();
        }
        catch (...)
        {
            // A constructor that throws gets no destructor. The swapchain and the surface go as
            // members do; what is left is the wait before the sync objects go.
            destroy();
            throw;
        }
    }

    Presenter::~Presenter()
    {
        destroy();
    }

    void Presenter::destroy()
    {
        // Through `tearDown`, because this runs from a destructor and from the `catch` that tidies
        // up after a constructor that failed, and throwing out of either is `std::terminate`.
        tearDown(
            "the device would not finish before the presenter was taken apart", [&] { mDevice.getPool().waitIdle(); });

        // Before the swapchain and the surface, which go after this as members, in that order.
        releaseImageSync();
    }

    void Presenter::releaseImageSync()
    {
        // Waited before the semaphores they guard go. A present holds its wait semaphore until
        // the presentation engine is done, and only these say when that is: the device-idle the
        // caller owes proves the queue is empty and nothing more.
        for (SwapImage& image : mImages)
            if (image.mPresented.has_value())
                image.mPresented->settle(mDevice, "the presentation engine letting go of an image");

        // Given back to the pool, which is what lets the rebuild take a fresh set: one kept here
        // per resize or vsync change would be a few dozen sets over a window's life.
        mCommands = LentCommands();

        mAcquiring.clear();
        mImages.clear();
    }

    void Presenter::makeImageSync()
    {
        const std::uint32_t images = mSwapchain.getImageCount();

        // Made again rather than reused, because a slot can arrive here signalled with nothing
        // left to wait it: a suboptimal acquire hands back both an image and a signal, and it is the
        // present after it that reports the swapchain stale. Destroying the semaphore is what clears
        // that signal, and `releaseImageSync`, run before this, is where it happens.
        mAcquiring.resize(images);
        for (Acquisition& acquisition : mAcquiring)
            acquisition.mSemaphore = makeSemaphore(mDevice.getGraveyard());
        mAcquisition = 0;

        // A blit stamp of nought, which the timeline has passed: no image has been blitted onto
        // yet.
        mCommands = mDevice.getPool().lend(images);
        mImages.resize(images);
        for (std::uint32_t index = 0; index < images; ++index)
        {
            SwapImage& image = mImages[index];
            image.mRendered = makeSemaphore(mDevice.getGraveyard());
            image.mBlitOn = 0;
            if (mDevice.getLogical().hasPresentFences())
                image.mPresented.emplace(mDevice);
        }
    }

    void Presenter::readyHdrEncode()
    {
        if (getHdr().has_value() && !mHdrEncode.has_value())
            mHdrEncode.emplace(mDevice);
    }

    void Presenter::readDisplay()
    {
        const std::optional<HdrDisplay> now = readHdrDisplay(mWindow);
        if (now == mDisplay)
            return;
        mDisplay = now;
        if (mFit != Fit::Lost && !mSwapchain.refreshFormats())
            surfaceLost();
    }

    bool Presenter::wantsResize(const VkExtent2D extent)
    {
        // Whatever the extent: a lost surface is made again by the rebuild alone.
        if (mFit == Fit::Lost)
            return true;
        if (mFit == Fit::Matches && extent.width == mAsked.width && extent.height == mAsked.height)
            return false;

        switch (mSwapchain.getSurfaceState())
        {
            case SurfaceState::Shown:
                return true;
            case SurfaceState::Hidden:
                // A window that is not on screen is left alone. Its surface reports no extent, a
                // swapchain of none is invalid usage, and rebuilding once a frame against a surface
                // that will not take one is a rebuild a minimised game would pay for as long as it
                // stayed minimised. The staleness stands, so the window coming back rebuilds then.
                mFit = Fit::Stale;
                return false;
            case SurfaceState::Lost:
                surfaceLost();
                return true;
        }
        return true;
    }

    void Presenter::rebuild(const VkExtent2D extent)
    {
        const Crash::NoteScope noted("rebuilding the swapchain at {}x{}{}", extent.width, extent.height,
            mFit == Fit::Lost ? " on a surface made again" : "");
        if (extent.width != mAsked.width || extent.height != mAsked.height)
            mSuboptimal = Suboptimal::None;
        mAsked = extent;
        if (mFit == Fit::Lost)
            remakeSurface(extent);
        else
            remake(extent);
        // A surface lost again on the way stays lost; a stale one matches the swapchain made.
        if (mFit == Fit::Stale)
            mFit = Fit::Matches;
    }

    void Presenter::suboptimal()
    {
        // **One rebuild an extent, and then the image as it is.** A driver that answers suboptimal
        // after a fresh rebuild at the same extent — Mesa's X11 copy path — would rebuild on every
        // frame, draining the queue each time, for a picture it shows all the same.
        if (mSuboptimal == Suboptimal::None)
        {
            mSuboptimal = Suboptimal::Rebuilt;
            mFit = Fit::Stale;
            return;
        }
        if (mSuboptimal == Suboptimal::Rebuilt)
        {
            mSuboptimal = Suboptimal::Said;
            Log(Debug::Info) << "Swapchain: the surface answers suboptimal after a rebuild at " << mAsked.width << "x"
                             << mAsked.height << ", and is shown as it is";
        }
    }

    void Presenter::surfaceLost()
    {
        if (mRemade)
            deviceFailed("the window's surface was lost again before a frame was shown on the one made after it");
        mFit = Fit::Lost;
    }

    void Presenter::remakeSurface(const VkExtent2D extent)
    {
        // The swapchain goes before its surface, which must outlive it, and no old swapchain is
        // handed to the new one, which cannot cross surfaces.
        mDevice.getPool().waitIdle();
        releaseImageSync();
        mSwapchain.release();
        mSurface->remake();
        const std::optional<bool> presents = mSurface->supports(
            mDevice.getLogical().getPhysicalDevice().getHandle(), mDevice.getLogical().getQueueFamily());
        if (!presents.value_or(true))
            deviceFailed("the device's queue does not present to the window's surface made again");
        Log(Debug::Warning) << "The window's surface was lost and was made again";

        mFit = Fit::Matches;
        mRemade = true;
        if (!mSwapchain.recreate(extent))
            surfaceLost();
        makeImageSync();
        readyHdrEncode();
    }

    void Presenter::remake(const VkExtent2D extent)
    {
        // The sync released between the idle and the recreate, because the present fences it waits
        // are the only word that the presentation engine is done with the old swapchain's images,
        // and destroying a swapchain with a present still reading one is invalid usage.
        mDevice.getPool().waitIdle();
        releaseImageSync();
        if (!mSwapchain.recreate(extent))
            surfaceLost();
        makeImageSync();
        readyHdrEncode();
    }

    std::optional<Presenter::Taken> Presenter::take()
    {
        if (mFit == Fit::Lost)
            return std::nullopt;

        // The window was hidden when the swapchain was last made, and the staleness carries the
        // rebuild to the frame it comes back on.
        if (!mSwapchain.isMade())
        {
            mFit = Fit::Stale;
            return std::nullopt;
        }

        const std::uint32_t slot = mAcquisition;
        Acquisition& acquisition = mAcquiring[slot];

        // A slot is free when its blit has run, and not when the call that queued it returned.
        // The blit waits the semaphore the acquire signalled, so until it runs both operations are
        // still pending on that semaphore and it may not be handed to another acquire.
        mDevice.getPool().waitFor(acquisition.mBlit, "the blit that last took this acquire semaphore");

        std::uint32_t index = 0;
        switch (mSwapchain.acquire(acquisition.mSemaphore.get(), index))
        {
            case Acquired::Image:
                break;
            case Acquired::Stale:
                mFit = Fit::Stale;
                return std::nullopt;
            case Acquired::NotYet:
                return std::nullopt;
            case Acquired::Lost:
                surfaceLost();
                return std::nullopt;
        }
        mAcquisition = (mAcquisition + 1) % static_cast<std::uint32_t>(mAcquiring.size());

        // This image may still be in the presentation engine's hands. Mailbox releases a frame
        // the moment a newer one replaces it, so an image can come back round before the present
        // that queued it has consumed its semaphore — the case a count of frames in flight does not
        // cover, because it counts frames rather than images.
        SwapImage& image = mImages[index];
        mDevice.getPool().waitFor(image.mBlitOn, "the blit that last wrote this image");

        // And the present itself, which is a different moment: the blit's value says the queue has
        // run the copy, and this says the compositor has let go of what it copied into. Without it
        // the semaphore below is signalled again while a present still waits on it.
        if (image.mPresented.has_value())
            image.mPresented->settle(mDevice, "the presentation engine letting go of this image");

        return Taken{ .mRecording = mDevice.getPool().begin(mCommands[index]), .mIndex = index, .mAcquisition = slot };
    }

    void Presenter::hand(Taken held, const Image& frame, const ImageUse& frameAt)
    {
        const std::uint32_t index = held.mIndex;
        Acquisition& acquisition = mAcquiring[held.mAcquisition];
        SwapImage& image = mImages[index];
        Recording& recording = held.mRecording;
        const VkCommandBuffer commands = recording.get();

        const VkExtent2D extent = mSwapchain.getExtent();
        const osg::Vec2i frameSize(
            static_cast<std::int32_t>(frame.getWidth()), static_cast<std::int32_t>(frame.getHeight()));
        const Misc::Presentation presentation = Misc::present(
            frameSize, osg::Vec2i(static_cast<std::int32_t>(extent.width), static_cast<std::int32_t>(extent.height)));
        const osg::Vec2i& origin = presentation.mShownOrigin;
        const osg::Vec2i& shown = presentation.mShownSize;

        // **Black beside a frame whose aspect is not the window's.** No clear where the frame covers
        // the whole image, because the blit writes every pixel of it.
        const bool letterboxed = shown != presentation.mDrawable;
        const VkImage presented = mSwapchain.getImage(index);
        const ImageUse firstWrite = letterboxed ? Use::sClearWrite : Use::sBlitWrite;
        // The source scope names the stage the acquire semaphore is waited at: a first scope of
        // `NONE` chains to no wait and the transition could run before the image is ours. Every
        // transfer stage, because the first write is the clear or the blit. The frame's own
        // transition is in the same batch, where it is not already where the blit reads it.
        Barriers taken(commands);
        taken.add(imageBarrier(presented, 0, 1,
            ImageUse{ VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0 }, firstWrite));
        if (frameAt != getFrameUse())
            frame.addTransition(taken, frameAt, getFrameUse());
        taken.flush();

        // Before the blit, which places and scales the frame in the display's own values either way.
        if (const std::optional<HdrDisplay>& display = getHdr(); display.has_value())
        {
            mHdrEncode->record(commands, frame, *display, mEncoded++);
            frame.transition(commands, Use::sComputeReadWrite, Use::sBlitRead);
        }

        if (letterboxed)
        {
            const VkClearColorValue black{};
            const VkImageSubresourceRange whole{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            vkCmdClearColorImage(commands, presented, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &whole);

            Barriers cleared(commands);
            cleared.add(imageBarrier(presented, 0, 1, Use::sClearWrite, Use::sBlitWrite));
            cleared.flush();
        }

        const VkImageBlit region{
            .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .srcOffsets = { {}, { frameSize.x(), frameSize.y(), 1 } },
            .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .dstOffsets = { { origin.x(), origin.y(), 0 }, { origin.x() + shown.x(), origin.y() + shown.y(), 1 } },
        };
        // Nearest where the frame is shown pixel for pixel, which copies it exactly; linear where it
        // is scaled, which a nearest scale turns into uneven rows and columns.
        const VkFilter filter = shown == frameSize ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
        vkCmdBlitImage(commands, frame.getHandle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, presented,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, filter);

        Barriers handed(commands);
        handed.add(imageBarrier(presented, 0, 1, Use::sBlitWrite, Use::sPresent));

        // Back where the next frame's passes expect to find it.
        frame.addTransition(handed, Use::sBlitRead, PresentTarget::sResting);
        handed.flush();

        // The pool's submit, so it signals the timeline and carries what was deferred ahead of the
        // blit — and waits the acquire and signals the present beside that.
        const VkSemaphoreSubmitInfo wait{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .semaphore = acquisition.mSemaphore.get(),
            .value = 0,
            .stageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            .deviceIndex = 0,
        };
        const VkSemaphoreSubmitInfo signal{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .pNext = nullptr,
            .semaphore = image.mRendered.get(),
            .value = 0,
            .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            .deviceIndex = 0,
        };
        const std::uint64_t blitted = std::move(recording).submit(
            std::span<const VkSemaphoreSubmitInfo>(&wait, 1), std::span<const VkSemaphoreSubmitInfo>(&signal, 1));

        acquisition.mBlit = blitted;
        image.mBlitOn = blitted;

        switch (mSwapchain.present(
            image.mRendered.get(), index, image.mPresented.has_value() ? &*image.mPresented : nullptr))
        {
            case Presented::Shown:
                mRemade = false;
                break;
            case Presented::Suboptimal:
                mRemade = false;
                suboptimal();
                break;
            case Presented::Stale:
                mFit = Fit::Stale;
                break;
            case Presented::Lost:
                surfaceLost();
                break;
        }
    }
}
