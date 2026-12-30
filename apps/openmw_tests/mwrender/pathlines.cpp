#include <cstdint>
#include <deque>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <apps/openmw/mwmechanics/pathfinding.hpp>
#include <apps/openmw/mwrender/pathlines.hpp>
#include <components/sceneutil/navigationcolours.hpp>
#include <components/sceneutil/util.hpp>

namespace MWRender {
namespace {
using MWMechanics::PathAnswer;
using MWMechanics::PathOrigin;

struct Drawn {
    std::vector<osg::Vec3f> mVertices;
    std::vector<osg::Vec4f> mColours;
};

Drawn draw(
    const osg::Vec3f& position,
    const std::deque<osg::Vec3f>& points,
    const PathAnswer& answer,
    const std::uint32_t alpha = 255
) {
    const osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
    const osg::ref_ptr<osg::Vec4Array> colours = new osg::Vec4Array;
    appendPathLines(position, points, answer, alpha, *vertices, *colours);
    return Drawn{ .mVertices = { vertices->begin(), vertices->end() },
        .mColours = { colours->begin(), colours->end() } };
}

osg::Vec4f colour(std::uint32_t packed) {
    return SceneUtil::colourFromRGBA(packed);
}

/// Each origin has a colour of its own, over every vertex: but for a path not found and one with no mesh under it,
/// which are both what is missing.
TEST(MWRenderPathLinesTest, theColourSaysHowThePathWasFound) {
    using namespace SceneUtil::NavigationColours;

    const struct {
        PathOrigin mOrigin;
        std::uint32_t mColour;
    } cases[] = {
        { PathOrigin::Mesh, sPath },
        { PathOrigin::MeshAndPathgrid, sPathgrid },
        { PathOrigin::MeshPart, sPathPart },
        { PathOrigin::Pathgrid, sPathNodes },
        { PathOrigin::Straight, sPathStraight },
        { PathOrigin::NoMesh, sPathMissing },
    };

    for (const auto& [origin, packed] : cases) {
        const Drawn drawn
            = draw(osg::Vec3f(), { { 10, 0, 0 } }, PathAnswer{ .mOrigin = origin, .mGoal = { 10, 0, 0 } });
        EXPECT_EQ(drawn.mColours, std::vector<osg::Vec4f>(2, colour(packed))) << static_cast<std::int32_t>(origin);
    }
}

/// The line goes from the actor through every point, 34 over each, the height of a step.
TEST(MWRenderPathLinesTest, aPathIsDrawnFromTheActorThroughItsPoints) {
    const Drawn drawn = draw(
        { 1, 2, 3 }, { { 100, 2, 3 }, { 100, 50, 8 } },
        PathAnswer{ .mOrigin = PathOrigin::Mesh, .mGoal = { 100, 50, 8 } }
    );
    EXPECT_EQ(
        drawn.mVertices, (std::vector<osg::Vec3f>{ { 1, 2, 37 }, { 100, 2, 37 }, { 100, 2, 37 }, { 100, 50, 42 } })
    );
    EXPECT_EQ(drawn.mColours.size(), drawn.mVertices.size());
}

/// A leg nobody looked a way for is dashes of 16 with gaps of 16, the last cut at the leg's end: every leg of a path
/// that goes straight, and the last alone of one drawn out past its end.
TEST(MWRenderPathLinesTest, aLegNobodyLookedAWayForIsDashed) {
    const std::vector<osg::Vec3f> dashes{ { 0, 0, 34 }, { 16, 0, 34 }, { 32, 0, 34 }, { 40, 0, 34 } };
    const std::deque<osg::Vec3f> one{ { 40, 0, 0 } };
    for (const PathOrigin origin : { PathOrigin::Straight, PathOrigin::NoMesh }) {
        EXPECT_EQ(draw({}, one, PathAnswer{ .mOrigin = origin, .mGoal = one.back() }).mVertices, dashes);
    }
    EXPECT_EQ(
        draw({}, one, PathAnswer{ .mOrigin = PathOrigin::Pathgrid, .mGoal = one.back(), .mEndsStraight = true })
            .mVertices,
        dashes
    );

    const std::deque<osg::Vec3f> two{ { 0, 0, 0 }, { 40, 0, 0 } };
    std::vector<osg::Vec3f> lineThenDashes{ { -9, 0, 34 }, { 0, 0, 34 } };
    lineThenDashes.insert(lineThenDashes.end(), dashes.begin(), dashes.end());
    EXPECT_EQ(
        draw({ -9, 0, 0 }, two, PathAnswer{ .mOrigin = PathOrigin::Mesh, .mGoal = two.back(), .mEndsStraight = true })
            .mVertices,
        lineThenDashes
    );
}

/// A long leg takes 128 dashes and no more: over 8,192 units each is 32 long, and the last ends 32 short.
TEST(MWRenderPathLinesTest, aLongLegHasNoMoreDashes) {
    const Drawn drawn
        = draw({}, { { 8192, 0, 0 } }, PathAnswer{ .mOrigin = PathOrigin::Straight, .mGoal = { 8192, 0, 0 } });
    ASSERT_EQ(drawn.mVertices.size(), 256u);
    EXPECT_EQ(drawn.mVertices[1], osg::Vec3f(32, 0, 34));
    EXPECT_EQ(drawn.mVertices.back(), osg::Vec3f(8160, 0, 34));
}

/// A leg of no length, as where the actor stands on its point, is no dash of no direction.
TEST(MWRenderPathLinesTest, aLegOfNoLengthIsNotDashed) {
    const PathAnswer answer{ .mOrigin = PathOrigin::Straight, .mGoal = { 5, 5, 5 } };
    EXPECT_TRUE(draw({ 5, 5, 5 }, { { 5, 5, 5 } }, answer).mVertices.empty());
}

/// No path: a cross of 48 a side at the actor, and a line of half the strength to what it wanted.
TEST(MWRenderPathLinesTest, aPathNotFoundIsACrossAndAFaintLine) {
    const Drawn drawn = draw({}, {}, PathAnswer{ .mOrigin = PathOrigin::NotFound, .mGoal = { 500, 0, 0 } });
    EXPECT_EQ(
        drawn.mVertices,
        (std::vector<osg::Vec3f>{
            { -24, -24, 34 }, { 24, 24, 34 }, { -24, 24, 34 }, { 24, -24, 34 }, { 0, 0, 34 }, { 500, 0, 34 } })
    );
    const osg::Vec4f red = colour(SceneUtil::NavigationColours::sPathMissing);
    const osg::Vec4f faint(red.x(), red.y(), red.z(), 127.0f / 255.0f);
    EXPECT_EQ(drawn.mColours, (std::vector<osg::Vec4f>{ red, red, red, red, faint, faint }));
}

/// A path drawn paler is the same lines at the alpha asked for, and the line to a goal not found at half of it.
TEST(MWRenderPathLinesTest, aPalePathKeepsItsColour) {
    using namespace SceneUtil::NavigationColours;

    PathAnswer answer{ .mOrigin = PathOrigin::Mesh, .mGoal = { 9, 0, 0 } };
    EXPECT_EQ(
        draw({}, { { 9, 0, 0 } }, answer, 100).mColours, std::vector<osg::Vec4f>(2, colour(withAlpha(sPath, 100)))
    );

    answer.mOrigin = PathOrigin::NotFound;
    std::vector<osg::Vec4f> cross(4, colour(withAlpha(sPathMissing, 100)));
    cross.insert(cross.end(), 2, colour(withAlpha(sPathMissing, 50)));
    EXPECT_EQ(draw({}, {}, answer, 100).mColours, cross);
}

/// A path walked to its end, one with no point left and one whose walker has arrived are drawn as nothing.
TEST(MWRenderPathLinesTest, aPathDoneWithIsNotDrawn) {
    PathAnswer answer{ .mOrigin = PathOrigin::Mesh, .mGoal = { 9, 0, 0 } };
    EXPECT_TRUE(draw({}, {}, answer).mVertices.empty());
    EXPECT_FALSE(draw({}, { { 9, 0, 0 } }, answer).mVertices.empty());
    answer.mArrived = true;
    EXPECT_TRUE(draw({}, { { 9, 0, 0 } }, answer).mVertices.empty());
}

/// Every actor's lines go into the same lists, one after another.
TEST(MWRenderPathLinesTest, linesAreAppendedToThoseThere) {
    const osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
    const osg::ref_ptr<osg::Vec4Array> colours = new osg::Vec4Array;
    const PathAnswer answer{ .mOrigin = PathOrigin::Mesh, .mGoal = { 9, 0, 0 } };
    appendPathLines({}, { { 9, 0, 0 } }, answer, 255, *vertices, *colours);
    appendPathLines({ 0, 1, 0 }, { { 9, 1, 0 } }, answer, 255, *vertices, *colours);
    ASSERT_EQ(vertices->size(), 4u);
    ASSERT_EQ(colours->size(), 4u);
    EXPECT_EQ((*vertices)[2], osg::Vec3f(0, 1, 34));
}
} // namespace
} // namespace MWRender
