#pragma once

#include <concepts>
#include <cstdint>

#include <sol/sol.hpp>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/store.hpp>
#include <components/misc/tuplehelpers.hpp>

namespace MWLua
{
    template <class T>
    concept StoredRecord = Misc::TupleHasType<MWWorld::Store<T>, MWWorld::ESMStore::StoreTuple>::value
        && std::derived_from<MWWorld::Store<T>, MWWorld::TypedDynamicStore<T>>;

    template <StoredRecord T>
    bool isDynamicRecord(const T& record)
    {
        const MWWorld::Store<T>& store = MWBase::Environment::get().getESMStore()->get<T>();
        // A dynamic record can override a static one with the same id; the static one stays valid.
        return store.isDynamic(record.mId) && store.search(record.mId) == &record;
    }

    // Dynamic records (created by scripts, spellmaking, alchemy, or loaded from a save) are freed when the game
    // ends, but menu scripts outlive the game and may still hold them.
    void expireWhenGameEnds(lua_State* state, std::int32_t recordIndex);

    // Makes every record passed to expireWhenGameEnds raise a Lua error when used.
    void expireDynamicRecords(lua_State* state);
}

namespace sol::stack
{
    template <MWLua::StoredRecord T>
    struct unqualified_pusher<const T*>
    {
        static std::int32_t push(lua_State* state, const T* record)
        {
            const std::int32_t pushed = stack::push<detail::as_pointer_tag<const T>>(state, record);
            if (record != nullptr && MWLua::isDynamicRecord(*record))
                MWLua::expireWhenGameEnds(state, -1);
            return pushed;
        }
    };
}
