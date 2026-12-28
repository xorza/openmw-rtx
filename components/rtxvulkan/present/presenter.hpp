#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/renderer/verticalsync.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>

#include "hdrdisplay.hpp"
#include "hdrencodepass.hpp"
#include "presentfence.hpp"
#include "surface.hpp"
#include "swapchain.hpp"

struct SDL_Window;

namespace Rtx
{
    class Device;
    class Image;

    /// The surface, the swapchain, and everything that keeps a frame from overtaking the one in
    /// front of it: a semaphore per swapchain image and not per frame in flight, the timeline
    /// value of the last blit onto each image because mailbox hands one back before the
    /// presentation engine has finished with it, the sync objects rebuilt when a recreate returns
    /// a different image count, and a `waitIdle` before any of them are destroyed. The renderer
    /// never draws into a swapchain image: it blits, because the format a surface offers is not
    /// one a compute shader may store to.
    class Presenter
    {
    public:
        /// Throws `Unsupported` where the surface or the swapchain will not come up. The blit is a
        /// submit of the device's pool like any other, so it signals the timeline and carries what
        /// was deferred ahead of it; one that did not could let the graveyard free what a deferred
        /// batch names before it ran.
        /// @param surface the window's, which the device was chosen to present to: this one's from
        ///        here on, which a rebuild makes again where it was lost.
        /// @param hdr as `followDisplay` takes it.
        Presenter(const Device& device, std::unique_ptr<Surface> surface, SDL_Window* window, VerticalSync verticalSync,
            bool hdr);
        ~Presenter();

        /// Blits `frame` onto the next swapchain image where `Misc::present` places it, black beside
        /// it, and queues it, rewritten in place for the display first where the swapchain is HDR10's: taken in
        /// `frameAt`, the use `first` leaves it in, and left in `PresentTarget::sResting`. A surface that no longer
        /// matches the window is not an error: the swapchain is marked stale, the one record of it, and `wantsResize`
        /// answers yes.
        ///
        /// `first` records into the blit's own command buffer, ahead of the blit, so what draws
        /// `frame` goes in the one submit with what shows it. It is handed the open buffer, and
        /// called only where an image was taken. It may leave `frame` where the present reads it,
        /// `getFrameUse`, which saves the present a barrier of its own.
        ///
        /// @return whether an image was taken. Where none was, nothing was recorded and **nothing submitted**: what
        ///         the caller deferred for this submit still waits for one, which is the caller's to make.
        template <class First>
        [[nodiscard]] bool present(const Image& frame, const ImageUse& frameAt, First&& first)
        {
            std::optional<Taken> taken = take();
            if (!taken.has_value())
                return false;

            first(taken->mRecording.get());
            hand(std::move(*taken), frame, frameAt);
            return true;
        }

        /// Where a present first meets the frame: the blit's read, or the rewrite's ahead of it.
        const ImageUse& getFrameUse() const { return getHdr().has_value() ? Use::sComputeReadWrite : Use::sBlitRead; }

        /// The display a frame is encoded for, or nothing for SDR (`Swapchain::getHdr`).
        const std::optional<HdrDisplay>& getHdr() const { return mSwapchain.getHdr(); }

        /// Whether the window stands on a display that shows HDR, and its surface takes it, as `followDisplay` last
        /// found them.
        bool offersHdr() const { return mDisplay.has_value() && mSwapchain.offersHdr(); }

        /// Reads the display the window stands on now, which a move, a brightness slider and the system's HDR switch
        /// each change, and presents for it where `hdr` asks HDR. Cheap where nothing changed, so asked every frame;
        /// a change of format rebuilds the swapchain, and `beforeRebuild` runs first as `setVerticalSync` says.
        template <class BeforeRebuild>
        void followDisplay(const bool hdr, BeforeRebuild&& beforeRebuild)
        {
            readDisplay();
            const std::optional<HdrDisplay> wanted = hdr && offersHdr() ? mDisplay : std::nullopt;
            // A lost surface has its format chosen by the rebuild that makes it again, and is followed after it.
            if (mFit == Fit::Lost || wanted == getHdr() || !mSwapchain.setHdr(wanted))
                return;

            beforeRebuild();
            remake(mAsked);
        }

        /// Holds the next frame's input to two presents behind the screen (`Swapchain::awaitLatency`),
        /// on a swapchain that stands.
        void awaitLatency()
        {
            if (mFit != Fit::Lost)
                mSwapchain.awaitLatency();
        }

        /// Whether the swapchain has to be remade to show `extent`, or the surface with it where the
        /// window system lost it. Split from `rebuild` because a rebuild frees the command buffers a
        /// handed-over batch may be sitting beside, so the caller drains first, and that drain costs
        /// more than the rebuild it guards. Not const, because a hidden window takes no swapchain
        /// and the staleness carries the rebuild to the frame the window comes back on.
        bool wantsResize(VkExtent2D extent);

        /// Remakes the swapchain at `extent`, unconditionally, and the surface first where it was
        /// lost. Waits for everything in flight, so it is a stall by construction — ask
        /// `wantsResize` first.
        void rebuild(VkExtent2D extent);

        /// What a lost surface does, wherever the swapchain met it: no image is taken until
        /// `rebuild` made the surface again. A surface lost again before one present showed on it
        /// ends the process through `deviceFailed`, since a driver that loses each new surface would
        /// hold the game in a rebuild every frame. Public for a test, which cannot lose a surface for
        /// real.
        void surfaceLost();

        /// What a suboptimal present does: the swapchain is rebuilt once at the extent asked, and a
        /// present suboptimal after that rebuild is shown as it is, said once in the log. Public
        /// for a test, which cannot make a surface answer suboptimal.
        void suboptimal();

