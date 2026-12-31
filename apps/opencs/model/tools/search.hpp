#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>

#include <QMetaType>
#include <QRegularExpression>

#include <apps/opencs/model/world/columnbase.hpp>

class QModelIndex;
class QUndoStack;

namespace CSMDoc {
class Messages;
}

namespace CSMWorld {
class CommandMacro;
class ModifyCommand;
class IdTableBase;
class UniversalId;
} // namespace CSMWorld

namespace CSMTools {
class Search {
public:
    enum Type { Type_Text = 0, Type_TextRegEx = 1, Type_Id = 2, Type_IdRegEx = 3, Type_RecordState = 4, Type_None = 5 };

private:
    Type mType;
    QString mText;
    QRegularExpression mRegExp;
    std::int32_t mValue;
    bool mCase;
    std::set<std::int32_t> mColumns;
    std::int32_t mIdColumn;
    std::int32_t mTypeColumn;
    std::int32_t mPaddingBefore;
    std::int32_t mPaddingAfter;

    bool isSearchable(CSMWorld::ColumnBase::Display display) const;

    void searchCell(
        const CSMWorld::IdTableBase* model,
        const QModelIndex& index,
        const CSMWorld::UniversalId& id,
        CSMDoc::Messages& messages
    ) const;

    void searchTextCell(
        const CSMWorld::IdTableBase* model,
        const QModelIndex& index,
        const CSMWorld::UniversalId& id,
        bool writable,
        CSMDoc::Messages& messages
    ) const;

    // Call \a handler with position and length of search matches in \a text, in ascending position order.
    // Iteration stops as soon as \a handler returns false.
    template <typename Handler>
    void forEachMatch(const QString& text, const Handler& handler) const;

    void searchRecordStateCell(
        const CSMWorld::IdTableBase* model,
        const QModelIndex& index,
        const CSMWorld::UniversalId& id,
        bool writable,
        CSMDoc::Messages& messages
    ) const;

    // Location of a search match, serialized into CSMDoc::Message::mHint.
    struct Hint {
        bool mWritable = false;
        std::int32_t mColumnId = 0;
        std::int32_t mPos = 0;
        std::int32_t mLength = 0;
        std::int32_t mParentColumnId = -1; // -1 for a cell outside a nested table
        std::int32_t mRow = -1; // -1 for a cell outside a nested table
        std::int32_t mParentColumnIndex = -1; // distinguishes parents with the same column ID

        std::string toString() const;

        static std::optional<Hint> tryParse(const std::string& hint);
    };

    static Hint makeHint(
        const CSMWorld::IdTableBase* model,
        const QModelIndex& index,
        bool writable,
        std::int32_t pos,
        std::int32_t length
    );

    QString formatDescription(const QString& description, std::int32_t pos, std::int32_t length) const;

    QString flatten(const QString& text) const;

    // Check if the cell at \a index still contains the search result described by \a hint.
    bool isHintValid(const CSMWorld::IdTableBase* model, const QModelIndex& index, const Hint& hint) const;

    // Return a command replacing the search result, or nullptr if it is no longer replaceable.
    //
    // Call configure() for the model before replacing.
    CSMWorld::ModifyCommand* createReplaceCommand(
        CSMWorld::IdTableBase* model,
        const CSMWorld::UniversalId& id,
        const std::string& messageHint,
        const std::string& replaceText
    ) const;

public:
    Search();

    Search(Type type, bool caseSensitive, QString value);

    Search(Type type, bool caseSensitive, QRegularExpression value);

    Search(Type type, bool caseSensitive, std::int32_t value);

    // Configure search for the specified model.
    void configure(const CSMWorld::IdTableBase* model);

    // Search row in \a model and store results in \a messages.
    //
    // \attention *this needs to be configured for \a model.
    void searchRow(const CSMWorld::IdTableBase* model, std::int32_t row, CSMDoc::Messages& messages) const;

    void setPadding(std::int32_t before, std::int32_t after);

    // Return true if a replacement command was added to the undo stack.
    //
    // Call configure() for the model before replacing.
    bool replace(
        QUndoStack& undoStack,
        CSMWorld::IdTableBase* model,
        const CSMWorld::UniversalId& id,
        const std::string& messageHint,
        const std::string& replaceText
    ) const;

    // Return true if a replacement command was added to the command macro
    //
    // Call configure() for the model before replacing.
    bool replace(
        CSMWorld::CommandMacro& commands,
        CSMWorld::IdTableBase* model,
        const CSMWorld::UniversalId& id,
        const std::string& messageHint,
        const std::string& replaceText
    ) const;
};
} // namespace CSMTools

template <typename Handler>
void CSMTools::Search::forEachMatch(const QString& text, const Handler& handler) const {
    switch (mType) {
        case Type_Text:
        case Type_Id: {
            // using QString here for easier handling of case folding.
            const Qt::CaseSensitivity caseSensitivity = mCase ? Qt::CaseSensitive : Qt::CaseInsensitive;
            const auto length = static_cast<std::int32_t>(mText.length());
            std::int32_t pos = 0;
            while ((pos = static_cast<std::int32_t>(text.indexOf(mText, pos, caseSensitivity))) != -1) {
                if (!handler(pos, length)) {
                    return;
                }

                pos += length;
            }

            break;
        }

        case Type_TextRegEx:
        case Type_IdRegEx: {
            // TODO: verify regular expression before starting a search
            if (!mRegExp.isValid()) {
                return;
            }

            QRegularExpressionMatchIterator iter = mRegExp.globalMatch(text);
            while (iter.hasNext()) {
                const QRegularExpressionMatch match = iter.next();
                if (!handler(
                        static_cast<std::int32_t>(match.capturedStart()),
                        static_cast<std::int32_t>(match.capturedLength())
                    )) {
                    return;
                }
            }

            break;
        }

        default:

            break;
    }
}

Q_DECLARE_METATYPE(CSMTools::Search)
