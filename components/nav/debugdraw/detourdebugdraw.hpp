#pragma once

#include <cstdint>

#include <osg/Geometry>
#include <osg/PrimitiveSet>
#include <osg/Vec3f>
#include <osg/ref_ptr>

namespace osg {
class Group;
}

namespace Nav {
/// Fills a group with what is drawn between a `begin` and an `end`. Places have their height second.
class DebugDraw {
public:
    explicit DebugDraw(
        osg::Group& group,
        const osg::ref_ptr<osg::StateSet>& stateSet,
        const osg::Vec3f& shift,
        float recastInvertedScaleFactor
    );

    void begin(osg::PrimitiveSet::Mode mode);

    void addVertex(const osg::Vec3f& position, std::uint32_t colour);

    void addLine(const osg::Vec3f& from, const osg::Vec3f& to, std::uint32_t colour);

    /// A circle on the ground.
    void addCircle(const osg::Vec3f& centre, float radius, std::uint32_t colour);

    /// An arc from one place to another with an arrow at its end, `rise` of its length high.
    void addArc(const osg::Vec3f& from, const osg::Vec3f& to, float rise, float arrowSize, std::uint32_t colour);

    void end();

private:
    osg::Group& mGroup;
    osg::ref_ptr<osg::StateSet> mStateSet;
    osg::Vec3f mShift;
    float mRecastInvertedScaleFactor;
    osg::PrimitiveSet::Mode mMode = osg::PrimitiveSet::POINTS;
    osg::ref_ptr<osg::Vec3Array> mVertices;
    osg::ref_ptr<osg::Vec4Array> mColors;
};

osg::ref_ptr<osg::StateSet> makeDetourGroupStateSet();
} // namespace Nav
