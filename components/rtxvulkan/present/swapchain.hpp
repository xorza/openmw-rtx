#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <volk.h>

#include <components/rtx/renderer/verticalsync.hpp>
#include <components/rtxvulkan/device/lifetime/owned.hpp>

#include "hdrdisplay.hpp"
#include "presentids.hpp"

namespace Rtx
{
    /// The format a swapchain is made in, of what the surface offers: a plain unsigned-normalised
    /// one in the sRGB colour space, or the first where none is. Throws `Unsupported` where the
    /// surface offers none.
    VkSurfaceFormatKHR chooseSurfaceFormat(std::span<const VkSurfaceFormatKHR> formats);

    /// What an HDR10 picture is presented in: ten bits a channel, Rec. 2020 under PQ. **The one layout of the ten
    /// bits every device can blit into**, by the specification's "Required Format Support"; the other,
    /// `A2R10G10B10`, a device may present and not blit into, and no surface was seen that offers it alone.
    inline constexpr VkSurfaceFormatKHR sHdr10Format{ VK_FORMAT_A2B10G10R10_UNORM_PACK32,
        VK_COLOR_SPACE_HDR10_ST2084_EXT };

    /// Whether `formats` holds `sHdr10Format`, which an instance hears of only with
    /// `VK_EXT_swapchain_colorspace` enabled.
    bool offersHdr10(std::span<const VkSurfaceFormatKHR> formats);

    /// What a swapchain tells the display of the pictures it presents: Rec. 709's colours, which is all this renderer
    /// makes, up to the display's own peak, so that nothing maps the picture down a second time.
    VkHdrMetadataEXT hdrMetadataOf(const HdrDisplay& display);

    /// The present mode `mode` asks for, of `modes`: `Off` is mailbox and not immediate, because
    /// what a player turning vsync off reaches for is latency and not a torn frame, and immediate
    /// stands behind it for a surface with no mailbox; `Adaptive` is FIFO that tears when a frame
    /// misses its refresh, as the rasterizer's does through SDL; `On` is FIFO, which every surface
    /// has, and FIFO ends every list.
    VkPresentModeKHR presentModeFor(std::span<const VkPresentModeKHR> modes, VerticalSync mode);

    class Device;
    class PresentFence;
    class Surface;

    /// What an acquire came to.
    enum class Acquired
    {
        /// An image, and the semaphore will be signalled.
        Image,

        /// The swapchain no longer matches the window and must be recreated — which a resize, a
        /// monitor change or a compositor restart all cause, and none of which is an error.
        Stale,

        /// No image within the wait, and the semaphore untouched: a compositor that stops handing
        /// images back to a window it does not show holds an acquire for as long as the window stays
        /// hidden. The frame goes unshown and the next one asks again.
        NotYet,

        /// The surface is lost and has to be made again from the window: the display it stood on
        /// went away, or the window system took it back.
        Lost,
    };

    /// What the surface says of the window.
    enum class SurfaceState
    {
        /// It has an extent, and a swapchain can stand on it.
        Shown,

        /// It has no extent, which is what a minimised window reports.
        Hidden,

        /// As `Acquired::Lost`.
        Lost,
    };

    /// What a present came to.
    enum class Presented
    {
        Shown,

        /// Shown, and the surface no longer matches the swapchain exactly
        /// (`VK_SUBOPTIMAL_KHR`): a rebuild would fit it better, and the image is on the screen.
        Suboptimal,

        /// As `Acquired::Stale`.
        Stale,

        /// As `Acquired::Lost`.
        Lost,
    };

    /// The images the window presents, and the two calls that hand them back and forth. The
    /// renderer renders into an image of its own and blits, because the format a surface offers is
    /// not one a compute shader may store to.
    class Swapchain
    {
    public:
        /// @param surface what the images are presented to, which outlives this.
        /// @param hdr as `setHdr` takes it.
        Swapchain(const Device& device, const Surface& surface, VkExtent2D extent, VerticalSync verticalSync,
            const std::optional<HdrDisplay>& hdr);

        /// Takes the next image into `index` where the answer is `Image`.
        Acquired acquire(VkSemaphore ready, std::uint32_t& index);

