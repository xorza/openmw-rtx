#pragma once

#include <list>

#include "livecellref.hpp"

namespace MWWorld {
class CellStore;

struct CellRefListBase {};

/// \brief Collection of references of one type
template <typename X>
struct CellRefList : public CellRefListBase {
    using LiveRef = LiveCellRef<X>;
    using List = std::list<LiveRef>;
    List mList;

    /// Search for the given reference in the given reclist from
    /// ESMStore. Insert the reference into the list if a match is
    /// found. If not, the reference is left out with a warning.
    /// Moved to cpp file, as the build will fail with an ugly three-way cyclic
    /// header dependence so we need to pass the instantiation of the method to
    /// the linker, when all methods are known.
    void load(const ESM::CellRef& ref, bool deleted, const MWWorld::ESMStore& esmStore);

    void load(const ESM4::Reference& ref, const MWWorld::ESMStore& esmStore, CellStore& cellStore);
    void load(const ESM4::ActorCharacter& ref, const MWWorld::ESMStore& esmStore, CellStore& cellStore);

    LiveRef& insert(const LiveRef& item) {
        mList.push_back(item);
        return mList.back();
    }
};
} // namespace MWWorld
