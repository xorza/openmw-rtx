#include "cellstore.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/mechanicsmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/creaturestats.hpp>
#include <apps/openmw/mwmechanics/recharge.hpp>
#include <apps/openmw/mwmechanics/spellutil.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm3/actoridconverter.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/cellstate.hpp>
#include <components/esm3/containerstate.hpp>
#include <components/esm3/creaturelevliststate.hpp>
#include <components/esm3/creaturestate.hpp>
#include <components/esm3/doorstate.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/fogstate.hpp>
#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadalch.hpp>
#include <components/esm3/loadappa.hpp>
#include <components/esm3/loadarmo.hpp>
#include <components/esm3/loadbody.hpp>
#include <components/esm3/loadbook.hpp>
#include <components/esm3/loadclot.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadench.hpp>
#include <components/esm3/loadingr.hpp>
#include <components/esm3/loadlevlist.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadlock.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadprob.hpp>
#include <components/esm3/loadrepa.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/loadweap.hpp>
#include <components/esm3/npcstate.hpp>
#include <components/esm3/objectstate.hpp>
#include <components/esm4/loadachr.hpp>
#include <components/esm4/loadacti.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadalch.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadammo.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadarmo.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadbook.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadcell.hpp>
#include <components/esm4/loadclot.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadcont.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadcrea.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loaddoor.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadflor.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadfurn.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadimod.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadingr.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadligh.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadmisc.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadmstt.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadnpc.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadrefr.hpp>
#include <components/esm4/loadscol.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadsoun.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadstat.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadterm.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadtree.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate
#include <components/esm4/loadweap.hpp> // IWYU pragma: keep: the record whole, which the stores' templates instantiate

#include "class.hpp"
#include "containerstore.hpp"
#include "esmstore.hpp"
#include "magiceffects.hpp"
#include "ptr.hpp"
#include "tuplehelpers.hpp"
#include "worldmodel.hpp"

namespace {
template <typename Record>
struct RecordToState {
    using StateType = ESM::ObjectState;
};

template <>
struct RecordToState<ESM::NPC> {
    using StateType = ESM::NpcState;
};

template <>
struct RecordToState<ESM::Creature> {
    using StateType = ESM::CreatureState;
};

template <>
struct RecordToState<ESM::Door> {
    using StateType = ESM::DoorState;
};

template <>
struct RecordToState<ESM::Container> {
    using StateType = ESM::ContainerState;
};

template <>
struct RecordToState<ESM::CreatureLevList> {
    using StateType = ESM::CreatureLevListState;
};

template <typename T>
MWWorld::Ptr searchInContainerList(MWWorld::CellRefList<T>& containerList, const ESM::RefId& id) {
    for (auto iter(containerList.mList.begin()); iter != containerList.mList.end(); ++iter) {
        MWWorld::Ptr container(&*iter, nullptr);

        if (container.getRefData().getCustomData() == nullptr) {
            continue;
        }

        MWWorld::Ptr ptr = container.getClass().getContainerStore(container).search(id);

        if (!ptr.isEmpty()) {
            return ptr;
        }
    }

    return MWWorld::Ptr();
}

/// Whether a reference is other than the content alone would make it.
bool isPlaysOwn(const MWWorld::LiveCellRefBase& reference) {
    if (!reference.mRef.hasContentFile()) {
        return reference.mRef.getCount() != 0;
    }
    return reference.mData.hasChanged() || reference.mRef.hasChanged();
}

template <typename T>
void writeReferenceCollection(ESM::ESMWriter& writer, const MWWorld::CellRefList<T>& collection) {
    // references
    for (const MWWorld::LiveCellRef<T>& liveCellRef : collection.mList) {
        if (ESM::isESM4Rec(T::sRecordId)) {
            // TODO: Implement loading/saving of REFR4 and ACHR4 with ESM3 reader/writer.
            continue;
        }
        if (!isPlaysOwn(liveCellRef)) {
            continue;
        }
        using StateType = typename RecordToState<T>::StateType;
        StateType state;
        liveCellRef.save(state);

        // recordId currently unused
        writer.writeHNT("OBJE", collection.mList.front().mBase->sRecordId);

        state.save(writer);
    }
}

template <class RecordType, class T>
void fixRestockingImpl(const T* base, RecordType& state) {
    // Workaround for old saves not containing negative quantities
    for (const auto& baseItem : base->mInventory.mList) {
        if (baseItem.mCount < 0) {
            for (auto& item : state.mInventory.mItems) {
                if (item.mRef.mCount > 0 && baseItem.mItem == item.mRef.mRefID) {
                    item.mRef.mCount = -item.mRef.mCount;
                }
            }
        }
    }
}

template <class RecordType, class T>
void fixRestocking(const T* base, RecordType& state) {}

template <>
void fixRestocking<>(const ESM::Creature* base, ESM::CreatureState& state) {
    fixRestockingImpl(base, state);
}

template <>
void fixRestocking<>(const ESM::NPC* base, ESM::NpcState& state) {
    fixRestockingImpl(base, state);
}

template <>
void fixRestocking<>(const ESM::Container* base, ESM::ContainerState& state) {
    fixRestockingImpl(base, state);
}

/// The references a cell holds that came from a content file, by number: a save names each it changed by its number,
/// and the lists hold them in the order they were placed.
class ReferencesByNumber {
public:
    void add(MWWorld::LiveCellRefBase& reference) {
        const ESM::RefNum number = reference.mRef.getRefNum();
        if (number.hasContentFile()) {
            mReferences.insert(std::ranges::upper_bound(mReferences, number, std::less<>{}, numberOf), &reference);
        }
    }

    template <typename Lists>
    void addAll(Lists& lists) {
        MWWorld::tupleForEach(lists, [&](auto& list) {
            for (auto& reference : list.mList) {
                if (reference.mRef.getRefNum().hasContentFile()) {
                    mReferences.push_back(&reference);
                }
            }
        });
        std::ranges::stable_sort(mReferences, std::less<>{}, numberOf);
    }

    /// The first of a number, a name and a type, or null. A number may stand twice, where the save and the content no
    /// longer agree on the name.
    template <typename T>
    MWWorld::LiveCellRef<T>* find(const ESM::RefNum number, const ESM::RefId& name) const {
        for (MWWorld::LiveCellRefBase* const reference :
            std::ranges::equal_range(mReferences, number, std::less<>{}, numberOf)) {
            if (reference->getType() == T::sRecordId && reference->mRef.getRefId() == name) {
                return static_cast<MWWorld::LiveCellRef<T>*>(reference);
            }
        }
        return nullptr;
    }

private:
    static ESM::RefNum numberOf(const MWWorld::LiveCellRefBase* const reference) { return reference->mRef.getRefNum(); }

