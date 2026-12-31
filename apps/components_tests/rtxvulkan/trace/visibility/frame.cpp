#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <glm/ext/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <osg/Math>

#include <apps/components_tests/rtx/support/displaycurve.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/sceneholds.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <apps/components_tests/rtxvulkan/support/device/scenestander.hpp>
#include <components/common/containers/rowindex.hpp>
#include <components/common/math/math.hpp>
#include <components/pixels/texturewrap.hpp>
#include <components/rtx/base/index.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/frame/debuglines.hpp>
#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/surfaceview.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/placementtable.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/scene/slot.hpp>
#include <components/rtx/scene/worldtransform.hpp>
#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/shaders/shared/exposure.h>
#include <components/rtxvulkan/trace/tracetuple.hpp>
#include <components/upscaling/upscaling.hpp>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace RtxVulkan::Testing {
namespace {
/// A mesh moved by its instance and a mesh whose vertices were already moved must render to the same
/// bytes. The transform path has a unit test, but every other test here places its geometry with the
/// identity, so a transposed rotation would sail through them; this puts a rotation through the
/// acceleration structure and compares against arithmetic done on the CPU.
TEST_F(RtxVisibilityTest, aRotatedInstanceRendersAsIfItsVerticesHadBeenMoved) {
    Rtx::SceneIdentities identities;
    const glm::mat4 transform = glm::translate(glm::mat4(1.0f), glm::vec3(11.0f, -23.0f, 5.0f))
        * glm::rotate(glm::mat4(1.0f), glm::radians(37.0f), glm::vec3(0.3f, -0.5f, 0.8f))
        * glm::scale(glm::mat4(1.0f), glm::vec3(1.5f, 1.5f, 1.5f));

    const std::array local{
        glm::vec3(-120.0f, 0.0f, -80.0f),
        glm::vec3(120.0f, 0.0f, -80.0f),
        glm::vec3(90.0f, 0.0f, 110.0f),
        glm::vec3(-140.0f, 0.0f, 60.0f),
    };

    Rtx::SceneDesc placedByInstance(identities);
    Rtx::Testing::addQuad(placedByInstance, local, std::nullopt, transform);

    std::array<glm::vec3, 4> moved{};
    for (std::size_t i = 0; i < local.size(); ++i) {
        moved[i] = Common::transformPoint(transform, local[i]);
    }

    Rtx::SceneDesc placedByVertex(identities);
    Rtx::Testing::addQuad(placedByVertex, moved);

    constexpr std::uint32_t size = 64;
    const glm::vec3 centre(11.0f, -23.0f, 5.0f);
    const Rtx::Shaders::VisibilityConstants camera
        = Rtx::Testing::makeCamera(centre - glm::vec3(0.0f, 260.0f, 0.0f), centre, 60.0f, size, size, 10000.0f);

    Frame byInstance;
    Frame byVertex;
    byInstance = shoot(placedByInstance, {}, camera, size);
    const std::uint32_t instanceHits = byInstance.mHits;
    byVertex = shoot(placedByVertex, {}, camera, size);
    const std::uint32_t vertexHits = byVertex.mHits;

    // Both blank would agree for the wrong reason.
    ASSERT_GT(vertexHits, 0u);
    EXPECT_EQ(instanceHits, vertexHits);
    EXPECT_EQ(byInstance.bytes(), byVertex.bytes());
}

/// Parallel rays, and the whole difference between them and a pinhole's. The count is exact, so the
/// arithmetic is the assertion: a sheet fifty units across lies two hundred under an eye looking
/// straight down, and the orthographic box is two hundred across, so pixel `p` of sixty-four samples
/// `100 * ((p + 0.5) / 32 - 1)`, inside twenty-five for `p` in 24..39: sixteen columns and rows,
/// **256 hits**, no pixel near the boundary. A pinhole with a ninety-degree field of view spans four
/// hundred units there, `p` in 28..35, **64 hits**; that the two differ is the point, since a parallel
/// ray that quietly fanned out would still fill a plausible-looking image.
TEST_F(RtxVisibilityTest, anOrthographicCameraSendsItsRaysParallelRatherThanThroughAnEye) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;

    Rtx::SceneDesc scene(identities);
    Rtx::Testing::addQuad(scene, Rtx::Testing::sheetAt(25.0f, -100.0f));

    // Straight down from a hundred units up, so the sheet is two hundred below the eye.
    // `lookAt` needs an up vector that is not the view direction; +Y is the map's own.
    const glm::mat4 view = glm::lookAt(glm::vec3(0.0f, 0.0f, 100.0f), glm::vec3(), glm::vec3(0.0f, 1.0f, 0.0f));

    Frame frame;

    frame = shoot(
        scene, {},
        Rtx::constantsFor(
            Rtx::makeOrthographicCameraFromView(view, 200.0f, 200.0f, size, size, 1.0f, 10000.0f).value(),
            Rtx::SceneOrigin()
        ),
        size
    );
    const std::uint32_t parallel = frame.mHits;

    frame = shoot(
        scene, {},
        Rtx::constantsFor(Rtx::makeCameraFromView(view, 90.0f, size, size, 1.0f, 10000.0f).value(), Rtx::SceneOrigin()),
        size
    );
    const std::uint32_t pinhole = frame.mHits;

    EXPECT_EQ(parallel, 16u * 16u);
    EXPECT_EQ(pinhole, 8u * 8u);
    EXPECT_NE(parallel, pinhole);
}

/// **A frame drawn while its own tuple's kernels are still being made is the frame they draw**, value for
/// value: it runs the whole tuple's (`TraceKernels::tupleFor`), which compute what each tuple's would, a
/// constant a tuple sets false standing in front of a test the frame already answers no. The path a player's
/// first frames take. A wall under the sun has no sea, no map and no relief, the tuple furthest from the
/// whole one; a flooded bed seen at a graze through the water has the sea's stages too.
TEST_F(RtxVisibilityTest, aFrameDrawnThroughTheWholeTupleIsTheFrameItsOwnTupleDraws) {
    constexpr std::uint32_t size = 64;

    /// Says the tuples made again however the test ends, since the renderer is every test's.
    struct Unmade {
        explicit Unmade(Testing::RendererProbe& probe)
            : mProbe(probe) {
            mProbe.setTuplesMade(false);
        }

        Unmade(const Unmade&) = delete;
        Unmade& operator=(const Unmade&) = delete;

        ~Unmade() { mProbe.setTuplesMade(true); }

        Testing::RendererProbe& mProbe;
    };

    for (const bool sea : { false, true }) {
        SCOPED_TRACE(sea ? "with a sea" : "with no sea");
        Rtx::SceneIdentities identities;
        const Rtx::SceneDesc scene = sea ? makeFlooded(identities, 4000.0f, 200.0f) : makeWall(identities);
        Rtx::Shaders::VisibilityConstants camera
            = sea ? grazingTheWater(size) : wallCamera(size, glm::vec3(2.0f, 1.5f, 1.0f));
        if (sea) {
            litThroughWater(camera);
        }

        mProbe.setTuplesMade(true);
        const Frame own = shoot(scene, {}, camera, size);
        ASSERT_GT(own.mHits, 0u);
        EXPECT_EQ(mProbe.getTupleWanted(), std::nullopt) << "a frame found its tuple unmade with every one made";
        const Frame whole = [&] {
            const Unmade unmade(mProbe);
            Frame drawn = shoot(scene, {}, camera, size);
            EXPECT_EQ(mProbe.getTupleWanted(), (TraceTuple{ .mSea = sea, .mClass = StageClass::Plain }))
                << "the frame found its own tuple made, or is of another tuple than the scene says";
            return drawn;
        }();
        EXPECT_EQ(whole.mHits, own.mHits);
        EXPECT_EQ(whole.mRadiance, own.mRadiance);
    }
}

/// The same scene with the camera turned around. Nothing is in front of it, so nothing is hit
/// — the check that the pass reports geometry rather than reporting that it ran.
TEST_F(RtxVisibilityTest, aCameraFacingAwayHitsNothingAndTheImageIsAllSky) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;
    Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, -200.0f, 0.0f), 60.0f, size, size, 10000.0f
    );

    // A sky with green in it and nothing else, so that "this is sky" and "this is the
    // grey wall" cannot be confused: the wall is grey through every channel.
    camera.mSkyHorizon = glm::vec3(0.0f, 0.25f, 0.0f);
    camera.mSkyZenith = glm::vec3(0.0f, 0.25f, 0.0f);

    const Frame frame = shoot(makeWall(identities), {}, camera, size);
    EXPECT_EQ(frame.mHits, 0u);

    // Flat, so every pixel is the same byte: 1.055 * 0.25^(1/2.4) - 0.055 = 0.537099, which
    // is 137 of 255.
    ASSERT_EQ(frame.mRadiance.size(), std::size_t{ size } * size * 4);
    for (std::size_t i = 0; i < frame.mRadiance.size(); i += 4) {
        ASSERT_EQ(frame.byte(i), 0) << "red at pixel " << i / 4;
        ASSERT_EQ(frame.byte(i + 1), 137) << "green at pixel " << i / 4;
    }
}

