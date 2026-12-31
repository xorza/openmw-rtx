#pragma once

#include <MyGUI_ListBox.h>

#include "fontusers.hpp"

namespace Gui {
/// MyGUI's list, standing in MyGUI's `ListBox` factory under its name
/// (`FontUsers::Users::Lists`), so every list a layout, a skin or a combo box makes is
/// one. **Its lines stand a line of the interface's text high**, its registry's text height and
/// a pixel above and below, and follow a fit to another font size; a list whose skin states its
/// own `HeightLine` keeps it.
///
/// A combo box's open list is not sized again, since the font size changes from the settings window
/// alone, whose press closes every open list first.
class ListBox final : public MyGUI::ListBox, public FontUsers::Entry {
    MYGUI_RTTI_DERIVED(ListBox)

public:
    explicit ListBox(FontUsers& users)
        : FontUsers::Entry(users) {}

    /// Takes its registry's line height where its skin states none.
    void refit() override;

protected:
    void initialiseOverride() override;

private:
    bool mHeightStated = false;
};
} // namespace Gui
