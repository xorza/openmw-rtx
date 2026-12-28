#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/descriptorsets.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imagearena.hpp>
#include <components/rtxvulkan/shaders/shared/fields.h>

#include "rendererfilter.hpp"
#include "tracepast.hpp"

namespace Rtx
{
    class Device;

    /// What the radiance channels, and the frame composed from them, are made of at a width:
    /// `Rtx::RadianceWidth` carries the argument for each.
    constexpr VkFormat radianceFormat(const RadianceWidth width)
    {
        return width == RadianceWidth::Summed ? toVulkanFormat(GBUFFER_RADIANCE_SUMMED)
                                              : toVulkanFormat(GBUFFER_RADIANCE_SHOWN);
    }

    /// Whether the trace stores `channel` in the pixel's checkerboard field: `channelInFields`.
    constexpr bool storedInFields(const Channel channel)
    {
        return Shaders::channelInFields(indexOf(channel));
    }

    /// How wide `channel`'s image is for a frame `width` wide: both fields' halves where it is stored
    /// in fields (`storedWidth`), and the frame's own width where not, which a pass after the trace
    /// samples by a coordinate relative to it.
    constexpr std::uint32_t channelWidth(const Channel channel, const std::uint32_t width)
    {
        return storedInFields(channel) ? Shaders::storedWidth(width) : width;
    }

    /// What a trace writes of the channels only some traces need, every other channel being written
    /// by every trace: the puffs' layer where a puff can be met (`VisibilityConstants::mPuffsInFrame`),
    /// the fill where a bounce is traced, and the lobe's light and albedo where the scene places a
    /// material that wears a map (`VisibilityConstants::mLobed`), the only way a surface has a lobe.
    struct ChannelWrites
    {
        bool mPuffs = true;
        bool mFill = true;
        bool mLobe = true;

        bool writes(Channel channel) const;
    };

    /// Which of the channels only some readers read a G-buffer keeps whole, the rest a texel wide: the
    /// readers a chain has are known where it is made or resized, and a channel nothing will read is
    /// memory nothing needs.
    struct ChannelKeeping
    {
        /// Whether a trace keeps what it leaves for the next to read.
        TracePast mPast = TracePast::Dropped;

        /// Whether the renderer's filter can run: the frame before's surfaces (`GBuffer::getHeld`) are
        /// kept where it can and the past is kept, and the nearest layer's surface and motion
        /// (`CHANNEL_PANE_SURFACE`, `CHANNEL_PANE_MOTION`), which the pane filter alone reads, wherever it
        /// can.
        RendererFilter mFilter = RendererFilter::Runs;

        /// Whether the upscaler reads the masks the trace writes (`CHANNEL_UPSCALE_MASKS`): FSR's, and a
        /// texel wide under one that reads none.
        UpscaleMasks mMasks = UpscaleMasks::Written;

        /// Whether `channel` is kept at the frame's extent, and not a texel wide.
        bool keepsWhole(Channel channel) const;

        /// Whether the frame before's surfaces are kept beside this frame's.
        bool keepsHeld() const { return mPast == TracePast::Kept && mFilter == RendererFilter::Runs; }
    };

    /// What the trace leaves behind, before anything has decided what the picture looks like. One
    /// bounce per pixel is noisy and only a blur over the light alone removes noise without
    /// removing detail, so the light stays separate from the surface it landed on until the
    /// composite puts them back together, over the direct channel:
    ///
    ///     colour = direct + albedo * filter(indirect * transmittance)
    ///
    /// The composite writes the frame in its own order into an image of the chain's
    /// (`TraceChain::getColour`), since the channels the denoiser reads are stored in fields
    /// (`storedInFields`).
    class GBuffer
    {
    public:
        /// The first stage image's binding, and how many there are: every binding past the channels' end
        /// but the tile lists (`Shaders::isStageImage`).
        static constexpr std::uint32_t sFirstStage = Shaders::STAGE_RECORD;
        static constexpr std::size_t sStageImages = Shaders::CHANNEL_SET_BINDINGS - Shaders::STAGE_RECORD - 1;