    std::vector<MWWorld::LiveCellRefBase*> mReferences;
};

template <typename T>
void readReferenceCollection(
    ESM::ESMReader& reader,
    MWWorld::CellRefList<T>& collection,
    const ESM::CellRef& cref,
    const MWWorld::ESMStore& esmStore,
    MWWorld::CellStore* cellstore,
    ReferencesByNumber& known,
    std::vector<MWWorld::CellStore::SavedChange>& changes
) {
    using StateType = typename RecordToState<T>::StateType;
    StateType state;
    state.mRef = cref;
    state.load(reader);

    // If the reference came from a content file, make sure this content file is loaded
    if (!reader.applyContentFileMapping(state.mRef.mRefNum)) {
        return; // content file has been removed -> skip
    }

    if (!MWWorld::LiveCellRef<T>::checkState(state)) {
        return; // not valid anymore with current content files -> skip
    }

    const T* record = esmStore.get<T>().search(state.mRef.mRefID);

    if (!record) {
        return;
    }

    if (state.mVersion <= ESM::MaxOldRestockingFormatVersion) {
        fixRestocking(record, state);
    }
    if (state.mVersion <= ESM::MaxClearModifiersFormatVersion) {
        if constexpr (std::is_same_v<T, ESM::Creature>) {
            MWWorld::convertMagicEffects(state.mCreatureStats, state.mInventory);
        } else if constexpr (std::is_same_v<T, ESM::NPC>) {
            MWWorld::convertMagicEffects(state.mCreatureStats, state.mInventory, &state.mNpcStats);
        }
    } else if (state.mVersion <= ESM::MaxOldCreatureStatsFormatVersion) {
        if constexpr (std::is_same_v<T, ESM::Creature> || std::is_same_v<T, ESM::NPC>) {
            MWWorld::convertStats(state.mCreatureStats);
            MWWorld::convertEnchantmentSlots(state.mCreatureStats, state.mInventory);
        }
    } else if (state.mVersion <= ESM::MaxActiveSpellSlotIndexFormatVersion) {
        if constexpr (std::is_same_v<T, ESM::Creature> || std::is_same_v<T, ESM::NPC>) {
            MWWorld::convertEnchantmentSlots(state.mCreatureStats, state.mInventory);
        }
    }
    if constexpr (std::is_same_v<T, ESM::Creature> || std::is_same_v<T, ESM::NPC>) {
        if (reader.mActorIdConverter && state.mHasCustomState) {
            MWBase::Environment::get().getWorldModel()->assignSaveFileRefNum(state.mRef);
            reader.mActorIdConverter->mMappings.emplace(state.mCreatureStats.mActorId, state.mRef.mRefNum);
        }
    }

    if (state.mRef.mRefNum.hasContentFile()) {
        if (MWWorld::LiveCellRef<T>* const placed = known.find<T>(state.mRef.mRefNum, state.mRef.mRefID)) {
            // overwrite existing reference
            const float oldscale = placed->mRef.getScale();
            placed->load(state);
            const ESM::Position& oldpos = placed->mRef.getPosition();
            const ESM::Position& newpos = placed->mData.getPosition();
            const MWWorld::Ptr ptr(placed, cellstore);
            const bool isMoved = (oldscale != placed->mRef.getScale() || oldpos.asVec3() != newpos.asVec3()
                                     || oldpos.rot[0] != newpos.rot[0] || oldpos.rot[1] != newpos.rot[1]
                                     || oldpos.rot[2] != newpos.rot[2])
                && !ptr.getClass().isActor();
            if (isMoved || !placed->mData.isEnabled()) {
                changes.push_back({ .mPlaced = ptr, .mNow = ptr, .mIsMoved = isMoved });
            }
            MWBase::Environment::get().getWorldModel()->registerPtr(ptr);
            return;
        }

        // Note: we preserve RefNum when picking up or dropping an item. This includes non-carriable lights 'picked
        // up' through Lua. So if this RefNum is not found in this cell in content files, it doesn't mean that the
        // instance is invalid. But non-storable item are always stored in saves together with their original cell.
        // If a non-storable item references a content file, but is not found in this content file,
        // we should drop it. Likewise if this stack is empty.
        if (!MWWorld::ContainerStore::isStorableType<T>() || !state.mRef.mCount) {
            if (state.mRef.mCount) {
                Log(Debug::Warning) << "Warning: Dropping reference to " << state.mRef.mRefID
                                    << " (invalid content file link)";
            }
            return;
        }
    }

    // new reference
    MWWorld::LiveCellRef<T> ref(ESM::makeBlankCellRef(), record);
    ref.load(state);
    collection.mList.push_back(std::move(ref));

    MWWorld::LiveCellRefBase* base = &collection.mList.back();
    known.add(*base);
    MWBase::Environment::get().getWorldModel()->registerPtr(MWWorld::Ptr(base, cellstore));
}

// this function allows us to link a CellRefList<T> to the associated recNameInt, and apply a function
template <typename RecordType, typename Callable>
void recNameSwitcher(MWWorld::CellRefList<RecordType>& store, ESM::RecNameInts recnNameInt, Callable&& f) {
    if (RecordType::sRecordId == recnNameInt) {
        f(store);
    }
}

// helper function for forEachInternal
template <class Visitor, class List>
bool forEachImp(Visitor& visitor, List& list, MWWorld::CellStore& cellStore) {
    for (auto& v : list.mList) {
        if (!visitor(MWWorld::Ptr(&v, &cellStore))) {
            return false;
        }
    }
    return true;
}
} // namespace

