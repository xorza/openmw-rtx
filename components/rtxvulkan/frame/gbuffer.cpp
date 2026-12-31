#include "gbuffer.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <tuple>

#include <components/crashcatcher/crash.hpp>
#include <components/rtx/base/frameextents.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/frame/upscaledframe.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/bringup/bindingtable.hpp>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/bufferusage.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>

#include "framestep.hpp"
#include "rendererfilter.hpp"

namespace RtxVulkan {
namespace {
/// Half floats, because an albedo is a fraction. The diffuse albedos take it too, which
/// needed measuring: quantising a per-pixel constant is a systematic error on the indirect
/// term, but on a converged reference of a room the mean moves by a fiftieth of the
/// tolerance the radiance channels are held to.
constexpr VkFormat sAlbedo = toVulkanFormat(GBUFFER_ALBEDO);

/// Four halves, three of them read and the fourth nought, for the reasons `gbuffer.h` gives.
constexpr VkFormat sMotion = toVulkanFormat(GBUFFER_MOTION);

/// Two full floats, for the reasons `gbuffer.h` gives: the distance runs past thirty thousand
/// units, where a half's steps are thirty-two units wide.
constexpr VkFormat sSurface = toVulkanFormat(GBUFFER_SURFACE);

/// Half floats for the layer the eye sees through: nothing sums it, and a reference is
/// built with the upscaler off.
constexpr VkFormat sLayer = toVulkanFormat(GBUFFER_LAYER);

/// Four bytes for four fractions, which is what `gbuffer.h` argues a modulation is.
constexpr VkFormat sBackdrop = toVulkanFormat(GBUFFER_BACKDROP);

/// A byte a mask, the width AMD stores its own at.
constexpr VkFormat sUpscaleMasks = toVulkanFormat(GBUFFER_UPSCALE_MASKS);

/// A unorm the share of the lamps' light, for the reason `gbuffer.h` gives.
constexpr VkFormat sLampedShare = toVulkanFormat(GBUFFER_LAMPED_SHARE);

/// `SAMPLED` on all of them: the cascade samples the surface and the puffs, an upscaler samples
/// what it is handed, and the bit costs no memory, so every channel carries it.
constexpr VkImageUsageFlags sUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

/// The channels a caller can ask to read back: every one but the backdrop and the puffs. See
/// `Rtx::Channel`. The direct channel among them is the frame once composed, which a test's probe
/// copies out (`RendererProbe::readComposite`), the frame a measurement is taken on, where `readPixels`
/// gives the one a display would show.
constexpr VkImageUsageFlags sReadable = sUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

struct ChannelFormat {
    VkFormat mFormat;
    VkImageUsageFlags mUsage;
};

/// What each channel is made of, at its own index, placed by name so a channel added to
/// `Rtx::Channel` and forgotten here is a compile error rather than an image bound at the
/// wrong number. The radiance channels take the run's width and the rest are fixed.
ChannelFormat formatOf(const Rtx::Channel channel, const Rtx::RadianceWidth width) {
    static constexpr auto sFormats = [] {
        std::array<ChannelFormat, Rtx::sChannelCount> every{};
        every[Rtx::indexOf(Rtx::Channel::Direct)] = { .mFormat = VK_FORMAT_UNDEFINED, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Indirect)] = { .mFormat = VK_FORMAT_UNDEFINED, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Albedo)] = { .mFormat = sAlbedo, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Surface)] = { .mFormat = sSurface, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Motion)] = { .mFormat = sMotion, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Backdrop)] = { .mFormat = sBackdrop, .mUsage = sUsage };
        every[Rtx::indexOf(Rtx::Channel::Puffs)] = { .mFormat = sLayer, .mUsage = sUsage };
        every[Rtx::indexOf(Rtx::Channel::Shadowed)] = { .mFormat = VK_FORMAT_UNDEFINED, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Specular)] = { .mFormat = VK_FORMAT_UNDEFINED, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Pane)] = { .mFormat = VK_FORMAT_UNDEFINED, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::PaneAlbedo)] = { .mFormat = sAlbedo, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::PaneSurface)] = { .mFormat = sSurface, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::PaneMotion)] = { .mFormat = sMotion, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::UpscaleMasks)] = { .mFormat = sUpscaleMasks, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Fill)] = { .mFormat = VK_FORMAT_UNDEFINED, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::AmbientAlbedo)] = { .mFormat = sAlbedo, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Lift)] = { .mFormat = VK_FORMAT_UNDEFINED, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::SpecularAlbedo)] = { .mFormat = sAlbedo, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::Lamped)] = { .mFormat = VK_FORMAT_UNDEFINED, .mUsage = sReadable };
        every[Rtx::indexOf(Rtx::Channel::LampedShare)] = { .mFormat = sLampedShare, .mUsage = sReadable };

        return every;
    }();

    static_assert(
        std::ranges::none_of(sFormats, [](const ChannelFormat& one) { return one.mUsage == 0; }),
        "a channel the format table did not fill"
    );

    ChannelFormat described = sFormats[Rtx::indexOf(channel)];
    if (described.mFormat == VK_FORMAT_UNDEFINED) {
        described.mFormat = radianceFormat(width);
    }

    // What `GBuffer::begin` clears a channel a trace may leave out through, read off the one
    // rule that says which those are.
    if (!ChannelWrites{ .mPuffs = false, .mFill = false, .mLobe = false }.writes(channel)) {
        described.mUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    }

    return described;
}

