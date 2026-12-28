#include "vulkanrenderer.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/crashcatcher/crash.hpp>
#include <components/crashcatcher/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/misc/worldposition.hpp>
#include <components/platform/memory.hpp>
#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/frame/framepast.hpp>
#include <components/rtx/frame/framesampling.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/frame/upscale.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/renderer/denoiserimage.hpp>
#include <components/rtx/renderer/framedigest.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/memoryprices.hpp>
#include <components/rtx/renderer/memoryreport.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtx/renderer/scenestats.hpp>
#include <components/rtx/renderer/slot.hpp>
#include <components/rtx/renderer/verticalsync.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/shaders/digest.h>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/fognoise.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtxvulkan/device/commands.hpp>
#include <components/rtxvulkan/device/memory/batch.hpp>
#include <components/rtxvulkan/device/memory/contentarena.hpp>
#include <components/rtxvulkan/device/memory/frameslots.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imagearena.hpp>
#include <components/rtxvulkan/device/memory/memory.hpp>
#include <components/rtxvulkan/device/memory/memorybudget.hpp>
#include <components/rtxvulkan/device/memory/stagingring.hpp>
#include <components/rtxvulkan/device/memory/uploads.hpp>
#include <components/rtxvulkan/device/physicaldevice.hpp>
#include <components/rtxvulkan/device/pipelinecache.hpp>
#include <components/rtxvulkan/device/pipelinereport.hpp>
#include <components/rtxvulkan/device/requirements.hpp>
#include <components/rtxvulkan/device/result.hpp>
#include <components/rtxvulkan/device/timeline.hpp>
#include <components/rtxvulkan/device/validation.hpp>
#include <components/rtxvulkan/frame/digestimages.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/present/presenter.hpp>
#include <components/rtxvulkan/present/surface.hpp>
#include <components/rtxvulkan/scene/devicescene.hpp>
#include <components/rtxvulkan/scene/placing.hpp>
#include <components/rtxvulkan/texture/texture.hpp>
#include <components/rtxvulkan/trace/tracekernels.hpp>
#include <components/rtxvulkan/trace/tracerecording.hpp>
#include <components/rtxvulkan/trace/tracesubject.hpp>
#include <components/rtxvulkan/upscale/dlssapplication.hpp>
#include <components/rtxvulkan/upscale/upscaler.hpp>

#include "memorypricing.hpp"

namespace Rtx
{
    namespace
    {
        /// What the frame's targets take under `profile` at an output `width` by `height` with the
        /// pictures' chain at `pictures`: what `createTargets` makes, including the arena of `declared`
        /// and, where the run sums, the running sum and the deep picture.
        VkDeviceSize frameAt(const Device& device, const std::uint32_t width, const std::uint32_t height,
            const VkExtent2D pictures, const RenderProfile& profile, const Upscaler& upscaler,
            const std::span<const ArenaImage> declared)
        {
            const VkExtent2D output{ width, height };
            const FrameExtents extents = upscaler.extentsFor(width, height, profile.mUpscale);
            const VkExtent2D render{ extents.mRenderWidth, extents.mRenderHeight };
            VkDeviceSize bytes = PresentTarget::bytesAt(device, width, height)
                + DisplayChain::bytesAt(device, width, height)
                + FrameTracer::bytesAt(
                    device, FrameTracer::shapeOf(render, output, profile, upscaler), upscaler, declared);
            if (pictures.width > 0)
                bytes += PictureTracer::bytesAt(
                    device, PictureTracer::shapeAt(pictures, profile.mRadianceWidth, upscaler.getMasks()));

            // **Only a run at the reference's width sums** (`RadianceWidth`): room for the sum is room a
            // player's textures would stand smaller for, 251 MB at 7680 by 2160 in the quality mode.
            if (profile.mRadianceWidth == RadianceWidth::Summed)
                bytes += TraceChain::sumBytesAt(device, render.width, render.height)
                    + PresentTarget::deepBytesAt(device, width, height);
            return bytes;
        }

        /// The headless instance's extensions plus whatever SDL asks for, the surface's among them, which
        /// is what tells the device to take a swapchain.
        std::vector<const char*> surfaceExtensionsFor(const RendererOptions& options)
        {
            if (options.mWindow == nullptr)
                return {};

            return Surface::getInstanceExtensions();
        }

        /// What NGX needs on the instance, where the run may use DLSS.
        std::vector<std::string> dlssInstanceExtensionsFor(const std::optional<Dlss::Application>& application)
        {
            return application.has_value() ? application->requiredInstanceExtensions() : std::vector<std::string>();
        }

        /// Whether the frames report to the host (`RendererOptions::mReporting`).
        bool measured(const RendererOptions& options)
        {
            return options.mReporting == Reporting::Measured;
        }

        /// Where DLSS's files are among the host's folders: the runtime folder the launcher downloads the feature
        /// library into, and the game's own.
        DlssLibrary::Folders dlssFoldersOf(const HostFolders& host)
        {
            return DlssLibrary::foldersIn(host.mUserLocalData, host.mGame);
        }

        /// What NGX is told of the application, where the run uses DLSS: a profile that does not
        /// makes none, and no folder is made for it.
        std::optional<Dlss::Application> dlssApplicationFor(const RendererOptions& options)
        {
            if (options.mRun.mProfile.mUpscaler != UpscalerChoice::Dlss)
                return std::nullopt;

            return std::optional<Dlss::Application>(std::in_place, dlssFoldersOf(options.mHostFolders));
        }

        /// What NGX asks of a device for DLSS, where the run may use DLSS.
        std::function<std::vector<std::string>(VkInstance, VkPhysicalDevice, const DriverProfile&)> dlssExtensionsFor(
            const std::optional<Dlss::Application>& application)
        {
            if (!application.has_value())
                return nullptr;

            const Dlss::Application& asked = *application;
            return [&asked](const VkInstance instance, const VkPhysicalDevice device, const DriverProfile& driver) {
                return asked.requiredDeviceExtensions(instance, device, driver);
            };
        }

        /// Whether a queue family presents to `surface`, or nothing to ask for no window.
        PhysicalDevice::PresentQuery presentsTo(const Surface* surface)
        {
            if (surface == nullptr)
                return {};

            return [surface](VkPhysicalDevice device, std::uint32_t family) {
                // A surface lost while the device is chosen presents nothing yet.
                return surface->supports(device, family).value_or(false);
            };
        }
    }

