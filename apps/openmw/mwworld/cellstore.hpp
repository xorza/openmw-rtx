#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <typeinfo>
#include <vector>

#include <components/esm/refid.hpp>
#include <components/esm3/fogstate.hpp>

#include "cell.hpp"
#include "cellreflist.hpp"
#include "idletime.hpp"
#include "keptreferences.hpp"
#include "livecellref.hpp"
#include "ptr.hpp"
#include "timestamp.hpp"
#include "tuplemeta.hpp"

namespace ESM {
struct Cell;
struct CellState;
struct FormId;
using RefNum = FormId;
struct Activator;
struct Potion;
struct Apparatus;
struct Armor;
struct Book;
struct Clothing;
struct Container;
struct Creature;
struct Door;
struct Ingredient;
struct CreatureLevList;
struct ItemLevList;
struct Light;
struct Lockpick;
struct Miscellaneous;
struct NPC;
struct Probe;
struct Repair;
struct Static;
struct Weapon;
struct BodyPart;
struct CellCommon;
} // namespace ESM

namespace ESM4 {
class Reader;
struct Cell;
struct Reference;
struct ActorCharacter;
struct Static;
struct Light;
struct Activator;
struct Potion;
struct Ammunition;
struct Armor;
struct Book;
struct Clothing;
struct Container;
struct Door;
struct Furniture;
struct Flora;
struct Ingredient;
struct ItemMod;
struct MiscItem;
struct MovableStatic;
struct Sound;
struct StaticCollection;
struct Terminal;
struct Tree;
struct Weapon;
struct Creature;
struct Npc;
} // namespace ESM4

namespace MWWorld {
class ESMStore;
class WorldModel;
struct CellStoreImp;

using CellStoreTuple = std::tuple<
    CellRefList<ESM::Activator>,
    CellRefList<ESM::Potion>,
    CellRefList<ESM::Apparatus>,
    CellRefList<ESM::Armor>,
    CellRefList<ESM::Book>,
    CellRefList<ESM::Clothing>,
    CellRefList<ESM::Container>,
    CellRefList<ESM::Creature>,
    CellRefList<ESM::Door>,
    CellRefList<ESM::Ingredient>,
    CellRefList<ESM::CreatureLevList>,
    CellRefList<ESM::ItemLevList>,
    CellRefList<ESM::Light>,
    CellRefList<ESM::Lockpick>,
    CellRefList<ESM::Miscellaneous>,
    CellRefList<ESM::NPC>,
    CellRefList<ESM::Probe>,
    CellRefList<ESM::Repair>,
    CellRefList<ESM::Static>,
    CellRefList<ESM::Weapon>,
    CellRefList<ESM::BodyPart>,

    CellRefList<ESM4::Static>,
    CellRefList<ESM4::Light>,
    CellRefList<ESM4::Activator>,
    CellRefList<ESM4::Potion>,
    CellRefList<ESM4::Ammunition>,
    CellRefList<ESM4::Armor>,
    CellRefList<ESM4::Book>,
    CellRefList<ESM4::Clothing>,
    CellRefList<ESM4::Container>,
    CellRefList<ESM4::Door>,
    CellRefList<ESM4::Flora>,
    CellRefList<ESM4::Ingredient>,
    CellRefList<ESM4::ItemMod>,
    CellRefList<ESM4::Terminal>,
    CellRefList<ESM4::Tree>,
    CellRefList<ESM4::MiscItem>,
    CellRefList<ESM4::MovableStatic>,
    CellRefList<ESM4::Weapon>,
    CellRefList<ESM4::Furniture>,
    CellRefList<ESM4::Creature>,
    CellRefList<ESM4::Npc>,
    CellRefList<ESM4::Sound>,
    CellRefList<ESM4::StaticCollection>>;

/// **A cell, what play changed in it, and its references while something needs them** (`docs/memory.md`). Whatever asks
/// for the references brings them in, and the world lets them go again between two frames: a `Ptr` into a cell nobody
/// holds (`CellHold`) is good until the frame ends, and is kept longer as its number (`SafePtr`).
class CellStore {
public:
    /// Should this reference be accessible to the outside world (i.e. to scripts / game logic)?
    /// Determined based on the deletion flags. By default, objects deleted by content files are never accessible;
    /// objects deleted by setCount(0) are still accessible *if* they came from a content file (needed for vanilla
    /// scripting compatibility, and the fact that objects may be "un-deleted" in the original game).
    static bool isAccessible(const MWWorld::RefData& refdata, const MWWorld::CellRef& cref) {
        return !refdata.isDeletedByContentFile() && (cref.hasContentFile() || cref.getCount() > 0);
    }

