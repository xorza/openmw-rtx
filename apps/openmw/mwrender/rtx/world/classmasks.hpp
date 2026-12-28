#pragma once

#include <array>
#include <cstdint>

#include <osg/Node>

#include <apps/openmw/mwrender/vismask.hpp>
#include <components/rtx/scene/mesh.hpp>

namespace MWRender
{
    /// One class of thing the ray tracer sorts a placement by, and the node mask the game puts on
    /// the root of it.
    struct ClassMask
    {
        Rtx::InstanceClass mClass;
        osg::Node::NodeMask mNodes;
    };

    /// The one mapping from the game's masks to the ray tracer's classes, read both ways:
    /// `describeView` turns a camera's cull mask into the classes its rays meet, and `WorldMirror`
    /// names the roots the walk sorts by. `Static` is what states none of the others, so the walk
    /// is never told its mask.
    inline constexpr std::array<ClassMask, 4> sClassMasks{
        ClassMask{
            Rtx::InstanceClass::Static, Mask_Object | Mask_Static | Mask_Terrain | Mask_Groundcover | Mask_Billboard },
        ClassMask{ Rtx::InstanceClass::Actor, Mask_Actor | Mask_Player },
        ClassMask{ Rtx::InstanceClass::Effect, Mask_Effect },
        ClassMask{ Rtx::InstanceClass::FirstPerson, Mask_FirstPerson },
    };

    /// What every walk this renderer makes takes: an exclusion of what the ray tracer draws itself, never a
    /// selection. A node mask is AND-ed at every node, so naming `Mask_WeatherParticles` for "the weather
    /// subtree" extracted every storm without its particles, which are marked `Mask_ParticleSystem`; which
    /// subtree is walked is where the walk starts. The ground is the ring's: what `TracedTerrain` stands
    /// under `Mask_Terrain` is the intersector's, and walked it would be placed a second time.
    ///
    /// `Mask_UpdateVisitor` is what the content hides with, named here rather than asked of
    /// `NifOsg::Loader`, which `RenderingManager` tells only after this renderer is built: asked, the
    /// mask would subtract nought and every node a `NifOsg::VisController` hides would be traced (the
    /// Heart of Lorkhan wearing its whole destruction). `MWRender::ObjectPaging` does the same with the
    /// same bit, and `WorldMirror::mirror` checks the loader against it.
    inline constexpr osg::Node::NodeMask sWorldTraversal
        = ~static_cast<osg::Node::NodeMask>(Mask_Sky | Mask_Sun | Mask_SimpleWater | Mask_Terrain | Mask_UpdateVisitor);

    /// What a camera's cull mask says to the trace.
    struct ViewDescription
    {
        /// Which `Rtx::InstanceClass`es its rays meet, and whether it draws the sprites and the
        /// water.
        std::uint32_t mRayMask = 0;

        /// Whether the world's lamps light it: `Mask_Lighting`, which the rasterizer's light
        /// manager hands a camera its lights by.
        bool mLamps = false;
    };

    /// A camera's cull mask as the trace reads it. The one translation, so both renderers read one
    /// mask.
    ViewDescription describeView(osg::Node::NodeMask cullMask);
}