/// A wall bigger than the field of view leaves no room for sky. At a hundred units from a sixty-degree
/// camera the frame is 2 * 100 * tan(30) = 115 units tall and the wall is four hundred, so every ray
/// lands on it. The colour is exact too: the wall wears the tests' grey with no map, a linear albedo of
/// 0.5, which the shader encodes as 1.055 * 0.5^(1/2.4) - 0.055 = 0.735, 187 of 255. A surface with no
/// map is its material's colour, as the game draws one: the texel under it is white, so a wall with no
/// material at all is 255.
TEST_F(RtxVisibilityTest, aWallLargerThanTheFrameIsHitByEveryRay) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;
    Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f
    );

    const Frame frame = shoot(makeWall(identities), {}, camera, size, Shot{ .mShow = Rtx::SurfaceView::Albedo });
    EXPECT_EQ(frame.mHits, size * size);

    ASSERT_EQ(frame.mRadiance.size(), std::size_t{ size } * size * 4);
    for (std::size_t i = 0; i < frame.mRadiance.size(); i += 4) {
        ASSERT_NEAR(frame.byte(i), 187, 1) << "red at pixel " << i / 4;
        ASSERT_NEAR(frame.byte(i + 1), 187, 1) << "green at pixel " << i / 4;
        ASSERT_NEAR(frame.byte(i + 2), 187, 1) << "blue at pixel " << i / 4;
    }

    Rtx::SceneDesc bare(identities);
    Rtx::Testing::addQuad(bare, Rtx::Testing::sWallQuad, sNoRow);
    const Frame white = shoot(bare, {}, camera, size, Shot{ .mShow = Rtx::SurfaceView::Albedo });
    for (std::size_t channel = 0; channel < 3; ++channel) {
        EXPECT_EQ(white.byte(centreValueOf(size) + channel), 255) << "channel " << channel;
    }

    // The same frame, measured rather than held, with the arithmetic worked out by hand: a flat frame
    // is the one input whose exposure can be, and doing it goes through the binning, which a check
    // against "it got darker" would not cover.
    //
    // Luminance 0.5 has `log2` -1 and the histogram places it at `uint((-1 + 10) / span * 254) + 1`, the
    // span being `16 + log2 DAYLIGHT_GAIN` stops. Every lit pixel lands in that one bin, so the reduction
    // reads back its lower edge: at a gain of one, bin 143 and `(143 - 1) / 254 * 16 - 10 = -1.055118`,
    // a luminance of 0.481258 (the quantisation, not a mistake). The key over that to the adaptation
    // power is `(0.18 / 0.481258)^0.75 = 0.478268`, times two to the compensation (a frame built by hand
    // has no day to adapt to); the contrast grade multiplies by `(0.5 * exposure / 0.18)^(contrast - 1)`
    // and the saturation grade leaves a grey where it is.
    //
    // At a compensation of nought and a contrast of one the frame reaches the curve at 0.239134 linear.
    // The curve takes its 0.04 shadow offset off (0.239134 is past three times it) and leaves the rest,
    // being far under the compression point: `1.055 * 0.199134^(1/2.4) - 0.055 = 0.483578`, 123 of 255.
    // Worked out from the dials and not written as 123, so a look tuned in `look.h` leaves this test
    // holding the arithmetic and not the old look.
    const float metered = Shaders::binLuminance(static_cast<float>(Shaders::luminanceBin(0.5f)));
    const float exposure = std::exp2(Rtx::Shaders::EXPOSURE_COMPENSATION)
        * std::pow(Rtx::Shaders::EXPOSURE_KEY / metered, Rtx::Shaders::EXPOSURE_ADAPTATION);
    const float exposed = 0.5f * std::clamp(exposure, Rtx::Shaders::EXPOSURE_MIN, Rtx::Shaders::EXPOSURE_MAX);
    const std::uint8_t expected = Rtx::Testing::displayedGrey(exposed);

    std::vector<std::uint8_t> measured;
    renderPicture(makeWall(identities), {}, camera, size, measured, Shot{ .mShow = Rtx::SurfaceView::Albedo });

    ASSERT_EQ(measured.size(), frame.mRadiance.size());
    for (std::size_t i = 0; i < measured.size(); i += 4) {
        ASSERT_NEAR(measured[i], expected, 1) << "red at pixel " << i / 4;
        ASSERT_NEAR(measured[i + 1], expected, 1) << "green at pixel " << i / 4;
        ASSERT_NEAR(measured[i + 2], expected, 1) << "blue at pixel " << i / 4;
    }
}

/// **A run of shared indices is written for whichever of its meshes stays** (`SharedIndices`): two quads
/// name one run of six indices, and the one that made it is freed before the scene is handed over. The wall
/// that stays is hit by every ray, as its own indices would have it; with the run riding its maker's arrival
/// the wall's structure was built over indices nothing wrote.
TEST_F(RtxVisibilityTest, aSharedIndexRunIsWrittenThoughTheMeshThatMadeItWent) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 16;
    const Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f
    );

    Rtx::SceneDesc scene(identities);
    const auto shared = [&](std::span<const glm::vec3> corners) {
        return Rtx::Testing::addMesh(
            scene,
            Rtx::MeshArrays{ .mPositions = corners, .mIndices = Rtx::Testing::sQuadIndices, .mSharedIndices = true }
        );
    };
    const Rtx::MeshIndex maker = shared(Rtx::Testing::sUnitQuad);
    const Rtx::MeshIndex wall = shared(Rtx::Testing::sWallQuad);
    scene.addInstance(Rtx::MeshInstance{ .mMesh = wall, .mMaterial = Rtx::Testing::addGrey(scene) });
    Rtx::Testing::letGoMesh(scene, maker);
    scene.compact();
    ASSERT_EQ(scene.meshes().getRows()[wall].mIndices.mCount, 6u);

    EXPECT_EQ(shoot(scene, {}, camera, size, Shot{ .mShow = Rtx::SurfaceView::Albedo }).mHits, size * size);
}

/// The player's gamma over the picture: every byte where the picture at a gamma of one says it can be,
/// and some byte lifted. An interval and not a tolerance: at a gamma of one the byte `b` says only that
/// `v` was within half a step of `b / 255`; at a gamma of two the store is of `v^(1/2)`, between the
/// square roots of that interval's ends, floored and ceilinged because a `UNORM` store may round either
/// way. The exposures run the wall from its darks, where a gamma does most, to its middle.
TEST_F(RtxVisibilityTest, theGammaRaisesEveryByteToThePowerOfOneOverIt) {
    constexpr std::uint32_t size = 16;
    const Rtx::Shaders::VisibilityConstants camera = wallCamera(size, glm::vec3(1.0f, 1.0f, 1.0f));

    bool lifted = false;
    for (const float exposure : { 0.01f, 0.05f, 0.25f, 1.0f }) {
        Rtx::SceneIdentities identities;
        std::vector<std::uint8_t> plain;
        shoot(makeWall(identities), {}, camera, size, Shot{ .mExposure = exposure });
        mRenderer.readPixels(plain);

        std::vector<std::uint8_t> raised;
        shoot(makeWall(identities), {}, camera, size, Shot{ .mExposure = exposure, .mGamma = 2.0f });
        mRenderer.readPixels(raised);

        ASSERT_EQ(plain.size(), std::size_t{ size } * size * 4);
        ASSERT_EQ(raised.size(), plain.size());
        for (std::size_t i = 0; i < plain.size(); ++i) {
            if (i % 4 == 3) {
                ASSERT_EQ(raised[i], plain[i]) << "the gamma moved the alpha of pixel " << i / 4;
                continue;
            }

            const auto stored = static_cast<double>(plain[i]);
            const double low = std::max(0.0, (stored - 0.5) / 255.0);
            const double high = std::min(1.0, (stored + 0.5) / 255.0);
            ASSERT_GE(static_cast<double>(raised[i]), std::floor(255.0 * std::sqrt(low)))
                << "value " << i << " was " << stored << " at an exposure of " << exposure;
            ASSERT_LE(static_cast<double>(raised[i]), std::ceil(255.0 * std::sqrt(high)))
                << "value " << i << " was " << stored << " at an exposure of " << exposure;
            lifted = lifted || raised[i] > plain[i];
        }
    }

    EXPECT_TRUE(lifted) << "a gamma of two lifted nothing";
}

/// The bloom weighs a frame by the exposure that frame's curve maps it with, and not by the one before
/// it. A bright patch over a black sky, whose rim is where the Karis average weighs a bright tap
/// against dark ones: each weight is `1 / (1 + luma × exposure)`, so the rim's halving and the veil
/// the curve lays from it move with the exposure. One frame at a fixed exposure of one after a frame at
/// a hundredth equals one after a frame at one, where a pyramid weighed by what the buffer held from
/// the frame before differs at the rim.
TEST_F(RtxVisibilityTest, theBloomWeighsAFrameByItsOwnExposure) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 32;

    Rtx::SceneDesc scene(identities);
    Rtx::Testing::addQuad(scene, Rtx::Testing::uprightQuadAt(20.0f, 0.0f));

    Rtx::Shaders::VisibilityConstants camera = wallCamera(size, glm::vec3(8.0f, 8.0f, 8.0f));
    camera.mSkyHorizon = glm::vec3();
    camera.mSkyZenith = glm::vec3();

    const auto after = [&](const float before) {
        shoot(scene, {}, camera, size, Shot{ .mExposure = before });
        shoot(scene, {}, camera, size, Shot{ .mSetScene = false });
        std::vector<std::uint8_t> shown;
        mRenderer.readPixels(shown);
        return shown;
    };

    const std::vector<std::uint8_t> afterDim = after(0.01f);
    const std::vector<std::uint8_t> afterSame = after(1.0f);
    ASSERT_EQ(afterDim.size(), std::size_t{ size } * size * 4);
    EXPECT_EQ(afterDim, afterSame) << "the pyramid was weighed by the frame before's exposure";
}

/// The dither keeps a flat grey's mean inside the byte the curve rounds it to, a step either way at
/// most, and grey, and a mean that follows the curve's level within that byte.
///
/// The white wall under the albedo view reaches the curve at the exposure, so the curve stores a level
/// `v` and, undithered, the byte `round(v)`. The dither adds `d`, triangular over `(-1, 1)` steps, so a
/// byte is `v + d` rounded: never more than a step from `round(v)`, and of mean `v` exactly, since the
/// first moment of a triangular dither's rounding error is nought for every `v`. The frame is the
/// tile's own 64 square, so each frame draws every one of its 4096 ranks once and the mean of the bytes
/// is `v` to well under a hundredth of a step.
///
/// Three levels inside one byte, from the host's curve: 109.7, 110 and 110.3. The device's curve stands
/// up to 0.05 of a step from the host's here (its own arithmetic and the veil's), so the test takes the
/// level from nowhere: each mean must lie within the half step about the byte the undithered picture
/// stored, and the three must rise with the exposure, three tenths of a step apart. Undithered, all
/// three are one byte, 110.
TEST_F(RtxVisibilityTest, theDitherKeepsAFlatGreysMeanInsideItsByte) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = Rtx::Shaders::BLUE_NOISE_EXTENT;
    constexpr std::uint32_t frames = 4;
    const Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f
    );
    Rtx::SceneDesc bare(identities);
    Rtx::Testing::addQuad(bare, Rtx::Testing::sWallQuad, sNoRow);

    constexpr std::int32_t byte = 110;
    double previousMean = 0.0;
    for (const float level : { 109.7f, 110.0f, 110.3f }) {
        const float exposure = Rtx::Testing::greyForLevel(level);

        std::vector<std::uint8_t> plain;
        shoot(bare, {}, camera, size, Shot{ .mExposure = exposure, .mShow = Rtx::SurfaceView::Albedo });
        mRenderer.readPixels(plain);
        ASSERT_EQ(plain.size(), std::size_t{ size } * size * 4);
        for (std::size_t i = 0; i < plain.size(); ++i) {
            ASSERT_EQ(plain[i], i % 4 == 3 ? 255 : byte) << "undithered value " << i << " at " << level;
        }

        double sum = 0.0;
        std::array<std::size_t, 3> counts{};
        std::vector<std::uint8_t> previous;
        std::size_t turned = 0;
        std::vector<std::uint8_t> pixels;
        shoot(
            bare, {}, camera, size,
            Shot{ .mFrames = frames,
                .mAverage = false,
                .mExposure = exposure,
                .mShow = Rtx::SurfaceView::Albedo,
                .mDither = true,
                .mEachFrame = [&](const Frame&) {
                    mRenderer.readPixels(pixels);
                    ASSERT_EQ(pixels.size(), plain.size());
                    for (std::size_t i = 0; i < pixels.size(); i += 4) {
                        ASSERT_EQ(pixels[i + 1], pixels[i]) << "green apart from red at pixel " << i / 4;
                        ASSERT_EQ(pixels[i + 2], pixels[i]) << "blue apart from red at pixel " << i / 4;
                        ASSERT_EQ(pixels[i + 3], 255) << "the dither reached the alpha of pixel " << i / 4;
                        const std::int32_t step = std::int32_t{ pixels[i] } - byte;
                        ASSERT_LE(std::abs(step), 1) << "pixel " << i / 4 << " at " << level;
                        // An index from signed steps, whole and in range before it is widened.
                        // NOLINTNEXTLINE(bugprone-misplaced-widening-cast)
                        ++counts[static_cast<std::size_t>(step + 1)];
                        sum += pixels[i];
                        turned += !previous.empty() && previous[i] != pixels[i] ? 1 : 0;
                    }
                    previous = pixels;
                } }
        );

        const double mean = sum / (static_cast<double>(frames) * size * size);
        EXPECT_GT(mean, byte - 0.5) << "at " << level;
        EXPECT_LT(mean, byte + 0.5) << "at " << level;
        EXPECT_GT(mean, previousMean) << "the mean did not rise with the level at " << level;
        previousMean = mean;
        EXPECT_GT(counts[0], 0u) << "no byte under the curve's at " << level;
        EXPECT_GT(counts[2], 0u) << "no byte over the curve's at " << level;
        EXPECT_GT(turned, 0u) << "the dither stood still over the frames at " << level;
    }
}

