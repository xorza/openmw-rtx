#include "listbox.hpp"

#include <cstdint>

namespace Gui {
namespace {
/// A line of text, and the pixel above and below it the skins were given.
std::int32_t lineHeightOf(const FontUsers& users) {
    return users.getTextHeight() + 2;
}
} // namespace

void ListBox::initialiseOverride() {
    MyGUI::ListBox::initialiseOverride();

    mHeightStated = isUserString("HeightLine");
    if (!mHeightStated) {
        setItemHeight(lineHeightOf(getUsers()));
    }
}

void ListBox::refit() {
    if (!mHeightStated) {
        setItemHeight(lineHeightOf(getUsers()));
    }
}
} // namespace Gui
