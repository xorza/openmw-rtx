#pragma once

#include <span>
#include <vector>

#include <osg/Vec3f>

#include <components/rtx/common/index.hpp>

#include "heldcell.hpp"
#include "heldgrass.hpp"
#include "worldaround.hpp"

namespace Rtx
{
    class SceneDesc;

    /// **What the cells the ring holds ask of their materials' textures**, each at the footprint its distance
    /// makes of it (`docs/architecture.md`, "A texture stands from the level its nearest user asks"): gathered as
    /// a cell is held, asked again as its distance crosses a band, and taken back before the cell is let go.
    class RingAsks
    {
    public:
        explicit RingAsks(SceneDesc& scene)
            : mScene(scene)
        {
        }

        /// Fills `held.mAsks` from its placements and its ground, each material once at its finest footprint, and how
        /// far its placements reach out (`RingAsk`). Nothing is asked until `askByDistance`.
        void gather(HeldCell& held) const;

        /// **Asks each material `cell` holds at the footprint its distance makes of it**, where the distance moved to
        /// another band or what the eye resolves changed, `sightMoved`. The bands double from a cell's size, the
        /// first reaching it, and a cell asks the near edge of the band before its own: its levels arrive a band
        /// ahead of the eye, as the ring reads a band ahead. The distance is the nearest of the eye's and
        /// `predicted`'s centres'.
        void askByDistance(
            HeldCell& cell, const WorldAround& around, std::span<const osg::Vec3f> predicted, bool sightMoved);

        /// Asks the materials a cell's grass wears, each once, at the finest footprint, for as long as it is held:
        /// a plant stands within the groundcover's reach, which is near.
        void askFinest(HeldGrass& held);

        /// Takes back everything `cell` or `grass` asks, before what it holds is let go of.
        void unaskAll(HeldCell& cell);
        void unaskAll(HeldGrass& grass);

    private:
        SceneDesc& mScene;

        // Refilled per cell's grass asked: the materials its placements wear, each once.
        std::vector<MaterialIndex> mWornScratch;
    };
}
