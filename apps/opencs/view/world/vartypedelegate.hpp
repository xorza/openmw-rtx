#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include <components/esm3/variant.hpp>

#include "enumdelegate.hpp"
#include "util.hpp"

namespace CSMDoc {
class Document;
}

namespace CSMWorld {
class CommandDispatcher;
}

namespace CSVWorld {
class VarTypeDelegate : public EnumDelegate {
private:
    void addCommands(QAbstractItemModel* model, const QModelIndex& index, std::int32_t type) const override;

public:
    VarTypeDelegate(
        const std::vector<std::pair<std::int32_t, QString>>& values,
        CSMWorld::CommandDispatcher* dispatcher,
        CSMDoc::Document& document,
        QObject* parent
    );
};

class VarTypeDelegateFactory : public CommandDelegateFactory {
    std::vector<std::pair<std::int32_t, QString>> mValues;

public:
    explicit VarTypeDelegateFactory(
        ESM::VarType type0 = ESM::VT_Unknown,
        ESM::VarType type1 = ESM::VT_Unknown,
        ESM::VarType type2 = ESM::VT_Unknown,
        ESM::VarType type3 = ESM::VT_Unknown
    );

    CommandDelegate* makeDelegate(
        CSMWorld::CommandDispatcher* dispatcher,
        CSMDoc::Document& document,
        QObject* parent
    ) const override;
    ///< The ownership of the returned CommandDelegate is transferred to the caller.

    void add(ESM::VarType type);
};
} // namespace CSVWorld