/// A summed frame's picture at sixteen bits a channel is its bytes' picture with the fraction the byte
/// rounded off still in it, undithered. The white wall under the albedo view, held at an exposure,
/// reaches the curve as one level `v` at every pixel and frame, so two frames summed are `v` again.
/// The byte is `round(v)` and the sixteen-bit sample `round(257 v)`, one float stored twice, so the
/// sample over 257 is within half a level of the byte, a 257th of it, plus the sample's own half step.
/// The three levels of the dither's test, 109.7, 110 and 110.3, are one byte and three samples 77 apart
/// by the host's curve: they rise where the bytes stand still. With the dither on the bytes scatter and
/// the samples do not, the second store being undithered.
TEST_F(RtxVisibilityTest, aSummedFramesPictureIsWrittenAtSixteenBitsBesideItsBytes) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 16;
    const Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f
    );
    Rtx::SceneDesc bare(identities);
    Rtx::Testing::addQuad(bare, Rtx::Testing::sWallQuad, sNoRow);

    std::int32_t previous = 0;
    std::size_t scattered = 0;
    for (const float level : { 109.7f, 110.0f, 110.3f }) {
        const float exposure = Rtx::Testing::greyForLevel(level);
        shoot(
            bare, {}, camera, size,
            Shot{ .mFrames = 2, .mExposure = exposure, .mShow = Rtx::SurfaceView::Albedo, .mDither = true }
        );

        std::vector<std::uint8_t> bytes;
        mRenderer.readPixels(bytes);
        std::vector<std::uint16_t> samples;
        mRenderer.readDeepPixels(samples);
        ASSERT_EQ(samples.size(), std::size_t{ size } * size * 4);
        ASSERT_EQ(bytes.size(), samples.size());

        const std::int32_t sample = samples[0];
        for (std::size_t i = 0; i < samples.size(); ++i) {
            if (i % 4 == 3) {
                ASSERT_EQ(samples[i], 65535) << "alpha at pixel " << i / 4;
                continue;
            }
            ASSERT_EQ(samples[i], sample) << "the sixteen bits are not one value at " << level;
            ASSERT_LE(std::abs(bytes[i] - 110), 1) << "the dithered byte at " << level;
            scattered += bytes[i] != 110 ? 1 : 0;
        }
        EXPECT_NEAR(sample / 257.0, 110.0, 0.5 + 0.5 / 257.0) << "at " << level;
        EXPECT_GT(sample, previous) << "the sample did not rise with the level at " << level;
        previous = sample;
    }
    EXPECT_GT(scattered, 0u) << "the bytes were not dithered, so the test shows nothing of the second store";

    // **A mode that shows at the same size keeps the picture and its sixteen bits**: the
    // output's images are the present target's, and a mode changes only what is traced.
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint16_t> samples;
    mRenderer.readPixels(bytes);
    mRenderer.readDeepPixels(samples);
    mRenderer.setUpscale(Upscaling::Upscale::Quality);
    std::vector<std::uint8_t> kept;
    std::vector<std::uint16_t> keptSamples;
    mRenderer.readPixels(kept);
    mRenderer.readDeepPixels(keptSamples);
    mRenderer.setUpscale(Upscaling::Upscale::Off);
    EXPECT_EQ(kept, bytes) << "a change of mode blanked the picture";
    EXPECT_EQ(keptSamples, samples) << "a change of mode dropped the sixteen-bit picture";
}

/// A wall smaller than the frame leaves sky around it, and the count is the area it covers. The frame
/// is 115.47 units tall at a hundred units, so a wall 60 across covers 60 / 115.47 of the image in each
/// direction: 0.5196 squared, 27.0% of 4096 pixels, 1106, give or take the pixels the edge falls inside.
TEST_F(RtxVisibilityTest, aWallSmallerThanTheFrameCoversTheAreaItSubtends) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;

    const std::array positions = Rtx::Testing::uprightQuadAt(30.0f, 0.0f);

    Rtx::SceneDesc scene(identities);
    const Rtx::MeshIndex mesh = Rtx::Testing::addQuadMesh(scene, positions);
    scene.addInstance(Rtx::MeshInstance{ .mMesh = mesh });

    const Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f
    );

    const Frame frame = shoot(scene, {}, camera, size);
    const std::uint32_t hits = frame.mHits;

    const float covered = 30.0f / Rtx::Testing::sCardHalfExtent;
    const auto expected = static_cast<std::uint32_t>(covered * covered * size * size);

    // Within a pixel of edge on each side of a 33-pixel square.
    const double tolerance = 2.0 * static_cast<double>(covered) * size + 4.0;
    EXPECT_NEAR(static_cast<double>(hits), static_cast<double>(expected), tolerance);
}

/// Which way the jitter moves the picture, which is the half that looks fine wrong. A wrong sign still
/// antialiases, so nothing about a smoothed edge catches one; an edge and a direction do: a wall
/// covering the left half of the frame, and a sample point moved right, loses exactly one column of
/// hits. Half a pixel exactly, so the answer is a whole column and no pixel lands on the boundary.
TEST_F(RtxVisibilityTest, theJitterMovesTheSampleTheWayTheImageIsIndexed) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;

    // The frame is 2 * 100 * tan(30) = 115.47 units across at the wall, which is 1.8042 to
    // the pixel. The wall's edge is put a quarter of a pixel right of the image's centre
    // line — 0.4510 units — so that it falls between the boundary and the first column right
    // of it, and a half-pixel move takes exactly one column across it.
    constexpr float edge = 0.4510f;
    const std::array half{
        glm::vec3(-4000.0f, 0.0f, -4000.0f),
        glm::vec3(edge, 0.0f, -4000.0f),
        glm::vec3(edge, 0.0f, 4000.0f),
        glm::vec3(-4000.0f, 0.0f, 4000.0f),
    };

    Rtx::SceneDesc scene(identities);
    Rtx::Testing::addQuad(scene, half);

    Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f
    );

    const auto covered = [&](float acrossX) {
        const Frame frame = shoot(scene, {}, camera, size, Shot{ .mOffset = glm::vec2(acrossX, 0.0f) });
        return frame.mHits;
    };

    const std::uint32_t centred = covered(0.0f);
    ASSERT_GT(centred, 0u);
    ASSERT_LT(centred, size * size) << "the wall has to cover part of the frame and not all";

    // **Asymmetric on purpose, because that is what carries the sign.** The first column
    // right of the edge samples a quarter pixel past it, so moving left by half a pixel
    // brings that column onto the wall and moving right by half a pixel changes nothing at
    // all. Invert either axis and the two swap.
    EXPECT_EQ(covered(-0.5f), centred + size) << "half a pixel left gains one column";
    EXPECT_EQ(covered(0.5f), centred) << "and half a pixel right crosses nothing";

    // **A shifted picture moves the other way round**: the wall with it. One pixel in clip
    // units is two over the 64 across, and the edge then stands a pixel and a quarter right
    // of the centre line, or three quarters left of it.
    Rtx::shiftPicture(camera.mEyes.mWorld, glm::vec2(2.0f / size, 0.0f));
    EXPECT_EQ(covered(0.0f), centred + size) << "the picture a pixel right";
    Rtx::shiftPicture(camera.mEyes.mWorld, glm::vec2(-2.0f / size, 0.0f));
    EXPECT_EQ(covered(0.0f), centred - size) << "and a pixel left";
}

/// Jitter and the reference mode together, which is the only thing jitter is good for. One jittered
/// frame is a frame sampled slightly wrong; what the sequence buys is what several cover between them:
/// over sixteen frames the sample points spread across the pixel, so a pixel the edge cuts through
/// averages the two sides in proportion to their coverage, where unjittered every frame samples the
/// same point. The edge is a quarter of a pixel off the centre line, so the column it crosses is three
/// quarters wall and one quarter sky and cannot come out as either.
TEST_F(RtxVisibilityTest, jitteredFramesAverageIntoAnAntialiasedEdge) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;
    constexpr float edge = 0.4510f;

    const std::array half{
        glm::vec3(-4000.0f, 0.0f, -4000.0f),
        glm::vec3(edge, 0.0f, -4000.0f),
        glm::vec3(edge, 0.0f, 4000.0f),
        glm::vec3(-4000.0f, 0.0f, 4000.0f),
    };

    Rtx::SceneDesc scene(identities);
    Rtx::Testing::addQuad(scene, half);

    Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f
    );

    // Green sky, so the wall's grey and the sky cannot be confused, and a pixel that mixed
    // them reads as neither.
    camera.mSkyHorizon = glm::vec3(0.0f, 0.25f, 0.0f);
    camera.mSkyZenith = glm::vec3(0.0f, 0.25f, 0.0f);

    // The last column the wall covers, and the first one past it.
    constexpr std::size_t row = std::size_t{ size / 2 } * size;
    const auto redAt = [](const Frame& drawn, std::size_t column) {
        return static_cast<std::int32_t>(drawn.byte((row + column) * 4));
    };

    const Frame hard = shoot(scene, {}, camera, size, { .mFrames = 16, .mShow = Rtx::SurfaceView::Albedo });

    const Frame soft
        = shoot(scene, {}, camera, size, { .mFrames = 16, .mJitter = true, .mShow = Rtx::SurfaceView::Albedo });

    // Unjittered, every one of the sixteen samples the same point, so the two columns are
    // the wall's byte and the sky's with nothing between them.
    EXPECT_NEAR(redAt(hard, size / 2 - 1), 187, 1) << "wall";
    EXPECT_EQ(redAt(hard, size / 2), 0) << "sky, which has no red in it";

    // Jittered, the column the edge crosses is part of each. Red comes only from the wall,
    // so anything between nothing and the wall's own byte is the edge being resolved.
    EXPECT_NEAR(redAt(soft, size / 2 - 1), 187, 1) << "still wall a whole pixel in";
    EXPECT_GT(redAt(soft, size / 2), 10) << "the edge column picked up some wall";
    EXPECT_LT(redAt(soft, size / 2), 180) << "and did not become it";
}