namespace MWWorld {
namespace {
std::size_t hashId(const ESM::RefId& id) {
    return std::hash<ESM::RefId>{}(id);
}

/// Whether the content puts one of `id` in an ESM4 cell, of which no table says so.
bool isPlacedIn(const ESM::RefId& id, const ESM4::Cell& cell, const ESMStore& store) {
    const auto isOfId = [&](const auto* const reference) { return reference->mBaseObj == id; };
    return std::ranges::any_of(store.get<ESM4::Reference>().getByCell(cell.mId), isOfId)
        || std::ranges::any_of(store.get<ESM4::ActorCharacter>().getByCell(cell.mId), isOfId)
        || std::ranges::any_of(store.get<ESM4::ActorCreature>().getByCell(cell.mId), isOfId);
}

template <class T>
bool isEnabled(const T& ref, const ESMStore& store) {
    if (ref.mEsp.parent.isZeroOrUnset()) {
        return true;
    }

    // Disable objects that are linked to an initially disabled parent.
    // Actually when we will start working on Oblivion/Skyrim scripting we will need to:
    //  - use the current state of the parent instead of initial state of the parent
    //  - every time when the parent is enabled/disabled we should also enable/disable
    //        all objects that are linked to it.
    // But for now we assume that the parent remains in its initial state.
    if (const ESM4::Reference* parentRef = store.get<ESM4::Reference>().searchStatic(ref.mEsp.parent)) {
        const bool parentDisabled = parentRef->mFlags & ESM4::Rec_Disabled;
        const bool inversed = ref.mEsp.flags & ESM4::EnableParent::Flag_Inversed;
        if (parentDisabled != inversed) {
            return false;
        }

        return isEnabled(*parentRef, store);
    }

    return true;
}
} // namespace

struct CellStoreImp {
    CellStoreTuple mRefLists;

    template <typename T>
    static void assignStoreToIndex(std::vector<CellRefListBase*>& lists, CellRefList<T>& refList) {
        const std::size_t storeIndex = CellStore::getTypeIndex<T>();
        if (lists.size() <= storeIndex) {
            lists.resize(storeIndex + 1);
        }
        lists[storeIndex] = &refList;
    }

    // listing only objects owned by this cell. Internal use only, you probably want to use forEach() so that moved
    // objects are accounted for.
    template <class Visitor>
    static bool forEachInternal(Visitor& visitor, MWWorld::CellStore& cellStore) {
        bool returnValue = true;

        MWWorld::tupleForEach(cellStore.loaded().mCellStoreImp->mRefLists, [&](auto& store) {
            returnValue = returnValue && forEachImp(visitor, store, cellStore);
        });

        return returnValue;
    }
};

template <typename X>
void CellRefList<X>::load(const ESM::CellRef& ref, bool deleted, const MWWorld::ESMStore& esmStore) {
    const MWWorld::Store<X>& store = esmStore.get<X>();

    if (const X* ptr = store.search(ref.mRefID)) {
        mList.emplace_back(ref, ptr);
        if (deleted) {
            mList.back().mData.setDeletedByContentFile(true);
        }
    } else {
        Log(Debug::Warning) << "Warning: could not resolve cell reference " << ref.mRefID << " (dropping reference)";
    }
}

namespace {
constexpr bool isESM4ActorRec(std::uint32_t rec) {
    return rec == ESM::REC_NPC_4 || rec == ESM::REC_CREA4;
}

template <typename X, typename R>
void loadImpl(const R& ref, const MWWorld::ESMStore& esmStore, auto& list, MWWorld::CellStore& cellStore) {
    const MWWorld::Store<X>& store = esmStore.get<X>();
    const X* ptr = store.search(ref.mBaseObj);
    if (!ptr) {
        Log(Debug::Warning) << "Warning: could not resolve cell reference " << ref.mId << " (dropping reference)";
        return;
    }
    LiveCellRef<X> liveCellRef(ref, ptr);
    if (!isEnabled(ref, esmStore)) {
        liveCellRef.mData.disableByContentFile();
    }
    if constexpr (std::is_same_v<R, ESM4::Reference>) {
        if (ref.mIsImposter) { // TODO: ESM4 regions toggle FNV imposter refs on/off
            liveCellRef.mData.disableByContentFile();
        }
    }
    list.push_back(std::move(liveCellRef));
    // Register at load so refs disabled here (enable-parent ESM4 REFRs) stay resolvable by FormId —
    // scene insertion skips disabled objects. Idempotent; dereg is destruction-bound.
    if (!list.back().isDeleted()) {
        MWBase::Environment::get().getWorldModel()->registerPtr(MWWorld::Ptr(&list.back(), &cellStore));
    }
}
} // namespace

template <typename X>
void CellRefList<X>::load(const ESM4::Reference& ref, const MWWorld::ESMStore& esmStore, CellStore& cellStore) {
    if constexpr (ESM::isESM4Rec(X::sRecordId) && !isESM4ActorRec(X::sRecordId)) {
        loadImpl<X>(ref, esmStore, mList, cellStore);
    }
}

template <typename X>
void CellRefList<X>::load(const ESM4::ActorCharacter& ref, const MWWorld::ESMStore& esmStore, CellStore& cellStore) {
    if constexpr (isESM4ActorRec(X::sRecordId)) {
        loadImpl<X>(ref, esmStore, mList, cellStore);
    }
}

// Found by argument-dependent lookup, which an unnamed namespace would hide.
// NOLINTBEGIN(misc-use-anonymous-namespace)
template <typename X>
static bool operator==(const LiveCellRef<X>& ref, std::int32_t pRefnum) {
    return (ref.mRef.mRefnum == pRefnum);
}

// NOLINTEND(misc-use-anonymous-namespace)

Ptr CellStore::getCurrentPtr(LiveCellRefBase* ref) {
    const MovedRefTracker& moved = loaded().mMovedToAnotherCell;
    const auto found = moved.find(ref);
    if (found != moved.end()) {
        return Ptr(ref, found->second);
    }
    return Ptr(ref, this);
}

void CellStore::moveFrom(const Ptr& object, CellStore* from) {
    mHasState = true;
    if (mLoaded == nullptr) {
        // What is owned here is loaded with this cell, so the object is another's, which it is fetched from.
        if (std::ranges::find(mKept.mOrigins, from) == mKept.mOrigins.end()) {
            mKept.mOrigins.push_back(from);
        }
        const std::size_t name = hashId(object.getCellRef().getRefId());
        const auto place = std::ranges::lower_bound(mKept.mAddedIdHashes, name);
        if (place == mKept.mAddedIdHashes.end() || *place != name) {
            mKept.mAddedIdHashes.insert(place, name);
        }
        return;
    }

    auto found = mLoaded->mMovedToAnotherCell.find(object.getBase());
    if (found != mLoaded->mMovedToAnotherCell.end()) {
        // A cell we had previously moved an object to is returning it to us.
        assert(found->second == from);
        mLoaded->mMovedToAnotherCell.erase(found);
    } else {
        mLoaded->mMovedHere.insert(std::make_pair(object.getBase(), from));
    }
    requestMergedRefsUpdate();
}

MWWorld::Ptr CellStore::moveTo(const Ptr& object, CellStore* cellToMoveTo) {
    if (cellToMoveTo == this) {
        throw std::runtime_error("moveTo: object is already in this cell");
    }

    // What came from another cell is found by its number while this one is let go.
    load();

    MWBase::Environment::get().getWorldModel()->registerPtr(MWWorld::Ptr(object.getBase(), cellToMoveTo));

    auto found = mLoaded->mMovedHere.find(object.getBase());
    if (found != mLoaded->mMovedHere.end()) {
        // Special case - object didn't originate in this cell
        // Move it back to its original cell first
        CellStore* originalCell = found->second;
        assert(originalCell != this);
        originalCell->moveFrom(object, this);

        mLoaded->mMovedHere.erase(found);

        // Now that object is back to its rightful owner, we can move it
        if (cellToMoveTo != originalCell) {
            originalCell->moveTo(object, cellToMoveTo);
        }

        requestMergedRefsUpdate();
        return MWWorld::Ptr(object.getBase(), cellToMoveTo);
    }

    cellToMoveTo->moveFrom(object, this);
    mLoaded->mMovedToAnotherCell.insert(std::make_pair(object.getBase(), cellToMoveTo));

    requestMergedRefsUpdate();
    return MWWorld::Ptr(object.getBase(), cellToMoveTo);
}

namespace {
struct MergeVisitor {
    MergeVisitor(
        std::vector<LiveCellRefBase*>& mergeTo,
        const std::map<LiveCellRefBase*, MWWorld::CellStore*>& movedHere,
        const std::map<LiveCellRefBase*, MWWorld::CellStore*>& movedToAnotherCell
    )
        : mMergeTo(mergeTo)
        , mMovedHere(movedHere)
        , mMovedToAnotherCell(movedToAnotherCell) {}

