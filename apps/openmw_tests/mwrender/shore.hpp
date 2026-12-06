#pragma once

#include <optional>

#include <apps/openmw/mwclass/npc.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/livecellref.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/misc/worldposition.hpp>

namespace MWRender
{
    /// Two cells and the actors that stand in them: references of one record, each a handle with its cell.
    struct Shore
    {
        Shore()
        {
            MWClass::Npc::registerSelf();
            mNpc.blank();
            mNpc.mId = ESM::RefId::stringRefId("wader");
            mPlaced.blank();
            mPlaced.mRefID = mNpc.mId;
            ESM::Cell cell;
            cell.blank();
            mNear.emplace(MWWorld::Cell(cell), mStore, mReaders);
            mFar.emplace(MWWorld::Cell(cell), mStore, mReaders);
        }

        /// A reference standing at `at`, which no float holds where its figures are not one.
        MWWorld::LiveCellRef<ESM::NPC> standing(const Misc::WorldPosition& at) const
        {
            MWWorld::LiveCellRef<ESM::NPC> reference(mPlaced, &mNpc);
            reference.mData.setWorldPosition(at);
            return reference;
        }

        ESM::NPC mNpc;
        ESM::CellRef mPlaced;
        MWWorld::ESMStore mStore;
        ESM::ReadersCache mReaders;
        std::optional<MWWorld::CellStore> mNear;
        std::optional<MWWorld::CellStore> mFar;
    };
}
