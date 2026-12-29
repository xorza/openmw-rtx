#pragma once

#include <cstdint>

#include <DebugDraw.h>
#include <osg/Geometry>

namespace osg
{
class Group;
}

namespace SceneUtil
{
class DebugDraw : public duDebugDraw
{
public:
    explicit DebugDraw(
        osg::Group& group,
        const osg::ref_ptr<osg::StateSet>& stateSet,
        const osg::Vec3f& shift,
        float recastInvertedScaleFactor
    );

    void depthMask(bool state) override;

    void texture(bool state) override;

    void begin(osg::PrimitiveSet::Mode mode, float size);

    void begin(duDebugDrawPrimitives prim, float size) override;

    void vertex(const float* pos, std::uint32_t color) override;

    void vertex(const float x, const float y, const float z, std::uint32_t color) override;

    void vertex(const float* pos, std::uint32_t color, const float* uv) override;

    void vertex(
        const float x,
        const float y,
        const float z,
        std::uint32_t color,
        const float u,
        const float v
    ) override;

    void end() override;

private:
    osg::Group& mGroup;
    osg::ref_ptr<osg::StateSet> mStateSet;
    osg::Vec3f mShift;
    float mRecastInvertedScaleFactor;
    osg::PrimitiveSet::Mode mMode = osg::PrimitiveSet::POINTS;
    float mSize = 1.0f;
    osg::ref_ptr<osg::Vec3Array> mVertices;
    osg::ref_ptr<osg::Vec4Array> mColors;

    void addVertex(osg::Vec3f&& position);

    void addColor(osg::Vec4f&& value);
};

osg::ref_ptr<osg::StateSet> makeDetourGroupStateSet();
} // namespace SceneUtil