        /// @param radiance how wide the radiance channels are stored, which is the run's choice
        ///        and `Rtx::RadianceWidth`'s argument.
        /// @param keeping which channels only some readers read are kept whole, and whether the frame
        ///        before's surfaces are kept (`getHeld`): a second image of each, or none.
        /// @param stages the stage images `declareStages` declared, placed in the chain's arena.
        GBuffer(const Device& device, const SetLayout& layout, std::uint32_t width, std::uint32_t height,
            RadianceWidth radiance, const ChannelKeeping& keeping, const ArenaRun& stages);

        /// What a G-buffer of this extent and radiance width takes of the device's memory: its channels
        /// and its tile lists, all the frame's targets, and not the stage images its arena holds.
        static VkDeviceSize bytesAt(const Device& device, std::uint32_t width, std::uint32_t height,
            RadianceWidth radiance, const ChannelKeeping& keeping);

        /// Whether `channel` stands at the frame's extent and holds what the trace wrote, and not a
        /// texel wide (`ChannelKeeping`): what a digest or a read-back of it may read.
        bool keepsWhole(Channel channel) const { return mKeeping.keepsWhole(channel); }

        /// The stage images of a frame this size and of `bounceRays` bounce rays, appended to `into` in
        /// binding order: in use from the trace's first stage to its last, and by no pass after
        /// (`FrameStep::Trace`).
        static void declareStages(
            std::uint32_t width, std::uint32_t height, std::uint32_t bounceRays, std::vector<ArenaImage>& into);

        /// Binds `stages`, the images `declareStages` declared as an arena placed them, in every set:
        /// for an arena made again, which a drained device lets the sets be written for.
        void place(const Device& device, const SetLayout& layout, const ArenaRun& stages);

        /// The set every `GBuffer` is addressed through, made once and outliving all of them,
        /// because a pipeline layout names every set it will ever be handed, and the trace's
        /// pipelines are built before any camera has a size.
        static SetLayout describeLayout(const Device& device);

        /// One channel's image, which is the image bound at that channel's number.
        const Image& get(Channel channel) const;

        /// What `channel`, `Channel::Surface` or `Channel::PaneSurface`, held on the frame before:
        /// the surface every temporal filter holds its history to: the trace's own channel and not
        /// a copy a filter made of it, so a texel keeps the eye that saw it in its distance's sign
        /// (`heldSurfaceMatches`). This frame's own where the past is dropped, which a fresh
        /// history never reads.
        const Image& getHeld(Channel channel) const;

        VkDescriptorSet getSet() const { return mSet.get(mNow); }

        /// The frame's extent, off the backdrop: a channel kept in the frame's own order, since one stored in
        /// fields is a column wider at an odd width (`Shaders::storedWidth`), and kept whole by every
        /// `ChannelKeeping`, since one it keeps to a texel is a texel wide.
        std::uint32_t getWidth() const { return get(Channel::Backdrop).getWidth(); }
        std::uint32_t getHeight() const { return get(Channel::Backdrop).getHeight(); }

        /// Starts a frame's channels, each written whole before it is read: lays them out where no frame has,
        /// discards the stage images and empties the lists. One set of channels serves a window that keeps
        /// several frames in flight, each behind the barrier its command buffer opened with.
        ///
        /// A channel the trace does not write holds what the trace writes where it has nothing to
        /// say (no lobe, no puff), so every reader (digest, read-back, any pass reading it) meets the
        /// bits a trace that wrote it would have left. Cleared on the trace that first leaves it
        /// out, and left alone by every trace after that leaves it out too.
        void begin(VkCommandBuffer commands, ChannelWrites writes);

        /// What the trace hands its stages of each pixel (`STAGE_RECORD`), which the pass that
        /// composes the frame reads for the upscaler's masks.
        const Image& getStageRecord() const;

        /// Whether the landing's own stage images stand at the frame's size, which a frame of more
        /// than one bounce ray stores its landings in (`declareStages`).
        bool holdsLandingsApart() const;