    /// Moves object from this cell to the given cell.
    /// @note automatically updates given cell by calling cellToMoveTo->moveFrom(...)
    /// @note throws exception if cellToMoveTo == this
    /// @return updated MWWorld::Ptr with the new CellStore pointer set.
    MWWorld::Ptr moveTo(const MWWorld::Ptr& object, MWWorld::CellStore* cellToMoveTo);

    void rest(double hours);
    void recharge(float duration);

    /// Make a copy of the given object and insert it into this cell.
    /// @note If you get a linker error here, this means the given type can not be inserted into a cell.
    /// The supported types are defined at the bottom of this file.
    template <typename T>
    LiveCellRefBase* insert(const LiveCellRef<T>* ref) {
        CellRefList<T>& list = get<T>();
        LiveCellRefBase* ret = &list.insert(*ref);
        requestMergedRefsUpdate();
        return ret;
    }

    /// A cell as the content has it, its maker's own.
    CellStore(MWWorld::Cell&& cell, const MWWorld::ESMStore& store);

    /// A cell of `world`, which counts it while it is loaded and lets its references go.
    CellStore(MWWorld::Cell&& cell, const MWWorld::ESMStore& store, WorldModel& world);

    CellStore(const CellStore&) = delete;

    CellStore(CellStore&&) = delete;

    CellStore& operator=(const CellStore&) = delete;

    CellStore& operator=(CellStore&&) = delete;

    ~CellStore();

    const MWWorld::Cell* getCell() const;

    /// Whether the references are in now, which changes nothing but what an answer costs.
    bool isLoaded() const { return mLoaded != nullptr; }

    /// Whether play changed references that are let go.
    bool hasKeptChanges() const { return mKept.mWhole != nullptr || mKept.mChanged.getBytes() > 0; }

    /// Whether they ever were, in this game or in the one it was saved from.
    bool hasBeenLoaded() const { return mHasBeenLoaded || mHasState; }

    bool hasState() const;
    ///< Does this cell have state that needs to be stored in a saved game file?

    /// Whether a reference of this name may stand here, asked without loading the cell. A wrong yes is rare, and the
    /// search after it finds nothing.
    /// @param holding the cells the content puts one of the name in, sorted.
    bool mayHold(const ESM::RefId& id, std::span<const ESM::RefId> holding) const;

    Ptr search(const ESM::RefId& id);
    ///< Does not check references in containers.
    /// @note Triggers CellStore hasState flag.

    ConstPtr searchConst(const ESM::RefId& id) const;
    ///< Does not check references in containers.
    /// @note Does not trigger CellStore hasState flag.

    float getWaterLevel() const;

    bool movedHere(const MWWorld::Ptr& ptr) const;

    void setWaterLevel(float level);

    void setFog(std::unique_ptr<ESM::FogState>&& fog);
    ///< \note Takes ownership of the pointer

    ESM::FogState* getFog() const;

    std::size_t count() const;
    ///< Return total number of references, including deleted ones.

    /// Brings the references in where they are not: those of the content, as play changed them.
    void load() { loaded(); }

    /// Says that an object of this cell was asked for, which the cell was not.
    void noteUse();

    /// The reference of this number, of those this cell brought in.
    Ptr searchNumber(const ESM::RefNum& number);

    /// Call visitor (MWWorld::Ptr) for each reference. visitor must return a bool. Returning
    /// false will abort the iteration.
    /// \note Prefer using forEachConst when possible.
    /// \note Do not modify this cell (i.e. remove/add objects) during the forEach, doing this may result in
    /// unintended behaviour. \attention This function also lists deleted (count 0) objects!
    /// \return Iteration completed?
    template <class Visitor>
    bool forEach(Visitor&& visitor, bool includeDeleted = false) {
        const Loaded& references = loaded();
        if (references.mMergedRefsNeedsUpdate) {
            updateMergedRefs();
        }
        if (references.mMergedRefs.empty()) {
            return true;
        }

        mHasState = true;

        for (LiveCellRefBase* mergedRef : references.mMergedRefs) {
            if (!includeDeleted && !isAccessible(mergedRef->mData, mergedRef->mRef)) {
                continue;
            }

            if (!visitor(MWWorld::Ptr(mergedRef, this))) {
                return false;
            }
        }
        return true;
    }

    /// Call visitor (MWWorld::ConstPtr) for each reference. visitor must return a bool. Returning
    /// false will abort the iteration.
    /// \note Do not modify this cell (i.e. remove/add objects) during the forEach, doing this may result in
    /// unintended behaviour. \attention This function also lists deleted (count 0) objects!
    /// \return Iteration completed?
    template <class Visitor>
    bool forEachConst(Visitor&& visitor, bool includeDeleted = false) const {
        const Loaded& references = loaded();
        if (references.mMergedRefsNeedsUpdate) {
            const_cast<CellStore&>(*this).updateMergedRefs();
        }

        for (const LiveCellRefBase* mergedRef : references.mMergedRefs) {
            if (!includeDeleted && !isAccessible(mergedRef->mData, mergedRef->mRef)) {
                continue;
            }

            if (!visitor(MWWorld::ConstPtr(mergedRef, this))) {
                return false;
            }
        }
        return true;
    }