/// What a trace writes into a channel `ChannelWrites` may leave out, where it has nothing to
/// say: no puff, nought colour wholly let through; no fill, nought; and no lobe, nought at
/// `SPECULAR_NO_LOBE` under an albedo of one.
VkClearColorValue nothingOf(const Rtx::Channel channel) {
    switch (channel) {
        case Rtx::Channel::Puffs:
        case Rtx::Channel::Fill:
            return VkClearColorValue{ .float32 = { 0.0f, 0.0f, 0.0f, 1.0f } };
        case Rtx::Channel::Specular:
            return VkClearColorValue{ .float32 = { 0.0f, 0.0f, 0.0f, Rtx::Shaders::SPECULAR_NO_LOBE } };
        case Rtx::Channel::SpecularAlbedo:
            return VkClearColorValue{ .float32 = { 1.0f, 1.0f, 1.0f, 1.0f } };
        default:
            break;
    }

    Crash::fatal("the nothing of a channel every trace writes");
}

/// The channels whose frame before every temporal filter reads (`GBuffer::getHeld`), at their
/// index in `GBuffer::mOthers`.
constexpr std::array sHeldChannels{ Rtx::Channel::Surface, Rtx::Channel::PaneSurface };

/// `channel`'s index among `sHeldChannels`, or none.
constexpr std::optional<std::size_t> heldIndexOf(const Rtx::Channel channel) {
    for (std::size_t at = 0; at < sHeldChannels.size(); ++at) {
        if (sHeldChannels[at] == channel) {
            return at;
        }
    }
    return std::nullopt;
}

/// `channel`'s image at a frame `width` by `height`, or a texel where `keeping` keeps it no wider,
/// which every set still binds.
ImageDescription descriptionOf(
    const Rtx::Channel channel,
    const std::uint32_t width,
    const std::uint32_t height,
    const Rtx::RadianceWidth radiance,
    const ChannelKeeping& keeping
) {
    const ChannelFormat described = formatOf(channel, radiance);
    const bool whole = keeping.keepsWhole(channel);
    return ImageDescription{ .mWidth = whole ? channelWidth(channel, width) : 1u,
        .mHeight = whole ? height : 1u,
        .mFormat = described.mFormat,
        .mUsage = described.mUsage };
}

/// Whether a frame of one bounce ray reads a stage image: the landing's own do not, as that ray
/// stores its landing in the solid's place (`landingApart`).
enum class StageRead {
    EveryFrame,
    SeveralRays,
};

/// One stage image: its binding, its format, its name, the last step of the frame that reads
/// it, and which frames read it at all.
struct StageDeclared {
    std::uint32_t mBinding;
    Rtx::Shaders::StorageFormat mFormat;
    std::string_view mName;
    FrameStep mLast = FrameStep::Trace;
    StageRead mRead = StageRead::EveryFrame;
};

