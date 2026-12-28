#include "picturetracer.hpp"

#include <cassert>
#include <cmath>
#include <vector>

#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/frame/framesampling.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/display/displaychain.hpp>
#include <components/rtxvulkan/display/tonepass.hpp>
#include <components/rtxvulkan/frame/rendererfilter.hpp>
#include <components/rtxvulkan/frame/tracepast.hpp>
#include <components/rtxvulkan/gui/guitextures.hpp>
#include <components/rtxvulkan/pipeline/graphicspipeline.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>
#include <components/rtxvulkan/scene/devicescene.hpp>
#include <components/rtxvulkan/shaders/shared/counts.h>
#include <components/rtxvulkan/shaders/shared/glare.h>
#include <components/rtxvulkan/trace/tracemedia.hpp>
#include <components/rtxvulkan/trace/tracepasses.hpp>
#include <components/rtxvulkan/trace/tracerecording.hpp>
#include <components/rtxvulkan/trace/tracesubject.hpp>

namespace Rtx
{
    PictureTracer::PictureTracer(const Device& device, const TracePasses& passes, const RadianceWidth radiance)
        : mDevice(device)
        , mChain(device, passes, 1)
        , mRadiance(radiance)
        , mMasks(passes.mMasks)
        , mCounts(Buffer::deviceLocal(
              device.getMakers(), sizeof(Shaders::FrameCounts), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "picture counts"))
        , mGlareCounts(Buffer::deviceLocal(device.getMakers(), sizeof(Shaders::SunGlareCount),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "picture sun glare counts"))
        , mZones(device.getGraveyard(), device.getZoneCounters(), device.getFaults(), false)
    {
    }

    namespace
    {
        ImageDescription targetDescription(const VkExtent2D room)
        {
            return ImageDescription{ .mWidth = room.width,
                .mHeight = room.height,
                .mFormat = PresentTarget::sShownFormat,
                .mUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT };
        }

        /// What the chain of `shape` declares for its arena, which `resize` makes it of and `bytesAt`
        /// measures.
        std::vector<ArenaImage> sharedOf(const ChainShape& shape)
        {
            std::vector<ArenaImage> declared;
            // One bounce ray, which every picture traces (`SamplingSwitches::mBounceRays`).
            TraceChain::declareShared(shape, 1, declared);
            return declared;
        }
    }

    ChainShape PictureTracer::shapeAt(const VkExtent2D room, const RadianceWidth radiance, const UpscaleMasks masks)
    {
        return ChainShape{ .mExtent = room,
            .mRadiance = radiance,
            .mPast = TracePast::Dropped,
            .mFilter = RendererFilter::Runs,
            .mMasks = masks };
    }

    VkDeviceSize PictureTracer::bytesAt(const Device& device, const ChainShape& shape)
    {
        return TraceChain::bytesAt(device, shape) + ImageArena::bytesFor(device.getLogical(), sharedOf(shape))
            + Image::bytesFor(device.getLogical(), targetDescription(shape.mExtent));
    }

    void PictureTracer::resize(const VkExtent2D room)
    {
        if (isAt(room))
            return;

        const ChainShape shape = shapeAt(room, mRadiance, mMasks);
        mArena = ImageArena(mDevice.getMakers(), sharedOf(shape));
        mChain.resize(shape, ArenaRun(mArena, 0, mArena.size()));
        mTarget = Image(MemoryUse::Frame, mDevice.getMakers(), targetDescription(room), "view target");
    }

    void PictureTracer::release()
    {
        mChain.release();
        mArena = ImageArena();
        mTarget = Image();
    }

