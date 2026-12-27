#pragma once

#include <vector>

#include <osg/Vec2i>

#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/mirror/cells/read/preparedground.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/scene/material.hpp>

#include "heldcell.hpp"
#include "worldaround.hpp"

namespace Rtx
{
    class SceneDesc;

    /// **A cell's ground adopted into the scene**: its mesh, its layers' textures and masks and its material, on
    /// rows held on the scene, because the ground is the one thing the ring stands that no model was read for and
    /// no drawable or state set will ever name. What stands of it in the top level is `CellPlacer`'s, as every
    /// placement's is.
    class GroundAdopter
    {
    public:
        explicit GroundAdopter(SceneDesc& scene)
            : mScene(scene)
        {
        }

        /// Adopts `ground`, the ground of the cell at `cell`, into `stands`, which holds none: nothing where the
        /// land stands nothing. Held `Kept` until `retier`. `around` says whether it shades from its stack.
        void adopt(const PreparedGround& ground, const osg::Vec2i& cell, HeldGround& stands, const WorldAround& around,
            ExtractionStats& stats);

        /// Takes the ground's holds again at `tier` where they stand at another, the new before the old goes.
        void retier(HeldGround& ground, HoldTier tier);

        /// Gives the ground's rows back, once its placement is out of the top level, and empties `ground`.
        void letGo(HeldGround& ground);

        /// Which hits on a cell's ground, whose material is `ground`, read its stack flattened, where
        /// the eye stands now.
        static GroundFlattening flatteningOf(const osg::Vec2i& cell, const Material& ground, const WorldAround& around);

    private:
        SceneDesc& mScene;

        // Refilled per ground adopted.
        std::vector<MaterialLayer> mLayerScratch;
    };
}
