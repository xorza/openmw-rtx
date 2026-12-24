#pragma once

#include <array>
#include <cstdint>

#include <osg/Vec3f>

namespace Rtx::Testing
{
    /// A unit quad, and the same four positions again as the vertices its back was modelled with, which is how the
    /// content spells a card: eight vertices, not four.
    inline const std::array<osg::Vec3f, 8> sDoubledCard{
        osg::Vec3f(0.0f, 0.0f, 0.0f),
        osg::Vec3f(1.0f, 0.0f, 0.0f),
        osg::Vec3f(1.0f, 1.0f, 0.0f),
        osg::Vec3f(0.0f, 1.0f, 0.0f),
        osg::Vec3f(0.0f, 0.0f, 0.0f),
        osg::Vec3f(1.0f, 0.0f, 0.0f),
        osg::Vec3f(1.0f, 1.0f, 0.0f),
        osg::Vec3f(0.0f, 1.0f, 0.0f),
    };

    /// Its two faces, the back wound the other way on its own four.
    inline constexpr std::array<std::uint32_t, 12> sDoubledCardTriangles{ 0, 1, 2, 0, 2, 3, 6, 5, 4, 7, 6, 4 };
}
