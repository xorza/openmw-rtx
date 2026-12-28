#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/renderer/denoiserimage.hpp>
#include <components/rtxvulkan/denoise/denoisehistory.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imagearena.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/frame/rendererfilter.hpp>
#include <components/rtxvulkan/frame/tracepast.hpp>

#include "chainshape.hpp"
#include "fogvolume.hpp"
#include "spritebin.hpp"

namespace Rtx::Testing
{
    class RendererProbe;
}

namespace Rtx
{
    class Device;
    struct TracePasses;
    struct TraceRecording;
    struct TraceResult;
    struct VisibilityInputs;

    /// Everything one camera's trace writes, at one extent — one chain however many cameras have
    /// one, so a barrier cannot go missing from a second copy. What differs between two of these
    /// is what the caller hands in: the extent, and whether a trace fills it or a corner of it.
    /// What becomes of a finished picture — the frame's presented pair, a picture's byte
    /// target — is not here.
    class TraceChain
    {
    public:
        /// Nothing has an extent until `resize` is called. Its images are the frame's targets (`MemoryUse::Frame`),
        /// made again only once the device drained what read the last.
        ///
        /// @param passes what the chain traces with, which outlives it.
        /// @param bins how many sprite bins the chain keeps, `TraceRecording::mBinSlot` picking one: one per frame in
        ///        flight for the world's, and one for the pictures', where one is enough because the pictures' batches
        ///        stand in queue order and a bin's tables are written on the device alone (`SpriteBin`).
        TraceChain(const Device& device, const TracePasses& passes, std::uint32_t bins);

        /// What a chain of `shape` takes of the device's memory, the running sum apart, and the
        /// images its arena holds apart: the filter's histories, held surfaces and the pane filter's tracks
        /// only where its filter runs, and the upscaler's masks only where the trace writes them
        /// (`ChannelKeeping`).
        static VkDeviceSize bytesAt(const Device& device, const ChainShape& shape);

        /// The images a chain of `shape` uses inside one stretch of a frame, which an arena places
        /// (`ImageArena`): the trace's stage images for `bounceRays` bounce rays, the denoiser's
        /// scratch where its filter runs, then the canvas the display lays the puffs over, at
        /// its radiance's format, appended to `into`. `resize` takes them in this order.
        static void declareShared(const ChainShape& shape, std::uint32_t bounceRays, std::vector<ArenaImage>& into);

        /// How many images `declareShared` declares under `filter`.
        static std::size_t getSharedCount(RendererFilter filter);

        /// What the running sum at this extent takes, which only a trace that averages makes.
        static VkDeviceSize sumBytesAt(const Device& device, std::uint32_t width, std::uint32_t height);

        /// Builds the chain of `shape`, with the images `declareShared` declared as `shared` placed them; where it
        /// stands, only takes them again, since an arena is made again whenever anything it holds moves. A chain
        /// that stands is asked of its own shape: its owner decides what moved, and lets go of a chain that did
        /// (`FrameTracer::Moves`).
        void resize(const ChainShape& shape, const ArenaRun& shared);

        /// Lets every image go, until the next `resize`.
        void release();

        /// What the chain was built of: the extent a dispatch over the whole of an image covers, and whether the
        /// renderer's filter can run on it. Of no extent until the first `resize`.
        const ChainShape& getShape() const { return mShape; }

        /// Whether the images exist, which is the same question as whether the extent is set.
        bool isBuilt() const { return mChannels.has_value(); }

        /// Whether a picture this big fits what is built: a smaller picture uses a corner of a larger
        /// one's images.
        bool holds(const VkExtent2D picture) const
        {
            return isBuilt() && picture.width <= mShape.mExtent.width && picture.height <= mShape.mExtent.height;
        }

        /// The frame: one picture in linear radiance, before anything upscales it and before the
        /// display curve, in its own order, which the channels are not (`storedOf`): what the
        /// composite or the cascade's last level wrote.
        const Image& getColour() const { return mComposed; }

        /// What the trace writes and the composite reads: one picture's light, still in pieces.
        const GBuffer& getChannels() const { return *mChannels; }

        /// What the last `record`'s denoisers wrote, null where a filter did not run on it
        /// (`DenoiseHistory::written`), and every one null where the chain holds no filter.
        void denoiserWritten(std::array<const Image*, sDenoiserImageCount>& into) const;

        /// Records one camera's whole trace, from the discards it opens with to the barrier after
        /// the composite, and hands back what the display reads of it. What the caller keeps is
        /// what a frame has and a picture has not — the frame ring, the upscaler, the lens, the
        /// measured exposure and the display curve.
        TraceResult record(VkCommandBuffer commands, const TraceRecording& what);

        /// Lets go of the running total, which a new scene or a new size has no use for: a sum over
        /// one scene means nothing over the next. The first frame that averages makes another.
        void dropSum() { mSum = Image(); }

    private:
        /// What a test resets between tests and a game never does (`Testing::RendererProbe::forgetSpriteLists`).
        friend class Testing::RendererProbe;

        const Device& mDevice;
        const TracePasses& mPasses;

        ChainShape mShape{};

        std::optional<GBuffer> mChannels;
        std::optional<FogVolume> mFogVolume;

        /// The frame in its own order, `getColour`.
        Image mComposed;

        /// What the display lays the puffs over in place of `mComposed` (`TraceResult::mCanvas`),
        /// one image of the chain's arena.
        ArenaRun mCanvas;

        /// The sprite bins — `TraceRecording::mBinSlot` picks — so the frame behind keeps the
        /// tables its trace reads while this frame's bin writes its own. Made once, at the count the
        /// chain was made with.
        std::vector<SpriteBin> mBins;

        /// What the shared denoising passes keep of this camera, at the extent: none where the
        /// renderer's filter cannot run (`RendererFilter::Absent`).
        std::optional<DenoiseHistory> mDenoise;

        /// The running sum a reference is built out of, empty until a trace averages. Not a history
        /// and nothing here reprojects: a plain per-pixel total over however many frames the caller
        /// asked to average. Whether it exists is also whether anything has written it, because the
        /// trace that makes one fills it.
        Image mSum;
    };
}