/// Motion vectors, which can be plausible and wrong in three separate ways, so all three are asserted:
/// a still camera leaves every pixel where it is; a camera that only turns moves a surface by an amount
/// independent of its distance; a camera that steps moves a near surface further than a far one.
///
/// The same pixel at two depths and not two pixels at one depth: a perspective rotation is not a
/// uniform slide (a point at the frame's edge moves further than one at its centre, screen position
/// going as the tangent), so comparing two places in one frame would call that a depth error.
///
/// The step: moving the eye `s` sideways leaves the point now straight ahead `s` to the side of where
/// the eye was, so its old screen position had `tan(angle) = s / d`. The basis carries `tan(30)` as its
/// half width, so that is `(s / d) / tan(30)` in a coordinate running -1 to 1, and 32 pixels to the
/// unit: `55.426 * s / d`. Four units at two hundred is 1.1085 pixels, at four hundred 0.5543.
///
/// Through the arms' own eye the step reprojects through the arms' own plane: the same four units at
/// two hundred on a wall placed as first person, seen through arms at ninety degrees under a
/// sixty-degree world. `mArmsSpread` is `1 / tan(30)`, so the old screen position is
/// `(s / d) / tan(30) / (1 / tan(30)) = s / d`, 0.64 pixels where the world's plane would read 1.1085.
TEST_F(RtxVisibilityTest, aMotionVectorSaysWhereItsSurfaceWasAndNotWhereTheWorldIs) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;
    constexpr std::size_t centre = centreOf(size);

    /// The centre pixel's motion after the camera moves from `somewhere`, looking along +y,
    /// to `somewhere + eye` looking at `somewhere + at`.
    const auto motionFrom = [&](const glm::vec3& somewhere, float away, const glm::vec3& eye, const glm::vec3& at) {
        Rtx::SceneDesc scene(identities);
        std::array<glm::vec3, 4> wall = Rtx::Testing::wallAt(away);
        for (glm::vec3& corner : wall) {
            corner += somewhere;
        }

        Rtx::Testing::addQuad(scene, wall);

        const Rtx::Shaders::VisibilityConstants first = Rtx::Testing::makeCamera(
            somewhere, somewhere + glm::vec3(0.0f, 100.0f, 0.0f), 60.0f, size, size, 1000000.0f
        );

        const Frame frame = shoot(scene, {}, first, size);
        EXPECT_EQ(frame.mHits, size * size) << "at " << away;

        mProbe.traceFrame(
            Rtx::Testing::makeCamera(somewhere + eye, somewhere + at, 60.0f, size, size, 1000000.0f),
            Rtx::FrameOptions{}
        );

        std::vector<float> motion;
        mProbe.readChannel(Rtx::Channel::Motion, motion);
        return glm::vec3(motion[centre * 4], motion[centre * 4 + 1], motion[centre * 4 + 2]);
    };

    /// The same, at the origin, where a formulation that subtracts world points still works.
    const auto motionAt
        = [&](float away, const glm::vec3& eye, const glm::vec3& at) { return motionFrom(glm::vec3(), away, eye, at); };

    // **A still camera.** An unproject followed by a project with a float rounding between
    // them, so this is not exactly zero and must not be far from it.
    {
        const glm::vec3 held = motionAt(200.0f, glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f));

        EXPECT_NEAR(held.x, 0.0f, 1e-3f) << "a frame that did not move";
        EXPECT_NEAR(held.y, 0.0f, 1e-3f);
        EXPECT_EQ(held.z, 0.0f) << "and its distance is its history's to the bit";
    }

    // A still eye standing on a surface, which a ray meets at a distance of nought: the offset and the
    // step are both nought, so the quotient that measures the surface against its history is `0 / 0`.
    // `shoot` holds that no module stored a value that is not finite. Whether a ray commits a hit at
    // nought is the driver's: AMD's Windows driver commits every one here, NVIDIA's none.
    {
        Rtx::SceneDesc scene(identities);
        Rtx::Testing::addQuad(scene, Rtx::Testing::wallAt(0.0f));

        shoot(
            scene, {},
            Rtx::Testing::makeCamera(glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f), 60.0f, size, size, 1000000.0f), size
        );

        std::vector<float> motion;
        mProbe.readChannel(Rtx::Channel::Motion, motion);
        EXPECT_EQ(motion[centre * 4 + 2], 0.0f) << "a surface at the eye stands where its history did";
    }

    // A still camera that jitters, which is every frame an upscaler ever sees. Where in its pixel a
    // frame sampled says nothing about where the surface went, so this is the same zero as above, and a
    // separate case because the ray that found the surface carries the offset and the pixel it is
    // compared against does not. Two different terms of the sequence, since a wrong answer that was the
    // same both frames would hold an upscaler's history in one wrong place rather than shake it.
    {
        Rtx::SceneDesc scene(identities);
        Rtx::Testing::addQuad(scene, Rtx::Testing::wallAt(200.0f));

        const Rtx::Shaders::VisibilityConstants camera
            = Rtx::Testing::makeCamera(glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f), 60.0f, size, size, 1000000.0f);

        mRenderer.resize(size, size);
        Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, {});

        for (const std::uint32_t frame : { 1u, 2u }) {
            Rtx::Shaders::VisibilityConstants sampled = camera;
            sampled.mFrame = frame;
            mProbe.traceFrame(
                sampled, Rtx::FrameOptions{ .mReconstruction = Rtx::ReconstructionRequest{ .mJitter = true } }
            );
        }

        std::vector<float> motion;
        mProbe.readChannel(Rtx::Channel::Motion, motion);

        // A quarter pixel and better than a third: the second and third Halton terms, which
        // is what a reprojection that carried the jitter would report here.
        EXPECT_NEAR(motion[centre * 4], 0.0f, 1e-3f) << "a jittered frame that did not move";
        EXPECT_NEAR(motion[centre * 4 + 1], 0.0f, 1e-3f);

        // **And a still camera whose picture a script shifted**, which the previous eye
        // carries: a reprojection through the axis alone would put the surface three
        // pixels across and two down from where it stands.
        Rtx::Shaders::VisibilityConstants shifted = camera;
        Rtx::shiftPicture(shifted.mEyes.mWorld, glm::vec2(6.0f / size, 4.0f / size));
        for (const std::uint32_t frame : { 1u, 2u }) {
            shifted.mFrame = frame;
            mProbe.traceFrame(shifted, Rtx::FrameOptions{});
        }

        mProbe.readChannel(Rtx::Channel::Motion, motion);
        EXPECT_NEAR(motion[centre * 4], 0.0f, 1e-3f) << "a shifted frame that did not move";
        EXPECT_NEAR(motion[centre * 4 + 1], 0.0f, 1e-3f);
    }

    // **A camera that steps**, four units along +x. The point now straight ahead was to the
    // right of the old eye, so it comes back positive, and twice as far away halves it.
    {
        const float near = motionAt(200.0f, glm::vec3(4.0f, 0.0f, 0.0f), glm::vec3(4.0f, 100.0f, 0.0f)).x;
        const float far = motionAt(400.0f, glm::vec3(4.0f, 0.0f, 0.0f), glm::vec3(4.0f, 100.0f, 0.0f)).x;

        EXPECT_NEAR(near, 1.1085f, 0.02f) << "two hundred units away";
        EXPECT_NEAR(far, 0.5543f, 0.02f) << "and four hundred";
    }

    // **A camera that walks**, four units along +y toward the wall. The centre ray leans
    // `a = tan 30° / 64` off the axis on two sides, so the point it finds 196 units ahead is
    // `196 sqrt(1 + 2a²)` = 196.0159 off the eye and `sqrt(200² + 2 (196a)²)` = 200.0156 off
    // the last one: 3.9997 farther, which is what the history's distance was measured at.
    {
        const glm::vec3 walked(0.0f, 4.0f, 0.0f);
        const float nearer = motionAt(200.0f, walked, walked + glm::vec3(0.0f, 100.0f, 0.0f)).z;
        const float out
            = motionFrom(glm::vec3(100000.0f, 100000.0f, 0.0f), 200.0f, walked, walked + glm::vec3(0.0f, 100.0f, 0.0f))
                  .z;

        EXPECT_NEAR(nearer, 3.9997f, 0.002f) << "the wall came four units nearer";
        EXPECT_EQ(out, nearer) << "and as near a long way from the origin";
    }

    // The same step a hundred thousand units from the origin, which is where Morrowind actually is (the
    // far corner of the map is past 200,000). The formulation keeps every device-side number small: the
    // only subtraction of two world points happens on the host, between two camera positions a step
    // apart, and the device adds that delta to an offset from its own eye.
    //
    // Taking the difference on the device instead gives bit-identical results at this distance, since
    // the compiler folds `(o + x) - (o - m)` back to `x + m`; so this asserts the answer and does not
    // prove the formulation necessary. It would catch a reprojection that built world-space clip
    // coordinates, whose intermediates really are six figures long.
    {
        const glm::vec3 somewhere(100000.0f, 100000.0f, 0.0f);
        const float near = motionFrom(somewhere, 200.0f, glm::vec3(4.0f, 0.0f, 0.0f), glm::vec3(4.0f, 100.0f, 0.0f)).x;

        EXPECT_NEAR(near, 1.1085f, 0.02f) << "the same two hundred units, a long way from the origin";
    }

    {
        Rtx::SceneDesc scene(identities);
        scene.addInstance(
            Rtx::MeshInstance{ .mMesh = Rtx::Testing::addQuadMesh(scene, Rtx::Testing::wallAt(200.0f)),
                .mClass = Rtx::InstanceClass::FirstPerson }
        );

        Rtx::Shaders::VisibilityConstants first
            = Rtx::Testing::makeCamera(glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f), 60.0f, size, size, 1000000.0f);
        first.mEyes.mArms = Rtx::cameraAtFieldOfView(first.mEyes.mWorld, 90.0f).value();
        shoot(scene, {}, first, size);

        Rtx::Shaders::VisibilityConstants stepped = Rtx::Testing::makeCamera(
            glm::vec3(4.0f, 0.0f, 0.0f), glm::vec3(4.0f, 100.0f, 0.0f), 60.0f, size, size, 1000000.0f
        );
        stepped.mEyes.mArms = Rtx::cameraAtFieldOfView(stepped.mEyes.mWorld, 90.0f).value();
        mProbe.traceFrame(stepped, Rtx::FrameOptions{});

        std::vector<float> motion;
        mProbe.readChannel(Rtx::Channel::Motion, motion);
        std::vector<float> surface;
        mProbe.readChannel(Rtx::Channel::Surface, surface);

        // The centre pixel's ray leans `0.5 / 32` of the half width off the axis either way,
        // which at ninety degrees is `200 sqrt(1 + 2 (1 / 64)^2)` = 200.0488 units.
        EXPECT_NEAR(Rtx::Shaders::surfaceDistance(surface[centre * 2 + 1]), 200.0488f, 0.01f)
            << "the arms' eye did not find the wall";
        EXPECT_TRUE(std::signbit(surface[centre * 2 + 1])) << "the pixel does not say the arms' eye cast it";
        EXPECT_NEAR(motion[centre * 4], 0.64f, 0.02f) << "the arms reprojected through the world's plane";
        EXPECT_NEAR(motion[centre * 4 + 1], 0.0f, 1e-3f);
    }

    // And the sky seen past a see-through arm is the world eye's: the arms faded to half and nothing
    // behind them, under a still camera, so the sky did not move. Carried on along the arms' ray, the
    // centre pixel's sky leaned `0.5 / 32` of the arms' half width `tan(45)` off the axis, which read
    // through the world's plane is `(1 / 64) / tan(30)` = 0.0271 of a half width, `0.0271 * 32` = 0.866 of
    // a pixel where the ray's own centre is 0.5: a motion of 0.366 of a pixel under a still camera.
    {
        Rtx::SceneDesc scene(identities);
        scene.addInstance(
            Rtx::MeshInstance{ .mMesh = Rtx::Testing::addQuadMesh(scene, Rtx::Testing::wallAt(200.0f)),
                .mOpacity = 0.5f,
                .mClass = Rtx::InstanceClass::FirstPerson }
        );

        Rtx::Shaders::VisibilityConstants still
            = Rtx::Testing::makeCamera(glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f), 60.0f, size, size, 1000000.0f);
        still.mEyes.mArms = Rtx::cameraAtFieldOfView(still.mEyes.mWorld, 90.0f).value();
        shoot(scene, {}, still, size);
        mProbe.traceFrame(still, Rtx::FrameOptions{});

        std::vector<float> motion;
        mProbe.readChannel(Rtx::Channel::Motion, motion);
        std::vector<float> surface;
        mProbe.readChannel(Rtx::Channel::Surface, surface);

        EXPECT_EQ(surface[centre * 2], Rtx::Shaders::SURFACE_NO_NORMAL)
            << "the ray peeled the arm and found nothing behind it";
        EXPECT_NEAR(motion[centre * 4], 0.0f, 1e-3f) << "the sky past the arms reprojected through the world's plane";
        EXPECT_NEAR(motion[centre * 4 + 1], 0.0f, 1e-3f);
    }

    // **A camera that only turns**, about its own position and by the same angle whichever
    // wall it is looking at. Distance has no say in what a rotation does.
    {
        const glm::vec3 turned(20.0f, 100.0f, 0.0f);
        const float near = motionAt(200.0f, glm::vec3(), turned).x;
        const float far = motionAt(400.0f, glm::vec3(), turned).x;

        EXPECT_GT(std::abs(near), 1.0f) << "the image slid";
        EXPECT_LT(std::abs(near), size) << "and stayed on screen";
        EXPECT_NEAR(near, far, 0.01f) << "by an amount its distance had no say in";
    }
}