    VulkanRenderer::VulkanRenderer(const RendererOptions& options)
        : mDlss(dlssApplicationFor(options))
        , mInstance(options.mRun.mValidation, surfaceExtensionsFor(options), dlssInstanceExtensionsFor(mDlss))
        , mSurface(options.mWindow != nullptr ? std::make_unique<Surface>(mInstance, options.mWindow) : nullptr)
        , mDevice(mInstance, PhysicalDevice::select(mInstance.getHandle(), presentsTo(mSurface.get())),
              options.mShaders, PipelineCacheSpec{ .mDirectory = options.mCacheDirectory },
              DeviceReport{ .mCodeFolder = options.mRun.mPipelineCode,
                  .mCounters = options.mRun.mZoneCounters,
                  .mMarkers = options.mRun.mValidation.mMarkers,
                  .mCheckpoints = options.mRun.mValidation.mCheckpoints,
                  .mAskedExtensions = dlssExtensionsFor(mDlss) })
        , mUpscaler(mDevice, options.mRun.mProfile.mUpscaler,
              DlssUpscaler::availabilityOn(
                  mDevice.getPhysicalDevice().getDriver(), dlssFoldersOf(options.mHostFolders)),
              mDlss.has_value() ? &*mDlss : nullptr)
        , mUpscalers(offeredUpscalers(offersDlss(mUpscaler.getDlss())))
        , mCounting(measured(options))
        , mProfile(options.mRun.mProfile)
        , mInverseGamma(1.0f / mProfile.mGamma)
        , mStress(mProfile.mStressOverlapMs > 0.0 ? std::make_unique<StressPass>(mDevice, mProfile.mStressOverlapMs)
                                                  : nullptr)
        , mRing(mDevice, options.mReporting)
        , mReadBack(mDevice, BufferKind::ReadBack, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "picture read back",
              GrowableBuffer::Exact{})
        , mScenePasses(mDevice)
        , mArrival(mDevice)
        , mTracePasses(
              mDevice, mScenePasses.mTextureLayout, mCounting, mProfile.mSpecializeKernels, mUpscaler.getMasks())
        , mFrame(mDevice, mTracePasses)
        , mDisplay(mDevice, mTracePasses.mKernels, mTracePasses.mInputs, mScenePasses.mTextureLayout)
        , mMedia(mDevice, sFogNoise)
        , mGui(mDevice)
        , mPictures(mDevice, mTracePasses, mProfile.mRadianceWidth)
        , mReservedUpscales(options.mRun.mReservedUpscales)
    {
        if (mProfile.mUpscaler == UpscalerChoice::Off)
        {
            assert(mProfile.mUpscale == Upscale::Off && "a mode under no upscaler");
            assert(std::ranges::all_of(mReservedUpscales, [](Upscale mode) { return mode == Upscale::Off; })
                && "a mode reserved under no upscaler");
        }
        mDevice.getBudget().limit(options.mRun.mMemoryBudget);

        // **NGX's hazards between its own commands on its own resources are not the renderer's to answer
        // for** (seen in Ray Reconstruction 310.9.16: a clear after its own layout transition).
        if (ValidationLog* const log = mInstance.getValidationLog())
            if (const std::optional<std::string_view> runtime = mUpscaler.getRuntimeResources())
                log->disown(std::string(*runtime));

        if (options.mWindow != nullptr)
            mPresenter
                = std::make_unique<Presenter>(mDevice, std::move(mSurface), options.mWindow, options.mVerticalSync);

        createTargets(options.mWidth, options.mHeight);
    }

    VulkanRenderer::~VulkanRenderer()
    {
        // The interface's writes go before the pool holding them is taken apart, and every frame in flight
        // and the presenter's last blit before the swapchain, the one handle here not buried. **A step
        // apiece**: a refused submit would otherwise skip the wait and the swapchain would go under a frame.
        tearDown("the interface's last writes were not submitted", [&] { mGui.getTextures().finish(); });
        tearDown("the frames in flight were not finished", [&] { mRing.finishAll(); });
        tearDown("the device would not finish before the renderer was taken apart", [&] { mDevice.waitIdle(); });
    }

    void VulkanRenderer::drain()
    {
        mGui.getTextures().finish();
        mRing.finishAll();
        mDevice.waitIdle();

        // Everything buried, the scenes given back included, before what replaces them is made.
        mDevice.collectIdle();
    }

    void VulkanRenderer::setUpscale(Upscale upscale)
    {
        if (mProfile.mUpscaler == UpscalerChoice::Off)
            assert(upscale == Upscale::Off && "a mode under no upscaler");
        if (upscale == mProfile.mUpscale)
            return;

        mProfile.mUpscale = upscale;

        const VkExtent2D output = mTarget.getExtent();
        createTargets(output.width, output.height);
    }

    void VulkanRenderer::createTargets(const std::uint32_t width, const std::uint32_t height)
    {
        assert(width > 0 && height > 0);

        // What to trace at is the upscaler's answer for the mode, and the output where nothing
        // upscales.
        const VkExtent2D output{ width, height };
        const FrameExtents extents = mUpscaler.extentsFor(width, height, mProfile.mUpscale);
        const VkExtent2D render{ extents.mRenderWidth, extents.mRenderHeight };
        const Crash::NoteScope noted("making the frame's targets: {}x{} shown, traced at {}x{}, upscale {}",
            output.width, output.height, render.width, render.height, sUpscaleNames.name(mProfile.mUpscale));

        const FrameTracer::Shape shape = FrameTracer::shapeOf(render, output, mProfile, mUpscaler);
        std::vector<ArenaImage> declared;
        FrameTracer::declare(shape, mUpscaler, declared);
        const FrameTracer::Moves moves = mFrame.movesTo(shape, declared, mUpscaler);

        // A frame of a different size is not one this one can be reprojected against, nor is one traced through a
        // chain made again; a mode that traces and shows at the sizes the last did, through the chain it did, keeps
        // every history.
        if (moves.losesPast())
            mDescriber.lose(FramePast::resized());

        // **Logged where the frame differs from the last one logged or anything is made again**: the mode
        // alone, Native against Off, moves no extent, and keeps the chain and every history wherever one filter
        // serves both; a resize to the size the targets stand at says nothing new.
        std::string frame = std::format(
            "{}x{} shown, traced at {}x{} ({}, {:.1f}% a side), by {}, the light filtered by the {}", output.width,
            output.height, render.width, render.height, sUpscaleNames.name(mProfile.mUpscale),
            100.0 * render.width / output.width,
            mUpscaler.getChoice() == UpscalerChoice::Off ? "no upscaler" : sUpscalerNames.name(mUpscaler.getChoice()),
            rendererFilters(mProfile.mUpscale, mUpscaler.getInput()) ? "renderer" : "upscaler");
        if (frame != mFrameLogged || moves.mTrace || moves.mUpscaler)
            Log(Debug::Info) << "Frame: " << frame << ", the trace chain " << (moves.mTrace ? "made again" : "kept")
                             << ", the upscaler's targets " << (moves.mUpscaler ? "made again" : "kept");
        // What a report of a crash after this says the frame was.
        Crash::annotate("frame", frame);
        mFrameLogged = std::move(frame);

        // **The targets a mode does not keep go before the new are made**, so a change of mode holds one
        // set and never two: content stops where one set fits (`MemoryUse::Frame`), leaving no room for a
        // second.
        const bool shownMoves = mTarget.isOpen() && moves.mOutputExtent;
        const bool picturesMove = mPictures.isBuilt() && !mPictures.isAt(mPictureRoom);
        if (mFrame.releases(moves) || shownMoves || picturesMove)
        {
            drain();
            mFrame.release(moves, mUpscaler);
            if (shownMoves)
            {
                mTarget.release();
                mDisplay.release();
            }
            if (picturesMove)
                mPictures.release();
            mShownRadiance = nullptr;
            mDevice.collectIdle();
        }

        reserveFrame(output, render, declared);

        // **Placed again only where the arena moved**, which the device was drained for.
        mFrame.resize(moves, shape, std::move(declared), mUpscaler);

        mTarget.resize(mDevice, width, height);

        // Over the output extent: the upscaler's output where one runs, the trace itself where none does.
        mDisplay.resize(width, height);

        if (mPictureRoom.width > 0)
            mPictures.resize(mPictureRoom);
    }

