#pragma once

#include <cstdint>
#include <string>

#include <apps/opencs/model/world/universalid.hpp>

#include "genericcreator.hpp"

class QComboBox;
class QLabel;
class QObject;
class QUndoStack;

namespace CSMWorld
{
    class CreateCommand;
    class Data;
}

namespace CSVWorld
{
    class ReferenceableCreator : public GenericCreator
    {
        Q_OBJECT

        QLabel* mTypeLabel;
        QComboBox* mType;
        bool mFixedType;

    private:
        void configureCreateCommand(CSMWorld::CreateCommand& command) const override;

    public:
        explicit ReferenceableCreator(
            CSMWorld::Data& worldData, QUndoStack& undoStack, const CSMWorld::UniversalId& id);

        void setFixedType(CSMWorld::UniversalId::Type type);
        ///< Restrict creation to records of given type.

        void reset() override;

        void cloneMode(const std::string& originId, const CSMWorld::UniversalId::Type type) override;

        void toggleWidgets(bool active = true) override;

    private slots:

        void setType(std::int32_t index);
    };
}
