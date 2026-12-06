#pragma once

#include <concepts>
#include <span>
#include <vector>

#include <apps/openmw/mwworld/ptr.hpp>
#include <components/misc/worldposition.hpp>

#include "sceneframe.hpp"

namespace MWWorld
{
    class CellStore;
}

namespace MWRender
{
    /// **What rings the water, decided once a frame above the seam**: the actors that may wade, kept as the game
    /// adds, moves and removes them, and what struck the surface since the last frame. A frame carries the rings
    /// decided for it (`SceneFrame::mRings`), so no renderer keeps an actor's handle or asks the world while it
    /// draws. An actor that leaves one loaded cell for another is told here (`updatePtr`), where a list that
    /// was not let go of it once the cell it left unloaded.
    class WaterWakes
    {
    public:
        /// An actor that may wade, once however often it is added.
        void add(const MWWorld::Ptr& actor);
        void remove(const MWWorld::Ptr& actor);

        /// The actor kept as `old` is `updated` from here on: it changed cells. Nothing where `old` is not kept.
        void updatePtr(const MWWorld::Ptr& old, const MWWorld::Ptr& updated);

        /// Forgets every actor of `cell` but `player`, who is renewed as the game moves them and never unloaded.
        void removeCell(const MWWorld::CellStore& cell, const MWWorld::Ptr& player);

        /// Something struck the water at `at`, where it landed whole: pressed on the next frame decided, where it
        /// is near enough the surface (`strikesWater`).
        void strike(const Misc::WorldPosition& at);

        /// Forgets the strikes not yet pressed: the worldspace changed, or nothing shows the world.
        void dropStrikes() { mStrikes.clear(); }

        /// The frame's rings: one at each kept actor in a cell for whom `wades` answers, every frame and not on a
        /// timer, since a ring a frame is a wake and one every second and a half a row of rings; and one at each
        /// strike near enough the surface, which are then spent. **A frame the simulation stood still on decides
        /// none and keeps its strikes**, since a ring pressed there is one on a frame the game did not have, and
        /// hidden water drops them. Stands until the next call.
        template <std::predicate<const MWWorld::ConstPtr&> Wades>
        std::span<const WaterRing> decide(const WaterState& water, const bool simulated, Wades wades)
        {
            if (!beginRings(water, simulated))
                return mRings;
            for (const MWWorld::ConstPtr& actor : mActors)
                if (actor.isInCell() && wades(actor))
                    press(actor.getRefData().getWorldPosition());
            pressStrikes(water);
            return mRings;
        }

    private:
        /// Clears the frame's rings; whether any is to be pressed.
        bool beginRings(const WaterState& water, bool simulated);

        void press(const Misc::WorldPosition& at);
        void pressStrikes(const WaterState& water);

        std::vector<MWWorld::ConstPtr> mActors;
        std::vector<Misc::WorldPosition> mStrikes;
        std::vector<WaterRing> mRings;
    };
}