    void VulkanRenderer::reserveFrame(
        const VkExtent2D output, const VkExtent2D render, const std::span<const ArenaImage> declared)
    {
        const std::uint32_t width = output.width;
        const std::uint32_t height = output.height;

        // **The world stays whatever the reserve does**: a reserve that moves moves the arena's cap, which residency's
        // plan follows over the next frames.
        MemoryBudget& memory = mDevice.getBudget();
        const VkDeviceSize reserved = memory.getFrameReserve();
        const auto reserve = [&](const VkDeviceSize bytes) {
            mDevice.getMemory().refreshBudget(mDevice.getTimeline().getNext());
            memory.reserveFrame(bytes);
        };

        // **Room for what the upscaler's runtime allocates is made before it allocates**, by what the feature was
        // measured at, or the most any was where this one never stood (`Upscaler::bytesAt`): DLSS's feature is
        // hundreds of megabytes the driver takes outside the allocator. Made after the exact reserve alone, a larger
        // mode on a full card was refused by the driver, where FSR's targets, the allocator's, found the room made.
        memory.holdOutside(mUpscaler.getHeldOutside());
        if (upscales(mProfile.mUpscale) && !mUpscaler.isAt(render, output))
            if (const VkDeviceSize ahead = frameAt(mDevice, width, height, mPictureRoom, mProfile, mUpscaler, declared);
                ahead > reserved)
                reserve(ahead);

        // The feature's bytes are exact only once it stands. Each mode the run moves to is measured once at this
        // output (`Upscaler::measure`).
        if (upscales(mProfile.mUpscale))
            mUpscaler.prepare(mProfile.mUpscale, render, output);
        for (const Upscale mode : mReservedUpscales)
            if (upscales(mode) && mode != mProfile.mUpscale)
            {
                const FrameExtents its = mUpscaler.extentsFor(width, height, mode);
                mUpscaler.measure(mode, VkExtent2D{ its.mRenderWidth, its.mRenderHeight }, output);
            }
        memory.holdOutside(mUpscaler.getHeldOutside());

        // **Room for the running mode's targets, not for the most any mode would take**: native's are about
        // twice the quality mode's, room an 8 GB card's textures stood smaller for at a 4K output. A run
        // that names its modes reserves for the most of them (`RunProfile::mReservedUpscales`).
        VkDeviceSize most = frameAt(mDevice, width, height, mPictureRoom, mProfile, mUpscaler, declared);
        for (const Upscale mode : mReservedUpscales)
        {
            RenderProfile itsProfile = mProfile;
            itsProfile.mUpscale = mode;
            const FrameExtents its = mUpscaler.extentsFor(width, height, mode);
            std::vector<ArenaImage> itsDeclared;
            FrameTracer::declare(
                FrameTracer::shapeOf(VkExtent2D{ its.mRenderWidth, its.mRenderHeight }, output, itsProfile, mUpscaler),
                mUpscaler, itsDeclared);
            most = std::max(most, frameAt(mDevice, width, height, mPictureRoom, itsProfile, mUpscaler, itsDeclared));
        }

        reserve(most);
    }

    CardAddress VulkanRenderer::getCardAddress() const
    {
        return mDevice.getPhysicalDevice().getAddress();
    }

    std::string VulkanRenderer::describeDevice() const
    {
        std::string report = "loader:            Vulkan " + versionString(mInstance.getApiVersion()) + '\n'
            + "validation:        " + (mInstance.getValidationLog() != nullptr ? "on" : "off") + '\n'
            + "debug utils:       " + (mInstance.hasDebugUtils() ? "on" : "off") + '\n';

        report += mDevice.getPhysicalDevice().describe();
        report += mInstance.getLayers().describe();

        report += "\nupscaler:          " + std::string(mUpscaler.describe()) + '\n';

        // What the video memory comes to once the frame's targets stand, and what the system leaves the
        // process beside it: the two figures a report of running short is read against.
        report += "\nmemory\n" + describeMemory(mDevice.getBudget().report());
        const Result<std::uint64_t, Platform::MemoryUnread> system = Platform::availableMemory();
        report += system.isOk()
            ? std::format("  system memory the process may still take: {:.1f} MiB\n", mebibytes(system.value()))
            : std::string("  system memory the process may still take: not stated\n");

        // Reaching here proves the rest: a driver advertising an entry point it cannot dispatch fails
        // before this line rather than at the first frame that needed it.
        report += "\nlogical device and every required entry point: ok";

        return report;
    }

    bool VulkanRenderer::isValidating() const
    {
        // The log exists only where the layer was found, so this answers "loaded" and not "asked".
        return mInstance.getValidationLog() != nullptr;
    }

