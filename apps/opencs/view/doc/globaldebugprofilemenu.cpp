#include "globaldebugprofilemenu.hpp"

#include <cstdint>

#include <QAction>
#include <QActionGroup>
#include <QMap>
#include <QMenu>
#include <QModelIndex>

#include <apps/opencs/model/world/columns.hpp>
#include <apps/opencs/model/world/idtable.hpp>
#include <apps/opencs/model/world/record.hpp>
#include <components/misc/scalableicon.hpp>

class QWidget;

void CSVDoc::GlobalDebugProfileMenu::rebuild()
{
    clear();

    delete mActions;
    mActions = nullptr;

    std::int32_t idColumn = mDebugProfiles->findColumnIndex(CSMWorld::Columns::ColumnId_Id);
    std::int32_t stateColumn = mDebugProfiles->findColumnIndex(CSMWorld::Columns::ColumnId_Modification);
    std::int32_t globalColumn = mDebugProfiles->findColumnIndex(CSMWorld::Columns::ColumnId_GlobalProfile);
    std::int32_t descriptionColumn = mDebugProfiles->findColumnIndex(CSMWorld::Columns::ColumnId_Description);

    std::int32_t size = mDebugProfiles->rowCount();

    QMap<QString, QString> profiles;

    for (std::int32_t i = 0; i < size; ++i)
    {
        std::int32_t state = mDebugProfiles->getData(i, stateColumn).toInt();
        bool global = mDebugProfiles->getData(i, globalColumn).toInt();

        if (state != CSMWorld::RecordBase::State_Deleted && global)
        {
            QString profileId = mDebugProfiles->getData(i, idColumn).toString();
            QString profileDescription = mDebugProfiles->getData(i, descriptionColumn).toString();

            profiles.insert(profileId, profileDescription);
        }
    }

    mActions = new QActionGroup(this);
    mActions->setEnabled(!mRunning);
    connect(mActions, &QActionGroup::triggered, this, &GlobalDebugProfileMenu::actionTriggered);

    menuAction()->setEnabled(!profiles.empty());

    for (auto it = profiles.cbegin(); it != profiles.cend(); ++it)
    {
        QAction* action = mActions->addAction(addAction(it.key()));
        action->setToolTip(it.value());
        action->setIcon(Misc::ScalableIcon::load(":debug-profile"));
    }
}

CSVDoc::GlobalDebugProfileMenu::GlobalDebugProfileMenu(CSMWorld::IdTable* debugProfiles, QWidget* parent)
    : QMenu(parent)
    , mDebugProfiles(debugProfiles)
    , mActions(nullptr)
    , mRunning(false)
{
    setToolTipsVisible(true);
    rebuild();

    connect(mDebugProfiles, &CSMWorld::IdTable::rowsRemoved, this, &GlobalDebugProfileMenu::profileRemoved);

    connect(this, &QMenu::aboutToShow, this, &GlobalDebugProfileMenu::rebuild);

    connect(mDebugProfiles, &CSMWorld::IdTable::rowsInserted, this, &GlobalDebugProfileMenu::profileInserted);

    connect(mDebugProfiles, &CSMWorld::IdTable::dataChanged, this, &GlobalDebugProfileMenu::profileChanged);
}

void CSVDoc::GlobalDebugProfileMenu::updateActions(bool running)
{
    mRunning = running;
    if (mActions)
        mActions->setEnabled(!running);
}

void CSVDoc::GlobalDebugProfileMenu::profileRemoved(const QModelIndex& parent, std::int32_t start, std::int32_t end)
{
    rebuild();
}

void CSVDoc::GlobalDebugProfileMenu::profileInserted(const QModelIndex& parent, std::int32_t start, std::int32_t end)
{
    rebuild();
}

void CSVDoc::GlobalDebugProfileMenu::profileChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight)
{
    rebuild();
}

void CSVDoc::GlobalDebugProfileMenu::actionTriggered(QAction* action)
{
    emit triggered(std::string(action->text().toUtf8().constData()));
}