        /// Says how the presented image should meet the refresh, rebuilding only where that changes
        /// the mode the surface will actually run in, and answers whether it rebuilt. A rebuild frees
        /// what `wantsResize` says one frees, so `beforeRebuild` runs first there and nowhere else:
        /// a caller's drain of a handed-over batch. Not `rebuild`, because that clears a staleness a
        /// window that changed size meanwhile still owes.
        template <class BeforeRebuild>
        bool setVerticalSync(VerticalSync mode, BeforeRebuild&& beforeRebuild)
        {
            // A lost surface takes the setting with the rebuild that makes it again.
            if (!mSwapchain.setVerticalSync(mode) || mFit == Fit::Lost)
                return false;

            beforeRebuild();
            remake(mAsked);
            return true;
        }

    private:
        /// A swapchain image taken for a present, and the blit's command buffer open on it.
        struct Taken
        {
            Recording mRecording;
            std::uint32_t mIndex;
            std::uint32_t mAcquisition;
        };

        /// Takes the next acquire slot and swapchain image once both are free, and opens the image's
        /// command buffer; nothing where the swapchain no longer matches the window.
        std::optional<Taken> take();

        /// Records the blit of `frame` into what `take` opened, submits it and queues the present.
        void hand(Taken held, const Image& frame, const ImageUse& frameAt);

        /// Two semaphores and one command buffer per swapchain image, and a present fence where the
        /// device offers one, for the swapchain as it now stands. `releaseImageSync` comes first.
        void makeImageSync();

        /// Destroys what `makeImageSync` made. The caller owes the `waitIdle` before it, and a
        /// swapchain it guards stays up until this returns.
        void releaseImageSync();

        void destroy();

        /// Remakes the swapchain at `extent` with the sync objects that hang off it. Waits for
        /// everything in flight first.
        void remake(VkExtent2D extent);

        /// Makes the surface again, and the swapchain and the sync objects on it at `extent`.
        /// Waits for everything in flight first.
        void remakeSurface(VkExtent2D extent);

        /// Asks SDL for the window's display, and the surface what it takes where that changed.
        void readDisplay();

        /// Makes what the swapchain as it now stands is presented through: `makeImageSync`'s, and the rewrite's pass
        /// for the first in HDR10, here where the device stands idle, so no frame waits for it.
        void readySwapchain();

        const Device& mDevice;
        SDL_Window* mWindow;

        /// The display the window stands on where it shows HDR, whatever is asked of it.
        std::optional<HdrDisplay> mDisplay;

        /// Made with the first swapchain in HDR10 (`readySwapchain`) and kept.
        std::optional<HdrEncodePass> mHdrEncode;

        /// How many frames were rewritten for the display, which turns their dither.
        std::uint32_t mEncoded = 0;

        /// The extent the swapchain was last made for, as the window asked and not as the surface
        /// granted: a surface that fixes or clamps its own extent grants another, and compared with
        /// that, every frame the two differed waited the device idle and made the swapchain again.
        VkExtent2D mAsked;

        /// What the swapchain is made on, and outlives it: this one's alone, which a rebuild makes
        /// again where it was lost.
        std::unique_ptr<Surface> mSurface;
        Swapchain mSwapchain;

        /// What an acquire signals and the blit behind it waits.
        struct Acquisition
        {
            Semaphore mSemaphore;

            /// What the blit that took this slot signalled on the timeline, or nought until
            /// something takes it.
            std::uint64_t mBlit = 0;
        };

        /// One per swapchain image, taken in turn and never indexed by the image, which an acquire
        /// cannot be keyed on. The acquire's signal stays pending until the blit that waits it has
        /// run, behind a whole frame of tracing, so one semaphore for every acquire is
        /// `VUID-vkAcquireNextImageKHR-semaphore-01779`. A slot comes free when the timeline has
        /// passed its blit.
        std::vector<Acquisition> mAcquiring;

        /// Which slot the next acquire takes.
        std::uint32_t mAcquisition = 0;

        /// What one swapchain image is presented through.
        struct SwapImage
        {
            /// Signalled by the blit and waited by the present. Per image and not one: a present
            /// may still be reading the semaphore a frame signalled, and there is no fence that says
            /// when it stopped.
            Semaphore mRendered;

            /// What the last blit onto the image signalled on the timeline, so it is not written
            /// again while its present is still outstanding.
            std::uint64_t mBlitOn = 0;

            /// What the presentation engine signals when it has finished with the image, where the
            /// device offers one.
            std::optional<PresentFence> mPresented;
        };

        /// One per swapchain image, indexed by the image the acquire answered with.
        std::vector<SwapImage> mImages;

        /// The blits' buffers, one per swapchain image and indexed as `mImages` is. Out of the
        /// device's pool, which allows a buffer to be reset by beginning it again.
        LentCommands mCommands;

        /// How the swapchain stands to the window's surface since the last rebuild.
        enum class Fit : std::uint8_t
        {
            Matches,

            /// The surface stopped matching the window. An acquire or a present can fail at a size nothing asked to
            /// change, and a resize that only rebuilt when the extent differed would leave that one unrecoverable.
            Stale,

            /// The surface is lost: the one record of it, which `rebuild` answers by making it again.
            Lost,
        };
        Fit mFit = Fit::Matches;

        /// Whether the surface was made again and no present showed on it yet.
        bool mRemade = false;

        /// How far a suboptimal present at the extent asked went (`suboptimal`): none yet, one that rebuilt the
        /// swapchain, and one after it the log has said went on. Opened again by a new extent.
        enum class Suboptimal : std::uint8_t
        {
            None,
            Rebuilt,
            Said,
        };
        Suboptimal mSuboptimal = Suboptimal::None;
    };
}
