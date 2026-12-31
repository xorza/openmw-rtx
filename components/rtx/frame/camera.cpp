#include "camera.hpp"

#include <cassert>
#include <cmath>
#include <limits>
#include <optional>

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/mat4x4.hpp>
#include <glm/trigonometric.hpp>

#include <components/common/math/math.hpp>
#include <components/crashcatcher/crash.hpp>
#include <components/measures/worldposition.hpp>
#include <components/rtx/base/radicalinverse.hpp>
#include <components/rtx/shaders/camera.h>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>

namespace Rtx {
namespace {
/// The half-extents of the image plane at one unit ahead, and the angle one pixel covers.
struct Spread {
    float mHalfWidth = 0.0f;
    float mHalfHeight = 0.0f;

    /// The vertical angle one pixel covers. Pixels are square here, so one number does for
    /// both.
    float mAngle = 0.0f;
};

Spread spreadOf(float verticalFovDegrees, std::uint32_t width, std::uint32_t height) {
    const float halfHeight = std::tan(glm::radians(verticalFovDegrees) * 0.5f);

    return Spread{
        .mHalfWidth = halfHeight * static_cast<float>(width) / static_cast<float>(height),
        .mHalfHeight = halfHeight,
        .mAngle = std::atan(2.0f * halfHeight / static_cast<float>(height)),
    };
}

/// A frame before anything has described the world over it, with every member it does
/// not name zero. Assigned over a zeroed record rather than written as one initialiser,
/// which would have to name every other member: its arrays of `vec3` cannot take
/// `RTX_ZERO`, for the reason `portable.h` gives.
Shaders::VisibilityConstants beforeWorld() {
    Shaders::VisibilityConstants constants{};

    // No day to lift, until a world says the sun is up.
    constants.mDaylightGain = 1.0f;

    // One bounce ray, until a reconstruction says how many (`sampleFrame`).
    constants.mBounceRays = 1;
    constants.mBounceShare = 1.0f;

    // Not zero, which would be sea level: a world with no water has to answer "how deep
    // is this point" with never, and only an infinity does that without a second
    // question.
    constants.mWaterLevel = -std::numeric_limits<float>::infinity();

    constants.mSeaHeading = Shaders::seaHeading();

    // No sheet, and not slot nought, which is a texture of whatever scene the camera is
    // traced against: a backend that measures the sheet a frame names measured that one.
    constants.mStars.mTexture = Shaders::NO_TEXTURE;

    // The layer `FOG_HEIGHT` names, until a weather says otherwise. A camera is
    // built before anything has described the air over it, and a lift of nothing is a
    // layer of no height at all rather than an absence of one. `describeWorld` overwrites
    // this with what the cell's own weather stands its fog up to.
    constants.mFogLift = 1.0f;

    // Every class, until a camera with a cull mask of its own says which it draws. The
    // harness's and the tests' cameras never do.
    constants.mRayMask = Shaders::MASK_EVERY_CLASS;
    constants.mSkyDrawn = 1;
    constants.mWaterScatter = Shaders::WATER_SCATTER_SHIPPED;

    return constants;
}

/// The one recipe both projections share: the eye and its axes out of `view`, the image
/// plane's half extents and the angle a pixel covers out of `spread`.
std::optional<Viewpoint> cameraAt(
    const glm::dmat4& view,
    const Spread& spread,
    const bool orthographic,
    std::uint32_t width,
    std::uint32_t height,
    float near,
    float far
) {
    assert(width > 0 && height > 0);

    // **Inverted in double**, as the walk inverts the same matrix for the same eye: the view's translation is `-R t`
    // with `|t|` near 10^5 in an exterior, where a float inverse carries an error of a hundredth of a unit that
    // changes with the rotation alone, and a turn of the head moved the camera.
    const std::optional<ViewBasis> basis = viewBasisOf(glm::affineInverse(view));
    if (!basis.has_value()) {
        return std::nullopt;
    }

    Viewpoint camera{ .mEye = basis->mEye, .mNear = near, .mFar = far };
    camera.mEyes.mWorld = Shaders::Camera{
                .mBasis = Shaders::Basis{
                    .mForward = basis->mForward,
                    .mRight = basis->mRight * spread.mHalfWidth,
                    .mUp = basis->mUp * spread.mHalfHeight,
                },
                .mSpreadAngle = spread.mAngle,
                .mOrthographic = orthographic ? 1u : 0u,
                .mWidth = width,
                .mHeight = height,
                .mPixelScale = Shaders::pixelScaleOf(width, height),
            };
    camera.mEyes.mArms = camera.mEyes.mWorld;

    return camera;
}
} // namespace

Shaders::VisibilityConstants constantsFor(const Viewpoint& view, const SceneOrigin& origin) {
    Shaders::VisibilityConstants constants = beforeWorld();
    constants.mOrigin = origin.about(view.mEye);
    constants.mOriginTile = origin.getTile();
    constants.mNear = view.mNear;
    constants.mFar = view.mFar;
    constants.mReach = view.mReach;
    constants.mEyes = view.mEyes;
    return constants;
}

std::optional<ViewBasis> viewBasisOf(const glm::dmat4& world) {
    // The inverse of a view that has none, an eye looking at itself or straight down along the up it was given, divides
    // by a determinant of nought and holds no finite number.
    if (!Common::isFinite(world)) {
        return std::nullopt;
    }

    // The columns of the inverse are the eye's axes written in world coordinates, and its
    // translation is where the eye stands.
    ViewBasis basis{
        .mEye = Measures::WorldPosition(glm::dvec3(world[3])),
        .mForward = -glm::vec3(world[2]),
        .mRight = glm::vec3(world[0]),
        .mUp = glm::vec3(world[1]),
    };

    if (Common::normalizeInPlace(basis.mForward) == 0.0f || Common::normalizeInPlace(basis.mRight) == 0.0f
        || Common::normalizeInPlace(basis.mUp) == 0.0f) {
        return std::nullopt;
    }

    return basis;
}

bool isFieldOfView(const float verticalFovDegrees) {
    return verticalFovDegrees > 0.0f && verticalFovDegrees < 180.0f;
}

std::optional<Shaders::Camera> cameraAtFieldOfView(const Shaders::Camera& camera, const float verticalFovDegrees) {
    assert(camera.mOrthographic == 0 && "a parallel projection has no field of view to widen");

    if (!isFieldOfView(verticalFovDegrees)) {
        return std::nullopt;
    }

    const Spread spread = spreadOf(verticalFovDegrees, camera.mWidth, camera.mHeight);

    Shaders::Camera widened = camera;
    widened.mBasis.mRight = camera.mBasis.mRight * (spread.mHalfWidth / glm::length(camera.mBasis.mRight));
    widened.mBasis.mUp = camera.mBasis.mUp * (spread.mHalfHeight / glm::length(camera.mBasis.mUp));
    widened.mSpreadAngle = spread.mAngle;

    return widened;
}

void shiftPicture(Shaders::Camera& camera, const glm::vec2& shift) {
    // The picture's y runs down, as `rayAt` indexes it.
    camera.mBasis.mCentre = glm::vec2(shift.x, -shift.y);
}

Shaders::ScreenBasis screenBasisOf(const Shaders::Basis& basis) {
    // Nought where the division would be nought by nought: a frame with no eye before it
    // carries a basis of nought, and the shader reads its forward of nought as no answer.
    const float right = glm::dot(basis.mRight, basis.mRight);
    const float up = glm::dot(basis.mUp, basis.mUp);

    return Shaders::ScreenBasis{
        .mForward = basis.mForward,
        .mAcross = right > 0.0f ? basis.mRight / right : glm::vec3(),
        .mDown = up > 0.0f ? -basis.mUp / up : glm::vec3(),
        .mCentre = basis.mCentre,
    };
}

std::optional<Viewpoint> makeCameraFromView(
    const glm::dmat4& view,
    float verticalFovDegrees,
    std::uint32_t width,
    std::uint32_t height,
    float near,
    float far
) {
    if (!isFieldOfView(verticalFovDegrees)) {
        return std::nullopt;
    }

    return cameraAt(view, spreadOf(verticalFovDegrees, width, height), false, width, height, near, far);
}

std::optional<Viewpoint> makeOrthographicCameraFromView(
    const glm::dmat4& view,
    float worldWidth,
    float worldHeight,
    std::uint32_t width,
    std::uint32_t height,
    float near,
    float far
) {
    Crash::contract(worldWidth > 0.f && worldHeight > 0.f, "an orthographic camera with no extent sees nothing");

    // A spread angle of zero, and not for want of an answer. A parallel ray's cone does not
    // widen with distance; what it has instead is a footprint one pixel of the box wide for its
    // whole length, which the shader works out from `mRight` rather than carry twice.
    return cameraAt(
        view, Spread{ .mHalfWidth = worldWidth * 0.5f, .mHalfHeight = worldHeight * 0.5f, .mAngle = 0.f }, true, width,
        height, near, far
    );
}

glm::vec2 haltonJitter(std::uint32_t index) {
    // Counted from one, because the sequence's zeroth term is the origin — a frame that sampled
    // the pixel's corner would contribute nothing an unjittered frame did not.
    const std::uint32_t term = index + 1;

    // Centred, so the offsets straddle the pixel centre rather than filling the quadrant below
    // and to the right of it.
    return glm::vec2(radicalInverse(term, 2) - 0.5f, radicalInverse(term, 3) - 0.5f);
}
} // namespace Rtx
