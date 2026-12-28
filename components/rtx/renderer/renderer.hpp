#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <osg/Vec2d>

#include <components/rtx/common/cardaddress.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/scene/slot.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/frameworld.hpp>

#include "devicetraffic.hpp"
#include "framereport.hpp"
#include "framesinflight.hpp"
#include "guirenderer.hpp"
#include "memoryprices.hpp"
#include "memoryreport.hpp"
#include "picturerenderer.hpp"
#include "rendereroptions.hpp"
#include "scenestats.hpp"
#include "verticalsync.hpp"

namespace Rtx
{
    /// Which of the trace's kernels a host waits for (`Renderer::awaitKernels`).
    ///
    /// **A frame draws on the full kernels until its own tuple is made**, as Godot's ubershaders and
    /// Dolphin's hybrid mode draw until the specialized shader is compiled
    /// (`docs/architecture.md`, "Every driver draws its first frames on the full kernels"): the
    /// full tuple takes about ten seconds cold, every tuple about a minute.
    enum class KernelSet : std::uint8_t
    {
        /// The kernels a frame draws with: the full tuple's and the ones no tuple changes. What a
        /// played start waits for.
        Drawing,

        /// Every tuple's as well, which a run that measures or compares waits for, so two runs
        /// change kernel at no frame.
        Every,
    };

    struct SkyContent;

    /// One frame as a host asks for it: where it is seen from and what the eye draws, the world it
    /// stands in, and what it asks over the profile. **The host states and the renderer
    /// describes**: the renderer lays the world over the viewpoint (`describeWorld`) and samples
    /// what that comes to (`sampleFrame`), so no field of the block it traces has two writers, and
    /// what a host could set and lose is not offered to it.
    struct FrameRequest
    {
        Viewpoint mView;

        /// Which classes the eye draws, `Shaders::MASK_*`, and whether the lamps light anything:
        /// what the game's view mask and its lighting toggle say.
        std::uint32_t mRayMask = Shaders::MASK_EVERY_CLASS;
        bool mLamps = true;

        /// The sampler's frame, which the draws and the jitter walk — `VisibilityConstants::mFrame`.
        std::uint32_t mSampleFrame = 0;

        WorldReading mWorld;

        /// Where the sky's own sheets stand in the world's texture table, as the content was read
        /// (`addSkyContent`): borrowed for the call.
        const SkyContent* mSky = nullptr;

        FrameOptions mOptions;
    };

    /// What a frame was traced with, as the renderer described it: the block before the frame's
    /// sampling, which a harness digests beside the scene, and how far the air stood carried
    /// downwind after it (`FogDrift`), which a harness records to stand the air there again.
    struct FrameTraced
    {
        Shaders::VisibilityConstants mConstants{};
        osg::Vec2d mCarried;

        /// Whether the host shows the frame. Not one traced with the eye lost (`FramePast::mEyeLost`), whose glows
        /// were shown at the exposure of the place before and whose fireflies were held under it: the eye metered
        /// it, and the frame after is the place's first (`docs/architecture.md`, "A frame with no past is shown at
        /// what it meters", `FrameDescriber::showsTaken`).
        bool mShown = true;
    };

    /// One traced image, whichever API produced it: what holds the scenes and traces the pictures
    /// inside the interface (`PictureRenderer`), what the interface is drawn on (`GuiRenderer`),
    /// what produces a frame, and what a test or a harness reads back. Nothing below this line is
    /// abstracted, so a method here is worth a whole scene or a whole frame, and none is reached per
    /// instance or per pixel. `slot` says which scene throughout: the world's, or one `addViewScene`
    /// handed out for a picture inside the interface.
    class Renderer : public PictureRenderer, public GuiRenderer
    {
    public:
        /// Resizes the frame; what the trace runs at follows from the upscaler, and `getExtents`
        /// says. Where the new targets take more room than the world's content left, or less where
        /// content was held back for want of room, the world goes with the old targets
        /// (`describeHeld` answers nought): the next hand-over builds it again (`handScene`).
        virtual void resize(std::uint32_t width, std::uint32_t height) = 0;

        /// The window is `width` by `height` pixels: the surface follows it, and the frame is shown
        /// in it as `Misc::present` places it, with black beside it. Called every frame by a host
        /// with a window, because a surface that stopped matching the window is remade here; a
        /// renderer with no window has nothing to show and ignores it.
        virtual void showIn(std::uint32_t width, std::uint32_t height) = 0;

        /// How hard the upscaler works, which decides what the frame is traced at. Rebuilds every
        /// target, so the old extents describe a camera nothing will accept, and lets the world go
        /// where `resize` would. Throws where the mode cannot be reached, and a caller that offers
        /// the mode catches it and stays where it was.
        virtual void setUpscale(Upscale upscale) = 0;

