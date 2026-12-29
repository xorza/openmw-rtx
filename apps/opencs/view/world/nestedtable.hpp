#pragma once

#include <string>
#include <vector>

#include <apps/opencs/model/world/universalid.hpp>

#include "dragrecordtable.hpp"

class QAction;
class QContextMenuEvent;
class QDragMoveEvent;
class QDropEvent;

namespace CSMWorld {
class NestedTableProxyModel;
class CommandDispatcher;
} // namespace CSMWorld

namespace CSMDoc {
class Document;
}

namespace CSVWorld {
class TableEditIdAction;

class NestedTable : public DragRecordTable {
    Q_OBJECT

    QAction* mAddNewRowAction = nullptr;
    QAction* mRemoveRowAction = nullptr;
    TableEditIdAction* mEditIdAction = nullptr;
    CSMWorld::NestedTableProxyModel* mModel;
    CSMWorld::UniversalId::Type mParentType;
    CSMWorld::CommandDispatcher* mDispatcher;

public:
    NestedTable(
        CSMDoc::Document& document,
        const CSMWorld::UniversalId& id,
        CSMWorld::NestedTableProxyModel* model,
        QWidget* parent = nullptr,
        bool editable = true,
        bool fixedRows = false
    );

    std::vector<CSMWorld::UniversalId> getDraggedRecords() const override;

private:
    void contextMenuEvent(QContextMenuEvent* event) override;

    void dragMoveEvent(QDragMoveEvent* event) override;

    void dropEvent(QDropEvent* event) override;

    std::vector<CSMWorld::UniversalId> getDropRecords(const QDropEvent& event) const;

private slots:
    void removeRowActionTriggered();

    void addNewRowActionTriggered();

    void editCell();

signals:
    void editRequest(const CSMWorld::UniversalId& id, const std::string& hint);
};
} // namespace CSVWorld
