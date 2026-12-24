#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <osg/Matrixf>
#include <osg/Vec2i>

#include <components/esm3/refnum.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>
#include <components/terrain/pagedcellref.hpp>

#include "heldcell.hpp"

namespace Rtx
{
    /// **What the game says of the references the content places**, which the content files cannot: a script
    /// disabled one, the game deleted or moved one, a visibility gate decided, the world's day-night switches
    /// turned. The word alone, kept for the cells not yet held and answered as each is; `CellPlacer` applies it
    /// to the cells it holds, and the one rule of what the word keeps down is here (`standsBy`).
    class ReferenceWord
    {
    public:
        /// Where the game holds a reference it moved. The content stands a reference in one cell, which is the
        /// one cell that holds any of it, found once it is held (`mHome`, the placer's to write).
        struct Moved
        {
            ESM::RefNum mRefNum;
            osg::Matrixf mTransform;
            bool mAway = false;
            std::optional<osg::Vec2i> mHome;
        };

        /// What `move` answers: the reference's entry, and whether the game had moved it before.
        struct MovedEntry
        {
            Moved& mMoved;
            bool mKnown = false;
        };

        /// A script disabled the reference, or enabled it again.
        void setEnabled(ESM::RefNum refnum, bool enabled);

        /// The game deleted the reference, for good. Whether this is the first it was told.
        bool blacklist(ESM::RefNum refnum);

        /// The game holds the reference at `transform` now, or `away`, in another cell than the content's.
        MovedEntry move(ESM::RefNum refnum, const osg::Matrixf& transform, bool away);

        /// What a visibility gate says of the references behind it.
        void setGate(std::uint32_t gate, Terrain::GateState state);

        /// Which child the world's day-night switches show. Whether it changed.
        bool setNightDay(NightDayMode mode);

        /// Every reference the game moved, sorted by the reference. **Bounded by the content's references a
        /// script moves**, statics, doors and lamps: an actor's move never reaches the ring
        /// (`MWRender::ringMayHold`), and the list goes with the game (`forget`).
        std::span<Moved> getMoved() { return mMoved; }

        /// Forgets every script's word, every deletion and every move: the world is cleared for a new game or a
        /// saved one. The gates and the mode are told again by the game that follows.
        void forget();

        /// What the game has said of `refnum` so far, for a reference of a cell being adopted.
        ReferenceState heard(ESM::RefNum refnum, std::uint32_t gate) const;

        /// Whether nothing the game says keeps the reference down: the blacklist, its gate, or a script's word.
        /// The one rule for a placement and a lamp's light.
        bool standsBy(const ReferenceState& reference) const;

        /// Whether nothing keeps a placement shown in `modes` down: the day-night mode, or what the game says of its
        /// reference.
        bool stands(const NightDayModes modes, const ReferenceState& reference) const
        {
            return modes.has(mNightDay) && standsBy(reference);
        }

        /// What `gate` said last, `Unknown` where it said nothing yet.
        Terrain::GateState stateOf(std::uint32_t gate) const
        {
            return gate < mGates.size() ? mGates[gate] : Terrain::GateState::Unknown;
        }

    private:
        /// References a script has disabled, sorted.
        std::vector<ESM::RefNum> mDisabled;

        /// References the game blacklisted, sorted. Apart from the disabled, because a script may
        /// enable one of those again and never one of these.
        std::vector<ESM::RefNum> mBlacklisted;

        std::vector<Moved> mMoved;

        /// What each gate said last, `Unknown` past the last one told.
        std::vector<Terrain::GateState> mGates;

        NightDayMode mNightDay = NightDayMode::Default;
    };
}