/// Every stage image, in the order of its binding, the tile lists' left out. **The record past the trace**,
/// to the pass that composes the frame, which weighs the upscaler's masks out of it
/// (`storeUpscaleMasks`).
constexpr std::array<StageDeclared, GBuffer::sStageImages> sStages{ {
    { Rtx::Shaders::STAGE_RECORD, GBUFFER_STAGE_RECORD, "stage record", FrameStep::Denoise },
    { Rtx::Shaders::STAGE_THROUGHPUT, GBUFFER_STAGE_THROUGHPUT, "stage throughput" },
    { Rtx::Shaders::STAGE_LIFT, GBUFFER_STAGE_LIFT, "stage lift" },
    { Rtx::Shaders::STAGE_HIT, GBUFFER_STAGE_HIT, "stage hit" },
    { Rtx::Shaders::STAGE_RAY, GBUFFER_STAGE_RAY, "stage ray" },
    { Rtx::Shaders::STAGE_BOUNCE, GBUFFER_STAGE_BOUNCE, "stage bounce" },
    { Rtx::Shaders::STAGE_LANDING_HIT, GBUFFER_STAGE_HIT, "stage landing hit", FrameStep::Trace,
        StageRead::SeveralRays },
    { Rtx::Shaders::STAGE_LANDING_RAY, GBUFFER_STAGE_RAY, "stage landing ray", FrameStep::Trace,
        StageRead::SeveralRays },
    { Rtx::Shaders::STAGE_RELIEF, GBUFFER_STAGE_RELIEF, "stage relief" },
    { Rtx::Shaders::STAGE_SHAFTS, GBUFFER_STAGE_SHAFTS, "stage shafts" },
    { Rtx::Shaders::STAGE_LAMPS_SEEN, GBUFFER_STAGE_LAMPS_SEEN, "stage lamps seen" },
    { Rtx::Shaders::STAGE_PAINT, GBUFFER_STAGE_PAINT, "stage paint" },
} };

constexpr bool stagesInOrder() {
    std::uint32_t binding = GBuffer::sFirstStage;
    for (const StageDeclared& declared : sStages) {
        if (!Rtx::Shaders::isStageImage(binding)) {
            ++binding;
        }
        if (declared.mBinding != binding) {
            return false;
        }
        ++binding;
    }
    return binding == Rtx::Shaders::CHANNEL_SET_BINDINGS;
}

static_assert(stagesInOrder(), "the stage table holds every stage image in the order of its binding");

/// A stage image, in fields as the trace writes it, and storage alone: only the trace's
/// stages and the composing passes touch them. **A texel where the frame does not read it**,
/// since the set binds every image whatever the frame reads.
ImageDescription stageDescriptionOf(
    const StageDeclared& declared,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t bounceRays
) {
    const bool read = declared.mRead == StageRead::EveryFrame || bounceRays > 1;
    return ImageDescription{ .mWidth = read ? Shaders::storedWidth(width) : 1u,
        .mHeight = read ? height : 1u,
        .mFormat = toVulkanFormat(declared.mFormat),
        .mUsage = VK_IMAGE_USAGE_STORAGE_BIT };
}

/// The bytes of the stage lists for a frame `width` by `height`: the head, a word a tile of
/// each tile list (`stageTileCount`), and a word a pixel for the landings'.
VkDeviceSize stageTilesBytes(const std::uint32_t width, const std::uint32_t height) {
    static_assert(Rtx::sLargestFrameSide - 1u <= Shaders::LANDING_ROW_MASK);
    return VkDeviceSize{ Rtx::Shaders::STAGE_TILES_HEAD_WORDS
        + Rtx::Shaders::STAGE_LISTS * Shaders::stageTileCount(width, height) + width * height }
    * sizeof(std::uint32_t);
}

/// What the tile lists are made for: a storage buffer the stages append to, the indirect
/// dispatch's arguments, the head each frame writes inline, and a copy's source, which costs no memory
/// and lets a test read the lists back.
constexpr VkBufferUsageFlags sTileUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT
    | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;

/// The bytes of a frame's lamp lists, `LAMP_LIST_WORDS` words a tile of a frame `width` by `height`.
VkDeviceSize lampListBytes(const std::uint32_t width, const std::uint32_t height) {
    return VkDeviceSize{ groupsFor(width, Rtx::Shaders::LAMP_LIST_TILE) }
    * groupsFor(height, Rtx::Shaders::LAMP_LIST_TILE) * Rtx::Shaders::LAMP_LIST_WORDS * sizeof(std::uint32_t);
}

/// What the lamp lists are made for: a table the trace reaches by its address, and a copy's source, which
/// costs no memory and lets a test read the lists back.
constexpr VkBufferUsageFlags sLampListUsage
    = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | sTableUsage;

