#pragma once

#include <cstdint>
#include <vector>

#include <osg/Array>
#include <osg/Vec3f>

namespace MWMechanics {
struct PathAnswer;
}

namespace MWRender {
/// Appends the lines that show the path of an actor whose feet stand at `position`: a pair of vertices a line, and a
/// colour a vertex that says how the path was found. A leg nobody looked a way for is dashed, and a path not found is
/// a cross at the actor and a fainter line to its goal. Nothing for an actor that has arrived. `alpha`, of 255, is what
/// all of it is painted over the picture at.
void appendPathLines(
    const osg::Vec3f& position,
    const std::vector<osg::Vec3f>& points,
    const MWMechanics::PathAnswer& answer,
    std::uint32_t alpha,
    osg::Vec3Array& vertices,
    osg::Vec4Array& colours
);
} // namespace MWRender
