#pragma once

#include <cstdint>

#include <apps/openmw/mwworld/registeredclass.hpp>
#include <components/esm4/loaddoor.hpp>

#include "esm4base.hpp"

namespace MWClass
{
    class ESM4Door final : public MWWorld::RegisteredClass<ESM4Door, ESM4Base<ESM4::Door>>
    {
        friend MWWorld::RegisteredClass<ESM4Door, ESM4Base<ESM4::Door>>;

        ESM4Door();

    public:
        bool isDoor() const override;

        std::string_view getName(const MWWorld::ConstPtr& ptr) const override;
        ///< @return name or ID; can return an empty string.

        bool hasToolTip(const MWWorld::ConstPtr& ptr) const override;

        MWGui::ToolTipInfo getToolTipInfo(const MWWorld::ConstPtr& ptr, std::int32_t count) const override;
        ///< @return the content of the tool tip to be displayed. raises exception if the object has no tooltip.

        static std::string getDestination(const MWWorld::LiveCellRef<ESM4::Door>& door);
        ///< @return destination cell name or token
    };
}
