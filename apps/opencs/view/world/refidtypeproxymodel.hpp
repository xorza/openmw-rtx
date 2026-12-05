#ifndef CSV_WORLD_REFIDTYPEPROXYMODEL_H
#define CSV_WORLD_REFIDTYPEPROXYMODEL_H

#include <cstdint>

#include <QString>

#include <apps/opencs/model/world/idtableproxymodel.hpp>
#include <apps/opencs/model/world/universalid.hpp>

class QAbstractItemModel;
class QModelIndex;
class QObject;

namespace CSVWorld
{
    /// \brief Shows only referenceable records of a single type, optionally narrowed by an ID substring.
    class RefIdTypeProxyModel : public CSMWorld::IdTableProxyModel
    {
        Q_OBJECT

        CSMWorld::UniversalId::Type mRecordType;
        QString mIdFilter;
        std::int32_t mTypeColumn;
        std::int32_t mIdColumn;

        bool rowMatchesType(std::int32_t sourceRow) const;

    public:
        explicit RefIdTypeProxyModel(CSMWorld::UniversalId::Type recordType, QObject* parent = nullptr);
        ///< \param recordType Type_None accepts records of all types.

        CSMWorld::UniversalId::Type getRecordType() const;

        void setSourceModel(QAbstractItemModel* model) override;

        void setIdFilter(const QString& text);
        ///< Accept only records whose ID contains \a text (case-insensitive). Empty text disables the filter.

    protected:
        bool filterAcceptsRow(std::int32_t sourceRow, const QModelIndex& sourceParent) const override;

        void sourceRowsInserted(const QModelIndex& parent, std::int32_t start, std::int32_t end) override;
    };
}

#endif
