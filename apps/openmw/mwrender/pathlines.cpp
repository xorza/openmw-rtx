#include "pathlines.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include <osg/Vec4f>

#include <apps/openmw/mwmechanics/pathfinding.hpp>
#include <components/misc/constants.hpp>
#include <components/sceneutil/navigationcolours.hpp>
#include <components/sceneutil/util.hpp>

namespace MWRender {
namespace {
/// Above the path by the height an actor steps up, so the ground between two points hides little of a line.
const osg::Vec3f sLift(0.0f, 0.0f, Constants::sStepSizeUp);

/// How long a dash is, and the gap after it.
constexpr float sDash = 16.0f;

/// The most dashes a leg is drawn in: they grow on one longer than this many take.
constexpr float sDashesMax = 128.0f;

/// Half the width of the cross where a path is not found.
constexpr float sCross = 24.0f;

/// What the line to a goal nothing leads to is painted over the picture at.
constexpr std::uint32_t sFaint = 128;

class Pen {
public:
    Pen(std::uint32_t colour, osg::Vec3Array& vertices, osg::Vec4Array& colours)
        : mColour(SceneUtil::colourFromRGBA(colour))
        , mVertices(vertices)
        , mColours(colours) {}

    void line(const osg::Vec3f& from, const osg::Vec3f& to) {
        mVertices.push_back(from);
        mVertices.push_back(to);
        mColours.push_back(mColour);
        mColours.push_back(mColour);
    }

    void dashes(const osg::Vec3f& from, const osg::Vec3f& to) {
        const osg::Vec3f leg = to - from;
        const float length = leg.length();
        const float dash = std::max(sDash, length / (2.0f * sDashesMax));
        for (std::size_t i = 0; static_cast<float>(2 * i) * dash < length; ++i) {
            const float begin = static_cast<float>(2 * i) * dash;
            const float end = std::min(begin + dash, length);
            line(from + leg * (begin / length), from + leg * (end / length));
        }
    }

private:
    osg::Vec4f mColour;
    osg::Vec3Array& mVertices;
    osg::Vec4Array& mColours;
};

std::uint32_t colourOf(MWMechanics::PathOrigin origin) {
    using MWMechanics::PathOrigin;
    using namespace SceneUtil::NavigationColours;
    switch (origin) {
        case PathOrigin::Mesh:
            return sPath;
        case PathOrigin::MeshAndPathgrid:
            return sPathgrid;
        case PathOrigin::MeshPart:
            return sPathPart;
        case PathOrigin::Pathgrid:
            return sPathNodes;
        case PathOrigin::Straight:
            return sPathStraight;
        case PathOrigin::NoMesh:
        case PathOrigin::NotFound:
            return sPathMissing;
    }
    return sPathMissing;
}
} // namespace

void appendPathLines(
    const osg::Vec3f& position,
    const std::deque<osg::Vec3f>& points,
    const MWMechanics::PathAnswer& answer,
    osg::Vec3Array& vertices,
    osg::Vec4Array& colours
) {
    using MWMechanics::PathOrigin;

    if (answer.mArrived) {
        return;
    }

    const std::uint32_t colour = colourOf(answer.mOrigin);
    Pen pen(colour, vertices, colours);

    if (answer.mOrigin == PathOrigin::NotFound) {
        const osg::Vec3f at = position + sLift;
        pen.line(at - osg::Vec3f(sCross, sCross, 0.0f), at + osg::Vec3f(sCross, sCross, 0.0f));
        pen.line(at - osg::Vec3f(sCross, -sCross, 0.0f), at + osg::Vec3f(sCross, -sCross, 0.0f));
        Pen(SceneUtil::NavigationColours::withAlpha(colour, sFaint), vertices, colours).line(at, answer.mGoal + sLift);
        return;
    }

    const bool allStraight = answer.mOrigin == PathOrigin::Straight || answer.mOrigin == PathOrigin::NoMesh;
    osg::Vec3f from = position + sLift;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const osg::Vec3f to = points[i] + sLift;
        if (allStraight || (answer.mEndsStraight && i + 1 == points.size())) {
            pen.dashes(from, to);
        } else {
            pen.line(from, to);
        }
        from = to;
    }
}
} // namespace MWRender
