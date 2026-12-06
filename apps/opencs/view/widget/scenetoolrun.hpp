#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>

#include "scenetool.hpp"

class QObject;
class QPoint;

namespace CSMWorld
{
    class IdTable;
}

namespace CSVWidget
{
    class SceneToolbar;
    class SceneToolListPanel;

    class SceneToolRun : public SceneTool
    {
        Q_OBJECT

        std::set<std::string> mProfiles;
        std::map<std::string, bool> mManualProfiles;
        std::set<std::string>::iterator mSelected;
        QString mToolTip;
        SceneToolListPanel* mPanel;
        CSMWorld::IdTable& mDebugProfiles;

    private:
        void adjustToolTips();

        void updateIcon();

        void updatePanel();

    public:
        SceneToolRun(SceneToolbar* parent, QString toolTip, const QString& icon, CSMWorld::IdTable& debugProfiles);

        void showPanel(const QPoint& position) override;

        void activate() override;

        void addProfile(const std::string& profile);

        void updateProfiles();

    private slots:

        void selectRow(std::int32_t row);

        void removeRow(std::int32_t row);

    signals:

        void runRequest(const std::string& profile);
    };
}
