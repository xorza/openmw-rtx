#pragma once

#include <cstdint>

#include <QList>
#include <QWidget>

class QAction;

namespace CSVWorld
{
    class Table;

    class TableToolbar final : public QWidget
    {
        Q_OBJECT

    public:
        static constexpr std::int32_t sButtonSize = 26;

        TableToolbar(Table& table, const QList<QAction*>& settingsActions, QWidget* parent = nullptr);
    };
}
