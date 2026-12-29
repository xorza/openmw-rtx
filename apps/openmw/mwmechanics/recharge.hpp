#pragma once

#include <apps/openmw/mwworld/ptr.hpp>

namespace MWMechanics
{

bool rechargeItem(const MWWorld::Ptr& item, const float maxCharge, const float duration);

bool rechargeItem(const MWWorld::Ptr& item, const MWWorld::Ptr& gem);

} // namespace MWMechanics