    void VulkanRenderer::standScene(const SceneSlot slot, const SceneDesc& scene)
    {
        const Crash::NoteScope noted("building the scene: {} meshes", scene.meshes().getRows().size());

        // What the old scene held on the device buries itself, so a picture recorded against it and
        // not yet carried keeps it until the submit that carries the picture has run.
        mScenes.clear(slot);

        if (slot.isWorld())
        {
            // **A limit on memory, not a matter of safety.** The drain frees what the old world just
            // buried, so a second world does not hold two of everything at once.
            drain();

            // The only place reports are dropped: an arrival or a resize keeps them, but a new world
            // starts the caller's count again and an old report would answer with the wrong frame.
            mRing.dropReports();

            // A sum over one scene means nothing over the next, and neither does any history: a motion
            // vector would point into a world that is gone, and its wake would ring on in the new water.
            mFrame.getChain().dropSum();
            mDescriber.lose(FramePast::everything());
        }

        mDevice.getMemory().refreshBudget(mDevice.getTimeline().getNext());

        // The world's tables are flushed and waited on; a picture's ride the next submit and may not wait.
        Batch setup(mDevice.getPool());
        mScenes.hold(slot,
            std::make_unique<DeviceScene>(
                mDevice, setup, mScenePasses, mArrival, scene, mProfile.mAnisotropy, scene.getRoom()));

        // A picture's scene rides the next submit, as an arrival does. The world's is one submit for the
        // whole cell, made by hand rather than by the destructor, so a failed submit throws from here.
        if (!slot.isWorld())
        {
            setup.defer();
            mHandedOver = true;
            return;
        }

        setup.flush();

        // The whole world's upload, every block of it free now that the flush has waited, and not
        // what any arrival after needs.
        mDevice.getPool().getStaging().trim(sStagingKept);

        mMedia.keepRipples(scene);
        mLampChanges.see(scene.lights(), scene.getOrigin());
    }

    DeviceEpoch VulkanRenderer::handOver(
        const SceneSlot slot, const SceneDesc& scene, const std::span<const ResidencyOp> ops)
    {
        const Crash::NoteScope noted("handing the scene over: {} operations", ops.size());

        DeviceScene& held = mScenes.at(slot);

        // What arrived does not wait for the frames in flight: its writes queue behind whatever they still read and end
        // in the barrier `Uploads::order` records. It opens the frame it lands in, since `beginFrame` clears the
        // timer and a zone opened before it would be forgotten.
        GpuTimer* timer = nullptr;
        if (slot.isWorld())
            timer = &mRing.begin().mTimer;

        mDevice.getMemory().refreshBudget(mDevice.getTimeline().getNext());

        Batch setup(mDevice.getPool());
        held.extend(
            DeviceScene::Extending{
                .mBatch = setup, .mArrival = mArrival, .mArena = mDevice.getContent(), .mTimer = timer },
            scene, ops);
        mHandedOver = true;

        // Deferred to the placement's submit below, so what arrived costs no submit, fence or wait of its own: the
        // pool puts every deferred batch ahead of its next submit.
        setup.defer();

        // The history is kept: nothing was renumbered, and dropping it flashes every time an actor walks into view
        // with a texture nobody has worn yet.
        place(slot, scene);

        // **The epoch the operations ride**: the world's placement submitted them, or nothing was left to ride, so the
        // last submit covers them; a picture's placement is deferred, so they ride the next.
        const std::uint64_t next = mDevice.getTimeline().getNext();
        return DeviceEpoch{ .mValue = slot.isWorld() ? next - 1 : next };
    }

    ArenaIndex VulkanRenderer::arenaOf(const SlotKind kind) const
    {
        return mDevice.getContent().arenaOf(kind);
    }

    std::optional<ContentPrice> VulkanRenderer::priceImage(const ImageShape& shape) const
    {
        return Texture::price(mDevice, shape);
    }

    ContentPrice VulkanRenderer::priceStructure(const StructureShape& shape) const
    {
        return BottomLevelStore::price(mDevice, shape);
    }

    ContentBudget VulkanRenderer::openFrame(DeviceEvents& events)
    {
        events.clear();
        mDevice.getMemory().refreshBudget(mDevice.getTimeline().getNext());
        ContentArena& content = mDevice.getContent();
        content.collect(events.mBlocksArrived, events.mBlocksRefused);
        // What the last wait left, and not what the queue has signalled since (`Timeline`): a slot is free on a frame
        // the frames drawn decide, never the card's speed.
        events.mFinished = DeviceEpoch{ .mValue = mDevice.getTimeline().getKnownFinished() };
        mScenes.forEach([&](const SceneSlot slot, DeviceScene& scene) { scene.readAnswers(slot, events.mTightSizes); });

        return ContentBudget{ .mCapBytes = mDevice.getBudget().contentCap(SlotLayout{}.mChunkBytes) };
    }

    void VulkanRenderer::acquireBlock(const BlockIndex block, const ArenaIndex arena, const std::uint64_t bytes)
    {
        mDevice.getContent().acquire(block, arena, bytes);
    }

    DeviceEpoch VulkanRenderer::retireEpoch() const
    {
        // The graveyard's own stamp (`Graveyard::bury`): the scene's images are buried at it as its slot goes.
        return DeviceEpoch{ .mValue = mDevice.getTimeline().getNext() };
    }

    void VulkanRenderer::awaitBlocks()
    {
        mDevice.getContent().awaitIdle();
    }

    void VulkanRenderer::releaseBlock(const BlockIndex block)
    {
        mDevice.getContent().release(block);
    }

    SceneHeld VulkanRenderer::describeHeld(const SceneSlot slot) const
    {
        const DeviceScene* held = mScenes.find(slot);
        return held != nullptr ? held->describe() : SceneHeld{};
    }