    bool operator()(const MWWorld::Ptr& ptr) {
        if (mMovedToAnotherCell.contains(ptr.getBase())) {
            return true;
        }
        mMergeTo.push_back(ptr.getBase());
        return true;
    }

    void merge() {
        for (const auto& [base, _] : mMovedHere) {
            mMergeTo.push_back(base);
        }
    }

private:
    std::vector<LiveCellRefBase*>& mMergeTo;

    const std::map<LiveCellRefBase*, MWWorld::CellStore*>& mMovedHere;
    const std::map<LiveCellRefBase*, MWWorld::CellStore*>& mMovedToAnotherCell;
};
} // namespace

void CellStore::requestMergedRefsUpdate() {
    Loaded& references = loaded();
    references.mRechargingItemsUpToDate = false;
    references.mMergedRefsNeedsUpdate = true;
}

void CellStore::updateMergedRefs() {
    Loaded& references = loaded();
    references.mMergedRefs.clear();
    MergeVisitor visitor(references.mMergedRefs, references.mMovedHere, references.mMovedToAnotherCell);
    CellStoreImp::forEachInternal(visitor, *this);
    visitor.merge();

    references.mMergedIdHashes.clear();
    references.mMergedIdHashes.reserve(references.mMergedRefs.size());
    for (const LiveCellRefBase* ref : references.mMergedRefs) {
        if (isAccessible(ref->mData, ref->mRef)) {
            references.mMergedIdHashes.push_back(hashId(ref->mRef.getRefId()));
        }
    }
    std::ranges::sort(references.mMergedIdHashes);

    references.mMergedRefsNeedsUpdate = false;
}

bool CellStore::movedHere(const MWWorld::Ptr& ptr) const {
    return !ptr.isEmpty() && loaded().mMovedHere.contains(ptr.getBase());
}

CellStore::Loaded::Loaded()
    : mCellStoreImp(std::make_unique<CellStoreImp>()) {
    std::apply(
        [this](auto&... x) { (CellStoreImp::assignStoreToIndex(mCellRefLists, x), ...); }, mCellStoreImp->mRefLists
    );
}

CellStore::Loaded::~Loaded() = default;

CellStore::Kept::Kept() = default;
CellStore::Kept::Kept(Kept&& other) noexcept = default;
CellStore::Kept& CellStore::Kept::operator=(Kept&& other) noexcept = default;
CellStore::Kept::~Kept() = default;

CellStore::CellStore(MWWorld::Cell&& cell, const MWWorld::ESMStore& esmStore)
    : mStore(esmStore)
    , mCellVariant(std::move(cell))
    , mWaterLevel(mCellVariant.getWaterHeight())
    , mLastRespawn(0, 0) {}

CellStore::CellStore(MWWorld::Cell&& cell, const MWWorld::ESMStore& esmStore, WorldModel& world)
    : CellStore(std::move(cell), esmStore) {
    mWorld = &world;
}

CellStore::~CellStore() {
    assert(mHolds == 0);
}

const MWWorld::Cell* CellStore::getCell() const {
    return &mCellVariant;
}

CellStore::Loaded& CellStore::loaded() {
    if (mLoaded == nullptr) {
        loadAll();
    }
    noteUse();
    return *mLoaded;
}

void CellStore::noteUse() {
    if (mWorld != nullptr) {
        mLastUse = mWorld->mLoadedCells.stampUse();
    }
}

void CellStore::loadAll() {
    mLoaded = std::make_unique<Loaded>();
    mHasBeenLoaded = true;
    ESM::visit([&](auto&& cell) { loadRefs(cell); }, mCellVariant);
    if (mWorld == nullptr) {
        return;
    }
    mWorld->mLoadedCells.add(*this);

    // What follows asks for the references as play does, and only what passed meanwhile is a change.
    const bool hadState = mHasState;
    const Kept kept = std::exchange(mKept, {});
    if (kept.mWhole != nullptr) {
        putBack(*kept.mWhole);
    }
    kept.mChanged.readInto(*this, *mWorld);
    mHasState = hadState;
    if (kept.mIsIdleTimeDue) {
        const IdleTime& now = mWorld->getIdleTime();
        if (now.mRestedHours > kept.mLeftAt.mRestedHours) {
            rest(now.mRestedHours - kept.mLeftAt.mRestedHours);
        }
        recharge(static_cast<float>(now.mRechargedSeconds - kept.mLeftAt.mRechargedSeconds));
    }

    for (CellStore* const origin : kept.mOrigins) {
        origin->load();
        takeFrom(*origin);
    }
}

void CellStore::takeFrom(CellStore& origin) {
    for (const auto& [object, standsIn] : origin.loaded().mMovedToAnotherCell) {
        if (standsIn == this) {
            mLoaded->mMovedHere.emplace(object, &origin);
        }
    }
    requestMergedRefsUpdate();
}

void CellStore::keepReferences(const std::span<const ESM::RefNum> placed) {
    if (mLoaded->mMergedRefsNeedsUpdate) {
        updateMergedRefs();
    }
    for (const LiveCellRefBase* const reference : mLoaded->mMergedRefs) {
        if (isAccessible(reference->mData, reference->mRef)
            && !std::ranges::binary_search(placed, reference->mRef.getRefNum(), std::less<>{})) {
            mKept.mAddedIdHashes.push_back(hashId(reference->mRef.getRefId()));
        }
    }
    std::ranges::sort(mKept.mAddedIdHashes);

    for (const auto& [object, origin] : mLoaded->mMovedHere) {
        if (std::ranges::find(mKept.mOrigins, origin) == mKept.mOrigins.end()) {
            mKept.mOrigins.push_back(origin);
        }
    }

    mKept.mIsIdleTimeDue = isIdleTimeDue();
    mKept.mLeftAt = mWorld->getIdleTime();
    mKept.mChanged = KeptReferences(*this);
}

void CellStore::dropReferences() {
    auto whole = std::make_unique<CellStoreImp>();
    bool isAnyWhole = false;
    MWWorld::tupleForEach(mLoaded->mCellStoreImp->mRefLists, [&]<typename X>(CellRefList<X>& list) {
        if constexpr (ESM::isESM4Rec(X::sRecordId)) {
            auto& kept = std::get<CellRefList<X>>(whole->mRefLists).mList;
            for (auto at = list.mList.begin(); at != list.mList.end();) {
                const auto reference = at++;
                if (isPlaysOwn(*reference)) {
                    mWorld->deregisterLiveCellRef(*reference);
                    kept.splice(kept.end(), list.mList, reference);
                    isAnyWhole = true;
                }
            }
        }
    });
    if (isAnyWhole) {
        mKept.mWhole = std::move(whole);
    }
    mLoaded = nullptr;
}

void CellStore::putBack(CellStoreImp& whole) {
    MWWorld::tupleForEach(whole.mRefLists, [&]<typename X>(CellRefList<X>& kept) {
        // The one the content made gives its place up, and what it made none of comes last.
        auto& list = std::get<CellRefList<X>>(mLoaded->mCellStoreImp->mRefLists).mList;
        while (!kept.mList.empty()) {
            LiveCellRef<X>& reference = kept.mList.front();
            const ESM::RefNum number = reference.mRef.getRefNum();
            const auto made = number.hasContentFile()
                ? std::ranges::find(list, number, [](const LiveCellRef<X>& one) { return one.mRef.getRefNum(); })
                : list.end();
            list.splice(made, kept.mList, kept.mList.begin());
            if (made != list.end()) {
                list.erase(made);
            }
            mWorld->registerPtr(Ptr(&reference, this));
        }
    });
}

bool CellStore::hasState() const {
    return mHasState;
}

bool CellStore::mayHold(const ESM::RefId& id, const std::span<const ESM::RefId> holding) const {
    if (mLoaded != nullptr) {
        return holds(id);
    }
    if (std::ranges::binary_search(mKept.mAddedIdHashes, hashId(id))) {
        return true;
    }
    if (mCellVariant.isEsm4()) {
        return isPlacedIn(id, mCellVariant.getEsm4(), mStore);
    }
    return std::ranges::binary_search(holding, mCellVariant.getId(), std::less<>{});
}

bool CellStore::holds(const ESM::RefId& id) const {
    const Loaded& references = loaded();
    if (references.mMergedRefsNeedsUpdate) {
        const_cast<CellStore&>(*this).updateMergedRefs();
    }
    return std::ranges::binary_search(references.mMergedIdHashes, hashId(id));
}

namespace {
template <typename PtrType>
struct SearchVisitor {
    PtrType mFound;
    const ESM::RefId& mIdToFind;

