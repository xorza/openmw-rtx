#include <array>
#include <optional>

#include <gtest/gtest.h>

#include <osg/Vec2d>
#include <osg/Vec2f>

#include <components/rtx/environment/sheetfit.hpp>

namespace Rtx
{
    namespace
    {
        /// A square's corners, whose middle is a half either way.
        const std::array<osg::Vec2f, 4> sSquare{ osg::Vec2f(0.0f, 0.0f), osg::Vec2f(1.0f, 0.0f), osg::Vec2f(0.0f, 1.0f),
            osg::Vec2f(1.0f, 1.0f) };

        /// `u = 1 + 2x + 3y` and `v = 5 - x` at the four corners come back as they were written, and answer off
        /// them: at `(2, -1)`, `u = 2` and `v = 3`.
        TEST(RtxSheetFitTest, aStraightMapComesBackAsItWasWritten)
        {
            const std::array<osg::Vec2f, 4> coords{ osg::Vec2f(1.0f, 5.0f), osg::Vec2f(3.0f, 4.0f),
                osg::Vec2f(4.0f, 5.0f), osg::Vec2f(6.0f, 4.0f) };

            const std::optional<SheetFit> fit = fitSheet(sSquare, coords);
            ASSERT_TRUE(fit.has_value());
            EXPECT_EQ(fit->mAlongU, osg::Vec2d(2.0, 3.0));
            EXPECT_EQ(fit->mAlongV, osg::Vec2d(-1.0, 0.0));
            EXPECT_EQ(fit->mWorst, 0.0);
            EXPECT_EQ(fit->at(osg::Vec2d(2.0, -1.0)), osg::Vec2d(2.0, 3.0));
        }

        /// One corner lifted by one is no plane's: the fit rises a half along each axis about a mean of a
        /// quarter, `-1/4, 1/4, 1/4, 3/4`, so every corner lies a quarter off it.
        TEST(RtxSheetFitTest, theWorstCornerIsHowFarTheSheetIsFromStraight)
        {
            const std::array<osg::Vec2f, 4> coords{ osg::Vec2f(), osg::Vec2f(), osg::Vec2f(), osg::Vec2f(1.0f, 0.0f) };

            const std::optional<SheetFit> fit = fitSheet(sSquare, coords);
            ASSERT_TRUE(fit.has_value());
            EXPECT_EQ(fit->mAlongU, osg::Vec2d(0.5, 0.5));
            EXPECT_EQ(fit->mWorst, 0.25);
        }

        TEST(RtxSheetFitTest, aLineAndNothingAtAllDescribeNoMap)
        {
            const std::array<osg::Vec2f, 3> line{ osg::Vec2f(0.0f, 0.0f), osg::Vec2f(1.0f, 2.0f),
                osg::Vec2f(2.0f, 4.0f) };
            EXPECT_FALSE(fitSheet(line, line).has_value());
            EXPECT_FALSE(fitSheet({}, {}).has_value());
        }
    }
}
