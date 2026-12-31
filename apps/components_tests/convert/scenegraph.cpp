#include <array>
#include <span>

#include <gtest/gtest.h>

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <osg/Matrixd>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <components/convert/convert.hpp>

namespace Convert {
namespace {
/// **An array of the scene graph's is read in place**: the same numbers in the same order at the same address, for
/// each width the graph keeps.
TEST(ConvertSceneGraphTest, anArrayIsReadInPlace) {
    const std::array two{ osg::Vec2f(1.0f, 2.0f), osg::Vec2f(3.0f, 4.0f) };
    const std::span<const glm::vec2> asTwo = asGlm(std::span<const osg::Vec2f>(two));
    ASSERT_EQ(asTwo.size(), 2u);
    EXPECT_EQ(static_cast<const void*>(asTwo.data()), static_cast<const void*>(two.data()));
    EXPECT_EQ(asTwo[1], glm::vec2(3.0f, 4.0f));

    const std::array three{ osg::Vec3f(1.0f, 2.0f, 3.0f), osg::Vec3f(4.0f, 5.0f, 6.0f) };
    const std::span<const glm::vec3> asThree = asGlm(std::span<const osg::Vec3f>(three));
    ASSERT_EQ(asThree.size(), 2u);
    EXPECT_EQ(asThree[0], glm::vec3(1.0f, 2.0f, 3.0f));
    EXPECT_EQ(asThree[1], glm::vec3(4.0f, 5.0f, 6.0f));

    const std::array four{ osg::Vec4f(1.0f, 2.0f, 3.0f, 4.0f), osg::Vec4f(5.0f, 6.0f, 7.0f, 8.0f) };
    const std::span<const glm::vec4> asFour = asGlm(std::span<const osg::Vec4f>(four));
    ASSERT_EQ(asFour.size(), 2u);
    EXPECT_EQ(asFour[1], glm::vec4(5.0f, 6.0f, 7.0f, 8.0f));

    EXPECT_TRUE(asGlm(std::span<const osg::Vec3f>()).empty());
}

/// Doubles keep every digit there and back, the translation in the last column.
TEST(ConvertSceneGraphTest, aMatrixOfDoublesKeepsItsDigits) {
    const osg::Matrixd o
        = osg::Matrixd::rotate(0.3, 0.0, 0.0, 1.0) * osg::Matrixd::translate(-966934.37109375, 0.1, 7.0);
    const glm::dmat4 g = toGlm(o);
    EXPECT_EQ(g[3], glm::dvec4(-966934.37109375, 0.1, 7.0, 1.0));
    EXPECT_EQ(g[0][1], o(0, 1));
    EXPECT_EQ(toOsg(g), o);
}
} // namespace
} // namespace Convert