    /// Call visitor (ref) for each reference of given type. visitor must return a bool. Returning
    /// false will abort the iteration.
    /// \note Do not modify this cell (i.e. remove/add objects) during the forEach, doing this may result in
    /// unintended behaviour. \attention This function also lists deleted (count 0) objects!
    /// \return Iteration completed?
    template <class T, class Visitor>
    bool forEachType(Visitor&& visitor, bool includeDeleted = false) {
        const Loaded& references = loaded();
        if (references.mMergedRefsNeedsUpdate) {
            updateMergedRefs();
        }
        if (references.mMergedRefs.empty()) {
            return true;
        }

        mHasState = true;

        for (LiveCellRefBase& base : get<T>().mList) {
            if (references.mMovedToAnotherCell.contains(&base)) {
                continue;
            }
            if (!includeDeleted && !isAccessible(base.mData, base.mRef)) {
                continue;
            }
            if (!visitor(MWWorld::Ptr(&base, this))) {
                return false;
            }
        }

        for (const auto& entry : references.mMovedHere) {
            LiveCellRefBase* base = entry.first;
            if (dynamic_cast<LiveCellRef<T>*>(base)) {
                if (!visitor(MWWorld::Ptr(base, this))) {
                    return false;
                }
            }
        }
        return true;
    }

    // NOTE: does not account for moved references
    // Should be phased out when we have const version of forEach
    inline const CellRefList<ESM::Door>& getReadOnlyDoors() const { return get<ESM::Door>(); }

    inline const CellRefList<ESM4::Door>& getReadOnlyEsm4Doors() const { return get<ESM4::Door>(); }

    inline const CellRefList<ESM::Static>& getReadOnlyStatics() const { return get<ESM::Static>(); }

    inline const CellRefList<ESM4::Static>& getReadOnlyEsm4Statics() const { return get<ESM4::Static>(); }

    bool isExterior() const;

    bool isQuasiExterior() const;

    Ptr searchInContainer(const ESM::RefId& id);

    void loadState(const ESM::CellState& state);

    void saveState(ESM::CellState& state) const;

    void writeFog(ESM::ESMWriter& writer) const;

    void readFog(ESM::ESMReader& reader);

    /// What play changed, written as a save has it: where nothing is loaded, as it was written when it was let go.
    void writeReferences(ESM::ESMWriter& writer) const;

    struct GetCellStoreCallback {
        ///@note must return nullptr if the cell is not found
        virtual CellStore* getCellStore(const ESM::RefId& cellId) = 0;
        virtual ~GetCellStoreCallback() = default;
    };

    /// A content file's reference that the save put elsewhere or disabled.
    struct SavedChange {
        /// In the cell its content file put it in.
        Ptr mPlaced;
        /// In the cell it stands in now.
        Ptr mNow;
        /// Whether it stands, is turned or is scaled otherwise than the content file has it.
        bool mIsMoved = false;
    };

    /// @param callback to use for retrieving of additional CellStore objects by ID (required for resolving moved
    /// references)
    [[nodiscard]] std::vector<SavedChange> readReferences(ESM::ESMReader& reader, GetCellStoreCallback* callback);

    void respawn();
    ///< Check mLastRespawn and respawn references if necessary.

    CellStore* getOriginCell(const Ptr& object) const;

    Ptr getPtr(ESM::RefId id);

private:
    friend struct CellStoreImp;
    friend class CellHold;
    friend class LoadedCells;
    friend class WorldModel;

    const MWWorld::ESMStore& mStore;

    // Even though fog actually belongs to the player and not cells,
    // it makes sense to store it here since we need it once for each cell.
    // Note this is nullptr until the cell is explored to save some memory
    std::unique_ptr<ESM::FogState> mFogState;

    MWWorld::Cell mCellVariant;
    bool mHasBeenLoaded = false;
    bool mHasState = false;
    float mWaterLevel;

    MWWorld::TimeStamp mLastRespawn;

    template <typename T>
    static constexpr std::size_t getTypeIndex() {
        static_assert(MWWorld::TupleHasType<CellRefList<T>, CellStoreTuple>::value);
        return MWWorld::TupleTypeIndex<CellRefList<T>, CellStoreTuple>::value;
    }

    using MovedRefTracker = std::map<LiveCellRefBase*, MWWorld::CellStore*>;

    // (item, max charge)
    using TRechargingItems = std::vector<std::pair<LiveCellRefBase*, float>>;

