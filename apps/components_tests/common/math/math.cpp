#include <cstdint>
#include <limits>
#include <random>

#include <gtest/gtest.h>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <osg/Matrixd>
#include <osg/Matrixf>
#include <osg/Quat>
#include <osg/Vec3d>
#include <osg/Vec3f>

#include <components/common/math/math.hpp>
#include <components/convert/convert.hpp>

namespace Common {
namespace {
/// A quarter turn about z, twice the size, moved by (10, 20, 30): (1, 2, 3) turns to (-2, 1, 3), grows to (-4, 2, 6)
/// and lands at (6, 22, 36).
TEST(CommonMathTest, aPointIsTurnedScaledAndMoved) {
    const glm::mat4 matrix(
        glm::vec4(0.0f, 2.0f, 0.0f, 0.0f), glm::vec4(-2.0f, 0.0f, 0.0f, 0.0f), glm::vec4(0.0f, 0.0f, 2.0f, 0.0f),
        glm::vec4(10.0f, 20.0f, 30.0f, 1.0f)
    );
    EXPECT_EQ(transformPoint(matrix, glm::vec3(1.0f, 2.0f, 3.0f)), glm::vec3(6.0f, 22.0f, 36.0f));
}

/// **A point goes where OSG's product sends it, to the bit**, in floats and in doubles, near the origin and a hundred
/// thousand units out: the scene graph's own transforms stand beside it, and a last place apart shows as a seam.
TEST(CommonMathTest, aPointGoesWhereOpenSceneGraphSendsIt) {
    std::mt19937 generator{ 7 };
    const auto draw
        = [&](const float reach) { return std::uniform_real_distribution<float>(-reach, reach)(generator); };
    for (std::int32_t at = 0; at < 500; ++at) {
        const float reach = at % 2 == 0 ? 100.0f : 100000.0f;
        const osg::Quat turn(draw(3.0f), osg::Vec3d(draw(1.0f), draw(1.0f), 1.5f));
        const osg::Vec3f point(draw(500.0f), draw(500.0f), draw(500.0f));
        osg::Matrixd wide(turn);
        wide.preMultScale(osg::Vec3d(1.25, 0.75, 1.5));
        wide.postMultTranslate(osg::Vec3d(draw(reach), draw(reach), draw(reach)));
        const osg::Matrixf narrow(wide);

        EXPECT_EQ(transformPoint(Convert::toGlm(narrow), Convert::toGlm(point)), Convert::toGlm(point * narrow)) << at;
        EXPECT_EQ(
            transformPoint(Convert::toGlm(wide), Convert::toGlm(osg::Vec3d(point))),
            Convert::toGlm(osg::Vec3d(point) * wide)
        ) << at;
    }
}

/// One number that is none, in any of the sixteen places, and the matrix is not finite.
TEST(CommonMathTest, oneNumberThatIsNoneMakesAMatrixNotFinite) {
    EXPECT_TRUE(isFinite(glm::dmat4(1.0)));
    for (glm::length_t column = 0; column < 4; ++column) {
        for (glm::length_t row = 0; row < 4; ++row) {
            glm::dmat4 broken(1.0);
            broken[column][row] = std::numeric_limits<double>::quiet_NaN();
            EXPECT_FALSE(isFinite(broken)) << column << ' ' << row;
            broken[column][row] = -std::numeric_limits<double>::infinity();
            EXPECT_FALSE(isFinite(broken)) << column << ' ' << row;
        }
    }
}
} // namespace
} // namespace Common
