#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <components/rtx/common/cardaddress.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/containers/slots.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/options/frameextents.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/slot.hpp>

#include "framedescriber.hpp"
#include "framereport.hpp"
#include "framesinflight.hpp"
#include "guirenderer.hpp"
#include "memoryreport.hpp"
#include "nulldevice.hpp"
#include "picturerenderer.hpp"
#include "renderer.hpp"
#include "rendereroptions.hpp"
#include "sceneholder.hpp"
#include "scenestats.hpp"
#include "verticalsync.hpp"

namespace Rtx
{
    /// **A renderer that keeps every promise and draws nothing**, with no graphics API under it: the
    /// game's ray tracer, its mirror, its ring, its interface and its pictures run whole above it,
    /// on a machine with no device — CI's runners. What a picture comes to is black: `readPixels`
    /// and `readDeepPixels` answer a frame of noughts, and `takeGuiCopy` a copy of noughts once a
    /// trace left one. Not final: a test's double records what it is handed over it, and keeps every
    /// other promise by it (`Rtx::Testing::CountingRenderer`).
    class NullRenderer : public Renderer
    {
    public:
        explicit NullRenderer(const RendererOptions& options);

        ArenaIndex arenaOf(SlotKind kind) const override { return mDevice.arenaOf(kind); }
        std::optional<ContentPrice> priceImage(const ImageShape& shape) const override
        {
            return mDevice.priceImage(shape);
        }
        ContentPrice priceStructure(const StructureShape& shape) const override
        {
            return mDevice.priceStructure(shape);
        }
        ContentBudget openFrame(DeviceEvents& events) override { return mDevice.openFrame(events); }
        DeviceEpoch handOver(SceneSlot slot, const SceneDesc& scene, std::span<const ResidencyOp> ops) override;
        DeviceEpoch retireEpoch() const override { return mDevice.retireEpoch(); }
        void acquireBlock(BlockIndex block, ArenaIndex arena, std::uint64_t bytes) override
        {
            mDevice.acquireBlock(block, arena, bytes);
        }
        void releaseBlock(BlockIndex block) override { mDevice.releaseBlock(block); }
        void awaitBlocks() override { mDevice.awaitBlocks(); }
        void standScene(SceneSlot slot, const SceneDesc& scene) override;
        SceneHeld describeHeld(SceneSlot slot) const override;
        SceneSlot addViewScene() override;
        void dropViewScene(SceneSlot slot) override;

        void reservePicture(std::uint32_t, std::uint32_t) override {}
        bool traceGuiTexture(
            GuiSlot texture, SceneSlot scene, const Viewpoint& view, const GuiTraceOptions& options) override;
        bool takeGuiCopy(GuiSlot texture, std::span<std::uint8_t> into) override;
        void finishGuiTraces() override {}

        FrameExtents getExtents() const override { return mExtents; }
        GuiSlot addGuiTexture(std::uint32_t width, std::uint32_t height) override;
        std::span<std::uint8_t> lendGuiTexture(GuiSlot texture, const GuiRegion& region) override;
        void sendGuiTexture(GuiSlot texture) override;
        void dropGuiTexture(GuiSlot texture) override;
        void drawGui(std::span<const GuiVertex>, std::span<const GuiBatch>) override {}