    /// The references, and what is found by walking them.
    struct Loaded {
        std::unique_ptr<CellStoreImp> mCellStoreImp;
        std::vector<CellRefListBase*> mCellRefLists;

        // References owned by a different cell that have been moved here.
        // <reference, cell the reference originally came from>
        MovedRefTracker mMovedHere;
        // References owned by this cell that have been moved to another cell.
        // <reference, cell the reference was moved to>
        MovedRefTracker mMovedToAnotherCell;

        // Merged list of ref's currently in this cell - i.e. with added refs from mMovedHere, removed refs from
        // mMovedToAnotherCell. The deleted are in it, whoever asked first, and who asks for the others leaves them out.
        std::vector<LiveCellRefBase*> mMergedRefs;
        bool mMergedRefsNeedsUpdate = true;

        // The hash of each merged ref's id but the deleted ones', sorted and rebuilt with the merged list: what a
        // loaded store answers mayHold by without visiting its refs. A hash that two ids share answers yes for both,
        // and the search after it tells them apart.
        std::vector<std::size_t> mMergedIdHashes;

        TRechargingItems mRechargingItems;
        bool mRechargingItemsUpToDate = false;

        Loaded();
        ~Loaded();
        Loaded(const Loaded&) = delete;
        Loaded& operator=(const Loaded&) = delete;
    };

    /// What stands for the references while they are let go.
    struct Kept {
        KeptReferences mChanged;

        /// The changed ones that a save has no form for, an ESM4 type's, as they were. Null where there is none.
        std::unique_ptr<CellStoreImp> mWhole;

        /// The cells that own what stands here and came from them.
        std::vector<CellStore*> mOrigins;

        /// The names of what stands here and the content does not put here, hashed and sorted.
        std::vector<std::size_t> mAddedIdHashes;

        /// Where the world's clock stood when they went, and whether its going on changes anything here.
        IdleTime mLeftAt;
        bool mIsIdleTimeDue = false;

        Kept();
        Kept(Kept&& other) noexcept;
        Kept& operator=(Kept&& other) noexcept;
        ~Kept();
    };

    WorldModel* mWorld = nullptr; // null for a cell of the content alone
    std::unique_ptr<Loaded> mLoaded;
    Kept mKept;
    mutable std::uint32_t mHolds = 0;
    mutable std::uint64_t mLastUse = 0;

    /// The one way to the references.
    Loaded& loaded();

    // The references are this cell's whether they are in or not, so bringing them in changes nothing of it.
    const Loaded& loaded() const { return const_cast<CellStore&>(*this).loaded(); }

    void loadAll();

    /// Writes down what stands for the references. They stay until `dropReferences`, as a cell that goes with this one
    /// may have to name them.
    /// @param placed the numbers the content puts here, sorted.
    void keepReferences(std::span<const ESM::RefNum> placed);

    void dropReferences();

    /// Puts what was kept whole back in the place of what the content made for it.
    void putBack(CellStoreImp& whole);

    /// Whether an hour's rest or a second's recharge would change something here.
    bool isIdleTimeDue() const;

    /// Whether some of either has passed that what is kept does not show.
    bool isIdleTimePassed() const;

    /// Takes over what came from `origin`, which is loaded, and stands here.
    void takeFrom(CellStore& origin);

    template <class T>
    CellRefList<T>& get() {
        mHasState = true;
        return static_cast<CellRefList<T>&>(*loaded().mCellRefLists[getTypeIndex<T>()]);
    }

    template <class T>
    const CellRefList<T>& get() const {
        return static_cast<const CellRefList<T>&>(*loaded().mCellRefLists[getTypeIndex<T>()]);
    }

    // Get the Ptr for the given ref which originated from this cell (possibly moved to another cell at this point).
    Ptr getCurrentPtr(MWWorld::LiveCellRefBase* ref);

    /// Moves object from the given cell to this cell.
    void moveFrom(const MWWorld::Ptr& object, MWWorld::CellStore* from);

    /// Repopulate mMergedRefs.
    void requestMergedRefsUpdate();
    void updateMergedRefs();

    /// Whether a reference of this name stands here, or one whose name hashes alike.
    bool holds(const ESM::RefId& id) const;

    void updateRechargingItems();
    void rechargeItems(float duration);
    void checkItem(const Ptr& ptr);

    void loadRefs(const ESM::Cell& cell);
    void loadRefs(const ESM4::Cell& cell);

    void loadRefs();

    void loadRef(const ESM4::Reference& ref);
    void loadRef(const ESM4::ActorCharacter& ref);
    void loadRef(const ESM::CellRef& ref, bool deleted);
    ///< Make case-adjustments to \a ref and insert it into the respective container.
    ///
    /// Invalid \a ref objects are silently dropped.
    ///
};

} // namespace MWWorld
