#pragma once

#include <unordered_map>

#include <components/esm3/cellref.hpp>

#include "ptr.hpp"

namespace MWWorld {
/// The objects with a number, each where it is: a loaded one's `Ptr`, and for one whose cell was let go a `Ptr` of no
/// object that names the cell.
class PtrRegistry {
public:
    std::size_t getRevision() const { return mRevision; }

    ESM::RefNum getLastGenerated() const { return mLastGenerated; }

    auto begin() const { return mIndex.cbegin(); }

    auto end() const { return mIndex.cend(); }

    Ptr find(ESM::RefNum refNum) const {
        const auto it = mIndex.find(refNum);
        if (it != mIndex.end()) {
            return it->second;
        }
        return Ptr();
    }

    Ptr getOrEmpty(ESM::RefNum refNum) const {
        const Ptr found = find(refNum);
        return found.isEmpty() ? Ptr() : found;
    }

    void setLastGenerated(ESM::RefNum v) { mLastGenerated = v; }

    void clear() {
        mIndex.clear();
        mLastGenerated = ESM::RefNum{};
        ++mRevision;
    }

    void insert(const Ptr& ptr) {
        Ptr& registered = mIndex[ptr.getCellRef().getOrAssignRefNum(mLastGenerated)];
        // What was picked up keeps its number, and leaves one of none where it lay: the cell that loads again brings
        // that one back, and the number stays the thing's.
        const bool isAnothers = registered.mRef != nullptr
            ? registered.mRef != ptr.mRef && !registered.mRef->isDeleted()
            : registered.mCell != nullptr && registered.mCell != ptr.mCell;
        if (isAnothers && ptr.mRef->isDeleted()) {
            return;
        }
        registered = ptr;
        ++mRevision;
    }

    /// What was found before may be gone, whether it was registered or not.
    void noteGone() noexcept { ++mRevision; }

    /// The object goes, and can be had again from `cell`.
    void keep(const LiveCellRefBase& ref, CellStore& cell) noexcept {
        const auto it = mIndex.find(ref.mRef.getRefNum());
        if (it != mIndex.end() && it->second.mRef == &ref) {
            it->second = Ptr(nullptr, &cell);
            ++mRevision;
        }
    }

    void remove(const LiveCellRefBase& ref) noexcept {
        ESM::RefNum refNum = ref.mRef.getRefNum();
        if (!refNum.isSet()) {
            return;
        }
        auto it = mIndex.find(refNum);
        if (it != mIndex.end() && it->second.mRef == &ref) {
            mIndex.erase(it);
            ++mRevision;
        }
    }

    // For fixing old saves
    void assign(ESM::CellRef& ref) {
        if (!ref.mRefNum.isSet()) {
            CellRef temp(ref);
            temp.getOrAssignRefNum(mLastGenerated);
            ref.mRefNum = temp.getRefNum();
        }
    }

private:
    std::size_t mRevision = 0;
    std::unordered_map<ESM::RefNum, Ptr> mIndex;
    ESM::RefNum mLastGenerated;
};

class PtrRegistryView {
public:
    explicit PtrRegistryView(const PtrRegistry& ref)
        : mPtr(&ref) {}

    auto begin() const { return mPtr->begin(); }

    auto end() const { return mPtr->end(); }

private:
    const PtrRegistry* mPtr;
};
} // namespace MWWorld
