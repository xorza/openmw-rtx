#include "worldmodel.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/luamanager.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm/defs.hpp>
#include <components/esm3/cellid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/cellstate.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/loadregn.hpp>
#include <components/esm4/loadachr.hpp>
#include <components/esm4/loadrefr.hpp>
#include <components/esm4/loadwrld.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/settings/values.hpp>

#include "cellstore.hpp"
#include "esmstore.hpp"

namespace MWWorld {
namespace {
const ESM::RefId draftCellId = ESM::RefId::index(ESM::REC_CSTA, 0);

template <class T>
CellStore& emplaceCellStore(
    ESM::RefId id,
    const T& cell,
    ESMStore& store,
    std::unordered_map<ESM::RefId, CellStore>& cells,
    WorldModel& world
) {
    const auto [it, inserted] = cells.emplace(
        std::piecewise_construct, std::forward_as_tuple(id), std::forward_as_tuple(Cell(cell), store, world)
    );
    assert(inserted);
    return it->second;
}

CellStore* emplaceInteriorCellStore(
    std::string_view name,
    ESMStore& store,
    std::unordered_map<ESM::RefId, CellStore>& cells,
    WorldModel& world
) {
    if (const ESM::Cell* cell = store.get<ESM::Cell>().search(name)) {
        return &emplaceCellStore(cell->mId, *cell, store, cells, world);
    }
    if (const ESM4::Cell* cell = store.get<ESM4::Cell>().searchCellName(name); cell != nullptr && !cell->isExterior()) {
        return &emplaceCellStore(cell->mId, *cell, store, cells, world);
    }
    return nullptr;
}

const ESM::Cell* createEsmCell(ESM::ExteriorCellLocation location, ESMStore& store) {
    ESM::Cell record = {};
    record.mData.mFlags = ESM::Cell::HasWater;
    record.mData.mX = location.mX;
    record.mData.mY = location.mY;
    record.updateId();
    return store.insert(record);
}

const ESM4::Cell* createEsm4Cell(ESM::ExteriorCellLocation location, ESMStore& store) {
    ESM4::Cell record = {};
    record.mParent = location.mWorldspace;
    record.mX = location.mX;
    record.mY = location.mY;
    return store.insert(record);
}

std::tuple<Cell, bool> createExteriorCell(ESM::ExteriorCellLocation location, ESMStore& store) {
    if (ESM::isEsm4Ext(location.mWorldspace)) {
        if (store.get<ESM4::World>().search(location.mWorldspace) == nullptr) {
            throw std::runtime_error("Exterior ESM4 world is not found: " + location.mWorldspace.toDebugString());
        }
        const ESM4::Cell* cell = store.get<ESM4::Cell>().searchExterior(location);
        bool created = cell == nullptr;
        if (created) {
            cell = createEsm4Cell(location, store);
        }
        assert(cell != nullptr);
        return { MWWorld::Cell(*cell), created };
    }

    const ESM::Cell* cell = store.get<ESM::Cell>().search(location.mX, location.mY);
    bool created = cell == nullptr;
    if (created) {
        cell = createEsmCell(location, store);
    }
    assert(cell != nullptr);
    return { Cell(*cell), created };
}

std::optional<Cell> createCell(ESM::RefId id, const ESMStore& store) {
    if (const ESM4::Cell* cell = store.get<ESM4::Cell>().search(id)) {
        return Cell(*cell);
    }
    if (const ESM::Cell* cell = store.get<ESM::Cell>().search(id)) {
        return Cell(*cell);
    }
    return std::nullopt;
}

CellStore* getOrCreateExterior(
    const ESM::ExteriorCellLocation& location,
    std::map<ESM::ExteriorCellLocation, MWWorld::CellStore*>& exteriors,
    ESMStore& store,
    std::unordered_map<ESM::RefId, CellStore>& cells,
    WorldModel& world,
    bool triggerEvent
) {
    if (const auto it = exteriors.find(location); it != exteriors.end()) {
        assert(it->second != nullptr);
        return it->second;
    }
    auto [cell, created] = createExteriorCell(location, store);
    const ESM::RefId id = cell.getId();
    CellStore* const cellStore = &emplaceCellStore(id, cell, store, cells, world);
    exteriors.emplace(location, cellStore);
    if (created && triggerEvent) {
        MWBase::Environment::get().getLuaManager()->exteriorCreated(*cellStore);
    }
    return cellStore;
}

ESM::RefId getWorldSpace(const ESM4::Cell& cell) {
    if (cell.mCellFlags & ESM4::CELL_Interior) {
        return cell.mId;
    }
    return cell.mParent;
}
} // namespace
} // namespace MWWorld

