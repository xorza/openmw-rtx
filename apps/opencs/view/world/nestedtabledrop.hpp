#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <apps/opencs/model/world/columns.hpp>
#include <apps/opencs/model/world/universalid.hpp>

class QAbstractItemModel;
class QUndoStack;

namespace ESM
{
    struct MagicEffect;
}

namespace CSMWorld
{
    class Data;
    class NestedTableProxyModel;
    template <typename T>
    class IdCollection;
}

namespace CSVWorld
{
    struct NestedDropColumns
    {
        CSMWorld::Columns::ColumnId mId;
        std::int32_t mIdIndex;
        std::int32_t mCountIndex;
        std::int32_t mLevelIndex;
        std::int32_t mSkillIndex;
        std::int32_t mAttributeIndex;
    };

    std::optional<NestedDropColumns> findNestedDropColumns(const QAbstractItemModel& model);

    std::vector<CSMWorld::UniversalId> filterNestedTableDrop(CSMWorld::UniversalId::Type parentType,
        CSMWorld::Columns::ColumnId column, const std::vector<CSMWorld::UniversalId>& records,
        std::set<std::string> existingIds, CSMWorld::Data& data);

    std::set<std::string> getNestedTableIds(const CSMWorld::NestedTableProxyModel& model);

    void appendNestedTableDrop(CSMWorld::NestedTableProxyModel& model, QUndoStack& undoStack,
        const std::vector<CSMWorld::UniversalId>& records,
        const CSMWorld::IdCollection<ESM::MagicEffect>& magicEffects);
}
