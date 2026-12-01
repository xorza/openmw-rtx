#include "tracechain.hpp"

#include <cassert>
#include <optional>

#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/denoise/denoised.hpp>
#include <components/rtxvulkan/device/handles.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/formats.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/frame/framestep.hpp>
#include <components/rtxvulkan/frame/rendererfilter.hpp>
#include <components/rtxvulkan/scene/devicescene.hpp>
#include <components/rtxvulkan/scene/scenebuffers.hpp>
#include <components/rtxvulkan/scene/spritesource.hpp>
#include <components/rtxvulkan/shaders/shared/composite.h>
#include <components/rtxvulkan/shaders/shared/fields.h>

#include "spritetraces.hpp"
#include "stages.hpp"
#include "tracemedia.hpp"
#include "tracepasses.hpp"
#include "tracerecording.hpp"
#include "wavepass.hpp"

namespace Rtx
{
    namespace
    {
        /// What the composite writes the frame into, in its own order and at its own width.
        ImageDescription composedDescription(
            const std::uint32_t width, const std::uint32_t height, const RadianceWidth radiance)
        {
            return ImageDescription{ .mWidth = width,
                .mHeight = height,
                .mFormat = radianceFormat(radiance),
                .mUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT };
        }

        /// The frame's shape, which the display copies the composed frame into and lays the puffs
        /// over: a transfer's target, a storage image and sampled, and read back as the composed
        /// frame is (`Testing::RendererProbe::readShownRadiance`).
        ImageDescription canvasDescription(
            const std::uint32_t width, const std::uint32_t height, const RadianceWidth radiance)
        {
            return ImageDescription{ .mWidth = width,
                .mHeight = height,
                .mFormat = radianceFormat(radiance),
                .mUsage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                    | VK_IMAGE_USAGE_TRANSFER_SRC_BIT };
        }

        /// How many scratch images the filter takes of a chain's arena under `filter`.
        std::size_t scratchCountOf(const RendererFilter filter)
        {
            return filter == RendererFilter::Runs ? DenoiseHistory::getScratchCount() : 0;
        }

        ImageDescription sumDescription(const std::uint32_t width, const std::uint32_t height)
        {
            return ImageDescription{ .mWidth = width,
                .mHeight = height,
                .mFormat = toVulkanFormat(COMPOSITE_SUM_FORMAT),
                .mUsage = VK_IMAGE_USAGE_STORAGE_BIT };
        }
    }

    TraceChain::TraceChain(const Device& device, const TracePasses& passes, const std::uint32_t bins)
        : mDevice(device)
        , mPasses(passes)
    {
        assert(bins >= 1 && "a sprite bin past the frames in flight");
        assert(bins <= sFrameSlots && "a sprite bin past the frames in flight");
        mBins.reserve(bins);
        for (std::uint32_t at = 0; at < bins; ++at)
            mBins.emplace_back(device, passes.mSpriteShade, passes.mSpriteBin);
    }

    void TraceChain::resize(const ChainShape& shape, const ArenaRun& shared)
    {
        const RendererFilter filter = shape.mFilter;
        assert(shape.mExtent.width > 0);
        assert(shape.mExtent.height > 0);
        assert(shape.mMasks == mPasses.mMasks && "a chain shaped for other masks than its kernels write");
        assert(
            shared.size() == getSharedCount(filter) && "the chain's shared images were not placed as it declared them");

        const std::size_t scratchCount = scratchCountOf(filter);
        const ArenaRun stages(shared, 0, GBuffer::sStageImages);
        const ArenaRun scratch(shared, GBuffer::sStageImages, scratchCount);
        mCanvas = ArenaRun(shared, GBuffer::sStageImages + scratchCount, 1);

        if (isBuilt())
        {
            assert(shape == mShape && "a chain that stands asked for another shape, which its owner lets go of first");
            mChannels->place(mDevice, mPasses.mChannels, stages);
            if (mDenoise.has_value())
                mDenoise->place(scratch);
            return;
        }

        mShape = shape;
        const std::uint32_t width = shape.mExtent.width;
        const std::uint32_t height = shape.mExtent.height;

        // **The denoiser's images at the width the fields are stored at**, which is the frame's
        // rounded up to even (`fieldColumns`); each channel at its own (`GBuffer`), and the fog's
        // froxels at the frame's. The frame before's surfaces are kept only for a filter that reads
        // them.
        mChannels.emplace(mDevice, mPasses.mChannels, width, height, shape.mRadiance,
            ChannelKeeping{ .mPast = shape.mPast, .mFilter = filter, .mMasks = shape.mMasks }, stages);
        mFogVolume.emplace(mDevice, mPasses.mFog, width, height, shape.mPast);
        if (filter == RendererFilter::Runs)
        {
            mDenoise.emplace(mDevice, shape.mPast);
            mDenoise->resize(Shaders::storedWidth(width), height);
            mDenoise->place(scratch);
        }
        mComposed = Image(MemoryUse::Frame, mDevice, composedDescription(width, height, shape.mRadiance), "composed");

        // Dropped rather than resized, because most runs never make one: sixteen bytes a pixel is
        // worth it to the reference mode and nothing to a window. The first averaging trace asks.
        dropSum();
    }

