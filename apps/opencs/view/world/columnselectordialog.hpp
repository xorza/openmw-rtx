#pragma once

#include <cstdint>

#include <QDialog>

class QCheckBox;
class QPushButton;
class QShowEvent;
class QString;
class QTreeWidget;
class QTreeWidgetItem;

namespace CSVWorld
{
    class Table;

    class ColumnSelectorDialog : public QDialog
    {
        Table& mTable;
        QTreeWidget* mColumns;
        QCheckBox* mSelectAllCheckBox = nullptr;
        QPushButton* mOkButton = nullptr;
        bool mInitialShow = true;

        void columnSelectionChanged(QTreeWidgetItem*, std::int32_t column);
        void updateSelection();
        void filterColumns(const QString& text);
        void toggleAllColumns();
        void resetColumnVisibility();
        void applyColumnVisibility();
        void fitToWholeRows(std::int32_t rowCount = 0);

    protected:
        void showEvent(QShowEvent* event) override;

    public:
        explicit ColumnSelectorDialog(Table& table, QWidget* parent = nullptr);
    };
}
