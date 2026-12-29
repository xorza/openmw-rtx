#pragma once

#include <cstddef>
#include <cstdint>

#include "itemmodel.hpp"
#include "itemwidget.hpp"

namespace MyGUI
{
class Widget;
}

namespace MWGui
{

class ItemView;
class SortFilterItemModel;

class DragAndDrop
{
public:
    bool mIsOnDragAndDrop = false;
    ItemWidget* mDraggedWidget = nullptr;
    ItemModel* mSourceModel = nullptr;
    ItemView* mSourceView = nullptr;
    SortFilterItemModel* mSourceSortModel = nullptr;
    ItemStack mItem;
    std::size_t mDraggedCount = 0;

    DragAndDrop();

    void startDrag(
        std::int32_t index,
        SortFilterItemModel* sortModel,
        ItemModel* sourceModel,
        ItemView* sourceView,
        std::size_t count,
        bool playSound = true
    );
    void drop(ItemModel* targetModel, ItemView* targetView, bool playSound = true);
    void update();
    void onItemConsumed();
    void onFrame();

    void finish();

private:
    void updateDraggedCount(std::size_t desiredCount);
};

} // namespace MWGui
