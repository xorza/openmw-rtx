#pragma once

#include <cstdint>
#include <string>

#include <QMenu>

class QAction;
class QActionGroup;
class QModelIndex;
class QObject;
class QWidget;

namespace CSMWorld
{
    class IdTable;
}

namespace CSVDoc
{
    class GlobalDebugProfileMenu : public QMenu
    {
        Q_OBJECT

        CSMWorld::IdTable* mDebugProfiles;
        QActionGroup* mActions;
        bool mRunning;

    private:
        void rebuild();

    public:
        explicit GlobalDebugProfileMenu(CSMWorld::IdTable* debugProfiles, QWidget* parent = nullptr);

        void updateActions(bool running);

    private slots:

        void profileRemoved(const QModelIndex& parent, std::int32_t start, std::int32_t end);

        void profileInserted(const QModelIndex& parent, std::int32_t start, std::int32_t end);

        void profileChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight);

        void actionTriggered(QAction* action);

    signals:

        void triggered(const std::string& profile);
    };
}