/// Who reads a tile list: the stages, which append to it and read its tiles, and the indirect
/// dispatch, which reads its head.
constexpr BufferUse sTileReaders{ .mStage
    = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
    .mAccess = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT
        | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT };

/// Channel `c` binds at `indexOf(c)` (`gbuffer.h`'s `CHANNEL_*`), the stage images after them
/// at `STAGE_*`, and the tile lists, a storage buffer, last. Both stages, because the fog's
/// and the sprites' launches share the layout. One table serves the layout and its pool.
constexpr std::array<VkDescriptorSetLayoutBinding, Rtx::Shaders::CHANNEL_SET_BINDINGS> sBindings = [] {
    std::array<VkDescriptorSetLayoutBinding, Rtx::Shaders::CHANNEL_SET_BINDINGS> bindings{};
    for (std::uint32_t channel = 0; channel < bindings.size(); ++channel) {
        bindings[channel] = VkDescriptorSetLayoutBinding{ .binding = channel,
            .descriptorType = channel == Rtx::Shaders::STAGE_TILES ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER
                                                                   : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_RAYGEN_BIT_KHR,
            .pImmutableSamplers = nullptr };
    }

    return bindings;
}();
} // namespace

GBuffer::GBuffer(
    const Device& device,
    const SetLayout& layout,
    const std::uint32_t width,
    const std::uint32_t height,
    const Rtx::RadianceWidth radiance,
    const ChannelKeeping& keeping,
    const ArenaRun& stages
)
    : mStageTiles(
          Buffer::make(
              MemoryUse::Frame,
              device.getMakers(),
              BufferKind::DeviceLocal,
              stageTilesBytes(width, height),
              sTileUsage,
              "stage tiles"
          )
      )
    , mLampLists{ Buffer::make(
                      MemoryUse::Frame,
                      device.getMakers(),
                      BufferKind::DeviceLocal,
                      lampListBytes(width, height),
                      sLampListUsage,
                      "lamp lists"
                  ),
        Buffer::make(
            MemoryUse::Frame,
            device.getMakers(),
            BufferKind::DeviceLocal,
            lampListBytes(width, height),
            sLampListUsage,
            "lamp lists"
        ) }
    , mSet(device.getGraveyard(), sBindings, layout.get(), keeping.keepsHeld() ? 2 : 1)
    , mKeeping(keeping) {
    static_assert(sHeldChannels.size() == std::tuple_size_v<decltype(mOthers)>, "a held channel with no image");

    for (const Rtx::Channel channel : Rtx::sEveryChannel) {
        mChannels[Rtx::indexOf(channel)] = Image(
            MemoryUse::Frame, device.getMakers(), descriptionOf(channel, width, height, radiance, keeping),
            Rtx::channelName(channel)
        );
    }

    if (keeping.keepsHeld()) {
        for (std::size_t at = 0; at < sHeldChannels.size(); ++at) {
            mOthers[at] = Image(
                MemoryUse::Frame, device.getMakers(),
                descriptionOf(sHeldChannels[at], width, height, radiance, keeping), Rtx::channelName(sHeldChannels[at])
            );
        }
    }

    place(device, layout, stages);
}

void GBuffer::declareStages(
    const std::uint32_t width,
    const std::uint32_t height,
    const std::uint32_t bounceRays,
    std::vector<ArenaImage>& into
) {
    for (const StageDeclared& declared : sStages) {
        into.push_back(
            ArenaImage{ .mDescription = stageDescriptionOf(declared, width, height, bounceRays),
                .mSpan = spanOf(FrameStep::Trace, declared.mLast),
                .mName = declared.mName }
        );
    }
}

void GBuffer::place(const Device& device, const SetLayout& layout, const ArenaRun& stages) {
    assert(stages.size() == sStageImages && "a stage image the arena did not place, or one it placed twice");
    mStages = stages;

    // A set a frame parity: the second binds each held channel's other image, and every other
    // channel as the first does. Written whole, as a set's writes go in its bindings' order.
    for (std::uint32_t set = 0; set < mSet.getCount(); ++set) {
        DescriptorWrites writes(layout, mSet.get(set));
        for (const Rtx::Channel channel : Rtx::sEveryChannel) {
            const std::optional<std::size_t> held = heldIndexOf(channel);
            const Image& bound = set == 1 && held.has_value() ? mOthers[*held] : mChannels[Rtx::indexOf(channel)];
            writes.image(Rtx::indexOf(channel), bound.describeStorage());
        }
        // In the bindings' order: the tile lists stand between the stage images and the relief.
        for (std::size_t at = 0; at < sStages.size(); ++at) {
            if (sStages[at].mBinding == Rtx::Shaders::STAGE_TILES + 1) {
                writes.buffer(Rtx::Shaders::STAGE_TILES, mStageTiles.describe());
            }
            writes.image(sStages[at].mBinding, mStages[at].describeStorage());
        }
        updateSets(device.getLogical(), writes.get());
    }
}

