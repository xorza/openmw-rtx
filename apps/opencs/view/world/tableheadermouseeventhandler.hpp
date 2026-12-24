#pragma once

#include <cstdint>

#include <QObject>

class QEvent;
class QHeaderView;
class QPoint;

namespace CSVWorld
{
    class Table;

    class TableHeaderMouseEventHandler : public QObject
    {
        Table& mTable;
        QHeaderView& mHeader;

        bool canHideColumn(std::int32_t column) const;
        bool eventFilter(QObject*, QEvent*) override;

    public:
        explicit TableHeaderMouseEventHandler(Table* parent);

        void showContextMenu(const QPoint& position);
    };
}
