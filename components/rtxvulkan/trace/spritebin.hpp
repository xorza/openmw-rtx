#pragma once

#include <cstdint>
#include <optional>

#include <osg/Vec3f>
#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/spritelistsize.hpp>
#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/growablebuffer.hpp>
#include <components/rtxvulkan/scene/spritesource.hpp>

namespace Rtx::Testing
{
    class RendererProbe;
}

namespace Rtx
{
    class Device;
    class GpuTimer;
    class SpriteBinPass;
    class SpriteShadePass;

    /// Where a bin's sprites are seen from and what lights them, off the camera the caller asked for: a bin is a
    /// screen-space tile, and the jitter a trace samples by would move every tile by a fraction of a pixel a frame. A
    /// record and not an argument list, because `mOrigin` and `mToSun` are one type and a list takes either for the
    /// other.
    struct BinCamera
    {
        /// Where the eye stands, and the camera whose screen tiles the sprites are binned into.
        osg::Vec3f mOrigin;
        Shaders::Camera mCamera;

        /// The classes the camera draws, `VisibilityConstants::mRayMask`.
        std::uint32_t mRayMask = 0;

        /// Toward the sun, which the shade lights every sprite by, and nothing where it lights nothing: a
        /// night's frame and a room's, shaded by the sky alone.
        std::optional<osg::Vec3f> mToSun;

        /// The four of `asked`, the frame block a caller asked for.
        static BinCamera of(const Shaders::VisibilityConstants& asked)
        {
            return BinCamera{ .mOrigin = asked.mOrigin,
                .mCamera = asked.mEyes.mWorld,
                .mRayMask = asked.mRayMask,
                .mToSun = Shaders::lights(asked.mSun) ? std::optional(asked.mSun.mDirection) : std::nullopt };
        }
    };

    /// Where one trace's sprite tables are, read once off its bin after `take`, which may have grown
    /// them: what the frame block binds, and what the display reads of the same trace after it. A
    /// camera that draws no sprites binds its slot's bin all the same; the bin took no sprite, so its
    /// list holds none.
    struct SpriteTables
    {
        VkDeviceAddress mSprites = 0;
        VkDeviceAddress mEmitterFrames = 0;
        VkDeviceAddress mTileList = 0;
        VkDeviceAddress mPresence = 0;

        /// Whether the bin took anything a puff is drawn as: a sprite, or a placement in the presence table.
        bool mPuffs = false;

        /// Whether any of that is lit as a puff is (`puffLight`), which reads what the air sees of the lights: a
        /// sprite of an emitter that is not additive, or a placement in the presence table — one of
        /// `Shaders::AIR_LIGHTS`' two readers. A frame of flames alone asks the air nothing.
        bool mLitPuffs = false;
    };

    /// What one bin is of: the sprites, and where they are seen from.
    struct Binning
    {
        /// The sprites this bin took, as the scene's tables describe them.
        const SpriteSource& mSource;

        BinCamera mSeen;

        /// Null where the run is not being timed.
        GpuTimer* mTimer = nullptr;
    };

    /// The sprite tables a trace makes for itself: the sprites shaded against its sun, the depth order and the
    /// rectangles the passes scratch in, the screen tiles' list the trace reads, and the report of how long that list
    /// needed to be. The trace's and not the placement's, because every one is a function of a camera and a sun, and
    /// the placement copy was read by a frame in flight while the next bin rewrote it from the host. One per frame in
    /// flight in the world's chain, and one for the pictures, whose batches are ordered on the queue.
    class SpriteBin
    {
    public:
        /// @param shading what shades the sprites against the sun: the chain's, which outlives it.
        /// @param pass what bins them, the chain's as well.
        SpriteBin(const Device& device, const SpriteShadePass& shading, const SpriteBinPass& pass);

        /// Grows every table here to what `source` and the tiles of `camera` need — the list from what the last bin
        /// here reported, where the timeline says that report has landed — and copies `source`'s sprites into this
        /// bin's own, on the queue, left where a launch or a dispatch may read and write them. First, and apart from
        /// `record`, because the frame block carries `getTables`' addresses and the shelter launch that zeroes the
        /// sheltered sprites reads the block before the shade reads the sprites.
        void take(VkCommandBuffer commands, const SpriteSource& source, const Shaders::Camera& camera);

        /// Shades the sprites `take` copied against the sun in place, and records the bin of them
        /// into the camera's screen tiles — ahead of the trace that reads the tiles, in the same
        /// commands. `commands` first, as every other `record` in this backend takes it.
        void record(VkCommandBuffer commands, const Binning& what);

        /// Where the tables stand now: after `take`, which is what grows them.
        SpriteTables getTables() const
        {
            return SpriteTables{ .mSprites = mSprites.get().addressFor(),
                .mEmitterFrames = mEmitterFrames.get().addressFor(),
                .mTileList = mTileList.get().addressFor(),
                .mPresence = mPresence.get().addressFor(),
                .mPuffs = mPuffs,
                .mLitPuffs = mLitPuffs };
        }

    private:
        /// What a test resets between tests and a game never does (`Testing::RendererProbe::forgetSpriteLists`).
        friend class Testing::RendererProbe;

        const Device& mDevice;
        const SpriteShadePass& mShading;
        const SpriteBinPass& mPass;

        /// The shaded sprites, copied from the placement's before every shade because the shade
        /// writes over what it reads.
        GrowableBuffer mSprites;

        /// One `Shaders::GpuEmitterFrame` an emitter, written by `recordSpriteEmitters`
        /// for this trace's camera.
        GrowableBuffer mEmitterFrames;

        /// One depth key per sprite per light, the shading's own scratch inside its dispatch.
        /// `Shaders::SpriteShadeConstants::mOrder` says how the two lights share it.
        GrowableBuffer mOrder;

        /// One rectangle of tiles per sprite, the bin's own scratch between its dispatches.
        GrowableBuffer mRects;

        /// The sprite tiles' list, made on the device by `SpriteBinPass` and never written by the
        /// host: `tiles + 1` starts, then the runs, as `spritelist.glsl` reads it.
        GrowableBuffer mTileList;

        /// One word of presence bits a tile, `Shaders::GpuTables::mSpritePresence`.
        GrowableBuffer mPresence;

        /// How many entries the last bin here came to, written by the pass and read back before the
        /// next bin. Staging, because it is the one table the host reads.
        Buffer mReport;

        /// How many sprites the bin last recorded here took, which its report does not say; none before a bin
        /// is recorded, when the report holds no bin's figure.
        std::optional<std::uint32_t> mRecordedSprites;

        /// How long `mTileList` is and how much of it a bin may fill. Grown from the report and
        /// never shrunk, so the list settles at its high-water mark like every other table.
        /// `SpriteListSize` says why the two numbers are one object.
        SpriteListSize mListSize;

        /// Whether the last `take` took anything a puff is drawn as, and anything lit as one: `SpriteTables`.
        bool mPuffs = false;
        bool mLitPuffs = false;
    };
}
