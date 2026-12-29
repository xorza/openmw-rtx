#pragma once

#include <cstdint>

#include <MyGUI_Delegate.h>

#include "windowbase.hpp"

namespace MWWorld {
class Ptr;
}

namespace MWGui {
class ItemView;
class SortFilterItemModel;

class ItemSelectionDialog : public WindowModal {
public:
    explicit ItemSelectionDialog(const std::string& label);

    bool exit() override;

    using EventHandle_Void = MyGUI::delegates::MultiDelegate<>;
    using EventHandle_Item = MyGUI::delegates::MultiDelegate<MWWorld::Ptr>;

    EventHandle_Item eventItemSelected;
    EventHandle_Void eventDialogCanceled;

    void openContainer(const MWWorld::Ptr& container);
    void setCategory(std::int32_t category);
    void setFilter(std::int32_t filter);

    SortFilterItemModel* getSortModel() { return mSortModel; }

private:
    ItemView* mItemView{};
    SortFilterItemModel* mSortModel = nullptr;

    void onSelectedItem(std::int32_t index);

    void onCancelButtonClicked(MyGUI::Widget* sender);
    bool onControllerButtonEvent(const SDL_GamepadButtonEvent& arg) override;
};

} // namespace MWGui
