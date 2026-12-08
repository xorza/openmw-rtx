#include "comboboxitems.hpp"

#include <cstddef>

#include <MyGUI_ComboBox.h>
#include <MyGUI_UString.h>

namespace Gui
{
    bool replaceComboBoxItems(MyGUI::ComboBox& box, std::span<const std::string> items)
    {
        const std::size_t selected = box.getIndexSelected();
        const MyGUI::UString chosen = selected == MyGUI::ITEM_NONE ? MyGUI::UString() : box.getItemNameAt(selected);

        box.removeAllItems();
        for (const std::string& item : items)
            box.addItem(item);

        if (selected == MyGUI::ITEM_NONE)
            return false;
        const std::size_t kept = box.findItemIndexWith(chosen);
        // Selecting none empties the caption `removeAllItems` left behind, where the item is lost.
        box.setIndexSelected(kept);
        return kept == MyGUI::ITEM_NONE;
    }
}
