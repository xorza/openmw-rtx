#include "ptr.hpp"

#include <apps/openmw/mwbase/environment.hpp>

#include "worldmodel.hpp"

namespace MWWorld {
SafePtr::SafePtr(const Ptr& ptr)
    : mId(ptr.getCellRef().getRefNum())
    , mLastUpdate(MWBase::Environment::get().getWorldModel()->getPtrRegistryRevision()) {
    if (mId.isSet()) {
        mPtr = ptr;
    }
}

std::string SafePtr::toString() const {
    update();
    if (mPtr.isEmpty()) {
        return "object" + mId.toString() + " (not found)";
    }
    return mPtr.toString();
}

void SafePtr::update() const {
    WorldModel& worldModel = *MWBase::Environment::get().getWorldModel();
    if (mLastUpdate != worldModel.getPtrRegistryRevision()) {
        mPtr = worldModel.getPtr(mId);
        mLastUpdate = worldModel.getPtrRegistryRevision();
    } else if (mPtr.mCell != nullptr) {
        mPtr.mCell->noteUse();
    }
}
} // namespace MWWorld
