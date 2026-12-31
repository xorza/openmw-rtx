// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
// What draws the mesh here is altered from Recast's DebugUtils (github.com/recastnavigation/recastnavigation), and not
// the original.

#include "detourdebugdraw.hpp"

#include <cmath>
#include <cstdint>
#include <utility>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <osg/Group>
#include <osg/Math>
#include <osg/PolygonOffset>

#include <components/common/math/math.hpp>
#include <components/sceneutil/depth.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/util.hpp>

namespace Nav {
DebugDraw::DebugDraw(
    osg::Group& group,
    const osg::ref_ptr<osg::StateSet>& stateSet,
    const osg::Vec3f& shift,
    float recastInvertedScaleFactor
)
    : mGroup(group)
    , mStateSet(stateSet)
    , mShift(shift)
    , mRecastInvertedScaleFactor(recastInvertedScaleFactor) {}

void DebugDraw::begin(const osg::PrimitiveSet::Mode mode) {
    mMode = mode;
    mVertices = new osg::Vec3Array;
    mColors = new osg::Vec4Array;
}

void DebugDraw::addVertex(const glm::vec3& position, const std::uint32_t colour) {
    const osg::Vec3f place(position.x, position.z, position.y);
    mVertices->push_back(place * mRecastInvertedScaleFactor + mShift);
    mColors->push_back(SceneUtil::colourFromRGBA(colour));
}

void DebugDraw::addLine(const glm::vec3& from, const glm::vec3& to, const std::uint32_t colour) {
    addVertex(from, colour);
    addVertex(to, colour);
}

void DebugDraw::addCircle(const glm::vec3& centre, const float radius, const std::uint32_t colour) {
    constexpr std::int32_t segments = 40;
    const auto at = [&](const std::int32_t segment) {
        const float angle = static_cast<float>(segment) / segments * 2 * osg::PIf;
        return centre + glm::vec3(std::cos(angle), 0, std::sin(angle)) * radius;
    };
    for (std::int32_t i = 0; i < segments; ++i) {
        addLine(at(i), at(i + 1), colour);
    }
}

void DebugDraw::addArc(
    const glm::vec3& from,
    const glm::vec3& to,
    const float rise,
    const float arrowSize,
    const std::uint32_t colour
) {
    constexpr std::int32_t segments = 8;
    constexpr float margin = 0.05f;
    const glm::vec3 way = to - from;
    const float height = glm::length(way) * rise;
    const auto at = [&](const float share) {
        const float offMiddle = share * 2 - 1;
        return from + way * share + glm::vec3(0, height * (1 - offMiddle * offMiddle), 0);
    };
    constexpr float step = (1 - 2 * margin) / segments;
    for (std::int32_t i = 0; i < segments; ++i) {
        addLine(at(margin + static_cast<float>(i) * step), at(margin + static_cast<float>(i + 1) * step), colour);
    }

    const glm::vec3 tip = at(1 - margin);
    glm::vec3 back = at(1 - 2 * margin) - tip;
    if (Common::normalizeInPlace(back) < 0.001f) {
        return;
    }
    const glm::vec3 aside = glm::cross(glm::vec3(0, 1, 0), back);
    addLine(tip, tip + back * arrowSize + aside * (arrowSize / 3), colour);
    addLine(tip, tip + back * arrowSize - aside * (arrowSize / 3), colour);
}

void DebugDraw::end() {
    const osg::ref_ptr<osg::DrawArrays> drawArrays
        = new osg::DrawArrays(mMode, 0, static_cast<std::int32_t>(mVertices->size()));

    osg::ref_ptr<osg::Geometry> geometry(new osg::Geometry);
    geometry->setStateSet(mStateSet);
    geometry->addPrimitiveSet(drawArrays);
    geometry->setVertexArray(std::exchange(mVertices, nullptr));
    geometry->setColorArray(std::exchange(mColors, nullptr), osg::Array::BIND_PER_VERTEX);

    mGroup.addChild(geometry);
}

osg::ref_ptr<osg::StateSet> makeDetourGroupStateSet() {
    osg::ref_ptr<SceneUtil::Material> material = new SceneUtil::Material;
    material->setVertexColorMode(SceneUtil::VertexColorModes::AmbientAndDiffuse);

    const float polygonOffsetFactor = SceneUtil::AutoDepth::isReversed() ? 1.0f : -1.0f;
    const float polygonOffsetUnits = SceneUtil::AutoDepth::isReversed() ? 1.0f : -1.0f;
    osg::ref_ptr<osg::PolygonOffset> polygonOffset = new osg::PolygonOffset(polygonOffsetFactor, polygonOffsetUnits);

    osg::ref_ptr<osg::StateSet> stateSet = new osg::StateSet;
    stateSet->setAttribute(material);
    stateSet->setAttributeAndModes(polygonOffset);
    return stateSet;
}
} // namespace Nav