        /// How the presented image meets the monitor's refresh. Costs the presentation's rebuild, so a
        /// settings-change call and not a frame one.
        virtual void setVerticalSync(VerticalSync mode) = 0;

        /// `RenderProfile::mAnisotropy`, changed while the frames run: a menu change. Every
        /// texture's binding is written again into each copy of a scene's texture set, at the
        /// placement that next writes that copy.
        virtual void setAnisotropy(std::uint32_t anisotropy) = 0;

        /// `RenderProfile::mGamma`, changed while the frames run: a slider moved in the menu, and
        /// the next frame's picture has it. A finite number greater than nought: a caller that reads
        /// it from a file or a command line refuses anything else first.
        virtual void setGamma(float gamma) = 0;

        /// `RenderProfile::mHdr`, changed while the frames run: a box ticked in the menu. The device is
        /// drained and the frame's targets are made again where the display takes HDR.
        virtual void setHdr(bool hdr) = 0;

        /// Whether HDR would show on the display the window stands on now, as `showIn` last found it: false
        /// where the system has it off, the display lacks it, or there is no window.
        virtual bool offersHdr() const = 0;

        /// `SamplingSwitches::mIndirect` of `RenderProfile::mReconstruction`, changed while the frames
        /// run: a box ticked in the menu, and the next frame traces its bounces or stops.
        virtual void setIndirectLighting(bool traced) = 0;

        /// `SamplingSwitches::mBounceRays` of `RenderProfile::mReconstruction`, changed while the frames
        /// run: a slider moved in the menu, and the next frame traces that many. From one to
        /// `Shaders::MAX_BOUNCE_RAYS`: a caller that reads it from a file refuses anything else first.
        virtual void setBounceRays(std::uint32_t rays) = 0;

        /// How many of `set`'s kernels are made, waiting `patience` at most for the rest, and
        /// rethrowing what making one threw. The renderer starts making them as it is made, on
        /// threads of its own, and returns without them, so a host shows this on a loading screen.
        /// Every call that traces waits for the kernels it draws with first, so a host that never
        /// asks is right all the same, and held on its first trace instead.
        virtual JobProgress awaitKernels(KernelSet set, std::chrono::milliseconds patience) = 0;

        /// Traces one frame; `standScene` first, which is an assert. Returns before the device has
        /// drawn it, so the caller can place the next one meanwhile, and `finishFrame` reads back
        /// what it came to, the reconstruction it resolved among it (`FrameResult::mReconstruction`).
        /// At most `sFramesInFlight` frames are in flight. What comes back at once is what the frame
        /// was described as, which the host holds no copy of. The air is carried on by the reading's
        /// clock, from where the last frame or `holdAir` left it.
        virtual FrameTraced renderFrame(const FrameRequest& request) = 0;

        /// Stands the air where `air` says it was carried, as of its sky clock, so the next frame at
        /// that clock is drawn in the air a harness recorded rather than wherever this session's
        /// frames carried it.
        virtual void holdAir(const AirClock& air) = 0;

        /// Closes the frame this frame's placements of the world opened, with no trace: where a
        /// placement is not followed by `renderFrame`, because the host refused the camera. Without
        /// it the frame stays open into the host's next, and every placement after takes one more
        /// command buffer. Nothing where no placement opened a frame.
        virtual void skipFrame() = 0;

        /// How many frames were closed, by `renderFrame` or by `skipFrame`, which is the number the
        /// next one carries in `FrameResult::mFrame`.
        virtual std::uint64_t getFrameCount() const = 0;

        /// What the oldest unreported frame came to, waiting for it where it is still in flight, or
        /// nothing where every frame drawn was reported. After `renderFrame` that is the frame just
        /// submitted, which a screenshot and a test want.
        virtual std::optional<FrameResult> finishFrame() = 0;

        /// What the oldest unreported frame came to, waiting only where the ring has no room for
        /// the frame about to be placed, or nothing where none has finished. Called before the frame's
        /// hand-over (`handOver`), it keeps `sFramesInFlight` in flight: `finishFrame` there instead waits the
        /// frame behind out on every frame, so the device idles until the next placement is submitted.
        virtual std::optional<FrameResult> collectFrame() = 0;

        /// Shows the frame `renderFrame` just produced. A surface that stopped matching the window
        /// is remade by the next `showIn`, which the host calls every frame; no answer comes back
        /// here, because the renderer keeps that fact itself. No window is an assert.
        virtual void presentFrame() = 0;