    void TraceChain::release()
    {
        mShape = ChainShape{};
        mChannels.reset();
        mFogVolume.reset();
        mDenoise.reset();
        mComposed = Image();
        dropSum();
    }

    VkDeviceSize TraceChain::bytesAt(const Device& device, const ChainShape& shape)
    {
        const std::uint32_t width = shape.mExtent.width;
        const std::uint32_t height = shape.mExtent.height;
        const VkDeviceSize history = shape.mFilter == RendererFilter::Runs
            ? DenoiseHistory::bytesAt(device, Shaders::storedWidth(width), height, shape.mPast)
            : 0;
        return GBuffer::bytesAt(device, width, height, shape.mRadiance,
                   ChannelKeeping{ .mPast = shape.mPast, .mFilter = shape.mFilter, .mMasks = shape.mMasks })
            + FogVolume::bytesAt(device, width, height, shape.mPast) + history
            + Image::bytesFor(device, composedDescription(width, height, shape.mRadiance));
    }

    void TraceChain::declareShared(
        const ChainShape& shape, const std::uint32_t bounceRays, std::vector<ArenaImage>& into)
    {
        const std::uint32_t width = shape.mExtent.width;
        const std::uint32_t height = shape.mExtent.height;
        GBuffer::declareStages(width, height, bounceRays, into);
        if (shape.mFilter == RendererFilter::Runs)
            DenoiseHistory::declareScratch(Shaders::storedWidth(width), height, into);
        into.push_back(ArenaImage{ .mDescription = canvasDescription(width, height, shape.mRadiance),
            .mSpan = spanOf(FrameStep::Display, FrameStep::Display),
            .mName = "puff canvas" });
    }

    std::size_t TraceChain::getSharedCount(const RendererFilter filter)
    {
        return GBuffer::sStageImages + scratchCountOf(filter) + 1;
    }

    void TraceChain::denoiserWritten(std::array<const Image*, sDenoiserImageCount>& into) const
    {
        if (mDenoise.has_value())
            mDenoise->written(into);
        else
            into.fill(nullptr);
    }

    VkDeviceSize TraceChain::sumBytesAt(const Device& device, const std::uint32_t width, const std::uint32_t height)
    {
        return Image::bytesFor(device, sumDescription(width, height));
    }

