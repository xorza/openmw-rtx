#include "referencecreator.hpp"

#include <cstdint>
#include <memory>

#include <QLabel>

#include <apps/opencs/model/doc/document.hpp>
#include <apps/opencs/model/world/columnbase.hpp>
#include <apps/opencs/model/world/columns.hpp>
#include <apps/opencs/model/world/commands.hpp>
#include <apps/opencs/model/world/data.hpp>
#include <apps/opencs/model/world/idcollection.hpp>
#include <apps/opencs/model/world/idcompletionmanager.hpp>
#include <apps/opencs/model/world/idtable.hpp>
#include <apps/opencs/model/world/refcollection.hpp>
#include <apps/opencs/view/widget/droplineedit.hpp>

#include "genericcreator.hpp"

std::string CSVWorld::ReferenceCreator::getId() const {
    return mId;
}

void CSVWorld::ReferenceCreator::configureCreateCommand(CSMWorld::CreateCommand& command) const {
    // Set cellID
    std::int32_t cellIdColumn = getData()
                                    .getTableModel<CSMWorld::IdTable>(getCollectionId())
                                    .findColumnIndex(CSMWorld::Columns::ColumnId_Cell);

    command.addValue(cellIdColumn, mCell->text());
}

CSVWorld::ReferenceCreator::ReferenceCreator(
    CSMWorld::Data& worldData,
    QUndoStack& undoStack,
    const CSMWorld::UniversalId& id,
    CSMWorld::IdCompletionManager& completionManager
)
    : GenericCreator(worldData, undoStack, id) {
    auto* label = new QLabel("Cell", this);
    insertBeforeButtons(label, false);

    // Add cell ID input with auto-completion.
    // Only existing cell IDs are accepted so no ID validation is performed.
    mCell = new CSVWidget::DropLineEdit(CSMWorld::ColumnBase::Display_Cell, this);
    mCell->setCompleter(completionManager.getCompleter(CSMWorld::ColumnBase::Display_Cell).get());
    insertBeforeButtons(mCell, true);

    setManualEditing(false);

    connect(mCell, &CSVWidget::DropLineEdit::textChanged, this, &ReferenceCreator::cellChanged);
    connect(mCell, &CSVWidget::DropLineEdit::returnPressed, this, &ReferenceCreator::inputReturnPressed);
}

void CSVWorld::ReferenceCreator::reset() {
    GenericCreator::reset();
    mCell->setText("");
    mId = getData().getReferences().getNewId();
}

std::string CSVWorld::ReferenceCreator::getErrors() const {
    // We are ignoring errors coming from GenericCreator here, because the ID of the new
    // record is internal and requires neither user input nor verification.
    std::string errors;

    const ESM::RefId cell = ESM::RefId::stringRefId(mCell->text().toStdString());

    if (cell.empty()) {
        errors += "Missing Cell ID";
    } else if (getData().getCells().searchId(cell) == -1) {
        errors += "Invalid Cell ID";
    }

    return errors;
}

void CSVWorld::ReferenceCreator::focus() {
    mCell->setFocus();
}

void CSVWorld::ReferenceCreator::cellChanged() {
    update();
}

void CSVWorld::ReferenceCreator::cloneMode(const std::string& originId, const CSMWorld::UniversalId::Type type) {
    auto& referenceTable = getData().getTableModel<CSMWorld::IdTable>(CSMWorld::UniversalId::Type_References);

    std::int32_t cellIdColumn = referenceTable.findColumnIndex(CSMWorld::Columns::ColumnId_Cell);

    mCell->setText(referenceTable.data(referenceTable.getModelIndex(originId, cellIdColumn)).toString());

    CSVWorld::GenericCreator::cloneMode(originId, type);
    cellChanged(); // otherwise ok button will remain disabled
}

CSVWorld::Creator* CSVWorld::ReferenceCreatorFactory::makeCreator(
    CSMDoc::Document& document,
    const CSMWorld::UniversalId& id
) const {
    return new ReferenceCreator(document.getData(), document.getUndoStack(), id, document.getIdCompletionManager());
}