    explicit SearchVisitor(const ESM::RefId& id)
        : mIdToFind(id) {}

    bool operator()(const PtrType& ptr) {
        if (ptr.getCellRef().getRefId() == mIdToFind) {
            mFound = ptr;
            return false;
        }
        return true;
    }
};
} // namespace

Ptr CellStore::search(const ESM::RefId& id) {
    // A store that cannot hold `id` is not walked: what a lookup over every loaded store spent its time in.
    if (!holds(id)) {
        return Ptr();
    }

    SearchVisitor<MWWorld::Ptr> searchVisitor(id);
    forEach(searchVisitor);
    return searchVisitor.mFound;
}

ConstPtr CellStore::searchConst(const ESM::RefId& id) const {
    if (!holds(id)) {
        return ConstPtr();
    }

    SearchVisitor<MWWorld::ConstPtr> searchVisitor(id);
    forEachConst(searchVisitor);
    return searchVisitor.mFound;
}

Ptr CellStore::searchNumber(const ESM::RefNum& number) {
    Ptr found;
    MWWorld::tupleForEach(loaded().mCellStoreImp->mRefLists, [&](auto& list) {
        for (auto& reference : list.mList) {
            if (reference.mRef.getRefNum() == number && !reference.mData.isDeletedByContentFile()) {
                found = getCurrentPtr(&reference);
            }
        }
    });
    return found;
}

float CellStore::getWaterLevel() const {
    if (isExterior()) {
        return getCell()->getWaterHeight();
    }
    return mWaterLevel;
}

void CellStore::setWaterLevel(float level) {
    mWaterLevel = level;
    mHasState = true;
}

std::size_t CellStore::count() const {
    const Loaded& references = loaded();
    if (references.mMergedRefsNeedsUpdate) {
        const_cast<CellStore&>(*this).updateMergedRefs();
    }
    return static_cast<std::size_t>(std::ranges::count_if(references.mMergedRefs, [](const LiveCellRefBase* const ref) {
        return isAccessible(ref->mData, ref->mRef);
    }));
}

namespace {
template <typename ReferenceInvocable>
void visitCell4References(const ESM4::Cell& cell, const ESMStore& esmStore, ReferenceInvocable&& invocable) {
    for (const ESM4::Reference* ref : esmStore.get<ESM4::Reference>().getByCell(cell.mId)) {
        invocable(*ref);
    }
}

template <typename ReferenceInvocable>
void visitCell4ActorReferences(const ESM4::Cell& cell, const ESMStore& esmStore, ReferenceInvocable&& invocable) {
    for (const ESM4::ActorCharacter* ref : esmStore.get<ESM4::ActorCharacter>().getByCell(cell.mId)) {
        invocable(*ref);
    }
    for (const ESM4::ActorCharacter* ref : esmStore.get<ESM4::ActorCreature>().getByCell(cell.mId)) {
        invocable(*ref);
    }
}
} // namespace

void CellStore::loadRefs(const ESM::Cell& cell) {
    const ESM::CellReferences& references = mStore.getReferences();
    for (const ESM::PlacedReference& placed : references.of(cell.mId)) {
        loadRef(references.toCellRef(placed), references.extrasOf(placed).mIsDeleted);
    }
}

void CellStore::loadRefs(const ESM4::Cell& cell) {
    visitCell4References(cell, mStore, [&](const ESM4::Reference& ref) { loadRef(ref); });
    visitCell4ActorReferences(cell, mStore, [&](const ESM4::ActorCharacter& ref) { loadRef(ref); });
}

bool CellStore::isExterior() const {
    return mCellVariant.isExterior();
}

bool CellStore::isQuasiExterior() const {
    return mCellVariant.isQuasiExterior();
}

Ptr CellStore::searchInContainer(const ESM::RefId& id) {
    bool oldState = mHasState;

    mHasState = true;

    if (Ptr ptr = searchInContainerList(get<ESM::Container>(), id); !ptr.isEmpty()) {
        return ptr;
    }

    if (Ptr ptr = searchInContainerList(get<ESM::Creature>(), id); !ptr.isEmpty()) {
        return ptr;
    }

    if (Ptr ptr = searchInContainerList(get<ESM::NPC>(), id); !ptr.isEmpty()) {
        return ptr;
    }

    mHasState = oldState;

    return Ptr();
}

void CellStore::loadRef(const ESM4::Reference& ref) {
    const MWWorld::ESMStore& store = mStore;

    ESM::RecNameInts foundType = static_cast<ESM::RecNameInts>(store.find(ref.mBaseObj));

    MWWorld::tupleForEach(loaded().mCellStoreImp->mRefLists, [this, &ref, &store, foundType](auto& x) {
        recNameSwitcher(x, foundType, [this, &ref, &store](auto& storeIn) { storeIn.load(ref, store, *this); });
    });
}

void CellStore::loadRef(const ESM4::ActorCharacter& ref) {
    const MWWorld::ESMStore& store = mStore;
    ESM::RecNameInts foundType = static_cast<ESM::RecNameInts>(store.find(ref.mBaseObj));

    MWWorld::tupleForEach(loaded().mCellStoreImp->mRefLists, [this, &ref, &store, foundType](auto& x) {
        recNameSwitcher(x, foundType, [this, &ref, &store](auto& storeIn) { storeIn.load(ref, store, *this); });
    });
}

void CellStore::loadRef(const ESM::CellRef& ref, bool deleted) {
    const MWWorld::ESMStore& store = mStore;

    auto foundType = static_cast<ESM::RecNameInts>(store.find(ref.mRefID));
    if (foundType == 0) {
        Log(Debug::Error) << "Cell reference " << ref.mRefID << " is not found!";
        return;
    }

    bool handledType = false;
    MWWorld::tupleForEach(loaded().mCellStoreImp->mRefLists, [&ref, deleted, &store, foundType, &handledType](auto& x) {
        recNameSwitcher(x, foundType, [&ref, deleted, &store, &handledType](auto& storeIn) {
            handledType = true;
            storeIn.load(ref, deleted, store);
        });
    });

    if (!handledType) {
        Log(Debug::Error) << "Error: Ignoring reference " << ref.mRefID << " of unhandled type";
    }
}

void CellStore::loadState(const ESM::CellState& state) {
    mHasState = true;

    if (!mCellVariant.isExterior() && mCellVariant.hasWater()) {
        mWaterLevel = state.mWaterLevel;
    }

    mLastRespawn = MWWorld::TimeStamp(state.mLastRespawn);
}

void CellStore::saveState(ESM::CellState& state) const {
    state.mId = mCellVariant.getId();

    if (!mCellVariant.isExterior() && mCellVariant.hasWater()) {
        state.mWaterLevel = mWaterLevel;
    }
    state.mIsInterior = !mCellVariant.isExterior();
    state.mHasFogOfWar = (mFogState.get() ? 1 : 0);
    state.mLastRespawn = mLastRespawn.toEsm();
}

void CellStore::writeFog(ESM::ESMWriter& writer) const {
    if (mFogState.get()) {
        mFogState->save(writer, !mCellVariant.isExterior());
    }
}

void CellStore::readFog(ESM::ESMReader& reader) {
    mFogState = std::make_unique<ESM::FogState>();
    mFogState->load(reader);
}

void CellStore::writeReferences(ESM::ESMWriter& writer) const {
    if (mLoaded == nullptr) {
        mKept.mChanged.writeTo(writer);
        return;
    }

    MWWorld::tupleForEach(loaded().mCellStoreImp->mRefLists, [&writer](auto& cellRefList) {
        writeReferenceCollection(writer, cellRefList);
    });

    for (const auto& [base, store] : mLoaded->mMovedToAnotherCell) {
        ESM::RefNum refNum = base->mRef.getRefNum();
        if (base->isDeleted() && !refNum.hasContentFile()) {
            continue; // filtered out in writeReferenceCollection
        }
        ESM::RefId movedTo = store->getCell()->getId();

        writer.writeFormId(refNum, true, "MVRF");
        writer.writeCellId(movedTo);
    }
}

std::vector<CellStore::SavedChange> CellStore::readReferences(ESM::ESMReader& reader, GetCellStoreCallback* callback) {
    mHasState = true;

    std::vector<SavedChange> changes;
    ReferencesByNumber known;
    known.addAll(loaded().mCellStoreImp->mRefLists);

    while (reader.isNextSub("OBJE")) {
        std::uint32_t unused = 0;
        reader.getHT(unused);

        // load the RefID first so we know what type of object it is
        ESM::CellRef cref;
        cref.loadId(reader, true);

        std::int32_t type = mStore.find(cref.mRefID);
        if (type == 0) {
            Log(Debug::Warning) << "Dropping reference to " << cref.mRefID << " (object no longer exists)";
            // Skip until the next OBJE or MVRF
            while (reader.hasMoreSubs() && !reader.peekNextSub("OBJE") && !reader.peekNextSub("MVRF")) {
                reader.getSubName();
                reader.skipHSub();
            }
            continue;
        }

        if (type != 0) {
            bool foundCorrespondingStore = false;
            MWWorld::tupleForEach(loaded().mCellStoreImp->mRefLists, [&, this](auto&& x) {
                recNameSwitcher(x, static_cast<ESM::RecNameInts>(type), [&, this](auto& store) {
                    foundCorrespondingStore = true;
                    readReferenceCollection(reader, store, cref, mStore, this, known, changes);
                });
            });

            if (!foundCorrespondingStore) {
                throw std::runtime_error("unknown type in cell reference section");
            }
        }
    }

    while (reader.isNextSub("MVRF")) {
        reader.cacheSubName();
        ESM::RefNum refnum = reader.getFormId(true, "MVRF");
        ESM::RefId movedToId = reader.getCellId();
        if (!reader.applyContentFileMapping(refnum)) {
            Log(Debug::Warning) << "Warning: Dropping moved ref tag for " << refnum.mIndex
                                << " (content file no longer exists)";
            continue;
        }

        // Search for the reference. It might no longer exist if its content file was changed.
        Ptr movedRef = MWBase::Environment::get().getWorldModel()->getPtr(refnum);
        if (movedRef.isEmpty()) {
            Log(Debug::Warning) << "Warning: Dropping moved ref tag for " << refnum.mIndex
                                << " (moved object no longer exists)";
            continue;
        }

        CellStore* otherCell = callback->getCellStore(movedToId);

        if (otherCell == nullptr) {
            Log(Debug::Warning) << "Warning: Dropping moved ref tag for " << movedRef.getCellRef().getRefId()
                                << " (target cell " << movedToId
                                << " no longer exists). Reference moved back to its original location.";
            // Note by dropping tag the object will automatically re-appear in its original cell, though
            // potentially at inapproriate coordinates. Restore original coordinates:
            movedRef.getRefData().setPosition(movedRef.getCellRef().getPosition());
            continue;
        }

        if (otherCell == this) {
            // Should never happen unless someone's tampering with files.
            Log(Debug::Warning) << "Found invalid moved ref, ignoring";
            continue;
        }

        moveTo(movedRef, otherCell);
    }

    for (SavedChange& change : changes) {
        change.mNow = getCurrentPtr(change.mPlaced.getBase());
    }

    requestMergedRefsUpdate();
    return changes;
}

void CellStore::setFog(std::unique_ptr<ESM::FogState>&& fog) {
    mFogState = std::move(fog);
}

ESM::FogState* CellStore::getFog() const {
    return mFogState.get();
}

namespace {
void clearCorpse(const MWWorld::Ptr& ptr, const ESMStore& store) {
    const MWMechanics::CreatureStats& creatureStats = ptr.getClass().getCreatureStats(ptr);
    static const float fCorpseClearDelay = store.get<ESM::GameSetting>().find("fCorpseClearDelay")->mValue.getFloat();
    if (creatureStats.isDeadAndDeathAnimationFinished() && !ptr.getClass().isPersistent(ptr)
        && creatureStats.getTimeOfDeath() + fCorpseClearDelay
            <= MWBase::Environment::get().getWorld()->getTimeStamp()) {
        MWBase::Environment::get().getWorld()->deleteObject(ptr);
    }
}
} // namespace

void CellStore::rest(double hours) {
    // Refs with no custom data are at default dynamic stats — there is nothing to restore,
    // and touching them would force-allocate custom data that then bloats the save file.
    for (MWWorld::LiveCellRef<ESM::Creature>& creature : get<ESM::Creature>().mList) {
        Ptr ptr = getCurrentPtr(&creature);
        if (!ptr.isEmpty() && ptr.getCellRef().getCount() > 0 && ptr.getRefData().hasCustomData()) {
            MWBase::Environment::get().getMechanicsManager()->restoreDynamicStats(ptr, hours, true);
        }
    }
    for (MWWorld::LiveCellRef<ESM::NPC>& npc : get<ESM::NPC>().mList) {
        Ptr ptr = getCurrentPtr(&npc);
        if (!ptr.isEmpty() && ptr.getCellRef().getCount() > 0 && ptr.getRefData().hasCustomData()) {
            MWBase::Environment::get().getMechanicsManager()->restoreDynamicStats(ptr, hours, true);
        }
    }
}

void CellStore::recharge(float duration) {
    if (duration <= 0) {
        return;
    }

    // Skip refs that have no custom data — they have no container to recharge,
    // and getContainerStore() would force-allocate custom data and bloat the save file.
    for (MWWorld::LiveCellRef<ESM::Creature>& creature : get<ESM::Creature>().mList) {
        Ptr ptr = getCurrentPtr(&creature);
        if (!ptr.isEmpty() && ptr.getCellRef().getCount() > 0 && ptr.getRefData().hasCustomData()) {
            ptr.getClass().getContainerStore(ptr).rechargeItems(duration);
        }
    }
    for (MWWorld::LiveCellRef<ESM::NPC>& npc : get<ESM::NPC>().mList) {
        Ptr ptr = getCurrentPtr(&npc);
        if (!ptr.isEmpty() && ptr.getCellRef().getCount() > 0 && ptr.getRefData().hasCustomData()) {
            ptr.getClass().getContainerStore(ptr).rechargeItems(duration);
        }
    }
    for (MWWorld::LiveCellRef<ESM::Container>& container : get<ESM::Container>().mList) {
        Ptr ptr = getCurrentPtr(&container);
        if (!ptr.isEmpty() && ptr.getRefData().hasCustomData() && ptr.getCellRef().getCount() > 0
            && ptr.getClass().getContainerStore(ptr).isResolved()) {
            ptr.getClass().getContainerStore(ptr).rechargeItems(duration);
        }
    }

    rechargeItems(duration);
}

void CellStore::respawn() {
    static const std::int32_t iMonthsToRespawn
        = mStore.get<ESM::GameSetting>().find("iMonthsToRespawn")->mValue.getInteger();
    if (MWBase::Environment::get().getWorld()->getTimeStamp() - mLastRespawn > 24 * 30 * iMonthsToRespawn) {
        mLastRespawn = MWBase::Environment::get().getWorld()->getTimeStamp();
        for (auto& entry : get<ESM::Container>().mList) {
            Ptr ptr = getCurrentPtr(&entry);
            if (ptr.getRefData().hasCustomData()) {
                ptr.getClass().respawn(ptr);
            }
        }
    }

    // Skip refs with no custom data: they cannot have been killed, looted, or had their inventory
    // generated, so respawn/clearCorpse have no work to do and would only force-allocate custom
    // data that then bloats the save file. Actors need to respawn here even if they've been moved
    // to another cell.
    for (LiveCellRefBase& base : get<ESM::Creature>().mList) {
        Ptr ptr = getCurrentPtr(&base);
        if (!ptr.getRefData().hasCustomData()) {
            continue;
        }
        clearCorpse(ptr, mStore);
        ptr.getClass().respawn(ptr);
    }
    for (LiveCellRefBase& base : get<ESM::NPC>().mList) {
        Ptr ptr = getCurrentPtr(&base);
        if (!ptr.getRefData().hasCustomData()) {
            continue;
        }
        clearCorpse(ptr, mStore);
        ptr.getClass().respawn(ptr);
    }
    for (LiveCellRefBase& base : get<ESM::CreatureLevList>().mList) {
        Ptr ptr = getCurrentPtr(&base);
        if (!ptr.mRef->isDeleted() && ptr.getRefData().hasCustomData()) {
            ptr.getClass().respawn(ptr);
        }
    }
    for (const auto& [base, _] : loaded().mMovedHere) {
        switch (base->getType()) {
            case ESM::Creature::sRecordId:
            case ESM::NPC::sRecordId:
            case ESM::CreatureLevList::sRecordId: {
                MWWorld::Ptr ptr(base, this);
                if (ptr.mRef->isDeleted() || !ptr.getRefData().hasCustomData()) {
                    continue;
                }
                // Remove actors that have been dead a while, but don't belong here and didn't get hit by the
                // logic above
                if (ptr.getClass().isActor()) {
                    clearCorpse(ptr, mStore);
                } else { // Respawn lists in their new position
                    ptr.getClass().respawn(ptr);
                }
                break;
            }
            default:
                break;
        }
    }
}

void MWWorld::CellStore::rechargeItems(float duration) {
    Loaded& references = loaded();
    if (!references.mRechargingItemsUpToDate) {
        updateRechargingItems();
        references.mRechargingItemsUpToDate = true;
    }
    for (const auto& [item, charge] : references.mRechargingItems) {
        MWMechanics::rechargeItem(item, charge, duration);
    }
}

bool MWWorld::CellStore::isIdleTimeDue() const {
    const auto isCharging = [](const LiveCellRefBase& item) { return item.mRef.getEnchantmentCharge() != -1; };
    const auto anyCharging = [&](const auto& list) { return std::ranges::any_of(list.mList, isCharging); };
    if (anyCharging(get<ESM::Weapon>()) || anyCharging(get<ESM::Armor>()) || anyCharging(get<ESM::Clothing>())
        || anyCharging(get<ESM::Book>())) {
        return true;
    }

    const auto pointTo = [&](const LiveCellRefBase& one) { return Ptr(const_cast<LiveCellRefBase*>(&one)); };
    const auto holdsCharging = [&](const Ptr& holder) {
        const ContainerStore& store = holder.getClass().getContainerStore(holder);
        if (!store.isResolved()) {
            return false;
        }
        for (ConstContainerStoreIterator item = store.cbegin(); item != store.cend(); ++item) {
            if (isCharging(*item->mRef)) {
                return true;
            }
        }
        return false;
    };
    const auto isActorDue = [&](const LiveCellRefBase& actor) {
        if (actor.mData.getCustomData() == nullptr) {
            return false;
        }
        const Ptr ptr = pointTo(actor);
        const MWMechanics::CreatureStats& stats = ptr.getClass().getCreatureStats(ptr);
        const auto isSpent
            = [](const MWMechanics::DynamicStat<float>& stat) { return stat.getCurrent() < stat.getModified(); };
        return (!stats.isDead()
                   && (isSpent(stats.getHealth()) || isSpent(stats.getMagicka()) || isSpent(stats.getFatigue())))
            || holdsCharging(ptr);
    };
    return std::ranges::any_of(get<ESM::Creature>().mList, isActorDue)
        || std::ranges::any_of(get<ESM::NPC>().mList, isActorDue)
        || std::ranges::any_of(get<ESM::Container>().mList, [&](const LiveCellRefBase& container) {
               return container.mData.getCustomData() != nullptr && holdsCharging(pointTo(container));
           });
}

bool MWWorld::CellStore::isIdleTimePassed() const {
    const IdleTime& now = mWorld->getIdleTime();
    return mLoaded == nullptr && mKept.mIsIdleTimeDue
        && (now.mRestedHours > mKept.mLeftAt.mRestedHours || now.mRechargedSeconds > mKept.mLeftAt.mRechargedSeconds);
}

void MWWorld::CellStore::updateRechargingItems() {
    loaded().mRechargingItems.clear();

    const auto update = [this](auto& list) {
        for (auto& item : list) {
            Ptr ptr = getCurrentPtr(&item);
            if (!ptr.isEmpty() && ptr.getCellRef().getCount() > 0) {
                checkItem(ptr);
            }
        }
    };

    update(get<ESM::Weapon>().mList);
    update(get<ESM::Armor>().mList);
    update(get<ESM::Clothing>().mList);
    update(get<ESM::Book>().mList);
}

void MWWorld::CellStore::checkItem(const Ptr& ptr) {
    const ESM::RefId& enchantmentId = ptr.getClass().getEnchantment(ptr);
    if (enchantmentId.empty()) {
        return;
    }

    const ESM::Enchantment* enchantment = mStore.get<ESM::Enchantment>().search(enchantmentId);
    if (!enchantment) {
        Log(Debug::Warning) << "Warning: Can't find enchantment " << enchantmentId << " on item "
                            << ptr.getCellRef().getRefId();
        return;
    }

    if (enchantment->mData.mType == ESM::Enchantment::WhenUsed
        || enchantment->mData.mType == ESM::Enchantment::WhenStrikes) {
        loaded().mRechargingItems.emplace_back(
            ptr.getBase(), static_cast<float>(MWMechanics::getEnchantmentCharge(*enchantment))
        );
    }
}

CellStore* MWWorld::CellStore::getOriginCell(const Ptr& object) const {
    const MovedRefTracker& movedHere = loaded().mMovedHere;
    const auto found = movedHere.find(object.getBase());
    if (found != movedHere.end()) {
        return found->second;
    }

    return object.getCell();
}

Ptr CellStore::getPtr(ESM::RefId id) {
    Ptr ptr = search(id);

    if (!ptr.isEmpty() && isAccessible(ptr.getRefData(), ptr.getCellRef())) {
        return ptr;
    }

    return Ptr();
}
} // namespace MWWorld
