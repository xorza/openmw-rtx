#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/refnum.hpp>

#include "placedreference.hpp"

namespace ESM {
/// **Every reference of the content files, as the files together leave it.** Where several write one, the last decides,
/// its name included. A moved one stands in the cell the last move put it in, whatever is written of it unmoved. A
/// deleted one is kept, marked, as a saved game may name it.
///
/// Nothing changes a table once it is built, so any thread reads one without a lock.
class CellReferences {
public:
    CellReferences() = default;

    /// Those of `cell`, in the order the files first put them there, and then those moved there.
    std::span<const PlacedReference> of(const RefId& cell) const;

    const ReferenceExtras& extrasOf(const PlacedReference& placed) const { return mExtras[placed.mExtras]; }

    CellRef toCellRef(const PlacedReference& placed) const;

    /// How many references of `name` stand, deleted ones left out.
    std::int32_t count(const RefId& name) const;

    /// The cells a reference of `name` stands in, those outdoors first.
    std::span<const RefId> cellsHolding(const RefId& name) const;

    /// The cell the reference of `number` is placed in, a deleted one too; null where no file has one.
    const RefId* cellOf(const RefNum& number) const;

    /// What unlocks a reference that stands, each once.
    std::span<const RefId> keys() const { return mKeys; }

private:
    friend class CellReferencesBuilder;

    struct Named {
        std::int32_t mCount = 0;
        std::uint32_t mFirstCell = 0; // of `mHolding`
        std::uint32_t mCellCount = 0;
    };

    void indexNames(std::span<const RefId> cells);
    void indexNumbers();

    std::vector<PlacedReference> mPlaced; // cell by cell
    std::vector<std::size_t> mStarts; // each cell's first, and the end of the last
    std::unordered_map<RefId, std::uint32_t> mCells; // which cell of `mStarts`
    std::vector<ReferenceExtras> mExtras;
    std::unordered_map<RefId, Named> mNames;
    std::vector<RefId> mHolding; // name by name
    std::vector<RefId> mKeys;
    std::vector<RefId> mNamesOfCells; // as `mStarts` has them
    std::vector<std::uint32_t> mByNumber; // `mPlaced`, by number
};
} // namespace ESM
