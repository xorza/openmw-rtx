#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/picturerenderer.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/scene/slot.hpp>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/fognoise.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtxvulkan/trace/tracetuple.hpp>

namespace Rtx
{
    class Buffer;
    class Device;
    class Image;
    struct SeaState;
    class TraceChain;
    struct TracePasses;
    class Upscaler;
    class VulkanRenderer;
}

namespace Rtx::Testing
{
    /// What a test asks of `VulkanRenderer` and a game never does, through the friendship the
    /// renderer grants it, so none of it ships. None is on a frame path: each that reads submits a
    /// copy and waits for it.
    class RendererProbe
    {
    public:
        explicit RendererProbe(VulkanRenderer& renderer)
            : mRenderer(renderer)
        {
        }

        /// The device the renderer made, for a test that holds its memory to a budget of its own.
        const Device& getDevice() const;

        VkExtent2D getPictureRoom() const;

        /// The frame's picture as the curve wrote it, whatever its range: where `readPixels` gives SDR's bytes.
        const Image& getPicture() const;

        /// Reserves the frame's room as a renderer made with `modes` as its
        /// `RunProfile::mReservedUpscales` does, from now on: for a test of a run's profile on the
        /// renderer every test shares, which hands it back empty.
        void setReservedUpscales(std::vector<Upscale> modes);

        /// The passes every trace runs, for a test that stands a chain up beside the frame's on
        /// pipelines already made.
        const TracePasses& getTracePasses() const;

        /// Whether every tuple's kernels but the whole one's count as made, as they are once the compile is over:
        /// told false, a frame draws through the whole tuple's, as it does while its own are still being made.
        /// Between frames, the compile over; a test that says false says true again before it ends.
        void setTuplesMade(bool made);

        /// The tuple a frame last wanted and found unmade since `setTuplesMade`, and so drew through the whole
        /// one's kernels in place of; none where no frame did.
        std::optional<TraceTuple> getTupleWanted() const;

        /// The upscaler the renderer resolved its choice to, for a test of what it measured and holds.
        const Upscaler& getUpscaler() const;

        /// The frame's chain, for a test of what a change of mode or size makes again.
        const TraceChain& getChain() const;

        /// The frame's sprite bins sized from nothing, as the renderer was made: until a bin's first report lands,
        /// its tile list has room for a share of the tiles alone, and a tile whose run is past it is walked unbinned
        /// (`SpriteListSize`). The room grows to the most a frame asked and never shrinks, so which tiles a test's
        /// frames walk unbinned was the tests' before it.
        void forgetSpriteLists();

        /// How long `slot`'s texture array is, holes included: nought where the slot holds nothing.
        std::uint32_t getTextureCount(SceneSlot slot) const;

        /// Whether `slot` holds a scene the device built.
        bool holdsScene(SceneSlot slot) const;

        /// The sea every scene is traced with, `SeaState{}` until told. Uploads a spectrum, which
        /// a frame in flight does not feel: the one it replaces goes to the graveyard
        /// (`WavePass::describe`).
        void setSea(const SeaState& sea);

        /// The fog's field every trace reads, `sFogNoise` until told: for a test that states
        /// where the air is banked. Drains the frames in flight first, since each reads the field.
        void setFogField(FogField noise);

        /// Copies one of the last frame's g-buffer channels into `values`, tightly packed, widened
        /// to floats whatever the channel holds. The frame's, never a view scene's.
        void readChannel(Channel channel, std::vector<float>& values);

        /// The lamp lists the last frame wrote (`GpuTables::mLampListsOut`) into `words`, `LAMP_LIST_WORDS` a tile,
        /// row by row of tiles.
        void readLampLists(std::vector<std::uint32_t>& words);

        /// The sprite tile list the last frame's bin wrote into `words`, every word: the head and each tile's end,
        /// then the runs, as `spritelist.glsl` reads it.
        void readSpriteTileList(std::vector<std::uint32_t>& words);

        /// The tile lists the last frame's stages wrote (`GBuffer::getStageTiles`) into `words`, every word: the
        /// heads (`STAGE_TILES_HEAD_WORDS`), then each list's tiles, `stageTileCount` a list, then the landings.
        void readStageTiles(std::vector<std::uint32_t>& words);

        /// The same for the composite's own output, which no channel holds: the frame a measurement
        /// is taken on, where `readPixels` gives the one a display would show. The trace's answer,
        /// whatever upscales it, and so without the puffs the display lays over it.
        void readComposite(std::vector<float>& values);

        /// The frame the curve last mapped, in linear radiance: the composite with the puffs over it,
        /// for a frame nothing upscales.
        void readShownRadiance(std::vector<float>& values);

        /// What a present would show, the interface over the picture, four bytes a pixel, tightly
        /// packed: where `readPixels` gives the picture alone.
        void readShown(std::vector<std::uint8_t>& pixels);

        /// The whole of a GUI texture as the device holds it, four bytes a pixel, tightly packed,
        /// row zero first.
        void readGuiTexture(GuiSlot texture, std::vector<std::uint8_t>& pixels);

        /// Moves whatever the API has complained about since the last call into `errors`, so that
        /// clearing before a test and reading after it are the same call.
        void takeValidationErrors(std::vector<std::string>& errors);

        /// `FrameRing::takeCountedStores`: the stores not finite of every frame since the last call,
        /// whatever read its report.
        NotFinite takeCountedStores();

        /// `VulkanRenderer::traceFrame`: a frame traced from a block written whole.
        void traceFrame(const Shaders::VisibilityConstants& constants, const FrameOptions& options,
            const WorldOptions& described = {});

        /// `VulkanRenderer::tracePicture`: a picture inside the interface from a block written whole.
        bool tracePicture(GuiSlot texture, SceneSlot scene, const Shaders::VisibilityConstants& camera,
            const GuiTraceOptions& options);

    private:
        /// `image`, a channel or the composed frame, read back in the frame's order at its width:
        /// each pixel from where its field keeps it where `fielded`, and from its own place otherwise.
        void readFramed(const Image& image, bool fielded, std::vector<float>& values) const;

        /// The whole of `buffer`, which a compute pass wrote last, into `words`, through a staging copy named `name`.
        void readWords(const Buffer& buffer, std::string_view name, std::vector<std::uint32_t>& words) const;

        VulkanRenderer& mRenderer;
    };
}