static_assert(
    !Rtx::Shaders::channelInFields(Rtx::Shaders::CHANNEL_BACKDROP),
    "the G-buffer reads the frame's extent off the backdrop, which a field would widen"
);

bool ChannelKeeping::keepsWhole(const Rtx::Channel channel) const {
    switch (channel) {
        case Rtx::Channel::PaneSurface:
        case Rtx::Channel::PaneMotion:
            return mFilter == RendererFilter::Runs;
        case Rtx::Channel::UpscaleMasks:
            return mMasks == Rtx::UpscaleMasks::Written;
        default:
            return true;
    }
}

VkDeviceSize GBuffer::bytesAt(
    const Device& device,
    const std::uint32_t width,
    const std::uint32_t height,
    const Rtx::RadianceWidth radiance,
    const ChannelKeeping& keeping
) {
    VkDeviceSize bytes = 0;
    for (const Rtx::Channel channel : Rtx::sEveryChannel) {
        bytes += Image::bytesFor(device.getLogical(), descriptionOf(channel, width, height, radiance, keeping))
            * (keeping.keepsHeld() && heldIndexOf(channel).has_value() ? 2 : 1);
    }
    return bytes
        + Buffer::bytesFor(device.getLogical(), BufferKind::DeviceLocal, stageTilesBytes(width, height), sTileUsage)
        + 2
        * Buffer::bytesFor(device.getLogical(), BufferKind::DeviceLocal, lampListBytes(width, height), sLampListUsage);
}

const Image& GBuffer::get(const Rtx::Channel channel) const {
    const std::optional<std::size_t> held = heldIndexOf(channel);
    return held.has_value() && mNow == 1 ? mOthers[*held] : mChannels[Rtx::indexOf(channel)];
}

const Image& GBuffer::getHeld(const Rtx::Channel channel) const {
    const std::optional<std::size_t> held = heldIndexOf(channel);
    assert(held.has_value() && "the frame before of a channel no temporal filter reads");
    if (mOthers[*held].isEmpty()) {
        return mChannels[Rtx::indexOf(channel)];
    }
    return mNow == 1 ? mChannels[Rtx::indexOf(channel)] : mOthers[*held];
}

const Image& GBuffer::getStageRecord() const {
    return mStages[Rtx::Shaders::STAGE_RECORD - sFirstStage];
}

bool GBuffer::holdsLandingsApart() const {
    return mStages[Rtx::Shaders::STAGE_LANDING_HIT - sFirstStage].getWidth() > 1;
}

// One command a hand-over and not two: a run past the batch's room emits what it holds.
static_assert(
    Rtx::Shaders::CHANNEL_SET_BINDINGS <= Barriers::sMostImages,
    "the G-buffer's channels overflow one barrier batch"
);
static_assert(
    Rtx::Shaders::CHANNEL_SET_BINDINGS <= BindingTable::sMost,
    "the G-buffer's set overflows a binding table"
);

bool ChannelWrites::writes(const Rtx::Channel channel) const {
    switch (channel) {
        case Rtx::Channel::Puffs:
            return mPuffs;
        case Rtx::Channel::Fill:
            return mFill;
        case Rtx::Channel::Specular:
        case Rtx::Channel::SpecularAlbedo:
            return mLobe;
        default:
            return true;
    }
}

