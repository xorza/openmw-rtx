#pragma once

#include <algorithm>
#include <cassert>
#include <vector>

#include <osg/Vec2i>

#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/scene/rowhold.hpp>

#include "heldcell.hpp"
#include "stood.hpp"

namespace Rtx
{
    /// One part of a plant the ring may stand. No reference's word reaches it: no script names a reference of a
    /// groundcover file, and the game moves none.
    struct GrassPlacement
    {
        Stood mStood;

        /// The modes its part is shown in — `PreparedPart::mModes`.
        NightDayModes mModes;
    };

    /// A cell's groundcover the frame has adopted: a placement a part of a plant, stood all
    /// together while the cell is within the groundcover's reach and dropped all together past it.
    /// No size rule, no gate and no script: a plant is small everywhere, and no script names a
    /// reference of a groundcover file. Its vectors are kept when it is dropped, as a cell's are.
    struct HeldGrass
    {
        osg::Vec2i mCell;

        std::vector<GrassPlacement> mPlacements;

        /// Its placements that turn to the eye, by their slot ascending.
        std::vector<TurnedPlacement> mTurned;

        /// The materials its placements wear, each once, which it asks at the finest footprint for as long as it is
        /// held: a plant stands within the groundcover's reach, which is near.
        std::vector<MaterialAsk> mAsked;

        std::vector<PreparedModel*> mModels;

        /// Whether `mPlacements` stand, which `CellPlacer::place` decides on every walk.
        bool mShown = false;

        /// Empties it for the next cell, keeping the room every list grew.
        void reuse()
        {
            assert(std::none_of(mPlacements.begin(), mPlacements.end(), [](const GrassPlacement& placement) {
                return placement.mStood.isStanding();
            }) && "a cell's grass reused with something still standing");

            assert(mAsked.empty() && "a cell's grass reused with its asks still standing");
            reuseKeeping(*this, &HeldGrass::mPlacements, &HeldGrass::mTurned, &HeldGrass::mModels, &HeldGrass::mAsked);
        }
    };
}
