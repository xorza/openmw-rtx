#pragma once

#include <cstdint>

#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/worldtransform.hpp>

namespace Rtx
{
    /// One thing the ring may stand in the top level: what it is, where, and the slot it holds
    /// while it stands. The one shape a static and a cell's ground share, so one call stands
    /// either and one call drops it.
    struct Stood
    {
        MeshIndex mMesh = sNoRow;
        MaterialIndex mMaterial = sNoRow;
        WorldTransform mTransform;

        /// Whether it is the model of a lamp that gives light, which the bounce takes no glow from
        /// (`MeshInstance::mLampBody`).
        bool mLampBody = false;

        /// Whether it shows the face wound clockwise (`MeshInstance::mClockwise`).
        bool mClockwise = false;

        /// What it is in every run of the same content (`MeshInstance::mKey`): its reference and part, or its
        /// cell for a ground.
        std::uint32_t mKey = 0;

        /// The slot it stands in, or none while the size rule, a script or the ring keeps it out.
        PlacementIndex mSlot = sNoRow;

        bool isStanding() const { return mSlot != sNoRow; }
    };
}
