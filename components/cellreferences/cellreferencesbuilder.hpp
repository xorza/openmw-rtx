#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <unordered_map>
#include <vector>

#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/refnum.hpp>

#include "cellreferences.hpp"
#include "placedreference.hpp"

namespace ESM {
class ESMReader;

/// Gathers the references as the content files are read, one file after another in the order they load.
class CellReferencesBuilder {
public:
    CellReferencesBuilder();

    /// Reads those of the record `file` stands in, past what the record says of `cell` itself. Answers the cells it
    /// moves some into, which no file may record.
    std::span<const RefId> read(ESMReader& file, const RefId& cell);

    CellReferences finish() &&;

private:
    /// A run of `mPlaced`, all of one record.
    struct Part {
        std::uint32_t mCell = 0;
        std::uint32_t mRecord = 0; // the how many-th read
        std::size_t mBegin = 0;
        std::size_t mEnd = 0;
    };

    struct Move {
        std::uint32_t mTo = 0;
        std::uint32_t mRecord = 0;
        std::uint32_t mArrival = 0; // the how many-th to come into a cell it did not stand in
        PlacedReference mPlaced;
    };

    std::uint32_t indexOf(const RefId& cell);
    std::uint32_t indexOf(const ReferenceExtras& extras);
    PlacedReference place(const CellRef& reference, bool isDeleted);

    std::vector<RefId> mCells;
    std::unordered_map<RefId, std::uint32_t> mCellIndices;
    std::vector<PlacedReference> mPlaced;
    std::vector<Part> mParts;
    std::map<std::uint32_t, std::map<RefNum, Move>> mMoves; // by the cell they left, the last move of each
    std::uint32_t mRecordCount = 0;
    std::uint32_t mArrivalCount = 0;
    ReferenceExtras mNoExtras;
    std::unordered_map<ReferenceExtras, std::uint32_t, ReferenceExtrasHash> mExtras;

    // What `read` fills over and over
    CellRef mReference;
    MovedCellRef mMoved;
    std::vector<RefId> mTargets;
};
} // namespace ESM