    void PictureTracer::trace(const Picture& asked, const Parts& parts)
    {
        const Shaders::VisibilityConstants& camera = asked.mCamera;
        const GuiTraceOptions& options = asked.mOptions;
        DeviceScene& traced = asked.mScene;

        // The camera's own extent is how much of the texture the picture fills.
        const VkExtent2D extent{ camera.mEyes.mWorld.mWidth, camera.mEyes.mWorld.mHeight };
        assert(holds(extent) && "a picture larger than the chain was grown to");

        // `VisibilityConstants::mTransparentBackground` says why: over the interface the backdrop
        // is the picture's alpha, which is one number, and a medium in front of it asks for three.
        assert((camera.mTransparentBackground == 0
                   || (camera.mFogExtinction == 0.0f && !(camera.mFogEdge > 0.0f) && std::isinf(camera.mWaterLevel)))
            && "a picture laid over the interface that stands in air or water");

        // Nothing puts a picture together across frames, so nothing jitters it, and it has no frame
        // before it.
        const Reconstruction reconstruction = Reconstruction::forPicture();
        const TraceSubject subject = subjectOf(SubjectParts{ .mScene = traced,
            .mMedia = parts.mMedia,
            .mCamera = camera,
            .mSampling = reconstruction.mSampling,
            .mCounts = mCounts,
            .mSunGlare = mGlareCounts });
        Shaders::VisibilityConstants sampled
            = sampleFrame(camera, FrameOptions{}, asked.mProfile, reconstruction, traced.getCounts(), nullptr);
        traced.measureStars(sampled.mStars);

        // The world's ripple field where the picture is of the world, which is the one place it
        // could have a wake in it; a subject of its own stands in no sea.
        if (asked.mOfWorld)
            parts.mMedia.placeRipples(traced.getOrigin(), sampled);

        mZones.beginFrame(sPictureCheckpoint | ++mPictures);
        Batch trace(mDevice.getPool());
        {
            const VkCommandBuffer commands = trace.getCommands();
            if (subject.mSea)
                parts.mMedia.synthesiseSea(commands, sampled.mWaterTime, nullptr);

            // A doll and a map tile are one frame with no frame before them, so every history says
            // so: the accumulator becomes a pass-through handing on the largest variance there is,
            // which is what tells the cascade to filter as widely as it can.
            const TraceResult picture = mChain.record(commands,
                TraceRecording{
                    .mSubject = subject,
                    .mBinSlot = FrameSlot{},
                    .mAsked = BinCamera::of(camera),
                    .mSampled = sampled,
                    .mReconstruction = reconstruction,
                    .mExposure = parts.mDisplay.getPictureExposure(),
                    .mPastLost = true,
                    .mTimer = &mZones,
                });

            // The puffs over the picture — a torch's flame in a doll's hand is a sprite — and the
            // curve, and nothing else: a picture is measured off nothing, mapped with no share and
            // spread by no lens, because a map tile is a diagram and the same armour must be the
            // same brightness in two windows.
            parts.mDisplay.record(commands,
                Display{
                    .mTrace = picture,
                    .mShown = picture.mColour,
                    .mExtent = extent,
                    .mSampled = sampled,
                    .mTarget = mTarget,
                    .mLeftAs = Use::sCopyRead,
                });

            // Borrowed rather than transitioned: where a GUI texture rests between writes is
            // `GuiTextures`' to say. Premultiplied, which is what the curve writes a picture as:
            // `ToneConstants::mBackdrop` says why.
            parts.mTextures.writeWith(
                asked.mTexture, AlphaForm::Premultiplied, commands, [&](const Image& into, VkImageLayout layout) {
                    assert(extent.width <= into.getWidth() && extent.height <= into.getHeight());

                    // Cleared only where the picture does not cover the texture, so the rest is the
                    // clear colour and not what a wider picture left there. Clear and copy are both
                    // transfer writes, which nothing orders, so the clear is left as what the copy meets.
                    if (extent.width < into.getWidth() || extent.height < into.getHeight())
                        into.clear(commands, Use::sTransferWrite,
                            VkClearColorValue{ .float32
                                = { options.mClear[0], options.mClear[1], options.mClear[2], options.mClear[3] } },
                            Use::sCopyWrite);

                    assert(layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL
                        && "a texture lent in another layout than a copy takes");
                    const VkOffset3D bounds{ static_cast<std::int32_t>(extent.width),
                        static_cast<std::int32_t>(extent.height), 1 };
                    const VkImageBlit blit{
                        .srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                        .srcOffsets = { { 0, 0, 0 }, bounds },
                        .dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
                        .dstOffsets = { { 0, 0, 0 }, bounds },
                    };
                    vkCmdBlitImage(commands, mTarget.getHandle(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        into.getHandle(), layout, 1, &blit, VK_FILTER_NEAREST);
                });

            if (options.mReadBack)
                parts.mTextures.readBackWith(asked.mTexture, commands);
        }
        trace.defer();

        // The value the batch rides: the next submit this pool makes, whichever that is, which is
        // what the tables it reads were named when they were handed out above.
        traced.notePictureRide(traced.getSlot(), mDevice.getTimeline().getNext());
    }
}
