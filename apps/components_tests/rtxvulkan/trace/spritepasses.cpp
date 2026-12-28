#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <vulkan/vulkan_core.h>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/hostwritten.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/scene/spritesource.hpp>
#include <components/rtxvulkan/shaders/shared/spritebin.h>
#include <components/rtxvulkan/shaders/shared/spriteshade.h>
#include <components/rtxvulkan/trace/spritebin.hpp>
#include <components/rtxvulkan/trace/spritepasses.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::uint32_t sWidth = 64;
        constexpr std::uint32_t sHeight = 48;

        /// Room for more entries than any fixture here makes, so only the test about room runs out.
        constexpr std::uint32_t sPlenty = 1u << 16;

        /// The class every presence here answers to, which every camera here draws.
        const std::uint32_t sStill = classBit(InstanceClass::Static);

        Shaders::VisibilityConstants lookingAlongX()
        {
            return Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f), 60.0f, sWidth, sHeight, 10000.0f);
        }

        /// The ray through one pixel, derived here from what `camera.h` says a ray is and not shared: `rayAt` is
        /// shader-only, and calling it would check the binning against the arithmetic it was built from.
        osg::Vec3f rayThrough(const Shaders::Camera& camera, std::uint32_t x, std::uint32_t y)
        {
            const float u
                = (static_cast<float>(x) + 0.5f + camera.mJitter.x()) / static_cast<float>(camera.mWidth) * 2.0f - 1.0f;
            const float v
                = (static_cast<float>(y) + 0.5f + camera.mJitter.y()) / static_cast<float>(camera.mHeight) * 2.0f
                - 1.0f;

            osg::Vec3f direction = camera.mBasis.mForward + camera.mBasis.mRight * u - camera.mBasis.mUp * v;
            direction.normalize();

            return direction;
        }

        /// Whether the march would take this sprite on this ray — the disc a billboard is tested
        /// against, and the swung quad an oriented one is, both copied from `spritesAlong`.
        bool marchWouldMeet(const Shaders::GpuSprite& sprite, const Shaders::GpuEmitter& emitter,
            const osg::Vec3f& origin, const osg::Vec3f& direction)
        {
            const osg::Vec3f toSprite = sprite.mPosition - origin;

            if (!(emitter.mWidth > 0.0f))
            {
                const float depth = toSprite * direction;
                if (depth <= 0.0f)
                    return false;

                return (toSprite - direction * depth).length() < sprite.mRadius;
            }

            const osg::Vec3f axis = sprite.mAxis;
            const osg::Vec3f swung = axis ^ direction;
            const float swing = swung.length();
            if (swing <= 1.0e-4f)
                return false;

            const osg::Vec3f across = swung * (emitter.mWidth * sprite.mRadius / swing);
            const osg::Vec3f upward = axis * sprite.mRadius;
            const osg::Vec3f normal = across ^ upward;

            const float facing = normal * direction;
            if (std::abs(facing) <= 1.0e-6f)
                return false;

            const float depth = (toSprite * normal) / facing;
            if (depth <= 0.0f)
                return false;

            const osg::Vec3f offset = direction * depth - toSprite;

            return std::abs((offset * across) / (across * across)) < 1.0f
                && std::abs((offset * upward) / (upward * upward)) < 1.0f;
        }

        /// A billboard emitter and an oriented one, the sprites they hold, and the spheres of the
        /// medium and additive instances binned beside them.
        struct Layer
        {
            std::vector<Shaders::GpuSprite> mSprites;
            std::vector<Shaders::GpuEmitter> mEmitters;
            std::vector<Shaders::GpuPresence> mPresences;

            /// @param width nought for a billboard, and then `axis` is nought too.
            void addEmitter(float width, const osg::Vec3f& axis)
            {
                Shaders::GpuEmitter emitter{};
                emitter.mFirst = static_cast<std::uint32_t>(mSprites.size());
                emitter.mCount = 0;
                emitter.mWidth = width;
                mEmitters.push_back(emitter);

                mAxis = axis;
            }

            void addSprite(const osg::Vec3f& position, float radius)
            {
                Shaders::GpuSprite sprite{};
                sprite.mPosition = position;
                sprite.mRadius = radius;
                sprite.mAxis = mAxis;
                sprite.mEmitter = static_cast<std::uint32_t>(mEmitters.size() - 1);
                mSprites.push_back(sprite);
                ++mEmitters.back().mCount;
            }

            /// What the emitter last added hangs its quads on, which every sprite of it carries.
            osg::Vec3f mAxis;
        };

        /// The list the pass made, read back whole, beside what it reported and the rectangles it
        /// made it from.
        struct Binned
        {
            std::vector<std::uint32_t> mList;
            std::vector<std::uint64_t> mRects;
            std::vector<std::uint32_t> mPresence;
            std::uint32_t mAcross = 0;
            std::uint32_t mDown = 0;
            std::uint32_t mReport = 0;

            std::size_t getTileCount() const { return std::size_t{ mAcross } * mDown; }

            /// Whether `tile`'s run fit the room, `SPRITE_TILE_UNBINNED`.
            bool isBinned(std::size_t tile) const { return (mList[tile + 1] & Shaders::SPRITE_TILE_UNBINNED) == 0; }

            /// Whether every tile's run fit.
            bool isWhole() const
            {
                for (std::size_t tile = 0; tile < getTileCount(); ++tile)
                    if (!isBinned(tile))
                        return false;
                return true;
            }

            std::span<const std::uint32_t> getRun(std::size_t tile) const
            {
                return std::span<const std::uint32_t>(mList).subspan(mList[tile], mList[tile + 1] - mList[tile]);
            }

            /// How many entries the runs hold between them.
            std::size_t getEntryCount() const { return mList[getTileCount()] - mList[0]; }

            /// Whether `sprite` is among what was binned into the tile `(x, y)` falls in.
            bool binnedFor(std::uint32_t sprite, std::uint32_t x, std::uint32_t y) const
            {
                const std::span<const std::uint32_t> run
                    = getRun(std::size_t{ y / Shaders::SPRITE_TILE } * mAcross + x / Shaders::SPRITE_TILE);

                return std::find(run.begin(), run.end(), sprite) != run.end();
            }

            /// The `PRESENCE_` bits of the tile `(x, y)` falls in.
            std::uint32_t presenceFor(std::uint32_t x, std::uint32_t y) const
            {
                return mPresence[std::size_t{ y / Shaders::SPRITE_TILE } * mAcross + x / Shaders::SPRITE_TILE];
            }

            /// Whether `sprite`'s rectangle, as the pass wrote it, holds `tile`.
            bool rectHolds(std::uint32_t sprite, std::size_t tile) const
            {
                const auto from = static_cast<std::uint32_t>(mRects[sprite]);
                const auto to = static_cast<std::uint32_t>(mRects[sprite] >> 32);
                const auto x = static_cast<std::uint32_t>(tile % mAcross);
                const auto y = static_cast<std::uint32_t>(tile / mAcross);

                return x >= (from & 0xFFFFu) && x <= (to & 0xFFFFu) && y >= (from >> 16) && y <= (to >> 16);
            }

            /// Every run is exactly the sprites whose rectangle holds its tile, ascending. The count pass and the
            /// fill pass both go by the rectangle, so a dropped, doubled or misplaced entry is a disagreement
            /// between them. Checked for every bin because the fill's lanes agree on their order through shared
            /// memory, and a race there would show here.
            void expectRunsMatchRects(std::uint32_t sprites) const
            {
                for (std::size_t tile = 0; tile < getTileCount() && isBinned(tile); ++tile)
                {
                    std::vector<std::uint32_t> expected;
                    for (std::uint32_t sprite = 0; sprite < sprites; ++sprite)
                        if (rectHolds(sprite, tile))
                            expected.push_back(sprite);

                    const std::span<const std::uint32_t> run = getRun(tile);
                    EXPECT_TRUE(std::equal(run.begin(), run.end(), expected.begin(), expected.end()))
                        << "tile " << tile << " holds " << run.size() << " entries where its rectangles say "
                        << expected.size();
                }
            }
        };

        template <class T>
        Buffer upload(const Device& device, std::span<const T> rows)
        {
            return Testing::hostWritten(device.getPool(), rows, VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
        }

        struct RtxSpriteBinPassTest : Testing::DeviceTest
        {
            /// Bins `layer` under `constants` into a list with room for `capacity` entries after
            /// its starts, and reads the whole of it back.
            Binned bin(const Layer& layer, const Shaders::VisibilityConstants& constants, std::uint32_t capacity)
            {
                Device& device = getDevice();
                const SpriteBinPass pass(device);

                Binned result;
                result.mAcross = Shaders::spriteTilesOver(constants.mEyes.mWorld.mWidth);
                result.mDown = Shaders::spriteTilesOver(constants.mEyes.mWorld.mHeight);

                const auto count = static_cast<std::uint32_t>(layer.mSprites.size());
                const std::size_t words = result.getTileCount() + 1 + capacity;

                const Buffer sprites = upload(device, std::span<const Shaders::GpuSprite>(layer.mSprites));
                const Buffer emitters = upload(device, std::span<const Shaders::GpuEmitter>(layer.mEmitters));
                // Read-back memory, because the test reads them: the renderer's own list and rectangles
                // are never read by the host and live in memory the host cannot read.
                const Buffer rects
                    = Buffer::readBack(device.getMakers(), std::max<VkDeviceSize>(count, 1) * sizeof(std::uint64_t),
                        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "test");
                const Buffer list = Buffer::readBack(device.getMakers(), words * sizeof(std::uint32_t),
                    VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");
                const Buffer report = Buffer::readBack(
                    device.getMakers(), sizeof(std::uint32_t), VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, "test");
                const Buffer presences = upload(device, std::span<const Shaders::GpuPresence>(layer.mPresences));
                const Buffer presence
                    = Buffer::readBack(device.getMakers(), result.getTileCount() * sizeof(std::uint32_t),
                        VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "test");

                getPool().submitAndWait([&](VkCommandBuffer commands) {
                    pass.record(commands,
                        Shaders::SpriteBinConstants{
                            .mSprites = sprites.getDeviceAddress(),
                            .mEmitters = emitters.getDeviceAddress(),
                            .mRects = rects.getDeviceAddress(),
                            .mList = list.getDeviceAddress(),
                            .mReport = report.getDeviceAddress(),
                            .mPresences = presences.getDeviceAddress(),
                            .mPresence = presence.getDeviceAddress(),
                            .mOrigin = constants.mOrigin,
                            .mCamera = constants.mEyes.mWorld,
                            .mFrame = SpriteBinPass::frameOf(constants.mEyes.mWorld),
                            .mCount = count,
                            .mCapacity = capacity,
                            .mPresenceCount = static_cast<std::uint32_t>(layer.mPresences.size()),
                            .mRayMask = constants.mRayMask,
                        },
                        list, presence, nullptr);
                });

                // Assigned from the mapped words rather than copied into a vector sized first, which
                // an empty bin would hand `memcpy` as a null destination.
                const auto* const listWords = static_cast<const std::uint32_t*>(list.map());
                result.mList.assign(listWords, listWords + words);
                std::memcpy(&result.mReport, report.map(), sizeof(result.mReport));
                const auto* const rectWords = static_cast<const std::uint64_t*>(rects.map());
                result.mRects.assign(rectWords, rectWords + count);
                const auto* const presenceWords = static_cast<const std::uint32_t*>(presence.map());
                result.mPresence.assign(presenceWords, presenceWords + result.getTileCount());

                result.expectRunsMatchRects(count);

                return result;
            }
        };

        /// A tile's list has to hold every sprite any ray through it can meet, because the shader's own test is
        /// a refinement and never a correction: a sprite the binning drops is a raindrop that stops being drawn.
        /// Every pixel of a small frame, against every sprite, both kinds of quad and a jittered camera.
        TEST_F(RtxSpriteBinPassTest, aTileHoldsEverySpriteAnyRayThroughItCanMeet)
        {
            Layer layer;

            // Billboards spread across the view and in depth, including one that grazes the edge.
            layer.addEmitter(0.0f, osg::Vec3f());
            for (float x : { 20.0f, 60.0f, 200.0f })
                for (float y : { -30.0f, 0.0f, 17.0f })
                    for (float z : { -12.0f, 0.0f, 9.0f })
                        layer.addSprite(osg::Vec3f(x, y, z), 4.0f);

            // A rain streak: a tenth as wide as it is long, falling straight down.
            layer.addEmitter(0.1f, osg::Vec3f(0.0f, 0.0f, -1.0f));
            for (float x : { 30.0f, 90.0f })
                for (float y : { -20.0f, 5.0f, 25.0f })
                    layer.addSprite(osg::Vec3f(x, y, 3.0f), 6.0f);

            // Streaks long enough that both their ends leave the frame while their middles cross
            // it, which is the case a bound clipped end by end loses: neither cap is on the screen
            // and the cylinder between them runs down the centre of it.
            for (float x : { 6.0f, 25.0f })
                layer.addSprite(osg::Vec3f(x, 0.0f, 0.0f), 20.0f);

            // And one leaning through the plane the eye stands in, where there is no projected
            // segment to bound at all.
            layer.addEmitter(0.1f, osg::Vec3f(1.0f, 0.0f, -1.0f));
            layer.addSprite(osg::Vec3f(2.0f, 0.0f, 0.0f), 6.0f);

            // Snow level with the eye and beside it, whose balls reach the plane the eye stands in
            // without holding the eye: seen at the frame's side where they are, and nowhere else.
            layer.addEmitter(0.0f, osg::Vec3f());
            for (float x : { 1.0f, 2.5f })
                for (float y : { -4.0f, 4.0f })
                    for (float z : { -2.0f, 2.0f })
                        layer.addSprite(osg::Vec3f(x, y, z), 3.0f);

            // Streaks from in front of the eye to behind it, beside it, a fiftieth as wide as they are long, as
            // rain is. For the second the directions that meet it go round past the straight-back one, where the
            // angles either side are a whole turn apart: it is met from the first two tile columns, and an arc
            // taken from the lower angle to the higher without turning the short way round reaches only the
            // last three, losing tile 0.
            for (const osg::Vec3f& behind : { osg::Vec3f(-20.0f, 1.0f, 0.0f), osg::Vec3f(-20.0f, -1.0f, 0.0f) })
            {
                const osg::Vec3f ahead(20.0f, 3.0f, 0.0f);
                osg::Vec3f axis = behind - ahead;
                const float length = axis.normalize();
                layer.addEmitter(0.02f, axis);
                layer.addSprite((ahead + behind) * 0.5f, 0.5f * length);
            }

            // And the spheres of instances a walk looks for, which the same property holds of: an
            // additive sheet, a cloud, and one of each kind in one sphere, spread as the sprites are.
            const std::uint32_t still = sStill;
            layer.mPresences = {
                Shaders::GpuPresence{ osg::Vec3f(40.0f, -12.0f, 6.0f), 5.0f, Shaders::PRESENCE_ADDITIVE, still },
                Shaders::GpuPresence{ osg::Vec3f(150.0f, 40.0f, -20.0f), 25.0f, Shaders::PRESENCE_MEDIUM, still },
                Shaders::GpuPresence{ osg::Vec3f(70.0f, 20.0f, 10.0f), 8.0f,
                    Shaders::PRESENCE_ADDITIVE | Shaders::PRESENCE_MEDIUM, still },
            };

            for (const osg::Vec2f jitter : { osg::Vec2f(0.0f, 0.0f), osg::Vec2f(0.49f, -0.49f) })
            {
                Shaders::VisibilityConstants constants = lookingAlongX();
                constants.mEyes.mWorld.mJitter = jitter;

                const Binned tiles = bin(layer, constants, sPlenty);
                ASSERT_TRUE(tiles.isWhole());
                ASSERT_EQ(tiles.mAcross, (sWidth + Shaders::SPRITE_TILE - 1) / Shaders::SPRITE_TILE);
                ASSERT_EQ(tiles.mDown, (sHeight + Shaders::SPRITE_TILE - 1) / Shaders::SPRITE_TILE);
                EXPECT_EQ(tiles.mReport, tiles.getEntryCount());

                std::uint32_t met = 0;
                std::uint32_t found = 0;
                for (std::uint32_t y = 0; y < sHeight; ++y)
                    for (std::uint32_t x = 0; x < sWidth; ++x)
                    {
                        const osg::Vec3f direction = rayThrough(constants.mEyes.mWorld, x, y);

                        // A sphere is met where a billboard of its radius would be.
                        for (const Shaders::GpuPresence& presence : layer.mPresences)
                        {
                            Shaders::GpuSprite ball{};
                            ball.mPosition = presence.mCentre;
                            ball.mRadius = presence.mRadius;
                            if (!marchWouldMeet(ball, Shaders::GpuEmitter{}, constants.mOrigin, direction))
                                continue;

                            ++found;
                            EXPECT_EQ(tiles.presenceFor(x, y) & presence.mKinds, presence.mKinds)
                                << "a sphere met at pixel " << x << ", " << y;
                        }

                        for (std::uint32_t at = 0; at < layer.mSprites.size(); ++at)
                        {
                            if (!marchWouldMeet(layer.mSprites[at], layer.mEmitters[layer.mSprites[at].mEmitter],
                                    constants.mOrigin, direction))
                                continue;

                            ++met;
                            EXPECT_TRUE(tiles.binnedFor(at, x, y))
                                << "sprite " << at << " met at pixel " << x << ", " << y;
                        }
                    }

                // A property nothing meets is a property nothing checks.
                EXPECT_GT(met, 200u) << "the fixture stopped covering the frame";
                EXPECT_GT(found, 50u) << "the spheres stopped covering the frame";
            }
        }

        /// **A presence of a class the camera does not draw marks no tile**, so a walk along a ray of
        /// a map tile, which draws no effect, does not look for an effect's sheet. The same sphere of
        /// class `Effect` marks the tiles it is met from under a camera that draws effects, and none
        /// under one that draws statics alone.
        /// **A bin says whether it took a puff, and apart from that whether any of it is lit as one**: an additive
        /// emitter's sprites are drawn as puffs and glow with their own light, so a frame of flames alone asks the air
        /// nothing (`Shaders::AIR_LIGHTS`); a sprite of any other emitter, or a placement in the presence
        /// table, is lit as a puff.
        TEST_F(RtxSpriteBinPassTest, aBinSaysWhetherAnyPuffItTookIsLit)
        {
            Device& device = getDevice();
            const SpriteShadePass shading(device);
            const SpriteBinPass binning(device);
            SpriteBin bin(device, shading, binning);

            const Buffer sprites = Buffer::deviceLocal(device.getMakers(), 3 * sizeof(Shaders::GpuSprite),
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "test");
            const Shaders::VisibilityConstants constants = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, 16, 16, 1000.0f);
            const auto taken = [&](const SpriteSource& source) {
                SpriteTables tables;
                getPool().submitAndWait(
                    [&](VkCommandBuffer commands) { tables = bin.take(commands, source, constants.mEyes.mWorld); });
                return std::pair(tables.mPuffs, tables.mLitPuffs);
            };
            const auto sourceOf = [&](const std::uint32_t count, const std::uint32_t lit,
                                      const std::uint32_t presences) {
                return SpriteSource{
                    .mSprites = &sprites, .mSpriteCount = count, .mPresenceCount = presences, .mLitSpriteCount = lit
                };
            };
            const auto take = [&](const std::uint32_t count, const std::uint32_t lit, const std::uint32_t presences) {
                return taken(sourceOf(count, lit, presences));
            };

            EXPECT_EQ(take(0, 0, 0), std::pair(false, false)) << "nothing";
            EXPECT_EQ(take(3, 0, 0), std::pair(true, false)) << "flames alone";
            EXPECT_EQ(take(3, 2, 0), std::pair(true, true)) << "smoke beside the flames";
            EXPECT_EQ(take(0, 0, 1), std::pair(true, true)) << "a presence";

            // **For a camera that draws no sprites the placement's own are nothing, lit or not**, and a presence
            // is met all the same (`SpriteSource::withoutSprites`): with the lit count left standing, a picture
            // that draws no puff asked the air for its lights wherever a lit sprite stood.
            EXPECT_EQ(taken(sourceOf(3, 2, 0).withoutSprites()), std::pair(false, false));
            EXPECT_EQ(taken(sourceOf(3, 2, 1).withoutSprites()), std::pair(true, true));
            constexpr SpriteSource without = SpriteSource{ .mEmitters = 64,
                .mSpriteCount = 3,
                .mEmitterCount = 2,
                .mPresences = 128,
                .mPresenceCount = 1,
                .mLitSpriteCount = 2 }
                                                 .withoutSprites();
            static_assert(without.mSpriteCount == 0 && without.mEmitterCount == 0 && without.mLitSpriteCount == 0);
            static_assert(without.mPresenceCount == 1 && without.mPresences == 128 && without.mEmitters == 64);
        }

        TEST_F(RtxSpriteBinPassTest, aPresenceOfAClassTheCameraDoesNotDrawMarksNoTile)
        {
            Layer layer;
            layer.mPresences = { Shaders::GpuPresence{
                osg::Vec3f(40.0f, 0.0f, 0.0f), 10.0f, Shaders::PRESENCE_ADDITIVE, classBit(InstanceClass::Effect) } };

            const auto marked = [&](std::uint32_t rayMask) {
                Shaders::VisibilityConstants constants = lookingAlongX();
                constants.mRayMask = rayMask;
                const Binned tiles = bin(layer, constants, sPlenty);
                std::uint32_t count = 0;
                for (std::uint32_t y = 0; y < sHeight; ++y)
                    for (std::uint32_t x = 0; x < sWidth; ++x)
                        count += (tiles.presenceFor(x, y) & Shaders::PRESENCE_ADDITIVE) != 0 ? 1u : 0u;
                return count;
            };

            EXPECT_GT(marked(classBit(InstanceClass::Static) | classBit(InstanceClass::Effect)), 0u);
            EXPECT_EQ(marked(classBit(InstanceClass::Static)), 0u) << "a map tile looked for an effect";
        }

        /// A tile's run ascends, because that is the order the march composites in: sprites blend in the order
        /// they are walked, emitters in order and indices within one, and indices are contiguous per emitter.
        /// Every entry is checked and not only within a run, since a run holding what its neighbour counted is
        /// as wrong as one out of order.
        TEST_F(RtxSpriteBinPassTest, aTilesRunAscendsSoTheCompositeOrderIsTheOneTheMarchKept)
        {
            Layer layer;
            layer.addEmitter(0.0f, osg::Vec3f());
            for (float y : { -8.0f, -4.0f, 0.0f, 4.0f, 8.0f })
                layer.addSprite(osg::Vec3f(40.0f, y, 0.0f), 30.0f);

            const Binned tiles = bin(layer, lookingAlongX(), sPlenty);
            ASSERT_TRUE(tiles.isWhole());

            std::uint32_t runs = 0;
            for (std::size_t tile = 0; tile < tiles.getTileCount(); ++tile)
            {
                const std::span<const std::uint32_t> run = tiles.getRun(tile);
                for (const std::uint32_t sprite : run)
                    EXPECT_LT(sprite, layer.mSprites.size()) << "tile " << tile << " names a sprite that is not";

                if (run.size() < 2)
                    continue;

                ++runs;
                for (std::size_t at = 1; at < run.size(); ++at)
                    EXPECT_LT(run[at - 1], run[at]) << "tile " << tile;
            }

            EXPECT_GT(runs, 0u) << "no tile held more than one sprite, so nothing was ordered";
        }

        /// **A sprite the shelter zeroed is in no tile.** A drop under a roof keeps its place and loses
        /// its radius, and a ball of no radius fills no angle, so `capsuleSpan`'s arc is empty and
        /// the march never walks it. Two sprites at one place, one of them zeroed: the other is
        /// listed, and the zeroed one nowhere.
        TEST_F(RtxSpriteBinPassTest, aSpriteTheShelterZeroedIsInNoTile)
        {
            Layer layer;
            layer.addEmitter(0.0f, osg::Vec3f());
            layer.addSprite(osg::Vec3f(40.0f, 0.0f, 0.0f), 3.0f);
            layer.addSprite(osg::Vec3f(40.0f, 0.0f, 0.0f), 0.0f);

            const Binned tiles = bin(layer, lookingAlongX(), sPlenty);
            ASSERT_TRUE(tiles.isWhole());

            std::uint32_t listed = 0;
            for (std::size_t tile = 0; tile < tiles.getTileCount(); ++tile)
                for (const std::uint32_t sprite : tiles.getRun(tile))
                {
                    EXPECT_EQ(sprite, 0u) << "tile " << tile << " lists the sheltered drop";
                    ++listed;
                }
            EXPECT_GT(listed, 0u) << "the drop in the open is listed nowhere";
            EXPECT_EQ(tiles.getEntryCount(), listed);
        }

        /// A sprite the eye is inside covers whatever it likes, and there are no tangent lines to work
        /// that out from — so it goes in every tile rather than being reasoned about.
        TEST_F(RtxSpriteBinPassTest, aSpriteAroundTheEyeIsInEveryTile)
        {
            Layer layer;
            layer.addEmitter(0.0f, osg::Vec3f());
            layer.addSprite(osg::Vec3f(1.0f, 0.0f, 0.0f), 50.0f);

            const Binned tiles = bin(layer, lookingAlongX(), sPlenty);
            ASSERT_TRUE(tiles.isWhole());

            ASSERT_EQ(tiles.getEntryCount(), tiles.getTileCount());
            for (std::size_t tile = 0; tile < tiles.getTileCount(); ++tile)
                EXPECT_EQ(tiles.getRun(tile).size(), 1u) << "tile " << tile;
        }

        /// A tile's presence word is the kinds of the spheres a ray through it can meet, and nothing
        /// else: none from a sphere behind the eye, every tile for one around the eye or one the
        /// placement says is everywhere, and a sphere ahead only where it is seen. The `EVERYWHERE`
        /// bit itself is the bin's instruction and never lands in a tile.
        TEST_F(RtxSpriteBinPassTest, aTilesPresenceIsWhatARayThroughItCanMeetAndNothingElse)
        {
            const auto binned = [&](std::vector<Shaders::GpuPresence> presences) {
                Layer layer;
                layer.mPresences = std::move(presences);
                return bin(layer, lookingAlongX(), sPlenty);
            };

            const Binned behind = binned(
                { Shaders::GpuPresence{ osg::Vec3f(-100.0f, 0.0f, 0.0f), 5.0f, Shaders::PRESENCE_MEDIUM, sStill } });
            const Binned around = binned(
                { Shaders::GpuPresence{ osg::Vec3f(1.0f, 0.0f, 0.0f), 50.0f, Shaders::PRESENCE_ADDITIVE, sStill } });
            const Binned everywhere = binned({ Shaders::GpuPresence{ osg::Vec3f(-100.0f, 0.0f, 0.0f), 5.0f,
                Shaders::PRESENCE_MEDIUM | Shaders::PRESENCE_EVERYWHERE, sStill } });
            for (std::size_t tile = 0; tile < behind.getTileCount(); ++tile)
            {
                EXPECT_EQ(behind.mPresence[tile], 0u) << "a sphere behind the eye in tile " << tile;
                EXPECT_EQ(around.mPresence[tile], Shaders::PRESENCE_ADDITIVE) << "tile " << tile;
                EXPECT_EQ(everywhere.mPresence[tile], Shaders::PRESENCE_MEDIUM) << "tile " << tile;
            }

            // Straight ahead, and small: a ball of five a hundred out spans about four degrees of a
            // sixty-degree frame sixty-four pixels wide, a few pixels about the centre — tile (2, 1)
            // holds pixel (32, 24), and the corner tile is thirty degrees away from it.
            const Binned ahead = binned(
                { Shaders::GpuPresence{ osg::Vec3f(100.0f, 0.0f, 0.0f), 5.0f, Shaders::PRESENCE_MEDIUM, sStill } });
            EXPECT_EQ(ahead.presenceFor(32, 24), Shaders::PRESENCE_MEDIUM);
            EXPECT_EQ(ahead.presenceFor(0, 0), 0u);
            EXPECT_EQ(ahead.presenceFor(sWidth - 1, sHeight - 1), 0u);
        }

        /// A rain streak falling past the camera reaches the strip it covers and not the whole frame.
        ///
        /// A capsule bounds a streak because a ball around the quad's corners is as wide as the streak is long:
        /// a drop this close was a ball the eye stood inside and went into every tile (94 drops of a storm's
        /// 2,600 were 96% of the index table). The capsule's radius is the streak's width, a tenth of that here
        /// and a fiftieth in the content.
        TEST_F(RtxSpriteBinPassTest, aStreakFallingPastTheEyeReachesTheStripItCoversAndNoMore)
        {
            Layer layer;
            layer.addEmitter(0.1f, osg::Vec3f(0.0f, 0.0f, -1.0f));
            layer.addSprite(osg::Vec3f(6.0f, 0.0f, 0.0f), 8.0f);

            const Binned tiles = bin(layer, lookingAlongX(), sPlenty);
            ASSERT_TRUE(tiles.isWhole());

            // Eight tenths of a unit of width at six away is a tangent of 0.133, against the 0.77 the
            // frame's own half-width is — so the streak is a sixth of the frame across, dead centre,
            // and its own length takes it off the top and the bottom.
            EXPECT_TRUE(tiles.binnedFor(0, sWidth / 2, sHeight / 2));
            for (std::uint32_t y = 0; y < sHeight; ++y)
            {
                EXPECT_FALSE(tiles.binnedFor(0, 0, y)) << "the left edge held a streak down the middle";
                EXPECT_FALSE(tiles.binnedFor(0, sWidth - 1, y)) << "the right edge held a streak down the middle";
            }

            // Every tile is what the ball around the corners gave, and it is what this is measured
            // against: the strip is two of the four tile columns and all three rows.
            EXPECT_EQ(tiles.getEntryCount(), tiles.getTileCount() / 2);
        }

        /// A sprite behind the eye reaches no tile, and one off to the side reaches only its own.
        TEST_F(RtxSpriteBinPassTest, whatTheFrameCannotSeeIsBinnedNowhereAndTheRestIsBinnedNarrowly)
        {
            Layer layer;
            layer.addEmitter(0.0f, osg::Vec3f());
            layer.addSprite(osg::Vec3f(-200.0f, 0.0f, 0.0f), 4.0f);
            layer.addSprite(osg::Vec3f(100.0f, 0.0f, 0.0f), 2.0f);

            const Binned tiles = bin(layer, lookingAlongX(), sPlenty);
            ASSERT_TRUE(tiles.isWhole());

            for (std::size_t tile = 0; tile < tiles.getTileCount(); ++tile)
                for (const std::uint32_t index : tiles.getRun(tile))
                    EXPECT_EQ(index, 1u) << "the sprite behind the eye reached tile " << tile;

            // Two units across at a hundred away is under a pixel of a sixty-degree frame, so the
            // slack the jitter needs is the whole of what it covers: four tiles at the very most.
            EXPECT_GT(tiles.getEntryCount(), 0u);
            EXPECT_LE(tiles.getEntryCount(), 4u);
        }

        /// A sprite level with the eye plane and beside the eye reaches the side of the frame it stands on, and
        /// one far beside it reaches nothing.
        ///
        /// A depth within the radius of the eye's own plane is no reason for every tile (snow level with the
        /// camera at Nivalis was 141 sprites in every tile). The frame looks along +X, right along -Y, half-width
        /// 0.7698. The near sprite, at (-3 across, 1 deep) with radius 2.5, spans -123.8° to -19.33°
        /// (-71.57° ± asin(2.5 / √10) = 52.24°), seen from the left edge to tan(-19.33°) / 0.7698 = -0.456, the
        /// 18th pixel of 64 with a pixel of slack: tile columns 0 and 1. Its vertical plane holds the eye in its
        /// disc: every row. The far one, at -89.43° ± 4.59°, is past the frame's 37.6° side.
        TEST_F(RtxSpriteBinPassTest, aSpriteLevelWithTheEyeReachesTheSideItStandsOn)
        {
            Layer layer;
            layer.addEmitter(0.0f, osg::Vec3f());
            layer.addSprite(osg::Vec3f(0.5f, 50.0f, 0.0f), 4.0f);
            layer.addSprite(osg::Vec3f(1.0f, 3.0f, 0.0f), 2.5f);

            const Binned tiles = bin(layer, lookingAlongX(), sPlenty);
            ASSERT_TRUE(tiles.isWhole());

            for (std::size_t tile = 0; tile < tiles.getTileCount(); ++tile)
            {
                const std::span<const std::uint32_t> run = tiles.getRun(tile);
                const bool left = tile % tiles.mAcross <= 1;
                ASSERT_EQ(run.size(), left ? 1u : 0u) << "tile " << tile;
                if (left)
                {
                    EXPECT_EQ(run.front(), 1u) << "tile " << tile;
                }
            }

            EXPECT_EQ(tiles.getEntryCount(), 6u);
        }

        /// The orthographic camera slides the eye instead of turning the ray, so a sprite's tiles are
        /// where it stands rather than where it points.
        TEST_F(RtxSpriteBinPassTest, theOrthographicCameraBinsWhereTheSpriteStands)
        {
            Layer layer;
            layer.addEmitter(0.0f, osg::Vec3f());
            layer.addSprite(osg::Vec3f(50.0f, 0.0f, 0.0f), 2.0f);

            osg::Matrixf view;
            view.makeLookAt(osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 1.0f));
            const Shaders::VisibilityConstants constants = constantsFor(
                makeOrthographicCameraFromView(view, 128.0f, 96.0f, sWidth, sHeight, 1.0f, 10000.0f).value(),
                SceneOrigin());

            const Binned tiles = bin(layer, constants, sPlenty);
            ASSERT_TRUE(tiles.isWhole());

            // Dead centre of the box, so the middle tiles hold it and the corners do not.
            for (std::uint32_t y = 0; y < sHeight; ++y)
                for (std::uint32_t x = 0; x < sWidth; ++x)
                {
                    const osg::Vec3f offset = constants.mEyes.mWorld.mBasis.mRight
                            * ((static_cast<float>(x) + 0.5f) / static_cast<float>(sWidth) * 2.0f - 1.0f)
                        - constants.mEyes.mWorld.mBasis.mUp
                            * ((static_cast<float>(y) + 0.5f) / static_cast<float>(sHeight) * 2.0f - 1.0f);
                    const osg::Vec3f from = constants.mOrigin + offset;

                    osg::Vec3f along = constants.mEyes.mWorld.mBasis.mForward;
                    along.normalize();

                    const osg::Vec3f toSprite = layer.mSprites[0].mPosition - from;
                    const float depth = toSprite * along;
                    if (depth <= 0.0f || (toSprite - along * depth).length() >= layer.mSprites[0].mRadius)
                        continue;

                    EXPECT_TRUE(tiles.binnedFor(0, x, y)) << "pixel " << x << ", " << y;
                }

            EXPECT_GT(tiles.getEntryCount(), 0u);
        }

        /// Hundreds of sprites over a frame of hundreds of tiles, so the fill walks many strides and cycles its
        /// shared words round and round.
        ///
        /// The fixtures above are two strides at most and the cycle is three words long, so none reused a word,
        /// the one thing that can go wrong in a fill that clears a word while the lanes are between barriers.
        /// A storm of small billboards and streaks plus a few puffs around the eye that reach every tile.
        ///
        /// Again with the puffs first and a storm on one side after them: a tile only the puffs reach is full
        /// after the first stride and stops there beside tiles the storm keeps filling, so the stop a tile makes
        /// and the one a workgroup of full tiles makes are held to the same rectangles.
        TEST_F(RtxSpriteBinPassTest, aStormOfSpritesFillsEveryRunAcrossManyStrides)
        {
            constexpr std::uint32_t width = 320;
            constexpr std::uint32_t height = 240;

            const auto addStorm = [](Layer& into) {
                into.addEmitter(0.0f, osg::Vec3f());
                for (float x : { 30.0f, 60.0f, 120.0f, 250.0f })
                    for (std::int32_t y = -12; y <= 12; ++y)
                        for (std::int32_t z = -8; z <= 8; z += 2)
                            into.addSprite(
                                osg::Vec3f(x, static_cast<float>(y) * 4.0f, static_cast<float>(z) * 3.0f), 1.5f);

                into.addEmitter(0.1f, osg::Vec3f(0.0f, 0.0f, -1.0f));
                for (float x : { 25.0f, 75.0f, 150.0f })
                    for (std::int32_t y = -10; y <= 10; ++y)
                        into.addSprite(osg::Vec3f(x, static_cast<float>(y) * 5.0f, 2.0f), 4.0f);
            };
            const auto addPuffs = [](Layer& into) {
                into.addEmitter(0.0f, osg::Vec3f());
                for (float x : { 1.0f, 3.0f, 5.0f })
                    into.addSprite(osg::Vec3f(x, 0.0f, 0.0f), 40.0f);
            };

            Layer layer;
            addStorm(layer);
            addPuffs(layer);

            ASSERT_GT(layer.mSprites.size(), 6 * Shaders::SPRITE_RUNS_LANES)
                << "the fixture stopped being many strides";

            Shaders::VisibilityConstants constants = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f), 60.0f, width, height, 10000.0f);
            constants.mEyes.mWorld.mJitter = osg::Vec2f(-0.3f, 0.45f);

            const Binned tiles = bin(layer, constants, 1u << 20);
            ASSERT_TRUE(tiles.isWhole());
            EXPECT_EQ(tiles.mReport, tiles.getEntryCount());

            // The three puffs around the eye are in every run, and every run ascends.
            for (std::size_t tile = 0; tile < tiles.getTileCount(); ++tile)
            {
                const std::span<const std::uint32_t> run = tiles.getRun(tile);
                ASSERT_GE(run.size(), 3u) << "tile " << tile;
                for (std::size_t at = 1; at < run.size(); ++at)
                    EXPECT_LT(run[at - 1], run[at]) << "tile " << tile;
                for (std::size_t at = 0; at < 3; ++at)
                    EXPECT_EQ(run[run.size() - 3 + at], layer.mSprites.size() - 3 + at) << "tile " << tile;
            }

            std::uint32_t met = 0;
            for (std::uint32_t y = 0; y < height; y += 3)
                for (std::uint32_t x = 0; x < width; x += 3)
                {
                    const osg::Vec3f direction = rayThrough(constants.mEyes.mWorld, x, y);

                    for (std::uint32_t at = 0; at < layer.mSprites.size(); ++at)
                    {
                        if (!marchWouldMeet(layer.mSprites[at], layer.mEmitters[layer.mSprites[at].mEmitter],
                                constants.mOrigin, direction))
                            continue;

                        ++met;
                        EXPECT_TRUE(tiles.binnedFor(at, x, y)) << "sprite " << at << " met at pixel " << x << ", " << y;
                    }
                }

            EXPECT_GT(met, 1000u) << "the fixture stopped covering the frame";

            // The storm here on one side of the frame, past the strides the puffs fill.
            Layer puffsFirst;
            addPuffs(puffsFirst);
            puffsFirst.addEmitter(0.0f, osg::Vec3f());
            for (std::int32_t y = 10; y <= 50; ++y)
                for (std::int32_t z = -8; z <= 8; z += 2)
                    puffsFirst.addSprite(
                        osg::Vec3f(200.0f, static_cast<float>(y) * 2.0f, static_cast<float>(z) * 3.0f), 1.5f);
            ASSERT_GT(puffsFirst.mSprites.size(), 6 * Shaders::SPRITE_RUNS_LANES)
                << "the side storm is a stride or two";
            const Binned early = bin(puffsFirst, constants, 1u << 20);
            ASSERT_TRUE(early.isWhole());
            std::size_t fullAtOnce = 0;
            std::size_t fullLater = 0;
            for (std::size_t tile = 0; tile < early.getTileCount(); ++tile)
                (early.getRun(tile).size() == 3 ? fullAtOnce : fullLater) += 1;
            EXPECT_GT(fullAtOnce, 0u) << "no tile is full after the puffs";
            EXPECT_GT(fullLater, 0u) << "no tile is filled by the storm after them";
        }

        /// The frame the game traces, over an interior's worth of candle smoke: nineteen columns of puffs, three
        /// of them rising past the eye, every run matching its rectangles.
        ///
        /// The frame's own tile count, because a fill over three hundred tiles and one over eight thousand are
        /// different dispatches: a thousand workgroups, the last partly past the last tile, and runs eight
        /// thousand entries long where the puffs about the eye reach every tile.
        TEST_F(RtxSpriteBinPassTest, aRoomOfCandleSmokeFillsEveryRunAtTheGamesFrameSize)
        {
            constexpr std::uint32_t width = 1920;
            constexpr std::uint32_t height = 1080;

            Layer layer;
            for (std::int32_t column = 0; column < 19; ++column)
            {
                layer.addEmitter(0.0f, osg::Vec3f());

                const float x
                    = column < 3 ? 2.0f + static_cast<float>(column) : 40.0f + static_cast<float>(column) * 9.0f;
                const float y = column < 3 ? 0.0f : static_cast<float>(column % 5) * 20.0f - 40.0f;
                for (std::int32_t puff = 0; puff < 20; ++puff)
                    layer.addSprite(
                        osg::Vec3f(x, y, static_cast<float>(puff) * 6.0f - 30.0f), column < 3 ? 25.0f : 8.0f);
            }

            const Shaders::VisibilityConstants constants = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f), 60.0f, width, height, 10000.0f);

            // Sixty puffs in every tile is most of the list, at any tile size the frame may have.
            const Binned tiles = bin(layer, constants, 1u << 22);
            ASSERT_TRUE(tiles.isWhole());
            EXPECT_EQ(tiles.mReport, tiles.getEntryCount());

            // The puffs whose balls hold the eye, in every tile: the first three columns stand 2, 3 and 4 ahead
            // with a radius of 25, so a puff holds the eye where x² + z² ≤ 625, i.e. |z| ≤ 24.9, 24.8 and 24.7:
            // the nine at -24 to 24 of each column, 27 in all. The rest of those columns are level with the eye's
            // plane without holding it, and reach only the tiles that can see them.
            std::vector<std::uint32_t> holding;
            for (std::uint32_t at = 0; at < 60; ++at)
            {
                const osg::Vec3f& position = layer.mSprites[at].mPosition;
                if (position.x() * position.x() + position.z() * position.z() <= 625.0f)
                    holding.push_back(at);
            }
            ASSERT_EQ(holding.size(), 27u);

            for (std::size_t tile = 0; tile < tiles.getTileCount(); ++tile)
            {
                const std::span<const std::uint32_t> run = tiles.getRun(tile);
                EXPECT_TRUE(std::includes(run.begin(), run.end(), holding.begin(), holding.end())) << "tile " << tile;
            }
        }

        /// A list without room for every run bins the tiles whose runs fit and marks the rest, reports what it
        /// needed, and is whole again once given that much.
        ///
        /// The runs lie in tile order and the ones that fit are a prefix, so those tiles are binned as a
        /// generous list bins them; every tile from the first whose end passed the room carries
        /// `SPRITE_TILE_UNBINNED` and the sprite count, and walks every sprite. The report sizes the next
        /// frame's list, so it must be the same number whether or not the runs fit, and the list given exactly
        /// that room must equal a generous one's, entry for entry.
        TEST_F(RtxSpriteBinPassTest, aListTooSmallForItsRunsBinsWhatFitsAndNamesWhatItNeeded)
        {
            Layer layer;
            layer.addEmitter(0.0f, osg::Vec3f());
            for (float y : { -8.0f, -4.0f, 0.0f, 4.0f, 8.0f })
                layer.addSprite(osg::Vec3f(40.0f, y, 0.0f), 30.0f);

            const Shaders::VisibilityConstants constants = lookingAlongX();

            const Binned generous = bin(layer, constants, sPlenty);
            ASSERT_TRUE(generous.isWhole());
            const std::size_t needed = generous.getEntryCount();
            ASSERT_GT(needed, 1u);
            EXPECT_EQ(generous.mReport, needed);

            const auto room = static_cast<std::uint32_t>(needed / 2);
            const Binned starved = bin(layer, constants, room);
            EXPECT_EQ(starved.mReport, needed);
            EXPECT_EQ(starved.mList[0], generous.mList[0]) << "the head";
            const std::size_t head = generous.mList[0];
            std::size_t binned = 0;
            std::size_t marked = 0;
            for (std::size_t tile = 0; tile < starved.getTileCount(); ++tile)
            {
                const bool fits = generous.mList[tile + 1] <= head + room;
                ASSERT_EQ(starved.isBinned(tile), fits) << "tile " << tile;
                if (fits)
                {
                    ++binned;
                    const std::span<const std::uint32_t> run = starved.getRun(tile);
                    const std::span<const std::uint32_t> whole = generous.getRun(tile);
                    EXPECT_TRUE(std::equal(run.begin(), run.end(), whole.begin(), whole.end())) << "tile " << tile;
                }
                else
                {
                    ++marked;
                    EXPECT_EQ(starved.mList[tile + 1], Shaders::SPRITE_TILE_UNBINNED | layer.mSprites.size())
                        << "tile " << tile;
                }
            }
            EXPECT_GT(binned, 0u) << "half the room binned no tile";
            EXPECT_GT(marked, 0u) << "half the room marked no tile";

            const Binned exact = bin(layer, constants, static_cast<std::uint32_t>(needed));
            ASSERT_TRUE(exact.isWhole());
            EXPECT_EQ(exact.mReport, needed);

            const std::size_t whole = exact.getTileCount() + 1 + needed;
            ASSERT_EQ(exact.mList.size(), whole);
            EXPECT_TRUE(std::equal(exact.mList.begin(), exact.mList.end(), generous.mList.begin()))
                << "the list given exactly its room differs from the one given plenty";
        }

        /// No sprites is every start at the head's end and nothing reported, so a frame with none
        /// reads no run at all and the next one asks for no room.
        TEST_F(RtxSpriteBinPassTest, noSpritesIsEveryStartAtTheHeadsEnd)
        {
            const Layer layer;
            const Binned tiles = bin(layer, lookingAlongX(), 0);

            ASSERT_TRUE(tiles.isWhole());
            for (std::size_t tile = 0; tile <= tiles.getTileCount(); ++tile)
                EXPECT_EQ(tiles.mList[tile], tiles.getTileCount() + 1) << "start " << tile;

            EXPECT_EQ(tiles.mReport, 0u);
        }
    }

    namespace
    {
        /// The pass, the pool it is recorded into, and what it makes of a world.
        ///
        /// **One pass for the whole fixture**, because building it compiles a pipeline and every test
        /// below hands it a different world rather than a different pass.
        struct Shading
        {
            const Device& mDevice;
            SpriteShadePass mPass;

            explicit Shading(const Device& device)
                : mDevice(device)
                , mPass(device)
            {
            }

            /// Runs the shading over `sprites` and `emitters` and gives the sprites back shaded, by the sky alone
            /// where `toSun` is nothing.
            ///
            /// The sprites are in read-back memory rather than host-written, because this reads them
            /// back: a host-written buffer is never read by the host.
            std::vector<Shaders::GpuSprite> over(std::span<const Shaders::GpuSprite> sprites,
                std::span<const Shaders::GpuEmitter> emitters, const std::optional<osg::Vec3f>& toSun)
            {
                constexpr VkBufferUsageFlags usage
                    = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

                const Buffer spriteTable = Buffer::readBack(mDevice.getMakers(), sprites.size_bytes(), usage, "test");
                const Buffer emitterTable = Testing::hostWritten(mDevice.getPool(), emitters, usage);
                const Buffer order = Buffer::deviceLocal(mDevice.getMakers(),
                    sprites.size() * Shaders::SPRITE_SHADE_LIGHTS * sizeof(std::uint64_t), usage, "test");

                spriteTable.writeAt(0, sprites);

                const Shaders::SpriteShadeConstants shade{
                    .mSprites = spriteTable.getDeviceAddress(),
                    .mEmitters = emitterTable.getDeviceAddress(),
                    .mOrder = order.getDeviceAddress(),
                    .mToSun = toSun.value_or(osg::Vec3f()),
                    .mEmitterCount = static_cast<std::uint32_t>(emitters.size()),
                    .mCount = static_cast<std::uint32_t>(sprites.size()),
                    .mLights = toSun.has_value() ? Shaders::SPRITE_SHADE_LIGHTS : 1u,
                };

                mDevice.getPool().submitAndWait(
                    [&](VkCommandBuffer commands) { mPass.record(commands, shade, nullptr); });

                std::vector<Shaders::GpuSprite> back(sprites.size());
                std::memcpy(back.data(), spriteTable.map(), sprites.size_bytes());

                return back;
            }
        };

        /// One emitter and its run, built so the grid is one unit a cell: a reach of sixteen over thirty-two
        /// cells, as long as no sprite is wider than eight. The centre sits at the origin, so a sprite's world
        /// position is its offset on the grid.
        struct Column
        {
            std::vector<Shaders::GpuSprite> mSprites;
            Shaders::GpuEmitter mEmitter{};

            Column()
            {
                mEmitter.mCentre = osg::Vec3f();
                mEmitter.mReach = 16.0f;
            }

            void add(const osg::Vec3f& position, float radius, float alpha)
            {
                Shaders::GpuSprite sprite{};
                sprite.mPosition = position;
                sprite.mRadius = radius;
                sprite.mAlpha = alpha;
                mSprites.push_back(sprite);
                mEmitter.mCount = static_cast<std::uint32_t>(mSprites.size());
            }

            void shade(Shading& shading, const std::optional<osg::Vec3f>& toSun)
            {
                mSprites = shading.over(mSprites, std::span<const Shaders::GpuEmitter>(&mEmitter, 1), toSun);
            }
        };

        /// Several columns laid end to end as one table, the way `Rtx::SceneDesc` lays one out:
        /// every run in one array, and each emitter naming where its own begins.
        struct Table
        {
            std::vector<Shaders::GpuSprite> mSprites;
            std::vector<Shaders::GpuEmitter> mEmitters;

            void add(Column column)
            {
                column.mEmitter.mFirst = static_cast<std::uint32_t>(mSprites.size());
                mEmitters.push_back(column.mEmitter);
                mSprites.insert(mSprites.end(), column.mSprites.begin(), column.mSprites.end());
            }

            void shade(Shading& shading, const std::optional<osg::Vec3f>& toSun)
            {
                mSprites = shading.over(mSprites, mEmitters, toSun);
            }
        };

        const osg::Vec3f sEast(1.0f, 0.0f, 0.0f);

        /// Everything below drives the one implementation there is, on the device it runs on. There is no host
        /// reference to check against, deliberately: a second implementation is two things to keep in step, so
        /// every figure is worked out by hand from what `spriteshade.h` says a layer count is.
        struct RtxSpriteShadeTest : Testing::DeviceTest
        {
            Shading mShading{ getDevice() };
        };

        /// A sprite behind another along the light reads that one's fade, and the one in front reads nothing.
        ///
        /// The near disc is eight in radius and the far sprite's point sits a unit off its axis between two
        /// cells, well inside the disc, so the read is exactly the fade and not a rim's fraction. The near
        /// sprite is that unit lower, so from the sky it is the far one, and the other's disc of four does not
        /// reach it six across.
        TEST_F(RtxSpriteShadeTest, aSpriteBehindAnotherReadsItsFade)
        {
            Column column;
            column.add(osg::Vec3f(6.0f, 0.0f, -1.0f), 8.0f, 0.75f);
            column.add(osg::Vec3f(0.0f, 0.0f, 0.0f), 4.0f, 1.0f);
            column.shade(mShading, sEast);

            EXPECT_FLOAT_EQ(column.mSprites[0].mSunLayers, 0.0f) << "nothing is nearer the sun";
            EXPECT_FLOAT_EQ(column.mSprites[1].mSunLayers, 0.75f) << "the near sprite's fade, once";
            EXPECT_FLOAT_EQ(column.mSprites[0].mSkyLayers, 0.0f) << "the higher one's disc does not reach it";
            EXPECT_FLOAT_EQ(column.mSprites[1].mSkyLayers, 0.0f) << "nothing is higher";
        }

        /// Layers add along the light, and the order the sprites arrive in is not the order they shade in.
        ///
        /// Three on the axis at twelve, six and nought, fading a half, a quarter and one: the last reads three
        /// quarters, the middle a half, the first nothing, from either end of the array. Along a run longer than
        /// the workgroup, whose walk is staged a workgroup at a time: 1,100 sprites on the axis, radius four,
        /// fading 1/1024 each, so the sprite with `k` nearer the sun reads exactly `k / 1024`, the 1,024th (the
        /// first of the second stretch) a whole layer.
        TEST_F(RtxSpriteShadeTest, layersAddUpAlongTheLightWhateverTheOrder)
        {
            const auto build = [this](bool reversed) {
                Column column;
                const std::array<float, 3> along{ 12.0f, 6.0f, 0.0f };
                const std::array<float, 3> fade{ 0.5f, 0.25f, 1.0f };
                for (std::size_t i = 0; i < 3; ++i)
                {
                    const std::size_t at = reversed ? 2 - i : i;
                    column.add(osg::Vec3f(along[at], 0.0f, 0.0f), 4.0f, fade[at]);
                }
                column.shade(mShading, sEast);
                return column;
            };

            const Column forward = build(false);
            EXPECT_FLOAT_EQ(forward.mSprites[0].mSunLayers, 0.0f);
            EXPECT_FLOAT_EQ(forward.mSprites[1].mSunLayers, 0.5f);
            EXPECT_FLOAT_EQ(forward.mSprites[2].mSunLayers, 0.75f);

            const Column backward = build(true);
            EXPECT_FLOAT_EQ(backward.mSprites[2].mSunLayers, 0.0f);
            EXPECT_FLOAT_EQ(backward.mSprites[1].mSunLayers, 0.5f);
            EXPECT_FLOAT_EQ(backward.mSprites[0].mSunLayers, 0.75f);

            constexpr std::size_t sLong = 1100;
            static_assert(sLong > 1024, "the long run is one stretch");
            Column stretched;
            for (std::size_t i = 0; i < sLong; ++i)
                stretched.add(
                    osg::Vec3f(15.0f - static_cast<float>(i) * (30.0f / sLong), 0.0f, 0.0f), 4.0f, 1.0f / 1024.0f);
            stretched.shade(mShading, sEast);
            for (std::size_t i = 0; i < sLong; ++i)
                ASSERT_EQ(stretched.mSprites[i].mSunLayers, static_cast<float>(i) / 1024.0f) << "sprite " << i;
        }

        /// A sprite beside the light's path to another is not in it.
        ///
        /// The near disc is two in radius and the far sprite four to the side of the axis: the rim's
        /// one-cell ramp reaches `2 + 0.5` and stops short of it.
        TEST_F(RtxSpriteShadeTest, aSpriteBesideTheLightsPathIsNotInIt)
        {
            Column column;
            column.add(osg::Vec3f(6.0f, 0.0f, 0.0f), 2.0f, 1.0f);
            column.add(osg::Vec3f(0.0f, 4.0f, 0.0f), 2.0f, 1.0f);
            column.shade(mShading, sEast);

            EXPECT_FLOAT_EQ(column.mSprites[1].mSunLayers, 0.0f);
        }

        /// A disc too small to reach a cell's centre counts its own area on the cell it is in.
        ///
        /// A radius of a quarter cell is an area of `pi / 16 = 0.19635`. Both sprites sit on a cell's centre
        /// (half a unit off the axis, the cells being centred on whole numbers from the reach's edge), so the
        /// point lands where the far sprite reads, whole.
        TEST_F(RtxSpriteShadeTest, aTinyDiscCountsItsArea)
        {
            Column column;
            column.add(osg::Vec3f(6.0f, -0.5f, -0.5f), 0.25f, 1.0f);
            column.add(osg::Vec3f(0.0f, -0.5f, -0.5f), 8.0f, 1.0f);
            column.shade(mShading, sEast);

            EXPECT_NEAR(column.mSprites[1].mSunLayers, 0.19635f, 1.0e-4f);
            EXPECT_FLOAT_EQ(column.mSprites[0].mSunLayers, 0.0f);
        }

        /// The sky is straight up, whatever the sun does.
        ///
        /// One sprite six units over another and one unit further from a low sun: the lower reads the upper's
        /// fade from the sky and nothing from the sun, and the upper reads nothing from either, the lower's
        /// disc being four in radius and the upper's path to the sun passing six above it.
        TEST_F(RtxSpriteShadeTest, theSkyIsStraightUp)
        {
            Column column;
            column.add(osg::Vec3f(-1.0f, 0.0f, 6.0f), 8.0f, 0.5f);
            column.add(osg::Vec3f(0.0f, 0.0f, 0.0f), 4.0f, 1.0f);
            column.shade(mShading, sEast);

            EXPECT_FLOAT_EQ(column.mSprites[1].mSkyLayers, 0.5f);
            EXPECT_FLOAT_EQ(column.mSprites[1].mSunLayers, 0.0f);
            EXPECT_FLOAT_EQ(column.mSprites[0].mSkyLayers, 0.0f);
            EXPECT_FLOAT_EQ(column.mSprites[0].mSunLayers, 0.0f);
        }

        /// A frame whose sun lights nothing is shaded by the sky alone: the sky's layers as under a sun, and the
        /// sun's the nought the sprites were built with, whose workgroups were never dispatched.
        ///
        /// One sprite six east of another and six over it, eight in radius and fading a half: nearer the sun and
        /// nearer the sky, its disc six from the other's point along either light, so the lower reads a half
        /// from each. The upper reads nothing, the lower's disc of four standing six from it and behind it.
        TEST_F(RtxSpriteShadeTest, aFrameWhoseSunLightsNothingIsShadedByTheSkyAlone)
        {
            const auto pair = [] {
                Column column;
                column.add(osg::Vec3f(6.0f, 0.0f, 6.0f), 8.0f, 0.5f);
                column.add(osg::Vec3f(0.0f, 0.0f, 0.0f), 4.0f, 1.0f);
                return column;
            };
            const auto shaded = [&](const std::optional<osg::Vec3f>& toSun) {
                Column column = pair();
                column.shade(mShading, toSun);
                return column;
            };

            const Column day = shaded(sEast);
            EXPECT_FLOAT_EQ(day.mSprites[1].mSunLayers, 0.5f);
            EXPECT_FLOAT_EQ(day.mSprites[1].mSkyLayers, 0.5f);
            EXPECT_FLOAT_EQ(day.mSprites[0].mSunLayers, 0.0f);
            EXPECT_FLOAT_EQ(day.mSprites[0].mSkyLayers, 0.0f);

            const Column night = shaded(std::nullopt);
            EXPECT_FLOAT_EQ(night.mSprites[1].mSunLayers, 0.0f) << "a sun that lights nothing shaded a sprite";
            EXPECT_FLOAT_EQ(night.mSprites[1].mSkyLayers, 0.5f);
            EXPECT_FLOAT_EQ(night.mSprites[0].mSunLayers, 0.0f);
            EXPECT_FLOAT_EQ(night.mSprites[0].mSkyLayers, 0.0f);

            // Two emitters, so a frame of one light gives each emitter its own workgroup and not each second one.
            Table table;
            table.add(pair());
            table.add(pair());
            table.shade(mShading, std::nullopt);
            EXPECT_FLOAT_EQ(table.mSprites[1].mSkyLayers, 0.5f);
            EXPECT_FLOAT_EQ(table.mSprites[3].mSkyLayers, 0.5f) << "the second emitter's sky was not shaded";
        }

        /// A flame, a rain streak and a lone puff are shaded by nothing.
        ///
        /// The workgroups they get read their emitter and return, so what they leave is the nought
        /// `toGpu` built the sprites with.
        TEST_F(RtxSpriteShadeTest, flamesStreaksAndLonePuffsAreNotShaded)
        {
            Column flame;
            flame.add(osg::Vec3f(6.0f, 0.0f, 0.0f), 8.0f, 1.0f);
            flame.add(osg::Vec3f(0.0f, 0.0f, 0.0f), 4.0f, 1.0f);
            flame.mEmitter.mFlags = Shaders::EMITTER_ADDITIVE;
            flame.shade(mShading, sEast);
            EXPECT_FLOAT_EQ(flame.mSprites[1].mSunLayers, 0.0f) << "a flame emits and shadows nothing";

            Column rain;
            rain.add(osg::Vec3f(6.0f, 0.0f, 0.0f), 8.0f, 1.0f);
            rain.add(osg::Vec3f(0.0f, 0.0f, 0.0f), 4.0f, 1.0f);
            rain.mEmitter.mWidth = 0.1f;
            rain.shade(mShading, sEast);
            EXPECT_FLOAT_EQ(rain.mSprites[1].mSunLayers, 0.0f) << "a streak is a thin thing";

            Column lone;
            lone.add(osg::Vec3f(0.0f, 0.0f, 0.0f), 4.0f, 1.0f);
            lone.shade(mShading, sEast);
            EXPECT_FLOAT_EQ(lone.mSprites[0].mSunLayers, 0.0f);
            EXPECT_FLOAT_EQ(lone.mSprites[0].mSkyLayers, 0.0f);
        }

        /// Every cell of a disc holds the coverage the analysis gives it. The tests above read a point deep
        /// inside a disc, where the whole footprint and its rim agree; this reads the rim, where
        /// `clamp(radius - distance + 0.5, 0, 1)` stops being one and starts being a fraction.
        ///
        /// A probe of no alpha reads and lays nothing, so one disc's footprint is what the grid holds however
        /// many points are put into it; the disc is further along the light than any of them, so it is laid
        /// before all of them. Half a unit off each axis is a cell's centre, where the read is that cell and not
        /// a blend of four (`aTinyDiscCountsItsArea`). A disc of six at a half of alpha is then
        /// `0.5 * clamp(6.5 - distance, 0, 1)` at a point `distance` cells away.
        TEST_F(RtxSpriteShadeTest, everyCellOfADiscHoldsTheCoverageTheAnalysisGivesIt)
        {
            struct Probe
            {
                float mAcross;
                float mUpward;
                float mExpected;
            };

            // Along one axis `distance` is the offset itself: whole out to five, the rim at six, nothing at seven.
            // On the diagonal three across and three up is `sqrt(18) = 4.2426`, still whole, and four and four
            // is `sqrt(32) = 5.6569`, which is `0.5 * 0.8431` on the rim.
            constexpr std::array<Probe, 6> sProbes{ {
                { 0.0f, 0.0f, 0.5f },
                { 5.0f, 0.0f, 0.5f },
                { 6.0f, 0.0f, 0.25f },
                { 7.0f, 0.0f, 0.0f },
                { 3.0f, 3.0f, 0.5f },
                { 4.0f, 4.0f, 0.5f * 0.84314575f },
            } };

            Column column;
            column.add(osg::Vec3f(6.0f, -0.5f, -0.5f), 6.0f, 0.5f);
            for (const Probe& probe : sProbes)
                column.add(osg::Vec3f(0.0f, -0.5f - probe.mAcross, -0.5f - probe.mUpward), 0.0f, 0.0f);

            column.shade(mShading, sEast);

            for (std::size_t at = 0; at < sProbes.size(); ++at)
                EXPECT_NEAR(column.mSprites[at + 1].mSunLayers, sProbes[at].mExpected, 1.0e-5f)
                    << "probe " << sProbes[at].mAcross << ", " << sProbes[at].mUpward;
        }

        /// A sun off every axis still finds what stands in its way.
        ///
        /// Two sprites on the diagonal, the nearer six root two along it: the same figures as on the
        /// axis, because the grid is laid across whatever the light is.
        TEST_F(RtxSpriteShadeTest, aSunOffTheAxesShadesAlongItself)
        {
            osg::Vec3f toSun(1.0f, 1.0f, 0.0f);
            toSun.normalize();

            Column column;
            column.add(toSun * 6.0f, 8.0f, 0.75f);
            column.add(osg::Vec3f(), 4.0f, 1.0f);
            column.shade(mShading, toSun);

            EXPECT_FLOAT_EQ(column.mSprites[0].mSunLayers, 0.0f);
            EXPECT_FLOAT_EQ(column.mSprites[1].mSunLayers, 0.75f);
        }

        /// Two sprites at one depth shade in index order, and only one order is allowed.
        ///
        /// The order is made total by breaking a tie on the index, so a sort that left equal depths in whichever
        /// order it found them would give either answer and a frame could flicker between the two; nothing above
        /// reaches a tie. Both sprites stand at one point (half a unit off each axis, a cell's centre, as in
        /// `aTinyDiscCountsItsArea`): the first lays half a layer where the second then reads it, and the second
        /// lays a whole one where nothing reads.
        TEST_F(RtxSpriteShadeTest, twoSpritesAtOneDepthShadeInIndexOrder)
        {
            Column column;
            column.add(osg::Vec3f(0.5f, -0.5f, -0.5f), 6.0f, 0.5f);
            column.add(osg::Vec3f(0.5f, -0.5f, -0.5f), 6.0f, 1.0f);
            column.shade(mShading, sEast);

            EXPECT_FLOAT_EQ(column.mSprites[0].mSunLayers, 0.0f) << "the lower index lays down first";
            EXPECT_FLOAT_EQ(column.mSprites[1].mSunLayers, 0.5f) << "and the higher one reads it";
            EXPECT_FLOAT_EQ(column.mSprites[0].mSkyLayers, 0.0f);
            EXPECT_FLOAT_EQ(column.mSprites[1].mSkyLayers, 0.5f);
        }

        /// The sort is a network over any length, so a run that is not a power of two sorts too.
        ///
        /// `sortRun` is Batcher's odd-even merge with every comparator touching a wire past the run removed,
        /// which needs no padding and so has no length it cannot take, where a bitonic network pads to a power
        /// of two and needs a cap. Every run from two to thirty-three, each a ladder along the light at one
        /// alpha: sprite `k` from the light has `k` whole layers over it, which comes out right only if the
        /// whole run came out in order. A radius of six covers the ladder's own point whole.
        TEST_F(RtxSpriteShadeTest, aRunOfAnyLengthComesOutInDepthOrder)
        {
            for (std::uint32_t count = 2; count <= 33; ++count)
            {
                Column column;
                for (std::uint32_t at = 0; at < count; ++at)
                    column.add(osg::Vec3f(static_cast<float>(at) - 0.5f, -0.5f, -0.5f), 6.0f, 1.0f);

                column.shade(mShading, sEast);

                // Index `at` stands at `at` along the light, so the run shades from the last index
                // back: the furthest along has nothing over it and the nearest the eye has them all.
                for (std::uint32_t at = 0; at < count; ++at)
                    ASSERT_FLOAT_EQ(column.mSprites[at].mSunLayers, static_cast<float>(count - 1 - at))
                        << "run of " << count << ", sprite " << at;
            }
        }

        /// Several emitters in one table are shaded apart, and each reads only its own run.
        ///
        /// The two lights of one emitter and the runs of two emitters all write the order buffer at once; this
        /// says none writes another's word: light `l`'s keys sit at `l * count`, and an emitter's own run
        /// inside that. Three emitters, each a pair on its own axis, with the figures of
        /// `aSpriteBehindAnotherReadsItsFade`.
        TEST_F(RtxSpriteShadeTest, emittersInOneTableAreShadedApart)
        {
            constexpr std::array<float, 3> sFades{ 0.75f, 0.5f, 0.25f };

            Table table;
            for (std::size_t which = 0; which < sFades.size(); ++which)
            {
                const osg::Vec3f centre(0.0f, 1000.0f * static_cast<float>(which), 0.0f);

                Column column;
                column.mEmitter.mCentre = centre;
                column.add(centre + osg::Vec3f(6.0f, 0.0f, 0.0f), 8.0f, sFades[which]);
                column.add(centre, 4.0f, 1.0f);
                table.add(std::move(column));
            }

            table.shade(mShading, sEast);

            for (std::size_t which = 0; which < sFades.size(); ++which)
            {
                EXPECT_FLOAT_EQ(table.mSprites[which * 2].mSunLayers, 0.0f) << "emitter " << which;
                EXPECT_FLOAT_EQ(table.mSprites[which * 2 + 1].mSunLayers, sFades[which]) << "emitter " << which;
            }
        }

        /// Counted with no layers behind it, which is what `getUnvalidatedHarness` is for: the
        /// validation layer allocates eleven times per recorded command buffer, and none of those
        /// are this renderer's.
        struct RtxSpriteShadeAllocationTest : Testing::DeviceTest
        {
            RtxSpriteShadeAllocationTest()
                : Testing::DeviceTest(Testing::Validation::Unvalidated)
            {
            }
        };

        /// Recording the shading a second time goes to the heap not at all.
        ///
        /// This runs on every frame, and what the pass records (a barrier, a bind, a push, a dispatch) may not
        /// reach the allocator: a `std::string` debug label or a per-call vector of barriers would be a
        /// per-frame allocation. Recorded twice into one command buffer, the first warming whatever
        /// legitimately allocates once; the second shades the same world again, which changes no answer.
        TEST_F(RtxSpriteShadeAllocationTest, recordingTheShadingAgainDoesNotTouchTheHeap)
        {
            constexpr VkBufferUsageFlags usage
                = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

            Column column;
            column.add(osg::Vec3f(6.0f, 0.0f, -1.0f), 8.0f, 0.75f);
            column.add(osg::Vec3f(0.0f, 0.0f, 0.0f), 4.0f, 1.0f);

            Shading shading(getDevice());

            const std::span<const Shaders::GpuSprite> sprites(column.mSprites);
            const Buffer spriteTable = Buffer::readBack(getDevice().getMakers(), sprites.size_bytes(), usage, "test");
            const Buffer emitterTable
                = Testing::hostWritten(getPool(), std::span<const Shaders::GpuEmitter>(&column.mEmitter, 1), usage);
            const Buffer order = Buffer::deviceLocal(getDevice().getMakers(),
                sprites.size() * Shaders::SPRITE_SHADE_LIGHTS * sizeof(std::uint64_t), usage, "test");

            spriteTable.writeAt(0, sprites);

            const Shaders::SpriteShadeConstants shade{
                .mSprites = spriteTable.getDeviceAddress(),
                .mEmitters = emitterTable.getDeviceAddress(),
                .mOrder = order.getDeviceAddress(),
                .mToSun = sEast,
                .mEmitterCount = 1,
                .mCount = static_cast<std::uint32_t>(sprites.size()),
                .mLights = Shaders::SPRITE_SHADE_LIGHTS,
            };

            std::size_t spent = 0;
            shading.mDevice.getPool().submitAndWait([&](VkCommandBuffer commands) {
                shading.mPass.record(commands, shade, nullptr);

                spent = Testing::allocationsIn([&] { shading.mPass.record(commands, shade, nullptr); });
            });

            EXPECT_EQ(spent, 0u) << spent << " allocations to record the shading";

            std::vector<Shaders::GpuSprite> back(sprites.size());
            std::memcpy(back.data(), spriteTable.map(), sprites.size_bytes());
            EXPECT_FLOAT_EQ(back[1].mSunLayers, 0.75f) << "and the same answer as a single recording";
        }
    }
}