/// **A row laid about another corner than the frame's is traced, resolved and reprojected where it
/// stands, and a frame that takes another corner moves no row.** By the corner at -118 and 12 tiles a
/// wall stands 4,100 east of it, nearest the corner a tile on and laid 4,092 short of that one; the eye
/// stands 4,090 east, nearest the first, two hundred units in front of the wall and ten west of its
/// middle. The centre ray leans `a = tan 30° / 64` off the axis on two sides and finds the wall
/// `200 sqrt(1 + 2a²)` = 200.0163 off.
///
/// The wall then turns 0.02 radians about its own place, the eye still: the ray's point is the mesh's
/// (-6.0015, 200), which stood 3.9985 east of where it is and two hundred off, `55.426 * 3.9985 / 200` =
/// 1.108 pixels. Carried through the row's motion about the frame's corner in place of its own, it
/// would have stood `0.02 * 8192` = 164 units from there. The turned wall crosses the eye's axis
/// 199.84 off, and 0.02 nearer or farther each unit east: the centre ray leans 1.8 units by then, so its
/// distance is 199.86 give or take 0.04.
///
/// And the eye steps ten east, past the half tile, so the frame is laid about the wall's corner and the
/// two blocks' eyes stand 8,182 apart. The eye is in front of the wall's middle, `200 / cos 0.02` =
/// 200.04 off, and the point there stood ten units east of the old eye's axis:
/// `55.426 * 10 / 200.04` = 2.771 pixels. No row is written for it
/// (`aRowIsLaidAboutTheCornerNearestItsOwnPlace`).
TEST_F(RtxVisibilityTest, aRowLaidAboutAnotherCornerThanTheFramesIsTracedAndReprojectedWhereItStands) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;
    constexpr std::size_t centre = centreOf(size);

    const Measures::WorldPosition corner(-118.0 * Rtx::SceneOrigin::sTile, 12.0 * Rtx::SceneOrigin::sTile, 0.0);
    const Measures::WorldPosition stands = corner + glm::dvec3(4100.0, 0.0, 0.0);
    ASSERT_EQ(Rtx::SceneOrigin::nearest(stands).getTile(), glm::ivec2(-117, 12));

    const auto cameraAt = [&](const Measures::WorldPosition& eye) {
        const glm::dmat4 view = glm::lookAt(
            eye.fromOrigin(), (eye + glm::dvec3(0.0, 100.0, 0.0)).fromOrigin(), glm::dvec3(0.0, 0.0, 1.0)
        );
        Rtx::Shaders::VisibilityConstants camera = Rtx::constantsFor(
            Rtx::makeCameraFromView(view, 60.0f, size, size, Rtx::sNearPlane, 1000000.0f).value(),
            Rtx::SceneOrigin::nearest(eye)
        );
        camera.mSkyRamp = Rtx::Testing::sHemisphereRamp;
        return camera;
    };

    struct Seen {
        glm::vec3 mMotion;
        float mDistance = 0.0f;
    };

    const auto seen = [&] {
        std::vector<float> motion;
        mProbe.readChannel(Rtx::Channel::Motion, motion);
        std::vector<float> surface;
        mProbe.readChannel(Rtx::Channel::Surface, surface);
        return Seen{ .mMotion = glm::vec3(motion[centre * 4], motion[centre * 4 + 1], motion[centre * 4 + 2]),
            .mDistance = Rtx::Shaders::surfaceDistance(surface[centre * 2 + 1]) };
    };

    Rtx::SceneDesc scene(identities);
    const Rtx::PlacementIndex wall = scene.addInstance(
        Rtx::MeshInstance{
            .mTransform = Rtx::WorldTransform(glm::translate(glm::dmat4(1.0), stands.fromOrigin())),
            .mMesh = Rtx::Testing::addQuadMesh(scene, Rtx::Testing::wallAt(200.0f)),
        }
    );

    const Measures::WorldPosition eye = corner + glm::dvec3(4090.0, 0.0, 0.0);
    scene.setOrigin(Rtx::SceneOrigin::nearest(eye));
    ASSERT_EQ(scene.getOrigin().getTile(), glm::ivec2(-118, 12));
    const Rtx::Shaders::VisibilityConstants still = cameraAt(eye);
    EXPECT_EQ(still.mOrigin, glm::vec3(4090.0f, 0.0f, 0.0f));
    EXPECT_EQ(still.mOriginTile, glm::ivec2(-118, 12));

    EXPECT_EQ(shoot(scene, {}, still, size).mHits, size * size) << "the wall is not where its row says";
    EXPECT_NEAR(seen().mDistance, 200.0163f, 0.01f);
    mProbe.traceFrame(still, Rtx::FrameOptions{});
    EXPECT_EQ(seen().mMotion.z, 0.0f) << "a row that stood still, about a corner that is not the frame's";

    scene.placements().move(
        wall,
        Rtx::WorldTransform(
            glm::translate(glm::dmat4(1.0), stands.fromOrigin())
            * glm::rotate(glm::dmat4(1.0), 0.02, glm::dvec3(0.0, 0.0, 1.0))
        ),
        Rtx::Stander::Walk
    );
    Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
    scene.placements().advance();
    mProbe.traceFrame(still, Rtx::FrameOptions{});
    const Seen turned = seen();
    EXPECT_NEAR(turned.mMotion.x, 1.108f, 0.02f) << "the turn, carried about the row's own corner";
    EXPECT_NEAR(turned.mMotion.y, 0.0f, 0.02f);
    EXPECT_NEAR(turned.mDistance, 199.86f, 0.05f);

    // The frame after, the row settled where it turned to.
    Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
    scene.placements().advance();
    mProbe.traceFrame(still, Rtx::FrameOptions{});

    const Measures::WorldPosition stepped = eye + glm::dvec3(10.0, 0.0, 0.0);
    scene.setOrigin(Rtx::SceneOrigin::nearest(stepped));
    ASSERT_EQ(scene.getOrigin().getTile(), glm::ivec2(-117, 12));
    const Rtx::Shaders::VisibilityConstants across = cameraAt(stepped);
    EXPECT_EQ(across.mOrigin, glm::vec3(-4092.0f, 0.0f, 0.0f));
    Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
    scene.placements().advance();
    mProbe.traceFrame(across, Rtx::FrameOptions{});
    const Seen walked = seen();
    EXPECT_NEAR(walked.mMotion.x, 2.771f, 0.02f) << "the step, across two corners";
    EXPECT_NEAR(walked.mMotion.y, 0.0f, 0.02f);
    EXPECT_NEAR(walked.mDistance, 200.06f, 0.05f);
}

