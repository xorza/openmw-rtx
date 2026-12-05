#pragma once

#include <cstdint>
#include <set>
#include <vector>

#include <QTableView>

#include <apps/opencs/model/world/columnbase.hpp>

class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QModelIndex;
class QObject;
class QWidget;

namespace CSMDoc
{
    class Document;
}

namespace CSMWorld
{
    class UniversalId;
}

namespace CSVWorld
{
    class DragRecordTable : public QTableView
    {
        Q_OBJECT

    protected:
        CSMDoc::Document& mDocument;
        bool mEditLock;

    private:
        std::set<std::int32_t> mUnavailableColumns;

    public:
        explicit DragRecordTable(CSMDoc::Document& document, QWidget* parent = nullptr);

        virtual std::vector<CSMWorld::UniversalId> getDraggedRecords() const = 0;

        void setEditLock(bool locked);

        void setColumnAvailable(std::int32_t column, bool available);
        ///< An unavailable column is hidden and can not be shown by the user.

        bool isColumnAvailable(std::int32_t column) const;

    protected:
        void startDragFromTable(const DragRecordTable& table, const QModelIndex& index);

        void dragEnterEvent(QDragEnterEvent* event) override;

        void dragMoveEvent(QDragMoveEvent* event) override;

        void dropEvent(QDropEvent* event) override;

        std::int32_t sizeHintForColumn(std::int32_t column) const override;

    private:
        CSMWorld::ColumnBase::Display getIndexDisplayType(const QModelIndex& index) const;

    signals:
        void moveRecordsFromSameTable(QDropEvent* event);
        void createNewInfoRecord(const std::string& id);
    };
}