    void VulkanRenderer::place(const SceneSlot slot, const SceneDesc& scene)
    {
        DeviceScene& held = mScenes.at(slot);

        // The copy the last frame did not trace; not a parity of its own, because a frame need not place.
        const FrameSlot into = held.getSlot().next();

        // A picture of this copy recorded and carried by nothing yet is carried first
        // (`DeviceScene::pictureRides`); only three placements of one scene in a frame get here.
        if (held.pictureRides(into, mDevice.getTimeline().getNext()))
            mDevice.getPool().finishDeferred();

        // Whatever last read or wrote this copy on the queue is waited for here: usually the frame before
        // last's trace, which `collectFrame` has already waited out, so this is a comparison. Where the
        // device is behind, this is the right place for the CPU to stand still.
        held.finishReads(into);

        // **The host's rows ride a batch of their own, deferred ahead of the placement**, which the pool
        // submits first: staged copies run before the placement reads them, and mapped rows cost nothing.
        Batch written(mDevice.getPool());
        Uploads uploads(written);

        // **The placement is recorded once, into whichever commands carry it**: the rows it wrote ordered behind it
        // and deferred ahead, which the pool submits first.
        const auto placeInto = [&](const VkCommandBuffer commands, GpuTimer* const timer) {
            const bool placed = held.place(scene,
                Placing{
                    .mCommands = commands,
                    .mSlot = into,
                    .mTimer = timer,
                    .mUploads = uploads,
                });
            uploads.order();
            written.defer();
            held.placed(into);
            return placed;
        };

        // A picture inside the interface is placed into a batch that rides the next submit, neither timed
        // nor opening the frame's report; its trace is deferred the same way and `place`'s barrier orders them.
        // Nothing recorded is nothing carried, as for the world's below.
        if (!slot.isWorld())
        {
            Batch placement(mDevice.getPool());
            if (placeInto(placement.getCommands(), nullptr))
                placement.defer();
            else
                placement.abandon();
            return;
        }

        // A placement opens the frame, and every placement before a trace joins it: the report starts here
        // so that the refit and the top level are counted.
        FrameRecord& frame = mRing.begin();

        // Submitted without a wait; the frame's trace, later on the queue, covers it. Nothing recorded is
        // nothing submitted, as for every frame of a standing camera in an empty place.
        Recording placement = mDevice.getPool().begin(mRing.takePlaceCommands(frame));
        const bool placed = placeInto(placement.get(), &frame.mTimer);

        // **Submitted where anything waits to go**, the placement's own or what the hand-over deferred, so the epoch
        // the operations ride is one the queue is given and finishes.
        if (placed || mDevice.getPool().hasDeferred())
            std::move(placement).submit();
        else
            std::move(placement).end();

        mMedia.keepRipples(scene);
        mLampChanges.see(scene.lights(), scene.getOrigin());
    }

    std::optional<std::uint64_t> VulkanRenderer::getSystemHeld() const
    {
        return mDevice.getBudget().getSystemHeld();
    }

    void VulkanRenderer::setSystemBound(const std::optional<std::uint64_t> bound)
    {
        mDevice.getBudget().setSystemBound(bound);
    }

    MemoryPrices VulkanRenderer::priceMemory() const
    {
        return Rtx::priceMemory(mDevice);
    }

    std::vector<CopyRate> VulkanRenderer::measureCopies()
    {
        return Rtx::measureCopies(mDevice);
    }

    MemoryReport VulkanRenderer::getMemoryReport() const
    {
        return mDevice.getBudget().report();
    }

    DeviceTraffic VulkanRenderer::getTraffic() const
    {
        return mDevice.getPool().getTraffic();
    }

    void VulkanRenderer::setVerticalSync(VerticalSync mode)
    {
        // Headless: `shot`, `bench` and `check` present to nothing, and a run with no surface has
        // no refresh to meet.
        if (mPresenter == nullptr)
            return;

        // The drain runs only where a rebuild follows: most settings change no present mode, and the
        // drain is a submit and a wait.
        mPresenter->setVerticalSync(mode, [this] { drain(); });
    }

    void VulkanRenderer::setAnisotropy(const std::uint32_t anisotropy)
    {
        if (anisotropy == mProfile.mAnisotropy)
            return;

        // Drained first, so every scene writes its sets now, which no submit then binds: a menu change, as a
        // change of the vertical sync is.
        mProfile.mAnisotropy = anisotropy;
        drain();
        mScenes.forEach([&](SceneSlot, DeviceScene& scene) { scene.setAnisotropy(anisotropy); });
    }

    void VulkanRenderer::setGamma(const float gamma)
    {
        assert(gamma > 0.0f && "a gamma its reader should have refused");
        assert(std::isfinite(gamma) && "a gamma its reader should have refused");

        mProfile.mGamma = gamma;
        mInverseGamma = 1.0f / gamma;
    }

    void VulkanRenderer::setIndirectLighting(const bool traced)
    {
        mProfile.mReconstruction.mSampling.mIndirect = traced;
    }

    void VulkanRenderer::setBounceRays(const std::uint32_t rays)
    {
        assert(rays >= 1 && "a count its reader should have refused");
        assert(rays <= Shaders::MAX_BOUNCE_RAYS && "a count its reader should have refused");

        const std::uint32_t was = mProfile.mReconstruction.mSampling.mBounceRays;
        mProfile.mReconstruction.mSampling.mBounceRays = rays;

        // **The landing's own stage images are made only for more than one ray** (`landingApart`), so only
        // a move across one places the arena again.
        if ((was > 1) != (rays > 1) && mTarget.isOpen())
        {
            const VkExtent2D output = mTarget.getExtent();
            createTargets(output.width, output.height);
        }
    }

    void VulkanRenderer::skipFrame()
    {
        if (mRing.isOpen())
            mRing.skip();
    }

    std::uint64_t VulkanRenderer::getFrameCount() const
    {
        return mRing.getRecording();
    }

    std::optional<FrameResult> VulkanRenderer::finishFrame()
    {
        return mRing.finishFrame();
    }

    std::optional<FrameResult> VulkanRenderer::collectFrame()
    {
        return mRing.collectFrame();
    }

    void VulkanRenderer::resize(std::uint32_t width, std::uint32_t height)
    {
        if (width == mTarget.getExtent().width && height == mTarget.getExtent().height)
            return;

        createTargets(width, height);
    }

    void VulkanRenderer::showIn(std::uint32_t width, std::uint32_t height)
    {
        if (mPresenter == nullptr)
            return;

        // Asked before anything is drained, because `RtxWindow::fit` calls this every settled frame;
        // remaking a swapchain waits the device idle (`Presenter::wantsResize` says what a no-op costs).
        if (mPresenter->wantsResize(VkExtent2D{ width, height }))
        {
            drain();
            mPresenter->rebuild(VkExtent2D{ width, height });
        }
    }

    GuiSlot VulkanRenderer::addGuiTexture(std::uint32_t width, std::uint32_t height)
    {
        return mGui.getTextures().add(width, height);
    }

    std::span<std::uint8_t> VulkanRenderer::lendGuiTexture(const GuiSlot texture, const GuiRegion& region)
    {
        return mGui.getTextures().lend(texture, region);
    }

    void VulkanRenderer::sendGuiTexture(const GuiSlot texture)
    {
        mGui.getTextures().send(texture);
    }

    void VulkanRenderer::dropGuiTexture(const GuiSlot texture)
    {
        mGui.getTextures().drop(texture);
    }

    void VulkanRenderer::drawGui(std::span<const GuiVertex> vertices, std::span<const GuiBatch> batches)
    {
        assert(mTarget.isOpen());

        // After the frame's submit, and not waited for; drawn with no batches too, since what is shown is
        // the picture under them either way.
        //
        // **Recorded into the present's own submit where one follows** (`GuiDrawer::present`). A renderer with no
        // window submits it here.
        mGui.prepare(vertices, batches);
        if (mPresenter == nullptr)
            mGui.submit(mTarget.getPicture(), mTarget.getShown());
        mTarget.showInterface();
    }

