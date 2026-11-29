#pragma once

#include <cstddef>
#include <cstdint>

#include <MyGUI_ScrollView.h>

namespace Gui
{
    /**
     * \brief a very simple list widget that supports word-wrapping entries
     * \note if the width or height of the list changes, you must call adjustSize() method
     */
    class MWList : public MyGUI::Widget
    {
        MYGUI_RTTI_DERIVED(MWList)
    public:
        MWList();

        typedef MyGUI::delegates::MultiDelegate<const std::string&> EventHandle_String;
        typedef MyGUI::delegates::MultiDelegate<MyGUI::Widget*> EventHandle_Widget;

        /**
         * Event: Item selected with the mouse.
         * signature: void method(const std::string& itemName)
         */
        EventHandle_String eventItemSelected;

        /**
         * Event: Item selected with the mouse.
         * signature: void method(MyGUI::Widget* sender)
         */
        EventHandle_Widget eventWidgetSelected;

        /**
         * Call after the size of the list changed, or items were inserted/removed
         */
        void adjustSize();

        void sort();
        void addItem(std::string_view name, std::int32_t verticalPadding = 0);
        void addSeparator(); ///< add a seperator between the current and the next item.
        void removeItem(const std::string& name);
        std::size_t getItemCount();
        const std::string& getItemNameAt(std::size_t at); ///< \attention if there are separators, this method will
                                                          ///< return "" at the place where the separator is
        void clear();

        MyGUI::Button* getItemWidgetAt(std::size_t index);
        MyGUI::Button* getItemWidget(std::string_view name);
        ///< get widget for an item name, useful to set up tooltip

        void scrollToTop();
        void setViewOffset(std::int32_t offset);

        void setPropertyOverride(std::string_view key, std::string_view value) override;

    protected:
        void initialiseOverride() override;

        void redraw(bool scrollbarShown = false);

        void onMouseWheelMoved(MyGUI::Widget* sender, std::int32_t rel);
        void onItemSelected(MyGUI::Widget* sender);

    private:
        MyGUI::ScrollView* mScrollView;
        MyGUI::Widget* mClient;
        std::string mListItemSkin;

        struct ListItemData
        {
            std::string mName;
            std::int32_t mVPadding;

            ListItemData(std::string_view name, std::int32_t verticalPadding)
                : mName(name)
                , mVPadding(verticalPadding)
            {
            }
        };
        std::vector<ListItemData> mItems;

        std::int32_t mItemHeight; // height of all items
    };
}
