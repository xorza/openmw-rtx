#include "referenceword.hpp"

#include <algorithm>
#include <cassert>

namespace Rtx
{
    namespace
    {
        bool isListed(const std::vector<ESM::RefNum>& sorted, const ESM::RefNum refnum)
        {
            return std::binary_search(sorted.begin(), sorted.end(), refnum);
        }
    }

    void ReferenceWord::setEnabled(const ESM::RefNum refnum, const bool enabled)
    {
        const auto at = std::lower_bound(mDisabled.begin(), mDisabled.end(), refnum);
        const bool known = at != mDisabled.end() && *at == refnum;

        if (enabled && known)
            mDisabled.erase(at);
        else if (!enabled && !known)
            mDisabled.insert(at, refnum);
    }

    bool ReferenceWord::blacklist(const ESM::RefNum refnum)
    {
        const auto at = std::lower_bound(mBlacklisted.begin(), mBlacklisted.end(), refnum);
        if (at != mBlacklisted.end() && *at == refnum)
            return false;

        mBlacklisted.insert(at, refnum);
        return true;
    }

    ReferenceWord::MovedEntry ReferenceWord::move(
        const ESM::RefNum refnum, const osg::Matrixf& transform, const bool away)
    {
        auto at = std::lower_bound(mMoved.begin(), mMoved.end(), refnum,
            [](const Moved& known, ESM::RefNum asked) { return known.mRefNum < asked; });
        const bool known = at != mMoved.end() && at->mRefNum == refnum;
        if (!known)
            at = mMoved.insert(at, Moved{ .mRefNum = refnum, .mTransform = {}, .mAway = away, .mHome = std::nullopt });
        at->mTransform = transform;
        at->mAway = away;
        return MovedEntry{ .mMoved = *at, .mKnown = known };
    }

    void ReferenceWord::setGate(const std::uint32_t gate, const Terrain::GateState state)
    {
        assert(gate != Terrain::sNoGate && "a gate told of that is none");
        if (gate >= mGates.size())
            mGates.resize(gate + 1, Terrain::GateState::Unknown);
        mGates[gate] = state;
    }

    bool ReferenceWord::setNightDay(const NightDayMode mode)
    {
        if (mode == mNightDay)
            return false;
        mNightDay = mode;
        return true;
    }

    void ReferenceWord::forget()
    {
        mMoved.clear();
        mDisabled.clear();
        mBlacklisted.clear();
    }

    ReferenceState ReferenceWord::heard(const ESM::RefNum refnum, const std::uint32_t gate) const
    {
        return ReferenceState{
            .mRefNum = refnum,
            .mGate = gate,
            .mDisabled = isListed(mDisabled, refnum),
            .mBlacklisted = isListed(mBlacklisted, refnum),
        };
    }

    bool ReferenceWord::standsBy(const ReferenceState& reference) const
    {
        if (reference.mBlacklisted || reference.mAway)
            return false;
        if (reference.mGate == Terrain::sNoGate)
            return !reference.mDisabled;

        // A gate that decided is the game's answer for the cells it has not loaded, and a script's
        // word on the reference is an answer the gate has since moved past: the stage a visit
        // took down stands again from afar once the story reaches it.
        switch (stateOf(reference.mGate))
        {
            case Terrain::GateState::Open:
                return true;
            case Terrain::GateState::Closed:
            case Terrain::GateState::Unknown:
                return false;
            case Terrain::GateState::Undecided:
                break;
        }

        return !reference.mDisabled;
    }
}