        void resize(std::uint32_t width, std::uint32_t height) override;
        void showIn(std::uint32_t, std::uint32_t) override {}
        void setUpscale(Upscale upscale) override;
        void setVerticalSync(VerticalSync) override {}
        void setAnisotropy(std::uint32_t anisotropy) override { mProfile.mAnisotropy = anisotropy; }
        void setGamma(float gamma) override;
        void setHdr(bool hdr) override { mProfile.mHdr = hdr; }
        bool offersHdr() const override { return false; }
        void setIndirectLighting(bool traced) override;
        void setBounceRays(std::uint32_t rays) override;
        JobProgress awaitKernels(KernelSet, std::chrono::milliseconds) override { return {}; }
        FrameTraced renderFrame(const FrameRequest& request) override;
        void holdAir(const AirClock& air) override { mDescriber.holdAir(air); }
        void skipFrame() override;
        std::uint64_t getFrameCount() const override { return mFrames; }
        std::optional<FrameResult> finishFrame() override;
        std::optional<FrameResult> collectFrame() override;
        void presentFrame() override {}
        void awaitPresented() override {}
        std::string describeDevice() const override;
        std::string describeCard() const override { return "no card"; }
        CardAddress getCardAddress() const override { return {}; }
        const RenderProfile& getProfile() const override { return mProfile; }
        std::span<const UpscalerChoice> getUpscalers() const override { return offeredUpscalers(false); }
        UpscalerInput getUpscalerInput() const override { return UpscalerInput::Filtered; }
        bool isValidating() const override { return false; }
        MemoryReport getMemoryReport() const override { return {}; }
        DeviceTraffic getTraffic() const override { return {}; }
        MemoryPrices priceMemory() const override;
        std::vector<CopyRate> measureCopies() override { return {}; }
        std::optional<std::uint64_t> getSystemHeld() const override { return std::nullopt; }
        void setSystemBound(std::optional<std::uint64_t>) override {}
        SceneStats getSceneStats() const override { return mStats; }
        void readPixels(std::vector<std::uint8_t>& pixels) override;
        void readDeepPixels(std::vector<std::uint16_t>& samples) override;
        std::optional<NotFiniteFrame> takeNotFiniteFrame() override { return std::nullopt; }

    private:
        /// **What residency's operations land on**: a device of no card, which asserts what a card would corrupt
        /// (`NullDevice`). Its cap is the budget the run names (`RunProfile::mMemoryBudget`), so a plan is lowered
        /// under it as under a card's, and past any content where the run names none.
        static constexpr std::uint64_t sCapBytes = std::uint64_t{ 1 } << 40;
        NullDevice mDevice;

        /// What a frame is described with, as a device's renderer describes it: the core's, which needs no API.
        FrameDescriber mDescriber;

        /// What a GUI slot holds: whether it is handed out, and whether a trace into it left a copy,
        /// which stands, as a device's does, until the slot is dropped.
        struct GuiTexture
        {
            std::uint32_t mWidth = 0;
            std::uint32_t mHeight = 0;
            bool mCopied = false;
        };

        /// The frame a report will hand back, and how many frames the ring held when it closed.
        struct Unreported
        {
            std::uint64_t mFrame = 0;
            std::uint32_t mInFlight = 0;

            /// What reconstructed it, resolved when it was traced (`RenderProfile::reconstructionFor`).
            Reconstruction mReconstruction{};
        };

        bool holds(SceneSlot slot) const;
        SceneHeld& heldAt(SceneSlot slot);
        const SceneHeld& heldAt(SceneSlot slot) const;
        GuiTexture& textureAt(GuiSlot slot);

        /// What `finishFrame` and `collectFrame` hand back of `frame`.
        FrameResult resultOf(const Unreported& frame) const;

        RenderProfile mProfile;
        FrameExtents mExtents;
        SceneStats mStats;

        SceneHeld mWorld;

        /// Every view scene's, by its index.
        using ViewRow = RowIndex<struct ViewSceneRows>;
        SlotRows<SceneHeld, ViewRow> mViews;

        using GuiTextureRow = RowIndex<struct GuiTextureRows>;
        SlotRows<GuiTexture, GuiTextureRow> mGuiTextures;

        /// What `lendGuiTexture` hands out, grown to the largest rectangle lent and never shrunk.
        std::vector<std::uint8_t> mLending;
        std::optional<GuiSlot> mLent;

        /// The frames `renderFrame` closed and no report has handed back yet, oldest first: at most
        /// `sFramesInFlight`, as a backend's ring holds them.
        std::array<Unreported, sFramesInFlight> mUnreported{};
        std::uint32_t mUnreportedCount = 0;

        std::uint64_t mFrames = 0;

        /// Whether a placement of the world opened the frame, which `renderFrame` and `skipFrame`
        /// close: a backend's frame begins where the world is first placed in it.
        bool mOpen = false;
    };
}
