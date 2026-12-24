#include "spritepasses.hpp"

#include <cassert>
#include <cstdint>

#include <components/rtx/renderer/framezone.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>

namespace Rtx
{
    SpriteBinPass::SpriteBinPass(const Device& device)
        : mLayout(computeLayout<Shaders::SpriteBinConstants>(device, {}))
        , mRects(device, { .mLayout = mLayout, .mModule = "spriterects.comp.spv", .mName = "sprite rects" })
        , mStarts(device, { .mLayout = mLayout, .mModule = "spritestarts.comp.spv", .mName = "sprite starts" })
        , mRuns(device, { .mLayout = mLayout, .mModule = "spriteruns.comp.spv", .mName = "sprite runs" })
    {
    }

    Shaders::SpriteBinFrame SpriteBinPass::frameOf(const Shaders::Camera& camera)
    {
        const float halfWidth = camera.mBasis.mRight.length();
        const float halfHeight = camera.mBasis.mUp.length();
        return Shaders::SpriteBinFrame{
            .mRight = camera.mBasis.mRight / halfWidth,
            .mUp = camera.mBasis.mUp / halfHeight,
            .mHalfWidth = halfWidth,
            .mHalfHeight = halfHeight,
        };
    }

    void SpriteBinPass::record(VkCommandBuffer commands, const Shaders::SpriteBinConstants& bin, const Buffer& list,
        const Buffer& presence, GpuTimer* const timer) const
    {
        assert(bin.mCamera.mWidth > 0 && "a bin over a frame with no pixels");
        assert(bin.mCamera.mHeight > 0 && "a bin over a frame with no pixels");
        assert(bin.mSprites != 0 && bin.mEmitters != 0 && bin.mRects != 0 && bin.mList != 0 && bin.mReport != 0
            && bin.mPresences != 0 && bin.mPresence != 0 && "a bin over a table addressed as nothing");

        const std::uint32_t tiles = Shaders::spriteTilesIn(bin.mCamera.mWidth, bin.mCamera.mHeight);

        // The one place the list's length and the capacity the shader is told meet: a buffer
        // shorter than their sum is three dispatches writing past the end of it, where a capacity
        // smaller than the runs need is only a slow frame.
        assert(list.getSize() >= (VkDeviceSize{ tiles } + 1 + bin.mCapacity) * sizeof(std::uint32_t)
            && "a sprite list shorter than its starts and its capacity together");

        const GpuZone timed(timer, commands, FrameZone::Sprites);

        // The counts start at nothing. The head is `tiles + 1` entries, and the fill is the device's rather than a
        // memset of the host's: it is the one cost that scales with the tile count whatever the sprites do. Whatever
        // the queue last did to this copy is behind the head barrier `CommandPool::begin` recorded (a host wait on the
        // fence is no dependency on the queue).
        list.clear(commands, (VkDeviceSize{ tiles } + 1) * sizeof(std::uint32_t));
        assert(
            presence.getSize() >= VkDeviceSize{ tiles } * sizeof(std::uint32_t) && "a presence shorter than its tiles");
        presence.clear(commands, VkDeviceSize{ tiles } * sizeof(std::uint32_t));
        handOver(commands, Use::sBufferClearWrite, Use::sBufferComputeReadWrite);

        // A frame with no sprites and nothing to be met has nothing to count and no run to fill,
        // and the scan below is what writes the starts it still has to have. The spheres take the
        // invocations after the last sprite's.
        if (const std::uint32_t bounded = bin.mCount + bin.mPresenceCount; bounded > 0)
        {
            dispatch(commands, mRects, bin,
                Groups::along(bounded * Shaders::SPRITE_BIN_LANES, Shaders::SPRITE_BIN_WORKGROUP));
            handOver(commands, Use::sBufferComputeWrite, Use::sBufferComputeReadWrite);
        }

        dispatch(commands, mStarts, bin, Groups{});

        // The runs read the starts, and the host reads the report after the fence — which a fence
        // alone does not make visible, so the host's read is named here.
        handOver(commands, Use::sBufferComputeWrite,
            BufferUse{ Use::sBufferComputeReadWrite.mStage | Use::sBufferHostRead.mStage,
                Use::sBufferComputeReadWrite.mAccess | Use::sBufferHostRead.mAccess });

        if (bin.mCount > 0)
            dispatch(commands, mRuns, bin,
                Groups::along(tiles * Shaders::SPRITE_RUNS_LANES, Shaders::SPRITE_RUNS_WORKGROUP));

        // The trace reads the list from its generation shader, and a picture's does the same.
        handOver(commands, Use::sBufferComputeWrite, Use::sBufferShaderRead);
    }

    SpriteShadePass::SpriteShadePass(const Device& device)
        : mShadeLayout(computeLayout<Shaders::SpriteShadeConstants>(device, {}))
        , mShade(device, { .mLayout = mShadeLayout, .mModule = "spriteshade.comp.spv", .mName = "sprite shade" })
    {
    }

    void SpriteShadePass::record(
        VkCommandBuffer commands, const Shaders::SpriteShadeConstants& shade, GpuTimer* const timer) const
    {
        assert(shade.mSprites != 0 && shade.mEmitters != 0 && shade.mOrder != 0
            && "a shading over a table addressed as nothing");
        assert(shade.mLights >= 1 && "a shading by no light");
        assert(shade.mLights <= Shaders::SPRITE_SHADE_LIGHTS && "a shading by a light the kernel has none of");

        // A frame with no emitters has nothing to shade, and the sprites it has none of carry the
        // nought they were built with.
        if (shade.mEmitterCount == 0 || shade.mCount == 0)
            return;

        const GpuZone timed(timer, commands, FrameZone::Shade);

        // One workgroup per emitter per light the frame has, and the ones with nothing to do exit at once: the count is
        // tens, so that is cheaper than a host pass that worked out which to launch. Whatever the queue last did to
        // this copy is behind the head barrier `CommandPool::begin` recorded; the host's write of the emitters is
        // behind the submit.
        dispatch(commands, mShade, shade, Groups{ .mX = shade.mEmitterCount * shade.mLights });

        // The bin reads the sprites next and the trace reads them after that.
        handOver(commands, Use::sBufferComputeWrite, Use::sBufferShaderRead);
    }
}