/// The sky moves when the eye turns and stands still when it walks, and an upscaler is told which.
///
/// A miss stores motion too: the sky does not move when walking but does when looking around, which is
/// most of what a player does, and with nothing stored the upscaler fetches the sky's history from the
/// pixel it occupies and every turn of the head smears it (a field of stars shows it, a gradient does
/// not). The claim is exact: under a rotation about the eye a point lands on screen by its direction
/// and not its distance, so the sky and a wall at any distance move by the same number of pixels.
TEST_F(RtxVisibilityTest, theSkyReprojectsByTheTurnAloneAndAWallAtAnyDistanceAgrees) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;
    constexpr std::size_t centre = centreOf(size);

    /// The centre pixel's motion after the camera moves from the origin, looking along +y, to `eye`
    /// looking at `at`, with a wall `away` units along that axis. A negative `away` puts it behind the
    /// eye: a frame of nothing but sky, which is not a scene with nothing in it, since a renderer with
    /// no geometry has no acceleration structure to trace.
    const auto motion = [&](float away, const glm::vec3& eye, const glm::vec3& at) {
        const std::array wall = Rtx::Testing::wallAt(away);

        Rtx::SceneDesc scene(identities);
        Rtx::Testing::addQuad(scene, wall);

        const Rtx::Shaders::VisibilityConstants first
            = Rtx::Testing::makeCamera(glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f), 60.0f, size, size, 1000000.0f);

        const Frame frame = shoot(scene, {}, first, size);
        const std::uint32_t hit = frame.mHits;
        EXPECT_EQ(hit, away > 0.0f ? size * size : 0u) << "the frame is all wall or all sky";

        mProbe.traceFrame(Rtx::Testing::makeCamera(eye, at, 60.0f, size, size, 1000000.0f), Rtx::FrameOptions{});

        std::vector<float> moved;
        mProbe.readChannel(Rtx::Channel::Motion, moved);
        return glm::vec2(moved[centre * 4], moved[centre * 4 + 1]);
    };

    // **A camera that only turns.** Twenty units across a hundred out is a little over eleven
    // degrees, and every one of these three lands on the same pixel offset.
    const glm::vec3 turned(20.0f, 100.0f, 0.0f);
    const float sky = motion(-500.0f, glm::vec3(), turned).x;
    const float near = motion(200.0f, glm::vec3(), turned).x;
    const float far = motion(400.0f, glm::vec3(), turned).x;

    EXPECT_GT(std::abs(sky), 1.0f) << "the sky slid, which storing nothing could never say";
    EXPECT_LT(std::abs(sky), size) << "and stayed on screen";
    EXPECT_NEAR(sky, near, 0.01f) << "by exactly what a wall two hundred units off moved";
    EXPECT_NEAR(sky, far, 0.01f) << "and four hundred, because a turn does not care";

    // **A camera that only walks.** Now the distances part company and the sky is the one
    // that does not move: it is infinitely far, so a step sideways is nothing beside it.
    const glm::vec3 aside(40.0f, 0.0f, 0.0f);
    const float walkedSky = motion(-500.0f, aside, aside + glm::vec3(0.0f, 100.0f, 0.0f)).x;
    const float walkedNear = motion(200.0f, aside, aside + glm::vec3(0.0f, 100.0f, 0.0f)).x;

    EXPECT_NEAR(walkedSky, 0.0f, 1e-3f) << "the sky is where it was";
    EXPECT_GT(std::abs(walkedNear), 1.0f) << "and the wall is not";

    // And a camera that did nothing moves nothing, sky included — an unproject and a project
    // with a rounding between them.
    EXPECT_NEAR(motion(-500.0f, glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f)).x, 0.0f, 1e-3f);
}

/// The two answers the surface channel carries, against hand-computed values for both.
///
/// The normal's code in `r`: the wall facing the eye, `(0, -1, 0)`, folds onto the square's `(0, -1)`,
/// a cardinal direction the code holds exactly, so the pixel holds `packSurfaceNormal` of it to the
/// bit, the corner too.
///
/// Distance from the eye in `g`, in world units along the ray and not the depth a rasterizer would have
/// written: at the corner the same plane is further away and no deeper. A 64-pixel square at sixty
/// degrees puts pixel zero at `uv = 0.5/64 * 2 - 1 = -0.984375` on both axes, so its ray is
/// `normalize(F - 0.984375 R + 0.984375 U)` with `|R| = |U| = tan(30°)` and the cosine to the view axis
/// `1 / sqrt(1 + 2 (0.984375 tan 30°)^2) = 1 / 1.2829652`. The corner reads 1.2829652 times the
/// centre's distance; the centre pixel is itself half a pixel off-axis, the 1.0000814 below.
TEST_F(RtxVisibilityTest, theSurfaceChannelHoldsTheNormalsCodeAndTheDistanceAlongTheRay) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;
    constexpr float far = 100000.0f;

    // Two floats a pixel: the normal's code, then distance from the eye.
    constexpr std::size_t stride = 2;
    constexpr std::size_t centre = centreOf(size) * stride;
    constexpr float cornerCosine = 1.2829652f;
    constexpr float centreCosine = 1.0000814f;
    const float facing = Rtx::Shaders::packSurfaceNormal(glm::vec3(0.0f, -1.0f, 0.0f));

    const auto surfaceOf = [&](float away) {
        Rtx::SceneDesc scene(identities);
        Rtx::Testing::addQuad(scene, Rtx::Testing::wallAt(away));

        const Rtx::Shaders::VisibilityConstants camera
            = Rtx::Testing::makeCamera(glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f), 60.0f, size, size, far);

        const Frame frame = shoot(scene, {}, camera, size);
        EXPECT_EQ(frame.mHits, size * size);

        std::vector<float> surface;
        mProbe.readChannel(Rtx::Channel::Surface, surface);
        return surface;
    };

    constexpr std::size_t corner = 0;

    for (const float away : { 200.0f, 400.0f }) {
        const std::vector<float> surface = surfaceOf(away);
        ASSERT_EQ(surface.size(), std::size_t{ size } * size * stride);

        EXPECT_EQ(surface[centre], facing) << "at " << away;
        EXPECT_EQ(surface[corner], facing) << "the corner of the same wall, at " << away;
        EXPECT_EQ(Rtx::Shaders::unpackSurfaceNormal(surface[centre]), glm::vec3(0.0f, -1.0f, 0.0f));

        EXPECT_NEAR(surface[centre + 1], away * centreCosine, away * 1e-3f) << "distance at the centre";
        EXPECT_NEAR(surface[corner + 1], away * cornerCosine, away * 1e-3f) << "distance at the corner";
    }

    // A ray that hit nothing has no normal and is as far away as anything can be.
    {
        Rtx::SceneDesc scene(identities);
        Rtx::Testing::addQuad(scene, Rtx::Testing::wallAt(200.0f));

        const Rtx::Shaders::VisibilityConstants away
            = Rtx::Testing::makeCamera(glm::vec3(), glm::vec3(0.0f, -100.0f, 0.0f), 60.0f, size, size, far);

        const Frame frame = shoot(scene, {}, away, size);
        EXPECT_EQ(frame.mHits, 0u);

        std::vector<float> surface;
        mProbe.readChannel(Rtx::Channel::Surface, surface);
        for (std::size_t i = 0; i < surface.size(); i += stride) {
            ASSERT_EQ(surface[i], Rtx::Shaders::SURFACE_NO_NORMAL) << "normal at " << i / stride;
            ASSERT_EQ(surface[i + 1], far) << "distance at " << i / stride;
        }
    }
}

/// A mesh whose pose changed is traced against the vertices the device computed from it, without a
/// scene rebuild. A crate that moves says so with its transform, but an arm that swings does not: the
/// actor's transform is where it stands and the pose lives in vertices underneath. So this wall stays
/// at the identity and only its one bone is written again: the skinning pass must compute the corners
/// from the bind pose and the refit follow them, where a `placeScene` that rebuilt the top level over an
/// untouched bottom level would trace the first wall every time. The distance is the assertion and not
/// the hit count, since it names where the new triangles are. Its 1.0000814 is the centre pixel's
/// half-pixel offset from the view axis, worked out in the surface test above.
TEST_F(RtxVisibilityTest, aDeformedMeshIsTracedAgainstItsNewVerticesWithoutRebuildingTheScene) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 64;
    constexpr std::size_t centre = centreOf(size) * 2 + 1;
    constexpr float far = 100000.0f;
    constexpr float centreCosine = 1.0000814f;

    const Rtx::Shaders::VisibilityConstants camera
        = Rtx::Testing::makeCamera(glm::vec3(), glm::vec3(0.0f, 100.0f, 0.0f), 60.0f, size, size, far);

    Rtx::SceneDesc scene(identities);
    const Rtx::MeshIndex wall = Rtx::Testing::addOneBoneBody(
        scene, Rtx::MeshArrays{ .mPositions = Rtx::Testing::wallAt(200.0f), .mIndices = Rtx::Testing::sQuadIndices }
    )
                                    .mMesh;
    scene.addInstance(Rtx::MeshInstance{ .mMesh = wall });
    Rtx::Testing::poseByOneBone(scene, wall, Rtx::Testing::wallAt(200.0f), glm::mat4(1.0f));

    const Frame frame = shoot(scene, {}, camera, size);
    ASSERT_EQ(frame.mHits, size * size);

    std::vector<float> surface;
    mProbe.readChannel(Rtx::Channel::Surface, surface);
    ASSERT_NEAR(surface[centre], 200.0f * centreCosine, 0.2f) << "where it was built";

    /// Moves the wall's bone `away` units off its bind pose and replaces the scene's
    /// placement, exactly as a frame of the game does: clear, re-walk, hand it back.
    const auto deformTo = [&](float away) {
        scene.clearPlacement();
        Rtx::Testing::poseByOneBone(
            scene, wall, Rtx::Testing::wallAt(200.0f),
            glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, away - 200.0f, 0.0f))
        );
        scene.addInstance(Rtx::MeshInstance{ .mMesh = wall });
        Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
    };

    deformTo(400.0f);
    mProbe.traceFrame(camera, Rtx::FrameOptions{});
    EXPECT_EQ(mRenderer.finishFrame().value().mHits, size * size);

    mProbe.readChannel(Rtx::Channel::Surface, surface);
    EXPECT_NEAR(surface[centre], 400.0f * centreCosine, 0.4f) << "and the structure followed its vertices";

    // Behind the eye, where a wall that was never rebuilt would still be filling the frame.
    deformTo(-1000.0f);
    mProbe.traceFrame(camera, Rtx::FrameOptions{});
    EXPECT_EQ(mRenderer.finishFrame().value().mHits, 0u);
}

