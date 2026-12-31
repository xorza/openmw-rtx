#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <components/common/containers/rowspan.hpp>
#include <components/common/containers/slots.hpp>
#include <components/rtx/base/holdtier.hpp>

namespace Rtx {
/// `SlotRows` for rows other rows hold, each hold stating a tier (`HoldTier`), counted a tier, so a row's tier is
/// the best any hold on it states: a texture is held by materials, a material by the identity that met it and the
/// placements wearing it, a mesh by its identity and the placements standing on it. The table frees the row the
/// drop after which nothing holds it at any tier. **How many hold a row is the sum of its tiers**, and no count
/// kept beside them.
///
/// A base, readers public and the rest protected, as `CountedRows` is and for its reason.
///
/// @tparam I the table's row (`RowIndex`).
template <class Row, class I>
class HeldRows {
public:
    std::size_t size() const { return mRows.size(); }

    std::size_t getLiveCount() const { return mRows.getLiveCount(); }

    std::uint64_t getFreedCount() const { return mRows.getFreedCount(); }

    bool isLive(const I slot) const { return mRows.isLive(slot); }

    RowSpan<const Row, I> getRows() const { return mRows.getRows(); }

    /// How many things hold `slot`, at every tier together.
    std::uint32_t getHolds(const I slot) const {
        assert(slot.at() < mByTier.size());
        std::uint32_t holds = 0;
        for (const std::uint32_t ofTier : mByTier[slot.at()]) {
            holds += ofTier;
        }
        return holds;
    }

    /// The best tier any hold on `slot` states, `Unheld` where none holds it.
    HoldTier getTier(const I slot) const {
        assert(slot.at() < mByTier.size());
        const std::array<std::uint32_t, sHoldTierCount>& byTier = mByTier[slot.at()];
        for (std::size_t tier = 0; tier < sHoldTierCount; ++tier) {
            if (byTier[tier] > 0) {
                return static_cast<HoldTier>(tier);
            }
        }
        return HoldTier::Unheld;
    }

protected:
    const Row& rowAt(const I slot) const { return mRows.at(slot); }

    Row& rowAt(const I slot) { return mRows.at(slot); }

    /// `SlotRows::reserve`, and the tiers beside the rows.
    void reserveRows(std::size_t count) {
        mRows.reserve(count);
        mByTier.reserve(count);
    }

    /// `SlotRows::take`, the slot arriving with no holds: the caller holds it before anything can drop it.
    I takeRow(Row row) {
        const I index = mRows.take(std::move(row));
        if (index.at() == mByTier.size()) {
            mByTier.emplace_back();
        }
        assert(getHolds(index) == 0 && "a free slot something still holds");
        return index;
    }

    void freeRow(const I slot) {
        assert(getHolds(slot) == 0 && "a slot freed while something holds it");
        mRows.free(slot);
    }

    void holdRow(const I slot, const HoldTier tier) {
        assert(isLive(slot) && "a hold on a slot nothing stands in");
        assert(tier != HoldTier::Unheld && "a hold that states no tier");
        ++mByTier[slot.at()][static_cast<std::size_t>(tier)];
    }

    /// Counts one holder of `tier` off `slot`, and says whether that was the last of any tier, which is where the
    /// table frees the row.
    bool dropRow(const I slot, const HoldTier tier) {
        assert(slot.at() < mByTier.size());
        assert(tier != HoldTier::Unheld && "a hold that states no tier");
        std::uint32_t& ofTier = mByTier[slot.at()][static_cast<std::size_t>(tier)];
        assert(ofTier > 0 && "a slot given back at a tier more often than it was held at it");
        --ofTier;
        return getHolds(slot) == 0;
    }

private:
    SlotRows<Row, I> mRows;

    /// How many holds stand on a row at each tier, parallel to the rows.
    std::vector<std::array<std::uint32_t, sHoldTierCount>> mByTier;
};
} // namespace Rtx
