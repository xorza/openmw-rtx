#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <apps/components_tests/rtx/support/displaycurve.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/lobeintegrals.hpp>
#include <apps/components_tests/rtx/support/shadowalpha.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/frame/specularalbedo.hpp>
#include <components/rtx/frame/surfaceview.hpp>
#include <components/rtx/image/chainbuild.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/mirror/reading/lightbuilder.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/scene/foldedshape.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/shaders/brdf.h>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/shaders/visibility.h>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// How far the vertex normals of `leaningFloor` lean off their own triangle: seventy degrees, which is
        /// what the content is like (four hits in a hundred of a Morrowind frame carry a shading normal more
        /// than sixty degrees off their triangle), inside the range the renderer meets and not a corner built
        /// to fail.
        constexpr float sLeaningNormal = 70.0f * std::numbers::pi_v<float> / 180.0f;

        /// A level quad at the origin whose vertex normals all lean `sLeaningNormal` off it — as the
        /// fold left it, or as a sheet the content doubled for its back.
        SceneDesc leaningFloor(SceneIdentities& identities, FoldedShape shape = {})
        {
            SceneDesc scene(identities);

            const osg::Vec3f leaning(std::sin(sLeaningNormal), 0.0f, std::cos(sLeaningNormal));
            const std::array<osg::Vec3f, 4> normals{ leaning, leaning, leaning, leaning };

            scene.addInstance(MeshInstance{
                .mMesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sheetAt(4000.0f, 0.0f), .mNormals = normals, .mIndices = sQuadIndices },
                    shape),
                .mMaterial = addGrey(scene) });

            return scene;
        }

        /// The sun, which is one direction everywhere and casts a shadow to the end of the world. The wall's
        /// normal is (0, -1, 0), so a sun travelling straight along it meets it square and the whole answer is
        /// the irradiance: 0.5 albedo times 2.0 over pi is 0.318310 linear, which encodes to
        /// 1.055 * 0.318310^(1/2.4) - 0.055 = 0.599797, or 153 of 255.
        TEST_F(RtxVisibilityTest, theSunLightsWhatItFacesAndTheOccluderTakesItAway)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            const Shaders::VisibilityConstants base = Testing::makeCamera(
                osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const std::array occluder = uprightQuadAt(10.0f, -25.0f);

            // The occluder as each of the two faces a shadow ray can meet: facing the sun, and facing
            // the wall it stands in front of.
            enum class Occluder
            {
                None,
                FacingTheSun,
                FacingTheWall,
            };

            // `uprightQuadAt` faces along -Y, back toward the sun that travels along +Y, so as built
            // it faces the sun. Turned about Z where it stands, it faces the wall instead.
            const osg::Matrixf turned = osg::Matrixf::translate(0.0f, 25.0f, 0.0f)
                * osg::Matrixf::rotate(std::numbers::pi_v<float>, osg::Vec3f(0.0f, 0.0f, 1.0f))
                * osg::Matrixf::translate(0.0f, -25.0f, 0.0f);

            // **A sky rather than the cell's ambient, because that is what fills a wall now.** The
            // ambient terminates a path one bounce further along; what a surface the eye can see
            // gathers is its own hemisphere, and a sky of one radiance makes that gather exact —
            // every direction returns the same number, so one sample is the whole answer.
            const auto render = [&](const osg::Vec3f& direction, const osg::Vec3f& irradiance, Occluder blocked,
                                    const osg::Vec3f& sky = osg::Vec3f(), std::uint32_t noShadows = 0) {
                SceneDesc scene = makeWall(identities);
                if (blocked != Occluder::None)
                    addQuad(
                        scene, occluder, sNoRow, blocked == Occluder::FacingTheSun ? osg::Matrixf::identity() : turned);

                Shaders::VisibilityConstants camera = base;
                camera.mNoSkyShadows = noShadows;
                camera.mSun = Shaders::sunSource(-direction, irradiance);
                camera.mSkyHorizon = sky;
                camera.mSkyZenith = sky;
                camera.mAmbientFromSky = 1.0f;

                const Frame frame = shoot(scene, {}, camera, size);
                EXPECT_GT(frame.mHits, 0u);
                return frame.byte(centre);
            };

            // Travelling along +Y, which is straight into the wall's face.
            const osg::Vec3f onto(0.0f, 1.0f, 0.0f);
            const osg::Vec3f bright(2.0f, 2.0f, 2.0f);

            EXPECT_EQ(render(onto, bright, Occluder::None), 153) << "square to the sun";
            EXPECT_EQ(render(onto, bright, Occluder::FacingTheSun), 0) << "and with something standing in the way";
            EXPECT_EQ(render(onto, bright, Occluder::FacingTheSun, osg::Vec3f(), 1), 153)
                << "a picture with shadows off, as the rasterizer draws a map tile and a doll";

            // **A single-sided occluder casts whichever way it faces**, as in the rasterizer's shadow map
            // (`skyLightAsk`): turned toward the wall, the sun meets it from behind and stops there all
            // the same.
            EXPECT_EQ(render(onto, bright, Occluder::FacingTheWall), 0) << "a face turned away from the sun";

            // A sun travelling out of the wall rather than into it reaches its back, and is dropped
            // rather than arithmetically applied. Asserted against the sky, because a negative
            // contribution clamps to black as well and the two only tell apart against something:
            // 0.5 * 0.4 = 0.2 linear, which encodes to 124 of 255.
            EXPECT_EQ(render(-onto, bright, Occluder::None, osg::Vec3f(0.4f, 0.4f, 0.4f)), 124)
                << "a sun behind the wall lights nothing";

            // Half the irradiance is nowhere near half the byte, because the encoding is not
            // linear: 0.5 * 1.0 / pi = 0.159155, which encodes to 0.435542, or 111 of 255.
            EXPECT_EQ(render(onto, osg::Vec3f(1.0f, 1.0f, 1.0f), Occluder::None), 111) << "and half as much sun";

            // At sixty degrees off square the cosine is exactly a half, so this is the same radiance
            // the half-irradiance case gave — the same 111, reached the other way.
            const osg::Vec3f slanted(std::numbers::sqrt3_v<float> * 0.5f, 0.5f, 0.0f);
            EXPECT_EQ(render(slanted, bright, Occluder::None), 111) << "or the same again from a slant";
        }

        /// The eye sees through the nearest pane to what stands behind it. A translucent surface is not the
        /// hit: resolved against the stand-in cutoff `AlphaMode::Blend` is given, a pane with an opaque texture
        /// would be drawn solid and nothing behind it traced. It is shaded, kept, and the ray carries on.
        ///
        /// A black pane makes the arithmetic checkable: lit to nothing, what comes back is the wall behind it
        /// times what the pane let past. At a half that is half the wall's radiance, which the test above pins
        /// at 111 by halving the sun instead.
        TEST_F(RtxVisibilityTest, theEyeSeesThroughTheNearestPaneToWhatStandsBehindIt)
        {
            // **On the ray and off the sun's.** The eye stands at x=100 and looks at the origin, so
            // halfway to the wall its ray is at x=50 — and the sun travels along +Y, so what this
            // pane shadows is the strip of wall at x between 30 and 70 rather than the origin the
            // centre pixel is looking at. The wall it is held against is fully lit.
            const std::array pane = uprightQuadAt(20.0f, -50.0f, osg::Vec2f(50.0f, 0.0f));

            const osg::Vec3f bright(2.0f, 2.0f, 2.0f);
            const auto black = [](float opacity) { return osg::Vec4f(0.0f, 0.0f, 0.0f, opacity); };

            EXPECT_EQ(litThroughPane(pane, std::nullopt, bright), 153) << "the wall alone";
            EXPECT_EQ(litThroughPane(pane, black(1.0f), bright), 0)
                << "a pane that is all there is not translucent, and it is black";

            // Half the wall's radiance, which is where a sun of half the irradiance lands.
            EXPECT_EQ(litThroughPane(pane, black(0.5f), bright), 111) << "and half of the wall through half a pane";

            EXPECT_EQ(litThroughPane(pane, black(0.0f), bright), 153)
                << "a pane that stops nothing is a pane that is not there";
        }

        /// A blend that is all there is a pane where its texture never reaches solid or a cut misstates much of it
        /// (`DiffuseAlpha::Translucent`), and a cut where it is a mask: the Imperial lantern's glass is a material of
        /// opacity one over a texture whose alpha never reaches half. The pane above, black, at an opacity of one,
        /// wears a texture of alpha 128 everywhere.
        ///
        /// As a pane it lets 1 - 128/255 = 0.49804 of the wall through. The wall is 153, which is 0.31831 in
        /// light, so the pixel is 0.15853, which encodes to 110.86, the 111 the half pane above lands on. Read
        /// as a mask the same alpha is cut at a half, which 0.50196 passes, so the pane stands whole and black.
        ///
        /// A mask's texel under the cut is nothing to a light ray, which keeps the cut: at an alpha of 64 no
        /// ray to the sun is stopped anywhere, where the eye meets it a quarter of the time
        /// (`aCutoutStopsARayOnItsMaskAndLetsItThroughTheHoles`).
        ///
        /// **A test of the content's own only takes texels away**, as `objects.frag` discards what fails it and
        /// blends the rest. The pane under `GREATER` nought, a Dunmer Lanterns Replacer glow card's, is the same
        /// pane, where the test was the cut and drew it whole and black; under a test over its alpha it is gone.
        /// And the eye meets no texel of a mask the test drops: at an alpha of 115 under `GREATER` 120/255 the
        /// frame is the one a mask of nought draws, to the byte, where with no test the eye meets it by its
        /// alpha; and none standing on the test's reference, 120, which `GREATER` drops and the floor's draw
        /// would otherwise land on with the chance of the floor.
        TEST_F(RtxVisibilityTest, aBlendIsAPaneWhereItsTextureNeverClosesAndACutWhereItIsAMask)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            const std::array pane = uprightQuadAt(20.0f, -50.0f, osg::Vec2f(50.0f, 0.0f));

            constexpr std::array<std::uint8_t, 16> glass{ 0, 0, 0, 128, 0, 0, 0, 128, 0, 0, 0, 128, 0, 0, 0, 128 };
            Testing::TestTexture texture;
            Testing::paintFlat(texture, 2, glass, "soft glass");
            const std::span<const TextureData> textures(&texture.mData, 1);

            const auto shootPane = [&](DiffuseAlpha alpha, std::span<const TextureData> painted, AlphaTest test) {
                SceneDesc scene = makeWall(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = pane, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("glass.dds")),
                    .mDiffuseColour = osg::Vec3f(0.0f, 0.0f, 0.0f),
                    .mAlphaTest = test,
                    .mAlphaMode = AlphaMode::Blend,
                    .mDiffuseAlpha = alpha,
                });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                return shoot(scene, painted, wallCamera(size, osg::Vec3f(2.0f, 2.0f, 2.0f)), size);
            };
            const auto render = [&](DiffuseAlpha alpha, std::span<const TextureData> painted, AlphaTest test = {}) {
                return shootPane(alpha, painted, test).byte(centreValueOf(size));
            };
            constexpr DiffuseAlpha neverSolid = DiffuseAlpha::NeverSolid;
            constexpr DiffuseAlpha mask = DiffuseAlpha::Mask;

            EXPECT_EQ(render(neverSolid, textures), 111) << "a pane lets the wall through by its alpha";
            EXPECT_EQ(render(DiffuseAlpha::Translucent, textures), 111)
                << "and so does a texture a cut misstates much of, though it reaches solid somewhere";
            EXPECT_EQ(render(mask, textures), 0) << "a mask is cut at a half, which 128 passes";

            const AlphaTest overNought{ .mReference = 0.0f, .mPasses = Shaders::ALPHA_PASSES_ABOVE };
            EXPECT_EQ(render(neverSolid, textures, overNought), 111)
                << "a test over nought takes nothing the pane draws";
            EXPECT_EQ(render(neverSolid, textures, AlphaTest{ .mReference = 0.6f }), 153)
                << "and a test over its alpha takes it all";

            const auto flat = [](std::uint8_t alpha) {
                return std::array<std::uint8_t, 16>{ 0, 0, 0, alpha, 0, 0, 0, alpha, 0, 0, 0, alpha, 0, 0, 0, alpha };
            };
            Testing::TestTexture under;
            Testing::paintFlat(under, 2, flat(115), "a fringe under the test");
            Testing::TestTexture none;
            Testing::paintFlat(none, 2, flat(0), "no mask at all");
            const AlphaTest overFringe{ .mReference = 120.0f / 255.0f, .mPasses = Shaders::ALPHA_PASSES_ABOVE };
            const std::vector<std::uint8_t> nothing
                = shootPane(mask, std::span<const TextureData>(&none.mData, 1), overFringe).bytes();
            EXPECT_EQ(shootPane(mask, std::span<const TextureData>(&under.mData, 1), overFringe).bytes(), nothing)
                << "the eye met a texel the content's test drops";
            EXPECT_NE(shootPane(mask, std::span<const TextureData>(&under.mData, 1), AlphaTest{}).bytes(), nothing)
                << "and with no test it meets the fringe";
            Testing::TestTexture onTheTest;
            Testing::paintFlat(onTheTest, 2, flat(120), "a fringe on the test");
            EXPECT_EQ(shootPane(mask, std::span<const TextureData>(&onTheTest.mData, 1), overFringe).bytes(), nothing)
                << "the eye met a texel on the reference `GREATER` drops";

            constexpr std::array<std::uint8_t, 16> faint{ 0, 0, 0, 64, 0, 0, 0, 64, 0, 0, 0, 64, 0, 0, 0, 64 };
            Testing::TestTexture faintTexture;
            Testing::paintFlat(faintTexture, 2, faint, "faint glass");
            render(mask, std::span<const TextureData>(&faintTexture.mData, 1));
            std::vector<float> bits;
            mProbe.readChannel(Channel::Shadowed, bits);
            for (std::size_t value = 3; value < bits.size(); value += 4)
                ASSERT_TRUE(Testing::shadowOpen(bits[value]))
                    << "a light ray stopped on a texel under the cut at " << value / 4;
        }

        /// **A pane glows by the share a blend in display values draws**, `Shaders::displayBlendShare`: a Dunmer
        /// Lanterns Replacer glow card, a black pane of alpha two levels wearing a glow of 145 everywhere, over
        /// nothing. The test's textures are not display-encoded, so the glow is 145/255 = 0.569 in linear light,
        /// which the curve encodes to 0.780; at an alpha of two levels that is 0.0061, in the curve's straight
        /// foot, and the share is 0.780 / (12.92 × 0.569) = 0.106. Unlit, the pixel is the glow the pane draws
        /// and nothing else: `shownWhite × 2/255 × 0.569 × 0.106`, as the eye sees a glow, where the linear blend
        /// drew it at the share of one and stood the card out against the dark. The same glow on a surface that is
        /// all there keeps its whole, and on a pane past the layers the peel lights by rays of their own keeps its
        /// share.
        TEST_F(RtxVisibilityTest, aPaneGlowsByTheShareABlendInDisplayValuesDraws)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 17;
            constexpr std::size_t centre = centreValueOf(size);

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();

            constexpr std::uint8_t faint = 2;
            constexpr std::uint8_t glowByte = 145;
            Testing::TestTexture alpha;
            Testing::paintFlat(alpha, 2,
                std::array<std::uint8_t, 16>{ 0, 0, 0, faint, 0, 0, 0, faint, 0, 0, 0, faint, 0, 0, 0, faint },
                "glow card");
            Testing::TestTexture glow;
            Testing::paintFlat(glow, 2,
                std::array<std::uint8_t, 16>{ glowByte, glowByte, glowByte, 255, glowByte, glowByte, glowByte, 255,
                    glowByte, glowByte, glowByte, 255, glowByte, glowByte, glowByte, 255 },
                "glow");
            const std::array<TextureData, 2> textures{ alpha.mData, glow.mData };

            const auto glowAt = [&](AlphaMode mode, std::size_t panesInFront = 0) {
                std::array<osg::Vec3f, 4> quad = uprightQuadAt(32.0f, 0.0f);
                for (osg::Vec3f& corner : quad)
                    corner = osg::Vec3f(corner.x(), 0.0f, corner.z());

                SceneDesc scene(identities);
                for (std::size_t pane = 0; pane < panesInFront; ++pane)
                    addPane(scene, uprightQuadAt(20.0f, -50.0f + 5.0f * static_cast<float>(pane)),
                        osg::Vec4f(0.0f, 0.0f, 0.0f, 0.5f));
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = quad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("glowcard.dds")),
                    .mEmissive = scene.textures().add(VFS::Path::NormalizedView("glow.dds")),
                    .mDiffuseColour = osg::Vec3f(),
                    .mAlphaMode = mode,
                    .mDiffuseAlpha = DiffuseAlpha::NeverSolid,
                });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                return shoot(scene, textures, camera, size).at(centre);
            };

            const float coverage = static_cast<float>(faint) / 255.0f;
            const float texel = static_cast<float>(glowByte) / 255.0f;
            const float share = Shaders::displayBlendShare(texel, coverage);
            EXPECT_FLOAT_EQ(share, Shaders::encodeSrgb(texel) / (12.92f * texel)) << "the curve's straight foot";
            EXPECT_NEAR(share, 0.106f, 5.0e-4f);
            const float layer = shownWhite() * coverage * texel * share;
            EXPECT_NEAR(glowAt(AlphaMode::Blend), layer, 1.0e-3f * layer)
                << "a pane glows as the eye sees a glow, by its alpha and the share";

            // **And so does a pane past the layers lit by rays of their own** (`PEEL_LAYERS`): behind five
            // black half panes the card is the sixth layer, and draws the same glow at 2^-5 of it, where it
            // stood as the solid it is not and glowed whole at a surface's scale (GitHub #80).
            const float behindFive = layer * 0.03125f;
            EXPECT_NEAR(glowAt(AlphaMode::Blend, 5), behindFive, 1.0e-3f * behindFive)
                << "a pane past the rays glows as a pane, by what the layers in front let past";
            const float whole = shownWhite() * texel;
            EXPECT_NEAR(glowAt(AlphaMode::Opaque), whole, 1.0e-3f * whole) << "a surface all there glows whole";
        }

        /// Every layer of a stack is peeled, and not only the nearest of them. A person is a stack: a cuirass
        /// over a skirt over a leg is three surfaces on one pixel, so an actor under Chameleon, or fading out
        /// at the edge of `actors processing range`, would show its nearest layer see-through and every layer
        /// under it at full strength. `PEEL_DEPTH` is what the trace peels, the layers past `PEEL_LAYERS`
        /// lit out of the air rather than by rays of their own, and the layer past it is drawn as the solid it
        /// stands in for and not as a hole through the world.
        ///
        /// Black panes again, each lit to nothing, so what comes back is the wall times what every layer let
        /// past. Half a pane a layer halves it a layer, the same multiplication as a sun of half the
        /// irradiance, so each is checked against the sun that lands where it lands.
        TEST_F(RtxVisibilityTest, everyLayerOfAStackIsPeeledAndNotOnlyTheNearest)
        {
            const osg::Vec3f bright(2.0f, 2.0f, 2.0f);
            const osg::Vec4f half(0.0f, 0.0f, 0.0f, 0.5f);

            const std::array<osg::Vec4f, 6> stack{ half, half, half, half, half, half };
            const auto through
                = [&](std::size_t layers) { return litThroughStack(std::span(stack).first(layers), bright); };

            EXPECT_EQ(through(0), 153) << "the wall alone, as the tests above have it";
            EXPECT_EQ(through(1), 111) << "half the wall through one half pane";

            // A quarter and an eighth, which a one-layer peel reads as nought: it draws the second
            // pane as the solid it is not.
            EXPECT_EQ(through(2), litThroughStack({}, bright * 0.25f));
            EXPECT_EQ(through(3), litThroughStack({}, bright * 0.125f));
            EXPECT_EQ(through(4), litThroughStack({}, bright * 0.0625f));

            // **Past the layers lit by rays of their own, peeled all the same**: the fifth and the sixth
            // halve the wall again, where the fifth stood as a black solid (GitHub #80).
            EXPECT_EQ(through(5), litThroughStack({}, bright * 0.03125f));
            EXPECT_EQ(through(6), litThroughStack({}, bright * 0.015625f));
            EXPECT_GT(through(6), 0) << "six layers is past the panes lit by rays, and it is not black";

            // **The arms' layers and the world's are one stack** (`PaneStack`): the nearest pane on the player's
            // arms and the next in the world let a quarter through as two in the world do, an eighth with a second
            // behind them, and two on the arms over one in the world the same eighth.
            EXPECT_EQ(litThroughStack(std::span(stack).first(1), bright, 10.0f, 1), through(1))
                << "one pane on the arms, over the wall";
            EXPECT_EQ(litThroughStack(std::span(stack).first(2), bright, 10.0f, 1), through(2))
                << "a pane on the arms over one in the world";
            EXPECT_EQ(litThroughStack(std::span(stack).first(3), bright, 10.0f, 1), through(3))
                << "a pane on the arms over two in the world";
            EXPECT_EQ(litThroughStack(std::span(stack).first(3), bright, 10.0f, 2), through(3))
                << "two panes on the arms over one in the world";

            // **A layer just short of where the peel starts again is passed** (`nextLayer`): the start is a few ulps
            // past the last layer, and what stands there is that surface met again, as a traversal may report one
            // triangle twice. Two half panes laid in one place are one layer, as the peel's ray a layer had it, and
            // not the quarter two apart make, though one traversal keeps both.
            EXPECT_EQ(litThroughStack(std::span(stack).first(2), bright, 0.0f), through(1))
                << "a pane laid twice in one place is one layer";

            // **The budget's own edge**, `PEEL_DEPTH`: faint panes, 2^-11 each, which leave the wall nearly
            // whole however many stand, then one half pane. As the last layer the budget peels it halves what
            // is left; one past it is shaded as the solid it stands in for — a black one — rather than left as a
            // hole. Packed a unit and a half apart, so the deepest stack still stands clear of the wall.
            constexpr std::size_t depth = Shaders::PEEL_DEPTH;
            const osg::Vec4f faint(0.0f, 0.0f, 0.0f, 1.0f / 2048.0f);
            constexpr float packed = 1.5f;
            std::array<osg::Vec4f, depth + 1> deep;
            deep.fill(faint);
            deep[depth - 1] = half;
            const float faintsThrough = [&] {
                float left = 1.0f;
                for (std::size_t layer = 0; layer + 1 < depth; ++layer)
                    left *= 1.0f - faint.a();
                return left;
            }();
            EXPECT_EQ(litThroughStack(std::span(deep).first(depth), bright, packed),
                litThroughStack({}, bright * (faintsThrough * 0.5f)))
                << "the last layer the budget peels";
            deep[depth - 1] = faint;
            deep[depth] = half;
            EXPECT_EQ(litThroughStack(deep, bright, packed), 0) << "one past it, drawn as a black solid";
        }

        /// A shell is one layer of the peel and not two. The rasterizer draws the world with `GL_CULL_FACE` on,
        /// so a robe, a cuirass and a pane of glass each show the eye one face. Culling nothing, the peel walks
        /// through the far wall as well as the near one and composites the same alpha twice: the Ancestor
        /// Ghost, whose seven body shapes blend `SRC_ALPHA, INV_SRC_ALPHA` at an alpha of 0.45 and carry no
        /// `NiStencilProperty`, would cover 0.45 + 0.55 * 0.45 of its pixel where the game covers 0.45. A faded
        /// actor is worse: `PEEL_LAYERS` is four, counted for a cuirass over a skirt over a leg, and with their
        /// backs the layers past it are lit out of the air and not by rays of their own.
        ///
        /// Two black half panes on the eye's ray, the near one facing the eye and the far one facing away, as
        /// a closed surface is from outside. The figures are the ones the test above pins: one layer is 111
        /// and two is the wall at a quarter.
        TEST_F(RtxVisibilityTest, aShellIsPeeledFromTheFaceItShowsAndNotFromItsBack)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;

            const osg::Vec3f bright(2.0f, 2.0f, 2.0f);
            const osg::Vec4f half(0.0f, 0.0f, 0.0f, 0.5f);

            // Where `litThroughStack` stands its panes: the eye is at x = 100 looking at the origin,
            // so its ray runs at x = -y and a pane on it is centred there.
            const auto paneAt = [](float away, bool facingTheEye) {
                std::array<osg::Vec3f, 4> pane = uprightQuadAt(10.0f, away);
                for (osg::Vec3f& corner : pane)
                    corner.x() -= away;

                return facingTheEye ? pane : turned(pane);
            };

            const auto throughShell = [&](bool bothFaces) {
                SceneDesc scene = makeWall(identities);
                addPane(scene, paneAt(-60.0f, true), half);
                addPane(scene, paneAt(-50.0f, false), half, 1.0f, bothFaces);

                const Frame frame = shoot(scene, {}, wallCamera(size, bright), size);
                EXPECT_GT(frame.mHits, 0u);

                return std::int32_t{ frame.byte(centreValueOf(size)) };
            };

            EXPECT_EQ(throughShell(false), 111) << "the far wall of a shell was drawn";
            EXPECT_EQ(throughShell(true), std::int32_t{ litThroughStack({}, bright * 0.25f) })
                << "and a surface the content draws from both faces is still two layers";
        }

        /// A layer past the ones the peel lights by rays of their own is lit as they are, with what its rays would let
        /// through read out of the froxel it stands in (`seenInAirOf`): past `PEEL_LAYERS` for a placement the game
        /// fades, and past `PANE_RAY_LAYERS` for a pane by its material. A white half pane square to a sun 45 degrees
        /// up behind the eye, the sky black and no ambient, so the sun is all that lights it, behind faint black
        /// layers of 2^-11 each that leave it nearly whole, each of the pane's kind.
        ///
        /// **Which of the two lit it is told apart by a speck**: a black square four units wide, ten along the sun's
        /// ray from the pane's centre and out of the eye's pixel, which the traced shadow ray meets and the froxel,
        /// tens of units across, averages away. In the open the two agree to what one more faint layer takes, under
        /// the froxel's own rounding. Under a roof that stands out of the eye's view and across the sun, both are
        /// dark: the froxels around the pane saw the roof, and a layer lit as though every ray got through was the
        /// alternative.
        TEST_F(RtxVisibilityTest, aLayerPastTheRaysReadsItsShadowOutOfTheAir)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 17;
            constexpr std::size_t centre = centreValueOf(size);

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mAmbient = osg::Vec3f();
            const osg::Vec3f towardSun = osg::Vec3f(0.0f, -1.0f, 1.0f) / std::numbers::sqrt2_v<float>;
            camera.mSun = Shaders::sunSource(towardSun, osg::Vec3f(4.0f, 4.0f, 4.0f));

            enum class Layers
            {
                Material,
                Faded,
            };
            enum class Over
            {
                Open,
                Speck,
                Roof,
            };

            constexpr float faint = 1.0f / 2048.0f;
            const auto litBehind = [&](std::size_t faints, Layers kind, Over over) {
                SceneDesc scene(identities);
                const bool material = kind == Layers::Material;
                for (std::size_t layer = 0; layer < faints; ++layer)
                    addPane(scene, uprightQuadAt(20.0f, -50.0f + 5.0f * static_cast<float>(layer)),
                        osg::Vec4f(0.0f, 0.0f, 0.0f, material ? faint : 1.0f), material ? 1.0f : faint);
                addPane(scene, uprightQuadAt(20.0f, 0.0f), osg::Vec4f(1.0f, 1.0f, 1.0f, material ? 0.5f : 1.0f),
                    material ? 1.0f : 0.5f);

                // Its lower edge 5.7 units up, past the 3.2 the eye's centre pixel spans there.
                if (over == Over::Speck)
                {
                    const osg::Vec3f at = towardSun * 10.0f;
                    const osg::Vec3f across(2.0f, 0.0f, 0.0f);
                    const osg::Vec3f up = osg::Vec3f(0.0f, 1.0f, 1.0f) * (2.0f / std::numbers::sqrt2_v<float>);
                    const std::array speck{ at - across - up, at - across + up, at + across + up, at + across - up };
                    addPane(scene, speck, osg::Vec4f(0.0f, 0.0f, 0.0f, 1.0f), 1.0f, true);
                }

                // Eighty units up, where the eye's thirty degrees above its axis do not reach, and four hundred
                // across: the pane's ray to the sun crosses it at y = -80, and the froxels around the pane are
                // under it whichever neighbours they are averaged with.
                if (over == Over::Roof)
                {
                    const std::array roof{ osg::Vec3f(-200.0f, -300.0f, 80.0f), osg::Vec3f(-200.0f, 100.0f, 80.0f),
                        osg::Vec3f(200.0f, 100.0f, 80.0f), osg::Vec3f(200.0f, -300.0f, 80.0f) };
                    addPane(scene, roof, osg::Vec4f(0.0f, 0.0f, 0.0f, 1.0f), 1.0f, true);
                }

                return shoot(scene, {}, camera, size).at(centre);
            };

            const float oneMore = 1.0f - faint;
            for (const auto& [kind, rays, name] : { std::tuple(Layers::Material, Shaders::PANE_RAY_LAYERS, "a pane"),
                     std::tuple(Layers::Faded, Shaders::PEEL_LAYERS, "a faded placement") })
            {
                SCOPED_TRACE(name);
                const std::size_t last = rays - 1;
                const float traced = litBehind(last, kind, Over::Open);
                ASSERT_GT(traced, 0.0f) << "the last layer lit by rays, its shadow ray traced, is lit by the sun";
                const float inAir = litBehind(rays, kind, Over::Open);
                EXPECT_NEAR(inAir, traced * oneMore, 5.0e-3f * traced) << "the first lit out of the air, as it is";

                EXPECT_NEAR(litBehind(last, kind, Over::Speck), 0.0f, 5.0e-3f * traced)
                    << "the last layer's ray finds the speck";
                EXPECT_NEAR(litBehind(rays, kind, Over::Speck), inAir, 5.0e-3f * traced)
                    << "and the first past it is lit by a froxel that cannot see it";

                EXPECT_NEAR(litBehind(last, kind, Over::Roof), 0.0f, 5.0e-3f * traced)
                    << "the last layer's ray finds the roof";
                EXPECT_NEAR(litBehind(rays, kind, Over::Roof), 0.0f, 5.0e-3f * traced)
                    << "and the first past it, whose froxel saw it";
            }
        }

        /// A placement the game is fading is seen through, whatever its material says. The same pane, made
        /// see-through by the other of the two numbers: the material stays fully opaque and the placement is
        /// faded, which is where `MWRender::TransparencyUpdater` puts an actor's distance fade, Invisibility
        /// and Chameleon. The picture must be the same, the shader multiplying the two.
        ///
        /// The pane carries no texture, the case this most needs to be right about: a faded placement is
        /// forced non-opaque whatever its material, so it reaches the cutout test, and a material with no
        /// mask has nothing there for that test to read.
        TEST_F(RtxVisibilityTest, aFadedPlacementIsSeenThroughWhateverItsMaterialSays)
        {
            SceneIdentities identities;
            const std::array pane = uprightQuadAt(20.0f, -50.0f, osg::Vec2f(50.0f, 0.0f));

            const osg::Vec3f bright(2.0f, 2.0f, 2.0f);
            const osg::Vec4f black(0.0f, 0.0f, 0.0f, 1.0f);

            EXPECT_EQ(litThroughPane(pane, black, bright), 0) << "a black pane nothing is fading";

            // The same 111 the two tests around this one reach, by the third of the three routes to
            // it: half the wall through a pane the game is showing half of.
            EXPECT_EQ(litThroughPane(pane, black, bright, 0.5f), 111);

            EXPECT_EQ(litThroughPane(pane, black, bright, 0.0f), 153) << "an actor faded away entirely";

            // A fade a hair short of one is peeled like any other. The trace is handed the opacity as a half
            // and `1 - 2^-13` is a half's one: the hit would answer a pane, with no response and no motion, and
            // the trace would ask the half again and keep that pane whole, so the surface channel would say there
            // was no surface there. Peeled, the pixel's surface is the wall's behind it, to the bit (the byte is
            // black either way, which is why the surface channel).
            const auto surfaceThrough = [&](std::optional<float> fade) {
                constexpr std::uint32_t size = 33;

                SceneDesc scene = makeWall(identities);
                if (fade.has_value())
                    addPane(scene, pane, black, *fade);
                shoot(scene, {}, wallCamera(size, bright), size);

                std::vector<float> surface;
                mProbe.readChannel(Channel::Surface, surface);
                const std::size_t at = centreOf(size) * 2;
                return osg::Vec2f(surface[at], surface[at + 1]);
            };

            const osg::Vec2f wall = surfaceThrough(std::nullopt);
            ASSERT_NE(wall.x(), Shaders::SURFACE_NO_NORMAL) << "the wall's own normal";
            EXPECT_EQ(surfaceThrough(1.0f - 0x1p-13f), wall) << "a fade that rounds to one as a half was not peeled";
        }

        /// A translucent occluder dims the sun rather than stopping it. A shadow ray's answer is a product of
        /// what it passed through and a product does not care which factor came first, so this needs no
        /// sorting, no layer budget and no second pass, where the eye needs all three.
        ///
        /// Measured against the neighbouring test's own numbers and not a byte worked out here: the tone curve
        /// is not the sRGB encode, so half a radiance is not half a byte. A pane that lets all or nothing
        /// through lands where no pane and a solid one do, to the byte.
        ///
        /// Half a pane is drawn into the shadow's bit and not into its light (`GatherRun`): the shadowed light
        /// under it is the whole sun's, to the bit, and the bit is open on as many of its draws as the pane
        /// lets through, with the drawn reach. Over 64 frames, n >= 64 draws of a half: the mean's deviation is
        /// `0.5 / sqrt(n)`, held at four of it.
        TEST_F(RtxSettlingTest, aTranslucentOccluderDimsTheSunRatherThanStoppingIt)
        {
            SceneIdentities identities;
            // Square in the sun's path to the middle of the wall, which is where the centre pixel
            // looks — so what this pane changes is the light arriving rather than the view of it.
            const std::array occluder = uprightQuadAt(10.0f, -25.0f);

            const osg::Vec3f bright(2.0f, 2.0f, 2.0f);
            const auto white = [](float opacity) { return osg::Vec4f(1.0f, 1.0f, 1.0f, opacity); };

            EXPECT_EQ(litThroughPane(occluder, std::nullopt, bright), 153)
                << "square to the sun, as the tests above say";
            EXPECT_EQ(litThroughPane(occluder, white(1.0f), bright), 0)
                << "a pane that is all there is not translucent at all";

            // A pane that stops nothing is a pane that is not there.
            EXPECT_EQ(litThroughPane(occluder, white(0.0f), bright), 153);

            constexpr std::uint32_t size = 33;
            const std::size_t centre = centreOf(size);
            std::vector<float> shadowed;
            std::vector<float> penumbrae;
            shoot(makeWall(identities), {}, wallCamera(size, bright), size);
            mProbe.readChannel(Channel::Shadowed, shadowed);
            const float whole = shadowed[centre * 4];
            ASSERT_GT(whole, 0.0f) << "the sun on the wall, split off";

            // What each frame's bits under a translucent occluder say: how many were drawn by it,
            // and how many of those came out open.
            struct Drawn
            {
                std::size_t mDraws = 0;
                std::size_t mOpen = 0;
            };
            const auto drawnUnder = [&](const SceneDesc& scene, std::span<const TextureData> textures) {
                constexpr std::uint32_t frames = 64;
                Drawn drawn;
                shoot(scene, textures, wallCamera(size, bright), size,
                    { .mFrames = frames, .mAverage = false, .mEachFrame = [&](const Frame&) {
                         mProbe.readChannel(Channel::Shadowed, shadowed);
                         Testing::penumbraeOf(shadowed, penumbrae);
                         EXPECT_EQ(shadowed[centre * 4], whole) << "the light under the pane, as though it got through";
                         EXPECT_EQ(penumbrae[centre], Shaders::SHADOW_PENUMBRA_DRAWN);
                         for (std::size_t pixel = 0; pixel < penumbrae.size(); ++pixel)
                             if (penumbrae[pixel] == Shaders::SHADOW_PENUMBRA_DRAWN)
                             {
                                 ++drawn.mDraws;
                                 drawn.mOpen += Testing::shadowOpen(shadowed[pixel * 4 + 3]) ? 1 : 0;
                             }
                     } });
                EXPECT_GE(drawn.mDraws, std::size_t{ frames });
                return drawn;
            };
            const auto expectHalfOpen = [](const Drawn& drawn, std::string_view what) {
                const double open = static_cast<double>(drawn.mOpen) / static_cast<double>(drawn.mDraws);
                EXPECT_NEAR(open, 0.5, 4.0 * 0.5 / std::sqrt(static_cast<double>(drawn.mDraws))) << what;
            };

            SceneDesc halfPane = makeWall(identities);
            addPane(halfPane, occluder, white(0.5f));
            expectHalfOpen(drawnUnder(halfPane, {}), "half of it through half a pane");

            // A cutout the game is fading lets the sun through its holes, as the eye sees them: the eye passes a
            // texel under the cutoff and peels what is left by its alpha times the fade, so a shadow ray walking
            // past the same surface is charged the same, nothing by a hole and a half by an opaque texel of a
            // placement at half. Charged a hole's own alpha instead, a quarter under a half fade, the wall would
            // stand at 144 where the eye saw nothing in the sun's way.
            const auto throughFadedCutout = [&](std::uint8_t alpha, float fade) {
                const std::array<std::uint8_t, 4> texel{ 255, 255, 255, alpha };
                const std::array<TextureData, 1> textures{ describeTexel(texel) };

                SceneDesc scene = makeWall(identities);
                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("cutout.dds")),
                    .mAlphaTest = { .mReference = 0.5f },
                    .mAlphaMode = AlphaMode::Cutout,
                });
                scene.addInstance(
                    MeshInstance{ .mMesh = addQuadMesh(scene, occluder), .mMaterial = material, .mOpacity = fade });

                const Frame frame = shoot(scene, textures, wallCamera(size, bright), size);
                EXPECT_GT(frame.mHits, 0u);
                return frame.byte(centreValueOf(size));
            };

            EXPECT_EQ(throughFadedCutout(64, 1.0f), 153) << "a hole in a cutout the game shows whole";
            EXPECT_EQ(throughFadedCutout(64, 0.5f), 153) << "and in one the game is fading";

            const std::array<std::uint8_t, 4> solid{ 255, 255, 255, 255 };
            const std::array<TextureData, 1> painted{ describeTexel(solid) };
            SceneDesc fading = makeWall(identities);
            const MaterialIndex cut = fading.addMaterial(Material{
                .mDiffuse = fading.textures().add(VFS::Path::NormalizedView("cutout.dds")),
                .mAlphaTest = { .mReference = 0.5f },
                .mAlphaMode = AlphaMode::Cutout,
            });
            fading.addInstance(
                MeshInstance{ .mMesh = addQuadMesh(fading, occluder), .mMaterial = cut, .mOpacity = 0.5f });
            expectHalfOpen(drawnUnder(fading, painted), "whose opaque texels are half there, as half a pane is");
        }

        /// A glow, which the engine treats as two different things and so does this. The emissive colour joins
        /// the light and is multiplied by the texture, so a surface glows with its own texture in it; the
        /// emissive map is added past the albedo, so it glows through whatever the surface is made of. Either
        /// backwards is visible: a mushroom cap flat white, or a map on a coloured surface black.
        TEST_F(RtxVisibilityTest, aGlowJoinsTheLightAndAGlowingMapIsAddedPastIt)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            // **Six of 255 on the map and a glow taken to land at 0.4, so both stand inside the display's
            // range once the eye's scale (`shownWhite`) has carried them.** The bytes are derived from the
            // scale below rather than pinned, because the scale is the renderer's to move; what is
            // pinned is that the two paths differ only in whether the albedo stands between.
            const std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            const std::array<std::uint8_t, 4> green{ 0, 255, 0, 255 };
            const std::array<std::uint8_t, 4> dimRed{ 6, 0, 0, 255 };

            const std::array<TextureData, 3> textures{ describeTexel(white), describeTexel(green),
                describeTexel(dimRed) };

            const std::array positions = cardAt(0.0f);

            // Nothing lights this scene at all: no lamp, no sun, no ambient. Whatever comes back is
            // the surface's own glow and nothing else.
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto render = [&](TextureIndex diffuse, TextureIndex emissiveMap, const osg::Vec3f& emissiveColour,
                                    float exposure = 1.0f) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = positions, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                scene.textures().add(VFS::Path::NormalizedView("white.dds"));
                scene.textures().add(VFS::Path::NormalizedView("green.dds"));
                scene.textures().add(VFS::Path::NormalizedView("red.dds"));

                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = diffuse,
                    .mEmissive = emissiveMap,
                    .mEmissiveColour = emissiveColour,
                });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame = shoot(scene, textures, camera, size, Shot{ .mExposure = exposure });
                EXPECT_EQ(frame.mHits, size * size);
                return std::array<std::uint8_t, 3>{ frame.byte(centre), frame.byte(centre + 1),
                    frame.byte(centre + 2) };
            };

            // A glow on a white surface, taken so that the product is 0.4 linear whatever the scale
            // is — which encodes to `1.055 * 0.4^(1/2.4) - 0.055 = 0.66514`, or 170. The scale
            // carries the original's "one is a fully lit surface" onto this renderer's, and what is
            // pinned here is the encoding and not the scale.
            const float glow = 0.4f / shownWhite();
            const std::uint8_t glowing = encodeSrgb(glow * shownWhite());
            EXPECT_EQ(glowing, 170) << "the glow was meant to sit inside the display's range";

            const osg::Vec3f chosen(glow, glow, glow);
            EXPECT_EQ(render(TextureIndex(0), sNoRow, chosen)[0], glowing) << "a glow on white";

            // **Shown at the one value whatever the exposure** (`SHOWN_WHITE`): in a frame shown at four times the
            // exposure the glow's radiance is a quarter, 0.1, so the curve is handed the same 0.4 of it. The byte
            // is the curve over the radiance alone, 0.1, which encodes to 89.
            EXPECT_EQ(render(TextureIndex(0), sNoRow, chosen, 4.0f)[0], encodeSrgb(0.1f))
                << "a glow followed the exposure it is shown at";
            EXPECT_EQ(encodeSrgb(0.1f), 89);

            // The same glow on a texture with no red in it keeps the texture's colour, because the
            // glow goes through the albedo. Added past it, the surface would come back white.
            const std::array<std::uint8_t, 3> onGreen = render(TextureIndex(1), sNoRow, chosen);
            EXPECT_EQ(onGreen[1], glowing) << "the same glow, still through green";
            EXPECT_EQ(onGreen[0], 0) << "and with none of the red the white one had";

            // The map is the other way round: red light off a green surface. Through the albedo it
            // would be black, since green times red is nothing. Six of 255 is 0.023529, times the eye's
            // 3.2020 is 0.075341, which encodes to 78 — reached without the texture's help.
            const std::uint8_t mapGlow = encodeSrgb(6.0f / 255.0f * shownWhite());
            EXPECT_EQ(mapGlow, 78);

            const std::array<std::uint8_t, 3> mapped = render(TextureIndex(1), TextureIndex(2), osg::Vec3f());
            EXPECT_EQ(mapped[0], mapGlow) << "the map's own red, undimmed by the green under it";
            EXPECT_EQ(mapped[1], 0) << "and none of the green, which nothing is lighting";
        }

        /// A masked surface in front of a wall: the ray stops on what survives the cutout and goes on through
        /// what does not. The scene is arranged so the answer is a whole number of pixels: the mask is sixteen
        /// texels across, red throughout and transparent over its left half, and the quad carrying it exactly
        /// fills a sixty-degree frame at a hundred units, so column c samples u = (c + 0.5) / 64 and REPEAT
        /// makes both seams behave alike. At column 31 the filter sits 0.375 of the way onto the first opaque
        /// texel and at column 32 0.625, so a cutoff of 0.5 falls between them with a margin of 0.125 either
        /// side, far wider than the four bits of sub-texel precision Vulkan guarantees. The left half is the
        /// wall behind and the right half is the mask, with nothing in between.
        TEST_F(RtxVisibilityTest, aCutoutStopsARayOnItsMaskAndLetsItThroughTheHoles)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr std::uint32_t extent = 16;
            constexpr std::uint32_t seam = size / 2;

            std::vector<std::uint8_t> bytes(std::size_t{ extent } * extent * 4);
            for (std::uint32_t y = 0; y < extent; ++y)
                for (std::uint32_t x = 0; x < extent; ++x)
                {
                    std::uint8_t* const texel = &bytes[(std::size_t{ y } * extent + x) * 4];
                    texel[0] = 255;
                    texel[3] = x < extent / 2 ? 0 : 255;
                }

            const MipLevel level{ 0, extent, extent };
            const TextureData data{
                .mFormat = TextureFormat::Rgba8Unorm,
                .mWidth = extent,
                .mHeight = extent,
                .mBytes = std::as_bytes(std::span(bytes)),
                .mLevels = std::span(&level, 1),
            };

            const std::span<const TextureData> textures(&data, 1);

            const std::array masked = cardAt(-50.0f);

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -150.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto render = [&](AlphaMode mode, float alphaRef,
                                    std::uint32_t passes = Shaders::ALPHA_PASSES_AT | Shaders::ALPHA_PASSES_ABOVE,
                                    std::uint32_t frame = 0) {
                SceneDesc scene = makeWall(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = masked, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("mask.dds")),
                    .mAlphaTest = { .mReference = alphaRef, .mPasses = passes },
                    .mAlphaMode = mode,
                });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame shot = shoot(scene, textures, camera, size,
                    Shot{ .mFrames = 1, .mFirstFrame = frame, .mShow = SurfaceView::Albedo });
                // Something is behind every hole, so every ray lands on one surface or the other.
                EXPECT_EQ(shot.mHits, size * size);
                return shot.bytes();
            };

            // Red where the mask survived and grey where the wall shows through: the mask is pure
            // red, so its green is zero, and the grey wall's albedo of 0.5 encodes to
            // 1.055 * 0.5^(1/2.4) - 0.055 = 0.73536, or 187.5 of 255 — which is why the grey is the
            // one value here given a byte of room.
            constexpr std::int32_t wallGrey = 188;

            const std::vector<std::uint8_t> cutout = render(AlphaMode::Cutout, 0.5f);
            ASSERT_EQ(cutout.size(), std::size_t{ size } * size * 4);
            for (std::uint32_t row = 0; row < size; ++row)
                for (std::uint32_t column = 0; column < size; ++column)
                {
                    const std::uint8_t* const pixel = &cutout[(std::size_t{ row } * size + column) * 4];
                    if (column >= seam)
                    {
                        ASSERT_EQ(pixel[0], 255) << "red at " << column << ", " << row;
                        ASSERT_EQ(pixel[1], 0) << "green at " << column << ", " << row;
                    }
                    else
                    {
                        ASSERT_NEAR(pixel[0], wallGrey, 1) << "red at " << column << ", " << row;
                        ASSERT_NEAR(pixel[1], wallGrey, 1) << "green at " << column << ", " << row;
                    }
                }

            // **The test's sides, and not "at least"**: `LESS` at the same half keeps the bare
            // texels and cuts the painted ones, which is the complement of the cut above to the
            // pixel, filtered texels included — a sample below a half passes one and fails the other.
            const std::vector<std::uint8_t> below = render(AlphaMode::Cutout, 0.5f, Shaders::ALPHA_PASSES_BELOW);
            ASSERT_EQ(below.size(), cutout.size());
            for (std::size_t i = 0; i < below.size(); i += 4)
            {
                const bool kept = cutout[i + 1] == 0;
                ASSERT_EQ(below[i + 1] == 0, !kept) << "pixel " << i / 4;
            }

            // A blend that named no threshold of its own is a mask, cut at the same half, and the eye meets a
            // texel that cut drops with a chance of its alpha (`cutAt`), so the frames average to the blend
            // `objects.frag` draws. The bytes are the cutout's wherever the filtered alpha is nought or at least
            // a half; Morrowind's foliage, blended and never alpha-tested, would otherwise not be cut out at all.
            //
            // A texel is four columns and column c samples texel coordinate (c + 0.5) / 4, so the ramp between
            // the bare texel 7 and the painted texel 8 gives columns 30 to 33 alphas of 0.125, 0.375, 0.625 and
            // 0.875, and the one REPEAT wraps between texel 15 and texel 0 gives columns 62, 63, 0 and 1 the same,
            // reversed. Over 16 frames each of the four columns under the cut is met on its alpha's share of its
            // 1024 pixels: 128 and 384 on average, held within four deviations, `4 sqrt(1024 a (1 - a))`, 42 and 62.
            constexpr std::uint32_t frames = 16;
            const auto alphaOf = [&](std::uint32_t column) {
                if (column == seam - 2 || column == 1)
                    return 0.125;
                if (column == seam - 1 || column == 0)
                    return 0.375;
                return -1.0;
            };
            std::vector<std::uint32_t> met(size, 0);
            for (std::uint32_t frame = 0; frame < frames; ++frame)
            {
                const std::vector<std::uint8_t> blended
                    = render(AlphaMode::Blend, 0.0f, Shaders::ALPHA_PASSES_AT | Shaders::ALPHA_PASSES_ABOVE, frame);
                ASSERT_EQ(blended.size(), cutout.size());
                for (std::uint32_t row = 0; row < size; ++row)
                    for (std::uint32_t column = 0; column < size; ++column)
                    {
                        const std::size_t at = (std::size_t{ row } * size + column) * 4;
                        if (alphaOf(column) < 0.0)
                        {
                            ASSERT_EQ(blended[at + 1], cutout[at + 1]) << "pixel " << column << ", " << row;
                            continue;
                        }
                        ASSERT_TRUE(blended[at + 1] == 0 || std::abs(blended[at + 1] - wallGrey) <= 1)
                            << "a soft texel met is the mask, and one passed the wall, at " << column << ", " << row;
                        met[column] += blended[at + 1] == 0 ? 1u : 0u;
                    }
            }
            for (const std::uint32_t column : { seam - 2, seam - 1, 0u, 1u })
            {
                const double samples = frames * size;
                const double alpha = alphaOf(column);
                const double expected = samples * alpha;
                EXPECT_NEAR(met[column], expected, 4.0 * std::sqrt(samples * alpha * (1.0 - alpha)))
                    << "column " << column << " at an alpha of " << alpha;
            }

            // And the control: the same texture on an opaque material hides the wall completely, so
            // it is the cutout doing this and not the geometry.
            const std::vector<std::uint8_t> opaque = render(AlphaMode::Opaque, 0.5f);
            for (std::size_t i = 0; i < opaque.size(); i += 4)
            {
                ASSERT_EQ(opaque[i], 255) << "red at pixel " << i / 4;
                ASSERT_EQ(opaque[i + 1], 0) << "green at pixel " << i / 4;
            }
        }

        /// A cutout keeps its coverage with distance, as the rasterizer keeps it. A checker of opaque texels
        /// and holes, cut at 0.6, whose file carries one level: the chain the host makes (`ChainPass`) holds an
        /// alpha of a half at every level under it, which the test fails, so a canopy read from a few levels
        /// down would have no leaves. The alpha is raised by a quarter a level (`alpha.glsl`'s scale): tiled
        /// sixteen times across a card that fills the frame, a pixel covers four texels, the read stands two
        /// levels down and `0.5 · 1.5 = 0.75` passes, every pixel the card. Tiled once, a texel is four pixels
        /// a side, nothing is raised and the checker shows as its own bilinear read: pixels a quarter and three
        /// quarters of a texel off its centre read `0.875² + 0.125² = 0.781` in the middle two by two of an
        /// opaque texel and `0.875 · 0.625 + 0.125 · 0.375 = 0.594` beside them, so four of every thirty-two
        /// pixels are the card. A raise of a hundredth would take the second over the cut and the share to
        /// three eighths.
        TEST_F(RtxVisibilityTest, aCutoutKeepsItsCoverageWithDistanceAsTheRasterizerKeepsIt)
        {
            constexpr std::uint32_t size = 64;
            constexpr std::uint32_t extent = 16;

            std::vector<std::uint8_t> bytes(std::size_t{ extent } * extent * 4);
            for (std::uint32_t y = 0; y < extent; ++y)
                for (std::uint32_t x = 0; x < extent; ++x)
                {
                    std::uint8_t* const texel = &bytes[(std::size_t{ y } * extent + x) * 4];
                    texel[0] = 255;
                    texel[3] = (x + y) % 2 == 0 ? 255 : 0;
                }

            const MipLevel level{ 0, extent, extent };
            const TextureData file{
                .mFormat = TextureFormat::Rgba8Unorm,
                .mWidth = extent,
                .mHeight = extent,
                .mBytes = std::as_bytes(std::span(bytes)),
                .mLevels = std::span(&level, 1),
            };
            // The whole chain in one run, as a slot describes a chain the host made: a loose file's built levels are
            // its own bytes, four a texel, under its finest.
            ChainBuild chain;
            chain.build(file, levelsTo1x1(extent, extent));
            Misc::ByteBuffer whole(file.mBytes.begin(), file.mBytes.end());
            for (std::uint32_t at = 1; at < chain.getLevelCount(); ++at)
                whole.insert(whole.end(), chain.getTexels(at).begin(), chain.getTexels(at).end());
            std::vector<MipLevel> levels{ level };
            auto laid = static_cast<std::uint32_t>(file.mBytes.size());
            for (std::uint32_t side = extent / 2; side >= 1; side /= 2)
            {
                levels.push_back(MipLevel{ laid, side, side });
                laid += side * side * 4;
            }
            TextureData data = file;
            data.mLevels = levels;
            data.mBytes = whole;
            ASSERT_TRUE(data.levelsFit());
            const std::span<const TextureData> textures(&data, 1);

            const std::array masked = cardAt(-50.0f);
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -150.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto cardShare = [&](float tiles) {
                std::array<osg::Vec2f, 4> uv = sQuadUv;
                for (osg::Vec2f& corner : uv)
                    corner *= tiles;

                SceneIdentities identities;
                SceneDesc scene = makeWall(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = masked, .mTexCoords = uv, .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("checker.dds")),
                    .mAlphaTest = { .mReference = 0.6f },
                    .mAlphaMode = AlphaMode::Cutout,
                });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const std::vector<std::uint8_t> shot
                    = shoot(scene, textures, camera, size, Shot{ .mFrames = 1, .mShow = SurfaceView::Albedo }).bytes();
                std::size_t card = 0;
                for (std::size_t i = 0; i < shot.size(); i += 4)
                    card += shot[i + 1] == 0 ? 1 : 0;
                return static_cast<float>(card) / static_cast<float>(size * size);
            };

            EXPECT_EQ(cardShare(16.0f), 1.0f) << "the far canopy lost its coverage";
            EXPECT_EQ(cardShare(1.0f), 0.125f) << "the near checker was raised as well";
        }

        /// A wall lit by one lamp, at the radiance the falloff says and nowhere else. The centre pixel looks
        /// straight at the origin, where the wall's normal is (0, -1, 0) and the light sits fifty units along
        /// it, so the cosine is exactly one and the whole answer is the falloff, with a reach of 500 and the
        /// tests' grey of 0.5:
        ///
        ///   window    = 1 - (50 / 500)^4              = 0.99990
        ///   falloff   = window^2 / (50^2 + 1)         = 0.99980 / 2501 = 3.99760e-4
        ///   radiance  = 4000 * falloff / pi           = 0.508947
        ///   encoded   = 1.055 * (0.5 * 0.508947)^(1/2.4) - 0.055 = 0.54150, or 138 of 255
        ///
        /// The camera stands off the light's axis so that something can be put between the wall and the lamp
        /// without also standing in front of the wall. The cosine of one also pins the normal: it holds only if
        /// the plane's normal came back out of the acceleration structure unrotated and unmirrored, which
        /// symmetrical geometry otherwise hides.
        TEST_F(RtxVisibilityTest, aLampLightsAWallByItsFalloffAndAnObstacleTakesItAway)
        {
            SceneIdentities identities;
            // Odd, so one pixel sits exactly on the axis and its ray lands exactly on the origin.
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            const Shaders::VisibilityConstants base = Testing::makeCamera(
                osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            // Ten units across, a quarter of the way from the wall to the lamp: it covers the whole
            // shadow ray and none of the camera's, which passes through x = 25 at that height.
            const std::array occluder = uprightQuadAt(10.0f, -25.0f);

            // A sky rather than the cell's ambient, for the reason the sun's own test gives: what
            // fills a wall the eye can see is the hemisphere it gathers.
            const auto render = [&](const std::optional<Light>& light, const osg::Vec3f& sky, bool blocked,
                                    std::uint32_t noLamps = 0, std::span<const Light> more = {},
                                    std::optional<std::uint32_t> rayMask = std::nullopt, bool lampLit = true) {
                SceneDesc scene = makeWall(identities);
                if (!lampLit)
                {
                    const MaterialIndex wall = scene.placements().getRows()[PlacementIndex(0)].mInstance.mMaterial;
                    Material unlit = scene.materials().getRows()[wall];
                    unlit.mLampLit = false;
                    scene.setMaterial(wall, unlit);
                }
                if (light.has_value())
                    scene.addLight(*light);
                for (const Light& also : more)
                    scene.addLight(also);
                if (blocked)
                    addQuad(scene, occluder);

                Shaders::VisibilityConstants camera = base;
                camera.mNoLamps = noLamps;
                camera.mRayMask = rayMask.value_or(base.mRayMask);
                camera.mSkyHorizon = sky;
                camera.mSkyZenith = sky;
                camera.mAmbientFromSky = 1.0f;

                const Frame frame = shoot(scene, {}, camera, size);
                EXPECT_GT(frame.mHits, 0u);
                return frame.byte(centre);
            };

            const Light lamp{
                .mPosition = osg::Vec3f(0.0f, -50.0f, 0.0f),
                .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                .mReach = 500.0f,
            };

            EXPECT_EQ(render(lamp, osg::Vec3f(), false), 138) << "lit by the lamp alone";

            // **A lamp with no body lights a surface as any lamp does**: it is the air's glow toward the eye it is
            // left out of (`aLampLightsTheAirItStandsInByTheFogsPhaseOfWhatItDelivers`).
            Light bodiless = lamp;
            bodiless.mTraits = Shaders::lightTraits(Shaders::LIGHT_BODILESS, Shaders::MASK_EVERY_CLASS);
            EXPECT_EQ(render(bodiless, osg::Vec3f(), false), 138) << "a lamp with no body";

            // The same lamp with something in the way. Nothing else lights the wall, so the pixel
            // goes to black rather than merely dimmer — which is what tells a shadow from a falloff.
            EXPECT_EQ(render(lamp, osg::Vec3f(), true), 0) << "and shadowed by the quad between them";

            // Ambient with no lamp at all: 0.5 * 0.4 = 0.2 linear, which encodes to
            // 1.055 * 0.2^(1/2.4) - 0.055 = 0.48453, or 124 of 255.
            const osg::Vec3f sky(0.4f, 0.4f, 0.4f);
            EXPECT_EQ(render(std::nullopt, sky, false), 124) << "the sky alone";

            // A lamp behind the wall meets it at a cosine of minus one, and is dropped rather than
            // arithmetically applied. Asserted against the sky and not against black, because
            // black is what a negative contribution clamps to as well — the two only tell apart
            // where there is something for it to be subtracted from.
            Light behind = lamp;
            behind.mPosition = osg::Vec3f(0.0f, 50.0f, 0.0f);
            EXPECT_EQ(render(behind, sky, false), 124) << "a lamp on the far side lights nothing";

            // The window, biting at half the reach and not at the very end, where it is indistinguishable from
            // the inverse square alone:
            Light near = lamp;
            near.mReach = 100.0f;
            EXPECT_EQ(render(near, osg::Vec3f(), false), 130) << "the window taking a bite out of it";

            // And the reach as a hard limit: at exactly its own reach a lamp is skipped outright.
            Light spent = lamp;
            spent.mReach = 50.0f;
            EXPECT_EQ(render(spent, osg::Vec3f(), false), 0) << "and one whose reach ends at the wall";

            // **A picture no lamp lights**, a map tile, which the rasterizer's light manager hands
            // none: the sky's 124 with the lamp there, as without it.
            EXPECT_EQ(render(lamp, sky, false, 1), 124) << "a lamp lit a picture that asked for none";

            // **A surface the lamps do not light**, groundcover under `[Groundcover] point lighting`
            // off: the sky's 124 with the lamp there, black under the lamp alone, and a lamp that
            // takes light away takes none of the sky's.
            EXPECT_EQ(render(lamp, sky, false, 0, {}, std::nullopt, false), 124) << "a lamp lit an unlit surface";
            EXPECT_EQ(render(lamp, osg::Vec3f(), false, 0, {}, std::nullopt, false), 0);

            // **A lamp lights only a view that shows its class**, as the rasterizer's light manager
            // collects none from a node its cull does not reach: under a view of the statics alone,
            // an actor's lamp lights nothing and a static's lights the wall as before. And under one
            // with the actors too, the actor's lamp is back. The wall is a static.
            Light carried = lamp;
            carried.mTraits = Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_STATIC);
            const std::uint32_t statics = Shaders::MASK_STATIC;
            EXPECT_EQ(render(carried, osg::Vec3f(), false, 0, {}, statics), 138) << "a static's lamp went dark";
            carried.mTraits = Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_ACTOR);
            EXPECT_EQ(render(carried, osg::Vec3f(), false, 0, {}, statics), 0) << "a hidden actor's lamp lit the wall";
            EXPECT_EQ(render(carried, osg::Vec3f(), false, 0, {}, statics | Shaders::MASK_ACTOR), 138)
                << "a shown actor's lamp went dark";

            // A hidden lamp that takes light away takes none: the static's lamp keeps its 138.
            Light hiddenTaking = lamp;
            hiddenTaking.mIntensity = osg::Vec3f(-2000.0f, -2000.0f, -2000.0f);
            hiddenTaking.mTraits = Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_ACTOR);
            carried.mTraits = Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_STATIC);
            EXPECT_EQ(render(carried, osg::Vec3f(), false, 0, std::span(&hiddenTaking, 1), statics), 138)
                << "a hidden lamp took light away";

            // **A lamp that takes light away takes its unshadowed share off the lamps' term**, as
            // the rasterizer subtracts a negative light. Half the lamp's intensity, negated, beside
            // it leaves half its radiance: `0.5 * 0.508947 = 0.254474`, which encodes to
            // `1.055 * (0.5 * 0.254474)^(1/2.4) - 0.055 = 0.39186`, or 100 of 255.
            Light taking = lamp;
            taking.mIntensity = osg::Vec3f(-2000.0f, -2000.0f, -2000.0f);
            EXPECT_EQ(render(lamp, osg::Vec3f(), false, 0, std::span(&taking, 1)), 100) << "half the lamp taken";

            // It takes from the lamps and no further, floored at nought: with no lamp the sky stays.
            EXPECT_EQ(render(std::nullopt, sky, false, 0, std::span(&taking, 1)), 124) << "it darkened the sky";
            EXPECT_EQ(render(lamp, sky, false, 0, std::span(&taking, 1), std::nullopt, false), 124)
                << "it darkened a surface no lamp lights";

            // And it casts no shadow, as the rasterizer's casts none: the quad between it and the wall
            // leaves the darkening whole. The lamp it darkens stands clear of the quad, its ray
            // crossing y = -25 at x = 15.
            Light aside = lamp;
            aside.mPosition = osg::Vec3f(30.0f, -50.0f, 0.0f);
            const std::int32_t clear = render(aside, osg::Vec3f(), false);
            const std::int32_t darkened = render(aside, osg::Vec3f(), false, 0, std::span(&taking, 1));
            EXPECT_LT(darkened, clear) << "the darkening did not reach the wall";
            EXPECT_EQ(render(aside, osg::Vec3f(), true, 0, std::span(&taking, 1)), darkened)
                << "the quad shadowed a lamp that takes light away";
        }

        /// A lamp carried across the light grid lights every copy of the list where it stands. The grid writes
        /// only the records a lamp left and entered, and each frame in flight's copy of the list takes what
        /// changed since that copy was last written, so a copy that missed a record the other copy wrote is a
        /// lamp missing from a cell it reaches and a dark patch under it.
        ///
        /// Two unlit lamps at the corners hold the grid's extent and a lit one of reach 200 walks along a wall
        /// in steps of 150, across cells of 256. Both copies draw the lamp's last place as a scene handed over
        /// fresh with the lamp there draws it, to the bit.
        TEST_F(RtxVisibilityTest, aLampCarriedAcrossTheLightGridLightsEveryCopyWhereItStands)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1500.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto lit = [](float x) {
                return std::array{
                    Light{ .mPosition = osg::Vec3f(-1000.0f, -300.0f, -1000.0f), .mReach = 300.0f },
                    Light{ .mPosition = osg::Vec3f(1000.0f, -300.0f, 1000.0f), .mReach = 300.0f },
                    Light{ .mPosition = osg::Vec3f(x, -50.0f, 0.0f),
                        .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                        .mReach = 200.0f },
                };
            };

            SceneDesc scene = makeWall(identities, 5.0f);
            const auto carry = [&](float x, bool handOver) {
                scene.clearPlacement();
                for (const Light& lamp : lit(x))
                    scene.addLight(lamp);
                return shoot(scene, {}, camera, size, { .mSetScene = handOver }).mRadiance;
            };

            const std::vector<float> first = carry(-600.0f, true);
            for (std::int32_t at = -3; at < 4; ++at)
                carry(150.0f * static_cast<float>(at), false);
            const std::vector<float> one = carry(600.0f, false);
            const std::vector<float> other = carry(600.0f, false);

            SceneDesc fresh = makeWall(identities, 5.0f);
            for (const Light& lamp : lit(600.0f))
                fresh.addLight(lamp);
            const std::vector<float> placed = shoot(fresh, {}, camera, size).mRadiance;

            EXPECT_NE(placed, first) << "the lamp lights the wall where it stands, or this proves nothing";
            EXPECT_EQ(one, placed) << "one copy of the list";
            EXPECT_EQ(other, placed) << "the other copy of the list";
        }

        /// A lamp that takes light away takes it off the lamps' exact sum on a surface that draws one lamp,
        /// too. A white pane half there, which the eye peels and shades with its lamps composed
        /// (`PathEndLight`), over a black sky, under a red lamp and a blue one at one place and a white lamp
        /// there that takes half of either away. Each alone lights the frame `r` in its own channel, so the
        /// darkened sum is `r / 2` in red and in blue.
        ///
        /// The pane draws one lamp a pixel by its luminance: red with a chance of `p = 0.2126 / 0.2848 =
        /// 0.7465`, delivering `r / p` in red, and blue otherwise, `r / (1 - p)` in blue. Clamped after that
        /// one-lamp draw, red would come to `p (r / p - r / 2) = 0.627 r` and blue to `0.873 r`; scaled by the
        /// exact sum's darkened share, each comes to `r / 2`.
        TEST_F(RtxVisibilityTest, aLampThatTakesLightAwayTakesItOffTheExactSumWhereOneLampIsDrawn)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            const auto lit = [&](std::span<const Light> lamps) {
                SceneDesc scene(identities);
                addPane(scene, uprightQuadAt(400.0f, 0.0f), osg::Vec4f(1.0f, 1.0f, 1.0f, 0.5f));
                for (const Light& lamp : lamps)
                    scene.addLight(lamp);

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();

                const Frame frame = shoot(scene, {}, camera, size, { .mFrames = 16 });
                return osg::Vec3f(frame.mean(0), frame.mean(1), frame.mean(2));
            };

            const auto lampOf = [](const osg::Vec3f& intensity) {
                return Light{ .mPosition = osg::Vec3f(0.0f, -50.0f, 0.0f), .mIntensity = intensity, .mReach = 500.0f };
            };
            const std::array red{ lampOf(osg::Vec3f(4000.0f, 0.0f, 0.0f)) };
            const float r = lit(red).x();
            ASSERT_GT(r, 0.01f) << "the pane is lit, or this proves nothing";

            const std::array lamps{ lampOf(osg::Vec3f(4000.0f, 0.0f, 0.0f)), lampOf(osg::Vec3f(0.0f, 0.0f, 4000.0f)),
                lampOf(osg::Vec3f(-2000.0f, -2000.0f, -2000.0f)) };
            const osg::Vec3f darkened = lit(lamps);
            EXPECT_NEAR(darkened.x(), 0.5f * r, 0.01f * r) << "red";
            EXPECT_EQ(darkened.y(), 0.0f) << "green";
            EXPECT_NEAR(darkened.z(), 0.5f * r, 0.01f * r) << "blue";
        }

        /// A point that composes its light draws a fixed count of lamps and keeps their mean. The half pane of
        /// the test above under twelve lamps of three colours, at three distances: the pane draws two
        /// candidates of the twelve a pixel and resamples them, which over 64 frames of the frame's 1024 pixels
        /// comes to the mean of the walk over every lamp, while one frame of it is another draw than one frame
        /// of the walk.
        TEST_F(RtxVisibilityTest, aComposingPointDrawsAFixedCountOfLampsAndKeepsTheirMean)
        {
            constexpr std::uint32_t size = 32;
            std::vector<Light> lamps;
            for (std::size_t at = 0; at < 12; ++at)
            {
                const auto colour = static_cast<float>(at % 3);
                lamps.push_back(Light{ .mPosition = osg::Vec3f(-30.0f + 6.0f * static_cast<float>(at),
                                           -30.0f - 10.0f * static_cast<float>(at % 4), 0.0f),
                    .mIntensity = osg::Vec3f(colour == 0.0f ? 1000.0f : 200.0f, colour == 1.0f ? 1000.0f : 200.0f,
                        colour == 2.0f ? 1000.0f : 200.0f),
                    .mReach = 500.0f });
            }

            const auto lit = [&](std::uint32_t candidates, std::uint32_t frames) {
                SceneIdentities identities;
                SceneDesc scene(identities);
                addPane(scene, uprightQuadAt(400.0f, 0.0f), osg::Vec4f(1.0f, 1.0f, 1.0f, 0.5f));
                for (const Light& lamp : lamps)
                    scene.addLight(lamp);

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();

                return shoot(scene, {}, camera, size, { .mFrames = frames, .mLampCandidates = candidates });
            };

            const Frame walked = lit(0u, 64);
            const Frame drawn = lit(2u, 64);
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_NEAR(drawn.mean(channel), walked.mean(channel), walked.mean(channel) * 0.01f)
                    << "channel " << channel;

            EXPECT_NE(lit(2u, 1).mRadiance, lit(0u, 1).mRadiance) << "the count is not read";
        }

        /// **A specular map's blue occludes the indirect light alone.** Its two albedos are what the composite
        /// multiplies the bounce and the fill back by, and they fall by `indirectVisibility`; the lamp, in the
        /// lamps' channel, and Night-Eye's lift are the numbers an open map gives. An open map's blue is a
        /// visibility of one, and the albedos keep their bits under it.
        TEST_F(RtxVisibilityTest, aSpecularMapsBlueOccludesTheIndirectLightAndNothingElse)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::array<std::uint8_t, 4> baseTexel{ 128, 128, 128, 255 };
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            struct Read
            {
                std::vector<float> mAlbedo;
                std::vector<float> mAmbient;
                std::vector<float> mLamped;
                std::vector<float> mLift;
            };
            const auto shot = [&](std::uint8_t blue) {
                const std::array<std::uint8_t, 4> mapTexel{ 0, 128, blue, 255 };
                const std::array<TextureData, 2> textures{ describeTexel(baseTexel, TextureIndex(0)),
                    describeTexel(mapTexel, TextureIndex(1)) };

                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("base.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("base_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                scene.addInstance(MeshInstance{
                    .mMesh = mesh, .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map }) });
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(0.0f, -50.0f, 0.0f),
                    .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                    .mReach = 500.0f,
                });

                const Frame frame
                    = shoot(scene, textures, camera, size, Shot{ .mNightEye = osg::Vec3f(0.2f, 0.2f, 0.2f) });
                EXPECT_GT(frame.mHits, 0u);
                Read read;
                mProbe.readChannel(Channel::Albedo, read.mAlbedo);
                mProbe.readChannel(Channel::AmbientAlbedo, read.mAmbient);
                mProbe.readChannel(Channel::Lamped, read.mLamped);
                mProbe.readChannel(Channel::Lift, read.mLift);
                return read;
            };

            const std::size_t at = centreValueOf(size);
            const float base = 128.0f / 255.0f;
            const Read open = shot(255);
            const Read occluded = shot(64);
            EXPECT_NEAR(open.mAlbedo[at], base, 1e-3f);
            EXPECT_NEAR(open.mAmbient[at], base, 1e-3f);

            const float visibility = Shaders::indirectVisibility(64.0f / 255.0f, base);
            EXPECT_LT(visibility, 1.0f);
            EXPECT_NEAR(occluded.mAlbedo[at], base * visibility, 1e-3f);
            EXPECT_NEAR(occluded.mAmbient[at], base * visibility, 1e-3f);

            EXPECT_GT(open.mLamped[at], 0.0f) << "the lamp must reach the wall for its sameness to say anything";
            EXPECT_EQ(occluded.mLamped, open.mLamped);
            EXPECT_GT(open.mLift[at], 0.0f) << "a lift of nothing would stay the same whatever its albedo";
            EXPECT_EQ(occluded.mLift, open.mLift);
        }

        /// A bounce's landing takes its fill under its own specular map's blue, where a room's record is the
        /// ambient and no ray asks, and where the sky is and its occlusion ray does. The eye sees only a wall
        /// with no map, and the bounces that reach the floor are the only ones the floor's map can move: every
        /// path draws what it drew, so each pixel's fill falls by `indirectVisibility` of the floor's blue and
        /// albedo, to the rounding of the two halves compared.
        TEST_F(RtxVisibilityTest, aBouncesLandingTakesItsFillUnderItsSpecularMapsBlue)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr std::array<std::uint8_t, 4> baseTexel{ 128, 128, 128, 255 };
            const std::array<osg::Vec3f, 4> floorQuad{ osg::Vec3f(-400.0f, -400.0f, -100.0f),
                osg::Vec3f(400.0f, -400.0f, -100.0f), osg::Vec3f(400.0f, 0.0f, -100.0f),
                osg::Vec3f(-400.0f, 0.0f, -100.0f) };
            const osg::Vec3f up(0.0f, 0.0f, 1.0f);
            const std::array<osg::Vec3f, 4> floorNormals{ up, up, up, up };

            const auto fillUnder = [&](std::uint8_t blue, float fromSky) {
                const std::array<std::uint8_t, 4> mapTexel{ 0, 128, blue, 255 };
                const std::array<TextureData, 2> textures{ describeTexel(baseTexel, TextureIndex(0)),
                    describeTexel(mapTexel, TextureIndex(1)) };

                SceneDesc scene(identities);
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("base.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("base_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(
                        scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                    .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse }) });
                scene.addInstance(MeshInstance{ .mMesh = Testing::addMesh(scene,
                                                    MeshArrays{ .mPositions = floorQuad,
                                                        .mNormals = floorNormals,
                                                        .mTexCoords = sQuadUv,
                                                        .mIndices = sQuadIndices }),
                    .mMaterial
                    = scene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map, .mTwoSided = true }) });

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                camera.mAmbient = osg::Vec3f(1.0f, 1.0f, 1.0f);
                camera.mAmbientFromSky = fromSky;
                EXPECT_EQ(shoot(scene, textures, camera, size).mHits, size * size) << "the wall fills the frame";

                std::vector<float> fill;
                mProbe.readChannel(Channel::Fill, fill);
                return fill;
            };

            const float visibility = Shaders::indirectVisibility(64.0f / 255.0f, 128.0f / 255.0f);
            for (const float fromSky : { 0.0f, 1.0f })
            {
                const std::vector<float> open = fillUnder(255, fromSky);
                const std::vector<float> occluded = fillUnder(64, fromSky);
                ASSERT_EQ(occluded.size(), open.size());

                std::size_t landed = 0;
                for (std::size_t value = 0; value < open.size(); value += 4)
                {
                    landed += open[value] > 0.0f ? 1 : 0;
                    EXPECT_NEAR(occluded[value], open[value] * visibility, open[value] * 0x1p-9f)
                        << "pixel " << value / 4 << " from the sky " << fromSky;
                }
                EXPECT_GT(landed, 0u) << "no bounce reached the floor with a fill, from the sky " << fromSky;
            }
        }

        /// **A bounce's landing takes its lobe as diffuse** (`lobeAsDiffuse`): a white metal floor sends back what a
        /// white floor with no specular map does. The fill test's wall and floor under the sun alone: the eye sees
        /// only the wall, and every bounce that reaches the floor lands on white whose lobe reflects all of what
        /// arrives at any cosine and roughness, `F0 = F90 = 1`, its albedo `whole` by the compensation `1 / whole`:
        /// one, to the four roundings of the two, a part in 2^22, and the metal's diffuse nought. Both scenes place
        /// the specular map, the second on a quad over the sun's way down, so both run one kernel. Under a lobe of
        /// its own the metal floor sent back the sun's mirror image alone, which the eye's wall never meets. Over one
        /// bounce ray, whose landing is stored in the solid's place, and two, whose first is stored apart
        /// (`landingApart`).
        ///
        /// **And its diffuse half keeps what the lobe did not reflect**, `albedo * (1 - E) + E`: a white dielectric
        /// floor sends back what the white floor does too, `(1 - E) + E`, one to a rounding, at a mirror's roughness,
        /// a middling one and the roughest, and at every cosine the wall's bounces land at. Added whole to its
        /// albedo, the lobe sent back `1 + E`, four hundredths over what it met at the least.
        TEST_F(RtxVisibilityTest, aBouncesLandingTakesItsLobeAsDiffuse)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr std::array<std::uint8_t, 4> whiteTexel{ 255, 255, 255, 255 };
            using MapTexel = std::array<std::uint8_t, 4>;
            constexpr MapTexel metalTexel{ 255, 128, 255, 255 };
            const std::array<osg::Vec3f, 4> floorQuad{ osg::Vec3f(-400.0f, -400.0f, -100.0f),
                osg::Vec3f(400.0f, -400.0f, -100.0f), osg::Vec3f(400.0f, 0.0f, -100.0f),
                osg::Vec3f(-400.0f, 0.0f, -100.0f) };
            const std::array<osg::Vec3f, 4> asideQuad{ osg::Vec3f(-1.0f, 5000.0f, 5000.0f),
                osg::Vec3f(1.0f, 5000.0f, 5000.0f), osg::Vec3f(1.0f, 5000.0f, 5002.0f),
                osg::Vec3f(-1.0f, 5000.0f, 5002.0f) };

            // The wall's indirect light with `texel` as the scene's specular map, on the floor where `onFloor`.
            const auto indirectOver = [&](const MapTexel& texel, bool onFloor, std::uint32_t rays) {
                const std::array<TextureData, 2> textures{ describeTexel(whiteTexel, TextureIndex(0)),
                    describeTexel(texel, TextureIndex(1)) };
                SceneDesc scene(identities);
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("white.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("white_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                const auto place = [&](const std::array<osg::Vec3f, 4>& quad, const Material& material) {
                    scene.addInstance(MeshInstance{
                        .mMesh = Testing::addMesh(
                            scene, MeshArrays{ .mPositions = quad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                        .mMaterial = scene.addMaterial(material) });
                };
                place(sWallQuad, Material{ .mDiffuse = diffuse });
                place(
                    floorQuad, Material{ .mDiffuse = diffuse, .mSpecular = onFloor ? map : sNoRow, .mTwoSided = true });
                place(asideQuad, Material{ .mDiffuse = diffuse, .mSpecular = map, .mTwoSided = true });

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                Testing::unlit(camera);
                camera.mSun
                    = Shaders::sunSource(sunStandingAt(osg::DegreesToRadians(30.0f)), osg::Vec3f(2.0f, 2.0f, 2.0f));
                EXPECT_EQ(shoot(scene, textures, camera, size, { .mBounceRays = rays }).mHits, size * size)
                    << "the wall fills the frame";

                std::vector<float> indirect;
                mProbe.readChannel(Channel::Indirect, indirect);
                return indirect;
            };

            for (const std::uint32_t rays : { 1u, 2u })
            {
                const std::vector<float> white = indirectOver(metalTexel, false, rays);
                std::size_t landed = 0;
                for (std::size_t value = 0; value < white.size(); value += 4)
                    landed += white[value] > 0.0f ? 1 : 0;
                EXPECT_GT(landed, 0u) << "no bounce reached the floor lit, of " << rays << " bounce rays";

                // A metal at a middling roughness, and a dielectric at three: the map's red is its metalness and
                // its green its roughness.
                constexpr std::array<MapTexel, 4> maps{ metalTexel, MapTexel{ 0, 26, 255, 255 },
                    MapTexel{ 0, 128, 255, 255 }, MapTexel{ 0, 255, 255, 255 } };
                for (const MapTexel& map : maps)
                {
                    SCOPED_TRACE(testing::Message() << "metalness " << +map[0] << " roughness " << +map[1]);
                    const std::vector<float> mapped = indirectOver(map, true, rays);
                    ASSERT_EQ(mapped.size(), white.size());
                    for (std::size_t value = 0; value < white.size(); value += 4)
                        EXPECT_NEAR(mapped[value], white[value], white[value] * 0x1p-20f)
                            << "pixel " << value / 4 << " of " << rays << " bounce rays";
                }
            }
        }

        /// **A bounce's landing reads no normal map** (`NORMAL_MAP_UNREAD`), a reflection's as well: a white metal
        /// wall whose lobe is sharp reflects a white board behind the eye, lit by a lamp in front of it, and the
        /// board's normal map, which leans its normal along its tangent, moves nothing the wall's lobe brings back,
        /// to the bit, over one bounce ray and two, as the test above. Read where the eye looks, the map moves the
        /// board's normal.
        TEST_F(RtxVisibilityTest, aBouncesLandingReadsNoNormalMap)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr std::array<std::uint8_t, 4> whiteTexel{ 255, 255, 255, 255 };
            constexpr std::array<std::uint8_t, 4> mirrorTexel{ 255, 26, 255, 255 };
            constexpr std::array<std::uint8_t, 4> leaningTexel{ 191, 128, 221, 255 };
            const std::array<TextureData, 3> textures{ describeTexel(whiteTexel, TextureIndex(0)),
                describeTexel(mirrorTexel, TextureIndex(1)), describeTexel(leaningTexel, TextureIndex(2)) };
            const osg::Vec3f towardWall(0.0f, 1.0f, 0.0f);
            const std::array<osg::Vec3f, 4> boardNormals{ towardWall, towardWall, towardWall, towardWall };
            const osg::Vec4f tangent(1.0f, 0.0f, 0.0f, 1.0f);
            const std::array<osg::Vec4f, 4> boardTangents{ tangent, tangent, tangent, tangent };

            const auto shotOf = [&](bool mapped, const osg::Vec3f& target, Channel channel, std::uint32_t rays) {
                SceneDesc scene(identities);
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("white.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("white_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                const TextureIndex normalMap = scene.textures().add(
                    VFS::Path::NormalizedView("white_n.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(
                        scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                    .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map }) });
                scene.addInstance(MeshInstance{ .mMesh = Testing::addMesh(scene,
                                                    MeshArrays{ .mPositions = uprightQuadAt(400.0f, -300.0f),
                                                        .mNormals = boardNormals,
                                                        .mTexCoords = sQuadUv,
                                                        .mTangents = boardTangents,
                                                        .mIndices = sQuadIndices }),
                    .mMaterial = scene.addMaterial(
                        Material{ .mDiffuse = diffuse, .mNormal = mapped ? normalMap : sNoRow, .mTwoSided = true }) });
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(0.0f, -200.0f, 50.0f),
                    .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                    .mReach = 500.0f,
                });

                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(osg::Vec3f(0.0f, -100.0f, 0.0f), target, 60.0f, size, size, 10000.0f);
                Testing::unlit(camera);
                EXPECT_EQ(shoot(scene, textures, camera, size, { .mBounceRays = rays }).mHits, size * size)
                    << "a surface fills the frame";

                std::vector<float> values;
                mProbe.readChannel(channel, values);
                return values;
            };

            const osg::Vec3f wall(0.0f, 0.0f, 0.0f);
            for (const std::uint32_t rays : { 1u, 2u })
            {
                const std::vector<float> plain = shotOf(false, wall, Channel::Specular, rays);
                const std::vector<float> mapped = shotOf(true, wall, Channel::Specular, rays);
                EXPECT_EQ(mapped, plain) << "the board's normal map moved what the wall reflects of it, of " << rays
                                         << " bounce rays";
                EXPECT_GT(std::ranges::max(plain), 0.0f)
                    << "the wall reflected nothing, so its sameness says nothing, of " << rays << " bounce rays";
            }

            const osg::Vec3f board(0.0f, -300.0f, 0.0f);
            EXPECT_NE(shotOf(true, board, Channel::Surface, 1u), shotOf(false, board, Channel::Surface, 1u))
                << "the board's normal map was read nowhere, so it could move nothing";
        }

        /// A wall with a specular map reflects the lamp by the lobe the host evaluates, a dielectric keeps what
        /// the lobe did not take for its diffuse half, and a normal map turns both through the tangent frame
        /// the rasterizer builds. The lamp test's wall, lamp and camera, with a metal and roughness map on the
        /// wall and the sky black, so the centre pixel is the lamp's direct light alone: its irradiance square
        /// to the wall, `4000 * 3.99760e-4 = 1.59904`, through `brdf.h` at the pixel's own vectors (the eye
        /// along `(1, -1, 0) / √2`, the lamp along `(0, -1, 0)`). The base colour and the roughness are both a
        /// byte of 128, `0.501961`, read linearly as a data map is.
        ///
        /// The normal map is the frame's test: the mesh carries the tangent `(1, 0, 0)` with a handedness of
        /// one and the normal `(0, -1, 0)`, so the bitangent `cross(N, T) * w` is `(0, 0, 1)`, and a texel of
        /// `(191, 128, 221)` is the tangent-space normal `(0.498, 0.0039, 0.733)`, which leans the normal toward
        /// the eye's side of the wall. A frame built another way round (a bitangent flipped, a tangent read as
        /// the bitangent) leans it elsewhere and every term below moves with it.
        ///
        /// A vertex tint darkens both halves, and the reflectance's edge with it: a colour of `(0.25, 0.25, 1)`,
        /// at a brightness of one, tints by itself whatever share of its brightness is taken in (`tintOf`),
        /// which takes the dielectric's 4% to 1% in red and green and the edge, which green states for all three, to
        /// `50 * 0.01 = 0.5`; blue keeps 4%. A vertex normal leaning past the eye keeps its lobe, tilted toward the
        /// plane until it faces the eye at `SHADING_MIN_FACING`: a lobe dropped there leaves the diffuse half alone
        /// with no
        /// `(1 - F)` on it, and a door whose normals lean that way would show the curve where the lean crosses
        /// the eye as a hard edge.
        ///
        /// The device is held to the host's arithmetic to float rounding (the same scalar functions and table
        /// lookup, `SpecularAlbedo::at`), a lobe off by a factor being off by far more than a part in ten
        /// thousand; the surface views to the same inputs exactly: the mapped normal, painted roughness and
        /// reflectance.
        TEST_F(RtxVisibilityTest, aSpecularMapReflectsTheLampByTheHostsLobe)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            constexpr std::array<std::uint8_t, 4> sBaseTexel{ 128, 128, 128, 255 };
            constexpr std::array<std::uint8_t, 4> sLeaningTexel{ 191, 128, 221, 255 };
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const float irradiance = 4000.0f * 3.99760e-4f;
            const float base = 128.0f / 255.0f;
            const float roughness = 128.0f / 255.0f;
            const osg::Vec3f toEye = osg::Vec3f(1.0f, -1.0f, 0.0f) / std::numbers::sqrt2_v<float>;
            const osg::Vec3f toLamp(0.0f, -1.0f, 0.0f);
            const osg::Vec3f normal(0.0f, -1.0f, 0.0f);
            const osg::Vec3f tangent(1.0f, 0.0f, 0.0f);

            const std::array<osg::Vec4f, 4> tangents{ osg::Vec4f(tangent, 1.0f), osg::Vec4f(tangent, 1.0f),
                osg::Vec4f(tangent, 1.0f), osg::Vec4f(tangent, 1.0f) };

            const auto litAbout
                = [&](const osg::Vec3f& vertexNormal, std::uint8_t metal, bool leaning, SurfaceView show, float tint) {
                      const std::array<osg::Vec3f, 4> normals{ vertexNormal, vertexNormal, vertexNormal, vertexNormal };
                      const std::array<std::uint8_t, 4> mapTexel{ metal, 128, 255, 255 };
                      const std::array<TextureData, 3> textures{ describeTexel(sBaseTexel, TextureIndex(0)),
                          describeTexel(mapTexel, TextureIndex(1)), describeTexel(sLeaningTexel, TextureIndex(2)) };
                      const osg::Vec3f colour(tint, tint, 1.0f);
                      const std::array<osg::Vec3f, 4> colours{ colour, colour, colour, colour };

                      SceneDesc scene(identities);
                      const MeshIndex mesh = Testing::addMesh(scene,
                          MeshArrays{ .mPositions = sWallQuad,
                              .mNormals = normals,
                              .mTexCoords = sQuadUv,
                              .mColours = colours,
                              .mTangents = tangents,
                              .mIndices = sQuadIndices });
                      const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("base.dds"));
                      const TextureIndex map = scene.textures().add(
                          VFS::Path::NormalizedView("base_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                      const TextureIndex normalMap = scene.textures().add(
                          VFS::Path::NormalizedView("base_n.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
                      scene.addInstance(MeshInstance{ .mMesh = mesh,
                          .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse,
                              .mNormal = leaning ? normalMap : sNoRow,
                              .mSpecular = map,
                              .mVertexColour = VertexColour::Tint }) });
                      scene.addLight(Light{
                          .mPosition = osg::Vec3f(0.0f, -50.0f, 0.0f),
                          .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                          .mReach = 500.0f,
                      });

                      const Frame frame = shoot(scene, textures, camera, size, Shot{ .mShow = show });
                      EXPECT_GT(frame.mHits, 0u);
                      return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2));
                  };
            const auto lit = [&](std::uint8_t metal, bool leaning, SurfaceView show = SurfaceView::Shaded,
                                 float tint = 1.0f) { return litAbout(normal, metal, leaning, show, tint); };

            // The pixel on the host: the diffuse half about `shading` and the lobe about `facing`, at a
            // metalness of `metal` and a vertex tint of `tint`, both faded by what `shading`, mapped
            // over the vertex normal `base`, keeps of the lamp (`bumpShadowingAt`), and kept whole where
            // nothing is mapped.
            const auto expected = [&](const osg::Vec3f& vertex, const osg::Vec3f& shading, const osg::Vec3f& facing,
                                      float metal, float tint = 1.0f) {
                const float kept = shading == vertex
                    ? 1.0f
                    : Shaders::bumpShadowingAt(vertex * toLamp, Shaders::bumpTerminator(vertex * shading));
                osg::Vec3f halfway = toEye + toLamp;
                halfway.normalize();
                const float toLight = facing * toLamp;
                const float eyeCosine = facing * toEye;

                const float reflectance = (metal * base + (1.0f - metal) * Shaders::DIELECTRIC_F0) * tint;
                const float alpha = Shaders::ggxAlpha(roughness);
                const osg::Vec2f table = specularAlbedoAt(eyeCosine, roughness);
                const float fresnel = Shaders::fresnelSchlick(
                    reflectance, Shaders::specularEdge(reflectance), Shaders::schlickWeight(toEye * halfway));
                const float lobe = fresnel * Shaders::specularCompensation(reflectance, table.y())
                    * Shaders::ggxDistribution(alpha, facing * halfway)
                    * Shaders::smithVisibility(alpha, eyeCosine, toLight) * toLight;
                const float scattered
                    = (1.0f - metal) * base * tint * (shading * toLamp) * Shaders::INV_PI * (1.0f - fresnel);

                return irradiance * (scattered + lobe) * kept;
            };

            // A metal: no diffuse half at all, and the base colour is the reflectance.
            const float metal = expected(normal, normal, normal, 1.0f);
            EXPECT_NEAR(lit(255, false).x(), metal, metal * 1e-4f) << "a metal";

            // A dielectric: the base colour scatters what the lobe's Fresnel term did not take, and
            // the lobe reflects 4% and climbing.
            const float dielectric = expected(normal, normal, normal, 0.0f);
            EXPECT_NEAR(lit(0, false).x(), dielectric, dielectric * 1e-4f) << "a dielectric";

            const float tinted = expected(normal, normal, normal, 0.0f, 0.25f);
            EXPECT_NEAR(lit(0, false, SurfaceView::Shaded, 0.25f).x(), tinted, tinted * 1e-4f) << "a tinted dielectric";
            EXPECT_EQ(lit(0, false, SurfaceView::Specular, 0.25f), osg::Vec3f(0.01f, 0.01f, 0.04f))
                << "the tint on the reflectance";

            // The lobe's light is divided by its albedo held at `SPECULAR_ALBEDO_FLOOR` from below: the
            // dielectric's own at the eye's 45°, and a hue of a twentieth in red and green, which takes their
            // reflectance to 0.2% and their albedo under the floor, held at the floor. Blue keeps 4% under
            // green's edge. To the shared exponent's nine-bit mantissa that `specularModulation` rounds to,
            // `2^-9` of the brightest channel (which sets the exponent the others share), and the host's 1e-4.
            const auto albedoOf = [&](float reflectance, float green) {
                const osg::Vec2f table = specularAlbedoAt(normal * toEye, roughness);
                return Shaders::specularAlbedoOf(reflectance, Shaders::specularEdge(green), table.x(), table.y())
                    * Shaders::specularCompensation(reflectance, table.y());
            };
            const float dielectricF0 = Shaders::DIELECTRIC_F0;
            const float clear = albedoOf(dielectricF0, dielectricF0);
            ASSERT_GT(clear, Shaders::SPECULAR_ALBEDO_FLOOR);
            ASSERT_LT(albedoOf(dielectricF0 * 0.05f, dielectricF0 * 0.05f), Shaders::SPECULAR_ALBEDO_FLOOR);
            for (const auto& [tint, wanted] :
                { std::pair{ 1.0f, clear }, std::pair{ 0.05f, Shaders::SPECULAR_ALBEDO_FLOOR } })
            {
                lit(0, false, SurfaceView::Shaded, tint);
                std::vector<float> modulation;
                mProbe.readChannel(Channel::SpecularAlbedo, modulation);
                const float blue
                    = std::max(albedoOf(dielectricF0, dielectricF0 * tint), Shaders::SPECULAR_ALBEDO_FLOOR);
                const std::array<float, 3> held{ wanted, wanted, blue };
                const float brightest = std::max(wanted, blue);
                for (std::size_t channel = 0; channel < 3; ++channel)
                    EXPECT_NEAR(modulation[centre + channel], held[channel], brightest * (0x1p-9f + 1e-4f))
                        << "a hue of " << tint << " in red and green, channel " << channel;
            }

            // **A scene that wears no map leaves the lobe's channels holding no lobe**, though the
            // frame before wrote one at the floor: neither is stored, and both hold what a trace stores
            // where there is no lobe — nought light at `SPECULAR_NO_LOBE`, and an albedo of one.
            {
                SceneDesc plain(identities);
                plain.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(plain, MeshArrays{ .mPositions = sWallQuad, .mIndices = sQuadIndices }),
                    .mMaterial = plain.addMaterial(Material{}) });
                shoot(plain, {}, camera, size);

                std::vector<float> modulation;
                mProbe.readChannel(Channel::SpecularAlbedo, modulation);
                std::vector<float> lobe;
                mProbe.readChannel(Channel::Specular, lobe);
                ASSERT_EQ(lobe.size(), modulation.size());
                for (std::size_t value = 0; value < lobe.size(); value += 4)
                {
                    ASSERT_EQ(osg::Vec4f(modulation[value], modulation[value + 1], modulation[value + 2],
                                  modulation[value + 3]),
                        osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f))
                        << "pixel " << value / 4 << " of a scene with no map";
                    ASSERT_EQ(osg::Vec4f(lobe[value], lobe[value + 1], lobe[value + 2], lobe[value + 3]),
                        osg::Vec4f(0.0f, 0.0f, 0.0f, Shaders::SPECULAR_NO_LOBE))
                        << "pixel " << value / 4 << " of a scene with no map";
                }
            }

            // The same through the leaning map, decoded as `2 * byte / 255 - 1`.
            const osg::Vec3f painted(
                2.0f * 191.0f / 255.0f - 1.0f, 2.0f * 128.0f / 255.0f - 1.0f, 2.0f * 221.0f / 255.0f - 1.0f);
            osg::Vec3f mapped = tangent * painted.x() + (normal ^ tangent) * painted.y() + normal * painted.z();
            mapped.normalize();
            const float leaning = expected(normal, mapped, mapped, 0.0f);
            EXPECT_NEAR(lit(0, true).x(), leaning, leaning * 1e-4f) << "through the leaning map";
            EXPECT_GT(std::abs(leaning - dielectric), dielectric * 1e-2f) << "a map that leans nothing";

            // A vertex normal leaning past the eye, and `facingRay`'s blend toward the plane solved on the host:
            //   away    = (-0.8, -0.6, 0), which faces the eye at (-0.8 + 0.6) / √2 = -0.141421
            //   blend   = (0.03 + 0.141421) / (0.707107 + 0.141421)              =  0.202020
            //   facing  = normalize((1 - blend) away + blend (0, -1, 0))
            // where the blend faces the eye at 0.03 exactly, and 0.032144 once it is a unit again. The diffuse
            // half keeps the vertex normal, and its cosine of 0.6 to the lamp.
            const osg::Vec3f away(-0.8f, -0.6f, 0.0f);
            const float blend = (0.03f - away * toEye) / (normal * toEye - away * toEye);
            osg::Vec3f facing = away * (1.0f - blend) + normal * blend;
            ASSERT_NEAR(facing * toEye, 0.03f, 1e-6f);
            facing.normalize();
            const float leaned = expected(away, away, facing, 0.0f);
            EXPECT_NEAR(litAbout(away, 0, false, SurfaceView::Shaded, 1.0f).x(), leaned, leaned * 1e-4f)
                << "a vertex normal leaning past the eye";
            const float dropped = irradiance * base * (away * toLamp) * Shaders::INV_PI;
            EXPECT_GT(std::abs(leaned - dropped), dropped * 1e-2f) << "a kept lobe that adds nothing";

            // And the views of the same inputs: the mapped normal as `0.5 + 0.5 n`, the painted
            // roughness, and the reflectance of a metal, which is its base colour.
            const osg::Vec3f shownNormal = lit(0, true, SurfaceView::Normal);
            const osg::Vec3f wantedNormal = mapped * 0.5f + osg::Vec3f(0.5f, 0.5f, 0.5f);
            for (std::int32_t axis = 0; axis < 3; ++axis)
                EXPECT_NEAR(shownNormal[axis], wantedNormal[axis], 1e-5f) << axis;
            EXPECT_EQ(lit(0, false, SurfaceView::Roughness), osg::Vec3f(roughness, roughness, roughness));
            EXPECT_EQ(lit(255, false, SurfaceView::Specular), osg::Vec3f(base, base, base));
        }

        /// A glossy surface that turns under a pixel is as rough as the turns it averages. The wall's corner
        /// normals are `(k x, -1, k z)`, one length at every corner, so the normal the hit interpolates is
        /// `(0, -1, 0)` at the middle of the frame and turns by exactly `k` a unit along both of the wall's
        /// axes there. The wall is twenty units across, its corners three units long at the most: the mesh
        /// stores them as directions (`Shaders::packNormal`), whose steps move each by up to 1.3e-4, and the
        /// middle's normal is the corners' small `-1` part over their length, so a longer corner (the 400-unit
        /// wall's 57) makes that step a twentyfold larger share of the turn and moves the roughness past the
        /// tolerance. The eye a hundred units off looks at it square on, so the footprint is a circle
        /// `w = 100 · spread` across, and a point spread evenly over it sees slopes of `w² / 16 · k²` along
        /// each axis: `w² k² / 8` of variance over both, which `widenedRoughness` adds to the painted `alpha²`.
        /// A wall that does not turn keeps the map's roughness to the bit.
        TEST_F(RtxVisibilityTest, aGlossySurfaceThatTurnsUnderAPixelIsAsRoughAsTheTurnsItAverages)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float distance = 100.0f;
            constexpr float painted = 128.0f / 255.0f;
            constexpr std::array<std::uint8_t, 4> baseTexel{ 128, 128, 128, 255 };
            constexpr std::array<std::uint8_t, 4> mapTexel{ 0, 128, 255, 255 };
            const std::array<TextureData, 2> textures{ describeTexel(baseTexel, TextureIndex(0)),
                describeTexel(mapTexel, TextureIndex(1)) };

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -distance, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto roughnessUnder = [&](float turn) {
                const std::array<osg::Vec3f, 4> wall = uprightQuadAt(10.0f, 0.0f);
                std::array<osg::Vec3f, 4> normals;
                for (std::size_t at = 0; at < normals.size(); ++at)
                    normals[at] = osg::Vec3f(turn * wall[at].x(), -1.0f, turn * wall[at].z());

                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{
                        .mPositions = wall, .mNormals = normals, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("base.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("base_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                scene.addInstance(MeshInstance{
                    .mMesh = mesh, .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map }) });

                const Frame frame = shoot(scene, textures, camera, size, Shot{ .mShow = SurfaceView::Roughness });
                return frame.at(centre);
            };

            const float footprint = distance * camera.mEyes.mWorld.mSpreadAngle;
            for (const float turn : { 0.1f, 0.2f })
                EXPECT_NEAR(roughnessUnder(turn),
                    Shaders::widenedRoughness(painted, footprint * footprint * turn * turn / 8.0f), 1e-4f)
                    << "turning " << turn << " a unit, under a footprint " << footprint << " across";

            EXPECT_EQ(roughnessUnder(0.0f), painted) << "a wall that does not turn";
            EXPECT_GT(roughnessUnder(0.2f), roughnessUnder(0.1f) + 0.01f) << "the more it turns, the rougher";
        }

        /// A glossy surface is as rough as its normal map's level has lost, where the trace reads the map at a
        /// level that averages its normals. The map is two texels square, leaning forty-five degrees one way
        /// and the other in bytes that mirror each other, so its second level is their mean, a loss of a half:
        /// the byte of 221 `RtxNormalSpreadPassTest` works out, a lost roughness of `221 / 255`. A cone read
        /// eight levels past the map's finest takes all of it, `widenedRoughness(0.502, (221 / 255)⁴)`, and one
        /// read eight levels short of it none. The wall is flat, so its bend loses nothing to add to either.
        TEST_F(RtxVisibilityTest, aGlossySurfaceIsAsRoughAsItsNormalMapsLevelHasLost)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float painted = 128.0f / 255.0f;
            constexpr std::array<std::uint8_t, 4> baseTexel{ 128, 128, 128, 255 };
            constexpr std::array<std::uint8_t, 4> mapTexel{ 0, 128, 255, 255 };
            constexpr std::array<std::uint8_t, 16> leaning{ 218, 128, 218, 255, 37, 128, 218, 255, 37, 128, 218, 255,
                218, 128, 218, 255 };

            TestTexture relief;
            paintFlat(relief, 2, leaning, "leaning");
            relief.mData.mSlot = TextureIndex(2);
            const std::array<TextureData, 3> textures{ describeTexel(baseTexel, TextureIndex(0)),
                describeTexel(mapTexel, TextureIndex(1)), relief.mData };

            const osg::Vec3f normal(0.0f, -1.0f, 0.0f);
            const std::array<osg::Vec3f, 4> normals{ normal, normal, normal, normal };
            const osg::Vec4f tangent(1.0f, 0.0f, 0.0f, 1.0f);
            const std::array<osg::Vec4f, 4> tangents{ tangent, tangent, tangent, tangent };

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(scene,
                MeshArrays{ .mPositions = sWallQuad,
                    .mNormals = normals,
                    .mTexCoords = sQuadUv,
                    .mTangents = tangents,
                    .mIndices = sQuadIndices });
            const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("base.dds"));
            const TextureIndex map = scene.textures().add(
                VFS::Path::NormalizedView("base_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
            const TextureIndex normalMap = scene.textures().add(
                VFS::Path::NormalizedView("leaning_n.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
            scene.addInstance(MeshInstance{ .mMesh = mesh,
                .mMaterial
                = scene.addMaterial(Material{ .mDiffuse = diffuse, .mNormal = normalMap, .mSpecular = map }) });

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            const auto roughnessAt = [&](float levels) {
                return shoot(
                    scene, textures, camera, size, Shot{ .mLevelEpsilon = levels, .mShow = SurfaceView::Roughness })
                    .at(centre);
            };

            const float lost = 221.0f / 255.0f;
            EXPECT_NEAR(roughnessAt(8.0f), Shaders::widenedRoughness(painted, lost * lost * lost * lost), 1e-4f)
                << "read past the map's finest level";
            EXPECT_EQ(roughnessAt(-8.0f), painted) << "and at it, where nothing is averaged";
        }

        /// A grazing normal-mapped surface loses what its anisotropic read averages, and no more. The wall of
        /// the test above, turned forty-five degrees about the eye's line: its footprint is as wide as before
        /// across and `1 / cos 45° = √2` as long along, so the long axis reads `log2 √2 = 0.5` of a level
        /// coarser than square on. A read along the footprint averages the long axis by the short one, a box
        /// of the same area half a `log2` finer, so sixteen taps lose a quarter of a level more than square on
        /// and one tap, which reads at the long axis, half.
        ///
        /// Read back through the roughness view: with the loss rising from nought to all of `lost = 221 / 255`
        /// over the map's first level, `R⁴ = painted⁴ + (lost · level)⁴`, so the level is
        /// `(R⁴ - painted⁴)^(1/4) / lost`. The epsilon stands the square-on read a quarter of a level in, so
        /// every read lands inside the first level.
        TEST_F(RtxVisibilityTest, aGrazingNormalMappedSurfaceLosesWhatItsAnisotropicReadAverages)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float painted = 128.0f / 255.0f;
            constexpr float lost = 221.0f / 255.0f;
            constexpr std::array<std::uint8_t, 4> baseTexel{ 128, 128, 128, 255 };
            constexpr std::array<std::uint8_t, 4> mapTexel{ 0, 128, 255, 255 };
            constexpr std::array<std::uint8_t, 16> leaning{ 218, 128, 218, 255, 37, 128, 218, 255, 37, 128, 218, 255,
                218, 128, 218, 255 };

            TestTexture relief;
            paintFlat(relief, 2, leaning, "leaning");
            relief.mData.mSlot = TextureIndex(2);
            const std::array<TextureData, 3> textures{ describeTexel(baseTexel, TextureIndex(0)),
                describeTexel(mapTexel, TextureIndex(1)), relief.mData };

            const auto wallTurnedBy = [&](float degrees) {
                const osg::Matrixf turn = osg::Matrixf::rotate(osg::DegreesToRadians(degrees), osg::Vec3f(0, 0, 1));
                std::array<osg::Vec3f, 4> positions;
                for (std::size_t at = 0; at < positions.size(); ++at)
                    positions[at] = sWallQuad[at] * turn;
                const osg::Vec3f normal = osg::Vec3f(0.0f, -1.0f, 0.0f) * turn;
                const osg::Vec3f across = osg::Vec3f(1.0f, 0.0f, 0.0f) * turn;
                const std::array<osg::Vec3f, 4> normals{ normal, normal, normal, normal };
                const osg::Vec4f tangent(across, 1.0f);
                const std::array<osg::Vec4f, 4> tangents{ tangent, tangent, tangent, tangent };

                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = positions,
                        .mNormals = normals,
                        .mTexCoords = sQuadUv,
                        .mTangents = tangents,
                        .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("base.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("base_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                const TextureIndex normalMap = scene.textures().add(
                    VFS::Path::NormalizedView("leaning_n.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
                scene.addInstance(MeshInstance{ .mMesh = mesh,
                    .mMaterial
                    = scene.addMaterial(Material{ .mDiffuse = diffuse, .mNormal = normalMap, .mSpecular = map }) });
                return scene;
            };

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            const auto levelRead = [&](float degrees, float epsilon, std::uint32_t anisotropy) {
                const float shown = shoot(wallTurnedBy(degrees), textures, camera, size,
                    Shot{ .mLevelEpsilon = epsilon, .mShow = SurfaceView::Roughness, .mAnisotropy = anisotropy })
                                        .at(centre);
                const float squared = painted * painted;
                return std::pow(std::max(shown * shown * shown * shown - squared * squared, 0.0f), 0.25f) / lost;
            };

            // Where square on reads with no epsilon, found where a step of the epsilon lands inside
            // the first level: below it the loss is nought, and past it all.
            float inside = std::numeric_limits<float>::quiet_NaN();
            for (std::int32_t half = -24; half <= 24 && std::isnan(inside); ++half)
            {
                const float step = static_cast<float>(half) / 2.0f;
                if (const float level = levelRead(0.0f, step, 16); level > 0.05f && level < 0.95f)
                    inside = level - step;
            }
            ASSERT_FALSE(std::isnan(inside)) << "no epsilon put the read inside the map's first level";

            const float epsilon = 0.25f - inside;
            ASSERT_NEAR(levelRead(0.0f, epsilon, 16), 0.25f, 1e-3f) << "the square-on read is not where it was put";
            EXPECT_NEAR(levelRead(0.0f, epsilon, 1), 0.25f, 1e-3f) << "square on, the taps change nothing";
            EXPECT_NEAR(levelRead(45.0f, epsilon, 1), 0.75f, 2e-3f) << "one tap reads at the long axis";
            EXPECT_NEAR(levelRead(45.0f, epsilon, 16), 0.5f, 2e-3f) << "sixteen read the area they average";
        }

        /// A map that stands in is read as no map, in every role an object's map has: a normal map, a specular
        /// map, a dark map, an emissive map and an environment sheet. The slot is described as the stand-in, as
        /// the builder describes a file that does not read and as the backend stands a texture it has no room
        /// for, and the lit wall of the test above is then the same pixel as with no map at all, to the bit; a
        /// real map in the same slot moves the pixel, which says each role reaches it.
        ///
        /// A second wall wears a specular map in every render, so every render runs the variant with the maps
        /// compiled in and the renders differ by the slot alone. It stands a thousand units behind the first,
        /// where no ray the pixel sends can reach: the bounce leaves the front face, and the lamp and the eye
        /// are on that side too.
        TEST_F(RtxVisibilityTest, aMapThatStandsInIsReadAsNoMap)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            constexpr std::array<std::uint8_t, 4> sBaseTexel{ 128, 128, 128, 255 };
            constexpr std::array<std::uint8_t, 4> sMapTexel{ 64, 96, 160, 255 };
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const osg::Vec3f normal(0.0f, -1.0f, 0.0f);
            const osg::Vec4f tangent(1.0f, 0.0f, 0.0f, 1.0f);
            const std::array<osg::Vec3f, 4> normals{ normal, normal, normal, normal };
            const std::array<osg::Vec4f, 4> tangents{ tangent, tangent, tangent, tangent };

            enum class Role
            {
                Normal,
                Specular,
                Dark,
                Emissive,
                Environment,
            };
            enum class Held
            {
                Nothing,
                StandIn,
                Map,
            };

            const auto lit = [&](Role role, Held held) {
                std::array<TextureData, 3> textures{ describeTexel(sBaseTexel, TextureIndex(0)),
                    describeTexel(sMapTexel, TextureIndex(1)), describeTexel(sMapTexel, TextureIndex(2)) };
                if (held == Held::StandIn)
                    textures[1].mSource = TextureSource::StandIn;

                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mNormals = normals,
                        .mTexCoords = sQuadUv,
                        .mTangents = tangents,
                        .mIndices = sQuadIndices });
                const TextureEncoding encoding = role == Role::Normal ? TextureEncoding::Normal
                    : role == Role::Specular                          ? TextureEncoding::Data
                                                                      : TextureEncoding::Colour;
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("base.dds"));
                const TextureIndex map
                    = scene.textures().add(VFS::Path::NormalizedView("map.dds"), TextureWrap::Repeat, encoding);
                const TextureIndex behind = scene.textures().add(
                    VFS::Path::NormalizedView("behind_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);

                Material material{ .mDiffuse = diffuse };
                const TextureIndex named = held == Held::Nothing ? TextureIndex(sNoRow) : map;
                switch (role)
                {
                    case Role::Normal:
                        material.mNormal = named;
                        break;
                    case Role::Specular:
                        material.mSpecular = named;
                        break;
                    case Role::Dark:
                        material.mDark = named;
                        break;
                    case Role::Emissive:
                        material.mEmissive = named;
                        break;
                    case Role::Environment:
                        material.mEnvironment = named;
                        break;
                }

                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = scene.addMaterial(material) });
                scene.addInstance(
                    MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::translate(0.0f, 1000.0f, 0.0f)),
                        .mMesh = mesh,
                        .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = behind }) });
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(0.0f, -50.0f, 0.0f),
                    .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                    .mReach = 500.0f,
                });

                const Frame frame = shoot(scene, textures, camera, size);
                EXPECT_GT(frame.mHits, 0u);
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2));
            };

            for (const auto& [role, name] :
                { std::pair(Role::Normal, "a normal map"), std::pair(Role::Specular, "a specular map"),
                    std::pair(Role::Dark, "a dark map"), std::pair(Role::Emissive, "an emissive map"),
                    std::pair(Role::Environment, "an environment sheet") })
            {
                const osg::Vec3f none = lit(role, Held::Nothing);
                EXPECT_EQ(lit(role, Held::StandIn), none) << name << " that stands in";
                EXPECT_NE(lit(role, Held::Map), none) << name << " held moves nothing, so this proves nothing";
            }
        }

        /// The wall of the specular test, facing the eye along `-Y`: a grey metal at half roughness, whose lobe is all
        /// it returns. Pinned: its textures point into it.
        struct SpecularWall
        {
            SpecularWall()
            {
                const osg::Vec4f tangent(1.0f, 0.0f, 0.0f, 1.0f);
                const std::array normals{ sNormal, sNormal, sNormal, sNormal };
                const std::array tangents{ tangent, tangent, tangent, tangent };
                const MeshIndex mesh = Testing::addMesh(mScene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mNormals = normals,
                        .mTexCoords = sQuadUv,
                        .mTangents = tangents,
                        .mIndices = sQuadIndices });
                const TextureIndex diffuse = mScene.textures().add(VFS::Path::NormalizedView("base.dds"));
                const TextureIndex map = mScene.textures().add(
                    VFS::Path::NormalizedView("base_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                mScene.addInstance(MeshInstance{ .mMesh = mesh,
                    .mMaterial = mScene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map }) });
            }

            SpecularWall(const SpecularWall&) = delete;
            SpecularWall& operator=(const SpecularWall&) = delete;
            ~SpecularWall() = default;

            static inline const osg::Vec3f sNormal{ 0.0f, -1.0f, 0.0f };

            std::array<std::uint8_t, 4> mBaseTexel{ 128, 128, 128, 255 };
            std::array<std::uint8_t, 4> mMetalTexel{ 255, 128, 255, 255 };
            std::array<TextureData, 2> mTextures{ describeTexel(mBaseTexel, TextureIndex(0)),
                describeTexel(mMetalTexel, TextureIndex(1)) };
            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities };
        };

        /// A glossy surface holds its lamps by what they send back through the lobe, and a grey metal under two
        /// lamps is then sampled with no variance at all: its lobe is all it returns, so a lamp's weight is its
        /// term and whichever lamp is held the estimate is the two lobes summed. One frame is the host's sum,
        /// to float rounding.
        ///
        /// The wall, camera and metal of the specular test and two lamps fifty units from the middle of the
        /// wall, each delivering that test's `1.59904` square to its direction: one along `(0, -1, 0)` and one
        /// along `(-0.6, -0.8, 0)`, nearer the eye's mirror direction. Weighed by the diffuse cosine instead, a
        /// frame holding either is that lamp's lobe times `1.8` over its own cosine, which is the sum only where
        /// the second lamp's lobe is 0.8 of the first's, and at these directions it is more than the first's.
        TEST_F(RtxVisibilityTest, aMetalHoldsTheLampsItsLobeReturnsAndIsSampledWithNoNoise)
        {
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            SpecularWall wall;

            const osg::Vec3f toFirst(0.0f, -1.0f, 0.0f);
            const osg::Vec3f toSecond(-0.6f, -0.8f, 0.0f);
            for (const osg::Vec3f& towards : { toFirst, toSecond })
                wall.mScene.addLight(Light{
                    .mPosition = towards * 50.0f,
                    .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                    .mReach = 500.0f,
                });

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const float irradiance = 4000.0f * 3.99760e-4f;
            const float reflectance = 128.0f / 255.0f;
            const float roughness = 128.0f / 255.0f;
            const osg::Vec3f toEye = osg::Vec3f(1.0f, -1.0f, 0.0f) / std::numbers::sqrt2_v<float>;
            const auto lobe = [&](const osg::Vec3f& toLamp) {
                osg::Vec3f halfway = toEye + toLamp;
                halfway.normalize();
                const float toLight = SpecularWall::sNormal * toLamp;
                const float eyeCosine = SpecularWall::sNormal * toEye;
                const float alpha = Shaders::ggxAlpha(roughness);
                const osg::Vec2f table = specularAlbedoAt(eyeCosine, roughness);
                const float fresnel = Shaders::fresnelSchlick(
                    reflectance, Shaders::specularEdge(reflectance), Shaders::schlickWeight(toEye * halfway));
                return irradiance * fresnel * Shaders::specularCompensation(reflectance, table.y())
                    * Shaders::ggxDistribution(alpha, SpecularWall::sNormal * halfway)
                    * Shaders::smithVisibility(alpha, eyeCosine, toLight) * toLight;
            };

            const float first = lobe(toFirst);
            const float second = lobe(toSecond);
            ASSERT_GT(second, 0.8f * first) << "the directions no longer tell the two targets apart";

            const Frame frame = shoot(wall.mScene, wall.mTextures, camera, size);
            EXPECT_GT(frame.mHits, 0u);
            EXPECT_NEAR(frame.at(centre), first + second, (first + second) * 1e-4f);
        }

        /// The same for the sky: a metal holds the source its lobe returns, and one frame is the host's sum.
        /// The wall, metal and camera of the test above with no lamp and the sky black: the sun along
        /// `(0, -1, 0)` at an irradiance of 2 and Masser along `(-0.6, -0.8, 0)` at 0.5. The sky's pick weighs
        /// a glossy surface by its lobe, as the lamps' does (`surfaceCandidate`), so whichever source a pixel
        /// draws is divided by the chance its own lobe gave it and the estimate is the two lobes summed.
        /// Weighed by the cosine and the irradiance, a frame holding the sun would give `2.4 / 2` of its lobe
        /// and one holding the moon `2.4 / 0.4` of hers: the sum only where the moon's lobe is a fifth of the
        /// sun's.
        ///
        /// Each lobe at its disc's representative point (`reflectionAt`): the mirror direction of the eye's
        /// ray, `(-1, -1, 0) / sqrt 2`, stands 45 degrees off the sun and 8 off Masser, so each is taken at its
        /// disc's rim toward it (the sun's real half angle, Masser's 0.05) and scaled by `(α / α′)²`,
        /// `α′ = α + sine / 3`.
        TEST_F(RtxVisibilityTest, aMetalHoldsTheSkySourceItsLobeReturnsAndIsSampledWithNoNoise)
        {
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            SpecularWall wall;

            const osg::Vec3f toSun(0.0f, -1.0f, 0.0f);
            const osg::Vec3f toMoon(-0.6f, -0.8f, 0.0f);
            constexpr float sunlight = 2.0f;
            constexpr float moonlight = 0.5f;

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun = Shaders::sunSource(toSun, osg::Vec3f(sunlight, sunlight, sunlight));
            camera.mMoons[0].mSource = Shaders::skySource(toMoon, osg::Vec3f(moonlight, moonlight, moonlight), 0.05f);
            camera.mMoons[0].mRight = osg::Vec3f(0.0f, 0.0f, 1.0f);
            camera.mMoons[0].mUp = osg::Vec3f(1.0f, 0.0f, 0.0f);
            camera.mMoons[0].mColour = osg::Vec3f(1.0f, 1.0f, 1.0f);
            camera.mMoons[0].mAlpha = 1.0f;
            camera.mMoons[0].mFace = Shaders::NO_TEXTURE;

            const float reflectance = 128.0f / 255.0f;
            const float roughness = 128.0f / 255.0f;
            const osg::Vec3f toEye = osg::Vec3f(1.0f, -1.0f, 0.0f) / std::numbers::sqrt2_v<float>;
            const osg::Vec3f mirror = SpecularWall::sNormal * (2.0f * (SpecularWall::sNormal * toEye)) - toEye;
            const auto lobe = [&](const osg::Vec3f& toCentre, float irradiance, float sine) {
                const float cosine = std::sqrt(1.0f - sine * sine);
                const float along = mirror * toCentre;
                osg::Vec3f across = mirror - toCentre * along;
                across.normalize();
                const osg::Vec3f toLight = along >= cosine ? mirror : toCentre * cosine + across * sine;
                const float widened = Shaders::ggxAlpha(roughness) + sine / 3.0f;
                const float normalisation
                    = (Shaders::ggxAlpha(roughness) / widened) * (Shaders::ggxAlpha(roughness) / widened);
                osg::Vec3f halfway = toEye + toLight;
                halfway.normalize();
                const float toLightCosine = SpecularWall::sNormal * toLight;
                const float eyeCosine = SpecularWall::sNormal * toEye;
                const float alpha = Shaders::ggxAlpha(roughness);
                const osg::Vec2f table = specularAlbedoAt(eyeCosine, roughness);
                const float fresnel = Shaders::fresnelSchlick(
                    reflectance, Shaders::specularEdge(reflectance), Shaders::schlickWeight(toEye * halfway));
                return irradiance * fresnel * Shaders::specularCompensation(reflectance, table.y())
                    * Shaders::ggxDistribution(alpha, SpecularWall::sNormal * halfway)
                    * Shaders::smithVisibility(alpha, eyeCosine, toLightCosine) * toLightCosine * normalisation;
            };

            const float sun = lobe(toSun, sunlight, std::sin(Shaders::SUN_ANGULAR_RADIUS));
            const float moon = lobe(toMoon, moonlight, std::sin(0.05f));
            ASSERT_GT(std::abs(moon / sun - 0.2f), 0.05f) << "the directions no longer tell the two targets apart";

            const Frame frame = shoot(wall.mScene, wall.mTextures, camera, size);
            EXPECT_GT(frame.mHits, 0u);
            EXPECT_NEAR(frame.at(centre), sun + moon, (sun + moon) * 1e-4f);
        }

        /// A metal's bounce that escapes finds the sky a mirror shows, and not the sky a hemisphere gathers:
        /// the fill is light the weather says a night has and nothing draws, so an eye looking into a polished
        /// surface must not find it, any more than one looking up does. The water's reflection reads the sky
        /// as seen, and a metal reading `skyGlow` would show a pond and a polished plate two skies.
        ///
        /// The metal wall of the test above under a black sky with no sun and no moon and only a fill: the
        /// metal has no diffuse half for the fill to reach and its lobe finds a sky of nothing, so the pixel is
        /// black to the bit. The same wall under a sky with no fill is what it is measured against.
        TEST_F(RtxVisibilityTest, aMetalsReflectionFindsTheSkyAnEyeSeesAndNotTheFill)
        {
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            SpecularWall wall;

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();
            camera.mSun.mIrradiance = osg::Vec3f();
            camera.mAmbient = osg::Vec3f();
            camera.mAmbientFromSky = 1.0f;
            camera.mSkyFill = osg::Vec3f(1.0f, 1.0f, 1.0f);

            const Frame frame = shoot(wall.mScene, wall.mTextures, camera, size, { .mFrames = 16 });
            EXPECT_GT(frame.mHits, 0u);
            EXPECT_EQ(frame.at(centre), 0.0f) << "a polished metal found the fill";
        }

        /// Which side of a surface the light may come from is the triangle's plane's answer, and a vertex
        /// normal that disagrees does not get to overrule it. Morrowind's vertex normals point clean through
        /// their own triangles (a stretch of the Seyda Neen customs office floor interpolates to one aimed at
        /// the ground on a quad whose plane is level to a hundredth), and a normal merely turned to face the
        /// ray is left pointing down there, because at a shallow enough view it already faces the eye. A floor
        /// with its normal under it drops every lamp overhead on the cosine and sends its bounce into itself,
        /// a black band that slides about as the camera moves.
        ///
        /// The wall is met at fourteen degrees to its own plane: the camera stands at `(200, -50, 0)`, so the
        /// ray travels `(-0.970, 0.243, 0)` and a normal of `(0.6, 0.8, 0)`, pointing through the wall away
        /// from the lamp, still meets it at `-0.388` and passes for facing it. Three renders, with the
        /// arithmetic the lamp test's falloff times a cosine:
        ///
        ///   falloff  = (1 - (50 / 500)^4)^2 / (50^2 + 1)      = 3.99760e-4
        ///   plane    = 4000 * 0.5 * 1.0 * falloff / pi        = 0.254491 -> 138 of 255
        ///   tilted   = 4000 * 0.5 * 0.8 * falloff / pi        = 0.203593 -> 125 of 255
        ///
        /// The tilted normal is used (125 is its own cosine of 0.8, not the plane's) and only which side it
        /// sits on is taken from the plane; turned to face the ray it would meet the lamp at minus 0.8 and
        /// the pixel would be black.
        TEST_F(RtxVisibilityTest, aVertexNormalMayTiltAShadingModelButNotChooseWhichSideIsLit)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            // Fourteen degrees off the wall's own plane, and the centre ray lands exactly on the
            // origin — so the cosines below are the shading normal's and nothing else's.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(200.0f, -50.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSkyHorizon = osg::Vec3f();
            camera.mSkyZenith = osg::Vec3f();

            const Light lamp{
                .mPosition = osg::Vec3f(0.0f, -50.0f, 0.0f),
                .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                .mReach = 500.0f,
            };

            const auto render = [&](std::span<const osg::Vec3f> normals) {
                SceneDesc scene(identities);
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(
                        scene, MeshArrays{ .mPositions = sWallQuad, .mNormals = normals, .mIndices = sQuadIndices }),
                    .mMaterial = addGrey(scene) });
                scene.addLight(lamp);

                const Frame frame = shoot(scene, {}, camera, size);
                EXPECT_GT(frame.mHits, 0u);
                return frame.byte(centre);
            };

            // No vertex normals at all, so the plane is the whole answer and meets the lamp square.
            EXPECT_EQ(render({}), 138) << "the plane alone";

            // The same quad with a normal tilted through it, which is the case that was black.
            const osg::Vec3f through(0.6f, 0.8f, 0.0f);
            const std::array tilted{ through, through, through, through };
            EXPECT_EQ(render(tilted), 125) << "a normal authored through its own triangle still lights this side";

            // **And the authored side carries no meaning**, which is what makes the plane the only
            // thing deciding: negating every vertex normal is the same surface and has to be the
            // same pixel, to the byte.
            const std::array flipped{ -through, -through, -through, -through };
            EXPECT_EQ(render(flipped), render(tilted)) << "which way the normals were authored is not information";
        }

        /// A leaf is lit through its back, and nothing else is. The wall stands square to the camera and the
        /// sun is behind it. A solid takes nothing from there and is black; a sheet with a mask takes
        /// `SHEET_TRANSMISSION` of what the same sun would give its front. The sheet's texture is white and
        /// whole, so its albedo is one: the front under an irradiance of two is 2 / pi = 0.63662 and the back
        /// half that, 0.31831. A lamp behind it is the same arithmetic on the lamp test's falloff:
        /// 4000 * 3.99760e-4 / pi = 0.50898 on the front, half of it on the back.
        ///
        /// The two controls say which fact each is: the same card not doubled is a solid, and a doubled card
        /// with no mask is cloth (a tabard is seen from the side it is lit from). Both are black from behind.
        TEST_F(RtxVisibilityTest, aLeafIsLitThroughItsBackAndClothAndSolidsAreNot)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            TestTexture white;
            paintOpaqueSheet(white);
            const std::span<const TextureData> textures(&white.mData, 1);

            const osg::Vec3f behind(0.0f, 50.0f, 0.0f);
            const osg::Vec3f before(0.0f, -50.0f, 0.0f);

            const auto render = [&](bool sheet, bool masked, const osg::Vec3f& lit, bool lamp) {
                SceneDesc scene(identities);

                Material material;
                if (masked)
                {
                    material.mDiffuse = scene.textures().add(VFS::Path::NormalizedView("sheet.dds"));
                    material.mAlphaMode = AlphaMode::Cutout;
                    material.mAlphaTest.mReference = 0.5f;
                }

                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(scene,
                        MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices },
                        FoldedShape{ .mSheet = sheet }),
                    .mMaterial = scene.addMaterial(material) });

                if (lamp)
                    scene.addLight(Light{
                        .mPosition = lit,
                        .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                        .mReach = 500.0f,
                    });

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                camera.mSun
                    = Shaders::sunSource(lit / lit.length(), lamp ? osg::Vec3f() : osg::Vec3f(2.0f, 2.0f, 2.0f));
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();

                const Frame frame = shoot(scene, masked ? textures : std::span<const TextureData>(), camera, size);
                EXPECT_GT(frame.mHits, 0u);
                return frame.at(centre);
            };

            const float front = 2.0f * Shaders::INV_PI;

            EXPECT_NEAR(render(true, true, before, false), front, 1e-3f) << "a leaf's front is a Lambert front";
            EXPECT_NEAR(render(true, true, behind, false), front * Shaders::SHEET_TRANSMISSION, 1e-3f)
                << "and its back takes the sun at the transmission";

            EXPECT_EQ(render(false, true, behind, false), 0.0f) << "a solid with the same mask takes nothing";
            EXPECT_EQ(render(true, false, behind, false), 0.0f) << "and neither does cloth: doubled, but no mask";

            const float lamplit = 4000.0f * 3.99760e-4f * Shaders::INV_PI;
            EXPECT_NEAR(render(true, true, before, true), lamplit, 1e-3f) << "a lamp before the leaf";
            EXPECT_NEAR(render(true, true, behind, true), lamplit * Shaders::SHEET_TRANSMISSION, 1e-3f)
                << "is the same lamp behind it, at the transmission";
            EXPECT_EQ(render(false, true, behind, true), 0.0f) << "and a solid takes nothing from it";
        }

        /// A leaf's penumbra is the same lit through its back as through its front. The leaf of
        /// `aLeafIsLitThroughItsBackAndClothAndSolidsAreNot` under the sun square to it, from before and from
        /// behind, a card 100 units off on the lit side stopping its shadow ray, under `twoDegreeLimb`'s sun so
        /// the penumbra is a pixel and more wide: the penumbra handed to the shadow denoiser is the occluder's
        /// distance times the sun's half angle over the receiver's plane, which the sun meets square from
        /// either side. The back's `SHEET_TRANSMISSION` says how much light passes and not where its shadow
        /// falls; read as the cosine it would stretch the back's penumbra twice.
        TEST_F(RtxVisibilityTest, aLeafsPenumbraIsTheSameLitThroughItsBackAsItsFront)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;

            TestTexture white;
            paintOpaqueSheet(white);
            const std::span<const TextureData> textures(&white.mData, 1);

            const auto penumbraLitFrom = [&](float side) {
                SceneDesc scene(identities);
                Material leaf;
                leaf.mDiffuse = scene.textures().add(VFS::Path::NormalizedView("sheet.dds"));
                leaf.mAlphaMode = AlphaMode::Cutout;
                leaf.mAlphaTest.mReference = 0.5f;
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(scene,
                        MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices },
                        FoldedShape{ .mSheet = true }),
                    .mMaterial = scene.addMaterial(leaf) });
                const std::array<osg::Vec3f, 4> card = uprightQuadAt(30.0f, 100.0f * side);
                addQuad(scene, card, scene.addMaterial(Material{ .mTwoSided = true }));

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, side, 0.0f), osg::Vec3f(2.0f, 2.0f, 2.0f));
                camera.mSun.mLimb = twoDegreeLimb();
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                shoot(scene, textures, camera, size);

                std::vector<float> shadowed;
                mProbe.readChannel(Channel::Shadowed, shadowed);
                std::vector<float> widths;
                Testing::penumbraeOf(shadowed, widths);
                return widths.at(centreOf(size));
            };

            const float front = penumbraLitFrom(-1.0f);
            const float back = penumbraLitFrom(1.0f);
            ASSERT_LT(front, Shaders::SHADOW_PENUMBRA_CLEAR) << "the card stopped no ray from before";
            ASSERT_LT(back, Shaders::SHADOW_PENUMBRA_CLEAR) << "the card stopped no ray from behind";
            EXPECT_NEAR(back, front, front * 1e-4f) << "the back's penumbra stretched by the transmission";
        }

        /// A half-plane hung behind the wall, and one column of pixels read against the same column with
        /// nothing in the way. The whole of a soft shadow is where the shadow ray leaves from: a lamp with an
        /// extent and the sun's half-degree disc are not one direction, the ray is drawn from somewhere on the
        /// source, and the band an occluder hides some of it from is the penumbra, whose width is the source's
        /// own size seen from the occluder. The three tests below pin one source each at both edges of its band
        /// and in the middle.
        ///
        /// A half-plane occluder, so the geometry is one number: an edge at `x = X` in a plane parallel to the
        /// wall, hung behind it and out of the camera's own view. The wall is at y = 0 and the source straight
        /// out along -Y, so the centre column stands at x = 0 whatever row it is on: every pixel is at the same
        /// place in the penumbra and averaging the column averages draws of one quantity. Each is divided by
        /// what the same pixel reads with nothing in the way, so the falloff and cosine, which differ down the
        /// column, cancel and what is left is visibility.
        class RtxPenumbraTest : public RtxVisibilityTest
        {
        protected:
            static constexpr std::uint32_t sSize = 33;
            static constexpr std::uint32_t sColumn = sSize / 2;
            static constexpr float sLampDepth = -200.0f;

            /// Where every scene of the fixture takes its identity: the fixture outlives them.
            SceneIdentities mIdentities;

            /// A quad behind the wall covering everything left of `edge`, wide enough that no shadow
            /// ray this frame sends leaves it by the far side.
            static std::array<osg::Vec3f, 4> halfPlane(float depth, float edge)
            {
                return {
                    osg::Vec3f(edge - 1000.0f, depth, -1000.0f),
                    osg::Vec3f(edge, depth, -1000.0f),
                    osg::Vec3f(edge, depth, 1000.0f),
                    osg::Vec3f(edge - 1000.0f, depth, 1000.0f),
                };
            }

            SceneDesc sceneWith(const std::optional<Light>& lamp, float depth, std::optional<float> edge)
            {
                SceneDesc scene = makeWall(mIdentities);
                if (lamp.has_value())
                    scene.addLight(*lamp);
                if (edge.has_value())
                {
                    const std::array quad = halfPlane(depth, *edge);
                    addQuad(scene, quad);
                }
                return scene;
            }

            /// The frame with nothing in the way, which every reading below is divided by.
            std::vector<float> openFor(
                const std::optional<Light>& lamp, float depth, const Shaders::VisibilityConstants& camera)
            {
                std::vector<float> open;
                open = shoot(sceneWith(lamp, depth, std::nullopt), {}, camera, sSize, { .mFrames = 1 }).mRadiance;
                return open;
            }

            /// What share of the source the centre column can see. One frame where the answer is the same on
            /// every frame, sixty-four where it is a draw: a pixel wholly inside or outside the penumbra is
            /// decided by geometry, one in the middle is a coin, and the mean over sixty-four frames is
            /// 33 * 64 = 2112 of them, a standard error of sqrt(0.25 / 2112) = 0.0109, so 0.05 is four and a
            /// half of them.
            float visible(const SceneDesc& scene, const std::vector<float>& open,
                const Shaders::VisibilityConstants& camera, std::uint32_t frames)
            {
                std::vector<float> shadowed;
                shadowed = shoot(scene, {}, camera, sSize, { .mFrames = frames }).mRadiance;

                double total = 0.0;
                for (std::uint32_t row = 0; row < sSize; ++row)
                {
                    const std::size_t at = (std::size_t{ row } * sSize + sColumn) * 4;
                    total += static_cast<double>(shadowed[at] / open[at]);
                }
                return static_cast<float>(total / sSize);
            }

            /// Straight on, so the centre column's rays stay in the plane x = 0 and land on the wall there,
            /// making one column a run of draws of the same quantity. From between the wall and every occluder,
            /// so no eye ray starts in an occluder's plane: that is the driver's to call, and from an eye at
            /// -100, in the fill's occluder's plane, AMD's Windows driver drew the fill's shadow wrong.
            static Shaders::VisibilityConstants lookAtTheWall()
            {
                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(osg::Vec3f(0.0f, -50.0f, 0.0f), osg::Vec3f(), 60.0f, sSize, sSize, 10000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                return camera;
            }

            /// Bright enough to read well clear of the quantiser and nowhere near saturating: the
            /// falloff at 400 units is 1 / 160001, so the wall comes back at 400000 / (160001 * pi)
            /// times its own albedo of a half, which is 0.398.
            static Light makeLamp()
            {
                return Light{
                    .mPosition = osg::Vec3f(0.0f, -400.0f, 0.0f),
                    .mIntensity = osg::Vec3f(400000.0f, 400000.0f, 400000.0f),
                    .mReach = 10000.0f,
                    .mSourceRadius = 20.0f,
                    .mShadowRadius = 20.0f,
                    .mClearance = 20.0f,
                };
            }
        };

        /// A source whose size was measured casts a penumbra as wide as that size allows. The lamp stands 400
        /// units out with a source radius of 20 and the occluder hangs halfway: a ray leaving a point 20 units
        /// off the axis crosses the occluder's plane 10 off it, so an edge twelve units either side is wholly
        /// clear of the cone or wholly across it.
        TEST_F(RtxPenumbraTest, aMeasuredSourceCastsAPenumbraAsWideAsItsOwnSizeAllows)
        {
            const Light lamp = makeLamp();
            const Shaders::VisibilityConstants camera = lookAtTheWall();

            const std::vector<float> open = openFor(lamp, sLampDepth, camera);
            ASSERT_GT(open[(std::size_t{ sColumn } * sSize + sColumn) * 4], 0.0f) << "the lamp lights the wall";

            EXPECT_FLOAT_EQ(visible(sceneWith(lamp, sLampDepth, -12.0f), open, camera, 1), 1.0f)
                << "the whole source clears an edge outside its penumbra";
            EXPECT_FLOAT_EQ(visible(sceneWith(lamp, sLampDepth, 12.0f), open, camera, 1), 0.0f)
                << "and none of it clears one across the far side";
            EXPECT_NEAR(visible(sceneWith(lamp, sLampDepth, 0.0f), open, camera, 64), 0.5f, 0.05f)
                << "and exactly half of it stands on the shadow's own edge";

            // **The penumbra is the shadow's radius and not the flame's**, as a Light spell's lamp has two: a
            // point's shadow at one unit across the edge is whole or none, whatever the falloff is softened by.
            Light body = lamp;
            body.mShadowRadius = 0.0f;
            EXPECT_FLOAT_EQ(visible(sceneWith(body, sLampDepth, -1.0f), open, camera, 1), 1.0f)
                << "the flame's size reached the shadow";
            EXPECT_FLOAT_EQ(visible(sceneWith(body, sLampDepth, 1.0f), open, camera, 1), 0.0f)
                << "the flame's size reached the shadow";
        }

        /// A fill's penumbra is as wide as its whole ball, because from outside it the ray is aimed anywhere
        /// across the ball, and the ball is the clearance, so nothing inside it shadows. The same lamp made a
        /// fill two hundred across: from the wall the ball subtends `asin(200 / 400)`, thirty degrees, so a ray
        /// to its edge crosses an occluder a quarter of the way out, `100 * tan(30°) = 57.74` off the axis, and
        /// an edge at 60 either side is wholly clear of every ray or across every one, the ball's symmetry
        /// putting half of them on either side. A quarter of the way and not halfway, because the ray stops the
        /// ball's radius short of its closest approach to the centre: at twenty degrees off the axis that is
        /// 176 units out, and an occluder at 200 would stand past its end.
        TEST_F(RtxPenumbraTest, aFillCastsAPenumbraAsWideAsItsWholeBall)
        {
            Light fill = makeLamp();
            fill.mSourceRadius = 200.0f;
            fill.mShadowRadius = 200.0f;
            fill.mClearance = 200.0f;
            fill.mTraits = Shaders::lightTraits(Shaders::LIGHT_FILL, Shaders::MASK_EVERY_CLASS);
            const Shaders::VisibilityConstants camera = lookAtTheWall();
            constexpr float depth = -100.0f;

            const std::vector<float> open = openFor(fill, depth, camera);
            ASSERT_GT(open[(std::size_t{ sColumn } * sSize + sColumn) * 4], 0.0f) << "the fill lights the wall";

            EXPECT_FLOAT_EQ(visible(sceneWith(fill, depth, -60.0f), open, camera, 1), 1.0f)
                << "the whole ball clears an edge outside its penumbra";
            EXPECT_FLOAT_EQ(visible(sceneWith(fill, depth, 60.0f), open, camera, 1), 0.0f)
                << "and none of it clears one across the far side";
            EXPECT_NEAR(visible(sceneWith(fill, depth, 0.0f), open, camera, 64), 0.5f, 0.05f)
                << "and half of it stands on the shadow's own edge";
        }

        /// A floor inside a fill's ball is lit by the ball from every side, and shadowed by nothing. Inside
        /// the ball the cosine to the centre is blended out and no ray is sent. The ball's centre stands three
        /// hundred units along the floor and half a unit over it, so the floor's centre meets it at a cosine
        /// of 0.001667 (as a lamp, all but nothing), a quarter of the way inside a ball four hundred across:
        ///
        ///   window   = 1 - (300 / 1600)^4                       = 0.998764
        ///   falloff  = window^2 / (300^2 + 400^2)               = 3.99011e-6
        ///   depth    = 1 - 300 / 400                             = 0.25
        ///   cosine   = mix(0.001667, 1, 0.25)                    = 0.251249
        ///   radiance = 500000 * falloff * cosine / pi            = 0.159554
        ///   encoded  = 1.055 * (0.5 * 0.159554)^(1/2.4) - 0.055  = 0.31286, or 80 of 255
        ///
        /// where the lamp of the same record reads 0.001058, 2 of 255. A sheet ten units under the floor takes
        /// nothing away, because the ball is the ray's clearance and the floor stands inside it: drawn to a
        /// point anywhere on the ball, half of a floor's rays would go down through the floor and come back as
        /// a speckle over the whole pool.
        TEST_F(RtxVisibilityTest, aFloorInsideAFillIsLitFromEverySideAndShadowedByNothing)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            const auto render = [&](bool fill, bool underneath) {
                SceneDesc scene(identities);
                addQuad(scene, sheetAt(4000.0f, 0.0f));
                if (underneath)
                    addQuad(scene, sheetAt(4000.0f, -10.0f));
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(300.0f, 0.0f, 0.5f),
                    .mIntensity = osg::Vec3f(500000.0f, 500000.0f, 500000.0f),
                    .mReach = 1600.0f,
                    .mSourceRadius = 400.0f,
                    .mShadowRadius = 400.0f,
                    .mClearance = 400.0f,
                    .mTraits
                    = Shaders::lightTraits(fill ? Shaders::LIGHT_FILL : Shaders::LIGHT_LAMP, Shaders::MASK_EVERY_CLASS),
                });

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -100.0f, 100.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;

                const Frame frame = shoot(scene, {}, camera, size);
                EXPECT_GT(frame.mHits, 0u);
                return frame.byte(centre);
            };

            EXPECT_EQ(render(false, false), 2) << "the lamp of the same record, nearly level with the floor";
            EXPECT_EQ(render(true, false), 80) << "the fill, a quarter of the way inside its ball";
            EXPECT_EQ(render(true, true), 80) << "and the same floor with a sheet under it";
        }

        /// Outside its ball a fill is exactly the lamp of its record. A thousand units off, facing the centre,
        /// a fill four hundred across reads `falloff`'s inverse square softened by that four hundred, as a lamp
        /// whose flame is four hundred across would:
        TEST_F(RtxVisibilityTest, aFillOutsideItsBallIsTheLampOfItsRecord)
        {
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            const auto render = [&](bool fill) {
                SceneIdentities identities;
                SceneDesc scene = makeWall(identities);
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(0.0f, -1000.0f, 0.0f),
                    .mIntensity = osg::Vec3f(600000.0f, 600000.0f, 600000.0f),
                    .mReach = 1600.0f,
                    .mSourceRadius = 400.0f,
                    .mShadowRadius = 400.0f,
                    .mClearance = 400.0f,
                    .mTraits
                    = Shaders::lightTraits(fill ? Shaders::LIGHT_FILL : Shaders::LIGHT_LAMP, Shaders::MASK_EVERY_CLASS),
                });

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;

                const Frame frame = shoot(scene, {}, camera, size);
                EXPECT_GT(frame.mHits, 0u);
                return frame.byte(centre);
            };

            EXPECT_EQ(render(false), 69) << "the lamp";
            EXPECT_EQ(render(true), 69) << "and the fill of the same record";
        }

        /// A source carrying no size casts an edge, inside the band a measured one is still part-lit across.
        /// `Rtx::Light::mSourceRadius` says which lamps carry one. At `X = -1` the unmeasured lamp is still
        /// fully lit and at `X = +1` fully dark, where the sized one is part-lit at both: the segment of a disc
        /// of radius 10.013 cut one unit off its centre,
        TEST_F(RtxPenumbraTest, anUnmeasuredSourceCastsAnEdgeWhereAMeasuredOneIsStillPartLit)
        {
            const Light lamp = makeLamp();
            const Shaders::VisibilityConstants camera = lookAtTheWall();

            Light point = lamp;
            point.mSourceRadius = 0.0f;
            point.mShadowRadius = 0.0f;
            point.mClearance = 0.0f;

            // Its own open reading, and it has to be its own: a size softens the singularity in `falloffAt` as
            // well as widening the shadow ray, so the two lamps do not deliver the same light at the same place
            // (400 units out, one divides by `400^2 + 20^2` and the other by `400^2 + 1`), and divided by the
            // sized lamp's reading a point that clears every ray would read 1.0025 rather than one.
            const std::vector<float> pointOpen = openFor(point, sLampDepth, camera);

            EXPECT_FLOAT_EQ(visible(sceneWith(point, sLampDepth, -1.0f), pointOpen, camera, 1), 1.0f)
                << "an unmeasured source is lit right up to its shadow";
            EXPECT_FLOAT_EQ(visible(sceneWith(point, sLampDepth, 1.0f), pointOpen, camera, 1), 0.0f)
                << "and dark from there on, with no band in between";

            const std::vector<float> lampOpen = openFor(lamp, sLampDepth, camera);

            EXPECT_NEAR(visible(sceneWith(lamp, sLampDepth, -1.0f), lampOpen, camera, 64), 0.56348f, 0.05f)
                << "where a measured source is still inside its own penumbra at both";
        }

        /// The sun is one direction everywhere, so its penumbra grows with nothing but the occluder's
        /// distance: two thousand units of it, at the three degrees the shadow cone is drawn from, which
        /// `SUN_SHADOW_RADIUS` says is wider than the disc and why.
        TEST_F(RtxPenumbraTest, theSunsPenumbraGrowsWithTheOccludersDistanceAlone)
        {
            constexpr float sunDepth = -2000.0f;

            Shaders::VisibilityConstants camera = lookAtTheWall();
            // The disc stands along -Y, so its light travels +Y and meets the wall's face square.
            camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, -1.0f, 0.0f), osg::Vec3f(2.0f, 2.0f, 2.0f));

            const std::vector<float> open = openFor(std::nullopt, sunDepth, camera);
            ASSERT_GT(open[(std::size_t{ sColumn } * sSize + sColumn) * 4], 0.0f) << "the sun lights the wall";

            EXPECT_FLOAT_EQ(visible(sceneWith(std::nullopt, sunDepth, -108.0f), open, camera, 1), 1.0f)
                << "the whole cone clears an edge outside its penumbra";
            EXPECT_FLOAT_EQ(visible(sceneWith(std::nullopt, sunDepth, 108.0f), open, camera, 1), 0.0f)
                << "and none of it clears one across the far side";
            EXPECT_NEAR(visible(sceneWith(std::nullopt, sunDepth, -10.0f), open, camera, 64), 0.56064f, 0.05f)
                << "and the disc's own half degree is well inside the band: the segment cut ten off "
                   "a cone of 104.82, u = -0.0954, (acos(u) - u * sqrt(1 - u^2)) / pi";

            EXPECT_NEAR(visible(sceneWith(std::nullopt, sunDepth, 0.0f), open, camera, 64), 0.5f, 0.05f)
                << "and half a disc stands on the shadow's own edge, two thousand units back";
        }

        /// What a bounce's landing takes differs on either side of a door. Out of doors the ambient is the sky
        /// and a landing asks whether it reaches: handed the open sky whatever stood over it, a hollow would
        /// be lit as though the sky reached into it. A room's is the `AMBI` fill, which the walls make, and a
        /// landing takes it whole with no ray of its own (`landingLightOf`), however near the next surface.
        ///
        /// A floor under a lid, lit by nothing but the ambient: every bounce off the floor lands on the lid's
        /// underside, and what that underside is handed is the whole of the claim, so a room's floor holds one
        /// level at 35 and 70 units. The lid is 8000 across, so an escape past its edge, which brings a room
        /// nothing, is 2.2% at 600 units and nothing worth naming at 70: `tan(theta) > 4000 / 600` is
        /// `d.z < 0.1474`, and `0.1474^2` is that.
        TEST_F(RtxVisibilityTest, aRoomsFillStandsWholeAtALandingAndAnExteriorsSkyIsTakenAwayByAnything)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            const auto lidAt = [&identities](float lid) {
                SceneDesc scene(identities);
                addQuad(scene, sheetAt(4000.0f, 0.0f));
                addQuad(scene, sheetAt(4000.0f, lid));

                return scene;
            };

            // Nothing but the ambient, so what the floor shows is the path's own end and no more.
            const auto floorUnderTheLid = [&](const SceneDesc& scene, float fromSky, float lid) {
                // Between the two, looking down, so the eye finds the floor and the floor's own
                // bounce finds the lid.
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -1.0f, 0.5f * lid), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);

                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f(0.5f, 0.5f, 0.5f);
                camera.mAmbientFromSky = fromSky;

                const Frame frame = shoot(scene, {}, camera, size, { .mFrames = 48 });

                return frame.mean();
            };

            const SceneDesc open = lidAt(600.0f);

            const float near = floorUnderTheLid(lidAt(35.0f), 0.0f, 35.0f);
            const float mid = floorUnderTheLid(lidAt(70.0f), 0.0f, 70.0f);
            const float clear = floorUnderTheLid(open, 0.0f, 600.0f);

            ASSERT_GT(near, 0.0f) << "a room's fill still reaches the second level";

            EXPECT_NEAR(mid / near, 1.0f, 0.01f) << "and no nearer surface takes any of it";
            EXPECT_NEAR(clear / mid, 0.978f, 0.01f) << "and a far lid only the edge's share";

            // **The sky is occluded by anything at all**, which is the same lid at the same height
            // asked the other question: the underside sees the floor and no sky, so out of doors the
            // floor goes dark where in a room it kept most of its fill.
            EXPECT_LT(floorUnderTheLid(open, 1.0f, 600.0f), 0.1f * clear) << "and the sky does not reach under a lid";
        }

        /// The fill by the ambient albedo and a lamp's bounce by the diffuse one, as the rasterizer lights a
        /// fragment `texture × (D × lit + A × ambient)`.
        ///
        /// A floor whose ambient colour is half its diffuse one, beside the floor that states none. Under an
        /// even sky with no sun every bounce escapes to the sky, the fill out of doors; in a room with an
        /// ambient and no lamp every bounce ends on a lid, whose `pathEnd` is the fill a path ends at. Either
        /// way the whole bounce is fill, so the fill channel is the indirect channel to the bit, and with
        /// nothing direct the picture is the bounce by the ambient albedo. The diffuse albedo is a half and the
        /// ambient a quarter, so the composite's `D S + (A - D) S` is `0.5 S` rounded and then `0.25 S`, each
        /// exact in binary: the one picture is half the other to the bit. Through the cascade too, which
        /// filters the fill by the whole bounce's weights: the two inputs are one image, so the two means are
        /// one, and the picture is half the other's to the bit again.
        ///
        /// A lamp's light off the lid is not fill: with the room's ambient off and a lamp under the lid the
        /// fill is nought and the bounce is not, and the floor's ambient colour moves nothing.
        ///
        /// No bounce traced: the whole light is fill, which no channel keeps apart. The same floor under a
        /// surface ambient of a half and no occluder: `0.5 * 0.5 + (0.25 - 0.5) * 0.5 = 0.125`, where a fill
        /// read as nought gives `0.25`. On each road to the picture: nothing filtered, the one wavelet level
        /// composing, and a run the composite sums over that level's answer.
        TEST_F(RtxVisibilityTest, theFillIsReflectedByTheAmbientAlbedoAndALampsBounceByTheDiffuseOne)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr float lid = 70.0f;

            struct Shaded
            {
                Frame mFrame;
                std::vector<float> mIndirect{};
                std::vector<float> mFill{};
                std::vector<float> mAlbedo{};
                std::vector<float> mAmbientAlbedo{};
            };

            const auto shade = [&](const Shaders::VisibilityConstants& camera, bool lidded, bool lamp, float ambient,
                                   bool filter = false) {
                SceneDesc scene(identities);
                const MaterialIndex floor = scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f),
                    .mAmbientColour = osg::Vec3f(ambient, ambient, ambient) });
                addQuad(scene, sheetAt(4000.0f, 0.0f), floor);
                if (lidded)
                    addQuad(scene, sheetAt(4000.0f, lid));
                if (lamp)
                    scene.addLight(Light{
                        .mPosition = osg::Vec3f(0.0f, 0.0f, 0.75f * lid),
                        .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                        .mReach = 500.0f,
                    });

                Shaded shaded{ .mFrame = shoot(scene, {}, camera, size, { .mFilter = filter }) };
                EXPECT_EQ(shaded.mFrame.mHits, size * size);
                mProbe.readChannel(Channel::Indirect, shaded.mIndirect);
                mProbe.readChannel(Channel::Fill, shaded.mFill);
                mProbe.readChannel(Channel::Albedo, shaded.mAlbedo);
                mProbe.readChannel(Channel::AmbientAlbedo, shaded.mAmbientAlbedo);
                return shaded;
            };

            Shaders::VisibilityConstants sky = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 300.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            sky.mSkyHorizon = osg::Vec3f(0.5f, 0.5f, 0.5f);
            sky.mSkyZenith = osg::Vec3f(0.5f, 0.5f, 0.5f);
            sky.mSun.mIrradiance = osg::Vec3f();
            sky.mAmbientFromSky = 1.0f;

            Shaders::VisibilityConstants room = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 0.5f * lid), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            room.mSkyHorizon = osg::Vec3f();
            room.mSkyZenith = osg::Vec3f();
            room.mSun.mIrradiance = osg::Vec3f();
            room.mAmbient = osg::Vec3f(0.5f, 0.5f, 0.5f);
            room.mAmbientFromSky = 0.0f;

            // The brightest colour value of a channel, past its alpha of one.
            const auto brightest = [](const std::vector<float>& values) {
                float most = 0.0f;
                for (std::size_t value = 0; value < values.size(); ++value)
                    most = value % 4 == 3 ? most : std::max(most, values[value]);
                return most;
            };

            const auto expectHalved = [](const Frame& half, const Frame& whole, const std::string& where) {
                for (std::size_t value = 0; value < whole.mRadiance.size(); value += 4)
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        ASSERT_EQ(half.at(value + channel), 0.5f * whole.at(value + channel))
                            << where << ": value " << value + channel;
            };

            const std::size_t centre = centreValueOf(size);
            for (const auto& [camera, lidded, where] :
                { std::tuple{ sky, false, "under the sky" }, std::tuple{ room, true, "under the lid" } })
            {
                const Shaded whole = shade(camera, lidded, false, 0.5f);
                const Shaded half = shade(camera, lidded, false, 0.25f);

                ASSERT_GT(brightest(whole.mIndirect), 0.0f) << where;
                EXPECT_EQ(whole.mFill, whole.mIndirect) << where << ": the whole bounce is fill";
                EXPECT_EQ(half.mFill, whole.mFill) << where << ": and the ambient colour moves no light";

                EXPECT_EQ(half.mAlbedo[centre], 0.5f) << where;
                EXPECT_EQ(half.mAmbientAlbedo[centre], 0.25f) << where;
                EXPECT_EQ(whole.mAmbientAlbedo[centre], 0.5f) << where;

                expectHalved(half.mFrame, whole.mFrame, where);
                expectHalved(shade(camera, lidded, false, 0.25f, true).mFrame,
                    shade(camera, lidded, false, 0.5f, true).mFrame, std::string(where) + ", filtered");
            }

            room.mAmbient = osg::Vec3f();
            const Shaded lit = shade(room, true, true, 0.5f);
            const Shaded litHalf = shade(room, true, true, 0.25f);

            ASSERT_GT(brightest(lit.mIndirect), 0.0f) << "the lamp lights the lid the bounce finds";
            EXPECT_EQ(brightest(lit.mFill), 0.0f) << "and a lamp is no fill";
            EXPECT_EQ(litHalf.mFrame.mRadiance, lit.mFrame.mRadiance) << "so the ambient colour moves nothing";

            Shaders::VisibilityConstants unbounced = sky;
            unbounced.mSkyHorizon = osg::Vec3f();
            unbounced.mSkyZenith = osg::Vec3f();
            unbounced.mAmbientFromSky = 0.0f;
            unbounced.mSurfaceAmbient = osg::Vec3f(0.5f, 0.5f, 0.5f);
            SceneDesc open(identities);
            addQuad(open, sheetAt(4000.0f, 0.0f),
                open.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f),
                    .mAmbientColour = osg::Vec3f(0.25f, 0.25f, 0.25f) }));
            const std::array<std::pair<Shot, std::string_view>, 3> roads{ {
                { Shot{ .mIndirect = false }, "nothing filtered" },
                { Shot{ .mFilter = true, .mIndirect = false }, "the one level composing" },
                { Shot{ .mFrames = 2, .mFilter = true, .mIndirect = false, .mLoss = HistoryLoss::Cut },
                    "the composite over the level" },
            } };
            for (const auto& [road, where] : roads)
            {
                const Frame frame = shoot(open, {}, unbounced, size, road);
                EXPECT_EQ(frame.mHits, size * size) << where;
                for (std::size_t value = 0; value < frame.mRadiance.size(); value += 4)
                    for (std::size_t channel = 0; channel < 3; ++channel)
                        ASSERT_EQ(frame.at(value + channel), 0.125f) << where << ": value " << value + channel;
            }
        }

        /// How much of the sun a surface takes is its normal's answer, and a sun behind its plane is stopped
        /// by the surface itself. A surface follows its normals, which describe the surface the content
        /// faceted (the content's creases were split at load, `Rtx::CreaseSplit`): the sun along the shading
        /// normal of a floor whose vertex normals lean seventy degrees gives cosine one, albedo a half and the
        /// Lambert divisor, 0.5 * 4 / pi = 0.63662.
        ///
        /// Mirrored about the plane, the floor's own face stops it, which its normals still face at `cos 40`:
        /// a ray to the sun stops on every face (`skyLightAsk`), and the floor's normals all lean alike, so
        /// the surface they describe is its plane and `Surface::mLift` lifts the ray off nothing. The
        /// rasterizer's shadow map holds the same face. A sheet takes its plane as well, since what reaches it
        /// from behind is the other half of `mTransmission` and not a light in front of it.
        TEST_F(RtxVisibilityTest, theSunFollowsASurfacesNormalInFrontOfItsPlaneAndStopsOnItBehind)
        {
            constexpr std::uint32_t size = 16;
            constexpr float sunlight = 4.0f;

            const auto litFrom = [&](const SceneDesc& scene, float upward) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -1.0f, 300.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);

                // Nothing but the sun, so what the floor shows is that one term.
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;

                camera.mSun
                    = Shaders::sunSource(osg::Vec3f(std::sin(sLeaningNormal), 0.0f, upward * std::cos(sLeaningNormal)),
                        osg::Vec3f(sunlight, sunlight, sunlight));

                const Frame frame = shoot(scene, {}, camera, size, { .mFrames = 16 });

                return frame.mean();
            };

            SceneIdentities identities;
            const SceneDesc floor = leaningFloor(identities);
            EXPECT_NEAR(litFrom(floor, 1.0f), 0.5f * sunlight / std::numbers::pi_v<float>, 0.002f)
                << "the shading normal says how much";
            EXPECT_LT(litFrom(floor, -1.0f), 0.002f) << "and the floor's own face stops a sun behind its plane";

            const SceneDesc sheet = leaningFloor(identities, FoldedShape{ .mSheet = true, .mFolded = true });
            EXPECT_NEAR(litFrom(sheet, 1.0f), 0.5f * sunlight / std::numbers::pi_v<float>, 0.002f);
            EXPECT_LT(litFrom(sheet, -1.0f), 0.002f) << "as a sheet's does";
        }

        /// A facet turned from the sun is lit where its normals face it, and not shadowed by its own solid. A
        /// closed prism along x, a ridge at z = 100 over a base 200 wide, whose sloped sides are smoothed over
        /// the ridge as a coarse rock is: the ridge's vertices carry the normal straight up, the sides' lower
        /// ones their own faces'. The sun stands sixty degrees off the zenith on the far side, so the near
        /// side's plane, `(0, 1, 1) / √2`, turns from it (`cos = (0.5 - 0.866) / √2 < 0`) while its normals
        /// near the ridge still face it.
        ///
        /// The eye looks down, a unit off the vertical so it has a basis, at (0, 10, 90) on the near side, a
        /// tenth of the way down its slope, where the normal is `normalize(0.9 · up + 0.1 · (0, 1, 1) / √2)` =
        /// (0, 0.07264, 0.99734) and meets the sun at a cosine of 0.43576: 0.5 · 4 · 0.43576 / π = 0.27742.
        /// From the facet itself the shadow ray crosses the prism and leaves through the far side, which faces
        /// the sun and stops it; lifted onto the surface the normals describe (nine tenths of the ten units the
        /// ridge's tangent plane stands above the point) it clears the ridge.
        ///
        /// The facet the sun faces is not lifted (`liftedToward`), for a sun sixty degrees off the zenith on the
        /// near side, (0, 0.866, 0.5), which the plane meets at a cosine of 0.966, past `LIFT_TERMINATOR`. A ledge
        /// two-sided at z = 95 over y from 13 to 30 stands in its way: the ray from the facet meets that height at
        /// y = 18.66 and stops, where lifted to z = 99 it would start above the ledge and climb away. That is a
        /// ledge over a wall at Seyda Neen, whose lift took the sun to the wall under it.
        ///
        /// Between the two the lift fades: a sun on the far side 39.26 degrees off the zenith, which the plane meets
        /// at a cosine of `cos(39.26° + 45°)` = 0.1, takes `1 - 0.1 / 0.5` = 0.8 of the nine units, so the ray
        /// starts at z = 97.2 over a second ledge at z = 95 over y from 3 to 8, which the ray from the facet meets at
        /// y = 10 - 5 · tan 39.26° = 5.91. The normal meets that sun at a cosine of 0.72640: 0.5 · 4 · 0.7264 / π =
        /// 0.46244. At Cycles' tenth the facet would take none of its lift there, and the ledge would stop it.
        TEST_F(RtxVisibilityTest, aFacetIsLitWhereItsNormalsFaceTheSunAndShadowedByWhatStandsOverItWhereItFacesTheSun)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 17;
            constexpr float sunlight = 4.0f;

            const float slope = std::sqrt(0.5f);
            const osg::Vec3f up(0.0f, 0.0f, 1.0f);
            const osg::Vec3f farSide(0.0f, -slope, slope);
            const osg::Vec3f nearSide(0.0f, slope, slope);
            const std::array<osg::Vec3f, 18> positions{
                // The far side, then the near side, each a quad from its foot to the ridge.
                osg::Vec3f(-200.0f, -100.0f, 0.0f),
                osg::Vec3f(200.0f, -100.0f, 0.0f),
                osg::Vec3f(200.0f, 0.0f, 100.0f),
                osg::Vec3f(-200.0f, 0.0f, 100.0f),
                osg::Vec3f(-200.0f, 0.0f, 100.0f),
                osg::Vec3f(200.0f, 0.0f, 100.0f),
                osg::Vec3f(200.0f, 100.0f, 0.0f),
                osg::Vec3f(-200.0f, 100.0f, 0.0f),
                // The base, facing down.
                osg::Vec3f(-200.0f, -100.0f, 0.0f),
                osg::Vec3f(-200.0f, 100.0f, 0.0f),
                osg::Vec3f(200.0f, 100.0f, 0.0f),
                osg::Vec3f(200.0f, -100.0f, 0.0f),
                // The two ends.
                osg::Vec3f(200.0f, -100.0f, 0.0f),
                osg::Vec3f(200.0f, 100.0f, 0.0f),
                osg::Vec3f(200.0f, 0.0f, 100.0f),
                osg::Vec3f(-200.0f, -100.0f, 0.0f),
                osg::Vec3f(-200.0f, 0.0f, 100.0f),
                osg::Vec3f(-200.0f, 100.0f, 0.0f),
            };
            const osg::Vec3f down(0.0f, 0.0f, -1.0f);
            const std::array<osg::Vec3f, 18> normals{ farSide, farSide, up, up, up, up, nearSide, nearSide, down, down,
                down, down, osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(-1.0f, 0.0f, 0.0f), osg::Vec3f(-1.0f, 0.0f, 0.0f), osg::Vec3f(-1.0f, 0.0f, 0.0f) };
            const std::array<std::uint32_t, 24> indices{ 0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7, 8, 9, 10, 8, 10, 11, 12,
                13, 14, 15, 16, 17 };

            SceneDesc scene(identities);
            scene.addInstance(
                MeshInstance{ .mMesh = Testing::addMesh(scene,
                                  MeshArrays{ .mPositions = positions, .mNormals = normals, .mIndices = indices }),
                    .mMaterial = addGrey(scene) });

            osg::Vec3f normal = up * 0.9f + nearSide * 0.1f;
            normal.normalize();

            const auto litAt = [&](const osg::Vec3f& towardTheSun) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, 9.0f, 1000.0f), osg::Vec3f(0.0f, 10.0f, 90.0f), 5.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;
                camera.mSun = Shaders::sunSource(towardTheSun, osg::Vec3f(sunlight, sunlight, sunlight));

                const Frame frame = shoot(scene, {}, camera, size, { .mFrames = 16 });
                return frame.mRadiance[centreValueOf(size)];
            };

            const float sixty = std::numbers::pi_v<float> / 3.0f;
            const osg::Vec3f farSun(0.0f, -std::sin(sixty), std::cos(sixty));
            ASSERT_LT(nearSide * farSun, 0.0f) << "the near side's plane turns from the far sun";
            EXPECT_NEAR(litAt(farSun), 0.5f * sunlight * (normal * farSun) / std::numbers::pi_v<float>, 0.003f)
                << "not shadowed by its own solid";

            const osg::Vec3f nearSun(0.0f, std::sin(sixty), std::cos(sixty));
            ASSERT_GT(nearSide * nearSun, 0.9f) << "the near side's plane faces the near sun";
            addQuad(scene,
                std::array{ osg::Vec3f(-50.0f, 13.0f, 95.0f), osg::Vec3f(50.0f, 13.0f, 95.0f),
                    osg::Vec3f(50.0f, 30.0f, 95.0f), osg::Vec3f(-50.0f, 30.0f, 95.0f) },
                scene.addMaterial(Material{ .mTwoSided = true }));
            EXPECT_LT(litAt(nearSun), 0.003f) << "shadowed by what stands over a facet facing the sun";

            const float grazing = std::acos(0.1f) - std::numbers::pi_v<float> / 4.0f;
            const osg::Vec3f grazingSun(0.0f, -std::sin(grazing), std::cos(grazing));
            ASSERT_NEAR(nearSide * grazingSun, 0.1f, 1e-5f) << "the near side's plane meets the sun at a tenth";
            addQuad(scene,
                std::array{ osg::Vec3f(-50.0f, 3.0f, 95.0f), osg::Vec3f(50.0f, 3.0f, 95.0f),
                    osg::Vec3f(50.0f, 8.0f, 95.0f), osg::Vec3f(-50.0f, 8.0f, 95.0f) },
                scene.addMaterial(Material{ .mTwoSided = true }));
            EXPECT_NEAR(litAt(grazingSun), 0.5f * sunlight * (normal * grazingSun) / std::numbers::pi_v<float>, 0.003f)
                << "lifted over what stands within the part of its lift a sun near its terminator takes";
        }

        /// A bounce does not gather through the triangle it left. The same leaning normal, asked of the
        /// indirect term: a cosine lobe about a normal seventy degrees off its plane puts `(1 - cos 70) / 2` of
        /// its projected measure under the surface, a third of it, and on sheet geometry those rays meet
        /// nothing to stop them, so the floor would gather whatever stood beneath it.
        ///
        /// A glowing sheet on one side of the floor and then the other, nothing else in the scene. Above, the
        /// floor gathers `(1 + cos 70) / 2` of it, the form factor of a half-space seen at that tilt; below,
        /// none. The sheet's radiance is `1 * 0.125 * EMISSIVE_INTENSITY` (its untextured texel is white),
        /// which is one, so the grey floor above comes to `0.5 * 0.67101`.
        TEST_F(RtxVisibilityTest, aBounceDoesNotGatherThroughTheTriangleItLeft)
        {
            constexpr std::uint32_t size = 32;

            const auto glowingAt = [](float z) {
                SceneIdentities identities;
                SceneDesc scene = leaningFloor(identities);

                Material glowing;
                glowing.mEmissiveColour = osg::Vec3f(0.125f, 0.125f, 0.125f);

                // Wide enough that every direction off the floor which is on its side meets it, so
                // the share below is the geometry's and not the sheet's edge.
                addQuad(scene, sheetAt(40000.0f, z), scene.addMaterial(glowing));

                return scene;
            };

            // Between the two, looking down, so the floor is what the eye finds either way.
            const auto floorUnder = [&](const SceneDesc& scene) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -1.0f, 50.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);

                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;

                const Frame frame = shoot(scene, {}, camera, size, { .mFrames = 64 });

                return frame.mean();
            };

            const float share = 0.5f * (1.0f + std::cos(sLeaningNormal));

            EXPECT_NEAR(floorUnder(glowingAt(100.0f)), 0.5f * share, 0.01f) << "the lobe is still the shading normal's";

            EXPECT_LT(floorUnder(glowingAt(-100.0f)), 0.005f) << "and it stops at the triangle";
        }

        /// A bounce meets a see-through pane as often as the pane is there: the blend the eye draws, in the
        /// mean, for every ray that commits a hit. A grey floor under a glowing sheet that covers every
        /// direction it gathers from comes to its albedo, a half, for the sheet's radiance of one
        /// (`aBounceDoesNotGatherThroughTheTriangleItLeft`). A black pane between them, unlit and glowing
        /// nothing, takes the share of that it covers (met solid by every bounce it would take all of it at
        /// any opacity): at an opacity of one the floor is dark, at a half `0.5 * 0.5` = 0.25, at a quarter
        /// `0.5 * 0.75` = 0.375.
        TEST_F(RtxVisibilityTest, aBounceMeetsASeeThroughPaneAsOftenAsThePaneIsThere)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            const auto floorUnder = [&](float opacity) {
                SceneDesc scene(identities);
                addQuad(scene, sheetAt(40000.0f, 0.0f));

                Material glowing;
                glowing.mEmissiveColour = osg::Vec3f(0.125f, 0.125f, 0.125f);
                glowing.mTwoSided = true;
                addQuad(scene, sheetAt(40000.0f, 100.0f), scene.addMaterial(glowing));
                addPane(scene, sheetAt(40000.0f, 50.0f), osg::Vec4f(0.0f, 0.0f, 0.0f, opacity), 1.0f, true);

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -1.0f, 20.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;

                return shoot(scene, {}, camera, size, { .mFrames = 64 }).mean();
            };

            EXPECT_LT(floorUnder(1.0f), 0.005f) << "a whole pane stops every bounce";
            EXPECT_NEAR(floorUnder(0.5f), 0.25f, 0.01f) << "half a pane stops half of them";
            EXPECT_NEAR(floorUnder(0.25f), 0.375f, 0.01f) << "and a quarter a quarter";
        }

        /// **A see-through draw and a soft edge's are the placement's and not its slot's** (`INSTANCE_KEY_BITS`): the
        /// scene above, a half pane over the floor, stood again behind a grey sheet under the floor that no ray
        /// reaches, so every placement stands one slot on, draws the same frame to the bit; the same pane under
        /// another key draws another, and one that differs in its lower half alone, which the device is not handed,
        /// the same. A faint leaf the eye meets by its soft edge's draw, likewise. The slots follow
        /// the order the placements arrived in, which two runs need not share.
        TEST_F(RtxVisibilityTest, aSeeThroughDrawIsThePlacementsAndNotItsSlots)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            const auto floorUnder = [&](bool shifted, std::uint32_t key) {
                SceneDesc scene(identities);
                if (shifted)
                    addQuad(scene, sheetAt(100.0f, -1000.0f));
                addQuad(scene, sheetAt(40000.0f, 0.0f));

                Material glowing;
                glowing.mEmissiveColour = osg::Vec3f(0.125f, 0.125f, 0.125f);
                glowing.mTwoSided = true;
                addQuad(scene, sheetAt(40000.0f, 100.0f), scene.addMaterial(glowing));
                const MaterialIndex glass = scene.addMaterial(Material{
                    .mOpacity = 0.5f,
                    .mAlphaMode = AlphaMode::Blend,
                    .mTwoSided = true,
                });
                scene.addInstance(MeshInstance{
                    .mMesh = addQuadMesh(scene, sheetAt(40000.0f, 50.0f)), .mMaterial = glass, .mKey = key });

                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -1.0f, 20.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;

                return shoot(scene, {}, camera, size, { .mFrames = 4 }).mRadiance;
            };

            const std::vector<float> first = floorUnder(false, 0x50000u);
            EXPECT_EQ(floorUnder(true, 0x50000u), first) << "the pane one slot on drew another frame";
            EXPECT_NE(floorUnder(false, 0x60000u), first) << "the key drew nothing";
            EXPECT_EQ(floorUnder(false, 0x5FFFFu), first) << "the key's lower half reached the device";

            // **And the eye's draw for a soft edge**: a leaf whose one texel is under the cut, between the eye and
            // the floor, met by the eye a frame in three or so.
            constexpr std::array<std::uint8_t, 4> faint{ 255, 255, 255, 77 };
            const std::array<TextureData, 1> leafTexture{ describeTexel(faint, TextureIndex(0)) };
            const auto leafOver = [&](bool shifted, std::uint32_t key) {
                SceneDesc scene(identities);
                if (shifted)
                    addQuad(scene, sheetAt(100.0f, -1000.0f));
                addQuad(scene, sheetAt(40000.0f, 0.0f));
                const Material leaf{
                    .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("leaf.dds")),
                    .mAlphaMode = AlphaMode::Blend,
                    .mTwoSided = true,
                };
                EXPECT_TRUE(leaf.isSoftEdged());
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(scene,
                        MeshArrays{
                            .mPositions = sheetAt(40000.0f, 10.0f), .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                    .mMaterial = scene.addMaterial(leaf),
                    .mKey = key });

                return shoot(scene, leafTexture, overheadSun(size), size, { .mFrames = 4 }).mRadiance;
            };

            const std::vector<float> leafy = leafOver(false, 0x50000u);
            EXPECT_EQ(leafOver(true, 0x50000u), leafy) << "the leaf one slot on drew another frame";
            EXPECT_NE(leafOver(false, 0x60000u), leafy) << "the key drew nothing";
        }

        /// A lamp's own model glows to the eye and lights nothing by the bounce (`landingLightOf`,
        /// `INSTANCE_LAMP_BODY`): its lamp delivers that light already. A glowing sheet over a grey floor and
        /// nothing else, the sheet two-sided so the eye under it sees it. Its radiance is
        /// `1 * 0.125 * EMISSIVE_INTENSITY`, one, covering every direction the floor gathers from, so the
        /// floor comes to its albedo, a half, and to nothing where the sheet is a lamp's model. Looked at,
        /// the sheet is `0.125 * shownWhite` either way, as the eye sees a glow whatever it lights: its glow is
        /// the eye's, and the floor it would bounce off is dark.
        TEST_F(RtxSettlingTest, aLampsOwnModelGlowsToTheEyeAndLightsNothingByTheBounce)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            // A grey floor, or a white metal one, whose every ray off it is its lobe's.
            constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            constexpr std::array<std::uint8_t, 4> metalTexel{ 255, 128, 255, 255 };
            const std::array<TextureData, 2> metalTextures{ describeTexel(white, TextureIndex(0)),
                describeTexel(metalTexel, TextureIndex(1)) };
            const auto under = [&identities](bool lampBody, bool metal = false) {
                SceneDesc scene(identities);
                if (metal)
                {
                    const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("white.dds"));
                    const TextureIndex map = scene.textures().add(
                        VFS::Path::NormalizedView("white_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                    scene.addInstance(MeshInstance{ .mMesh = Testing::addMesh(scene,
                                                        MeshArrays{ .mPositions = sheetAt(40000.0f, 0.0f),
                                                            .mTexCoords = sQuadUv,
                                                            .mIndices = sQuadIndices }),
                        .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map }) });
                }
                else
                    addQuad(scene, sheetAt(40000.0f, 0.0f));

                const MaterialIndex glowing = scene.addMaterial(
                    Material{ .mEmissiveColour = osg::Vec3f(0.125f, 0.125f, 0.125f), .mTwoSided = true });
                scene.addInstance(MeshInstance{ .mMesh = addQuadMesh(scene, sheetAt(40000.0f, 100.0f)),
                    .mMaterial = glowing,
                    .mLampBody = lampBody });
                return scene;
            };

            const auto seen = [&](const SceneDesc& scene, const osg::Vec3f& looking,
                                  std::span<const TextureData> textures = {}, float exposure = 1.0f) {
                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(osg::Vec3f(0.0f, -1.0f, 50.0f), looking, 60.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;

                return shoot(scene, textures, camera, size, { .mFrames = 64, .mExposure = exposure }).mean();
            };

            const osg::Vec3f down(0.0f, 0.0f, 0.0f);
            const osg::Vec3f up(0.0f, 0.0f, 100.0f);
            EXPECT_NEAR(seen(under(false), down), 0.5f, 0.01f) << "a glow lights by its bounce";
            EXPECT_NEAR(seen(under(false), down, {}, 4.0f), 0.5f, 0.01f)
                << "a glow lit by the exposure it is shown at, which is the eye's alone";
            EXPECT_LT(seen(under(true), down), 0.005f) << "a lamp's model lit what its lamp lights";
            const float looked = 0.125f * shownWhite();
            EXPECT_NEAR(seen(under(true), up), looked, 0.01f * looked) << "a lamp's model stopped glowing";

            // **And by the lobe, which `GatherRun` reached the lamp with already.** A white metal gives
            // a glow back whole, as it gives the sky back (`aGlossyFloorUnderAnEvenSkyGivesBackWhatItReflects`),
            // and a lamp's model none: its lamp reaches the lobe by its light sample, and the model
            // reflected beside that was the lamp twice.
            EXPECT_NEAR(seen(under(false, true), down, metalTextures), 1.0f, 0.02f) << "a metal reflects a glow";
            EXPECT_LT(seen(under(true, true), down, metalTextures), 0.005f)
                << "a metal reflected a lamp's model beside its lamp";
        }

        /// A lamp's own model is not lit past what its flame is worth to whoever looks (`lampHeld`, GitHub #123), and
        /// its foot is lit as what it stands on is.
        ///
        /// A lamp of a source ten across, `2000 pi` in the red and half that in the green, `d` straight over a sheet
        /// brings it `u = 2000 / (d^2 + 10^2)` of red per unit albedo, its window one to a float at a reach of ten
        /// thousand. The flame fills `10^2 / (d^2 + 10^2)` of the view there, and the sheet keeps
        /// `1 / sqrt(1 + (u * filled / white)^2)` of `u`:
        ///
        /// - at ten over, `u = 10` and half the view: `5 / white`, over the white of the exposure the frame is shown
        /// at,
        ///   `3.202` at one and `0.8005` at four, keeps 0.539 and 0.158;
        /// - at a hundred over, `u = 0.198` and a 101st of the view: under two parts in ten million are taken at one.
        TEST_F(RtxVisibilityTest, aLampsOwnModelIsNotLitPastItsFlameAndItsFootIsLitAsItsTable)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            // A solid, a metal, whose light is its lobe's, and a pane, which the layers' stage lights and not the
            // direct one.
            enum class Wears
            {
                Solid,
                Metal,
                Pane,
            };
            constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
            constexpr std::array<std::uint8_t, 4> metalTexel{ 255, 128, 255, 255 };
            const std::array<TextureData, 2> metalTextures{ describeTexel(white, TextureIndex(0)),
                describeTexel(metalTexel, TextureIndex(1)) };

            struct Case
            {
                Wears mWears = Wears::Solid;
                bool mLampBody = false;
                float mHeight = 10.0f;
                float mExposure = 1.0f;
                std::uint32_t mKind = Shaders::LIGHT_LAMP;
            };
            const auto seen = [&](const Case& at) {
                SceneDesc scene(identities);
                Material worn;
                std::span<const TextureData> textures;
                if (at.mWears == Wears::Metal)
                {
                    worn.mDiffuse = scene.textures().add(VFS::Path::NormalizedView("white.dds"));
                    worn.mSpecular = scene.textures().add(
                        VFS::Path::NormalizedView("white_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                    textures = metalTextures;
                }
                else if (at.mWears == Wears::Pane)
                {
                    worn.mOpacity = 0.5f;
                    worn.mAlphaMode = AlphaMode::Blend;
                }
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(scene,
                        MeshArrays{
                            .mPositions = sheetAt(4000.0f, 0.0f), .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                    .mMaterial = scene.addMaterial(worn),
                    .mLampBody = at.mLampBody });
                const float red = 2000.0f * Shaders::PI;
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(0.0f, 0.0f, at.mHeight),
                    .mIntensity = osg::Vec3f(red, red / 2.0f, 0.0f),
                    .mReach = 10000.0f,
                    .mSourceRadius = 10.0f,
                    .mTraits = Shaders::lightTraits(at.mKind, Shaders::MASK_EVERY_CLASS),
                });

                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(osg::Vec3f(0.0f, -50.0f, 50.0f), osg::Vec3f(), 60.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                const Frame frame = shoot(scene, textures, camera, size, { .mExposure = at.mExposure });
                return osg::Vec2f(frame.at(centre), frame.at(centre + 1));
            };

            for (const Wears wears : { Wears::Solid, Wears::Metal, Wears::Pane })
            {
                SCOPED_TRACE(static_cast<std::int32_t>(wears));
                const osg::Vec2f whole = seen({ .mWears = wears });
                ASSERT_GT(whole.y(), 0.0f) << "the lamp lights the sheet";

                for (const float exposure : { 1.0f, 4.0f })
                {
                    SCOPED_TRACE(exposure);
                    EXPECT_EQ(seen({ .mWears = wears, .mExposure = exposure }), whole)
                        << "a table's light moved with the exposure";

                    const float over = 5.0f / Shaders::shownWhiteAt(exposure);
                    const float share = 1.0f / std::sqrt(1.0f + over * over);
                    const osg::Vec2f held = seen({ .mWears = wears, .mLampBody = true, .mExposure = exposure });
                    EXPECT_NEAR(held.x() / whole.x(), share, 1e-3f) << "the wax at the wick";
                    EXPECT_NEAR(held.y() / whole.y(), share, 1e-3f) << "the light's hue moved";
                }

                const float table = seen({ .mWears = wears, .mHeight = 100.0f }).x();
                EXPECT_NEAR(seen({ .mWears = wears, .mLampBody = true, .mHeight = 100.0f }).x() / table, 1.0f, 1e-5f)
                    << "the foot of a candlestick";
            }

            // **A light with no model is no model's flame**: beside a Light spell or in a glow a candlestick is lit as
            // its table is.
            for (const std::uint32_t kind : { Shaders::LIGHT_BODILESS, Shaders::LIGHT_FILL })
            {
                SCOPED_TRACE(kind);
                EXPECT_EQ(seen({ .mLampBody = true, .mExposure = 4.0f, .mKind = kind }),
                    seen({ .mExposure = 4.0f, .mKind = kind }));
            }
        }

        /// A bounce lands on a lamp's own model at the flame's worth to a bounce, `SUNLIT_WHITE`, whatever the
        /// exposure, as it carries an added texel (`GatherRun::mFlameWhite`).
        ///
        /// A ceiling over a small floor, lit from ten thousand under it by a lamp a million across: the flame fills all
        /// of every landing's view and stands straight under it, so the whole ceiling is lit by one `u`, set to twice
        /// `SUNLIT_WHITE`, and keeps `1 / sqrt(1 + 2^2) = 0.4472` of it. The floor faces away from the lamp and holds
        /// that bounce alone, off the same rays in both frames.
        TEST_F(RtxVisibilityTest, aBounceLandsOnALampsOwnModelAtItsFlamesWorth)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            const auto floorUnder = [&](const bool lampBody, const float exposure) {
                SceneDesc scene(identities);
                addQuad(scene, sheetAt(60.0f, 0.0f));
                scene.addInstance(MeshInstance{ .mMesh = addQuadMesh(scene, sheetAt(4000.0f, 100.0f)),
                    .mMaterial = scene.addMaterial(Material{ .mTwoSided = true }),
                    .mLampBody = lampBody });
                constexpr float source = 1.0e6f;
                const float intensity = 2.0f * Shaders::SUNLIT_WHITE * Shaders::PI * source * source;
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(0.0f, 0.0f, -10000.0f),
                    .mIntensity = osg::Vec3f(intensity, intensity, intensity),
                    .mReach = 1.0e8f,
                    .mSourceRadius = source,
                });

                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(osg::Vec3f(0.0f, -10.0f, 50.0f), osg::Vec3f(), 60.0f, size, size, 100000.0f);
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mSun.mIrradiance = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                return shoot(scene, {}, camera, size, { .mFrames = 4, .mExposure = exposure });
            };
            const Frame held = floorUnder(true, 1.0f);
            const float whole = floorUnder(false, 1.0f).mean();
            ASSERT_GT(whole, 0.01f) << "the ceiling lights the floor";
            EXPECT_NEAR(held.mean() / whole, 1.0f / std::sqrt(5.0f), 5e-3f);
            EXPECT_EQ(floorUnder(true, 4.0f).mRadiance, held.mRadiance) << "a bounce took the eye's white";
        }

        /// A bounce is drawn by the cosine, and a half is the number that says so: the one property of the
        /// estimator a uniform sky cannot show. Every other test here fills the sky with one radiance so a
        /// single sample carries no variance, which leaves `cosineDirection` unmeasured; a sky that runs from
        /// horizon to zenith turns the direction itself into the answer.
        ///
        /// The camera's sky fades by `t = sin e / (sin e + cos e)` (`Testing::sHemisphereRamp`) and Malley's
        /// method draws the elevation with the density `sin 2e`, so
        ///
        ///   E[t]   = 1/2, because t(e) + t(90° - e) = 1 and sin 2e is the same at both
        ///   E[t²]  = integral of 2 s c · s² / (s + c)² over [0, 90°] = (pi - 2) / 4
        ///   Var[t] = (pi - 2) / 4 - 1/4 = (pi - 3) / 4,  sd = 0.188144
        ///
        /// A floor of albedo 0.5 under that sky therefore comes back at `0.5 * (horizon + range / 2)` per
        /// channel, spread by `0.5 * |range| * 0.188144`. The mean also tells this estimator from the wrong
        /// one: drawing uniformly over the hemisphere and carrying the cosine as a weight is unbiased as well,
        /// but its directions average `E[t] = integral of t cos e = 1 - ln(1 + sqrt 2) / sqrt 2 = 0.376775`,
        /// an eighth of the sky's range away, seven times the tolerance below at the narrowest range here.
        TEST_F(RtxVisibilityTest, aBounceDrawsItsDirectionByTheCosineAndNotUniformly)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr float samples = float{ size } * size;

            SceneDesc scene(identities);
            addQuad(scene, sheetAt(4000.0f, 0.0f));

            // Three ranges rather than one, and one of them descending, so a test that passed by
            // matching a total or by swapping two channels would not.
            const osg::Vec3f horizon(0.20f, 0.15f, 0.60f);
            const osg::Vec3f zenith(0.80f, 0.65f, 0.15f);

            // As near straight down as `makeCamera` will take, so every ray lands on the floor and
            // every pixel is one bounce off a normal of +z with nothing else in the frame. Nothing
            // stands above the floor either, so every bounce escapes and the sky is the whole answer.
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 300.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
            camera.mSkyHorizon = horizon;
            camera.mSkyZenith = zenith;
            camera.mAmbientFromSky = 1.0f;

            const auto shade = [&](std::uint32_t frame, std::uint32_t accumulate = 0) {
                camera.mFrame = frame;

                Frame drawn = shoot(scene, {}, camera, size, { .mFrames = accumulate });
                EXPECT_EQ(drawn.mHits, size * size);
                return drawn;
            };

            // The mean and the standard deviation of one channel across the frame, in linear.
            const auto measure = [&](const Frame& drawn, std::size_t channel) {
                float sum = 0.0f;
                float squares = 0.0f;
                for (std::size_t i = channel; i < drawn.mRadiance.size(); i += 4)
                {
                    const float linear = drawn.at(i);
                    sum += linear;
                    squares += linear * linear;
                }

                const float mean = sum / samples;
                return std::pair{ mean, std::sqrt(squares / samples - mean * mean) };
            };

            const Frame first = shade(0);
            ASSERT_EQ(first.mRadiance.size(), std::size_t{ size } * size * 4);

            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const auto [mean, spread] = measure(first, channel);
                const float range
                    = zenith[static_cast<std::int32_t>(channel)] - horizon[static_cast<std::int32_t>(channel)];
                const float byTheCosine = 0.5f * (horizon[static_cast<std::int32_t>(channel)] + range * 0.5f);
                const float ifDrawnEvenly = 0.5f * (horizon[static_cast<std::int32_t>(channel)] + range * 0.376775f);

                // One sRGB step at a quarter brightness is 0.004 of linear — a 255th divided by the
                // curve's slope there — and it swamps the sampling standard error, which over 4096
                // samples is `0.5 * |range| * 0.188144 / 64`, at most 0.0009.
                EXPECT_NEAR(mean, byTheCosine, 0.004f) << "channel " << channel << " averages half way up";
                EXPECT_GT(std::abs(mean - ifDrawnEvenly), 0.02f)
                    << "channel " << channel << " is nowhere near the 0.377 an even draw would give";

                EXPECT_NEAR(spread, 0.5f * std::abs(range) * 0.188144f, 0.003f)
                    << "channel " << channel << " is spread by the sky's own variance";
            }

            // The frame index has to move every pixel's draw, or a bounce would be a fixed pattern
            // that no amount of accumulation could average away. Two independent samples land on the
            // same byte only by coincidence — green's range covers some eighty of them here, so a
            // few per cent — and the rest must differ.
            const auto moved = [](const Frame& one, const Frame& other) {
                std::size_t count = 0;
                for (std::size_t i = 1; i < one.mRadiance.size(); i += 4)
                    count += one.byte(i) != other.byte(i) ? 1u : 0u;

                return count;
            };

            EXPECT_GT(moved(first, shade(1)), std::size_t{ size } * size * 9 / 10) << "the frame redraws the bounce";

            // **And three days into a session at sixty, where a float stops telling two frames
            // apart.** The tile's turn is the fraction of `frame * step`; taken in a float, 2^24 and
            // the frame after it are one number, and the two would draw one pattern.
            EXPECT_GT(moved(shade(1u << 24), shade((1u << 24) + 1u)), std::size_t{ size } * size * 9 / 10)
                << "the frame redraws the bounce a session in";

            // What the accumulator is for: averaging drives the error down and leaves the mean alone. Every
            // pixel here has the same normal under the same sky, so its true value is the same number, which
            // makes the spread across the frame the error itself and its fall with the count the whole basis
            // for calling a long run a reference.
            //
            // The reduction is bounded at both ends, both derived. Independent draws divide the standard
            // deviation by `sqrt(64)` = 8 and nothing can do worse, so a floor of eight catches a sum that
            // dropped frames or a turn that stopped turning (a pixel's samples repeating, the spread where one
            // frame left it). The ceiling is sixty-four, what a perfectly stratified sequence would reach, and
            // catches the opposite fault: a tile that failed to upload reads zero everywhere, every pixel draws
            // the same direction, and the spread collapses while the mean stays right. Measured, the reduction
            // is 19 in each channel, past independence because the frames are a golden-ratio sweep of the
            // interval.
            //
            // The mean's tolerance is twenty times tighter than the single-frame one above, and has to be: at
            // sixty-four samples a pixel's values cluster inside a few bytes, so the sRGB step that dominated
            // there no longer limits this. A divisor off by one moves the mean by a sixty-fourth of it, 0.0029
            // at the least, which a tolerance sized for one noisy frame would wave through.
            constexpr std::uint32_t averaged = 64;
            const Frame converged = shade(0, averaged);

            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const auto [mean, spread] = measure(converged, channel);
                const float range
                    = zenith[static_cast<std::int32_t>(channel)] - horizon[static_cast<std::int32_t>(channel)];

                EXPECT_NEAR(mean, 0.5f * (horizon[static_cast<std::int32_t>(channel)] + range * 0.5f), 0.0002f)
                    << "channel " << channel << " keeps its mean when averaged";

                const float alone = 0.5f * std::abs(range) * 0.188144f;
                EXPECT_GT(alone / spread, std::sqrt(float{ averaged }))
                    << "channel " << channel << " converges at least as fast as independent draws";
                EXPECT_LT(alone / spread, float{ averaged })
                    << "channel " << channel << " converges no faster than a perfect sweep";
            }
        }

        /// A glossy floor under an even sky gives back what its two halves reflect toward the eye, whichever
        /// half each pixel's bounce drew: the white furnace, for the specular bounce. The cosine test's floor
        /// and eye with the view narrowed to two degrees, so every pixel sees the floor within 1.6 degrees of
        /// square on, under a sky of one radiance `L` and nothing else: every bounce escapes and a pixel's
        /// expected value is `L` times what the surface reflects toward the eye, read as radiance over four
        /// frames averaged.
        ///
        /// **And as much of a ceiling that glows `L` in the sky's place**, over one bounce ray and two: every bounce
        /// lands, under the weight its draw stored for the landing's stage (`storeBounce`), and each of two rays is
        /// worth half. The ceiling stands 1,000 units up and reaches 100,000 to each side, so what passes its edge is
        /// under
        /// `(1000 / 100000)² = 1e-4` of the floor's cosine. It glows `0.5 * 0.125 * EMISSIVE_INTENSITY`, a half.
        ///
        /// The lobe reflects what `lobeIntegrals` finds square on, compensated off the table: the draw is the
        /// lobe at a cosine of one, where its whole is 0.91440, and the compensation read off the table's node
        /// there, blended across two roughness rows, holds 0.91442, so the expectation carries their ratio,
        /// 2.3e-5 under one.
        ///
        /// - A white metal, `F0 = F90 = 1` and no diffuse half, reflects all of what reaches it: its
        ///   compensation is `1 / whole`, so the frame averages `L` to that ratio. Every pixel draws the lobe,
        ///   so this holds the visible-normal draw, its `G2 / G1` and the compensation. Uncompensated it
        ///   averages `L whole`, 0.043 lower; drawn into the indirect term, the lobe's light would be
        ///   multiplied by a diffuse albedo of nought.
        /// - Half a metal, `m = 128 / 255`: `F0 = 0.04 + 0.96 m` and `c_diff = 1 - m`, each half drawn about
        ///   as often. The lobe reflects its `Es`, from the integrals. The diffuse half reflects
        ///   `c_diff (1 - F)` averaged over the cosine, which square on is closed: the half vector to a
        ///   direction `θ` off the normal is `θ / 2` off it, so with `c = cos(θ / 2)`, `cosθ = 2c² - 1` and
        ///   `sinθ dθ = -4c dc`, the average is `8 ∫ (1 - F(c)) (2c³ - c) dc` over `[1/√2, 1]`. The constant
        ///   part is `(1 - F0)`, since `∫ (2c³ - c) dc = 1/8`; Schlick's takes `8 (F90 - F0) J` off it, with
        ///   `x = 1 - c` and `J = ∫ x⁵ (1 - 5x + 6x² - 2x³) dx` over `[0, 1 - 1/√2]`, 1.0236e-5. A lobe whose
        ///   weight left out its chance (the draw's `1 / p`) would average 0.12 lower.
        ///
        /// 2.5e-3 is four standard errors of independent draws: one frame's pixels spread by 0.135 and 0.162
        /// about their means, so 65536 draws put a mean within 6.3e-4 of its expectation a standard error.
        /// The directions are blue noise and the choice of half a hash; measured, the white metal lands within
        /// 3e-5 and half a metal within 2.6e-4. The rule's own error is 1e-5, and the pixels' cosines (0.9996
        /// at the corners) move the lobe's whole by 8e-6 on average.
        TEST_F(RtxVisibilityTest, aGlossyFloorUnderAnEvenSkyGivesBackWhatItReflects)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 128;
            constexpr float sky = 0.5f;
            constexpr std::uint8_t sRoughness = 128;
            constexpr std::array<std::uint8_t, 4> sWhite{ 255, 255, 255, 255 };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -1.0f, 300.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 2.0f, size, size, 100000.0f);
            camera.mSkyHorizon = osg::Vec3f(sky, sky, sky);
            camera.mSkyZenith = osg::Vec3f(sky, sky, sky);
            camera.mAmbientFromSky = 1.0f;
            ASSERT_EQ(0.5f * 0.125f * Shaders::EMISSIVE_INTENSITY, sky);

            // The red channel's mean across the frame, under the sky or under the ceiling that glows as it does.
            const auto shade = [&](std::uint8_t metal, bool ceiling, std::uint32_t rays) {
                const std::array<std::uint8_t, 4> mapTexel{ metal, sRoughness, 255, 255 };
                const std::array<TextureData, 2> textures{ describeTexel(sWhite, TextureIndex(0)),
                    describeTexel(mapTexel, TextureIndex(1)) };

                SceneDesc scene(identities);
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("white.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("white_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(scene,
                        MeshArrays{
                            .mPositions = sheetAt(4000.0f, 0.0f), .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                    .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse, .mSpecular = map }) });
                Shaders::VisibilityConstants lit = camera;
                if (ceiling)
                {
                    Testing::unlit(lit);
                    scene.addInstance(MeshInstance{
                        .mMesh = Testing::addMesh(
                            scene, MeshArrays{ .mPositions = sheetAt(100000.0f, 1000.0f), .mIndices = sQuadIndices }),
                        .mMaterial = scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f),
                            .mEmissiveColour = osg::Vec3f(0.125f, 0.125f, 0.125f),
                            .mTwoSided = true }) });
                }

                const Frame frame = shoot(scene, textures, lit, size, { .mFrames = 4, .mBounceRays = rays });
                EXPECT_EQ(frame.mHits, size * size);

                double sum = 0.0;
                for (std::size_t at = 0; at < frame.mRadiance.size(); at += 4)
                    sum += static_cast<double>(frame.at(at));

                return sum / (double{ size } * size);
            };

            const float roughness = static_cast<float>(sRoughness) / 255.0f;
            const osg::Vec2f table = specularAlbedoAt(1.0f, roughness);
            const osg::Vec2f squareOn = lobeIntegrals(1.0f, roughness);

            const double whole = squareOn.y();
            const float metal = 128.0f / 255.0f;
            const float reflectance = Shaders::DIELECTRIC_F0 + (1.0f - Shaders::DIELECTRIC_F0) * metal;
            const float edge = Shaders::specularEdge(reflectance);
            const double scattering = 1.0 - double{ metal };

            const double tail = 1.0 - 1.0 / std::numbers::sqrt2;
            const double squared = tail * tail;
            const double fifth = squared * squared * tail;
            const double integral = fifth * tail / 6.0 - 5.0 * fifth * squared / 7.0
                + 6.0 * fifth * squared * tail / 8.0 - 2.0 * fifth * squared * squared / 9.0;
            const double diffuse = scattering
                * ((1.0 - double{ reflectance }) - 8.0 * (double{ edge } - double{ reflectance }) * integral);
            const auto specular
                = static_cast<double>(Shaders::specularAlbedoOf(reflectance, edge, squareOn.x(), squareOn.y())
                    * Shaders::specularCompensation(reflectance, table.y()));
            const double chance = specular / (specular + scattering);

            struct Lit
            {
                bool mCeiling;
                std::uint32_t mRays;
            };
            for (const Lit lit : { Lit{ false, 1 }, Lit{ true, 1 }, Lit{ true, 2 } })
            {
                SCOPED_TRACE(testing::Message()
                    << (lit.mCeiling ? "the ceiling" : "the sky") << " over " << lit.mRays << " bounce rays");
                const double white = shade(255, lit.mCeiling, lit.mRays);
                EXPECT_NEAR(white, double{ sky } * whole / double{ table.y() }, 2.5e-3)
                    << "a white metal gives the light back whole";
                EXPECT_GT(std::abs(white - double{ sky } * whole), 0.04) << "and not the lobe's albedo uncompensated";

                const double half = shade(128, lit.mCeiling, lit.mRays);
                EXPECT_NEAR(half, double{ sky } * (diffuse + specular), 2.5e-3)
                    << "half a metal gives back both halves";
                EXPECT_GT(std::abs(half - double{ sky } * (diffuse + specular * chance)), 0.1)
                    << "and its lobe is divided by the chance it was drawn with";
            }
        }
    }
}