MWWorld::CellStore& MWWorld::WorldModel::getOrInsertCellStore(const ESM::Cell& cell) {
    const auto it = mCells.find(cell.mId);
    if (it != mCells.end()) {
        return it->second;
    }
    return insertCellStore(cell);
}

MWWorld::CellStore& MWWorld::WorldModel::insertCellStore(const ESM::Cell& cell) {
    CellStore& cellStore = emplaceCellStore(cell.mId, cell, mStore, mCells, *this);
    if (cell.mData.mFlags & ESM::Cell::Interior) {
        mInteriors.emplace(cell.mName, &cellStore);
    } else {
        mExteriors.emplace(
            ESM::ExteriorCellLocation(cell.getGridX(), cell.getGridY(), ESM::Cell::sDefaultWorldspaceId), &cellStore
        );
    }
    return cellStore;
}

MWWorld::CellStore& MWWorld::WorldModel::insertCellStore(const ESM4::Cell& cell) {
    CellStore& cellStore = emplaceCellStore(cell.mId, cell, mStore, mCells, *this);
    if (cellStore.isExterior()) {
        mExteriors.emplace(cellStore.getCell()->getExteriorCellLocation(), &cellStore);
    } else {
        mInteriors.emplace(cellStore.getCell()->getNameId(), &cellStore);
    }
    return cellStore;
}

void MWWorld::WorldModel::clear() {
    mPtrRegistry.clear();
    mInteriors.clear();
    mExteriors.clear();
    mCells.clear();
    mLoadedCells.clear();
    mIdleTime = {};
    std::ranges::fill(mIdCache, std::make_pair(ESM::RefId(), static_cast<MWWorld::CellStore*>(nullptr)));
    mIdCacheIndex = 0;
}

MWWorld::Ptr MWWorld::WorldModel::getPtrAndCache(const ESM::RefId& name, CellStore& cellStore) {
    if (!cellStore.mayHold(name, mHolding)) {
        return Ptr();
    }
    Ptr ptr = cellStore.getPtr(name);

    if (!ptr.isEmpty() && ptr.isInCell()) {
        mIdCache[mIdCacheIndex].first = name;
        mIdCache[mIdCacheIndex].second = &cellStore;
        if (++mIdCacheIndex >= mIdCache.size()) {
            mIdCacheIndex = 0;
        }
    }

    return ptr;
}

void MWWorld::WorldModel::writeCell(ESM::ESMWriter& writer, CellStore& cell) const {
    ESM::CellState cellState;

    cell.saveState(cellState);

    writer.startRecord(ESM::REC_CSTA);

    writer.writeCellId(cellState.mId);
    cellState.save(writer);
    cell.writeFog(writer);
    cell.writeReferences(writer);
    writer.endRecord(ESM::REC_CSTA);
}

struct MWWorld::WorldModel::GetCellStoreCallback : public CellStore::GetCellStoreCallback {
public:
    explicit GetCellStoreCallback(WorldModel& worldModel)
        : mWorldModel(worldModel) {}

    WorldModel& mWorldModel;

    CellStore* getCellStore(const ESM::RefId& cellId) override {
        if (const auto* exteriorId = cellId.getIf<ESM::ESM3ExteriorCellRefId>()) {
            ESM::ExteriorCellLocation location(exteriorId->getX(), exteriorId->getY(), ESM::Cell::sDefaultWorldspaceId);
            return getOrCreateExterior(
                location, mWorldModel.mExteriors, mWorldModel.mStore, mWorldModel.mCells, mWorldModel, false
            );
        }
        return mWorldModel.findCell(cellId);
    }
};