    void VulkanRenderer::presentFrame()
    {
        assert(mPresenter != nullptr && "presentFrame on a renderer that was given no window");
        assert(mTarget.isOpen());

        if (!mTarget.isShownCurrent())
            mGui.prepare({}, {});

        mGui.present(*mPresenter, mTarget.getPicture(), mTarget.getShown());
        mTarget.spendShown();
    }

    void VulkanRenderer::awaitPresented()
    {
        if (mPresenter != nullptr)
            mPresenter->awaitLatency();
    }

    FrameExtents VulkanRenderer::getExtents() const
    {
        return FrameExtents{
            .mRenderWidth = mFrame.getChain().getShape().mExtent.width,
            .mRenderHeight = mFrame.getChain().getShape().mExtent.height,
            .mOutputWidth = mTarget.getExtent().width,
            .mOutputHeight = mTarget.getExtent().height,
        };
    }

    SceneStats VulkanRenderer::getSceneStats() const
    {
        const DeviceScene* const world = mScenes.find(SceneSlot::world());
        return world != nullptr ? world->getStats() : SceneStats{};
    }

    JobProgress VulkanRenderer::awaitKernels(const KernelSet set, const std::chrono::milliseconds patience)
    {
        const JobProgress progress = mTracePasses.mKernels.await(set, patience);

        // **The cache is written the moment the start's compile is whole**, not only as the device goes, so
        // a crash later in the session keeps it. Once; what compiles after is written at exit.
        if (!mKernelsSaved
            && mTracePasses.mKernels.await(KernelSet::Drawing, std::chrono::milliseconds::zero()).isDone())
        {
            mDevice.savePipelineCache();
            mKernelsSaved = true;
        }

        // What the wait was for, said where it ends: a start that stood seconds on its kernels, cold or
        // past a cache that missed, reads why in the line.
        if (!mKernelsSummarised && progress.isDone())
        {
            mDevice.getPipelineReport().logSummary("Pipelines by the time the start's kernels stood ready");
            mKernelsSummarised = true;
        }
        return progress;
    }

    FrameTraced VulkanRenderer::renderFrame(const FrameRequest& request)
    {
        FrameDescribed described = mDescriber.describe(request, mScenes.at(SceneSlot::world()).getOrigin());
        traceFrame(described.mTraced.mConstants, request.mOptions, described.mOptions);
        described.mTraced.mShown = mDescriber.showsTaken();
        return described.mTraced;
    }

    void VulkanRenderer::holdAir(const AirClock& air)
    {
        mDescriber.holdAir(air);
    }

    bool VulkanRenderer::isHdr() const
    {
        return mPresenter != nullptr && mPresenter->isHdr();
    }

    float VulkanRenderer::paperWhiteNits() const
    {
        return mPresenter != nullptr ? mPresenter->getPaperWhiteNits() : 203.0f;
    }

    float VulkanRenderer::peakNits() const
    {
        return mPresenter != nullptr ? mPresenter->getPeakNits() : 1000.0f;
    }

