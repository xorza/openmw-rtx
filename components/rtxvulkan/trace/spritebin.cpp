#include "spritebin.hpp"

#include <cassert>
#include <cstdint>
#include <optional>

#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/bufferusage.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>
#include <components/rtxvulkan/shaders/shared/spritebin.h>
#include <components/rtxvulkan/shaders/shared/spriteshade.h>

#include "spritepasses.hpp"

namespace Rtx
{
    namespace
    {
        /// What the tile list is made for: a table the device fills, and a copy's source, which costs no memory and
        /// lets a test read back which tiles a bin left unbinned.
        constexpr VkBufferUsageFlags sTileListUsage = sTableFilledUsage | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    }

    SpriteBin::SpriteBin(const Device& device, const SpriteShadePass& shading, const SpriteBinPass& pass)
        : mDevice(device)
        , mShading(shading)
        , mPass(pass)
        , mSprites(device.getMakers(), BufferKind::DeviceLocal, sTableFilledUsage, "binned sprites")
        , mEmitterFrames(device.getMakers(), BufferKind::DeviceLocal, sTableUsage, "emitter frames")
        , mOrder(device.getMakers(), BufferKind::DeviceLocal, sTableUsage, "sprite order")
        , mRects(device.getMakers(), BufferKind::DeviceLocal, sTableUsage, "sprite rects")
        , mTileList(device.getMakers(), BufferKind::DeviceLocal, sTileListUsage, "sprite tile list")
        , mPresence(device.getMakers(), BufferKind::DeviceLocal, sTableFilledUsage, "sprite presence")
        , mReport(Buffer::readBack(device.getMakers(), sizeof(std::uint32_t), sTableUsage, "sprite report"))
    {
        // Every table exists from here, whether or not anything is binned: a frame carries the
        // address of the sprites and the list, and a scene with no sprites bins none.
        for (GrowableBuffer* table : { &mSprites, &mEmitterFrames, &mOrder, &mRects, &mTileList, &mPresence })
            table->ensure(0);
        mReport.writable<std::uint32_t>(0, 1).front() = 0;
    }

    SpriteTables SpriteBin::take(
        const VkCommandBuffer commands, const SpriteSource& source, const Shaders::Camera& camera)
    {
        const Timeline& timeline = mDevice.getTimeline();
        const std::uint32_t count = source.mSpriteCount;
        const VkDeviceSize bytes = VkDeviceSize{ count } * sizeof(Shaders::GpuSprite);

        // At twice the high-water mark past it, as every table a frame writes: a storm thickens by a
        // few sprites a frame, and a table sized to each count would be made again on every one.
        mSprites.ensure(bytes);
        mOrder.ensure(VkDeviceSize{ count } * Shaders::SPRITE_SHADE_LIGHTS * sizeof(std::uint64_t));
        mRects.ensure(VkDeviceSize{ count } * sizeof(Shaders::uvec2));
        mEmitterFrames.ensure(VkDeviceSize{ source.mEmitterCount } * sizeof(Shaders::GpuEmitterFrame));
        mPresence.ensure(VkDeviceSize{ Shaders::spriteTilesIn(camera.mWidth, camera.mHeight) } * sizeof(std::uint32_t));

        // Sized from what the last bin here said it needed, with room over it, because the need is only known once the
        // tiles are counted on the device. Read where the host has waited past the submit the report rode, so which
        // frame first reads a report is a function of the frames and not of the clock; a bin whose report is not yet
        // waited for keeps its capacity. Here with the rest, because the frame block carries this table's address too.
        const std::optional<SpriteListSize::Report> reported
            = mRecordedSprites.has_value() && timeline.hasFinished(mReport.getNamedUntil())
            ? std::optional(SpriteListSize::Report{
                  .mEntries = *static_cast<const std::uint32_t*>(mReport.map()), .mSprites = *mRecordedSprites })
            : std::nullopt;
        mListSize.sizeFor(Shaders::spriteTilesIn(camera.mWidth, camera.mHeight), count, reported);

        // Past the need as the tables above are; the pass is told the capacity the rule gave, which
        // the buffer holds.
        mTileList.ensure(mListSize.getBytes());

        // The placement's table, whole, because the shade writes over what it reads: the copy lets a second trace
        // against the same placement start from sprites nothing has shaded. On the queue and not from the host, so
        // nothing a submit in flight reads is written under it; the barrier `CommandPool::begin` records at the head of
        // these commands orders the copy after whoever read this bin's tables last. Handed to the launch and the
        // dispatch both, because the shelter launch writes it before the shade does.
        if (bytes > 0)
            source.mSprites->copyTo(commands, mSprites.get(), bytes);
        mSprites.get().transition(commands, Use::sBufferCopyWrite, Use::sBufferShaderReadWrite);

        return SpriteTables{ .mSprites = mSprites.get().addressFor(),
            .mEmitterFrames = mEmitterFrames.get().addressFor(),
            .mTileList = mTileList.get().addressFor(),
            .mPresence = mPresence.get().addressFor(),
            .mPuffs = count > 0 || source.mPresenceCount > 0,
            .mLitPuffs = source.mLitSpriteCount > 0 || source.mPresenceCount > 0 };
    }

    void SpriteBin::record(VkCommandBuffer commands, const Binning& what)
    {
        const SpriteSource& source = what.mSource;
        const osg::Vec3f& origin = what.mSeen.mOrigin;
        const Shaders::Camera& camera = what.mSeen.mCamera;
        const std::optional<osg::Vec3f>& toSun = what.mSeen.mToSun;
        const std::uint32_t rayMask = what.mSeen.mRayMask;
        GpuTimer* const timer = what.mTimer;

        const std::uint32_t count = source.mSpriteCount;
        assert(mSprites.get().getSize() >= VkDeviceSize{ source.mSpriteCount } * sizeof(Shaders::GpuSprite)
            && "a bin recorded over sprites it never took");

        mShading.record(commands,
            Shaders::SpriteShadeConstants{
                .mSprites = mSprites.get().addressFor(),
                .mEmitters = source.mEmitters,
                .mOrder = mOrder.get().addressFor(),
                .mToSun = toSun.value_or(osg::Vec3f()),
                .mEmitterCount = source.mEmitterCount,
                .mCount = count,
                .mLights = toSun.has_value() ? Shaders::SPRITE_SHADE_LIGHTS : 1u,
            },
            timer);

        mPass.record(commands,
            Shaders::SpriteBinConstants{
                .mSprites = mSprites.get().addressFor(),
                .mEmitters = source.mEmitters,
                .mRects = mRects.get().addressFor(),
                .mList = mTileList.get().addressFor(),
                .mReport = mReport.addressFor(),
                .mPresences = source.mPresences,
                .mPresence = mPresence.get().addressFor(),
                .mOrigin = origin,
                .mCamera = camera,
                .mFrame = SpriteBinPass::frameOf(camera),
                .mCount = count,
                .mCapacity = mListSize.getCapacity(),
                .mPresenceCount = source.mPresenceCount,
                .mRayMask = rayMask,
            },
            mTileList.get(), mPresence.get(), timer);

        // What the next bin here sizes its list from. A fence's access scope is the device's, so
        // without this the figure is whatever the caches held.
        mReport.orderForHostRead(commands);
        mRecordedSprites = count;
    }
}