MWWorld::WorldModel::WorldModel(MWWorld::ESMStore& store)
    : mStore(store)
    , mIdCache(static_cast<std::size_t>(Settings::cells().mPointersCacheSize), { ESM::RefId(), nullptr }) {
    mDraftCell.mId = draftCellId;
}

namespace MWWorld {
CellStore& WorldModel::getExterior(ESM::ExteriorCellLocation location) {
    CellStore* cellStore = getOrCreateExterior(location, mExteriors, mStore, mCells, *this, true);

    return *cellStore;
}

CellStore* WorldModel::findInterior(std::string_view name) {
    const auto it = mInteriors.find(name);
    CellStore* cellStore = nullptr;

    if (it == mInteriors.end()) {
        cellStore = emplaceInteriorCellStore(name, mStore, mCells, *this);
        if (cellStore == nullptr) {
            return cellStore;
        }
        mInteriors.emplace(name, cellStore);
    } else {
        assert(it->second != nullptr);
        cellStore = it->second;
    }

    return cellStore;
}

CellStore& WorldModel::getInterior(std::string_view name) {
    CellStore* const cellStore = findInterior(name);
    if (cellStore == nullptr) {
        throw std::runtime_error("Interior cell is not found: '" + std::string(name) + "'");
    }
    return *cellStore;
}

CellStore* WorldModel::findCell(ESM::RefId id) {
    auto it = mCells.find(id);
    if (it != mCells.end()) {
        return &it->second;
    }

    if (id == draftCellId) {
        return &emplaceCellStore(id, Cell(mDraftCell), mStore, mCells, *this);
    }

    if (const auto* exteriorId = id.getIf<ESM::ESM3ExteriorCellRefId>()) {
        return &getExterior(
            ESM::ExteriorCellLocation(exteriorId->getX(), exteriorId->getY(), ESM::Cell::sDefaultWorldspaceId)
        );
    }

    std::optional<Cell> cell = createCell(id, mStore);
    if (!cell.has_value()) {
        return nullptr;
    }

    CellStore& cellStore = emplaceCellStore(id, *cell, mStore, mCells, *this);

    if (cellStore.isExterior()) {
        mExteriors.emplace(
            ESM::ExteriorCellLocation(
                cellStore.getCell()->getGridX(), cellStore.getCell()->getGridY(), cellStore.getCell()->getWorldSpace()
            ),
            &cellStore
        );
    } else {
        mInteriors.emplace(cellStore.getCell()->getNameId(), &cellStore);
    }

    return &cellStore;
}

CellStore& WorldModel::getCell(ESM::RefId id) {
    CellStore* const result = findCell(id);
    if (result == nullptr) {
        throw std::runtime_error("Cell does not exist: " + id.toDebugString());
    }
    return *result;
}

CellStore& WorldModel::getDraftCell() {
    return getCell(draftCellId);
}

CellStore* WorldModel::findCell(std::string_view name) {
    if (CellStore* const cellStore = findInterior(name)) {
        return cellStore;
    }

    // try named exteriors
    const ESM::Cell* cell = nullptr;
    const Store<ESM::Cell>& cells = mStore.get<ESM::Cell>();
    const Store<ESM::GameSetting>& gmsts = mStore.get<ESM::GameSetting>();
    const Store<ESM::Region>& regions = mStore.get<ESM::Region>();
    static const std::string& defaultName = gmsts.find("sDefaultCellname")->mValue.getString();

    for (auto it = cells.extBegin(); it != cells.extEnd(); ++it) {
        std::string_view resolvedName = defaultName;
        if (!it->mName.empty()) {
            resolvedName = it->mName;
        } else if (!it->mRegion.empty()) {
            const ESM::Region* region = regions.search(it->mRegion);
            if (region != nullptr) {
                resolvedName = !region->mName.empty() ? region->mName : region->mId.getRefIdString();
            }
        }

        if (Common::ciEqual(resolvedName, name)) {
            cell = &(*it);
            break;
        }
    }

    if (cell != nullptr) {
        return &getExterior(
            ESM::ExteriorCellLocation(cell->getGridX(), cell->getGridY(), ESM::Cell::sDefaultWorldspaceId)
        );
    }

    if (const ESM4::Cell* cell4 = mStore.get<ESM4::Cell>().searchCellName(name);
        cell4 != nullptr && cell4->isExterior()) {
        return &getExterior(cell4->getExteriorCellLocation());
    }

    return nullptr;
}

CellStore& WorldModel::getCell(std::string_view name) {
    CellStore* const result = findCell(name);
    if (result == nullptr) {
        throw std::runtime_error(std::string("Can't find cell with name ") + std::string(name));
    }
    return *result;
}

void WorldModel::registerPtr(const Ptr& ptr) {
    if (ptr.mRef == nullptr) {
        throw std::logic_error("Ptr with nullptr mRef is not allowed to be registered");
    }
    mPtrRegistry.insert(ptr);
    ptr.mRef->mWorldModel = this;
}

void WorldModel::deregisterLiveCellRef(LiveCellRefBase& ref) noexcept {
    // The content says where it put a thing, and the registry where the rest went.
    if (mLettingGo == nullptr || ref.isDeleted()
        || std::ranges::binary_search(mPlacedNumbers, ref.mRef.getRefNum(), std::less<>{})) {
        mPtrRegistry.remove(ref);
    } else {
        mPtrRegistry.keep(ref, *mLettingGo);
    }
    ref.mWorldModel = nullptr;
}

Ptr WorldModel::getPtr(const ESM::RefNum refNum) {
    const Ptr registered = mPtrRegistry.find(refNum);
    if (!registered.isEmpty()) {
        if (registered.mCell != nullptr) {
            registered.mCell->noteUse();
        }
        return registered;
    }
    CellStore* const cell = registered.mCell != nullptr ? registered.mCell : findPlacing(refNum);
    if (cell == nullptr) {
        return Ptr();
    }
    cell->load();
    if (const Ptr changed = mPtrRegistry.getOrEmpty(refNum); !changed.isEmpty()) {
        return changed;
    }
    const Ptr unchanged = cell->searchNumber(refNum);
    if (!unchanged.isEmpty()) {
        registerPtr(unchanged);
    }
    return unchanged;
}

namespace {
/// The cell the content puts a reference of this number in, or null.
const ESM::RefId* findCellOf(const ESM::RefNum refNum, const ESMStore& store) {
    if (const ESM::RefId* const cell = store.getReferences().cellOf(refNum)) {
        return cell;
    }
    if (const ESM4::Reference* const object = store.get<ESM4::Reference>().searchStatic(refNum)) {
        return &object->mParent;
    }
    if (const ESM4::ActorCharacter* const person = store.get<ESM4::ActorCharacter>().searchStatic(refNum)) {
        return &person->mParent;
    }
    const ESM4::ActorCharacter* const creature = store.get<ESM4::ActorCreature>().searchStatic(refNum);
    return creature == nullptr ? nullptr : &creature->mParent;
}
} // namespace

CellStore* WorldModel::findPlacing(const ESM::RefNum refNum) {
    const ESM::RefId* const placedIn = findCellOf(refNum, mStore);
    if (placedIn == nullptr) {
        return nullptr;
    }
    const auto cell = mCells.find(*placedIn);
    return cell != mCells.end() && cell->second.hasBeenLoaded() ? &cell->second : nullptr;
}

void WorldModel::letSpareCellGo() {
    letGo(mLoadedCells.takeSpare());
}

void WorldModel::letGo(const std::span<CellStore* const> cells) {
    const auto listPlaced = [&](const CellStore& cell) {
        mPlacedNumbers.clear();
        for (const ESM::PlacedReference& placed : mStore.getReferences().of(cell.getCell()->getId())) {
            mPlacedNumbers.push_back(placed.mNumber);
        }
        const auto addAll = [&](const auto& placedThere) {
            for (const auto* const placed : placedThere) {
                mPlacedNumbers.push_back(placed->mId);
            }
        };
        addAll(mStore.get<ESM4::Reference>().getByCell(cell.getCell()->getId()));
        addAll(mStore.get<ESM4::ActorCharacter>().getByCell(cell.getCell()->getId()));
        addAll(mStore.get<ESM4::ActorCreature>().getByCell(cell.getCell()->getId()));
        std::ranges::sort(mPlacedNumbers, std::less<>{});
    };
    for (CellStore* const cell : cells) {
        listPlaced(*cell);
        cell->keepReferences(mPlacedNumbers);
    }
    for (CellStore* const cell : cells) {
        listPlaced(*cell);
        mLettingGo = cell;
        cell->dropReferences();
        mLettingGo = nullptr;
    }
    if (!cells.empty()) {
        mPtrRegistry.noteGone();
    }
}

void WorldModel::rest(const double hours) {
    mIdleTime.mRestedHours += hours;
    // By index, as one that loads meanwhile joins the list, caught up already.
    for (const std::size_t at : std::views::iota(std::size_t{ 0 }, mLoadedCells.list().size())) {
        mLoadedCells.list()[at]->rest(hours);
    }
}

void WorldModel::recharge(const float seconds) {
    mIdleTime.mRechargedSeconds += seconds;
    for (const std::size_t at : std::views::iota(std::size_t{ 0 }, mLoadedCells.list().size())) {
        mLoadedCells.list()[at]->recharge(seconds);
    }
}

void WorldModel::loadChangedCells() {
    for (auto& [id, cell] : mCells) {
        if (cell.hasKeptChanges()) {
            cell.load();
        }
    }
}

void WorldModel::readReferences(ESM::ESMReader& reader, CellStore& cell) {
    GetCellStoreCallback callback(*this);
    static_cast<void>(cell.readReferences(reader, &callback));
}
} // namespace MWWorld