    void VulkanRenderer::traceFrame(
        const Shaders::VisibilityConstants& camera, const FrameOptions& options, const WorldOptions& described)
    {
        // A frame that handed nothing over gives the ring a block back where an arrival grew it past what
        // it keeps (`StagingRing::shed`).
        if (!std::exchange(mHandedOver, false))
            mDevice.getPool().getStaging().shed(sStagingKept, mDevice.getTimeline().getKnownFinished());

        const DeviceScene* const held = mScenes.find(SceneSlot::world());
        assert(held != nullptr && "renderFrame before standScene");
        const DeviceScene& world = *held;
        assert((options.mAccumulate == 0 || mProfile.mRadianceWidth == RadianceWidth::Summed)
            && "a sum of frames in a run that only shows them, whose reserve keeps no room for it");
        TraceChain& chain = mFrame.getChain();
        assert(camera.mEyes.mWorld.mWidth == chain.getShape().mExtent.width
            && "the camera has to be built for the render extent; ask getExtents");
        assert(camera.mEyes.mWorld.mHeight == chain.getShape().mExtent.height
            && "the camera has to be built for the render extent; ask getExtents");

        // Coverage and an upscaler do not meet: an upscaler writes the upscaled image itself and is
        // handed no coverage, so a picture that stops where nothing was hit is `traceGuiTexture`'s.
        assert((camera.mTransparentBackground == 0 || !upscaling())
            && "a frame that stops where nothing was hit belongs to traceGuiTexture, which does not upscale");

        // The frame a hand-over opened, or a new one where nothing was placed.
        FrameRecord& frame = mRing.begin();

        const float sinceLastMs = options.mSinceLast * 1000.0f;

        // What reconstructs this frame, decided once: every switch below reads it, and the same value goes
        // back in the frame result, so what a run reports and what it did are one answer.
        const Reconstruction reconstruction
            = mProfile.reconstructionFor(mUpscaler.getInput(), options.mReconstruction, getExtents());
        frame.mReconstruction = reconstruction;

        // Every history is worthless after a jump no motion vector can describe: through a door, a
        // reprojection would fetch one room onto another. Spent here, by the frame it describes. The frame after
        // an eye lost is not said: it follows every such loss, whose own line stands a frame above it.
        const FramePast past = mDescriber.takePast(options.mLoss);
        if (past.losesAny() && past != FramePast::afterEyeLost())
            Log(Debug::Verbose) << "History reset by " << describe(past);

        const std::optional<FrameBefore> before = mDescriber.reprojectingFrom(past, camera, world.getOrigin());
        Shaders::VisibilityConstants sampled = sampleFrame(
            camera, options, mProfile, reconstruction, world.getCounts(), before.has_value() ? &*before : nullptr);
        world.measureStars(sampled.mStars);

        // The rays the misses are counted against: one a pixel of the traced extent, not the shown one.
        frame.mCountedRays = mCounting ? sampled.mEyes.mWorld.mWidth * sampled.mEyes.mWorld.mHeight : 0u;

        const TraceSubject subject = subjectOf(SubjectParts{ .mScene = world,
            .mMedia = mMedia,
            .mCamera = camera,
            .mSampling = reconstruction.mSampling,
            .mCounts = frame.mCounts,
            .mSunGlare = mDisplay.getGlareCounts() });

        if (past.mReprojectionLost)
            mUpscaler.reset();
        if (past.mEyeLost)
            mDisplay.loseEye();
        else if (past.mExposureLost)
            mDisplay.loseExposure();
        if (past.mWaterLost)
            mMedia.resetRipples();

        GpuTimer& timer = frame.mTimer;

        // What the trace's passes write from the host (ripple impulses, the upscaler's constants, debug
        // lines) rides a batch deferred ahead of the trace's submit, as a placement's rows do.
        Batch written(mDevice.getPool());
        Uploads uploads(written);

        Recording trace = mRing.recordWorld(frame);
        const VkCommandBuffer commands = trace.get();

        // The glare fader's query starts the frame at nothing, ahead of the trace that counts.
        mDisplay.beginGlare(commands);

        // What walked through the water, stepped before the trace reads it and only where the world
        // stands in a sea: one field under every picture of this frame.
        if (subject.mSea)
        {
            const Misc::WorldPosition eye = world.getOrigin().inWorld(camera.mOrigin);
            mMedia.stepRipples(commands, uploads, mRing.getRecordingSlot(), osg::Vec2d(eye.x(), eye.y()),
                described.mWaterSeconds, &timer);
            mMedia.placeRipples(world.getOrigin(), sampled);
            mMedia.synthesiseSea(commands, sampled.mWaterTime, &timer);
        }

        // A fixed exposure is the frame's ahead of the trace, which shows its glows at it.
        const ExposureRule exposure = options.mExposure.value_or(mProfile.mExposure);
        mDisplay.recordFixedExposure(commands, exposure, &timer);

        Image* const deep = mTarget.beginPicture(mDevice, options.mAccumulate > 0);
        Image& target = mTarget.getPicture();

        const TraceResult traced = chain.record(commands,
            TraceRecording{
                .mSubject = subject,
                .mBinSlot = mRing.getRecordingSlot(),
                .mAsked = BinCamera::of(camera),
                .mSampled = sampled,
                .mReconstruction = reconstruction,
                .mExposure = mDisplay.getFrameExposure(),
                .mAccumulate = options.mAccumulate,
                .mSinceLast = options.mSinceLast,
                .mLampChanges = mLampChanges.spend(sampled.mOrigin),
                .mPastLost = past.mReprojectionLost,
                .mTimer = &timer,
            });
        const GBuffer& channels = traced.mInputs.mChannels;

        // Before anything past the trace has a say; `FrameDigest` says why the picture is not enough.
        if (options.mReadBack || mRing.keepsNotFinite())
        {
            // **The direct channel's slot holds the composed frame**: the picture, in the frame's own
            // order, which is what two runs of one frame are held to (`FrameDigest`).
            std::array<const Image*, Shaders::DIGEST_IMAGES> digested{};
            std::uint32_t inFields = 0;
            for (const Channel channel : sEveryChannel)
            {
                const bool composed = channel == Channel::Direct;
                // A channel kept a texel wide holds nothing of the frame's (`ChannelKeeping`).
                digested[indexOf(channel)] = composed ? &chain.getColour()
                    : channels.keepsWhole(channel)    ? &channels.get(channel)
                                                      : nullptr;
                inFields |= !composed && storedInFields(channel) ? 1u << indexOf(channel) : 0u;
            }

            std::array<const Image*, sDenoiserImageCount> denoiser{};
            chain.denoiserWritten(denoiser);

            const DigestImages images(
                digested, inFields, denoiser, VkExtent2D{ sampled.mEyes.mWorld.mWidth, sampled.mEyes.mWorld.mHeight });
            if (options.mReadBack)
                mRing.readDigest(frame, commands, images, sampled.mFrame,
                    FrameDigest{
                        .mJitterX = sampled.mEyes.mWorld.mJitter.x(),
                        .mJitterY = sampled.mEyes.mWorld.mJitter.y(),
                        .mFrameDeltaMs = sinceLastMs,
                        .mReset = reconstruction.upscaled() && mUpscaler.isFresh() ? 1u : 0u,
                    },
                    &timer);
            if (mRing.keepsNotFinite())
                mRing.keepNotFinite(commands, images, sampled.mFrame);
        }

        // The rest of the frame runs over the reconstruction where something upscales and over the trace's
        // own composite where nothing does; the picture is the output's extent either way.
        const HandedImage shown = [&] {
            if (!reconstruction.upscaled())
                return traced.mColour;

            return mUpscaler.record(commands,
                UpscaleInputs{
                    .mColour = traced.mColour,
                    .mSurface = channels.get(Channel::Surface),
                    .mMotion = channels.get(Channel::Motion),
                    .mAlbedo = channels.get(Channel::Albedo),
                    .mSpecularAlbedo = channels.get(Channel::SpecularAlbedo),
                    .mSpecular = channels.get(Channel::Specular),
                    .mLobed = traced.mInputs.mSubject.mMapped,
                    .mMasks = channels.get(Channel::UpscaleMasks),
                    .mEyes = sampled.mEyes,
                    .mPreviousJitter = sampled.mPreviousJitter,
                    .mFrame = sampled.mFrame,
                    .mJitterPhases = reconstruction.mJitterPhases,
                    .mSeconds = options.mSinceLast,
                },
                &timer);
        }();

        mShownRadiance = &mDisplay.record(commands,
            Display{
                .mTrace = traced,
                .mShown = shown,
                .mExtent = mTarget.getExtent(),
                .mSampled = sampled,
                .mTarget = target,
                .mLeftAs = PresentTarget::sResting,
                .mFrame = FrameLook{
                    .mExposure = exposure,
                    .mExposureBias = described.mExposureBias,
                    .mSeconds = options.mWorldSinceLast,
                    .mGlare = described.mGlare,
                    .mInverseGamma = mInverseGamma,
                    .mDither = options.mDither.value_or(mProfile.mDither),
                    .mDeep = deep,
                    .mDebug = options.mDebug,
                    .mDebugVertices = frame.mDebugVertices,
                    .mUploads = uploads,
                    .mTimer = timer,
                },
                .mHdr = isHdr(),
                .mPaperWhiteNits = paperWhiteNits(),
                .mPeakNits = peakNits(),

            });

        // The picture as the curve left it and before the interface.
        if (options.mReadBack)
            mRing.readPicture(frame, commands, target);

        // After the picture and inside the frame's trace, so the hold is the last thing the frame did.
        if (mStress != nullptr)
            mStress->record(commands, frame.mCounts, &timer);

        // Submitted and not waited for: `finishFrame` or `collectFrame` brings the counts and the
        // report back a frame or two late.
        uploads.order();
        written.defer();
        mRing.submit(frame, std::move(trace));

        mDescriber.traced(camera, sampled, world.getOrigin());
    }