        /// Waits until what was presented stands no more than two frames ahead of the screen, where
        /// the presents meet the refresh and the device can say when one is shown; returns at once
        /// otherwise, and on a renderer with no window. Asked before a frame's input, so what the
        /// player does reaches the screen two refreshes later and not as many as the queue holds.
        virtual void awaitPresented() = 0;

        /// Multi-line report, a newline between lines and none after the last: the device and what it can
        /// trace with.
        virtual std::string describeDevice() const = 0;

        /// The card and its driver on one line, which a record of the renderer's figures is told apart by.
        virtual std::string describeCard() const = 0;

        /// Which card the renderer runs on, for an instrument that reads that card's clock.
        virtual CardAddress getCardAddress() const = 0;

        /// The knobs the frames are traced under now: what the renderer was made with, and then
        /// whatever a setting moved since. The one copy, so a stop that writes a picture by the
        /// same rules reads the rules the game draws by.
        virtual const RenderProfile& getProfile() const = 0;

        /// The upscalers a menu may offer under this renderer, `offeredUpscalers`' answer for its
        /// device: DLSS where the build has it, the card is NVIDIA's and the player's library is
        /// installed, and not where this renderer's attempt at it was refused. Asked by the settings window, which
        /// would otherwise ask the system's adapters and not the one this renderer draws on.
        virtual std::span<const UpscalerChoice> getUpscalers() const = 0;

        /// What the upscaler this renderer resolved its choice to takes from the trace, which decides
        /// who filters the light (`Reconstruction::resolve`): asked by a harness that refuses a run whose
        /// frames ask for unfiltered light where the upscaler cannot give it.
        virtual UpscalerInput getUpscalerInput() const = 0;

        /// Whether instrumentation is actually running, which a missing layer makes different from
        /// having asked. Anything quoting a frame time has to say so.
        virtual bool isValidating() const = 0;

        /// What the renderer has taken from each of the device's memory heaps. Walks every
        /// allocation, so asked once at a place and never once a frame.
        virtual MemoryReport getMemoryReport() const = 0;

        /// What the host sent the device and read back from it so far: counters read, so cheap at any moment.
        virtual DeviceTraffic getTraffic() const = 0;

        /// What the device charges for what content stands in (`MemoryPrices`): asked of the driver, a few hundred
        /// questions and nothing made, so once and never on a frame.
        virtual MemoryPrices priceMemory() const = 0;

        /// How fast the device copies texture chains on itself (`CopyRate`), a side of `sCopiedSides` each: what a
        /// frame's share of copies is set from. Makes images of `sCopiedBytes` a side and waits for the device, so
        /// once, on a device that draws nothing; empty where nothing can be timed.
        virtual std::vector<CopyRate> measureCopies() = 0;

        /// What the device holds of the system's memory, where its memory is the system's; nothing where the device has
        /// memory of its own. Asked once a frame, for the host's sampler (`Resource::MemoryArbiter`).
        virtual std::optional<std::uint64_t> getSystemHeld() const = 0;

        /// What the host's sampler holds the device to, where its memory is the system's; nothing leaves it to its
        /// driver's word. Told once a frame.
        virtual void setSystemBound(std::optional<std::uint64_t> bound) = 0;

        /// What the world scene is made of, as the backend holds it now: every figure nought before
        /// `standScene` has been called for the world.
        virtual SceneStats getSceneStats() const = 0;

        /// Copies the picture into `pixels`, four bytes per pixel, tightly packed: the frame last
        /// traced, at the output extent, without the interface drawn over it since — what a
        /// screenshot, a save's thumbnail and a frozen frame show, as the rasterizer's do. Not on a
        /// frame path: it submits a copy and waits for it, so it is not const.
        virtual void readPixels(std::vector<std::uint8_t>& pixels) = 0;

        /// The same picture at sixteen bits a channel, four samples a pixel: written by a frame that
        /// sums (`FrameOptions::mAccumulate`) and by no other, since a mean of frames falls between
        /// the levels a byte holds. Undithered and without the debug lines. Asked after a frame that
        /// did not sum, it is an assert. Submits and waits, as `readPixels` does.
        virtual void readDeepPixels(std::vector<std::uint16_t>& samples) = 0;

        /// What the renderer kept of the first frame that stored a value not finite since the last call
        /// (`NotFiniteFrame`), or nothing where none has or the shaders do not count (`ShaderSet::mCensus`); the
        /// next such frame is kept after it. Waits out every frame in flight first, since a frame after the one
        /// whose report said so may be the one kept: not on a frame path.
        virtual std::optional<NotFiniteFrame> takeNotFiniteFrame() = 0;

    protected:
        Renderer() = default;
    };
}