        /// Hands the image back.
        /// @param presented signalled when the presentation engine has finished with the image, and
        ///        told whether this present owes it, or null where the device offers no such fence.
        Presented present(VkSemaphore finished, std::uint32_t index, PresentFence* presented);

        /// Waits until the present two before the next frame's is on the screen, where the device
        /// offers the wait and the images meet the refresh: DXVK's maximum frame latency of two,
        /// asked before the frame's input. Under FIFO nothing else bounds the presents queued, and
        /// each is a frame of the player's input shown late. A present the screen never shows (a
        /// window the compositor hid) is waited a tenth of a second once, and not again.
        void awaitLatency();

        /// Rebuilds at a new size, and answers false where the surface is lost and nothing stands.
        /// The caller must have waited for every frame still in flight.
        ///
        /// **The format and the present mode are chosen again of what the surface offers now**: another surface
        /// offers others, and one the system's HDR switch was turned off under may take HDR10 no more.
        [[nodiscard]] bool recreate(VkExtent2D extent);

        /// Lets the swapchain go, which a surface made again needs first. The caller must have
        /// waited for every frame still in flight.
        void release();

        /// Whether the swapchain stands. **A surface with no extent takes none**: a minimised window
        /// on Win32 reports nought as its every bound, and an `imageExtent` outside them is invalid
        /// usage, so nothing is made until a rebuild finds the window back.
        bool isMade() const { return !mImages.empty(); }

        /// Asked of the surface and not of this, because what this holds is the size it was last
        /// built at: a window minimised after that still reports its old extent here and none there.
        SurfaceState getSurfaceState() const;

        /// Says how the presented image should meet the refresh, and answers whether that changed
        /// the present mode, which is what says a rebuild is owed. A setting and not a mode,
        /// because two settings collapse onto one mode where a driver is missing the other.
        bool setVerticalSync(VerticalSync mode);

        /// Says what display to present HDR10 for, or nothing for sRGB, and answers whether that changed the format,
        /// which is what says a rebuild is owed. Nothing where the surface offers no HDR10. A display of another
        /// white or peak alone is told to the images as they stand.
        bool setHdr(const std::optional<HdrDisplay>& display);

        /// What the images are presented in HDR10 for, or nothing where they are in sRGB: what a frame is encoded by.
        const std::optional<HdrDisplay>& getHdr() const { return mHdr; }

        /// Whether the surface takes HDR10, as it said when last asked.
        bool offersHdr() const { return offersHdr10(mFormats); }

        /// Asks the surface what formats it takes, which a system can change under it with its HDR switch, and
        /// answers false where it is lost.
        [[nodiscard]] bool refreshFormats();

        VkExtent2D getExtent() const { return mExtent; }
        VkImage getImage(std::uint32_t index) const { return mImages[index]; }
        std::uint32_t getImageCount() const { return static_cast<std::uint32_t>(mImages.size()); }

    private:
        /// False where the surface is lost.
        [[nodiscard]] bool create(VkExtent2D extent, std::string_view why);

        /// The format and the present mode, from what the surface offers; false where it is lost.
        [[nodiscard]] bool choose();

        /// Sets the format `mHdr` asks of what the surface offers, and drops `mHdr` where it offers no HDR10.
        void chooseFormat();

        /// Tells the images what `mHdr` shows, where the device can.
        void describeHdr() const;

        const Device& mDevice;
        const Surface& mSurface;
        /// Immediate, for the reason `Immediate` gives: remade only with the device idle, and its
        /// surface goes before the device's graveyard does.
        Immediate<VkSwapchainKHR, vkDestroySwapchainKHR> mHandle;
        VkSurfaceFormatKHR mFormat{};
        std::optional<HdrDisplay> mHdr;
        VkPresentModeKHR mPresentMode = VK_PRESENT_MODE_FIFO_KHR;

        /// What the surface offers, asked as the swapchain is made, so that `setVerticalSync` asks it
        /// nothing: a setting can change while the surface is lost, which answers no question.
        std::vector<VkPresentModeKHR> mPresentModes;
        std::vector<VkSurfaceFormatKHR> mFormats;

        VerticalSync mVerticalSync;
        VkExtent2D mExtent{};
        std::vector<VkImage> mImages;

        /// The handle's own, so they start again with it.
        PresentIds mIds;
    };
}
