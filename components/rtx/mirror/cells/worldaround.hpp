#pragma once

#include <osg/Vec3f>
#include <osg/Vec4i>

#include <components/rtx/mirror/cells/read/cellworld.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>

namespace Rtx
{
    /// **What the eye resolves**, which a held cell asks its materials' textures by at its distance (`CellPlacer`):
    /// the angle a pixel's cone opens by at the render size (`Shaders::Camera::mSpreadAngle`) and the frame's level
    /// bias. A spread of nought asks the finest level of everything, which is what a frame with no camera yet is told.
    struct Sight
    {
        float mSpreadAngle = 0.0f;
        float mLevelBias = 0.0f;

        bool operator==(const Sight&) const = default;
    };

    /// Where the eye stands and how much world there is around it, as one value the ring reads.
    struct WorldAround
    {
        /// What is read and where from. A world with no storage is a world with none.
        CellWorld mWorld;

        /// Where the eye is, which decides every ring.
        osg::Vec3f mEye;

        /// How far out anything is stood, in units — `CellGrid::reachOf`. Told rather than asked,
        /// so this library reads no settings. Nought stands nothing.
        float mReach = 0.0f;

        /// How far out groundcover is stood, in units: `[Groundcover] rendering distance`, measured
        /// from the eye to a cell's square as the rasterizer measures a chunk's box. Nought stands
        /// none.
        float mGroundcoverReach = 0.0f;

        /// The cells the game has stood for itself, as `Terrain::World` states them: minimum
        /// inclusive, maximum exclusive.
        osg::Vec4i mActiveGrid;

        /// Whether the eye stands in the exterior worldspace, which is where a distant world is.
        /// False in an interior cell, whose coordinates belong to another space — a quasi-exterior
        /// included, which has a sky (`WorldReading::mOutdoors`) and no distance.
        bool mExterior = true;

        /// The world's clock, in seconds: what a lamp the ring stands is animated by, as the walk
        /// animates the graph's by its frame stamp.
        double mSimulationTime = 0.0;

        /// Which child the game's `NightDaySwitch`es show, which the ring's own copies of them
        /// follow: the town whose windows light at dusk is lit four cells away too.
        NightDayMode mNightDay = NightDayMode::Default;

        /// What the eye resolves (`Sight`), the last frame's: told rather than asked, as the reach is.
        Sight mSight{};
    };
}
