#pragma once

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <components/common/containers/algorithm.hpp>
#include <components/esm/exteriorcelllocation.hpp>

#include "cellstore.hpp"
#include "idletime.hpp"
#include "loadedcells.hpp"
#include "ptr.hpp"
#include "ptrregistry.hpp"

namespace ESM {
class ESMReader;
class ESMWriter;
struct Cell;
} // namespace ESM

namespace ESM4 {
struct Cell;
}

namespace Loading {
class Listener;
}

namespace MWWorld {
class ESMStore;

/// \brief Cell container
class WorldModel {
public:
    explicit WorldModel(ESMStore& store);

    WorldModel(const WorldModel&) = delete;
    WorldModel& operator=(const WorldModel&) = delete;
    ~WorldModel() = default;

    void clear();

    CellStore& getExterior(ESM::ExteriorCellLocation location);

    CellStore* findCell(ESM::RefId id);

    CellStore& getCell(ESM::RefId id);

    // Returns a special cell that is never active. Can be used for creating objects
    // without adding them to the scene.
    CellStore& getDraftCell();

    CellStore* findInterior(std::string_view name);

    CellStore& getInterior(std::string_view name);

    CellStore* findCell(std::string_view name);

    CellStore& getCell(std::string_view name);

    Ptr getPtrByRefId(const ESM::RefId& name);

    /// The object of this number, its cell loaded where it was let go. Empty where no cell the game has been in has it.
    Ptr getPtr(ESM::RefNum refNum);

    /// The same where its cell is loaded now, and empty where it is not.
    Ptr getLoadedPtr(ESM::RefNum refNum) const { return mPtrRegistry.getOrEmpty(refNum); }

    PtrRegistryView getPtrRegistryView() const { return PtrRegistryView(mPtrRegistry); }

    ESM::RefNum getLastGeneratedRefNum() const { return mPtrRegistry.getLastGenerated(); }

    void setLastGeneratedRefNum(ESM::RefNum v) { mPtrRegistry.setLastGenerated(v); }

    std::size_t getPtrRegistryRevision() const { return mPtrRegistry.getRevision(); }

    void registerPtr(const Ptr& ptr);

    void deregisterLiveCellRef(LiveCellRefBase& ref) noexcept;

    void assignSaveFileRefNum(ESM::CellRef& ref) { mPtrRegistry.assign(ref); }

    std::span<CellStore* const> getLoadedCells() const { return mLoadedCells.list(); }

    std::size_t getCellCount() const { return mCells.size(); }

    /// Lets go of the references of one cell nobody holds, where many are loaded. No `Ptr` into a cell nobody holds
    /// outlives this call, so it is made between two frames.
    void letSpareCellGo();

    /// Everyone rests, and every item charges, wherever they are. A cell let go catches up as it loads.
    void rest(double hours);
    void recharge(float seconds);

    const IdleTime& getIdleTime() const { return mIdleTime; }

    /// Loads every cell play changed, for what has to reach all of it at once.
    void loadChangedCells();

    /// Changes the references of a cell to what a record of it says.
    void readReferences(ESM::ESMReader& reader, CellStore& cell);

    /// Get all Ptrs referencing \a name in exterior cells
    /// @note Due to the current implementation of getPtr this only supports one Ptr per cell.
    /// @note name must be lower case
    void getExteriorPtrs(const ESM::RefId& name, std::vector<MWWorld::Ptr>& out);

    std::vector<MWWorld::Ptr> getAll(ESM::RefId id, ESM::RefId worldSpace = {}, bool searchUnloaded = false);

    std::size_t countSavedGameRecords() const;

    void write(ESM::ESMWriter& writer, Loading::Listener& progress);

    /// Reads a cell's record of a saved game, and answers what the world has yet to hear of: the references that stand
    /// elsewhere or are disabled. A cell with no reference saved is built when something asks for it.
    std::vector<CellStore::SavedChange> readCellState(ESM::ESMReader& reader);

private:
    struct GetCellStoreCallback;

    friend class CellStore;

    PtrRegistry mPtrRegistry; // defined before mCells because during destruction it should be the last
    LoadedCells mLoadedCells;
    IdleTime mIdleTime;

    CellStore* mLettingGo = nullptr;
    std::vector<ESM::RefNum> mPlacedNumbers; // what the content puts in the cell let go, sorted
    std::vector<ESM::RefId> mHolding; // the cells the content puts one of the name looked for in, sorted

    MWWorld::ESMStore& mStore;
    std::unordered_map<ESM::RefId, CellStore> mCells;
    std::map<std::string, CellStore*, CiComp> mInteriors;
    std::map<ESM::ExteriorCellLocation, CellStore*> mExteriors;
    ESM::Cell mDraftCell;
    std::vector<std::pair<ESM::RefId, CellStore*>> mIdCache;
    std::size_t mIdCacheIndex = 0;

    CellStore& getOrInsertCellStore(const ESM::Cell& cell);

    CellStore& insertCellStore(const ESM::Cell& cell);
    CellStore& insertCellStore(const ESM4::Cell& cell);

    void letGo(std::span<CellStore* const> cells);

    /// The cell the content puts a reference of this number in, of those the game has been in.
    CellStore* findPlacing(ESM::RefNum refNum);

    void listHolding(const ESM::RefId& name);

    Ptr getPtrAndCache(const ESM::RefId& name, CellStore& cellStore);

    void writeCell(ESM::ESMWriter& writer, CellStore& cell) const;
};
} // namespace MWWorld
