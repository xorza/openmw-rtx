#include "spritetraces.hpp"

#include <cassert>

#include <components/rtx/renderer/framezone.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/pipeline/tracepipeline.hpp>

#include "traceinputs.hpp"
#include "tracekernels.hpp"

namespace Rtx
{
    void recordSpriteShelter(const VkCommandBuffer commands, const SpriteLaunch& sprites)
    {
        if (sprites.mCount == 0)
            return;

        const GpuZone timed(sprites.mTimer, commands, FrameZone::Shelter);

        // One invocation a sprite, over the bin's own copy of the list.
        const TracePipeline<NoConstants>& shelter = sprites.mKernels.launch(Launch::SpriteShelter, sprites.mTuple);
        bind(commands, shelter);
        shelter.traceRays(commands, sprites.mCount, 1);

        // The shade reads and writes what this zeroed, from a dispatch.
        handOver(commands, Use::sBufferShaderReadWrite, Use::sBufferComputeReadWrite);
    }

    void recordSpriteEmitters(const VkCommandBuffer commands, const SpriteLaunch& emitters)
    {
        if (emitters.mCount == 0)
            return;

        const GpuZone timed(emitters.mTimer, commands, FrameZone::Emitters);

        const TracePipeline<NoConstants>& launch = emitters.mKernels.launch(Launch::SpriteEmitters, emitters.mTuple);
        bind(commands, launch);
        launch.traceRays(commands, emitters.mCount, 1);

        // Read by the trace and by the puffs' composite, both launches.
        handOver(commands, Use::sBufferShaderReadWrite, Use::sBufferShaderRead);
    }

    void recordSpriteComposite(const VkCommandBuffer commands, const PuffComposite& what)
    {
        const VkExtent2D extent = what.mExtent;
        assert(extent.width <= what.mShown.getWidth() && "a picture wider than the image it is drawn into");
        assert(extent.height <= what.mShown.getHeight() && "a picture taller than the image it is drawn into");

        // Its own zone and not the bin's `sprites`, so a report says what the march at the shown
        // extent costs apart from what binning the sprites over the traced one does.
        const GpuZone timed(what.mTimer, commands, FrameZone::Puffs);

        const TracePipeline<Shaders::PuffConstants>& composite = what.mKernels.spriteComposite();
        bind(commands, composite);
        what.mInputs.pushComposite(commands, what.mTrace, what.mShown);
        composite.push(commands,
            Shaders::PuffConstants{ .mShown = Shaders::Eyes{
                                        .mWorld = Shaders::cameraOnGrid(what.mEyes.mWorld, extent.width, extent.height),
                                        .mArms = Shaders::cameraOnGrid(what.mEyes.mArms, extent.width, extent.height),
                                    } });

        // One invocation a traced pixel, which composites the shown pixels over it —
        // `spritecomposite.rgen` says why.
        composite.traceRays(commands, what.mEyes.mWorld.mWidth, what.mEyes.mWorld.mHeight);
    }
}