void MWWorld::WorldModel::listHolding(const ESM::RefId& name) {
    const std::span<const ESM::RefId> holding = mStore.getReferences().cellsHolding(name);
    mHolding.assign(holding.begin(), holding.end());
    std::ranges::sort(mHolding, std::less<>{});
}

MWWorld::Ptr MWWorld::WorldModel::getPtrByRefId(const ESM::RefId& name) {
    listHolding(name);
    for (const auto& [cachedId, cellStore] : mIdCache) {
        if (cachedId != name || cellStore == nullptr) {
            continue;
        }
        Ptr ptr = cellStore->mayHold(name, mHolding) ? cellStore->getPtr(name) : Ptr();
        if (!ptr.isEmpty()) {
            return ptr;
        }
    }

    // Then check cells that are already listed
    // Search in reverse, this is a workaround for an ambiguous chargen_plank reference in the vanilla game.
    // there is one at -22,16 and one at -2,-9, the latter should be used.
    for (auto& exterior : std::views::reverse(mExteriors)) {
        Ptr ptr = getPtrAndCache(name, *exterior.second);
        if (!ptr.isEmpty()) {
            return ptr;
        }
    }

    for (auto& interior : mInteriors) {
        Ptr ptr = getPtrAndCache(name, *interior.second);
        if (!ptr.isEmpty()) {
            return ptr;
        }
    }

    // Now try the other cells
    for (const ESM::RefId& id : mStore.getReferences().cellsHolding(name)) {
        const ESM::Cell* const cell = mStore.get<ESM::Cell>().search(id);
        if (cell == nullptr || mCells.contains(id)) {
            continue;
        }

        Ptr ptr = getPtrAndCache(name, insertCellStore(*cell));

        if (!ptr.isEmpty()) {
            return ptr;
        }
    }

    // giving up
    return Ptr();
}

