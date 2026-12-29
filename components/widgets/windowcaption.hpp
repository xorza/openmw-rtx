#pragma once

#include <MyGUI_EditBox.h>

namespace Gui
{

/// Window caption that automatically adjusts "Left" and "Right" widgets in its skin
/// based on the text size of the caption in the middle
class WindowCaption final : public MyGUI::EditBox
{
    MYGUI_RTTI_DERIVED(WindowCaption)
public:
    WindowCaption();

    void setCaption(const MyGUI::UString& value) override;
    void initialiseOverride() override;

    void setSize(const MyGUI::IntSize& value) override;
    void setCoord(const MyGUI::IntCoord& value) override;

private:
    MyGUI::Widget* mLeft = nullptr;
    MyGUI::Widget* mRight = nullptr;
    MyGUI::Widget* mClient = nullptr;

    void align();
};

} // namespace Gui
