#pragma once

#include "pagebase.hpp"

class QComboBox;
class QGridLayout;
class QStackedLayout;
class QWidget;

namespace CSMPrefs {
class Setting;
class Category;
} // namespace CSMPrefs

namespace CSVPrefs {
class KeyBindingPage : public PageBase {
    Q_OBJECT

public:
    KeyBindingPage(CSMPrefs::Category& category, QWidget* parent);

    void addSetting(CSMPrefs::Setting* setting);

private:
    QStackedLayout* mStackedLayout = nullptr;
    QGridLayout* mPageLayout = nullptr;
    QComboBox* mPageSelector = nullptr;

private slots:

    void resetKeyBindings();
};
} // namespace CSVPrefs