void MWWorld::WorldModel::getExteriorPtrs(const ESM::RefId& name, std::vector<MWWorld::Ptr>& out) {
    const MWWorld::Store<ESM::Cell>& cells = mStore.get<ESM::Cell>();
    listHolding(name);
    for (MWWorld::Store<ESM::Cell>::iterator iter = cells.extBegin(); iter != cells.extEnd(); ++iter) {
        if (!mCells.contains(iter->mId) && !std::ranges::binary_search(mHolding, iter->mId, std::less<>{})) {
            continue;
        }
        CellStore& cellStore = getOrInsertCellStore(*iter);

        Ptr ptr = getPtrAndCache(name, cellStore);

        if (!ptr.isEmpty()) {
            out.push_back(ptr);
        }
    }
}

std::vector<MWWorld::Ptr> MWWorld::WorldModel::getAll(ESM::RefId id, ESM::RefId worldSpace, bool searchUnloaded) {
    std::vector<Ptr> result;
    listHolding(id);
    const auto addFromStore = [&](MWWorld::CellStore& cellStore) {
        if (!worldSpace.empty() && cellStore.getCell()->getWorldSpace() != worldSpace) {
            return;
        }
        if (!cellStore.mayHold(id, mHolding)) {
            return;
        }
        cellStore.forEach([&](const Ptr& ptr) {
            if (ptr.getCellRef().getRefId() == id) {
                result.push_back(ptr);
            }
            return true;
        });
    };
    for (auto& [cellId, cellStore] : mCells) {
        addFromStore(cellStore);
    }

    if (!searchUnloaded) {
        return result;
    }

    const MWWorld::Store<ESM::Cell>& cells = mStore.get<ESM::Cell>();
    if (worldSpace.empty() || worldSpace == ESM::Cell::sDefaultWorldspaceId) {
        for (auto iter = cells.extBegin(); iter != cells.extEnd(); ++iter) {
            if (mCells.contains(iter->mId)) {
                continue;
            }
            addFromStore(insertCellStore(*iter));
        }
    }
    if (worldSpace.empty()) {
        for (auto iter = cells.intBegin(); iter != cells.intEnd(); ++iter) {
            if (mCells.contains(iter->mId)) {
                continue;
            }
            addFromStore(insertCellStore(*iter));
        }
    } else if (worldSpace.is<ESM::StringRefId>() && !mCells.contains(worldSpace)) {
        if (const ESM::Cell* cell = cells.search(worldSpace); cell != nullptr) {
            addFromStore(insertCellStore(*cell));
        }
    }
    if (worldSpace.empty() || worldSpace.is<ESM::FormId>()) {
        for (const ESM4::Cell& cell : mStore.get<ESM4::Cell>()) {
            if (mCells.contains(cell.mId)) {
                continue;
            }
            if (worldSpace.empty() || getWorldSpace(cell) == worldSpace) {
                addFromStore(insertCellStore(cell));
            }
        }
    }
    return result;
}