    void VulkanRenderer::reservePicture(const std::uint32_t width, const std::uint32_t height)
    {
        assert(width > 0 && height > 0);
        if (width <= mPictureRoom.width && height <= mPictureRoom.height)
            return;

        // **Made with the frame's targets and counted with them**, so the room content stands in is what
        // is left beside them.
        mPictureRoom = VkExtent2D{ std::max(mPictureRoom.width, width), std::max(mPictureRoom.height, height) };
        const VkExtent2D output = mTarget.getExtent();
        createTargets(output.width, output.height);
    }

    SceneSlot VulkanRenderer::addViewScene()
    {
        return mScenes.add();
    }

    void VulkanRenderer::dropViewScene(const SceneSlot scene)
    {
        // Not drained: the scene's objects bury themselves, and a drain idles the whole device.
        mScenes.drop(scene);
    }

    bool VulkanRenderer::traceGuiTexture(
        const GuiSlot texture, const SceneSlot scene, const Viewpoint& view, const GuiTraceOptions& options)
    {
        return tracePicture(
            texture, scene, FrameDescriber::describePicture(view, mScenes.at(scene).getOrigin(), options), options);
    }

    bool VulkanRenderer::tracePicture(const GuiSlot texture, const SceneSlot scene,
        const Shaders::VisibilityConstants& camera, const GuiTraceOptions& options)
    {
        assert(mGui.getTextures().holds(texture) && "a trace into a slot nothing holds");

        const VkExtent2D extent{ camera.mEyes.mWorld.mWidth, camera.mEyes.mWorld.mHeight };
        if (extent.width == 0 || extent.height == 0)
            return false;

        assert(mPictures.holds(extent) && "a picture past the room its view reserved");
        mPictures.trace(PictureTracer::Picture{ .mTexture = texture,
                            .mScene = mScenes.at(scene),
                            .mOfWorld = scene.isWorld(),
                            .mCamera = camera,
                            .mOptions = options,
                            .mProfile = mProfile },
            PictureTracer::Parts{ .mMedia = mMedia, .mDisplay = mDisplay, .mTextures = mGui.getTextures() });
        return true;
    }

    bool VulkanRenderer::takeGuiCopy(const GuiSlot texture, const std::span<std::uint8_t> into)
    {
        return mGui.getTextures().takeCopy(texture, into);
    }

    void VulkanRenderer::finishGuiTraces()
    {
        drain();
    }

    void VulkanRenderer::readPixels(std::vector<std::uint8_t>& pixels)
    {
        assert(mTarget.isOpen());

        const Image& picture = mTarget.getPicture();
        const std::size_t rawBytes = picture.getReadBytes();
        const Rtx::FrameExtents extents = getExtents();
        if (rawBytes == std::size_t{ extents.mOutputWidth } * extents.mOutputHeight * 8)
        {
            std::vector<std::uint16_t> halfs(rawBytes / sizeof(std::uint16_t));
            picture.read(VK_IMAGE_LAYOUT_GENERAL, mReadBack, std::as_writable_bytes(std::span(halfs)));

            const auto halfToFloat = [](std::uint16_t h) noexcept -> float {
                const std::uint32_t sign = (static_cast<std::uint32_t>(h & 0x8000u)) << 16;
                std::uint32_t exp = (h >> 10) & 0x1Fu;
                std::uint32_t mant = h & 0x03FFu;
                std::uint32_t bits = 0;
                if (exp == 0)
                {
                    if (mant != 0)
                    {
                        exp = 1;
                        while ((mant & 0x0400u) == 0)
                        {
                            mant <<= 1;
                            --exp;
                        }
                        mant &= 0x03FFu;
                        bits = sign | ((exp + 112u) << 23) | (mant << 13);
                    }
                    else
                    {
                        bits = sign;
                    }
                }
                else if (exp == 31)
                {
                    bits = sign | 0x7F800000u | (mant << 13);
                }
                else
                {
                    bits = sign | ((exp + 112u) << 23) | (mant << 13);
                }
                float out = 0.0f;
                std::memcpy(&out, &bits, sizeof(float));
                return out;
            };

            const bool hdr = isHdr();
            const auto toSrgbByte = [hdr](float c) noexcept -> std::uint8_t {
                c = std::max(c, 0.0f);
                if (!hdr)
                    return static_cast<std::uint8_t>(std::lround(std::clamp(c, 0.0f, 1.0f) * 255.0f));
                // Smoothly compress HDR highlights (> 0.80) into SDR [0, 1] so save thumbnails & F12 screenshots retain
                // detail
                if (c > 0.80f)
                {
                    const float over = c - 0.80f;
                    c = 0.80f + 0.20f * (over / (over + 0.20f));
                }
                const float srgb = c <= 0.0031308f ? (12.92f * c) : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
                return static_cast<std::uint8_t>(std::lround(std::clamp(srgb, 0.0f, 1.0f) * 255.0f));
            };

            const float invPaperWhite = isHdr() ? (80.0f / paperWhiteNits()) : 1.0f;
            const std::size_t pixelCount = halfs.size() / 4;
            pixels.resize(pixelCount * 4);

            for (std::size_t i = 0; i < pixelCount; ++i)
            {
                const float r = halfToFloat(halfs[i * 4 + 0]) * invPaperWhite;
                const float g = halfToFloat(halfs[i * 4 + 1]) * invPaperWhite;
                const float b = halfToFloat(halfs[i * 4 + 2]) * invPaperWhite;
                const float a = std::clamp(halfToFloat(halfs[i * 4 + 3]), 0.0f, 1.0f);

                pixels[i * 4 + 0] = toSrgbByte(r);
                pixels[i * 4 + 1] = toSrgbByte(g);
                pixels[i * 4 + 2] = toSrgbByte(b);
                pixels[i * 4 + 3] = static_cast<std::uint8_t>(std::lround(a * 255.0f));
            }
            return;
        }

        pixels.resize(rawBytes);
        picture.read(VK_IMAGE_LAYOUT_GENERAL, mReadBack, std::as_writable_bytes(std::span(pixels)));
    }

    std::optional<NotFiniteFrame> VulkanRenderer::takeNotFiniteFrame()
    {
        return mRing.takeNotFiniteFrame();
    }

    void VulkanRenderer::readDeepPixels(std::vector<std::uint16_t>& samples)
    {
        const Image& deep = mTarget.getDeep();
        const VkDeviceSize bytes = deep.getReadBytes();
        assert(bytes % sizeof(std::uint16_t) == 0 && "a deep picture of a texel no whole number of samples");
        samples.resize(bytes / sizeof(std::uint16_t));
        deep.read(VK_IMAGE_LAYOUT_GENERAL, mReadBack, std::as_writable_bytes(std::span(samples)));
    }
}