/// A debug line is drawn over the picture where it stands in front of what was traced, and not where
/// it stands behind it. The trace's own depth is the test: a wall a hundred units ahead and a red line
/// across the middle of the frame, drawn at fifty units ahead (replacing the wall's grey along the
/// middle row at full alpha) and hidden at a hundred and fifty. A triangle over the lower half at a
/// quarter alpha is blended, so a pixel it covers is a quarter of the way from the wall to red.
///
/// **A line is two pixels wide.** Its middle runs three tenths of a pixel under the middle row's centre, so it
/// covers from seven tenths above that centre to one and three tenths under it: that row and the next. One that
/// keeps a half of its alpha where it is hidden is half way to red there. A line lies over a face, whichever stands
/// nearer.
TEST_F(RtxVisibilityTest, aDebugLineIsDrawnInFrontOfTheTraceAndNotBehindIt) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 33;
    constexpr std::size_t middle = centreValueOf(size);
    constexpr std::size_t low = (std::size_t{ 28 } * size + size / 2) * 4;

    const Rtx::SceneDesc scene = makeWall(identities);
    const Rtx::Shaders::VisibilityConstants camera
        = wallCamera(size, glm::vec3(2.0f, 2.0f, 2.0f), glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f));

    const auto shown = [&](float ahead, std::span<const Rtx::DebugVertex> triangles, float red = 1.0f,
                           float gamma = 1.0f, float hidden = 0.0f) {
        // Half a unit under the eye's own height: fifty ahead that is three tenths of a
        // pixel under the middle row's centre, so the line rasterizes on that row and not
        // on the boundary between two.
        const std::array<Rtx::DebugVertex, 2> line{
            Rtx::DebugVertex{ .mPosition = glm::vec3(-500.0f, -100.0f + ahead, -0.5f),
                .mColour = glm::vec4(red, 0.0f, 0.0f, 1.0f),
                .mHidden = hidden },
            Rtx::DebugVertex{ .mPosition = glm::vec3(500.0f, -100.0f + ahead, -0.5f),
                .mColour = glm::vec4(red, 0.0f, 0.0f, 1.0f),
                .mHidden = hidden },
        };
        shoot(scene, {}, camera, size, Shot{ .mGamma = gamma, .mDebug = { .mLines = line, .mTriangles = triangles } });

        std::vector<std::uint8_t> pixels;
        mRenderer.readPixels(pixels);
        requireFrame(pixels, size);
        return pixels;
    };

    const std::vector<std::uint8_t> bare = shown(150.0f, {});
    ASSERT_GT(std::int32_t{ bare[middle] }, 20) << "the wall is not lit";
    EXPECT_EQ(bare[middle], bare[middle + 1]) << "a line behind the wall was drawn";

    const std::vector<std::uint8_t> lined = shown(50.0f, {});
    EXPECT_EQ(std::int32_t{ lined[middle] }, 255) << "the line in front of the wall was not drawn";
    EXPECT_EQ(std::int32_t{ lined[middle + 1] }, 0);
    EXPECT_EQ(lined[low], bare[low]) << "the line reached a row it does not cross";

    constexpr std::size_t row = std::size_t{ size } * 4;
    EXPECT_EQ(lined[middle - row + 1], bare[middle - row + 1]) << "the line reached the row above";
    EXPECT_EQ(std::int32_t{ lined[middle + row] }, 255) << "the line's second row";
    EXPECT_EQ(std::int32_t{ lined[middle + row + 1] }, 0) << "the line's second row";
    EXPECT_EQ(lined[middle + 2 * row + 1], bare[middle + 2 * row + 1]) << "the line reached a third row";

    const std::vector<std::uint8_t> traced = shown(150.0f, {}, 1.0f, 1.0f, 0.5f);
    EXPECT_NEAR(std::int32_t{ traced[middle] }, static_cast<std::int32_t>(0.5f * bare[middle] + 0.5f * 255.0f), 1);
    EXPECT_NEAR(std::int32_t{ traced[middle + 1] }, static_cast<std::int32_t>(0.5f * bare[middle + 1]), 1);

    // A triangle over the lower half, fifty ahead, at a quarter alpha: over what the wall
    // encodes to, a quarter of the way to red.
    const std::array<Rtx::DebugVertex, 3> lower{
        Rtx::DebugVertex{
            .mPosition = glm::vec3(-500.0f, -50.0f, -2.0f), .mColour = glm::vec4(1.0f, 0.0f, 0.0f, 0.25f) },
        Rtx::DebugVertex{
            .mPosition = glm::vec3(500.0f, -50.0f, -2.0f), .mColour = glm::vec4(1.0f, 0.0f, 0.0f, 0.25f) },
        Rtx::DebugVertex{
            .mPosition = glm::vec3(0.0f, -50.0f, -500.0f), .mColour = glm::vec4(1.0f, 0.0f, 0.0f, 0.25f) },
    };
    const std::vector<std::uint8_t> filled = shown(150.0f, lower);
    EXPECT_NEAR(std::int32_t{ filled[low] }, static_cast<std::int32_t>(0.75f * bare[low] + 0.25f * 255.0f), 1)
        << "the triangle was not blended over the wall";
    EXPECT_NEAR(std::int32_t{ filled[low + 1] }, static_cast<std::int32_t>(0.75f * bare[low + 1]), 1);
    EXPECT_EQ(filled[middle], bare[middle]) << "the triangle reached a row above it";

    // A green face over the whole picture, nearer than the line: the line is drawn over it.
    const glm::vec4 green(0.0f, 1.0f, 0.0f, 1.0f);
    const std::array<Rtx::DebugVertex, 3> nearer{
        Rtx::DebugVertex{ .mPosition = glm::vec3(-500.0f, -60.0f, -500.0f), .mColour = green },
        Rtx::DebugVertex{ .mPosition = glm::vec3(500.0f, -60.0f, -500.0f), .mColour = green },
        Rtx::DebugVertex{ .mPosition = glm::vec3(0.0f, -60.0f, 500.0f), .mColour = green },
    };
    const std::vector<std::uint8_t> over = shown(50.0f, nearer);
    EXPECT_EQ(std::int32_t{ over[low + 1] }, 255) << "the face is not in the picture";
    EXPECT_EQ(std::int32_t{ over[middle] }, 255) << "the line is under the face";
    EXPECT_EQ(std::int32_t{ over[middle + 1] }, 0) << "the line is under the face";

    // **And raised to the player's gamma with the picture under it**, as the rasterizer
    // raises its debug draws with the world. A line of red 0.25 is 63.75 of 255 at a gamma
    // of one, and at a gamma of two it is raised by a half, `0.25^(1/2)` = 0.5: 127.5.
    EXPECT_NEAR(std::int32_t{ shown(50.0f, {}, 0.25f)[middle] }, 64, 1) << "the line at a gamma of one";
    EXPECT_NEAR(std::int32_t{ shown(50.0f, {}, 0.25f, 2.0f)[middle] }, 128, 1) << "the line at a gamma of two";
}

/// **A mesh that holds still is taken once and drawn until a frame leaves it out.** A red face over the whole
/// picture fifty ahead of the eye, handed over under the number 7 and laid a hundred units off, so it is drawn where it
/// stands only with `mAt` added. A second frame hands over the same number with a green one's vertices, and the red one
/// is drawn: nothing was read again. Under another number it is the green one, and with `mAt` putting it behind the
/// wall, none. After a frame without it, the number is free again: the green one is drawn under 7.
TEST_F(RtxVisibilityTest, aStillDebugMeshIsTakenOnce) {
    constexpr std::uint32_t size = 9;
    constexpr std::size_t middle = centreValueOf(size);

    Rtx::SceneIdentities identities;
    const Rtx::SceneDesc scene = makeWall(identities);
    const Rtx::Shaders::VisibilityConstants camera
        = wallCamera(size, glm::vec3(2.0f, 2.0f, 2.0f), glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f));

    const auto faceOf = [](const glm::vec4& colour) {
        return std::array<Rtx::DebugVertex, 3>{
            Rtx::DebugVertex{ .mPosition = glm::vec3(-500.0f, 50.0f, -500.0f), .mColour = colour },
            Rtx::DebugVertex{ .mPosition = glm::vec3(500.0f, 50.0f, -500.0f), .mColour = colour },
            Rtx::DebugVertex{ .mPosition = glm::vec3(0.0f, 50.0f, 500.0f), .mColour = colour },
        };
    };
    const std::array<Rtx::DebugVertex, 3> red = faceOf(glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
    const std::array<Rtx::DebugVertex, 3> green = faceOf(glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));

    const auto middleWith = [&](const std::span<const Rtx::DebugMesh> meshes) {
        shoot(scene, {}, camera, size, Shot{ .mDebug = { .mMeshes = meshes } });
        std::vector<std::uint8_t> pixels;
        mRenderer.readPixels(pixels);
        return glm::ivec3(pixels[middle], pixels[middle + 1], pixels[middle + 2]);
    };
    const auto middleOf = [&](const std::uint64_t id, const std::array<Rtx::DebugVertex, 3>& face, const float along) {
        const std::array<Rtx::DebugMesh, 1> meshes{ Rtx::DebugMesh{
            .mId = id, .mAt = glm::vec3(0.0f, along, 0.0f), .mVertices = face, .mLineCount = 0 } };
        return middleWith(meshes);
    };

    const glm::ivec3 bare = middleWith({});
    ASSERT_EQ(bare.x, bare.y) << "the wall is not grey";

    EXPECT_EQ(middleOf(7, red, -100.0f), glm::ivec3(255, 0, 0));
    EXPECT_EQ(middleOf(7, green, -100.0f), glm::ivec3(255, 0, 0)) << "the mesh was read again";
    EXPECT_EQ(middleOf(7, green, 0.0f), bare) << "behind the wall";
    EXPECT_EQ(middleOf(8, green, -100.0f), glm::ivec3(0, 255, 0));
    EXPECT_EQ(middleOf(7, green, -100.0f), glm::ivec3(0, 255, 0)) << "the mesh outlived the frame that left it out";
    EXPECT_EQ(middleWith({}), bare);
}

/// **What stands between the water's surface and its bed is drawn whole.** Every other pixel of a split surface
/// stops at the plane, and the ones between go on to the bed, so a face tested against its own pixel alone was a
/// checkerboard. Calm water over a black bed fifty units down, and a red face at twenty that fills the picture:
/// every pixel is red, the first and last column included. At sixty the face is under the bed, and none is.
TEST_F(RtxVisibilityTest, aDebugFaceUnderTheWaterIsDrawnWhole) {
    constexpr std::uint32_t size = 16;
    constexpr float extent = 4000.0f;

    const Rtx::Shaders::VisibilityConstants camera
        = wallCamera(size, glm::vec3(2.0f, 2.0f, 2.0f), glm::vec3(0.0f, -100.0f, 200.0f), glm::vec3(0.0f, 0.0f, 0.0f));
    Rtx::SceneIdentities identities;
    Rtx::SceneDesc scene = makeOpenWater(identities, extent);
    Rtx::Testing::addQuad(
        scene, Rtx::Testing::sheetAt(extent, -50.0f),
        scene.addMaterial(Rtx::Material{ .mDiffuseColour = glm::vec3(0.0f, 0.0f, 0.0f) })
    );

    const auto redPixels = [&](const float depth) {
        const glm::vec4 red(1.0f, 0.0f, 0.0f, 1.0f);
        const std::array<Rtx::DebugVertex, 3> face{
            Rtx::DebugVertex{ .mPosition = glm::vec3(-extent, -extent, -depth), .mColour = red },
            Rtx::DebugVertex{ .mPosition = glm::vec3(extent, -extent, -depth), .mColour = red },
            Rtx::DebugVertex{ .mPosition = glm::vec3(0.0f, extent, -depth), .mColour = red },
        };
        shoot(
            scene, {}, camera, size,
            Shot{ .mSea = Rtx::SeaState{ .mSignificantHeight = 0.0f }, .mDebug = { .mTriangles = face } }
        );
        std::vector<std::uint8_t> pixels;
        mRenderer.readPixels(pixels);

        std::uint32_t count = 0;
        for (std::size_t at = 0; at < pixels.size(); at += 4) {
            count += pixels[at] == 255 && pixels[at + 1] == 0 ? 1 : 0;
        }
        return count;
    };
    EXPECT_EQ(redPixels(20.0f), size * size);
    EXPECT_EQ(redPixels(60.0f), 0u);
}

