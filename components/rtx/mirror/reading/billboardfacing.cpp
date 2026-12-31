#include "billboardfacing.hpp"

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>

#include <components/common/math/math.hpp>
#include <components/convert/convert.hpp>
#include <components/nifosg/autotransform.hpp>
#include <components/rtx/frame/camera.hpp>

namespace Rtx {
glm::dmat4 facingEye(
    const NifOsg::AutoTransform& billboard,
    const glm::dmat4& parentToWorld,
    const std::optional<ViewBasis>& eye
) {
    // Where the parent's frame has no inverse, dividing by its determinant leaves no finite number.
    const glm::dmat4 toLocal = glm::affineInverse(parentToWorld);
    if (!eye.has_value() || !Common::isFinite(toLocal)) {
        return Convert::toGlm(billboard.computeMatrix(nullptr));
    }

    const glm::dmat3 turnedToLocal(toLocal);
    return Convert::toGlm(billboard.computeMatrixForFrame(
        Convert::toOsg(Common::transformPoint(toLocal, eye->mEye.fromOrigin())),
        Convert::toOsg(turnedToLocal * glm::dvec3(eye->mForward)), Convert::toOsg(turnedToLocal * glm::dvec3(eye->mUp))
    ));
}
} // namespace Rtx