        /// The tile lists the trace appends to (`STAGE_TILES`), whose head is the media stage's
        /// indirect dispatch.
        const Buffer& getStageTiles() const { return mStageTiles; }

        /// Turns both pairs for a trace of a frame `width` by `height`: the surfaces the trace before wrote become
        /// what this one holds its histories to (`getHeld`), and the lamp lists it wrote what this one reads, the
        /// other of each being this trace's to write (`GpuTables::mLampLists`). **Once a trace, ahead of everything
        /// that binds the set or reads a list**: the frame's block carries both lists and whether the read ones
        /// hold anything (`holdsLampLists`), and a launch recorded ahead of `begin` binds the set the stages will.
        void turn(std::uint32_t width, std::uint32_t height);

        /// Whether the lists this frame reads were written by the frame before at this frame's extent: the tiles
        /// they stand for are this frame's. False for the first frame a G-buffer traces.
        bool holdsLampLists() const { return mLampListsHeld; }

        /// The lists this frame reads, and the ones it writes.
        const Buffer& getLampLists() const { return mLampLists[mLampListsNow ^ 1u]; }
        const Buffer& getLampListsOut() const { return mLampLists[mLampListsNow]; }

        /// Orders a stage's writes against the next stage, which reads what it wrote and adds to
        /// some of it: a dispatch after a dispatch, every image left in `GENERAL`, and a tile list
        /// read as an indirect dispatch's arguments.
        static void handToStage(VkCommandBuffer commands);

        /// Dispatches the bound kernel over `list` (`STAGE_LIST_*`, `STAGE_DISPATCH_LANDING`): the list's
        /// indirect dispatch, which the stage before counted up as it appended.
        void dispatchOver(VkCommandBuffer commands, std::uint32_t list) const;

        /// Orders the pass that wrote them against the passes about to read them, as
        /// `Use::sAnyShaderRead`. The composite, which writes the frame over the direct channel,
        /// orders its own write after this.
        void handOver(VkCommandBuffer commands) const;

    private:
        /// An array at each channel's index (`indexOf`), and not a member a channel. Named
        /// three times each — a member, an accessor, and a hand-written table mapping the index
        /// back — a channel added to `Rtx::Channel` without the third reaches its pass as a null.
        std::array<Image, sChannelCount> mChannels;

        /// The other image of each channel `getHeld` answers for, at its index among them: the one
        /// the frame before wrote, or the one this frame writes, by `mNow`. Empty where the past is
        /// dropped.
        std::array<Image, 2> mOthers;

        /// What the trace hands its later stages, at `STAGE_*` less `sFirstStage`: bound after the
        /// channels at the stored width, as the trace writes them. The chain's arena holds them.
        ArenaRun mStages;

        /// The tile lists (`STAGE_TILES`), one copy and counted as the stage images are: every stage
        /// of a frame runs before the next frame's trace.
        Buffer mStageTiles;

        /// The lamp lists, the one a frame reads and the one it writes by `mLampListsNow`, at the G-buffer's own
        /// extent; the extent the last turn wrote them at, and whether the frame being recorded reads a frame's.
        /// **Two and not one a frame in flight**: a frame reads what the one before it wrote, and the head barrier
        /// `CommandPool::begin` records orders it after that frame's write.
        std::array<Buffer, 2> mLampLists;
        std::uint32_t mLampListsNow = 0;
        VkExtent2D mLampListsExtent{};
        bool mLampListsHeld = false;

        /// Which of a held channel's two images this frame writes, `mChannels`' or `mOthers`', and
        /// which set binds it: each frame's `begin` turns it.
        std::uint32_t mNow = 0;

        /// Whether the channels are laid out, the frame before's with them, which the first `begin` does.
        bool mLaidOut = false;

        /// Whether each channel holds its nothing from a clear `begin` recorded and nothing wrote
        /// it since. False from the start, since a channel made holds nothing defined.
        std::array<bool, sChannelCount> mHoldsNothing{};

        /// One set, in a pool of its own that goes with it.
        DescriptorSets mSet;

        ChannelKeeping mKeeping;
    };
}