/// The player's arms are seen through their own eye and stand in front of everything: two decisions the
/// rasterizer makes for `Mask_FirstPerson`. `NpcAnimation` swaps the projection under the arms for
/// `first person field of view` and clears the depth under them so no wall clips a hand. An eye a
/// hundred units short of a grey wall that fills the frame, and a red pane placed as first person a
/// hundred units past the wall, ten units either side of `x = 70`: through a thirty-degree eye the pane
/// is off the picture (the eye reaches 53.6 units either side at its depth) and every pixel is the
/// wall; through arms at sixty degrees the eye reaches 115.5, and column 26 of thirty-three, whose
/// centre looks seventy units across, is the pane, red and at the pane's own distance, with the wall a
/// hundred units nearer along the world's ray. The middle of the frame is the wall either way.
///
/// Behind a see-through arm is the world the eye sees beside it, the rasterizer's blend of the arms
/// over what the world's own projection drew. The pane faded to half: column 26 finds the wall along
/// the thirty-degree eye's ray, to the bit, where the arms' ray carried on past the pane would find
/// nothing, and every other pixel's depth is the depth the frame has with no arm in it.
TEST_F(RtxVisibilityTest, theArmsAreSeenThroughTheirOwnEyeAndInFrontOfEverything) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 33;
    constexpr std::size_t row = size / 2;
    constexpr std::size_t column = 26;
    constexpr std::size_t centre = centreOf(size);
    constexpr std::size_t arm = row * size + column;

    constexpr std::array<std::uint8_t, 4> sGrey{ 128, 128, 128, 255 };
    constexpr std::array<std::uint8_t, 4> sRed{ 255, 0, 0, 255 };
    const std::array<Rtx::TextureData, 2> textures{ Rtx::Testing::describeTexel(sGrey, Rtx::TextureIndex(0)),
        Rtx::Testing::describeTexel(sRed, Rtx::TextureIndex(1)) };

    const std::array<glm::vec3, 4> pane{
        glm::vec3(60.0f, 100.0f, -20.0f),
        glm::vec3(80.0f, 100.0f, -20.0f),
        glm::vec3(80.0f, 100.0f, 20.0f),
        glm::vec3(60.0f, 100.0f, 20.0f),
    };

    const auto sceneWith = [&](float fade) {
        Rtx::SceneDesc scene(identities);
        const Rtx::TextureIndex grey = scene.textures().add(VFS::Path::NormalizedView("grey.dds"));
        const Rtx::TextureIndex red = scene.textures().add(VFS::Path::NormalizedView("red.dds"));
        scene.addInstance(
            Rtx::MeshInstance{ .mMesh = Rtx::Testing::addMesh(
                                   scene,
                                   Rtx::MeshArrays{ .mPositions = Rtx::Testing::sWallQuad,
                                       .mTexCoords = Rtx::Testing::sQuadUv,
                                       .mIndices = Rtx::Testing::sQuadIndices }
                               ),
                .mMaterial = scene.addMaterial(Rtx::Material{ .mDiffuse = grey }) }
        );
        scene.addInstance(
            Rtx::MeshInstance{ .mMesh = Rtx::Testing::addMesh(
                                   scene,
                                   Rtx::MeshArrays{ .mPositions = pane,
                                       .mTexCoords = Rtx::Testing::sQuadUv,
                                       .mIndices = Rtx::Testing::sQuadIndices }
                               ),
                .mMaterial = scene.addMaterial(Rtx::Material{ .mDiffuse = red }),
                .mOpacity = fade,
                .mClass = Rtx::InstanceClass::FirstPerson }
        );
        return scene;
    };

    Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
        glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), 30.0f, size, size, 10000.0f
    );

    struct Seen {
        std::array<std::uint8_t, 3> mArm;
        std::array<std::uint8_t, 3> mMiddle;
        float mArmDistance = 0.0f;
        float mMiddleDistance = 0.0f;

        /// Whether the arm's pixel says the arms' eye cast its ray — `packSurfaceDistance`.
        bool mArmOnArms = false;

        /// Two floats a pixel: the normal's code, then distance from the eye.
        std::vector<float> mSurface{};
    };

    const auto seenWith = [&](const Rtx::Shaders::Camera& arms, float fade = 1.0f) {
        camera.mEyes.mArms = arms;

        const Frame frame = shoot(sceneWith(fade), textures, camera, size, Shot{ .mShow = Rtx::SurfaceView::Albedo });
        EXPECT_EQ(frame.mHits, size * size);

        Seen seen{
            .mArm = { frame.byte(arm * 4), frame.byte(arm * 4 + 1), frame.byte(arm * 4 + 2) },
            .mMiddle = { frame.byte(centre * 4), frame.byte(centre * 4 + 1), frame.byte(centre * 4 + 2) },
        };
        mProbe.readChannel(Rtx::Channel::Surface, seen.mSurface);
        seen.mArmDistance = Rtx::Shaders::surfaceDistance(seen.mSurface[arm * 2 + 1]);
        seen.mMiddleDistance = Rtx::Shaders::surfaceDistance(seen.mSurface[centre * 2 + 1]);
        seen.mArmOnArms = std::signbit(seen.mSurface[arm * 2 + 1]);

        return seen;
    };

    const Seen narrow = seenWith(camera.mEyes.mWorld);
    EXPECT_EQ(narrow.mArm, narrow.mMiddle) << "the pane is off a thirty-degree picture";
    EXPECT_FALSE(narrow.mArmOnArms) << "a pixel the arms miss says the arms' eye cast it";
    EXPECT_NEAR(narrow.mMiddleDistance, 100.0f, 0.01f);

    const Seen wide = seenWith(Rtx::cameraAtFieldOfView(camera.mEyes.mWorld, 60.0f).value());
    EXPECT_GT(std::int32_t{ wide.mArm[0] }, 200) << "the arms' eye did not see the pane";
    EXPECT_TRUE(wide.mArmOnArms);
    EXPECT_LT(std::int32_t{ wide.mArm[1] }, 50) << "the arms' eye saw something other than the pane";
    EXPECT_EQ(wide.mMiddle, narrow.mMiddle) << "the arms' eye moved the wall";
    EXPECT_NEAR(wide.mMiddleDistance, 100.0f, 0.01f);

    // Where column 26's centre lands at sixty degrees: `(26.5 / 33) * 2 - 1` of the
    // half-extent `tan(30°)` per unit ahead, and the pane stands two hundred ahead.
    const float across = ((26.5f / 33.0f) * 2.0f - 1.0f) * std::tan(osg::DegreesToRadians(30.0f));
    EXPECT_NEAR(wide.mArmDistance, 200.0f * std::sqrt(1.0f + across * across), 0.05f)
        << "the pane stands a hundred units behind the wall, and is drawn in front of it";

    const Seen faded = seenWith(Rtx::cameraAtFieldOfView(camera.mEyes.mWorld, 60.0f).value(), 0.5f);
    EXPECT_EQ(faded.mArmDistance, narrow.mArmDistance)
        << "the world behind a see-through arm was not the world's eye's";
    EXPECT_FALSE(faded.mArmOnArms);
    EXPECT_EQ(faded.mSurface, narrow.mSurface) << "the arm moved the world behind it";
    EXPECT_NE(faded.mArm, narrow.mArm) << "the faded arm was not drawn at all";
}

/// A glossy surface of the player's arms reflects through the arms' own cone, whatever the world's is:
/// how wide a reflection's cone grows is the eye's that found the surface. A white metal pane two
/// hundred ahead reflects a wall behind the eye painted with the mip ladder, whose levels are different
/// greys, so the level the reflected cone reads is what the pixel shows. The arms are thirty degrees in
/// all three runs: under a thirty-degree world and a ninety-degree one the pixel is the same to the
/// bit, and widening the arms' own eye moves it (the world's spread, three times the arms', read the
/// ladder a level and a half coarser).
TEST_F(RtxVisibilityTest, aGlossyArmReflectsThroughTheArmsOwnCone) {
    Rtx::SceneIdentities identities;
    constexpr std::uint32_t size = 33;
    constexpr std::size_t centre = centreOf(size);

    constexpr std::array<std::uint8_t, 4> white{ 255, 255, 255, 255 };
    constexpr std::array<std::uint8_t, 4> mirror{ 255, 26, 255, 255 };
    Rtx::Testing::TestTexture ladder;
    Rtx::Testing::paintMipLadder(ladder);
    std::array<Rtx::TextureData, 3> textures{ Rtx::Testing::describeTexel(white, Rtx::TextureIndex(0)),
        Rtx::Testing::describeTexel(mirror, Rtx::TextureIndex(1)), ladder.mData };
    textures[2].mSlot = Rtx::TextureIndex(2);

    Rtx::SceneDesc scene(identities);
    const Rtx::TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("white.dds"));
    const Rtx::TextureIndex map = scene.textures().add(
        VFS::Path::NormalizedView("white_spec.dds"), Pixels::TextureWrap::Repeat, Rtx::TextureEncoding::Data
    );
    const Rtx::TextureIndex painted = scene.textures().add(VFS::Path::NormalizedView("ladder.dds"));
    scene.addInstance(
        Rtx::MeshInstance{ .mMesh = Rtx::Testing::addMesh(
                               scene,
                               Rtx::MeshArrays{ .mPositions = Rtx::Testing::uprightQuadAt(40.0f, 100.0f),
                                   .mTexCoords = Rtx::Testing::sQuadUv,
                                   .mIndices = Rtx::Testing::sQuadIndices }
                           ),
            .mMaterial = scene.addMaterial(Rtx::Material{ .mDiffuse = diffuse, .mSpecular = map, .mTwoSided = true }),
            .mClass = Rtx::InstanceClass::FirstPerson }
    );
    scene.addInstance(
        Rtx::MeshInstance{ .mMesh = Rtx::Testing::addMesh(
                               scene,
                               Rtx::MeshArrays{ .mPositions = Rtx::Testing::uprightQuadAt(400.0f, -500.0f),
                                   .mTexCoords = Rtx::Testing::sQuadUv,
                                   .mIndices = Rtx::Testing::sQuadIndices }
                           ),
            .mMaterial = scene.addMaterial(Rtx::Material{ .mDiffuse = painted, .mTwoSided = true }) }
    );

    const auto reflectedWith = [&](float world, float arms) {
        Rtx::Shaders::VisibilityConstants camera = Rtx::Testing::makeCamera(
            glm::vec3(0.0f, -100.0f, 0.0f), glm::vec3(0.0f, 0.0f, 0.0f), world, size, size, 10000.0f
        );
        camera.mEyes.mArms = Rtx::cameraAtFieldOfView(camera.mEyes.mWorld, arms).value();
        camera.mSkyHorizon = glm::vec3();
        camera.mSkyZenith = glm::vec3();
        camera.mSun.mIrradiance = glm::vec3();
        camera.mAmbient = glm::vec3(1.0f, 1.0f, 1.0f);
        camera.mAmbientFromSky = 0.0f;

        const Frame frame = shoot(scene, textures, camera, size);

        return frame.at(centre * 4);
    };

    const float narrow = reflectedWith(30.0f, 30.0f);
    ASSERT_GT(narrow, 0.0f) << "the pane reflected nothing";
    EXPECT_EQ(reflectedWith(90.0f, 30.0f), narrow) << "the arms' reflection widened with the world's eye";
    EXPECT_NE(reflectedWith(30.0f, 60.0f), narrow) << "the arms' own cone reached no level of the ladder";
}
} // namespace
} // namespace RtxVulkan::Testing
