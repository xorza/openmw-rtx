
#include <cstdint>

#include <QDir>
#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

#include <components/disk/filesystem.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/platform/platform.hpp>
#include <components/qtutil/application.hpp>
#include <components/qtutil/filepath.hpp>
#include <components/qtutil/translations.hpp>
#include <components/startup/logging.hpp>

#include "maindialog.hpp"

namespace {
std::int32_t runLauncher(std::int32_t argc, char* argv[]) {
    Platform::init();

    boost::program_options::variables_map variables;
    boost::program_options::options_description description;
    Disk::FileSystem disk;
    Files::ConfigurationManager configurationManager(disk);
    configurationManager.addCommonOptions(description);
    configurationManager.readConfiguration(variables, description, true);

    Startup::setupLogging(configurationManager.getLogPath(), configurationManager.getUserDataPath(), "Launcher");

    try {
        QtUtil::Application app(argc, argv);

        app.setDesktopFileName("org.openmw.launcher");

        QString resourcesPath(".");
        if (!variables["resources"].empty()) {
            resourcesPath = QtUtil::pathToQString(variables["resources"].as<Files::MaybeQuotedPath>().u8string());
        }

        QtUtil::installQtTranslations(app, "launcher", resourcesPath);

        Launcher::MainDialog mainWin(disk, configurationManager);

        Launcher::FirstRunDialogResult result = mainWin.showFirstRunDialog();
        if (result == Launcher::FirstRunDialogResultFailure) {
            return 0;
        }

        if (result == Launcher::FirstRunDialogResultContinue) {
            mainWin.show();
        }

        std::int32_t exitCode = app.exec();

        return exitCode;
    } catch (const std::exception& e) {
        Log(Debug::Error) << "Unexpected exception: " << e.what();
        return 0;
    }
}
} // namespace

int main(std::int32_t argc, char* argv[]) {
    return Startup::wrapApplication(runLauncher, argc, argv, "Launcher");
}
