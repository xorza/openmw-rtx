#include "cellreferencesbuilder.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <span>
#include <utility>
#include <vector>

namespace ESM {
namespace {
/// Leaves one reference a number, the last. It takes the place of the first of its name, and one a file renamed is
/// another from there on.
class Resolver {
public:
    void resolve(std::vector<PlacedReference>& placed, const std::size_t begin) {
        const auto notRising
            = [](const PlacedReference& left, const PlacedReference& right) { return !(left.mNumber < right.mNumber); };
        const std::span<const PlacedReference> added = std::span(placed).subspan(begin);
        if (std::ranges::adjacent_find(added, notRising) == added.end()) {
            return; // none is there twice
        }

        mOrder.clear();
        for (std::size_t at = begin; at < placed.size(); ++at) {
            mOrder.push_back({ .mNumber = placed[at].mNumber, .mAt = at });
        }
        std::ranges::sort(mOrder, [](const Entry& left, const Entry& right) {
            return left.mNumber == right.mNumber ? left.mAt < right.mAt : left.mNumber < right.mNumber;
        });

        mReplaced.clear();
        for (std::size_t next = 0; next < mOrder.size();) {
            const RefNum number = mOrder[next].mNumber;
            std::size_t kept = mOrder[next].mAt;
            for (++next; next < mOrder.size() && mOrder[next].mNumber == number; ++next) {
                const std::size_t later = mOrder[next].mAt;
                if (placed[later].mName == placed[kept].mName) {
                    placed[kept] = placed[later];
                    mReplaced.push_back(later);
                } else {
                    mReplaced.push_back(std::exchange(kept, later));
                }
            }
        }
        if (mReplaced.empty()) {
            return;
        }
        std::ranges::sort(mReplaced);
        std::size_t to = mReplaced.front();
        auto replaced = mReplaced.begin();
        for (std::size_t at = to; at < placed.size(); ++at) {
            if (replaced != mReplaced.end() && *replaced == at) {
                ++replaced;
            } else {
                placed[to++] = placed[at];
            }
        }
        placed.resize(to);
    }

private:
    struct Entry {
        RefNum mNumber;
        std::size_t mAt = 0;
    };

    std::vector<Entry> mOrder;
    std::vector<std::size_t> mReplaced;
};
} // namespace

CellReferencesBuilder::CellReferencesBuilder() {
    mExtras.emplace(mNoExtras, 0);
}

std::uint32_t CellReferencesBuilder::indexOf(const RefId& cell) {
    const auto [at, isNew] = mCellIndices.try_emplace(cell, static_cast<std::uint32_t>(mCells.size()));
    if (isNew) {
        mCells.push_back(cell);
    }
    return at->second;
}

std::uint32_t CellReferencesBuilder::indexOf(const ReferenceExtras& extras) {
    if (extras == mNoExtras) {
        return 0; // nearly every reference, and spared the hash
    }
    return mExtras.try_emplace(extras, static_cast<std::uint32_t>(mExtras.size())).first->second;
}

PlacedReference CellReferencesBuilder::place(const CellRef& reference, const bool isDeleted) {
    return {
        .mName = reference.mRefID,
        .mNumber = reference.mRefNum,
        .mPosition = reference.mPos,
        .mScale = reference.mScale,
        .mExtras = indexOf(ReferenceExtras(reference, isDeleted)),
    };
}

std::span<const RefId> CellReferencesBuilder::read(ESMReader& file, const RefId& cell) {
    mTargets.clear();
    const std::uint32_t from = indexOf(cell);
    const std::uint32_t record = mRecordCount++;
    const std::size_t begin = mPlaced.size();
    bool isDeleted = false;
    bool isMoved = false;
    while (Cell::getNextRef(file, mReference, isDeleted, mMoved, isMoved)) {
        const PlacedReference placed = place(mReference, isDeleted);
        if (isMoved && !mMoved.mTarget.empty()) {
            const std::uint32_t to = indexOf(mMoved.mTarget);
            const auto [at, isNew] = mMoves[from].try_emplace(mMoved.mRefNum);
            Move& move = at->second;
            if (isNew || move.mTo != to) {
                move.mArrival = mArrivalCount++;
            }
            move.mTo = to;
            move.mRecord = record;
            move.mPlaced = placed;
            mTargets.push_back(mMoved.mTarget);
        } else {
            mPlaced.push_back(placed);
        }
    }
    if (mPlaced.size() != begin) {
        mParts.push_back({ .mCell = from, .mRecord = record, .mBegin = begin, .mEnd = mPlaced.size() });
    }
    return mTargets;
}

CellReferences CellReferencesBuilder::finish() && {
    std::ranges::sort(mParts, {}, [](const Part& part) { return std::pair(part.mCell, part.mRecord); });

    std::vector<const Move*> arrivals;
    for (const auto& [from, moves] : mMoves) {
        for (const auto& [number, move] : moves) {
            arrivals.push_back(&move);
        }
    }
    std::ranges::sort(arrivals, {}, [](const Move* move) { return std::pair(move->mTo, move->mArrival); });

    CellReferences table;
    table.mPlaced.reserve(mPlaced.size() + arrivals.size());
    table.mStarts.reserve(mCells.size() + 1);
    Resolver resolver;
    auto part = mParts.begin();
    auto arrival = arrivals.begin();
    for (std::uint32_t cell = 0; cell < mCells.size(); ++cell) {
        const std::size_t begin = table.mPlaced.size();
        table.mStarts.push_back(begin);
        const auto left = mMoves.find(cell);
        for (; part != mParts.end() && part->mCell == cell; ++part) {
            const std::span<const PlacedReference> placed(&mPlaced[part->mBegin], part->mEnd - part->mBegin);
            if (left == mMoves.end()) {
                table.mPlaced.insert(table.mPlaced.end(), placed.begin(), placed.end());
            } else {
                std::ranges::remove_copy_if(placed, std::back_inserter(table.mPlaced), [&](const PlacedReference& one) {
                    return left->second.contains(one.mNumber);
                });
            }
        }
        for (; arrival != arrivals.end() && (*arrival)->mTo == cell; ++arrival) {
            const Move& move = **arrival;
            if (left != mMoves.end()) {
                const auto onward = left->second.find(move.mPlaced.mNumber);
                if (onward != left->second.end() && onward->second.mRecord > move.mRecord) {
                    continue;
                }
            }
            table.mPlaced.push_back(move.mPlaced);
        }
        resolver.resolve(table.mPlaced, begin);
    }
    table.mStarts.push_back(table.mPlaced.size());

    table.mExtras.resize(mExtras.size());
    while (!mExtras.empty()) {
        auto node = mExtras.extract(mExtras.begin());
        table.mExtras[node.mapped()] = std::move(node.key());
    }
    table.mCells = std::move(mCellIndices);
    table.mNamesOfCells = std::move(mCells);
    table.indexNames(table.mNamesOfCells);
    table.indexNumbers();
    return table;
}
} // namespace ESM