    TraceResult TraceChain::record(const VkCommandBuffer commands, const TraceRecording& what)
    {
        assert(isBuilt() && "a trace into a chain that has no extent");
        assert(
            (mShape.mPast == TracePast::Kept || (what.mPastLost && what.mSampled.mPrevious.mForward == Shaders::vec3()))
            && "a trace that reads a past, into a chain that keeps one image a pair");

        // Each denoiser's history is worthless until the next trace that reads it, which is only
        // where the wavelet runs: a frame that filters nothing turns every filter fresh in its
        // turn. The air's is read by every trace, and the basis of nothing the frame carries says
        // so to it.
        if (what.mPastLost && mDenoise.has_value())
            mDenoise->reset();

        // Made by the first trace that averages, and that trace is the one that fills it: the first
        // write needs no contents and nothing to wait on, and every trace after reads what the last
        // left, which the head barrier `CommandPool::begin` recorded orders and makes visible.
        if (what.mAccumulate > 0 && mSum.isEmpty())
        {
            mSum = Image(MemoryUse::Frame, mDevice, sumDescription(mShape.mExtent.width, mShape.mExtent.height), "sum");
            mSum.transition(commands, Use::sUndefined, Use::sComputeReadWrite);
        }

        assert((!what.mSubject.mSea || what.mSubject.mMedia.getWaves().holds(what.mSampled.mWaterTime))
            && "a trace of a sea its owner did not synthesise first (`TraceMedia::synthesiseSea`)");

        // The one wait of a trace, ahead of its first launch: the kernels a frame draws with stand from here on, and
        // every launch and stage below runs the one tuple, whichever lands while they are recorded.
        const TraceTuple tuple = mPasses.mKernels.tupleFor(what.mSubject);

        // The sprite tiles are screen space, so they belong to the camera and not to the scene. Binned on the device
        // into this trace's own bin, ahead of the trace that reads it, for a camera that draws no sprites as well: the
        // bin is also where the tiles learn which media and additive surfaces a ray through them can meet.
        //
        // Taken, then the block, then the shelter, then the bin: the block carries the bin's table by address, which it
        // has once the table is taken; the shelter launch reads the block and zeroes the drops under a roof; and the
        // shade and the bin read what is left.
        assert(what.mBinSlot.get() < mBins.size() && "a trace slot this chain keeps no bin for");
        SpriteBin& bin = mBins[what.mBinSlot.get()];
        const bool drawsSprites = what.mSubject.mDrawsSprites;
        SpriteSource sprites = what.mSubject.mScene.getBuffers().describeSprites(what.mSubject.mScene.getSlot());
        if (!drawsSprites)
        {
            sprites.mSpriteCount = 0;
            sprites.mEmitterCount = 0;
        }
        bin.take(commands, sprites, what.mAsked.mCamera);

        // After the take, which may have grown the tables, and once: the frame block and the display read the one
        // set (`VisibilityInputs::mSprites`).
        const SpriteTables tables = bin.getTables();

        // **Every pair turns here, once a trace and ahead of everything that binds a set**: the channels' held
        // surfaces and lamp lists, and the air's point pair. The air's for a trace that reads it (`Shaders::AIR_*`),
        // which the bin just said by whether a puff is lit: its volume rests for one nothing reads it in, whose
        // next trace then has no history.
        mChannels->turn(what.mSampled.mEyes.mWorld.mWidth, what.mSampled.mEyes.mWorld.mHeight);
        std::uint32_t air = (what.mSampled.mFogExtinction > 0.0f ? Shaders::AIR_SCATTERS : 0u)
            | (tables.mLitPuffs || what.mSubject.mSeenThrough ? Shaders::AIR_LIGHTS : 0u);
        if (air == 0)
            mFogVolume->rest();
        else if (mFogVolume->turn())
            air |= Shaders::AIR_HISTORY;
        const VisibilityInputs inputs{ .mSubject = what.mSubject,
            .mChannels = *mChannels,
            .mFogVolume = *mFogVolume,
            .mExposure = what.mExposure,
            .mSprites = tables,
            .mAir = air };

        const bool denoised = what.mReconstruction.mFilter == LightFilter::Renderer;
        assert((!denoised || mDenoise.has_value()) && "the renderer's filter asked of a chain that keeps none");
        assert((what.mSampled.mPaneTracks != 0u) == (mShape.mFilter == RendererFilter::Runs)
            && "a frame that stores the pane filter's tracks where the chain keeps them a texel wide, or the other "
               "way");

        mPasses.mInputs.write(commands, inputs, what.mSampled);

        // **Set 0 pushed twice a trace**: for the launches here, ahead of the sprites' two, and for the stages
        // behind the bin, whose kernels bind sets of their own at the stages' bind point. The air's two launches
        // read what stands pushed for the sprites'.
        mPasses.mInputs.push(commands, TraceBind::Launches, inputs);
        if (drawsSprites)
        {
            // Nearly every frame has no shelter in it: nothing falls, or what falls is the kind a roof does not
            // stop.
            if (what.mSampled.mShelterHeight > 0.0f)
                recordSpriteShelter(commands,
                    SpriteLaunch{ .mKernels = mPasses.mKernels,
                        .mTuple = tuple,
                        .mCount = sprites.mSpriteCount,
                        .mTimer = what.mTimer });
            recordSpriteEmitters(commands,
                SpriteLaunch{ .mKernels = mPasses.mKernels,
                    .mTuple = tuple,
                    .mCount = sprites.mEmitterCount,
                    .mTimer = what.mTimer });
        }
        bin.record(commands,
            Binning{
                .mSource = sprites,
                .mSeen = what.mAsked,
                .mTimer = what.mTimer,
            });

        mChannels->begin(commands,
            ChannelWrites{
                .mPuffs = tables.mPuffs, .mFill = what.mSampled.mBounceRays != 0, .mLobe = what.mSubject.mMapped });
        mPasses.mInputs.push(commands, TraceBind::Stages, inputs);
        mFogVolume->record(commands,
            FogVolume::Passes{ .mKernels = mPasses.mKernels,
                .mTuple = tuple,
                .mPixels = VkExtent2D{ what.mSampled.mEyes.mWorld.mWidth, what.mSampled.mEyes.mWorld.mHeight },
                .mAir = air,
                .mTimer = what.mTimer });
        recordStages(commands,
            StagesRun{ .mKernels = mPasses.mKernels,
                .mChannels = *mChannels,
                .mTuple = tuple,
                .mConstants = what.mSampled,
                .mTimer = what.mTimer });
        mChannels->handOver(commands);

        // Where the bounce, the lobe's light and the layers' ended up: the filters' answers, or the
        // channels the trace wrote where nothing filtered them. **An unfiltered frame still turns
        // the histories**, with nothing running, so every filter is fresh at its next run: without
        // the turn, that run would read the history of the frame before this one as last frame's.
        if (!denoised && mDenoise.has_value())
            mDenoise->turn(TemporalFlags{}, what.mSampled.mFrame);

        // A denoised frame nothing sums is composed where the cascade ends, in its last level, with no level written
        // for the composite to read back (`atrouscompose.comp`), and a split water pixel blended behind it
        // (`SplitBlendPass`); the composite stays for a frame nothing filtered, and a sum.
        const bool composesInCascade = denoised && what.mAccumulate == 0;
        // Every frame writes it whole, so what the last frame left is discarded; the head barrier
        // `CommandPool::begin` recorded orders this after the last frame's reads.
        mComposed.transition(commands, Use::sUndefined, Use::sComputeWrite);
        const DenoisePasses::Request request{ .mSampled = what.mSampled,
            .mMapped = inputs.mSubject.mMapped,
            .mLamps = inputs.mSubject.mLamps,
            .mSea = inputs.mSubject.mSea,
            .mReconstruction = what.mReconstruction,
            .mExposure = what.mExposure,
            .mSinceLast = what.mSinceLast,
            .mLampChanges = what.mLampChanges };
        std::optional<Denoised> resolved;
        if (composesInCascade)
            mPasses.mDenoise.recordComposing(commands, *mDenoise, *mChannels, request, mComposed, what.mTimer);
        else if (denoised)
            resolved.emplace(mPasses.mDenoise.record(commands, *mDenoise, *mChannels, request, what.mTimer));
        else
            resolved.emplace(Denoised::unfiltered(*mChannels, what.mSampled.mBounceRays != 0));

        // **On every frame the cascade did not compose**, from the channels, whatever filtered them:
        // a trace split into stages holds no pixel's whole light in one place, and the frame returns
        // to its own order here.
        if (resolved.has_value())
            mPasses.mComposite.record(commands, *mChannels, *resolved, mSum.isEmpty() ? nullptr : &mSum,
                Shaders::CompositeConstants{
                    .mWidth = what.mSampled.mEyes.mWorld.mWidth,
                    .mHeight = what.mSampled.mEyes.mWorld.mHeight,
                    .mAccumulate = what.mAccumulate,
                    .mLobed = inputs.mSubject.mMapped ? 1u : 0u,
                    .mFrame = what.mSampled.mFrame,
                    .mInterleave = what.mReconstruction.mSampling.mWaterInterleave ? 1u : 0u,
                },
                mComposed, what.mTimer);

        // Whatever comes next reads what the composite or the cascade just wrote. The frame's scope
        // is the wider of the two — an upscaler, a lens and a curve against a picture's one curve —
        // and covers both. The upscaler's masks with it, which the same pass wrote and an upscaler
        // samples.
        handOver(commands, Use::sBufferComputeWrite,
            BufferUse{ Use::sAnyGeneralRead.mStage, Use::sAnyGeneralRead.mAccess | Use::sAnyShaderRead.mAccess });

        return TraceResult{ .mInputs = inputs,
            .mColour = HandedImage{ .mImage = mComposed, .mLeftAs = Use::sAnyGeneralRead },
            .mCanvas = HandedImage{ .mImage = mCanvas[0], .mLeftAs = mCanvas.firstUseOf(0) } };
    }
}