std::size_t MWWorld::WorldModel::countSavedGameRecords() const {
    return static_cast<std::size_t>(std::count_if(mCells.begin(), mCells.end(), [](const auto& v) {
        return v.second.hasState();
    }));
}

void MWWorld::WorldModel::write(ESM::ESMWriter& writer, Loading::Listener& progress) {
    for (auto& [id, cellStore] : mCells) {
        if (cellStore.hasState()) {
            const bool isCatchingUp = cellStore.isIdleTimePassed();
            if (isCatchingUp) {
                cellStore.load();
            }
            writeCell(writer, cellStore);
            // Nobody asked for it but the save.
            if (isCatchingUp) {
                letGo(mLoadedCells.take(cellStore));
            }
            progress.increaseProgress();
        }
    }
}

std::vector<MWWorld::CellStore::SavedChange> MWWorld::WorldModel::readCellState(ESM::ESMReader& reader) {
    ESM::CellState state;
    state.mId = reader.getCellId();

    GetCellStoreCallback callback(*this);

    CellStore* const cellStore = callback.getCellStore(state.mId);

    if (cellStore == nullptr) {
        Log(Debug::Warning) << "Dropping state for cell " << state.mId << " (cell no longer exists)";
        reader.skipRecord();
        return {};
    }

    state.load(reader);
    cellStore->loadState(state);

    if (state.mHasFogOfWar) {
        cellStore->readFog(reader);
    }

    // Half the cells of a long game's save were only walked through.
    if (!reader.hasMoreSubs()) {
        return {};
    }

    cellStore->load();
    return cellStore->readReferences(reader, &callback);
}