void GBuffer::begin(VkCommandBuffer commands, const ChannelWrites writes) {
    // **A channel is laid out once and rests in `GENERAL`**: every pixel a trace writes is written before
    // any is read, so a frame carries nothing of a channel into the next but its layout, and a barrier a
    // channel a frame changed none. One set of channels serves every frame and two are in flight, and the
    // head barrier `CommandPool::begin` recorded is what orders this buffer after the last frame's readers.
    // The frame before's with them, where no frame wrote it yet: a history that fresh reads none of it, and
    // a binding states it all the same.
    Barriers barriers(commands);
    if (!mLaidOut) {
        for (const Rtx::Channel channel : Rtx::sEveryChannel) {
            get(channel).addTransition(barriers, Use::sUndefined, Use::sComputeWrite);
        }
        if (!mOthers.front().isEmpty()) {
            for (const Rtx::Channel channel : sHeldChannels) {
                getHeld(channel).addTransition(barriers, Use::sUndefined, Use::sComputeRead);
            }
        }
        mLaidOut = true;
    }
    for (const Rtx::Channel channel : Rtx::sEveryChannel) {
        if (writes.writes(channel)) {
            mHoldsNothing[Rtx::indexOf(channel)] = false;
        }
    }

    // The stage images are an arena's, discarded each frame from where another image left their memory.
    for (std::size_t at = 0; at < mStages.size(); ++at) {
        mStages[at].addTransition(barriers, mStages.firstUseOf(at), Use::sComputeWrite);
    }
    barriers.flush();

    // **The lists start empty**: each list's dispatch at no group across, no row down and one
    // deep, which the trace and the bounce count up as they append, and nothing listed.
    constexpr std::array<std::uint32_t, Rtx::Shaders::STAGE_TILES_HEAD_WORDS> sEmpty = [] {
        std::array<std::uint32_t, Rtx::Shaders::STAGE_TILES_HEAD_WORDS> words{};
        for (std::uint32_t dispatch = 0; dispatch < Rtx::Shaders::STAGE_DISPATCHES; ++dispatch) {
            words[4 * dispatch + 2] = 1u;
        }
        return words;
    }();
    mStageTiles.updateInline(commands, sTileReaders, std::as_bytes(std::span(sEmpty)));

    // Left as a write of the trace's, so `handOver` orders it for the readers as it orders what
    // the trace wrote. Rare: a scene that wears no map, or a frame no puff is met in, is so for
    // every frame until it changes.
    for (const Rtx::Channel channel : Rtx::sEveryChannel) {
        if (!writes.writes(channel) && !mHoldsNothing[Rtx::indexOf(channel)]) {
            get(channel).clear(commands, Use::sUndefined, nothingOf(channel), Use::sComputeWrite);
            mHoldsNothing[Rtx::indexOf(channel)] = true;
        }
    }
}

void GBuffer::turn(const std::uint32_t width, const std::uint32_t height) {
    assert(width <= getWidth() && "a trace of a frame past the G-buffer's extent");
    assert(height <= getHeight() && "a trace of a frame past the G-buffer's extent");

    // The frame before's surfaces become what this one holds them to, and the images it read
    // as those are this frame's to write: one image a pair where the past is dropped.
    if (!mOthers.front().isEmpty()) {
        mNow ^= 1u;
    }
    mLampListsNow ^= 1u;
    mLampListsHeld = mLampListsExtent.width == width && mLampListsExtent.height == height;
    mLampListsExtent = VkExtent2D{ .width = width, .height = height };
}

void GBuffer::handToStage(VkCommandBuffer commands) {
    RtxVulkan::handOver(
        commands, Use::sBufferComputeWrite,
        BufferUse{ VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT,
            VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT
                | VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT }
    );
}

void GBuffer::dispatchOver(const VkCommandBuffer commands, const std::uint32_t list) const {
    mStageTiles.nameForNext();
    vkCmdDispatchIndirect(commands, mStageTiles.getHandle(), VkDeviceSize{ 4 } * list * sizeof(std::uint32_t));
}

void GBuffer::handOver(VkCommandBuffer commands) const {
    // A read after a write, and nothing more: every channel is read-only from here to the end
    // of the frame but the upscaler's masks, which the composing pass writes and orders for
    // itself. Sampled as well as loaded, because an upscaler samples what it is handed. **One
    // dependency over all of them**, the stage's record among them: each rests in `GENERAL`, so a
    // barrier an image stated the one order some twenty times.
    RtxVulkan::handOver(
        commands, Use::sBufferComputeWrite, BufferUse{ Use::sAnyShaderRead.mStage, Use::sAnyShaderRead.mAccess }
    );
}

SetLayout GBuffer::describeLayout(const Device& device) {
    return makeSetLayout(device.getGraveyard(), sBindings);
}
} // namespace RtxVulkan
