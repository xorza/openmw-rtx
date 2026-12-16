#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Math>
#include <osg/Matrixf>
#include <osg/Vec2d>
#include <osg/Vec2f>
#include <osg/Vec3d>
#include <osg/Vec3f>

#include <apps/components_tests/rtx/support/displaycurve.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/shadowalpha.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/ripple.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtx/world/wavespectrum.hpp>
#include <components/rtxvulkan/shaders/shared/fields.h>
#include <components/rtxvulkan/shaders/shared/ripple.h>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// What the centre pixel must read over `depth` units of flat water with a bed under it.
        ///
        /// The bed is the tests' grey, an albedo of 0.5, and **the water is crossed twice**: the sun
        /// is attenuated on its way down and again on the way back up to the eye, so what arrives is
        /// the product of two paths and not one of them. Lighting the bottom as though the water
        /// over it were not there is what makes the same column read differently from above and
        /// below.
        ///
        /// The way down is the *slant* path — Snell bends the sun to `asin(sin(zenith) / IOR)` and
        /// it crosses `depth / cos` of water — while the way back is vertical, because the camera
        /// is. The cosine on the bed stays the sun's own in air: refraction at a level surface moves
        /// no flux across a horizontal patch, so what lands on the bottom is what fell on the top
        /// times whatever the longer path took.
        ///
        /// **And the surface takes its Fresnel share twice**: off the sun on the way in, Schlick's
        /// `F0 + (1 - F0)(1 - cos)^5` at the sun's own zenith, and off the eye's view on the way out,
        /// the two per cent the vertical view loses.
        ///
        /// Nothing else adds. The scattering term meets a black ambient, and the sky is black.
        std::int32_t throughFlatWater(float depth, float zenith, std::size_t channel)
        {
            const float sine = std::sin(zenith) / Shaders::WATER_IOR;
            const float refracted = std::sqrt(1.0f - sine * sine);

            const float down
                = std::exp(-Shaders::WATER_EXTINCTION[static_cast<std::int32_t>(channel)] * depth / refracted);
            const float up = std::exp(-Shaders::WATER_EXTINCTION[static_cast<std::int32_t>(channel)] * depth);
            const float bed = 0.5f * sSunOverWater * std::cos(zenith) * Shaders::INV_PI;
            const float grazing = std::pow(1.0f - std::cos(zenith), 5.0f);
            const float in = 1.0f - (Shaders::WATER_F0 + (1.0f - Shaders::WATER_F0) * grazing);

            return encodeSrgb(bed * down * up * in * (1.0f - Shaders::WATER_F0));
        }

        /// Water is seen by a camera and not by a shadow ray, and the mask is what says so.
        ///
        /// Sunlight reaching a seabed has come through the surface, so a sea that occluded would
        /// black out every shallow in the game. Telling traversal in the mask costs nothing; the
        /// alternative — non-opaque water and a candidate loop that waves shadow rays past — was
        /// measured at half the frame rate, because every shadow ray crossing the sea then invokes a
        /// shader where traversal alone had been enough.
        TEST_F(RtxVisibilityTest, waterIsVisibleToACameraAndInvisibleToAShadowRay)
        {
            const auto made = [](MaterialKind kind) {
                return [kind](SceneDesc& scene, std::span<const osg::Vec3f, 4> pane) {
                    Material material;
                    material.mKind = kind;
                    addQuad(scene, pane, scene.addMaterial(material));
                };
            };

            // A solid pane stops the camera's ray and the sun's alike, so the wall behind is dark.
            EXPECT_EQ(paneOverWall(made(MaterialKind::Surface), false)[0], 0) << "a solid pane shadows the wall";

            // The same pane as water: the camera still meets it, and the sun goes straight through.
            // 0.5 albedo times 2.0 over pi is 0.318310, which encodes to 153 of 255.
            EXPECT_EQ(paneOverWall(made(MaterialKind::Water), false)[0], 153) << "and water does not";

            // And the camera does still meet it. Asserted as "bluer than it is red", which the wall
            // cannot be at any brightness — it is grey through every channel — and which survives
            // water's shading changing, as it will.
            const std::array<std::uint8_t, 3> seen = paneOverWall(made(MaterialKind::Water), true);
            EXPECT_GT(seen[2], seen[0]) << "though a camera still sees it";
        }

        /// The player's own arms are seen by the eye and shadow nothing.
        ///
        /// The same pane as the water's test, placed as first person: the patch of wall behind it
        /// reads exactly what it reads with nothing in the way, and the pane is still there to look
        /// at. A pair of hands with no body behind them would otherwise cast the shadow of a pair of
        /// hands, which the game's own casting masks never let it do.
        TEST_F(RtxVisibilityTest, theFirstPersonArmsAreSeenAndShadowNothing)
        {
            const auto placed = [](bool firstPerson) {
                return [firstPerson](SceneDesc& scene, std::span<const osg::Vec3f, 4> pane) {
                    scene.addInstance(MeshInstance{
                        .mMesh = addQuadMesh(scene, pane),
                        .mClass = firstPerson ? InstanceClass::FirstPerson : InstanceClass::Static,
                    });
                };
            };

            const std::uint8_t open = paneOverWall([](SceneDesc&, std::span<const osg::Vec3f, 4>) {}, false)[0];
            ASSERT_GT(open, 0) << "the sun lights the wall";
            EXPECT_EQ(paneOverWall(placed(false), false)[0], 0) << "a solid pane shadows the wall";
            EXPECT_EQ(paneOverWall(placed(true), false)[0], open) << "and the arms do not";
            EXPECT_GT(paneOverWall(placed(true), true)[0], 0) << "though the eye still sees them";
        }

        /// Water over a bed, absorbing exactly what Beer-Lambert says it should over the path taken.
        ///
        /// A flat sea, so the surface is its own plane and the ray crosses the depth once rather than
        /// through whatever facet a wave put in the way. Nearly straight down — `makeCamera` will not
        /// take a look along the world's up axis, so this is a fifth of a degree off it, where the
        /// cosine is 0.99999 and Fresnel is its head-on 0.02.
        ///
        /// **The sun's path is not the depth unless the sun is overhead**, which is the second half
        /// of this: it enters at Snell's angle and crosses more water than it would straight down.
        ///
        /// Every expectation here derives from `WATER_EXTINCTION`, so a tuning pass is one line
        /// rather than five pieces of arithmetic that quietly stop describing the shader.
        TEST_F(RtxVisibilityTest, waterTakesWhatBeerLambertSaysOverThePathTheLightTook)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float depth = 200.0f;

            // A bed and a surface, both level and both wide enough to fill the frame.
            const SceneDesc scene = makeFlooded(identities, 400.0f, depth);

            const auto look = [&](float zenith) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -1.0f, 400.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                litThroughWater(camera, zenith);

                // No height at all, which is a flat sea: a table whose amplitudes are zero. It is
                // also what makes the caustic exactly one — a flat surface has no curvature to
                // gather anything with, so the Jacobian is the identity.
                const Frame frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                return std::array<std::int32_t, 3>{ frame.byte(centre), frame.byte(centre + 1),
                    frame.byte(centre + 2) };
            };

            // A sun as near overhead as the reflection allows, where `throughFlatWater`'s slant is
            // a part in three thousand and the answer is all but exactly `bed * T^2`:
            //
            //   0.5 * 2.0 / pi = 0.318310, times the two transmittances, times the 0.98 that is not
            //   the surface's own reflection.
            const std::array<std::int32_t, 3> overhead = look(sNearlyOverhead);
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_NEAR(overhead[channel], throughFlatWater(depth, sNearlyOverhead, channel), 1)
                    << "channel " << channel << " under a sun all but overhead";

            // And the ordering that makes this water's colour. Red goes first — every water absorbs
            // it within a metre or two, which is the one thing about water's colour that is not a
            // matter of taste. **Blue survives longest**, which is why a body of water reads blue
            // once it is deep enough to read as anything: water absorbs red twenty-five times as
            // fast as blue, and the dissolved matter that stains a coast blue-ward does not close
            // that. It is also what `WATER_SCATTER_SHIPPED` says, its own peak being in blue.
            EXPECT_LT(overhead[0], overhead[1]) << "red is taken before green";
            EXPECT_LT(overhead[1], overhead[2]) << "and green before blue";

            // And now 45 degrees off the vertical, where the slant is the whole point. Snell's law
            // turns the sun to `asin(sin(45) / 1.333)` = 32.03 degrees, so it reaches a bed 200
            // units down after 200 / cos(32.03) = 235.93 units of water rather than 200 — while the
            // view back up is unchanged. One expectation serves both angles, which is what makes
            // this a measurement of the zenith rather than two unrelated numbers.
            const float slanted = osg::DegreesToRadians(45.0f);
            const std::array<std::int32_t, 3> across = look(slanted);
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_NEAR(across[channel], throughFlatWater(depth, slanted, channel), 1)
                    << "channel " << channel << " under a slanted sun";

            // The parameter has to matter, and it does in the direction physics says: a slanted sun
            // both meets the bed at a cosine and crosses more water to get there, so less of it
            // comes back. Red, which the extra 36 units of water costs the most.
            EXPECT_LT(across[0], overhead[0]) << "a slanted sun reaches the bed with less left";
        }

        /// What walked through the water bends its surface where it walked and nowhere else.
        ///
        /// **Two frames of one flat sea, one with a footfall pressed into it.** The ring the
        /// footfall spreads tilts the surface's normal, and a tilted normal refracts the eye's ray
        /// to another point of the bed and reflects another patch of sky, so the picture moves
        /// inside the ring's reach and nowhere beyond it. After thirty steps the springs have
        /// carried the ring about sixteen texels — forty units — from where it was pressed, which
        /// at four hundred units up under a sixty-degree frame is a handful of pixels about the
        /// centre; the frame's corner looks at water a hundred and fifty units out, where nothing
        /// has arrived.
        TEST_F(RtxVisibilityTest, aFootfallBendsTheWaterWhereItWalkedAndNowhereElse)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreOf(size);
            constexpr float depth = 100.0f;

            SceneDesc scene = makeFlooded(identities, 4000.0f, depth);

            // A sun well off the vertical, so a tilted surface refracts and reflects visibly
            // different light rather than the same overhead sun.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 400.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            litThroughWater(camera, osg::DegreesToRadians(45.0f));

            // A frame on the scene with nothing pressed, which stands the field, and then the run
            // on the scene placed again, as the walk puts it: its footfalls are pressed on the run's
            // first frame, a sixtieth after the field was stood, and stepped thirty times in all.
            const Shot stand{ .mSea = SeaState{ .mSignificantHeight = 0.0f },
                .mFrames = 1,
                .mAverage = false,
                .mWaterStep = 1.0f / Shaders::RIPPLE_STEP_RATE };
            const Shot run{ .mSea = SeaState{ .mSignificantHeight = 0.0f },
                .mFrames = 30,
                .mAverage = false,
                .mFirstFrame = 1,
                .mWaterStep = 1.0f / Shaders::RIPPLE_STEP_RATE,
                .mSetScene = false };

            // The footfall goes on the scene between the two, once: what the scene lists is kept
            // again at every placement, and a stand set on it after spends it on a clock run back
            // to nought, which presses nothing.
            const auto look = [&](const bool walk) {
                shoot(scene, {}, camera, size, stand);
                if (walk && scene.ripples().empty())
                    scene.addRipple(RippleImpulse{ .mAt = osg::Vec2d(), .mSize = 12.0f });
                return shoot(scene, {}, camera, size, run).bytes();
            };

            const std::vector<std::uint8_t> still = look(false);
            const std::vector<std::uint8_t> walked = look(true);

            EXPECT_NE(still, walked) << "the footfall moved nothing";

            // Within four pixels of the centre something moved; at the corner nothing did.
            bool movedNear = false;
            for (std::size_t y = size / 2 - 4; y <= size / 2 + 4; ++y)
                for (std::size_t x = size / 2 - 4; x <= size / 2 + 4; ++x)
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        movedNear
                            = movedNear || still[(y * size + x) * 4 + channel] != walked[(y * size + x) * 4 + channel];
            EXPECT_TRUE(movedNear) << "the ring is not where the footfall was";

            for (std::size_t at = 0; at < 4 * 4; ++at)
                EXPECT_EQ(still[at], walked[at]) << "the corner moved, at value " << at;

            EXPECT_EQ(still[centre * 4 + 3], walked[centre * 4 + 3]) << "coverage is not the surface's";

            // **A cut keeps the wake, and only another worldspace takes it**, as the rasterizer
            // keeps its ripples over a teleport and lets them go with the worldspace. One frame
            // after the walk at the walk's last moment, so nothing is stepped or pressed, past a
            // cut: the ring still bends the surface, where the frame past a worldspace change shows
            // the water the walk left.
            const auto oneAfterTheWalk = [&](const HistoryLoss loss) {
                look(true);
                return shoot(scene, {}, camera, size,
                    Shot{ .mSea = SeaState{ .mSignificantHeight = 0.0f },
                        .mFrames = 1,
                        .mAverage = false,
                        .mFirstFrame = 30,
                        .mLoss = loss,
                        .mWaterStep = 1.0f / Shaders::RIPPLE_STEP_RATE,
                        .mSetScene = false })
                    .bytes();
            };
            const std::vector<std::uint8_t> kept = oneAfterTheWalk(HistoryLoss::Cut);
            EXPECT_NE(kept, oneAfterTheWalk(HistoryLoss::Worldspace)) << "a cut took the wake";
        }

        /// Deep water settles at what it scatters, and at half what only-the-return-leg would give.
        ///
        /// Light scattered toward the eye had to get down there first. Attenuating only the way back
        /// lets deep water asymptote to the scattering colour at full sky brightness, which is a
        /// milky sheet rather than a channel. Integrating both legs replaces `1 - T` with
        /// `(1 - T^2) / 2` — the same answer in the shallows, half as bright where it settles.
        ///
        /// **The bed sends nothing back**: it is the refracting field's own surface, which takes the
        /// ambient through its bounce alone, and the bounce escapes to a black sky. So what comes back
        /// is the scattering term over the two legs, in every channel. The fields split the Fresnel
        /// shares, each at twice its own, and the composite blends them half and half, which is the
        /// pixel the shares describe. Two thousand units down, red's `T^2` is `exp(-14.973)`, three
        /// parts in ten million, and blue's `exp(-1.3716)` = 0.25371:
        ///
        ///   red    0.04 * 0.5 * (1 - 3.1e-7) = 0.0199999, times the 0.97963 not Fresnel = 0.0195925
        ///          1.055 * 0.0195925^(1/2.4) - 0.055 = 0.14988, or 38 of 255
        ///   blue   0.12333 * 0.5 * (1 - 0.25371) = 0.046022, times 0.97963 = 0.045084, or 60
        ///
        /// Only the return leg would put red at 56 — the factor of two, made visible.
        ///
        /// **And water with no bottom at all settles there outright**, which is the second half of
        /// this. A refraction that finds nothing went *down*, and down from the surface there is
        /// water whether or not this renderer holds the bed for it — so what comes back is the
        /// scattering term with no bed to stop the column, `(1 - 0) / 2`. Two thousand units is deep
        /// for red and nothing like deep for blue, which the bed's water stops at 60 and the
        /// bottomless water carries to 70.
        ///
        /// Read as sky instead, it comes back through 2000 units of water at half of blue, drawing
        /// the edge of the loaded terrain across the sea as a line with brighter water beyond it.
        TEST_F(RtxVisibilityTest, deepWaterSettlesAtHalfWhatOneAttenuatedLegWouldGive)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float depth = 2000.0f;

            // No sun and a black sky, so the ambient is the only light and the two per cent that
            // reflects off the surface reflects nothing.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 400.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            camera.mAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);
            camera.mWaterAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);

            const auto look = [&](const SceneDesc& scene) {
                // No height at all, which is a flat sea: a table whose amplitudes are zero.
                const Frame frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                return std::array<std::int32_t, 3>{ frame.byte(centre), frame.byte(centre + 1),
                    frame.byte(centre + 2) };
            };

            // The two legs' scattering over the bed, off the constants, for the reason the expectations
            // below are: 38 in red and 60 in blue, as the derivation above works out.
            const std::array<std::int32_t, 3> bedded = look(makeFlooded(identities, 4000.0f, depth));
            EXPECT_EQ(bedded[0], 38) << "red, settled at what the water scatters";
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const float kept
                    = std::exp(-2.0f * Shaders::WATER_EXTINCTION[static_cast<std::int32_t>(channel)] * depth);
                EXPECT_NEAR(bedded[channel],
                    encodeSrgb(Shaders::WATER_SCATTER_SHIPPED[static_cast<std::int32_t>(channel)] * 0.5f * (1.0f - kept)
                        * (1.0f - Shaders::WATER_F0)),
                    1)
                    << "channel " << channel << " over the bed";
            }

            // The same column with the bed taken out from under it, which is the asymptote itself:
            // `WATER_SCATTER_SHIPPED * 0.5`, less Fresnel. Off the constants rather than written out, for
            // the reason the expectations above are.
            const std::array<std::int32_t, 3> bottomless = look(makeOpenWater(identities, 4000.0f));
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_NEAR(bottomless[channel],
                    encodeSrgb(Shaders::WATER_SCATTER_SHIPPED[static_cast<std::int32_t>(channel)] * 0.5f
                        * (1.0f - Shaders::WATER_F0)),
                    1)
                    << "channel " << channel << " over water with no bottom";

            // And the bed at 2000 units still stops the column in the channel it is not deep for, 60
            // against 70, so this cannot pass by the two scenes rendering the same picture.
            EXPECT_GE(bottomless[2] - bedded[2], 8) << "blue reaches a bed 2000 units down";
        }

        /// The same column of water has to look the same from either side of it.
        ///
        /// Seen from ten units above, a ray crosses the surface, the water and back; seen from ten
        /// units below, it crosses the water and is fogged by it directly. Those are different code
        /// paths through the same physics, and they cannot agree while the light reaching the bottom
        /// is not attenuated by the water over it; neither view is obviously wrong on its own.
        TEST_F(RtxVisibilityTest, aColumnOfWaterAgreesFromAboveAndFromBelow)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float depth = 200.0f;

            const SceneDesc scene = makeFlooded(identities, 400.0f, depth);

            // A fifth of a degree off the vertical, which `makeCamera` insists on and which changes
            // the path by a part in ten thousand.
            const auto look = [&](float from) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -0.05f, from), osg::Vec3f(0.0f, 0.0f, from - 10.0f), 60.0f, size, size, 10000.0f);
                litThroughWater(camera);

                const Frame frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                return std::array<std::int32_t, 3>{ frame.byte(centre), frame.byte(centre + 1),
                    frame.byte(centre + 2) };
            };

            // Ten above and ten below, and the two legitimately differ by a little. From above the
            // ray crosses the whole 200 units after the surface and loses two per cent to Fresnel on
            // the way in; from below it crosses 190 and meets no surface at all. In radiance that is
            //
            //   exp(0.003743 * 10) / 0.98 = 1.059
            //
            // for red, which the sRGB curve compresses to under three per cent of a byte — so 75 and
            // 77, and a tolerance of two rather than a round fraction chosen to pass.
            const std::array<std::int32_t, 3> above = look(10.0f);
            const std::array<std::int32_t, 3> below = look(-10.0f);

            EXPECT_GT(above[0], 0) << "the bed is visible from above";
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_NEAR(below[channel], above[channel], 2) << "channel " << channel << ": " << above[channel]
                                                               << " from above, " << below[channel] << " from below";
        }

        /// **The water ends at its plane, whether or not a surface stands there.** An eye fifty units
        /// under the plane, with no water mesh anywhere, looks straight up at the sun: its ray rises
        /// through the plane, meets nothing, and escapes with the far plane for its distance. The
        /// column in front of it is the fifty units under the plane, so the pixel is the same under a
        /// far plane of ten thousand units and of a hundred thousand; marched to the far plane, the
        /// column scattered the sun's shaft over the whole of it, ten times as far under the second.
        /// A bed a thousand units down keeps the scene from being empty, out of the eye's view.
        TEST_F(RtxVisibilityTest, anEyeUnderThePlaneSeesWaterOnlyAsFarAsThePlane)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            SceneDesc scene(identities);
            addQuad(scene, sheetAt(400.0f, -1000.0f));

            const auto look = [&](float far) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -0.05f, -50.0f), osg::Vec3f(0.0f, 0.0f, 50.0f), 60.0f, size, size, far);
                litThroughWater(camera);

                const Frame frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                return std::array<std::int32_t, 3>{ frame.byte(centre), frame.byte(centre + 1),
                    frame.byte(centre + 2) };
            };

            const std::array<std::int32_t, 3> near = look(10000.0f);
            const std::array<std::int32_t, 3> farther = look(100000.0f);

            EXPECT_GT(near[1], 0) << "the fifty units of water scatter the sun toward the eye";
            EXPECT_EQ(near, farther) << "the column ran on past the plane to the far plane";
        }

        /// **A submerged surface's sun shadow is cast along the refracted path**, as its light and
        /// its caustic come: the sun that reaches a bed bent at the surface, so what stands over the
        /// water shades the bed where the bent path leaves it. Cast straight along the sun's
        /// direction in the air instead, the shadow landed up-sun of where it lies — by half as much
        /// again as the depth under a sun thirty degrees high.
        ///
        /// By hand: the sun thirty degrees up along +X, `(0.866025, 0, 0.5)`, bends to travel
        /// `(-0.649519, 0, -0.760345)` through water of index 1.333. A roof forty units square
        /// stands fifty units over the surface at the origin, and the bed is fifty under it.
        /// Straight through, its shadow's middle is `-0.866025 * 100 / 0.5 = -173.2`. Bent, the path
        /// meets the surface at `-0.866025 * 50 / 0.5 = -86.6` and the bed a further
        /// `0.649519 * 50 / 0.760345 = 42.71` along, at `-129.3`. An eye under the surface looks
        /// straight down on both, and the one the roof shades is the dark one.
        ///
        /// **Shallow enough for the water's cone** (`waterLimb`), `3° + 6.58°` over the 65.8 units the path
        /// crosses: a line drawn from `-129.3` leans 30.9 to 50.1 degrees and comes up 30.0 to 59.8 units
        /// along, so the leg over the surface meets the roof's height between `-12.7` and `17.1`, inside its
        /// twenty either side; from `-173.2`, between `-56.6` and `-26.8`, wholly outside.
        TEST_F(RtxVisibilityTest, aSubmergedSurfacesSunShadowFollowsTheBentPath)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 65;
            constexpr float middle = -151.0f;
            constexpr float across = 200.0f;

            SceneDesc scene = makeFlooded(identities, 1000.0f, 50.0f);
            addQuad(scene, sheetAt(20.0f, 50.0f));

            const osg::Matrixf view = osg::Matrixf::lookAt(
                osg::Vec3f(middle, 0.0f, -10.0f), osg::Vec3f(middle, 0.0f, -100.0f), osg::Vec3f(0.0f, 1.0f, 0.0f));
            Shaders::VisibilityConstants camera = constantsFor(
                makeOrthographicCameraFromView(view, across, across, size, size, 1.0f, 1000.0f).value(), SceneOrigin());
            camera.mSun = Shaders::sunSource(osg::Vec3f(0.866025f, 0.0f, 0.5f), osg::Vec3f(10.0f, 10.0f, 10.0f));
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mAmbient = osg::Vec3f();
            camera.mWaterLevel = 0.0f;

            const Frame frame
                = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f }, .mFrames = 16 });

            // The green channel, which the water takes least of, over the three pixels about each
            // point on the middle row: a pixel is 3.1 units, and the roof is forty across.
            const auto around = [&](float x) {
                const auto column
                    = static_cast<std::int32_t>(std::lround((x - middle) / across * size + 0.5f * (size - 1)));
                float sum = 0.0f;
                for (std::int32_t at = column - 1; at <= column + 1; ++at)
                    sum += frame.at((std::size_t{ size / 2 } * size + static_cast<std::size_t>(at)) * 4 + 1);
                return sum;
            };

            const float bent = around(-129.3f);
            const float straight = around(-173.2f);
            EXPECT_LT(bent, 0.7f * straight) << "the roof shades the bed where the bent path leaves it";
        }

        /// **A shadow under the water is drawn across the water's cone, which widens with the water crossed**
        /// (`waterLimb`), so what stands in the water casts a soft edge on the bed rather than a razor one, and so
        /// does what stands over it: the leg over the surface leaves from where the drawn leg comes up.
        ///
        /// The bed is 150 units down, so the light crosses `150 · 1.0003` of water nearly overhead and arrives
        /// across `3° + 15.005°`. A sheet covers every x under nought, fifty units over the bed or five over the
        /// surface. A bed point a distance off the edge keeps the share of that cone the sheet leaves, which this
        /// integrates over the cone as `coneDirection` draws it, even in solid angle: up to the sheet under the
        /// water, and up to the surface for the one over it, whose five units across the sky's own three degrees
        /// move an edge a quarter of a unit. **The old line reached 2.6 units across the sheet under the water,
        /// and the leg over it left from one point**, so ten units either side of either edge was wholly lit or
        /// wholly dark.
        ///
        /// The water scatters nothing and the sky is black, so a pixel is the bed's direct light alone and its
        /// share is the shaded frame over the open one. Every row of a column is one point's share, so the
        /// tolerance holds `√(0.25 / (65 · 64)) = 0.008` a column, and the pixel's own width about its centre.
        TEST_F(RtxVisibilityTest, aShadowUnderTheWaterIsDrawnAcrossTheWatersWiderCone)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 65;
            constexpr float across = 65.0f;
            constexpr float depth = 150.0f;
            constexpr float over = 50.0f;
            constexpr float wide = 2000.0f;

            const osg::Matrixf view = osg::Matrixf::lookAt(
                osg::Vec3f(0.0f, 0.0f, -110.0f), osg::Vec3f(0.0f, 0.0f, -depth), osg::Vec3f(0.0f, 1.0f, 0.0f));
            Shaders::VisibilityConstants camera = constantsFor(
                makeOrthographicCameraFromView(view, across, across, size, size, 1.0f, 1000.0f).value(), SceneOrigin());
            litThroughWater(camera);
            camera.mWaterScatter = osg::Vec3f();
            camera.mAmbient = osg::Vec3f();

            const Shot shot{ .mSea = SeaState{ .mSignificantHeight = 0.0f }, .mFrames = 64 };
            const auto shadedAt = [&](float height) {
                SceneDesc scene = makeFlooded(identities, 4000.0f, depth);
                const std::array<osg::Vec3f, 4> sheet{ osg::Vec3f(-wide, -wide, height),
                    osg::Vec3f(0.0f, -wide, height), osg::Vec3f(0.0f, wide, height), osg::Vec3f(-wide, wide, height) };
                addQuad(scene, sheet);
                return shoot(scene, {}, camera, size, shot);
            };
            const Frame open = shoot(makeFlooded(identities, 4000.0f, depth), {}, camera, size, shot);

            // The cone as the shader opens it: about the bent line, the sun's own half angle widened by the path.
            const double sun = osg::DegreesToRadians(2.0);
            const double bentSine = std::sin(sun) / double{ Shaders::WATER_IOR };
            const osg::Vec3d axis(0.0, -bentSine, std::sqrt(1.0 - bentSine * bentSine));
            const double path = depth / axis.z();
            const double half = std::min(double{ Shaders::SUN_SHADOW_RADIUS } + Shaders::WATER_SHADOW_SPREAD * path,
                std::max(double{ Shaders::SUN_SHADOW_RADIUS }, double{ Shaders::WATER_SHADOW_RADIUS }));
            ASSERT_NEAR(osg::RadiansToDegrees(half), 18.005, 0.001) << "the cone this test is drawn for";

            // The share an edge `rise` over the bed leaves of a point `x` off it, over a grid even in solid angle.
            const osg::Vec3d first = osg::Vec3d(1.0, 0.0, 0.0);
            const osg::Vec3d second = axis ^ first;
            const auto kept = [&](double x, double rise) {
                constexpr std::int32_t steps = 400;
                std::int32_t lit = 0;
                for (std::int32_t a = 0; a < steps; ++a)
                    for (std::int32_t b = 0; b < steps; ++b)
                    {
                        const double cosine = 1.0 - (a + 0.5) / steps * (1.0 - std::cos(half));
                        const double sine = std::sqrt(1.0 - cosine * cosine);
                        const double turn = 2.0 * osg::PI * (b + 0.5) / steps;
                        const osg::Vec3d d
                            = axis * cosine + first * (sine * std::cos(turn)) + second * (sine * std::sin(turn));
                        lit += x + rise * d.x() / d.z() >= 0.0 ? 1 : 0;
                    }
                return static_cast<double>(lit) / static_cast<double>(steps * steps);
            };

            const float pixel = across / size;
            const auto expectShares = [&](const Frame& dark, double rise, std::initializer_list<float> points) {
                for (const float x : points)
                {
                    const auto column = static_cast<std::uint32_t>(std::lround(x / pixel + 0.5f * (size - 1)));
                    const double centre = (static_cast<double>(column) - 0.5 * (size - 1)) * pixel;
                    double share = 0.0;
                    for (std::uint32_t row = 0; row < size; ++row)
                    {
                        const std::size_t at = (std::size_t{ row } * size + column) * 4 + 1;
                        ASSERT_GT(open.at(at), 0.0f) << "the bed lit at row " << row;
                        share += double{ dark.at(at) } / double{ open.at(at) };
                    }
                    EXPECT_NEAR(share / size, kept(centre, rise), 0.03)
                        << "the share an edge " << rise << " over the bed leaves at " << centre;
                }
            };

            const Frame underneath = shadedAt(over - depth);
            expectShares(underneath, over, { -10.0f, 0.0f, 10.0f });

            // **And the denoiser is told the cone's penumbra**, the sheet under the water's last frame's: a stopped
            // bit's is its drawn ray's distance to the sheet, `50 / cos` of how far it leans off the vertical,
            // times the water's tangent, in pixels a unit across — `16.2` to `17.3`, where the sun's own three
            // degrees made it `2.6`.
            std::vector<float> bits;
            std::vector<float> widths;
            mProbe.readChannel(Channel::Shadowed, bits);
            Testing::penumbraeOf(bits, widths);
            const double tangent = std::tan(half) / double{ pixel };
            const double lean = half + std::asin(bentSine);
            std::size_t stopped = 0;
            for (std::size_t at = 0; at < widths.size(); ++at)
            {
                if (Testing::shadowOpen(bits[at * 4 + 3]))
                    continue;
                ++stopped;
                EXPECT_GE(widths[at], static_cast<float>(over * tangent * 0.999)) << "pixel " << at;
                EXPECT_LE(widths[at], static_cast<float>(over / std::cos(lean) * tangent * 1.001)) << "pixel " << at;
            }
            EXPECT_GT(stopped, std::size_t{ 20 } * size) << "the sheet stopped too few rays to say";

            const Frame overhead = shadedAt(5.0f);
            expectShares(overhead, depth, { -20.0f, 0.0f, 20.0f });
        }

        /// The water *over* an eye dims what the water in front of it scatters.
        ///
        /// **The half that only a submerged camera can see.** `ColumnRun` charges the sun for the
        /// water between the surface and where the stretch begins. Charging the ambient for nothing
        /// there would bring the sea's own scattering in at full sky brightness however deep the eye
        /// is. From above that is right, because the stretch begins at the surface and there is no
        /// water over it. From below it is the whole column over the camera, missing.
        ///
        /// **The stretch is held at 200 units and the bed moves with the eye**, so the only thing
        /// that changes between the two legs is how much water stands over them. **And the bed sends
        /// back nothing**, which is what leaves the scattering alone to be measured: an eye ray's
        /// terminator is nought and the bounce it traces instead finds a black sky, so what reaches
        /// the pixel is what the column put there. That is
        ///
        ///   w (1 - exp(-2 o 200)) / 2 * exp(-o eye)
        ///
        /// Charge the ambient nothing and the last factor is gone, which is what this measures: 33
        /// and 22 at both depths alike, where a thousand units of water over the eye should have
        /// taken red to nothing and blue to three quarters.
        TEST_F(RtxVisibilityTest, theWaterOverAnEyeDimsWhatTheWaterInFrontOfItScatters)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float stretch = 200.0f;

            // No sun and a black sky, so the ambient is the only light and the answer is the two
            // exponentials. The bed is the tests' grey, an albedo of a half.
            const auto look = [&](float eye) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -0.05f, -eye), osg::Vec3f(0.0f, 0.0f, -eye - 10.0f), 60.0f, size, size, 10000.0f);
                camera.mAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);
                camera.mWaterAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);
                camera.mAmbientFromSky = 1.0f;
                camera.mWaterLevel = 0.0f;

                Frame frame;
                const SceneDesc scene = makeFlooded(identities, 4000.0f, eye + stretch);
                frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                return std::array<std::int32_t, 3>{ frame.byte(centre), frame.byte(centre + 1),
                    frame.byte(centre + 2) };
            };

            const auto scattered = [&](float eye, std::size_t channel) {
                const float o = Shaders::WATER_EXTINCTION[static_cast<std::int32_t>(channel)];

                return encodeSrgb(Shaders::WATER_SCATTER_SHIPPED[static_cast<std::int32_t>(channel)] * 0.5f
                    * (1.0f - std::exp(-2.0f * o * stretch)) * std::exp(-o * eye));
            };

            // Red and blue, which is the whole spread of what water does: red is gone by a thousand
            // units and blue keeps three quarters of itself, so neither a saturated channel nor an
            // untouched one can carry this alone.
            for (const float eye : { 10.0f, 1000.0f })
            {
                const std::array<std::int32_t, 3> seen = look(eye);
                EXPECT_NEAR(seen[0], scattered(eye, 0), 1) << "red, " << eye << " units under";
                EXPECT_NEAR(seen[2], scattered(eye, 2), 1) << "blue, " << eye << " units under";
            }
        }

        /// A ray that goes down from under the surface and finds nothing is water, not sky.
        ///
        /// **The plane has absolute sides.** Below it there is water, whether or not this renderer
        /// was handed a bed far enough out to stop the ray — and `mFar` is a setting a camera
        /// carries rather than a distance the sea has. Read as sky, everything past the edge of the
        /// loaded terrain arrived as the sky's own colour through `mFar` of water instead of through
        /// all of it, which drew the terrain's boundary across the sea as a row of dark panels
        /// standing along the horizon.
        ///
        /// **Open water with no bed under it and a white sky**, which puts the two answers as far
        /// apart as they go. No sun, so nothing is marched and the column is its closed form: at a
        /// hundred units down, along a ray whose downward share is `d.z`, that is
        ///
        ///   scatter * (1 - T^g) / g * ambient * exp(-o * 100),  g = 1 - d.z
        ///
        /// with `T` the transmittance over the whole column, which is nought in every channel — so
        /// the first factor settles at `1 / g`: a half straight down, the asymptote
        /// `deepWaterSettlesAtHalfWhatOneAttenuatedLegWouldGive` measures from over the surface, and
        /// more toward the frame's corners, where the ray runs nearer level and every point it
        /// scatters from stands nearer the light. Dimmed by the water above the eye and crossing no
        /// surface to lose its Fresnel share: 31, 61 and 69 of 255 at the centre. Against a far
        /// plane at two thousand units, blue keeps half of itself and the sky behind it reads 195,
        /// three quarters of the scale away.
        ///
        /// **And every pixel its own ray's closed form**, which is the half that was visible: what
        /// the column settles at depends on the ray's angle and not on the far plane, so nothing here
        /// can draw an edge across the water.
        TEST_F(RtxVisibilityTest, aRayThatFindsNothingUnderTheSurfaceIsWaterRatherThanSky)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr float eye = 100.0f;

            // A far plane short enough that blue would carry half the sky through it, so a test
            // passing this cannot be one the extinction happened to swallow.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -0.05f, -eye), osg::Vec3f(0.0f, 0.0f, -eye - 10.0f), 60.0f, size, size, 2000.0f);
            camera.mAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);
            camera.mWaterAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);
            camera.mSkyHorizon = osg::Vec3f(1.0f, 1.0f, 1.0f);
            camera.mSkyZenith = camera.mSkyHorizon;
            camera.mAmbientFromSky = 1.0f;
            camera.mWaterLevel = 0.0f;

            const Frame frame = shoot(makeOpenWater(identities, 4000.0f), {}, camera, size);
            EXPECT_EQ(frame.mHits, 0u) << "the sheet is overhead, so every ray leaves the scene";

            // Each pixel's ray, the eye looking all but straight down: across and down the image
            // plane at `tan 30°` of the frame's half width, so its downward share is
            // `1 / sqrt(1 + (x² + y²) tan² 30°)`.
            const float half = std::tan(osg::DegreesToRadians(30.0f));
            for (std::uint32_t y = 0; y < size; ++y)
                for (std::uint32_t x = 0; x < size; ++x)
                {
                    const float across = (2.0f * (static_cast<float>(x) + 0.5f) / size - 1.0f) * half;
                    const float down = (2.0f * (static_cast<float>(y) + 0.5f) / size - 1.0f) * half;
                    const float g = 1.0f + 1.0f / std::sqrt(1.0f + across * across + down * down);
                    const std::size_t at = (std::size_t{ y } * size + x) * 4;
                    for (std::size_t channel = 0; channel < 3; ++channel)
                    {
                        const float settled = Shaders::WATER_SCATTER_SHIPPED[static_cast<std::int32_t>(channel)] / g
                            * std::exp(-Shaders::WATER_EXTINCTION[static_cast<std::int32_t>(channel)] * eye);
                        ASSERT_NEAR(std::int32_t{ frame.byte(at + channel) }, encodeSrgb(settled), 1)
                            << "channel " << channel << " at " << x << ", " << y;
                    }
                }

            // **What lights the water is its own**, `mWaterAmbient` and not the path's ambient.
            camera.mWaterAmbient = osg::Vec3f();
            const Frame unlit = shoot(makeOpenWater(identities, 4000.0f), {}, camera, size);
            for (std::size_t at = 0; at < std::size_t{ size } * size * 4; at += 4)
                for (std::size_t channel = 0; channel < 3; ++channel)
                    ASSERT_EQ(std::int32_t{ unlit.byte(at + channel) }, 0) << "the water took the path's ambient";
        }

        /// A pixel of water with no water under it is the ground beside it, and how much water is
        /// under it is measured straight down.
        ///
        /// **Along the refraction is the wrong measure, and a grazing view of a shore is where it
        /// shows.** The refracted ray leaves the surface at forty degrees off the vertical and
        /// lands somewhere else entirely — at a shore, somewhere the bed is much further down — so a
        /// fade measured along it reads deep water at a pixel with none, never engages, and leaves
        /// the plane cutting the terrain along a hard line. Straight down is a view-independent
        /// answer.
        ///
        /// Two parallel projections of one shore, one straight down and one sixty degrees off it,
        /// with their rows laid over the same run of x. The bed is black under a white sky and
        /// there is no sun, so the only thing water changes about a pixel is the sky it reflects —
        /// a constant across a parallel view — and what a row measures is the fade itself. The bed
        /// falls one in ten, so the band's middle is 17.5 units of depth and x = 175 in both views.
        /// Measured along the refraction, the grazing view reads 1.44 times the depth and puts the
        /// middle 53 units nearer the line, which is four rows of this frame.
        TEST_F(RtxVisibilityTest, theWaterlineIsAsDeepAsTheWaterOverItAndNotAsFarAsARayThroughItGoes)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr float extent = 4000.0f;
            constexpr float slope = 0.1f;
            constexpr float centre = 200.0f;
            constexpr float span = 800.0f;
            constexpr float rowUnits = span / static_cast<float>(size);

            // A bed that rises through the water along +x, with the waterline at x = 0: the same
            // corner order as `sheetAt`, so it faces up.
            const std::array<osg::Vec3f, 4> bed{
                osg::Vec3f(-extent, -extent, extent * slope),
                osg::Vec3f(extent, -extent, -extent * slope),
                osg::Vec3f(extent, extent, -extent * slope),
                osg::Vec3f(-extent, extent, extent * slope),
            };

            Material black;
            black.mDiffuseColour = osg::Vec3f(0.0f, 0.0f, 0.0f);

            SceneDesc dry(identities);
            addQuad(dry, bed, dry.addMaterial(black));

            SceneDesc wet = makeOpenWater(identities, extent);
            addQuad(wet, bed, wet.addMaterial(black));

            // Straight down, with the image's up along +x so that a row is a run of x.
            const osg::Matrixf above = osg::Matrixf::lookAt(
                osg::Vec3f(centre, 0.0f, 500.0f), osg::Vec3f(centre, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f));

            // Sixty degrees off the vertical, along +x. A parallel ray `v` up the image lands on the
            // plane at `eye.x + eye.z tan(60) + 2v`, so half the span in image units covers the same
            // run of x as the view from above.
            const float tilt = osg::DegreesToRadians(60.0f);
            const osg::Vec3f forward(std::sin(tilt), 0.0f, -std::cos(tilt));
            const osg::Vec3f eye(centre - 500.0f * std::tan(tilt), 0.0f, 500.0f);
            const osg::Matrixf grazing = osg::Matrixf::lookAt(eye, eye + forward, osg::Vec3f(0.0f, 0.0f, 1.0f));

            // Where the fade first reaches half of its deep value, against the waterline it belongs
            // at. Two rows either side, which is twenty-five units of x and two and a half of depth.
            //
            // **The comparison is made here rather than by the caller**, so that a run which never
            // reaches half reports that and nothing else: a lambda returning a figure it could not
            // find has to answer with something, and whatever it answers fails the caller's
            // comparison a second time for a reason that is not the fault.
            const auto expectTheMiddleAtTheWaterline = [&](const osg::Matrixf& view, float worldHeight,
                                                           const char* which) {
                Shaders::VisibilityConstants camera = constantsFor(
                    makeOrthographicCameraFromView(view, span, worldHeight, size, size, 5.0f, 20000.0f).value(),
                    SceneOrigin());
                camera.mWaterLevel = 0.0f;
                camera.mSkyHorizon = osg::Vec3f(1.0f, 1.0f, 1.0f);
                camera.mSkyZenith = osg::Vec3f(1.0f, 1.0f, 1.0f);
                camera.mAmbientFromSky = 1.0f;

                const Frame withWater
                    = shoot(wet, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                const Frame without = shoot(dry, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });

                // How far each row is from the ground beside it, as the mean over its columns.
                std::vector<double> apart(size, 0.0);
                for (std::uint32_t row = 0; row < size; ++row)
                {
                    for (std::uint32_t column = 0; column < size; ++column)
                    {
                        const std::size_t i = (std::size_t{ row } * size + column) * 4;
                        apart[row] += std::abs(double{ withWater.at(i) } - double{ without.at(i) });
                    }
                    apart[row] /= static_cast<double>(size);
                }

                // Row zero is the top of the image, which is the far end of +x.
                const auto xAt = [&](std::uint32_t row) {
                    return centre
                        + (1.0f - 2.0f * (static_cast<float>(row) + 0.5f) / static_cast<float>(size)) * span * 0.5f;
                };

                // Deep water is the reference: fifty units and more of it, where the fade is one.
                double deep = 0.0;
                std::uint32_t deepRows = 0;
                for (std::uint32_t row = 0; row < size; ++row)
                    if (xAt(row) * slope >= 50.0f)
                    {
                        deep += apart[row];
                        ++deepRows;
                    }
                deep /= static_cast<double>(deepRows);
                EXPECT_GT(deep, 0.01) << which << ": deep water reflects a sky the black bed does not";

                // The dry side is the ground either way.
                for (std::uint32_t row = 0; row < size; ++row)
                {
                    if (xAt(row) < -rowUnits)
                    {
                        EXPECT_LT(apart[row], 0.01) << which << ": row " << row << " is dry";
                    }
                }

                // From the waterline toward deep water, where the difference first reaches half.
                for (std::uint32_t row = size; row-- > 0;)
                    if (xAt(row) > 0.0f && apart[row] >= 0.5 * deep)
                    {
                        EXPECT_NEAR(xAt(row), 175.0f, 2.0f * rowUnits) << which;
                        return;
                    }

                ADD_FAILURE() << which << ": the water never reached half of its depth";
            };

            expectTheMiddleAtTheWaterline(above, span, "from above");
            expectTheMiddleAtTheWaterline(grazing, span * 0.5f, "at sixty degrees");
        }

        /// **The shore is as deep as the water, measured from its surface.** A flat bed a few units
        /// under calm water, seen straight down under a lit sky: the pixel whose field follows the
        /// reflection shows the sky by twice the Fresnel share times the fade (`waterSharesOf`), and
        /// the sky it shows is the same over any depth, so its light against deep water's is the fade
        /// alone, and the fade is `smoothstep(0, 35, depth)`. The depth is under the surface the trace
        /// shows, which `WATER_TIE_BREAK` stands half a unit under the sea's plane: a bed five units
        /// under the plane is 4.5 under the water, `t = 4.5 / 35 = 0.128571`, `t² (3 - 2t) =
        /// 0.045341`, and one twenty under is 19.5, `0.585341`. The shore ray leaves a unit over the
        /// surface, and measured from there the same beds read 5.5 and 20.5 units down: 0.066321
        /// and 0.627312. Fifty units down is past the fade, which is one there.
        TEST_F(RtxVisibilityTest, theShoreIsAsDeepAsTheWaterMeasuredFromItsSurface)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr float extent = 4000.0f;

            const osg::Matrixf above = osg::Matrixf::lookAt(
                osg::Vec3f(0.0f, 0.0f, 500.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f));
            Shaders::VisibilityConstants camera = constantsFor(
                makeOrthographicCameraFromView(above, 100.0f, 100.0f, size, size, 5.0f, 20000.0f).value(),
                SceneOrigin());
            camera.mWaterLevel = 0.0f;
            camera.mSkyHorizon = osg::Vec3f(1.0f, 1.0f, 1.0f);
            camera.mSkyZenith = osg::Vec3f(1.0f, 1.0f, 1.0f);

            // The pixel beside the centre whose field follows the reflection in the camera's frame.
            const std::uint32_t swap = Shaders::fieldSwapOf(camera.mFrame);
            const std::uint32_t across = size / 2 + Shaders::fieldOf(Shaders::uvec2(size / 2, size / 2), swap);
            ASSERT_EQ(Shaders::fieldOf(Shaders::uvec2(across, size / 2), swap), 0u);

            const auto mirrorOver = [&](float depth) {
                SceneDesc scene = makeOpenWater(identities, extent);
                addQuad(scene,
                    std::array{ osg::Vec3f(-extent, -extent, -depth), osg::Vec3f(extent, -extent, -depth),
                        osg::Vec3f(extent, extent, -depth), osg::Vec3f(-extent, extent, -depth) },
                    scene.addMaterial(Material{}));
                shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                std::vector<float> direct;
                mProbe.readChannel(Channel::Direct, direct);
                const std::size_t values = direct.size() / (std::size_t{ size } * size);
                return direct[(std::size_t{ size / 2 } * size + across) * values];
            };
            const float deep = mirrorOver(50.0f);
            const auto fadeAt = [&](float depth) { return mirrorOver(depth) / deep; };

            ASSERT_GT(deep, 0.0f) << "deep water reflects no sky";
            ASSERT_EQ(Shaders::WATER_TIE_BREAK, 0.5f) << "the derivation above stands the surface half a unit down";
            EXPECT_NEAR(fadeAt(5.0f), 0.045341f, 2e-4f) << "five units under the plane";
            EXPECT_NEAR(fadeAt(20.0f), 0.585341f, 2e-4f) << "twenty units under the plane";
        }

        /// **A split pixel blends its light whole with its neighbours', and its lift behind the
        /// layers alone**, so neither is left in the checkerboard.
        ///
        /// Calm water over a black bed, under a black sky with no sun and no ambient, seen straight
        /// down through a glowing pane over the left half of the frame, which faces the eye and so
        /// is culled for the reflection rising under it: neither path brings back any light, and
        /// the picture is the pane's own. The layers' light is blended with the water's, until a
        /// measurement says it pays to keep them apart, so the pane's last column reads seven
        /// eighths of its middle, a neighbour of its four being past it, and the first column past
        /// it an eighth. Night-Eye's lift is light like the rest and blends with it, its channel each pixel's
        /// own path's: the last column's is the middle's, and the first past it holds none.
        ///
        /// **Over a lit bed, the lift of each field's surface is its one path's**: nothing for the
        /// reflection, which finds the black sky, and the bed's lift by twice its share for the
        /// refraction, `2 (1 - F0) T`: in blue, whose 49.5 units of water under the surface `WATER_TIE_BREAK`
        /// stands keep `exp(-0.0003429 * 49.5)` = 0.98317 of it, `2 * 0.97963 * 0.98317` = 1.92628 of the bed's
        /// lift. Blended, both fields' frames read half that, the same number.
        TEST_F(RtxVisibilityTest, aSplitPixelBlendsItsLightWholeWithItsLift)
        {
            constexpr std::uint32_t size = 16;
            constexpr float extent = 4000.0f;
            constexpr float depth = 50.0f;

            const osg::Matrixf above = osg::Matrixf::lookAt(
                osg::Vec3f(0.0f, 0.0f, 500.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f));
            Shaders::VisibilityConstants camera = constantsFor(
                makeOrthographicCameraFromView(above, 100.0f, 100.0f, size, size, 5.0f, 20000.0f).value(),
                SceneOrigin());
            camera.mWaterLevel = 0.0f;
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mAmbient = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();
            const Shot calm{ .mSea = SeaState{ .mSignificantHeight = 0.0f },
                .mNightEye = osg::Vec3f(0.2f, 0.2f, 0.2f) };
            const std::size_t row = std::size_t{ size / 2 } * size;

            {
                SceneIdentities identities;
                SceneDesc scene = makeOpenWater(identities, extent);
                addQuad(scene, sheetAt(extent, -depth),
                    scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.0f, 0.0f, 0.0f) }));
                // x under nought, which is the frame's first eight columns.
                addQuad(scene,
                    std::array{ osg::Vec3f(-extent, -extent, 10.0f), osg::Vec3f(0.0f, -extent, 10.0f),
                        osg::Vec3f(0.0f, extent, 10.0f), osg::Vec3f(-extent, extent, 10.0f) },
                    scene.addMaterial(Material{
                        .mEmissiveColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                        .mOpacity = 0.5f,
                        .mAlphaMode = AlphaMode::Blend,
                    }));
                const Frame frame = shoot(scene, {}, camera, size, calm);
                const auto red = [&](std::size_t column) { return frame.at((row + column) * 4); };

                ASSERT_GT(red(3), 0.01f) << "the pane is not in the frame";
                EXPECT_FLOAT_EQ(red(7), 0.875f * red(3)) << "the pane's last column, a neighbour of whose is past it";
                EXPECT_FLOAT_EQ(red(8), 0.125f * red(3)) << "the first column past the pane";

                // **Without the interleave each split pixel stands on its own path**
                // (`SamplingSwitches::mWaterInterleave`): the pane's last column reads the pane whole and
                // the first past it nothing, the light of no neighbour in either.
                Shot alone = calm;
                alone.mWaterInterleave = false;
                const Frame apart = shoot(scene, {}, camera, size, alone);
                const auto apartRed = [&](std::size_t column) { return apart.at((row + column) * 4); };
                EXPECT_FLOAT_EQ(apartRed(3), red(3)) << "the pane's middle, whose neighbours are the pane";
                EXPECT_FLOAT_EQ(apartRed(7), red(3)) << "the pane's last column on its own";
                EXPECT_EQ(apartRed(8), 0.0f) << "the first column past the pane on its own";

                std::vector<float> paneLift;
                mProbe.readChannel(Channel::Lift, paneLift);
                const std::size_t values = paneLift.size() / (std::size_t{ size } * size);
                ASSERT_GT(paneLift[(row + 3) * values], 0.0f) << "the pane has no lift";
                EXPECT_EQ(paneLift[(row + 7) * values], paneLift[(row + 3) * values])
                    << "the pane's last column's lift";
                EXPECT_EQ(paneLift[(row + 8) * values], 0.0f) << "the first column past the pane holds no lift";
            }

            // **Where the cascade composes the frame, the blend is a pass of its own behind it**
            // (`splitblend.comp`), over the water's tiles: the frame with the interleave against the frame without
            // it, whose every pixel stands on its own path. A split pixel is half its own light and half the mean
            // of its neighbours across that split, read back as the halves the composing level kept, so within a
            // half's step or two; a pixel of the glowing land over the frame's last four columns splits nothing
            // and is the same to the bit, and the water beside it blends with its three neighbours over water.
            {
                constexpr std::uint32_t land = 12;
                SceneIdentities identities;
                SceneDesc scene = makeOpenWater(identities, extent);
                addQuad(scene, sheetAt(extent, -depth),
                    scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.0f, 0.0f, 0.0f) }));
                addQuad(scene,
                    std::array{ osg::Vec3f(-extent, -extent, 10.0f), osg::Vec3f(0.0f, -extent, 10.0f),
                        osg::Vec3f(0.0f, extent, 10.0f), osg::Vec3f(-extent, extent, 10.0f) },
                    scene.addMaterial(Material{
                        .mEmissiveColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                        .mOpacity = 0.5f,
                        .mAlphaMode = AlphaMode::Blend,
                    }));
                // x from 25, which is the frame's last four columns of 6.25 units each. White under its glow, which a
                // glow is shown through.
                addQuad(scene,
                    std::array{ osg::Vec3f(25.0f, -extent, 20.0f), osg::Vec3f(extent, -extent, 20.0f),
                        osg::Vec3f(extent, extent, 20.0f), osg::Vec3f(25.0f, extent, 20.0f) },
                    scene.addMaterial(Material{ .mEmissiveColour = osg::Vec3f(0.5f, 0.5f, 0.5f) }));

                Shot filtered = calm;
                filtered.mFilter = true;
                const Frame blended = shoot(scene, {}, camera, size, filtered);
                filtered.mWaterInterleave = false;
                const Frame apart = shoot(scene, {}, camera, size, filtered);
                const auto at = [&](const Frame& frame, std::uint32_t x, std::uint32_t y) {
                    return frame.at((std::size_t{ y } * size + x) * 4);
                };

                ASSERT_GT(at(apart, 3, 8), 0.01f) << "the pane is not in the frame";
                ASSERT_GT(at(apart, land, 8), 0.01f) << "the land is not in the frame";
                ASSERT_EQ(at(apart, land - 1, 8), 0.0f) << "the water beside the land holds light of its own";
                ASSERT_EQ(at(apart, 8, 8), 0.0f) << "the water past the pane holds light of its own";
                EXPECT_GT(at(blended, 8, 8), 0.01f) << "the first column past the pane took nothing of the pane's";

                for (std::uint32_t y = 0; y < size; ++y)
                    for (std::uint32_t x = 0; x < size; ++x)
                    {
                        SCOPED_TRACE("pixel " + std::to_string(x) + ", " + std::to_string(y));
                        if (x >= land)
                        {
                            EXPECT_EQ(at(blended, x, y), at(apart, x, y)) << "a pixel that splits nothing moved";
                            continue;
                        }

                        float others = 0.0f;
                        float taken = 0.0f;
                        if (x > 0)
                        {
                            others += at(apart, x - 1, y);
                            taken += 1.0f;
                        }
                        if (x + 1 < land)
                        {
                            others += at(apart, x + 1, y);
                            taken += 1.0f;
                        }
                        if (y > 0)
                        {
                            others += at(apart, x, y - 1);
                            taken += 1.0f;
                        }
                        if (y + 1 < size)
                        {
                            others += at(apart, x, y + 1);
                            taken += 1.0f;
                        }
                        const float expected = 0.5f * at(apart, x, y) + 0.5f * others / taken;
                        EXPECT_NEAR(at(blended, x, y), expected, expected * 0x1p-9f)
                            << "a split pixel is not half its neighbours across";
                    }
            }

            SceneIdentities identities;
            const Frame flooded = shoot(makeFlooded(identities, extent, depth), {}, camera, size, calm);
            std::vector<float> lift;
            mProbe.readChannel(Channel::Lift, lift);
            std::vector<float> ambient;
            mProbe.readChannel(Channel::AmbientAlbedo, ambient);
            const std::size_t liftValues = lift.size() / (std::size_t{ size } * size);
            const std::size_t ambientValues = ambient.size() / (std::size_t{ size } * size);

            // The centre and the pixel beside it, one in each field; the bed's albedo where its
            // field is the refraction's.
            const std::uint32_t swap = Shaders::fieldSwapOf(camera.mFrame);
            const std::size_t centre = row + size / 2;
            const std::size_t bed
                = Shaders::fieldOf(Shaders::uvec2(size / 2, size / 2), swap) == 1u ? centre : centre + 1;
            const std::size_t mirror = bed == centre ? centre + 1 : centre;
            const float bedLift = ambient[bed * ambientValues + 2] * 0.2f * shownWhite();
            ASSERT_GT(bedLift, 0.0f) << "the bed has no lift to blend";

            const float refracted = bedLift * 2.0f * (1.0f - Shaders::WATER_F0)
                * std::exp(-Shaders::WATER_EXTINCTION[2] * (depth - 0.5f));
            EXPECT_NEAR(lift[bed * liftValues + 2], refracted, 0.01f * refracted)
                << "twice the refraction's share of the bed's lift";
            EXPECT_EQ(lift[mirror * liftValues + 2], 0.0f) << "the reflection's, which finds the black sky";
            EXPECT_FLOAT_EQ(flooded.at(centre * 4 + 2), flooded.at((centre + 1) * 4 + 2)) << "the two fields' frames";
            EXPECT_NEAR(flooded.at(centre * 4 + 2), 0.5f * refracted, 0.01f * refracted)
                << "half of twice the refraction's share";
        }

        /// The water between an eye and the surface over it is water like any other.
        ///
        /// **The half the invariant above cannot see.** Both of its cameras look *down*, so the hit
        /// is the bed and the column is charged whichever side the eye is on. Aim up from below and
        /// the hit is the surface itself. Each of the surface's own rays pays for its own stretch,
        /// and the stretch from the eye up to the surface is a different one: left uncharged, a
        /// surface seen from a hundred units down reads exactly as bright as one seen from ten.
        ///
        /// **No sun and no ambient, so nothing scatters into the ray and the answer is the exponent
        /// alone.** The bed is then unlit and what reflects off the underside of the surface is
        /// black, which leaves the sky through Snell's window as the whole of what the surface
        /// sends down. Looking straight up, that is
        ///
        ///   surface = 0.5 sky * (1 - 0.02 Fresnel)  = 0.49
        ///   at 100  = 0.49 * exp(-0.003743 * 100)   = 0.337,  or 157 of 255
        ///   at 300  = 0.49 * exp(-0.003743 * 300)   = 0.159,  or 111
        ///
        /// Red, because water takes it out four times faster than green. Charge the eye's own
        /// stretch nothing and both read 157 — a fifth of the scale apart, so this cannot be passed
        /// by widening a tolerance.
        ///
        /// **And leaning, the underside's Fresnel is the angle in the air's.** Forty-five degrees
        /// off the vertical from a hundred down, the light leaves at `asin(1.333 sin 45)` = 70.5
        /// degrees, whose cosine is 0.334, so Schlick reflects `0.0204 + 0.9796 * 0.666^5` = 0.149
        /// of the sky back down, over a path of 141.4:
        ///
        ///   surface = 0.5 sky * (1 - 0.149)          = 0.426
        ///   at 100  = 0.426 * exp(-0.003743 * 141.4) = 0.251,  or 137
        ///
        /// Taken at the incident 45 degrees instead it reflects 0.022 and reads 146, and the same
        /// rule reaches 0.024 at the critical angle and then all of it past it.
        TEST_F(RtxVisibilityTest, theWaterBetweenAnEyeAndTheSurfaceOverItIsChargedForToo)
        {
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            SceneIdentities identities;
            const SceneDesc scene = makeFlooded(identities, 4000.0f, 2000.0f);

            const auto lookUp = [&](float from, float lean) {
                // A fifth of a degree off the vertical, which `makeCamera` insists on and which
                // leaves the ray well inside Snell's window, or `lean` along the eye's ten units up.
                Shaders::VisibilityConstants camera = Testing::makeCamera(osg::Vec3f(0.0f, -0.05f, from),
                    osg::Vec3f(0.0f, lean - 0.05f, from + 10.0f), 60.0f, size, size, 10000.0f);

                camera.mWaterLevel = 0.0f;
                camera.mSkyHorizon = osg::Vec3f(0.5f, 0.0f, 0.0f);
                camera.mSkyZenith = camera.mSkyHorizon;
                camera.mAmbientFromSky = 1.0f;

                const Frame frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
                return static_cast<std::int32_t>(frame.byte(centre));
            };

            EXPECT_NEAR(lookUp(-100.0f, 0.05f), 157, 2) << "a hundred units of water over the eye";
            EXPECT_NEAR(lookUp(-300.0f, 0.05f), 111, 2) << "and three hundred take three times as much red";
            EXPECT_NEAR(lookUp(-100.0f, 10.0f), 137, 2) << "and at forty-five degrees the underside reflects";
        }

        /// The water scatters the sun forward far harder than back, and the ratio is the whole test.
        ///
        /// **Water is not fog.** Petzold's coastal particles have a mean cosine of 0.92 against the
        /// fog's droplets, so an underwater haze is a beam around the sun rather than an even
        /// milkiness, so facing the sun under it must differ from facing away.
        ///
        /// **Two horizontal rays out of the same eye, and everything but the phase cancels.** Both
        /// run until the water runs out and both come back with a black sky, so the frame is the
        /// medium alone; both are level, so the geometry term `1 - k d.z` is one for each; and both
        /// leave the same depth, so the sun's own way down is the same. What is left is
        ///
        ///   forward   HG(0.92,  0.705) = 0.030040
        ///   backward  HG(0.92, -0.705) = 0.002194
        ///
        /// a ratio of 13.7. The cosines are the refraction of a sun 70 degrees off the vertical,
        /// which Snell bends to 45 — the widest a sun ever reaches under water, and why the beam is
        /// there at all rather than only for a sun overhead.
        TEST_F(RtxVisibilityTest, theWaterScattersTheSunForwardFarHarderThanBack)
        {
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            SceneIdentities identities;
            const SceneDesc scene = makeFlooded(identities, 4000.0f, 2000.0f);

            const auto along = [&](float sign) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(osg::Vec3f(0.0f, 0.0f, -1000.0f),
                    osg::Vec3f(0.0f, sign * 1000.0f, -1000.0f), 60.0f, size, size, 100000.0f);

                camera.mWaterLevel = 0.0f;
                camera.mSun.mDirection = sunStandingAt(osg::DegreesToRadians(70.0f));
                camera.mSun.mLimb = std::sin(Shaders::SUN_SHADOW_RADIUS);

                // A hundred times the sun the other water tests use. What the water scatters
                // sideways out of a beam is a fraction of a per cent of it, and at the usual
                // brightness both frames land in the first ten values of a byte — where the
                // quantisation is the measurement rather than the phase function.
                constexpr float blazing = 100.0f * sSunOverWater;
                camera.mSun.mIrradiance = osg::Vec3f(blazing, blazing, blazing);

                const Frame frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });

                return double{ frame.at(centre + 1) };
            };

            // **The centre pixel and not the frame's mean.** A lobe this narrow is most of its own
            // integral within a few degrees, so a mean over sixty of them measures the field of view
            // rather than the phase function. Green, which is what the water scatters most of.
            const double forward = along(-1.0f);
            const double backward = along(1.0f);

            EXPECT_GT(forward, 0.0) << "the water is lit by the sun at all";
            EXPECT_NEAR(forward / backward, 13.7, 1.5) << forward << " toward the sun, " << backward << " away";
        }

        /// **A moon lights the water in front of the eye, as it lights a bed under it.** Masser
        /// overhead and no sun, an eye a thousand units down looking level into open water: every
        /// point of the ray stands under the same thousand units, so the column is the moon's closed
        /// form with `g = 1`,
        ///
        ///   scatter * E * (1 - F0) * HG(0.92, 0) * exp(-o * 1000) * (1 - exp(-o * L))
        ///
        /// with `1 - F0` what the surface lets in of a light overhead, which goes on unbent, and
        /// `HG(0.92, 0) = 0.1536 / (4 pi * 1.8464^1.5) = 0.0048718`: the moon's light runs straight
        /// down and the ray level, a right angle. `L` is the far plane, so the last factor is one in
        /// every channel. The same frame with the moon dark is black, so all of this is the moon's.
        TEST_F(RtxVisibilityTest, aMoonLightsTheWaterInFrontOfTheEye)
        {
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float eye = 1000.0f;
            const osg::Vec3f moonlight(1000.0f, 1000.0f, 1000.0f);

            const auto look = [&](const osg::Vec3f& irradiance) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, 0.0f, -eye), osg::Vec3f(0.0f, 1000.0f, -eye), 60.0f, size, size, 100000.0f);
                camera.mWaterLevel = 0.0f;
                camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(0.0f, 0.0f, 0.0f));

                Shaders::MoonDisc masser{};
                masser.mSource = Shaders::skySource(osg::Vec3f(0.0f, 0.0f, 1.0f), irradiance, 0.02f);
                masser.mRight = osg::Vec3f(1.0f, 0.0f, 0.0f);
                masser.mUp = osg::Vec3f(0.0f, 1.0f, 0.0f);
                masser.mColour = osg::Vec3f(1.0f, 1.0f, 1.0f);
                masser.mAlpha = 1.0f;
                masser.mFace = Shaders::NO_TEXTURE;
                camera.mMoons[0] = masser;
                camera.mMoons[1] = Shaders::MoonDisc{};

                SceneIdentities identities;
                return shoot(makeOpenWater(identities, 4000.0f), {}, camera, size,
                    { .mSea = SeaState{ .mSignificantHeight = 0.0f } });
            };

            const Frame lit = look(moonlight);
            const Frame dark = look(osg::Vec3f(0.0f, 0.0f, 0.0f));

            const double phase = (1.0 - 0.92 * 0.92) / (4.0 * osg::PI * std::pow(1.0 + 0.92 * 0.92, 1.5));
            ASSERT_NEAR(phase, 0.0048718, 1e-7);
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const double o = Shaders::WATER_EXTINCTION[static_cast<std::int32_t>(channel)];
                const double expected = double{ Shaders::WATER_SCATTER_SHIPPED[static_cast<std::int32_t>(channel)] }
                    * double{ moonlight[static_cast<std::int32_t>(channel)] } * (1.0 - double{ Shaders::WATER_F0 })
                    * phase * std::exp(-o * double{ eye });
                EXPECT_NEAR(double{ lit.at(centre + channel) }, expected, expected * 1e-3) << "channel " << channel;
                EXPECT_EQ(dark.at(centre + channel), 0.0f) << "channel " << channel;
            }
        }

        /// A shaft's shadow is the share of the water's cone an edge hides: every point it scatters from
        /// leaves the surface where the line drawn across that cone comes up (`skyPassageOverAsk`).
        ///
        /// **Every point of the middle column has crossed more water than opens the cone to its widest**,
        /// `WATER_SHADOW_RADIUS`, a thousand units down and more. The sun travels along y, and so does the
        /// column's every ray, so the cone stands about x = 0 for each of them, and the lines drawn across
        /// it come up spread evenly either side of x = 0 by hundreds of units. A lid a hundred units over the
        /// water with its edge along y at `x = −5.105` (half the sun's own three-degree disc where the old
        /// bent line met it) then leaves half the shaft, and a part in a few hundred more.
        ///
        /// **So the shaft keeps `0.5`, where from the bent line's one point it kept `0.8045`**, the share of
        /// the sun's disc the edge leaves. What the light is, the caustic and the phase are the same in both
        /// frames and cancel in the ratio. The lid reaches three hundred thousand units, because a ray under
        /// the water that finds nothing is water to the far plane, and a march that ran on past the lid's end
        /// was lit there by a sun the lid no longer hid.
        ///
        /// **What the tolerance holds.** A pixel's four steps are weighed by how much light each
        /// sends, and on a ray that runs level one of them carries nearly all of it, so a frame is
        /// one draw at worst: `√(0.5 · 0.5 / 128) = 0.044` a pixel over a hundred and twenty-eight
        /// frames, and `0.0077` over the 33.
        TEST_F(RtxSettlingTest, aShaftsShadowIsTheShareOfTheWatersConeAnEdgeHides)
        {
            constexpr std::uint32_t size = 33;
            constexpr std::uint32_t column = size / 2;
            constexpr float over = 100.0f;
            const float away = over / std::cos(osg::DegreesToRadians(70.0f));
            const float radius = away * std::tan(Shaders::SUN_SHADOW_RADIUS);
            const float edge = -0.5f * radius;

            SceneIdentities identities;
            SceneDesc lidded = makeOpenWater(identities, 4000.0f);
            constexpr float wide = 300000.0f;
            const std::array<osg::Vec3f, 4> lid{ osg::Vec3f(-wide, -wide, over), osg::Vec3f(edge, -wide, over),
                osg::Vec3f(edge, wide, over), osg::Vec3f(-wide, wide, over) };
            addQuad(lidded, lid);

            const auto shafts = [&](const SceneDesc& scene, std::uint32_t frames) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(osg::Vec3f(0.0f, 0.0f, -1000.0f),
                    osg::Vec3f(0.0f, -1000.0f, -1000.0f), 60.0f, size, size, 100000.0f);
                camera.mWaterLevel = 0.0f;
                camera.mSun.mDirection = sunStandingAt(osg::DegreesToRadians(70.0f));
                camera.mSun.mLimb = std::sin(Shaders::SUN_SHADOW_RADIUS);
                constexpr float blazing = 100.0f * sSunOverWater;
                camera.mSun.mIrradiance = osg::Vec3f(blazing, blazing, blazing);

                const Frame frame = shoot(
                    scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f }, .mFrames = frames });

                std::vector<double> green;
                green.reserve(size);
                for (std::uint32_t row = 0; row < size; ++row)
                    green.push_back(double{ frame.at((std::size_t{ row } * size + column) * 4 + 1) });
                return green;
            };

            const std::vector<double> open = shafts(makeOpenWater(identities, 4000.0f), 128);
            const std::vector<double> shaded = shafts(lidded, 128);

            double kept = 0.0;
            for (std::uint32_t row = 0; row < size; ++row)
            {
                ASSERT_GT(open[row], 0.0) << "a shaft to shadow, row " << row;
                kept += shaded[row] / open[row];
            }
            EXPECT_NEAR(kept / double{ size }, 0.5, 0.02) << "the share of the water's cone the edge leaves";

            // **And a strip wholly under the water shadows the water under it**, as it shadows a
            // bed: each scattering point of the middle column asks up its own bent line, which the
            // sun keeps at x = 0, across the water's cone, which every point here has crossed enough
            // water to open to its widest, `WATER_SHADOW_RADIUS`. A strip a hundred units down and
            // five thousand either side of x = 0 covers that whole cone from every one of them: the
            // bent line leans 14.9 degrees, so the cone's edge leans 34.9, `2717` units across at the
            // 3900 up from the bed, and at a cone of thirty, 44.9 and `3882`. Asked from where the light met the
            // surface instead, the strip is under that point and hides nothing. Only the rows below the horizon, whose
            // own rays run level or down and never meet the strip; what they keep is the sky's share alone. Eight
            // frames, because a strip that hides the whole cone leaves no noise to average: the share comes out nought
            // over eight as over 128, where the fault hides nothing.
            ASSERT_LE(Shaders::WATER_SHADOW_RADIUS, 0.5236f) << "a cone wider than thirty degrees, past the strip";
            SceneDesc sunken = makeOpenWater(identities, 4000.0f);
            constexpr float strip = 5000.0f;
            const std::array<osg::Vec3f, 4> under{ osg::Vec3f(-strip, -wide, -over), osg::Vec3f(strip, -wide, -over),
                osg::Vec3f(strip, wide, -over), osg::Vec3f(-strip, wide, -over) };
            addQuad(sunken, under);

            const std::vector<double> sunk = shafts(sunken, 8);
            for (std::uint32_t row = column + 1; row < size; ++row)
                EXPECT_LT(sunk[row] / open[row], 0.1)
                    << "the water under a sunken strip lit by a full shaft, row " << row;
        }

        /// The sky loses the column of water over a bed just as the sun does.
        ///
        /// **The half a bounce could quietly skip.** A bounce that escapes to the sky is the sky
        /// arriving at the point it left, so it crosses the same depth the sun crosses and has to
        /// lose the same fraction to it. Returning the sky whole lights a submerged floor as though
        /// the water above it were not there — the fault `aColumnOfWaterAgreesFromAboveAndFromBelow`
        /// guards against, in the one term that test cannot see: a bounce shades the same bed
        /// identically from either side of the surface, so the two views agree while both are wrong.
        ///
        /// **From under the water, so that no surface splits the pixel.** A bed seen down through the
        /// surface is the surface of the field that refracts, and the composite blends it with the
        /// reflection the other field shows. Put the eye below and the bed is what the camera ray
        /// found at every pixel, and its hemisphere is the whole of the picture.
        ///
        /// **A sky of one radiance, which makes that hemisphere exact rather than noisy.** Every
        /// direction returns the same number, so the single sample carries no variance and what
        /// follows is an equality rather than an average.
        ///
        /// Red, off a bed two hundred units down, seen from a hundred and ninety units above it:
        ///
        ///   down  = exp(-0.004572 * 200)         = 0.400757   the sky's own way in
        ///   bed   = 0.5 albedo * 0.6 sky * down  = 0.120227   what leaves it
        ///   out   = exp(-0.004572 * 190)         = 0.419505   and the way back to the eye
        ///   pixel = bed * out                    = 0.050436,  or 63 of 255
        ///
        /// No Fresnel and no surface: the ray never crosses one. Green and blue absorb far less and
        /// land at 131 and 121. Drop the column and red reads 99 — half the scale away, so this
        /// cannot be passed by widening a tolerance.
        TEST_F(RtxVisibilityTest, aBounceIntoTheSkyLosesTheWaterOverTheBedItLeft)
        {
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float depth = 200.0f;
            constexpr float above = 190.0f;
            constexpr float sky = 0.6f;

            SceneIdentities identities;
            const SceneDesc scene = makeFlooded(identities, 4000.0f, depth);

            // Straight down but for the third of a degree `makeCamera` insists on — it refuses a
            // view along the world's up axis, where roll has no answer — so the way out is the
            // vertical column to a part in seventy thousand and the bed is met square on.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, above - depth), osg::Vec3f(0.0f, 0.0f, -depth), 60.0f, size, size, 10000.0f);
            camera.mSkyHorizon = osg::Vec3f(sky, sky, sky);
            camera.mSkyZenith = camera.mSkyHorizon;
            camera.mAmbientFromSky = 1.0f;
            camera.mWaterLevel = 0.0f;

            // Flat, so the surface the bounce passes through neither bends it nor gathers it.
            const Frame frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });

            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const float down = std::exp(-Shaders::WATER_EXTINCTION[static_cast<std::int32_t>(channel)] * depth);
                const float out = std::exp(-Shaders::WATER_EXTINCTION[static_cast<std::int32_t>(channel)] * above);

                EXPECT_NEAR(frame.byte(centre + channel), std::int32_t{ encodeSrgb(0.5f * sky * down * out) }, 1)
                    << "channel " << channel;
            }
        }

        /// **A wall the water reflects, open to the sky, is one value in one frame.** `sGrazedWall`
        /// under `grazingTheWater`'s eye, lit by the ambient alone, with nothing over it and nothing
        /// under the water: the mirror's field finds the wall as the pixel's surface, and every ray of
        /// its fill reaches the sky. A fill that skipped rays at `AMBIENT_EXTERIOR_RATE` would answer
        /// nought or twice, and the reflection would be a speckle of the two.
        TEST_F(RtxVisibilityTest, aWallTheWaterReflectsOpenToTheSkyIsOneValueInOneFrame)
        {
            constexpr std::uint32_t size = 32;

            Shaders::VisibilityConstants camera = grazingTheWater(size);
            camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f());
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);
            camera.mWaterAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);
            camera.mAmbientFromSky = 1.0f;

            SceneIdentities identities;
            SceneDesc scene = makeOpenWater(identities, 4000.0f);
            addQuad(scene, sGrazedWall);

            const Frame frame = shoot(scene, {}, camera, size, { .mSea = SeaState{ .mSignificantHeight = 0.0f } });

            float lowest = frame.at(1);
            float highest = lowest;
            for (std::size_t value = 1; value < frame.mRadiance.size(); value += 4)
            {
                lowest = std::min(lowest, frame.at(value));
                highest = std::max(highest, frame.at(value));
            }
            ASSERT_GT(lowest, 0.0f) << "the water shows the wall nowhere";
            EXPECT_NEAR(highest, lowest, lowest * 1e-4f) << "the wall's reflection is speckled";
        }

        /// **What the water shows is marked for the upscaler by how far its image moves apart from the
        /// surface.** A flat sea under an eye 100 units over it, looking 10° down: the middle pixel's
        /// ray, the eye's own axis at 65 pixels, meets the water `100 / sin 10°` = 575.88 away and
        /// reflects a lamp-lit wall 2000 units ahead, whose image stands `2000 / cos 10°` = 2030.85
        /// along it. Nothing lights the water's column and no bed stands under it, so the reflection
        /// is the whole of the water's light.
        ///
        /// Standing still the two move alike, and the mask is nought. A step of four units along X
        /// moves the surface `32.5 / tan 30° · 4 / 575.88` = 0.3910 pixels and the image 0.1109: 0.2801
        /// apart, which `motionsApart` makes `0.2801 / 0.5` = 0.560.
        TEST_F(RtxVisibilityTest, whatTheWaterShowsIsMarkedForTheUpscalerByHowFarItsImageMovesApart)
        {
            constexpr std::uint32_t size = 65;
            constexpr std::size_t centre = centreOf(size);
            const float down = osg::DegreesToRadians(10.0f);
            const osg::Vec3f along(0.0f, std::cos(down), -std::sin(down));

            SceneIdentities identities;
            SceneDesc scene = makeOpenWater(identities, 4000.0f);
            addQuad(scene, uprightQuadAt(2000.0f, 2000.0f, osg::Vec2f(0.0f, 500.0f)));
            scene.addLight(Light{ .mPosition = osg::Vec3f(0.0f, 1800.0f, 250.0f),
                .mIntensity = osg::Vec3f(40000.0f, 40000.0f, 40000.0f),
                .mReach = 1000.0f });

            const auto eyeAt = [&](float x) {
                const osg::Vec3f eye(x, 0.0f, 100.0f);
                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(eye, eye + along, 60.0f, size, size, 100000.0f);
                camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f());
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                camera.mWaterLevel = 0.0f;
                return camera;
            };

            const SeaState flat{ .mSignificantHeight = 0.0f };
            std::vector<float> masks;
            std::vector<float> motion;

            // Jittered, as every frame an upscaler takes is: the jitter is no motion, and must mark
            // nothing.
            shoot(scene, {}, eyeAt(0.0f), size, { .mSea = flat, .mFrames = 8, .mAverage = false, .mJitter = true });
            mProbe.readChannel(Channel::UpscaleMasks, masks);
            EXPECT_EQ(*std::max_element(masks.begin(), masks.end()), 0.0f)
                << "an eye standing still moves nothing apart";

            const Frame stepped
                = shoot(scene, {}, eyeAt(4.0f), size, { .mSea = flat, .mJitter = true, .mSetScene = false });
            ASSERT_GT(stepped.at(centre * 4 + 1), 0.0f) << "a water that shows nothing proves nothing";
            mProbe.readChannel(Channel::UpscaleMasks, masks);
            mProbe.readChannel(Channel::Motion, motion);
            EXPECT_NEAR(motion[centre * 4], 0.3910f, 0.01f) << "the surface's own step";
            EXPECT_NEAR(masks[centre * 2 + 1], 0.560f, 0.02f) << "the reflection's image, apart from it";
            EXPECT_EQ(masks[centre * 2], 0.0f) << "no pane stands anywhere";
        }
    }
}
